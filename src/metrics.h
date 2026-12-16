/*
 * metrics.h - turn raw source readings into a sysmon_snapshot.
 *
 * Nothing here knows about /proc, sockets or files. It only uses the
 * sysmon_source interface, so it runs unchanged on any platform that
 * provides a source.
 */
#ifndef SYSMON_METRICS_H
#define SYSMON_METRICS_H

#include <stdbool.h>
#include <stdint.h>

#include "sysmon.h"

/*
 * CPU usage between two samples, as a percentage 0..100.
 * Returns false (and leaves *out untouched) if no time has passed or the
 * counters went backwards (which happens if a counter wraps, or after a
 * CPU is hot-unplugged).
 */
bool sysmon_cpu_percent(const sysmon_cpu_times *prev,
                        const sysmon_cpu_times *curr, double *out);

/* Used memory as a percentage of total, 0..100. 0 if total is 0. */
double sysmon_mem_used_percent(const sysmon_mem_info *mem);

/*
 * Sampler state. CPU usage needs the previous sample, so the sampler
 * remembers it between calls.
 */
typedef struct {
    const sysmon_source *src;
    sysmon_cpu_times prev_cpu;
    bool have_prev;
} sysmon_sampler;

void sysmon_sampler_init(sysmon_sampler *s, const sysmon_source *src);

/*
 * Take one reading. `now` is the timestamp to stamp it with (passed in
 * rather than read from the clock so tests are deterministic).
 * Returns 0 or the first negative errno reported by the source.
 */
int sysmon_sample(sysmon_sampler *s, int64_t now, sysmon_snapshot *out);

#endif /* SYSMON_METRICS_H */
