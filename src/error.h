#ifndef KVS_ERROR_H
#define KVS_ERROR_H

#include <stddef.h>

/*
 * Every fallible function in the project reports failure through this small
 * structure.  The code tells the HTTP layer which status to use; the message
 * is written for a human reading the dashboard or the terminal.
 */
typedef enum {
    KVS_OK = 0,
    KVS_ERR_VALIDATION,
    KVS_ERR_NOT_FOUND,
    KVS_ERR_CORRUPT,
    KVS_ERR_WRITE,
    KVS_ERR_SNAPSHOT,
    KVS_ERR_IO,
    KVS_ERR_NOMEM,
    KVS_ERR_INTERNAL
} KvsErrorCode;

typedef struct {
    KvsErrorCode code;
    char message[512];
} KvsError;

void kvs_error_clear(KvsError *err);
void kvs_error_set(KvsError *err, KvsErrorCode code, const char *fmt, ...);

#endif /* KVS_ERROR_H */
