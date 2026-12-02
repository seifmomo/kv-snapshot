#ifndef KVS_STORE_H
#define KVS_STORE_H

#include <stddef.h>

#include "error.h"
#include "hashmap.h"
#include "platform.h"

#define KVS_MAX_KEY_BYTES 256
#define KVS_MAX_VALUE_BYTES (64 * 1024)
#define KVS_MAX_ENTRIES 100000

typedef struct {
    char *key;
    size_t key_length;
    char *value;
    size_t value_length;
} KvItem;

typedef struct {
    KvMap map;
    KvsMutex lock;
} KvStore;

int kvs_validate_key(const char *key, size_t key_length, KvsError *err);
int kvs_validate_value(const char *value, size_t value_length, KvsError *err);

int kvs_store_init(KvStore *store, KvsError *err);
void kvs_store_free(KvStore *store);
int kvs_store_set(KvStore *store, const char *key, size_t key_length,
                  const char *value, size_t value_length, int *created,
                  KvsError *err);
int kvs_store_get(KvStore *store, const char *key, size_t key_length,
                  char **value, size_t *value_length, KvsError *err);
int kvs_store_exists(KvStore *store, const char *key, size_t key_length,
                     int *exists, KvsError *err);
int kvs_store_delete(KvStore *store, const char *key, size_t key_length,
                     int *deleted, KvsError *err);
int kvs_store_snapshot(KvStore *store, KvMap *copy, KvsError *err);
int kvs_store_replace_all(KvStore *store, const KvMap *entries,
                          size_t *count, KvsError *err);
size_t kvs_store_clear(KvStore *store);
size_t kvs_store_count(KvStore *store);
int kvs_store_items_sorted(KvStore *store, KvItem **items, size_t *count,
                           KvsError *err);
void kvs_store_items_free(KvItem *items, size_t count);

#endif /* KVS_STORE_H */
