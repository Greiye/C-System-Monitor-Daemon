/*
 * test_frame.c - the UART wire format shared by the firmware and sysmond.
 */
#include <errno.h>

#include "frame.h"
#include "minitest.h"

static const sysmon_frame SAMPLE = {.busy_us = 125000,
                                    .idle_us = 875000,
                                    .mem_total = 327680,
                                    .mem_free = 204800,
                                    .ready_tasks = 2,
                                    .uptime_ms = 1000};

/* Wrap a body in '$', '*' and a correct checksum, to test the field rules
 * separately from the checksum. */
static int decode_body(const char *body, sysmon_frame *out)
{
    char line[256];
    snprintf(line, sizeof(line), "$%s*%04X", body,
             (unsigned)sysmon_crc16(body, strlen(body)));
    return sysmon_frame_decode(line, out);
}

TEST(crc_matches_published_check_value)
{
    /* The standard check input for every CRC catalogue. */
    CHECK_EQ_INT(sysmon_crc16("123456789", 9), 0x29B1);
    CHECK_EQ_INT(sysmon_crc16("", 0), 0xFFFF);
}

TEST(encodes_documented_line)
{
    char buf[SYSMON_FRAME_MAX];
    int n = sysmon_frame_encode(&SAMPLE, buf, sizeof(buf));
    CHECK_EQ_INT(n, (int)strlen(buf));
    CHECK(strcmp(buf, "$SM1,125000,875000,327680,204800,2,1000*AB44\n") == 0);
}

TEST(round_trip)
{
    char buf[SYSMON_FRAME_MAX];
    sysmon_frame f;
    CHECK(sysmon_frame_encode(&SAMPLE, buf, sizeof(buf)) > 0);
    CHECK_EQ_INT(sysmon_frame_decode(buf, &f), 0);
    CHECK(memcmp(&f, &SAMPLE, sizeof(f)) == 0);
}

TEST(largest_values_fit)
{
    const sysmon_frame max = {UINT64_MAX, UINT64_MAX, UINT64_MAX,
                              UINT64_MAX, UINT64_MAX, UINT64_MAX};
    char buf[SYSMON_FRAME_MAX];
    sysmon_frame f;
    CHECK(sysmon_frame_encode(&max, buf, sizeof(buf)) > 0);
    CHECK_EQ_INT(sysmon_frame_decode(buf, &f), 0);
    CHECK(memcmp(&f, &max, sizeof(f)) == 0);
}

TEST(small_buffer_reports_enospc)
{
    char buf[SYSMON_FRAME_MAX];
    int n = sysmon_frame_encode(&SAMPLE, buf, sizeof(buf));
    /* n characters need n + 1 bytes; every smaller size must be refused. */
    for (int size = 0; size <= n; size++) {
        char small[SYSMON_FRAME_MAX];
        CHECK_EQ_INT(sysmon_frame_encode(&SAMPLE, small, (size_t)size),
                     -ENOSPC);
    }
    CHECK_EQ_INT(sysmon_frame_encode(&SAMPLE, buf, (size_t)n + 1), n);
}

TEST(line_ending_is_optional)
{
    char buf[SYSMON_FRAME_MAX + 2];
    sysmon_frame f;
    int n = sysmon_frame_encode(&SAMPLE, buf, SYSMON_FRAME_MAX);
    buf[n - 1] = '\0';
    CHECK_EQ_INT(sysmon_frame_decode(buf, &f), 0);
    memcpy(buf + n - 1, "\r\n", 3);
    CHECK_EQ_INT(sysmon_frame_decode(buf, &f), 0);
}

TEST(every_corrupted_character_is_caught)
{
    char good[SYSMON_FRAME_MAX];
    int n = sysmon_frame_encode(&SAMPLE, good, sizeof(good));
    for (int i = 0; i < n - 1; i++) {
        for (int bit = 0; bit < 7; bit++) {
            char bad[SYSMON_FRAME_MAX];
            sysmon_frame f;
            memcpy(bad, good, sizeof(bad));
            bad[i] = (char)(bad[i] ^ (1 << bit));
            CHECK(sysmon_frame_decode(bad, &f) != 0);
        }
    }
}

TEST(truncated_lines_are_rejected)
{
    char good[SYSMON_FRAME_MAX];
    int n = sysmon_frame_encode(&SAMPLE, good, sizeof(good));
    for (int len = 0; len < n - 1; len++) {
        char cut[SYSMON_FRAME_MAX];
        sysmon_frame f;
        memcpy(cut, good, (size_t)len);
        cut[len] = '\0';
        CHECK_EQ_INT(sysmon_frame_decode(cut, &f), -EINVAL);
    }
}

TEST(wrong_checksum_reports_ebadmsg_and_leaves_output)
{
    sysmon_frame f = SAMPLE;
    CHECK_EQ_INT(sysmon_frame_decode("$SM1,1,2,3,3,1,5*0000", &f), -EBADMSG);
    CHECK(memcmp(&f, &SAMPLE, sizeof(f)) == 0);
}

TEST(bad_bodies_are_rejected_despite_a_good_checksum)
{
    const char *bad[] = {
        "SM2,1,2,3,3,1,5",                    /* other version            */
        "SM1,1,2,3,3,1",                      /* missing field            */
        "SM1,1,2,3,3,1,5,6",                  /* extra field              */
        "SM1,1,,3,3,1,5",                     /* empty field              */
        "SM1,-1,2,3,3,1,5",                   /* sign                     */
        "SM1, 1,2,3,3,1,5",                   /* blank                    */
        "SM1,0x1,2,3,3,1,5",                  /* not decimal              */
        "SM1,18446744073709551616,2,3,3,1,5", /* 2^64                     */
        "SM1,1,2,3,4,1,5",                    /* more free than installed */
        "SM1,1,2,0,0,1,5",                    /* no memory at all         */
        "",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        sysmon_frame f;
        CHECK_EQ_INT(decode_body(bad[i], &f), -EINVAL);
    }
    sysmon_frame ok;
    CHECK_EQ_INT(decode_body("SM1,1,2,3,3,1,5", &ok), 0);
}

int main(void)
{
    RUN(crc_matches_published_check_value);
    RUN(encodes_documented_line);
    RUN(round_trip);
    RUN(largest_values_fit);
    RUN(small_buffer_reports_enospc);
    RUN(line_ending_is_optional);
    RUN(every_corrupted_character_is_caught);
    RUN(truncated_lines_are_rejected);
    RUN(wrong_checksum_reports_ebadmsg_and_leaves_output);
    RUN(bad_bodies_are_rejected_despite_a_good_checksum);
    return minitest_report();
}
