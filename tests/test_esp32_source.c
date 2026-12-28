/*
 * test_esp32_source.c - the serial source, with a pseudo-terminal standing
 * in for the USB cable: the test holds the board's end.
 */
#define _GNU_SOURCE /* posix_openpt() and friends */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "esp32_source.h"
#include "metrics.h"
#include "minitest.h"

static int open_board(char *path, size_t size)
{
    int fd = posix_openpt(O_RDWR | O_NOCTTY);
    if (fd < 0 || grantpt(fd) != 0 || unlockpt(fd) != 0 ||
        ptsname_r(fd, path, size) != 0) {
        perror("pty");
        exit(1);
    }
    return fd;
}

static void send_text(int board, const char *text)
{
    size_t len = strlen(text);
    CHECK_EQ_INT(write(board, text, len), (long long)len);
}

static void send_frame(int board, const sysmon_frame *f)
{
    char buf[SYSMON_FRAME_MAX];
    CHECK(sysmon_frame_encode(f, buf, sizeof(buf)) > 0);
    send_text(board, buf);
}

/* The kernel hands bytes across a pty asynchronously, so wait for them. */
static int wait_for_frame(sysmon_esp32_ctx *ctx)
{
    for (int i = 0; i < 100; i++) {
        int rc = sysmon_esp32_poll(ctx);
        if (rc != 0)
            return rc;
        struct pollfd p = {.fd = ctx->fd, .events = POLLIN};
        poll(&p, 1, 50);
    }
    return 0;
}

static sysmon_frame frame_at(uint64_t uptime_ms)
{
    /* One core, 25 % busy. */
    return (sysmon_frame){.busy_us = uptime_ms * 250,
                          .idle_us = uptime_ms * 750,
                          .mem_total = 320 * 1024,
                          .mem_free = 200 * 1024,
                          .ready_tasks = 2,
                          .uptime_ms = uptime_ms};
}

TEST(fills_all_four_callbacks)
{
    char path[64];
    int board = open_board(path, sizeof(path));
    sysmon_source src;
    sysmon_esp32_ctx ctx;
    CHECK_EQ_INT(sysmon_esp32_source_init(&src, &ctx, path), 0);

    sysmon_frame f = frame_at(1500);
    send_frame(board, &f);
    CHECK_EQ_INT(wait_for_frame(&ctx), 1);

    sysmon_cpu_times cpu;
    CHECK_EQ_INT(src.read_cpu(src.ctx, &cpu), 0);
    CHECK_EQ_INT(cpu.user, 375000);
    CHECK_EQ_INT(cpu.idle, 1125000);
    CHECK_EQ_INT(cpu.system + cpu.nice + cpu.iowait + cpu.irq + cpu.softirq +
                     cpu.steal,
                 0);
    sysmon_mem_info mem;
    CHECK_EQ_INT(src.read_mem(src.ctx, &mem), 0);
    CHECK_EQ_INT(mem.total_kb, 320);
    CHECK_EQ_INT(mem.available_kb, 200);
    sysmon_load_avg load;
    CHECK_EQ_INT(src.read_load(src.ctx, &load), 0);
    CHECK_NEAR(load.load1, 2.0, 1e-9);
    CHECK_NEAR(load.load15, 2.0, 1e-9);
    double up = 0;
    CHECK_EQ_INT(src.read_uptime(src.ctx, &up), 0);
    CHECK_NEAR(up, 1.5, 1e-9);

    sysmon_esp32_close(&ctx);
    close(board);
}

TEST(drives_the_unchanged_sampler)
{
    char path[64];
    int board = open_board(path, sizeof(path));
    sysmon_source src;
    sysmon_esp32_ctx ctx;
    CHECK_EQ_INT(sysmon_esp32_source_init(&src, &ctx, path), 0);
    sysmon_sampler s;
    sysmon_sampler_init(&s, &src);
    sysmon_snapshot snap;

    sysmon_frame f = frame_at(1000);
    send_frame(board, &f);
    CHECK_EQ_INT(wait_for_frame(&ctx), 1);
    CHECK_EQ_INT(sysmon_sample(&s, 1, &snap), 0);
    CHECK(!snap.cpu_valid);

    f = frame_at(2000);
    send_frame(board, &f);
    CHECK_EQ_INT(wait_for_frame(&ctx), 1);
    CHECK_EQ_INT(sysmon_sample(&s, 2, &snap), 0);
    CHECK(snap.cpu_valid);
    CHECK_NEAR(snap.cpu_percent, 25.0, 1e-9);

    /* The board restarted: its counters are back near zero. One sample
     * without a CPU figure, not a wrong one. */
    f = frame_at(100);
    send_frame(board, &f);
    CHECK_EQ_INT(wait_for_frame(&ctx), 1);
    CHECK_EQ_INT(sysmon_sample(&s, 3, &snap), 0);
    CHECK(!snap.cpu_valid);

    sysmon_esp32_close(&ctx);
    close(board);
}

TEST(skips_noise_and_damaged_frames)
{
    char path[64];
    int board = open_board(path, sizeof(path));
    sysmon_source src;
    sysmon_esp32_ctx ctx;
    CHECK_EQ_INT(sysmon_esp32_source_init(&src, &ctx, path), 0);

    char endless[2 * SYSMON_FRAME_MAX];
    memset(endless, '1', sizeof(endless) - 1);
    endless[0] = '$';
    endless[sizeof(endless) - 1] = '\0';

    send_text(board, "rst:0x1 (POWERON_RESET),boot:0x13\r\n"); /* boot log  */
    send_text(board, "$SM1,1,2,3,3,1,5*0000\n");               /* bad CRC   */
    send_text(board, "$SM1,1,2,$SM1,1");                       /* cut twice */
    send_text(board, endless);
    send_text(board, "\nI (31) boot: "); /* log text on the frame's line */
    sysmon_frame f = frame_at(7000);
    send_frame(board, &f);

    CHECK_EQ_INT(wait_for_frame(&ctx), 1);
    CHECK_EQ_INT(ctx.latest.uptime_ms, 7000);
    /* Bad CRC, the two cut frames and the endless one. */
    CHECK_EQ_INT(ctx.bad_frames, 4);

    sysmon_esp32_close(&ctx);
    close(board);
}

TEST(frame_split_across_reads)
{
    char path[64];
    int board = open_board(path, sizeof(path));
    sysmon_source src;
    sysmon_esp32_ctx ctx;
    CHECK_EQ_INT(sysmon_esp32_source_init(&src, &ctx, path), 0);

    sysmon_frame f = frame_at(1000);
    char buf[SYSMON_FRAME_MAX];
    int n = sysmon_frame_encode(&f, buf, sizeof(buf));
    CHECK_EQ_INT(write(board, buf, 10), 10);
    struct pollfd p = {.fd = ctx.fd, .events = POLLIN};
    CHECK_EQ_INT(poll(&p, 1, 5000), 1);
    CHECK_EQ_INT(sysmon_esp32_poll(&ctx), 0);
    send_text(board, buf + 10);
    CHECK(n > 10);
    CHECK_EQ_INT(wait_for_frame(&ctx), 1);
    CHECK_EQ_INT(ctx.bad_frames, 0);

    sysmon_esp32_close(&ctx);
    close(board);
}

TEST(silent_board_times_out)
{
    char path[64];
    int board = open_board(path, sizeof(path));
    sysmon_source src;
    sysmon_esp32_ctx ctx;
    CHECK_EQ_INT(sysmon_esp32_source_init(&src, &ctx, path), 0);
    ctx.stale_ms = 20;

    /* Nothing yet. */
    sysmon_cpu_times cpu;
    sysmon_mem_info mem;
    sysmon_load_avg load;
    double up;
    CHECK_EQ_INT(src.read_cpu(src.ctx, &cpu), -ETIMEDOUT);
    CHECK_EQ_INT(src.read_mem(src.ctx, &mem), -ETIMEDOUT);
    CHECK_EQ_INT(src.read_load(src.ctx, &load), -ETIMEDOUT);
    CHECK_EQ_INT(src.read_uptime(src.ctx, &up), -ETIMEDOUT);

    /* One frame, then silence: the old reading must not pass as current. */
    sysmon_frame f = frame_at(1000);
    send_frame(board, &f);
    CHECK_EQ_INT(wait_for_frame(&ctx), 1);
    const struct timespec nap = {.tv_nsec = 60 * 1000000L};
    nanosleep(&nap, NULL);
    CHECK_EQ_INT(src.read_cpu(src.ctx, &cpu), -ETIMEDOUT);

    sysmon_esp32_close(&ctx);
    close(board);
}

TEST(unplug_and_replug)
{
    char dir[] = "/tmp/sysmon-esp32-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    char link_path[64];
    snprintf(link_path, sizeof(link_path), "%s/tty", dir);

    /* A symlink plays the role of /dev/serial/by-id/... */
    char path[64];
    int board = open_board(path, sizeof(path));
    CHECK_EQ_INT(symlink(path, link_path), 0);
    sysmon_source src;
    sysmon_esp32_ctx ctx;
    CHECK_EQ_INT(sysmon_esp32_source_init(&src, &ctx, link_path), 0);
    ctx.stale_ms = 0;

    close(board);
    unlink(link_path);
    CHECK(wait_for_frame(&ctx) < 0);
    CHECK_EQ_INT(ctx.fd, -1);
    sysmon_cpu_times cpu;
    CHECK_EQ_INT(src.read_cpu(src.ctx, &cpu), -ENOENT);

    ctx.stale_ms = SYSMON_ESP32_STALE_MS;
    board = open_board(path, sizeof(path));
    CHECK_EQ_INT(symlink(path, link_path), 0);
    CHECK_EQ_INT(sysmon_esp32_poll(&ctx), 0); /* reopens */
    CHECK(ctx.fd >= 0);
    sysmon_frame f = frame_at(1000);
    send_frame(board, &f);
    CHECK_EQ_INT(wait_for_frame(&ctx), 1);
    CHECK_EQ_INT(src.read_cpu(src.ctx, &cpu), 0);

    sysmon_esp32_close(&ctx);
    sysmon_esp32_close(&ctx); /* twice is fine */
    close(board);
    unlink(link_path);
    rmdir(dir);
}

TEST(bad_paths_are_reported)
{
    static char long_path[PATH_MAX + 10];
    memset(long_path, 'a', sizeof(long_path) - 1);
    sysmon_source src;
    sysmon_esp32_ctx ctx;
    CHECK_EQ_INT(sysmon_esp32_source_init(&src, &ctx, long_path),
                 -ENAMETOOLONG);
    CHECK_EQ_INT(sysmon_esp32_source_init(&src, &ctx, "/nope/tty"), -ENOENT);
    CHECK_EQ_INT(sysmon_esp32_source_init(&src, &ctx, "/dev/null"), -ENOTTY);
    CHECK_EQ_INT(ctx.fd, -1);
}

int main(void)
{
    RUN(fills_all_four_callbacks);
    RUN(drives_the_unchanged_sampler);
    RUN(skips_noise_and_damaged_frames);
    RUN(frame_split_across_reads);
    RUN(silent_board_times_out);
    RUN(unplug_and_replug);
    RUN(bad_paths_are_reported);
    return minitest_report();
}
