#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cli.h"
#include "platform.h"
#include "server.h"
#include "snapshot.h"
#include "store.h"
#include "util.h"
#include "version.h"

#define KVS_DEFAULT_PORT 8080

typedef struct {
    const char *host;
    const char *data_directory;
    const char *web_root;
    int port;
    int load_latest;
    int demo;
    int open_browser;
} ServeOptions;

static void print_usage(void)
{
    printf("KV Snapshot %s\n\n", KVS_VERSION);
    printf("Usage:\n");
    printf("  kv-snapshot [serve] [options]   Run the REST API and dashboard\n");
    printf("  kv-snapshot cli [options]       Run the interactive terminal\n");
    printf("  kv-snapshot version             Print the version\n");
    printf("  kv-snapshot help                Print this help\n\n");
    printf("Serve options:\n");
    printf("  --host ADDRESS     Bind address (default 127.0.0.1)\n");
    printf("  --port NUMBER      TCP port (default %d; 0 picks a free port)\n",
           KVS_DEFAULT_PORT);
    printf("  --data-dir DIR     Snapshot directory (default snapshots)\n");
    printf("  --web-root DIR     Dashboard assets (default web)\n");
    printf("  --load-latest      Restore the newest snapshot at startup\n");
    printf("  --demo             Seed a few sample entries when empty\n");
    printf("  --open             Open the dashboard in the default browser\n");
}

static int parse_int(const char *text, int minimum, int maximum, int *value)
{
    char *end = NULL;
    long parsed;

    if (text == NULL || text[0] == '\0') {
        return 0;
    }
    parsed = strtol(text, &end, 10);
    if (end == NULL || *end != '\0' || parsed < minimum || parsed > maximum) {
        return 0;
    }
    *value = (int)parsed;
    return 1;
}

static int seed_demo(KvStore *store, KvsError *err)
{
    static const char *pairs[][2] = {
        {"project", "Atomic Snapshot Key-Value Store"},
        {"team_lead", "Seif Eldin Mohamed"},
        {"course", "Systems Programming"},
        {"status", "ready for demo"},
        {"snapshot_format", "binary + SHA-256"},
        {"durability", "fsync -> rename -> fsync directory"},
    };
    size_t index;
    int added = 0;

    for (index = 0; index < sizeof(pairs) / sizeof(pairs[0]); index++) {
        int exists = 0;
        if (kvs_store_exists(store, pairs[index][0], strlen(pairs[index][0]),
                             &exists, err) != 0) {
            return -1;
        }
        if (exists) {
            continue;
        }
        if (kvs_store_set(store, pairs[index][0], strlen(pairs[index][0]),
                          pairs[index][1], strlen(pairs[index][1]), NULL,
                          err) != 0) {
            return -1;
        }
        added++;
    }
    return added;
}

static int run_server(ServeOptions *options, KvsError *err)
{
    KvStore store;
    KvSnapshotManager manager;
    KvsServer *server = NULL;
    int result = 1;
    int demo_added = 0;

    if (kvs_store_init(&store, err) != 0) {
        return 1;
    }
    if (kvs_snapshot_manager_init(&manager, options->data_directory, err) != 0) {
        kvs_store_free(&store);
        return 1;
    }

    if (options->load_latest) {
        KvSnapshotInfo info;
        if (kvs_snapshot_manager_restore_latest(&manager, &store, &info,
                                                err) == 0) {
            printf("[startup] restored %lu entries from %s\n",
                   (unsigned long)info.entries, info.name);
        } else {
            printf("[startup] %s\n", err->message);
            kvs_error_clear(err);
        }
    }

    if (options->demo) {
        demo_added = seed_demo(&store, err);
        if (demo_added < 0) {
            fprintf(stderr, "error: %s\n", err->message);
            goto cleanup;
        }
        printf("[demo] added %d sample entries\n", demo_added);
    }

    server = kvs_server_create(&store, &manager, options->host, options->port,
                               options->web_root, err);
    if (server == NULL) {
        fprintf(stderr, "error: %s\n", err->message);
        goto cleanup;
    }
    if (kvs_server_start(server, err) != 0) {
        fprintf(stderr, "error: %s\n", err->message);
        goto cleanup;
    }

    {
        const char *display = kvs_server_host(server);
        char url[256];
        if (strcmp(display, "0.0.0.0") == 0 || strcmp(display, "::") == 0) {
            display = "127.0.0.1";
        }
        snprintf(url, sizeof(url), "http://%s:%d/", display,
                 kvs_server_port(server));

        printf("==============================================================\n");
        printf(" KV Snapshot %s\n", KVS_VERSION);
        printf(" Entries: %lu   Snapshots: %lu\n",
               (unsigned long)kvs_store_count(&store),
               (unsigned long)kvs_snapshot_manager_count(&manager));
        printf(" Data directory: %s\n", manager.directory);
        printf(" Dashboard: %s\n", url);
        printf(" Press Ctrl+C to stop.\n");
        printf("==============================================================\n");
        fflush(stdout);

        if (options->open_browser) {
            kvs_platform_open_url(url);
        }
    }

    kvs_platform_install_signal_handlers();
    kvs_server_serve(server);
    printf("\n[shutdown] stopped cleanly\n");
    result = 0;

cleanup:
    kvs_server_free(server);
    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    return result;
}

static int parse_serve_options(int argc, char **argv, int start,
                               ServeOptions *options, KvsError *err)
{
    int index;

    options->host = "127.0.0.1";
    options->data_directory = "snapshots";
    options->web_root = "web";
    options->port = KVS_DEFAULT_PORT;
    options->load_latest = 0;
    options->demo = 0;
    options->open_browser = 0;

    for (index = start; index < argc; index++) {
        const char *argument = argv[index];

        if (strcmp(argument, "--host") == 0 && index + 1 < argc) {
            options->host = argv[++index];
        } else if (strcmp(argument, "--port") == 0 && index + 1 < argc) {
            if (!parse_int(argv[++index], 0, 65535, &options->port)) {
                kvs_error_set(err, KVS_ERR_VALIDATION,
                              "The port must be a number from 0 to 65535.");
                return -1;
            }
        } else if (strcmp(argument, "--data-dir") == 0 && index + 1 < argc) {
            options->data_directory = argv[++index];
        } else if (strcmp(argument, "--web-root") == 0 && index + 1 < argc) {
            options->web_root = argv[++index];
        } else if (strcmp(argument, "--load-latest") == 0) {
            options->load_latest = 1;
        } else if (strcmp(argument, "--demo") == 0) {
            options->demo = 1;
        } else if (strcmp(argument, "--open") == 0) {
            options->open_browser = 1;
        } else if (strcmp(argument, "--help") == 0 ||
                   strcmp(argument, "-h") == 0) {
            print_usage();
            exit(0);
        } else {
            kvs_error_set(err, KVS_ERR_VALIDATION, "Unknown option: %s",
                          argument);
            return -1;
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    KvsError error;
    const char *command = argc > 1 ? argv[1] : "serve";
    int start = 2;

    kvs_platform_init_console();
    kvs_error_clear(&error);

    if (strcmp(command, "--help") == 0 || strcmp(command, "-h") == 0 ||
        strcmp(command, "help") == 0) {
        print_usage();
        return 0;
    }
    if (strcmp(command, "version") == 0 || strcmp(command, "--version") == 0) {
        printf("kv-snapshot %s\n", KVS_VERSION);
        return 0;
    }
    if (strcmp(command, "cli") == 0) {
        return kvs_cli_main(argc - 1, argv + 1);
    }
    if (strcmp(command, "serve") != 0 && command[0] == '-') {
        /* Allow `kv-snapshot --port 8090` as shorthand for serve. */
        command = "serve";
        start = 1;
    }
    if (strcmp(command, "serve") != 0) {
        fprintf(stderr, "Unknown command: %s\n\n", command);
        print_usage();
        return 2;
    }

    {
        ServeOptions options;
        if (parse_serve_options(argc, argv, start, &options, &error) != 0) {
            fprintf(stderr, "error: %s\n", error.message);
            print_usage();
            return 2;
        }
        return run_server(&options, &error);
    }
}
