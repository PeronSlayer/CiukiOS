/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Production server and public API tests. No guest or image construction. */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/w32srv/registry.h"
#include "../../../apps/desktop/session_profile.h"
#include "../../../apps/desktop/desktop_icons_registry.h"
#include "../../../apps/desktop/printconn_exec.h"   /* fx-pointprint c20 */
#include "../../../apps/libprint/printconn_status.h"
#include "../../../sdk/win32/services/files.h"
#include <w32/dxlevel.h>   /* fx-d3d89: the declared DirectX level */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>   /* fx-d3d89 round 4: the faults case times its two walks */
#include <unistd.h>
#define CHECK(x) do { checks++; if(!(x)){fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#x);abort();} } while(0)
static unsigned checks;
struct file {char name[160];uint8_t *data;size_t n;};
/* truncations: write() calls that replace a non-empty file (O_TRUNC); on FAT
 * each publishes with device barriers (tests/host/fs/test_w32srv_atoms.c).
 * slot_truncations: those of a SERVICE.CRS.<slot>; hive_truncations: those of
 * a hive slot *.CRG.<slot> (fx-w32fix round 2: none, slots are rewritten in place). */
struct disk {struct file f[16];int event,fail;size_t cut;unsigned logs,whole_directory_writes,syncs,truncations,slot_truncations,hive_truncations;};
static struct file *file(struct disk *d,const char *name)
{
    struct file *empty=NULL;for(unsigned i=0;i<16;i++){if(!strcmp(d->f[i].name,name))return &d->f[i];if(!d->f[i].name[0])empty=&d->f[i];}
    CHECK(empty);snprintf(empty->name,sizeof(empty->name),"%s",name);return empty;
}
/* fx-wormsauto: the window directory record (owner field included). */
#define WR ((uint32_t)sizeof(struct w32r_window))
static void clear(struct disk *d){for(unsigned i=0;i<16;i++)free(d->f[i].data);memset(d,0,sizeof(*d));}
static void clone(struct disk *out,const struct disk *in)
{
    memset(out,0,sizeof(*out));for(unsigned i=0;i<16;i++)if(in->f[i].name[0]){
        struct file *f=&out->f[i];*f=in->f[i];f->data=malloc(f->n?f->n:1);CHECK(f->data);if(f->n)memcpy(f->data,in->f[i].data,f->n);}
}
static int read_memory(void *o,const char *name,uint8_t **out,size_t *n)
{
    struct disk *d=o;for(unsigned i=0;i<16;i++)if(!strcmp(d->f[i].name,name)){
        *n=d->f[i].n;*out=malloc(*n?*n:1);CHECK(*out);if(*n)memcpy(*out,d->f[i].data,*n);return 1;}
    return 0;
}
static int write_memory(void *o,const char *name,const void *data,size_t n)
{
    struct disk *d=o;d->whole_directory_writes+=!strncmp(name,"SERVICE.CRS.",12);int fail=++d->event==d->fail;struct file *f=file(d,name);d->truncations+=f->n>0;d->slot_truncations+=f->n>0&&!strncmp(name,"SERVICE.CRS.",12);
    d->hive_truncations+=f->n>0&&strstr(name,".CRG.")!=NULL;free(f->data);if(fail&&n>d->cut)n=d->cut;
    f->data=malloc(n?n:1);CHECK(f->data);if(n)memcpy(f->data,data,n);f->n=n;return fail?-1:0;
}
/* fx-w32fix: an existing window-directory slot is rewritten in place from
 * offset 0 (no truncating write): that patch is a whole-directory write and
 * may extend the slot, as the journal append extends SERVICE.CRD. Patching
 * a file that does not exist fails as posix_io.c's open(O_WRONLY) does.
 * fx-w32fix round 2: so is an existing hive slot (*.CRG.<slot>). */
static int patch_memory(void *o,const char *name,size_t off,const void *data,size_t n)
{
    struct disk *d=o;int slot=!strncmp(name,"SERVICE.CRS.",12)||strstr(name,".CRG.")!=NULL;
    unsigned i=0;while(i<16&&strcmp(d->f[i].name,name))i++;
    if(i==16){++d->event;return -1;}
    struct file *f=&d->f[i];d->whole_directory_writes+=!strncmp(name,"SERVICE.CRS.",12)&&!off;int fail=++d->event==d->fail;if(fail&&n>d->cut)n=d->cut;
    if(off+n>f->n){CHECK(!strcmp(name,"SERVICE.CRD")||(slot&&!off));size_t old=f->n;f->data=realloc(f->data,off+n);CHECK(f->data);memset(f->data+old,0,off+n-old);f->n=off+n;}
    if(n)memcpy(f->data+off,data,n);return fail?-1:0;
}
static int sync_memory(void *o,const char *n){(void)n;struct disk *d=o;d->syncs++;return ++d->event==d->fail?-1:0;}
static void log_memory(void *o,const char *n){CHECK(!strncmp(n,"[win32] registry",16));((struct disk *)o)->logs++;}
static struct wr_io io(struct disk *d){return (struct wr_io){d,read_memory,write_memory,patch_memory,sync_memory,log_memory};}
static struct wr_server *current;
static uint32_t client=10,last_error,request_id,corrupt_reply;
static unsigned pauses;
static struct w32r_reply r;
static uint8_t result[W32R_MAX];
/* fx-pointprint c20: the desktop's relay executor (apps/desktop/printconn_exec.c) against this production service. */
static struct wr_server *pcx_server;
static uint32_t pcx_pid,pcx_link_down;
static char pcx_target[W32R_PC_PATH];
static int pcx_launch_value,pcx_launch_calls;
static uint32_t pcx_exchange(void *ctx,const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
    (void)ctx;if(pcx_link_down){pcx_link_down--;return 1062;}
    size_t u=0;if(wr_dispatch(pcx_server,pcx_pid,in,n,out,cap,&u))return 1062;*used=(uint32_t)u;return 0;
}
static void pcx_record(void *ctx,const char *event,uint32_t value){(void)ctx;if(getenv("PCX_TRACE"))fprintf(stderr,"[pcx] %s %u\n",event,value);}
static unsigned pcx_close_calls,pcx_force_calls,pcx_notifies;static int pcx_close_pid;
static int pcx_close_cb(void *ctx,int pid,int force){(void)ctx;pcx_close_calls++;if(force)pcx_force_calls++;pcx_close_pid=pid;return 0;}
static void pcx_notify_cb(void){pcx_notifies++;}
static char pcx_name[W32R_PC_NAME];static unsigned pcx_kind;
static int pcx_launch_cb(void *ctx,unsigned kind,const char *target,const char *name){(void)ctx;pcx_launch_calls++;pcx_kind=kind;snprintf(pcx_target,sizeof(pcx_target),"%s",target);snprintf(pcx_name,sizeof(pcx_name),"%s",name);return pcx_launch_value;}
static uint32_t rpc(struct wr_server *s,uint32_t pid,unsigned op,uint32_t key,const char *path,const char *name,unsigned type,const void *data,uint32_t n,uint32_t index)
{
    uint8_t input[W32R_MAX];struct w32r_request a={1,op,key,index,type,0xf003f,0,(uint32_t)strlen(path)+1,(uint32_t)strlen(name)+1,n};
    if (op==W32R_PROFILE_ACQUIRE || op==W32R_PROFILE_RELEASE || op==W32R_PROCESS_OWNER || op==W32R_PRINT_NOTIFY || op==W32R_PRINT_CONNECT || op==DESK_W32_PROFILE) a.access=0;
    memcpy(input,&a,40);memcpy(input+40,path,a.path_bytes);memcpy(input+40+a.path_bytes,name,a.name_bytes);if(n)memcpy(input+40+a.path_bytes+a.name_bytes,data,n);
    size_t used;CHECK(!wr_dispatch(s,pid,input,40+a.path_bytes+a.name_bytes+n,result,sizeof(result),&used));memcpy(&r,result,40);return r.error;
}
uint32_t w32r_exchange(const void *input,uint32_t n,void *output,uint32_t cap,uint32_t *used)
{
    if(!current)return 1062;
    struct wr_session session={.pid=client};struct w32r_packet p,q;uint32_t at=0,total=0,id=++request_id;
    while(at<n){memset(&p,0,sizeof(p));p.version=1;p.id=id;p.kind=at?W32R_WRITE:W32R_BEGIN;p.total=n;p.offset=at;
        uint32_t chunk=n-at;if(chunk>232)chunk=232;memcpy(p.bytes,(const uint8_t *)input+at,chunk);CHECK(!wr_packet(current,&session,&p,&q));CHECK(!q.error);at+=chunk;CHECK(q.offset==at);total=q.total;}
    CHECK(total<=cap);at=0;
    while(at<total){memset(&p,0,sizeof(p));p.version=1;p.id=id;p.kind=W32R_READ;p.total=total;p.offset=at;CHECK(!wr_packet(current,&session,&p,&q));CHECK(!q.error);
        uint32_t chunk=total-at;if(chunk>232)chunk=232;memcpy((uint8_t *)output+at,q.bytes,chunk);at+=chunk;CHECK(q.offset==at);}
    *used=total;wr_session_close(&session);
    if(corrupt_reply==1)*used=0;
    else if(corrupt_reply==2)((struct w32r_reply *)output)->version=2;
    else if(corrupt_reply==3)((struct w32r_reply *)output)->name_bytes=W32R_NAME;
    else if(corrupt_reply==4)((struct w32r_reply *)output)->data_bytes=W32R_DATA+1;
    else if(corrupt_reply==5)*used=total+1;
    else if(corrupt_reply==6){((struct w32r_reply *)output)->name_bytes=1;((uint8_t *)output)[40]='a';((uint8_t *)output)[41]='b';*used=42;}
    return 0;
}
void w32r_pause(void){pauses++;}
/* fx-gap61 w32r4: the kernel entropy service (call 91) as SystemFunction036
 * sees it: ebx buffer, ecx at most 256, edx 0; -EAGAIN while unseeded. */
static unsigned entropy_calls,entropy_unseeded,entropy_broken,entropy_max;static uintptr_t entropy_last;
int32_t w32r_entropy(void *buffer,uint32_t bytes)
{
    CHECK(buffer&&bytes&&bytes<=256);entropy_calls++;
    if(bytes>entropy_max)entropy_max=bytes;
    if(entropy_broken)return -5;
    if(entropy_unseeded){entropy_unseeded--;return -11;}
    uint8_t *p=buffer;entropy_last=(uintptr_t)p;
    FILE *f=fopen("/dev/urandom","rb");CHECK(f&&fread(p,1,bytes,f)==bytes);fclose(f);return 0;
}
void w32r_last_error(uint32_t e){last_error=e;}
uint32_t last_error_value(void){return last_error;}
void *w32lz_alloc(uint32_t n){return malloc(n?n:1);}
void w32lz_free(void *p){free(p);}
int w32v_open(const void *p,int wide,struct w32v_file *f)
{
    char path[1024];if(wide){unsigned i=0;for(;((const WCHAR *)p)[i]&&i<1023;i++)path[i]=(char)((const WCHAR *)p)[i];path[i]=0;p=path;}
    FILE *in=fopen(p,"rb");if(!in)return 0;if(fseek(in,0,SEEK_END)){fclose(in);return 0;}long n=ftell(in);if(n<0||n>UINT32_MAX){fclose(in);return 0;}
    f->handle=(uintptr_t)in;f->size=(uint32_t)n;return 1;
}
int w32v_read(struct w32v_file *f,uint32_t off,void *out,uint32_t n){return off<=f->size&&n<=f->size-off&&!fseek((FILE *)f->handle,(long)off,SEEK_SET)&&fread(out,1,n,(FILE *)f->handle)==n;}
void w32v_close(struct w32v_file *f){fclose((FILE *)f->handle);}
int32_t _lread(int32_t f,void *b,uint32_t n){return (int32_t)read(f,b,n);}
int32_t _lwrite(int32_t f,const void *b,uint32_t n){return (int32_t)write(f,b,n);}
int32_t _llseek(int32_t f,int32_t o,int32_t w){return (int32_t)lseek(f,o,w);}
int32_t _lclose(int32_t f){return close(f);}
int32_t OpenFile(const char *p,void *o,uint32_t style){(void)o;return open(p,(style&3)==1?O_WRONLY|O_CREAT|O_TRUNC:O_RDONLY,0600);}
int WideCharToMultiByte(uint32_t cp,uint32_t flags,const WCHAR *s,int32_t n,char *out,int32_t cap,const char *fallback,int *used)
{(void)cp;(void)flags;(void)fallback;(void)used;int32_t i=0;while(n<0||i<n){if(i>=cap)return 0;out[i]=(char)s[i];if(!s[i++])break;}return i;}
int MultiByteToWideChar(uint32_t cp,uint32_t flags,const char *s,int32_t n,WCHAR *out,int32_t cap)
{(void)cp;(void)flags;int32_t i=0;while(n<0||i<n){if(i>=cap)return 0;out[i]=(uint8_t)s[i];if(!s[i++])break;}return i;}
#define DECL(ret,n,args) extern ret n args
DECL(LONG,RegCreateKeyA,(uint32_t,const char *,uint32_t *));
DECL(LONG,RegCreateKeyExA,(uint32_t,const char *,uint32_t,char *,uint32_t,uint32_t,void *,uint32_t *,uint32_t *));
DECL(LONG,RegOpenKeyExA,(uint32_t,const char *,uint32_t,uint32_t,uint32_t *));
DECL(LONG,RegOpenKeyW,(uint32_t,const WCHAR *,uint32_t *));
DECL(LONG,RegCreateKeyW,(uint32_t,const WCHAR *,uint32_t *));DECL(LONG,RegDeleteKeyW,(uint32_t,const WCHAR *));   /* fx-regcase */
DECL(LONG,RegCloseKey,(uint32_t));DECL(LONG,RegFlushKey,(uint32_t));
DECL(LONG,RegDeleteKeyA,(uint32_t,const char *));DECL(LONG,RegDeleteValueA,(uint32_t,const char *));
DECL(LONG,RegSetValueExA,(uint32_t,const char *,uint32_t,uint32_t,const uint8_t *,uint32_t));
DECL(LONG,RegSetValueExW,(uint32_t,const WCHAR *,uint32_t,uint32_t,const uint8_t *,uint32_t));
DECL(LONG,RegSetKeyValueW,(uint32_t,const WCHAR *,const WCHAR *,uint32_t,const void *,uint32_t));
DECL(LONG,RegSetKeyValueA,(uint32_t,const char *,const char *,uint32_t,const void *,uint32_t));
DECL(LONG,RegQueryValueExA,(uint32_t,const char *,void *,uint32_t *,uint8_t *,uint32_t *));
DECL(LONG,RegQueryValueExW,(uint32_t,const WCHAR *,void *,uint32_t *,uint8_t *,uint32_t *));
DECL(LONG,RegEnumKeyExA,(uint32_t,uint32_t,char *,uint32_t *,void *,char *,uint32_t *,void *));
DECL(LONG,RegEnumValueA,(uint32_t,uint32_t,char *,uint32_t *,void *,uint32_t *,uint8_t *,uint32_t *));
DECL(LONG,RegQueryInfoKeyA,(uint32_t,char *,uint32_t *,void *,uint32_t *,uint32_t *,uint32_t *,uint32_t *,uint32_t *,uint32_t *,uint32_t *,void *));
DECL(int,GetUserNameA,(char *,uint32_t *));
static uint32_t create(struct wr_server *s,const char *path){CHECK(!rpc(s,10,W32R_CREATE,W32R_HKLM,path,"",0,NULL,0,0));return r.key;}
static void start(struct wr_server *s,struct disk *d){struct wr_io i=io(d);CHECK(wr_init(s,&i,0));current=s;}
static uint32_t get(struct wr_server *s,uint32_t key,const char *name){return rpc(s,10,W32R_QUERY,key,"",name,0,NULL,0,0);}
static void basics(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);uint32_t k=0,disposition=0;
    {
        static const char *const registration[][3]={
            {".js","","JSFile"},{".vbs","","VBSFile"},
            {"JSFile\\ScriptEngine","","JScript"},{"VBSFile\\ScriptEngine","","VBScript"},
            {"WScript.Shell\\CLSID","","{72C24DD5-D70A-438B-8A42-98424B88AFB8}"},
            {"CLSID\\{F935DC22-1CF0-11D0-ADB9-00C04FD58A0B}\\InprocServer32","ThreadingModel","Apartment"},
            {"TypeLib\\{F935DC20-1CF0-11D0-ADB9-00C04FD58A0B}\\1.0\\0\\win32","","C:\\WINDOWS\\SYSTEM\\wshom.ocx"},
            {"JSFile\\shell\\Open\\command","","\"C:\\WINDOWS\\WSCRIPT.EXE\" \"%1\" %*"},
            {"VBSFile\\shell\\Open2\\command","","\"C:\\WINDOWS\\COMMAND\\CSCRIPT.EXE\" \"%1\" %*"}};
        for(unsigned i=0;i<sizeof(registration)/sizeof(*registration);i++) {
            uint32_t handle,type,bytes=512;uint8_t actual[512];
            CHECK(!RegOpenKeyExA(W32R_HKCR,registration[i][0],0,1,&handle));
            CHECK(!RegQueryValueExA(handle,registration[i][1],NULL,&type,actual,&bytes));
            CHECK(type==1 && bytes==strlen(registration[i][2])+1 && !strcmp((char*)actual,registration[i][2]));
            CHECK(!RegCloseKey(handle));
        }
    }
    CHECK(!RegCreateKeyExA(W32R_HKLM,"Software\\Example\\Child",0,NULL,0,0xf003f,NULL,&k,&disposition));CHECK(disposition==1);
    CHECK(!RegCloseKey(k));CHECK(!RegCreateKeyExA(W32R_HKLM,"Software\\Example\\Child",0,NULL,0,0xf003f,NULL,&k,&disposition));CHECK(disposition==2);
    CHECK(!RegSetValueExA(k,NULL,0,1,(const uint8_t *)"hello",5));uint8_t out[32];memset(out,0xcc,sizeof(out));uint32_t size=0,type=99;
    CHECK(!RegQueryValueExA(k,"",NULL,&type,NULL,&size));CHECK(size==5&&type==1);size=4;
    CHECK(RegQueryValueExA(k,NULL,NULL,&type,out,&size)==234);CHECK(size==5&&out[0]==0xcc);size=sizeof(out);
    CHECK(!RegQueryValueExA(k,NULL,NULL,&type,out,&size));CHECK(!memcmp(out,"hello",5)&&out[5]==0xcc);
    CHECK(RegQueryValueExA(k,"missing",NULL,NULL,NULL,&size)==2);CHECK(RegQueryValueExA(k,NULL,(void *)1,NULL,NULL,NULL)==87);
    uint32_t read_only;CHECK(!RegOpenKeyExA(W32R_HKLM,"software\\EXAMPLE\\child",0,1,&read_only));
    CHECK(RegSetValueExA(read_only,"bad",0,3,(uint8_t *)"x",1)==5);CHECK(!RegCloseKey(read_only));
    CHECK(RegOpenKeyExA(W32R_HKLM,"missing",0,1,&read_only)==2);
    CHECK(RegOpenKeyExA(123456,"",0,1,&read_only)==6);
    CHECK(RegCreateKeyExA(W32R_HKLM,"Bad",1,NULL,0,1,NULL,&read_only,NULL)==87);
    CHECK(RegOpenKeyExA(k,"",1,1,&read_only)==87);
    CHECK(RegSetValueExA(k,"type",0,65536,out,1)==87);CHECK(RegSetValueExA(k,"dword",0,4,out,3)==87);
    char name[32];uint32_t count=sizeof(name);size=sizeof(out);
    CHECK(!RegEnumValueA(k,0,name,&count,NULL,&type,out,&size));CHECK(!name[0]&&!count&&type==1&&size==5);
    count=sizeof(name);CHECK(RegEnumValueA(k,1,name,&count,NULL,NULL,NULL,NULL)==259);
    uint32_t parent;CHECK(!RegOpenKeyExA(W32R_HKLM,"Software\\Example",0,0xf003f,&parent));count=1;
    CHECK(RegEnumKeyExA(parent,0,name,&count,NULL,NULL,NULL,NULL)==234);CHECK(count==5);count=sizeof(name);
    CHECK(!RegEnumKeyExA(parent,0,name,&count,NULL,NULL,NULL,NULL));CHECK(!strcmp(name,"Child"));
    uint32_t sub,maxsub,values,maxvalue,maxdata;
    CHECK(!RegQueryInfoKeyA(parent,NULL,NULL,NULL,&sub,&maxsub,NULL,&values,&maxvalue,&maxdata,NULL,NULL));CHECK(sub==1&&maxsub==5&&values==0);
    CHECK(!RegDeleteKeyA(W32R_HKLM,"Software\\Example"));size=32;CHECK(RegQueryValueExA(k,NULL,NULL,NULL,out,&size)==1018);CHECK(!RegCloseKey(k));CHECK(!RegCloseKey(parent));CHECK(RegCloseKey(k)==6);
    CHECK(RegDeleteKeyA(W32R_HKLM,"")==5);CHECK(RegDeleteKeyA(W32R_HKLM,"missing")==2);
    CHECK(RegDeleteValueA(W32R_HKLM,"missing")==2);
    uint32_t cc;CHECK(!RegOpenKeyExA(W32R_HKCC,"Display\\Settings",0,0xf003f,&cc));size=4;CHECK(!RegQueryValueExA(cc,"BitsPerPixel",NULL,&type,out,&size));CHECK(type==4&&out[0]==16);
    CHECK(RegSetValueExA(cc,"BitsPerPixel",0,4,out,4)==5);CHECK(!RegCloseKey(cc));CHECK(!RegCloseKey(W32R_HKDD));
    strcpy(s.user_name,"Ciuki");
    char user[6];count=1;CHECK(!GetUserNameA(user,&count)&&count==6&&last_error==122);count=6;CHECK(GetUserNameA(user,&count)&&!strcmp(user,"Ciuki"));
    uint32_t cu,alias;CHECK(!RegCreateKeyA(W32R_HKCU,"Example",&cu));CHECK(!RegOpenKeyExA(W32R_HKU,".DEFAULT\\example",0,1,&alias));CHECK(!RegCloseKey(alias));CHECK(!RegCloseKey(cu));
    CHECK(!RegCreateKeyA(W32R_HKLM,"CrossEncoding",&cu));
    const uint8_t cp1252[]={0x80,0xe9,0};WCHAR value_name[]={'n',0};
    CHECK(!RegSetValueExA(cu,"n",0,1,cp1252,sizeof(cp1252)));size=sizeof(out);
    CHECK(!RegQueryValueExW(cu,value_name,NULL,&type,out,&size));CHECK(size==6&&w32_u16(out)==0x20ac&&w32_u16(out+2)==0xe9);
    const uint8_t multi[]={0x61,0,0,0,0x62,0,0,0,0,0};CHECK(!RegSetValueExW(cu,value_name,0,7,multi,sizeof(multi)));
    size=sizeof(out);CHECK(!RegQueryValueExA(cu,"n",NULL,&type,out,&size));CHECK(size==5&&!memcmp(out,"a\0b\0\0",5));CHECK(!RegCloseKey(cu));
    /* fx-regcase: as on Windows, U+00DF has no uppercase, so "Straße" is not "STRASSE" but is "STRAßE". */
    WCHAR unicode[]={0x53,0x74,0x72,0x61,0xdf,0x65,0},upper[]={0x53,0x54,0x52,0x41,0xdf,0x45,0};CHECK(!RegCreateKeyA(W32R_HKLM,"STRASSE",&alias));
    CHECK(RegOpenKeyW(W32R_HKLM,unicode,&cu)==2);CHECK(!RegCreateKeyW(W32R_HKLM,unicode,&cu));CHECK(!RegCloseKey(cu));
    CHECK(!RegOpenKeyW(W32R_HKLM,upper,&cu));CHECK(!RegCloseKey(cu));CHECK(!RegDeleteKeyW(W32R_HKLM,unicode));CHECK(!RegCloseKey(alias));
    const WCHAR script_key[]={'S','c','r','i','p','t',0}, script_name[]={'x',0}, script_data[]={0xe9,0};
    CHECK(!RegSetKeyValueW(W32R_HKCU,script_key,script_name,1,script_data,sizeof(script_data)));
    CHECK(!RegOpenKeyExA(W32R_HKCU,"Script",0,0xf003f,&cu));size=sizeof(out);
    CHECK(!RegQueryValueExA(cu,"x",NULL,&type,out,&size)&&size==2&&out[0]==0xe9&&!out[1]);
    CHECK(!RegSetKeyValueA(cu,NULL,"y",4,&size,sizeof(size)));
    CHECK(!RegSetKeyValueW(cu,NULL,NULL,1,script_data,sizeof(script_data)));
    CHECK(RegSetKeyValueW(cu,NULL,NULL,1,NULL,2)==87);
    CHECK(!RegOpenKeyExA(W32R_HKCU,"Script",0,1,&alias));
    CHECK(RegSetKeyValueW(alias,NULL,script_name,1,script_data,sizeof(script_data))==5);
    CHECK(!RegCloseKey(alias));CHECK(!RegCloseKey(cu));
    CHECK(RegSetKeyValueA(123456,"Script","x",3,NULL,0)==6);
    CHECK(!RegFlushKey(W32R_HKLM));current=NULL;CHECK(RegFlushKey(W32R_HKLM)==1062);current=&s;
    for(unsigned i=1;i<=6;i++){corrupt_reply=i;CHECK(RegFlushKey(W32R_HKLM)==13);}corrupt_reply=0;
    wr_destroy(&s);clear(&d);
}
static void limits(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);char key[257],name[257];memset(key,'k',255);key[255]=0;memset(name,'v',255);name[255]=0;
    uint32_t k=create(&s,key);uint8_t *data=malloc(W32R_DATA);CHECK(data);for(uint32_t i=0;i<W32R_DATA;i++)data[i]=(uint8_t)(i*17);
    unsigned types[]={0,1,2,3,4,7};for(unsigned i=0;i<6;i++){
        char v[32];snprintf(v,sizeof(v),"type%u",types[i]);uint32_t n=types[i]==4?4:W32R_DATA;
        CHECK(!rpc(&s,10,W32R_SET,k,"",v,types[i],data,n,0));CHECK(!get(&s,k,v));CHECK(r.type==types[i]&&r.data_bytes==n&&!memcmp(result+40,data,n));}
    CHECK(!rpc(&s,10,W32R_SET,k,"",name,3,data,W32R_DATA,0));
    name[255]='v';name[256]=0;CHECK(rpc(&s,10,W32R_SET,k,"",name,3,data,1,0)==87);
    key[255]='k';key[256]=0;CHECK(rpc(&s,10,W32R_CREATE,W32R_HKLM,key,"",0,NULL,0,0)==87);
    /* Persistence preserves each byte, not merely an interpreted value. */
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);key[255]=0;k=create(&s,key);
    for(unsigned i=0;i<6;i++){char v[32];snprintf(v,sizeof(v),"type%u",types[i]);CHECK(!get(&s,k,v));uint32_t n=types[i]==4?4:W32R_DATA;CHECK(r.type==types[i]&&r.data_bytes==n&&!memcmp(result+40,data,n));}
    for(unsigned i=0;i<40;i++){char v[32];snprintf(v,sizeof(v),"large%u",i);uint32_t e=rpc(&s,10,W32R_SET,k,"",v,3,data,W32R_DATA,0);if(e){CHECK(e==8&&s.hive[0].text<=W32R_TEXT);CHECK(get(&s,k,v)==2);break;}CHECK(i<39);}
    free(data);wr_destroy(&s);clear(&d);
}
/* fx-d3d89 round 4 (lead decision 4, options 3 and 2 of the round-3 report).
 * Option 3: a fixture hive. test_registry.py links this program with
 * -Wl,--wrap=wr_defaults; while fault_fixture is set the production
 * wr_load's component defaults seed nothing, so the SYSTEM hive holds only
 * the fixture keys below and every byte of its commit can be torn. The
 * production storage code (apps/w32srv/storage.c commit, valid,
 * wr_load_hive) runs unchanged: the torn-write logic does not depend on the
 * hive's contents. */
static int fault_fixture;
int __real_wr_defaults(struct wr_server *,unsigned,unsigned,unsigned);
int __wrap_wr_defaults(struct wr_server *s,unsigned width,unsigned height,unsigned bpp)
{
    return fault_fixture ? 1 : __real_wr_defaults(s,width,height,bpp);
}
/* Option 2: the production hive's interior (the bytes-2*FAULT_EDGE cut
 * positions between the edges) is sampled at most FAULT_SAMPLES times
 * whatever its size. The stride is the smallest prime at least
 * interior / FAULT_SAMPLES, rounded up (and at least 3); an odd
 * stride is coprime to 512, and 800 > 512 samples, so the samples still
 * reach every offset within a 512-byte sector. */
#define FAULT_SAMPLES 800u
#define FAULT_EDGE 1024u
static int fault_prime(size_t n){if(n<2)return 0;for(size_t d=2;d*d<=n;d++)if(!(n%d))return 0;return 1;}
static size_t fault_stride(size_t bytes)
{
    size_t interior=bytes>2*FAULT_EDGE ? bytes-2*FAULT_EDGE : 0,p=(interior+FAULT_SAMPLES-1)/FAULT_SAMPLES;
    if(p<3)p=3;while(!fault_prime(p))p++;return p;
}
/* One torn commit of SYSTEM.CRG after `cut` bytes; the old value must load. */
static void fault_cut(const struct disk *base,size_t cut)
{
    struct wr_server s;struct disk d;clone(&d,base);start(&s,&d);uint32_t k=create(&s,"Recovery");CHECK(!rpc(&s,10,W32R_SET,k,"","value",3,"new",3,0));
    CHECK(!wr_directory_commit(&s,1));d.event=0;d.fail=1;d.cut=cut;CHECK(wr_flush(&s)==1016);CHECK(s.hive[0].dirty);wr_destroy(&s);d.fail=0;start(&s,&d);
    k=create(&s,"Recovery");CHECK(!get(&s,k,"value"));CHECK(r.data_bytes==3&&!memcmp(result+40,"old",3));CHECK(d.logs>=1);wr_destroy(&s);clear(&d);
}
/* The committed base, the commit stages 2-4 (sync, marker, sync) and 13 bit
 * flips of a committed slot; returns the bytes of the torn record. The
 * fixture adds 24 keys of one 96-byte value each (a hive of about 6 KiB). */
static size_t fault_base(struct disk *base)
{
    struct wr_server s;start(&s,base);
    for(unsigned i=0;fault_fixture && i<24;i++){
        char path[32];uint8_t data[96];snprintf(path,sizeof(path),"Fixture\\Key%02u",i);for(unsigned j=0;j<96;j++)data[j]=(uint8_t)(i*31+j);
        uint32_t f=create(&s,path);CHECK(!rpc(&s,10,W32R_SET,f,"","data",3,data,96,0));}
    uint32_t k=create(&s,"Recovery");CHECK(!rpc(&s,10,W32R_SET,k,"","value",3,"old",3,0));CHECK(!wr_flush(&s));
    CHECK(!rpc(&s,10,W32R_SET,k,"","value",3,"new",3,0));size_t bytes=s.hive[0].text+40;wr_destroy(&s);
    for(int stage=2;stage<=4;stage++)for(size_t cut=0;cut<=4;cut++){
        struct disk d;clone(&d,base);start(&s,&d);k=create(&s,"Recovery");CHECK(!rpc(&s,10,W32R_SET,k,"","value",3,"new",3,0));CHECK(!wr_directory_commit(&s,1));d.event=0;d.fail=stage;d.cut=cut;
        CHECK(wr_flush(&s)==1016);CHECK(s.hive[0].dirty);wr_destroy(&s);d.fail=0;start(&s,&d);k=create(&s,"Recovery");CHECK(!get(&s,k,"value"));
        CHECK(!memcmp(result+40,"old",3)||!memcmp(result+40,"new",3));wr_destroy(&s);clear(&d);
    }
    struct disk committed;clone(&committed,base);start(&s,&committed);k=create(&s,"Recovery");CHECK(!rpc(&s,10,W32R_SET,k,"","value",3,"new",3,0));CHECK(!wr_flush(&s));wr_destroy(&s);
    struct file *newest=file(&committed,"SYSTEM.CRG.1");
    size_t positions[]={0,4,8,12,16,20,24,28,32,36,40,63,newest->n-1};
    for(unsigned i=0;i<sizeof(positions)/sizeof(*positions);i++){
        struct disk d;clone(&d,&committed);struct file *f=file(&d,"SYSTEM.CRG.1");f->data[positions[i]]^=1;
        start(&s,&d);k=create(&s,"Recovery");CHECK(!get(&s,k,"value")&&!memcmp(result+40,"old",3));CHECK(d.logs);wr_destroy(&s);clear(&d);
    }
    clear(&committed);return bytes;
}
static void faults(void)
{
    /* Files may expose unsynced prefixes (the pessimistic model): the hive
     * slot write is torn after `cut` bytes and the old value must load.
     * The header and both FAULT_EDGE-byte edges hold the distinct branches;
     * an interior cut leaves an intact header and a body shorter than its
     * declared length, which storage.c valid() rejects at one test
     * (n-HEADER < length), before the CRC and the marker.
     * 1. Fixture hive (option 3): every byte, always.
     * 2. Production hive (the seeded component tables, about 470 KiB since
     *    the DirectX 8.1 component): every header and edge byte, the
     *    interior on fault_stride (option 2). Before round 4 the stride was
     *    a fixed prime (211, then 457 in fx-d3d89 round 2), so the cut count
     *    and the time grew with every seeded component.
     * REGISTRY_EXHAUSTIVE=1 cuts every byte of the production hive (about
     * 480,000 cuts, about 21.5 h under ASan: outside the 15-minute cap);
     * REGISTRY_EXHAUSTIVE=k/n runs shard k of n of that walk (the cuts with
     * cut % n == k, edges included), so the exhaustive walk can be run as n
     * commands within the cap (n = 100: about 4,800 cuts, about 12 minutes
     * each). */
    struct timespec t0,t1,t2;clock_gettime(CLOCK_MONOTONIC,&t0);
    struct disk fixture={0};fault_fixture=1;size_t fixture_bytes=fault_base(&fixture),fixture_cuts=0;
    CHECK(fixture_bytes>2*FAULT_EDGE+2048 && fixture_bytes<16384);
    for(size_t cut=0;cut<=fixture_bytes;cut++){fault_cut(&fixture,cut);fixture_cuts++;}
    clear(&fixture);fault_fixture=0;
    clock_gettime(CLOCK_MONOTONIC,&t1);
    printf("fault fixture hive bytes=%zu cuts=%zu (every byte) seconds=%.1f\n",fixture_bytes,fixture_cuts,
           (double)(t1.tv_sec-t0.tv_sec)+(t1.tv_nsec-t0.tv_nsec)/1e9);
    const char *exhaustive=getenv("REGISTRY_EXHAUSTIVE");size_t shard=0,shards=0;
    if(exhaustive && !strcmp(exhaustive,"1"))shards=1;
    else if(exhaustive && *exhaustive){char *end=NULL;shard=strtoul(exhaustive,&end,10);CHECK(end && *end=='/');shards=strtoul(end+1,&end,10);CHECK(!*end && shards && shard<shards);}
    struct disk base={0};size_t bytes=fault_base(&base),stride=shards ? 1 : fault_stride(bytes),cuts=0,interior=0;
    for(size_t cut=0;cut<=bytes;cut++){
        int edge=cut<FAULT_EDGE || cut+FAULT_EDGE>=bytes;
        if(shards ? cut%shards!=shard : !edge && (cut-FAULT_EDGE)%stride!=0)continue;
        fault_cut(&base,cut);cuts++;interior+=!edge;
    }
    CHECK(shards || (interior<=FAULT_SAMPLES && interior==(bytes-2*FAULT_EDGE+stride-1)/stride));
    clear(&base);clock_gettime(CLOCK_MONOTONIC,&t2);double seconds=(double)(t2.tv_sec-t1.tv_sec)+(t2.tv_nsec-t1.tv_nsec)/1e9;
    if(shards)printf("fault production hive bytes=%zu exhaustive shard=%zu/%zu cuts=%zu interior=%zu seconds=%.1f\n",bytes,shard,shards,cuts,interior,seconds);
    else printf("fault production hive bytes=%zu stride=%zu cuts=%zu interior=%zu seconds=%.1f\n",bytes,stride,cuts,interior,seconds);
    puts("PASS registry torn hive writes: fixture hive every byte, production hive edges and prime-stride interior, commit stages, bit flips");
}
/* fx-w32fix round 2 (lead decision 2): a hive commit rewrites its slot file
 * in place (the same write, fsync, marker, fsync order) instead of
 * truncating it; a slot longer than its record is read up to its declared
 * length; a torn in-place write leaves the other slot in charge and the
 * retry recreates the file. */
static void hive_in_place(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);uint32_t k=create(&s,"InPlace");CHECK(!wr_flush(&s));
    static uint8_t big[3000];memset(big,'b',sizeof(big));uint64_t now=0;
    for(unsigned i=0;i<6;i++){
        big[0]=(uint8_t)('a'+i);   /* two long records, then short ones over them */
        CHECK(!rpc(&s,10,W32R_SET,k,"","v",3,big,i<2?(uint32_t)sizeof(big):1,0));
        unsigned syncs=d.syncs;now+=2000;CHECK(!wr_tick(&s,now)&&d.syncs==syncs+2&&!s.hive[0].dirty);
    }
    CHECK(!d.hive_truncations&&!d.truncations);
    struct file *slot=file(&d,s.hive[0].slot?"SYSTEM.CRG.1":"SYSTEM.CRG.0");
    uint32_t length=(uint32_t)slot->data[20]|(uint32_t)slot->data[21]<<8|(uint32_t)slot->data[22]<<16|(uint32_t)slot->data[23]<<24;
    CHECK(slot->n>40u+length);   /* the active slot holds a short record over a long one: stale tail */
    wr_destroy(&s);start(&s,&d);k=create(&s,"InPlace");CHECK(!get(&s,k,"v")&&r.data_bytes==1);CHECK(!wr_flush(&s));
    /* A torn in-place write of the inactive slot: the active one still loads. */
    big[0]='z';CHECK(!rpc(&s,10,W32R_SET,k,"","v",3,big,sizeof(big),0));
    d.event=0;d.fail=1;d.cut=17;CHECK(wr_tick(&s,2000)==1016&&s.hive[0].dirty);d.fail=0;
    {struct disk crash;clone(&crash,&d);struct wr_server c;start(&c,&crash);uint32_t ck=create(&c,"InPlace");
     CHECK(!get(&c,ck,"v")&&r.data_bytes==1);wr_destroy(&c);clear(&crash);current=&s;}
    unsigned truncations=d.hive_truncations;
    CHECK(!wr_tick(&s,4000)&&!s.hive[0].dirty&&d.hive_truncations==truncations+1);   /* the size was forgotten: recreated once */
    wr_destroy(&s);start(&s,&d);k=create(&s,"InPlace");CHECK(!get(&s,k,"v")&&r.data_bytes==sizeof(big));
    wr_destroy(&s);clear(&d);
    puts("PASS fx-w32fix round 2 hive commit: six commits rewrite their slots in place (no truncation), a slot longer than its record loads, a torn in-place write keeps the other slot");
}
/* fx-w32fix round 3 (lead decision 1): a hive commits by the window
 * directory's rule: 2000 ms after its first change, postponed while requests
 * keep arriving, at the latest WR_DIRECTORY_CAP after the first change. A
 * value written every second with a read between for 24 s: two commits (at
 * the cap) instead of one every 2 s, then the rest once requests stop. */
static void hive_flow(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);uint32_t k=create(&s,"Flow");CHECK(!wr_flush(&s));
    unsigned syncs=d.syncs,commits=0,old_rule=0;uint64_t dirty_from=0,old_from=0,last=0;
    for(uint64_t now=2000;now<=26000;now+=500){
        unsigned before=d.syncs;CHECK(!wr_tick(&s,now));
        if(d.syncs!=before){CHECK(d.syncs==before+2&&!s.hive[0].dirty&&dirty_from&&now-dirty_from==WR_DIRECTORY_CAP);commits++;dirty_from=0;}
        if(now%1000)CHECK(!get(&s,k,"v"));   /* a read holds it off too */
        else{
            char v[24];snprintf(v,sizeof(v),"%llu",(unsigned long long)now);
            CHECK(!rpc(&s,10,W32R_SET,k,"","v",3,v,(uint32_t)strlen(v)+1,0)&&s.hive[0].dirty);
            if(!dirty_from)dirty_from=now;
            if(!old_from)old_from=now;
        }
        if(old_from&&now-old_from>=2000){old_rule++;old_from=0;}   /* the former rule */
        last=now;
    }
    CHECK(commits==2&&d.syncs==syncs+4&&s.hive[0].dirty&&wr_deadline(&s)==last+WR_DIRECTORY_QUIET);
    CHECK(!wr_tick(&s,last+WR_DIRECTORY_QUIET-1)&&s.hive[0].dirty);
    CHECK(!wr_tick(&s,last+WR_DIRECTORY_QUIET)&&!s.hive[0].dirty&&d.syncs==syncs+6);
    CHECK(old_rule>=4*commits&&!d.hive_truncations);
    wr_destroy(&s);start(&s,&d);k=create(&s,"Flow");CHECK(!get(&s,k,"v")&&!strcmp((const char *)result+40,"26000"));
    wr_destroy(&s);clear(&d);
    printf("PASS fx-w32fix round 3 hive commit: a write a second and a read between for 24 s -> %u commits (the former 2000 ms rule: %u), "
           "then one %u ms after the last request; cap %u ms\n",commits,old_rule,WR_DIRECTORY_QUIET,WR_DIRECTORY_CAP);
}
static void lifecycle(void)
{
    hive_in_place();
    hive_flow();
    struct disk d={0};struct wr_server s;start(&s,&d);uint32_t k=create(&s,"Persist");CHECK(!rpc(&s,10,W32R_SET,k,"","v",3,"x",1,0));
    CHECK(!wr_tick(&s,1999)&&s.hive[0].sequence==0);CHECK(!wr_tick(&s,2000)&&s.hive[0].sequence==1);
    /* fx-netshare-io: the same value again is not a change: no dirty hive, no commit. */
    CHECK(!rpc(&s,10,W32R_SET,k,"","v",3,"x",1,0)&&!s.hive[0].dirty);CHECK(!wr_tick(&s,9000)&&s.hive[0].sequence==1);
    CHECK(!rpc(&s,10,W32R_SET,k,"","v",3,"y",1,0)&&s.hive[0].dirty);CHECK(!wr_exit(&s,10));CHECK(get(&s,k,"v")==6);
    CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","Atom",0,NULL,0,0));uint32_t atom=r.key;CHECK(atom>=0xc000);
    CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","atom",0,NULL,0,0)&&r.key==atom);
    CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","Atom",0,NULL,0,1)&&r.key!=atom);uint32_t local=r.key;
    CHECK(!rpc(&s,10,W32R_WINDOW_ALLOC,0,"","Title",0,NULL,0,123));uint32_t window=r.key;
    /* fx-acc4: an orderly restart flushes the lazily checkpointed window first. */
    uint32_t old=k;CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);CHECK(get(&s,old,"v")==6);k=create(&s,"Persist");CHECK(k!=old);CHECK(!get(&s,k,"v")&&result[40]=='y');
    CHECK(!rpc(&s,20,W32R_ATOM_FIND,0,"","ATOM",0,NULL,0,0)&&r.key==atom);
    CHECK(!rpc(&s,20,W32R_WINDOW_GET,window,"","",0,NULL,0,0)&&r.key==window);
    CHECK(rpc(&s,20,W32R_WINDOW_FREE,window,"","",0,NULL,0,0)==5);
    CHECK(!rpc(&s,10,W32R_CLIP_OPEN,window,"","",0,NULL,0,123));
    CHECK(rpc(&s,20,W32R_CLIP_OPEN,0,"","",0,NULL,0,124)==5);
    CHECK(!rpc(&s,10,W32R_WINDOW_FREE,window,"","",0,NULL,0,0));CHECK(rpc(&s,10,W32R_WINDOW_GET,window,"","",0,NULL,0,0)==1400);
    CHECK(!rpc(&s,20,W32R_CLIP_OPEN,0,"","",0,NULL,0,124));
    CHECK(!wr_exit(&s,20));
    CHECK(!rpc(&s,10,W32R_CLIP_OPEN,0,"","",0,NULL,0,123));
    CHECK(!wr_exit(&s,10));CHECK(rpc(&s,10,W32R_ATOM_NAME,local,"","",0,NULL,0,1)==6);
    CHECK(!rpc(&s,20,W32R_ATOM_DELETE,atom,"","",0,NULL,0,0));CHECK(!rpc(&s,20,W32R_ATOM_DELETE,atom,"","",0,NULL,0,0));
    CHECK(!rpc(&s,20,W32R_ATOM_ADD,0,"","Another",0,NULL,0,0)&&r.key!=atom);wr_destroy(&s);clear(&d);
}
static void transfer(int fd,void *data,size_t n,int sending)
{
    uint8_t *p=data;while(n){ssize_t r=sending?write(fd,p,n):read(fd,p,n);CHECK(r>0);p+=r;n-=(size_t)r;}
}
static int only_twenty(void *unused,uint32_t pid){(void)unused;return pid==20;}
static void component_upgrade(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);CHECK(!wr_flush(&s));
    struct wr_key *marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\WSH");CHECK(marker);
    CHECK(!wr_remove_value(&s,marker,"Installed"));
    struct wr_key *js=wr_walk(&s,0,"Software\\Classes\\.js"),*vbs=wr_walk(&s,0,"Software\\Classes\\.vbs");CHECK(js&&vbs);
    static const uint8_t custom[]={'U',0,'s',0,'e',0,'r',0,0,0};
    CHECK(!wr_put(&s,js,"",1,custom,sizeof(custom)));CHECK(!wr_remove_value(&s,vbs,""));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCR,".js","",0,NULL,0,0));CHECK(!get(&s,r.key,"")&&r.data_bytes==sizeof(custom)&&!memcmp(result+40,custom,sizeof(custom)));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCR,".vbs","",0,NULL,0,0));uint32_t key=r.key;
    CHECK(!get(&s,key,"")&&result[40]=='V');
    CHECK(!rpc(&s,10,W32R_DELETE_VALUE,key,"","",0,NULL,0,0));CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCR,".vbs","",0,NULL,0,0));CHECK(get(&s,r.key,"")==2);
    /* fx-bc-net7: a hive installed with table version 1 gains the .wsh
     * settings-file rows of version 2 at the next start. */
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCR,".wsh","",0,NULL,0,0));CHECK(!get(&s,r.key,"")&&result[40]=='W'&&result[42]=='S');
    marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\WSH");CHECK(marker);
    static const uint8_t version1[4]={1,0,0,0};CHECK(!wr_put(&s,marker,"Installed",4,version1,4));
    struct wr_key *wsh=wr_walk(&s,0,"Software\\Classes\\.wsh");CHECK(wsh&&!wr_remove_value(&s,wsh,""));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCR,".wsh","",0,NULL,0,0));CHECK(!get(&s,r.key,"")&&result[40]=='W');
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCR,"WSHFile\\shell\\Open\\command","",0,NULL,0,0));CHECK(!get(&s,r.key,"")&&result[40]=='"');
    /* fx-bc-net7 round 4: a version 2 hive gains the .wsf rows of version 3. */
    marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\WSH");CHECK(marker);
    static const uint8_t version2[4]={2,0,0,0};CHECK(!wr_put(&s,marker,"Installed",4,version2,4));
    struct wr_key *wsf=wr_walk(&s,0,"Software\\Classes\\.wsf");CHECK(wsf&&!wr_remove_value(&s,wsf,""));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCR,".wsf","",0,NULL,0,0));CHECK(!get(&s,r.key,"")&&result[40]=='W'&&result[42]=='S'&&result[44]=='F');
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCR,"WSFFile\\shell\\Open2\\command","",0,NULL,0,0));CHECK(!get(&s,r.key,"")&&result[40]=='"');
    wr_destroy(&s);clear(&d);puts("PASS WSH component upgrade: old hive registration, preserved override, durable deletion, version 2 .wsh and version 3 .wsf rows");
}
/* fx-bc-w32q round 3: the OLE system registration is in every new hive, as
 * Windows 98 Setup writes it: IDataObject marshals through OLE32's
 * PSFactoryBuffer (OleSetClipboard), IDispatch through OLEAUT32's
 * PSDispatch, and the Text Object Model type library is registered. */
static void ole_component(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);
    static const char *const rows[][2]={
        {"Interface\\{0000010E-0000-0000-C000-000000000046}\\ProxyStubClsid32","{00000320-0000-0000-C000-000000000046}"},
        {"CLSID\\{00000320-0000-0000-C000-000000000046}\\InprocServer32","C:\\WINDOWS\\SYSTEM\\ole32.dll"},
        {"Interface\\{00020400-0000-0000-C000-000000000046}\\ProxyStubClsid32","{00020420-0000-0000-C000-000000000046}"},
        {"TypeLib\\{8CC497C9-A1DF-11CE-8098-00AA0047BE5D}\\1.0","tom"},
        /* fx-bc-oleoop: the local server's IServiceProvider proxy (ACTXPRXY) */
        {"Interface\\{6D5140C1-7436-11CE-8034-00AA006009FA}\\ProxyStubClsid32","{B8DA6310-E19B-11D0-933C-00A0C90DCAA9}"},
        {"CLSID\\{B8DA6310-E19B-11D0-933C-00A0C90DCAA9}\\InprocServer32","C:\\WINDOWS\\SYSTEM\\actxprxy.dll"}};
    for(unsigned i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCR,rows[i][0],"",0,NULL,0,0));
        CHECK(!get(&s,r.key,"")&&r.type==1&&r.data_bytes==2*(strlen(rows[i][1])+1));
        for(size_t b=0;b<strlen(rows[i][1]);b++)CHECK(result[40+b*2]==(uint8_t)rows[i][1][b]&&!result[41+b*2]);
    }
    struct wr_key *marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\OLE");CHECK(marker);
    wr_destroy(&s);clear(&d);puts("PASS OLE component: proxy/stub interfaces, automation marshaller and TOM type library");
}
/* fx-bc-w32q round 4: SHELL32's registration (HKCR classes and the HKLM
 * Explorer namespace), as Windows 98 Setup writes it; Wine's Unix root
 * desktop item is not in the namespace. */
static void shell_component(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);
    static const struct { uint32_t root; const char *key, *value; } rows[]={
        {W32R_HKCR,"CLSID\\{13709620-C279-11CE-A49E-444553540000}\\InprocServer32","C:\\WINDOWS\\SYSTEM\\shell32.dll"},
        {W32R_HKCR,"CLSID\\{4657278A-411B-11D2-839A-00C04FD918D0}\\InprocServer32","C:\\WINDOWS\\SYSTEM\\shell32.dll"},
        {W32R_HKCR,"CLSID\\{00021401-0000-0000-C000-000000000046}\\InprocServer32","shell32.dll"}, /* the earlier hand-written row stays */
        {W32R_HKCR,"CLSID\\{13709620-C279-11CE-A49E-444553540000}\\ProgId","Shell.Application.1"},
        {W32R_HKCR,"TypeLib\\{50A7E9B0-70EF-11D1-B75A-00A0C90564FE}\\1.0","Shell32"},
        {W32R_HKLM,"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\MyComputer\\Namespace\\{21EC2020-3AEA-1069-A2DD-08002B30309D}","Control Panel"},
        /* fx-bc-net7 round 4: where programs find wab32.dll (wabapi.h WAB_DLL_PATH_KEY) */
        {W32R_HKLM,"Software\\Microsoft\\WAB\\DLLPath","C:\\Program Files\\Common Files\\System\\wab32.dll"}};
    for(unsigned i=0;i<sizeof(rows)/sizeof(*rows);i++) {
        CHECK(!rpc(&s,10,W32R_OPEN,rows[i].root,rows[i].key,"",0,NULL,0,0));
        CHECK(!get(&s,r.key,"")&&r.type==1&&r.data_bytes==2*(strlen(rows[i].value)+1));
        for(size_t b=0;b<strlen(rows[i].value);b++)CHECK(result[40+b*2]==(uint8_t)rows[i].value[b]&&!result[41+b*2]);
    }
    CHECK(!wr_walk(&s,0,"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Desktop\\Namespace\\{9D20AAE8-0625-44B0-9CA7-71889C2254D9}"));
    CHECK(wr_walk(&s,0,"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Desktop\\Namespace\\{645FF040-5081-101B-9F08-00AA002F954E}"));
    CHECK(wr_walk(&s,0,"Software\\CiukiOS\\Components\\Shell"));
    CHECK(wr_walk(&s,0,"Software\\CiukiOS\\Components\\WAB"));
    wr_destroy(&s);clear(&d);puts("PASS Shell component: shell classes, type library and Explorer namespace");
}
/* fx-wormsauto: the Windows 98 SE Internet Explorer identity (KB 164539)
 * is in every new machine hive, reaches an existing hive once, and never
 * replaces a value a later Internet Explorer setup wrote. */
static void ie_value(struct wr_server *s,const char *name,const char *text)
{
    CHECK(!rpc(s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\Internet Explorer","",0,NULL,0,0));uint32_t key=r.key;
    CHECK(!get(s,key,name)&&r.type==1&&r.data_bytes==2*(strlen(text)+1));
    for(size_t b=0;b<strlen(text);b++)CHECK(result[40+b*2]==(uint8_t)text[b]&&!result[41+b*2]);
    CHECK(!rpc(s,10,W32R_CLOSE,key,"","",0,NULL,0,0));
}
static void ie_component(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);
    ie_value(&s,"Version","5.00.2614.3500");ie_value(&s,"Build","52614.3500");ie_value(&s,"IVer","103");
    CHECK(wr_walk(&s,0,"Software\\CiukiOS\\Components\\IE"));
    /* A hive persisted before the component (no marker, no key) gains it. */
    struct wr_key *marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\IE");CHECK(marker&&!wr_remove_value(&s,marker,"Installed"));
    struct wr_key *ie=wr_walk(&s,0,"Software\\Microsoft\\Internet Explorer");CHECK(ie);
    CHECK(!wr_remove_value(&s,ie,"Version")&&!wr_remove_value(&s,ie,"Build")&&!wr_remove_value(&s,ie,"IVer"));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    ie_value(&s,"Version","5.00.2614.3500");ie_value(&s,"Build","52614.3500");
    /* A newer Internet Explorer's own values survive the component. */
    marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\IE");CHECK(marker&&!wr_remove_value(&s,marker,"Installed"));
    ie=wr_walk(&s,0,"Software\\Microsoft\\Internet Explorer");CHECK(ie);
    static const uint8_t newer[]={'6',0,'.',0,'0',0,0,0};CHECK(!wr_put(&s,ie,"Version",1,newer,sizeof(newer)));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    ie_value(&s,"Version","6.0");
    wr_destroy(&s);clear(&d);puts("PASS fx-wormsauto IE component: Windows 98 SE Version/Build/IVer, existing hive upgraded once, newer values kept");
}
/* fx-rtfm round 4: registration files open with the Registry Editor (Mer&ge), on a new hive and once on an
 * existing one; a user's own .reg association is kept. */
static void hkcr_value(struct wr_server *s,const char *key,const char *text)
{
    CHECK(!rpc(s,10,W32R_OPEN,W32R_HKCR,key,"",0,NULL,0,0));uint32_t handle=r.key;
    CHECK(!get(s,handle,"")&&r.type==1&&r.data_bytes==2*(strlen(text)+1));
    for(size_t b=0;b<strlen(text);b++)CHECK(result[40+b*2]==(uint8_t)text[b]&&!result[41+b*2]);
    CHECK(!rpc(s,10,W32R_CLOSE,handle,"","",0,NULL,0,0));
}
static void iso_component(void)
{
    struct disk d={0}; struct wr_server s; start(&s,&d);
    hkcr_value(&s,".iso","CiukiOS.IsoFile");
    hkcr_value(&s,"CiukiOS.IsoFile\\shell","mount");
    hkcr_value(&s,"CiukiOS.IsoFile\\shell\\mount\\command","\"/Programs/files\" \"--mount=%1\"");
    CHECK(!wr_flush(&s)); wr_destroy(&s); start(&s,&d);
    hkcr_value(&s,".iso","CiukiOS.IsoFile");
    struct wr_key *marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\IsoMount");
    struct wr_key *extension=wr_walk(&s,0,"Software\\Classes\\.iso");
    CHECK(marker && extension && !wr_remove_value(&s,marker,"Installed") && !wr_remove_value(&s,extension,""));
    CHECK(!wr_flush(&s)); wr_destroy(&s); start(&s,&d);
    hkcr_value(&s,".iso","CiukiOS.IsoFile");
    wr_destroy(&s); clear(&d);
    puts("PASS ISO association: .iso, Mount default verb, quoted Files command, persisted hive");
}
static void regfile_component(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);
    hkcr_value(&s,".reg","regfile");hkcr_value(&s,"regfile","Registration Entries");hkcr_value(&s,"regfile\\shell","open");
    hkcr_value(&s,"regfile\\shell\\open","Mer&ge");hkcr_value(&s,"regfile\\shell\\open\\command","\"/Programs/regedit\" \"%1\"");
    hkcr_value(&s,"regfile\\shell\\edit\\command","\"/Programs/ciuknote\" \"%1\"");
    /* A hive persisted before the component (no marker, no association) gains it once. */
    struct wr_key *marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\RegFile");CHECK(marker&&!wr_remove_value(&s,marker,"Installed"));
    struct wr_key *ext=wr_walk(&s,0,"Software\\Classes\\.reg"),*command=wr_walk(&s,0,"Software\\Classes\\regfile\\shell\\open\\command");
    CHECK(ext&&command&&!wr_remove_value(&s,ext,"")&&!wr_remove_value(&s,command,""));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    hkcr_value(&s,".reg","regfile");hkcr_value(&s,"regfile\\shell\\open\\command","\"/Programs/regedit\" \"%1\"");
    /* The user's own association survives a rerun. */
    marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\RegFile");CHECK(marker&&!wr_remove_value(&s,marker,"Installed"));
    ext=wr_walk(&s,0,"Software\\Classes\\.reg");CHECK(ext);
    static const uint8_t own[]={'m',0,'y',0,'r',0,'e',0,'g',0,0,0};CHECK(!wr_put(&s,ext,"",1,own,sizeof(own)));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    hkcr_value(&s,".reg","myreg");CHECK(wr_walk(&s,0,"Software\\CiukiOS\\Components\\RegFile"));
    wr_destroy(&s);clear(&d);puts("PASS fx-rtfm round 4 RegFile component: .reg = regfile, open Mer&ge runs REGEDIT, edit Notepad, existing hive upgraded once, the user's association kept");
}
/* fx-updatedist: .cup opens CiukiOS Update with the package; an existing hive gains it once; the user's own kept. */
static void update_component(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);
    hkcr_value(&s,".cup","CiukiOS.Update");hkcr_value(&s,"CiukiOS.Update","CiukiOS Update Package");
    hkcr_value(&s,"CiukiOS.Update\\shell\\open\\command","\"/Programs/update\" \"%1\"");
    struct wr_key *marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\UpdatePackage");CHECK(marker&&!wr_remove_value(&s,marker,"Installed"));
    struct wr_key *ext=wr_walk(&s,0,"Software\\Classes\\.cup"),*command=wr_walk(&s,0,"Software\\Classes\\CiukiOS.Update\\shell\\open\\command");
    CHECK(ext&&command&&!wr_remove_value(&s,ext,"")&&!wr_remove_value(&s,command,""));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    hkcr_value(&s,".cup","CiukiOS.Update");hkcr_value(&s,"CiukiOS.Update\\shell\\open\\command","\"/Programs/update\" \"%1\"");
    marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\UpdatePackage");CHECK(marker&&!wr_remove_value(&s,marker,"Installed"));
    ext=wr_walk(&s,0,"Software\\Classes\\.cup");CHECK(ext);
    static const uint8_t own[]={'m',0,'y',0,'c',0,'u',0,'p',0,0,0};CHECK(!wr_put(&s,ext,"",1,own,sizeof(own)));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    hkcr_value(&s,".cup","mycup");CHECK(wr_walk(&s,0,"Software\\CiukiOS\\Components\\UpdatePackage"));
    wr_destroy(&s);clear(&d);puts("PASS fx-updatedist UpdatePackage component: .cup = CiukiOS.Update, open runs CiukiOS Update with the package, existing hive upgraded once, the user's association kept");
}
static int dx_string_is(struct wr_server *s,uint32_t key,const char *name,const char *text)
{
    if(get(s,key,name)||r.type!=1||r.data_bytes!=2*(strlen(text)+1))return 0;
    for(size_t i=0;i<=strlen(text);i++)if(result[40+2*i]!=(uint8_t)text[i]||result[41+2*i])return 0;
    return 1;
}
/* fx-inst-sysfacts: the Windows 98 SE facts reach a hive installed before
 * them (component marker), keep a value the system changed, and the
 * Windows 9x RunServicesOnce key exists for RegOpenKey. */
static void facts_component(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);CHECK(!wr_flush(&s));
    CHECK(wr_walk(&s,0,"Software\\CiukiOS\\Components\\Win98Facts"));
    CHECK(wr_walk(&s,0,"Software\\Microsoft\\Windows\\CurrentVersion\\RunServicesOnce"));
    /* An older installed hive: no marker, no DevicePath, no RunServices, its own owner kept. */
    struct wr_key *marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\Win98Facts");
    CHECK(!wr_remove_value(&s,marker,"Installed"));
    struct wr_key *cv=wr_walk(&s,0,"Software\\Microsoft\\Windows\\CurrentVersion");CHECK(cv&&!wr_remove_value(&s,cv,"DevicePath"));
    static const uint8_t custom[]={'D',0,':',0,'\\',0,0,0};
    CHECK(!wr_put(&s,cv,"MediaPath",1,custom,sizeof(custom)));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\Windows\\CurrentVersion","",0,NULL,0,0));
    CHECK(!rpc(&s,10,W32R_DELETE_KEY,r.key,"RunServices","",0,NULL,0,0));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\Windows\\CurrentVersion","",0,NULL,0,0));uint32_t key=r.key;
    CHECK(!get(&s,key,"DevicePath")&&r.type==1&&!memcmp(result+40,"C\0:\0\\\0W\0",8));
    CHECK(!get(&s,key,"MediaPath")&&r.data_bytes==sizeof(custom)&&!memcmp(result+40,custom,sizeof(custom)));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\Windows\\CurrentVersion\\RunServices","",0,NULL,0,0));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\DirectX","",0,NULL,0,0));
    CHECK(dx_string_is(&s,r.key,"Version",W32_DX_VERSION_STRING)); /* fx-d3d89: the declared level */
    wr_destroy(&s);clear(&d);puts("PASS Windows 98 SE facts component: new and older hives, kept values, Windows 9x keys");
}
/* fx-d3d89: HKLM\Software\Microsoft\DirectX follows the declared level
 * (w32/dxlevel.h) on new and persisted hives: Version, InstalledVersion with
 * the major number in its fourth byte (Wine wine.inf [DirectX]: 9.0c is
 * 00 00 00 09 00 00 00 00), rewritten once when a hive was written for
 * another level, kept between level changes. */
static void directx_component(void)
{
    const uint8_t installed[8]={0,0,0,W32_DX_INSTALLED_LEVEL,0,0,0,0};
    struct disk d={0};struct wr_server s;start(&s,&d);CHECK(!wr_flush(&s));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\DirectX","",0,NULL,0,0));uint32_t key=r.key;
    CHECK(dx_string_is(&s,key,"Version",W32_DX_VERSION_STRING));
    CHECK(!get(&s,key,"InstalledVersion")&&r.type==3&&r.data_bytes==8&&!memcmp(result+40,installed,8));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\CiukiOS\\Components\\DirectX","",0,NULL,0,0));
    CHECK(dx_string_is(&s,r.key,"Level",W32_DX_VERSION_STRING));
    /* A hive written for an older level (DirectX 6.1a of Windows 98 SE, the
     * earlier InstalledVersion layout): rewritten once at the next start. */
    static const uint8_t old_level[]={'4',0,'.',0,'0',0,'6',0,'.',0,'0',0,'3',0,'.',0,'0',0,'5',0,'1',0,'8',0,0,0};
    static const uint8_t old_installed[8]={0,0,0,0,6,0,0,0};
    struct wr_key *marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\DirectX"),*dx=wr_walk(&s,0,"Software\\Microsoft\\DirectX");
    CHECK(marker&&dx&&!wr_put(&s,marker,"Level",1,old_level,sizeof(old_level))&&!wr_put(&s,dx,"Version",1,old_level,sizeof(old_level)));
    CHECK(!wr_put(&s,dx,"InstalledVersion",3,old_installed,sizeof(old_installed)));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\DirectX","",0,NULL,0,0));key=r.key;
    CHECK(dx_string_is(&s,key,"Version",W32_DX_VERSION_STRING));
    CHECK(!get(&s,key,"InstalledVersion")&&r.type==3&&r.data_bytes==8&&!memcmp(result+40,installed,8));
    /* A hive without the marker (installed before this component) is also
     * brought to the level once; afterwards a value someone else wrote at
     * the same level is kept. */
    marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\DirectX");CHECK(marker&&!wr_remove_value(&s,marker,"Level"));
    dx=wr_walk(&s,0,"Software\\Microsoft\\DirectX");CHECK(dx&&!wr_remove_value(&s,dx,"InstalledVersion"));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\DirectX","",0,NULL,0,0));key=r.key;
    CHECK(!get(&s,key,"InstalledVersion")&&r.type==3&&!memcmp(result+40,installed,8));
    dx=wr_walk(&s,0,"Software\\Microsoft\\DirectX");CHECK(dx&&!wr_put(&s,dx,"Version",1,old_level,sizeof(old_level)));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\DirectX","",0,NULL,0,0));
    CHECK(dx_string_is(&s,r.key,"Version","4.06.03.0518"));
    wr_destroy(&s);clear(&d);puts("PASS DirectX level component: Version and InstalledVersion (major in the fourth byte) on new hives, an older level rewritten once, a value written at the same level kept");
}
/* fx-gap61 (W32-2): the CryptoAPI 1.0 provider registration that the reused
 * advapi32 CryptAcquireContext reads (Image Path, Type, Provider Types\Type
 * 001 Name); a hive installed before it gets it once and keeps changes. */
static void crypto_component(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);CHECK(!wr_flush(&s));
    CHECK(wr_walk(&s,0,"Software\\CiukiOS\\Components\\CryptoAPI"));
    static const char *const providers[]={
        "Software\\Microsoft\\Cryptography\\Defaults\\Provider\\Microsoft Base Cryptographic Provider v1.0",
        "Software\\Microsoft\\Cryptography\\Defaults\\Provider\\Microsoft Enhanced Cryptographic Provider v1.0"};
    for(unsigned i=0;i<2;i++){
        CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,providers[i],"",0,NULL,0,0));uint32_t key=r.key;
        CHECK(!get(&s,key,"Image Path")&&r.type==1&&r.data_bytes==22&&!memcmp(result+40,"r\0s\0a\0e\0n\0h\0.\0d\0l\0l\0\0\0",22));
        CHECK(!get(&s,key,"Type")&&r.type==4&&r.data_bytes==4&&result[40]==1&&!result[41]&&!result[42]&&!result[43]);
    }
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\Cryptography\\Defaults\\Provider Types\\Type 001","",0,NULL,0,0));
    CHECK(!get(&s,r.key,"Name")&&r.type==1&&result[40]=='M'&&result[42]=='i'&&result[44]=='c');
    /* An older hive: no marker, a changed Image Path survives, the rest is restored once. */
    struct wr_key *marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\CryptoAPI");
    CHECK(!wr_remove_value(&s,marker,"Installed"));
    struct wr_key *base=wr_walk(&s,0,providers[0]);CHECK(base&&!wr_remove_value(&s,base,"Type"));
    static const uint8_t custom[]={'x',0,'.',0,'d',0,'l',0,'l',0,0,0};
    CHECK(!wr_put(&s,base,"Image Path",1,custom,sizeof(custom)));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,providers[0],"",0,NULL,0,0));uint32_t key=r.key;
    CHECK(!get(&s,key,"Image Path")&&r.data_bytes==sizeof(custom)&&!memcmp(result+40,custom,sizeof(custom)));
    CHECK(!get(&s,key,"Type")&&r.type==4&&result[40]==1);
    wr_destroy(&s);clear(&d);puts("PASS CryptoAPI provider component: Base and Enhanced providers, Type 001 default, older hive upgraded once, changed Image Path kept");
}
/* fx-d3d89 round 2: the DirectX 8.1 runtime lane's registration
 * (apps/w32srv/dx81_defaults.inc, generated from the Wine 10.0 PEs): one
 * class of each registering DLL resolves to its file in the Windows 98 system
 * directory, as the DirectX 8.1 redistributable's DllRegisterServer writes
 * it; the DirectPlay 8 TCP/IP provider and Wine's DirectMusic defaults; a
 * hive installed before the component gets it once; a value changed later
 * (an application's own server) is kept. */
static void dx81_component(void)
{
    static const char *const classes[][2]={
        {"{743F1DC6-5ABA-429F-8BDF-C54D03253DC2}","dpnet.dll"},      /* DirectPlay8Client */
        {"{B9F3EB85-B781-4AC1-8D90-93A05EE37D7D}","dpvoice.dll"},    /* DirectPlayVoiceClient */
        {"{636B9F10-0C7D-11D1-95B2-0020AFDC7421}","dmusic.dll"},     /* DirectMusic */
        {"{D2AC2881-B39B-11D1-8704-00600893B1BD}","dmime.dll"},      /* DirectMusicPerformance */
        {"{D2AC2892-B39B-11D1-8704-00600893B1BD}","dmloader.dll"},   /* DirectMusicLoader */
        {"{D2AC288A-B39B-11D1-8704-00600893B1BD}","dmstyle.dll"},    /* DirectMusicStyle */
        {"{58C2B4D0-46E7-11D1-89AC-00A0C9054129}","dmsynth.dll"},    /* DirectMusicSynth */
        {"{79BA9E00-B6EE-11D1-86BE-00C04FBF8FEF}","dmband.dll"},     /* DirectMusicBand */
        {"{D2AC2890-B39B-11D1-8704-00600893B1BD}","dmcompos.dll"},   /* DirectMusicComposer */
        {"{8A667154-F9CB-11D2-AD8A-0060B0575ABC}","dswave.dll"},     /* DirectSoundWave */
        {"{810B5013-E88D-11D2-8BC1-00600893B1B6}","dmscript.dll"},   /* DirectMusicScript */
        {"{DAFD8210-5711-4B91-9FE3-F75B7AE279BF}","dsdmo.dll"},      /* GUID_DSFX_STANDARD_GARGLE */
        {"{4516EC43-8F20-11D0-9B6D-0000C0781BC3}","d3dxof.dll"},     /* CDirectXFile */
        {"{4FD2A832-86C8-11D0-8FCA-00C04FD9189D}","ddrawex.dll"},    /* DirectDrawFactory */
        {"{A65B8071-3BFE-4213-9A5B-491DA4461CA7}","dxdiagn.dll"}};   /* DxDiagProvider */
    struct disk d={0};struct wr_server s;start(&s,&d);CHECK(!wr_flush(&s));
    char key[160],value[96];
    for(unsigned i=0;i<sizeof(classes)/sizeof(*classes);i++) {
        snprintf(key,sizeof(key),"CLSID\\%s\\InprocServer32",classes[i][0]);
        snprintf(value,sizeof(value),"C:\\WINDOWS\\SYSTEM\\%s",classes[i][1]);
        hkcr_value(&s,key,value);
    }
    /* Every query overwrites r: keep each opened key's handle and close it. */
    uint32_t handle;
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\DirectPlay8\\Service Providers\\DPNSPWinsockTCP","",0,NULL,0,0));handle=r.key;
    CHECK(dx_string_is(&s,handle,"GUID","{EBFE7BA0-628D-11D2-AE0F-006097B01411}"));
    CHECK(dx_string_is(&s,handle,"Friendly Name","Internet TCP/IP Connection For DirectPlay"));
    CHECK(!rpc(&s,10,W32R_CLOSE,handle,"","",0,NULL,0,0));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\DirectMusic\\Defaults","",0,NULL,0,0));handle=r.key;
    CHECK(dx_string_is(&s,handle,"DefaultOutputPort","{58C2B4D0-46E7-11D1-89AC-00A0C9054129}"));
    CHECK(!rpc(&s,10,W32R_CLOSE,handle,"","",0,NULL,0,0));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\DirectMusic\\SoftwareSynths\\{58C2B4D0-46E7-11D1-89AC-00A0C9054129}","",0,NULL,0,0));handle=r.key;
    CHECK(dx_string_is(&s,handle,"Description","Microsoft Software Synthesizer"));
    CHECK(!rpc(&s,10,W32R_CLOSE,handle,"","",0,NULL,0,0));
    /* fx-dxextras: the GM collection path names the shipped free FluidR3 DLS
     * (w32/dxlevel.h), REG_SZ as the DirectX redistributable writes it. */
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\DirectMusic","",0,NULL,0,0));handle=r.key;
    CHECK(dx_string_is(&s,handle,"GMFilePath",W32_DX_GM_COLLECTION_PATH));
    CHECK(!rpc(&s,10,W32R_CLOSE,handle,"","",0,NULL,0,0));
    CHECK(strstr(W32_DX_GM_COLLECTION_PATH,"FluidR3_Ciuki.dls")&&!strstr(W32_DX_GM_COLLECTION_PATH,"gm.dls"));
    /* A hive from before fx-dxextras gets it once; a path set by someone else is kept. */
    {
        struct wr_key *gm=wr_walk(&s,0,"Software\\CiukiOS\\Components\\DirectMusicGM");CHECK(gm&&!wr_remove_value(&s,gm,"Installed"));
        struct wr_key *dm=wr_walk(&s,0,"Software\\Microsoft\\DirectMusic");CHECK(dm&&!wr_remove_value(&s,dm,"GMFilePath"));
        CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
        CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\DirectMusic","",0,NULL,0,0));handle=r.key;
        CHECK(dx_string_is(&s,handle,"GMFilePath",W32_DX_GM_COLLECTION_PATH));
        CHECK(!rpc(&s,10,W32R_CLOSE,handle,"","",0,NULL,0,0));
        gm=wr_walk(&s,0,"Software\\CiukiOS\\Components\\DirectMusicGM");CHECK(gm&&!wr_remove_value(&s,gm,"Installed"));
        dm=wr_walk(&s,0,"Software\\Microsoft\\DirectMusic");CHECK(dm);
        static const uint8_t other[]={'C',0,':',0,'\\',0,'g',0,'.',0,'d',0,'l',0,'s',0,0,0};
        CHECK(!wr_put(&s,dm,"GMFilePath",1,other,sizeof(other)));
        CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
        CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\DirectMusic","",0,NULL,0,0));handle=r.key;
        CHECK(dx_string_is(&s,handle,"GMFilePath","C:\\g.dls"));
        CHECK(!rpc(&s,10,W32R_CLOSE,handle,"","",0,NULL,0,0));
    }
    /* A hive installed before the component: no marker, no DirectMusic loader class. */
    struct wr_key *marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\DirectX81");CHECK(marker&&!wr_remove_value(&s,marker,"Installed"));
    struct wr_key *server=wr_walk(&s,0,"Software\\Classes\\CLSID\\{D2AC2892-B39B-11D1-8704-00600893B1BD}\\InprocServer32");
    CHECK(server&&!wr_remove_value(&s,server,""));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    hkcr_value(&s,"CLSID\\{D2AC2892-B39B-11D1-8704-00600893B1BD}\\InprocServer32","C:\\WINDOWS\\SYSTEM\\dmloader.dll");
    /* An application's own server for a class survives a rerun of the component. */
    marker=wr_walk(&s,0,"Software\\CiukiOS\\Components\\DirectX81");CHECK(marker&&!wr_remove_value(&s,marker,"Installed"));
    server=wr_walk(&s,0,"Software\\Classes\\CLSID\\{636B9F10-0C7D-11D1-95B2-0020AFDC7421}\\InprocServer32");CHECK(server);
    static const uint8_t own[]={'C',0,':',0,'\\',0,'G',0,'\\',0,'m',0,'.',0,'d',0,'l',0,'l',0,0,0};
    CHECK(!wr_put(&s,server,"",1,own,sizeof(own)));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    hkcr_value(&s,"CLSID\\{636B9F10-0C7D-11D1-95B2-0020AFDC7421}\\InprocServer32","C:\\G\\m.dll");
    CHECK(wr_walk(&s,0,"Software\\CiukiOS\\Components\\DirectX81"));
    wr_destroy(&s);clear(&d);puts("PASS fx-d3d89 DirectX 8.1 component: one class of each registering DLL in C:\\WINDOWS\\SYSTEM, the DirectPlay 8 TCP/IP provider, DirectMusic defaults and the FluidR3 GM collection path, existing hive upgraded once, an application's own server and GM path kept");
}
static void default_deletions(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);
    static const char *const input_classes[][2]={
        {"CLSID\\{D7B70EE0-4340-11CF-B063-0020AFC2CD35}\\InprocServer32","ddraw.dll"},
        {"CLSID\\{3C305196-50DB-11D3-9CFE-00C04FD930C5}\\InprocServer32","ddraw.dll"},
        {"CLSID\\{593817A0-7DB3-11CF-A2DE-00AA00B93356}\\InprocServer32","ddraw.dll"},
        {"CLSID\\{25E609E0-B259-11CF-BFC7-444553540000}\\InprocServer32","dinput.dll"},
        {"CLSID\\{25E609E4-B259-11CF-BFC7-444553540000}\\InprocServer32","dinput8.dll"},
        {"CLSID\\{E436EBB3-524F-11CE-9F53-0020AF0BA770}\\InprocServer32","quartz.dll"}}; /* fx-gtad3d round 4 */
    for(unsigned i=0;i<sizeof(input_classes)/sizeof(*input_classes);i++) {
        CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCR,input_classes[i][0],"",0,NULL,0,0));
        uint32_t key=r.key;CHECK(!get(&s,key,"") && r.type==1);
        CHECK(r.data_bytes==2*(strlen(input_classes[i][1])+1));
        for(size_t b=0;b<strlen(input_classes[i][1]);b++)
            CHECK(result[40+b*2]==(uint8_t)input_classes[i][1][b] && !result[41+b*2]);
        CHECK(!get(&s,key,"ThreadingModel") && r.type==1 && r.data_bytes==10);
        CHECK(!memcmp(result+40,"B\0o\0t\0h\0\0\0",10));
        CHECK(!rpc(&s,10,W32R_CLOSE,key,"","",0,NULL,0,0));
    }

    static const char *const ds_classes[] = {
        "47D4D946-62E8-11CF-93BC-444553540000",
        "3901CC3F-84B5-4FA4-BA35-AA8172B8A09B",
        "B0210780-89CD-11D0-AF08-00A0C925CD16",
        "E4BCAC13-7F99-4908-9A8E-74E3BF24B6E1"};
    for (unsigned i=0;i<4;i++) {
        char path[160];
        snprintf(path,sizeof(path),"Software\\Classes\\CLSID\\{%s}\\InprocServer32",ds_classes[i]);
        CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,path,"",0,NULL,0,0));
        uint32_t cls=r.key;
        CHECK(!get(&s,cls,"") && r.type==1);
        static const unsigned char expected[]={'d',0,'s',0,'o',0,'u',0,'n',0,'d',0,'.',0,'d',0,'l',0,'l',0,0,0};
        CHECK(!memcmp(result+40,expected,sizeof(expected)));
        CHECK(!rpc(&s,10,W32R_CLOSE,cls,"","",0,NULL,0,0));
    }
    /* --- sec-user-04: a new machine hive carries the Windows XP all-users
     * values (CSIDL_COMMON_STARTMENU/STARTUP/APPDATA/DOCUMENTS). --- */
    static const char *const common[][2]={{"Common Start Menu","C:\\WINDOWS\\Start Menu"},
        {"Common Startup","C:\\WINDOWS\\Start Menu\\Programs\\StartUp"},{"Common AppData","C:\\WINDOWS\\Application Data"},
        {"Common Documents","C:\\Documents"},{"Common Programs","C:\\WINDOWS\\Start Menu\\Programs"}};
    for (unsigned user=0;user<2;user++) {
        char path[128];snprintf(path,sizeof(path),"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\%sShell Folders",user?"User ":"");
        CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,path,"",0,NULL,0,0));uint32_t folders=r.key;
        for (unsigned i=0;i<5;i++) {
            CHECK(!get(&s,folders,common[i][0]) && r.type==1 && r.data_bytes==(strlen(common[i][1])+1)*2);
            for (size_t b=0;b<strlen(common[i][1]);b++) CHECK(result[40+b*2]==(uint8_t)common[i][1][b] && !result[41+b*2]);
        }
        CHECK(!rpc(&s,10,W32R_CLOSE,folders,"","",0,NULL,0,0));
    }
    /* --- end sec-user-04 --- */
    static const char *const internet[][2]={{"Cache","C:\\WINDOWS\\Temporary Internet Files"},
        {"Cookies","C:\\WINDOWS\\Cookies"},{"History","C:\\WINDOWS\\History"}};
    for (unsigned root=0;root<2;root++) for (unsigned user=0;user<2;user++) {
        char path[128];snprintf(path,sizeof(path),"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\%sShell Folders",user?"User ":"");
        CHECK(!rpc(&s,10,W32R_OPEN,root ? W32R_HKCU : W32R_HKLM,path,"",0,NULL,0,0));uint32_t folders=r.key;
        for (unsigned i=0;i<3;i++) {
            CHECK(!get(&s,folders,internet[i][0]) && r.type==1 && r.data_bytes==(strlen(internet[i][1])+1)*2);
            for (unsigned b=0;b<r.data_bytes/2;b++) CHECK(result[40+b*2]==(uint8_t)internet[i][1][b] && !result[41+b*2]);
        }
        if (root && !user) CHECK(!rpc(&s,10,W32R_DELETE_VALUE,folders,"","Cache",0,NULL,0,0));
        CHECK(!rpc(&s,10,W32R_CLOSE,folders,"","",0,NULL,0,0));
    }
    const char *providers = "Software\\Microsoft\\DirectPlay\\Service Providers";
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,providers,"",0,NULL,0,0));
    uint32_t provider_root = r.key;
    CHECK(!rpc(&s,10,W32R_OPEN,provider_root,"Internet TCP/IP Connection For DirectPlay","",0,NULL,0,0));
    uint32_t tcp = r.key;
    CHECK(!get(&s,tcp,"Guid") && result[40]=='{' && result[42]=='3');
    CHECK(!get(&s,tcp,"dwReserved1") && r.type==4 && result[40]==0xf4 && result[41]==1);
    CHECK(!rpc(&s,10,W32R_OPEN,provider_root,"IPX Connection For DirectPlay","",0,NULL,0,0));
    CHECK(!get(&s,r.key,"dwReserved1") && r.type==4 && result[40]==50);
    CHECK(!rpc(&s,10,W32R_DELETE_KEY,provider_root,"Internet TCP/IP Connection For DirectPlay","",0,NULL,0,0));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCR,".js","",0,NULL,0,0));uint32_t script_key=r.key;
    CHECK(!rpc(&s,10,W32R_DELETE_VALUE,script_key,"","",0,NULL,0,0));
    CHECK(!rpc(&s,10,W32R_CLOSE,script_key,"","",0,NULL,0,0));
    uint32_t key=create(&s,"Software\\Microsoft\\Windows\\CurrentVersion");
    CHECK(!rpc(&s,10,W32R_DELETE_VALUE,key,"","RegisteredOwner",0,NULL,0,0));
    CHECK(!rpc(&s,10,W32R_DELETE_KEY,key,"Run","",0,NULL,0,0));CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\Windows\\CurrentVersion","",0,NULL,0,0));key=r.key;
    CHECK(get(&s,key,"RegisteredOwner")==2);
    CHECK(rpc(&s,10,W32R_OPEN,key,"Run","",0,NULL,0,0)==2);
    CHECK(wr_defaults(&s,800,600,32));CHECK(!s.hive[0].dirty&&!s.hive[1].dirty);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCR,".js","",0,NULL,0,0));script_key=r.key;
    CHECK(get(&s,script_key,"")==2);CHECK(!rpc(&s,10,W32R_CLOSE,script_key,"","",0,NULL,0,0));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCU,"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders","",0,NULL,0,0));
    uint32_t folders=r.key;CHECK(get(&s,folders,"Cache")==2);
    CHECK(!rpc(&s,10,W32R_CLOSE,folders,"","",0,NULL,0,0));
    puts("PASS integ9 registry: default cache/cookies/history in both folder families, persisted deletion preserved");
    CHECK(rpc(&s,10,W32R_OPEN,W32R_HKLM,
              "Software\\Microsoft\\DirectPlay\\Service Providers\\Internet TCP/IP Connection For DirectPlay",
              "",0,NULL,0,0)==2);
    CHECK(get(&s,key,"RegisteredOwner")==2);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCC,"Display\\Settings","",0,NULL,0,0));
    CHECK(!get(&s,r.key,"BitsPerPixel")&&result[40]==32);
    wr_destroy(&s);clear(&d);
}
static void reconciliation(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);
    CHECK(!rpc(&s,10,W32R_WINDOW_ALLOC,0,"","Dead owner",0,NULL,0,123));uint32_t dead=r.key;
    CHECK(!rpc(&s,20,W32R_WINDOW_ALLOC,0,"","Live owner",0,NULL,0,321));uint32_t live=r.key;
    CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","Local dead",0,NULL,0,1));uint32_t atom=r.key;
    CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","Global survives",0,NULL,0,0));uint32_t global=r.key;
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);CHECK(!wr_reconcile(&s,only_twenty,NULL));
    CHECK(rpc(&s,20,W32R_WINDOW_GET,dead,"","",0,NULL,0,0)==1400);
    CHECK(!rpc(&s,20,W32R_WINDOW_GET,live,"","",0,NULL,0,0));
    CHECK(rpc(&s,10,W32R_ATOM_NAME,atom,"","",0,NULL,0,1)==6);
    CHECK(!rpc(&s,20,W32R_ATOM_FIND,0,"","Global survives",0,NULL,0,0)&&r.key==global);
    /* Codex review of wt/q3crash (P2): a desktop replaced after its death in
     * the same boot starts its server without --fresh-clients; the surviving
     * program's HWND and local atom keep their values across that restart,
     * while a cold boot's reset (wr_clients_reset) removes them. */
    CHECK(!rpc(&s,20,W32R_ATOM_ADD,0,"","Live local",0,NULL,0,1));uint32_t live_atom=r.key;
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);CHECK(!wr_reconcile(&s,only_twenty,NULL));
    CHECK(!rpc(&s,20,W32R_WINDOW_GET,live,"","",0,NULL,0,0));
    CHECK(!rpc(&s,20,W32R_ATOM_NAME,live_atom,"","",0,NULL,0,1));
    CHECK(!rpc(&s,20,W32R_ATOM_FIND,0,"","Live local",0,NULL,0,1)&&r.key==live_atom);
    wr_destroy(&s);start(&s,&d);CHECK(!wr_clients_reset(&s));
    CHECK(rpc(&s,20,W32R_WINDOW_GET,live,"","",0,NULL,0,0)==1400);
    CHECK(rpc(&s,20,W32R_ATOM_NAME,live_atom,"","",0,NULL,0,1)==6);
    CHECK(!rpc(&s,20,W32R_ATOM_FIND,0,"","Global survives",0,NULL,0,0)&&r.key==global);
    wr_destroy(&s);clear(&d);
}
static int nobody(void *o,uint32_t pid){(void)o;(void)pid;return 0;}
static int unknown(void *o,uint32_t pid){(void)o;(void)pid;return -1;}
static void batch_reconciliation(void)
{
    for(unsigned fresh=0;fresh<2;fresh++){
        struct disk d={0};struct wr_server s;start(&s,&d);
        CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","Global batch",0,NULL,0,0));uint32_t global=r.key;
        for(unsigned i=0;i<50;i++){
            CHECK(!rpc(&s,100+i,W32R_CLIENT,0,"","",0,NULL,0,0));
            CHECK(!rpc(&s,100+i,W32R_WINDOW_ALLOC,0,"","Old window",0,NULL,0,1));
        }
        /* PROGMAN conversations and HWNDs share this reserved ID allocator. */
        uint32_t conversation=wr_new_id(&s);CHECK(conversation);
        uint32_t reserved=s.reserved_id,old_id=s.next_id;
        CHECK(!wr_flush(&s)); /* fx-acc4: all 100 objects reach the disk (orderly) */
        wr_destroy(&s);start(&s,&d);CHECK(s.next_id==reserved);
        d.event=0;CHECK(wr_reconcile(&s,unknown,NULL)==1016 && !d.event);
        /* One save = inactive-slot write, sync, marker patch, sync. */
        CHECK(!(fresh?wr_clients_reset(&s):wr_reconcile(&s,nobody,NULL)));
        CHECK(d.event==4 && !s.live_count && s.reserved_id==reserved && s.next_id==reserved);
        CHECK(!wr_reconcile(&s,nobody,NULL) && d.event==4);
        CHECK(rpc(&s,10,W32R_WINDOW_ENUM,0,"","",0,NULL,0,0)==259);
        CHECK(!rpc(&s,10,W32R_ATOM_FIND,0,"","Global batch",0,NULL,0,0) && r.key==global);
        wr_destroy(&s);start(&s,&d);
        CHECK(!rpc(&s,10,W32R_WINDOW_ALLOC,0,"","New window",0,NULL,0,1) && r.key>=reserved && r.key>old_id && r.key>conversation);
        CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","New local",0,NULL,0,1) && r.key>global+50);
        wr_destroy(&s);clear(&d);
    }
    /* Failed batch commit must not publish a partially scrubbed directory. */
    for(unsigned phase=1;phase<=4;phase++){
        struct disk d={0};struct wr_server s;start(&s,&d);
        CHECK(!rpc(&s,10,W32R_WINDOW_ALLOC,0,"","Keep on failure",0,NULL,0,1));uint32_t hwnd=r.key;
        d.event=0;d.fail=(int)phase;d.cut=0;
        CHECK(wr_clients_reset(&s)==1016);
        CHECK(!rpc(&s,10,W32R_WINDOW_GET,hwnd,"","",0,NULL,0,0));
        d.fail=0;CHECK(!wr_clients_reset(&s));
        wr_destroy(&s);start(&s,&d);
        CHECK(rpc(&s,10,W32R_WINDOW_GET,hwnd,"","",0,NULL,0,0)==1400);
        wr_destroy(&s);clear(&d);
    }
    puts("PASS stale batch: 50 owners/100 objects, one write + patch + two syncs, globals/counters preserved, four commit failures");
}
/* fx-acc4: window records are checkpointed lazily (Windows 98 keeps window
 * state in memory only); atoms and the HWND reservation stay synchronous. */
static uint32_t lazy_window(struct wr_server *s,uint32_t parent,const char *title)
{
    CHECK(!rpc(s,10,W32R_WINDOW_ALLOC,0,"","Control",0,NULL,0,7));uint32_t h=r.key;
    uint8_t set[WR+W32R_NAME];struct w32r_window v={.hwnd=h,.pid=10,.tid=7,.parent=parent};size_t n=strlen(title)+1;
    memcpy(set,&v,WR);memcpy(set+WR,title,n);CHECK(!rpc(s,10,W32R_WINDOW_SET,h,"","",0,set,(uint32_t)(WR+n),0));
    return h;
}
static void atom_process_crash(const char *path)
{
    int fds[2];CHECK(!pipe(fds));pid_t child=fork();CHECK(child>=0);
    if(!child){
        close(fds[0]);struct wr_io disk;wr_posix_io(&disk,path);struct wr_server s;CHECK(wr_init(&s,&disk,0));
        CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","Process crash atom",0,NULL,0,0));
        uint32_t issued[2]={r.key,wr_new_id(&s)};CHECK(issued[1]);transfer(fds[1],issued,sizeof(issued),1);
        raise(SIGKILL);_exit(99); /* no wr_flush, destroy or exit handlers */
    }
    close(fds[1]);uint32_t issued[2];transfer(fds[0],issued,sizeof(issued),0);close(fds[0]);
    int status;CHECK(waitpid(child,&status,0)==child && WIFSIGNALED(status) && WTERMSIG(status)==SIGKILL);
    struct wr_io disk;wr_posix_io(&disk,path);struct wr_server s;CHECK(wr_init(&s,&disk,0));
    CHECK(!rpc(&s,20,W32R_ATOM_FIND,0,"","Process crash atom",0,NULL,0,0)&&r.key==issued[0]);
    CHECK(!rpc(&s,20,W32R_ATOM_DELETE,issued[0],"","",0,NULL,0,0));
    CHECK(!rpc(&s,20,W32R_ATOM_ADD,0,"","After process crash",0,NULL,0,0)&&r.key>issued[0]);
    CHECK(wr_new_id(&s)>issued[1]);wr_destroy(&s);
    puts("PASS fx-q3resp atom process crash: SIGKILL after cache write, restart finds atom, deleted atom and HWND IDs never reused");
}
static void atom_journal(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);
    unsigned syncs=d.syncs,writes=d.whole_directory_writes;uint32_t ids[1000];
    for(unsigned i=0;i<1000;i++){
        char name[32];snprintf(name,sizeof(name),"journal-%u",i);
        CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"",name,0,NULL,0,0));ids[i]=r.key;
    }
    CHECK(d.syncs==syncs && d.whole_directory_writes==writes && d.event==1000);
    CHECK(wr_deadline(&s)==2000);
    CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","journal-0",0,NULL,0,0) && r.key==ids[0]);
    CHECK(!rpc(&s,10,W32R_ATOM_DELETE,ids[0],"","",0,NULL,0,0)); /* refcount remains 1 */
    CHECK(!rpc(&s,10,W32R_ATOM_DELETE,ids[1],"","",0,NULL,0,0));
    uint32_t reserved_id=wr_new_id(&s);CHECK(reserved_id && d.syncs==syncs && d.whole_directory_writes==writes);
    wr_destroy(&s);start(&s,&d); /* crash: no flush/checkpoint */
    for(unsigned i=0;i<1000;i++){
        char name[32];snprintf(name,sizeof(name),"journal-%u",i);
        CHECK(rpc(&s,10,W32R_ATOM_FIND,0,"",name,0,NULL,0,0)==(i==1?6u:0u));
        if(i!=1)CHECK(r.key==ids[i]);
    }
    CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","journal-after-crash",0,NULL,0,0) && r.key>ids[999]);
    CHECK(wr_new_id(&s)>reserved_id);
    CHECK(!wr_tick(&s,1999) && d.syncs==syncs && d.whole_directory_writes==writes);
    CHECK(!wr_tick(&s,2000) && d.whole_directory_writes==writes+1);
    /* fx-w32fix: acc-desktop-cd on a7530f8447db02dc. A program's first
     * CreateWindow registers user32's predefined classes, one local atom
     * each; with each add slower than 2 s the checkpoint ran between every
     * pair and every add after it truncated SERVICE.CRD (and each checkpoint
     * its slot). No add may replace a non-empty file, a checkpoint never
     * truncates its slot (only the journal's rare compaction may truncate,
     * inside a checkpoint), and a checkpoint is its two fsyncs. */
    {
        uint64_t now=4000; /* the first checkpoint below creates SERVICE.CRS.1 */
        static const char *const classes[]={"Button","Edit","Static","ListBox","ScrollBar","ComboBox","ComboLBox","MDICLIENT"};
        for(unsigned i=0;i<8;i++){
            unsigned events=d.event,before=d.syncs,truncations=d.truncations;
            CHECK(!rpc(&s,12,W32R_ATOM_ADD,0,"",classes[i],0,NULL,0,1)&&d.event==events+1&&d.syncs==before);
            CHECK(d.truncations==truncations);
            now+=2100;s.now=now;writes=d.whole_directory_writes;unsigned slot_truncations=d.slot_truncations;
            CHECK(!wr_tick(&s,now)&&d.syncs==before+2&&d.whole_directory_writes==writes+1&&d.slot_truncations==slot_truncations);
        }
        wr_destroy(&s);start(&s,&d); /* crash: every class atom is still there */
        for(unsigned i=0;i<8;i++)CHECK(!rpc(&s,12,W32R_ATOM_FIND,0,"",classes[i],0,NULL,0,1));
    }
    /* Every failed checkpoint stage may leave a valid newer slot. Subsequent
     * deltas must still replay above that sequence, not disappear behind it. */
    for(unsigned phase=1;phase<=4;phase++){
        CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","journal-0",0,NULL,0,0));
        d.event=0;d.fail=(int)phase;d.cut=0;CHECK(wr_flush(&s)==1016);d.fail=0;
        char name[32];snprintf(name,sizeof(name),"after-failed-save-%u",phase);
        CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"",name,0,NULL,0,0));uint32_t id=r.key;
        wr_destroy(&s);start(&s,&d);CHECK(!rpc(&s,10,W32R_ATOM_FIND,0,"",name,0,NULL,0,0)&&r.key==id);
    }
    /* No valid checkpoint exists if the FIRST checkpoint tears. A complete
     * base-zero journal must still recover all acknowledged atoms. */
    for(unsigned phase=1;phase<=4;phase++){
        struct disk fresh={0};struct wr_server first;start(&first,&fresh);
        CHECK(!rpc(&first,10,W32R_ATOM_ADD,0,"","Before first checkpoint",0,NULL,0,0));uint32_t before=r.key;
        fresh.event=0;fresh.fail=(int)phase;fresh.cut=0;CHECK(wr_flush(&first)==1016);fresh.fail=0;
        CHECK(!rpc(&first,10,W32R_ATOM_ADD,0,"","After first checkpoint failure",0,NULL,0,0));uint32_t after=r.key;
        wr_destroy(&first);start(&first,&fresh);
        CHECK(!rpc(&first,10,W32R_ATOM_FIND,0,"","Before first checkpoint",0,NULL,0,0)&&r.key==before);
        CHECK(!rpc(&first,10,W32R_ATOM_FIND,0,"","After first checkpoint failure",0,NULL,0,0)&&r.key==after);
        wr_destroy(&first);clear(&fresh);
    }
    /* Torn unacknowledged append; retry with a shorter record, then restart. */
    d.event=0;d.fail=1;d.cut=20;
    CHECK(rpc(&s,10,W32R_ATOM_ADD,0,"","unpublished-long-atom-name",0,NULL,0,0)==1016);
    d.fail=0;CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","short",0,NULL,0,0));uint32_t short_id=r.key;
    wr_destroy(&s);start(&s,&d);
    CHECK(!rpc(&s,10,W32R_ATOM_FIND,0,"","short",0,NULL,0,0)&&r.key==short_id);
    CHECK(rpc(&s,10,W32R_ATOM_FIND,0,"","unpublished-long-atom-name",0,NULL,0,0)==6);
    wr_destroy(&s);clear(&d);
    puts("PASS fx-q3resp atoms: 1000 adds, zero barriers/directory copies; process-crash IDs/refcounts/deletion/reservation; checkpoint failures and torn tail");
}
static void directory_boundary(void);
static void lazy_directory(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);
    CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","Lazy class",0,NULL,0,1));uint32_t atom=r.key;
    CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","Lazy global",0,NULL,0,0));uint32_t global=r.key;
    CHECK(!rpc(&s,10,W32R_WINDOW_ALLOC,0,"","Dialog",0,NULL,0,7));uint32_t dialog=r.key; /* reserves 1024 HWNDs */
    CHECK(!wr_flush(&s)&&wr_deadline(&s)==UINT64_MAX);uint32_t reserved=s.reserved_id;
    /* (1) A wizard page: 20 controls created and titled, one destroyed, no write. */
    d.event=0;s.now=1000;uint32_t controls[20];
    for(unsigned i=0;i<20;i++){controls[i]=lazy_window(&s,dialog,"Next >");s.now+=50;}
    CHECK(!rpc(&s,10,W32R_WINDOW_FREE,controls[19],"","",0,NULL,0,0));
    /* fx-w32fix round 2 (lead decision 1): the burst's requests ran until
     * 2000 ms; the checkpoint waits WR_DIRECTORY_QUIET after the last one. */
    CHECK(d.event==0&&wr_deadline(&s)==2000+WR_DIRECTORY_QUIET); /* no SERVICE.CRS (nor hive) write */
    /* (2) One commit for the whole burst, once requests have stopped. */
    CHECK(!wr_tick(&s,2000+WR_DIRECTORY_QUIET-1)&&d.event==0);
    CHECK(!wr_tick(&s,2000+WR_DIRECTORY_QUIET)&&d.event==4&&wr_deadline(&s)==UINT64_MAX);
    CHECK(!wr_tick(&s,9000)&&d.event==4);
    /* fx-netshare-io: an identical WINDOW_SET arms no checkpoint. */
    {uint8_t same[WR+W32R_NAME];struct w32r_window v={.hwnd=controls[0],.pid=10,.tid=7,.parent=dialog};memcpy(same,&v,WR);memcpy(same+WR,"Next >",7);
     CHECK(!rpc(&s,10,W32R_WINDOW_SET,controls[0],"","",0,same,WR+7,0)&&wr_deadline(&s)==UINT64_MAX&&d.event==4);}
    /* A failed lazy commit is retried at the interval, not in a zero-time loop. */
    uint32_t retried=lazy_window(&s,dialog,"Retry");
    d.event=0;d.fail=1;unsigned logs=d.logs;
    CHECK(wr_tick(&s,11000)==1016&&d.logs==logs+1&&wr_deadline(&s)==13000);
    d.fail=0;d.event=0;CHECK(!wr_tick(&s,12999)&&d.event==0);
    CHECK(!wr_tick(&s,13000)&&d.event==4&&wr_deadline(&s)==UINT64_MAX);
    /* Atom deltas do not checkpoint pending windows. */
    uint32_t carried=lazy_window(&s,dialog,"Carried");d.event=0;
    CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","Lazy second",0,NULL,0,1)&&d.event==1&&wr_deadline(&s)==15000);
    CHECK(!wr_tick(&s,15000)&&wr_deadline(&s)==UINT64_MAX);
    /* (3) A crash (no flush) loses only the unflushed window records. */
    uint32_t lost=lazy_window(&s,dialog,"Lost");
    uint8_t set[WR+W32R_NAME];struct w32r_window v={.hwnd=controls[0],.pid=10,.tid=7,.parent=dialog};memcpy(set,&v,WR);memcpy(set+WR,"Changed",8);
    CHECK(!rpc(&s,10,W32R_WINDOW_SET,controls[0],"","",0,set,WR+8,0));
    wr_destroy(&s);start(&s,&d);
    CHECK(rpc(&s,10,W32R_WINDOW_GET,lost,"","",0,NULL,0,0)==1400);
    CHECK(!rpc(&s,10,W32R_WINDOW_GET,controls[0],"","",0,NULL,0,0)&&!strcmp((const char *)result+40+WR,"Next >"));
    CHECK(!rpc(&s,10,W32R_WINDOW_GET,carried,"","",0,NULL,0,0)&&!rpc(&s,10,W32R_WINDOW_GET,retried,"","",0,NULL,0,0));
    CHECK(rpc(&s,10,W32R_WINDOW_GET,controls[19],"","",0,NULL,0,0)==1400);
    CHECK(!rpc(&s,10,W32R_ATOM_FIND,0,"","Lazy class",0,NULL,0,1)&&r.key==atom);
    CHECK(!rpc(&s,20,W32R_ATOM_FIND,0,"","Lazy global",0,NULL,0,0)&&r.key==global);
    CHECK(!rpc(&s,10,W32R_WINDOW_ALLOC,0,"","After crash",0,NULL,0,7)&&r.key>lost&&r.key>=reserved);
    uint32_t after=r.key;CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","Lazy third",0,NULL,0,1)&&r.key>atom+1);
    /* (4) wr_flush commits at once. */
    uint32_t flushed=lazy_window(&s,after,"Flushed");d.event=0;
    CHECK(!wr_flush(&s)&&d.event==4&&wr_deadline(&s)==UINT64_MAX);
    wr_destroy(&s);start(&s,&d);CHECK(!rpc(&s,10,W32R_WINDOW_GET,flushed,"","",0,NULL,0,0));
    /* Exit (fx-w32fix round 2): the client's windows and local atoms are
     * removed (the atom deletions journaled in the cache), no checkpoint: the
     * lazy one follows. A crash before it restores the dead client's windows,
     * which the next server's reconciliation removes (it is not alive). */
    {
        struct disk saved={0};uint64_t now=20000;s.now=now;
        d.event=0;unsigned syncs=d.syncs,writes=d.whole_directory_writes;
        CHECK(!wr_exit(&s,10)&&d.syncs==syncs&&d.whole_directory_writes==writes&&d.event>=1);
        CHECK(wr_deadline(&s)!=UINT64_MAX&&wr_deadline(&s)<=now+WR_DIRECTORY_QUIET);
        clone(&saved,&d);   /* the disk as a crash now would leave it */
        CHECK(!wr_tick(&s,wr_deadline(&s))&&d.syncs==syncs+2&&wr_deadline(&s)==UINT64_MAX);
        wr_destroy(&s);start(&s,&d);CHECK(rpc(&s,10,W32R_WINDOW_GET,flushed,"","",0,NULL,0,0)==1400);
        wr_destroy(&s);start(&s,&saved);
        CHECK(!rpc(&s,20,W32R_WINDOW_GET,flushed,"","",0,NULL,0,0));   /* the crash kept it */
        CHECK(!wr_reconcile(&s,only_twenty,NULL)&&rpc(&s,20,W32R_WINDOW_GET,flushed,"","",0,NULL,0,0)==1400);
        CHECK(rpc(&s,20,W32R_ATOM_FIND,0,"","Lazy class",0,NULL,0,1)==6);   /* its local atoms too */
        wr_destroy(&s);clear(&saved);
    }
    clear(&d);
    /* A session-only server (the per-user w32srv) ticks and flushes it too. */
    start(&s,&d);s.session_only=1;s.now=100;
    CHECK(!rpc(&s,10,W32R_WINDOW_ALLOC,0,"","Session",0,NULL,0,7));uint32_t session=r.key;
    CHECK(!wr_flush(&s));uint32_t later=lazy_window(&s,session,"Later");d.event=0;
    CHECK(wr_deadline(&s)==2100&&!wr_tick(&s,2099)&&d.event==0&&!wr_tick(&s,2100)&&d.event==4);
    wr_destroy(&s);start(&s,&d);CHECK(!rpc(&s,10,W32R_WINDOW_GET,later,"","",0,NULL,0,0));
    wr_destroy(&s);clear(&d);
    /* fx-w32fix round 2 (lead decision 1): while requests keep flowing the
     * checkpoint waits, but never longer than WR_DIRECTORY_CAP after the
     * first unsaved change: a request every 500 ms for 30 s (a program's
     * first windows, an installer's dialogs) pays one checkpoint per 10 s,
     * not one every 2 s (fifteen); a quiet gap then commits the rest. */
    {
        start(&s,&d);s.now=1000;CHECK(!rpc(&s,10,W32R_WINDOW_ALLOC,0,"","Flow",0,NULL,0,7));uint32_t flow=r.key;
        CHECK(!wr_flush(&s));d.event=0;unsigned syncs=d.syncs,checkpoints=0,old_rule=0;uint64_t dirty_from=0,old_from=0;
        for(uint64_t now=2000;now<32000;now+=500){
            s.now=now;
            if(now%1000)CHECK(!rpc(&s,10,W32R_WINDOW_GET,flow,"","",0,NULL,0,0));   /* a read also holds it off */
            else {
                char t[32];snprintf(t,sizeof(t),"Flow %llu",(unsigned long long)now);lazy_window(&s,flow,t);
                if(!dirty_from)dirty_from=now;
                if(!old_from)old_from=now;
            }
            if(old_from&&now-old_from>=2000){old_rule++;old_from=0;}   /* the former rule: 2000 ms after the first change */
            unsigned before=d.syncs;CHECK(!wr_tick(&s,now));
            if(d.syncs!=before){
                CHECK(d.syncs==before+2&&dirty_from&&now-dirty_from<=WR_DIRECTORY_CAP);
                checkpoints++;dirty_from=0;
            }
        }
        CHECK(checkpoints>=2&&checkpoints<=3&&d.syncs==syncs+2*checkpoints);
        uint64_t due=wr_deadline(&s);CHECK(due!=UINT64_MAX&&due<=31500+WR_DIRECTORY_QUIET);
        CHECK(!wr_tick(&s,due-1)&&d.syncs==syncs+2*checkpoints);
        CHECK(!wr_tick(&s,due)&&d.syncs==syncs+2*checkpoints+2&&wr_deadline(&s)==UINT64_MAX);
        /* the cap alone: the very first checkpoint of a burst at WR_DIRECTORY_CAP */
        s.now=40000;lazy_window(&s,flow,"Cap");CHECK(wr_deadline(&s)==40000+WR_DIRECTORY_QUIET);
        for(uint64_t now=40500;now<=40000+WR_DIRECTORY_CAP;now+=500){
            s.now=now;CHECK(!rpc(&s,10,W32R_WINDOW_GET,flow,"","",0,NULL,0,0));
            CHECK(wr_deadline(&s)==(now+WR_DIRECTORY_QUIET<40000+WR_DIRECTORY_CAP?now+WR_DIRECTORY_QUIET:40000+WR_DIRECTORY_CAP));
            unsigned before=d.syncs;CHECK(!wr_tick(&s,now));CHECK(d.syncs==before+(now==40000+WR_DIRECTORY_CAP?2u:0u));
        }
        CHECK(old_rule>=3*checkpoints);
        printf("PASS fx-w32fix round 2 directory checkpoint: a change a second and a read between for 30 s -> %u checkpoints "
               "(the former 2000 ms rule: %u), then one %u ms after the last request; cap %u ms\n",checkpoints,old_rule,WR_DIRECTORY_QUIET,WR_DIRECTORY_CAP);
        wr_destroy(&s);clear(&d);
    }
    directory_boundary();
    puts("PASS fx-acc4 lazy window directory: 41 window changes, one commit once requests stop (fx-w32fix round 2), retry at the interval, atoms and reservation cache-journaled, crash loses only unflushed records, no HWND reuse");
}
/* fx-xprocwin: the window server's tree, as another process's USER reads it
 * (Wine 10.0 server/window.c: get_window_children, set_window_pos). */
static uint32_t tree_rpc(struct wr_server *s,uint32_t pid,unsigned op,uint32_t key,uint32_t index,uint32_t type,uint32_t flags,const char *name,const void *data,uint32_t n)
{
    uint8_t input[W32R_MAX];struct w32r_request a={1,op,key,index,type,0,flags,1,(uint32_t)strlen(name)+1,n};
    memcpy(input,&a,40);input[40]=0;memcpy(input+41,name,a.name_bytes);if(n)memcpy(input+41+a.name_bytes,data,n);
    size_t used;CHECK(!wr_dispatch(s,pid,input,41+a.name_bytes+n,result,sizeof(result),&used));memcpy(&r,result,40);
    CHECK(used==40+r.data_bytes);return r.error;
}
static uint32_t tree_window(struct wr_server *s,uint32_t pid,uint32_t parent,uint32_t atom,uint32_t style,uint32_t exstyle,uint32_t id,uint32_t z,const char *title)
{
    struct w32r_window v={.pid=pid,.tid=pid+1,.parent=parent,.class_atom=atom,.flags=style,.exstyle=exstyle,.id=id,
        .instance=0x400000,.window_left=(int32_t)id,.window_top=2,.window_right=(int32_t)id+30,.window_bottom=22,
        .client_left=(int32_t)id+1,.client_top=3,.client_right=(int32_t)id+29,.client_bottom=21,.z=z};
    CHECK(!tree_rpc(s,pid,W32R_WINDOW_ALLOC,0,pid+1,atom,style,title,&v,sizeof(v)));return r.key;
}
/* The entries of a CHILDREN reply: handles into OUT, titles/classes checked by the caller. */
static uint32_t tree_z[700];
static uint32_t tree_entries(uint32_t *out,uint32_t cap,const char **titles,const char **classes)
{
    const uint8_t *p=result+40,*end=p+r.data_bytes;uint32_t n=0;
    for(uint32_t k=0;k<r.count;k++){
        struct w32r_window v;CHECK((size_t)(end-p)>=sizeof(v)+2);memcpy(&v,p,sizeof(v));
        const char *title=(const char *)p+sizeof(v),*klass=title+strlen(title)+1;
        CHECK((const uint8_t *)klass+strlen(klass)<end);
        if(n<cap){out[n]=v.hwnd;if(n<700)tree_z[n]=(v.exstyle&8)?UINT32_MAX:v.z;if(titles)titles[n]=title;if(classes)classes[n]=klass;}
        n++;p=(const uint8_t *)klass+strlen(klass)+1;
    }
    CHECK(p==end);return n;
}
static void window_tree(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);s.now=1000;
    CHECK(!rpc(&s,10,W32R_ATOM_ADD,0,"","HH Child",0,NULL,0,1));uint32_t pane=r.key;   /* process 10's class */
    CHECK(!rpc(&s,20,W32R_ATOM_ADD,0,"","Caller",0,NULL,0,1));uint32_t caller=r.key;   /* process 20's */
    uint32_t dialog=tree_window(&s,10,0,32770,0x90c80000u,0,0,1,"Viewer");
    uint32_t a=tree_window(&s,10,dialog,pane,0x50000000u,0,100,5,"Alpha");
    uint32_t b=tree_window(&s,10,dialog,pane,0x50000000u,0,101,9,"Beta");
    uint32_t c=tree_window(&s,10,dialog,pane,0x50000000u,0,102,7,"Gamma");
    uint32_t g=tree_window(&s,10,b,pane,0x50000000u,0,0x701,1,"Grandchild");
    uint32_t top=tree_window(&s,10,dialog,0x8000,0x40000000u,8 /* WS_EX_TOPMOST */,103,0,"Topmost");
    uint32_t own=tree_window(&s,20,0,caller,0x10cf0000u,0,0,1,"Caller window");
    CHECK(!wr_flush(&s)&&wr_deadline(&s)==UINT64_MAX);
    /* Another process lists the dialog's children: topmost first, then by z,
     * highest first; with their class names and titles. */
    uint32_t h[16];const char *titles[16],*classes[16];
    CHECK(!tree_rpc(&s,20,W32R_WINDOW_CHILDREN,dialog,0,0,0,"",NULL,0)&&r.type==4&&r.count==4);
    CHECK(tree_entries(h,16,titles,classes)==4&&h[0]==top&&h[1]==b&&h[2]==c&&h[3]==a);
    CHECK(!strcmp(titles[1],"Beta")&&!strcmp(classes[1],"HH Child")&&!strcmp(titles[0],"Topmost"));
    CHECK(!strcmp(classes[0],""));   /* an integer class atom has no name in the directory */
    /* Depth first: each child followed by its descendants. */
    CHECK(!tree_rpc(&s,20,W32R_WINDOW_CHILDREN,dialog,0,0,1,"",NULL,0)&&r.type==5&&r.count==5);
    CHECK(tree_entries(h,16,0,0)==5&&h[0]==top&&h[1]==b&&h[2]==g&&h[3]==c&&h[4]==a);
    /* The top-level windows in directory order (as WINDOW_ENUM). */
    CHECK(!tree_rpc(&s,10,W32R_WINDOW_CHILDREN,0,0,0,0,"",NULL,0)&&r.type==2&&tree_entries(h,16,titles,classes)==2);
    CHECK(h[0]==own&&h[1]==dialog&&!strcmp(classes[0],"Caller"));
    CHECK(!rpc(&s,10,W32R_WINDOW_ENUM,0,"","",0,NULL,0,0)&&r.key==own);
    /* Index past the end: none; refusals. */
    CHECK(!tree_rpc(&s,20,W32R_WINDOW_CHILDREN,dialog,9,0,0,"",NULL,0)&&r.type==4&&r.count==0&&!r.data_bytes);
    CHECK(tree_rpc(&s,20,W32R_WINDOW_CHILDREN,0x7ffff000u,0,0,0,"",NULL,0)==1400);
    CHECK(tree_rpc(&s,20,W32R_WINDOW_CHILDREN,dialog,0,1,0,"",NULL,0)==87);
    CHECK(tree_rpc(&s,20,W32R_WINDOW_CHILDREN,dialog,0,0,2,"",NULL,0)==87);
    CHECK(tree_rpc(&s,20,W32R_WINDOW_CHILDREN,dialog,0,0,0,"x",NULL,0)==87);
    CHECK(tree_rpc(&s,20,W32R_WINDOW_CHILDREN,dialog,0,0,0,"","x",1)==87);
    /* PLACE: the owner's rectangles and stacking, all or none, never a checkpoint. */
    struct w32r_window_place place[2]={{a,40,50,140,90,41,51,139,89,20},{c,1,1,2,2,1,1,2,2,3}};
    CHECK(!tree_rpc(&s,10,W32R_WINDOW_PLACE,0,0,0,0,"",place,sizeof(place))&&r.count==2&&wr_deadline(&s)==UINT64_MAX);
    CHECK(!rpc(&s,20,W32R_WINDOW_GET,a,"","",0,NULL,0,0));
    {struct w32r_window v;memcpy(&v,result+40,WR);
     CHECK(v.window_left==40&&v.window_bottom==90&&v.client_left==41&&v.client_bottom==89&&v.z==20&&v.id==100&&v.instance==0x400000&&
           !strcmp((const char *)result+40+WR,"Alpha"));}
    CHECK(!tree_rpc(&s,20,W32R_WINDOW_CHILDREN,dialog,0,0,0,"",NULL,0)&&tree_entries(h,16,0,0)==4&&h[1]==a&&h[2]==b&&h[3]==c);
    struct w32r_window_place mixed[2]={{b,0,0,1,1,0,0,1,1,99},{own,0,0,1,1,0,0,1,1,99}};
    CHECK(tree_rpc(&s,10,W32R_WINDOW_PLACE,0,0,0,0,"",mixed,sizeof(mixed))==5);
    mixed[1].hwnd=0x7ffff000u;CHECK(tree_rpc(&s,10,W32R_WINDOW_PLACE,0,0,0,0,"",mixed,sizeof(mixed))==1400);
    CHECK(!rpc(&s,20,W32R_WINDOW_GET,b,"","",0,NULL,0,0));{struct w32r_window v;memcpy(&v,result+40,WR);CHECK(v.z==9);}   /* none applied */
    CHECK(tree_rpc(&s,10,W32R_WINDOW_PLACE,0,0,0,0,"",place,sizeof(place)-1)==87);
    CHECK(tree_rpc(&s,10,W32R_WINDOW_PLACE,0,0,0,0,"",NULL,0)==87);
    CHECK(tree_rpc(&s,10,W32R_WINDOW_PLACE,a,0,0,0,"",place,sizeof(place[0]))==87);
    CHECK(tree_rpc(&s,20,W32R_WINDOW_PLACE,0,0,0,0,"",&place[0],sizeof(place[0]))==5);
    /* WINDOW_SET: a change of what the checkpoint does not keep (extended
     * style, identifier, rectangles, owner) arms none; a title does. */
    {uint8_t set[WR+8];struct w32r_window v;CHECK(!rpc(&s,10,W32R_WINDOW_GET,c,"","",0,NULL,0,0));memcpy(&v,result+40,WR);
     v.exstyle=0x200;v.id=555;v.window_left=-7;memcpy(set,&v,WR);memcpy(set+WR,"Gamma",6);
     CHECK(!rpc(&s,10,W32R_WINDOW_SET,c,"","",0,set,WR+6,0)&&wr_deadline(&s)==UINT64_MAX);
     CHECK(!rpc(&s,20,W32R_WINDOW_GET,c,"","",0,NULL,0,0));struct w32r_window got;memcpy(&got,result+40,WR);
     CHECK(!memcmp(&got,&v,WR));
     memcpy(set+WR,"Gamma 2",8);CHECK(!rpc(&s,10,W32R_WINDOW_SET,c,"","",0,set,WR+8,0)&&wr_deadline(&s)==3000);}
    /* Paging: a parent with more children than one reply holds. */
    char title[201];memset(title,'t',200);title[200]=0;uint32_t many[600];
    for(unsigned i=0;i<600;i++)many[i]=tree_window(&s,10,dialog,pane,0x50000000u,0,1000+i,600-i,title);
    static uint32_t all[604],zs[604];unsigned seen=0,pages=0;uint32_t index=0;
    for(;;){
        CHECK(!tree_rpc(&s,20,W32R_WINDOW_CHILDREN,dialog,index,0,0,"",NULL,0)&&r.type==604);
        uint32_t got[700];uint32_t n=tree_entries(got,700,0,0);
        CHECK(n&&seen+n<=604);
        for(uint32_t k=0;k<n;k++){all[seen+k]=got[k];zs[seen+k]=tree_z[k];}
        seen+=n;pages++;index+=n;if(index>=r.type)break;
    }
    CHECK(seen==604&&pages>=3&&all[0]==top);
    for(unsigned i=1;i<604;i++){CHECK(zs[i-1]>=zs[i]);for(unsigned j=0;j<i;j++)CHECK(all[j]!=all[i]);}
    for(unsigned i=0;i<600;i++){unsigned j=0;while(j<604&&all[j]!=many[i])j++;CHECK(j<604);}
    wr_destroy(&s);clear(&d);
    puts("PASS fx-xprocwin window tree: CHILDREN topmost/z order, depth first, top-level directory order, class names, paging; PLACE owner-only all-or-none without checkpoint; SET of unkept fields without checkpoint");
}
/* UTF-8 titles of an exact byte length, within 255 Unicode scalars. */
static void sized_title(char *title,size_t n)
{
    size_t at=0;while(n-at>=4){memcpy(title+at,"\xf0\x9f\x90\xb6",4);at+=4;}
    if(n-at==3){memcpy(title+at,"\xe2\x82\xac",3);at+=3;}
    else if(n-at==2){memcpy(title+at,"\xc2\xa3",2);at+=2;}
    else if(n-at==1)title[at++]='x';
    title[n]=0;
}
static void directory_boundary(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);
    char title[W32R_NAME];sized_title(title,1020);
    size_t bytes=56;
    while(W32R_TEXT-bytes>=1049+29){
        CHECK(!rpc(&s,10,W32R_WINDOW_ALLOC,0,"",title,0,NULL,0,7));bytes+=1049;
    }
    /* Leave exactly one empty record's worth, then allocate up to the limit. */
    size_t tail=W32R_TEXT-bytes-29;
    sized_title(title,tail-29);
    CHECK(!rpc(&s,10,W32R_WINDOW_ALLOC,0,"",title,0,NULL,0,7));
    CHECK(!rpc(&s,10,W32R_WINDOW_ALLOC,0,"","",0,NULL,0,7));uint32_t empty=r.key;
    uint32_t next=s.next_id;
    CHECK(rpc(&s,10,W32R_WINDOW_ALLOC,0,"","",0,NULL,0,7)==8&&s.next_id==next);
    CHECK(!wr_flush(&s)); /* A refused ALLOC leaves a flushable checkpoint. */
    uint8_t set[WR+2];struct w32r_window v={.hwnd=empty,.pid=10,.tid=7};memcpy(set,&v,WR);memcpy(set+WR,"x",2);
    CHECK(rpc(&s,10,W32R_WINDOW_SET,empty,"","",0,set,sizeof(set),0)==8);
    CHECK(!rpc(&s,10,W32R_WINDOW_GET,empty,"","",0,NULL,0,0)&&result[40+WR]==0);
    CHECK(!wr_flush(&s)); /* A refused SET leaves the old record intact. */
    wr_destroy(&s);start(&s,&d);
    CHECK(rpc(&s,10,W32R_WINDOW_SET,empty,"","",0,set,sizeof(set),0)==8); /* parsed byte count */
    /* Shrink another record by one byte, then SET exactly to the boundary. */
    CHECK(!rpc(&s,10,W32R_WINDOW_ENUM,0,"","",0,NULL,0,1));
    uint32_t other=r.key;struct w32r_window w;memcpy(&w,result+40,WR);
    size_t len=strlen((char *)result+40+WR);CHECK(len>4);
    uint8_t smaller[WR+W32R_NAME];memcpy(smaller,&w,WR);sized_title((char *)smaller+WR,len-1);
    CHECK(!rpc(&s,10,W32R_WINDOW_SET,other,"","",0,smaller,(uint32_t)(WR+len),0));
    CHECK(!rpc(&s,10,W32R_WINDOW_SET,empty,"","",0,set,sizeof(set),0));
    CHECK(!wr_flush(&s));
    CHECK(!rpc(&s,10,W32R_WINDOW_FREE,empty,"","",0,NULL,0,0));
    CHECK(!rpc(&s,10,W32R_WINDOW_ALLOC,0,"","x",0,NULL,0,7));
    CHECK(!wr_flush(&s));wr_destroy(&s);clear(&d);
    puts("PASS directory serialized boundary: exact ALLOC/SET limit, refusals publish nothing, flush/reload/shrink/free preserve accounting");
}
static void concurrent(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);int fd[2][2];pid_t pids[2];
    for(unsigned c=0;c<2;c++){
        CHECK(!socketpair(AF_UNIX,SOCK_STREAM,0,fd[c]));pids[c]=fork();CHECK(pids[c]>=0);
        if(!pids[c]){
            close(fd[c][0]);for(unsigned i=0;i<100;i++){
                uint8_t b[512];char path[80];snprintf(path,sizeof(path),"Software\\Concurrent\\Client%u\\Key%u",c,i);
                struct w32r_request a={1,W32R_CREATE,W32R_HKLM,0,0,0xf003f,0,(uint32_t)strlen(path)+1,1,0};uint32_t n=40+a.path_bytes+1;
                memcpy(b,&a,40);memcpy(b+40,path,a.path_bytes);b[40+a.path_bytes]=0;transfer(fd[c][1],&n,4,1);transfer(fd[c][1],b,n,1);struct w32r_reply out;transfer(fd[c][1],&out,40,0);CHECK(!out.error&&out.key);
                a=(struct w32r_request){1,W32R_SET,out.key,0,4,0,0,1,6,4};n=51;
                memcpy(b,&a,40);b[40]=0;memcpy(b+41,"value",6);uint32_t value=c*1000+i;memcpy(b+47,&value,4);
                transfer(fd[c][1],&n,4,1);transfer(fd[c][1],b,n,1);transfer(fd[c][1],&out,40,0);CHECK(!out.error);
            }close(fd[c][1]);_exit(0);
        }close(fd[c][1]);
    }
    for(unsigned i=0;i<100;i++)for(unsigned c=0;c<2;c++)for(unsigned phase=0;phase<2;phase++){
        uint32_t n;uint8_t input[512],out[W32R_MAX];size_t used;transfer(fd[c][0],&n,4,0);CHECK(n<=512);transfer(fd[c][0],input,n,0);
        CHECK(!wr_dispatch(&s,100+c,input,n,out,sizeof(out),&used));transfer(fd[c][0],out,used,1);
    }
    for(unsigned c=0;c<2;c++){int status;CHECK(waitpid(pids[c],&status,0)==pids[c]);CHECK(WIFEXITED(status)&&!WEXITSTATUS(status));close(fd[c][0]);}
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    for(unsigned c=0;c<2;c++)for(unsigned i=0;i<100;i++){char path[80];snprintf(path,sizeof(path),"Software\\Concurrent\\Client%u\\Key%u",c,i);CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,path,"",0,NULL,0,0));uint32_t handle=r.key;
        CHECK(!get(&s,handle,"value")&&r.type==4&&r.data_bytes==4&&w32_u32(result+40)==c*1000+i);}
    wr_destroy(&s);clear(&d);
}
static uint32_t print_notified;
static uint32_t notify_print(void){print_notified++;return 0;}
static uint32_t owner_error;
static uint32_t owner_query(uint32_t pid,uint64_t *start)
{
    if(owner_error)return owner_error;
    if(pid!=10 && pid!=20)return 1168;
    *start=0x123456789ull;return 0;
}
static void malformed(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);uint8_t out[W32R_MAX];size_t n;
    for(unsigned i=0;i<42;i++){uint8_t input[42]={0};CHECK(!wr_dispatch(&s,10,input,i,out,sizeof(out),&n));CHECK(((struct w32r_reply *)out)->error==87);}
    CHECK(rpc(&s,10,0,W32R_HKLM,"","",0,NULL,0,0)==120);
    CHECK(rpc(&s,10,W32R_WINDOW_ALLOC,0,"","",0,NULL,0,0)==87);
    CHECK(!rpc(&s,10,W32R_PROFILE_ACQUIRE,0,"","",0,NULL,0,0)&&s.profile_owner==10);
    CHECK(rpc(&s,20,W32R_PROFILE_ACQUIRE,0,"","",0,NULL,0,0)==170&&s.profile_owner==10);
    CHECK(rpc(&s,20,W32R_PROFILE_RELEASE,0,"","",0,NULL,0,0)==5&&s.profile_owner==10);
    CHECK(!wr_exit(&s,10)&&!s.profile_owner);
    CHECK(!rpc(&s,20,W32R_PROFILE_ACQUIRE,0,"","",0,NULL,0,0)&&s.profile_owner==20);
    CHECK(rpc(&s,20,W32R_PROFILE_RELEASE,0,"","bad",0,NULL,0,0)==87&&s.profile_owner==20);
    CHECK(!rpc(&s,20,W32R_PROFILE_RELEASE,0,"","",0,NULL,0,0)&&!s.profile_owner);
    CHECK(rpc(&s,10,W32R_PROCESS_OWNER,0,"","",0,NULL,0,0)==120);
    CHECK(rpc(&s,10,W32R_PRINT_NOTIFY,0,"","",0,NULL,0,0)==120);
    s.print_notify=notify_print;CHECK(!rpc(&s,10,W32R_PRINT_NOTIFY,0,"","",0,NULL,0,0) && print_notified==1);
    CHECK(rpc(&s,10,W32R_PRINT_NOTIFY,0,"","bad",0,NULL,0,0)==87 && print_notified==1);
    /* fx-pointprint c19: the winspool relay (W32R_PRINT_CONNECT). */
    {
        const unsigned CONNECT=W32R_PC_CONNECT,DRIVER=W32R_PC_DRIVER,STATUS=W32R_PC_STATUS,CANCEL=W32R_PC_CANCEL,TAKE=W32R_PC_TAKE,DONE=W32R_PC_DONE,desktop=77;
        s.compat_writer_pid=desktop;
        CHECK(rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv","",0,NULL,0,CONNECT)==1801);                 /* not \\server\printer */
        CHECK(rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\a\\b","",0,NULL,0,CONNECT)==1801);
        CHECK(rpc(&s,10,W32R_PRINT_CONNECT,0,"srv\\a","",0,NULL,0,CONNECT)==1801);
        CHECK(rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\a","x",0,NULL,0,CONNECT)==87);               /* name must be empty */
        CHECK(rpc(&s,10,W32R_PRINT_CONNECT,5,"\\\\srv\\a","",0,NULL,0,CONNECT)==87);
        CHECK(rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\a","",0,"x",1,CONNECT)==87);
        CHECK(rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\a","",0,NULL,0,99)==87);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\prn","",0,NULL,0,CONNECT) && r.key && r.disposition==W32R_PC_QUEUED);
        uint32_t t1=r.key;
        CHECK(rpc(&s,20,W32R_PRINT_CONNECT,t1,"","",0,NULL,0,STATUS)==5);                             /* not its owner */
        CHECK(rpc(&s,10,W32R_PRINT_CONNECT,t1+100,"","",0,NULL,0,STATUS)==87);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,t1,"","",0,NULL,0,STATUS) && r.disposition==W32R_PC_QUEUED);
        CHECK(rpc(&s,10,W32R_PRINT_CONNECT,0,"","",0,NULL,0,TAKE)==5);                                 /* only the desktop takes */
        CHECK(rpc(&s,20,W32R_PRINT_CONNECT,t1,"","",3,NULL,0,DONE)==5);
        CHECK(!rpc(&s,desktop,W32R_PRINT_CONNECT,0,"","",0,NULL,0,TAKE) && r.key==t1 && r.type==1 && r.disposition==10 &&
              r.data_bytes==strlen("\\\\srv\\prn")+2 && !strcmp((char *)result+40,"\\\\srv\\prn") && !result[40+r.data_bytes-1]);
        CHECK(rpc(&s,desktop,W32R_PRINT_CONNECT,0,"","",0,NULL,0,TAKE)==259);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,t1,"","",0,NULL,0,STATUS) && r.disposition==W32R_PC_LAUNCHED);
        CHECK(rpc(&s,10,W32R_PRINT_CONNECT,t1,"","",3,NULL,0,DONE)==5);
        CHECK(!rpc(&s,desktop,W32R_PRINT_CONNECT,t1,"","",0,NULL,0,DONE));
        CHECK(rpc(&s,desktop,W32R_PRINT_CONNECT,t1,"","",0,NULL,0,DONE)==87);                         /* already finished */
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,t1,"","",0,NULL,0,STATUS) && r.disposition==W32R_PC_FINISHED && r.type==0);
        CHECK(rpc(&s,10,W32R_PRINT_CONNECT,t1,"","",0,NULL,0,STATUS)==87);                            /* released by the reply */
        /* AddPrinterDriver: an absolute INF directory and a driver name. */
        CHECK(rpc(&s,10,W32R_PRINT_CONNECT,0,"drv","HP",0,NULL,0,DRIVER)==87);
        CHECK(rpc(&s,10,W32R_PRINT_CONNECT,0,"C:\\DRV","",0,NULL,0,DRIVER)==87);
        CHECK(rpc(&s,10,W32R_PRINT_CONNECT,0,"C:\\DRV","0123456789012345678901234567890123456789012345678901234567890123",0,NULL,0,DRIVER)==87);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"C:\\DRV","HP LaserJet 4",0,NULL,0,DRIVER) && r.key && r.key!=t1);
        uint32_t t2=r.key;
        CHECK(!rpc(&s,desktop,W32R_PRINT_CONNECT,0,"","",0,NULL,0,TAKE) && r.key==t2 && r.type==2 && !strcmp((char *)result+40,"C:\\DRV") &&
              !strcmp((char *)result+40+7,"HP LaserJet 4"));
        CHECK(!rpc(&s,desktop,W32R_PRINT_CONNECT,t2,"","",1797,NULL,0,DONE));
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,t2,"","",0,NULL,0,STATUS) && r.disposition==W32R_PC_FINISHED && r.type==1797);
        /* Cancel: a queued request disappears, a launched one finishes as ERROR_CANCELLED and the desktop's late DONE is refused. */
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\q","",0,NULL,0,CONNECT));uint32_t t3=r.key;
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,t3,"","",0,NULL,0,CANCEL) && rpc(&s,10,W32R_PRINT_CONNECT,t3,"","",0,NULL,0,STATUS)==87);
        CHECK(rpc(&s,desktop,W32R_PRINT_CONNECT,0,"","",0,NULL,0,TAKE)==259);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\l","",0,NULL,0,CONNECT));uint32_t t4=r.key;
        CHECK(!rpc(&s,desktop,W32R_PRINT_CONNECT,0,"","",0,NULL,0,TAKE) && r.key==t4);
        CHECK(rpc(&s,20,W32R_PRINT_CONNECT,t4,"","",0,NULL,0,CANCEL)==5);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,t4,"","",0,NULL,0,CANCEL));
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,t4,"","",0,NULL,0,STATUS) && r.disposition==W32R_PC_FINISHED && r.type==1223);
        CHECK(rpc(&s,desktop,W32R_PRINT_CONNECT,t4,"","",0,NULL,0,DONE)==87);
        /* Bounds: two requests per client, eight in all; an exit frees them. */
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\s\\1","",0,NULL,0,CONNECT) && !rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\s\\2","",0,NULL,0,CONNECT));
        CHECK(rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\s\\3","",0,NULL,0,CONNECT)==170);
        for(unsigned pid=20;pid<=40;pid+=10)CHECK(!rpc(&s,pid,W32R_PRINT_CONNECT,0,"\\\\s\\a","",0,NULL,0,CONNECT) && !rpc(&s,pid,W32R_PRINT_CONNECT,0,"\\\\s\\b","",0,NULL,0,CONNECT));
        CHECK(rpc(&s,50,W32R_PRINT_CONNECT,0,"\\\\s\\z","",0,NULL,0,CONNECT)==170);
        CHECK(!wr_exit(&s,10) && !rpc(&s,50,W32R_PRINT_CONNECT,0,"\\\\s\\z","",0,NULL,0,CONNECT));
        /* Tokens are never reused while live and the desktop's exit cancels what it had taken. */
        uint32_t taken=0;
        for(unsigned i=0;i<7;i++){CHECK(!rpc(&s,desktop,W32R_PRINT_CONNECT,0,"","",0,NULL,0,TAKE));if(r.disposition==50)taken=r.key;}
        CHECK(taken && !rpc(&s,50,W32R_PRINT_CONNECT,taken,"","",0,NULL,0,STATUS) && r.disposition==W32R_PC_LAUNCHED);
        CHECK(!wr_exit(&s,desktop));
        CHECK(!rpc(&s,50,W32R_PRINT_CONNECT,taken,"","",0,NULL,0,STATUS) && r.disposition==W32R_PC_FINISHED && r.type==1223);
        for(unsigned pid=20;pid<=50;pid+=10)CHECK(!wr_exit(&s,pid));
        for(unsigned i=0;i<W32R_PC_MAX;i++)CHECK(!s.print_conn[i].token);
        s.compat_writer_pid=0;
        CHECK(rpc(&s,0xffffffffu,W32R_PRINT_CONNECT,0,"","",0,NULL,0,TAKE)==5);                       /* no desktop: nobody takes */
        puts("PASS print connection relay: validation, ownership, desktop-only take/done, cancel, bounds, exits");
    }
    /* fx-pointprint c20: the executor on the other side of the same service. */
    {
        const unsigned CONNECT=W32R_PC_CONNECT,DRIVER=W32R_PC_DRIVER,STATUS=W32R_PC_STATUS,CANCEL=W32R_PC_CANCEL,desktop=77;
        s.compat_writer_pid=desktop;pcx_server=&s;pcx_pid=desktop;
        struct pcx x;struct pcx_io pio={NULL,pcx_exchange,pcx_launch_cb,pcx_record,pcx_close_cb};pcx_init(&x,&pio);s.printconn_notify=pcx_notify_cb;
        CHECK(!pcx_take(&x) && pcx_state(&x)==PCX_IDLE);                                          /* nothing waits */
        /* a connection that succeeds: the exit status 0 of Printers */
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\prn","",0,NULL,0,CONNECT));uint32_t t1=r.key;
        CHECK(pcx_take(&x)==1 && pcx_state(&x)==PCX_TAKEN);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,t1,"","",0,NULL,0,STATUS) && r.disposition==W32R_PC_LAUNCHED);
        CHECK(!pcx_take(&x));                                                                    /* one active request at a time */
        pcx_launch_value=4242;pcx_launch_calls=0;CHECK(pcx_launch(&x)==1 && pcx_state(&x)==PCX_RUNNING && pcx_launch_calls==1 && !strcmp(pcx_target,"\\\\srv\\prn"));
        CHECK(!pcx_report(&x) && pcx_state(&x)==PCX_RUNNING);                                    /* still running: nothing to say */
        pcx_exited(&x,999,PCS_BASE<<8);CHECK(pcx_state(&x)==PCX_RUNNING);                         /* somebody else's child */
        pcx_exited(&x,4242,(int)(pcs_encode(0)<<8));CHECK(pcx_state(&x)==PCX_FINISHED);
        CHECK(pcx_report(&x)==1 && pcx_state(&x)==PCX_IDLE);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,t1,"","",0,NULL,0,STATUS) && r.disposition==W32R_PC_FINISHED && r.type==0);
        /* each result Printers can end with reaches the caller as the Win32 code; a signal is ERROR_CANCELLED */
        static const uint32_t results[]={5,87,1801,1722,3001,1237,0};
        for(unsigned i=0;i<sizeof(results)/sizeof(results[0]);i++){
            CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\q","",0,NULL,0,CONNECT));uint32_t t=r.key;
            CHECK(pcx_take(&x)==1);pcx_launch_value=5000+(int)i;CHECK(pcx_launch(&x)==1);
            pcx_exited(&x,5000+(int)i,(int)((unsigned)pcs_encode(results[i])<<8));CHECK(pcx_report(&x)==1);
            CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,t,"","",0,NULL,0,STATUS) && r.disposition==W32R_PC_FINISHED && r.type==results[i]);
        }
        CHECK(pcs_decode(9)==1223 && pcs_decode(2<<8)==87 && pcs_decode(1<<8)==31 && pcs_decode(0)==0 && pcs_decode(250<<8)==31);
        CHECK(pcs_encode(12345)==pcs_encode(31) && pcs_encode(0)==(int)PCS_BASE);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\k","",0,NULL,0,CONNECT));uint32_t tk=r.key;
        CHECK(pcx_take(&x)==1);pcx_launch_value=5100;CHECK(pcx_launch(&x)==1);pcx_exited(&x,5100,9);CHECK(pcx_report(&x)==1);   /* End Task */
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,tk,"","",0,NULL,0,STATUS) && r.type==1223);
        /* AddPrinterDriver (continuation 21): Printers is started on the driver (directory and name reach the launcher), its exit status is the result */
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"C:\\DRV","HP LaserJet 4",0,NULL,0,DRIVER));uint32_t td=r.key;
        pcx_launch_calls=0;pcx_launch_value=5200;pcx_kind=0;
        CHECK(pcx_take(&x)==1 && pcx_launch(&x)==1 && pcx_launch_calls==1 && pcx_kind==2 && !strcmp(pcx_target,"C:\\DRV") && !strcmp(pcx_name,"HP LaserJet 4") && pcx_state(&x)==PCX_RUNNING);
        pcx_exited(&x,5200,(int)((unsigned)pcs_encode(5)<<8));CHECK(pcx_report(&x)==1);                                  /* an ordinary user: access denied */
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,td,"","",0,NULL,0,STATUS) && r.disposition==W32R_PC_FINISHED && r.type==5);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"C:\\DRV","HP LaserJet 4",0,NULL,0,DRIVER));uint32_t td2=r.key;
        pcx_launch_value=5201;CHECK(pcx_take(&x)==1 && pcx_launch(&x)==1 && pcx_kind==2);pcx_exited(&x,5201,(int)((unsigned)pcs_encode(0)<<8));CHECK(pcx_report(&x)==1);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,td2,"","",0,NULL,0,STATUS) && r.type==0);                                  /* installed */
        /* a deferred start: the pid arrives with the completion; an exit seen before it is not lost */
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\d","",0,NULL,0,CONNECT));uint32_t tdf=r.key;
        CHECK(pcx_take(&x)==1);pcx_launch_value=0;CHECK(pcx_launch(&x)==1 && pcx_state(&x)==PCX_LAUNCHING);
        pcx_exited(&x,6001,(int)((unsigned)pcs_encode(1801)<<8));pcx_started(&x,6001);CHECK(pcx_state(&x)==PCX_FINISHED && pcx_report(&x)==1);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,tdf,"","",0,NULL,0,STATUS) && r.type==1801);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\d2","",0,NULL,0,CONNECT));uint32_t tdf2=r.key;
        CHECK(pcx_take(&x)==1 && pcx_launch(&x)==1);pcx_started(&x,6002);CHECK(pcx_state(&x)==PCX_RUNNING);
        pcx_exited(&x,6002,0);CHECK(pcx_report(&x)==1);CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,tdf2,"","",0,NULL,0,STATUS) && r.type==0);
        /* launch failures: the caller learns why; a busy launcher is retried first */
        static const struct {int e;uint32_t win;} failures[]={{-ENOENT,2},{-ENOMEM,14},{-EACCES,5},{-EIO,31}};
        for(unsigned i=0;i<4;i++){
            CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\f","",0,NULL,0,CONNECT));uint32_t t=r.key;
            CHECK(pcx_take(&x)==1);pcx_launch_value=failures[i].e;CHECK(pcx_launch(&x)==1 && pcx_report(&x)==1);
            CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,t,"","",0,NULL,0,STATUS) && r.type==failures[i].win);
        }
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\b","",0,NULL,0,CONNECT));uint32_t tb=r.key;
        CHECK(pcx_take(&x)==1);pcx_launch_value=-EAGAIN;CHECK(!pcx_launch(&x) && pcx_state(&x)==PCX_TAKEN);
        pcx_launch_value=-EBUSY;CHECK(!pcx_launch(&x));pcx_launch_value=7001;CHECK(pcx_launch(&x)==1 && pcx_state(&x)==PCX_RUNNING);
        pcx_exited(&x,7001,0);CHECK(pcx_report(&x)==1 && (rpc(&s,10,W32R_PRINT_CONNECT,tb,"","",0,NULL,0,STATUS),r.type==0));
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\b2","",0,NULL,0,CONNECT));tb=r.key;
        CHECK(pcx_take(&x)==1);pcx_launch_value=-EAGAIN;
        for(unsigned i=0;i<PCX_LAUNCH_TRIES+2 && pcx_state(&x)!=PCX_FINISHED;i++)pcx_launch(&x);
        CHECK(pcx_state(&x)==PCX_FINISHED && pcx_report(&x)==1 && (rpc(&s,10,W32R_PRINT_CONNECT,tb,"","",0,NULL,0,STATUS),r.type==170));
        /* the caller cancels while Printers is open: it already has ERROR_CANCELLED; the desktop's late DONE is refused and dropped */
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\c","",0,NULL,0,CONNECT));uint32_t tc=r.key;
        CHECK(pcx_take(&x)==1);pcx_launch_value=8001;CHECK(pcx_launch(&x)==1);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,tc,"","",0,NULL,0,CANCEL));
        pcx_exited(&x,8001,0);CHECK(pcx_report(&x)==1 && pcx_state(&x)==PCX_IDLE);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,tc,"","",0,NULL,0,STATUS) && r.type==1223);
        /* continuation 21: a caller that cancels (or exits) closes the Printers window the desktop opened for it. The service tells the desktop (its watch event) and answers POLL. */
        {
            const unsigned POLL=W32R_PC_POLL,TAKE=W32R_PC_TAKE;
            CHECK(pcx_check(&x)==0 && pcx_abandon_tick(&x)==0);                                    /* nothing active */
            CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\w","",0,NULL,0,CONNECT));uint32_t tw=r.key;
            CHECK(pcx_take(&x)==1);pcx_launch_value=8101;CHECK(pcx_launch(&x)==1 && pcx_state(&x)==PCX_RUNNING);
            CHECK(pcx_check(&x)==0 && !x.abandoned);                                                 /* the caller waits: POLL says LAUNCHED */
            CHECK(rpc(&s,10,W32R_PRINT_CONNECT,tw,"","",0,NULL,0,POLL)==5);                           /* POLL is the desktop's: a client is refused */
            CHECK(rpc(&s,desktop,W32R_PRINT_CONNECT,0,"","",0,NULL,0,POLL)==87 && rpc(&s,desktop,W32R_PRINT_CONNECT,tw+1000,"","",0,NULL,0,POLL)==87);   /* unknown token */
            CHECK(rpc(&s,desktop,W32R_PRINT_CONNECT,tw,"x","",0,NULL,0,POLL)==87 && rpc(&s,desktop,W32R_PRINT_CONNECT,tw,"","y",0,NULL,0,POLL)==87);
            pcx_link_down=1;CHECK(pcx_check(&x)==-1 && !x.abandoned);                                /* unreachable: nothing decided */
            unsigned notes=pcx_notifies;
            CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,tw,"","",0,NULL,0,CANCEL) && pcx_notifies==notes+1);   /* the cancel wakes the desktop */
            CHECK(pcx_check(&x)==1 && x.abandoned && pcx_state(&x)==PCX_RUNNING && pcx_check(&x)==1);
            pcx_close_calls=pcx_force_calls=0;
            CHECK(pcx_abandon_tick(&x)==0 && pcx_close_calls==1 && !pcx_force_calls && pcx_close_pid==8101);            /* the user's own Close first */
            for(unsigned i=0;i<PCX_CLOSE_FRAMES;i++)CHECK(!pcx_abandon_tick(&x) && pcx_close_calls==1);                  /* then it is given time */
            for(unsigned t=1;t<PCX_CLOSE_TRIES;t++){CHECK(!pcx_abandon_tick(&x) && pcx_close_calls==t+1 && !pcx_force_calls);for(unsigned i=0;i<PCX_CLOSE_FRAMES;i++)(void)pcx_abandon_tick(&x);}
            CHECK(!pcx_abandon_tick(&x) && pcx_force_calls==1 && pcx_close_calls==PCX_CLOSE_TRIES+1);                    /* a program that did not close is ended */
            pcx_exited(&x,8101,9);CHECK(pcx_state(&x)==PCX_FINISHED && pcx_report(&x)==1 && pcx_state(&x)==PCX_IDLE && !x.abandoned);   /* DONE refused (87): nothing owed */
            CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,tw,"","",0,NULL,0,STATUS) && r.type==1223);
            /* the caller exits while its window is open: the same */
            CHECK(!rpc(&s,30,W32R_PRINT_CONNECT,0,"\\\\srv\\x","",0,NULL,0,CONNECT));uint32_t tx=r.key;
            CHECK(pcx_take(&x)==1);pcx_launch_value=8102;CHECK(pcx_launch(&x)==1);
            CHECK(pcx_check(&x)==0);notes=pcx_notifies;CHECK(!wr_exit(&s,30) && pcx_notifies==notes+1);
            CHECK(pcx_check(&x)==1 && x.abandoned);pcx_close_calls=0;CHECK(!pcx_abandon_tick(&x) && pcx_close_calls==1 && pcx_close_pid==8102);
            pcx_exited(&x,8102,pcs_encode(1223)<<8);CHECK(pcx_report(&x)==1 && !x.abandoned);(void)tx;
            /* the caller collected its cancelled result already: the token is unknown, which means the same */
            CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\y","",0,NULL,0,CONNECT));uint32_t ty=r.key;
            CHECK(pcx_take(&x)==1);pcx_launch_value=8103;CHECK(pcx_launch(&x)==1);
            CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,ty,"","",0,NULL,0,CANCEL) && !rpc(&s,10,W32R_PRINT_CONNECT,ty,"","",0,NULL,0,STATUS) && r.type==1223);
            CHECK(pcx_check(&x)==1 && x.abandoned);pcx_exited(&x,8103,9);CHECK(pcx_report(&x)==1);
            /* taken, not yet started: nothing is launched for a caller that left */
            CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\u","",0,NULL,0,CONNECT));uint32_t tu=r.key;
            CHECK(pcx_take(&x)==1 && pcx_state(&x)==PCX_TAKEN);
            CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,tu,"","",0,NULL,0,CANCEL) && pcx_check(&x)==1);
            pcx_launch_calls=0;CHECK(pcx_launch(&x)==0 && !pcx_launch_calls && pcx_abandon_tick(&x)==1 && pcx_state(&x)==PCX_FINISHED && !pcx_launch_calls);
            CHECK(pcx_report(&x)==1 && pcx_state(&x)==PCX_IDLE && !x.abandoned);
            /* a deferred start: abandoned while it binds its pid, closed as soon as it has one */
            CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\v","",0,NULL,0,CONNECT));uint32_t tv=r.key;
            CHECK(pcx_take(&x)==1);pcx_launch_value=0;CHECK(pcx_launch(&x)==1 && pcx_state(&x)==PCX_LAUNCHING);
            CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,tv,"","",0,NULL,0,CANCEL) && pcx_check(&x)==1);
            pcx_close_calls=0;CHECK(!pcx_abandon_tick(&x) && !pcx_close_calls);                      /* no pid yet */
            pcx_started(&x,8104);CHECK(pcx_state(&x)==PCX_RUNNING && !pcx_abandon_tick(&x) && pcx_close_calls==1 && pcx_close_pid==8104);
            pcx_exited(&x,8104,9);CHECK(pcx_report(&x)==1);
            (void)TAKE;
            for(unsigned pid=10;pid<=30;pid+=10)(void)wr_exit(&s,pid);
        }
        /* the link to the service fails: the result is kept and retried, then given up after the bound */
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\l","",0,NULL,0,CONNECT));uint32_t tl=r.key;
        CHECK(pcx_take(&x)==1);pcx_launch_value=9001;CHECK(pcx_launch(&x)==1);pcx_exited(&x,9001,0);
        pcx_link_down=2;CHECK(pcx_report(&x)==-1 && pcx_state(&x)==PCX_FINISHED && pcx_report(&x)==-1 && pcx_report(&x)==1);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,tl,"","",0,NULL,0,STATUS) && r.type==0);
        CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\m","",0,NULL,0,CONNECT));
        CHECK(pcx_take(&x)==1);pcx_launch_value=9002;CHECK(pcx_launch(&x)==1);pcx_exited(&x,9002,0);
        pcx_link_down=1000;for(unsigned i=0;i+1<PCX_REPORT_TRIES;i++)CHECK(pcx_report(&x)==-1 && pcx_state(&x)==PCX_FINISHED);
        CHECK(pcx_report(&x)==-1 && pcx_state(&x)==PCX_IDLE);pcx_link_down=0;                    /* given up: the service's own exit rules apply */
        /* a service that cannot be reached cannot take: no state change */
        pcx_link_down=1;CHECK(pcx_take(&x)==-1 && pcx_state(&x)==PCX_IDLE);
        /* an executor that is not the desktop is refused by the service */
        pcx_pid=20;CHECK(!rpc(&s,10,W32R_PRINT_CONNECT,0,"\\\\srv\\z","",0,NULL,0,CONNECT));CHECK(pcx_take(&x)==-1);pcx_pid=desktop;
        CHECK(pcx_take(&x)==1);pcx_launch_value=9003;CHECK(pcx_launch(&x)==1);pcx_exited(&x,9003,0);CHECK(pcx_report(&x)==1);
        pcx_destroy(&x);
        for(unsigned pid=10;pid<=30;pid+=10)(void)wr_exit(&s,pid);
        s.compat_writer_pid=0;
        puts("PASS print connection executor: take, launch, exit status and signal, driver refusal, deferred start, launch failures, cancel, link loss");
    }
    s.process_owner=owner_query;s.boot_epoch=17;
    CHECK(!rpc(&s,10,W32R_PROCESS_OWNER,0,"","",0,NULL,0,0)&&r.key==10&&r.type==0x23456789&&r.count==1 && r.disposition==17);
    CHECK(!rpc(&s,10,W32R_PROCESS_OWNER,0,"","",0,NULL,0,20)&&r.key==20&&r.type==0x23456789&&r.count==1 && r.disposition==17);
    CHECK(rpc(&s,10,W32R_PROCESS_OWNER,0,"","",0,NULL,0,30)==1168);
    owner_error=1117;CHECK(rpc(&s,10,W32R_PROCESS_OWNER,0,"","",0,NULL,0,0)==1117);owner_error=0;
    CHECK(rpc(&s,10,W32R_PROCESS_OWNER,0,"","bad",0,NULL,0,0)==87);
    CHECK(rpc(&s,10,W32R_PROCESS_OWNER,1,"","",0,NULL,0,0)==87);
    struct wr_session session={.pid=10};struct w32r_packet p={.version=1,.id=1,.kind=W32R_WRITE,.total=40},q;
    CHECK(!wr_packet(&s,&session,&p,&q)&&q.error==87);p.kind=W32R_BEGIN;p.total=W32R_MAX+1;CHECK(!wr_packet(&s,&session,&p,&q)&&q.error==87);
    p.total=500;p.offset=0;CHECK(!wr_packet(&s,&session,&p,&q)&&!q.error);p.kind=W32R_WRITE;p.offset=231;CHECK(!wr_packet(&s,&session,&p,&q)&&q.error==87);wr_session_close(&session);
    wr_destroy(&s);clear(&d);
}
extern void version_tests(const char *);
extern void lz_tests(const char *);
extern void version16_tests(const char *);
static void compatibility(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);
    const char *path="Software\\CiukiOS\\Win32\\AppCompat";
    CHECK(rpc(&s,10,W32R_CREATE,W32R_HKLM,path,"",0,NULL,0,0)==5);
    s.compat_writer_pid=99;
    CHECK(!rpc(&s,99,W32R_CREATE,W32R_HKLM,path,"",0,NULL,0,0));uint32_t h=r.key;
    const char database[]="[fixture.exe]\nfile-size=12\nshims=heap-zero@1\n";
    CHECK(!rpc(&s,99,W32R_SET,h,"","Database",3,database,sizeof(database)-1,0));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,path,"",0,NULL,0,0));uint32_t untrusted=r.key;
    CHECK(rpc(&s,10,W32R_SET,untrusted,"","Database",3,"private",7,0)==5);
    CHECK(rpc(&s,10,W32R_DELETE_VALUE,untrusted,"","Database",0,NULL,0,0)==5);
    CHECK(rpc(&s,10,W32R_DELETE_KEY,W32R_HKLM,"Software\\CiukiOS","",0,NULL,0,0)==5);
    CHECK(!rpc(&s,10,W32R_COMPAT,0,"","",0,NULL,0,0)&&r.type==3&&r.data_bytes==sizeof(database)-1&&!memcmp(result+40,database,sizeof(database)-1));
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    CHECK(!rpc(&s,10,W32R_COMPAT,0,"","",0,NULL,0,0)&&r.data_bytes==sizeof(database)-1);
    wr_destroy(&s);clear(&d);puts("PASS AppCompat desktop-only writer, protected ancestor deletion, read-only startup snapshot and persistence");
}
/* f5-20A ADVAPI32 entry points for the reused Wine DLLs, over the same
 * production server. Kernel32/ntdll imports of the facade are modelled. */
static unsigned forgotten,stub_diagnostics,refusals;
void w32_registry_forget(uint32_t key){(void)key;forgotten++;}
uint32_t w32_shim_stub(volatile uint32_t *once,const char *dll,const char *name,uint32_t convention)
{(void)dll;(void)name;if(!*once){*once=1;stub_diagnostics++;}last_error=convention==5?5:120;return convention==3?120:convention==4?UINT32_MAX:convention==1?0x80004001u:0;}
void w32_report_refusal(uint32_t kind,const char *dll,uint32_t error){CHECK(kind==2&&!strcmp(dll,"advapi32.dll")&&error==5);refusals++;}
/* fx-safedisc round 4: ntdll's shim set of this process, secdrv@1 or none (registry_shims_fixture.c). */
void registry_test_secdrv(int on);
void *w32r_alloc(uint32_t n){return malloc(n?n:1);}
void w32r_free(void *p){free(p);}
/* sec-user-05: identity.c boundaries are in registry_identity_fixture.c. */
static uint32_t expand_ansi(const char *s,char *out,uint32_t cap)
{char t[512];const char *w=strstr(s,"%WINDIR%");if(w)snprintf(t,sizeof(t),"%.*sC:\\WINDOWS%s",(int)(w-s),s,w+8);else snprintf(t,sizeof(t),"%s",s);
 uint32_t n=(uint32_t)strlen(t)+1;if(out&&cap>=n)memcpy(out,t,n);return n;}
uint32_t ExpandEnvironmentStringsA(const char *s,char *out,uint32_t cap){return expand_ansi(s,out,cap);}
uint32_t ExpandEnvironmentStringsW(const WCHAR *s,WCHAR *out,uint32_t cap)
{char a[512],b[512];unsigned i=0;for(;s[i];i++)a[i]=(char)s[i];a[i]=0;uint32_t n=expand_ansi(a,b,sizeof(b));if(out&&cap>=n)for(i=0;i<n;i++)out[i]=(uint8_t)b[i];return n;}
static char loaded_path[300];static unsigned frees;
/* RT_STRING block 2 (ids 16..31): id 21 = "Recycle", id 16 = "" . */
static uint8_t strings_block[64];
void *LoadLibraryExA(const char *p,void *f,uint32_t flags){CHECK(!f&&flags==2);snprintf(loaded_path,sizeof(loaded_path),"%s",p);return strstr(p,"missing")?NULL:(void *)0x1000;}
int FreeLibrary(void *h){CHECK(h==(void *)0x1000);frees++;return 1;}
int GetComputerNameA(char *out,uint32_t *n){CHECK(out&&n&&*n>=8);strcpy(out,"CIUKIOS");*n=7;return 1;}
void *FindResourceA(void *h,const char *name,const char *type){CHECK(h==(void *)0x1000&&(uintptr_t)type==6);return (uintptr_t)name==2?strings_block:NULL;}
void *LoadResource(void *h,void *r){(void)h;return r;}
uint32_t SizeofResource(void *h,void *r){(void)h;(void)r;return sizeof(strings_block);}
DECL(LONG,RegCreateKeyExW,(uint32_t,const WCHAR *,uint32_t,WCHAR *,uint32_t,uint32_t,void *,uint32_t *,uint32_t *));
DECL(LONG,RegGetValueW,(uint32_t,const WCHAR *,const WCHAR *,uint32_t,uint32_t *,void *,uint32_t *));
DECL(LONG,RegGetValueA,(uint32_t,const char *,const char *,uint32_t,uint32_t *,void *,uint32_t *));
DECL(LONG,RegDeleteTreeW,(uint32_t,const WCHAR *));DECL(LONG,RegDeleteTreeA,(uint32_t,const char *));
DECL(LONG,RegDeleteKeyExW,(uint32_t,const WCHAR *,uint32_t,uint32_t));
DECL(LONG,RegLoadMUIStringW,(uint32_t,const WCHAR *,WCHAR *,uint32_t,uint32_t *,uint32_t,const WCHAR *));
DECL(LONG,RegLoadMUIStringA,(uint32_t,const char *,char *,uint32_t,uint32_t *,uint32_t,const char *));
DECL(LONG,RegEnumKeyExW,(uint32_t,uint32_t,WCHAR *,uint32_t *,void *,WCHAR *,uint32_t *,void *));
DECL(LONG,RegCreateKeyW,(uint32_t,const WCHAR *,uint32_t *));DECL(LONG,RegEnumKeyW,(uint32_t,uint32_t,WCHAR *,uint32_t));
DECL(LONG,RegSetValueW,(uint32_t,const WCHAR *,uint32_t,const WCHAR *,uint32_t));DECL(LONG,RegQueryValueW,(uint32_t,const WCHAR *,WCHAR *,int32_t *));
DECL(LONG,RegQueryInfoKeyW,(uint32_t,WCHAR *,uint32_t *,void *,uint32_t *,uint32_t *,uint32_t *,uint32_t *,uint32_t *,uint32_t *,uint32_t *,void *));
DECL(LONG,RegEnumValueW,(uint32_t,uint32_t,WCHAR *,uint32_t *,void *,uint32_t *,uint8_t *,uint32_t *));DECL(LONG,RegDeleteValueW,(uint32_t,const WCHAR *));
DECL(int,GetUserNameW,(WCHAR *,uint32_t *));
DECL(int,InitializeAcl,(void *,uint32_t,uint32_t));DECL(uint32_t,GetLengthSid,(const void *));
DECL(int,AddAccessAllowedAce,(void *,uint32_t,uint32_t,const void *));DECL(int,AddAccessAllowedAceEx,(void *,uint32_t,uint32_t,uint32_t,const void *));
DECL(int,AddAccessDeniedAce,(void *,uint32_t,uint32_t,const void *));DECL(int,AddAccessDeniedAceEx,(void *,uint32_t,uint32_t,uint32_t,const void *));
DECL(int,InitializeSecurityDescriptor,(void *,uint32_t));DECL(int,SetSecurityDescriptorDacl,(void *,int,void *,int));
DECL(int,SetSecurityDescriptorOwner,(void *,void *,int));DECL(int,GetCurrentHwProfileA,(void *));DECL(uint8_t,SystemFunction036,(void *,uint32_t));
DECL(void *,OpenSCManagerW,(const WCHAR *,const WCHAR *,uint32_t));DECL(void *,OpenServiceW,(void *,const WCHAR *,uint32_t));
DECL(void *,CreateServiceW,(void *,const WCHAR *,const WCHAR *,uint32_t,uint32_t,uint32_t,uint32_t,const WCHAR *,const WCHAR *,uint32_t *,const WCHAR *,const WCHAR *,const WCHAR *));
DECL(int,ChangeServiceConfigW,(void *,uint32_t,uint32_t,uint32_t,const WCHAR *,const WCHAR *,uint32_t *,const WCHAR *,const WCHAR *,const WCHAR *,const WCHAR *));
DECL(int,ChangeServiceConfig2W,(void *,uint32_t,void *));DECL(int,QueryServiceConfigW,(void *,void *,uint32_t,uint32_t *));
DECL(int,QueryServiceStatusEx,(void *,uint32_t,void *,uint32_t,uint32_t *));DECL(int,StartServiceW,(void *,uint32_t,const WCHAR **));
DECL(int,QueryServiceStatus,(void *,void *));DECL(int,StartServiceA,(void *,uint32_t,const char **));
DECL(void *,OpenSCManagerA,(const char *,const char *,uint32_t));DECL(void *,OpenServiceA,(void *,const char *,uint32_t));
DECL(void *,CreateServiceA,(void *,const char *,const char *,uint32_t,uint32_t,uint32_t,uint32_t,const char *,const char *,uint32_t *,const char *,const char *,const char *));
DECL(int,ControlService,(void *,uint32_t,void *));DECL(int,DeleteService,(void *));DECL(int,CloseServiceHandle,(void *));
DECL(int,ConvertSidToStringSidW,(const void *,WCHAR **));
void *LocalAlloc(uint32_t flags,uint32_t bytes){(void)flags;return malloc(bytes);} /* sidstring.c in the host model */
DECL(int,CreateProcessAsUserW,(void *,const WCHAR *,WCHAR *,void *,void *,int,uint32_t,void *,const WCHAR *,void *,void *));
DECL(int,GetFileSecurityW,(const WCHAR *,uint32_t,void *,uint32_t,uint32_t *));DECL(int,GetFileSecurityA,(const char *,uint32_t,void *,uint32_t,uint32_t *));
DECL(int,SetFileSecurityW,(const WCHAR *,uint32_t,void *));DECL(int,LookupPrivilegeValueW,(const WCHAR *,const WCHAR *,void *));
DECL(uint32_t,CommandLineFromMsiDescriptor,(const WCHAR *,WCHAR *,uint32_t *));
DECL(int,EqualSid,(const void *,const void *));DECL(void *,FreeSid,(void *));DECL(LONG,RegConnectRegistryA,(const char *,uint32_t,uint32_t *));DECL(LONG,RegConnectRegistryW,(const WCHAR *,uint32_t,uint32_t *));
static const WCHAR *L16(const char *a){static WCHAR b[8][128];static unsigned n;WCHAR *w=b[n++%8];unsigned i=0;for(;a[i];i++)w[i]=(uint8_t)a[i];w[i]=0;return w;}
static int weq(const WCHAR *w,const char *a){for(;*a;a++,w++)if(*w!=(uint8_t)*a)return 0;return !*w;}
static void upper_registry(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);uint32_t k=0,disp=0;
    CHECK(!RegCreateKeyExW(W32R_HKLM,L16("Software\\Upper"),0,NULL,0,0x02000100u,NULL,&k,&disp)&&disp==1);
    CHECK(!RegSetValueExA(k,"Name",0,1,(const uint8_t *)"value",6));
    CHECK(!RegSetValueExA(k,"Path",0,2,(const uint8_t *)"%WINDIR%\\x",11));
    uint32_t five=5;CHECK(!RegSetValueExA(k,"Num",0,4,(const uint8_t *)&five,4));
    CHECK(!RegSetValueExA(k,"Bin",0,3,(const uint8_t *)"abcd",4));CHECK(!RegSetValueExA(k,"Odd",0,3,(const uint8_t *)"abc",3));
    WCHAR raw[3]={'r','a','w'};CHECK(!RegSetValueExW(k,L16("Raw"),0,1,(const uint8_t *)raw,6));
    WCHAR buffer[64];uint32_t type=0,size=sizeof(buffer);
    CHECK(!RegGetValueW(k,NULL,L16("Name"),2,&type,buffer,&size)&&type==1&&size==12&&weq(buffer,"value"));
    size=0;CHECK(!RegGetValueW(k,NULL,L16("Name"),2,&type,NULL,&size)&&size==12);
    size=4;CHECK(RegGetValueW(k,NULL,L16("Name"),2,&type,buffer,&size)==234&&size==12);
    size=sizeof(buffer);memset(buffer,0x5a,sizeof(buffer));
    CHECK(RegGetValueW(k,NULL,L16("Name"),0x20000010u,&type,buffer,&size)==1630&&buffer[0]==0&&buffer[63]==0);
    size=sizeof(buffer);CHECK(!RegGetValueW(k,NULL,L16("Path"),2,&type,buffer,&size)&&type==1&&weq(buffer,"C:\\WINDOWS\\x")&&size==26);
    size=sizeof(buffer);CHECK(!RegGetValueW(k,NULL,L16("Path"),0x10000004u,&type,buffer,&size)&&type==2&&weq(buffer,"%WINDIR%\\x"));
    CHECK(RegGetValueW(k,NULL,L16("Path"),4,&type,buffer,&size)==87);
    size=sizeof(buffer);CHECK(!RegGetValueW(k,NULL,L16("Bin"),0x18,&type,buffer,&size)&&type==3&&size==4);
    size=sizeof(buffer);CHECK(RegGetValueW(k,NULL,L16("Odd"),0x18,&type,buffer,&size)==1629);
    size=sizeof(buffer);uint32_t number=0;size=4;CHECK(!RegGetValueW(k,NULL,L16("Num"),0xffff,&type,&number,&size)&&type==4&&number==5);
    size=sizeof(buffer);CHECK(!RegGetValueW(W32R_HKLM,L16("Software\\Upper"),L16("Name"),0xffff,&type,buffer,&size)&&weq(buffer,"value"));
    size=sizeof(buffer);CHECK(RegGetValueW(k,NULL,L16("Missing"),0xffff,&type,buffer,&size)==2);
    CHECK(RegGetValueW(W32R_HKLM,L16("Software\\None"),L16("x"),0xffff,&type,NULL,&size)==2);
    CHECK(RegGetValueW(k,NULL,L16("Name"),0,&type,NULL,&size)==87&&RegGetValueW(k,NULL,L16("Name"),2,&type,buffer,NULL)==87);
    size=sizeof(buffer);CHECK(!RegGetValueW(k,NULL,L16("Raw"),2,&type,buffer,&size)&&size==8&&weq(buffer,"raw"));
    char ansi[32];size=sizeof(ansi);CHECK(!RegGetValueA(k,NULL,"Name",2,&type,ansi,&size)&&size==6&&!strcmp(ansi,"value"));
    size=sizeof(ansi);CHECK(!RegGetValueA(W32R_HKLM,"Software\\Upper","Path",2,&type,ansi,&size)&&!strcmp(ansi,"C:\\WINDOWS\\x")&&size==13);
    /* Installer numeric metadata shares this hive. ANSI/Unicode queries keep
     * raw bytes; ANY must include types without a dedicated RRF_RT_* bit. */
    /* fx-ndis round 15: REG_LINK (6) is stored as raw data as Windows
     * stores it in a key not created with REG_OPTION_CREATE_LINK. */
    const uint32_t numeric_types[]={5,11,6,8,9,10,99,65535};
    const uint8_t numeric_bytes[]={0xff,0xee,0xdd,0xcc,0xbb,0xaa,0x99,0x88};
    for(unsigned i=0;i<sizeof(numeric_types)/sizeof(numeric_types[0]);i++) {
        uint32_t numeric=numeric_types[i],bytes=numeric==5?4:numeric==11?8:numeric==9?0:3;
        CHECK(!RegSetValueExA(k,"Numeric",0,numeric,numeric_bytes,bytes));
        size=sizeof(buffer);CHECK(!RegQueryValueExW(k,L16("Numeric"),NULL,&type,(uint8_t *)buffer,&size));
        CHECK(type==numeric&&size==bytes&&!memcmp(buffer,numeric_bytes,bytes));
        size=sizeof(ansi);CHECK(!RegQueryValueExA(k,"Numeric",NULL,&type,(uint8_t *)ansi,&size));
        CHECK(type==numeric&&size==bytes&&!memcmp(ansi,numeric_bytes,bytes));
        size=sizeof(buffer);CHECK(!RegGetValueW(k,NULL,L16("Numeric"),0xffff,&type,buffer,&size));
        CHECK(type==numeric&&size==bytes&&!memcmp(buffer,numeric_bytes,bytes));
        size=sizeof(ansi);CHECK(!RegGetValueA(k,NULL,"Numeric",0xffff,&type,ansi,&size));
        CHECK(type==numeric&&size==bytes&&!memcmp(ansi,numeric_bytes,bytes));
        memset(buffer,0x5a,sizeof(buffer));type=0xdeadbeef;size=sizeof(buffer);
        CHECK(RegGetValueW(k,NULL,L16("Numeric"),2,&type,buffer,&size)==1630&&type==0xdeadbeef&&buffer[0]==0x5a5a);
        if(numeric==11) {
            size=8;CHECK(!RegGetValueW(k,NULL,L16("Numeric"),0x40,&type,buffer,&size)&&type==11&&size==8);
            size=7;memset(buffer,0x5a,sizeof(buffer));CHECK(RegGetValueW(k,NULL,L16("Numeric"),0x48,&type,buffer,&size)==234&&size==8&&buffer[0]==0x5a5a);
        }
    }
    CHECK(RegSetValueExA(k,"Numeric",0,5,numeric_bytes,3)==87);
    CHECK(RegSetValueExW(k,L16("Numeric"),0,11,numeric_bytes,7)==87);
    CHECK(!RegDeleteValueW(k,L16("Numeric")));
    /* Trees. */
    uint32_t t=0;CHECK(!RegCreateKeyExA(k,"Tree\\A\\B",0,NULL,0,0xf003f,NULL,&t,NULL));CHECK(!RegSetValueExA(t,"v",0,1,(const uint8_t *)"x",2));CHECK(!RegCloseKey(t));
    CHECK(!RegCreateKeyExA(k,"Tree\\C",0,NULL,0,0xf003f,NULL,&t,NULL));CHECK(!RegCloseKey(t));
    CHECK(!RegDeleteTreeW(k,L16("Tree"))&&RegOpenKeyExA(k,"Tree",0,1,&t)==2);
    CHECK(!RegCreateKeyExA(k,"Keep\\Sub",0,NULL,0,0xf003f,NULL,&t,NULL));CHECK(!RegCloseKey(t));
    CHECK(!RegOpenKeyExA(k,"Keep",0,0xf003f,&t));CHECK(!RegSetValueExA(t,"a",0,1,(const uint8_t *)"1",2));CHECK(!RegSetValueExA(t,"b",0,1,(const uint8_t *)"2",2));
    CHECK(!RegDeleteTreeW(t,NULL));uint32_t subkeys=9,values=9;
    CHECK(!RegQueryInfoKeyA(t,NULL,NULL,NULL,&subkeys,NULL,NULL,&values,NULL,NULL,NULL,NULL)&&!subkeys&&!values);CHECK(!RegCloseKey(t));
    CHECK(!RegOpenKeyExA(k,"Keep",0,1,&t));CHECK(!RegCloseKey(t));
    CHECK(!RegDeleteTreeA(k,"Keep")&&RegOpenKeyExA(k,"Keep",0,1,&t)==2);
    CHECK(RegDeleteTreeA(k,"Absent")==2);
    CHECK(!RegCreateKeyExA(k,"Ex",0,NULL,0,0xf003f,NULL,&t,NULL));CHECK(!RegCloseKey(t));
    CHECK(RegDeleteKeyExW(k,L16("Ex"),0x100,1)==87&&!RegDeleteKeyExW(k,L16("Ex"),0x100,0)&&RegDeleteKeyExW(k,L16("Ex"),0,0)==2);
    /* MUI strings. */
    memset(strings_block,0,sizeof(strings_block));
    unsigned at=0;for(unsigned id=16;id<=21;id++){if(id==21){strings_block[at]=7;const char *r="Recycle";for(unsigned c=0;c<7;c++)strings_block[at+2+c*2]=(uint8_t)r[c];at+=16;}else at+=2;}
    CHECK(!RegSetValueExA(k,"Mui",0,1,(const uint8_t *)"@shell32.dll,-21",17));
    CHECK(!RegSetValueExA(k,"MuiEnv",0,1,(const uint8_t *)"@%WINDIR%\\x.dll,-21",20));
    CHECK(!RegSetValueExA(k,"Plain",0,1,(const uint8_t *)"Plain text",11));
    CHECK(!RegSetValueExA(k,"Empty",0,1,(const uint8_t *)"@shell32.dll,-16",17));
    CHECK(!RegSetValueExA(k,"Bad",0,1,(const uint8_t *)"@shell32.dll,21",16));
    CHECK(!RegSetValueExA(k,"Gone",0,1,(const uint8_t *)"@missing.dll,-21",17));
    uint32_t copied=0;frees=0;
    CHECK(!RegLoadMUIStringW(k,L16("Mui"),buffer,sizeof(buffer),&copied,0,L16("C:\\WINDOWS\\SYSTEM"))&&weq(buffer,"Recycle")&&copied==16);
    CHECK(!strcmp(loaded_path,"C:\\WINDOWS\\SYSTEM\\shell32.dll")&&frees==1);
    CHECK(!RegLoadMUIStringW(k,L16("MuiEnv"),buffer,sizeof(buffer),NULL,0,NULL)&&!strcmp(loaded_path,"C:\\WINDOWS\\x.dll"));
    CHECK(!RegLoadMUIStringW(k,L16("Plain"),buffer,sizeof(buffer),&copied,0,NULL)&&weq(buffer,"Plain text")&&copied==22);
    CHECK(RegLoadMUIStringW(k,L16("Plain"),buffer,8,&copied,0,NULL)==234&&copied==22);
    CHECK(!RegLoadMUIStringW(k,L16("Plain"),buffer,8,NULL,1,NULL)&&weq(buffer,"Pla"));
    CHECK(RegLoadMUIStringW(k,L16("Plain"),buffer,8,&copied,1,NULL)==87&&RegLoadMUIStringW(k,L16("Plain"),buffer,7,NULL,0,NULL)==87);
    CHECK(RegLoadMUIStringW(k,L16("Plain"),buffer,8,NULL,2,NULL)==87);
    CHECK(RegLoadMUIStringW(k,L16("Empty"),buffer,sizeof(buffer),NULL,0,NULL)==1814);
    CHECK(RegLoadMUIStringW(k,L16("Bad"),buffer,sizeof(buffer),NULL,0,NULL)==13);
    CHECK(RegLoadMUIStringW(k,L16("Gone"),buffer,sizeof(buffer),NULL,0,NULL)==2);
    CHECK(RegLoadMUIStringW(k,L16("Num"),buffer,sizeof(buffer),NULL,0,NULL)==13);
    CHECK(RegLoadMUIStringW(k,L16("Nothing"),buffer,sizeof(buffer),NULL,0,NULL)==2);
    CHECK(RegLoadMUIStringA(k,"Mui",ansi,sizeof(ansi),NULL,0,NULL)==120);
    /* The f5-07A Unicode registry entry points the reused DLLs bind. */
    uint32_t w=0;CHECK(!RegCreateKeyW(k,L16("Wide\\One"),&w));CHECK(!RegCloseKey(w));
    CHECK(!RegOpenKeyW(k,L16("Wide"),&w));WCHAR name[32];
    CHECK(!RegEnumKeyW(w,0,name,32)&&weq(name,"One")&&RegEnumKeyW(w,1,name,32)==259);
    uint32_t count=32;CHECK(!RegEnumKeyExW(w,0,name,&count,NULL,NULL,NULL,NULL)&&count==3);
    CHECK(!RegSetValueW(w,L16("One"),1,L16("text\xe9"),0));int32_t legacy=sizeof(buffer);
    CHECK(!RegQueryValueW(w,L16("One"),buffer,&legacy)&&weq(buffer,"text\xe9")&&legacy==12);
    CHECK(RegSetValueW(w,NULL,4,L16("x"),0)==87);
    CHECK(!RegSetValueExW(w,L16("v"),0,1,(const uint8_t *)L16("1"),4));
    uint32_t subs=0,vals=0;CHECK(!RegQueryInfoKeyW(w,NULL,NULL,NULL,&subs,NULL,NULL,&vals,NULL,NULL,NULL,NULL)&&subs==1&&vals==1);
    count=32;uint32_t vtype=0;CHECK(!RegEnumValueW(w,0,name,&count,NULL,&vtype,NULL,NULL)&&weq(name,"v")&&vtype==1);
    CHECK(!RegDeleteValueW(w,L16("v"))&&RegDeleteValueW(w,L16("v"))==2);CHECK(!RegCloseKey(w));
    /* RegConnectRegistry: a local name opens the predefined root, which is
     * that root's own handle (RegOpenKey(hKey, NULL), as w32srv answers an
     * empty-path OPEN of a root); remote names fail. */
    uint32_t remote=0,probe=0;CHECK(!RegConnectRegistryA(NULL,W32R_HKLM,&remote)&&remote==W32R_HKLM);
    CHECK(!RegOpenKeyExA(remote,"Software\\Upper",0,1,&probe));CHECK(!RegCloseKey(probe));CHECK(!RegCloseKey(remote));
    CHECK(!RegConnectRegistryA("",W32R_HKU,&remote)&&remote==W32R_HKU);CHECK(!RegCloseKey(remote));
    CHECK(!RegConnectRegistryA("\\\\ciukios",W32R_HKLM,&remote));CHECK(!RegCloseKey(remote));
    CHECK(!RegConnectRegistryW(L16("CIUKIOS"),W32R_HKLM,&remote));CHECK(!RegCloseKey(remote));
    remote=7;CHECK(RegConnectRegistryA("\\\\SERVER",W32R_HKLM,&remote)==53&&remote==0);
    CHECK(RegConnectRegistryW(L16("CIUKIOS2"),W32R_HKLM,&remote)==53&&RegConnectRegistryA("CIUKIO",W32R_HKLM,&remote)==53);
    CHECK(RegConnectRegistryA(NULL,W32R_HKLM,NULL)==87);
    strcpy(s.user_name,"Ciuki");
    WCHAR user[16];uint32_t user_size=16;CHECK(GetUserNameW(user,&user_size)&&user_size==6);user_size=1;
    CHECK(!GetUserNameW(user,&user_size)&&user_size==6&&last_error==122);
    forgotten=0;CHECK(!RegCloseKey(k)&&forgotten==1);CHECK(RegCloseKey(k)==6&&forgotten==1);
    wr_destroy(&s);clear(&d);
    puts("PASS f5-20A registry access normalization RegGetValue trees RegDeleteKeyEx MUI strings close notification RegConnectRegistry");
}
static void upper_security(void)
{
    uint8_t sid[16]={1,2,0,0,0,0,0,5,32,0,0,0,32,2,0,0},bad_sid[8]={2,0};
    CHECK(GetLengthSid(sid)==16&&!GetLengthSid(NULL));
    /* fx-is5boot: EqualSid compares valid SIDs and clears the error; FreeSid
     * frees only a process-heap block (identity.c, sec-user-05). */
    uint8_t same[16],other[16];memcpy(same,sid,16);memcpy(other,sid,16);other[15]=1;
    last_error=77;CHECK(EqualSid(sid,same)&&last_error==0);CHECK(!EqualSid(sid,other)&&last_error==0);
    CHECK(!EqualSid(sid,bad_sid)&&last_error==1337);CHECK(!EqualSid(NULL,sid)&&last_error==1337);
    CHECK(!FreeSid(NULL));CHECK(FreeSid(sid)==sid&&last_error==87);
    uint8_t acl[64];last_error=0;
    CHECK(!InitializeAcl(acl,4,2)&&last_error==122);CHECK(!InitializeAcl(acl,64,3)&&last_error==87);CHECK(!InitializeAcl(acl,0x10000,2)&&last_error==87);
    CHECK(InitializeAcl(acl,63,2)&&acl[0]==2&&w32_u16(acl+2)==60&&!w32_u16(acl+4));
    CHECK(AddAccessAllowedAce(acl,2,0x1f01ff,sid)&&w32_u16(acl+4)==1&&acl[8]==0&&w32_u16(acl+10)==24&&w32_u32(acl+12)==0x1f01ff&&!memcmp(acl+16,sid,16));
    CHECK(AddAccessDeniedAceEx(acl,4,3,1,sid)&&w32_u16(acl+4)==2&&acl[32]==1&&acl[33]==3&&acl[0]==4);
    CHECK(!AddAccessAllowedAce(acl,2,1,sid)&&last_error==1344);
    CHECK(InitializeAcl(acl,64,2)&&!AddAccessAllowedAceEx(acl,2,0x20,1,sid)&&last_error==87);
    CHECK(!AddAccessDeniedAce(acl,2,1,bad_sid)&&last_error==1337);CHECK(!AddAccessDeniedAce(acl,9,1,sid)&&last_error==1336);
    uint8_t broken[8]={7};CHECK(!AddAccessAllowedAce(broken,2,1,sid)&&last_error==1336);
    CHECK(AddAccessDeniedAce(acl,2,1,sid)&&acl[8]==1);
    uint8_t sd[64];memset(sd,0xa5,sizeof(sd));
    CHECK(!InitializeSecurityDescriptor(sd,2)&&last_error==1305&&sd[0]==0xa5);
    CHECK(InitializeSecurityDescriptor(sd,1)&&sd[0]==1&&!w32_u16(sd+2));
    CHECK(SetSecurityDescriptorDacl(sd,1,acl,1)&&w32_u16(sd+2)==0xc);
    CHECK(SetSecurityDescriptorDacl(sd,0,acl,1)&&w32_u16(sd+2)==0);
    CHECK(SetSecurityDescriptorOwner(sd,sid,1)&&w32_u16(sd+2)==1);
    sd[3]=0x80;CHECK(!SetSecurityDescriptorDacl(sd,1,acl,0)&&last_error==1338);
    sd[0]=2;CHECK(!SetSecurityDescriptorOwner(sd,sid,0)&&last_error==1305);CHECK(!SetSecurityDescriptorDacl(NULL,1,acl,0)&&last_error==87);
    uint8_t profile[124];memset(profile,0xa5,sizeof(profile));
    CHECK(GetCurrentHwProfileA(profile)&&w32_u32(profile)==6&&profile[4]=='{'&&strlen((char *)profile+4)==38&&!strcmp((char *)profile+43,"Original Configuration"));
    CHECK(!GetCurrentHwProfileA(NULL)&&last_error==87);
    uint8_t a[37]={0},b[37]={0};CHECK(SystemFunction036(a,37)&&SystemFunction036(b,37)&&memcmp(a,b,37));
    unsigned nonzero=0;for(unsigned i=0;i<37;i++)nonzero+=a[i]!=0;CHECK(nonzero>20);
    CHECK(SystemFunction036(NULL,0)&&!SystemFunction036(NULL,1));
    /* fx-gap61 w32r4: RtlGenRandom comes from the kernel entropy service, in
     * chunks of at most 256 bytes written straight into the caller's buffer;
     * a seeding pool is waited for, a failing service is FALSE with NTE_FAIL. */
    {static uint8_t big[600];entropy_calls=0;entropy_max=0;
     CHECK(SystemFunction036(big,600)&&entropy_calls==3&&entropy_max==256&&entropy_last==(uintptr_t)(big+512));
     entropy_calls=0;entropy_unseeded=3;pauses=0;CHECK(SystemFunction036(a,37)&&entropy_calls==4&&pauses==3);
     entropy_unseeded=100000;last_error=0;CHECK(!SystemFunction036(a,37)&&last_error==0x80090020u);entropy_unseeded=0;
     entropy_broken=1;last_error=0;CHECK(!SystemFunction036(a,1)&&last_error==0x80090020u);entropy_broken=0;
     last_error=0;CHECK(!SystemFunction036(NULL,1)&&last_error==0x80090020u);
     puts("PASS w32r4 SystemFunction036 from the kernel entropy service (call 91)");}
    stub_diagnostics=0;refusals=0;WCHAR *text=(WCHAR *)1;uint32_t length=5,needed=7;
    CHECK(!OpenSCManagerW(NULL,NULL,1)&&last_error==120);CHECK(!OpenServiceW((void *)1,L16("x"),1)&&last_error==120);
    CHECK(!CreateServiceW((void *)1,L16("x"),NULL,1,0x10,3,1,L16("x.exe"),NULL,NULL,NULL,NULL,NULL)&&last_error==120&&!refusals);
    CHECK(!CreateServiceW((void *)1,L16("x"),NULL,1,1,3,1,L16("x.sys"),NULL,NULL,NULL,NULL,NULL)&&last_error==5&&refusals==1);
    CHECK(!ChangeServiceConfigW((void *)1,0,0,0,NULL,NULL,NULL,NULL,NULL,NULL,NULL)&&last_error==120);
    CHECK(!ChangeServiceConfig2W((void *)1,1,NULL)&&!QueryServiceConfigW((void *)1,NULL,0,&needed)&&needed==7);
    CHECK(!QueryServiceStatusEx((void *)1,0,NULL,0,&needed)&&!StartServiceW((void *)1,0,NULL)&&last_error==120);
    /* q3exec: the ANSI service entry points vise32ex.dll imports fail as on Windows 98. */
    uint8_t service_status[28];memset(service_status,0x5a,sizeof(service_status));last_error=0;
    CHECK(!QueryServiceStatus((void *)1,service_status)&&last_error==120&&service_status[0]==0x5a);
    last_error=0;CHECK(!StartServiceA((void *)1,0,NULL)&&last_error==120);
    /* fx-safedisc round 4: OpenSCManagerA, OpenServiceA, CreateServiceA (driver refusal), ControlService,
     * DeleteService and CloseServiceHandle are Windows 98 failures too without secdrv@1. */
    refusals=0;
    CHECK(!OpenSCManagerA(NULL,NULL,0xf003f)&&last_error==120);CHECK(!OpenServiceA((void *)1,"Secdrv",0xf01ff)&&last_error==120);
    CHECK(!CreateServiceA((void *)1,"Secdrv",NULL,0xf01ff,1,3,1,"secdrv.sys",NULL,NULL,NULL,NULL,NULL)&&last_error==5&&refusals==1);
    CHECK(!CreateServiceA((void *)1,"x",NULL,1,0x10,3,1,"x.exe",NULL,NULL,NULL,NULL,NULL)&&last_error==120&&refusals==1);
    CHECK(!ControlService((void *)1,4,service_status)&&last_error==120&&service_status[0]==0x5a);
    last_error=0;CHECK(!DeleteService((void *)1)&&last_error==120);last_error=0;CHECK(!CloseServiceHandle((void *)1)&&last_error==120);
    CHECK(!OpenSCManagerW(NULL,NULL,0xf003f)&&last_error==120);
    /* With secdrv@1 (a SafeDisc 2 title answered as Windows XP): one preinstalled, running Secdrv kernel driver. */
    registry_test_secdrv(1);
    {
        void *m=OpenSCManagerA(NULL,NULL,0xf003f),*mw=OpenSCManagerW(NULL,NULL,1);
        CHECK(m&&m==mw&&!last_error);
        void *s=OpenServiceA(m,"Secdrv",0xf01ff),*sw=OpenServiceW(m,L16("SECDRV"),0x14);
        CHECK(s&&s==sw&&OpenServiceA(m,"secdrv",4)==s);
        CHECK(!OpenServiceA(m,"Cdrom",4)&&last_error==1060);CHECK(!OpenServiceW(m,L16("Secdrv2"),4)&&last_error==1060);
        CHECK(!OpenServiceA(m,"Secdr",4)&&last_error==1060);CHECK(!OpenServiceA(m,NULL,4)&&last_error==87);
        CHECK(!OpenServiceA((void *)1,"Secdrv",4)&&last_error==6);CHECK(!OpenServiceA(s,"Secdrv",4)&&last_error==6);
        uint32_t st[9];memset(st,0x5a,sizeof(st));
        CHECK(QueryServiceStatus(s,st)&&st[0]==1&&st[1]==4&&st[2]==1&&!st[3]&&!st[4]&&!st[5]&&!st[6]&&st[7]==0x5a5a5a5au);
        CHECK(!QueryServiceStatus(m,st)&&last_error==6);CHECK(!QueryServiceStatus(s,NULL)&&last_error==87);
        uint32_t status_needed=0;memset(st,0x5a,sizeof(st));
        CHECK(QueryServiceStatusEx(s,0,st,36,&status_needed)&&status_needed==36&&st[1]==4&&!st[7]&&!st[8]);
        CHECK(!QueryServiceStatusEx(s,0,st,35,&status_needed)&&last_error==122&&status_needed==36);
        CHECK(!QueryServiceStatusEx(s,1,st,36,&status_needed)&&last_error==124);
        CHECK(!StartServiceA(s,0,NULL)&&last_error==1056);CHECK(!StartServiceW(s,0,NULL)&&last_error==1056);
        CHECK(!StartServiceA(m,0,NULL)&&last_error==6);
        refusals=0;
        CHECK(!CreateServiceA(m,"Secdrv","Secdrv",0xf01ff,1,3,1,"C:\\WINDOWS\\System32\\drivers\\secdrv.sys",NULL,NULL,NULL,NULL,NULL)&&last_error==1073&&!refusals);
        CHECK(!CreateServiceW(m,L16("secdrv"),NULL,0xf01ff,1,3,1,L16("secdrv.sys"),NULL,NULL,NULL,NULL,NULL)&&last_error==1073&&!refusals);
        CHECK(!CreateServiceA(m,"other",NULL,0xf01ff,1,3,1,"other.sys",NULL,NULL,NULL,NULL,NULL)&&last_error==5&&refusals==1);
        memset(st,0x5a,sizeof(st));
        CHECK(ControlService(s,4,st)&&st[1]==4&&st[7]==0x5a5a5a5au);                  /* INTERROGATE */
        CHECK(!ControlService(s,2,st)&&last_error==1052);
        CHECK(!ControlService(m,4,st)&&last_error==6);CHECK(!ControlService(s,4,NULL)&&last_error==87);CHECK(!ControlService(s,1,NULL)&&last_error==87);
        CHECK(QueryServiceStatus(s,st)&&st[1]==4);                                      /* still running */
        /* Round 5 (lead decision): drvmgt.dll's stop and delete succeed and
         * change nothing outside the process; this process then sees the
         * service stopped until it starts it again. */
        memset(st,0x5a,sizeof(st));last_error=77;
        CHECK(ControlService(s,1,st)&&!last_error&&st[0]==1&&st[1]==1&&!st[2]&&!st[3]&&st[7]==0x5a5a5a5au);   /* SERVICE_STOPPED */
        CHECK(QueryServiceStatus(s,st)&&st[1]==1&&!st[2]);
        memset(st,0x5a,sizeof(st));CHECK(QueryServiceStatusEx(s,0,st,36,&status_needed)&&st[1]==1&&!st[7]&&!st[8]);
        CHECK(!ControlService(s,1,st)&&last_error==1062);CHECK(!ControlService(s,4,st)&&last_error==1062);   /* ERROR_SERVICE_NOT_ACTIVE */
        last_error=77;CHECK(DeleteService(s)&&!last_error);CHECK(!DeleteService(m)&&last_error==6);
        CHECK(OpenServiceA(m,"Secdrv",4)==s);                                           /* nothing was deleted */
        last_error=77;CHECK(StartServiceA(s,0,NULL)&&!last_error);CHECK(QueryServiceStatus(s,st)&&st[1]==4&&st[2]==1);
        CHECK(!StartServiceW(s,0,NULL)&&last_error==1056);
        CHECK(CloseServiceHandle(s)&&CloseServiceHandle(m)&&!CloseServiceHandle((void *)1)&&last_error==6);
        puts("PASS fx-safedisc round 4 ADVAPI32 SCM: without secdrv@1 the Windows 98 failures (ANSI entry points included); with it one preinstalled running Secdrv kernel driver (open, status, already running, exists, interrogate, other services absent)");
        puts("PASS fx-safedisc round 5 ADVAPI32 SCM: Secdrv's stop and DeleteService succeed doing nothing (SERVICE_STOPPED for this process until StartService, a second stop or interrogation ERROR_SERVICE_NOT_ACTIVE, the service still opens)");
    }
    registry_test_secdrv(0);
    /* fx-inst-msi: ConvertSidToStringSidW is real now (sdk/win32/advapi32/sidstring.c); the wire forms are covered by msi/advapi_msi_test.c. */
    {const WCHAR want[]={'S','-','1','-','5','-','3','2','-','5','4','4',0};
     CHECK(ConvertSidToStringSidW(sid,&text)&&text&&!memcmp(text,want,sizeof(want)));free(text);text=(WCHAR *)1;}
    CHECK(!CreateProcessAsUserW(NULL,NULL,NULL,NULL,NULL,0,0,NULL,NULL,NULL,NULL)&&last_error==120);
    uint8_t descriptor[20];CHECK(!GetFileSecurityW(L16("C:\\x"),4,descriptor,20,&needed)&&last_error==120&&needed==7);
    /* Amendment 1 item 2: the ANSI form fails identically (outputs untouched). */
    CHECK(!GetFileSecurityA("C:\\x",4,descriptor,20,&needed)&&last_error==120&&needed==7);
    CHECK(!SetFileSecurityW(L16("C:\\x"),4,descriptor)&&last_error==120);
    /* sec-user-05: the frozen three-name local privilege view (identity.c). */
    CHECK(!LookupPrivilegeValueW(NULL,L16("SeBackupPrivilege"),descriptor)&&last_error==1313);
    CHECK(LookupPrivilegeValueW(NULL,L16("SeShutdownPrivilege"),descriptor)&&w32_u32(descriptor)==1);
    CHECK(CommandLineFromMsiDescriptor(L16("x"),NULL,&length)==120&&length==5);
    /* fx-inst-msi: ConvertSidToStringSidW is no longer a W21 stub. fx-safedisc round 4: OpenSCManagerA,
     * OpenServiceA, CreateServiceA, ControlService, DeleteService and CloseServiceHandle moved from the
     * generated stubs into security.c and name themselves once each here (15 + 6). */
    CHECK(stub_diagnostics==21);
    puts("PASS f5-20A security structures hardware profile random bytes and W21 service NT-security MSI failures");
}
/* sec-user-05 (Windows XP, lead addition): MAXIMUM_ALLOWED and the legacy
 * RegOpenKey/RegCreateKey/RegConnectRegistry masks are the largest the
 * sec-k06 policy admits, so a Standard user reads HKLM\Software; explicit
 * write rights stay refused with 5; administrators keep full access. */
DECL(LONG,RegOpenKeyA,(uint32_t,const char *,uint32_t *));
static void xp_access(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);uint32_t k=0,h=0,root=0,disp=0;
    CHECK(!RegCreateKeyExA(W32R_HKLM,"Software\\Game",0,NULL,0,0xf003f,NULL,&k,NULL));
    CHECK(!RegSetValueExA(k,"Detail",0,1,(const uint8_t *)"high",5));CHECK(!RegCloseKey(k));
    s.secured=1;s.subject.uid=1000;s.subject.session=1;s.subject.group_count=1;s.subject.groups[0]=545;
    char text[16];uint32_t type=0,size=sizeof(text);
    CHECK(!RegOpenKeyA(W32R_HKLM,"Software\\Game",&h));
    CHECK(!RegQueryValueExA(h,"Detail",NULL,&type,(uint8_t *)text,&size)&&type==1&&!strcmp(text,"high"));
    CHECK(RegSetValueExA(h,"Detail",0,1,(const uint8_t *)"low",4)==5);CHECK(!RegCloseKey(h));
    CHECK(!RegOpenKeyExA(W32R_HKLM,"Software\\Game",0,0x02000000u,&h));size=sizeof(text);
    CHECK(!RegQueryValueExA(h,"Detail",NULL,&type,(uint8_t *)text,&size)&&!strcmp(text,"high"));
    CHECK(RegDeleteValueA(h,"Detail")==5);CHECK(!RegCloseKey(h));
    CHECK(!RegConnectRegistryA(NULL,W32R_HKLM,&root)&&root==W32R_HKLM);
    CHECK(!RegOpenKeyExA(root,"Software\\Game",0,0x20019,&h));CHECK(!RegCloseKey(h));CHECK(!RegCloseKey(root));
    /* Explicit write rights, alone or next to MAXIMUM_ALLOWED, stay refused. */
    h=7;CHECK(RegOpenKeyExA(W32R_HKLM,"Software\\Game",0,0x20006,&h)==5&&!h);
    CHECK(RegOpenKeyExA(W32R_HKLM,"Software\\Game",0,0xf003f,&h)==5);
    CHECK(RegOpenKeyExA(W32R_HKLM,"Software\\Game",0,0x02000000u|2u,&h)==5);
    /* RegCreateKey opens an existing key for reading and cannot make a new one. */
    CHECK(!RegCreateKeyA(W32R_HKLM,"Software\\Game",&h));CHECK(RegSetValueExA(h,"Detail",0,1,(const uint8_t *)"low",4)==5);CHECK(!RegCloseKey(h));
    CHECK(!RegCreateKeyExA(W32R_HKLM,"Software\\Game",0,NULL,0,0x02000000u,NULL,&h,&disp)&&disp==2);CHECK(!RegCloseKey(h));
    CHECK(RegCreateKeyA(W32R_HKLM,"Software\\Other",&h)==5);
    CHECK(RegCreateKeyExA(W32R_HKLM,"Software\\Game\\New",0,NULL,0,0x02000000u,NULL,&h,NULL)==5);
    /* An absent key is still not found, never a refusal. */
    CHECK(RegOpenKeyA(W32R_HKLM,"Software\\Missing",&h)==2);
    /* An administrator keeps full access through the same calls. */
    s.subject.groups[0]=544;
    CHECK(!RegOpenKeyA(W32R_HKLM,"Software\\Game",&h));CHECK(!RegSetValueExA(h,"Detail",0,1,(const uint8_t *)"low",4));CHECK(!RegCloseKey(h));
    CHECK(!RegCreateKeyA(W32R_HKLM,"Software\\Other",&h));CHECK(!RegCloseKey(h));
    wr_destroy(&s);clear(&d);
    puts("PASS sec-user-05 XP registry access: Standard user reads HKLM\\Software via RegOpenKey, RegOpenKeyEx(MAXIMUM_ALLOWED), RegConnectRegistry and RegCreateKey of an existing key; writes and new keys refused with 5; administrator full access");
}
/* f5-20B (directive f5-20 amendment 1, item 3): NtDeleteKey deletes the
 * key of an open handle (empty name) when the handle has DELETE access; a
 * root constant, or a handle on a key a predefined root names, is refused. */
static uint32_t rpc_access(struct wr_server *s,unsigned op,uint32_t key,const char *path,uint32_t access)
{
    uint8_t input[W32R_MAX];struct w32r_request a={1,op,key,0,0,access,0,(uint32_t)strlen(path)+1,1,0};
    memcpy(input,&a,40);memcpy(input+40,path,a.path_bytes);input[40+a.path_bytes]=0;
    size_t used;CHECK(!wr_dispatch(s,10,input,40+a.path_bytes+1,result,sizeof(result),&used));memcpy(&r,result,40);return r.error;
}
static void handle_deletion(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);
    create(&s,"Software\\Classes");CHECK(!rpc(&s,10,W32R_CREATE,W32R_HKU,".DEFAULT","",0,NULL,0,0));
    uint32_t parent=create(&s,"Software\\Doomed");create(&s,"Software\\Doomed\\Child\\Leaf");
    uint32_t leaf=r.key;CHECK(!rpc(&s,10,W32R_SET,leaf,"","v",1,"x",2,0));
    /* KEY_READ and KEY_WRITE lack DELETE: refused, nothing deleted. */
    CHECK(!rpc_access(&s,W32R_OPEN,W32R_HKLM,"Software\\Doomed",0x20019));uint32_t reader=r.key;
    CHECK(rpc_access(&s,W32R_DELETE_KEY,reader,"",0)==5);
    CHECK(!rpc_access(&s,W32R_OPEN,W32R_HKLM,"Software\\Doomed",0x20006));uint32_t writer=r.key;
    CHECK(rpc_access(&s,W32R_DELETE_KEY,writer,"",0)==5);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Doomed\\Child","",0,NULL,0,0));
    /* Roots: the constants and handles on the keys they name. */
    CHECK(rpc_access(&s,W32R_DELETE_KEY,W32R_HKLM,"",0)==5);
    CHECK(rpc_access(&s,W32R_DELETE_KEY,W32R_HKU,"",0)==5);
    CHECK(rpc_access(&s,W32R_DELETE_KEY,W32R_HKCU,"",0)==5);
    CHECK(!rpc_access(&s,W32R_CREATE,W32R_HKU,"",0xf003f));uint32_t users=r.key;
    CHECK(users!=W32R_HKU&&rpc_access(&s,W32R_DELETE_KEY,users,"",0)==5);
    CHECK(!rpc_access(&s,W32R_CREATE,W32R_HKCU,"",0xf003f));
    CHECK(rpc_access(&s,W32R_DELETE_KEY,r.key,"",0)==5);
    CHECK(!rpc_access(&s,W32R_CREATE,W32R_HKCR,"",0xf003f));
    CHECK(rpc_access(&s,W32R_DELETE_KEY,r.key,"",0)==5);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKU,".DEFAULT","",0,NULL,0,0));
    /* DELETE access (KEY_ALL_ACCESS): the key and its subtree go; the
     * handle stays open and reports ERROR_KEY_DELETED; the parent lives. */
    CHECK(!rpc_access(&s,W32R_OPEN,W32R_HKLM,"Software\\Doomed",0xf003f));uint32_t doomed=r.key;
    CHECK(!rpc_access(&s,W32R_DELETE_KEY,doomed,"",0));
    CHECK(rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Doomed","",0,NULL,0,0)==2);
    CHECK(rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Doomed\\Child\\Leaf","",0,NULL,0,0)==2);
    CHECK(get(&s,doomed,"v")==1018&&get(&s,leaf,"v")==1018&&get(&s,parent,"v")==1018);
    CHECK(rpc_access(&s,W32R_DELETE_KEY,doomed,"",0)==1018);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software","",0,NULL,0,0));
    /* A DELETE handle on the protected compatibility tree stays refused. */
    CHECK(!rpc_access(&s,W32R_CREATE,W32R_HKLM,"Software\\CiukiOS\\Win32",0xf003f));
    CHECK(rpc_access(&s,W32R_DELETE_KEY,r.key,"",0)==5);
    CHECK(!wr_flush(&s));wr_destroy(&s);start(&s,&d);
    CHECK(rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Doomed","",0,NULL,0,0)==2);
    wr_destroy(&s);clear(&d);
    puts("PASS f5-20B NtDeleteKey by handle: DELETE access, subtree, ERROR_KEY_DELETED, roots and compatibility tree refused");
}
/* fx-inst-engines: RegCreateKeyEx under a parent handle opened without KEY_CREATE_SUB_KEY (Inno Setup's
 * Uninstall key): Windows ignores the parent's access mask; the child is created and writable. */
static void create_under_read_handle(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);
    create(&s,"Software\\Parent");
    CHECK(!rpc_access(&s,W32R_OPEN,W32R_HKLM,"Software\\Parent",0x9)); /* QUERY_VALUE|ENUMERATE_SUB_KEYS */
    uint32_t reader=r.key;
    CHECK(!rpc_access(&s,W32R_CREATE,reader,"Product_is1",0x20006)); /* KEY_WRITE */
    uint32_t child=r.key;
    CHECK(!rpc(&s,10,W32R_SET,child,"","DisplayName",1,"x",2,0));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Parent\\Product_is1","",0,NULL,0,0));
    /* A handle's own operations are still checked: a read handle cannot set a value. */
    CHECK(rpc(&s,10,W32R_SET,reader,"","v",1,"x",2,0)==5);
    /* The compatibility tree stays protected from a non-writer however the parent was reached. */
    wr_destroy(&s);clear(&d);
    puts("PASS fx-inst-engines RegCreateKeyEx ignores the access mask of the parent handle");
}
/* fx-oopcom: RegDeleteKey(handle, "sub\\key") checks DELETE on the key it
 * deletes, never on the handle (Wine 10.0 kernelbase RegDeleteKeyExW opens
 * the subkey with DELETE, then NtDeleteKey). Wine's UnRegisterTypeLib
 * deletes "0\\win32", "0", "FLAGS" and "HELPDIR" through a KEY_READ|KEY_WRITE
 * handle. The empty name (NtDeleteKey on the handle) keeps needing DELETE on
 * the handle; the target policy, the compatibility tree and the HKU root keep
 * refusing. */
static void subkey_delete_target_access(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);
    create(&s,"Software\\Classes\\TypeLib\\{Lib}\\1.0\\0\\win32");
    create(&s,"Software\\Classes\\TypeLib\\{Lib}\\1.0\\FLAGS");
    create(&s,"Software\\Classes\\TypeLib\\{Lib}\\1.0\\HELPDIR");
    CHECK(!rpc_access(&s,W32R_OPEN,W32R_HKLM,"Software\\Classes\\TypeLib\\{Lib}\\1.0",0x2001f));uint32_t lib=r.key;
    CHECK(!rpc_access(&s,W32R_DELETE_KEY,lib,"0\\win32",0));
    CHECK(rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Classes\\TypeLib\\{Lib}\\1.0\\0\\win32","",0,NULL,0,0)==2);
    CHECK(!rpc_access(&s,W32R_DELETE_KEY,lib,"0",0));
    CHECK(!rpc_access(&s,W32R_DELETE_KEY,lib,"FLAGS",0));
    CHECK(rpc_access(&s,W32R_DELETE_KEY,lib,"FLAGS",0)==2);
    CHECK(rpc_access(&s,W32R_DELETE_KEY,lib,"",0)==5);   /* the handle itself: no DELETE right */
    /* A query-only handle deletes a child as well; its own key stays. */
    CHECK(!rpc_access(&s,W32R_OPEN,W32R_HKLM,"Software\\Classes\\TypeLib\\{Lib}",0x1));uint32_t reader=r.key;
    CHECK(!rpc_access(&s,W32R_DELETE_KEY,reader,"1.0",0));
    CHECK(rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Classes\\TypeLib\\{Lib}\\1.0\\HELPDIR","",0,NULL,0,0)==2);
    CHECK(get(&s,lib,"x")==1018);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Classes\\TypeLib\\{Lib}","",0,NULL,0,0));
    /* The compatibility tree (AppCompat and its ancestors) stays protected
     * from a non-writer through any parent. */
    s.compat_writer_pid=99;CHECK(!rpc(&s,99,W32R_CREATE,W32R_HKLM,"Software\\CiukiOS\\Win32\\AppCompat\\Leaf","",0,NULL,0,0));
    CHECK(!rpc_access(&s,W32R_OPEN,W32R_HKLM,"Software",0x20019));uint32_t software=r.key;
    CHECK(rpc_access(&s,W32R_DELETE_KEY,software,"CiukiOS\\Win32\\AppCompat\\Leaf",0)==5);
    CHECK(rpc_access(&s,W32R_DELETE_KEY,software,"CiukiOS\\Win32",0)==5);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\CiukiOS\\Win32\\AppCompat\\Leaf","",0,NULL,0,0));
    /* Secured, standard user: the target's policy refuses HKLM and the HKU root's children. */
    create(&s,"Software\\Game\\Old");CHECK(!rpc(&s,10,W32R_CREATE,W32R_HKU,".DEFAULT","",0,NULL,0,0));
    s.secured=1;s.subject.uid=1000;s.subject.session=1;s.subject.group_count=1;s.subject.groups[0]=545;
    CHECK(!rpc_access(&s,W32R_OPEN,W32R_HKLM,"Software\\Game",0x20019));
    CHECK(rpc_access(&s,W32R_DELETE_KEY,r.key,"Old",0)==5);
    CHECK(rpc_access(&s,W32R_DELETE_KEY,W32R_HKLM,"Software\\Game\\Old",0)==5);
    CHECK(rpc_access(&s,W32R_DELETE_KEY,W32R_HKU,".DEFAULT",0)==5);
    s.secured=0;
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Game\\Old","",0,NULL,0,0));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKU,".DEFAULT","",0,NULL,0,0));
    wr_destroy(&s);clear(&d);
    puts("PASS fx-oopcom RegDeleteKey of a named subkey checks DELETE on the target, not on the parent handle");
}
/* fx-followups8 (fx-oopcom finding 4): RegDeleteKey(handle, "\\") names no subkey. Wine 10.0 refuses it
 * (server/object.c lookup_named_object: a path that starts with a backslash under a root is
 * STATUS_OBJECT_PATH_SYNTAX_BAD, ERROR_BAD_PATHNAME); here it used to be the handle's own key, deleted without DELETE
 * on the handle, and a root constant was wiped in the normal mode. HKEY_CLASSES_ROOT alone drops one leading
 * backslash (kernelbase RegOpenKeyExW), which leaves the empty name of a predefined key: refused as 5. */
/* fx-safedisc round 2 (lead decision D3): the CD-ROM drives' Windows 98 SE
 * Configuration Manager keys (apps/w32srv/hardware.inc), read the way
 * SafeDisc 2 reads them (rust-dos PR #391): every HKEY_DYN_DATA\Config
 * Manager\Enum node's HardWareKey, the CDROM-class key's SCSITargetID,
 * SCSILUN and CurrentDriveLetterAssignment, and the DeviceDesc of the
 * controller its instance names. Volatile (never in a hive file, gone at
 * the next start) and read-only for every caller. */
static void cd_drives(struct wr_cd_drive *d)
{
    memset(d,0,3*sizeof(*d));
    d[0].channel=0;d[0].unit=1;d[0].letter=3;
    memcpy(d[0].vendor,"TOSHIBA ",9);memcpy(d[0].product,"CD-ROM XM-6702B ",17);memcpy(d[0].revision,"1005",5);
    d[1].channel=1;d[1].unit=0;d[1].letter=4;
    memcpy(d[1].vendor,"ATAPI   ",9);memcpy(d[1].product,"CD-ROM DRIVE-48X",17);memcpy(d[1].revision,"V1.0",5);
    d[2]=d[1];d[2].unit=1;d[2].letter=26;   /* an identical drive with no letter */
}
static LONG cd_text(uint32_t key,const char *name,char *out,uint32_t cap)
{
    uint32_t type=0,size=cap;LONG e=RegQueryValueExA(key,name,NULL,&type,(uint8_t *)out,&size);
    if(!e)CHECK(type==1&&size>=1&&!out[size-1]);
    return e;
}
static int cd_binary(uint32_t key,const char *name,const void *expected,uint32_t bytes)
{
    uint8_t data[8];uint32_t type=0,size=sizeof(data);
    return !RegQueryValueExA(key,name,NULL,&type,data,&size)&&type==3&&size==bytes&&!memcmp(data,expected,bytes);
}
/* SafeDisc's walk: one line per CDROM-class node, "target lun letter controller-description". */
static unsigned cd_walk(char lines[8][96],unsigned *controllers)
{
    uint32_t nodes;unsigned found=0;*controllers=0;
    if(RegOpenKeyExA(W32R_HKDD,"Config Manager\\Enum",0,0x20019,&nodes))return 0;
    for(uint32_t i=0;;i++){
        char name[64],hardware[200],path[256],text[200];uint32_t n=sizeof(name),node,device;
        LONG e=RegEnumKeyExA(nodes,i,name,&n,NULL,NULL,NULL,NULL);if(e==259)break;CHECK(!e&&n==8);
        CHECK(!RegOpenKeyExA(nodes,name,0,0x20019,&node));CHECK(!cd_text(node,"HardWareKey",hardware,sizeof(hardware)));
        CHECK(cd_binary(node,"Status","\x0a\x60\x00\x00",4)&&cd_binary(node,"Problem","\0\0\0\0",4));CHECK(!RegCloseKey(node));
        snprintf(path,sizeof(path),"Enum\\%s",hardware);CHECK(!RegOpenKeyExA(W32R_HKLM,path,0,0x20019,&device));
        CHECK(!cd_text(device,"Class",text,sizeof(text)));
        if(!strcmp(text,"hdc")){
            CHECK(!cd_text(device,"DeviceDesc",text,sizeof(text))&&!strcmp(text,"Standard IDE/ESDI Hard Disk Controller"));
            CHECK(!cd_text(device,"ClassGUID",text,sizeof(text))&&!strcmp(text,"{4d36e96a-e325-11ce-bfc1-08002be10318}"));
            ++*controllers;CHECK(!RegCloseKey(device));continue;
        }
        CHECK(!strcmp(text,"CDROM")&&found<8);
        CHECK(!cd_text(device,"ClassGUID",text,sizeof(text))&&!strcmp(text,"{4d36e965-e325-11ce-bfc1-08002be10318}"));
        char target[8],lun[8],letter[8]="none";CHECK(!cd_text(device,"SCSITargetID",target,sizeof(target))&&!cd_text(device,"SCSILUN",lun,sizeof(lun)));
        LONG l=cd_text(device,"CurrentDriveLetterAssignment",letter,sizeof(letter));CHECK(!l||l==2);
        if(l)strcpy(letter,"none");
        /* the instance "BIOS&*PNP0600&<node><target><lun>" names the controller BIOS\*PNP0600\<node> */
        const char *instance=strrchr(hardware,'\\');CHECK(instance&&!strncmp(instance+1,"BIOS&*PNP0600&",14)&&strlen(instance+1)==18);
        char controller[64];snprintf(controller,sizeof(controller),"Enum\\BIOS\\*PNP0600\\%.2s",instance+15);
        uint32_t ide;CHECK(!RegOpenKeyExA(W32R_HKLM,controller,0,0x20019,&ide));CHECK(!cd_text(ide,"DeviceDesc",text,sizeof(text)));CHECK(!RegCloseKey(ide));
        snprintf(lines[found++],96,"%s %s %s %.2s %s",target,lun,letter,instance+15,text);
        CHECK(!RegCloseKey(device));
    }
    CHECK(!RegCloseKey(nodes));return found;
}
static int disk_holds(const struct disk *d,const char *text)
{
    size_t n=strlen(text);
    for(unsigned i=0;i<16;i++)if(d->f[i].name[0])
        for(size_t at=0;at+n<=d->f[i].n;at++)if(!memcmp(d->f[i].data+at,text,n))return 1;
    return 0;
}
static void cd_enum(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);
    struct wr_cd_drive drives[3];cd_drives(drives);uint32_t k=0;
    /* No drive: nothing is published (the host's wr_cd_probe finds none). */
    CHECK(wr_cd_probe(drives,3)==0);CHECK(wr_hardware(&s,drives,0));cd_drives(drives);
    CHECK(RegOpenKeyExA(W32R_HKLM,"Enum",0,0x20019,&k)==2);CHECK(RegOpenKeyExA(W32R_HKDD,"Config Manager",0,0x20019,&k)==2);
    CHECK(wr_hardware(&s,drives,3));CHECK(wr_hardware(&s,drives,3));   /* a second pass changes nothing */
    char lines[8][96];unsigned controllers=0;
    CHECK(cd_walk(lines,&controllers)==3&&controllers==2);
    CHECK(!strcmp(lines[0],"1 0 D 0F Standard IDE/ESDI Hard Disk Controller"));
    CHECK(!strcmp(lines[1],"0 0 E 10 Standard IDE/ESDI Hard Disk Controller"));
    CHECK(!strcmp(lines[2],"1 0 none 10 Standard IDE/ESDI Hard Disk Controller"));
    /* The drive key: named after its INQUIRY data, the fields as the drive sent them. */
    const char *toshiba="Enum\\SCSI\\TOSHIBA_CD-ROM_XM-6702B_1\\BIOS&*PNP0600&0F10";char text[200];
    CHECK(!RegOpenKeyExA(W32R_HKLM,toshiba,0,0x20019,&k));
    CHECK(!cd_text(k,"ProductId",text,sizeof(text))&&!strcmp(text,"CD-ROM XM-6702B "));
    CHECK(!cd_text(k,"Manufacturer",text,sizeof(text))&&!strcmp(text,"TOSHIBA "));
    CHECK(!cd_text(k,"RevisionLevel",text,sizeof(text))&&!strcmp(text,"1005"));
    CHECK(!cd_text(k,"DeviceDesc",text,sizeof(text))&&!strcmp(text,"TOSHIBA  CD-ROM XM-6702B "));
    CHECK(!cd_text(k,"HardwareID",text,sizeof(text))&&!strcmp(text,"TOSHIBA_CD-ROM_XM-6702B_1,GenCD,SCSI\\TOSHIBA_CD-ROM_XM-6702B_1"));
    CHECK(!cd_text(k,"Driver",text,sizeof(text))&&!strcmp(text,"CDROM\\0000"));
    CHECK(!cd_text(k,"Mfg",text,sizeof(text))&&!strcmp(text,"(Standard CD-ROM device)"));
    CHECK(cd_binary(k,"DeviceType","\x05",1)&&cd_binary(k,"Removable","\x01",1)&&cd_binary(k,"IDEMaster","\x00",1));
    CHECK(cd_binary(k,"AutoInsertNotification","\x01",1)&&cd_binary(k,"Capabilities","\x14\0\0\0",4)&&cd_binary(k,"ConfigFlags","\0\0\0\0",4));
    CHECK(!RegCloseKey(k));
    CHECK(!RegOpenKeyExA(W32R_HKLM,"Enum\\SCSI\\ATAPI___CD-ROM_DRIVE-48XV\\BIOS&*PNP0600&1000",0,0x20019,&k));
    CHECK(cd_binary(k,"IDEMaster","\x01",1)&&!cd_text(k,"Driver",text,sizeof(text))&&!strcmp(text,"CDROM\\0001"));CHECK(!RegCloseKey(k));
    CHECK(!RegOpenKeyExA(W32R_HKLM,"Enum\\BIOS\\*PNP0600\\10",0,0x20019,&k));
    CHECK(!cd_text(k,"HardwareID",text,sizeof(text))&&!strcmp(text,"BIOS\\*PNP0600,*PNP0600"));
    CHECK(!cd_text(k,"Driver",text,sizeof(text))&&!strcmp(text,"hdc\\0001"));CHECK(!RegCloseKey(k));
    /* Read-only for every caller: the normal mode, an administrator and a
     * Standard user of the secured broker. */
    for(unsigned mode=0;mode<3;mode++){
        if(mode){s.secured=1;s.subject.uid=1000;s.subject.session=1;s.subject.group_count=1;s.subject.groups[0]=mode==1?544:545;}
        if(mode)CHECK(RegOpenKeyExA(W32R_HKLM,toshiba,0,0xf003f,&k)==5);   /* write access to a volatile key */
        else{
            CHECK(!RegOpenKeyExA(W32R_HKLM,toshiba,0,0xf003f,&k));   /* Windows 98: no access control */
            CHECK(RegSetValueExA(k,"SCSITargetID",0,1,(const uint8_t *)"5",2)==5);CHECK(RegDeleteValueA(k,"SCSILUN")==5);
            uint32_t child;CHECK(RegCreateKeyExA(k,"Child",0,NULL,0,0xf003f,NULL,&child,NULL)==5);
            CHECK(RegDeleteKeyA(k,"")==5);CHECK(!RegCloseKey(k));
        }
        CHECK(RegDeleteKeyA(W32R_HKLM,toshiba)==5);CHECK(RegDeleteKeyA(W32R_HKLM,"Enum\\SCSI")==5);CHECK(RegDeleteKeyA(W32R_HKLM,"Enum")==5);
        CHECK(RegDeleteTreeA(W32R_HKLM,"Enum")!=0);
        CHECK(RegDeleteKeyA(W32R_HKDD,"Config Manager\\Enum\\C1F04900")==5);CHECK(RegDeleteKeyA(W32R_HKDD,"Config Manager")==5);
        /* Round 5 (review R2-2): the parents under HKLM\Enum are ordinary
         * persistent keys: a program (no access control) or an
         * administrator creates keys below HKLM\Enum, as on Windows 98; a
         * Standard user gets HKLM's refusal. */
        uint32_t made;LONG madee=RegCreateKeyExA(W32R_HKLM,"Enum\\Root\\*PNP0F13",0,NULL,0,0xf003f,NULL,&made,NULL);
        CHECK(mode<2 ? madee==0 : madee==5);
        if(!madee){CHECK(!RegCloseKey(made));CHECK(!RegDeleteKeyA(W32R_HKLM,"Enum\\Root\\*PNP0F13"));CHECK(!RegDeleteKeyA(W32R_HKLM,"Enum\\Root"));}
        CHECK(RegOpenKeyExA(W32R_HKLM,"Enum\\Root",0,0x20019,&made)==2);
        CHECK(RegSetKeyValueA(W32R_HKLM,toshiba,"CurrentDriveLetterAssignment",1,"Z",2)==5);
        CHECK(cd_walk(lines,&controllers)==3&&controllers==2&&!strcmp(lines[0],"1 0 D 0F Standard IDE/ESDI Hard Disk Controller"));
    }
    s.secured=0;memset(&s.subject,0,sizeof(s.subject));
    /* Volatile: a commit writes none of it, and the next start has none. */
    create(&s,"Software\\CdEnumMarker");CHECK(!wr_flush(&s));
    /* Round 5 (R2-2): the persistent parents are written (empty), the
     * device keys and their values are not. */
    CHECK(disk_holds(&d,"CdEnumMarker"));CHECK(!disk_holds(&d,"SCSITargetID")&&!disk_holds(&d,"PNP0600&")&&!disk_holds(&d,"Config Manager"));
    CHECK(disk_holds(&d,"TOSHIBA_CD-ROM_XM-6702B_1")&&!disk_holds(&d,"HardwareID")&&!disk_holds(&d,"Standard IDE"));
    wr_destroy(&s);start(&s,&d);
    CHECK(RegOpenKeyExA(W32R_HKDD,"Config Manager",0,0x20019,&k)==2);
    CHECK(!RegOpenKeyExA(W32R_HKLM,"Enum\\BIOS\\*PNP0600",0,0x20019,&k));CHECK(!RegCloseKey(k));
    CHECK(RegOpenKeyExA(W32R_HKLM,"Enum\\BIOS\\*PNP0600\\0F",0,0x20019,&k)==2);
    CHECK(!RegOpenKeyExA(W32R_HKLM,"Enum\\SCSI\\TOSHIBA_CD-ROM_XM-6702B_1",0,0x20019,&k));CHECK(!RegCloseKey(k));
    CHECK(RegOpenKeyExA(W32R_HKLM,toshiba,0,0x20019,&k)==2);
    /* A persistent key an administrator made at a drive's name keeps its
     * contents and that drive is not published (logged); the others are,
     * below the persistent HKLM\Enum and Enum\SCSI. */
    unsigned logs=d.logs;
    create(&s,"Enum\\SCSI\\TOSHIBA_CD-ROM_XM-6702B_1\\BIOS&*PNP0600&0F10");
    CHECK(wr_hardware(&s,drives,3));CHECK(d.logs==logs+1);
    CHECK(!RegOpenKeyExA(W32R_HKLM,toshiba,0,0x20019,&k));CHECK(cd_text(k,"SCSITargetID",text,sizeof(text))==2);CHECK(!RegCloseKey(k));
    CHECK(cd_walk(lines,&controllers)==2&&controllers==2);
    CHECK(RegOpenKeyExA(W32R_HKDD,"Config Manager\\Enum\\C1F04900",0,0x20019,&k)==2);
    CHECK(RegDeleteKeyA(W32R_HKLM,"Enum\\SCSI")==5);   /* holds the published ATAPI keys */
    CHECK(!RegDeleteKeyA(W32R_HKLM,"Enum\\SCSI\\TOSHIBA_CD-ROM_XM-6702B_1"));   /* the administrator's own key */
    CHECK(!wr_flush(&s));CHECK(disk_holds(&d,"SCSI")&&!disk_holds(&d,"SCSITargetID")&&!disk_holds(&d,"PNP0600&"));
    wr_destroy(&s);start(&s,&d);
    CHECK(!RegOpenKeyExA(W32R_HKLM,"Enum\\SCSI",0,0x20019,&k));CHECK(!RegCloseKey(k));
    CHECK(RegOpenKeyExA(W32R_HKLM,"Enum\\SCSI\\TOSHIBA_CD-ROM_XM-6702B_1",0,0x20019,&k)==2);   /* the deletion was committed */
    CHECK(!RegOpenKeyExA(W32R_HKLM,"Enum\\BIOS",0,0x20019,&k));CHECK(!RegCloseKey(k));
    CHECK(RegOpenKeyExA(W32R_HKLM,"Enum\\BIOS\\*PNP0600\\10",0,0x20019,&k)==2);
    wr_destroy(&s);clear(&d);
    puts("PASS fx-safedisc round 2 Configuration Manager keys: HKEY_DYN_DATA\\Config Manager\\Enum nodes name HKLM\\Enum\\SCSI CDROM keys (SCSITargetID = unit, SCSILUN 0, CurrentDriveLetterAssignment) and their BIOS\\*PNP0600 controller; volatile, read-only in every mode, a persistent key at a drive's name left alone");
    puts("PASS fx-safedisc round 5 HKLM\\Enum parents: Enum, Enum\\BIOS\\*PNP0600, Enum\\SCSI and the device IDs are persistent keys (written empty, kept at the next start), keys are created below HKLM\\Enum by programs and administrators (a Standard user gets 5), only the device keys are volatile and read-only");
}
static void separator_only_delete(void)
{
    struct disk d={0};struct wr_server s;start(&s,&d);
    create(&s,"Software\\Sep\\Child");create(&s,"Software\\Classes\\.sep");
    CHECK(!rpc_access(&s,W32R_OPEN,W32R_HKLM,"Software\\Sep",0x20019));uint32_t reader=r.key;   /* KEY_READ: no DELETE */
    CHECK(rpc_access(&s,W32R_DELETE_KEY,reader,"\\",0)==161);
    CHECK(rpc_access(&s,W32R_DELETE_KEY,reader,"\\\\",0)==161);
    CHECK(rpc_access(&s,W32R_DELETE_KEY,reader,"\\\\\\",0)==161);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Sep\\Child","",0,NULL,0,0));
    CHECK(rpc_access(&s,W32R_DELETE_KEY,W32R_HKLM,"\\",0)==161);
    CHECK(rpc_access(&s,W32R_DELETE_KEY,W32R_HKCU,"\\",0)==161);
    CHECK(rpc_access(&s,W32R_DELETE_KEY,W32R_HKCR,"\\",0)==5);          /* Windows NT/Wine: the empty name of a predefined key */
    CHECK(rpc_access(&s,W32R_DELETE_KEY,W32R_HKCR,"\\\\",0)==161);
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Classes\\.sep","",0,NULL,0,0));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software","",0,NULL,0,0));
    /* Names with a real component after the separator are deleted as before. */
    CHECK(!rpc_access(&s,W32R_DELETE_KEY,reader,"\\Child",0));
    CHECK(rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Sep\\Child","",0,NULL,0,0)==2);
    CHECK(rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Sep","",0,NULL,0,0)==0);
    /* The same in the secured mode (an administrator). */
    s.secured=1;
    CHECK(rpc_access(&s,W32R_DELETE_KEY,W32R_HKLM,"\\",0)==161);
    s.secured=0;
    wr_destroy(&s);clear(&d);
    puts("PASS fx-followups8 RegDeleteKey of a separator-only name is refused (161, 5 for HKEY_CLASSES_ROOT) and deletes nothing");
}
static void user_profiles(void)
{
    struct disk d={0}; struct wr_server s; start(&s,&d); s.compat_writer_pid=99;
    uint32_t n=32; char name[32]="unchanged";
    /* sec-user-05: GetUserName is the authenticated account of the caller's
     * kernel credential (uid 1000 "Ciuki" here), never the profile label the
     * desktop selects in w32srv (user-security-contract.md 8.1). */
    CHECK(GetUserNameA(name,&n) && n==6 && !strcmp(name,"Ciuki"));
    CHECK(!rpc(&s,10,W32R_CREATE,W32R_HKCU,"Seed","",0,NULL,0,0)); uint32_t key=r.key;
    CHECK(!rpc(&s,10,W32R_SET,key,"","Marker",3,"default",8,0));
    CHECK(!rpc(&s,10,W32R_CLOSE,key,"","",0,NULL,0,0));
    CHECK(rpc(&s,10,DESK_W32_PROFILE,0,"/Windows/Profiles/u00000001","Alice",0,NULL,0,0)==5);
    CHECK(rpc(&s,99,DESK_W32_PROFILE,0,"/Windows/Profiles/../bad","Alice",0,NULL,0,0)==87);
    CHECK(!rpc(&s,99,DESK_W32_PROFILE,0,"/Windows/Profiles/u00000001","Alice",0,NULL,0,0));
    n=1; CHECK(!GetUserNameA(name,&n) && n==6 && last_error==122);
    n=sizeof(name); CHECK(GetUserNameA(name,&n) && n==6 && !strcmp(name,"Ciuki"));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCU,"Seed","",0,NULL,0,0)); key=r.key;
    CHECK(!get(&s,key,"Marker") && r.data_bytes==8 && !memcmp(result+40,"default",8));
    CHECK(!rpc(&s,10,W32R_SET,key,"","Marker",3,"alice",6,0));
    CHECK(!rpc(&s,10,W32R_CLOSE,key,"","",0,NULL,0,0));
    CHECK(!wr_client_join(&s,10));
    CHECK(rpc(&s,99,DESK_W32_PROFILE,0,"/Windows/Profiles/u00000002","Bob",0,NULL,0,0)==170);
    n=sizeof(name);CHECK(GetUserNameA(name,&n) && !strcmp(name,"Ciuki"));
    CHECK(!wr_exit(&s,10));
    CHECK(!rpc(&s,99,DESK_W32_PROFILE,0,"/Windows/Profiles/u00000002","Bob",0,NULL,0,0));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCU,"Seed","",0,NULL,0,0)); key=r.key;
    CHECK(!get(&s,key,"Marker") && !memcmp(result+40,"default",8));
    CHECK(!rpc(&s,10,W32R_CLOSE,key,"","",0,NULL,0,0));
    CHECK(!wr_flush(&s)); wr_destroy(&s); start(&s,&d); s.compat_writer_pid=99;
    CHECK(!wr_select_profile(&s,"Alice","/Windows/Profiles/u00000001"));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCU,"Seed","",0,NULL,0,0)); key=r.key;
    CHECK(!get(&s,key,"Marker") && r.data_bytes==6 && !memcmp(result+40,"alice",6));
    CHECK(!rpc(&s,10,W32R_CLOSE,key,"","",0,NULL,0,0));
    const char *names[]={"Personal","Desktop","Programs","Start Menu","Favorites","AppData","Recent","SendTo","Templates","Cache","Cookies","History"};
    const char *suffix[]={"Documents","Documents\\Desktop","Start Menu\\Programs","Start Menu","Favorites","Application Data","Recent","SendTo","Templates","Temporary Internet Files","Cookies","History"};
    for (unsigned u=0;u<2;u++) {
        char path[160];snprintf(path,sizeof(path),"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\%sShell Folders",u ? "User " : "");
        CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCU,path,"",0,NULL,0,0));key=r.key;
        for (unsigned i=0;i<sizeof(names)/sizeof(*names);i++) {
            CHECK(!get(&s,key,names[i]) && r.type==1);
            char expected[260];snprintf(expected,sizeof(expected),"C:\\Windows\\Profiles\\u00000001\\%s",suffix[i]);
            CHECK(r.data_bytes==(strlen(expected)+1)*2);
            for (unsigned b=0;b<r.data_bytes/2;b++) CHECK(result[40+b*2]==(uint8_t)expected[b] && !result[41+b*2]);
        }
        CHECK(!rpc(&s,10,W32R_CLOSE,key,"","",0,NULL,0,0));
    }
    CHECK(!wr_select_profile(&s,"",""));n=sizeof(name);CHECK(GetUserNameA(name,&n) && !strcmp(name,"Ciuki"));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCU,"Seed","",0,NULL,0,0));key=r.key;
    CHECK(!get(&s,key,"Marker") && !memcmp(result+40,"default",8));
    CHECK(!rpc(&s,10,W32R_CLOSE,key,"","",0,NULL,0,0));
    /* Redirect one family and delete a value/the other family. Both logon
     * selection and a server restart must preserve application edits. */
    CHECK(!wr_select_profile(&s,"Alice","/Windows/Profiles/u00000001"));
    const char *folder_key="Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders";
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCU,folder_key,"",0,NULL,0,0));key=r.key;
    const char redirect[]="C:\\Windows\\Profiles\\u00000001\\Redirected";
    uint8_t redirected[sizeof(redirect)*2];
    for(unsigned i=0;i<sizeof(redirect);i++){redirected[i*2]=(uint8_t)redirect[i];redirected[i*2+1]=0;}
    CHECK(!rpc(&s,10,W32R_SET,key,"","Personal",1,redirected,sizeof(redirected),0));
    CHECK(!rpc(&s,10,W32R_SET,key,"","History",1,redirected,sizeof(redirected),0));
    CHECK(!rpc(&s,10,W32R_DELETE_VALUE,key,"","Cache",0,NULL,0,0));
    CHECK(!rpc(&s,10,W32R_DELETE_VALUE,key,"","Favorites",0,NULL,0,0));
    CHECK(!rpc(&s,10,W32R_CLOSE,key,"","",0,NULL,0,0));
    const char *user_key="Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders";
    CHECK(!rpc(&s,10,W32R_DELETE_KEY,W32R_HKCU,user_key,"",0,NULL,0,0));
    for(unsigned restart=0;restart<2;restart++) {
        CHECK(!wr_select_profile(&s,"",""));
        if(restart){wr_destroy(&s);start(&s,&d);s.compat_writer_pid=99;}
        CHECK(!wr_select_profile(&s,"Alice","/Windows/Profiles/u00000001"));
        CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCU,folder_key,"",0,NULL,0,0));key=r.key;
        CHECK(!get(&s,key,"Personal") && r.data_bytes==sizeof(redirected) && !memcmp(result+40,redirected,sizeof(redirected)));
        CHECK(!get(&s,key,"History") && r.data_bytes==sizeof(redirected) && !memcmp(result+40,redirected,sizeof(redirected)));
        CHECK(get(&s,key,"Cache")==2);
        CHECK(get(&s,key,"Favorites")==2);
        CHECK(!rpc(&s,10,W32R_CLOSE,key,"","",0,NULL,0,0));
        CHECK(rpc(&s,10,W32R_OPEN,W32R_HKCU,user_key,"",0,NULL,0,0)==2);
    }
    CHECK(!wr_select_profile(&s,"",""));
    puts("PASS g32b folder edits: redirection, value deletion and key deletion survive logon and service restart");
    /* A failed switch never changes the current profile, and corrupted
     * existing profile slots must not be silently reseeded from defaults. */
    d.fail=d.event+1;
    /* Only a new hive commits inherited defaults; fail that commit. */
    CHECK(wr_select_profile(&s,"Carol","/Windows/Profiles/u00000003")==1016 && !s.user_name[0]);d.fail=0;
    struct file *a=file(&d,"/Windows/Profiles/u00000001/USER.CRG.0"),*b=file(&d,"/Windows/Profiles/u00000001/USER.CRG.1");
    CHECK(a->n && b->n);a->data[0]^=1;b->data[0]^=1;
    CHECK(wr_select_profile(&s,"Alice","/Windows/Profiles/u00000001")==1016 && !s.user_name[0]);
    a->data[0]^=1;b->data[0]^=1;
    CHECK(!wr_select_profile(&s,"Alice","/Windows/Profiles/u00000001"));
    CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCU,"Seed","",0,NULL,0,0));key=r.key;
    CHECK(wr_select_profile(&s,"Bob","/Windows/Profiles/u00000002")==170);
    CHECK(!rpc(&s,10,W32R_CLOSE,key,"","",0,NULL,0,0));
    /* A 31-byte desktop label is accepted by w32srv but is not the caller's
     * name (sec-user-05): GetUserNameW keeps the authenticated "Ciuki". */
    const char *long_name="ABCDEFGHIJKLMNOPQRSTUVWXYZ12345";
    CHECK(!wr_select_profile(&s,long_name,""));CHECK(!strcmp(s.user_name,long_name));
    WCHAR wide[32];n=5;CHECK(!GetUserNameW(wide,&n) && n==6 && last_error==122);
    n=32;CHECK(GetUserNameW(wide,&n) && n==6);for(unsigned i=0;i<6;i++)CHECK(wide[i]==(uint8_t)"Ciuki"[i]);
    CHECK(wr_select_profile(&s,"","/CiukiOS/Users/CiukiUser")==87);
    CHECK(!wr_select_profile(&s,"CiukiUser","/CiukiOS/Users/CiukiUser"));
    const char *native_names[]={"Desktop","AppData","Local AppData","My Pictures","My Music","My Video"};
    const char *native_suffix[]={"\\Desktop","\\AppData\\Roaming","\\AppData\\Local","\\Pictures","\\Music","\\Videos"};
    for(unsigned u=0;u<2;u++) {
        char path[160];snprintf(path,sizeof(path),"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\%sShell Folders",u?"User ":"");
        CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCU,path,"",0,NULL,0,0));key=r.key;
        for(unsigned i=0;i<sizeof(native_names)/sizeof(*native_names);i++) {
            CHECK(!get(&s,key,native_names[i]) && r.type==(u?2u:1u));
            char expected[260];snprintf(expected,sizeof(expected),"%s%s",u?"%USERPROFILE%":"C:\\CiukiOS\\Users\\CiukiUser",native_suffix[i]);
            CHECK(r.data_bytes==(strlen(expected)+1)*2);
            for(unsigned b=0;b<r.data_bytes/2;b++) CHECK(result[40+b*2]==(uint8_t)expected[b] && !result[41+b*2]);
        }
        CHECK(!rpc(&s,10,W32R_CLOSE,key,"","",0,NULL,0,0));
    }
    puts("PASS native registry folders: personal Desktop/AppData/media, expanded shadows and expandable defaults, empty-name refusal");
    wr_destroy(&s);clear(&d);current=NULL;
    puts("PASS g32b identity: default error, authenticated publication, buffers, seeded isolated durable HKCU, live identity, personal folder keys, failed/corrupt switch preserves session");
}
/* fx-layout L5: both Explorer key families follow the session's layout.
 * A legacy machine's hives stay byte-identical; a native session moves only
 * the values that still are layout-0 managed defaults; a layout-0 session
 * after the inverse migration gets them back. Application redirections,
 * deleted values and deleted keys are never restored or rewritten. */
static void folder_value(struct wr_server *s,uint32_t root,int user,const char *name,uint32_t type,const char *expected)
{
    char path[160];snprintf(path,sizeof(path),"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\%sShell Folders",user?"User ":"");
    CHECK(!rpc(s,10,W32R_OPEN,root,path,"",0,NULL,0,0));uint32_t key=r.key;
    if(!expected)CHECK(get(s,key,name)==2);
    else {
        CHECK(!get(s,key,name));
        if(r.type!=type || r.data_bytes!=(strlen(expected)+1)*2){fprintf(stderr,"%s: type %u bytes %u\n",name,r.type,r.data_bytes);abort();}
        for(unsigned b=0;b<r.data_bytes/2;b++)CHECK(result[40+b*2]==(uint8_t)expected[b] && !result[41+b*2]);
    }
    CHECK(!rpc(s,10,W32R_CLOSE,key,"","",0,NULL,0,0));
}
static void folder_set(struct wr_server *s,uint32_t root,int user,const char *name,const char *text)
{
    char path[160];snprintf(path,sizeof(path),"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\%sShell Folders",user?"User ":"");
    CHECK(!rpc(s,10,W32R_OPEN,root,path,"",0,NULL,0,0));uint32_t key=r.key;
    if(!text)CHECK(!rpc(s,10,W32R_DELETE_VALUE,key,"",name,0,NULL,0,0));
    else {
        uint8_t wide[520];size_t n=strlen(text)+1;for(size_t i=0;i<n;i++){wide[i*2]=(uint8_t)text[i];wide[i*2+1]=0;}
        CHECK(!rpc(s,10,W32R_SET,key,"",name,1,wide,(uint32_t)n*2,0));
    }
    CHECK(!rpc(s,10,W32R_CLOSE,key,"","",0,NULL,0,0));
}
static void move_file(struct disk *d,const char *from,const char *to)
{
    uint8_t *bytes;size_t n;
    if(read_memory(d,from,&bytes,&n)!=1)return;
    int event=d->event;CHECK(!write_memory(d,to,bytes,n));d->event=event;free(bytes);
    struct file *old=file(d,from);free(old->data);memset(old,0,sizeof(*old));
}
static void layout_projection(void)
{
    static const struct { const char *name,*legacy,*native; } personal[]={
        {"Personal","\\Documents","\\Documents"},{"Desktop","\\Documents\\Desktop","\\Desktop"},
        {"Programs","\\Start Menu\\Programs","\\Start Menu\\Programs"},{"Start Menu","\\Start Menu","\\Start Menu"},
        {"Favorites","\\Favorites","\\Favorites"},{"AppData","\\Application Data","\\AppData\\Roaming"},
        {"Recent","\\Recent","\\Recent"},{"SendTo","\\SendTo","\\SendTo"},{"Templates","\\Templates","\\Templates"},
        {"Startup","\\Start Menu\\Programs\\StartUp","\\Start Menu\\Programs\\StartUp"},
        {"Local AppData","\\Local Settings\\Application Data","\\AppData\\Local"},
        {"Cache","\\Temporary Internet Files","\\AppData\\Local\\Temporary Internet Files"},
        {"Cookies","\\Cookies","\\AppData\\Local\\Cookies"},{"History","\\History","\\AppData\\Local\\History"}};
    static const struct { const char *name,*legacy,*native; } common[]={
        {"Common Desktop","C:\\WINDOWS\\Desktop","\\Desktop"},{"Common Programs","C:\\WINDOWS\\Start Menu\\Programs","\\Start Menu\\Programs"},
        {"Common Start Menu","C:\\WINDOWS\\Start Menu","\\Start Menu"},
        {"Common Startup","C:\\WINDOWS\\Start Menu\\Programs\\StartUp","\\Start Menu\\Programs\\StartUp"},
        {"Common AppData","C:\\WINDOWS\\Application Data","\\AppData"},{"Common Documents","C:\\Documents","\\Documents"},
        {"Common Favorites",NULL,"\\Favorites"},{"Common Templates",NULL,"\\Templates"},{"CommonMusic",NULL,"\\Music"},
        {"CommonPictures",NULL,"\\Pictures"},{"CommonVideo",NULL,"\\Videos"}};
    static const char *const fixed[][2]={{"ProgramFilesDir","C:\\Program Files"},{"CommonFilesDir","C:\\Program Files\\Common Files"},
        {"SystemRoot","C:\\WINDOWS"},{"MediaPath","C:\\WINDOWS\\MEDIA"}};
    struct disk d={0},before={0};struct wr_server s;start(&s,&d);s.compat_writer_pid=99;
    char expected[260];
    /* 1. Layout 0: selecting, leaving and re-selecting a legacy profile
     *    writes the machine hive never and the user hive once (creation). */
    CHECK(!wr_select_profile(&s,"Alice","/Windows/Profiles/u00000001"));
    CHECK(!wr_select_profile(&s,"",""));CHECK(!wr_flush(&s));
    clone(&before,&d);
    for(unsigned again=0;again<2;again++) {
        CHECK(!wr_select_profile(&s,"Alice","/Windows/Profiles/u00000001"));
        CHECK(!s.hive[0].dirty && !s.hive[1].dirty);
        for(unsigned u=0;u<2;u++) {
            for(unsigned i=0;i<sizeof(personal)/sizeof(*personal);i++) {
                snprintf(expected,sizeof(expected),"C:\\Windows\\Profiles\\u00000001%s",personal[i].legacy);
                folder_value(&s,W32R_HKCU,(int)u,personal[i].name,1,expected);
            }
            for(unsigned i=0;i<sizeof(common)/sizeof(*common);i++)folder_value(&s,W32R_HKLM,(int)u,common[i].name,1,common[i].legacy);
        }
        CHECK(!wr_select_profile(&s,"",""));CHECK(!wr_flush(&s));
        if(again){wr_destroy(&s);start(&s,&d);s.compat_writer_pid=99;}
    }
    for(unsigned i=0;i<16;i++)if(before.f[i].name[0]) {
        struct file *now=file(&d,before.f[i].name);
        CHECK(now->n==before.f[i].n && !memcmp(now->data,before.f[i].data,now->n));
    }
    clear(&before);
    puts("PASS fx-layout registry: layout-0 selection leaves both hives byte-identical");
    /* 2. The user's and an installer's own changes before the migration. */
    CHECK(!wr_select_profile(&s,"Alice","/Windows/Profiles/u00000001"));
    folder_set(&s,W32R_HKCU,0,"Personal","E:\\Docs");
    folder_set(&s,W32R_HKCU,1,"History","C:\\Windows\\Profiles\\u00000001\\Elsewhere");
    folder_set(&s,W32R_HKCU,0,"Cache",NULL);
    folder_set(&s,W32R_HKLM,0,"Common Documents","E:\\Shared");
    folder_set(&s,W32R_HKLM,1,"Common Startup",NULL);
    CHECK(!rpc(&s,10,W32R_CREATE,W32R_HKCU,"Software\\Vendor\\App","",0,NULL,0,0));uint32_t app=r.key;
    static const uint8_t opaque[]={'C',0,':',0,'\\',0,'W',0,'i',0,'n',0,'d',0,'o',0,'w',0,'s',0,'\\',0,'P',0,'r',0,'o',0,'f',0,'i',0,'l',0,'e',0,'s',0,
        '\\',0,'u',0,'0',0,'0',0,'0',0,'0',0,'0',0,'0',0,'0',0,'1',0,'\\',0,'D',0,'o',0,'c',0,'u',0,'m',0,'e',0,'n',0,'t',0,'s',0,0,0};
    CHECK(!rpc(&s,10,W32R_SET,app,"","Folder",1,opaque,sizeof(opaque),0));
    CHECK(!rpc(&s,10,W32R_CLOSE,app,"","",0,NULL,0,0));
    CHECK(!wr_select_profile(&s,"",""));CHECK(!wr_flush(&s));
    /* 3. The migration moved the profile; the first native logon projects. */
    move_file(&d,"/Windows/Profiles/u00000001/USER.CRG.0","/CiukiOS/Users/Alice/USER.CRG.0");
    move_file(&d,"/Windows/Profiles/u00000001/USER.CRG.1","/CiukiOS/Users/Alice/USER.CRG.1");
    for(unsigned restart=0;restart<3;restart++) {
        CHECK(!wr_select_profile(&s,"Alice","/CiukiOS/Users/Alice"));
        if(restart)CHECK(!s.hive[0].dirty && !s.hive[1].dirty); /* idempotent */
        for(unsigned u=0;u<2;u++) {
            for(unsigned i=0;i<sizeof(personal)/sizeof(*personal);i++) {
                snprintf(expected,sizeof(expected),"%s%s",u?"%USERPROFILE%":"C:\\CiukiOS\\Users\\Alice",personal[i].native);
                if(!u && !strcmp(personal[i].name,"Personal"))folder_value(&s,W32R_HKCU,0,"Personal",1,"E:\\Docs");
                else if(!u && !strcmp(personal[i].name,"Cache"))folder_value(&s,W32R_HKCU,0,"Cache",1,NULL);
                else if(u && !strcmp(personal[i].name,"History"))folder_value(&s,W32R_HKCU,1,"History",1,"C:\\Windows\\Profiles\\u00000001\\Elsewhere");
                else folder_value(&s,W32R_HKCU,(int)u,personal[i].name,u?2:1,expected);
            }
            for(unsigned i=0;i<sizeof(common)/sizeof(*common);i++) {
                snprintf(expected,sizeof(expected),"%s%s",u?"%ALLUSERSPROFILE%":"C:\\CiukiOS\\Shared",common[i].native);
                if(!u && !strcmp(common[i].name,"Common Documents"))folder_value(&s,W32R_HKLM,0,common[i].name,1,"E:\\Shared");
                else if(u && !strcmp(common[i].name,"Common Startup"))folder_value(&s,W32R_HKLM,1,common[i].name,1,NULL);
                else folder_value(&s,W32R_HKLM,(int)u,common[i].name,u?2:1,expected);
            }
        }
        /* Values never published on layout 0 are not invented for an old hive. */
        folder_value(&s,W32R_HKCU,0,"My Pictures",1,NULL);
        /* The compatibility spellings and an application's own value stay. */
        CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKLM,"Software\\Microsoft\\Windows\\CurrentVersion","",0,NULL,0,0));uint32_t cv=r.key;
        for(unsigned i=0;i<4;i++) {
            CHECK(!get(&s,cv,fixed[i][0]) && r.type==1 && r.data_bytes==(strlen(fixed[i][1])+1)*2);
            for(unsigned b=0;b<r.data_bytes/2;b++)CHECK(result[40+b*2]==(uint8_t)fixed[i][1][b]);
        }
        CHECK(!rpc(&s,10,W32R_CLOSE,cv,"","",0,NULL,0,0));
        CHECK(!rpc(&s,10,W32R_OPEN,W32R_HKCU,"Software\\Vendor\\App","",0,NULL,0,0));app=r.key;
        CHECK(!get(&s,app,"Folder") && r.data_bytes==sizeof(opaque) && !memcmp(result+40,opaque,sizeof(opaque)));
        CHECK(!rpc(&s,10,W32R_CLOSE,app,"","",0,NULL,0,0));
        CHECK(!wr_select_profile(&s,"",""));CHECK(!wr_flush(&s));
        if(restart==1){wr_destroy(&s);start(&s,&d);s.compat_writer_pid=99;}
    }
    puts("PASS fx-layout registry: native projection of HKCU/HKLM Shell Folders and User Shell Folders, redirections and deletions kept, idempotent across restart");
    /* 4. A profile created on the native machine: complete native families. */
    CHECK(!wr_select_profile(&s,"Bob","/CiukiOS/Users/Bob"));
    for(unsigned u=0;u<2;u++) {
        for(unsigned i=0;i<sizeof(personal)/sizeof(*personal);i++) {
            snprintf(expected,sizeof(expected),"%s%s",u?"%USERPROFILE%":"C:\\CiukiOS\\Users\\Bob",personal[i].native);
            folder_value(&s,W32R_HKCU,(int)u,personal[i].name,u?2:1,expected);
        }
        snprintf(expected,sizeof(expected),"%s\\NetHood",u?"%USERPROFILE%":"C:\\CiukiOS\\Users\\Bob");
        folder_value(&s,W32R_HKCU,(int)u,"NetHood",u?2:1,expected);
        snprintf(expected,sizeof(expected),"%s\\Pictures",u?"%USERPROFILE%":"C:\\CiukiOS\\Users\\Bob");
        folder_value(&s,W32R_HKCU,(int)u,"My Pictures",u?2:1,expected);
    }
    CHECK(!wr_select_profile(&s,"",""));CHECK(!wr_flush(&s));
    /* 4b. fx-scinst: "Shell Folders" values the reused shell32 wrote before
     *     Wine patch 0049 (its own default profile tree C:\users\<name>, the
     *     name possibly empty, and C:\users\Public) are repaired at the next
     *     logon; a redirection of another shape and "User Shell Folders" stay. */
    CHECK(!wr_select_profile(&s,"Bob","/CiukiOS/Users/Bob"));
    folder_set(&s,W32R_HKCU,0,"Desktop","C:\\users\\Bob\\Desktop");
    folder_set(&s,W32R_HKCU,0,"Personal","C:\\users\\Documents");
    folder_set(&s,W32R_HKCU,0,"Favorites","C:\\users\\Bob\\Elsewhere");
    folder_set(&s,W32R_HKLM,0,"Common Desktop","C:\\users\\Public\\Desktop");
    CHECK(!wr_select_profile(&s,"",""));CHECK(!wr_flush(&s));
    CHECK(!wr_select_profile(&s,"Bob","/CiukiOS/Users/Bob"));
    folder_value(&s,W32R_HKCU,0,"Desktop",1,"C:\\CiukiOS\\Users\\Bob\\Desktop");
    folder_value(&s,W32R_HKCU,0,"Personal",1,"C:\\CiukiOS\\Users\\Bob\\Documents");
    folder_value(&s,W32R_HKCU,0,"Favorites",1,"C:\\users\\Bob\\Elsewhere");
    folder_value(&s,W32R_HKCU,1,"Desktop",2,"%USERPROFILE%\\Desktop");
    folder_value(&s,W32R_HKLM,0,"Common Desktop",1,"C:\\CiukiOS\\Shared\\Desktop");
    folder_value(&s,W32R_HKLM,1,"Common Desktop",2,"%ALLUSERSPROFILE%\\Desktop");
    folder_set(&s,W32R_HKCU,0,"Favorites","C:\\CiukiOS\\Users\\Bob\\Favorites");
    CHECK(!wr_select_profile(&s,"",""));CHECK(!wr_flush(&s));
    puts("PASS fx-scinst registry: Shell Folders values of the reused shell's former profile tree repaired at logon");
    /* 5. Inverse migration (rollback to layout 0): managed native values
     *    return to the layout-0 defaults, the rest is kept. */
    move_file(&d,"/CiukiOS/Users/Alice/USER.CRG.0","/Windows/Profiles/u00000001/USER.CRG.0");
    move_file(&d,"/CiukiOS/Users/Alice/USER.CRG.1","/Windows/Profiles/u00000001/USER.CRG.1");
    CHECK(!wr_select_profile(&s,"Alice","/Windows/Profiles/u00000001"));
    for(unsigned u=0;u<2;u++) {
        for(unsigned i=0;i<sizeof(personal)/sizeof(*personal);i++) {
            snprintf(expected,sizeof(expected),"C:\\Windows\\Profiles\\u00000001%s",personal[i].legacy);
            if(!u && !strcmp(personal[i].name,"Personal"))folder_value(&s,W32R_HKCU,0,"Personal",1,"E:\\Docs");
            else if(!u && !strcmp(personal[i].name,"Cache"))folder_value(&s,W32R_HKCU,0,"Cache",1,NULL);
            else if(u && !strcmp(personal[i].name,"History"))folder_value(&s,W32R_HKCU,1,"History",1,"C:\\Windows\\Profiles\\u00000001\\Elsewhere");
            else folder_value(&s,W32R_HKCU,(int)u,personal[i].name,1,expected);
        }
        for(unsigned i=0;i<sizeof(common)/sizeof(*common);i++) {
            if(!u && !strcmp(common[i].name,"Common Documents"))folder_value(&s,W32R_HKLM,0,common[i].name,1,"E:\\Shared");
            else if(u && !strcmp(common[i].name,"Common Startup"))folder_value(&s,W32R_HKLM,1,common[i].name,1,NULL);
            else folder_value(&s,W32R_HKLM,(int)u,common[i].name,1,common[i].legacy);
        }
    }
    CHECK(!wr_select_profile(&s,"",""));
    /* 6. The SYSTEM broker keeps a bound user's keys below the account SID
     *    instead of .DEFAULT (apps/registry/broker.c rb_bind_hive renames the
     *    branch after selection). The projection follows the hive's branch. */
    CHECK(!wr_select_profile(&s,"Carol","/Windows/Profiles/u000003ea"));
    struct wr_key *branch=wr_child(&s,s.roots[1],".DEFAULT");CHECK(branch);
    static const char sid[]="S-1-5-21-1-2-3-1002";unsigned depth=0;
    for(struct wr_key *k=s.keys;k;k=k->next){struct wr_key *p=k;while(p&&p!=branch)p=p->parent;if(p)depth++;}
    size_t old_name=strlen(branch->name);free(branch->name);branch->name=strdup(sid);CHECK(branch->name);
    s.hive[1].text+=depth*(strlen(sid)-old_name);s.hive[1].dirty=1;
    CHECK(!wr_select_profile(&s,"",""));CHECK(!wr_flush(&s));
    move_file(&d,"/Windows/Profiles/u000003ea/USER.CRG.0","/CiukiOS/Users/Carol/USER.CRG.0");
    move_file(&d,"/Windows/Profiles/u000003ea/USER.CRG.1","/CiukiOS/Users/Carol/USER.CRG.1");
    CHECK(!wr_select_profile(&s,"Carol","/CiukiOS/Users/Carol"));
    CHECK(!wr_child(&s,s.roots[1],".DEFAULT"));
    for(unsigned u=0;u<2;u++) {
        char path[200];snprintf(path,sizeof(path),"%s\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\%sShell Folders",sid,u?"User ":"");
        struct wr_key *folders=wr_walk(&s,1,path);CHECK(folders);
        for(unsigned i=0;i<sizeof(personal)/sizeof(*personal);i++) {
            snprintf(expected,sizeof(expected),"%s%s",u?"%USERPROFILE%":"C:\\CiukiOS\\Users\\Carol",personal[i].native);
            struct wr_value *v=folders->values;while(v&&!wr_equal(v->name,personal[i].name))v=v->next;
            CHECK(v && v->type==(u?2u:1u) && v->bytes==(strlen(expected)+1)*2);
            for(unsigned b=0;b<v->bytes/2;b++)CHECK(v->data[b*2]==(uint8_t)expected[b] && !v->data[b*2+1]);
        }
    }
    CHECK(!wr_select_profile(&s,"",""));
    wr_destroy(&s);clear(&d);current=NULL;
    puts("PASS fx-layout registry: new native profile families, inverse projection back to layout 0, SID-named broker branch");
}
static uint32_t desktop_icons_exchange(const void *input,uint32_t n,void *output,uint32_t cap,uint32_t *used)
{
    size_t bytes=0; uint32_t e=wr_dispatch(current,10,input,n,output,cap,&bytes);
    *used=(uint32_t)bytes; return e;
}
static void desktop_icons_case(void)
{
    struct disk disk={0}; struct wr_server server; start(&server,&disk);
    CHECK(!wr_select_profile(&server,"Alice","/Windows/Profiles/u00000001"));
    int hidden[CFG_SYSTEM_ICONS]={1,0,1,0,1};
    CHECK(!cfg_icons_registry(hidden,desktop_icons_exchange,1)); CHECK(!server.handles);
    memset(hidden,0,sizeof(hidden)); CHECK(!cfg_icons_registry(hidden,desktop_icons_exchange,0));
    CHECK(hidden[0] && !hidden[1] && hidden[2] && !hidden[3] && hidden[4]); CHECK(!server.handles);
    CHECK(!wr_select_profile(&server,"Bob","/Windows/Profiles/u00000002"));
    memset(hidden,0,sizeof(hidden)); CHECK(!cfg_icons_registry(hidden,desktop_icons_exchange,0));
    for(unsigned i=0;i<CFG_SYSTEM_ICONS;i++) CHECK(!hidden[i]);
    hidden[1]=hidden[3]=1; CHECK(!cfg_icons_registry(hidden,desktop_icons_exchange,1));
    CHECK(!wr_select_profile(&server,"Alice","/Windows/Profiles/u00000001"));
    memset(hidden,0,sizeof(hidden)); CHECK(!cfg_icons_registry(hidden,desktop_icons_exchange,0));
    CHECK(hidden[0] && !hidden[1] && hidden[2] && !hidden[3] && hidden[4]); CHECK(!server.handles);
    wr_destroy(&server); clear(&disk); current=NULL;
    puts("PASS fx-cxdeskicons production broker: real DWORD requests, both branches and independent HKCU profiles");
}
int main(int argc,char **argv)
{
    CHECK(argc>=2);
    if(!strcmp(argv[1],"desktop-icons")) { desktop_icons_case(); return 0; }
    if(!strcmp(argv[1],"iso")) { iso_component(); return 0; }
    if(!strcmp(argv[1],"users")){user_profiles();layout_projection();}else if(!strcmp(argv[1],"compat"))compatibility();else if(!strcmp(argv[1],"basics"))basics();else if(!strcmp(argv[1],"limits"))limits();else if(!strcmp(argv[1],"faults"))faults();
    else if(!strcmp(argv[1],"lifecycle")){lifecycle();reconciliation();batch_reconciliation();component_upgrade();ole_component();shell_component();ie_component();regfile_component();update_component();facts_component();directx_component();crypto_component();dx81_component();default_deletions();}else if(!strcmp(argv[1],"concurrent"))concurrent();else if(!strcmp(argv[1],"malformed"))malformed();
    else if(!strcmp(argv[1],"version")){CHECK(argc==3);version_tests(argv[2]);}else if(!strcmp(argv[1],"lz")){CHECK(argc==3);lz_tests(argv[2]);version16_tests(argv[2]);}else if(!strcmp(argv[1],"upper")){upper_registry();upper_security();}else if(!strcmp(argv[1],"handle-delete"))handle_deletion();else if(!strcmp(argv[1],"create-under-read-handle"))create_under_read_handle();else if(!strcmp(argv[1],"subkey-delete"))subkey_delete_target_access();else if(!strcmp(argv[1],"separator-delete"))separator_only_delete();else if(!strcmp(argv[1],"cd-enum"))cd_enum();else if(!strcmp(argv[1],"xp-access"))xp_access();else if(!strcmp(argv[1],"lazy-directory"))lazy_directory();else if(!strcmp(argv[1],"window-tree"))window_tree();else if(!strcmp(argv[1],"atom-journal"))atom_journal();else if(!strcmp(argv[1],"atom-crash")){CHECK(argc==3);atom_process_crash(argv[2]);}else CHECK(0);
    printf("w32srv %s checks=%u PASS\n",argv[1],checks);return 0;
}
