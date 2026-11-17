/* Authored IS5-style DDE/COM producers and fresh-process link consumers.
 * The Python driver round-trips these exact bytes through production FAT.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "host.h"
#include "../../../../apps/w32srv/shell.h"
#include "../../../../apps/desktop/shell_link.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct link;
struct interface { const void *const *vt; struct link *owner; };
struct factory { const void *const *vt; ULONG refs; };
#define CALL(i,n,t) ((t)(i)->vt[n])
static SHELL_GUID guid(DWORD a) { return (SHELL_GUID){.a=a,.d={0xc0,0,0,0,0,0,0,0x46}}; }
static const char *folders[]={"E:\\Sierra\\Half-Life","E:\\Sierra Games\\Half-Life"};
static const char *arguments="-game valve -console +map \"test map\"";
extern void host_registry_reboot(void);
extern unsigned host_spawn_failures;
extern DWORD host_spawn_error;
extern char host_last_environment[4096];
extern LONG RegCreateKeyA(DWORD,const char *,DWORD *);
extern LONG RegSetValueExA(DWORD,const char *,DWORD,DWORD,const void *,DWORD);
extern LONG RegOpenKeyA(DWORD,const char *,DWORD *);
extern LONG RegQueryValueExA(DWORD,const char *,DWORD *,DWORD *,void *,DWORD *);
extern LONG RegDeleteValueA(DWORD,const char *);
extern LONG RegCloseKey(DWORD);
static void registry_launch(void)
{
    const char *key="Software\\Valve\\Half-Life",*folder=folders[1];
    for(unsigned i=0;i<2;i++) {
        DWORD h;assert(!RegCreateKeyA(0x80000001u+i,key,&h));
        assert(!RegSetValueExA(h,"InstallPath",0,1,folder,(DWORD)strlen(folder)+1));assert(!RegCloseKey(h));
    }
    const char *application="Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\hl.exe";
    const char *target="E:\\Sierra Games\\Half-Life\\hl.exe";
    host_registry(application,"","\"E:\\Sierra Games\\Half-Life\\hl.exe\"");
    host_registry(application,"Path","E:\\Sierra Games\\Half-Life;E:\\Sierra Games\\Half-Life\\bin");
    host_registry("Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\HalfLifeFixture","UninstallString","\"E:\\Sierra Games\\Half-Life\\uninstall.exe\" /remove");
    host_registry_reboot();
    for(unsigned i=0;i<2;i++) {
        DWORD h,type=0,n=260;char text[260];assert(!RegOpenKeyA(0x80000001u+i,key,&h));
        assert(!RegQueryValueExA(h,"InstallPath",0,&type,text,&n) && type==1 && !strcmp(text,folder));assert(!RegCloseKey(h));
    }
    DWORD h,type=0,n=260;char text[260];assert(!RegOpenKeyA(0x80000002u,"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\HalfLifeFixture",&h));
    assert(!RegQueryValueExA(h,"UninstallString",0,&type,text,&n) && strstr(text,"uninstall.exe\" /remove"));assert(!RegCloseKey(h));
    /* fx-installcompat: a bare name present in lpDirectory is started from
     * there, fully qualified, without App Paths (Wine shlexec.c
     * SHELL_FindExecutable); App Paths is exercised from a directory that
     * does not hold hl.exe, where the ordinary search fails. */
    {
        SHELL_EXECUTE run={.size=sizeof(run),.file="hl.exe",.parameters=arguments,.directory=folder,.show=1};
        assert(ShellExecuteExA(&run) && !strcmp(host_last_exe,target) && !host_last_environment[0]);
    }
    const char *elsewhere="C:\\WINDOWS";
    for(unsigned i=0;i<2;i++) {
        SHELL_EXECUTE run={.size=sizeof(run),.file=i?"hl":"hl.exe",.parameters=arguments,.directory=elsewhere,.show=1};
        host_spawn_failures=1;host_spawn_error=2;assert(ShellExecuteExA(&run));
        assert(!strcmp(host_last_exe,target));
        assert(strstr(host_last_environment,"KEEP=unchanged\n"));
        assert(strstr(host_last_environment,"PATH=E:\\Sierra Games\\Half-Life;E:\\Sierra Games\\Half-Life\\bin;C:\\WINDOWS;C:\\WINDOWS\\SYSTEM\n"));
    }
    unsigned spawned=host_spawned;
    SHELL_EXECUTE run={.size=sizeof(run),.file=target,.parameters=arguments,.directory=folder,.show=1};
    host_spawn_failures=1;host_spawn_error=2;assert(!ShellExecuteExA(&run) && GetLastError()==2 && host_spawned==spawned);
    run.file="hl.exe";run.directory=elsewhere;host_spawn_failures=1;host_spawn_error=5;
    assert(!ShellExecuteExA(&run) && GetLastError()==5 && host_spawned==spawned);
    assert(!RegOpenKeyA(0x80000002u,application,&h));assert(!RegDeleteValueA(h,"Path"));assert(!RegCloseKey(h));
    host_spawn_failures=1;host_spawn_error=2;assert(ShellExecuteExA(&run) && !host_last_environment[0]);
    host_registry(application,"","E:\\bad\"target.exe");spawned=host_spawned;
    host_spawn_failures=1;assert(!ShellExecuteExA(&run) && GetLastError()==13 && host_spawned==spawned);
    puts("PASS fx-hlfix HKCU/HKLM installer and Uninstall hive reboot; machine App Paths lookup, suffix, quotes, child PATH and refusals");
}
static int (*native_stat)(void *,const char *,int *,uint64_t *);
static int mapped_stat(void *ctx,const char *path,int *dir,uint64_t *size)
{
    char translated[1400];
    if(!strncmp(path,"/mnt/e/",7)) {
        assert(snprintf(translated,sizeof(translated),"%s/E/%s",host_root,path+7)<(int)sizeof(translated));
        path=translated;
    }
    return native_stat(ctx,path,dir,size);
}
static void object(struct interface **link,struct interface **persist)
{
    SHELL_GUID cls=guid(0x21401),fid=guid(1),iid=guid(0x214ee),pid=guid(0x10b);
    struct factory *factory=0;
    assert(!DllGetClassObject(&cls,&fid,(void **)&factory));
    assert(!CALL(factory,3,HRESULT(*)(struct factory *,void *,const SHELL_GUID *,void **))(factory,0,&iid,(void **)link));
    CALL(factory,2,ULONG(*)(struct factory *))(factory);
    assert(!CALL(*link,0,HRESULT(*)(struct interface *,const SHELL_GUID *,void **))(*link,&pid,(void **)persist));
}
static void release(struct interface *link,struct interface *persist)
{
    assert(CALL(persist,2,ULONG(*)(struct interface *))(persist)==1);
    assert(!CALL(link,2,ULONG(*)(struct interface *))(link));
}
static void filename(unsigned n,char path[260]) { snprintf(path,260,"C:\\WINDOWS\\Start Menu\\Programs\\Sierra\\Link%u.lnk",n); }
int main(int argc,char **argv)
{
    assert(argc==4);host_init(argv[1]);
    assert(shell_mkdirs("C:\\WINDOWS\\Start Menu\\Programs\\Sierra"));
    struct wr_server registry;struct wr_io io;struct ws_fs fs;
    char programs[1400],windows[1400],hives[1400];
    snprintf(windows,sizeof(windows),"%s/C/WINDOWS",host_root);
    snprintf(programs,sizeof(programs),"%s/Start Menu/Programs",windows);
    assert(shell_mkdirs("C:\\DDEHives"));snprintf(hives,sizeof(hives),"%s/C/DDEHives",host_root);
    wr_posix_io(&io,hives);assert(wr_init(&registry,&io,0));
    ws_posix_fs(&fs);native_stat=fs.stat;fs.stat=mapped_stat;
    struct ws_config config={programs,windows};struct ws_shell *shell=ws_create(&fs,&config,&registry);assert(shell);
    for(unsigned k=0;k<2;k++) {
        assert(shell_mkdirs(folders[k]));
        char target[260];assert(shell_join(target,folders[k],"hl.exe"));host_put(target,"MZ authored hlfix fixture");
        for(unsigned route=0;route<2;route++) {
            unsigned index=k*2+route;char path[260];filename(index,path);WCHAR wide[260];assert(shell_wide(path,wide,260));
            if(!strcmp(argv[2],"create")) {
                if(!route) {
                    char command[2048];unsigned executed=0;
                    snprintf(command,sizeof(command),"[CreateGroup(Sierra)][AddItem(%s %s,Link%u,\"%s\",2,,,\"%s\",0,0)]",target,arguments,index,target,folders[k]);
                    assert(ws_progman_execute(shell,77,command,&executed)==WS_DDE_FACK && executed==2);
                } else {
                    struct interface *link,*persist;object(&link,&persist);
                    assert(!CALL(link,20,HRESULT(*)(struct interface *,const char *))(link,target));
                    assert(!CALL(link,9,HRESULT(*)(struct interface *,const char *))(link,folders[k]));
                    assert(!CALL(link,11,HRESULT(*)(struct interface *,const char *))(link,arguments));
                    assert(!CALL(link,17,HRESULT(*)(struct interface *,const char *,int))(link,target,2));
                    assert(!CALL(persist,6,HRESULT(*)(struct interface *,const WCHAR *,BOOL))(persist,wide,1));
                    release(link,persist);
                }
            } else {
                assert(!strcmp(argv[2],"verify"));
                char source[1400];snprintf(source,sizeof(source),"%s/Link%u.lnk",argv[3],index);
                FILE *f=fopen(source,"rb");assert(f);uint8_t bytes[4096];size_t n=fread(bytes,1,sizeof(bytes),f);assert(!ferror(f) && !fclose(f));
                struct desk_launch_record record;assert(desk_link_decode(bytes,(unsigned)n,&record));
                assert(!strcmp(record.target,target) && !strcmp(record.directory,folders[k]) && !strcmp(record.arguments,arguments));
                assert(!strcmp(record.icon,target) && record.icon_index==2);
                HANDLE h=CreateFileA(path,0x40000000u,0,0,2,128,0);DWORD written;
                assert(h!=K32_INVALID && WriteFile(h,bytes,(DWORD)n,&written,0) && written==n && CloseHandle(h));
                struct interface *link,*persist;object(&link,&persist);
                assert(!CALL(persist,5,HRESULT(*)(struct interface *,const WCHAR *,DWORD))(persist,wide,0));
                assert(!CALL(link,19,HRESULT(*)(struct interface *,HANDLE,DWORD))(link,0,1)); /* SLR_NO_UI */
                char resolved[260],cwd[260],tail[1024];int icon;
                assert(!CALL(link,3,HRESULT(*)(struct interface *,char *,int,void *,DWORD))(link,resolved,260,0,0) && !strcmp(resolved,target));
                assert(!CALL(link,8,HRESULT(*)(struct interface *,char *,int))(link,cwd,260) && !strcmp(cwd,folders[k]));
                assert(!CALL(link,10,HRESULT(*)(struct interface *,char *,int))(link,tail,1024) && !strcmp(tail,arguments));
                assert(!CALL(link,16,HRESULT(*)(struct interface *,char *,int,int *))(link,resolved,260,&icon) && !strcmp(resolved,target) && icon==2);
                SHELL_EXECUTE run={.size=sizeof(run),.file=target,.parameters=tail,.directory=cwd,.show=1};
                assert(ShellExecuteExA(&run));char expected[1600];snprintf(expected,sizeof(expected),"\"%s\" %s",target,arguments);
                assert(!strcmp(host_last_exe,target) && !strcmp(host_last_command,expected));
                release(link,persist);
            }
        }
    }
    ws_destroy(shell);wr_destroy(&registry);
    if(!strcmp(argv[2],"verify"))registry_launch();
    host_finish();
    puts("PASS IS5-style E: DDE/IShellLink fields and fresh-object SLR_NO_UI/launch command");return 0;
}
