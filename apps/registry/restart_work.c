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
#include <dirent.h>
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
    *out=(struct rw_fs){p,px_read,px_hash,px_kind,px_rename,px_unlink,px_rmdir,px_sync,NULL,NULL};return 0;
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
/* fx-instacc round 5 (D8): *module_end (optional) is where the module token
 * the search found ends, *split 1 when kernel32 found it only after a word
 * split of an unquoted token (its command line is then normalised). */
static int resolve_image(rw_kind_fn kind,void *ctx,const char *command,const char *cwd_win32,char native[260],char spelling[260],
                         const char **module_start,const char **module_end,int *split)
{
    const char *start,*end;int quoted;
    if(module_start)*module_start=NULL;
    if(module_end)*module_end=NULL;
    if(split)*split=0;
    if(w32_command_token(command,&start,&end,&quoted))return 0;
    const char *first_end=end;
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
            if(k==1){memcpy(native,nat,strlen(nat)+1);memcpy(spelling,spell,strlen(spell)+1);result=1;
                if(module_start)*module_start=start;
                if(module_end)*module_end=end;
                if(split)*split=!quoted&&end!=first_end;
                goto done;}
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
    char spelling[260];return resolve_image(fs_kind,(void *)fs,command,cwd_win32,exe,spelling,NULL,NULL,NULL);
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
    /* fx-instacc round 5 (D1): every later SYSTEM I/O uses the physical path
     * the kernel walked as the account; without one nothing is bound */
    if(!out->physical[0]||out->physical[0]!='/'||!memchr(out->physical,0,sizeof(out->physical)))return -ESTALE;
    /* the object, or for a missing leaf the directory it would enter */
    if(out->profile_uid!=RW_UID_NONE&&out->profile_uid!=as->uid)return -EACCES;
    return 0;
}
/* ---- fx-instacc round 5 (D7): the one encoding boundary -------------------- */
/* The journal keeps UTF-8; the RunOnce launcher is an A-API program whose
 * command line and environment are decoded from the ANSI code page
 * (sdk/win32/services/start.c), so the hand-off carries CP1252. Mapping:
 * the table of w32_acp_utf8 (src/shared/w32_image_search.h), reversed.
 * 0, or -EILSEQ for a character CP1252 has not (nothing written then). */
static int cp1252_byte(uint32_t c)
{
    static const uint16_t specials[32]={
        0x20ac,0x81,0x201a,0x192,0x201e,0x2026,0x2020,0x2021,0x2c6,0x2030,0x160,0x2039,0x152,0x8d,0x17d,0x8f,
        0x90,0x2018,0x2019,0x201c,0x201d,0x2022,0x2013,0x2014,0x2dc,0x2122,0x161,0x203a,0x153,0x9d,0x17e,0x178};
    if(c<0x80||(c>=0xa0&&c<=0xff))return (int)c;
    for(unsigned i=0;i<32;i++)if(specials[i]==c)return (int)(0x80+i);
    return -1;
}
static int ansi_from_utf8(const char *in,char *out,size_t cap)
{
    size_t at=0;const unsigned char *p=(const unsigned char *)in;
    while(*p){
        uint32_t c=*p;unsigned extra=c<0x80?0:(c&0xe0)==0xc0?1:(c&0xf0)==0xe0?2:(c&0xf8)==0xf0?3:4;
        if(extra==4)return -EILSEQ;
        if(extra){c&=0x3f>>extra;for(unsigned i=1;i<=extra;i++){if((p[i]&0xc0)!=0x80)return -EILSEQ;c=c<<6|(p[i]&0x3f);}}
        int b=cp1252_byte(c);if(b<=0)return -EILSEQ;
        if(at+1>=cap)return -E2BIG;
        out[at++]=(char)b;p+=1+extra;
    }
    if(at>=cap)return -E2BIG;
    out[at]=0;return 0;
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
static int user_keys(struct rw_engine *e,const struct rb_identity *c,struct queue_keys *q,struct wr_key **root)
{
    q->count=0;q->overflow=0;if(root)*root=NULL;if(!e->broker||!e->broker->win32)return 0;
    struct wr_key *branch=rb_user_branch(e->broker,c);if(!branch)return -EIO;
    if(root)*root=branch;   /* fx-instacc round 5 (D3): the receipts' hive */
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
/* ---- fx-instacc round 5 (D3): per-entry consumption receipts ------------------
 * A moved value leaves its hive together with a receipt in the same hive
 * (Software\CiukiOS\Restart\Receipts\<job id> = the value's identity),
 * written in the same in-memory change and the same commit, all or none.
 * A receipt in the committed hive proves that this job's value was
 * removed durably; the hive's sequence proves nothing (a removal can fail
 * before or part way). */
/* fx-instacc round 6 (third review, item 4): below the broker's reserved
 * subtree (WR_RESERVED_RESTART, apps/w32srv/registry.h): no client request
 * creates, changes or deletes a receipt or an ancestor holding it, and
 * RegReplaceKey's machine hive keeps the live subtree. */
static const char receipt_path[]=WR_RESERVED_RESTART "\\Receipts";
static struct wr_key *receipt_key(struct wr_server *w,struct wr_key *root,int create)
{
    char part[32];const char *at=receipt_path;struct wr_key *k=root;
    while(k&&*at){
        size_t n=strcspn(at,"\\");if(!n||n>=sizeof(part))return NULL;memcpy(part,at,n);part[n]=0;at+=n;if(*at)at++;
        struct wr_key *c=wr_child(w,k,part);
        if(c&&c->deleted)c=NULL;
        if(!c&&create)c=wr_add_key(w,k,part,k->hive);
        k=c;
    }
    return k;
}
static void receipt_name(uint64_t id,char out[24]){snprintf(out,24,"%llu",(unsigned long long)id);}
static const struct wr_value *receipt_of(struct wr_server *w,struct wr_key *root,uint64_t id)
{
    struct wr_key *k=root?receipt_key(w,root,0):NULL;char name[24];receipt_name(id,name);
    for(struct wr_value *v=k?k->values:NULL;v;v=v->next)if(!strcmp(v->name,name))return v;
    return NULL;
}
/* One consumption: receipts for jobs[i] (identity[i]), then the removal of
 * the values keys[i]/names[i] (NULL: none), then the removal of stale
 * receipts. All receipts are written before anything is removed; a failed
 * write removes the ones written (nothing changed). */
struct consume {
    struct wr_key *root;
    unsigned n;
    const uint64_t *jobs;
    const uint8_t (*identity)[32];
    struct wr_key *const *keys;
    const char *const *names;
    unsigned stale;
    const uint64_t *stale_ids;
};
static int consume_step(void *ctx,struct wr_server *w)
{
    struct consume *c=ctx;
    struct wr_key *k=c->n||c->stale?receipt_key(w,c->root,c->n!=0):NULL;
    if(c->n&&!k)return -ENOMEM;
    unsigned written=0;uint32_t error=0;
    for(;written<c->n&&!error;written++){char name[24];receipt_name(c->jobs[written],name);error=wr_put(w,k,name,3,c->identity[written],32);}
    if(error){
        for(unsigned i=0;i+1<written;i++){char name[24];receipt_name(c->jobs[i],name);(void)wr_remove_value(w,k,name);}
        return error==8?-ENOMEM:-EIO;
    }
    for(unsigned i=0;i<c->n;i++)if(c->keys[i]&&c->names[i])(void)wr_remove_value(w,c->keys[i],c->names[i]);   /* 2: already gone */
    for(unsigned i=0;k&&i<c->stale;i++){char name[24];receipt_name(c->stale_ids[i],name);(void)wr_remove_value(w,k,name);}
    return 0;
}
/* fx-instacc round 4 (findings 7, 9), round 5 (D3): an interrupted
 * consumption. First every pending in-memory change of the hives is
 * committed, so the in-memory hive is the durable one. Then, per CONSUMING
 * job: its receipt is present -> the removal is durable (a value written
 * again later stays); no receipt and a value with its identity -> never
 * removed: removed now with its receipt; neither -> consumed elsewhere.
 * Receipts of jobs no longer CONSUMING are removed. Flags clear only after
 * the commit. 0, or the error (propagated: the jobs stay blocked). */
static int reconcile(struct rw_engine *e,struct rj_queue *q,const struct queue_keys *k,struct wr_key *root,int maintenance)
{
    struct wr_server *w=e->broker?e->broker->win32:NULL;
    int consuming=0;
    for(unsigned i=0;i<rj_count(q)&&!consuming;i++)consuming=(rb_get32(rj_job(q,i)+RJ_JOB_FLAGS)&RJ_FLAG_CONSUMING)!=0;
    if(!consuming){
        /* nothing interrupted: only stale receipts may go, and their removal never blocks anything */
        struct wr_key *rk=w&&root?receipt_key(w,root,0):NULL;uint64_t stale[RJ_JOBS];unsigned n=0;
        for(struct wr_value *v=rk?rk->values:NULL;v&&n<RJ_JOBS;v=v->next){char *end=NULL;unsigned long long id=strtoull(v->name,&end,10);
            if(end&&!*end)stale[n++]=(uint64_t)id;}
        if(n){struct consume c={root,0,NULL,NULL,NULL,NULL,n,stale};int x=rb_registry_step(e->broker,consume_step,&c,maintenance);
            logf_(e,"[registry] restart receipts removed=%u error=%d",n,x);}
        return 0;
    }
    if(!w||!root)return -EIO;
    int r=rb_registry_step(e->broker,NULL,NULL,maintenance);   /* the in-memory hive becomes the durable one */
    if(r){logf_(e,"[registry] restart reconcile commit-error=%d",r);return r;}
    uint64_t *clear=malloc(sizeof(uint64_t)*3*RJ_JOBS);uint8_t (*identity)[32]=malloc(32*RJ_JOBS);
    struct wr_key **keys=malloc(sizeof(*keys)*RJ_JOBS);char **names=malloc(sizeof(*names)*RJ_JOBS);
    if(!clear||!identity||!keys||!names){free(clear);free(identity);free(keys);free(names);return -ENOMEM;}
    uint64_t *jobs=clear+RJ_JOBS,*stale=clear+2*RJ_JOBS;unsigned cleared=0,n=0,stales=0;
    for(unsigned i=0;i<rj_count(q);i++){
        const uint8_t *j=rj_job(q,i);
        if(rb_get32(j+RJ_JOB_KIND)!=RJ_PROGRAM||!(rb_get32(j+RJ_JOB_FLAGS)&RJ_FLAG_CONSUMING))continue;
        uint64_t id=rb_get64(j);const struct wr_value *receipt=receipt_of(w,root,id);
        if(receipt&&receipt->bytes==32&&!memcmp(receipt->data,j+RJ_JOB_IDENTITY,32)){clear[cleared++]=id;continue;}
        struct wr_key *found_key=NULL;const char *found=NULL;
        for(unsigned x=0;x<k->count&&!found;x++)for(struct wr_value *v=k->key[x]->values;v&&!found;v=v->next){
            uint8_t vid[32];value_identity(k->hive[x],k->path[x],v,vid);
            int dup=0;for(unsigned d=0;d<n;d++)dup|=keys[d]==k->key[x]&&names[d]&&!strcmp(names[d],v->name);
            if(!dup&&!memcmp(vid,j+RJ_JOB_IDENTITY,32)){found_key=k->key[x];found=v->name;}
        }
        jobs[n]=id;memcpy(identity[n],j+RJ_JOB_IDENTITY,32);keys[n]=found_key;names[n]=found?strdup(found):NULL;
        if(found&&!names[n]){r=-ENOMEM;break;}
        n++;   /* no value and no receipt: consumed elsewhere; a receipt keeps the decision */
    }
    /* receipts whose job is no longer CONSUMING (or left the journal) */
    struct wr_key *rk=receipt_key(w,root,0);
    for(struct wr_value *v=rk?rk->values:NULL;v&&!r&&stales<RJ_JOBS;v=v->next){
        char *end=NULL;unsigned long long id=strtoull(v->name,&end,10);int keep=0;
        if(end&&!*end)for(unsigned i=0;i<rj_count(q);i++){const uint8_t *j=rj_job(q,i);
            if(rb_get64(j)==id&&(rb_get32(j+RJ_JOB_FLAGS)&RJ_FLAG_CONSUMING))keep=1;}
        if(!keep)stale[stales++]=(uint64_t)id;
    }
    if(!r&&(n||stales)){
        struct consume c={root,n,jobs,(const uint8_t (*)[32])identity,keys,(const char *const *)names,stales,stale};
        r=rb_registry_step(e->broker,consume_step,&c,maintenance);
        logf_(e,"[registry] restart reconcile jobs=%u stale-receipts=%u error=%d",n,stales,r);
        if(!r)for(unsigned i=0;i<n;i++)clear[cleared++]=jobs[i];
    }
    for(unsigned i=0;i<n;i++)free(names[i]);
    if(cleared){int x=rj_clear_flags(q,clear,cleared,RJ_FLAG_CONSUMING);if(!r)r=x;}
    free(clear);free(identity);free(keys);free(names);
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
    struct wr_key *receipts;   /* fx-instacc round 5 (D3): the root of the hive the moved values leave */
};
static struct sim *sim_find(struct stage *s,const char *path)
{for(unsigned i=0;i<s->sims;i++)if(same(s->sim[i].path,path))return s->sim+i;return NULL;}
static struct sim *sim_set(struct stage *s,const char *path)
{
    struct sim *x=sim_find(s,path);if(x)return x;if(s->sims==SIM_MAX)return NULL;
    x=s->sim+s->sims++;memset(x,0,sizeof(*x));snprintf(x->path,sizeof(x->path),"%s",path);return x;
}
/* The kind and content a path has when a line runs: the earlier lines'
 * results first, then the disk as the account `as` resolves it (fx-instacc
 * round 5, D1: the kernel's walk as that account, hashed through the
 * physical path it walked). 0 absent, 1 file (hash), 2 directory, -errno. */
static int sim_kind(struct rw_engine *e,struct stage *s,const struct rb_identity *as,const char *path,uint8_t hash[32],uint64_t *size,
                    int *produced)
{
    struct sim *x=sim_find(s,path);*produced=0;
    if(x){if(x->kind==1){memcpy(hash,x->hash,32);*size=x->size;*produced=1;}return x->kind;}
    struct rw_check c;int r=check_as(e,as,path,0,0,RW_CHECK_MISSING,&c);
    if(r==-ENOENT||r==-ENOTDIR)return 0;
    if(r)return r;
    if(c.kind!=1)return c.kind;
    r=e->fs.hash(e->fs.context,c.physical,hash,size);return r?r:1;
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
 * line produces or removes the target. 0, or the refusal (-errno).
 * fx-instacc round 5: pin (D2) pins the objects the job binds (an existing
 * source, an existing unproduced target, the target's directory, the RMDIR
 * directory); state collects the kernel's state bits of every check
 * (RW_STATE_*, the object bits only for bound objects); phys_a/phys_b
 * (optional, RW_PHYSICAL bytes) receive the physical paths (D1). */
struct bound_state { int pinned_before, touched, missing_pin; };
static void bound_note(struct bound_state *b,const struct rw_check *c,int object,int parent)
{
    if(!b)return;
    if(object&&c->kind){if(!(c->state&RW_STATE_OBJECT_PINNED))b->missing_pin=1;if(c->state&RW_STATE_OBJECT_TOUCHED)b->touched=1;}
    if(parent){if(!(c->state&RW_STATE_PARENT_PINNED))b->missing_pin=1;if(c->state&RW_STATE_PARENT_TOUCHED)b->touched=1;}
}
static int bind_file(struct rw_engine *e,const struct rb_identity *as,unsigned mask,const char *a,const char *b,
                     int produced,int touched,int pin,uint8_t bound[32],char *phys_a,char *phys_b,struct bound_state *state)
{
    struct rw_check src,dst;int r;
    if(mask==RW_RMDIR){
        r=check_as(e,as,a,RW_ACCESS_REMOVE,0,pin?RW_CHECK_PIN:0,&src);if(r)return r;if(src.kind!=2)return -ENOTDIR;
        bound_note(state,&src,1,0);
        if(phys_a)memcpy(phys_a,src.physical,RW_PHYSICAL);
        digest(bound,"CIUKIRS2-RMDIR",src.object,src.parent,NULL);return 0;
    }
    /* fx-instacc round 9: the kernel removes or renames an entry on the right
     * of the entry itself (posixpath.c remove_as_checked/rename_authorize:
     * "REMOVE on the child ... anchors refuse removal"); REMOVE on a
     * directory is the right to remove that directory, which every policy
     * anchor (/WINDOWS, the volume root ...) refuses to every account. A
     * produced source (an earlier line's result) is checked with the right
     * its job needs when it exists, and before that by ADD on its directory,
     * the right that creates it there (its label is the directory's). */
    if(produced){r=check_as(e,as,a,mask==RW_DELETE?RW_ACCESS_REMOVE:RW_ACCESS_RENAME,RW_ACCESS_ADD,
                            RW_CHECK_MISSING|(pin?RW_CHECK_PIN_PARENT:0),&src);if(r)return r;
        bound_note(state,&src,0,pin);memset(src.object,0,32);}
    else{r=check_as(e,as,a,mask==RW_DELETE?RW_ACCESS_REMOVE:RW_ACCESS_RENAME,0,pin?RW_CHECK_PIN:0,&src);if(r)return r;
        if(src.kind!=1)return src.kind?-EISDIR:-ENOENT;bound_note(state,&src,1,0);}
    if(phys_a)memcpy(phys_a,src.physical,RW_PHYSICAL);
    if(mask==RW_DELETE){digest(bound,"CIUKIRS2-DELETE",produced?NULL:src.object,src.parent,NULL);return 0;}
    r=check_as(e,as,b,RW_ACCESS_REMOVE,RW_ACCESS_ADD,RW_CHECK_MISSING|(pin?RW_CHECK_PIN_PARENT|(touched?0:RW_CHECK_PIN):0),&dst);
    if(r)return r;
    if(dst.kind==2)return -EISDIR;
    bound_note(state,&dst,pin&&!touched,pin);
    if(phys_b)memcpy(phys_b,dst.physical,RW_PHYSICAL);
    /* the same object under two names (aliases included): nothing to move, never destroyed */
    if(same(a,b)||(!produced&&!touched&&dst.kind&&!memcmp(src.object,dst.object,32))||
       (!produced&&!strcmp(src.physical,dst.physical)))return -EEXIST;
    digest(bound,"CIUKIRS2-RENAME",produced?NULL:src.object,dst.parent,touched||!dst.kind?NULL:dst.object);
    return 0;
}
/* WININIT.INI [rename] ("dest=src", "NUL=file") and [DIRNUL] ("dir=flag")
 * in file order, simulated so each line is bound to the content its source
 * holds when it runs; then the file's retirement. Refused lines are
 * recorded and left out (apps/w32srv/restart.c skipped them the same way).
 * fx-instacc round 4: every line passes the kernel check as `as` and binds
 * its objects' identities; the retirement is checked first (the file is
 * one input: if it cannot be retired, no line of it is admitted).
 * fx-instacc round 5: the file is read through the physical path the
 * retirement's check walked as `as` (D1); every line pins its objects (D2;
 * the file itself is bound by its content hash, never pinned). */
static int stage_wininit(struct rw_engine *e,struct stage *s,const struct rb_identity *as,int admit)
{
    uint8_t *bytes=NULL;size_t n=0;char *physical=NULL;uint8_t retire[32];int r;
    if(admit){
        physical=malloc(RW_PHYSICAL);if(!physical)return -ENOMEM;
        struct rw_check c;r=check_as(e,as,wininit_path,0,0,RW_CHECK_MISSING,&c);
        if(r==-ENOENT||r==-ENOTDIR||(!r&&!c.kind)){free(physical);return 0;}
        if(!r){r=bind_file(e,as,RW_RETIRE,wininit_path,wininit_backup,0,0,0,retire,physical,NULL,NULL);
            if(r){logf_(e,"[registry] restart wininit result=refused reason=retire error=%d",r);s->refused++;s->inputs++;s->files++;free(physical);return 0;}}
        else{logf_(e,"[registry] restart wininit result=refused reason=access error=%d",r);s->refused++;s->inputs++;s->files++;free(physical);return 0;}
        r=e->fs.read(e->fs.context,physical,&bytes,&n,RW_WININIT_LIMIT);
    }else r=e->fs.read(e->fs.context,wininit_path,&bytes,&n,RW_WININIT_LIMIT);   /* STATUS counts it only */
    free(physical);
    if(r==-ENOENT||r==-ENOTDIR)return 0;
    if(r==-EFBIG){logf_(e,"[registry] restart wininit result=too-large");s->refused++;return 0;}
    if(r)return r;
    uint8_t file[32];sha256(bytes,n,file);
    for(unsigned i=0;i<rj_count(&e->machine);i++){const uint8_t *j=rj_job(&e->machine,i);unsigned st=rb_get32(j+RJ_JOB_STATE);
        if(rb_get32(j+RJ_JOB_KIND)==RJ_FILE&&(rb_get32(j+RJ_JOB_MASK)&RW_RETIRE)&&!memcmp(j+RJ_JOB_IDENTITY,file,32)&&
           st!=RJ_COMPLETE&&st!=RJ_CANCELLED){free(bytes);return 0;}}   /* admitted by an earlier request */
    s->inputs++;s->files++;
    if(!admit){free(bytes);return 0;}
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
        int k=sim_kind(e,s,as,a,hash,&size,&produced);
        if(k<0){logf_(e,"[registry] restart wininit line=%u result=unreadable errno=%d",number,-k);s->refused++;continue;}
        if(mask==RW_RMDIR?k!=2:k!=1){logf_(e,"[registry] restart wininit line=%u result=source-missing",number);s->refused++;continue;}
        int touched=mask==RW_RENAME&&sim_find(s,b)!=NULL;
        uint8_t bound[32];int refused=bind_file(e,as,mask,a,b,mask==RW_RMDIR?0:produced,touched,1,bound,NULL,NULL,NULL);
        if(refused){logf_(e,"[registry] restart wininit line=%u result=refused reason=%s error=%d",number,
                          refused==-EEXIST?"same-object":refused==-ENOSPC?"pin":"access",refused);s->refused++;continue;}
        struct rj_spec *p=stage_job(s,RJ_FILE,mask,RW_PHASE_WININIT);if(!p)break;
        unsigned i=s->count-1;
        snprintf(s->text[i][0],260,"%s",a);if(mask==RW_RENAME)snprintf(s->text[i][1],260,"%s",b);
        p->registry_generation=number;memcpy(p->registry_identity,file,32);
        proof(s->proof[i],mask==RW_RMDIR?NULL:hash,size,(mask==RW_RMDIR?0:RW_PROOF_HASHED)|(produced?RW_PROOF_PRODUCED:0)|
              (touched?RW_PROOF_TARGET_PRODUCED:0)|RW_PROOF_PINNED,bound);
        rb_put32(s->proof[i]+RW_PROOF_PIN_BOOT,e->boot);   /* D2: pinned in this boot */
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
/* The admission's view for the resolver: earlier WININIT lines first, then
 * the kernel's walk as the initiating account (fx-instacc round 5, D1: its
 * session views, never the SYSTEM service's namespace). */
struct sim_view { struct rw_engine *e; struct stage *s; const struct rb_identity *as; };
static int sim_view_kind(void *ctx,const char *path)
{
    struct sim_view *v=ctx;
    struct sim *x=sim_find(v->s,path);if(x)return x->kind;
    struct rw_check c;int r=check_as(v->e,v->as,path,0,0,RW_CHECK_MISSING,&c);
    if(r==-ENOENT||r==-ENOTDIR)return 0;
    return r?r:c.kind;
}
/* The values of one queue key, in registry order. fx-instacc round 4:
 * invalid or oversized strings are refused and kept (finding 11); a
 * command is bound to the image the production resolver finds and the
 * kernel lets `as` execute (findings 1, 4, 5); the value's hive version is
 * recorded and the job enters CONSUMING (findings 7, 9).
 * fx-instacc round 5: the candidates resolve as `as` and the image is bound
 * to the physical path that check walked (D1); a module found after a word
 * split gets kernel32's quoted command line (D8); a command or image that
 * CP1252 cannot carry is refused and kept (D7, reason=not-ansi). */
static int stage_values(struct rw_engine *e,struct stage *s,const struct rj_queue *q,const struct queue_keys *k,unsigned at,
                        const struct rb_identity *as,int admit)
{
    char *text=malloc(3*RW_COMMAND);if(!text)return -ENOMEM;char *expanded=text+RW_COMMAND,*ansi=expanded+RW_COMMAND;int error=0;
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
        /* fx-instacc round 6 (third review, item 8): the command must be
         * representable in CP1252 before anything is resolved or admitted:
         * an unresolved command is handed (and asked about) by its text too,
         * so a value CP1252 cannot carry is refused and kept in every case,
         * not only when an image is bound. The bound image is checked again
         * below (its spelling comes from the file system). */
        if(!refusal&&mask==RW_LAUNCH&&ansi_from_utf8(text,ansi,RW_COMMAND))refusal="not-ansi";
        if(refusal){logf_(e,"[registry] restart value phase=%u result=refused reason=%s",phase,refusal);s->refused++;continue;}
        struct rj_spec *p=stage_job(s,RJ_PROGRAM,mask,phase);if(!p)break;
        unsigned i=s->count-1;uint8_t hash[32]={0};uint64_t size=0;
        p->cwd="/WINDOWS";memcpy(p->registry_identity,identity,32);
        p->registry_generation=sequence;p->flags=RJ_FLAG_CONSUMING;
        if(mask==RW_LAUNCH){
            struct sim_view view={e,s,as};char *spelling=s->text[i][1],*native=s->text[i][2];
            const char *module_start=NULL,*module_end=NULL;int split=0;
            int r=resolve_image(sim_view_kind,&view,text,"C:\\WINDOWS",native,spelling,&module_start,&module_end,&split);
            if(r<0&&r!=-EACCES&&r!=-EISDIR&&r!=-ENAMETOOLONG&&r!=-ESTALE){error=r;s->count--;break;}
            unsigned flags=0;uint8_t bound[32];const uint8_t *binding=NULL;
            if(r==1){
                struct sim *x=sim_find(s,native);struct rw_check c;int native_spelling=spelling[0]=='/';
                if(x&&x->kind==1){   /* an earlier WININIT line puts it there: bound to that content */
                    memcpy(hash,x->hash,32);size=x->size;flags=RW_PROOF_HASHED|RW_PROOF_PRODUCED;
                    if(check_as(e,as,native,0,RW_ACCESS_READ,RW_CHECK_MISSING,&c))flags=RW_PROOF_UNRESOLVED;}
                else{
                    int ok=check_as(e,as,native,RW_ACCESS_READ|RW_ACCESS_EXEC,0,0,&c);
                    if(!ok&&c.kind==1&&!e->fs.hash(e->fs.context,c.physical,hash,&size)){
                        flags=RW_PROOF_HASHED;digest(bound,"CIUKIRS2-EXEC",c.object,c.parent,NULL);binding=bound;}
                    else flags=RW_PROOF_UNRESOLVED;
                }
                /* D1: the physical object the check walked is what is hashed, re-checked and launched */
                if((flags&RW_PROOF_HASHED)&&strlen(c.physical)<260){
                    memcpy(native,c.physical,strlen(c.physical)+1);
                    if(native_spelling)memcpy(spelling,native,strlen(native)+1);
                    else if(rw_win32(native,spelling,260))flags=RW_PROOF_UNRESOLVED;
                }else flags=RW_PROOF_UNRESOLVED;
                /* D8: kernel32's NULL-application command line for a module found after a word split */
                if((flags&RW_PROOF_HASHED)&&split&&module_start&&module_end){
                    if(w32_command_quote(module_start,(unsigned)(module_end-module_start),module_end,expanded,RW_COMMAND)){
                        s->count--;s->refused++;logf_(e,"[registry] restart value phase=%u result=refused reason=too-long",phase);continue;}
                    memmove(text,expanded,strlen(expanded)+1);
                }
            }else flags=RW_PROOF_UNRESOLVED;
            if(!(flags&RW_PROOF_HASHED)){spelling[0]=0;strcpy(native,"/");
                logf_(e,"[registry] restart value phase=%u result=unresolved",phase);}
            /* D7: the hand-off is CP1252 (the launcher's A API): refused and kept when it cannot be (round 6: the
             * command was checked before resolution; the bound image's spelling and the quoted command here) */
            else if(ansi_from_utf8(text,ansi,RW_COMMAND)||ansi_from_utf8(spelling,expanded,260)){
                s->count--;s->refused++;logf_(e,"[registry] restart value phase=%u result=refused reason=not-ansi",phase);continue;}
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
 * left to b_apply, which recognizes a finished move by its content.
 * fx-instacc round 5: the job's objects must have stayed pinned since this
 * boot's re-pin (D2, pin_sync; `result=unpinned` otherwise) and the
 * physical paths of these checks are the ones b_apply changes (D1). */
static int rebind_file(struct rw_engine *e,const struct rb_identity *c,const uint8_t *job)
{
    unsigned mask=rb_get32(job+RJ_JOB_MASK),state=rb_get32(job+RJ_JOB_STATE),line=(unsigned)rb_get64(job+RJ_JOB_GENERATION);
    const uint8_t *p=job+RJ_JOB_PROOF;unsigned flags=rb_get32(p+40);
    const char *a=rj_string(job,0),*b=rj_string(job,1);
    e->apply_job=0;e->apply_source[0]=e->apply_target[0]=0;
    if(!(flags&RW_PROOF_BOUND)){logf_(e,"[registry] restart wininit line=%u result=unbound",line);return -ESTALE;}
    int retire=mask==RW_RETIRE;
    if(!retire&&(!(flags&RW_PROOF_PINNED)||rb_get32(p+RW_PROOF_PIN_BOOT)!=e->boot||!e->boot)){
        logf_(e,"[registry] restart wininit line=%u result=unpinned",line);return -ESTALE;}
    int produced=mask!=RW_RMDIR&&(flags&RW_PROOF_PRODUCED),recovering=state==RJ_APPLY_REQUIRED||state==RJ_APPLIED;
    /* fx-instacc round 9: the source's own right (REMOVE for DELETE/RMDIR,
     * RENAME for RENAME/RETIRE), checked by the kernel when it exists; never
     * REMOVE on its directory: WININIT.INI's directory /WINDOWS is a policy
     * anchor, so the retirement was refused at every boot (error -13,
     * acc-installer-restart 76379d87 "restart wininit line=4 result=refused") */
    struct rw_check now;
    int r=check_as(e,c,a,mask==RW_DELETE||mask==RW_RMDIR?RW_ACCESS_REMOVE:RW_ACCESS_RENAME,0,RW_CHECK_MISSING,&now);
    if(r){logf_(e,"[registry] restart wininit line=%u result=refused error=%d",line,r);return r;}
    memcpy(e->apply_source,now.physical,RW_PHYSICAL);
    /* gone: an interrupted move, a retired WININIT.INI or a deleted name; b_apply decides and records */
    if(!now.kind&&(recovering||mask!=RW_RENAME)){
        if(mask==RW_RENAME||mask==RW_RETIRE){
            struct rw_check t;r=check_as(e,c,b,0,0,RW_CHECK_MISSING,&t);
            if(r){logf_(e,"[registry] restart wininit line=%u result=refused error=%d",line,r);return r;}
            memcpy(e->apply_target,t.physical,RW_PHYSICAL);
        }
        e->apply_job=rb_get64(job);return 0;
    }
    uint8_t d[32];struct bound_state pinned={0};
    r=bind_file(e,c,mask,a,b,produced,(flags&RW_PROOF_TARGET_PRODUCED)!=0,!retire,d,e->apply_source,e->apply_target,retire?NULL:&pinned);
    if(r){logf_(e,"[registry] restart wininit line=%u result=%s error=%d",line,r==-EEXIST?"same-object":"refused",r);
        return r==-EEXIST?-EINVAL:r;}
    if(pinned.missing_pin){logf_(e,"[registry] restart wininit line=%u result=unpinned",line);return -ESTALE;}
    if(memcmp(d,p+RW_PROOF_DIGEST,32)){logf_(e,"[registry] restart wininit line=%u result=replaced",line);return -ESTALE;}
    e->apply_job=rb_get64(job);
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
            /* round 5 (D1): exe is the physical path bound at admission; it must still name, for the account, the
             * object it hashes (the check's own physical path) */
            struct rw_check now;int r=check_as(e,c,exe,RW_ACCESS_READ|RW_ACCESS_EXEC,0,RW_CHECK_MISSING,&now);
            if(r==-EACCES||r==-EROFS||r==-ESTALE){logf_(e,"[registry] restart program result=refused error=%d",r);return -ESTALE;}
            if(r)return r;
            if(now.kind!=1){logf_(e,"[registry] restart program result=missing");return -ESTALE;}
            if(strcmp(now.physical,exe)){logf_(e,"[registry] restart program result=replaced");return -ESTALE;}
            uint8_t h[32];uint64_t size=0;r=e->fs.hash(e->fs.context,now.physical,h,&size);
            if(r==-ENOENT||r==-ENOTDIR||r==-EISDIR){logf_(e,"[registry] restart program result=missing");return -ESTALE;}
            if(r)return r;
            if(memcmp(h,p,32)||size!=rb_get64(p+32)){logf_(e,"[registry] restart program result=replaced");return -ESTALE;}
            if(flags&RW_PROOF_BOUND){uint8_t d[32];digest(d,"CIUKIRS2-EXEC",now.object,now.parent,NULL);
                if(memcmp(d,p+RW_PROOF_DIGEST,32)){logf_(e,"[registry] restart program result=replaced");return -ESTALE;}}
            /* D7: checked before HANDED is sealed, so the hand-off's conversion cannot fail */
            if(ansi_from_utf8(rj_string(job,3),e->handoff,sizeof(e->handoff))||ansi_from_utf8(b,e->handoff_image,sizeof(e->handoff_image))){
                logf_(e,"[registry] restart program result=not-ansi");return -ESTALE;}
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
 * checks and identities were verified just before (b_authorize).
 * fx-instacc round 5 (D1): every change goes to the physical paths that
 * verification walked as the initiator (e->apply_source/apply_target),
 * never to a logical name resolved again as SYSTEM. */
static int b_apply(void *ctx,uintptr_t lease,const uint8_t *job)
{
    struct rw_engine *e=ctx;if(lease)return -EACCES;
    unsigned mask=rb_get32(job+RJ_JOB_MASK),line=(unsigned)rb_get64(job+RJ_JOB_GENERATION);
    if(e->apply_job!=rb_get64(job)||!e->apply_source[0]||((mask==RW_RENAME||mask==RW_RETIRE)&&!e->apply_target[0]))return -ESTALE;
    const char *a=e->apply_source,*b=e->apply_target;const uint8_t *p=job+RJ_JOB_PROOF;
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
 * finding 4: the bound image is handed separately from the command.
 * fx-instacc round 5 (D7): both in CP1252, the launcher's A API (the
 * journal keeps UTF-8; admission refused what CP1252 cannot carry). */
static int b_launch(void *ctx,uintptr_t lease,const uint8_t *job)
{
    struct rw_engine *e=ctx;if(!lease)return -EACCES;
    if(rb_get32(job+RJ_JOB_MASK)&RW_LAUNCH){
        const char *command=rj_string(job,3),*image=rj_string(job,1);
        if(!*command||!*image)return -E2BIG;
        int r=ansi_from_utf8(command,e->handoff,sizeof(e->handoff));
        if(!r)r=ansi_from_utf8(image,e->handoff_image,sizeof(e->handoff_image));
        if(r){e->handoff[0]=0;e->handoff_image[0]=0;logf_(e,"[registry] restart program result=not-ansi");return -ESTALE;}
        e->handoff_id=rb_get64(job);e->handed_command=1;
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
/* ---- fx-instacc round 5 (D2): the pins of pending file work ----------------
 * Every non-final file job of the machine journal re-marks its objects in a
 * new marking generation (call 101 CIUKI_SECURITY_PATH_PINS BEGIN ... COMMIT
 * releases the pins no job marked). Continuity (proof boot P): P = this
 * boot: every bound object must have been pinned before the call (the
 * kernel's fence held since; fx-inuse round 2: the kernel keys a pin on the
 * object, so OBJECT_PINNED means that object is still pinned, not merely
 * its slot: a slot now holding another entry answers unpinned and the job
 * is cancelled; fx-inuse round 3: defragmentation leaves pinned objects
 * in place and the native layout migration carries a relocated object's
 * pin to its new slot); P = the previous boot: every bound object
 * must be untouched since this boot's mount, then it is pinned and P
 * becomes this boot; anything else (a boot without this step, a record
 * never pinned) cancels the job (result=unpinned). Objects absent now are
 * not required (b_apply recognizes an interrupted move by its content);
 * the WININIT.INI retirement is content-bound. 0, or a transient error. */
static int pin_object(struct rw_engine *e,const struct rb_identity *as,const char *path,int object,int parent,int same_boot,
                      int *broken,int *absent)
{
    struct rw_check c;unsigned flags=RW_CHECK_MISSING|(object?RW_CHECK_PIN:0)|(parent?RW_CHECK_PIN_PARENT:0);
    int r=check_as(e,as,path,0,0,flags,&c);
    if(r==-ENOMEM||r==-EAGAIN||r==-EINTR)return r;
    if(r){*broken=1;return 0;}
    if(absent)*absent=!c.kind;
    if(object&&c.kind&&(same_boot?!(c.state&RW_STATE_OBJECT_PINNED):(c.state&RW_STATE_OBJECT_TOUCHED)!=0))*broken=1;
    if(parent&&(same_boot?!(c.state&RW_STATE_PARENT_PINNED):(c.state&RW_STATE_PARENT_TOUCHED)!=0))*broken=1;
    return 0;
}
static int pin_sync(struct rw_engine *e)
{
    if(!e->fs.pins||!e->boot)return 0;   /* no pins bound, or an unknown boot (D10): nothing runs, rebind refuses */
    unsigned held=0;int r=e->fs.pins(e->fs.context,1,&held);if(r)return r;
    unsigned kept=0,repinned=0,cancelled=0;
    for(unsigned i=0;i<rj_count(&e->machine)&&!r;i++){
        const uint8_t *j=rj_job(&e->machine,i);unsigned st=rb_get32(j+RJ_JOB_STATE),mask=rb_get32(j+RJ_JOB_MASK);
        if(rb_get32(j+RJ_JOB_KIND)!=RJ_FILE||(st!=RJ_PREPARED&&st!=RJ_APPLY_REQUIRED)||mask==RW_RETIRE)continue;
        const uint8_t *p=j+RJ_JOB_PROOF;unsigned flags=rb_get32(p+40);uint32_t pinned=rb_get32(p+RW_PROOF_PIN_BOOT);
        uint64_t id=rb_get64(j);unsigned line=(unsigned)rb_get64(j+RJ_JOB_GENERATION);
        int same_boot=pinned==e->boot,broken=!(flags&RW_PROOF_PINNED)||!pinned||(!same_boot&&pinned+1!=e->boot);
        struct rb_identity as={0};int enabled=0;
        if(!broken){int a=e->account(e->account_context,rb_get32(j+RJ_JOB_UID),&as,&enabled);
            if(a==-ESRCH)continue;   /* a deleted initiator: rj_maintain cancels the job */
            if(a){r=a;break;}}
        if(!broken){
            const char *src=rj_string(j,0),*dst=rj_string(j,1);int produced=mask!=RW_RMDIR&&(flags&RW_PROOF_PRODUCED),gone=0;
            r=pin_object(e,&as,src,!produced,produced,same_boot,&broken,&gone);
            if(!r&&mask==RW_RENAME)   /* an interrupted move whose source is gone: its target is content-checked */
                r=pin_object(e,&as,dst,!(flags&RW_PROOF_TARGET_PRODUCED)&&!(st==RJ_APPLY_REQUIRED&&gone&&!produced),1,same_boot,&broken,NULL);
            if(r)break;
        }
        if(broken){
            int x=rj_cancel(&e->machine,id);cancelled++;
            logf_(e,"[registry] restart wininit line=%u result=unpinned job=%llu pinned-boot=%u error=%d",line,(unsigned long long)id,pinned,x);
            if(x){r=x;break;}
            continue;
        }
        if(!same_boot){uint8_t b[4];rb_put32(b,e->boot);r=rj_set_proof(&e->machine,id,RW_PROOF_PIN_BOOT,b,4);repinned++;}
        kept++;
    }
    /* fx-instacc round 6 (third review, item 2): the sweep only after a
     * complete pass. COMMIT releases every pin not marked since BEGIN: after
     * a pass that stopped (an account lookup, memory, a journal write) the
     * later jobs were never visited and would lose their pins, and the next
     * pass of this boot would cancel them as broken. Every pin stays until a
     * later pass (a new BEGIN, a new generation) completes. */
    if(!r){r=e->fs.pins(e->fs.context,2,&held);
        logf_(e,"[registry] restart pins jobs=%u repinned=%u cancelled=%u held=%u error=%d",kept,repinned,cancelled,held,r);}
    else logf_(e,"[registry] restart pins jobs=%u repinned=%u cancelled=%u result=incomplete kept-pins=%u error=%d",
               kept,repinned,cancelled,held,r);
    return r;
}
/* ---- fx-instacc round 5 (D11): personal journals of deleted accounts ------ */
static int personal_open(struct rw_engine *,const struct rb_identity *,struct rj_queue *);
static void personal_close(struct rw_engine *,struct rj_queue *);
/* Account-retirement maintenance (the boot step): every active index record
 * names an account with a personal journal holding non-final work. A
 * deleted account (ACCOUNTS ESRCH) has every non-final job of that journal,
 * at the recorded (retired, never reassigned) profile, cancelled; the
 * records stay under the retired uid as evidence. An account whose journal
 * holds nothing non-final any more completes its index record. */
static int index_maintenance(struct rw_engine *e)
{
    int r=0;unsigned retired=0,done=0;
    for(unsigned i=0;i<rj_count(&e->machine)&&!r;i++){
        const uint8_t *j=rj_job(&e->machine,i);
        if(rb_get32(j+RJ_JOB_KIND)!=RJ_INDEX||rb_get32(j+RJ_JOB_STATE)!=RJ_PREPARED)continue;
        uint64_t id=rb_get64(j);uint32_t uid=rb_get32(j+RJ_JOB_UID);
        struct rb_identity who={0};int enabled=0,a=e->account(e->account_context,uid,&who,&enabled);
        if(a&&a!=-ESRCH){r=a;break;}
        int deleted=a==-ESRCH;
        struct rb_identity at={0};at.uid=uid;
        snprintf(at.profile,sizeof(at.profile),"%s",deleted?rj_string(j,0):who.profile);
        struct rj_queue q;int p=personal_open(e,&at,&q);
        if(p==-ENOENT||p==-ENOTDIR){r=rj_index_done(&e->machine,id);done++;continue;}   /* the profile is gone */
        if(p){logf_(e,"[registry] restart personal journal uid=%u error=%d",uid,p);continue;}
        unsigned open_jobs=0;
        if(deleted){p=rj_cancel_deleted(&q);retired++;}
        for(unsigned k=0;!p&&k<rj_count(&q);k++){unsigned st=rb_get32(rj_job(&q,k)+RJ_JOB_STATE);open_jobs+=st!=RJ_COMPLETE&&st!=RJ_CANCELLED;}
        personal_close(e,&q);
        if(p){logf_(e,"[registry] restart personal journal uid=%u retire-error=%d",uid,p);continue;}
        if(!open_jobs){r=rj_index_done(&e->machine,id);done++;}
    }
    if(retired||done)logf_(e,"[registry] restart personal index retired=%u completed=%u error=%d",retired,done,r);
    return r;
}
/* ---- fx-instacc round 6 (third review, item 7): index repair ---------------
 * At every boot step, before account-retirement maintenance: each personal
 * journal under the two profile roots (layout 0 /Windows/Profiles, layout 1
 * /CiukiOS/Users) that holds non-final work and has no active index record
 * gets one, so a deleted account's work is found: journals written before
 * D11 (rounds 2-4) and any a fault left unindexed. The journal header names
 * its uid; personal_open (rj_open) then validates the whole journal (machine
 * SID, volume, scope, uid, CRC). A journal that cannot be read or indexed is
 * logged and left as it is; the boot step goes on.
 * fx-instacc round 7 (fourth review, item 2): a discovered journal whose
 * account is deleted (ACCOUNTS ESRCH) is retired here, without an index
 * record: rj_cancel_deleted cancels its non-final jobs (each job's uid
 * looked up again) and the records stay CANCELLED under the retired uid as
 * evidence (user-security contract, replay rules: "account deletion
 * cancels jobs and retains evidence under retired uid"). Before, the
 * retirement needed an index record first, and a machine journal holding
 * 64 non-final records (compaction frees nothing) left the deleted
 * account's legacy work pending for good. A live account's journal is
 * indexed as before; one that cannot be indexed now is found again by the
 * next boot step's scan (meanwhile nothing of it runs for anyone else:
 * personal work replays only in a fresh session of its own uid). */
static const char *const profile_roots[]={"/Windows/Profiles","/CiukiOS/Users"};
static int index_active(const struct rj_queue *m,uint32_t uid)
{
    for(unsigned i=0;i<rj_count(m);i++){const uint8_t *j=rj_job(m,i);
        if(rb_get32(j+RJ_JOB_KIND)==RJ_INDEX&&rb_get32(j+RJ_JOB_STATE)==RJ_PREPARED&&rb_get32(j+RJ_JOB_UID)==uid)return 1;}
    return 0;
}
/* The uid a profile's personal journal header names (the current file, or
 * the replacement or backup an interrupted write left). 0, or -ENOENT. */
static int journal_uid(const struct rw_engine *e,const char *profile,uint32_t *uid)
{
    static const char *const names[]={"personal.v2","personal.v2.new","personal.v2.bak"};
    for(unsigned i=0;i<sizeof(names)/sizeof(*names);i++){
        char path[320];int n=snprintf(path,sizeof(path),"%s%s/Settings/Restart/%s",e->journal_root,profile,names[i]);
        if(n<0||(size_t)n>=sizeof(path))return -ENAMETOOLONG;
        int fd=open(path,O_RDONLY|O_CLOEXEC);if(fd<0)continue;
        uint8_t h[RJ_HEADER];ssize_t got=read(fd,h,sizeof(h));close(fd);
        if(got==(ssize_t)sizeof(h)&&!memcmp(h,"CIUKIRS2",8)&&rb_get32(h+28)==RJ_PERSONAL&&rb_get32(h+32)){*uid=rb_get32(h+32);return 0;}
    }
    return -ENOENT;
}
static void index_repair(struct rw_engine *e)
{
    unsigned repaired=0,retired=0,failed=0;
    for(unsigned r=0;r<sizeof(profile_roots)/sizeof(*profile_roots);r++){
        char dir[320];int n=snprintf(dir,sizeof(dir),"%s%s",e->journal_root,profile_roots[r]);
        if(n<0||(size_t)n>=sizeof(dir))continue;
        DIR *d=opendir(dir);if(!d)continue;
        for(struct dirent *x;(x=readdir(d));){
            if(!strcmp(x->d_name,".")||!strcmp(x->d_name,".."))continue;
            struct rb_identity at={0};uint32_t uid=0;
            n=snprintf(at.profile,sizeof(at.profile),"%s/%s",profile_roots[r],x->d_name);
            if(n<0||(size_t)n>=sizeof(at.profile)||journal_uid(e,at.profile,&uid)||index_active(&e->machine,uid))continue;
            at.uid=uid;struct rj_queue q;int p=personal_open(e,&at,&q);
            if(p){logf_(e,"[registry] restart personal index uid=%u result=unreadable error=%d",uid,p);failed++;continue;}
            unsigned open_jobs=0;
            for(unsigned k=0;k<rj_count(&q);k++){unsigned st=rb_get32(rj_job(&q,k)+RJ_JOB_STATE);open_jobs+=st!=RJ_COMPLETE&&st!=RJ_CANCELLED;}
            if(!open_jobs){personal_close(e,&q);continue;}
            /* round 7: a deleted account needs no index to be retired */
            struct rb_identity who={0};int enabled=0,a=e->account(e->account_context,uid,&who,&enabled);
            if(a==-ESRCH){
                int c=rj_cancel_deleted(&q);personal_close(e,&q);
                logf_(e,"[registry] restart personal index uid=%u result=%s jobs=%u error=%d",uid,c?"unretired":"retired",open_jobs,c);
                if(!c){retired++;continue;}   /* a failed retirement is indexed below, so maintenance retries it */
            }else personal_close(e,&q);   /* a live account, or ACCOUNTS not answering: index; maintenance decides */
            int y=rj_index_put(&e->machine,uid,at.profile);
            if(y==-ENOSPC){int c=rj_compact(&e->machine,1);y=c?c:rj_index_put(&e->machine,uid,at.profile);}
            logf_(e,"[registry] restart personal index uid=%u result=%s jobs=%u error=%d",uid,y?"unindexed":"repaired",open_jobs,y);
            if(y)failed++;else repaired++;
        }
        closedir(d);
    }
    if(repaired||retired||failed)logf_(e,"[registry] restart personal index repair repaired=%u retired=%u failed=%u",repaired,retired,failed);
}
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
    }else if(e->machine.faulted){
        /* round 6 (item 6): a seal of the last attempt failed: its durable state first */
        int x=rj_reload(&e->machine);logf_(e,"[registry] restart machine journal reload error=%d",x);if(x)return x;
    }
    /* D10: rounds 2-3 records without admission epochs wait for the next start */
    if(e->boot){unsigned migrated=0;int m=rj_migrate(&e->machine,e->boot,0,&migrated);
        if(migrated||m)logf_(e,"[registry] restart migrate legacy=%u error=%d",migrated,m);if(m)return m;}
    struct queue_keys *k=malloc(sizeof(*k));if(!k)return -ENOMEM;
    machine_keys(e,k);int r=reconcile(e,&e->machine,k,e->broker->win32?e->broker->win32->roots[0]:NULL,1);free(k);
    if(r)return r;
    index_repair(e);                        /* round 6 (item 7): unindexed personal journals */
    r=index_maintenance(e);if(r)return r;   /* D11 */
    r=pin_sync(e);if(r)return r;            /* D2: before anything is applied */
    unsigned jobs=rj_count(&e->machine);struct rj_maintenance m;r=rj_maintain(&e->machine,&m);
    if(!r)r=pin_sync(e);                    /* the pins of finished work go */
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
    /* D10: a rounds 2-3 record waits for another logon session of its owner */
    if(c->session&&e->boot){unsigned migrated=0;int m=rj_migrate(q,e->boot,c->session,&migrated);
        if(migrated||m)logf_(e,"[registry] restart migrate uid=%u legacy=%u error=%d",c->uid,migrated,m);}
    return 0;
}
static void personal_close(struct rw_engine *e,struct rj_queue *q)
{
    rj_close(q);free(e->personal_store.io.context);memset(&e->personal_store,0,sizeof(e->personal_store));
}
/* One admission: hold rules (finding 8), CONSUMING (finding 7), then the
 * removal of the moved values and the flags cleared once it is durable.
 * fx-instacc round 5 (D3): the moved values leave together with their
 * receipts, all or none, in one commit (consume_step); the flags clear only
 * after it. A failure leaves the jobs CONSUMING for reconcile. */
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
    struct wr_key *keys[RJ_JOBS];const char *names[RJ_JOBS];uint64_t moved[RJ_JOBS];uint8_t identity[RJ_JOBS][32];unsigned n=0;
    for(unsigned i=0;i<s->count;i++)if(s->key[i]){keys[n]=s->key[i];names[n]=s->name[i];moved[n]=ids[i];
        memcpy(identity[n],s->spec[i].registry_identity,32);n++;}
    free(ids);
    /* moved: removed before it can run anywhere else; while the removal is
     * not durable the jobs stay CONSUMING (never replayed) and the next
     * STATUS/NEXT/boot step completes it (reconcile) */
    if(n){
        struct consume c={s->receipts,n,moved,(const uint8_t (*)[32])identity,keys,names,0,NULL};
        int d=s->receipts?rb_registry_step(e->broker,consume_step,&c,0):-EIO;
        if(d)logf_(e,"[registry] restart admit values=%u commit-error=%d",n,d);
        else{d=rj_clear_flags(q,moved,n,RJ_FLAG_CONSUMING);if(d)logf_(e,"[registry] restart admit values=%u seal-error=%d",n,d);}
    }
    return 0;
}
static int stage_machine(struct rw_engine *e,struct stage *s,const struct rb_identity *as,int do_admit)
{
    s->receipts=e->broker&&e->broker->win32?e->broker->win32->roots[0]:NULL;   /* D3: HKLM's receipts */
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
        const uint8_t *j=rj_job(&e->machine,i);if(rb_get32(j+RJ_JOB_STATE)!=RJ_PREPARED||rb_get32(j+RJ_JOB_KIND)==RJ_INDEX)continue;
        uint32_t uid=rb_get32(j+RJ_JOB_UID);int ok=-1;
        for(unsigned k=0;k<n;k++)if(checked[k]==uid)ok=verdict[k];
        if(ok<0){ok=initiator_state(e,uid);if(ok==-ESRCH)ok=1;   /* deleted: cancelled by the boot step, not held */
            else if(ok<0)return ok;checked[n]=uid;verdict[n++]=ok;}
        if(!ok)(*held)++;
    }
    return 0;
}
/* fx-instacc round 6 (third review, item 7): the active index record of
 * the caller's personal journal, durable (rj_index_put seals; an existing
 * record with the same profile is kept). A full machine journal is
 * compacted once (COMPLETE records, then the oldest CANCELLED evidence). */
static int index_ensure(struct rw_engine *e,const struct rb_identity *c)
{
    if(e->machine.faulted){int x=rj_reload(&e->machine);if(x)return x;}
    int r=rj_index_put(&e->machine,c->uid,c->profile);
    if(r==-ENOSPC){int x=rj_compact(&e->machine,1);r=x?x:rj_index_put(&e->machine,c->uid,c->profile);}
    return r;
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
    struct wr_key *root=NULL;
    if(!p)p=user_keys(e,c,k,&root);
    if(!p&&s)s->receipts=root;
    if(!p&&(k->count||consuming_left(&q)))p=reconcile(e,&q,k,root,0);
    if(!p&&k->count)p=stage_values(e,s,&q,k,0,c,1);
    /* fx-instacc round 6 (third review, item 7): discoverability before
     * publication. The machine journal's index record (D11) is durable
     * before any personal job is: a crash between the two leaves an index
     * with nothing behind it (completed by the next boot step), never
     * personal work that account-retirement maintenance cannot find. An
     * index that cannot be written (a write fault, a full machine journal
     * after compaction) refuses the personal admission: the values stay in
     * the hive, the request reports the error and the count as refused. */
    if(!p&&s->count){int x=index_ensure(e,c);
        if(x){logf_(e,"[registry] restart personal uid=%u result=refused reason=index jobs=%u error=%d",c->uid,s->count,x);
            s->refused+=s->count;p=x;}}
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
        if(!r&&is_admin){r=admit(e,&e->machine,l->retained,s,e->boot,0,&machine);if(r==-EACCES){pending=s->inputs;r=0;}
            /* D2: the pins of lines refused after their checks go now, not at the next boot step */
            int x=pin_sync(e);if(x)logf_(e,"[registry] restart pins error=%d",x);}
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
        /* D5: the full identity of the hand-off: link, journal (scope, owner), job */
        e->outstanding[slot]=(struct rw_outstanding){l->retained,id,q==&e->machine?RJ_MACHINE:RJ_PERSONAL,c->uid,0,l->id};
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
    machine_keys(e,k);int r=reconcile(e,&e->machine,k,e->broker->win32?e->broker->win32->roots[0]:NULL,0);free(k);return r;
}
static int personal_consumption(struct rw_engine *e,const struct rb_identity *c,struct rj_queue *q)
{
    if(!consuming_left(q))return 0;
    struct queue_keys *k=malloc(sizeof(*k));if(!k)return -ENOMEM;
    struct wr_key *root=NULL;int r=user_keys(e,c,k,&root);if(!r)r=reconcile(e,q,k,root,0);free(k);return r;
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
    if(e->outstanding[slot].id&&e->outstanding[slot].link==l->id)return -EBUSY;   /* D5: a dead link's record in this slot is not this link's */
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
/* fx-instacc round 6 (third review, item 6): an acknowledgement whose
 * write failed or whose job is no longer HANDED: 0 when the durable journal
 * already holds the outcome asked for (the failed write took effect, or an
 * earlier attempt did), otherwise the error. */
static int durable_answer(const struct rj_queue *q,uint64_t id,uint32_t result,int error)
{
    unsigned at=index_of(q,id);if(at>=RJ_JOBS)return error;
    const uint8_t *j=rj_job(q,at);
    return rb_get32(j+RJ_JOB_KIND)==RJ_PROGRAM&&rb_get32(j+RJ_JOB_STATE)==(result==1?(unsigned)RJ_COMPLETE:(unsigned)RJ_CANCELLED)?0:error;
}
/* fx-instacc round 4 (finding 3): the acknowledgement of this link's
 * outstanding hand-off, by job id and scope. fx-instacc round 5 (D6): a
 * repeat of the acknowledgement this link committed last answers 0
 * (idempotent: a lost reply is retried); result 3 releases the hand-off
 * without a result (the desktop could not learn the outcome): the job
 * stays HANDED and is asked about (uncertain). The outstanding record stays
 * until a durable answer: any other error leaves it for a retry. */
static int op_done(struct rw_engine *e,struct rb_link *l,unsigned slot,const struct rb_identity *c,uint32_t result,const uint8_t *in)
{
    uint64_t id=rb_get64(in+8);uint32_t scope=rb_get32(in+16),error=rb_get32(in+20);
    struct rw_outstanding *o=&e->outstanding[slot],*last=&e->acknowledged[slot];
    if((result<1||result>3)||!id||(scope!=RJ_MACHINE&&scope!=RJ_PERSONAL)||(result!=2&&error))return -EINVAL;
    if(last->link==l->id&&last->id==id&&last->scope==scope&&last->uid==c->uid&&last->result==result&&
       !(o->link==l->id&&o->id==id))return 0;   /* already committed */
    if(o->link!=l->id||o->retained!=l->retained||o->id!=id||o->scope!=scope||(scope==RJ_PERSONAL&&o->uid!=c->uid))return -EINVAL;
    int r=0;
    if(result==3){logf_(e,"[registry] restart done uid=%u job=%llu scope=%u result=abandoned",c->uid,(unsigned long long)id,scope);}
    else if(scope==RJ_MACHINE){
        r=rj_acknowledge(&e->machine,l->retained,id,result==1);
        /* round 6 (item 6): a failed seal: the durable journal decides (the
         * write may have taken effect); otherwise the error is retried */
        if(r&&e->machine.faulted){int x=rj_reload(&e->machine);
            logf_(e,"[registry] restart machine journal reload error=%d",x);if(!x)r=durable_answer(&e->machine,id,result,r);}
        else if(r==-EINVAL)r=durable_answer(&e->machine,id,result,r);
    }
    else{struct rj_queue q;r=personal_open(e,c,&q);if(!r){r=rj_acknowledge(&q,l->retained,id,result==1);
        if(r==-EINVAL)r=durable_answer(&q,id,result,r);   /* a failed write that took effect: read back as final */
        personal_close(e,&q);}}
    if(!r){*last=*o;last->result=result;memset(o,0,sizeof(*o));}
    else if(r==-EINVAL||r==-EACCES)memset(o,0,sizeof(*o));   /* the job is not this link's hand-off any more */
    if(result!=3)logf_(e,"[registry] restart done uid=%u job=%llu scope=%u result=%s launch-error=%u error=%d",c->uid,(unsigned long long)id,scope,
          result==1?"finished":"launch-failed",error,r);
    return r;
}
static int op_approve(struct rw_engine *e,struct rb_link *l,const struct rb_identity *c,uint8_t *out)
{
    if(!admin(c))return -EPERM;
    if(!e->boot)return -EAGAIN;   /* finding 8 */
    unsigned requeued=0,admitted=0;int r=0;
    for(unsigned i=0;i<rj_count(&e->machine)&&!r;i++){
        const uint8_t *j=rj_job(&e->machine,i);if(rb_get32(j+RJ_JOB_STATE)!=RJ_PREPARED||rb_get32(j+RJ_JOB_KIND)==RJ_INDEX)continue;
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
        if(!r)r=pin_sync(e);   /* D2: pins of refused or cancelled lines go */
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
/* fx-instacc round 5 (D5): a live link's outstanding hand-off with the
 * complete identity (scope, the personal journal's owner, job id). */
static int held_by_link(const struct rw_engine *e,unsigned scope,uint32_t uid,uint64_t id)
{
    for(unsigned s=0;s<RB_LINK_MAX;s++){const struct rw_outstanding *o=&e->outstanding[s];
        if(o->id==id&&o->scope==scope&&(scope==RJ_MACHINE||o->uid==uid)&&e->broker->links[s].retained&&e->broker->links[s].id==o->link)return 1;}
    return 0;
}
static int uncertain(const struct rw_engine *e,const uint8_t *j,unsigned scope,uint32_t uid)
{
    if(rb_get32(j+RJ_JOB_KIND)!=RJ_PROGRAM||rb_get32(j+RJ_JOB_STATE)!=RJ_HANDED||rb_get32(j+RJ_JOB_UID)!=uid)return 0;
    return !held_by_link(e,scope,uid,rb_get64(j));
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
        if(!uncertain(e,j,RJ_MACHINE,c->uid))continue;
        if(seen++==index){uncertain_reply(j,RJ_MACHINE,out,used);found=1;}}
    struct rj_queue q;int p=personal_open(e,c,&q);
    if(!p){
        for(unsigned i=0;i<rj_count(&q);i++){const uint8_t *j=rj_job(&q,i);
            if(!uncertain(e,j,RJ_PERSONAL,c->uid))continue;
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
    if(held_by_link(e,scope,c->uid,id))return -EBUSY;   /* still held by a live link (D5: the same job, not just the same id) */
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
    /* fx-instacc round 6 (third review, item 6): a machine-journal seal that
     * failed (q->faulted) left the in-memory journal ahead of the disk; it
     * is read back from its durable state before any request uses it, so a
     * job whose acknowledgement could not be written is HANDED again (asked
     * about, acknowledged by a retry) and never shown final. A journal that
     * still cannot be read answers EIO (the desktop retries). */
    if(e->machine.faulted){int x=rj_reload(&e->machine);logf_(e,"[registry] restart machine journal reload error=%d",x);
        if(x)return x==-ENOMEM||x==-EAGAIN?x:-EIO;}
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
