/*
 * test_proc_source.c - the real /proc source, pointed at fixture files.
 *
 * FIXTURES_DIR is defined by CMake as the absolute path of
 * tests/fixtures, so the test works from any build directory.
 */
#include <errno.h>

#include "metrics.h"
#include "minitest.h"
#include "proc_source.h"

#ifndef FIXTURES_DIR
#error "FIXTURES_DIR must be defined by the build"
#endif

TEST(reads_fixture_tree)
{
    sysmon_source src;
    sysmon_proc_ctx ctx;
    CHECK_EQ_INT(sysmon_proc_source_init(&src, &ctx, FIXTURES_DIR "/proc"), 0);

    sysmon_cpu_times cpu;
    CHECK_EQ_INT(src.read_cpu(src.ctx, &cpu), 0);
    CHECK_EQ_INT(cpu.user, 10132153);

    sysmon_mem_info mem;
    CHECK_EQ_INT(src.read_mem(src.ctx, &mem), 0);
    CHECK_EQ_INT(mem.total_kb, 16303428);
    CHECK_EQ_INT(mem.available_kb, 9876543);

    sysmon_load_avg load;
    CHECK_EQ_INT(src.read_load(src.ctx, &load), 0);
    CHECK_NEAR(load.load5, 0.58, 1e-9);

    double up = 0;
    CHECK_EQ_INT(src.read_uptime(src.ctx, &up), 0);
    CHECK_NEAR(up, 350735.47, 1e-6);
}

TEST(missing_file_reports_enoent)
{
    sysmon_source src;
    sysmon_proc_ctx ctx;
    CHECK_EQ_INT(sysmon_proc_source_init(&src, &ctx, FIXTURES_DIR "/nope"), 0);
    sysmon_cpu_times cpu;
    CHECK_EQ_INT(src.read_cpu(src.ctx, &cpu), -ENOENT);
}

TEST(malformed_file_reports_einval)
{
    sysmon_source src;
    sysmon_proc_ctx ctx;
    CHECK_EQ_INT(sysmon_proc_source_init(&src, &ctx, FIXTURES_DIR "/proc_bad"),
                 0);
    sysmon_mem_info mem;
    CHECK_EQ_INT(src.read_mem(src.ctx, &mem), -EINVAL);
}

TEST(small_buffer_truncates_safely)
{
    sysmon_proc_ctx ctx;
    sysmon_source src;
    CHECK_EQ_INT(sysmon_proc_source_init(&src, &ctx, FIXTURES_DIR "/proc"), 0);
    char buf[8];
    int n = sysmon_proc_read_file(&ctx, "stat", buf, sizeof(buf));
    CHECK_EQ_INT(n, 7); /* bufsize - 1 bytes, then the NUL */
    CHECK_EQ_INT(buf[7], '\0');
}

TEST(root_too_long_is_rejected)
{
    char root[PATH_MAX + 10];
    memset(root, 'a', sizeof(root) - 1);
    root[sizeof(root) - 1] = '\0';
    sysmon_proc_ctx ctx;
    sysmon_source src;
    CHECK_EQ_INT(sysmon_proc_source_init(&src, &ctx, root), -ENAMETOOLONG);
}

TEST(real_proc_if_present)
{
    /* On Linux CI this exercises the genuine kernel files. */
    sysmon_proc_ctx ctx;
    sysmon_source src;
    CHECK_EQ_INT(sysmon_proc_source_init(&src, &ctx, "/proc"), 0);
    sysmon_sampler s;
    sysmon_sampler_init(&s, &src);
    sysmon_snapshot snap;
    CHECK_EQ_INT(sysmon_sample(&s, 0, &snap), 0);
    CHECK(snap.mem.total_kb > 0);
    CHECK(snap.uptime_s > 0);
}

int main(void)
{
    RUN(reads_fixture_tree);
    RUN(missing_file_reports_enoent);
    RUN(malformed_file_reports_einval);
    RUN(small_buffer_truncates_safely);
    RUN(root_too_long_is_rejected);
    RUN(real_proc_if_present);
    return minitest_report();
}
