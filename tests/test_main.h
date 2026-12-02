#ifndef KVS_TEST_MAIN_H
#define KVS_TEST_MAIN_H

#include <stddef.h>
#include <string.h>

/*
 * A deliberately tiny test harness.  Each test is a function that reports
 * failures with CHECK(); main() runs the section functions and exits non-zero
 * if any check failed, which is all CI needs.
 */

extern int kvs_test_failures;
extern int kvs_test_checks;

void kvs_test_begin(const char *name);
void kvs_test_end(void);
void kvs_test_fail(const char *file, int line, const char *expression);

const char *test_temp_root(void);
char *test_path(const char *name);
int test_write_file(const char *path, const void *data, size_t length);
int test_set_env(const char *name, const char *value);
void test_clear_env(const char *name);

#define CHECK(expression)                                                     \
    do {                                                                      \
        kvs_test_checks++;                                                    \
        if (!(expression)) {                                                  \
            kvs_test_fail(__FILE__, __LINE__, #expression);                   \
        }                                                                     \
    } while (0)

#define CHECK_STRING(actual, expected)                                        \
    do {                                                                      \
        const char *kvs_actual_ = (actual);                                   \
        const char *kvs_expected_ = (expected);                               \
        kvs_test_checks++;                                                    \
        if (kvs_actual_ == NULL || strcmp(kvs_actual_, kvs_expected_) != 0) { \
            kvs_test_fail(__FILE__, __LINE__, #actual " == " #expected);      \
        }                                                                     \
    } while (0)

#define CHECK_BYTES(actual, expected, length)                                 \
    do {                                                                      \
        kvs_test_checks++;                                                    \
        if ((actual) == NULL ||                                               \
            memcmp((actual), (expected), (length)) != 0) {                    \
            kvs_test_fail(__FILE__, __LINE__, #actual " == " #expected);      \
        }                                                                     \
    } while (0)

#define CHECK_INT(actual, expected)                                           \
    do {                                                                      \
        long long kvs_actual_ = (long long)(actual);                          \
        long long kvs_expected_ = (long long)(expected);                      \
        kvs_test_checks++;                                                    \
        if (kvs_actual_ != kvs_expected_) {                                   \
            kvs_test_fail(__FILE__, __LINE__, #actual " == " #expected);      \
        }                                                                     \
    } while (0)

#define CHECK_CONTAINS(haystack, needle)                                      \
    do {                                                                      \
        kvs_test_checks++;                                                    \
        if ((haystack) == NULL || strstr((haystack), (needle)) == NULL) {     \
            kvs_test_fail(__FILE__, __LINE__, #haystack " contains " #needle); \
        }                                                                     \
    } while (0)

#endif /* KVS_TEST_MAIN_H */
