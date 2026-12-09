#ifndef COMMON_H
#define COMMON_H
#include <errno.h>
#include <sys/socket.h>
#include <unistd.h>
#include <stddef.h>

static int read_line(int fd, char *buf, size_t cap) {
    size_t n = 0;
    int bad = 0;
    for (;;) {
        char c;
        ssize_t r = recv(fd, &c, 1, 0);
        if (r == 0) {
            return n || bad ? -2 : 0;
        }
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (c == '\n') {
            buf[n] = 0;
            return bad ? -2 : 1;
        }
        if (!c || n + 1 >= cap) {
            bad = 1;
        }
        if (!bad) {
            buf[n++] = c;
        }
    }
}
static int send_all(int fd, const char *p, size_t n) {
    while (n) {
        ssize_t r = send(fd, p, n, 0);
        if (r < 0 && errno == EINTR) {
            continue;
        }
        if (r <= 0) {
            return -1;
        }
        p += r;
        n -= (size_t)r;
    }
    return 0;
}
#endif
