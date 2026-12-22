/*
 * fuzz_parse.c - libFuzzer harness for the /proc parsers and the formatter.
 *
 * The parsers read text that the kernel writes, so in practice the input is
 * well formed. Fuzzing still pays off: it proves the parsers never read past
 * the end of a buffer or hit undefined behaviour on ANY input, which is the
 * property that matters when the same code reads files from a test fixture,
 * a container's fake /proc, or a sensor on a microcontroller.
 *
 * The first input byte picks the parser; the rest is the file text. Beyond
 * "does not crash" the harness checks the parsers' contracts:
 *   - a successful parse only yields finite, non-negative numbers
 *   - MemAvailable never exceeds MemTotal
 *   - the formatter either fills the buffer with one complete line or
 *     reports -ENOSPC; it never writes a cut-off line
 *
 * Build and run (clang only):
 *   make fuzz                     # 60 s per run, corpus in tests/fuzz_corpus
 */
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "format.h"
#include "metrics.h"
#include "parse.h"

#define MAX_INPUT 8192

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static void check(int ok)
{
    if (!ok)
        abort(); /* libFuzzer saves the input that got here */
}

static void check_double(double v)
{
    check(isfinite(v) && v >= 0.0);
}

static void check_format(const sysmon_snapshot *snap)
{
    char buf[512]; /* same size sysmond uses */
    for (int f = 0; f <= 1; f++) {
        int n =
            sysmon_format_snapshot(snap, (sysmon_format)f, buf, sizeof(buf));
        if (n == -ENOSPC)
            continue;
        check(n > 0 && (size_t)n < sizeof(buf));
        check(strlen(buf) == (size_t)n && buf[n - 1] == '\n');
        check(memchr(buf, '\n', (size_t)n - 1) == NULL); /* one line */
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 1 || size > MAX_INPUT)
        return 0;

    /* The parsers take NUL-terminated strings, like proc_source gives. */
    char text[MAX_INPUT];
    memcpy(text, data + 1, size - 1);
    text[size - 1] = '\0';

    sysmon_snapshot snap;
    memset(&snap, 0, sizeof(snap));

    switch (data[0] % 4) {
    case 0: {
        sysmon_cpu_times t;
        if (sysmon_parse_stat(text, &t) == 0) {
            /* Feed the parsed counters through the CPU % math as well. */
            sysmon_cpu_times zero;
            memset(&zero, 0, sizeof(zero));
            snap.cpu_valid = sysmon_cpu_percent(&zero, &t, &snap.cpu_percent);
            if (snap.cpu_valid)
                check(snap.cpu_percent >= 0.0 && snap.cpu_percent <= 100.0);
            check_format(&snap);
        }
        break;
    }
    case 1:
        if (sysmon_parse_meminfo(text, &snap.mem) == 0) {
            check(snap.mem.available_kb <= snap.mem.total_kb);
            check_format(&snap);
        }
        break;
    case 2:
        if (sysmon_parse_loadavg(text, &snap.load) == 0) {
            check_double(snap.load.load1);
            check_double(snap.load.load5);
            check_double(snap.load.load15);
            check_format(&snap);
        }
        break;
    default:
        if (sysmon_parse_uptime(text, &snap.uptime_s) == 0) {
            check_double(snap.uptime_s);
            check_format(&snap);
        }
        break;
    }
    return 0;
}
