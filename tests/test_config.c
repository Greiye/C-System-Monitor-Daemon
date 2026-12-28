/*
 * test_config.c - command-line parsing.
 */
#include <errno.h>

#include "config.h"
#include "minitest.h"

/* Build a mutable argv from string literals (getopt may permute argv). */
#define ARGV(...)                                                              \
    char *argv[] = {"sysmond", __VA_ARGS__, NULL};                             \
    int argc = (int)(sizeof(argv) / sizeof(argv[0])) - 1

TEST(defaults)
{
    sysmon_config c;
    sysmon_config_defaults(&c);
    CHECK_EQ_INT(c.interval_s, 5);
    CHECK(strcmp(c.socket_path, SYSMON_DEFAULT_SOCKET) == 0);
    CHECK(c.log_path == NULL);
    CHECK(c.esp32_dev == NULL);
    CHECK_EQ_INT(c.format, SYSMON_FMT_TEXT);
    CHECK_EQ_INT(c.count, 0);
}

TEST(all_options)
{
    ARGV("-i", "2", "--socket", "/tmp/x.sock", "--log", "/tmp/x.log", "-f",
         "json", "--proc-root", "/tmp/p", "-n", "3");
    sysmon_config c;
    sysmon_config_defaults(&c);
    CHECK_EQ_INT(sysmon_config_parse(&c, argc, argv), 0);
    CHECK_EQ_INT(c.interval_s, 2);
    CHECK(strcmp(c.socket_path, "/tmp/x.sock") == 0);
    CHECK(strcmp(c.log_path, "/tmp/x.log") == 0);
    CHECK_EQ_INT(c.format, SYSMON_FMT_JSON);
    CHECK(strcmp(c.proc_root, "/tmp/p") == 0);
    CHECK_EQ_INT(c.count, 3);
}

TEST(esp32_device)
{
    ARGV("--esp32", "/dev/ttyUSB0");
    sysmon_config c;
    sysmon_config_defaults(&c);
    CHECK_EQ_INT(sysmon_config_parse(&c, argc, argv), 0);
    CHECK(c.esp32_dev != NULL && strcmp(c.esp32_dev, "/dev/ttyUSB0") == 0);
}

TEST(no_socket)
{
    ARGV("--no-socket");
    sysmon_config c;
    sysmon_config_defaults(&c);
    CHECK_EQ_INT(sysmon_config_parse(&c, argc, argv), 0);
    CHECK(c.socket_path == NULL);
}

TEST(bad_interval_values)
{
    const char *bad[] = {"0", "3601", "-1", "abc", "5s", ""};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        char *argv[] = {"sysmond", "-i", (char *)bad[i], NULL};
        sysmon_config c;
        sysmon_config_defaults(&c);
        CHECK_EQ_INT(sysmon_config_parse(&c, 3, argv), -EINVAL);
    }
}

TEST(bad_format_and_stray_argument)
{
    {
        ARGV("-f", "xml");
        sysmon_config c;
        sysmon_config_defaults(&c);
        CHECK_EQ_INT(sysmon_config_parse(&c, argc, argv), -EINVAL);
    }
    {
        ARGV("stray");
        sysmon_config c;
        sysmon_config_defaults(&c);
        CHECK_EQ_INT(sysmon_config_parse(&c, argc, argv), -EINVAL);
    }
}

TEST(help_and_version_flags)
{
    ARGV("-h", "-V");
    sysmon_config c;
    sysmon_config_defaults(&c);
    CHECK_EQ_INT(sysmon_config_parse(&c, argc, argv), 0);
    CHECK(c.show_help);
    CHECK(c.show_version);
}

int main(void)
{
    RUN(defaults);
    RUN(all_options);
    RUN(esp32_device);
    RUN(no_socket);
    RUN(bad_interval_values);
    RUN(bad_format_and_stray_argument);
    RUN(help_and_version_flags);
    return minitest_report();
}
