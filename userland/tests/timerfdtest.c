/*
 * Linux timerfd ABI smoke and regression tests.
 * Build: musl-gcc -static -O2 -Wall -Wextra -Werror -o timerfdtest timerfdtest.c
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/timerfd.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "FAIL line %d: %s (errno=%d: %s)\n", \
                __LINE__, #expr, errno, strerror(errno)); \
        exit(1); \
    } \
} while (0)
#define ERROR(expr, code) do { \
    errno = 0; \
    CHECK((expr) == -1 && errno == (code)); \
} while (0)

#define NS_PER_MS INT64_C(1000000)
#define EARLY_TOLERANCE_MS 5

static int64_t monotonic_ns(void)
{
    struct timespec now;
    CHECK(clock_gettime(CLOCK_MONOTONIC, &now) == 0);
    return (int64_t)now.tv_sec * INT64_C(1000000000) + now.tv_nsec;
}

static void check_elapsed(const char *name, int64_t start, long expected_ms)
{
    int64_t elapsed = monotonic_ns() - start;

    printf("%s: %.3f ms (requested %ld ms)\n",
           name, (double)elapsed / (double)NS_PER_MS, expected_ms);

    CHECK(elapsed >= (expected_ms - EARLY_TOLERANCE_MS) * NS_PER_MS);
}

static struct timespec ms(long value)
{
    return (struct timespec){ .tv_sec = value / 1000, .tv_nsec = (value % 1000) * 1000000 };
}

static struct itimerspec spec(long first, long period)
{
    return (struct itimerspec){ .it_value = ms(first), .it_interval = ms(period) };
}

static int zero(struct timespec t)
{
    return t.tv_sec == 0 && t.tv_nsec == 0;
}

static void pause_ms(long value)
{
    struct timespec delay = ms(value);
    while (nanosleep(&delay, &delay) == -1)
        CHECK(errno == EINTR);
}

static int readable(int fd, long timeout_ms)
{
    struct pollfd p = { .fd = fd, .events = POLLIN | POLLOUT };
    struct timespec timeout = ms(timeout_ms);
    int rc = ppoll(&p, 1, &timeout, NULL);
    CHECK(rc >= 0);
    CHECK((p.revents & (POLLERR | POLLHUP | POLLNVAL | POLLOUT)) == 0);
    return rc == 1 && (p.revents & POLLIN) != 0;
}

static int makefd(clockid_t clock)
{
    int fd = timerfd_create(clock, TFD_NONBLOCK | TFD_CLOEXEC);
    CHECK(fd >= 0);
    return fd;
}

static uint64_t count(int fd)
{
    uint64_t n = 0;
    CHECK(read(fd, &n, sizeof(n)) == sizeof(n));
    CHECK(n > 0);
    return n;
}

static void empty(int fd)
{
    uint64_t n;
    ERROR(read(fd, &n, sizeof(n)), EAGAIN);
}

static void arm(int fd, long first, long period)
{
    struct itimerspec s = spec(first, period);
    CHECK(timerfd_settime(fd, 0, &s, NULL) == 0);
}

static void test_errors(void)
{
    ERROR(timerfd_create(CLOCK_PROCESS_CPUTIME_ID, 0), EINVAL);
    ERROR(timerfd_create(CLOCK_MONOTONIC, 0x40000000), EINVAL);
    struct itimerspec s = spec(10, 0), old;
    ERROR(timerfd_gettime(-1, &old), EBADF);
    ERROR(timerfd_settime(-1, 0, &s, NULL), EBADF);

    int ep = epoll_create1(0);
    CHECK(ep >= 0);
    ERROR(timerfd_gettime(ep, &old), EINVAL);
    ERROR(timerfd_settime(ep, 0, &s, NULL), EINVAL);
    CHECK(close(ep) == 0);

    int fd = makefd(CLOCK_MONOTONIC);
    CHECK(fcntl(fd, F_GETFD) & FD_CLOEXEC);
    CHECK(fcntl(fd, F_GETFL) & O_NONBLOCK);
    ERROR(timerfd_settime(fd, 0x40000000, &s, NULL), EINVAL);
    s.it_value.tv_nsec = 1000000000;
    ERROR(timerfd_settime(fd, 0, &s, NULL), EINVAL);
    s = spec(10, 0);
    s.it_interval.tv_sec = -1;
    ERROR(timerfd_settime(fd, 0, &s, NULL), EINVAL);
    s = spec(10, 0);
    s.it_value.tv_sec = -1;
    ERROR(timerfd_settime(fd, 0, &s, NULL), EINVAL);
    /* Raw syscalls avoid libc annotations on intentionally invalid pointers. */
    ERROR(syscall(SYS_timerfd_gettime, fd, 0), EFAULT);
    ERROR(syscall(SYS_timerfd_settime, fd, 0, 0, 0), EFAULT);
    unsigned char b[7];
    ERROR(read(fd, b, sizeof(b)), EINVAL);
    uint64_t n = 1;
    ERROR(write(fd, &n, sizeof(n)), EINVAL);
    CHECK(close(fd) == 0);
    puts("PASS validation, descriptor flags and invalid operations");
}

static void test_oneshot(void)
{
    int fd = makefd(CLOCK_MONOTONIC);
    struct itimerspec current, s = spec(50, 0), old;
    CHECK(timerfd_gettime(fd, &current) == 0);
    CHECK(zero(current.it_value) && zero(current.it_interval));
    empty(fd);
    CHECK(!readable(fd, 0));
    int64_t start = monotonic_ns();
    CHECK(timerfd_settime(fd, 0, &s, &old) == 0);
    CHECK(zero(old.it_value) && zero(old.it_interval));
    CHECK(readable(fd, 2000));
    check_elapsed("One-shot readiness", start, 50);
    uint64_t n[2] = {0, 0};
    CHECK(read(fd, n, sizeof(n)) == 8);
    CHECK(n[0] == 1);
    empty(fd);
    CHECK(!readable(fd, 0));
    CHECK(timerfd_gettime(fd, &current) == 0);
    CHECK(zero(current.it_value));
    CHECK(close(fd) == 0);
    puts("PASS one-shot, poll, exact read size and drain");
}

static void test_blocking(void)
{
    int fd = timerfd_create(CLOCK_MONOTONIC, 0);
    CHECK(fd >= 0);
    int64_t start = monotonic_ns();
    arm(fd, 50, 0);
    CHECK(count(fd) == 1);
    check_elapsed("Blocking read elapsed", start, 50);
    CHECK(close(fd) == 0);
    puts("PASS blocking read");
}

static void test_periodic(void)
{
    int fd = makefd(CLOCK_MONOTONIC);
    const int64_t period_ns = 30 * NS_PER_MS;
    int64_t arm_start = monotonic_ns();
    arm(fd, 30, 30);
    int64_t arm_end = monotonic_ns();
    CHECK(readable(fd, 2000));
    check_elapsed("First periodic expiration", arm_start, 30);
    pause_ms(150);

    int64_t read_start = monotonic_ns();
    uint64_t expirations = count(fd);
    int64_t read_end = monotonic_ns();

    CHECK(read_start >= arm_end && read_end >= arm_start);
    uint64_t minimum = (uint64_t)((read_start - arm_end) / period_ns);
    uint64_t maximum = (uint64_t)((read_end - arm_start) / period_ns);
    /* One period of slack allows clock/scheduling differences. */
    if (minimum > 0)
        minimum--;
    maximum++;

    printf("Periodic expirations: %" PRIu64 " (expected %" PRIu64
           "..%" PRIu64 " for %.3f ms elapsed)\n",
           expirations, minimum, maximum,
           (double)(read_end - arm_start) / (double)NS_PER_MS);

    CHECK(expirations >= 3);
    CHECK(expirations >= minimum);
    CHECK(expirations <= maximum);
    struct itimerspec current;
    CHECK(timerfd_gettime(fd, &current) == 0);
    CHECK(current.it_interval.tv_sec == 0);
    CHECK(current.it_interval.tv_nsec == 30000000);
    CHECK(readable(fd, 2000));
    CHECK(count(fd) >= 1);
    arm(fd, 0, 30);
    CHECK(timerfd_gettime(fd, &current) == 0);
    CHECK(zero(current.it_value));
    /* Linux preserves the configured interval even when disarmed. */
    CHECK(current.it_interval.tv_nsec == 30000000);
    empty(fd);
    CHECK(!readable(fd, 80));
    CHECK(close(fd) == 0);
    puts("PASS periodic overruns, phase progression and disarm");
}

static void test_rearm(void)
{
    int fd = makefd(CLOCK_MONOTONIC);
    struct itimerspec before, after;

    arm(fd, 60, 0);
    arm(fd, 600, 0);
    CHECK(timerfd_gettime(fd, &before) == 0);

    int64_t start = monotonic_ns();
    int ready = readable(fd, 120);
    int64_t end = monotonic_ns();
    CHECK(timerfd_gettime(fd, &after) == 0);

    double elapsed = (double)(end - start) / (double)NS_PER_MS;
    double remaining_before =
        before.it_value.tv_sec * 1000.0 +
        before.it_value.tv_nsec / 1000000.0;
    double remaining_after =
        after.it_value.tv_sec * 1000.0 +
        after.it_value.tv_nsec / 1000000.0;

    printf("\n--- REARM DEBUG ---\n");
    printf("Remaining before: %.3f ms\n", remaining_before);
    printf("Poll timeout:     120 ms\n");
    printf("Actual elapsed:   %.3f ms\n", elapsed);
    printf("Remaining after:  %.3f ms\n", remaining_after);
    printf("Readable:         %d\n", ready);
    printf("-------------------\n\n");

    CHECK(remaining_before > 0.0 && remaining_before <= 600.0);
    CHECK(!ready);
    CHECK(elapsed >= 120 - EARLY_TOLERANCE_MS);
    arm(fd, 0, 0);
    CHECK(!readable(fd, 80));

    /* Rearm while a prior expiration is unread: discard the old count. */
    arm(fd, 10, 0);
    CHECK(readable(fd, 2000));
    arm(fd, 0, 0);
    empty(fd);

    /* Input and output may point to the same itimerspec. */
    struct itimerspec s = spec(60, 0);
    CHECK(timerfd_settime(fd, 0, &s, &s) == 0);
    CHECK(zero(s.it_value));
    CHECK(readable(fd, 2000));
    CHECK(count(fd) == 1);

    arm(fd, 60, 0);
    CHECK(close(fd) == 0);
    fd = makefd(CLOCK_MONOTONIC);
    CHECK(!readable(fd, 120));
    CHECK(close(fd) == 0);
    puts("PASS rearm, disarm, aliased old_value and close");
}

static void test_absolute(clockid_t clock, const char *name)
{
    int fd = makefd(clock);
    struct itimerspec s = {0};
    int64_t start = monotonic_ns();
    CHECK(clock_gettime(clock, &s.it_value) == 0);
    s.it_value.tv_nsec += 50000000;
    if (s.it_value.tv_nsec >= 1000000000) {
        s.it_value.tv_sec++;
        s.it_value.tv_nsec -= 1000000000;
    }

    CHECK(timerfd_settime(fd, TFD_TIMER_ABSTIME, &s, NULL) == 0);
    CHECK(readable(fd, 2000));
    check_elapsed(name, start, 50);
    CHECK(count(fd) == 1);

    /* Nonzero timestamp in the past must expire immediately. */
    s.it_value = (struct timespec){ .tv_nsec = 1 };
    CHECK(timerfd_settime(fd, TFD_TIMER_ABSTIME, &s, NULL) == 0);
    CHECK(readable(fd, 0));
    CHECK(count(fd) == 1);
    CHECK(close(fd) == 0);
    printf("PASS absolute %s\n", name);
}

static void test_relative_clock(clockid_t clock, int flags, const char *name)
{
    int fd = makefd(clock);
    struct itimerspec s = spec(50, 0);
    int64_t start = monotonic_ns();
    CHECK(timerfd_settime(fd, flags, &s, NULL) == 0);
    CHECK(readable(fd, 2000));
    check_elapsed(name, start, 50);
    CHECK(count(fd) == 1);
    empty(fd);
    CHECK(close(fd) == 0);
    printf("PASS %s\n", name);
}

static void test_realtime_cancel_flag(void)
{
    int fd = makefd(CLOCK_REALTIME);
    struct itimerspec s = {0};
    CHECK(clock_gettime(CLOCK_REALTIME, &s.it_value) == 0);
    s.it_value.tv_sec -= 1;
    CHECK(timerfd_settime(fd, TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET,
                          &s, NULL) == 0);
    CHECK(readable(fd, 0));
    CHECK(count(fd) == 1);
    CHECK(close(fd) == 0);
    puts("PASS realtime CANCEL_ON_SET flag acceptance (no clock change)");
}

static void test_epoll_dup(void)
{
    int fd = makefd(CLOCK_MONOTONIC);
    int shared = dup(fd);
    CHECK(shared >= 0);
    CHECK(!(fcntl(shared, F_GETFD) & FD_CLOEXEC));
    CHECK(fcntl(shared, F_GETFL) & O_NONBLOCK);
    int ep = epoll_create1(EPOLL_CLOEXEC);
    CHECK(ep >= 0);
    struct epoll_event ev = { .events = EPOLLIN, .data.u64 = 123 };
    CHECK(epoll_ctl(ep, EPOLL_CTL_ADD, shared, &ev) == 0);
    CHECK(epoll_pwait(ep, &ev, 1, 0, NULL) == 0);
    int64_t start = monotonic_ns();
    arm(fd, 30, 0);
    CHECK(close(fd) == 0);
    CHECK(epoll_pwait(ep, &ev, 1, 2000, NULL) == 1);
    check_elapsed("Epoll readiness after dup/close", start, 30);
    CHECK((ev.events & EPOLLIN) && ev.data.u64 == 123);
    CHECK(count(shared) == 1);
    CHECK(epoll_pwait(ep, &ev, 1, 0, NULL) == 0);
    CHECK(fcntl(shared, F_SETFL, 0) == 0);
    CHECK(!(fcntl(shared, F_GETFL) & O_NONBLOCK));
    start = monotonic_ns();
    arm(shared, 30, 0);
    CHECK(count(shared) == 1);
    check_elapsed("Blocking read after F_SETFL", start, 30);
    CHECK(close(shared) == 0);
    CHECK(close(ep) == 0);
    puts("PASS epoll, dup lifetime and F_SETFL");
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    test_errors();
    test_oneshot();
    test_blocking();
    test_periodic();
    test_rearm();
    test_absolute(CLOCK_MONOTONIC, "CLOCK_MONOTONIC");
    test_absolute(CLOCK_REALTIME, "CLOCK_REALTIME");
    test_absolute(CLOCK_BOOTTIME, "CLOCK_BOOTTIME");
    test_relative_clock(CLOCK_REALTIME, 0, "relative CLOCK_REALTIME");
    test_relative_clock(CLOCK_BOOTTIME, 0, "relative CLOCK_BOOTTIME");
    test_relative_clock(CLOCK_REALTIME, TFD_TIMER_CANCEL_ON_SET, "relative CLOCK_REALTIME with CANCEL_ON_SET only");
    test_realtime_cancel_flag();
    test_epoll_dup();
    puts("ALL TIMERFD TESTS PASSED");
    return 0;
}
