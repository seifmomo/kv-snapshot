#include "cli.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "buffer.h"
#include "platform.h"
#include "snapshot.h"
#include "store.h"
#include "utf8.h"
#include "util.h"
#include "version.h"

static const char *HELP_TEXT =
    "Commands:\n"
    "  set <key> <value>     Insert or update an entry\n"
    "  get <key>             Print one value\n"
    "  del <key>             Delete an entry\n"
    "  list                  Show every entry\n"
    "  snapshot              Create a new snapshot\n"
    "  snapshots             List snapshot files\n"
    "  restore <file>        Restore a snapshot (validated first)\n"
    "  status                Show sizes and paths\n"
    "  help                  Show this help\n"
    "  quit                  Exit\n"
    "\n"
    "Wrap values containing spaces in quotes:\n"
    "  set greeting \"hello from the CLI\"\n";

static void cli_free_tokens(char **tokens, int count)
{
    int index;

    for (index = 0; index < count; index++) {
        free(tokens[index]);
    }
}

static int cli_split(const char *line, char **tokens, int maximum,
                     KvsError *err)
{
    size_t offset = 0;
    int count = 0;
    size_t length = strlen(line);

    while (offset < length) {
        KvsBuffer token;
        int quote = 0;

        while (offset < length &&
               (line[offset] == ' ' || line[offset] == '\t')) {
            offset++;
        }
        if (offset >= length) {
            break;
        }
        if (count >= maximum) {
            kvs_error_set(err, KVS_ERR_VALIDATION, "Too many arguments.");
            cli_free_tokens(tokens, count);
            return -1;
        }

        kvs_buf_init(&token);
        while (offset < length) {
            char ch = line[offset];
            if (quote == 0 && (ch == ' ' || ch == '\t')) {
                break;
            }
            if (quote == 0 && (ch == '\'' || ch == '"')) {
                quote = ch;
                offset++;
                continue;
            }
            if (quote != 0 && ch == quote) {
                quote = 0;
                offset++;
                continue;
            }
            if (ch == '\\' && offset + 1 < length) {
                char next = line[offset + 1];
                if (quote == 0 || quote == '"' || next == quote ||
                    next == '\\') {
                    if (kvs_buf_append_char(&token, next) != 0) {
                        kvs_buf_free(&token);
                        kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
                        cli_free_tokens(tokens, count);
                        return -1;
                    }
                    offset += 2;
                    continue;
                }
            }
            if (kvs_buf_append_char(&token, ch) != 0) {
                kvs_buf_free(&token);
                kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
                cli_free_tokens(tokens, count);
                return -1;
            }
            offset++;
        }
        if (quote != 0) {
            kvs_buf_free(&token);
            kvs_error_set(err, KVS_ERR_VALIDATION,
                          "No closing quotation.");
            cli_free_tokens(tokens, count);
            return -1;
        }
        if (token.data == NULL) {
            if (kvs_buf_append_char(&token, '\0') != 0) {
                kvs_buf_free(&token);
                kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
                cli_free_tokens(tokens, count);
                return -1;
            }
            token.length = 0;
            token.data[0] = '\0';
        }
        tokens[count++] = token.data;
    }
    return count;
}

static void cli_short(const char *text, size_t length, int width, char *output,
                      size_t output_size)
{
    KvsBuffer escaped;
    size_t offset = 0;

    kvs_buf_init(&escaped);
    while (offset < length) {
        size_t used = 0;
        uint32_t codepoint = 0;
        if (!kvs_utf8_decode((const unsigned char *)text + offset,
                             length - offset, &used, &codepoint)) {
            if (kvs_buf_append_char(&escaped, '?') != 0) {
                break;
            }
            offset++;
            continue;
        }
        if (codepoint == '\n') {
            if (kvs_buf_append_str(&escaped, "\\n") != 0) {
                break;
            }
        } else if (codepoint == 0) {
            if (kvs_buf_append_str(&escaped, "\\0") != 0) {
                break;
            }
        } else if (kvs_buf_append(&escaped, text + offset, used) != 0) {
            break;
        }
        offset += used;
    }

    if (escaped.data == NULL) {
        if (output_size > 0) {
            output[0] = '\0';
        }
        kvs_buf_free(&escaped);
        return;
    }

    if ((int)kvs_utf8_count(escaped.data, escaped.length) <= width) {
        snprintf(output, output_size, "%s", escaped.data);
    } else {
        size_t cut = 0;
        int count = 0;
        size_t position = 0;
        while (position < escaped.length && count < width - 3) {
            size_t used = 0;
            uint32_t codepoint = 0;
            if (!kvs_utf8_decode((const unsigned char *)escaped.data + position,
                                 escaped.length - position, &used,
                                 &codepoint)) {
                break;
            }
            position += used;
            count++;
            cut = position;
        }
        snprintf(output, output_size, "%.*s...", (int)cut, escaped.data);
    }
    kvs_buf_free(&escaped);
}

static void print_key(const char *key, size_t length, int width)
{
    int count = (int)kvs_utf8_count(key, length);

    if (count <= width) {
        fwrite(key, 1, length, stdout);
        while (count < width) {
            putchar(' ');
            count++;
        }
    } else {
        size_t position = 0;
        int shown = 0;
        while (position < length && shown < width - 3) {
            size_t used = 0;
            uint32_t codepoint = 0;
            if (!kvs_utf8_decode((const unsigned char *)key + position,
                                 length - position, &used, &codepoint)) {
                break;
            }
            fwrite(key + position, 1, used, stdout);
            position += used;
            shown++;
        }
        printf("...");
    }
}

static void print_entries(KvStore *store)
{
    KvItem *items = NULL;
    size_t count = 0;
    size_t index;
    int key_width = 3;
    KvsError error;

    kvs_error_clear(&error);
    if (kvs_store_items_sorted(store, &items, &count, &error) != 0) {
        printf("error: %s\n", error.message);
        return;
    }
    if (count == 0) {
        printf("(store is empty)\n");
        kvs_store_items_free(items, count);
        return;
    }
    for (index = 0; index < count; index++) {
        int width = (int)kvs_utf8_count(items[index].key,
                                        items[index].key_length);
        if (width > key_width) {
            key_width = width;
        }
    }
    if (key_width > 30) {
        key_width = 30;
    }
    printf("%-*s  VALUE\n", key_width, "KEY");
    printf("%.*s  %.*s\n", key_width, "--------------------------------",
           key_width, "----------------------------------------");

    for (index = 0; index < count; index++) {
        char value[512];
        print_key(items[index].key, items[index].key_length, key_width);
        printf("  ");
        cli_short(items[index].value, items[index].value_length, 60, value,
                  sizeof(value));
        printf("%s\n", value);
    }
    printf("\n%lu %s\n", (unsigned long)count,
           count == 1 ? "entry" : "entries");
    kvs_store_items_free(items, count);
}

static void print_snapshots(KvSnapshotManager *manager)
{
    KvSnapshotList list;
    KvsError error;
    size_t index;

    kvs_error_clear(&error);
    if (kvs_snapshot_manager_list(manager, &list, &error) != 0) {
        printf("error: %s\n", error.message);
        return;
    }
    if (list.count == 0) {
        printf("(no snapshots yet)\n");
        kvs_snapshot_list_free(&list);
        return;
    }
    printf("%-48s %7s %10s\n", "SNAPSHOT", "ENTRIES", "SIZE");
    printf("--------------------------------------------------------------------\n");
    for (index = 0; index < list.count; index++) {
        char size_text[32];
        kvs_format_u64_commas(list.items[index].size, size_text,
                              sizeof(size_text));
        printf("%-48s %7lu %10s B\n", list.items[index].name,
               (unsigned long)list.items[index].entries, size_text);
    }
    printf("\n%lu snapshot(s) in %s\n", (unsigned long)list.count,
           manager->directory);
    kvs_snapshot_list_free(&list);
}

static void print_usage(void)
{
    printf("Usage: kv-snapshot cli [--data-dir DIR] [--load-latest]\n");
}

int kvs_cli_main(int argc, char **argv)
{
    const char *data_directory = "snapshots";
    int load_latest = 0;
    KvStore store;
    KvSnapshotManager manager;
    KvsError error;
    int index;

    for (index = 1; index < argc; index++) {
        if (strcmp(argv[index], "--data-dir") == 0 && index + 1 < argc) {
            data_directory = argv[++index];
        } else if (strcmp(argv[index], "--load-latest") == 0) {
            load_latest = 1;
        } else if (strcmp(argv[index], "--help") == 0 ||
                   strcmp(argv[index], "-h") == 0) {
            print_usage();
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[index]);
            print_usage();
            return 2;
        }
    }

    kvs_error_clear(&error);
    if (kvs_store_init(&store, &error) != 0) {
        fprintf(stderr, "error: %s\n", error.message);
        return 1;
    }
    if (kvs_snapshot_manager_init(&manager, data_directory, &error) != 0) {
        fprintf(stderr, "error: %s\n", error.message);
        kvs_store_free(&store);
        return 1;
    }

    if (load_latest) {
        KvSnapshotInfo info;
        if (kvs_snapshot_manager_restore_latest(&manager, &store, &info,
                                                &error) == 0) {
            printf("Restored %lu entries from %s\n",
                   (unsigned long)info.entries, info.name);
        } else {
            printf("Could not restore: %s\n", error.message);
        }
    }

    printf("KV Snapshot CLI. Type 'help' for commands.\n");
    printf("Data directory: %s\n", manager.directory);

    for (;;) {
        char line[4096];
        char *tokens[64];
        int count;

        printf("kv> ");
        fflush(stdout);
        if (fgets(line, sizeof(line), stdin) == NULL) {
            printf("\n");
            break;
        }
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '\0') {
            continue;
        }

        kvs_error_clear(&error);
        count = cli_split(line, tokens, 64, &error);
        if (count < 0) {
            printf("error: %s\n", error.message);
            continue;
        }
        if (count == 0) {
            continue;
        }

        if (kvs_ascii_strcasecmp(tokens[0], "quit") == 0 ||
            kvs_ascii_strcasecmp(tokens[0], "exit") == 0) {
            cli_free_tokens(tokens, count);
            break;
        }
        if (kvs_ascii_strcasecmp(tokens[0], "help") == 0) {
            printf("%s", HELP_TEXT);
        } else if (kvs_ascii_strcasecmp(tokens[0], "set") == 0) {
            if (count < 3) {
                printf("usage: set <key> <value>\n");
            } else {
                KvsBuffer value;
                int created = 0;
                int token_index;

                kvs_buf_init(&value);
                for (token_index = 2; token_index < count; token_index++) {
                    if (token_index > 2) {
                        kvs_buf_append_char(&value, ' ');
                    }
                    kvs_buf_append_str(&value, tokens[token_index]);
                }
                kvs_error_clear(&error);
                if (kvs_store_set(&store, tokens[1], strlen(tokens[1]),
                                  value.data == NULL ? "" : value.data,
                                  value.length, &created, &error) != 0) {
                    printf("error: %s\n", error.message);
                } else {
                    printf("%s\n", created ? "created" : "updated");
                }
                kvs_buf_free(&value);
            }
        } else if (kvs_ascii_strcasecmp(tokens[0], "get") == 0) {
            if (count != 2) {
                printf("usage: get <key>\n");
            } else {
                char *value = NULL;
                size_t value_length = 0;
                kvs_error_clear(&error);
                if (kvs_store_get(&store, tokens[1], strlen(tokens[1]),
                                  &value, &value_length, &error) != 0) {
                    printf("error: %s\n", error.message);
                } else {
                    fwrite(value, 1, value_length, stdout);
                    printf("\n");
                    free(value);
                }
            }
        } else if (kvs_ascii_strcasecmp(tokens[0], "del") == 0) {
            if (count != 2) {
                printf("usage: del <key>\n");
            } else {
                int deleted = 0;
                kvs_error_clear(&error);
                if (kvs_store_delete(&store, tokens[1], strlen(tokens[1]),
                                     &deleted, &error) != 0) {
                    printf("error: %s\n", error.message);
                } else {
                    printf("%s\n", deleted ? "deleted" : "key not found");
                }
            }
        } else if (kvs_ascii_strcasecmp(tokens[0], "list") == 0) {
            print_entries(&store);
        } else if (kvs_ascii_strcasecmp(tokens[0], "snapshot") == 0) {
            KvSnapshotInfo info;
            kvs_error_clear(&error);
            if (kvs_snapshot_manager_create(&manager, &store, &info,
                                            &error) != 0) {
                printf("error: %s\n", error.message);
            } else {
                printf("created %s (%lu entries, %lu bytes)\n", info.name,
                       (unsigned long)info.entries,
                       (unsigned long)info.size);
            }
        } else if (kvs_ascii_strcasecmp(tokens[0], "snapshots") == 0) {
            print_snapshots(&manager);
        } else if (kvs_ascii_strcasecmp(tokens[0], "restore") == 0) {
            if (count != 2) {
                printf("usage: restore <file>\n");
            } else {
                KvSnapshotInfo info;
                kvs_error_clear(&error);
                if (kvs_snapshot_manager_restore(&manager, &store, tokens[1],
                                                 &info, &error) != 0) {
                    printf("error: %s\n", error.message);
                } else {
                    printf("restored %lu entries from %s\n",
                           (unsigned long)info.entries, info.name);
                }
            }
        } else if (kvs_ascii_strcasecmp(tokens[0], "status") == 0) {
            KvSnapshotList list;
            kvs_error_clear(&error);
            if (kvs_snapshot_manager_list(&manager, &list, &error) != 0) {
                printf("error: %s\n", error.message);
            } else {
                printf("entries:   %lu\n",
                       (unsigned long)kvs_store_count(&store));
                printf("snapshots: %lu\n", (unsigned long)list.count);
                printf("data dir:  %s\n", manager.directory);
                kvs_snapshot_list_free(&list);
            }
        } else {
            printf("unknown command: %s. Type 'help'.\n", tokens[0]);
        }
        cli_free_tokens(tokens, count);
    }

    printf("bye\n");
    kvs_snapshot_manager_free(&manager);
    kvs_store_free(&store);
    return 0;
}
