/*
 * config.h - command-line options for sysmond.
 *
 * Parsing lives in its own file (instead of inside main) so it can be
 * unit tested: tests build an argv array and check the resulting struct.
 */
#ifndef SYSMON_CONFIG_H
#define SYSMON_CONFIG_H

#include <stdbool.h>

#include "format.h"

#define SYSMON_DEFAULT_SOCKET "/run/sysmon/sysmon.sock"
#define SYSMON_DEFAULT_PROC "/proc"

typedef struct {
    unsigned interval_s;     /* seconds between samples, 1..3600         */
    const char *socket_path; /* NULL = no socket server                  */
    const char *log_path;    /* NULL = log to stdout (journald captures) */
    const char *proc_root;   /* where to read /proc files from           */
    const char *esp32_dev;   /* serial port of an ESP32, NULL = use /proc */
    sysmon_format format;    /* text or json, for log and socket alike   */
    unsigned long count;     /* stop after N samples, 0 = run forever    */
    bool show_help;
    bool show_version;
} sysmon_config;

/* Fill `cfg` with the defaults listed in --help. */
void sysmon_config_defaults(sysmon_config *cfg);

/*
 * Parse argv into cfg (which should hold defaults first).
 * Returns 0 on success or -EINVAL with a message already printed to
 * stderr. The strings in cfg point into argv; they are not copied.
 */
int sysmon_config_parse(sysmon_config *cfg, int argc, char **argv);

/* Print usage text to `out` (a FILE *, kept void * to avoid <stdio.h>). */
void sysmon_config_usage(void *out, const char *prog);

#endif /* SYSMON_CONFIG_H */
