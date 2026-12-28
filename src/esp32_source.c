/*
 * esp32_source.c - sysmon_source over a serial line. See esp32_source.h.
 */
#define _DEFAULT_SOURCE /* cfmakeraw() */
#include "esp32_source.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

/* Upper bound on reads per poll, so that a device that never stops sending
 * cannot keep the daemon from its other work. ppoll() simply calls again. */
enum { READ_CHUNK = 256, MAX_READS = 32 };

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Raw 115200 8N1: no echo, no line editing, no newline translation. */
static int configure_port(int fd)
{
    struct termios tio;
    if (tcgetattr(fd, &tio) != 0)
        return -errno;
    cfmakeraw(&tio);
    /* CLOCAL: ignore the modem control lines. No HUPCL: do not drop DTR/RTS
     * on close, because dev boards wire those two to the reset button. */
    tio.c_cflag |= CLOCAL | CREAD;
    tio.c_cflag &= ~(tcflag_t)(HUPCL | CSTOPB);
    if (cfsetispeed(&tio, B115200) != 0 || cfsetospeed(&tio, B115200) != 0 ||
        tcsetattr(fd, TCSANOW, &tio) != 0)
        return -errno;
    return 0;
}

static int open_port(sysmon_esp32_ctx *ctx)
{
    /* O_NOCTTY: the board must not become our controlling terminal, or a
     * control character from it could signal the daemon. */
    int fd = open(ctx->path, O_RDONLY | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return -errno;
    int rc = configure_port(fd);
    if (rc != 0) {
        close(fd);
        return rc;
    }
    ctx->fd = fd;
    ctx->line_len = 0;
    return 0;
}

/*
 * Feed one received byte to the line assembler. Returns true if it
 * completed a valid frame. '$' always starts over, so boot messages, line
 * noise and half a frame are all skipped the same way.
 */
static bool feed(sysmon_esp32_ctx *ctx, char c)
{
    if (c == '$') {
        if (ctx->line_len != 0)
            ctx->bad_frames++; /* the previous frame never ended */
        ctx->line[0] = c;
        ctx->line_len = 1;
        return false;
    }
    if (ctx->line_len == 0)
        return false; /* not inside a frame */

    if (c != '\n') {
        if (ctx->line_len >= sizeof(ctx->line) - 1) {
            ctx->line_len = 0; /* longer than any frame */
            ctx->bad_frames++;
            return false;
        }
        ctx->line[ctx->line_len++] = c;
        return false;
    }

    ctx->line[ctx->line_len] = '\0';
    ctx->line_len = 0;
    if (sysmon_frame_decode(ctx->line, &ctx->latest) != 0) {
        ctx->bad_frames++;
        return false;
    }
    ctx->latest_ms = now_ms();
    ctx->have_frame = true;
    return true;
}

int sysmon_esp32_poll(sysmon_esp32_ctx *ctx)
{
    if (ctx->fd < 0) {
        int rc = open_port(ctx);
        if (rc != 0)
            return rc;
    }

    int got_frame = 0;
    for (int i = 0; i < MAX_READS; i++) {
        char buf[READ_CHUNK];
        ssize_t r = read(ctx->fd, buf, sizeof(buf));
        if (r < 0 && errno == EINTR)
            continue;
        if (r < 0 && errno == EAGAIN)
            break; /* nothing more for now */
        if (r <= 0) {
            /* 0 is a hang-up: the USB cable was pulled. */
            int err = r < 0 ? errno : EIO;
            sysmon_esp32_close(ctx);
            return -err;
        }
        for (ssize_t j = 0; j < r; j++)
            if (feed(ctx, buf[j]))
                got_frame = 1;
    }
    return got_frame;
}

void sysmon_esp32_close(sysmon_esp32_ctx *ctx)
{
    if (ctx->fd >= 0)
        close(ctx->fd);
    ctx->fd = -1;
}

/* 0 if ctx->latest is recent enough to report. */
static int refresh(sysmon_esp32_ctx *ctx)
{
    int rc = sysmon_esp32_poll(ctx);
    if (ctx->have_frame && now_ms() - ctx->latest_ms <= ctx->stale_ms)
        return 0;
    return rc < 0 ? rc : -ETIMEDOUT;
}

/* The four callbacks below are what the sysmon_source vtable points to. */

static int esp32_read_cpu(void *vctx, sysmon_cpu_times *out)
{
    sysmon_esp32_ctx *ctx = vctx;
    int rc = refresh(ctx);
    if (rc != 0)
        return rc;
    /* Microseconds instead of jiffies: only the ratio matters. FreeRTOS
     * has no user/kernel split, so everything that is not idle is user. */
    *out = (sysmon_cpu_times){.user = ctx->latest.busy_us,
                              .idle = ctx->latest.idle_us};
    return 0;
}

static int esp32_read_mem(void *vctx, sysmon_mem_info *out)
{
    sysmon_esp32_ctx *ctx = vctx;
    int rc = refresh(ctx);
    if (rc != 0)
        return rc;
    out->total_kb = ctx->latest.mem_total / 1024;
    out->available_kb = ctx->latest.mem_free / 1024;
    return 0;
}

static int esp32_read_load(void *vctx, sysmon_load_avg *out)
{
    sysmon_esp32_ctx *ctx = vctx;
    int rc = refresh(ctx);
    if (rc != 0)
        return rc;
    /* FreeRTOS keeps no averages. Report the momentary number of ready
     * tasks in all three fields rather than invent a history. */
    double ready = (double)ctx->latest.ready_tasks;
    *out = (sysmon_load_avg){.load1 = ready, .load5 = ready, .load15 = ready};
    return 0;
}

static int esp32_read_uptime(void *vctx, double *out_seconds)
{
    sysmon_esp32_ctx *ctx = vctx;
    int rc = refresh(ctx);
    if (rc != 0)
        return rc;
    *out_seconds = (double)ctx->latest.uptime_ms / 1000.0;
    return 0;
}

int sysmon_esp32_source_init(sysmon_source *src, sysmon_esp32_ctx *ctx,
                             const char *path)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->fd = -1;
    ctx->stale_ms = SYSMON_ESP32_STALE_MS;

    size_t len = strlen(path);
    if (len >= sizeof(ctx->path))
        return -ENAMETOOLONG;
    memcpy(ctx->path, path, len + 1);

    src->ctx = ctx;
    src->read_cpu = esp32_read_cpu;
    src->read_mem = esp32_read_mem;
    src->read_load = esp32_read_load;
    src->read_uptime = esp32_read_uptime;
    return open_port(ctx);
}
