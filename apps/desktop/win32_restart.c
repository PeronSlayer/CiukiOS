/* Desktop remains responsive while USER threads query their windows and
 * w32srv advances WININIT. Each tick performs a bounded piece of work.
 * SPDX-License-Identifier: MIT */
#include "win32_restart.h"
#include "../../sdk/private/registry_protocol.h"
#include <stdio.h>
#include <string.h>
#include <errno.h>
static uint32_t call(const struct desk_restart_ops *o,unsigned op,unsigned action,uint32_t flags,
                     struct w32r_reply *r,void *bytes,size_t cap)
{memset(r,0,sizeof(*r));return o->call(o->ctx,op,action,flags,r,bytes,cap);}
static void record(const struct desk_restart_ops *o,const char *event,uint32_t n)
{if(o->record)o->record(o->ctx,event,n);}
static void finish(struct desk_restart *s,const struct desk_restart_ops *o,int error)
{
    struct w32r_reply r;
    if(s->personal){   /* fx-instacc round 4: no end-session was begun */
        record(o,error?"[win32] restart personal failed":"[win32] restart personal complete",(uint32_t)error);
        s->stage=0;s->error=error;s->personal=0;s->job_id=0;return;
    }
    call(o,W32R_ENDSESSION,W32R_SESSION_RESET,0,&r,NULL,0);
    record(o,error?"[win32] restart failed":"[win32] restart complete",(uint32_t)error);
    s->stage=0;s->error=error;s->job_id=0;
    if(o->notice)o->notice(o->ctx,3,s->pid,s->flags);
}
static void put64(uint8_t *p,uint64_t v){for(unsigned i=0;i<8;i++)p[i]=(uint8_t)(v>>(8*i));}
/* fx-instacc round 4 (finding 3): the job-specific acknowledgement of the
 * journal hand-off just run. 0 (also when none is due), 170 (retry later).
 * fx-instacc round 5 (D6): the job stays due until a durable answer. Busy
 * (170), memory (8) and write-fault (29) answers are retried; after
 * DESK_RESTART_ACK_RETRIES the hand-off is released without a result
 * (DONE 3: the broker keeps the job HANDED and asks about it); a broken
 * link (1062, invalid handle 6) is indeterminate: the broker retired the
 * hand-off with the link; a refusal (87, 5) is final. The last two and an
 * exhausted release count as uncertain (the owner asks the question). */
static uint32_t acknowledge(struct desk_restart *s,const struct desk_restart_ops *o,uint32_t result,uint32_t error)
{
    if(!s->job_id)return 0;
    uint32_t sent=s->abandon?3u:result,code=s->abandon?0u:error;
    uint8_t rec[16];put64(rec,s->job_id);for(unsigned i=0;i<4;i++){rec[8+i]=(uint8_t)(s->job_scope>>(8*i));rec[12+i]=(uint8_t)(code>>(8*i));}
    struct w32r_reply r;uint32_t e=call(o,DESK_RESTART_JOURNAL,DESK_RESTART_ACK,sent,&r,rec,sizeof(rec));
    if(!e){if(s->abandon)s->uncertain++;s->job_id=0;s->ack_tries=0;s->abandon=0;return 0;}
    if(e==1062||e==6||e==87||e==5){
        record(o,e==87||e==5?"[win32] restart acknowledgement refused":"[win32] restart acknowledgement indeterminate",e);
        if(e==1062||e==6)s->uncertain++;
        s->job_id=0;s->ack_tries=0;s->abandon=0;return 0;
    }
    if(++s->ack_tries<DESK_RESTART_ACK_RETRIES)return 170;   /* 170, 8, 29: retried */
    s->ack_tries=0;
    if(!s->abandon){s->abandon=1;record(o,"[win32] restart acknowledgement released",e);return 170;}
    record(o,"[win32] restart acknowledgement failed",e);s->uncertain++;s->job_id=0;s->abandon=0;return 0;
}
int desk_restart_personal_due(int done,int skip,unsigned started,unsigned completed,uint64_t now,uint64_t since)
{
    (void)skip;
    if(started>completed)return 0;   /* an active pass: HKCU RunOnce after the startup items */
    if(done)return 1;                /* the gate closed: the pass finished, Shift skipped it, or none ran */
    return now>=since+DESK_RESTART_PERSONAL_FALLBACK_MS;
}
int desk_restart_begin(struct desk_restart *s,const struct desk_restart_ops *o,uint32_t pid,uint32_t flags,uint64_t now)
{
    if(s->stage)return -EBUSY;
    if(flags&~0x1fu)return -EINVAL;
    struct w32r_reply r;uint8_t bytes[256];
    uint32_t e=call(o,W32R_SHUTDOWN,W32R_SHUTDOWN_LIST,0,&r,bytes,sizeof(bytes));
    if(e || r.count>64 || r.data_bytes!=r.count*4)return -EIO;
    s->count=r.count;
    for(unsigned i=0;i<r.count;i++)s->pids[i]=(uint32_t)bytes[i*4]|(uint32_t)bytes[i*4+1]<<8|(uint32_t)bytes[i*4+2]<<16|(uint32_t)bytes[i*4+3]<<24;
    e=call(o,W32R_ENDSESSION,W32R_SESSION_BEGIN,flags,&r,NULL,0);
    if(e)return -EIO;
    s->pid=pid;s->flags=flags;s->stage=1;s->error=0;s->child=0;s->deadline=now+10000;s->next_poll=0;s->replay=0;s->personal=0;s->job_id=0;
    s->ack_tries=0;s->abandon=0;
    record(o,"[win32] end-session begin",flags);
    if(o->notice)o->notice(o->ctx,2,pid,flags);
    return 0;
}
void desk_restart_idle_result(struct desk_restart *s,const struct desk_restart_ops *o,const struct w32r_reply *r,uint64_t now)
{
    if(s->stage)return;
    if(r->data_bytes){
        if(r->type&9u)desk_restart_begin(s,o,r->key,r->type,now);
        else if(o->notice)o->notice(o->ctx,1,r->key,r->type);
    }else if(!s->boot_checked){
        s->boot_checked=1;
        /* fx-instacc round 2: the replay of journalled work at logon */
        if(r->disposition && !desk_restart_begin(s,o,0,2,now))s->replay=1;
    }
}
int desk_restart_replay(struct desk_restart *s,const struct desk_restart_ops *o,uint64_t now)
{
    if(s->stage)return -EBUSY;
    if(!s->secured)return -EINVAL;
    s->pid=0;s->flags=2;s->count=0;s->child=0;s->error=0;s->next_poll=0;s->replay=1;s->personal=0;s->job_id=0;
    s->ack_tries=0;s->abandon=0;
    s->stage=3;s->deadline=now+30000;
    record(o,"[win32] restart replay again",0);
    return 0;
}
int desk_restart_personal(struct desk_restart *s,const struct desk_restart_ops *o,uint64_t now)
{
    if(s->stage)return -EBUSY;
    if(!s->secured)return -EINVAL;
    s->pid=0;s->flags=2;s->count=0;s->child=0;s->error=0;s->next_poll=0;s->replay=1;s->personal=1;s->job_id=0;
    s->ack_tries=0;s->abandon=0;
    s->stage=4;s->deadline=now+30000;
    record(o,"[win32] restart personal begin",0);
    return 0;
}
void desk_restart_tick(struct desk_restart *s,const struct desk_restart_ops *o,uint64_t now)
{
    struct w32r_reply r;uint32_t e;
    /* Idle RPC belongs to the persistent native worker. Only an active
     * restart may perform service work here, at the existing 20 ms cadence. */
    if(!s->stage || now<s->next_poll)return;s->next_poll=now+20;
    if(s->stage==1){
        e=call(o,W32R_ENDSESSION,W32R_SESSION_STATUS,0,&r,NULL,0);
        if(e){finish(s,o,(int)e);return;}
        if(r.key==2){record(o,"[win32] end-session cancelled",s->pid);finish(s,o,0);return;}
        if(r.key==1 || now>=s->deadline)s->stage=2;
        else return;
    }
    if(s->stage==2){
        unsigned live=0;
        for(unsigned i=0;i<s->count;i++)if(s->pids[i] && o->alive(o->ctx,s->pids[i])){
            live++;
            if(now>=s->deadline){
                if(!o->terminate(o->ctx,s->pids[i]))record(o,"[win32] exit reason=restart",s->pids[i]);
            }
        }
        if(live)return;
        if(s->flags&9u){
            e=call(o,W32R_FLUSH,0,0,&r,NULL,0);
            if(!e && o->notice)o->notice(o->ctx,4,s->pid,s->flags);
            finish(s,o,(int)e);return;
        }
        /* fx-instacc round 2: in a logon session EWX_REBOOT restarts the
         * machine (ExitWindowsEx: "shuts down the system and then restarts
         * the system"); the power sequence admits the session's work. */
        if(s->secured && !s->replay && (s->flags&2u)){
            call(o,W32R_ENDSESSION,W32R_SESSION_RESET,0,&r,NULL,0);
            record(o,"[win32] restart real-reboot flags",s->flags);
            uint32_t pid=s->pid,flags=s->flags;s->stage=0;s->error=0;
            if(o->notice){o->notice(o->ctx,3,pid,flags);o->notice(o->ctx,5,pid,flags);}
            return;
        }
        e=call(o,W32R_ENDSESSION,W32R_SESSION_RESET,0,&r,NULL,0);
        if(e){finish(s,o,(int)e);return;}
        s->stage=3;s->deadline=now+30000;   /* fx-instacc round 2: bounds a busy BEGIN */
    }
    unsigned op=s->secured && s->replay ? DESK_RESTART_JOURNAL : W32R_SHUTDOWN;
    if(s->stage==3){
        e=call(o,op,W32R_SHUTDOWN_BEGIN,s->flags,&r,NULL,0);
        if(e==170 && now<s->deadline)return;   /* fx-instacc round 2: the journals' boot step has not run yet */
        if(e){finish(s,o,(int)e);return;}s->stage=4;return;
    }
    int journal=op==DESK_RESTART_JOURNAL;
    if(s->stage==5){
        if(o->alive(o->ctx,s->child)){
            if(now>=s->deadline){o->terminate(o->ctx,s->child);record(o,"[win32] restart runonce watchdog",s->child);}
            return;
        }
        s->stage=8;
    }
    if(s->stage==8){   /* fx-instacc round 4: the child exited: finished */
        if(acknowledge(s,o,1,0)==170)return;
        s->stage=4;
    }
    if(s->stage==4){
        char command[2048];e=call(o,op,s->personal?DESK_RESTART_NEXT_PERSONAL:W32R_SHUTDOWN_NEXT,0,&r,command,sizeof(command));
        if(e==170)return;
        if(e==259){s->stage=6;return;}
        if(e){finish(s,o,(int)e);return;}
        size_t n=r.data_bytes;const char *end=n&&n<=sizeof(command)?memchr(command,0,n):NULL;
        if(!end){finish(s,o,13);return;}
        size_t first=(size_t)(end-command)+1;
        if(journal){
            /* the command, then the bound image (finding 4); job id and scope (finding 3) */
            const char *image=command+first;size_t m=n-first;
            if(!first||first==1||!m||m>sizeof(s->image)||image[m-1]||memchr(image,0,m-1)||m==1){finish(s,o,13);return;}
            memcpy(s->image,image,m);s->job_id=(uint64_t)r.max_name|(uint64_t)r.max_data<<32;s->job_scope=r.count;
            if(!s->job_id){finish(s,o,13);return;}
        }else{
            if(first!=n||first==1){finish(s,o,13);return;}
            s->image[0]=0;s->job_id=0;
        }
        memcpy(s->command,command,first);s->stage=7;s->deadline=now+300000;
    }
    if(s->stage==7){
        int pid=journal&&s->launch_image?s->launch_image(o->ctx,s->image,s->command):o->launch(o->ctx,s->command);
        if(pid==-EAGAIN)return;
        if(pid>0){
            s->child=(uint32_t)pid;
            /* finding 13: the personal phase does not wait; started is its completion */
            if(s->personal){s->stage=8;return;}
            s->stage=5;
        }else{
            record(o,"[win32] restart runonce launch-failed",(uint32_t)-pid);
            s->stage=9;s->error=-pid;
        }
        return;
    }
    if(s->stage==9){   /* the launch failed: the job is acknowledged as such */
        if(acknowledge(s,o,2,(uint32_t)s->error)==170)return;
        s->error=0;s->stage=4;return;
    }
    if(s->stage==6){
        if(s->personal){finish(s,o,0);return;}
        e=call(o,op,W32R_SHUTDOWN_END,0,&r,NULL,0);
        if(e==170){s->stage=4;return;}finish(s,o,(int)e);
    }
}

/* ---- fx-instacc round 2: the REGISTRY service's restart journals ---- */
static uint32_t get32(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void put32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static int journal(const struct desk_restart_journal *j,unsigned op,uint32_t argument,uint8_t *out,size_t cap,size_t *used)
{
    uint8_t in[RB_RESTART_RECORD]={0};put32(in,1);put32(in+4,argument);*used=0;
    if(!j||!j->rpc)return -ENOSYS;
    int e=j->rpc(j->ctx,op,in,sizeof(in),out,cap,used);
    if(!e&&(*used<RB_RESTART_RECORD||get32(out)!=1))e=-EIO;
    return e;
}
static int journal_raw(const struct desk_restart_journal *j,unsigned op,const uint8_t in[RB_RESTART_RECORD],uint8_t *out,size_t cap,size_t *used)
{
    *used=0;if(!j||!j->rpc)return -ENOSYS;
    int e=j->rpc(j->ctx,op,in,RB_RESTART_RECORD,out,cap,used);
    if(!e&&(*used<RB_RESTART_RECORD||get32(out)!=1))e=-EIO;
    return e;
}
static void line(const struct desk_restart_journal *j,const char *fmt,uint32_t a,int b)
{
    char text[96];int n=snprintf(text,sizeof(text),fmt,a,b);
    if(n>0&&(size_t)n<sizeof(text)&&j&&j->record)j->record(j->ctx,text);
}
static uint32_t win32_error(int e)
{
    switch(e){case -EAGAIN:return 170;case -EACCES:case -EPERM:return 5;case -ENOMEM:return 8;case -EINVAL:case -E2BIG:return 87;
    case -EPIPE:case -ECONNRESET:case -ENOSYS:case -ETIMEDOUT:return 1062;default:return 29;}   /* ERROR_WRITE_FAULT */
}
uint32_t desk_restart_journal_call(const struct desk_restart_journal *j,unsigned action,uint32_t flags,
                                   struct w32r_reply *r,void *data,size_t cap)
{
    uint8_t out[RB_RESTART_RECORD+1024];size_t used=0;int e;
    if(action==W32R_SHUTDOWN_BEGIN){
        e=journal(j,RB_RESTART_NEXT,0,out,sizeof(out),&used);
        if(e){if(e!=-EAGAIN)line(j,"[win32] restart begin result=error error=%u",win32_error(e),0);return win32_error(e);}
        line(j,"[win32] restart begin flags=%x",flags,0);return 0;
    }
    if(action==W32R_SHUTDOWN_NEXT||action==DESK_RESTART_NEXT_PERSONAL){
        e=journal(j,RB_RESTART_NEXT,action==W32R_SHUTDOWN_NEXT?1u:3u,out,sizeof(out),&used);if(e)return win32_error(e);
        uint32_t state=get32(out+4),n=get32(out+16),m=get32(out+20);
        if(state==1)return 259;   /* ERROR_NO_MORE_ITEMS */
        const uint8_t *cmd=out+RB_RESTART_RECORD,*image=cmd+n;
        /* fx-instacc round 4: command, bound image, job id */
        if(state||!n||!m||n>1024||m>260||(size_t)n+m>cap||used!=RB_RESTART_RECORD+n+m||cmd[n-1]||memchr(cmd,0,n-1)||
           image[m-1]||memchr(image,0,m-1)||!(get32(out+24)|get32(out+28)))return 13;
        memcpy(data,cmd,n);memcpy((uint8_t *)data+n,image,m);r->data_bytes=n+m;r->type=get32(out+8);r->key=get32(out+12);
        r->count=get32(out+8)==2?1u:2u;   /* queue 2 (HKCU RunOnce): personal */
        r->max_name=get32(out+24);r->max_data=get32(out+28);return 0;
    }
    if(action==DESK_RESTART_ACK){
        if(!data||cap!=16||(flags!=1&&flags!=2&&flags!=RB_DONE_ABANDON))return 87;
        const uint8_t *rec=data;uint8_t in[RB_RESTART_RECORD]={0};put32(in,1);put32(in+4,flags);
        memcpy(in+8,rec,8);memcpy(in+16,rec+8,4);memcpy(in+20,rec+12,4);
        if(flags!=2)memset(in+20,0,4);
        e=journal_raw(j,RB_RESTART_DONE,in,out,sizeof(out),&used);
        return e?win32_error(e):0;
    }
    if(action==W32R_SHUTDOWN_END){
        e=journal(j,RB_RESTART_NEXT,2,out,sizeof(out),&used);
        if(e){line(j,"[win32] restart end result=error error=%u",win32_error(e),0);return win32_error(e);}
        if(get32(out+4)==2)return 170;   /* admitted meanwhile: NEXT again */
        line(j,"[win32] restart complete handed=%u",get32(out+12),0);return 0;
    }
    return 87;
}
int desk_restart_journal_status(const struct desk_restart_journal *j,struct desk_restart_status *s)
{
    uint8_t out[RB_RESTART_RECORD];size_t used=0;int e=journal(j,RB_RESTART_STATUS,0,out,sizeof(out),&used);
    if(e)return e;if(used!=RB_RESTART_RECORD)return -EIO;
    s->programs=get32(out+4);s->held=get32(out+8);s->uncertain=get32(out+12);s->inputs=get32(out+16);s->flags=get32(out+20);
    s->personal=get32(out+24);
    return 0;
}
int desk_restart_journal_admit(const struct desk_restart_journal *j,uint32_t flags,struct desk_restart_admission *a)
{
    uint8_t out[RB_RESTART_RECORD];size_t used=0;int e=journal(j,RB_RESTART_ADMIT,flags,out,sizeof(out),&used);
    memset(a,0,sizeof(*a));if(e)return e;if(used!=RB_RESTART_RECORD)return -EIO;
    a->machine=get32(out+4);a->personal=get32(out+8);a->pending=get32(out+12);a->refused=get32(out+16);a->flags=get32(out+20);
    return 0;
}
int desk_restart_journal_approve(const struct desk_restart_journal *j,uint32_t *requeued,uint32_t *admitted)
{
    uint8_t out[RB_RESTART_RECORD];size_t used=0;int e=journal(j,RB_RESTART_APPROVE,0,out,sizeof(out),&used);
    if(e)return e;if(used!=RB_RESTART_RECORD)return -EIO;
    *requeued=get32(out+4);*admitted=get32(out+8);return 0;
}
unsigned desk_restart_journal_notice(const struct desk_restart_status *s)
{
    if(!s->held && !s->inputs && !(s->flags&DESK_RESTART_WININIT))return 0;   /* finding 2: unadmitted values too */
    return s->flags&DESK_RESTART_ADMINISTRATOR ? 2u : 1u;
}

/* ---- fx-instacc round 3: uncertain hand-offs ---- */
static uint64_t get64(const uint8_t *p){return get32(p)|(uint64_t)get32(p+4)<<32;}
static int journal_body(const struct desk_restart_journal *j,unsigned op,const uint8_t in[RB_RESTART_RECORD],
                        uint8_t *out,size_t cap,size_t *used)
{
    *used=0;if(!j||!j->rpc)return -ENOSYS;
    int e=j->rpc(j->ctx,op,in,RB_RESTART_RECORD,out,cap,used);
    if(!e&&(*used<RB_RESTART_RECORD||get32(out)!=1))e=-EIO;
    return e;
}
int desk_restart_journal_uncertain(const struct desk_restart_journal *j,unsigned index,struct desk_restart_uncertain *u)
{
    uint8_t out[RB_RESTART_RECORD+DESK_RESTART_COMMAND+32];size_t used=0;
    int e=journal(j,RB_RESTART_UNCERTAIN,index,out,sizeof(out),&used);if(e)return e;
    if(get32(out+4)==1)return 1;
    uint32_t n=get32(out+24);
    if(get32(out+4)||!n||n>DESK_RESTART_COMMAND||used!=RB_RESTART_RECORD+n||out[RB_RESTART_RECORD+n-1]||
       memchr(out+RB_RESTART_RECORD,0,n-1)||(get32(out+8)!=1&&get32(out+8)!=2)||(get32(out+12)!=1&&get32(out+12)!=2)||!get64(out+16))return -EIO;
    memset(u,0,sizeof(*u));u->id=get64(out+16);u->scope=get32(out+8);u->kind=get32(out+12);u->total=get32(out+28);
    memcpy(u->command,out+RB_RESTART_RECORD,n);return 0;
}
int desk_restart_journal_reconcile(const struct desk_restart_journal *j,const struct desk_restart_uncertain *u,unsigned answer)
{
    if(!u||(answer!=DESK_RESTART_FINISHED&&answer!=DESK_RESTART_RUN_AGAIN))return -EINVAL;
    uint8_t in[RB_RESTART_RECORD]={0},out[RB_RESTART_RECORD];size_t used=0;
    put32(in,1);put32(in+4,answer);put32(in+8,(uint32_t)u->id);put32(in+12,(uint32_t)(u->id>>32));put32(in+16,u->scope);
    int e=journal_body(j,RB_RESTART_RECONCILE,in,out,sizeof(out),&used);
    char text[112];
    int n=snprintf(text,sizeof(text),"[win32] restart uncertain job=%llu answer=%s error=%d",(unsigned long long)u->id,
                   answer==DESK_RESTART_FINISHED?"finished":"again",e);
    if(n>0&&(size_t)n<sizeof(text)&&j&&j->record)j->record(j->ctx,text);
    return e;
}
int desk_restart_uncertain_collect(const struct desk_restart_journal *j,struct desk_restart_uncertain *list,unsigned cap)
{
    if(!list)return -EINVAL;
    unsigned kept=0,index=0;
    /* bounded: every step either keeps a job, settles one or ends */
    for(unsigned guard=0;guard<2u*64u+2u&&kept<cap;guard++){
        int e=desk_restart_journal_uncertain(j,index,&list[kept]);
        if(e==1)break;
        if(e)return kept?(int)kept:e;
        if(list[kept].kind==2){   /* a consumed value started no process: nothing to ask */
            e=desk_restart_journal_reconcile(j,&list[kept],DESK_RESTART_FINISHED);
            if(e)index++;          /* left uncertain: listed again next time, skip it now */
            continue;
        }
        kept++;index++;
    }
    return (int)kept;
}
void desk_restart_program_name(const char *command,char *out,size_t cap)
{
    if(!cap)return;out[0]=0;if(!command)return;
    const char *p=command;while(*p==' '||*p=='\t')p++;
    const char *end;
    if(*p=='"'){p++;end=strchr(p,'"');if(!end)end=p+strlen(p);}
    else{
        /* unquoted: up to an executable extension followed by a blank or the end
         * (C:\Program Files\App\SETUP.EXE /x), else the first blank */
        end=NULL;
        for(const char *q=p;*q&&!end;q++){
            if(q[0]!='.'||!q[1]||!q[2]||!q[3])continue;
            char x[4]={(char)(q[1]|32),(char)(q[2]|32),(char)(q[3]|32),0};
            if((!strcmp(x,"exe")||!strcmp(x,"com")||!strcmp(x,"bat")||!strcmp(x,"pif"))&&(!q[4]||q[4]==' '||q[4]=='\t'))end=q+4;
        }
        if(!end){end=p;while(*end&&*end!=' '&&*end!='\t')end++;}
    }
    const char *name=p;for(const char *q=p;q<end;q++)if(*q=='\\'||*q=='/'||*q==':')name=q+1;
    size_t n=(size_t)(end-name);if(n>=cap)n=cap-1;
    memcpy(out,name,n);out[n]=0;
}
