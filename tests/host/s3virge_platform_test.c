/* fx-e500cursor round 2: the S3 ViRGE owner's aperture answers to the X DDX
 * port (s3virge/driver.c sv_map). With the cursor page mapped the base puts
 * FBCursorOffset (s3v_driver.c: videoRambytes - 1024) on that page; without
 * it (Option "SWCursor") the base is the reserved, never-mapped aperture trap,
 * never the owner's own state. The registry and the MMIO windows are models;
 * the DDX port, the DRI owner and the 3D frontend are not linked and never run
 * (the harness passes --unresolved-symbols=ignore-all, as for Trident).
 * SPDX-License-Identifier: MIT */
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../src/kernel/drivers/video/s3virge/driver.c"
/* The included kernel uses Ciuki's ABI constants; the host mmap constants
 * come after it (as fbdev_test.c does). */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <sys/mman.h>
#pragma clang diagnostic pop
struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks; bool g_cpu_tsc; uint64_t g_tsc_per_ms;
static struct resource resources[NCLAIMS];
static unsigned taken,fail_claim;
void klog(const char *fmt,...) { (void)fmt; }
void virge_ddx_close(struct virge_ddx *d) { d->port=NULL; }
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
/* MMIO windows: ordinary host memory; the trap (the only reservation of
 * more than 1 MiB) is PROT_NONE, so a store through it ends this test. */
static void *trap_window; static uint32_t trap_bytes; static unsigned trap_reserves,trap_releases,window_releases;
static bool trap_fail;   /* fx-followups7 (e500cursor L2): a crowded MMIO region */
void *vmm_reserve_mmio(uint32_t bytes)
{
    if(bytes<=0x100000u) return calloc(1,bytes);   /* the DOS window is 1 MiB */
    if(trap_fail) return NULL;
    assert(!trap_window);
    void *at=mmap(NULL,bytes,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0); assert(at!=MAP_FAILED);
    trap_window=at; trap_bytes=bytes; trap_reserves++; return at;
}
void vmm_release_mmio(void *w,uint32_t bytes)
{
    if(w && w==trap_window) { assert(bytes==trap_bytes && !munmap(w,bytes)); trap_window=NULL; trap_releases++; return; }
    assert(w && bytes); window_releases++; free(w);
}
void *vmm_replace_mmio(void *w,uint32_t cap,uint32_t physical,uint32_t bytes)
{ (void)physical; assert(cap==bytes && w!=trap_window); return w; }
void vmm_revoke_mmio(void *w,uint32_t bytes) { assert(w && bytes); }
/* fx-gpuedges E2 (resident_refusal.inc): the native engine is not linked; its sync is a model */
static bool rr_sync_ok;
int video_sync(void *ctx) { if(rr_sync_ok)return 0; ((struct video_native*)ctx)->cpu_safe=false; return -EIO; }
#define RR_PORT(name) s3v_port_##name
#include "resident_refusal.inc"
static void reset(uint32_t vram)
{
    for(unsigned i=0;i<NCLAIMS;i++)free(state.windows[i]);
    memset(&state,0,sizeof(state)); memset(resources,0,sizeof(resources));
    for(unsigned i=0;i<NCLAIMS;i++) { state.claims[i]=-1; resources[i].state=RS_RELEASED; }
    state.view_claim=-1; state.native.cpu_safe=true; state.native.id="s3virge";
    state.pci.bar0=0xe0000000; state.pci.device=0x5631; state.vram=vram;
    taken=fail_claim=0;
}
int main(void)
{
    /* cursor page mapped: the base puts the last page of video memory on it */
    reset(4u<<20);
    assert(!acquire(NULL,1024*768*2) && state.cursor_page);
    uint8_t *base=NULL;
    assert(!sv_map(NULL,XDDX_MAP_FRAMEBUFFER,0xe0000000,4u<<20,(void **)&base));
    assert(base+(4u<<20)-PAGE_SIZE==state.mapped[C_CURSOR]);
    assert(base+(4u<<20)-1024==state.mapped[C_CURSOR]+PAGE_SIZE-1024);   /* FBCursorOffset: inside the page */
    assert(sv_map(NULL,XDDX_MAP_FRAMEBUFFER,0xe0000000,2u<<20,(void **)&base)==-ENODEV);   /* CR36 size != lease */
    assert(!trap_reserves);
    assert(!release());
    /* no cursor page (its optional lease refused): Option "SWCursor"; the
     * base is the never-mapped trap, never `state` */
    reset(4u<<20); fail_claim=4;
    assert(!acquire(NULL,1024*768*2) && !state.cursor_page);
    void *trap_base=NULL;
    assert(!sv_map(NULL,XDDX_MAP_FRAMEBUFFER,0xe0000000,4u<<20,&trap_base));
    assert(trap_base && trap_base==trap_window && trap_base!=(void *)&state && trap_reserves==1);
    assert(aperture_trap_holds(&trap,trap_base) && aperture_trap_holds(&trap,(uint8_t *)trap_base+(4u<<20)-1));
    assert(!sv_map(NULL,XDDX_MAP_FRAMEBUFFER,0xe0000000,2u<<20,&trap_base) && trap_base==trap_window && trap_reserves==1);
    assert(sv_map(NULL,XDDX_MAP_FRAMEBUFFER,0xe0000000,8u<<20,&trap_base)==-ENOMEM);   /* larger than reserved: refused */
    /* fx-followups7 (e500cursor L2): the refusal is remembered by size and names the trap as the reason;
     * a request served, or the start of an attempt, clears it */
    assert(aperture_trap_refused(&trap)==8u<<20 && !strcmp(aperture_trap_reason(&trap,"mode_refused"),"aperture_trap_enomem"));
    assert(!sv_map(NULL,XDDX_MAP_FRAMEBUFFER,0xe0000000,4u<<20,&trap_base) && !aperture_trap_refused(&trap));
    assert(!strcmp(aperture_trap_reason(&trap,"mode_refused"),"mode_refused"));
    assert(!release());
    /* the frame reaches the last page: no cursor page, the trap again */
    reset(2u<<20);
    assert(!acquire(NULL,2u<<20) && !state.cursor_page);
    assert(!sv_map(NULL,XDDX_MAP_FRAMEBUFFER,0xe0000000,2u<<20,&trap_base) && trap_base==trap_window);
    assert(!release());
    /* S3.CKM's exit gives the trap back with the other windows */
    unsigned before=window_releases;
    s3virge_module_release();
    assert(!trap_window && trap_releases==1 && window_releases==before+2);   /* registers, VGA */
    /* fx-followups7 (e500cursor L2): the reservation itself fails (crowded MMIO region): the map is
     * refused with -ENOMEM and the trap is named as the reason; the next attempt starts clean */
    reset(4u<<20); fail_claim=4;
    assert(!acquire(NULL,1024*768*2) && !state.cursor_page);
    void *none=&state; unsigned reserved=trap_reserves; trap_fail=true;
    assert(sv_map(NULL,XDDX_MAP_FRAMEBUFFER,0xe0000000,4u<<20,&none)==-ENOMEM && !trap_window && trap_reserves==reserved);
    trap_fail=false;
    assert(aperture_trap_refused(&trap)==4u<<20 && !strcmp(aperture_trap_reason(&trap,"mode_refused"),"aperture_trap_enomem"));
    aperture_trap_clear_refusal(&trap);
    assert(!strcmp(aperture_trap_reason(&trap,"mode_refused"),"mode_refused"));
    assert(!release());
    reset(4u<<20); resident_refusal("ViRGE"); reset(0);
    puts("S3 ViRGE platform: cursor page = FBCursorOffset page, CR36 size check, never-mapped SWCursor base, exit release PASS");
    return 0;
}
