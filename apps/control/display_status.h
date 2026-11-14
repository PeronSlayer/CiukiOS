/* Nonblocking 3D status cache. Worker-owned query data is adopted only after
 * join; changing mode/generation cannot publish a stale answer to the UI.
 * SPDX-License-Identifier: MIT */
#ifndef CP_DISPLAY_STATUS_H
#define CP_DISPLAY_STATUS_H
#include <ciuki/abi.h>
#include <stdint.h>
#include <string.h>
#include "job.h"
struct cp_display_status_key { unsigned width, height, bpp, generation; };
struct cp_display_status {
    struct cp_job job;
    struct cp_display_status_key requested, cached_key;
    struct ciuki_r3d_caps result, cached;
    int error, cached_error, valid;
    uint64_t next;
    int (*query)(void *, const struct cp_display_status_key *, struct ciuki_r3d_caps *);
    void *ctx;
};
static inline int cp_display_status_matches(struct cp_display_status_key a,struct cp_display_status_key b)
{ return a.width==b.width && a.height==b.height && a.bpp==b.bpp && a.generation==b.generation; }
static inline void cp_display_status_work(void *ctx)
{
    struct cp_display_status *s=ctx;
    s->error=s->query(s->ctx,&s->requested,&s->result);
}
static inline int cp_display_status_poll(struct cp_display_status *s,uint64_t now)
{
    if (!cp_job_ready(&s->job)) return 0;
    cp_job_finish(&s->job);
    s->cached=s->result; s->cached_key=s->requested; s->cached_error=s->error;
    s->valid=1; s->next=now+2000000000ull;
    return 1;
}
static inline int cp_display_status_read(struct cp_display_status *s,struct cp_display_status_key key,
    struct ciuki_r3d_caps *out,uint64_t now,
    int (*query)(void *,const struct cp_display_status_key *,struct ciuki_r3d_caps *),void *ctx,
    void (*notify)(void *),void *notify_ctx)
{
    int matching=s->valid && cp_display_status_matches(key,s->cached_key);
    if ((!matching || now>=s->next) && !s->job.started) {
        s->requested=key; s->query=query; s->ctx=ctx;
        memset(&s->result,0,sizeof(s->result)); s->error=-EAGAIN;
        int error=cp_job_start(&s->job,cp_display_status_work,s,notify,notify_ctx);
        if (error && !matching) return error;
    }
    if (!matching) return -EAGAIN;
    *out=s->cached;
    return s->cached_error;
}
#endif
