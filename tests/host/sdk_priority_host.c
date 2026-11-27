/* fx-threadprio: the SDK priority wrappers (sdk/libciuki/priority.c) with
 * the real public headers and a scripted call-104 model.
 * SPDX-License-Identifier: MIT */
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>

static int errno_value;
int *__errno(void) { return &errno_value; }
static struct { uint32_t call, op, scope, id, encoding, value, ebp; unsigned count; } last;
static uint32_t reply;
static int process_nice; /* model state for nice() */
uint32_t host_priority_syscall(uint32_t call, uint32_t b, uint32_t c, uint32_t d, uint32_t s, uint32_t i, uint32_t p)
{
    last.call = call; last.op = b; last.scope = c; last.id = d; last.encoding = s; last.value = i; last.ebp = p; last.count++;
    if (call != CIUKI_SYS_PRIORITY) return (uint32_t)-ENOSYS;
    if (reply) return reply;
    if (b == CIUKI_PRIORITY_GET) return (uint32_t)(process_nice + CIUKI_PRIORITY_GET_BIAS);
    if (s == CIUKI_PRIORITY_STEP) return (int32_t)i > 0 ? (uint32_t)-EACCES : 0;
    if ((int32_t)i < 0) return (uint32_t)-EACCES;
    process_nice = (int32_t)i;
    return 0;
}
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "priority_host:%d: %s\n", __LINE__, #c); exit(1); } } while (0)
int main(void)
{
    /* Public constants: PRIO_* and the SCHED_OTHER range. */
    CHECK(PRIO_PROCESS == 0 && PRIO_PGRP == 1 && PRIO_USER == 2 && PRIO_THREAD == 3);
    CHECK(sched_get_priority_min(SCHED_OTHER) == -15 && sched_get_priority_max(SCHED_OTHER) == 15);
    CHECK(sched_get_priority_min(SCHED_FIFO) == -15 && sched_get_priority_max(SCHED_RR) == 15);
    errno = 0; CHECK(sched_get_priority_max(42) == -1 && errno == EINVAL);
    errno = 0; CHECK(sched_get_priority_min(-1) == -1 && errno == EINVAL);

    /* getpriority: biased value back to nice, PRIO_THREAD scope, errors. */
    process_nice = -4; errno = 0;
    CHECK(getpriority(PRIO_PROCESS, 0) == -4 && !errno && last.op == CIUKI_PRIORITY_GET &&
          last.scope == CIUKI_PRIORITY_PROCESS && last.encoding == CIUKI_PRIORITY_NICE && !last.ebp);
    process_nice = -1; errno = 0; CHECK(getpriority(PRIO_THREAD, 77) == -1 && !errno && last.scope == CIUKI_PRIORITY_THREAD && last.id == 77);
    unsigned count = last.count;
    errno = 0; CHECK(getpriority(PRIO_PGRP, 0) == -1 && errno == EINVAL && last.count == count);
    errno = 0; CHECK(getpriority(PRIO_USER, 0) == -1 && errno == EINVAL);
    reply = (uint32_t)-ESRCH; errno = 0; CHECK(getpriority(PRIO_PROCESS, 9999) == -1 && errno == ESRCH); reply = 0;

    /* setpriority: clamped to -20..19, EACCES for a refused raise. */
    CHECK(setpriority(PRIO_THREAD, 5, 40) == 0 && (int32_t)last.value == 19 && last.scope == CIUKI_PRIORITY_THREAD);
    CHECK(setpriority(PRIO_PROCESS, 0, 7) == 0 && process_nice == 7 && last.op == CIUKI_PRIORITY_SET);
    errno = 0; CHECK(setpriority(PRIO_PROCESS, 0, -99) == -1 && errno == EACCES && (int32_t)last.value == -20);
    errno = 0; CHECK(setpriority(PRIO_USER, 0, 1) == -1 && errno == EINVAL);

    /* nice(): current + incr, clamped, returns the new value; EPERM on a raise. */
    process_nice = 3; errno = 123;
    CHECK(nice(4) == 7 && process_nice == 7 && errno == 123);
    CHECK(nice(100) == 19 && process_nice == 19);
    CHECK(nice(-19) == 0 && process_nice == 0);
    errno = 0; CHECK(nice(-1) == -1 && errno == EPERM && process_nice == 0);

    /* pthread calls: SCHED_OTHER only, step range, error numbers returned. */
    struct sched_param param = { .sched_priority = -1 };
    count = last.count;
    CHECK(pthread_setschedparam(12, SCHED_FIFO, &param) == ENOTSUP && last.count == count);
    CHECK(pthread_setschedparam(12, 99, &param) == EINVAL && pthread_setschedparam(12, SCHED_OTHER, 0) == EINVAL);
    param.sched_priority = 16; CHECK(pthread_setschedparam(12, SCHED_OTHER, &param) == EINVAL && last.count == count);
    param.sched_priority = -1; errno = 55;
    CHECK(pthread_setschedparam(12, SCHED_OTHER, &param) == 0 && errno == 55);
    CHECK(last.op == CIUKI_PRIORITY_SET && last.scope == CIUKI_PRIORITY_THREAD && last.id == 12 &&
          last.encoding == CIUKI_PRIORITY_STEP && (int32_t)last.value == -1);
    reply = (uint32_t)-EACCES; param.sched_priority = 2;
    CHECK(pthread_setschedparam(12, SCHED_OTHER, &param) == EPERM && errno == 55);
    CHECK(pthread_setschedprio(12, 15) == EPERM);
    reply = (uint32_t)-ESRCH; CHECK(pthread_setschedprio(12, 0) == ESRCH);
    reply = (uint32_t)(CIUKI_PRIORITY_GET_BIAS - 2);
    int policy = -1; param.sched_priority = 99;
    CHECK(pthread_getschedparam(12, &policy, &param) == 0 && policy == SCHED_OTHER && param.sched_priority == -2);
    CHECK(last.op == CIUKI_PRIORITY_GET && last.encoding == CIUKI_PRIORITY_STEP && last.id == 12);
    CHECK(pthread_getschedparam(12, 0, &param) == EINVAL && pthread_getschedparam(12, &policy, 0) == EINVAL);
    reply = (uint32_t)-ESRCH; CHECK(pthread_getschedparam(99, &policy, &param) == ESRCH); reply = 0;
    puts("fx-threadprio SDK: getpriority/setpriority/nice/sched_get_priority_min,max/pthread_{set,get}schedparam,setschedprio over call 104 PASS");
    return 0;
}
