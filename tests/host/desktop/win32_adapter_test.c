/* Production shell adapters against the real registry dispatcher behind a
 * fake authenticated endpoint. SPDX-License-Identifier: MIT */
#include "win32_adapter.h"
#include <ciuki/abi.h>
#include "../../../apps/w32srv/registry.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static struct wr_server server;
static unsigned calls, launches, kind, malformed, unavailable;
static struct desk_launch_record launched;
uint32_t desk_w32_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
    calls++;
    if(unavailable)return 1062;
    size_t size=0;
    uint32_t e=wr_dispatch(&server,42,in,n,out,cap,&size);*used=(uint32_t)size;
    if(malformed)((struct w32r_reply *)out)->data_bytes=W32R_DATA+1;
    return e;
}
int desk_w32_launch_origin(enum desk_w32_kind k,const struct desk_launch_record *r,unsigned origin)
{(void)origin;return desk_w32_launch(k,r);}

int desk_w32_launch_wait(enum desk_w32_kind k,const struct desk_launch_record *r)
{return desk_w32_launch(k,r);}
int desk_w32_launch(enum desk_w32_kind k,const struct desk_launch_record *r)
{kind=k;launched=*r;launches++;return 123;}
static void value(struct wr_key *key,const char *name,const char *text)
{
    uint8_t data[4096];size_t n=strlen(text);assert(n<sizeof(data)/2);
    for(size_t i=0;i<=n;i++){data[i*2]=(uint8_t)text[i];data[i*2+1]=0;}
    assert(!wr_put(&server,key,name,1,data,(uint32_t)(n+1)*2));
}
static struct wr_key *root;
static struct wr_key *fixture(const char *name,const char *display,const char *command)
{
    struct wr_key *key=wr_add_key(&server,root,name,0);assert(key);
    value(key,"DisplayName",display);value(key,"UninstallString",command);
    value(key,"DisplayVersion","1.2");value(key,"Publisher","Ciuki fixture");return key;
}
static void file(const char *path,const uint8_t *bytes,size_t count)
{FILE *f=fopen(path,"wb");assert(f);assert(fwrite(bytes,1,count,f)==count);assert(!fclose(f));}
static void registry(const char *dir)
{
    struct wr_io io;wr_posix_io(&io,dir);assert(wr_init(&server,&io,0));
    struct w32r_request a={.version=1,.op=W32R_CREATE,.key=W32R_HKLM,.access=0xf003f};
    const char path[]="Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
    uint8_t in[512],out[512];a.path_bytes=sizeof(path);a.name_bytes=1;
    memcpy(in,&a,sizeof(a));memcpy(in+sizeof(a),path,sizeof(path));in[sizeof(a)+sizeof(path)]=0;
    size_t n;assert(!wr_dispatch(&server,42,in,sizeof(a)+sizeof(path)+1,out,sizeof(out),&n));
    assert(!((struct w32r_reply *)out)->error);
    for(root=server.keys;root;root=root->next)if(!strcmp(root->name,path))break;
    /* Keys store full paths, inspect by the public child traversal. */
    if(!root){root=server.roots[0];assert(root);}
    struct wr_key *walk=wr_child(&server,server.roots[0],"Software");
    if(walk){const char *parts[]={"Microsoft","Windows","CurrentVersion","Uninstall"};
        for(unsigned i=0;i<4;i++)walk=wr_child(&server,walk,parts[i]);root=walk;}
    assert(root);
    char fixture_path[260],command[512];
    snprintf(fixture_path,sizeof(fixture_path),"%s/fixture.exe",dir);
    uint8_t pe[68]={0};pe[0]='M';pe[1]='Z';pe[60]=64;memcpy(pe+64,"PE\0\0",4);file(fixture_path,pe,sizeof(pe));
    snprintf(command,sizeof(command),"\"%s\" /remove \"keep spaces\"",fixture_path);
    struct wr_key *fixture_key=fixture("fixture","Fixture",command);
    fixture("missing-name","","C:\\fixture.exe /x");
    struct desk_uninstall_entry list[33];memset(list,0xa5,sizeof(list));
    int count=ciuki_win32_uninstall_list(list,32);assert(count==1);
    assert(!strcmp(list[0].name,"Fixture") && !strcmp(list[0].version,"1.2") && !strcmp(list[0].publisher,"Ciuki fixture"));
    assert((unsigned char)list[32].key[0]==0xa5);
    struct wr_key *machine=root;
    root=wr_child(&server,server.roots[1],".DEFAULT");assert(root);
    const char *parts[]={"Software","Microsoft","Windows","CurrentVersion","Uninstall"};
    for(unsigned j=0;j<5;j++){struct wr_key *next=wr_child(&server,root,parts[j]);if(!next)next=wr_add_key(&server,root,parts[j],0);assert(next);root=next;}
    struct wr_key *user=fixture("fixture","User fixture",command);root=machine;
    const uint8_t one[]={1,0,0,0},zero[]={0,0,0,0};
    assert(!wr_put(&server,user,"EstimatedSize",4,one,4));
    assert(!wr_put(&server,user,"NoModify",4,one,4));
    count=ciuki_win32_uninstall_list(list,32);assert(count==2);
    int user_found=0;for(int j=0;j<count;j++)if(!strcmp(list[j].key,"HKCU/fixture")){
        assert(list[j].no_modify && !list[j].no_remove && list[j].estimated_kb==1);user_found=1;
    }assert(user_found && ciuki_win32_uninstall_run("HKCU/fixture")==123);
    assert(!wr_put(&server,user,"NoRemove",4,one,4));
    assert(ciuki_win32_uninstall_run("HKCU/fixture")==-EACCES);
    assert(!wr_put(&server,user,"NoRemove",4,zero,4));
    assert(!wr_put(&server,user,"SystemComponent",4,one,4));
    assert(ciuki_win32_uninstall_run("HKCU/fixture")==-EACCES);
    struct wr_key *protected=fixture("protected","Protected fixture","");
    assert(!wr_put(&server,protected,"NoRemove",4,one,4));
    count=ciuki_win32_uninstall_list(list,32);assert(count==3);
    int protected_found=0;for(int j=0;j<count;j++)if(!strcmp(list[j].key,"protected")){
        assert(list[j].no_remove && !list[j].command[0]);protected_found=1;
    }assert(protected_found);
    for(unsigned i=0;i<40;i++){char name[32];snprintf(name,sizeof(name),"program-%u",i);fixture(name,name,"C:\\fixture.exe /x");}
    assert(ciuki_win32_uninstall_list(list,32)==32 && list[0].inventory_more);
    user_found=0;for(unsigned i=0;i<32;i++)if(!strcmp(list[i].key,"HKCU/fixture"))user_found=1;assert(user_found);
    protected_found=0;for(unsigned i=0;i<32;i++)if(!strcmp(list[i].key,"protected"))protected_found=1;assert(protected_found);
    assert(ciuki_win32_uninstall_registered("fixture")==1 && ciuki_win32_uninstall_registered("HKCU/fixture")==1);
    assert(ciuki_win32_uninstall_registered("missing-key")==0 && ciuki_win32_uninstall_registered("..\\bad")==-EINVAL);
    user->deleted=1;assert(ciuki_win32_uninstall_registered("HKCU/fixture")==0);user->deleted=0;
    struct desk_uninstall_entry large[64];assert(ciuki_win32_uninstall_list(large,64)==43 && !large[0].inventory_more);
    /* Every HKLM/HKCU/protected registration is reachable without removal,
     * even when provider enumeration order differs from display order. */
    struct desk_uninstall_entry page[7],after={0};unsigned traversed=0;int has_after=0;
    char visited[43][260];
    do {
        int got=ciuki_win32_uninstall_page(page,7,has_after ? &after : NULL);assert(got>0 && got<=7);
        for(int i=0;i<got;i++){
            if(has_after)assert(desk_program_order(&after,&page[i])<0);
            for(unsigned j=0;j<traversed;j++)assert(strcmp(visited[j],page[i].key));
            assert(traversed<43);strcpy(visited[traversed++],page[i].key);after=page[i];has_after=1;
        }
        if(!page[0].inventory_more)break;
    }while(1);
    /* fx-sshchk: HKCU/fixture is SystemComponent=1 (above): the complete list
     * keeps it for programs.c, a page leaves it out (never displayed). */
    assert(traversed==42);
    for(unsigned j=0;j<traversed;j++)assert(strcmp(visited[j],"HKCU/fixture"));
    puts("PASS fx-beta-uninstall: registry cursor reaches all 42 displayed HKLM/HKCU/protected entries (SystemComponent left out of pages)");
    assert((unsigned char)list[32].key[0]==0xa5);
    assert(ciuki_win32_uninstall_manageable("fixture")==-EACCES);
    assert(ciuki_win32_uninstall_forget("fixture")==-EACCES); /* command wins */
    assert(ciuki_win32_uninstall_forget("protected")==-EACCES);
    fixture("no-command","Metadata-only","");
    assert(ciuki_win32_uninstall_registered("no-command")==1 && !ciuki_win32_uninstall_manageable("no-command"));
    assert(!ciuki_win32_uninstall_forget("no-command") && !ciuki_win32_uninstall_registered("no-command"));
    assert(!ciuki_win32_uninstall_forget("no-command")); /* durable retry */
    assert(ciuki_win32_uninstall_run("..\\fixture")==-EINVAL);
    assert(ciuki_win32_uninstall_run("fixture")==123);
    assert(kind==DESK_W32_PE && !strcmp(launched.target,fixture_path) && !strcmp(launched.arguments,"/remove \"keep spaces\""));
    value(fixture_key,"UninstallString","\"C:\\literal.exe\" %SystemRoot%");
    count=ciuki_win32_uninstall_list(list,32);assert(count==32);
    int literal=0;for(int i=0;i<count;i++)if(!strcmp(list[i].key,"fixture")) {
        assert(!strcmp(list[i].command,"\"C:\\literal.exe\" %SystemRoot%"));literal=1;
    }assert(literal); /* REG_SZ never expands. */
    const uint8_t surrogate[]={0,0xd8,0,0};
    assert(!wr_put(&server,fixture_key,"UninstallString",2,surrogate,sizeof(surrogate)));
    assert(ciuki_win32_uninstall_run("fixture")==-EINVAL);
    assert(!setenv("CIUKI_UNINSTALL_DIR",dir,1));
    const char *expanded="\"%ciuki_uninstall_dir%/fixture.exe\" /remove \"keep spaces\"";
    uint8_t wide[512];size_t wn=strlen(expanded);
    for(size_t i=0;i<=wn;i++){wide[2*i]=(uint8_t)expanded[i];wide[2*i+1]=0;}
    assert(!wr_put(&server,fixture_key,"UninstallString",2,wide,(uint32_t)(wn+1)*2));
    assert(ciuki_win32_uninstall_run("fixture")==123);
    assert(!strcmp(launched.target,fixture_path) && !strcmp(launched.arguments,"/remove \"keep spaces\""));
    expanded="\"%SystemRoot%\\remove.exe\" %UNKNOWN_CIUKI_VARIABLE% tail%";wn=strlen(expanded);
    for(size_t i=0;i<=wn;i++){wide[2*i]=(uint8_t)expanded[i];wide[2*i+1]=0;}
    assert(!wr_put(&server,fixture_key,"UninstallString",2,wide,(uint32_t)(wn+1)*2));
    count=ciuki_win32_uninstall_list(list,32);assert(count==32);
    int found=0;for(int i=0;i<count;i++)if(!strcmp(list[i].key,"fixture")) {
        assert(!strcmp(list[i].command,"\"C:\\WINDOWS\\remove.exe\" %UNKNOWN_CIUKI_VARIABLE% tail%"));found=1;
    }assert(found);
    const char *patterns[]={"%UNKNOWN_CIUKI_VARIABLE%SystemRoot%","%%SystemRoot%%","%UNKNOWN_CIUKI_VARIABLE%%SystemRoot%"};
    const char *results[]={"%UNKNOWN_CIUKI_VARIABLE%SystemRoot%","%%SystemRoot%%","%UNKNOWN_CIUKI_VARIABLE%C:\\WINDOWS"};
    for(unsigned k=0;k<3;k++) {
        char expected[512];snprintf(command,sizeof(command),"\"C:\\fixture.exe\" %s",patterns[k]);wn=strlen(command);
        snprintf(expected,sizeof(expected),"\"C:\\fixture.exe\" %s",results[k]);
        for(size_t i=0;i<=wn;i++){wide[2*i]=(uint8_t)command[i];wide[2*i+1]=0;}
        assert(!wr_put(&server,fixture_key,"UninstallString",2,wide,(uint32_t)(wn+1)*2));
        count=ciuki_win32_uninstall_list(list,32);assert(count==32);found=0;
        for(int i=0;i<count;i++)if(!strcmp(list[i].key,"fixture")) {assert(!strcmp(list[i].command,expected));found=1;}
        assert(found);
    }
    /* fx-instexit round 2 (lead decision 1, 2026-11-27): %TEMP% and %TMP% of a
     * native-layout session are Windows 98's C:\WINDOWS\TEMP (Resource Kit
     * chapter 5: tmp=c:\windows\temp temp=c:\windows\temp), the value the
     * Win32 program itself reads (sdk/win32/services/start.c), when the
     * desktop's own variable names the session's private Temp; another
     * value, another account's Temp and a layout-0 profile keep the DOS
     * spelling; no variable is the default. USERPROFILE is unchanged. */
    {
        static const struct { const char *profile,*temp,*tmp,*result; } rows[]={
            {NULL,NULL,NULL,"C:\\WINDOWS\\TEMP|C:\\WINDOWS\\TEMP|%USERPROFILE%"},
            {"/CiukiOS/Users/CiukiUser","/CiukiOS/Users/CiukiUser/AppData/Local/Temp","/CiukiOS/Users/CiukiUser/AppData/Local/Temp",
             "C:\\WINDOWS\\TEMP|C:\\WINDOWS\\TEMP|C:\\CiukiOS\\Users\\CiukiUser"},
            {"/CiukiOS/Users/CiukiUser","/ciukios/users/ciukiuser/appdata/local/temp/",NULL,
             "C:\\WINDOWS\\TEMP|C:\\WINDOWS\\TEMP|C:\\CiukiOS\\Users\\CiukiUser"},
            {"/CiukiOS/Users/CiukiUser","/Data/Scratch","/CiukiOS/Users/CiukiUser/AppData/Local/Temp/Setup",
             "C:\\Data\\Scratch|C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temp\\Setup|C:\\CiukiOS\\Users\\CiukiUser"},
            {"/CiukiOS/Users/CiukiUser","/CiukiOS/Users/Other/AppData/Local/Temp","C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temp",
             "C:\\CiukiOS\\Users\\Other\\AppData\\Local\\Temp|C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temp|C:\\CiukiOS\\Users\\CiukiUser"},
            {"/Windows/Profiles/u00000003","/Windows/Profiles/u00000003/Local Settings/Temp","/Windows/Profiles/u00000003/Local Settings/Temp",
             "C:\\Windows\\Profiles\\u00000003\\Local Settings\\Temp|C:\\Windows\\Profiles\\u00000003\\Local Settings\\Temp|C:\\Windows\\Profiles\\u00000003"}};
        static const char *const names[]={"USERPROFILE","TEMP","TMP"};
        char *saved[3];
        for(unsigned k=0;k<3;k++){const char *v=getenv(names[k]);saved[k]=v?strdup(v):NULL;}
        for(unsigned r=0;r<sizeof(rows)/sizeof(*rows);r++) {
            const char *values[3]={rows[r].profile,rows[r].temp,rows[r].tmp};
            for(unsigned k=0;k<3;k++)assert(!(values[k]?setenv(names[k],values[k],1):unsetenv(names[k])));
            expanded="%TEMP%|%tmp%|%USERPROFILE%";wn=strlen(expanded);
            for(size_t i=0;i<=wn;i++){wide[2*i]=(uint8_t)expanded[i];wide[2*i+1]=0;}
            assert(!wr_put(&server,fixture_key,"UninstallString",2,wide,(uint32_t)(wn+1)*2));
            count=ciuki_win32_uninstall_list(list,32);assert(count==32);found=0;
            for(int i=0;i<count;i++)if(!strcmp(list[i].key,"fixture")) {
                if(strcmp(list[i].command,rows[r].result))fprintf(stderr,"row %u: %s\n",r,list[i].command);
                assert(!strcmp(list[i].command,rows[r].result));found=1;
            }
            assert(found);
        }
        for(unsigned k=0;k<3;k++){assert(!(saved[k]?setenv(names[k],saved[k],1):unsetenv(names[k])));free(saved[k]);}
        puts("PASS fx-instexit round 2: %TEMP%/%TMP% of a native-layout session expand to C:\\WINDOWS\\TEMP; other values, other accounts and layout 0 unchanged");
    }
    char overflow[2048];memset(overflow,'x',sizeof(overflow)-1);overflow[sizeof(overflow)-1]=0;
    assert(!setenv("CIUKI_UNINSTALL_DIR",overflow,1));
    expanded="%CIUKI_UNINSTALL_DIR%";wn=strlen(expanded);
    for(size_t i=0;i<=wn;i++){wide[2*i]=(uint8_t)expanded[i];wide[2*i+1]=0;}
    assert(!wr_put(&server,fixture_key,"UninstallString",2,wide,(uint32_t)(wn+1)*2));
    assert(ciuki_win32_uninstall_run("fixture")==-EOVERFLOW);
    /* fx-inst-engines: an unquoted UninstallString with spaces runs as
     * CreateProcess(NULL, line) runs it: the documented split search, first
     * existing file (".exe" appended to a name without one), rest = arguments. */
    value(fixture_key,"UninstallString","C:\\Program Files\\unsafe.exe /x");
    assert(ciuki_win32_uninstall_run("fixture")==-ENOENT); /* reread; no candidate exists */
    char spaced[260],spaced_file[300],first[300];
    snprintf(spaced,sizeof(spaced),"%s/Program Files",dir);assert(!mkdir(spaced,0700));
    snprintf(spaced,sizeof(spaced),"%s/Program Files/Setup Generator",dir);assert(!mkdir(spaced,0700));
    snprintf(spaced_file,sizeof(spaced_file),"%s/uninstall.exe",spaced);file(spaced_file,pe,sizeof(pe));
    snprintf(command,sizeof(command),"%s",spaced_file);value(fixture_key,"UninstallString",command);
    launches=0;assert(ciuki_win32_uninstall_run("fixture")==123 && launches==1);
    assert(kind==DESK_W32_PE && !strcmp(launched.target,spaced_file) && !launched.arguments[0]);
    snprintf(command,sizeof(command),"%s/Program Files/Setup Generator/uninstall  /log x.log",dir);
    value(fixture_key,"UninstallString",command);
    assert(ciuki_win32_uninstall_run("fixture")==123);  /* ".exe" appended to the extensionless word */
    assert(!strcmp(launched.target,spaced_file) && !strcmp(launched.arguments,"/log x.log"));
    snprintf(first,sizeof(first),"%s/Program.exe",dir);file(first,pe,sizeof(pe));
    assert(ciuki_win32_uninstall_run("fixture")==123);  /* Windows' order: the shortest existing name wins */
    assert(!strcmp(launched.target,first) && !strncmp(launched.arguments,"Files/Setup Generator/uninstall",31));
    assert(!unlink(first) && !unlink(spaced_file) && !rmdir(spaced));
    snprintf(spaced,sizeof(spaced),"%s/Program Files",dir);assert(!rmdir(spaced));
    puts("PASS unquoted UninstallString: CreateProcess split search, .exe appended, first existing name");
    /* fx-inst-msi: a Windows Installer product's entry (Wine 10.0 MSI
     * ACTION_RegisterProduct): UninstallString REG_EXPAND_SZ stored without
     * a terminator stays listed; Remove runs MSIEXEC.EXE /X{ProductCode}. */
    const char *code="{C10C1000-0029-4000-8000-000000000001}";
    struct wr_key *product=fixture(code,"Ciuki MSI Fixture","");
    const char *maintenance="MsiExec.exe /I{C10C1000-0029-4000-8000-000000000001}";wn=strlen(maintenance);
    for(size_t i=0;i<wn;i++){wide[2*i]=(uint8_t)maintenance[i];wide[2*i+1]=0;}
    assert(!wr_put(&server,product,"UninstallString",2,wide,(uint32_t)wn*2));
    assert(!wr_put(&server,product,"WindowsInstaller",4,one,4));
    struct desk_uninstall_entry all[64];count=ciuki_win32_uninstall_list(all,64);found=0;
    for(int i=0;i<count;i++)if(!strcmp(all[i].key,code)){assert(!strcmp(all[i].command,maintenance));found=1;}
    assert(found);
    unsigned before=launches;assert(ciuki_win32_uninstall_run(code)==-ENOENT && launches==before); /* no MSIEXEC.EXE on the host */
    puts("PASS fx-inst-msi: unterminated MSI UninstallString listed; Remove resolves MSIEXEC.EXE /X{ProductCode}");
    malformed=1;assert(ciuki_win32_uninstall_list(list,32)==-EINVAL);malformed=0;
    unavailable=1;assert(ciuki_win32_uninstall_registered("fixture")==-EPIPE);assert(ciuki_win32_uninstall_list(list,32)==-EPIPE);assert(desk_w32_flush()==-EPIPE);unavailable=0;
    assert(!desk_w32_flush());assert(!desk_w32_ready());
    unavailable=1;assert(desk_w32_ready()==-EPIPE);unavailable=0;wr_destroy(&server);
    puts("PASS uninstall RPC: four fields, 32 record bound, malformed/unavailable endpoint, path validation, flush");
}
static unsigned spawned,records;
static int fail_spawn;
static int spawn(void *ctx){assert(ctx==&spawned);spawned++;return fail_spawn ? fail_spawn : (int)(100+spawned);}
static void record(void *ctx,const char *text,int pid,uint64_t ns)
{assert(ctx==&spawned);assert(strstr(text,"[win32] w32srv"));if(pid>0)assert(ns<=2000000000ull);records++;}
static void supervision(void)
{
    struct desk_w32_supervisor s={0};struct desk_w32_supervisor_ops o={spawn,record,&spawned};
    desk_w32_supervise(&s,&o,0);assert(s.pid==101 && s.starts==1);
    assert(!desk_w32_service_exited(&s,&o,999,9,10));
    assert(desk_w32_service_exited(&s,&o,101,11,10));
    desk_w32_supervise(&s,&o,1000010);assert(s.pid==102 && records==1);
    assert(desk_w32_service_exited(&s,&o,102,9,1000020));
    fail_spawn=-EIO;desk_w32_supervise(&s,&o,1000020);assert(!s.pid);
    unsigned before=spawned;desk_w32_supervise(&s,&o,1000021);assert(spawned==before);
    fail_spawn=0;desk_w32_supervise(&s,&o,101000020);assert(s.pid && s.starts==3);
    s.stopping=1;s.pid=0;before=spawned;desk_w32_supervise(&s,&o,2000000000);assert(spawned==before);
    puts("PASS supervision: crash/SIGKILL records, 1 ms replay recovery, bounded retry, shutdown suppression");
}
/* q3crash 2026-10-25: a server exiting with code 1 at once (registration
 * refused) is not respawned in a tight loop; crashes after service are. */
static unsigned deferrals;static uint64_t last_delay;
static void backoff_record(void *ctx,const char *text,int pid,uint64_t ns)
{assert(ctx==&spawned && pid>0);if(strstr(text,"deferred")){deferrals++;last_delay=ns;}else assert(strstr(text,"[win32] w32srv restart"));}
static void backoff(void)
{
    struct desk_w32_supervisor s={0};struct desk_w32_supervisor_ops o={spawn,backoff_record,&spawned};
    uint64_t now=0;desk_w32_supervise(&s,&o,now);assert(s.pid);
    uint32_t pid=s.pid;now+=5000000;assert(desk_w32_service_exited(&s,&o,pid,1<<8,now));
    assert(deferrals==1 && last_delay==250000000ull && s.retry_ns==now+250000000ull && s.rapid_exits==1);
    unsigned before=spawned;desk_w32_supervise(&s,&o,now+1000000);assert(!s.pid && spawned==before);
    now=s.retry_ns;desk_w32_supervise(&s,&o,now);assert(s.pid && spawned==before+1 && s.start_ns==now);
    const uint64_t expect[]={500000000ull,1000000000ull,2000000000ull,4000000000ull,5000000000ull,5000000000ull};
    for(unsigned i=0;i<6;i++){
        pid=s.pid;now+=1000000;assert(desk_w32_service_exited(&s,&o,pid,1<<8,now));
        assert(last_delay==expect[i] && s.retry_ns==now+expect[i]);
        before=spawned;desk_w32_supervise(&s,&o,now+expect[i]-1);assert(spawned==before);
        now=s.retry_ns;desk_w32_supervise(&s,&o,now);assert(s.pid);
    }
    /* A crash after 3 s of service restarts at once and resets the count. */
    pid=s.pid;now+=3000000000ull;assert(desk_w32_service_exited(&s,&o,pid,11,now));
    assert(s.retry_ns==now && !s.rapid_exits);desk_w32_supervise(&s,&o,now);assert(s.pid);
    /* Early crashes restart at once three times (f5-09b replay), then defer. */
    unsigned d0=deferrals;
    for(unsigned i=0;i<3;i++){pid=s.pid;now+=1000000;assert(desk_w32_service_exited(&s,&o,pid,9,now));assert(s.retry_ns==now && deferrals==d0);desk_w32_supervise(&s,&o,now);assert(s.pid);}
    pid=s.pid;now+=1000000;assert(desk_w32_service_exited(&s,&o,pid,9,now));assert(deferrals==d0+1 && s.rapid_exits==4 && s.retry_ns==now+2000000000ull);
    puts("PASS supervision back-off: refused start deferred 250 ms..5 s, crash after service immediate, fourth rapid crash deferred");
}
static void pending_start(void)
{
    struct desk_w32_supervisor s={0};struct desk_w32_supervisor_ops o={spawn,NULL,&spawned};
    fail_spawn=-EINPROGRESS;
    desk_w32_supervise(&s,&o,1);assert(!s.pid && !s.retry_ns && !s.starts && !s.rapid_exits);
    fail_spawn=-EAGAIN;
    desk_w32_supervise(&s,&o,2);assert(!s.pid && s.retry_ns==100000002 && !s.starts);
    uint64_t now=s.retry_ns;
    const uint64_t delays[]={250000000ull,500000000ull,1000000000ull,2000000000ull,4000000000ull,5000000000ull,5000000000ull};
    fail_spawn=-ECHILD;
    for(unsigned i=0;i<sizeof(delays)/sizeof(delays[0]);i++) {
        desk_w32_supervise(&s,&o,now);
        assert(!s.pid && s.starts==i+1 && s.rapid_exits==i+1 && s.retry_ns==now+delays[i]);
        unsigned before=spawned;desk_w32_supervise(&s,&o,s.retry_ns-1);assert(spawned==before);
        now=s.retry_ns;
    }
    fail_spawn=0;desk_w32_supervise(&s,&o,now);assert(s.pid);
    assert(desk_w32_service_exited(&s,&o,s.pid,11,now+3000000000ull) && !s.rapid_exits);
    puts("PASS fx-deskstall supervision: pending spawn does not back off; resource failure waits 100 ms; pre-publication death waits 250 ms..5 s; service resets count");
}
/* Codex review of wt/q3crash (P2) and re-review: --fresh-clients only on a
 * cold boot, decided by PID order (monotonic in a boot), never by ticks. */
static void fresh_clients(void)
{
    struct ciuki_proc_system sys={.version=CIUKI_PROC_VERSION,.size=sizeof(sys)};
    struct ciuki_proc_record r[4]={{.pid=1,.state=CIUKI_PROC_LIVE,.start_tick=0},
        {.pid=2,.state=CIUKI_PROC_LIVE,.start_tick=10},{.pid=3,.state=CIUKI_PROC_LIVE,.start_tick=20}};
    sys.records=3;assert(desk_w32_fresh_clients(&sys,r,2)==1);                 /* cold boot: PID 1, the desktop, its child */
    /* The survivor pid 6 and the replacement desktop pid 7 were published in
     * the same millisecond tick: the older PID keeps its identities. */
    r[1]=(struct ciuki_proc_record){.pid=7,.state=CIUKI_PROC_LIVE,.start_tick=10};
    r[2]=(struct ciuki_proc_record){.pid=6,.state=CIUKI_PROC_LIVE,.start_tick=10};
    assert(desk_w32_fresh_clients(&sys,r,7)==0);
    r[2].start_tick=5;assert(desk_w32_fresh_clients(&sys,r,7)==0);              /* older by tick too */
    r[2].start_tick=11;assert(desk_w32_fresh_clients(&sys,r,7)==0);             /* ticks are not consulted */
    r[2].state=CIUKI_PROC_STOPPING;assert(desk_w32_fresh_clients(&sys,r,7)==0);
    r[2].state=CIUKI_PROC_ZOMBIE;assert(desk_w32_fresh_clients(&sys,r,7)==1);  /* a zombie is not a surviving client */
    r[2]=(struct ciuki_proc_record){.pid=8,.state=CIUKI_PROC_LIVE,.start_tick=1};
    assert(desk_w32_fresh_clients(&sys,r,7)==1);                               /* a newer PID is this desktop's own child */
    assert(desk_w32_fresh_clients(&sys,r,9)==0);                               /* desktop absent: pid 7 and 8 predate pid 9 */
    /* Snapshot failures choose the non-destructive reconcile. */
    sys.version=CIUKI_PROC_VERSION+1;assert(desk_w32_fresh_clients(&sys,r,7)==0);
    sys.version=CIUKI_PROC_VERSION;
    assert(desk_w32_fresh_clients(NULL,r,7)==0 && desk_w32_fresh_clients(&sys,NULL,7)==0 && desk_w32_fresh_clients(&sys,r,1)==0);
    puts("PASS fresh clients: cold boot resets; an older live/stopping PID (same tick too) keeps identities; zombies reset; unusable snapshot keeps");
}
int main(int argc,char **argv)
{
    assert(argc==2);registry(argv[1]);supervision();backoff();pending_start();fresh_clients();
    uint8_t pe[68]={0};pe[0]='M';pe[1]='Z';pe[60]=64;memcpy(pe+64,"PE\0\0",4);
    char path[512];snprintf(path,sizeof(path),"%s/fixture.exe",argv[1]);file(path,pe,sizeof(pe));
    struct desk_launch_record r={.label="Fixture",.show=1};snprintf(r.target,sizeof(r.target),"%s",path);
    strcpy(r.arguments,"/remove \"keep spaces\"");assert(ciuki_win32_shell_launch(&r)==123 && kind==DESK_W32_PE);
    assert(!strcmp(launched.arguments,r.arguments));
    file(path,(const uint8_t *)"\177ELF",4);assert(ciuki_win32_shell_launch(&r)==123 && kind==DESK_W32_ELF);
    file(path,(const uint8_t *)"MZ",2);assert(ciuki_win32_shell_launch(&r)==123 && kind==DESK_W32_DOS);
    r.target[0]=0;assert(ciuki_win32_shell_launch(&r)==-EINVAL);
    char native[260];assert(desk_w32_native_path("",native,sizeof(native))==-EINVAL);assert(!desk_w32_native_path("C:\\Program Files\\a.exe",native,sizeof(native)));
    assert(!strcmp(native,"/Program Files/a.exe"));assert(!desk_w32_native_path("D:\\a.exe",native,sizeof(native)) && !strcmp(native,"/mnt/d/a.exe"));
    /* fx-autorun: launch routing for Run, Files, shortcuts and AutoPlay
     * (exe_kind.h, Wine get_image_params): PE and 16-bit Windows NE go to the
     * Win32 personality (the kernel then runs the IS5 bootstrap or refuses);
     * every other MZ, .com and .bat goes to the DOS Box. */
    uint8_t image[256];
    #define HEADER(lfanew,sig,os) do { memset(image,0,sizeof(image));image[0]='M';image[1]='Z';image[60]=(uint8_t)(lfanew); \
        memcpy(image+(lfanew),sig,strlen(sig)==2?2:4);if(os)image[(lfanew)+0x36]=(os); } while(0)
    snprintf(path,sizeof(path),"%s/SETUP.EXE",argv[1]);
    HEADER(128,"NE",2);file(path,image,sizeof(image));assert(desk_w32_identify(path)==DESK_W32_PE);   /* IS5 stub / Windows 3.x */
    snprintf(r.target,sizeof(r.target),"%s",path);r.arguments[0]=0;
    assert(ciuki_win32_shell_launch(&r)==123 && kind==DESK_W32_PE && !strcmp(launched.target,path));
    HEADER(128,"NE",1);file(path,image,sizeof(image));assert(desk_w32_identify(path)==DESK_W32_DOS);  /* OS/2 NE */
    HEADER(128,"NE",5);file(path,image,sizeof(image));assert(desk_w32_identify(path)==DESK_W32_DOS);  /* BOSS: DOS in Wine */
    HEADER(128,"LE",0);file(path,image,sizeof(image));assert(desk_w32_identify(path)==DESK_W32_DOS);  /* DOS/4GW */
    HEADER(128,"LX",0);file(path,image,sizeof(image));assert(desk_w32_identify(path)==DESK_W32_DOS);
    HEADER(128,"PE\0\0",0);file(path,image,sizeof(image));assert(desk_w32_identify(path)==DESK_W32_PE);
    HEADER(128,"NE",2);file(path,image,128+0x30);assert(desk_w32_identify(path)==DESK_W32_DOS);  /* truncated NE header */
    memset(image,0,sizeof(image));image[0]='M';image[1]='Z';file(path,image,sizeof(image));assert(desk_w32_identify(path)==DESK_W32_DOS); /* e_lfanew 0 */
    HEADER(32,"PE\0\0",0);file(path,image,sizeof(image));assert(desk_w32_identify(path)==DESK_W32_DOS); /* below 64: kernel refuses PE there */
    image[60]=0;image[61]=0x10;file(path,image,sizeof(image));assert(desk_w32_identify(path)==DESK_W32_DOS); /* past EOF */
    snprintf(path,sizeof(path),"%s/GAME.COM",argv[1]);file(path,(const uint8_t *)"\xeb\xfe",2);assert(desk_w32_identify(path)==DESK_W32_DOS);
    snprintf(path,sizeof(path),"%s/INSTALL.BAT",argv[1]);file(path,(const uint8_t *)"@echo off\r\n",11);assert(desk_w32_identify(path)==DESK_W32_DOS);
    #undef HEADER
    char windows[260];
    assert(!desk_w32_windows_path("/mnt/d/SETUP.EXE",windows,sizeof(windows)) && !strcmp(windows,"D:\\SETUP.EXE"));
    assert(!desk_w32_windows_path("/mnt/e/Sub Dir/a.exe",windows,sizeof(windows)) && !strcmp(windows,"E:\\Sub Dir\\a.exe"));
    assert(!desk_w32_windows_path("/Program Files/x.exe",windows,sizeof(windows)) && !strcmp(windows,"C:\\Program Files\\x.exe"));
    assert(!desk_w32_windows_path("/mnt/data/x.exe",windows,sizeof(windows)) && !strcmp(windows,"C:\\mnt\\data\\x.exe"));
    assert(!desk_w32_windows_path("d:\\AUTORUN.EXE",windows,sizeof(windows)) && !strcmp(windows,"D:\\AUTORUN.EXE"));
    assert(desk_w32_windows_path("relative.exe",windows,sizeof(windows))==-EINVAL);
    assert(desk_w32_windows_path("/mnt/d/SETUP.EXE",windows,8)==-ENAMETOOLONG);
    assert(launches==7 && calls>0);puts("PASS shell launch: PE, ELF and DOS content classification; NE Windows to Win32, OS/2 NE, LE/LX, COM and BAT to DOS (fx-autorun); exact bounded record and path translation");
    return 0;
}
