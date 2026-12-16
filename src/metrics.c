/*
 * metrics.c - CPU percentage math and the sampler. See metrics.h.
 */
#include "metrics.h"

#include <string.h>

/* Everything the CPU did, busy or not. */
static uint64_t cpu_total(const sysmon_cpu_times *t)
{
    return t->user + t->nice + t->system + t->idle + t->iowait + t->irq +
           t->softirq + t->steal;
}

/* Time the CPU spent not running anything. iowait counts as idle: the
 * CPU was free, it was just waiting on a disk. */
static uint64_t cpu_idle(const sysmon_cpu_times *t)
{
    return t->idle + t->iowait;
}

bool sysmon_cpu_percent(const sysmon_cpu_times *prev,
                        const sysmon_cpu_times *curr, double *out)
{
    uint64_t prev_total = cpu_total(prev);
    uint64_t curr_total = cpu_total(curr);
    uint64_t prev_idle = cpu_idle(prev);
    uint64_t curr_idle = cpu_idle(curr);

    /*
     * Counters are unsigned. If they went backwards, subtracting would
     * wrap around to a huge number, so check before subtracting.
     */
    if (curr_total <= prev_total || curr_idle < prev_idle)
        return false;

    uint64_t d_total = curr_total - prev_total;
    uint64_t d_idle = curr_idle - prev_idle;
    if (d_idle > d_total)
        return false; /* inconsistent sample, refuse to guess */

    /*
     * usage = busy time / all time over the interval.
     * Example: over one second on 4 cores the kernel adds ~400 jiffies to
     * the total. If 300 of those were idle, usage is 100/400 = 25 %.
     */
    *out = 100.0 * (double)(d_total - d_idle) / (double)d_total;
    return true;
}

double sysmon_mem_used_percent(const sysmon_mem_info *mem)
{
    if (mem->total_kb == 0)
        return 0.0;
    uint64_t used = mem->total_kb - mem->available_kb;
    return 100.0 * (double)used / (double)mem->total_kb;
}

void sysmon_sampler_init(sysmon_sampler *s, const sysmon_source *src)
{
    memset(s, 0, sizeof(*s));
    s->src = src;
}

int sysmon_sample(sysmon_sampler *s, int64_t now, sysmon_snapshot *out)
{
    const sysmon_source *src = s->src;
    sysmon_snapshot snap;
    sysmon_cpu_times cpu;
    int rc;

    memset(&snap, 0, sizeof(snap));
    snap.timestamp = now;

    /*
     * Read everything into locals first and only publish to *out at the
     * end, so a failed read never leaves a half-updated snapshot behind.
     */
    if ((rc = src->read_cpu(src->ctx, &cpu)) != 0)
        return rc;
    if ((rc = src->read_mem(src->ctx, &snap.mem)) != 0)
        return rc;
    if ((rc = src->read_load(src->ctx, &snap.load)) != 0)
        return rc;
    if ((rc = src->read_uptime(src->ctx, &snap.uptime_s)) != 0)
        return rc;

    if (s->have_prev)
        snap.cpu_valid =
            sysmon_cpu_percent(&s->prev_cpu, &cpu, &snap.cpu_percent);

    s->prev_cpu = cpu;
    s->have_prev = true;
    *out = snap;
    return 0;
}
