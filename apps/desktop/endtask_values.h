/* SPDX-License-Identifier: MIT
 * fx-endsession round 2: the user's AutoEndTasks, HungAppTimeout and
 * WaitToKillAppTimeout (HKCU\Control Panel\Desktop) as the desktop holds
 * them, and the Windows defaults that stand until they are read
 * (endtask_settings.h has the registry reader and the sources). No other
 * header is needed: desktop.h and the registry job's host test share it. */
#ifndef CIUKI_DESKTOP_ENDTASK_VALUES_H
#define CIUKI_DESKTOP_ENDTASK_VALUES_H
#include <stdint.h>

#define DESK_ENDTASK_HUNG_DEFAULT_MS 5000u    /* HungAppTimeout */
#define DESK_ENDTASK_WAIT_DEFAULT_MS 20000u   /* WaitToKillAppTimeout */
/* set 0: nothing read from the hive yet, the defaults (AutoEndTasks 0). */
struct desk_endtask {
    int set;
    int auto_end;
    uint64_t hung_ns;
    uint64_t wait_to_kill_ns;
};
static inline uint64_t desk_endtask_hung_ns(const struct desk_endtask *e)
{ return e->set ? e->hung_ns : (uint64_t)DESK_ENDTASK_HUNG_DEFAULT_MS * 1000000ull; }
static inline uint64_t desk_endtask_wait_ns(const struct desk_endtask *e)
{ return e->set ? e->wait_to_kill_ns : (uint64_t)DESK_ENDTASK_WAIT_DEFAULT_MS * 1000000ull; }
static inline int desk_endtask_auto(const struct desk_endtask *e)
{ return e->set && e->auto_end; }
#endif
