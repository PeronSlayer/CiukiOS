/* fx-instacc round 7: one case per defect of the fourth Codex
 * design-conformance review (build/lead-scratch/beta-img53L-review-*.md,
 * items 1-3; line references there are to b3163d15c), on the production
 * REGISTRY broker, restart engine and w32srv registry (restart_fixture.inc).
 * Each case runs in its own process and C: tree and prints
 * "CASE <id> PASS|FAIL <title>". The same source builds unchanged against
 * the round 6 sources (b3163d15c): every case must FAIL there and PASS on
 * round 7 (tests/host/security/test_win32_broker.py). A passing case leaves
 * its process with exit(), so LeakSanitizer checks it.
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
/* The durable records of a journal (through the production store) of a kind and state, for uid. */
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
static void close_key(unsigned lease,uint32_t key){CHECK(!w32(lease,W32R_CLOSE,key,"","",0,0,0,NULL,0).error);}
/* The broker's own maintenance writes (no policy), uncommitted. */
static void own_put(struct wr_key *k,const char *name,uint32_t type,const void *data,uint32_t bytes)
{broker.maintenance=1;CHECK(!wr_put(&w,k,name,type,data,bytes));broker.maintenance=0;}
static struct wr_key *own_key(struct wr_key *parent,unsigned hive,const char *path)
{broker.maintenance=1;struct wr_key *k=key_path(parent,hive,path);broker.maintenance=0;return k;}
static void own_flush(void){broker.maintenance=1;CHECK(!wr_flush(&w));broker.maintenance=0;}
/* An HKLM value through the broker's maintenance path and a commit: both answer. */
static int hklm_writable(const char *name)
{
    struct wr_key *k=own_key(w.roots[0],0,"Software\\Probe");uint8_t v[4]={1,2,3,4};
    broker.maintenance=1;uint32_t p=wr_put(&w,k,name,3,v,4),f=wr_flush(&w);broker.maintenance=0;
    printf("HKLM write %s: put=%u commit=%u\n",name,p,f);
    return !p&&!f;
}
static int hklm_has(const char *path,const char *name)
{
    struct wr_key *k=wr_walk(&w,0,path);if(!k||k->deleted)return 0;
    for(struct wr_value *v=k->values;v;v=v->next)if(!strcmp(v->name,name))return 1;
    return 0;
}
static const char restart_path[]="Software\\CiukiOS\\Restart";

/* Item 1 (P2): RegReplaceKey of HKLM and the broker's subtree */
/* a: the live hive has no Restart subtree; the image carries one (a forged receipt). The replacement applies without
 * it and the text accounting stays exact: HKLM commits afterwards, and the hive loads again at the next start. */
static void r1a(void)
{
    fresh("r1a");boot();
    /* Alice's program binds its link first (rb_bind_hive commits the hives): the changes below stay in memory */
    struct w32r_reply bound=w32(2,W32R_OPEN,W32R_HKLM,"Software","",0x20019u,0,0,NULL,0);CHECK(!bound.error);close_key(2,bound.key);
    struct wr_key *forged=own_key(w.roots[0],0,"Software\\CiukiOS\\Restart\\Receipts");
    uint8_t identity[32];memset(identity,0x5a,sizeof(identity));own_put(forged,"4242",3,identity,32);
    uint8_t mark[4]={7,7,7,7};own_put(own_key(w.roots[0],0,"Software\\Probe"),"Image",3,mark,4);   /* only in the image */
    struct w32r_reply save=w32(2,W32R_HIVE,W32R_HKLM,"","",0,W32R_HIVE_SAVE,0,NULL,0);
    CHECK(!save.error&&save.count);
    w32_flags=1;struct w32r_reply replace=w32(2,W32R_HIVE,W32R_HKLM,"","",0,W32R_HIVE_REPLACE,save.count,NULL,0);
    printf("RegReplaceKey HKLM staged=%u error=%u\n",save.count,replace.error);
    CHECK(!replace.error);
    /* the in-memory subtree and probe never reach the disk: the live hive of the next start has no Restart subtree */
    crash_broker();
    start_broker();
    printf("after the start: replacement applied=%d, Restart subtree %s\n",hklm_has("Software\\Probe","Image"),
           wr_walk(&w,0,restart_path)?"present":"absent");
    CHECK(hklm_has("Software\\Probe","Image"));          /* the replacement applied */
    CHECK(!wr_walk(&w,0,restart_path));                  /* without the image's receipt */
    CHECK(hklm_writable("After"));                       /* the accounting is exact: HKLM commits */
    CHECK(!rw_boot(&engine,sid,42)&&engine.ready);
    stop_broker();boot();                                /* and the committed hive loads */
    CHECK(hklm_has("Software\\Probe","After")&&hklm_has("Software\\Probe","Image")&&!wr_walk(&w,0,restart_path));
    CHECK(hklm_writable("Again"));
    stop_broker();
}
/* fills HKLM's text accounting up to W32R_TEXT - left with REG_BINARY values in subkeys of `k`, one value of at most
 * 60100 bytes per key (a CREG key entry stays below 64 KiB, sdk/libreg/winreg.inc creg_write) */
static void fill_to(struct wr_key *k,size_t left)
{
    static uint8_t big[60100];unsigned n=0;
    struct wr_key *y=own_key(k,0,"LastY"),*z=own_key(k,0,"LastZ");
    CHECK(w.hive[0].text+left<W32R_TEXT);
    while(W32R_TEXT-left-w.hive[0].text>240200u){char name[8];snprintf(name,sizeof(name),"K%03u",n++);own_put(own_key(k,0,name),"V",3,big,60000);}
    size_t d=W32R_TEXT-left-w.hive[0].text,part[2]={d/2,d-d/2};
    for(unsigned i=0;i<2;i++){
        /* cost = escaped(name) + 11 + 2 * bytes (apps/w32srv/registry.c value_cost) */
        const char *name=(part[i]-12)%2==0?"V":"VV";size_t bytes=(part[i]-11-strlen(name))/2;
        CHECK(bytes<=sizeof(big));own_put(i?z:y,name,3,big,(uint32_t)bytes);
    }
    CHECK(w.hive[0].text==W32R_TEXT-left);
}
/* The near-limit HKLM of R7-1b and R7-1c: a receipt (cost 84), F1 (cost 2013) and filler up to W32R_TEXT - 10. */
static struct wr_key *receipts,*filler;
static uint8_t f1[1000],grown[400];
static void near_limit(const char *name)
{
    fresh(name);boot();
    uint8_t id[32];memset(id,0x11,sizeof(id));memset(grown,0x22,sizeof(grown));
    receipts=own_key(w.roots[0],0,"Software\\CiukiOS\\Restart\\Receipts");own_put(receipts,"987654321",3,id,32);
    filler=own_key(w.roots[0],0,"Software\\Filler");own_put(filler,"F1",3,f1,sizeof(f1));
    fill_to(filler,10);own_flush();
    printf("HKLM text=%zu (limit %u)\n",w.hive[0].text,W32R_TEXT);
}
/* b: an image within the limit that exceeds it with the live receipts as they are at the request: refused there */
static void r1b(void)
{
    near_limit("r1b");
    /* the image now; then the live hive makes room (F1) and gains a receipt (cost 820 > the 10 left) */
    struct w32r_reply save=w32(2,W32R_HIVE,W32R_HKLM,"","",0,W32R_HIVE_SAVE,0,NULL,0);CHECK(!save.error&&save.count);
    broker.maintenance=1;CHECK(!wr_remove_value(&w,filler,"F1"));broker.maintenance=0;
    own_put(receipts,"123456789",3,grown,sizeof(grown));
    w32_flags=1;struct w32r_reply early=w32(2,W32R_HIVE,W32R_HKLM,"","",0,W32R_HIVE_REPLACE,save.count,NULL,0);
    printf("RegReplaceKey with the larger live subtree: error=%u\n",early.error);
    CHECK(early.error==8);                               /* the candidate as the next start would apply it */
    own_flush();stop_broker();start_broker();            /* nothing was recorded for this start */
    CHECK(!hklm_has("Software\\Filler","F1")&&hklm_has("Software\\CiukiOS\\Restart\\Receipts","123456789"));
    CHECK(hklm_writable("After"));
    stop_broker();
}
/* c: accepted at the request (the live subtree is the image's), refused at the start (the receipts grew meanwhile)
 * before the live tree changes, kept, and applied at the next start once the boot step removed the stale receipts */
static void r1c(void)
{
    near_limit("r1c");
    struct w32r_reply save=w32(2,W32R_HIVE,W32R_HKLM,"","",0,W32R_HIVE_SAVE,0,NULL,0);CHECK(!save.error&&save.count);
    broker.maintenance=1;CHECK(!wr_remove_value(&w,filler,"F1"));broker.maintenance=0;
    w32_flags=1;struct w32r_reply replace=w32(2,W32R_HIVE,W32R_HKLM,"","",0,W32R_HIVE_REPLACE,save.count,NULL,0);
    printf("RegReplaceKey with the image's own subtree: error=%u\n",replace.error);
    CHECK(!replace.error);
    own_put(receipts,"123456789",3,grown,sizeof(grown));   /* the receipts grow before the start */
    uint8_t mark[4]={9,9,9,9};own_put(own_key(w.roots[0],0,"Software\\Probe"),"LiveOnly",3,mark,4);
    own_flush();
    stop_broker();start_broker();                        /* the replacement does not fit: refused, the live tree kept */
    int live_kept=hklm_has("Software\\Probe","LiveOnly")&&!hklm_has("Software\\Filler","F1")&&
                  hklm_has("Software\\CiukiOS\\Restart\\Receipts","123456789");
    printf("start 1: live tree kept=%d, text=%zu\n",live_kept,w.hive[0].text);
    CHECK(live_kept&&w.hive[0].text<=W32R_TEXT);
    CHECK(!rw_boot(&engine,sid,42)&&engine.ready);        /* the boot step removes the stale receipts */
    CHECK(!hklm_has("Software\\CiukiOS\\Restart\\Receipts","987654321")&&!hklm_has("Software\\CiukiOS\\Restart\\Receipts","123456789"));
    CHECK(hklm_writable("After"));
    stop_broker();start_broker();                        /* the record kept for this start now fits */
    int applied=hklm_has("Software\\Filler","F1")&&!hklm_has("Software\\Probe","LiveOnly")&&
                !hklm_has("Software\\CiukiOS\\Restart\\Receipts","987654321")&&wr_walk(&w,0,"Software\\CiukiOS\\Restart\\Receipts")!=NULL;
    printf("start 2: replacement applied=%d, text=%zu\n",applied,w.hive[0].text);
    CHECK(applied);
    CHECK(!rw_boot(&engine,sid,42)&&engine.ready);
    filler=wr_walk(&w,0,"Software\\Filler");CHECK(filler);   /* the tree of this start */
    broker.maintenance=1;CHECK(!wr_remove_value(&w,filler,"F1"));CHECK(!wr_flush(&w));broker.maintenance=0;   /* room, and a commit */
    CHECK(hklm_writable("Again"));
    stop_broker();
}
/* Item 2 (P2): R7b's full machine journal with R7c's deleted, unindexed personal journal, together. The deleted
 * account's legacy work is cancelled at the boot step without an index record, its records kept as evidence; a live
 * account's work in the same state is kept and found again. */
static void r2(void)
{
    fresh("r2");boot();put("/WINDOWS/TEMP/ONCE.EXE","MZ");
    set_sz(user_key(3,"RunOnce"),"B","C:\\WINDOWS\\TEMP\\ONCE.EXE /b");
    CHECK(!admit_as(3,1)&&word(out,2)==1);               /* Bob's personal job and its index record */
    stop_broker();
    CHECK(set_state("/System/Security/Restart",RJ_MACHINE,0,RJ_INDEX,1,RJ_PREPARED,RJ_COMPLETE)==1);   /* a journal of rounds 2-4: no index */
    /* the machine journal fills while Bob's journal is not there to be found (the boot step's compaction drops the old index) */
    char a[512],b[512];path_of("/Windows/Profiles/u000003e9/Settings/Restart",a,sizeof(a));
    path_of("/Windows/Profiles/u000003e9/Settings/Restart.away",b,sizeof(b));CHECK(!rename(a,b));
    boot();
    for(unsigned i=0;i<RJ_JOBS;i++){char n[16];snprintf(n,sizeof(n),"V%02u",i);set_sz(machine_key("RunOnce"),n,"C:\\missing.exe");}
    CHECK(!admit_as(1,2)&&word(out,1)==RJ_JOBS);         /* 64 unresolved machine jobs: compaction frees nothing */
    stop_broker();CHECK(!rename(b,a));
    printf("full machine journal: prepared programs=%u, index records=%u\n",machine_states(RJ_PROGRAM,RJ_PREPARED,1000),
           machine_states(RJ_INDEX,RJ_PREPARED,1001));
    CHECK(machine_states(RJ_PROGRAM,RJ_PREPARED,1000)==RJ_JOBS&&!machine_states(RJ_INDEX,RJ_PREPARED,1001));
    boot();                                              /* Bob still exists: his work is kept (unindexed, found again) */
    printf("Bob alive: prepared=%u cancelled=%u\n",bob_states(RJ_PREPARED),bob_states(RJ_CANCELLED));
    CHECK(bob_states(RJ_PREPARED)==1&&!bob_states(RJ_CANCELLED)&&logged("result=unindexed"));
    stop_broker();accounts[1].deleted=1;boot();          /* Bob is deleted */
    printf("Bob deleted: prepared=%u cancelled=%u machine programs=%u\n",bob_states(RJ_PREPARED),bob_states(RJ_CANCELLED),
           machine_states(RJ_PROGRAM,RJ_PREPARED,1000));
    CHECK(!bob_states(RJ_PREPARED)&&bob_states(RJ_CANCELLED)==1);   /* cancelled, the record kept under the retired uid */
    CHECK(machine_states(RJ_PROGRAM,RJ_PREPARED,1000)==RJ_JOBS);    /* nothing of the machine journal given up for it */
    accounts[1].deleted=0;stop_broker();
}
/* Item 3 (P2): only the root-relative prefix is reserved; depth is not */
#define DEEP 70u
static void deep_path(char *at,size_t cap,const char *head,unsigned levels,const char *tail)
{
    int n=snprintf(at,cap,"%s",head);CHECK(n>0&&(size_t)n<cap);size_t used_=(size_t)n;
    for(unsigned i=1;i<=levels;i++){n=snprintf(at+used_,cap-used_,"\\d%02u",i);CHECK(n>0&&(size_t)n<cap-used_);used_+=(size_t)n;}
    if(tail){n=snprintf(at+used_,cap-used_,"%s",tail);CHECK(n>0&&(size_t)n<cap-used_);}
}
/* an ordinary deep tree: created (at most 30 new levels per call: Windows creates up to 32 levels in one registry
 * call), written and deleted (with its ancestor) by its owner */
static int ordinary_deep(unsigned lease,uint32_t root,const char *head,const char *tail,const char *top)
{
    char path[1024];
    for(unsigned levels=30;levels<DEEP;levels+=30){
        deep_path(path,sizeof(path),head,levels,NULL);struct w32r_reply step=w32(lease,W32R_CREATE,root,path,"",0x2001fu,0,0,NULL,0);
        if(step.error){printf("lease %u %s (depth %u): create=%u\n",lease,head,levels,step.error);return 0;}
        close_key(lease,step.key);
    }
    deep_path(path,sizeof(path),head,DEEP,tail);
    struct w32r_reply c=w32(lease,W32R_CREATE,root,path,"",0x2001fu,0,0,NULL,0);
    uint32_t value=0x12345678u;struct w32r_reply s=c.error?c:w32(lease,W32R_SET,c.key,"","Deep",0,0,4,&value,4);
    if(!c.error)close_key(lease,c.key);
    struct w32r_reply d=w32(lease,W32R_DELETE_KEY,root,top,"",0,0,0,NULL,0);
    struct w32r_reply o=w32(lease,W32R_OPEN,root,path,"",0x20019u,0,0,NULL,0);
    if(!o.error)close_key(lease,o.key);
    printf("lease %u %s...%s (depth %u): create=%u set=%u delete %s=%u reopen=%u\n",lease,head,tail?tail:"",DEEP,c.error,s.error,
           top,d.error,o.error);
    return !c.error&&!s.error&&!d.error&&o.error==2;
}
static void r3(void)
{
    fresh("r3");boot();
    /* deep descendants of the broker's subtree (HKLM, and Bob's HKU branch) */
    char deep[1024];deep_path(deep,sizeof(deep),"Software\\CiukiOS\\Restart\\Deep",DEEP,NULL);
    struct wr_key *k=own_key(w.roots[0],0,deep);uint8_t v[4]={1,1,1,1};own_put(k,"Owned",3,v,4);
    broker.maintenance=1;struct wr_key *branch=rb_user_branch(&broker,&peers[2]);broker.maintenance=0;CHECK(branch);
    own_put(own_key(branch,branch->hive,deep),"Owned",3,v,4);
    char imported[1024];deep_path(imported,sizeof(imported),"Software\\Imported",DEEP,NULL);   /* used below */
    own_put(own_key(branch,branch->hive,imported),"Old",3,v,4);own_flush();
    /* ordinary deep trees beside them: HKCU (Bob, a standard user), HKLM (Alice, an administrator), and one whose deep
     * components happen to be named Software\CiukiOS\Restart (not at the root: not reserved) */
    int bob=ordinary_deep(3,W32R_HKCU,"Software\\Vendor",NULL,"Software\\Vendor");
    int alice=ordinary_deep(2,W32R_HKLM,"Software\\Vendor",NULL,"Software\\Vendor");
    int named=ordinary_deep(3,W32R_HKCU,"Software\\Other","\\Software\\CiukiOS\\Restart\\X","Software\\Other");
    /* a deep ordinary tree that already exists in Bob's hive (as a restored or imported hive brings it: wr_add_key
     * takes no policy): its owner writes the deep key and deletes the ancestor */
    struct w32r_reply io=w32(3,W32R_OPEN,W32R_HKCU,imported,"",0x20003u,0,0,NULL,0);
    uint32_t value=1;struct w32r_reply is=io.error?io:w32(3,W32R_SET,io.key,"","New",0,0,4,&value,4);
    if(!io.error)close_key(3,io.key);
    struct w32r_reply id=w32(3,W32R_DELETE_KEY,W32R_HKCU,"Software\\Imported","",0,0,0,NULL,0);
    printf("Bob's existing deep tree: open for write=%u set=%u delete Software\\Imported=%u\n",io.error,is.error,id.error);
    int existing=!io.error&&!is.error&&!id.error;
    /* the deep reserved keys stay the broker's: no write, no create below, no delete of them or of an ancestor */
    struct w32r_reply ow=w32(2,W32R_OPEN,W32R_HKLM,deep,"",2u,0,0,NULL,0);
    char below[1100];snprintf(below,sizeof(below),"%s\\New",deep);
    struct w32r_reply cb=w32(2,W32R_CREATE,W32R_HKLM,below,"",0x2001fu,0,0,NULL,0);
    struct w32r_reply dl=w32(2,W32R_DELETE_KEY,W32R_HKLM,deep,"",0,0,0,NULL,0);
    struct w32r_reply da=w32(2,W32R_DELETE_KEY,W32R_HKLM,"Software\\CiukiOS","",0,0,0,NULL,0);
    struct w32r_reply ub=w32(3,W32R_CREATE,W32R_HKCU,below,"",0x2001fu,0,0,NULL,0);
    struct w32r_reply ud=w32(3,W32R_DELETE_KEY,W32R_HKCU,"Software\\CiukiOS","",0,0,0,NULL,0);
    struct w32r_reply rd=w32(2,W32R_OPEN,W32R_HKLM,deep,"",0x20019u,0,0,NULL,0);
    if(!rd.error)close_key(2,rd.key);
    struct w32r_reply ur=w32(3,W32R_OPEN,W32R_HKCU,deep,"",0x20019u,0,0,NULL,0);   /* Bob's deep reserved key is there */
    if(!ur.error)close_key(3,ur.key);
    printf("reserved depth %u: open for write=%u create below=%u delete=%u delete Software\\CiukiOS=%u; Bob create below=%u "
           "delete=%u; read=%u, Bob's read=%u\n",DEEP+4,ow.error,cb.error,dl.error,da.error,ub.error,ud.error,rd.error,ur.error);
    CHECK(ow.error==5&&cb.error==5&&dl.error==5&&da.error==5&&ub.error==5&&ud.error==5&&!rd.error&&!ur.error);
    CHECK(hklm_has(deep,"Owned"));
    CHECK(bob&&alice&&named&&existing);
    stop_broker();
}

int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    if(argc!=2||strlen(argv[1])>=sizeof(base)-40)return 2;
    snprintf(base,sizeof(base),"%s",argv[1]);
    static const struct { void (*fn)(void); const char *id, *title; } cases[]={
        {r1a,"R7-1a","RegReplaceKey of HKLM, no live Restart subtree, an image carrying one: applied without it, HKLM commits after"},
        {r1b,"R7-1b","an image that exceeds the limit with the live receipts at the request: RegReplaceKey refuses it (8)"},
        {r1c,"R7-1c","receipts grown after the request: refused at the start before the live tree changes, kept, applied at the next start"},
        {r2,"R7-2","a full machine journal and a deleted account's unindexed journal: cancelled at the boot step, evidence kept"},
        {r3,"R7-3","deep ordinary HKCU/HKLM keys stay writable and deletable beside deep descendants of the reserved subtree"},
    };
    unsigned passed=0,total=sizeof(cases)/sizeof(*cases);
    for(unsigned i=0;i<total;i++){
        fflush(stdout);pid_t pid=fork();
        if(!pid){cases[i].fn();for(unsigned k=0;k<PEERS;k++)if(refs[k]){printf("CHECK FAILED lease %u still retained\n",k+1);_exit(1);}exit(0);}
        int status=0;waitpid(pid,&status,0);
        int ok=WIFEXITED(status)&&!WEXITSTATUS(status);passed+=(unsigned)ok;
        printf("CASE %s %s %s\n",cases[i].id,ok?"PASS":"FAIL",cases[i].title);
    }
    printf("fx-instacc fourth review defects: %u/%u PASS\n",passed,total);
    return passed==total?0:1;
}
