/*
 * Periodic timer integrated with an epoll event loop, with no sleep loop.
 * Build: musl-gcc -static -O2 -Wall -Wextra -Werror -o timerfddemo timerfddemo.c
 */
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/epoll.h>
#include <sys/timerfd.h>
#include <unistd.h>

static void check(int success, const char *operation)
{
    if (!success) {
        perror(operation);
        exit(EXIT_FAILURE);
    }
}

int main(void)
{
    int fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    check(fd >= 0, "timerfd_create");
    int ep = epoll_create1(EPOLL_CLOEXEC);
    check(ep >= 0, "epoll_create1");

    struct epoll_event event = { .events = EPOLLIN, .data.fd = fd };
    check(epoll_ctl(ep, EPOLL_CTL_ADD, fd, &event) == 0, "epoll_ctl");

    struct itimerspec timer = {
        .it_value = { .tv_sec = 1 },
        .it_interval = { .tv_sec = 1 },
    };
    check(timerfd_settime(fd, 0, &timer, NULL) == 0, "timerfd_settime");

    uint64_t total = 0;
    while (total < 5) {
        int result = epoll_pwait(ep, &event, 1, 3000, NULL);
        check(result >= 0, "epoll_pwait");
        if (result == 0) {
            fprintf(stderr, "Timed out waiting for timerfd\n");
            return EXIT_FAILURE;
        }

        uint64_t expirations;
        check(read(event.data.fd, &expirations, sizeof(expirations)) == 8,
              "read");
        total += expirations;
        printf("timer event: %" PRIu64 " expiration(s), total: %" PRIu64 "\n",
               expirations, total);
        fflush(stdout);
    }

    close(ep);
    close(fd);
    return EXIT_SUCCESS;
}
