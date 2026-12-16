/*
 * test_server.c - the Unix socket server, end to end inside one process.
 *
 * A client socket connects (the kernel queues it in the listen backlog
 * even though nobody has called accept() yet), then serve() accepts it
 * and writes the payload, and the client reads it back.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "minitest.h"
#include "server.h"

static char g_dir[] = "/tmp/sysmon-test-XXXXXX";
static char g_sock[256];

static int connect_client(const char *path)
{
    struct sockaddr_un a;
    size_t len = strlen(path);
    if (len >= sizeof(a.sun_path))
        return -1;
    memset(&a, 0, sizeof(a));
    a.sun_family = AF_UNIX;
    memcpy(a.sun_path, path, len + 1);
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static ssize_t read_all(int fd, char *buf, size_t size)
{
    size_t used = 0;
    for (;;) {
        ssize_t r = read(fd, buf + used, size - 1 - used);
        if (r <= 0)
            break;
        used += (size_t)r;
    }
    buf[used] = '\0';
    return (ssize_t)used;
}

TEST(serves_payload_to_two_clients)
{
    sysmon_server srv;
    CHECK_EQ_INT(sysmon_server_open(&srv, g_sock), 0);

    struct stat st;
    CHECK_EQ_INT(stat(g_sock, &st), 0);
    CHECK_EQ_INT(st.st_mode & 0777, 0660);

    int c1 = connect_client(g_sock);
    int c2 = connect_client(g_sock);
    CHECK(c1 >= 0 && c2 >= 0);

    const char *msg = "hello sysmon\n";
    CHECK_EQ_INT(sysmon_server_serve(&srv, msg, strlen(msg)), 2);

    char buf[64];
    CHECK_EQ_INT(read_all(c1, buf, sizeof(buf)), (ssize_t)strlen(msg));
    CHECK(strcmp(buf, msg) == 0);
    CHECK_EQ_INT(read_all(c2, buf, sizeof(buf)), (ssize_t)strlen(msg));
    close(c1);
    close(c2);

    /* Nobody waiting: serve returns 0 immediately instead of blocking. */
    CHECK_EQ_INT(sysmon_server_serve(&srv, msg, strlen(msg)), 0);

    sysmon_server_close(&srv);
    CHECK(access(g_sock, F_OK) != 0); /* socket file removed */
    sysmon_server_close(&srv);        /* second close is harmless */
}

TEST(client_that_hung_up_does_not_kill_us)
{
    sysmon_server srv;
    CHECK_EQ_INT(sysmon_server_open(&srv, g_sock), 0);
    int c = connect_client(g_sock);
    CHECK(c >= 0);
    close(c); /* gone before we write: would be SIGPIPE without NOSIGNAL */
    CHECK(sysmon_server_serve(&srv, "x\n", 2) >= 0);
    sysmon_server_close(&srv);
}

TEST(replaces_stale_socket)
{
    sysmon_server a, b;
    CHECK_EQ_INT(sysmon_server_open(&a, g_sock), 0);
    /* Simulate a crash: close the fd but leave the file on disk. */
    close(a.listen_fd);
    CHECK_EQ_INT(access(g_sock, F_OK), 0);
    CHECK_EQ_INT(sysmon_server_open(&b, g_sock), 0);
    sysmon_server_close(&b);
}

TEST(refuses_to_delete_a_regular_file)
{
    int fd = open(g_sock, O_CREAT | O_WRONLY, 0600);
    CHECK(fd >= 0);
    close(fd);
    sysmon_server srv;
    CHECK_EQ_INT(sysmon_server_open(&srv, g_sock), -EEXIST);
    CHECK_EQ_INT(access(g_sock, F_OK), 0); /* still there */
    unlink(g_sock);
}

TEST(path_too_long)
{
    char path[200];
    memset(path, 'p', sizeof(path) - 1);
    path[sizeof(path) - 1] = '\0';
    sysmon_server srv;
    CHECK_EQ_INT(sysmon_server_open(&srv, path), -ENAMETOOLONG);
    CHECK_EQ_INT(sysmon_server_open(&srv, ""), -ENAMETOOLONG);
}

int main(void)
{
    if (mkdtemp(g_dir) == NULL) {
        perror("mkdtemp");
        return 1;
    }
    snprintf(g_sock, sizeof(g_sock), "%s/s.sock", g_dir);

    RUN(serves_payload_to_two_clients);
    RUN(client_that_hung_up_does_not_kill_us);
    RUN(replaces_stale_socket);
    RUN(refuses_to_delete_a_regular_file);
    RUN(path_too_long);

    unlink(g_sock);
    rmdir(g_dir);
    return minitest_report();
}
