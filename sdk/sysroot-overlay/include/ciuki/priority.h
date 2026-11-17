/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_PRIORITY_H
#define CIUKI_PRIORITY_H
/* Native thread and process priorities (fx-threadprio).
 *
 * CiukiOS schedules native threads with the Windows 98 model: a process
 * class and seven thread priority steps relative to it. One kernel table
 * serves both the Win32 SetThreadPriority/SetPriorityClass calls and the
 * POSIX calls of the C library:
 *
 * | Step (sched_priority) | Win32 name | nice reported | nice set | level |
 * | -15 | THREAD_PRIORITY_IDLE | 19 | 19 | 1, idle class |
 * | -2 | THREAD_PRIORITY_LOWEST | 6 | 5..18 | 5 |
 * | -1 | THREAD_PRIORITY_BELOW_NORMAL | 3 | 1..4 | 6 |
 * | 0 | THREAD_PRIORITY_NORMAL | 0 | 0 | 7 |
 * | 1 | THREAD_PRIORITY_ABOVE_NORMAL | -2 | -1..-3 | 8 |
 * | 2 | THREAD_PRIORITY_HIGHEST | -5 | -4..-18 | 9 |
 * | 15 | THREAD_PRIORITY_TIME_CRITICAL | -19 | -19..-20 | 15 |
 *
 * Levels are the scheduler's 32 levels for a normal-class process. Every
 * thread of the process that owns the focused window gets +2 (levels 5..9
 * become 7..11), except the idle and time-critical steps; the session
 * compositor runs at 9 and its input boost at 11. A worker at
 * THREAD_PRIORITY_BELOW_NORMAL or lower therefore never competes with the
 * mouse pointer, even in the focused program.
 *
 * Calls (declared in their standard headers):
 * - pthread_setschedparam(thread, SCHED_OTHER, &param): param.sched_priority
 *   is the step; pthread_setschedprio(thread, step) is the same call;
 *   pthread_getschedparam reports SCHED_OTHER and the step.
 * - sched_get_priority_min/max: -15 and 15.
 * - setpriority/getpriority(PRIO_PROCESS or PRIO_THREAD, id, nice), nice(n).
 *
 * Steps or nice values at or below normal are free; a raise above normal
 * needs an administrator (EPERM from the pthread calls and nice, EACCES
 * from setpriority; Windows requires a privilege only for the realtime class, Unix
 * for any negative nice). The system call is CIUKI_SYS_PRIORITY in
 * <ciuki/abi.h>. */
#include <ciuki/abi.h>
#endif
