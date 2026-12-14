#include "boot_buffers_fixture.h"
/* Production registry and family adapter, fake PCI/MMIO/VFS boundaries.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/registry.h>
#include "../../src/kernel/drivers/video/rage128/driver.c"
#include "../../src/kernel/drivers/video/registry.c"
#include "../../src/kernel/drivers/video/rage128/module.c"   /* fx-kmod K2: RAGE128.CKM's records */
#include "kmod_family_fixture.h"
#include "folder_fixture.h" /* fx-folderids: layout fact + expected folder paths, both layouts */
/* The included kernel uses Ciuki's ABI constants; the host mmap constants
 * come after it (as fbdev_test.c does). */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <sys/mman.h>
#pragma clang diagnostic pop
#include <stdarg.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while (0)
const struct display_driver s3savage_driver={0};
struct ciuki_boot_info g_boot;
bool g_cpu_tsc;
uint64_t g_tsc_per_ms;
volatile uint64_t g_ticks;
static struct resource resources[128];
static unsigned resource_count, pci_total, claims, maps, revokes, probes, commits, closes, writes, checks;
static unsigned marker_size, failures, groups;
static bool exclusive, cursor_unavailable;
static struct pci_func gpu;
static struct fb_device fb;
static uint32_t mmio[R128_MMIO_BYTES/4];
static uint8_t cursor_page[R128_PORT_TAIL_BYTES], vga_page[65536], screen[32*128];
static struct vfs filesystem;
static struct fat_volume volume;
static char marker_text[128];
static int marker_error;
static bool short_write;
unsigned pci_count(void) { return pci_total; }
const struct pci_func *pci_get(unsigned i) { return i<pci_total ? &gpu : NULL; }
const struct fb_device *fbdev_get(void) { return &fb; }
bool fbdev_cpu_ready(void) { return engine.cpu_safe; }
unsigned fbdev_native_capabilities(void) { return engine.ops.capabilities ? engine.ops.capabilities(&engine) : 0; }
void framebuffer_write_drain(void) { }
int udelay(uint32_t us){(void)us;return 0;}
void kpreempt_point(void){}
static char last_log[512];
void klog(const char *fmt, ...)
{
    CHECK(!exclusive);
    va_list ap; va_start(ap,fmt); vsnprintf(last_log,sizeof(last_log),fmt,ap); va_end(ap);
}
const struct resource *registry_get(unsigned i) { return i<resource_count ? &resources[i] : NULL; }
bool registry_valid(int h, gen_t generation)
{ return h>=0 && (unsigned)h<resource_count && resources[h].generation==generation && resources[h].state==RS_ACTIVE; }
int registry_claim(enum res_type type, uint32_t start, uint32_t end, const char *name, bool share)
{
    CHECK(!exclusive && (type==RES_MMIO || type==RES_PORT) && !share && start<end); claims++;
    if (failures==1 || (cursor_unavailable && !strcmp(name,"rage128-cursor"))) return -EBUSY;
    for (unsigned i=0;i<resource_count;i++)
        CHECK(type!=resources[i].type || end<=resources[i].start || start>=resources[i].end || resources[i].state==RS_RELEASED);
    CHECK(resource_count<128);
    unsigned i=resource_count++;
    resources[i]=(struct resource){type,start,end,name,100+i,RS_CLAIMED,false};
    return (int)i;
}
int registry_activate(int h, gen_t gen)
{
    CHECK(resources[h].generation==gen);
    if (failures==2) return -EIO;
    resources[h].state=RS_ACTIVE; return 0;
}
int registry_quiesce(int h, gen_t gen, registry_idle_proof_fn fn)
{
    CHECK(registry_valid(h,gen));
    resources[h].state=RS_QUIESCING;
    if (!fn(h,gen)) { resources[h].state=RS_QUARANTINED; return -EIO; }
    resources[h].state=RS_CLAIMED; return 0;
}
int registry_release(int h, uint32_t gen)
{ CHECK(resources[h].generation==gen && resources[h].state==RS_CLAIMED); resources[h].state=RS_RELEASED; return 0; }
int registry_quarantine(int h, gen_t gen)
{ CHECK(resources[h].generation==gen); resources[h].state=RS_QUARANTINED; return 0; }
static unsigned windows;
/* fx-e500cursor round 2: the aperture trap (aperture_trap.h) is the only
 * reservation above 1 MiB; PROT_NONE host pages stand for the kernel's
 * never-mapped window (a store through it ends this test). sv_map may run
 * under the presenter's exclusion, as the port's map does. */
static void *trap_window; static uint32_t trap_bytes; static unsigned trap_reserves,trap_releases;
static bool trap_fail;   /* fx-followups7 (e500cursor L2): a crowded MMIO region */
void *vmm_reserve_mmio(uint32_t size)
{
    if(size>DOS_VBE_LEGACY_BYTES){
        if(trap_fail)return NULL;
        CHECK(!trap_window);
        void *at=mmap(NULL,size,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);CHECK(at!=MAP_FAILED);
        trap_window=at;trap_bytes=size;trap_reserves++;return at;
    }
    CHECK(!exclusive);
    if(size==DOS_VBE_LEGACY_BYTES)return screen;
    if(size==65536)return vga_page;
    return windows++?cursor_page:(void *)mmio;
}
void *vmm_replace_mmio(void *window, uint32_t capacity, uint32_t phys, uint32_t bytes)
{
    (void)phys; CHECK(!exclusive && capacity==bytes && window!=trap_window); maps++;
    return failures==3 ? NULL : window;
}
void vmm_revoke_mmio(void *window, uint32_t size)
{ CHECK(window && (size==DOS_VBE_LEGACY_BYTES || size==65536 || size==R128_PORT_TAIL_BYTES || size==R128_MMIO_BYTES)); revokes++; }
/* fx-kmod K2 (KM10.5): RAGE128.CKM's exit gives each window of this load back once. */
static unsigned window_releases, mesa_releases;
static uint32_t window_released_bytes;
void vmm_release_mmio(void *window, uint32_t size)
{
    if(window && window==trap_window){CHECK(size==trap_bytes && !munmap(window,size));trap_window=NULL;trap_releases++;return;}
    CHECK(!exclusive && window && (size==DOS_VBE_LEGACY_BYTES || size==65536 || size==R128_PORT_TAIL_BYTES || size==R128_MMIO_BYTES));
    window_releases++; window_released_bytes+=size;
}
/* mesa_platform.c's own release (its aperture window) is covered by mesa_r128_platform_test.c. */
void rage128_mesa_module_release(void) { mesa_releases++; }
int fbdev_accel_probe(const struct fb_device *d, int (*fn)(void *), void *ctx)
{
    CHECK(!exclusive && d==&fb); exclusive=true; probes++;
    int e=fn(ctx);
    if (e) (void)rage128_driver.fallback(); /* real fbdev publication discipline */
    exclusive=false; return e;
}
static void file_io(void) { CHECK(!exclusive); }
int vfs_table_init(struct vfs *v, struct vfs_table *t, unsigned drive)
{ file_io(); CHECK(v==&filesystem && drive==2); t->vfs=v; return marker_error==1 ? -FS_EIO : 0; }
void vfs_table_destroy(struct vfs_table *t) { file_io(); (void)t; }
int vfs_stat(struct vfs_table *t, const char *path, struct fat_entry *entry)
{
    file_io(); (void)t; CHECK(!strcmp(path,fixture_settings(ATTEMPT_LEAF)));
    if (marker_error==2) return -FS_EIO;
    entry->size=marker_size; return marker_size ? 0 : -FS_ENOENT;
}
int vfs_open(struct vfs_table *t, const char *path, unsigned flags, enum vfs_share share, uint8_t attr)
{
    file_io(); (void)t; (void)attr; CHECK(!strcmp(path,fixture_settings(ATTEMPT_LEAF)) && flags==(VFS_WRITE|VFS_CREATE) && share==VFS_DENY_ALL);
    return marker_error==3 ? -FS_EIO : 1;
}
int vfs_write(struct vfs_table *t, int fd, const void *text, size_t size, size_t *done)
{
    file_io(); (void)t; CHECK(fd==1 && size<sizeof(marker_text)); writes++;
    memcpy(marker_text,text,size); marker_text[size]=0;
    *done=short_write ? size-1 : size;
    marker_size=(unsigned)*done;
    return marker_error==4 ? -FS_EIO : 0;
}
int vfs_commit(struct vfs_table *t, int fd)
{ file_io(); (void)t; CHECK(fd==1); commits++; return marker_error==5 ? -FS_EIO : 0; }
int vfs_close(struct vfs_table *t, int fd)
{ file_io(); (void)t; CHECK(fd==1); closes++; return marker_error==6 ? -FS_EIO : 0; }
int vfs_truncate(struct vfs_table *t, int fd, uint64_t size)
{ file_io(); (void)t; CHECK(fd==1 && !size); if (marker_error==7) return -FS_EIO; marker_size=0; return 0; }
/* The generic saved-block/presenter implementation is covered by the part A
 * suite. This boundary verifies the family's H hook selects that exact path. */
int fbdev_accel_diagnostic(struct vfs *v, uint64_t deadline, bool (*cancel)(void *), void *ctx, uint32_t *tested)
{
    CHECK(v==diagnostic_vfs && deadline>g_ticks && !cancel && !ctx); checks++;
    CHECK(!rage128_driver.attempt_begin(v));
    const struct accel_ops *ops=rage128_driver.start(&fb,NULL);
    CHECK(ops && !rage128_driver.attempt_end(v));
    CHECK(!rage128_driver.cursor_test(ops,deadline,NULL,NULL));
    *tested=3|DISPLAY_CHECK_CURSOR;
    CHECK(!ops->stop(ops->ctx));
    return 0;
}
/* DDX seam double: lifecycle/registry tests retain their existing injected
 * hangs and scalar engine proof. The real DDX runs in r128_ddx_test.c. */
static bool ddx_lease;
static unsigned ddx_starts,ddx_modes;
/* fx-e500cursor round 2: the port's view of its cursor (r128_ddx_info).
 * port_offset/port_image skew it from the tail the driver mapped; with
 * Option "SWcursor" (r128_ddx_software_cursor) the port has none. */
static bool port_open,software,software_starts;
static int32_t port_offset,port_image;
static unsigned port_crtcs=1;
void r128_ddx_software_cursor(bool on){software=on;}
void r128_ddx_info(struct r128_port_info *o)
{
    memset(o,0,sizeof(*o));
    if(!port_open)return;
    o->video_ram_kb=8192;o->hw_cursor=!software;
    if(!o->hw_cursor)return;
    o->cursor_offset=engine.cursor_offset+0x400u+(uint32_t)port_offset;   /* a row inside the 16 KiB tail */
    o->cursor_bytes=1024u*port_crtcs;
    o->cursor_image=(const volatile void *)((uintptr_t)cursor_mapping+0x400u+(uintptr_t)(intptr_t)port_offset+(uintptr_t)(intptr_t)port_image);
}
int r128_ddx_start(struct r128_engine *e,const struct xddx_pci *p,const struct xddx_services *sv,
                   const struct fb_device *f,struct r128_io io)
{
    CHECK(p->vendor==0x1002 && p->bar[2]==0xf0000000 && sv->map && sv->rom);
    ddx_starts++;port_open=true;if(software)software_starts++;
    if(software){   /* Option "SWcursor": the port maps the aperture, getting the trap (sv_map) */
        void *base=NULL;
        int m=sv->map(NULL,XDDX_MAP_FRAMEBUFFER,p->bar0,p->bar_bytes[0],&base);
        if(m)return m;
    }
    return r128_engine_init(e,f,io,cursor_mapping,e->cursor_offset);
}
void r128_ddx_close(void){ddx_lease=false;}
/* 745fa6515 (fx-hlaccel round 2 part 3): the driver tells the DDX which
 * rows its resident heap occupies, and (0,0) when it releases them. Model
 * the DDX's recording (ddx.c r128_ddx_resident_rows) without the port. */
int r128_ddx_resident_rows(struct r128_engine *s,uint32_t first,uint32_t end)
{
    if(!s || !s->active || s->quarantined)return -EOPNOTSUPP;
    CHECK(first<=end);
    s->resident_first=first;s->resident_end=end;return 0;
}
bool r128_ddx_leased(void){return ddx_lease;}
int r128_ddx_mode(const struct xddx_pci *p,const struct xddx_services *sv,unsigned w,unsigned h,unsigned bpp,unsigned pitch)
{ CHECK(p && sv && w && h && (bpp==8 || bpp==16) && pitch);ddx_modes++;ddx_lease=true;port_open=true;return 0; }
int r128_ddx_mode_end(void){ddx_lease=false;return 0;}
void *r128_arena_alloc(struct r128_arena *a,size_t n){(void)a;return calloc(1,n);}
void r128_arena_free(struct r128_arena *a,void *p){(void)a;free(p);}
int r128_port_mode_valid(uint16_t device,const struct xddx_layout *l,const struct xddx_mode *m,unsigned kb)
{(void)device;(void)kb;return l && m && m->width<=l->pitch_pixels?0:-EINVAL;}
int display_fullscreen_checkpoint(const char *phase,int count){(void)phase;(void)count;return 0;}
void *vmm_replace_framebuffer(void *window,uint32_t capacity,uint32_t phys,uint32_t bytes)
{(void)window;(void)capacity;(void)phys;(void)bytes;return screen;}
bool vmm_cache_alias_ok(uint32_t phys,uint32_t bytes,uint32_t flags)
{(void)phys;(void)bytes;(void)flags;return true;}
static void fixture(void)
{
    ddx_lease=false;ddx_starts=ddx_modes=0;
    port_open=software=false;software_starts=0;port_offset=port_image=0;port_crtcs=1;
    cursor_refused=false;cursor_pending=NULL;cursor_refusals=0;last_log[0]=0;
    engine=(struct r128_engine){.cpu_safe=true,.cursor_hidden=true,.reason="pending"};
    registers=NULL; cursor_mapping=NULL; register_window=cursor_window=NULL; engine_stop=NULL;
    register_claim=cursor_claim=vga_claim=colour_claim=mono_claim=-1;
    vga_window=vga_mapping=NULL;windows=0; persisted=blocked=fault_recorded=false;
    marker_vfs=diagnostic_vfs=NULL; bound=NULL; owner=NULL;
    memset(native_count,0,sizeof(native_count)); memset(software_count,0,sizeof(software_count));
    memset(&g_boot,0,sizeof(g_boot)); memset(resources,0,sizeof(resources));
    memset(&filesystem,0,sizeof(filesystem)); memset(&volume,0,sizeof(volume));
    memset(mmio,0,sizeof(mmio));
    fb=(struct fb_device){.width=32,.height=32,.pitch=128,.size=sizeof(screen),.phys=0xe0000000,
        .mapped=screen,.present=true,.bpp=32,.red_size=8,.red_pos=16,.green_size=8,.green_pos=8,
        .blue_size=8,.handle=0,.generation=42};
    resources[0]=(struct resource){RES_MMIO,fb.phys,fb.phys+fb.size,"fbdev",42,RS_ACTIVE,false};
    resource_count=1; pci_total=1; claims=maps=revokes=probes=commits=closes=writes=checks=0;
    marker_size=failures=0; marker_error=0; short_write=cursor_unavailable=false;
    gpu=(struct pci_func){.vendor=0x1002,.device=0x5046,.class_code=3,.command=2,
        .bar={fb.phys|8,0,0xf0000000}};
    g_boot.display.vram_bytes=8*1024*1024;
    volume.mounted=true; filesystem.volumes[2]=&volume;
    mmio[0xf8/4]=g_boot.display.vram_bytes;
    mmio[0x50/4]=0x03000600; mmio[0x22c/4]=4;
    mmio[0x200/4]=3<<16; mmio[0x208/4]=31<<16; mmio[0x1740/4]=64;
    g_ticks=0; g_cpu_tsc=false;
}
static const struct accel_ops *activate(void)
{
    CHECK(display_driver_bind(&fb)==&rage128_driver);
    CHECK(rage128_driver.eligible(&fb));
    CHECK(!rage128_driver.attempt_begin(&filesystem));
    CHECK(marker_size && commits==1 && closes==1);
    CHECK(strstr(marker_text,"driver=rage128\npci=1002:5046\n"));
    const struct accel_ops *ops=rage128_driver.start(&fb,NULL);
    CHECK(ops && probes==1 && ddx_starts==1+software_starts && !engine.submitted);   /* + the SWcursor restart */
    CHECK(!rage128_driver.attempt_end(&filesystem) && !marker_size);
    return ops;
}
static void discovery(void)
{
    fixture();
    unsigned table_count=rage128_driver.match_count;
    CHECK(table_count==47 && rage128_driver.modes);
    for (unsigned i=0;i<table_count;i++) {
        gpu.device=rage128_driver.matches[i].device;
        CHECK(display_driver_bind(&fb)==&rage128_driver && rage128_driver.eligible(&fb));
    }
    gpu.device=0x5159; CHECK(!display_driver_bind(&fb)); /* separate Radeon family */
    gpu.device=0x4c4d; CHECK(!display_driver_bind(&fb)); /* separate Mach64 family */
    CHECK(!claims && !maps && !probes && !writes);
    fixture(); gpu.bar[0]=fb.phys+0x10000; CHECK(!display_driver_bind(&fb));
    fixture(); pci_total=2; CHECK(!display_driver_bind(&fb));
    fixture(); resources[0].generation++; CHECK(!display_driver_bind(&fb));
    fixture(); resources[0].end--; CHECK(!display_driver_bind(&fb));
    fixture(); gpu.command=0; CHECK(!display_driver_bind(&fb));
    fixture(); gpu.bar[2]|=4; CHECK(!rage128_driver.eligible(&fb));
    fixture(); gpu.bar[2]=fb.phys; CHECK(!rage128_driver.eligible(&fb));
    fixture(); g_boot.e820_count=1;
    g_boot.e820[0]=(struct ciuki_e820){.base=0xf0000000,.length=0x4000,.type=CBI_E820_RAM};
    CHECK(!rage128_driver.eligible(&fb));
    fixture(); fb.bpp=24; CHECK(!rage128_driver.eligible(&fb));
    fixture(); g_boot.flags=CBI_F_SAFE_MODE; CHECK(!rage128_driver.eligible(&fb));
    CHECK(rage128_driver.attempt_begin(&filesystem)==-EOPNOTSUPP && !writes && !claims);
    fixture(); memcpy(g_boot.options,"accel=0",8); CHECK(!rage128_driver.eligible(&fb));
    CHECK(rage128_driver.attempt_begin(&filesystem)==-EOPNOTSUPP && !writes && !claims);
    groups++;
}
static void lifecycle(void)
{
    fixture(); const struct accel_ops *ops=activate(); CHECK(ops->capabilities(ops->ctx)==3);
    struct ciuki_display_engine_info info;
    display_driver_refresh(); display_driver_info(&info);
    CHECK(info.kind==CIUKI_ENGINE_NATIVE && info.ready && !info.native_used && info.cpu_ready);
    CHECK(!strcmp(info.driver_id,"rage128") && !strcmp(info.display_name,rage128_driver.name));
    display_driver_count(CIUKI_ENGINE_FILL,true); display_driver_info(&info); CHECK(info.native_used);
    CHECK(!ops->stop(ops->ctx) && revokes==3 && !registers && !cursor_mapping);
    CHECK(resources[1].state==RS_RELEASED && resources[2].state==RS_RELEASED);
    CHECK(!rage128_driver.attempt_begin(&filesystem));
    ops=rage128_driver.start(&fb,NULL); CHECK(ops); CHECK(!rage128_driver.attempt_end(&filesystem));
    CHECK(!ops->stop(ops->ctx));
    fixture(); cursor_unavailable=true;CHECK(display_driver_bind(&fb));CHECK(!rage128_driver.attempt_begin(&filesystem));
    CHECK(!rage128_driver.start(&fb,NULL));CHECK(!registers && !cursor_mapping);
    groups++;
}
static void marker_failures(void)
{
    for (int failure=1;failure<=6;failure++) {
        fixture(); CHECK(display_driver_bind(&fb)); marker_error=failure;
        CHECK(rage128_driver.attempt_begin(&filesystem)<0 && blocked && !claims && !maps);
        CHECK(!rage128_driver.start(&fb,NULL));
    }
    fixture(); CHECK(display_driver_bind(&fb)); short_write=true;
    CHECK(rage128_driver.attempt_begin(&filesystem)<0 && blocked && !claims);
    fixture(); marker_size=42; CHECK(display_driver_bind(&fb));
    CHECK(rage128_driver.attempt_begin(&filesystem)<0 && marker_size==42 && !writes);
    fixture(); volume.readonly=true; CHECK(display_driver_bind(&fb));
    CHECK(rage128_driver.attempt_begin(&filesystem)<0 && !claims);
    fixture(); const struct accel_ops *ops=activate();
    /* A clear failure is handled by the generic registry's stop/quarantine
     * policy; driver itself neither drops a guard nor clears a retained file. */
    persisted=true; marker_size=32; marker_error=7;
    CHECK(rage128_driver.attempt_end(&filesystem)<0 && marker_size==32);
    CHECK(!ops->stop(ops->ctx)); rage128_driver.quarantine("marker_clear_failed");
    CHECK(engine.quarantined && engine.cpu_safe);
    groups++;
}
static void setup_failures(void)
{
    for (unsigned failure=1;failure<=3;failure++) {
        fixture(); CHECK(display_driver_bind(&fb)); CHECK(!rage128_driver.attempt_begin(&filesystem));
        failures=failure;
        CHECK(!rage128_driver.start(&fb,NULL)); CHECK(!rage128_driver.fallback());
        CHECK(register_claim<0 && cursor_claim<0 && !engine.touched && engine.cpu_safe);
        CHECK(marker_size);
    }
    fixture(); CHECK(display_driver_bind(&fb)); CHECK(!rage128_driver.attempt_begin(&filesystem));
    mmio[0x224/4]=16;
    CHECK(!rage128_driver.start(&fb,NULL) && !rage128_driver.fallback());
    CHECK(!engine.touched && register_claim<0 && engine.cpu_safe);
    fixture(); CHECK(display_driver_bind(&fb)); CHECK(!rage128_driver.attempt_begin(&filesystem));
    mmio[0x1740/4]=0;
    CHECK(!rage128_driver.start(&fb,NULL));
    const struct accel_ops *guard=rage128_driver.fallback();
    CHECK(guard && !guard->cpu_ready(guard->ctx) && engine.quarantined && registers);
    CHECK(guard->stop(guard->ctx)<0 && register_claim>=0 && marker_size);
    mmio[0x1740/4]=64;
    guard=rage128_driver.fallback(); CHECK(guard->cpu_ready(guard->ctx));
    CHECK(!guard->stop(guard->ctx) && register_claim<0 && !registers);
    groups++;
}
static void quarantine_and_check(void)
{
    fixture(); const struct accel_ops *ops=activate();
    mmio[0x1740/4]=0;
    struct fb_rect r={0,0,2,2};
    CHECK(ops->copy_rect(ops->ctx,&r,1,1)==-ETIMEDOUT);
    CHECK(engine.quarantined && !engine.submitted && !engine.cpu_safe && !ops->capabilities(ops->ctx));
    CHECK(!rage128_driver.start(&fb,NULL));
    CHECK(rage128_driver.fallback()==ops && !ops->cpu_ready(ops->ctx));
    rage128_driver.record(); CHECK(marker_size && fault_recorded);
    mmio[0x1740/4]=64; CHECK(rage128_driver.fallback()==ops && ops->cpu_ready(ops->ctx));
    CHECK(!ops->stop(ops->ctx)); CHECK(!rage128_driver.eligible(&fb));
    fixture(); ops=activate(); fb.generation++;
    CHECK(ops->fill_rect(ops->ctx,&r,0)==-EIO && !engine.cpu_safe && register_claim>=0);
    CHECK(ops->stop(ops->ctx)<0); /* lease pinned on stale mode, never CPU fallback */
    fixture(); g_boot.flags=CBI_F_HW_CHECK; CHECK(display_driver_bind(&fb));
    bool retained=false; CHECK(!rage128_driver.check_begin(&filesystem,&retained) && !retained);
    struct display_selftest_result result;
    CHECK(!rage128_driver.selftest(100,NULL,NULL,&result));
    CHECK(result.passed==1 && result.first==0 && result.restored && checks==1 && !marker_size);
    CHECK(!rage128_driver.attempt_end(&filesystem));
    fixture(); g_boot.flags=CBI_F_HW_CHECK; marker_size=27; CHECK(display_driver_bind(&fb));
    CHECK(rage128_driver.check_begin(&filesystem,&retained)<0 && retained && marker_size==27 && !writes && !claims);
    groups++;
}
static void native_modes(void)
{
    fixture();fb.size=DOS_VBE_LEGACY_BYTES;resources[0].end=fb.phys+fb.size;
    const struct display_mode_provider *p=rage128_driver.modes;
    CHECK(p->supported(&fb,0x111));CHECK(!p->supported(&fb,0xffff));
    CHECK(!p->prepare(&fb,0x111));resources[0].state=RS_QUIESCING;
    CHECK(!p->begin(0x111));CHECK(ddx_lease && ddx_modes==1);
    struct display_lfb lfb;CHECK(!p->lfb(&lfb) && lfb.width==640 && lfb.bpp==16);
    CHECK(!p->set_mode(0x114));CHECK(ddx_modes==2);
    struct fb_device published;CHECK(!p->publish(&published));CHECK(published.width==800 && !registers);
    /* fx-modeseam: after its publish the session moves in place to the
     * program's next mode (the kernel's authenticated replacement) once
     * fbdev has committed the published frame and leased it back for the
     * next change (fbdev_change_commit, fbdev_change_begin). Before that
     * commit, on a frame fbdev moved elsewhere, or on a frame not leased
     * back, set_mode is refused with no effect. */
    CHECK(p->set_mode(0x111)==-EIO);CHECK(ddx_modes==2);
    resources[fb.handle].state=RS_RELEASED;
    int committed=registry_claim(RES_MMIO,fb.phys,fb.phys+fb.size,"fbdev",false);CHECK(committed>0);
    fb.handle=committed;fb.generation=resources[committed].generation;fb.present=false;
    resources[committed].state=RS_ACTIVE;CHECK(p->set_mode(0x111)==-EIO);CHECK(ddx_modes==2);
    resources[committed].state=RS_QUIESCING;
    uint32_t phys=fb.phys;fb.phys+=0x1000;CHECK(p->set_mode(0x111)==-EIO);fb.phys=phys;CHECK(ddx_modes==2);
    CHECK(!p->set_mode(0x111));CHECK(ddx_modes==3);
    CHECK(!p->lfb(&lfb) && lfb.width==640 && lfb.bpp==16);
    CHECK(!p->publish(&published));CHECK(published.width==640 && !registers);
    CHECK(!p->end());CHECK(!ddx_lease && !registers && !cursor_mapping);
    p->complete(true);groups++;
}
/* fx-kmod K2: RAGE128.CKM. The stub is nominated from the manifest alone (no module code), the fake
 * load commits the real provider, start works on the fake chip, the unload query refuses while a DOS
 * full screen is up, stop leaves no claim or mapping, exit gives the three windows of start() back
 * once (and the Mesa platform its own), and a reload reserves again and works. */
static const struct kfam_meta metas[]={KFAM_META(rage128_driver)};
static void module_lifecycle(void)
{
    kfam_declarations(&ckm_module,0,&metas[0]);
    CHECK(ckm_module.exit==rage128_module_exit && !ckm_module.init);
    display_driver_unbind(); fixture(); window_releases=mesa_releases=0; window_released_bytes=0; kfam_enters=kfam_leaves=0;
    linear_window=NULL;   /* a fresh load: native_modes() above reserved the DOS full-screen window of its own */
    const struct display_driver *stub=kfam_nominate(&fb);
    CHECK(stub && display_driver_is_stub(stub) && !stub->probe && !stub->start && !stub->eligible && stub->match_count==47);
    CHECK(!strcmp(stub->id,"rage128") && !claims && !maps && !writes && !probes);
    const struct accel_ops *ops=activate();                 /* the fake load commits, then start */
    CHECK(display_driver_bound()==&rage128_driver && registers && cursor_mapping && vga_mapping);
    kfam_fullscreen=1; CHECK(!strcmp(kfam_query(),"busy_fullscreen")); kfam_fullscreen=0; CHECK(!kfam_query());
    rage128_module_exit(); CHECK(!window_releases && mesa_releases==1);          /* live: the windows stay */
    CHECK(!ops->stop(ops->ctx) && !registers && !cursor_mapping && !vga_mapping);
    CHECK(register_claim<0 && cursor_claim<0 && vga_claim<0 && colour_claim<0 && mono_claim<0 && !window_releases);
    for (unsigned i=1;i<resource_count;i++) CHECK(resources[i].state==RS_RELEASED);   /* stop leaves no claim */
    rage128_module_exit();
    CHECK(window_releases==3 && window_released_bytes==R128_MMIO_BYTES+R128_PORT_TAIL_BYTES+65536u && mesa_releases==2);
    CHECK(!register_window && !cursor_window && !vga_window);
    rage128_module_exit(); CHECK(window_releases==3);                             /* nothing left to give back */
    display_driver_unbind(); CHECK(!display_driver_bound());
    windows=0; claims=maps=probes=commits=closes=0; ddx_starts=0;                 /* reload: fresh windows */
    ops=activate(); CHECK(display_driver_bound()==&rage128_driver && registers && cursor_mapping);
    CHECK(!ops->stop(ops->ctx)); rage128_module_exit(); CHECK(window_releases==6);
    CHECK(kfam_enters==kfam_leaves);
    groups++;
}
/* fx-e500cursor round 2: the port's own cursor offset and image pointer
 * against the 16 KiB tail the driver mapped, after start, on every upload
 * and in a mode lease; the SWcursor restart and the never-mapped base. */
static void cursor_check(void)
{
    struct accel_cursor c={0};c.mask[0]=c.image[0]=0x80000000u;
    /* fx-followups7 (e500cursor L2): the SWcursor restart cannot reserve the
     * trap (crowded MMIO region): the DDX is lost, and the reason and the
     * record name the trap instead of a bare -ENOMEM. First, before any
     * reservation succeeded in this load. */
    fixture(); port_offset=-0x10000; trap_fail=true;
    CHECK(display_driver_bind(&fb)==&rage128_driver && rage128_driver.eligible(&fb));
    CHECK(!rage128_driver.attempt_begin(&filesystem));
    CHECK(!rage128_driver.start(&fb,NULL));
    trap_fail=false;
    CHECK(!trap_window && !trap_reserves && cursor_refused && software && software_starts==1);
    CHECK(engine.reason && !strcmp(engine.reason,"aperture_trap_enomem") && aperture_trap_refused(&trap)==ddx_vram);
    rage128_driver.record();
    CHECK(strstr(last_log,"[rage128] cursor refused reason=offset") && strstr(last_log,"restart=-12 hw_cursor=0 trap_refused=8388608"));
    /* consistent, two CRTCs (R128CursorInit: cursor_offset + c * 1 KiB) */
    fixture(); port_crtcs=2;
    const struct accel_ops *ops=activate();
    CHECK(engine.cursor_offset==8u*1024u*1024u-R128_PORT_TAIL_BYTES && !cursor_refused && !software_starts);
    CHECK(ops->capabilities(ops->ctx)==3 && !last_log[0]);
    void *base=NULL;
    CHECK(!sv_map(NULL,XDDX_MAP_FRAMEBUFFER,xpci.bar0,ddx_vram,&base) && (uint8_t *)base+engine.cursor_offset==cursor_mapping);
    CHECK(!ops->cursor_set(ops->ctx,&c) && !ops->cursor_show(ops->ctx,true) && !ops->cursor_show(ops->ctx,false));
    CHECK(!ops->stop(ops->ctx));
    /* the port's images below the mapped tail (a videoRam its own rounding
     * placed elsewhere): refused after start, the port restarts with
     * Option "SWcursor", rectangles stay accelerated */
    static uint8_t before[R128_PORT_TAIL_BYTES];
    fixture(); port_offset=-0x10000;
    memcpy(before,cursor_page,sizeof(before));
    ops=activate();
    CHECK(cursor_refused && software && software_starts==1);
    CHECK(strstr(last_log,"[rage128] cursor refused reason=offset ddx_offset=7ec400") && strstr(last_log,"restart=0 hw_cursor=0"));
    CHECK(ops->capabilities(ops->ctx)==1);
    CHECK(ops->cursor_set(ops->ctx,&c)==-EOPNOTSUPP && ops->cursor_show(ops->ctx,true)==-EOPNOTSUPP &&
          ops->cursor_move(ops->ctx,1,2)==-EOPNOTSUPP && !ops->cursor_show(ops->ctx,false));
    CHECK(!memcmp(before,cursor_page,sizeof(before)));
    /* the restarted port's aperture base: the reserved, never-mapped trap */
    CHECK(!sv_map(NULL,XDDX_MAP_FRAMEBUFFER,xpci.bar0,ddx_vram,&base));
    CHECK(base && base==trap_window && base!=(void *)&engine && trap_reserves==1);
    CHECK(sv_map(NULL,XDDX_MAP_FRAMEBUFFER,xpci.bar0,ddx_vram/2,&base)==-ENODEV);
    CHECK(!ops->stop(ops->ctx));
    /* past the tail's end (three 1 KiB images from its last 2 KiB) */
    fixture(); port_offset=R128_PORT_TAIL_BYTES-0x400-2048; port_crtcs=3;
    ops=activate(); CHECK(cursor_refused && strstr(last_log,"reason=offset") && ops->capabilities(ops->ctx)==1);
    CHECK(!ops->stop(ops->ctx));
    /* the right offset, an image pointer elsewhere */
    fixture(); port_image=0x1000;
    ops=activate(); CHECK(cursor_refused && strstr(last_log,"reason=outside_page") && software_starts==1);
    CHECK(!ops->stop(ops->ctx));
    /* upload guard: consistent at start, skewed later: refused, never stored */
    fixture();
    ops=activate(); CHECK(!cursor_refused && !software && ops->capabilities(ops->ctx)==3);
    port_image=-0x400;
    memcpy(before,cursor_page,sizeof(before));
    exclusive=true;   /* uploads run under the presenter: no log line there */
    CHECK(ops->cursor_set(ops->ctx,&c)==-EOPNOTSUPP && ops->cursor_show(ops->ctx,true)==-EOPNOTSUPP);
    exclusive=false;
    CHECK(!memcmp(before,cursor_page,sizeof(before)) && ops->capabilities(ops->ctx)==1 && !software_starts);
    /* fx-followups7 (e500cursor N1): the refusal at upload time selects the
     * SWcursor option for the next port of this load. */
    CHECK(software);
    CHECK(!strstr(last_log,"cursor refused"));
    rage128_driver.record();
    CHECK(strstr(last_log,"[rage128] cursor refused reason=outside_page") && strstr(last_log,"restart=1"));
    CHECK(!ops->stop(ops->ctx));
    /* a mode lease: the application's mode stays, the cursor is refused and
     * the next port of the lease opens with Option "SWcursor" */
    fixture();fb.size=DOS_VBE_LEGACY_BYTES;resources[0].end=fb.phys+fb.size;port_offset=-0x10000;
    const struct display_mode_provider *p=rage128_driver.modes;
    CHECK(!p->prepare(&fb,0x111));resources[0].state=RS_QUIESCING;
    CHECK(!p->begin(0x111) && ddx_lease && cursor_refused && software && strstr(last_log,"reason=offset"));
    CHECK(!p->end());p->complete(true);
    /* RAGE128.CKM's exit gives the trap back with its windows */
    display_driver_unbind(); fixture();
    rage128_module_exit();
    CHECK(!trap_window && trap_releases==1);
    groups++;
}
/* fx-gpuedges E3: a resident claim the registry no longer holds valid (quarantined after a fault) is not
 * live, and resident_release's non-live branch used to leave its rows in the DDX's record. They now leave the
 * record whatever becomes of the claim, as upstream empties the off-screen manager on disable (xorg-server
 * 1.7.7 exa/exa_offscreen.c ExaOffscreenSwapOut/ExaOffscreenFini); the claim itself stays quarantined and is
 * never planned again. Runs last: the retained claim is the boot's. */
static void quarantined_resident(void)
{
    fixture(); const struct accel_ops *ops=activate();
    uint32_t first=0,end=ops->offscreen(ops->ctx,&first);
    CHECK(end>first && engine.resident_first==first && engine.resident_end==end);
    const int claim=resident.claim;
    CHECK(!registry_quarantine(claim,resident.generation));   /* the registry withdrew the band */
    engine.cpu_safe=false;                                     /* no idle proof after the fault */
    CHECK(ops->resident_release(ops->ctx)==-EIO);
    CHECK(!engine.resident_first && !engine.resident_end);    /* before: the stale rows stayed */
    CHECK(resources[claim].state==RS_QUARANTINED && resident.claim==claim);
    engine.cpu_safe=true;
    CHECK(!ops->offscreen(ops->ctx,&first) && !first && !engine.resident_end);
    groups++;
    puts("fx-gpuedges E3 rage128: a quarantined resident claim leaves the DDX rows (0,0) and stays retained PASS");
}
int main(void)
{
    kfam_load(&ckm_module,metas,1,NULL,0);
    CHECK(rage128_driver.render3d && rage128_driver.render3d->status==R3D_UNQUALIFIED);
    CHECK(rage128_driver.render3d->backend==r1283d_backend);
    CHECK(!rage128_driver.render3d->backend()->qualified(NULL,42));
    discovery(); lifecycle(); marker_failures(); setup_failures(); quarantine_and_check(); native_modes();
    module_lifecycle(); cursor_check(); quarantined_resident();
    printf("rage128 registry/lifecycle: %u groups passed\n",groups);
    return 0;
}
