/* fx-instacc round 6: one case per remaining point of the third Codex
 * design-conformance review (build/codex/review-round5.md, items 1-9) that
 * the broker, the journals, the engine or the w32srv registry carry, on
 * the production code (restart_fixture.inc). Each case runs in its own
 * process and C: tree and prints "CASE R<n> PASS|FAIL <title>" (n = the
 * review's item number).
 * The same source builds against the round 5 sources (d54b507a7; the
 * fixture's ROUND6 is 0 there): every case must FAIL on them and PASS on
 * round 6 (tests/host/security/test_win32_broker.py). The kernel halves:
 * items 1 and 3 (call 101 operation 23 on an absent object, pins of one
 * check all or none) tests/host/security/file_enforcement_test.c on the
 * real FAT/VFS; item 9 (explicit lpApplicationName and the virtual
 * COMMAND.COM) tests/host/win32/kernel_core_test.c.
 * SPDX-License-Identifier: MIT */
#include "restart_fixture.inc"
#include <sys/wait.h>

static char base[256];

#define CHECK(x) do{if(!(x)){printf("CHECK FAILED %s:%d: %s\n",__FILE__,__LINE__,#x);_exit(1);}}while(0)
static uint8_t out[RB_RESTART_RECORD+2200];
static size_t used;
static void fresh(const char *name)
{
    int n=snprintf(root,sizeof(root),"%s/%s",base,name);CHECK(n>0&&(size_t)n<sizeof(root));CHECK(!mkdir(root,0700));
    setup_tree();log_reset();
}
static int admit_as(unsigned lease,uint32_t flags){return request(lease,RB_RESTART_ADMIT,flags,out,sizeof(out),&used);}
static int ack(unsigned lease,uint32_t result,uint64_t id,uint32_t scope)
{
    uint8_t in[RB_RESTART_RECORD]={0},o[RB_RESTART_RECORD];size_t u=0;
    rb_put32(in,1);rb_put32(in+4,result);rb_put64(in+8,id);rb_put32(in+16,scope);
    return rb_exchange(&broker,slot_of(lease),RB_RESTART_DONE,in,sizeof(in),o,sizeof(o),&u);
}
/* The durable records of a journal (through the production store): kind, state, uid. */
static unsigned states(const char *dir_native,unsigned scope,uint32_t owner,unsigned kind,unsigned state,uint32_t uid)
{
    char dir[512];path_of(dir_native,dir,sizeof(dir));
    struct rj_posix px;struct rj_io io;if(rj_posix_io(&px,dir,&io))return 0;
    struct rj_store st;if(rj_store_init(&st,&io,scope,owner,sid,42))return 0;
    uint8_t *wire=NULL;size_t n=0;if(rj_store_read(&st,scope,owner,&wire,&n))return 0;
    unsigned found=0;
    for(unsigned i=0;i<rb_get32(wire+64);i++){const uint8_t *j=wire+RJ_HEADER+(size_t)i*RJ_RECORD;
        if(rb_get32(j+RJ_JOB_STATE)==state&&rb_get32(j+RJ_JOB_KIND)==kind&&rb_get32(j+RJ_JOB_UID)==uid)found++;}
    free(wire);return found;
}
static unsigned machine_states(unsigned kind,unsigned state,uint32_t uid){return states("/System/Security/Restart",RJ_MACHINE,0,kind,state,uid);}
static unsigned bob_states(unsigned state){return states("/Windows/Profiles/u000003e9/Settings/Restart",RJ_PERSONAL,1001,RJ_PROGRAM,state,1001);}
/* fx-instacc round 5 (D11) invariant: durable personal work of an account is discoverable from the machine journal */
static int bob_discoverable(void)
{
    unsigned open_jobs=bob_states(RJ_PREPARED)+bob_states(RJ_HANDED);
    unsigned indexed=machine_states(RJ_INDEX,RJ_PREPARED,1001);
    printf("Bob: open personal jobs=%u active index records=%u\n",open_jobs,indexed);
    return !open_jobs||indexed;
}
/* A REG_SZ value from UTF-8 (the registry stores UTF-16). */
static void set_utf8(struct wr_key *k,const char *name,const char *text)
{
    uint16_t wide[512];size_t n=0;const unsigned char *p=(const unsigned char *)text;
    while(*p){uint32_t c=*p;unsigned extra=c<0x80?0:(c&0xe0)==0xc0?1:(c&0xf0)==0xe0?2:3;
        if(extra){c&=0x3f>>extra;for(unsigned i=1;i<=extra;i++)c=c<<6|(p[i]&0x3f);}
        p+=1+extra;CHECK(c<0x10000&&n<511);wide[n++]=(uint16_t)c;}
    wide[n++]=0;uint8_t data[1024];for(size_t i=0;i<n;i++){data[2*i]=(uint8_t)wide[i];data[2*i+1]=(uint8_t)(wide[i]>>8);}
    broker.maintenance=1;CHECK(!wr_put(&w,k,name,1,data,(uint32_t)(2*n)));CHECK(!wr_flush(&w));broker.maintenance=0;
}
/* A client's registry request over its own link (RB_WIN32, as advapi32 sends it). */
static uint32_t w32_flags;   /* the request's flags field for the next w32() (RegReplaceKey: 1 = the staged bytes) */
static struct w32r_reply w32(unsigned lease,unsigned op,uint32_t key,const char *path,const char *name,uint32_t access,uint32_t index,
                             uint32_t type,const void *data,uint32_t bytes)
{
    size_t p=strlen(path)+1,q=strlen(name)+1,n=sizeof(struct w32r_request)+p+q+bytes;uint8_t *in=calloc(1,n),reply[4096];CHECK(in);
    struct w32r_request r={.version=W32R_VERSION,.op=op,.key=key,.index=index,.type=type,.access=access,.flags=w32_flags,
                           .path_bytes=(uint32_t)p,.name_bytes=(uint32_t)q,.data_bytes=bytes};
    w32_flags=0;
    memcpy(in,&r,sizeof(r));memcpy(in+sizeof(r),path,p);memcpy(in+sizeof(r)+p,name,q);if(bytes)memcpy(in+sizeof(r)+p+q,data,bytes);
    size_t got=0;int e=rb_exchange(&broker,slot_of(lease),RB_WIN32,in,n,reply,sizeof(reply),&got);free(in);
    struct w32r_reply a;memset(&a,0,sizeof(a));
    if(e){a.error=1006;return a;}
    CHECK(got>=sizeof(a));memcpy(&a,reply,sizeof(a));return a;
}
/* The CONSUMING machine program job's id and value identity. */
static uint64_t consuming_job(uint8_t identity[32])
{
    for(unsigned i=0;i<rj_count(&engine.machine);i++){const uint8_t *j=rj_job(&engine.machine,i);
        if(rb_get32(j+RJ_JOB_KIND)==RJ_PROGRAM&&(rb_get32(j+RJ_JOB_FLAGS)&RJ_FLAG_CONSUMING)){
            if(identity)memcpy(identity,j+RJ_JOB_IDENTITY,32);return rb_get64(j);}}
    return 0;
}

/* the registry cache barrier around a mutation (broker.c cache_barrier): fails the next n times */
static unsigned barrier_failures;
int rb_cache_barrier(int begin){if(begin&&barrier_failures){barrier_failures--;return -EIO;}return 0;}

/* Item 2 (P1, D2): a marking pass that stopped keeps every pin; the later jobs are not cancelled */
static void r2(void)
{
    fresh("r2");boot();
    put("/WINDOWS/TEMP/A.TMP","a");put("/WINDOWS/WININIT.INI","[rename]\r\nNUL=C:\\WINDOWS\\TEMP\\A.TMP\r\n");
    CHECK(!admit_as(1,2)&&word(out,1)==2);               /* Alice's line and its retirement */
    put("/WINDOWS/TEMP/B.TMP","b");put("/WINDOWS/WININIT.INI","[rename]\r\nNUL=C:\\WINDOWS\\TEMP\\B.TMP\r\n");
    CHECK(!admit_as(4,2)&&word(out,1)==2);               /* Carol's, admitted after Alice's */
    CHECK(user_drop("/WINDOWS/TEMP/B.TMP")==-EBUSY);     /* fenced */
    /* the next pass of this boot stops at Alice's job (her account cannot be looked up): Carol's job is not visited */
    account_fail_uid=1000;account_fail_count=1;
    CHECK(!admit_as(1,2));
    account_fail_count=0;
    int pinned=pinned_at("/WINDOWS/TEMP/B.TMP")>=0&&pinned_at("/WINDOWS/TEMP/A.TMP")>=0;
    printf("after the incomplete pass: Carol's and Alice's bound files pinned=%d\n",pinned);
    CHECK(!admit_as(1,2));                               /* a complete pass of the same boot */
    printf("cancelled as unpinned: %s\n",logged("result=unpinned")?"yes":"no");
    CHECK(!logged("result=unpinned"));                   /* neither job lost its continuity */
    CHECK(pinned&&user_drop("/WINDOWS/TEMP/B.TMP")==-EBUSY);   /* nothing was swept: still fenced */
    stop_broker();boot();
    CHECK(!present("/WINDOWS/TEMP/A.TMP")&&!present("/WINDOWS/TEMP/B.TMP"));   /* both applied at the next start */
    stop_broker();
}
/* Item 4 (P2, D3): the receipts are the broker's alone; an application can neither drop nor forge one */
static void r4a(void)
{
    fresh("r4a");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    set_sz(machine_key("RunOnce"),"X","C:\\WINDOWS\\TEMP\\ONCE.EXE /x");
    machine_faults();machine_write_skip=1;machine_write_failures=1;   /* the admission's seal goes, clearing CONSUMING fails */
    CHECK(!admit_as(1,2)&&word(out,1)==1);
    machine_write_failures=0;
    CHECK(values_of("RunOnce")==0);                      /* the value left with its receipt, durably */
    stop_broker();start_broker();                        /* a crash before CONSUMING was cleared */
    /* Alice's programs (an administrator: HKLM is writable) try the receipt and its ancestors */
    struct w32r_reply h=w32(2,W32R_OPEN,W32R_HKLM,"Software\\CiukiOS\\Restart\\Receipts","",2u,0,0,NULL,0);
    printf("open Receipts for KEY_SET_VALUE: error=%u\n",h.error);
    if(!h.error){
        /* round 5: the receipt is deleted through the handle */
        for(unsigned id=1;id<8;id++){char name[8];snprintf(name,sizeof(name),"%u",id);(void)w32(2,W32R_DELETE_VALUE,h.key,"",name,0,0,0,NULL,0);}
    }
    /* the same program registers the same RunOnce entry again: a new registration, not the consumed one */
    set_sz(machine_key("RunOnce"),"X","C:\\WINDOWS\\TEMP\\ONCE.EXE /x");
    CHECK(!rw_boot(&engine,sid,42)&&engine.ready);       /* reconciliation: the receipt proves the removal */
    printf("RunOnce values after reconciliation=%u\n",values_of("RunOnce"));
    CHECK(values_of("RunOnce")==1);                      /* the new registration is kept */
    CHECK(h.error==5);
    struct w32r_reply c=w32(2,W32R_CREATE,W32R_HKLM,"Software\\CiukiOS\\Restart\\Receipts\\Forged","",0x2001fu,0,0,NULL,0);
    struct w32r_reply d=w32(2,W32R_DELETE_KEY,W32R_HKLM,"Software\\CiukiOS","",0,0,0,NULL,0);
    struct w32r_reply e=w32(3,W32R_CREATE,W32R_HKCU,"Software\\CiukiOS\\Restart","",0x2001fu,0,0,NULL,0);   /* Bob, his own hive */
    printf("create below Receipts: error=%u; delete HKLM\\Software\\CiukiOS: error=%u; Bob's HKCU Restart: error=%u\n",
           c.error,d.error,e.error);
    CHECK(c.error==5&&d.error==5&&e.error==5);
    CHECK(!w32(2,W32R_OPEN,W32R_HKLM,"Software\\CiukiOS\\Restart\\Receipts","",0x20019u,0,0,NULL,0).error);   /* reading stays open */
    stop_broker();
}
static void r4b(void)
{
    /* RegReplaceKey of HKLM (an administrator's program) with an image carrying a forged receipt for a job whose
     * removal did not happen: the replacement does not bring receipts; the value is removed once, not run twice */
    fresh("r4b");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    set_sz(machine_key("RunOnce"),"Y","C:\\WINDOWS\\TEMP\\ONCE.EXE /y");
    barrier_failures=1;                                  /* the removal fails before anything is removed */
    CHECK(!admit_as(1,2)&&word(out,1)==1);
    CHECK(values_of("RunOnce")==1);
    uint8_t identity[32];uint64_t job=consuming_job(identity);CHECK(job);
    char name[24];snprintf(name,sizeof(name),"%llu",(unsigned long long)job);
    broker.maintenance=1;                                /* the image's forged receipt (crafted bytes) */
    struct wr_key *forged=key_path(w.roots[0],0,"Software\\CiukiOS\\Restart\\Receipts");CHECK(!wr_put(&w,forged,name,3,identity,32));
    broker.maintenance=0;
    struct w32r_reply save=w32(2,W32R_HIVE,W32R_HKLM,"","",0,W32R_HIVE_SAVE,0,NULL,0);
    CHECK(!save.error&&save.count);
    broker.maintenance=1;CHECK(!wr_remove_value(&w,forged,name));CHECK(!wr_flush(&w));broker.maintenance=0;   /* live: no receipt */
    w32_flags=1;struct w32r_reply replace=w32(2,W32R_HIVE,W32R_HKLM,"","",0,W32R_HIVE_REPLACE,save.count,NULL,0);
    printf("RegReplaceKey HKLM staged=%u error=%u\n",save.count,replace.error);
    CHECK(!replace.error);
    stop_broker();boot();                                /* the replacement applies at the start, then the boot step */
    printf("RunOnce values after the replacement and the boot step=%u\n",values_of("RunOnce"));
    CHECK(values_of("RunOnce")==0);                      /* removed with a real receipt: run once */
    stop_broker();
}
/* Item 5 (P2, D5): link ids are never reused across the broker's reconstruction */
static void r5(void)
{
    fresh("r5");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    set_sz(machine_key("RunOnce"),"M","C:\\WINDOWS\\TEMP\\ONCE.EXE /m");
    CHECK(!admit_as(1,2));stop_broker();boot();
    CHECK(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    CHECK(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==0);   /* handed, outstanding on this link */
    uint64_t job=rb_get64(out+24);
    unsigned old_slot=slots[0];uint32_t old_id=broker.links[old_slot].id;
    broker_fault_reset();                                /* the service's fault path; the engine keeps its records */
    CHECK(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));                   /* Alice's desktop connects again */
    printf("link before slot=%u id=%u, after slot=%u id=%u\n",old_slot,old_id,slots[0],broker.links[slots[0]].id);
    int r=request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used);
    printf("NEXT on the new link: %d\n",r);
    CHECK(!r&&word(out,1)==1);                           /* not EBUSY: the dead link's record is not this link's */
    CHECK(!request(1,RB_RESTART_UNCERTAIN,0,out,sizeof(out),&used));
    printf("uncertain listed=%u job=%llu\n",word(out,7),(unsigned long long)rb_get64(out+16));
    CHECK(word(out,7)==1&&word(out,1)==0&&rb_get64(out+16)==job);   /* the dead link's hand-off is asked about */
    stop_broker();
}
/* Item 6 (P2, D6): a machine-journal write fault inside the store: the durable state decides */
static uint64_t r6_handed(const char *name)
{
    fresh(name);boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    set_sz(machine_key("RunOnce"),"A","C:\\WINDOWS\\TEMP\\ONCE.EXE /a");
    CHECK(!admit_as(1,2)&&word(out,1)==1);stop_broker();boot();machine_faults();
    CHECK(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    CHECK(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==0);
    return rb_get64(out+24);
}
/* a: the intent is never marked: the acknowledgement did not reach the disk; a retry records it */
static void r6a(void)
{
    uint64_t a=r6_handed("r6a");
    machine_patch_failures=1;
    int first=ack(1,1,a,RJ_MACHINE),retry=ack(1,1,a,RJ_MACHINE);
    printf("job %llu: acknowledgement %d, retry %d, durable complete=%u\n",(unsigned long long)a,first,retry,
           machine_states(RJ_PROGRAM,RJ_COMPLETE,1000));
    CHECK(first&&!retry&&machine_states(RJ_PROGRAM,RJ_COMPLETE,1000)==1);
    stop_broker();
}
/* b: the same fault, then the desktop releases the hand-off without a result: it is HANDED and asked about */
static void r6b(void)
{
    uint64_t b=r6_handed("r6b");
    machine_patch_failures=1;
    CHECK(ack(1,1,b,RJ_MACHINE));
    CHECK(!ack(1,RB_DONE_ABANDON,b,RJ_MACHINE));
    CHECK(!request(1,RB_RESTART_UNCERTAIN,0,out,sizeof(out),&used));
    printf("job %llu released: uncertain listed=%u job=%llu\n",(unsigned long long)b,word(out,7),(unsigned long long)rb_get64(out+16));
    CHECK(word(out,7)==1&&word(out,1)==0&&rb_get64(out+16)==b);
    uint8_t in[RB_RESTART_RECORD]={0},o[RB_RESTART_RECORD];size_t u=0;
    rb_put32(in,1);rb_put32(in+4,1);rb_put64(in+8,b);rb_put32(in+16,RJ_MACHINE);
    CHECK(!rb_exchange(&broker,slot_of(1),RB_RESTART_RECONCILE,in,sizeof(in),o,sizeof(o),&u));   /* and answered */
    CHECK(machine_states(RJ_PROGRAM,RJ_COMPLETE,1000)==1);
    stop_broker();
}
/* c: the intent is marked, the replacement fails: the write took effect; the answer is success, not a failure */
static void r6c(void)
{
    uint64_t c=r6_handed("r6c");
    machine_move_failures=1;
    int first=ack(1,1,c,RJ_MACHINE),retry=first?ack(1,1,c,RJ_MACHINE):0;
    printf("job %llu: acknowledgement %d, retry %d, durable complete=%u\n",(unsigned long long)c,first,retry,
           machine_states(RJ_PROGRAM,RJ_COMPLETE,1000));
    CHECK(!retry&&machine_states(RJ_PROGRAM,RJ_COMPLETE,1000)==1);
    CHECK(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==1);   /* the link holds nothing more */
    stop_broker();
}
/* Item 7 (P2, D11): personal work is never durable without its index; old journals are indexed at the boot step */
static void r7a(void)
{
    /* a: the index cannot be written (a fault inside the machine journal's write) */
    fresh("r7a");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");machine_faults();
    set_sz(user_key(3,"RunOnce"),"B","C:\\WINDOWS\\TEMP\\ONCE.EXE /b");
    machine_patch_failures=1;
    (void)admit_as(3,1);machine_patch_failures=0;
    CHECK(bob_discoverable());
    printf("Bob's RunOnce values kept=%u\n",user_values(3,"RunOnce"));
    stop_broker();accounts[1].deleted=1;boot();          /* Bob is deleted: nothing of his may stay pending */
    CHECK(!bob_states(RJ_PREPARED));
    accounts[1].deleted=0;stop_broker();
}
static void r7b(void)
{
    /* b: the machine journal is full */
    fresh("r7b");boot();
    for(unsigned i=0;i<RJ_JOBS;i++){char n[16];snprintf(n,sizeof(n),"V%02u",i);set_sz(machine_key("RunOnce"),n,"C:\\missing.exe");}
    CHECK(!admit_as(1,2)&&word(out,1)==RJ_JOBS);         /* 64 unresolved machine jobs */
    set_sz(user_key(3,"RunOnce"),"B","C:\\missing.exe /b");
    (void)admit_as(3,1);
    CHECK(bob_discoverable());
    CHECK(user_values(3,"RunOnce")==1);                  /* kept in the hive, admitted once the index can be written */
    stop_broker();
}
static void r7c(void)
{
    /* c: a journal written before its index existed (rounds 2-4) is indexed by the boot step */
    fresh("r7c");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    set_sz(user_key(3,"RunOnce"),"B","C:\\WINDOWS\\TEMP\\ONCE.EXE /b");
    CHECK(!admit_as(3,1)&&word(out,2)==1);
    stop_broker();
    CHECK(set_state("/System/Security/Restart",RJ_MACHINE,0,RJ_INDEX,1,RJ_PREPARED,RJ_COMPLETE)==1);   /* no index */
    accounts[1].deleted=1;boot();
    printf("Bob's legacy journal: prepared=%u cancelled=%u\n",bob_states(RJ_PREPARED),bob_states(RJ_CANCELLED));
    CHECK(!bob_states(RJ_PREPARED)&&bob_states(RJ_CANCELLED)==1);
    accounts[1].deleted=0;stop_broker();
}
/* Item 8 (P2, D7): a command CP1252 cannot carry is refused and kept, bound or not */
static void r8(void)
{
    fresh("r8");boot();
    set_utf8(machine_key("RunOnce"),"Han","C:\\missing.exe \xe6\x97\xa5\xe6\x9c\xac");     /* no image: unresolved */
    set_utf8(user_key(3,"RunOnce"),"Han","C:\\missing.exe \xe6\x97\xa5\xe6\x9c\xac");
    CHECK(!admit_as(1,2));(void)admit_as(3,1);
    printf("machine RunOnce kept=%u, Bob's kept=%u\n",values_of("RunOnce"),user_values(3,"RunOnce"));
    CHECK(values_of("RunOnce")==1&&user_values(3,"RunOnce")==1);
    CHECK(!machine_states(RJ_PROGRAM,RJ_PREPARED,1000)&&!bob_states(RJ_PREPARED));
    CHECK(logged("reason=not-ansi"));
    stop_broker();
}

int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    if(argc!=2||strlen(argv[1])>=sizeof(base)-40)return 2;
    snprintf(base,sizeof(base),"%s",argv[1]);
    static const struct { void (*fn)(void); const char *id, *title; } cases[]={
        {r2,"R2","a marking pass that stopped part way keeps every pin; no later job is cancelled as unpinned"},
        {r4a,"R4a","no client deletes or creates a receipt or deletes an ancestor; a re-registered value survives reconciliation"},
        {r4b,"R4b","RegReplaceKey of HKLM brings no receipt: a forged one in the image is dropped, the value removed once"},
        {r5,"R5","the broker rebuilt after a fault never reuses a link id: NEXT answers, the dead hand-off is asked about"},
        {r6a,"R6a","a machine-journal write fault before the intent's mark: the retried acknowledgement is recorded"},
        {r6b,"R6b","the same fault, then the hand-off released: the durably HANDED job is asked about and answered"},
        {r6c,"R6c","a fault after the intent's mark (the write took effect): the acknowledgement answers success"},
        {r7a,"R7a","the index cannot be written: no personal work is published without it; the value stays"},
        {r7b,"R7b","a full machine journal: no personal work is published without its index; the value stays"},
        {r7c,"R7c","a personal journal written before its index (rounds 2-4) is indexed by the boot step and retired"},
        {r8,"R8","an unresolved command CP1252 cannot carry is refused and kept in the hive"},
    };
    unsigned passed=0,total=sizeof(cases)/sizeof(*cases);
    for(unsigned i=0;i<total;i++){
        fflush(stdout);pid_t pid=fork();
        if(!pid){cases[i].fn();for(unsigned k=0;k<PEERS;k++)if(refs[k]){printf("CHECK FAILED lease %u still retained\n",k+1);_exit(1);}exit(0);}   /* exit(): LeakSanitizer checks the case (round 7) */
        int status=0;waitpid(pid,&status,0);
        int ok=WIFEXITED(status)&&!WEXITSTATUS(status);passed+=(unsigned)ok;
        printf("CASE %s %s %s\n",cases[i].id,ok?"PASS":"FAIL",cases[i].title);
    }
    printf("fx-instacc review round 5 points: %u/%u PASS (%s sources)\n",passed,total,ROUND6?"round 6":"round 5");
    return passed==total?0:1;
}
