/* Execute the physical owner's actual ring/fence/cache/watchdog paths.
 * The 2D pixel engine is separately exercised by intel_legacy_video_test.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/i810/i8103d_owner.c"
/* fx-trust-hw: defined by i8103d.c in the kernel; this fixture links only the owner. */
bool i8103d_precision_gate;
/* fx-intelops round 4 item 3: the live i810 DRM module (drm_owner.c) as a
 * model: its DRM lock for the kernel context, whether its LP ring is up. */
static struct { int refuse; bool live_ring, held; unsigned begins, ends; uint32_t budget; } drm_module;
int i810_drm_exclusive_begin(uint32_t budget_us)
{
    assert(!drm_module.held); drm_module.begins++; drm_module.budget=budget_us;
    if (drm_module.refuse) return drm_module.refuse;
    drm_module.held=true; return 0;
}
bool i810_drm_exclusive_ring(void) { return drm_module.held && drm_module.live_ring; }
void i810_drm_exclusive_end(void) { assert(drm_module.held); drm_module.held=false; drm_module.ends++; }
static uint32_t registers[0x80000/4];
static struct i810_engine test_engine;
static struct fb_device framebuffer;
static unsigned publications,register_writes,memory_claims,depth,steps,stop_clock,hang_ring,check_calls;
static uint64_t ticks;
static uint32_t read_reg(void *ctx,unsigned width,uint32_t reg)
{ (void)ctx; assert(width==16 || width==32); assert(reg<sizeof(registers)); return registers[reg/4]; }
static void write_reg(void *ctx,unsigned width,uint32_t reg,uint32_t value)
{
    (void)ctx; assert(width==32 && reg<sizeof(registers));
    assert((reg>=LRING && reg<=LRING+12) || reg==IRING+12 || reg==HWS_PGA || (reg>=FENCE && reg<FENCE+32));
    register_writes++;
    registers[reg/4]=value;
    if (reg==LRING && (registers[(LRING+12)/4]&1u) && !hang_ring) {
        assert(publications && registers[HWS_PGA/4]==backing+73728u); registers[(LRING+4)/4]=value;
    }
}
static uint64_t read_clock(void *ctx) { (void)ctx; steps++; if (!stop_clock) ticks+=100; return ticks; }
static void drain(void *ctx) { (void)ctx; }
uint32_t video_read(struct video_native *s,unsigned width,uint32_t reg) { return s->io.read(s->io.ctx,width,reg); }
void video_write(struct video_native *s,unsigned width,uint32_t reg,uint32_t value) { s->io.write(s->io.ctx,width,reg,value); }
int video_sync(void *ctx)
{
    struct video_native *s=ctx;
    assert(registers[IRING/4]==registers[(IRING+4)/4]); s->cpu_safe=true; return 0;
}
int video_fault(struct video_native *s,const char *why,int e)
{ (void)why; s->quarantined=true; s->ready=s->cpu_safe=false; return e; }
int video_probe_pixels(void *ctx) { assert(ctx==&test_engine.native && !borrowed); check_calls++; return 0; }
const struct fb_device *fbdev_get(void) { return &framebuffer; }
int fbdev_render3d_enter(uint32_t generation) { assert(generation==9 && !depth); depth++; return 0; }
void fbdev_render3d_leave(void) { assert(depth==1); depth--; }
bool registry_valid(int handle,gen_t generation) { (void)handle; (void)generation; return true; }
bool video_disjoint(uint32_t a,uint32_t bytes,uint32_t b,uint32_t other)
{ return (uint64_t)a+bytes<=b || (uint64_t)b+other<=a; }
void i810_dma_publish(void) { publications++; }
void render3d_device_lost(struct render3d_service *s) { s->admission=false; }
void *(kmalloc)(size_t bytes) { return bytes>KHEAP_MAX_REQUEST ? 0 : malloc(bytes); }
void kfree(void *p) { free(p); }
struct ciuki_boot_info g_boot;
uint32_t pmm_free_count(void) { return 10000; }
uint32_t pmm_total_usable(void) { return 20000; }
#define BGQUAL_CLOCK ticks
#define BGQUAL_LOCKED depth
#define BGQUAL_WRITES register_writes
#include "render3d_bgqual_fixture.h"
static unsigned bgqual_markers,bgqual_clears,bgqual_pages;
static struct pci_func bgqual_pci={.vendor=0x8086,.device=0x1132,.bar={0x10000000,0x20000000}};
const struct pci_func *display_driver_owner(void) { return &bgqual_pci; }
static void bgqual_observe(const char *line);
static char result_line[512];
void klog(const char *format,...) {
    assert(!depth); char line[512]; va_list ap; va_start(ap,format);
    vsnprintf(line,sizeof(line),format,ap); va_end(ap); bgqual_observe(line);
    if (strstr(line,"[3d] probe result=")) strcpy(result_line,line);
}
int fbdev_render3d_prepare(uint32_t gen) { assert(gen==9 && !depth); return 0; }
void fbdev_render3d_prepared(void) { assert(!depth); }
void *desktop_buffer_alloc(uint32_t bytes,enum mm_owner owner)
{ assert(owner==MM_IO_REQUEST && !depth); bgqual_pages++; return malloc(bytes); }
void desktop_buffer_free(void *data,uint32_t bytes,enum mm_owner owner)
{ (void)bytes; assert(owner==MM_IO_REQUEST && bgqual_pages && !depth); bgqual_pages--; free(data); }
bool i810_gtt_region(struct i810_engine *e,uint32_t first,uint32_t bytes,uint32_t *physical)
{ assert(e==&test_engine && first && bytes); *physical=0x800000; return true; }
bool video_claim(struct video_native *s,uint32_t first,uint32_t bytes)
{ assert(s==&test_engine.native && first && bytes); memory_claims++; return true; }
void *video_map(struct video_native *s,enum res_type type,uint32_t first,uint32_t bytes)
{
    assert(s==&test_engine.native && type==RES_MMIO && first && bytes);
    free((void *)aperture); aperture=calloc(1,bytes); return (void *)aperture;
}
int i8103d_image_layout(const struct render3d_resource *r,struct i8103d_image *image)
{ assert(r); *image=(struct i8103d_image){.reserved=65536}; return 0; }
const struct render3d_backend *i8103d_backend(void)
{ static const struct render3d_backend backend={0}; return &backend; }
int display_attempt_marker(struct vfs *v,const char *key,uint16_t vendor,uint16_t id,
                           const char *legacy,bool clear,bool *previous,const char *diagnostic)
{
    assert(v && !strcmp(key,"3d-i810") && vendor==0x8086 && id==0x1132 && !legacy && !diagnostic);
    assert(bgqual_running && bgqual_scope && !depth && !borrowed);
    if (clear) bgqual_clears++; else { bgqual_markers++; *previous=false; }
    return 0;
}
/* This seam tests scheduling/allocation/marker glue; the separate real
 * packet/runtime suites test the hardware transactions. */
int i8103d_probe(struct i8103d_device *d,const struct render3d_host *host)
{
    assert(bgqual_running && bgqual_markers==1);
    int e=0;
    for (unsigned gate=1;gate<=3 && !e;gate++) {
        e=r3d_probe_gate(d->qualification,gate==1 ? "Q1" : gate==2 ? "Q2" : "Q3");
        if (e) break;
        void *scratch=host->alloc(host->ctx,8192);
        if (!scratch) { e=r3d_probe_check(d->qualification); assert(e==-ETIMEDOUT); break; }
        assert(bgqual_pages==1);
        register_writes++; /* a completed, restored scene in this orchestration seam */
        e=r3d_probe_checkpoint(d->qualification);
        host->free(host->ctx,scratch);
    }
    /* fx-3dquar seam: the runtime suite decides containment; here the owner
     * must turn a contained refusal into a cleared marker with 2D kept, and
     * a charged failure into a retained marker. */
    const char *fault=getenv("CIUKI_I810_FAULT");
    if (!e && fault && !strcmp(fault,"contained")) { d->refused=d->contained=true; e=-EIO; }
    if (!e && fault && !strcmp(fault,"charged")) {
        d->lost=true; (void)video_fault(&test_engine.native,"render3d_unproved",-EIO); e=-EIO;
    }
    d->qualified=!e; return e;
}
static int common_idle(struct video_native *s)
{ (void)s; return registers[PGTBL_ER/4] ? -EIO : (registers[INSTDONE/4]&0x7b)==0x7b ? 0 : -EAGAIN; }
static struct i8103d_device test_device;
static void setup(void)
{
    memset(registers,0,sizeof(registers)); memset(&test_engine,0,sizeof(test_engine));
    engine=&test_engine;
    framebuffer=(struct fb_device){.generation=9,.phys=0x10000000,.mapped=(void *)0x1234};
    test_engine.native=(struct video_native){.fb=framebuffer,.ready=true,.cpu_safe=true,
        .io={.read=read_reg,.write=write_reg,.now=read_clock,.drain=drain},.idle=common_idle};
    test_engine.ring=(void *)calloc(1,65536); assert(test_engine.ring);
    test_engine.ring_bytes=65536; test_engine.ring_started=true; test_engine.dma_phys=0x1800000; test_engine.aperture_bytes=64u<<20;
    test_engine.gtt_first=16000;
    device=&test_device; /* fx-bootmap: the owner's state is a pointer */
    *device=(struct i8103d_device){.generation=9,.heap={{0x200000,0x400000},0x500000,0x1132}};
    root=0x700001; backing=0x800000;
    reservation_first=0x1ec000; reservation_bytes=device->heap.range.bytes+81920;
    registers[INSTDONE/4]=0x7b; registers[PGTBL_CTL/4]=root; registers[HWS_PGA/4]=0x12345000; registers[(IRING+12)/4]=0xf001;
    for (unsigned i=0;i<reservation_bytes/4096;i++)
        registers[(GTT+reservation_first/1024+i*4)/4]=(backing+i*4096)|1;
    aperture=calloc(1,reservation_bytes); assert(aperture);
    borrowed=false; transport_error=0; ticks=0;
    publications=register_writes=memory_claims=steps=hang_ring=check_calls=0;
}
static void dispose(void) { free((void *)aperture); aperture=0; free((void *)test_engine.ring); }
int main(int argc,char **argv)
{
    setvbuf(stdout,0,_IONBF,0);
    i8103d_precision_gate=true; /* fx-trust-hw: the cases test the oracle */
    if (argc>1) {
        (void)argv;
        setup(); stop_clock=1;
        strcpy(g_boot.options,"3d=probe");
        test_engine.native.fb.width=test_engine.native.fb.height=64;
        test_engine.native.fb.size=65536;
        i8103d_bind_vfs((struct vfs *)(uintptr_t)1);
        i8103d_boot_diagnostic(&test_engine);
        assert(!memory_claims && !register_writes && !bgqual_markers);
        bgqual_drain(i8103d_desktop_presented,9);
        const char *fault=getenv("CIUKI_I810_FAULT");
        if (bgqual_test && !strcmp(bgqual_test,"stale")) assert(!bgqual_markers && !memory_claims);
        else if (fault && !strcmp(fault,"contained")) {
            assert(bgqual_markers==1 && bgqual_clears==1 && !device->lost && !test_engine.native.quarantined);
            assert(strstr(result_line,"result=refused") && strstr(result_line,"contained=1 accel2d=1"));
        } else if (fault && !strcmp(fault,"charged")) {
            assert(bgqual_markers==1 && !bgqual_clears && device->lost && test_engine.native.quarantined);
            assert(strstr(result_line,"result=failed") && strstr(result_line,"contained=0 accel2d=0"));
        } else {
            assert(bgqual_markers==1 && bgqual_clears==1 && memory_claims==1 && !bgqual_pages);
            assert(device->qualified==(!bgqual_jumped || !bgqual_test) && !device->lost && !test_engine.native.quarantined);
        }
        if (!fault || strcmp(fault,"charged")) {
            /* fx-kmod K2 (KM10.5): INTEL.CKM's real exit release (i8103d_module_release) after the
             * background qualification ended. The state record moves to a kpages run, as the
             * production qualification takes it; the fixture's aperture is its own allocation. */
            assert(!bg.control.active);
            struct i8103d_device *held=kpages_alloc(sizeof(*held)); assert(held);
            *held=*device; device=held;
            borrowed=true; i8103d_module_release(); assert(device==held && engine);   /* a borrowed ring keeps it */
            borrowed=false; device->locked=true; i8103d_module_release(); assert(device==held);
            device->locked=false;
            void *own=(void *)aperture;
            i8103d_module_release(); assert(!device && !engine && !aperture);           /* given back once */
            i8103d_module_release(); assert(!device);                                  /* nothing left */
            aperture=own;
        }
        dispose(); puts("PASS i810 background owner, page-backed scratch, bounded restored refusal and stale mode"); return 0;
    }
    static const uint32_t flush[]={0x02000001,0x03800000};
    setup(); stop_clock=1;
    struct pci_func pci={.bar={0x10000000,0x20000000}};
    assert(backing_safe(&test_engine,&pci,reservation_bytes));
    uint32_t original=backing;
    backing=framebuffer.phys+0x200000; assert(!backing_safe(&test_engine,&pci,reservation_bytes));
    backing=test_engine.dma_phys; assert(!backing_safe(&test_engine,&pci,reservation_bytes));
    backing=pci.bar[1]; assert(!backing_safe(&test_engine,&pci,reservation_bytes));
    backing=0x40000000; assert(!backing_safe(&test_engine,&pci,reservation_bytes));
    backing=original;
    assert(!enter(0,9) && !begin(0));
    assert(registers[(LRING+8)/4]==reservation_first+4096u);
    assert(!(registers[(IRING+12)/4]&1) && registers[(LRING+12)/4]==0xf001);
    assert(!fence(0,0,0x200031));
    unsigned before=register_writes;
    assert(fence(0,3,0x200031)==-EIO && register_writes==before);
    assert(fence(0,0,0x200033)==-EINVAL && register_writes==before);
    write_memory(0,device->heap.range.first,0x1234,2);
    assert(read_memory(0,device->heap.range.first,2)==0x1234);
    assert(!submit(0,flush,2) && publications==1);
    assert(!finish(0,flush,2) && !borrowed && publications==2);
    assert(registers[(IRING+12)/4]==0xf001 && registers[HWS_PGA/4]==0x12345000);
    for (unsigned i=0;i<4;i++) assert(!registers[(LRING+i*4)/4]);
    for (unsigned i=0;i<8;i++) assert(!registers[(FENCE+i*4)/4]);
    for (unsigned i=0;i<65536;i++) assert(!test_engine.ring[i]);
    assert(!check2d(0) && check_calls==1); leave(0); assert(!depth);
    assert(drm_module.begins==1 && drm_module.ends==1 && !drm_module.held && drm_module.budget==VIDEO_WAIT_US);
    /* A client keeps the module's DRM lock: the borrow is refused untouched. */
    drm_module.refuse=-EBUSY; before=register_writes;
    assert(!enter(0,9) && begin(0)==-EBUSY && register_writes==before && !borrowed);
    assert(!finish(0,flush,2) && drm_module.ends==1 && !drm_module.held); leave(0);
    drm_module.refuse=-EIO;
    assert(!enter(0,9) && begin(0)==-EIO && !finish(0,flush,2) && !drm_module.held); leave(0);
    drm_module.refuse=0;
    /* The module's LP ring is enabled: refused unless it is the module's,
     * drained under its lock; then saved and restored exactly. */
    static const uint32_t module_ring[4]={0x40,0x40,0x200000,0x1f001};
    for (unsigned i=0;i<4;i++) registers[(LRING+i*4)/4]=module_ring[i];
    assert(!enter(0,9) && begin(0)==-EIO && !borrowed && register_writes==before);
    assert(!finish(0,flush,2) && !drm_module.held); leave(0);
    drm_module.live_ring=true;
    assert(!enter(0,9) && !begin(0) && borrowed && drm_module.held);
    assert(registers[(LRING+8)/4]==reservation_first+4096u && registers[(LRING+12)/4]==0xf001);
    assert(!submit(0,flush,2) && !finish(0,flush,2) && !drm_module.held && drm_module.ends==3);
    for (unsigned i=0;i<4;i++) assert(registers[(LRING+i*4)/4]==module_ring[i]);
    leave(0);
    for (unsigned i=0;i<4;i++) registers[(LRING+i*4)/4]=0;
    drm_module.live_ring=false;
    before=register_writes;
    registers[(GTT+device->heap.range.first/1024)/4]^=0x1000;
    assert(enter(0,9)==-EIO && !depth && register_writes==before);
    dispose();
    for (unsigned frozen=0;frozen<2;frozen++) {
        setup(); stop_clock=frozen;
        assert(!enter(0,9) && !begin(0)); hang_ring=1;
        assert(submit(0,flush,2)==-ETIMEDOUT);
        assert(steps<5000 && finish(0,flush,2)==-EIO && borrowed);
        assert(drm_module.held);                  /* an unproved writer keeps the module excluded */
        drm_module.held=false; drm_excluded=false;
        assert(i8103d_owner_stop(engine)==-EIO);
        assert(check2d(0)==-EIO && !check_calls);
        leave(0); dispose();
    }
    puts("i810 physical owner: exact GTT-relative LP ring, high/low exclusion, ordered cache publication, fence/register restore, alias refusal, wall/frozen watchdog, retained backing on unproved writer PASS");
    return 0;
}
