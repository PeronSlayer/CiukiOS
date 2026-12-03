/* SPDX-License-Identifier: MIT
 * A blocked filesystem and an EINTR storm must never own the frame thread. */
#include "../../../apps/desktop/desktop.h"
#include <assert.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
static pthread_t frame_thread;
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static unsigned entered, released, off_thread, mode, calls, opened, closed;
static uint64_t wall_ns(void)
{ struct timespec ts; assert(!clock_gettime(CLOCK_MONOTONIC,&ts)); return (uint64_t)ts.tv_sec*1000000000ull+ts.tv_nsec; }
static void stall(unsigned phase)
{
    pthread_mutex_lock(&lock);
    if (!pthread_equal(pthread_self(),frame_thread)) off_thread++;
    if (mode==phase) { entered=1; pthread_cond_broadcast(&changed); while (!released) pthread_cond_wait(&changed,&lock); }
    pthread_mutex_unlock(&lock);
}
static int slow_open(const char *p, int flags, ...)
{ (void)p; (void)flags; stall(0); opened++; return 99; }
static ssize_t slow_write(int fd, const void *p, size_t n)
{
    (void)fd; (void)p; calls++;
    if (mode==1) {
        pthread_mutex_lock(&lock); entered=1; pthread_cond_broadcast(&changed);
        unsigned stop=released; pthread_mutex_unlock(&lock);
        if (!stop) { errno=EINTR; return -1; }
    }
    stall(3); return (ssize_t)(n>17 ? 17 : n);
}
static int slow_close(int fd) { (void)fd; stall(2); closed++; return 0; }
static unsigned refuse_worker;
static int create_writer(pthread_t *t, const pthread_attr_t *a, void *(*run)(void *), void *arg)
{ return refuse_worker ? EAGAIN : pthread_create(t,a,run,arg); }
static unsigned allocation_slow, input_allocations, worker_allocations;
static void *slow_allocate(size_t n)
{
    if (allocation_slow) {
        if (pthread_equal(pthread_self(),frame_thread)) input_allocations++;
        else __atomic_add_fetch(&worker_allocations,1,__ATOMIC_RELAXED);
        struct timespec nap={0,50000000}; nanosleep(&nap,NULL);
    }
    return malloc(n);
}
#define malloc slow_allocate
#define pthread_create create_writer
#define open slow_open
#define write slow_write
#define close(...) slow_close(__VA_ARGS__)
#include "../../../apps/desktop/animation_trace.inc"
#undef malloc
#undef pthread_create
#undef open
#undef write
#undef close

static int arm_ready(struct desktop *d, unsigned n)
{
    int r=desk_trace_arm(d,n);
    if (r || !n || refuse_worker) return r;
    for (unsigned i=0;d->workload_trace && !desk_trace_ready(d);i++) {
        assert(i<5000); desk_trace_idle(d);
        struct timespec nap={0,1000000}; nanosleep(&nap,NULL);
    }
    return 0;
}
#define desk_trace_arm(d,n) arm_ready(d,n)
static void *rescue(void *unused)
{
    (void)unused;
    struct timespec delay={0,150000000}; nanosleep(&delay,NULL);
    pthread_mutex_lock(&lock); released=1; pthread_cond_broadcast(&changed); pthread_mutex_unlock(&lock);
    return NULL;
}
static void nap(void) { struct timespec ts={0,1000000}; nanosleep(&ts,NULL); }
int main(void)
{
    static struct desktop d;
    frame_thread=pthread_self(); d.time_ns=wall_ns; d.width=8; d.height=4; d.lfb_bytes_per_pixel=4;
    strcpy(d.sh.profile.documents,"/nonexistent-trace-test");
    allocation_slow=1;
    uint64_t arm_begin=wall_ns();
    /* Call the actual non-waiting SSH entry, not the ready test helper. */
    assert(!(desk_trace_arm)(&d,1));
    assert(wall_ns()-arm_begin<50000000ull && !input_allocations);
    for (unsigned k=0;k<100;k++) {
        assert((desk_trace_arm)(&d,1)==-EBUSY);
        desk_trace_idle(&d);
    }
    assert(wall_ns()-arm_begin<100000000ull);
    assert(!(desk_trace_arm)(&d,0));
    while (d.workload_trace) { desk_trace_idle(&d); nap(); }
    assert(!input_allocations && worker_allocations==3);
    allocation_slow=0;
    puts("PASS capture allocation: input_allocations=0 worker_allocations=3 controls=100 cancel during preparation");
    for (mode=0;mode<4;mode++) {
        entered=released=off_thread=calls=opened=closed=0;
        assert(!desk_trace_arm(&d,2));
        desk_trace_begin(&d,1,0,(struct desk_box){0,0,1,1},(struct desk_box){0,0,8,4});
        pthread_t watchdog; assert(!pthread_create(&watchdog,NULL,rescue,NULL));
        uint64_t start=wall_ns(); desk_trace_idle(&d);
        uint64_t handoff=wall_ns()-start;
        /* The rescue prevents a pre-fix synchronous writer hanging the
         * test; it does not make that writer pass the 50 ms handoff gate. */
        assert(handoff<50000000ull);
        uint64_t until=wall_ns()+1000000000ull;
        for (;;) {
            pthread_mutex_lock(&lock); unsigned seen=entered; pthread_mutex_unlock(&lock);
            if (seen) break;
            assert(wall_ns()<until); nap();
        }
        /* This is the frame-thread cancellation entry used by SSH. Serve
         * 100 input turns while the filesystem call is still blocked. */
        assert(desk_trace_arm(&d,1)==-EBUSY);
        assert(!desk_trace_arm(&d,0));
        for (unsigned i=0;i<100;i++) {
            assert(!desk_trace_arm(&d,0)); /* serve another control request */
            assert(!desk_trace_remaining(&d)); desk_trace_idle(&d);
        }
        assert(wall_ns()-start<100000000ull);
        assert(!pthread_join(watchdog,NULL));
        while (d.workload_trace) { assert(wall_ns()<until); desk_trace_idle(&d); nap(); }
        assert(off_thread && opened==1 && closed==1);
        if (mode==1) assert(calls>0);
        printf("PASS capture persistence mode=%u handoff_us=%llu input_turns=100 cancellation=served\n",
               mode,(unsigned long long)(handoff/1000u));
    }
    refuse_worker=1; opened=closed=0;
    assert(!desk_trace_arm(&d,1));
    desk_trace_begin(&d,1,0,(struct desk_box){0,0,1,1},(struct desk_box){0,0,8,4});
    desk_trace_idle(&d); desk_trace_idle(&d);
    assert(!d.workload_trace && !opened && !closed);
    puts("PASS unavailable writer: capture dropped without frame-thread I/O");
    return 0;
}
