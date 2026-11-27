/* Drive paths only; no host paths or automatic Startup execution.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/shell.h>
#include "../../../src/shared/native_locations.h"
void *shell_alloc(DWORD n) { return HeapAlloc(GetProcessHeap(),8,n); }
void shell_free(void *p) { if(p)HeapFree(GetProcessHeap(),0,p); }
int shell_copy(char *out,DWORD cap,const char *s) {
  if(!out || !s || !cap)return 0;
  DWORD n=0;while(n<cap && s[n])n++;
  if(n==cap){out[0]=0;return 0;}w32_copy(out,s,n+1);return 1;
}
int shell_join(char *out,const char *dir,const char *name) {
  if(!shell_copy(out,260,dir))return 0;
  DWORD n=w32_strlen(out),m=w32_strlen(name);
  if(n && out[n-1]!='\\' && out[n-1]!='/'){if(n==259)return 0;out[n++]='\\';}
  if(m>=260-n)return 0;w32_copy(out+n,name,m+1);return 1;
}
int shell_ansi(const WCHAR *s,char *out,DWORD cap) {
  if(!s || !out || !cap)return 0;
  DWORD n=0;while(n<32768 && s[n])n++;
  if(n==32768)return 0;
  BOOL used=0;
  return WideCharToMultiByte(1252,0,s,(int)n+1,out,(int)cap,0,&used)>0 && !used;
}
int shell_wide(const char *s,WCHAR *out,DWORD cap) {
  return s && out && cap && MultiByteToWideChar(1252,0,s,-1,out,(int)cap)>0;
}
int shell_utf8_encode(const WCHAR *s,char *out,DWORD cap) {
  DWORD at=0;
  for(DWORD i=0;s[i];i++) {
    uint32_t c=s[i];
    if(c>=0xd800 && c<=0xdbff){uint32_t low=s[++i];if(low<0xdc00 || low>0xdfff)return 0;c=0x10000+((c-0xd800)<<10)+low-0xdc00;}
    else if(c>=0xdc00 && c<=0xdfff)return 0;
    unsigned n=c<128?1:c<2048?2:c<65536?3:4;
    if(at>=cap || n>=cap-at)return 0;
    if(n==1)out[at++]=(char)c;
    else for(unsigned j=0;j<n;j++){unsigned shift=(n-1-j)*6;out[at++]=(char)(j?0x80|((c>>shift)&63):(n==2?0xc0:n==3?0xe0:0xf0)|(c>>shift));}
  }
  if(at>=cap)return 0;out[at]=0;return 1;
}
int shell_utf8_decode(const char *s,WCHAR *out,DWORD cap) {
  const uint8_t *p=(const uint8_t *)s;DWORD at=0;
  while(*p){
    uint32_t c=*p++;unsigned n=c<128?0:c>=0xc2 && c<=0xdf?1:c>=0xe0 && c<=0xef?2:c>=0xf0 && c<=0xf4?3:4;
    if(n==4)return 0;
    c&=n?((1u<<(6-n))-1):127;
    for(unsigned j=0;j<n;j++){if((*p&0xc0)!=0x80)return 0;c=(c<<6)|(*p++&63);}
    if((n==1 && c<128) || (n==2 && c<2048) || (n==3 && c<65536) || c>0x10ffff || (c>=0xd800 && c<=0xdfff))return 0;
    if(at+1>=cap)return 0;
    if(c>65535){if(at+2>=cap)return 0;out[at++]=(WCHAR)(0xd800+((c-0x10000)>>10));c=0xdc00+((c-0x10000)&1023);}
    out[at++]=(WCHAR)c;
  }
  if(at>=cap)return 0;out[at]=0;return 1;
}
int shell_mkdirs(const char *path) {
  char p[260];if(!shell_copy(p,sizeof(p),path))return 0;
  if(!p[0] || p[1]!=':' || (p[2]!='\\' && p[2]!='/')){SetLastError(123);return 0;}
  for(unsigned i=3;;i++) {
    if(p[i]!='\\' && p[i]!='/' && p[i])continue;
    char c=p[i];p[i]=0;
    if(!CreateDirectoryA(p,0)) {
      DWORD e=GetLastError(),attr=GetFileAttributesA(p);
      if((e!=183 && e!=80) || attr==~0u || !(attr&16)){SetLastError(e);return 0;}
    }
    p[i]=c;if(!c)break;
  }
  return 1;
}
/* Machine locations: the common (all-users) folders and, for a process
 * with no profile (SYSTEM tools, the pre-logon bootstrap), the Windows 98
 * single-user layout. */
static const struct {unsigned id;const char *path;} folders[]={
 {0,"C:\\WINDOWS\\Desktop"},{2,"C:\\WINDOWS\\Start Menu\\Programs"},
 {6,"C:\\WINDOWS\\Favorites"},{21,"C:\\WINDOWS\\Templates"},
 {5,"C:\\Documents"},{7,"C:\\WINDOWS\\Start Menu\\Programs\\StartUp"},
 {8,"C:\\WINDOWS\\Recent"},{9,"C:\\WINDOWS\\SendTo"},
 {11,"C:\\WINDOWS\\Start Menu"},{16,"C:\\WINDOWS\\Desktop"},
 {20,"C:\\WINDOWS\\FONTS"},{22,"C:\\WINDOWS\\Start Menu"},
 {23,"C:\\WINDOWS\\Start Menu\\Programs"},{24,"C:\\WINDOWS\\Start Menu\\Programs\\StartUp"},
 {25,"C:\\WINDOWS\\Desktop"},{26,"C:\\WINDOWS\\Application Data"},
 {28,"C:\\WINDOWS\\Application Data"},
 {32,"C:\\WINDOWS\\Temporary Internet Files"},{33,"C:\\WINDOWS\\Cookies"},
 {34,"C:\\WINDOWS\\History"},
 {35,"C:\\WINDOWS\\Application Data"},{36,"C:\\WINDOWS"},
 {37,"C:\\WINDOWS\\SYSTEM"},{38,"C:\\Program Files"},
 {40,0},
 {13,"C:\\Documents\\Music"},{14,"C:\\Documents\\Videos"},
 {19,"C:\\WINDOWS\\NetHood"},{27,"C:\\WINDOWS\\PrintHood"},{39,"C:\\Documents\\Pictures"},
 {31,"C:\\WINDOWS\\Favorites"},{45,"C:\\WINDOWS\\Templates"},
 {53,"C:\\Documents\\Music"},{54,"C:\\Documents\\Pictures"},{55,"C:\\Documents\\Videos"},
 {43,"C:\\Program Files\\Common Files"},{46,"C:\\Documents"}
};
extern LONG W32API RegOpenKeyExA(DWORD,const char *,DWORD,DWORD,DWORD *);
extern LONG W32API RegQueryValueExA(DWORD,const char *,void *,DWORD *,void *,DWORD *);
extern LONG W32API RegCloseKey(DWORD);
extern DWORD W32API GetEnvironmentVariableA(const char *,char *,DWORD);
/* sec-user-05 (user-security-contract.md 8.2): the personal folders of a
 * profile session. The current user's HKCU Shell Folders value wins (the
 * broker provisions it from the same committed profile root); otherwise the
 * folder is derived from USERPROFILE, which the kernel generated from the
 * committed root and Win32 startup DOS-spelled. A registry string or an
 * environment value is a location, never an authority: the kernel checks
 * every access under the user's own rights. */
static const struct {unsigned id;const char *name,*suffix;} personal[]={
  {0,"Desktop","Documents\\Desktop"},{16,"Desktop","Documents\\Desktop"},
  {2,"Programs","Start Menu\\Programs"},{5,"Personal","Documents"},
  {6,"Favorites","Favorites"},{7,"Startup","Start Menu\\Programs\\StartUp"},
  {8,"Recent","Recent"},{9,"SendTo","SendTo"},{11,"Start Menu","Start Menu"},
  {21,"Templates","Templates"},{26,"AppData","Application Data"},
  {28,"Local AppData","Local Settings\\Application Data"},
  {32,"Cache","Temporary Internet Files"},{33,"Cookies","Cookies"},
  {34,"History","History"},{40,0,""},
  {13,"My Music","Documents\\Music"},{14,"My Video","Documents\\Videos"},
  {19,"NetHood","NetHood"},{27,"PrintHood","PrintHood"},{39,"My Pictures","Documents\\Pictures"}};
static const unsigned personal_ids[]={5,5,13,6,23,14,24,25,12,26,16,17,20,21,22,4,9,10,27,28,8};
/* USERPROFILE as an absolute drive path without "." or ".." components. */
static int profile_root(char out[200])
{
  DWORD n=GetEnvironmentVariableA("USERPROFILE",out,200);
  if(!n || n>=200 || n<4 || out[1]!=':' || (out[2]!='\\' && out[2]!='/'))return 0;
  for(DWORD i=2;i<n;i++){
    if(out[i]=='/')out[i]='\\';
    if(out[i]=='\\' && out[i+1]=='.' && (!out[i+2] || out[i+2]=='\\' || out[i+2]=='/' ||
       (out[i+2]=='.' && (!out[i+3] || out[i+3]=='\\' || out[i+3]=='/'))))return 0;
  }
  while(n>3 && out[n-1]=='\\')out[--n]=0;
  return 1;
}
/* The native My Documents Target page persists independently of HOME. Read
 * the same per-session record through normal Win32 file access; permissions
 * remain enforced by the kernel. No profile migration or file movement. */
static int document_dos_path(const char *native,char out[260])
{
  const char *rest=native; unsigned drive='C',at=0;
  if(native[0]=='/') {
    if(native[1]=='m' && native[2]=='n' && native[3]=='t' && native[4]=='/' &&
       ((native[5]>='a' && native[5]<='z') || (native[5]>='A' && native[5]<='Z')) && native[6]=='/') { drive=(unsigned char)native[5]; rest=native+7; }
    else rest=native+1;
    out[at++]=(char)drive; out[at++]=':'; out[at++]='\\';
  }
  for(;*rest;rest++) { if(at==259)return 0; out[at++]=*rest=='/' ? '\\' : *rest; }
  out[at]=0; return 1;
}
extern HANDLE W32API CreateFileW(const WCHAR *,DWORD,DWORD,SECURITY_ATTRIBUTES *,DWORD,DWORD,HANDLE);
extern BOOL W32API CreateDirectoryW(const WCHAR *,SECURITY_ATTRIBUTES *);
extern DWORD W32API GetFileAttributesW(const WCHAR *);
static int redirected_documents(char out[260])
{
  char settings[200],record[260],dos[260],bytes[161];
  DWORD n=GetEnvironmentVariableA("CIUKI_SETTINGS",settings,sizeof(settings));
  if(!n) shell_copy(settings,sizeof(settings),"/system/settings/desktop.cfg");
  else if(n>=sizeof(settings))return 0;
  unsigned end=0;
  for(unsigned i=0;settings[i];i++)if(settings[i]=='/' || settings[i]=='\\')end=i+1;
  if(!end || end+17>=sizeof(record))return 0;
  w32_copy(record,settings,end); shell_copy(record+end,sizeof(record)-end,"documents.target");
  if(!document_dos_path(record,dos))return 0;
  WCHAR wide[260]; if(!shell_utf8_decode(dos,wide,260))return 0;
  HANDLE f=CreateFileW(wide,0x80000000u,7,0,3,0,0); if(f==K32_INVALID)return 0;
  DWORD used=0; BOOL read=ReadFile(f,bytes,sizeof(bytes),&used,0); CloseHandle(f);
  if(!read || used<2 || used==sizeof(bytes) || bytes[0]!='/' || bytes[used-1]!='\n')return 0;
  bytes[used-1]=0;
  for(unsigned i=0;i<used-1;i++)if((unsigned char)bytes[i]<32 || bytes[i]=='\\')return 0;
  if(!document_dos_path(bytes,dos) || !shell_utf8_decode(dos,wide,260))return 0;
  return shell_copy(out,260,dos); /* UTF-8 until the public A/W boundary */
}
static int registry_location(const char *path,DWORD bytes)
{
  if(bytes<4 || bytes>260 || path[bytes-1] || path[1]!=':' || path[2]!='\\' ||
     !((path[0]>='A' && path[0]<='Z') || (path[0]>='a' && path[0]<='z')))return 0;
  for(DWORD i=0;i+1<bytes;i++)if(!path[i])return 0;
  return 1;
}
static int personal_folder(unsigned id,char out[260],BOOL defaults,const char *default_user) {
  char redirected[260]; WCHAR wide[260];
  /* fx-w98func2: the session's My Documents Target page record; the
   * Default User template and CSIDL defaults (SHGFP_TYPE_DEFAULT) ignore it. */
  if(id==5 && !defaults && !default_user && redirected_documents(redirected)) {
    if(shell_utf8_decode(redirected,wide,260) && shell_ansi(wide,out,260))return 1;
    SetLastError(1113);return -1;
  }
  for(unsigned i=0;i<sizeof(personal)/sizeof(*personal);i++)if(personal[i].id==id){
    if(personal[i].name && !defaults && !default_user){
      DWORD h,type=0,n=260;
      LONG e=RegOpenKeyExA(0x80000001u,"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders",0,1,&h);
      if(!e){
        e=RegQueryValueExA(h,personal[i].name,0,&type,out,&n);RegCloseKey(h);
        if(!e && type==1 && registry_location(out,n))return 1;
        if(!e){SetLastError(13);return -1;} /* a corrupt value is not replaced silently */
        if(e!=2){SetLastError((DWORD)e);return -1;}
      }else if(e!=2){SetLastError((DWORD)e);return -1;}
    }
    char root[200];
    if(default_user){if(!shell_copy(root,sizeof(root),default_user))return -1;}
    else if(!profile_root(root))return 0;
    char native[64]={0};
    if(w32_strlen(root)>=2 && w32_strlen(root)-2<sizeof(native)){
      for(unsigned j=2;root[j];j++)native[j-2]=root[j]=='\\'?'/':root[j];
    }
    int native_profile=nl_location_native_root(native);
    if(default_user){
      const char *template=nl_name_machine_path(76,true);unsigned j=0;
      while(template[j] && native[j]==template[j])j++;
      if(!template[j] && !native[j])native_profile=1;
    }
    if(native_profile){
      const char *suffix=nl_name_profile_suffix(personal_ids[i],true);
      if(!*suffix)return shell_copy(out,260,root)?1:-1;
      if(!shell_join(out,root,suffix+1))return -1;
      for(char *p=out;*p;p++)if(*p=='/')*p='\\';
      return 1;
    }
    if(!*personal[i].suffix)return shell_copy(out,260,root)?1:-1;
    return shell_join(out,root,personal[i].suffix)?1:-1;
  }
  return 0;
}
static int common_redirect(const char *name,const char *legacy,char out[260]) {
  DWORD h,type=0,n=260;
  LONG e=RegOpenKeyExA(0x80000002u,"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders",0,1,&h);
  if(e){if(e==2)return 0;SetLastError((DWORD)e);return -1;}
  e=RegQueryValueExA(h,name,0,&type,out,&n);RegCloseKey(h);
  if(e==2)return 0;
  if(e){SetLastError((DWORD)e);return -1;}
  if(type!=1 || !registry_location(out,n)){SetLastError(13);return -1;}
  /* An old managed default projects to the native default. A broker-proved
   * external redirection is retained, with ordinary caller authorization on
   * its eventual file accesses. Strings never carry an OWNER credential. */
  DWORD i=0;
  for(;;i++){
    unsigned a=(unsigned char)out[i],b=(unsigned char)legacy[i];
    if(a>='A' && a<='Z')a+=32;if(b>='A' && b<='Z')b+=32;
    if(a!=b)return 1;if(!a)return 0;
  }
}
static BOOL folder_path(char *out,int id,BOOL create,BOOL defaults,const char *default_user) {
  if(!out){SetLastError(87);return 0;}out[0]=0;
  if((unsigned)id&~0xc0ffu){SetLastError(87);return 0;}
  for(unsigned i=0;i<sizeof(folders)/sizeof(*folders);i++)if(folders[i].id==((unsigned)id&255)) {
    char path[260];
    int personal=personal_folder((unsigned)id&255,path,defaults,default_user);
    if(personal<0)return 0;
    if(!personal && (!folders[i].path || !shell_copy(path,260,folders[i].path))){SetLastError(87);return 0;}
    /* Common defaults follow the same immutable IDs as native consumers.
     * The session root chooses a location, never a credential or privilege. */
    char root[200],native[64]={0};
    if(!personal && profile_root(root) && w32_strlen(root)-2<sizeof(native)) {
      for(unsigned j=2;root[j];j++)native[j-2]=root[j]=='\\'?'/':root[j];
      if(nl_location_native_root(native)) {
        static const struct {unsigned csidl,id;const char *name;} common[]={
          {22,35,"Common Start Menu"},{23,36,"Common Programs"},{24,37,"Common Startup"},{25,34,"Common Desktop"},
          {31,42,"Common Favorites"},{35,44,"Common AppData"},{45,43,"Common Templates"},{46,38,"Common Documents"},
          {53,40,"CommonMusic"},{54,39,"CommonPictures"},{55,41,"CommonVideo"}};
        for(unsigned j=0;j<sizeof(common)/sizeof(*common);j++)if(common[j].csidl==((unsigned)id&255)) {
          if(!defaults){int redirected=common_redirect(common[j].name,folders[i].path,path);if(redirected<0)return 0;if(redirected)break;}
          const char *location=nl_name_machine_path(common[j].id,true);
          path[0]=root[0];path[1]=':';
          if(!shell_copy(path+2,258,location)){SetLastError(206);return 0;}
          for(char *p=path+2;*p;p++)if(*p=='/')*p='\\';
        }
      }
    }
    if((create || (id&0x8000)) && !shell_mkdirs(path))return 0;
    return shell_copy(out,260,path);
  }
  SetLastError(87);return 0;
}
BOOL W32API SHGetSpecialFolderPathA(HANDLE w,char *out,int id,BOOL create) {
  (void)w;return folder_path(out,id,create,0,0);
}
/* --- sec-user-05: IsUserAnAdmin is a membership query of the caller's own
 * kernel credential (Administrators, S-1-5-32-544); it grants nothing. --- */
extern BOOL W32API CheckTokenMembership(HANDLE,const void *,BOOL *);
BOOL W32API IsUserAnAdmin(void)
{
  static const uint8_t administrators[16]={1,2,0,0,0,0,0,5,32,0,0,0,0x20,2,0,0};
  BOOL member=0;
  return CheckTokenMembership(0,administrators,&member) && member;
}
/* --- end sec-user-05 --- */
HRESULT W32API SHGetFolderPathA(HANDLE w,int id,HANDLE token,DWORD flags,char *out) {
  (void)w;if(!out)return (HRESULT)0x80070057u;out[0]=0;
  /* fx-installers: CSIDL_DESKTOP (0) is a valid folder here too (Wine
   * shellpath.c CSIDL_Data[0]; SHGetSpecialFolderPath already accepts it). */
  if(flags>1)return (HRESULT)0x80070057u;
  char default_user[200];const char *profile=0;
  if(token){
    if(token!=(HANDLE)(uintptr_t)~(uintptr_t)0)return (HRESULT)0x80004001u;
    if(!IsUserAnAdmin())return (HRESULT)0x80070005u;
    char root[200],native[64]={0};int is_native=0;
    if(profile_root(root) && w32_strlen(root)-2<sizeof(native)){
      for(unsigned j=2;root[j];j++)native[j-2]=root[j]=='\\'?'/':root[j];
      is_native=nl_location_native_root(native);
    }
    if(!shell_copy(default_user,sizeof(default_user),is_native?"C:\\CiukiOS\\System\\Profiles\\Default":"C:\\Windows\\Profiles\\Default"))return (HRESULT)0x80070057u;
    profile=default_user;
  }
  if(!folder_path(out,id,0,flags==1,profile))return (HRESULT)(0x80070000u|GetLastError());
  if(!(id&0xc000)){
    DWORD attributes=GetFileAttributesA(out);
    if(attributes==~0u){DWORD error=GetLastError();out[0]=0;return error==2 || error==3?1:(HRESULT)(0x80070000u|error);}
    if(!(attributes&16)){out[0]=0;return (HRESULT)0x8007010bu;}
  }
  return 0;
}
BOOL W32API SHGetSpecialFolderPathW(HANDLE w,WCHAR *out,int id,BOOL create) {
  if(!out){SetLastError(87);return 0;}out[0]=0;
  char redirected[260];
  if(((unsigned)id&255)==5 && redirected_documents(redirected)) {
    if(!shell_utf8_decode(redirected,out,260)){SetLastError(1113);return 0;}
    if(create || (id&0x8000)) {
      WCHAR path[260];unsigned n=0;
      do {path[n]=out[n];}while(out[n++] && n<260);
      for(unsigned i=3;;i++) {
        if(path[i]!='\\' && path[i])continue;
        WCHAR saved=path[i];path[i]=0;
        if(!CreateDirectoryW(path,0)) {
          DWORD e=GetLastError(),attr=GetFileAttributesW(path);
          if((e!=183 && e!=80) || attr==UINT32_MAX || !(attr&16)){SetLastError(e);return 0;}
        }
        path[i]=saved;if(!saved)break;
      }
    }
    return 1;
  }
  char a[260];return SHGetSpecialFolderPathA(w,a,id,create) && shell_wide(a,out,260);
}
HRESULT W32API SHGetFolderPathW(HANDLE w,int id,HANDLE token,DWORD flags,WCHAR *out) {
  if(!out)return (HRESULT)0x80070057u;out[0]=0;
  /* fx-w98func2: a redirected My Documents keeps its Unicode spelling. */
  char redirected[260];
  if(!token && !flags && ((unsigned)id&255)==5 && redirected_documents(redirected))
    return SHGetSpecialFolderPathW(w,out,id,0)?0:(HRESULT)(0x80070000u|GetLastError());
  /* fx-installers: Microsoft Learn SHGetFolderPath: a missing folder is
   * S_FALSE for the ANSI function and E_FAIL for the Unicode one. */
  char a[260];HRESULT r=SHGetFolderPathA(w,id,token,flags,a);
  if(r==1)return (HRESULT)0x80004005u;
  return r?r:shell_wide(a,out,260)?0:(HRESULT)0x80070057u;
}
#include "known_folders.inc"
