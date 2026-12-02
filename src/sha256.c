#include "sha256.h"

#include <string.h>

static const uint32_t K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static uint32_t rotate_right(uint32_t value, unsigned count)
{
    return (value >> count) | (value << (32 - count));
}

static void sha256_transform(KvsSha256 *context, const unsigned char block[64])
{
    uint32_t w[64];
    uint32_t a, b, c, d, e, f, g, h;
    unsigned index;

    for (index = 0; index < 16; index++) {
        w[index] = ((uint32_t)block[index * 4] << 24) |
                   ((uint32_t)block[index * 4 + 1] << 16) |
                   ((uint32_t)block[index * 4 + 2] << 8) |
                   (uint32_t)block[index * 4 + 3];
    }
    for (index = 16; index < 64; index++) {
        uint32_t s0 = rotate_right(w[index - 15], 7) ^
                      rotate_right(w[index - 15], 18) ^
                      (w[index - 15] >> 3);
        uint32_t s1 = rotate_right(w[index - 2], 17) ^
                      rotate_right(w[index - 2], 19) ^
                      (w[index - 2] >> 10);
        w[index] = w[index - 16] + s0 + w[index - 7] + s1;
    }

    a = context->state[0];
    b = context->state[1];
    c = context->state[2];
    d = context->state[3];
    e = context->state[4];
    f = context->state[5];
    g = context->state[6];
    h = context->state[7];

    for (index = 0; index < 64; index++) {
        uint32_t s1 = rotate_right(e, 6) ^ rotate_right(e, 11) ^
                      rotate_right(e, 25);
        uint32_t choose = (e & f) ^ ((~e) & g);
        uint32_t temp1 = h + s1 + choose + K[index] + w[index];
        uint32_t s0 = rotate_right(a, 2) ^ rotate_right(a, 13) ^
                      rotate_right(a, 22);
        uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = s0 + majority;

        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    context->state[0] += a;
    context->state[1] += b;
    context->state[2] += c;
    context->state[3] += d;
    context->state[4] += e;
    context->state[5] += f;
    context->state[6] += g;
    context->state[7] += h;
}

void kvs_sha256_init(KvsSha256 *context)
{
    context->state[0] = 0x6a09e667u;
    context->state[1] = 0xbb67ae85u;
    context->state[2] = 0x3c6ef372u;
    context->state[3] = 0xa54ff53au;
    context->state[4] = 0x510e527fu;
    context->state[5] = 0x9b05688cu;
    context->state[6] = 0x1f83d9abu;
    context->state[7] = 0x5be0cd19u;
    context->bit_length = 0;
    context->block_length = 0;
}

void kvs_sha256_update(KvsSha256 *context, const void *data, size_t length)
{
    const unsigned char *bytes = (const unsigned char *)data;
    size_t offset = 0;

    if (length == 0) {
        return;
    }

    context->bit_length += (uint64_t)length * 8;

    while (offset < length) {
        size_t available = 64 - context->block_length;
        size_t take = length - offset < available ? length - offset : available;

        memcpy(context->block + context->block_length, bytes + offset, take);
        context->block_length += take;
        offset += take;

        if (context->block_length == 64) {
            sha256_transform(context, context->block);
            context->block_length = 0;
        }
    }
}

void kvs_sha256_final(KvsSha256 *context, unsigned char digest[KVS_SHA256_SIZE])
{
    uint64_t bit_length = context->bit_length;
    unsigned index;

    context->block[context->block_length++] = 0x80;
    if (context->block_length > 56) {
        while (context->block_length < 64) {
            context->block[context->block_length++] = 0;
        }
        sha256_transform(context, context->block);
        context->block_length = 0;
    }
    while (context->block_length < 56) {
        context->block[context->block_length++] = 0;
    }
    for (index = 0; index < 8; index++) {
        context->block[56 + index] =
            (unsigned char)(bit_length >> (56 - index * 8));
    }
    sha256_transform(context, context->block);

    for (index = 0; index < 8; index++) {
        digest[index * 4] = (unsigned char)(context->state[index] >> 24);
        digest[index * 4 + 1] = (unsigned char)(context->state[index] >> 16);
        digest[index * 4 + 2] = (unsigned char)(context->state[index] >> 8);
        digest[index * 4 + 3] = (unsigned char)(context->state[index]);
    }
}

void kvs_sha256(const void *data, size_t length,
                unsigned char digest[KVS_SHA256_SIZE])
{
    KvsSha256 context;

    kvs_sha256_init(&context);
    kvs_sha256_update(&context, data, length);
    kvs_sha256_final(&context, digest);
}
