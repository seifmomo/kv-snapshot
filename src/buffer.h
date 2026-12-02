#ifndef KVS_BUFFER_H
#define KVS_BUFFER_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

/*
 * A small growable byte buffer.  It is always NUL-terminated so the result can
 * be printed, while the length still allows values that contain NUL bytes.
 */
typedef struct {
    char *data;
    size_t length;
    size_t capacity;
} KvsBuffer;

void kvs_buf_init(KvsBuffer *buffer);
void kvs_buf_free(KvsBuffer *buffer);
int kvs_buf_reserve(KvsBuffer *buffer, size_t extra);
int kvs_buf_append(KvsBuffer *buffer, const void *data, size_t length);
int kvs_buf_append_str(KvsBuffer *buffer, const char *text);
int kvs_buf_append_char(KvsBuffer *buffer, char ch);
int kvs_buf_printf(KvsBuffer *buffer, const char *format, ...);
int kvs_buf_vprintf(KvsBuffer *buffer, const char *format, va_list args);
int kvs_buf_append_u64(KvsBuffer *buffer, uint64_t value);
int kvs_buf_append_i64(KvsBuffer *buffer, int64_t value);

#endif /* KVS_BUFFER_H */
