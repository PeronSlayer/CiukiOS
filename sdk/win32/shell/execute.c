/* Shell dispatch preserves executable, argument tail and cwd separately.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/shell.h>
#include <w32/shims.h>
#include <w32/user32.h>
extern LONG W32API RegOpenKeyExA(DWORD,const char *,DWORD,DWORD,DWORD *);
extern LONG W32API RegQueryValueExA(DWORD,const char *,DWORD *,DWORD *,void *,DWORD *);
extern LONG W32API RegCloseKey(DWORD);
extern LONG W32API RegEnumKeyExA(DWORD,DWORD,char *,DWORD *,void *,char *,DWORD *,void *);
extern char *W32API GetEnvironmentStringsA(void);
extern BOOL W32API FreeEnvironmentStringsA(char *);
#ifdef W32_HOST_MODEL
#define DDE_OPTIONAL __attribute__((weak))
#else
#define DDE_OPTIONAL
#endif
typedef void *(W32API *shell_dde_callback)(UINT,UINT,void *,uintptr_t,uintptr_t,void *,uintptr_t,uintptr_t);
extern UINT W32API DdeInitializeA(DWORD *,shell_dde_callback,DWORD,DWORD) DDE_OPTIONAL;
extern uintptr_t W32API DdeCreateStringHandleA(DWORD,const char *,int) DDE_OPTIONAL;
extern BOOL W32API DdeFreeStringHandle(DWORD,uintptr_t) DDE_OPTIONAL;
extern uintptr_t W32API DdeConnect(DWORD,uintptr_t,uintptr_t,void *) DDE_OPTIONAL;
extern uintptr_t W32API DdeClientTransaction(void *,DWORD,uintptr_t,uintptr_t,UINT,UINT,DWORD,DWORD *) DDE_OPTIONAL;
extern BOOL W32API DdeDisconnect(uintptr_t) DDE_OPTIONAL;
extern BOOL W32API DdeUninitialize(DWORD) DDE_OPTIONAL;
extern DWORD W32API GetTickCount(void);
extern void W32API Sleep(DWORD);
static const char *base(const char *s){const char *p=s;for(;*s;s++)if(*s=='\\' || *s=='/')p=s+1;return p;}
static const char *extension(const char *s){const char *p=base(s),*ext="";for(;*p;p++)if(*p=='.')ext=p;return ext;}
static int read_default(const char *key,char *out,DWORD cap,int expand){
  DWORD h=0,n=cap,type=0;
  if(RegOpenKeyExA(0x80000000u,key,0,0x20019,&h))return 0;
  LONG e=RegQueryValueExA(h,"",0,&type,out,&n);RegCloseKey(h);
  if(e || (type!=1 && !(expand && type==2)) || !n || n>cap || out[n-1])return 0;
  for(DWORD i=0;i+1<n;i++)if(!out[i])return 0;
  if(type==2){
    char *input=shell_alloc(n),*value=shell_alloc(cap);if(!input || !value){shell_free(input);shell_free(value);return 0;}
    w32_copy(input,out,n);DWORD at=0;int ok=1;
    for(const char *p=input;*p && ok;){
      const char *end=0;if(*p=='%')for(const char *q=p+1;*q;q++)if(*q=='%'){end=q;break;}
      int variable=end && end>p+1 && end-p<256;
      for(const char *q=p+1;variable && q<end;q++)if(*q=='"' || *q==' ' || *q=='\t' || *q=='\\' || *q=='/')variable=0;
      if(variable){
        char name[256];DWORD length=(DWORD)(end-p-1);w32_copy(name,p+1,length);name[length]=0;
        SetLastError(0);DWORD got=GetEnvironmentVariableA(name,value,cap);
        if(got>=cap){ok=0;break;}
        int found=got || !GetLastError();
        const char *q=found?value:p,*stop=found?value+got:end+1;
        while(q<stop && ok){
          DWORD need=*q=='%'?2:1;if(at+need>=cap){ok=0;break;}
          if(*q=='%')out[at++]='%';out[at++]=*q++;
        }
        p=end+1;
      }else{if(at+1>=cap)ok=0;else out[at++]=*p++;}
    }
    if(ok)out[at]=0;shell_free(input);shell_free(value);return ok;
  }
  return 1;
}
/* fx-inst-msi: Windows Installer files are no longer refused; an .msi
 * opens through its Msi.Package association (msiexec /i) like any document. */
static DWORD refused(const char *file){
  for(const char *p=file;*p;p++)if(*p==':' && p!=file+1){w32_diag("refuse","shell-url",file);return 1155;}
  return 0;
}
static int append(char *out,DWORD cap,DWORD *at,const char *s){
  while(*s){if(*at+1>=cap)return 0;out[(*at)++]=*s++;}out[*at]=0;return 1;
}
/* Windows 98 machine App Paths is a ShellExecute fallback after ordinary
 * executable search. Never redirect a qualified shortcut or a document's
 * registered handler through a basename from an unrelated installation. */
static DWORD app_path(const char *file,char target[260],char path[2048])
{
  if(base(file)!=file || !*file)return 2;
  for(const char *p=file;*p;p++)if(*p==':' || *p=='"')return 2;
  char key[384];DWORD at=0,h=0;
  if(!append(key,sizeof(key),&at,"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") ||
     !append(key,sizeof(key),&at,file) || (!*extension(file) && !append(key,sizeof(key),&at,".exe")))return 206;
  DWORD e=(DWORD)RegOpenKeyExA(0x80000002u,key,0,0x20019,&h);if(e)return e;
  DWORD n=260,type=0;e=(DWORD)RegQueryValueExA(h,"",0,&type,target,&n);
  if(!e && (type!=1 || !n || n>260 || target[n-1]))e=13;
  if(!e)for(DWORD i=0;i+1<n;i++)if(!target[i]){e=13;break;}
  if(!e && target[0]=='"'){
    if(n<3 || target[n-2]!='"')e=13;
    else {for(DWORD i=1;i<n-1;i++)target[i-1]=target[i];target[n-3]=0;}
  }
  if(!e && (!(target[0]>='A' && target[0]<='Z') && !(target[0]>='a' && target[0]<='z')))e=13;
  if(!e && (target[1]!=':' || (target[2]!='\\' && target[2]!='/')))e=13;
  if(!e)for(const char *p=target;*p;p++)if(*p=='"'){e=13;break;}
  path[0]=0;
  if(!e){n=2048;type=0;DWORD r=(DWORD)RegQueryValueExA(h,"Path",0,&type,path,&n);
    if(r==2)path[0]=0;
    else if(r)e=r;
    else if(type!=1 || !n || n>2048 || path[n-1])e=13;
    else for(DWORD i=0;i+1<n;i++)if(!path[i]){e=13;break;}
  }
  RegCloseKey(h);return e;
}
static int path_variable(const char *s)
{return (s[0]=='P'||s[0]=='p') && (s[1]=='A'||s[1]=='a') && (s[2]=='T'||s[2]=='t') && (s[3]=='H'||s[3]=='h') && s[4]=='=';}
static DWORD app_environment(const char *prefix,char **result)
{
  *result=0;if(!*prefix)return 0;
  char *old=GetEnvironmentStringsA();if(!old)return 8;
  DWORD size=0;while(size<32767 && (old[size] || old[size+1]))size++;
  if(size==32767){FreeEnvironmentStringsA(old);return 206;}size+=2;
  DWORD extra=w32_strlen(prefix)+7;
  if(size>32767-extra){FreeEnvironmentStringsA(old);return 206;}
  char *env=shell_alloc(size+extra);if(!env){FreeEnvironmentStringsA(old);return 8;}
  DWORD at=0;const char *value="";
  for(const char *p=old;*p;){DWORD n=w32_strlen(p)+1;
    if(n>=6 && path_variable(p))value=p+5;
    else {w32_copy(env+at,p,n);at+=n;}p+=n;
  }
  w32_copy(env+at,"PATH=",5);at+=5;DWORD n=w32_strlen(prefix);w32_copy(env+at,prefix,n);at+=n;
  if(*value){env[at++]=';';n=w32_strlen(value);w32_copy(env+at,value,n);at+=n;}
  env[at++]=0;env[at]=0;FreeEnvironmentStringsA(old);*result=env;return 0;
}
/* printto's extra operands are printer, driver and port, as individually
 * quoted Windows arguments. Reject malformed input before starting a task. */
static int print_operands(const char *parameters,char values[3][1024]){
  const char *p=parameters?parameters:"";
  for(unsigned k=0;k<3;k++){
    while(*p==' ' || *p=='\t')p++;
    if(k && !*p){values[k][0]=0;continue;}
    int quoted=*p=='"';if(quoted)p++;unsigned n=0;
    while(*p && (quoted?*p!='"':*p!=' ' && *p!='\t')){
      if((uint8_t)*p<32 || *p=='"' || n==1023)return 0;
      values[k][n++]=*p++;
    }
    values[k][n]=0;
    if(quoted){if(*p!='"')return 0;p++;if(*p && *p!=' ' && *p!='\t')return 0;}
    if(!n)return 0;
  }
  while(*p==' ' || *p=='\t')p++;
  return !*p;
}
static DWORD association_verb(const char *file,const char *requested,char action[64]) {
  if(requested && *requested) {
    for(const char *p=requested;*p;p++)if(*p=='\\' || *p=='/')return 1155;
    return shell_copy(action,64,requested)?0:206;
  }
  char cls[260],key[520];
  if(read_default(extension(file),cls,sizeof(cls),0) && shell_join(key,cls,"shell")) {
    if(read_default(key,action,64,0) && action[0])return 0;
    char open[520],command[2048];DWORD at=0;
    if(!append(open,sizeof(open),&at,key) || !append(open,sizeof(open),&at,"\\open\\command"))return 206;
    if(!read_default(open,command,sizeof(command),1)) {
      DWORD h=0,n=64;
      if(!RegOpenKeyExA(0x80000000u,key,0,0x20019,&h)) {
        LONG e=RegEnumKeyExA(h,0,action,&n,0,0,0,0);RegCloseKey(h);
        if(!e && n && n<64) {action[n]=0;return 0;}
      }
    }
  }
  shell_copy(action,64,"open");return 0;
}
struct shell_dde {
  DWORD instance;
  uintptr_t service,topic;
  char command[2048],ifexec[2048];
};
static void *W32API dde_callback(UINT type,UINT format,void *conversation,uintptr_t a,uintptr_t b,void *data,uintptr_t x,uintptr_t y) {
  (void)type;(void)format;(void)conversation;(void)a;(void)b;(void)data;(void)x;(void)y;return 0;
}
static void dde_finish(struct shell_dde *d) {
  if(d->service)DdeFreeStringHandle(d->instance,d->service);
  if(d->topic)DdeFreeStringHandle(d->instance,d->topic);
  if(d->instance)DdeUninitialize(d->instance);
}
static DWORD dde_prepare(const char *file,const char *verb,const char *exe,struct shell_dde *d) {
#ifdef W32_HOST_MODEL
  if(!DdeInitializeA)return 0;
#endif
  char cls[260],key[520],app[260],topic[260];DWORD at=0;
  if(!read_default(extension(file),cls,sizeof(cls),0))return 0;
  if(!append(key,sizeof(key),&at,cls) || !append(key,sizeof(key),&at,"\\shell\\") ||
     !append(key,sizeof(key),&at,verb) || !append(key,sizeof(key),&at,"\\ddeexec"))return 206;
  if(!read_default(key,d->command,sizeof(d->command),0) || !d->command[0])return 0;
  DWORD root=at;
  if(!append(key,sizeof(key),&at,"\\application"))return 206;
  if(!read_default(key,app,sizeof(app),0) || !app[0]) {
    shell_copy(app,sizeof(app),base(exe));
    char *dot=0;for(char *p=app;*p;p++)if(*p=='.')dot=p;if(dot)*dot=0;
  }
  at=root;key[at]=0;if(!append(key,sizeof(key),&at,"\\topic"))return 206;
  if(!read_default(key,topic,sizeof(topic),0) || !topic[0])shell_copy(topic,sizeof(topic),"System");
  at=root;key[at]=0;if(!append(key,sizeof(key),&at,"\\ifexec"))return 206;
  if(!read_default(key,d->ifexec,sizeof(d->ifexec),0) || !d->ifexec[0])shell_copy(d->ifexec,sizeof(d->ifexec),d->command);
  if(DdeInitializeA(&d->instance,dde_callback,0x10u,0))return 1156;
  d->service=DdeCreateStringHandleA(d->instance,app,1004);d->topic=DdeCreateStringHandleA(d->instance,topic,1004);
  return d->service && d->topic?0:8;
}
/* 0 means no server answered, 1 processed, >1 a typed refusal. */
static DWORD dde_execute(struct shell_dde *d,const char *file,const char *parameters,BOOL started) {
  if(!d->instance)return 0;
  uintptr_t conversation=DdeConnect(d->instance,d->service,d->topic,0);if(!conversation)return 0;
  const char *templ=started?d->ifexec:d->command;char command[4096];DWORD at=0;command[0]=0;
  for(unsigned i=0;templ[i];i++) {
    const char *part=0;char c[2]={templ[i],0};
    if(templ[i]=='%' && templ[i+1]) {
      char next=templ[++i];
      if(next=='1' || next=='l' || next=='L')part=file;
      else if(next=='*')part=parameters?parameters:"";
      else if(next=='%')part="%";
      else {DdeDisconnect(conversation);return 1155;}
    }
    if(!append(command,sizeof(command),&at,part?part:c)){DdeDisconnect(conversation);return 206;}
  }
  DWORD result=0;BOOL ok=DdeClientTransaction(command,at+1,conversation,0,0,0x4050u,30000,&result)!=0;
  DdeDisconnect(conversation);return ok?1:result&0x4000u?170:1156;
}
/* fx-openwith: a protocol name ("http://..."), not a file name. */
static int has_scheme(const char *s){for(;*s;s++)if(s[0]==':' && s[1]=='/' && s[2]=='/')return 1;return 0;}
/* A blank or a character a shell or switch parser treats specially. */
static int needs_quotes(const char *s){
  for(;*s;s++)for(const char *q=" \t&()[]{}^=;!'+,%`";*q;q++)if(*s==*q)return 1;
  return 0;
}
extern BOOL W32API GetBinaryTypeA(const char *,DWORD *);
extern DWORD W32API GetShortPathNameA(const char *,char *,DWORD);
/* Whether the shell must hand the program short file names whatever the
 * quotes (Microsoft KB Q142275: "if it is a win32 .exe, the shell passes a
 * long name by default (as %1), if it is not, the shell passes the short
 * name"; The Old New Thing 2004-10-20: the shell reads the program's EXE
 * header, a 32-bit program supports long names, a 16-bit one only when it is
 * marked Windows 95-compatible: NE expected Windows version 4.0 or later, at
 * NE+0x3E). A program that cannot be read here (not found, a bare name) is
 * not judged: CiukiOS gives it what the quotes ask, as Windows 98 does when
 * the program path is quoted. */
static int program_short_only(const char *exe){
  char found[260];const char *path=exe;DWORD type=0;int bare=1;
  for(const char *q=exe;*q;q++)if(*q=='\\' || *q=='/' || *q==':')bare=0;
  if(bare){
    DWORD n=SearchPathA(0,exe,".exe",sizeof(found),found,0);
    if(!n || n>=sizeof(found))return 0;
    path=found;
  }
  if(!GetBinaryTypeA(path,&type))return 0;
  if(type==0)return 0;
  if(type!=2)return 1;
  HANDLE h=CreateFileA(path,0x80000000u,3,0,3,0,0);if(h==(HANDLE)(uintptr_t)-1)return 1;
  uint8_t mz[64],ne[64];DWORD got=0,more=0;int marked=0;
  if(ReadFile(h,mz,sizeof(mz),&got,0) && got>=64){
    DWORD at=(DWORD)mz[60]|(DWORD)mz[61]<<8|(DWORD)mz[62]<<16|(DWORD)mz[63]<<24;
    if(at>=64 && SetFilePointer(h,(LONG)at,0,0)==at && ReadFile(h,ne,sizeof(ne),&more,0) && more>0x3f)
      marked=(((unsigned)ne[0x3e]|(unsigned)ne[0x3f]<<8)>=0x0400u);
  }
  CloseHandle(h);return !marked;
}
static DWORD command_for(const char *file,const char *verb,const char *parameters,char *exe,char *command){
  const char *ext=extension(file);char templ[2048];
  /* fx-dosfromwin: a .PIF is a program too (Windows 98 piffile: the
   * program it names runs with its settings); CreateProcess starts it,
   * like .COM and .BAT, through the DOS agent. */
  if(!w32_stricmp(ext,".exe") || !w32_stricmp(ext,".com") || !w32_stricmp(ext,".bat") || !w32_stricmp(ext,".pif") || (!*ext && base(file)==file)){
    if(w32_stricmp(verb,"open"))return 1155;
    if(!shell_copy(exe,260,file))return 206;
    DWORD at=0;command[0]=0;
    if(!append(command,32768,&at,"\"") || !append(command,32768,&at,file) || !append(command,32768,&at,"\""))return 206;
    if(parameters && *parameters && (!append(command,32768,&at," ") || !append(command,32768,&at,parameters)))return 206;
    return 0;
  }
  char cls[260],key[520];
  if(!*ext || !read_default(ext,cls,sizeof(cls),0))return 1155;
  DWORD at=0;key[0]=0;
  if(!append(key,sizeof(key),&at,cls) || !append(key,sizeof(key),&at,"\\shell\\") || !append(key,sizeof(key),&at,verb) || !append(key,sizeof(key),&at,"\\command") || !read_default(key,templ,sizeof(templ),1))return 1155;
  char (*operands)[1024]=0;
  if(!w32_stricmp(verb,"printto")){
    operands=shell_alloc(3*1024);if(!operands)return 8;
    if(!print_operands(parameters,operands)){shell_free(operands);return 87;}
  }
  at=0;command[0]=0;DWORD result=0;
  /* fx-openwith: %0, %1 and %L are the document's full path, as Windows 98's
   * shell hands it and as Wine 10.0 SHELL_ArgifyW (SearchPathW) expands it: a
   * relative or root-relative name that exists becomes drive:\dir\file. A name
   * outside the file system (a URL, a protocol) is kept. Unquoted in the
   * registered command, a path with a blank or a shell-special character gets
   * its quotes here. */
  char whole[260],quoted[300];const char *document=file;
  int exists=!has_scheme(file) && GetFileAttributesA(file)!=0xffffffffu;
  if(exists){
    DWORD n=GetFullPathNameA(file,sizeof(whole),whole,0);
    if(n && n<sizeof(whole))document=whole;
  }
  /* Windows 98 (KB Q142275): a program that supports long names gets them when
   * the registered command quotes %1 and the short (8.3) path when it does not;
   * a program that does not support them (a DOS or unmarked Win16 program)
   * always gets the short path. */
  char program[260];{
    const char *t=templ;while(*t==' ' || *t=='\t')t++;
    int q=*t=='"';if(q)t++;unsigned n=0;
    while(*t && (q?*t!='"':*t!=' ' && *t!='\t') && n<259)program[n++]=*t++;
    program[n]=0;
  }
  /* a command that starts with the document itself ("%1" %*, exefile) runs the document */
  int own=program[0]=='%' && (program[1]=='0' || program[1]=='1' || program[1]=='l' || program[1]=='L');
  int short_only=own ? exists && program_short_only(document) : program[0] && program_short_only(program);
  char shortname[300];int have_short=0;
  if(exists){
    DWORD n=GetShortPathNameA(document,shortname,sizeof(shortname));
    have_short=n && n<sizeof(shortname);
  }
  int inside=0;
  for(unsigned i=0;templ[i];i++){
    const char *sub=0;char c[2]={templ[i],0};
    if(templ[i]=='"')inside=!inside;
    if(templ[i]=='%' && templ[i+1]){
      if(templ[i+1]=='0' || templ[i+1]=='1' || templ[i+1]=='l' || templ[i+1]=='L'){
        int want_short=have_short && (short_only || !inside);
        sub=want_short ? shortname : document;
        if(!want_short && !inside && *document && needs_quotes(document)){
          DWORD q=0,slashes=0;DWORD len=w32_strlen(document);
          while(slashes<len && document[len-1-slashes]=='\\')slashes++;
          if(len+slashes+3>sizeof(quoted)){result=206;break;}
          quoted[q++]='"';w32_copy(quoted+q,document,len);q+=len;
          while(slashes--)quoted[q++]='\\';
          quoted[q++]='"';quoted[q]=0;sub=quoted;
        }
      }
      else if(templ[i+1]>='2' && templ[i+1]<='4' && operands){
        sub=operands[templ[i+1]-'2'];if(!*sub){result=87;break;}
      }
      else if(templ[i+1]=='*')sub=parameters?parameters:"";
      else if(templ[i+1]=='%')sub="%";
      else {result=1155;break;}
      i++;
    }
    if(!append(command,32768,&at,sub?sub:c)){result=206;break;}
  }
  shell_free(operands);if(result)return result;
  const char *p=command;while(*p==' ' || *p=='\t')p++;
  int quote=*p=='"';if(quote)p++;unsigned n=0;
  while(*p && (quote?*p!='"':*p!=' ' && *p!='\t')){if(n==259)return 206;exe[n++]=*p++;}
  exe[n]=0;if(!n || (quote && *p!='"'))return 1155;
  return 0;
}
/* fx-q3vise: folders. On Windows 98 a directory is a Folder object whose
 * "open" (also the default verb) and "explore" verbs show it in an Explorer
 * window: class CabinetWClass, or ExploreWClass for "explore", titled with
 * the folder's name (the default "Display the full path in title bar" is
 * off); Explorer activates the window it already has for that folder.
 * Microsoft Learn, ShellExecuteA: "To open a folder, use ... ShellExecute(
 * handle, NULL, <fully_qualified_path_to_folder>, ...)" and "explore";
 * class names: The Old New Thing, 2015-06-19 ("Why does the class name for
 * Explorer change depending on whether you open it with /e?"), programs
 * find Explorer's window with FindWindow on CabinetWClass. The Installer
 * VISE engine (Quake III Arena demo) opens every Start-menu folder it filled
 * and polls FindWindow("CabinetWClass", <path>) and (..., <name>) for five
 * seconds without pumping messages; before this the open failed with
 * ERROR_NO_ASSOCIATION and ten shortcuts cost fifty seconds of a
 * not-responding installer. CiukiOS shows folders in Files: the desktop
 * starts it on the folder (user32 CiukiShellOpenFolder). The shell keeps,
 * per folder opened by this process, a hidden top-level window of the
 * Explorer class with Explorer's title, so FindWindow and IsWindow answer
 * as with Explorer's window; a second open of the same folder reuses it and
 * starts nothing, as Explorer only activates its window. */
#define FOLDER_WINDOWS 16
static struct {HWND window;BOOL explore;char path[260];} folder_windows[FOLDER_WINDOWS];
extern BOOL W32API CiukiShellOpenFolder(HWND,const char *);
static LRESULT W32API folder_procedure(HWND h,UINT message,WPARAM wp,LPARAM lp){return DefWindowProcA(h,message,wp,lp);}
/* The Files path of a Win32 drive path, as Files maps drives (C: is the
 * root, another drive X: is /mnt/x): apps/files/model.c fm_posix_path. */
static int folder_posix(const char *full,char *out,DWORD cap){
  DWORD at=0;
  char drive=full[0]>='a' && full[0]<='z'?(char)(full[0]-32):full[0];
  if(drive<'A' || drive>'Z' || full[1]!=':' || full[2]!='\\')return 0;
  if(drive!='C'){if(cap<8)return 0;w32_copy(out,"/mnt/",5);out[5]=(char)(drive+32);at=6;}
  for(const char *p=full+2;*p;p++){
    char c=*p=='\\'?'/':*p;
    if(c=='/' && at && out[at-1]=='/')continue;
    if(at+1>=cap)return 0;
    out[at++]=c;
  }
  while(at>1 && out[at-1]=='/')at--;
  out[at]=0;return at>1;
}
static DWORD open_folder(const char *file,BOOL explore){
  char full[260],posix[260],title[260];
  DWORD n=GetFullPathNameA(file,sizeof(full),full,0);
  if(!n || n>=sizeof(full))return n?206:GetLastError();
  while(n>3 && full[n-1]=='\\')full[--n]=0;
  /* A drive root (My Computer's drive window) and UNC folders have no Files
   * launch here: they keep the earlier refusal. */
  if(n<=3 || !folder_posix(full,posix,sizeof(posix)))return 1155;
  if(!shell_copy(title,sizeof(title),base(full)))return 206;
  for(unsigned i=0;i<FOLDER_WINDOWS;i++)if(folder_windows[i].window && folder_windows[i].explore==explore &&
      !w32_stricmp(folder_windows[i].path,full)){
    if(IsWindow(folder_windows[i].window))return 0;
    folder_windows[i].window=0;
  }
  const char *klass=explore?"ExploreWClass":"CabinetWClass";
  WNDCLASSA cls={.lpfnWndProc=folder_procedure,.lpszClassName=klass};
  RegisterClassA(&cls);   /* already registered by an earlier folder: the window creation decides */
  HWND window=CreateWindowExA(0,klass,title,0x80000000u /* WS_POPUP, hidden */,0,0,1,1,0,0,0,0);
  if(!window)return GetLastError()?GetLastError():8;
  if(!CiukiShellOpenFolder(window,posix)){DWORD e=GetLastError();DestroyWindow(window);return e?e:1155;}
  for(unsigned i=0;i<FOLDER_WINDOWS;i++)if(!folder_windows[i].window){
    folder_windows[i].window=window;folder_windows[i].explore=explore;shell_copy(folder_windows[i].path,260,full);break;
  }
  return 0;
}
/* fx-installcompat: a relative lpFile is looked for in lpDirectory first.
 * Wine 10.0 dlls/shell32/shlexec.c SHELL_FindExecutable(lpPath=lpDirectory):
 * a name with a directory part is PathCombine(lpDirectory, lpFile), a bare
 * name is resolved over {lpDirectory, current directory}; an extensionless
 * name tries the program extensions (dlls/shlwapi/path.c
 * PathFileExistsDefExtW order .pif .com .exe .bat .lnk .cmd, of which the
 * shell starts .pif .com .exe .bat), and the found file is fully qualified
 * (GetFullPathName). Its comment states the rule: "ShellExecute specifies the
 * command from psei->lpDirectory if present. Not from the current dir as
 * CreateProcess does". Autorun launchers and installers pass a bare
 * "setup.exe" with lpDirectory set to its folder; CreateProcess alone
 * searched the caller's directories and started another file or none. A
 * name not in lpDirectory keeps the caller's spelling and the CreateProcess
 * search, as before. Drive-, root- and UNC-qualified names and URLs are not
 * relative. */
static int directory_file(const char *file,const char *directory,char out[260]){
  if(!directory || !*directory || !file || !*file)return 0;
  if(file[0]=='\\' || file[0]=='/')return 0;
  for(const char *p=file;*p;p++)if(*p==':' || *p=='"')return 0;
  char joined[260];DWORD at=0;
  if(!append(joined,sizeof(joined)-4,&at,directory))return 0;
  if(joined[at-1]!='\\' && joined[at-1]!='/' && !append(joined,sizeof(joined)-4,&at,"\\"))return 0;
  if(!append(joined,sizeof(joined)-4,&at,file))return 0;
  /* fx-dosfromwin: Wine's order with .pif, now started as well. */
  static const char *const program[]={".pif",".com",".exe",".bat"};
  int found=0;
  if(!*extension(file))
    for(unsigned i=0;i<4 && !found;i++){
      w32_copy(joined+at,program[i],5);
      DWORD attributes=GetFileAttributesA(joined);
      found=attributes!=0xffffffffu && !(attributes&0x10);
    }
  if(!found){
    joined[at]=0;
    found=GetFileAttributesA(joined)!=0xffffffffu;
  }
  if(!found)return 0;
  DWORD n=GetFullPathNameA(joined,260,out,0);
  if(!n || n>=260)return shell_copy(out,260,joined);
  return 1;
}
BOOL W32API ShellExecuteExA(SHELL_EXECUTE *a){
  if(!a || a->size!=sizeof(*a) || !a->file){SetLastError(87);return 0;}
  a->process=0;a->instance=0;
  /* fx-instmore: Diablo's SETUP passes "" for lpDirectory. Wine 10.0
   * SHELL_ExecuteW changes the working directory only for a nonempty
   * string. An empty shell directory therefore inherits the caller's;
   * passing it to CreateProcess instead fails its path validation. */
  const char *directory=a->directory && *a->directory?a->directory:0;
  char located[260];
  const char *file=directory_file(a->file,directory,located)?located:a->file;
  char action[64];DWORD e=association_verb(file,a->verb,action);
  const char *verb=action;
  if(!e)e=refused(file);
  if(!e && (!w32_stricmp(verb,"open") || !w32_stricmp(verb,"explore"))){
    DWORD attributes=GetFileAttributesA(file);
    if(attributes!=0xffffffffu && (attributes&0x10)){
      e=open_folder(file,!w32_stricmp(verb,"explore"));
      if(!e){a->instance=(HANDLE)(uintptr_t)33;return 1;}
      SetLastError(e);a->instance=(HANDLE)(uintptr_t)(e==2 || e==3?e:e==5?5:31);return 0;
    }
  }
  char exe[260];char *command=0;
  if(!e){command=shell_alloc(32768);if(!command)e=8;}
  if(!e)e=command_for(file,verb,a->parameters,exe,command);
  struct shell_dde *dde=shell_alloc(sizeof(*dde));
  if(!dde && !e)e=8;
  if(dde)w32_fill(dde,0,sizeof(*dde));
  if(!e)e=dde_prepare(file,verb,exe,dde);
  DWORD handled=!e?dde_execute(dde,file,a->parameters,0):0;
  if(handled>1)e=handled;
  if(!e && handled==1)a->instance=(HANDLE)(uintptr_t)33;
  if(!e && !handled){
    struct shell_startup s={.size=sizeof(s),.flags=1,.show=(uint16_t)a->show};struct shell_process p={0};
    /* fx-instacc round 5 (D9): the command's own first token is searched
     * (lpApplicationName NULL), as Wine's SHELL_ExecuteW does; a non-NULL
     * lpApplicationName is no longer searched by kernel32. */
    BOOL started=CreateProcessA(0,command,0,0,0,0,0,directory,&s,&p);
    if(!started){
      e=GetLastError();
      if((e==2 || e==3) && base(file)==file && !w32_strcmp(exe,file) && !w32_stricmp(verb,"open")){
        char target[260],extra[2048];DWORD lookup=app_path(file,target,extra);
        if(!lookup){
          char *environment=0;e=command_for(target,verb,a->parameters,exe,command);
          if(!e)e=app_environment(extra,&environment);
          if(!e){started=CreateProcessA(0,command,0,0,0,0,environment,directory,&s,&p);if(!started)e=GetLastError();}
          shell_free(environment);
        }else if(lookup!=2)e=lookup;
      }
    }
    if(started){
      CloseHandle(p.thread);
      if(dde->instance) {
        DWORD begin=GetTickCount();
        do { handled=dde_execute(dde,file,a->parameters,1);if(handled)break;Sleep(10); }
        while((DWORD)(GetTickCount()-begin)<30000);
        if(handled!=1)e=handled?handled:1156;
      }
      if(!e && (a->mask&0x40))a->process=p.process;else CloseHandle(p.process);
      if(!e)a->instance=(HANDLE)(uintptr_t)33;
    }
  }
  if(dde){dde_finish(dde);shell_free(dde);}
  shell_free(command);
  if(e){SetLastError(e);a->instance=(HANDLE)(uintptr_t)(e==2 || e==3?e:e==5?5:31);return 0;}
  return 1;
}
HANDLE W32API ShellExecuteA(HANDLE owner,const char *verb,const char *file,const char *parameters,const char *directory,int show){
  SHELL_EXECUTE a={.size=sizeof(a),.window=owner,.verb=verb,.file=file,.parameters=parameters,.directory=directory,.show=show};
  ShellExecuteExA(&a);return a.instance;
}
BOOL W32API ShellExecuteExW(SHELL_EXECUTE *w){
  if(!w || w->size!=sizeof(*w)){SetLastError(87);return 0;}
  char file[260],verb[64],directory[260];char *params=shell_alloc(32768);
  if(!params){SetLastError(8);return 0;}
  if(!shell_ansi((const WCHAR *)w->file,file,260) || (w->verb && !shell_ansi((const WCHAR *)w->verb,verb,64)) ||
     (w->directory && !shell_ansi((const WCHAR *)w->directory,directory,260)) ||
     (w->parameters && !shell_ansi((const WCHAR *)w->parameters,params,32768))){shell_free(params);SetLastError(1113);return 0;}
  SHELL_EXECUTE a=*w;a.file=file;a.verb=w->verb?verb:0;a.directory=w->directory?directory:0;a.parameters=w->parameters?params:0;
  BOOL ok=ShellExecuteExA(&a);w->process=a.process;w->instance=a.instance;shell_free(params);return ok;
}
HANDLE W32API ShellExecuteW(HANDLE owner,const WCHAR *verb,const WCHAR *file,const WCHAR *parameters,const WCHAR *directory,int show){
  SHELL_EXECUTE a={.size=sizeof(a),.window=owner,.verb=(const char *)verb,.file=(const char *)file,.parameters=(const char *)parameters,.directory=(const char *)directory,.show=show};
  ShellExecuteExW(&a);return a.instance;
}
HANDLE W32API FindExecutableA(const char *file,const char *directory,char *out){
  char located[260];if(file && directory_file(file,directory,located))file=located;
  char *command=shell_alloc(32768);char exe[260];if(!command)return (HANDLE)(uintptr_t)8;
  DWORD e=refused(file);if(!e)e=command_for(file,"open",0,exe,command);
  shell_free(command);if(e || !shell_copy(out,260,exe))return (HANDLE)(uintptr_t)31;
  return (HANDLE)(uintptr_t)33;
}
DWORD W32API SHAppBarMessage(DWORD message,void *data){(void)message;(void)data;return 0;}
extern BOOL W32API CiukiShellNotify(DWORD,void *,BOOL);
BOOL W32API Shell_NotifyIconA(DWORD message,void *data){return CiukiShellNotify(message,data,0);}
BOOL W32API Shell_NotifyIconW(DWORD message,void *data){return CiukiShellNotify(message,data,1);}
void W32API SHChangeNotify(LONG event,ULONG flags,const void *a,const void *b){(void)event;(void)flags;(void)a;(void)b;}
