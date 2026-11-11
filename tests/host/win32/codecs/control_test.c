/* Actual codec managers + authored DLL/Drivers32 peer. Each request runs in
 * a fresh child, just as the native panel launches one private PE helper.
 * The registry and captured driver messages survive in shared host memory.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "codec.h"
#include "../../../../apps/control/codecs.h"
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
struct value {unsigned key;char alias[256],path[260];uint32_t type,bytes;};
struct ini_value {char alias[256],path[300];};
struct fixture {struct value values[128];char key_path[64][512];unsigned key_live[64];struct ini_value ini[32];unsigned ini_count,ini_error,manager_foreign,fail_set_after,fail_flush_after,fail_profile_writes,partial_profile_writes,install_store_checks,quoted_loads,long_loads,reject_audio_close,freed_refused_audio,race_create;unsigned count,config_audio,config_video,control_opens,control_closes,fail_close,installs,removes,flushes,fail_flush,cancel,install_restart;uintptr_t refused_control;struct cpc_result result;};
static struct fixture *f;
static int key_index(uint32_t key){assert(key>=11 && key<75 && f->key_live[key-11]);return (int)key-11;}
static struct value *value(uint32_t key,const char *alias){unsigned k=(unsigned)key_index(key);for(unsigned i=0;i<f->count;i++)if(f->values[i].key==k && !strcasecmp(f->values[i].alias,alias))return &f->values[i];return 0;}
static int key_find(const char *path){for(unsigned i=0;i<64;i++)if(f->key_live[i] && !strcasecmp(path,f->key_path[i]))return (int)i;return -1;}
static int key_make(const char *path){int at=key_find(path);if(at>=0)return at;for(unsigned i=0;i<64;i++)if(!f->key_live[i]){f->key_live[i]=1;snprintf(f->key_path[i],512,"%s",path);return (int)i;}assert(!"registry fixture capacity");return -1;}
int32_t W32API RegOpenKeyExA(uint32_t root,const char *path,uint32_t options,uint32_t access,uint32_t *out){assert(root==0x80000002u && !options && access);int k=key_find(path);if(k<0)return 2;*out=11+(unsigned)k;return 0;}
int32_t W32API RegCreateKeyExA(uint32_t root,const char *path,uint32_t reserved,char *cls,uint32_t options,uint32_t access,void *security,uint32_t *out,uint32_t *disp){
    assert(!reserved && !cls && !security);
    if(f->race_create && strstr(path,"MediaResources") && strstr(path,"msacm.ciuki000")){
        f->race_create=0;int k=key_make(path);struct value *v=&f->values[f->count++];v->key=(unsigned)k;strcpy(v->alias,"Driver");strcpy(v->path,"vendor.acm");v->type=1;v->bytes=11;
        v=&f->values[f->count++];v->key=(unsigned)k;strcpy(v->alias,"Tuning");memcpy(v->path,"abcd",4);v->type=3;v->bytes=4;
    }
    int existed=key_find(path)>=0;char parent[512];snprintf(parent,sizeof(parent),"%s",path);
    for(char *p=parent;*p;p++)if(*p=='\\'){*p=0;key_make(parent);*p='\\';}key_make(path);
    if(disp)*disp=existed?2:1;return RegOpenKeyExA(root,path,options,access,out);
}
int32_t W32API RegQueryValueExA(uint32_t key,const char *alias,uint32_t *reserved,uint32_t *type,void *data,uint32_t *bytes){assert(!reserved && bytes);struct value *v=value(key,alias);if(!v)return 2;unsigned n=v->bytes;if(type)*type=v->type;if(data){if(*bytes<n){*bytes=n;return 234;}memcpy(data,v->path,n);}*bytes=n;return 0;}
int32_t W32API RegEnumValueA(uint32_t key,uint32_t index,char *name,uint32_t *names,uint32_t *reserved,uint32_t *type,void *data,uint32_t *bytes){assert(!reserved);unsigned k=(unsigned)key_index(key);struct value *v=0;for(unsigned i=0;i<f->count;i++)if(f->values[i].key==k){if(!index--){v=&f->values[i];break;}}if(!v)return 259;unsigned n=(unsigned)strlen(v->alias);if(*names<=n){*names=n;return 234;}memcpy(name,v->alias,n+1);*names=n;return RegQueryValueExA(key,v->alias,0,type,data,bytes);}
int32_t W32API RegSetValueExA(uint32_t key,const char *alias,uint32_t reserved,uint32_t type,const void *data,uint32_t bytes){assert(!reserved && bytes<=260);if(f->fail_set_after && !--f->fail_set_after)return 5;struct value *v=value(key,alias);if(!v){assert(f->count<128);v=&f->values[f->count++];v->key=(unsigned)key_index(key);snprintf(v->alias,sizeof(v->alias),"%s",alias);}memcpy(v->path,data,bytes);v->bytes=bytes;v->type=type;return 0;}
int32_t W32API RegDeleteValueA(uint32_t key,const char *alias){struct value *v=value(key,alias);if(!v)return 2;unsigned n=(unsigned)(v-f->values);memmove(v,v+1,(f->count-n-1)*sizeof(*v));f->count--;return 0;}
int32_t W32API RegFlushKey(uint32_t key){key_index(key);f->flushes++;if(f->fail_flush_after && !--f->fail_flush_after)return 5;if(f->fail_flush){f->fail_flush--;return 5;}return 0;}
int32_t W32API RegCloseKey(uint32_t key){key_index(key);return 0;}
static int32_t W32API dynamic_open(uintptr_t root,const char *path,uint32_t options,uint32_t access,uintptr_t *out){uint32_t key=0;int e=RegOpenKeyExA((uint32_t)root,path,options,access,&key);*out=key;return e;}
static int32_t W32API dynamic_query(uintptr_t key,const char *name,uint32_t *reserved,uint32_t *type,uint8_t *data,uint32_t *bytes){return RegQueryValueExA((uint32_t)key,name,reserved,type,data,bytes);}
static int32_t W32API dynamic_enum(uintptr_t key,uint32_t index,char *name,uint32_t *names,uint32_t *reserved,uint32_t *type,uint8_t *data,uint32_t *bytes){return RegEnumValueA((uint32_t)key,index,name,names,reserved,type,data,bytes);}
static int32_t W32API dynamic_close(uintptr_t key){return RegCloseKey((uint32_t)key);}
static int32_t W32API dynamic_keys(uintptr_t key,uint32_t index,char *name,uint32_t *count,void *reserved,char *cls,uint32_t *classes,void *time){
    (void)cls;(void)classes;(void)time;assert(!reserved);const char *parent=f->key_path[key_index((uint32_t)key)];unsigned n=(unsigned)strlen(parent);
    for(unsigned i=0;i<64;i++)if(f->key_live[i] && !strncasecmp(f->key_path[i],parent,n) && f->key_path[i][n]=='\\'){
        const char *child=f->key_path[i]+n+1;if(strchr(child,'\\'))continue;if(index--)continue;unsigned size=(unsigned)strlen(child);if(size>=*count){*count=size;return 234;}memcpy(name,child,size+1);*count=size;return 0;
    }
    return 259;
}
static int32_t W32API dynamic_create(uintptr_t root,const char *path,uint32_t reserved,char *cls,uint32_t options,uint32_t access,void *security,uintptr_t *out,uint32_t *disp){uint32_t key=0;int e=RegCreateKeyExA((uint32_t)root,path,reserved,cls,options,access,security,&key,disp);*out=key;return e;}
static int32_t W32API dynamic_set(uintptr_t key,const char *name,uint32_t reserved,uint32_t type,const uint8_t *data,uint32_t bytes){return RegSetValueExA((uint32_t)key,name,reserved,type,data,bytes);}
static int32_t W32API dynamic_erase_value(uintptr_t key,const char *name){return RegDeleteValueA((uint32_t)key,name);}
static int32_t W32API dynamic_flush(uintptr_t key){return RegFlushKey((uint32_t)key);}
static int32_t W32API dynamic_erase(uintptr_t root,const char *path){
    assert(root==0x80000002u);int k=key_find(path);if(k<0)return 2;unsigned n=(unsigned)strlen(path);
    for(unsigned i=0;i<64;i++)if(f->key_live[i] && !strncasecmp(f->key_path[i],path,n) && f->key_path[i][n]=='\\')return 5;
    for(unsigned i=0;i<f->count;)if(f->values[i].key==(unsigned)k){memmove(&f->values[i],&f->values[i+1],(--f->count-i)*sizeof(f->values[0]));}else i++;
    f->key_live[k]=0;return 0;
}
static int ini_index(const char *alias){for(unsigned i=0;i<f->ini_count;i++)if(!strcasecmp(alias,f->ini[i].alias))return (int)i;return -1;}
static uint32_t W32API profile_get(const char *section,const char *alias,const char *def,char *out,uint32_t cap,const char *file){assert(!strcasecmp(section,"drivers32") && !strcmp(file,"system.ini") && cap);int i=ini_index(alias);const char *p=i<0?def:f->ini[i].path;unsigned n=(unsigned)strlen(p);if(n>=2 && ((p[0]=='"' && p[n-1]=='"') || (p[0]=='\'' && p[n-1]=='\''))){p++;n-=2;}if(n>=cap)n=cap-1;memcpy(out,p,n);out[n]=0;return n;}
static uint32_t W32API profile_section(const char *section,char *out,uint32_t cap,const char *file){
    assert(!strcasecmp(section,"drivers32") && !strcmp(file,"system.ini"));memset(out,0,cap);
    if(f->ini_error==1)return cap-2;if(f->ini_error==2){memcpy(out,"bad-line",9);return 9;}
    unsigned at=0;for(unsigned i=0;i<f->ini_count;i++){unsigned n=(unsigned)strlen(f->ini[i].alias)+(unsigned)strlen(f->ini[i].path)+2;if(at+n+1>cap)return cap-2;snprintf(out+at,n,"%s=%s",f->ini[i].alias,f->ini[i].path);at+=n;}return at;
}
static int W32API profile_write(const char *section,const char *alias,const char *text,const char *file){assert(!strcasecmp(section,"drivers32") && !strcmp(file,"system.ini"));int fail=f->fail_profile_writes!=0;if(fail){f->fail_profile_writes--;if(!f->partial_profile_writes)return 0;f->partial_profile_writes--;}int i=ini_index(alias);if(!text){if(i>=0){memmove(&f->ini[i],&f->ini[i+1],(--f->ini_count-(unsigned)i)*sizeof(f->ini[0]));}return !fail;}if(i<0){assert(f->ini_count<32);i=(int)f->ini_count++;snprintf(f->ini[i].alias,256,"%s",alias);}snprintf(f->ini[i].path,sizeof(f->ini[i].path),"%s",text);return !fail;}
extern void *W32API GetProcessHeap(void);
extern void *W32API HeapAlloc(void *,uint32_t,uint32_t);
extern int W32API HeapFree(void *,uint32_t,void *);
void *W32API GetModuleHandleA(const char *name){return !strcmp(name,"kernel32.dll")?(void *)1:0;}
struct audio_details {uint32_t size,type,comp;uint16_t mid,pid;uint32_t acm,version,support,tags,filters;uintptr_t icon;WCHAR text[880];};
struct config {uint32_t size;const WCHAR *section,*alias;};
static int wide_equal(const WCHAR *a,const char *b){for(;*b;a++,b++)if(*a!=(unsigned char)*b)return 0;return !*a;}
static int wide_prefix(const WCHAR *a,const char *b){for(;*b;a++,b++)if(*a!=(unsigned char)*b)return 0;return 1;}
int W32API MultiByteToWideChar(uint32_t cp,uint32_t flags,const char *s,int bytes,WCHAR *out,int cap){assert(!cp && !flags && bytes==-1);unsigned n=(unsigned)strlen(s)+1;if(n>(unsigned)cap)return 0;for(unsigned i=0;i<n;i++)out[i]=(unsigned char)s[i];return (int)n;}
static void put(WCHAR *out,const char *s){while(*s)*out++=(unsigned char)*s++;*out=0;}
static intptr_t driver(int audio,uintptr_t id,uintptr_t handle,uint32_t msg,uintptr_t a,uintptr_t b){
    if(msg==1 || msg==2 || msg==5 || msg==6)return 1;
    if(msg==3){
        if(!audio && !b){f->control_opens++;return 44;}
        assert(b);const uint32_t *open=(void *)b;
        assert(open[0]>=36 && open[1]==(audio?CC_FOUR('a','u','d','c'):CC_FOUR('v','i','d','c')));
        return audio?42:43;
    }
    assert(id==(audio?42u:43u) || (!audio && id==44));
    if(msg==4){
        if(audio && f->reject_audio_close)return 0;
        if(id==44){
            if(f->fail_close){f->fail_close--;f->refused_control=handle;return 0;}
            if(f->refused_control){assert(f->refused_control==handle);f->refused_control=0;}
            f->control_closes++;
        }return 1;
    }
    if(msg==0x600a && audio){struct audio_details *d=(void *)a;assert(d->size>=sizeof(*d));d->type=CC_FOUR('a','u','d','c');d->support=1;d->tags=1;put(d->text,"Peer audio");put(d->text+32,"Authored external audio codec");return 0;}
    if(msg==0x5002 && !audio){struct cc_icinfo *d=(void *)a;assert(b==sizeof(*d));d->type=CC_FOUR('v','i','d','c');d->handler=CC_FOUR('T','E','S','T');put(d->name,"Peer video");put(d->description,"Authored external video codec");return sizeof(*d);}
    if(msg==8){assert(audio || id==44);return 1;}
    if(msg==7 && audio){struct config *c=(void *)b;assert(a==0x1234 && c->size==sizeof(*c) && wide_equal(c->section,"Drivers32") && wide_prefix(c->alias,"msacm."));f->config_audio++;return f->cancel?0:f->install_restart?2:1;}
    if(msg==7 && !audio){struct config *c=(void *)b;assert(id==44 && a==0x1234 && c->size==sizeof(*c) && wide_equal(c->section,"Drivers32") && wide_prefix(c->alias,"vidc."));f->config_video++;return f->cancel?0:f->install_restart?2:1;}
    if(msg==0x500a){assert(!"Control Panel must use system configuration, not an application's ICM state");}
    if(msg==9 || msg==10){assert(audio || id==44);struct config *c=(void *)b;assert(!a && wide_equal(c->section,"Drivers32"));if(msg==9 && (wide_prefix(c->alias,"msacm.ciuki") || wide_prefix(c->alias,"vidc.NEW1"))){
        char alias[256],path[260],full[512];unsigned i=0;for(;i<255 && c->alias[i];i++)alias[i]=(char)c->alias[i];alias[i]=0;
        assert(profile_get("drivers32",alias,"",path,sizeof(path),"system.ini") && !strcmp(path,audio?"peer.acm":"peer.dll"));
        snprintf(full,sizeof(full),"System\\CurrentControlSet\\Control\\MediaResources\\%s\\%s",audio?"acm":"icm",alias);uint32_t key=0;assert(!RegOpenKeyExA(0x80000002u,full,0,1,&key));
        struct value *driver=value(key,"Driver"),*description=value(key,"Description");assert(driver && description && !strcmp(driver->path,path) && description->path[0] && value(11,alias));f->install_store_checks++;
    }if(msg==9)f->installs++;else f->removes++;return f->cancel?0:f->install_restart?2:1;}
    return CC_NOTSUPPORTED;
}
static intptr_t W32API audio_peer(uintptr_t id,uintptr_t h,uint32_t m,uintptr_t a,uintptr_t b){return driver(1,id,h,m,a,b);}
static intptr_t W32API video_peer(uintptr_t id,uintptr_t h,uint32_t m,uintptr_t a,uintptr_t b){return driver(0,id,h,m,a,b);}
void *W32API LoadLibraryA(const char *name){if(!strcmp(name,"advapi32.dll"))return (void *)2;if(!strcmp(name,"peer.acm"))return (void *)3;if(!strcmp(name,"peer.dll"))return (void *)4;
    if(!strcmp(name,"C:\\Vendor Path\\peer.acm")){f->quoted_loads++;return (void *)3;}
    if(strlen(name)==259 && !strncmp(name,"C:\\long",7) && !strcmp(name+251,"peer.acm")){f->long_loads++;return (void *)3;}
    return 0;
}
void *W32API LoadLibraryW(const WCHAR *name){char a[260];unsigned i=0;for(;i<259 && name[i];i++)a[i]=(char)name[i];a[i]=0;return LoadLibraryA(a);}
void *W32API GetProcAddress(void *module,const char *name){
    if(module==(void *)3 || module==(void *)4){assert(!strcmp(name,"DriverProc"));return module==(void *)3?(void *)audio_peer:(void *)video_peer;}
    if(module==(void *)1){
        if(!strcmp(name,"GetPrivateProfileStringA"))return (void *)profile_get;if(!strcmp(name,"GetPrivateProfileSectionA"))return (void *)profile_section;if(!strcmp(name,"WritePrivateProfileStringA"))return (void *)profile_write;
        if(!strcmp(name,"GetProcessHeap"))return (void *)GetProcessHeap;if(!strcmp(name,"HeapAlloc"))return (void *)HeapAlloc;if(!strcmp(name,"HeapFree"))return (void *)HeapFree;return 0;
    }
    assert(module==(void *)2);
    if(!strcmp(name,"RegOpenKeyExA"))return (void *)dynamic_open;if(!strcmp(name,"RegQueryValueExA"))return (void *)dynamic_query;if(!strcmp(name,"RegEnumValueA"))return (void *)dynamic_enum;if(!strcmp(name,"RegCloseKey"))return (void *)dynamic_close;
    if(!strcmp(name,"RegEnumKeyExA"))return (void *)dynamic_keys;if(!strcmp(name,"RegCreateKeyExA"))return (void *)dynamic_create;if(!strcmp(name,"RegSetValueExA"))return (void *)dynamic_set;if(!strcmp(name,"RegFlushKey"))return (void *)dynamic_flush;if(!strcmp(name,"RegDeleteKeyA"))return (void *)dynamic_erase;if(!strcmp(name,"RegDeleteValueA"))return (void *)dynamic_erase_value;return 0;
}
int W32API FreeLibrary(void *m){assert(m==(void *)2 || m==(void *)3 || m==(void *)4);if(m==(void *)3 && f->reject_audio_close)f->freed_refused_audio++;return 1;}
extern uint32_t W32API acmDriverEnum(int(W32API *)(uintptr_t,uintptr_t,uint32_t),uintptr_t,uint32_t);
static int W32API count_global(uintptr_t id,uintptr_t ctx,uint32_t flags){(void)ctx;(void)flags;if(id&0x40000000u)f->manager_foreign++;return 1;}
static struct cpc_result *run(struct cpc_request q){static unsigned serial;q.version=1;q.serial=++serial;pid_t pid=fork();assert(pid>=0);if(!pid){cpc_execute(&q,&f->result,0x1234);f->manager_foreign=0;acmDriverEnum(count_global,0,0);_exit(0);}int status;assert(waitpid(pid,&status,0)==pid && WIFEXITED(status) && !WEXITSTATUS(status));return &f->result;}
static int present(const struct cpc_result *r,const char *alias){for(unsigned i=0;i<r->count;i++)if(!strcmp(r->rows[i].alias,alias))return 1;return 0;}
static struct cpc_row find(const struct cpc_result *r,const char *alias){for(unsigned i=0;i<r->count;i++)if(!strcmp(r->rows[i].alias,alias))return r->rows[i];assert(!"codec missing");return (struct cpc_row){0};}
static struct cpc_request request(unsigned operation,struct cpc_row row){return (struct cpc_request){.operation=operation,.kind=row.kind,.handler=row.handler,.identity=row.identity,.flags=row.flags};}
int main(void){
    setvbuf(stdout,NULL,_IONBF,0);
    f=mmap(0,sizeof(*f),PROT_READ|PROT_WRITE,MAP_ANONYMOUS|MAP_SHARED,-1,0);assert(f!=MAP_FAILED);
    key_make("Software\\Microsoft\\Windows\\CurrentVersion\\Drivers32");key_make("Software\\Microsoft\\Windows NT\\CurrentVersion\\Drivers32");
    RegSetValueExA(11,"msacm.peer",0,1,"peer.acm",9);RegSetValueExA(12,"msacm.peer",0,1,"peer.acm",9);
    RegSetValueExA(11,"vidc.TEST",0,1,"peer.dll",9);RegSetValueExA(11,"msacm.broken",0,1,"missing.dll",12);
    struct cpc_result *r=run((struct cpc_request){.operation=CPC_LIST});assert(!r->error && r->count==11); /* fx-bc-ax9: five stock ACM drivers */
    struct cpc_row audio=find(r,"msacm.peer"),video=find(r,"vidc.TEST"),broken=find(r,"msacm.broken");
    assert(audio.kind==CPC_AUDIO && (audio.flags&CPC_NTKEY) && (audio.flags&CPC_CONFIGURABLE) && !strcmp(audio.name,"Authored external audio codec"));
    assert(video.kind==CPC_VIDEO && (video.flags&CPC_CONFIGURABLE) && !strcmp(video.name,"Authored external video codec"));assert(broken.flags&CPC_BROKEN);
    assert(!run(request(CPC_CONFIGURE,audio))->error && f->config_audio==1);
    f->fail_close=1;assert(!run(request(CPC_CONFIGURE,video))->error && f->config_video==1 && !f->refused_control);
    f->cancel=1;assert(run(request(CPC_CONFIGURE,audio))->error==1223);f->cancel=0;
    f->install_restart=1;r=run(request(CPC_CONFIGURE,audio));assert(!r->error && (r->flags&CPC_RESTART));f->install_restart=0;
    struct cpc_request q={.operation=CPC_INSTALL,.kind=CPC_AUDIO};strcpy(q.text,"peer.acm");f->install_restart=1;
    r=run(q);assert(!r->error && r->count==1 && (r->flags&CPC_RESTART));struct cpc_row installed=r->rows[0];assert(!strcmp(installed.alias,"msacm.ciuki000") && value(11,installed.alias));
    assert(!run(request(CPC_CONFIGURE,installed))->error && f->config_audio==4);
    f->cancel=1;assert(run(request(CPC_REMOVE,installed))->error==1223 && value(11,installed.alias));f->cancel=0;
    assert(!run(request(CPC_REMOVE,installed))->error && !value(11,installed.alias));
    assert(run(request(CPC_CONFIGURE,installed))->error==2);
    f->fail_flush=1;r=run(q);assert(r->error==5 && !value(11,"msacm.ciuki000"));
    strcpy(q.text,"missing.dll");assert(run(q)->error==193 && !value(11,"msacm.ciuki000"));
    assert(!run(request(CPC_REMOVE,broken))->error && !value(11,"msacm.broken"));
    struct cpc_request vi={.operation=CPC_INSTALL,.kind=CPC_VIDEO,.handler=CC_FOUR('N','E','W','1')};strcpy(vi.text,"peer.dll");r=run(vi);assert(!r->error && value(11,"vidc.NEW1"));installed=r->rows[0];assert(run(vi)->error==183);assert(!run(request(CPC_CONFIGURE,installed))->error);assert(!run(request(CPC_REMOVE,installed))->error && !value(11,"vidc.NEW1"));
    assert(run((struct cpc_request){.operation=CPC_REMOVE,.kind=CPC_AUDIO,.flags=CPC_BUILTIN})->error==50);
    assert(run((struct cpc_request){.operation=99})->error==87);
    /* Full Win98 MAX_PATH survives the fixed 256+36 IPC fragments. */
    struct cpc_request large={.version=1,.operation=CPC_INSTALL,.serial=99,.kind=CPC_AUDIO},decoded;
    memset(large.text,'p',259);large.text[259]=0;memset(&decoded,0,sizeof(decoded));
    assert(cpc_request_fragment(&decoded,0,&large,256));
    assert(cpc_request_fragment(&decoded,1,(const unsigned char *)&large+256,36));
    assert(!memcmp(&decoded,&large,sizeof(large)) && strlen(decoded.text)==259);
    assert(!cpc_request_fragment(&decoded,0,&large,255) && !cpc_request_fragment(&decoded,1,&large,37) && !cpc_request_fragment(&decoded,2,&large,36));
    memset(large.text,'x',sizeof(large.text));assert(run(large)->error==87);
    char alias[200]="msacm.";memset(alias+6,'q',180);alias[186]=0;RegSetValueExA(11,alias,0,1,"missing.dll",12);
    r=run((struct cpc_request){.operation=CPC_LIST});int long_found=0;for(unsigned i=0;i<r->count;i++)if(!strncmp(r->rows[i].alias,"msacm.qqqq",10)){installed=r->rows[i];long_found=1;}assert(long_found && (installed.flags&CPC_TRUNCATED));assert(!run(request(CPC_REMOVE,installed))->error && !value(11,alias));
    /* Manual install publishes Win98's actual stores before DRV_INSTALL. */
    strcpy(q.text,"peer.acm");
    for(unsigned fail=1;fail<=3;fail++){
        f->fail_set_after=fail;r=run(q);assert(r->error==5 && !value(11,"msacm.ciuki000") && ini_index("msacm.ciuki000")<0);
        assert(key_find("System\\CurrentControlSet\\Control\\MediaResources\\acm\\msacm.ciuki000")<0);
    }
    for(unsigned fail=1;fail<=2;fail++){
        f->fail_flush_after=fail;r=run(q);assert(r->error==5 && !value(11,"msacm.ciuki000") && ini_index("msacm.ciuki000")<0);
    }
    f->fail_profile_writes=1;f->partial_profile_writes=1;r=run(q);assert(r->error==5 && ini_index("msacm.ciuki000")<0 && !value(11,"msacm.ciuki000"));
    f->cancel=1;r=run(q);assert(r->error==1223 && ini_index("msacm.ciuki000")<0 && !value(11,"msacm.ciuki000"));f->cancel=0;
    r=run(q);assert(!r->error && (r->flags&CPC_RESTART));installed=r->rows[0];assert((installed.flags>>CPC_LEGACY_SHIFT)==4 && ini_index(installed.alias)>=0);
    f->fail_profile_writes=1;f->partial_profile_writes=1;r=run(request(CPC_REMOVE,installed));assert(r->error==5 && ini_index(installed.alias)>=0 && value(11,installed.alias));
    f->fail_profile_writes=2;f->partial_profile_writes=1;r=run(request(CPC_REMOVE,installed));assert(r->error==CPC_RESTORE_FAILED && ini_index(installed.alias)<0 && value(11,installed.alias));
    assert(profile_write("drivers32",installed.alias,"peer.acm","system.ini"));assert(!run(request(CPC_REMOVE,installed))->error);
    assert(f->install_store_checks>=4);
    /* A refused temporary query CLOSE retains the FUNCTION DriverProc's
     * caller-owned DLL reference until this one-request helper exits. */
    f->reject_audio_close=1;unsigned released=f->freed_refused_audio;
    r=run(q);assert(r->error==193 && f->freed_refused_audio==released && ini_index("msacm.ciuki000")<0);f->reject_audio_close=0;
    /* Atomic create ownership prevents a raced installer from being
     * overwritten or erased by our failed transaction's rollback. */
    f->race_create=1;r=run(q);assert(r->error==183 && !f->race_create && ini_index("msacm.ciuki000")<0);
    const char *raced="System\\CurrentControlSet\\Control\\MediaResources\\acm\\msacm.ciuki000";uint32_t raced_key=0;
    assert(!RegOpenKeyExA(0x80000002u,raced,0,1,&raced_key));
    assert(!strcmp(value(raced_key,"Driver")->path,"vendor.acm") && value(raced_key,"Tuning")->type==3 && !memcmp(value(raced_key,"Tuning")->path,"abcd",4));
    assert(!dynamic_erase(0x80000002u,raced));
    /* Original Win9x INF UpdateInis + AddReg, not NT-only registration. */
    uint32_t key=0;const char *acm="System\\CurrentControlSet\\Control\\MediaResources\\acm\\msacm.inia";
    RegCreateKeyExA(0x80000002u,acm,0,0,0,0x20006,0,&key,0);RegSetValueExA(key,"Driver",0,1,"peer.acm",9);RegSetValueExA(key,"Description",0,1,"INI mirrored audio",19);
    profile_write("drivers32","msacm.inia","peer.acm","system.ini");
    RegSetValueExA(12,"msacm.inia",0,1,"missing.dll",12); /* Win98 INI wins over conflicting NT alias. */
    const char *media="System\\CurrentControlSet\\Control\\MediaResources\\acm\\msacm.media";
    RegCreateKeyExA(0x80000002u,media,0,0,0,0x20006,0,&key,0);RegSetValueExA(key,"Driver",0,1,"peer.acm",9);
    const char *vendor="System\\CurrentControlSet\\Control\\MediaResources\\acm\\msacm.media\\Private";
    RegCreateKeyExA(0x80000002u,vendor,0,0,0,0x20006,0,&key,0);RegSetValueExA(key,"Tuning",0,3,"1234",4);
    const char *msacm="System\\CurrentControlSet\\Control\\MediaResources\\msacm\\msacm.other";
    RegCreateKeyExA(0x80000002u,msacm,0,0,0,0x20006,0,&key,0);RegSetValueExA(key,"Driver",0,1,"peer.acm",9);
    const char *icm="System\\CurrentControlSet\\Control\\MediaResources\\icm\\vidc.MR98";
    RegCreateKeyExA(0x80000002u,icm,0,0,0,0x20006,0,&key,0);RegSetValueExA(key,"Driver",0,1,"peer.dll",9);
    profile_write("drivers32","vidc.INIV","peer.dll","system.ini");
    r=run((struct cpc_request){.operation=CPC_LIST});assert(!r->error && r->count==15 && f->manager_foreign==4);
    struct cpc_row ini=find(r,"msacm.inia"),mra=find(r,"msacm.media"),mrv=find(r,"vidc.MR98"),iniv=find(r,"vidc.INIV"),other=find(r,"msacm.other");
    assert((ini.flags>>CPC_LEGACY_SHIFT)==4 && (mra.flags>>CPC_LEGACY_SHIFT)==2 && (mrv.flags>>CPC_LEGACY_SHIFT)==3 && (other.flags>>CPC_LEGACY_SHIFT)==5);
    assert(!(ini.flags&CPC_BROKEN) && !(mra.flags&CPC_BROKEN) && !(mrv.flags&CPC_BROKEN) && !(iniv.flags&CPC_BROKEN));
    assert(!run(request(CPC_CONFIGURE,ini))->error && !run(request(CPC_CONFIGURE,mra))->error && !run(request(CPC_CONFIGURE,mrv))->error && !run(request(CPC_CONFIGURE,iniv))->error);
    f->fail_flush=1;assert(run(request(CPC_REMOVE,mra))->error==5 && key_find(media)>=0 && key_find(vendor)>=0);
    assert(!RegOpenKeyExA(0x80000002u,vendor,0,1,&key));struct value *private=value(key,"Tuning");assert(private && private->type==3 && private->bytes==4 && !memcmp(private->path,"1234",4));
    assert(!run(request(CPC_REMOVE,mra))->error && key_find(media)<0 && key_find(vendor)<0);
    assert(!run(request(CPC_REMOVE,ini))->error && ini_index("msacm.inia")<0 && key_find(acm)<0 && !value(12,"msacm.inia"));
    assert(!run(request(CPC_REMOVE,mrv))->error && key_find(icm)<0);
    assert(!run(request(CPC_REMOVE,iniv))->error && ini_index("vidc.INIV")<0);
    assert(!run(request(CPC_REMOVE,other))->error && key_find(msacm)<0);
    /* A truncated/malformed INI list is rejected before visiting its bytes. */
    f->ini_error=1;r=run((struct cpc_request){.operation=CPC_LIST});assert(r->error==234);f->ini_error=2;r=run((struct cpc_request){.operation=CPC_LIST});assert(r->error==13);f->ini_error=0;
    RegCreateKeyExA(0x80000002u,media,0,0,0,0x20006,0,&key,0);char malformed[8]={'p','e','e','r','.','a','c','m'};RegSetValueExA(key,"Driver",0,1,malformed,sizeof(malformed));
    r=run((struct cpc_request){.operation=CPC_LIST});assert(r->error==13);for(unsigned i=0;i<r->count;i++)assert(strcmp(r->rows[i].alias,"msacm.media"));
    assert(!dynamic_erase(0x80000002u,media));
    /* ProfileString strips matching quotes; Section retains raw quotes.
     * NAME metadata queries and global discovery must load identical paths. */
    assert(profile_write("drivers32","msacm.qdbl","\"C:\\Vendor Path\\peer.acm\"","system.ini"));
    assert(profile_write("drivers32","msacm.qsingle","'C:\\Vendor Path\\peer.acm'","system.ini"));
    char full_path[260],quoted_path[262];memset(full_path,'p',259);memcpy(full_path,"C:\\long",7);memcpy(full_path+251,"peer.acm",9);
    quoted_path[0]='"';memcpy(quoted_path+1,full_path,259);quoted_path[260]='"';quoted_path[261]=0;
    assert(profile_write("drivers32","msacm.qlong",quoted_path,"system.ini"));
    /* Distinct legal alias punctuation must never collide through OR32. */
    assert(profile_write("drivers32","msacm.[foo","peer.acm","system.ini"));
    assert(profile_write("drivers32","msacm.{foo","peer.acm","system.ini"));
    r=run((struct cpc_request){.operation=CPC_LIST});assert(!r->error && r->count==15 && f->manager_foreign==6 && f->quoted_loads>=4 && f->long_loads>=2);
    struct cpc_row quoted=find(r,"msacm.qdbl");assert(!(quoted.flags&CPC_BROKEN) && !(find(r,"msacm.qsingle").flags&CPC_BROKEN) && !(find(r,"msacm.qlong").flags&CPC_BROKEN));
    assert(present(r,"msacm.[foo") && present(r,"msacm.{foo"));
    f->fail_profile_writes=1;f->partial_profile_writes=1;assert(run(request(CPC_REMOVE,quoted))->error==5);
    assert(!strcmp(f->ini[ini_index("msacm.qdbl")].path,"\"C:\\Vendor Path\\peer.acm\""));
    /* INI presence remains authoritative when empty, oversized, or when
     * its preferred DLL fails to load. Older metadata/NT mappings cannot win. */
    const char *shadow="System\\CurrentControlSet\\Control\\MediaResources\\acm\\msacm.peer";
    RegCreateKeyExA(0x80000002u,shadow,0,0,0,0x20006,0,&key,0);RegSetValueExA(key,"Driver",0,1,"peer.acm",9);
    assert(profile_write("drivers32","msacm.peer","missing.dll","system.ini"));
    r=run((struct cpc_request){.operation=CPC_LIST});assert(!r->error && (find(r,"msacm.peer").flags&CPC_BROKEN) && f->manager_foreign==5);
    assert(profile_write("drivers32","msacm.peer","","system.ini"));
    r=run((struct cpc_request){.operation=CPC_LIST});assert(r->error==13 && !present(r,"msacm.peer") && f->manager_foreign==5);
    assert(profile_write("drivers32","msacm.peer","\"\"","system.ini"));
    r=run((struct cpc_request){.operation=CPC_LIST});assert(r->error==13 && !present(r,"msacm.peer") && f->manager_foreign==5);
    char oversized[280];memset(oversized,'p',sizeof(oversized)-1);oversized[sizeof(oversized)-1]=0;
    assert(profile_write("drivers32","msacm.peer",oversized,"system.ini"));
    r=run((struct cpc_request){.operation=CPC_LIST});assert(r->error==234 && !present(r,"msacm.peer") && f->manager_foreign==5);
    assert(profile_write("drivers32","msacm.peer",0,"system.ini") && !dynamic_erase(0x80000002u,shadow));
    r=run((struct cpc_request){.operation=CPC_LIST});assert(!r->error && f->manager_foreign==6);
    assert(f->control_opens && f->control_opens==f->control_closes);
    assert(f->installs>=3 && f->removes>=4 && f->flushes>=6);munmap(f,sizeof(*f));
    puts("PASS Control Panel codecs: actual ACM/ICM registry discovery, driver metadata/dialogs, audio/video install/remove, restart/cancel, durable rollback, quoted/MAX_PATH profiles, invalid-primary suppression, punctuation aliases, borrowed DLL safety, long-name identity, fresh owner processes");
    return 0;
}
