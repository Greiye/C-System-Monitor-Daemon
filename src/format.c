/*
 * format.c - text and JSON rendering of a snapshot. See format.h.
 */
#include "format.h"

#include <errno.h>
#include <inttypes.h> /* PRId64 / PRIu64: portable printf for fixed-width ints */
#include <stdio.h>
#include <string.h>

#include "metrics.h"

int sysmon_format_from_string(const char *name, sysmon_format *out)
{
    if (strcmp(name, "text") == 0) {
        *out = SYSMON_FMT_TEXT;
        return 0;
    }
    if (strcmp(name, "json") == 0) {
        *out = SYSMON_FMT_JSON;
        return 0;
    }
    return -EINVAL;
}

int sysmon_format_snapshot(const sysmon_snapshot *snap, sysmon_format fmt,
                           char *buf, size_t bufsize)
{
    /*
     * The CPU field is the only one that can be "unknown". Render it into
     * a small scratch string first so the big format string below stays
     * readable. "na" in text, null in JSON.
     */
    char cpu[32];
    if (snap->cpu_valid)
        snprintf(cpu, sizeof(cpu), "%.2f", snap->cpu_percent);
    else
        snprintf(cpu, sizeof(cpu), "%s",
                 fmt == SYSMON_FMT_JSON ? "null" : "na");

    double mem_pct = sysmon_mem_used_percent(&snap->mem);
    int n;

    if (fmt == SYSMON_FMT_JSON) {
        n = snprintf(buf, bufsize,
                     "{\"ts\":%" PRId64 ",\"cpu_percent\":%s,"
                     "\"mem_total_kb\":%" PRIu64
                     ",\"mem_available_kb\":%" PRIu64 ","
                     "\"mem_used_percent\":%.2f,"
                     "\"load1\":%.2f,\"load5\":%.2f,\"load15\":%.2f,"
                     "\"uptime_s\":%.2f}\n",
                     snap->timestamp, cpu, snap->mem.total_kb,
                     snap->mem.available_kb, mem_pct, snap->load.load1,
                     snap->load.load5, snap->load.load15, snap->uptime_s);
    } else {
        n = snprintf(buf, bufsize,
                     "ts=%" PRId64 " cpu_percent=%s mem_total_kb=%" PRIu64
                     " mem_available_kb=%" PRIu64 " mem_used_percent=%.2f"
                     " load1=%.2f load5=%.2f load15=%.2f uptime_s=%.2f\n",
                     snap->timestamp, cpu, snap->mem.total_kb,
                     snap->mem.available_kb, mem_pct, snap->load.load1,
                     snap->load.load5, snap->load.load15, snap->uptime_s);
    }

    /*
     * snprintf() returns the length it WOULD have written. If that is >=
     * bufsize the output was truncated, which we report as an error
     * instead of sending a cut-off line to a client.
     */
    if (n < 0 || (size_t)n >= bufsize)
        return -ENOSPC;
    return n;
}
