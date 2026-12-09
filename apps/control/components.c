/* Manifest-backed optional files. SPDX-License-Identifier: MIT */
#include "components.h"
#include "l10n.h"
#include <ciuki/sha256.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "component_state_io.h"
#ifdef __i386__
#define component_stat stat
#else
#define component_stat lstat
#endif
#define MAX_FILES 16384u
/* fx-safedisc round 8: `user` marks a user-data file (a U record, WIN.INI):
 * installed when absent, never verified, never removed, outside the row's
 * file count, size, presence and pending state. Windows 98 Setup creates
 * WIN.INI and programs edit it (Resource Kit wrkc31_3.htm, wrkc25_5.htm). */
struct component_file { char path[260], source[16], hash[65]; uint64_t size; unsigned group, user; };
struct catalogue { struct cp_component rows[CP_COMPONENT_MAX]; struct component_file *files; unsigned count, used, capacity, users; };
static int safe_path(const char *p)
{
    if (!p || *p++!='/') return 0;
    while (*p) {
        const char *start=p;
        while (*p && *p!='/') { if ((unsigned char)*p<32 || *p==127 || *p=='\\' || *p==':') return 0; p++; }
        size_t n=(size_t)(p-start);
        if (!n || (n==1 && *start=='.') || (n==2 && !memcmp(start,"..",2)) || start[n-1]=='.' || start[n-1]==' ') return 0;
        if (*p && !*++p) return 0;
    }
    return 1;
}
static int full_path(struct cp_component_store *s,const char *path,char out[1024],int parents)
{
    if (!safe_path(path)) return -EINVAL;
    const char *root=s->root ? s->root : "";
    int n=snprintf(out,1024,"%s%s",root,path);
    if (n<0 || n>=1024) return -ENAMETOOLONG;
    /* Host fixtures must obey the native namespace's no-symlink property.
     * Check every ancestor before following a path, including new parents. */
    for (char *p=out+strlen(root)+1; *p; p++) if (*p=='/') {
        *p=0; struct stat st;
        int e=component_stat(out,&st);
        if (e && errno==ENOENT && parents) e=mkdir(out,0777);
        if (e) { int error=-errno; *p='/'; return error; }
        if (component_stat(out,&st) || !S_ISDIR(st.st_mode)) { *p='/'; return -EINVAL; }
        *p='/';
    }
    return 0;
}
static int digest(const char *path,char hex[65],uint64_t *bytes)
{
    struct stat st;
    if (component_stat(path,&st)) return -errno;
    if (!S_ISREG(st.st_mode)) return -EINVAL;
    FILE *f=fopen(path,"rb"); if (!f) return -errno;
    unsigned char buffer[2048],hash[32]; struct sha256_ctx sha; sha256_init(&sha);
    uint64_t total=0; size_t n;
    while ((n=fread(buffer,1,sizeof(buffer),f))) { sha256_update(&sha,buffer,n); total+=n; }
    int e=ferror(f) ? -EIO : 0;
    if (fclose(f) && !e) e=-errno;
    if (!e) { sha256_final(&sha,hash); sha256_hex(hash,hex); *bytes=total; }
    return e;
}
static int hash_valid(const char *p)
{
    if (strlen(p)!=64) return 0;
    for (; *p; p++) if (!(*p>='0' && *p<='9') && !(*p>='a' && *p<='f')) return 0;
    return 1;
}
static int load(struct cp_component_store *s,struct catalogue *c)
{
    char full[1024],line[1024]; int e=full_path(s,CP_COMPONENT_CATALOG,full,0);
    if (e) return e;
    FILE *f=fopen(full,"rb"); if (!f) return -errno;
    if (!fgets(line,sizeof(line),f) || strcmp(line,"CIUKICMP1\n")) e=-EINVAL;
    while (!e && fgets(line,sizeof(line),f)) {
        char *fields[6]; unsigned n=0; size_t len=strlen(line);
        if (!len || line[len-1]!='\n') { e=-EINVAL; break; } line[--len]=0;
        char *p=line; fields[n++]=p;
        while ((p=strchr(p,'\t')) && n<6) { *p++=0; fields[n++]=p; }
        if (p || !len) { e=-EINVAL; break; }
        if (n==4 && !strcmp(fields[0],"C")) {
            if (c->used || c->count==CP_COMPONENT_MAX || !*fields[1] || strlen(fields[1])>=32 || strlen(fields[2])>=96 || strlen(fields[3])>=256) { e=-EINVAL; break; }
            for (unsigned i=0;i<c->count;i++) if (!strcmp(c->rows[i].id,fields[1])) e=-EINVAL;
            if (e) break;
            struct cp_component *r=&c->rows[c->count++];
            strcpy(r->id,fields[1]); strcpy(r->title,fields[2]); strcpy(r->description,fields[3]);
        } else if (n==3 && (!strcmp(fields[0],"W") || !strcmp(fields[0],"D"))) {
            unsigned group=0; while (group<c->count && strcmp(c->rows[group].id,fields[1])) group++;
            if (c->used || group==c->count) { e=-EINVAL; break; }
            if (*fields[0]=='W') {
                if (strlen(fields[2])>=sizeof(c->rows[group].warning)) { e=-EINVAL; break; }
                strcpy(c->rows[group].warning,fields[2]);
            } else {
                unsigned dep=0; while (dep<c->count && strcmp(c->rows[dep].id,fields[2])) dep++;
                if (dep==c->count || dep==group) { e=-EINVAL; break; }
                c->rows[group].requires|=1u<<dep;
            }
        } else if (n==6 && !strcmp(fields[0],"F")) {
            unsigned group=0; while (group<c->count && strcmp(c->rows[group].id,fields[1])) group++;
            char *end; errno=0; unsigned long long size=strtoull(fields[3],&end,10);
            if (group==c->count || c->users || !*fields[3] || *fields[3]=='-' || *end || errno || !safe_path(fields[5]) || strlen(fields[5])>=260 || !hash_valid(fields[4]) || strlen(fields[2])!=12 || fields[2][0]!='F' || strcmp(fields[2]+8,".BIN") || c->used==MAX_FILES) { e=-EINVAL; break; }
            for (unsigned k=1;k<8;k++) if (fields[2][k]<'0' || fields[2][k]>'9') e=-EINVAL;
            char expected[16]; snprintf(expected,sizeof(expected),"F%07u.BIN",c->used);
            if (strcmp(expected,fields[2]) || (c->used && strcasecmp(c->files[c->used-1].path,fields[5])>=0)) e=-EINVAL;
            if (e) break;
            if (c->used==c->capacity) {
                unsigned capacity=c->capacity ? c->capacity*2 : 32;
                void *next=realloc(c->files,capacity*sizeof(*c->files));
                if (!next) { e=-ENOMEM; break; } c->files=next; c->capacity=capacity;
            }
            struct component_file *r=&c->files[c->used++];
            *r=(struct component_file){.size=size,.group=group};
            strcpy(r->path,fields[5]); strcpy(r->source,fields[2]); strcpy(r->hash,fields[4]);
            if (UINT64_MAX-c->rows[group].bytes<size) { e=-EOVERFLOW; break; }
            c->rows[group].files++; c->rows[group].bytes+=size;
        } else if (n==3 && !strcmp(fields[0],"U")) {
            /* U records follow the F records and name one of the same
             * component's files, at most once. */
            unsigned group=0,at=0; while (group<c->count && strcmp(c->rows[group].id,fields[1])) group++;
            while (at<c->used && strcasecmp(c->files[at].path,fields[2])) at++;
            if (group==c->count || at==c->used || c->files[at].group!=group || c->files[at].user) { e=-EINVAL; break; }
            c->files[at].user=1; c->users++;
            c->rows[group].files--; c->rows[group].bytes-=c->files[at].size;
        } else e=-EINVAL;
    }
    if (ferror(f) && !e) e=-EIO;
    if (fclose(f) && !e) e=-errno;
    for (unsigned i=0;!e && i<c->count;i++) if (!c->rows[i].files) e=-EINVAL;
    return e;
}
static int file_state(struct cp_component_store *s,const struct component_file *r,int verify)
{
    char path[1024]; int e=full_path(s,r->path,path,0);
    if (e) return e==-ENOENT ? 0 : e;
    struct stat st;
    if (component_stat(path,&st)) return errno==ENOENT ? 0 : -errno;
    if (!S_ISREG(st.st_mode)) return -EINVAL;
    if (verify) {
        char hash[65]; uint64_t bytes=0; e=digest(path,hash,&bytes);
        if (e) return e;
        if (bytes!=r->size || strcmp(hash,r->hash)) return -EBUSY;
    }
    return 1;
}
/* A retry must still run after file publication succeeded but its verification
 * update failed. Keep actual presence and verification disagreement separate. */
static int verification_state(struct cp_component_store *s,unsigned char state[2080],unsigned *pending)
{
    char path[1024]; int e=full_path(s,"/System/SFC.CMP",path,0);
    if (e==-ENOENT) return 0;
    if (e) return e;
    int loaded=component_state_read(s->root,state,pending);
    /* No verification file yet: the original baseline applies. */
    if (loaded<=0) return loaded;
    char hash[65],expected[65]; uint64_t bytes=0;
    if (!e) e=full_path(s,CP_COMPONENT_CATALOG,path,0);
    if (!e) e=digest(path,hash,&bytes);
    if (!e) { sha256_hex(state,expected); if (strcmp(hash,expected)) e=-EILSEQ; }
    return e;
}
/* Callback completion is a separate, caller-owned transaction. Its intent
 * precedes the SYSTEM job and remains until every shortcut/icon callback has
 * succeeded, even when file presence already agrees with SFC.CMP. */
struct component_retry { unsigned char catalogue[32],action[CP_COMPONENT_MAX],checksum[32]; };
static int retry_path(struct cp_component_store *s,char path[1024])
{ return full_path(s,s->retry_path ? s->retry_path : "/Windows/Start Menu/Programs/SETUP.PND",path,0); }
static int retry_read(struct cp_component_store *s,struct component_retry *r)
{
    char path[1024],hex[65],expected[65]; uint64_t bytes;
    memset(r,0,sizeof(*r)); int e=retry_path(s,path); if (e) return e==-ENOENT ? 0 : e;
    struct stat st;
    if (component_stat(path,&st)) return errno==ENOENT ? 0 : -errno;
    if (!S_ISREG(st.st_mode)) return -EINVAL;
    FILE *f=fopen(path,"rb"); if (!f) return -errno;
    size_t got=fread(r,1,sizeof(*r),f); int extra=fgetc(f);
    e=ferror(f) ? -EIO : got!=sizeof(*r) || extra!=EOF ? -EILSEQ : 0;
    if (fclose(f) && !e) e=-errno;
    unsigned char hash[32]; sha256(r,offsetof(struct component_retry,checksum),hash);
    if (!e && memcmp(hash,r->checksum,32)) e=-EILSEQ;
    for (unsigned i=0;!e && i<CP_COMPONENT_MAX;i++) if (r->action[i]>2) e=-EILSEQ;
    if (!e) e=full_path(s,CP_COMPONENT_CATALOG,path,0);
    if (!e) e=digest(path,hex,&bytes);
    if (!e) { sha256_hex(r->catalogue,expected); if (strcmp(hex,expected)) e=-EILSEQ; }
    return e;
}
static int retry_write(struct cp_component_store *s,struct component_retry *r)
{
    char path[1024],temp[1040],hex[65]; uint64_t bytes;
    int e=full_path(s,CP_COMPONENT_CATALOG,path,0);
    if (!e) e=digest(path,hex,&bytes);
    if (!e) for (unsigned i=0;i<32;i++) {
        unsigned a=(unsigned char)hex[2*i],b=(unsigned char)hex[2*i+1];
        r->catalogue[i]=(unsigned char)(((a<='9' ? a-'0' : a-'a'+10)<<4)|(b<='9' ? b-'0' : b-'a'+10));
    }
    sha256(r,offsetof(struct component_retry,checksum),r->checksum);
    if (!e) e=retry_path(s,path);
    if (e) return e;
    snprintf(temp,sizeof(temp),"%s.new",path);
    struct stat st;
    if (!component_stat(temp,&st)) { if (!S_ISREG(st.st_mode)) return -EINVAL; }
    else if (errno!=ENOENT) return -errno;
    int fd=open(temp,O_WRONLY|O_CREAT|O_TRUNC,0600); if (fd<0) return -errno;
    size_t at=0;
    while (!e && at<sizeof(*r)) {
        ssize_t n=write(fd,(const char *)r+at,sizeof(*r)-at);
        if (n<0 && errno==EINTR) continue;
        if (n<=0) e=n<0 ? -errno : -EIO; else at+=(size_t)n;
    }
    if (!e && fsync(fd)) e=-errno;
    if (close(fd) && !e) e=-errno;
    if (!e && rename(temp,path)) e=-errno;
    if (!e) {
        fd=open(path,O_RDONLY);
        if (fd<0) e=-errno;
        else { if (fsync(fd)) e=-errno; if (close(fd) && !e) e=-errno; }
    }
    /* Linux needs the containing directory barrier for rename durability;
     * native directory fsync commits the same FAT volume metadata. */
    if (!e) {
        char *slash=strrchr(path,'/');
        if (slash && slash!=path) {
            *slash=0; fd=open(path,O_RDONLY);
            if (fd<0) e=-errno;
            else { if (fsync(fd)) e=-errno; if (close(fd) && !e) e=-errno; }
        }
    }
    if (e) unlink(temp);
    return e;
}
/* fx-sshchk lead decision 1: the CiukiOS parts that are not programs (they
 * were the three protected rows of Install/Uninstall, fx-accuninst) are
 * listed on the CiukiOS Setup tab with the other system components, as
 * Windows 98 lists its own components on the Windows Setup tab (Resource Kit
 * ch. 25, "Add/Remove Programs": Install/Uninstall is for programs that
 * registered an uninstaller). The Setup CD's catalogue already has the
 * CiukiDOS kernel in its "dos" component (/system/dos/UNIFIED.IMG) and the
 * Windows service in "windows" (/System/Win32/), which Setup adds and
 * removes; a row below is listed only when no catalogue file lies in its
 * location, so on a CD-built image only the system fonts are a row of their
 * own. Such a row is required: always installed, its check box cannot be
 * cleared and cp_components_change refuses its removal. It appears when its
 * location exists; size and file count from that location. */
static const struct { const char *id,*title,*description,*location; } system_rows[]={
    {"system.ciukidos",N_("CiukiDOS kernel"),N_("The DOS kernel that runs CiukiDOS mode and DOS programs. Required by CiukiOS; it cannot be removed."),"/System/DOS/UNIFIED.IMG"},
    {"system.win32",N_("Windows service"),N_("The service that runs Windows programs. Required by CiukiOS; it cannot be removed."),"/System/Win32/w32srv"},
    {"system.fonts",N_("System fonts"),N_("The fonts CiukiOS and its programs use to display text. Required by CiukiOS; they cannot be removed."),"/System/fonts"},
};
#define SYSTEM_ROWS (sizeof(system_rows)/sizeof(*system_rows))
#define SYSTEM_WALK 4096u
static int system_size(const char *path,unsigned depth,unsigned *budget,uint64_t *bytes,unsigned *files)
{
    struct stat st;
    if (stat(path,&st)) return -errno;
    if (!S_ISDIR(st.st_mode)) { *bytes+=(uint64_t)st.st_size; (*files)++; return 0; }
    if (depth>8) return 0;
    DIR *d=opendir(path); if (!d) return -errno;
    struct dirent *ent; char *child=malloc(1024); int e=child ? 0 : -ENOMEM;
    while (!e && (ent=readdir(d))) {
        if (!strcmp(ent->d_name,".") || !strcmp(ent->d_name,"..")) continue;
        if (!(*budget)--) break;
        int n=snprintf(child,1024,"%s/%s",path,ent->d_name);
        if (n<0 || n>=1024) continue;
        int r=system_size(child,depth+1,budget,bytes,files);
        if (r && r!=-ENOENT && r!=-EACCES) e=r;
    }
    closedir(d); free(child);
    return e;
}
/* A catalogue file at or under `location` (case-insensitive, FAT). */
static int catalogue_owns(const struct catalogue *c,const char *location)
{
    size_t n=strlen(location);
    for (unsigned i=0;i<c->used;i++)
        if (!strncasecmp(c->files[i].path,location,n) && (!c->files[i].path[n] || c->files[i].path[n]=='/')) return 1;
    return 0;
}
static unsigned system_components(struct cp_component_store *s,const struct catalogue *c,struct cp_component *out,unsigned room)
{
    unsigned n=0; char full[1024];
    for (unsigned i=0;i<SYSTEM_ROWS && n<room;i++) {
        if (catalogue_owns(c,system_rows[i].location)) continue;
        int k=snprintf(full,sizeof(full),"%s%s",s->root ? s->root : "",system_rows[i].location);
        uint64_t bytes=0; unsigned files=0,budget=SYSTEM_WALK;
        if (k<0 || k>=(int)sizeof(full) || system_size(full,0,&budget,&bytes,&files)) continue;
        struct cp_component *r=&out[n++];
        memset(r,0,sizeof(*r));
        snprintf(r->id,sizeof(r->id),"%s",system_rows[i].id);
        snprintf(r->title,sizeof(r->title),"%s",_(system_rows[i].title));
        snprintf(r->description,sizeof(r->description),"%s",_(system_rows[i].description));
        r->bytes=bytes; r->files=r->present=files ? files : 1; r->required=1;
    }
    return n;
}
static int system_component(const char *id)
{
    for (unsigned i=0;i<SYSTEM_ROWS;i++) if (!strcmp(system_rows[i].id,id)) return 1;
    return 0;
}
int cp_components_list(struct cp_component_store *s,struct cp_component *out,unsigned cap)
{
    if (!s || !out) return -EINVAL;
    struct catalogue *c=calloc(1,sizeof(*c)); if (!c) return -ENOMEM;
    unsigned char state[2080]={0};
    unsigned pending=16384;
    int e=load(s,c);
    if (!e) e=verification_state(s,state,&pending);
    struct component_retry retry;
    if (!e) e=retry_read(s,&retry);
    if (!e && c->count>cap) e=-EOVERFLOW;
    for (unsigned i=0;!e && i<c->used;i++) if (!c->files[i].user) {
        int present=file_state(s,&c->files[i],0);
        if (present<0) e=present;
        else {
            struct cp_component *row=&c->rows[c->files[i].group];
            row->present+=(unsigned)present;
            int removed=!!(state[32+i/8]&(1u<<(i%8)));
            if (removed==present || pending==i) row->pending++;
        }
    }
    for (unsigned i=0;!e && i<c->count;i++) if (retry.action[i]) {
        c->rows[i].pending++;
        c->rows[i].retry_action=retry.action[i];
    }
    int result=e ? e : (int)c->count;
    if (!e) {
        memcpy(out,c->rows,c->count*sizeof(*out));
        unsigned room=cap<CP_COMPONENT_MAX ? cap : CP_COMPONENT_MAX;
        result+=(int)system_components(s,c,out+c->count,room>c->count ? room-c->count : 0);
    }
    free(c->files); free(c); return result;
}
static int source_path(struct cp_component_store *s,const struct component_file *f,char out[1024])
{
    if (!s->cd) return CP_COMPONENT_NO_CD;
    int n=snprintf(out,1024,"%s/COMPONEN/%s",s->cd,f->source);
    return n<0 || n>=1024 ? -ENAMETOOLONG : 0;
}
static int check_cd(struct cp_component_store *s)
{
    if (!s->cd) return CP_COMPONENT_NO_CD;
    char a[1024],b[1024],hash[65],other[65]; uint64_t bytes=0,count=0;
    int e=full_path(s,CP_COMPONENT_CATALOG,a,0);
    int n=snprintf(b,sizeof(b),"%s/COMPONEN/SETUP.LST",s->cd);
    if (n<0 || n>=(int)sizeof(b)) return -ENAMETOOLONG;
    if (!e) e=digest(a,hash,&bytes);
    if (!e) e=digest(b,other,&count);
    if (e==-ENOENT) return CP_COMPONENT_NO_CD;
    return e ? e : bytes!=count || strcmp(hash,other) ? CP_COMPONENT_WRONG_CD : 0;
}
static int copy_file(struct cp_component_store *s,const struct component_file *r)
{
    char source[1024],target[1024],temp[1040];
    int e=source_path(s,r,source); if (!e) e=full_path(s,r->path,target,1);
    if (e) return e;
    snprintf(temp,sizeof(temp),"%s.~cp-new",target);
    unsigned char *buffer=malloc(4096); if (!buffer) return -ENOMEM;
    int fd=open(temp,O_WRONLY|O_CREAT|O_EXCL,0666); if (fd<0) { free(buffer); return -errno; }
    FILE *in=fopen(source,"rb");
    if (!in) e=-errno;
    size_t n;
    while (!e && (n=fread(buffer,1,4096,in))) {
        size_t at=0;
        while (at<n) { ssize_t wrote=write(fd,buffer+at,n-at); if (wrote<=0) { e=wrote<0 ? -errno : -EIO; break; } at+=(size_t)wrote; }
    }
    if (in && ferror(in) && !e) e=-EIO;
    if (in && fclose(in) && !e) e=-errno;
    if (!e && fsync(fd)) e=-errno;
    if (close(fd) && !e) e=-errno;
    char hash[65]; uint64_t bytes=0;
    if (!e) e=digest(temp,hash,&bytes);
    if (!e && (bytes!=r->size || strcmp(hash,r->hash))) e=-EIO;
    if (!e && rename(temp,target)) e=-errno;
    /* Like cfg_write_at, flush the published name as well as its temporary
     * data, so FAT rename metadata belongs to this operation's barrier. */
    if (!e) {
        fd=open(target,O_RDONLY);
        if (fd<0) e=-errno;
        else { if (fsync(fd)) e=-errno; if (close(fd) && !e) e=-errno; }
    }
    if (e) unlink(temp);
    free(buffer); return e;
}
/* Resume completed file jobs without demanding the CD again merely to repair
 * menu links. Incomplete file jobs retain their intent for normal retry. */
static int retry_callbacks(struct cp_component_store *s,struct catalogue *c,unsigned group,int install)
{
    unsigned char state[2080]={0}; unsigned pending=16384;
    int e=verification_state(s,state,&pending); if (e) return e;
    for (unsigned i=0;i<c->used;i++) if (c->files[i].group==group && !c->files[i].user) {
        int present=file_state(s,&c->files[i],1);
        if (present<0) return present;
        if (present!=install || pending==i || !!(state[32+i/8]&(1u<<(i%8)))==install) return 0;
    }
    for (unsigned i=0;!e && i<c->used;i++) if (c->files[i].group==group && !c->files[i].user) {
        if (!s->admin(s->ctx)) return -EPERM;
        if (install && s->restored) e=s->restored(s->ctx,c->files[i].path);
        if (!install && s->cleanup) e=s->cleanup(s->ctx,c->files[i].path);
    }
    return e ? e : 1;
}
int cp_components_change(struct cp_component_store *s,const char *id,int install)
{
    if (!s || !id || (install!=0 && install!=1)) return -EINVAL;
    if (!s->admin || !s->admin(s->ctx)) return -EPERM;
    if (system_component(id)) return install ? 0 : -EPERM;   /* fx-sshchk decision 1: required */
    struct catalogue *c=calloc(1,sizeof(*c)); if (!c) return -ENOMEM;
    int e=load(s,c); unsigned group=0;
    while (!e && group<c->count && strcmp(c->rows[group].id,id)) group++;
    if (!e && group==c->count) e=-ENOENT;
    struct component_retry retry; int finished=0;
    if (!e) e=retry_read(s,&retry);
    for (unsigned i=0;!e && i<c->count;i++) if (retry.action[i]) {
        unsigned action=retry.action[i];
        int resumed=retry_callbacks(s,c,i,(int)action-1);
        if (resumed<0) e=resumed;
        else if (resumed) {
            retry.action[i]=0; e=retry_write(s,&retry);
            if (i==group && action==(unsigned)install+1) finished=1;
        }
    }
    if (e || finished) { free(c->files); free(c); return e; }
    if (!e && install) e=check_cd(s);
    /* Check every source and destination before making any change. Preserve
     * modified installed data; an administrator can resolve it explicitly. */
    for (unsigned i=0;!e && i<c->used;i++) if (c->files[i].group==group) {
        struct component_file *r=&c->files[i];
        if (r->user && !install) continue;          /* user data is never removed */
        int state=file_state(s,r,!r->user);         /* nor verified */
        if (state<0) { e=state; break; }
        if (r->user && state) continue;             /* installed only when absent */
        if (install) {
            char source[1024],hash[65]; uint64_t bytes=0;
            e=source_path(s,r,source); if (!e) e=digest(source,hash,&bytes);
            if (!e && (bytes!=r->size || strcmp(hash,r->hash))) e=-EIO;
        }
    }
    if (!e) { retry.action[group]=(unsigned char)(install+1); e=retry_write(s,&retry); }
    unsigned done=0;
    for (unsigned i=0;!e && i<c->used;i++) if (c->files[i].group==group) {
        struct component_file *r=&c->files[i];
        if (r->user && !install) continue;
        if (!s->admin(s->ctx)) { e=-EPERM; break; }
        int state=file_state(s,r,!r->user);
        if (r->user) {
            /* Absent user data gets the CD's default; an existing file is the
             * user's and stays. The SYSTEM job's own modified-file check
             * refuses (-EBUSY) a file created since this check. */
            if (state<0) e=state;
            else if (!state && s->service) {
                char source[1024]; e=source_path(s,r,source);
                if (!e) e=s->service(s->ctx,id,r->path,source,1);
            }
            else if (!state) e=copy_file(s,r);
            continue;
        }
        if (state<0) e=state;
        else if (s->service) {
            char source[1024]="";
            if (install) e=source_path(s,r,source);
            if (!e) e=s->service(s->ctx,id,r->path,source,install);
            if (!e && !install && s->cleanup) e=s->cleanup(s->ctx,r->path);
        }
        else if (install && !state) e=copy_file(s,r);
        else if (!install) {
            /* Run the existing uninstall cleanup even after an interrupted
             * earlier removal, so stale shortcuts can be retried. */
            if (s->cleanup) e=s->cleanup(s->ctx,r->path);
            char path[1024]; if (!e && state) e=full_path(s,r->path,path,0);
            if (!e && state && unlink(path)) e=-errno;
        }
        if (!e && install && s->restored) e=s->restored(s->ctx,r->path);
        if (!e && s->progress) s->progress(s->ctx,++done,c->rows[group].files);
    }
    if (!e) { retry.action[group]=0; e=retry_write(s,&retry); }
    free(c->files); free(c); return e;
}
