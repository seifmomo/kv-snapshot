#ifndef KVS_UTIL_H
#define KVS_UTIL_H

#include <stddef.h>
#include <stdint.h>

char *kvs_strdup(const char *text);
char *kvs_strndup(const char *text, size_t length);
int kvs_ascii_tolower(int ch);
int kvs_ascii_strcasecmp(const char *left, const char *right);
int kvs_ascii_strncasecmp(const char *left, const char *right, size_t length);
int kvs_parse_u32(const char *text, size_t length, uint32_t *value);
void kvs_format_u64(uint64_t value, char *buffer, size_t size);
void kvs_format_u64_commas(uint64_t value, char *buffer, size_t size);
int kvs_ends_with(const char *text, const char *suffix);

#endif /* KVS_UTIL_H */
