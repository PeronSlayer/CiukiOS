/* fx-inuse round 2: the REGISTRY broker on the kernel's object-keyed
 * restart pins (posixpath.c px_pin_object; the fake in restart_fixture.inc
 * records the host inode). A bound object whose place now holds another
 * object (rewritten outside the namespace's transactions) is no longer
 * fenced, its pin answers unpinned, and the broker cancels the job at the
 * next marking pass of the same boot (result=unpinned) instead of applying
 * it to the replacement. The original object stays fenced while it is in
 * place. Each case runs in its own process and C: tree and prints
 * "CASE <id> PASS|FAIL <title>". The kernel half (a reused slot, pinned
 * objects left in place by defragmentation, pins carried by the layout
 * migration's relocation) is H04 file_enforcement_test.c test_pin_identity.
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

/* the bound source is replaced in place outside the namespace: unfenced, the job cancelled, nothing applied */
static void p1(void)
{
    fresh("p1");boot();
    put("/WINDOWS/SYSTEM/LIB.DLL","old library");put("/WINDOWS/TEMP/LIB.NEW","new library");
    put("/WINDOWS/WININIT.INI","[rename]\r\nC:\\WINDOWS\\SYSTEM\\LIB.DLL=C:\\WINDOWS\\TEMP\\LIB.NEW\r\n");
    CHECK(!admit_as(1,2)&&word(out,1)==2);
    CHECK(user_drop("/WINDOWS/TEMP/LIB.NEW")==-EBUSY);            /* the object itself is fenced */
    raw_replace("/WINDOWS/TEMP/LIB.NEW","replacement written by a raw writer");
    /* a stale pin of the place: the replacement is not fenced (user_drop's fence is pinned_at) */
    CHECK(slot_pin_at("/WINDOWS/TEMP/LIB.NEW")>=0&&pinned_at("/WINDOWS/TEMP/LIB.NEW")<0);
    CHECK(!admit_as(1,2));                                         /* the next marking pass of this boot */
    printf("cancelled as unpinned: %s\n",logged("result=unpinned")?"yes":"no");
    CHECK(logged("result=unpinned"));
    /* the cancelling pass marked what it checked; the next pass releases the cancelled job's pins */
    CHECK(!admit_as(1,2));
    CHECK(!user_drop("/WINDOWS/TEMP/LIB.NEW")&&!present("/WINDOWS/TEMP/LIB.NEW"));
    stop_broker();boot();
    CHECK(holds("/WINDOWS/SYSTEM/LIB.DLL","old library"));       /* the cancelled line did not run */
    stop_broker();
}
/* the original object in place keeps its pin through the marking passes and is applied at the next start */
static void p2(void)
{
    fresh("p2");boot();
    put("/WINDOWS/SYSTEM/LIB.DLL","old library");put("/WINDOWS/TEMP/LIB.NEW","new library");
    put("/WINDOWS/WININIT.INI","[rename]\r\nC:\\WINDOWS\\SYSTEM\\LIB.DLL=C:\\WINDOWS\\TEMP\\LIB.NEW\r\n");
    CHECK(!admit_as(1,2)&&word(out,1)==2);
    CHECK(!admit_as(1,2));                                         /* a marking pass of the same boot */
    CHECK(!logged("result=unpinned")&&pinned_at("/WINDOWS/TEMP/LIB.NEW")>=0&&pinned_at("/WINDOWS/SYSTEM/LIB.DLL")>=0);
    CHECK(user_drop("/WINDOWS/TEMP/LIB.NEW")==-EBUSY&&user_drop("/WINDOWS/SYSTEM/LIB.DLL")==-EBUSY);
    stop_broker();boot();
    CHECK(holds("/WINDOWS/SYSTEM/LIB.DLL","new library")&&!present("/WINDOWS/TEMP/LIB.NEW"));
    stop_broker();
}

int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    if(argc!=2||strlen(argv[1])>=sizeof(base)-40)return 2;
    snprintf(base,sizeof(base),"%s",argv[1]);
    static const struct { void (*fn)(void); const char *id, *title; } cases[]={
        {p1,"INUSE-P1","a bound object replaced in place outside the namespace: not fenced, the job cancelled as unpinned, not applied"},
        {p2,"INUSE-P2","the bound objects in place stay pinned and fenced through a marking pass and are applied at the next start"},
    };
    unsigned passed=0,total=sizeof(cases)/sizeof(*cases);
    for(unsigned i=0;i<total;i++){
        fflush(stdout);pid_t pid=fork();
        if(!pid){cases[i].fn();for(unsigned k=0;k<PEERS;k++)if(refs[k]){printf("CHECK FAILED lease %u still retained\n",k+1);_exit(1);}exit(0);}
        int status=0;waitpid(pid,&status,0);
        int ok=WIFEXITED(status)&&!WEXITSTATUS(status);passed+=(unsigned)ok;
        printf("CASE %s %s %s\n",cases[i].id,ok?"PASS":"FAIL",cases[i].title);
    }
    printf("fx-inuse restart pins keyed on the object: %u/%u PASS\n",passed,total);
    return passed==total?0:1;
}
