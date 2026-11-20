/* SPDX-License-Identifier: MIT
 * fx-nsresponsive: UI turn costs and the background priority step (responsive.h). */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "budget.h"
#include "logline.h"
#include "responsive.h"
#include <pthread.h> /* the UI thread (slice points); pthread_setschedprio on CiukiOS */

struct ciuki_turn_stats ciuki_turns;
static enum ciuki_turn_phase current = CIUKI_TURN_WAIT;
static bool slicing, sliced_unpresented; /* round 4 slice points, below */
static uint64_t phase_start;
/* Round 4: where the running phase began; a slice ends the turn but not the
 * phase (the fetch pump's budget counts the whole pump phase). */
static uint64_t phase_origin;
static uint64_t phase_ns[CIUKI_TURN_PHASES];

/* The layout budget clock (budget.c): the UI thread's CPU time on the host when
 * CIUKI_NETSURF_CPU_CLOCK=1, the monotonic clock otherwise. */
static uint64_t now(void)
{
    struct timespec t;
#ifdef CIUKI_HOST
    static int cpu_clock = -1;
    if (cpu_clock < 0) { const char *e = getenv("CIUKI_NETSURF_CPU_CLOCK"); cpu_clock = e && *e == '1'; }
    /* The UI thread's own CPU time (budget.c): not the background compiler's. */
    if (clock_gettime(cpu_clock ? CLOCK_THREAD_CPUTIME_ID : CLOCK_MONOTONIC, &t)) return 0;
#else
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
#endif
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
static uint64_t charged(uint64_t elapsed)
{
    uint64_t scale = ciuki_layout_clock_scale ? ciuki_layout_clock_scale : 1;
    return elapsed > UINT64_MAX / scale ? UINT64_MAX : elapsed * scale;
}

#ifdef CIUKI_HOST
static int host_step(int step) { (void)step; return 0; }
int (*ciuki_turn_set_step)(int step) = host_step;
#else
/* <ciuki/priority.h>: pthread_setschedprio(thread, step), the Win32
 * SetThreadPriority table; -1 is THREAD_PRIORITY_BELOW_NORMAL. */
static int native_step(int step) { return pthread_setschedprio(pthread_self(), step); }
int (*ciuki_turn_set_step)(int step) = native_step;
#endif

bool ciuki_turn_priority_enabled(void)
{
    static int enabled = -1;
    if (enabled < 0) { const char *e = getenv("CIUKI_NETSURF_TURN_PRIORITY"); enabled = !(e && *e == '0'); }
    return enabled;
}

static void step(bool background)
{
    if (background == ciuki_turns.background || ciuki_turns.refused || !ciuki_turn_priority_enabled()) return;
    if (ciuki_turn_set_step(background ? -1 : 0)) { ciuki_turns.refused++; return; }
    ciuki_turns.background = background;
    if (background) ciuki_turns.lowered++; else ciuki_turns.raised++;
}

const char *ciuki_turn_phase_name(enum ciuki_turn_phase phase)
{
    static const char *const names[CIUKI_TURN_PHASES] = { "wait", "pump", "schedule", "input", "redraw", "present" };
    return (unsigned)phase < CIUKI_TURN_PHASES ? names[phase] : "?";
}

/* Work by kind (responsive.h): a stack of the kinds entered, the time of
 * the last switch, the running turn's split and the process totals. */
#define WORK_DEPTH 16u
static enum ciuki_work work_stack[WORK_DEPTH];
static unsigned work_depth;
static uint64_t work_since;
static uint64_t turn_work[CIUKI_WORK_KINDS];
uint64_t ciuki_work_total_ns[CIUKI_WORK_KINDS];
struct ciuki_turn_record ciuki_turn_top[CIUKI_TURN_TOP];

const char *ciuki_work_name(enum ciuki_work kind)
{
    static const char *const names[CIUKI_WORK_KINDS] = { "js", "html", "css", "box", "layout", "image", "tls" };
    return (unsigned)kind < CIUKI_WORK_KINDS ? names[kind] : "?";
}
static enum ciuki_work work_top(unsigned depth);
static void work_charge(uint64_t t)
{
    /* Browser area round 3: only work inside a turn is a turn's work. Work
     * before the main loop (start-up style sheets and resources) was charged
     * to its kind but to no turn; the history save that left the UI thread
     * used to hide the difference in LoadTurnTests. */
    if (work_depth && t >= work_since && current != CIUKI_TURN_WAIT) {
        enum ciuki_work top = work_top(work_depth);
        uint64_t spent = charged(t - work_since);
        turn_work[top] += spent;
        ciuki_work_total_ns[top] += spent;
    }
    work_since = t;
}
static enum ciuki_work work_top(unsigned depth)
{
    return work_stack[(depth < WORK_DEPTH ? depth : WORK_DEPTH) - 1];
}
unsigned ciuki_work_enter(enum ciuki_work kind)
{
    unsigned depth = work_depth;
    if ((unsigned)kind >= CIUKI_WORK_KINDS) return depth;
    if (!depth || work_top(depth) != kind) work_charge(now());
    if (depth < WORK_DEPTH) work_stack[depth] = kind;
    work_depth = depth + 1;
    return depth;
}
void ciuki_work_leave_to(unsigned depth)
{
    if (depth >= work_depth) return;
    /* Charge only when the kind on top changes. */
    if (!depth || depth > WORK_DEPTH || work_top(depth) != work_top(work_depth)) work_charge(now());
    work_depth = depth;
}
void ciuki_work_leave(enum ciuki_work kind)
{
    if (!work_depth) return;
    if (work_depth > WORK_DEPTH) { ciuki_work_leave_to(work_depth - 1); return; }
    /* Normally the top; an unbalanced inner kind is closed with it. */
    for (unsigned i = work_depth; i-- > 0;)
        if (work_stack[i] == kind) { ciuki_work_leave_to(i); return; }
}
int ciuki_work_format(char *buf, unsigned size, const uint64_t work_ns[CIUKI_WORK_KINDS])
{
    unsigned used = 0;
    if (!size) return 0;
    buf[0] = 0;
    for (unsigned k = 0; k < CIUKI_WORK_KINDS; k++) {
        int n = snprintf(buf + used, size - used, " %s_us=%llu", ciuki_work_name(k), (unsigned long long)(work_ns[k] / 1000u));
        if (n < 0 || (unsigned)n >= size - used) { buf[used] = 0; return (int)used; }
        used += (unsigned)n;
    }
    return (int)used;
}
uint64_t ciuki_turn_phase_elapsed_ns(void)
{
    if (current == CIUKI_TURN_WAIT) return 0;
    uint64_t t = now();
    return t >= phase_origin ? charged(t - phase_origin) : 0;
}
static void keep_top(uint64_t ns)
{
    unsigned slot = CIUKI_TURN_TOP;
    for (unsigned i = 0; i < CIUKI_TURN_TOP; i++)
        if (ns > ciuki_turn_top[i].ns) { slot = i; break; }
    if (slot == CIUKI_TURN_TOP) return;
    for (unsigned i = CIUKI_TURN_TOP - 1; i > slot; i--) ciuki_turn_top[i] = ciuki_turn_top[i - 1];
    ciuki_turn_top[slot].ns = ns;
    for (unsigned p = 0; p < CIUKI_TURN_PHASES; p++) ciuki_turn_top[slot].phase_ns[p] = phase_ns[p];
    for (unsigned k = 0; k < CIUKI_WORK_KINDS; k++) ciuki_turn_top[slot].work_ns[k] = turn_work[k];
}

static uint64_t turn_ns, span_ns;
/* Round 3: the work since the last turn that handled input, yield turns included. */
static uint64_t gap_ns;
/* The clock at the end of the last turn that handled input (the input read
 * of the main loop or a yield turn): a yield is due SLICE after it, even
 * when a quiet slice point (responsive.h) ended the turn in between. */
static uint64_t gap_clock;
static bool gap_due(uint64_t t);
static uint64_t gap_phase[CIUKI_TURN_PHASES], gap_work[CIUKI_WORK_KINDS];
/* Host evidence: CIUKI_NETSURF_GAP_TRACE_US=N logs every gap longer than N us
 * (budget time) between two turns that handled input, with its split. */
static void gap_close(void)
{
    static long long threshold = -2;
    if (threshold == -2) {
        const char *e = getenv("CIUKI_NETSURF_GAP_TRACE_US");
        threshold = e && *e ? atoll(e) : -1;
    }
    if (gap_ns > ciuki_turns.gap_max_ns) ciuki_turns.gap_max_ns = gap_ns;
    if (threshold >= 0 && gap_ns / 1000u > (uint64_t)threshold) {
        char work[160];
        ciuki_work_format(work, sizeof(work), gap_work);
        fprintf(stderr, "[netsurf] gap trace us=%llu pump_us=%llu schedule_us=%llu input_us=%llu redraw_us=%llu present_us=%llu%s\n",
            (unsigned long long)(gap_ns / 1000u), (unsigned long long)(gap_phase[CIUKI_TURN_PUMP] / 1000u),
            (unsigned long long)(gap_phase[CIUKI_TURN_SCHEDULE] / 1000u), (unsigned long long)(gap_phase[CIUKI_TURN_INPUT] / 1000u),
            (unsigned long long)(gap_phase[CIUKI_TURN_REDRAW] / 1000u), (unsigned long long)(gap_phase[CIUKI_TURN_PRESENT] / 1000u), work);
    }
    gap_ns = 0;
    for (unsigned p = 0; p < CIUKI_TURN_PHASES; p++) gap_phase[p] = 0;
    for (unsigned k = 0; k < CIUKI_WORK_KINDS; k++) gap_work[k] = 0;
}
/* Host evidence (fx-nsresponsive round 4): CIUKI_NETSURF_TURN_TRACE_US=N logs
 * every turn longer than N us (budget time) with its phases and work split,
 * so a test can bound every turn of a load, not only the four longest. */
static void trace_turn(uint64_t ns)
{
    static long long threshold = -2;
    if (threshold == -2) {
        const char *e = getenv("CIUKI_NETSURF_TURN_TRACE_US");
        threshold = e && *e ? atoll(e) : -1;
    }
    if (threshold < 0 || ns / 1000u <= (uint64_t)threshold) return;
    char work[160];
    ciuki_work_format(work, sizeof(work), turn_work);
    fprintf(stderr, "[netsurf] turn trace n=%llu us=%llu pump_us=%llu schedule_us=%llu input_us=%llu redraw_us=%llu present_us=%llu%s\n",
        (unsigned long long)ciuki_turns.turns, (unsigned long long)(ns / 1000u),
        (unsigned long long)(phase_ns[CIUKI_TURN_PUMP] / 1000u), (unsigned long long)(phase_ns[CIUKI_TURN_SCHEDULE] / 1000u),
        (unsigned long long)(phase_ns[CIUKI_TURN_INPUT] / 1000u), (unsigned long long)(phase_ns[CIUKI_TURN_REDRAW] / 1000u),
        (unsigned long long)(phase_ns[CIUKI_TURN_PRESENT] / 1000u), work);
}
static void close_phase(uint64_t t)
{
    if (current == CIUKI_TURN_WAIT || t < phase_start) return;
    uint64_t spent = charged(t - phase_start);
    phase_ns[current] += spent;
    turn_ns += spent;
    if (spent > ciuki_turns.max_phase_ns[current]) ciuki_turns.max_phase_ns[current] = spent;
}
/* The thread that runs the turns (the first to mark one): slice points
 * reached on any other thread (the background compiler, a Web Worker, the
 * font prefetch) do nothing (browser area round 2). */
static pthread_t ui_thread;
static bool ui_thread_known;
void ciuki_turn_mark(enum ciuki_turn_phase phase)
{
    if ((unsigned)phase >= CIUKI_TURN_PHASES) return;
    if (!ui_thread_known) { ui_thread = pthread_self(); ui_thread_known = true; }
    uint64_t t = now();
    close_phase(t);
    /* the whole fetch pump phase, its slices included (round 4) */
    if (current == CIUKI_TURN_PUMP && t >= phase_origin && charged(t - phase_origin) > ciuki_turns.pump_phase_max_ns)
        ciuki_turns.pump_phase_max_ns = charged(t - phase_origin);
    current = phase;
    phase_start = phase_origin = t;
    sliced_unpresented = false; /* the turn's own present follows the redraw */
    /* Background work below normal; input, painting and the wait at normal. */
    step(phase == CIUKI_TURN_PUMP || phase == CIUKI_TURN_SCHEDULE);
}
/* The running turn's record: counters, long-turn records, the top four. */
static void record_turn(void)
{
    if (turn_ns) {
        ciuki_turns.turns++;
        ciuki_turns.busy_ns += turn_ns;
        if (turn_ns > CIUKI_TURN_LONG_NS) {
            /* Trial evidence: the first long turns of the process, by phase
             * and by kind of work. */
            if (++ciuki_turns.long_turns <= CIUKI_TURN_RECORDS) {
                char work[160];
                ciuki_work_format(work, sizeof(work), turn_work);
                ciuki_log_line("[netsurf] turn long us=%llu pump_us=%llu schedule_us=%llu input_us=%llu redraw_us=%llu present_us=%llu%s",
                    (unsigned long long)(turn_ns / 1000u), (unsigned long long)(phase_ns[CIUKI_TURN_PUMP] / 1000u),
                    (unsigned long long)(phase_ns[CIUKI_TURN_SCHEDULE] / 1000u), (unsigned long long)(phase_ns[CIUKI_TURN_INPUT] / 1000u),
                    (unsigned long long)(phase_ns[CIUKI_TURN_REDRAW] / 1000u), (unsigned long long)(phase_ns[CIUKI_TURN_PRESENT] / 1000u), work);
            }
        }
        keep_top(turn_ns);
        trace_turn(turn_ns);
        if (turn_ns > CIUKI_TURN_BUDGET_NS) ciuki_turns.over_budget++;
        if (turn_ns > ciuki_turns.max_ns) {
            ciuki_turns.max_ns = turn_ns;
            enum ciuki_turn_phase top = CIUKI_TURN_PUMP;
            for (unsigned p = CIUKI_TURN_PUMP; p < CIUKI_TURN_PHASES; p++) if (phase_ns[p] > phase_ns[top]) top = p;
            ciuki_turns.max_phase = top;
        }
    }
    span_ns += turn_ns;
    gap_ns += turn_ns;
    for (unsigned p = 0; p < CIUKI_TURN_PHASES; p++) gap_phase[p] += phase_ns[p];
    for (unsigned k = 0; k < CIUKI_WORK_KINDS; k++) gap_work[k] += turn_work[k];
    turn_ns = 0;
    for (unsigned p = 0; p < CIUKI_TURN_PHASES; p++) phase_ns[p] = 0;
    for (unsigned k = 0; k < CIUKI_WORK_KINDS; k++) turn_work[k] = 0;
}
void ciuki_turn_input_read(void)
{
    uint64_t t = now();
    close_phase(t);
    work_charge(t);
    /* A kind cannot span turns; an unbalanced enter ends here. */
    work_depth = 0;
    record_turn();
    /* Input read at the slice points of this span is handled from here. */
    if (span_ns > ciuki_turns.span_max_ns) ciuki_turns.span_max_ns = span_ns;
    span_ns = 0;
    gap_close();
    gap_clock = t;
    current = CIUKI_TURN_INPUT;
    phase_start = phase_origin = t;
    step(false);
}

/* Round 4 slice points (responsive.h). */
bool (*ciuki_turn_reader)(void);
void (*ciuki_turn_present)(void);
bool ciuki_turn_slices_enabled(void)
{
    static int enabled = -1;
    if (enabled < 0) { const char *e = getenv("CIUKI_NETSURF_TURN_SLICES"); enabled = !(e && *e == '0'); }
    return enabled;
}
static uint64_t turn_elapsed(uint64_t t)
{
    return turn_ns + (t >= phase_start ? charged(t - phase_start) : 0);
}
static bool slice(bool present)
{
    bool ended = false;
    slicing = true;
    if (present && ciuki_turn_present) { ciuki_turn_present(); ciuki_turns.band_presents++; sliced_unpresented = false; }
    /* The read is part of the turn it ends; without a channel (the host
     * twin) the slice point stands for it. */
    if (!ciuki_turn_reader || ciuki_turn_reader()) {
        ended = true;
        uint64_t t = now();
        close_phase(t);
        work_charge(t);
        record_turn();
        ciuki_turns.slices++;
        /* The same phase and the same work kinds go on in the next turn. */
        phase_start = t;
        if (current == CIUKI_TURN_REDRAW && !present) sliced_unpresented = true;
    }
    slicing = false;
    return ended;
}
/* Round 4 slice points that only end the turn (browser area round 3: the
 * "quiet" points, where a yield turn would re-enter code in progress). */
bool ciuki_turn_quiet_at(uint64_t t)
{
    /* Another thread: nothing to read or present, no keepalive either. */
    if (ui_thread_known && !pthread_equal(pthread_self(), ui_thread)) return true;
    /* Not in a turn, or slices off: the caller keeps the 20 ms keepalive. */
    if (current == CIUKI_TURN_WAIT || !ciuki_turn_slices_enabled()) return false;
    if (slicing) return true;
    if (t != 0 && turn_elapsed(t) >= CIUKI_TURN_SLICE_NS) slice(false);
    return true;
}
bool ciuki_turn_quiet_point(void)
{
    if (ui_thread_known && !pthread_equal(pthread_self(), ui_thread)) return true;
    if (current == CIUKI_TURN_WAIT || !ciuki_turn_slices_enabled()) return false;
    return ciuki_turn_quiet_at(now());
}
/* Browser area round 3: every other slice point is a yield point. */
bool ciuki_turn_slice_at(uint64_t t) { return ciuki_turn_yield_at(t); }
bool ciuki_turn_slice_point(void) { return ciuki_turn_yield_point(); }
/* Browser area round 3: yield turns (responsive.h). */
bool (*ciuki_turn_yield)(unsigned *packets, bool *held);
static uint64_t yield_clock;
bool ciuki_turn_yields_enabled(void)
{
    static int enabled = -1;
    if (enabled < 0) { const char *e = getenv("CIUKI_NETSURF_TURN_YIELD"); enabled = !(e && *e == '0'); }
    return enabled && ciuki_turn_slices_enabled();
}
uint64_t ciuki_turn_yield_clock_ns(void) { return yield_clock; }
#ifdef CIUKI_HOST
/* Host evidence: the twin has no desktop channel. CIUKI_NETSURF_YIELD_PROBE=1
 * stands a yield turn that handles one packet in for the surface's, so the
 * records show where the layout would hand input over and how far apart. */
static bool host_probe(unsigned *packets, bool *held) { *packets = 1; *held = false; return true; }
static void host_probe_install(void)
{
    static bool done;
    if (done) return;
    done = true;
    const char *e = getenv("CIUKI_NETSURF_YIELD_PROBE");
    if (e && *e == '1' && !ciuki_turn_yield) ciuki_turn_yield = host_probe;
}
#else
static void host_probe_install(void) {}
#endif
static unsigned layout_depth;
static uint64_t layout_gap_start;
static void layout_gap_close(uint64_t t)
{
    uint64_t gap = t >= layout_gap_start ? charged(t - layout_gap_start) : 0;
    if (gap > ciuki_turns.layout_gap_max_ns) ciuki_turns.layout_gap_max_ns = gap;
}
void ciuki_turn_layout_enter(void)
{
    if (ui_thread_known && !pthread_equal(pthread_self(), ui_thread)) return;
    host_probe_install();
    if (!layout_depth++) layout_gap_start = now();
}
void ciuki_turn_layout_leave(void)
{
    if (ui_thread_known && !pthread_equal(pthread_self(), ui_thread)) return;
    if (layout_depth && !--layout_depth) layout_gap_close(now());
}
/* The restricted UI turn at a layout yield point. It is a turn of its own:
 * the work turn before it was recorded by slice(); the yield turn is charged
 * to the INPUT phase at the normal step, and the layout's phase, work kinds
 * and step resume after it. */
static void yield_turn(uint64_t t0)
{
    enum ciuki_turn_phase resume = current;
    if (layout_depth) layout_gap_close(t0);
    unsigned depth = work_depth;
    work_charge(t0);
    slicing = true;
    current = CIUKI_TURN_INPUT;
    phase_start = t0;
    step(false);
    unsigned packets = 0;
    bool held = false;
    bool handled = ciuki_turn_yield(&packets, &held);
    uint64_t t1 = now();
    close_phase(t1);
    uint64_t spent = turn_ns;
    record_turn();
    ciuki_turns.yields++;
    ciuki_turns.yield_packets += packets;
    if (held) ciuki_turns.yield_held++;
    if (spent > ciuki_turns.yield_max_ns) ciuki_turns.yield_max_ns = spent;
    if (handled) {
        /* The turn handled input: the gap since the last one closes here. */
        gap_close();
    }
    if (t1 >= t0) yield_clock += t1 - t0;
    layout_gap_start = t1;
    if (handled) gap_clock = t1;
    /* The layout goes on: same phase (its origin unchanged), same kinds. */
    work_depth = depth;
    work_since = t1;
    current = resume;
    phase_start = t1;
    step(resume == CIUKI_TURN_PUMP || resume == CIUKI_TURN_SCHEDULE);
    slicing = false;
}
bool ciuki_turn_yield_at(uint64_t t)
{
    if (ui_thread_known && !pthread_equal(pthread_self(), ui_thread)) return true;
    if (current == CIUKI_TURN_WAIT || !ciuki_turn_slices_enabled()) return false;
    if (slicing) return true;
    if (t == 0) return true;
    /* The main loop's paint and present phases (the chrome's own render,
     * the frontend plotting) only slice; paint bands yield (below). */
    if (current == CIUKI_TURN_REDRAW || current == CIUKI_TURN_PRESENT) return ciuki_turn_quiet_at(t);
    /* Due when the turn is (as at any slice point), or when the layout ran
     * that long since its last yield turn: a slice point that is not a yield
     * point (the font library's progress hook inside a text measurement)
     * may have ended the turn just before, and the input it read must not
     * wait for the next full slice. */
    bool due = (layout_depth && t >= layout_gap_start && charged(t - layout_gap_start) >= CIUKI_TURN_SLICE_NS) || gap_due(t);
    if (turn_elapsed(t) < CIUKI_TURN_SLICE_NS && !(due && ciuki_turn_yields_enabled() && ciuki_turn_yield)) return true;
    host_probe_install();
    if (slice(false) && ciuki_turn_yields_enabled() && ciuki_turn_yield) yield_turn(now());
    return true;
}
bool ciuki_turn_yield_point(void)
{
    if (ui_thread_known && !pthread_equal(pthread_self(), ui_thread)) return true;
    if (current == CIUKI_TURN_WAIT || !ciuki_turn_slices_enabled()) return false;
    return ciuki_turn_yield_at(now());
}
/* <ciuki/font.h> ciuki_font_progress (installed by chrome.c at start-up):
 * after every glyph libfont loads and every 64 glyphs of a run. */
void ciuki_turn_font_progress(void)
{
    /* inside libfont, which the chrome's own text uses: no yield turn */
    (void) ciuki_turn_quiet_point();
}
static bool gap_due(uint64_t t)
{
    return ciuki_turn_yield && ciuki_turn_yields_enabled() && t >= gap_clock && charged(t - gap_clock) >= CIUKI_TURN_SLICE_NS;
}
bool ciuki_turn_paint_band_due(void)
{
    if (current == CIUKI_TURN_WAIT || slicing || !ciuki_turn_slices_enabled()) return false;
    uint64_t t = now();
    return sliced_unpresented || turn_elapsed(t) >= CIUKI_TURN_SLICE_NS || gap_due(t);
}
void ciuki_turn_paint_band(void)
{
    if (current == CIUKI_TURN_WAIT || slicing || !ciuki_turn_slices_enabled()) return;
    uint64_t t = now();
    if (turn_elapsed(t) >= CIUKI_TURN_SLICE_NS || gap_due(t)) {
        /* Browser area round 3: between two bands nothing is being plotted;
         * page input is only queued there too (responsive.h). */
        host_probe_install();
        if (slice(true) && ciuki_turn_yields_enabled() && ciuki_turn_yield) yield_turn(now());
    } else if (sliced_unpresented && ciuki_turn_present) {
        /* A slice inside the band: show the finished bands now. */
        slicing = true;
        ciuki_turn_present();
        ciuki_turns.band_presents++;
        sliced_unpresented = false;
        slicing = false;
    }
}
