/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_ONLINE_H
#define LANSYRA_ONLINE_H
#include "occtl.h"
typedef J *(*OnlineQuery)(void *);
typedef uint64_t (*OnlineClock)(void *);
typedef struct {
    const char *root;
    OnlineQuery query;
    OnlineClock clock;
    void *context;
    unsigned ttl_seconds;
} OnlineCache;
typedef enum { ONLINE_SUMMARY, ONLINE_DETAILS } OnlineView;
J *online_cache_status(OnlineCache *,bool,bool,OnlineView,Error *);
bool online_cache_invalidate(OnlineCache *);
J *online_status(bool,bool,OnlineView,Error *);
void online_invalidate(void);
#endif
