/* Production nonblocking status job with a deliberately stalled kernel query.
 * No timing assumptions: condition variables hold/release each worker.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/control/display_status.h"
#include <assert.h>
#include <stdio.h>
static struct cp_display_status status;
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static unsigned entered, notified, released;
static int query_error;
static uint64_t fixture_now=100;
static int query(void *ctx,const struct cp_display_status_key *key,struct ciuki_r3d_caps *out)
{
    (void)ctx;pthread_mutex_lock(&lock);
    unsigned call=++entered;pthread_cond_broadcast(&changed);
    while(released<call)pthread_cond_wait(&changed,&lock);
    int error=query_error;
    pthread_mutex_unlock(&lock);
    *out=(struct ciuki_r3d_caps){.version=CIUKI_R3D_VERSION,.generation=key->generation,.features=key->width};
    return error;
}
static void notify(void *ctx)
{ (void)ctx;pthread_mutex_lock(&lock);notified++;pthread_cond_broadcast(&changed);pthread_mutex_unlock(&lock); }
static void wait_started(unsigned count)
{ pthread_mutex_lock(&lock);while(entered<count)pthread_cond_wait(&changed,&lock);pthread_mutex_unlock(&lock); }
static void finish_query(unsigned count,int error)
{
    pthread_mutex_lock(&lock);query_error=error;released=count;pthread_cond_broadcast(&changed);
    while(notified<count)pthread_cond_wait(&changed,&lock);
    pthread_mutex_unlock(&lock);
    assert(cp_display_status_poll(&status,fixture_now));
}
static int read_status(struct cp_display_status_key key,struct ciuki_r3d_caps *out,uint64_t now)
{ return cp_display_status_read(&status,key,out,now,query,NULL,notify,NULL); }
void cp_test_display_status(void)
{
    struct ciuki_r3d_caps out={0};
    struct cp_display_status_key old={1024,768,32,1}, mode={800,600,16,2};
    assert(read_status(old,&out,0)==-EAGAIN);
    wait_started(1);
    /* Returning here while the query is still gated proves no UI wait. */
    for(unsigned i=0;i<100;i++)assert(read_status(mode,&out,0)==-EAGAIN);
    assert(status.requested.width==1024 && !cp_display_status_poll(&status,0));
    finish_query(1,0);
    /* A completion for the old mode cannot satisfy the new mode. */
    assert(read_status(mode,&out,100)==-EAGAIN);wait_started(2);
    finish_query(2,0);
    assert(!read_status(mode,&out,fixture_now+1) && out.features==800 && out.generation==2 && !status.job.started);
    /* Expiry refreshes in a worker while retaining the matching last answer. */
    fixture_now=2000000101ull;
    assert(!read_status(mode,&out,fixture_now));wait_started(3);
    assert(out.generation==2 && status.job.started);
    finish_query(3,-EIO);
    assert(read_status(mode,&out,fixture_now+1)==-EIO && !status.job.started);
    mode.generation=3;
    assert(read_status(mode,&out,fixture_now+1)==-EAGAIN);wait_started(4);
    finish_query(4,0);
    assert(!read_status(mode,&out,fixture_now+1) && out.generation==3);
    /* Also reject a changed pixel format at the same resolution/generation. */
    mode.bpp=32;assert(read_status(mode,&out,fixture_now+1)==-EAGAIN);wait_started(5);
    finish_query(5,0);assert(!read_status(mode,&out,fixture_now+1));
    cp_job_finish(&status.job);
    assert(!pthread_cond_destroy(&changed));assert(!pthread_mutex_destroy(&lock));
    puts("PASS display status: delayed query never blocks UI; one worker, join-before-adopt, mode/format/generation keys, cache expiry and query errors");
}
