/* fx-instacc round 4: one case per finding of the Codex design-conformance
 * review of round 2 (build/codex/review-round2.md), in its order, on the
 * production broker, journals, engine and desktop driver
 * (restart_fixture.inc). Each case runs in its own process and C: tree and
 * prints "CASE <n> PASS|FAIL <title>".
 * The same source builds against the round 3 sources (eee72e96a; the
 * fixture's ROUND4 is 0 there): every case must FAIL on them and PASS on
 * round 4 (tests/host/security/test_win32_broker.py). Where round 3 has no
 * interface for the fixed behaviour the baseline build checks the
 * observable outcome only.
 * Finding 1's kernel half (8.3 aliases resolved by the real FAT/VFS) is in
 * tests/host/security/file_enforcement_test.c (px_path_check).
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
/* the program job of the machine journal whose command is `command` */
static const uint8_t *machine_job(const char *command)
{
    for(unsigned i=0;i<rj_count(&engine.machine);i++){const uint8_t *j=rj_job(&engine.machine,i);
        if(rb_get32(j+RJ_JOB_KIND)==RJ_PROGRAM&&!strcmp(rj_string(j,3),command))return j;}
    return NULL;
}

/* 1 (P1): the broker's pathname filter cannot be the authority (8.3 aliases) */
static void finding1(void)
{
    fresh("f1");boot();
    put("/WINDOWS/SYSTEM.CRG.0","hive slot");mkdirs("/Windows/Profiles/u000003e9");put("/WINDOWS/TEMP/N.DAT","n");
    put("/WINDOWS/WININIT.INI","[rename]\r\nNUL=C:\\WINDOWS\\SYSTEM~1.0\r\nC:\\WINDOWS\\PROFIL~1\\u000003e9\\X.DAT=C:\\WINDOWS\\TEMP\\N.DAT\r\n");
    CHECK(rw_allowed("/WINDOWS/SYSTEM~1.0",RW_DELETE));   /* the string list does not see the alias */
    (void)admit_as(1,2);
    stop_broker();boot();
    CHECK(holds("/WINDOWS/SYSTEM.CRG.0","hive slot"));             /* SYSTEM.CRG.0 through its alias */
    CHECK(!present("/Windows/Profiles/u000003e9/X.DAT"));         /* Bob's profile through PROFIL~1 */
#if ROUND4
    CHECK(logged("result=refused reason=access")&&check_calls>0);
#endif
    stop_broker();
}
/* 2 (P1): unadmitted HKLM inputs reach the approval notice */
static void finding2(void)
{
    fresh("f2");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    set_sz(machine_key("RunOnce"),"Svc","C:\\WINDOWS\\TEMP\\ONCE.EXE /svc");
    CHECK(!admit_as(3,2)&&word(out,3)==1);   /* Bob's restart: pending, no WININIT.INI */
    stop_broker();boot();
    CHECK(!request(4,RB_RESTART_STATUS,0,out,sizeof(out),&used));
    struct desk_restart_status st={.held=word(out,2),.inputs=word(out,4),.flags=word(out,5)};
    CHECK(st.inputs==1&&!st.held&&!(st.flags&2));
    CHECK(desk_restart_journal_notice(&st)==2);              /* Carol is asked */
    CHECK(!request(3,RB_RESTART_STATUS,0,out,sizeof(out),&used));
    struct desk_restart_status bob={.held=word(out,2),.inputs=word(out,4),.flags=word(out,5)};
    CHECK(desk_restart_journal_notice(&bob)==1);             /* Bob is told */
    stop_broker();
}
/* 3 (P1): HANDED until an authenticated, job-specific acknowledgement */
static void finding3(void)
{
    fresh("f3");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    set_sz(machine_key("RunOnce"),"Tool","C:\\WINDOWS\\TEMP\\ONCE.EXE /one");
    CHECK(!admit_as(1,2));stop_broker();boot();
    CHECK(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    CHECK(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==0);
    disconnect(1);   /* the desktop dies before the program finished */
    stop_broker();boot();
    CHECK(!request(1,RB_RESTART_STATUS,0,out,sizeof(out),&used));
    CHECK(word(out,3)==1);   /* uncertain: held for reconciliation, never recorded as done */
#if ROUND4
    set_sz(machine_key("RunOnce"),"Tool2","C:\\WINDOWS\\TEMP\\ONCE.EXE /two");
    CHECK(!admit_as(1,2));stop_broker();boot();
    CHECK(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==0);
    uint64_t id=rb_get64(out+24);
    CHECK(done(5,1,id,RJ_MACHINE,0)==-EINVAL);     /* another link of the same user */
    CHECK(done(4,1,id,RJ_MACHINE,0)==-EINVAL);     /* another user */
    CHECK(done(1,1,id+1,RJ_MACHINE,0)==-EINVAL);   /* another job */
    CHECK(done(1,1,id,RJ_PERSONAL,0)==-EINVAL);    /* another scope */
    CHECK(!request(1,RB_RESTART_UNCERTAIN,0,out,sizeof(out),&used)&&word(out,7)==1);   /* the live hand-off is not uncertain */
    CHECK(!done(1,1,id,RJ_MACHINE,0));
#if ROUND5
    CHECK(!done(1,1,id,RJ_MACHINE,0));             /* round 5 (D6): the committed answer repeated is idempotent */
    CHECK(done(1,2,id,RJ_MACHINE,5)==-EINVAL);     /* another answer is not */
#else
    CHECK(done(1,1,id,RJ_MACHINE,0)==-EINVAL);     /* once */
#endif
    CHECK(!request(1,RB_RESTART_STATUS,0,out,sizeof(out),&used)&&word(out,3)==1);
#endif
    stop_broker();
}
/* 4 (P1): the production resolver binds the image; it is handed separately; unresolved never runs */
static void finding4(void)
{
    fresh("f4");boot();
    put("/System/Win32/NOTEPAD.EXE","MZ launcher directory");put("/WINDOWS/NOTEPAD.EXE","MZ windows");
    set_sz(machine_key("RunOnce"),"A","NOTEPAD.EXE /x");set_sz(machine_key("RunOnce"),"B","MISSING.EXE /y");
    CHECK(!admit_as(1,2));stop_broker();boot();
    const uint8_t *j=machine_job("NOTEPAD.EXE /x");CHECK(j);
    printf("bound %s\n",rj_string(j,2));
    CHECK(!strcmp(rj_string(j,2),"/System/Win32/NOTEPAD.EXE"));   /* CreateProcess's order: the launcher's directory first */
    CHECK(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    CHECK(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==0&&!strcmp((char *)out+RB_RESTART_RECORD,"NOTEPAD.EXE /x"));
#if ROUND4
    CHECK(!strcmp(reply_image(out),"/System/Win32/NOTEPAD.EXE"));
    CHECK(!done(1,1,rb_get64(out+24),RJ_MACHINE,0));
    char exe[260];struct rw_fs fs={.read=a_read,.hash=a_hash,.kind=a_kind,.rename=a_rename,.unlink=a_unlink,.rmdir=a_rmdir,.sync=a_sync,.check=fake_check};
    CHECK(rw_resolve_image(&fs,"\"C:\\WINDOWS\\NOTEPAD.EXE\" /q","C:\\WINDOWS",exe,sizeof(exe))==1&&!strcmp(exe,"/WINDOWS/NOTEPAD.EXE"));
    mkdirs("/Program Files/App");put("/Program Files/App/Setup.exe","MZ");
    CHECK(rw_resolve_image(&fs,"C:\\Program Files\\App\\Setup.exe /r","C:\\WINDOWS",exe,sizeof(exe))==1&&
          !strcmp(exe,"/Program Files/App/Setup.exe"));   /* kernel32's word-by-word retry */
    CHECK(rw_resolve_image(&fs,"D:\\SETUP.EXE","C:\\WINDOWS",exe,sizeof(exe))==0);   /* removable media cannot be bound */
#endif
    CHECK(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used));
    CHECK(word(out,1)==1);   /* MISSING.EXE: never handed */
    stop_broker();
}
/* 5 (P1): stable object identities: replaced or new objects are not acted on
 * fx-instacc round 5 (D2): the pinned source and directory cannot be
 * replaced while their admission's boot runs (the kernel fences them); the
 * replacements happen in the next boot before the broker's boot step and
 * are recognized by the touched slots. */
#if ROUND5
static void replace_before_boot_step(void)
{
    CHECK(!user_drop("/WINDOWS/TEMP/S.DLL"));put("/WINDOWS/TEMP/S.DLL","same");   /* a replacement with identical bytes */
    char dir[512];path_of("/WINDOWS/OLDDIR",dir,sizeof(dir));CHECK(!user_rmdir("/WINDOWS/OLDDIR")&&!mkdir(dir,0700));   /* a replacement directory */
}
#endif
static void finding5(void)
{
    fresh("f5");boot();
    put("/WINDOWS/TEMP/N.DLL","new");put("/WINDOWS/TEMP/S.DLL","same");mkdirs("/WINDOWS/OLDDIR");
    put("/WINDOWS/WININIT.INI","[rename]\r\nC:\\WINDOWS\\TEMP\\T.DLL=C:\\WINDOWS\\TEMP\\N.DLL\r\n"
        "C:\\WINDOWS\\TEMP\\U.DLL=C:\\WINDOWS\\TEMP\\S.DLL\r\n[DIRNUL]\r\nC:\\WINDOWS\\OLDDIR=1\r\n");
    CHECK(!admit_as(1,2)&&word(out,1)==4);
    put("/WINDOWS/TEMP/T.DLL","user data");                            /* a target created after the admission */
#if ROUND5
    CHECK(user_drop("/WINDOWS/TEMP/S.DLL")==-EBUSY&&user_rmdir("/WINDOWS/OLDDIR")==-EBUSY);   /* fenced in this boot */
    stop_broker();start_broker();replace_before_boot_step();
    CHECK(!rw_boot(&engine,sid,42)&&engine.ready);
#else
    drop("/WINDOWS/TEMP/S.DLL");put("/WINDOWS/TEMP/S.DLL","same");      /* a replacement with identical bytes */
    char dir[512];path_of("/WINDOWS/OLDDIR",dir,sizeof(dir));CHECK(!rmdir(dir)&&!mkdir(dir,0700));   /* a replacement directory */
    stop_broker();boot();
#endif
    CHECK(holds("/WINDOWS/TEMP/T.DLL","user data")&&present("/WINDOWS/TEMP/N.DLL"));
    CHECK(!present("/WINDOWS/TEMP/U.DLL")&&present("/WINDOWS/TEMP/S.DLL"));
    CHECK(present("/WINDOWS/OLDDIR"));
#if ROUND4
    CHECK(logged("result=replaced"));
#endif
    stop_broker();
}
/* 6 (P1): no unlink before the move; dest=src never destroys the file */
static void finding6(void)
{
    fresh("f6");boot();
    mkdirs("/WINDOWS/LOCKED");put("/WINDOWS/LOCKED/S.DLL","source");put("/WINDOWS/TEMP/D.DLL","keep");put("/WINDOWS/TEMP/X.DLL","self");
    put("/WINDOWS/WININIT.INI","[rename]\r\nC:\\WINDOWS\\TEMP\\D.DLL=C:\\WINDOWS\\LOCKED\\S.DLL\r\nC:\\WINDOWS\\TEMP\\X.DLL=C:\\WINDOWS\\TEMP\\X.DLL\r\n");
    CHECK(!admit_as(1,2));
    char locked[512];path_of("/WINDOWS/LOCKED",locked,sizeof(locked));
    int refusing=geteuid()!=0;   /* the source's directory refuses the move (a read-only FAT source on CiukiOS) */
    CHECK(!chmod(locked,0555));
    stop_broker();boot();
    CHECK(!chmod(locked,0700));
    if(refusing)CHECK(holds("/WINDOWS/TEMP/D.DLL","keep"));
    else printf("note: running as root, the refused-move half is not observable\n");
    CHECK(holds("/WINDOWS/TEMP/X.DLL","self"));
    stop_broker();
}
/* 7 (P1): an unfinished consumption blocks the replay and is reported */
static void finding7(void)
{
    fresh("f7");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    set_sz(user_key(1,"RunOnce"),"P","C:\\WINDOWS\\TEMP\\ONCE.EXE /p");
    hive_write_fails=1;
    CHECK(!admit_as(1,2));
    crash_broker();boot();   /* the removal never reached the disk and cannot be committed now */
    int status=request(1,RB_RESTART_STATUS,0,out,sizeof(out),&used);
    printf("status=%d programs=%u\n",status,status?0:word(out,1)+(ROUND4?word(out,6):0));
    CHECK(status!=0);   /* the reconciliation error is reported, not "ready" */
#if ROUND4
    int next=request(1,RB_RESTART_NEXT,3,out,sizeof(out),&used);
#else
    CHECK(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    int next=request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used);
#endif
    CHECK(next!=0||word(out,1)!=0);   /* nothing handed while its removal is not durable */
    hive_write_fails=0;
#if ROUND4
    CHECK(!request(1,RB_RESTART_STATUS,0,out,sizeof(out),&used));
    CHECK(!request(1,RB_RESTART_NEXT,3,out,sizeof(out),&used)&&word(out,1)==0&&user_values(1,"RunOnce")==0);   /* once, after the removal */
#endif
    stop_broker();
}
/* 8 (P2): a service restart is not a machine restart */
static void finding8(void)
{
    fresh("f8");boot();put("/WINDOWS/TEMP/E.TMP","e");put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    put("/WINDOWS/WININIT.INI","[rename]\r\nNUL=C:\\WINDOWS\\TEMP\\E.TMP\r\n");
    CHECK(!admit_as(1,2));
    stop_broker();service_restart();          /* REGISTRY restarts, same boot */
    CHECK(present("/WINDOWS/TEMP/E.TMP"));
    stop_broker();boot();                     /* the machine restarts */
    CHECK(!present("/WINDOWS/TEMP/E.TMP"));
    /* program work approved by Carol runs at the next start, not when her desktop restarts */
    set_sz(machine_key("RunOnce"),"Later","C:\\WINDOWS\\TEMP\\ONCE.EXE /later");
    CHECK(!admit_as(1,2));stop_broker();
    accounts[0].admin=0;peers[0].groups[0]=545;peers[4].groups[0]=545;boot();
    CHECK(!request(4,RB_RESTART_APPROVE,0,out,sizeof(out),&used)&&word(out,1)==1);
    disconnect(4);   /* Carol's desktop restarts in the same session */
    CHECK(!request(4,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    CHECK(!request(4,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==1);
#if ROUND4
    stop_broker();boot();
    CHECK(!request(4,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==0);   /* the next start */
#endif
    accounts[0].admin=1;peers[0].groups[0]=544;peers[4].groups[0]=544;
    stop_broker();
}
/* 9 (P2): reconciliation is generation-aware */
static void finding9(void)
{
    fresh("f9");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    set_sz(machine_key("RunOnce"),"Dup","C:\\WINDOWS\\TEMP\\ONCE.EXE /dup");
    CHECK(!admit_as(1,2)&&values_of("RunOnce")==0);
    set_sz(machine_key("RunOnce"),"Dup","C:\\WINDOWS\\TEMP\\ONCE.EXE /dup");   /* written again: a new value */
    stop_broker();boot();
    CHECK(values_of("RunOnce")==1);
    stop_broker();
}
/* 10 (P2): a deleted initiator's program jobs are cancelled, never transferred */
static void finding10(void)
{
    fresh("f10");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    set_sz(machine_key("RunOnce"),"Del","C:\\WINDOWS\\TEMP\\ONCE.EXE /del");
    CHECK(!admit_as(1,2));stop_broker();
    accounts[0].deleted=1;boot();
    CHECK(logged("cancelled=1"));
    CHECK(!request(4,RB_RESTART_APPROVE,0,out,sizeof(out),&used)&&word(out,1)==0);
    accounts[0].deleted=0;stop_broker();
}
/* 11 (P2): an oversized command string is refused and kept */
static void finding11(void)
{
    fresh("f11");boot();
    set_value(machine_key("RunOnce"),"Big",1,"A",1500);
    CHECK(!admit_as(1,2));
    CHECK(values_of("RunOnce")==1&&word(out,4)>=1&&word(out,1)==0);
    stop_broker();
}
/* 12 (P2): more RunOnceEx sections than the bound refuse the admission */
static void finding12(void)
{
    fresh("f12");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    for(unsigned i=0;i<70;i++){char k[64];snprintf(k,sizeof(k),"RunOnceEx\\%04u",i);struct wr_key *key=machine_key(k);
        if(i>=60)set_sz(key,"Line","||C:\\WINDOWS\\TEMP\\ONCE.EXE /ex");}
    int r=admit_as(1,2);
    unsigned left=0;for(unsigned i=60;i<70;i++){char k[64];snprintf(k,sizeof(k),"RunOnceEx\\%04u",i);left+=values_of(k);}
    printf("admit=%d jobs=%u left=%u\n",r,rj_count(&engine.machine),left);
    CHECK(r!=0&&!rj_count(&engine.machine)&&left==10);
    stop_broker();
}
/* 13 (P2): HKCU RunOnce in its own phase, after Run/StartUp, asynchronous */
static unsigned started;static char started_command[2][256];
static uint32_t stub_call(void *c,unsigned op,unsigned action,uint32_t flags,struct w32r_reply *r,void *d,size_t cap);
static int stub_rpc(void *c,unsigned op,const void *in,size_t n,void *o,size_t cap,size_t *u)
{(void)c;return rb_exchange(&broker,slot_of(1),op,in,n,o,cap,u);}
static void stub_record(void *c,const char *line){(void)c;log_line(NULL,line);}
static const struct desk_restart_journal stub_journal={NULL,stub_rpc,stub_record};
static uint32_t stub_call(void *c,unsigned op,unsigned action,uint32_t flags,struct w32r_reply *r,void *d,size_t cap)
{
    (void)c;if(op==DESK_RESTART_JOURNAL)return desk_restart_journal_call(&stub_journal,action,flags,r,d,cap);
    if(op==W32R_SHUTDOWN&&action==W32R_SHUTDOWN_LIST){r->count=0;r->data_bytes=0;return 0;}
    if(op==W32R_ENDSESSION&&action==W32R_SESSION_STATUS){r->key=1;return 0;}
    return op==W32R_ENDSESSION||op==W32R_FLUSH?0:87;
}
static int forever(void *c,uint32_t pid){(void)c;(void)pid;return 1;}   /* the started program keeps running */
static int stub_kill(void *c,uint32_t pid){(void)c;(void)pid;return 0;}
static int stub_launch(void *c,const char *command){(void)c;if(started<2)snprintf(started_command[started],256,"%s",command);return (int)(100+started++);}
static void stub_notice(void *c,unsigned k,uint32_t p,uint32_t f){(void)c;(void)k;(void)p;(void)f;}
static void stub_event(void *c,const char *e,uint32_t n){(void)c;char l[160];snprintf(l,sizeof(l),"%s value=%u",e,n);log_line(NULL,l);}
static void finding13(void)
{
    fresh("f13");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    set_sz(machine_key("RunOnce"),"M","C:\\WINDOWS\\TEMP\\ONCE.EXE /m");set_sz(user_key(1,"RunOnce"),"U","C:\\WINDOWS\\TEMP\\ONCE.EXE /u");
    CHECK(!admit_as(1,2));stop_broker();boot();
    CHECK(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    CHECK(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==0&&!strcmp((char *)out+RB_RESTART_RECORD,"C:\\WINDOWS\\TEMP\\ONCE.EXE /m"));
#if ROUND4
    CHECK(!done(1,1,rb_get64(out+24),RJ_MACHINE,0));
#endif
    CHECK(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==1);   /* the machine phases hand no HKCU job */
#if ROUND4
    /* the desktop's personal phase after Run/StartUp: started, acknowledged, never waited for */
    const struct desk_restart_ops ops={NULL,stub_call,forever,stub_kill,stub_launch,stub_notice,stub_event};
    struct desk_restart s={0};s.secured=1;uint64_t now=1000;
    CHECK(!desk_restart_personal(&s,&ops,now));
    for(unsigned i=0;i<400&&s.stage;i++){now+=20;desk_restart_tick(&s,&ops,now);}
    CHECK(!s.stage&&started==1&&!strcmp(started_command[0],"C:\\WINDOWS\\TEMP\\ONCE.EXE /u"));
    CHECK(logged("[win32] restart personal complete value=0")&&logged("result=finished"));
#endif
    stop_broker();
}

int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    if(argc!=2||strlen(argv[1])>=sizeof(base)-40)return 2;
    snprintf(base,sizeof(base),"%s",argv[1]);
    static const struct { void (*fn)(void); const char *title; } cases[]={
        {finding1,"resolved-object authorization: 8.3 aliases of a hive slot and of another user's profile refused"},
        {finding2,"unadmitted HKLM inputs reach the notice: approval question for an administrator, information for a standard user"},
        {finding3,"HANDED until an authenticated job-specific acknowledgement; uncertain after a desktop crash"},
        {finding4,"the production resolver binds the image, handed separately; an unresolved command never runs"},
        {finding5,"stable identities: a new target, an identical-bytes replacement source and a replacement directory are not acted on"},
        {finding6,"atomic replacement: a refused move keeps the destination; dest=src keeps the file"},
        {finding7,"an unfinished consumption blocks the replay and its error is reported"},
        {finding8,"a REGISTRY or DESKTOP restart in the same boot is not the next start"},
        {finding9,"reconciliation is generation-aware: a value written again after a durable removal stays"},
        {finding10,"a deleted initiator's program jobs are cancelled, never re-queued by APPROVE"},
        {finding11,"an oversized command string is refused and kept"},
        {finding12,"more than 64 RunOnceEx sections refuse the whole admission"},
        {finding13,"HKCU RunOnce in its own asynchronous phase, not in the machine phases"},
    };
    unsigned passed=0,total=sizeof(cases)/sizeof(*cases);
    for(unsigned i=0;i<total;i++){
        fflush(stdout);pid_t pid=fork();
        if(!pid){cases[i].fn();for(unsigned k=0;k<PEERS;k++)if(refs[k]){printf("CHECK FAILED lease %u still retained\n",k+1);_exit(1);}exit(0);}   /* exit(): LeakSanitizer checks the case (round 7) */
        int status=0;waitpid(pid,&status,0);
        int ok=WIFEXITED(status)&&!WEXITSTATUS(status);passed+=(unsigned)ok;
        printf("CASE %u %s %s\n",i+1,ok?"PASS":"FAIL",cases[i].title);
    }
    printf("fx-instacc review findings: %u/%u PASS (%s sources)\n",passed,total,ROUND5?"round 5":ROUND4?"round 4":"round 3");
    return passed==total?0:1;
}
