/*
 * notify.c - the sd_notify protocol in ~50 lines. See notify.h.
 *
 * The protocol is just: send one datagram of "KEY=VALUE" text to the
 * Unix socket named in $NOTIFY_SOCKET. Re-implementing it shows how thin
 * the systemd integration really is, and keeps the build dependency-free.
 */
#include "notify.h"

#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int sysmon_notify(const char *state)
{
    const char *path = getenv("NOTIFY_SOCKET");
    if (path == NULL || path[0] == '\0')
        return 0; /* not started by systemd with Type=notify: nothing to do */

    struct sockaddr_un addr;
    size_t len = strlen(path);
    if (len >= sizeof(addr.sun_path))
        return -ENAMETOOLONG;

    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path, path, len);

    /*
     * A leading '@' means a Linux "abstract" socket: it has no file on
     * disk, and its name starts with a NUL byte instead of '@'. Abstract
     * names are not NUL-terminated, so the address length must be exact.
     */
    if (path[0] == '@')
        addr.sun_path[0] = '\0';
    else if (path[0] != '/')
        return -EINVAL;

    socklen_t alen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + len);

    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -errno;

    ssize_t w = sendto(fd, state, strlen(state), MSG_NOSIGNAL,
                       (struct sockaddr *)&addr, alen);
    int err = (w < 0) ? errno : 0;
    close(fd);
    return -err;
}

uint64_t sysmon_watchdog_usec(void)
{
    const char *usec = getenv("WATCHDOG_USEC");
    if (usec == NULL)
        return 0;

    /* If WATCHDOG_PID is set, the watchdog is meant for that process
     * only (it may have been inherited from a parent). */
    const char *pid = getenv("WATCHDOG_PID");
    if (pid != NULL && strtol(pid, NULL, 10) != (long)getpid())
        return 0;

    char *end = NULL;
    errno = 0;
    unsigned long long v = strtoull(usec, &end, 10);
    if (errno != 0 || end == usec || *end != '\0')
        return 0;
    return (uint64_t)v;
}
