/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_OCCTL_H
#define LANSYRA_OCCTL_H
#include "system.h"
typedef bool (*RowConsumer)(J *,void *);
typedef struct {
    enum { ARRAY_START, ARRAY_FIRST, ARRAY_ROW, ARRAY_COMMA, ARRAY_NEXT, ARRAY_DONE } state;
    unsigned depth;
    size_t count,limit;
    bool quoted,escaped,failed;
    Text row;
    RowConsumer consume;
    void *context;
} RowStream;
bool rows_write(const char *,size_t,void *);
bool rows_finish(RowStream *);
void rows_free(RowStream *);
J *occtl_online(void);
bool occtl_supports_terminate(void);
int occtl_terminate_user(const char *name);
bool occtl_disconnect(const char *id,Error *);
bool occtl_absent(const char *name);
#endif
