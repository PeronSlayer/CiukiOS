/* SMB calldowns for the shared network filesystem router.
 * SPDX-License-Identifier: MIT */
#ifndef FS_HOST
#include <ciuki/abi.h>
#endif
#include "network_smb.h"
#include "vfs_network.h"
#ifdef FS_HOST
#include <errno.h>
#include <fcntl.h>
#endif
struct np_smb_connection {
    struct smb_client client;
    struct np_smb_transport *transport;
    void *owner;
};
static int accepts(const char *p) { return p[0]=='\\' && p[1]=='\\'; }
static void begin(struct np_smb_connection *c)
{ if(c->transport->begin) c->transport->begin(c->transport->ctx,c->owner); }
static struct np_info info_from(const struct smb_info *i)
{ struct np_info out={.size=i->size,.allocated=i->allocated,.modified=i->modified,.attributes=i->attributes,
      .created=i->created,.accessed=i->accessed,.created_ms=i->created_ms};
  memcpy(out.alias,i->alias,sizeof(out.alias));return out; }
static void disconnect(void *ctx)
{
    struct np_smb_connection *c=ctx; begin(c);
    if(!c->client.dead) (void)smb_disconnect(&c->client);
    c->transport->close(c->transport->ctx,c->owner);
    volatile unsigned char *p=(void *)c; for(size_t i=0;i<sizeof(*c);i++) p[i]=0;
    fs_contig_free(c,sizeof(*c));
}
static int connect(void *ctx,const struct np_mapping *m,const char *password,void **out)
{
    struct np_smb_transport *t=ctx; struct smb_path *path=fs_contig_alloc(sizeof(*path));
    struct np_smb_connection *c=fs_contig_alloc(sizeof(*c));
    if(!path || !c) { fs_contig_free(path,sizeof(*path)); fs_contig_free(c,sizeof(*c)); return -ENOMEM; }
    memset(c,0,sizeof(*c)); c->transport=t; int e=smb_parse_unc(m->target,path); struct smb_io io={0};
    bool opened=false;
    if(!e) { e=t->open(t->ctx,path,&io,&c->owner); opened=!e; }
    if(!e) { begin(c); e=(m->flags&NP_PRINT) ? smb_session_printer(&c->client,io,path,m->user,password,m->domain,t->random,t->ctx) :
        smb_session_random(&c->client,io,path,m->user,password,m->domain,t->random,t->ctx); }
    fs_contig_free(path,sizeof(*path));
    if(e) { if(opened) t->close(t->ctx,c->owner); fs_contig_free(c,sizeof(*c)); return e; }
    *out=c; return 0;
}
static int stat(void *ctx,const char *p,struct np_info *out)
{
    struct np_smb_connection *c=ctx; struct smb_info i; begin(c);
    if(c->client.ipc) { if(p[0]!='\\'||p[1])return -EOPNOTSUPP;*out=(struct np_info){.attributes=16};return 0; }
    /* A printer share is one write-only print-file object; it has no
     * directory, path or metadata below its root. */
    if(c->client.printer) { if(p[0]!='\\'||p[1])return -ENOENT;*out=(struct np_info){0};return 0; }
    int e=smb_stat(&c->client,p,&i); if(!e) *out=info_from(&i); return e;
}
struct emitter { np_emit callback; void *arg; };
static int emit(void *ctx,const char *name,const struct smb_info *i)
{ struct emitter *e=ctx; struct np_info info=info_from(i); return e->callback(e->arg,name,&info); }
static int list(void *ctx,const char *p,np_emit callback,void *arg)
{ struct np_smb_connection *c=ctx; struct emitter e={callback,arg}; begin(c);
  if(c->client.printer) return -ENOTDIR;
  return c->client.ipc?smb_shares(&c->client,emit,&e):smb_list(&c->client,p,emit,&e); }
static int open_file(void *ctx,const char *p,unsigned flags,uint32_t *out,struct np_info *info)
{
    struct np_smb_connection *c=ctx; uint16_t fid; struct smb_info i; begin(c);
    if(c->client.printer) {
        /* Windows 9x redirector model: opening \\server\printer for writing
         * creates a spool file (MS-CIFS 2.2.4.67); closing it queues the job. */
        if((flags&O_ACCMODE)!=O_WRONLY || (p[0]=='\\' && p[1])) return -EACCES;
        int e=smb_print_open(&c->client,"CiukiOS print job",&fid); if(!e) { *out=fid; *info=(struct np_info){0}; } return e;
    }
    int e=smb_open(&c->client,p,(int)flags,&fid,&i); if(!e) { *out=fid; *info=info_from(&i); } return e;
}
static int close_file(void *ctx,uint32_t fid)
{ struct np_smb_connection *c=ctx; begin(c); return smb_close(&c->client,(uint16_t)fid); }
static int io(void *ctx,uint32_t fid,uint64_t off,void *p,unsigned n,bool write)
{ struct np_smb_connection *c=ctx; begin(c); if(!write && c->client.printer) return -EACCES; return write?smb_write(&c->client,(uint16_t)fid,off,p,n):smb_read(&c->client,(uint16_t)fid,off,p,n); }
static int flush(void *ctx,uint32_t fid)
{ struct np_smb_connection *c=ctx; begin(c); return smb_flush(&c->client,(uint16_t)fid); }
static int truncate_file(void *ctx,uint32_t fid,uint64_t n)
{ struct np_smb_connection *c=ctx; begin(c); if(c->client.printer) return -EOPNOTSUPP; return smb_truncate(&c->client,(uint16_t)fid,n); }
/* fx-bc-nw4: set 0 is the older "attributes and a known write time". */
static int metadata(void *ctx,const uint32_t *fid,const char *path,const struct np_info *info)
{
    struct np_smb_connection *c=ctx; begin(c);
    if(c->client.printer || c->client.ipc) return -EOPNOTSUPP;
    unsigned set=info->set ? info->set : NP_SET_ATTRIBUTES|(info->modified>0 ? NP_SET_MODIFIED : 0);
    if(set&~(NP_SET_ATTRIBUTES|NP_SET_CREATED|NP_SET_ACCESSED|NP_SET_MODIFIED)) return -EINVAL;
    _Static_assert(NP_SET_ATTRIBUTES==SMB_SET_ATTRIBUTES && NP_SET_CREATED==SMB_SET_CREATED &&
                   NP_SET_ACCESSED==SMB_SET_ACCESSED && NP_SET_MODIFIED==SMB_SET_MODIFIED,"one metadata mask");
    struct smb_info i={.modified=info->modified,.attributes=info->attributes,.created=info->created,
        .accessed=info->accessed,.created_ms=info->created_ms};
    return smb_set_basic(&c->client,path,fid ? (int)(uint16_t)*fid : -1,&i,set);
}
static int mutate(void *ctx,unsigned op,const char *a,const char *b,const struct np_info *info)
{
    struct np_smb_connection *c=ctx; begin(c);
    if(c->client.printer) return -EOPNOTSUPP;
    switch(op) {
    case 0: return smb_mkdir(&c->client,a);
    case 1: return smb_unlink(&c->client,a);
    case 2: return smb_rmdir(&c->client,a);
    case 3: return smb_rename(&c->client,a,b);
    case 4: return metadata(ctx,0,a,info);
    default: return -EINVAL;
    }
}
static int lock_range(void *ctx,uint32_t fid,uint64_t off,uint64_t n,bool exclusive,bool unlock)
{ struct np_smb_connection *c=ctx; begin(c); if(c->client.printer) return -EOPNOTSUPP; return smb_lock_ex(&c->client,(uint16_t)fid,off,n,exclusive,unlock); }
static int volume(void *ctx,struct np_volume *out)
{
    struct np_smb_connection *c=ctx; begin(c);
    struct smb_volume v; int e=smb_volume(&c->client,&v);
    if(e) return e;
    *out=(struct np_volume){.total=v.total,.free_bytes=v.free_bytes,.available=v.available,.sector_bytes=v.sector_bytes,
        .cluster_bytes=v.cluster_bytes,.serial=v.serial,.max_component=v.max_component,.flags=v.flags};
    memcpy(out->label,v.label,sizeof(out->label)); memcpy(out->filesystem,v.filesystem,sizeof(out->filesystem));
    return 0;
}
static int change_password(void *ctx,const char *server,const char *user,const char *old,const char *replacement)
{
    struct np_smb_transport *t=ctx;struct np_mapping *m=fs_contig_alloc(sizeof(*m));
    if(!m)return -ENOMEM;memset(m,0,sizeof(*m));
    unsigned n=(unsigned)strlen(server);int e=0;
    if(!n || n>255 || strlen(user)>=sizeof(m->user))e=-EINVAL;
    for(unsigned i=0;!e && i<n;i++)if(server[i]=='\\' || server[i]=='/' || (uint8_t)server[i]<33)e=-EINVAL;
    void *connection=0;
    if(!e) {memcpy(m->target,"\\\\",2);memcpy(m->target+2,server,n);memcpy(m->target+2+n,"\\IPC$",6);memcpy(m->user,user,strlen(user)+1);e=connect(t,m,old,&connection);}
    if(!e) {struct np_smb_connection *c=connection;begin(c);e=smb_change_password(&c->client,user,old,replacement);disconnect(c);}
    fs_contig_free(m,sizeof(*m));return e;
}
static const struct np_ops smb_ops={"Microsoft Windows Network",accepts,connect,disconnect,stat,list,open_file,
    close_file,io,flush,truncate_file,mutate,lock_range,volume,metadata};
int np_smb_register(struct np_router *r,struct np_smb_transport *t)
{
    if(!t || !t->open || !t->close) return -EINVAL;
    int e=np_register(r,&smb_ops,t);
    return e ? e : np_password_register(r,smb_ops.name,change_password);
}
int vfs_network_smb_register(struct vfs *v,struct np_smb_transport *t,struct np_host host)
{
    if(!t || !t->open || !t->close) return -EINVAL;
    int e=vfs_network_register(v,&smb_ops,t,host);
    return e ? e : np_password_register(v->network,smb_ops.name,change_password);
}
