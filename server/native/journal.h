/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_JOURNAL_H
#define LANSYRA_JOURNAL_H
#include "system.h"
/* Resolver only accepts application-owned logical names, never paths from JSON. */
typedef char *(*JournalResolve)(const char *name,void *context);
typedef struct { const char *root; JournalResolve resolve; void *context; J *state; } Journal;
bool journal_pending(Journal *,bool *,Error *);
bool journal_begin(Journal *,bool,Error *);
bool journal_mark(Journal *,const char *,const char *,Error *);
bool journal_replace(Journal *,const char *,const File *,const File *,Error *);
/* Returns the durable state. Caller restores services before journal_finish(). */
bool journal_restore(Journal *,bool,Error *);
bool journal_finish(Journal *,Error *);
void journal_close(Journal *);
#endif
