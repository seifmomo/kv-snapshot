#ifndef KVS_HASHMAP_H
#define KVS_HASHMAP_H

#include <stddef.h>
#include <stdint.h>

#include "error.h"

typedef struct KvEntry {
    char *key;
    size_t key_length;
    char *value;
    size_t value_length;
    uint64_t hash;
    struct KvEntry *next;
} KvEntry;

typedef struct {
    KvEntry **buckets;
    size_t bucket_count;
    size_t count;
} KvMap;

void kvs_map_init(KvMap *map);
void kvs_map_free(KvMap *map);
KvEntry *kvs_map_get(const KvMap *map, const char *key, size_t key_length);
int kvs_map_set(KvMap *map, const char *key, size_t key_length,
                const char *value, size_t value_length, int *created,
                KvsError *err);
int kvs_map_remove(KvMap *map, const char *key, size_t key_length,
                   int *removed);
int kvs_map_clone(const KvMap *source, KvMap *destination, KvsError *err);
void kvs_map_clear(KvMap *map);
size_t kvs_map_count(const KvMap *map);

#endif /* KVS_HASHMAP_H */
