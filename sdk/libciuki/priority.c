/* fx-threadprio: POSIX priority calls over native call 104. The kernel owns
 * the one Win32/nice table (src/kernel/proc/priority.c); this file only
 * moves values and errors. SPDX-License-Identifier: MIT */
#include <ciuki/runtime.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <unistd.h>

static uint32_t priority_call(uint32_t operation, uint32_t scope, uint32_t id, uint32_t encoding, int value)
{ return CU_CALL(PRIORITY, operation, scope, id, encoding, (uint32_t)value, 0); }

static int scope_of(int which, uint32_t *scope)
{
    if (which == PRIO_PROCESS) *scope = CIUKI_PRIORITY_PROCESS;
    else if (which == PRIO_THREAD) *scope = CIUKI_PRIORITY_THREAD;
    else return EINVAL; /* PRIO_PGRP, PRIO_USER */
    return 0;
}

int getpriority(int which, id_t who)
{
    uint32_t scope;
    int e = scope_of(which, &scope);
    uint32_t r = e ? 0 : priority_call(CIUKI_PRIORITY_GET, scope, who, CIUKI_PRIORITY_NICE, 0);
    if (!e) e = ciuki_error(r);
    if (e) { errno = e; return -1; }
    return (int)r - CIUKI_PRIORITY_GET_BIAS; /* -1 is also a nice value: callers clear errno first */
}

int setpriority(int which, id_t who, int value)
{
    uint32_t scope;
    int e = scope_of(which, &scope);
    /* POSIX/Linux clamp an out-of-range nice value to the range. */
    if (value < CIUKI_NICE_MIN) value = CIUKI_NICE_MIN;
    if (value > CIUKI_NICE_MAX) value = CIUKI_NICE_MAX;
    if (!e) e = ciuki_error(priority_call(CIUKI_PRIORITY_SET, scope, who, CIUKI_PRIORITY_NICE, value));
    if (e) { errno = e; return -1; }
    return 0;
}

/* POSIX nice(): the calling process's nice plus incr, clamped; returns the
 * new value. A raise without privilege is EPERM (POSIX nice). */
int nice(int incr)
{
    int saved = errno;
    errno = 0;
    int current = getpriority(PRIO_PROCESS, 0);
    if (current == -1 && errno) return -1;
    long target = (long)current + incr;
    if (target < CIUKI_NICE_MIN) target = CIUKI_NICE_MIN;
    if (target > CIUKI_NICE_MAX) target = CIUKI_NICE_MAX;
    if (setpriority(PRIO_PROCESS, 0, (int)target)) {
        if (errno == EACCES) errno = EPERM;
        return -1;
    }
    errno = saved;
    return (int)target;
}

static int policy_known(int policy)
{ return policy == SCHED_OTHER || policy == SCHED_FIFO || policy == SCHED_RR; }

int sched_get_priority_max(int policy)
{
    if (!policy_known(policy)) { errno = EINVAL; return -1; }
    return CIUKI_THREAD_PRIORITY_TIME_CRITICAL;
}

int sched_get_priority_min(int policy)
{
    if (!policy_known(policy)) { errno = EINVAL; return -1; }
    return CIUKI_THREAD_PRIORITY_IDLE;
}

/* pthread calls return the error number and leave errno alone. */
static int pthread_priority_error(uint32_t r)
{
    int e = ciuki_error(r);
    return e == EACCES ? EPERM : e;
}

int pthread_setschedprio(pthread_t thread, int priority)
{
    if (priority < CIUKI_THREAD_PRIORITY_IDLE || priority > CIUKI_THREAD_PRIORITY_TIME_CRITICAL) return EINVAL;
    return pthread_priority_error(priority_call(CIUKI_PRIORITY_SET, CIUKI_PRIORITY_THREAD, thread,
                                                CIUKI_PRIORITY_STEP, priority));
}

int pthread_setschedparam(pthread_t thread, int policy, const struct sched_param *param)
{
    if (!param || !policy_known(policy)) return EINVAL;
    if (policy != SCHED_OTHER) return ENOTSUP; /* pthreads-win32: no realtime policies */
    return pthread_setschedprio(thread, param->sched_priority);
}

int pthread_getschedparam(pthread_t thread, int *policy, struct sched_param *param)
{
    if (!policy || !param) return EINVAL;
    uint32_t r = priority_call(CIUKI_PRIORITY_GET, CIUKI_PRIORITY_THREAD, thread, CIUKI_PRIORITY_STEP, 0);
    int e = pthread_priority_error(r);
    if (e) return e;
    *policy = SCHED_OTHER;
    param->sched_priority = (int)r - CIUKI_PRIORITY_GET_BIAS;
    return 0;
}
