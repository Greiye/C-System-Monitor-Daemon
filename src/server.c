/*
 * server.c - Unix domain socket server. See server.h for the protocol.
 */
#define _GNU_SOURCE /* accept4(), SOCK_NONBLOCK, SOCK_CLOEXEC */
#include "server.h"

#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

int sysmon_server_open(sysmon_server *srv, const char *path)
{
    struct sockaddr_un addr;
    size_t len = strlen(path);

    srv->listen_fd = -1;
    srv->path[0] = '\0';

    /* sun_path is a fixed 108-byte array on Linux, NUL included. */
    if (len == 0 || len >= sizeof(addr.sun_path) || len >= sizeof(srv->path))
        return -ENAMETOOLONG;

    /*
     * If a previous run crashed, its socket file is still on disk and
     * bind() would fail with EADDRINUSE. Remove it, but only if it really
     * is a socket: never unlink a regular file someone pointed us at.
     */
    struct stat st;
    if (lstat(path, &st) == 0) {
        if (!S_ISSOCK(st.st_mode))
            return -EEXIST;
        if (unlink(path) != 0)
            return -errno;
    }

    /*
     * SOCK_NONBLOCK: accept() returns EAGAIN instead of hanging when no
     *                client is waiting, so poll() stays in charge.
     * SOCK_CLOEXEC:  do not leak the fd into any exec'd child.
     */
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -errno;

    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path, path, len + 1);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
        /* Owner and group may read; nobody else. With systemd the group
         * is set by the unit, see systemd/sysmon.service. */
        chmod(path, 0660) != 0 || listen(fd, 16) != 0) {
        int err = errno;
        close(fd);
        unlink(path);
        return -err;
    }

    srv->listen_fd = fd;
    memcpy(srv->path, path, len + 1);
    return 0;
}

int sysmon_server_serve(sysmon_server *srv, const char *payload, size_t len)
{
    int served = 0;

    /* Several clients may have queued up since the last poll(), so keep
     * accepting until the kernel says there are none left (EAGAIN). */
    for (;;) {
        int c =
            accept4(srv->listen_fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (c < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                return served;
            if (errno == EINTR || errno == ECONNABORTED)
                continue; /* transient: try the next client */
            return -errno;
        }

        /*
         * The payload is a few hundred bytes and the socket buffer of a
         * brand-new connection is far larger, so one send() normally
         * writes it all. If it does not (EAGAIN, short write), we drop
         * that client rather than block the daemon on a slow reader.
         *
         * MSG_NOSIGNAL: if the client already hung up, return EPIPE
         * instead of raising SIGPIPE, which would kill the process.
         */
        ssize_t w = send(c, payload, len, MSG_NOSIGNAL);
        if (w == (ssize_t)len)
            served++;
        close(c);
    }
}

void sysmon_server_close(sysmon_server *srv)
{
    if (srv->listen_fd >= 0) {
        close(srv->listen_fd);
        srv->listen_fd = -1;
    }
    if (srv->path[0] != '\0') {
        unlink(srv->path);
        srv->path[0] = '\0';
    }
}
