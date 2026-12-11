/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_BASE_H
#define LANSYRA_BASE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { const char *code; } Error;
typedef struct { char *data; size_t length, capacity; } Text;
static inline bool fail(Error *error,const char *code) {
    if(error && !error->code) error->code=code;
    return false;
}
#endif
