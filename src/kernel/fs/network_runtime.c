/* Kernel MPR: verified profile persistence and session control.
 * SPDX-License-Identifier: MIT */
#include <ciuki/kernel.h>
#include <ciuki/files.h>
#include <ciuki/security.h>
#include "network_runtime.h"
#include "network_smb.h"
extern struct np_smb_transport network_tcp_transport;
/* WNetAddConnection2(RESOURCETYPE_PRINT): a device-less printer connection. */
_Static_assert(NP_PRINT==CIUKI_NETWORK_PRINT,"printer connection flag");
static struct vfs *system_vfs;
static fs_lock sessions_lock;
struct restored_session { struct np_identity id; char profile[64]; };
static struct restored_session restored[CIUKI_SECURITY_SESSION_MAX];
struct profile_file { uint32_t magic, version, count; struct np_mapping maps[NP_CONNECTIONS]; };
static void erase(void *p,size_t n) { volatile uint8_t *s=p; while(n--) *s++=0; }
static bool terminated(const char *p,size_t n) { while(n--) if(!*p++) return true; return false; }
int network_identity(const struct security_subject *s,struct np_identity *out)
{
    if(!s || !security_subject_live(s)) return -EACCES;
    const struct ciuki_credential *c=security_subject_credential(s);
    if(!c || !c->session_id) return -EACCES;
    *out=(struct np_identity){c->uid,c->session_id}; return 0;
}
static uint32_t occupied(void *ctx)
{
    struct vfs *v=ctx; uint32_t mask=0;
    vfs_lock(v,0);
    for(unsigned i=0;i<26;i++) if(vfs_letter_taken(v,i)) mask|=1u<<i;
    vfs_unlock(v); return mask;
}
static const char *profile_for(struct np_identity id)
{
    for(unsigned i=0;i<ARRAY_SIZE(restored);i++)
        if(restored[i].id.uid==id.uid && restored[i].id.session==id.session) return restored[i].profile;
    return 0;
}
static int profile_path(struct np_identity id,char *out,unsigned size,const char *leaf)
{
    /* Re-read the immutable verified session record. Save runs under the
     * router mutex; taking sessions_lock here would invert restore's order. */
    struct ciuki_security_profile profile; int e=security_session_profile(id.session,&profile);
    if(e) return e;
    if(profile.uid!=id.uid || !profile.path_bytes || profile.path_bytes>sizeof(profile.path) ||
       profile.path[profile.path_bytes-1] || profile.path[0]!='/' || profile.path[1]=='/') return -EACCES;
    int n=ksnprintf(out,size,"%s/%s",profile.path,leaf);
    return n<0 || (unsigned)n>=size ? -ENAMETOOLONG : 0;
}
/* Called with the provider mutex held. Only local profile paths are used;
 * these kernel tables cannot resolve session maps or reenter the provider. */
static int save(void *ctx,struct np_identity id,const struct np_mapping *m,unsigned count)
{
    struct vfs *v=ctx; if(count>NP_CONNECTIONS) return -EINVAL;
    struct profile_file *f=fs_contig_alloc(sizeof(*f));
    struct vfs_table *t=fs_contig_alloc(sizeof(*t));
    if(!f || !t) { fs_contig_free(f,sizeof(*f)); fs_contig_free(t,sizeof(*t)); return -ENOMEM; }
    memset(f,0,sizeof(*f)); f->magic=0x3152504e; f->version=1; f->count=count;
    memcpy(f->maps,m,count*sizeof(*m));
    char target[128],temp[128]; int e=profile_path(id,target,sizeof(target),"NETWORK.DAT");
    if(!e) e=profile_path(id,temp,sizeof(temp),"NETWORK.NEW");
    bool initialized=false;
    if(!e) { e=px_error(vfs_table_init(v,t,2)); initialized=!e; }
    int h=e ? e : vfs_open(t,temp,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_ALL,0);
    if(!e && h<0) e=px_error(h);
    if(h>=0) {
        size_t done=0,bytes=12+count*sizeof(*m);
        e=px_error(vfs_write(t,h,f,bytes,&done));
        if(!e && done!=bytes) e=-EIO;
        if(!e) e=px_error(vfs_commit(t,h));
        int close=px_error(vfs_close(t,h)); if(!e) e=close;
    }
    if(!e) {
        /* FAT rename-replace publishes one directory transaction. A failed
         * replacement keeps NETWORK.DAT authoritative; NEW is never loaded. */
        struct px_namespace *s=0;
        e=files_attach(v,&s);
        if(!e) { vfs_lock(v,0); e=px_rename_locked(s,s->root,temp,target); vfs_unlock(v); }
    }
    if(initialized) { if(e) (void)vfs_delete(t,temp); vfs_table_destroy(t); }
    erase(f,sizeof(*f)); fs_contig_free(f,sizeof(*f)); fs_contig_free(t,sizeof(*t)); return e;
}
int network_runtime_init(struct vfs *v)
{
    if(system_vfs) return system_vfs==v ? 0 : -EBUSY;
    fs_lock_init(&sessions_lock);
    int e=vfs_network_smb_register(v,&network_tcp_transport,(struct np_host){v,occupied,save});
    if(!e) system_vfs=v;
    return e;
}
void network_runtime_detach(struct vfs *v)
{
    if(v!=system_vfs) return;
    system_vfs=0; memset(restored,0,sizeof(restored)); fs_lock_destroy(&sessions_lock);
}
int network_session_restore(struct vfs *v,const struct security_subject *subject)
{
    if(!v || v!=system_vfs) return -ENODEV;
    struct np_identity id; int e=network_identity(subject,&id); if(e) return e;
    fs_lock_take(&sessions_lock);
    if(profile_for(id)) { fs_lock_drop(&sessions_lock); return 0; }
    struct ciuki_security_profile profile;
    e=security_session_profile(id.session,&profile);
    if(!e && (profile.uid!=id.uid || !profile.path_bytes || profile.path_bytes>sizeof(profile.path) ||
       profile.path[0]!='/' || profile.path[1]=='/' || profile.path[profile.path_bytes-1] ||
       strlen(profile.path)+1!=profile.path_bytes)) e=-EACCES;
    unsigned slot=0; while(slot<ARRAY_SIZE(restored) && restored[slot].id.session) slot++;
    if(!e && slot==ARRAY_SIZE(restored)) e=-ENFILE;
    if(e) { fs_lock_drop(&sessions_lock); return e; }
    /* The profile comes from the verified session, never from a caller path. */
    restored[slot].id=id; memcpy(restored[slot].profile,profile.path,sizeof(profile.path));
    struct profile_file *f=fs_contig_alloc(sizeof(*f)); struct vfs_table *t=fs_contig_alloc(sizeof(*t));
    bool initialized=false;
    if(!f || !t) e=-ENOMEM;
    char target[128];
    if(!e) e=profile_path(id,target,sizeof(target),"NETWORK.DAT");
    if(!e) { e=px_error(vfs_table_init(v,t,2)); initialized=!e; }
    int h=e ? e : vfs_open(t,target,VFS_READ,VFS_DENY_WRITE,0);
    if(!e && h<0) e=px_error(h);
    if(h>=0) {
        memset(f,0,sizeof(*f)); size_t got=0; e=px_error(vfs_read(t,h,f,sizeof(*f),&got));
        if(!e && (got<12 || f->magic!=0x3152504e || f->version!=1 || f->count>NP_CONNECTIONS ||
           got!=12+f->count*sizeof(struct np_mapping))) e=-EINVAL;
        struct fat_entry stat;
        if(!e && (vfs_handle_stat(t,h,&stat,0) || stat.size!=got)) e=-EINVAL;
        (void)vfs_close(t,h);
        uint32_t seen=0;
        for(unsigned i=0;!e && i<f->count;i++) {
            unsigned c=f->maps[i].letter;
            if(c<'A' || c>'Z' || (seen&(1u<<(c-'A'))) || f->maps[i].flags!=NP_REMEMBER) e=-EINVAL;
            else seen|=1u<<(c-'A');
        }
        for(unsigned i=0;!e && i<f->count;i++) {
            f->maps[i].flags|=NP_RESTORE;
            int r=np_map(v->network,id,&f->maps[i],"");
            /* A physical drive wins. Other remembered letters still restore. */
            if(r && r!=-EEXIST) e=r;
        }
    }
    if(initialized) vfs_table_destroy(t);
    fs_contig_free(f,sizeof(*f)); fs_contig_free(t,sizeof(*t));
    if(e==-ENOENT) e=0;
    if(e) { np_logoff(v->network,id); memset(&restored[slot],0,sizeof(restored[slot])); }
    fs_lock_drop(&sessions_lock); return e;
}
void network_session_end(uint32_t session)
{
    if(!system_vfs) return;
    fs_lock_take(&sessions_lock);
    for(unsigned i=0;i<ARRAY_SIZE(restored);i++) if(restored[i].id.session==session) {
        np_logoff(system_vfs->network,restored[i].id); memset(&restored[i],0,sizeof(restored[i]));
    }
    fs_lock_drop(&sessions_lock);
}
struct browse_result { struct ciuki_network_mapping *q;char server[256];unsigned skip;bool found; };
static int browse_emit(void *ctx,const char *name,const struct np_info *info)
{
    struct browse_result *r=ctx;if(r->skip--)return 0;
    int n=ksnprintf(r->q->target,sizeof(r->q->target),"\\\\%s\\%s",r->server,name);
    if(n<0||(unsigned)n>=sizeof(r->q->target))return -ENAMETOOLONG;
    r->q->flags=info->attributes&16?0:CIUKI_NETWORK_PRINT;r->found=true;return 1;
}
int network_mapping_control(struct vfs *v,const struct security_subject *s,struct ciuki_network_mapping *q)
{
    struct np_identity id; int e=network_identity(s,&id);
    if(!e && (q->version!=CIUKI_NETWORK_VERSION || q->size!=sizeof(*q) || q->connected ||
       (q->flags&~(NP_REMEMBER|NP_FORCE|CIUKI_NETWORK_PRINT)) ||
       ((q->flags&CIUKI_NETWORK_PRINT) && q->operation!=CIUKI_NETWORK_MAP))) e=-EINVAL;
    if(!e) e=network_session_restore(v,s);
    struct np_mapping *m=fs_contig_alloc(sizeof(*m)); if(!m && !e) e=-ENOMEM;
    if(!e) {
        memset(m,0,sizeof(*m));
        m->letter=q->letter; m->flags=q->flags; memcpy(m->target,q->target,sizeof(m->target));
        memcpy(m->user,q->user,sizeof(m->user)); memcpy(m->domain,q->domain,sizeof(m->domain));
        if(!terminated(q->password,sizeof(q->password))) e=-EINVAL;
        else switch(q->operation) {
        case CIUKI_NETWORK_MAP: e=np_map(v->network,id,m,q->password); break;
        case CIUKI_NETWORK_DISCONNECT:
            e=q->letter?np_disconnect(v->network,id,q->letter,q->flags):
                terminated(q->target,sizeof(q->target))?np_cancel_name(v->network,id,q->target,q->flags):-EINVAL;
            break;
        case CIUKI_NETWORK_RECONNECT: e=np_reconnect(v->network,id,q->letter,q->password); break;
        case CIUKI_NETWORK_QUERY: case CIUKI_NETWORK_ENUM: {
            bool connected; e=q->operation==CIUKI_NETWORK_ENUM?np_query_resource(v->network,id,q->index,m,&connected):np_query(v->network,id,q->index,m,&connected);
            if(!e) { q->letter=m->letter; q->flags=m->flags; q->connected=connected;
                memcpy(q->target,m->target,sizeof(q->target)); memcpy(q->user,m->user,sizeof(q->user));
                memcpy(q->domain,m->domain,sizeof(q->domain)); }
            break;
        }
        case CIUKI_NETWORK_BROWSE: {
            if(!terminated(q->target,sizeof(q->target))||q->target[0]!='\\'||q->target[1]!='\\') { e=-EINVAL;break; }
            struct browse_result *r=fs_contig_alloc(sizeof(*r));if(!r) { e=-ENOMEM;break; }
            memset(r,0,sizeof(*r));r->q=q;r->skip=q->index;
            unsigned n=0;while(q->target[2+n]&&q->target[2+n]!='\\'&&n<sizeof(r->server)-1) { r->server[n]=q->target[2+n];n++; }
            if(!n||q->target[2+n]||n>=sizeof(r->server)-1)e=-EINVAL;
            else {
                ksnprintf(m->target,sizeof(m->target),"\\\\%s\\IPC$",r->server);
                e=np_list(v->network,id,m->target,browse_emit,r);
                if(e==1&&r->found)e=0;else if(!e)e=-ENOENT;
            }fs_contig_free(r,sizeof(*r));break;
        }
        default: e=-EINVAL; break;
        }
    }
    erase(q->password,sizeof(q->password)); fs_contig_free(m,sizeof(*m)); return e;
}
int network_mapping_user(struct process *p,struct vfs *v,uint32_t address,uint32_t bytes)
{
    if(bytes!=sizeof(struct ciuki_network_mapping)) return -EINVAL;
    struct ciuki_network_mapping *q=kzalloc(sizeof(*q)); if(!q) return -ENOMEM;
    int e=copy_from_user(q,address,sizeof(*q));
    if(!e) e=network_mapping_control(v,p->subject,q);
    if(!e) e=copy_to_user(address,q,sizeof(*q));
    erase(q,sizeof(*q)); kfree(q); return e;
}
