/* Production 3D owner against the real keyed-marker implementation and the
 * unchanged committed/cache VFS fixture. Each variant is a separate boot.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main old_marker_main
#define klog old_marker_log
#include "display_attempt_test.c"
#undef klog
#undef main
#include <stdlib.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include "../../src/kernel/drivers/video/radeon2d/radeon3d.h"
#include "../../src/kernel/drivers/video/render3d_scanout.h"
#define THREE_KEY "C:/system/settings/accel-3d-radeon-1002-5159.cfg"
struct ciuki_boot_info g_boot;
static struct pci_func pci3={.vendor=0x1002,.device=0x5159,.revision=1,.command=3,
    .bar={0xe0000000,0,0xd0000000}};
static struct fb_device fb3={.width=1024,.height=768,.pitch=4096,.size=3145728,
    .phys=0xe0000000,.bpp=32,.present=true,.generation=42};
static struct radeon_engine engine3;
static const struct radeon_group_info group3={"R100",RADEON_RECT,0};
static struct resource claims3[1];
static unsigned marker_notes3, engine_reads3;
static unsigned variant3, claimed3, released3, quarantined3, locked3, stores3, packets3, logs3;
static bool prepared3;
static void *allocations3[32];
static unsigned allocations_count3, reserves3;
static uint32_t page_sizes3[32], page_bytes3;
static void bgqual_observe(const char *line);
static char result3[512];
void klog(const char *fmt,...)
{
    assert(!locked3); logs3++;
    char line[512]; va_list ap; va_start(ap,fmt); vsnprintf(line,sizeof(line),fmt,ap); va_end(ap);
    bgqual_observe(line);
    if (strstr(line,"[3d] diagnostic ")) marker_notes3++;
    if (strstr(line,"[3d] probe result=")) strcpy(result3,line);
    if (getenv("CIUKI_TEST_TRACE")) fprintf(stderr,"%s\n",line);
    assert(strstr(line,"[3d] probe") || strstr(line,"[3d] fullsize") || strstr(line,"[3d] precision") || strstr(line,"[accel] retry ") || strstr(line,"[3d] diagnostic "));
}
static void *backing_alloc3(size_t bytes)
{
    assert(!locked3);
    if (variant3==9 && allocations_count3==2) return 0;
    void *p=calloc(1,bytes); assert(p && allocations_count3<32);
    allocations3[allocations_count3++]=p; return p;
}
void *(kmalloc)(size_t bytes)
{ return bytes>KHEAP_MAX_REQUEST ? 0 : backing_alloc3(bytes); }
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner)
{
    assert(!locked3 && bytes && owner==MM_IO_REQUEST);
    void *p=backing_alloc3(bytes);
    if (p) {
        page_sizes3[allocations_count3-1]=bytes;
        page_bytes3+=(bytes+PAGE_SIZE-1)&~(PAGE_SIZE-1);
        assert(page_bytes3+radeon3d_backend()->resident_bytes<=R3D_RAM_LIMIT);
    }
    return p;
}
void desktop_buffer_free(void *p,uint32_t bytes,enum mm_owner owner)
{
    assert(!locked3 && p && owner==MM_IO_REQUEST);
    for (unsigned i=0;i<allocations_count3;i++) if (allocations3[i]==p) {
        assert(page_sizes3[i]==bytes);
        page_sizes3[i]=0;
        page_bytes3-=(bytes+PAGE_SIZE-1)&~(PAGE_SIZE-1);
        kfree(p); return;
    }
    assert(0);
}
void kfree(void *p)
{
    assert(!locked3);
    for (unsigned i=0;i<allocations_count3;i++) if (allocations3[i]==p) { assert(!page_sizes3[i]); allocations3[i]=0; free(p); return; }
    assert(!p);
}
const struct pci_func *display_driver_owner(void) { return &pci3; }
uint32_t pmm_free_count(void) { return 10000; }
uint32_t pmm_total_usable(void) { return 20000; }
/* fx-q3exit round 2: registry.c's f3-43 takeover, as render3d_lease.h uses it
 * for a lost device's quarantined claims: the offer quarantines and runs the
 * owner's proof; only the named successor's exact-range claim consumes it,
 * in the same slot with a fresh generation. */
static const char *offered3[1];
static unsigned offers3,takeovers3;
int registry_offer_takeover(int h,gen_t generation,const char *successor,registry_idle_proof_fn proof)
{
    assert(!locked3 && h>=0 && (unsigned)h<claimed3 && generation==claims3[h].generation &&
        claims3[h].state!=RS_RELEASED && successor && !strcmp(successor,"radeon-3d") && proof);
    if (claims3[h].state!=RS_QUARANTINED) { claims3[h].state=RS_QUARANTINED; quarantined3++; }
    offered3[h]=0;
    if (!proof(h,generation)) return -EFAULT;
    offered3[h]=successor; offers3++; return 0;
}
int registry_claim(enum res_type type,uint32_t first,uint32_t end,const char *owner,bool share)
{
    for (unsigned i=0;i<claimed3;i++)
        if (claims3[i].state==RS_QUARANTINED && offered3[i] && !strcmp(offered3[i],owner) && !share &&
            claims3[i].start==first && claims3[i].end==end) {
            offered3[i]=0; takeovers3++; claims3[i].generation+=100; claims3[i].state=RS_CLAIMED; return (int)i;
        }
    assert(!locked3 && prepared3 && claimed3<1 && type==RES_MMIO && !share && !strcmp(owner,"radeon-3d"));
    assert(first==fb3.phys+render3d_scanout_bytes(&fb3) && end==0xe0fff000);
    unsigned i=claimed3++;
    claims3[i]=(struct resource){.type=type,.start=first,.end=end,.owner=owner,.generation=7+i,.state=RS_CLAIMED};
    return (int)i;
}
const struct resource *registry_get(unsigned i) { assert(i<claimed3); return &claims3[i]; }
void registry_inventory(struct registry_inventory_copy *out)
{
    memset(out,0,sizeof(*out));
    if (variant3==12) {
        out->resource_count=1;
        out->resources[0]=(struct resource){.type=RES_MMIO,.start=0xe0900000,.end=0xe0901000,.state=RS_QUARANTINED};
    }
    if (variant3==13) out->truncated=true;
}
int registry_activate(int h,gen_t generation)
{
    assert(!locked3 && h>=0 && (unsigned)h<claimed3 && generation==claims3[h].generation && claims3[h].state==RS_CLAIMED);
    claims3[h].state=RS_ACTIVE; return 0;
}
int registry_quiesce(int h,gen_t generation,registry_idle_proof_fn proof)
{
    assert(!locked3 && h>=0 && (unsigned)h<claimed3 && generation==claims3[h].generation && claims3[h].state==RS_ACTIVE);
    claims3[h].state=RS_QUIESCING; return proof(h,generation) ? 0 : -EIO;
}
int registry_release(int h,uint32_t generation)
{
    assert(!locked3 && h>=0 && (unsigned)h<claimed3 && generation==claims3[h].generation &&
        (claims3[h].state==RS_QUIESCING || claims3[h].state==RS_CLAIMED));
    claims3[h].state=RS_RELEASED; released3++; return 0;
}
int registry_quarantine(int h,gen_t generation)
{
    assert(h>=0 && (unsigned)h<claimed3 && generation==claims3[h].generation);
    claims3[h].state=RS_QUARANTINED; quarantined3++; offered3[h]=0; return 0;
}
static void *window3; static uint32_t window_bytes3; static unsigned window_releases3;
void *vmm_reserve_mmio(uint32_t bytes) { reserves3++; window_bytes3=bytes; return window3=backing_alloc3(bytes); }
/* fx-kmod K2 (KM10.5): RADEON.CKM's exit gives the owner's heap window back (radeon3d_module_release). */
void radeon3d_module_release(void);
void vmm_release_mmio(void *p,uint32_t bytes) { assert(!locked3 && p==window3 && bytes==window_bytes3); window_releases3++; }
void *vmm_replace_mmio(void *p,uint32_t capacity,uint32_t phys,uint32_t bytes)
{
    assert(!locked3 && capacity>=bytes && phys==fb3.phys+render3d_scanout_bytes(&fb3));
    return variant3==4 ? 0 : p;
}
void vmm_revoke_mmio(void *p,uint32_t bytes) { assert(!locked3 && p && bytes); }
int fbdev_render3d_prepare(uint32_t generation)
{ assert(!locked3 && !prepared3 && generation==42); prepared3=true; return 0; }
void fbdev_render3d_prepared(void) { assert(!locked3 && prepared3); prepared3=false; }
int fbdev_render3d_enter(uint32_t generation)
{
    assert(!locked3 && prepared3 && generation==42 && !opened && !table_open);
    if (variant3==6) return -EBUSY;
    locked3=1; return 0;
}
void fbdev_render3d_leave(void) { assert(locked3); locked3=0; }
static uint32_t read_engine3(void *ctx,uint32_t reg)
{
    (void)ctx;(void)reg;engine_reads3++;assert(locked3 && !opened && !table_open);
    /* fx-3dquar variant 10: a readable, idle register file (64 free FIFO
     * entries, caches idle) that draws nothing: the minimum completes and
     * restores, then its pixels differ. */
    if (variant3==10) return reg==0x0e40 ? 64u : 0u;
    return UINT32_MAX;
}
static void write_engine3(void *ctx,uint32_t reg,uint32_t value)
{ (void)ctx;(void)reg;(void)value;assert(locked3);stores3++; }
static void drain_engine3(void *ctx) { (void)ctx; }
static uint64_t bgqual_clock3;
static uint64_t clock_engine3(void *ctx) { (void)ctx;return bgqual_clock3; }
static int delay_engine3(void *ctx,uint32_t us) { (void)ctx;(void)us;return 0; }
int radeon_engine_idle(struct radeon_engine *s)
{
    /* Variant 10's idle register file proves idle like engine.c does. */
    if (variant3==10 && s->active && !s->quarantined) s->cpu_safe=true;
    return s->cpu_safe ? 0 : -EIO;
}
void radeon_engine_quarantine(struct radeon_engine *s,const char *reason)
{ s->active=false;s->quarantined=true;s->cpu_safe=false;s->reason=reason; }
#define BGQUAL_CLOCK bgqual_clock3
#define BGQUAL_LOCKED locked3
#define BGQUAL_WRITES packets3
#include "render3d_bgqual_fixture.h"
extern void radeon3d_desktop_presented(uint32_t);
int main(int argc,char **argv)
{
    radeon3d_precision_gate=true; /* fx-trust-hw: the variants test the oracle */
    assert(argc==2); variant3=(unsigned)atoi(argv[1]); reset();
    g_boot.display.vram_bytes=16*1024*1024;
    if (getenv("CIUKI_TEST_LARGE_SCANOUT")) {
        fb3.width=640; fb3.height=480; fb3.pitch=2560; fb3.size=640*480*4;
        g_boot.display.mode_count=1;
        g_boot.display.modes[0]=(struct ciuki_boot_display_mode){.width=800,.height=600,.bpp=32,.pitch=3200,.linear=1};
        assert(render3d_scanout_bytes(&fb3)==((800*600*4+4095u)&~4095u));
    }
    strcpy(g_boot.options,variant3==0 ? "x3d=probe 3d=probeX" : "3d=probe");
    engine3=(struct radeon_engine){.group=&group3,.group_id=RADEON_R100,.active=true,.cpu_safe=true,
        .local_bytes=16*1024*1024,.cursor_offset=0xfff000,
        .io={.read=read_engine3,.write=write_engine3,.now=clock_engine3,
            .drain=drain_engine3,.delay=delay_engine3}};
    if (variant3==1) engine3.cursor_offset=0x301000;
    if (variant3==2) put(THREE_KEY,"accel=attempt\n");
    if (variant3==5) fail_step=5; /* commit cut */
    if (variant3==11) fail_step=6; /* committed BEGIN, failed close */
    if (variant3==14) volume.readonly=true;
    if (variant3==8) pci3.bar[0]|=4; /* unsupported 64-bit BAR, no sizing */
    if (variant3!=3) radeon3d_bind_vfs(&storage);
    radeon3d_boot_diagnostic(&engine3,&fb3);
    bgqual_drain(radeon3d_desktop_presented,42);
    unsigned previous_logs=logs3; radeon3d_boot_diagnostic(&engine3,&fb3); assert(logs3==previous_logs);
    assert(!locked3 && !prepared3 && !engine3.render3d_qualified);
    if (variant3==2 || variant3==5 || variant3==11 || variant3==14) {
        assert(marker_notes3 && engine_reads3 && claimed3==1);
        assert(!strstr(result3,"reason=marker_clear") && !strstr(result3,"reason=retained_marker"));
        for (unsigned i=0;i<allocations_count3;i++) free(allocations3[i]);
        puts("PASS marker persistence is diagnostic; the GPU result decides admission"); return 0;
    }
    if (claimed3) assert(reserves3==1);
    assert(!packets3); /* every variant stops before the first vertex command */
    if (bgqual_test) {
        assert(!strcmp(bgqual_test,"stale") && !claimed3 && !commits && !quarantined3);
        for (unsigned i=0;i<allocations_count3;i++) free(allocations3[i]);
        puts("PASS Radeon queued old generation refused before first write"); return 0;
    }
    if (variant3==0) assert(!logs3 && !claimed3 && !commits);
    else if (variant3==1 || variant3==3 || variant3==8 || variant3==12 || variant3==13) assert(!claimed3 && !commits && !stores3);
    else if (variant3==7) {
        /* fx-3dquar uncontained: state reading all ones gives no idle proof,
         * so the 2D engine is charged, the claim quarantined, the marker kept. */
        assert(engine3.quarantined && !engine3.active && quarantined3==1 && !released3 && size_of(THREE_KEY)==14 && !stores3);
        assert(strstr(result3,"result=failed") && strstr(result3,"marker=retained contained=0 accel2d=0"));
    } else if (variant3==10) {
        /* fx-3dquar contained: a restored, idle engine with wrong pixels
         * refuses 3D only; 2D kept, claim released, marker cleared. */
        assert(!engine3.quarantined && engine3.active && engine3.cpu_safe && claimed3==1 && released3==1 &&
            !quarantined3 && !size_of(THREE_KEY) && stores3);
        assert(strstr(result3,"result=refused reason=engine_probe") && strstr(result3,"marker=clear contained=1 accel2d=1"));
    }
    else {
        assert(claimed3==1 && released3==1 && !quarantined3 && !stores3);
        if (variant3==2) assert(size_of(THREE_KEY)==14 && !commits && !truncates);
        if (variant3==6) assert(!size_of(THREE_KEY) && commits==2 && truncates==1);
        if (variant3==11) assert(size_of(THREE_KEY)==14 && commits==1 && !truncates);
    }
    if (variant3==2) {
        /* Same production descriptor policy: an explicit retry clears only
         * this device's 2D and 3D attempt files, retaining another key. */
        static const struct display_driver declaration={.id="radeon2d",
            .attempt_files={LEGACY_LEAF,"accel-3d-radeon-1002-%04x.cfg"}};
        static const char other[]="C:/system/settings/accel-3d-radeon-1002-8a22.cfg";
        put(other,"accel=attempt\n"); put(DISPLAY_RETRY_PATH,"driver=radeon2d\npci=1002:5159\n");
        bool retained=true; retry_mode=true;
        assert(!display_attempt_prepare(&storage,&declaration,&pci3,false,&retained));
        assert(!retained && !size_of(THREE_KEY) && size_of(other)==14);
    }
    if (!engine3.quarantined) assert(!page_bytes3);
    /* fx-kmod K2 (KM10.5): the real exit release. A quarantined claim (variant 7) keeps the window
     * (the module stays loaded, KM10.4); a settled qualification left no claim or alias, so the
     * window this load reserved goes back once, then nothing. */
    radeon3d_module_release();
    assert(window_releases3==(variant3==7 ? 0u : reserves3) && reserves3<=1);
    radeon3d_module_release();
    assert(window_releases3==(variant3==7 ? 0u : reserves3));
    /* Destroy the emulated device/boot, then free all retained allocations.
     * This is fixture teardown, not a production quarantine-release path. */
    for (unsigned i=0;i<allocations_count3;i++) free(allocations3[i]);
    assert(takeovers3==offers3);   /* fx-q3exit round 2: every takeover offer consumed by the owner's exact claim */
    printf("owner marker/claim pre-write variant %u PASS\n",variant3); return 0;
}
