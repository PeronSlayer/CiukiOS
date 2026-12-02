/* SPDX-License-Identifier: MIT */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "internal.h"
#include "areatest_root.h"
#include "../../src/shared/native_locations.h"
#include "../../sdk/sysroot-overlay/include/ciuki/sizefmt.h"   /* CIUKI_USER_METRIC: the default paper */
#include "owner.h"
#include "details.h"
#include "provider.h"
#include "port.h"
#include "binding.h"
#include "drvtech.h"
#include "userqueue.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#if defined(__CIUKIOS__)
#include <ciuki/spawn.h>
#endif
#if defined(__i386__)
#include <ciuki/recovery.h>
#include <ciuki/entropy.h>
#endif
#include "l10n.h"

int cp_port_network(const char *s){return cp_port_is_network(s);}
int cp_port_valid(const char *s){return cp_port_syntax(s,s?strlen(s):0);}
static int boot_identity(char out[64])
{
    memset(out,0,64);
#if defined(__i386__)
    struct ciuki_recovery_status status;
    if(ciuki_recovery_status(&status) || !(status.flags&CIUKI_RECOVERY_VALID) || !status.boots)return -1;
    snprintf(out,64,"boot-%u",status.boots);return 0;
#else
    FILE *f=fopen("/proc/sys/kernel/random/boot_id","r");if(!f)return -1;
    int ok=fgets(out,64,f)!=NULL;fclose(f);out[strcspn(out,"\r\n")]=0;return ok?0:-1;
#endif
}
static void owner_record(struct cp_owner *owner)
{
    memset(owner,0,sizeof(*owner));owner->pid=(uint32_t)getpid();owner->magic=CP_OWNER_MAGIC;
    (void)boot_identity(owner->boot);
}

/* sec-user-05 (user-security-contract.md 8.2; sec-k05 open item): a profile
 * session queues its jobs in its own <profile>/Settings/Spool, serviced by
 * that session's worker (apps/printers/spool.c), so Standard users print
 * without write access to /WINDOWS. The printer configuration stays the
 * machine's CP_ROOT/printers: everyone reads it, administrators change it.
 * A profile-less bootstrap session keeps the machine queue. An explicit
 * root (host fixtures) holds both, as before. */
static const char *queue_root(void)
{
    static char own[160];
    const char *test=getenv("CIUKI_AREATEST_PRINT_ROOT");
    if(cp_areatest_root_valid(test))return test;
    return cp_user_queue(getenv("USERPROFILE"),own,sizeof(own)) ? own : CP_ROOT;   /* fx-layout L5: the committed root of either layout */
}
static const char *base(const char *r) { return r ? r : queue_root(); }
static const char *config_base(const char *r) {
    const char *test=getenv("CIUKI_AREATEST_PRINT_ROOT");
    return r ? r:cp_areatest_root_valid(test) ? test:CP_ROOT;
}
static int path(char *out, size_t n, const char *r, unsigned id, const char *leaf)
{
    int k = id ? snprintf(out,n,"%s/j%03u/%s",base(r),id,leaf) : snprintf(out,n,"%s/%s",base(r),leaf);
    if (k<0 || (size_t)k>=n) { errno=ENAMETOOLONG; return -1; } return 0;
}
static int config_path(char *out, size_t n, const char *r, const char *leaf)
{
    int k = snprintf(out,n,"%s/%s",config_base(r),leaf);
    if (k<0 || (size_t)k>=n) { errno=ENAMETOOLONG; return -1; } return 0;
}
/* The user's side of the printer configuration (continuation 19): the folder of the user's own queue. The terminal's explicit
 * machine root CP_ROOT still means "this session's user" for it, not a machine-wide connection list; any other explicit root
 * (host fixtures) holds both sides. */
static const char *user_dir(const char *r) { return r && strcmp(r,CP_ROOT) ? r : queue_root(); }
static int user_path(char *out, size_t n, const char *r, const char *leaf)
{
    int k = snprintf(out,n,"%s/%s",user_dir(r),leaf);
    if (k<0 || (size_t)k>=n) { errno=ENAMETOOLONG; return -1; } return 0;
}
static int valid_string(const char *s,size_t n) { return memchr(s,0,n)!=NULL; }
static int write_all(int fd,const void *v,size_t n)
{
    const unsigned char *p=v;
    while(n) { ssize_t k=write(fd,p,n); if(k<0 && errno==EINTR) continue; if(k<=0) { if(!k) errno=EIO; return -1; } p+=k;n-=(size_t)k; } return 0;
}
static int read_record(const char *p,void *v,size_t n)
{
    int fd=open(p,O_RDONLY); if(fd<0) return -1;
    size_t at=0; int ok=0;
    while(at<n) { ssize_t k=read(fd,(char *)v+at,n-at); if(k<0 && errno==EINTR) continue; if(k<=0) { ok=-1;break; } at+=(size_t)k; }
    if(close(fd)) ok=-1; if(ok) errno=EIO; return ok;
}
static int save_record(const char *p,const void *v,size_t n)
{
    char tmp[CP_PATH+96],backup[CP_PATH+96];
    int k=snprintf(tmp,sizeof(tmp),"%s.tmp",p);
    if(k<0 || (size_t)k>=sizeof(tmp)){errno=ENAMETOOLONG;return -1;}
    k=snprintf(backup,sizeof(backup),"%s.bak",p);
    if(k<0 || (size_t)k>=sizeof(backup)){errno=ENAMETOOLONG;return -1;}
    int fd=open(tmp,O_WRONLY|O_CREAT|O_TRUNC,0600);if(fd<0)return -1;
    int e=write_all(fd,v,n);if(!e && fsync(fd))e=-1;if(close(fd))e=-1;
    if(e){unlink(tmp);return -1;}
    /* Keep the last complete record across FAT's non-replacing rename. */
    unlink(backup);
    if(rename(p,backup) && errno!=ENOENT)return -1;
    if(rename(tmp,p))return -1;
    unlink(backup);return 0;
}
static int read_saved(const char *p,void *v,size_t n)
{
    if(!read_record(p,v,n))return 0;
    if(errno!=ENOENT)return -1;
    char backup[CP_PATH+96],tmp[CP_PATH+96];
    snprintf(backup,sizeof(backup),"%s.bak",p);
    /* A backup proves this is an interrupted replacement, not a producer
     * still publishing its first job. */
    if(read_record(backup,v,n))return -1;
    snprintf(tmp,sizeof(tmp),"%s.tmp",p);
    if(!read_record(tmp,v,n))return 0;
    return read_record(backup,v,n);
}
static int dead_owner(const char *,struct cp_owner *);
static int acquire_lock(const char *r,const char *name,int self_stale)
{
    char p[CP_PATH+64],owner[CP_PATH+96];
    if(!strcmp(name,"config.lock") ? config_path(p,sizeof(p),r,name) : !strcmp(name,"connections.lock") ? user_path(p,sizeof(p),r,name) : path(p,sizeof(p),r,0,name))return -1;
    snprintf(owner,sizeof(owner),"%s/owner",p);
    if(mkdir(p,0700)){
        uint32_t pid=0;
        if(errno!=EEXIST)return -1;
        /* The single worker's record naming this very process was left by an
         * earlier boot (PIDs restart at every boot; a power loss keeps it). */
        struct cp_owner record;struct stat st;
        int modern=!stat(owner,&st) && st.st_size==(off_t)sizeof(record);
        if(modern ? !dead_owner(owner,&record) :
           (read_record(owner,&pid,sizeof(pid)) || !pid ||
           ((!self_stale || pid!=(uint32_t)getpid()) && (!kill((pid_t)pid,0) || errno!=ESRCH)))){errno=EBUSY;return -1;}
        unlink(owner);if(rmdir(p) || mkdir(p,0700)){errno=EBUSY;return -1;}
    }
    struct cp_owner record;owner_record(&record);int fd=open(owner,O_WRONLY|O_CREAT|O_TRUNC,0600);
    if(fd<0){rmdir(p);return -1;}
    int e=write_all(fd,&record,sizeof(record));if(!e && fsync(fd))e=-1;if(close(fd))e=-1;
    if(e){unlink(owner);rmdir(p);}return e;
}
static void release_lock(const char *r,const char *name)
{
    int saved=errno;char p[CP_PATH+96];
    if(!(!strcmp(name,"config.lock") ? config_path(p,sizeof(p),r,name) : !strcmp(name,"connections.lock") ? user_path(p,sizeof(p),r,name) : path(p,sizeof(p),r,0,name))){size_t n=strlen(p);if(n+6<sizeof(p)){strcat(p,"/owner");unlink(p);p[n]=0;rmdir(p);}}
    errno=saved;
}
static int config_lock(const char *r){return acquire_lock(r,"config.lock",0);}
static void config_unlock(const char *r){release_lock(r,"config.lock");}
static int worker_held;  /* this process holds worker.lock: its record is not stale */
int cp_service_lock(const char *r){int e=acquire_lock(r,"worker.lock",!worker_held);if(!e)worker_held=1;return e;}
/* The doorbell (print.h). kill() reaches the worker in the desktop's process
 * group; a missing or dead owner is not the producer's failure. */
int cp_service_notify(const char *r)
{
    int saved=errno;char p[CP_PATH+64];uint32_t pid=0;
    int e=path(p,sizeof(p),r,0,CP_WORKER_OWNER) || read_record(p,&pid,sizeof(pid)) || !pid || kill((pid_t)pid,SIGCHLD) ? -1 : 0;
    errno=saved;return e;
}
void cp_service_unlock(const char *r){release_lock(r,"worker.lock");worker_held=0;}

/* Letter, or A4 where the Regional Settings are metric (Italian), as Windows' default paper follows the country. */
void cp_page_default(struct cp_page *p)
{ *p=CIUKI_USER_METRIC() ? (struct cp_page){595,842,0,36,36,36,36,1,0,0} : (struct cp_page){612,792,0,36,36,36,36,1,0,0}; }
int cp_page_valid(const struct cp_page *p)
{
    if(!p || p->width<144 || p->width>2448 || p->height<144 || p->height>2448 || p->landscape>1 || !p->copies || p->copies>99 || (p->last && p->last<p->first))return 0;
    uint32_t w=p->landscape?p->height:p->width,h=p->landscape?p->width:p->height;
    return p->left<w && p->right<w-p->left && p->top<h && p->bottom<h-p->top;
}

/* ---- fx-pointprint continuation 19: the machine list and the user's connections ----
 * The machine list is CP_ROOT/printers (config_path), the user's list <queue>/connections (path: the profile queue, or the
 * root a host fixture names, which holds both). Readers get the merge (cp_config_load); a writer touches the one side of
 * the slot it changes, so a Standard user's connections need no right on the machine folder. */
static void default_config_file(struct cp_config_file *c)
{
    memset(c,0,sizeof(*c));c->magic=CP_CONFIG_MAGIC;c->version=1;
    c->printers[0].present=CP_PRESENT|CP_PAPER_AUTO|CP_PAPER_KNOWN;strcpy(c->printers[0].name,"Generic / Text Only");strcpy(c->printers[0].port,"/Documents/print.prn");cp_page_default(&c->printers[0].page); /* l10n-ignore: stored spool/config data */
}
static int printers_valid(const struct cp_printer *p,unsigned n)
{
    for(unsigned i=0;i<n;i++)if(p[i].present &&
       (p[i].driver>CP_PCL || !valid_string(p[i].name,sizeof(p[i].name)) || !p[i].name[0] || !valid_string(p[i].port,CP_PATH) || !cp_page_valid(&p[i].page)))return 0;
    return 1;
}
static int any_present(const struct cp_printer *p,unsigned n){for(unsigned i=0;i<n;i++)if(p[i].present)return 1;return 0;}
static int machine_valid(const struct cp_config_file *c)
{
    return c->magic==CP_CONFIG_MAGIC && c->version==1 && c->default_printer<CP_MACHINE_PRINTERS &&
           (c->printers[c->default_printer].present || !any_present(c->printers,CP_MACHINE_PRINTERS)) && printers_valid(c->printers,CP_MACHINE_PRINTERS);
}
static int user_valid(const struct cp_config_file *u)
{
    return u->magic==CP_USER_MAGIC && u->version==1 && (u->default_printer==CP_NO_SLOT || u->default_printer<CP_PRINTERS) && printers_valid(u->printers,CP_USER_PRINTERS);
}
static int machine_read(const char *r,struct cp_config_file *m)
{
    char p[CP_PATH+64];if(config_path(p,sizeof(p),r,"printers"))return -1;
    if(read_saved(p,m,sizeof(*m))){if(errno==ENOENT){default_config_file(m);return 0;}return -1;}
    if(!machine_valid(m)){errno=EINVAL;return -1;}
    return 0;
}
/* *exists is 1 when the user has a connections record. */
static int user_read(const char *r,struct cp_config_file *u,int *exists)
{
    char p[CP_PATH+64];memset(u,0,sizeof(*u));u->magic=CP_USER_MAGIC;u->version=1;u->default_printer=CP_NO_SLOT;if(exists)*exists=0;
    if(user_path(p,sizeof(p),r,"connections"))return -1;
    struct cp_config_file *f=malloc(sizeof(*f));if(!f)return -1;
    if(read_saved(p,f,sizeof(*f))){int e=errno;free(f);if(e==ENOENT)return 0;errno=e;return -1;}
    int ok=user_valid(f);if(ok){memcpy(u,f,sizeof(*u));if(exists)*exists=1;}
    free(f);if(!ok){errno=EINVAL;return -1;}return 0;
}
static int side_lock(const char *r,int user);
static void side_unlock(const char *r,int user);
/* Save provenance with the owning side, preserving explicit dimensions from older writers. */
static int paper_save(const char *r,const struct cp_config_file *f,int user)
{
    char path[CP_PATH+64];
    if(user?user_path(path,sizeof(path),r,"connections"):config_path(path,sizeof(path),r,"printers"))return -1;
    if(!(user?user_valid(f):machine_valid(f))){errno=EINVAL;return -1;}
    struct cp_config_file *saved=malloc(sizeof(*saved));if(!saved)return -1;*saved=*f;
    struct cp_page automatic;cp_page_default(&automatic);
    for(unsigned i=0;i<CP_MACHINE_PRINTERS;i++)if(saved->printers[i].present){
        struct cp_printer *p=&saved->printers[i];p->present|=CP_PAPER_KNOWN;
        if(p->page.width!=automatic.width || p->page.height!=automatic.height)p->present&=~CP_PAPER_AUTO;
    }
    int e=save_record(path,saved,sizeof(*saved)),saved_errno=errno;free(saved);errno=saved_errno;return e;
}
static int machine_save(const char *r,const struct cp_config_file *m){return paper_save(r,m,0);}
static int user_save(const char *r,const struct cp_config_file *u){return paper_save(r,u,1);}
/* locked: 0 no lock, 1 this side, 2 the other side. Never acquire a second side's lock. */
static int paper_load(const char *r,struct cp_config_file *f,int user,int locked,int *exists)
{
    if(user?user_read(r,f,exists):machine_read(r,f))return -1;
    int migrate=0;
    for(unsigned i=0;i<CP_MACHINE_PRINTERS;i++)migrate|=cp_paper_migrate(&f->printers[i]);
    if(migrate && !locked){
        if(!side_lock(r,user)){
            /* Re-read under the lock so migration cannot overwrite a concurrent printer edit. */
            int e=paper_load(r,f,user,1,exists),saved=errno;side_unlock(r,user);errno=saved;return e;
        }
        if(errno!=EACCES && errno!=EPERM && errno!=EROFS)return -1;
    }
    struct cp_page automatic;cp_page_default(&automatic);
    for(unsigned i=0;i<CP_MACHINE_PRINTERS;i++)if(f->printers[i].present&CP_PAPER_AUTO){
        f->printers[i].page.width=automatic.width;f->printers[i].page.height=automatic.height;
    }
    if(!printers_valid(f->printers,CP_MACHINE_PRINTERS)){errno=EINVAL;return -1;}
    if(migrate && locked==1 && paper_save(r,f,user) && errno!=EACCES && errno!=EPERM && errno!=EROFS)return -1;
    return 0;
}
static int machine_load(const char *r,struct cp_config_file *m,int locked){return paper_load(r,m,0,locked,NULL);}
static int user_load(const char *r,struct cp_config_file *u,int *exists,int locked){return paper_load(r,u,1,locked,exists);}
int cp_config_load(const char *r,struct cp_config *c)
{
    struct cp_config_file *m=malloc(2*sizeof(*m));if(!m)return -1;struct cp_config_file *u=m+1;
    int e=machine_load(r,m,0) || user_load(r,u,NULL,0) ? -1 : 0;
    if(!e)cp_view_merge(c,m,u);
    int saved=errno;free(m);errno=saved;return e;
}
/* The machine side's write path. config.lock is held by the caller where one is needed. */
static int config_save_machine(const char *r,const struct cp_config *c)
{
    struct cp_config_file m;memset(&m,0,sizeof(m));m.magic=CP_CONFIG_MAGIC;m.version=1;
    memcpy(m.printers,c->printers,sizeof(m.printers));
    unsigned d=c->default_printer<CP_MACHINE_PRINTERS && m.printers[c->default_printer].present ? c->default_printer : CP_MACHINE_PRINTERS;
    for(unsigned i=0;d==CP_MACHINE_PRINTERS && i<CP_MACHINE_PRINTERS;i++)if(m.printers[i].present)d=i;
    m.default_printer=d==CP_MACHINE_PRINTERS?0:d;
    return machine_save(r,&m);
}
static int config_save_user(const char *r,const struct cp_config *c)
{
    struct cp_config_file u;memset(&u,0,sizeof(u));u.magic=CP_USER_MAGIC;u.version=1;
    memcpy(u.printers,c->printers+CP_MACHINE_PRINTERS,sizeof(u.printers));
    u.default_printer=cp_config_has_default(c)?c->default_printer:CP_NO_SLOT;
    return user_save(r,&u);
}
static int side_lock(const char *r,int user){return user?acquire_lock(r,"connections.lock",0):config_lock(r);}
static void side_unlock(const char *r,int user){if(user)release_lock(r,"connections.lock");else config_unlock(r);}
int cp_config_save(const char *r,const struct cp_config *c)
{
    if(!c || c->magic!=CP_CONFIG_MAGIC || c->version!=1 || c->default_printer>=CP_PRINTERS){errno=EINVAL;return -1;}
    if(!printers_valid(c->printers,CP_PRINTERS) || (cp_config_has_default(c)==0 && any_present(c->printers,CP_PRINTERS))){errno=EINVAL;return -1;}
    int e=side_lock(r,0);if(e)return -1;
    e=config_save_machine(r,c);side_unlock(r,0);
    if(!e){
        char p[CP_PATH+64];struct stat st;
        if(any_present(c->printers+CP_MACHINE_PRINTERS,CP_USER_PRINTERS) || (!user_path(p,sizeof(p),r,"connections") && !stat(p,&st))){
            if(side_lock(r,1))return -1;
            e=config_save_user(r,c);side_unlock(r,1);
        }
    }
    if(!e)cp_service_notify(r);return e;
}

/* fx-gap61 CD-3: the printer extension record (print.h): printers.ext for the machine slots, connections.ext for the user's. */
struct cp_ext_file { uint32_t magic, version; struct cp_ext_entry printers[CP_MACHINE_PRINTERS]; };
static int ext_side_path(char *p,size_t n,const char *r,int user){return user?user_path(p,n,r,"connections.ext"):config_path(p,n,r,"printers.ext");}
/* One side's record: 0 (defaults when absent), or -1 EINVAL when damaged (defaults in *out). */
static int ext_side_load(const char *r,int user,struct cp_ext_file *out)
{
    char p[CP_PATH+64];memset(out,0,sizeof(*out));out->magic=CP_EXT_MAGIC;out->version=1;
    if(ext_side_path(p,sizeof(p),r,user))return -1;
    struct cp_ext_file *file=malloc(sizeof(*file));if(!file)return -1;
    if(read_saved(p,file,sizeof(*file))){int e=errno;free(file);if(e==ENOENT)return 0;errno=e;return -1;}
    int ok=file->magic==CP_EXT_MAGIC && file->version==1;
    for(unsigned i=0;ok && i<CP_MACHINE_PRINTERS;i++)ok=valid_string(file->printers[i].name,sizeof(file->printers[i].name)) &&
        valid_string(file->printers[i].comment,sizeof(file->printers[i].comment)) && file->printers[i].source<CP_SOURCES;
    if(ok)memcpy(out,file,sizeof(*out));free(file);
    if(!ok){errno=EINVAL;return -1;}return 0;
}
int cp_ext_load(const char *r,struct cp_ext *x)
{
    memset(x,0,sizeof(*x));x->magic=CP_EXT_MAGIC;x->version=1;
    struct cp_ext_file f;int bad=0;
    for(int user=0;user<2;user++){
        if(ext_side_load(r,user,&f)){if(errno!=EINVAL)return -1;bad=1;}
        memcpy(x->printers+(user?CP_MACHINE_PRINTERS:0),f.printers,sizeof(f.printers));
    }
    if(bad){errno=EINVAL;return -1;}return 0;
}
const struct cp_ext_entry *cp_ext_for(const struct cp_ext *x,const struct cp_config *c,unsigned slot)
{
    if(!x || !c || slot>=CP_PRINTERS || !c->printers[slot].present || !x->printers[slot].name[0] ||
       strcmp(x->printers[slot].name,c->printers[slot].name))return NULL;
    return &x->printers[slot];
}
int cp_ext_set(const char *r,unsigned slot,const char *name,const char *comment,unsigned source)
{
    if(slot>=CP_PRINTERS || !name || !*name || strlen(name)>=64 || !comment || strlen(comment)>=CP_COMMENT || source>=CP_SOURCES){errno=EINVAL;return -1;}
    for(const char *c=comment;*c;c++)if((unsigned char)*c<32){errno=EINVAL;return -1;}
    int user=cp_slot_is_user(slot);
    char p[CP_PATH+64];if(ext_side_path(p,sizeof(p),r,user))return -1;
    if(side_lock(r,user))return -1;
    struct cp_ext_file *x=malloc(sizeof(*x));if(!x){side_unlock(r,user);return -1;}
    if(ext_side_load(r,user,x) && errno!=EINVAL){int e=errno;free(x);side_unlock(r,user);errno=e;return -1;}
    /* a damaged record is replaced: ext_side_load left the defaults in x */
    struct cp_ext_entry *e=&x->printers[slot%CP_MACHINE_PRINTERS];memset(e,0,sizeof(*e));
    snprintf(e->name,sizeof(e->name),"%s",name);snprintf(e->comment,sizeof(e->comment),"%s",comment);e->source=source;
    int rc=save_record(p,x,sizeof(*x));free(x);side_unlock(r,user);return rc;
}

int cp_init(const char *r)
{
    /* sec-user-05: a profile queue's Settings parent is created inside the profile. */
    char settings[CP_PATH];const char *q=base(r),*slash=strrchr(q,'/');
    if(!r && strcmp(q,CP_ROOT) && slash && (size_t)(slash-q)<sizeof(settings)){
        memcpy(settings,q,(size_t)(slash-q));settings[slash-q]=0;
        if(mkdir(settings,0700) && errno!=EEXIST) return -1;
    }
    if(mkdir(q,0700) && errno!=EEXIST) return -1;
    struct cp_config *c=malloc(sizeof(*c)); if(!c) return -1;
    int e=cp_config_load(r,c);char p[CP_PATH+64];struct stat st;
    /* The default configuration is published by whoever may write the
     * machine folder; a Standard session prints with it unpublished. */
    if(!e && !config_path(p,sizeof(p),r,"printers") && stat(p,&st)){
        e=cp_config_save(r,c);
        if(e && (errno==EACCES || errno==EPERM || errno==EROFS))e=0;
    }
    free(c);
    return e;
}
static int capture_load(const char *r,struct cp_capture *c);
static int slot_path(char *out,size_t n,const char *r,unsigned slot,const char *leaf){return cp_slot_is_user(slot)?user_path(out,n,r,leaf):config_path(out,n,r,leaf);}
static int slot_reset(const char *r,unsigned i);

/* ---- fx-pointprint continuation 18: the binding of a printer to an installed external driver, and printer removal ----
 * <config>/pointprint.bind (binding.h has the line format). The file is rewritten as a whole (save_record: temporary file,
 * backup, rename) under config.lock. */
/* The whole file (or its backup) into buf: 0, or -1 with ENOENT when there is none. */
static int bind_side_path(char *p,size_t n,const char *r,int user){return user?user_path(p,n,r,CP_BIND_FILE):config_path(p,n,r,CP_BIND_FILE);}
static int bind_read(const char *r,int user,char *buf,size_t cap,size_t *n)
{
    char p[CP_PATH+96];if(bind_side_path(p,sizeof(p),r,user))return -1;
    for(unsigned pass=0;pass<2;pass++){
        char q[CP_PATH+104];snprintf(q,sizeof(q),pass?"%s.bak":"%s",p);
        int fd=open(q,O_RDONLY);if(fd<0){if(errno==ENOENT)continue;return -1;}
        size_t at=0;int e=0;
        for(;;){ssize_t k=read(fd,buf+at,cap-at);if(k<0&&errno==EINTR)continue;if(k<0){e=-1;break;}if(!k)break;at+=(size_t)k;if(at==cap){e=1;break;}}
        if(close(fd))e=-1;
        if(e==1){errno=EFBIG;return -1;}if(e)return -1;
        *n=at;return 0;
    }
    errno=ENOENT;return -1;
}
/* All lines but those of `drop` (CP_PRINTERS: none), then the optional new line, back to the file. config.lock is held. */
static int bind_rewrite(const char *r,unsigned drop,const struct cp_bind_line *add)
{
    int user=cp_slot_is_user(add?add->slot:drop);
    char *buf=malloc(CP_BIND_BYTES+1),*out=malloc(CP_BIND_BYTES+CP_BIND_LINE);if(!buf || !out){free(buf);free(out);errno=ENOMEM;return -1;}
    size_t n=0;int e=0,overflow=0;
    if(bind_read(r,user,buf,CP_BIND_BYTES,&n)){if(errno==ENOENT || errno==EFBIG)n=0;else e=-1;}   /* an oversized file is replaced, it is never trusted */
    size_t o=0;
    if(!e){o=cp_bind_filter(buf,n,drop,add,out,CP_BIND_BYTES+CP_BIND_LINE,&overflow);if(overflow || o>CP_BIND_BYTES){errno=ENOSPC;e=-1;}}
    if(!e){
        char p[CP_PATH+96];
        if(bind_side_path(p,sizeof(p),r,user))e=-1;
        else if(!o){const char *suffix[]={"",".tmp",".bak"};for(unsigned k=0;k<3;k++){char q[CP_PATH+104];snprintf(q,sizeof(q),"%s%s",p,suffix[k]);if(unlink(q) && errno!=ENOENT)e=-1;}}
        else e=save_record(p,out,o);
    }
    free(buf);free(out);return e;
}
int cp_binding_set(const char *r,unsigned slot,const char *name,const uint8_t digest[32],const char *model)
{
    if(slot>=CP_PRINTERS || !digest || !cp_bind_text_ok(name,64,1) || !cp_bind_text_ok(model,128,1)){errno=EINVAL;return -1;}
    struct cp_bind_line b;memset(&b,0,sizeof(b));b.slot=slot;memcpy(b.digest,digest,32);strcpy(b.model,model);strcpy(b.name,name);
    int user=cp_slot_is_user(slot);
    if(side_lock(r,user))return -1;
    int e=bind_rewrite(r,slot,&b);side_unlock(r,user);return e;
}
int cp_binding_get(const char *r,unsigned slot,const char *name,struct cp_binding *out)
{
    if(slot>=CP_PRINTERS || !name || !out){errno=EINVAL;return -1;}
    char *buf=malloc(CP_BIND_BYTES+1);if(!buf){errno=ENOMEM;return -1;}
    size_t n=0;int e=0;
    if(bind_read(r,cp_slot_is_user(slot),buf,CP_BIND_BYTES,&n))e=-1;
    else{
        /* A damaged line is not skipped: the printer's binding is unknown, so the print path refuses it (print.h). */
        int k=cp_bind_lookup(buf,n,slot,name,out);
        if(k<0){errno=EILSEQ;e=-1;}else if(k>0){errno=ENOENT;e=-1;}
    }
    int saved=errno;free(buf);errno=saved;return e;
}
int cp_binding_clear(const char *r,unsigned slot)
{
    if(slot>=CP_PRINTERS){errno=EINVAL;return -1;}
    int user=cp_slot_is_user(slot);
    if(side_lock(r,user))return -1;
    int e=bind_rewrite(r,slot,NULL);side_unlock(r,user);return e;
}
/* The per-slot state a printer leaves behind: its DOS capture, its offline flag and its binding. config.lock is held. */
static int slot_reset(const char *r,unsigned i)
{
    struct cp_capture c;int e=0;
    if(!capture_load(r,&c)){
        int dirty=0;for(unsigned port=0;port<3;port++)if(c.printer[port]==i){c.printer[port]=CP_PRINTERS;dirty=1;}
        char p[CP_PATH+64];if(dirty && (path(p,sizeof(p),r,0,"capture") || save_record(p,&c,sizeof(c))))e=-1;
    }else if(errno!=EINVAL && errno!=ENOENT)e=-1;
    const char *suffix[]={"",".tmp",".bak"};
    for(unsigned k=0;k<3;k++){
        char leaf[48],p[CP_PATH+96];snprintf(leaf,sizeof(leaf),"offline%u%s",i,suffix[k]);
        if(slot_path(p,sizeof(p),r,i,leaf) || (unlink(p) && errno!=ENOENT))e=-1;
    }
    if(bind_rewrite(r,i,NULL))e=-1;
    /* fx-pointprint c30: the printer's default DEVMODE goes with it; c32: and its drivers' PrinterDriverData. */
    for(unsigned k=0;k<3;k++){
        char leaf[48],p[CP_PATH+96];snprintf(leaf,sizeof(leaf),"devmode%u%s",i,suffix[k]);
        if(slot_path(p,sizeof(p),r,i,leaf) || (unlink(p) && errno!=ENOENT))e=-1;
        snprintf(leaf,sizeof(leaf),"prndata%u%s",i,suffix[k]);
        if(slot_path(p,sizeof(p),r,i,leaf) || (unlink(p) && errno!=ENOENT))e=-1;
    }
    return e;
}
int (*cp_bound_driver_host)(const char *,unsigned,const struct cp_binding *);
/* The print path's check before it renders for `printer` (named `name` in the configuration): 0 when the printer has no
 * external driver or a host renders for it, otherwise -1 with ENOTSUP (no host) or the host's error; a damaged binding
 * file refuses too (EILSEQ). RAW submissions do not call it. */
int cp_bound_check(const char *r,unsigned printer,const char *name)
{
    struct cp_binding b;
    if(cp_binding_get(r,printer,name,&b)){return errno==ENOENT ? 0 : -1;}
    if(!cp_bound_driver_host){errno=ENOTSUP;return -1;}
    return cp_bound_driver_host(r,printer,&b);
}
/* ---- fx-pointprint c30: the printer's default DEVMODE (print.h cp_devmode_get) -------------------------------------------
 * A record is "CDM1", the DEVMODE's length (little-endian u32), the printer's name (64 bytes, NUL-padded), then the DEVMODE.
 * It is written with save_record (temporary file, backup, rename) under the lock of its side.
 * fx-pointprint c32: the drivers' PrinterDriverData (cp_prndata_get) are kept the same way: a record "CPD1" of the Win16
 * host's store (the W16PD1 format of sdk/win16/host/prndata.c), in prndata<slot> / the user's prndata-m<slot>. */
#define CP_DM_HEAD 72u
struct rec_kind{const char *magic,*leaf;size_t max;int (*valid)(const uint8_t *,size_t);};
static uint16_t dm16(const uint8_t *d,unsigned at){return (uint16_t)(d[at]|d[at+1]<<8);}
static int dm_valid(const uint8_t *d,size_t n)
{ return d && n>=68 && n<=CP_DEVMODE_MAX && (size_t)dm16(d,36)+dm16(d,38)==n && dm16(d,36)>=64; }
static int pd_valid(const uint8_t *d,size_t n){return d && n>=12 && n<=CP_PRNDATA_MAX && !memcmp(d,"W16PD1",6);}
static const struct rec_kind dm_kind={"CDM1","devmode",CP_DEVMODE_MAX,dm_valid},pd_kind={"CPD1","prndata",CP_PRNDATA_MAX,pd_valid};
static int rec_leaf(const struct rec_kind *k,char *leaf,size_t n,unsigned slot,int override)
{ return snprintf(leaf,n,override?"%s-m%u":"%s%u",k->leaf,slot)<(int)n ? 0 : -1; }
/* One side's record for (slot, name): 0, 1 none (or another printer's), -1 damaged/error. */
static int rec_read(const struct rec_kind *kind,const char *p,const char *name,uint8_t *out,size_t cap,size_t *bytes)
{
    uint8_t *buf=malloc(CP_DM_HEAD+kind->max+1);if(!buf)return -1;
    int r=1;
    for(unsigned pass=0;pass<2 && r==1;pass++){
        char q[CP_PATH+112];snprintf(q,sizeof(q),pass?"%s.bak":"%s",p);
        int fd=open(q,O_RDONLY);if(fd<0){if(errno!=ENOENT)r=-1;continue;}
        size_t at=0;int bad=0;
        for(;;){ssize_t k=read(fd,buf+at,CP_DM_HEAD+kind->max+1-at);if(k<0&&errno==EINTR)continue;if(k<0){bad=1;break;}if(!k)break;at+=(size_t)k;if(at>CP_DM_HEAD+kind->max){bad=1;break;}}
        close(fd);
        uint32_t n=at>=CP_DM_HEAD ? (uint32_t)buf[4]|(uint32_t)buf[5]<<8|(uint32_t)buf[6]<<16|(uint32_t)buf[7]<<24 : 0;
        if(bad || at<CP_DM_HEAD || memcmp(buf,kind->magic,4) || n!=at-CP_DM_HEAD || !memchr(buf+8,0,64) || !kind->valid(buf+CP_DM_HEAD,n)){errno=EILSEQ;r=-1;break;}
        if(strcmp((const char *)buf+8,name))break;                  /* another printer's: none for this one */
        if(n>cap){errno=ENOSPC;r=-1;break;}
        memcpy(out,buf+CP_DM_HEAD,n);*bytes=n;r=0;
    }
    free(buf);return r;
}
static int rec_get(const struct rec_kind *kind,const char *r,unsigned slot,const char *name,void *out,size_t cap,size_t *bytes)
{
    if(slot>=CP_PRINTERS || !name || !*name || strlen(name)>=64 || !out || !bytes){errno=EINVAL;return -1;}
    char leaf[24],p[CP_PATH+96];
    /* A user's own preferences for a machine printer come first (XP DevModePerUser), then the printer's default. */
    if(!cp_slot_is_user(slot)){
        if(rec_leaf(kind,leaf,sizeof(leaf),slot,1) || user_path(p,sizeof(p),r,leaf))return -1;
        int k=rec_read(kind,p,name,out,cap,bytes);if(k<=0)return k;
    }
    if(rec_leaf(kind,leaf,sizeof(leaf),slot,0) || slot_path(p,sizeof(p),r,slot,leaf))return -1;
    int k=rec_read(kind,p,name,out,cap,bytes);
    if(k>0){errno=ENOENT;return -1;}
    return k;
}
int cp_devmode_get(const char *r,unsigned slot,const char *name,void *out,size_t cap,size_t *bytes)
{ return rec_get(&dm_kind,r,slot,name,out,cap,bytes); }
int cp_prndata_get(const char *r,unsigned slot,const char *name,void *out,size_t cap,size_t *bytes)
{ return rec_get(&pd_kind,r,slot,name,out,cap,bytes); }
static int rec_write(const struct rec_kind *kind,const char *r,unsigned slot,int user,int override,const char *name,const uint8_t *d,size_t n)
{
    char leaf[24],p[CP_PATH+96];
    if(rec_leaf(kind,leaf,sizeof(leaf),slot,override) || (user ? user_path(p,sizeof(p),r,leaf) : config_path(p,sizeof(p),r,leaf)))return -1;
    uint8_t *rec=malloc(CP_DM_HEAD+n);if(!rec)return -1;
    memset(rec,0,CP_DM_HEAD);memcpy(rec,kind->magic,4);rec[4]=(uint8_t)n;rec[5]=(uint8_t)(n>>8);rec[6]=(uint8_t)(n>>16);rec[7]=(uint8_t)(n>>24);
    memcpy(rec+8,name,strlen(name));memcpy(rec+CP_DM_HEAD,d,n);
    int e;
    if(side_lock(r,user))e=-1;
    else{e=save_record(p,rec,CP_DM_HEAD+n);side_unlock(r,user);}
    int saved=errno;free(rec);errno=saved;return e;
}
static int rec_set(const struct rec_kind *kind,const char *r,unsigned slot,const char *name,const void *data,size_t n,int *per_user)
{
    if(slot>=CP_PRINTERS || !name || !*name || strlen(name)>=64 || !kind->valid(data,n)){errno=EINVAL;return -1;}
    int user=cp_slot_is_user(slot),local=0;
    if(!per_user)per_user=&local;
    *per_user=user;
    if(user)return rec_write(kind,r,slot,1,0,name,data,n);
    if(!rec_write(kind,r,slot,0,0,name,data,n)){
        /* The administrator's new default replaces his own earlier preferences for this printer. */
        char leaf[24],p[CP_PATH+96];
        if(!rec_leaf(kind,leaf,sizeof(leaf),slot,1) && !user_path(p,sizeof(p),r,leaf) && !side_lock(r,1)){
            const char *suffix[]={"",".tmp",".bak"};
            for(unsigned k=0;k<3;k++){char q[CP_PATH+104];snprintf(q,sizeof(q),"%s%s",p,suffix[k]);unlink(q);}
            side_unlock(r,1);
        }
        return 0;
    }
    if(errno!=EACCES && errno!=EPERM && errno!=EROFS)return -1;
    *per_user=1;
    return rec_write(kind,r,slot,1,1,name,data,n);
}
int cp_devmode_set(const char *r,unsigned slot,const char *name,const void *devmode,size_t n,int *per_user)
{ return rec_set(&dm_kind,r,slot,name,devmode,n,per_user); }
int cp_prndata_set(const char *r,unsigned slot,const char *name,const void *data,size_t n,int *per_user)
{ return rec_set(&pd_kind,r,slot,name,data,n,per_user); }
int cp_devmode_page(const void *devmode,size_t n,struct cp_page *page)
{
    const uint8_t *d=devmode;
    if(!page || !dm_valid(d,n))return 0;
    struct cp_page next=*page;
    uint32_t fields=(uint32_t)d[40]|(uint32_t)d[41]<<8|(uint32_t)d[42]<<16|(uint32_t)d[43]<<24;
    if(fields&1u){uint16_t o=dm16(d,44);if(o==1)next.landscape=0;else if(o==2)next.landscape=1;}
    if(fields&2u){
        uint16_t paper=dm16(d,46);
        if(paper==1){next.width=612;next.height=792;}            /* DMPAPER_LETTER */
        else if(paper==5){next.width=612;next.height=1008;}      /* DMPAPER_LEGAL */
        else if(paper==9){next.width=595;next.height=842;}       /* DMPAPER_A4 */
    }
    if((fields&12u)==12u && dm16(d,48) && dm16(d,50)){next.height=(uint32_t)dm16(d,48)*72u/254u;next.width=(uint32_t)dm16(d,50)*72u/254u;}
    if(!cp_page_valid(&next) || !memcmp(&next,page,sizeof(next)))return 0;
    *page=next;return 1;
}
/* Both stored sides of one operation, loaded under the lock of the side the operation writes. */
struct halves { struct cp_config_file m, u; int user_exists; };
static int halves_load(const char *r,struct halves *h,int user)
{
    if(machine_load(r,&h->m,user?2:1))return -1;
    return user_load(r,&h->u,&h->user_exists,user?1:2);
}
static struct cp_printer *half_printer(struct halves *h,unsigned slot){return cp_slot_is_user(slot)?&h->u.printers[slot-CP_MACHINE_PRINTERS]:&h->m.printers[slot];}
static int half_save(const char *r,struct halves *h,unsigned slot){return cp_slot_is_user(slot)?user_save(r,&h->u):machine_save(r,&h->m);}
static int half_name_taken(const struct halves *h,const char *name,unsigned except)
{
    for(unsigned k=0;k<CP_PRINTERS;k++){
        const struct cp_printer *p=cp_slot_is_user(k)?&h->u.printers[k-CP_MACHINE_PRINTERS]:&h->m.printers[k];
        if(k!=except && p->present && !strcmp(p->name,name))return 1;
    }
    return 0;
}
int cp_remove_printer(const char *r,unsigned i)
{
    if(i>=CP_PRINTERS){errno=EINVAL;return -1;}
    int user=cp_slot_is_user(i);
    if(side_lock(r,user))return -1;
    struct halves *h=malloc(sizeof(*h));if(!h){side_unlock(r,user);return -1;}
    int e=halves_load(r,h,user);
    if(!e && !half_printer(h,i)->present){errno=EINVAL;e=-1;}
    if(!e){
        /* A document of this slot still in the queue would print on whatever printer takes the slot next. */
        unsigned ids[CP_JOBS];int n=cp_job_ids(r,ids);
        if(n<0)e=-1;
        for(int k=0;!e && k<n;k++){struct cp_job j;if(!cp_job_read(r,ids[k],&j) && j.printer==i){errno=EBUSY;e=-1;}}
    }
    if(!e){
        memset(half_printer(h,i),0,sizeof(struct cp_printer));
        if(user){if(h->u.default_printer==i)h->u.default_printer=CP_NO_SLOT;}   /* the default falls back to the machine's, then the first printer */
        else if(h->m.default_printer==i){                                      /* the first remaining machine printer is the machine default; none: 0 */
            unsigned first=0;for(unsigned k=0;k<CP_MACHINE_PRINTERS;k++)if(h->m.printers[k].present){first=k;break;}
            h->m.default_printer=first;
        }
        e=half_save(r,h,i);                                    /* the commit: from here the printer is gone */
        if(!e)e=slot_reset(r,i);                               /* a failed cleanup is reported, the slot is reset again when it is reused */
    }
    free(h);side_unlock(r,user);if(!e)cp_service_notify(r);return e;
}
/* Adds a printer to one side: a machine (local) printer, or the user's connection. */
static int add_to_side(const char *r,const char *name,const char *port,unsigned driver,unsigned *index,int user)
{
    if(!name || !*name || strlen(name)>=64 || !cp_port_valid(port) || driver>CP_PCL) { errno=EINVAL;return -1; }
    if(side_lock(r,user))return -1;
    struct halves *h=malloc(sizeof(*h));if(!h){side_unlock(r,user);return -1;}
    int e=halves_load(r,h,user);unsigned i=user?CP_MACHINE_PRINTERS:0,end=user?CP_PRINTERS:CP_MACHINE_PRINTERS;
    if(!e && half_name_taken(h,name,CP_PRINTERS)){errno=EEXIST;e=-1;}
    if(!e) { for(;i<end && half_printer(h,i)->present;i++) {}if(i==end){errno=ENOSPC;e=-1;} }
    if(!e){
        /* A slot freed by cp_remove_printer carries nothing of its former printer into the new one (continuation 18). */
        e=slot_reset(r,i);
        if(!e){
            struct cp_printer *p=half_printer(h,i);memset(p,0,sizeof(*p));p->present=CP_PRESENT|CP_PAPER_AUTO|CP_PAPER_KNOWN;p->driver=driver;strcpy(p->name,name);strcpy(p->port,port);cp_page_default(&p->page);
            e=half_save(r,h,i);if(!e && index)*index=i;
        }
    }
    free(h);side_unlock(r,user);if(!e)cp_service_notify(r);return e;
}
int cp_add_printer(const char *r,const char *name,const char *port,unsigned driver,unsigned *index){return add_to_side(r,name,port,driver,index,0);}
int cp_add_connection(const char *r,const char *name,const char *port,unsigned driver,unsigned *index){return add_to_side(r,name,port,driver,index,1);}
/* The default printer is the user's own choice (Windows XP keeps it in HKCU), so a Standard user sets it without the machine folder. */
int cp_set_default(const char *r,unsigned i)
{
    if(side_lock(r,1))return -1;
    struct halves *h=malloc(sizeof(*h));if(!h){side_unlock(r,1);return -1;}
    int e=halves_load(r,h,1);
    if(!e && (i>=CP_PRINTERS || !half_printer(h,i)->present)){errno=EINVAL;e=-1;}
    if(!e){h->u.default_printer=i;e=user_save(r,&h->u);}
    free(h);side_unlock(r,1);if(!e)cp_service_notify(r);return e;
}
int cp_printer_pause(const char *r,unsigned i,int pause)
{
    int user=cp_slot_is_user(i);
    if(i>=CP_PRINTERS){errno=EINVAL;return -1;}
    if(side_lock(r,user))return -1;
    struct halves *h=malloc(sizeof(*h));if(!h){side_unlock(r,user);return -1;}int e=halves_load(r,h,user);
    if(!e && !half_printer(h,i)->present){errno=EINVAL;e=-1;}
    if(!e){half_printer(h,i)->paused=!!pause;e=half_save(r,h,i);}
    free(h);side_unlock(r,user);
    if(!e)cp_service_notify(r);return e;
}
int cp_printer_update(const char *r,unsigned i,const struct cp_printer *printer)
{
    if(!printer || !valid_string(printer->name,sizeof(printer->name)) || !printer->name[0] ||
       !valid_string(printer->port,sizeof(printer->port)) || !cp_port_valid(printer->port) ||
       printer->driver>CP_PCL || !cp_page_valid(&printer->page) || i>=CP_PRINTERS){errno=EINVAL;return -1;}
    int user=cp_slot_is_user(i);
    if(side_lock(r,user))return -1;
    struct halves *h=malloc(sizeof(*h));if(!h){side_unlock(r,user);return -1;}
    int e=halves_load(r,h,user);
    if(!e && !half_printer(h,i)->present){errno=EINVAL;e=-1;}
    if(!e && half_name_taken(h,printer->name,i)){errno=EEXIST;e=-1;}
    if(!e){
        struct cp_printer *p=half_printer(h,i);uint32_t paused=p->paused;
        int changed=printer->page.width!=p->page.width || printer->page.height!=p->page.height;
        *p=*printer;p->present=CP_PRESENT|CP_PAPER_KNOWN|(changed?0:printer->present&CP_PAPER_AUTO);
        p->paused=paused;e=half_save(r,h,i);
    }
    free(h);side_unlock(r,user);if(!e)cp_service_notify(r);return e;
}
int cp_printer_is_offline(const char *r,unsigned i)
{
    char leaf[32],p[CP_PATH+64];struct stat st;
    if(i>=CP_PRINTERS){errno=EINVAL;return -1;}
    snprintf(leaf,sizeof(leaf),"offline%u",i);
    if(slot_path(p,sizeof(p),r,i,leaf))return -1;
    if(!stat(p,&st))return 1;
    if(errno!=ENOENT)return -1;
    snprintf(leaf,sizeof(leaf),"offline%u.bak",i);
    if(slot_path(p,sizeof(p),r,i,leaf))return -1;
    if(!stat(p,&st))return 1;
    return errno==ENOENT?0:-1;
}
int cp_printer_offline(const char *r,unsigned i,int offline)
{
    struct cp_config *c=malloc(sizeof(*c));if(!c)return -1;
    int le=cp_config_load(r,c),bad=le || i>=CP_PRINTERS || !c->printers[i].present;int saved=errno;free(c);
    if(le){errno=saved;return -1;}
    if(bad){errno=EINVAL;return -1;}
    int user=cp_slot_is_user(i);
    char leaf[32],p[CP_PATH+64];snprintf(leaf,sizeof(leaf),"offline%u",i);
    if(slot_path(p,sizeof(p),r,i,leaf))return -1;
    if(side_lock(r,user))return -1;
    int e=0;
    if(offline){const char flag=1;e=save_record(p,&flag,1);}
    else{
        const char *suffix[]={"",".tmp",".bak"};
        for(unsigned k=0;k<3;k++){
            snprintf(leaf,sizeof(leaf),"offline%u%s",i,suffix[k]);
            if(slot_path(p,sizeof(p),r,i,leaf) || (unlink(p) && errno!=ENOENT))e=-1;
        }
    }
    side_unlock(r,user);if(!e)cp_service_notify(r);return e;
}
static int capture_load(const char *r,struct cp_capture *c)
{
    char p[CP_PATH+64];if(path(p,sizeof(p),r,0,"capture"))return -1;
    if(read_saved(p,c,sizeof(*c))){
        if(errno!=ENOENT)return -1;
        *c=(struct cp_capture){CP_CAPTURE_MAGIC,{CP_PRINTERS,CP_PRINTERS,CP_PRINTERS}};return 0;
    }
    if(c->magic==CP_CAPTURE_MAGIC_V1){
        /* The record of earlier versions: "no printer" was 8 (the then number of slots) and slots were machine slots. */
        for(unsigned i=0;i<3;i++)if(c->printer[i]>=8)c->printer[i]=CP_PRINTERS;
        c->magic=CP_CAPTURE_MAGIC;return 0;
    }
    if(c->magic!=CP_CAPTURE_MAGIC){errno=EINVAL;return -1;}
    for(unsigned i=0;i<3;i++)if(c->printer[i]>CP_PRINTERS)c->printer[i]=CP_PRINTERS;
    return 0;
}
int cp_capture_get(const char *r,unsigned port,unsigned *printer)
{
    struct cp_capture c;if(port>=3 || !printer){errno=EINVAL;return -1;}
    if(capture_load(r,&c))return -1;*printer=c.printer[port];return 0;
}
int cp_capture_target(const char *r,unsigned port,char target[CP_PATH])
{
    if(!target){errno=EINVAL;return -1;}
    unsigned index;if(cp_capture_get(r,port,&index))return -1;
    struct cp_config *c=malloc(sizeof(*c));if(!c)return -1;
    int e=cp_config_load(r,c);
    if(!e && (index>=CP_PRINTERS || !c->printers[index].present || !cp_port_network(c->printers[index].port))){errno=ENOENT;e=-1;}
    if(!e)strcpy(target,c->printers[index].port);
    free(c);return e;
}
int cp_capture_connect(const char *r,unsigned port,const char *target)
{
    if(port>=3 || !cp_port_network(target) || !cp_port_valid(target)){errno=EINVAL;return -1;}
    struct cp_config *c=malloc(sizeof(*c));if(!c)return -1;
    unsigned index=CP_PRINTERS;int e=cp_config_load(r,c);
    if(!e)for(unsigned i=0;i<CP_PRINTERS;i++)if(c->printers[i].present && !strcasecmp(c->printers[i].port,target)){index=i;break;}
    free(c);if(e)return e;
    if(index==CP_PRINTERS){
        /* Captured LPT bytes are RAW. No remote renderer is installed here. */
        char name[64];const char *tail=target+strlen(target);while(tail>target && tail[-1]!='\\' && tail[-1]!='/')tail--;
        if(strlen(tail)>=sizeof(name)){errno=ENAMETOOLONG;return -1;}strcpy(name,tail);
        /* NET USE creates a connection of this user (Windows XP), not a machine printer. */
        if(cp_add_connection(r,name,target,CP_TEXT,&index))return -1;
    }
    return cp_capture_set(r,port,index);
}
int cp_capture_set(const char *r,unsigned port,unsigned printer)
{
    if(port>=3 || printer>CP_PRINTERS){errno=EINVAL;return -1;}
    if(printer<CP_PRINTERS){
        struct cp_config *config=malloc(sizeof(*config));if(!config)return -1;
        int e=cp_config_load(r,config);if(!e && !config->printers[printer].present){errno=EINVAL;e=-1;}
        free(config);if(e)return -1;
    }
    if(cp_init(r))return -1;
    struct cp_capture c;char p[CP_PATH+64];
    if(capture_load(r,&c)){
        if(errno!=EINVAL)return -1;
        c=(struct cp_capture){CP_CAPTURE_MAGIC,{CP_PRINTERS,CP_PRINTERS,CP_PRINTERS}}; /* replace a damaged record */
    }
    if(path(p,sizeof(p),r,0,"capture"))return -1;
    c.printer[port]=printer;return save_record(p,&c,sizeof(c));
}
int cp_job_read(const char *r,unsigned id,struct cp_job *j)
{
    char p[CP_PATH+64];if(id<1 || id>CP_JOBS){errno=EINVAL;return -1;}if(path(p,sizeof(p),r,id,"job"))return -1;
    if(read_saved(p,j,sizeof(*j)))return -1;
    if(j->magic!=CP_JOB_MAGIC || j->version!=1 || j->id!=id || j->printer>=CP_PRINTERS || j->state>CP_ERROR || j->bytes>CP_MAX_BYTES || j->offset>j->bytes || !cp_page_valid(&j->page) || j->completed>=j->page.copies || !valid_string(j->title,CP_TITLE) || !valid_string(j->target,CP_PATH)) { errno=EINVAL;return -1; }
    char title[CP_TITLE];if(!path(p,sizeof(p),r,id,"title") && !read_saved(p,title,sizeof(title)) && valid_string(title,sizeof(title)))memcpy(j->title,title,sizeof(title));
    return 0;
}
int cp_job_comment(const char *r,unsigned id,const char *title)
{
    struct cp_job j;char p[CP_PATH+64],copy[CP_TITLE]={0};
    if(!title || strlen(title)>=sizeof(copy)){errno=EINVAL;return -1;}
    if(cp_job_read(r,id,&j) || path(p,sizeof(p),r,id,"title"))return -1;
    strcpy(copy,title);return save_record(p,copy,sizeof(copy));
}
int cp_job_details(const char *r,unsigned id,struct cp_details *details)
{
    char p[CP_PATH+64];if(!details || !id || id>CP_JOBS){errno=EINVAL;return -1;}
    if(path(p,sizeof(p),r,id,"details") || read_saved(p,details,sizeof(*details)))return -1;
    if(details->magic!=CP_DETAILS_MAGIC || !valid_string(details->user,sizeof(details->user)) ||
       !valid_string(details->machine,sizeof(details->machine))){errno=EINVAL;return -1;}
    return 0;
}
/* One directory read names the reserved slots. Probing all 128 slots for
 * job and job.bak cost the background worker 256 failed path walks through
 * /WINDOWS on every idle pass (QEMU, image 56e58374: printspool was the top
 * CPU user, median 38 %, and held C: for 81 ms per lookup). POSIX readdir;
 * FAT may return the short name in either case. */
static int scan_slots(const char *r,unsigned ids[CP_JOBS],unsigned char *renders)
{
    DIR *d=opendir(base(r));if(!d)return -1;
    unsigned char seen[CP_JOBS+1]={0};struct dirent *e;
    while((e=readdir(d))){
        const char *s=e->d_name;unsigned id=0,i=1;
        if(strlen(s)!=4 || (s[0]!='j' && s[0]!='J' && (!renders || (s[0]!='r' && s[0]!='R'))))continue;
        for(;i<4 && s[i]>='0' && s[i]<='9';i++)id=id*10+(unsigned)(s[i]-'0');
        if(i==4){if((s[0]=='j' || s[0]=='J') && id>=1 && id<=CP_JOBS)seen[id]=1;else if(renders && (s[0]=='r' || s[0]=='R') && id<CP_JOBS)renders[id]=s[0];}
    }
    closedir(d);
    unsigned n=0;for(unsigned id=1;id<=CP_JOBS;id++)if(seen[id])ids[n++]=id;
    return (int)n;
}
int cp_job_ids(const char *r,unsigned ids[CP_JOBS]){return scan_slots(r,ids,NULL);}
int cp_job_control(const char *r,unsigned id,enum cp_control ctl)
{
    struct cp_job j;char p[CP_PATH+64];if(ctl<CP_PAUSE || ctl>CP_RESTART){errno=EINVAL;return -1;}if(cp_job_read(r,id,&j) || path(p,sizeof(p),r,id,"ctl"))return -1;
    char c=ctl==CP_PAUSE?'p':ctl==CP_RESUME?'r':ctl==CP_RESTART?'s':'c';if(save_record(p,&c,1))return -1;cp_service_notify(r);return 0;
}
int cp_purge(const char *r,unsigned printer)
{
    unsigned ids[CP_JOBS];int n=cp_job_ids(r,ids);if(n<0)return -1;
    int e=0;for(int i=0;i<n;i++){unsigned id=ids[i];struct cp_job j;if(!cp_job_read(r,id,&j) && j.printer==printer && cp_job_control(r,id,CP_CANCEL))e=-1;}return e;
}
static void release(const char *r,unsigned id)
{
    char p[CP_PATH+64];const char *names[]={"data","job","job.tmp","job.bak","ctl","ctl.tmp","ctl.bak","owner","owner.tmp","owner.bak","type","type.tmp","type.bak","render","render.tmp","network-key","network-key.tmp","network-key.bak","network-done","network-done.tmp","details","details.tmp","details.bak","title","title.tmp","title.bak"};
    for(unsigned i=0;i<sizeof(names)/sizeof(names[0]);i++){if(!path(p,sizeof(p),r,id,names[i]))unlink(p);}if(!path(p,sizeof(p),r,id,""))rmdir(p);
}
/* 1 dead, 0 live/unknown. A legacy four-byte PID remains supported; new
 * records include the boot epoch so a PID reused by another boot is safe. */
static int dead_owner(const char *file,struct cp_owner *owner)
{
    memset(owner,0,sizeof(*owner));struct stat st;
    if(stat(file,&st) || st.st_size<4 || read_record(file,&owner->pid,4))return 0;
    if(st.st_size==(off_t)sizeof(*owner) && !read_record(file,owner,sizeof(*owner)) &&
       owner->magic==CP_OWNER_MAGIC && valid_string(owner->boot,sizeof(owner->boot)) && owner->boot[0]){
        char boot[64];if(!boot_identity(boot) && strcmp(boot,owner->boot))return 1;
    }
    return owner->pid && owner->pid<=INT32_MAX && kill((pid_t)owner->pid,0)<0 && errno==ESRCH;
}
int cp_recover_queue(const char *r)
{
    /* Also clear a dead native/Win32 configuration writer's lease. Standard
     * users cannot create the machine lock; that permission failure must
     * not prevent recovery of their own spool directory. */
    /* fx-netshare-io: only an existing lease can be stale. Taking and
     * dropping a free lock wrote and fsynced its owner record at every 60 s
     * idle rescan; the rescan is a folder read (print.h). */
    char lease[CP_PATH+64];struct stat lease_stat;
    if(!config_path(lease,sizeof(lease),r,"config.lock") && !stat(lease,&lease_stat) && !config_lock(r))config_unlock(r);
    if(!user_path(lease,sizeof(lease),r,"connections.lock") && !stat(lease,&lease_stat) && !side_lock(r,1))side_unlock(r,1);   /* the user's own lease (continuation 19) */
    unsigned ids[CP_JOBS];unsigned char renders[CP_JOBS]={0};int count=scan_slots(r,ids,renders),recovered=0;
    if(count<0)return -1;
    for(int k=0;k<count;k++){
        unsigned id=ids[k];char p[CP_PATH+64],final[CP_PATH+64];struct cp_job j;
        if(!cp_job_read(r,id,&j))continue;
        struct cp_owner owner;
        if(path(p,sizeof(p),r,id,"owner"))continue;
        struct stat owner_stat;
        int legacy=stat(p,&owner_stat)<0 && errno==ENOENT;
        if(!legacy && !dead_owner(p,&owner))continue;
        if(legacy){
            /* Pre-epoch DOS reservations had no owner. Do not race the
             * mkdir/owner publication window of a current producer. */
            struct stat dir;char folder[CP_PATH+64];
            if(path(folder,sizeof(folder),r,id,"") || stat(folder,&dir) || time(NULL)-dir.st_mtime<60)continue;
            memset(&owner,0,sizeof(owner));owner.flags=CP_OWNER_DOS;owner.printer=CP_PRINTERS;
        }
        /* DOS holds data with DENY_WRITE while capture is active. This
         * also protects a legacy live VM whose host PID is not recorded. */
        if(!path(p,sizeof(p),r,id,"data")){
            int fd=open(p,O_WRONLY|O_NONBLOCK);
            if(fd<0 && errno!=ENOENT)continue;
            if(fd>=0)close(fd);
        }
        struct stat st;
        if(!path(p,sizeof(p),r,id,"job.tmp") && !stat(p,&st) && st.st_size==sizeof(j) && !read_record(p,&j,sizeof(j)) &&
           j.magic==CP_JOB_MAGIC && j.version==1 && j.id==id && j.printer<CP_PRINTERS &&
           j.state==CP_QUEUED && !j.offset && !j.completed && j.bytes<=CP_MAX_BYTES &&
           cp_page_valid(&j.page) && valid_string(j.title,CP_TITLE) && valid_string(j.target,CP_PATH) &&
           !path(final,sizeof(final),r,id,"data") && !stat(final,&st) && st.st_size==(off_t)j.bytes){
            if(path(final,sizeof(final),r,id,"job") || rename(p,final))return -1;
        }else if((owner.flags&CP_OWNER_DOS) && !path(p,sizeof(p),r,id,"data") &&
                 !stat(p,&st) && st.st_size>0 && st.st_size<=CP_MAX_BYTES){
            struct cp_config *config=malloc(sizeof(*config));if(!config)return -1;
            int e=cp_config_load(r,config);
            memset(&j,0,sizeof(j));j.magic=CP_JOB_MAGIC;j.version=1;j.id=id;j.bytes=(uint32_t)st.st_size;
            j.printer=owner.printer<CP_PRINTERS?owner.printer:!e?config->default_printer:0;
            /* A printer removed since the capture (or none installed) has no page to recover the job with. */
            if(!e && !config->printers[j.printer].present){free(config);release(r,id);recovered++;continue;}
            if(!e)j.page=config->printers[j.printer].page;
            free(config);if(e)return -1;
            snprintf(j.title,sizeof(j.title),"Recovered DOS print job"); /* l10n-ignore: stored spool/config data */
            if(path(p,sizeof(p),r,id,"job") || save_record(p,&j,sizeof(j)))return -1;
        }else release(r,id);
        recovered++;
    }
    /* Rendering reservations have no public job yet. Their owner is still
     * required: age alone must never delete an active producer's snapshot. */
    for(unsigned index=0;index<CP_JOBS;index++)if(renders[index]){
        char name[5];snprintf(name,sizeof(name),"%c%03u",renders[index],index);
        const char *s=name;
        char folder[CP_PATH+64],file[CP_PATH+96];struct cp_owner owner;
        int n=snprintf(folder,sizeof(folder),"%s/%s",base(r),s);
        if(n<0 || (size_t)n>=sizeof(folder))continue;
        snprintf(file,sizeof(file),"%s/owner",folder);
        if(!dead_owner(file,&owner))continue;
        unlink(file);snprintf(file,sizeof(file),"%s/data",folder);unlink(file);
        if(!rmdir(folder))recovered++;
    }
    return recovered;
}
/* Renderers only write a private temporary FILE; submission publishes it. */
static int submit(const char *r,unsigned printer,const char *title,FILE *source,const struct cp_page *page,const char *target,int emf)
{
    struct cp_config *c=malloc(sizeof(*c));if(!c)return -1;int e=cp_init(r);if(!e)e=cp_config_load(r,c);
    if(!e && printer==CP_PRINTERS){if(cp_config_has_default(c))printer=c->default_printer;else{errno=ENODEV;e=-1;}}   /* no printer is installed */
    if(!e && (printer>=CP_PRINTERS || !c->printers[printer].present || (page && !cp_page_valid(page)) || (target && (target[0]!='/' || strlen(target)>=CP_PATH)))){errno=EINVAL;e=-1;}
    struct cp_job j;memset(&j,0,sizeof(j));j.magic=CP_JOB_MAGIC;j.version=1;j.printer=printer;
    if(!e)j.page=page?*page:c->printers[printer].page;free(c);if(e)return -1;
    snprintf(j.title,sizeof(j.title),"%s",title?title:"Document");if(target)strcpy(j.target,target); /* l10n-ignore: stored spool/config data */
    char p[CP_PATH+64];unsigned id;
    for(id=1;id<=CP_JOBS;id++){if(path(p,sizeof(p),r,id,""))return -1;if(!mkdir(p,0700))break;if(errno!=EEXIST)return -1;}
    if(id>CP_JOBS){errno=ENOSPC;return -1;}j.id=id;
    struct cp_owner owner;owner_record(&owner);
    if(path(p,sizeof(p),r,id,"owner") || save_record(p,&owner,sizeof(owner))){release(r,id);return -1;}
    if(path(p,sizeof(p),r,id,"data")){release(r,id);return -1;}
    int fd=open(p,O_WRONLY|O_CREAT|O_TRUNC,0600);if(fd<0){release(r,id);return -1;}
    unsigned char buf[1024];size_t n;rewind(source);
    while((n=fread(buf,1,sizeof(buf),source))){if(n>CP_MAX_BYTES-j.bytes){errno=EFBIG;e=-1;break;}if(write_all(fd,buf,n)){e=-1;break;}j.bytes+=(uint32_t)n;}
    if(ferror(source))e=-1;if(!e && fsync(fd))e=-1;if(close(fd))e=-1;
    if(!e && emf){const char type='E';if(path(p,sizeof(p),r,id,"type") || save_record(p,&type,1))e=-1;}
    if(!e){
        struct cp_details details={.magic=CP_DETAILS_MAGIC};
        time_t now=time(NULL);struct tm utc;
        if(gmtime_r(&now,&utc)){
            uint16_t stamp[]={utc.tm_year+1900,utc.tm_mon+1,utc.tm_wday,utc.tm_mday,utc.tm_hour,utc.tm_min,utc.tm_sec,0};
            memcpy(details.submitted,stamp,sizeof(stamp));
        }
        const char *user=getenv("USERNAME"),*machine=getenv("COMPUTERNAME");
        snprintf(details.user,sizeof(details.user),"%s",user?user:"User"); /* l10n-ignore: stored spool/config data */
        snprintf(details.machine,sizeof(details.machine),"%s",machine?machine:"CiukiOS");
        if(path(p,sizeof(p),r,id,"details") || save_record(p,&details,sizeof(details)))e=-1;
    }
    if(!e && !path(p,sizeof(p),r,id,"job"))e=save_record(p,&j,sizeof(j));else e=-1;
    if(e){int saved=errno;release(r,id);errno=saved;return -1;}cp_service_notify(r);return (int)id;
}
int cp_submit_file(const char *r,unsigned printer,const char *title,const char *source,const struct cp_page *p,const char *target)
{FILE *f=fopen(source,"rb");if(!f)return -1;int id=submit(r,printer,title,f,p,target,0);fclose(f);return id;}
int cp_submit_raw(const char *r,unsigned printer,const char *title,const void *data,size_t n,const struct cp_page *p,const char *target)
{
    if((!data && n)|| n>CP_MAX_BYTES){errno=EINVAL;return -1;}char temp[CP_PATH+96];FILE *f=cp_tempfile(r,temp,sizeof(temp));if(!f)return -1;
    int id=-1;if(fwrite(data,1,n,f)==n)id=submit(r,printer,title,f,p,target,0);cp_tempclose(f,temp);return id;
}
/* The documents GDI renders (EMF) go through the printer's driver. fx-pointprint c28: the spooler renders a bound printer's EMF
 * with its installed driver (cp_bound_render, w16render.c), as Windows 98's spooler plays EMF through the printer driver, so an
 * EMF document for a readable binding is accepted (a producer-side host hook, when set, still decides); an unreadable binding
 * refuses (EILSEQ). Text and image documents keep cp_bound_check: their native renderers would bypass the driver. */
static int bound_guard(const char *r,unsigned printer,int *bound,unsigned *resolved,struct cp_page *page,struct cp_binding *binding,int hooked)
{
    struct cp_config *c=malloc(sizeof(*c));if(!c)return -1;
    int e=cp_config_load(r,c);*bound=0;
    if(!e && printer==CP_PRINTERS){if(cp_config_has_default(c))printer=c->default_printer;else{errno=ENODEV;e=-1;}}
    if(!e && (printer>=CP_PRINTERS || !c->printers[printer].present)){errno=EINVAL;e=-1;}
    if(!e){
        *resolved=printer;*page=c->printers[printer].page;
        if(cp_binding_get(r,printer,c->printers[printer].name,binding))e=errno==ENOENT ? 0 : -1;
        /* fx-pointprint c30 decision 3: a native document's producer (render.c) already asked the hook for this printer. */
        else{*bound=1;if(cp_bound_driver_host && !hooked)e=cp_bound_driver_host(r,printer,binding);}
    }
    int saved=errno;free(c);errno=saved;return e;
}
/* ---- fx-pointprint c30: the cached PostScript answer of an installed driver (drvtech.h) ----------------------------------
 * In the user's side (the folder of the user's queue), written by the render mode under the user side's lock; a busy lock
 * or a failed write only skips the cache. */
int cp_tech_get(const char *r,const struct cp_binding *b)
{
    char p[CP_PATH+96];if(!b || user_path(p,sizeof(p),r,CP_TECH_FILE))return -1;
    char *buf=malloc(CP_TECH_BYTES);if(!buf)return -1;
    int answer=-1,fd=open(p,O_RDONLY);
    if(fd>=0){
        size_t at=0;int bad=0;
        for(;;){ssize_t k=read(fd,buf+at,CP_TECH_BYTES-at);if(k<0&&errno==EINTR)continue;if(k<0){bad=1;break;}if(!k)break;at+=(size_t)k;if(at==CP_TECH_BYTES){bad=1;break;}}
        close(fd);
        if(!bad)answer=cp_tech_lookup(buf,at,b->digest,b->model);
    }
    free(buf);return answer;
}
int cp_tech_put(const char *r,const struct cp_binding *b,int postscript)
{
    char p[CP_PATH+96];if(!b || user_path(p,sizeof(p),r,CP_TECH_FILE))return -1;
    if(side_lock(r,1))return -1;
    char *buf=malloc(CP_TECH_BYTES),*out=malloc(CP_TECH_BYTES);int e=-1;
    if(buf && out){
        size_t at=0;int fd=open(p,O_RDONLY),bad=0;
        if(fd>=0){
            for(;;){ssize_t k=read(fd,buf+at,CP_TECH_BYTES-at);if(k<0&&errno==EINTR)continue;if(k<0){bad=1;break;}if(!k)break;at+=(size_t)k;if(at==CP_TECH_BYTES){bad=1;break;}}
            close(fd);
        }
        if(bad)at=0;   /* an oversized or unreadable cache starts again */
        size_t o=cp_tech_update(buf,at,b->digest,b->model,postscript,out);
        if(o)e=save_record(p,out,o);
        else errno=EINVAL;
    }else errno=ENOMEM;
    int saved=errno;free(buf);free(out);side_unlock(r,1);errno=saved;return e;
}
/* fx-pointprint c29: PostScript printers as Windows 98 prints to them: "output to PostScript printers spools as
 * PostScript-language raw printer data" (Resource Kit ch. 11), the driver rendering while the application prints. A
 * producer's EMF for a bound printer is first offered to the printer's driver in the application's own session: the
 * spooler program runs as a child of the producer in its render mode (printspool --render-postscript, apps/printers/
 * spool.c), which renders only when the driver is a PostScript driver (GETTECHNOLOGY); the producer waits for it, up to
 * the render bound plus a minute. 1: the RAW PostScript is at `out`; 0: not a PostScript driver, or no spooler program
 * on this system (the EMF is queued and the spooler plays it through the driver); -1: the driver failed (errno). */
const char *cp_spool_program="/System/printspool";
extern char **environ;
static int prerender_spawn_default(const char *path,char *const argv[])
{
#if defined(__CIUKIOS__)
    int pid=(int)ciuki_spawn_cwd(path,argv,environ,NULL,0,0,"/");
    return pid<0 ? -1 : pid;
#else
    (void)path;(void)argv;errno=ENOSYS;return -1;
#endif
}
int (*cp_prerender_spawn)(const char *path,char *const argv[])=prerender_spawn_default;
static int postscript_prerender(const char *r,unsigned printer,const struct cp_binding *b,const char *title,const char *input,const struct cp_page *page,char *out,size_t cap)
{
    if(!cp_prerender_spawn || snprintf(out,cap,"%s.ps",input)>=(int)cap)return 0;
    if(cp_tech_get(r,b)==0)return 0;   /* c30: this generation and model are known not to be PostScript: no host start */
    char number[12],width[12],height[12],landscape[4],safe[CP_TITLE];
    snprintf(number,sizeof(number),"%u",printer);snprintf(width,sizeof(width),"%u",(unsigned)page->width);
    snprintf(height,sizeof(height),"%u",(unsigned)page->height);snprintf(landscape,sizeof(landscape),"%u",(unsigned)page->landscape);
    snprintf(safe,sizeof(safe),"%s",title && title[0]?title:"Document"); /* l10n-ignore: stored spool data */
    char *argv[]={(char *)cp_spool_program,(char *)"--render-postscript",(char *)(r?r:"-"),number,(char *)input,out,safe,width,height,landscape,NULL};
    unlink(out);
    int pid=cp_prerender_spawn(cp_spool_program,argv);
    if(pid<0)return errno==ENOSYS || errno==ENOENT ? 0 : -1;
    struct timespec start;clock_gettime(CLOCK_MONOTONIC,&start);
    int status=0,done;
    while(!(done=waitpid(pid,&status,WNOHANG))){
        struct timespec now;clock_gettime(CLOCK_MONOTONIC,&now);
        if((uint64_t)(now.tv_sec-start.tv_sec)>=11u*60u){kill(pid,SIGKILL);(void)waitpid(pid,&status,0);unlink(out);errno=ETIMEDOUT;return -1;}
        struct timespec pause;memset(&pause,0,sizeof(pause));pause.tv_nsec=50*1000000L;nanosleep(&pause,NULL);
    }
    if(done>0 && WIFEXITED(status) && WEXITSTATUS(status)==3){unlink(out);return 0;}
    struct stat st;
    if(done<0 || !WIFEXITED(status) || WEXITSTATUS(status) || stat(out,&st) || !S_ISREG(st.st_mode)){unlink(out);errno=EIO;return -1;}
    return 1;
}
static int submit_emf(const char *r,unsigned printer,const char *title,const void *data,size_t n,const struct cp_page *p,const char *target,int hooked)
{
    if(!data || !n || n>CP_MAX_BYTES){errno=EINVAL;return -1;}
    int bound;unsigned resolved=0;struct cp_page page;struct cp_binding binding;
    if(bound_guard(r,printer,&bound,&resolved,&page,&binding,hooked))return -1;
    if(p)page=*p;
    char temp[CP_PATH+96];FILE *f=cp_tempfile(r,temp,sizeof(temp));if(!f)return -1;
    int id=-1;
    if(fwrite(data,1,n,f)==n && !fflush(f)){
        char raw[CP_PATH+104];int rendered=bound?postscript_prerender(r,resolved,&binding,title,temp,&page,raw,sizeof(raw)):0;
        if(rendered>0){id=cp_submit_file(r,printer,title,raw,p,target);int saved=errno;unlink(raw);errno=saved;}
        else if(!rendered)id=submit(r,printer,title,f,p,target,1);
    }
    int saved=errno;cp_tempclose(f,temp);errno=saved;return id;
}
int cp_submit_emf(const char *r,unsigned printer,const char *title,const void *data,size_t n,const struct cp_page *p,const char *target)
{ return submit_emf(r,printer,title,data,n,p,target,0); }
int cp_submit_emf_hooked(const char *r,unsigned printer,const char *title,const void *data,size_t n,const struct cp_page *p,const char *target)
{ return submit_emf(r,printer,title,data,n,p,target,1); }
const char *cp_state_name(unsigned s){static const char *const names[]={NC_("print state","Queued"),NC_("print state","Paused"),NC_("print state","Printing"),NC_("print state","Offline"),NC_("print state","Error")};return s<=CP_ERROR?C_("print state",names[s]):C_("print state","Invalid");}
int cp_service_step(const char *r){return cp_service_next(r,NULL);}
/* The canonical worker links emf.c and the toolkit player. Producers and
 * RAW-only host adapters need no decoder or bitmap/font dependencies. */
#pragma weak cp_emf_replay
/* fx-pointprint c28: the spooler links w16render.c; elsewhere a bound printer's EMF job has no renderer. */
__attribute__((weak)) int cp_bound_render(const char *r,unsigned printer,const struct cp_binding *b,const char *input,const char *output,
                                          const char *title,const char *port)
{ (void)r; (void)printer; (void)b; (void)input; (void)output; (void)title; (void)port; errno=ENOTSUP; return -1; }
/* fx-pointprint c29: without w16render.c a spooler has no driver host: its render mode fails (exit 1). */
__attribute__((weak)) int cp_render_postscript_command(int argc,char **argv){ (void)argc; (void)argv; return 1; }
__attribute__((weak)) int cp_bound_render_ex(const char *r,unsigned printer,const struct cp_binding *b,const char *input,const char *output,
                                             const char *title,const char *port,const struct cp_page *page,unsigned flags)
{ (void)r; (void)printer; (void)b; (void)input; (void)output; (void)title; (void)port; (void)page; (void)flags; errno=ENOTSUP; return -1; }
/* Network print targets go through the network-provider contract
 * (provider.h). Until a provider is linked, these weak defaults report the
 * network as unavailable (application ELFs may not carry undefined weak
 * symbols), the same outcome as the earlier missing-provider check. */
/* A linked provider defines cp_network_provider=1 together with the calls. */
__attribute__((weak)) const int cp_network_provider=0;
__attribute__((weak)) int cp_network_write(const struct cp_network_job *job, uint32_t offset, const void *data, size_t n)
{ (void)job; (void)offset; (void)data; (void)n; errno=ENETDOWN; return -1; }
__attribute__((weak)) int cp_network_finish(const struct cp_network_job *job)
{ (void)job; errno=ENETDOWN; return -1; }
__attribute__((weak)) int cp_network_cancel(const struct cp_network_job *job)
{ (void)job; errno=ENETDOWN; return -1; }
static int remote_job(const char *r,const char *target,const struct cp_job *j,struct cp_network_job *out)
{
    *out=(struct cp_network_job){.queue=base(r),.target=target,.id=j->id,.copy=j->completed,.bytes=j->bytes};
    char p[CP_PATH+64];if(path(p,sizeof(p),r,j->id,"network-key"))return -1;
    if(!read_saved(p,out->token,sizeof(out->token)))return 0;
    if(errno!=ENOENT)return -1;
#if defined(__i386__)
    if(getentropy(out->token,sizeof(out->token)))return -1;
#else
    if(read_record("/dev/urandom",out->token,sizeof(out->token)))return -1;
#endif
    return save_record(p,out->token,sizeof(out->token));
}
void (*cp_job_outcome)(const struct cp_job *,const char *,unsigned,int);
static void outcome(const struct cp_config *c,const struct cp_job *j,int ok)
{
    if(!cp_job_outcome)return;
    unsigned printer=j->printer<CP_PRINTERS?j->printer:0;
    cp_job_outcome(j,c->printers[printer].name,printer,ok);
}
/* Continuation 21: a pass over the queue that never waits for a network provider. `pending` counts jobs whose provider is still working on its own thread
 * (CP_NETWORK_PENDING): they are left as they are and their printer is held for the rest of the pass, so another job of the same printer does not open a
 * second connection to the same queue; a network printer whose job failed in this pass is held too, so a queue of documents for a dead server costs one
 * attempt per pass, not one per document (the Windows spooler's printer is one thread, one job at a time). Other printers keep printing. */
int cp_service_pass(const char *r,unsigned *offline,unsigned *pending)
{
    if(offline)*offline=0;
    if(pending)*pending=0;
    uint32_t held=0;
    unsigned ids[CP_JOBS];int count=cp_job_ids(r,ids);if(count<=0)return count;  /* idle: no slot reserved */
    struct cp_config *c=malloc(sizeof(*c));if(!c)return -1;if(cp_config_load(r,c)){free(c);return -1;}
    for(int k=0;k<count;k++){
        unsigned id=ids[k];struct cp_job j;char p[CP_PATH+64];if(cp_job_read(r,id,&j))continue;
        char ctl=0;int controlled=!path(p,sizeof(p),r,id,"ctl") && !read_saved(p,&ctl,1);
        if(!j.target[0] && (j.offset || j.completed) && (!controlled || ctl!='s')){
            /* An old checkpoint cannot identify a changed remote endpoint,
             * even for Cancel. Restart is the explicit way to abandon that
             * unknown delivery and start again from byte zero. */
            if(j.state!=CP_ERROR)outcome(c,&j,0);j.state=CP_ERROR;
            if(path(p,sizeof(p),r,id,"job") || save_record(p,&j,sizeof(j))){free(c);return -1;}
            continue;
        }
        if(controlled){
            if(ctl=='c'){
                const char *port=j.target[0]?j.target:c->printers[j.printer].port;
                if(cp_port_network(port) && cp_network_provider){
                    struct cp_network_job remote;
                    if(remote_job(r,port,&j,&remote) || (cp_network_cancel(&remote) && errno!=ENOENT)){if(offline)(*offline)++;continue;}
                }
                release(r,id);free(c);return 1;
            }if(ctl=='p')j.state=CP_PAUSED;if(ctl=='r')j.state=CP_QUEUED;
            if(ctl=='s'){
                const char *port=j.target[0]?j.target:c->printers[j.printer].port;
                if(j.target[0] && cp_port_network(port)){
                    struct cp_network_job remote;
                    if(!cp_network_provider || remote_job(r,port,&j,&remote) ||
                       (cp_network_cancel(&remote) && errno!=ENOENT)){if(offline)(*offline)++;continue;}
                }
                char key[CP_PATH+64];if(!path(key,sizeof(key),r,id,"network-key"))unlink(key);
                if(!path(key,sizeof(key),r,id,"network-done"))unlink(key);
                j.offset=j.completed=0;j.state=CP_QUEUED;
            }
            unlink(p);
            if(path(p,sizeof(p),r,id,"job") || save_record(p,&j,sizeof(j))){free(c);return -1;}
        }
        if(j.state==CP_PAUSED || j.state==CP_ERROR || c->printers[j.printer].paused || !c->printers[j.printer].present)continue;
        if(held&(1u<<j.printer))continue;     /* one job per printer at a time: its server is busy or did not answer in this pass */
        int deferred=cp_printer_is_offline(r,j.printer);
        if(deferred<0){free(c);return -1;}
        if(deferred){
            /* fx-netshare-io: j matches the saved record here (a control
             * request above saved it). A job already recorded offline is
             * not rewritten and fsynced at every CP_RETRY_MS retry. */
            if(j.state==CP_OFFLINE)continue;
            j.state=CP_OFFLINE;
            if(path(p,sizeof(p),r,id,"job") || save_record(p,&j,sizeof(j))){free(c);return -1;}
            continue;
        }
        /* Persist a delivery route before any bytes or remote reservation.
         * Configuration can change while this worker is writing: retries,
         * copies and control requests must still address the same endpoint.
         * This works for every producer and every profile queue, without
         * requiring permission to lock the machine configuration. */
        if(!j.target[0]){
            snprintf(j.target,sizeof(j.target),"%s",c->printers[j.printer].port);
            if(path(p,sizeof(p),r,id,"job") || save_record(p,&j,sizeof(j))){free(c);return -1;}
        }
        const char *target=j.target;
        struct cp_job stored;memcpy(&stored,&j,sizeof(stored));  /* j equals the saved record here */
        char kind=0;const char *source="data";
        if(path(p,sizeof(p),r,id,"type")){free(c);return -1;}
        int typed=read_record(p,&kind,1);
        if(typed && errno!=ENOENT){free(c);return -1;}
        if(!typed && kind!='E'){
            if(j.state!=CP_ERROR)outcome(c,&j,0);j.state=CP_ERROR;
            if(path(p,sizeof(p),r,id,"job") || save_record(p,&j,sizeof(j))){free(c);return -1;}
            continue;
        }
        if(!typed && kind=='E'){
            char input[CP_PATH+64],output[CP_PATH+64],temp[CP_PATH+64];struct stat st;
            if(path(input,sizeof(input),r,id,"data") || path(output,sizeof(output),r,id,"render") ||
               path(temp,sizeof(temp),r,id,"render.tmp")){free(c);return -1;}
            if(stat(output,&st)){
                /* fx-pointprint c28: GDI output for a printer bound to an installed driver is rendered by that driver
                 * (cp_bound_render), never by the native PCL/PostScript/text replay; an unreadable binding fails. */
                struct cp_binding bound;int b=cp_binding_get(r,j.printer,c->printers[j.printer].name,&bound);
                int e=!b ? cp_bound_render_ex(r,j.printer,&bound,input,temp,j.title,c->printers[j.printer].port,&j.page,0) :
                      errno!=ENOENT ? -1 :
                      cp_emf_replay ? cp_emf_replay(input,temp,c->printers[j.printer].driver,&j.page) : (errno=ENOTSUP,-1);
                if(e || rename(temp,output) || stat(output,&st)){
                    unlink(temp);if(j.state!=CP_ERROR)outcome(c,&j,0);j.state=CP_ERROR;
                    if(path(p,sizeof(p),r,id,"job") || save_record(p,&j,sizeof(j))){free(c);return -1;}
                    continue;
                }
            }
            if(st.st_size<0 || st.st_size>CP_MAX_BYTES || (uint64_t)st.st_size<j.offset){
                /* A bad conversion/cache belongs to this job. Retain the
                 * source and checkpoint, remove unusable output and keep
                 * scanning so later documents can make progress. */
                unlink(output);unlink(temp);if(j.state!=CP_ERROR)outcome(c,&j,0);j.state=CP_ERROR;
                if(path(p,sizeof(p),r,id,"job") || save_record(p,&j,sizeof(j))){free(c);return -1;}
                continue;
            }
            j.bytes=(uint32_t)st.st_size;source="render";
        }
        if(path(p,sizeof(p),r,id,source)){free(c);return -1;}
        int in=open(p,O_RDONLY),out=-1;int e=0;unsigned char buf[1024];ssize_t n=-1;
        if(in>=0 && lseek(in,j.offset,SEEK_SET)>=0)n=read(in,buf,j.bytes-j.offset<sizeof(buf)?j.bytes-j.offset:sizeof(buf));
        int network=cp_port_network(target),restart=0,pend=0;
        if(n>=0 && network){
            struct cp_network_job remote;
            if(!cp_network_provider){errno=ENETDOWN;e=-1;}
            else if(remote_job(r,target,&j,&remote))e=-1;
            else if(n>0){
                int wrote=cp_network_write(&remote,j.offset,buf,(size_t)n);
                if(wrote==CP_NETWORK_RESTART)restart=1;
                else if(wrote==CP_NETWORK_PENDING)pend=1;
                else if(wrote>0 && wrote<=n)j.offset+=(uint32_t)wrote;
                else e=-1;
            }
            if(!e && !restart && !pend && j.offset==j.bytes){
                int finished=cp_network_finish(&remote);
                if(finished==CP_NETWORK_RESTART)restart=1;else if(finished==CP_NETWORK_PENDING)pend=1;else if(finished)e=-1;
            }
            /* The server discarded the unfinished remote copy (session or
             * worker lost): send this copy again from its first byte. */
            if(restart)j.offset=0;
        }
        if(n>=0 && !network){int flags=O_WRONLY;
            if(!strncmp(target,"/dev/",5))flags|=O_NONBLOCK;
            else flags|=O_CREAT|((j.offset==0 && j.completed==0)?O_TRUNC:0);
            out=open(target,flags,0600);
            if(out>=0 && strncmp(target,"/dev/",5) && lseek(out,(off_t)j.completed*j.bytes+j.offset,SEEK_SET)<0){close(out);out=-1;}
        }
        if((!network && out<0) || n<0 || (n==0 && j.offset<j.bytes && !restart))e=-1;
        if(!network && !e && n>0){ssize_t wrote=write(out,buf,(size_t)n);if(wrote>0)j.offset+=(uint32_t)wrote;else e=-1;}
        if(in>=0)close(in);if(out>=0){if(strncmp(target,"/dev/",5) && fsync(out))e=-1;if(close(out))e=-1;}
        if(!e && !pend && j.offset==j.bytes){j.completed++;j.offset=0;if(j.completed>=j.page.copies){outcome(c,&j,1);release(r,id);free(c);return 1;}}
        j.state=e?CP_OFFLINE:CP_PRINTING;if(e && offline)(*offline)++;
        if(network && (e || pend))held|=1u<<j.printer;
        if(pend && pending)(*pending)++;
        /* fx-netshare-io: a retry that delivered nothing to a port already
         * recorded offline changes no field: no rewrite, no fsync. */
        int unchanged=e && !memcmp(&j,&stored,sizeof(j));
        if(!unchanged && (path(p,sizeof(p),r,id,"job") || save_record(p,&j,sizeof(j)))){free(c);return -1;}
        /* An offline printer must not starve other printers in this pass. A provider still working (pend) has made no step the worker should hurry after. */
        if(!e && !pend){free(c);return 1;}
    }
    free(c);return 0;
}

int cp_service_next(const char *r,unsigned *offline){return cp_service_pass(r,offline,NULL);}

FILE *cp_tempfile(const char *r,char *out,size_t cap)
{
    if(cp_init(r))return NULL;
    for(unsigned i=0;i<CP_JOBS;i++) {
        int n=snprintf(out,cap,"%s/r%03u",base(r),i);
        if(n<0 || (size_t)n+6>=cap){errno=ENAMETOOLONG;return NULL;}
        if(mkdir(out,0700)){if(errno==EEXIST)continue;return NULL;}
        char owner_path[CP_PATH+96];struct cp_owner owner;owner_record(&owner);
        snprintf(owner_path,sizeof(owner_path),"%s/owner",out);
        int fd=open(owner_path,O_WRONLY|O_CREAT|O_EXCL,0600);
        if(fd<0){rmdir(out);return NULL;}
        int e=write_all(fd,&owner,sizeof(owner));if(!e && fsync(fd))e=-1;if(close(fd))e=-1;
        if(e){unlink(owner_path);rmdir(out);return NULL;}
        strcat(out,"/data");FILE *f=fopen(out,"w+b");
        if(!f){out[strlen(out)-5]=0;unlink(owner_path);rmdir(out);}return f;
    }
    errno=ENOSPC;return NULL;
}
void cp_tempclose(FILE *f,const char *p)
{
    fclose(f);cp_temp_remove(p);
}
void cp_temp_remove(const char *p)
{
    char dir[CP_PATH+96];unlink(p);snprintf(dir,sizeof(dir),"%s",p);
    char *slash=strrchr(dir,'/');if(slash){*slash=0;char owner[CP_PATH+96];snprintf(owner,sizeof(owner),"%s/owner",dir);unlink(owner);rmdir(dir);}
}
