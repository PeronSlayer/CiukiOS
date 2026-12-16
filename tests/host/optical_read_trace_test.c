/* Real deferred-queue mechanism; no FS locks, I/O or sleeps at capture.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
static void sink(const char *,...);
#define READ_TRACE_LOG sink
#define READ_TRACE_SUMMARY(...) sink("[optical] trace-summary family=fixture dropped=%u total_dropped=%u window_tick=%u",__VA_ARGS__)
#define READ_TRACE_HOST_DRAIN
#include "../../src/kernel/core/optical_read_trace.h"
static unsigned records,summaries;static bool sink_busy;
static void sink(const char *fmt,...) {
    assert(sink_busy);char line[512];va_list ap;va_start(ap,fmt);vsnprintf(line,sizeof(line),fmt,ap);va_end(ap);
    if(strstr(line,"trace-summary"))summaries++;
    else {assert(strstr(line,"copied"));records++;}
}
static void drain(void) {
    sink_busy=true;
    while(read_trace.count)read_trace_drain(0);
    read_trace_drain(0);sink_busy=false;
}
int main(void) {
    char name[]="copied";
    for(unsigned i=0;i<100;i++)read_trace_emit(0xffffff00,"%s %u",name,i);
    memset(name,'x',sizeof(name)-1);
    assert(!records&&!summaries&&read_trace.count==8);
    drain();assert(records==8&&summaries==1&&read_trace.total_dropped==92);
    /* Summary itself has a budget, even with a worker turn per failed read. */
    for(unsigned i=0;i<100;i++){read_trace_emit(0xffffff01,"copied");drain();}
    assert(records==8&&summaries==1&&read_trace.total_dropped==192);
    /* Host seam for the timer: final losses are reported without a producer. */
    read_trace_expire(0,1,0);drain();
    assert(records==8&&summaries==2&&!read_trace.dropped);
    /* Wrap and bounded record-window reset do not reset summary cooldown. */
    read_trace_emit(1000,"copied");drain();assert(records==9&&summaries==2);
    assert(!read_trace.dropped&&read_trace.total_dropped==192);
    /* Host contention is a drop, not a blocking mutex acquisition. */
    assert(!pthread_mutex_lock(&read_trace_lock));read_trace_emit(1000,"copied");
    assert(!pthread_mutex_unlock(&read_trace_lock));assert(read_trace.total_dropped==193);
    read_trace_expire(0,1,0);drain();assert(summaries==3&&!read_trace.dropped);
    puts("PASS optical trace: deferred owned snapshots, 8 records/1000 ticks, coalesced cumulative losses, wrap, contention");
}
