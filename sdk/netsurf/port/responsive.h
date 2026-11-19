/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_NETSURF_RESPONSIVE_H
#define CIUKI_NETSURF_RESPONSIVE_H
#include <stdbool.h>
#include <stdint.h>
/* fx-nsresponsive: what one UI turn of the browser costs, and at which
 * priority the browser's own background work runs.
 *
 * A turn is the CPU work of the main loop (frontends/framebuffer/gui.c
 * framebuffer_run) between two reads of the desktop channel (the Ciuki
 * surface's input routine, nsfb_surface.c): the fetch pump, one scheduler
 * callback, the input it dispatches, the redraw, the chrome render and the
 * present; time blocked in the wait is not part of it. During a turn the
 * browser handles no new input, so the longest turn is the browser's own
 * input latency bound. Times are
 * charged with the layout budget clock (budget.h: the T23 model on the host
 * with --ciuki-clock-scale, real time on CiukiOS).
 *
 * Priority (Windows 98 model, docs/directives/fx-threadprio.md and
 * <ciuki/priority.h>): Internet Explorer's page work happens on threads the
 * UI does not wait for; NetSurf has one thread, so it changes that thread's
 * step around its work instead. The fetch pump and scheduler callbacks
 * (parse, box construction, layout, script timers, image conversion) run
 * at THREAD_PRIORITY_BELOW_NORMAL; the input wait, input handling and
 * painting at THREAD_PRIORITY_NORMAL, where input delivery adds the +2
 * input boost. The desktop compositor (9, 13 while input arrives: core
 * task.c task_input_raw) and every program at normal priority are then
 * never behind the browser's background work. A step at or below normal
 * needs no privilege (<ciuki/priority.h>); a refused call is counted and
 * stops further changes. */
enum ciuki_turn_phase {
    CIUKI_TURN_WAIT,      /* in the input wait: the turn has ended */
    CIUKI_TURN_PUMP,      /* ciuki_fetch_pump: fetch data into the content handlers */
    CIUKI_TURN_SCHEDULE,  /* one scheduler callback */
    CIUKI_TURN_INPUT,     /* the input event the wait returned */
    CIUKI_TURN_REDRAW,    /* fbtk_redraw: page and widget plotting */
    CIUKI_TURN_PRESENT,   /* chrome render and the present to the desktop */
    CIUKI_TURN_PHASES
};
/* A turn longer than this (budget time) is counted as a long turn: two
 * frames of a 60 Hz display, the bound for input the browser handles. */
#define CIUKI_TURN_LONG_NS 33000000u
/* The first long turns of a browser process get a "[netsurf] turn long"
 * record with their phase split. */
#define CIUKI_TURN_RECORDS 12u
struct ciuki_turn_stats {
    uint64_t turns, long_turns;
    uint64_t max_ns;                         /* the longest turn */
    uint64_t max_phase_ns[CIUKI_TURN_PHASES]; /* the longest single phase of each kind */
    enum ciuki_turn_phase max_phase;         /* the phase that took most of the longest turn */
    uint64_t lowered, raised, refused;       /* priority changes */
    bool background;                         /* the thread is at the background step now */
    uint64_t busy_ns;                        /* every turn's work (the load's CPU time) */
};
extern struct ciuki_turn_stats ciuki_turns;
/* Enter phase, closing the previous one. PUMP and SCHEDULE lower the
 * thread to the background step, every other phase restores normal. */
void ciuki_turn_mark(enum ciuki_turn_phase phase);
/* The surface reads the channel: the running turn ends (it is recorded)
 * and the next starts with the INPUT phase. */
void ciuki_turn_input_read(void);
const char *ciuki_turn_phase_name(enum ciuki_turn_phase phase);
/* fx-nsresponsive round 3 (T23 da2b6d17: a 1.26 s scheduler turn and a
 * 575 ms fetch pump while Wikipedia loaded, with no record of what ran):
 * the work a turn did, by kind. Time is exclusive: a kind entered inside
 * another (script run by a DOM event of the HTML parser) is charged to the
 * inner kind only. Charged with the turn clock (budget time). Anything not
 * inside a kind (fetch callbacks, cache, DOM work outside parse, chrome) is
 * the turn's remainder. */
enum ciuki_work {
    CIUKI_WORK_JS,      /* QuickJS: compile, run, timers, events (duk_qjs.c) */
    CIUKI_WORK_HTML,    /* HTML parse of fetched data (html_process_data) */
    CIUKI_WORK_CSS,     /* style sheet parse and conversion (css.c) */
    CIUKI_WORK_BOX,     /* box construction slices, with style selection */
    CIUKI_WORK_LAYOUT,  /* layout spans (budget.c) */
    CIUKI_WORK_IMAGE,   /* image header conversion and bitmap decode */
    CIUKI_WORK_TLS,     /* BearSSL engine: handshake and record decryption */
    CIUKI_WORK_KINDS
};
/* Enter returns the depth before it; leave_to restores that depth (the
 * QuickJS shim unwinds with longjmp, so its exits restore a depth). A
 * change that keeps the same kind on top reads no clock (a system call on
 * CiukiOS). */
unsigned ciuki_work_enter(enum ciuki_work kind) __attribute__((weak));
void ciuki_work_leave(enum ciuki_work kind) __attribute__((weak));
void ciuki_work_leave_to(unsigned depth) __attribute__((weak));
/* For callers that are also built into host unit tests without
 * responsive.c (weak references, no turns there). */
static inline unsigned ciuki_work_begin(enum ciuki_work kind)
{ return ciuki_work_enter ? ciuki_work_enter(kind) : 0; }
static inline void ciuki_work_end(unsigned depth)
{ if (ciuki_work_leave_to) ciuki_work_leave_to(depth); }
const char *ciuki_work_name(enum ciuki_work kind);
/* The longest turns of the process, kept for the exit records
 * "[netsurf] turn top rank=..." (chrome.c). */
#define CIUKI_TURN_TOP 4u
struct ciuki_turn_record {
    uint64_t ns, phase_ns[CIUKI_TURN_PHASES], work_ns[CIUKI_WORK_KINDS];
};
extern struct ciuki_turn_record ciuki_turn_top[CIUKI_TURN_TOP];
extern uint64_t ciuki_work_total_ns[CIUKI_WORK_KINDS];
/* Budget time spent in the current phase so far (0 in the wait). The fetch
 * pump stops handing data to the content handlers after
 * CIUKI_PUMP_BUDGET_NS and resumes with the next connection on the next
 * turn (fetch_ciuki.c, net.c), so one pump is not every connection's
 * 16 KiB slice plus its parse. */
uint64_t ciuki_turn_phase_elapsed_ns(void) __attribute__((weak));
#define CIUKI_PUMP_BUDGET_NS 12000000u
/* Format the work split of a turn record into buf: " js_us=.. html_us=..". */
int ciuki_work_format(char *buf, unsigned size, const uint64_t work_ns[CIUKI_WORK_KINDS]);
/* Run-time choice for host negative controls: CIUKI_NETSURF_TURN_PRIORITY=0
 * keeps the thread at normal (the code before fx-nsresponsive). */
bool ciuki_turn_priority_enabled(void);
/* The priority call, replaceable by host tests (returns 0 or an errno). */
extern int (*ciuki_turn_set_step)(int step);
#endif
