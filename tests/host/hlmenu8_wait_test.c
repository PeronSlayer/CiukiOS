/* Actual wait.c wake boundary and diagnostics.c handlers, with only the
 * scheduler and serial sink adapted. SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/w32_objects.h>
#include "../../src/kernel/proc/win32/paint_profile.h"
#include "../../src/kernel/proc/win32/gdi_profile.h"
volatile uint64_t g_ticks;
struct w32_diagnostic_state {
    struct w32_paint_slot paints[W32_PAINT_SLOTS];
    struct w32_wait_budget wait_trace[W32_GDI_THREADS];
    uint32_t wait_trace_dropped;
};
static unsigned masked,records,expected;
static struct task *logging_task;
static struct w32_paint_slot *page;
static uint32_t irq_save(void) {uint32_t before=masked;masked=1;return before;}
static void irq_restore(uint32_t before) {masked=before;}
void w32_log(const char *format,...) {
    assert(!masked);
    /* All dependencies must already be charged before the first output,
     * even if serial admission blocks and a page is published during it. */
    for (unsigned i=0;i<expected;i++) {
        assert(page->waits[i].count==1);
        assert(page->waits[i].wall==80 && page->waits[i].blocked==70);
    }
    char line[512];va_list ap;va_start(ap,format);
    int n=vsnprintf(line,sizeof(line),format,ap);va_end(ap);
    assert(n>0 && n<(int)sizeof(line));
    assert(strstr(line,"wall_ms=80 blocked_ms=70"));
    g_ticks+=1500;logging_task->blocked_ticks+=1400;records++;
}
/* The historical single-object handler used the former tag for the
 * same budget prefix. It never observes the pending WORD snapshots. */
#define w32_wait_trace w32_wait_budget
#include "wait_diagnostic_production.inc"
#undef w32_wait_trace
static bool object_ready(struct w32_object *o,uint32_t tid) {(void)tid;return o->signalled;}
static struct kwait object_waits;
static bool wait_ready(void *opaque) {(void)opaque;return true;}
bool kwait_wait_until(struct kwait *queue,bool (*ready)(void *),void *arg,uint64_t wake) {
    (void)queue;(void)ready;(void)arg;(void)wake;
    assert(!masked);g_ticks+=80;logging_task->blocked_ticks+=70;return true;
}
static void wait_boundary(struct proc_thread *t,struct w32_object **objects,uint32_t *handles,
                          unsigned n,uint32_t mask,bool all) {
    struct {struct w32_object **objects;unsigned count;uint32_t mask;bool all;} w={objects,n,mask,all};
    uint64_t wake=UINT64_MAX;
#include "wait_wake_production.inc"
}
int main(void) {
    struct w32_diagnostic_state state={0};
    struct w32_process personality={.diagnostics=&state};
    struct process process={.pid=31,.w32=&personality};
    struct task task={0};struct proc_thread thread={.process=&process,.task=&task,.tid=84};
    logging_task=&task;page=&state.paints[0];
    struct w32_object mutex={.type=W32_OBJ_MUTEX,.u.mutex.owner=93};
    struct w32_object joined={.type=W32_OBJ_THREAD,.id=95};
    struct w32_object ready={.type=W32_OBJ_EVENT,.signalled=true};
    struct w32_object *objects[]={&mutex,&joined,&ready};uint32_t handles[]={0x1234,0x5678,0x9999};
    for (unsigned all=0;all<2;all++) {
        memset(&state,0,sizeof(state));*page=(struct w32_paint_slot){.hwnd=74757,.tid=84};
        g_ticks=1000;task.blocked_ticks=100;records=0;expected=3;
        wait_boundary(&thread,objects,handles,3,7,all);
        assert(records==2 && state.wait_trace[0].dropped==1 && state.wait_trace[0].second==1080);
        assert(page->waits[0].type==W32_OBJ_QUEUE && page->waits[0].value==7);
        assert(page->waits[1].object==0x1234 && page->waits[1].owner==93 && page->waits[1].value==all);
        assert(page->waits[2].object==0x5678 && page->waits[2].owner==95 && page->waits[2].value==all);
        assert(!page->waits[3].count);
    }
    /* The single-object WORD wrapper also freezes its endpoint. */
    memset(&state,0,sizeof(state));*page=(struct w32_paint_slot){.hwnd=74757,.tid=84};
    g_ticks=1080;task.blocked_ticks=170;records=0;expected=1;
    w32_paint_wait_detail(&thread,W32_WORD,0x703c1234,0,0,93,1000,100);
    assert(records==1 && !page->waits[0].owner && page->waits[0].value==93);
    thread.background=true;records=0;
    memset(&state,0,sizeof(state));*page=(struct w32_paint_slot){.hwnd=74757,.tid=84};
    w32_paint_wait_detail(&thread,W32_WORD,0x703c1234,0,0,93,1000,100);
    assert(!records && state.wait_trace_dropped==1 && page->waits[0].count==1);
    puts("PASS Round 2 wait-any/all and WORD: frozen endpoint, all charges precede blocking output, queue/owner/value and suppression preserved");
    return 0;
}
