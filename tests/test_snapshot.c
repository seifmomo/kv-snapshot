#include "test_main.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "error.h"
#include "hashmap.h"
#include "platform.h"
#include "sha256.h"
#include "snapshot.h"
#include "store.h"

static void write_u16_be(unsigned char *target, unsigned int value)
{
    target[0] = (unsigned char)(value >> 8);
    target[1] = (unsigned char)value;
}

static void write_u32_be(unsigned char *target, unsigned long value)
{
    target[0] = (unsigned char)(value >> 24);
    target[1] = (unsigned char)(value >> 16);
    target[2] = (unsigned char)(value >> 8);
    target[3] = (unsigned char)value;
}

static size_t build_header(unsigned char *buffer, const char *magic,
                           unsigned char version, unsigned long count)
{
    memcpy(buffer, magic, 4);
    buffer[4] = version;
    buffer[5] = 0;
    buffer[6] = 0;
    buffer[7] = 0;
    write_u32_be(buffer + 8, count);
    return 12;
}

static size_t build_entry_header(unsigned char *buffer, unsigned int key_length,
                                 unsigned long value_length)
{
    write_u16_be(buffer, key_length);
    write_u32_be(buffer + 2, value_length);
    return 6;
}

static unsigned char *with_checksum(const unsigned char *body,
                                    size_t body_length)
{
    unsigned char *data = (unsigned char *)malloc(body_length + 32);

    if (data == NULL) {
        return NULL;
    }
    if (body_length > 0) {
        memcpy(data, body, body_length);
    }
    kvs_sha256(data, body_length, data + body_length);
    return data;
}

static int maps_equal(const KvMap *left, const KvMap *right)
{
    size_t bucket;

    if (left->count != right->count) {
        return 0;
    }
    for (bucket = 0; bucket < left->bucket_count; bucket++) {
        const KvEntry *entry = left->buckets[bucket];
        while (entry != NULL) {
            const KvEntry *other =
                kvs_map_get(right, entry->key, entry->key_length);
            if (other == NULL || other->value_length != entry->value_length ||
                memcmp(other->value, entry->value, entry->value_length) != 0) {
                return 0;
            }
            entry = entry->next;
        }
    }
    return 1;
}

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

static void test_round_trip(void)
{
    KvMap map;
    KvMap decoded;
    KvsError error;
    unsigned char *data = NULL;
    size_t length = 0;

    kvs_test_begin("in-memory round trip");
    kvs_error_clear(&error);
    kvs_map_init(&map);
    kvs_map_init(&decoded);
    CHECK_INT(kvs_map_set(&map, "alpha", 5, "one", 3, NULL, &error), 0);
    CHECK_INT(kvs_map_set(&map, "beta", 4, "two", 3, NULL, &error), 0);
    CHECK_INT(kvs_map_set(&map, "empty", 5, "", 0, NULL, &error), 0);
    CHECK_INT(kvs_snapshot_encode(&map, &data, &length, &error), 0);
    CHECK(length >= 44);
    CHECK(data != NULL && memcmp(data, "KVSN", 4) == 0);
    CHECK(data != NULL && data[4] == 1);
    CHECK_INT(kvs_snapshot_decode(data, length, &decoded, &error), 0);
    CHECK(maps_equal(&map, &decoded));
    free(data);
    kvs_map_free(&decoded);
    kvs_map_free(&map);
    kvs_test_end();
}

static void test_empty_round_trip(void)
{
    KvMap map;
    KvMap decoded;
    KvsError error;
    unsigned char *data = NULL;
    size_t length = 0;

    kvs_test_begin("empty snapshot round trip");
    kvs_error_clear(&error);
    kvs_map_init(&map);
    kvs_map_init(&decoded);
    CHECK_INT(kvs_snapshot_encode(&map, &data, &length, &error), 0);
    CHECK_INT(length, 44);
    CHECK_INT(kvs_snapshot_decode(data, length, &decoded, &error), 0);
    CHECK_INT(decoded.count, 0);
    free(data);
    kvs_map_free(&decoded);
    kvs_map_free(&map);
    kvs_test_end();
}

static void test_unicode_round_trip(void)
{
    KvMap map;
    KvMap decoded;
    KvsError error;
    unsigned char *data = NULL;
    size_t length = 0;
    const char *key = "\xD8\xA7\xD8\xB3\xD9\x85";
    const char *value = "\xD9\x82\xD9\x8A\xD9\x85\xD8\xA9";

    kvs_test_begin("unicode round trip");
    kvs_error_clear(&error);
    kvs_map_init(&map);
    kvs_map_init(&decoded);
    CHECK_INT(kvs_map_set(&map, key, strlen(key), value, strlen(value), NULL,
                          &error),
              0);
    CHECK_INT(kvs_map_set(&map, "emoji", 5, "\xF0\x9F\x94\x90\xF0\x9F\x9A\x80", 8,
                          NULL, &error),
              0);
    CHECK_INT(kvs_snapshot_encode(&map, &data, &length, &error), 0);
    CHECK_INT(kvs_snapshot_decode(data, length, &decoded, &error), 0);
    CHECK(maps_equal(&map, &decoded));
    free(data);
    kvs_map_free(&decoded);
    kvs_map_free(&map);
    kvs_test_end();
}

static void test_deterministic_output(void)
{
    KvMap first;
    KvMap second;
    KvsError error;
    unsigned char *data_a = NULL;
    unsigned char *data_b = NULL;
    size_t length_a = 0;
    size_t length_b = 0;

    kvs_test_begin("encoding is deterministic and sorted");
    kvs_error_clear(&error);
    kvs_map_init(&first);
    kvs_map_init(&second);
    CHECK_INT(kvs_map_set(&first, "b", 1, "2", 1, NULL, &error), 0);
    CHECK_INT(kvs_map_set(&first, "a", 1, "1", 1, NULL, &error), 0);
    CHECK_INT(kvs_map_set(&second, "a", 1, "1", 1, NULL, &error), 0);
    CHECK_INT(kvs_map_set(&second, "b", 1, "2", 1, NULL, &error), 0);
    CHECK_INT(kvs_snapshot_encode(&first, &data_a, &length_a, &error), 0);
    CHECK_INT(kvs_snapshot_encode(&second, &data_b, &length_b, &error), 0);
    CHECK_INT(length_a, length_b);
    CHECK(data_a != NULL && data_b != NULL &&
          memcmp(data_a, data_b, length_a) == 0);
    if (length_a > 19) {
        CHECK(memcmp(data_a + 18, "a", 1) == 0);
    }
    free(data_a);
    free(data_b);
    kvs_map_free(&first);
    kvs_map_free(&second);
    kvs_test_end();
}

static void test_bad_checksum(void)
{
    KvMap map;
    KvMap decoded;
    KvsError error;
    unsigned char *data = NULL;
    size_t length = 0;

    kvs_test_begin("bad checksum is rejected");
    kvs_error_clear(&error);
    kvs_map_init(&map);
    kvs_map_init(&decoded);
    CHECK_INT(kvs_map_set(&map, "key", 3, "value", 5, NULL, &error), 0);
    CHECK_INT(kvs_snapshot_encode(&map, &data, &length, &error), 0);
    data[length - 1] ^= 0x01;
    kvs_error_clear(&error);
    CHECK_INT(kvs_snapshot_decode(data, length, &decoded, &error), -1);
    CHECK_INT(error.code, KVS_ERR_CORRUPT);
    CHECK_CONTAINS(error.message, "Checksum");
    free(data);
    kvs_map_free(&map);
    kvs_test_end();
}

static void test_bad_magic(void)
{
    unsigned char body[12];
    unsigned char *data;
    KvMap decoded;
    KvsError error;

    kvs_test_begin("bad magic is rejected");
    kvs_error_clear(&error);
    kvs_map_init(&decoded);
    build_header(body, "BAD!", 1, 0);
    data = with_checksum(body, sizeof(body));
    CHECK(data != NULL);
    if (data != NULL) {
        CHECK_INT(kvs_snapshot_decode(data, sizeof(body) + 32, &decoded,
                                      &error),
                  -1);
        CHECK_INT(error.code, KVS_ERR_CORRUPT);
        CHECK_CONTAINS(error.message, "magic");
    }
    free(data);
    kvs_test_end();
}

static void test_unsupported_version(void)
{
    unsigned char body[12];
    unsigned char *data;
    KvMap decoded;
    KvsError error;

    kvs_test_begin("unsupported version is rejected");
    kvs_error_clear(&error);
    kvs_map_init(&decoded);
    build_header(body, "KVSN", 99, 0);
    data = with_checksum(body, sizeof(body));
    CHECK(data != NULL);
    if (data != NULL) {
        CHECK_INT(kvs_snapshot_decode(data, sizeof(body) + 32, &decoded,
                                      &error),
                  -1);
        CHECK_INT(error.code, KVS_ERR_CORRUPT);
        CHECK_CONTAINS(error.message, "version");
    }
    free(data);
    kvs_test_end();
}

static void test_truncated(void)
{
    KvMap map;
    KvMap decoded;
    KvsError error;
    unsigned char *data = NULL;
    size_t length = 0;

    kvs_test_begin("truncated file is rejected");
    kvs_error_clear(&error);
    kvs_map_init(&map);
    kvs_map_init(&decoded);
    CHECK_INT(kvs_map_set(&map, "key", 3, "value", 5, NULL, &error), 0);
    CHECK_INT(kvs_snapshot_encode(&map, &data, &length, &error), 0);
    CHECK_INT(kvs_snapshot_decode(data, 10, &decoded, &error), -1);
    CHECK_INT(error.code, KVS_ERR_CORRUPT);
    free(data);
    kvs_map_free(&map);
    kvs_test_end();
}

static void test_trailing_bytes(void)
{
    unsigned char body[12 + 8];
    unsigned char *data;
    KvMap decoded;
    KvsError error;

    kvs_test_begin("trailing bytes are rejected");
    kvs_error_clear(&error);
    kvs_map_init(&decoded);
    build_header(body, "KVSN", 1, 0);
    memcpy(body + 12, "surprise", 8);
    data = with_checksum(body, sizeof(body));
    CHECK(data != NULL);
    if (data != NULL) {
        CHECK_INT(kvs_snapshot_decode(data, sizeof(body) + 32, &decoded,
                                      &error),
                  -1);
        CHECK_INT(error.code, KVS_ERR_CORRUPT);
        CHECK_CONTAINS(error.message, "trailing");
    }
    free(data);
    kvs_test_end();
}

static void test_too_many_entries(void)
{
    unsigned char body[12];
    unsigned char *data;
    KvMap decoded;
    KvsError error;

    kvs_test_begin("entry count above the limit is rejected");
    kvs_error_clear(&error);
    kvs_map_init(&decoded);
    build_header(body, "KVSN", 1, (unsigned long)KVS_MAX_ENTRIES + 1);
    data = with_checksum(body, sizeof(body));
    CHECK(data != NULL);
    if (data != NULL) {
        CHECK_INT(kvs_snapshot_decode(data, sizeof(body) + 32, &decoded,
                                      &error),
                  -1);
        CHECK_INT(error.code, KVS_ERR_CORRUPT);
        CHECK_CONTAINS(error.message, "count");
    }
    free(data);
    kvs_test_end();
}

static void test_invalid_key_length(void)
{
    unsigned char body[12 + 7];
    unsigned char *data;
    KvMap decoded;
    KvsError error;

    kvs_test_begin("invalid key length is rejected");
    kvs_error_clear(&error);
    kvs_map_init(&decoded);
    build_header(body, "KVSN", 1, 1);
    build_entry_header(body + 12, 0, 1);
    body[18] = 'x';
    data = with_checksum(body, sizeof(body));
    CHECK(data != NULL);
    if (data != NULL) {
        CHECK_INT(kvs_snapshot_decode(data, sizeof(body) + 32, &decoded,
                                      &error),
                  -1);
        CHECK_INT(error.code, KVS_ERR_CORRUPT);
        CHECK_CONTAINS(error.message, "key length");
    }
    free(data);
    kvs_test_end();
}

static void test_invalid_value_length(void)
{
    unsigned char body[12 + 9];
    unsigned char *data;
    KvMap decoded;
    KvsError error;

    kvs_test_begin("invalid value length is rejected");
    kvs_error_clear(&error);
    kvs_map_init(&decoded);
    build_header(body, "KVSN", 1, 1);
    build_entry_header(body + 12, 3, 999999);
    memcpy(body + 18, "key", 3);
    data = with_checksum(body, sizeof(body));
    CHECK(data != NULL);
    if (data != NULL) {
        CHECK_INT(kvs_snapshot_decode(data, sizeof(body) + 32, &decoded,
                                      &error),
                  -1);
        CHECK_INT(error.code, KVS_ERR_CORRUPT);
        CHECK_CONTAINS(error.message, "value length");
    }
    free(data);
    kvs_test_end();
}

static void test_entry_past_end(void)
{
    unsigned char body[12 + 11];
    unsigned char *data;
    KvMap decoded;
    KvsError error;

    kvs_test_begin("entry pointing past the end is rejected");
    kvs_error_clear(&error);
    kvs_map_init(&decoded);
    build_header(body, "KVSN", 1, 1);
    build_entry_header(body + 12, 10, 10);
    memcpy(body + 18, "short", 5);
    data = with_checksum(body, sizeof(body));
    CHECK(data != NULL);
    if (data != NULL) {
        CHECK_INT(kvs_snapshot_decode(data, sizeof(body) + 32, &decoded,
                                      &error),
                  -1);
        CHECK_INT(error.code, KVS_ERR_CORRUPT);
        CHECK_CONTAINS(error.message, "past the end");
    }
    free(data);
    kvs_test_end();
}

static void test_duplicate_keys(void)
{
    unsigned char body[12 + 20];
    unsigned char *data;
    KvMap decoded;
    KvsError error;
    size_t offset;

    kvs_test_begin("duplicate keys are rejected");
    kvs_error_clear(&error);
    kvs_map_init(&decoded);
    build_header(body, "KVSN", 1, 2);
    offset = 12;
    offset += build_entry_header(body + offset, 3, 1);
    memcpy(body + offset, "key1", 4);
    offset += 4;
    offset += build_entry_header(body + offset, 3, 1);
    memcpy(body + offset, "key1", 4);
    offset += 4;
    data = with_checksum(body, offset);
    CHECK(data != NULL);
    if (data != NULL) {
        CHECK_INT(kvs_snapshot_decode(data, offset + 32, &decoded, &error), -1);
        CHECK_INT(error.code, KVS_ERR_CORRUPT);
        CHECK_CONTAINS(error.message, "Duplicate");
    }
    free(data);
    kvs_test_end();
}

static void test_invalid_utf8(void)
{
    unsigned char body[12 + 9];
    unsigned char *data;
    KvMap decoded;
    KvsError error;

    kvs_test_begin("invalid UTF-8 is rejected");
    kvs_error_clear(&error);
    kvs_map_init(&decoded);
    build_header(body, "KVSN", 1, 1);
    build_entry_header(body + 12, 2, 1);
    body[18] = 0xFF;
    body[19] = 0xFE;
    body[20] = 'x';
    data = with_checksum(body, sizeof(body));
    CHECK(data != NULL);
    if (data != NULL) {
        CHECK_INT(kvs_snapshot_decode(data, sizeof(body) + 32, &decoded,
                                      &error),
                  -1);
        CHECK_INT(error.code, KVS_ERR_CORRUPT);
        CHECK_CONTAINS(error.message, "UTF-8");
    }
    free(data);
    kvs_test_end();
}

static void test_encode_rejects_invalid_entries(void)
{
    KvMap map;
    KvsError error;
    unsigned char *data = NULL;
    size_t length = 0;

    kvs_test_begin("encoding rejects invalid entries");
    kvs_error_clear(&error);
    kvs_map_init(&map);
    CHECK_INT(kvs_map_set(&map, "", 0, "value", 5, NULL, &error), 0);
    kvs_error_clear(&error);
    CHECK_INT(kvs_snapshot_encode(&map, &data, &length, &error), -1);
    CHECK_INT(error.code, KVS_ERR_VALIDATION);
    free(data);
    kvs_map_free(&map);
    kvs_test_end();
}

static void test_file_round_trip(void)
{
    char *directory = make_directory("snapshot-files");
    char path[1024];
    KvMap map;
    KvMap decoded;
    KvsError error;
    uint64_t size = 0;
    size_t written = 0;
    KvsDirList temporary;

    kvs_test_begin("write and read a snapshot file");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(path, sizeof(path), "%s/snap-test.kvs", directory);
    kvs_map_init(&map);
    kvs_map_init(&decoded);
    CHECK_INT(kvs_map_set(&map, "a", 1, "1", 1, NULL, &error), 0);
    CHECK_INT(kvs_map_set(&map, "b", 1, "2", 1, NULL, &error), 0);
    CHECK_INT(kvs_snapshot_write_file(path, &map, &written, &error), 0);
    CHECK_INT(kvs_platform_file_size(path, &size, &error), 0);
    CHECK_INT(size, written);
    CHECK_INT(kvs_snapshot_read_file(path, &decoded, &error), 0);
    CHECK(maps_equal(&map, &decoded));

    CHECK_INT(kvs_platform_list_files(directory, ".tmp", &temporary, &error), 0);
    CHECK_INT(temporary.count, 0);
    kvs_dir_list_free(&temporary);

    kvs_map_free(&decoded);
    kvs_map_free(&map);
    free(directory);
    kvs_test_end();
}

static void test_read_missing_file(void)
{
    char *directory = make_directory("missing-file");
    char path[1024];
    KvMap decoded;
    KvsError error;

    kvs_test_begin("reading a missing file reports not found");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(path, sizeof(path), "%s/missing.kvs", directory);
    kvs_map_init(&decoded);
    CHECK_INT(kvs_snapshot_read_file(path, &decoded, &error), -1);
    CHECK_INT(error.code, KVS_ERR_NOT_FOUND);
    free(directory);
    kvs_test_end();
}

static void test_manager_create_list_restore(void)
{
    char *directory = make_directory("manager-basic");
    char snapshots[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotInfo info;
    KvSnapshotList list;
    KvsError error;
    char *value = NULL;
    size_t value_length = 0;
    int exists = 1;

    kvs_test_begin("manager create, list, and restore");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    CHECK_INT(kvs_store_set(&store, "name", 4, "Seif", 4, NULL, &error), 0);
    CHECK_INT(kvs_store_set(&store, "city", 4, "Cairo", 5, NULL, &error), 0);
    CHECK_INT(kvs_snapshot_manager_create(&manager, &store, &info, &error), 0);
    CHECK(strncmp(info.name, "snap-", 5) == 0);
    CHECK(strlen(info.name) > 4 &&
          strcmp(info.name + strlen(info.name) - 4, ".kvs") == 0);
    CHECK_INT(info.entries, 2);
    CHECK(info.size > 44);

    CHECK_INT(kvs_snapshot_manager_list(&manager, &list, &error), 0);
    CHECK_INT(list.count, 1);
    if (list.count == 1) {
        CHECK_STRING(list.items[0].name, info.name);
        CHECK_INT(list.items[0].valid, 1);
    }
    kvs_snapshot_list_free(&list);

    CHECK_INT(kvs_store_set(&store, "extra", 5, "later", 5, NULL, &error), 0);
    CHECK_INT(kvs_snapshot_manager_restore(&manager, &store, info.name, &info,
                                           &error),
              0);
    CHECK_INT(info.entries, 2);
    CHECK_INT(kvs_store_exists(&store, "extra", 5, &exists, &error), 0);
    CHECK_INT(exists, 0);
    CHECK_INT(kvs_store_get(&store, "name", 4, &value, &value_length, &error),
              0);
    CHECK(value != NULL && value_length == 4 && memcmp(value, "Seif", 4) == 0);
    free(value);

    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

static void test_manager_unique_names(void)
{
    char *directory = make_directory("manager-unique");
    char snapshots[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotInfo first;
    KvSnapshotInfo second;
    KvSnapshotList list;
    KvsError error;

    kvs_test_begin("manager creates unique snapshot names");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    CHECK_INT(kvs_snapshot_manager_create(&manager, &store, &first, &error), 0);
    CHECK_INT(kvs_snapshot_manager_create(&manager, &store, &second, &error),
              0);
    CHECK(strcmp(first.name, second.name) != 0);
    CHECK_INT(kvs_snapshot_manager_list(&manager, &list, &error), 0);
    CHECK_INT(list.count, 2);
    kvs_snapshot_list_free(&list);
    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

static void test_manager_newest_first(void)
{
    char *directory = make_directory("manager-newest");
    char snapshots[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotInfo first;
    KvSnapshotInfo second;
    KvSnapshotList list;
    KvsError error;

    kvs_test_begin("manager lists newest snapshots first");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    CHECK_INT(kvs_snapshot_manager_create(&manager, &store, &first, &error), 0);
    CHECK_INT(kvs_store_set(&store, "key", 3, "value", 5, NULL, &error), 0);
    CHECK_INT(kvs_snapshot_manager_create(&manager, &store, &second, &error), 0);
    CHECK_INT(kvs_snapshot_manager_list(&manager, &list, &error), 0);
    CHECK(list.count >= 2);
    if (list.count >= 2) {
        CHECK_STRING(list.items[0].name, second.name);
        CHECK(strcmp(list.items[0].name, first.name) != 0);
    }
    kvs_snapshot_list_free(&list);
    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

static void test_manager_same_microsecond_order(void)
{
    static const char *names[] = {
        "snap-20260101-000000-000001.kvs",
        "snap-20260101-000000-000001-2.kvs",
        "snap-20260101-000000-000001-3.kvs",
        "snap-20260101-000000-000001-10.kvs",
    };
    char *directory = make_directory("manager-collisions");
    char snapshots[1024];
    char path[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotList list;
    KvMap map;
    KvsError error;
    unsigned char *data = NULL;
    size_t length = 0;
    size_t index;

    kvs_test_begin("same-microsecond collisions sort by counter");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    kvs_map_init(&map);
    CHECK_INT(kvs_map_set(&map, "key", 3, "value", 5, NULL, &error), 0);
    CHECK_INT(kvs_snapshot_encode(&map, &data, &length, &error), 0);
    for (index = 0; index < 4; index++) {
        snprintf(path, sizeof(path), "%s/%s", manager.directory, names[index]);
        CHECK_INT(test_write_file(path, data, length), 0);
    }
    CHECK_INT(kvs_snapshot_manager_list(&manager, &list, &error), 0);
    CHECK_INT(list.count, 4);
    if (list.count == 4) {
        CHECK_STRING(list.items[0].name, names[3]);
        CHECK_STRING(list.items[1].name, names[2]);
        CHECK_STRING(list.items[2].name, names[1]);
        CHECK_STRING(list.items[3].name, names[0]);
    }
    kvs_snapshot_list_free(&list);
    free(data);
    kvs_map_free(&map);
    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

static void test_restore_latest(void)
{
    char *directory = make_directory("manager-restore-latest");
    char snapshots[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotInfo first;
    KvSnapshotInfo latest;
    KvSnapshotInfo restored;
    KvsError error;
    char *value = NULL;
    size_t value_length = 0;

    kvs_test_begin("restore_latest picks the newest snapshot");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    CHECK_INT(kvs_store_set(&store, "old", 3, "value", 5, NULL, &error), 0);
    CHECK_INT(kvs_snapshot_manager_create(&manager, &store, &first, &error), 0);
    CHECK_INT(kvs_store_set(&store, "new", 3, "value", 5, NULL, &error), 0);
    CHECK_INT(kvs_snapshot_manager_create(&manager, &store, &latest, &error), 0);
    kvs_store_clear(&store);
    CHECK_INT(kvs_snapshot_manager_restore_latest(&manager, &store, &restored,
                                                  &error),
              0);
    CHECK_STRING(restored.name, latest.name);
    CHECK(strcmp(first.name, latest.name) != 0);
    CHECK_INT(kvs_store_get(&store, "new", 3, &value, &value_length, &error), 0);
    CHECK(value != NULL && value_length == 5 &&
          memcmp(value, "value", 5) == 0);
    free(value);
    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

static void test_restore_latest_empty(void)
{
    char *directory = make_directory("manager-restore-empty");
    char snapshots[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotInfo info;
    KvsError error;

    kvs_test_begin("restore_latest with no snapshots reports not found");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    CHECK_INT(kvs_snapshot_manager_restore_latest(&manager, &store, &info,
                                                  &error),
              -1);
    CHECK_INT(error.code, KVS_ERR_NOT_FOUND);
    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

static void test_path_traversal(void)
{
    static const char *names[] = {"../secret.kvs", "sub/dir.kvs", "file.txt",
                                  "", ".kvs"};
    char *directory = make_directory("manager-traversal");
    char snapshots[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotInfo info;
    KvsError error;
    size_t index;

    kvs_test_begin("path traversal and invalid names are rejected");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    for (index = 0; index < sizeof(names) / sizeof(names[0]); index++) {
        kvs_error_clear(&error);
        CHECK_INT(kvs_snapshot_manager_restore(&manager, &store, names[index],
                                               &info, &error),
                  -1);
        CHECK_INT(error.code, KVS_ERR_VALIDATION);
    }
    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

static void test_missing_snapshot(void)
{
    char *directory = make_directory("manager-missing");
    char snapshots[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotInfo info;
    KvsError error;

    kvs_test_begin("missing snapshot reports not found");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    CHECK_INT(kvs_snapshot_manager_restore(&manager, &store,
                                           "snap-does-not-exist.kvs", &info,
                                           &error),
              -1);
    CHECK_INT(error.code, KVS_ERR_NOT_FOUND);
    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

static void test_list_invalid_header(void)
{
    char *directory = make_directory("manager-invalid");
    char snapshots[1024];
    char path[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotList list;
    KvsError error;
    const char *broken = "not a snapshot";

    kvs_test_begin("list marks a broken header invalid");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    snprintf(path, sizeof(path), "%s/snap-broken.kvs", manager.directory);
    CHECK_INT(test_write_file(path, broken, strlen(broken)), 0);
    CHECK_INT(kvs_snapshot_manager_list(&manager, &list, &error), 0);
    CHECK_INT(list.count, 1);
    if (list.count == 1) {
        CHECK_INT(list.items[0].valid, 0);
        CHECK_INT(list.items[0].entries, 0);
    }
    kvs_snapshot_list_free(&list);
    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

void run_snapshot_tests(void)
{
    test_round_trip();
    test_empty_round_trip();
    test_unicode_round_trip();
    test_deterministic_output();
    test_bad_checksum();
    test_bad_magic();
    test_unsupported_version();
    test_truncated();
    test_trailing_bytes();
    test_too_many_entries();
    test_invalid_key_length();
    test_invalid_value_length();
    test_entry_past_end();
    test_duplicate_keys();
    test_invalid_utf8();
    test_encode_rejects_invalid_entries();
    test_file_round_trip();
    test_read_missing_file();
    test_manager_create_list_restore();
    test_manager_unique_names();
    test_manager_newest_first();
    test_manager_same_microsecond_order();
    test_restore_latest();
    test_restore_latest_empty();
    test_path_traversal();
    test_missing_snapshot();
    test_list_invalid_header();
}
