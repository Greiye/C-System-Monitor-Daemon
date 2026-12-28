/*
 * config.c - getopt_long() based option parsing. See config.h.
 */
#include "config.h"

#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>

void sysmon_config_defaults(sysmon_config *cfg)
{
    cfg->interval_s = 5;
    cfg->socket_path = SYSMON_DEFAULT_SOCKET;
    cfg->log_path = NULL;
    cfg->proc_root = SYSMON_DEFAULT_PROC;
    cfg->esp32_dev = NULL;
    cfg->format = SYSMON_FMT_TEXT;
    cfg->count = 0;
    cfg->show_help = false;
    cfg->show_version = false;
}

void sysmon_config_usage(void *out, const char *prog)
{
    fprintf(
        (FILE *)out,
        "Usage: %s [options]\n"
        "Sample CPU, memory, load and uptime; log them and serve the\n"
        "latest reading on a Unix socket.\n"
        "\n"
        "  -i, --interval SEC    seconds between samples (1-3600, default 5)\n"
        "  -s, --socket PATH     socket path (default %s)\n"
        "  -S, --no-socket       do not open a socket\n"
        "  -l, --log PATH        append samples to PATH (default stdout);\n"
        "                        SIGHUP reopens it, for logrotate\n"
        "  -f, --format FMT      text or json (default text)\n"
        "  -r, --proc-root DIR   read /proc files from DIR (default /proc)\n"
        "  -e, --esp32 DEV       read an ESP32 board on serial port DEV\n"
        "                        instead of this machine's /proc\n"
        "  -n, --count N         exit after N samples (default 0 = forever)\n"
        "  -h, --help            show this help\n"
        "  -V, --version         show the version\n",
        prog, SYSMON_DEFAULT_SOCKET);
}

/* Strict unsigned parse: the whole string must be a number in [lo, hi]. */
static int parse_ulong(const char *s, unsigned long lo, unsigned long hi,
                       unsigned long *out)
{
    char *end = NULL;
    if (s[0] < '0' || s[0] > '9')
        return -EINVAL; /* rejects "", "-1", " 5" */
    errno = 0;
    unsigned long v = strtoul(s, &end, 10);
    if (errno != 0 || *end != '\0' || v < lo || v > hi)
        return -EINVAL;
    *out = v;
    return 0;
}

int sysmon_config_parse(sysmon_config *cfg, int argc, char **argv)
{
    static const struct option longopts[] = {
        {"interval", required_argument, NULL, 'i'},
        {"socket", required_argument, NULL, 's'},
        {"no-socket", no_argument, NULL, 'S'},
        {"log", required_argument, NULL, 'l'},
        {"format", required_argument, NULL, 'f'},
        {"proc-root", required_argument, NULL, 'r'},
        {"esp32", required_argument, NULL, 'e'},
        {"count", required_argument, NULL, 'n'},
        {"help", no_argument, NULL, 'h'},
        {"version", no_argument, NULL, 'V'},
        {NULL, 0, NULL, 0},
    };

    /*
     * getopt keeps its position in the global `optind`. Setting it to 0
     * (a GNU extension) fully resets getopt, which matters when parse is
     * called more than once in the same process, as the tests do.
     */
    optind = 0;
    opterr = 1; /* let getopt print "unrecognized option" for us */

    int c;
    unsigned long v;
    while ((c = getopt_long(argc, argv, "i:s:Sl:f:r:e:n:hV", longopts,
                            NULL)) != -1) {
        switch (c) {
        case 'i':
            if (parse_ulong(optarg, 1, 3600, &v) != 0) {
                fprintf(stderr, "invalid --interval '%s' (1-3600)\n", optarg);
                return -EINVAL;
            }
            cfg->interval_s = (unsigned)v;
            break;
        case 's':
            cfg->socket_path = optarg;
            break;
        case 'S':
            cfg->socket_path = NULL;
            break;
        case 'l':
            cfg->log_path = optarg;
            break;
        case 'f':
            if (sysmon_format_from_string(optarg, &cfg->format) != 0) {
                fprintf(stderr, "invalid --format '%s' (text|json)\n", optarg);
                return -EINVAL;
            }
            break;
        case 'r':
            cfg->proc_root = optarg;
            break;
        case 'e':
            cfg->esp32_dev = optarg;
            break;
        case 'n':
            if (parse_ulong(optarg, 0, 1000000000UL, &v) != 0) {
                fprintf(stderr, "invalid --count '%s'\n", optarg);
                return -EINVAL;
            }
            cfg->count = v;
            break;
        case 'h':
            cfg->show_help = true;
            break;
        case 'V':
            cfg->show_version = true;
            break;
        default: /* '?' : getopt already printed the reason */
            return -EINVAL;
        }
    }

    if (optind < argc) {
        fprintf(stderr, "unexpected argument '%s'\n", argv[optind]);
        return -EINVAL;
    }
    return 0;
}
