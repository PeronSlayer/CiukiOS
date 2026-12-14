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
/* Round 7: threads the recorder creates, and those it creates on the input
 * thread once the desktop has started (desk_trace_prepare returned). */
static unsigned creations, input_creations, desktop_started;
static int create_writer(pthread_t *t, const pthread_attr_t *a, void *(*run)(void *), void *arg)
{
    if (refuse_worker) return EAGAIN;
    creations++;
    if (desktop_started && pthread_equal(pthread_self(),frame_thread)) input_creations++;
    return pthread_create(t,a,run,arg);
}
static unsigned allocation_slow, input_allocations, worker_allocations;
/* Round 7: the capture buffers (8 MiB and more each) and who frees them. */
static pthread_mutex_t buffer_lock=PTHREAD_MUTEX_INITIALIZER;
static void *buffers[16];
static unsigned buffer_allocations, input_frees, worker_frees;
static void *slow_allocate(size_t n)
{
    if (allocation_slow) {
        if (pthread_equal(pthread_self(),frame_thread)) input_allocations++;
        else __atomic_add_fetch(&worker_allocations,1,__ATOMIC_RELAXED);
        struct timespec nap={0,50000000}; nanosleep(&nap,NULL);
    }
    void *p=malloc(n);
    if (p && n>=DESK_TRACE_CAP) {
        pthread_mutex_lock(&buffer_lock);
        unsigned k=0; while (k<16 && buffers[k]) k++;
        assert(k<16); buffers[k]=p; buffer_allocations++;
        pthread_mutex_unlock(&buffer_lock);
    }
    return p;
}
static void counted_free(void *p)
{
    pthread_mutex_lock(&buffer_lock);
    for (unsigned k=0;p && k<16;k++) if (buffers[k]==p) {
        buffers[k]=NULL;
        if (pthread_equal(pthread_self(),frame_thread)) input_frees++; else worker_frees++;
    }
    pthread_mutex_unlock(&buffer_lock);
    free(p);
}
/* Round 8: the worker's sleeps (it polled every millisecond while a capture
 * was armed; it waits on its condition now). */
static unsigned worker_sleeps;
static int counted_sleep(const struct timespec *t, struct timespec *left)
{
    if (!pthread_equal(pthread_self(),frame_thread)) __atomic_add_fetch(&worker_sleeps,1,__ATOMIC_RELAXED);
    return nanosleep(t,left);
}
#define nanosleep counted_sleep
#define malloc slow_allocate
#define free counted_free
#define pthread_create create_writer
#define open slow_open
#define write slow_write
#define close(...) slow_close(__VA_ARGS__)
#include "../../../apps/desktop/animation_trace.inc"
#undef nanosleep
#undef malloc
#undef free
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
int main(int argc, char **argv)
{
    static struct desktop d;
    frame_thread=pthread_self(); d.time_ns=wall_ns; d.width=8; d.height=4; d.lfb_bytes_per_pixel=4;
    strcpy(d.sh.profile.documents,"/nonexistent-trace-test");
    if (argc>1 && !strcmp(argv[1],"unavailable")) {
        /* The desktop could not create the worker when it started. Arming
         * answers at once; nothing is created, opened or left armed. */
        refuse_worker=1;
        assert(desk_trace_prepare()<0);
        assert((desk_trace_arm)(&d,1)==-EAGAIN && !d.workload_trace);
        desk_trace_idle(&d);
        assert(!creations && !opened && !closed && !buffer_allocations);
        puts("PASS unavailable writer: arming refused, no thread, no buffer, no frame-thread I/O");
        return 0;
    }
    /* Desktop start (desktop.c): the worker is created here, once. */
    assert(!desk_trace_prepare());
    desktop_started=1;
    allocation_slow=1;
    uint64_t arm_begin=wall_ns();
    /* Call the actual non-waiting SSH entry, not the ready test helper. */
    assert(!(desk_trace_arm)(&d,1));
    /* Both Round 7 conditions of this first capture are reported before
     * either stops the test, so a frozen source shows each of them. */
    unsigned round7=0;
    if (input_creations) { fprintf(stderr,"ROUND7 arming created %u thread(s) on the input thread\n",input_creations); round7++; }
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
    if (input_frees || worker_frees!=3) { fprintf(stderr,"ROUND7 capture buffers freed: input thread=%u worker=%u\n",input_frees,worker_frees); round7++; }
    assert(!round7);
    puts("PASS capture allocation: input_allocations=0 worker_allocations=3 controls=100 cancel during preparation, buffers freed by the worker");
    /* Round 8: a capture armed and ready with nothing to record, as on the
     * trial machine between `ciuki-update desktop trace=N` and the first
     * motion. The worker makes no timed wake-up meanwhile (the reviewed
     * source: one a millisecond), and still hears the capture's end: the
     * motion's END is written at once. */
    mode=9; entered=released=0; opened=closed=0;
    assert(!desk_trace_arm(&d,1));
    desk_trace_idle(&d);
    for (unsigned k=0;k<20;k++) nap();   /* the worker has reached its wait */
    unsigned slept=__atomic_load_n(&worker_sleeps,__ATOMIC_RELAXED);
    { struct timespec quiet={0,200000000}; nanosleep(&quiet,NULL); }
    slept=__atomic_load_n(&worker_sleeps,__ATOMIC_RELAXED)-slept;
    if (slept) fprintf(stderr,"ROUND8 capture worker made %u timed wake-ups in 200 ms, armed with nothing to record\n",slept);
    desk_trace_begin(&d,1,0,(struct desk_box){0,0,1,1},(struct desk_box){0,0,8,4});
    uint64_t sealed_at=wall_ns(); desk_trace_idle(&d);   /* END and the hand-over */
    while (d.workload_trace) { assert(wall_ns()<sealed_at+2000000000ull); desk_trace_idle(&d); nap(); }
    uint64_t heard=wall_ns()-sealed_at;
    assert(opened==1 && closed==1);
    assert(!slept);
    printf("PASS capture worker asleep while armed: timed wake-ups in 200 ms=0, END written and capture ended %llu us after the seal\n",
        (unsigned long long)(heard/1000u));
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
    /* Round 7: three captures in a row (two rotations), then the end of
     * the last one, with a motion running when its buffers go back: the
     * one worker serves them all, the rotations keep the buffers, and no
     * buffer is ever freed on the input thread. */
    mode=9; entered=released=0; opened=closed=0;
    unsigned allocated=buffer_allocations;
    assert(!desk_trace_arm(&d,3));
    for (unsigned capture=0;capture<3;capture++) {
        desk_trace_begin(&d,1,0,(struct desk_box){0,0,1,1},(struct desk_box){0,0,8,4});
        desk_trace_idle(&d);   /* END and the hand-over */
        if (capture==2) d.animation.active=1;   /* the next motion is running when the last capture ends */
        uint64_t until=wall_ns()+2000000000ull;
        while (d.workload_trace && (d.workload_trace->writing || !desk_trace_ready(&d))) {
            assert(wall_ns()<until);
            if (capture<2) assert(desk_trace_remaining(&d));
            desk_trace_idle(&d); nap();
        }
    }
    d.animation.active=0;
    assert(!d.workload_trace && opened==3 && closed==3);
    if (input_creations || creations!=1 || input_frees || buffer_allocations!=allocated+3)
        fprintf(stderr,"rotation: threads created=%u (on the input thread after start=%u) buffers allocated=%u input frees=%u\n",
            creations,input_creations,buffer_allocations-allocated,input_frees);
    assert(creations==1 && !input_creations);
    assert(buffer_allocations==allocated+3 && !input_frees);
    for (unsigned k=0;k<16;k++) assert(!buffers[k]);
    printf("PASS capture worker: threads_created=1 input_thread_creations=0 rotations=2 buffers_reused=1 input_thread_frees=0 worker_frees=%u\n",worker_frees);
    return 0;
}
