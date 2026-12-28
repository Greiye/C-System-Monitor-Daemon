/*
 * fuzz_frame.c - libFuzzer harness for the ESP32 frame decoder.
 *
 * Serial input is far less trustworthy than /proc: noise, half lines and
 * another baud rate all arrive as random bytes. Each input is tried twice,
 * as it is and with a correct checksum added, because random bytes almost
 * never get past the checksum to the field parser on their own.
 *
 * Contracts checked: an accepted frame has sane memory figures, and
 * encoding it again gives a frame that decodes to the same values.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "frame.h"

#define MAX_INPUT 512

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static void try_line(const char *line)
{
    sysmon_frame f;
    if (sysmon_frame_decode(line, &f) != 0)
        return;
    char buf[SYSMON_FRAME_MAX];
    sysmon_frame again;
    if (f.mem_total == 0 || f.mem_free > f.mem_total ||
        sysmon_frame_encode(&f, buf, sizeof(buf)) < 0 ||
        sysmon_frame_decode(buf, &again) != 0 ||
        memcmp(&f, &again, sizeof(f)) != 0)
        abort(); /* libFuzzer saves the input that got here */
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size > MAX_INPUT)
        return 0;
    char text[MAX_INPUT + 1];
    memcpy(text, data, size);
    text[size] = '\0';
    try_line(text);

    char signed_line[MAX_INPUT + 8];
    snprintf(signed_line, sizeof(signed_line), "$%s*%04X", text,
             (unsigned)sysmon_crc16(text, strlen(text)));
    try_line(signed_line);
    return 0;
}
