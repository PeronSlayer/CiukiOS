/* SPDX-License-Identifier: MIT
 * Control Panel jobs publish private results, then signal the UI wait set.
 * The owner joins before adopting or releasing any worker-owned data. */
#ifndef CIUKI_CONTROL_JOB_H
#define CIUKI_CONTROL_JOB_H
#include <pthread.h>
#include <errno.h>
struct cp_job {
    pthread_t thread;
    void (*work)(void *), (*notify)(void *);
    void *arg, *notify_ctx;
    int started, done, shared;
};
/* fx-acc27: a process whose persistent workers fill its thread budget
 * (CIUKI_PROCESS_THREAD_MAX, pthread_create EAGAIN) may run a job on one of
 * those workers instead. The desktop defines it (its launcher worker); the
 * weak no-op defaults below keep the plain thread-per-job behaviour
 * elsewhere (application ELFs may not carry undefined weak symbols). img26: the
 * desktop's sixteen persistent threads made every on-demand job fail with
 * -11 (self-test registry backup, folder actions, media removal). */
#ifdef CP_JOB_OVERFLOW_PROVIDER /* the desktop: strong definitions in desktop.c */
int cp_job_overflow(struct cp_job *job);
void cp_job_overflow_wait(struct cp_job *job); /* until done */
#else
__attribute__((weak)) int cp_job_overflow(struct cp_job *job) { (void)job; return -EAGAIN; }
__attribute__((weak)) void cp_job_overflow_wait(struct cp_job *job) { (void)job; } /* until done */
#endif
static inline void *cp_job_worker(void *arg)
{
    struct cp_job *job=arg;
    job->work(job->arg);
    /* A shared job may be finished and freed as soon as done is visible. */
    void (*notify)(void *)=job->notify; void *ctx=job->notify_ctx;
    __atomic_store_n(&job->done,1,__ATOMIC_RELEASE);
    if (notify) notify(ctx);
    return NULL;
}
static inline int cp_job_start(struct cp_job *job, void (*work)(void *), void *arg,
                               void (*notify)(void *), void *ctx)
{
    if (job->started) return -EBUSY;
    job->work=work; job->arg=arg; job->notify=notify; job->notify_ctx=ctx;
    __atomic_store_n(&job->done,0,__ATOMIC_RELEASE);
    job->shared=0;
    int error=pthread_create(&job->thread,NULL,cp_job_worker,job);
    if (error==EAGAIN) {
        job->shared=1;
        if (!cp_job_overflow(job)) { job->started=1; return 0; }
        job->shared=0;
    }
    if (error) return -error;
    job->started=1;
    return 0;
}
static inline int cp_job_ready(struct cp_job *job)
{ return job->started && __atomic_load_n(&job->done,__ATOMIC_ACQUIRE); }
static inline void cp_job_finish(struct cp_job *job)
{
    if (!job->started) return;
    if (job->shared) {
        /* No thread to join: wait for the shared worker's completion. */
        cp_job_overflow_wait(job);
        job->shared=0;
    } else pthread_join(job->thread,NULL);
    job->started=0;
}
#endif
