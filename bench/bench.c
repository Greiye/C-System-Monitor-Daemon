/*
 * bench.c - micro-benchmarks for the hot path of one sample.
 *
 * Every interval sysmond does exactly this: read four /proc files, parse
 * them, compute CPU %, and format one line. This program times each step
 * in a tight loop so a change that makes the daemon heavier shows up as a
 * number, not a feeling.
 *
 *   ./build/sysmon_bench [ITERATIONS] [PROC_ROOT]
 *
 * Output is one line per case: mean nanoseconds per call and calls per
 * second. Timing uses CLOCK_MONOTONIC (not wall time, which can jump).
 * Results are only comparable on the same machine; see README "Benchmarks"
 * and bench/overhead.sh for the whole-daemon cost.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "format.h"
#include "metrics.h"
#include "parse.h"
#include "proc_source.h"

/* Typical kernel output, the same shape as tests/fixtures/proc. */
static const char k_stat[] = "cpu  4705 356 584 3699176 23060 0 277 0 0 0\n"
                             "cpu0 1393 280 307 924862 5760 0 103 0 0 0\n";
static const char k_meminfo[] = "MemTotal:       16303428 kB\n"
                                "MemFree:         9101040 kB\n"
                                "MemAvailable:   12754712 kB\n"
                                "Buffers:          261116 kB\n";
static const char k_loadavg[] = "0.52 0.58 0.59 1/389 12345\n";
static const char k_uptime[] = "350735.47 234388.90\n";

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

/*
 * The compiler may delete a loop whose result is never used. Writing the
 * result through a volatile pointer keeps the work in the binary.
 */
static volatile int g_sink;

static void report(const char *name, uint64_t ns, unsigned long iters)
{
    double per = (double)ns / (double)iters;
    printf("%-26s %10.1f ns/op %14.0f ops/s\n", name, per, 1e9 / per);
}

#define BENCH(name, iters, expr)                                               \
    do {                                                                       \
        uint64_t t0_ = now_ns();                                               \
        for (unsigned long i_ = 0; i_ < (iters); i_++)                         \
            g_sink = (expr);                                                   \
        report((name), now_ns() - t0_, (iters));                               \
    } while (0)

int main(int argc, char **argv)
{
    unsigned long iters = 200000;
    const char *root = "/proc";

    if (argc > 1) {
        char *end = NULL;
        errno = 0;
        iters = strtoul(argv[1], &end, 10);
        if (errno != 0 || end == argv[1] || *end != '\0' || iters == 0) {
            fprintf(stderr, "usage: %s [ITERATIONS] [PROC_ROOT]\n", argv[0]);
            return 2;
        }
    }
    if (argc > 2)
        root = argv[2];

    sysmon_cpu_times cpu;
    sysmon_mem_info mem;
    sysmon_load_avg load;
    double up;

    printf("sysmon-c benchmarks, %lu iterations, source %s\n", iters, root);

    /* Pure parsing: no I/O, the cost of our own code. */
    BENCH("parse_stat", iters, sysmon_parse_stat(k_stat, &cpu));
    BENCH("parse_meminfo", iters, sysmon_parse_meminfo(k_meminfo, &mem));
    BENCH("parse_loadavg", iters, sysmon_parse_loadavg(k_loadavg, &load));
    BENCH("parse_uptime", iters, sysmon_parse_uptime(k_uptime, &up));

    /* Formatting one line into the daemon's 512-byte buffer. */
    sysmon_snapshot snap = {.timestamp = 1797447273,
                            .cpu_valid = true,
                            .cpu_percent = 12.5,
                            .mem = {16303428, 12754712},
                            .load = {0.52, 0.58, 0.59},
                            .uptime_s = 350735.47};
    char line[512];
    BENCH("format_text", iters,
          sysmon_format_snapshot(&snap, SYSMON_FMT_TEXT, line, sizeof(line)));
    BENCH("format_json", iters,
          sysmon_format_snapshot(&snap, SYSMON_FMT_JSON, line, sizeof(line)));

    /*
     * The real thing: one full sample (4x open/read/close plus parsing).
     * Fewer iterations, since each one makes ~12 system calls.
     */
    sysmon_source src;
    sysmon_proc_ctx ctx;
    if (sysmon_proc_source_init(&src, &ctx, root) != 0) {
        fprintf(stderr, "bad proc root %s\n", root);
        return 1;
    }
    sysmon_sampler sampler;
    sysmon_sampler_init(&sampler, &src);
    unsigned long sample_iters = iters / 10 ? iters / 10 : 1;
    BENCH("sample (4 files, parse)", sample_iters,
          sysmon_sample(&sampler, 0, &snap));
    BENCH(
        "sample + format_json", sample_iters,
        sysmon_sample(&sampler, 0, &snap) +
            sysmon_format_snapshot(&snap, SYSMON_FMT_JSON, line, sizeof(line)));
    return g_sink < -1000 ? 1 : 0; /* use the sink once more */
}
