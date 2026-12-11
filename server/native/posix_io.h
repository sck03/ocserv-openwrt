/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_POSIX_IO_H
#define LANSYRA_POSIX_IO_H
#include "base.h"
#include <sys/types.h>

#define FILE_LIMIT ((size_t)262144)
#define COMMAND_LIMIT ((size_t)131072)
typedef struct { char *data; size_t length; bool exists; } File;
/* Absent files succeed with exists=false; other read errors always fail. */
bool file_read(const char *,size_t,File *,Error *);
bool file_equal(const File *,const File *);
void file_free(File *);
bool file_write(const char *,const void *,size_t,size_t,Error *);
bool file_keep(const char *,const void *,size_t,size_t,Error *);
bool file_remove(const char *,bool,Error *);
bool file_sync_parent(const char *,Error *);
bool private_directory(const char *,Error *);
bool random_bytes(void *,size_t,Error *);
bool random_hex(char *,size_t,Error *);
/* Record locks use one persistent inode. Never unlink a lock file. */
int lease_acquire(const char *,unsigned,unsigned,Error *);
bool lease_owned_by(const char *,pid_t);
void lease_release(int);
uint64_t monotonic_ms(void);
void delay_ms(unsigned);

typedef bool (*CommandConsumer)(const char *,size_t,void *);
typedef struct {
    unsigned timeout_ms;
    size_t limit;
    CommandConsumer consume;
    void *context;
} CommandOptions;
/* No shell or stdin. Captured output is owned and may contain secrets.
 * 124 deadline/output budget, 125 IO/consumer failure, 127 spawn/exec failure. */
int command_run(const char *const [],const CommandOptions *,Text *);
/* Isolate synchronous library calls whose connect/lookup paths have no timeout. */
typedef int (*ProcessWorker)(void *);
int process_worker(ProcessWorker,void *,const CommandOptions *,Text *);
typedef enum { PROCD_RUNNING=0, PROCD_STOPPED=1, PROCD_UNKNOWN=2 } ProcdState;
typedef int (*ProcdCommand)(const char *const [],const CommandOptions *,Text *);
ProcdState procd_state(const char *name,ProcdCommand execute);
#endif
