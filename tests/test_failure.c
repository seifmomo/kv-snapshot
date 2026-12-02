#include "test_main.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "error.h"
#include "platform.h"
#include "snapshot.h"
#include "store.h"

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

static int read_whole_file(const char *path, unsigned char **data,
                           size_t *length)
{
    KvsError error;

    kvs_error_clear(&error);
    return kvs_platform_read_file(path, data, length, &error);
}

static void test_fsync_failure(void)
{
    char *directory = make_directory("failure-fsync");
    char snapshots[1024];
    char path[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotInfo info;
    KvsError error;
    unsigned char *before = NULL;
    unsigned char *after = NULL;
    size_t before_length = 0;
    size_t after_length = 0;
    KvsDirList temporary;
    KvSnapshotList list;

    kvs_test_begin("fsync failure keeps the old snapshot and cleans temp");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    CHECK_INT(kvs_store_set(&store, "important", 9, "original value", 14, NULL,
                            &error),
              0);
    CHECK_INT(kvs_snapshot_manager_create(&manager, &store, &info, &error), 0);
    snprintf(path, sizeof(path), "%s/%s", manager.directory, info.name);
    CHECK_INT(read_whole_file(path, &before, &before_length), 0);

    CHECK_INT(kvs_store_set(&store, "important", 9, "new value", 9, NULL,
                            &error),
              0);
    CHECK_INT(test_set_env("KVS_FAIL_FSYNC", "1"), 1);
    kvs_error_clear(&error);
    CHECK_INT(kvs_snapshot_manager_create(&manager, &store, &info, &error), -1);
    CHECK_INT(error.code, KVS_ERR_WRITE);
    test_clear_env("KVS_FAIL_FSYNC");

    CHECK_INT(read_whole_file(path, &after, &after_length), 0);
    CHECK_INT(after_length, before_length);
    CHECK(before != NULL && after != NULL &&
          memcmp(before, after, before_length) == 0);
    CHECK_INT(kvs_platform_list_files(manager.directory, ".tmp", &temporary,
                                      &error),
              0);
    CHECK_INT(temporary.count, 0);
    kvs_dir_list_free(&temporary);
    CHECK_INT(kvs_snapshot_manager_list(&manager, &list, &error), 0);
    CHECK_INT(list.count, 1);
    kvs_snapshot_list_free(&list);

    free(before);
    free(after);
    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

static void test_rename_failure(void)
{
    char *directory = make_directory("failure-rename");
    char snapshots[1024];
    char path[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotInfo info;
    KvsError error;
    unsigned char *before = NULL;
    unsigned char *after = NULL;
    size_t before_length = 0;
    size_t after_length = 0;
    KvsDirList temporary;

    kvs_test_begin("rename failure keeps the old snapshot and cleans temp");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    CHECK_INT(kvs_store_set(&store, "important", 9, "original value", 14, NULL,
                            &error),
              0);
    CHECK_INT(kvs_snapshot_manager_create(&manager, &store, &info, &error), 0);
    snprintf(path, sizeof(path), "%s/%s", manager.directory, info.name);
    CHECK_INT(read_whole_file(path, &before, &before_length), 0);

    CHECK_INT(test_set_env("KVS_FAIL_RENAME", "1"), 1);
    kvs_error_clear(&error);
    CHECK_INT(kvs_snapshot_manager_create(&manager, &store, &info, &error), -1);
    CHECK_INT(error.code, KVS_ERR_WRITE);
    test_clear_env("KVS_FAIL_RENAME");

    CHECK_INT(read_whole_file(path, &after, &after_length), 0);
    CHECK_INT(after_length, before_length);
    CHECK(before != NULL && after != NULL &&
          memcmp(before, after, before_length) == 0);
    CHECK_INT(kvs_platform_list_files(manager.directory, ".tmp", &temporary,
                                      &error),
              0);
    CHECK_INT(temporary.count, 0);
    kvs_dir_list_free(&temporary);

    free(before);
    free(after);
    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

static void test_write_failure(void)
{
    char *directory = make_directory("failure-write");
    char snapshots[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotInfo info;
    KvsError error;
    KvsDirList temporary;
    KvSnapshotList list;

    kvs_test_begin("write failure leaves no snapshot and no temp file");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    CHECK_INT(kvs_store_set(&store, "key", 3, "value", 5, NULL, &error), 0);

    CHECK_INT(test_set_env("KVS_FAIL_WRITE", "1"), 1);
    kvs_error_clear(&error);
    CHECK_INT(kvs_snapshot_manager_create(&manager, &store, &info, &error), -1);
    CHECK_INT(error.code, KVS_ERR_WRITE);
    test_clear_env("KVS_FAIL_WRITE");

    CHECK_INT(kvs_platform_list_files(manager.directory, ".tmp", &temporary,
                                      &error),
              0);
    CHECK_INT(temporary.count, 0);
    kvs_dir_list_free(&temporary);
    CHECK_INT(kvs_snapshot_manager_list(&manager, &list, &error), 0);
    CHECK_INT(list.count, 0);
    kvs_snapshot_list_free(&list);

    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

static void test_read_failure(void)
{
    char *directory = make_directory("failure-read");
    char snapshots[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotInfo info;
    KvsError error;
    char *value = NULL;
    size_t value_length = 0;

    kvs_test_begin("read failure keeps the live store untouched");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    CHECK_INT(kvs_store_set(&store, "important", 9, "original value", 14, NULL,
                            &error),
              0);
    CHECK_INT(kvs_snapshot_manager_create(&manager, &store, &info, &error), 0);
    CHECK_INT(kvs_store_set(&store, "important", 9, "new value", 9, NULL,
                            &error),
              0);

    CHECK_INT(test_set_env("KVS_FAIL_READ", "1"), 1);
    kvs_error_clear(&error);
    CHECK_INT(kvs_snapshot_manager_restore(&manager, &store, info.name, &info,
                                           &error),
              -1);
    CHECK_INT(error.code, KVS_ERR_IO);
    test_clear_env("KVS_FAIL_READ");

    CHECK_INT(kvs_store_get(&store, "important", 9, &value, &value_length,
                            &error),
              0);
    CHECK(value != NULL && value_length == 9 &&
          memcmp(value, "new value", 9) == 0);
    free(value);
    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

static void test_corrupt_restore(void)
{
    char *directory = make_directory("failure-corrupt");
    char snapshots[1024];
    char path[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotInfo info;
    KvsError error;
    unsigned char *data = NULL;
    size_t length = 0;
    char *value = NULL;
    size_t value_length = 0;
    int exists = 1;

    kvs_test_begin("corrupt restore leaves the live store untouched");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    CHECK_INT(kvs_store_set(&store, "important", 9, "original value", 14, NULL,
                            &error),
              0);
    CHECK_INT(kvs_snapshot_manager_create(&manager, &store, &info, &error), 0);
    CHECK_INT(kvs_store_set(&store, "after_snapshot", 14, "still here", 10,
                            NULL, &error),
              0);

    snprintf(path, sizeof(path), "%s/%s", manager.directory, info.name);
    CHECK_INT(read_whole_file(path, &data, &length), 0);
    CHECK(length > 12);
    if (data != NULL && length > 12) {
        data[12] ^= 0xFF;
        CHECK_INT(test_write_file(path, data, length), 0);
    }
    kvs_error_clear(&error);
    CHECK_INT(kvs_snapshot_manager_restore(&manager, &store, info.name, &info,
                                           &error),
              -1);
    CHECK_INT(error.code, KVS_ERR_CORRUPT);
    CHECK_INT(kvs_store_get(&store, "important", 9, &value, &value_length,
                            &error),
              0);
    CHECK(value != NULL && value_length == 14 &&
          memcmp(value, "original value", 14) == 0);
    free(value);
    CHECK_INT(kvs_store_exists(&store, "after_snapshot", 14, &exists, &error),
              0);
    CHECK_INT(exists, 1);

    free(data);
    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

static void test_truncated_restore(void)
{
    char *directory = make_directory("failure-truncated");
    char snapshots[1024];
    char path[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotInfo info;
    KvsError error;
    unsigned char *data = NULL;
    size_t length = 0;
    int exists = 1;

    kvs_test_begin("truncated restore leaves the live store untouched");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    CHECK_INT(kvs_store_set(&store, "important", 9, "original value", 14, NULL,
                            &error),
              0);
    CHECK_INT(kvs_snapshot_manager_create(&manager, &store, &info, &error), 0);
    CHECK_INT(kvs_store_set(&store, "after_snapshot", 14, "still here", 10,
                            NULL, &error),
              0);

    snprintf(path, sizeof(path), "%s/%s", manager.directory, info.name);
    CHECK_INT(read_whole_file(path, &data, &length), 0);
    CHECK_INT(test_write_file(path, data, length > 20 ? 20 : length), 0);
    kvs_error_clear(&error);
    CHECK_INT(kvs_snapshot_manager_restore(&manager, &store, info.name, &info,
                                           &error),
              -1);
    CHECK_INT(error.code, KVS_ERR_CORRUPT);
    CHECK_INT(kvs_store_exists(&store, "after_snapshot", 14, &exists, &error),
              0);
    CHECK_INT(exists, 1);

    free(data);
    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

static void test_stale_temp_cleanup(void)
{
    char *directory = make_directory("failure-stale-temp");
    char snapshots[1024];
    char path[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvsError error;

    kvs_test_begin("stale temp files are removed on startup");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_platform_mkdir_p(snapshots, &error), 0);
    snprintf(path, sizeof(path), "%s/snap-crashed.kvs.tmp", snapshots);
    CHECK_INT(test_write_file(path, "half-written data", 17), 0);

    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    CHECK_INT(manager.cleaned_count, 1);
    if (manager.cleaned_count == 1) {
        CHECK_STRING(manager.cleaned_temp_files[0], "snap-crashed.kvs.tmp");
    }
    CHECK_INT(kvs_platform_file_exists(path), 0);

    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

typedef struct {
    KvSnapshotManager *manager;
    KvStore *store;
    int failures;
} CreateArgs;

static void *create_worker(void *argument)
{
    CreateArgs *args = (CreateArgs *)argument;
    int number;

    for (number = 0; number < 3; number++) {
        KvsError error;
        KvSnapshotInfo info;

        kvs_error_clear(&error);
        if (kvs_snapshot_manager_create(args->manager, args->store, &info,
                                        &error) != 0) {
            args->failures++;
        }
    }
    return NULL;
}

static void test_concurrent_creates(void)
{
    char *directory = make_directory("failure-concurrent");
    char snapshots[1024];
    char path[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotList list;
    KvsError error;
    KvsThread threads[4];
    CreateArgs args[4];
    int index;
    int failures = 0;

    kvs_test_begin("concurrent creates are serialized and all valid");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    for (index = 0; index < 50; index++) {
        char key[32];
        char value[32];
        snprintf(key, sizeof(key), "key-%d", index);
        snprintf(value, sizeof(value), "value-%d", index);
        CHECK_INT(kvs_store_set(&store, key, strlen(key), value, strlen(value),
                                NULL, &error),
                  0);
    }

    for (index = 0; index < 4; index++) {
        args[index].manager = &manager;
        args[index].store = &store;
        args[index].failures = 0;
        CHECK_INT(kvs_thread_create(&threads[index], create_worker,
                                    &args[index], &error),
                  0);
    }
    for (index = 0; index < 4; index++) {
        kvs_thread_join(&threads[index]);
        failures += args[index].failures;
    }
    CHECK_INT(failures, 0);
    CHECK_INT(kvs_snapshot_manager_list(&manager, &list, &error), 0);
    CHECK_INT(list.count, 12);
    for (index = 0; index < (int)list.count; index++) {
        KvMap decoded;
        KvsError read_error;

        CHECK_INT(list.items[index].valid, 1);
        snprintf(path, sizeof(path), "%s/%s", manager.directory,
                 list.items[index].name);
        kvs_map_init(&decoded);
        kvs_error_clear(&read_error);
        CHECK_INT(kvs_snapshot_read_file(path, &decoded, &read_error), 0);
        CHECK_INT(decoded.count, 50);
        kvs_map_free(&decoded);
    }
    kvs_snapshot_list_free(&list);

    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

typedef struct {
    KvStore *store;
    volatile int *stop;
    int failures;
} WriterArgs;

static void *point_in_time_writer(void *argument)
{
    WriterArgs *args = (WriterArgs *)argument;
    int number = 0;

    while (!*args->stop) {
        char key[64];
        KvsError error;

        snprintf(key, sizeof(key), "during-%d", number);
        kvs_error_clear(&error);
        if (kvs_store_set(args->store, key, strlen(key), "y", 1, NULL,
                          &error) != 0) {
            args->failures++;
        }
        number++;
        kvs_platform_sleep_ms(1);
    }
    return NULL;
}

static void test_point_in_time_snapshot(void)
{
    char *directory = make_directory("failure-point-in-time");
    char snapshots[1024];
    char path[1024];
    KvStore store;
    KvSnapshotManager manager;
    KvSnapshotInfo info;
    KvsError error;
    KvsThread thread;
    WriterArgs writer;
    volatile int stop = 0;
    KvMap decoded;
    int index;

    kvs_test_begin("a snapshot is a point-in-time copy");
    kvs_error_clear(&error);
    CHECK(directory != NULL);
    if (directory == NULL) {
        kvs_test_end();
        return;
    }
    snprintf(snapshots, sizeof(snapshots), "%s/snapshots", directory);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_snapshot_manager_init(&manager, snapshots, &error), 0);
    for (index = 0; index < 100; index++) {
        char key[32];
        snprintf(key, sizeof(key), "before-%d", index);
        CHECK_INT(kvs_store_set(&store, key, strlen(key), "x", 1, NULL, &error),
                  0);
    }

    writer.store = &store;
    writer.stop = &stop;
    writer.failures = 0;
    CHECK_INT(kvs_thread_create(&thread, point_in_time_writer, &writer, &error),
              0);
    CHECK_INT(kvs_snapshot_manager_create(&manager, &store, &info, &error), 0);
    stop = 1;
    kvs_thread_join(&thread);
    CHECK_INT(writer.failures, 0);

    snprintf(path, sizeof(path), "%s/%s", manager.directory, info.name);
    kvs_map_init(&decoded);
    CHECK_INT(kvs_snapshot_read_file(path, &decoded, &error), 0);
    for (index = 0; index < 100; index++) {
        char key[32];
        const KvEntry *entry;

        snprintf(key, sizeof(key), "before-%d", index);
        entry = kvs_map_get(&decoded, key, strlen(key));
        CHECK(entry != NULL);
        if (entry != NULL) {
            CHECK_INT(entry->value_length, 1);
            CHECK(entry->value[0] == 'x');
        }
    }
    CHECK_INT(info.entries, decoded.count);
    kvs_map_free(&decoded);

    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    free(directory);
    kvs_test_end();
}

void run_failure_tests(void)
{
    test_fsync_failure();
    test_rename_failure();
    test_write_failure();
    test_read_failure();
    test_corrupt_restore();
    test_truncated_restore();
    test_stale_temp_cleanup();
    test_concurrent_creates();
    test_point_in_time_snapshot();
}
