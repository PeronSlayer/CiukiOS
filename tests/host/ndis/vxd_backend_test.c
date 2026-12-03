/* Owner-boundary models; no socket, System VM or foreign code is executed.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <ciuki/arch.h>
#include <ciuki/v86.h>
#include "src/kernel/ndis/vxd_backend.h"
volatile uint64_t g_ticks;
static struct v86_pic pic[2];
static struct ndis_vxd_pm_vector vectors[256];
static bool vm_live,card_live,can_drain,vm_can_drain,fail_card,invalid_view,revoke_in_call,invalid_code,fail_vm;
static unsigned vm_refs,card_refs,revocations,vm_revocations;
static unsigned cleanups;
static bool cleanup_succeeds;
static struct ndis_vxd_backend *cleaning_backend;
static bool remove_vm_in_callable;
static bool vm_acquire(void *ctx,uint32_t generation,uint32_t host,struct ndis_vxd_vm_view *view)
{
    assert(ctx==pic && generation==13 && host==7);if(!vm_live || fail_vm) return false;
    vm_refs++;*view=(struct ndis_vxd_vm_view){.handle=0x50000,.pic=pic,.vectors=invalid_view?NULL:vectors};return true;
}
static bool vm_owned(void *ctx,uint32_t generation,uint32_t host)
{ assert(ctx==pic);return generation==13 && host==7 && vm_refs && vm_live; }
static bool vm_callable(void *ctx,uint32_t generation,uint32_t host,uint16_t selector,uint32_t offset)
{
    assert(vm_owned(ctx,generation,host));
    if(remove_vm_in_callable) vm_live=false;
    return !invalid_code && ((selector==0x1b && offset>=0x12000 && offset<0x12100) || (selector==0x83 && offset==0x200));
}
static void vm_revoke(void *ctx,uint32_t generation,uint32_t host)
{ assert(ctx==pic && generation==13 && host==7);vm_revocations++; }
static bool vm_drained(void *ctx,uint32_t generation,uint32_t host)
{ assert(ctx==pic && generation==13 && host==7);return vm_can_drain; }
static void vm_release(void *ctx,uint32_t generation,uint32_t host)
{ assert(ctx==pic && generation==13 && host==7 && vm_refs==1 && vm_can_drain && (!card_refs || can_drain));vm_refs--; }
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
{ assert(ctx==&card_live && generation==19 && host==7 && card_refs==1 && can_drain && (!vm_refs || vm_can_drain));card_refs--; }
static int card_cleanup(void *ctx,uint32_t generation,uint32_t host)
{
    assert(ctx==&card_live && generation==19 && host==7 && card_refs && vm_refs && vm_can_drain);
    cleanups++;
    /* A sleeping controller operation cannot let another close release
     * either owner while the cleanup continuation still uses them. */
    assert(!cleaning_backend->provider.drained(cleaning_backend,7));
    assert(!ndis_vxd_backend_close(cleaning_backend) && vm_refs && card_refs);
    assert(cleaning_backend->provider.cleanup(cleaning_backend,7)==-EAGAIN);
    return cleanup_succeeds?0:-EIO;
}
static const struct ndis_vxd_vm_owner vm={.context=pic,.generation=13,.acquire=vm_acquire,.owned=vm_owned,
    .callable=vm_callable,.revoke=vm_revoke,.drained=vm_drained,.release=vm_release};
static const struct ndis_vxd_card_owner card={.context=&card_live,.generation=19,.acquire=card_acquire,.owned=card_owned,
    .version=card_version,.services=card_services,.revoke=card_revoke,.drained=card_drained,.release=card_release};
int main(void)
{
    struct ndis_vxd_backend b={0};vm_live=card_live=can_drain=vm_can_drain=true;
    assert(!ndis_vxd_backend_open(&b,7,NULL,NULL));
    struct ndis_vxd_vm_owner incomplete=vm;incomplete.callable=NULL;
    assert(!ndis_vxd_backend_open(&b,7,&incomplete,NULL) && !vm_refs);
    incomplete=vm;incomplete.drained=NULL;
    assert(!ndis_vxd_backend_open(&b,7,&incomplete,NULL) && !vm_refs);
    assert(ndis_vxd_backend_open(&b,7,NULL,&card) && card_refs==1 && !vm_refs);
    assert(ndis_vxd_backend_add_vm(&b,&vm) && card_refs==1 && vm_refs==1);
    assert(!ndis_vxd_backend_add_vm(&b,&vm) && card_refs==1 && vm_refs==1);
    assert(ndis_vxd_backend_close(&b) && !card_refs && !vm_refs);
    assert(revocations==1 && vm_revocations==1);revocations=vm_revocations=0;
    assert(ndis_vxd_backend_open(&b,7,&vm,&card) && vm_refs==1 && card_refs==1);
    assert(ndis_vxd_provider_available(&b.provider,1,3) && !ndis_vxd_provider_available(&b.provider,1,0x44));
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
    /* A single entry cannot stand in for all default reflection vectors. */
    assert(!ndis_vxd_provider_available(&b.provider,1,0x44));
    for(unsigned i=0;i<256;i++) vectors[i]=(struct ndis_vxd_pm_vector){.selector=0x1b,.offset=0x12000+i,.reflection=true};
    assert(ndis_vxd_provider_available(&b.provider,1,0x44));
    assert(ndis_vxd_provider_call(&b.provider,1,0x44,&f) && f.ecx==0x1b && f.edx==0x12035 && (f.eflags&0x40));
    f.eax=0;assert(ndis_vxd_provider_call(&b.provider,1,0x44,&f) && f.edx==0x12000);
    f.eax=255;assert(ndis_vxd_provider_call(&b.provider,1,0x44,&f) && f.edx==0x120ff);
    before=f;vectors[17].selector=0;
    assert(!ndis_vxd_provider_call(&b.provider,1,0x44,&f) && !memcmp(&before,&f,sizeof(f)));
    vectors[17].selector=0x1b;invalid_code=true;
    assert(!ndis_vxd_provider_available(&b.provider,1,0x44));invalid_code=false;
    vectors[17].selector=0x08;assert(!ndis_vxd_provider_available(&b.provider,1,0x44));vectors[17].selector=0x1b;
    remove_vm_in_callable=true;before=f;
    assert(!ndis_vxd_provider_call(&b.provider,1,0x44,&f) && !memcmp(&before,&f,sizeof(f)));
    remove_vm_in_callable=false;vm_live=true;
    f.eax=0x35;
    vectors[0x35]=(struct ndis_vxd_pm_vector){.selector=0x83,.offset=0x200,.reflection=false};
    assert(ndis_vxd_provider_call(&b.provider,1,0x44,&f) && f.ecx==0x83 && f.edx==0x200 && !(f.eflags&0x40));
    f.eax=0;assert(ndis_vxd_provider_call(&b.provider,0x97c,0,&f) && f.eax==0x410);
    f.eax=0xb;f.ebx=0x23450;assert(ndis_vxd_provider_call(&b.provider,0x97c,1,&f) && f.edx==0x77 && !(f.eflags&1));
    vm_live=false;assert(!ndis_vxd_provider_available(&b.provider,1,3) && ndis_vxd_provider_available(&b.provider,0x97c,1));
    vm_live=true;card_live=false;assert(ndis_vxd_provider_available(&b.provider,1,3) && !ndis_vxd_provider_available(&b.provider,0x97c,1));
    card_live=true;revoke_in_call=true;f.eax=0xb;before=f;
    assert(!ndis_vxd_provider_call(&b.provider,0x97c,1,&f) && !memcmp(&before,&f,sizeof(f)));
    can_drain=false;ndis_vxd_backend_revoke(&b);ndis_vxd_backend_revoke(&b);
    assert(revocations==1 && vm_revocations==1 && !ndis_vxd_provider_available(&b.provider,1,3));
    assert(!ndis_vxd_backend_close(&b) && vm_refs==1 && card_refs==1);
    can_drain=true;vm_can_drain=false;
    assert(!ndis_vxd_backend_close(&b) && vm_refs==1 && card_refs==1);
    vm_can_drain=true;assert(ndis_vxd_backend_close(&b) && !vm_refs && !card_refs);
    assert(ndis_vxd_backend_close(&b) && revocations==1 && vm_revocations==1);
    invalid_view=true;assert(!ndis_vxd_backend_open(&b,7,&vm,NULL) && !vm_refs && !b.provider.generation);invalid_view=false;
    fail_card=true;assert(!ndis_vxd_backend_open(&b,7,&vm,&card) && !vm_refs && !card_refs);fail_card=false;
    fail_vm=true;assert(!ndis_vxd_backend_open(&b,7,&vm,&card) && !vm_refs && !card_refs);fail_vm=false;
    /* VM-only reflection work needs its own drain even with no socket. */
    assert(ndis_vxd_backend_open(&b,7,&vm,NULL));vm_can_drain=false;
    assert(!ndis_vxd_backend_close(&b) && vm_refs==1 && !card_refs);
    vm_can_drain=true;can_drain=false;
    assert(ndis_vxd_backend_close(&b) && !vm_refs);can_drain=true;
    invalid_view=true;vm_can_drain=false;
    assert(!ndis_vxd_backend_open(&b,7,&vm,NULL) && b.revoked && vm_refs==1);
    assert(!ndis_vxd_backend_close(&b) && vm_refs==1);
    invalid_view=false;vm_can_drain=true;assert(ndis_vxd_backend_close(&b) && !vm_refs);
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
    vm_can_drain=false; /* An absent VM has no drain obligation. */
    assert(ndis_vxd_backend_close(&b) && !card_refs && !vm_refs);
    struct ndis_vxd_card_owner with_cleanup=card;with_cleanup.cleanup=card_cleanup;
    vm_can_drain=true;cleaning_backend=&b;
    assert(ndis_vxd_backend_open(&b,7,&vm,&with_cleanup));
    assert(b.provider.cleanup(&b,7)==-EINVAL && !cleanups); /* live host */
    ndis_vxd_backend_revoke(&b);vm_can_drain=false;
    assert(b.provider.cleanup(&b,7)==-EAGAIN && !cleanups && vm_refs && card_refs);
    vm_can_drain=true;cleanup_succeeds=false;
    assert(b.provider.cleanup(&b,7)==-EIO && cleanups==1 && vm_refs && card_refs);
    assert(b.provider.cleanup(&b,8)==-EINVAL && !b.provider.release(&b,8) && cleanups==1);
    cleanup_succeeds=true;assert(!b.provider.cleanup(&b,7) && cleanups==2);
    assert(b.provider.release(&b,7) && !vm_refs && !card_refs && !b.provider.generation);
    puts("PASS VxD owner leases, live PIC/vector views, independent generations, revocation and callback drain");
    return 0;
}
