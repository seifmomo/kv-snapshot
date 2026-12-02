#ifndef KVS_SNAPSHOT_H
#define KVS_SNAPSHOT_H

#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "hashmap.h"
#include "platform.h"
#include "store.h"

#define KVS_MAGIC "KVSN"
#define KVS_FORMAT_VERSION 1
#define KVS_CHECKSUM_SIZE 32
#define KVS_SNAPSHOT_SUFFIX ".kvs"
#define KVS_TEMP_SUFFIX ".tmp"
#define KVS_SNAPSHOT_NAME_MAX 256

typedef struct {
    char name[KVS_SNAPSHOT_NAME_MAX];
    uint64_t size;
    int64_t created_at_us;
    uint32_t entries;
    int valid;
} KvSnapshotInfo;

typedef struct {
    KvSnapshotInfo *items;
    size_t count;
} KvSnapshotList;

typedef struct {
    char *directory;
    KvsMutex lock;
    char **cleaned_temp_files;
    size_t cleaned_count;
} KvSnapshotManager;

int kvs_snapshot_encode(const KvMap *entries, unsigned char **data,
                        size_t *length, KvsError *err);
int kvs_snapshot_decode(const unsigned char *data, size_t length,
                        KvMap *entries, KvsError *err);
int kvs_snapshot_read_file(const char *path, KvMap *entries, KvsError *err);
int kvs_snapshot_write_file(const char *path, const KvMap *entries,
                            size_t *written, KvsError *err);

int kvs_snapshot_manager_init(KvSnapshotManager *manager,
                              const char *directory, KvsError *err);
void kvs_snapshot_manager_free(KvSnapshotManager *manager);
int kvs_snapshot_manager_create(KvSnapshotManager *manager, KvStore *store,
                                KvSnapshotInfo *info, KvsError *err);
int kvs_snapshot_manager_restore(KvSnapshotManager *manager, KvStore *store,
                                 const char *name, KvSnapshotInfo *info,
                                 KvsError *err);
int kvs_snapshot_manager_restore_latest(KvSnapshotManager *manager,
                                        KvStore *store, KvSnapshotInfo *info,
                                        KvsError *err);
int kvs_snapshot_manager_list(KvSnapshotManager *manager,
                              KvSnapshotList *list, KvsError *err);
size_t kvs_snapshot_manager_count(KvSnapshotManager *manager);
void kvs_snapshot_list_free(KvSnapshotList *list);

#endif /* KVS_SNAPSHOT_H */
