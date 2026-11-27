/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_NETSURF_BUDGET_H
#define CIUKI_NETSURF_BUDGET_H
#include <stdbool.h>
#include <stdint.h>
/* f6-20: the 75 ms layout time limit guards the UI against remote content
 * only. Local content (about:, resource: and file:) keeps the structural
 * admission limits but is never rejected by time. A span nested inside a
 * timed layout (an HTML object) inherits the outer deadline and limit.
 *
 * Lead decision 2026-10-23 (fx-11, revising f6-14's provisional 75 ms): the
 * document of a top-level browser window gets CIUKI_LAYOUT_DOCUMENT_LIMIT_NS,
 * 10 s. The T23 (trial 423b803a) spent 58 ms on the welcome page's layout work
 * alone; ordinary documents (5-13 ms of host layout) take 0.6-1.7 s there.
 * Frames, iframes, embedded objects and every other span keep the 75 ms
 * CIUKI_LAYOUT_LIMIT_NS; a page over its limit still gets the error page.
 * NetSurf is its own process: a long layout freezes only its window. During
 * the layout the browser neither repaints nor handles input; the desktop
 * keeps showing the last presented frame, can still move the window, and
 * marks it "Not responding" after an unanswered 5 s PING (apps/desktop/
 * client.c). The keepalive pump (ciuki_ui_keepalive, at most every 20 ms)
 * keeps reading the channel so the desktop never drops the client; input
 * beyond 64 held packets is dropped and counted (surface.c). */
#define CIUKI_LAYOUT_LIMIT_NS 75000000u
/* fx-24: ciuki_layout_expired reads the clock (a system call on CiukiOS) on
 * the first check of a span and every CIUKI_LAYOUT_CLOCK_STRIDE checks. */
/* fx-nsresponsive round 4: 8 (was 16), so the layout's slice points
 * (responsive.h) end a turn within the 12 ms budget. */
#define CIUKI_LAYOUT_CLOCK_STRIDE 8u
#define CIUKI_LAYOUT_DOCUMENT_LIMIT_NS 10000000000ull
/* Browser area round 4: CANCELLED, a pass a cancel request cut (responsive.h);
 * not a rejection: the document keeps its extents and is laid out again. */
enum ciuki_layout_cause { CIUKI_LAYOUT_ACCEPTED, CIUKI_LAYOUT_ADMISSION, CIUKI_LAYOUT_TIME, CIUKI_LAYOUT_CANCELLED };
struct ciuki_layout_span {
    uint64_t start, outer_deadline, limit, outer_limit;
    /* Browser area round 3: the yield-turn clock (responsive.h) at the start;
     * time in yield turns is not the layout's (elapsed and deadline). */
    uint64_t yielded;
    bool timed;
    /* Browser area round 4: a cancel request may cut this span (an HTML
     * document's pass); the enclosing span's choice is restored at its end. */
    bool cancellable, outer_cancellable;
};
/* Set by browser_window.c around a top-level window's reformat (the first
 * layout runs before content_open gives the content its window). */
extern bool ciuki_layout_top_level;
extern uint64_t ciuki_layout_max_ns;        /* every layout, budget clock */
extern uint64_t ciuki_layout_local_max_ns;  /* untimed (local) layouts */
extern uint64_t ciuki_layout_remote_max_ns; /* timed (remote) layouts */
extern unsigned ciuki_layout_rejections;
/* Budget clock multiplier: 1 on CiukiOS. Host tests set the T23 model
 * (--ciuki-clock-scale=N) so host layouts are charged as a 1.1 GHz P3. */
extern uint32_t ciuki_layout_clock_scale;
bool ciuki_layout_local_url(const char *url);
/* A timed span gets limit_ns unless it nests in a timed span (then the
 * outer deadline and limit); ciuki_layout_begin uses CIUKI_LAYOUT_LIMIT_NS. */
struct ciuki_layout_span ciuki_layout_begin_limit(bool timed,uint64_t limit_ns);
struct ciuki_layout_span ciuki_layout_begin(bool timed);
/* Browser area round 4: the same, for a pass a cancel request may cut
 * (patch 0067: layout_document). Spans nested in it that begin with the
 * plain calls (a text/plain object) are not cut; the pass resumes cutting
 * when they end. */
struct ciuki_layout_span ciuki_layout_begin_cancellable(bool timed,uint64_t limit_ns);
/* Browser area round 4: true (and the span expired) when a cancel request
 * cuts the running pass; no clock read. For the tree walks that make no
 * expiry checks (patch 0067: layout_forget_measures). */
bool ciuki_layout_cancel_now(void);
bool ciuki_layout_expired(void);
/* fx-nsresponsive round 2 of the browser area: the next ciuki_layout_expired
 * reads the clock whatever the stride. Called after work that costs far more
 * than a clock read (a text measurement that missed the width cache: up to
 * 2 ms of the T23 model for a long run), so eight such checks in a row cannot
 * hold the UI thread past the slice budget (responsive.h). */
void ciuki_layout_check_next(void);
#ifdef CIUKI_HOST
/* fx-redsb: host probe only (budget.c, responsive.c "cancel-measure"). */
extern bool ciuki_layout_probe_hold_cut;
#endif
bool ciuki_layout_end(struct ciuki_layout_span span, bool accepted);
/* f6-20 keepalive: the Ciuki surface installs a pump that reads (never
 * processes) desktop packets; long layouts (ciuki_layout_expired) and paints
 * call ciuki_ui_keepalive, which runs it at most every 20 ms. */
extern void (*ciuki_ui_pump)(void);
void ciuki_ui_keepalive(void);
/* Cause and duration of the most recent ciuki_layout_end. */
enum ciuki_layout_cause ciuki_layout_last_cause(void);
uint64_t ciuki_layout_last_ns(void);
/* t23-render: box construction (box_construct.c convert_xml_to_box) runs
 * in slices of CIUKI_BOX_SLICE_NS budget time (charged like layouts, so host
 * tests see the T23 slice), checked after every element, instead of 10
 * elements per slice; each slice costs a UI turn (one scheduler callback
 * per turn, gui.c). Half of a 60 Hz frame: input and the desktop's PING
 * still get a turn many times a second. A slice overruns the budget by at
 * most one element. */
#define CIUKI_BOX_SLICE_NS 8000000u
struct ciuki_box_slice { uint64_t start, last; };
struct ciuki_box_slice ciuki_box_slice_begin(void);
bool ciuki_box_slice_expired(struct ciuki_box_slice *slice);
void ciuki_box_slice_end(const struct ciuki_box_slice *slice, uint32_t elements);
/* Slices, elements, the longest slice and the longest single element
 * (budget time); a slice overruns the budget by at most one element. */
extern uint64_t ciuki_box_slices, ciuki_box_elements, ciuki_box_slice_max_ns, ciuki_box_element_max_ns;
/* t23-render: box constructions that took the parser's earlier fetch of the
 * same image (html/object.c) instead of fetching it again. */
extern unsigned ciuki_speculative_adoptions;
/* fx-browser2-js round 3: width of the toolkit's scroll bars (frontends/framebuffer/fbtk/scroll.c). CSS Values 4, "viewport-
 * percentage lengths": with the root's overflow auto the scroll bars are assumed not to exist, so vw and the width of media
 * queries (Media Queries 4) are the window width including the vertical bar; the framebuffer's browser widget excludes it. */
#define CIUKI_SCROLLBAR_PX 16
#endif
