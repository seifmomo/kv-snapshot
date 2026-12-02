#include "buffer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

void kvs_buf_init(KvsBuffer *buffer)
{
    buffer->data = NULL;
    buffer->length = 0;
    buffer->capacity = 0;
}

void kvs_buf_free(KvsBuffer *buffer)
{
    if (buffer == NULL) {
        return;
    }
    free(buffer->data);
    buffer->data = NULL;
    buffer->length = 0;
    buffer->capacity = 0;
}

int kvs_buf_reserve(KvsBuffer *buffer, size_t extra)
{
    size_t needed;
    size_t capacity;
    char *grown;

    if (buffer == NULL) {
        return -1;
    }
    if (extra > (size_t)-1 - buffer->length - 1) {
        return -1;
    }

    needed = buffer->length + extra + 1;
    if (needed <= buffer->capacity) {
        return 0;
    }

    capacity = buffer->capacity == 0 ? 64 : buffer->capacity;
    while (capacity < needed) {
        if (capacity > (size_t)-1 / 2) {
            capacity = needed;
            break;
        }
        capacity *= 2;
    }

    grown = (char *)realloc(buffer->data, capacity);
    if (grown == NULL) {
        return -1;
    }
    buffer->data = grown;
    buffer->capacity = capacity;
    return 0;
}

int kvs_buf_append(KvsBuffer *buffer, const void *data, size_t length)
{
    if (kvs_buf_reserve(buffer, length) != 0) {
        return -1;
    }
    if (length > 0) {
        memcpy(buffer->data + buffer->length, data, length);
    }
    buffer->length += length;
    buffer->data[buffer->length] = '\0';
    return 0;
}

int kvs_buf_append_str(KvsBuffer *buffer, const char *text)
{
    return kvs_buf_append(buffer, text, strlen(text));
}

int kvs_buf_append_char(KvsBuffer *buffer, char ch)
{
    return kvs_buf_append(buffer, &ch, 1);
}

int kvs_buf_vprintf(KvsBuffer *buffer, const char *format, va_list args)
{
    va_list copy;
    char stack[512];
    int needed;

    va_copy(copy, args);
    needed = vsnprintf(stack, sizeof(stack), format, copy);
    va_end(copy);

    if (needed >= 0 && (size_t)needed < sizeof(stack)) {
        return kvs_buf_append(buffer, stack, (size_t)needed);
    }

    if (needed >= 0) {
        char *heap = (char *)malloc((size_t)needed + 1);
        int result;

        if (heap == NULL) {
            return -1;
        }
        va_copy(copy, args);
        vsnprintf(heap, (size_t)needed + 1, format, copy);
        va_end(copy);
        result = kvs_buf_append(buffer, heap, (size_t)needed);
        free(heap);
        return result;
    }

    /*
     * Older Windows C runtimes return -1 when the stack buffer is too small.
     * Grow a temporary buffer until the formatted text fits.
     */
    {
        size_t capacity = 1024;
        while (capacity <= 65536) {
            char *heap = (char *)malloc(capacity);
            int written;

            if (heap == NULL) {
                return -1;
            }
            va_copy(copy, args);
            written = vsnprintf(heap, capacity, format, copy);
            va_end(copy);
            if (written >= 0 && (size_t)written < capacity) {
                int result = kvs_buf_append(buffer, heap, (size_t)written);
                free(heap);
                return result;
            }
            free(heap);
            capacity *= 2;
        }
    }
    return -1;
}

int kvs_buf_printf(KvsBuffer *buffer, const char *format, ...)
{
    va_list args;
    int result;

    va_start(args, format);
    result = kvs_buf_vprintf(buffer, format, args);
    va_end(args);
    return result;
}

int kvs_buf_append_u64(KvsBuffer *buffer, uint64_t value)
{
    char text[32];

    kvs_format_u64(value, text, sizeof(text));
    return kvs_buf_append_str(buffer, text);
}

int kvs_buf_append_i64(KvsBuffer *buffer, int64_t value)
{
    char text[32];

    if (value < 0) {
        if (kvs_buf_append_char(buffer, '-') != 0) {
            return -1;
        }
        /*
         * Negating INT64_MIN would overflow, so format its magnitude with
         * unsigned arithmetic.
         */
        kvs_format_u64((uint64_t)(-(value + 1)) + 1, text, sizeof(text));
    } else {
        kvs_format_u64((uint64_t)value, text, sizeof(text));
    }
    return kvs_buf_append_str(buffer, text);
}
