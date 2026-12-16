/*
 * format.h - render a snapshot as text for logs and socket clients.
 *
 * Two formats:
 *   SYSMON_FMT_TEXT  key=value pairs on one line; easy for humans and grep
 *   SYSMON_FMT_JSON  one JSON object per line ("JSON Lines"); easy for
 *                    tools such as jq, Vector or a web dashboard
 *
 * Both write into a caller-supplied buffer. No malloc, so the same code
 * can run on a microcontroller with a fixed memory budget.
 */
#ifndef SYSMON_FORMAT_H
#define SYSMON_FORMAT_H

#include <stddef.h>

#include "sysmon.h"

typedef enum { SYSMON_FMT_TEXT = 0, SYSMON_FMT_JSON = 1 } sysmon_format;

/*
 * Write `snap` into buf (always NUL-terminated if bufsize > 0), ending in
 * a newline. Returns the length written, or -ENOSPC if it did not fit.
 */
int sysmon_format_snapshot(const sysmon_snapshot *snap, sysmon_format fmt,
                           char *buf, size_t bufsize);

/* "text" -> SYSMON_FMT_TEXT, "json" -> SYSMON_FMT_JSON. 0 or -EINVAL. */
int sysmon_format_from_string(const char *name, sysmon_format *out);

#endif /* SYSMON_FORMAT_H */
