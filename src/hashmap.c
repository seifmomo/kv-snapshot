#include "hashmap.h"

#include <stdlib.h>
#include <string.h>

#include "util.h"

#define KVS_INITIAL_BUCKETS 16

static uint64_t hash_bytes(const char *data, size_t length)
{
    uint64_t hash = 1469598103934665603ULL;
    size_t index;

    for (index = 0; index < length; index++) {
        hash ^= (unsigned char)data[index];
        hash *= 1099511628211ULL;
    }
    return hash;
}

static int map_resize(KvMap *map, size_t bucket_count)
{
    KvEntry **buckets;
    size_t index;

    buckets = (KvEntry **)calloc(bucket_count, sizeof(KvEntry *));
    if (buckets == NULL) {
        return -1;
    }

    for (index = 0; index < map->bucket_count; index++) {
        KvEntry *entry = map->buckets[index];
        while (entry != NULL) {
            KvEntry *next = entry->next;
            size_t slot = (size_t)(entry->hash % bucket_count);
            entry->next = buckets[slot];
            buckets[slot] = entry;
            entry = next;
        }
    }

    free(map->buckets);
    map->buckets = buckets;
    map->bucket_count = bucket_count;
    return 0;
}

void kvs_map_init(KvMap *map)
{
    map->buckets = NULL;
    map->bucket_count = 0;
    map->count = 0;
}

void kvs_map_free(KvMap *map)
{
    size_t index;

    if (map == NULL) {
        return;
    }
    for (index = 0; index < map->bucket_count; index++) {
        KvEntry *entry = map->buckets[index];
        while (entry != NULL) {
            KvEntry *next = entry->next;
            free(entry->key);
            free(entry->value);
            free(entry);
            entry = next;
        }
    }
    free(map->buckets);
    map->buckets = NULL;
    map->bucket_count = 0;
    map->count = 0;
}

KvEntry *kvs_map_get(const KvMap *map, const char *key, size_t key_length)
{
    uint64_t hash;
    size_t slot;
    KvEntry *entry;

    if (map == NULL || map->bucket_count == 0) {
        return NULL;
    }
    hash = hash_bytes(key, key_length);
    slot = (size_t)(hash % map->bucket_count);
    entry = map->buckets[slot];
    while (entry != NULL) {
        if (entry->hash == hash && entry->key_length == key_length &&
            memcmp(entry->key, key, key_length) == 0) {
            return entry;
        }
        entry = entry->next;
    }
    return NULL;
}

static int map_ensure_capacity(KvMap *map, KvsError *err)
{
    if (map->bucket_count == 0) {
        if (map_resize(map, KVS_INITIAL_BUCKETS) != 0) {
            kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
            return -1;
        }
    } else if (map->count + 1 > map->bucket_count - map->bucket_count / 4) {
        if (map->bucket_count > ((size_t)-1) / 2 ||
            map_resize(map, map->bucket_count * 2) != 0) {
            kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
            return -1;
        }
    }
    return 0;
}

int kvs_map_set(KvMap *map, const char *key, size_t key_length,
                const char *value, size_t value_length, int *created,
                KvsError *err)
{
    uint64_t hash;
    size_t slot;
    KvEntry *entry;
    char *value_copy;

    if (map == NULL || key == NULL || (value == NULL && value_length > 0)) {
        kvs_error_set(err, KVS_ERR_INTERNAL, "Invalid map arguments.");
        return -1;
    }
    if (created != NULL) {
        *created = 0;
    }

    hash = hash_bytes(key, key_length);
    if (map->bucket_count > 0) {
        slot = (size_t)(hash % map->bucket_count);
        entry = map->buckets[slot];
        while (entry != NULL) {
            if (entry->hash == hash && entry->key_length == key_length &&
                memcmp(entry->key, key, key_length) == 0) {
                value_copy = (char *)malloc(value_length + 1);
                if (value_copy == NULL) {
                    kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
                    return -1;
                }
                if (value_length > 0) {
                    memcpy(value_copy, value, value_length);
                }
                value_copy[value_length] = '\0';
                free(entry->value);
                entry->value = value_copy;
                entry->value_length = value_length;
                return 0;
            }
            entry = entry->next;
        }
    }

    if (map_ensure_capacity(map, err) != 0) {
        return -1;
    }

    entry = (KvEntry *)calloc(1, sizeof(KvEntry));
    if (entry == NULL) {
        kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
        return -1;
    }
    entry->key = (char *)malloc(key_length + 1);
    entry->value = (char *)malloc(value_length + 1);
    if (entry->key == NULL || entry->value == NULL) {
        free(entry->key);
        free(entry->value);
        free(entry);
        kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
        return -1;
    }
    if (key_length > 0) {
        memcpy(entry->key, key, key_length);
    }
    entry->key[key_length] = '\0';
    if (value_length > 0) {
        memcpy(entry->value, value, value_length);
    }
    entry->value[value_length] = '\0';
    entry->key_length = key_length;
    entry->value_length = value_length;
    entry->hash = hash;

    slot = (size_t)(hash % map->bucket_count);
    entry->next = map->buckets[slot];
    map->buckets[slot] = entry;
    map->count++;
    if (created != NULL) {
        *created = 1;
    }
    return 0;
}

int kvs_map_remove(KvMap *map, const char *key, size_t key_length,
                   int *removed)
{
    uint64_t hash;
    size_t slot;
    KvEntry *entry;
    KvEntry *previous = NULL;

    if (removed != NULL) {
        *removed = 0;
    }
    if (map == NULL || map->bucket_count == 0) {
        return 0;
    }
    hash = hash_bytes(key, key_length);
    slot = (size_t)(hash % map->bucket_count);
    entry = map->buckets[slot];
    while (entry != NULL) {
        if (entry->hash == hash && entry->key_length == key_length &&
            memcmp(entry->key, key, key_length) == 0) {
            if (previous == NULL) {
                map->buckets[slot] = entry->next;
            } else {
                previous->next = entry->next;
            }
            free(entry->key);
            free(entry->value);
            free(entry);
            map->count--;
            if (removed != NULL) {
                *removed = 1;
            }
            return 0;
        }
        previous = entry;
        entry = entry->next;
    }
    return 0;
}

int kvs_map_clone(const KvMap *source, KvMap *destination, KvsError *err)
{
    size_t index;

    kvs_map_init(destination);
    if (source == NULL) {
        return 0;
    }
    if (source->bucket_count > 0) {
        if (map_resize(destination, source->bucket_count) != 0) {
            kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
            return -1;
        }
    }
    for (index = 0; index < source->bucket_count; index++) {
        const KvEntry *entry = source->buckets[index];
        while (entry != NULL) {
            if (kvs_map_set(destination, entry->key, entry->key_length,
                            entry->value, entry->value_length, NULL, err) != 0) {
                kvs_map_free(destination);
                return -1;
            }
            entry = entry->next;
        }
    }
    return 0;
}

void kvs_map_clear(KvMap *map)
{
    size_t index;

    if (map == NULL) {
        return;
    }
    for (index = 0; index < map->bucket_count; index++) {
        KvEntry *entry = map->buckets[index];
        while (entry != NULL) {
            KvEntry *next = entry->next;
            free(entry->key);
            free(entry->value);
            free(entry);
            entry = next;
        }
        map->buckets[index] = NULL;
    }
    map->count = 0;
}

size_t kvs_map_count(const KvMap *map)
{
    return map == NULL ? 0 : map->count;
}
