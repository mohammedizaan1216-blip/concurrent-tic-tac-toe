#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <poll.h>
#include <netdb.h>
#include <sys/socket.h>

/* Send all bytes, even if TCP accepts only part of a buffer. */
static int send_all(int fd, const char *buf, size_t len) {
    while (len > 0) {
        ssize_t n = send(fd, buf, len, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        buf += n;
        len -= (size_t)n;
    }
    return 0;
}

static int connect_to_server(const char *host, const char *port) {
    struct addrinfo hints = {0}, *results, *p;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    int err = getaddrinfo(host, port, &hints, &results);
    if (err != 0) {
        fprintf(stderr, "Address error: %s\n", gai_strerror(err));
        return -1;
    }
    int fd = -1;
    for (p = results; p != NULL; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) continue;
        if (connect(fd, p->ai_addr, p->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(results);
    return fd;
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "Usage: %s SERVER_IP PORT\n", argv[0]);
        return 1;
    }
    char *end;
    long port = strtol(argv[2], &end, 10);
    if (*end || port < 1 || port > 65535) {
        fprintf(stderr, "Invalid port.\n");
        return 1;
    }
    signal(SIGPIPE, SIG_IGN);
    int fd = connect_to_server(argv[1], argv[2]);
    if (fd < 0) {
        fprintf(stderr, "Could not connect to server.\n");
        return 1;
    }
    printf("Connected to %s:%s\n", argv[1], argv[2]);
    puts("Commands: NAME username, JOIN, CANCEL, BOARD, MOVE 1-9, QUIT");
    fflush(stdout);

    /* Monitor both the socket and keyboard so opponent updates arrive
       even while the user is not typing. */
    struct pollfd fds[2] = {{fd, POLLIN, 0}, {STDIN_FILENO, POLLIN, 0}};
    char buf[4096];
    int status = 0;
    for (;;) {
        int ready = poll(fds, 2, -1);
        if (ready < 0) {
            if (errno == EINTR) continue;
            perror("poll"); status = 1; break;
        }
        if (fds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            ssize_t n = recv(fd, buf, sizeof(buf), 0);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) {
                if (n < 0) { perror("recv"); status = 1; }
                else puts("Disconnected from server.");
                break;
            }
            fwrite(buf, 1, (size_t)n, stdout);
            fflush(stdout);
        }
        if (fds[0].revents & POLLNVAL) { status = 1; break; }
        if (fds[1].revents & (POLLIN | POLLHUP | POLLERR)) {
            ssize_t n = read(STDIN_FILENO, buf, sizeof(buf));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) {
                if (n < 0) { perror("read"); status = 1; }
                shutdown(fd, SHUT_WR);
                fds[1].fd = -1;
            } else if (send_all(fd, buf, (size_t)n) < 0) {
                perror("send"); status = 1; break;
            }
        }
        if (fds[1].revents & POLLNVAL) {
            shutdown(fd, SHUT_WR);
            fds[1].fd = -1;
        }
    }
    close(fd);
    return status;
}
