/* SPDX-License-Identifier: MIT
 * One synchronous layout owner. All exits, including rejection, are measured.
 * f6-20: only remote content is charged against the time limit. */
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <time.h>
#include "budget.h"
#include "logline.h"
#include "responsive.h"
/* fx-nsresponsive round 3: layout spans and box slices are work kinds of the
 * running turn (responsive.c; weak, the host unit tests link no turns). */
static uint64_t deadline;            /* 0: no timed layout is active */
static uint64_t active_limit;        /* the limit of the active deadline */
/* fx-24: clock_gettime is a system call on CiukiOS (proc/clock.c, 1 ms
 * ticks) and layout code asks ciuki_layout_expired at every block, line,
 * table and measured string: a remote layout pass of an encyclopedia main
 * page made about 30,000 clock reads. The clock is read on the first check
 * after every span boundary and then on every CIUKI_LAYOUT_CLOCK_STRIDE-th
 * check; in between the last answer stands. With the 1 ms clock this delays
 * a deadline by at most that many cheap checks; an expiry, once seen, holds
 * to the span end. */
static unsigned clock_checks;
static bool expired_seen;
/* Browser area round 4: the innermost span may be cut by a cancel request
 * (responsive.h); cancelled_seen, once set, holds to that span's end. */
static bool cancellable, cancelled_seen;
static void clock_reset(void) { clock_checks=0;expired_seen=false;cancelled_seen=false; }
bool ciuki_layout_top_level;
static enum ciuki_layout_cause last_cause;
static uint64_t last_ns;
uint64_t ciuki_layout_max_ns, ciuki_layout_local_max_ns, ciuki_layout_remote_max_ns;
unsigned ciuki_layout_rejections;
uint32_t ciuki_layout_clock_scale=1;
static uint64_t now(void)
{
    struct timespec t;
#ifdef CIUKI_HOST
    /* Host tests that measure how much work the browser does per slice (not how long the machine took) read this
     * process's CPU time: a loaded workstation otherwise charges the other jobs' share to the page.  The target
     * always uses the real-time clock. fx-nsresponsive round 3: the UI thread's own CPU time; the background
     * script compiler (js_bytecode.h) and Web Workers are other threads, whose work is not this slice's. */
    static int cpu_clock=-1;
    if(cpu_clock<0) { const char *e=getenv("CIUKI_NETSURF_CPU_CLOCK");cpu_clock=e && *e=='1'; }
    if(clock_gettime(cpu_clock?CLOCK_THREAD_CPUTIME_ID:CLOCK_MONOTONIC,&t))return UINT64_MAX;
#else
    if(clock_gettime(CLOCK_MONOTONIC,&t))return UINT64_MAX;
#endif
    return (uint64_t)t.tv_sec*1000000000u+t.tv_nsec;
}
/* The scale applies to durations, never to the absolute clock: the limit in
 * host nanoseconds is LIMIT/scale and an elapsed time is charged elapsed*scale. */
static uint64_t scale(void) { return ciuki_layout_clock_scale?ciuki_layout_clock_scale:1; }
static uint64_t charged(uint64_t elapsed) { return elapsed>UINT64_MAX/scale()?UINT64_MAX:elapsed*scale(); }
/* Content NetSurf or the user's own disk supplies; http(s), data: and every
 * other scheme are remote. NetSurf refuses file/about/resource redirect
 * targets from remote fetches (llcache), so a remote page cannot become local. */
bool ciuki_layout_local_url(const char *url)
{
    static const char *const local[]={"about:","resource:","file:"};
    if(!url)return false;
    for(unsigned i=0;i<sizeof(local)/sizeof(*local);i++) {
        size_t n=0;while(local[i][n])n++;
        if(!strncasecmp(url,local[i],n))return true;
    }
    return false;
}
/* Browser area round 3: host-clock time spent in yield turns (responsive.h).
 * A yield turn runs inside the layout's clock check; its duration moves the
 * active deadline and is subtracted from every open span's elapsed time, so
 * a layout is accepted or rejected exactly as without yield turns. */
static uint64_t yield_clock(void) { return ciuki_turn_yield_clock_ns?ciuki_turn_yield_clock_ns():0; }
static uint64_t deadline_yield_mark;   /* yield clock the active deadline already accounts for */
static void deadline_follow_yields(void)
{
    uint64_t y=yield_clock();
    if(y>deadline_yield_mark) {
        uint64_t d=y-deadline_yield_mark;
        if(deadline)deadline=deadline>UINT64_MAX-d?UINT64_MAX:deadline+d;
        deadline_yield_mark=y;
    }
}
static struct ciuki_layout_span begin(bool timed,uint64_t limit_ns,bool cut)
{
    deadline_follow_yields();
    struct ciuki_layout_span span={.start=now(),.outer_deadline=deadline,.outer_limit=active_limit,
        .limit=deadline?active_limit:limit_ns,.yielded=yield_clock(),.timed=timed || deadline,
        .cancellable=cut,.outer_cancellable=cancellable};
    cancellable=cut;
    if(timed && !deadline) {
        uint64_t limit=(limit_ns+scale()-1)/scale();
        deadline=span.start>UINT64_MAX-limit?UINT64_MAX:span.start+limit;
        active_limit=limit_ns;
    }
    clock_reset();
    if(ciuki_work_enter)ciuki_work_enter(CIUKI_WORK_LAYOUT);
    if(ciuki_turn_layout_enter)ciuki_turn_layout_enter();
    return span;
}
struct ciuki_layout_span ciuki_layout_begin_limit(bool timed,uint64_t limit_ns) { return begin(timed,limit_ns,false); }
struct ciuki_layout_span ciuki_layout_begin_cancellable(bool timed,uint64_t limit_ns) { return begin(timed,limit_ns,true); }
struct ciuki_layout_span ciuki_layout_begin(bool timed) { return ciuki_layout_begin_limit(timed,CIUKI_LAYOUT_LIMIT_NS); }
void (*ciuki_ui_pump)(void);
static unsigned keepalive_calls;
static uint64_t keepalive_last;
static void keepalive_at(uint64_t t)
{
    if(!ciuki_ui_pump || (t!=UINT64_MAX && t-keepalive_last<20000000u))return;
    keepalive_last=t;ciuki_ui_pump();
}
/* fx-nsresponsive round 4: inside a UI turn the keepalive is a slice point
 * (responsive.h ciuki_turn_slice_at: the channel read ends the turn once it
 * holds CIUKI_TURN_SLICE_NS); outside one (printing's own loop, start-up)
 * the 20 ms pump stays. */
static bool turn_slice(uint64_t t) { return ciuki_turn_quiet_at && ciuki_turn_quiet_at(t); }
/* Browser area round 3: the layout clock checks are yield points. */
static bool turn_yield(uint64_t t)
{
    if(ciuki_turn_yield_at)return ciuki_turn_yield_at(t);
    return turn_slice(t);
}
void ciuki_ui_keepalive(void)
{
    /* Text plots call this; a run with new glyphs costs milliseconds of the
     * T23 model (rasterising), so every second call checks. */
    if(++keepalive_calls & 1)return;
    if(ciuki_turn_quiet_point && ciuki_turn_quiet_point())return;
    if(!ciuki_ui_pump)return;
    keepalive_at(now());
}
#ifdef CIUKI_HOST
/* fx-redsb host probe (responsive.c "cancel-measure"): a cut held until the
 * check that follows a real text measurement (font.c calls
 * ciuki_layout_check_next and then ciuki_layout_expired), so a host test
 * can place a Stop where the round 4 defect needed it instead of wherever a
 * time-based yield happens to land. Never set outside that probe. */
bool ciuki_layout_probe_hold_cut;
static bool after_measure,measure_window;
#endif
void ciuki_layout_check_next(void)
{
    /* the next check is a multiple of the stride: it reads the clock */
    clock_checks=0;
#ifdef CIUKI_HOST
    after_measure=true;
#endif
}
bool ciuki_layout_cancel_now(void)
{
    if(cancelled_seen)return true;
#ifdef CIUKI_HOST
    if(ciuki_layout_probe_hold_cut && !measure_window)return false;
#endif
    if(!cancellable || !ciuki_turn_cancel_layout_pending || !ciuki_turn_cancel_layout_pending())return false;
    expired_seen=cancelled_seen=true;
    if(ciuki_turn_cancel_cut)ciuki_turn_cancel_cut();
    return true;
}
static bool layout_expired(void);
bool ciuki_layout_expired(void)
{
#ifdef CIUKI_HOST
    measure_window=after_measure;after_measure=false;
    bool expired=layout_expired();
    measure_window=false;
    return expired;
#else
    return layout_expired();
#endif
}
static bool layout_expired(void)
{
    if(expired_seen)return true;
    /* Untimed (local) layout without a desktop channel or a turn to slice:
     * nothing to read for. */
    if(!deadline && !ciuki_ui_pump && !(ciuki_turn_slices_enabled && ciuki_turn_slices_enabled() && ciuki_turn_slice_at))return false;
    /* Browser area round 4: a cancel request is seen at the next check, not
     * the next clock read (a flag, no system call) */
    if(ciuki_layout_cancel_now())return true;
    if(clock_checks++ % CIUKI_LAYOUT_CLOCK_STRIDE)return false;
    uint64_t t=now();
    if(!turn_yield(t))keepalive_at(t);
    else if(yield_clock()!=deadline_yield_mark) { deadline_follow_yields();t=now(); }
    expired_seen=deadline && t>=deadline;
    /* Browser area round 4: a Stop, Back, Close or address command the
     * yield turn found cuts the pass here, through the same unwinding as
     * the time limit (responsive.h). */
    if(!expired_seen)(void)ciuki_layout_cancel_now();
    return expired_seen;
}
bool ciuki_layout_end(struct ciuki_layout_span span,bool accepted)
{
    deadline_follow_yields();
    uint64_t finish=now(),yielded=yield_clock()-span.yielded;
    uint64_t raw=finish>=span.start?finish-span.start:UINT64_MAX;
    if(raw!=UINT64_MAX)raw=raw>yielded?raw-yielded:0;
    uint64_t elapsed=charged(raw);
    if(ciuki_work_leave)ciuki_work_leave(CIUKI_WORK_LAYOUT);
    if(ciuki_turn_layout_leave)ciuki_turn_layout_leave();
    if(elapsed>ciuki_layout_max_ns)ciuki_layout_max_ns=elapsed;
    uint64_t *bucket=span.timed?&ciuki_layout_remote_max_ns:&ciuki_layout_local_max_ns;
    if(elapsed>*bucket)*bucket=elapsed;
    bool cut=cancelled_seen && span.cancellable;
    bool late=!cut && span.timed && (elapsed>span.limit || (deadline && finish>=deadline));
    deadline=span.outer_deadline;active_limit=span.outer_limit;
    cancellable=span.outer_cancellable;
    clock_reset();
    last_ns=elapsed;
    last_cause=cut?CIUKI_LAYOUT_CANCELLED:accepted && !late?CIUKI_LAYOUT_ACCEPTED:late?CIUKI_LAYOUT_TIME:CIUKI_LAYOUT_ADMISSION;
    if(cut) { if(ciuki_turn_cancel_done)ciuki_turn_cancel_done(CIUKI_CANCEL_LAYOUT); }
    else if(last_cause!=CIUKI_LAYOUT_ACCEPTED)ciuki_layout_rejections++;
    /* Hardware evidence: a layout that takes a large part of the remote
     * budget is reported with its class, local or remote. */
    if(elapsed>=CIUKI_LAYOUT_LIMIT_NS/2)
        ciuki_log_line("[netsurf] layout slow elapsed_us=%llu class=%s accepted=%d%s",
                (unsigned long long)(elapsed/1000u),span.timed?"remote":"local",last_cause==CIUKI_LAYOUT_ACCEPTED,
                cut?" cancelled=1":"");
    return last_cause==CIUKI_LAYOUT_ACCEPTED;
}
enum ciuki_layout_cause ciuki_layout_last_cause(void) { return last_cause; }
uint64_t ciuki_layout_last_ns(void) { return last_ns; }
uint64_t ciuki_box_slices, ciuki_box_elements, ciuki_box_slice_max_ns, ciuki_box_element_max_ns;
unsigned ciuki_speculative_adoptions;
struct ciuki_box_slice ciuki_box_slice_begin(void)
{
    uint64_t t=now();
    if(ciuki_work_enter)ciuki_work_enter(CIUKI_WORK_BOX);
    return (struct ciuki_box_slice){ .start=t, .last=t };
}
bool ciuki_box_slice_expired(struct ciuki_box_slice *slice)
{
    uint64_t t=now();
    if(t==UINT64_MAX)return true;
    /* The step since the previous check: one element and its text. */
    uint64_t step=charged(t>=slice->last?t-slice->last:0);
    if(step>ciuki_box_element_max_ns)ciuki_box_element_max_ns=step;
    slice->last=t;
    return charged(t>=slice->start?t-slice->start:0)>=CIUKI_BOX_SLICE_NS;
}
void ciuki_box_slice_end(const struct ciuki_box_slice *slice, uint32_t elements)
{
    uint64_t t=now(),elapsed=charged(t!=UINT64_MAX && t>=slice->start?t-slice->start:0);
    if(ciuki_work_leave)ciuki_work_leave(CIUKI_WORK_BOX);
    if(elapsed>ciuki_box_slice_max_ns)ciuki_box_slice_max_ns=elapsed;
    ciuki_box_slices++; ciuki_box_elements+=elements;
}
