#ifndef KVS_PLATFORM_H
#define KVS_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

#include "error.h"

#ifdef _WIN32
typedef struct {
    void *handle;
} KvsMutex;

typedef struct {
    void *handle;
} KvsThread;
#else
#include <pthread.h>

typedef struct {
    pthread_mutex_t handle;
} KvsMutex;

typedef struct {
    pthread_t handle;
} KvsThread;
#endif

typedef void *(*KvsThreadFn)(void *argument);

typedef struct {
    uintptr_t handle;
} KvsSocket;

#define KVS_SOCKET_INVALID ((uintptr_t)~(uintptr_t)0)

typedef struct {
    char **names;
    size_t count;
} KvsDirList;

/* Threads and locks ------------------------------------------------------ */
int kvs_mutex_init(KvsMutex *mutex, KvsError *err);
void kvs_mutex_destroy(KvsMutex *mutex);
void kvs_mutex_lock(KvsMutex *mutex);
void kvs_mutex_unlock(KvsMutex *mutex);

int kvs_thread_create(KvsThread *thread, KvsThreadFn function,
                      void *argument, KvsError *err);
void kvs_thread_join(KvsThread *thread);
void kvs_thread_detach(KvsThread *thread);

/* Sockets ---------------------------------------------------------------- */
int kvs_socket_system_init(KvsError *err);
void kvs_socket_system_cleanup(void);
int kvs_socket_listen(const char *host, int port, KvsSocket *listener,
                      char *bound_host, size_t bound_host_size,
                      int *bound_port, KvsError *err);
int kvs_socket_connect(const char *host, int port, KvsSocket *client,
                       KvsError *err);
int kvs_socket_accept(KvsSocket listener, KvsSocket *client, KvsError *err);
int kvs_socket_read(KvsSocket socket, void *buffer, size_t length,
                    KvsError *err);
int kvs_socket_write_all(KvsSocket socket, const void *buffer, size_t length,
                         KvsError *err);
void kvs_socket_close(KvsSocket socket);
int kvs_socket_set_timeout(KvsSocket socket, int seconds);
int kvs_socket_wait_readable(KvsSocket socket, int timeout_ms);

/* Files and directories -------------------------------------------------- */
int kvs_platform_mkdir_p(const char *path, KvsError *err);
char *kvs_platform_abspath(const char *path, KvsError *err);
int kvs_platform_file_exists(const char *path);
int kvs_platform_is_regular_file(const char *path);
int kvs_platform_file_size(const char *path, uint64_t *size, KvsError *err);
int kvs_platform_file_mtime_us(const char *path, int64_t *timestamp_us,
                               KvsError *err);
int kvs_platform_read_file(const char *path, unsigned char **data,
                           size_t *length, KvsError *err);
int kvs_platform_write_atomic(const char *path, const unsigned char *data,
                              size_t length, KvsError *err);
int kvs_platform_remove(const char *path);
int kvs_platform_fsync_dir(const char *directory, KvsError *err);
int kvs_platform_list_files(const char *directory, const char *suffix,
                            KvsDirList *list, KvsError *err);
void kvs_dir_list_free(KvsDirList *list);

/* Time and process helpers ----------------------------------------------- */
int64_t kvs_platform_now_us(void);
int64_t kvs_platform_make_utc_us(int year, int month, int day,
                                 int hour, int minute, int second,
                                 int microsecond);
void kvs_platform_format_iso8601(int64_t timestamp_us, char *buffer,
                                 size_t size);
void kvs_platform_format_stamp(int64_t timestamp_us, char *buffer,
                               size_t size);
const char *kvs_platform_temp_dir(void);
int kvs_platform_pid(void);
void kvs_platform_sleep_ms(int milliseconds);
void kvs_platform_init_console(void);
int kvs_platform_open_url(const char *url);

/* Signal handling -------------------------------------------------------- */
void kvs_platform_install_signal_handlers(void);
void kvs_platform_request_stop(void);
int kvs_platform_stop_requested(void);

#endif /* KVS_PLATFORM_H */
