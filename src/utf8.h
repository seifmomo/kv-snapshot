#ifndef KVS_UTF8_H
#define KVS_UTF8_H

#include <stddef.h>
#include <stdint.h>

/*
 * Strict UTF-8 helpers.  Overlong forms, surrogate code points, and values
 * above U+10FFFF are rejected, matching the Python prototype's behaviour.
 */
int kvs_utf8_decode(const unsigned char *text, size_t length,
                    size_t *consumed, uint32_t *codepoint);
int kvs_utf8_validate(const char *text, size_t length);
size_t kvs_utf8_count(const char *text, size_t length);
int kvs_utf8_is_space(uint32_t codepoint);
int kvs_utf8_all_whitespace(const char *text, size_t length);
size_t kvs_utf8_encode(uint32_t codepoint, char output[4]);

#endif /* KVS_UTF8_H */
