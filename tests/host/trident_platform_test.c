/* Resource/fallback boundary of the production owner; DDX behavior is tested separately.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../src/kernel/drivers/video/trident/driver.c"
#include "../../src/kernel/drivers/video/registry.c"
#include "../../src/kernel/drivers/video/trident/module.c"
#include "kmod_family_fixture.h"
/* The included kernel uses Ciuki's ABI constants; the host mmap constants
 * come after it (as fbdev_test.c does). */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <sys/mman.h>
#pragma clang diagnostic pop
struct ciuki_boot_info g_boot;
static struct resource resources[NCLAIMS];
static unsigned taken,fail_claim,mapped_count,fail_map,unmapped,syncs;
static const char *fault;
/* This 2D/registry fixture never opens DRI. Its failed-open/retained-close
 * cases run through both production owners in gpuhist_physical_owner_test. */
int gpuhist_dri_owner_close(struct gpuhist_dri_owner *o)
{ assert(o == state.dri && !o->generation && !o->operating); return 0; }
const char *trident_port_fault(const struct xddx *p) { (void)p; return fault; }
void trident_ddx_close(struct trident_ddx *d) { d->port=NULL; }
static bool rr_sync_ok;   /* fx-gpuedges E2 (resident_refusal.inc): an idle engine proves the sync */
int video_sync(void *ctx) { syncs++; if(rr_sync_ok)return 0; ((struct video_native*)ctx)->cpu_safe=false; return -EIO; }
const struct resource *registry_get(unsigned h) { return h<NCLAIMS?&resources[h]:NULL; }
bool registry_valid(int h,gen_t g)
{ return h>=0 && h<NCLAIMS && resources[h].generation==g && resources[h].state==RS_ACTIVE; }
int registry_claim(enum res_type t,uint32_t begin,uint32_t end,const char *owner,bool shared)
{
    (void)shared;
    if(++taken==fail_claim) return -EBUSY;
    unsigned h=0; while(h<NCLAIMS && resources[h].state!=RS_RELEASED)h++;
    assert(h<NCLAIMS);
    resources[h]=(struct resource){.type=t,.start=begin,.end=end,.owner=owner,.generation=10+h,.state=RS_CLAIMED};
    return (int)h;
}
int registry_activate(int h,gen_t g)
{ assert(resources[h].generation==g); resources[h].state=RS_ACTIVE; return 0; }
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{ assert(resources[h].generation==g); resources[h].state=RS_QUIESCING; return proof(h,g)?0:-EIO; }
int registry_release(int h,gen_t g)
{ assert(resources[h].generation==g && resources[h].state==RS_QUIESCING); resources[h].state=RS_RELEASED; return 0; }
int registry_quarantine(int h,gen_t g)
{ assert(resources[h].generation==g); resources[h].state=RS_QUARANTINED; return 0; }
/* The descriptor names every driver callback; the DDX port and the native engine are not linked
 * in this fixture and none of them runs (the harness passes --unresolved-symbols=ignore-all). */
volatile uint64_t g_ticks; bool g_cpu_tsc; uint64_t g_tsc_per_ms;
void klog(const char *fmt,...) { (void)fmt; }
static unsigned window_releases; static uint32_t window_released_bytes;
/* fx-e500cursor round 2: the aperture trap (aperture_trap.h) is the only
 * reservation above 1 MiB; PROT_NONE host pages stand for the kernel's
 * never-mapped window, so a store through it ends this test. */
static void *trap_window; static uint32_t trap_bytes; static unsigned trap_reserves,trap_releases;
static bool trap_fail;   /* fx-followups7 (e500cursor L2): a crowded MMIO region */
void vmm_release_mmio(void *w,uint32_t bytes)
{
    if(w && w==trap_window) { assert(bytes==trap_bytes && !munmap(w,bytes)); trap_window=NULL; trap_releases++; return; }
    assert(w && bytes); window_releases++; window_released_bytes+=bytes; free(w);
}
void *vmm_reserve_mmio(uint32_t bytes)
{
    if(bytes<=0x100000u) return calloc(1,bytes);   /* the DOS window is 1 MiB */
    if(trap_fail) return NULL;
    assert(!trap_window);
    void *at=mmap(NULL,bytes,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0); assert(at!=MAP_FAILED);
    trap_window=at; trap_bytes=bytes; trap_reserves++; return at;
}
void *vmm_replace_mmio(void *w,uint32_t cap,uint32_t physical,uint32_t bytes)
{ (void)physical; assert(cap==bytes && w!=trap_window); return ++mapped_count==fail_map?NULL:w; }
void vmm_revoke_mmio(void *w,uint32_t bytes) { assert(w && bytes); unmapped++; }
static void reset(void)
{
    for(unsigned i=0;i<NCLAIMS;i++)free(state.windows[i]);
    free(state.dri); /* kpages run of an open session that the test never closed */
    memset(&state,0,sizeof(state)); memset(resources,0,sizeof(resources));
    for(unsigned i=0;i<NCLAIMS;i++) { state.claims[i]=-1; resources[i].state=RS_RELEASED; }
    state.native.cpu_safe=true; state.native.id="trident";
    state.pci.bar0=0xe0000000; state.pci.bar[1]=0xf0000000; state.pci.device=0x9880; state.vram=4u<<20;
    taken=mapped_count=unmapped=fail_claim=fail_map=syncs=0; fault=NULL;
}
/* fx-kmod K2: TRIDENT.CKM. The registry/DDX glue is not linked here, so the owner's resource
 * acquisition (acquire) stands for start and release() for stop; the module records, the stub
 * nomination, the exit windows and the reload are the production ones. */
#define RR_PORT(name) trident_port_##name
#include "resident_refusal.inc"
static const struct kfam_meta metas[]={KFAM_META(trident_blade_driver)};
/* CKM_MODULE is aligned(4) for the i686 module; a 64-bit host needs 8, so the fixture reads a copy. */
static struct ckm_module_info module_copy;
static struct pci_func gpu;
unsigned pci_count(void) { return 1; }
const struct pci_func *pci_get(unsigned i) { return i ? NULL : &gpu; }
static void module_lifecycle(void)
{
    kfam_declarations(&module_copy,0,&metas[0]);
    reset(); window_releases=0; window_released_bytes=0; kfam_enters=kfam_leaves=0;
    assert(display_driver_bound()==NULL);
    gpu=(struct pci_func){.vendor=0x1023,.device=0x9880,.class_code=3,.command=3,.bar={0xe0000000,0xf0000000}};
    /* nomination only: the declarative stub (no probe, no start); the fb lease check is not modelled */
    const struct display_driver *stub=NULL;
    ensure_table();
    assert(table_count==1 && display_driver_is_stub(drivers[0]) && !drivers[0]->probe && !drivers[0]->start);
    assert(!strcmp(drivers[0]->id,"trident") && drivers[0]->match_count==12 && !kfam_enters);
    stub=drivers[0];
    assert(!display_driver_commit(stub,kfam_real(display_driver_stub_provider(stub)),(struct display_binding_ref){1,kfam_generation}));
    assert(drivers[0]==&trident_blade_driver && display_driver_binding(NULL)==false);
    assert(!acquire(NULL,1024*600*2) && state.acquired);
    assert(state.windows[C_REGISTERS] && state.windows[C_CURSOR] && state.windows[C_VGA]);
    kfam_fullscreen=1; assert(!strcmp(kfam_query(),"busy_fullscreen")); kfam_fullscreen=0; assert(!kfam_query());
    trident_module_exit(); assert(!window_releases);              /* a live binding keeps its windows */
    assert(!release() && !state.acquired);
    for(unsigned i=0;i<NCLAIMS;i++) assert(state.claims[i]<0 && !state.mapped[i]);
    assert(!window_releases);
    trident_module_exit();
    assert(window_releases==3 && window_released_bytes==REGISTER_BYTES+PAGE_SIZE+VGA_BYTES);
    for(unsigned i=0;i<NCLAIMS;i++) assert(!state.windows[i]);
    trident_module_exit(); assert(window_releases==3);
    assert(!acquire(NULL,1024*600*2) && state.windows[C_REGISTERS]);   /* reload */
    assert(!release()); trident_module_exit(); assert(window_releases==6);
    display_driver_unbind(); assert(drivers[0]==&stubs[0].driver);
}
/* fx-e500cursor round 2: the port's view of its cursor, set per case. */
static struct trident_info fake_info;
void trident_port_info(const struct xddx *p,struct trident_info *out) { (void)p; *out=fake_info; }
static void cursor_cases(void)
{
    /* 9880 with 4 MiB: the page trident_dac.c clamps to (3FE000h) is mapped
     * and the framebuffer base the port gets puts CursorOffset on it */
    memset(&g_boot,0,sizeof(g_boot)); reset(); assert(!acquire(NULL,1024*600*2) && state.cursor_page && state.cursor_page_offset==0x3fe000u);
    uint8_t *base=NULL;
    assert(!sv_map(NULL,XDDX_MAP_FRAMEBUFFER,0xe0000000,4u<<20,(void **)&base) && base+0x3fe000u==state.mapped[C_CURSOR]);
    assert(sv_map(NULL,XDDX_MAP_FRAMEBUFFER,0xe0000000,2u<<20,(void **)&base)==-ENODEV);
    base=(uint8_t *)state.mapped[C_CURSOR]-0x3fe000u;
    fake_info=(struct trident_info){.hw_cursor=true,.cursor_offset=0x3fe000u,.cursor_image=base+0x3fe000u};
    assert(!cursor_mismatch(&fake_info) && cursor_guard() && !state.cursor_refused);
    fake_info.hw_cursor=false; fake_info.cursor_image=NULL; assert(!cursor_mismatch(&fake_info));   /* SWCursor */
    /* the upstream offset without the clamp (videoRam*1024-4096): not the mapped page */
    fake_info=(struct trident_info){.hw_cursor=true,.cursor_offset=0x3ff000u,.cursor_image=base+0x3ff000u};
    assert(!strcmp(cursor_mismatch(&fake_info),"offset"));
    /* the right offset, an image pointer elsewhere */
    fake_info=(struct trident_info){.hw_cursor=true,.cursor_offset=0x3fe000u,.cursor_image=base+0x3fe400u};
    assert(!strcmp(cursor_mismatch(&fake_info),"outside_page"));
    /* the upload guard refuses with a record; the refusal holds for the binding */
    state.native.cursor_available=true;
    assert(!cursor_guard() && state.cursor_refused && !state.native.cursor_available && state.cursor_refusals==1);
    fake_info=(struct trident_info){.hw_cursor=true,.cursor_offset=0x3fe000u,.cursor_image=base+0x3fe000u};
    assert(!cursor_guard() && state.cursor_refusals==1);
    assert(!release());
    /* other chips: the page is vram-4096, as TridentHWCursorInit computes it */
    reset(); state.pci.device=0x9910; state.vram=8u<<20;
    assert(!acquire(NULL,1024*600*2) && state.cursor_page && state.cursor_page_offset==(8u<<20)-PAGE_SIZE);
    assert(!sv_map(NULL,XDDX_MAP_FRAMEBUFFER,0xe0000000,8u<<20,(void **)&base) && base+(8u<<20)-PAGE_SIZE==state.mapped[C_CURSOR]);
    fake_info=(struct trident_info){.hw_cursor=true,.cursor_offset=(8u<<20)-PAGE_SIZE,.cursor_image=state.mapped[C_CURSOR]};
    assert(!cursor_mismatch(&fake_info));
    assert(!release());
    /* no cursor page (the optional lease refused): Option "SWCursor"; the
     * aperture base is the reserved, never-mapped trap, never `state` */
    reset(); fail_claim=4;
    assert(!acquire(NULL,1024*600*2) && !state.cursor_page);
    void *trap_base=NULL;
    assert(!sv_map(NULL,XDDX_MAP_FRAMEBUFFER,0xe0000000,4u<<20,&trap_base));
    assert(trap_base && trap_base==trap_window && trap_base!=(void *)&state && trap_reserves==1);
    assert(!sv_map(NULL,XDDX_MAP_FRAMEBUFFER,0xe0000000,4u<<20,&trap_base) && trap_base==trap_window && trap_reserves==1);
    assert(sv_map(NULL,XDDX_MAP_FRAMEBUFFER,0xe0000000,8u<<20,&trap_base)==-ENOMEM);   /* larger than reserved: refused */
    /* fx-followups7 (e500cursor L2): the refusal is remembered by size and names the trap as the reason;
     * a request served, or the start of an attempt, clears it */
    assert(aperture_trap_refused(&trap)==8u<<20 && !strcmp(aperture_trap_reason(&trap,"mode_refused"),"aperture_trap_enomem"));
    assert(!sv_map(NULL,XDDX_MAP_FRAMEBUFFER,0xe0000000,4u<<20,&trap_base) && !aperture_trap_refused(&trap));
    assert(!strcmp(aperture_trap_reason(&trap,"mode_refused"),"mode_refused"));
    fake_info=(struct trident_info){.hw_cursor=true,.cursor_offset=0x3fe000u,.cursor_image=(uint8_t *)trap_window+0x3fe000u};
    assert(!strcmp(cursor_mismatch(&fake_info),"unmapped"));
    assert(!release());
    unsigned before=window_releases;
    trident_module_exit();
    assert(!trap_window && trap_releases==1 && window_releases==before+2);   /* registers, VGA; the trap apart */
    /* fx-followups7 (e500cursor L2): the reservation itself fails (crowded MMIO region) */
    reset(); fail_claim=4;
    assert(!acquire(NULL,1024*600*2) && !state.cursor_page);
    void *none=&state; unsigned reserved=trap_reserves; trap_fail=true;
    assert(sv_map(NULL,XDDX_MAP_FRAMEBUFFER,0xe0000000,4u<<20,&none)==-ENOMEM && !trap_window && trap_reserves==reserved);
    trap_fail=false;
    assert(aperture_trap_refused(&trap)==4u<<20 && !strcmp(aperture_trap_reason(&trap,"mode_refused"),"aperture_trap_enomem"));
    aperture_trap_clear_refusal(&trap);
    assert(!release());
    reset();
    puts("Trident cursor: mapped page = port CursorOffset (9880 clamp, vram-4K), offset/outside/unmapped refusals, sticky guard, never-mapped SWCursor base PASS");
}
int main(void)
{
    (void)kfam_bind; (void)kfam_nominate;   /* the fb-lease path is not modelled by this fixture */
    memcpy(&module_copy,&ckm_module,sizeof(module_copy));
    kfam_load(&module_copy,metas,1,0,0);
    module_lifecycle();
    reset(); assert(!fallback());
    assert(!acquire(NULL,1024*600*2));
    assert(state.acquired && state.vga_window && state.cursor_page);
    assert(port_owned(0x3c0) && port_owned(0x3b0) && !port_owned(0x3bc));
    void *out=NULL;
    assert(!sv_map(NULL,XDDX_MAP_REGISTERS,0xf0000000,0x20000,&out));
    assert(out==state.mapped[C_REGISTERS]);
    sv_write(NULL,0x2127,32,0x12345678); assert(sv_read(NULL,0x2127,32)==0x12345678);
    resources[state.claims[C_REGISTERS]].generation++;
    assert(sv_map(NULL,XDDX_MAP_REGISTERS,0xf0000000,0x20000,&out)==-EIO);
    sv_write(NULL,0x2127,32,0); assert(sv_read(NULL,0x2127,32)==UINT32_MAX);
    resources[state.claims[C_REGISTERS]].generation--;
    assert(sv_read(NULL,0x2127,32)==0x12345678);
    state.native.touched=true; state.native.cpu_safe=false;
    assert(release()==-EIO && !unmapped && state.acquired);
    assert(fallback()==&state.native.ops && syncs==1 && !state.native.cpu_safe);
    state.native.touched=false; state.native.cpu_safe=true;
    state.ddx.port=(struct xddx*)(uintptr_t)1; fault="engine_timeout";
    assert(release()==-EIO && !unmapped && state.acquired);
    fault=NULL; state.ddx.port=NULL;
    assert(!release() && !state.acquired && unmapped==3);
    for(unsigned i=0;i<NCLAIMS;i++)assert(resources[i].state==RS_RELEASED);
    for(unsigned fail=1;fail<=5;fail++) {
        reset(); fail_claim=fail;
        int e=acquire(NULL,1024*600*2);
        if(fail!=4)assert(e); /* cursor lease is optional */
        if(!e)assert(!state.cursor_page && !release());
        for(unsigned i=0;i<NCLAIMS;i++)assert(resources[i].state==RS_RELEASED);
    }
    for(unsigned fail=1;fail<=3;fail++) {
        reset(); fail_map=fail;
        assert(acquire(NULL,1024*600*2));
        for(unsigned i=0;i<NCLAIMS;i++)assert(resources[i].state==RS_RELEASED);
    }
    reset(); g_boot.e820_count=1;
    g_boot.e820[0]=(struct ciuki_e820){.base=0xf0000000,.length=0x20000,.type=CBI_E820_RAM};
    assert(acquire(NULL,1024*600*2)==-ENODEV);
    for(unsigned i=0;i<NCLAIMS;i++)assert(resources[i].state==RS_RELEASED);
    reset();
    cursor_cases();
    reset(); resident_refusal("Trident"); reset();
    puts("Trident platform: leases, stale generations, unaligned MMIO, partial failures, fallback guard PASS");
}
