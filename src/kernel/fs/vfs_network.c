/* VFS ownership of the IFS-style network provider registry.
 * SPDX-License-Identifier: MIT */
#ifndef FS_HOST
#include <ciuki/abi.h>
#endif
#include "vfs_network.h"
void network_runtime_detach(struct vfs *) __attribute__((weak));
/* fx-gap61 w32r4: change notification of shares (vfs.c); absent in router-only harnesses. */
void vfs_watch_network_changed(void *,const char *,unsigned,const char *,uint32_t) __attribute__((weak));
#ifdef FS_HOST
#include <errno.h>
#endif
int vfs_network_register(struct vfs *v,const struct np_ops *ops,void *ctx,struct np_host host)
{
    if(!v) return -EINVAL;
    struct np_router *r=v->network; bool fresh=!r;
    if(fresh) {
        r=fs_contig_alloc(sizeof(*r)); if(!r) return -ENOMEM;
        np_init(r,host);
        if(vfs_watch_network_changed) { r->changed=vfs_watch_network_changed; r->changed_ctx=v; }
    }
    int e=np_register(r,ops,ctx);
    if(e && fresh) { np_destroy(r); fs_contig_free(r,sizeof(*r)); }
    else if(!e && fresh) v->network=r;
    return e;
}
void vfs_network_destroy(struct vfs *v)
{
    if(v && v->network) {
        if(network_runtime_detach) network_runtime_detach(v);
        struct np_router *r=v->network; v->network=0;
        np_destroy(r); fs_contig_free(r,sizeof(*r));
    }
}
