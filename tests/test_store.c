#include "test_main.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "error.h"
#include "platform.h"
#include "store.h"

static void test_set_and_get(void)
{
    KvStore store;
    KvsError error;
    int created = 0;
    char *value = NULL;
    size_t value_length = 0;

    kvs_test_begin("set and get");
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_store_set(&store, "name", 4, "Seif", 4, &created, &error), 0);
    CHECK_INT(created, 1);
    CHECK_INT(kvs_store_get(&store, "name", 4, &value, &value_length, &error),
              0);
    CHECK_INT(value_length, 4);
    CHECK(value != NULL && memcmp(value, "Seif", 4) == 0);
    free(value);
    kvs_store_free(&store);
    kvs_test_end();
}

static void test_overwrite(void)
{
    KvStore store;
    KvsError error;
    int created = 1;
    char *value = NULL;
    size_t value_length = 0;

    kvs_test_begin("overwrite keeps the latest value");
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_store_set(&store, "key", 3, "first", 5, &created, &error),
              0);
    CHECK_INT(created, 1);
    CHECK_INT(kvs_store_set(&store, "key", 3, "second", 6, &created, &error),
              0);
    CHECK_INT(created, 0);
    CHECK_INT(kvs_store_count(&store), 1);
    CHECK_INT(kvs_store_get(&store, "key", 3, &value, &value_length, &error),
              0);
    CHECK(value != NULL && value_length == 6 &&
          memcmp(value, "second", 6) == 0);
    free(value);
    kvs_store_free(&store);
    kvs_test_end();
}

static void test_delete_and_missing(void)
{
    KvStore store;
    KvsError error;
    int deleted = 0;
    char *value = NULL;
    size_t value_length = 0;

    kvs_test_begin("delete and missing key");
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_store_set(&store, "temporary", 9, "value", 5, NULL, &error),
              0);
    CHECK_INT(kvs_store_delete(&store, "temporary", 9, &deleted, &error), 0);
    CHECK_INT(deleted, 1);
    CHECK_INT(kvs_store_delete(&store, "temporary", 9, &deleted, &error), 0);
    CHECK_INT(deleted, 0);
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_get(&store, "temporary", 9, &value, &value_length,
                            &error),
              -1);
    CHECK_INT(error.code, KVS_ERR_NOT_FOUND);
    CHECK_INT(kvs_store_get(&store, "does-not-exist", 14, &value,
                            &value_length, &error),
              -1);
    CHECK_INT(error.code, KVS_ERR_NOT_FOUND);
    kvs_store_free(&store);
    kvs_test_end();
}

static void test_key_validation(void)
{
    KvStore store;
    KvsError error;
    char key[300];
    int created = 0;

    kvs_test_begin("key validation");
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_init(&store, &error), 0);

    kvs_error_clear(&error);
    CHECK_INT(kvs_store_set(&store, "", 0, "value", 5, &created, &error), -1);
    CHECK_INT(error.code, KVS_ERR_VALIDATION);
    CHECK_CONTAINS(error.message, "empty");

    kvs_error_clear(&error);
    CHECK_INT(kvs_store_set(&store, "   ", 3, "value", 5, &created, &error),
              -1);
    CHECK_INT(error.code, KVS_ERR_VALIDATION);

    kvs_error_clear(&error);
    CHECK_INT(kvs_store_set(&store, "line\nbreak", 10, "value", 5, &created,
                            &error),
              -1);
    CHECK_INT(error.code, KVS_ERR_VALIDATION);
    CHECK_CONTAINS(error.message, "control");

    memset(key, 'k', sizeof(key));
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_set(&store, key, KVS_MAX_KEY_BYTES, "value", 5,
                            &created, &error),
              0);
    CHECK_INT(created, 1);
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_set(&store, key, KVS_MAX_KEY_BYTES + 1, "value", 5,
                            &created, &error),
              -1);
    CHECK_INT(error.code, KVS_ERR_VALIDATION);
    CHECK_CONTAINS(error.message, "too long");

    kvs_store_free(&store);
    kvs_test_end();
}

static void test_value_validation(void)
{
    KvStore store;
    KvsError error;
    char *large = (char *)malloc(KVS_MAX_VALUE_BYTES + 2);
    int created = 0;
    char *value = NULL;
    size_t value_length = 0;

    kvs_test_begin("value limits and empty values");
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK(large != NULL);
    if (large != NULL) {
        memset(large, 'x', KVS_MAX_VALUE_BYTES + 1);
        kvs_error_clear(&error);
        CHECK_INT(kvs_store_set(&store, "large", 5, large,
                                KVS_MAX_VALUE_BYTES, &created, &error),
                  0);
        kvs_error_clear(&error);
        CHECK_INT(kvs_store_set(&store, "too-large", 9, large,
                                KVS_MAX_VALUE_BYTES + 1, &created, &error),
                  -1);
        CHECK_INT(error.code, KVS_ERR_VALIDATION);
        CHECK_CONTAINS(error.message, "too long");
        free(large);
    }

    kvs_error_clear(&error);
    CHECK_INT(kvs_store_set(&store, "empty", 5, "", 0, &created, &error), 0);
    CHECK_INT(kvs_store_get(&store, "empty", 5, &value, &value_length, &error),
              0);
    CHECK_INT(value_length, 0);
    free(value);

    kvs_error_clear(&error);
    CHECK_INT(kvs_store_set(&store, "null", 4, NULL, 1, &created, &error), -1);
    CHECK_INT(error.code, KVS_ERR_VALIDATION);

    kvs_store_free(&store);
    kvs_test_end();
}

static void test_unicode(void)
{
    KvStore store;
    KvsError error;
    const char *key = "\xD9\x85\xD9\x81\xD8\xAA\xD8\xA7\xD8\xAD";
    const char *text = "\xD9\x82\xD9\x8A\xD9\x85\xD8\xA9";
    char *value = NULL;
    size_t value_length = 0;

    kvs_test_begin("unicode keys and values");
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_store_set(&store, key, strlen(key), text, strlen(text), NULL,
                            &error),
              0);
    CHECK_INT(kvs_store_set(&store, "emoji", 5, "\xF0\x9F\x9A\x80\xF0\x9F\x94\x90",
                            8, NULL, &error),
              0);
    CHECK_INT(kvs_store_get(&store, key, strlen(key), &value, &value_length,
                            &error),
              0);
    CHECK(value != NULL && value_length == strlen(text) &&
          memcmp(value, text, value_length) == 0);
    free(value);
    value = NULL;
    CHECK_INT(kvs_store_get(&store, "emoji", 5, &value, &value_length, &error),
              0);
    CHECK(value != NULL && value_length == 8);
    free(value);
    kvs_store_free(&store);
    kvs_test_end();
}

static void test_items_sorted(void)
{
    KvStore store;
    KvsError error;
    KvItem *items = NULL;
    size_t count = 0;

    kvs_test_begin("items are sorted and are a copy");
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_store_set(&store, "banana", 6, "2", 1, NULL, &error), 0);
    CHECK_INT(kvs_store_set(&store, "Apple", 5, "1", 1, NULL, &error), 0);
    CHECK_INT(kvs_store_items_sorted(&store, &items, &count, &error), 0);
    CHECK_INT(count, 2);
    CHECK(items != NULL && strcmp(items[0].key, "Apple") == 0);
    CHECK(items != NULL && strcmp(items[1].key, "banana") == 0);
    kvs_store_items_free(items, count);
    CHECK_INT(kvs_store_count(&store), 2);
    kvs_store_free(&store);
    kvs_test_end();
}

static void test_snapshot_isolation(void)
{
    KvStore store;
    KvsError error;
    KvMap copy;

    kvs_test_begin("store snapshot is isolated from later writes");
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_store_set(&store, "a", 1, "1", 1, NULL, &error), 0);
    CHECK_INT(kvs_store_snapshot(&store, &copy, &error), 0);
    CHECK_INT(kvs_store_set(&store, "b", 1, "2", 1, NULL, &error), 0);
    CHECK_INT(kvs_map_count(&copy), 1);
    CHECK(kvs_map_get(&copy, "b", 1) == NULL);
    CHECK(kvs_map_get(&copy, "a", 1) != NULL);
    kvs_map_free(&copy);
    kvs_store_free(&store);
    kvs_test_end();
}

static void test_replace_all(void)
{
    KvStore store;
    KvsError error;
    KvMap replacement;
    size_t count = 0;
    int exists = 1;

    kvs_test_begin("replace_all swaps the complete state");
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_store_set(&store, "old", 3, "value", 5, NULL, &error), 0);
    kvs_map_init(&replacement);
    CHECK_INT(kvs_map_set(&replacement, "new", 3, "state", 5, NULL, &error), 0);
    CHECK_INT(kvs_map_set(&replacement, "second", 6, "entry", 5, NULL, &error),
              0);
    CHECK_INT(kvs_store_replace_all(&store, &replacement, &count, &error), 0);
    CHECK_INT(count, 2);
    CHECK_INT(kvs_store_exists(&store, "old", 3, &exists, &error), 0);
    CHECK_INT(exists, 0);
    CHECK_INT(kvs_store_count(&store), 2);
    kvs_map_free(&replacement);
    kvs_store_free(&store);
    kvs_test_end();
}

static void test_replace_all_validation(void)
{
    KvStore store;
    KvsError error;
    KvMap replacement;
    char *value = NULL;
    size_t value_length = 0;
    int exists = 1;

    kvs_test_begin("replace_all validation keeps the live state");
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_store_set(&store, "safe", 4, "value", 5, NULL, &error), 0);
    kvs_map_init(&replacement);
    CHECK_INT(kvs_map_set(&replacement, "safe", 4, "changed", 7, NULL, &error),
              0);
    CHECK_INT(kvs_map_set(&replacement, "", 0, "invalid key", 11, NULL, &error),
              0);
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_replace_all(&store, &replacement, NULL, &error), -1);
    CHECK_INT(error.code, KVS_ERR_VALIDATION);
    CHECK_INT(kvs_store_exists(&store, "safe", 4, &exists, &error), 0);
    CHECK_INT(exists, 1);
    CHECK_INT(kvs_store_get(&store, "safe", 4, &value, &value_length, &error),
              0);
    CHECK(value != NULL && value_length == 5 &&
          memcmp(value, "value", 5) == 0);
    free(value);
    kvs_map_free(&replacement);
    kvs_store_free(&store);
    kvs_test_end();
}

static void test_clear(void)
{
    KvStore store;
    KvsError error;
    size_t removed;

    kvs_test_begin("clear removes every entry");
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_store_set(&store, "a", 1, "1", 1, NULL, &error), 0);
    CHECK_INT(kvs_store_set(&store, "b", 1, "2", 1, NULL, &error), 0);
    removed = kvs_store_clear(&store);
    CHECK_INT(removed, 2);
    CHECK_INT(kvs_store_count(&store), 0);
    kvs_store_free(&store);
    kvs_test_end();
}

typedef struct {
    KvStore *store;
    int index;
    int failures;
} WriterArgs;

static void *write_worker(void *argument)
{
    WriterArgs *args = (WriterArgs *)argument;
    int number;

    for (number = 0; number < 100; number++) {
        char key[64];
        char value[16];
        KvsError error;

        snprintf(key, sizeof(key), "thread-%d-%d", args->index, number);
        snprintf(value, sizeof(value), "%d", number);
        kvs_error_clear(&error);
        if (kvs_store_set(args->store, key, strlen(key), value, strlen(value),
                          NULL, &error) != 0) {
            args->failures++;
        }
    }
    return NULL;
}

static void test_concurrent_writes(void)
{
    KvStore store;
    KvsError error;
    KvsThread threads[8];
    WriterArgs args[8];
    char *value = NULL;
    size_t value_length = 0;
    int index;
    int failures = 0;

    kvs_test_begin("concurrent writes from eight threads");
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    for (index = 0; index < 8; index++) {
        args[index].store = &store;
        args[index].index = index;
        args[index].failures = 0;
        CHECK_INT(kvs_thread_create(&threads[index], write_worker,
                                    &args[index], &error),
                  0);
    }
    for (index = 0; index < 8; index++) {
        kvs_thread_join(&threads[index]);
        failures += args[index].failures;
    }
    CHECK_INT(failures, 0);
    CHECK_INT(kvs_store_count(&store), 800);
    CHECK_INT(kvs_store_get(&store, "thread-7-99", 11, &value, &value_length,
                            &error),
              0);
    CHECK(value != NULL && value_length == 2 && memcmp(value, "99", 2) == 0);
    free(value);
    kvs_store_free(&store);
    kvs_test_end();
}

typedef struct {
    KvStore *store;
    int failures;
} ReaderArgs;

static void *reader_worker(void *argument)
{
    ReaderArgs *args = (ReaderArgs *)argument;
    int number;

    for (number = 0; number < 200; number++) {
        KvsError error;
        char *value = NULL;
        size_t value_length = 0;

        kvs_error_clear(&error);
        if (kvs_store_get(args->store, "shared", 6, &value, &value_length,
                          &error) != 0) {
            args->failures++;
        }
        free(value);
    }
    return NULL;
}

static void *writer_worker(void *argument)
{
    ReaderArgs *args = (ReaderArgs *)argument;
    int number;

    for (number = 0; number < 200; number++) {
        char value[16];
        KvsError error;

        snprintf(value, sizeof(value), "%d", number);
        kvs_error_clear(&error);
        if (kvs_store_set(args->store, "shared", 6, value, strlen(value), NULL,
                          &error) != 0) {
            args->failures++;
        }
    }
    return NULL;
}

static void test_concurrent_reads_and_writes(void)
{
    KvStore store;
    KvsError error;
    KvsThread threads[3];
    ReaderArgs writer;
    ReaderArgs readers[2];
    char *value = NULL;
    size_t value_length = 0;

    kvs_test_begin("concurrent reads and writes do not crash");
    kvs_error_clear(&error);
    CHECK_INT(kvs_store_init(&store, &error), 0);
    CHECK_INT(kvs_store_set(&store, "shared", 6, "initial", 7, NULL, &error),
              0);
    writer.store = &store;
    writer.failures = 0;
    readers[0].store = &store;
    readers[0].failures = 0;
    readers[1].store = &store;
    readers[1].failures = 0;
    CHECK_INT(kvs_thread_create(&threads[0], writer_worker, &writer, &error), 0);
    CHECK_INT(kvs_thread_create(&threads[1], reader_worker, &readers[0], &error),
              0);
    CHECK_INT(kvs_thread_create(&threads[2], reader_worker, &readers[1], &error),
              0);
    kvs_thread_join(&threads[0]);
    kvs_thread_join(&threads[1]);
    kvs_thread_join(&threads[2]);
    CHECK_INT(writer.failures, 0);
    CHECK_INT(readers[0].failures, 0);
    CHECK_INT(readers[1].failures, 0);
    CHECK_INT(kvs_store_get(&store, "shared", 6, &value, &value_length, &error),
              0);
    if (value != NULL) {
        int number = atoi(value);
        CHECK(number >= 0 && number < 200);
    } else {
        CHECK(0);
    }
    free(value);
    kvs_store_free(&store);
    kvs_test_end();
}

void run_store_tests(void)
{
    test_set_and_get();
    test_overwrite();
    test_delete_and_missing();
    test_key_validation();
    test_value_validation();
    test_unicode();
    test_items_sorted();
    test_snapshot_isolation();
    test_replace_all();
    test_replace_all_validation();
    test_clear();
    test_concurrent_writes();
    test_concurrent_reads_and_writes();
}
