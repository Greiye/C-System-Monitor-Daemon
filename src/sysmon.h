/*
 * sysmon.h - core data types and the "metric source" interface.
 *
 * This header is the seam of the whole project. Everything above it
 * (CPU math, formatting, the socket server, the main loop) only talks to
 * a `sysmon_source`, never to /proc directly. On Linux the source reads
 * /proc files (see proc_source.c). On a microcontroller such as an ESP32
 * a different source would read sensors or FreeRTOS counters instead, and
 * nothing above this line would need to change.
 *
 * Error convention used everywhere in this project:
 *   return 0 on success, a negative errno value (e.g. -ENOENT) on failure.
 * This mirrors the Linux kernel style and lets callers print the reason
 * with strerror(-rc).
 */
#ifndef SYSMON_H
#define SYSMON_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Cumulative CPU time counters, in "jiffies" (USER_HZ ticks, usually
 * 1/100 s), exactly as the kernel reports them on the first line of
 * /proc/stat. They only ever grow, so a single sample is meaningless on
 * its own: CPU usage is computed from the difference of two samples.
 */
typedef struct {
    uint64_t user;    /* normal processes in user mode            */
    uint64_t nice;    /* niced (low priority) processes, user mode */
    uint64_t system;  /* kernel mode                               */
    uint64_t idle;    /* doing nothing                             */
    uint64_t iowait;  /* idle while waiting for disk I/O           */
    uint64_t irq;     /* servicing hardware interrupts             */
    uint64_t softirq; /* servicing software interrupts             */
    uint64_t steal;   /* time stolen by the hypervisor (VMs)       */
} sysmon_cpu_times;

/* Memory figures in kibibytes, as /proc/meminfo reports them. */
typedef struct {
    uint64_t total_kb;     /* MemTotal: physical RAM usable by the kernel */
    uint64_t available_kb; /* MemAvailable: what new programs could get   */
} sysmon_mem_info;

/* Run-queue load averages over 1, 5 and 15 minutes (/proc/loadavg). */
typedef struct {
    double load1;
    double load5;
    double load15;
} sysmon_load_avg;

/*
 * One complete reading, ready to be logged or served to a client.
 * cpu_valid is false on the very first tick, because CPU usage needs two
 * samples (see metrics.c).
 */
typedef struct {
    int64_t timestamp;  /* seconds since the Unix epoch          */
    bool cpu_valid;     /* false until we have two CPU samples   */
    double cpu_percent; /* 0.0 .. 100.0, only if cpu_valid      */
    sysmon_mem_info mem;
    sysmon_load_avg load;
    double uptime_s; /* seconds since boot                    */
} sysmon_snapshot;

/*
 * The metric source interface: a small "vtable" of function pointers plus
 * an opaque context pointer. This is how C does polymorphism. A caller
 * holds a `const sysmon_source *` and never knows which implementation
 * sits behind it, which is what makes the code testable (tests can plug
 * in fake sources) and portable (an ESP32 can plug in a sensor source).
 */
typedef struct sysmon_source {
    void *ctx; /* implementation-private state, passed back to each call */
    int (*read_cpu)(void *ctx, sysmon_cpu_times *out);
    int (*read_mem)(void *ctx, sysmon_mem_info *out);
    int (*read_load)(void *ctx, sysmon_load_avg *out);
    int (*read_uptime)(void *ctx, double *out_seconds);
} sysmon_source;

#endif /* SYSMON_H */
