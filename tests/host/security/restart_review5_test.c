/* fx-instacc round 5: one case per defect of the second Codex
 * design-conformance review (build/codex/review-round4.md, D1-D12) that the
 * broker, the journals, the engine or the desktop driver carry, on the
 * production code (restart_fixture.inc). Each case runs in its own process
 * and C: tree and prints "CASE D<n> PASS|FAIL <title>".
 * The same source builds against the round 4 sources (30f89bb2c; the
 * fixture's ROUND5 is 0 there): every case must FAIL on them and PASS on
 * round 5 (tests/host/security/test_win32_broker.py). Where round 4 has no
 * interface for the fixed behaviour the baseline checks the observable
 * outcome, or (D12) evaluates round 4's own expression, quoted below.
 * The kernel halves: D1/D2/D4 tests/host/security/file_enforcement_test.c
 * and native_namespace_test.c (call 101 operations 23/24 on the real
 * FAT/VFS), D9 tests/host/win32 (kernel32 and the kernel's image search).
 * SPDX-License-Identifier: MIT */
#include "restart_fixture.inc"
#include "../../../src/shared/w32_image_search.h"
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
static const char *reply_command(void){return (const char *)out+RB_RESTART_RECORD;}
static const char *reply_image_bytes(void){return (const char *)out+RB_RESTART_RECORD+word(out,4);}
/* The states of a personal journal's records, read through the production store. */
static unsigned personal_states(const char *profile,uint32_t uid,unsigned state,unsigned kind)
{
    char dir[512],native[300];snprintf(native,sizeof(native),"%s/Settings/Restart",profile);path_of(native,dir,sizeof(dir));
    struct rj_posix px;struct rj_io io;if(rj_posix_io(&px,dir,&io))return 0;
    struct rj_store st;if(rj_store_init(&st,&io,RJ_PERSONAL,uid,sid,42))return 0;
    uint8_t *wire=NULL;size_t n=0;if(rj_store_read(&st,RJ_PERSONAL,uid,&wire,&n))return 0;
    unsigned found=0;
    for(unsigned i=0;i<rb_get32(wire+64);i++){const uint8_t *j=wire+RJ_HEADER+(size_t)i*RJ_RECORD;
        if(rb_get32(j+RJ_JOB_STATE)==state&&rb_get32(j+RJ_JOB_KIND)==kind&&rb_get32(j+RJ_JOB_UID)==uid)found++;}
    free(wire);return found;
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
/* The file a handed image names for the launcher: its bytes are the A API's
 * (decoded from CP1252 as kernel32's k32_path and the PE start-up do),
 * then C: -> the native tree. */
static int image_holds(const char *image_bytes,const char *text)
{
    char utf8[800],native[300];
    if(w32_acp_utf8(image_bytes,(unsigned)strlen(image_bytes),utf8,sizeof(utf8)))return 0;
    if(rw_native(utf8,native,sizeof(native)))return 0;
    printf("image %s -> %s\n",utf8,native);
    return holds(native,text);
}

/* D1 (P1): the account's own namespace; one physical binding for check, hash and launch */
static void d1(void)
{
    fresh("d1");boot();
    mkdirs("/Windows/Profiles/u000003e9/AppData/Local/Temp");   /* Bob's session view of C:\WINDOWS\TEMP */
    put("/Windows/Profiles/u000003e9/AppData/Local/Temp/RESUME.EXE","MZ bob's resume");
    put("/WINDOWS/TEMP/RESUME.EXE","MZ machine decoy");          /* what the SYSTEM service's own namespace holds */
    set_sz(user_key(3,"RunOnce"),"Resume","C:\\WINDOWS\\TEMP\\RESUME.EXE /r");
    CHECK(!admit_as(3,1)&&word(out,2)==1);
    stop_broker();boot();
    CHECK(!request(3,RB_RESTART_NEXT,3,out,sizeof(out),&used)&&word(out,1)==0);
    printf("handed command=%s image=%s\n",reply_command(),reply_image_bytes());
    CHECK(image_holds(reply_image_bytes(),"MZ bob's resume"));   /* the file Bob's own namespace resolves, nothing else */
    stop_broker();
}
/* D2 (P1): a replacement of a bound target is never taken for the original */
static void d2(void)
{
    fresh("d2");boot();
    put("/WINDOWS/SYSTEM/LIB.DLL","old library");put("/WINDOWS/TEMP/LIB.NEW","new library");
    put("/WINDOWS/WININIT.INI","[rename]\r\nC:\\WINDOWS\\SYSTEM\\LIB.DLL=C:\\WINDOWS\\TEMP\\LIB.NEW\r\n");
    CHECK(!admit_as(1,2)&&word(out,1)==2);
#if ROUND5
    CHECK(user_drop("/WINDOWS/SYSTEM/LIB.DLL")==-EBUSY&&holds("/WINDOWS/SYSTEM/LIB.DLL","old library"));   /* fenced in this boot */
#endif
    /* the machine restarts; before the broker's boot step the target is deleted and created again in the same
     * place with new data: FAT reuses the slot and the first cluster, the creation stamp is restored (identity equal) */
    stop_broker();start_broker();
#if ROUND5
    CHECK(!user_drop("/WINDOWS/SYSTEM/LIB.DLL"));
#else
    drop("/WINDOWS/SYSTEM/LIB.DLL");
#endif
    put("/WINDOWS/SYSTEM/LIB.DLL","user data written after the admission");
    CHECK(!rw_boot(&engine,sid,42)&&engine.ready);
    CHECK(holds("/WINDOWS/SYSTEM/LIB.DLL","user data written after the admission")&&present("/WINDOWS/TEMP/LIB.NEW"));
    /* a start without the broker's boot step breaks the chain: nothing proves the objects in between */
    put("/WINDOWS/SYSTEM/LIB2.DLL","old 2");put("/WINDOWS/TEMP/LIB2.NEW","new 2");
    put("/WINDOWS/WININIT.INI","[rename]\r\nC:\\WINDOWS\\SYSTEM\\LIB2.DLL=C:\\WINDOWS\\TEMP\\LIB2.NEW\r\n");
    CHECK(!admit_as(1,2)&&word(out,1)==2);
    stop_broker();start_broker();stop_broker();   /* REGISTRY never reached its boot step in that start */
    boot();
    CHECK(holds("/WINDOWS/SYSTEM/LIB2.DLL","old 2")&&present("/WINDOWS/TEMP/LIB2.NEW"));
    CHECK(logged("result=unpinned"));
    stop_broker();
}
/* D3 (P1): a later hive commit does not prove that a value was removed */
static unsigned barrier_failures;
int rb_cache_barrier(int begin){if(begin&&barrier_failures){barrier_failures--;return -EIO;}return 0;}
static void d3(void)
{
    fresh("d3");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    set_sz(machine_key("RunOnce"),"Twice","C:\\WINDOWS\\TEMP\\ONCE.EXE /twice");
    barrier_failures=1;   /* the removal fails before anything is removed */
    CHECK(!admit_as(1,2)&&word(out,1)==1);
    CHECK(values_of("RunOnce")==1);
    set_sz(machine_key("Run"),"Other","C:\\WINDOWS\\TEMP\\ONCE.EXE");   /* an unrelated commit moves the hive's sequence */
    stop_broker();boot();
    CHECK(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    CHECK(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==0);
    CHECK(!ack(1,1,rb_get64(out+24),RJ_MACHINE));
    printf("RunOnce values left=%u\n",values_of("RunOnce"));
    CHECK(values_of("RunOnce")==0);                         /* consumed by its own admission */
    CHECK(!admit_as(1,2)&&word(out,1)==0);                  /* never admitted (run) a second time */
    stop_broker();
}
/* D5 (P2): an uncertain personal job is not hidden by another queue's job with the same id */
static void d5(void)
{
    fresh("d5");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    set_sz(machine_key("RunOnce"),"M","C:\\WINDOWS\\TEMP\\ONCE.EXE /m");set_sz(user_key(1,"RunOnce"),"U","C:\\WINDOWS\\TEMP\\ONCE.EXE /u");
    CHECK(!admit_as(1,2));stop_broker();boot();
    CHECK(!request(1,RB_RESTART_NEXT,3,out,sizeof(out),&used)&&word(out,1)==0);   /* personal job handed ... */
    uint64_t personal=rb_get64(out+24);
    disconnect(1);                                                                /* ... and Alice's desktop dies */
    CHECK(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    CHECK(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==0);   /* her new desktop holds machine job ... */
    uint64_t machine=rb_get64(out+24);
    printf("personal job=%llu machine job=%llu\n",(unsigned long long)personal,(unsigned long long)machine);
    CHECK(personal==machine);                                                     /* ... with the same number */
    CHECK(!request(1,RB_RESTART_UNCERTAIN,0,out,sizeof(out),&used));
    CHECK(word(out,1)==0&&word(out,2)==RJ_PERSONAL&&rb_get64(out+16)==personal);   /* listed */
    uint8_t in[RB_RESTART_RECORD]={0},o[RB_RESTART_RECORD];size_t u=0;
    rb_put32(in,1);rb_put32(in+4,1);rb_put64(in+8,personal);rb_put32(in+16,RJ_PERSONAL);
    CHECK(!rb_exchange(&broker,slot_of(1),RB_RESTART_RECONCILE,in,sizeof(in),o,sizeof(o),&u));   /* and reconcilable */
    CHECK(!ack(1,1,machine,RJ_MACHINE));
    stop_broker();
}
/* D6 (P2): the acknowledgement survives a failed delivery; a released hand-off is asked about */
static int fail_done,forward_done;   /* DONE requests to fail; whether the failing ones reach the broker first */
static unsigned started;
static int stub_rpc(void *c,unsigned op,const void *in,size_t n,void *o,size_t cap,size_t *u)
{
    (void)c;
    /* a result (1, 2) fails; a release without a result (3) needs no journal write and goes through */
    if(op==RB_RESTART_DONE&&fail_done&&rb_get32((const uint8_t *)in+4)!=3){
        fail_done--;if(forward_done)(void)rb_exchange(&broker,slot_of(1),op,in,n,o,cap,u);*u=0;return forward_done?-ENOMEM:-EIO;}
    return rb_exchange(&broker,slot_of(1),op,in,n,o,cap,u);
}
static void stub_record(void *c,const char *line){(void)c;log_line(NULL,line);}
static const struct desk_restart_journal stub_journal={NULL,stub_rpc,stub_record};
static uint32_t stub_call(void *c,unsigned op,unsigned action,uint32_t flags,struct w32r_reply *r,void *d,size_t cap)
{
    (void)c;if(op==DESK_RESTART_JOURNAL)return desk_restart_journal_call(&stub_journal,action,flags,r,d,cap);
    if(op==W32R_SHUTDOWN&&action==W32R_SHUTDOWN_LIST){r->count=0;r->data_bytes=0;return 0;}
    if(op==W32R_ENDSESSION&&action==W32R_SESSION_STATUS){r->key=1;return 0;}
    return op==W32R_ENDSESSION||op==W32R_FLUSH?0:87;
}
static int forever(void *c,uint32_t pid){(void)c;(void)pid;return 1;}
static int stub_kill(void *c,uint32_t pid){(void)c;(void)pid;return 0;}
static int stub_launch(void *c,const char *command){(void)c;(void)command;return (int)(100+started++);}
static void stub_notice(void *c,unsigned k,uint32_t p,uint32_t f){(void)c;(void)k;(void)p;(void)f;}
static void stub_event(void *c,const char *e,uint32_t n){(void)c;char l[160];snprintf(l,sizeof(l),"%s value=%u",e,n);log_line(NULL,l);}
static void run_personal_phase(struct desk_restart *s)
{
    const struct desk_restart_ops ops={NULL,stub_call,forever,stub_kill,stub_launch,stub_notice,stub_event};
    uint64_t now=1000;CHECK(!desk_restart_personal(s,&ops,now));
    for(unsigned i=0;i<2000&&s->stage;i++){now+=20;desk_restart_tick(s,&ops,now);}
}
static void d6(void)
{
    fresh("d6");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    set_sz(user_key(1,"RunOnce"),"A","C:\\WINDOWS\\TEMP\\ONCE.EXE /a");set_sz(user_key(1,"RunOnce"),"B","C:\\WINDOWS\\TEMP\\ONCE.EXE /b");
    CHECK(!admit_as(1,2)&&word(out,2)==2);stop_broker();boot();
    /* the first acknowledgement fails before it reaches the broker (a write fault): retried, both jobs complete */
    struct desk_restart s={0};s.secured=1;fail_done=1;forward_done=0;
    run_personal_phase(&s);
    printf("personal phase error=%d started=%u complete=%u\n",s.error,started,
           personal_states("/Windows/Profiles/u000003e8",1000,RJ_COMPLETE,RJ_PROGRAM));
    CHECK(!s.stage&&!s.error&&started==2);
    CHECK(personal_states("/Windows/Profiles/u000003e8",1000,RJ_HANDED,RJ_PROGRAM)==0);   /* both acknowledged */
    /* the broker commits, the reply is lost; the retried acknowledgement must not fail */
    set_sz(user_key(1,"RunOnce"),"C","C:\\WINDOWS\\TEMP\\ONCE.EXE /c");
    stop_broker();boot();CHECK(!admit_as(1,1));stop_broker();boot();log_reset();
    struct desk_restart t={0};t.secured=1;fail_done=1;forward_done=1;started=0;
    run_personal_phase(&t);
    CHECK(!t.stage&&!t.error&&started==1&&!logged("acknowledgement failed")&&!logged("acknowledgement refused"));
    /* the broker cannot record the outcome at all: the hand-off is released and asked about, not stranded */
    set_sz(user_key(1,"RunOnce"),"D","C:\\WINDOWS\\TEMP\\ONCE.EXE /d");
    stop_broker();boot();CHECK(!admit_as(1,1));stop_broker();boot();
    struct desk_restart v={0};v.secured=1;fail_done=1000000;forward_done=0;started=0;
    run_personal_phase(&v);fail_done=0;
    CHECK(!request(1,RB_RESTART_UNCERTAIN,0,out,sizeof(out),&used));
#if ROUND5
    printf("uncertain listed=%u driver-uncertain=%u\n",word(out,7),v.uncertain);
#else
    printf("uncertain listed=%u\n",word(out,7));
#endif
    CHECK(word(out,7)==1&&word(out,1)==0);   /* reconcilable now, with the link alive */
    stop_broker();
}
/* D7 (P1): one encoding boundary: the launcher receives what CP1252 carries */
static void d7(void)
{
    fresh("d7");boot();
    put("/WINDOWS/TEMP/caf\xc3\xa9.exe","MZ intended");            /* cafe-acute.exe */
    put("/WINDOWS/TEMP/caf\xc3\x83\xc2\xa9.exe","MZ mojibake");     /* its UTF-8 bytes read as CP1252 */
    put("/WINDOWS/TEMP/\xe6\x97\xa5\xe6\x9c\xac.exe","MZ han");      /* no CP1252 spelling */
    set_utf8(machine_key("RunOnce"),"Accent","C:\\WINDOWS\\TEMP\\caf\xc3\xa9.exe /x");
    set_utf8(machine_key("RunOnce"),"Han","C:\\WINDOWS\\TEMP\\\xe6\x97\xa5\xe6\x9c\xac.exe /y");
    CHECK(!admit_as(1,2));
    unsigned kept=values_of("RunOnce");
    stop_broker();boot();
    CHECK(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    CHECK(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==0);
    CHECK(image_holds(reply_image_bytes(),"MZ intended"));       /* not the mojibake-named file */
    CHECK(!strcmp(reply_command(),"C:\\WINDOWS\\TEMP\\caf\xe9.exe /x"));   /* the command line in CP1252 too */
    CHECK(!ack(1,1,rb_get64(out+24),RJ_MACHINE));
    CHECK(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==1);   /* the Han name is never handed ... */
    CHECK(kept==1);                                                               /* ... it stays in the hive */
    stop_broker();
}
/* D8 (P2): a module found after a word split keeps kernel32's quoted command line */
static void d8(void)
{
    fresh("d8");boot();
    mkdirs("/Program Files/App");put("/Program Files/App/Setup.exe","MZ setup");
    set_sz(machine_key("RunOnce"),"Resume","C:\\Program Files\\App\\Setup.exe /resume");
    CHECK(!admit_as(1,2));stop_broker();boot();
    CHECK(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    CHECK(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==0);
    printf("handed command=%s\n",reply_command());
    CHECK(!strcmp(reply_command(),"\"C:\\Program Files\\App\\Setup.exe\" /resume"));
    CHECK(image_holds(reply_image_bytes(),"MZ setup"));
    stop_broker();
}
/* D10 (P2): an unknown boot first; legacy zero-hold records migrated conservatively */
static void zero_holds(const char *dir_native,unsigned scope,uint32_t uid)
{
    char dir[512];path_of(dir_native,dir,sizeof(dir));
    struct rj_posix px;struct rj_io io;CHECK(!rj_posix_io(&px,dir,&io));
    struct rj_store st;CHECK(!rj_store_init(&st,&io,scope,uid,sid,42));
    uint8_t *wire=NULL;size_t n=0;CHECK(!rj_store_read(&st,scope,uid,&wire,&n));
    for(unsigned i=0;i<rb_get32(wire+64);i++){uint8_t *j=wire+RJ_HEADER+(size_t)i*RJ_RECORD;memset(j+100,0,12);}   /* rounds 2-3: no epochs */
    rb_put64(wire+48,rb_get64(wire+48)+1);rb_put32(wire+124,0);rb_put32(wire+124,wr_crc(wire,n));
    CHECK(!rj_store_write(&st,scope,uid,wire,n));free(wire);
}
static void d10(void)
{
    fresh("d10");boot();put("/WINDOWS/TEMP/E.TMP","e");
    put("/WINDOWS/WININIT.INI","[rename]\r\nNUL=C:\\WINDOWS\\TEMP\\E.TMP\r\n");
    CHECK(!admit_as(1,2));stop_broker();
    zero_holds("/System/Security/Restart",RJ_MACHINE,0);
    boot_unknown=1;start_broker();CHECK(!rw_boot(&engine,sid,42));boot_unknown=0;
    CHECK(present("/WINDOWS/TEMP/E.TMP"));   /* the boot is unknown: nothing runs, a zero hold included */
    stop_broker();
    fresh("d10b");boot();put("/WINDOWS/TEMP/F.TMP","f");
    put("/WINDOWS/WININIT.INI","[rename]\r\nNUL=C:\\WINDOWS\\TEMP\\F.TMP\r\n");
    CHECK(!admit_as(1,2));stop_broker();
    zero_holds("/System/Security/Restart",RJ_MACHINE,0);
    boot();
    CHECK(present("/WINDOWS/TEMP/F.TMP"));   /* migrated: it waits for the next start */
#if ROUND5
    CHECK(logged("restart migrate legacy=2"));
#endif
    stop_broker();boot();
    CHECK(!present("/WINDOWS/TEMP/F.TMP"));  /* and runs then */
    stop_broker();
}
/* D11 (P2): a deleted account's personal jobs are cancelled by the boot step */
static void d11(void)
{
    fresh("d11");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    set_sz(user_key(3,"RunOnce"),"B","C:\\WINDOWS\\TEMP\\ONCE.EXE /b");
    CHECK(!admit_as(3,1)&&word(out,2)==1);
    CHECK(personal_states("/Windows/Profiles/u000003e9",1001,RJ_PREPARED,RJ_PROGRAM)==1);
    stop_broker();accounts[1].deleted=1;boot();
    unsigned prepared=personal_states("/Windows/Profiles/u000003e9",1001,RJ_PREPARED,RJ_PROGRAM);
    unsigned cancelled=personal_states("/Windows/Profiles/u000003e9",1001,RJ_CANCELLED,RJ_PROGRAM);
    printf("Bob's personal journal: prepared=%u cancelled=%u\n",prepared,cancelled);
    CHECK(!prepared&&cancelled==1);   /* cancelled, kept under the retired uid */
    accounts[1].deleted=0;stop_broker();
}
/* D12 (P2): an active startup pass is waited for, however long it runs */
static void d12(void)
{
    /* done=1 (the gate started the pass), started=1, completed=0: the pass still runs 61 s after the boot check */
#if ROUND5
    int due=desk_restart_personal_due(1,0,1,0,61000,0);
    CHECK(desk_restart_personal_due(1,0,1,1,61000,0)&&desk_restart_personal_due(1,1,0,0,1000,0));   /* finished; Shift */
    CHECK(!desk_restart_personal_due(0,0,0,0,1000,0)&&desk_restart_personal_due(0,0,0,0,61000,0)); /* undecided gate */
#else
    /* round 4 (30f89bb2c apps/desktop/win32_native.c:876-877, restart_personal_poll):
     * due=(d->startup.done&&(d->startup.skip||desk_startup_completed()))||now>=journal_checked_ms+60000u;
     * desk_startup_completed() counts finished workers: 0 while the pass runs. */
    unsigned done=1,skip=0,completed=0;uint64_t now=61000,checked=0;
    int due=(done&&(skip||completed))||now>=checked+60000u;
#endif
    printf("personal phase due during an active pass at 61 s: %d\n",due);
    CHECK(!due);
}

int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    if(argc!=2||strlen(argv[1])>=sizeof(base)-40)return 2;
    snprintf(base,sizeof(base),"%s",argv[1]);
    static const struct { void (*fn)(void); const char *id, *title; } cases[]={
        {d1,"D1","an HKCU command resolves in the user's own namespace; the checked physical file is what is hashed and launched"},
        {d2,"D2","a bound target replaced in place (identity equal) or a start without the boot step: nothing applied"},
        {d3,"D3","a removal that failed before it started is not taken as done because the hive moved on"},
        {d5,"D5","a live machine job 1 does not hide an uncertain personal job 1"},
        {d6,"D6","a failed acknowledgement is retried, a repeated one is idempotent, an unrecordable one is asked about"},
        {d7,"D7","the hand-off is CP1252: the intended file, not its mojibake twin; a non-ANSI command stays in the hive"},
        {d8,"D8","a module found after a word split is handed with kernel32's quoted command line"},
        {d10,"D10","an unknown boot runs nothing; a zero-hold legacy record waits for the next start"},
        {d11,"D11","a deleted account's personal jobs are cancelled at the boot step, kept under the retired uid"},
        {d12,"D12","the personal phase waits for an active startup pass"},
    };
    unsigned passed=0,total=sizeof(cases)/sizeof(*cases);
    for(unsigned i=0;i<total;i++){
        fflush(stdout);pid_t pid=fork();
        if(!pid){cases[i].fn();for(unsigned k=0;k<PEERS;k++)if(refs[k]){printf("CHECK FAILED lease %u still retained\n",k+1);_exit(1);}exit(0);}   /* exit(): LeakSanitizer checks the case (round 7) */
        int status=0;waitpid(pid,&status,0);
        int ok=WIFEXITED(status)&&!WEXITSTATUS(status);passed+=(unsigned)ok;
        printf("CASE %s %s %s\n",cases[i].id,ok?"PASS":"FAIL",cases[i].title);
    }
    printf("fx-instacc review round 4 defects: %u/%u PASS (%s sources)\n",passed,total,ROUND5?"round 5":"round 4");
    return passed==total?0:1;
}
