/*
 * parse.c - parsers for /proc text formats. See parse.h for the contract.
 *
 * Why strtoull()/strtod() and not sscanf()?
 *   sscanf("%llu") has undefined behaviour on overflow and cannot tell
 *   "no digits" from "0" cleanly. strtoull() reports where it stopped
 *   (endptr) and sets errno to ERANGE on overflow, so every number is
 *   checked. It is a little more code, but it is the robust habit to show.
 *
 * Note on locales: strtod() honours LC_NUMERIC. The daemon never calls
 * setlocale(), so it stays in the "C" locale where the decimal point is
 * '.', matching what the kernel writes.
 */
#include "parse.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

/*
 * Read one unsigned decimal number starting at *cursor, skipping leading
 * blanks. On success advance *cursor past the number and return 0.
 */
static int next_u64(const char **cursor, uint64_t *out)
{
    const char *p = *cursor;
    char *end = NULL;

    while (*p == ' ' || *p == '\t')
        p++;
    /* strtoull() accepts a leading '-' and silently wraps it; reject it. */
    if (*p < '0' || *p > '9')
        return -EINVAL;

    errno = 0;
    unsigned long long v = strtoull(p, &end, 10);
    if (errno == ERANGE || end == p)
        return -EINVAL;

    *out = (uint64_t)v;
    *cursor = end;
    return 0;
}

/* Same idea for a floating point number such as "0.52" or "3512.07". */
static int next_double(const char **cursor, double *out)
{
    const char *p = *cursor;
    char *end = NULL;

    while (*p == ' ' || *p == '\t')
        p++;
    if (*p < '0' || *p > '9')
        return -EINVAL;

    errno = 0;
    double v = strtod(p, &end);
    if (errno == ERANGE || end == p)
        return -EINVAL;

    *out = v;
    *cursor = end;
    return 0;
}

int sysmon_parse_stat(const char *text, sysmon_cpu_times *out)
{
    if (text == NULL || out == NULL)
        return -EINVAL;

    /*
     * The first line looks like:
     *   cpu  4705 356 584 3699176 23060 0 277 0 0 0
     * The trailing space after "cpu" matters: "cpu0", "cpu1"... are the
     * per-core lines, and we want the aggregate one.
     */
    if (strncmp(text, "cpu ", 4) != 0)
        return -EINVAL;

    const char *p = text + 4;
    uint64_t f[8];

    /*
     * The first four fields (user nice system idle) exist on every kernel
     * since 2.4. iowait, irq and softirq arrived in 2.6, steal in 2.6.11.
     * Treat missing trailing fields as zero so old or unusual kernels
     * still work, but require at least the first four.
     */
    size_t n = 0;
    for (; n < 8; n++) {
        if (next_u64(&p, &f[n]) != 0)
            break;
    }
    if (n < 4)
        return -EINVAL;
    for (size_t i = n; i < 8; i++)
        f[i] = 0;

    /*
     * We ignore the "guest" and "guest_nice" columns on purpose: the
     * kernel already counts guest time inside "user" and "nice", so
     * adding them again would double count.
     */
    out->user = f[0];
    out->nice = f[1];
    out->system = f[2];
    out->idle = f[3];
    out->iowait = f[4];
    out->irq = f[5];
    out->softirq = f[6];
    out->steal = f[7];
    return 0;
}

/*
 * Find "Key:" at the start of a line in a meminfo-style blob and parse
 * the number after it. Returns -ENOENT if the key is absent.
 */
static int meminfo_field(const char *text, const char *key, uint64_t *out)
{
    size_t klen = strlen(key);
    const char *line = text;

    while (line != NULL && *line != '\0') {
        /* Match only at the start of a line, and require the colon so that
         * "MemTotal" does not match a hypothetical "MemTotalFoo". */
        if (strncmp(line, key, klen) == 0 && line[klen] == ':') {
            const char *p = line + klen + 1;
            return next_u64(&p, out);
        }
        line = strchr(line, '\n');
        if (line != NULL)
            line++; /* step over the newline to the next line */
    }
    return -ENOENT;
}

int sysmon_parse_meminfo(const char *text, sysmon_mem_info *out)
{
    if (text == NULL || out == NULL)
        return -EINVAL;

    uint64_t total = 0;
    uint64_t avail = 0;

    if (meminfo_field(text, "MemTotal", &total) != 0)
        return -EINVAL;
    /* MemAvailable exists since Linux 3.14 (2014). It is the honest
     * "free memory" number because it counts reclaimable page cache. */
    if (meminfo_field(text, "MemAvailable", &avail) != 0)
        return -EINVAL;
    if (avail > total)
        return -EINVAL; /* impossible values mean we misparsed something */

    out->total_kb = total;
    out->available_kb = avail;
    return 0;
}

int sysmon_parse_loadavg(const char *text, sysmon_load_avg *out)
{
    if (text == NULL || out == NULL)
        return -EINVAL;

    /* Format: "0.52 0.58 0.59 1/389 12345" - we want the first three. */
    const char *p = text;
    sysmon_load_avg tmp;

    if (next_double(&p, &tmp.load1) != 0 || next_double(&p, &tmp.load5) != 0 ||
        next_double(&p, &tmp.load15) != 0)
        return -EINVAL;

    *out = tmp;
    return 0;
}

int sysmon_parse_uptime(const char *text, double *out_seconds)
{
    if (text == NULL || out_seconds == NULL)
        return -EINVAL;

    /* Format: "350735.47 234388.90" - uptime, then summed idle time. */
    const char *p = text;
    double up = 0.0;

    if (next_double(&p, &up) != 0)
        return -EINVAL;

    *out_seconds = up;
    return 0;
}
