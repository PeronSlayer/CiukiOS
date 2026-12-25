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
#include <ciuki/kernel.h>
#include <ciuki/sync.h>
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
    bool started;
    unsigned summary;
} read_trace;
#ifndef FS_HOST
static void read_trace_drain(void *unused);
static struct kwork_latch read_trace_work=KWORK_LATCH(read_trace_drain,0);
static struct ktimer read_trace_timer;
static const uint32_t read_trace_generation=1;
#endif
static void read_trace_raise(void) {
#ifndef FS_HOST
    kwork_latch_raise(&read_trace_work);
#endif
}
/* A summary opens a 1000-tick cooldown independent of producer windows.
 * Its expiry reconciles late losses even when no further read occurs. The
 * static timer only raises the worker; it never reaches the serial sink. */
static inline void read_trace_expire(void *unused,uint32_t generation,unsigned kind) {
    (void)unused;(void)generation;(void)kind;
    __atomic_store_n(&read_trace.summary,0,__ATOMIC_RELAXED);
    read_trace_raise();
}
#if !defined(FS_HOST) || defined(READ_TRACE_HOST_DRAIN)
static void read_trace_cooldown(void) {
#ifndef FS_HOST
    ktimer_arm(&read_trace_timer,g_ticks+1000,0,&read_trace_timer,
        &read_trace_generation,read_trace_expire);
#endif
}
#endif
static void read_trace_lost(void) {
    __atomic_fetch_add(&read_trace.dropped,1,__ATOMIC_RELAXED);
    __atomic_fetch_add(&read_trace.total_dropped,1,__ATOMIC_RELAXED);
}
static void read_trace_emit(uint32_t tick,const char *fmt,...) {
    uint32_t flags;
    if(!read_trace_take(&flags)){read_trace_lost();read_trace_raise();return;}
    if(!read_trace.started || (uint32_t)(tick-read_trace.window)>=1000){
        read_trace.started=true;read_trace.window=tick;read_trace.used=0;
    }
    if(read_trace.used==READ_TRACE_RECORDS || read_trace.count==READ_TRACE_RECORDS){
        read_trace_lost();read_trace_drop(flags);read_trace_raise();return;
    }
    unsigned at=(read_trace.next+read_trace.count)%READ_TRACE_RECORDS;
    va_list ap;va_start(ap,fmt);
    int n=read_trace_format(read_trace.lines[at],READ_TRACE_BYTES,fmt,ap);
    va_end(ap);
    if(n<0 || (unsigned)n>=READ_TRACE_BYTES)read_trace_lost();
    else {read_trace.count++;read_trace.used++;}
    read_trace_drop(flags);read_trace_raise();
}
/* Host producers have no kwork dispatcher. Compile the consumer only when a
 * fixture supplies an explicit drain seam; kernel producers always have it. */
#if !defined(FS_HOST) || defined(READ_TRACE_HOST_DRAIN)
static void read_trace_drain(void *unused) {
    (void)unused;char line[READ_TRACE_BYTES];uint32_t flags,dropped=0,total=0,window;bool have=false,again=false;
    if(!read_trace_take(&flags)){read_trace_raise();return;}
    if(read_trace.count){
        memcpy(line,read_trace.lines[read_trace.next],sizeof(line));
        read_trace.next=(read_trace.next+1)%READ_TRACE_RECORDS;read_trace.count--;have=true;
    }else if(!__atomic_load_n(&read_trace.summary,__ATOMIC_RELAXED)){
        dropped=__atomic_exchange_n(&read_trace.dropped,0,__ATOMIC_RELAXED);
        total=__atomic_load_n(&read_trace.total_dropped,__ATOMIC_RELAXED);
        if(dropped){
            __atomic_store_n(&read_trace.summary,1,__ATOMIC_RELAXED);
            read_trace_cooldown();
        }
    }
    again=read_trace.count || (have&&!__atomic_load_n(&read_trace.summary,__ATOMIC_RELAXED)&&__atomic_load_n(&read_trace.dropped,__ATOMIC_RELAXED));
    window=read_trace.window;
    read_trace_drop(flags);
    /* Only the deferred worker reaches the sink. The ordinary klog buffer
     * truncates at 254 bytes. Use output.c's long, non-waiting sink for
     * complete packet and filesystem records. Host fixtures supply a sink.
     * Eight records per 1000 producer ticks. Loss summaries have a separate
     * 1000-kernel-tick cooldown; the timer reports the final quiet delta. */
    if(have) {
#ifndef FS_HOST
        extern void w32_log_nowait(const char *,...) __attribute__((weak));
        if(w32_log_nowait) w32_log_nowait("%s",line);
        else
#endif
            READ_TRACE_LOG("%s",line);
    }
    if(dropped)READ_TRACE_SUMMARY(dropped,total,window);
    if(again)read_trace_raise();
}
#endif
#undef READ_TRACE_HOST_DRAIN
#undef read_trace_format
#undef READ_TRACE_LOG
#undef READ_TRACE_SUMMARY
