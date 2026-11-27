/* SPDX-License-Identifier: MIT
 * fx-d3dsav round 6 (lead decision 2026-11-23 03:25 item 2): the dynamic call
 * graph of a host run, for tests/host/stack_budget.py. Code built with
 * -finstrument-functions calls these hooks on every function entry and exit
 * (clang instruments before inlining, so every source-level call is seen);
 * each new caller->callee pair (0 for an entry with no instrumented caller)
 * is kept once and written to $STACK_TRACE_EDGES at exit. Host only: never
 * linked into a CiukiOS program. */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#define NI __attribute__((no_instrument_function))
#define TRACE_DEPTH 8192u
#define TRACE_EDGES (1u << 20)
static __thread void *trace_stack[TRACE_DEPTH];
static __thread unsigned trace_depth;
static unsigned trace_max_depth, trace_used, trace_overflow;
static struct { uintptr_t from, to; } *trace_table;
static pthread_mutex_t trace_lock = PTHREAD_MUTEX_INITIALIZER;
NI static void trace_edge(uintptr_t from, uintptr_t to)
{
    pthread_mutex_lock(&trace_lock);
    if (!trace_table) trace_table = calloc(TRACE_EDGES, sizeof(*trace_table));
    if (!trace_table || trace_used >= TRACE_EDGES / 2) { trace_overflow = 1; pthread_mutex_unlock(&trace_lock); return; }
    uint64_t h = (uint64_t)from * 0x9e3779b97f4a7c15ull ^ (uint64_t)to * 0xc2b2ae3d27d4eb4full;
    for (unsigned i = (unsigned)(h >> 40) & (TRACE_EDGES - 1);; i = (i + 1) & (TRACE_EDGES - 1)) {
        if (trace_table[i].to == to && trace_table[i].from == from) break;
        if (!trace_table[i].to) { trace_table[i].from = from; trace_table[i].to = to; trace_used++; break; }
    }
    pthread_mutex_unlock(&trace_lock);
}
NI void __cyg_profile_func_enter(void *fn, void *site)
{
    (void)site;
    trace_edge(trace_depth && trace_depth <= TRACE_DEPTH ? (uintptr_t)trace_stack[trace_depth - 1] : 0, (uintptr_t)fn);
    if (trace_depth < TRACE_DEPTH) trace_stack[trace_depth] = fn;
    else trace_overflow = 1;
    if (++trace_depth > trace_max_depth) trace_max_depth = trace_depth;
}
NI void __cyg_profile_func_exit(void *fn, void *site)
{
    (void)fn; (void)site;
    if (trace_depth) trace_depth--;
}
NI __attribute__((destructor)) static void trace_dump(void)
{
    const char *path = getenv("STACK_TRACE_EDGES");
    FILE *f = path && trace_table ? fopen(path, "w") : NULL;
    if (!f) return;
    fprintf(f, "# max_depth %u edges %u overflow %u\n", trace_max_depth, trace_used, trace_overflow);
    for (unsigned i = 0; i < TRACE_EDGES; i++)
        if (trace_table[i].to) fprintf(f, "%lx %lx\n", (unsigned long)trace_table[i].from, (unsigned long)trace_table[i].to);
    fclose(f);
}
