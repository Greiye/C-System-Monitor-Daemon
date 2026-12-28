/*
 * sysmond.c - the daemon: main() and the event loop.
 *
 * Shape of the program
 * --------------------
 *   parse options -> set up signals -> open socket -> tell systemd READY
 *   loop:
 *     ppoll() on the listening socket, with a timeout = time to next sample
 *     - timeout expired  -> take a sample, log it, keep it for clients
 *     - socket readable  -> send the latest sample to each waiting client
 *     - serial readable  -> (--esp32) take in the board's newest frame
 *     - signal arrived   -> SIGTERM/SIGINT: leave the loop; SIGHUP: reopen log
 *   tell systemd STOPPING -> close socket -> exit 0
 *
 * It is single-threaded on purpose. One thread plus poll() has no locks,
 * no data races and is easy to reason about. See docs/adr/0001-design.md.
 *
 * Why not fork() into the background ("daemonize")? Under systemd that
 * is the wrong thing to do: systemd already runs us in the background,
 * captures stdout into the journal and tracks our PID. Modern daemons
 * stay in the foreground and let the service manager do the rest.
 */
#define _GNU_SOURCE /* ppoll() */
#include <errno.h>
#include <inttypes.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "config.h"
#include "esp32_source.h"
#include "format.h"
#include "metrics.h"
#include "notify.h"
#include "proc_source.h"
#include "server.h"

#ifndef SYSMON_VERSION
#define SYSMON_VERSION "dev"
#endif

/*
 * Signal handlers may only touch `volatile sig_atomic_t` variables (and
 * call async-signal-safe functions). They just raise a flag; the real
 * work happens back in the main loop, outside the handler.
 */
static volatile sig_atomic_t g_stop = 0;
static volatile sig_atomic_t g_reopen_log = 0;

static void on_signal(int sig)
{
    if (sig == SIGHUP)
        g_reopen_log = 1;
    else
        g_stop = 1;
}

/*
 * Install handlers and BLOCK the signals. They stay blocked everywhere
 * except inside ppoll(), which atomically swaps in `*poll_mask` (with the
 * signals unblocked) for the duration of the wait.
 *
 * This closes a classic race: with plain poll(), a SIGTERM that lands
 * after we checked g_stop but before poll() starts would be noticed only
 * when the timeout expires. ppoll() makes "unblock + wait" one step.
 */
static int setup_signals(sigset_t *poll_mask)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    /* No SA_RESTART: we want ppoll() to return EINTR when a signal hits. */

    if (sigaction(SIGTERM, &sa, NULL) != 0 ||
        sigaction(SIGINT, &sa, NULL) != 0 || sigaction(SIGHUP, &sa, NULL) != 0)
        return -errno;

    /* A client hanging up mid-send must not kill us. send() also uses
     * MSG_NOSIGNAL, this is belt and braces. */
    signal(SIGPIPE, SIG_IGN);

    sigset_t block;
    sigemptyset(&block);
    sigaddset(&block, SIGTERM);
    sigaddset(&block, SIGINT);
    sigaddset(&block, SIGHUP);
    if (sigprocmask(SIG_BLOCK, &block, poll_mask) != 0)
        return -errno;

    /* poll_mask now holds the OLD mask, i.e. the one without our three
     * signals blocked; that is exactly what ppoll should wait with. */
    return 0;
}

/* Monotonic clock in milliseconds. Never jumps when the wall clock is set
 * (NTP, DST), which makes it the right clock for scheduling. */
static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Open the log destination. NULL path means stdout. */
static FILE *open_log(const char *path)
{
    if (path == NULL)
        return stdout;
    /* "e" = O_CLOEXEC (glibc extension). Append so rotation is safe. */
    FILE *f = fopen(path, "ae");
    if (f == NULL)
        fprintf(stderr, "sysmond: cannot open log %s: %s\n", path,
                strerror(errno));
    return f;
}

/* Storage for whichever platform layer the options select. */
typedef struct {
    sysmon_proc_ctx proc;
    sysmon_esp32_ctx esp32;
} source_storage;

/* Wire up the platform layer: Linux /proc, or a board on a serial port. */
static int open_source(const sysmon_config *cfg, sysmon_source *src,
                       source_storage *st)
{
    int rc;
    st->esp32.fd = -1;
    if (cfg->esp32_dev != NULL) {
        rc = sysmon_esp32_source_init(src, &st->esp32, cfg->esp32_dev);
        if (rc != 0)
            fprintf(stderr, "sysmond: esp32 %s: %s\n", cfg->esp32_dev,
                    strerror(-rc));
    } else {
        rc = sysmon_proc_source_init(src, &st->proc, cfg->proc_root);
        if (rc != 0)
            fprintf(stderr, "sysmond: proc root: %s\n", strerror(-rc));
    }
    return rc;
}

static int run(const sysmon_config *cfg)
{
    sigset_t poll_mask;
    int rc = setup_signals(&poll_mask);
    if (rc != 0) {
        fprintf(stderr, "sysmond: signals: %s\n", strerror(-rc));
        return 1;
    }

    sysmon_source src;
    source_storage storage;
    if (open_source(cfg, &src, &storage) != 0)
        return 1;
    sysmon_sampler sampler;
    sysmon_sampler_init(&sampler, &src);

    FILE *log = open_log(cfg->log_path);
    if (log == NULL) {
        sysmon_esp32_close(&storage.esp32);
        return 1;
    }

    sysmon_server srv = {.listen_fd = -1, .path = ""};
    if (cfg->socket_path != NULL) {
        rc = sysmon_server_open(&srv, cfg->socket_path);
        if (rc != 0) {
            fprintf(stderr, "sysmond: socket %s: %s\n", cfg->socket_path,
                    strerror(-rc));
            if (log != stdout)
                fclose(log);
            sysmon_esp32_close(&storage.esp32);
            return 1;
        }
    }

    /* Ping the watchdog at half its period, a common safety margin. */
    int64_t wd_ms = (int64_t)(sysmon_watchdog_usec() / 1000) / 2;
    int64_t next_wd = now_ms();

    sysmon_notify("READY=1");

    /* Latest rendered sample, served to socket clients. Before the first
     * sample succeeds, clients get an empty response. */
    char latest[512] = "";
    size_t latest_len = 0;

    const int64_t interval_ms = (int64_t)cfg->interval_s * 1000;
    int64_t next_sample = now_ms(); /* first sample immediately */
    if (cfg->esp32_dev != NULL) {
        /* A board needs a moment to send its first frame. The loop samples
         * as soon as one arrives; this is only the deadline for giving up
         * and logging that it is silent. */
        next_sample += interval_ms < SYSMON_ESP32_STALE_MS
                           ? interval_ms
                           : SYSMON_ESP32_STALE_MS;
    }
    unsigned long taken = 0;
    int exit_code = 0;

    while (!g_stop) {
        int64_t now = now_ms();

        if (now >= next_sample) {
            sysmon_snapshot snap;
            rc = sysmon_sample(&sampler, (int64_t)time(NULL), &snap);
            if (rc == 0) {
                int n = sysmon_format_snapshot(&snap, cfg->format, latest,
                                               sizeof(latest));
                if (n > 0) {
                    latest_len = (size_t)n;
                    fputs(latest, log);
                    fflush(log); /* so journald / tail -f see it now */
                }
            } else {
                /* Keep running: a transient read error should not take the
                 * service down. The previous sample stays available. */
                fprintf(stderr, "sysmond: sample failed: %s\n", strerror(-rc));
            }

            taken++;
            if (cfg->count != 0 && taken >= cfg->count)
                break;

            /* Schedule from the previous deadline, not from "now", so the
             * cadence does not drift. If we fell far behind (machine was
             * suspended), skip ahead instead of firing a burst. */
            next_sample += interval_ms;
            if (next_sample <= now)
                next_sample = now + interval_ms;
        }

        if (wd_ms > 0 && now >= next_wd) {
            sysmon_notify("WATCHDOG=1");
            next_wd = now + wd_ms;
        }

        /* Sleep until the earliest of: next sample, next watchdog ping. */
        int64_t wake = next_sample;
        if (wd_ms > 0 && next_wd < wake)
            wake = next_wd;
        int64_t wait = wake - now_ms();
        if (wait < 0)
            wait = 0;
        struct timespec timeout = {.tv_sec = (time_t)(wait / 1000),
                                   .tv_nsec = (long)(wait % 1000) * 1000000L};

        struct pollfd pfd[] = {
            {.fd = srv.listen_fd, .events = POLLIN},
            {.fd = storage.esp32.fd, .events = POLLIN},
        };
        /* A negative fd is ignored by poll, so "no socket" and "no board"
         * just work. */
        int pr = ppoll(pfd, sizeof(pfd) / sizeof(pfd[0]), &timeout, &poll_mask);
        if (pr < 0) {
            if (errno == EINTR) {
                /* A signal ran its handler. Act on the flags. */
                if (g_reopen_log && cfg->log_path != NULL) {
                    g_reopen_log = 0;
                    FILE *nl = open_log(cfg->log_path);
                    if (nl != NULL) {
                        fclose(log);
                        log = nl;
                    }
                }
                g_reopen_log = 0;
                continue;
            }
            fprintf(stderr, "sysmond: ppoll: %s\n", strerror(errno));
            exit_code = 1;
            break;
        }
        if (pfd[0].revents & POLLIN)
            sysmon_server_serve(&srv, latest, latest_len);
        /* Any event, not only POLLIN: a hang-up must close the port, or
         * ppoll() would keep reporting it without ever sleeping. The next
         * sample reports the error and tries to reopen the device. */
        if (pfd[1].revents != 0 && sysmon_esp32_poll(&storage.esp32) > 0 &&
            taken == 0)
            next_sample = now_ms();
    }

    sysmon_notify("STOPPING=1");
    sysmon_server_close(&srv);
    sysmon_esp32_close(&storage.esp32);
    if (log != stdout)
        fclose(log);
    return exit_code;
}

int main(int argc, char **argv)
{
    sysmon_config cfg;
    sysmon_config_defaults(&cfg);

    if (sysmon_config_parse(&cfg, argc, argv) != 0) {
        sysmon_config_usage(stderr, argv[0]);
        return 2; /* conventional exit code for bad usage */
    }
    if (cfg.show_help) {
        sysmon_config_usage(stdout, argv[0]);
        return 0;
    }
    if (cfg.show_version) {
        printf("sysmond %s\n", SYSMON_VERSION);
        return 0;
    }
    return run(&cfg);
}
