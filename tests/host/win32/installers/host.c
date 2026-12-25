/* Linux adapter for Win32 calls: real files and production registry service.
 * The shim is not guest or original-installer evidence.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _GNU_SOURCE /* fx-installers: FNM_CASEFOLD */
#define _POSIX_C_SOURCE 200809L
#include "../../../../apps/w32srv/registry.h"
#include <assert.h>
#include <dirent.h>
#include <fnmatch.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/file.h>
#include <time.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include "host.h"
#include <w32/user32.h>
#include <ciuki/w32_diagnostics.h>
#include "../../../../sdk/win32/services/files.h"
#pragma clang diagnostic pop
char host_root[1024];
unsigned host_cancel,host_full,host_refusals,host_spawned,host_closed;
static DWORD error;
unsigned host_info_failure;
static HANDLE info_handle;
char host_last_exe[260],host_last_command[32768];
char host_last_environment[4096];
unsigned host_spawn_failures;
DWORD host_spawn_error;
static struct wr_server registry;
static unsigned registry_live;
static int guard_fd=-1;
uint32_t (*host_owner_hook)(uint32_t, uint64_t *);
static uint32_t process_owner(uint32_t pid,uint64_t *start)
{
  if(host_owner_hook)return host_owner_hook(pid,start);
  char name[64],line[2048];snprintf(name,sizeof(name),"/proc/%u/stat",pid);
  FILE *f=fopen(name,"r");if(!f)return errno==ENOENT?1168:1117;
  int ok=fgets(line,sizeof(line),f)!=NULL;fclose(f);if(!ok)return 1117;
  char *p=strrchr(line,')');if(!p || p[1]!=' ' || !p[2])return 13;
  if(p[2]=='Z' || p[2]=='X')return 1168;
  p+=2;
  for(unsigned field=3;field<22;field++){
    p=strchr(p,' ');if(!p)return 13;while(*p==' ')p++;
  }
  char *end;errno=0;unsigned long long ticks=strtoull(p,&end,10);
  if(errno || end==p || (*end && *end!=' '))return 13;
  *start=ticks;return 0;
}
/* Stand in for the broker's single service loop across forked clients. Each
 * acquisition opens its own description: flock also releases on SIGKILL. */
uint32_t w32_server_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
  const struct w32r_request *a=in;
  if(a->op==W32R_PROFILE_ACQUIRE){
    struct w32r_reply *r=out;assert(cap==sizeof(*r));memset(r,0,sizeof(*r));
    r->version=W32R_VERSION;*used=sizeof(*r);
    if(guard_fd>=0){r->error=170;return 0;}
    char path[1400];snprintf(path,sizeof(path),"%s/broker-guard",host_root);
    int fd=open(path,O_CREAT|O_RDWR,0600);assert(fd>=0);
    if(flock(fd,LOCK_EX|LOCK_NB)){assert(errno==EWOULDBLOCK);close(fd);r->error=170;return 0;}
    guard_fd=fd;
  }
  size_t size=0;uint32_t e=wr_dispatch(&registry,(uint32_t)getpid(),in,n,out,cap,&size);*used=(uint32_t)size;
  if(a->op==W32R_PROFILE_RELEASE){assert(guard_fd>=0);assert(!close(guard_fd));guard_fd=-1;}
  return e;
}
static char hive_path[1200];
static char hive_directory[1400];
static int path(const char *w,char *p){
  if(!w || strlen(w)>=260 || w[1]!=':' || (w[2]!='\\' && w[2]!='/')){error=123;return 0;}
  int n=snprintf(p,1400,"%s/%c",host_root,w[0]);assert(n>0 && n<1100);
  for(unsigned i=2;w[i];i++)p[n++]=w[i]=='\\'?'/':w[i];p[n]=0;return 1;
}
static BOOL fail(void){error=errno==ENOENT?2:errno==EEXIST?183:errno==ENOSPC?112:errno==ENOTEMPTY?145:5;return 0;}
DWORD W32API GetLastError(void){return error;}
void W32API SetLastError(DWORD e){error=e;}
HANDLE W32API GetProcessHeap(void){return (HANDLE)1;}
void *W32API HeapAlloc(HANDLE h,DWORD flags,DWORD n){(void)h;return flags&8?calloc(1,n?n:1):malloc(n?n:1);}
BOOL W32API HeapFree(HANDLE h,DWORD flags,void *p){(void)h;(void)flags;free(p);return 1;}
void *W32API HeapReAlloc(HANDLE h,DWORD flags,void *p,DWORD n){(void)h;(void)flags;return realloc(p,n);}
DWORD W32API HeapSize(HANDLE h,DWORD flags,const void *p){(void)h;(void)flags;(void)p;return ~0u;}
BOOL W32API CreateDirectoryA(const char *w,SECURITY_ATTRIBUTES *sa){(void)sa;char p[1400];return path(w,p) && (!mkdir(p,0700) || fail());}
BOOL W32API RemoveDirectoryA(const char *w){char p[1400];return path(w,p) && (!rmdir(p) || fail());}
BOOL W32API DeleteFileA(const char *w){char p[1400];return path(w,p) && (!unlink(p) || fail());}
BOOL W32API MoveFileA(const char *a,const char *b){
  char p[1400],q[1400];
  if(host_info_failure==1 && strstr(a,"INFO2.tmp")){host_info_failure=0;error=1117;return 0;}
  if(!path(a,p) || !path(b,q))return 0;
  struct stat st;if(!stat(q,&st)){error=183;return 0;} /* MoveFileA never replaces */
  return !rename(p,q) || fail();
}
/* A deterministic namespace-alias fixture; its backing is an ordinary host
 * directory so a walker that ignores the flag demonstrably reaches data. */
static int namespace_view(const char *p){
  const char *leaf=p;for(;*p;p++)if(*p=='/' || *p=='\\')leaf=p+1;
  return !strcmp(leaf,"namespace-view");
}
/* This harness models the administrator installer; token membership stays
 * a host-boundary fact, rather than being inferred by the shell. */
BOOL host_administrator=1;
BOOL W32API CheckTokenMembership(HANDLE token,const void *sid,BOOL *member){
  static const uint8_t admin[16]={1,2,0,0,0,0,0,5,32,0,0,0,0x20,2,0,0};
  if(token || !sid || !member){SetLastError(87);return 0;}
  assert(!memcmp(sid,admin,sizeof(admin)));
  *member=!!host_administrator;return 1;
}
DWORD W32API GetFileAttributesA(const char *w){char p[1400];struct stat st;if(!path(w,p) || stat(p,&st)){fail();return ~0u;}
  /* A host mode without owner write is FILE_ATTRIBUTE_READONLY (fx-exeicons: desktop.ini folders). */
  DWORD ro=st.st_mode&0200?0:1;return S_ISDIR(st.st_mode)?16|ro|(namespace_view(w)?CIUKI_FILE_ATTRIBUTE_REPARSE_POINT:0):ro?ro:128;}
/* fx-installers: FILE_ATTRIBUTE_READONLY is the owner-write bit, as GetFileAttributesA reads it. */
BOOL W32API SetFileAttributesA(const char *w,DWORD a){char p[1400];struct stat st;if(!path(w,p) || stat(p,&st))return fail();
  return chmod(p,(a&1)?(st.st_mode&07555):(st.st_mode|0200))?fail():1;}
DWORD W32API GetFullPathNameA(const char *w,DWORD cap,char *p,char **part){
  char source[260],out[260];unsigned ends[130],depth=0,n=3;
  if(strlen(w)>=sizeof(source) || w[1]!=':'){error=123;return 0;}
  strcpy(source,w);for(char *q=source;*q;q++)if(*q=='/')*q='\\';
  out[0]=w[0];out[1]=':';out[2]='\\';out[3]=0;
  char *state=0;
  for(char *word=strtok_r(source+2,"\\",&state);word;word=strtok_r(0,"\\",&state)){
    if(!strcmp(word,"."))continue;
    if(!strcmp(word,"..")){if(depth)n=ends[--depth];out[n]=0;continue;}
    unsigned start=n;if(n>3)out[n++]='\\';size_t count=strlen(word);assert(count<sizeof(out)-n);
    memcpy(out+n,word,count+1);n+=(unsigned)count;ends[depth++]=start;
  }
  if(n>=cap)return n+1;memcpy(p,out,n+1);if(part)*part=0;return n;
}
unsigned host_file_model_us,host_file_barriers;
BOOL host_close_failure;
HANDLE W32API CreateFileA(const char *w,DWORD access,DWORD share,SECURITY_ATTRIBUTES *sa,DWORD disposition,DWORD flags,HANDLE template){
  host_file_model_us+=1000;
  (void)share;(void)sa;(void)flags;(void)template;char p[1400];
  if(!path(w,p))return K32_INVALID;
  if(w[0]=='D' && ((access&0x40010000u) || (flags&0x04000000u) || disposition==1 || disposition==2 || disposition==5)){error=5;return K32_INVALID;}
  int of=access&0x40000000u?O_WRONLY:O_RDONLY;
  if(disposition==1)of|=O_CREAT|O_EXCL;else if(disposition==2)of|=O_CREAT|O_TRUNC;
  int fd=open(p,of,0600);if(fd<0){fail();if(error==183)error=80;return K32_INVALID;}
  HANDLE h=(HANDLE)(intptr_t)(fd+16);
  if(strstr(w,"INFO2.tmp"))info_handle=h;
  return h;
}
BOOL W32API CloseHandle(HANDLE h){
  host_file_model_us+=500;
  if((uintptr_t)h>=0x100000u){host_closed++;return 1;}
  BOOL ok=!close((int)(intptr_t)h-16);
  if(host_close_failure){host_close_failure=0;error=1117;return 0;}
  return ok;
}
BOOL W32API ReadFile(HANDLE h,void *p,DWORD n,DWORD *done,OVERLAPPED *ov){(void)ov;ssize_t r=read((int)(intptr_t)h-16,p,n);*done=r<0?0:(DWORD)r;return r>=0?1:fail();}
BOOL W32API WriteFile(HANDLE h,const void *p,DWORD n,DWORD *done,OVERLAPPED *ov){host_file_model_us+=500+(n+511)/512;(void)ov;if(host_full){*done=0;error=112;return 0;}ssize_t r=write((int)(intptr_t)h-16,p,n);*done=r<0?0:(DWORD)r;return r>=0?1:fail();}
/* fx-openwith round 2: what the shell reads to decide between long and short names (KB Q142275). The host files are
 * real, so the program's header is real: GetBinaryTypeA is kernel32's (sdk/win32/kernel32/paths.c) over them. The FAT
 * alias model: a name that is already 8.3 (letters, digits, '_') is its own alias in upper case, any other name its
 * first six letters/digits, "~1" and the first three of its extension. host_short_names=0: a volume without aliases. */
int host_short_names=1;
DWORD W32API SetFilePointer(HANDLE h,LONG distance,LONG *high,DWORD method){
  (void)high;off_t r=lseek((int)(intptr_t)h-16,distance,method==0?SEEK_SET:method==1?SEEK_CUR:SEEK_END);
  if(r<0){fail();return ~0u;}return (DWORD)r;
}
BOOL W32API GetBinaryTypeA(const char *name,DWORD *type){
  HANDLE h=CreateFileA(name,0x80000000u,3,0,3,0,0);if(h==K32_INVALID)return 0;
  uint8_t mz[64],header[64];DWORD got=0,more=0,kind=~0u;
  BOOL ok=ReadFile(h,mz,sizeof(mz),&got,0);
  if(ok && got>=2 && mz[0]=='M' && mz[1]=='Z'){
    kind=1;DWORD at=got>=64?(DWORD)mz[60]|(DWORD)mz[61]<<8|(DWORD)mz[62]<<16|(DWORD)mz[63]<<24:0;
    if(at>=64 && SetFilePointer(h,(LONG)at,0,0)==at && ReadFile(h,header,sizeof(header),&more,0) && more>=4){
      if(!memcmp(header,"PE\0\0",4))kind=0;
      else if(header[0]=='N' && header[1]=='E')kind=more>0x36 && header[0x36]==1?5:2;
    }
  }
  CloseHandle(h);if(kind==~0u){error=193;return 0;}*type=kind;return 1;
}
static void host_alias(const char *name,char out[13]){
  const char *dot=strrchr(name,'.');size_t length=dot && dot!=name?(size_t)(dot-name):strlen(name);
  char base[64],ext[4];unsigned b=0,e=0;
  for(size_t i=0;i<length && b<63;i++)if((name[i]>='a'&&name[i]<='z')||(name[i]>='A'&&name[i]<='Z')||(name[i]>='0'&&name[i]<='9')||name[i]=='_')base[b++]=(char)((name[i]>='a'&&name[i]<='z')?name[i]-32:name[i]);
  if(dot && dot!=name)for(const char *q=dot+1;*q && e<3;q++)if((*q>='a'&&*q<='z')||(*q>='A'&&*q<='Z')||(*q>='0'&&*q<='9'))ext[e++]=(char)((*q>='a'&&*q<='z')?*q-32:*q);
  int plain=b==length && b<=8 && (!dot || (strlen(dot+1)==e && e<=3));
  if(!plain){if(b>6)b=6;memcpy(base+b,"~1",2);b+=2;}
  base[b]=0;ext[e]=0;snprintf(out,13,"%s%s%s",base,e?".":"",ext);
}
DWORD W32API GetShortPathNameA(const char *w,char *out,DWORD cap){
  char p[1400];struct stat st;
  if(!host_short_names || !path(w,p) || stat(p,&st)){if(!host_short_names)error=50;else fail();return 0;}
  char result[300];size_t at=snprintf(result,sizeof(result),"%.3s",w);char name[260];const char *q=w+3;
  while(*q){
    size_t n=strcspn(q,"\\/");if(n>=sizeof(name))return 0;memcpy(name,q,n);name[n]=0;
    if(n){char alias[13];host_alias(name,alias);if(at>3)result[at++]='\\';at+=(size_t)snprintf(result+at,sizeof(result)-at,"%s",alias);}
    q+=n;if(*q)q++;
  }
  if(at>=cap)return (DWORD)at+1;memcpy(out,result,at+1);return (DWORD)at;
}
DWORD W32API SearchPathA(const char *dir,const char *name,const char *ext,DWORD cap,char *out,char **part){
  (void)dir;(void)name;(void)ext;(void)cap;(void)out;(void)part;error=2;return 0;
}
/* File transport for the production LZ32 provider used by VerInstallFile. */
int32_t W32API _lopen(const char *name,int32_t flags){
  HANDLE h=CreateFileA(name,flags&3?0xc0000000u:0x80000000u,3,0,3,0,0);
  return h==K32_INVALID?-1:(int32_t)(intptr_t)h;
}
int32_t W32API _lcreat(const char *name,int32_t flags){
  (void)flags;HANDLE h=CreateFileA(name,0x40000000u,3,0,2,0,0);
  return h==K32_INVALID?-1:(int32_t)(intptr_t)h;
}
int32_t W32API _lclose(int32_t fd){return CloseHandle((HANDLE)(intptr_t)fd)?0:-1;}
int32_t W32API _llseek(int32_t fd,int32_t offset,int32_t origin){
  off_t at=lseek(fd-16,offset,origin);return at<0 || at>INT32_MAX?-1:(int32_t)at;
}
int32_t W32API _lread(int32_t fd,void *bytes,uint32_t n){
  DWORD got;return ReadFile((HANDLE)(intptr_t)fd,bytes,n,&got,0)?(int32_t)got:-1;
}
int32_t W32API _lwrite(int32_t fd,const void *bytes,uint32_t n){
  DWORD wrote;return WriteFile((HANDLE)(intptr_t)fd,bytes,n,&wrote,0)?(int32_t)wrote:-1;
}
void *w32lz_alloc(uint32_t n){return malloc(n?n:1);}
void w32lz_free(void *p){free(p);}
BOOL W32API FlushFileBuffers(HANDLE h){
  if(host_info_failure==2 && h==info_handle){host_info_failure=0;error=1117;return 0;}
  host_file_model_us+=100000;host_file_barriers++;return !fsync((int)(intptr_t)h-16);}
/* G2: drives C: and E: are fixed disks, D: is a CD-ROM, everything else removable; the clock is fixed. */
DWORD W32API GetDriveTypeA(const char *w){return w && (w[0]=='C' || w[0]=='E')?3:w && w[0]=='D'?5:2;}
int host_recycle_managed,host_recycle_error;
uint32_t host_recycle_uid;
int shell_recycle_host_context(char drive,uint32_t *uid)
{ *uid=host_recycle_uid;return host_recycle_error?host_recycle_error:drive=='C' && host_recycle_managed; }
uint64_t host_capacity=512ull<<20,host_secondary_capacity;
BOOL W32API GetDiskFreeSpaceExA(const char *root,uint64_t *available,uint64_t *total,uint64_t *free){
  uint64_t capacity=root && root[0]=='E' && host_secondary_capacity?host_secondary_capacity:host_capacity;
  if(available)*available=0;if(total)*total=capacity;if(free)*free=0;return 1;
}
static DWORD host_ticks;
DWORD W32API GetTickCount(void){return host_ticks;}
void W32API Sleep(DWORD ms){host_ticks+=ms;}
void W32API GetSystemTime(SYSTEMTIME *t){*t=(SYSTEMTIME){2026,10,3,14,17,46,40,0};}
BOOL W32API SystemTimeToFileTime(const SYSTEMTIME *t,FILETIME *f){(void)t;uint64_t v=(1792000000ull+11644473600ull)*10000000ull;f->low=(DWORD)v;f->high=(DWORD)(v>>32);return 1;}   /* the fixed clock above */
DWORD W32API GetFileSize(HANDLE h,DWORD *high){struct stat st;assert(!fstat((int)(intptr_t)h-16,&st));if(high)*high=(DWORD)((uint64_t)st.st_size>>32);return (DWORD)st.st_size;}
int w32v_open(const void *name,int wide,struct w32v_file *f){char a[260];if(wide){if(!shell_ansi(name,a,260))return 0;name=a;}HANDLE h=CreateFileA(name,0x80000000u,7,0,3,0,0);if(h==K32_INVALID)return 0;f->handle=(uintptr_t)h;f->size=GetFileSize(h,0);return 1;}
int w32v_read(struct w32v_file *f,uint32_t off,void *out,uint32_t n){if(off>f->size || n>f->size-off)return 0;if(lseek((int)f->handle-16,off,SEEK_SET)!=(off_t)off)return 0;DWORD done;return ReadFile((HANDLE)f->handle,out,n,&done,0) && done==n;}
void w32v_close(struct w32v_file *f){CloseHandle((HANDLE)f->handle);}
DWORD W32API GetModuleFileNameA(HANDLE h,char *out,DWORD cap){(void)h;const char *s="C:\\Program Files\\Ciuki Fixture\\setup.exe";return shell_copy(out,cap,s)?(DWORD)strlen(s):cap;}
int w32_builtin_version(const char *path,uint16_t out[4]){const char *base=path;for(const char *p=path;*p;p++)if(*p=='/' || *p=='\\')base=p+1;if(w32_stricmp(base,"gdi32.dll"))return 0;out[0]=4;out[1]=10;out[2]=2222;out[3]=0;return 1;}
BOOL W32API CopyFileA(const char *a,const char *b,BOOL exclusive){
  HANDLE in=CreateFileA(a,0x80000000u,1,0,3,0,0);if(in==K32_INVALID)return 0;
  HANDLE out=CreateFileA(b,0x40000000u,0,0,exclusive?1:2,0,0);if(out==K32_INVALID){CloseHandle(in);return 0;}
  char bytes[4096];DWORD got,wrote;BOOL ok=1;
  do{ok=ReadFile(in,bytes,sizeof(bytes),&got,0);if(ok && got)ok=WriteFile(out,bytes,got,&wrote,0) && wrote==got;}while(ok && got);
  DWORD e=error;CloseHandle(in);CloseHandle(out);if(!ok)DeleteFileA(b);error=e;return ok;
}
struct find {DIR *dir;char path[1400],pattern[260];};
void (*host_scan_hook)(const char *);
uint64_t host_find_filetime;
static BOOL next(struct find *f,WIN32_FIND_DATAA *d){
  struct dirent *e;
  while((e=readdir(f->dir))){if(!strcmp(e->d_name,".") || !strcmp(e->d_name,".."))continue;
    /* fx-installers: Win32 patterns ("*.*" also names files without a dot). */
    if(f->pattern[0] && strcmp(f->pattern,"*.*") && fnmatch(f->pattern,e->d_name,FNM_CASEFOLD))continue;
    memset(d,0,sizeof(*d));assert(strlen(e->d_name)<sizeof(d->name));strcpy(d->name,e->d_name);
    char p[1700];snprintf(p,sizeof(p),"%s/%s",f->path,e->d_name);struct stat st;assert(!stat(p,&st));d->attributes=(S_ISDIR(st.st_mode)?16:128)|(namespace_view(e->d_name)?CIUKI_FILE_ATTRIBUTE_REPARSE_POINT:0);d->size_low=(DWORD)st.st_size;d->size_high=(DWORD)((uint64_t)st.st_size>>32);
    uint64_t ft=host_find_filetime?host_find_filetime:(1791700000ull+11644473600ull)*10000000ull;d->write.low=(DWORD)ft;d->write.high=(DWORD)(ft>>32);return 1;}
  error=18;return 0;
}
HANDLE W32API FindFirstFileA(const char *w,WIN32_FIND_DATAA *d){
  if(host_scan_hook)host_scan_hook(w);
  char p[1400];if(!path(w,p))return K32_INVALID;char *last=strrchr(p,'/');if(!last || !strpbrk(last+1,"*?") || strlen(last+1)>=260){error=2;return K32_INVALID;}*last=0;
  struct find *f=calloc(1,sizeof(*f));assert(f);strcpy(f->path,p);if(strcmp(last+1,"*"))strcpy(f->pattern,last+1);f->dir=opendir(p);
  if(!f->dir)error=3;
  if(!f->dir || !next(f,d)){if(f->dir)closedir(f->dir);free(f);return K32_INVALID;}return f;
}
static int wide_path(const WCHAR *w,char out[260])
{ return shell_ansi(w,out,260); }
HANDLE W32API CreateFileW(const WCHAR *w,DWORD a,DWORD share,SECURITY_ATTRIBUTES *sa,DWORD d,DWORD flags,HANDLE t)
{ char p[260];return wide_path(w,p)?CreateFileA(p,a,share,sa,d,flags,t):K32_INVALID; }
DWORD W32API GetFileAttributesW(const WCHAR *w)
{ char p[260];return wide_path(w,p)?GetFileAttributesA(p):~0u; }
BOOL W32API CreateDirectoryW(const WCHAR *w,SECURITY_ATTRIBUTES *sa)
{ char p[260];return wide_path(w,p)?CreateDirectoryA(p,sa):0; }
BOOL W32API GetFileInformationByHandle(HANDLE h,BY_HANDLE_FILE_INFORMATION *out)
{
  struct stat st;if(fstat((int)(intptr_t)h-16,&st))return fail();
  memset(out,0,sizeof(*out));out->attributes=S_ISDIR(st.st_mode)?16:128;
  out->serial=(DWORD)st.st_dev;out->index_low=(DWORD)st.st_ino;out->index_high=(DWORD)((uint64_t)st.st_ino>>32);
  out->size_low=(DWORD)st.st_size;out->size_high=(DWORD)((uint64_t)st.st_size>>32);out->links=1;
  uint64_t ft=host_find_filetime?host_find_filetime:(1791700000ull+11644473600ull)*10000000ull;
  out->write.low=(DWORD)ft;out->write.high=(DWORD)(ft>>32);return 1;
}
static void wide_find(const WIN32_FIND_DATAA *a,WIN32_FIND_DATAW *w)
{ memset(w,0,sizeof(*w));w->attributes=a->attributes;w->write=a->write;w->creation=a->creation;w->size_low=a->size_low;w->size_high=a->size_high;assert(shell_wide(a->name,w->name,260)); }
HANDLE W32API FindFirstFileW(const WCHAR *w,WIN32_FIND_DATAW *out)
{ char p[260];WIN32_FIND_DATAA a;if(!wide_path(w,p))return K32_INVALID;HANDLE h=FindFirstFileA(p,&a);if(h!=K32_INVALID)wide_find(&a,out);return h; }
BOOL W32API FindNextFileW(HANDLE h,WIN32_FIND_DATAW *out)
{ WIN32_FIND_DATAA a;if(!next(h,&a))return 0;wide_find(&a,out);return 1; }
BOOL W32API FindNextFileA(HANDLE h,WIN32_FIND_DATAA *d){return next(h,d);}
BOOL W32API FindClose(HANDLE h){struct find *f=h;closedir(f->dir);free(f);return 1;}
int W32API MessageBoxA(HANDLE w,const char *text,const char *title,DWORD flags){(void)w;(void)text;(void)title;(void)flags;return host_cancel?2:1;}
/* UI pixels/controls are independently exercised by f5-10C. This adapter
 * explicitly runs file operations with FOF_SILENT. */
struct shell_progress *shell_progress_begin(const SHELL_FILEOP *a){assert(a->flags&4);return 0;}
int shell_progress_tick(struct shell_progress *p,const char *file){(void)p;(void)file;return 1;}
void shell_progress_end(struct shell_progress *p){assert(!p);}
/* fx-instacc round 7: lpApplicationName NULL. ShellExecuteEx passes NULL
 * since fx-instacc round 5 (D9), as Wine 10.0's shell32 SHELL_ExecuteW
 * does, so kernel32 takes the module from the command line (Microsoft
 * Learn, CreateProcessA: "the first white space-delimited token of the
 * command line specifies the module name"; a quoted name runs to its
 * closing quote; an unquoted one containing spaces is tried at each space,
 * shortest first; ".exe" is appended to a name without an extension: Wine
 * 10.0 kernelbase/process.c get_file_name). The model records that module
 * as the image, as before when the shell passed it explicitly. */
static int model_file(const char *w){char p[1400];struct stat st;return path(w,p) && !stat(p,&st) && S_ISREG(st.st_mode);}
static int model_module(const char *name,size_t n,char *out,size_t cap){
  char candidate[1400];if(!n || n+5>sizeof(candidate))return 0;
  memcpy(candidate,name,n);candidate[n]=0;
  const char *dot=strrchr(candidate,'.'),*sep=strrchr(candidate,'\\');
  if(!dot || (sep && dot<sep)){memcpy(candidate+n,".exe",5);if(!model_file(candidate))candidate[n]=0;}
  if(!model_file(candidate))return 0;
  assert(strlen(candidate)<cap);strcpy(out,candidate);return 1;
}
static void command_module(const char *command,char *out,size_t cap){
  const char *s=command;while(*s==' ' || *s=='\t')s++;
  size_t n=*s=='"'?strcspn(s+1,"\""):strcspn(s," \t");
  if(*s=='"'){if(!model_module(s+1,n,out,cap)){assert(n<cap);memcpy(out,s+1,n);out[n]=0;}return;}
  for(size_t at=n;;at+=1+strcspn(s+at+1," \t")){if(model_module(s,at,out,cap))return;if(!s[at])break;}
  assert(n<cap);memcpy(out,s,n);out[n]=0;   /* nothing exists: the first token, the open fails as it would */
}
BOOL W32API CreateProcessA(const char *exe,char *command,SECURITY_ATTRIBUTES *ps,SECURITY_ATTRIBUTES *ts,BOOL inherit,DWORD flags,void *env,const char *cwd,struct shell_startup *s,struct shell_process *p){
  (void)ps;(void)ts;(void)inherit;(void)flags;(void)env;
  assert(s->size==sizeof(*s));assert(command && !strstr(command,"/bin/sh"));
  /* The real kernel32 rejects an empty lpCurrentDirectory before spawning.
   * ShellExecute must normalize its optional empty directory itself. */
  if(cwd && !*cwd){error=3;return 0;}
  char module[260];if(!exe){DWORD kept=error;command_module(command,module,sizeof(module));error=kept;exe=module;}   /* probes leave the last error */
  if(host_spawn_failures){host_spawn_failures--;error=host_spawn_error;return 0;}
  host_last_environment[0]=0;
  if(env){unsigned at=0;for(const char *v=env;*v;v+=strlen(v)+1){size_t n=strlen(v);assert(at+n+2<sizeof(host_last_environment));memcpy(host_last_environment+at,v,n);at+=(unsigned)n;host_last_environment[at++]='\n';host_last_environment[at]=0;}}
  assert(strlen(exe)<sizeof(host_last_exe) && strlen(command)<sizeof(host_last_command));
  strcpy(host_last_exe,exe);strcpy(host_last_command,command);
  FILE *f=fopen(hive_path,"a");assert(f);fprintf(f,"spawn exe=%s command=%s cwd=%s\n",exe,command,cwd?cwd:"");fclose(f);
  host_spawned++;*p=(struct shell_process){(HANDLE)(uintptr_t)(0x100000+host_spawned*2),(HANDLE)(uintptr_t)(0x100001+host_spawned*2),100,101};return 1;
}
void w32_diag(const char *a,const char *b,const char *c){(void)a;(void)b;(void)c;}
/* fx-q3vise: USER for the shell's folder windows. Windows are recorded with
 * their class, title and style; CiukiShellOpenFolder records the Files path
 * the desktop would open, or fails as a refusing desktop does. */
struct host_window host_windows[16];
unsigned host_window_count,host_folder_launches,host_folder_refuse;
char host_folder_launch[16][260];
static char host_classes[4][64];
ATOM W32API RegisterClassA(const WNDCLASSA *c){
  assert(c && c->lpfnWndProc && c->lpszClassName && strlen(c->lpszClassName)<64);
  for(unsigned i=0;i<4;i++)if(!strcmp(host_classes[i],c->lpszClassName)){error=1410;return 0;}
  for(unsigned i=0;i<4;i++)if(!host_classes[i][0]){strcpy(host_classes[i],c->lpszClassName);return (ATOM)(0xc000+i);}
  error=8;return 0;
}
HWND W32API CreateWindowExA(DWORD ex,const char *klass,const char *title,DWORD style,int x,int y,int w,int h,HWND parent,HANDLE menu,HINSTANCE instance,void *param){
  (void)ex;(void)x;(void)y;(void)w;(void)h;(void)menu;(void)instance;(void)param;
  unsigned known=0;for(unsigned i=0;i<4;i++)known|=!strcmp(host_classes[i],klass);
  if(!known || parent || host_window_count==16){error=known?8:1407;return 0;}
  struct host_window *n=&host_windows[host_window_count];
  snprintf(n->klass,sizeof(n->klass),"%s",klass);snprintf(n->title,sizeof(n->title),"%s",title?title:"");
  n->style=style;n->live=1;return (HWND)(uintptr_t)(0x100+4*host_window_count++);
}
static struct host_window *host_window(HWND h){
  uintptr_t v=(uintptr_t)h;if(v<0x100 || (v-0x100)%4 || (v-0x100)/4>=host_window_count)return 0;
  struct host_window *w=&host_windows[(v-0x100)/4];return w->live?w:0;
}
BOOL W32API IsWindow(HWND h){return host_window(h)!=0;}
BOOL W32API DestroyWindow(HWND h){struct host_window *w=host_window(h);if(!w){error=1400;return 0;}w->live=0;return 1;}
LRESULT W32API DefWindowProcA(HWND h,UINT m,WPARAM wp,LPARAM lp){(void)h;(void)m;(void)wp;(void)lp;return 0;}
BOOL W32API CiukiShellOpenFolder(HWND h,const char *path){
  if(!host_window(h)){error=1400;return 0;}
  if(host_folder_refuse){error=5;return 0;}
  assert(host_folder_launches<16 && path && strlen(path)<260);
  strcpy(host_folder_launch[host_folder_launches++],path);return 1;
}
HANDLE W32API GetModuleHandleA(const char *name){(void)name;return 0;}
char host_link_selection[260];unsigned host_link_dialogs;
#include "../../../../sdk/win32/shell/link_dialog.h"
static BOOL W32API host_choose_link(struct link_openfile *o)
{ host_link_dialogs++;assert(o->size>=sizeof(*o) && o->max_file==260);return !host_cancel && host_link_selection[0] && shell_wide(host_link_selection,o->file,o->max_file); }
HANDLE W32API LoadLibraryExA(const char *name,HANDLE file,DWORD flags)
{ (void)file;(void)flags;return !strcmp(name,"comdlg32.dll")?(HANDLE)1:0; }
BOOL W32API FreeLibrary(HANDLE library){(void)library;return 1;}
void *W32API GetProcAddress(HANDLE h,const char *name){(void)h;return !strcmp(name,"GetOpenFileNameW")?(void *)host_choose_link:0;}
void w32_report_refusal(uint32_t why,const char *name,uint32_t code){(void)why;(void)name;(void)code;host_refusals++;}
void *w32r_alloc(uint32_t n){return malloc(n?n:1);}
void w32r_free(void *p){free(p);}
void w32r_pause(void){}
void w32_registry_forget(uint32_t key){(void)key;}
void w32r_last_error(uint32_t e){error=e;}
uint32_t w32r_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used){size_t size=0;uint32_t e=wr_dispatch(&registry,77,in,n,out,cap,&size);*used=(uint32_t)size;return e;}
extern LONG RegCreateKeyA(DWORD,const char *,DWORD *);
extern LONG RegSetValueExA(DWORD,const char *,DWORD,DWORD,const void *,DWORD);
extern LONG RegCloseKey(DWORD);
void host_registry_expand(const char *key,const char *value){DWORD h;assert(!RegCreateKeyA(W32R_HKLM,key,&h));assert(!RegSetValueExA(h,"",0,2,value,(DWORD)strlen(value)+1));assert(!RegCloseKey(h));}
void host_registry(const char *key,const char *name,const char *value){DWORD h;assert(!RegCreateKeyA(W32R_HKLM,key,&h));assert(!RegSetValueExA(h,name,0,1,value,(DWORD)strlen(value)+1));assert(!RegCloseKey(h));}
void host_init(const char *root){
  assert(strlen(root)<sizeof(host_root));strcpy(host_root,root);char p[1400];snprintf(p,sizeof(p),"%s/C",root);assert(!mkdir(p,0700));snprintf(p,sizeof(p),"%s/D",root);assert(!mkdir(p,0700));snprintf(p,sizeof(p),"%s/E",root);assert(!mkdir(p,0700));snprintf(p,sizeof(p),"%s/F",root);assert(!mkdir(p,0700));
  snprintf(hive_directory,sizeof(hive_directory),"%s/hives",root);assert(!mkdir(hive_directory,0700));static struct wr_io io;wr_posix_io(&io,hive_directory);assert(wr_init(&registry,&io,0));registry_live=1;
  registry.process_owner=process_owner;
  snprintf(hive_path,sizeof(hive_path),"%s/spawn.txt",root);
}
void host_finish(void){if(registry_live){assert(!wr_flush(&registry));wr_destroy(&registry);registry_live=0;}}
void host_registry_reboot(void){host_finish();static struct wr_io io;wr_posix_io(&io,hive_directory);assert(wr_init(&registry,&io,0));registry.process_owner=process_owner;registry_live=1;}
char *W32API GetEnvironmentStringsA(void){static const char env[]="PATH=C:\\WINDOWS;C:\\WINDOWS\\SYSTEM\0KEEP=unchanged\0\0";char *p=malloc(sizeof(env));assert(p);memcpy(p,env,sizeof(env));return p;}
BOOL W32API FreeEnvironmentStringsA(char *p){free(p);return 1;}
void host_sparse(const char *w,uint64_t size){char p[1400];assert(path(w,p));int fd=open(p,O_WRONLY|O_CREAT|O_TRUNC,0600);assert(fd>=0);assert(!ftruncate(fd,(off_t)size));assert(!close(fd));}
void host_put_bytes(const char *w,const void *s,size_t n){char p[1400];assert(path(w,p));FILE *f=fopen(p,"wb");assert(f);assert(fwrite(s,1,n,f)==n);assert(!fclose(f));}
void host_put(const char *w,const char *s){char p[1400];assert(path(w,p));FILE *f=fopen(p,"wb");assert(f);assert(fwrite(s,1,strlen(s),f)==strlen(s));assert(!fclose(f));}

/* sec-user-05: a profile session's DOS-spelled USERPROFILE (Win32 startup
 * converts the kernel-generated native value); none without a profile. */
static char host_userprofile[200];
DWORD W32API GetEnvironmentVariableA(const char *name,char *out,DWORD cap)
{
  const char *value=NULL;
  if(!w32_stricmp(name,"USERPROFILE") && host_userprofile[0])value=host_userprofile;
  else { extern char **environ;size_t n=strlen(name);
    for(char **v=environ;v && *v;v++)if(!strncasecmp(*v,name,n) && (*v)[n]=='='){value=*v+n+1;break;}}
  if(!value){error=203;return 0;}
  DWORD n=(DWORD)strlen(value);if(cap<=n)return n+1;
  memcpy(out,value,n+1);return n;
}
void host_profile(const char *name,const char *root)
{
  snprintf(host_userprofile,sizeof(host_userprofile),"%s%s",*root?"C:":"",root);
  for(char *c=host_userprofile;*c;c++)if(*c=='/')*c='\\';
  char p[1400];snprintf(p,sizeof(p),"%s%s",hive_directory,root);
  for(char *c=p+1;;c++)if(!*c || *c=='/'){
    char end=*c;*c=0;assert(!mkdir(p,0700) || errno==EEXIST);*c=end;if(!end)break;
  }
  assert(!wr_select_profile(&registry,name,root));
}
