#include "utf8.h"

int kvs_utf8_decode(const unsigned char *text, size_t length,
                    size_t *consumed, uint32_t *codepoint)
{
    unsigned char first;
    uint32_t value;

    if (text == NULL || length == 0 || consumed == NULL || codepoint == NULL) {
        return 0;
    }

    first = text[0];
    if (first < 0x80) {
        *consumed = 1;
        *codepoint = first;
        return 1;
    }

    if (first >= 0xC2 && first <= 0xDF) {
        if (length < 2 || (text[1] & 0xC0) != 0x80) {
            return 0;
        }
        *consumed = 2;
        *codepoint = ((uint32_t)(first & 0x1F) << 6) |
                     (uint32_t)(text[1] & 0x3F);
        return 1;
    }

    if (first >= 0xE0 && first <= 0xEF) {
        if (length < 3 || (text[1] & 0xC0) != 0x80 || (text[2] & 0xC0) != 0x80) {
            return 0;
        }
        if (first == 0xE0 && text[1] < 0xA0) {
            return 0; /* overlong */
        }
        if (first == 0xED && text[1] > 0x9F) {
            return 0; /* UTF-16 surrogate */
        }
        value = ((uint32_t)(first & 0x0F) << 12) |
                ((uint32_t)(text[1] & 0x3F) << 6) |
                (uint32_t)(text[2] & 0x3F);
        *consumed = 3;
        *codepoint = value;
        return 1;
    }

    if (first >= 0xF0 && first <= 0xF4) {
        if (length < 4 || (text[1] & 0xC0) != 0x80 ||
            (text[2] & 0xC0) != 0x80 || (text[3] & 0xC0) != 0x80) {
            return 0;
        }
        if (first == 0xF0 && text[1] < 0x90) {
            return 0; /* overlong */
        }
        if (first == 0xF4 && text[1] > 0x8F) {
            return 0; /* above U+10FFFF */
        }
        value = ((uint32_t)(first & 0x07) << 18) |
                ((uint32_t)(text[1] & 0x3F) << 12) |
                ((uint32_t)(text[2] & 0x3F) << 6) |
                (uint32_t)(text[3] & 0x3F);
        *consumed = 4;
        *codepoint = value;
        return 1;
    }

    return 0;
}

int kvs_utf8_validate(const char *text, size_t length)
{
    size_t offset = 0;

    while (offset < length) {
        size_t used = 0;
        uint32_t codepoint = 0;
        if (!kvs_utf8_decode((const unsigned char *)text + offset,
                             length - offset, &used, &codepoint)) {
            return 0;
        }
        offset += used;
    }
    return 1;
}

size_t kvs_utf8_count(const char *text, size_t length)
{
    size_t offset = 0;
    size_t count = 0;

    while (offset < length) {
        size_t used = 0;
        uint32_t codepoint = 0;
        if (!kvs_utf8_decode((const unsigned char *)text + offset,
                             length - offset, &used, &codepoint)) {
            break;
        }
        offset += used;
        count++;
    }
    return count;
}

int kvs_utf8_is_space(uint32_t codepoint)
{
    if (codepoint >= 0x09 && codepoint <= 0x0D) {
        return 1;
    }
    if (codepoint >= 0x1C && codepoint <= 0x20) {
        return 1;
    }
    if (codepoint == 0x85 || codepoint == 0xA0 || codepoint == 0x1680) {
        return 1;
    }
    if (codepoint >= 0x2000 && codepoint <= 0x200A) {
        return 1;
    }
    if (codepoint == 0x2028 || codepoint == 0x2029 ||
        codepoint == 0x202F || codepoint == 0x205F ||
        codepoint == 0x3000) {
        return 1;
    }
    return 0;
}

int kvs_utf8_all_whitespace(const char *text, size_t length)
{
    size_t offset = 0;
    int saw_character = 0;

    while (offset < length) {
        size_t used = 0;
        uint32_t codepoint = 0;
        if (!kvs_utf8_decode((const unsigned char *)text + offset,
                             length - offset, &used, &codepoint)) {
            return 0;
        }
        if (!kvs_utf8_is_space(codepoint)) {
            return 0;
        }
        saw_character = 1;
        offset += used;
    }
    return saw_character;
}

size_t kvs_utf8_encode(uint32_t codepoint, char output[4])
{
    if (codepoint <= 0x7F) {
        output[0] = (char)codepoint;
        return 1;
    }
    if (codepoint <= 0x7FF) {
        output[0] = (char)(0xC0 | (codepoint >> 6));
        output[1] = (char)(0x80 | (codepoint & 0x3F));
        return 2;
    }
    if (codepoint >= 0xD800 && codepoint <= 0xDFFF) {
        return 0;
    }
    if (codepoint <= 0xFFFF) {
        output[0] = (char)(0xE0 | (codepoint >> 12));
        output[1] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
        output[2] = (char)(0x80 | (codepoint & 0x3F));
        return 3;
    }
    if (codepoint <= 0x10FFFF) {
        output[0] = (char)(0xF0 | (codepoint >> 18));
        output[1] = (char)(0x80 | ((codepoint >> 12) & 0x3F));
        output[2] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
        output[3] = (char)(0x80 | (codepoint & 0x3F));
        return 4;
    }
    return 0;
}
