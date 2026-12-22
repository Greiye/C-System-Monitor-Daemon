/*
 * metrics.c - CPU percentage math and the sampler. See metrics.h.
 */
#include "metrics.h"

#include <string.h>

/*
 * a + b, or false if the sum does not fit in 64 bits. Real kernels are
 * nowhere near that (2^64 jiffies is billions of years), but the counters
 * come from text we parse, so a corrupt or hostile file must not wrap the
 * sum around and produce a believable but wrong percentage. Found by
 * tests/fuzz_parse.c.
 */
static bool add_u64(uint64_t a, uint64_t b, uint64_t *out)
{
    if (b > UINT64_MAX - a)
        return false;
    *out = a + b;
    return true;
}

/* Everything the CPU did, busy or not. False on overflow. */
static bool cpu_total(const sysmon_cpu_times *t, uint64_t *out)
{
    const uint64_t parts[] = {t->user,   t->nice, t->system,  t->idle,
                              t->iowait, t->irq,  t->softirq, t->steal};
    uint64_t sum = 0;
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++)
        if (!add_u64(sum, parts[i], &sum))
            return false;
    *out = sum;
    return true;
}

/* Time the CPU spent not running anything. iowait counts as idle: the
 * CPU was free, it was just waiting on a disk. False on overflow. */
static bool cpu_idle(const sysmon_cpu_times *t, uint64_t *out)
{
    return add_u64(t->idle, t->iowait, out);
}

bool sysmon_cpu_percent(const sysmon_cpu_times *prev,
                        const sysmon_cpu_times *curr, double *out)
{
    uint64_t prev_total, curr_total, prev_idle, curr_idle;
    if (!cpu_total(prev, &prev_total) || !cpu_total(curr, &curr_total) ||
        !cpu_idle(prev, &prev_idle) || !cpu_idle(curr, &curr_idle))
        return false;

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
    double pct = 100.0 * (double)(d_total - d_idle) / (double)d_total;
    /*
     * Above 2^53 a double cannot hold every integer, so the two casts can
     * round in different directions and give 100.00000000000001. Clamp so
     * callers can rely on 0..100. Also found by the fuzzer.
     */
    if (pct > 100.0)
        pct = 100.0;
    *out = pct;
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
