/*
 * parse.h - pure parsers for the text formats of /proc files.
 *
 * "Pure" means these functions take a NUL-terminated string and fill a
 * struct. They do no I/O at all. That split (I/O in proc_source.c,
 * parsing here) is deliberate: the parsers can be unit tested with string
 * literals, including malformed input, without touching the filesystem.
 *
 * All functions return 0 on success or -EINVAL if the text does not have
 * the expected shape. On failure the output struct is left unchanged.
 */
#ifndef SYSMON_PARSE_H
#define SYSMON_PARSE_H

#include "sysmon.h"

/* Parse the aggregate "cpu ..." line at the top of /proc/stat. */
int sysmon_parse_stat(const char *text, sysmon_cpu_times *out);

/* Pick MemTotal and MemAvailable out of /proc/meminfo. */
int sysmon_parse_meminfo(const char *text, sysmon_mem_info *out);

/* Parse the three load averages at the start of /proc/loadavg. */
int sysmon_parse_loadavg(const char *text, sysmon_load_avg *out);

/* Parse the first number (seconds since boot) of /proc/uptime. */
int sysmon_parse_uptime(const char *text, double *out_seconds);

#endif /* SYSMON_PARSE_H */
