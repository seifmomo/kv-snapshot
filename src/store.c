#include "store.h"

#include <stdlib.h>
#include <string.h>

#include "utf8.h"
#include "util.h"

int kvs_validate_key(const char *key, size_t key_length, KvsError *err)
{
    size_t offset = 0;

    if (key == NULL || key_length == 0) {
        kvs_error_set(err, KVS_ERR_VALIDATION, "Key must not be empty.");
        return -1;
    }
    if (!kvs_utf8_validate(key, key_length)) {
        kvs_error_set(err, KVS_ERR_VALIDATION, "Key must be valid UTF-8.");
        return -1;
    }
    if (kvs_utf8_all_whitespace(key, key_length)) {
        kvs_error_set(err, KVS_ERR_VALIDATION, "Key must not be empty.");
        return -1;
    }

    while (offset < key_length) {
        size_t used = 0;
        uint32_t codepoint = 0;
        if (!kvs_utf8_decode((const unsigned char *)key + offset,
                             key_length - offset, &used, &codepoint)) {
            kvs_error_set(err, KVS_ERR_VALIDATION, "Key must be valid UTF-8.");
            return -1;
        }
        if (codepoint < 32 || codepoint == 127) {
            kvs_error_set(err, KVS_ERR_VALIDATION,
                          "Key must not contain control characters.");
            return -1;
        }
        offset += used;
    }

    if (key_length > KVS_MAX_KEY_BYTES) {
        kvs_error_set(err, KVS_ERR_VALIDATION,
                      "Key is too long (%lu bytes; maximum is %d).",
                      (unsigned long)key_length, KVS_MAX_KEY_BYTES);
        return -1;
    }
    return 0;
}

int kvs_validate_value(const char *value, size_t value_length, KvsError *err)
{
    if (value == NULL && value_length > 0) {
        kvs_error_set(err, KVS_ERR_VALIDATION, "Value must be a string.");
        return -1;
    }
    if (!kvs_utf8_validate(value, value_length)) {
        kvs_error_set(err, KVS_ERR_VALIDATION, "Value must be valid UTF-8.");
        return -1;
    }
    if (value_length > KVS_MAX_VALUE_BYTES) {
        kvs_error_set(err, KVS_ERR_VALIDATION,
                      "Value is too long (%lu bytes; maximum is %d).",
                      (unsigned long)value_length, KVS_MAX_VALUE_BYTES);
        return -1;
    }
    return 0;
}

int kvs_store_init(KvStore *store, KvsError *err)
{
    kvs_map_init(&store->map);
    if (kvs_mutex_init(&store->lock, err) != 0) {
        kvs_map_free(&store->map);
        return -1;
    }
    return 0;
}

void kvs_store_free(KvStore *store)
{
    if (store == NULL) {
        return;
    }
    kvs_map_free(&store->map);
    kvs_mutex_destroy(&store->lock);
}

int kvs_store_set(KvStore *store, const char *key, size_t key_length,
                  const char *value, size_t value_length, int *created,
                  KvsError *err)
{
    int result;

    if (kvs_validate_key(key, key_length, err) != 0 ||
        kvs_validate_value(value, value_length, err) != 0) {
        return -1;
    }

    kvs_mutex_lock(&store->lock);
    result = kvs_map_set(&store->map, key, key_length, value, value_length,
                         created, err);
    kvs_mutex_unlock(&store->lock);
    return result;
}

int kvs_store_get(KvStore *store, const char *key, size_t key_length,
                  char **value, size_t *value_length, KvsError *err)
{
    KvEntry *entry;
    char *copy;

    if (kvs_validate_key(key, key_length, err) != 0) {
        return -1;
    }

    kvs_mutex_lock(&store->lock);
    entry = kvs_map_get(&store->map, key, key_length);
    if (entry == NULL) {
        kvs_mutex_unlock(&store->lock);
        kvs_error_set(err, KVS_ERR_NOT_FOUND, "Key not found: %.*s",
                      (int)key_length, key);
        return -1;
    }
    copy = (char *)malloc(entry->value_length + 1);
    if (copy == NULL) {
        kvs_mutex_unlock(&store->lock);
        kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
        return -1;
    }
    if (entry->value_length > 0) {
        memcpy(copy, entry->value, entry->value_length);
    }
    copy[entry->value_length] = '\0';
    *value_length = entry->value_length;
    kvs_mutex_unlock(&store->lock);

    *value = copy;
    return 0;
}

int kvs_store_exists(KvStore *store, const char *key, size_t key_length,
                     int *exists, KvsError *err)
{
    if (kvs_validate_key(key, key_length, err) != 0) {
        return -1;
    }

    kvs_mutex_lock(&store->lock);
    *exists = kvs_map_get(&store->map, key, key_length) != NULL;
    kvs_mutex_unlock(&store->lock);
    return 0;
}

int kvs_store_delete(KvStore *store, const char *key, size_t key_length,
                     int *deleted, KvsError *err)
{
    int result;

    if (kvs_validate_key(key, key_length, err) != 0) {
        return -1;
    }

    kvs_mutex_lock(&store->lock);
    result = kvs_map_remove(&store->map, key, key_length, deleted);
    kvs_mutex_unlock(&store->lock);
    return result;
}

int kvs_store_snapshot(KvStore *store, KvMap *copy, KvsError *err)
{
    int result;

    kvs_mutex_lock(&store->lock);
    result = kvs_map_clone(&store->map, copy, err);
    kvs_mutex_unlock(&store->lock);
    return result;
}

int kvs_store_replace_all(KvStore *store, const KvMap *entries,
                          size_t *count, KvsError *err)
{
    KvMap clean;
    KvMap old;
    size_t index;
    size_t new_count = 0;

    kvs_map_init(&clean);

    for (index = 0; index < entries->bucket_count; index++) {
        const KvEntry *entry = entries->buckets[index];
        while (entry != NULL) {
            if (kvs_validate_key(entry->key, entry->key_length, err) != 0 ||
                kvs_validate_value(entry->value, entry->value_length, err) != 0) {
                kvs_map_free(&clean);
                return -1;
            }
            if (kvs_map_set(&clean, entry->key, entry->key_length,
                            entry->value, entry->value_length, NULL, err) != 0) {
                kvs_map_free(&clean);
                return -1;
            }
            entry = entry->next;
        }
    }

    new_count = kvs_map_count(&clean);
    kvs_mutex_lock(&store->lock);
    old = store->map;
    store->map = clean;
    kvs_mutex_unlock(&store->lock);

    kvs_map_free(&old);
    if (count != NULL) {
        *count = new_count;
    }
    return 0;
}

size_t kvs_store_clear(KvStore *store)
{
    size_t count;

    kvs_mutex_lock(&store->lock);
    count = kvs_map_count(&store->map);
    kvs_map_clear(&store->map);
    kvs_mutex_unlock(&store->lock);
    return count;
}

size_t kvs_store_count(KvStore *store)
{
    size_t count;

    kvs_mutex_lock(&store->lock);
    count = kvs_map_count(&store->map);
    kvs_mutex_unlock(&store->lock);
    return count;
}

static int item_compare(const void *left, const void *right)
{
    const KvItem *a = (const KvItem *)left;
    const KvItem *b = (const KvItem *)right;
    size_t index;
    size_t limit = a->key_length < b->key_length ? a->key_length : b->key_length;

    for (index = 0; index < limit; index++) {
        int ca = kvs_ascii_tolower((unsigned char)a->key[index]);
        int cb = kvs_ascii_tolower((unsigned char)b->key[index]);
        if (ca != cb) {
            return ca - cb;
        }
    }
    if (a->key_length != b->key_length) {
        return a->key_length < b->key_length ? -1 : 1;
    }
    return memcmp(a->key, b->key, a->key_length);
}

int kvs_store_items_sorted(KvStore *store, KvItem **items, size_t *count,
                           KvsError *err)
{
    size_t total;
    size_t index = 0;
    size_t bucket;
    KvItem *array;

    kvs_mutex_lock(&store->lock);
    total = kvs_map_count(&store->map);
    array = (KvItem *)calloc(total == 0 ? 1 : total, sizeof(KvItem));
    if (array == NULL) {
        kvs_mutex_unlock(&store->lock);
        kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
        return -1;
    }

    for (bucket = 0; bucket < store->map.bucket_count; bucket++) {
        KvEntry *entry = store->map.buckets[bucket];
        while (entry != NULL) {
            KvItem *item = &array[index];
            item->key = (char *)malloc(entry->key_length + 1);
            item->value = (char *)malloc(entry->value_length + 1);
            if (item->key == NULL || item->value == NULL) {
                free(item->key);
                free(item->value);
                kvs_mutex_unlock(&store->lock);
                kvs_store_items_free(array, index);
                kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
                return -1;
            }
            memcpy(item->key, entry->key, entry->key_length);
            item->key[entry->key_length] = '\0';
            item->key_length = entry->key_length;
            if (entry->value_length > 0) {
                memcpy(item->value, entry->value, entry->value_length);
            }
            item->value[entry->value_length] = '\0';
            item->value_length = entry->value_length;
            index++;
            entry = entry->next;
        }
    }
    kvs_mutex_unlock(&store->lock);

    if (index > 1) {
        qsort(array, index, sizeof(KvItem), item_compare);
    }
    *items = array;
    *count = index;
    return 0;
}

void kvs_store_items_free(KvItem *items, size_t count)
{
    size_t index;

    if (items == NULL) {
        return;
    }
    for (index = 0; index < count; index++) {
        free(items[index].key);
        free(items[index].value);
    }
    free(items);
}
