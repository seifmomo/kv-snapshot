#include "error.h"

#include <stdarg.h>
#include <stdio.h>

void kvs_error_clear(KvsError *err)
{
    if (err == NULL) {
        return;
    }
    err->code = KVS_OK;
    err->message[0] = '\0';
}

void kvs_error_set(KvsError *err, KvsErrorCode code, const char *fmt, ...)
{
    va_list args;

    if (err == NULL) {
        return;
    }

    err->code = code;
    va_start(args, fmt);
    vsnprintf(err->message, sizeof(err->message), fmt, args);
    va_end(args);
    err->message[sizeof(err->message) - 1] = '\0';
}
