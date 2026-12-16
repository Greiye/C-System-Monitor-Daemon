/*
 * proc_source.c - sysmon_source implementation that reads Linux /proc.
 *
 * Each read_* callback does two things:
 *   1. read a /proc file into a stack buffer (the only I/O), then
 *   2. hand the text to the pure parser in parse.c.
 */
#include "proc_source.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "parse.h"

/*
 * Big enough for /proc/meminfo (~1.5 KiB) and for the first line of
 * /proc/stat. /proc/stat as a whole can be much larger on many-core
 * machines (one line per core plus a long "intr" line), but we only need
 * its first line, so a truncated read is fine.
 */
enum { PROC_BUF_SIZE = 8192 };

int sysmon_proc_read_file(const sysmon_proc_ctx *ctx, const char *name,
                          char *buf, size_t bufsize)
{
    char path[PATH_MAX];

    if (bufsize == 0)
        return -EINVAL;

    int n = snprintf(path, sizeof(path), "%s/%s", ctx->root, name);
    if (n < 0 || (size_t)n >= sizeof(path))
        return -ENAMETOOLONG;

    /* O_CLOEXEC: never leak this descriptor into a child process. */
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -errno;

    /*
     * /proc files report st_size == 0, so we cannot ask how big they are.
     * Keep calling read() until EOF (0) or until the buffer is full.
     * read() may return fewer bytes than asked ("short read") and may be
     * interrupted by a signal (EINTR); both are normal and handled here.
     */
    size_t used = 0;
    while (used < bufsize - 1) {
        ssize_t r = read(fd, buf + used, bufsize - 1 - used);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            int err = errno;
            close(fd);
            return -err;
        }
        if (r == 0)
            break; /* EOF */
        used += (size_t)r;
    }
    buf[used] = '\0';
    close(fd);
    return (int)used;
}

/* The four callbacks below are what the sysmon_source vtable points to. */

static int proc_read_cpu(void *vctx, sysmon_cpu_times *out)
{
    char buf[PROC_BUF_SIZE];
    int rc = sysmon_proc_read_file(vctx, "stat", buf, sizeof(buf));
    return rc < 0 ? rc : sysmon_parse_stat(buf, out);
}

static int proc_read_mem(void *vctx, sysmon_mem_info *out)
{
    char buf[PROC_BUF_SIZE];
    int rc = sysmon_proc_read_file(vctx, "meminfo", buf, sizeof(buf));
    return rc < 0 ? rc : sysmon_parse_meminfo(buf, out);
}

static int proc_read_load(void *vctx, sysmon_load_avg *out)
{
    char buf[256];
    int rc = sysmon_proc_read_file(vctx, "loadavg", buf, sizeof(buf));
    return rc < 0 ? rc : sysmon_parse_loadavg(buf, out);
}

static int proc_read_uptime(void *vctx, double *out_seconds)
{
    char buf[256];
    int rc = sysmon_proc_read_file(vctx, "uptime", buf, sizeof(buf));
    return rc < 0 ? rc : sysmon_parse_uptime(buf, out_seconds);
}

int sysmon_proc_source_init(sysmon_source *src, sysmon_proc_ctx *ctx,
                            const char *root)
{
    size_t len = strlen(root);
    if (len >= sizeof(ctx->root))
        return -ENAMETOOLONG;
    memcpy(ctx->root, root, len + 1);

    src->ctx = ctx;
    src->read_cpu = proc_read_cpu;
    src->read_mem = proc_read_mem;
    src->read_load = proc_read_load;
    src->read_uptime = proc_read_uptime;
    return 0;
}
