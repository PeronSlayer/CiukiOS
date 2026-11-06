/* SPDX-License-Identifier: MIT; bounded connection/FID/PID byte-range locks. */
#include "share.h"
#include <string.h>
#include <stdlib.h>
#define LOCKED 0xc0000055u
#define NOT_LOCKED 0xc000007eu
static int overlap(uint64_t a,uint64_t an,uint64_t b,uint64_t bn)
{
    /* MS-FSA 2.1.4.10: only {0,0} is unconditionally empty. A zero-length
     * range at a nonzero offset can overlap the interior of another range.
     * Callers validate nonzero lengths before these inclusive additions. */
    if ((!a && !an) || (!b && !bn)) return 0;
    return a<=b+bn-1 && b<=a+an-1;
}
static const struct ns_handle *owner_handle(const struct ns_session *s,uint16_t id)
{ for (unsigned i=0;i<NS_HANDLES;i++) if (s->handles[i].id==id) return &s->handles[i];return NULL; }
static int conflict(const struct ns_session *s,const struct ns_handle *h,uint64_t at,uint64_t n,int write,int own)
{
    for (unsigned i=0;i<NS_LOCKS;i++) {
        const struct ns_lock *l=&s->locks[i];if (!l->used || (own && l->fid==h->id && !l->shared)) continue;
        const struct ns_handle *other=owner_handle(s,l->fid);
        if (other && ns_equal(other->path,h->path) && (write || !l->shared) && overlap(at,n,l->offset,l->length)) return 1;
    }return 0;
}
int ns_lock_conflict(const struct ns_session *s,const struct ns_handle *h,uint64_t at,uint64_t n,int write)
{
    if (n && n-1>UINT64_MAX-at) return 1;
    if (conflict(s,h,at,n,write,1)) return 1;
    for (unsigned i=0;i<s->peer_count;i++) if (s->peers[i] && s->peers[i]!=s && conflict(s->peers[i],h,at,n,write,0)) return 1;
    return 0;
}
uint32_t ns_lock_apply(struct ns_session *s,const struct ns_handle *h,const struct ns_lock *ranges,unsigned unlocks,unsigned locks)
{
    if (unlocks+locks>NS_LOCKS) return 0xc000009au;
    struct ns_lock *next=malloc(sizeof(s->locks));
    if (!next) return 0xc000009au;
    memcpy(next,s->locks,sizeof(s->locks));uint32_t error=0;
    for (unsigned i=0;i<unlocks;i++) {
        const struct ns_lock *r=&ranges[i];unsigned j=0;
        while (j<NS_LOCKS && !(next[j].used && next[j].fid==h->id && next[j].pid==r->pid && next[j].offset==r->offset && next[j].length==r->length)) j++;
        if (j==NS_LOCKS) { error=NOT_LOCKED;break; }next[j].used=0;
    }
    for (unsigned i=unlocks;!error && i<unlocks+locks;i++) {
        const struct ns_lock *r=&ranges[i];
        if (r->length && r->length-1>UINT64_MAX-r->offset) { error=0xc000000du;break; }
        for (unsigned j=0;j<NS_LOCKS;j++) if (next[j].used) {
            const struct ns_handle *other=owner_handle(s,next[j].fid);
            if (other && ns_equal(other->path,h->path) && (!r->shared || !next[j].shared) && overlap(r->offset,r->length,next[j].offset,next[j].length)) { error=LOCKED;break; }
        }
        for (unsigned j=0;!error && j<s->peer_count;j++) if (s->peers[j] && s->peers[j]!=s && conflict(s->peers[j],h,r->offset,r->length,!r->shared,0)) error=LOCKED;
        if (error) break;
        unsigned slot=0;while (slot<NS_LOCKS && next[slot].used) slot++;
        if (slot==NS_LOCKS) { error=0xc000009au;break; }
        next[slot]=*r;next[slot].fid=h->id;next[slot].used=1;
    }
    if (!error) memcpy(s->locks,next,sizeof(s->locks));free(next);return error;
}
void ns_locks_close(struct ns_session *s,uint16_t id)
{ for (unsigned i=0;i<NS_LOCKS;i++) if (s->locks[i].fid==id) s->locks[i].used=0; }
