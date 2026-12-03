/* Actual owner state and lease adapter; see ndis-fullmac-host.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "vxd_backend.h"
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/v86.h>
static bool host_owned(void *context,uint32_t generation)
{
    const struct ndis_vxd_backend *b=context;
    return b && !b->revoked && generation && generation==b->provider.generation;
}
static bool vm_owned(const struct ndis_vxd_backend *b)
{ return b->vm_pinned && b->vm.owned(b->vm.context,b->vm.generation,b->provider.generation); }
static bool card_owned(const struct ndis_vxd_backend *b)
{ return b->card_pinned && b->card.owned(b->card.context,b->card.generation,b->provider.generation); }
static bool available(void *context,uint32_t generation,uint16_t device,uint16_t service)
{
    const struct ndis_vxd_backend *b=context;
    if(device==1 && service==0x44) {
        if(!host_owned(context,generation) || !vm_owned(b)) return false;
        /* The DDK specifies a callable reflection breakpoint even for an
         * unhooked vector. A partially initialized table cannot provide
         * that service, nor can a non-null but unowned descriptor. */
        for(unsigned i=0;i<256;i++) {
            if(!host_owned(context,generation) || !vm_owned(b)) return false;
            const struct ndis_vxd_pm_vector v=b->view.vectors[i];
            if(!(v.selector&~3u) || !b->vm.callable(b->vm.context,b->vm.generation,generation,v.selector,v.offset)) return false;
        }
        return host_owned(context,generation) && vm_owned(b);
    }
    return host_owned(context,generation) && (device==0x97c?card_owned(b):vm_owned(b));
}
static void revoke(void *context,uint32_t generation)
{
    struct ndis_vxd_backend *b=context;
    if(b && b->provider.generation==generation) ndis_vxd_backend_revoke(b);
}
static bool owners_drained(const struct ndis_vxd_backend *b,uint32_t generation)
{
    return b && b->revoked && generation && generation==b->provider.generation &&
        (!b->vm_pinned || b->vm.drained(b->vm.context,b->vm.generation,generation)) &&
        (!b->card_pinned || b->card.drained(b->card.context,b->card.generation,generation));
}
static bool drained(void *context,uint32_t generation)
{
    const struct ndis_vxd_backend *b=context;
    return b && !__atomic_load_n(&b->cleaning,__ATOMIC_ACQUIRE) && owners_drained(b,generation);
}
static bool cleanup_enter(struct ndis_vxd_backend *b)
{
    bool expected=false;
    return __atomic_compare_exchange_n(&b->cleaning,&expected,true,false,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED);
}
static void cleanup_leave(struct ndis_vxd_backend *b)
{ __atomic_store_n(&b->cleaning,false,__ATOMIC_RELEASE); }
static bool system_vm(void *context,uint32_t generation,uint32_t *handle)
{
    const struct ndis_vxd_backend *b=context;
    if(!handle || !host_owned(context,generation) || !vm_owned(b)) return false;
    *handle=b->view.handle;return vm_owned(b);
}
static bool irq_vector(void *context,uint32_t generation,uint32_t vm,uint32_t irq,uint8_t *vector)
{
    const struct ndis_vxd_backend *b=context;
    if(!vector || !host_owned(context,generation) || !vm_owned(b) || vm!=b->view.handle || irq>15) return false;
    /* The PIC can be reprogrammed. Consult the live controller state on
     * EVERY call; do not substitute the host's physical PIC bases. */
    *vector=(uint8_t)(b->view.pic[irq>>3].base+(irq&7));return vm_owned(b);
}
static bool vm_client(void *context,uint32_t generation,uint32_t *handle,uint32_t *client)
{
    const struct ndis_vxd_backend *b=context;
    if(!handle || !client || !host_owned(context,generation) || !vm_owned(b) || !b->view.client) return false;
    *handle=b->view.handle;*client=b->view.client;return vm_owned(b);
}
static bool pm_vector(void *context,uint32_t generation,uint32_t vm,uint8_t vector,
                       uint16_t *selector,uint32_t *offset,bool *reflection)
{
    const struct ndis_vxd_backend *b=context;
    if(!selector || !offset || !reflection || !host_owned(context,generation) || !vm_owned(b) || vm!=b->view.handle) return false;
    const struct ndis_vxd_pm_vector v=b->view.vectors[vector];
    /* An uninitialized entry is not a reflection handler. The real VM
     * owner must install its callable reflection code before publication. */
    if(!(v.selector&~3u) || !b->vm.callable(b->vm.context,b->vm.generation,generation,v.selector,v.offset)) return false;
    *selector=v.selector;*offset=v.offset;*reflection=v.reflection;return vm_owned(b);
}
static bool card_version(void *context,uint32_t generation,uint32_t *version)
{
    const struct ndis_vxd_backend *b=context;
    return version && host_owned(context,generation) && card_owned(b) &&
        b->card.version(b->card.context,b->card.generation,version) && card_owned(b);
}
static bool card_services(void *context,uint32_t generation,struct ndis_vxd_card_call *call)
{
    const struct ndis_vxd_backend *b=context;
    return call && host_owned(context,generation) && card_owned(b) &&
        b->card.services(b->card.context,b->card.generation,generation,call) && card_owned(b);
}
static void poll(void *context,uint32_t generation)
{
    struct ndis_vxd_backend *b=context;
    if(host_owned(b,generation) && card_owned(b) && b->card.poll)
        b->card.poll(b->card.context,b->card.generation,generation);
}
static int cleanup(void *context,uint32_t generation)
{
    struct ndis_vxd_backend *b=context;
    if(!b || !generation) return -EINVAL;
    if(!cleanup_enter(b)) return -EAGAIN;
    int error=0;
    if(b->provider.generation!=generation || !b->revoked) { error=-EINVAL;goto done; }
    /* Reflection can outlive a socket callback. Neither owner can be
     * released, nor socket resources returned, while that work remains. */
    if(b->vm_pinned && !b->vm.drained(b->vm.context,b->vm.generation,generation)) { error=-EAGAIN;goto done; }
    error=b->card_pinned && b->card.cleanup?b->card.cleanup(b->card.context,b->card.generation,generation):0;
    if(!error && !owners_drained(b,generation)) error=-EAGAIN;
done:
    cleanup_leave(b);return error;
}
static bool release_provider(void *context,uint32_t generation)
{
    struct ndis_vxd_backend *b=context;
    return b && generation && b->provider.generation==generation && ndis_vxd_backend_close(b);
}
static int remove_card(void *context,uint32_t generation)
{
    struct ndis_vxd_backend *b=context;
    if(!host_owned(b,generation) || !card_owned(b)) return -ENODEV;
    return b->card.remove?b->card.remove(b->card.context,b->card.generation,generation):0;
}
int ndis_vxd_backend_add_vm(struct ndis_vxd_backend *b,const struct ndis_vxd_vm_owner *vm)
{
    if(!b || !vm || !host_owned(b,b->provider.generation) || b->vm_pinned ||
       !vm->generation || !vm->acquire || !vm->owned || !vm->callable || !vm->revoke || !vm->drained || !vm->release) return 0;
    struct ndis_vxd_vm_view view={0};
    if(!vm->acquire(vm->context,vm->generation,b->provider.generation,&view)) return 0;
    /* A successful acquire belongs to this backend even when its view is
     * invalid. Retain the lease for close's normal revoke/drain proof. */
    b->vm=*vm;b->view=view;b->vm_pinned=true;
    if(!vm_owned(b) || !view.handle || !view.pic || !view.vectors) return 0;
    b->provider.system_vm=system_vm;b->provider.irq_vector=irq_vector;b->provider.pm_vector=pm_vector;
    if(view.client) b->provider.vm_client=vm_client;return 1;
}
int ndis_vxd_backend_open(struct ndis_vxd_backend *b,uint32_t generation,
                          const struct ndis_vxd_vm_owner *vm,const struct ndis_vxd_card_owner *card)
{
    if(!b || !generation || b->provider.generation || b->vm_pinned || b->card_pinned ||
       __atomic_load_n(&b->cleaning,__ATOMIC_ACQUIRE) || (!vm && !card)) return 0;
    if(vm && (!vm->generation || !vm->acquire || !vm->owned || !vm->callable ||
       !vm->revoke || !vm->drained || !vm->release)) return 0;
    if(card && (!card->generation || !card->acquire || !card->owned || !card->version ||
       !card->services || !card->revoke || !card->drained || !card->release)) return 0;
    memset(b,0,sizeof(*b));
    b->provider=(struct ndis_vxd_provider){.context=b,.generation=generation,.owned=host_owned,.available=available,
        .revoke=revoke,.drained=drained,.poll=poll,.cleanup=cleanup,.release=release_provider};
    if(vm) {
        b->vm=*vm;
        if(!b->vm.acquire(b->vm.context,b->vm.generation,generation,&b->view)) goto failed;
        b->vm_pinned=true;
        if(!vm_owned(b) || !b->view.handle || !b->view.pic || !b->view.vectors) goto failed;
        b->provider.system_vm=system_vm;b->provider.irq_vector=irq_vector;b->provider.pm_vector=pm_vector;
        if(b->view.client) b->provider.vm_client=vm_client;
    }
    if(card) {
        b->card=*card;
        if(!b->card.acquire(b->card.context,b->card.generation,generation)) goto failed;
        b->card_pinned=true;
        if(!card_owned(b)) goto failed;
        b->provider.card_version=card_version;b->provider.card_services=card_services;
        if(b->card.remove) b->provider.remove=remove_card;
    }
    return 1;
failed:
    /* If a failing acquire nevertheless queued work, the owner's acquire
     * contract requires it to undo that work before returning failure. A
     * successful acquire is ours until close proves it drained. */
    (void)ndis_vxd_backend_close(b);return 0;
}
void ndis_vxd_backend_revoke(struct ndis_vxd_backend *b)
{
    if(!b || b->revoked) return;
    b->revoked=true;
    if(b->vm_pinned) b->vm.revoke(b->vm.context,b->vm.generation,b->provider.generation);
    if(b->card_pinned) b->card.revoke(b->card.context,b->card.generation,b->provider.generation);
}
int ndis_vxd_backend_close(struct ndis_vxd_backend *b)
{
    if(!b || !cleanup_enter(b)) return 0;
    ndis_vxd_backend_revoke(b);
    if(b->provider.generation && !owners_drained(b,b->provider.generation)) { cleanup_leave(b);return 0; }
    if(b->card_pinned) b->card.release(b->card.context,b->card.generation,b->provider.generation);
    if(b->vm_pinned) b->vm.release(b->vm.context,b->vm.generation,b->provider.generation);
    memset(b,0,sizeof(*b));return 1;
}
