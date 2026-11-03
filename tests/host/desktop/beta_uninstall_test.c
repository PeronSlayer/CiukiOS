/* Explicit ownership, durable retry and unified inventory cursor. */
#include "../../../apps/control/programs.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
static struct cp_program_store store;
static char fixture[1024];static unsigned count=83;
static int persist_error,cut_at,steps,registered=1,manager_blocked;
int __real_unlink(const char *);
int __real_rename(const char *,const char *);
int __real_fsync(int);
static void cut(void){if(cut_at && ++steps==cut_at)_exit(77);}
int __wrap_unlink(const char *p){int r=__real_unlink(p);if(!r)cut();return r;}
int __wrap_rename(const char *a,const char *b){int r=__real_rename(a,b);if(!r)cut();return r;}
int __wrap_fsync(int fd){int r=__real_fsync(fd);if(!r)cut();return r;}
static int persist(void *p){(void)p;return persist_error;}
static void full(const char *p,char out[1024]){assert(snprintf(out,1024,"%s%s",fixture,p)<1024);}
static void write_file(const char *p,const char *text)
{
    char name[1024];full(p,name);FILE *f=fopen(name,"wb");assert(f);assert(fwrite(text,1,strlen(text),f)==strlen(text));assert(!fclose(f));
}
static int exists(const char *p){char name[1024];full(p,name);return !access(name,F_OK);}
static void chmod_file(const char *p,unsigned mode){char name[1024];full(p,name);assert(!chmod(name,mode));}
static int registry_page(void *ctx,struct desk_uninstall_entry *out,unsigned cap,const struct desk_uninstall_entry *after)
{
    (void)ctx;unsigned n=0,more=0;
    for(unsigned i=count;i>0;i--){struct desk_uninstall_entry r={.kind=DESK_PROGRAM_WIN32};
        snprintf(r.key,sizeof(r.key),"%sfixture-%03u",i&1 ? "HKCU/" : "",i);
        snprintf(r.name,sizeof(r.name),"Fixture %03u",i);r.system_component=(i%3)==0;
        if(i!=1)strcpy(r.command,"C:\\remove.exe");
        if(i==count)strcpy(r.location,"C:\\Programs\\Uninstaller");
        if(i==1)strcpy(r.location,"C:\\Custom\\Shared");
        desk_program_offer(out,cap,&n,&more,after,&r);
    }
    if(n)out[0].inventory_more=more;return (int)n;
}
static int dos_page(void *ctx,char *text,unsigned cap,const char *after,unsigned *more)
{
    (void)ctx;unsigned first=after && *after ? (unsigned)strtoul(after+1,NULL,10)+1u : 1u;
    unsigned at=0,n=0;
    for(unsigned i=first;i<=45 && n<5;i++,n++){
        int w=snprintf(text+at,cap-at,"%sD%03u\t8\tC:\\TOOLS\\CUSTOM%u\n",i==45 ? "OWN:" : "",i,i);assert(w>0 && (unsigned)w<cap-at);at+=(unsigned)w;
    }
    *more=first+n<=45;return (int)n;
}
static int registry_check(void *p,const char *key){(void)p;return registered && !strcmp(key,"HKCU/fixture-001");}
static int manageable(void *p,const char *key){(void)p;assert(!strcmp(key,"HKCU/fixture-001"));return manager_blocked ? -EACCES : 0;}
static int forget(void *p,const char *key){(void)p;assert(!strcmp(key,"HKCU/fixture-001"));registered=0;return 0;}
static struct desk_uninstall_entry find(const char *id)
{
    struct desk_uninstall_entry page[7],after={0};int has_after=0;
    do {int n=cp_program_page(&store,page,7,has_after ? &after : NULL);assert(n>=0);
        for(int i=0;i<n;i++)if(!strcmp(page[i].ownership,id))return page[i];
        if(!n || !page[0].inventory_more)break;after=page[n-1];has_after=1;
    }while(1);
    assert(!"missing owned installation");return after;
}
static void register_one(const char *id,const char *name,unsigned kind,const char *key,const char *root,const struct cp_program_file *files,unsigned n)
{
    struct desk_uninstall_entry r={.kind=kind};strcpy(r.name,name);strcpy(r.key,key);strcpy(r.location,root);
    assert(!cp_program_register(&store,id,&r,files,n));
}
int main(int argc,char **argv)
{
    assert(argc==2);strcpy(fixture,argv[1]);store=(struct cp_program_store){.root=fixture,.profile="/Windows/Profiles/u000003e8",.persist=persist,.registry_page=registry_page,.registry_check=registry_check,.registry_forget=forget,.registry_manageable=manageable,.dos_page=dos_page};
    struct desk_uninstall_entry page[7],after={0};unsigned total=0,explicit_dos=0;int has_after=0;
    do {int n=cp_program_page(&store,page,7,has_after ? &after : NULL);assert(n>0);
        for(int i=0;i<n;i++){
            if(!strcmp(page[i].key,"DOSC/OWN:D045")){assert(!strcmp(page[i].name,"D045 (MS-DOS program)"));explicit_dos++;}
            if(has_after)assert(desk_program_order(&after,page+i)<0);after=page[i];has_after=1;total++;
        }
        if(!page[0].inventory_more)break;
    }while(1);
    assert(total==count+3+45 && explicit_dos==1); /* registry-owned directory never leaks onto a later native page */
    write_file("/ROOT.EXE","root program");write_file("/Custom/Shared/A.EXE","a");write_file("/Custom/Shared/B.EXE","b");
    write_file("/Custom/Shared/runtime.dll","runtime");write_file("/Custom/Shared/notes.txt","personal");
    write_file("/Windows/Profiles/u000003e8/Documents/Desktop/A.lnk","exact owned shortcut");
    const struct cp_program_file root[]={{"/ROOT.EXE",0}};
    register_one("root","Root program",DESK_PROGRAM_NATIVE,"","/",root,1);
    struct desk_uninstall_entry r=find("root");assert(!cp_program_remove(&store,&r) && !exists("/ROOT.EXE"));
    const struct cp_program_file first[]={{"/Custom/Shared/A.EXE",0},{"/Custom/Shared/runtime.dll",1},{"/Windows/Profiles/u000003e8/Documents/Desktop/A.lnk",0}};
    const struct cp_program_file second[]={{"/Custom/Shared/B.EXE",0},{"/Custom/Shared/runtime.dll",1}};
    register_one("first","Custom A",DESK_PROGRAM_NATIVE,"","/Custom/Shared",first,3);
    register_one("second","DisplayName only",DESK_PROGRAM_WIN32,"HKCU/fixture-001","/Custom/Shared",second,2);
    r=find("second");assert(!r.command[0] && !r.no_remove && !strcmp(r.location,"/Custom/Shared"));
    struct cp_program_store other=store;other.profile="/Windows/Profiles/u000003e9";
    struct desk_uninstall_entry hidden[7];int n=cp_program_page(&other,hidden,7,NULL);assert(n>0);
    for(int i=0;i<n;i++)assert(!hidden[i].ownership[0]);
    r=find("first");assert(exists("/Custom/Shared/A.EXE")); /* cancellation never starts removal */
    chmod_file("/Custom/Shared/A.EXE",0444);assert(cp_program_remove_begin(&store,&r)==-EACCES);
    assert(exists("/Windows/Profiles/u000003e8/Documents/Desktop/A.lnk"));chmod_file("/Custom/Shared/A.EXE",0600);
    write_file("/Custom/Shared/A.EXE","changed");assert(cp_program_remove_begin(&store,&r)==-EAGAIN);
    write_file("/Custom/Shared/A.EXE","a");
    assert(!cp_program_remove_begin(&store,&r));persist_error=-EIO;assert(cp_program_remove_finish(&store,&r,0)==-EIO);
    persist_error=0;r=find("first");assert(!cp_program_remove(&store,&r));
    assert(!exists("/Custom/Shared/A.EXE") && !exists("/Windows/Profiles/u000003e8/Documents/Desktop/A.lnk"));
    assert(exists("/Custom/Shared/B.EXE") && exists("/Custom/Shared/runtime.dll") && exists("/Custom/Shared/notes.txt"));
    r=find("second");manager_blocked=1;assert(cp_program_remove_begin(&store,&r)==-EACCES && exists("/Custom/Shared/B.EXE"));manager_blocked=0;assert(!cp_program_remove(&store,&r) && !exists("/Custom/Shared/B.EXE") && exists("/Custom/Shared/runtime.dll"));
    write_file("/mnt/e/Custom/APP.EXE","other drive");const struct cp_program_file drive[]={{"E:\\Custom\\APP.EXE",0}};
    register_one("drive","Custom drive",DESK_PROGRAM_NATIVE,"","/mnt/e/Custom",drive,1);r=find("drive");assert(!cp_program_remove(&store,&r));
    char parent[1024];full("/Programs/Shared",parent);assert(!mkdir(parent,0700));
    full("/Programs/Shared/Sub",parent);assert(!mkdir(parent,0700));
    write_file("/Programs/Shared/Sub/APP.EXE","owned");write_file("/Programs/Shared/OTHER.EXE","shared sibling");
    const struct cp_program_file nested[]={{"/Programs/Shared/Sub/APP.EXE",0}};
    register_one("nested","Nested native",DESK_PROGRAM_NATIVE,"","/Programs/Shared/Sub",nested,1);
    struct desk_uninstall_entry stale={.kind=DESK_PROGRAM_NATIVE,.location="/Programs/Shared"};
    assert(cp_program_remove_begin(&store,&stale)==-EPERM && exists("/Programs/Shared/OTHER.EXE"));
    r=find("nested");assert(!cp_program_remove(&store,&r) && exists("/Programs/Shared/OTHER.EXE"));
    const struct cp_program_file bad[]={{"/System/base",0}};struct desk_uninstall_entry entry={.kind=DESK_PROGRAM_NATIVE,.name="bad",.location="/Custom"};
    write_file("/System/base","system");assert(cp_program_register(&store,"bad",&entry,bad,1)==-EPERM);
    assert(exists("/System/base"));
    write_file("/registration.ciuki-owned","CIUKI-INSTALL-1\nimported\nImported application\nnative\n\n/Custom/Shared\nowned\t/Custom/Shared/IMPORT.EXE\nshared\t/System/base\n");
    write_file("/Custom/Shared/IMPORT.EXE","imported");assert(!cp_program_import(&store,"/registration.ciuki-owned"));
    r=find("imported");assert(!cp_program_remove(&store,&r) && !exists("/Custom/Shared/IMPORT.EXE") && exists("/System/base"));
    /* A real executing host text file is refused before any unlink. */
    char live[1024];full("/Custom/Shared/LIVE.EXE",live);
    int from=open("/bin/sleep",O_RDONLY),to=open(live,O_WRONLY|O_CREAT|O_EXCL,0700);assert(from>=0 && to>=0);
    char copy[4096];ssize_t got;while((got=read(from,copy,sizeof(copy)))>0)assert(write(to,copy,(size_t)got)==got);
    assert(!got && !close(from) && !close(to));
    const struct cp_program_file live_files[]={{"/Custom/Shared/LIVE.EXE",0}};
    register_one("live","In-use application",DESK_PROGRAM_NATIVE,"","/Custom/Shared",live_files,1);r=find("live");
    int ready[2];assert(!pipe(ready) && !fcntl(ready[1],F_SETFD,FD_CLOEXEC));pid_t child=fork();assert(child>=0);
    if(!child){close(ready[0]);execl(live,"sleep","30",(char *)NULL);_exit(79);}
    assert(!close(ready[1]) && read(ready[0],copy,1)==0 && !close(ready[0]));
    assert(cp_program_remove_begin(&store,&r)==-EBUSY && exists("/Custom/Shared/LIVE.EXE"));
    assert(!kill(child,SIGTERM));int child_status;assert(waitpid(child,&child_status,0)==child);
    assert(!cp_program_remove(&store,&r));
    for(int boundary=1;boundary<=3;boundary++){
        char id[32],file[80];snprintf(id,sizeof(id),"regcut%d",boundary);snprintf(file,sizeof(file),"/Custom/Shared/REG%d.EXE",boundary);
        write_file(file,"registration cut");struct cp_program_file owned[]={{file,0}};
        struct desk_uninstall_entry installing={.kind=DESK_PROGRAM_NATIVE,.name="Registration crash",.location="/Custom/Shared"};
        child=fork();assert(child>=0);
        if(!child){cut_at=boundary;steps=0;int e=cp_program_register(&store,id,&installing,owned,1);_exit(e ? 78 : 0);}
        assert(waitpid(child,&child_status,0)==child && WIFEXITED(child_status) && WEXITSTATUS(child_status)==77);
        char published[320];snprintf(published,sizeof(published),"%s/AppData/Installations/%s.own",store.profile,id);
        if(!exists(published))assert(!cp_program_register(&store,id,&installing,owned,1));
        r=find(id);assert(!cp_program_remove(&store,&r) && !exists(file));
    }
    /* Crash after each real rename/flush/unlink boundary, then reconstruct
     * the store from disk and resume. Unowned/shared files survive all cuts. */
    for(int boundary=1;boundary<=9;boundary++){
        char id[32],file[80];snprintf(id,sizeof(id),"cut%d",boundary);snprintf(file,sizeof(file),"/Custom/Shared/CUT%d.EXE",boundary);
        write_file(file,"power-cut fixture");struct cp_program_file owned[]={{file,0}};
        register_one(id,"Crash fixture",DESK_PROGRAM_NATIVE,"","/Custom/Shared",owned,1);r=find(id);
        pid_t pid=fork();assert(pid>=0);
        if(!pid){cut_at=boundary;steps=0;int e=cp_program_remove(&store,&r);_exit(e ? 78 : 0);}
        int status;assert(waitpid(pid,&status,0)==pid && WIFEXITED(status));assert(WEXITSTATUS(status)==77 || WEXITSTATUS(status)==0);
        char pending[320],registered[320];snprintf(pending,sizeof(pending),"%s/AppData/Installations/%s.rem",store.profile,id);
        snprintf(registered,sizeof(registered),"%s/AppData/Installations/%s.own",store.profile,id);
        if(exists(registered))assert(exists(file));
        if(exists(pending) || exists(registered)){r=find(id);assert(!cp_program_remove(&store,&r));}
        assert(!exists(file) && exists("/Custom/Shared/notes.txt") && exists("/Custom/Shared/runtime.dll"));
    }
    puts("PASS fx-beta-uninstall: 83 registry entries, 45 paged DOS records and protected native records; root/custom/shared-parent/custom-drive ownership; DisplayName-only; manifest import, cancellation, read-only/in-use/changed files, profile isolation, durable retry, 3 registration and 9 removal power-cut boundaries");fflush(stdout);
    return 0;
}
