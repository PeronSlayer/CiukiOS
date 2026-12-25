/* Production diagnostic handlers; scheduler ticks and output are the only
 * adapters. SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/w32_objects.h>
#include "../../src/kernel/proc/win32/gdi_profile.h"
volatile uint64_t g_ticks;
static unsigned masked,records;
static char last[512];
static uint32_t irq_save(void) {uint32_t before=masked;masked=1;return before;}
static void irq_restore(uint32_t before) {masked=before;}
static int diag_cmp(const char *a,const char *b) {return strcmp(a,b);}
void w32_log(const char *format,...) {
    assert(!masked);va_list ap;va_start(ap,format);
    int n=vsnprintf(last,sizeof(last),format,ap);va_end(ap);
    assert(n>0 && n<(int)sizeof(last));records++;
}
struct w32_diagnostic_state {
    struct w32_gdi_thread gdi[W32_GDI_THREADS];uint32_t gdi_dropped;
    struct w32_wait_budget wait_trace[W32_GDI_THREADS];
    uint32_t wait_trace_dropped;
    uint64_t frame_second;uint32_t frame_records,frame_dropped;
};
#include "gdi_report_production.inc"
static struct ciuki_w32_diagnostic reply;
static void dispatch(struct proc_thread *t,struct w32_diagnostic_state *s,
        bool gdi,bool frames,const char *reason,const char *module) {
    struct ciuki_w32_diagnostic *a=&reply;a->status=0;
#include "profile_dispatch_production.inc"
}
int main(void) {
    struct w32_diagnostic_state state={0};
    struct process process={.pid=31};struct task task={.user_ticks=10,.kernel_ticks=4};
    struct proc_thread thread={.process=&process,.task=&task,.tid=95};
    g_ticks=1000;dispatch(&thread,&state,true,false,"begin:mono","gdi32.dll");
    g_ticks=2001;task.user_ticks+=7;task.kernel_ticks+=3;
    dispatch(&thread,&state,true,false,"end:mono","gdi32.dll");
    assert(records==1 && strstr(last,"tid=95 path=mono calls=1 user_ms=7 kernel_ms=3 wall_ms=1001 max_ms=1001"));
    dispatch(&thread,&state,true,false,"begin:rows","gdi32.dll");
    g_ticks+=1100;task.user_ticks+=55;
    dispatch(&thread,&state,true,false,"held:rows","gdi32.dll");
    assert(records==1 && reply.status);
    g_ticks+=300;task.user_ticks+=100;
    dispatch(&thread,&state,true,false,"flush","gdi32.dll");
    assert(records==2 && strstr(last,"path=rows calls=1 user_ms=55 kernel_ms=0 wall_ms=1100 max_ms=1100"));
    thread.background=true;
    dispatch(&thread,&state,true,false,"begin:rows","gdi32.dll");g_ticks+=1100;
    dispatch(&thread,&state,true,false,"held:rows","gdi32.dll");
    assert(records==2 && !reply.status && state.gdi_dropped==1 && !state.gdi[0].costs[0].calls);
    struct w32_wait_budget *wait=wait_budget(&state,thread.tid,true);
    assert(wait);wait->pending=1;wait->defer_word=true;
    dispatch(&thread,&state,true,false,"flush","gdi32.dll");
    assert(records==2 && !wait->pending && state.wait_trace_dropped==1);
    thread.background=false;
    unsigned before=records;
    dispatch(&thread,&state,true,false,"end:bogus","gdi32.dll");
    dispatch(&thread,&state,true,false,"begin:mono","other.dll");assert(records==before);
    dispatch(&thread,&state,false,true,"74800:24:48:7:9:640:100:8","comctl32.dll");
    assert(records==before+1 && strstr(last,"stream=74800 frames=24 avg_us=2000 max_ms=7 mask_hits=9 source=640x100@8"));
    before=records;
    const char *bad[]={"",":1:2:3:4:5:6:7","1:0:2:3:4:5:6:7","1:2:3:4:5:6:7",
        "1:2:3:4:5:6:7:8:9","1:4294967296:3:4:5:6:7:8","1:2:3:4:5:6:7:x"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) dispatch(&thread,&state,false,true,bad[i],"comctl32.dll");
    dispatch(&thread,&state,false,true,"1:2:3:4:5:6:7:8","other.dll");assert(records==before);
    for (unsigned i=0;i<20;i++) dispatch(&thread,&state,false,true,"1:2:3:4:5:6:7:8","msvfw32.dll");
    assert(state.frame_dropped==5);
    g_ticks+=1000;dispatch(&thread,&state,false,true,"1:2:3:4:5:6:7:8","msvfw32.dll");
    assert(strstr(last,"suppressed=5") && !state.frame_dropped);
    puts("PASS fx-hlmenu8 production CPU/frame dispatch, numeric bounds, rates and IRQ-free output");return 0;
}
