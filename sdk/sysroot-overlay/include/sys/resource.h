/* SPDX-License-Identifier: MIT */
#ifndef _SYS_RESOURCE_H_
#define _SYS_RESOURCE_H_
/* CiukiOS replaces newlib's <sys/resource.h> (fx-threadprio): the rusage
 * declarations are unchanged; the priority calls are added. */
#include <sys/types.h>
#include <sys/time.h>
#ifdef __cplusplus
extern "C" {
#endif

#define RUSAGE_SELF 0      /* calling process */
#define RUSAGE_CHILDREN -1 /* terminated child processes */
#if __GNU_VISIBLE
#define RUSAGE_THREAD 1
#endif

struct rusage {
    struct timeval ru_utime; /* user time used */
    struct timeval ru_stime; /* system time used */
};
int getrusage(int, struct rusage *);

/* Nice values run from -20 (highest) to 19 (lowest), 0 normal. CiukiOS maps
 * each one onto the seven Win32 thread priority steps (<ciuki/priority.h>):
 * 19 idle, 5..18 lowest, 1..4 below normal, 0 normal, -1..-3 above normal,
 * -4..-18 highest, -19/-20 time critical. getpriority returns the value
 * last set. Any value from 0 to 19 may be set by every user; a negative
 * value needs an administrator (EACCES otherwise, as Linux without
 * CAP_SYS_NICE).
 * PRIO_PROCESS: who is a process ID, 0 the caller. Setting it changes every
 * thread of the process and the threads it creates later; a spawned child
 * starts at a positive parent value. Another process needs the same user or
 * an administrator (EPERM); reading is open to all.
 * PRIO_THREAD (CiukiOS): who is a thread ID (pthread_t) of the caller's own
 * process, 0 the calling thread. New threads start at their creator's value.
 * PRIO_PGRP and PRIO_USER are not supported (EINVAL). Win32 programs use
 * SetThreadPriority/SetPriorityClass (EPERM). Threads with a system class
 * (the session compositor, device workers) keep it. */
#define PRIO_PROCESS 0
#define PRIO_PGRP 1
#define PRIO_USER 2
#define PRIO_THREAD 3
int getpriority(int, id_t);
int setpriority(int, id_t, int);

#ifdef __cplusplus
}
#endif
#endif
