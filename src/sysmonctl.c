/*
 * sysmonctl.c - tiny client: connect to sysmond's socket and print what
 * it sends. Equivalent to `nc -U PATH`, but always available.
 *
 *   sysmonctl                      # default socket
 *   sysmonctl /tmp/sysmon.sock     # explicit path
 *
 * Exit codes: 0 ok, 1 connect/read error, 2 bad usage.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "config.h" /* SYSMON_DEFAULT_SOCKET */

int main(int argc, char **argv)
{
    if (argc > 2 || (argc == 2 && (strcmp(argv[1], "-h") == 0 ||
                                   strcmp(argv[1], "--help") == 0))) {
        fprintf(stderr, "Usage: %s [SOCKET_PATH]\n", argv[0]);
        return 2;
    }
    const char *path = argc == 2 ? argv[1] : SYSMON_DEFAULT_SOCKET;

    struct sockaddr_un addr;
    size_t len = strlen(path);
    if (len >= sizeof(addr.sun_path)) {
        fprintf(stderr, "sysmonctl: path too long\n");
        return 2;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path, path, len + 1);

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        fprintf(stderr, "sysmonctl: %s: %s\n", path, strerror(errno));
        if (fd >= 0)
            close(fd);
        return 1;
    }

    /* The server writes one line and closes: read until EOF. */
    char buf[1024];
    for (;;) {
        ssize_t r = read(fd, buf, sizeof(buf));
        if (r < 0 && errno == EINTR)
            continue;
        if (r < 0) {
            fprintf(stderr, "sysmonctl: read: %s\n", strerror(errno));
            close(fd);
            return 1;
        }
        if (r == 0)
            break;
        fwrite(buf, 1, (size_t)r, stdout);
    }
    close(fd);
    return 0;
}
