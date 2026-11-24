/* fx-instacc round 2: restart work through the owned schema-2 journals.
 * The broker never starts a process: program jobs are handed to the
 * initiating user's own desktop link (contract A1-8, "SYSTEM never executes
 * queued caller commands"). Windows behaviour and design:
 * docs/validation/fx-instacc.md "Round 2 plan".
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "restart_work.h"
#include "../../src/shared/native_locations.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include "../../src/shared/w32_image_search.h"   /* fx-instacc round 4 (finding 4): the production resolver */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
/* The kernel peer role of a session's desktop (abi.h CIUKI_SECURITY_ROLE_DESKTOP;
 * the host fixtures cannot include abi.h beside the host libc). */
#define RW_ROLE_DESKTOP 6u
#if defined(__CIUKIOS__) && !defined(__linux__)
#include <ciuki/abi.h>
_Static_assert(RW_ROLE_DESKTOP==CIUKI_SECURITY_ROLE_DESKTOP,"desktop role");
#endif

static const char run_root[]="Software\\Microsoft\\Windows\\CurrentVersion\\";
static const char wininit_path[]="/WINDOWS/WININIT.INI", wininit_backup[]="/WINDOWS/WININIT.BAK";
static void logf_(struct rw_engine *e,const char *fmt,...) __attribute__((format(printf,2,3)));
#include <stdarg.h>
static void logf_(struct rw_engine *e,const char *fmt,...)
{
    char line[240];va_list ap;va_start(ap,fmt);vsnprintf(line,sizeof(line),fmt,ap);va_end(ap);
    if(e->log)e->log(e->log_context,line);
}
static int lower(int c){return c>='A'&&c<='Z'?c+32:c;}
static int same(const char *a,const char *b){while(*a&&lower((unsigned char)*a)==lower((unsigned char)*b)){a++;b++;}return !*a&&!*b;}
static int same_n(const char *a,const char *b,size_t n){for(size_t i=0;i<n;i++){if(lower((unsigned char)a[i])!=lower((unsigned char)b[i]))return 0;if(!a[i])return 1;}return 1;}
static int starts(const char *text,const char *prefix){size_t n=strlen(prefix);return same_n(text,prefix,n);}
static int admin(const struct rb_identity *c){if(!c->uid)return 1;for(unsigned i=0;i<c->group_count&&i<8;i++)if(c->groups[i]==544)return 1;return 0;}

/* ---- POSIX file system ---------------------------------------------------- */
static int full(const struct rw_posix *p,const char *path,char *out,size_t cap)
{
    if(!path||*path!='/')return -EINVAL;
    int n=snprintf(out,cap,"%s%s",p->root,path);return n<0||(size_t)n>=cap?-ENAMETOOLONG:0;
}
static int px_read(void *ctx,const char *path,uint8_t **out,size_t *n,size_t limit)
{
    char name[512];int e=full(ctx,path,name,sizeof(name));*out=NULL;*n=0;if(e)return e;
    int fd=open(name,O_RDONLY|O_CLOEXEC);if(fd<0)return -errno;
    struct stat st;if(fstat(fd,&st)){e=-errno;close(fd);return e;}
    if(!S_ISREG(st.st_mode)){close(fd);return S_ISDIR(st.st_mode)?-EISDIR:-EACCES;}
    if(st.st_size<0||(uint64_t)st.st_size>limit){close(fd);return -EFBIG;}
    size_t size=(size_t)st.st_size,at=0;uint8_t *v=malloc(size?size:1);if(!v){close(fd);return -ENOMEM;}
    while(at<size){ssize_t r=read(fd,v+at,size-at);if(r<0&&errno==EINTR)continue;if(r<=0){e=r<0?-errno:-EIO;break;}at+=(size_t)r;}
    if(close(fd)&&!e)e=-errno;
    if(e){free(v);return e;}*out=v;*n=size;return 0;
}
static int px_hash(void *ctx,const char *path,uint8_t digest[32],uint64_t *size)
{
    char name[512];int e=full(ctx,path,name,sizeof(name));if(e)return e;
    int fd=open(name,O_RDONLY|O_CLOEXEC);if(fd<0)return -errno;
    struct stat st;if(fstat(fd,&st)){e=-errno;close(fd);return e;}
    if(!S_ISREG(st.st_mode)){close(fd);return S_ISDIR(st.st_mode)?-EISDIR:-EACCES;}
    if(st.st_size<0||(uint64_t)st.st_size>RW_HASH_LIMIT){close(fd);return -EFBIG;}
    uint8_t *buffer=malloc(16384);if(!buffer){close(fd);return -ENOMEM;}
    struct sha256_ctx h;sha256_init(&h);uint64_t total=0;
    for(;;){ssize_t r=read(fd,buffer,16384);if(r<0&&errno==EINTR)continue;if(r<0){e=-errno;break;}if(!r)break;
        sha256_update(&h,buffer,(size_t)r);total+=(uint64_t)r;if(total>RW_HASH_LIMIT){e=-EFBIG;break;}}
    free(buffer);if(close(fd)&&!e)e=-errno;if(e)return e;
    sha256_final(&h,digest);*size=total;return 0;
}
static int px_kind(void *ctx,const char *path)
{
    char name[512];int e=full(ctx,path,name,sizeof(name));if(e)return e;struct stat st;
    if(stat(name,&st))return errno==ENOENT||errno==ENOTDIR?0:-errno;
    return S_ISDIR(st.st_mode)?2:S_ISREG(st.st_mode)?1:-EACCES;
}
/* MoveFileEx MOVEFILE_REPLACE_EXISTING: a file target is replaced in one
 * step. fx-instacc round 4 (finding 6): rename() alone — POSIX replaces an
 * existing target atomically, and CiukiOS does so in one FAT transaction
 * (posixpath.c rename_inner/rename_commit, FAT_TX_RENAME_REPLACE); round 2
 * unlinked the target first, losing it when the move then failed. A
 * directory target is refused before the call (WININIT moves files). */
static int px_rename(void *ctx,const char *from,const char *to)
{
    char a[512],b[512];int e=full(ctx,from,a,sizeof(a));if(!e)e=full(ctx,to,b,sizeof(b));if(e)return e;
    struct stat st;
    if(!stat(b,&st)&&S_ISDIR(st.st_mode))return -EISDIR;
    return rename(a,b)?-errno:0;
}
static int px_unlink(void *ctx,const char *path){char n[512];int e=full(ctx,path,n,sizeof(n));return e?e:unlink(n)?-errno:0;}
static int px_rmdir(void *ctx,const char *path){char n[512];int e=full(ctx,path,n,sizeof(n));return e?e:rmdir(n)?-errno:0;}
/* The file (or, once removed, its directory) reaches the disk. A CiukiOS
 * FSYNC flushes data and the volume's metadata; the host also needs the
 * directory's own fsync. */
static int px_sync(void *ctx,const char *path)
{
    char n[512];int e=full(ctx,path,n,sizeof(n));if(e)return e;
    int fd=open(n,O_RDONLY|O_CLOEXEC);
    if(fd<0&&errno==ENOENT){char *slash=strrchr(n,'/');if(!slash||slash==n)return -EINVAL;*slash=0;fd=open(n,O_RDONLY|O_CLOEXEC);}
    if(fd<0)return -errno;
    if(fsync(fd)&&errno!=EINVAL&&errno!=EISDIR&&errno!=EBADF)e=-errno;
    if(close(fd)&&!e)e=-errno;return e;
}
int rw_posix_fs(struct rw_posix *p,const char *root,struct rw_fs *out)
{
    if(!p||!root||!out||strlen(root)>=sizeof(p->root))return -EINVAL;
    memcpy(p->root,root,strlen(root)+1);
    *out=(struct rw_fs){p,px_read,px_hash,px_kind,px_rename,px_unlink,px_rmdir,px_sync,NULL};return 0;
}

/* ---- paths and policy ------------------------------------------------------- */
static int canonical_native(const char *s)
{
    if(*s!='/'||!s[1])return 0;
    for(const char *p=s;*p;){
        if(*p=='/'){p++;if(!*p)return 0;}
        const char *q=p;while(*q&&*q!='/')q++;size_t n=(size_t)(q-p);
        if(!n||(n==1&&*p=='.')||(n==2&&p[0]=='.'&&p[1]=='.'))return 0;
        for(size_t i=0;i<n;i++)if((unsigned char)p[i]<32||p[i]=='\\')return 0;
        p=q;
    }
    return 1;
}
uint32_t rw_native(const char *win32,char *out,size_t cap)
{
    if(!win32||!out||cap<2)return 87;
    size_t n=strlen(win32);if(!n)return 123;if(n>=1000)return 206;
    if(strpbrk(win32,"\"*?<>|"))return 123;
    const char *rest=win32;char prefix[16]="";
    if(((win32[0]>='A'&&win32[0]<='Z')||(win32[0]>='a'&&win32[0]<='z'))&&win32[1]==':'){
        if(lower((unsigned char)win32[0])!='c')return 15;   /* ERROR_INVALID_DRIVE: C: only */
        if(win32[2]!='\\'&&win32[2]!='/')return 123;      /* no drive-relative paths */
        rest=win32+2;
    }else if(win32[0]=='\\'||win32[0]=='/'){
        if(win32[1]=='\\'||win32[1]=='/')return 123;      /* no UNC names */
    }else snprintf(prefix,sizeof(prefix),"/WINDOWS/");     /* WININIT's directory */
    size_t at=0;
    for(const char *p=prefix;*p;p++){if(at+1>=cap)return 206;out[at++]=*p;}
    for(const char *p=rest;*p;p++){
        char c=*p=='\\'?'/':*p;
        if(c=='/'&&at&&out[at-1]=='/')continue;
        if(at+1>=cap)return 206;out[at++]=c;
    }
    while(at>1&&out[at-1]=='/')at--;
    out[at]=0;
    if(at>=260)return 206;
    return canonical_native(out)?0:123;
}
static int device_name(const char *c,size_t n)
{
    static const char *const names[]={"CON","PRN","AUX","NUL","CLOCK$","COM1","COM2","COM3","COM4","COM5","COM6",
        "COM7","COM8","COM9","LPT1","LPT2","LPT3","LPT4","LPT5","LPT6","LPT7","LPT8","LPT9"};
    size_t stem=0;while(stem<n&&c[stem]!='.')stem++;
    while(stem&&c[stem-1]==' ')stem--;
    for(unsigned i=0;i<sizeof(names)/sizeof(*names);i++)if(strlen(names[i])==stem&&same_n(c,names[i],stem))return 1;
    return 0;
}
static int component(const char *c,size_t n,const char *name){return strlen(name)==n&&same_n(c,name,n);}
int rw_allowed(const char *path,unsigned mask)
{
    if(!path||!canonical_native(path))return 0;
    const char *first=NULL,*second=NULL;size_t first_n=0,second_n=0;unsigned depth=0;const char *leaf=NULL;size_t leaf_n=0;
    for(const char *p=path;*p;){
        while(*p=='/')p++;
        const char *q=p;while(*q&&*q!='/')q++;size_t n=(size_t)(q-p);if(!n)break;
        if(device_name(p,n))return 0;
        /* hive slots and the services' files anywhere (security_policy.c hive_backing) */
        if(starts(p,"SYSTEM.CR")||starts(p,"USER.CR")||starts(p,"SERVICE.CR")||starts(p,"LOADED.CR"))return 0;
        if(!depth){first=p;first_n=n;}else if(depth==1){second=p;second_n=n;}
        leaf=p;leaf_n=n;depth++;p=q;
    }
    if(!depth||!first)return 0;
    static const char *const sealed[]={"System","CiukiOS","CIUKILDR","BOOT.CFG","RECYCLER","RECYCLED","dev","proc","mnt","tmp"};
    for(unsigned i=0;i<sizeof(sealed)/sizeof(*sealed);i++)if(component(first,first_n,sealed[i]))return 0;
    if(component(first,first_n,"Programs")&&second&&component(second,second_n,"setup"))return 0;
    if(component(first,first_n,"Windows")){
        if(second&&component(second,second_n,"Profiles"))return 0;   /* layout-0 user profiles */
        if(depth==2&&(starts(leaf,"CIUKIRST")||starts(leaf,"WININIT."))&&
           !((mask&RW_RETIRE)&&(same(path,wininit_path)||same(path,wininit_backup))))return 0;
    }
    (void)leaf_n;
    if(mask&RW_RMDIR){
        if(depth<2)return 0;
        for(uint32_t id=0;id<128;id++)for(int native=0;native<2;native++){
            const char *fixed=nl_name_machine_path(id,native);
            if(fixed&&same(fixed,path))return 0;
        }
    }
    return 1;
}

int rw_win32(const char *native,char *out,size_t cap)
{
    if(!native||*native!='/'||!out)return -EINVAL;
    size_t n=strlen(native);if(n+3>cap)return -E2BIG;
    out[0]='C';out[1]=':';for(size_t i=0;i<=n;i++)out[2+i]=native[i]=='/'?'\\':native[i];
    return 0;
}

/* ---- the production image resolver (finding 4) ------------------------------- */
/* A search candidate (a Win32 or native spelling, as the kernel would open
 * it) -> the qualified spelling to hand over and the native path to check.
 * 0, or -ENOENT when it names no file the broker can bind (another drive). */
static int candidate_paths(const char *candidate,const char *cwd_win32,char spelling[260],char native[260])
{
    char full_name[600];
    if(candidate[0]&&candidate[1]==':'){if(snprintf(full_name,sizeof(full_name),"%s",candidate)>=(int)sizeof(full_name))return -ENOENT;}
    else if(candidate[0]=='/'&&candidate[1]!='/'&&candidate[1]!='\\'){
        /* the builtin native namespace (application directory, PATH=/Programs) */
        size_t n=strlen(candidate);if(n>=260)return -ENOENT;
        for(size_t i=0;i<=n;i++)native[i]=candidate[i]=='\\'?'/':candidate[i];
        memcpy(spelling,candidate,n+1);
        return 0;
    }else if(candidate[0]=='\\'||candidate[0]=='/'){if(snprintf(full_name,sizeof(full_name),"C:%s",candidate)>=(int)sizeof(full_name))return -ENOENT;}
    else if(snprintf(full_name,sizeof(full_name),"%s\\%s",cwd_win32,candidate)>=(int)sizeof(full_name))return -ENOENT;
    if(rw_native(full_name,native,260))return -ENOENT;   /* C: only: a removable or network image cannot be bound */
    return rw_win32(native,spelling,260)?-ENOENT:0;
}
/* kind of a native path: the fs (or the admission's simulation) */
typedef int (*rw_kind_fn)(void *,const char *);
static int resolve_image(rw_kind_fn kind,void *ctx,const char *command,const char *cwd_win32,char native[260],char spelling[260])
{
    const char *start,*end;int quoted;
    if(w32_command_token(command,&start,&end,&quoted))return 0;
    struct w32_image_search *search=malloc(sizeof(*search));char *candidate=malloc(W32_IMAGE_PATH_BYTES);
    char *token=malloc(W32_IMAGE_PATH_BYTES);
    int result=0;
    if(!search||!candidate||!token){result=-ENOMEM;goto done;}
    for(;;){
        size_t n=(size_t)(end-start);
        if(n+1>=260)break;   /* kernel32: ERROR_FILENAME_EXCED_RANGE, no retry */
        memcpy(token,start,n);token[n]=0;
        int e=w32_image_begin(search,token,"/System/Win32/runonce.exe","/Programs");
        int last=-ENOENT;
        if(!e)for(;;){
            int r=w32_image_next(search,candidate,W32_IMAGE_PATH_BYTES);
            if(r<0){last=r;break;}
            if(!r)break;
            char nat[260],spell[260];
            if(candidate_paths(candidate,cwd_win32,spell,nat)){last=-ENOENT;continue;}
            int k=kind(ctx,nat);
            if(k==1){memcpy(native,nat,strlen(nat)+1);memcpy(spelling,spell,strlen(spell)+1);result=1;goto done;}
            if(k==0||k==-ENOENT||k==-ENOTDIR){last=-ENOENT;continue;}
            last=k==2?-EACCES:k;break;   /* a directory or an unreadable candidate ends the search */
        }else last=e;
        /* kernel32 retries an unquoted token word by word only after "not found" */
        if(last!=-ENOENT&&last!=-ENOTDIR){result=last<0?last:-EIO;break;}
        if(!w32_command_extend(&end,quoted))break;
    }
done:free(search);free(candidate);free(token);return result;
}
static int fs_kind(void *ctx,const char *path){const struct rw_fs *fs=ctx;return fs->kind(fs->context,path);}
int rw_resolve_image(const struct rw_fs *fs,const char *command,const char *cwd_win32,char *exe,size_t cap)
{
    if(!fs||!command||!cwd_win32||!exe||cap<260)return -EINVAL;
    char spelling[260];return resolve_image(fs_kind,(void *)fs,command,cwd_win32,exe,spelling);
}

/* ---- kernel checks and object identities (findings 1, 5) ---------------------- */
static const uint8_t zero32[32];
static void digest(uint8_t out[32],const char *tag,const uint8_t *a,const uint8_t *b,const uint8_t *c)
{
    struct sha256_ctx h;sha256_init(&h);sha256_update(&h,tag,strlen(tag)+1);
    sha256_update(&h,a?a:zero32,32);sha256_update(&h,b?b:zero32,32);sha256_update(&h,c?c:zero32,32);
    sha256_final(&h,out);
}
/* The kernel's decision as `as`, plus the broker's own rule that a
 * private profile belongs to its owner only (contract: "not ... another
 * user's private profile"). 0, or the refusal. */
static int check_as(struct rw_engine *e,const struct rb_identity *as,const char *path,unsigned access,unsigned parent,
                    unsigned flags,struct rw_check *out)
{
    memset(out,0,sizeof(*out));out->profile_uid=RW_UID_NONE;
    if(!e->fs.check)return -EACCES;   /* no kernel check bound: fail closed */
    int r=e->fs.check(e->fs.context,path,as,access,parent,flags,out);if(r)return r;
    if(out->result)return out->result;
    /* the object, or for a missing leaf the directory it would enter */
    if(out->profile_uid!=RW_UID_NONE&&out->profile_uid!=as->uid)return -EACCES;
    return 0;
}

/* ---- registry values -------------------------------------------------------- */
static int utf8(const uint8_t *b,uint32_t bytes,char *out,size_t cap)
{
    size_t at=0;if(bytes%2)return 0;
    for(uint32_t i=0;i+1<bytes;i+=2){
        uint32_t c=b[i]|(uint32_t)b[i+1]<<8;if(!c)break;
        if(c>=0xd800&&c<0xdc00){
            if(i+3>=bytes)return 0;uint32_t d=b[i+2]|(uint32_t)b[i+3]<<8;if(d<0xdc00||d>0xdfff)return 0;
            c=0x10000+((c-0xd800)<<10)+(d-0xdc00);i+=2;
        }else if(c>=0xdc00&&c<=0xdfff)return 0;
        unsigned k=c<0x80?1:c<0x800?2:c<0x10000?3:4;if(at+k+1>cap)return 0;
        if(k==1)out[at++]=(char)c;
        else{out[at++]=(char)((k==2?0xc0:k==3?0xe0:0xf0)|(c>>(6*(k-1))));
            for(unsigned s=k-1;s;s--)out[at++]=(char)(0x80|((c>>(6*(s-1)))&63));}
    }
    out[at]=0;return 1;
}
/* REG_EXPAND_SZ: one pass over %NAME%, the Windows defaults of this system;
 * an unknown name stays as written. */
static int expand(const char *in,char *out,size_t cap)
{
    static const char *const names[]={"SystemRoot","windir","SystemDrive","ProgramFiles","CommonProgramFiles","TEMP","TMP"};
    static const char *const values[]={"C:\\WINDOWS","C:\\WINDOWS","C:","C:\\Program Files","C:\\Program Files\\Common Files",
                                       "C:\\WINDOWS\\TEMP","C:\\WINDOWS\\TEMP"};
    size_t at=0;
    while(*in){
        const char *value=NULL,*end=*in=='%'?strchr(in+1,'%'):NULL;size_t n=1;const char *from=in;
        if(end&&end>in+1)for(unsigned i=0;i<sizeof(names)/sizeof(*names);i++)
            if(strlen(names[i])==(size_t)(end-in-1)&&same_n(in+1,names[i],strlen(names[i])))value=values[i];
        if(value){from=value;n=strlen(value);in=end+1;}else in++;
        if(at+n+1>cap)return 0;memcpy(out+at,from,n);at+=n;
    }
    out[at]=0;return 1;
}
static void value_identity(unsigned hive,const char *key,const struct wr_value *v,uint8_t digest[32])
{
    struct sha256_ctx h;sha256_init(&h);uint8_t word[4];
    sha256_update(&h,"CIUKIRS2-VALUE",15);word[0]=(uint8_t)hive;sha256_update(&h,word,1);
    sha256_update(&h,key,strlen(key)+1);sha256_update(&h,v->name,strlen(v->name)+1);
    rb_put32(word,v->type);sha256_update(&h,word,4);rb_put32(word,v->bytes);sha256_update(&h,word,4);
    if(v->bytes)sha256_update(&h,v->data,v->bytes);sha256_final(&h,digest);
}

/* ---- queue keys ------------------------------------------------------------ */
#define KEYS_MAX 64u
struct queue_keys {
    struct wr_key *key[KEYS_MAX];
    char path[KEYS_MAX][200];
    unsigned phase[KEYS_MAX], ex[KEYS_MAX], hive[KEYS_MAX], count;
    int overflow;   /* fx-instacc round 4 (finding 12): a key did not fit (count or path) */
};
static struct wr_key *walk(struct wr_server *w,struct wr_key *k,const char *path)
{
    char part[96];
    while(k&&*path){size_t n=strcspn(path,"\\");if(!n||n>=sizeof(part))return NULL;memcpy(part,path,n);part[n]=0;
        k=wr_child(w,k,part);path+=n;if(*path)path++;}
    return k&&!k->deleted?k:NULL;
}
static void key_add(struct queue_keys *q,struct wr_key *k,unsigned hive,const char *path,unsigned phase,unsigned ex)
{
    if(!k)return;
    if(q->count==KEYS_MAX||strlen(path)>=sizeof(q->path[0])){q->overflow=1;return;}   /* never a partial batch */
    unsigned i=q->count++;
    q->key[i]=k;q->hive[i]=hive;q->phase[i]=phase;q->ex[i]=ex;memcpy(q->path[i],path,strlen(path)+1);
}
/* HKLM RunServicesOnce, RunOnce, then the RunOnceEx sections in name order
 * ("Depend" is not a section): KB 179365, KB 232509. */
static void machine_keys(struct rw_engine *e,struct queue_keys *q)
{
    struct wr_server *w=e->broker?e->broker->win32:NULL;q->count=0;q->overflow=0;if(!w||!w->roots[0])return;
    static const char *const names[]={"RunServicesOnce","RunOnce"};
    for(unsigned i=0;i<2;i++){
        char key[96],path[200];snprintf(key,sizeof(key),"%s%s",run_root,names[i]);snprintf(path,sizeof(path),"HKLM\\%s",key);
        key_add(q,walk(w,w->roots[0],key),0,path,i?RW_PHASE_RUNONCE:RW_PHASE_SERVICES,0);
    }
    char key[96];snprintf(key,sizeof(key),"%sRunOnceEx",run_root);
    struct wr_key *root=walk(w,w->roots[0],key);const char *last=NULL;
    while(root){
        struct wr_key *best=NULL;
        for(struct wr_key *k=w->keys;k;k=k->next){
            if(k->deleted||k->parent!=root||same(k->name,"Depend")||(last&&strcasecmp(k->name,last)<=0))continue;
            if(!best||strcasecmp(k->name,best->name)<0)best=k;
        }
        if(!best)break;
        char path[400];int n=snprintf(path,sizeof(path),"HKLM\\%s\\%s",key,best->name);
        if(n<0||(size_t)n>=sizeof(path)){q->overflow=1;break;}
        key_add(q,best,0,path,RW_PHASE_RUNONCEEX,1);last=best->name;
        if(q->overflow)break;
    }
}
static int user_keys(struct rw_engine *e,const struct rb_identity *c,struct queue_keys *q)
{
    q->count=0;q->overflow=0;if(!e->broker||!e->broker->win32)return 0;
    struct wr_key *branch=rb_user_branch(e->broker,c);if(!branch)return -EIO;
    char key[96],path[200];snprintf(key,sizeof(key),"%sRunOnce",run_root);
    snprintf(path,sizeof(path),"HKU\\%s\\%s",branch->name,key);
    key_add(q,walk(e->broker->win32,branch,key),1,path,RW_PHASE_USER,0);return 0;
}
static int pending_identity(const struct rj_queue *q,const uint8_t identity[32])
{
    for(unsigned i=0;i<rj_count(q);i++){const uint8_t *j=rj_job(q,i);unsigned st=rb_get32(j+RJ_JOB_STATE);
        if(rb_get32(j+RJ_JOB_KIND)==RJ_PROGRAM&&st!=RJ_COMPLETE&&st!=RJ_CANCELLED&&!memcmp(j+RJ_JOB_IDENTITY,identity,32))return 1;}
    return 0;
}
/* The committed sequence of the hive holding these queue keys. */
static uint64_t keys_sequence(struct rw_engine *e,const struct queue_keys *k)
{
    if(!k->count||!e->broker||!e->broker->win32)return 0;
    struct wr_hive *h=wr_hive_at(e->broker->win32,k->key[0]->hive);return h?h->sequence:0;
}
/* fx-instacc round 4 (findings 7, 9): an interrupted consumption. Only jobs
 * still CONSUMING are reconciled. While the hive's committed sequence still
 * equals the one recorded at admission, nothing was committed since: a value
 * with the job's identity is the admitted one and is removed, and the
 * removal (pending or not) is committed now. Once the sequence moved on, a
 * later commit persisted the in-memory removal the admission made in the
 * same broker step, so a matching value is a new one and stays. The flags
 * are cleared after the commit. 0, or the error (propagated: the jobs stay
 * blocked). */
static int reconcile(struct rw_engine *e,struct rj_queue *q,const struct queue_keys *k,int maintenance)
{
    uint64_t sequence=keys_sequence(e,k);
    struct wr_key *keys[RJ_JOBS];const char *names[RJ_JOBS];uint64_t ids[RJ_JOBS],clear[RJ_JOBS];
    unsigned n=0,consuming=0,cleared=0,commit=0;
    for(unsigned i=0;i<rj_count(q);i++){
        const uint8_t *j=rj_job(q,i);
        if(rb_get32(j+RJ_JOB_KIND)!=RJ_PROGRAM||!(rb_get32(j+RJ_JOB_FLAGS)&RJ_FLAG_CONSUMING))continue;
        uint64_t id=rb_get64(j);
        if(!k->count||sequence!=rb_get64(j+RJ_JOB_GENERATION)){clear[cleared++]=id;continue;}
        ids[consuming++]=id;commit=1;
        for(unsigned x=0;x<k->count;x++)for(struct wr_value *v=k->key[x]->values;v;v=v->next){
            uint8_t identity[32];value_identity(k->hive[x],k->path[x],v,identity);
            int dup=0;for(unsigned d=0;d<n;d++)dup|=keys[d]==k->key[x]&&!strcmp(names[d],v->name);
            if(!dup&&n<RJ_JOBS&&!memcmp(identity,j+RJ_JOB_IDENTITY,32)){keys[n]=k->key[x];names[n]=v->name;n++;}
        }
    }
    int r=0;
    if(commit){
        r=rb_remove_values(e->broker,keys,names,n,maintenance);   /* n 0: commit the pending removal */
        logf_(e,"[registry] restart reconcile values=%u jobs=%u error=%d",n,consuming,r);
        if(!r)for(unsigned i=0;i<consuming;i++)clear[cleared++]=ids[i];
    }
    if(cleared){int c=rj_clear_flags(q,clear,cleared,RJ_FLAG_CONSUMING);if(!r)r=c;}
    return r;
}
/* A CONSUMING job of q (its input not yet durably removed). */
static int consuming_left(const struct rj_queue *q)
{
    for(unsigned i=0;i<rj_count(q);i++){const uint8_t *j=rj_job(q,i);
        if(rb_get32(j+RJ_JOB_FLAGS)&RJ_FLAG_CONSUMING)return 1;}
    return 0;
}

/* ---- staged admission ------------------------------------------------------- */
#define SIM_MAX (2u*RJ_JOBS)
struct sim { char path[260]; int kind; uint8_t hash[32]; uint64_t size; };
struct stage {
    struct rj_spec spec[RJ_JOBS];
    uint8_t proof[RJ_JOBS][RJ_PROOF_BYTES];
    char text[RJ_JOBS][3][260];
    char command[RJ_JOBS][RW_COMMAND];
    struct wr_key *key[RJ_JOBS];
    const char *name[RJ_JOBS];
    unsigned count, values, refused, inputs, files;
    struct sim sim[SIM_MAX];
    unsigned sims;
    int overflow;
};
static struct sim *sim_find(struct stage *s,const char *path)
{for(unsigned i=0;i<s->sims;i++)if(same(s->sim[i].path,path))return s->sim+i;return NULL;}
static struct sim *sim_set(struct stage *s,const char *path)
{
    struct sim *x=sim_find(s,path);if(x)return x;if(s->sims==SIM_MAX)return NULL;
    x=s->sim+s->sims++;memset(x,0,sizeof(*x));snprintf(x->path,sizeof(x->path),"%s",path);return x;
}
/* The kind and content a path has when a line runs: the earlier lines'
 * results first, then the disk. 0 absent, 1 file (hash), 2 directory, -errno. */
static int sim_kind(struct rw_engine *e,struct stage *s,const char *path,uint8_t hash[32],uint64_t *size,int *produced)
{
    struct sim *x=sim_find(s,path);*produced=0;
    if(x){if(x->kind==1){memcpy(hash,x->hash,32);*size=x->size;*produced=1;}return x->kind;}
    int k=e->fs.kind(e->fs.context,path);if(k!=1)return k;
    int r=e->fs.hash(e->fs.context,path,hash,size);return r?r:1;
}
static struct rj_spec *stage_job(struct stage *s,unsigned kind,unsigned mask,unsigned phase)
{
    if(s->count==RJ_JOBS){s->overflow=1;return NULL;}
    unsigned i=s->count++;struct rj_spec *p=&s->spec[i];memset(p,0,sizeof(*p));memset(s->proof[i],0,RJ_PROOF_BYTES);
    s->text[i][0][0]=s->text[i][1][0]=s->text[i][2][0]=0;s->command[i][0]=0;s->key[i]=NULL;s->name[i]=NULL;
    p->kind=kind;p->mask=mask;p->phase=phase;
    p->source=s->text[i][0];p->target=s->text[i][1];p->executable=s->text[i][2];p->arguments=s->command[i];p->cwd="";
    return p;
}
static void proof(uint8_t *p,const uint8_t hash[32],uint64_t size,unsigned flags,const uint8_t *bound)
{
    memset(p,0,RJ_PROOF_BYTES);if(hash)memcpy(p,hash,32);rb_put64(p+32,size);
    if(bound){flags|=RW_PROOF_BOUND;memcpy(p+RW_PROOF_DIGEST,bound,32);}
    rb_put32(p+40,flags);
}
static char *trim(char *t)
{
    while(*t==' '||*t=='\t')t++;
    char *end=t+strlen(t);while(end>t&&(end[-1]==' '||end[-1]=='\t'||end[-1]=='\r'))*--end=0;
    return t;
}
/* fx-instacc round 4 (findings 1, 5, 6): the kernel's checks of one file
 * job's objects as `as`, and the digest of their identities. produced: the
 * source is an earlier line's result (no identity yet); touched: an earlier
 * line produces or removes the target. 0, or the refusal (-errno). */
static int bind_file(struct rw_engine *e,const struct rb_identity *as,unsigned mask,const char *a,const char *b,
                     int produced,int touched,uint8_t bound[32])
{
    struct rw_check src,dst;int r;
    if(mask==RW_RMDIR){
        r=check_as(e,as,a,RW_ACCESS_REMOVE,0,0,&src);if(r)return r;if(src.kind!=2)return -ENOTDIR;
        digest(bound,"CIUKIRS2-RMDIR",src.object,src.parent,NULL);return 0;
    }
    if(produced){r=check_as(e,as,a,0,RW_ACCESS_REMOVE,RW_CHECK_MISSING,&src);if(r)return r;memset(src.object,0,32);}
    else{r=check_as(e,as,a,mask==RW_DELETE?RW_ACCESS_REMOVE:RW_ACCESS_RENAME,0,0,&src);if(r)return r;if(src.kind!=1)return src.kind?-EISDIR:-ENOENT;}
    if(mask==RW_DELETE){digest(bound,"CIUKIRS2-DELETE",produced?NULL:src.object,src.parent,NULL);return 0;}
    r=check_as(e,as,b,RW_ACCESS_REMOVE,RW_ACCESS_ADD,RW_CHECK_MISSING,&dst);if(r)return r;
    if(dst.kind==2)return -EISDIR;
    /* the same object under two names (aliases included): nothing to move, never destroyed */
    if(same(a,b)||(!produced&&!touched&&dst.kind&&!memcmp(src.object,dst.object,32)))return -EEXIST;
    digest(bound,"CIUKIRS2-RENAME",produced?NULL:src.object,dst.parent,touched||!dst.kind?NULL:dst.object);
    return 0;
}
/* WININIT.INI [rename] ("dest=src", "NUL=file") and [DIRNUL] ("dir=flag")
 * in file order, simulated so each line is bound to the content its source
 * holds when it runs; then the file's retirement. Refused lines are
 * recorded and left out (apps/w32srv/restart.c skipped them the same way).
 * fx-instacc round 4: every line passes the kernel check as `as` and binds
 * its objects' identities; the retirement is checked first (the file is
 * one input: if it cannot be retired, no line of it is admitted). */
static int stage_wininit(struct rw_engine *e,struct stage *s,const struct rb_identity *as,int admit)
{
    uint8_t *bytes=NULL;size_t n=0;int r=e->fs.read(e->fs.context,wininit_path,&bytes,&n,RW_WININIT_LIMIT);
    if(r==-ENOENT||r==-ENOTDIR)return 0;
    if(r==-EFBIG){logf_(e,"[registry] restart wininit result=too-large");s->refused++;return 0;}
    if(r)return r;
    uint8_t file[32];sha256(bytes,n,file);
    for(unsigned i=0;i<rj_count(&e->machine);i++){const uint8_t *j=rj_job(&e->machine,i);unsigned st=rb_get32(j+RJ_JOB_STATE);
        if(rb_get32(j+RJ_JOB_KIND)==RJ_FILE&&(rb_get32(j+RJ_JOB_MASK)&RW_RETIRE)&&!memcmp(j+RJ_JOB_IDENTITY,file,32)&&
           st!=RJ_COMPLETE&&st!=RJ_CANCELLED){free(bytes);return 0;}}   /* admitted by an earlier request */
    s->inputs++;s->files++;
    if(!admit){free(bytes);return 0;}
    uint8_t retire[32];
    r=bind_file(e,as,RW_RETIRE,wininit_path,wininit_backup,0,0,retire);
    if(r){logf_(e,"[registry] restart wininit result=refused reason=retire error=%d",r);s->refused++;free(bytes);return 0;}
    char *line=malloc(1100);if(!line){free(bytes);return -ENOMEM;}
    unsigned section=0,number=0,applicable=0;size_t at=0;
    while(at<n&&!s->overflow){
        size_t start=at,end=at;while(end<n&&bytes[end]!='\n')end++;at=end<n?end+1:end;number++;
        if(end-start>=1100||memchr(bytes+start,0,end-start))continue;
        memcpy(line,bytes+start,end-start);line[end-start]=0;char *t=trim(line);
        if(!*t||*t==';')continue;
        if(*t=='['){char *close=strchr(t,']');if(close){*close=0;char *name=trim(t+1);section=same(name,"rename")?1:same(name,"DIRNUL")?2:0;}continue;}
        if(!section)continue;
        char *equals=strchr(t,'=');if(!equals)continue;
        if(++applicable>RW_WININIT_LINES){logf_(e,"[registry] restart wininit result=line-limit");break;}
        *equals=0;char *left=trim(t),*right=trim(equals+1);
        char a[260],b[260];uint8_t hash[32];uint64_t size=0;int produced=0;unsigned mask;uint32_t error=0;b[0]=0;
        if(section==2){mask=RW_RMDIR;error=rw_native(left,a,sizeof(a));if(!error&&!rw_allowed(a,mask))error=5;}
        else if(same(left,"NUL")){mask=RW_DELETE;error=rw_native(right,a,sizeof(a));if(!error&&!rw_allowed(a,mask))error=5;}
        else{mask=RW_RENAME;error=*right?rw_native(right,a,sizeof(a)):123;if(!error)error=rw_native(left,b,sizeof(b));
            if(!error&&(!rw_allowed(a,mask)||!rw_allowed(b,mask)))error=5;}
        if(error){logf_(e,"[registry] restart wininit line=%u result=refused error=%u",number,error);s->refused++;continue;}
        int k=sim_kind(e,s,a,hash,&size,&produced);
        if(k<0){logf_(e,"[registry] restart wininit line=%u result=unreadable errno=%d",number,-k);s->refused++;continue;}
        if(mask==RW_RMDIR?k!=2:k!=1){logf_(e,"[registry] restart wininit line=%u result=source-missing",number);s->refused++;continue;}
        int touched=mask==RW_RENAME&&sim_find(s,b)!=NULL;
        uint8_t bound[32];int refused=bind_file(e,as,mask,a,b,mask==RW_RMDIR?0:produced,touched,bound);
        if(refused){logf_(e,"[registry] restart wininit line=%u result=refused reason=%s error=%d",number,
                          refused==-EEXIST?"same-object":"access",refused);s->refused++;continue;}
        struct rj_spec *p=stage_job(s,RJ_FILE,mask,RW_PHASE_WININIT);if(!p)break;
        unsigned i=s->count-1;
        snprintf(s->text[i][0],260,"%s",a);if(mask==RW_RENAME)snprintf(s->text[i][1],260,"%s",b);
        p->registry_generation=number;memcpy(p->registry_identity,file,32);
        proof(s->proof[i],mask==RW_RMDIR?NULL:hash,size,(mask==RW_RMDIR?0:RW_PROOF_HASHED)|(produced?RW_PROOF_PRODUCED:0)|
              (touched?RW_PROOF_TARGET_PRODUCED:0),bound);
        struct sim *x=sim_set(s,a);if(x)x->kind=0;
        if(x&&mask==RW_RENAME){x=sim_set(s,b);if(x){x->kind=1;memcpy(x->hash,hash,32);x->size=size;}}
        if(!x){s->overflow=1;break;}
    }
    free(line);
    struct rj_spec *p=stage_job(s,RJ_FILE,RW_RETIRE,RW_PHASE_WININIT);
    if(p){unsigned i=s->count-1;snprintf(s->text[i][0],260,"%s",wininit_path);snprintf(s->text[i][1],260,"%s",wininit_backup);
        p->registry_generation=number+1;memcpy(p->registry_identity,file,32);proof(s->proof[i],file,n,RW_PROOF_HASHED,retire);}
    free(bytes);return 0;
}
/* The admission's view for the resolver: earlier WININIT lines first. */
struct sim_view { struct rw_engine *e; struct stage *s; };
static int sim_view_kind(void *ctx,const char *path)
{
    struct sim_view *v=ctx;
    struct sim *x=sim_find(v->s,path);if(x)return x->kind;
    return v->e->fs.kind(v->e->fs.context,path);
}
/* The values of one queue key, in registry order. fx-instacc round 4:
 * invalid or oversized strings are refused and kept (finding 11); a
 * command is bound to the image the production resolver finds and the
 * kernel lets `as` execute (findings 1, 4, 5); the value's hive version is
 * recorded and the job enters CONSUMING (findings 7, 9). */
static int stage_values(struct rw_engine *e,struct stage *s,const struct rj_queue *q,const struct queue_keys *k,unsigned at,
                        const struct rb_identity *as,int admit)
{
    char *text=malloc(2*RW_COMMAND);if(!text)return -ENOMEM;char *expanded=text+RW_COMMAND;int error=0;
    unsigned phase=k->phase[at];uint64_t sequence=keys_sequence(e,k);
    for(struct wr_value *v=k->key[at]->values;v&&!s->overflow;v=v->next){
        uint8_t identity[32];value_identity(k->hive[at],k->path[at],v,identity);
        if(pending_identity(q,identity))continue;   /* already held by a job */
        s->inputs++;
        if(!admit)continue;
        unsigned mask=RW_CONSUME;text[0]=0;const char *refusal=NULL;
        if(v->type==1||v->type==2){
            if(!utf8(v->data,v->bytes,text,RW_COMMAND))refusal=v->bytes/2>=RW_COMMAND?"too-long":"invalid-string";
            else{
                mask=RW_LAUNCH;
                if(v->type==2){if(expand(text,expanded,RW_COMMAND))memmove(text,expanded,strlen(expanded)+1);else refusal="too-long";}
                /* RunOnceEx: "||command"; "dll|function|args" is consumed (no in-process call) */
                if(!refusal&&k->ex[at]){if(text[0]=='|'&&text[1]=='|'&&text[2])memmove(text,text+2,strlen(text+2)+1);else mask=RW_CONSUME;}
                if(!refusal&&mask==RW_LAUNCH){char *t=trim(text);if(!*t)mask=RW_CONSUME;else if(t!=text)memmove(text,t,strlen(t)+1);}
            }
        }
        if(refusal){logf_(e,"[registry] restart value phase=%u result=refused reason=%s",phase,refusal);s->refused++;continue;}
        struct rj_spec *p=stage_job(s,RJ_PROGRAM,mask,phase);if(!p)break;
        unsigned i=s->count-1;uint8_t hash[32]={0};uint64_t size=0;
        p->cwd="/WINDOWS";memcpy(p->registry_identity,identity,32);
        p->registry_generation=sequence;p->flags=RJ_FLAG_CONSUMING;
        if(mask==RW_LAUNCH){
            struct sim_view view={e,s};char *spelling=s->text[i][1],*native=s->text[i][2];
            int r=resolve_image(sim_view_kind,&view,text,"C:\\WINDOWS",native,spelling);
            if(r<0&&r!=-EACCES&&r!=-EISDIR&&r!=-ENAMETOOLONG){error=r;s->count--;break;}
            unsigned flags=0;uint8_t bound[32];const uint8_t *binding=NULL;
            if(r==1){
                struct sim *x=sim_find(s,native);struct rw_check c;
                if(x&&x->kind==1){   /* an earlier WININIT line puts it there: bound to that content */
                    memcpy(hash,x->hash,32);size=x->size;flags=RW_PROOF_HASHED|RW_PROOF_PRODUCED;
                    if(check_as(e,as,native,0,RW_ACCESS_READ,RW_CHECK_MISSING,&c))flags=RW_PROOF_UNRESOLVED;}
                else{
                    int ok=check_as(e,as,native,RW_ACCESS_READ|RW_ACCESS_EXEC,0,0,&c);
                    if(!ok&&c.kind==1&&!e->fs.hash(e->fs.context,native,hash,&size)){
                        flags=RW_PROOF_HASHED;digest(bound,"CIUKIRS2-EXEC",c.object,c.parent,NULL);binding=bound;}
                    else flags=RW_PROOF_UNRESOLVED;
                }
            }else flags=RW_PROOF_UNRESOLVED;
            if(!(flags&RW_PROOF_HASHED)){spelling[0]=0;strcpy(native,"/");
                logf_(e,"[registry] restart value phase=%u result=unresolved",phase);}
            size_t len=strlen(text);
            /* every string fits the record (contract: reject, never truncate) */
            if(192+1+strlen(spelling)+1+strlen(native)+1+len+1+sizeof("/WINDOWS")>RJ_RECORD){
                s->count--;s->refused++;logf_(e,"[registry] restart value phase=%u result=refused reason=too-long",phase);continue;}
            memcpy(s->command[i],text,len+1);
            proof(s->proof[i],(flags&RW_PROOF_HASHED)?hash:NULL,size,flags,binding);
        }else{strcpy(s->text[i][2],"/");proof(s->proof[i],NULL,0,0,NULL);}
        s->key[i]=k->key[at];s->name[i]=v->name;s->values++;
    }
    free(text);return error;
}

/* ---- the journals' backend ---------------------------------------------------- */
static int b_read(void *ctx,unsigned scope,uint32_t uid,uint8_t **out,size_t *n)
{struct rw_engine *e=ctx;return rj_store_read(scope==RJ_MACHINE?&e->machine_store:&e->personal_store,scope,uid,out,n);}
static int b_write(void *ctx,unsigned scope,uint32_t uid,const void *v,size_t n)
{struct rw_engine *e=ctx;return rj_store_write(scope==RJ_MACHINE?&e->machine_store:&e->personal_store,scope,uid,v,n);}
static int b_account(void *ctx,uint32_t uid,struct rb_identity *out,int *enabled)
{struct rw_engine *e=ctx;return e->account?e->account(e->account_context,uid,out,enabled):-EIO;}
/* fx-instacc round 4 (findings 1, 4, 5): at apply/replay every object is
 * checked again by the kernel as the initiator's current account and its
 * identity digest recomputed; a change cancels the job (-ESTALE, recorded).
 * An interrupted apply (APPLY_REQUIRED/APPLIED) whose source is gone is
 * left to b_apply, which recognizes a finished move by its content. */
static int rebind_file(struct rw_engine *e,const struct rb_identity *c,const uint8_t *job)
{
    unsigned mask=rb_get32(job+RJ_JOB_MASK),state=rb_get32(job+RJ_JOB_STATE),line=(unsigned)rb_get64(job+RJ_JOB_GENERATION);
    const uint8_t *p=job+RJ_JOB_PROOF;unsigned flags=rb_get32(p+40);
    const char *a=rj_string(job,0),*b=rj_string(job,1);
    if(!(flags&RW_PROOF_BOUND)){logf_(e,"[registry] restart wininit line=%u result=unbound",line);return -ESTALE;}
    int produced=mask!=RW_RMDIR&&(flags&RW_PROOF_PRODUCED),recovering=state==RJ_APPLY_REQUIRED||state==RJ_APPLIED;
    struct rw_check now;int r=check_as(e,c,a,0,RW_ACCESS_REMOVE,RW_CHECK_MISSING,&now);
    if(r){logf_(e,"[registry] restart wininit line=%u result=refused error=%d",line,r);return r;}
    /* gone: an interrupted move, a retired WININIT.INI or a deleted name; b_apply decides and records */
    if(!now.kind&&(recovering||mask!=RW_RENAME))return 0;
    uint8_t d[32];
    if(mask==RW_DELETE||mask==RW_RMDIR){
        r=check_as(e,c,a,RW_ACCESS_REMOVE,0,0,&now);
        if(r){logf_(e,"[registry] restart wininit line=%u result=refused error=%d",line,r);return r;}
        if(mask==RW_RMDIR)digest(d,"CIUKIRS2-RMDIR",now.object,now.parent,NULL);
        else digest(d,"CIUKIRS2-DELETE",produced?NULL:now.object,now.parent,NULL);
    }else{
        r=bind_file(e,c,mask,a,b,produced,(flags&RW_PROOF_TARGET_PRODUCED)!=0,d);
        if(r){logf_(e,"[registry] restart wininit line=%u result=%s error=%d",line,r==-EEXIST?"same-object":"refused",r);
            return r==-EEXIST?-EINVAL:r;}
    }
    if(memcmp(d,p+RW_PROOF_DIGEST,32)){logf_(e,"[registry] restart wininit line=%u result=replaced",line);return -ESTALE;}
    return 0;
}
static int b_authorize(void *ctx,uintptr_t lease,const struct rb_identity *c,unsigned scope,uint8_t *job,int replay)
{
    struct rw_engine *e=ctx;
    unsigned kind=rb_get32(job+RJ_JOB_KIND),mask=rb_get32(job+RJ_JOB_MASK);
    const char *a=rj_string(job,0),*b=rj_string(job,1),*exe=rj_string(job,2);
    if(kind==RJ_FILE){
        if(scope!=RJ_MACHINE||(mask!=RW_RENAME&&mask!=RW_DELETE&&mask!=RW_RMDIR&&mask!=RW_RETIRE))return -EACCES;
        if(!rw_allowed(a,mask)||(mask==RW_RENAME||mask==RW_RETIRE?!rw_allowed(b,mask):*b!=0))return -EACCES;
        if(mask==RW_RETIRE&&(!same(a,wininit_path)||!same(b,wininit_backup)))return -EACCES;
        if(replay&&lease)return -EACCES;   /* file work is the broker's own maintenance */
        if(replay){int r=rebind_file(e,c,job);if(r)return r;}
    }else if(kind==RJ_PROGRAM){
        if((mask!=RW_LAUNCH&&mask!=RW_CONSUME)||*a)return -EACCES;
        if(mask==RW_CONSUME&&*b)return -EACCES;
        if(replay&&mask==RW_LAUNCH){
            const uint8_t *p=job+RJ_JOB_PROOF;unsigned flags=rb_get32(p+40);
            /* finding 4: only a bound image is ever handed */
            if(!(flags&RW_PROOF_HASHED)||!*b||*exe!='/'||!exe[1]){logf_(e,"[registry] restart program result=unresolved");return -ESTALE;}
            struct rw_check now;int r=check_as(e,c,exe,RW_ACCESS_READ|RW_ACCESS_EXEC,0,RW_CHECK_MISSING,&now);
            if(r==-EACCES||r==-EROFS){logf_(e,"[registry] restart program result=refused error=%d",r);return -ESTALE;}
            if(r)return r;
            if(now.kind!=1){logf_(e,"[registry] restart program result=missing");return -ESTALE;}
            uint8_t h[32];uint64_t size=0;r=e->fs.hash(e->fs.context,exe,h,&size);
            if(r==-ENOENT||r==-ENOTDIR||r==-EISDIR){logf_(e,"[registry] restart program result=missing");return -ESTALE;}
            if(r)return r;
            if(memcmp(h,p,32)||size!=rb_get64(p+32)){logf_(e,"[registry] restart program result=replaced");return -ESTALE;}
            if(flags&RW_PROOF_BOUND){uint8_t d[32];digest(d,"CIUKIRS2-EXEC",now.object,now.parent,NULL);
                if(memcmp(d,p+RW_PROOF_DIGEST,32)){logf_(e,"[registry] restart program result=replaced");return -ESTALE;}}
        }
    }else return -EACCES;
    if(!replay){
        if(!e->staged||e->staged_at>=e->staged_count)return -EINVAL;
        memcpy(job+RJ_JOB_PROOF,e->staged+(size_t)e->staged_at++*RJ_PROOF_BYTES,RJ_PROOF_BYTES);
    }
    return 0;
}
static int matches(struct rw_engine *e,const char *path,const uint8_t *p,int *kind)
{
    uint8_t h[32];uint64_t size=0;*kind=e->fs.kind(e->fs.context,path);if(*kind!=1)return *kind<0?*kind:0;
    int r=e->fs.hash(e->fs.context,path,h,&size);if(r)return r;
    return !memcmp(h,p,32)&&size==rb_get64(p+32);
}
/* Idempotent against the recorded content: a step already done is
 * recognized, a replaced object is never acted on (-ESTALE). The kernel
 * checks and identities were verified just before (b_authorize). */
static int b_apply(void *ctx,uintptr_t lease,const uint8_t *job)
{
    struct rw_engine *e=ctx;if(lease)return -EACCES;
    unsigned mask=rb_get32(job+RJ_JOB_MASK),line=(unsigned)rb_get64(job+RJ_JOB_GENERATION);
    const char *a=rj_string(job,0),*b=rj_string(job,1);const uint8_t *p=job+RJ_JOB_PROOF;
    const char *op=mask==RW_RENAME?"rename":mask==RW_DELETE?"delete":mask==RW_RMDIR?"rmdir":"retire";
    int kind=0,r;
    if(mask==RW_RMDIR){
        kind=e->fs.kind(e->fs.context,a);if(kind<0)return kind;
        if(!kind){logf_(e,"[registry] restart wininit line=%u op=rmdir result=done",line);return 0;}
        if(kind!=2){logf_(e,"[registry] restart wininit line=%u op=rmdir result=not-directory",line);return -ENOTDIR;}
        r=e->fs.rmdir(e->fs.context,a);
        if(r){logf_(e,"[registry] restart wininit line=%u op=rmdir result=error errno=%d",line,-r);return r==-EEXIST?-ENOTEMPTY:r;}
        r=e->fs.sync(e->fs.context,a);if(r)return r;
        logf_(e,"[registry] restart wininit line=%u op=rmdir",line);return 0;
    }
    int match=matches(e,a,p,&kind);if(match<0)return match;
    if(mask==RW_DELETE){
        if(!kind){logf_(e,"[registry] restart wininit line=%u op=delete result=done",line);return 0;}
        if(!match){logf_(e,"[registry] restart wininit line=%u op=delete result=replaced",line);return -ESTALE;}
        r=e->fs.unlink(e->fs.context,a);if(!r)r=e->fs.sync(e->fs.context,a);
        if(r){logf_(e,"[registry] restart wininit line=%u op=delete result=error errno=%d",line,-r);return r;}
        logf_(e,"[registry] restart wininit line=%u op=delete",line);return 0;
    }
    if(match){
        /* finding 6: one replacing move; a refusal leaves both names as they were */
        r=e->fs.rename(e->fs.context,a,b);if(!r)r=e->fs.sync(e->fs.context,b);
        if(r){logf_(e,"[registry] restart wininit line=%u op=%s result=error errno=%d",line,op,-r);return r;}
        logf_(e,"[registry] restart wininit line=%u op=%s",line,op);return 0;
    }
    if(!kind){
        int target=0;int done=matches(e,b,p,&target);if(done<0)return done;
        if(done){logf_(e,"[registry] restart wininit line=%u op=%s result=done",line,op);return 0;}
        if(mask==RW_RETIRE){logf_(e,"[registry] restart wininit op=retire result=absent");return 0;}
        logf_(e,"[registry] restart wininit line=%u op=rename result=source-missing",line);return -ESTALE;
    }
    /* a rewritten WININIT.INI is unowned input again (legacy quarantine) */
    logf_(e,"[registry] restart wininit line=%u op=%s result=replaced",line,op);return -ESTALE;
}
/* finding 3: a command is prepared for the reply and stays HANDED until
 * the link acknowledges it; a consumed value (no process) completes now.
 * finding 4: the bound image is handed separately from the command. */
static int b_launch(void *ctx,uintptr_t lease,const uint8_t *job)
{
    struct rw_engine *e=ctx;if(!lease)return -EACCES;
    if(rb_get32(job+RJ_JOB_MASK)&RW_LAUNCH){
        const char *command=rj_string(job,3),*image=rj_string(job,1);size_t n=strlen(command),m=strlen(image);
        if(!n||n>=sizeof(e->handoff)||!m||m>=sizeof(e->handoff_image))return -E2BIG;
        memcpy(e->handoff,command,n+1);memcpy(e->handoff_image,image,m+1);e->handoff_id=rb_get64(job);e->handed_command=1;
        return 0;
    }
    e->handoff[0]=0;e->handoff_image[0]=0;e->handed_command=0;return 1;
}
static struct rj_backend backend(struct rw_engine *e)
{return (struct rj_backend){e,b_read,b_write,b_account,b_authorize,b_apply,b_launch,NULL};}

/* ---- engine --------------------------------------------------------------------- */
int rw_init(struct rw_engine *e,struct rb_broker *b,const struct rw_fs *fs,const char *machine_dir,const char *journal_root,
            int (*account)(void *,uint32_t,struct rb_identity *,int *),void *account_context,
            void (*log)(void *,const char *),void *log_context,uint32_t boot)
{
    if(!e||!b||!fs||!fs->read||!fs->hash||!fs->kind||!fs->rename||!fs->unlink||!fs->rmdir||!fs->sync||
       !machine_dir||*machine_dir!='/'||strlen(machine_dir)>=sizeof(e->machine_dir)||
       !journal_root||strlen(journal_root)>=sizeof(e->journal_root)||!account)return -EINVAL;
    memset(e,0,sizeof(*e));e->broker=b;e->fs=*fs;e->account=account;e->account_context=account_context;
    e->log=log;e->log_context=log_context;e->boot=boot;
    memcpy(e->machine_dir,machine_dir,strlen(machine_dir)+1);memcpy(e->journal_root,journal_root,strlen(journal_root)+1);
    return 0;
}
void rw_destroy(struct rw_engine *e){if(!e)return;if(e->open)rj_close(&e->machine);memset(e,0,sizeof(*e));}
int rw_boot(struct rw_engine *e,const uint32_t sid[3],uint64_t volume)
{
    if(!e||!sid||!volume)return -EINVAL;if(e->ready)return 0;
    if(!e->open){
        struct rj_io io;int r=rj_posix_io(&e->machine_posix,e->machine_dir,&io);
        if(!r)r=rj_store_init(&e->machine_store,&io,RJ_MACHINE,0,sid,volume);
        struct rj_backend b=backend(e);
        if(!r)r=rj_open(&e->machine,&e->broker->authority,&b,RJ_MACHINE,0,sid,volume);
        if(r){logf_(e,"[registry] restart machine journal unavailable error=%d",r);return r;}
        e->machine.boot=e->boot;   /* finding 8: the kernel's boot counter */
        memcpy(e->sid,sid,sizeof(e->sid));e->volume=volume;e->open=1;
    }
    struct queue_keys *k=malloc(sizeof(*k));if(!k)return -ENOMEM;
    machine_keys(e,k);int r=reconcile(e,&e->machine,k,1);free(k);
    if(r)return r;
    unsigned jobs=rj_count(&e->machine);struct rj_maintenance m;r=rj_maintain(&e->machine,&m);
    if(!r)r=rj_compact(&e->machine,0);   /* finished work leaves the 64-record bound */
    logf_(e,"[registry] restart boot jobs=%u applied=%u held=%u cancelled=%u failed=%u deferred=%u programs=%u uncertain=%u waiting=%u kept=%u boot=%u error=%d",
          jobs,m.applied,m.held,m.cancelled,m.failed,m.deferred,m.programs,m.uncertain,m.waiting,rj_count(&e->machine),e->boot,r?r:m.error);
    if(r)return r;
    e->ready=1;return 0;
}
static int personal_open(struct rw_engine *e,const struct rb_identity *c,struct rj_queue *q)
{
    if(!c->uid||!memchr(c->profile,0,sizeof(c->profile))||c->profile[0]!='/')return -EINVAL;
    char dir[192];int n=snprintf(dir,sizeof(dir),"%s%s/Settings",e->journal_root,c->profile);
    if(n<0||(size_t)n>=sizeof(dir)-sizeof("/Restart"))return -ENAMETOOLONG;
    if(mkdir(dir,0700)&&errno!=EEXIST)return -errno;
    strcat(dir,"/Restart");
    struct rj_posix *px=malloc(sizeof(*px));if(!px)return -ENOMEM;
    struct rj_io io;int r=rj_posix_io(px,dir,&io);
    if(!r)r=rj_store_init(&e->personal_store,&io,RJ_PERSONAL,c->uid,e->sid,e->volume);
    struct rj_backend b=backend(e);
    if(!r)r=rj_open(q,&e->broker->authority,&b,RJ_PERSONAL,c->uid,e->sid,e->volume);
    /* rj_store keeps the io context: the posix record lives as long as the store */
    if(r){free(px);memset(&e->personal_store,0,sizeof(e->personal_store));return r;}
    q->boot=e->boot;
    return 0;
}
static void personal_close(struct rw_engine *e,struct rj_queue *q)
{
    rj_close(q);free(e->personal_store.io.context);memset(&e->personal_store,0,sizeof(e->personal_store));
}
/* One admission: hold rules (finding 8), CONSUMING (finding 7), then the
 * removal of the moved values and the flags cleared once it is durable. */
static int admit(struct rw_engine *e,struct rj_queue *q,uintptr_t lease,struct stage *s,uint32_t hold_boot,uint32_t hold_session,
                 unsigned *jobs)
{
    *jobs=0;
    if(s->overflow){logf_(e,"[registry] restart admit result=overflow jobs=%u",s->count);return -ENOSPC;}   /* finding 12: never a partial batch */
    if(!s->count)return 0;
    if(s->count<=RJ_JOBS){int c=rj_compact(q,s->count);if(c)return c;}
    if(s->overflow||rj_count(q)+s->count>RJ_JOBS){logf_(e,"[registry] restart admit result=overflow jobs=%u",s->count);return -ENOSPC;}
    for(unsigned i=0;i<s->count;i++){s->spec[i].hold_boot=hold_boot;s->spec[i].hold_session=hold_session;if(!s->key[i])s->spec[i].flags=0;}
    uint64_t *ids=malloc(sizeof(*ids)*s->count);if(!ids)return -ENOMEM;
    e->staged=&s->proof[0][0];e->staged_count=s->count;e->staged_at=0;
    int r=rj_admit_batch(q,lease,s->spec,s->count,ids);
    e->staged=NULL;e->staged_count=e->staged_at=0;
    if(r){free(ids);return r;}
    *jobs=s->count;
    struct wr_key *keys[RJ_JOBS];const char *names[RJ_JOBS];uint64_t moved[RJ_JOBS];unsigned n=0;
    for(unsigned i=0;i<s->count;i++)if(s->key[i]){keys[n]=s->key[i];names[n]=s->name[i];moved[n]=ids[i];n++;}
    free(ids);
    /* moved: removed before it can run anywhere else; while the removal is
     * not durable the jobs stay CONSUMING (never replayed) and the next
     * STATUS/NEXT/boot step completes it (reconcile) */
    if(n){
        int d=rb_remove_values(e->broker,keys,names,n,0);
        if(d)logf_(e,"[registry] restart admit values=%u commit-error=%d",n,d);
        else{d=rj_clear_flags(q,moved,n,RJ_FLAG_CONSUMING);if(d)logf_(e,"[registry] restart admit values=%u seal-error=%d",n,d);}
    }
    return 0;
}
static int stage_machine(struct rw_engine *e,struct stage *s,const struct rb_identity *as,int do_admit)
{
    int r=stage_wininit(e,s,as,do_admit);if(r)return r;
    struct queue_keys *k=malloc(sizeof(*k));if(!k)return -ENOMEM;
    machine_keys(e,k);
    if(k->overflow&&do_admit){logf_(e,"[registry] restart admit result=overflow reason=runonceex-keys");s->overflow=1;}   /* finding 12 */
    for(unsigned i=0;i<k->count&&!r&&!s->overflow;i++)r=stage_values(e,s,&e->machine,k,i,as,do_admit);
    if(k->overflow&&!do_admit)s->inputs++;
    free(k);return r;
}
/* An initiator's account now: 1 an enabled administrator, 0 disabled or
 * demoted (held), -ESRCH deleted (finding 10), other -errno. */
static int initiator_state(struct rw_engine *e,uint32_t uid)
{
    struct rb_identity now={0};int enabled=0;int r=e->account(e->account_context,uid,&now,&enabled);
    if(r)return r;return enabled&&now.uid==uid&&admin(&now)?1:0;
}
static int authorized_now(struct rw_engine *e,uint32_t uid,int *ok)
{int r=initiator_state(e,uid);if(r==-ESRCH){*ok=0;return 0;}if(r<0)return r;*ok=r;return 0;}
static int held_jobs(struct rw_engine *e,unsigned *held)
{
    *held=0;uint32_t checked[RJ_JOBS];int verdict[RJ_JOBS];unsigned n=0;
    for(unsigned i=0;i<rj_count(&e->machine);i++){
        const uint8_t *j=rj_job(&e->machine,i);if(rb_get32(j+RJ_JOB_STATE)!=RJ_PREPARED)continue;
        uint32_t uid=rb_get32(j+RJ_JOB_UID);int ok=-1;
        for(unsigned k=0;k<n;k++)if(checked[k]==uid)ok=verdict[k];
        if(ok<0){ok=initiator_state(e,uid);if(ok==-ESRCH)ok=1;   /* deleted: cancelled by the boot step, not held */
            else if(ok<0)return ok;checked[n]=uid;verdict[n++]=ok;}
        if(!ok)(*held)++;
    }
    return 0;
}
/* fx-instacc round 4 (finding 2): the logon's admission of the caller's raw
 * HKCU RunOnce values, once per logon session (personal header). */
static int admit_personal(struct rw_engine *e,struct rb_link *l,const struct rb_identity *c,int logon,unsigned *personal,unsigned *refused)
{
    *personal=0;
    struct rj_queue q;int p=personal_open(e,c,&q);if(p)return p;
    uint32_t boot=0,session=0;
    if(logon){p=rj_logon_get(&q,&boot,&session);
        if(!p&&boot==e->boot&&session==c->session){personal_close(e,&q);return 0;}}   /* this logon already admitted */
    struct queue_keys *k=malloc(sizeof(*k));struct stage *s=calloc(1,sizeof(*s));
    if(!k||!s)p=-ENOMEM;
    if(!p)p=user_keys(e,c,k);
    if(!p&&k->count)p=reconcile(e,&q,k,0);
    if(!p&&k->count)p=stage_values(e,s,&q,k,0,c,1);
    /* personal work: eligible in another logon session (session end), or in this one (its logon) */
    if(!p)p=admit(e,&q,l->retained,s,e->boot,logon?0u:c->session,personal);
    if(!p&&logon)p=rj_logon_set(&q,e->boot,c->session);
    if(s)*refused+=s->refused;
    free(k);free(s);personal_close(e,&q);return p;
}
static int op_admit(struct rw_engine *e,struct rb_link *l,const struct rb_identity *c,uint32_t flags,uint8_t *out)
{
    unsigned machine=0,personal=0,pending=0,refused=0;int r=0,is_admin=admin(c);
    if(!e->boot){
        /* finding 8: without the kernel's boot identity nothing can be held for the next start */
        logf_(e,"[registry] restart admit uid=%u result=refused reason=boot-unknown",c->uid);return -EAGAIN;
    }
    if(!(flags&RB_ADMIT_LOGON)){
        struct stage *s=calloc(1,sizeof(*s));if(!s)return -ENOMEM;
        r=stage_machine(e,s,c,is_admin);
        if(!r&&is_admin){r=admit(e,&e->machine,l->retained,s,e->boot,0,&machine);if(r==-EACCES){pending=s->inputs;r=0;}}
        else if(!r)pending=s->inputs;
        refused=s->refused;free(s);
    }
    int machine_error=r;
    /* personal: the caller's own HKCU RunOnce, any account */
    int p=admit_personal(e,l,c,(flags&RB_ADMIT_LOGON)!=0,&personal,&refused);
    if(p)logf_(e,"[registry] restart admit uid=%u personal-error=%d",c->uid,p);
    logf_(e,"[registry] restart admit uid=%u session=%u flags=%x machine=%u personal=%u pending=%u refused=%u error=%d",
          c->uid,c->session,flags,machine,personal,pending,refused,machine_error);
    rb_put32(out+4,machine);rb_put32(out+8,personal);rb_put32(out+12,pending);rb_put32(out+16,refused);rb_put32(out+20,is_admin?1u:0u);
    return machine_error?machine_error:(flags&RB_ADMIT_LOGON)?p:0;
}
static unsigned queue_number(unsigned phase)
{return phase==RW_PHASE_SERVICES?0u:phase==RW_PHASE_RUNONCE?1u:phase==RW_PHASE_RUNONCEEX?3u:2u;}
/* Program jobs wait for their initiator's file work admitted before them
 * (the WININIT lines of the same restart, applied by the next boot step):
 * a RunOnce command may need a file WININIT puts in place (Windows 9x runs
 * WININIT before RunOnce). personal: any such file work. */
static int file_work_before(const struct rj_queue *machine,uint32_t uid,uint64_t id,int personal)
{
    for(unsigned i=0;i<rj_count(machine);i++){
        const uint8_t *j=rj_job(machine,i);unsigned st=rb_get32(j+RJ_JOB_STATE);
        if(rb_get32(j+RJ_JOB_KIND)!=RJ_FILE||rb_get32(j+RJ_JOB_UID)!=uid||
           (st!=RJ_PREPARED&&st!=RJ_APPLY_REQUIRED&&st!=RJ_APPLIED))continue;
        if(personal||rb_get64(j)<id)return 1;
    }
    return 0;
}
/* fx-instacc round 4: ready = PREPARED, the caller's, its input durably
 * consumed (finding 7), eligible in this boot/session (finding 8). */
static int ready(const struct rw_engine *e,const struct rj_queue *q,const uint8_t *j,const struct rb_identity *c)
{
    return rb_get32(j+RJ_JOB_KIND)==RJ_PROGRAM&&rb_get32(j+RJ_JOB_STATE)==RJ_PREPARED&&rb_get32(j+RJ_JOB_UID)==c->uid&&
           !(rb_get32(j+RJ_JOB_FLAGS)&RJ_FLAG_CONSUMING)&&rj_eligible(j,q==&e->machine?RJ_MACHINE:RJ_PERSONAL,e->boot,c->session)&&
           !file_work_before(&e->machine,c->uid,rb_get64(j),q!=&e->machine);
}
/* The next pending program job of the caller in q, in phase order. */
static int next_job(const struct rw_engine *e,const struct rj_queue *q,const struct rb_identity *c,const uint8_t *skip,uint64_t *id,unsigned *phase)
{
    int found=0;unsigned best_phase=0;uint64_t best=0;
    for(unsigned i=0;i<rj_count(q);i++){
        const uint8_t *j=rj_job(q,i);
        if(skip[i]||!ready(e,q,j,c))continue;
        unsigned ph=rb_get32(j+RJ_JOB_PHASE);uint64_t jid=rb_get64(j);
        if(!found||ph<best_phase||(ph==best_phase&&jid<best)){found=1;best_phase=ph;best=jid;}
    }
    if(found){*id=best;*phase=best_phase;}
    return found;
}
static unsigned index_of(const struct rj_queue *q,uint64_t id)
{for(unsigned i=0;i<rj_count(q);i++)if(rb_get64(rj_job(q,i))==id)return i;return RJ_JOBS;}
/* Replays jobs of q until one hands a command; consumed values continue.
 * finding 3: a handed command stays HANDED, recorded as this link's
 * outstanding hand-off until RB_RESTART_DONE. */
static int replay(struct rw_engine *e,struct rj_queue *q,struct rb_link *l,const struct rb_identity *c,unsigned slot,
                  uint8_t *out,size_t cap,size_t *used,int *handed)
{
    uint8_t skip[RJ_JOBS]={0};*handed=0;
    for(unsigned guard=0;guard<RJ_JOBS;guard++){
        uint64_t id=0;unsigned phase=0;if(!next_job(e,q,c,skip,&id,&phase))return 0;
        e->handoff[0]=0;e->handoff_image[0]=0;e->handed_command=0;
        int r=rj_replay(q,l->retained,id);
        if(r==-ESTALE){int x=rj_cancel(q,id);logf_(e,"[registry] restart program job=%llu result=cancelled error=%d",(unsigned long long)id,x);
            if(x)return x;continue;}
        if(r==-EACCES||r==-ENOENT||r==-EBUSY){unsigned at=index_of(q,id);if(at>=RJ_JOBS)return -EIO;skip[at]=1;continue;}   /* held */
        if(r)return r;
        e->handed[slot]++;
        logf_(e,"[registry] restart hand uid=%u job=%llu queue=%u handed=%u%s",c->uid,(unsigned long long)id,queue_number(phase),
              e->handed[slot],e->handed_command?"":" consumed=1");
        if(!e->handed_command)continue;
        size_t n=strlen(e->handoff)+1,m=strlen(e->handoff_image)+1;if(cap<RB_RESTART_RECORD+n+m)return -E2BIG;
        rb_put32(out+4,0);rb_put32(out+8,queue_number(phase));rb_put32(out+12,e->handed[slot]);rb_put32(out+16,(uint32_t)n);
        rb_put32(out+20,(uint32_t)m);rb_put64(out+24,id);
        memcpy(out+RB_RESTART_RECORD,e->handoff,n);memcpy(out+RB_RESTART_RECORD+n,e->handoff_image,m);
        *used=RB_RESTART_RECORD+n+m;*handed=1;
        e->outstanding[slot]=(struct rw_outstanding){l->retained,id,q==&e->machine?RJ_MACHINE:RJ_PERSONAL};
        return 0;
    }
    return 0;
}
/* Program jobs the caller's replay can hand now, and its uncertain ones. */
static void count_programs(const struct rw_engine *e,const struct rj_queue *q,const struct rb_identity *c,unsigned *programs,unsigned *uncertain)
{
    for(unsigned i=0;i<rj_count(q);i++){const uint8_t *j=rj_job(q,i);
        if(rb_get32(j+RJ_JOB_KIND)!=RJ_PROGRAM||rb_get32(j+RJ_JOB_UID)!=c->uid)continue;
        if(ready(e,q,j,c))(*programs)++;else if(rb_get32(j+RJ_JOB_STATE)==RJ_HANDED)(*uncertain)++;}
}
/* The machine queue's interrupted consumptions, before anything counts it. */
static int machine_consumption(struct rw_engine *e)
{
    if(!consuming_left(&e->machine))return 0;
    struct queue_keys *k=malloc(sizeof(*k));if(!k)return -ENOMEM;
    machine_keys(e,k);int r=reconcile(e,&e->machine,k,0);free(k);return r;
}
static int personal_consumption(struct rw_engine *e,const struct rb_identity *c,struct rj_queue *q)
{
    if(!consuming_left(q))return 0;
    struct queue_keys *k=malloc(sizeof(*k));if(!k)return -ENOMEM;
    int r=user_keys(e,c,k);if(!r)r=reconcile(e,q,k,0);free(k);return r;
}
static int op_status(struct rw_engine *e,const struct rb_identity *c,uint8_t *out)
{
    unsigned programs=0,personal=0,uncertain=0,held=0;int r=0,ok=0;
    r=machine_consumption(e);if(r)return r;   /* finding 7: propagated, never "ready" */
    r=authorized_now(e,c->uid,&ok);if(r)return r;
    if(ok)count_programs(e,&e->machine,c,&programs,&uncertain);
    struct rj_queue q;int p=personal_open(e,c,&q);
    if(!p){
        p=personal_consumption(e,c,&q);
        if(!p)count_programs(e,&q,c,&personal,&uncertain);
        personal_close(e,&q);
        if(p)return p;
    }
    r=held_jobs(e,&held);if(r)return r;
    struct stage *s=calloc(1,sizeof(*s));if(!s)return -ENOMEM;
    r=stage_machine(e,s,c,0);unsigned inputs=s->inputs,files=s->files;free(s);if(r)return r;
    rb_put32(out+4,programs);rb_put32(out+8,held);rb_put32(out+12,uncertain);rb_put32(out+16,inputs);
    rb_put32(out+20,(admin(c)?1u:0u)|(files?2u:0u));rb_put32(out+24,personal);
    return 0;
}
static int op_next(struct rw_engine *e,struct rb_link *l,unsigned slot,const struct rb_identity *c,uint32_t action,uint8_t *out,size_t cap,size_t *used)
{
    if(action==0){
        e->handed[slot]=0;rb_put32(out+4,0);
        logf_(e,"[registry] restart replay begin uid=%u session=%u",c->uid,c->session);return 0;
    }
    if(action==2){
        unsigned programs=0,uncertain=0;int ok=0;int r=authorized_now(e,c->uid,&ok);if(r)return r;
        if(ok)count_programs(e,&e->machine,c,&programs,&uncertain);
        rb_put32(out+4,programs?2u:1u);rb_put32(out+12,e->handed[slot]);
        logf_(e,"[registry] restart replay end uid=%u handed=%u left=%u uncertain=%u",c->uid,e->handed[slot],programs,uncertain);return 0;
    }
    if(action!=1&&action!=3)return -EINVAL;
    /* finding 3: one hand-off at a time per link, acknowledged first */
    if(e->outstanding[slot].retained==l->retained&&e->outstanding[slot].id)return -EBUSY;
    int handed=0,r;
    if(action==1){   /* the synchronous machine phases (finding 13: personal jobs apart) */
        r=machine_consumption(e);if(r)return r;
        r=replay(e,&e->machine,l,c,slot,out,cap,used,&handed);
    }else{
        struct rj_queue q;r=personal_open(e,c,&q);
        if(!r){r=personal_consumption(e,c,&q);
            if(!r)r=replay(e,&q,l,c,slot,out,cap,used,&handed);
            if(!r&&!handed)(void)rj_compact(&q,0);
            personal_close(e,&q);}
        else{logf_(e,"[registry] restart personal journal uid=%u error=%d",c->uid,r);r=0;}
    }
    if(r||handed)return r;
    rb_put32(out+4,1);rb_put32(out+12,e->handed[slot]);*used=RB_RESTART_RECORD;return 0;
}
/* fx-instacc round 4 (finding 3): the acknowledgement of this link's
 * outstanding hand-off, by job id and scope. */
static int op_done(struct rw_engine *e,struct rb_link *l,unsigned slot,const struct rb_identity *c,uint32_t result,const uint8_t *in)
{
    uint64_t id=rb_get64(in+8);uint32_t scope=rb_get32(in+16),error=rb_get32(in+20);
    struct rw_outstanding *o=&e->outstanding[slot];
    if((result!=1&&result!=2)||!id||(scope!=RJ_MACHINE&&scope!=RJ_PERSONAL)||(result==1&&error))return -EINVAL;
    if(o->retained!=l->retained||o->id!=id||o->scope!=scope)return -EINVAL;
    int r;
    if(scope==RJ_MACHINE)r=rj_acknowledge(&e->machine,l->retained,id,result==1);
    else{struct rj_queue q;r=personal_open(e,c,&q);if(!r){r=rj_acknowledge(&q,l->retained,id,result==1);personal_close(e,&q);}}
    if(!r||r==-EINVAL||r==-EACCES)memset(o,0,sizeof(*o));
    logf_(e,"[registry] restart done uid=%u job=%llu scope=%u result=%s launch-error=%u error=%d",c->uid,(unsigned long long)id,scope,
          result==1?"finished":"launch-failed",error,r);
    return r;
}
static int op_approve(struct rw_engine *e,struct rb_link *l,const struct rb_identity *c,uint8_t *out)
{
    if(!admin(c))return -EPERM;
    if(!e->boot)return -EAGAIN;   /* finding 8 */
    unsigned requeued=0,admitted=0;int r=0;
    for(unsigned i=0;i<rj_count(&e->machine)&&!r;i++){
        const uint8_t *j=rj_job(&e->machine,i);if(rb_get32(j+RJ_JOB_STATE)!=RJ_PREPARED)continue;
        int state=initiator_state(e,rb_get32(j+RJ_JOB_UID));
        if(state==-ESRCH)continue;   /* finding 10: a deleted initiator's work is cancelled, never transferred */
        if(state<0){r=state;break;}
        if(state)continue;
        uint8_t saved[RJ_PROOF_BYTES];memcpy(saved,j+RJ_JOB_PROOF,RJ_PROOF_BYTES);uint64_t id=rb_get64(j),fresh=0;
        e->staged=saved;e->staged_count=1;e->staged_at=0;
        r=rj_reapprove(&e->machine,l->retained,id,&fresh);
        e->staged=NULL;e->staged_count=e->staged_at=0;
        if(!r)requeued++;
    }
    if(!r){
        struct stage *s=calloc(1,sizeof(*s));if(!s)return -ENOMEM;
        r=stage_machine(e,s,c,1);if(!r)r=admit(e,&e->machine,l->retained,s,e->boot,0,&admitted);free(s);
    }
    logf_(e,"[registry] restart approve uid=%u session=%u requeued=%u admitted=%u error=%d",c->uid,c->session,requeued,admitted,r);
    rb_put32(out+4,requeued);rb_put32(out+8,admitted);return r;
}
/* fx-instacc round 3 (lead decision 4): the caller's uncertain hand-offs
 * (HANDED: persisted before the reply, launch not confirmed) and their
 * reconciliation by the initiator. Machine jobs only while the caller is
 * an enabled administrator (the journal's identity check), then personal.
 * fx-instacc round 4: a job a live link still holds (outstanding, not yet
 * acknowledged) is not uncertain. */
static int uncertain(const struct rw_engine *e,const uint8_t *j,uint32_t uid)
{
    if(rb_get32(j+RJ_JOB_KIND)!=RJ_PROGRAM||rb_get32(j+RJ_JOB_STATE)!=RJ_HANDED||rb_get32(j+RJ_JOB_UID)!=uid)return 0;
    for(unsigned s=0;s<RB_LINK_MAX;s++)if(e->outstanding[s].id==rb_get64(j)&&e->broker->links[s].retained==e->outstanding[s].retained)return 0;
    return 1;
}
static void uncertain_reply(const uint8_t *j,unsigned scope,uint8_t *out,size_t *used)
{
    const char *command=(rb_get32(j+RJ_JOB_MASK)&RW_LAUNCH)?rj_string(j,3):"";size_t n=strlen(command)+1;
    rb_put32(out+4,0);rb_put32(out+8,scope);rb_put32(out+12,(rb_get32(j+RJ_JOB_MASK)&RW_LAUNCH)?1u:2u);
    rb_put64(out+16,rb_get64(j));rb_put32(out+24,(uint32_t)n);
    memcpy(out+RB_RESTART_RECORD,command,n);*used=RB_RESTART_RECORD+n;
}
static int op_uncertain(struct rw_engine *e,const struct rb_identity *c,uint32_t index,uint8_t *out,size_t cap,size_t *used)
{
    if(cap<RB_RESTART_RECORD+RJ_RECORD)return -E2BIG;
    int ok=0,r=authorized_now(e,c->uid,&ok);if(r)return r;
    unsigned seen=0,found=0;
    if(ok)for(unsigned i=0;i<rj_count(&e->machine);i++){const uint8_t *j=rj_job(&e->machine,i);
        if(!uncertain(e,j,c->uid))continue;
        if(seen++==index){uncertain_reply(j,RJ_MACHINE,out,used);found=1;}}
    struct rj_queue q;int p=personal_open(e,c,&q);
    if(!p){
        for(unsigned i=0;i<rj_count(&q);i++){const uint8_t *j=rj_job(&q,i);
            if(!uncertain(e,j,c->uid))continue;
            if(seen++==index&&!found){uncertain_reply(j,RJ_PERSONAL,out,used);found=1;}}
        personal_close(e,&q);
    }else if(p!=-ENOENT)logf_(e,"[registry] restart personal journal uid=%u error=%d",c->uid,p);
    if(!found){rb_put32(out+4,1);*used=RB_RESTART_RECORD;}
    rb_put32(out+28,seen);return 0;
}
static int op_reconcile(struct rw_engine *e,struct rb_link *l,const struct rb_identity *c,uint32_t answer,const uint8_t *in)
{
    uint64_t id=rb_get64(in+8);uint32_t scope=rb_get32(in+16);
    if((answer!=1&&answer!=2)||!id||(scope!=RJ_MACHINE&&scope!=RJ_PERSONAL))return -EINVAL;
    for(unsigned s=0;s<RB_LINK_MAX;s++)
        if(e->outstanding[s].id==id&&e->broker->links[s].retained==e->outstanding[s].retained)return -EBUSY;   /* still held by a live link */
    int r;
    if(scope==RJ_MACHINE){
        if(answer==2&&rj_count(&e->machine)==RJ_JOBS)(void)rj_compact(&e->machine,1);
        r=rj_reconcile(&e->machine,l->retained,id,(int)answer);
    }else{
        struct rj_queue q;r=personal_open(e,c,&q);
        if(!r){if(answer==2&&rj_count(&q)==RJ_JOBS)(void)rj_compact(&q,1);r=rj_reconcile(&q,l->retained,id,(int)answer);personal_close(e,&q);}
    }
    logf_(e,"[registry] restart reconcile uid=%u job=%llu scope=%u answer=%s error=%d",c->uid,(unsigned long long)id,scope,
          answer==1?"finished":"again",r);
    return r;
}
int rw_exchange(struct rw_engine *e,struct rb_link *l,unsigned slot,const struct rb_identity *c,unsigned op,
                const uint8_t *in,size_t n,uint8_t *out,size_t cap,size_t *used)
{
    if(!e||!l||!c||!used||slot>=RB_LINK_MAX)return -EINVAL;*used=0;
    /* the session's own shell, directly: never w32srv (A1-8) nor a program */
    if(c->role!=RW_ROLE_DESKTOP||!c->uid||!c->session)return -EPERM;
    if(n!=RB_RESTART_RECORD||!in||rb_get32(in)!=1||cap<RB_RESTART_RECORD)return -EINVAL;
    unsigned body=op==RB_RESTART_RECONCILE?20u:op==RB_RESTART_DONE?24u:8u;   /* RECONCILE: id, scope; DONE: id, scope, error */
    for(unsigned i=body;i<RB_RESTART_RECORD;i++)if(in[i])return -EINVAL;
    if(!e->ready)return -EAGAIN;
    memset(out,0,RB_RESTART_RECORD);rb_put32(out,1);*used=RB_RESTART_RECORD;
    uint32_t argument=rb_get32(in+4);int r;
    if(op==RB_RESTART_ADMIT)r=argument&~0x3fu?-EINVAL:op_admit(e,l,c,argument,out);
    else if(op==RB_RESTART_STATUS)r=argument?-EINVAL:op_status(e,c,out);
    else if(op==RB_RESTART_NEXT)r=op_next(e,l,slot,c,argument,out,cap,used);
    else if(op==RB_RESTART_APPROVE)r=argument?-EINVAL:op_approve(e,l,c,out);
    else if(op==RB_RESTART_UNCERTAIN)r=argument>=2u*RJ_JOBS?-EINVAL:op_uncertain(e,c,argument,out,cap,used);
    else if(op==RB_RESTART_RECONCILE)r=op_reconcile(e,l,c,argument,in);
    else if(op==RB_RESTART_DONE)r=op_done(e,l,slot,c,argument,in);
    else r=-EOPNOTSUPP;
    if(r)*used=0;
    return r;
}
