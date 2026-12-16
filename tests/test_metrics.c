/*
 * test_metrics.c - CPU math and the sampler, driven by a FAKE source.
 *
 * The fake source is the payoff of the sysmon_source interface: the
 * sampler cannot tell it apart from /proc, so we can script exact CPU
 * counters and inject read errors that would be hard to cause for real.
 */
#include <errno.h>

#include "metrics.h"
#include "minitest.h"

/* ---- pure math ----------------------------------------------------- */

TEST(cpu_percent_quarter_busy)
{
    sysmon_cpu_times a = {.user = 100, .idle = 300};
    sysmon_cpu_times b = {.user = 200, .idle = 600}; /* +100 busy, +300 idle */
    double pct = -1;
    CHECK(sysmon_cpu_percent(&a, &b, &pct));
    CHECK_NEAR(pct, 25.0, 1e-9);
}

TEST(cpu_percent_iowait_counts_as_idle)
{
    sysmon_cpu_times a = {0};
    sysmon_cpu_times b = {.system = 50, .idle = 25, .iowait = 25};
    double pct = -1;
    CHECK(sysmon_cpu_percent(&a, &b, &pct));
    CHECK_NEAR(pct, 50.0, 1e-9);
}

TEST(cpu_percent_no_time_passed)
{
    sysmon_cpu_times a = {.user = 5, .idle = 5};
    double pct = 42.0;
    CHECK(!sysmon_cpu_percent(&a, &a, &pct));
    CHECK_NEAR(pct, 42.0, 0); /* untouched on failure */
}

TEST(cpu_percent_counters_went_backwards)
{
    sysmon_cpu_times a = {.user = 500, .idle = 500};
    sysmon_cpu_times b = {.user = 10, .idle = 10};
    double pct = 0;
    CHECK(!sysmon_cpu_percent(&a, &b, &pct));
}

TEST(mem_used_percent)
{
    sysmon_mem_info m = {.total_kb = 1000, .available_kb = 250};
    CHECK_NEAR(sysmon_mem_used_percent(&m), 75.0, 1e-9);
    sysmon_mem_info zero = {0};
    CHECK_NEAR(sysmon_mem_used_percent(&zero), 0.0, 0);
}

/* ---- fake source --------------------------------------------------- */

typedef struct {
    sysmon_cpu_times cpu[3]; /* returned on successive read_cpu calls */
    int calls;
    int fail_mem; /* if non-zero, read_mem returns this */
} fake_ctx;

static int fake_cpu(void *v, sysmon_cpu_times *out)
{
    fake_ctx *f = v;
    *out = f->cpu[f->calls < 3 ? f->calls : 2];
    f->calls++;
    return 0;
}

static int fake_mem(void *v, sysmon_mem_info *out)
{
    fake_ctx *f = v;
    if (f->fail_mem)
        return f->fail_mem;
    out->total_kb = 2048;
    out->available_kb = 1024;
    return 0;
}

static int fake_load(void *v, sysmon_load_avg *out)
{
    (void)v;
    out->load1 = 1.5;
    out->load5 = 1.0;
    out->load15 = 0.5;
    return 0;
}

static int fake_uptime(void *v, double *out)
{
    (void)v;
    *out = 123.0;
    return 0;
}

static sysmon_source make_fake(fake_ctx *ctx)
{
    sysmon_source s = {.ctx = ctx,
                       .read_cpu = fake_cpu,
                       .read_mem = fake_mem,
                       .read_load = fake_load,
                       .read_uptime = fake_uptime};
    return s;
}

TEST(sampler_first_sample_has_no_cpu_then_second_does)
{
    fake_ctx ctx = {.cpu = {{.user = 0, .idle = 0},
                            {.user = 10, .idle = 90},
                            {.user = 60, .idle = 140}}};
    sysmon_source src = make_fake(&ctx);
    sysmon_sampler s;
    sysmon_sampler_init(&s, &src);

    sysmon_snapshot snap;
    CHECK_EQ_INT(sysmon_sample(&s, 1000, &snap), 0);
    CHECK(!snap.cpu_valid);
    CHECK_EQ_INT(snap.timestamp, 1000);
    CHECK_EQ_INT(snap.mem.total_kb, 2048);
    CHECK_NEAR(snap.load.load1, 1.5, 1e-9);
    CHECK_NEAR(snap.uptime_s, 123.0, 1e-9);

    CHECK_EQ_INT(sysmon_sample(&s, 1005, &snap), 0);
    CHECK(snap.cpu_valid);
    CHECK_NEAR(snap.cpu_percent, 10.0, 1e-9);

    CHECK_EQ_INT(sysmon_sample(&s, 1010, &snap), 0);
    CHECK(snap.cpu_valid);
    CHECK_NEAR(snap.cpu_percent, 50.0, 1e-9); /* +50 busy, +50 idle */
}

TEST(sampler_propagates_errors_and_keeps_output)
{
    fake_ctx ctx = {.fail_mem = -EIO};
    sysmon_source src = make_fake(&ctx);
    sysmon_sampler s;
    sysmon_sampler_init(&s, &src);

    sysmon_snapshot snap = {.timestamp = 77};
    CHECK_EQ_INT(sysmon_sample(&s, 1000, &snap), -EIO);
    CHECK_EQ_INT(snap.timestamp, 77); /* no half-written snapshot */
}

int main(void)
{
    RUN(cpu_percent_quarter_busy);
    RUN(cpu_percent_iowait_counts_as_idle);
    RUN(cpu_percent_no_time_passed);
    RUN(cpu_percent_counters_went_backwards);
    RUN(mem_used_percent);
    RUN(sampler_first_sample_has_no_cpu_then_second_does);
    RUN(sampler_propagates_errors_and_keeps_output);
    return minitest_report();
}
