/* Private ST-14 coordination. No raw-disk, account or registry bypass.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "recovery_set.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

int sr_manifest_valid(const struct sr_manifest *m)
{
    if(!m || !m->identity.transaction || !m->identity.source_volume ||
       !m->identity.account_generation || !m->identity.owner_generation ||
       !(m->identity.sid[0]|m->identity.sid[1]|m->identity.sid[2]))return 0;
    for(unsigned i=0;i<SR_PARTS;i++)
        if(!m->stream[i].bytes || m->stream[i].bytes>(UINT64_C(1)<<48) || !m->stream[i].generation)return 0;
    return m->stream[SR_ACCOUNTS].generation==m->identity.account_generation &&
           m->stream[SR_OWNERS].generation==m->identity.owner_generation;
}
static int capture_valid(void *ctx,const struct sr_identity *id)
{
    struct sr_capture *c=ctx;
    const struct sr_identity *saved=&c->manifest.identity;
    if(id->transaction!=saved->transaction || id->source_volume!=saved->source_volume ||
       id->account_generation!=saved->account_generation || id->owner_generation!=saved->owner_generation ||
       memcmp(id->sid,saved->sid,sizeof(id->sid)))return -EAGAIN;
    int e=c->ops.authorize(c->ops.ctx,c->auth);
    for(unsigned i=0;!e && i<SR_PARTS;i++)
        e=c->lease[i] ? c->ops.validate(c->ops.ctx,c->lease[i],id,i) : -EAGAIN;
    return e;
}
static int capture_read(void *ctx,unsigned part,uint64_t at,void *out,unsigned n)
{
    struct sr_capture *c=ctx;
    if(part>=SR_PARTS || !out || !n || n>SR_CHUNK ||
       at>c->manifest.stream[part].bytes || n>c->manifest.stream[part].bytes-at)return -EINVAL;
    int e=capture_valid(c,&c->manifest.identity);
    return e ? e : c->ops.read(c->ops.ctx,c->lease[part],at,out,n);
}
int sr_capture_source(struct sr_capture *c,struct sr_source *s)
{
    if(!c || !s || !c->auth || !c->ops.authorize || !c->ops.validate ||
       !c->ops.read || c->barrier || !sr_manifest_valid(&c->manifest))return -EINVAL;
    int e=capture_valid(c,&c->manifest.identity);if(e)return e;
    *s=(struct sr_source){c,capture_valid,capture_read};return 0;
}
int sr_capture_end(struct sr_capture *c)
{
    if(!c)return -EINVAL;
    for(unsigned i=SR_PARTS;i;i--)if(c->lease[i-1]) {
        c->ops.close(c->ops.ctx,c->lease[i-1]);c->lease[i-1]=0;
    }
    if(c->barrier) {
        int e=c->ops.thaw(c->ops.ctx,c->barrier);if(e)return e;
        c->barrier=0;
    }
    return 0;
}
int sr_capture_begin(struct sr_capture *c,const struct sr_capture_ops *ops,uintptr_t auth)
{
    if(!c || !ops || !auth || c->barrier || !ops->authorize || !ops->freeze ||
       !ops->snapshot || !ops->thaw || !ops->validate || !ops->read || !ops->close)return -EINVAL;
    for(unsigned i=0;i<SR_PARTS;i++)if(c->lease[i])return -EBUSY;
    c->ops=*ops;c->auth=auth;memset(&c->manifest,0,sizeof(c->manifest));
    int e=ops->authorize(ops->ctx,auth);if(e)return e;
    e=ops->freeze(ops->ctx,auth,&c->manifest.identity,&c->barrier);
    if(e)return e; /* Failed freeze retains no barrier. */
    if(!c->barrier)return -EIO;
    for(unsigned i=0;!e && i<SR_PARTS;i++) {
        e=ops->authorize(ops->ctx,auth);if(e)break;
        e=ops->snapshot(ops->ctx,c->barrier,i,&c->manifest.stream[i],&c->lease[i]);
        if(!e && !c->lease[i])e=-EIO;
    }
    if(!e && !sr_manifest_valid(&c->manifest))e=-EILSEQ;
    if(!e) {
        e=ops->thaw(ops->ctx,c->barrier);
        if(!e)c->barrier=0;
    }
    void *buffer=!e ? malloc(SR_CHUNK) : NULL;
    if(!e && !buffer)e=-ENOMEM;
    for(unsigned i=0;!e && i<SR_PARTS;i++) {
        struct sha256_ctx hash;sha256_init(&hash);
        for(uint64_t at=0;!e && at<c->manifest.stream[i].bytes;) {
            uint64_t left=c->manifest.stream[i].bytes-at;
            unsigned n=left<SR_CHUNK ? (unsigned)left : SR_CHUNK;
            e=capture_read(c,i,at,buffer,n);
            if(!e)sha256_update(&hash,buffer,n);
            at+=n;
        }
        sha256_final(&hash,c->manifest.stream[i].digest);
    }
    if(buffer){memset(buffer,0,SR_CHUNK);free(buffer);}
    if(e){int cleanup=sr_capture_end(c);return cleanup ? cleanup : e;}
    return 0;
}
static int source_read(const struct sr_source *s,const struct sr_manifest *m,unsigned part,
                       uint64_t at,void *buffer,unsigned n)
{
    int e=s->validate(s->ctx,&m->identity);
    return e ? e : s->read(s->ctx,part,at,buffer,n);
}
static int verify_part(const struct sr_manifest *m,const struct sr_source *s,unsigned part,
                       void *buffer,struct sr_restore *r)
{
    struct sha256_ctx hash;sha256_init(&hash);
    uint64_t at=0;int e=0;
    while(at<m->stream[part].bytes) {
        uint64_t left=m->stream[part].bytes-at;
        unsigned n=left<SR_CHUNK ? (unsigned)left : SR_CHUNK;
        e=source_read(s,m,part,at,buffer,n);if(e)break;
        sha256_update(&hash,buffer,n);
        if(r) {
            e=r->ops.authorize(r->ops.ctx,r->auth,r->lease);if(e)break;
            e=r->ops.stage(r->ops.ctx,r->lease,part,at,buffer,n);if(e)break;
        }
        at+=n;
    }
    uint8_t digest[32];sha256_final(&hash,digest);
    if(!e && memcmp(digest,m->stream[part].digest,32))e=-EILSEQ;
    memset(digest,0,sizeof(digest));return e;
}
int sr_verify(const struct sr_manifest *m,const struct sr_source *s)
{
    if(!sr_manifest_valid(m) || !s || !s->validate || !s->read)return -EINVAL;
    void *buffer=malloc(SR_CHUNK);if(!buffer)return -ENOMEM;
    int e=0;for(unsigned i=0;!e && i<SR_PARTS;i++)e=verify_part(m,s,i,buffer,NULL);
    memset(buffer,0,SR_CHUNK);free(buffer);return e;
}
static int abort_stages(struct sr_restore *r)
{
    r->phase=SR_ABORTING;
    for(unsigned i=SR_PARTS;i;i--)if(r->prepared&(1u<<(i-1))) {
        int e=r->ops.authorize(r->ops.ctx,r->auth,r->lease);if(e)return e;
        e=r->ops.abort(r->ops.ctx,r->lease,i-1);if(e)return e;
        r->prepared&=~(1u<<(i-1));
    }
    r->ops.release(r->ops.ctx,r->lease);r->lease=0;r->phase=SR_ABORTED;
    return r->error;
}
int sr_restore_resume(struct sr_restore *r)
{
    if(!r || !r->lease)return -EINVAL;
    int e=r->ops.authorize(r->ops.ctx,r->auth,r->lease);if(e)return e;
    if(r->phase==SR_ABORTING)return abort_stages(r);
    if(r->phase==SR_DECIDING) {
        e=r->ops.decision_status(r->ops.ctx,r->lease,&r->manifest);
        if(e<0)return e;
        if(e==0)return abort_stages(r);
        if(e!=1)return -EIO;
        r->phase=SR_COMMITTED;
    }
    if(r->phase!=SR_COMMITTED)return -EINVAL;
    /* ACCOUNT/OWNER staged generations become visible only with the
     * offline volume. Partial completion retains the write lease. */
    for(unsigned i=0;i<SR_PARTS;i++)if(!(r->applied&(1u<<i))) {
        e=r->ops.authorize(r->ops.ctx,r->auth,r->lease);if(e)return e;
        e=r->ops.apply(r->ops.ctx,r->lease,i,&r->manifest);if(e)return e;
        r->applied|=1u<<i;
    }
    e=r->ops.authorize(r->ops.ctx,r->auth,r->lease);if(e)return e;
    e=r->ops.publish(r->ops.ctx,r->lease,&r->manifest);if(e)return e;
    r->ops.release(r->ops.ctx,r->lease);r->lease=0;r->phase=SR_COMPLETE;return 0;
}
int sr_restore_start(struct sr_restore *r,const struct sr_restore_ops *ops,uintptr_t auth,
                     const struct sr_manifest *m,const struct sr_source *s)
{
    if(!r || r->phase!=SR_EMPTY || !auth || !ops || !ops->admit || !ops->authorize ||
       !ops->prepare || !ops->stage || !ops->seal || !ops->abort || !ops->decide ||
       !ops->decision_status || !ops->apply || !ops->publish || !ops->release)return -EINVAL;
    int e=sr_verify(m,s);if(e)return e; /* No destination lease/write before complete verification. */
    r->ops=*ops;r->manifest=*m;r->auth=auth;
    e=ops->admit(ops->ctx,auth,m,&r->lease);
    if(e)return e; /* Failed admit must not retain a lease. */
    if(!r->lease)return -EIO;
    r->phase=SR_STAGING;
    void *buffer=malloc(SR_CHUNK);
    e=buffer ? 0 : -ENOMEM;
    for(unsigned i=0;!e && i<SR_PARTS;i++) {
        e=ops->authorize(ops->ctx,auth,r->lease);if(e)break;
        r->prepared|=1u<<i; /* Includes a partially failed prepare. */
        e=ops->prepare(ops->ctx,r->lease,i,&m->stream[i]);if(e)break;
        e=verify_part(m,s,i,buffer,r);if(e)break;
        e=ops->authorize(ops->ctx,auth,r->lease);if(e)break;
        e=ops->seal(ops->ctx,r->lease,i,m->stream[i].digest);
    }
    if(buffer){memset(buffer,0,SR_CHUNK);free(buffer);}
    if(e){r->error=e;return abort_stages(r);}
    e=ops->authorize(ops->ctx,auth,r->lease);
    if(e){r->error=e;return abort_stages(r);}
    r->phase=SR_DECIDING;
    e=ops->decide(ops->ctx,r->lease,m);
    if(e){r->error=e;return e;} /* Unknown durability: no rollback. */
    r->phase=SR_COMMITTED;return sr_restore_resume(r);
}
int sr_restore_recover(struct sr_restore *r,const struct sr_restore_ops *ops,uintptr_t auth,
                       const struct sr_manifest *m)
{
    if(!r || r->phase!=SR_EMPTY || !auth || !ops || !ops->admit || !ops->authorize || !ops->abort ||
       !ops->decision_status || !ops->apply || !ops->publish || !ops->release || !sr_manifest_valid(m))return -EINVAL;
    r->ops=*ops;r->manifest=*m;r->auth=auth;
    int e=ops->admit(ops->ctx,auth,m,&r->lease);
    if(e)return e;
    if(!r->lease)return -EIO;
    /* Every part may hold staging from the interrupted run; apply skips
     * parts whose completion is durable. */
    r->prepared=(1u<<SR_PARTS)-1;r->applied=0;r->phase=SR_DECIDING;
    return sr_restore_resume(r);
}
static int media_valid(struct sr_media *m)
{
    if(m && m->failed)return m->failed;
    if(!m || !m->lease || !m->ops.validate || !m->ops.record ||
       !m->ops.filemark || !m->ops.rewind || !m->ops.position ||
       !m->ops.exchange || !m->ops.release)return -EINVAL;
    int e=m->ops.validate(m->ops.ctx,m->lease,&m->identity);
    if(e)m->failed=e;
    return e;
}
int sr_media_record(struct sr_media *m,int write,void *p,unsigned cap,
                    unsigned *bytes,enum sr_record_status *status)
{
    if(!p || !cap || cap>SR_CHUNK || !bytes || !status || (write!=0 && write!=1))return -EINVAL;
    *bytes=0;*status=SR_END_MEDIA;
    int e=media_valid(m);if(e)return e;
    unsigned n=0;enum sr_record_status result=SR_END_MEDIA;
    e=m->ops.record(m->ops.ctx,m->lease,write,p,cap,&n,&result);
    if(!e)e=media_valid(m);
    if(!e && ((int)result<SR_RECORD || result>SR_END_MEDIA || n>cap || (result!=SR_RECORD && n) ||
              (result==SR_RECORD && (!n || (write && n!=cap)))))e=-EIO;
    if(e){m->failed=e;return e;}
    *bytes=n;*status=result;return 0;
}
int sr_media_next(struct sr_media *m)
{
    int e=media_valid(m);if(e)return e;
    if(m->identity.cartridge==UINT32_MAX)return -EOVERFLOW;
    struct sr_media_identity expected=m->identity,actual={0};expected.cartridge++;
    uintptr_t lease=0;
    e=m->ops.exchange(m->ops.ctx,m->lease,&expected,&actual,&lease);
    if(e)return e; /* A failed exchange leaves the old lease held. */
    if(!lease || lease==m->lease || memcmp(actual.set,expected.set,16) ||
       actual.cartridge!=expected.cartridge || !actual.device || !actual.generation) {
        if(lease && lease!=m->lease)m->ops.release(m->ops.ctx,lease);
        m->failed=-EAGAIN;return -EAGAIN;
    }
    e=m->ops.validate(m->ops.ctx,lease,&actual);
    if(e){m->ops.release(m->ops.ctx,lease);m->failed=e;return e;}
    m->ops.release(m->ops.ctx,m->lease);m->lease=lease;m->identity=actual;return 0;
}

int sr_media_filemark(struct sr_media *m)
{
    int e=media_valid(m);if(e)return e;
    e=m->ops.filemark(m->ops.ctx,m->lease);
    if(!e)e=media_valid(m);
    if(e)m->failed=e;
    return e;
}
int sr_media_rewind(struct sr_media *m)
{
    int e=media_valid(m);if(e)return e;
    e=m->ops.rewind(m->ops.ctx,m->lease);
    if(!e)e=media_valid(m);
    if(e)m->failed=e;
    return e;
}
int sr_media_position(struct sr_media *m,uint64_t *file,uint64_t *record)
{
    if(!file || !record)return -EINVAL;
    int e=media_valid(m);if(e)return e;
    uint64_t f=0,r=0;e=m->ops.position(m->ops.ctx,m->lease,&f,&r);
    if(!e)e=media_valid(m);
    if(e){m->failed=e;return e;}
    *file=f;*record=r;return 0;
}
void sr_media_close(struct sr_media *m)
{
    if(m && m->lease && m->ops.release) {
        m->ops.release(m->ops.ctx,m->lease);m->lease=0;
    }
}
