/* Win9x software-codec installation: SYSTEM.INI [drivers32], with
 * MediaResources metadata. Windows 95 DDK, Installation of Software devices.
 * Original implementation, LGPL-2.1-or-later. */
#ifndef CIUKI_CODEC_REGISTRATION_H
#define CIUKI_CODEC_REGISTRATION_H
#define CL_ACM 2u
#define CL_ICM 3u
#define CL_INI 4u
#define CL_MSACM 5u
#define CL_SECTION 32768u
#define CL_RESTORE_FAILED 0x20000001u
struct cl_api {
    void *module,*kernel;
    int32_t (W32API *open)(uintptr_t,const char *,uint32_t,uint32_t,uintptr_t *);
    int32_t (W32API *query)(uintptr_t,const char *,uint32_t *,uint32_t *,uint8_t *,uint32_t *);
    int32_t (W32API *keys)(uintptr_t,uint32_t,char *,uint32_t *,void *,char *,uint32_t *,void *);
    int32_t (W32API *values)(uintptr_t,uint32_t,char *,uint32_t *,uint32_t *,uint32_t *,uint8_t *,uint32_t *);
    int32_t (W32API *close)(uintptr_t);
    int32_t (W32API *create)(uintptr_t,const char *,uint32_t,char *,uint32_t,uint32_t,void *,uintptr_t *,uint32_t *);
    int32_t (W32API *set)(uintptr_t,const char *,uint32_t,uint32_t,const uint8_t *,uint32_t);
    int32_t (W32API *erase)(uintptr_t,const char *);
    int32_t (W32API *erase_value)(uintptr_t,const char *);
    int32_t (W32API *flush)(uintptr_t);
    uint32_t (W32API *section)(const char *,char *,uint32_t,const char *);
    uint32_t (W32API *profile)(const char *,const char *,const char *,char *,uint32_t,const char *);
    int (W32API *write)(const char *,const char *,const char *,const char *);
    void *(W32API *heap)(void);
    void *(W32API *alloc)(void *,uint32_t,uint32_t);
    int (W32API *free)(void *,uint32_t,void *);
};
static inline void cl_zero(void *p,unsigned n){uint8_t *d=p;for(unsigned i=0;i<n;i++)d[i]=0;}
static inline unsigned cl_length(const char *p,unsigned cap){unsigned n=0;while(n<cap && p[n])n++;return n;}
static inline uint32_t cl_fold(uint32_t c){return c>='A' && c<='Z'?c+32:c;}
static inline int cl_equal(const char *a,const char *b){for(;*a && *b;a++,b++)if(cl_fold((uint8_t)*a)!=cl_fold((uint8_t)*b))return 0;return *a==*b;}
static inline int cl_four_equal(uint32_t a,uint32_t b){for(unsigned i=0;i<4;i++)if(cl_fold((a>>(i*8))&255)!=cl_fold((b>>(i*8))&255))return 0;return 1;}
static inline int cl_copy(char *out,unsigned cap,const char *in){unsigned n=cl_length(in,cap);if(n==cap)return 0;for(unsigned i=0;i<=n;i++)out[i]=in[i];return 1;}
static inline const char *cl_root(unsigned source){
    return source==CL_ACM?"System\\CurrentControlSet\\Control\\MediaResources\\acm":source==CL_ICM?"System\\CurrentControlSet\\Control\\MediaResources\\icm":source==CL_MSACM?"System\\CurrentControlSet\\Control\\MediaResources\\msacm":0;
}
static inline int cl_path(unsigned source,const char *alias,char out[512]){
    const char *root=cl_root(source);if(!root)return 0;unsigned a=cl_length(root,256),b=cl_length(alias,256);if(!b || b==256 || a+1+b>=512)return 0;
    for(unsigned i=0;i<a;i++)out[i]=root[i];out[a++]='\\';for(unsigned i=0;i<=b;i++)out[a+i]=alias[i];return 1;
}
static inline void cl_init(struct cl_api *a){
    cl_zero(a,sizeof(*a));
#if defined(W32_HOST_MODEL) && defined(CIUKI_CODEC_DRIVER_H)
    if(!LoadLibraryA || !GetProcAddress || !FreeLibrary)return;
#endif
    a->module=LoadLibraryA("advapi32.dll");
#define CL_BIND(field,name) a->field=(__typeof__(a->field))GetProcAddress(a->module,name)
    if(a->module){CL_BIND(open,"RegOpenKeyExA");CL_BIND(query,"RegQueryValueExA");CL_BIND(keys,"RegEnumKeyExA");CL_BIND(values,"RegEnumValueA");CL_BIND(close,"RegCloseKey");CL_BIND(create,"RegCreateKeyExA");CL_BIND(set,"RegSetValueExA");CL_BIND(erase,"RegDeleteKeyA");CL_BIND(erase_value,"RegDeleteValueA");CL_BIND(flush,"RegFlushKey");}
#undef CL_BIND
#if defined(W32_HOST_MODEL) && defined(CIUKI_CODEC_DRIVER_H)
    if(!GetModuleHandleA)return;
#endif
    a->kernel=GetModuleHandleA("kernel32.dll");if(!a->kernel)return;
#define CL_BIND(field,name) a->field=(__typeof__(a->field))GetProcAddress(a->kernel,name)
    CL_BIND(section,"GetPrivateProfileSectionA");CL_BIND(profile,"GetPrivateProfileStringA");CL_BIND(write,"WritePrivateProfileStringA");CL_BIND(heap,"GetProcessHeap");CL_BIND(alloc,"HeapAlloc");CL_BIND(free,"HeapFree");
#undef CL_BIND
}
static inline void cl_finish(struct cl_api *a){if(a->module)FreeLibrary(a->module);}
static inline int cl_string(struct cl_api *a,uintptr_t key,const char *name,char *out,unsigned cap){
    uint32_t n=cap,type=0;int e=a->query(key,name,0,&type,(void *)out,&n);
    if(e)return e;if(type!=1 || n<2 || n>cap || out[n-1] || !out[0])return 13;return 0;
}
static inline int cl_get(struct cl_api *a,unsigned source,const char *alias,char path[260],char description[128]){
    description[0]=0;
    if(source==CL_INI){
        if(!a->profile)return 2;char temp[261];cl_zero(temp,sizeof(temp));uint32_t n=a->profile("drivers32",alias,"\1",temp,sizeof(temp),"system.ini");
        if(n==1 && temp[0]==1)return 2;if(!n)return 13;if(n>=260 || temp[n])return 234;if(!cl_copy(path,260,temp))return 234;return 0;
    }
    if(!a->open || !a->query || !a->close)return 2;
    char full[512];if(!cl_path(source,alias,full))return 87;uintptr_t key=0;
    int e=a->open(0x80000002u,full,0,1,&key);if(e)return e;
    e=cl_string(a,key,"Driver",path,260);if(!e && cl_string(a,key,"Description",description,128))description[0]=0;
    a->close(key);return e;
}
static inline int cl_resolve(struct cl_api *a,const char *alias,char path[260],char description[128],unsigned *source){
    static const unsigned sources[]={CL_INI,CL_ACM,CL_MSACM,CL_ICM};
    for(unsigned i=0;i<4;i++){
        int e=cl_get(a,sources[i],alias,path,description);
        if(!e){*source=sources[i];return 0;}
        if(e!=2 && e!=3)return e; /* A present invalid mapping is authoritative. */
    }return 2;
}
typedef void (*cl_visit_fn)(void *,unsigned,const char *,const char *,const char *);
static inline int cl_visit(struct cl_api *a,cl_visit_fn visit,void *ctx){
    int error=0;
    if(a->section && a->heap && a->alloc && a->free){
        char *text=a->alloc(a->heap(),8,CL_SECTION);if(!text)return 8;
        uint32_t n=a->section("drivers32",text,CL_SECTION,"system.ini");
        if(n>=CL_SECTION-2 || (n && (text[n] || text[n-1])))error=234;
        else for(unsigned at=0;at<n;){
            unsigned end=at;while(end<n && text[end])end++;
            if(end==n){error=13;break;}
            unsigned equal=at;while(equal<end && text[equal]!='=')equal++;
            if(equal==at || equal==end || equal-at>=256 || equal+1==end){error=13;at=end+1;continue;}
            text[equal]=0;
            char path[260],description[128];int e=cl_get(a,CL_INI,text+at,path,description);
            if(e)error=e==2?13:e;else visit(ctx,CL_INI,text+at,path,description);
            at=end+1;
        }
        a->free(a->heap(),0,text);
    }
    if(!a->open || !a->query || !a->keys || !a->close)return error;
    static const unsigned sources[]={CL_ACM,CL_MSACM,CL_ICM};
    for(unsigned s=0;s<3;s++){
        uintptr_t key=0;if(a->open(0x80000002u,cl_root(sources[s]),0,0x20019,&key))continue;
        for(unsigned i=0;i<256;i++){
            char alias[256],path[260],description[128];uint32_t n=sizeof(alias);
            int e=a->keys(key,i,alias,&n,0,0,0,0);if(e==259)break;
            if(e || !n || n>=sizeof(alias)){if(e==234)error=234;continue;}alias[n]=0;
            unsigned active=0;e=cl_resolve(a,alias,path,description,&active);
            if(e){if(e!=2)error=e;continue;}visit(ctx,active,alias,path,description);
        }
        a->close(key);
    }
    return error;
}
/* 1 valid, 0 absent, -1 authoritative but invalid/inaccessible. */
static inline int cl_lookup(const char *alias,char path[260]){
    struct cl_api a;cl_init(&a);char description[128];unsigned source=0;int e=cl_resolve(&a,alias,path,description,&source);
    cl_finish(&a);return !e?1:(e==2 || e==3)?0:-1;
}
/* Preserve raw INI value bytes, including matching quotes, for rollback. */
static inline int cl_profile_raw(struct cl_api *a,const char *alias,char *out,unsigned cap){
    if(!a->section || !a->heap || !a->alloc || !a->free)return 50;
    char *text=a->alloc(a->heap(),8,CL_SECTION);if(!text)return 8;
    uint32_t n=a->section("drivers32",text,CL_SECTION,"system.ini");int result=2;
    if(n>=CL_SECTION-2 || (n && (text[n] || text[n-1])))result=234;
    else for(unsigned at=0;at<n;){unsigned end=at;while(end<n && text[end])end++;if(end==n){result=13;break;}unsigned eq=at;while(eq<end && text[eq]!='=')eq++;if(eq<end){text[eq]=0;if(cl_equal(text+at,alias)){result=cl_copy(out,cap,text+eq+1)?0:234;break;}}at=end+1;}
    a->free(a->heap(),0,text);return result;
}
/* Bounded registry subtree snapshot, taken before our own removal mutations.
 * Vendor-private values/children are restored too if persistence fails. */
#define CL_KEYS 32u
#define CL_VALUES 128u
#define CL_DATA 32768u
struct cl_backup_key {char path[512];};
struct cl_backup_value {uint32_t key,type,bytes,offset;char name[256];};
struct cl_compat_backup {uint32_t present,type,bytes;uint8_t data[260];};
struct cl_backup {struct cl_compat_backup compat[2];unsigned keys,values,bytes;struct cl_backup_key key[CL_KEYS];struct cl_backup_value value[CL_VALUES];uint8_t data[CL_DATA];char ini[CL_SECTION];};
static inline int cl_snapshot(struct cl_api *a,struct cl_backup *b,const char *path,unsigned depth){
    if(depth>16 || b->keys==CL_KEYS)return 234;
    uintptr_t key=0;int e=a->open(0x80000002u,path,0,0x20019,&key);if(e==2)return 0;if(e)return e;
    unsigned k=b->keys++;if(!cl_copy(b->key[k].path,512,path)){a->close(key);return 234;}
    for(unsigned i=0;;i++){
        if(b->values==CL_VALUES){
            char probe[256];uint32_t names=sizeof(probe),bytes=0,type=0;
            e=a->values(key,i,probe,&names,0,&type,0,&bytes);e=e==259?0:234;break;
        }
        struct cl_backup_value *v=&b->value[b->values];uint32_t names=sizeof(v->name),bytes=CL_DATA-b->bytes,type=0;
        e=a->values(key,i,v->name,&names,0,&type,b->data+b->bytes,&bytes);if(e==259){e=0;break;}
        if(e || names>=sizeof(v->name) || bytes>CL_DATA-b->bytes){if(!e)e=234;break;}
        v->name[names]=0;v->key=k;v->type=type;v->bytes=bytes;v->offset=b->bytes;b->bytes+=bytes;b->values++;
    }
    for(unsigned i=0;!e && i<CL_KEYS;i++){
        char child[256],full[512];uint32_t n=sizeof(child);e=a->keys(key,i,child,&n,0,0,0,0);if(e==259){e=0;break;}
        if(e || !n || n>=sizeof(child)){if(!e)e=234;break;}child[n]=0;
        unsigned l=cl_length(path,512);if(l+1+n>=sizeof(full)){e=234;break;}
        for(unsigned j=0;j<l;j++)full[j]=path[j];full[l++]='\\';for(unsigned j=0;j<=n;j++)full[l+j]=child[j];e=cl_snapshot(a,b,full,depth+1);
    }
    a->close(key);return e;
}
static inline int cl_restore(struct cl_api *a,const struct cl_backup *b){
    int error=0;
    for(unsigned k=0;k<b->keys;k++){
        uintptr_t key=0;int e=a->create(0x80000002u,b->key[k].path,0,0,0,0x20006,0,&key,0);if(e){error=e;continue;}
        for(unsigned v=0;v<b->values;v++)if(b->value[v].key==k){const struct cl_backup_value *p=&b->value[v];e=a->set(key,p->name,0,p->type,b->data+p->offset,p->bytes);if(e)error=e;}
        e=a->flush(key);if(e)error=e;a->close(key);
    }return error;
}
static inline const char *cl_compat_root(unsigned n){return n?"Software\\Microsoft\\Windows NT\\CurrentVersion\\Drivers32":"Software\\Microsoft\\Windows\\CurrentVersion\\Drivers32";}
static inline int cl_remove(const char *alias,unsigned kind){
    struct cl_api a;cl_init(&a);
    if(!a.open || !a.query || !a.keys || !a.values || !a.close || !a.create || !a.set || !a.erase || !a.erase_value || !a.flush || !a.heap || !a.alloc || !a.free || !a.profile || !a.write){cl_finish(&a);return 50;}
    struct cl_backup *b=a.alloc(a.heap(),8,sizeof(*b));if(!b){cl_finish(&a);return 8;}
    unsigned sources[2]={kind==1?CL_ACM:CL_ICM,CL_MSACM},count=kind==1?2:1;int error=0;
    for(unsigned i=0;i<count && !error;i++){char path[512];if(!cl_path(sources[i],alias,path)){error=87;break;}error=cl_snapshot(&a,b,path,0);}
    for(unsigned i=0;i<2 && !error;i++){
        uintptr_t key=0;int e=a.open(0x80000002u,cl_compat_root(i),0,1,&key);if(e==2)continue;if(e){error=e;break;}
        struct cl_compat_backup *v=&b->compat[i];v->bytes=sizeof(v->data);e=a.query(key,alias,0,&v->type,v->data,&v->bytes);a.close(key);
        if(e==2)continue;if(e){error=e;break;}v->present=1;
    }
    uint32_t n=0;int ini_status=cl_profile_raw(&a,alias,b->ini,CL_SECTION);
    if(!ini_status)n=cl_length(b->ini,CL_SECTION)+1;else if(ini_status!=2 && !error)error=ini_status;
    if(!error){
        if(n && !a.write("drivers32",alias,0,"system.ini"))error=5;
        for(unsigned i=0;i<2 && !error;i++)if(b->compat[i].present){uintptr_t key=0;error=a.open(0x80000002u,cl_compat_root(i),0,0x20006,&key);if(!error){error=a.erase_value(key,alias);a.close(key);}}
        for(unsigned k=b->keys;k && !error;k--)error=a.erase(0x80000002u,b->key[k-1].path);
        for(unsigned i=0;i<2 && !error;i++)if(b->compat[i].present){uintptr_t key=0;error=a.open(0x80000002u,cl_compat_root(i),0,1,&key);if(!error){error=a.flush(key);a.close(key);}}
        for(unsigned i=0;i<count && !error;i++){uintptr_t key=0;if(!a.open(0x80000002u,cl_root(sources[i]),0,0x20019,&key)){error=a.flush(key);a.close(key);}}
        if(error){
            int restore=cl_restore(&a,b);
            for(unsigned i=0;i<2;i++)if(b->compat[i].present){uintptr_t key=0;int e=a.create(0x80000002u,cl_compat_root(i),0,0,0,0x20006,0,&key,0);if(e){restore=e;continue;}struct cl_compat_backup *v=&b->compat[i];e=a.set(key,alias,0,v->type,v->data,v->bytes);if(e)restore=e;e=a.flush(key);if(e)restore=e;a.close(key);}
            if(n && !a.write("drivers32",alias,b->ini,"system.ini"))restore=5;
            if(restore)error=(int)CL_RESTORE_FAILED;
        }
    }
    a.free(a.heap(),0,b);cl_finish(&a);return error;
}
static inline int cl_exists(const char *alias){
    struct cl_api a;cl_init(&a);int found=0;
    if(a.profile){char probe[2]={0};a.profile("drivers32",alias,"\1",probe,sizeof(probe),"system.ini");if(probe[0]!=1)found=1;}
    if(a.open && a.close){
        static const unsigned sources[]={CL_ACM,CL_MSACM,CL_ICM};
        for(unsigned i=0;i<3 && !found;i++){char path[512];uintptr_t key=0;if(cl_path(sources[i],alias,path) && !a.open(0x80000002u,path,0,1,&key)){found=1;a.close(key);}}
    }
    cl_finish(&a);return found;
}
static inline int cl_erase_tree(struct cl_api *a,const char *path,unsigned depth,unsigned *budget){
    if(depth>16 || !*budget)return 234;(*budget)--;uintptr_t key=0;int e=a->open(0x80000002u,path,0,0x20019,&key);if(e==2)return 0;if(e)return e;
    for(;;){char child[256],full[512];uint32_t n=sizeof(child);e=a->keys(key,0,child,&n,0,0,0,0);if(e==259){e=0;break;}if(e || !n || n>=sizeof(child)){if(!e)e=234;break;}child[n]=0;unsigned l=cl_length(path,512);if(l+1+n>=512){e=234;break;}for(unsigned i=0;i<l;i++)full[i]=path[i];full[l++]='\\';for(unsigned i=0;i<=n;i++)full[l+i]=child[i];e=cl_erase_tree(a,full,depth+1,budget);if(e)break;}
    a->close(key);if(!e)e=a->erase(0x80000002u,path);return e;
}
typedef int (*cl_activate_fn)(void *,int undo);
static inline int cl_install(const char *alias,const char *path,const char *description,unsigned kind,cl_activate_fn activate,void *ctx){
    if(cl_exists(alias))return 183;
    struct cl_api a;cl_init(&a);
    if(!a.open || !a.query || !a.close || !a.keys || !a.create || !a.set || !a.erase || !a.erase_value || !a.flush || !a.profile || !a.write){cl_finish(&a);return 50;}
    char full[512];if(!cl_path(kind==1?CL_ACM:CL_ICM,alias,full)){cl_finish(&a);return 87;}
    uintptr_t key=0;uint32_t disposition=0;
    int error=a.create(0x80000002u,full,0,0,0,0x20006,0,&key,&disposition),media=0,ini=0,compat=0,activated=0;
    /* A concurrent installer may have published this alias after cl_exists.
     * Only the atomic create disposition grants us mutation/rollback ownership. */
    if(!error && disposition!=1){a.close(key);cl_finish(&a);return 183;}
    if(!error){media=1;error=a.set(key,"Driver",0,1,(const uint8_t *)path,cl_length(path,260)+1);if(!error)error=a.set(key,"Description",0,1,(const uint8_t *)description,cl_length(description,128)+1);a.close(key);}
    if(!error){ini=1;if(!a.write("drivers32",alias,path,"system.ini"))error=5;}
    if(!error){error=a.create(0x80000002u,cl_compat_root(0),0,0,0,0x20006,0,&key,0);if(!error){compat=1;error=a.set(key,alias,0,1,(const uint8_t *)path,cl_length(path,260)+1);a.close(key);}}
    if(!error){error=activate(ctx,0);activated=!error;}
    if(!error){error=a.open(0x80000002u,full,0,1,&key);if(!error){error=a.flush(key);a.close(key);}}
    if(!error){error=a.open(0x80000002u,cl_compat_root(0),0,1,&key);if(!error){error=a.flush(key);a.close(key);}}
    if(error){
        int restore=activated?activate(ctx,1):0,e=0;
        if(compat){e=a.open(0x80000002u,cl_compat_root(0),0,0x20006,&key);if(!e){e=a.erase_value(key,alias);if(e==2)e=0;if(!e)e=a.flush(key);a.close(key);}if(e)restore=e;}
        if(ini && !a.write("drivers32",alias,0,"system.ini"))restore=5;
        if(media){unsigned budget=CL_KEYS;e=cl_erase_tree(&a,full,0,&budget);if(e)restore=e;uintptr_t parent=0;if(!a.open(0x80000002u,cl_root(kind==1?CL_ACM:CL_ICM),0,1,&parent)){e=a.flush(parent);if(e)restore=e;a.close(parent);}}
        if(restore)error=(int)CL_RESTORE_FAILED;
    }
    cl_finish(&a);return error;
}

#endif
