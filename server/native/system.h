/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_SYSTEM_H
#define LANSYRA_SYSTEM_H
#include "policy.h"
#include <sys/types.h>

#define FILE_LIMIT ((size_t)262144)
#define COMMAND_LIMIT ((size_t)131072)
typedef struct { char *data; size_t length; bool exists; } File;
/* Absent files succeed with exists=false; other read errors always fail. */
bool file_read(const char *path, size_t limit, File *out, Error *error);
bool file_equal(const File *a, const File *b);
void file_free(File *file);
bool file_write(const char *path, const void *data, size_t length, size_t limit, Error *error);
bool file_keep(const char *path, const void *data, size_t length, size_t limit, Error *error);
bool file_remove(const char *path, bool missing_ok, Error *error);
bool file_sync_parent(const char *path, Error *error);
bool private_directory(const char *path, Error *error);
bool random_bytes(void *data, size_t length, Error *error);
bool random_hex(char *out, size_t bytes, Error *error);
bool file_json_write(const char *path, J *value, size_t limit, Error *error);
J *file_json_read(const char *path, size_t limit, Error *error);
/* Record locks use one persistent inode. Never unlink a lock file. */
int lease_acquire(const char *path, unsigned attempts, unsigned delay_ms, Error *error);
void lease_release(int fd);
uint64_t monotonic_ms(void);
void delay_ms(unsigned ms);

typedef bool (*CommandConsumer)(const char *, size_t, void *);
typedef struct {
    unsigned timeout_ms;
    size_t limit;
    CommandConsumer consume;
    void *context;
} CommandOptions;
/* No shell or stdin. Captured output is owned and must never be logged if secret.
 * 124 deadline/output budget, 125 IO/consumer failure, 127 spawn/exec failure. */
int command_run(const char *const argv[], const CommandOptions *options, Text *output);
/* Isolate synchronous library calls whose connect/lookup paths have no timeout.
 * The callback runs in a forked child, writes its result to stdout, and exits. */
typedef int (*ProcessWorker)(void *);
int process_worker(ProcessWorker,void *,const CommandOptions *,Text *);
#endif
