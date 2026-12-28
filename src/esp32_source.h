/*
 * esp32_source.h - the sysmon_source implementation backed by an ESP32
 * board that sends frames (frame.h) over a serial port.
 *
 * The board sends on its own schedule, about twice a second. The daemon
 * calls sysmon_esp32_poll() whenever the port is readable, which keeps the
 * newest frame in the context, and the four read_* callbacks answer from
 * it. A callback therefore never waits for the board.
 */
#ifndef SYSMON_ESP32_SOURCE_H
#define SYSMON_ESP32_SOURCE_H

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "frame.h"
#include "sysmon.h"

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

/* A frame older than this is not reported as current: at the firmware's
 * 500 ms period it means about ten frames in a row are missing. */
#define SYSMON_ESP32_STALE_MS 5000

typedef struct {
    char path[PATH_MAX];         /* serial device, e.g. /dev/ttyUSB0      */
    int fd;                      /* -1 while the board is disconnected    */
    int64_t stale_ms;            /* SYSMON_ESP32_STALE_MS; tests lower it */
    char line[SYSMON_FRAME_MAX]; /* frame being received, from its '$'    */
    size_t line_len;             /* 0 = waiting for the next '$'          */
    sysmon_frame latest;         /* newest valid frame                    */
    int64_t latest_ms;           /* monotonic time it arrived             */
    bool have_frame;
    unsigned long bad_frames; /* started with '$' but failed to decode */
} sysmon_esp32_ctx;

/*
 * Open the serial device `path` at 115200 baud, 8N1, and fill `src` so
 * that it reads from it. `ctx` is caller-owned storage. Returns 0 or a
 * negative errno (-ENOTTY if `path` is not a terminal device).
 */
int sysmon_esp32_source_init(sysmon_source *src, sysmon_esp32_ctx *ctx,
                             const char *path);

/*
 * Read what has arrived, without blocking. Returns 1 if there is a new
 * frame, 0 if not, or a negative errno if the link is down. After a lost
 * link ctx->fd is -1 and the next call tries to open the device again.
 */
int sysmon_esp32_poll(sysmon_esp32_ctx *ctx);

/* Close the port. Safe to call twice. */
void sysmon_esp32_close(sysmon_esp32_ctx *ctx);

#endif /* SYSMON_ESP32_SOURCE_H */
