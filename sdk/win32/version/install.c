/* File installation through the ordinary Win32 file API. Builtin providers
 * are immutable; an installer copy is kept beside its installer instead.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#ifdef W32_HOST_MODEL
extern int w32_builtin_version(const char *,uint16_t *) __attribute__((weak));
#else
extern int w32_builtin_version(const char *,uint16_t *);
#endif
extern int32_t W32API _lopen(const char *,int32_t);
extern int32_t W32API _lcreat(const char *,int32_t);
extern int32_t W32API _lclose(int32_t);
extern int32_t W32API LZCopy(int32_t,int32_t);
extern DWORD W32API GetModuleFileNameA(HANDLE,char *,DWORD);
extern DWORD W32API GetFileVersionInfoSizeA(const char *,DWORD *);
extern BOOL W32API GetFileVersionInfoA(const char *,DWORD,DWORD,void *);
extern BOOL W32API VerQueryValueA(const void *,const char *,void **,DWORD *);
extern BOOL W32API CopyFileA(const char *,const char *,BOOL);
typedef struct { DWORD low, high; } vcm_filetime;
#ifdef W32_HOST_MODEL   /* host fixtures that do not model the Windows directory skip the VCM copy */
extern DWORD W32API GetWindowsDirectoryA(char *,DWORD) __attribute__((weak));
extern void W32API GetSystemTimeAsFileTime(vcm_filetime *) __attribute__((weak));
extern DWORD W32API SetFilePointer(HANDLE,LONG,LONG *,DWORD) __attribute__((weak));
#else
extern DWORD W32API GetWindowsDirectoryA(char *,DWORD);
extern void W32API GetSystemTimeAsFileTime(vcm_filetime *);
#endif
static int join(char out[260],const char *dir,const char *name){
  if(!dir || !name || !w32_copy_string(out,260,dir))return 0;
  DWORD n=w32_strlen(out),m=w32_strlen(name);
  if(n && out[n-1]!='\\' && out[n-1]!='/'){if(n>=259)return 0;out[n++]='\\';}
  if(m>=260-n)return 0;w32_copy(out+n,name,m+1);return 1;
}
static int fixed(const char *name,DWORD *ms,DWORD *ls){
  DWORD ignored,n=GetFileVersionInfoSizeA(name,&ignored);if(!n || n>131080)return 0;
  void *p=HeapAlloc(GetProcessHeap(),0,n);if(!p)return 0;
  void *value=0;DWORD bytes=0;
  int ok=GetFileVersionInfoA(name,0,n,p) && VerQueryValueA(p,"\\",&value,&bytes) && bytes>=52;
  if(ok){*ms=w32_u32((uint8_t *)value+8);*ls=w32_u32((uint8_t *)value+12);}
  HeapFree(GetProcessHeap(),0,p);return ok;
}
/* fx-bc-acc1 SY-9, Windows 98 Version Conflict Manager (Resource Kit, "Version Conflicts"): Setup installs its file
 * over a newer one without asking and keeps the newer file in %WinDir%\VCM. Here a VIFF_FORCEINSTALL over a newer
 * version does the same; VCM.LST (apps/sysrecovery/vcm.c) lets System Configuration > Version Conflicts restore it.
 * Best effort: a failure to keep the copy never fails the installation, as the Windows 98 component never asks. */
/* VCM.LST field writers: text or a decimal, then a tab when `tab`; 0 when the line is full. */
static int vcm_text(char *line,DWORD *len,DWORD cap,const char *text,uint64_t number,int tab){
  char digits[24];
  if(!text){DWORD n=0;do{digits[n++]=(char)('0'+number%10);number/=10;}while(number);
    for(DWORD i=0;i<n/2;i++){char c=digits[i];digits[i]=digits[n-1-i];digits[n-1-i]=c;}digits[n]=0;text=digits;}
  DWORD n=w32_strlen(text);
  if(*len+n+2>=cap)return 0;
  w32_copy(line+*len,text,n);*len+=n;if(tab)line[(*len)++]='\t';
  return 1;
}
static int vcm_version(char *line,DWORD *len,DWORD cap,DWORD ms,DWORD ls,int tab){
  DWORD part[4]={ms>>16,ms&65535,ls>>16,ls&65535};
  for(unsigned i=0;i<4;i++){
    if(!vcm_text(line,len,cap,0,part[i],0))return 0;
    if(i<3)line[(*len)++]='.';
  }
  if(tab)line[(*len)++]='\t';
  return 1;
}
static void vcm_keep(const char *to,DWORD dm,DWORD dl,DWORD sm,DWORD sl){
  char windows[260],dir[260],kept[260],line[400];
  if((to[0]|32)!='c' || to[1]!=':' || to[2]!='\\')return;           /* the index names native paths of C: */
#ifdef W32_HOST_MODEL
  if(!GetWindowsDirectoryA || !GetSystemTimeAsFileTime || !SetFilePointer)return;
#endif
  DWORD n=GetWindowsDirectoryA(windows,sizeof(windows));
  if(!n || n>=200 || !join(dir,windows,"VCM"))return;
  CreateDirectoryA(dir,0);
  const char *base=to;for(const char *p=to;*p;p++)if(*p=='\\' || *p=='/')base=p+1;
  if(w32_strlen(base)>40)return;
  int found=0;
  for(unsigned k=1;k<10 && !found;k++){
    char name[64];
    if(k==1)w32_copy(name,base,w32_strlen(base)+1);
    else{
      const char *dot=0;for(const char *p=base;*p;p++)if(*p=='.')dot=p;
      DWORD stem=dot?(DWORD)(dot-base):w32_strlen(base),m=0;
      w32_copy(name,base,stem);m=stem;name[m++]='~';name[m++]=(char)('0'+k);
      w32_copy(name+m,dot?dot:"",dot?w32_strlen(dot)+1:1);
    }
    found=join(kept,dir,name) && GetFileAttributesA(kept)==~0u;
  }
  if(!found || !CopyFileA(to,kept,1))return;
  vcm_filetime ft;GetSystemTimeAsFileTime(&ft);
  uint64_t ticks=((uint64_t)ft.high<<32)|ft.low,unix=ticks>116444736000000000ull?(ticks-116444736000000000ull)/10000000ull:0;
  char target[260];DWORD t=0;target[t++]='/';
  for(const char *p=to+3;*p && t<259;p++)target[t++]=*p=='\\'?'/':*p;
  target[t]=0;
  DWORD len=0;
  const char *kept_name=kept+w32_strlen(dir)+1;
  if(!vcm_text(line,&len,sizeof(line),0,unix,1) || !vcm_text(line,&len,sizeof(line),target,0,1) ||
     !vcm_text(line,&len,sizeof(line),kept_name,0,1) || !vcm_version(line,&len,sizeof(line),dm,dl,1) ||
     !vcm_version(line,&len,sizeof(line),sm,sl,0))return;
  line[len++]='\n';
  char index[260];
  if(!join(index,dir,"VCM.LST"))return;
  HANDLE h=CreateFileA(index,0x40000000u,0,0,4 /* OPEN_ALWAYS */,0x80,0);
  if(h==(HANDLE)(intptr_t)-1)return;
  DWORD wrote;SetFilePointer(h,0,0,2);WriteFile(h,line,(DWORD)len,&wrote,0);CloseHandle(h);
  w32_diag("installer","vcm-keep",target);
}
DWORD W32API VerInstallFileA(DWORD flags,const char *src,const char *dst,const char *srcdir,const char *dstdir,const char *current,char *temporary,DWORD *cap){
  (void)current;
  if(!src || !dst || !cap || !temporary || flags&~3u)return 0x200u;
  if(!*cap){*cap=1;return 0x40000u;}temporary[0]=0;*cap=1;
  char from[260],to[260];if(!join(from,srcdir,src) || !join(to,dstdir,dst))return 0x200u;
  if(GetFileAttributesA(from)==~0u)return 0x10000u;
  uint16_t version[4];int protected=0;
#ifdef W32_HOST_MODEL
  if(w32_builtin_version)
#endif
  protected=w32_builtin_version(dst,version);
  if(protected){
    char exe[260];DWORD n=GetModuleFileNameA(0,exe,260);
    if(!n || n>=260)return 0x800u;
    char *last=0;for(char *p=exe;*p;p++)if(*p=='\\' || *p=='/')last=p;
    if(!last)return 0x800u;*last=0;
    if(!join(to,exe,dst))return 0x800u;
    w32_diag("installer","builtin-copy","application-directory; dll-native shim required");
  }else{
    DWORD sm,sl,dm,dl;
    if(fixed(from,&sm,&sl) && fixed(to,&dm,&dl) && (sm<dm || (sm==dm && sl<dl))){
      if(!(flags&1))return 2|4;                                         /* VIF_MISMATCH | VIF_SRCOLD */
      if(w32_stricmp(from,to))vcm_keep(to,dm,dl,sm,sl);                 /* VIFF_FORCEINSTALL over a newer file */
    }
  }
  if(!w32_stricmp(from,to))return 0;
  /* Setup media commonly names SZDD/KWAJ files *.DL_. LZCopy also copies
   * ordinary input, and preserves ownership of the original raw descriptor. */
  int32_t input=_lopen(from,0);
  if(input<0)return 0x10000u;
  int32_t output=_lcreat(to,0);
  if(output<0){_lclose(input);return 0x800u;}
  int32_t copied=LZCopy(input,output);
  DWORD e=copied<0?GetLastError():0;
  int32_t closed=_lclose(output);
  if(copied>=0 && closed<0)e=GetLastError();
  _lclose(input);
  if(copied>=0 && closed>=0)return 0;
  DeleteFileA(to);
  return copied==-5?0x8000u:e==112?0x100u:e==19?0x40u:e==32?0x480u:e==2 || e==3 || copied==-3?0x10000u:0x800u;
}
static int narrow(const WCHAR *w,char a[260]){
  BOOL used=0;return w && WideCharToMultiByte(1252,0,w,-1,a,260,0,&used)>0 && !used;
}
DWORD W32API VerInstallFileW(DWORD flags,const WCHAR *src,const WCHAR *dst,const WCHAR *srcdir,const WCHAR *dstdir,const WCHAR *current,WCHAR *temporary,DWORD *cap){
  char s[260],d[260],sd[260],dd[260],c[260],tmp[260];
  if(!temporary || !cap || !narrow(src,s) || !narrow(dst,d) || !narrow(srcdir,sd) || !narrow(dstdir,dd) || (current && !narrow(current,c)))return 0x200u;
  DWORD n=*cap;DWORD result=VerInstallFileA(flags,s,d,sd,dd,current?c:0,tmp,&n);
  if(*cap && !(result&0x40000u))temporary[0]=0;*cap=n;return result;
}
