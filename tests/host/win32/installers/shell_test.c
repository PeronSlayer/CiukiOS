#define _POSIX_C_SOURCE 200809L
/* Round-trip with the independent production desktop decoder.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "host.h"
#include "../../launch_switch.h"
#include "../../../../apps/desktop/shell_link.h"
#include "../../../../apps/libdeskui/iconx.h"
#include <assert.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
struct link;
struct interface {const void *const *vt;struct link *owner;};
struct factory {const void *const *vt;ULONG refs;};
#define METHOD(i,n,type) ((type)(i)->vt[n])
static SHELL_GUID guid(DWORD a){return (SHELL_GUID){.a=a,.d={0xc0,0,0,0,0,0,0,0x46}};}
extern BOOL SHGetSpecialFolderPathW(HANDLE,WCHAR *,int,BOOL);
extern HRESULT SHGetFolderPathW(HANDLE,int,HANDLE,DWORD,WCHAR *);
extern LONG RegOpenKeyA(DWORD,const char *,DWORD *);
extern LONG RegQueryValueExA(DWORD,const char *,DWORD *,DWORD *,void *,DWORD *);
extern LONG RegCloseKey(DWORD);
static void recent_sendto(void){
  const char *names[]={"Recent","SendTo"};
  const char *paths[]={"C:\\WINDOWS\\Recent","C:\\WINDOWS\\SendTo"};
  for(unsigned i=0;i<2;i++){
    char a[260];WCHAR w[260];
    assert(SHGetSpecialFolderPathA(0,a,8+(int)i,0) && !strcmp(a,paths[i]));
    assert(GetFileAttributesA(a)==~0u); /* Retrieval alone never creates. */
    assert(!SHGetFolderPathW(0,0x8008+(int)i,0,0,w) && shell_ansi(w,a,260) && !strcmp(a,paths[i]));
    assert(GetFileAttributesA(a)&16);
    assert(SHGetSpecialFolderPathW(0,w,8+(int)i,1) && shell_ansi(w,a,260) && !strcmp(a,paths[i]));
    for(unsigned root=0;root<2;root++)for(unsigned user=0;user<2;user++){
      char key[160],value[260];DWORD h,type=0,n=sizeof(value);
      snprintf(key,sizeof(key),"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\%sShell Folders",user?"User ":"");
      assert(!RegOpenKeyA(0x80000002u-root,key,&h));
      assert(!RegQueryValueExA(h,names[i],0,&type,value,&n) && type==1 && !strcmp(value,paths[i]));
      assert(!RegCloseKey(h));
    }
  }
  puts("PASS Recent/SendTo A/W paths, create flag and matching initial registry defaults");
}
static void folder_identifiers(void){
  /* The exact 9x NSIS route: current-user CSIDL, with/without CREATE,
   * PIDL -> ANSI path, and task-allocator ownership. */
  const unsigned ids[]={0,2,8,9,16,23,25,31};
  for(unsigned i=0;i<sizeof(ids)/sizeof(*ids);i++){
    char expected[260],actual[260];WCHAR wide[260];void *pidl=0;
    assert(SHGetSpecialFolderPathA(0,expected,(int)ids[i],0));
    assert(!SHGetSpecialFolderLocation(0,(int)ids[i]|0x8000,&pidl) && pidl);
    assert(SHGetPathFromIDListA(pidl,actual) && !strcmp(actual,expected));
    assert(SHGetPathFromIDListW(pidl,wide) && shell_ansi(wide,actual,260) && !strcmp(actual,expected));
    /* The list consists of counted SHITEMIDs followed by a zero WORD. */
    const uint8_t *p=pidl;unsigned total=0;
    while(w32_u16(p)){unsigned n=w32_u16(p);assert(n>=3 && n<=1024 && total+n<1024);p+=n;total+=n;}
    if(ids[i]==16){
      assert(total>45 && ((uint8_t *)pidl)[2]==0x1f && ((uint8_t *)pidl)[22]==0x23);
      /* Malformed filesystem item must not become a traversal path. */
      uint8_t *folder=(uint8_t *)pidl+45;folder[14]='\\';
      assert(!SHGetPathFromIDListA(pidl,actual) && !actual[0]);
    }
    shell_free(pidl);
  }
  const unsigned unsupported[]={0x7e,255};
  for(unsigned i=0;i<sizeof(unsupported)/sizeof(*unsupported);i++){
    void *bad=(void *)1;assert(SHGetSpecialFolderLocation(0,(int)unsupported[i],&bad)<0 && !bad);
  }
  assert(SHGetSpecialFolderLocation(0,16,0)<0);
  char path[260]="sentinel";assert(!SHGetPathFromIDListA(0,path) && !path[0]);
  puts("PASS NSIS 9x desktop/programs PIDL paths, ownership and malformed identifiers");
}
static void cross_consumer_links(struct interface *link,struct interface *persist,const struct desk_launch_record *base)
{
  const char *path="C:\\WINDOWS\\Desktop\\Cross.lnk";WCHAR filename[260];assert(shell_wide(path,filename,260));
  for(unsigned version=3;version<=4;version++){
    struct desk_launch_record expected=*base,decoded;
    /* fx-areafix-life2: Close on exit (hotkey word bits 16-17) survives Load/Save. */
    expected.console=version==4 ? DESK_LINK_CONSOLE_KEEP : DESK_LINK_CONSOLE_CLOSE;
    if(version==4){
      expected.target_type=1;expected.target_dev=19;
      expected.target_ino=UINT64_C(0x1234567887654321);expected.target_size=UINT64_C(0x2345678998765432);
      expected.target_modified=-INT64_C(1234567890123);
    }
    uint8_t bytes[4096],saved[4096];unsigned n=desk_link_encode(&expected,bytes,sizeof(bytes));assert(n && bytes[7]=='0'+version);
    struct iconx_link icon;assert(!iconx_link_parse(bytes,n,&icon) && icon.ciuki);
    assert(!strcmp(icon.target,expected.target) && !strcmp(icon.icon,expected.icon) && !strcmp(icon.arguments,expected.arguments) && icon.icon_index==expected.icon_index);
    HANDLE h=CreateFileA(path,0x40000000u,0,0,2,128,0);DWORD wrote;assert(h!=K32_INVALID);
    assert(WriteFile(h,bytes,n,&wrote,0) && wrote==n && CloseHandle(h));
    assert(!METHOD(persist,5,HRESULT(*)(struct interface *,const WCHAR *,DWORD))(persist,filename,0));
    char target[260];int index;
    assert(!METHOD(link,3,HRESULT(*)(struct interface *,char *,int,void *,DWORD))(link,target,260,0,0) && !strcmp(target,expected.target));
    assert(!METHOD(link,16,HRESULT(*)(struct interface *,char *,int,int *))(link,target,260,&index) && !strcmp(target,expected.icon) && index==expected.icon_index);
    assert(!METHOD(persist,6,HRESULT(*)(struct interface *,const WCHAR *,BOOL))(persist,0,1));
    h=CreateFileA(path,0x80000000u,1,0,3,0,0);DWORD got;assert(h!=K32_INVALID);
    assert(ReadFile(h,saved,sizeof(saved),&got,0) && CloseHandle(h) && got==n && !memcmp(saved,bytes,n));
    assert(desk_link_decode(saved,got,&decoded) && !memcmp(&decoded,&expected,sizeof(decoded)));
    assert(!iconx_link_parse(saved,got,&icon) && !strcmp(icon.icon,expected.icon));
    /* Edits to other properties must retain the v4 identity on Save. */
    assert(!METHOD(link,11,HRESULT(*)(struct interface *,const char *))(link,"/edited \"two words\""));
    strcpy(expected.arguments,"/edited \"two words\"");
    assert(!METHOD(persist,6,HRESULT(*)(struct interface *,const WCHAR *,BOOL))(persist,0,1));
    h=CreateFileA(path,0x80000000u,1,0,3,0,0);assert(h!=K32_INVALID);
    assert(ReadFile(h,saved,sizeof(saved),&got,0) && CloseHandle(h));
    assert(desk_link_decode(saved,got,&decoded) && !memcmp(&decoded,&expected,sizeof(decoded)));
    assert(!iconx_link_parse(saved,got,&icon) && !strcmp(icon.arguments,expected.arguments));
    /* Truncated headers/strings, a bad identity type and oversized strings
     * fail all three consumers and leave the loaded object untouched. */
    const unsigned cuts[]={39,40,71,n-1};
    for(unsigned bad=0;bad<6;bad++){
      unsigned size=bad<4 ? cuts[bad] : n;memcpy(saved,bytes,n);
      if(bad==4){if(version==3)continue;desk_link_put32(saved+68,4);}
      if(bad==5)desk_link_put32(saved+20,0xffffffffu);
      assert(!desk_link_decode(saved,size,&decoded) && iconx_link_parse(saved,size,&icon)<0);
      h=CreateFileA(path,0x40000000u,0,0,2,128,0);assert(h!=K32_INVALID);
      assert(WriteFile(h,saved,size,&wrote,0) && wrote==size && CloseHandle(h));
      assert(METHOD(persist,5,HRESULT(*)(struct interface *,const WCHAR *,DWORD))(persist,filename,0)<0);
      assert(!METHOD(link,3,HRESULT(*)(struct interface *,char *,int,void *,DWORD))(link,target,260,0,0) && !strcmp(target,base->target));
    }
    /* Replacing the executable invalidates its previous local identity. */
    assert(!METHOD(link,20,HRESULT(*)(struct interface *,const char *))(link,"C:\\Games\\Other.exe"));
    assert(!METHOD(persist,6,HRESULT(*)(struct interface *,const WCHAR *,BOOL))(persist,0,1));
    h=CreateFileA(path,0x80000000u,1,0,3,0,0);assert(h!=K32_INVALID);
    assert(ReadFile(h,saved,sizeof(saved),&got,0) && CloseHandle(h));
    assert(desk_link_decode(saved,got,&decoded) && !decoded.target_type && !strcmp(decoded.target,"C:\\Games\\Other.exe"));
  }
  assert(DeleteFileA(path));
  puts("PASS CIUKLNK3/v4 desktop -> Win32 Load/Save -> desktop/iconx round trips: custom/target icons, full identity, edits and malformed records");
}
extern void W32API Sleep(DWORD);
static void slow_link_search(const char *pattern)
{ (void)pattern;Sleep(5); } /* Same modeled clock as DDE discovery. */
static void open_test_link(const WCHAR *name,struct interface **link,struct interface **persist)
{
  SHELL_GUID cls=guid(0x21401),fid=guid(1),iid=guid(0x214ee),pid=guid(0x10b);
  struct factory *factory=0;
  assert(!DllGetClassObject(&cls,&fid,(void **)&factory));
  assert(!METHOD(factory,3,HRESULT(*)(struct factory *,void *,const SHELL_GUID *,void **))(factory,0,&iid,(void **)link));
  METHOD(factory,2,ULONG(*)(struct factory *))(factory);
  assert(!METHOD(*link,0,HRESULT(*)(struct interface *,const SHELL_GUID *,void **))(*link,&pid,(void **)persist));
  assert(!METHOD(*persist,5,HRESULT(*)(struct interface *,const WCHAR *,DWORD))(*persist,name,0));
}
static void close_test_link(struct interface *link,struct interface *persist)
{
  assert(METHOD(persist,2,ULONG(*)(struct interface *))(persist)==1);
  assert(!METHOD(link,2,ULONG(*)(struct interface *))(link));
}
static void automatic_link_persistence(void)
{
  assert(shell_mkdirs("C:\\AutoResolve"));
  host_put("C:\\AutoResolve\\old.exe","track this target");
  struct desk_launch_record original={.label="Persistent link",.target="C:\\AutoResolve\\old.exe",
    .arguments="--keep \"two words\"",.directory="C:\\AutoResolve",.icon="C:\\custom.ico",
    .show=7,.icon_index=-3,.hotkey=0x0646};
  uint8_t bytes[4096];unsigned size=desk_link_encode(&original,bytes,sizeof(bytes));assert(size);
  WCHAR name[260];assert(shell_wide("C:\\AutoResolve\\saved.lnk",name,260));
  const DWORD flags[]={1,9,13,5}; /* ordinary, NOUPDATE, UPDATE|NOUPDATE, UPDATE */
  for(unsigned k=0;k<4;k++){
    if(k)assert(MoveFileA("C:\\AutoResolve\\renamed.exe",original.target));
    HANDLE h=CreateFileA("C:\\AutoResolve\\saved.lnk",0x40000000u,0,0,2,128,0);DWORD n;
    assert(h!=K32_INVALID && WriteFile(h,bytes,size,&n,0) && n==size && CloseHandle(h));
    struct interface *link,*persist;open_test_link(name,&link,&persist);
    /* Establish identity, then test resolution of a genuinely loaded object. */
    assert(!METHOD(link,19,HRESULT(*)(struct interface *,HANDLE,DWORD))(link,0,1));
    assert(MoveFileA(original.target,"C:\\AutoResolve\\renamed.exe"));
    assert(!METHOD(link,19,HRESULT(*)(struct interface *,HANDLE,DWORD))(link,0,flags[k]));
    char target[260];
    assert(!METHOD(link,3,HRESULT(*)(struct interface *,char *,int,void *,DWORD))(link,target,260,0,0));
    assert(!strcmp(target,flags[k]&8?original.target:"C:\\AutoResolve\\renamed.exe"));
    if(k==0)assert(!METHOD(persist,4,HRESULT(*)(struct interface *))(persist));
    if(k==3)assert(METHOD(persist,4,HRESULT(*)(struct interface *))(persist)==1);
    close_test_link(link,persist); /* no explicit Save, including on release */
    open_test_link(name,&link,&persist);
    assert(!METHOD(link,3,HRESULT(*)(struct interface *,char *,int,void *,DWORD))(link,target,260,0,0));
    assert(!strcmp(target,k==3?"C:\\AutoResolve\\renamed.exe":original.target));
    close_test_link(link,persist);
    h=CreateFileA("C:\\AutoResolve\\saved.lnk",0x80000000u,1,0,3,0,0);
    assert(h!=K32_INVALID && ReadFile(h,bytes,sizeof(bytes),&n,0) && CloseHandle(h));
    struct desk_launch_record actual,expected=original;
    assert(desk_link_decode(bytes,n,&actual));
    if(k==3){
      strcpy(expected.target,"C:\\AutoResolve\\renamed.exe");
      expected.target_type=actual.target_type;expected.target_ino=actual.target_ino;
      expected.target_dev=actual.target_dev;expected.target_size=actual.target_size;
      expected.target_modified=actual.target_modified;assert(expected.target_type && expected.target_ino);
    }
    assert(!memcmp(&actual,&expected,sizeof(actual)));
    /* Start each variant from the identical v3 shortcut. */
    size=desk_link_encode(&original,bytes,sizeof(bytes));assert(size);
  }
  /* A missing link directory makes automatic persistence fail. Do not
   * report a successful durable repair or clear IsDirty on that error. */
  assert(shell_mkdirs("C:\\AutoResolve\\Links"));
  assert(MoveFileA("C:\\AutoResolve\\renamed.exe",original.target));
  HANDLE h=CreateFileA("C:\\AutoResolve\\Links\\saved.lnk",0x40000000u,0,0,2,128,0);DWORD n;
  assert(h!=K32_INVALID && WriteFile(h,bytes,size,&n,0) && n==size && CloseHandle(h));
  assert(shell_wide("C:\\AutoResolve\\Links\\saved.lnk",name,260));
  struct interface *link,*persist;open_test_link(name,&link,&persist);
  assert(!METHOD(link,19,HRESULT(*)(struct interface *,HANDLE,DWORD))(link,0,1));
  assert(MoveFileA(original.target,"C:\\AutoResolve\\renamed.exe"));
  assert(MoveFileA("C:\\AutoResolve\\Links","C:\\AutoResolve\\Hidden"));
  /* The POSIX adapter maps ENOENT (including missing parents) to 2. */
  assert(METHOD(link,19,HRESULT(*)(struct interface *,HANDLE,DWORD))(link,0,5)==(HRESULT)0x80070002u);
  assert(!METHOD(persist,4,HRESULT(*)(struct interface *))(persist));
  close_test_link(link,persist);
  assert(MoveFileA("C:\\AutoResolve\\Hidden","C:\\AutoResolve\\Links"));
  open_test_link(name,&link,&persist);char target[260];
  assert(!METHOD(link,3,HRESULT(*)(struct interface *,char *,int,void *,DWORD))(link,target,260,0,0));
  assert(!strcmp(target,original.target));close_test_link(link,persist);
  assert(DeleteFileA("C:\\AutoResolve\\Links\\saved.lnk") && RemoveDirectoryA("C:\\AutoResolve\\Links"));
  assert(DeleteFileA("C:\\AutoResolve\\saved.lnk") && DeleteFileA("C:\\AutoResolve\\renamed.exe"));
  assert(RemoveDirectoryA("C:\\AutoResolve"));
  puts("PASS fx-bc SLR_UPDATE persists across release/fresh Load without Save; ordinary Resolve/NOUPDATE preserve disk and all launch fields");
}
static void moved_links(struct interface *link,struct interface *persist)
{
  assert(shell_mkdirs("C:\\Tracking") && shell_mkdirs("E:\\Tracking"));
  host_put("C:\\Tracking\\Move.exe","track me");
  assert(!METHOD(link,20,HRESULT(*)(struct interface *,const char *))(link,"C:\\Tracking\\Move.exe"));
  WCHAR name[260];assert(shell_wide("C:\\Tracking\\Move.lnk",name,260));
  /* This is an existing object: Resolve establishes metadata before a move. */
  assert(!METHOD(link,19,HRESULT(*)(struct interface *,HANDLE,DWORD))(link,0,1));
  assert(!METHOD(persist,6,HRESULT(*)(struct interface *,const WCHAR *,BOOL))(persist,name,1));
  assert(!METHOD(persist,5,HRESULT(*)(struct interface *,const WCHAR *,DWORD))(persist,name,0));
  assert(MoveFileA("C:\\Tracking\\Move.exe","C:\\Tracking\\Renamed.exe"));
  char path[260];
  assert(METHOD(link,19,HRESULT(*)(struct interface *,HANDLE,DWORD))(link,0,0x11)<0);
  assert(!METHOD(link,19,HRESULT(*)(struct interface *,HANDLE,DWORD))(link,0,9));
  assert(!METHOD(link,3,HRESULT(*)(struct interface *,char *,int,void *,DWORD))(link,path,260,0,0));
  assert(!strcmp(path,"C:\\Tracking\\Move.exe")); /* NOUPDATE */
  assert(!METHOD(link,19,HRESULT(*)(struct interface *,HANDLE,DWORD))(link,0,5));
  assert(!METHOD(link,3,HRESULT(*)(struct interface *,char *,int,void *,DWORD))(link,path,260,0,0));
  assert(!strcmp(path,"C:\\Tracking\\Renamed.exe"));
  /* UPDATE must persist a loaded link itself. Reload without a client Save. */
  assert(!METHOD(persist,5,HRESULT(*)(struct interface *,const WCHAR *,DWORD))(persist,name,0));
  assert(!METHOD(link,3,HRESULT(*)(struct interface *,char *,int,void *,DWORD))(link,path,260,0,0));
  assert(!strcmp(path,"C:\\Tracking\\Renamed.exe"));
  assert(CopyFileA(path,"E:\\Tracking\\Renamed.exe",1) && DeleteFileA(path));
  assert(!METHOD(link,19,HRESULT(*)(struct interface *,HANDLE,DWORD))(link,0,5));
  assert(!METHOD(link,3,HRESULT(*)(struct interface *,char *,int,void *,DWORD))(link,path,260,0,0));
  assert(!strcmp(path,"E:\\Tracking\\Renamed.exe"));
  assert(CopyFileA(path,"C:\\Tracking\\Renamed.exe",1));
  assert(shell_mkdirs("C:\\Tracking\\Other") && CopyFileA(path,"C:\\Tracking\\Other\\Renamed.exe",1));
  assert(DeleteFileA(path));
  assert(METHOD(link,19,HRESULT(*)(struct interface *,HANDLE,DWORD))(link,0,1)<0 && GetLastError()==183);
  host_scan_hook=slow_link_search;
  assert(METHOD(link,19,HRESULT(*)(struct interface *,HANDLE,DWORD))(link,0,(1u<<16)|1)<0 && GetLastError()==1460);
  host_scan_hook=NULL;
  extern char host_link_selection[260];extern unsigned host_link_dialogs;
  unsigned dialogs=host_link_dialogs;host_cancel=1;
  assert(METHOD(link,19,HRESULT(*)(struct interface *,HANDLE,DWORD))(link,0,0x10)<0 && GetLastError()==1223 && host_link_dialogs==dialogs+1);
  host_cancel=0;strcpy(host_link_selection,"C:\\Tracking\\Renamed.exe");
  assert(!METHOD(link,19,HRESULT(*)(struct interface *,HANDLE,DWORD))(link,0,0x10));
  assert(!METHOD(link,3,HRESULT(*)(struct interface *,char *,int,void *,DWORD))(link,path,260,0,0) && !strcmp(path,host_link_selection));
  host_link_selection[0]=0;
  assert(DeleteFileA("C:\\Tracking\\Renamed.exe") && DeleteFileA("C:\\Tracking\\Other\\Renamed.exe") && RemoveDirectoryA("C:\\Tracking\\Other"));
  assert(DeleteFileA("C:\\Tracking\\Move.lnk"));
  assert(RemoveDirectoryA("C:\\Tracking") && RemoveDirectoryA("E:\\Tracking"));
  puts("PASS fx-bc IShellLink moved-target search: rename, cross-volume copy/delete, NOSEARCH, NOUPDATE, update, ambiguity and timeout");
}
/* fx-installers: IShellLink setters as installers call them, and the
 * SHGetFolderPath answers of Microsoft Learn. */
static void link_setters_and_folder_answers(void){
  SHELL_GUID cls=guid(0x21401),factory_id=guid(1),link_id=guid(0x214ee);
  struct factory *factory=0;struct interface *link=0;
  assert(!DllGetClassObject(&cls,&factory_id,(void **)&factory));
  assert(!METHOD(factory,3,HRESULT(*)(struct factory *,void *,const SHELL_GUID *,void **))(factory,0,&link_id,(void **)&link));
  assert(!METHOD(link,20,HRESULT(*)(struct interface *,const char *))(link,"\"C:\\Program Files\\Ciuki Fixture\\fixture.exe\""));
  char text[1100];
  assert(!METHOD(link,3,HRESULT(*)(struct interface *,char *,int,void *,DWORD))(link,text,260,0,0) && !strcmp(text,"C:\\Program Files\\Ciuki Fixture\\fixture.exe"));
  char long_text[201];memset(long_text,'d',200);long_text[200]=0;
  assert(!METHOD(link,7,HRESULT(*)(struct interface *,const char *))(link,long_text));
  assert(!METHOD(link,6,HRESULT(*)(struct interface *,char *,int))(link,text,sizeof(text)) && strlen(text)==63 && text[0]=='d');
  int show=0;
  assert(!METHOD(link,15,HRESULT(*)(struct interface *,int))(link,2));
  assert(!METHOD(link,14,HRESULT(*)(struct interface *,int *))(link,&show) && show==7);
  assert(!METHOD(link,15,HRESULT(*)(struct interface *,int))(link,5));
  assert(!METHOD(link,14,HRESULT(*)(struct interface *,int *))(link,&show) && show==1);
  METHOD(link,2,unsigned(*)(struct interface *))(link);
  char a[260];WCHAR w[260];
  assert(!SHGetFolderPathA(0,0,0,0,a) && !strcmp(a,"C:\\WINDOWS\\Desktop"));   /* CSIDL_DESKTOP */
  char favorites[260];assert(SHGetSpecialFolderPathA(0,favorites,6,0));RemoveDirectoryA(favorites);
  assert(SHGetFolderPathA(0,6,0,0,a)==1 && !a[0]);                                   /* S_FALSE */
  assert(SHGetFolderPathW(0,6,0,0,w)==(HRESULT)0x80004005u && !w[0]);               /* E_FAIL */
  puts("PASS fx-installers IShellLink quoted SetPath, long description, any SetShowCmd; SHGetFolderPath CSIDL_DESKTOP, A S_FALSE / W E_FAIL");
}
static void links(void){
  SHELL_GUID cls=guid(0x21401),factory_id=guid(1),link_id=guid(0x214ee),persist_id=guid(0x10b);
  struct factory *factory=0;struct interface *link=0,*persist=0;
  assert(!DllGetClassObject(&cls,&factory_id,(void **)&factory));
  assert(!METHOD(factory,3,HRESULT(*)(struct factory *,void *,const SHELL_GUID *,void **))(factory,0,&link_id,(void **)&link));
  assert(!METHOD(link,20,HRESULT(*)(struct interface *,const char *))(link,"C:\\Program Files\\Ciuki Fixture\\fixture.exe"));
  assert(!METHOD(link,7,HRESULT(*)(struct interface *,const char *))(link,"Fixture \x80"));
  assert(!METHOD(link,9,HRESULT(*)(struct interface *,const char *))(link,"C:\\Program Files\\Ciuki Fixture"));
  assert(!METHOD(link,11,HRESULT(*)(struct interface *,const char *))(link,"--title \"two words\""));
  assert(!METHOD(link,17,HRESULT(*)(struct interface *,const char *,int))(link,"C:\\Program Files\\Ciuki Fixture\\fixture.exe",-3));
  assert(!METHOD(link,15,HRESULT(*)(struct interface *,int))(link,3));
  uint16_t hotkey=0xffff;
  assert(!METHOD(link,12,HRESULT(*)(struct interface *,uint16_t *))(link,&hotkey) && !hotkey);
  assert(METHOD(link,12,HRESULT(*)(struct interface *,uint16_t *))(link,0)<0);
  assert(!METHOD(link,13,HRESULT(*)(struct interface *,uint16_t))(link,0x0646)); /* Ctrl+Alt+F */
  assert(METHOD(link,13,HRESULT(*)(struct interface *,uint16_t))(link,0x1046)<0);
  assert(METHOD(link,13,HRESULT(*)(struct interface *,uint16_t))(link,0x0600)<0);
  assert(!METHOD(link,12,HRESULT(*)(struct interface *,uint16_t *))(link,&hotkey) && hotkey==0x0646);
  assert(!METHOD(link,0,HRESULT(*)(struct interface *,const SHELL_GUID *,void **))(link,&persist_id,(void **)&persist));
  WCHAR filename[260];assert(shell_wide("C:\\WINDOWS\\Desktop\\Fixture.lnk",filename,260));
  extern unsigned host_file_model_us,host_file_barriers;
  unsigned before_us=host_file_model_us,before_barriers=host_file_barriers;
  assert(!METHOD(persist,6,HRESULT(*)(struct interface *,const WCHAR *,BOOL))(persist,filename,1));
  assert(host_file_model_us-before_us<50000 && host_file_barriers==before_barriers);
  printf("PASS fx-q3shortcut IShellLink Save model_us=%u barriers=0\n",host_file_model_us-before_us);
  HANDLE h=CreateFileA("C:\\WINDOWS\\Desktop\\Fixture.lnk",0x80000000,1,0,3,0,0);assert(h!=K32_INVALID);
  uint8_t bytes[4096];DWORD got;assert(ReadFile(h,bytes,sizeof(bytes),&got,0));CloseHandle(h);
  struct desk_launch_record expected={.label="Fixture \xe2\x82\xac",.target="C:\\Program Files\\Ciuki Fixture\\fixture.exe",.arguments="--title \"two words\"",.directory="C:\\Program Files\\Ciuki Fixture",.icon="C:\\Program Files\\Ciuki Fixture\\fixture.exe",.show=3,.icon_index=-3,.hotkey=0x0646},decoded;
  assert(desk_link_decode(bytes,got,&decoded));
  expected.target_type=decoded.target_type;expected.target_ino=decoded.target_ino;expected.target_dev=decoded.target_dev;
  expected.target_size=decoded.target_size;expected.target_modified=decoded.target_modified;
  assert(!memcmp(&expected,&decoded,sizeof(expected)));
  for(DWORD n=0;n<got;n++)assert(!desk_link_decode(bytes,n,&decoded));
  assert(!METHOD(persist,5,HRESULT(*)(struct interface *,const WCHAR *,DWORD))(persist,filename,0));
  assert(!METHOD(link,12,HRESULT(*)(struct interface *,uint16_t *))(link,&hotkey) && hotkey==0x0646);
  uint8_t encoded[4096];assert(desk_link_encode(&expected,encoded,sizeof(encoded))==got && !memcmp(bytes,encoded,got));
  struct desk_launch_record legacy=expected;legacy.target_type=0;legacy.target_ino=legacy.target_dev=legacy.target_size=legacy.target_modified=0;
  cross_consumer_links(link,persist,&legacy);
  moved_links(link,persist);
  assert(!METHOD(persist,5,HRESULT(*)(struct interface *,const WCHAR *,DWORD))(persist,filename,0));
  /* fx-areafix-life2: bits 16-17 of the hotkey word are Close on exit (0x10046: hotkey 0x0046,
   * close); value 3 and bit 18 stay invalid, as do bad hotkeys. */
  const DWORD keys[]={0x10046,0,0x0846,0x1046,0x0600,0x30046,0x40046};   /* the last accepted one has no console bits */
  for(unsigned k=0;k<sizeof(keys)/sizeof(*keys);k++){
    w32_put32(bytes+36,keys[k]);
    int acceptable=k<3;assert(desk_link_decode(bytes,got,&decoded)==acceptable);
    if(acceptable)assert(decoded.hotkey==(keys[k]&0xffffu) && decoded.console==keys[k]>>16);
    h=CreateFileA("C:\\WINDOWS\\Desktop\\Fixture.lnk",0x40000000u,0,0,2,128,0);assert(h!=K32_INVALID);
    DWORD wrote;assert(WriteFile(h,bytes,got,&wrote,0) && wrote==got);assert(CloseHandle(h));
    assert((METHOD(persist,5,HRESULT(*)(struct interface *,const WCHAR *,DWORD))(persist,filename,0)==0)==acceptable);
    if(acceptable)hotkey=(uint16_t)(keys[k]&0xffffu);
    uint16_t actual;assert(!METHOD(link,12,HRESULT(*)(struct interface *,uint16_t *))(link,&actual) && actual==hotkey);
  }
  assert(!METHOD(link,13,HRESULT(*)(struct interface *,uint16_t))(link,0));
  assert(!METHOD(link,12,HRESULT(*)(struct interface *,uint16_t *))(link,&hotkey) && !hotkey);
  assert(!METHOD(link,13,HRESULT(*)(struct interface *,uint16_t))(link,0x0646));
  WCHAR bad_file[260];assert(shell_wide("C:\\WINDOWS\\Desktop\\CloseError.lnk",bad_file,260));
  extern BOOL host_close_failure;
  host_close_failure=1;
  assert(METHOD(persist,6,HRESULT(*)(struct interface *,const WCHAR *,BOOL))(persist,bad_file,0)==(HRESULT)0x8007045du);
  assert(GetFileAttributesA("C:\\WINDOWS\\Desktop\\CloseError.lnk")==~0u);
  assert(!METHOD(persist,4,HRESULT(*)(struct interface *))(persist)); /* still dirty */
  host_full=1;
  assert(METHOD(persist,6,HRESULT(*)(struct interface *,const WCHAR *,BOOL))(persist,bad_file,0)==(HRESULT)0x80070070u);
  host_full=0;
  assert(!METHOD(persist,6,HRESULT(*)(struct interface *,const WCHAR *,BOOL))(persist,filename,1));
  char target[260];assert(!METHOD(link,3,HRESULT(*)(struct interface *,char *,int,void *,DWORD))(link,target,260,0,0));assert(!strcmp(target,expected.target));
  assert(METHOD(persist,2,ULONG(*)(struct interface *))(persist)==1);assert(METHOD(link,2,ULONG(*)(struct interface *))(link)==0);METHOD(factory,2,ULONG(*)(struct factory *))(factory);
  puts("PASS IShellLink / IPersistFile / desktop reader UTF-8 exact round-trip");
}
extern HANDLE ShellExecuteA(HANDLE,const char *,const char *,const char *,const char *,int);
extern HANDLE W32API ShellExecuteW(HANDLE,const WCHAR *,const WCHAR *,const WCHAR *,const WCHAR *,int);
static void operations(void){
  extern BOOL W32API IsUserAnAdmin(void);
  host_administrator=0;assert(!IsUserAnAdmin());host_administrator=1;assert(IsUserAnAdmin());
  assert(shell_mkdirs("C:\\Source Tree\\Child Folder"));assert(shell_mkdirs("C:\\Destination"));
  host_put("C:\\Source Tree\\Child Folder\\data.txt","authored installer data\n");
  host_put("C:\\other.txt","second file\n");
  assert(shell_mkdirs("C:\\Source Tree\\namespace-view"));
  host_put("C:\\Source Tree\\namespace-view\\keep.txt","shared sentinel");
  SHELL_FILEOP op={.operation=2,.from="C:\\Source Tree\0C:\\other.txt\0",.to="C:\\Destination\0",.flags=0x14};
  assert(!SHFileOperationA(&op) && !op.aborted);
  assert(GetFileAttributesA("C:\\Destination\\Source Tree\\Child Folder\\data.txt")!=~0u);
  assert(GetFileAttributesA("C:\\Destination\\Source Tree\\namespace-view")==~0u);
  SHELL_FILEOP alias={.operation=3,.from="C:\\Source Tree\\namespace-view\0",.flags=0x14};
  assert(SHFileOperationA(&alias)==5);
  alias.flags=0x54;assert(SHFileOperationA(&alias)==5); /* FOF_ALLOWUNDO */
  assert(GetFileAttributesA("C:\\Source Tree\\namespace-view\\keep.txt")!=~0u);
  assert(DeleteFileA("C:\\Source Tree\\namespace-view\\keep.txt"));
  assert(RemoveDirectoryA("C:\\Source Tree\\namespace-view"));
  op=(SHELL_FILEOP){.operation=2,.from="C:\\other.txt\0",.to="D:\\read-only.txt\0",.flags=0x14};assert(SHFileOperationA(&op)==5);
  host_full=1;op.to="C:\\full.txt\0";assert(SHFileOperationA(&op)==112);host_full=0;
  /* fx-installers: the question comes only before replacing an existing file. */
  host_cancel=1;op.flags=0;op.to="C:\\Destination\0";assert(!SHFileOperationA(&op) && op.aborted);
  op.to="C:\\fresh.txt\0";op.aborted=0;op.flags=4;assert(!SHFileOperationA(&op) && !op.aborted && GetFileAttributesA("C:\\fresh.txt")!=~0u);
  host_cancel=0;assert(DeleteFileA("C:\\fresh.txt"));
  /* Wildcards in the file-name position and read-only files (CD installs):
   * an uninstaller's FO_DELETE of "...\\*.*" with FOF_NOCONFIRMATION|FOF_SILENT. */
  assert(shell_mkdirs("C:\\Game\\Maps"));host_put("C:\\Game\\a.dat","a");host_put("C:\\Game\\b.dat","b");
  host_put("C:\\Game\\Maps\\m1.map","m");assert(SetFileAttributesA("C:\\Game\\b.dat",1) && (GetFileAttributesA("C:\\Game\\b.dat")&1));
  assert(SetFileAttributesA("C:\\Game\\Maps\\m1.map",1));
  op=(SHELL_FILEOP){.operation=3,.from="C:\\Game\\*.dat\0",.flags=0x14};assert(!SHFileOperationA(&op));
  assert(GetFileAttributesA("C:\\Game\\a.dat")==~0u && GetFileAttributesA("C:\\Game\\b.dat")==~0u && GetFileAttributesA("C:\\Game\\Maps")!=~0u);
  host_put("C:\\Game\\c.txt","c");
  op=(SHELL_FILEOP){.operation=3,.from="C:\\Game\\*.*\0",.flags=0x94};assert(!SHFileOperationA(&op)); /* FOF_FILESONLY */
  assert(GetFileAttributesA("C:\\Game\\c.txt")==~0u && GetFileAttributesA("C:\\Game\\Maps\\m1.map")!=~0u);
  op=(SHELL_FILEOP){.operation=3,.from="C:\\Game\\*.*\0",.flags=0x14};assert(!SHFileOperationA(&op));
  assert(GetFileAttributesA("C:\\Game\\Maps")==~0u && RemoveDirectoryA("C:\\Game"));
  op=(SHELL_FILEOP){.operation=3,.from="C:\\Absent\\*.*\0",.flags=0x14};assert(SHFileOperationA(&op)==3 || !SHFileOperationA(&op));
  puts("PASS fx-installers SHFileOperation: wildcards, FOF_FILESONLY, read-only files deleted, question only before replacing");
  {
    /* fx-inst-engines: FO_COPY with FOF_MULTIDESTFILES and 100 source/destination pairs in one call (the
     * RollerCoaster Tycoon demo setup names every file of Data, Scenarios and Tracks together). The old fixed
     * table of 64 entries answered DE_INVALIDFILES (0x7c) and the setup rolled its install back. Destination
     * folders do not exist yet: the shell creates them (FOF_NOCONFIRMMKDIR). */
    static char from[100*40+2],to[100*48+2];unsigned f=0,t=0;
    assert(shell_mkdirs("C:\\Many Source"));
    for(unsigned i=0;i<100;i++){
      char name[40],dest[48];snprintf(name,sizeof name,"C:\\Many Source\\f%03u.dat",i);
      snprintf(dest,sizeof dest,"C:\\Many Target\\Sub %u\\f%03u.dat",i%3,i);
      host_put(name,"many");
      memcpy(from+f,name,strlen(name)+1);f+=(unsigned)strlen(name)+1;
      memcpy(to+t,dest,strlen(dest)+1);t+=(unsigned)strlen(dest)+1;
    }
    from[f]=0;to[t]=0;
    op=(SHELL_FILEOP){.operation=2,.from=from,.to=to,.flags=0x215};
    assert(!SHFileOperationA(&op) && !op.aborted);
    assert(GetFileAttributesA("C:\\Many Target\\Sub 0\\f000.dat")!=~0u && GetFileAttributesA("C:\\Many Target\\Sub 0\\f099.dat")!=~0u && GetFileAttributesA("C:\\Many Target\\Sub 2\\f098.dat")!=~0u);
    op=(SHELL_FILEOP){.operation=3,.from="C:\\Many Source\0C:\\Many Target\0",.flags=0x14};assert(!SHFileOperationA(&op));
    assert(GetFileAttributesA("C:\\Many Source")==~0u && GetFileAttributesA("C:\\Many Target")==~0u);
    puts("PASS fx-inst-engines SHFileOperation: a hundred multi-destination pairs in one call");
  }
  op=(SHELL_FILEOP){.operation=2,.from="C:\\Source Tree\0",.to="C:\\Source Tree\\Child Folder\0",.flags=0x14};assert(SHFileOperationA(&op)==0x76);
  op=(SHELL_FILEOP){.operation=3,.from="C:\\Destination\\Source Tree\0",.flags=0x14};assert(!SHFileOperationA(&op));
  assert(CopyFileA("C:\\other.txt","C:\\temporary.txt",1));
  op=(SHELL_FILEOP){.operation=4,.from="C:\\temporary.txt\0",.to="C:\\Destination\\renamed.txt\0",.flags=0x14};assert(SHFileOperationA(&op)==0x73);
  op.to="C:\\renamed.txt\0";assert(!SHFileOperationA(&op));
  op=(SHELL_FILEOP){.operation=1,.from="C:\\renamed.txt\0",.to="C:\\Destination\0",.flags=0x14};assert(!SHFileOperationA(&op));
  op=(SHELL_FILEOP){.operation=3,.from="C:\\Destination\\renamed.txt\0",.flags=0x14};assert(!SHFileOperationA(&op));
  op=(SHELL_FILEOP){.operation=3,.from="C:\\\0",.flags=0x14};assert(SHFileOperationA(&op)==0x74);
  op.from="C:\\.\\\0";assert(SHFileOperationA(&op)==0x74);
  puts("PASS shell trees multi-source / spaces / subtree / cancel / disk-full / CD errors");
}
/* G2: FOF_ALLOWUNDO deletes go to the Recycle Bin with Windows 9x INFO2 records. */
static DWORD read_all(const char *path,uint8_t *out,DWORD cap){
  HANDLE h=CreateFileA(path,0x80000000u,1,0,3,0,0);if(h==K32_INVALID)return ~0u;
  DWORD got=0;assert(ReadFile(h,out,cap,&got,0));CloseHandle(h);return got;
}
static void recycle(void){
  uint8_t info[4096];
  assert(shell_mkdirs("C:\\Work\\Tree\\Deep"));
  host_put("C:\\Work\\a.txt","12345");host_put("C:\\Work\\Tree\\Deep\\b.dat","0123456789");host_put("C:\\Work\\Tree\\c.dat","abc");
  SHELL_FILEOP op={.operation=3,.from="C:\\Work\\a.txt\0C:\\Work\\Tree\\Deep\\..\\..\\Tree\0",.flags=0x54};   /* ALLOWUNDO | SILENT | NOCONFIRMATION */
  assert(!SHFileOperationA(&op) && !op.aborted);
  assert(GetFileAttributesA("C:\\Work\\a.txt")==~0u && GetFileAttributesA("C:\\Work\\Tree")==~0u);
  assert(GetFileAttributesA("C:\\RECYCLED\\Dc1.txt")==128 && (GetFileAttributesA("C:\\RECYCLED\\Dc2")&16));
  assert(GetFileAttributesA("C:\\RECYCLED\\Dc2\\Deep\\b.dat")==128 && GetFileAttributesA("C:\\RECYCLED\\INFO2.lck")==~0u);
  DWORD n=read_all("C:\\RECYCLED\\INFO2",info,sizeof(info));
  assert(n==20+2*280 && w32_u32(info)==4 && w32_u32(info+4)==3 && w32_u32(info+8)==2 && w32_u32(info+12)==280);
  assert(!strcmp((char *)info+20,"C:\\Work\\a.txt") && w32_u32(info+20+260)==1 && w32_u32(info+20+264)==2 && w32_u32(info+20+276)==5);
  uint64_t ft=(uint64_t)(1792000000ull+11644473600ull)*10000000ull;
  assert(w32_u32(info+20+268)==(DWORD)ft && w32_u32(info+20+272)==(DWORD)(ft>>32));
  assert(!strcmp((char *)info+20+280,"C:\\Work\\Tree") && w32_u32(info+20+280+260)==2 && w32_u32(info+20+280+276)==13);
  /* A second delete continues the numbering. */
  host_put("C:\\Work\\again.txt","x");op.from="C:\\Work\\again.txt\0";assert(!SHFileOperationA(&op) && GetFileAttributesA("C:\\RECYCLED\\Dc3.txt")==128);
  assert(read_all("C:\\RECYCLED\\INFO2",info,sizeof(info))==20+3*280 && w32_u32(info+4)==4);
  /* The confirmation says Recycle Bin when the item will be recycled. */
  host_put("C:\\Work\\ask.txt","x");op.flags=0x44;op.from="C:\\Work\\ask.txt\0";assert(!SHFileOperationA(&op) && GetFileAttributesA("C:\\RECYCLED\\Dc4.txt")==128);
  /* CD-ROM and removable drives, relative names and the bin's own items delete at once. */
  host_put("E:\\fixed.txt","y");op.from="E:\\fixed.txt\0";op.flags=0x54;assert(!SHFileOperationA(&op) && GetFileAttributesA("E:\\RECYCLED\\De1.txt")==128);
  host_put("F:\\usb.txt","y");op.from="F:\\usb.txt\0";assert(!SHFileOperationA(&op) && GetFileAttributesA("F:\\usb.txt")==~0u && GetFileAttributesA("F:\\RECYCLED")==~0u);
  op.from="C:\\RECYCLED\\Dc1.txt\0";assert(!SHFileOperationA(&op) && GetFileAttributesA("C:\\RECYCLED\\Dc1.txt")==~0u);
  /* No ALLOWUNDO: the old permanent delete. "Do not move files" and a too-large item are honoured. */
  host_put("C:\\Work\\perm.txt","z");op.from="C:\\Work\\perm.txt\0";op.flags=0x14;assert(!SHFileOperationA(&op) && GetFileAttributesA("C:\\RECYCLED\\Dc5.txt")==~0u);
  assert(shell_mkdirs("C:\\system\\settings"));host_put("C:\\system\\settings\\recycle.cfg","nuke=1\n");
  host_put("C:\\Work\\nuke.txt","z");op.from="C:\\Work\\nuke.txt\0";op.flags=0x54;assert(!SHFileOperationA(&op) && GetFileAttributesA("C:\\Work\\nuke.txt")==~0u && GetFileAttributesA("C:\\RECYCLED\\Dc5.txt")==~0u);
  host_put("C:\\system\\settings\\recycle.cfg","independent=1\ndrive.c.percent=1\ndrive.c.nuke=0\nnuke=1\n");
  {size_t big=6u<<20;char *data=malloc(big+1);assert(data);memset(data,'q',big);data[big]=0;host_put("C:\\Work\\big.bin",data);free(data);}
  op.from="C:\\Work\\big.bin\0";assert(SHFileOperationA(&op)==112 && GetFileAttributesA("C:\\Work\\big.bin")==128);   /* 1 % of 512 MiB is 5 MiB */
  host_put("C:\\system\\settings\\recycle.cfg","percent=10\n");
  op.flags=0x54;assert(!SHFileOperationA(&op) && GetFileAttributesA("C:\\Work\\big.bin")==~0u && GetFileAttributesA("C:\\RECYCLED\\Dc5.bin")==128);
  op.flags=0x74;assert(SHFileOperationA(&op)==120);                                        /* name mappings: still not provided */
  /* Leave the fixture tree as it was. */
  const char *junk[]={"C:\\RECYCLED\\Dc1.txt","C:\\RECYCLED\\Dc3.txt","C:\\RECYCLED\\Dc4.txt","C:\\RECYCLED\\Dc5.bin","C:\\RECYCLED\\Dc2\\Deep\\b.dat","C:\\RECYCLED\\Dc2\\c.dat",
    "C:\\RECYCLED\\INFO2","E:\\RECYCLED\\De1.txt","E:\\RECYCLED\\INFO2","C:\\system\\settings\\recycle.cfg"};
  for(unsigned i=0;i<sizeof(junk)/sizeof(*junk);i++)DeleteFileA(junk[i]);
  const char *dirs[]={"C:\\RECYCLED\\Dc2\\Deep","C:\\RECYCLED\\Dc2","C:\\RECYCLED","E:\\RECYCLED","C:\\Work","C:\\system\\settings","C:\\system"};
  for(unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++)RemoveDirectoryA(dirs[i]);
  puts("PASS shell FOF_ALLOWUNDO: Recycle Bin move with INFO2 records, numbering, fixed second drive, removable/relative/in-bin deletes, policy, too-large refusal");
}
static void quota_and_info_failures(void){
  const uint64_t capacities[]={64ull<<20,128ull<<30};uint8_t info[1024],previous[1024];
  for(unsigned v=0;v<2;v++){
    host_capacity=capacities[v];assert(shell_mkdirs("C:\\Work"));
    const char *names[]={"C:\\Work\\a.bin","C:\\Work\\b.bin","C:\\Work\\c.bin"};
    SHELL_FILEOP op={.operation=3,.flags=0x54};
    for(unsigned i=0;i<3;i++){
      host_sparse(names[i],host_capacity/25);char multi[260];strcpy(multi,names[i]);multi[strlen(multi)+1]=0;
      op.from=multi;assert(!SHFileOperationA(&op));assert(GetFileAttributesA(names[i])==~0u);
    }
    assert(GetFileAttributesA("C:\\RECYCLED\\Dc1.bin")==~0u && GetFileAttributesA("C:\\RECYCLED\\Dc2.bin")==128 && GetFileAttributesA("C:\\RECYCLED\\Dc3.bin")==128);
    assert(read_all("C:\\RECYCLED\\INFO2",info,sizeof(info))==20+2*280 && w32_u32(info+8)==2);
    host_sparse("C:\\Work\\huge.bin",host_capacity/5);op.from="C:\\Work\\huge.bin\0";
    assert(SHFileOperationA(&op)==112 && GetFileAttributesA("C:\\Work\\huge.bin")==128);
    assert(DeleteFileA("C:\\Work\\huge.bin") && DeleteFileA("C:\\RECYCLED\\Dc2.bin") && DeleteFileA("C:\\RECYCLED\\Dc3.bin") && DeleteFileA("C:\\RECYCLED\\INFO2"));
    assert(RemoveDirectoryA("C:\\RECYCLED") && RemoveDirectoryA("C:\\Work"));
  }
  host_capacity=128ull<<30;host_secondary_capacity=64ull<<20;
  assert(shell_mkdirs("E:\\Work"));host_sparse("E:\\Work\\large.bin",20ull<<20);
  SHELL_FILEOP probe={.operation=3,.from="E:\\Work\\large.bin\0",.flags=0x54};
  assert(SHFileOperationA(&probe)==112 && GetFileAttributesA("E:\\Work\\large.bin")==128);
  assert(DeleteFileA("E:\\Work\\large.bin") && RemoveDirectoryA("E:\\Work"));host_secondary_capacity=0;
  host_capacity=0;assert(shell_mkdirs("C:\\Work"));host_put("C:\\Work\\no-capacity.txt","keep");probe.from="C:\\Work\\no-capacity.txt\0";
  assert(SHFileOperationA(&probe)==21 && GetFileAttributesA("C:\\Work\\no-capacity.txt")==128);assert(DeleteFileA("C:\\Work\\no-capacity.txt") && RemoveDirectoryA("C:\\Work"));
  host_capacity=1000;assert(shell_mkdirs("C:\\RECYCLED") && shell_mkdirs("C:\\Work"));
  host_sparse("C:\\RECYCLED\\Dc99.bin",60);host_sparse("C:\\Work\\new.bin",60);probe.from="C:\\Work\\new.bin\0";
  assert(!SHFileOperationA(&probe) && GetFileAttributesA("C:\\RECYCLED\\Dc99.bin")==~0u && GetFileAttributesA("C:\\RECYCLED\\Dc100.bin")==128);
  assert(DeleteFileA("C:\\RECYCLED\\Dc100.bin") && DeleteFileA("C:\\RECYCLED\\INFO2") && RemoveDirectoryA("C:\\RECYCLED") && RemoveDirectoryA("C:\\Work"));
  for(unsigned kind=0;kind<3;kind++){
    assert(shell_mkdirs("C:\\Work"));host_sparse("C:\\Work\\old.bin",60);
    SHELL_FILEOP op={.operation=3,.from="C:\\Work\\old.bin\0",.flags=0x54};assert(!SHFileOperationA(&op));
    DWORD n=read_all("C:\\RECYCLED\\INFO2",previous,sizeof(previous));assert(n==300);
    host_sparse("C:\\Work\\new.bin",60);op.from="C:\\Work\\new.bin\0";
    if(!kind)host_full=1;else host_info_failure=kind;
    assert(SHFileOperationA(&op)==(kind?1117:112));host_full=0;host_info_failure=0;
    assert(GetFileAttributesA("C:\\Work\\new.bin")==128 && GetFileAttributesA("C:\\RECYCLED\\Dc1.bin")==128 && GetFileAttributesA("C:\\RECYCLED\\Dc2.bin")==~0u);
    assert(read_all("C:\\RECYCLED\\INFO2",info,sizeof(info))==n && !memcmp(info,previous,n));
    assert(GetFileAttributesA("C:\\RECYCLED\\INFO2.tmp")==~0u && GetFileAttributesA("C:\\RECYCLED\\INFO2.bak")==~0u && GetFileAttributesA("C:\\RECYCLED\\INFO2.lck")==~0u);
    assert(DeleteFileA("C:\\Work\\new.bin") && DeleteFileA("C:\\RECYCLED\\Dc1.bin") && DeleteFileA("C:\\RECYCLED\\INFO2"));
    assert(RemoveDirectoryA("C:\\RECYCLED") && RemoveDirectoryA("C:\\Work"));
  }
  host_capacity=512ull<<20;
  puts("PASS fx-os-fileops Win32: 64 MiB/128 GiB, >4 GiB records, oldest index tie, oversized, full disk and INFO2 flush/rename rollback");
}
/* The FAT alias model of tests/host/win32/installers/host.c: its own spelling for a name that is already 8.3,
 * else the first six letters/digits, "~1" and the extension's first three. */
static void alias_of(const char *name,char out[13]){
  const char *dot=strrchr(name,'.');size_t length=dot && dot!=name?(size_t)(dot-name):strlen(name);
  char base[64],ext[4];unsigned b=0,e=0;
  for(size_t i=0;i<length && b<63;i++)if(isalnum((unsigned char)name[i]) || name[i]=='_')base[b++]=(char)toupper((unsigned char)name[i]);
  if(dot && dot!=name)for(const char *q=dot+1;*q && e<3;q++)if(isalnum((unsigned char)*q))ext[e++]=(char)toupper((unsigned char)*q);
  int plain=b==length && b<=8 && (!dot || (strlen(dot+1)==e && e<=3));
  if(!plain){if(b>6)b=6;memcpy(base+b,"~1",2);b+=2;}
  base[b]=0;ext[e]=0;snprintf(out,13,"%s%s%s",base,e?".":"",ext);
}
static void short_of(const char *windows,char *out){
  size_t at=(size_t)snprintf(out,300,"%.3s",windows);char name[260];const char *q=windows+3;
  while(*q){size_t n=strcspn(q,"\\");memcpy(name,q,n);name[n]=0;char a[13];alias_of(name,a);
    if(at>3)out[at++]='\\';at+=(size_t)snprintf(out+at,300-at,"%s",a);q+=n;if(*q)q++;}
}
/* fx-openwith: ShellExecute expands the registered verb's %1/%L/%0 to the document's full Win32 path (Resource Kit
 * ch. 31; Wine 10.0 SHELL_ArgifyW). Round 2, Microsoft KB Q142275: a quoted "%1" is the long name, a bare %1 the short
 * (8.3) name, and a program that is not a Win32 .exe (a DOS program, a Win16 program not marked Windows 95-compatible)
 * always gets the short name. */
static void open_with_paths(void){
  assert(shell_mkdirs("C:\\Games\\DUKE2\\Sub Folder (x86)\\Caf\xc3\xa9 d\xc3\xa9j\xc3\xa0"));
  assert(shell_mkdirs("C:\\Programs\\Real"));
  uint8_t pe[0x80]={0},dos[0x40]={0},ne[0x80]={0},ne95[0x80]={0};
  pe[0]='M';pe[1]='Z';pe[60]=0x40;memcpy(pe+0x40,"PE\0\0",4);dos[0]='M';dos[1]='Z';
  ne[0]='M';ne[1]='Z';ne[60]=0x40;ne[0x40]='N';ne[0x41]='E';ne[0x40+0x36]=2;ne[0x40+0x3e]=0x0a;ne[0x40+0x3f]=0x03;
  memcpy(ne95,ne,sizeof(ne));ne95[0x40+0x3e]=0;ne95[0x40+0x3f]=4;
  host_put_bytes("C:\\Programs\\Real\\Win32 Tool.exe",pe,sizeof(pe));host_put_bytes("C:\\Programs\\Real\\Dos Tool.exe",dos,sizeof(dos));
  host_put_bytes("C:\\Programs\\Real\\Old16.exe",ne,sizeof(ne));host_put_bytes("C:\\Programs\\Real\\New16.exe",ne95,sizeof(ne95));
  host_registry("Software\\Classes\\.owq","","CiukiOWQ");
  host_registry("Software\\Classes\\CiukiOWQ\\shell\\open\\command","","\"C:\\Programs\\WinRAR\\WinRAR.exe\" \"%1\"");
  host_registry("Software\\Classes\\CiukiOWQ\\shell\\other\\command","","C:\\Programs\\Viewer.exe %L");
  host_registry("Software\\Classes\\CiukiOWQ\\shell\\zero\\command","","\"C:\\Programs\\Viewer.exe\" %0 /x");
  host_registry("Software\\Classes\\CiukiOWQ\\shell\\w32q\\command","","\"C:\\Programs\\Real\\Win32 Tool.exe\" \"%1\"");
  host_registry("Software\\Classes\\CiukiOWQ\\shell\\w32b\\command","","\"C:\\Programs\\Real\\Win32 Tool.exe\" %1");
  host_registry("Software\\Classes\\CiukiOWQ\\shell\\dosq\\command","","\"C:\\Programs\\Real\\Dos Tool.exe\" \"%1\"");
  host_registry("Software\\Classes\\CiukiOWQ\\shell\\old16\\command","","\"C:\\Programs\\Real\\Old16.exe\" \"%1\"");
  host_registry("Software\\Classes\\CiukiOWQ\\shell\\new16\\command","","\"C:\\Programs\\Real\\New16.exe\" \"%1\"");
  const char *files[]={"C:\\Games\\DUKE2\\Duke_Nukem_II_(DOS).owq","C:\\Games\\DUKE2\\Sub Folder (x86)\\Caf\xc3\xa9 d\xc3\xa9j\xc3\xa0\\Fran\xc3\xa7ois's file.owq"};
  for(unsigned i=0;i<2;i++){
    host_put(files[i],"x");
    char shortp[300],expected[700],quotedlong[600];short_of(files[i],shortp);snprintf(quotedlong,sizeof(quotedlong),"\"%s\"",files[i]);
    SHELL_EXECUTE op={.size=sizeof(op),.file=files[i],.show=1};
    assert(ShellExecuteExA(&op));
    snprintf(expected,sizeof(expected),"\"C:\\Programs\\WinRAR\\WinRAR.exe\" \"%s\"",files[i]);   /* a quoted "%1": the long name */
    assert(!strcmp(host_last_exe,"C:\\Programs\\WinRAR\\WinRAR.exe") && !strcmp(host_last_command,expected));
    assert(!ls_switches(host_last_command));
    /* %L unquoted in the registered command: the short path (no blank, no parenthesis) */
    op.verb="other";assert(ShellExecuteExA(&op));
    snprintf(expected,sizeof(expected),"C:\\Programs\\Viewer.exe %s",shortp);
    assert(!strcmp(host_last_command,expected) && !ls_switches(host_last_command) && !strchr(shortp,' ') && !strchr(shortp,'('));
    op.verb="zero";assert(ShellExecuteExA(&op));assert(ls_switches(host_last_command)==1);   /* only the template's own /x */
    snprintf(expected,sizeof(expected),"\"C:\\Programs\\Viewer.exe\" %s /x",shortp);
    assert(!strcmp(host_last_command,expected));
    /* programs the shell can read: a Win32 .exe (quotes decide), a DOS program and an unmarked Win16 one (short always),
     * a Windows 95-compatible Win16 program (quotes decide) */
    op.verb="w32q";assert(ShellExecuteExA(&op));
    snprintf(expected,sizeof(expected),"\"C:\\Programs\\Real\\Win32 Tool.exe\" %s",quotedlong);assert(!strcmp(host_last_command,expected));
    op.verb="w32b";assert(ShellExecuteExA(&op));
    snprintf(expected,sizeof(expected),"\"C:\\Programs\\Real\\Win32 Tool.exe\" %s",shortp);assert(!strcmp(host_last_command,expected));
    op.verb="dosq";assert(ShellExecuteExA(&op));
    snprintf(expected,sizeof(expected),"\"C:\\Programs\\Real\\Dos Tool.exe\" \"%s\"",shortp);assert(!strcmp(host_last_command,expected));
    op.verb="old16";assert(ShellExecuteExA(&op));
    snprintf(expected,sizeof(expected),"\"C:\\Programs\\Real\\Old16.exe\" \"%s\"",shortp);assert(!strcmp(host_last_command,expected));
    op.verb="new16";assert(ShellExecuteExA(&op));
    snprintf(expected,sizeof(expected),"\"C:\\Programs\\Real\\New16.exe\" %s",quotedlong);assert(!strcmp(host_last_command,expected));
    /* a volume without short names: the long path, quoted when the command leaves it bare */
    host_short_names=0;
    op.verb="other";assert(ShellExecuteExA(&op));
    snprintf(expected,sizeof(expected),"C:\\Programs\\Viewer.exe %s",quotedlong);assert(!strcmp(host_last_command,expected) && !ls_switches(host_last_command));
    op.verb="old16";assert(ShellExecuteExA(&op));
    snprintf(expected,sizeof(expected),"\"C:\\Programs\\Real\\Old16.exe\" %s",quotedlong);assert(!strcmp(host_last_command,expected));
    host_short_names=1;
  }
  /* A name relative to lpDirectory is qualified before it reaches the program. */
  SHELL_EXECUTE rel={.size=sizeof(rel),.file="Duke_Nukem_II_(DOS).owq",.directory="C:\\Games\\DUKE2",.show=1};
  assert(ShellExecuteExA(&rel));
  assert(!strcmp(host_last_command,"\"C:\\Programs\\WinRAR\\WinRAR.exe\" \"C:\\Games\\DUKE2\\Duke_Nukem_II_(DOS).owq\""));
  puts("PASS fx-openwith round 2 ShellExecute %1/%L/%0: quoted = full long Win32 path, bare = short path, DOS and unmarked Win16 programs always short, no alias: quoted long; never a switch");
}
static void expanded_commands(void){
  host_registry_expand("Software\\Classes\\CiukiFixture\\shell\\open\\command","\"%ciuki_assoc_program%\\viewer.exe\" \"%1\" \"%CIUKI_ASSOC_ARG%\" \"%CIUKI_ASSOC_UNSET%\"");
  assert(!setenv("CIUKI_ASSOC_PROGRAM","C:\\Program Files\\User One",1));
  assert(!setenv("CIUKI_ASSOC_ARG","literal %1 with space",1));assert(!unsetenv("CIUKI_ASSOC_UNSET"));
  SHELL_EXECUTE op={.size=sizeof(op),.file="C:\\A B.ciuki",.show=1};assert(ShellExecuteExA(&op));
  assert(!strcmp(host_last_exe,"C:\\Program Files\\User One\\viewer.exe"));
  assert(!strcmp(host_last_command,"\"C:\\Program Files\\User One\\viewer.exe\" \"C:\\A B.ciuki\" \"literal %1 with space\" \"%CIUKI_ASSOC_UNSET%\""));
  assert(!setenv("CIUKI_ASSOC_PROGRAM","C:\\Another User",1));assert(ShellExecuteExA(&op));
  assert(!strcmp(host_last_exe,"C:\\Another User\\viewer.exe"));
  assert(!unsetenv("CIUKI_ASSOC_PROGRAM") && !unsetenv("CIUKI_ASSOC_ARG"));
  puts("PASS fx-os-fileops Win32 expanded commands: launching environment, case, spaces, unset and literal placeholders");
}
/* Shell policy is tested separately from USER's real copied DDE transport. */
typedef void *(*fm2_shell_callback)(unsigned int,unsigned int,void *,uintptr_t,uintptr_t,void *,uintptr_t,uintptr_t);
static unsigned fm2_connect_after,fm2_connects,fm2_strings,fm2_dde_inits,fm2_dde_ends;
static BOOL fm2_busy;
static char fm2_service[260],fm2_topic[260],fm2_command[4096];
unsigned int W32API DdeInitializeA(DWORD *id,fm2_shell_callback callback,DWORD flags,DWORD reserved) {
  assert(callback && flags==0x10u && !reserved);*id=1;fm2_strings=0;fm2_connects=0;fm2_dde_inits++;return 0;
}
uintptr_t W32API DdeCreateStringHandleA(DWORD id,const char *text,int page) {
  assert(id==1 && page==1004 && fm2_strings<2);strcpy(fm2_strings?fm2_topic:fm2_service,text);return ++fm2_strings;
}
BOOL W32API DdeFreeStringHandle(DWORD id,uintptr_t string) {assert(id==1 && string>=1 && string<=2);return 1;}
uintptr_t W32API DdeConnect(DWORD id,uintptr_t service,uintptr_t topic,void *ctx) {
  assert(id==1 && service==1 && topic==2 && !ctx);return ++fm2_connects>=fm2_connect_after?3:0;
}
uintptr_t W32API DdeClientTransaction(void *data,DWORD bytes,uintptr_t conversation,uintptr_t item,unsigned int format,unsigned int type,DWORD timeout,DWORD *result) {
  assert(conversation==3 && !item && !format && type==0x4050u && timeout==30000);
  assert(bytes && bytes==strlen(data)+1 && bytes<=sizeof(fm2_command));strcpy(fm2_command,data);
  *result=fm2_busy?0x4000u:0x8000u;return !fm2_busy;
}
BOOL W32API DdeDisconnect(uintptr_t conversation) {assert(conversation==3);return 1;}
BOOL W32API DdeUninitialize(DWORD id) {assert(id==1);fm2_dde_ends++;return 1;}
static void execute_dde(void) {
  host_registry("Software\\Classes\\.fm2dde","","FM2.DDE");
  host_registry("Software\\Classes\\FM2.DDE\\shell","","edit");
  host_registry("Software\\Classes\\FM2.DDE\\shell\\edit\\command","","\"C:\\Tools\\FM2VIEW.EXE\" /dde");
  host_registry("Software\\Classes\\FM2.DDE\\shell\\edit\\ddeexec","","[Open(\"%1\",%*)]");
  host_registry("Software\\Classes\\FM2.DDE\\shell\\edit\\ddeexec\\application","","FM2SERVER");
  host_registry("Software\\Classes\\FM2.DDE\\shell\\edit\\ddeexec\\topic","","Document");
  host_registry("Software\\Classes\\FM2.DDE\\shell\\edit\\ddeexec\\ifexec","","[First(\"%1\")]");
  fm2_connect_after=1;strcpy(host_last_exe,"not-started");
  SHELL_EXECUTE a={.size=sizeof(a),.file="C:\\A B.fm2dde",.parameters="/extra",.show=1};
  assert(ShellExecuteExA(&a) && !strcmp(host_last_exe,"not-started") && !a.process);
  assert(!strcmp(fm2_command,"[Open(\"C:\\A B.fm2dde\",/extra)]") && !strcmp(fm2_service,"FM2SERVER") && !strcmp(fm2_topic,"Document"));
  fm2_connect_after=2;assert(ShellExecuteExA(&a));
  assert(!strcmp(host_last_exe,"C:\\Tools\\FM2VIEW.EXE") && !strcmp(fm2_command,"[First(\"C:\\A B.fm2dde\")]") && fm2_connects==2);
  host_registry("Software\\Classes\\FM2.DDE\\shell\\edit\\ddeexec\\application","","");
  host_registry("Software\\Classes\\FM2.DDE\\shell\\edit\\ddeexec\\topic","","");
  fm2_connect_after=1;assert(ShellExecuteExA(&a));assert(!strcmp(fm2_service,"FM2VIEW") && !strcmp(fm2_topic,"System"));
  fm2_busy=1;strcpy(host_last_exe,"not-started");assert(!ShellExecuteExA(&a) && GetLastError()==170 && !strcmp(host_last_exe,"not-started"));fm2_busy=0;
  host_registry("Software\\Classes\\FM2.DDE\\shell","","");
  fm2_connect_after=1;assert(ShellExecuteExA(&a)); /* No Open: first registered verb is Edit. */
  fm2_connect_after=~0u;DWORD begin=GetTickCount();assert(!ShellExecuteExA(&a) && GetLastError()==1156);
  assert((DWORD)(GetTickCount()-begin)==30000 && fm2_dde_inits==fm2_dde_ends);
  puts("PASS FM-25 ShellExecute DDE: registered default verb, existing server without process, command launch plus ifexec, default application/System, refusal and bounded discovery timeout");
}

/* fx-installcompat: a relative lpFile is found in lpDirectory first and
 * started by its full path (Wine shlexec.c SHELL_FindExecutable); before,
 * CreateProcess received the bare name and searched the caller's own
 * directories. A name absent there keeps the caller's spelling. */
extern HANDLE W32API FindExecutableA(const char *,const char *,char *);
static void execute_directory(void){
  assert(shell_mkdirs("C:\\Media\\Install"));
  host_put("C:\\Media\\Install\\setup.exe","MZ");host_put("C:\\Media\\Install\\readme.ciuki","r");
  assert((uintptr_t)ShellExecuteA(0,"open","setup.exe","-s","C:\\Media\\Install",1)>32);
  assert(!strcmp(host_last_exe,"C:\\Media\\Install\\setup.exe") && !strcmp(host_last_command,"\"C:\\Media\\Install\\setup.exe\" -s"));
  strcpy(host_last_exe,"not-started");   /* extensionless: the program extensions, .exe found */
  assert((uintptr_t)ShellExecuteA(0,0,"setup",0,"C:\\Media\\Install\\",1)>32 && !strcmp(host_last_exe,"C:\\Media\\Install\\setup.exe"));
  strcpy(host_last_exe,"not-started");   /* a relative path below lpDirectory */
  assert((uintptr_t)ShellExecuteA(0,0,"Install\\setup.exe",0,"C:\\Media",1)>32 && !strcmp(host_last_exe,"C:\\Media\\Install\\setup.exe"));
  /* A document: the association gets the fully qualified %1. */
  assert((uintptr_t)ShellExecuteA(0,0,"readme.ciuki",0,"C:\\Media\\Install",1)>32);
  assert(strstr(host_last_command,"\"C:\\Media\\Install\\readme.ciuki\""));
  /* Not in lpDirectory: the caller's name and the CreateProcess search, as before. */
  assert((uintptr_t)ShellExecuteA(0,0,"other.exe",0,"C:\\Media\\Install",1)>32 && !strcmp(host_last_exe,"other.exe"));
  /* Qualified names are never joined to lpDirectory. */
  assert((uintptr_t)ShellExecuteA(0,0,"C:\\Media\\Install\\setup.exe",0,"E:\\",1)>32 && !strcmp(host_last_exe,"C:\\Media\\Install\\setup.exe"));
  /* Diablo's SETUP wrapper: a qualified sibling executable, empty verb,
   * parameters and working directory. It must launch the child. */
  assert((uintptr_t)ShellExecuteA(0,"","C:\\Media\\Install\\setup.exe","","",1)>32);
  assert(!strcmp(host_last_exe,"C:\\Media\\Install\\setup.exe"));
  WCHAR wide[260],empty[]={0};assert(shell_wide("C:\\Media\\Install\\setup.exe",wide,260));
  assert((uintptr_t)ShellExecuteW(0,empty,wide,empty,empty,1)>32);
  assert(!strcmp(host_last_exe,"C:\\Media\\Install\\setup.exe"));
  host_registry("Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\instmore.exe","","C:\\Media\\Install\\setup.exe");
  extern unsigned host_spawn_failures;extern DWORD host_spawn_error;
  host_spawn_failures=1;host_spawn_error=2;
  assert((uintptr_t)ShellExecuteA(0,0,"instmore.exe",0,"",1)>32);
  assert(!host_spawn_failures && !strcmp(host_last_exe,"C:\\Media\\Install\\setup.exe"));
  puts("PASS fx-instmore ShellExecute empty directory: ANSI, Unicode and App Paths launch the sibling executable");
  char found[260];
  assert((uintptr_t)FindExecutableA("setup.exe","C:\\Media\\Install",found)>32 && !strcmp(found,"C:\\Media\\Install\\setup.exe"));
  assert(DeleteFileA("C:\\Media\\Install\\setup.exe") && DeleteFileA("C:\\Media\\Install\\readme.ciuki"));
  assert(RemoveDirectoryA("C:\\Media\\Install") && RemoveDirectoryA("C:\\Media"));
  puts("PASS fx-installcompat ShellExecute/FindExecutable: relative lpFile found in lpDirectory and started fully qualified");
  /* fx-dosfromwin: a .PIF is started like a program (Windows 98 piffile),
   * and an extensionless name finds it first (Wine's .pif .com .exe .bat);
   * before, ShellExecute looked it up as a document and failed. */
  assert(shell_mkdirs("C:\\Dos"));
  host_put("C:\\Dos\\game.pif","PIF");host_put("C:\\Dos\\game.exe","MZ");
  strcpy(host_last_exe,"not-started");
  assert((uintptr_t)ShellExecuteA(0,"open","game.pif","/x","C:\\Dos",1)>32);
  assert(!strcmp(host_last_exe,"C:\\Dos\\game.pif") && !strcmp(host_last_command,"\"C:\\Dos\\game.pif\" /x"));
  strcpy(host_last_exe,"not-started");
  assert((uintptr_t)ShellExecuteA(0,0,"game",0,"C:\\Dos",1)>32 && !strcmp(host_last_exe,"C:\\Dos\\game.pif"));
  assert(DeleteFileA("C:\\Dos\\game.pif") && DeleteFileA("C:\\Dos\\game.exe") && RemoveDirectoryA("C:\\Dos"));
  puts("PASS fx-dosfromwin ShellExecute: a .PIF starts as a program, an extensionless name finds the .PIF first");
}
static void execute(void){
  host_registry("Software\\Classes\\.ciuki","","CiukiFixture");
  host_registry("Software\\Classes\\CiukiFixture\\shell\\open\\command","","\"C:\\Program Files\\Ciuki Fixture\\fixture.exe\" \"%1\" %*");
  host_registry("Software\\Classes\\CiukiFixture\\shell\\print\\command","","\"C:\\Program Files\\Ciuki Fixture\\fixture.exe\" /print \"%1\"");
  SHELL_EXECUTE a={.size=sizeof(a),.mask=0x40,.file="C:\\Document.ciuki",.parameters="/extra",.show=1};
  assert(ShellExecuteExA(&a) && a.process && (uintptr_t)a.instance>32);assert(CloseHandle(a.process));
  assert((uintptr_t)ShellExecuteA(0,"print",a.file,0,0,1)>32);
  assert((uintptr_t)ShellExecuteA(0,"explore",a.file,0,0,1)<=32);
  host_registry("Software\\Classes\\CiukiFixture\\shell\\printto\\command","","\"C:\\Program Files\\Ciuki Fixture\\fixture.exe\" /pt \"%1\" \"%2\" \"%3\" \"%4\"");
  a.verb="printto";a.parameters="\"Office Laser\" \"PostScript\" \"LPT1:\"";
  assert(ShellExecuteExA(&a));if(a.process)assert(CloseHandle(a.process));
  assert(!strcmp(host_last_command,"\"C:\\Program Files\\Ciuki Fixture\\fixture.exe\" /pt \"C:\\Document.ciuki\" \"Office Laser\" \"PostScript\" \"LPT1:\""));
  unsigned spawned=host_spawned;a.parameters="\"Office Laser\" missing";
  assert(!ShellExecuteExA(&a) && GetLastError()==87 && host_spawned==spawned);
  a.verb=NULL;
  puts("PASS fx-bc Win32 printto expands all four operands and refuses malformed printer parameters before spawn");
  /* fx-inst-msi: an .msi is a document opened by its Msi.Package
   * association (Wine 10.0 loader/wine.inf.in, Windows Installer 2.0 on
   * Windows 98); neither it nor MSIEXEC.EXE is refused by name. */
  host_registry("Software\\Classes\\.msi","","Msi.Package");
  host_registry("Software\\Classes\\Msi.Package\\shell\\Open\\command","","C:\\WINDOWS\\SYSTEM\\msiexec.exe /i \"%1\"");
  a.file="C:\\setup.msi";a.parameters=NULL;a.process=0;
  assert(ShellExecuteExA(&a) && host_refusals==0);if(a.process)assert(CloseHandle(a.process));
  assert(!strcmp(host_last_command,"C:\\WINDOWS\\SYSTEM\\msiexec.exe /i \"C:\\setup.msi\""));
  a.file="https://example.com/";assert(!ShellExecuteExA(&a));
  a.file="C:\\WINDOWS\\SYSTEM\\msiexec.exe";a.parameters="/i \"C:\\setup.msi\" /qn";a.process=0;
  assert(ShellExecuteExA(&a) && host_refusals==0);if(a.process)assert(CloseHandle(a.process));
  assert(!strcmp(host_last_exe,"C:\\WINDOWS\\SYSTEM\\msiexec.exe"));
  a.parameters=NULL;
  puts("PASS ShellExecute association verbs / exact command tail / retained process / MSI association / URL refusal");
  /* fx-q3vise: a folder (the VISE engine's call: SEE_MASK 0, no verb,
   * SW_SHOW) opens in Files, with Explorer's hidden stand-in window:
   * CabinetWClass titled with the folder's name, as Windows 98 names it. */
  assert(shell_mkdirs("C:\\WINDOWS\\Start Menu\\Programs\\Ciuki Game\\Extras"));
  SHELL_EXECUTE f={.size=sizeof(f),.mask=0x40,.file="C:\\WINDOWS\\Start Menu\\Programs\\Ciuki Game",.show=5};
  assert(ShellExecuteExA(&f) && (uintptr_t)f.instance>32 && !f.process);
  assert(host_folder_launches==1 && !strcmp(host_folder_launch[0],"/WINDOWS/Start Menu/Programs/Ciuki Game"));
  assert(host_window_count==1 && host_windows[0].live && !strcmp(host_windows[0].klass,"CabinetWClass") &&
         !strcmp(host_windows[0].title,"Ciuki Game") && host_windows[0].style==0x80000000u);
  /* The same folder again (a trailing backslash): Explorer only activates its window. */
  f.file="C:\\WINDOWS\\Start Menu\\Programs\\Ciuki Game\\";
  assert(ShellExecuteExA(&f) && (uintptr_t)f.instance>32 && host_folder_launches==1 && host_window_count==1);
  /* "explore" is Explorer's two-pane window class. */
  assert((uintptr_t)ShellExecuteA(0,"explore","C:\\WINDOWS\\Start Menu\\Programs\\Ciuki Game\\Extras",0,0,1)>32);
  assert(host_folder_launches==2 && !strcmp(host_folder_launch[1],"/WINDOWS/Start Menu/Programs/Ciuki Game/Extras"));
  assert(!strcmp(host_windows[1].klass,"ExploreWClass") && !strcmp(host_windows[1].title,"Extras"));
  /* Another drive is /mnt/<letter> in Files; the A form and the default verb. */
  assert(shell_mkdirs("E:\\Games"));
  assert((uintptr_t)ShellExecuteA(0,0,"E:\\Games",0,0,1)>32 && host_folder_launches==3 && !strcmp(host_folder_launch[2],"/mnt/e/Games"));
  /* A refusing desktop fails the open (ERROR_ACCESS_DENIED) and leaves no window behind. */
  assert(shell_mkdirs("C:\\Refused"));
  host_folder_refuse=1;f.file="C:\\Refused";
  assert(!ShellExecuteExA(&f) && GetLastError()==5 && (uintptr_t)f.instance==5 && host_window_count==4 && !host_windows[3].live);
  host_folder_refuse=0;
  /* A folder has no "print" verb; a drive root keeps the refusal; a missing folder is not a folder. */
  assert((uintptr_t)ShellExecuteA(0,"print","C:\\Refused",0,0,1)<=32);
  assert((uintptr_t)ShellExecuteA(0,0,"C:\\",0,0,1)<=32);
  assert((uintptr_t)ShellExecuteA(0,0,"C:\\Missing Folder",0,0,1)<=32 && host_folder_launches==3);
  const char *folders[]={"C:\\Refused","E:\\Games","C:\\WINDOWS\\Start Menu\\Programs\\Ciuki Game\\Extras","C:\\WINDOWS\\Start Menu\\Programs\\Ciuki Game"};
  for(unsigned i=0;i<sizeof(folders)/sizeof(*folders);i++)assert(RemoveDirectoryA(folders[i]));
  puts("PASS ShellExecute folders: Files launch, Explorer-class window and title, reuse, explore, other drive, refusal");
  execute_directory();
  execute_dde();
}
/* fx-installers: a 16-bit NE image carrying a Windows 3.1 VS_VERSION_INFO
 * with the given file version (version.c locate_ne), written in binary. */
static void ne_versioned(const char *name,uint32_t ms,uint32_t ls,char tag){
  uint8_t f[640];memset(f,0,sizeof(f));f[0]='M';f[1]='Z';f[60]=64;
  uint8_t *ne=f+64;ne[0]='N';ne[1]='E';ne[0x24]=64;ne[0x26]=88;
  uint8_t *rt=ne+64;rt[0]=4;rt[2]=0x10;rt[3]=0x80;rt[4]=1;rt[10]=32;rt[12]=6;rt[16]=1;rt[17]=0x80;
  uint8_t *v=f+512;v[0]=72;v[2]=52;memcpy(v+4,"VS_VERSION_INFO",16);
  uint32_t sig=0xfeef04bdu,one=0x10000;memcpy(v+20,&sig,4);memcpy(v+24,&one,4);memcpy(v+28,&ms,4);memcpy(v+32,&ls,4);
  f[600]=(uint8_t)tag;   /* distinguishes the copies */
  HANDLE h=CreateFileA(name,0x40000000u,0,0,2,0x80,0);assert(h!=K32_INVALID);
  DWORD wrote=0;assert(WriteFile(h,f,sizeof(f),&wrote,0) && wrote==sizeof(f));CloseHandle(h);
}
static char file_tag(const char *name){
  HANDLE h=CreateFileA(name,0x80000000u,1,0,3,0x80,0);assert(h!=K32_INVALID);
  uint8_t f[640];DWORD got=0;assert(ReadFile(h,f,sizeof(f),&got,0) && got==sizeof(f));CloseHandle(h);return (char)f[600];
}
static unsigned temporaries(const char *dir){
  char p[1400];snprintf(p,sizeof(p),"%s/C/%s",host_root,dir);unsigned n=0;
  DIR *d=opendir(p);assert(d);for(struct dirent *e;(e=readdir(d));)n+=!strncmp(e->d_name,"VER",3) && strstr(e->d_name,".TMP")!=0;closedir(d);return n;
}
/* Microsoft Learn VerInstallFile: temporary copy in the destination
 * directory, VIF_TEMPFILE on a recoverable conflict, override by renaming
 * the temporary file; compressed sources are compared after expansion. */
static void verinstall_temporary(void){
  extern DWORD VerInstallFileA(DWORD,const char *,const char *,const char *,const char *,const char *,char *,DWORD *);
  assert(shell_mkdirs("C:\\Media"));assert(shell_mkdirs("C:\\Dest"));assert(shell_mkdirs("C:\\Old"));
  ne_versioned("C:\\Media\\ctl3d.dll",0x00010000,0,'o');            /* 1.0 on the media */
  ne_versioned("C:\\Dest\\ctl3d.dll",0x00020000,0,'n');             /* 2.0 installed */
  char tmp[260];DWORD cap=sizeof(tmp);
  DWORD r=VerInstallFileA(0,"ctl3d.dll","ctl3d.dll","C:\\Media","C:\\Dest",0,tmp,&cap);
  assert(r==(1u|2u|4u) && !strncmp(tmp,"VER",3) && strstr(tmp,".TMP") && cap==strlen(tmp)+1);
  assert(file_tag("C:\\Dest\\ctl3d.dll")=='n' && temporaries("Dest")==1);
  /* Too small a szTmpFile: the size needed, VIF_BUFFTOOSMALL, no orphan. */
  char small[4];DWORD tiny=sizeof(small);
  r=VerInstallFileA(0,"ctl3d.dll","ctl3d.dll","C:\\Media","C:\\Dest",0,small,&tiny);
  assert(r==(0x40000u|2u|4u) && tiny==12 && temporaries("Dest")==1);
  /* The override renames the earlier temporary file over the destination. */
  char again[260];cap=sizeof(again);
  assert(!VerInstallFileA(1,tmp,"ctl3d.dll","C:\\Dest","C:\\Dest",0,again,&cap) && !again[0] && cap==1);
  assert(file_tag("C:\\Dest\\ctl3d.dll")=='o' && !temporaries("Dest"));
  /* A newer source installs at once; the old copy elsewhere goes, unless VIFF_DONTDELETEOLD. */
  ne_versioned("C:\\Media\\ctl3d.dll",0x00030000,0,'3');ne_versioned("C:\\Old\\ctl3d.dll",0x00010000,0,'x');
  cap=sizeof(tmp);assert(!VerInstallFileA(2,"ctl3d.dll","ctl3d.dll","C:\\Media","C:\\Dest","C:\\Old",tmp,&cap));
  assert(file_tag("C:\\Dest\\ctl3d.dll")=='3' && GetFileAttributesA("C:\\Old\\ctl3d.dll")!=~0u);
  cap=sizeof(tmp);assert(!VerInstallFileA(0,"ctl3d.dll","ctl3d.dll","C:\\Media","C:\\Dest","C:\\Old",tmp,&cap));
  assert(GetFileAttributesA("C:\\Old\\ctl3d.dll")==~0u && !temporaries("Dest"));
  /* A write-protected destination: VIF_WRITEPROT with the temporary file. */
  char host[1400];snprintf(host,sizeof(host),"%s/C/Dest/ctl3d.dll",host_root);assert(!chmod(host,0444));
  cap=sizeof(tmp);r=VerInstallFileA(0,"ctl3d.dll","ctl3d.dll","C:\\Media","C:\\Dest",0,tmp,&cap);
  assert(r==(0x40u|1u) && temporaries("Dest")==1);
  char doomed[300];snprintf(doomed,sizeof(doomed),"C:\\Dest\\%s",tmp);assert(DeleteFileA(doomed));
  assert(!chmod(host,0644));
  /* An SZDD source (CTL3D.DL_ style) is expanded before the comparison:
   * a compressed 1.0 never replaces the installed 3.0. */
  uint8_t plain[640];
  ne_versioned("C:\\Old\\plain",0x00010000,0,'z');
  {HANDLE h=CreateFileA("C:\\Old\\plain",0x80000000u,1,0,3,0x80,0);DWORD got=0;assert(ReadFile(h,plain,sizeof(plain),&got,0)&&got==sizeof(plain));CloseHandle(h);}
  static uint8_t szdd[14+640+640/8+1];uint32_t n=0;
  memcpy(szdd,"SZDD\x88\xf0\x27\x33" "A",9);szdd[9]='L';uint32_t length=sizeof(plain);memcpy(szdd+10,&length,4);n=14;
  for(uint32_t i=0;i<sizeof(plain);i+=8){szdd[n++]=0xff;for(uint32_t k=0;k<8;k++)szdd[n++]=plain[i+k];}
  {HANDLE h=CreateFileA("C:\\Media\\CTL3D.DL_",0x40000000u,0,0,2,0x80,0);DWORD wrote=0;assert(WriteFile(h,szdd,n,&wrote,0)&&wrote==n);CloseHandle(h);}
  cap=sizeof(tmp);r=VerInstallFileA(0,"CTL3D.DL_","ctl3d.dll","C:\\Media","C:\\Dest",0,tmp,&cap);
  assert(r==(1u|2u|4u) && file_tag("C:\\Dest\\ctl3d.dll")=='3');
  snprintf(doomed,sizeof(doomed),"C:\\Dest\\%s",tmp);assert(file_tag(doomed)=='z' && DeleteFileA(doomed));
  const char *made[]={"C:\\Media\\ctl3d.dll","C:\\Media\\CTL3D.DL_","C:\\Dest\\ctl3d.dll","C:\\Old\\plain"};
  for(unsigned i=0;i<sizeof(made)/sizeof(*made);i++)assert(DeleteFileA(made[i]));
  assert(RemoveDirectoryA("C:\\Media") && RemoveDirectoryA("C:\\Dest") && RemoveDirectoryA("C:\\Old"));
  puts("PASS fx-installers VerInstallFile: temporary in the destination, VIF_TEMPFILE/SRCOLD/WRITEPROT/BUFFTOOSMALL, override rename, old copy, SZDD compared expanded");
}
static void versions(void){
  extern DWORD VerInstallFileA(DWORD,const char *,const char *,const char *,const char *,const char *,char *,DWORD *);
  extern DWORD GetFileVersionInfoSizeA(const char *,DWORD *);
  extern BOOL GetFileVersionInfoA(const char *,DWORD,DWORD,void *);
  extern BOOL VerQueryValueA(const void *,const char *,void **,DWORD *);
  assert(shell_mkdirs("C:\\Program Files\\Ciuki Fixture"));assert(shell_mkdirs("C:\\Source DLLs"));
  host_put("C:\\Source DLLs\\gdi32.dll","authored application DLL copy\n");
  char tmp[260];DWORD cap=sizeof(tmp);
  assert(!VerInstallFileA(1,"gdi32.dll","gdi32.dll","C:\\Source DLLs","C:\\System\\Win32",0,tmp,&cap));
  assert(!tmp[0] && cap==1);
  cap=sizeof(tmp);assert(VerInstallFileA(0,"missing.dll","missing.dll","C:\\Source DLLs","C:\\Source DLLs",0,tmp,&cap)==0x10000u);
  host_full=1;cap=sizeof(tmp);
  assert(VerInstallFileA(1,"gdi32.dll","failed.dll","C:\\Source DLLs","C:\\Source DLLs",0,tmp,&cap)==0x100u);
  host_full=0;assert(GetFileAttributesA("C:\\Source DLLs\\failed.dll")==~0u);
  extern BOOL host_close_failure;
  host_close_failure=1;cap=sizeof(tmp);
  assert(VerInstallFileA(1,"gdi32.dll","failed.dll","C:\\Source DLLs","C:\\Source DLLs",0,tmp,&cap)==0x800u);
  assert(!host_close_failure && GetFileAttributesA("C:\\Source DLLs\\failed.dll")==~0u);
  assert(GetFileAttributesA("C:\\Program Files\\Ciuki Fixture\\gdi32.dll")!=~0u);
  assert(GetFileAttributesA("C:\\System\\Win32\\gdi32.dll")==~0u);
  DWORD ignored,n=GetFileVersionInfoSizeA("C:\\WINDOWS\\SYSTEM\\gdi32.dll",&ignored);assert(n==192);
  uint8_t data[192];void *fixed;DWORD bytes;
  assert(GetFileVersionInfoA("gdi32.dll",0,sizeof(data),data) && VerQueryValueA(data,"\\",&fixed,&bytes));
  assert(bytes==52 && w32_u32((uint8_t *)fixed+8)==0x4000a && w32_u32((uint8_t *)fixed+12)==(2222u<<16));
  puts("PASS manifest version / force-install redirect preserves builtin store");
  verinstall_temporary();
}
static void profile_folders(void){
  const unsigned ids[]={0,16,2,5,6,7,8,9,11,21,26};
  const char *suffix[]={"Documents\\Desktop","Documents\\Desktop","Start Menu\\Programs","Documents","Favorites", "Start Menu\\Programs\\StartUp","Recent","SendTo","Start Menu","Templates","Application Data"};
  for(unsigned profile=1;profile<3;profile++){
    char root[128];snprintf(root,sizeof(root),"/Windows/Profiles/u%08x",profile);
    host_profile(profile==1 ? "Alice" : "Bob",root);
    for(unsigned i=0;i<sizeof(ids)/sizeof(*ids);i++){
      char a[260],expected[260];WCHAR w[260];void *pidl=0;
      snprintf(expected,sizeof(expected),"C:\\Windows\\Profiles\\u%08x\\%s",profile,suffix[i]);
      assert(SHGetSpecialFolderPathA(0,a,(int)ids[i],0) && !strcmp(a,expected));
      if(i==0)assert(GetFileAttributesA(a)==~0u);
      assert(SHGetSpecialFolderPathW(0,w,(int)ids[i],1) && shell_ansi(w,a,260) && !strcmp(a,expected));
      assert(GetFileAttributesA(a)&16);
      assert(!SHGetSpecialFolderLocation(0,(int)ids[i],&pidl));
      assert(SHGetPathFromIDListA(pidl,a) && !strcmp(a,expected));shell_free(pidl);
    }
    char common[260];assert(SHGetSpecialFolderPathA(0,common,25,0) && !strcmp(common,"C:\\WINDOWS\\Desktop"));
    /* sec-user-05: CSIDL_PROFILE and CSIDL_LOCAL_APPDATA of the session. */
    char expected[260],a[260];snprintf(expected,sizeof(expected),"C:\\Windows\\Profiles\\u%08x",profile);
    assert(SHGetSpecialFolderPathA(0,a,40,0) && !strcmp(a,expected));
    snprintf(expected,sizeof(expected),"C:\\Windows\\Profiles\\u%08x\\Local Settings\\Application Data",profile);
    assert(SHGetSpecialFolderPathA(0,a,28,0) && !strcmp(a,expected));
  }
  host_profile("","");char path[260];assert(SHGetSpecialFolderPathA(0,path,5,0) && !strcmp(path,"C:\\Documents"));
  assert(!SHGetSpecialFolderPathA(0,path,40,0)); /* no profile: no CSIDL_PROFILE, as Windows 98 */
  host_administrator=0;
  assert(SHGetFolderPathA(0,0x4000|40,K32_INVALID,0,path)==(HRESULT)0x80070005u && !path[0]);
  host_administrator=1;
  assert(!SHGetFolderPathA(0,0x4000|40,K32_INVALID,0,path) && !strcmp(path,"C:\\Windows\\Profiles\\Default"));
  puts("PASS g32b Shell A/W/PIDL: Alice/Bob personal folders, CREATE, common folder and default profile; sec-user-05 profile/local application data");
}
int main(int argc,char **argv){
  setvbuf(stdout,0,_IONBF,0);assert(argc==2 || argc==3);host_init(argv[1]);
  /* fx-openwith runs in its own tree: its documents and spawn lines are not part of expected.json. */
  if(argc==3){assert(!strcmp(argv[2],"open-with"));open_with_paths();host_finish();return 0;}
  char path[260];const unsigned ids[]={2,5,7,11,16,20,22,23,24,25,26,35,36,37,38,43,46};
  for(unsigned i=0;i<sizeof(ids)/sizeof(*ids);i++)assert(SHGetSpecialFolderPathA(0,path,(int)ids[i],1));
  assert(!SHGetSpecialFolderPathA(0,path,3,0) && !path[0]);
  assert(SHGetSpecialFolderPathA(0,path,31,0) && !strcmp(path,"C:\\WINDOWS\\Favorites"));
  assert(!SHGetSpecialFolderPathA(0,path,0x7e,0) && !path[0]);
  recent_sendto();folder_identifiers();links();link_setters_and_folder_answers();automatic_link_persistence();operations();recycle();quota_and_info_failures();execute();expanded_commands();versions();profile_folders();host_finish();puts("PASS installer shell host adapter");return 0;
}
