/* SPDX-License-Identifier: MIT
 * fx-nsresponsive: UI turn costs and the background priority step (responsive.h). */
#include <stdlib.h>
#include <time.h>
#include "budget.h"
#include "logline.h"
#include "responsive.h"
#ifndef CIUKI_HOST
#include <pthread.h>
#endif

struct ciuki_turn_stats ciuki_turns;
static enum ciuki_turn_phase current = CIUKI_TURN_WAIT;
static uint64_t phase_start;
static uint64_t phase_ns[CIUKI_TURN_PHASES];

/* The layout budget clock (budget.c): CPU time on the host when
 * CIUKI_NETSURF_CPU_CLOCK=1, the monotonic clock otherwise. */
static uint64_t now(void)
{
    struct timespec t;
#ifdef CIUKI_HOST
    static int cpu_clock = -1;
    if (cpu_clock < 0) { const char *e = getenv("CIUKI_NETSURF_CPU_CLOCK"); cpu_clock = e && *e == '1'; }
    if (clock_gettime(cpu_clock ? CLOCK_PROCESS_CPUTIME_ID : CLOCK_MONOTONIC, &t)) return 0;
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

static uint64_t turn_ns;
static void close_phase(uint64_t t)
{
    if (current == CIUKI_TURN_WAIT || t < phase_start) return;
    uint64_t spent = charged(t - phase_start);
    phase_ns[current] += spent;
    turn_ns += spent;
    if (spent > ciuki_turns.max_phase_ns[current]) ciuki_turns.max_phase_ns[current] = spent;
}
void ciuki_turn_mark(enum ciuki_turn_phase phase)
{
    if ((unsigned)phase >= CIUKI_TURN_PHASES) return;
    uint64_t t = now();
    close_phase(t);
    current = phase;
    phase_start = t;
    /* Background work below normal; input, painting and the wait at normal. */
    step(phase == CIUKI_TURN_PUMP || phase == CIUKI_TURN_SCHEDULE);
}
void ciuki_turn_input_read(void)
{
    uint64_t t = now();
    close_phase(t);
    if (turn_ns) {
        ciuki_turns.turns++;
        if (turn_ns > CIUKI_TURN_LONG_NS) {
            /* Trial evidence: the first long turns of the process, by phase. */
            if (++ciuki_turns.long_turns <= CIUKI_TURN_RECORDS)
                ciuki_log_line("[netsurf] turn long us=%llu pump_us=%llu schedule_us=%llu input_us=%llu redraw_us=%llu present_us=%llu",
                    (unsigned long long)(turn_ns / 1000u), (unsigned long long)(phase_ns[CIUKI_TURN_PUMP] / 1000u),
                    (unsigned long long)(phase_ns[CIUKI_TURN_SCHEDULE] / 1000u), (unsigned long long)(phase_ns[CIUKI_TURN_INPUT] / 1000u),
                    (unsigned long long)(phase_ns[CIUKI_TURN_REDRAW] / 1000u), (unsigned long long)(phase_ns[CIUKI_TURN_PRESENT] / 1000u));
        }
        if (turn_ns > ciuki_turns.max_ns) {
            ciuki_turns.max_ns = turn_ns;
            enum ciuki_turn_phase top = CIUKI_TURN_PUMP;
            for (unsigned p = CIUKI_TURN_PUMP; p < CIUKI_TURN_PHASES; p++) if (phase_ns[p] > phase_ns[top]) top = p;
            ciuki_turns.max_phase = top;
        }
    }
    turn_ns = 0;
    for (unsigned p = 0; p < CIUKI_TURN_PHASES; p++) phase_ns[p] = 0;
    current = CIUKI_TURN_INPUT;
    phase_start = t;
    step(false);
}
