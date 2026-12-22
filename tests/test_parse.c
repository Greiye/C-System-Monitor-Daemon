/*
 * test_parse.c - unit tests for the pure /proc parsers.
 * Each test feeds a string literal, so no files are involved.
 */
#include <errno.h>

#include "minitest.h"
#include "parse.h"

/* ---- /proc/stat ---------------------------------------------------- */

TEST(stat_full_line)
{
    sysmon_cpu_times t;
    CHECK_EQ_INT(
        sysmon_parse_stat("cpu  4705 356 584 3699176 23060 0 277 7 0 0\n"
                          "cpu0 1 2 3 4 5 6 7 8 0 0\n",
                          &t),
        0);
    CHECK_EQ_INT(t.user, 4705);
    CHECK_EQ_INT(t.nice, 356);
    CHECK_EQ_INT(t.system, 584);
    CHECK_EQ_INT(t.idle, 3699176);
    CHECK_EQ_INT(t.iowait, 23060);
    CHECK_EQ_INT(t.irq, 0);
    CHECK_EQ_INT(t.softirq, 277);
    CHECK_EQ_INT(t.steal, 7);
}

TEST(stat_old_kernel_four_fields)
{
    sysmon_cpu_times t;
    CHECK_EQ_INT(sysmon_parse_stat("cpu 1 2 3 4\n", &t), 0);
    CHECK_EQ_INT(t.idle, 4);
    CHECK_EQ_INT(t.iowait, 0); /* missing fields default to zero */
    CHECK_EQ_INT(t.steal, 0);
}

TEST(stat_rejects_per_core_line)
{
    /* "cpu0" is a single core, not the aggregate we want. */
    sysmon_cpu_times t;
    CHECK_EQ_INT(sysmon_parse_stat("cpu0 1 2 3 4\n", &t), -EINVAL);
}

TEST(stat_rejects_too_few_fields)
{
    sysmon_cpu_times t;
    CHECK_EQ_INT(sysmon_parse_stat("cpu 1 2 3\n", &t), -EINVAL);
}

TEST(stat_rejects_negative_and_garbage)
{
    sysmon_cpu_times t;
    CHECK_EQ_INT(sysmon_parse_stat("cpu -1 2 3 4\n", &t), -EINVAL);
    CHECK_EQ_INT(sysmon_parse_stat("cpu a b c d\n", &t), -EINVAL);
    CHECK_EQ_INT(sysmon_parse_stat("", &t), -EINVAL);
    CHECK_EQ_INT(sysmon_parse_stat(NULL, &t), -EINVAL);
}

TEST(stat_rejects_overflow)
{
    /* 2^64 does not fit in uint64_t: strtoull reports ERANGE. */
    sysmon_cpu_times t;
    CHECK_EQ_INT(sysmon_parse_stat("cpu 18446744073709551616 1 1 1\n", &t),
                 -EINVAL);
}

/* ---- /proc/meminfo ------------------------------------------------- */

static const char *MEMINFO = "MemTotal:       16303428 kB\n"
                             "MemFree:         1022740 kB\n"
                             "MemAvailable:    9876543 kB\n"
                             "Buffers:          512000 kB\n";

TEST(meminfo_ok)
{
    sysmon_mem_info m;
    CHECK_EQ_INT(sysmon_parse_meminfo(MEMINFO, &m), 0);
    CHECK_EQ_INT(m.total_kb, 16303428);
    CHECK_EQ_INT(m.available_kb, 9876543);
}

TEST(meminfo_key_order_does_not_matter)
{
    sysmon_mem_info m;
    CHECK_EQ_INT(
        sysmon_parse_meminfo("MemAvailable: 10 kB\nMemTotal: 20 kB\n", &m), 0);
    CHECK_EQ_INT(m.total_kb, 20);
    CHECK_EQ_INT(m.available_kb, 10);
}

TEST(meminfo_missing_available)
{
    /* Kernels older than 3.14 have no MemAvailable. */
    sysmon_mem_info m;
    CHECK_EQ_INT(sysmon_parse_meminfo("MemTotal: 20 kB\nMemFree: 5 kB\n", &m),
                 -EINVAL);
}

TEST(meminfo_prefix_is_not_a_match)
{
    sysmon_mem_info m;
    CHECK_EQ_INT(
        sysmon_parse_meminfo("MemTotalX: 20 kB\nMemAvailable: 5 kB\n", &m),
        -EINVAL);
}

TEST(meminfo_available_greater_than_total_is_rejected)
{
    sysmon_mem_info m;
    CHECK_EQ_INT(
        sysmon_parse_meminfo("MemTotal: 5 kB\nMemAvailable: 9 kB\n", &m),
        -EINVAL);
}

/* ---- /proc/loadavg and /proc/uptime -------------------------------- */

TEST(loadavg_ok)
{
    sysmon_load_avg l;
    CHECK_EQ_INT(sysmon_parse_loadavg("0.52 0.58 1.59 1/389 12345\n", &l), 0);
    CHECK_NEAR(l.load1, 0.52, 1e-9);
    CHECK_NEAR(l.load5, 0.58, 1e-9);
    CHECK_NEAR(l.load15, 1.59, 1e-9);
}

TEST(loadavg_truncated)
{
    sysmon_load_avg l;
    CHECK_EQ_INT(sysmon_parse_loadavg("0.52 0.58\n", &l), -EINVAL);
}

TEST(uptime_ok)
{
    double up = 0;
    CHECK_EQ_INT(sysmon_parse_uptime("350735.47 234388.90\n", &up), 0);
    CHECK_NEAR(up, 350735.47, 1e-6);
}

TEST(uptime_garbage)
{
    double up = 0;
    CHECK_EQ_INT(sysmon_parse_uptime("abc", &up), -EINVAL);
}

TEST(all_parsers_reject_null)
{
    sysmon_mem_info m;
    sysmon_load_avg l;
    double up;
    CHECK_EQ_INT(sysmon_parse_meminfo(NULL, &m), -EINVAL);
    CHECK_EQ_INT(sysmon_parse_meminfo("MemTotal: 1 kB\n", NULL), -EINVAL);
    CHECK_EQ_INT(sysmon_parse_loadavg(NULL, &l), -EINVAL);
    CHECK_EQ_INT(sysmon_parse_loadavg("0.1 0.2 0.3 1/2 3", NULL), -EINVAL);
    CHECK_EQ_INT(sysmon_parse_uptime(NULL, &up), -EINVAL);
    CHECK_EQ_INT(sysmon_parse_uptime("1.0 2.0", NULL), -EINVAL);
}

TEST(doubles_reject_out_of_range)
{
    /* strtod sets ERANGE; a parse must fail, not store HUGE_VAL. */
    double up = 5.0;
    CHECK_EQ_INT(sysmon_parse_uptime("1e999 0", &up), -EINVAL);
    CHECK_NEAR(up, 5.0, 0);
}

int main(void)
{
    RUN(stat_full_line);
    RUN(stat_old_kernel_four_fields);
    RUN(stat_rejects_per_core_line);
    RUN(stat_rejects_too_few_fields);
    RUN(stat_rejects_negative_and_garbage);
    RUN(stat_rejects_overflow);
    RUN(meminfo_ok);
    RUN(meminfo_key_order_does_not_matter);
    RUN(meminfo_missing_available);
    RUN(meminfo_prefix_is_not_a_match);
    RUN(meminfo_available_greater_than_total_is_rejected);
    RUN(loadavg_ok);
    RUN(loadavg_truncated);
    RUN(uptime_ok);
    RUN(uptime_garbage);
    RUN(all_parsers_reject_null);
    RUN(doubles_reject_out_of_range);
    return minitest_report();
}
