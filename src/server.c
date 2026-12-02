#include "server.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "buffer.h"
#include "json.h"
#include "utf8.h"
#include "util.h"
#include "version.h"

#define KVS_MAX_HEADER_BYTES 16384
#define KVS_MAX_BODY_BYTES (2 * 1024 * 1024)
#define KVS_CSP \
    "default-src 'self'; img-src 'self' data:; style-src 'self'; " \
    "script-src 'self'; connect-src 'self'; base-uri 'none'; " \
    "form-action 'self'"

typedef struct {
    char method[16];
    char target[2048];
    char path[2048];
    char *body;
    size_t body_length;
} HttpRequest;

typedef struct {
    KvsServer *server;
    KvsSocket socket;
} Connection;

static const char *status_text(int status)
{
    switch (status) {
    case 200:
        return "OK";
    case 201:
        return "Created";
    case 204:
        return "No Content";
    case 400:
        return "Bad Request";
    case 404:
        return "Not Found";
    case 405:
        return "Method Not Allowed";
    case 413:
        return "Payload Too Large";
    case 422:
        return "Unprocessable Entity";
    case 500:
        return "Internal Server Error";
    case 501:
        return "Not Implemented";
    default:
        return "OK";
    }
}

static int status_for_error(const KvsError *err)
{
    switch (err->code) {
    case KVS_ERR_VALIDATION:
        return 400;
    case KVS_ERR_NOT_FOUND:
        return 404;
    case KVS_ERR_CORRUPT:
        return 422;
    case KVS_ERR_WRITE:
    case KVS_ERR_SNAPSHOT:
    case KVS_ERR_IO:
        return 500;
    default:
        return 500;
    }
}

static const char *code_for_error(const KvsError *err)
{
    switch (err->code) {
    case KVS_ERR_VALIDATION:
        return "validation_error";
    case KVS_ERR_NOT_FOUND:
        return "not_found";
    case KVS_ERR_CORRUPT:
        return "snapshot_corrupt";
    case KVS_ERR_WRITE:
        return "snapshot_write_error";
    case KVS_ERR_SNAPSHOT:
    case KVS_ERR_IO:
        return "snapshot_error";
    default:
        return "internal_error";
    }
}

static int hex_digit(int ch)
{
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return ch - 'a' + 10;
    }
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;
    }
    return -1;
}

static size_t url_decode(const char *source, char *target, size_t target_size)
{
    size_t input = 0;
    size_t output = 0;

    if (target_size == 0) {
        return 0;
    }
    while (source[input] != '\0' && output + 1 < target_size) {
        if (source[input] == '%' && source[input + 1] != '\0' &&
            source[input + 2] != '\0') {
            int high = hex_digit((unsigned char)source[input + 1]);
            int low = hex_digit((unsigned char)source[input + 2]);
            if (high >= 0 && low >= 0) {
                target[output++] = (char)((high << 4) | low);
                input += 3;
                continue;
            }
        }
        target[output++] = source[input++];
    }
    target[output] = '\0';
    return output;
}

static int send_response(KvsSocket socket, int status, const char *content_type,
                         const char *body, size_t body_length,
                         const char *extra_name, const char *extra_value)
{
    KvsBuffer header;
    KvsError error;
    char length_text[32];
    int result = -1;

    kvs_buf_init(&header);
    kvs_format_u64(body_length, length_text, sizeof(length_text));

    if (kvs_buf_printf(&header, "HTTP/1.1 %d %s\r\n", status,
                       status_text(status)) != 0) {
        goto done;
    }
    if (content_type != NULL &&
        kvs_buf_printf(&header, "Content-Type: %s\r\n", content_type) != 0) {
        goto done;
    }
    if (kvs_buf_printf(&header, "Content-Length: %s\r\n", length_text) != 0) {
        goto done;
    }
    if (kvs_buf_append_str(&header,
                           "Cache-Control: no-store\r\n"
                           "X-Content-Type-Options: nosniff\r\n"
                           "Referrer-Policy: no-referrer\r\n") != 0) {
        goto done;
    }
    if (extra_name != NULL && extra_value != NULL &&
        kvs_buf_printf(&header, "%s: %s\r\n", extra_name, extra_value) != 0) {
        goto done;
    }
    if (kvs_buf_append_str(&header, "Connection: close\r\n\r\n") != 0) {
        goto done;
    }

    kvs_error_clear(&error);
    if (kvs_socket_write_all(socket, header.data, header.length, &error) != 0) {
        goto done;
    }
    if (body_length > 0 &&
        kvs_socket_write_all(socket, body, body_length, &error) != 0) {
        goto done;
    }
    result = 0;

done:
    kvs_buf_free(&header);
    return result;
}

static void send_json(KvsSocket socket, int status, const KvsBuffer *body)
{
    send_response(socket, status, "application/json; charset=utf-8",
                  body->data == NULL ? "" : body->data, body->length, NULL,
                  NULL);
}

static void send_error_json(KvsSocket socket, int status, const char *code,
                            const char *message)
{
    KvsBuffer body;

    kvs_buf_init(&body);
    if (kvs_buf_append_str(&body, "{\"ok\":false,\"error\":{\"code\":") == 0 &&
        kvs_json_append_string(&body, code, strlen(code)) == 0 &&
        kvs_buf_append_str(&body, ",\"message\":") == 0 &&
        kvs_json_append_string(&body, message, strlen(message)) == 0 &&
        kvs_buf_append_str(&body, "}}") == 0) {
        send_json(socket, status, &body);
    }
    kvs_buf_free(&body);
}

static void send_api_error(KvsSocket socket, const KvsError *error)
{
    int status = status_for_error(error);
    const char *message = error->message[0] != '\0'
                              ? error->message
                              : "An unexpected error occurred.";

    if (error->code == KVS_ERR_NOMEM) {
        message = "Out of memory.";
    } else if (error->code == KVS_ERR_INTERNAL) {
        message = "An unexpected error occurred.";
    }
    send_error_json(socket, status, code_for_error(error), message);
}

static int append_snapshot_info(KvsBuffer *buffer,
                                const KvSnapshotInfo *info)
{
    char created[64];

    kvs_platform_format_iso8601(info->created_at_us, created, sizeof(created));
    if (kvs_buf_append_str(buffer, "{\"name\":") != 0 ||
        kvs_json_append_string(buffer, info->name, strlen(info->name)) != 0 ||
        kvs_buf_append_str(buffer, ",\"size_bytes\":") != 0 ||
        kvs_buf_append_u64(buffer, info->size) != 0 ||
        kvs_buf_append_str(buffer, ",\"created_at\":") != 0 ||
        kvs_json_append_string(buffer, created, strlen(created)) != 0 ||
        kvs_buf_append_str(buffer, ",\"entries\":") != 0 ||
        kvs_buf_append_u64(buffer, info->entries) != 0 ||
        kvs_buf_append_str(buffer, ",\"valid\":") != 0 ||
        kvs_buf_append_str(buffer, info->valid ? "true" : "false") != 0) {
        return -1;
    }
    return kvs_buf_append_char(buffer, '}');
}

static int append_cleaned_temp_files(KvsBuffer *buffer,
                                     const KvSnapshotManager *manager)
{
    size_t index;

    if (kvs_buf_append_char(buffer, '[') != 0) {
        return -1;
    }
    for (index = 0; index < manager->cleaned_count; index++) {
        if (index > 0 && kvs_buf_append_char(buffer, ',') != 0) {
            return -1;
        }
        if (kvs_json_append_string(buffer, manager->cleaned_temp_files[index],
                                   strlen(manager->cleaned_temp_files[index])) !=
            0) {
            return -1;
        }
    }
    return kvs_buf_append_char(buffer, ']');
}

static int serve_static(KvsServer *server, KvsSocket socket,
                        const char *path)
{
    const char *filename = NULL;
    const char *content_type = NULL;
    char full_path[4096];
    unsigned char *body = NULL;
    size_t body_length = 0;
    KvsError error;
    int written;

    if (strcmp(path, "/favicon.ico") == 0) {
        send_response(socket, 204, "image/x-icon", "", 0, NULL, NULL);
        return 204;
    }

    if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
        filename = "index.html";
        content_type = "text/html; charset=utf-8";
    } else if (strcmp(path, "/app.js") == 0) {
        filename = "app.js";
        content_type = "text/javascript; charset=utf-8";
    } else if (strcmp(path, "/style.css") == 0) {
        filename = "style.css";
        content_type = "text/css; charset=utf-8";
    }

    if (filename == NULL) {
        send_error_json(socket, 404, "not_found", "Page not found.");
        return 404;
    }

    written = snprintf(full_path, sizeof(full_path), "%s/%s", server->web_root,
                       filename);
    if (written < 0 || (size_t)written >= sizeof(full_path)) {
        send_error_json(socket, 500, "static_error",
                        "Dashboard file is missing.");
        return 500;
    }

    kvs_error_clear(&error);
    if (kvs_platform_read_file(full_path, &body, &body_length, &error) != 0) {
        send_error_json(socket, 500, "static_error",
                        "Dashboard file is missing.");
        return 500;
    }

    if (send_response(socket, 200, content_type, (const char *)body,
                      body_length,
                      strcmp(content_type, "text/html; charset=utf-8") == 0
                          ? "Content-Security-Policy"
                          : NULL,
                      strcmp(content_type, "text/html; charset=utf-8") == 0
                          ? KVS_CSP
                          : NULL) != 0) {
        free(body);
        return 500;
    }
    free(body);
    return 200;
}

static int handle_get(KvsServer *server, KvsSocket socket,
                      const HttpRequest *request)
{
    const char *path = request->path;
    KvsError error;

    if (strncmp(path, "/api/", 5) != 0) {
        return serve_static(server, socket, path);
    }

    kvs_error_clear(&error);

    if (strcmp(path, "/api/health") == 0) {
        KvsBuffer body;
        kvs_buf_init(&body);
        if (kvs_buf_printf(&body,
                           "{\"ok\":true,\"status\":\"ok\",\"version\":\"%s\"}",
                           KVS_VERSION) != 0) {
            kvs_buf_free(&body);
            send_error_json(socket, 500, "internal_error", "Out of memory.");
            return 500;
        }
        send_json(socket, 200, &body);
        kvs_buf_free(&body);
        return 200;
    }

    if (strcmp(path, "/api/status") == 0) {
        KvSnapshotList snapshots;
        KvsBuffer body;
        int64_t uptime;

        if (kvs_snapshot_manager_list(server->snapshots, &snapshots,
                                      &error) != 0) {
            send_api_error(socket, &error);
            return status_for_error(&error);
        }
        kvs_buf_init(&body);
        uptime = (kvs_platform_now_us() - server->started_at_us) / 1000000;
        if (uptime < 0) {
            uptime = 0;
        }
        if (kvs_buf_append_str(&body, "{\"ok\":true,\"version\":\"") != 0 ||
            kvs_buf_append_str(&body, KVS_VERSION) != 0 ||
            kvs_buf_append_str(&body, "\",\"entries\":") != 0 ||
            kvs_buf_append_u64(&body, kvs_store_count(server->store)) != 0 ||
            kvs_buf_append_str(&body, ",\"snapshots\":") != 0 ||
            kvs_buf_append_u64(&body, snapshots.count) != 0 ||
            kvs_buf_append_str(&body, ",\"latest_snapshot\":") != 0) {
            goto status_out_of_memory;
        }
        if (snapshots.count > 0) {
            if (append_snapshot_info(&body, &snapshots.items[0]) != 0) {
                goto status_out_of_memory;
            }
        } else if (kvs_buf_append_str(&body, "null") != 0) {
            goto status_out_of_memory;
        }
        if (kvs_buf_append_str(&body, ",\"data_dir\":") != 0 ||
            kvs_json_append_string(&body, server->snapshots->directory,
                                   strlen(server->snapshots->directory)) != 0 ||
            kvs_buf_append_str(&body, ",\"uptime_seconds\":") != 0 ||
            kvs_buf_append_i64(&body, uptime) != 0 ||
            kvs_buf_append_str(&body, ",\"cleaned_temp_files\":") != 0 ||
            append_cleaned_temp_files(&body, server->snapshots) != 0 ||
            kvs_buf_append_char(&body, '}') != 0) {
            goto status_out_of_memory;
        }
        send_json(socket, 200, &body);
        kvs_buf_free(&body);
        kvs_snapshot_list_free(&snapshots);
        return 200;

    status_out_of_memory:
        kvs_buf_free(&body);
        kvs_snapshot_list_free(&snapshots);
        send_error_json(socket, 500, "internal_error", "Out of memory.");
        return 500;
    }

    if (strcmp(path, "/api/entries") == 0) {
        KvItem *items = NULL;
        size_t count = 0;
        size_t index;
        KvsBuffer body;

        if (kvs_store_items_sorted(server->store, &items, &count, &error) != 0) {
            send_api_error(socket, &error);
            return status_for_error(&error);
        }
        kvs_buf_init(&body);
        if (kvs_buf_append_str(&body, "{\"ok\":true,\"count\":") != 0 ||
            kvs_buf_append_u64(&body, count) != 0 ||
            kvs_buf_append_str(&body, ",\"entries\":[") != 0) {
            goto entries_out_of_memory;
        }
        for (index = 0; index < count; index++) {
            if (index > 0 && kvs_buf_append_char(&body, ',') != 0) {
                goto entries_out_of_memory;
            }
            if (kvs_buf_append_str(&body, "{\"key\":") != 0 ||
                kvs_json_append_string(&body, items[index].key,
                                       items[index].key_length) != 0 ||
                kvs_buf_append_str(&body, ",\"value\":") != 0 ||
                kvs_json_append_string(&body, items[index].value,
                                       items[index].value_length) != 0 ||
                kvs_buf_append_char(&body, '}') != 0) {
                goto entries_out_of_memory;
            }
        }
        if (kvs_buf_append_str(&body, "]}") != 0) {
            goto entries_out_of_memory;
        }
        send_json(socket, 200, &body);
        kvs_buf_free(&body);
        kvs_store_items_free(items, count);
        return 200;

    entries_out_of_memory:
        kvs_buf_free(&body);
        kvs_store_items_free(items, count);
        send_error_json(socket, 500, "internal_error", "Out of memory.");
        return 500;
    }

    {
        const char *prefix = "/api/entries/";
        if (strncmp(path, prefix, strlen(prefix)) == 0) {
            char key[2048];
            size_t key_length;
            char *value = NULL;
            size_t value_length = 0;
            KvsBuffer body;

            key_length = url_decode(path + strlen(prefix), key, sizeof(key));
            if (key_length == 0) {
                send_error_json(socket, 400, "validation_error",
                                "Key is required.");
                return 400;
            }
            if (kvs_store_get(server->store, key, key_length, &value,
                              &value_length, &error) != 0) {
                send_api_error(socket, &error);
                return status_for_error(&error);
            }
            kvs_buf_init(&body);
            if (kvs_buf_append_str(&body, "{\"ok\":true,\"key\":") != 0 ||
                kvs_json_append_string(&body, key, key_length) != 0 ||
                kvs_buf_append_str(&body, ",\"value\":") != 0 ||
                kvs_json_append_string(&body, value, value_length) != 0 ||
                kvs_buf_append_char(&body, '}') != 0) {
                free(value);
                kvs_buf_free(&body);
                send_error_json(socket, 500, "internal_error",
                                "Out of memory.");
                return 500;
            }
            send_json(socket, 200, &body);
            kvs_buf_free(&body);
            free(value);
            return 200;
        }
    }

    if (strcmp(path, "/api/snapshots") == 0) {
        KvSnapshotList snapshots;
        KvsBuffer body;
        size_t index;

        if (kvs_snapshot_manager_list(server->snapshots, &snapshots,
                                      &error) != 0) {
            send_api_error(socket, &error);
            return status_for_error(&error);
        }
        kvs_buf_init(&body);
        if (kvs_buf_append_str(&body, "{\"ok\":true,\"count\":") != 0 ||
            kvs_buf_append_u64(&body, snapshots.count) != 0 ||
            kvs_buf_append_str(&body, ",\"snapshots\":[") != 0) {
            goto snapshots_out_of_memory;
        }
        for (index = 0; index < snapshots.count; index++) {
            if (index > 0 && kvs_buf_append_char(&body, ',') != 0) {
                goto snapshots_out_of_memory;
            }
            if (append_snapshot_info(&body, &snapshots.items[index]) != 0) {
                goto snapshots_out_of_memory;
            }
        }
        if (kvs_buf_append_str(&body, "]}") != 0) {
            goto snapshots_out_of_memory;
        }
        send_json(socket, 200, &body);
        kvs_buf_free(&body);
        kvs_snapshot_list_free(&snapshots);
        return 200;

    snapshots_out_of_memory:
        kvs_buf_free(&body);
        kvs_snapshot_list_free(&snapshots);
        send_error_json(socket, 500, "internal_error", "Out of memory.");
        return 500;
    }

    send_error_json(socket, 404, "not_found", "API endpoint not found.");
    return 404;
}

static int read_json_body(const HttpRequest *request, KvsJsonObject *object,
                          KvsError *error)
{
    if (request->body_length == 0) {
        kvs_error_set(error, KVS_ERR_VALIDATION,
                      "A JSON request body is required.");
        return -1;
    }
    return kvs_json_parse_object(request->body, request->body_length, object,
                                 error);
}

static int handle_post(KvsServer *server, KvsSocket socket,
                       const HttpRequest *request)
{
    const char *path = request->path;
    KvsError error;

    if (strncmp(path, "/api/", 5) != 0) {
        send_error_json(socket, 404, "not_found", "API endpoint not found.");
        return 404;
    }

    kvs_error_clear(&error);

    if (strcmp(path, "/api/entries") == 0) {
        KvsJsonObject object;
        const KvsJsonField *key;
        const KvsJsonField *value;
        int created = 0;
        int status;
        KvsBuffer body;

        if (read_json_body(request, &object, &error) != 0) {
            if (error.code == KVS_ERR_NOMEM) {
                send_api_error(socket, &error);
                return 500;
            }
            send_error_json(socket, 400, "bad_request", error.message);
            return 400;
        }
        key = kvs_json_get(&object, "key");
        value = kvs_json_get(&object, "value");
        if (key == NULL || value == NULL) {
            kvs_json_object_free(&object);
            send_error_json(socket, 400, "validation_error",
                            "Both 'key' and 'value' are required.");
            return 400;
        }
        if (!key->is_string) {
            kvs_json_object_free(&object);
            send_error_json(socket, 400, "validation_error",
                            "Key must be a string.");
            return 400;
        }
        if (!value->is_string) {
            kvs_json_object_free(&object);
            send_error_json(socket, 400, "validation_error",
                            "Value must be a string.");
            return 400;
        }
        if (kvs_store_set(server->store, key->value, key->value_length,
                          value->value, value->value_length, &created,
                          &error) != 0) {
            kvs_json_object_free(&object);
            send_api_error(socket, &error);
            return status_for_error(&error);
        }
        status = created ? 201 : 200;
        kvs_buf_init(&body);
        if (kvs_buf_append_str(&body, "{\"ok\":true,\"created\":") != 0 ||
            kvs_buf_append_str(&body, created ? "true" : "false") != 0 ||
            kvs_buf_append_str(&body, ",\"key\":") != 0 ||
            kvs_json_append_string(&body, key->value, key->value_length) != 0 ||
            kvs_buf_append_str(&body, ",\"value\":") != 0 ||
            kvs_json_append_string(&body, value->value,
                                   value->value_length) != 0 ||
            kvs_buf_append_char(&body, '}') != 0) {
            kvs_buf_free(&body);
            kvs_json_object_free(&object);
            send_error_json(socket, 500, "internal_error", "Out of memory.");
            return 500;
        }
        send_json(socket, status, &body);
        kvs_buf_free(&body);
        kvs_json_object_free(&object);
        return status;
    }

    if (strcmp(path, "/api/snapshots") == 0) {
        KvSnapshotInfo info;
        KvsBuffer body;

        if (kvs_snapshot_manager_create(server->snapshots, server->store,
                                        &info, &error) != 0) {
            send_api_error(socket, &error);
            return status_for_error(&error);
        }
        kvs_buf_init(&body);
        if (kvs_buf_append_str(&body, "{\"ok\":true,\"snapshot\":") != 0 ||
            append_snapshot_info(&body, &info) != 0 ||
            kvs_buf_append_char(&body, '}') != 0) {
            kvs_buf_free(&body);
            send_error_json(socket, 500, "internal_error", "Out of memory.");
            return 500;
        }
        send_json(socket, 201, &body);
        kvs_buf_free(&body);
        return 201;
    }

    if (strcmp(path, "/api/restore") == 0) {
        KvsJsonObject object;
        const KvsJsonField *file;
        KvSnapshotInfo info;
        KvsBuffer body;
        int status;

        if (read_json_body(request, &object, &error) != 0) {
            if (error.code == KVS_ERR_NOMEM) {
                send_api_error(socket, &error);
                return 500;
            }
            send_error_json(socket, 400, "bad_request", error.message);
            return 400;
        }
        file = kvs_json_get(&object, "file");
        if (file == NULL) {
            file = kvs_json_get(&object, "name");
        }
        if (file == NULL || !file->is_string || file->value_length == 0 ||
            memchr(file->value, '\0', file->value_length) != NULL) {
            kvs_json_object_free(&object);
            send_error_json(
                socket, 400, "validation_error",
                "The 'file' field with a snapshot name is required.");
            return 400;
        }
        if (kvs_snapshot_manager_restore(server->snapshots, server->store,
                                         file->value, &info, &error) != 0) {
            kvs_json_object_free(&object);
            send_api_error(socket, &error);
            return status_for_error(&error);
        }
        kvs_buf_init(&body);
        if (kvs_buf_append_str(&body, "{\"ok\":true,\"restored\":") != 0 ||
            append_snapshot_info(&body, &info) != 0 ||
            kvs_buf_append_str(&body, ",\"entries\":") != 0 ||
            kvs_buf_append_u64(&body, kvs_store_count(server->store)) != 0 ||
            kvs_buf_append_char(&body, '}') != 0) {
            kvs_buf_free(&body);
            kvs_json_object_free(&object);
            send_error_json(socket, 500, "internal_error", "Out of memory.");
            return 500;
        }
        status = 200;
        send_json(socket, status, &body);
        kvs_buf_free(&body);
        kvs_json_object_free(&object);
        return status;
    }

    send_error_json(socket, 404, "not_found", "API endpoint not found.");
    return 404;
}

static int handle_delete(KvsServer *server, KvsSocket socket,
                         const HttpRequest *request)
{
    const char *prefix = "/api/entries/";
    const char *path = request->path;
    KvsError error;
    char key[2048];
    size_t key_length;
    int deleted = 0;
    KvsBuffer body;

    if (strncmp(path, prefix, strlen(prefix)) != 0) {
        send_error_json(socket, 404, "not_found", "API endpoint not found.");
        return 404;
    }
    key_length = url_decode(path + strlen(prefix), key, sizeof(key));
    if (key_length == 0) {
        send_error_json(socket, 400, "validation_error", "Key is required.");
        return 400;
    }
    kvs_error_clear(&error);
    if (kvs_store_delete(server->store, key, key_length, &deleted,
                         &error) != 0) {
        send_api_error(socket, &error);
        return status_for_error(&error);
    }
    if (!deleted) {
        char message[320];
        snprintf(message, sizeof(message), "Key not found: %.*s",
                 (int)key_length, key);
        send_error_json(socket, 404, "not_found", message);
        return 404;
    }
    kvs_buf_init(&body);
    if (kvs_buf_append_str(&body, "{\"ok\":true,\"deleted\":") != 0 ||
        kvs_json_append_string(&body, key, key_length) != 0 ||
        kvs_buf_append_char(&body, '}') != 0) {
        kvs_buf_free(&body);
        send_error_json(socket, 500, "internal_error", "Out of memory.");
        return 500;
    }
    send_json(socket, 200, &body);
    kvs_buf_free(&body);
    return 200;
}

static void server_log(KvsServer *server, const char *method,
                       const char *path, int status)
{
    if (strncmp(path, "/api/", 5) != 0) {
        return;
    }
    kvs_mutex_lock(&server->log_lock);
    printf("[api] %s %s %d\n", method, path, status);
    fflush(stdout);
    kvs_mutex_unlock(&server->log_lock);
}

static void handle_request(KvsServer *server, KvsSocket socket,
                           const HttpRequest *request)
{
    int status;

    if (strcmp(request->method, "GET") == 0) {
        status = handle_get(server, socket, request);
    } else if (strcmp(request->method, "POST") == 0) {
        status = handle_post(server, socket, request);
    } else if (strcmp(request->method, "DELETE") == 0) {
        status = handle_delete(server, socket, request);
    } else if (strcmp(request->method, "PUT") == 0) {
        send_error_json(socket, 405, "method_not_allowed",
                        "Use POST /api/entries.");
        status = 405;
    } else {
        send_error_json(socket, 405, "method_not_allowed",
                        "Method not allowed.");
        status = 405;
    }
    server_log(server, request->method, request->path, status);
}

static int find_header_end(const char *data, size_t length, size_t *end)
{
    size_t index;

    for (index = 0; index + 3 < length; index++) {
        if (data[index] == '\r' && data[index + 1] == '\n' &&
            data[index + 2] == '\r' && data[index + 3] == '\n') {
            *end = index + 4;
            return 1;
        }
    }
    for (index = 0; index + 1 < length; index++) {
        if (data[index] == '\n' && data[index + 1] == '\n') {
            *end = index + 2;
            return 1;
        }
    }
    return 0;
}

static int parse_content_length(const char *text, size_t *value)
{
    uint64_t result = 0;
    int saw_digit = 0;

    while (*text == ' ' || *text == '\t') {
        text++;
    }
    while (*text >= '0' && *text <= '9') {
        saw_digit = 1;
        result = result * 10 + (uint64_t)(*text - '0');
        if (result > (uint64_t)SIZE_MAX) {
            return 0;
        }
        text++;
    }
    while (*text == ' ' || *text == '\t') {
        text++;
    }
    if (!saw_digit || *text != '\0') {
        return 0;
    }
    *value = (size_t)result;
    return 1;
}

static int read_request(KvsSocket socket, HttpRequest *request,
                        int *error_status, const char **error_code,
                        char *error_message, size_t error_message_size)
{
    KvsBuffer raw;
    KvsError io_error;
    char chunk[1024];
    size_t header_end = 0;
    int found = 0;
    char *header_copy = NULL;
    size_t content_length = 0;
    size_t body_in_buffer;
    unsigned char *body = NULL;
    int result = -1;

    memset(request, 0, sizeof(*request));
    kvs_buf_init(&raw);
    kvs_error_clear(&io_error);

    while (!found) {
        int received = kvs_socket_read(socket, chunk, sizeof(chunk), &io_error);
        if (received < 0) {
            *error_status = 400;
            *error_code = "bad_request";
            snprintf(error_message, error_message_size,
                     "Could not read request.");
            goto done;
        }
        if (received == 0) {
            *error_status = 400;
            *error_code = "bad_request";
            snprintf(error_message, error_message_size,
                     "Request ended before the headers were complete.");
            goto done;
        }
        if (kvs_buf_append(&raw, chunk, (size_t)received) != 0) {
            *error_status = 500;
            *error_code = "internal_error";
            snprintf(error_message, error_message_size, "Out of memory.");
            goto done;
        }
        if (raw.length > KVS_MAX_HEADER_BYTES) {
            *error_status = 400;
            *error_code = "bad_request";
            snprintf(error_message, error_message_size,
                     "Request headers are too large.");
            goto done;
        }
        found = find_header_end(raw.data, raw.length, &header_end);
    }

    header_copy = kvs_strndup(raw.data, header_end);
    if (header_copy == NULL) {
        *error_status = 500;
        *error_code = "internal_error";
        snprintf(error_message, error_message_size, "Out of memory.");
        goto done;
    }

    {
        char *line_end = strstr(header_copy, "\r\n");
        size_t line_separator = 2;
        char *first_space;
        char *second_space;
        char *query;
        char *cursor;

        if (line_end == NULL) {
            line_end = strchr(header_copy, '\n');
            line_separator = 1;
        }
        if (line_end == NULL) {
            *error_status = 400;
            *error_code = "bad_request";
            snprintf(error_message, error_message_size,
                     "Malformed request line.");
            goto done;
        }
        *line_end = '\0';
        first_space = strchr(header_copy, ' ');
        second_space = first_space == NULL ? NULL : strchr(first_space + 1, ' ');
        if (first_space == NULL || second_space == NULL) {
            *error_status = 400;
            *error_code = "bad_request";
            snprintf(error_message, error_message_size,
                     "Malformed request line.");
            goto done;
        }
        *first_space = '\0';
        *second_space = '\0';

        if (strncmp(second_space + 1, "HTTP/1.", 7) != 0) {
            *error_status = 400;
            *error_code = "bad_request";
            snprintf(error_message, error_message_size,
                     "Unsupported HTTP version.");
            goto done;
        }
        if (strlen(header_copy) >= sizeof(request->method) ||
            strlen(first_space + 1) >= sizeof(request->target)) {
            *error_status = 400;
            *error_code = "bad_request";
            snprintf(error_message, error_message_size,
                     "Request target is too long.");
            goto done;
        }
        snprintf(request->method, sizeof(request->method), "%s", header_copy);
        snprintf(request->target, sizeof(request->target), "%s",
                 first_space + 1);
        snprintf(request->path, sizeof(request->path), "%s",
                 first_space + 1);
        query = strchr(request->path, '?');
        if (query != NULL) {
            *query = '\0';
        }
        if (request->path[0] != '/') {
            *error_status = 400;
            *error_code = "bad_request";
            snprintf(error_message, error_message_size,
                     "Request target must start with '/'.");
            goto done;
        }

        cursor = line_end + line_separator;
        while (*cursor != '\0') {
            char *next = strstr(cursor, "\r\n");
            size_t separator = 2;
            if (next == NULL) {
                next = strchr(cursor, '\n');
                separator = 1;
            }
            if (next == NULL) {
                break;
            }
            *next = '\0';
            if (cursor[0] != '\0' &&
                kvs_ascii_strncasecmp(cursor, "Content-Length:", 15) == 0) {
                if (!parse_content_length(cursor + 15, &content_length)) {
                    *error_status = 400;
                    *error_code = "bad_request";
                    snprintf(error_message, error_message_size,
                             "Invalid Content-Length.");
                    goto done;
                }
            }
            cursor = next + separator;
        }
    }

    free(header_copy);
    header_copy = NULL;

    if (content_length > KVS_MAX_BODY_BYTES) {
        *error_status = 413;
        *error_code = "body_too_large";
        snprintf(error_message, error_message_size,
                 "Request body is too large.");
        goto done;
    }

    body_in_buffer = raw.length - header_end;
    if (content_length > 0) {
        size_t copied = body_in_buffer < content_length ? body_in_buffer
                                                        : content_length;
        size_t have = copied;

        body = (unsigned char *)malloc(content_length + 1);
        if (body == NULL) {
            *error_status = 500;
            *error_code = "internal_error";
            snprintf(error_message, error_message_size, "Out of memory.");
            goto done;
        }
        if (copied > 0) {
            memcpy(body, raw.data + header_end, copied);
        }
        while (have < content_length) {
            int received = kvs_socket_read(socket, body + have,
                                           content_length - have, &io_error);
            if (received <= 0) {
                *error_status = 400;
                *error_code = "bad_request";
                snprintf(error_message, error_message_size,
                         "Request body ended early.");
                goto done;
            }
            have += (size_t)received;
        }
        body[content_length] = '\0';
        request->body = (char *)body;
        request->body_length = content_length;
        body = NULL;
    }

    result = 0;

done:
    free(header_copy);
    free(body);
    kvs_buf_free(&raw);
    return result;
}

static void *connection_thread(void *argument)
{
    Connection *connection = (Connection *)argument;
    KvsServer *server = connection->server;
    HttpRequest request;
    int status;
    const char *code;
    char message[256];

    if (read_request(connection->socket, &request, &status, &code, message,
                     sizeof(message)) != 0) {
        send_error_json(connection->socket, status, code, message);
    } else {
        handle_request(server, connection->socket, &request);
        free(request.body);
    }

    kvs_socket_close(connection->socket);
    kvs_mutex_lock(&server->connection_lock);
    server->active_connections--;
    kvs_mutex_unlock(&server->connection_lock);
    free(connection);
    return NULL;
}

KvsServer *kvs_server_create(KvStore *store, KvSnapshotManager *snapshots,
                             const char *host, int port, const char *web_root,
                             KvsError *err)
{
    KvsServer *server = (KvsServer *)calloc(1, sizeof(KvsServer));

    if (server == NULL) {
        kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
        return NULL;
    }
    server->store = store;
    server->snapshots = snapshots;
    server->port = port;
    server->listener.handle = KVS_SOCKET_INVALID;
    server->started_at_us = kvs_platform_now_us();
    snprintf(server->host, sizeof(server->host), "%s",
             host == NULL || host[0] == '\0' ? "127.0.0.1" : host);
    server->web_root = kvs_strdup(
        web_root == NULL || web_root[0] == '\0' ? "web" : web_root);
    if (server->web_root == NULL) {
        kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
        free(server);
        return NULL;
    }
    if (kvs_mutex_init(&server->log_lock, err) != 0) {
        free(server->web_root);
        free(server);
        return NULL;
    }
    if (kvs_mutex_init(&server->connection_lock, err) != 0) {
        kvs_mutex_destroy(&server->log_lock);
        free(server->web_root);
        free(server);
        return NULL;
    }
    return server;
}

int kvs_server_start(KvsServer *server, KvsError *err)
{
    char bound_host[128];
    int bound_port = server->port;

    if (kvs_socket_system_init(err) != 0) {
        return -1;
    }
    server->socket_initialized = 1;
    if (kvs_socket_listen(server->host, server->port, &server->listener,
                          bound_host, sizeof(bound_host), &bound_port,
                          err) != 0) {
        kvs_socket_system_cleanup();
        server->socket_initialized = 0;
        return -1;
    }
    server->listener_open = 1;
    server->port = bound_port;
    snprintf(server->host, sizeof(server->host), "%s", bound_host);
    return 0;
}

void kvs_server_serve(KvsServer *server)
{
    while (!server->stop && !kvs_platform_stop_requested()) {
        int ready = kvs_socket_wait_readable(server->listener, 200);
        if (ready < 0) {
            if (server->stop || kvs_platform_stop_requested()) {
                break;
            }
            kvs_platform_sleep_ms(50);
            continue;
        }
        if (ready == 0) {
            continue;
        }

        {
            KvsSocket client;
            KvsError error;
            Connection *connection;
            KvsThread thread;

            kvs_error_clear(&error);
            if (kvs_socket_accept(server->listener, &client, &error) != 0) {
                if (server->stop || kvs_platform_stop_requested()) {
                    break;
                }
                continue;
            }

            connection = (Connection *)malloc(sizeof(Connection));
            if (connection == NULL) {
                kvs_socket_close(client);
                continue;
            }
            connection->server = server;
            connection->socket = client;

            kvs_mutex_lock(&server->connection_lock);
            server->active_connections++;
            kvs_mutex_unlock(&server->connection_lock);

            if (kvs_thread_create(&thread, connection_thread, connection,
                                  &error) != 0) {
                kvs_mutex_lock(&server->connection_lock);
                server->active_connections--;
                kvs_mutex_unlock(&server->connection_lock);
                kvs_socket_close(client);
                free(connection);
                continue;
            }
            kvs_thread_detach(&thread);
        }
    }
}

void kvs_server_stop(KvsServer *server)
{
    int attempts;

    if (server == NULL) {
        return;
    }
    server->stop = 1;
    if (server->listener_open) {
        kvs_socket_close(server->listener);
        server->listener.handle = KVS_SOCKET_INVALID;
        server->listener_open = 0;
    }

    for (attempts = 0; attempts < 1000; attempts++) {
        int active;
        kvs_mutex_lock(&server->connection_lock);
        active = server->active_connections;
        kvs_mutex_unlock(&server->connection_lock);
        if (active == 0) {
            break;
        }
        kvs_platform_sleep_ms(10);
    }
}

void kvs_server_free(KvsServer *server)
{
    if (server == NULL) {
        return;
    }
    kvs_server_stop(server);
    if (server->socket_initialized) {
        kvs_socket_system_cleanup();
    }
    kvs_mutex_destroy(&server->log_lock);
    kvs_mutex_destroy(&server->connection_lock);
    free(server->web_root);
    free(server);
}

int kvs_server_port(const KvsServer *server)
{
    return server->port;
}

const char *kvs_server_host(const KvsServer *server)
{
    return server->host;
}
