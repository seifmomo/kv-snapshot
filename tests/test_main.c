#include "test_main.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "error.h"
#include "platform.h"
#include "util.h"

#ifdef _WIN32
int _putenv_s(const char *name, const char *value);
#endif

int kvs_test_failures = 0;
int kvs_test_checks = 0;

static int failures_at_start = 0;
static char temp_root[512];

void kvs_test_begin(const char *name)
{
    failures_at_start = kvs_test_failures;
    printf("  %-58s ", name);
    fflush(stdout);
}

void kvs_test_end(void)
{
    if (failures_at_start == kvs_test_failures) {
        printf("ok\n");
    } else {
        printf("FAILED\n");
    }
    fflush(stdout);
}

void kvs_test_fail(const char *file, int line, const char *expression)
{
    kvs_test_failures++;
    printf("\n    FAIL %s:%d: %s\n", file, line, expression);
    fflush(stdout);
}

const char *test_temp_root(void)
{
    return temp_root;
}

char *test_path(const char *name)
{
    size_t size = strlen(temp_root) + strlen(name) + 2;
    char *path = (char *)malloc(size);

    if (path == NULL) {
        return NULL;
    }
    snprintf(path, size, "%s/%s", temp_root, name);
    return path;
}

int test_write_file(const char *path, const void *data, size_t length)
{
    FILE *file = fopen(path, "wb");
    int result = 0;

    if (file == NULL) {
        return -1;
    }
    if (length > 0 && fwrite(data, 1, length, file) != length) {
        result = -1;
    }
    if (fclose(file) != 0) {
        result = -1;
    }
    return result;
}

int test_set_env(const char *name, const char *value)
{
#ifdef _WIN32
    return _putenv_s(name, value) == 0;
#else
    return setenv(name, value, 1) == 0;
#endif
}

void test_clear_env(const char *name)
{
#ifdef _WIN32
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
}

static void remove_tree(const char *path)
{
    char command[1024];

#ifdef _WIN32
    snprintf(command, sizeof(command), "cmd /c rmdir /S /Q \"%s\"", path);
#else
    snprintf(command, sizeof(command), "rm -rf '%s'", path);
#endif
    (void)system(command);
}

void run_store_tests(void);
void run_snapshot_tests(void);
void run_json_tests(void);
void run_failure_tests(void);
void run_api_tests(void);

int main(void)
{
    KvsError error;
    const char *base = kvs_platform_temp_dir();

    kvs_platform_init_console();
    kvs_error_clear(&error);
    snprintf(temp_root, sizeof(temp_root), "%s/kv-snapshot-tests-%d-%ld", base,
             kvs_platform_pid(), (long)time(NULL));
    if (kvs_platform_mkdir_p(temp_root, &error) != 0) {
        fprintf(stderr, "Could not create test directory: %s\n",
                error.message);
        return 2;
    }

    printf("KV Snapshot C test suite\n");
    printf("Temporary directory: %s\n\n", temp_root);

    printf("store\n");
    run_store_tests();

    printf("\nsnapshot format and manager\n");
    run_snapshot_tests();

    printf("\nJSON\n");
    run_json_tests();

    printf("\nfailure injection\n");
    run_failure_tests();

    printf("\nHTTP API\n");
    run_api_tests();

    printf("\n%d checks, %d failure(s)\n", kvs_test_checks,
           kvs_test_failures);

    remove_tree(temp_root);
    return kvs_test_failures == 0 ? 0 : 1;
}
