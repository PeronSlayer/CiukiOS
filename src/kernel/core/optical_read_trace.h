/* Private instance per optical producer. Bounded deferred evidence, never
 * serial backpressure in a filesystem/channel owner. SPDX-License-Identifier: GPL-2.0-only */
#include <stdarg.h>
#include <ciuki/work.h>
#ifdef FS_HOST
#include <pthread.h>
#include <stdio.h>
#define read_trace_format vsnprintf
static pthread_mutex_t read_trace_lock = PTHREAD_MUTEX_INITIALIZER;
static bool read_trace_take(uint32_t *flags) { *flags=0; return !pthread_mutex_trylock(&read_trace_lock); }
static void read_trace_drop(uint32_t flags) { (void)flags; pthread_mutex_unlock(&read_trace_lock); }
#else
#include <ciuki/cpu.h>
#define read_trace_format kvsnprintf
static bool read_trace_take(uint32_t *flags) { *flags=irq_save(); return true; }
static void read_trace_drop(uint32_t flags) { irq_restore(flags); }
#endif
#define READ_TRACE_RECORDS 8u
#define READ_TRACE_BYTES 512u
static struct {
    char lines[READ_TRACE_RECORDS][READ_TRACE_BYTES];
    unsigned next,count,used;
    uint32_t window,dropped,total_dropped;
    bool started,summary;
} read_trace;
static void read_trace_drain(void *unused);
#ifndef FS_HOST
static struct kwork_latch read_trace_work=KWORK_LATCH(read_trace_drain,0);
#endif
static void read_trace_raise(void) {
#ifndef FS_HOST
    kwork_latch_raise(&read_trace_work);
#endif
}
static void read_trace_lost(void) {
    __atomic_fetch_add(&read_trace.dropped,1,__ATOMIC_RELAXED);
    __atomic_fetch_add(&read_trace.total_dropped,1,__ATOMIC_RELAXED);
}
static void read_trace_emit(uint32_t tick,const char *fmt,...) {
    uint32_t flags;
    if(!read_trace_take(&flags)){read_trace_lost();return;}
    if(!read_trace.started || (uint32_t)(tick-read_trace.window)>=1000){
        read_trace.started=true;read_trace.window=tick;read_trace.used=0;read_trace.summary=false;
    }
    if(read_trace.used==READ_TRACE_RECORDS || read_trace.count==READ_TRACE_RECORDS){
        bool notify=read_trace.count || !read_trace.summary;
        read_trace_lost();read_trace_drop(flags);if(notify)read_trace_raise();return;
    }
    unsigned at=(read_trace.next+read_trace.count)%READ_TRACE_RECORDS;
    va_list ap;va_start(ap,fmt);
    int n=read_trace_format(read_trace.lines[at],READ_TRACE_BYTES,fmt,ap);
    va_end(ap);
    if(n<0 || (unsigned)n>=READ_TRACE_BYTES)read_trace_lost();
    else {read_trace.count++;read_trace.used++;}
    read_trace_drop(flags);read_trace_raise();
}
static void read_trace_drain(void *unused) {
    (void)unused;char line[READ_TRACE_BYTES];uint32_t flags,dropped=0,total=0,window;bool have=false,again=false;
    if(!read_trace_take(&flags)){read_trace_raise();return;}
    if(read_trace.count){
        memcpy(line,read_trace.lines[read_trace.next],sizeof(line));
        read_trace.next=(read_trace.next+1)%READ_TRACE_RECORDS;read_trace.count--;have=true;
    }else if(!read_trace.summary){
        dropped=__atomic_exchange_n(&read_trace.dropped,0,__ATOMIC_RELAXED);
        total=__atomic_load_n(&read_trace.total_dropped,__ATOMIC_RELAXED);
        if(dropped)read_trace.summary=true;
    }
    again=read_trace.count || (have&&!read_trace.summary&&__atomic_load_n(&read_trace.dropped,__ATOMIC_RELAXED));
    window=read_trace.window;
    read_trace_drop(flags);
    /* Only the deferred worker reaches the sink. Its klog publications are
     * droppable (serial_evidence_begin checks kwork_current), never waits.
     * Eight records plus one cumulative loss summary per 1000 producer ticks.
     * Further losses in that window are summarized on the next active one. */
    if(have)READ_TRACE_LOG("%s",line);
    if(dropped)READ_TRACE_SUMMARY(dropped,total,window);
    if(again)read_trace_raise();
}
#undef read_trace_format
#undef READ_TRACE_LOG
#undef READ_TRACE_SUMMARY
