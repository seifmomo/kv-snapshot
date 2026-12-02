#include "snapshot.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sha256.h"
#include "utf8.h"
#include "util.h"

#define KVS_HEADER_SIZE 12

static void write_u16_be(unsigned char *target, uint16_t value)
{
    target[0] = (unsigned char)(value >> 8);
    target[1] = (unsigned char)value;
}

static void write_u32_be(unsigned char *target, uint32_t value)
{
    target[0] = (unsigned char)(value >> 24);
    target[1] = (unsigned char)(value >> 16);
    target[2] = (unsigned char)(value >> 8);
    target[3] = (unsigned char)value;
}

static uint16_t read_u16_be(const unsigned char *source)
{
    return (uint16_t)(((uint16_t)source[0] << 8) | source[1]);
}

static uint32_t read_u32_be(const unsigned char *source)
{
    return ((uint32_t)source[0] << 24) |
           ((uint32_t)source[1] << 16) |
           ((uint32_t)source[2] << 8) |
           (uint32_t)source[3];
}

static int entry_pointer_compare(const void *left, const void *right)
{
    const KvEntry *a = *(const KvEntry *const *)left;
    const KvEntry *b = *(const KvEntry *const *)right;
    size_t limit = a->key_length < b->key_length ? a->key_length : b->key_length;
    int result = memcmp(a->key, b->key, limit);

    if (result != 0) {
        return result;
    }
    if (a->key_length != b->key_length) {
        return a->key_length < b->key_length ? -1 : 1;
    }
    return 0;
}

int kvs_snapshot_encode(const KvMap *entries, unsigned char **data,
                        size_t *length, KvsError *err)
{
    const KvEntry **ordered;
    size_t index = 0;
    size_t bucket;
    size_t total = KVS_HEADER_SIZE + KVS_CHECKSUM_SIZE;
    size_t offset;
    unsigned char *buffer;

    if (entries->count > KVS_MAX_ENTRIES) {
        kvs_error_set(err, KVS_ERR_VALIDATION,
                      "Too many entries (%lu; maximum is %d).",
                      (unsigned long)entries->count, KVS_MAX_ENTRIES);
        return -1;
    }

    ordered = (const KvEntry **)malloc(
        (entries->count == 0 ? 1 : entries->count) * sizeof(const KvEntry *));
    if (ordered == NULL) {
        kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
        return -1;
    }

    for (bucket = 0; bucket < entries->bucket_count; bucket++) {
        const KvEntry *entry = entries->buckets[bucket];
        while (entry != NULL) {
            if (kvs_validate_key(entry->key, entry->key_length, err) != 0 ||
                kvs_validate_value(entry->value, entry->value_length, err) != 0) {
                free(ordered);
                return -1;
            }
            ordered[index++] = entry;
            entry = entry->next;
        }
    }

    if (index != entries->count) {
        free(ordered);
        kvs_error_set(err, KVS_ERR_INTERNAL, "Map count is inconsistent.");
        return -1;
    }
    if (index > 1) {
        qsort(ordered, index, sizeof(const KvEntry *), entry_pointer_compare);
    }

    for (index = 0; index < entries->count; index++) {
        size_t addition = 6 + ordered[index]->key_length +
                          ordered[index]->value_length;
        if (addition > (size_t)-1 - total) {
            free(ordered);
            kvs_error_set(err, KVS_ERR_VALIDATION,
                          "Snapshot is too large to encode.");
            return -1;
        }
        total += addition;
    }

    buffer = (unsigned char *)malloc(total);
    if (buffer == NULL) {
        free(ordered);
        kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
        return -1;
    }

    memcpy(buffer, KVS_MAGIC, 4);
    buffer[4] = (unsigned char)KVS_FORMAT_VERSION;
    buffer[5] = 0;
    buffer[6] = 0;
    buffer[7] = 0;
    write_u32_be(buffer + 8, (uint32_t)entries->count);

    offset = KVS_HEADER_SIZE;
    for (index = 0; index < entries->count; index++) {
        const KvEntry *entry = ordered[index];
        write_u16_be(buffer + offset, (uint16_t)entry->key_length);
        write_u32_be(buffer + offset + 2, (uint32_t)entry->value_length);
        offset += 6;
        memcpy(buffer + offset, entry->key, entry->key_length);
        offset += entry->key_length;
        memcpy(buffer + offset, entry->value, entry->value_length);
        offset += entry->value_length;
    }

    {
        unsigned char digest[KVS_CHECKSUM_SIZE];
        kvs_sha256(buffer, total - KVS_CHECKSUM_SIZE, digest);
        memcpy(buffer + total - KVS_CHECKSUM_SIZE, digest, KVS_CHECKSUM_SIZE);
    }

    free(ordered);
    *data = buffer;
    *length = total;
    return 0;
}

int kvs_snapshot_decode(const unsigned char *data, size_t length,
                        KvMap *entries, KvsError *err)
{
    unsigned char digest[KVS_CHECKSUM_SIZE];
    size_t body_length;
    uint32_t count;
    size_t offset;
    uint32_t index;
    unsigned int difference = 0;
    KvMap map;

    if (length < KVS_HEADER_SIZE + KVS_CHECKSUM_SIZE) {
        kvs_error_set(err, KVS_ERR_CORRUPT, "Snapshot file is too small.");
        return -1;
    }
    body_length = length - KVS_CHECKSUM_SIZE;
    kvs_sha256(data, body_length, digest);
    for (index = 0; index < KVS_CHECKSUM_SIZE; index++) {
        difference |= (unsigned int)(digest[index] ^
                                     data[body_length + index]);
    }
    if (difference != 0) {
        kvs_error_set(err, KVS_ERR_CORRUPT,
                      "Checksum does not match; the file is corrupted.");
        return -1;
    }

    if (memcmp(data, KVS_MAGIC, 4) != 0) {
        kvs_error_set(err, KVS_ERR_CORRUPT,
                      "Bad magic bytes; this is not a KV snapshot.");
        return -1;
    }
    if (data[4] != KVS_FORMAT_VERSION) {
        kvs_error_set(err, KVS_ERR_CORRUPT,
                      "Unsupported snapshot version: %u.", (unsigned)data[4]);
        return -1;
    }
    count = read_u32_be(data + 8);
    if (count > KVS_MAX_ENTRIES) {
        kvs_error_set(err, KVS_ERR_CORRUPT,
                      "Entry count %lu exceeds the safe limit.",
                      (unsigned long)count);
        return -1;
    }

    kvs_map_init(&map);
    offset = KVS_HEADER_SIZE;

    for (index = 0; index < count; index++) {
        uint16_t key_length;
        uint32_t value_length;
        const unsigned char *key;
        const unsigned char *value;
        KvsError validation;

        if (offset + 6 > body_length) {
            kvs_error_set(err, KVS_ERR_CORRUPT,
                          "File ends in the middle of an entry header.");
            kvs_map_free(&map);
            return -1;
        }
        key_length = read_u16_be(data + offset);
        value_length = read_u32_be(data + offset + 2);
        offset += 6;

        if (key_length == 0 || key_length > KVS_MAX_KEY_BYTES) {
            kvs_error_set(err, KVS_ERR_CORRUPT, "Invalid key length: %u.",
                          (unsigned)key_length);
            kvs_map_free(&map);
            return -1;
        }
        if (value_length > KVS_MAX_VALUE_BYTES) {
            kvs_error_set(err, KVS_ERR_CORRUPT, "Invalid value length: %lu.",
                          (unsigned long)value_length);
            kvs_map_free(&map);
            return -1;
        }
        if ((size_t)key_length + (size_t)value_length > body_length - offset) {
            kvs_error_set(err, KVS_ERR_CORRUPT,
                          "Entry length points past the end of the file.");
            kvs_map_free(&map);
            return -1;
        }

        key = data + offset;
        value = key + key_length;
        if (!kvs_utf8_validate((const char *)key, key_length) ||
            !kvs_utf8_validate((const char *)value, value_length)) {
            kvs_error_set(err, KVS_ERR_CORRUPT,
                          "Entry text is not valid UTF-8.");
            kvs_map_free(&map);
            return -1;
        }

        kvs_error_clear(&validation);
        if (kvs_validate_key((const char *)key, key_length, &validation) != 0 ||
            kvs_validate_value((const char *)value, value_length,
                               &validation) != 0) {
            kvs_error_set(err, KVS_ERR_CORRUPT, "%s", validation.message);
            kvs_map_free(&map);
            return -1;
        }

        if (kvs_map_get(&map, (const char *)key, key_length) != NULL) {
            kvs_error_set(err, KVS_ERR_CORRUPT, "Duplicate key in snapshot: %.*s",
                          (int)key_length, (const char *)key);
            kvs_map_free(&map);
            return -1;
        }
        if (kvs_map_set(&map, (const char *)key, key_length,
                        (const char *)value, value_length, NULL, err) != 0) {
            kvs_map_free(&map);
            return -1;
        }
        offset += key_length + value_length;
    }

    if (offset != body_length) {
        kvs_error_set(err, KVS_ERR_CORRUPT,
                      "Unexpected trailing bytes after the last entry.");
        kvs_map_free(&map);
        return -1;
    }

    *entries = map;
    return 0;
}

int kvs_snapshot_read_file(const char *path, KvMap *entries, KvsError *err)
{
    unsigned char *data = NULL;
    size_t length = 0;
    int result;

    if (kvs_platform_read_file(path, &data, &length, err) != 0) {
        return -1;
    }
    result = kvs_snapshot_decode(data, length, entries, err);
    free(data);
    return result;
}

int kvs_snapshot_write_file(const char *path, const KvMap *entries,
                            size_t *written, KvsError *err)
{
    unsigned char *data = NULL;
    size_t length = 0;
    int result;

    if (kvs_snapshot_encode(entries, &data, &length, err) != 0) {
        return -1;
    }
    result = kvs_platform_write_atomic(path, data, length, err);
    if (result == 0 && written != NULL) {
        *written = length;
    }
    free(data);
    return result;
}

static int snapshot_name_valid(const char *name, KvsError *err)
{
    size_t length;

    if (name == NULL) {
        kvs_error_set(err, KVS_ERR_VALIDATION, "Invalid snapshot file name.");
        return 0;
    }
    length = strlen(name);
    if (length == 0 || length >= KVS_SNAPSHOT_NAME_MAX ||
        strcmp(name, KVS_SNAPSHOT_SUFFIX) == 0 ||
        !kvs_ends_with(name, KVS_SNAPSHOT_SUFFIX) ||
        strchr(name, '/') != NULL || strchr(name, '\\') != NULL ||
#ifdef _WIN32
        strchr(name, ':') != NULL ||
#endif
        strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        kvs_error_set(err, KVS_ERR_VALIDATION, "Invalid snapshot file name.");
        return 0;
    }
    return 1;
}

static int snapshot_path(const KvSnapshotManager *manager, const char *name,
                         char *path, size_t size)
{
    int written = snprintf(path, size, "%s/%s", manager->directory, name);
    return written >= 0 && (size_t)written < size;
}

static int read_entry_count(const char *path, uint32_t *count, int *valid)
{
    FILE *file;
    unsigned char header[KVS_HEADER_SIZE];
    size_t read;

    *count = 0;
    *valid = 0;
    file = fopen(path, "rb");
    if (file == NULL) {
        return 0;
    }
    read = fread(header, 1, sizeof(header), file);
    fclose(file);
    if (read != sizeof(header)) {
        return 0;
    }
    if (memcmp(header, KVS_MAGIC, 4) != 0 ||
        header[4] != KVS_FORMAT_VERSION) {
        return 0;
    }
    *count = read_u32_be(header + 8);
    if (*count > KVS_MAX_ENTRIES) {
        *count = 0;
        return 0;
    }
    *valid = 1;
    return 0;
}

static int digits_at(const char *text, size_t offset, size_t count,
                     uint32_t *value)
{
    uint32_t result = 0;
    size_t index;

    for (index = 0; index < count; index++) {
        char ch = text[offset + index];
        if (ch < '0' || ch > '9') {
            return 0;
        }
        result = result * 10 + (uint32_t)(ch - '0');
    }
    *value = result;
    return 1;
}

static int parse_snapshot_name(const char *name, int64_t *sort_us,
                               int *counter)
{
    size_t length = strlen(name);
    uint32_t year;
    uint32_t month;
    uint32_t day;
    uint32_t hour;
    uint32_t minute;
    uint32_t second;
    uint32_t microsecond;
    uint32_t collision = 1;
    int64_t timestamp;

    *sort_us = 0;
    *counter = 0;

    if (length < 31 || strncmp(name, "snap-", 5) != 0 ||
        name[13] != '-' || name[20] != '-' ||
        strcmp(name + length - 4, KVS_SNAPSHOT_SUFFIX) != 0) {
        return 0;
    }
    if (!digits_at(name, 5, 4, &year) ||
        !digits_at(name, 9, 2, &month) ||
        !digits_at(name, 11, 2, &day) ||
        !digits_at(name, 14, 2, &hour) ||
        !digits_at(name, 16, 2, &minute) ||
        !digits_at(name, 18, 2, &second) ||
        !digits_at(name, 21, 6, &microsecond)) {
        return 0;
    }

    if (name[27] == '.') {
        if (length != 31) {
            return 0;
        }
    } else if (name[27] == '-') {
        size_t counter_start = 28;
        size_t counter_end = length - 4;
        uint32_t parsed = 0;
        size_t index;
        if (counter_end <= counter_start) {
            return 0;
        }
        for (index = counter_start; index < counter_end; index++) {
            if (name[index] < '0' || name[index] > '9') {
                return 0;
            }
            parsed = parsed * 10 + (uint32_t)(name[index] - '0');
            if (parsed > 1000000000u) {
                return 0;
            }
        }
        if (parsed < 2) {
            return 0;
        }
        collision = (int)parsed;
    } else {
        return 0;
    }

    timestamp = kvs_platform_make_utc_us((int)year, (int)month, (int)day,
                                         (int)hour, (int)minute, (int)second,
                                         (int)microsecond);
    if (timestamp == INT64_MIN) {
        return 0;
    }
    *sort_us = timestamp;
    *counter = (int)collision;
    return 1;
}

typedef struct {
    KvSnapshotInfo info;
    int64_t sort_us;
    int counter;
} SortItem;

static int sort_item_compare(const void *left, const void *right)
{
    const SortItem *a = (const SortItem *)left;
    const SortItem *b = (const SortItem *)right;

    if (a->sort_us != b->sort_us) {
        return a->sort_us < b->sort_us ? 1 : -1;
    }
    if (a->counter != b->counter) {
        return a->counter < b->counter ? 1 : -1;
    }
    return strcmp(b->info.name, a->info.name);
}

static int new_snapshot_name(const KvSnapshotManager *manager, char *name,
                             size_t size)
{
    char stamp[64];
    int written;
    int counter;

    kvs_platform_format_stamp(kvs_platform_now_us(), stamp, sizeof(stamp));
    written = snprintf(name, size, "snap-%s.kvs", stamp);
    if (written < 0 || (size_t)written >= size) {
        return 0;
    }
    {
        char path[KVS_SNAPSHOT_NAME_MAX + 512];
        if (!snapshot_path(manager, name, path, sizeof(path))) {
            return 0;
        }
        if (!kvs_platform_file_exists(path)) {
            return 1;
        }
    }
    for (counter = 2; counter < 1000000; counter++) {
        char path[KVS_SNAPSHOT_NAME_MAX + 512];
        written = snprintf(name, size, "snap-%s-%d.kvs", stamp, counter);
        if (written < 0 || (size_t)written >= size) {
            return 0;
        }
        if (!snapshot_path(manager, name, path, sizeof(path))) {
            return 0;
        }
        if (!kvs_platform_file_exists(path)) {
            return 1;
        }
    }
    return 0;
}

int kvs_snapshot_manager_init(KvSnapshotManager *manager,
                              const char *directory, KvsError *err)
{
    KvsDirList temporary;
    size_t index;

    memset(manager, 0, sizeof(*manager));
    if (kvs_platform_mkdir_p(directory, err) != 0) {
        return -1;
    }
    manager->directory = kvs_platform_abspath(directory, err);
    if (manager->directory == NULL) {
        return -1;
    }
    if (kvs_mutex_init(&manager->lock, err) != 0) {
        free(manager->directory);
        manager->directory = NULL;
        return -1;
    }

    kvs_error_clear(err);
    if (kvs_platform_list_files(manager->directory, KVS_TEMP_SUFFIX,
                                &temporary, err) == 0) {
        for (index = 0; index < temporary.count; index++) {
            char path[KVS_SNAPSHOT_NAME_MAX + 512];
            if (!snapshot_path(manager, temporary.names[index], path,
                               sizeof(path))) {
                continue;
            }
            if (kvs_platform_remove(path) == 0) {
                char **grown = (char **)realloc(
                    manager->cleaned_temp_files,
                    (manager->cleaned_count + 1) * sizeof(char *));
                if (grown != NULL) {
                    char *copy = kvs_strdup(temporary.names[index]);
                    if (copy != NULL) {
                        manager->cleaned_temp_files = grown;
                        manager->cleaned_temp_files[manager->cleaned_count++] =
                            copy;
                    }
                }
            }
        }
        kvs_dir_list_free(&temporary);
    }
    kvs_error_clear(err);
    return 0;
}

void kvs_snapshot_manager_free(KvSnapshotManager *manager)
{
    size_t index;

    if (manager == NULL) {
        return;
    }
    for (index = 0; index < manager->cleaned_count; index++) {
        free(manager->cleaned_temp_files[index]);
    }
    free(manager->cleaned_temp_files);
    free(manager->directory);
    kvs_mutex_destroy(&manager->lock);
    memset(manager, 0, sizeof(*manager));
}

int kvs_snapshot_manager_create(KvSnapshotManager *manager, KvStore *store,
                                KvSnapshotInfo *info, KvsError *err)
{
    KvMap copy;
    char name[KVS_SNAPSHOT_NAME_MAX];
    char path[KVS_SNAPSHOT_NAME_MAX + 512];
    size_t written = 0;
    int result = -1;

    kvs_map_init(&copy);
    kvs_mutex_lock(&manager->lock);

    if (kvs_store_snapshot(store, &copy, err) != 0) {
        goto done;
    }
    if (!new_snapshot_name(manager, name, sizeof(name))) {
        kvs_error_set(err, KVS_ERR_WRITE, "Could not create a unique snapshot name.");
        goto done;
    }
    if (!snapshot_path(manager, name, path, sizeof(path))) {
        kvs_error_set(err, KVS_ERR_WRITE, "Snapshot path is too long.");
        goto done;
    }
    if (kvs_snapshot_write_file(path, &copy, &written, err) != 0) {
        goto done;
    }
    if (kvs_platform_file_size(path, &info->size, err) != 0 ||
        kvs_platform_file_mtime_us(path, &info->created_at_us, err) != 0) {
        goto done;
    }
    snprintf(info->name, sizeof(info->name), "%s", name);
    info->entries = (uint32_t)copy.count;
    info->valid = 1;
    (void)written;
    result = 0;

done:
    kvs_map_free(&copy);
    kvs_mutex_unlock(&manager->lock);
    return result;
}

int kvs_snapshot_manager_restore(KvSnapshotManager *manager, KvStore *store,
                                 const char *name, KvSnapshotInfo *info,
                                 KvsError *err)
{
    KvMap decoded;
    char path[KVS_SNAPSHOT_NAME_MAX + 512];
    size_t count = 0;
    int result = -1;

    kvs_map_init(&decoded);
    kvs_mutex_lock(&manager->lock);

    if (!snapshot_name_valid(name, err)) {
        goto done;
    }
    if (!snapshot_path(manager, name, path, sizeof(path))) {
        kvs_error_set(err, KVS_ERR_VALIDATION, "Invalid snapshot file name.");
        goto done;
    }
    if (!kvs_platform_is_regular_file(path)) {
        kvs_error_set(err, KVS_ERR_NOT_FOUND, "Snapshot not found: %s", name);
        goto done;
    }
    if (kvs_platform_file_size(path, &info->size, err) != 0 ||
        kvs_platform_file_mtime_us(path, &info->created_at_us, err) != 0) {
        goto done;
    }
    if (kvs_snapshot_read_file(path, &decoded, err) != 0) {
        goto done;
    }
    if (kvs_store_replace_all(store, &decoded, &count, err) != 0) {
        goto done;
    }
    snprintf(info->name, sizeof(info->name), "%s", name);
    info->entries = (uint32_t)count;
    info->valid = 1;
    result = 0;

done:
    kvs_map_free(&decoded);
    kvs_mutex_unlock(&manager->lock);
    return result;
}

int kvs_snapshot_manager_restore_latest(KvSnapshotManager *manager,
                                        KvStore *store, KvSnapshotInfo *info,
                                        KvsError *err)
{
    KvSnapshotList list;
    char name[KVS_SNAPSHOT_NAME_MAX];
    int result;

    if (kvs_snapshot_manager_list(manager, &list, err) != 0) {
        return -1;
    }
    if (list.count == 0) {
        kvs_snapshot_list_free(&list);
        kvs_error_set(err, KVS_ERR_NOT_FOUND,
                      "There are no snapshots to restore.");
        return -1;
    }
    snprintf(name, sizeof(name), "%s", list.items[0].name);
    kvs_snapshot_list_free(&list);
    result = kvs_snapshot_manager_restore(manager, store, name, info, err);
    return result;
}

int kvs_snapshot_manager_list(KvSnapshotManager *manager,
                              KvSnapshotList *list, KvsError *err)
{
    KvsDirList files;
    SortItem *items;
    size_t index;
    size_t kept = 0;

    list->items = NULL;
    list->count = 0;

    if (kvs_platform_list_files(manager->directory, KVS_SNAPSHOT_SUFFIX,
                                &files, err) != 0) {
        return -1;
    }

    items = (SortItem *)calloc(files.count == 0 ? 1 : files.count,
                               sizeof(SortItem));
    if (items == NULL) {
        kvs_dir_list_free(&files);
        kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
        return -1;
    }

    for (index = 0; index < files.count; index++) {
        char path[KVS_SNAPSHOT_NAME_MAX + 512];
        uint64_t size;
        int64_t modified;
        uint32_t count;
        int valid;
        SortItem *item;

        if (!snapshot_path(manager, files.names[index], path, sizeof(path))) {
            continue;
        }
        if (kvs_platform_file_size(path, &size, err) != 0) {
            kvs_error_clear(err);
            continue;
        }
        if (kvs_platform_file_mtime_us(path, &modified, err) != 0) {
            kvs_error_clear(err);
            modified = 0;
        }
        read_entry_count(path, &count, &valid);

        item = &items[kept];
        memset(item, 0, sizeof(*item));
        snprintf(item->info.name, sizeof(item->info.name), "%s",
                 files.names[index]);
        item->info.size = size;
        item->info.created_at_us = modified;
        item->info.entries = count;
        item->info.valid = valid;
        if (!parse_snapshot_name(item->info.name, &item->sort_us,
                                 &item->counter)) {
            item->sort_us = modified;
            item->counter = 0;
        }
        kept++;
    }

    if (kept > 1) {
        qsort(items, kept, sizeof(SortItem), sort_item_compare);
    }

    if (kept > 0) {
        list->items = (KvSnapshotInfo *)malloc(kept * sizeof(KvSnapshotInfo));
        if (list->items == NULL) {
            free(items);
            kvs_dir_list_free(&files);
            kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
            return -1;
        }
        for (index = 0; index < kept; index++) {
            list->items[index] = items[index].info;
        }
        list->count = kept;
    }

    free(items);
    kvs_dir_list_free(&files);
    return 0;
}

size_t kvs_snapshot_manager_count(KvSnapshotManager *manager)
{
    KvSnapshotList list;
    KvsError ignored;
    size_t count;

    kvs_error_clear(&ignored);
    if (kvs_snapshot_manager_list(manager, &list, &ignored) != 0) {
        return 0;
    }
    count = list.count;
    kvs_snapshot_list_free(&list);
    return count;
}

void kvs_snapshot_list_free(KvSnapshotList *list)
{
    if (list == NULL) {
        return;
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
}
