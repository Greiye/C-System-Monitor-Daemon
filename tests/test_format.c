/*
 * test_format.c - text/JSON rendering, including buffer-too-small.
 */
#include <errno.h>

#include "format.h"
#include "minitest.h"

static sysmon_snapshot sample_snapshot(void)
{
    sysmon_snapshot s = {
        .timestamp = 1700000000,
        .cpu_valid = true,
        .cpu_percent = 12.346,
        .mem = {.total_kb = 1000, .available_kb = 400},
        .load = {.load1 = 0.5, .load5 = 0.25, .load15 = 0.125},
        .uptime_s = 3600.5,
    };
    return s;
}

TEST(text_format)
{
    sysmon_snapshot s = sample_snapshot();
    char buf[512];
    int n = sysmon_format_snapshot(&s, SYSMON_FMT_TEXT, buf, sizeof(buf));
    CHECK(n > 0);
    CHECK_EQ_INT((long long)strlen(buf), n);
    CHECK_CONTAINS(buf, "ts=1700000000 ");
    CHECK_CONTAINS(buf, "cpu_percent=12.35 "); /* rounded to 2 places */
    CHECK_CONTAINS(buf, "mem_total_kb=1000 ");
    CHECK_CONTAINS(buf, "mem_used_percent=60.00 ");
    CHECK_CONTAINS(buf, "load15=0.12 ");
    CHECK_CONTAINS(buf, "uptime_s=3600.50\n");
}

TEST(json_format)
{
    sysmon_snapshot s = sample_snapshot();
    char buf[512];
    int n = sysmon_format_snapshot(&s, SYSMON_FMT_JSON, buf, sizeof(buf));
    CHECK(n > 0);
    CHECK(buf[0] == '{');
    CHECK_CONTAINS(buf, "\"ts\":1700000000,");
    CHECK_CONTAINS(buf, "\"cpu_percent\":12.35,");
    CHECK_CONTAINS(buf, "\"mem_available_kb\":400,");
    CHECK_CONTAINS(buf, "\"uptime_s\":3600.50}\n");
}

TEST(unknown_cpu_renders_as_na_or_null)
{
    sysmon_snapshot s = sample_snapshot();
    s.cpu_valid = false;
    char buf[512];
    CHECK(sysmon_format_snapshot(&s, SYSMON_FMT_TEXT, buf, sizeof(buf)) > 0);
    CHECK_CONTAINS(buf, "cpu_percent=na ");
    CHECK(sysmon_format_snapshot(&s, SYSMON_FMT_JSON, buf, sizeof(buf)) > 0);
    CHECK_CONTAINS(buf, "\"cpu_percent\":null,");
}

TEST(too_small_buffer_is_an_error_not_a_truncated_line)
{
    sysmon_snapshot s = sample_snapshot();
    char buf[16];
    CHECK_EQ_INT(sysmon_format_snapshot(&s, SYSMON_FMT_TEXT, buf, sizeof(buf)),
                 -ENOSPC);
}

TEST(format_names)
{
    sysmon_format f;
    CHECK_EQ_INT(sysmon_format_from_string("json", &f), 0);
    CHECK_EQ_INT(f, SYSMON_FMT_JSON);
    CHECK_EQ_INT(sysmon_format_from_string("text", &f), 0);
    CHECK_EQ_INT(f, SYSMON_FMT_TEXT);
    CHECK_EQ_INT(sysmon_format_from_string("xml", &f), -EINVAL);
}

int main(void)
{
    RUN(text_format);
    RUN(json_format);
    RUN(unknown_cpu_renders_as_na_or_null);
    RUN(too_small_buffer_is_an_error_not_a_truncated_line);
    RUN(format_names);
    return minitest_report();
}
