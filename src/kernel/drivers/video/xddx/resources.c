/* SPDX-License-Identifier: MIT */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/mm.h>
#include "include/resources.h"
bool xddx_extent(uint32_t base,uint32_t bytes)
{
    uint64_t end=(uint64_t)base+bytes;
    if (!bytes || base<0x100000 || end>UINT32_MAX || (base<g_boot.kernel_end && end>g_boot.kernel_start)) return false;
    for(unsigned i=0;i<g_boot.e820_count;i++) {
        const struct ciuki_e820 *m=&g_boot.e820[i];
        if (m->type==CBI_E820_RAM && base<m->base+m->length && m->base<end) return false;
    }
    return true;
}
bool xddx_resource_valid(const struct xddx_resource *r)
{
    const struct resource *p=r && r->handle>=0?registry_get(r->handle):NULL;
    return p && p->generation==r->generation && p->state==RS_ACTIVE &&
        p->start==r->physical && p->end-p->start==r->bytes;
}
int xddx_claim(struct xddx_resource *r,enum res_type type,uint32_t base,uint32_t bytes,const char *owner)
{
    if (!r || !bytes || base>UINT32_MAX-bytes) return -EINVAL;
    if (r->handle>=0) {
        const struct resource *old=registry_get(r->handle);
        if (!old || old->generation!=r->generation || old->state==RS_RELEASED) r->handle=-1;
        else return -EBUSY;
    }
    int h=registry_claim(type,base,base+bytes,owner,false);
    if (h<0) return h;
    r->handle=h;r->generation=registry_get(h)->generation;r->physical=base;r->bytes=bytes;
    int e=registry_activate(h,r->generation);
    if (e) registry_quarantine(h,r->generation);
    return e;
}
int xddx_map(struct xddx_resource *r,bool framebuffer)
{
    if (!xddx_resource_valid(r) || (r->physical&(PAGE_SIZE-1)) || (r->bytes&(PAGE_SIZE-1))) return -EINVAL;
    if (!r->window) r->window=vmm_reserve_mmio(r->bytes);
    if (!r->window) return -ENOMEM;
    r->mapped=framebuffer?vmm_replace_framebuffer(r->window,r->bytes,r->physical,r->bytes):
        vmm_replace_mmio(r->window,r->bytes,r->physical,r->bytes);
    return r->mapped?0:-ENOMEM;
}
int xddx_release(struct xddx_resource *r,registry_idle_proof_fn proof)
{
    if (!r) return -EINVAL;
    if (r->mapped) { vmm_revoke_mmio((void *)r->mapped,r->bytes);r->mapped=NULL; }
    if (r->handle<0) return 0;
    const struct resource *p=registry_get(r->handle);
    if (!p || p->generation!=r->generation || p->state==RS_RELEASED) {r->handle=-1;return 0;}
    int e=p->state==RS_ACTIVE?registry_quiesce(r->handle,r->generation,proof):-EIO;
    if (!e) e=registry_release(r->handle,r->generation);
    if (e) registry_quarantine(r->handle,r->generation);
    else r->handle=-1;
    return e;
}
