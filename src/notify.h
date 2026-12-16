/*
 * notify.h - a minimal sd_notify() so the daemon can talk to systemd
 * without linking libsystemd.
 *
 * systemd passes the address of a datagram socket in $NOTIFY_SOCKET when
 * the unit has Type=notify. Sending "READY=1" there tells systemd the
 * service finished starting; "WATCHDOG=1" pets the watchdog; "STOPPING=1"
 * says a clean shutdown has begun. When $NOTIFY_SOCKET is unset (running
 * by hand, in tests) every call is a harmless no-op.
 */
#ifndef SYSMON_NOTIFY_H
#define SYSMON_NOTIFY_H

#include <stdint.h>

/* Send `state` (e.g. "READY=1") to systemd. 0, or a negative errno. */
int sysmon_notify(const char *state);

/*
 * Watchdog interval requested by systemd ($WATCHDOG_USEC), in
 * microseconds, or 0 if the watchdog is off. Honours $WATCHDOG_PID.
 */
uint64_t sysmon_watchdog_usec(void);

#endif /* SYSMON_NOTIFY_H */
