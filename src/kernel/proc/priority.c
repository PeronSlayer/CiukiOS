/* API encodings are distinct from internal scheduler levels. CiukiOS R2
 * policy. fx-threadprio: one table maps the Win32 thread priority steps
 * (SetThreadPriority) and the POSIX nice/sched_priority values onto the
 * scheduler's classes and levels; docs/validation/fx-threadprio.md.
 * Pure translations only: permission checks stay with the callers.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/process.h>

/* The seven Win98 thread priority steps relative to the process class
 * (THREAD_PRIORITY_IDLE .. THREAD_PRIORITY_TIME_CRITICAL) and the nice value
 * each step reports through getpriority. The nice column is Wine's linear
 * NT-level -> nice mapping (server/thread.c apply_thread_priority, nice
 * limit 19) for the normal class, whose base is NT level 8. */
static const struct { int8_t relative, nice; } priority_steps[PROC_PRIORITY_STEPS] = {
    { CIUKI_THREAD_PRIORITY_IDLE, 19 },
    { CIUKI_THREAD_PRIORITY_LOWEST, 6 },
    { CIUKI_THREAD_PRIORITY_BELOW_NORMAL, 3 },
    { CIUKI_THREAD_PRIORITY_NORMAL, 0 },
    { CIUKI_THREAD_PRIORITY_ABOVE_NORMAL, -2 },
    { CIUKI_THREAD_PRIORITY_HIGHEST, -5 },
    { CIUKI_THREAD_PRIORITY_TIME_CRITICAL, -19 },
};

static int step_index(int relative)
{
    for (unsigned i = 0; i < PROC_PRIORITY_STEPS; i++)
        if (priority_steps[i].relative == relative) return (int)i;
    return -1;
}

bool proc_priority_step_valid(int relative) { return step_index(relative) >= 0; }

/* pthreads-win32 ptw32_setthreadpriority: values strictly between IDLE and
 * LOWEST become LOWEST, strictly between HIGHEST and TIME_CRITICAL become
 * HIGHEST; outside [IDLE, TIME_CRITICAL] is invalid. */
bool proc_priority_snap(int value, int *step)
{
    if (value < CIUKI_THREAD_PRIORITY_IDLE || value > CIUKI_THREAD_PRIORITY_TIME_CRITICAL) return false;
    if (value > CIUKI_THREAD_PRIORITY_IDLE && value < CIUKI_THREAD_PRIORITY_LOWEST) value = CIUKI_THREAD_PRIORITY_LOWEST;
    else if (value < CIUKI_THREAD_PRIORITY_TIME_CRITICAL && value > CIUKI_THREAD_PRIORITY_HIGHEST) value = CIUKI_THREAD_PRIORITY_HIGHEST;
    *step = value;
    return true;
}

/* Nice -> step. Each band ends halfway between two reported nice values,
 * except that no nonzero nice collapses to normal (nice 1 is below normal,
 * -1 above normal, as every nonzero nice changes the Linux CFS weight) and
 * only the range ends reach IDLE (19) and TIME_CRITICAL (-19, -20), as
 * pthreads-win32 reserves those two steps for the range ends. */
bool proc_priority_nice_step(int nice_value, int *step)
{
    if (nice_value < CIUKI_NICE_MIN || nice_value > CIUKI_NICE_MAX) return false;
    *step = nice_value >= 19 ? CIUKI_THREAD_PRIORITY_IDLE
        : nice_value >= 5 ? CIUKI_THREAD_PRIORITY_LOWEST
        : nice_value >= 1 ? CIUKI_THREAD_PRIORITY_BELOW_NORMAL
        : nice_value == 0 ? CIUKI_THREAD_PRIORITY_NORMAL
        : nice_value >= -3 ? CIUKI_THREAD_PRIORITY_ABOVE_NORMAL
        : nice_value >= -18 ? CIUKI_THREAD_PRIORITY_HIGHEST
        : CIUKI_THREAD_PRIORITY_TIME_CRITICAL;
    return true;
}

bool proc_priority_step_nice(int relative, int *nice_value)
{
    int i = step_index(relative);
    if (i < 0) return false;
    *nice_value = priority_steps[i].nice;
    return true;
}

/* The scheduler class of a step, shared by SetThreadPriority, CreateProcess,
 * the Win32 service priority call and the POSIX calls: the idle class and
 * the IDLE step are P_IDLE (no foreground or input boost), TIME_CRITICAL is
 * P_INTERACTIVE at its fixed level, every other step is P_NORMAL (which
 * receives the foreground +2 of task.c priority_base). */
enum task_prio proc_priority_kind(uint32_t priority_class, int relative)
{
    if (priority_class == 0x40 || relative == CIUKI_THREAD_PRIORITY_IDLE) return P_IDLE;
    if (relative == CIUKI_THREAD_PRIORITY_TIME_CRITICAL) return P_INTERACTIVE;
    return P_NORMAL;
}

int proc_priority_win32(uint32_t priority_class, int relative, bool foreground)
{
    unsigned base;
    switch (priority_class) {
    case 0x40: base = 4; break; /* IDLE_PRIORITY_CLASS (not the idle task) */
    case 0x20: base = foreground ? SCHED_FOREGROUND : CIUKI_SCHED_NORMAL; break;
    case 0x80: base = SCHED_HIGH; break;
    case 0x100: return -EPERM; /* REALTIME_PRIORITY_CLASS reserved */
    default: return -EINVAL;
    }
    if (relative == CIUKI_THREAD_PRIORITY_IDLE) return 1;
    if (relative == CIUKI_THREAD_PRIORITY_TIME_CRITICAL) return SCHED_BOOST_CAP;
    if (relative < CIUKI_THREAD_PRIORITY_LOWEST || relative > CIUKI_THREAD_PRIORITY_HIGHEST) return -EINVAL;
    int level = (int)base + relative;
    return level < 1 ? 1 : level > (int)SCHED_BOOST_CAP ? SCHED_BOOST_CAP : level;
}

/* A native thread is a normal-class thread whose step comes from its nice
 * value through the table above. SCHED_OTHER (0) only: realtime policies
 * stay rejected; the sched_priority of SCHED_OTHER travels as the step. */
int proc_priority_posix(int policy, int priority, int nice_value)
{
    if (policy || priority) return -EPERM; /* no unprivileged realtime */
    int relative;
    return proc_priority_nice_step(nice_value, &relative) ?
        proc_priority_win32(0x20, relative, false) : -EINVAL;
}
