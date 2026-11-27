/* G21 production model, real registry RPC and durable sidecar. SPDX-License-Identifier: MIT */
#include "startup.h"
#include "welcome_policy.h"
#include <ciuki/registry.h>
#include "win32_adapter.h"
#include "../../../apps/w32srv/registry.h"
#include <assert.h>
#include <ciuki/devices.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static struct wr_server server;
static int launches, consumed, fail_launch, unavailable;
/* fx-desk-threads: linked with -Wl,--wrap=pthread_create. refuse_threads
 * plays the desktop's full process thread budget (img27: sixteen threads,
 * pthread_create EAGAIN for the startup worker). */
static int refuse_threads, refused_threads;
int __real_pthread_create(pthread_t *,const pthread_attr_t *,void *(*)(void *),void *);
int __wrap_pthread_create(pthread_t *t,const pthread_attr_t *a,void *(*f)(void *),void *arg)
{
    if (refuse_threads) { refuse_threads--; refused_threads++; return EAGAIN; }
    return __real_pthread_create(t,a,f,arg);
}
int ciuki_devices(struct ciuki_devices_info *s) { (void)s; errno=ENOSYS; return -1; }
uint32_t desk_w32_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
    if (unavailable) return 1062;
    size_t size=0; uint32_t error=wr_dispatch(&server,42,in,n,out,cap,&size); *used=(uint32_t)size; return error;
}
int desk_w32_launch(enum desk_w32_kind k,const struct desk_launch_record *r)
{ (void)k; assert(desk_launch_valid(r)); launches++; return fail_launch ? -EIO : 123; }
int desk_w32_launch_origin(enum desk_w32_kind k,const struct desk_launch_record *r,unsigned origin)
{(void)origin;return desk_w32_launch(k,r);}

int desk_w32_launch_wait(enum desk_w32_kind k,const struct desk_launch_record *r) { return desk_w32_launch(k,r); }
static int launch(const struct desk_launch_record *r) { return desk_w32_launch(DESK_W32_ELF,r); }
static int consume(const struct desk_startup_entry *e) { consumed++; return ciuki_win32_startup_consume(e); }
static struct wr_value *find_value(struct wr_key *k,const char *name)
{ for (struct wr_value *v=k->values;v;v=v->next) if (!strcmp(v->name,name)) return v; return NULL; }
static struct wr_key *key(unsigned user,const char *leaf)
{
    struct wr_key *k=user ? wr_child(&server,server.roots[1],".DEFAULT") : server.roots[0];
    const char *parts[]={"Software","Microsoft","Windows","CurrentVersion",leaf};
    for (unsigned i=0;i<5;i++) { struct wr_key *next=wr_child(&server,k,parts[i]); if (!next) next=wr_add_key(&server,k,parts[i],0); assert(next); k=next; }
    return k;
}
static void value(struct wr_key *k,const char *name,const char *text)
{
    uint8_t data[4096]; size_t n=strlen(text); assert(n<sizeof(data)/2);
    for (size_t i=0;i<=n;i++) { data[i*2]=(uint8_t)text[i]; data[i*2+1]=0; }
    assert(!wr_put(&server,k,name,1,data,(uint32_t)(n+1)*2));
}
static void file(const char *path,const void *bytes,size_t n)
{ FILE *f=fopen(path,"wb"); assert(f); assert(fwrite(bytes,1,n,f)==n); assert(!fclose(f)); }
int main(int argc,char **argv)
{
    struct desk_startup_gate gate={0};
    assert(!desk_startup_due(&gate,0,1,10)); assert(!gate.deadline);
    assert(!desk_startup_due(&gate,1,1,20));
    struct ciuki_input_event shift={.type=CIUKI_INPUT_KEY,.code=CIUKI_KEY_RIGHTSHIFT,.value=1};
    desk_startup_key(&gate,&shift); assert(gate.skip);
    assert(!desk_startup_due(&gate,1,0,1000000020ull));
    assert(desk_startup_due(&gate,1,1,1000000020ull));
    assert(!desk_startup_due(&gate,1,1,2000000020ull));
    gate=(struct desk_startup_gate){.done=1};
    assert(!desk_startup_due(&gate,1,1,2000000020ull)); /* gate/test boot */
    assert(argc==2); char folder[260],registry[260],path[260];
    assert(strlen(argv[1])<160);
    snprintf(folder,sizeof(folder),"%s/StartUp",argv[1]); assert(!mkdir(folder,0700));
    snprintf(registry,sizeof(registry),"%s/Registry",argv[1]); assert(!mkdir(registry,0700));
    struct wr_io io; wr_posix_io(&io,argv[1]); assert(wr_init(&server,&io,0));
    value(key(0,"RunServicesOnce"),"service once","C:\\once.exe /s");
    value(key(0,"RunServices"),"service","C:\\service.exe");
    value(key(0,"RunOnce"),"machine once","C:\\machine.exe");
    value(key(1,"RunOnce"),"user once","C:\\user.exe");
    value(key(0,"Run"),"same","\"C:\\Program Files\\tray.exe\" /tray \"two words\"");
    value(key(1,"Run"),"same","C:\\usertray.exe");
    struct desk_launch_record record={.label="Startup fixture",.target="/Programs/fixture",.arguments="--tray",.show=7};
    uint8_t bytes[DESK_LINK_BYTES]; unsigned n=desk_link_encode(&record,bytes,sizeof(bytes)); assert(n);
    snprintf(path,sizeof(path),"%s/StartUp/tray.lnk",argv[1]); file(path,bytes,n);
    snprintf(path,sizeof(path),"%s/StartUp/native",argv[1]); file(path,"\177ELF",4);
    snprintf(path,sizeof(path),"%s/StartUp/readme.txt",argv[1]); file(path,"Ignore",6);
    struct desk_startup_entry *entries=calloc(DESK_STARTUP_MAX,sizeof(*entries)); assert(entries);
    int count=desk_startup_list_at(folder,registry,entries,DESK_STARTUP_MAX); assert(count==8);
    assert(entries[0].source==0 && entries[5].source==5);
    assert(!strcmp(entries[4].launch.arguments,"/tray \"two words\""));
    assert(desk_startup_list_at(folder,registry,entries,1)==-EOVERFLOW);
    count=desk_startup_list_at(folder,registry,entries,DESK_STARTUP_MAX); assert(count==8);
    /* Disabled identity is source-specific and survives reopen/snapshot. */
    assert(!desk_startup_enable_at(registry,&entries[4],0));
    count=desk_startup_list_at(folder,registry,entries,DESK_STARTUP_MAX); assert(count==8);
    assert(!entries[4].enabled && entries[5].enabled);
    for (int i=0;i<count;i++) if (!strcmp(entries[i].name,"tray.lnk")) {
        assert(entries[i].launch.show==7 && !strcmp(entries[i].launch.arguments,"--tray"));
        assert(!desk_startup_enable_at(registry,&entries[i],0));
        assert(!desk_startup_enable_at(registry,&entries[i],1));
    }
    assert(!desk_startup_execute(entries,(unsigned)count,1,consume,launch)); assert(!launches && !consumed);
    /* Snapshot is unchanged by Shift; once entries still exist. */
    count=desk_startup_list_at(folder,registry,entries,DESK_STARTUP_MAX); assert(count==8);
    assert(!desk_startup_execute(entries,(unsigned)count,0,consume,launch)); assert(launches==7 && consumed==3);
    count=desk_startup_list_at(folder,registry,entries,DESK_STARTUP_MAX); assert(count==5);
    assert(!desk_startup_execute(entries,(unsigned)count,0,consume,launch)); assert(launches==11 && consumed==3);
    assert(!desk_startup_enable_at(registry,&entries[1],1)); /* HKLM Run */
    /* A changed once command is never consumed through stale UI/worker data. */
    value(key(0,"RunOnce"),"changed","C:\\old.exe");
    count=desk_startup_list_at(folder,registry,entries,DESK_STARTUP_MAX); assert(count==6);
    value(key(0,"RunOnce"),"changed","C:\\new.exe");
    assert(ciuki_win32_startup_consume(&entries[1])==-EINVAL);
    assert(find_value(key(0,"RunOnce"),"changed"));
    count=desk_startup_list_at(folder,registry,entries,DESK_STARTUP_MAX); assert(count==6);
    fail_launch=1; assert(desk_startup_execute(entries,(unsigned)count,0,consume,launch)==-EIO); fail_launch=0;
    assert(!find_value(key(0,"RunOnce"),"changed"));
    wr_destroy(&server); assert(wr_init(&server,&io,0));
    assert(!find_value(key(0,"RunOnce"),"changed")); /* deletion survived storage reopen */
    /* Malformed entry is listed for disabling, other entries still run. */
    value(key(0,"Run"),"broken","\"unterminated");
    count=desk_startup_list_at(folder,registry,entries,DESK_STARTUP_MAX); assert(count==6);
    int before=launches; assert(desk_startup_execute(entries,(unsigned)count,0,consume,launch)==-EINVAL); assert(launches==before+5);
    value(key(0,"Run"),"","C:\\default.exe");
    assert(ciuki_win32_startup_list(entries,DESK_STARTUP_MAX)==5); /* empty value names are legal */
    struct wr_value *expanded=find_value(key(0,"Run"),""); assert(expanded); expanded->type=2;
    value(key(0,"Run"),"expand","%G21_STARTUP_EXEC% /tray");
    expanded=find_value(key(0,"Run"),"expand"); assert(expanded); expanded->type=2;
    assert(!setenv("G21_STARTUP_EXEC","C:\\expanded.exe",1));
    assert(ciuki_win32_startup_list(entries,DESK_STARTUP_MAX)==6);
    int found=0;
    for (unsigned i=0;i<6;i++) if (!strcmp(entries[i].name,"expand")) {
        assert(!entries[i].error && !strcmp(entries[i].launch.target,"C:\\expanded.exe")); found=1;
    }
    assert(found);
    snprintf(path,sizeof(path),"%s/StartUp/broken.lnk",argv[1]); file(path,"bad",3);
    count=desk_startup_list_at(folder,registry,entries,DESK_STARTUP_MAX); assert(count==9);
    found=0;
    for (int i=0;i<count;i++) if (!strcmp(entries[i].name,"broken.lnk")) { assert(entries[i].error==-EINVAL); found=1; }
    assert(found);
    unavailable=1; assert(desk_startup_list_at(folder,registry,entries,DESK_STARTUP_MAX)==-EPIPE); unavailable=0;
    assert(desk_startup_command("\"C:\\space path\\x.exe\" /x",&record)==0);
    assert(desk_startup_command("\"C:\\x.exe\"junk",&record)==-EINVAL);
    assert(desk_startup_command("C:\\x.exe /x",&record)==0);
    assert(desk_startup_command("C:\\x.com",&record)==0);
    assert(desk_startup_command("relative/path",&record)==-EINVAL);
    /* sec-user-05 (Windows XP): the All Users StartUp folder, then the user's own. */
    int common=desk_startup_list_at(folder,registry,entries,DESK_STARTUP_MAX); assert(common>0);
    char personal[300]; snprintf(personal,sizeof(personal),"%s/Personal",argv[1]); assert(!mkdir(personal,0700));
    snprintf(path,sizeof(path),"%s/mine.lnk",personal); file(path,bytes,n);
    count=desk_startup_list_folders_at(folder,personal,registry,entries,DESK_STARTUP_MAX); assert(count==common+1);
    assert(entries[count-1].source==6 && !strcmp(entries[count-1].name,"mine.lnk") && strstr(entries[count-1].command,"/Personal/mine.lnk"));
    for (int i=0;i<count-1;i++) assert(!strstr(entries[i].command,"/Personal/"));
    assert(desk_startup_list_folders_at(folder,folder,registry,entries,DESK_STARTUP_MAX)==common);   /* one folder once */
    assert(desk_startup_list_folders_at(folder,NULL,registry,entries,DESK_STARTUP_MAX)==common);
    snprintf(path,sizeof(path),"%s/Absent",argv[1]);
    assert(desk_startup_list_folders_at(folder,path,registry,entries,DESK_STARTUP_MAX)==common);    /* no StartUp of its own */
    assert(!setenv("USERPROFILE","/Windows/Profiles/u00000003",1));   /* a session whose StartUp is absent */
    assert(desk_startup_list_at(folder,registry,entries,DESK_STARTUP_MAX)==common); assert(!unsetenv("USERPROFILE"));
    assert(!desk_startup_begin(1,0) && !desk_startup_begin(1,1));
    /* fx-desk-threads: a login whose desktop has no free thread slot. The
     * img27 desktop reported "Startup programs unavailable - No more
     * processes (11)" and never ran the snapshot. The gate now re-arms on
     * EAGAIN, the event loop retries, and the programs start once a slot
     * frees; another error, or the last refusal, is still reported. */
    {
        struct desk_startup_gate login={0}; uint64_t now=10;
        assert(!desk_startup_due(&login,1,1,now));
        now=login.deadline; int before=__atomic_load_n(&launches,__ATOMIC_ACQUIRE);
        unsigned completed=desk_startup_completed(); int begun=0;
        refuse_threads=3;
        for (unsigned tick=0;tick<100 && !begun;tick++,now+=100000000ull) {
            if (!desk_startup_due(&login,1,1,now)) continue;
            int error=desk_startup_refused(&login,desk_startup_begin_at(0,0,folder,registry),now);
            assert(!error);                         /* never a notice for EAGAIN */
            begun=!refuse_threads && login.done;
        }
        assert(begun && refused_threads==3 && login.retries==3 && login.done);
        for (unsigned w=0;w<3000 && desk_startup_completed()==completed;w++) { struct timespec t={0,1000000}; nanosleep(&t,NULL); }
        assert(desk_startup_completed()==completed+1);
        assert(__atomic_load_n(&launches,__ATOMIC_ACQUIRE)>before);   /* the startup programs ran */
        /* fx-bc-ux1 (BT-14): the worker found Welcome's setting absent, which
         * means shown (the Windows 98 Run value "Welcome"); the desktop takes it once. */
        assert(desk_startup_welcome_take()==1 && !desk_startup_welcome_take());
        /* Bounded: the last refusal and any other error are reported. */
        struct desk_startup_gate full={.retries=DESK_STARTUP_RETRIES};
        assert(desk_startup_refused(&full,-EAGAIN,now)==-EAGAIN);
        struct desk_startup_gate other={0};
        assert(desk_startup_refused(&other,-EIO,now)==-EIO && !other.retries);
        assert(!desk_startup_refused(&other,0,now));
    }
    /* fx-bc-ux1: "Show this screen each time CiukiOS starts" cleared and set again. */
    {
        assert(desk_welcome_wanted_at(registry)==1);
        struct reg_root *root=reg_open_root_at("Desktop",registry); assert(root);
        assert(!reg_set_bool(root,WELCOME_KEY,WELCOME_SHOW_VALUE,0)); reg_close_root(root);
        assert(desk_welcome_wanted_at(registry)==0);
        unsigned completed=desk_startup_completed();
        /* fx-sfix-r7 (review P2): the worker's log says what the snapshot did
         * whatever the Welcome setting (the Welcome check took the
         * snapshot's else over and logged a failure after a good snapshot). */
        char log[300]; snprintf(log,sizeof(log),"%s/startup.log",argv[1]);
        fflush(stderr); int saved=dup(2), out=open(log,O_CREAT|O_TRUNC|O_WRONLY,0600); assert(saved>=0 && out>=0);
        assert(dup2(out,2)==2); close(out);
        assert(!desk_startup_begin_at(0,0,folder,registry));
        for (unsigned w=0;w<3000 && desk_startup_completed()==completed;w++) { struct timespec t={0,1000000}; nanosleep(&t,NULL); }
        fflush(stderr); assert(dup2(saved,2)==2); close(saved);
        char said[512]={0}; FILE *fp=fopen(log,"r"); assert(fp); size_t got=fread(said,1,sizeof(said)-1,fp); fclose(fp); said[got]=0;
        assert(strstr(said,"startup: snapshot ready entries=") && !strstr(said,"snapshot failed"));
        assert(!desk_startup_welcome_take());
        {   /* fx-instacc: a failure names its step (acc-installer-restart 1eeb69bb logged a bare
             * "snapshot failed: 84"). A regular file as the StartUp folder fails in "folder". */
            char notdir[300]; snprintf(notdir,sizeof(notdir),"%s/not-a-folder",argv[1]);
            int fd=open(notdir,O_CREAT|O_TRUNC|O_WRONLY,0600); assert(fd>=0); close(fd);
            completed=desk_startup_completed();
            fflush(stderr); saved=dup(2); out=open(log,O_CREAT|O_TRUNC|O_WRONLY,0600); assert(saved>=0 && out>=0);
            assert(dup2(out,2)==2); close(out);
            assert(!desk_startup_begin_at(0,0,notdir,registry));
            for (unsigned w=0;w<3000 && desk_startup_completed()==completed;w++) { struct timespec t={0,1000000}; nanosleep(&t,NULL); }
            fflush(stderr); assert(dup2(saved,2)==2); close(saved);
            memset(said,0,sizeof(said)); fp=fopen(log,"r"); assert(fp); got=fread(said,1,sizeof(said)-1,fp); fclose(fp); said[got]=0;
            char expect[64]; snprintf(expect,sizeof(expect),"startup: snapshot failed: %d step=folder\n",ENOTDIR);
            assert(strstr(said,expect) && !strstr(said,"snapshot ready"));
            (void)desk_startup_welcome_take();
        }
        root=reg_open_root_at("Desktop",registry); assert(root);
        assert(!reg_set_bool(root,WELCOME_KEY,WELCOME_SHOW_VALUE,1)); reg_close_root(root);
        assert(desk_welcome_wanted_at(registry)==1);
    }
    /* fx-instacc round 3 (lead decision 1): a logon session's pass leaves HKLM RunServicesOnce
     * and RunOnce to the restart journals (Windows 9x runs them at the start of the system,
     * Resource Kit wrkc10_5.htm/wrkc27_2.htm, Wine 10.0 wineboot.c:1910-1925): neither consumed
     * nor launched, recorded. fx-instacc round 4 (review finding 2): HKCU RunOnce too — no
     * one-shot queue runs raw in a logon session; the user's values enter personal.v2 at the
     * logon's boot check and run after Run/StartUp (restart_review4_test.c finding 13). A
     * desktop that is not a logon session keeps consuming them. */
    {
        value(key(0,"RunServicesOnce"),"journal service","C:\\once.exe /s");
        value(key(0,"RunOnce"),"journal machine","C:\\machine.exe");
        value(key(1,"RunOnce"),"journal user","C:\\user.exe");
        count=desk_startup_list_at(folder,registry,entries,DESK_STARTUP_MAX); assert(count>3);
        unsigned journalled=0, user_once=0;
        for (int i=0;i<count;i++) { journalled+=(unsigned)desk_startup_journalled(entries[i].source); user_once+=entries[i].source==3; }
        assert(journalled==3 && user_once==1);
        unsigned kept=desk_startup_leave_machine_once(entries,(unsigned)count);
        assert(kept==(unsigned)count-3);
        for (unsigned i=0;i<kept;i++) assert(!desk_startup_journalled(entries[i].source));
        for (unsigned i=1;i<kept;i++) assert(entries[i-1].source<=entries[i].source);   /* order kept */
        char log[300]; snprintf(log,sizeof(log),"%s/logon.log",argv[1]);
        unsigned completed=desk_startup_completed();
        fflush(stderr); int saved=dup(2), out=open(log,O_CREAT|O_TRUNC|O_WRONLY,0600); assert(saved>=0 && out>=0);
        assert(dup2(out,2)==2); close(out);
        assert(!desk_startup_begin_at(0,1,folder,registry));
        for (unsigned w=0;w<3000 && desk_startup_completed()==completed;w++) { struct timespec t={0,1000000}; nanosleep(&t,NULL); }
        fflush(stderr); assert(dup2(saved,2)==2); close(saved);
        assert(desk_startup_completed()==completed+1);
        char said[2048]={0}; FILE *fp=fopen(log,"r"); assert(fp); size_t got=fread(said,1,sizeof(said)-1,fp); fclose(fp); said[got]=0;
        assert(strstr(said,"startup: HKLM RunServicesOnce: journal service: left to the restart journals\n"));
        assert(strstr(said,"startup: HKLM RunOnce: journal machine: left to the restart journals\n"));
        assert(strstr(said,"startup: HKCU RunOnce: journal user: left to the restart journals\n"));
        assert(find_value(key(0,"RunServicesOnce"),"journal service") && find_value(key(0,"RunOnce"),"journal machine"));
        assert(find_value(key(1,"RunOnce"),"journal user"));   /* round 4: HKCU RunOnce left for the logon admission too */
        (void)desk_startup_welcome_take();
        /* the ordinary desktop (no logon session) consumes and launches both, as before */
        completed=desk_startup_completed();
        fflush(stderr); saved=dup(2); out=open(log,O_CREAT|O_TRUNC|O_WRONLY,0600); assert(saved>=0 && out>=0);
        assert(dup2(out,2)==2); close(out);
        assert(!desk_startup_begin_at(0,0,folder,registry));
        for (unsigned w=0;w<3000 && desk_startup_completed()==completed;w++) { struct timespec t={0,1000000}; nanosleep(&t,NULL); }
        fflush(stderr); assert(dup2(saved,2)==2); close(saved);
        assert(desk_startup_completed()==completed+1);
        memset(said,0,sizeof(said)); fp=fopen(log,"r"); assert(fp); got=fread(said,1,sizeof(said)-1,fp); fclose(fp); said[got]=0;
        assert(strstr(said,"startup: snapshot ready entries=") && !strstr(said,"left to the restart journals"));
        assert(!find_value(key(0,"RunServicesOnce"),"journal service") && !find_value(key(0,"RunOnce"),"journal machine"));
        assert(!find_value(key(1,"RunOnce"),"journal user"));
        (void)desk_startup_welcome_take();
        puts("PASS fx-instacc round 4 startup: a logon session leaves HKLM RunServicesOnce/RunOnce and HKCU RunOnce in the hive for the restart journals (recorded); an ordinary desktop consumes all three");
    }
    free(entries); wr_destroy(&server);
    puts("PASS fx-bc-ux1 startup: Welcome follows the user's Show setting (absent = shown) and is taken once");
    puts("PASS G21 startup: sources, persistence, Shift, once, malformed, failure, bounds, All Users and personal StartUp; fx-desk-threads: refused startup worker retries and the programs start"); return 0;
}
