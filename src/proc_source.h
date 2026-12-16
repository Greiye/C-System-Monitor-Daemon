/*
 * proc_source.h - the Linux implementation of sysmon_source, backed by
 * the /proc pseudo-filesystem.
 *
 * The root directory is configurable so tests (and the --proc-root flag)
 * can point it at a folder of fixture files instead of the real /proc.
 */
#ifndef SYSMON_PROC_SOURCE_H
#define SYSMON_PROC_SOURCE_H

#include <limits.h>
#include <stddef.h>

#include "sysmon.h"

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

typedef struct {
    char root[PATH_MAX]; /* e.g. "/proc" or "tests/fixtures/proc" */
} sysmon_proc_ctx;

/*
 * Fill `src` so that it reads from `root`. `ctx` is caller-owned storage
 * (no malloc here, which keeps the code friendly to embedded targets).
 * Returns -ENAMETOOLONG if `root` does not fit.
 */
int sysmon_proc_source_init(sysmon_source *src, sysmon_proc_ctx *ctx,
                            const char *root);

/*
 * Read a small file under root into buf (NUL-terminated).
 * Exposed for tests. Returns bytes read, or a negative errno.
 */
int sysmon_proc_read_file(const sysmon_proc_ctx *ctx, const char *name,
                          char *buf, size_t bufsize);

#endif /* SYSMON_PROC_SOURCE_H */
