/* Owner-boundary models; no socket, System VM or foreign code is executed.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/arch.h>
#include <ciuki/v86.h>
#include "src/kernel/ndis/vxd_backend.h"
volatile uint64_t g_ticks;
static struct v86_pic pic[2];
static struct ndis_vxd_pm_vector vectors[256];
static bool vm_live,card_live,can_drain,fail_card,invalid_view,revoke_in_call;
static unsigned vm_refs,card_refs,revocations;
static bool vm_acquire(void *ctx,uint32_t generation,struct ndis_vxd_vm_view *view)
{
    assert(ctx==pic && generation==13);if(!vm_live) return false;
    vm_refs++;*view=(struct ndis_vxd_vm_view){.handle=0x50000,.pic=pic,.vectors=invalid_view?NULL:vectors};return true;
}
static bool vm_owned(void *ctx,uint32_t generation)
{ assert(ctx==pic);return generation==13 && vm_refs && vm_live; }
static void vm_release(void *ctx,uint32_t generation)
{ assert(ctx==pic && generation==13 && vm_refs==1);vm_refs--; }
static bool card_acquire(void *ctx,uint32_t generation,uint32_t host)
{ assert(ctx==&card_live && generation==19 && host==7);if(fail_card)return false;card_refs++;return true; }
static bool card_owned(void *ctx,uint32_t generation,uint32_t host)
{ assert(ctx==&card_live);return generation==19 && host==7 && card_refs && card_live; }
static bool card_version(void *ctx,uint32_t generation,uint32_t *version)
{ assert(ctx==&card_live && generation==19);*version=0x410;return true; }
static bool card_services(void *ctx,uint32_t generation,uint32_t host,struct ndis_vxd_card_call *call)
{
    assert(card_owned(ctx,generation,host) && call->function==0x0b && call->buffer==0x23450);
    call->client=0x77;call->status=0;if(revoke_in_call)card_live=false;return true;
}
static void card_revoke(void *ctx,uint32_t generation,uint32_t host)
{ assert(ctx==&card_live && generation==19 && host==7);revocations++; }
static bool card_drained(void *ctx,uint32_t generation,uint32_t host)
{ assert(ctx==&card_live && generation==19 && host==7);return can_drain; }
static void card_release(void *ctx,uint32_t generation,uint32_t host)
{ assert(ctx==&card_live && generation==19 && host==7 && card_refs==1 && can_drain);card_refs--; }
static const struct ndis_vxd_vm_owner vm={.context=pic,.generation=13,.acquire=vm_acquire,.owned=vm_owned,.release=vm_release};
static const struct ndis_vxd_card_owner card={.context=&card_live,.generation=19,.acquire=card_acquire,.owned=card_owned,
    .version=card_version,.services=card_services,.revoke=card_revoke,.drained=card_drained,.release=card_release};
int main(void)
{
    struct ndis_vxd_backend b={0};vm_live=card_live=can_drain=true;
    assert(!ndis_vxd_backend_open(&b,7,NULL,NULL));
    assert(ndis_vxd_backend_open(&b,7,&vm,&card) && vm_refs==1 && card_refs==1);
    assert(!ndis_vxd_backend_open(&b,7,&vm,&card) && vm_refs==1 && card_refs==1);
    struct trap_frame f={.eax=5,.eflags=0x202};
    assert(ndis_vxd_provider_call(&b.provider,1,3,&f) && f.ebx==0x50000);
    /* Program the actual PIC register implementation, then remap it.
     * The backend must read that live state rather than a cached base. */
    dosvm_pic_register(&pic[0],false,true,0x11);dosvm_pic_register(&pic[0],true,true,0x28);
    dosvm_pic_register(&pic[1],false,true,0x11);dosvm_pic_register(&pic[1],true,true,0x70);
    assert(ndis_vxd_provider_call(&b.provider,3,0x0d,&f) && f.eax==0x2d);
    f.eax=13;assert(ndis_vxd_provider_call(&b.provider,3,0x0d,&f) && f.eax==0x75);
    dosvm_pic_register(&pic[0],false,true,0x11);dosvm_pic_register(&pic[0],true,true,0x30);
    f.eax=5;assert(ndis_vxd_provider_call(&b.provider,3,0x0d,&f) && f.eax==0x35);
    f.eax=0x35;struct trap_frame before=f;
    assert(!ndis_vxd_provider_call(&b.provider,1,0x44,&f) && !memcmp(&before,&f,sizeof(f)));
    vectors[0x35]=(struct ndis_vxd_pm_vector){.selector=0x1b,.offset=0x12000,.reflection=true};
    assert(ndis_vxd_provider_call(&b.provider,1,0x44,&f) && f.ecx==0x1b && f.edx==0x12000 && (f.eflags&0x40));
    vectors[0x35]=(struct ndis_vxd_pm_vector){.selector=0x83,.offset=0x200,.reflection=false};
    assert(ndis_vxd_provider_call(&b.provider,1,0x44,&f) && f.ecx==0x83 && f.edx==0x200 && !(f.eflags&0x40));
    f.eax=0;assert(ndis_vxd_provider_call(&b.provider,0x97c,0,&f) && f.eax==0x410);
    f.eax=0xb;f.ebx=0x23450;assert(ndis_vxd_provider_call(&b.provider,0x97c,1,&f) && f.edx==0x77 && !(f.eflags&1));
    vm_live=false;assert(!ndis_vxd_provider_available(&b.provider,1,3) && ndis_vxd_provider_available(&b.provider,0x97c,1));
    vm_live=true;card_live=false;assert(ndis_vxd_provider_available(&b.provider,1,3) && !ndis_vxd_provider_available(&b.provider,0x97c,1));
    card_live=true;revoke_in_call=true;f.eax=0xb;before=f;
    assert(!ndis_vxd_provider_call(&b.provider,0x97c,1,&f) && !memcmp(&before,&f,sizeof(f)));
    can_drain=false;ndis_vxd_backend_revoke(&b);ndis_vxd_backend_revoke(&b);
    assert(revocations==1 && !ndis_vxd_provider_available(&b.provider,1,3));
    assert(!ndis_vxd_backend_close(&b) && vm_refs==1 && card_refs==1);
    can_drain=true;assert(ndis_vxd_backend_close(&b) && !vm_refs && !card_refs);
    assert(ndis_vxd_backend_close(&b) && revocations==1);
    invalid_view=true;assert(!ndis_vxd_backend_open(&b,7,&vm,NULL) && !vm_refs && !b.provider.generation);invalid_view=false;
    fail_card=true;assert(!ndis_vxd_backend_open(&b,7,&vm,&card) && !vm_refs && !card_refs);fail_card=false;
    /* A successful acquire followed by removal can already own async
     * work. Failed open must retain both leases until that work drains. */
    card_live=false;can_drain=false;
    assert(!ndis_vxd_backend_open(&b,7,&vm,&card) && b.revoked && vm_refs==1 && card_refs==1);
    assert(!ndis_vxd_backend_close(&b) && !ndis_vxd_backend_open(&b,8,&vm,NULL));
    can_drain=true;assert(ndis_vxd_backend_close(&b) && !vm_refs && !card_refs);
    card_live=true;assert(ndis_vxd_backend_open(&b,7,NULL,&card));
    assert(!ndis_vxd_provider_available(&b.provider,1,3) && ndis_vxd_provider_available(&b.provider,0x97c,1));
    b.provider.revoke(b.provider.context,6);assert(ndis_vxd_provider_available(&b.provider,0x97c,1));
    b.provider.revoke(b.provider.context,7);assert(!ndis_vxd_provider_available(&b.provider,0x97c,1));
    assert(ndis_vxd_backend_close(&b) && !card_refs && !vm_refs);
    puts("PASS VxD owner leases, live PIC/vector views, independent generations, revocation and callback drain");
    return 0;
}
