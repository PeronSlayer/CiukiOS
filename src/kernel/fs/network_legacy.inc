/* DOS/legacy IFS dispatch. The provider owns wire handles; VFS owns the
 * existing descriptor slots and shared positions. SPDX-License-Identifier: MIT */
#include "network_provider.h"
#ifdef FS_HOST
/* The standalone FS harness loads libc before the kernel ABI. */
#undef CLOCKS_PER_SEC
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#endif
#include <ciuki/security.h>
#include <ciuki/clock.h>
#ifdef FS_HOST
#include <stdio.h>
#define vn_format snprintf
#else
#define vn_format ksnprintf
#endif
#pragma weak clock_utc_fat
#pragma weak clock_fat_utc
#pragma weak security_subject_credential
#pragma weak np_resolve
#pragma weak np_open
#pragma weak np_print_request
#pragma weak np_close
#pragma weak np_io
#pragma weak np_stat
#pragma weak np_search_start
#pragma weak np_search_list
#pragma weak np_list
#pragma weak np_mutate
#pragma weak np_truncate
#pragma weak np_flush
#pragma weak np_lock
#pragma weak np_map
#pragma weak np_disconnect
#pragma weak np_query
#pragma weak np_handle_check
#pragma weak np_volume
#pragma weak np_handle_metadata
static int vn_identity(struct vfs_table *t,struct np_identity *id)
{
    if(!t->subject || !security_subject_credential || !security_subject_live || !security_subject_live(t->subject)) return -FS_EACCES;
    const struct ciuki_credential *c=security_subject_credential(t->subject);
    if(!c || !c->session_id) return -FS_EACCES;
    *id=(struct np_identity){c->uid,c->session_id}; return 0;
}
/* Expand drive-relative DOS names before MPR resolution. No local-volume
 * presence check is made until MPR has had the opportunity to claim it. */
static int vn_path(struct vfs_table *t,const char *p,char *out,struct np_identity *id)
{
    if(!t->vfs->network || !np_resolve) return 0;
    if(!p || !*p) return -FS_EINVAL;
    bool unc=(p[0]=='/' || p[0]=='\\') && (p[1]=='/' || p[1]=='\\');
    int e=vn_identity(t,id); if(e) return unc ? e : 0;
    char *expanded=fs_contig_alloc(NP_PATH); if(!expanded) return -FS_ENOMEM;
    int n;
    if(unc || !strncmp(p,"/mnt/",5)) n=vn_format(expanded,NP_PATH,"%s",p);
    else {
        unsigned drive=t->drive;
        if(p[0] && p[1]==':') { drive=(unsigned)(path_upper((uint8_t)p[0])-'A'); p+=2; }
        if(drive>=26) { fs_contig_free(expanded,NP_PATH); return -FS_EINVAL; }
        n=(*p=='/' || *p=='\\') ? vn_format(expanded,NP_PATH,"%c:%s",'A'+drive,p) :
            vn_format(expanded,NP_PATH,"%c:%s/%s",'A'+drive,t->cwd[drive],p);
    }
    e=n<0 || (unsigned)n>=NP_PATH ? -FS_ENAMETOOLONG : np_resolve(t->vfs->network,*id,expanded,out);
    /* Validate canonical confinement, then preserve the selected letter for
     * the actual calldown. Two maps to one share have distinct lifetimes. */
    if(e>0&&!unc)memcpy(out,expanded,(size_t)n+1);
    fs_contig_free(expanded,NP_PATH); return e;
}
static void vn_entry(const struct np_info *i,struct fat_entry *e)
{
    memset(e,0,sizeof(*e)); e->attr=(uint8_t)i->attributes;
    memcpy(e->alias,i->alias,sizeof(e->alias));
    e->size=i->size>UINT32_MAX ? UINT32_MAX : (uint32_t)i->size;
    uint16_t date,time;
    if(clock_utc_fat && clock_utc_fat(i->modified,&date,&time)) { e->times.write_date=date; e->times.write_time=time; }
    /* fx-bc-nw4: creation (10 ms) and last-access date (DOS 5704h/5706h, 71A6h). */
    if(clock_utc_fat && i->created>0 && clock_utc_fat(i->created,&date,&time)) {
        e->times.create_date=date; e->times.create_time=time; e->times.create_tenths=(uint8_t)((i->created&1)*100+(i->created_ms%1000)/10);
    }
    if(clock_utc_fat && i->accessed>0 && clock_utc_fat(i->accessed,&date,&time)) e->times.access_date=date;
}
/* fx-bc-nw4: DOS FAT-local fields to the provider's UTC record. mask:
 * VFS_TIME_CREATE/ACCESS/WRITE; attr<0 keeps the attributes. */
static int vn_info(const struct fat_times *t,unsigned mask,int attr,struct np_info *i)
{
    i->set=attr>=0 ? NP_SET_ATTRIBUTES : 0;
    if(attr>=0) i->attributes=(i->attributes&16)|((unsigned)attr&39u);
    if(!t) mask=0;
    /* vfs_times (all three): a FAT date 0 records no time; never send it. */
    if(mask==VFS_TIME_ALL) { if(!t->create_date) mask&=~VFS_TIME_CREATE; if(!t->access_date) mask&=~VFS_TIME_ACCESS; }
    if(mask && !clock_fat_utc) return -FS_EINVAL;
    if(mask&VFS_TIME_CREATE) {
        if(t->create_tenths>199 || !clock_fat_utc(t->create_date,t->create_time,&i->created)) return -FS_EINVAL;
        i->created+=t->create_tenths/100; i->created_ms=(uint32_t)(t->create_tenths%100)*10; i->set|=NP_SET_CREATED;
    }
    if(mask&VFS_TIME_ACCESS) { if(!clock_fat_utc(t->access_date,0,&i->accessed)) return -FS_EINVAL; i->set|=NP_SET_ACCESSED; }
    if(mask&VFS_TIME_WRITE) { if(!clock_fat_utc(t->write_date,t->write_time,&i->modified)) return -FS_EINVAL; i->set|=NP_SET_MODIFIED; }
    return 0;
}
static void vn_apply(struct np_info *r,const struct np_info *i)
{
    if(i->set&NP_SET_ATTRIBUTES) r->attributes=i->attributes;
    if(i->set&NP_SET_CREATED) { r->created=i->created; r->created_ms=i->created_ms; }
    if(i->set&NP_SET_ACCESSED) r->accessed=i->accessed;
    if(i->set&NP_SET_MODIFIED) r->modified=i->modified;
}
static int vn_open(struct vfs_table *t,const char *p,unsigned flags,unsigned deny,unsigned dos_mode,unsigned *status,int *handled)
{
    *handled=0; if(!t->vfs->network) return 0;
    char *name=fs_contig_alloc(NP_PATH); if(!name) { *handled=1; return -FS_ENOMEM; }
    struct np_identity id; int e=vn_path(t,p,name,&id); if(e) *handled=1;
    if(e>0) {
        struct vfs_network_file *f=fs_contig_alloc(sizeof(*f));
        if(!f) e=-FS_ENOMEM;
        else {
            memset(f,0,sizeof(*f)); f->id=id;
            e=0;
            /* COPY FILE \\server\printer: a write-only open of a printer
             * root is a print job and has nothing to stat. */
            bool print=np_print_request && (flags&3)==VFS_WRITE && np_print_request(name,O_WRONLY);
            if(dos_mode==0 && !print) {
                e=np_stat(t->vfs->network,id,name,&f->info);
                if(e==-FS_ENOENT && (flags&VFS_CREATE)) e=0;
                deny=!e && (f->info.attributes&1) && (flags&3)==VFS_READ ? VFS_DENY_WRITE : VFS_DENY_ALL;
            }
            unsigned mode=(flags&3)==VFS_READ ? O_RDONLY : (flags&3)==VFS_WRITE ? O_WRONLY : O_RDWR;
            if(flags&VFS_CREATE) mode|=O_CREAT; if(flags&VFS_EXCLUSIVE) mode|=O_EXCL; if(flags&VFS_TRUNCATE) mode|=O_TRUNC;
            mode|=NP_OPEN_SHARE_VALID|((3u&~deny)<<NP_OPEN_SHARE_SHIFT);
            if(flags&VFS_FAIL_EXISTING) e=-FS_EEXIST;
            else if(!e) e=np_open(t->vfs->network,id,name,mode,&f->info);
            if(e>0) {
                f->token=e;
                /* Publish the handle through the request's bounded, cancellable
                 * admission (as vn_handle and handle_lock); a refused admission
                 * closes the remote handle and is the open's result. */
                e=vfs_admit(t->vfs,0,t->request);
                if(!e) {
                    int h=handle_free(t); struct vfs_description *d=0; struct vfs_node *node=0;
                    for(unsigned i=0;i<VFS_DESCRIPTIONS;i++) if(!t->vfs->descriptions[i].refs) { d=&t->vfs->descriptions[i]; break; }
                    for(unsigned i=0;i<VFS_NODES;i++) if(!t->vfs->nodes[i].refs) { node=&t->vfs->nodes[i]; break; }
                    e=h<0 ? h : !d || !node ? -FS_EMFILE : 0;
                    if(!e) {
                        memset(d,0,sizeof(*d)); memset(node,0,sizeof(*node)); node->refs=1; node->drive=t->drive;
                        node->generation=t->vfs->generation[node->drive]; vn_entry(&f->info,&node->entry);
                        d->network=f; d->access=flags&3; d->deny=deny;
                        description_publish(t->vfs,d,node); /* fx-q3stab: slot rule */
                        t->handles[h]=d; if(status) *status=flags&VFS_TRUNCATE ? 3 : flags&VFS_CREATE ? 2 : 1;
                        e=h; f=0;
                    }
                    vfs_unlock(t->vfs);
                }
                if(f) (void)np_close(t->vfs->network,id,f->token);
            }
            fs_contig_free(f,sizeof(*f));
        }
    }
    fs_contig_free(name,NP_PATH); return e;
}
static int vn_handle(struct vfs_table *t,int h,unsigned op,void *p,size_t n,size_t *done,uint64_t at,uint64_t *position,int *handled)
{
    /* Every handle operation reaches here before its own admission: take the
     * namespace through the request's bounded, cancellable admission (as
     * handle_lock does), never an unbounded vfs_lock. A refused admission
     * is the operation's result for native and network handles alike. */
    *handled=0; int admitted=vfs_admit(t->vfs,0,t->request); if(admitted) { *handled=1; return admitted; }
    struct vfs_description *d=get(t,h);
    if(!d || !d->network) { vfs_unlock(t->vfs); return 0; }
    *handled=1; struct np_identity id; int e=vn_identity(t,&id);
    struct vfs_network_file *f=d->network;
    if(!e && (id.uid!=f->id.uid || id.session!=f->id.session)) e=-FS_EACCES;
    if(e) { vfs_unlock(t->vfs); return e; }
    /* A close/reuse of the table slot while waiting cannot free the
     * description borrowed by this operation. */
    d->refs++;
    if(!e) e=vfs_file_wait_locked(t->vfs,&d->io_active);
    bool claimed=!e;
    if(claimed) { d->io_active=true; e=VFS_PROVIDER_IO(t->vfs,np_handle_check(t->vfs->network,id,f->token)); }
    if(e) {
        if(claimed) { d->io_active=false; fs_event_wake(&t->vfs->volume_changed); }
        (void)release_description(t->vfs,d); vfs_unlock(t->vfs); return e;
    }
    if(done) *done=0;
    switch(op) {
    case 0: case 1:
        if(!(d->access&(op==1 ? VFS_WRITE : VFS_READ))) { e=-FS_EBADF; break; }
        e=VFS_PROVIDER_IO(t->vfs,np_io(t->vfs->network,id,f->token,d->position,p,(unsigned)n,op==1));
        if(e==-EAGAIN)e=-VFS_ELOCK;
        if(e>=0) { *done=(size_t)e; d->position+=*done; if(op && d->position>f->info.size) f->info.size=d->position; e=0; }
        break;
    case 2: e=VFS_PROVIDER_IO(t->vfs,np_flush(t->vfs->network,id,f->token)); break;
    case 3:
        e=d->access&VFS_WRITE ? VFS_PROVIDER_IO(t->vfs,np_truncate(t->vfs->network,id,f->token,at)) : -FS_EBADF;
        if(!e) f->info.size=at; break;
    case 4: if(p) vn_entry(&f->info,p); if(position) *position=d->position; e=0; break;
    case 5: case 6: e=VFS_PROVIDER_IO(t->vfs,np_lock(t->vfs->network,id,f->token,at,n,op==6));
        if(e==-EBUSY || e==-EAGAIN)e=-VFS_ELOCK;break;
    case 7: /* fx-bc-nw4: DOS 5701h/5705h/5707h through the open file */
        e=np_handle_metadata ? VFS_PROVIDER_IO(t->vfs,np_handle_metadata(t->vfs->network,id,f->token,p)) : -FS_EOPNOTSUPP;
        if(!e) vn_apply(&f->info,p); break;
    default: e=-FS_EINVAL; break;
    }
    vn_entry(&f->info,&d->node->entry); d->io_active=false; fs_event_wake(&t->vfs->volume_changed);
    { int close=release_description(t->vfs,d); if(!e) e=close; }
    vfs_unlock(t->vfs); return e;
}
static int vn_stat_mutate(struct vfs_table *t,const char *a,const char *b,unsigned op,struct fat_entry *ent,int *handled)
{
    *handled=0; if(!t->vfs->network) return 0;
    char *names=fs_contig_alloc(2*NP_PATH); if(!names) { *handled=1; return -FS_ENOMEM; }
    struct np_identity id,other; int e=vn_path(t,a,names,&id),f=b ? vn_path(t,b,names+NP_PATH,&other) : 0;
    if(e || f) { *handled=1;
        if(e<0) { } else if(f<0) e=f; else if(!e || (b && !f)) e=-FS_EXDEV;
        else if(op==5) {
            struct np_info i;e=np_stat(t->vfs->network,id,names,&i);
            if(!e) {
                vn_entry(&i,ent);
                const char *name=names;for(const char *p=names;*p;p++)if(*p=='\\'||*p=='/')name=p+1;
                size_t n=strlen(name);if(n<sizeof(ent->name))memcpy(ent->name,name,n+1);
                if(!ent->alias[0]&&n<sizeof(ent->alias))memcpy(ent->alias,name,n+1);
            }
        }
        else e=np_mutate(t->vfs->network,id,op,names,b ? names+NP_PATH : 0,0);
    }
    fs_contig_free(names,2*NP_PATH); return e;
}
int vfs_network_resolve(struct vfs_table *t,const char *p,char out[NP_PATH])
{ struct np_identity id; return vn_path(t,p,out,&id); }
int vfs_network_mapping(struct vfs_table *t,unsigned op,struct np_mapping *m,const char *password,unsigned index,bool *connected)
{
    struct np_identity id; int e=vn_identity(t,&id); if(e) return e;
    if(!t->vfs->network) return -FS_EOPNOTSUPP;
    switch(op) {
    case 2: return np_query(t->vfs->network,id,index,m,connected);
    case 3: return np_map(t->vfs->network,id,m,password);
    case 4: return np_disconnect(t->vfs->network,id,m->letter,0);
    default: return -FS_EOPNOTSUPP;
    }
}
int vfs_network_space(struct vfs_table *t,const char *p,struct np_volume *out)
{
    struct np_identity id; int e=vn_identity(t,&id); if(e) return e;
    if(!t->vfs->network) return -FS_EOPNOTSUPP;
    return np_volume(t->vfs->network,id,p,out);
}
struct vn_listing { struct vfs_find *find; struct fat_entry *entry; unsigned skip; bool found; const char *pattern; };
static int vn_emit(void *arg,const char *name,const struct np_info *info)
{
    struct vn_listing *l=arg; struct vfs_find *f=l->find;
    if(info->attributes&(2|4|16)&~f->attr_mask) return 0;
    bool match=(f->attr_mask&VFS_FIND_DOS) ? vfs_dos_match(l->pattern,name) : path_wildcard(l->pattern,name);
    if(!match&&info->alias[0])match=(f->attr_mask&VFS_FIND_DOS)?vfs_dos_match(l->pattern,info->alias):path_wildcard(l->pattern,info->alias);
    if(!match) return 0; if(l->skip) { l->skip--; return 0; }
    size_t n=strlen(name); if(n>=sizeof(l->entry->name)) return -FS_ENAMETOOLONG;
    vn_entry(info,l->entry); memcpy(l->entry->name,name,n+1);
    if(!l->entry->alias[0]&&n<sizeof(l->entry->alias)) memcpy(l->entry->alias,name,n+1);
    l->found=true; return 1;
}
static int vn_find_next(struct vfs_table *t,struct vfs_find *f,struct fat_entry *entry)
{
    struct np_identity id; int e=vn_identity(t,&id); if(e) return e;
    if(id.session!=f->generation || id.uid!=f->ro_directory) return -FS_EACCES;
    char *parent=fs_contig_alloc(NP_PATH); if(!parent) return -FS_ENOMEM;
    memcpy(parent,f->pattern,strlen(f->pattern)+1); char *leaf=parent;
    for(char *p=parent;*p;p++) if(*p=='\\') leaf=p+1;
    if(leaf==parent) { fs_contig_free(parent,NP_PATH); return -FS_EINVAL; }
    leaf[-1]=0;
    struct vn_listing l={f,entry,f->cursor,false,leaf};
    e=np_search_list(t->vfs->network,id,f->directory,parent,vn_emit,&l);
    fs_contig_free(parent,NP_PATH);
    if(e==1 && l.found) { f->cursor++; return 0; }
    return e ? e : -FS_ENOENT;
}
static int vn_find_first(struct vfs_table *t,const char *p,uint8_t mask,struct vfs_find *f,struct fat_entry *entry,int *handled)
{
    *handled=0; if(!t->vfs->network) return 0;
    char *names=fs_contig_alloc(2*NP_PATH); if(!names) { *handled=1; return -FS_ENOMEM; }
    char *parent=names,*canonical=names+NP_PATH;
    size_t n=strlen(p); if(n>=NP_PATH) { fs_contig_free(names,2*NP_PATH); *handled=1; return -FS_ENAMETOOLONG; }
    memcpy(parent,p,n+1); char *leaf=parent;
    for(char *q=parent;*q;q++) if(*q=='/' || *q=='\\' || *q==':') leaf=q+1;
    char pattern[FS_NAME_BYTES]; int e=0;
    if(strlen(leaf)>=sizeof(pattern)) e=-FS_ENAMETOOLONG;
    else memcpy(pattern,leaf,strlen(leaf)+1);
    if(leaf==parent) memcpy(parent,".",2); else *leaf=0;
    struct np_identity id;
    if(!e) e=vn_path(t,parent,canonical,&id);
    if(e) *handled=1;
    if(e>0) {
        int count=vn_format(f->pattern,sizeof(f->pattern),"%s\\%s",canonical,pattern);
        if(count<0 || (unsigned)count>=sizeof(f->pattern)) e=-FS_ENAMETOOLONG;
        else { f->network=true; f->cursor=0; f->attr_mask=mask; f->generation=id.session; f->ro_directory=id.uid;
            e=np_search_start(t->vfs->network,id,canonical,&f->directory);
            if(!e)e=vn_find_next(t,f,entry); }
    }
    fs_contig_free(names,2*NP_PATH); return e;
}
static int vn_metadata(struct vfs_table *t,const char *p,int attr,const struct fat_times *times,unsigned mask,int *handled)
{
    *handled=0; if(!t->vfs->network) return 0;
    char *name=fs_contig_alloc(NP_PATH); if(!name) { *handled=1; return -FS_ENOMEM; }
    struct np_identity id; int e=vn_path(t,p,name,&id); if(e) *handled=1;
    if(e>0) {
        /* fx-bc-nw4: only the fields the caller names are sent; an attribute
         * change no longer rewrites the write time with a truncated copy. */
        struct np_info info; e=np_stat(t->vfs->network,id,name,&info);
        if(!e) e=vn_info(times,mask,attr,&info);
        if(!e && info.set) e=np_mutate(t->vfs->network,id,4,name,0,&info);
    }
    fs_contig_free(name,NP_PATH); return e;
}
static int vn_handle_times(struct vfs_table *t,int h,const struct fat_times *times,unsigned mask,int *handled)
{
    *handled=0; if(!t->vfs->network) return 0;
    struct np_info info={0}; int e=vn_info(times,mask,-1,&info);
    if(e) { (void)vn_handle(t,h,4,0,0,0,0,0,handled); return *handled ? e : 0; } /* op 4: is it remote? */
    return info.set ? vn_handle(t,h,7,&info,0,0,0,0,handled) : 0;
}
