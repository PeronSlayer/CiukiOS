/* SPDX-License-Identifier: MIT. Runtime ZIP folders / installer staging.
 * Whole minizip reader; see docs/validation/fx-xf6.md for sources and policy. */
#include "zip.h"
#include "../../sdk/libzip/ciukizip.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#ifndef __i386__
#include <sys/random.h>   /* getentropy on the host; CiukiOS declares it in <unistd.h> (round 6 encryption headers) */
#endif
#include "l10n.h"
#include "zip_names.inc"   /* fx-explorerperf round 6: OEM code page names */

/* fx-explorerperf: the archive is read through a buffered positional input. The first
 * request reads the tail (APPNOTE.TXT 4.3.16: the end of central directory record,
 * 22 bytes plus a comment of at most 65,535, and before it the Zip64 locator, 4.3.15,
 * and record, 4.3.14); the central directory it names is then read with one
 * sequential request (4.3.6: it ends where those records start). Every central
 * header minizip asks for afterwards is a copy from memory. Other small reads go
 * through one window (ZIP_WINDOW bytes, never 64 KiB: the consumer test's fault
 * injector fails exactly that allocation size, the inflater's buffer); a read of
 * half a window or more goes straight to the file. */
#define ZIP_TAIL (0xFFFFu + 22u + 20u + 56u)
#define ZIP_CD_WHOLE (32u << 20)
#define ZIP_WINDOW (128u << 10)
struct zip_input {
    int fd; uint64_t size;
    unsigned char *tail, *cd, *win;
    uint64_t tail_at, cd_at, win_at; size_t tail_len, cd_len, win_len;
    uint64_t read_bytes; unsigned reads;
};
static int input_pread(struct zip_input *s,uint64_t offset,void *buf,size_t len)
{
    unsigned char *p=buf; s->reads++;
    while (len) {
        if (offset>(uint64_t)INT64_MAX) return -1;
        ssize_t got=pread(s->fd,p,len,(off_t)offset);
        if (got<0 && errno==EINTR) continue;
        if (got<=0) return -1;
        p+=got; len-=(size_t)got; offset+=(uint64_t)got; s->read_bytes+=(uint64_t)got;
    }
    return 0;
}
static int input_has(const unsigned char *b,uint64_t at,size_t n,uint64_t offset,size_t len)
{ return b && offset>=at && len<=n && offset-at<=(uint64_t)(n-len); }
static int zip_read(void *ctx,uint64_t offset,void *buf,size_t len)
{
    struct zip_input *s=ctx;
    if (offset>s->size || len>s->size-offset) return -1;
    if (input_has(s->cd,s->cd_at,s->cd_len,offset,len)) { memcpy(buf,s->cd+(offset-s->cd_at),len); return 0; }
    if (input_has(s->tail,s->tail_at,s->tail_len,offset,len)) { memcpy(buf,s->tail+(offset-s->tail_at),len); return 0; }
    if (input_has(s->win,s->win_at,s->win_len,offset,len)) { memcpy(buf,s->win+(offset-s->win_at),len); return 0; }
    if (len>=ZIP_WINDOW/2) return input_pread(s,offset,buf,len);
    if (!s->win && !(s->win=malloc(ZIP_WINDOW))) return input_pread(s,offset,buf,len);
    size_t n=s->size-offset<ZIP_WINDOW ? (size_t)(s->size-offset) : ZIP_WINDOW;
    s->win_len=0;
    if (input_pread(s,offset,s->win,n)) return -1;
    s->win_at=offset; s->win_len=n; memcpy(buf,s->win,len); return 0;
}
static uint64_t zip_le(const unsigned char *p,unsigned n) { uint64_t v=0; while (n--) v=v<<8|p[n]; return v; }
static void input_prefetch(struct zip_input *s)
{
    size_t n=s->size<ZIP_TAIL ? (size_t)s->size : ZIP_TAIL;
    if (n<22 || !(s->tail=malloc(n))) return;
    if (input_pread(s,s->size-n,s->tail,n)) { free(s->tail); s->tail=NULL; return; }
    s->tail_at=s->size-n; s->tail_len=n;
    const unsigned char *b=s->tail; size_t i=n-22+1; int found=0;
    while (!found && i-- > 0) found=b[i]=='P' && b[i+1]=='K' && b[i+2]==5 && b[i+3]==6 && zip_le(b+i+20,2)<=n-i-22;
    if (!found) return;   /* minizip reports the archive as invalid */
    uint64_t end=s->tail_at+i, cd_size=zip_le(b+i+12,4);
    if (i>=20 && b[i-20]=='P' && b[i-19]=='K' && b[i-18]==6 && b[i-17]==7) {
        /* The Zip64 record ends where its locator starts; its size field leaves out the leading 12 bytes. */
        uint64_t locator=s->tail_at+i-20; int record=0; size_t k=i>=20+56 ? i-20-56+1 : 0;
        while (!record && k-- > 0)
            record=b[k]=='P' && b[k+1]=='K' && b[k+2]==6 && b[k+3]==6 && s->tail_at+k+12+zip_le(b+k+4,8)==locator;
        if (!record) return;   /* outside the tail: minizip's reads go through the window */
        end=s->tail_at+k; cd_size=zip_le(b+k+40,8);
    } else if (cd_size==0xFFFFFFFFu) return;
    if (!cd_size || cd_size>end || cd_size>ZIP_CD_WHOLE) return;
    uint64_t at=end-cd_size;
    if (at>=s->tail_at) return;   /* already read with the tail */
    if (!(s->cd=malloc((size_t)cd_size))) return;
    if (input_pread(s,at,s->cd,(size_t)cd_size)) { free(s->cd); s->cd=NULL; return; }
    s->cd_at=at; s->cd_len=(size_t)cd_size;
}
static void input_close(struct zip_input *s)
{
    if (s->fd>=0) close(s->fd);
    free(s->tail); free(s->cd); free(s->win);
    s->fd=-1; s->tail=s->cd=s->win=NULL; s->tail_len=s->cd_len=s->win_len=0;
}
static int input_open(struct zip_input *s,const char *path,struct stat *st)
{
    memset(s,0,sizeof(*s)); s->fd=-1;
    int fd=open(path,O_RDONLY); if (fd<0) return -errno;
    if (fstat(fd,st)) { int error=errno ? -errno : -EIO; close(fd); return error; }
    if (S_ISDIR(st->st_mode)) { close(fd); return -EISDIR; }
    s->fd=fd; s->size=st->st_size>0 ? (uint64_t)st->st_size : 0;
    input_prefetch(s);
    return 0;
}
struct zip_member { char *name; uint64_t size; int64_t mtime; int directory, encrypted; };
struct zip_archive {
    struct zip_input input;
    ciukizip *zip;
    struct zip_member *members;
    unsigned count;
};
static int zip_error(int code)
{
    switch (code) {
    case CIUKIZIP_OK: case CIUKIZIP_E_END: return 0;
    case CIUKIZIP_E_NOMEM: return -ENOMEM;
    case CIUKIZIP_E_IO: return -EIO;
    case CIUKIZIP_E_LIMIT: return -ENAMETOOLONG;
    case CIUKIZIP_E_TOOBIG: case CIUKIZIP_E_BOMB: return -EFBIG;
    case CIUKIZIP_E_ENCRYPTED: case CIUKIZIP_E_BADPASSWORD: return -EACCES;
    case CIUKIZIP_E_UNSAFE_NAME: return -EPERM;
    case CIUKIZIP_E_METHOD: case CIUKIZIP_E_LEGACY_METHOD: return -ENOTSUP;
    default: return -EILSEQ;
    }
}
/* Last-write time of a member (<=0: keep the extraction time). The Unix-time extra
 * fields give exact UTC with the precedence of Info-ZIP UnZip 6.0 (ciukizip_entry_mtime:
 * 0x5455, else 0x5855/0x000d; a found time is used even when it is 0, as UnZip does);
 * otherwise the DOS date and time of the LOCAL header are the zipper's local time (APPNOTE.TXT 4.4.6),
 * converted in the system zone as UnZip does (dos_to_unix_time). */
/* ---- fx-explorerperf round 6: the passwords of protected archives ----
 * Windows XP's Compressed Folders protect members with the traditional PKWARE encryption (APPNOTE 6.1, "ZipCrypto") and
 * ask for the password when a protected member is opened, copied or extracted; the password given is kept for that
 * archive while the program runs, so the next member of the same archive does not ask again. Kept here per archive
 * path, in memory only (cleared before it is freed); files_zip_password(archive, NULL) says whether one is kept. The
 * password's bytes are the name rule's (zip_names.inc): the OEM code page when every character is in it, else UTF-8. */
#define ZIP_PASSWORDS 8
static struct { char path[FM_PATH]; char *password; uint64_t used; } zip_passwords[ZIP_PASSWORDS];
static pthread_mutex_t zip_password_lock=PTHREAD_MUTEX_INITIALIZER;
static uint64_t zip_password_clock;
static void zip_secret_free(char *s) { if (s) { volatile char *v=s; while (*v) *v++=0; free(s); } }
int files_zip_password(const char *archive,const char *password)
{
    if (!archive || strlen(archive)>=FM_PATH) return -EINVAL;
    char *copy=NULL;
    if (password && password[0]) {
        size_t n=strlen(password); copy=malloc(n+1); if (!copy) return -ENOMEM;
        size_t length=0; if (zip_utf8_to_oem(password,copy,n+1,&length)) memcpy(copy,password,n+1);
    }
    pthread_mutex_lock(&zip_password_lock);
    int found=-1, slot=0;
    for (int i=0;i<ZIP_PASSWORDS;i++) {
        if (zip_passwords[i].password && !strcmp(zip_passwords[i].path,archive)) found=i;
        if (!zip_passwords[i].password || (zip_passwords[slot].password && zip_passwords[i].used<zip_passwords[slot].used)) slot=i;
    }
    int known=found>=0;
    if (password) {
        int at=found>=0 ? found : slot;
        zip_secret_free(zip_passwords[at].password); zip_passwords[at].password=NULL;
        if (copy) { snprintf(zip_passwords[at].path,FM_PATH,"%s",archive); zip_passwords[at].password=copy; zip_passwords[at].used=++zip_password_clock; }
    }
    pthread_mutex_unlock(&zip_password_lock);
    return password ? 0 : known;
}
/* The kept password of archive (a copy for zip_secret_free), or NULL. */
static char *zip_password_get(const char *archive)
{
    char *copy=NULL;
    pthread_mutex_lock(&zip_password_lock);
    for (int i=0;i<ZIP_PASSWORDS;i++) if (zip_passwords[i].password && !strcmp(zip_passwords[i].path,archive)) {
        copy=strdup(zip_passwords[i].password); zip_passwords[i].used=++zip_password_clock; break;
    }
    pthread_mutex_unlock(&zip_password_lock);
    return copy;
}
/* round 6: the password of a protected member: the kept one; none (or, retry, a kept one that did not open it, forgotten
 * first) asks "Password Needed" through progress->password on the calling thread (KB 306531; Raymond Chen, The Old New
 * Thing, 2025-09-02: Explorer keeps the password of a ZIP for the session, per path, and asks again when it is wrong).
 * 0 and *out (zip_secret_free), -ECANCELED, or -EACCES without a callback. */
static int zip_password_need(const char *archive,const char *member,const struct files_zip_progress *p,int retry,char **out)
{
    *out=NULL;
    if (retry) (void)files_zip_password(archive,"");
    if ((*out=zip_password_get(archive))) return 0;
    if (!p || !p->password) return -EACCES;
    int r=p->password(p->ctx,member);
    if (r) return r<0 ? r : -ECANCELED;
    return (*out=zip_password_get(archive)) ? 0 : -EACCES;
}
/* Traditional encryption only (APPNOTE 4.4.4 bit 0; bits 6 and 13, strong encryption and a masked central directory,
 * are not read: -EACCES as before). */
static int zip_crypt_supported(const ciukizip_entry *e) { return !(e->flags&0x2040u); }
/* The zipper's local time (APPNOTE 4.4.6) as a Unix time, 0 when invalid. */
static int64_t zip_civil_time(int year,int mon,int mday,int hour,int min,int sec)
{
    if (year<1980 || mon<1 || mon>12 || mday<1 || mday>31 || hour<0 || hour>23 ||
        min<0 || min>59 || sec<0 || sec>59) return 0;
#if defined(__i386__)
    struct tm t; memset(&t,0,sizeof(t));
    t.tm_year=year-1900; t.tm_mon=mon-1; t.tm_mday=mday; t.tm_hour=hour; t.tm_min=min; t.tm_sec=sec; t.tm_isdst=-1;
    time_t when=mktime(&t);
    return when>0 ? (int64_t)when : 0;
#else
    /* Host harnesses run in UTC (apps/desktop/tz_env.h): days from the civil date (H. Hinnant's algorithm). */
    int64_t y=year-(mon<=2), era=y/400, yoe=y-era*400;
    int64_t doy=(153*(mon+(mon>2 ? -3 : 9))+2)/5+mday-1, doe=yoe*365+yoe/4-yoe/100+doy;
    int64_t days=era*146097+doe-719468;
    int64_t when=days*86400+hour*3600+min*60+sec;
    return when>0 ? when : 0;
#endif
}
static int64_t zip_member_time(ciukizip *zip,const ciukizip_entry *e)
{
    int64_t seconds=0; int found=0; uint32_t ldos=0;
    ciukizip_entry ent=*e;
    if (!ciukizip_entry_mtime(zip,&seconds,&found,&ldos) && found) return seconds;
    e=&ent;
    if (ldos) {   /* UnZip converts the local header's DOS time (G.lrec.last_mod_dos_datetime) */
        ent.year=1980+(int)(ldos>>25); ent.mon=(int)((ldos>>21)&15); ent.mday=(int)((ldos>>16)&31);
        ent.hour=(int)((ldos>>11)&31); ent.min=(int)((ldos>>5)&63); ent.sec=(int)(ldos&31)*2;
    }
    return zip_civil_time(e->year,e->mon,e->mday,e->hour,e->min,e->sec);
}
/* fx-explorerperf round 6: an MS-DOS date and time (date<<16 | time, APPNOTE 4.4.6) as a Unix time, 0 when invalid. */
static int64_t zip_dos_time(uint32_t dos)
{
    return zip_civil_time(1980+(int)(dos>>25),(int)((dos>>21)&15),(int)((dos>>16)&31),(int)((dos>>11)&31),(int)((dos>>5)&63),(int)(dos&31)*2);
}
int files_zip_location(char out[FM_PATH],const char *archive)
{
    if (!archive || archive[0]!='/' || strchr(archive,'|')) return -EINVAL;
    int n=snprintf(out,FM_PATH,"zip:%s|",archive);
    return n<0 || n>=FM_PATH ? -ENAMETOOLONG : 0;
}
int files_zip_parts(const char *location,char archive[FM_PATH],const char **prefix)
{
    if (strncmp(location,"zip:/",5)) return -EINVAL;
    const char *end=strchr(location+4,'|');
    if (!end || end-location-4>=FM_PATH || strchr(end+1,'|')) return -EINVAL;
    size_t n=(size_t)(end-location-4); memcpy(archive,location+4,n); archive[n]=0;
    *prefix=end+1;
    if (**prefix && ((*prefix)[strlen(*prefix)-1]!='/' || !ciukizip_safe_name(*prefix))) return -EPERM;
    return 0;
}
static void zip_close(struct zip_archive *a)
{
    ciukizip_close(a->zip);
    input_close(&a->input);
    for (unsigned i=0;i<a->count;i++) free(a->members[i].name);
    free(a->members); memset(a,0,sizeof(*a));
}
static int zip_order(const void *lhs,const void *rhs)
{ return strcasecmp(((const struct zip_member *)lhs)->name,((const struct zip_member *)rhs)->name); }
static int zip_open(struct zip_archive *a,const char *path)
{
    memset(a,0,sizeof(*a)); a->input.fd=-1;
    struct stat st; int error=input_open(&a->input,path,&st);
    if (error) return error;
    ciukizip_source source={zip_read,&a->input,a->input.size};
    error=zip_error(ciukizip_open(&a->zip,&source,NULL));
    uint64_t count=0;
    if (!error) error=zip_error(ciukizip_entry_count(a->zip,&count));
    if (!error && (count>UINT_MAX || count>SIZE_MAX/sizeof(*a->members))) error=-ENOMEM;
    if (!error) { a->members=calloc(count ? (size_t)count : 1,sizeof(*a->members)); if (!a->members) error=-ENOMEM; }
    ciukizip_entry e;
    int rc=error ? CIUKIZIP_E_END : ciukizip_first(a->zip,&e);
    while (!error && rc==CIUKIZIP_OK) {
        /* Attributes' high word holds Unix mode; never follow archive links or special nodes. */
        unsigned type=(e.external_attr>>16)&0170000u;
        if (type && type!=0100000u && type!=0040000u) { error=-EPERM; break; }
        if (!zip_crypt_supported(&e)) { error=-EACCES; break; }
        if (e.method!=0 && e.method!=8) { error=-ENOTSUP; break; }
        if (a->count>=count) { error=-EILSEQ; break; }
        if ((error=zip_entry_name(&e))) break;   /* round 6: OEM code page names as UTF-8 */
        struct zip_member *m=&a->members[a->count];
        m->name=malloc(strlen(e.name)+1); if (!m->name) { error=-ENOMEM; break; }
        strcpy(m->name,e.name); m->directory=e.is_dir || type==0040000u; m->size=e.uncompressed_size; m->mtime=zip_member_time(a->zip,&e);
        m->encrypted=e.encrypted;
        for (char *p=m->name;*p;p++) if (*p=='\\') *p='/';
        size_t n=strlen(m->name); if (n && m->name[n-1]=='/') m->name[n-1]=0;
        if (!m->name[0] || strstr(m->name,"//")) error=-EPERM;
        /* Windows aliases (trailing dots/spaces, empty or dot components) must not
         * turn two ZIP names into the same native target. */
        for (const char *p=m->name;*p;p++) if ((*p=='.' || *p==' ') && (!p[1] || p[1]=='/')) error=-EPERM;
        a->count++;
        rc=ciukizip_next(a->zip,&e);
    }
    if (!error) error=zip_error(rc);
    if (!error && a->count!=count) error=-EILSEQ;
    if (!error) {
        struct zip_member *sorted=malloc((a->count ? a->count : 1)*sizeof(*sorted));
        if (!sorted) error=-ENOMEM;
        else {
            memcpy(sorted,a->members,a->count*sizeof(*sorted));
            qsort(sorted,a->count,sizeof(*sorted),zip_order);
            for (unsigned i=1;i<a->count;i++) {
                struct zip_member *p=&sorted[i-1], *m=&sorted[i];
                if (!strcasecmp(p->name,m->name)) { error=-EPERM; break; }
            }
            /* Check every parent by binary search: a sorted sibling can fall
             * between a file and its descendant (a, a-b, a/b). */
            for (unsigned i=0;!error && i<a->count;i++) {
                char parent[CIUKIZIP_NAME_MAX+1]; strcpy(parent,sorted[i].name);
                for (char *p=parent;*p;p++) if (*p=='/') {
                    *p=0; struct zip_member key={.name=parent};
                    struct zip_member *found=bsearch(&key,sorted,a->count,sizeof(*sorted),zip_order);
                    *p='/'; if (found && !found->directory) { error=-EPERM; break; }
                }
            }
            free(sorted);
        }
    }
    if (error) zip_close(a);
    return error;
}
/* ---- fx-explorerperf: the member index, kept per process ----
 * Windows Me/XP's Compressed Folders show an archive as folders (KB 306531); every
 * folder of the archive is shown from one parse of its central directory. The index
 * is a tree of the members' path components (implied folders included), each folder's
 * children sorted case-insensitively (ASCII, the comparison Files' refusals always
 * used), kept for the life of the window's process and keyed by the archive's path,
 * size, modification time and file number: a folder inside the archive is a lookup,
 * not a parse, and a changed archive is read again. Refusals (unsafe names, encrypted
 * or unsupported members, conflicting names, a damaged directory) are kept the same
 * way, so a refused archive is not parsed again on every click either. */
struct zip_node {
    uint32_t name, parent, kids, count;   /* component in the pool; children kids[kids..kids+count) */
    uint32_t member;                      /* central directory ordinal + 1; 0: a folder implied by deeper names */
    uint32_t dos_date;
    uint64_t size;
    uint8_t directory, encrypted;         /* round 6: traditional PKWARE encryption (APPNOTE 6.1) */
};
struct zip_index {
    char path[FM_PATH]; uint64_t size, ino; int64_t mtime, ctime;
    int error; unsigned refs, detached; uint64_t used;
    struct zip_node *nodes; unsigned count, capacity;
    uint32_t *kids;
    char *pool; size_t pool_used, pool_capacity;
    unsigned members, reads, encrypted; uint64_t read_bytes, build_us;   /* round 6: encrypted members */
};
#define ZIP_CACHE_SLOTS 8
#define ZIP_CACHE_BYTES (32u << 20)
static pthread_mutex_t zip_cache_lock=PTHREAD_MUTEX_INITIALIZER;
static struct zip_index *zip_cache[ZIP_CACHE_SLOTS];
static uint64_t zip_cache_clock;
static uint64_t zip_now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (uint64_t)t.tv_sec*1000000ull+(uint64_t)t.tv_nsec/1000u; }
static unsigned fold(unsigned c) { return c>='A' && c<='Z' ? c+32 : c; }
/* a (NUL-terminated) against b[0..n) */
static int fold_cmp_n(const char *a,const char *b,size_t n)
{
    for (size_t i=0;i<n;i++) {
        unsigned x=fold((unsigned char)a[i]), y=fold((unsigned char)b[i]);
        if (!a[i]) return -1;
        if (x!=y) return x<y ? -1 : 1;
    }
    return a[n] ? 1 : 0;
}
static size_t index_bytes(const struct zip_index *x)
{ return sizeof(*x)+(size_t)x->capacity*sizeof(*x->nodes)+(size_t)x->count*sizeof(*x->kids)+x->pool_capacity; }
static void index_free(struct zip_index *x)
{ if (x) { free(x->nodes); free(x->kids); free(x->pool); free(x); } }
static const char *node_name(const struct zip_index *x,uint32_t n) { return x->pool+x->nodes[n].name; }

struct zip_build { struct zip_index *x; uint32_t *slots; unsigned mask; int conflict; };
static uint32_t build_hash(uint32_t parent,const char *s,size_t n)
{
    uint32_t h=2166136261u^parent*0x9e3779b9u;
    for (size_t i=0;i<n;i++) h=(h^fold((unsigned char)s[i]))*16777619u;
    return h;
}
static int build_grow(struct zip_build *b)
{
    unsigned cap=b->mask ? (b->mask+1)*2 : 1024;
    uint32_t *slots=calloc(cap,sizeof(*slots)); if (!slots) return -ENOMEM;
    for (unsigned i=0;b->mask && i<=b->mask;i++) if (b->slots[i]) {
        const struct zip_node *n=&b->x->nodes[b->slots[i]-1]; const char *name=b->x->pool+n->name;
        unsigned at=build_hash(n->parent,name,strlen(name))&(cap-1);
        while (slots[at]) at=(at+1)&(cap-1);
        slots[at]=b->slots[i];
    }
    free(b->slots); b->slots=slots; b->mask=cap-1; return 0;
}
/* The child of `parent` named s[0..n) (ASCII case folded), created when missing. */
static int build_child(struct zip_build *b,uint32_t parent,const char *s,size_t n,uint32_t *out)
{
    struct zip_index *x=b->x;
    if ((x->count+1)*2>b->mask && build_grow(b)) return -ENOMEM;
    unsigned at=build_hash(parent,s,n)&b->mask;
    for (;b->slots[at];at=(at+1)&b->mask) {
        uint32_t k=b->slots[at]-1;
        if (x->nodes[k].parent==parent && !fold_cmp_n(node_name(x,k),s,n)) { *out=k; return 0; }
    }
    if (x->count==UINT32_MAX-1 || n>=FM_PATH) return -ENOMEM;
    if (x->count==x->capacity) {
        unsigned cap=x->capacity ? x->capacity*2 : 256;
        struct zip_node *v=realloc(x->nodes,(size_t)cap*sizeof(*v)); if (!v) return -ENOMEM;
        x->nodes=v; x->capacity=cap;
    }
    if (x->pool_used+n+1>x->pool_capacity) {
        size_t cap=x->pool_capacity ? x->pool_capacity*2 : 16384;
        while (cap<x->pool_used+n+1) cap*=2;
        if (cap>UINT32_MAX) return -ENOMEM;
        char *v=realloc(x->pool,cap); if (!v) return -ENOMEM;
        x->pool=v; x->pool_capacity=cap;
    }
    uint32_t k=x->count++;
    x->nodes[k]=(struct zip_node){.name=(uint32_t)x->pool_used,.parent=parent,.directory=1};
    memcpy(x->pool+x->pool_used,s,n); x->pool[x->pool_used+n]=0; x->pool_used+=n+1;
    x->nodes[parent].count++;
    b->slots[at]=k+1; *out=k; return 0;
}
/* One member's normalised name (separators '/', no trailing '/'). The checks are those
 * of the whole-archive reader below: two names equal but for ASCII case, and a file
 * named as another member's folder, refuse the archive (EPERM). */
static int build_member(struct zip_build *b,const char *name,int directory,int encrypted,uint64_t size,uint32_t dos,uint32_t ordinal)
{
    uint32_t node=0;
    for (const char *p=name;;) {
        const char *slash=strchr(p,'/'); size_t n=slash ? (size_t)(slash-p) : strlen(p);
        uint32_t child; int error=build_child(b,node,p,n,&child); if (error) return error;
        struct zip_node *c=&b->x->nodes[child];
        if (slash) {
            if (c->member && !c->directory) b->conflict=-EPERM;
            node=child; p=slash+1; continue;
        }
        if (c->member || (!directory && c->count)) b->conflict=-EPERM;
        else { c->member=ordinal+1; c->directory=(uint8_t)!!directory; c->encrypted=(uint8_t)!!encrypted; c->size=size; c->dos_date=dos; }
        return 0;
    }
}
static int kid_order(const struct zip_index *x,uint32_t l,uint32_t r)
{ const char *b=node_name(x,r); return fold_cmp_n(node_name(x,l),b,strlen(b)); }
static void kids_sort(const struct zip_index *x,uint32_t *v,uint32_t *temp,unsigned n)
{
    for (unsigned width=1;width<n;width*=2) {
        for (unsigned lo=0;lo<n;lo+=2*width) {
            unsigned mid=lo+width<n ? lo+width : n, hi=lo+2*width<n ? lo+2*width : n, i=lo, j=mid, k=lo;
            while (i<mid && j<hi) temp[k++]=kid_order(x,v[i],v[j])<=0 ? v[i++] : v[j++];
            while (i<mid) temp[k++]=v[i++];
            while (j<hi) temp[k++]=v[j++];
        }
        memcpy(v,temp,(size_t)n*sizeof(*v));
    }
}
static int build_children(struct zip_index *x)
{
    uint32_t total=0;
    for (unsigned i=0;i<x->count;i++) { x->nodes[i].kids=total; total+=x->nodes[i].count; }
    x->kids=malloc(((size_t)total+1)*sizeof(*x->kids));
    uint32_t *fill=calloc((size_t)x->count+1,sizeof(*fill)), *temp=malloc(((size_t)total+1)*sizeof(*temp));
    if (!x->kids || !fill || !temp) { free(fill); free(temp); return -ENOMEM; }
    for (unsigned i=1;i<x->count;i++) { uint32_t p=x->nodes[i].parent; x->kids[x->nodes[p].kids+fill[p]++]=i; }
    for (unsigned i=0;i<x->count;i++) if (x->nodes[i].count>1) kids_sort(x,x->kids+x->nodes[i].kids,temp,x->nodes[i].count);
    free(fill); free(temp); return 0;
}
/* The node at `path` (components separated by '/', an optional trailing '/'); 0 is the root. */
static int index_lookup(const struct zip_index *x,const char *path,uint32_t *out)
{
    uint32_t node=0;
    for (const char *p=path;*p;) {
        const char *slash=strchr(p,'/'); size_t n=slash ? (size_t)(slash-p) : strlen(p);
        if (!n || !x->nodes[node].directory) return -ENOENT;
        const uint32_t *v=x->kids+x->nodes[node].kids; unsigned lo=0, hi=x->nodes[node].count; int found=0;
        while (lo<hi) {
            unsigned mid=lo+(hi-lo)/2; int c=fold_cmp_n(node_name(x,v[mid]),p,n);
            if (!c) { node=v[mid]; found=1; break; }
            if (c<0) lo=mid+1; else hi=mid;
        }
        if (!found) return -ENOENT;
        p+=n; if (*p=='/') p++;
    }
    *out=node; return 0;
}
static int index_build(struct zip_index *x,const char *path)
{
    uint64_t t0=zip_now_us();
    struct zip_input in; struct stat st; ciukizip *zip=NULL;
    struct zip_build b={x,NULL,0,0};
    ciukizip_entry *e=malloc(sizeof(*e));
    int error=e ? input_open(&in,path,&st) : -ENOMEM;
    if (!e) in.fd=-1;
    if (!error) {
        x->size=in.size; x->mtime=(int64_t)st.st_mtime; x->ctime=(int64_t)st.st_ctime; x->ino=(uint64_t)st.st_ino;
        ciukizip_source source={zip_read,&in,in.size};
        error=zip_error(ciukizip_open(&zip,&source,NULL));
    }
    uint64_t count=0;
    if (!error) error=zip_error(ciukizip_entry_count(zip,&count));
    if (!error && count>UINT_MAX) error=-ENOMEM;
    uint32_t root; if (!error) error=build_child(&b,0,"",0,&root);   /* node 0: the archive's root */
    if (!error) { x->nodes[0].parent=0; x->nodes[0].count=0; }
    int rc=error ? CIUKIZIP_E_END : ciukizip_first(zip,e);
    unsigned seen=0;
    while (!error && rc==CIUKIZIP_OK) {
        unsigned type=(e->external_attr>>16)&0170000u;
        if (type && type!=0100000u && type!=0040000u) { error=-EPERM; break; }
        if (!zip_crypt_supported(e)) { error=-EACCES; break; }   /* round 6: traditional encryption is listed */
        if (e->method!=0 && e->method!=8) { error=-ENOTSUP; break; }
        if (seen>=count) { error=-EILSEQ; break; }
        if ((error=zip_entry_name(e))) break;   /* round 6: OEM code page names as UTF-8 */
        char *name=e->name;
        for (char *p=name;*p;p++) if (*p=='\\') *p='/';
        size_t n=strlen(name); if (n && name[n-1]=='/') name[--n]=0;
        if (!name[0] || strstr(name,"//")) { error=-EPERM; break; }
        for (const char *p=name;*p;p++) if ((*p=='.' || *p==' ') && (!p[1] || p[1]=='/')) error=-EPERM;
        if (error) break;
        error=build_member(&b,name,e->is_dir || type==0040000u,e->encrypted,e->uncompressed_size,e->dos_date,seen);
        x->encrypted+=e->encrypted && !e->is_dir;
        seen++;
        if (!error) rc=ciukizip_next(zip,e);
    }
    if (!error) error=zip_error(rc);
    if (!error && seen!=count) error=-EILSEQ;
    if (!error) error=b.conflict;
    if (!error) error=build_children(x);
    x->members=seen;
    ciukizip_close(zip);
    if (e) { x->read_bytes=in.read_bytes; x->reads=in.reads; input_close(&in); }
    free(e); free(b.slots);
    if (error) { free(x->nodes); free(x->kids); free(x->pool); x->nodes=NULL; x->kids=NULL; x->pool=NULL; x->count=x->capacity=0; x->pool_used=x->pool_capacity=0; }
    x->error=error; x->build_us=zip_now_us()-t0;
    return error;
}
static int index_current(const struct zip_index *x,const struct stat *st)
{
    return x->size==(uint64_t)st->st_size && x->mtime==(int64_t)st->st_mtime && x->ctime==(int64_t)st->st_ctime && x->ino==(uint64_t)st->st_ino;
}
static void index_release(struct zip_index *x)
{
    if (!x) return;
    pthread_mutex_lock(&zip_cache_lock);
    int dead=!--x->refs && x->detached;
    pthread_mutex_unlock(&zip_cache_lock);
    if (dead) index_free(x);
}
/* Under the lock: the kept index of `path` (current for *st, or any when st is NULL), referenced. */
static struct zip_index *cache_find(const char *path,const struct stat *st)
{
    for (unsigned i=0;i<ZIP_CACHE_SLOTS;i++) {
        struct zip_index *x=zip_cache[i];
        if (x && !strcmp(x->path,path) && (!st || index_current(x,st))) { x->refs++; x->used=++zip_cache_clock; return x; }
    }
    return NULL;
}
static void cache_drop(unsigned i)
{
    struct zip_index *x=zip_cache[i]; zip_cache[i]=NULL;
    if (x->refs) x->detached=1; else index_free(x);
}
/* Keep a new index (referenced by the caller), replacing the archive's older one and
 * evicting the least recently used unreferenced ones over the budget. */
static void cache_keep(struct zip_index *x)
{
    pthread_mutex_lock(&zip_cache_lock);
    for (unsigned i=0;i<ZIP_CACHE_SLOTS;i++) if (zip_cache[i] && !strcmp(zip_cache[i]->path,x->path)) cache_drop(i);
    x->refs++; x->used=++zip_cache_clock;
    for (;;) {
        size_t total=index_bytes(x); unsigned free_slot=ZIP_CACHE_SLOTS, oldest=ZIP_CACHE_SLOTS;
        for (unsigned i=0;i<ZIP_CACHE_SLOTS;i++) {
            if (!zip_cache[i]) { if (free_slot==ZIP_CACHE_SLOTS) free_slot=i; continue; }
            total+=index_bytes(zip_cache[i]);
            if (oldest==ZIP_CACHE_SLOTS || zip_cache[i]->used<zip_cache[oldest]->used) oldest=i;
        }
        if (free_slot<ZIP_CACHE_SLOTS && total<=ZIP_CACHE_BYTES) { zip_cache[free_slot]=x; break; }
        if (oldest==ZIP_CACHE_SLOTS) { x->detached=1; break; }   /* larger than the budget alone: used once, not kept */
        cache_drop(oldest);
    }
    pthread_mutex_unlock(&zip_cache_lock);
}
void files_zip_cache_clear(void)
{
    pthread_mutex_lock(&zip_cache_lock);
    for (unsigned i=0;i<ZIP_CACHE_SLOTS;i++) if (zip_cache[i]) cache_drop(i);
    pthread_mutex_unlock(&zip_cache_lock);
}
/* The archive's index, current for its file (one stat when kept; a parse otherwise), referenced. */
static int index_get(const char *archive,unsigned flags,struct files_zip_stats *stats,struct zip_index **out)
{
    *out=NULL;
    if (flags&FILES_ZIP_MEMORY) {
        pthread_mutex_lock(&zip_cache_lock); struct zip_index *x=cache_find(archive,NULL); pthread_mutex_unlock(&zip_cache_lock);
        if (!x) return -EWOULDBLOCK;
        if (stats) { stats->cached=1; stats->members=x->members; }
        *out=x; return 0;
    }
    struct stat st; if (stat(archive,&st)) return errno ? -errno : -EIO;
    pthread_mutex_lock(&zip_cache_lock); struct zip_index *x=cache_find(archive,&st); pthread_mutex_unlock(&zip_cache_lock);
    if (x) { if (stats) { stats->cached=1; stats->members=x->members; } *out=x; return 0; }
    if (strlen(archive)>=FM_PATH || !(x=calloc(1,sizeof(*x)))) return strlen(archive)>=FM_PATH ? -ENAMETOOLONG : -ENOMEM;
    strcpy(x->path,archive);
    int error=index_build(x,archive);
    if (stats) { stats->cached=0; stats->members=x->members; stats->reads+=x->reads; stats->read_bytes+=x->read_bytes; stats->build_us+=x->build_us; }
    if (error==-ENOMEM) { index_free(x); return error; }   /* not a property of the archive */
    cache_keep(x); *out=x; return 0;
}
int files_zip_list_ex(const char *location,fm_shell_emit emit,void *ctx,unsigned flags,struct files_zip_stats *stats)
{
    char path[FM_PATH]; const char *prefix; int error=files_zip_parts(location,path,&prefix);
    if (error) return error;
    struct zip_index *x; error=index_get(path,flags,stats,&x); if (error) return error;
    uint32_t folder=0;
    error=x->error;
    if (!error) error=index_lookup(x,prefix,&folder);
    if (!error && !x->nodes[folder].directory) error=-ENOENT;
    struct fm_shell_item *item=error ? NULL : calloc(1,sizeof(*item));
    if (!error && !item) error=-ENOMEM;
    const struct zip_node *f=error ? NULL : &x->nodes[folder];
    /* translated once per listing, not per member (a folder of 4,000 members asked for 12,000 translations) */
    const char *folder_type=_("File Folder"), *file_type=_("Compressed File");
    const char *comment=_("Read-only ZIP folder. Use Extract All... before opening files.");
    /* fx-explorerperf round 2: the item is filled field by field (its other bytes are never read): clearing all
     * 5,192 bytes per member was a measurable part of a 4,000-member folder's listing on the UI thread */
    size_t location_length=strlen(location);
    for (unsigned i=0;!error && i<f->count;i++) {
        uint32_t k=x->kids[f->kids+i]; const struct zip_node *c=&x->nodes[k];
        const char *name=node_name(x,k); size_t n=strlen(name);
        if (n>=FM_NAME) { error=-ENAMETOOLONG; break; }
        memcpy(item->name,name,n+1);
        item->folder=c->directory; item->rank=0; item->program[0]=0;
        for (unsigned a=0;a<FM_SHELL_ARGS;a++) item->argument[a][0]=0;
        snprintf(item->type,sizeof(item->type),"%s",item->folder ? folder_type : file_type);
        snprintf(item->comment,sizeof(item->comment),"%s",comment);
        snprintf(item->icon,sizeof(item->icon),"%s",item->folder ? "type:folder" : "type:file");
        item->target[0]=0;
        if (item->folder) {
            if (location_length+n+2>sizeof(item->target)) { error=-ENAMETOOLONG; break; }
            memcpy(item->target,location,location_length); memcpy(item->target+location_length,name,n);
            item->target[location_length+n]='/'; item->target[location_length+n+1]=0;
        }
        error=emit(ctx,item);
        if (stats && !error) stats->rows++;
    }
    free(item); index_release(x); return error;
}
int files_zip_list(const char *location,fm_shell_emit emit,void *ctx) { return files_zip_list_ex(location,emit,ctx,0,NULL); }
int files_zip_known(const char *location)
{
    char path[FM_PATH]; const char *prefix; struct zip_index *x; uint32_t folder;
    if (files_zip_parts(location,path,&prefix) || index_get(path,FILES_ZIP_MEMORY,NULL,&x)) return 0;
    int known=!x->error && !index_lookup(x,prefix,&folder) && x->nodes[folder].directory;
    index_release(x); return known;
}
/* fx-explorerperf round 6: what the kept index (memory only, for the UI thread's menus) says of the archive of a
 * location: FILES_ZIP_HAS_FILES when it holds a file, FILES_ZIP_HAS_PASSWORD when a file of it is protected. */
int files_zip_protected(const char *location)
{
    char path[FM_PATH]; const char *prefix; struct zip_index *x;
    if (files_zip_parts(location,path,&prefix) || index_get(path,FILES_ZIP_MEMORY,NULL,&x)) return -EWOULDBLOCK;
    int state=-EWOULDBLOCK;
    if (!x->error) {
        state=x->encrypted ? FILES_ZIP_HAS_PASSWORD : 0;
        for (unsigned i=0;i<x->count && !(state&FILES_ZIP_HAS_FILES);i++) if (x->nodes[i].member && !x->nodes[i].directory) state|=FILES_ZIP_HAS_FILES;
    }
    index_release(x); return state;
}

struct zip_created { char *path; int directory; int64_t mtime; };
static int zip_record(struct zip_created **created,unsigned *count,const char *path,int directory)
{
    if (*count==UINT_MAX || (uint64_t)*count+1>SIZE_MAX/sizeof(**created)) return -ENOMEM;
    void *v=realloc(*created,((size_t)*count+1)*sizeof(**created)); if (!v) return -ENOMEM;
    *created=v; char *copy=malloc(strlen(path)+1); if (!copy) return -ENOMEM;
    strcpy(copy,path); (*created)[(*count)++]=(struct zip_created){copy,directory,0}; return 0;
}
static int zip_mkdir(const struct fm_vfs *fs,const char *path,struct zip_created **created,unsigned *count,int root)
{
    int error=fs->mkdir(fs->ctx,path);
    if (error==-EEXIST && !root) {
        struct fm_meta m; error=fs->stat_path(fs->ctx,path,&m);
        return error ? error : m.type==FM_DIR ? 0 : -EPERM;
    }
    if (error) return error;
    error=zip_record(created,count,path,1);
    if (error) fs->rmdir(fs->ctx,path);
    return error;
}
/* Restores a last-write time through the optional metadata setter (time only,
 * attributes untouched). Cosmetic: a refusal never fails the extraction. */
static void zip_stamp(const struct fm_vfs *fs,const char *path,int directory,int64_t mtime)
{
    if (!fs->metadata || mtime<=0) return;
    struct fm_meta m; memset(&m,0,sizeof(m));
    m.type=directory ? FM_DIR : FM_FILE; m.modified=mtime; m.time_mask=FM_TIME_ONLY_MODIFIED;
    (void)fs->metadata(fs->ctx,path,&m);
}
struct files_zip_run {
    const struct files_zip_progress *progress;
    unsigned files; uint64_t bytes, total;
};
static void zip_report(struct files_zip_run *r,unsigned total_files,const char *name)
{
    if (r->progress && r->progress->update) r->progress->update(r->progress->ctx,r->files,total_files,r->bytes,r->total,name);
}
/* Cancel is polled before each chunk write and between members, never inside the minizip stream. */
struct zip_output { const struct fm_vfs *fs; int fd, error; struct files_zip_run *run; unsigned total_files; const char *name; };
static int zip_write(void *ctx,const void *bytes,size_t len)
{
    struct zip_output *out=ctx; const unsigned char *data=bytes;
    while (len) {
        const struct files_zip_progress *p=out->run->progress;
        if (p && p->cancelled && p->cancelled(p->ctx)) { out->error=-ECANCELED; return -1; }
        unsigned n=len>FM_CHUNK ? FM_CHUNK : (unsigned)len;
        int put=out->fs->write(out->fs->ctx,out->fd,data,n);
        if (put==-EINTR) continue;
        if (put<=0 || (unsigned)put>n) { out->error=put<0 ? put : -EIO; return -1; }
        data+=put; len-=(unsigned)put; out->run->bytes+=(unsigned)put;
        zip_report(out->run,out->total_files,out->name);
    }
    return 0;
}
int files_zip_extract(const struct fm_vfs *fs,const char *archive,const char *destination)
{ return files_zip_extract_progress(fs,archive,destination,NULL); }
int files_zip_extract_progress(const struct fm_vfs *fs,const char *archive,const char *destination,const struct files_zip_progress *progress)
{
    if (!fs || !destination || destination[0]!='/' || strlen(destination)>=FM_PATH ||
        !strcmp(destination,"/") || destination[strlen(destination)-1]=='/') return -EINVAL;
    struct zip_archive a; int error=zip_open(&a,archive); if (error) return error;
    /* round 6: protected members are extracted with the archive's kept password (files_zip_password), asked for
     * ("Password Needed") when the first one comes; Cancel goes on without them (skip) */
    char *password=NULL; int skip=0;
    struct zip_created *created=NULL; unsigned count=0;
    struct zip_created *stamps=NULL; unsigned stamp_count=0;   /* folders stamped last: a child changes its parent's time */
    struct files_zip_run run={.progress=progress};
    unsigned total_files=0;
    for (unsigned i=0;i<a.count;i++) if (!a.members[i].directory) { total_files++; run.total+=a.members[i].size; }
    /* A cancel keeps what was completed, as an Explorer copy does; only the file being written is removed. */
    int cancelled=0;
    error=zip_mkdir(fs,destination,&created,&count,1);
    zip_report(&run,total_files,"");
    ciukizip_entry e;
    int rc=0;
    for (unsigned i=0;!error && i<a.count;i++) {
        if (progress && progress->cancelled && progress->cancelled(progress->ctx)) { error=-ECANCELED; break; }
        rc=i ? ciukizip_next(a.zip,&e) : ciukizip_first(a.zip,&e);
        if (rc) { error=rc==CIUKIZIP_E_END ? -EILSEQ : zip_error(rc); break; }
        struct zip_member *m=&a.members[i]; char path[FM_PATH];
        int length=snprintf(path,sizeof(path),"%s/%s",destination,m->name);
        if (length<0 || (size_t)length>=sizeof(path)) { error=-ENAMETOOLONG; break; }
        size_t base=strlen(destination)+1;
        for (char *p=path+base;!error && *p;p++) if (*p=='/') {
            *p=0; error=zip_mkdir(fs,path,&created,&count,0); *p='/';
        }
        if (error) break;
        if (m->directory) {
            error=zip_mkdir(fs,path,&created,&count,0);
            if (!error && m->mtime>0 && !zip_record(&stamps,&stamp_count,path,1)) stamps[stamp_count-1].mtime=m->mtime;
            continue;
        }
        if (m->encrypted && skip) continue;   /* round 6: Password Needed was cancelled: the protected files stay out */
        if (m->encrypted && !password) {
            error=zip_password_need(archive,m->name,progress,0,&password);
            if (error==-ECANCELED && !(progress && progress->cancelled && progress->cancelled(progress->ctx))) { error=0; skip=1; continue; }
            if (error) break;
        }
        for (int attempt=0;;attempt++) {
        int fd=-1;
        /* Allocate the cleanup record before creating a file: an allocation
         * failure must not require unlinking an open file on a DOS volume. */
        if (!error) error=zip_record(&created,&count,path,0);
        if (!error) {
            fd=fs->open(fs->ctx,path,1);
            if (fd==-EEXIST && attempt) { fs->unlink(fs->ctx,path); fd=fs->open(fs->ctx,path,1); }   /* the copy of a wrong password */
            if (fd<0) { error=fd; free(created[--count].path); }
        }
        if (!error) {
            struct zip_output output={.fs=fs,.fd=fd,.run=&run,.total_files=total_files,.name=m->name}; uint64_t got=0;
            zip_report(&run,total_files,m->name);
            uint64_t before=run.bytes;
            error=zip_error(ciukizip_extract_stream(a.zip,m->encrypted ? password : NULL,zip_write,&output,&got));
            if (output.error) error=output.error;
            if (!error && got!=m->size) error=-EILSEQ;
            if (!error) { run.files++; zip_report(&run,total_files,m->name); }
            if (error==-EACCES && m->encrypted) run.bytes=before;   /* round 6: written again with the right password */
        }
        if (fd>=0) {
            if (!error && fs->sync) error=fs->sync(fs->ctx,fd);
            int close_error=fs->close(fs->ctx,fd); if (!error) error=close_error;
            if (!error) zip_stamp(fs,path,0,m->mtime);
        }
        /* round 6: the kept password does not open it: forgotten, Password Needed again (Cancel: the protected files stay
         * out); the partial copy goes */
        if (error==-EACCES && m->encrypted && fd>=0) {
            struct zip_created *c=&created[--count]; fs->unlink(fs->ctx,c->path); free(c->path);
            zip_secret_free(password); password=NULL;
            error=zip_password_need(archive,m->name,progress,1,&password);
            if (error==-ECANCELED && !(progress && progress->cancelled && progress->cancelled(progress->ctx))) { error=0; skip=1; break; }
            if (!error) continue;
        }
        break;
        }
        if (error==-ECANCELED && count && !created[count-1].directory) {
            /* The unfinished member is not left behind; completed ones stay. */
            struct zip_created *c=&created[--count]; fs->unlink(fs->ctx,c->path); free(c->path);
        }
    }
    if (error==-ECANCELED) cancelled=1;
    /* Deepest folders first, after every child exists. */
    while (stamp_count) {
        struct zip_created *c=&stamps[--stamp_count];
        if (!error || cancelled) zip_stamp(fs,c->path,1,c->mtime);
        free(c->path);
    }
    free(stamps);
    while (count) {
        struct zip_created *c=&created[--count];
        if (error && !cancelled) { if (c->directory) fs->rmdir(fs->ctx,c->path); else fs->unlink(fs->ctx,c->path); }
        free(c->path);
    }
    free(created); zip_close(&a); zip_secret_free(password); return error;
}

/* ---- fx-explorerperf: opening a member ----
 * Windows XP opens a file of a compressed folder by extracting it to a temporary folder
 * and starting its associated program on that copy (no Microsoft page documents it;
 * users describe "Temporary Directory N for <archive>" below the user's Temp folder).
 * The copy goes to <temp>/Temporary Directory N for <archive name>/<member path>: N is
 * the first of 1..9 whose copy can be replaced (an older copy still open elsewhere keeps
 * its folder), so repeated opens reuse one folder and nothing accumulates. The copy is
 * written behind (no sync) and gets the member's date; edits never go back into the
 * archive, as on Windows. Round 2 (lead decision 2): the opened copy is read-only, as
 * users report of XP's compressed folders (the program opens it read-only and the user
 * saves elsewhere); the next open clears the attribute before it replaces the copy. */
#define ZIP_ATTR_READONLY 0x01u   /* CIUKI_ATTR_READONLY (abi.h), the FAT read-only bit */
/* Removes an earlier copy at path (a read-only one too: its attribute is cleared first); 0 when gone. */
static int copy_replace(const struct fm_vfs *fs,const char *path)
{
    struct fm_meta m; int error=fs->stat_path(fs->ctx,path,&m);
    if (error==-ENOENT) return 0;
    if (error) return error;
    if (m.type==FM_DIR) return -EISDIR;
    error=fs->unlink(fs->ctx,path);
    if ((error==-EACCES || error==-EPERM) && (m.attributes&ZIP_ATTR_READONLY) && fs->metadata) {
        struct fm_meta writable; memset(&writable,0,sizeof(writable));
        writable.type=FM_FILE; writable.modified=m.modified; writable.attributes=m.attributes&~ZIP_ATTR_READONLY;
        if (!fs->metadata(fs->ctx,path,&writable)) {
            error=fs->unlink(fs->ctx,path);
            if (error) { writable.attributes=m.attributes; (void)fs->metadata(fs->ctx,path,&writable); }   /* in use: as it was */
        }
    }
    return error;
}
/* The copy's date and, for an opened member, the read-only attribute (one metadata call). */
static void copy_finish(const struct fm_vfs *fs,const char *path,int64_t when,int read_only)
{
    if (!read_only) { zip_stamp(fs,path,0,when); return; }
    if (!fs->metadata) return;
    struct fm_meta m; memset(&m,0,sizeof(m));
    m.type=FM_FILE; m.modified=when; m.attributes=ZIP_ATTR_READONLY;
    if (when<=0) { struct fm_meta now; if (!fs->stat_path(fs->ctx,path,&now)) m.modified=now.modified; }
    (void)fs->metadata(fs->ctx,path,&m);
}
static int member_path(char *out,size_t cap,const char *temp,unsigned n,const char *archive,const char *member)
{
    int len=snprintf(out,cap,"%s/Temporary Directory %u for %s/%s",temp,n,fm_basename(archive),member);
    return len<0 || (size_t)len>=cap ? -ENAMETOOLONG : 0;
}
static int member_folders(const struct fm_vfs *fs,char *path,size_t from)
{
    for (char *p=path+from;*p;p++) if (*p=='/') {
        *p=0; int error=fs->mkdir(fs->ctx,path);
        if (error==-EEXIST) { struct fm_meta m; error=fs->stat_path(fs->ctx,path,&m); if (!error && m.type!=FM_DIR) error=-ENOTDIR; }
        *p='/'; if (error) return error;
    }
    return 0;
}
int files_zip_open_member(const struct fm_vfs *fs,const char *location,const char *temp,char out[FM_PATH])
{
    if (!fs || !location || !temp || temp[0]!='/' || strncmp(location,"zip:/",5)) return -EINVAL;
    const char *sep=strchr(location+4,'|');
    if (!sep || strchr(sep+1,'|') || (size_t)(sep-location-4)>=FM_PATH) return -EINVAL;
    char archive[FM_PATH]; memcpy(archive,location+4,(size_t)(sep-location-4)); archive[sep-location-4]=0;
    const char *member=sep+1; size_t length=strlen(member);
    if (!length || member[length-1]=='/' || !ciukizip_safe_name(member)) return -EPERM;
    struct zip_index *x; int error=index_get(archive,0,NULL,&x); if (error) return error;
    uint32_t node=0; uint32_t ordinal=0;
    error=x->error;
    if (!error) error=index_lookup(x,member,&node);
    if (!error && (x->nodes[node].directory || !x->nodes[node].member)) error=-EISDIR;
    if (!error) ordinal=x->nodes[node].member-1;
    index_release(x);
    if (error) return error;
    /* The member's stored spelling is reached by its ordinal in the central directory. */
    struct zip_archive a; memset(&a,0,sizeof(a)); a.input.fd=-1;
    struct stat st; ciukizip_entry *e=malloc(sizeof(*e));
    error=e ? input_open(&a.input,archive,&st) : -ENOMEM;
    if (!error) { ciukizip_source source={zip_read,&a.input,a.input.size}; error=zip_error(ciukizip_open(&a.zip,&source,NULL)); }
    int rc=error ? CIUKIZIP_E_END : ciukizip_first(a.zip,e);
    for (uint32_t i=0;!error && i<ordinal;i++) { rc=ciukizip_next(a.zip,e); if (rc) error=rc==CIUKIZIP_E_END ? -EILSEQ : zip_error(rc); }
    if (!error && rc) error=zip_error(rc);
    if (!error) error=zip_entry_name(e);   /* round 6: OEM code page names as UTF-8 */
    if (!error) {   /* the archive changed since its index was kept: never extract another member */
        for (char *p=e->name;*p;p++) if (*p=='\\') *p='/';
        if (fold_cmp_n(e->name,member,length)) error=-ESTALE;
    }
    if (!error && !zip_crypt_supported(e)) error=-EACCES;
    if (!error && e->method!=0 && e->method!=8) error=-ENOTSUP;
    /* round 6: a protected member opens with the archive's kept password (files_zip_password); none: -EACCES, the
     * window asks for it ("Password Needed") and opens it again */
    char *password=NULL;
    if (!error && e->encrypted && !(password=zip_password_get(archive))) error=-EACCES;
    char path[FM_PATH]; int fd=-1;
    for (unsigned n=1;!error && n<=9;n++) {
        error=member_path(path,sizeof(path),temp,n,archive,member);
        if (!error) error=member_folders(fs,path,strlen(temp)+1);
        if (error) break;
        fd=fs->open(fs->ctx,path,1);
        if (fd==-EEXIST && !copy_replace(fs,path)) fd=fs->open(fs->ctx,path,1);
        if (fd>=0) break;
        if (fd!=-EEXIST && fd!=-EACCES && fd!=-EBUSY && fd!=-EPERM) error=fd;
        else if (n==9) error=fd;
    }
    if (!error) {
        struct files_zip_run run={0}; uint64_t got=0;
        struct zip_output output={.fs=fs,.fd=fd,.run=&run,.total_files=1,.name=member};
        error=zip_error(ciukizip_extract_stream(a.zip,password,zip_write,&output,&got));
        if (output.error) error=output.error;
        if (!error && got!=e->uncompressed_size) error=-EILSEQ;
        int64_t when=error ? 0 : zip_member_time(a.zip,e);
        int closed=fs->close(fs->ctx,fd); if (!error) error=closed;
        if (error) fs->unlink(fs->ctx,path);
        else { copy_finish(fs,path,when,1); snprintf(out,FM_PATH,"%s",path); }
    }
    zip_secret_free(password); free(e); zip_close(&a); return error;
}

/* ---- fx-explorerperf round 2: copy and drag out of a compressed folder ----
 * Windows XP: "A file that is moved from a compressed folder is automatically uncompressed" (Microsoft
 * KB 306531). Lead decision 3: the selection is extracted on Files' worker to the same Temp folder as an
 * opened member (<temp>/Temporary Directory N for <archive>/<folder>/<item>), as ordinary writable files and
 * folders with the members' dates, and those paths go to the ordinary clipboard, Copy To and drag-and-drop
 * paths (a copy job then copies them like any file). Each item's earlier copy is removed first (a folder
 * with everything below it, only inside that Temp folder); N is the first of 1..9 where that succeeds. One
 * pass over the central directory extracts every selected member (a folder: every member below it). */
struct stage_names { char **v; unsigned count, capacity; };
static int stage_collect(const char *name,const struct fm_meta *meta,void *ctx)
{
    (void)meta; struct stage_names *n=ctx;
    if (!strcmp(name,".") || !strcmp(name,"..")) return 0;
    if (n->count==n->capacity) {
        unsigned cap=n->capacity ? n->capacity*2 : 16; if (cap>1u<<20) return -E2BIG;
        char **v=realloc(n->v,(size_t)cap*sizeof(*v)); if (!v) return -ENOMEM;
        n->v=v; n->capacity=cap;
    }
    if (!(n->v[n->count]=strdup(name))) return -ENOMEM;
    n->count++; return 0;
}
/* path (FM_PATH bytes, used = its length) and everything below it go; the buffer is restored. */
static int stage_remove(const struct fm_vfs *fs,char *path,size_t used,unsigned depth)
{
    struct fm_meta m; int error=fs->stat_path(fs->ctx,path,&m);
    if (error==-ENOENT) return 0;
    if (error) return error;
    if (m.type!=FM_DIR) return copy_replace(fs,path);
    if (depth>=64) return -ENAMETOOLONG;
    struct stage_names names={0};
    error=fs->list(fs->ctx,path,FM_LIST_NAMES_ONLY,stage_collect,&names);
    for (unsigned i=0;!error && i<names.count;i++) {
        size_t n=strlen(names.v[i]);
        if (used+1+n>=FM_PATH) { error=-ENAMETOOLONG; break; }
        path[used]='/'; memcpy(path+used+1,names.v[i],n+1);
        error=stage_remove(fs,path,used+1+n,depth+1);
        path[used]=0;
    }
    for (unsigned i=0;i<names.count;i++) free(names.v[i]);
    free(names.v);
    return error ? error : fs->rmdir(fs->ctx,path);
}
/* Member name (with '/') against item <prefix><name>: 1 the item itself, 2 below it (a folder's member), 0 neither. */
static int fold_starts(const char *a,const char *b,size_t n)   /* a begins with b[0..n), ASCII case folded */
{
    for (size_t i=0;i<n;i++) if (!a[i] || fold((unsigned char)a[i])!=fold((unsigned char)b[i])) return 0;
    return 1;
}
static int stage_match(const char *member,const char *prefix,size_t prefix_length,const char *name)
{
    if (!fold_starts(member,prefix,prefix_length)) return 0;
    member+=prefix_length; size_t n=strlen(name);
    if (!fold_starts(member,name,n)) return 0;
    if (!member[n] || (member[n]=='/' && !member[n+1])) return 1;
    return member[n]=='/' ? 2 : 0;
}
/* fx-explorerperf round 3: the folders above path from `from` on, each one this request creates recorded (a cancelled
 * request removes only what it created). */
static int stage_folders(const struct fm_vfs *fs,char *path,size_t from,struct zip_created **created,unsigned *count)
{
    for (char *p=path+from;*p;p++) if (*p=='/') {
        *p=0; int error=fs->mkdir(fs->ctx,path);
        if (!error) { error=zip_record(created,count,path,1); if (error) fs->rmdir(fs->ctx,path); }
        else if (error==-EEXIST) { struct fm_meta m; error=fs->stat_path(fs->ctx,path,&m); if (!error && m.type!=FM_DIR) error=-ENOTDIR; }
        *p='/'; if (error) return error;
    }
    return 0;
}
/* Files and bytes below node (the node itself when it is a member), for the progress totals. */
static void stage_totals(const struct zip_index *x,uint32_t node,unsigned *files,uint64_t *bytes)
{
    uint32_t stack[64]; unsigned depth=0; stack[depth++]=node;
    while (depth) {
        const struct zip_node *n=&x->nodes[stack[--depth]];
        if (!n->directory) { if (*files<UINT_MAX) (*files)++; *bytes+=n->size; continue; }
        for (uint32_t k=0;k<n->count;k++) {
            uint32_t kid=x->kids[n->kids+k];
            if (!x->nodes[kid].directory) { if (*files<UINT_MAX) (*files)++; *bytes+=x->nodes[kid].size; }
            else if (depth<64) stack[depth++]=kid;
        }
    }
}
static int stage_cancelled(const struct files_zip_progress *p) { return p && p->cancelled && p->cancelled(p->ctx); }
int files_zip_stage(const struct fm_vfs *fs,const char *location,char *const *names,unsigned count,const char *temp,
                    const struct files_zip_progress *progress,char ***out_paths,char **out_types)
{
    *out_paths=NULL; *out_types=NULL;
    if (!fs || !location || !names || !count || !temp || temp[0]!='/' || strncmp(location,"zip:/",5)) return -EINVAL;
    char archive[FM_PATH]; const char *prefix; int error=files_zip_parts(location,archive,&prefix);
    if (error) return error;
    size_t prefix_length=strlen(prefix);
    if (prefix_length && prefix[prefix_length-1]!='/') return -EINVAL;
    for (unsigned i=0;i<count;i++) if (!names[i][0] || strchr(names[i],'/') || strchr(names[i],'|') || !strcmp(names[i],".") || !strcmp(names[i],"..")) return -EINVAL;
    /* the kept index says what each item is (a member or a folder), how much it holds, and refuses what the reader refuses */
    struct zip_index *x; error=index_get(archive,0,NULL,&x); if (error) return error;
    char *types=calloc(count,1); char **paths=calloc(count,sizeof(*paths));
    unsigned char *found=calloc(count,1);
    char *item=malloc(FM_PATH);
    struct files_zip_run run={.progress=progress}; unsigned total_files=0;
    if (!types || !paths || !found || !item) error=-ENOMEM;
    if (!error) error=x->error;
    for (unsigned i=0;!error && i<count;i++) {
        int n=snprintf(item,FM_PATH,"%s%s",prefix,names[i]);
        uint32_t node=0;
        if (n<0 || n>=FM_PATH) error=-ENAMETOOLONG;
        else error=index_lookup(x,item,&node);
        if (!error) { types[i]=x->nodes[node].directory ? 'D' : 'F'; stage_totals(x,node,&total_files,&run.total); }
    }
    index_release(x);
    /* round 3: what this request creates, removed again if it is cancelled or fails (the selection's partial copy);
     * earlier copies elsewhere, opened members and the archive are never touched */
    struct zip_created *created=NULL; unsigned created_count=0;
    if (!error) zip_report(&run,total_files,"");
    /* the Temp folder: the first N where every item's earlier copy could be removed */
    for (unsigned n=1;!error && n<=9;n++) {
        int busy=0;
        for (unsigned i=0;!error && !busy && i<count;i++) {
            if (stage_cancelled(progress)) { error=-ECANCELED; break; }   /* removing a large earlier copy takes a while */
            if (!paths[i] && !(paths[i]=malloc(FM_PATH))) { error=-ENOMEM; break; }
            char member[FM_PATH]; int len=snprintf(member,sizeof(member),"%s%s",prefix,names[i]);
            if (len<0 || (size_t)len>=sizeof(member)) { error=-ENAMETOOLONG; break; }
            error=member_path(paths[i],FM_PATH,temp,n,archive,member);
            if (!error) error=stage_folders(fs,paths[i],strlen(temp)+1,&created,&created_count);
            if (!error) {
                int removed=stage_remove(fs,paths[i],strlen(paths[i]),0);
                if (removed==-EACCES || removed==-EBUSY || removed==-EPERM || removed==-ENOTEMPTY) busy=1;
                else error=removed;
            }
        }
        if (!error && !busy) break;
        if (!error && n==9) error=-EBUSY;
    }
    /* one pass over the central directory */
    struct zip_archive a; memset(&a,0,sizeof(a)); a.input.fd=-1;
    ciukizip_entry *e=error ? NULL : malloc(sizeof(*e));
    char *target=error ? NULL : malloc(FM_PATH);
    if (!error && (!e || !target)) error=-ENOMEM;
    struct stat st;
    if (!error) error=input_open(&a.input,archive,&st);
    if (!error) { ciukizip_source source={zip_read,&a.input,a.input.size}; error=zip_error(ciukizip_open(&a.zip,&source,NULL)); }
    char *made=error ? NULL : malloc(FM_PATH);   /* the last folder whose path exists (stage_folders is called once per folder) */
    if (!error && !made) error=-ENOMEM;
    if (made) made[0]=0;
    int rc=error ? CIUKIZIP_E_END : ciukizip_first(a.zip,e);
    char *password=NULL;   /* round 6: the archive's kept password, fetched (or asked for) at the first protected member */
    for (;!error && !rc;rc=ciukizip_next(a.zip,e)) {
        if (stage_cancelled(progress)) { error=-ECANCELED; break; }
        if ((error=zip_entry_name(e))) break;   /* round 6: OEM code page names as UTF-8 */
        for (char *p=e->name;*p;p++) if (*p=='\\') *p='/';
        unsigned which=count; int how=0;
        for (unsigned i=0;i<count && !how;i++) if ((how=stage_match(e->name,prefix,prefix_length,names[i]))) which=i;
        if (!how) continue;
        if (!ciukizip_safe_name(e->name)) { error=-EPERM; break; }
        found[which]=1;
        /* <copy of the item><the member's path below it> */
        const char *below=e->name+prefix_length+strlen(names[which]);
        int len=snprintf(target,FM_PATH,"%s%s",paths[which],below);
        if (len<0 || len>=FM_PATH) { error=-ENAMETOOLONG; break; }
        size_t tl=strlen(target); if (tl && target[tl-1]=='/') target[--tl]=0;
        /* the folders above the target, from where they differ from the last ones made */
        const char *slash=strrchr(target,'/'); size_t dir=slash ? (size_t)(slash-target) : 0, from=strlen(temp)+1, ml=strlen(made);
        if (ml && ml<=dir && !strncmp(target,made,ml) && (target[ml]=='/' || ml==dir)) from=ml+1;
        if (from<=dir) {
            error=stage_folders(fs,target,from,&created,&created_count); if (error) break;
            memcpy(made,target,dir); made[dir]=0;
        }
        if (e->is_dir) {
            if (types[which]=='F') { error=-EILSEQ; break; }   /* the index had a file there: the archive changed */
            error=fs->mkdir(fs->ctx,target);
            if (!error) { error=zip_record(&created,&created_count,target,1); if (error) fs->rmdir(fs->ctx,target); }
            else if (error==-EEXIST) { struct fm_meta m; error=fs->stat_path(fs->ctx,target,&m); if (!error && m.type!=FM_DIR) error=-ENOTDIR; }
            if (error) break;
            continue;
        }
        if ((types[which]=='D') != (how==2)) { error=-EILSEQ; break; }   /* a file where the index had a folder, or the reverse */
        if (!zip_crypt_supported(e)) { error=-EACCES; break; }
        if (e->method!=0 && e->method!=8) { error=-ENOTSUP; break; }
        /* round 6: a protected member asks Password Needed when no password is kept (or the kept one is wrong) */
        if (e->encrypted && !password && (error=zip_password_need(archive,e->name,progress,0,&password))) break;
        int64_t when=0;
        for (;;) {
            /* the record first: an allocation failure must not leave an open file to remove */
            error=zip_record(&created,&created_count,target,0); if (error) break;
            int fd=fs->open(fs->ctx,target,1);
            if (fd==-EEXIST && !copy_replace(fs,target)) fd=fs->open(fs->ctx,target,1);
            if (fd<0) { error=fd; free(created[--created_count].path); break; }
            uint64_t got=0, before=run.bytes;
            struct zip_output output={.fs=fs,.fd=fd,.run=&run,.total_files=total_files,.name=e->name};
            if (progress && progress->member) progress->member(progress->ctx,e->name,e->uncompressed_size);
            zip_report(&run,total_files,e->name);
            error=zip_error(ciukizip_extract_stream(a.zip,e->encrypted ? password : NULL,zip_write,&output,&got));
            if (output.error) error=output.error;
            if (!error && got!=e->uncompressed_size) error=-EILSEQ;
            when=error ? 0 : zip_member_time(a.zip,e);
            int closed=fs->close(fs->ctx,fd); if (!error) error=closed;
            if (error==-EACCES && e->encrypted) {   /* a wrong password: its partial copy goes, Password Needed again */
                struct zip_created *c=&created[--created_count]; fs->unlink(fs->ctx,c->path); free(c->path);
                run.bytes=before; zip_secret_free(password); password=NULL;
                if (!(error=zip_password_need(archive,e->name,progress,1,&password))) continue;
            }
            break;
        }
        if (error) break;   /* the unfinished copy goes with the rest of this request's below */
        copy_finish(fs,target,when,0);
        run.files++; zip_report(&run,total_files,e->name);
    }
    if (!error && rc!=CIUKIZIP_E_END) error=zip_error(rc);
    /* a folder kept only as implied (no entry of its own, nothing below it: impossible) or an item the archive no
     * longer has: the index was older than the file */
    for (unsigned i=0;!error && i<count;i++) {
        if (found[i]) continue;
        if (types[i]=='D') {
            error=fs->mkdir(fs->ctx,paths[i]);
            if (!error) error=zip_record(&created,&created_count,paths[i],1);
            else if (error==-EEXIST) error=0;
        }
        else error=-ESTALE;
    }
    zip_secret_free(password); free(e); free(target); free(made); zip_close(&a); free(found); free(item);
    /* newest first: every file before the folder that holds it */
    while (created_count) {
        struct zip_created *c=&created[--created_count];
        if (error) { if (c->directory) fs->rmdir(fs->ctx,c->path); else fs->unlink(fs->ctx,c->path); }
        free(c->path);
    }
    free(created);
    if (error) {
        for (unsigned i=0;paths && i<count;i++) free(paths[i]);
        free(paths); free(types); return error;
    }
    *out_paths=paths; *out_types=types; return 0;
}
#include "zip_write.inc"   /* fx-explorerperf round 5: writable compressed folders */
