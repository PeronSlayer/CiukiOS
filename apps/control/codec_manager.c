/* Win98 Advanced Codecs: actual ACM/ICM drivers and Windows Drivers32 values.
 * No native registry, PE loader or driver callback lives in Control Panel.
 * SPDX-License-Identifier: MIT */
#include <w32/base.h>
#include "codecs.h"
#define FOUR(a,b,c,d) ((uint32_t)(a)|((uint32_t)(b)<<8)|((uint32_t)(c)<<16)|((uint32_t)(d)<<24))
#define AUDC FOUR('a','u','d','c')
#define VIDC FOUR('v','i','d','c')
struct cpc_acm_details {
    uint32_t size,type,comp;uint16_t mid,pid;
    uint32_t acm,version,support,tags,filters;uintptr_t icon;
    char text[880];
};
struct cpc_icinfo { uint32_t size,type,handler,flags,version,icm_version; WCHAR name[16],description[128],driver[128]; };
struct cpc_drvconfig { uint32_t size;const WCHAR *section,*alias; };
extern int W32API MultiByteToWideChar(uint32_t,uint32_t,const char *,int,WCHAR *,int);
extern uint32_t W32API acmDriverEnum(int(W32API *)(uintptr_t,uintptr_t,uint32_t),uintptr_t,uint32_t);
extern uint32_t W32API acmDriverDetailsA(uintptr_t,struct cpc_acm_details *,uint32_t);
extern uint32_t W32API acmDriverAddA(uintptr_t *,void *,uintptr_t,uint32_t,uint32_t);
extern uint32_t W32API acmDriverRemove(uintptr_t,uint32_t);
extern intptr_t W32API acmDriverMessage(uintptr_t,uint32_t,uintptr_t,uintptr_t);
extern int W32API ICInfo(uint32_t,uint32_t,struct cpc_icinfo *);
extern uintptr_t W32API ICOpen(uint32_t,uint32_t,uint32_t);
extern int32_t W32API ICGetInfo(uintptr_t,struct cpc_icinfo *,uint32_t);
extern intptr_t W32API ICSendMessage(uintptr_t,uint32_t,uintptr_t,uintptr_t);
extern int32_t W32API ICClose(uintptr_t);
extern int W32API ICInstall(uint32_t,uint32_t,uintptr_t,const char *,uint32_t);
extern int W32API ICRemove(uint32_t,uint32_t,uint32_t);
extern void *W32API GetModuleHandleA(const char *);
extern void *W32API LoadLibraryA(const char *);
extern void *W32API GetProcAddress(void *,const char *);
extern int W32API FreeLibrary(void *);
extern int32_t W32API RegOpenKeyExA(uint32_t,const char *,uint32_t,uint32_t,uint32_t *);
extern int32_t W32API RegCreateKeyExA(uint32_t,const char *,uint32_t,char *,uint32_t,uint32_t,void *,uint32_t *,uint32_t *);
extern int32_t W32API RegEnumValueA(uint32_t,uint32_t,char *,uint32_t *,uint32_t *,uint32_t *,void *,uint32_t *);
extern int32_t W32API RegQueryValueExA(uint32_t,const char *,uint32_t *,uint32_t *,void *,uint32_t *);
extern int32_t W32API RegSetValueExA(uint32_t,const char *,uint32_t,uint32_t,const void *,uint32_t);
extern int32_t W32API RegDeleteValueA(uint32_t,const char *);
extern int32_t W32API RegFlushKey(uint32_t);
extern int32_t W32API RegCloseKey(uint32_t);
#include "../../sdk/win32/codecs/registration.h"
static char catalog_aliases[CPC_MAX][256];
static const char *const keys[]={"Software\\Microsoft\\Windows\\CurrentVersion\\Drivers32","Software\\Microsoft\\Windows NT\\CurrentVersion\\Drivers32"};
static void zero(void *p,unsigned n){unsigned char *d=p;for(unsigned i=0;i<n;i++)d[i]=0;}
static unsigned length(const char *s,unsigned cap){unsigned n=0;while(n<cap && s[n])n++;return n;}
static unsigned copy(char *d,unsigned cap,const char *s){unsigned n=length(s,4096);unsigned k=n<cap-1?n:cap-1;for(unsigned i=0;i<k;i++)d[i]=s[i];d[k]=0;return n>=cap;}
static void wide(char *d,unsigned cap,const WCHAR *s,unsigned n){unsigned i=0;for(;i+1<cap && i<n && s[i];i++)d[i]=s[i]<128?(char)s[i]:'?';d[i]=0;}
static uint32_t identity(const char *alias,unsigned key){uint32_t h=2166136261u^(key+1);for(;*alias;alias++)h=(h^(unsigned char)*alias)*16777619u;return h?h:1;}
static unsigned kind(const char *a,uint32_t *handler){
    static const char audio[]="msacm.",video[]="vidc.";unsigned i;
    for(i=0;i<6;i++)if(!a[i] || (a[i]|32)!=audio[i])break;
    if(i==6 && a[6])return CPC_AUDIO;
    for(i=0;i<5;i++)if(!a[i] || (a[i]|32)!=video[i])break;
    if(i!=5 || length(a,10)!=9)return 0;
    *handler=FOUR(a[5],a[6],a[7],a[8]);return CPC_VIDEO;
}
static int catalog_has(const struct cpc_result *r,const char *alias){
    for(unsigned i=0;i<r->count;i++)if(catalog_aliases[i][0] && cl_equal(catalog_aliases[i],alias))return 1;return 0;
}
struct legacy_lookup {const struct cpc_request *q;char *alias,*path;unsigned found,source;};
static void legacy_find(void *arg,unsigned source,const char *alias,const char *path,const char *description){
    (void)description;struct legacy_lookup *v=arg;uint32_t h=0;unsigned k=kind(alias,&h);
    if(source!=v->source || k!=v->q->kind || (k==CPC_VIDEO && h!=v->q->handler) || identity(alias,source)!=v->q->identity)return;
    if(v->found && cl_equal(v->alias,alias))return; /* INI + metadata mirror */
    if(++v->found==1){copy(v->alias,256,alias);copy(v->path,260,path);}
}
static struct cpc_row *append(struct cpc_result *r,const struct cpc_request *q){
    if(r->count==CPC_MAX){r->error=234;return 0;}
    struct cpc_row *v=&r->rows[r->count++];zero(v,sizeof(*v));v->version=1;v->serial=q->serial;return v;
}
static void audio_details(struct cpc_row *row,uintptr_t id){
    struct cpc_acm_details d;zero(&d,sizeof(d));d.size=sizeof(d);
    if(acmDriverDetailsA(id,&d,0)){row->flags|=CPC_BROKEN;return;}
    d.text[31]=0;d.text[159]=0;
    if(copy(row->name,sizeof(row->name),d.text[32]?d.text+32:d.text))row->flags|=CPC_TRUNCATED;
    if(!(row->flags&CPC_BUILTIN) && acmDriverMessage(id,8,0,0)>0)row->flags|=CPC_CONFIGURABLE;
}
static void video_details(struct cpc_row *row,uintptr_t h){
    struct cpc_icinfo d;zero(&d,sizeof(d));d.size=sizeof(d);
    if(ICGetInfo(h,&d,sizeof(d))<=0){row->flags|=CPC_BROKEN;return;}
    wide(row->name,sizeof(row->name),d.description[0]?d.description:d.name,d.description[0]?128:16);
}
struct builtin_context {const struct cpc_request *q;struct cpc_result *r;};
static int W32API builtin_audio(uintptr_t id,uintptr_t arg,uint32_t flags){
    (void)flags;if(id&0x40000000u)return 1;
    struct builtin_context *c=(void *)arg;struct cpc_row *row=append(c->r,c->q);if(!row)return 0;
    row->kind=CPC_AUDIO;row->handler=(uint32_t)id;row->flags=CPC_BUILTIN;
    audio_details(row,id);copy(row->path,sizeof(row->path),"msacm32.dll");return 1;
}
/* Return actual full registry names to the manager. Wire labels are display
 * only; operations re-resolve the value and reject ambiguous identity hashes. */
static int lookup(const struct cpc_request *q,char alias[256],char path[260],unsigned *which){
    unsigned legacy=(q->flags&CPC_LEGACY_MASK)>>CPC_LEGACY_SHIFT;
    if(legacy){
        if(legacy<CL_ACM || legacy>CL_MSACM)return 87;
        struct cl_api a;cl_init(&a);struct legacy_lookup v={q,alias,path,0,legacy};cl_visit(&a,legacy_find,&v);cl_finish(&a);
        if(v.found!=1)return v.found?87:2;*which=legacy;return 0;
    }
    int found=0;unsigned wanted=(q->flags&CPC_NTKEY)?1:0;uint32_t key;
    if(RegOpenKeyExA(0x80000002u,keys[wanted],0,0x20019,&key))return 2;
    for(unsigned i=0;i<256;i++){
        char a[256],p[260];uint32_t na=sizeof(a),np=sizeof(p),type=0;
        int e=RegEnumValueA(key,i,a,&na,0,&type,p,&np);if(e==259)break;if(e || type!=1 || !na || na>=sizeof(a) || np<2 || np>sizeof(p) || p[np-1])continue;
        a[na]=0;p[np-1]=0;uint32_t h=0;unsigned k=kind(a,&h);
        if(k!=q->kind || (k==CPC_VIDEO && h!=q->handler) || identity(a,wanted)!=q->identity)continue;
        if(++found>1){RegCloseKey(key);return 87;}
        copy(alias,256,a);copy(path,260,p);*which=wanted;
    }
    RegCloseKey(key);
    if(found){char active[260];if(cl_lookup(alias,active))return 2;} /* a new Win98 registration supersedes this stale compatibility row */
    return found?0:2;
}
/* The Win95 DDK's Control Panel open is DRV_OPEN(NULL), followed by
 * DRV_QUERYCONFIGURE/DRV_CONFIGURE. ICM_CONFIGURE belongs to an application's
 * compressor instance and must not stand in for system driver settings. */
typedef intptr_t (W32API *cpc_driver_proc)(uintptr_t,uintptr_t,uint32_t,uintptr_t,uintptr_t);
struct cpc_control_driver {void *module;cpc_driver_proc proc;uintptr_t id;};
/* HDRVR is passed into foreign code. A refused close keeps this exact record
 * and module alive until a later retry or the private helper process exits. */
static struct cpc_control_driver control_records[CPC_MAX];
static int control_close(struct cpc_control_driver *d){
    if(!d)return 1;
    if(d->id && !d->proc(d->id,(uintptr_t)d,4,0,0))return 0;
    if(d->proc){d->proc(0,0,5,0,0);d->proc(0,0,6,0,0);}
    if(d->module)FreeLibrary(d->module);zero(d,sizeof(*d));return 1;
}
static int control_open(struct cpc_control_driver **out,const char *path){
    struct cpc_control_driver *d=0;*out=0;
    for(unsigned i=0;i<CPC_MAX;i++)if(!control_records[i].module){d=&control_records[i];break;}
    if(!d)return 8;
    d->module=LoadLibraryA(path);if(!d->module)return 193;
    d->proc=(cpc_driver_proc)GetProcAddress(d->module,"DriverProc");
    if(!d->proc){FreeLibrary(d->module);zero(d,sizeof(*d));return 193;}
    if(!d->proc(0,0,1,0,0)){FreeLibrary(d->module);zero(d,sizeof(*d));return 193;}
    d->proc(0,0,2,0,0);d->id=d->proc(0,(uintptr_t)d,3,0,0);
    if(!d->id){control_close(d);return 193;}*out=d;return 0;
}
static intptr_t control_message(struct cpc_control_driver *d,uint32_t message,uintptr_t a,uintptr_t b){return d->proc(d->id,(uintptr_t)d,message,a,b);}
static int video_builtin(uint32_t h){h|=0x20202020u;return h==FOUR('m','r','l','e') || h==FOUR('m','s','v','c') || h==FOUR('c','v','i','d');}
static void describe_installed(struct cpc_row *v,const char *alias,const char *path){
    if(v->kind==CPC_AUDIO){uintptr_t id=0;if(acmDriverAddA(&id,0,(uintptr_t)alias,0,1))v->flags|=CPC_BROKEN;else{audio_details(v,id);acmDriverRemove(id,0);}}
        else{
            uintptr_t id=ICOpen(VIDC,v->handler,2);
            if(!id)v->flags|=CPC_BROKEN;
            else{
                video_details(v,id);ICClose(id);
                if(video_builtin(v->handler))v->flags|=CPC_BUILTIN;
                else{
                    /* Release the manager's idle provider before acquiring a
                     * control instance: one LOAD/ENABLE owner per DLL. */
                    ICRemove(VIDC,v->handler,0);
                    struct cpc_control_driver *control=0;
                    if(!control_open(&control,path)){
                        if(control_message(control,8,0,0)>0)v->flags|=CPC_CONFIGURABLE;
                        control_close(control);
                    }
                }
            }
        }
}
static void installed(const struct cpc_request *q,struct cpc_result *r,unsigned which){
    uint32_t key;if(RegOpenKeyExA(0x80000002u,keys[which],0,0x20019,&key))return;
    for(unsigned i=0;i<256;i++){
        char alias[256],path[260];uint32_t na=sizeof(alias),np=sizeof(path),type=0;
        int e=RegEnumValueA(key,i,alias,&na,0,&type,path,&np);if(e==259)break;
        if(e || type!=1 || !na || na>=sizeof(alias) || np<2 || np>sizeof(path) || path[np-1])continue;
        alias[na]=0;path[np-1]=0;uint32_t h=0;unsigned k=kind(alias,&h);if(!k)continue;
        /* Manager lookup gives NT values precedence. Hide the shadowed Win98
         * value instead of showing a codec different from the one opened. */
        if(!which){uint32_t nk,t=0,n=0;if(!RegOpenKeyExA(0x80000002u,keys[1],0,0x20019,&nk)){int shadow=!RegQueryValueExA(nk,alias,0,&t,0,&n);RegCloseKey(nk);if(shadow)continue;}}
        char primary[260];if(cl_lookup(alias,primary))continue;
        if(catalog_has(r,alias))continue;
        struct cpc_row *v=append(r,q);if(!v)break;copy(catalog_aliases[r->count-1],256,alias);
        v->kind=k;v->handler=h;v->identity=identity(alias,which);v->flags=which?CPC_NTKEY:0;
        if(copy(v->alias,sizeof(v->alias),alias)|copy(v->path,sizeof(v->path),path))v->flags|=CPC_TRUNCATED;
        copy(v->name,sizeof(v->name),alias);
        describe_installed(v,alias,path);
    }
    RegCloseKey(key);
}
struct legacy_catalog {const struct cpc_request *q;struct cpc_result *r;};
static void legacy_installed(void *arg,unsigned source,const char *alias,const char *path,const char *description){
    struct legacy_catalog *c=arg;uint32_t h=0;unsigned k=kind(alias,&h);if(!k || catalog_has(c->r,alias))return;
    struct cpc_row *v=append(c->r,c->q);if(!v)return;copy(catalog_aliases[c->r->count-1],256,alias);
    v->kind=k;v->handler=h;v->identity=identity(alias,source);v->flags=source<<CPC_LEGACY_SHIFT;
    if(copy(v->alias,sizeof(v->alias),alias)|copy(v->path,sizeof(v->path),path))v->flags|=CPC_TRUNCATED;
    copy(v->name,sizeof(v->name),description[0]?description:alias);describe_installed(v,alias,path);
}
static int alias_exists(const char *alias){
    for(unsigned i=0;i<2;i++){uint32_t key,t=0,n=0;if(!RegOpenKeyExA(0x80000002u,keys[i],0,0x20019,&key)){int yes=!RegQueryValueExA(key,alias,0,&t,0,&n);RegCloseKey(key);if(yes)return 1;}}
    return cl_exists(alias);
}
struct install_context {uintptr_t driver;struct cpc_control_driver *control;struct cpc_drvconfig *cfg;struct cpc_result *result;};
static int activate_install(void *arg,int undo){
    struct install_context *c=arg;unsigned message=undo?10:9;
    intptr_t r=c->driver?acmDriverMessage(c->driver,message,0,(uintptr_t)c->cfg):control_message(c->control,message,0,(uintptr_t)c->cfg);
    if(r!=1 && r!=2)return undo?31:1223;if(r==2)c->result->flags|=CPC_RESTART;return 0;
}
static const WCHAR driver_section[]={'D','r','i','v','e','r','s','3','2',0};
static int install(const struct cpc_request *q,struct cpc_result *r){
    char alias[32];zero(alias,sizeof(alias));
    if(!q->text[0] || length(q->text,sizeof(q->text))==sizeof(q->text))return 87;
    if(q->kind==CPC_AUDIO){
        unsigned n;for(n=0;n<1000;n++){
            copy(alias,sizeof(alias),"msacm.ciuki000");alias[11]=(char)('0'+n/100);alias[12]=(char)('0'+n/10%10);alias[13]=(char)('0'+n%10);if(!alias_exists(alias))break;
        }if(n==1000)return 8;
    }else if(q->kind==CPC_VIDEO){
        copy(alias,sizeof(alias),"vidc.");for(unsigned i=0;i<4;i++){unsigned c=(q->handler>>(8*i))&255;if(c<33 || c>126 || c=='\\' || c=='/')return 87;alias[5+i]=(char)c;}alias[9]=0;
        if(alias_exists(alias))return 183;
        struct cpc_icinfo info;zero(&info,sizeof(info));info.size=sizeof(info);if(ICInfo(VIDC,q->handler,&info))return 183;
    }else return 87;
    uintptr_t driver=0;void *module=0;int e=0,installed_video=0;
    struct cpc_control_driver *control=0;
    struct cpc_row row;zero(&row,sizeof(row));row.kind=q->kind;row.handler=q->handler;
    if(q->kind==CPC_AUDIO){
        module=LoadLibraryA(q->text);void *proc=module?GetProcAddress(module,"DriverProc"):0;
        if(!proc || acmDriverAddA(&driver,module,(uintptr_t)proc,0,3)){e=193;goto done;}
        audio_details(&row,driver);
    }else{
        if(!ICInstall(VIDC,q->handler,(uintptr_t)q->text,0,2)){e=193;goto done;}
        installed_video=1;driver=ICOpen(VIDC,q->handler,2);if(!driver){e=193;goto done;}
        video_details(&row,driver);ICClose(driver);driver=0;
        ICRemove(VIDC,q->handler,0);installed_video=0;
        e=control_open(&control,q->text);if(e)goto done;
        if(control_message(control,8,0,0)>0)row.flags|=CPC_CONFIGURABLE;
    }
    if(row.flags&CPC_BROKEN){e=193;goto done;}
    WCHAR wide_alias[256];
    if(!MultiByteToWideChar(0,0,alias,-1,wide_alias,256)){e=87;goto done;}
    struct cpc_drvconfig cfg={sizeof(cfg),driver_section,wide_alias};
    struct install_context installation={driver,control,&cfg,r};
    e=cl_install(alias,q->text,row.name,q->kind,activate_install,&installation);if(e)goto done;
    struct cpc_row *out=append(r,q);if(out){*out=row;out->version=1;out->serial=q->serial;out->identity=identity(alias,CL_INI);out->flags|=CL_INI<<CPC_LEGACY_SHIFT;copy(out->alias,sizeof(out->alias),alias);if(copy(out->path,sizeof(out->path),q->text))out->flags|=CPC_TRUNCATED;}
 done:
    if(driver){
        if(q->kind==CPC_AUDIO){
            /* A refused query CLOSE leaves the FUNCTION registration holding
             * DriverProc. Retain its caller-owned DLL reference until this
             * private helper exits; unloading it would dangle that pointer. */
            if(acmDriverRemove(driver,0))module=0;
        }else ICClose(driver);
    }
    if(installed_video)ICRemove(VIDC,q->handler,0);
    control_close(control);
    if(module)FreeLibrary(module);return e;
}
static int change(const struct cpc_request *q,struct cpc_result *r,uintptr_t owner){
    if(q->flags&CPC_BUILTIN)return 50;
    char alias[256],path[260];unsigned which=0;int e=lookup(q,alias,path,&which);if(e)return e;
    uintptr_t driver=0;struct cpc_control_driver *control=0;
    if(q->kind==CPC_AUDIO)e=acmDriverAddA(&driver,0,(uintptr_t)alias,0,1);
    else if(q->kind==CPC_VIDEO)e=control_open(&control,path);else return 87;
    /* A broken registration remains removable without executing its DLL. */
    if(e && q->operation==CPC_CONFIGURE)return e;
    WCHAR wide_alias[256];
    if(!MultiByteToWideChar(0,0,alias,-1,wide_alias,256)){e=87;goto done;}
    struct cpc_drvconfig cfg={sizeof(cfg),driver_section,wide_alias};
    if(driver || (control && control->id)){
        intptr_t result;
        if(q->operation==CPC_CONFIGURE){
            if(q->kind==CPC_AUDIO){
                if(acmDriverMessage(driver,8,0,0)<=0){e=50;goto done;}
                result=acmDriverMessage(driver,7,owner,(uintptr_t)&cfg);
                if(result==2)r->flags|=CPC_RESTART;
                e=(result==1 || result==2)?0:result==0?1223:31;
            }else{
                if(control_message(control,8,0,0)<=0){e=50;goto done;}
                result=control_message(control,7,owner,(uintptr_t)&cfg);
                if(result==2)r->flags|=CPC_RESTART;
                e=(result==1 || result==2)?0:result==0?1223:31;
            }
            goto done;
        }
        result=q->kind==CPC_AUDIO?acmDriverMessage(driver,10,0,(uintptr_t)&cfg):control_message(control,10,0,(uintptr_t)&cfg);
        if(result!=1 && result!=2){e=1223;goto done;}if(result==2)r->flags|=CPC_RESTART;
    }
    e=cl_remove(alias,q->kind);
    if(e && (uint32_t)e!=CL_RESTORE_FAILED && (driver || (control && control->id))){
        intptr_t restored=q->kind==CPC_AUDIO?acmDriverMessage(driver,9,0,(uintptr_t)&cfg):control_message(control,9,0,(uintptr_t)&cfg);
        if(restored!=1 && restored!=2)e=(int)CL_RESTORE_FAILED;
        else if(restored==2)r->flags|=CPC_RESTART;
    }

 done:
    if(driver)acmDriverRemove(driver,0);control_close(control);return e;
}
void cpc_execute(const struct cpc_request *q,struct cpc_result *r,uintptr_t owner){
    zero(r,sizeof(*r));
    if(!q || q->version!=1 || q->reserved || q->operation<CPC_LIST || q->operation>CPC_REMOVE){r->error=87;return;}
    if(q->operation==CPC_LIST){
        zero(catalog_aliases,sizeof(catalog_aliases));
        struct cl_api api;cl_init(&api);struct legacy_catalog legacy={q,r};int legacy_error=cl_visit(&api,legacy_installed,&legacy);cl_finish(&api);if(legacy_error && !r->error)r->error=(uint32_t)legacy_error;
        installed(q,r,1);installed(q,r,0);
        struct builtin_context c={q,r};if(acmDriverEnum(builtin_audio,(uintptr_t)&c,0) && !r->error)r->error=31;
        for(unsigned i=0;i<3;i++){
            struct cpc_icinfo d;zero(&d,sizeof(d));d.size=sizeof(d);if(!ICInfo(VIDC,i,&d))continue;
            struct cpc_row *v=append(r,q);if(!v)break;v->kind=CPC_VIDEO;v->handler=d.handler;v->flags=CPC_BUILTIN;
            uintptr_t h=ICOpen(VIDC,d.handler,2);if(!h)v->flags|=CPC_BROKEN;else{video_details(v,h);ICClose(h);}
            wide(v->path,sizeof(v->path),d.driver,128);
        }
    }else if(q->operation==CPC_INSTALL)r->error=(uint32_t)install(q,r);
    else r->error=(uint32_t)change(q,r,owner);
    for(unsigned i=0;i<CPC_MAX;i++)if(control_records[i].module)control_close(&control_records[i]);
    for(unsigned i=0;i<r->count;i++){r->rows[i].count=r->count;r->rows[i].error=r->error;r->rows[i].flags|=r->flags;}
}
