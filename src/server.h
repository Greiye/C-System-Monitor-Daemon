/*
 * server.h - a tiny Unix domain socket server.
 *
 * Protocol (deliberately minimal): a client connects, the server writes
 * the latest snapshot as one line, then closes the connection. There is
 * no request to parse, so there is nothing for a client to get wrong and
 * no parser to attack. `nc -U /run/sysmon/sysmon.sock` or the bundled
 * `sysmonctl` tool are enough to read it.
 *
 * Why a Unix socket and not TCP/HTTP? See docs/adr/0001-design.md.
 */
#ifndef SYSMON_SERVER_H
#define SYSMON_SERVER_H

#include <stddef.h>

typedef struct {
    int listen_fd;  /* -1 when not listening */
    char path[108]; /* sizeof(sockaddr_un.sun_path) on Linux */
} sysmon_server;

/*
 * Create, bind and listen on `path`. A stale socket file left by a
 * crashed previous run is removed first. The listening socket is
 * non-blocking so the main loop's poll() stays in control.
 * Returns 0 or a negative errno (-ENAMETOOLONG if the path is too long).
 */
int sysmon_server_open(sysmon_server *srv, const char *path);

/*
 * Accept every pending client and send each one `payload`.
 * Call this when poll() reports the listening fd readable.
 * Returns the number of clients served, or a negative errno.
 */
int sysmon_server_serve(sysmon_server *srv, const char *payload, size_t len);

/* Close the socket and unlink the socket file. Safe to call twice. */
void sysmon_server_close(sysmon_server *srv);

#endif /* SYSMON_SERVER_H */
