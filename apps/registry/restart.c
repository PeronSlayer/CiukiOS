/* Explicit little-endian journal, no persisted session id is authority.
 * SPDX-License-Identifier: MIT */
#include "restart.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
/* Header: magic8, version4, bytes4, SID12, scope4, uid4, reserved4,
 * volume8, journal generation8, next job id8, count4, logon boot4, logon
 * session4 (personal only, fx-instacc round 4), reserved48, CRC4.
 * Record: id8,state4,kind4,mask4,phase4,uid4,origin session4,
 * account generation8,registry generation8,registry identity32,
 * string lengths5*u32,hold boot4,hold session4,flags4 (fx-instacc round 4;
 * zero in rounds 2-3 records: no hold, no flag),stable proofs/hash80,
 * strings<=832. CRC covers the complete header and all records with CRC
 * word zero. */
static uint32_t count(const struct rj_queue *q){return rb_get32(q->wire+64);}
static size_t size(const struct rj_queue *q){return RJ_HEADER+(size_t)count(q)*RJ_RECORD;}
static int isadmin(const struct rb_identity *c){if(!c->uid)return 1;for(unsigned i=0;i<c->group_count&&i<8;i++)if(c->groups[i]==544)return 1;return 0;}
static int seal(struct rj_queue *q)
{
    uint64_t generation=rb_get64(q->wire+48);if(generation==UINT64_MAX)return -EOVERFLOW;
    rb_put64(q->wire+48,generation+1);rb_put32(q->wire+12,(uint32_t)size(q));
    rb_put32(q->wire+124,0);rb_put32(q->wire+124,wr_crc(q->wire,size(q)));
    int e=q->backend.write(q->backend.context,rb_get32(q->wire+28),rb_get32(q->wire+32),q->wire,size(q));
    if(e)q->faulted=1;return e;
}
static int strings_valid(const uint8_t *job)
{
    size_t at=192;
    for(unsigned i=0;i<5;i++){
        uint32_t n=rb_get32(job+80+i*4);if(!n||n>RJ_RECORD-at||job[at+n-1]||memchr(job+at,0,n-1))return 0;
        if(i!=3&&n>260)return 0;
        at+=n;
    }
    for(;at<RJ_RECORD;at++)if(job[at])return 0;
    return 1;
}
static int valid(uint8_t *p,size_t n,unsigned scope,uint32_t uid,const uint32_t sid[3],uint64_t volume)
{
    if(n<RJ_HEADER||memcmp(p,"CIUKIRS2",8)||rb_get32(p+8)!=2||rb_get32(p+12)!=n||
       rb_get32(p+28)!=scope||rb_get32(p+32)!=uid||rb_get32(p+36)||rb_get64(p+40)!=volume||
       rb_get32(p+64)>RJ_JOBS||n!=RJ_HEADER+(size_t)rb_get32(p+64)*RJ_RECORD||!rb_get64(p+56))return 0;
    for(unsigned i=0;i<3;i++)if(rb_get32(p+16+i*4)!=sid[i])return 0;
    if(scope!=RJ_PERSONAL&&(rb_get32(p+68)||rb_get32(p+72)))return 0;   /* logon admission: personal journals */
    for(unsigned i=76;i<124;i++)if(p[i])return 0;
    uint32_t crc=rb_get32(p+124);rb_put32(p+124,0);uint32_t actual=wr_crc(p,n);rb_put32(p+124,crc);if(crc!=actual)return 0;
    uint64_t prior=0;
    for(unsigned i=0;i<rb_get32(p+64);i++){
        const uint8_t *j=p+RJ_HEADER+i*RJ_RECORD;uint64_t id=rb_get64(j);
        if(!id||id<=prior||id>=rb_get64(p+56)||rb_get32(j+8)<RJ_PREPARED||rb_get32(j+8)>RJ_CANCELLED||
           (rb_get32(j+12)!=RJ_FILE&&rb_get32(j+12)!=RJ_PROGRAM&&(rb_get32(j+12)!=RJ_INDEX||scope!=RJ_MACHINE))||
           !rb_get32(j+16)||!rb_get32(j+28)||
           (scope==RJ_PERSONAL?rb_get32(j+24)!=uid:!rb_get32(j+24))||!strings_valid(j))return 0;
        if(rb_get32(j+RJ_JOB_FLAGS)&~RJ_FLAGS_KNOWN)return 0;
        prior=id;
    }
    return 1;
}
int rj_open(struct rj_queue *q,const struct rb_authority *a,const struct rj_backend *b,unsigned scope,
            uint32_t uid,const uint32_t sid[3],uint64_t volume)
{
    if(!q||!a||!a->registry_role||!a->inspect||!a->retain||!a->release||!b||!b->read||!b->write||!b->account||
       !b->authorize||!b->apply||!b->launch||!sid||!volume||
       (scope==RJ_PERSONAL?!uid:uid!=0)||
       (scope!=RJ_PERSONAL&&scope!=RJ_MACHINE))return -EINVAL;
    int e=a->registry_role(a->context);if(e)return e;
    memset(q,0,sizeof(*q));q->authority=*a;q->backend=*b;
    uint8_t *data=NULL;size_t n=0;e=b->read(b->context,scope,uid,&data,&n);
    if(e&&e!=-ENOENT){free(data);return e;}
    if(!e&&!valid(data,n,scope,uid,sid,volume)){free(data);return -EIO;}
    q->wire=calloc(1,RJ_BYTES);if(!q->wire){free(data);return -ENOMEM;}
    if(!e)memcpy(q->wire,data,n);
    else{
        memcpy(q->wire,"CIUKIRS2",8);rb_put32(q->wire+8,2);rb_put32(q->wire+12,RJ_HEADER);
        for(unsigned i=0;i<3;i++)rb_put32(q->wire+16+4*i,sid[i]);
        rb_put32(q->wire+28,scope);rb_put32(q->wire+32,uid);rb_put64(q->wire+40,volume);rb_put64(q->wire+56,1);
    }
    free(data);return 0;
}
void rj_close(struct rj_queue *q){if(q->wire){memset(q->wire,0,RJ_BYTES);free(q->wire);}memset(q,0,sizeof(*q));}
/* fx-instacc round 6 (third review, item 6): a failed seal leaves the
 * in-memory journal ahead of the disk (the change was made before the
 * write) and the durable state unknown (the store's intent may or may not
 * have been marked). The journal is read again through the backend, whose
 * recovery finishes a marked intent and discards an unmarked one, and
 * replaces the in-memory copy; the queue is usable again. A journal never
 * written durably starts empty. The boot counter is kept. 0, or the read or
 * validation error (still faulted). */
int rj_reload(struct rj_queue *q)
{
    if(!q||!q->wire)return -EINVAL;if(q->busy)return -EAGAIN;
    int e=q->authority.registry_role(q->authority.context);if(e)return e;
    unsigned scope=rb_get32(q->wire+28);uint32_t uid=rb_get32(q->wire+32),sid[3];uint64_t volume=rb_get64(q->wire+40);
    for(unsigned i=0;i<3;i++)sid[i]=rb_get32(q->wire+16+4*i);
    uint8_t *data=NULL;size_t n=0;e=q->backend.read(q->backend.context,scope,uid,&data,&n);
    if(e&&e!=-ENOENT){free(data);return e;}
    if(!e&&!valid(data,n,scope,uid,sid,volume)){free(data);return -EIO;}
    memset(q->wire,0,RJ_BYTES);
    if(!e)memcpy(q->wire,data,n);
    else{
        memcpy(q->wire,"CIUKIRS2",8);rb_put32(q->wire+8,2);rb_put32(q->wire+12,RJ_HEADER);
        for(unsigned i=0;i<3;i++)rb_put32(q->wire+16+4*i,sid[i]);
        rb_put32(q->wire+28,scope);rb_put32(q->wire+32,uid);rb_put64(q->wire+40,volume);rb_put64(q->wire+56,1);
    }
    free(data);q->faulted=0;return 0;
}
static int identity(struct rj_queue *q,uintptr_t lease,struct rb_identity *c,int admission)
{
    if(!lease||!q->wire||q->faulted)return -EIO;
    int e=q->authority.inspect(q->authority.context,lease,c);if(e)return e;
    if(!c->session||!c->uid||(rb_get32(q->wire+28)==RJ_PERSONAL&&c->uid!=rb_get32(q->wire+32))||c->volume!=rb_get64(q->wire+40))return -EACCES;
    for(unsigned i=0;i<3;i++)if(c->machine_sid[i]!=rb_get32(q->wire+16+i*4))return -EACCES;
    struct rb_identity now={0};int enabled=0;e=q->backend.account(q->backend.context,c->uid,&now,&enabled);if(e)return e;
    if(!enabled)return -ENOENT;
    if(now.uid!=c->uid||now.group_count>8)return -EIO;
    if(rb_get32(q->wire+28)==RJ_MACHINE&&(!isadmin(&now)||!isadmin(c)))return -EACCES;
    if(admission&&c->role==7)return -EACCES; /* machine admission requires direct original client */
    c->account_generation=now.account_generation;return 0;
}
static int canonical(const char *s)
{
    if(!*s||!strcmp(s,"/"))return 1;if(*s!='/')return 0;
    for(const char *p=s;*p;){if(*p=='/'){p++;if(!*p)return 0;}const char *e=strchr(p,'/');size_t n=e?(size_t)(e-p):strlen(p);
        if(!n||(n==1&&*p=='.')||(n==2&&p[0]=='.'&&p[1]=='.')||memchr(p,'\\',n))return 0;
        for(size_t i=0;i<n;i++)if((unsigned char)p[i]<32)return 0;p+=n;}
    return 1;
}
/* fx-instacc round 2: one record from a spec; 0 or -errno (nothing stored). */
static int build(const struct rj_spec *s,const struct rb_identity *c,uint64_t id,uint8_t job[RJ_RECORD])
{
    if((s->kind!=RJ_FILE&&s->kind!=RJ_PROGRAM)||!s->mask||
       (s->kind==RJ_PROGRAM&&(!s->executable||!*s->executable||!s->cwd||!*s->cwd))||
       (s->kind==RJ_FILE&&((!s->source||!*s->source)&&(!s->target||!*s->target))))return -EINVAL;
    memset(job,0,RJ_RECORD);rb_put64(job,id);rb_put32(job+8,RJ_PREPARED);rb_put32(job+12,s->kind);
    rb_put32(job+16,s->mask);rb_put32(job+20,s->phase);rb_put32(job+24,c->uid);rb_put32(job+28,c->session);
    rb_put64(job+32,c->account_generation);rb_put64(job+40,s->registry_generation);memcpy(job+48,s->registry_identity,32);
    if(s->flags&~RJ_FLAGS_KNOWN)return -EINVAL;
    rb_put32(job+RJ_JOB_HOLD_BOOT,s->hold_boot);rb_put32(job+RJ_JOB_HOLD_SESSION,s->hold_session);rb_put32(job+RJ_JOB_FLAGS,s->flags);
    const char *strings[]={s->source,s->target,s->executable,s->arguments,s->cwd};size_t at=192;
    for(unsigned i=0;i<5;i++){
        /* fx-instacc round 4 (finding 4): a program job's target is the bound
         * image as CreateProcess opens it (a Win32 spelling); printable only */
        int image=s->kind==RJ_PROGRAM&&i==1;
        if(!strings[i]||(i!=3&&!image&&!canonical(strings[i])))return -EINVAL;
        if(image)for(const char *p=strings[i];*p;p++)if((unsigned char)*p<32)return -EINVAL;
        size_t n=strlen(strings[i])+1;if(n>RJ_RECORD-at||(i!=3&&n>260))return -E2BIG;
        rb_put32(job+80+4*i,(uint32_t)n);memcpy(job+at,strings[i],n);at+=n;
    }
    return 0;
}
/* fx-instacc round 2: all n jobs of one admission enter with one identity
 * check before and after authorization and one seal, or none does. */
int rj_admit_batch(struct rj_queue *q,uintptr_t lease,const struct rj_spec *s,unsigned n,uint64_t *ids)
{
    if(!q||!s||!ids||!n||n>RJ_JOBS||!q->wire)return -EINVAL;if(q->busy)return -EAGAIN;
    int held=q->authority.retain(q->authority.context,lease);if(held)return held;q->busy=1;
    uint8_t *jobs=NULL;unsigned machine=rb_get32(q->wire+28)==RJ_MACHINE;
    struct rb_identity c={0};int e=identity(q,lease,&c,machine);if(e)goto done;
    if(count(q)+n>RJ_JOBS){e=-ENOSPC;goto done;}   /* before any persistence */
    uint64_t next=rb_get64(q->wire+56);if(next>UINT64_MAX-n){e=-EOVERFLOW;goto done;}
    jobs=malloc((size_t)n*RJ_RECORD);if(!jobs){e=-ENOMEM;goto done;}
    for(unsigned i=0;i<n&&!e;i++){
        e=build(s+i,&c,next+i,jobs+(size_t)i*RJ_RECORD);
        if(!e)e=q->backend.authorize(q->backend.context,lease,&c,rb_get32(q->wire+28),jobs+(size_t)i*RJ_RECORD,0);
    }
    if(e)goto done;
    struct rb_identity fresh={0};e=identity(q,lease,&fresh,machine);if(e)goto done;
    memcpy(q->wire+RJ_HEADER+(size_t)count(q)*RJ_RECORD,jobs,(size_t)n*RJ_RECORD);
    rb_put32(q->wire+64,count(q)+n);rb_put64(q->wire+56,next+n);e=seal(q);
    if(!e)for(unsigned i=0;i<n;i++)ids[i]=next+i;
done:if(jobs){memset(jobs,0,(size_t)n*RJ_RECORD);free(jobs);}
    q->busy=0;q->authority.release(q->authority.context,lease);return e;
}
int rj_admit(struct rj_queue *q,uintptr_t lease,const struct rj_spec *s,uint64_t *id)
{
    if(!q||!s||!id||!q->wire)return -EINVAL;
    return rj_admit_batch(q,lease,s,1,id);
}
static uint8_t *find(struct rj_queue *q,uint64_t id){for(unsigned i=0;i<count(q);i++){uint8_t *j=q->wire+RJ_HEADER+i*RJ_RECORD;if(rb_get64(j)==id)return j;}return NULL;}
int rj_replay(struct rj_queue *q,uintptr_t lease,uint64_t id)
{
    if(!q||!q->wire)return -EINVAL;if(q->busy)return -EAGAIN;int held=q->authority.retain(q->authority.context,lease);if(held)return held;q->busy=1;
    struct rb_identity c={0};int e=identity(q,lease,&c,0);uint8_t *j=find(q,id);if(e)goto done;
    if(!j){e=-ENOENT;goto done;}
    if(rb_get32(j+24)!=c.uid){e=-EACCES;goto done;}
    unsigned state=rb_get32(j+8);if(state==RJ_COMPLETE||state==RJ_CANCELLED)goto done;
    if(state==RJ_HANDED){e=-EAGAIN;goto done;} /* uncertain launch, never duplicate */
    /* fx-instacc round 4: a source not yet durably consumed, or a job held
     * for a later boot or another logon session, is not replayed */
    if(rb_get32(j+RJ_JOB_FLAGS)&RJ_FLAG_CONSUMING){e=-EBUSY;goto done;}
    if(state==RJ_PREPARED&&!rj_eligible(j,rb_get32(q->wire+28),q->boot,c.session)){e=-EBUSY;goto done;}
    e=q->backend.authorize(q->backend.context,lease,&c,rb_get32(q->wire+28),j,1);if(e)goto done;
    if(rb_get32(j+12)==RJ_PROGRAM){
        rb_put32(j+8,RJ_HANDED);e=seal(q);if(e)goto done;
        e=identity(q,lease,&c,0);if(e)goto done;
        e=q->backend.launch(q->backend.context,lease,j);
        if(e<0)goto done;
        /* fx-instacc round 4 (finding 3): a started process stays HANDED until
         * its initiator's job-specific acknowledgement (rj_acknowledge) */
        if(!e)goto done;
        e=0;
    }else{
        if(state==RJ_PREPARED){rb_put32(j+8,RJ_APPLY_REQUIRED);e=seal(q);if(e)goto done;}
        if(state!=RJ_APPLIED){
            e=identity(q,lease,&c,0);if(e)goto done;
            e=q->backend.apply(q->backend.context,lease,j);if(e)goto done;
            rb_put32(j+8,RJ_APPLIED);e=seal(q);if(e)goto done;
        }
    }
    rb_put32(j+8,RJ_COMPLETE);e=seal(q);
done:q->busy=0;q->authority.release(q->authority.context,lease);return e;
}
/* fx-instacc round 3 (lead decision 4): completed 2 = "it did not finish,
 * run it again". In one seal the HANDED record becomes CANCELLED (evidence)
 * and its copy enters PREPARED with a new, never reused id, the caller's
 * session and account generation, the same initiator, phase, strings and
 * proof (the program bound at admission: the replay re-checks it). */
int rj_reconcile(struct rj_queue *q,uintptr_t lease,uint64_t id,int completed)
{
    if(!q||!q->wire||completed<0||completed>2)return -EINVAL;if(q->busy)return -EAGAIN;int held=q->authority.retain(q->authority.context,lease);if(held)return held;q->busy=1;
    struct rb_identity c={0};int e=identity(q,lease,&c,0);uint8_t *j=find(q,id);
    if(!e&&(!j||rb_get32(j+8)!=RJ_HANDED))e=-EINVAL;
    if(!e&&rb_get32(j+24)!=c.uid)e=-EACCES;
    if(!e&&completed==2){
        uint64_t next=rb_get64(q->wire+56);
        if(count(q)==RJ_JOBS)e=-ENOSPC;else if(next==UINT64_MAX)e=-EOVERFLOW;
        if(!e){uint8_t *fresh=q->wire+RJ_HEADER+(size_t)count(q)*RJ_RECORD;memcpy(fresh,j,RJ_RECORD);
            rb_put64(fresh,next);rb_put32(fresh+8,RJ_PREPARED);rb_put32(fresh+28,c.session);rb_put64(fresh+32,c.account_generation);
            /* fx-instacc round 4: the initiator's explicit answer in this session: no hold */
            rb_put32(fresh+RJ_JOB_HOLD_BOOT,0);rb_put32(fresh+RJ_JOB_HOLD_SESSION,0);rb_put32(fresh+RJ_JOB_FLAGS,RJ_FLAG_RUN_AGAIN);
            rb_put32(j+8,RJ_CANCELLED);rb_put32(q->wire+64,count(q)+1);rb_put64(q->wire+56,next+1);e=seal(q);}
    }else if(!e){rb_put32(j+8,completed?RJ_COMPLETE:RJ_CANCELLED);e=seal(q);}
    q->busy=0;q->authority.release(q->authority.context,lease);return e;
}
int rj_quarantine(struct rj_queue *q)
{
    if(!q||!q->backend.quarantine||q->faulted)return -EIO;
    return q->backend.quarantine(q->backend.context);
}

int rj_cancel_deleted(struct rj_queue *q)
{
    if(!q||!q->wire||q->faulted)return -EIO;if(q->busy)return -EAGAIN;
    int e=q->authority.registry_role(q->authority.context);if(e)return e;q->busy=1;int changed=0;
    for(unsigned i=0;i<count(q);i++){
        uint8_t *j=q->wire+RJ_HEADER+i*RJ_RECORD;unsigned state=rb_get32(j+8);
        if(state==RJ_COMPLETE||state==RJ_CANCELLED||rb_get32(j+12)==RJ_INDEX)continue;
        struct rb_identity c={0};int enabled=0;e=q->backend.account(q->backend.context,rb_get32(j+24),&c,&enabled);
        if(e&&e!=-ESRCH)break;
        /* fx-instacc round 4 (finding 10): deletion only; a disabled account keeps its work held */
        if(e==-ESRCH){rb_put32(j+8,RJ_CANCELLED);changed=1;}
        e=0;
    }
    if(!e&&changed)e=seal(q);q->busy=0;return e;
}
int rj_reapprove(struct rj_queue *q,uintptr_t lease,uint64_t old_id,uint64_t *new_id)
{
    if(!q||!q->wire||!new_id||rb_get32(q->wire+28)!=RJ_MACHINE)return -EINVAL;
    if(q->busy)return -EAGAIN;int held=q->authority.retain(q->authority.context,lease);if(held)return held;q->busy=1;
    struct rb_identity c={0};int e=identity(q,lease,&c,1);uint8_t *old=find(q,old_id);
    if(!e&&(!old||rb_get32(old+8)!=RJ_PREPARED||rb_get32(old+12)==RJ_INDEX))e=-EBUSY;
    if(!e&&count(q)==RJ_JOBS)e=-ENOSPC;
    uint64_t next=rb_get64(q->wire+56);if(!e&&next==UINT64_MAX)e=-EOVERFLOW;
    uint8_t job[RJ_RECORD];
    if(!e&&!q->boot)e=-EAGAIN;   /* fx-instacc round 4: no boot identity, nothing is re-queued */
    if(!e){memcpy(job,old,RJ_RECORD);rb_put64(job,next);rb_put32(job+24,c.uid);rb_put32(job+28,c.session);
        rb_put64(job+32,c.account_generation);memset(job+112,0,80);
        /* fx-instacc round 4 (finding 8): completed the next time CiukiOS restarts */
        rb_put32(job+RJ_JOB_HOLD_BOOT,q->boot);rb_put32(job+RJ_JOB_HOLD_SESSION,0);rb_put32(job+RJ_JOB_FLAGS,0);
        e=q->backend.authorize(q->backend.context,lease,&c,RJ_MACHINE,job,0);
        if(!e)e=identity(q,lease,&c,1);
        if(!e){memcpy(q->wire+RJ_HEADER+(size_t)count(q)*RJ_RECORD,job,RJ_RECORD);rb_put32(old+8,RJ_CANCELLED);
            rb_put32(q->wire+64,count(q)+1);rb_put64(q->wire+56,next+1);e=seal(q);if(!e)*new_id=next;}
    }
    q->busy=0;q->authority.release(q->authority.context,lease);return e;
}

/* fx-instacc round 2: broker-only machine file maintenance, no client lease
 * (the REGISTRY service's boot step, before it serves any session). Each
 * FILE job's initiating account must still be enabled and an administrator
 * (contract A1-8: otherwise a fresh administrator approval, rj_reapprove);
 * a deleted account cancels its jobs. A replaced or refused target cancels
 * the job (authorize/apply: -ESTALE, -EACCES, -ENOENT, -EISDIR, -ENOTDIR,
 * -ENOTEMPTY, -EINVAL). Any other authorize/apply error leaves the job
 * where it is for the next start (APPLY_REQUIRED is re-resolved by apply)
 * and defers the later jobs of the same admission input (registry identity:
 * the same WININIT.INI), whose lines may build on it. An account lookup or
 * journal error stops the pass and is returned. */
static int logical(int e){return e==-ESTALE||e==-EACCES||e==-ENOENT||e==-EISDIR||e==-ENOTDIR||e==-ENOTEMPTY||e==-EINVAL||e==-EROFS;}
int rj_eligible(const uint8_t *j,unsigned scope,uint32_t boot,uint32_t session)
{
    uint32_t hold=rb_get32(j+RJ_JOB_HOLD_BOOT),hold_session=rb_get32(j+RJ_JOB_HOLD_SESSION);
    if(!boot)return 0;                  /* fx-instacc round 5 (D10): an unknown boot first: nothing runs (fail closed) */
    if(!hold&&!hold_session)return (rb_get32(j+RJ_JOB_FLAGS)&RJ_FLAG_RUN_AGAIN)!=0;   /* legacy 0/0: migrated first */
    if(scope==RJ_MACHINE)return boot!=hold;
    return boot!=hold||session!=hold_session;
}
int rj_migrate(struct rj_queue *q,uint32_t boot,uint32_t session,unsigned *migrated)
{
    if(migrated)*migrated=0;
    if(!q||!q->wire||q->faulted)return -EINVAL;if(q->busy)return -EAGAIN;
    if(!boot)return -EAGAIN;
    int e=q->authority.registry_role(q->authority.context);if(e)return e;
    unsigned n=0;
    for(unsigned i=0;i<count(q);i++){
        uint8_t *j=q->wire+RJ_HEADER+i*RJ_RECORD;uint32_t f=rb_get32(j+RJ_JOB_FLAGS);
        if(rb_get32(j+12)==RJ_INDEX||rb_get32(j+8)!=RJ_PREPARED||rb_get32(j+RJ_JOB_HOLD_BOOT)||rb_get32(j+RJ_JOB_HOLD_SESSION)||
           (f&(RJ_FLAG_RUN_AGAIN|RJ_FLAG_MIGRATED)))continue;
        rb_put32(j+RJ_JOB_HOLD_BOOT,boot);rb_put32(j+RJ_JOB_HOLD_SESSION,rb_get32(q->wire+28)==RJ_PERSONAL?session:0);
        rb_put32(j+RJ_JOB_FLAGS,f|RJ_FLAG_MIGRATED);n++;
    }
    if(n)e=seal(q);
    if(!e&&migrated)*migrated=n;
    return e;
}
int rj_index_put(struct rj_queue *q,uint32_t uid,const char *profile)
{
    if(!q||!q->wire||q->faulted||rb_get32(q->wire+28)!=RJ_MACHINE||!uid||!profile||*profile!='/'||strlen(profile)>=260)return -EINVAL;
    if(q->busy)return -EAGAIN;
    int e=q->authority.registry_role(q->authority.context);if(e)return e;
    for(const char *p=profile;*p;p++)if((unsigned char)*p<32)return -EINVAL;
    for(unsigned i=0;i<count(q);i++){
        uint8_t *j=q->wire+RJ_HEADER+i*RJ_RECORD;
        if(rb_get32(j+12)!=RJ_INDEX||rb_get32(j+24)!=uid||rb_get32(j+8)!=RJ_PREPARED)continue;
        if(!strcmp(rj_string(j,0),profile))return 0;
        rb_put32(j+8,RJ_COMPLETE);   /* the profile moved: a new record below */
        break;
    }
    uint64_t next=rb_get64(q->wire+56);
    if(count(q)==RJ_JOBS)return -ENOSPC;if(next==UINT64_MAX)return -EOVERFLOW;
    uint8_t *j=q->wire+RJ_HEADER+(size_t)count(q)*RJ_RECORD;memset(j,0,RJ_RECORD);
    rb_put64(j,next);rb_put32(j+8,RJ_PREPARED);rb_put32(j+12,RJ_INDEX);rb_put32(j+16,1);rb_put32(j+24,uid);rb_put32(j+28,1);
    const char *strings[]={profile,"","","",""};size_t at=192;
    for(unsigned i=0;i<5;i++){size_t n=strlen(strings[i])+1;rb_put32(j+80+4*i,(uint32_t)n);memcpy(j+at,strings[i],n);at+=n;}
    rb_put32(q->wire+64,count(q)+1);rb_put64(q->wire+56,next+1);return seal(q);
}
int rj_set_proof(struct rj_queue *q,uint64_t id,unsigned offset,const void *bytes,unsigned n)
{
    if(!q||!q->wire||q->faulted||!bytes||!n||offset>RJ_PROOF_BYTES||n>RJ_PROOF_BYTES-offset)return -EINVAL;if(q->busy)return -EAGAIN;
    int e=q->authority.registry_role(q->authority.context);if(e)return e;
    uint8_t *j=find(q,id);if(!j)return -ENOENT;
    unsigned st=rb_get32(j+8);if(st==RJ_COMPLETE||st==RJ_CANCELLED||rb_get32(j+12)==RJ_INDEX)return -EBUSY;
    if(!memcmp(j+RJ_JOB_PROOF+offset,bytes,n))return 0;
    memcpy(j+RJ_JOB_PROOF+offset,bytes,n);return seal(q);
}
int rj_index_done(struct rj_queue *q,uint64_t id)
{
    if(!q||!q->wire||q->faulted)return -EINVAL;if(q->busy)return -EAGAIN;
    int e=q->authority.registry_role(q->authority.context);if(e)return e;
    uint8_t *j=find(q,id);if(!j||rb_get32(j+12)!=RJ_INDEX)return -ENOENT;
    if(rb_get32(j+8)==RJ_COMPLETE)return 0;
    rb_put32(j+8,RJ_COMPLETE);return seal(q);
}
/* fx-instacc round 4: every non-final job is checked for its initiator's
 * deletion first, program jobs included (finding 10); file jobs then wait
 * for a boot other than their admission's (finding 8), unless an earlier
 * eligible apply was interrupted (APPLY_REQUIRED/APPLIED: recovered). */
int rj_maintain(struct rj_queue *q,struct rj_maintenance *out)
{
    if(!q||!q->wire||q->faulted||rb_get32(q->wire+28)!=RJ_MACHINE)return -EINVAL;if(q->busy)return -EAGAIN;
    int e=q->authority.registry_role(q->authority.context);if(e)return e;
    struct rj_maintenance m={0};q->busy=1;unsigned failed[RJ_JOBS],failures=0;
    for(unsigned i=0;i<count(q)&&!e;i++){
        uint8_t *j=q->wire+RJ_HEADER+i*RJ_RECORD;unsigned state=rb_get32(j+8);
        if(state==RJ_COMPLETE||state==RJ_CANCELLED||rb_get32(j+12)==RJ_INDEX)continue;   /* D11: index records: rw_boot */
        struct rb_identity now={0};int enabled=0;e=q->backend.account(q->backend.context,rb_get32(j+24),&now,&enabled);
        if(e==-ESRCH){rb_put32(j+8,RJ_CANCELLED);m.cancelled++;e=seal(q);continue;}   /* retired uid kept as evidence */
        if(e)break;
        if(now.uid!=rb_get32(j+24)||now.group_count>8){e=-EIO;break;}
        if(rb_get32(j+12)==RJ_PROGRAM){if(state==RJ_PREPARED)m.programs++;else if(state==RJ_HANDED)m.uncertain++;continue;}
        int deferred=0;
        for(unsigned k=0;k<failures&&!deferred;k++)
            deferred=!memcmp(q->wire+RJ_HEADER+failed[k]*RJ_RECORD+48,j+48,32);
        if(deferred){m.deferred++;continue;}
        if(state==RJ_PREPARED&&!rj_eligible(j,RJ_MACHINE,q->boot,0)){m.waiting++;continue;}
        if(!enabled||!isadmin(&now)){m.held++;continue;}
        int r=q->backend.authorize(q->backend.context,0,&now,RJ_MACHINE,j,1);
        if(!r&&state==RJ_PREPARED){rb_put32(j+8,RJ_APPLY_REQUIRED);e=seal(q);if(e)break;state=RJ_APPLY_REQUIRED;}
        if(!r&&state==RJ_APPLY_REQUIRED){
            r=q->backend.apply(q->backend.context,0,j);
            if(!r){rb_put32(j+8,RJ_APPLIED);e=seal(q);if(e)break;}
        }
        if(r&&logical(r)){rb_put32(j+8,RJ_CANCELLED);m.cancelled++;e=seal(q);continue;}
        if(r){m.failed++;if(!m.error)m.error=r;failed[failures++]=i;continue;}
        rb_put32(j+8,RJ_COMPLETE);e=seal(q);if(!e)m.applied++;
    }
    q->busy=0;if(out)*out=m;return e;
}
int rj_acknowledge(struct rj_queue *q,uintptr_t lease,uint64_t id,int completed)
{
    if(!q||!q->wire||completed<0||completed>1)return -EINVAL;if(q->busy)return -EAGAIN;
    int held=q->authority.retain(q->authority.context,lease);if(held)return held;q->busy=1;
    struct rb_identity c={0};int e=identity(q,lease,&c,0);uint8_t *j=find(q,id);
    if(!e&&(!j||rb_get32(j+8)!=RJ_HANDED||rb_get32(j+12)!=RJ_PROGRAM))e=-EINVAL;
    if(!e&&rb_get32(j+24)!=c.uid)e=-EACCES;
    if(!e){rb_put32(j+8,completed?RJ_COMPLETE:RJ_CANCELLED);e=seal(q);}
    q->busy=0;q->authority.release(q->authority.context,lease);return e;
}
int rj_clear_flags(struct rj_queue *q,const uint64_t *ids,unsigned n,uint32_t flags)
{
    if(!q||!q->wire||q->faulted||(n&&!ids)||(flags&~RJ_FLAGS_KNOWN))return -EINVAL;if(q->busy)return -EAGAIN;
    int e=q->authority.registry_role(q->authority.context);if(e)return e;
    int changed=0;
    for(unsigned k=0;k<n;k++){uint8_t *j=find(q,ids[k]);if(!j)continue;uint32_t f=rb_get32(j+RJ_JOB_FLAGS);
        if(f&flags){rb_put32(j+RJ_JOB_FLAGS,f&~flags);changed=1;}}
    return changed?seal(q):0;
}
int rj_logon_get(const struct rj_queue *q,uint32_t *boot,uint32_t *session)
{
    if(!q||!q->wire||!boot||!session||rb_get32(q->wire+28)!=RJ_PERSONAL)return -EINVAL;
    *boot=rb_get32(q->wire+68);*session=rb_get32(q->wire+72);return 0;
}
int rj_logon_set(struct rj_queue *q,uint32_t boot,uint32_t session)
{
    if(!q||!q->wire||q->faulted||rb_get32(q->wire+28)!=RJ_PERSONAL)return -EINVAL;if(q->busy)return -EAGAIN;
    int e=q->authority.registry_role(q->authority.context);if(e)return e;
    if(rb_get32(q->wire+68)==boot&&rb_get32(q->wire+72)==session)return 0;
    rb_put32(q->wire+68,boot);rb_put32(q->wire+72,session);return seal(q);
}
int rj_cancel(struct rj_queue *q,uint64_t id)
{
    if(!q||!q->wire||q->faulted)return -EIO;if(q->busy)return -EAGAIN;
    int e=q->authority.registry_role(q->authority.context);if(e)return e;
    uint8_t *j=find(q,id);if(!j)return -ENOENT;
    unsigned state=rb_get32(j+8);if(state==RJ_CANCELLED)return 0;
    if(state!=RJ_PREPARED&&state!=RJ_APPLY_REQUIRED)return -EBUSY;   /* HANDED is reconciled, never cancelled here */
    rb_put32(j+8,RJ_CANCELLED);return seal(q);
}
/* fx-instacc round 2: COMPLETE records leave the journal; CANCELLED ones
 * stay as evidence until `need` free records are wanted (oldest first).
 * The header's next id is kept, so ids are never reused and stay ordered;
 * PREPARED..HANDED records are never dropped. 0, or the seal error. */
int rj_compact(struct rj_queue *q,unsigned need)
{
    if(!q||!q->wire||q->faulted||need>RJ_JOBS)return -EINVAL;if(q->busy)return -EAGAIN;
    int e=q->authority.registry_role(q->authority.context);if(e)return e;
    unsigned n=count(q),cancelled=0,kept=0;
    for(unsigned i=0;i<n;i++){unsigned st=rb_get32(q->wire+RJ_HEADER+i*RJ_RECORD+8);if(st==RJ_CANCELLED)cancelled++;else if(st!=RJ_COMPLETE)kept++;}
    unsigned drop_cancelled=0;
    if(kept+cancelled+need>RJ_JOBS)drop_cancelled=kept+cancelled+need-RJ_JOBS;
    if(drop_cancelled>cancelled)drop_cancelled=cancelled;
    unsigned out=0;
    for(unsigned i=0;i<n;i++){
        uint8_t *j=q->wire+RJ_HEADER+i*RJ_RECORD;unsigned st=rb_get32(j+8);
        if(st==RJ_COMPLETE)continue;
        if(st==RJ_CANCELLED&&drop_cancelled){drop_cancelled--;continue;}
        if(out!=i)memmove(q->wire+RJ_HEADER+out*RJ_RECORD,j,RJ_RECORD);
        out++;
    }
    if(out==n)return 0;
    memset(q->wire+RJ_HEADER+out*RJ_RECORD,0,(size_t)(n-out)*RJ_RECORD);
    rb_put32(q->wire+64,out);return seal(q);
}
unsigned rj_count(const struct rj_queue *q){return q&&q->wire?count(q):0;}
const uint8_t *rj_job(const struct rj_queue *q,unsigned index)
{return q&&q->wire&&index<count(q)?q->wire+RJ_HEADER+(size_t)index*RJ_RECORD:NULL;}
const char *rj_string(const uint8_t *job,unsigned index)
{
    if(!job||index>4)return NULL;size_t at=192;
    for(unsigned i=0;i<index;i++)at+=rb_get32(job+80+4*i);
    return (const char *)job+at;
}
