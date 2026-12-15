/* Real producer/worker/timer path with deterministic scheduling endpoints.
 * No future producer is needed to reconcile final losses.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <ciuki/sync.h>
#include <ciuki/work.h>
/* Mock only hardware and scheduler endpoints, including the serial sink. */
#undef FS_HOST
#define CIUKI_CPU_H
#define CIUKI_KERNEL_H
static volatile uint64_t g_ticks;
static uint32_t interrupts=0x200;
static uint32_t irq_save(void){uint32_t f=interrupts;interrupts=0;return f;}
static void irq_restore(uint32_t f){interrupts=f;}
#define kvsnprintf vsnprintf
static struct ktimer *armed;
static bool worker,capturing;
static unsigned records,summaries,published,last_total;
static void sink(const char *,...);
#define READ_TRACE_LOG sink
#define READ_TRACE_SUMMARY(...) sink("summary dropped=%u total_dropped=%u window_tick=%u",__VA_ARGS__)
#include "../../src/kernel/core/optical_read_trace.h"
void kwork_latch_raise(struct kwork_latch *latch){latch->raised=true;}
void ktimer_arm(struct ktimer *t,uint64_t deadline,unsigned kind,void *owner,
                const uint32_t *generation,ktimer_fn fn){
    assert(worker&&!capturing&&!armed&&generation&&*generation);
    t->deadline=deadline;t->kind=kind;t->owner=owner;t->generation=*generation;t->callback=fn;armed=t;
}
static void sink(const char *fmt,...){
    assert(worker&&!capturing&&interrupts==0x200);
    char line[512];va_list ap;va_start(ap,fmt);vsnprintf(line,sizeof(line),fmt,ap);va_end(ap);
    unsigned delta,total;
    if(sscanf(line,"summary dropped=%u total_dropped=%u",&delta,&total)==2){
        published+=delta;assert(total==published);last_total=total;summaries++;
    }else {assert(strstr(line,"copied"));records++;}
}
static void drain(void){
    worker=true;
    for(unsigned turns=0;read_trace_work.raised;turns++){
        assert(turns<32);read_trace_work.raised=false;read_trace_work.fn(read_trace_work.arg);
    }
    worker=false;
}
static void advance(uint64_t tick){
    g_ticks=tick;
    if(armed&&tick>=armed->deadline){
        struct ktimer *t=armed;armed=0;
        t->callback(t->owner,t->generation,t->kind);
    }
    drain();
}
static void emit(unsigned n){
    capturing=true;
    for(unsigned i=0;i<n;i++)read_trace_emit((uint32_t)g_ticks,"copied %u",i);
    capturing=false;
}
int main(void){
    /* Exercise 32-bit producer-clock wrap and a 64-bit timer deadline. */
    g_ticks=0xfffffff0ull;uint64_t start=g_ticks;
    emit(100);assert(!records&&!summaries);drain();
    assert(records==8&&summaries==1&&published==92);
    /* The reviewed defect: later drops after that summary, followed by
     * silence. A worker turn per failed read must not flood the sink. */
    for(unsigned i=0;i<100;i++){emit(1);drain();}
    assert(records==8&&summaries==1&&read_trace.total_dropped==192);
    advance(start+999);assert(summaries==1);
    advance(start+1000);
    assert(summaries==2&&last_total==192&&published==192&&!read_trace.dropped);
    advance(start+2000);advance(start+10000);
    assert(summaries==2&&!armed&&!read_trace_work.raised);
    /* Renewed activity still has eight records and one summary per period. */
    emit(100);drain();assert(records==16&&summaries==3&&published==284);
    emit(100);drain();assert(summaries==3);
    advance(start+11000);
    assert(summaries==4&&published==384&&last_total==read_trace.total_dropped&&!read_trace.dropped);
    puts("PASS R4 optical timer reconciles quiet final losses with bounded summaries and exact totals");
}
