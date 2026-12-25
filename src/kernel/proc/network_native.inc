/* Shared provider dispatch for native/POSIX and Win32 file frontends.
 * Included by posixpath.c to use its node lifetime rules. SPDX-License-Identifier: MIT */
#include "../fs/network_native.h"
#pragma weak np_resolve
#pragma weak np_stat
#pragma weak np_open_directory
#pragma weak np_handle_list
#pragma weak np_handle_check
#pragma weak np_lock_ex
#pragma weak np_open
#pragma weak np_source_open
#pragma weak np_print_request
#pragma weak np_close
#pragma weak np_io
#pragma weak np_list
#pragma weak np_flush
#pragma weak np_truncate
#pragma weak np_mutate
#pragma weak np_handle_metadata
#pragma weak security_subject_get
#pragma weak security_subject_live
#pragma weak security_subject_credential
static unsigned open_rights(uint32_t,const struct file_description *);
static bool pn_candidate(struct px_node *cwd,const char *p)
{
    if(!p || !*p) return false;
    return px_unc_prefix(p) ||
        !strncmp(p,"/mnt/",5) || p[1]==':' ||
        (cwd && cwd->network && p[0]!='/' && p[0]!='\\');
}
static int pn_identity(const struct security_subject *subject,struct np_identity *id)
{
    if(!subject || subject==PX_KERNEL || !security_subject_live || !security_subject_credential || !security_subject_live(subject)) return -EACCES;
    const struct ciuki_credential *c=security_subject_credential(subject);
    if(!c || !c->session_id) return -EACCES;
    *id=(struct np_identity){c->uid,c->session_id}; return 0;
}
/* 0 local, 1 network, negative network error. VFS_IO takes no disk ticket. */
static int pn_path(struct px_namespace *s,struct px_node *cwd,const char *path,
                   const struct security_subject *subject,char *out,char *display,struct np_identity *id)
{
    if(!s->vfs->network || !np_resolve || !path || !*path) return 0;
    bool unc=px_unc_prefix(path);
    bool mapped=!strncmp(path,"/mnt/",5) || (path[0] && path[1]==':');
    bool relative=cwd && cwd->network && path[0]!='/' && path[0]!='\\' && !(path[0] && path[1]==':');
    if(!unc && !mapped && !relative) return 0;
    int e=pn_identity(subject,id);
    /* Boot services (including Setup) have live credentials but no logon
     * session or session drive maps. Let their drive spellings reach the
     * local resolver and its normal object policy. UNC and network-relative
     * paths still need a session; missing/revoked subjects still deny. */
    if(e) {
        const struct ciuki_credential *c=subject && subject!=PX_KERNEL &&
            security_subject_live && security_subject_credential && security_subject_live(subject) ?
            security_subject_credential(subject) : 0;
        return !unc && !relative && (subject==PX_KERNEL || (c && !c->session_id)) ? 0 : e;
    }
    int n=relative ? ksnprintf(display,NP_PATH,"%s/%s",cwd->network->display,path) : ksnprintf(display,NP_PATH,"%s",path);
    if(n<0 || (unsigned)n>=NP_PATH) return -ENAMETOOLONG;
    e=VFS_PROVIDER_IO(s->vfs,np_resolve(s->vfs->network,*id,display,out));
    return e;
}
/* fx-bc-nw4: the server's creation, access and write times in the FAT
 * fields every frontend reads (GetFileTime, FindFirstFile, DOS 5700h/
 * 5704h/5706h, 71A6h). Unknown times keep their previous fields. */
static void pn_times(const struct np_info *i,struct fat_times *t)
{
    uint16_t date,time;
    if(i->created>0 && clock_utc_fat(i->created,&date,&time)) {
        t->create_date=date; t->create_time=time; t->create_tenths=(uint8_t)((i->created&1)*100+(i->created_ms%1000)/10);
    }
    if(i->accessed>0 && clock_utc_fat(i->accessed,&date,&time)) t->access_date=date;
    (void)clock_utc_fat(i->modified,&t->write_date,&t->write_time);
}
/* After a successful change: only the fields that were set are replaced. */
static void pn_apply(struct px_node *n,const struct np_info *info)
{
    struct np_info *r=&n->network->info; unsigned set=info->set ? info->set : NP_SET_ATTRIBUTES|NP_SET_MODIFIED;
    if(set&NP_SET_ATTRIBUTES) r->attributes=info->attributes;
    if(set&NP_SET_CREATED) { r->created=info->created; r->created_ms=info->created_ms; }
    if(set&NP_SET_ACCESSED) r->accessed=info->accessed;
    if(set&NP_SET_MODIFIED) r->modified=info->modified;
    r->set=0; n->entry.attr=(uint8_t)r->attributes; pn_times(r,&n->entry.times);
}
static struct px_node *pn_node(struct px_namespace *s,struct np_identity id,const char *path,const char *display,const struct np_info *info)
{
    struct px_node *node=0;
    for(struct px_node *n=s->nodes;n;n=n->next) if(n->network && n->linked &&
        n->network->id.uid==id.uid && n->network->id.session==id.session && path_equal(n->network->display,display) && path_equal(n->network->path,path)) { node=n; break; }
    if(!node) {
        struct px_network_node *remote=fs_contig_alloc(sizeof(*remote)); if(!remote) return 0;
        node=node_new(s,s->root,info->attributes&16 ? PX_DIRECTORY : PX_FILE);
        if(!node) { fs_contig_free(remote,sizeof(*remote)); return 0; }
        memset(remote,0,sizeof(*remote)); node->network=remote; remote->id=id; node->drive=2;
        if(!strncmp(display,"/mnt/",5) && display[5]) {
            unsigned drive=(unsigned)(path_upper((uint8_t)display[5])-'A'); if(drive<26) node->drive=drive;
        }
        node->generation=s->vfs->generation[node->drive];
        memcpy(remote->path,path,strlen(path)+1); memcpy(remote->display,display,strlen(display)+1);
    }
    struct px_network_node *r=node->network; r->info=*info;
    node->kind=info->attributes&16 ? PX_DIRECTORY : PX_FILE; node->entry.attr=(uint8_t)info->attributes;
    node->entry.size=info->size>UINT32_MAX ? UINT32_MAX : (uint32_t)info->size;
    pn_times(info,&node->entry.times);
    const char *leaf=path; for(const char *p=path;*p;p++) if(*p=='\\' || *p=='/') leaf=p+1;
    size_t len=strlen(leaf); if(len<sizeof(node->entry.name)) memcpy(node->entry.name,leaf,len+1);
    return node;
}
static int pn_resolve(struct px_namespace *s,struct px_node *cwd,const char *path,bool missing,
                      const struct security_subject *subject,struct px_path *out,int *handled)
{
    *handled=0; if(!s->vfs->network || !pn_candidate(cwd,path)) return 0;
    char *names=fs_contig_alloc(2*NP_PATH); if(!names) { *handled=1; return -ENOMEM; }
    struct np_identity id; int e=pn_path(s,cwd,path,subject,names,names+NP_PATH,&id);
    if(e) *handled=1;
    if(e>0) {
        struct np_info info; e=VFS_PROVIDER_IO(s->vfs,np_stat(s->vfs->network,id,names+NP_PATH,&info));
        memset(out,0,sizeof(*out));
        if(e==-ENOENT && missing) {
            char *a=names+strlen(names),*b=names+NP_PATH+strlen(names+NP_PATH);
            while(a>names && a[-1]!='\\') a--; while(b>names+NP_PATH && b[-1]!='/' && b[-1]!='\\') b--;
            if(strlen(a)>=sizeof(out->name)) e=-ENAMETOOLONG;
            else {
                memcpy(out->name,a,strlen(a)+1); if(a>names+2) a[-1]=0; if(b>names+NP_PATH) b[-1]=0;
                e=VFS_PROVIDER_IO(s->vfs,np_stat(s->vfs->network,id,names+NP_PATH,&info));
                if(!e && !(info.attributes&16)) e=-ENOTDIR;
                if(!e) { out->parent=pn_node(s,id,names,names+NP_PATH,&info); if(!out->parent) e=-ENOMEM; }
            }
        } else if(!e) {
            out->node=pn_node(s,id,names,names+NP_PATH,&info); if(!out->node) e=-ENOMEM;
        }
    }
    fs_contig_free(names,2*NP_PATH); return e;
}
static int pn_open(struct px_namespace *s,struct px_node *cwd,const char *path,uint32_t flags,
                   struct file_description *d,const struct security_subject *subject,int *handled)
{
    *handled=0; if(!s->vfs->network || !pn_candidate(cwd,path)) return 0;
    char *names=fs_contig_alloc(2*NP_PATH); if(!names) { *handled=1; return -ENOMEM; }
    struct np_identity id; int e=pn_path(s,cwd,path,subject,names,names+NP_PATH,&id);
    if(e) *handled=1;
    if(e>0) {
        if(!security_subject_get || (e=security_subject_get((struct security_subject *)subject))) { fs_contig_free(names,2*NP_PATH); return -EACCES; }
        d->subject=(struct security_subject *)subject;
        struct np_info info;
        /* \\server\printer opened for writing is a print job: the
         * printer root has no directory to stat (Windows 98 redirector). */
        bool source=!!(d->network_open_flags&NP_OPEN_SOURCE);
        bool print=!source && np_print_request && np_print_request(names+NP_PATH,flags);
        e=source || print ? 0 : VFS_PROVIDER_IO(s->vfs,np_stat(s->vfs->network,id,names+NP_PATH,&info));
        if(!source && !print && !e && (info.attributes&16)) {
            if((flags&O_ACCMODE)!=O_RDONLY || (flags&(O_CREAT|O_TRUNC))) e=-EISDIR;
            else { e=VFS_PROVIDER_IO(s->vfs,np_open_directory(s->vfs->network,id,names+NP_PATH,&info));
                if(e>0) { d->network_token=e; e=0; } }
        } else if(flags&O_DIRECTORY) e=e ? e : -ENOTDIR;
        else if(!e || (e==-ENOENT && (flags&O_CREAT))) {
            if(source)e=np_source_open ? VFS_PROVIDER_IO(s->vfs,np_source_open(s->vfs->network,id,names+NP_PATH,&info)) : -EOPNOTSUPP;
            /* fx-w32files: the kernel-internal open flags never reach the
             * provider (PX_O_ENTRY shares its value with NP_OPEN_SOURCE). */
            else e=VFS_PROVIDER_IO(s->vfs,np_open(s->vfs->network,id,names+NP_PATH,(flags&~(PX_O_ENTRY|PX_O_META))|NP_OPEN_SHARE_VALID|
                ((7u&~d->deny)<<NP_OPEN_SHARE_SHIFT)|d->network_open_flags,&info));
            if(e>0) { d->network_token=e; e=0; }
        }
        if(!e) {
            d->node=pn_node(s,id,names,names+NP_PATH,&info);
            if(!d->node) { if(d->network_token) (void)VFS_PROVIDER_IO(s->vfs,np_close(s->vfs->network,id,d->network_token)); d->network_token=0; e=-ENOMEM; }
            else { px_retain(d->node); d->granted=open_rights(flags,d); d->next=s->descriptions; s->descriptions=d; }
        }
    }
    fs_contig_free(names,2*NP_PATH); return e;
}
static int pn_mutate(struct px_namespace *s,struct px_node *cwd,const char *a,const char *b,unsigned op,
                     const struct np_info *info,const struct security_subject *subject,int *handled)
{
    *handled=0; if(!s->vfs->network || (!pn_candidate(cwd,a) && !pn_candidate(cwd,b))) return 0;
    char *names=fs_contig_alloc(4*NP_PATH); if(!names) { *handled=1; return -ENOMEM; }
    struct np_identity id,other; int e=pn_path(s,cwd,a,subject,names,names+NP_PATH,&id);
    int f=b ? pn_path(s,cwd,b,subject,names+2*NP_PATH,names+3*NP_PATH,&other) : 0;
    if(e || f) { *handled=1;
        if(e<0) { }
        else if(f<0) e=f;
        else if(!e || (b && !f)) e=-EXDEV;
        else e=VFS_PROVIDER_IO(s->vfs,np_mutate(s->vfs->network,id,op,names+NP_PATH,b ? names+3*NP_PATH : 0,info));
    }
    fs_contig_free(names,4*NP_PATH); return e;
}
static int pn_guard(struct file_description *d)
{
    int e=px_policy_check_locked(d->node,d->subject,POLICY_READ); if(e) return e;
    while(d->lock_description.io_active) fs_event_wait(&d->node->space->vfs->volume_changed,&d->node->space->vfs->lock);
    d->lock_description.io_active=true;
    struct vfs *v=d->node->space->vfs;
    e=VFS_PROVIDER_IO(v,np_handle_check(v->network,d->node->network->id,d->network_token));
    if(e) { d->lock_description.io_active=false; fs_event_wake(&v->volume_changed); }
    return e;
}
static void pn_unguard(struct file_description *d)
{ d->lock_description.io_active=false; fs_event_wake(&d->node->space->vfs->volume_changed); }
int px_network_io_locked(struct file_description *d,void *p,size_t n,bool write,bool positioned,uint64_t offset,size_t *done)
{
    *done=0; if((d->flags&O_ACCMODE)==(write ? O_RDONLY : O_WRONLY)) return -EBADF;
    if(d->node->kind==PX_DIRECTORY) return -EISDIR;
    int e=pn_guard(d); if(e) return e;
    struct px_network_node *r=d->node->network; struct vfs *v=d->node->space->vfs;
    uint64_t at=positioned ? offset : write && (d->flags&O_APPEND) ? r->info.size : d->position;
    e=VFS_PROVIDER_IO(v,np_io(v->network,r->id,d->network_token,at,p,(unsigned)n,write));
    if(e>=0) { *done=(size_t)e; if(!positioned) d->position=at+*done;
        if(write && at+*done>r->info.size) r->info.size=at+*done; e=0; }
    pn_unguard(d); return e;
}
int px_network_resize_locked(struct file_description *d,uint64_t n)
{
    if((d->flags&O_ACCMODE)==O_RDONLY) return -EBADF;
    int e=pn_guard(d); if(e) return e;
    struct px_network_node *r=d->node->network; struct vfs *v=d->node->space->vfs;
    e=VFS_PROVIDER_IO(v,np_truncate(v->network,r->id,d->network_token,n)); if(!e) r->info.size=n;
    pn_unguard(d); return e;
}
int px_network_flush_locked(struct file_description *d)
{
    int e=pn_guard(d); if(e) return e; struct vfs *v=d->node->space->vfs;
    e=d->network_token ? VFS_PROVIDER_IO(v,np_flush(v->network,d->node->network->id,d->network_token)) : 0;
    pn_unguard(d); return e;
}
int px_network_close_locked(struct file_description *d)
{
    struct vfs *v=d->node->space->vfs; int e=0;
    if(d->network_token) e=VFS_PROVIDER_IO(v,np_close(v->network,d->node->network->id,d->network_token));
    d->network_token=0; return e;
}
int px_network_metadata_locked(struct px_node *n,const struct np_info *info)
{
    struct vfs *v=n->space->vfs; px_retain(n);
    int e=VFS_PROVIDER_IO(v,np_mutate(v->network,n->network->id,4,n->network->display,0,info));
    if(!e) pn_apply(n,info);
    px_release(n); return e;
}
/* fx-bc-nw4: SetFileTime on an open network file goes through its handle
 * (MS-CIFS 3.2.4.13: an open file SHOULD be set through its FID). */
int px_network_handle_metadata_locked(struct file_description *d,const struct np_info *info)
{
    if(!d->network_token || !np_handle_metadata) return px_network_metadata_locked(d->node,info);
    int e=pn_guard(d); if(e) return e; struct vfs *v=d->node->space->vfs;
    e=VFS_PROVIDER_IO(v,np_handle_metadata(v->network,d->node->network->id,d->network_token,info));
    if(!e) pn_apply(d->node,info);
    pn_unguard(d); return e;
}
/* fx-bc-nw4: one remote file behind two nodes (Z:\x and \\server\share\x,
 * or two users' sessions): mapped-section coherence follows the server
 * path, as the redirector keeps one file object per remote name. */
bool px_network_same_file(const struct px_node *a,const struct px_node *b)
{
    if(a==b) return true;
    return a && b && a->network && b->network && path_equal(a->network->path,b->network->path);
}
struct pn_listing { unsigned skip; struct np_info info; char name[FS_NAME_BYTES]; bool found; };
static int pn_emit(void *arg,const char *name,const struct np_info *info)
{
    struct pn_listing *l=arg; if(path_equal(name,".") || path_equal(name,"..")) return 0;
    if(l->skip) { l->skip--; return 0; }
    size_t n=strlen(name); if(n>=sizeof(l->name)) return -ENAMETOOLONG;
    memcpy(l->name,name,n+1); l->info=*info; l->found=true; return 1;
}
static int pn_getdents(struct file_description *d,struct ciuki_dirent *out)
{
    int e=pn_guard(d); if(e) return e; struct vfs *v=d->node->space->vfs;
    struct pn_listing l={.skip=d->cursor}; struct px_network_node *r=d->node->network;
    e=VFS_PROVIDER_IO(v,np_handle_list(v->network,r->id,d->network_token,pn_emit,&l));
    if(e==1 && l.found) e=0;
    if(!e && l.found) {
        memset(out,0,sizeof(*out)); out->d_ino=d->node->ino; out->d_off=++d->cursor;
        out->d_reclen=sizeof(*out); out->d_namlen=(uint16_t)strlen(l.name); out->d_type=l.info.attributes&16 ? DT_DIR : DT_REG;
        memcpy(out->d_name,l.name,strlen(l.name)+1); out->d_size=l.info.size;
        out->d_attributes=l.info.attributes; out->d_mtime=l.info.modified; d->position=d->cursor; e=(int)sizeof(*out);
    }
    pn_unguard(d); return e;
}

int px_network_lock_locked(struct file_description *d,uint64_t start,uint64_t length,bool exclusive,bool unlock)
{
    int e=pn_guard(d);if(e)return e;struct vfs *v=d->node->space->vfs;
    e=VFS_PROVIDER_IO(v,np_lock_ex(v->network,d->node->network->id,d->network_token,start,length,exclusive,unlock));
    pn_unguard(d);return e;
}
