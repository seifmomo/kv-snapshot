#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winerror.h>
#include <direct.h>
#include <io.h>
#include <process.h>
#include <objbase.h>
#include <shellapi.h>
#else
#include <arpa/inet.h>
#include <dirent.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#endif

#include "platform.h"

#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

#ifdef _WIN32
/* MinGW hides the POSIX-named CRT helper in strict C99 mode. */
int _fileno(FILE *stream);
#endif

#ifndef KVS_PATH_MAX
#ifdef PATH_MAX
#define KVS_PATH_MAX PATH_MAX
#else
#define KVS_PATH_MAX 4096
#endif
#endif

#ifndef _WIN32
#ifndef S_ISREG
#define S_ISREG(mode) (((mode) & S_IFMT) == S_IFREG)
#endif
#endif

static volatile sig_atomic_t g_stop_requested = 0;

/* ------------------------------------------------------------------------- */
/* Threads and locks                                                         */
/* ------------------------------------------------------------------------- */

#ifdef _WIN32

typedef struct {
    KvsThreadFn function;
    void *argument;
} ThreadStart;

static DWORD WINAPI thread_entry(LPVOID raw)
{
    ThreadStart *start = (ThreadStart *)raw;
    KvsThreadFn function = start->function;
    void *argument = start->argument;

    free(start);
    function(argument);
    return 0;
}

int kvs_mutex_init(KvsMutex *mutex, KvsError *err)
{
    CRITICAL_SECTION *section;

    section = (CRITICAL_SECTION *)malloc(sizeof(CRITICAL_SECTION));
    if (section == NULL) {
        kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
        return -1;
    }
    InitializeCriticalSection(section);
    mutex->handle = section;
    return 0;
}

void kvs_mutex_destroy(KvsMutex *mutex)
{
    if (mutex != NULL && mutex->handle != NULL) {
        DeleteCriticalSection((CRITICAL_SECTION *)mutex->handle);
        free(mutex->handle);
        mutex->handle = NULL;
    }
}

void kvs_mutex_lock(KvsMutex *mutex)
{
    EnterCriticalSection((CRITICAL_SECTION *)mutex->handle);
}

void kvs_mutex_unlock(KvsMutex *mutex)
{
    LeaveCriticalSection((CRITICAL_SECTION *)mutex->handle);
}

int kvs_thread_create(KvsThread *thread, KvsThreadFn function,
                      void *argument, KvsError *err)
{
    ThreadStart *start = (ThreadStart *)malloc(sizeof(ThreadStart));
    HANDLE handle;

    if (start == NULL) {
        kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
        return -1;
    }
    start->function = function;
    start->argument = argument;

    handle = CreateThread(NULL, 0, thread_entry, start, 0, NULL);
    if (handle == NULL) {
        free(start);
        kvs_error_set(err, KVS_ERR_INTERNAL, "Could not create a thread.");
        return -1;
    }
    thread->handle = handle;
    return 0;
}

void kvs_thread_join(KvsThread *thread)
{
    if (thread != NULL && thread->handle != NULL) {
        WaitForSingleObject((HANDLE)thread->handle, INFINITE);
        CloseHandle((HANDLE)thread->handle);
        thread->handle = NULL;
    }
}

void kvs_thread_detach(KvsThread *thread)
{
    if (thread != NULL && thread->handle != NULL) {
        CloseHandle((HANDLE)thread->handle);
        thread->handle = NULL;
    }
}

#else /* POSIX */

int kvs_mutex_init(KvsMutex *mutex, KvsError *err)
{
    if (pthread_mutex_init(&mutex->handle, NULL) != 0) {
        kvs_error_set(err, KVS_ERR_INTERNAL, "Could not initialise a mutex.");
        return -1;
    }
    return 0;
}

void kvs_mutex_destroy(KvsMutex *mutex)
{
    if (mutex != NULL) {
        pthread_mutex_destroy(&mutex->handle);
    }
}

void kvs_mutex_lock(KvsMutex *mutex)
{
    pthread_mutex_lock(&mutex->handle);
}

void kvs_mutex_unlock(KvsMutex *mutex)
{
    pthread_mutex_unlock(&mutex->handle);
}

int kvs_thread_create(KvsThread *thread, KvsThreadFn function,
                      void *argument, KvsError *err)
{
    if (pthread_create(&thread->handle, NULL, function, argument) != 0) {
        kvs_error_set(err, KVS_ERR_INTERNAL, "Could not create a thread.");
        return -1;
    }
    return 0;
}

void kvs_thread_join(KvsThread *thread)
{
    if (thread != NULL) {
        pthread_join(thread->handle, NULL);
    }
}

void kvs_thread_detach(KvsThread *thread)
{
    if (thread != NULL) {
        pthread_detach(thread->handle);
    }
}

#endif /* _WIN32 */

/* ------------------------------------------------------------------------- */
/* Sockets                                                                   */
/* ------------------------------------------------------------------------- */

#ifdef _WIN32
static int g_socket_refcount = 0;

static void socket_error_text(int code, char *buffer, size_t size)
{
    DWORD flags = FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    DWORD written = FormatMessageA(flags, NULL, (DWORD)code, 0, buffer,
                                   (DWORD)size, NULL);
    if (written == 0) {
        snprintf(buffer, size, "Windows socket error %d", code);
        return;
    }
    while (written > 0 &&
           (buffer[written - 1] == '\r' || buffer[written - 1] == '\n' ||
            buffer[written - 1] == ' ')) {
        buffer[--written] = '\0';
    }
}
#endif

int kvs_socket_system_init(KvsError *err)
{
#ifdef _WIN32
    WSADATA data;
    int result;

    if (g_socket_refcount > 0) {
        g_socket_refcount++;
        return 0;
    }
    result = WSAStartup(MAKEWORD(2, 2), &data);
    if (result != 0) {
        char message[256];
        socket_error_text(result, message, sizeof(message));
        kvs_error_set(err, KVS_ERR_INTERNAL,
                      "Could not initialise Winsock: %s", message);
        return -1;
    }
    g_socket_refcount = 1;
#else
    (void)err;
#endif
    return 0;
}

void kvs_socket_system_cleanup(void)
{
#ifdef _WIN32
    if (g_socket_refcount > 0) {
        g_socket_refcount--;
        if (g_socket_refcount == 0) {
            WSACleanup();
        }
    }
#endif
}

static int socket_close_native(uintptr_t handle)
{
#ifdef _WIN32
    return closesocket((SOCKET)handle);
#else
    return close((int)handle);
#endif
}

int kvs_socket_listen(const char *host, int port, KvsSocket *listener,
                      char *bound_host, size_t bound_host_size,
                      int *bound_port, KvsError *err)
{
    struct addrinfo hints;
    struct addrinfo *addresses = NULL;
    struct addrinfo *address;
    char port_text[16];
    char last_error[256] = "unknown error";
    const char *requested_host = host;
    int family;

    if (requested_host == NULL || requested_host[0] == '\0') {
        requested_host = "0.0.0.0";
    }
    snprintf(port_text, sizeof(port_text), "%d", port);
    family = strchr(requested_host, ':') != NULL ? AF_INET6 : AF_INET;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = family;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_flags = AI_PASSIVE;

    {
        int result = getaddrinfo(requested_host, port_text, &hints, &addresses);
        if (result != 0) {
#ifdef _WIN32
            socket_error_text(result, last_error, sizeof(last_error));
#else
            snprintf(last_error, sizeof(last_error), "%s", gai_strerror(result));
#endif
            kvs_error_set(err, KVS_ERR_INTERNAL,
                          "Could not resolve %s: %s", requested_host, last_error);
            return -1;
        }
    }

    for (address = addresses; address != NULL; address = address->ai_next) {
#ifdef _WIN32
        SOCKET native = socket(address->ai_family, address->ai_socktype,
                               address->ai_protocol);
        int one = 1;
        int bound = 0;
        struct sockaddr_storage bound_address;
        int bound_length = (int)sizeof(bound_address);

        if (native == INVALID_SOCKET) {
            socket_error_text(WSAGetLastError(), last_error, sizeof(last_error));
            continue;
        }
        setsockopt(native, SOL_SOCKET, SO_REUSEADDR, (const char *)&one,
                   sizeof(one));
        if (bind(native, address->ai_addr, (int)address->ai_addrlen) != 0) {
            socket_error_text(WSAGetLastError(), last_error, sizeof(last_error));
            closesocket(native);
            continue;
        }
        if (listen(native, SOMAXCONN) != 0) {
            socket_error_text(WSAGetLastError(), last_error, sizeof(last_error));
            closesocket(native);
            continue;
        }
        if (getsockname(native, (struct sockaddr *)&bound_address,
                        &bound_length) == 0) {
            char service[16];
            if (getnameinfo((struct sockaddr *)&bound_address,
                            bound_length, bound_host, (DWORD)bound_host_size,
                            service, (DWORD)sizeof(service),
                            NI_NUMERICHOST | NI_NUMERICSERV) == 0) {
                *bound_port = atoi(service);
                bound = 1;
            }
        }
        if (!bound) {
            snprintf(bound_host, bound_host_size, "%s", requested_host);
            *bound_port = port;
        }
        listener->handle = (uintptr_t)native;
        freeaddrinfo(addresses);
        return 0;
#else
        int native = socket(address->ai_family, address->ai_socktype,
                            address->ai_protocol);
        int one = 1;
        int bound = 0;
        struct sockaddr_storage bound_address;
        socklen_t bound_length = sizeof(bound_address);

        if (native < 0) {
            snprintf(last_error, sizeof(last_error), "%s", strerror(errno));
            continue;
        }
        setsockopt(native, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        if (bind(native, address->ai_addr, address->ai_addrlen) != 0) {
            snprintf(last_error, sizeof(last_error), "%s", strerror(errno));
            close(native);
            continue;
        }
        if (listen(native, SOMAXCONN) != 0) {
            snprintf(last_error, sizeof(last_error), "%s", strerror(errno));
            close(native);
            continue;
        }
        if (getsockname(native, (struct sockaddr *)&bound_address,
                        &bound_length) == 0) {
            char service[16];
            if (getnameinfo((struct sockaddr *)&bound_address, bound_length,
                            bound_host, (socklen_t)bound_host_size,
                            service, (socklen_t)sizeof(service),
                            NI_NUMERICHOST | NI_NUMERICSERV) == 0) {
                *bound_port = atoi(service);
                bound = 1;
            }
        }
        if (!bound) {
            snprintf(bound_host, bound_host_size, "%s", requested_host);
            *bound_port = port;
        }
        listener->handle = (uintptr_t)native;
        freeaddrinfo(addresses);
        return 0;
#endif
    }

    freeaddrinfo(addresses);
    kvs_error_set(err, KVS_ERR_INTERNAL,
                  "Could not bind to %s:%d: %s", requested_host, port,
                  last_error);
    return -1;
}

int kvs_socket_connect(const char *host, int port, KvsSocket *client,
                       KvsError *err)
{
    struct addrinfo hints;
    struct addrinfo *addresses = NULL;
    struct addrinfo *address;
    char port_text[16];
    char last_error[256] = "unknown error";

    snprintf(port_text, sizeof(port_text), "%d", port);
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    {
        int result = getaddrinfo(host, port_text, &hints, &addresses);
        if (result != 0) {
#ifdef _WIN32
            socket_error_text(result, last_error, sizeof(last_error));
#else
            snprintf(last_error, sizeof(last_error), "%s", gai_strerror(result));
#endif
            kvs_error_set(err, KVS_ERR_INTERNAL,
                          "Could not resolve %s: %s", host, last_error);
            return -1;
        }
    }

    for (address = addresses; address != NULL; address = address->ai_next) {
#ifdef _WIN32
        SOCKET native = socket(address->ai_family, address->ai_socktype,
                               address->ai_protocol);
        if (native == INVALID_SOCKET) {
            socket_error_text(WSAGetLastError(), last_error, sizeof(last_error));
            continue;
        }
        if (connect(native, address->ai_addr, (int)address->ai_addrlen) != 0) {
            socket_error_text(WSAGetLastError(), last_error, sizeof(last_error));
            closesocket(native);
            continue;
        }
#else
        int native = socket(address->ai_family, address->ai_socktype,
                            address->ai_protocol);
        if (native < 0) {
            snprintf(last_error, sizeof(last_error), "%s", strerror(errno));
            continue;
        }
        if (connect(native, address->ai_addr, address->ai_addrlen) != 0) {
            snprintf(last_error, sizeof(last_error), "%s", strerror(errno));
            close(native);
            continue;
        }
#endif
        client->handle = (uintptr_t)native;
        freeaddrinfo(addresses);
        return 0;
    }

    freeaddrinfo(addresses);
    kvs_error_set(err, KVS_ERR_IO, "Could not connect to %s:%d: %s", host, port,
                  last_error);
    return -1;
}

int kvs_socket_accept(KvsSocket listener, KvsSocket *client, KvsError *err)
{
#ifdef _WIN32
    SOCKET native = accept((SOCKET)listener.handle, NULL, NULL);
    if (native == INVALID_SOCKET) {
        char message[256];
        socket_error_text(WSAGetLastError(), message, sizeof(message));
        kvs_error_set(err, KVS_ERR_IO, "Could not accept a connection: %s",
                      message);
        return -1;
    }
    client->handle = (uintptr_t)native;
#else
    int native = accept((int)listener.handle, NULL, NULL);
    if (native < 0) {
        kvs_error_set(err, KVS_ERR_IO, "Could not accept a connection: %s",
                      strerror(errno));
        return -1;
    }
    client->handle = (uintptr_t)native;
#endif
    kvs_socket_set_timeout(*client, 10);
    return 0;
}

int kvs_socket_read(KvsSocket socket, void *buffer, size_t length,
                    KvsError *err)
{
    int received;
    int request = length > (size_t)INT_MAX ? INT_MAX : (int)length;

#ifdef _WIN32
    received = recv((SOCKET)socket.handle, (char *)buffer, request, 0);
    if (received == SOCKET_ERROR) {
        char message[256];
        socket_error_text(WSAGetLastError(), message, sizeof(message));
        kvs_error_set(err, KVS_ERR_IO, "Could not read from the socket: %s",
                      message);
        return -1;
    }
#else
    received = (int)recv((int)socket.handle, buffer, (size_t)request, 0);
    if (received < 0) {
        kvs_error_set(err, KVS_ERR_IO, "Could not read from the socket: %s",
                      strerror(errno));
        return -1;
    }
#endif
    return received;
}

int kvs_socket_write_all(KvsSocket socket, const void *buffer, size_t length,
                         KvsError *err)
{
    const char *bytes = (const char *)buffer;
    size_t sent = 0;

    while (sent < length) {
        size_t remaining = length - sent;
        int chunk = remaining > (size_t)INT_MAX ? INT_MAX : (int)remaining;
        int written;
#ifdef _WIN32
        written = send((SOCKET)socket.handle, bytes + sent, chunk, 0);
        if (written == SOCKET_ERROR) {
            char message[256];
            socket_error_text(WSAGetLastError(), message, sizeof(message));
            kvs_error_set(err, KVS_ERR_IO,
                          "Could not write to the socket: %s", message);
            return -1;
        }
#else
#ifdef MSG_NOSIGNAL
        written = (int)send((int)socket.handle, bytes + sent, (size_t)chunk,
                            MSG_NOSIGNAL);
#else
        written = (int)send((int)socket.handle, bytes + sent, (size_t)chunk, 0);
#endif
        if (written < 0) {
            kvs_error_set(err, KVS_ERR_IO,
                          "Could not write to the socket: %s",
                          strerror(errno));
            return -1;
        }
#endif
        if (written == 0) {
            kvs_error_set(err, KVS_ERR_IO,
                          "The client closed the connection.");
            return -1;
        }
        sent += (size_t)written;
    }
    return 0;
}

void kvs_socket_close(KvsSocket socket)
{
    if (socket.handle != KVS_SOCKET_INVALID) {
        socket_close_native(socket.handle);
    }
}

int kvs_socket_set_timeout(KvsSocket socket, int seconds)
{
#ifdef _WIN32
    DWORD timeout = (DWORD)seconds * 1000;
    if (setsockopt((SOCKET)socket.handle, SOL_SOCKET, SO_RCVTIMEO,
                   (const char *)&timeout, sizeof(timeout)) != 0) {
        return -1;
    }
    if (setsockopt((SOCKET)socket.handle, SOL_SOCKET, SO_SNDTIMEO,
                   (const char *)&timeout, sizeof(timeout)) != 0) {
        return -1;
    }
#else
    struct timeval timeout;
    timeout.tv_sec = seconds;
    timeout.tv_usec = 0;
    if (setsockopt((int)socket.handle, SOL_SOCKET, SO_RCVTIMEO, &timeout,
                   sizeof(timeout)) != 0) {
        return -1;
    }
    if (setsockopt((int)socket.handle, SOL_SOCKET, SO_SNDTIMEO, &timeout,
                   sizeof(timeout)) != 0) {
        return -1;
    }
#endif
    return 0;
}

int kvs_socket_wait_readable(KvsSocket socket, int timeout_ms)
{
    fd_set readable;
    struct timeval timeout;
    int result;

    FD_ZERO(&readable);
#ifdef _WIN32
    FD_SET((SOCKET)socket.handle, &readable);
#else
    FD_SET((int)socket.handle, &readable);
#endif
    timeout.tv_sec = timeout_ms / 1000;
    timeout.tv_usec = (timeout_ms % 1000) * 1000;

#ifdef _WIN32
    result = select(0, &readable, NULL, NULL, &timeout);
    if (result == SOCKET_ERROR) {
        return -1;
    }
#else
    result = select((int)socket.handle + 1, &readable, NULL, NULL, &timeout);
    if (result < 0) {
        return -1;
    }
#endif
    return result > 0 ? 1 : 0;
}

/* ------------------------------------------------------------------------- */
/* Files and directories                                                     */
/* ------------------------------------------------------------------------- */

#ifdef _WIN32
static void file_error_text(DWORD code, char *buffer, size_t size)
{
    DWORD flags = FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    DWORD written = FormatMessageA(flags, NULL, code, 0, buffer, (DWORD)size,
                                   NULL);
    if (written == 0) {
        snprintf(buffer, size, "Windows error %lu", (unsigned long)code);
        return;
    }
    while (written > 0 &&
           (buffer[written - 1] == '\r' || buffer[written - 1] == '\n' ||
            buffer[written - 1] == ' ')) {
        buffer[--written] = '\0';
    }
}
#endif

static int make_one_directory(const char *path)
{
#ifdef _WIN32
    if (_mkdir(path) == 0) {
        return 0;
    }
#else
    if (mkdir(path, 0777) == 0) {
        return 0;
    }
#endif
    return errno == EEXIST ? 0 : -1;
}

int kvs_platform_mkdir_p(const char *path, KvsError *err)
{
    char buffer[KVS_PATH_MAX];
    size_t length;
    size_t index;

    if (path == NULL || path[0] == '\0') {
        kvs_error_set(err, KVS_ERR_IO, "Directory path is empty.");
        return -1;
    }
    length = strlen(path);
    if (length >= sizeof(buffer)) {
        kvs_error_set(err, KVS_ERR_IO, "Directory path is too long.");
        return -1;
    }
    memcpy(buffer, path, length + 1);

    for (index = 1; index < length; index++) {
        if (buffer[index] == '/' || buffer[index] == '\\') {
            char saved = buffer[index];
            buffer[index] = '\0';
            if (strlen(buffer) > 2 || buffer[1] != ':') {
                if (make_one_directory(buffer) != 0) {
                    kvs_error_set(err, KVS_ERR_IO,
                                  "Could not create directory '%s': %s",
                                  buffer, strerror(errno));
                    return -1;
                }
            }
            buffer[index] = saved;
        }
    }

    if (make_one_directory(buffer) != 0) {
        kvs_error_set(err, KVS_ERR_IO, "Could not create directory '%s': %s",
                      buffer, strerror(errno));
        return -1;
    }
    return 0;
}

char *kvs_platform_abspath(const char *path, KvsError *err)
{
#ifdef _WIN32
    DWORD needed = GetFullPathNameA(path, 0, NULL, NULL);
    char *resolved;

    if (needed == 0) {
        char message[256];
        file_error_text(GetLastError(), message, sizeof(message));
        kvs_error_set(err, KVS_ERR_IO, "Could not resolve path '%s': %s",
                      path, message);
        return NULL;
    }
    resolved = (char *)malloc((size_t)needed + 1);
    if (resolved == NULL) {
        kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
        return NULL;
    }
    if (GetFullPathNameA(path, needed + 1, resolved, NULL) == 0) {
        char message[256];
        file_error_text(GetLastError(), message, sizeof(message));
        kvs_error_set(err, KVS_ERR_IO, "Could not resolve path '%s': %s",
                      path, message);
        free(resolved);
        return NULL;
    }
    return resolved;
#else
    char *resolved = realpath(path, NULL);
    if (resolved == NULL) {
        kvs_error_set(err, KVS_ERR_IO, "Could not resolve path '%s': %s",
                      path, strerror(errno));
    }
    return resolved;
#endif
}

int kvs_platform_file_exists(const char *path)
{
#ifdef _WIN32
    return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
#else
    struct stat information;
    return stat(path, &information) == 0;
#endif
}

int kvs_platform_is_regular_file(const char *path)
{
#ifdef _WIN32
    DWORD attributes = GetFileAttributesA(path);
    return attributes != INVALID_FILE_ATTRIBUTES &&
           (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
#else
    struct stat information;
    return stat(path, &information) == 0 && S_ISREG(information.st_mode);
#endif
}

int kvs_platform_file_size(const char *path, uint64_t *size, KvsError *err)
{
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &data)) {
        char message[256];
        file_error_text(GetLastError(), message, sizeof(message));
        kvs_error_set(err, KVS_ERR_IO, "Could not stat '%s': %s", path,
                      message);
        return -1;
    }
    *size = ((uint64_t)data.nFileSizeHigh << 32) | data.nFileSizeLow;
#else
    struct stat information;
    if (stat(path, &information) != 0) {
        kvs_error_set(err, KVS_ERR_IO, "Could not stat '%s': %s", path,
                      strerror(errno));
        return -1;
    }
    *size = (uint64_t)information.st_size;
#endif
    return 0;
}

int kvs_platform_file_mtime_us(const char *path, int64_t *timestamp_us,
                               KvsError *err)
{
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA data;
    uint64_t ticks;
    uint64_t unix_ticks;

    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &data)) {
        char message[256];
        file_error_text(GetLastError(), message, sizeof(message));
        kvs_error_set(err, KVS_ERR_IO, "Could not stat '%s': %s", path,
                      message);
        return -1;
    }
    ticks = ((uint64_t)data.ftLastWriteTime.dwHighDateTime << 32) |
            data.ftLastWriteTime.dwLowDateTime;
    unix_ticks = ticks - 116444736000000000ULL;
    *timestamp_us = (int64_t)(unix_ticks / 10);
#else
    struct stat information;
    if (stat(path, &information) != 0) {
        kvs_error_set(err, KVS_ERR_IO, "Could not stat '%s': %s", path,
                      strerror(errno));
        return -1;
    }
#if defined(__APPLE__)
    *timestamp_us = (int64_t)information.st_mtimespec.tv_sec * 1000000 +
                    information.st_mtimespec.tv_nsec / 1000;
#elif defined(_POSIX_C_SOURCE) && _POSIX_C_SOURCE >= 200809L
    *timestamp_us = (int64_t)information.st_mtim.tv_sec * 1000000 +
                    information.st_mtim.tv_nsec / 1000;
#else
    *timestamp_us = (int64_t)information.st_mtime * 1000000;
#endif
#endif
    return 0;
}

int kvs_platform_read_file(const char *path, unsigned char **data,
                           size_t *length, KvsError *err)
{
    FILE *file;
    long size;
    unsigned char *buffer;

    if (getenv("KVS_FAIL_READ") != NULL) {
        kvs_error_set(err, KVS_ERR_IO, "Could not read snapshot: simulated read failure.");
        return -1;
    }

    file = fopen(path, "rb");
    if (file == NULL) {
        if (errno == ENOENT) {
            kvs_error_set(err, KVS_ERR_NOT_FOUND, "Snapshot not found: %s",
                          path);
        } else {
            kvs_error_set(err, KVS_ERR_IO, "Could not read snapshot: %s",
                          strerror(errno));
        }
        return -1;
    }

    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        kvs_error_set(err, KVS_ERR_IO, "Could not read snapshot: %s",
                      strerror(errno));
        return -1;
    }
    size = ftell(file);
    if (size < 0) {
        fclose(file);
        kvs_error_set(err, KVS_ERR_IO, "Could not read snapshot: %s",
                      strerror(errno));
        return -1;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        kvs_error_set(err, KVS_ERR_IO, "Could not read snapshot: %s",
                      strerror(errno));
        return -1;
    }

    buffer = (unsigned char *)malloc((size_t)size + 1);
    if (buffer == NULL) {
        fclose(file);
        kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
        return -1;
    }
    if (size > 0 && fread(buffer, 1, (size_t)size, file) != (size_t)size) {
        free(buffer);
        fclose(file);
        kvs_error_set(err, KVS_ERR_IO, "Could not read snapshot: %s",
                      strerror(errno));
        return -1;
    }
    fclose(file);

    *data = buffer;
    *length = (size_t)size;
    return 0;
}

static int fsync_file(FILE *file)
{
#ifdef _WIN32
    return _commit(_fileno(file));
#else
    return fsync(fileno(file));
#endif
}

int kvs_platform_fsync_dir(const char *directory, KvsError *err)
{
#ifdef _WIN32
    (void)directory;
    (void)err;
    return 0;
#else
    int flags = O_RDONLY;
    int descriptor;

#ifdef O_DIRECTORY
    flags |= O_DIRECTORY;
#endif
    descriptor = open(directory, flags);
    if (descriptor < 0) {
        kvs_error_set(err, KVS_ERR_IO, "Could not open directory '%s': %s",
                      directory, strerror(errno));
        return -1;
    }
    if (fsync(descriptor) != 0) {
        int saved = errno;
        close(descriptor);
        kvs_error_set(err, KVS_ERR_IO, "Could not fsync directory '%s': %s",
                      directory, strerror(saved));
        return -1;
    }
    close(descriptor);
    return 0;
#endif
}

int kvs_platform_write_atomic(const char *path, const unsigned char *data,
                              size_t length, KvsError *err)
{
    char temporary[KVS_PATH_MAX];
    FILE *file;
    int length_written;
    int result = -1;

    length_written = snprintf(temporary, sizeof(temporary), "%s.tmp", path);
    if (length_written < 0 || (size_t)length_written >= sizeof(temporary)) {
        kvs_error_set(err, KVS_ERR_WRITE, "Could not write snapshot: path is too long.");
        return -1;
    }

    file = fopen(temporary, "wb");
    if (file == NULL) {
        kvs_error_set(err, KVS_ERR_WRITE, "Could not write snapshot: %s",
                      strerror(errno));
        return -1;
    }

    if (getenv("KVS_FAIL_WRITE") != NULL) {
        fclose(file);
        remove(temporary);
        kvs_error_set(err, KVS_ERR_WRITE,
                      "Could not write snapshot: simulated write failure.");
        return -1;
    }

    if (length > 0 && fwrite(data, 1, length, file) != length) {
        kvs_error_set(err, KVS_ERR_WRITE, "Could not write snapshot: %s",
                      strerror(errno));
        goto cleanup;
    }
    if (fflush(file) != 0) {
        kvs_error_set(err, KVS_ERR_WRITE, "Could not write snapshot: %s",
                      strerror(errno));
        goto cleanup;
    }
    if (getenv("KVS_FAIL_FSYNC") != NULL) {
        kvs_error_set(err, KVS_ERR_WRITE,
                      "Could not write snapshot: simulated fsync failure.");
        goto cleanup;
    }
    if (fsync_file(file) != 0) {
        kvs_error_set(err, KVS_ERR_WRITE, "Could not write snapshot: %s",
                      strerror(errno));
        goto cleanup;
    }
    if (fclose(file) != 0) {
        file = NULL;
        kvs_error_set(err, KVS_ERR_WRITE, "Could not write snapshot: %s",
                      strerror(errno));
        remove(temporary);
        return -1;
    }
    file = NULL;

    if (getenv("KVS_FAIL_RENAME") != NULL) {
        remove(temporary);
        kvs_error_set(err, KVS_ERR_WRITE,
                      "Could not write snapshot: simulated rename failure.");
        return -1;
    }

#ifdef _WIN32
    if (!MoveFileExA(temporary, path,
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        char message[256];
        file_error_text(GetLastError(), message, sizeof(message));
        remove(temporary);
        kvs_error_set(err, KVS_ERR_WRITE, "Could not write snapshot: %s",
                      message);
        return -1;
    }
#else
    if (rename(temporary, path) != 0) {
        kvs_error_set(err, KVS_ERR_WRITE, "Could not write snapshot: %s",
                      strerror(errno));
        remove(temporary);
        return -1;
    }
#endif

    {
        char directory[KVS_PATH_MAX];
        const char *last_slash = strrchr(path, '/');
        const char *last_backslash = strrchr(path, '\\');
        const char *last_separator = last_slash;
        KvsError detail;

        if (last_backslash != NULL &&
            (last_separator == NULL || last_backslash > last_separator)) {
            last_separator = last_backslash;
        }
        if (last_separator == NULL) {
            snprintf(directory, sizeof(directory), ".");
        } else {
            size_t directory_length = (size_t)(last_separator - path);
            if (directory_length >= sizeof(directory)) {
                directory_length = sizeof(directory) - 1;
            }
            memcpy(directory, path, directory_length);
            directory[directory_length] = '\0';
            if (directory[0] == '\0') {
                snprintf(directory, sizeof(directory), "/");
            }
        }

        kvs_error_clear(&detail);
        if (kvs_platform_fsync_dir(directory, &detail) != 0) {
            kvs_error_set(err, KVS_ERR_WRITE, "Could not write snapshot: %s",
                          detail.message);
            return -1;
        }
    }

    result = 0;

cleanup:
    if (result != 0) {
        if (file != NULL) {
            fclose(file);
        }
        remove(temporary);
    }
    return result;
}

int kvs_platform_remove(const char *path)
{
    return remove(path);
}

static int dir_list_add(KvsDirList *list, const char *name, size_t *capacity,
                        KvsError *err)
{
    char **grown;
    char *copy;

    if (list->count == *capacity) {
        size_t next = *capacity == 0 ? 8 : *capacity * 2;
        grown = (char **)realloc(list->names, next * sizeof(char *));
        if (grown == NULL) {
            kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
            return -1;
        }
        list->names = grown;
        *capacity = next;
    }
    copy = kvs_strdup(name);
    if (copy == NULL) {
        kvs_error_set(err, KVS_ERR_NOMEM, "Out of memory.");
        return -1;
    }
    list->names[list->count++] = copy;
    return 0;
}

int kvs_platform_list_files(const char *directory, const char *suffix,
                            KvsDirList *list, KvsError *err)
{
    size_t capacity = 0;

    list->names = NULL;
    list->count = 0;

#ifdef _WIN32
    {
        char pattern[KVS_PATH_MAX];
        WIN32_FIND_DATAA data;
        HANDLE handle;
        int finished = 0;

        snprintf(pattern, sizeof(pattern), "%s\\*", directory);
        handle = FindFirstFileA(pattern, &data);
        if (handle == INVALID_HANDLE_VALUE) {
            DWORD error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND ||
                error == ERROR_PATH_NOT_FOUND) {
                return 0;
            }
            {
                char message[256];
                file_error_text(error, message, sizeof(message));
                kvs_error_set(err, KVS_ERR_IO,
                              "Could not list directory '%s': %s", directory,
                              message);
            }
            return -1;
        }
        while (!finished) {
            if (strcmp(data.cFileName, ".") != 0 &&
                strcmp(data.cFileName, "..") != 0 &&
                (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 &&
                kvs_ends_with(data.cFileName, suffix)) {
                if (dir_list_add(list, data.cFileName, &capacity, err) != 0) {
                    FindClose(handle);
                    kvs_dir_list_free(list);
                    return -1;
                }
            }
            if (!FindNextFileA(handle, &data)) {
                finished = 1;
            }
        }
        FindClose(handle);
    }
#else
    {
        DIR *handle = opendir(directory);
        struct dirent *entry;

        if (handle == NULL) {
            kvs_error_set(err, KVS_ERR_IO, "Could not list directory '%s': %s",
                          directory, strerror(errno));
            return -1;
        }
        while ((entry = readdir(handle)) != NULL) {
            char path[KVS_PATH_MAX];
            struct stat information;
            int written;

            if (strcmp(entry->d_name, ".") == 0 ||
                strcmp(entry->d_name, "..") == 0 ||
                !kvs_ends_with(entry->d_name, suffix)) {
                continue;
            }
            written = snprintf(path, sizeof(path), "%s/%s", directory,
                               entry->d_name);
            if (written < 0 || (size_t)written >= sizeof(path)) {
                continue;
            }
            if (stat(path, &information) != 0 || !S_ISREG(information.st_mode)) {
                continue;
            }
            if (dir_list_add(list, entry->d_name, &capacity, err) != 0) {
                closedir(handle);
                kvs_dir_list_free(list);
                return -1;
            }
        }
        closedir(handle);
    }
#endif
    return 0;
}

void kvs_dir_list_free(KvsDirList *list)
{
    size_t index;

    if (list == NULL) {
        return;
    }
    for (index = 0; index < list->count; index++) {
        free(list->names[index]);
    }
    free(list->names);
    list->names = NULL;
    list->count = 0;
}

/* ------------------------------------------------------------------------- */
/* Time and process helpers                                                  */
/* ------------------------------------------------------------------------- */

static int64_t floor_div(int64_t value, int64_t divisor)
{
    int64_t quotient = value / divisor;
    int64_t remainder = value % divisor;

    if (remainder != 0 && ((remainder < 0) != (divisor < 0))) {
        quotient--;
    }
    return quotient;
}

static int64_t floor_mod(int64_t value, int64_t divisor)
{
    return value - floor_div(value, divisor) * divisor;
}

static void civil_from_days(int64_t days, int *year, int *month, int *day)
{
    int64_t shifted = days + 719468;
    int64_t era = (shifted >= 0 ? shifted : shifted - 146096) / 146097;
    unsigned doe = (unsigned)(shifted - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int y = (int)(yoe + era * 400);
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned d = doy - (153 * mp + 2) / 5 + 1;
    unsigned m = mp < 10 ? mp + 3 : mp - 9;

    *year = y + (m <= 2);
    *month = (int)m;
    *day = (int)d;
}

static int64_t days_from_civil(int year, unsigned month, unsigned day)
{
    int y = year - (month <= 2);
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 +
                   day - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;

    return era * 146097 + (int64_t)doe - 719468;
}

int64_t kvs_platform_now_us(void)
{
#ifdef _WIN32
    FILETIME file_time;
    uint64_t ticks;
    GetSystemTimeAsFileTime(&file_time);
    ticks = ((uint64_t)file_time.dwHighDateTime << 32) |
            file_time.dwLowDateTime;
    return (int64_t)(ticks / 10 - 11644473600000000ULL);
#else
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    return (int64_t)now.tv_sec * 1000000 + now.tv_nsec / 1000;
#endif
}

int64_t kvs_platform_make_utc_us(int year, int month, int day,
                                 int hour, int minute, int second,
                                 int microsecond)
{
    int64_t days;
    int64_t seconds;

    if (month < 1 || month > 12 || day < 1 || day > 31 ||
        hour < 0 || hour > 23 || minute < 0 || minute > 59 ||
        second < 0 || second > 60 || microsecond < 0 ||
        microsecond > 999999) {
        return INT64_MIN;
    }
    days = days_from_civil(year, (unsigned)month, (unsigned)day);
    seconds = days * 86400 + hour * 3600 + minute * 60 + second;
    return seconds * 1000000 + microsecond;
}

void kvs_platform_format_iso8601(int64_t timestamp_us, char *buffer,
                                 size_t size)
{
    int64_t seconds = timestamp_us / 1000000;
    int64_t micros = timestamp_us % 1000000;
    int64_t days;
    int64_t second_of_day;
    int year;
    int month;
    int day;
    int hour;
    int minute;
    int second;

    if (micros < 0) {
        micros += 1000000;
        seconds--;
    }
    days = floor_div(seconds, 86400);
    second_of_day = floor_mod(seconds, 86400);
    civil_from_days(days, &year, &month, &day);
    hour = (int)(second_of_day / 3600);
    minute = (int)((second_of_day % 3600) / 60);
    second = (int)(second_of_day % 60);

    snprintf(buffer, size, "%04d-%02d-%02dT%02d:%02d:%02d.%06d+00:00",
             year, month, day, hour, minute, second, (int)micros);
}

void kvs_platform_format_stamp(int64_t timestamp_us, char *buffer, size_t size)
{
    int64_t seconds = timestamp_us / 1000000;
    int64_t micros = timestamp_us % 1000000;
    int64_t days;
    int64_t second_of_day;
    int year;
    int month;
    int day;
    int hour;
    int minute;
    int second;

    if (micros < 0) {
        micros += 1000000;
        seconds--;
    }
    days = floor_div(seconds, 86400);
    second_of_day = floor_mod(seconds, 86400);
    civil_from_days(days, &year, &month, &day);
    hour = (int)(second_of_day / 3600);
    minute = (int)((second_of_day % 3600) / 60);
    second = (int)(second_of_day % 60);

    snprintf(buffer, size, "%04d%02d%02d-%02d%02d%02d-%06d",
             year, month, day, hour, minute, second, (int)micros);
}

const char *kvs_platform_temp_dir(void)
{
#ifdef _WIN32
    const char *value = getenv("TEMP");
    if (value == NULL || value[0] == '\0') {
        value = getenv("TMP");
    }
    return value != NULL && value[0] != '\0' ? value : ".";
#else
    const char *value = getenv("TMPDIR");
    return value != NULL && value[0] != '\0' ? value : "/tmp";
#endif
}

int kvs_platform_pid(void)
{
#ifdef _WIN32
    return _getpid();
#else
    return (int)getpid();
#endif
}

void kvs_platform_sleep_ms(int milliseconds)
{
#ifdef _WIN32
    Sleep((DWORD)milliseconds);
#else
    struct timespec delay;
    delay.tv_sec = milliseconds / 1000;
    delay.tv_nsec = (long)(milliseconds % 1000) * 1000000L;
    nanosleep(&delay, NULL);
#endif
}

void kvs_platform_init_console(void)
{
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
}

int kvs_platform_open_url(const char *url)
{
#ifdef _WIN32
    HINSTANCE result = ShellExecuteA(NULL, "open", url, NULL, NULL,
                                     SW_SHOWNORMAL);
    return (intptr_t)result > 32;
#else
    char command[1024];
#if defined(__APPLE__)
    int written = snprintf(command, sizeof(command),
                           "open '%s' >/dev/null 2>&1 &", url);
#else
    int written = snprintf(command, sizeof(command),
                           "xdg-open '%s' >/dev/null 2>&1 &", url);
#endif
    if (written < 0 || (size_t)written >= sizeof(command)) {
        return 0;
    }
    return system(command) == 0;
#endif
}

/* ------------------------------------------------------------------------- */
/* Signals                                                                   */
/* ------------------------------------------------------------------------- */

static void handle_stop_signal(int signal_number)
{
    (void)signal_number;
    g_stop_requested = 1;
}

void kvs_platform_install_signal_handlers(void)
{
    signal(SIGINT, handle_stop_signal);
#ifdef SIGTERM
    signal(SIGTERM, handle_stop_signal);
#endif
#ifdef SIGBREAK
    signal(SIGBREAK, handle_stop_signal);
#endif
#ifndef _WIN32
    signal(SIGPIPE, SIG_IGN);
#endif
}

void kvs_platform_request_stop(void)
{
    g_stop_requested = 1;
}

int kvs_platform_stop_requested(void)
{
    return g_stop_requested != 0;
}
