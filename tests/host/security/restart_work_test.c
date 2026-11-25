#include "../boot_buffers_fixture.h"
/* fx-instacc round 2: the owned restart journals end to end on the
 * production REGISTRY broker (broker.c), journal library (restart.c,
 * restart_store.c, restart_posix.c), restart engine (restart_work.c), the
 * w32srv hive code and, in "session" mode, the production desktop driver
 * (apps/desktop/win32_restart.c). A temporary directory stands for C:; the
 * kernel boundary (peer identities, accounts, the kernel's path check) is a
 * fake: tests/host/security/restart_fixture.inc.
 * Modes: engine (H07 restart cases), session (acc-installer-restart 1eeb69bb)
 * and uncertain (fx-instacc round 3: reconciliation of uncertain hand-offs).
 * fx-instacc round 4: personal jobs run in their own phase (NEXT 3), every
 * hand-off is acknowledged (RB_RESTART_DONE), machine work waits for the
 * next boot (a broker start = a machine restart here, service_restart keeps
 * the boot), and the round 2 review findings have their own test
 * (restart_review4_test.c).
 * SPDX-License-Identifier: MIT */
#include "restart_fixture.inc"

/* ---- engine cases --------------------------------------------------------------- */
static void policy_cases(void)
{
    char out[300];
    assert(!rw_native("C:\\WINDOWS\\TEMP\\A.DAT",out,sizeof(out))&&!strcmp(out,"/WINDOWS/TEMP/A.DAT"));
    assert(!rw_native("WININIT.TMP",out,sizeof(out))&&!strcmp(out,"/WINDOWS/WININIT.TMP"));
    assert(rw_native("D:\\X",out,sizeof(out))==15&&rw_native("C:X",out,sizeof(out))==123&&rw_native("\\\\SRV\\S",out,sizeof(out))==123);
    assert(rw_native("C:\\A\\..\\SYSTEM",out,sizeof(out))==123&&rw_native("C:\\*.DLL",out,sizeof(out))==123);
    assert(rw_allowed("/WINDOWS/SYSTEM/MFC42.DLL",RW_RENAME)&&rw_allowed("/Program Files/App/x.dll",RW_DELETE));
    assert(rw_allowed("/PROGRA~1/APP/X.DLL",RW_RENAME)&&rw_allowed("/Documents/x.txt",RW_DELETE));
    static const char *const refused[]={"/System/Security/Registry/Machine/SYSTEM.CRG.0","/SYSTEM/VMM.ELF","/CiukiOS/System/Services/registry",
        "/ciukios/Users/alice/x","/Windows/Profiles/bob/NTUSER.DAT","/WINDOWS/SYSTEM.CRG.1","/WINDOWS/USER.CRG","/WINDOWS/CIUKIRST.LOG",
        "/WINDOWS/WININIT.INI","/Programs/setup/x","/BOOT.CFG","/CIUKILDR/x","/RECYCLER/u000003e8/x","/dev/hda","/WINDOWS/TEMP/NUL",
        "/WINDOWS/TEMP/com1.txt","/Program Files/x/LOADED.CRG.0"};
    for(unsigned i=0;i<sizeof(refused)/sizeof(*refused);i++){if(rw_allowed(refused[i],RW_RENAME)){printf("allowed %s\n",refused[i]);assert(0);}}
    assert(rw_allowed("/WINDOWS/WININIT.INI",RW_RETIRE)&&rw_allowed("/WINDOWS/WININIT.BAK",RW_RETIRE));
    assert(!rw_allowed("/Windows/Start Menu/Programs/StartUp",RW_RMDIR)&&!rw_allowed("/Program Files",RW_RMDIR));
    assert(rw_allowed("/WINDOWS/Desktop/Online Services",RW_RMDIR));
    puts("PASS policy: C: only, canonical, sealed/secret/profile/device paths refused, fixed shell folders kept (security_policy.c)");
}
static void admission_cases(void)
{
    setup_tree();start_broker();uint8_t out[RB_RESTART_RECORD+1100];size_t used=0;
    /* before the boot step: EAGAIN, never a fallback */
    assert(request(1,RB_RESTART_STATUS,0,out,sizeof(out),&used)==-EAGAIN);
    assert(!rw_boot(&engine,sid,42)&&engine.ready);   /* an empty journal needs no account lookup */
    shellaudit();
    set_sz(user_key(1,"RunOnce"),"Personal","C:\\WINDOWS\\TEMP\\ONCE.EXE /user");
    /* w32srv (role 7) and programs cannot touch the journals (A1-8) */
    assert(request(2,RB_RESTART_ADMIT,2,out,sizeof(out),&used)==-EPERM);
    assert(request(2,RB_RESTART_NEXT,1,out,sizeof(out),&used)==-EPERM);
    /* Bob (standard user) restarts: no machine admission, the inputs stay pending */
    assert(!request(3,RB_RESTART_ADMIT,2,out,sizeof(out),&used));
    assert(word(out,1)==0&&word(out,3)==4&&!(word(out,5)&1));   /* WININIT.INI + 3 queue values */
    assert(present("/WINDOWS/WININIT.INI")&&values_of("RunOnce")==1);
    assert(!present("/System/Security/Restart/machine.v2"));
    assert(!request(3,RB_RESTART_STATUS,0,out,sizeof(out),&used)&&word(out,4)==4&&(word(out,5)&2)&&!(word(out,5)&1));
    struct desk_restart_status st={.held=word(out,2),.inputs=word(out,4),.flags=word(out,5)};
    assert(desk_restart_journal_notice(&st)==1);   /* information for a standard user */
    assert(request(3,RB_RESTART_APPROVE,0,out,sizeof(out),&used)==-EPERM);
    puts("PASS standard user's restart: machine work not admitted (left pending), w32srv refused, notice 1, APPROVE refused");
    /* Alice (administrator) restarts: everything enters the journals and leaves the hive */
    assert(!request(1,RB_RESTART_ADMIT,2,out,sizeof(out),&used));
    printf("admit machine=%u personal=%u pending=%u refused=%u flags=%u\n",word(out,1),word(out,2),word(out,3),word(out,4),word(out,5));
    assert(word(out,1)==6&&word(out,2)==1&&word(out,3)==0&&word(out,4)==0&&(word(out,5)&1));
    assert(values_of("RunOnce")==0&&values_of("RunOnceEx\\0001")==0&&present("/System/Security/Restart/machine.v2"));
    assert(present("/Windows/Profiles/u000003e8/Settings/Restart/personal.v2"));
    assert(present("/WINDOWS/WININIT.INI")&&present("/WINDOWS/TEMP/NEW.TMP"));   /* file work waits for the boot */
    /* a second request of the same restart admits nothing twice */
    assert(!request(1,RB_RESTART_ADMIT,2,out,sizeof(out),&used)&&word(out,1)==0&&word(out,2)==0);
    /* program jobs wait for the restart's file work (a desktop restarted in this boot hands none) */
    assert(!request(1,RB_RESTART_STATUS,0,out,sizeof(out),&used)&&word(out,1)==0&&word(out,2)==0&&!(word(out,5)&2));
    assert(word(out,6)==0);   /* round 4: her HKCU RunOnce waits for another logon session (finding 8) */
    assert(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    assert(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==1&&word(out,3)==0);
    assert(!request(1,RB_RESTART_NEXT,3,out,sizeof(out),&used)&&word(out,1)==1);
    stop_broker();
    puts("PASS administrator's restart: 2 WININIT lines + retirement + RunOnce + 2 RunOnceEx values (machine.v2), HKCU RunOnce (personal.v2), values moved");
}
static void boot_and_replay_cases(void)
{
    uint8_t out[RB_RESTART_RECORD+1100];size_t used=0;
    /* ACCOUNTS not answering yet: the boot step revalidates nothing, applies nothing, and is retried */
    start_broker();account_failures=1;assert(rw_boot(&engine,sid,42)==-EIO&&!engine.ready&&present("/WINDOWS/WININIT.INI"));
    assert(request(1,RB_RESTART_STATUS,0,out,sizeof(out),&used)==-EAGAIN);
    assert(!rw_boot(&engine,sid,42)&&engine.ready);
    /* round 5 (D11): the machine journal also indexes Alice's personal journal */
    assert(logged(ROUND5?"[registry] restart boot jobs=7 applied=3 held=0 cancelled=0":"[registry] restart boot jobs=6 applied=3 held=0 cancelled=0"));
    assert(!present("/WINDOWS/WININIT.INI")&&present("/WINDOWS/WININIT.BAK")&&!present("/WINDOWS/TEMP/OLD.TMP")&&
           !present("/WINDOWS/TEMP/NEW.TMP")&&holds("/WINDOWS/TEMP/FINAL.DAT","new"));
    puts("PASS boot step: WININIT [rename] applied by the broker before any session (FINAL.DAT, WININIT.BAK)");
    /* Bob logs on first: none of Alice's work, nothing under his credential */
    assert(!request(3,RB_RESTART_STATUS,0,out,sizeof(out),&used)&&word(out,1)==0&&word(out,2)==0);
    assert(!request(3,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    assert(!request(3,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==1&&word(out,3)==0);
    puts("PASS Bob logs on first: zero of Alice's jobs handed to him");
    /* Alice's next session: synchronous order RunOnce, RunOnceEx (the dll entry consumed); round 4:
     * HKCU RunOnce in its own phase (NEXT 3) after Run/StartUp; each hand-off acknowledged */
    assert(!request(1,RB_RESTART_STATUS,0,out,sizeof(out),&used)&&word(out,1)==3&&word(out,6)==1);
    assert(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    const char *expect[]={"C:\\WINDOWS\\TEMP\\ONCE.EXE","C:\\WINDOWS\\TEMP\\EX.EXE /S","C:\\WINDOWS\\TEMP\\ONCE.EXE /user"};
    const char *image[]={"C:\\WINDOWS\\TEMP\\ONCE.EXE","C:\\WINDOWS\\TEMP\\EX.EXE","C:\\WINDOWS\\TEMP\\ONCE.EXE"};
    const unsigned queue[]={1,3,2},handed[]={1,2,4},action[]={1,1,3};   /* Line1 (EX.EXE) then Line2 (dll entry, consumed: 3) */
    for(unsigned i=0;i<3;i++){
        assert(!request(1,RB_RESTART_NEXT,action[i],out,sizeof(out),&used));
        printf("NEXT state=%u queue=%u handed=%u command=%s image=%s\n",word(out,1),word(out,2),word(out,3),(char *)out+RB_RESTART_RECORD,reply_image(out));
        assert(word(out,1)==0&&word(out,2)==queue[i]&&word(out,3)==handed[i]&&!strcmp((char *)out+RB_RESTART_RECORD,expect[i]));
        assert(!strcmp(reply_image(out),image[i]));
        uint64_t id=rb_get64(out+24);
        assert(request(1,RB_RESTART_NEXT,action[i],out,sizeof(out),&used)==-EBUSY);   /* acknowledged first */
        assert(!done(1,1,id,queue[i]==2?RJ_PERSONAL:RJ_MACHINE,0));
        if(i==1){assert(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==1&&word(out,3)==3);}
    }
    assert(!request(1,RB_RESTART_NEXT,3,out,sizeof(out),&used)&&word(out,1)==1&&word(out,3)==4);
    assert(!request(1,RB_RESTART_NEXT,2,out,sizeof(out),&used)&&word(out,1)==1&&word(out,3)==4);
    assert(!request(1,RB_RESTART_STATUS,0,out,sizeof(out),&used)&&word(out,1)==0&&word(out,3)==0&&word(out,6)==0);
    stop_broker();
    puts("PASS Alice's next session: ONCE.EXE, EX.EXE /S (machine phases), then HKCU RunOnce (personal phase), each with its bound image, acknowledged once, dll|function consumed (handed=4)");
}
/* fx-instacc round 9: WININIT work on entries of /WINDOWS itself. /WINDOWS is a policy anchor: the
 * kernel refuses REMOVE and RENAME of the directory to every account, while an administrator may still
 * remove or rename its entries (REMOVE/RENAME on the entry, ADD on the directory: posixpath.c
 * remove_as_checked, rename_authorize). On 1f26524ed the broker asked REMOVE on the directory for a
 * produced source (line 4 below refused at admission) and for every source at the boot step (line 2 and
 * the retirement of WININIT.INI cancelled with -13, as acc-installer-restart 76379d87's line 4). */
static void anchor_cases(void)
{
    boot();uint8_t out[RB_RESTART_RECORD+1100];size_t used=0;
    put("/WINDOWS/WININIT.INI","[rename]\r\nNUL=C:\\WINDOWS\\OLD.DLL\r\nC:\\WINDOWS\\A.TMP=C:\\WINDOWS\\TEMP\\X.TMP\r\n"
        "C:\\WINDOWS\\B.DAT=C:\\WINDOWS\\A.TMP\r\n");
    put("/WINDOWS/OLD.DLL","old");put("/WINDOWS/TEMP/X.TMP","x");
    log_reset();
    assert(!request(1,RB_RESTART_ADMIT,2,out,sizeof(out),&used));
    printf("admit machine=%u refused=%u\n",word(out,1),word(out,4));
    assert(word(out,1)==4&&word(out,4)==0&&!logged("result=refused"));   /* 3 lines + the retirement */
    stop_broker();log_reset();boot();
    assert(logged("[registry] restart wininit line=2 op=delete\n")&&logged("[registry] restart wininit line=3 op=rename\n")&&
           logged("[registry] restart wininit line=4 op=rename\n")&&logged("[registry] restart wininit line=5 op=retire\n"));
    assert(!logged("restart wininit line=2 result=")&&!logged("restart wininit line=4 result=")&&!logged("restart wininit line=5 result="));
    assert(!present("/WINDOWS/OLD.DLL")&&!present("/WINDOWS/A.TMP")&&!present("/WINDOWS/TEMP/X.TMP")&&holds("/WINDOWS/B.DAT","x"));
    assert(!present("/WINDOWS/WININIT.INI")&&present("/WINDOWS/WININIT.BAK"));
#if ROUND4
    /* the fake kernel still refuses the anchor itself to an administrator (the policy the broker relies on) */
    struct rb_identity alice={0};int enabled=0;assert(!account(NULL,1000,&alice,&enabled)&&enabled);
    struct rw_check c;
    assert(!fake_check(NULL,"/WINDOWS",&alice,RW_ACCESS_REMOVE,0,0,&c)&&c.result==-EACCES);
    assert(!fake_check(NULL,"/WINDOWS/WININIT.BAK",&alice,RW_ACCESS_RENAME,RW_ACCESS_ADD,0,&c)&&!c.result);
#endif
    stop_broker();
    puts("PASS anchored directory: entries of /WINDOWS deleted, renamed (a produced source too) and WININIT.INI retired; /WINDOWS itself stays unremovable (acc-installer-restart 76379d87 line 4)");
}
static void replacement_cases(void)
{
    /* a WININIT source rewritten after the admission, and an executable replaced before its replay */
    boot();uint8_t out[RB_RESTART_RECORD+1100];size_t used=0;
    put("/WINDOWS/WININIT.INI","[rename]\r\nC:\\WINDOWS\\TEMP\\A.DLL=C:\\WINDOWS\\TEMP\\A.NEW\r\nC:\\WINDOWS\\TEMP\\B.DLL=C:\\WINDOWS\\TEMP\\A.DLL\r\n"
        "C:\\SYSTEM\\SECURITY\\X=C:\\WINDOWS\\TEMP\\A.NEW\r\nNUL=C:\\WINDOWS\\TEMP\\GONE.TMP\r\n");
    put("/WINDOWS/TEMP/A.NEW","fresh");put("/WINDOWS/TEMP/A.DLL","stale");
    put("/WINDOWS/TEMP/TOOL.EXE","MZ tool");set_sz(machine_key("RunOnce"),"Tool","\"C:\\WINDOWS\\TEMP\\TOOL.EXE\" /q");
    assert(!request(1,RB_RESTART_ADMIT,2,out,sizeof(out),&used));
    printf("admit machine=%u refused=%u\n",word(out,1),word(out,4));
    assert(word(out,1)==4&&word(out,4)==2);   /* 2 lines (the chain), retirement, TOOL; refused: /SYSTEM target, missing source */
    put("/WINDOWS/TEMP/TOOL.EXE","MZ replaced");
    stop_broker();boot();
    /* the chain: A.NEW -> A.DLL, then that content -> B.DLL (bound to "fresh", not "stale") */
    assert(holds("/WINDOWS/TEMP/B.DLL","fresh")&&!present("/WINDOWS/TEMP/A.DLL")&&!present("/WINDOWS/TEMP/A.NEW"));
    assert(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    assert(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==1);   /* TOOL.EXE replaced: cancelled, never handed */
    assert(logged("[registry] restart program result=replaced"));
    stop_broker();
    /* crash after the APPLY_REQUIRED seal and the rename, before APPLIED: recognized as done, not repeated */
    boot();put("/WINDOWS/WININIT.INI","[rename]\r\nC:\\WINDOWS\\TEMP\\C.DLL=C:\\WINDOWS\\TEMP\\C.NEW\r\n");put("/WINDOWS/TEMP/C.NEW","c");
    assert(!request(1,RB_RESTART_ADMIT,2,out,sizeof(out),&used)&&word(out,1)==2);
    stop_broker();
    assert(set_state("/System/Security/Restart",RJ_MACHINE,0,RJ_FILE,RW_RENAME,RJ_PREPARED,RJ_APPLY_REQUIRED)==1);
    char a[512],b[512];path_of("/WINDOWS/TEMP/C.NEW",a,sizeof(a));path_of("/WINDOWS/TEMP/C.DLL",b,sizeof(b));assert(!rename(a,b));
    log_used=0;log_text[0]=0;boot();
    assert(logged("op=rename result=done")&&holds("/WINDOWS/TEMP/C.DLL","c")&&present("/WINDOWS/WININIT.BAK"));
    /* a source replaced after the admission is never moved */
    put("/WINDOWS/WININIT.INI","[rename]\r\nC:\\WINDOWS\\TEMP\\D.DLL=C:\\WINDOWS\\TEMP\\D.NEW\r\n");put("/WINDOWS/TEMP/D.NEW","d");
    assert(!request(1,RB_RESTART_ADMIT,2,out,sizeof(out),&used)&&word(out,1)==2);
    put("/WINDOWS/TEMP/D.NEW","evil");stop_broker();log_used=0;log_text[0]=0;boot();
    assert(logged("op=rename result=replaced")&&!present("/WINDOWS/TEMP/D.DLL")&&holds("/WINDOWS/TEMP/D.NEW","evil"));
    stop_broker();
    puts("PASS replacement and crash: chained lines bound to content, refused targets, replaced source/executable cancelled, applied rename recognized");
}
static void demotion_cases(void)
{
    /* Alice's admitted work, then Alice is demoted: held at boot; Carol approves; applied at the next boot under Carol */
    boot();uint8_t out[RB_RESTART_RECORD+1100];size_t used=0;
    put("/WINDOWS/WININIT.INI","[rename]\r\nC:\\WINDOWS\\TEMP\\E.DLL=C:\\WINDOWS\\TEMP\\E.NEW\r\n");put("/WINDOWS/TEMP/E.NEW","e");
    set_sz(machine_key("RunOnce"),"Later","C:\\WINDOWS\\TEMP\\ONCE.EXE /later");
    assert(!request(1,RB_RESTART_ADMIT,2,out,sizeof(out),&used)&&word(out,1)==3);
    stop_broker();accounts[0].admin=0;peers[0].groups[0]=545;peers[1].groups[0]=545;log_used=0;log_text[0]=0;boot();
    assert(logged("held=2")&&present("/WINDOWS/WININIT.INI")&&!present("/WINDOWS/TEMP/E.DLL"));
    assert(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    assert(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==1);   /* demoted: nothing handed */
    assert(!request(4,RB_RESTART_STATUS,0,out,sizeof(out),&used)&&word(out,2)==3&&(word(out,5)&1));
    struct desk_restart_status st={.held=word(out,2),.inputs=word(out,4),.flags=word(out,5)};
    assert(desk_restart_journal_notice(&st)==2);   /* the administrator's approval question */
    assert(!request(4,RB_RESTART_APPROVE,0,out,sizeof(out),&used)&&word(out,1)==3);
    stop_broker();log_used=0;log_text[0]=0;boot();
    assert(holds("/WINDOWS/TEMP/E.DLL","e")&&present("/WINDOWS/WININIT.BAK"));
    assert(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    assert(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==1);   /* not Alice's any more */
    assert(!request(4,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    assert(!next_ack(4,1,out,sizeof(out),&used)&&word(out,1)==0&&
           !strcmp((char *)out+RB_RESTART_RECORD,"C:\\WINDOWS\\TEMP\\ONCE.EXE /later"));
    stop_broker();accounts[0].admin=1;peers[0].groups[0]=544;peers[1].groups[0]=544;
    /* Bob's pending inputs approved explicitly by Carol (not by her logon) */
    boot();put("/WINDOWS/WININIT.INI","[rename]\r\nNUL=C:\\WINDOWS\\TEMP\\F.TMP\r\n");put("/WINDOWS/TEMP/F.TMP","f");
    assert(!request(3,RB_RESTART_ADMIT,2,out,sizeof(out),&used)&&word(out,1)==0&&word(out,3)==1);
    stop_broker();boot();assert(present("/WINDOWS/TEMP/F.TMP")&&present("/WINDOWS/WININIT.INI"));
    assert(!request(4,RB_RESTART_STATUS,0,out,sizeof(out),&used)&&(word(out,5)&2));
    assert(!request(4,RB_RESTART_APPROVE,0,out,sizeof(out),&used)&&word(out,2)==2);
    stop_broker();boot();assert(!present("/WINDOWS/TEMP/F.TMP")&&!present("/WINDOWS/WININIT.INI"));
    /* a deleted initiator's jobs are cancelled with evidence kept */
    put("/WINDOWS/WININIT.INI","[rename]\r\nNUL=C:\\WINDOWS\\TEMP\\G.TMP\r\n");put("/WINDOWS/TEMP/G.TMP","g");
    assert(!request(1,RB_RESTART_ADMIT,2,out,sizeof(out),&used)&&word(out,1)==2);
    stop_broker();accounts[0].deleted=1;log_used=0;log_text[0]=0;boot();
    assert(logged("cancelled=2")&&present("/WINDOWS/TEMP/G.TMP"));
    char leftover[512];path_of("/WINDOWS/WININIT.INI",leftover,sizeof(leftover));assert(!unlink(leftover));   /* unowned input again */
    stop_broker();accounts[0].deleted=0;
    puts("PASS demotion/deletion: held work never runs under the demoted user, Carol's explicit APPROVE re-queues it (rj_reapprove), a deleted initiator's jobs are cancelled");
}
static void bound_cases(void)
{
    /* a cut admission (values back in the hive), a malformed journal and the 64-job bound */
    boot();uint8_t out[RB_RESTART_RECORD+1100];size_t used=0;
    set_sz(machine_key("RunOnce"),"Cut","C:\\WINDOWS\\TEMP\\ONCE.EXE /cut");
    hive_write_fails=1;   /* round 4: the admission's commit is lost, then the machine stops */
    assert(!request(1,RB_RESTART_ADMIT,2,out,sizeof(out),&used)&&word(out,1)==1);
    crash_broker();hive_write_fails=0;log_used=0;log_text[0]=0;boot();
    /* round 5 (D3): one value removed with its consumption receipt */
    assert(logged(ROUND5?"[registry] restart reconcile jobs=1 stale-receipts=0 error=0":"[registry] restart reconcile values=1 jobs=1 error=0")&&
           values_of("RunOnce")==0);
    /* finished work has left the bound at each boot step (only the pending job and cancelled evidence remain) */
    unsigned pending=0,cancelled=0;
    for(unsigned i=0;i<rj_count(&engine.machine);i++){unsigned st=rb_get32(rj_job(&engine.machine,i)+RJ_JOB_STATE);
        assert(st!=RJ_COMPLETE);if(st==RJ_CANCELLED)cancelled++;else pending++;}
    printf("machine.v2 records=%u pending=%u cancelled=%u\n",rj_count(&engine.machine),pending,cancelled);
    assert(pending==1&&rj_count(&engine.machine)<=8);
    assert(!request(1,RB_RESTART_NEXT,0,out,sizeof(out),&used));
    assert(!next_ack(1,1,out,sizeof(out),&used)&&word(out,1)==0);
    assert(!request(1,RB_RESTART_NEXT,1,out,sizeof(out),&used)&&word(out,1)==1);   /* once */
    stop_broker();
    /* overflow is refused before persistence; the inputs stay */
    char *big=malloc(70*80+16);assert(big);size_t at=(size_t)sprintf(big,"[rename]\r\n");
    for(unsigned i=0;i<70;i++){char name[64];snprintf(name,sizeof(name),"/WINDOWS/TEMP/O%u.TMP",i);put(name,"o");
        at+=(size_t)sprintf(big+at,"NUL=C:\\WINDOWS\\TEMP\\O%u.TMP\r\n",i);}
    put("/WINDOWS/WININIT.INI",big);free(big);
    boot();assert(request(1,RB_RESTART_ADMIT,2,out,sizeof(out),&used)==-ENOSPC&&present("/WINDOWS/WININIT.INI"));
    assert(logged("result=overflow"));
    char p[512];path_of("/WINDOWS/WININIT.INI",p,sizeof(p));assert(!unlink(p));
    stop_broker();
    /* a malformed machine.v2 closes the queue: no boot step, no fallback */
    path_of("/System/Security/Restart/machine.v2",p,sizeof(p));int fd=open(p,O_RDWR);assert(fd>=0);
    uint8_t byte=0;assert(pread(fd,&byte,1,200)==1);byte^=1;assert(pwrite(fd,&byte,1,200)==1);close(fd);
    start_broker();assert(rw_boot(&engine,sid,42)==-EIO&&!engine.ready);
    assert(request(1,RB_RESTART_STATUS,0,out,sizeof(out),&used)==-EAGAIN);
    stop_broker();
    puts("PASS bounds: cut admission reconciled before any session, 64-job overflow refused before persistence, malformed machine.v2 closes the queue");
}

/* ---- session mode: the production desktop driver on the journals ------------------ */
static unsigned launches;static char launched[4][256];
static uint32_t fake_w32srv(void *ctx,unsigned op,unsigned action,uint32_t flags,struct w32r_reply *r,void *data,size_t cap);
static unsigned desk_lease=1;
static int journal_rpc(void *ctx,unsigned op,const void *in,size_t n,void *out,size_t cap,size_t *used)
{(void)ctx;return rb_exchange(&broker,slot_of(desk_lease),op,in,n,out,cap,used);}
static void journal_record(void *ctx,const char *line){(void)ctx;printf("[user 7] %s\n",line);log_line(NULL,line);}
static const struct desk_restart_journal journal={NULL,journal_rpc,journal_record};
static uint32_t fake_w32srv(void *ctx,unsigned op,unsigned action,uint32_t flags,struct w32r_reply *r,void *data,size_t cap)
{
    (void)ctx;
    if(op==DESK_RESTART_JOURNAL)return desk_restart_journal_call(&journal,action,flags,r,data,cap);
    /* the session's w32srv: no Win32 program is running at logon; its v1 pass is off (sec-k06) */
    if(op==W32R_SHUTDOWN&&action==W32R_SHUTDOWN_LIST){r->count=0;r->data_bytes=0;return 0;}
    if(op==W32R_ENDSESSION&&action==W32R_SESSION_STATUS){r->key=1;return 0;}
    if(op==W32R_ENDSESSION||op==W32R_FLUSH)return 0;
    if(op==W32R_SHUTDOWN)return 120;
    return 87;
}
static int dead(void *o,uint32_t pid){(void)o;(void)pid;return 0;}
static int kill_pid(void *o,uint32_t pid){(void)o;(void)pid;return 0;}
static int launch(void *o,const char *command){(void)o;assert(launches<4);snprintf(launched[launches],256,"%s",command);printf("[win32] start pid=%u exe=%s\n",80+launches,command);return (int)(80+launches++);}
/* fx-instacc round 9: the journal hand-off's bound image (win32_native.c restart_launch_image, the
 * lpApplicationName runonce.exe passes; tests/host/win32/kernel_core_test.c starts it through the syscall) */
static char launched_image[4][256];
static int launch_bound(void *o,const char *image,const char *command)
{assert(launches<4);snprintf(launched_image[launches],256,"%s",image);return launch(o,command);}
static unsigned notices[8],notice_count;
static void notice(void *o,unsigned kind,uint32_t pid,uint32_t flags){(void)o;(void)pid;(void)flags;if(notice_count<8)notices[notice_count++]=kind;}
static void record(void *o,const char *event,uint32_t n){(void)o;char line[160];snprintf(line,sizeof(line),"%s value=%u",event,n);printf("[console] %s\n",line);log_line(NULL,line);}
static void session_cases(void)
{
    setup_tree();boot();shellaudit();
    const struct desk_restart_ops ops={NULL,fake_w32srv,dead,kill_pid,launch,notice,record};
    struct desk_restart_journal j=journal;struct desk_restart_admission a;
    /* boot 1: Alice's Start > Restart: the power sequence's admission (desktop.c power_request) */
    assert(!desk_restart_journal_admit(&j,2,&a)&&a.machine==6&&!a.pending);
    stop_broker();
    /* boot 2: the boot step, then the logon's boot check (win32_native.c journal_boot_check) */
    log_used=0;log_text[0]=0;boot();
    struct desk_restart_status st;assert(!desk_restart_journal_status(&j,&st)&&st.programs==3&&!desk_restart_journal_notice(&st));
    struct w32r_reply poll={.version=1};poll.disposition=st.programs?1:0;
    /* fx-instacc round 9: the evidence sequence of 76379d87's boot step: lines 2 and 3, then line 4 (the
     * retirement of WININIT.INI as WININIT.BAK, refused there with error -13: REMOVE asked on /WINDOWS, a
     * policy anchor) and the totals (there: applied=2 cancelled=1) */
    assert(logged("[registry] restart wininit line=2 op=delete\n")&&logged("[registry] restart wininit line=3 op=rename\n"));
    assert(logged("[registry] restart wininit line=4 op=retire\n")&&!logged("restart wininit line=4 result="));
    assert(logged(" applied=3 held=0 cancelled=0 failed=0 deferred=0 programs=3 "));
    struct desk_restart s={0};s.secured=1;s.launch_image=launch_bound;uint64_t now=1000;desk_restart_idle_result(&s,&ops,&poll,now);
    assert(s.boot_checked&&s.stage==1&&s.flags==2&&s.replay);
    for(unsigned i=0;i<4000&&s.stage;i++){now+=20;desk_restart_tick(&s,&ops,now);}
    assert(!s.stage&&!s.error);
    assert(launches==2&&!strcmp(launched[0],"C:\\WINDOWS\\TEMP\\ONCE.EXE")&&!strcmp(launched[1],"C:\\WINDOWS\\TEMP\\EX.EXE /S"));
    /* the job 76379d87 handed (job 4: RunOnce "Cleanup"): command and bound image, as runonce.exe gets them */
    assert(!strcmp(launched_image[0],"C:\\WINDOWS\\TEMP\\ONCE.EXE")&&!strcmp(launched_image[1],"C:\\WINDOWS\\TEMP\\EX.EXE"));
    assert(logged("[win32] restart begin flags=2\n")&&logged("[win32] restart complete handed=3\n")&&logged("[win32] restart complete value=0"));
    assert(!logged("restart begin result=")&&!logged("restart end result="));
    assert(!present("/WINDOWS/WININIT.INI")&&present("/WINDOWS/WININIT.BAK")&&holds("/WINDOWS/TEMP/FINAL.DAT","new")&&
           !present("/WINDOWS/TEMP/OLD.TMP")&&!present("/WINDOWS/TEMP/NEW.TMP"));
    puts("PASS secured restart processed: boot step applies WININIT, logon replay prints \"[win32] restart begin flags=2\", ONCE.EXE then EX.EXE, \"restart complete handed=3\" (acc-installer-restart 1eeb69bb)");
    /* the same session's next logon: nothing left, no replay */
    assert(!desk_restart_journal_status(&j,&st)&&!st.programs);
    stop_broker();
    /* a standard user's restart leaves the machine work pending; his next logon gets the notice, no replay */
    boot();launches=0;
    put("/WINDOWS/WININIT.INI","[rename]\r\nNUL=C:\\WINDOWS\\TEMP\\FINAL.DAT\r\n");set_sz(machine_key("RunOnce"),"Again","C:\\WINDOWS\\TEMP\\ONCE.EXE");
    desk_lease=3;assert(!desk_restart_journal_admit(&j,2,&a)&&!a.machine&&a.pending==2);
    stop_broker();boot();
    assert(!desk_restart_journal_status(&j,&st)&&!st.programs&&desk_restart_journal_notice(&st)==1);
    struct desk_restart b={0};b.secured=1;poll.disposition=0;desk_restart_idle_result(&b,&ops,&poll,now);assert(b.boot_checked&&!b.stage&&!launches);
    assert(present("/WINDOWS/WININIT.INI")&&present("/WINDOWS/TEMP/FINAL.DAT")&&values_of("RunOnce")==1);
    /* an administrator's logon asks for approval (notice 2) */
    desk_lease=4;assert(!desk_restart_journal_status(&j,&st)&&desk_restart_journal_notice(&st)==2);
    stop_broker();
    puts("PASS standard user's restart: machine work left pending (WININIT.INI, RunOnce), notice for him, approval question for an administrator");
    /* an accepted EWX_REBOOT in a logon session is a real restart (notice 5), not the virtual one */
    boot();desk_lease=1;notice_count=0;struct desk_restart e={0};e.secured=1;
    assert(!desk_restart_begin(&e,&ops,42,2,now));
    for(unsigned i=0;i<1000&&e.stage;i++){now+=20;desk_restart_tick(&e,&ops,now);}
    assert(!e.stage&&notice_count>=2&&notices[notice_count-2]==3&&notices[notice_count-1]==5&&!launches);
    stop_broker();
    puts("PASS EWX_REBOOT in a logon session: programs closed, then the real restart path (notice 5)");
}
/* ---- uncertain mode: fx-instacc round 3 (lead decision 4) ------------------------- */
/* Crash evidence: a program record rewritten as HANDED (the state a crash
 * between the HANDED seal and the COMPLETE seal leaves), through the
 * production store (generation and checksum renewed). */
static unsigned make_handed(const char *dir_native,unsigned scope,uint32_t uid,unsigned from,unsigned mask,const char *command)
{
    char dir[512];path_of(dir_native,dir,sizeof(dir));
    struct rj_posix px;struct rj_io io;assert(!rj_posix_io(&px,dir,&io));
    struct rj_store st;assert(!rj_store_init(&st,&io,scope,uid,sid,42));
    uint8_t *wire=NULL;size_t n=0;assert(!rj_store_read(&st,scope,uid,&wire,&n));
    unsigned changed=0;
    for(unsigned i=0;i<rb_get32(wire+64);i++){uint8_t *j=wire+RJ_HEADER+(size_t)i*RJ_RECORD;
        if(rb_get32(j+RJ_JOB_KIND)!=RJ_PROGRAM||rb_get32(j+RJ_JOB_STATE)!=from||rb_get32(j+RJ_JOB_MASK)!=mask)continue;
        if(command&&strcmp(rj_string(j,3),command))continue;
        rb_put32(j+RJ_JOB_STATE,RJ_HANDED);changed++;}
    rb_put64(wire+48,rb_get64(wire+48)+1);rb_put32(wire+124,0);rb_put32(wire+124,wr_crc(wire,n));
    assert(!rj_store_write(&st,scope,uid,wire,n));free(wire);return changed;
}
static int reconcile_raw(unsigned lease,uint32_t answer,uint64_t id,uint32_t scope,unsigned dirty)
{
    uint8_t in[RB_RESTART_RECORD]={0},out[RB_RESTART_RECORD];size_t used=0;
    rb_put32(in,1);rb_put32(in+4,answer);rb_put64(in+8,id);rb_put32(in+16,scope);if(dirty)in[dirty]=1;
    return rb_exchange(&broker,slot_of(lease),RB_RESTART_RECONCILE,in,sizeof(in),out,sizeof(out),&used);
}
static void uncertain_cases(void)
{
    setup_tree();boot();shellaudit();launches=0;
    set_sz(user_key(1,"RunOnce"),"Personal","C:\\WINDOWS\\TEMP\\ONCE.EXE /user");
    const struct desk_restart_ops ops={NULL,fake_w32srv,dead,kill_pid,launch,notice,record};
    struct desk_restart_journal j=journal;struct desk_restart_admission a;struct desk_restart_status st;
    uint8_t out[RB_RESTART_RECORD+1100];size_t used=0;uint64_t now=1000;
    /* boot 1: Alice's restart admits; boot 2: the boot step and her logon's replay */
    desk_lease=1;assert(!desk_restart_journal_admit(&j,2,&a)&&a.machine==6&&a.personal==1);
    stop_broker();
    /* HKCU RunOnce handed by an earlier logon whose desktop crashed before the reply */
    assert(make_handed("/Windows/Profiles/u000003e8/Settings/Restart",RJ_PERSONAL,1000,RJ_PREPARED,RW_LAUNCH,NULL)==1);
    boot();
    assert(!desk_restart_journal_status(&j,&st)&&st.programs==3&&st.uncertain==1&&!st.personal);
    struct desk_restart s={0};s.secured=1;struct w32r_reply poll={.version=1,.disposition=1};desk_restart_idle_result(&s,&ops,&poll,now);
    for(unsigned i=0;i<4000&&s.stage;i++){now+=20;desk_restart_tick(&s,&ops,now);}
    assert(!s.stage&&!s.error&&launches==2);   /* the uncertain HKCU job is never handed again by itself */
    stop_broker();
    /* a crash after the HANDED seals: ONCE.EXE (machine) and the RunOnceEx dll entry (consumed) */
    assert(make_handed("/System/Security/Restart",RJ_MACHINE,0,RJ_COMPLETE,RW_LAUNCH,"C:\\WINDOWS\\TEMP\\ONCE.EXE")==1);
    assert(make_handed("/System/Security/Restart",RJ_MACHINE,0,RJ_COMPLETE,RW_CONSUME,NULL)==1);
    log_used=0;log_text[0]=0;boot();
    assert(logged("uncertain=2"));   /* the boot step keeps the machine hand-offs, never runs them */
    /* Bob, w32srv: none of Alice's, no reconciliation */
    assert(!request(3,RB_RESTART_UNCERTAIN,0,out,sizeof(out),&used)&&word(out,1)==1&&word(out,7)==0);
    assert(request(2,RB_RESTART_UNCERTAIN,0,out,sizeof(out),&used)==-EPERM);
    assert(!request(1,RB_RESTART_UNCERTAIN,0,out,sizeof(out),&used)&&word(out,1)==0&&word(out,2)==RJ_MACHINE&&word(out,7)==3);
    uint64_t machine_id=rb_get64(out+16);
    assert(reconcile_raw(3,1,machine_id,RJ_MACHINE,0)==-EACCES&&reconcile_raw(3,1,machine_id,RJ_PERSONAL,0)==-EINVAL);
    assert(reconcile_raw(2,1,machine_id,RJ_MACHINE,0)==-EPERM);
    assert(reconcile_raw(1,3,machine_id,RJ_MACHINE,0)==-EINVAL&&reconcile_raw(1,1,machine_id,3,0)==-EINVAL&&
           reconcile_raw(1,1,0,RJ_MACHINE,0)==-EINVAL&&reconcile_raw(1,1,machine_id,RJ_MACHINE,20)==-EINVAL);
    assert(request(1,RB_RESTART_UNCERTAIN,2u*RJ_JOBS,out,sizeof(out),&used)==-EINVAL);
    puts("PASS uncertain hand-offs listed for their initiator only: Bob and w32srv refused, malformed RECONCILE refused");
    /* Alice's logon: STATUS, then the collection settles the consumed value and keeps two questions */
    assert(!desk_restart_journal_status(&j,&st)&&st.uncertain==3&&!st.programs);
    struct desk_restart_uncertain *list=calloc(DESK_RESTART_UNCERTAIN_MAX,sizeof(*list));assert(list);
    int n=desk_restart_uncertain_collect(&j,list,DESK_RESTART_UNCERTAIN_MAX);
    printf("collected=%d\n",n);
    assert(n==2&&list[0].scope==RJ_MACHINE&&list[0].kind==1&&!strcmp(list[0].command,"C:\\WINDOWS\\TEMP\\ONCE.EXE"));
    assert(list[1].scope==RJ_PERSONAL&&!strcmp(list[1].command,"C:\\WINDOWS\\TEMP\\ONCE.EXE /user"));
    assert(logged("answer=finished error=0"));   /* the consumed RunOnceEx entry, without a question */
    char name[49];desk_restart_program_name(list[1].command,name,sizeof(name));assert(!strcmp(name,"ONCE.EXE"));
    desk_restart_program_name("\"C:\\Program Files\\App\\Setup.exe\" /q",name,sizeof(name));assert(!strcmp(name,"Setup.exe"));
    desk_restart_program_name("C:\\Program Files\\App\\SETUP.EXE /x",name,sizeof(name));assert(!strcmp(name,"SETUP.EXE"));
    desk_restart_program_name("notepad readme.txt",name,sizeof(name));assert(!strcmp(name,"notepad"));
    desk_restart_program_name("",name,sizeof(name));assert(!name[0]);
    desk_restart_program_name("C:\\X\\ABCDEFGHIJKL.EXE",name,5);assert(!strcmp(name,"ABCD"));
    /* Yes: it finished (COMPLETE, never run again); a repeat finds no hand-off. Later: nothing. */
    assert(!desk_restart_journal_reconcile(&j,&list[0],DESK_RESTART_FINISHED));
    assert(logged("[win32] restart uncertain job=")&&desk_restart_journal_reconcile(&j,&list[0],DESK_RESTART_FINISHED)==-EINVAL);
    assert(desk_restart_journal_reconcile(&j,&list[1],3)==-EINVAL);
    assert(!desk_restart_journal_status(&j,&st)&&st.uncertain==1&&!st.programs);
    stop_broker();boot();
    puts("PASS Yes marks the job finished (COMPLETE, once), the consumed value settled silently, Later leaves it uncertain");
    /* the next logon asks again for the one left (Later); No: re-queued, the replay runs it now */
    assert(!desk_restart_journal_status(&j,&st)&&st.uncertain==1);
    memset(list,0,DESK_RESTART_UNCERTAIN_MAX*sizeof(*list));
    assert(desk_restart_uncertain_collect(&j,list,DESK_RESTART_UNCERTAIN_MAX)==1&&list[0].scope==RJ_PERSONAL);
    assert(!desk_restart_journal_reconcile(&j,&list[0],DESK_RESTART_RUN_AGAIN));
    assert(logged("answer=again error=0"));
    assert(!desk_restart_journal_status(&j,&st)&&!st.programs&&st.personal==1&&!st.uncertain);
    struct desk_restart unsecured={0};assert(desk_restart_replay(&unsecured,&ops,now)==-EINVAL);
    assert(desk_restart_personal(&unsecured,&ops,now)==-EINVAL);
    struct desk_restart r={0};r.secured=1;launches=0;notice_count=0;
    assert(!desk_restart_replay(&r,&ops,now)&&r.stage==3&&r.replay);assert(desk_restart_replay(&r,&ops,now)==-EBUSY);
    for(unsigned i=0;i<4000&&r.stage;i++){now+=20;desk_restart_tick(&r,&ops,now);}
    assert(!r.stage&&!r.error&&!launches);   /* the machine phases: nothing (it is a personal job) */
    assert(logged("[win32] restart replay again value=0")&&logged("[win32] restart complete handed=0\n"));
    /* round 4 (finding 13): the personal phase runs it, without waiting */
    assert(!desk_restart_personal(&r,&ops,now)&&r.stage==4&&r.personal);
    for(unsigned i=0;i<4000&&r.stage;i++){now+=20;desk_restart_tick(&r,&ops,now);}
    assert(!r.stage&&!r.error&&launches==1&&!strcmp(launched[0],"C:\\WINDOWS\\TEMP\\ONCE.EXE /user"));
    assert(logged("[win32] restart personal complete value=0"));
    for(unsigned i=0;i<notice_count;i++)assert(notices[i]!=2);   /* no end-session: the user's programs keep running */
    assert(!desk_restart_journal_status(&j,&st)&&!st.programs&&!st.uncertain);
    assert(desk_restart_uncertain_collect(&j,list,DESK_RESTART_UNCERTAIN_MAX)==0);
    free(list);stop_broker();
    puts("PASS No re-queues the job (new id, same program binding) and the replay runs it again at once without ending the session; nothing left to ask");
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);assert(argc==3&&strlen(argv[2])<sizeof(root)-80);
    snprintf(root,sizeof(root),"%s/c",argv[2]);assert(!mkdir(root,0700));
    if(!strcmp(argv[1],"engine")){
        policy_cases();admission_cases();boot_and_replay_cases();replacement_cases();anchor_cases();demotion_cases();bound_cases();
        puts("fx-instacc restart journals engine: PASS");
    }else if(!strcmp(argv[1],"session")){
        session_cases();puts("fx-instacc restart journals session: PASS");
    }else if(!strcmp(argv[1],"uncertain")){
        uncertain_cases();puts("fx-instacc restart journals uncertain: PASS");
    }else return 2;
    for(unsigned i=0;i<PEERS;i++)assert(!refs[i]);
    return 0;   /* the Python runner removes the directory */
}
