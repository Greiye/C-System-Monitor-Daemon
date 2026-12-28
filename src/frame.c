/*
 * frame.c - encode and decode the ESP32 UART frame. See frame.h.
 */
#include "frame.h"

#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define FRAME_TAG "SM1"

enum { FRAME_FIELDS = 6 };

uint16_t sysmon_crc16(const char *data, size_t len)
{
    /* Bit by bit instead of a 512-byte table: at two short lines per second
     * the speed is irrelevant and flash is not. */
    uint32_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint32_t)(unsigned char)data[i] << 8;
        for (int bit = 0; bit < 8; bit++)
            crc = (crc & 0x8000U) ? (crc << 1) ^ 0x1021U : crc << 1;
        crc &= 0xFFFFU;
    }
    return (uint16_t)crc;
}

int sysmon_frame_encode(const sysmon_frame *f, char *buf, size_t bufsize)
{
    int n = snprintf(buf, bufsize,
                     "$" FRAME_TAG ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
                     ",%" PRIu64 ",%" PRIu64 ",%" PRIu64,
                     f->busy_us, f->idle_us, f->mem_total, f->mem_free,
                     f->ready_tasks, f->uptime_ms);
    if (n < 0 || (size_t)n >= bufsize)
        return -ENOSPC;

    size_t len = (size_t)n;
    uint16_t crc = sysmon_crc16(buf + 1, len - 1); /* skip the '$' */
    int m = snprintf(buf + len, bufsize - len, "*%04X\n", (unsigned)crc);
    if (m < 0 || (size_t)m >= bufsize - len)
        return -ENOSPC;
    return n + m;
}

/* Value of one upper-case hex digit, or -1. */
static int hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/*
 * Read ",<decimal>" at *cursor and advance past it. Digits only: no sign,
 * no blanks. False on overflow or if there is no number.
 */
static bool next_field(const char **cursor, uint64_t *out)
{
    const char *p = *cursor;
    if (*p != ',')
        return false;
    p++;
    if (*p < '0' || *p > '9')
        return false;

    uint64_t v = 0;
    for (; *p >= '0' && *p <= '9'; p++) {
        uint64_t digit = (uint64_t)(*p - '0');
        if (v > (UINT64_MAX - digit) / 10)
            return false;
        v = v * 10 + digit;
    }
    *out = v;
    *cursor = p;
    return true;
}

int sysmon_frame_decode(const char *line, sysmon_frame *out)
{
    if (line[0] != '$')
        return -EINVAL;
    const char *body = line + 1;
    const char *star = strchr(body, '*');
    if (star == NULL)
        return -EINVAL;

    /* Exactly four digits, then the end of the line. Stops at the first
     * NUL, so a cut-off line is never read past its end. */
    uint32_t want = 0;
    const char *p = star + 1;
    for (int i = 0; i < 4; i++, p++) {
        int d = hex_digit(*p);
        if (d < 0)
            return -EINVAL;
        want = want * 16 + (uint32_t)d;
    }
    if (*p == '\r')
        p++;
    if (*p == '\n')
        p++;
    if (*p != '\0')
        return -EINVAL;
    if (want != sysmon_crc16(body, (size_t)(star - body)))
        return -EBADMSG;

    /* The bytes are what the sender wrote. Now check that they make sense. */
    const size_t tag_len = strlen(FRAME_TAG);
    if (strncmp(body, FRAME_TAG, tag_len) != 0)
        return -EINVAL;

    uint64_t v[FRAME_FIELDS];
    p = body + tag_len;
    for (size_t i = 0; i < FRAME_FIELDS; i++)
        if (!next_field(&p, &v[i]))
            return -EINVAL;
    if (p != star)
        return -EINVAL;

    sysmon_frame f = {.busy_us = v[0],
                      .idle_us = v[1],
                      .mem_total = v[2],
                      .mem_free = v[3],
                      .ready_tasks = v[4],
                      .uptime_ms = v[5]};
    if (f.mem_total == 0 || f.mem_free > f.mem_total)
        return -EINVAL;
    *out = f;
    return 0;
}
