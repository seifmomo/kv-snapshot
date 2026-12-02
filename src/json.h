#ifndef KVS_JSON_H
#define KVS_JSON_H

#include <stddef.h>

#include "buffer.h"
#include "error.h"

typedef struct {
    char *key;
    size_t key_length;
    char *value;
    size_t value_length;
    int is_string;
} KvsJsonField;

typedef struct {
    KvsJsonField *fields;
    size_t count;
    size_t capacity;
} KvsJsonObject;

int kvs_json_parse_object(const char *data, size_t length,
                          KvsJsonObject *object, KvsError *err);
void kvs_json_object_free(KvsJsonObject *object);
const KvsJsonField *kvs_json_get(const KvsJsonObject *object,
                                 const char *key);
int kvs_json_append_string(KvsBuffer *buffer, const char *text,
                           size_t length);

#endif /* KVS_JSON_H */
