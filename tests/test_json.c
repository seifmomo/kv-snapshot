#include "test_main.h"

#include <stdlib.h>
#include <string.h>

#include "buffer.h"
#include "error.h"
#include "json.h"

static void expect_field(const KvsJsonObject *object, const char *key,
                         const char *value)
{
    const KvsJsonField *field = kvs_json_get(object, key);

    CHECK(field != NULL);
    if (field != NULL) {
        CHECK_INT(field->is_string, 1);
        CHECK_INT(field->value_length, strlen(value));
        CHECK(field->value != NULL &&
              memcmp(field->value, value, field->value_length) == 0);
    }
}

static void test_parse_simple(void)
{
    const char *text = "{\"key\":\"value\",\"second\":\"two\"}";
    KvsJsonObject object;
    KvsError error;

    kvs_test_begin("parse a simple JSON object");
    kvs_error_clear(&error);
    CHECK_INT(kvs_json_parse_object(text, strlen(text), &object, &error), 0);
    CHECK_INT(object.count, 2);
    expect_field(&object, "key", "value");
    expect_field(&object, "second", "two");
    CHECK(kvs_json_get(&object, "missing") == NULL);
    kvs_json_object_free(&object);
    kvs_test_end();
}

static void test_parse_empty(void)
{
    const char *text = "  {  }  ";
    KvsJsonObject object;
    KvsError error;

    kvs_test_begin("parse an empty JSON object");
    kvs_error_clear(&error);
    CHECK_INT(kvs_json_parse_object(text, strlen(text), &object, &error), 0);
    CHECK_INT(object.count, 0);
    kvs_json_object_free(&object);
    kvs_test_end();
}

static void test_escapes(void)
{
    const char *text = "{\"key\":\"a\\\"b\\\\c\\/d\\be\\ff\\ng\\rh\\ti\"}";
    KvsJsonObject object;
    KvsError error;
    const KvsJsonField *field;

    kvs_test_begin("decode JSON string escapes");
    kvs_error_clear(&error);
    CHECK_INT(kvs_json_parse_object(text, strlen(text), &object, &error), 0);
    field = kvs_json_get(&object, "key");
    CHECK(field != NULL);
    if (field != NULL) {
        CHECK_INT(field->value_length, 17);
        CHECK(field->value != NULL &&
              memcmp(field->value, "a\"b\\c/d\be\ff\ng\rh\ti", 17) == 0);
    }
    kvs_json_object_free(&object);
    kvs_test_end();
}

static void test_unicode_escapes(void)
{
    const char *text = "{\"key\":\"\\u00e9 \\u4e16\"}";
    KvsJsonObject object;
    KvsError error;
    const KvsJsonField *field;

    kvs_test_begin("decode JSON unicode escapes");
    kvs_error_clear(&error);
    CHECK_INT(kvs_json_parse_object(text, strlen(text), &object, &error), 0);
    field = kvs_json_get(&object, "key");
    CHECK(field != NULL);
    if (field != NULL) {
        CHECK_INT(field->value_length, 6);
        CHECK(field->value != NULL &&
              memcmp(field->value, "\xC3\xA9 \xE4\xB8\x96", 6) == 0);
    }
    kvs_json_object_free(&object);
    kvs_test_end();
}

static void test_surrogate_pair(void)
{
    const char *text = "{\"key\":\"\\uD83D\\uDE80\"}";
    KvsJsonObject object;
    KvsError error;
    const KvsJsonField *field;

    kvs_test_begin("decode a surrogate pair");
    kvs_error_clear(&error);
    CHECK_INT(kvs_json_parse_object(text, strlen(text), &object, &error), 0);
    field = kvs_json_get(&object, "key");
    CHECK(field != NULL);
    if (field != NULL) {
        CHECK_INT(field->value_length, 4);
        CHECK(field->value != NULL &&
              memcmp(field->value, "\xF0\x9F\x9A\x80", 4) == 0);
    }
    kvs_json_object_free(&object);
    kvs_test_end();
}

static void test_nested_values(void)
{
    const char *text =
        "{\"key\":\"v\",\"nested\":{\"a\":[1,2,{\"b\":true}]},"
        "\"number\":12.5e-2,\"flag\":false,\"nil\":null}";
    KvsJsonObject object;
    KvsError error;

    kvs_test_begin("skip nested objects, arrays, numbers, and literals");
    kvs_error_clear(&error);
    CHECK_INT(kvs_json_parse_object(text, strlen(text), &object, &error), 0);
    CHECK_INT(object.count, 5);
    expect_field(&object, "key", "v");
    {
        const KvsJsonField *nested = kvs_json_get(&object, "nested");
        CHECK(nested != NULL);
        if (nested != NULL) {
            CHECK_INT(nested->is_string, 0);
            CHECK(nested->value == NULL);
        }
    }
    {
        const KvsJsonField *number = kvs_json_get(&object, "number");
        CHECK(number != NULL && number->is_string == 0);
    }
    kvs_json_object_free(&object);
    kvs_test_end();
}

static void test_duplicate_keys(void)
{
    const char *text = "{\"key\":\"first\",\"key\":\"second\"}";
    KvsJsonObject object;
    KvsError error;

    kvs_test_begin("duplicate JSON keys keep the last value");
    kvs_error_clear(&error);
    CHECK_INT(kvs_json_parse_object(text, strlen(text), &object, &error), 0);
    CHECK_INT(object.count, 1);
    expect_field(&object, "key", "second");
    kvs_json_object_free(&object);
    kvs_test_end();
}

static void test_invalid_json(void)
{
    static const char *cases[] = {
        "",
        "{",
        "[]",
        "\"string\"",
        "{\"a\":}",
        "{\"a\":\"b\",}",
        "{\"a\" \"b\"}",
        "{\"a\":01}",
        "{\"a\":\"b\"} trailing",
        "{\"a\":\"\\q\"}",
        "{\"a\":\"\\uD800\"}",
        "{\"a\":\"\\uDC00\"}",
        "{\"a\":\"\\u12\"}",
    };
    size_t index;

    kvs_test_begin("invalid JSON is rejected");
    for (index = 0; index < sizeof(cases) / sizeof(cases[0]); index++) {
        KvsJsonObject object;
        KvsError error;

        kvs_error_clear(&error);
        CHECK_INT(kvs_json_parse_object(cases[index], strlen(cases[index]),
                                        &object, &error),
                  -1);
        CHECK_INT(error.code, KVS_ERR_VALIDATION);
        kvs_json_object_free(&object);
    }
    kvs_test_end();
}

static void test_invalid_utf8(void)
{
    const char text[] = "{\"key\":\"\xFF\xFE\"}";
    KvsJsonObject object;
    KvsError error;

    kvs_test_begin("invalid UTF-8 in JSON is rejected");
    kvs_error_clear(&error);
    CHECK_INT(kvs_json_parse_object(text, sizeof(text) - 1, &object, &error),
              -1);
    CHECK_INT(error.code, KVS_ERR_VALIDATION);
    kvs_test_end();
}

static void test_append_string(void)
{
    KvsBuffer buffer;
    const char text[] = "a\"b\\c\nd\x01" "e";
    const char *result;

    kvs_test_begin("JSON output escapes strings correctly");
    kvs_buf_init(&buffer);
    CHECK_INT(kvs_json_append_string(&buffer, text, sizeof(text) - 1), 0);
    result = buffer.data;
    CHECK(result != NULL);
    if (result != NULL) {
        CHECK_STRING(result, "\"a\\\"b\\\\c\\nd\\u0001e\"");
    }
    kvs_buf_free(&buffer);
    kvs_test_end();
}

static void test_append_unicode(void)
{
    KvsBuffer buffer;
    const char text[] = "\xD8\xA7\xD8\xB3\xD9\x85";
    const char *result;

    kvs_test_begin("JSON output passes UTF-8 through");
    kvs_buf_init(&buffer);
    CHECK_INT(kvs_json_append_string(&buffer, text, sizeof(text) - 1), 0);
    result = buffer.data;
    CHECK(result != NULL);
    if (result != NULL) {
        CHECK_STRING(result, "\"\xD8\xA7\xD8\xB3\xD9\x85\"");
    }
    kvs_buf_free(&buffer);
    kvs_test_end();
}

void run_json_tests(void)
{
    test_parse_simple();
    test_parse_empty();
    test_escapes();
    test_unicode_escapes();
    test_surrogate_pair();
    test_nested_values();
    test_duplicate_keys();
    test_invalid_json();
    test_invalid_utf8();
    test_append_string();
    test_append_unicode();
}
