/* SPDX-License-Identifier: MIT */
#ifndef _SCHED_H_
#define _SCHED_H_
/* fx-threadprio: CiukiOS replaces newlib's <sched.h>, whose declarations
 * this target never enabled. SCHED_OTHER is the only policy a thread can
 * be given; its sched_priority is the Win32 thread priority step, from
 * THREAD_PRIORITY_IDLE (-15) to THREAD_PRIORITY_TIME_CRITICAL (15), with
 * 0 normal (pthreads-win32 uses the same range). Values between IDLE and
 * LOWEST (-2) or HIGHEST (2) and TIME_CRITICAL are rounded toward normal.
 * sched_get_priority_min/max report this range for SCHED_OTHER, SCHED_FIFO
 * and SCHED_RR (it is independent of the policy, as in pthreads-win32);
 * pthread_setschedparam refuses SCHED_FIFO and SCHED_RR with ENOTSUP.
 * Other policies are EINVAL. See <ciuki/priority.h>. */
#include <sys/types.h>
#include <sys/sched.h>
#ifdef __cplusplus
extern "C" {
#endif
int sched_get_priority_max(int);
int sched_get_priority_min(int);
#ifdef __cplusplus
}
#endif
#endif
