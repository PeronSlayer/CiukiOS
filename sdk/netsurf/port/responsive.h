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
/* fx-nsresponsive round 4 (lead, 2026-11-19): no browser turn longer than
 * 12 ms of budget time (the T23 model on the host). The long kinds of work
 * yield at this budget (continuation.h); over_budget counts the turns that
 * still exceed it. */
#define CIUKI_TURN_BUDGET_NS 12000000u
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
    uint64_t over_budget;                    /* turns longer than CIUKI_TURN_BUDGET_NS */
    uint64_t slices;                         /* turns ended at a slice point (round 4) */
    uint64_t span_max_ns;                    /* the longest work between two input turns */
    uint64_t band_presents;                  /* progressive presents between paint bands */
    uint64_t pump_phase_max_ns;              /* the longest fetch pump phase, its slices included */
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
/* Budget time spent in the current phase so far (0 in the wait; round 4:
 * from the phase's start, across its slices). The fetch
 * pump stops handing data to the content handlers after
 * CIUKI_PUMP_BUDGET_NS and resumes with the next connection on the next
 * turn (fetch_ciuki.c, net.c), so one pump is not every connection's
 * 16 KiB slice plus its parse. */
uint64_t ciuki_turn_phase_elapsed_ns(void) __attribute__((weak));
#define CIUKI_PUMP_BUDGET_NS 12000000u
/* Format the work split of a turn record into buf: " js_us=.. html_us=..". */
int ciuki_work_format(char *buf, unsigned size, const uint64_t work_ns[CIUKI_WORK_KINDS]);
/* fx-nsresponsive round 4: slice points (lead decision 2026-11-19: no
 * browser turn over CIUKI_TURN_BUDGET_NS).
 *
 * NetSurf 3.11 splits box construction into scheduler callbacks
 * (box_construct.c convert_xml_to_box, 10 elements a callback upstream,
 * CIUKI_BOX_SLICE_NS here) and spaces reflows during a load at three times
 * the last reflow (html.c html_reformat, min_reflow_period); the layout pass
 * (layout_document), a script run, a style sheet or HTML chunk parse and a
 * paint stay single synchronous calls. Their long loops call a slice point
 * (the layout clock checks, the QuickJS interrupt handler and allocator, DOM
 * mutation events, style sheet pieces, text plotting, paint bands). Once the
 * running turn holds CIUKI_TURN_SLICE_NS of budget time, the slice point
 * reads the desktop channel (the surface holds what it reads, as the
 * keepalive pump did) and ends the turn there: the next turn continues the
 * same phase and work kind. Nothing else runs between two slices, so the
 * document, box tree and script heap are never seen half-changed; the input
 * read there is handled after the operation (span_max_ns: the longest such
 * operation). Between paint bands (gui.c fb_redraw) the slice point also
 * presents the bands painted so far: the visible area appears band by band
 * from the top. Off on the host twin with CIUKI_NETSURF_TURN_SLICES=0 (the
 * code before round 4, the negative control).
 *
 * A slice point inside the surface's own input dispatch cannot read the
 * channel (the surface is reading it): the turn then continues. */
/* Browser area round 2: 6 ms (was 8), so a turn ending one step after the
 * slice is due stays within CIUKI_TURN_BUDGET_NS: the longest steps left
 * between two slice points are 4-6 ms of the T23 model. */
#define CIUKI_TURN_SLICE_NS 6000000u
/* Rows of one paint band (gui.c fb_redraw). */
#define CIUKI_PAINT_BAND_ROWS 64
/* Check the clock and slice when due; false when no turn is running (before
 * the main loop, in the input wait), where callers keep the old keepalive. */
bool ciuki_turn_slice_point(void) __attribute__((weak));
bool ciuki_turn_slice_at(uint64_t t) __attribute__((weak));
/* gui.c, after each paint band but the last: present the painted bands when
 * the turn slices (or sliced inside the band), then slice when due. */
void ciuki_turn_paint_band(void) __attribute__((weak));
/* True when ciuki_turn_paint_band would present now (gui.c then makes the
 * finished bands damage first). */
bool ciuki_turn_paint_band_due(void) __attribute__((weak));
bool ciuki_turn_slices_enabled(void) __attribute__((weak));
/* Browser area round 2: the font library's progress hook (<ciuki/font.h>
 * ciuki_font_progress), a slice point every 64 glyphs of a long text run. */
void ciuki_turn_font_progress(void) __attribute__((weak));
/* Set by the surface (nsfb_surface.c): read the channel into the hold ring;
 * false when it cannot (inside its input dispatch, closed). NULL on the host
 * twin, which has no channel: every slice point is then a read. */
extern bool (*ciuki_turn_reader)(void);
/* Set by chrome.c: present the frame painted so far (ciuki_chrome_present). */
extern void (*ciuki_turn_present)(void);
/* Call sites that run very often check the clock every (mask+1)-th call. */
static inline void ciuki_turn_slice_every(unsigned *calls, unsigned mask)
{ if (!(++*calls & mask) && ciuki_turn_slice_point) (void) ciuki_turn_slice_point(); }
/* Run-time choice for host negative controls: CIUKI_NETSURF_TURN_PRIORITY=0
 * keeps the thread at normal (the code before fx-nsresponsive). */
bool ciuki_turn_priority_enabled(void);
/* The priority call, replaceable by host tests (returns 0 or an errno). */
extern int (*ciuki_turn_set_step)(int step);
#endif
