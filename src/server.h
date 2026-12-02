#ifndef KVS_SERVER_H
#define KVS_SERVER_H

#include "platform.h"
#include "snapshot.h"
#include "store.h"

typedef struct {
    KvStore *store;
    KvSnapshotManager *snapshots;
    char *web_root;
    KvsSocket listener;
    int listener_open;
    int socket_initialized;
    int port;
    char host[128];
    int64_t started_at_us;
    volatile int stop;
    KvsMutex log_lock;
    KvsMutex connection_lock;
    volatile int active_connections;
} KvsServer;

KvsServer *kvs_server_create(KvStore *store, KvSnapshotManager *snapshots,
                             const char *host, int port, const char *web_root,
                             KvsError *err);
int kvs_server_start(KvsServer *server, KvsError *err);
void kvs_server_serve(KvsServer *server);
void kvs_server_stop(KvsServer *server);
void kvs_server_free(KvsServer *server);
int kvs_server_port(const KvsServer *server);
const char *kvs_server_host(const KvsServer *server);

#endif /* KVS_SERVER_H */
