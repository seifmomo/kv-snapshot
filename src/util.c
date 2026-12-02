#include "util.h"

#include <stdlib.h>
#include <string.h>

char *kvs_strdup(const char *text)
{
    size_t length;
    char *copy;

    if (text == NULL) {
        return NULL;
    }
    length = strlen(text);
    copy = (char *)malloc(length + 1);
    if (copy == NULL) {
        return NULL;
    }
    memcpy(copy, text, length + 1);
    return copy;
}

char *kvs_strndup(const char *text, size_t length)
{
    char *copy = (char *)malloc(length + 1);

    if (copy == NULL) {
        return NULL;
    }
    if (length > 0) {
        memcpy(copy, text, length);
    }
    copy[length] = '\0';
    return copy;
}

int kvs_ascii_tolower(int ch)
{
    if (ch >= 'A' && ch <= 'Z') {
        return ch + ('a' - 'A');
    }
    return ch;
}

int kvs_ascii_strcasecmp(const char *left, const char *right)
{
    while (*left != '\0' && *right != '\0') {
        int a = kvs_ascii_tolower((unsigned char)*left);
        int b = kvs_ascii_tolower((unsigned char)*right);
        if (a != b) {
            return a - b;
        }
        left++;
        right++;
    }
    return kvs_ascii_tolower((unsigned char)*left) -
           kvs_ascii_tolower((unsigned char)*right);
}

int kvs_ascii_strncasecmp(const char *left, const char *right, size_t length)
{
    size_t index;

    for (index = 0; index < length; index++) {
        int a = kvs_ascii_tolower((unsigned char)left[index]);
        int b = kvs_ascii_tolower((unsigned char)right[index]);
        if (a != b) {
            return a - b;
        }
        if (left[index] == '\0' || right[index] == '\0') {
            return 0;
        }
    }
    return 0;
}

int kvs_parse_u32(const char *text, size_t length, uint32_t *value)
{
    uint64_t result = 0;
    size_t index;

    if (length == 0 || text == NULL || value == NULL) {
        return 0;
    }
    for (index = 0; index < length; index++) {
        unsigned char ch = (unsigned char)text[index];
        if (ch < '0' || ch > '9') {
            return 0;
        }
        result = result * 10 + (uint64_t)(ch - '0');
        if (result > 0xFFFFFFFFULL) {
            return 0;
        }
    }
    *value = (uint32_t)result;
    return 1;
}

void kvs_format_u64(uint64_t value, char *buffer, size_t size)
{
    char digits[32];
    size_t count = 0;
    size_t index = 0;

    if (size == 0) {
        return;
    }
    if (value == 0) {
        if (size >= 2) {
            buffer[0] = '0';
            buffer[1] = '\0';
        } else {
            buffer[0] = '\0';
        }
        return;
    }

    while (value > 0 && count < sizeof(digits)) {
        digits[count++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (count > 0 && index + 1 < size) {
        buffer[index++] = digits[--count];
    }
    buffer[index] = '\0';
}

void kvs_format_u64_commas(uint64_t value, char *buffer, size_t size)
{
    char plain[32];
    size_t length;
    size_t index;
    size_t out = 0;

    if (size == 0) {
        return;
    }
    kvs_format_u64(value, plain, sizeof(plain));
    length = strlen(plain);

    for (index = 0; index < length; index++) {
        size_t remaining = length - index;
        if (index > 0 && remaining % 3 == 0 && out + 1 < size) {
            buffer[out++] = ',';
        }
        if (out + 1 < size) {
            buffer[out++] = plain[index];
        }
    }
    buffer[out] = '\0';
}

int kvs_ends_with(const char *text, const char *suffix)
{
    size_t text_length = strlen(text);
    size_t suffix_length = strlen(suffix);

    if (suffix_length > text_length) {
        return 0;
    }
    return memcmp(text + text_length - suffix_length, suffix, suffix_length) == 0;
}
