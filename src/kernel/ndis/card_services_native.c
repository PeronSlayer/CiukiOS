/* Checked guest-memory and MM_NET accounting for the socket packet owner.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "card_services.h"
#include "native.h"
#include <ciuki/kernel.h>
#include <ciuki/kpages.h>
static bool access_memory(void *context,uint32_t address,uint32_t bytes,bool write)
{
    struct ndis_card_services *s=context;struct ndis_native *n=s->native;
    if(!n || n->memory.generation!=s->host_generation || n->host.generation!=s->host_generation ||
       !n->task || !bytes || address>UINT32_MAX-bytes || !ndis_host_live(&n->host) ||
       !as_range_ok(&n->task->as,address,bytes,false)) return false;
    if(!write || as_range_ok(&n->task->as,address,bytes,true)) return true;
    /* Shared code/data pages stay read-only; the existing nt_write path
     * mediates the actual write and refuses any patched flag-site change. */
    struct ntimage *image=ndis_host_image_at(&n->host,address);
    return image && ndis_host_image_at(&n->host,address+bytes-1)==image;
}
static bool read_memory(void *context,uint32_t address,void *out,uint32_t bytes)
{
    struct ndis_card_services *s=context;struct ndis_native *n=s->native;
    return access_memory(s,address,bytes,false) && n->nt.ops.read && n->nt.ops.read(n->nt.ops.context,address,out,bytes);
}
static bool write_memory(void *context,uint32_t address,const void *in,uint32_t bytes)
{
    struct ndis_card_services *s=context;struct ndis_native *n=s->native;
    return access_memory(s,address,bytes,true) && n->nt.ops.write && n->nt.ops.write(n->nt.ops.context,address,in,bytes);
}
static void *allocate(void *context,size_t bytes)
{
    (void)context;
    if(!bytes || bytes>UINT32_MAX-4095u) return NULL;
    uint32_t used=ndis_net_resident_pages(),pages=((uint32_t)bytes+4095u)/4096u;
    if(used>NDIS_NET_BUDGET_PAGES || pages>NDIS_NET_BUDGET_PAGES-used) return NULL;
    return kpages_alloc_owner(bytes,MM_NET);
}
static void release(void *context,void *p,size_t bytes)
{ (void)context;kpages_free_owner(p,bytes,MM_NET); }
int ndis_card_services_native(struct ndis_card_services *s,struct ndis_native *n,
                              struct pcc_dev *device,struct ndis_vxd_card_owner *owner)
{
    if(!s || !n || n->task || n->retained || s->pinned || s->cursors) return 0;
    const struct ndis_card_memory memory={s,access_memory,read_memory,write_memory,allocate,release};
    if(!ndis_card_services_owner(s,device,&memory,owner)) return 0;
    s->native=n;return 1;
}
