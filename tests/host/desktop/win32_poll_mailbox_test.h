/* SPDX-License-Identifier: MIT
 * Included after production win32_native.c by the host wrapper, never shipped.
 * Exercise real desk_w32_poll with a preempted owner of each mailbox. */
#include <assert.h>
extern int __real_clock_gettime(clockid_t,struct timespec *);
static pthread_mutex_t stall2_gate=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t stall2_changed=PTHREAD_COND_INITIALIZER;
static int stall2_held;
static uint64_t stall2_real_ns(void)
{
    struct timespec t; assert(!__real_clock_gettime(CLOCK_MONOTONIC,&t));
    return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec;
}
static void stall2_wake(void *ctx) { (void)ctx; }
static void *stall2_holder(void *arg)
{
    pthread_mutex_t *lock=arg; pthread_mutex_lock(lock);
    pthread_mutex_lock(&stall2_gate); stall2_held=1; pthread_cond_signal(&stall2_changed); pthread_mutex_unlock(&stall2_gate);
    struct timespec delay={0,650000000}; nanosleep(&delay,NULL);
    pthread_mutex_unlock(lock); return NULL;
}
void fx_deskstall2_poll(struct desktop *d)
{
    owner=d; d->wake=stall2_wake; role_server=1; w32_session_open=0;
    pthread_mutex_t *locks[]={&broker.lock,&idle_lock,&launch_lock};
    const char *names[]={"broker","idle","launch"};
    for (unsigned k=0;k<3;k++) {
        pthread_mutex_lock(&idle_lock);
        idle_polled=1; idle_last=clock_ns()/1000000;
        pthread_mutex_unlock(&idle_lock);
        if (k==2) {
            pthread_mutex_lock(&launch_lock);
            pending=(struct launch_mailbox){.ready=1,.fd=61,.pid=701,.kind=DESK_W32_PE};
            strcpy(pending.title,"Mailbox fixture");
            __atomic_store_n(&launch_published,1,__ATOMIC_RELEASE);
            pthread_mutex_unlock(&launch_lock);
        }
        stall2_held=0; pthread_t holder; assert(!pthread_create(&holder,NULL,stall2_holder,locks[k]));
        pthread_mutex_lock(&stall2_gate);
        while (!stall2_held) pthread_cond_wait(&stall2_changed,&stall2_gate);
        pthread_mutex_unlock(&stall2_gate);
        uint64_t begin=stall2_real_ns(),max=0; unsigned turns=0;
        do {
            uint64_t at=stall2_real_ns(); d->mailbox_retry=0;
            desk_w32_poll(d);
            uint64_t elapsed=stall2_real_ns()-at; if (elapsed>max) max=elapsed;
            assert(elapsed<20000000ull && d->mailbox_retry);
            if (k==2) assert(__atomic_load_n(&launch_published,__ATOMIC_ACQUIRE));
            ++turns; struct timespec pause={0,1000000}; nanosleep(&pause,NULL);
        } while (stall2_real_ns()-begin<500000000ull);
        assert(turns>100); assert(!pthread_join(holder,NULL));
        desk_w32_poll(d);
        if (k==2) {
            assert(!__atomic_load_n(&launch_published,__ATOMIC_ACQUIRE));
            assert(d->clients[1].pid==701 && d->clients[1].awaiting_frame);
        }
        printf("PASS fx-deskstall2 Win32 %s: held_ms=650 turns=%u max_us=%llu bound_us=20000 retry=1\n",
            names[k],turns,(unsigned long long)(max/1000));
    }
}
