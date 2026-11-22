/* SPDX-License-Identifier: MIT */
#include "share.h"
#include "platform.h"
#include "../../sdk/private/machine_folders.h" /* fx-folderids */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
static unsigned upper(unsigned c) { return c>='a' && c<='z' ? c-32 : c; }
int ns_equal(const char *a,const char *b)
{ while (*a && upper((unsigned char)*a)==upper((unsigned char)*b)) { a++;b++; } return *a==*b; }
int ns_name_valid(const char *s,size_t max)
{
    size_t n=strlen(s);
    if (!n || n>max || s[0]==' ' || s[n-1]==' ' || s[n-1]=='.') return 0;
    for (size_t i=0;i<n;i++) if ((unsigned char)s[i]<33 || (unsigned char)s[i]>126 || strchr("\\/:*?\"<>|+,;=[]",s[i])) return 0;
    return strcmp(s,".") && strcmp(s,"..");
}
void ns_defaults(struct ns_config *c)
{ memset(c,0,sizeof(*c));c->magic=0x31534e43;c->version=2;c->generation=1;c->owner=(uint32_t)getuid();c->browse=1;strcpy(c->computer,"CIUKIOS");strcpy(c->workgroup,"WORKGROUP");strcpy(c->comment,"CiukiOS file and printer sharing"); } /* l10n-ignore: SMB/RAP protocol data or stored defaults */
int ns_share_find(const struct ns_config *c,const char *name)
{ for (int i=0;i<NS_SHARES;i++) if (c->shares[i].present && ns_equal(c->shares[i].name,name)) return i;return -1; }
static int terminated(const char *s,size_t n) { return memchr(s,0,n)!=NULL; }
int ns_config_valid(const struct ns_config *c)
{
    if (c->magic!=0x31534e43 || c->version!=2 || !c->generation || c->files>1 || c->printers>1 || c->browse>1 ||
        !terminated(c->computer,16) || !terminated(c->workgroup,16) || !terminated(c->comment,43) ||
        !ns_name_valid(c->computer,15) || !ns_name_valid(c->workgroup,15)) return 0;
    for (int i=0;i<NS_SHARES;i++) {
        const struct ns_share *s=&c->shares[i];if (!s->present) continue;
        if (s->present!=1 || s->type>NS_PRINTER || s->access>NS_PASSWORD || s->printer>=8 || s->read_set>1 || s->full_set>1 ||
            !terminated(s->name,13) || !terminated(s->path,NS_PATH) || !terminated(s->comment,43) ||
            !ns_name_valid(s->name,12) || ns_equal(s->name,"IPC$") || s->path[0]!='/' ||
            (s->access==NS_PASSWORD && !s->read_set && !s->full_set)) return 0;
        for (const char *p=s->path;*p;p++) if ((unsigned char)*p<32 || *p=='\\' || *p==':') return 0;
        for (int j=0;j<i;j++) if (c->shares[j].present && ns_equal(c->shares[j].name,s->name)) return 0;
    }
    return 1;
}
static int load_record(const char *path,struct ns_config *c,int *legacy)
{
    if (legacy) *legacy=0;ns_defaults(c);FILE *f=fopen(path,"rb");if (!f) return errno==ENOENT ? 0 : -1;
    struct ns_config *tmp=malloc(sizeof(*tmp));if (!tmp) { fclose(f);return -1; }
    size_t n=fread(tmp,1,sizeof(*tmp),f);int extra=fgetc(f),bad=ferror(f);fclose(f);
    int old=n==9788 && tmp->magic==0x31534e43 && tmp->version==1;
    if (old) {
        memmove((uint8_t *)tmp+24,(uint8_t *)tmp+12,9788-12);tmp->version=2;tmp->owner=(uint32_t)getuid();tmp->wins[0]=tmp->wins[1]=0;
    }
    if ((!old && n!=sizeof(*tmp)) || extra!=EOF || bad || !ns_config_valid(tmp)) { free(tmp);errno=EINVAL;return -1; }
    if (!old && ns_secrets(tmp,tmp,0)) { int e=errno;ns_wipe(tmp,sizeof(*tmp));free(tmp);errno=e;return -1; }
    *c=*tmp;ns_wipe(tmp,sizeof(*tmp));free(tmp);if (legacy) *legacy=old;return 0;
}
/* fx-netnbhd: the daemon reloads sharing.cfg every 2 s and the Sharing
 * window on every refresh. A v1 record whose migration fails (a standard
 * user cannot take the machine lock, the password list is not writable, a
 * busy writer) is retried only when the file changes (path, device, inode,
 * size, modification and change times) or after a doubling backoff from
 * NS_MIGRATE_RETRY_MS up to NS_MIGRATE_RETRY_MAX_MS, and logged once per
 * file version. Until then the record is refused as before. */
#ifndef NS_MIGRATE_RETRY_MS
#define NS_MIGRATE_RETRY_MS 30000u
#endif
#define NS_MIGRATE_RETRY_MAX_MS 1800000u
struct ns_migration { char path[NS_PATH];dev_t dev;ino_t ino;off_t size;time_t mtime,ctime;uint64_t retry,backoff;int error,valid; };
static struct ns_migration migration;
static uint64_t migration_now(void)
{ struct timespec t={0};clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000+(unsigned long)t.tv_nsec/1000000; }
static int migration_same(const char *path,const struct stat *st)
{
    return migration.valid && !strcmp(migration.path,path) && migration.dev==st->st_dev && migration.ino==st->st_ino &&
           migration.size==st->st_size && migration.mtime==st->st_mtime && migration.ctime==st->st_ctime;
}
int ns_load(const char *path,struct ns_config *c)
{
    char spelled[NS_PATH];path=ciuki_settings_path(path,spelled,sizeof(spelled)); /* fx-folderids: this session's SETTINGS folder */
    int legacy=0;if (load_record(path,c,&legacy)) return -1;
    if (!legacy) return 0;
    /* The pre-integration v1 record is moved into the user's password list
     * before enabling sharing. A denied migration never serves its hashes. */
    struct stat st;int known=!stat(path,&st) && strlen(path)<sizeof(migration.path);
    uint64_t now=migration_now();
    if (known && migration_same(path,&st) && now<migration.retry) { ns_wipe(c,sizeof(*c));ns_defaults(c);errno=migration.error;return -1; }
    if (!ns_save(path,c)) { migration.valid=0;return 0; }
    int error=errno;ns_wipe(c,sizeof(*c));ns_defaults(c);
    if (known) {
        int same=migration_same(path,&st);
        if (!same) {
            fprintf(stderr,"[netshare] %s: v1 sharing settings not migrated (errno=%d); retried when the file changes or after a backoff\n",path,error);
            migration.backoff=NS_MIGRATE_RETRY_MS;
        } else if (migration.backoff<NS_MIGRATE_RETRY_MAX_MS) migration.backoff=migration.backoff*2>NS_MIGRATE_RETRY_MAX_MS ? NS_MIGRATE_RETRY_MAX_MS : migration.backoff*2;
        strcpy(migration.path,path);migration.dev=st.st_dev;migration.ino=st.st_ino;migration.size=st.st_size;
        migration.mtime=st.st_mtime;migration.ctime=st.st_ctime;migration.retry=now+migration.backoff;migration.error=error;migration.valid=1;
    }
    errno=error;return -1;
}
/* PID plus creation tick distinguishes a dead writer from PID reuse. */
#if defined(__CIUKIOS__) && !defined(__linux__)
#include <ciuki/proc.h>
#endif
static uint64_t writer_identity(pid_t pid)
{
#if defined(__CIUKIOS__) && !defined(__linux__)
    size_t bytes=sizeof(struct ciuki_proc_system)+256*sizeof(struct ciuki_proc_record);void *buffer=malloc(bytes);if (!buffer) return 0;
    int count=ciuki_proc_list(buffer,(uint32_t)bytes);uint64_t stamp=0;struct ciuki_proc_record *records=(void *)((uint8_t *)buffer+sizeof(struct ciuki_proc_system));
    for (int i=0;i<count;i++) if (records[i].pid==(uint32_t)pid) { stamp=records[i].start_tick+1;break; }free(buffer);return stamp;
#else
    char path[64],text[1024];snprintf(path,sizeof(path),"/proc/%ld/stat",(long)pid);FILE *f=fopen(path,"r");if (!f) return 0;
    char *line=fgets(text,sizeof(text),f);fclose(f);if (!line) return 0;char *p=strrchr(text,')');if (!p || p[1]!=' ') return 0;p+=2;
    for (unsigned field=3;field<22;field++) { p=strchr(p,' ');if (!p) return 0;while (*p==' ') p++; }
    char *end;unsigned long long stamp=strtoull(p,&end,10);return end==p ? 0 : (uint64_t)stamp+1;
#endif
}
static int lock_busy(const char *lock,const char *owner)
{
    FILE *f=fopen(owner,"r");long pid=0;unsigned long long stamp=0;
    if (f) { (void)fscanf(f,"%ld %llu",&pid,&stamp);fclose(f); }
    if (pid>0) {
        if (kill((pid_t)pid,0) && errno==ESRCH) return 0;
        uint64_t identity=writer_identity((pid_t)pid);return !stamp || !identity || stamp==identity;
    }
    struct stat st;return stat(lock,&st) || time(NULL)-st.st_mtime<30;
}
int ns_save(const char *path,struct ns_config *c)
{
    char spelled[NS_PATH];path=ciuki_settings_path(path,spelled,sizeof(spelled)); /* fx-folderids */
    if (!ns_config_valid(c)) { errno=EINVAL;return -1; }
    char lock[NS_PATH+24],temp[NS_PATH+24];
    if (strlen(path)>=NS_PATH) { errno=ENAMETOOLONG;return -1; }
    snprintf(lock,sizeof(lock),"%s.lock",path);snprintf(temp,sizeof(temp),"%s.tmp",path);
    if (mkdir(lock,0700)) {
        if (errno!=EEXIST) return -1;
        char owner[NS_PATH+32];snprintf(owner,sizeof(owner),"%s/owner",lock);
        if (lock_busy(lock,owner)) { errno=EBUSY;return -1; }
        /* Recheck before removal: a second recovering editor may already
         * have published a live writer. The generation/PWL binding still
         * rejects inconsistent publications rather than serving a share. */
        if (lock_busy(lock,owner)) { errno=EBUSY;return -1; }
        if (unlink(owner) && errno!=ENOENT) return -1;
        if (rmdir(lock) || mkdir(lock,0700)) return -1;
    }
    char owner[NS_PATH+32];snprintf(owner,sizeof(owner),"%s/owner",lock);
    FILE *lease=fopen(owner,"wx");
    if (!lease) { rmdir(lock);return -1; }
    int lease_error=fprintf(lease,"%ld %llu\n",(long)getpid(),(unsigned long long)writer_identity(getpid()))<0;
    if (fclose(lease)) lease_error=1;
    if (lease_error) { unlink(owner);rmdir(lock);errno=EIO;return -1; }
    struct ns_config *current=malloc(sizeof(*current));int e=0;if (!current) { unlink(owner);rmdir(lock);return -1; }
    if (load_record(path,current,NULL)) e=errno;
    else if (current->generation!=c->generation) e=EAGAIN;
    if (!e) {
        if (!++c->generation) c->generation=1;
        struct ns_config *disk=malloc(sizeof(*disk));
        if (!disk) e=ENOMEM;
        else if (ns_secrets(c,disk,1)) e=errno;
        int fd=e ? -1 : open(temp,O_WRONLY|O_CREAT|O_TRUNC,0600);
        if (fd<0 && !e) e=errno;
        if (fd>=0) {
            const uint8_t *p=(const void *)disk;size_t done=0;
            while (done<sizeof(*c)) { ssize_t n=write(fd,p+done,sizeof(*c)-done);if (n<=0) { if (n<0 && errno==EINTR) continue;e=n<0 ? errno : EIO;break; }done+=(size_t)n; }
            /* fx-sessionr2: write-behind, like Windows 98's lazily flushed
             * registry. The storage writer publishes the temporary file's
             * data before its directory entry and orders the rename
             * (docs/design/vfs-storage-contract.md "Publication groups", C2
             * ordering), so a crash leaves the old or the new record, never
             * a torn one; only the latest change may be lost. */
            if (close(fd) && !e) e=errno;
            if (!e && rename(temp,path)) e=errno;
            if (!e) ns_secrets_prune(c);
        }
        if (disk) { ns_wipe(disk,sizeof(*disk));free(disk); }
        if (e) { c->generation=current->generation;unlink(temp); }
    }
    ns_wipe(current,sizeof(*current));free(current);unlink(owner);rmdir(lock);if (e) { errno=e;return -1; }return 0;
}
/* Reject traversal, alternate streams and host symlinks. All existing path
 * components must be real directories. CiukiOS has no symlink creation API;
 * host fixtures also exercise this check on symlink-capable filesystems. */
static int secret_path(const char *path)
{
    char folded[NS_PATH];size_t n=strlen(path);if (n>=sizeof(folded)) return 1;
    for (size_t i=0;i<=n;i++) folded[i]=(char)upper((unsigned char)path[i]);
    const char *personal=strstr(folded,"/SETTINGS/SECURITY");
    return (!strncmp(folded,"/SYSTEM/SECURITY",16) && (!folded[16] || folded[16]=='/')) ||
           (!strncmp(folded,"/SYSTEM/REGISTRY",16) && (!folded[16] || folded[16]=='/')) ||
           (personal && (!personal[18] || personal[18]=='/'));
}
int ns_resolve(const struct ns_share *s,const char *wire,char out[NS_PATH],int wildcard)
{
    if (s->path[0]!='/' || strlen(s->path)>=NS_PATH) { errno=EACCES;return -1; }
    out[0]='/';out[1]=0;size_t used=1;const char *root=s->path+1;
    while (*root) {
        while (*root=='/') root++;if (!*root) break;const char *component=root;while (*root && *root!='/') root++;size_t n=(size_t)(root-component);
        if ((n==1 && component[0]=='.') || (n==2 && component[0]=='.' && component[1]=='.')) { errno=EACCES;return -1; }
        if (used>1) out[used++]='/';memcpy(out+used,component,n);used+=n;out[used]=0;
    }
    if (secret_path(out)) { errno=EACCES;return -1; }
    struct stat st;
    /* Validate the configured root component by component too. */
    for (size_t i=1;i<=used;i++) if (out[i]=='/' || !out[i]) {
        char saved=out[i];out[i]=0;int e=lstat(out,&st);out[i]=saved;
        if (e || !S_ISDIR(st.st_mode)) { errno=EACCES;return -1; }
    }
    while (*wire=='/' || *wire=='\\') wire++;
    while (*wire) {
        const char *p=wire;while (*wire && *wire!='/' && *wire!='\\') wire++;size_t n=(size_t)(wire-p);
        if (!n || (n==1 && *p=='.') || (n==2 && p[0]=='.' && p[1]=='.') || p[n-1]=='.' || p[n-1]==' ') { errno=EACCES;return -1; }
        for (size_t i=0;i<n;i++) if ((unsigned char)p[i]<32 || strchr(":\"<>|",p[i]) || (!wildcard && (p[i]=='*' || p[i]=='?'))) { errno=EACCES;return -1; }
        if (used+1+n>=NS_PATH) { errno=ENAMETOOLONG;return -1; }
        if (used>1) out[used++]='/';memcpy(out+used,p,n);used+=n;out[used]=0;
        if (secret_path(out)) { errno=EACCES;return -1; }
        int e=lstat(out,&st);
        if (!e && S_ISLNK(st.st_mode)) { errno=EACCES;return -1; }
        if (*wire && (e || !S_ISDIR(st.st_mode))) { errno=e ? errno : ENOTDIR;return -1; }
        if (e && errno!=ENOENT) return -1;
        if (*wire) wire++;
    }
    return 0;
}
