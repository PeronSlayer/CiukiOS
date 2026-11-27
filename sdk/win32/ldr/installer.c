/* DirectSetup executable admission before import binding or any callback.
 * Authored resource parser, not a filename-only success shim.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/ldr.h>
#include <w32/dxredist.h>
static int text(const uint8_t *p,ULONG n,const char *expected){
  ULONG length=w32_strlen(expected);if(n!=(length+1)*2)return 0;
  for(ULONG i=0;i<=length;i++){
    unsigned a=w32_u16(p+i*2),b=(uint8_t)expected[i];
    if(a>='a' && a<='z')a-=32;if(b>='a' && b<='z')b-=32;
    if(a!=b)return 0;
  }return 1;
}
/* f5-15B: ProductName of the Microsoft DirectX redistributable launchers
 * varies by release ("Microsoft DirectX", "Microsoft DirectX for Windows",
 * the DirectX 3 "Microsoft(R) DirectX for Windows(R)  95" with registered
 * signs, measured on the Diablo shareware CD): the word DirectX in a
 * Microsoft-company image named DXSETUP.EXE is the identity. */
static int contains(const uint8_t *p,ULONG n,const char *word){
  ULONG length=w32_strlen(word);if(n<2 || (n&1))return 0;
  for(ULONG start=0;start+length*2<=n;start+=2){
    ULONG i=0;
    for(;i<length;i++){
      unsigned a=w32_u16(p+start+i*2),b=(uint8_t)word[i];
      if(a>='a' && a<='z')a-=32;if(b>='a' && b<='z')b-=32;
      if(a!=b)break;
    }
    if(i==length)return 1;
  }
  return 0;
}
struct identity {unsigned original,company,product,fixed;};
static int version(const uint8_t *p,ULONG available,unsigned depth,struct identity *id){
  if(depth>4 || available<6)return 0;
  ULONG size=w32_u16(p),values=w32_u16(p+2),type=w32_u16(p+4);
  if(size<8 || size>available || type>1)return 0;
  ULONG at=6;while(at+2<=size && w32_u16(p+at))at+=2;
  if(at+2>size)return 0;
  ULONG key_bytes=at-6+2;at=(at+2+3)&~3u;
  ULONG bytes=type?values*2:values;
  if(at>size || bytes>size-at)return 0;
  const uint8_t *value=p+at;
  if(!depth){
    if(!text(p+6,key_bytes,"VS_VERSION_INFO") || type || bytes!=52 ||
       w32_u32(value)!=0xfeef04bdu || w32_u32(value+36)!=1)return 0;
    id->fixed=1;
  }else if(type){
    if(text(p+6,key_bytes,"OriginalFilename"))id->original=text(value,bytes,"DXSETUP.EXE");
    if(text(p+6,key_bytes,"CompanyName"))id->company=text(value,bytes,"Microsoft Corporation");
    if(text(p+6,key_bytes,"ProductName"))id->product=contains(value,bytes,"DirectX");
  }
  at=(at+bytes+3)&~3u;
  while(at+6<=size){ULONG child=w32_u16(p+at);if(child<6 || child>size-at || !version(p+at,child,depth+1,id))return 0;at=(at+child+3)&~3u;}
  return 1;
}
/* f5-15B: the DirectX 3 DXSETUP.EXE (September 1996, on the Diablo shareware
 * CD) carries no VS_VERSION_INFO at all. Its identity is then structural:
 * the image imports DSETUP.DLL!DirectXSetup or DirectXSetupA by name, which
 * only the redistributable's launcher does. An image with a version resource
 * is judged by that resource alone (the authored parser above). */
static int imports_dsetup(struct w32_pe *p){
  struct w32_directory d=p->dirs[1];
  if(!d.size)return 0;
  for(ULONG i=0;i<256;i++){
    const uint8_t *e=w32_pe_span(p,d.rva+i*20,20);
    if(!e || !w32_u32(e+12))return 0;
    const char *dll=w32_pe_string(p,w32_u32(e+12));
    if(!dll || w32_stricmp(dll,"DSETUP.DLL"))continue;
    ULONG thunks=w32_u32(e)?w32_u32(e):w32_u32(e+16);
    for(ULONG j=0;j<4096;j++){
      const uint8_t *t=w32_pe_span(p,thunks+j*4,4);
      if(!t || !w32_u32(t))break;
      if(w32_u32(t)&0x80000000u)continue;
      const char *name=w32_pe_string(p,w32_u32(t)+2);
      if(name && (!w32_strcmp(name,"DirectXSetupA") || !w32_strcmp(name,"DirectXSetup")))return 1;
    }
  }
  return 0;
}
/* fx-inst-dxredist: the helper DLLs of the package's cabinets, installed
 * through the loaded kernel32 (the process is fully initialised here: thread
 * attached, ntdll loaded). The core runtime is never copied. */
struct k32 {
  struct w32_loader *loader;
  void *(W32API *create)(const char *,ULONG,ULONG,void *,ULONG,ULONG,void *);
  int (W32API *read)(void *,void *,ULONG,ULONG *,void *);
  int (W32API *write)(void *,const void *,ULONG,ULONG *,void *);
  ULONG (W32API *seek)(void *,LONG,LONG *,ULONG);
  ULONG (W32API *get_size)(void *,ULONG *);
  int (W32API *close)(void *);
  void *(W32API *first)(const char *,void *);
  int (W32API *next)(void *,void *);
  int (W32API *done)(void *);
  char installed[64][48];ULONG installed_count;
};
#define INVALID ((void *)(uintptr_t)0xffffffffu)
static void *k_alloc(void *c,uint32_t n){struct k32 *k=c;return k->loader->services->alloc(k->loader->services->opaque,n);}
static void k_free(void *c,void *p,uint32_t n){struct k32 *k=c;k->loader->services->free(k->loader->services->opaque,p,n);}
static int k_list(void *c,const char *dir,int (*each)(void *,const char *),void *arg){
  struct k32 *k=c;char pattern[W32_PATH_MAX];uint8_t data[320];
  ULONG n=w32_strlen(dir);if(n+6>sizeof(pattern))return 1;
  w32_copy(pattern,dir,n);if(n&&dir[n-1]!='\\'&&dir[n-1]!='/')pattern[n++]='\\';
  pattern[n++]='*';pattern[n++]='.';pattern[n++]='*';pattern[n]=0;
  void *h=k->first(pattern,data);if(h==INVALID){w32_diag("installer","dxsetup-helpers","find-first-failed");return 1;}
  do each(arg,(const char *)data+44);while(k->next(h,data));
  k->done(h);return 0;
}
static int k_size(void *c,const char *path,uint32_t *bytes){
  struct k32 *k=c;void *h=k->create(path,0x80000000u,1,0,3,0,0);if(h==INVALID)return 1;
  ULONG n=k->get_size(h,0);k->close(h);if(n==0xffffffffu)return 1;*bytes=n;return 0;
}
static int k_read(void *c,const char *path,uint32_t offset,void *buffer,uint32_t bytes){
  struct k32 *k=c;void *h=k->create(path,0x80000000u,1,0,3,0,0);if(h==INVALID)return 1;
  int bad=0;ULONG got=0;
  if(offset&&k->seek(h,(LONG)offset,0,0)==0xffffffffu)bad=1;
  if(!bad&&bytes&&(!k->read(h,buffer,bytes,&got,0)||got!=bytes))bad=1;
  k->close(h);return bad;
}
static int k_write(void *c,const char *path,const void *data,uint32_t bytes){
  struct k32 *k=c;void *h=k->create(path,0x40000000u,0,0,2,0x80,0);if(h==INVALID)return 1;
  ULONG put=0;int bad=!k->write(h,data,bytes,&put,0)||put!=bytes;
  return k->close(h)==0||bad;
}
static int k_protected(void *c,const char *name){
  struct k32 *k=c;const struct w32_loader *l=k->loader;
  for(ULONG i=0;i<l->builtin_count;i++)if(!w32_stricmp(l->builtins[i].name,name))return 1;
  return 0;
}
static void hex(char *out,uint64_t v){
  /* "9.16.843.0" */
  const unsigned part[4]={(unsigned)(v>>48)&0xffff,(unsigned)(v>>32)&0xffff,(unsigned)(v>>16)&0xffff,(unsigned)v&0xffff};
  for(unsigned i=0;i<4;i++){
    char digits[8];unsigned n=0,x=part[i];do{digits[n++]=(char)('0'+x%10);x/=10;}while(x);
    while(n)*out++=digits[--n];if(i<3)*out++='.';
  }*out=0;
}
static void k_note(void *c,const char *file,const char *status,uint64_t version){
  struct k32 *k=c;char text[160];ULONG at=0;
  for(const char *p=file;*p&&at<80;p++)text[at++]=*p;
  text[at++]=' ';for(const char *p=status;*p&&at<120;p++)text[at++]=*p;
  text[at++]=' ';hex(text+at,version);
  w32_diag("installer","dxsetup-file",text);
  if(!w32_strcmp(status,"installed")&&k->installed_count<64&&w32_strlen(file)<48)
    w32_copy_string(k->installed[k->installed_count++],48,file);
}
static void *resolve(struct w32_loader *l,struct w32_module *k32,const char *name){
  return w32_ldr_proc(l,k32,name,0,0xffffffffu);
}
/* DXSETUP's INF section DllRegisterServer for XACT: the engine registers its
 * own COM class. Best effort: a failure is recorded, never fatal. */
/* noinline: each KiB-sized path buffer must live in its own small frame; inlined into
 * w32_installer_intercept they exceed 4 KiB and the mingw build then needs the CRT's
 * __alloca stack probe, which the freestanding ntdll does not have. */
__attribute__((noinline)) static void register_engines(struct w32_loader *l,struct k32 *k,const char *system){
  for(ULONG i=0;i<k->installed_count;i++){
    const char *name=k->installed[i];
    if(!w32_dxredist_wanted(name)||name[0]!='x'||name[1]!='a'||name[2]!='c'||name[3]!='t')continue;
    char path[W32_PATH_MAX];ULONG n=w32_strlen(system);
    if(n+w32_strlen(name)+2>sizeof(path))continue;
    w32_copy(path,system,n);path[n++]='\\';w32_copy(path+n,name,w32_strlen(name)+1);
    struct w32_error saved=l->error;struct w32_module *m=0;
    if(!w32_ldr_load(l,path,0,&m)){l->error=saved;w32_diag("installer","dxsetup-register",name);continue;}
    long (W32API *reg)(void)=(long (W32API *)(void))w32_ldr_proc(l,m,"DllRegisterServer",0,0xffffffffu);
    char text[96];ULONG at=0;for(const char *p=name;*p&&at<48;p++)text[at++]=*p;
    const char *r=reg&&reg()>=0?" registered":" register-failed";
    for(;*r;r++)text[at++]=*r;text[at]=0;
    w32_diag("installer","dxsetup-register",text);
    w32_ldr_free(l,m);l->error=saved;
  }
}
__attribute__((noinline)) static void install_helpers(struct w32_loader *l,const char *path){
  struct w32_error saved=l->error;struct w32_module *m=0;
  if(!w32_ldr_load(l,"kernel32.dll",0,&m)){l->error=saved;w32_diag("installer","dxsetup-helpers","no-kernel32");return;}
  static struct k32 k;w32_fill(&k,0,sizeof(k));k.loader=l;
  k.create=resolve(l,m,"CreateFileA");k.read=resolve(l,m,"ReadFile");k.write=resolve(l,m,"WriteFile");
  k.seek=resolve(l,m,"SetFilePointer");k.get_size=resolve(l,m,"GetFileSize");k.close=resolve(l,m,"CloseHandle");
  k.first=resolve(l,m,"FindFirstFileA");k.next=resolve(l,m,"FindNextFileA");k.done=resolve(l,m,"FindClose");
  if(k.create&&k.read&&k.write&&k.seek&&k.get_size&&k.close&&k.first&&k.next&&k.done){
    char source[W32_PATH_MAX];ULONG n=0,last=0;
    for(;path[n]&&n<sizeof(source)-2;n++){source[n]=path[n];if(path[n]=='\\'||path[n]=='/')last=n+1;}
    if(last){source[last-1]=0;}else{source[0]='.';source[1]=0;}
    if(last==1||(last==3&&source[1]==':')){source[last-1]=path[last-1];source[last]=0;}
    struct w32_dxr_io io={&k,k_alloc,k_free,k_list,k_size,k_read,k_write,k_protected,k_note};
    struct w32_dxr_result result;
    int count=w32_dxredist_install(&io,source,l->system_directory,&result);
    char text[80];ULONG at=0;
    const unsigned values[4]={(unsigned)count,result.kept,result.failed,result.cabinets};
    const char *labels[4]={"installed="," kept="," failed="," cabinets="};
    for(unsigned i=0;i<4;i++){
      for(const char *p=labels[i];*p;p++)text[at++]=*p;
      char digits[8];unsigned d=0,x=values[i];do{digits[d++]=(char)('0'+x%10);x/=10;}while(x);
      while(d)text[at++]=digits[--d];
    }text[at]=0;
    w32_diag("installer","dxsetup-helpers",text);
    register_engines(l,&k,l->system_directory);
  }else w32_diag("installer","dxsetup-helpers","no-file-api");
  w32_ldr_free(l,m);l->error=saved;
}
int w32_installer_intercept(struct w32_loader *l,const char *path){
  const char *base=path;for(const char *p=path;*p;p++)if(*p=='\\' || *p=='/')base=p+1;
  if(w32_stricmp(base,"DXSETUP.EXE"))return 0;
  struct w32_error saved=l->error;struct w32_module *m=0;
  if(!w32_ldr_load(l,path,W32_LOAD_DATAFILE,&m)){l->error=saved;return 0;}
  const void *data=0;ULONG bytes=0;struct identity id={0};
  int ok=0;
  if(!(m->pe.flags&0x2000)){
    if(w32_pe_resource(&m->pe,(struct w32_resource_key){16,0},(struct w32_resource_key){1,0},0xffffffffu,&data,&bytes))
      ok=bytes<=65535 && version(data,bytes,0,&id) && id.fixed && id.original && id.company && id.product;
    else ok=imports_dsetup(&m->pe);
  }
  w32_ldr_free(l,m);l->error=saved;
  if(ok){
    w32_diag("installer","dxsetup","already-installed-" W32_DX_VERSION_STRING);
    install_helpers(l,path);
  }
  return ok;
}
