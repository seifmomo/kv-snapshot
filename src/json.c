#include "json.h"

#include <stdlib.h>
#include <string.h>

#include "utf8.h"
#include "util.h"

typedef struct {
    const unsigned char *data;
    size_t length;
    size_t position;
} JsonParser;

static void json_skip_whitespace(JsonParser *parser)
{
    while (parser->position < parser->length) {
        unsigned char ch = parser->data[parser->position];
        if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') {
            break;
        }
        parser->position++;
    }
}

static int json_expect(JsonParser *parser, unsigned char expected)
{
    if (parser->position >= parser->length ||
        parser->data[parser->position] != expected) {
        return 0;
    }
    parser->position++;
    return 1;
}

static int hex_value(unsigned char ch)
{
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return ch - 'a' + 10;
    }
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;
    }
    return -1;
}

static int json_parse_hex4(JsonParser *parser, uint32_t *value)
{
    uint32_t result = 0;
    int index;

    if (parser->position + 4 > parser->length) {
        return 0;
    }
    for (index = 0; index < 4; index++) {
        int digit = hex_value(parser->data[parser->position + (size_t)index]);
        if (digit < 0) {
            return 0;
        }
        result = (result << 4) | (uint32_t)digit;
    }
    parser->position += 4;
    *value = result;
    return 1;
}

static int json_parse_string(JsonParser *parser, char **text,
                             size_t *text_length, KvsError *err)
{
    KvsBuffer buffer;

    kvs_buf_init(&buffer);
    if (!json_expect(parser, '"')) {
        kvs_error_set(err, KVS_ERR_VALIDATION, "Body must be valid JSON.");
        return -1;
    }

    while (parser->position < parser->length) {
        unsigned char ch = parser->data[parser->position++];

        if (ch == '"') {
            if (buffer.data == NULL) {
                if (kvs_buf_append_char(&buffer, '\0') != 0) {
                    kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
                    kvs_buf_free(&buffer);
                    return -1;
                }
                buffer.length = 0;
                buffer.data[0] = '\0';
            }
            *text = buffer.data;
            *text_length = buffer.length;
            return 0;
        }

        if (ch == '\\') {
            unsigned char escape;
            if (parser->position >= parser->length) {
                kvs_error_set(err, KVS_ERR_VALIDATION,
                              "Body must be valid JSON.");
                kvs_buf_free(&buffer);
                return -1;
            }
            escape = parser->data[parser->position++];
            switch (escape) {
            case '"':
            case '\\':
            case '/':
                if (kvs_buf_append_char(&buffer, (char)escape) != 0) {
                    goto out_of_memory;
                }
                break;
            case 'b':
                if (kvs_buf_append_char(&buffer, '\b') != 0) {
                    goto out_of_memory;
                }
                break;
            case 'f':
                if (kvs_buf_append_char(&buffer, '\f') != 0) {
                    goto out_of_memory;
                }
                break;
            case 'n':
                if (kvs_buf_append_char(&buffer, '\n') != 0) {
                    goto out_of_memory;
                }
                break;
            case 'r':
                if (kvs_buf_append_char(&buffer, '\r') != 0) {
                    goto out_of_memory;
                }
                break;
            case 't':
                if (kvs_buf_append_char(&buffer, '\t') != 0) {
                    goto out_of_memory;
                }
                break;
            case 'u': {
                uint32_t codepoint;
                char encoded[4];
                size_t encoded_length;

                if (!json_parse_hex4(parser, &codepoint)) {
                    kvs_error_set(err, KVS_ERR_VALIDATION,
                                  "Body must be valid JSON.");
                    kvs_buf_free(&buffer);
                    return -1;
                }
                if (codepoint >= 0xD800 && codepoint <= 0xDBFF) {
                    uint32_t low;
                    if (parser->position + 2 > parser->length ||
                        parser->data[parser->position] != '\\' ||
                        parser->data[parser->position + 1] != 'u') {
                        kvs_error_set(err, KVS_ERR_VALIDATION,
                                      "Body must be valid JSON.");
                        kvs_buf_free(&buffer);
                        return -1;
                    }
                    parser->position += 2;
                    if (!json_parse_hex4(parser, &low) ||
                        low < 0xDC00 || low > 0xDFFF) {
                        kvs_error_set(err, KVS_ERR_VALIDATION,
                                      "Body must be valid JSON.");
                        kvs_buf_free(&buffer);
                        return -1;
                    }
                    codepoint = 0x10000 +
                                ((codepoint - 0xD800) << 10) +
                                (low - 0xDC00);
                } else if (codepoint >= 0xDC00 && codepoint <= 0xDFFF) {
                    kvs_error_set(err, KVS_ERR_VALIDATION,
                                  "Body must be valid JSON.");
                    kvs_buf_free(&buffer);
                    return -1;
                }
                encoded_length = kvs_utf8_encode(codepoint, encoded);
                if (encoded_length == 0 ||
                    kvs_buf_append(&buffer, encoded, encoded_length) != 0) {
                    goto out_of_memory;
                }
                break;
            }
            default:
                kvs_error_set(err, KVS_ERR_VALIDATION,
                              "Body must be valid JSON.");
                kvs_buf_free(&buffer);
                return -1;
            }
            continue;
        }

        if (ch < 0x20) {
            kvs_error_set(err, KVS_ERR_VALIDATION, "Body must be valid JSON.");
            kvs_buf_free(&buffer);
            return -1;
        }
        if (kvs_buf_append_char(&buffer, (char)ch) != 0) {
            goto out_of_memory;
        }
    }

    kvs_error_set(err, KVS_ERR_VALIDATION, "Body must be valid JSON.");
    kvs_buf_free(&buffer);
    return -1;

out_of_memory:
    kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
    kvs_buf_free(&buffer);
    return -1;
}

static int json_skip_value(JsonParser *parser, int depth);

static int json_skip_object(JsonParser *parser, int depth)
{
    if (!json_expect(parser, '{')) {
        return 0;
    }
    json_skip_whitespace(parser);
    if (json_expect(parser, '}')) {
        return 1;
    }
    for (;;) {
        char *key = NULL;
        size_t key_length = 0;
        KvsError ignored;

        kvs_error_clear(&ignored);
        if (json_parse_string(parser, &key, &key_length, &ignored) != 0) {
            return 0;
        }
        free(key);
        json_skip_whitespace(parser);
        if (!json_expect(parser, ':')) {
            return 0;
        }
        json_skip_whitespace(parser);
        if (!json_skip_value(parser, depth + 1)) {
            return 0;
        }
        json_skip_whitespace(parser);
        if (json_expect(parser, ',')) {
            json_skip_whitespace(parser);
            continue;
        }
        if (json_expect(parser, '}')) {
            return 1;
        }
        return 0;
    }
}

static int json_skip_array(JsonParser *parser, int depth)
{
    if (!json_expect(parser, '[')) {
        return 0;
    }
    json_skip_whitespace(parser);
    if (json_expect(parser, ']')) {
        return 1;
    }
    for (;;) {
        if (!json_skip_value(parser, depth + 1)) {
            return 0;
        }
        json_skip_whitespace(parser);
        if (json_expect(parser, ',')) {
            json_skip_whitespace(parser);
            continue;
        }
        if (json_expect(parser, ']')) {
            return 1;
        }
        return 0;
    }
}

static int json_skip_number(JsonParser *parser)
{
    if (parser->position < parser->length &&
        parser->data[parser->position] == '-') {
        parser->position++;
    }
    if (parser->position >= parser->length) {
        return 0;
    }
    if (parser->data[parser->position] == '0') {
        parser->position++;
    } else if (parser->data[parser->position] >= '1' &&
               parser->data[parser->position] <= '9') {
        while (parser->position < parser->length &&
               parser->data[parser->position] >= '0' &&
               parser->data[parser->position] <= '9') {
            parser->position++;
        }
    } else {
        return 0;
    }
    if (parser->position < parser->length &&
        parser->data[parser->position] == '.') {
        parser->position++;
        if (parser->position >= parser->length ||
            parser->data[parser->position] < '0' ||
            parser->data[parser->position] > '9') {
            return 0;
        }
        while (parser->position < parser->length &&
               parser->data[parser->position] >= '0' &&
               parser->data[parser->position] <= '9') {
            parser->position++;
        }
    }
    if (parser->position < parser->length &&
        (parser->data[parser->position] == 'e' ||
         parser->data[parser->position] == 'E')) {
        parser->position++;
        if (parser->position < parser->length &&
            (parser->data[parser->position] == '+' ||
             parser->data[parser->position] == '-')) {
            parser->position++;
        }
        if (parser->position >= parser->length ||
            parser->data[parser->position] < '0' ||
            parser->data[parser->position] > '9') {
            return 0;
        }
        while (parser->position < parser->length &&
               parser->data[parser->position] >= '0' &&
               parser->data[parser->position] <= '9') {
            parser->position++;
        }
    }
    return 1;
}

static int json_skip_value(JsonParser *parser, int depth)
{
    unsigned char ch;

    if (depth > 64 || parser->position >= parser->length) {
        return 0;
    }
    ch = parser->data[parser->position];

    if (ch == '"') {
        char *text = NULL;
        size_t text_length = 0;
        KvsError ignored;
        int result;
        kvs_error_clear(&ignored);
        result = json_parse_string(parser, &text, &text_length, &ignored) == 0;
        free(text);
        return result;
    }
    if (ch == '{') {
        return json_skip_object(parser, depth);
    }
    if (ch == '[') {
        return json_skip_array(parser, depth);
    }
    if (ch == 't') {
        if (parser->position + 4 <= parser->length &&
            memcmp(parser->data + parser->position, "true", 4) == 0) {
            parser->position += 4;
            return 1;
        }
        return 0;
    }
    if (ch == 'f') {
        if (parser->position + 5 <= parser->length &&
            memcmp(parser->data + parser->position, "false", 5) == 0) {
            parser->position += 5;
            return 1;
        }
        return 0;
    }
    if (ch == 'n') {
        if (parser->position + 4 <= parser->length &&
            memcmp(parser->data + parser->position, "null", 4) == 0) {
            parser->position += 4;
            return 1;
        }
        return 0;
    }
    if (ch == '-' || (ch >= '0' && ch <= '9')) {
        return json_skip_number(parser);
    }
    return 0;
}

static void json_object_free_fields(KvsJsonObject *object)
{
    size_t index;

    for (index = 0; index < object->count; index++) {
        free(object->fields[index].key);
        free(object->fields[index].value);
    }
    free(object->fields);
    object->fields = NULL;
    object->count = 0;
    object->capacity = 0;
}

static int json_object_add(KvsJsonObject *object, char *key,
                           size_t key_length, char *value,
                           size_t value_length, int is_string,
                           KvsError *err)
{
    size_t index;

    for (index = 0; index < object->count; index++) {
        if (object->fields[index].key_length == key_length &&
            memcmp(object->fields[index].key, key, key_length) == 0) {
            free(object->fields[index].key);
            free(object->fields[index].value);
            object->fields[index].key = key;
            object->fields[index].key_length = key_length;
            object->fields[index].value = value;
            object->fields[index].value_length = value_length;
            object->fields[index].is_string = is_string;
            return 0;
        }
    }

    if (object->count == object->capacity) {
        size_t next = object->capacity == 0 ? 8 : object->capacity * 2;
        KvsJsonField *grown = (KvsJsonField *)realloc(
            object->fields, next * sizeof(KvsJsonField));
        if (grown == NULL) {
            kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
            return -1;
        }
        object->fields = grown;
        object->capacity = next;
    }

    object->fields[object->count].key = key;
    object->fields[object->count].key_length = key_length;
    object->fields[object->count].value = value;
    object->fields[object->count].value_length = value_length;
    object->fields[object->count].is_string = is_string;
    object->count++;
    return 0;
}

int kvs_json_parse_object(const char *data, size_t length,
                          KvsJsonObject *object, KvsError *err)
{
    JsonParser parser;

    object->fields = NULL;
    object->count = 0;
    object->capacity = 0;

    if (!kvs_utf8_validate(data, length)) {
        kvs_error_set(err, KVS_ERR_VALIDATION, "Body must be UTF-8.");
        return -1;
    }

    parser.data = (const unsigned char *)data;
    parser.length = length;
    parser.position = 0;

    json_skip_whitespace(&parser);
    if (parser.position >= parser.length || parser.data[parser.position] != '{') {
        kvs_error_set(err, KVS_ERR_VALIDATION, "JSON body must be an object.");
        return -1;
    }
    parser.position++;

    json_skip_whitespace(&parser);
    if (json_expect(&parser, '}')) {
        json_skip_whitespace(&parser);
        if (parser.position != parser.length) {
            kvs_error_set(err, KVS_ERR_VALIDATION, "Body must be valid JSON.");
            return -1;
        }
        return 0;
    }

    for (;;) {
        char *key = NULL;
        size_t key_length = 0;
        char *value = NULL;
        size_t value_length = 0;
        int is_string = 0;

        json_skip_whitespace(&parser);
        if (json_parse_string(&parser, &key, &key_length, err) != 0) {
            goto fail;
        }
        json_skip_whitespace(&parser);
        if (!json_expect(&parser, ':')) {
            kvs_error_set(err, KVS_ERR_VALIDATION, "Body must be valid JSON.");
            free(key);
            goto fail;
        }
        json_skip_whitespace(&parser);
        if (parser.position < parser.length &&
            parser.data[parser.position] == '"') {
            if (json_parse_string(&parser, &value, &value_length, err) != 0) {
                free(key);
                goto fail;
            }
            is_string = 1;
        } else if (!json_skip_value(&parser, 0)) {
            kvs_error_set(err, KVS_ERR_VALIDATION, "Body must be valid JSON.");
            free(key);
            goto fail;
        }

        if (json_object_add(object, key, key_length, value, value_length,
                            is_string, err) != 0) {
            free(key);
            free(value);
            goto fail;
        }

        json_skip_whitespace(&parser);
        if (json_expect(&parser, ',')) {
            json_skip_whitespace(&parser);
            continue;
        }
        if (json_expect(&parser, '}')) {
            break;
        }
        kvs_error_set(err, KVS_ERR_VALIDATION, "Body must be valid JSON.");
        goto fail;
    }

    json_skip_whitespace(&parser);
    if (parser.position != parser.length) {
        kvs_error_set(err, KVS_ERR_VALIDATION, "Body must be valid JSON.");
        goto fail;
    }
    return 0;

fail:
    json_object_free_fields(object);
    return -1;
}

void kvs_json_object_free(KvsJsonObject *object)
{
    if (object != NULL) {
        json_object_free_fields(object);
    }
}

const KvsJsonField *kvs_json_get(const KvsJsonObject *object,
                                 const char *key)
{
    size_t index;
    size_t key_length = strlen(key);

    if (object == NULL) {
        return NULL;
    }
    for (index = 0; index < object->count; index++) {
        if (object->fields[index].key_length == key_length &&
            memcmp(object->fields[index].key, key, key_length) == 0) {
            return &object->fields[index];
        }
    }
    return NULL;
}

int kvs_json_append_string(KvsBuffer *buffer, const char *text,
                           size_t length)
{
    size_t index;

    if (kvs_buf_append_char(buffer, '"') != 0) {
        return -1;
    }
    for (index = 0; index < length; index++) {
        unsigned char ch = (unsigned char)text[index];
        switch (ch) {
        case '"':
            if (kvs_buf_append_str(buffer, "\\\"") != 0) {
                return -1;
            }
            break;
        case '\\':
            if (kvs_buf_append_str(buffer, "\\\\") != 0) {
                return -1;
            }
            break;
        case '\b':
            if (kvs_buf_append_str(buffer, "\\b") != 0) {
                return -1;
            }
            break;
        case '\f':
            if (kvs_buf_append_str(buffer, "\\f") != 0) {
                return -1;
            }
            break;
        case '\n':
            if (kvs_buf_append_str(buffer, "\\n") != 0) {
                return -1;
            }
            break;
        case '\r':
            if (kvs_buf_append_str(buffer, "\\r") != 0) {
                return -1;
            }
            break;
        case '\t':
            if (kvs_buf_append_str(buffer, "\\t") != 0) {
                return -1;
            }
            break;
        default:
            if (ch < 0x20) {
                if (kvs_buf_printf(buffer, "\\u%04x", (unsigned)ch) != 0) {
                    return -1;
                }
            } else if (kvs_buf_append_char(buffer, (char)ch) != 0) {
                return -1;
            }
            break;
        }
    }
    return kvs_buf_append_char(buffer, '"');
}
