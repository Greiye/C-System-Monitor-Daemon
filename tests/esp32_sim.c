/*
 * esp32_sim.c - a simulated ESP32 board on a pseudo-terminal.
 *
 * Usage: esp32_sim LINK
 *   Creates the symlink LINK to a new pty and plays a board on it until
 *   killed. Point the daemon at it:  sysmond --esp32 LINK
 *
 * What is real: the pty is a genuine Linux terminal device, and the CPU
 * accounting (cpu_track.c) and the wire format (frame.c) are the files the
 * firmware is built from. What is made up: the FreeRTOS numbers fed into
 * them. The simulated board has two cores that are exactly 25 % busy, and
 * its 32-bit run-time clock wraps shortly after the start.
 *
 * For the actual firmware image on an emulated chip, see
 * firmware/esp32/qemu_test.sh.
 */
#define _GNU_SOURCE /* posix_openpt() and friends */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "cpu_track.h"
#include "frame.h"

/* Each frame covers 500 ms of board time, as in the firmware, but is sent
 * every 100 ms so that tests are quick. */
enum { BOARD_MS = 500, SEND_MS = 100, CORES = 2 };

static int die(const char *what)
{
    fprintf(stderr, "esp32_sim: %s: %s\n", what, strerror(errno));
    return 1;
}

/* Like a UART: what nobody reads in time is lost, the board never waits. */
static int send_line(int fd, const char *s)
{
    if (write(fd, s, strlen(s)) < 0 && errno != EAGAIN)
        return -1;
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "Usage: %s LINK\n", argv[0]);
        return 2;
    }

    char path[64];
    int fd = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0 || grantpt(fd) != 0 || unlockpt(fd) != 0 ||
        ptsname_r(fd, path, sizeof(path)) != 0)
        return die("pty");

    /* Hold the daemon's end open too, so the line survives a restart of the
     * daemon, and switch off echo until the daemon configures the port. */
    int hold = open(path, O_RDWR | O_NOCTTY);
    struct termios tio;
    if (hold < 0 || tcgetattr(hold, &tio) != 0)
        return die(path);
    cfmakeraw(&tio);
    if (tcsetattr(hold, TCSANOW, &tio) != 0)
        return die(path);

    unlink(argv[1]); /* left over from an earlier run */
    if (symlink(path, argv[1]) != 0)
        return die(argv[1]);

    /* What a real board prints on the same wire before the firmware runs. */
    if (send_line(fd, "rst:0x1 (POWERON_RESET),boot:0x13\r\n") != 0)
        return die("write");

    cpu_track cpu = {0};
    uint32_t clock = UINT32_MAX - 2000000; /* wraps after 2 s of board time */
    uint32_t idle[CORES] = {clock, clock};
    uint64_t uptime_ms = 0;
    cpu_track_update(&cpu, clock, idle, CORES);

    for (unsigned long i = 0;; i++) {
        clock += BOARD_MS * 1000;
        idle[0] += BOARD_MS * 1000;     /* core 0: idle     */
        idle[1] += BOARD_MS * 1000 / 2; /* core 1: 50 % busy */
        uptime_ms += BOARD_MS;
        cpu_track_update(&cpu, clock, idle, CORES);

        const sysmon_frame f = {.busy_us = cpu.busy_us,
                                .idle_us = cpu.idle_us,
                                .mem_total = 320 * 1024,
                                .mem_free = 200 * 1024,
                                .ready_tasks = 1,
                                .uptime_ms = uptime_ms};
        char line[SYSMON_FRAME_MAX];
        if (sysmon_frame_encode(&f, line, sizeof(line)) < 0)
            return die("encode");
        if (i % 5 == 4)
            line[8] = '#'; /* line noise: the daemon must drop this one */
        if (send_line(fd, line) != 0)
            return die("write");

        const struct timespec nap = {.tv_nsec = SEND_MS * 1000000L};
        nanosleep(&nap, NULL);
    }
}
