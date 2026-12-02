#ifndef KVS_SHA256_H
#define KVS_SHA256_H

#include <stddef.h>
#include <stdint.h>

#define KVS_SHA256_SIZE 32

typedef struct {
    uint32_t state[8];
    uint64_t bit_length;
    unsigned char block[64];
    size_t block_length;
} KvsSha256;

void kvs_sha256_init(KvsSha256 *context);
void kvs_sha256_update(KvsSha256 *context, const void *data, size_t length);
void kvs_sha256_final(KvsSha256 *context, unsigned char digest[KVS_SHA256_SIZE]);
void kvs_sha256(const void *data, size_t length,
                unsigned char digest[KVS_SHA256_SIZE]);

#endif /* KVS_SHA256_H */
