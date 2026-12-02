#include "test_main.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "buffer.h"
#include "error.h"
#include "platform.h"
#include "server.h"
#include "snapshot.h"
#include "store.h"

#define RESPONSE_MAX (64 * 1024)

typedef struct {
    KvStore store;
    KvSnapshotManager manager;
    KvsServer *server;
    KvsThread thread;
    int port;
    char *directory;
    char *web_root;
} ApiFixture;

static char *make_directory(const char *name)
{
    char *path = test_path(name);
    KvsError error;

    if (path == NULL) {
        return NULL;
    }
    kvs_error_clear(&error);
    if (kvs_platform_mkdir_p(path, &error) != 0) {
        free(path);
        return NULL;
    }
    return path;
}

static void *serve_thread(void *argument)
{
    KvsServer *server = (KvsServer *)argument;
    kvs_server_serve(server);
    return NULL;
}

static int fixture_start(ApiFixture *fixture, const char *name)
{
    char snapshots[1024];
    KvsError error;

    memset(fixture, 0, sizeof(*fixture));
    kvs_error_clear(&error);
    fixture->directory = make_directory(name);
    if (fixture->directory == NULL) {
        return -1;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", fixture->directory);
    if (kvs_store_init(&fixture->store, &error) != 0) {
        return -1;
    }
    if (kvs_snapshot_manager_init(&fixture->manager, snapshots, &error) != 0) {
        return -1;
    }
    fixture->web_root = kvs_platform_abspath("web", &error);
    if (fixture->web_root == NULL) {
        return -1;
    }
    fixture->server = kvs_server_create(&fixture->store, &fixture->manager,
                                        "127.0.0.1", 0, fixture->web_root,
                                        &error);
    if (fixture->server == NULL) {
        return -1;
    }
    if (kvs_server_start(fixture->server, &error) != 0) {
        return -1;
    }
    fixture->port = kvs_server_port(fixture->server);
    if (kvs_thread_create(&fixture->thread, serve_thread, fixture->server,
                          &error) != 0) {
        return -1;
    }
    return 0;
}

static void fixture_stop(ApiFixture *fixture)
{
    if (fixture->server != NULL) {
        kvs_server_stop(fixture->server);
        kvs_thread_join(&fixture->thread);
        kvs_server_free(fixture->server);
    }
    kvs_snapshot_manager_free(&fixture->manager);
    kvs_store_free(&fixture->store);
    free(fixture->web_root);
    free(fixture->directory);
}

static int http_call(int port, const char *method, const char *path,
                     const char *json, int *status, char *content_type,
                     size_t content_type_size, char *body, size_t body_size)
{
    KvsBuffer request;
    KvsBuffer raw;
    KvsSocket socket;
    KvsError error;
    char chunk[4096];
    size_t header_end = 0;
    size_t index;
    int found = 0;
    int result = -1;

    kvs_buf_init(&request);
    kvs_buf_init(&raw);
    kvs_error_clear(&error);

    if (kvs_buf_printf(&request, "%s %s HTTP/1.1\r\nHost: 127.0.0.1\r\n",
                       method, path) != 0) {
        goto done;
    }
    if (json != NULL) {
        if (kvs_buf_printf(&request,
                           "Content-Type: application/json\r\n"
                           "Content-Length: %lu\r\n",
                           (unsigned long)strlen(json)) != 0 ||
            kvs_buf_append_str(&request, "Connection: close\r\n\r\n") != 0 ||
            kvs_buf_append_str(&request, json) != 0) {
            goto done;
        }
    } else if (kvs_buf_append_str(&request,
                                  "Connection: close\r\n\r\n") != 0) {
        goto done;
    }

    if (kvs_socket_connect("127.0.0.1", port, &socket, &error) != 0) {
        goto done;
    }
    if (kvs_socket_write_all(socket, request.data, request.length, &error) !=
        0) {
        kvs_socket_close(socket);
        goto done;
    }
    for (;;) {
        int received = kvs_socket_read(socket, chunk, sizeof(chunk), &error);
        if (received <= 0) {
            break;
        }
        if (kvs_buf_append(&raw, chunk, (size_t)received) != 0) {
            break;
        }
    }
    kvs_socket_close(socket);

    for (index = 0; index + 3 < raw.length; index++) {
        if (raw.data[index] == '\r' && raw.data[index + 1] == '\n' &&
            raw.data[index + 2] == '\r' && raw.data[index + 3] == '\n') {
            header_end = index + 4;
            found = 1;
            break;
        }
    }
    if (!found) {
        goto done;
    }
    if (status != NULL) {
        *status = 0;
        sscanf(raw.data, "HTTP/1.1 %d", status);
    }
    if (content_type != NULL && content_type_size > 0) {
        const char *header = strstr(raw.data, "Content-Type: ");
        content_type[0] = '\0';
        if (header != NULL && header < raw.data + header_end) {
            const char *start = header + strlen("Content-Type: ");
            const char *end = strstr(start, "\r\n");
            size_t length = end == NULL ? 0 : (size_t)(end - start);
            if (length >= content_type_size) {
                length = content_type_size - 1;
            }
            memcpy(content_type, start, length);
            content_type[length] = '\0';
        }
    }
    if (body != NULL && body_size > 0) {
        size_t available = raw.length - header_end;
        if (available >= body_size) {
            available = body_size - 1;
        }
        memcpy(body, raw.data + header_end, available);
        body[available] = '\0';
    }
    result = 0;

done:
    kvs_buf_free(&request);
    kvs_buf_free(&raw);
    return result;
}

static int extract_json_string(const char *body, const char *marker,
                               char *output, size_t output_size)
{
    const char *start = strstr(body, marker);
    const char *end;
    size_t length;

    if (start == NULL) {
        return 0;
    }
    start += strlen(marker);
    end = strchr(start, '"');
    if (end == NULL) {
        return 0;
    }
    length = (size_t)(end - start);
    if (length + 1 > output_size) {
        return 0;
    }
    memcpy(output, start, length);
    output[length] = '\0';
    return 1;
}

static int api_post(ApiFixture *fixture, const char *path, const char *json,
                    int *status, char *body, size_t body_size)
{
    return http_call(fixture->port, "POST", path, json, status, NULL, 0, body,
                     body_size);
}

static void test_health(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    int status = 0;

    kvs_test_begin("GET /api/health");
    CHECK_INT(fixture_start(&fixture, "api-health"), 0);
    CHECK_INT(http_call(fixture.port, "GET", "/api/health", NULL, &status, NULL,
                        0, body, sizeof(body)),
              0);
    CHECK_INT(status, 200);
    CHECK_CONTAINS(body, "\"ok\":true");
    CHECK_CONTAINS(body, "\"status\":\"ok\"");
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_status(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    int status = 0;

    kvs_test_begin("GET /api/status reports the live state");
    CHECK_INT(fixture_start(&fixture, "api-status"), 0);
    CHECK_INT(kvs_store_set(&fixture.store, "one", 3, "1", 1, NULL,
                            &(KvsError){0}),
              0);
    CHECK_INT(http_call(fixture.port, "GET", "/api/status", NULL, &status, NULL,
                        0, body, sizeof(body)),
              0);
    CHECK_INT(status, 200);
    CHECK_CONTAINS(body, "\"entries\":1");
    CHECK_CONTAINS(body, "\"snapshots\":0");
    CHECK_CONTAINS(body, "\"data_dir\":");
    CHECK_CONTAINS(body, "\"uptime_seconds\":");
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_dashboard(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    char content_type[128];
    int status = 0;

    kvs_test_begin("dashboard HTML is served");
    CHECK_INT(fixture_start(&fixture, "api-dashboard"), 0);
    CHECK_INT(http_call(fixture.port, "GET", "/", NULL, &status, content_type,
                        sizeof(content_type), body, sizeof(body)),
              0);
    CHECK_INT(status, 200);
    CHECK_CONTAINS(content_type, "text/html");
    CHECK_CONTAINS(body, "KV Snapshot");
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_static_assets(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    char content_type[128];
    int status = 0;

    kvs_test_begin("dashboard JavaScript and CSS are served");
    CHECK_INT(fixture_start(&fixture, "api-assets"), 0);
    CHECK_INT(http_call(fixture.port, "GET", "/app.js", NULL, &status,
                        content_type, sizeof(content_type), body, sizeof(body)),
              0);
    CHECK_INT(status, 200);
    CHECK_CONTAINS(content_type, "javascript");
    CHECK_CONTAINS(body, "refreshAll");

    CHECK_INT(http_call(fixture.port, "GET", "/style.css", NULL, &status,
                        content_type, sizeof(content_type), body, sizeof(body)),
              0);
    CHECK_INT(status, 200);
    CHECK_CONTAINS(content_type, "css");
    CHECK_CONTAINS(body, "--accent");
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_unknown_page(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    int status = 0;

    kvs_test_begin("unknown page returns a JSON 404");
    CHECK_INT(fixture_start(&fixture, "api-unknown-page"), 0);
    CHECK_INT(http_call(fixture.port, "GET", "/does-not-exist", NULL, &status,
                        NULL, 0, body, sizeof(body)),
              0);
    CHECK_INT(status, 404);
    CHECK_CONTAINS(body, "\"ok\":false");
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_crud(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    int status = 0;

    kvs_test_begin("create, read, update, and delete over HTTP");
    CHECK_INT(fixture_start(&fixture, "api-crud"), 0);

    CHECK_INT(api_post(&fixture, "/api/entries", "{\"key\":\"name\",\"value\":\"Seif\"}",
                       &status, body, sizeof(body)),
              0);
    CHECK_INT(status, 201);
    CHECK_CONTAINS(body, "\"created\":true");

    CHECK_INT(http_call(fixture.port, "GET", "/api/entries", NULL, &status, NULL,
                        0, body, sizeof(body)),
              0);
    CHECK_INT(status, 200);
    CHECK_CONTAINS(body, "\"count\":1");
    CHECK_CONTAINS(body, "\"key\":\"name\"");
    CHECK_CONTAINS(body, "\"value\":\"Seif\"");

    CHECK_INT(http_call(fixture.port, "GET", "/api/entries/name", NULL, &status,
                        NULL, 0, body, sizeof(body)),
              0);
    CHECK_INT(status, 200);
    CHECK_CONTAINS(body, "\"value\":\"Seif\"");

    CHECK_INT(api_post(&fixture, "/api/entries",
                       "{\"key\":\"name\",\"value\":\"Updated\"}", &status,
                       body, sizeof(body)),
              0);
    CHECK_INT(status, 200);
    CHECK_CONTAINS(body, "\"created\":false");
    {
        char *value = NULL;
        size_t value_length = 0;
        KvsError error;
        kvs_error_clear(&error);
        CHECK_INT(kvs_store_get(&fixture.store, "name", 4, &value,
                                &value_length, &error),
                  0);
        CHECK(value != NULL && value_length == 7 &&
              memcmp(value, "Updated", 7) == 0);
        free(value);
    }

    CHECK_INT(http_call(fixture.port, "DELETE", "/api/entries/name", NULL,
                        &status, NULL, 0, body, sizeof(body)),
              0);
    CHECK_INT(status, 200);
    CHECK_CONTAINS(body, "\"deleted\":\"name\"");
    {
        int exists = 1;
        KvsError error;
        kvs_error_clear(&error);
        CHECK_INT(kvs_store_exists(&fixture.store, "name", 4, &exists, &error),
                  0);
        CHECK_INT(exists, 0);
    }

    CHECK_INT(http_call(fixture.port, "GET", "/api/entries/name", NULL, &status,
                        NULL, 0, body, sizeof(body)),
              0);
    CHECK_INT(status, 404);
    CHECK_CONTAINS(body, "\"ok\":false");
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_delete_missing(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    int status = 0;

    kvs_test_begin("deleting a missing key returns 404");
    CHECK_INT(fixture_start(&fixture, "api-delete-missing"), 0);
    CHECK_INT(http_call(fixture.port, "DELETE", "/api/entries/missing", NULL,
                        &status, NULL, 0, body, sizeof(body)),
              0);
    CHECK_INT(status, 404);
    CHECK_CONTAINS(body, "\"code\":\"not_found\"");
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_validation_errors(void)
{
    static const char *cases[] = {
        "{\"key\":\"\",\"value\":\"x\"}",
        "{\"key\":\"   \",\"value\":\"x\"}",
        "{\"key\":\"key\\nwith\\nnewlines\",\"value\":\"x\"}",
        "{\"key\":\"key\"}",
        "{\"value\":\"value\"}",
        "{\"key\":123,\"value\":\"x\"}",
    };
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    size_t index;

    kvs_test_begin("entry validation errors return 400");
    CHECK_INT(fixture_start(&fixture, "api-validation"), 0);
    for (index = 0; index < sizeof(cases) / sizeof(cases[0]); index++) {
        int status = 0;
        CHECK_INT(api_post(&fixture, "/api/entries", cases[index], &status, body,
                           sizeof(body)),
                  0);
        CHECK_INT(status, 400);
        CHECK_CONTAINS(body, "\"ok\":false");
    }
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_invalid_json(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    int status = 0;

    kvs_test_begin("invalid JSON returns 400 bad_request");
    CHECK_INT(fixture_start(&fixture, "api-invalid-json"), 0);
    CHECK_INT(api_post(&fixture, "/api/entries", "{this is not json", &status,
                       body, sizeof(body)),
              0);
    CHECK_INT(status, 400);
    CHECK_CONTAINS(body, "\"code\":\"bad_request\"");
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_oversized_value(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    char *json;
    size_t value_length = 64 * 1024 + 1;
    size_t prefix = strlen("{\"key\":\"big\",\"value\":\"");
    size_t total = prefix + value_length + strlen("\"}");
    int status = 0;

    kvs_test_begin("oversized value returns 400");
    CHECK_INT(fixture_start(&fixture, "api-oversized"), 0);
    json = (char *)malloc(total + 1);
    CHECK(json != NULL);
    if (json != NULL) {
        memcpy(json, "{\"key\":\"big\",\"value\":\"", prefix);
        memset(json + prefix, 'x', value_length);
        memcpy(json + prefix + value_length, "\"}", 3);
        json[total] = '\0';
        CHECK_INT(api_post(&fixture, "/api/entries", json, &status, body,
                           sizeof(body)),
                  0);
        CHECK_INT(status, 400);
        CHECK_CONTAINS(body, "too long");
        free(json);
    }
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_unicode_entry(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    int status = 0;

    kvs_test_begin("unicode entry round trips over HTTP");
    CHECK_INT(fixture_start(&fixture, "api-unicode"), 0);
    CHECK_INT(api_post(&fixture, "/api/entries",
                       "{\"key\":\"\xD9\x85\xD8\xAF\xD9\x8A\xD9\x86\xD8\xA9\","
                       "\"value\":\"\xD8\xA7\xD9\x84\xD9\x82\xD8\xA7\xD9\x87"
                       "\xD8\xB1\xD8\xA9 \xF0\x9F\x9A\x80\"}",
                       &status, body, sizeof(body)),
              0);
    CHECK_INT(status, 201);
    CHECK_INT(http_call(fixture.port, "GET",
                        "/api/entries/"
                        "%D9%85%D8%AF%D9%8A%D9%86%D8%A9",
                        NULL, &status, NULL, 0, body, sizeof(body)),
              0);
    CHECK_INT(status, 200);
    CHECK_CONTAINS(body, "\xD8\xA7\xD9\x84\xD9\x82\xD8\xA7\xD9\x87\xD8\xB1"
                         "\xD8\xA9 \xF0\x9F\x9A\x80");
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_snapshot_flow(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    char name[256];
    char restore_body[320];
    int status = 0;
    int exists = 1;
    KvsError error;

    kvs_test_begin("snapshot create, list, and restore over HTTP");
    CHECK_INT(fixture_start(&fixture, "api-snapshots"), 0);
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_set(&fixture.store, "kept", 4, "original", 8, NULL,
                            &error),
              0);
    CHECK_INT(api_post(&fixture, "/api/snapshots", NULL, &status, body,
                       sizeof(body)),
              0);
    CHECK_INT(status, 201);
    CHECK(extract_json_string(body, "\"name\":\"", name, sizeof(name)));
    CHECK(strlen(name) > 4 &&
          strcmp(name + strlen(name) - 4, ".kvs") == 0);
    CHECK_CONTAINS(body, "\"entries\":1");

    CHECK_INT(http_call(fixture.port, "GET", "/api/snapshots", NULL, &status,
                        NULL, 0, body, sizeof(body)),
              0);
    CHECK_INT(status, 200);
    CHECK_CONTAINS(body, "\"count\":1");
    CHECK_CONTAINS(body, name);

    CHECK_INT(kvs_store_set(&fixture.store, "temporary", 9, "later", 5, NULL,
                            &error),
              0);
    snprintf(restore_body, sizeof(restore_body), "{\"file\":\"%s\"}", name);
    CHECK_INT(api_post(&fixture, "/api/restore", restore_body, &status, body,
                       sizeof(body)),
              0);
    CHECK_INT(status, 200);
    CHECK_CONTAINS(body, "\"entries\":1");
    CHECK_INT(kvs_store_exists(&fixture.store, "temporary", 9, &exists, &error),
              0);
    CHECK_INT(exists, 0);
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_restore_missing(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    int status = 0;

    kvs_test_begin("restoring a missing snapshot returns 404");
    CHECK_INT(fixture_start(&fixture, "api-restore-missing"), 0);
    CHECK_INT(api_post(&fixture, "/api/restore",
                       "{\"file\":\"snap-missing.kvs\"}", &status, body,
                       sizeof(body)),
              0);
    CHECK_INT(status, 404);
    CHECK_CONTAINS(body, "\"ok\":false");
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_restore_traversal(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    int status = 0;

    kvs_test_begin("path traversal is rejected with 400");
    CHECK_INT(fixture_start(&fixture, "api-traversal"), 0);
    CHECK_INT(api_post(&fixture, "/api/restore",
                       "{\"file\":\"../outside.kvs\"}", &status, body,
                       sizeof(body)),
              0);
    CHECK_INT(status, 400);
    CHECK_CONTAINS(body, "\"code\":\"validation_error\"");
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_corrupt_restore(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    char name[256];
    char path[1024];
    char restore_body[320];
    unsigned char *data = NULL;
    size_t length = 0;
    int status = 0;
    int exists = 1;
    KvsError error;

    kvs_test_begin("corrupt snapshot returns 422 and keeps state");
    CHECK_INT(fixture_start(&fixture, "api-corrupt"), 0);
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_set(&fixture.store, "safe", 4, "value", 5, NULL,
                            &error),
              0);
    CHECK_INT(api_post(&fixture, "/api/snapshots", NULL, &status, body,
                       sizeof(body)),
              0);
    CHECK_INT(status, 201);
    CHECK(extract_json_string(body, "\"name\":\"", name, sizeof(name)));

    snprintf(path, sizeof(path), "%s/%s", fixture.manager.directory, name);
    CHECK_INT(kvs_platform_read_file(path, &data, &length, &error), 0);
    CHECK(length > 0);
    if (data != NULL && length > 0) {
        data[length - 1] ^= 0xFF;
        CHECK_INT(test_write_file(path, data, length), 0);
    }
    free(data);

    CHECK_INT(kvs_store_set(&fixture.store, "after", 5, "snapshot", 8, NULL,
                            &error),
              0);
    snprintf(restore_body, sizeof(restore_body), "{\"file\":\"%s\"}", name);
    CHECK_INT(api_post(&fixture, "/api/restore", restore_body, &status, body,
                       sizeof(body)),
              0);
    CHECK_INT(status, 422);
    CHECK_CONTAINS(body, "\"code\":\"snapshot_corrupt\"");
    CHECK_INT(kvs_store_exists(&fixture.store, "after", 5, &exists, &error), 0);
    CHECK_INT(exists, 1);
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_restore_requires_file(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    int status = 0;

    kvs_test_begin("restore requires a file field");
    CHECK_INT(fixture_start(&fixture, "api-restore-file"), 0);
    CHECK_INT(api_post(&fixture, "/api/restore", "{}", &status, body,
                       sizeof(body)),
              0);
    CHECK_INT(status, 400);
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_unknown_api_route(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    int status = 0;

    kvs_test_begin("unknown API route returns 404");
    CHECK_INT(fixture_start(&fixture, "api-unknown-route"), 0);
    CHECK_INT(http_call(fixture.port, "GET", "/api/unknown", NULL, &status, NULL,
                        0, body, sizeof(body)),
              0);
    CHECK_INT(status, 404);
    CHECK_CONTAINS(body, "\"code\":\"not_found\"");
    fixture_stop(&fixture);
    kvs_test_end();
}

static void test_put_not_allowed(void)
{
    ApiFixture fixture;
    char body[RESPONSE_MAX];
    int status = 0;

    kvs_test_begin("PUT returns 405 method_not_allowed");
    CHECK_INT(fixture_start(&fixture, "api-put"), 0);
    CHECK_INT(http_call(fixture.port, "PUT", "/api/entries",
                        "{\"key\":\"x\",\"value\":\"y\"}", &status, NULL, 0,
                        body, sizeof(body)),
              0);
    CHECK_INT(status, 405);
    CHECK_CONTAINS(body, "\"code\":\"method_not_allowed\"");
    fixture_stop(&fixture);
    kvs_test_end();
}

void run_api_tests(void)
{
    test_health();
    test_status();
    test_dashboard();
    test_static_assets();
    test_unknown_page();
    test_crud();
    test_delete_missing();
    test_validation_errors();
    test_invalid_json();
    test_oversized_value();
    test_unicode_entry();
    test_snapshot_flow();
    test_restore_missing();
    test_restore_traversal();
    test_corrupt_restore();
    test_restore_requires_file();
    test_unknown_api_route();
    test_put_not_allowed();
}
