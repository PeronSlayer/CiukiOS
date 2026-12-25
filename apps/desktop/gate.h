/* Private f2-12 test transport; not a desktop protocol/SDK extension.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DESKTOP_GATE_H
#define CIUKI_DESKTOP_GATE_H
#include <stdint.h>
#define GATE_MAGIC 0x32475443u
enum { GATE_SPAWN = 1, GATE_RELEASE, GATE_REAP, GATE_RUN, GATE_SNAPSHOT, GATE_INTERACT, GATE_V3,
       GATE_DIALOGS, /* f5-10C2: Win32 services plus the w32-dialogs fixture */
       GATE_UPPER /* f5-20D: Win32 services plus the w32-upper-dlls fixture */,
       GATE_MEDIA /* f5-12B2: Win32 services plus the w32-media fixture */,
       GATE_W32_FIXTURE /* f5-21b: fixture[] is an allowlisted basename */,
       GATE_BROWSER /* f6-18: fixture[] is the URL; the desktop starts /Programs/netsurf --test=browser <url> */,
       GATE_PLAY /* fx-playobs: ordinary Win32 UI/services, no authored title */ };
/* f2-33 tasks scenario: Tasks pings with this serial once the PID it ended
 * has left the kernel process list (runtime test mode only). */
#define DESK_TASKS_CHECKPOINT 0xf2330007u
struct gate_control { volatile uint32_t command, generation; char fixture[48]; };
enum { GATE_SETUP_SIGPIPE=1, GATE_SETUP_DISPLAY, GATE_SETUP_GEOMETRY,
    GATE_SETUP_MEMORY, GATE_SETUP_PORTRAIT, GATE_SETUP_OUTPUT,
    GATE_SETUP_INPUT, GATE_SETUP_CONTROL, GATE_SETUP_SURVIVOR };
static const char *const gate_setup_checks[] = {
    "", "sigpipe", "display", "geometry", "memory", "portrait", "output",
    "input", "control", "survivor"
};
/* Gate scenarios hold the scripted input while a program the desktop launched
 * has not sent its first frame (desktop.c scenario_hold), then replay it with
 * its recorded spacing shifted by the whole wait: an event read at event_ns is
 * due at event_ns + shift, where shift sums the held time. The part of a
 * recorded pause that had not elapsed when a hold began elapses after it
 * (fx-taskend: restarting the clock at the first held event dropped that part,
 * so Task Manager's End Task arrived before its list showed the new program). */
struct gate_hold_clock { uint64_t begin, shift; int holding; };
static inline void gate_hold_update(struct gate_hold_clock *c, int hold, uint64_t now)
{
    if (hold && !c->holding) { c->holding = 1; c->begin = now; }
    else if (!hold && c->holding) { c->holding = 0; c->shift += now - c->begin; }
}
static inline int gate_input_due(const struct gate_hold_clock *c, uint64_t event_ns, uint64_t now)
{
    /* Unshifted input (no hold yet) keeps its arrival order without a wait. */
    return !c->holding && (!c->shift || (int64_t)(now - event_ns) >= (int64_t)c->shift);
}
static const char *const gate_faults[] = {
    "bad-pointer", "closed-peer", "forged-fd", "grant-fd", "handler-fault"
};
#endif
