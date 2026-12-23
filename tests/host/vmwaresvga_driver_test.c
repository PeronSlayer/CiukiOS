/* Production registry + driver lifecycle, with fake PCI/resources and disk.
 * fx-svga round 3: the 2D owner is the X.Org VMware DDX (ddx.c, faked here
 * at its vmsvga_ddx_* boundary; tests/host/vmware_owner_test.c runs the
 * real glue against the SVGA II model), the f7-31 transport (engine.c,
 * real) shares the FIFO and re-bases after every DDX window, and the vmwgfx
 * port's preflight runs once, read-only.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdarg.h>
#include "vmwaresvga_fixture.h"
#include "../../src/kernel/drivers/video/vmwaresvga/driver.c"
#include "../../src/kernel/drivers/video/vmwaresvga/module.c"
#include "kmod_family_fixture.h"
#include "folder_fixture.h" /* fx-folderids: layout fact + expected folder paths, both layouts */
/* The 2D lifecycle fixture does not exercise the independent 3D owner
 * (tests/host/vmwaresvga3d_owner_test.c does). */
static unsigned stops3d, diagnostics;
const struct render3d_backend *vmsvga3d_backend(void) { return 0; }
void vmsvga3d_bind_vfs(struct vfs *v) { (void)v; }
void vmsvga3d_boot_diagnostic(struct vmsvga_engine *s,const struct fb_device *fb) { (void)s; (void)fb; diagnostics++; }
/* fx-svga round 4: the 3D owner on the complete stack (vmwgfx_owner.c,
 * tests/host/vmwgfx_owner_test.c runs it), faked at its boundary: what the
 * 2D owner configures, and its stop's answer. */
static struct {
    struct vmsvga_gallium_host host;
    int preflight, stop_error;
    unsigned configures, forgets, stops;
    bool selected, configured;
} gal;
static const struct render3d_backend gallium_sentinel;
void vmsvga_gallium_configure(const struct vmsvga_gallium_host *h,int preflight,const struct vmw_port_caps *c)
{
    gal.host=*h; gal.preflight=preflight; gal.configures++; gal.configured=true;
    gal.selected=!preflight && c && c->svga3d;
}
void vmsvga_gallium_forget(void) { gal.forgets++; gal.configured=gal.selected=false; }
bool vmsvga_gallium_selected(void) { return gal.configured && gal.selected; }
const struct render3d_backend *vmsvga_gallium_backend(void) { return &gallium_sentinel; }
bool vmsvga_gallium_live(void) { return false; }
int vmsvga_gallium_stop(void) { gal.stops++; return gal.stop_error; }
void vmsvga_gallium_get_stats(struct vmsvga_gallium_stats *s)
{ memset(s,0,sizeof(*s)); s->selected=vmsvga_gallium_selected(); s->preflight=gal.preflight; s->reason="fake"; }
int vmsvga3d_owner_stop(struct vmsvga_engine *s) { CHECK(s==&engine); stops3d++; return 0; }
const struct display_driver s3savage_driver={0};
static struct resource resources[8];
static struct pci_func gpu;
static unsigned gpu_count, claim_count, probes, commits, marker_size, disk_step;
static unsigned disk_failure, claim_failure;
static bool readonly_marker, stale, probe_unsafe, in_probe;
static struct fat_volume volume;
static struct vfs fs;
static char last_log[512];
static char log_all[8192]; static size_t log_len; /* every line, capped */
static unsigned log_count(const char *needle)
{ unsigned n=0; for (const char *p=log_all;(p=strstr(p,needle));p++) n++; return n; }
unsigned pci_count(void) { return gpu_count; }
const struct pci_func *pci_get(unsigned i) { return i<gpu_count ? &gpu : 0; }
const struct resource *registry_get(unsigned i) { return i<ARRAY_SIZE(resources) ? &resources[i] : 0; }
bool registry_valid(int h,gen_t gen)
{ return h>=0 && (unsigned)h<ARRAY_SIZE(resources) && resources[h].generation==gen && resources[h].state==RS_ACTIVE && !stale; }
int registry_claim(enum res_type type,uint32_t start,uint32_t end,const char *name,bool share)
{
    CHECK(!share && start<end); claim_count++;
    CHECK(!strncmp(name,"vmwaresvga-",11)); /* fbdev's leak report matches the driver id */
    if (claim_failure==claim_count) return -EBUSY;
    for (unsigned i=1;i<ARRAY_SIZE(resources);i++) if (!resources[i].owner || resources[i].state==RS_RELEASED) {
        gen_t gen=resources[i].generation+1;
        resources[i]=(struct resource){type,start,end,name,gen,RS_CLAIMED,false}; return (int)i;
    }
    CHECK(0); return -ENOSPC;
}
int registry_activate(int h,gen_t gen)
{ CHECK(resources[h].state==RS_CLAIMED && resources[h].generation==gen); resources[h].state=RS_ACTIVE; return 0; }
int registry_quiesce(int h,gen_t gen,registry_idle_proof_fn proof)
{
    CHECK(resources[h].state==RS_ACTIVE && resources[h].generation==gen);
    resources[h].state=RS_QUIESCING;
    if (!proof(h,gen)) { resources[h].state=RS_QUARANTINED; return -EIO; } return 0;
}
int registry_release(int h,gen_t gen)
{
    CHECK(resources[h].generation==gen && (resources[h].state==RS_CLAIMED || resources[h].state==RS_QUIESCING));
    resources[h].state=RS_RELEASED; return 0;
}
int registry_quarantine(int h,gen_t gen)
{ CHECK(resources[h].generation==gen); resources[h].state=RS_QUARANTINED; return 0; }
static unsigned live_claims(void)
{
    unsigned n=0;
    for (unsigned i=1;i<ARRAY_SIZE(resources);i++) if (resources[i].owner && resources[i].state!=RS_RELEASED) n++;
    return n;
}
/* fx-svga round 4: a second window, all of VRAM write-combined for the
 * vmwgfx module (gallium_begin). */
static uint8_t vram_va[16];
static unsigned wc_aliases, wc_revokes;
static bool wc_refuse;
void *vmm_reserve_mmio(uint32_t size)
{
    if (size==g_boot.display.vram_bytes) return vram_va;
    CHECK(size==sizeof(fake.fifo)); return fake.fifo;
}
void *vmm_replace_mmio(void *win,uint32_t capacity,uint32_t phys,uint32_t size)
{ CHECK(win==fake.fifo && capacity>=size && phys==0xe8000000 && size==sizeof(fake.fifo)); return win; }
static unsigned window_releases, owner_releases; static uint32_t window_released_bytes;
void vmm_release_mmio(void *win,uint32_t capacity)
{ CHECK(win==fake.fifo || win==vram_va); window_releases++; window_released_bytes+=capacity; }
void vmsvga3d_module_release(void) { owner_releases++; }   /* vmwaresvga3d_owner.c: its own fixture */
/* fx-kmod K2: the exit joins the 3D owner's qualification worker first, unconditionally (lane unbind). */
static unsigned joins3d;
int vmsvga3d_probe_join(void) { joins3d++; return 0; }
void vmm_revoke_mmio(void *win,uint32_t bytes)
{
    if (win==vram_va) { CHECK(bytes==g_boot.display.vram_bytes); wc_revokes++; return; }
    CHECK(win==fake.fifo && bytes==sizeof(fake.fifo) && owner_idle());
}
bool mtrr_framebuffer_extend(uint32_t phys,uint32_t bytes)
{ CHECK(phys==0xe0000000u && bytes==g_boot.display.vram_bytes); return !wc_refuse; }
void *vmm_alias_write_combined(void *win,uint32_t capacity,uint32_t phys,uint32_t bytes)
{
    CHECK(win==vram_va && capacity==bytes && phys==0xe0000000u && bytes==g_boot.display.vram_bytes);
    wc_aliases++; return win;
}
void framebuffer_write_drain(void) { fake_drain(&fake); }
void klog(const char *fmt,...)
{
    CHECK(!in_probe);
    va_list ap; va_start(ap,fmt); vsnprintf(last_log,sizeof(last_log),fmt,ap); va_end(ap);
    size_t n=strlen(last_log);
    if (log_len+n+2<sizeof(log_all)) { memcpy(log_all+log_len,last_log,n); log_len+=n; log_all[log_len++]='\n'; log_all[log_len]=0; }
}
int kvsnprintf(char *buf,size_t size,const char *fmt,va_list ap) { return vsnprintf(buf,size,fmt,ap); }
struct vmsvga_io vmsvga_port_io(struct vmsvga_ports *p)
{ CHECK(p->base==0x4560); return fake_io(); }
const struct fb_device *fbdev_get(void) { return &fake.fb; }
unsigned fbdev_native_capabilities(void)
{ return owner_ops.capabilities ? owner_ops.capabilities(owner_ops.ctx) : 0; }
bool fbdev_cpu_ready(void) { return owner_idle(); }
int fbdev_accel_probe(const struct fb_device *fb,int (*fn)(void *),void *ctx)
{
    CHECK(fb==&fake.fb && commits && marker_size && !in_probe); probes++; in_probe=true;
    int e=fn(ctx); in_probe=false;
    if (e) { const struct accel_ops *guard=fallback(); probe_unsafe=guard && !guard->cpu_ready(guard->ctx); }
    return e;
}
static int disk(void)
{ CHECK(!in_probe); disk_step++; return disk_failure==disk_step ? -FS_EIO : 0; }
int vfs_table_init(struct vfs *vfs,struct vfs_table *table,unsigned drive)
{ CHECK(vfs==&fs && table==marker_table && drive==2); return disk(); }
void vfs_table_destroy(struct vfs_table *table) { CHECK(table==marker_table && !in_probe); }
int vfs_stat(struct vfs_table *table,const char *path,struct fat_entry *entry)
{ CHECK(table==marker_table && !strcmp(path,fixture_settings(MARKER_LEAF))); int e=disk(); entry->size=marker_size; return e; }
int vfs_open(struct vfs_table *table,const char *path,unsigned flags,enum vfs_share share,uint8_t attr)
{ CHECK(table==marker_table && !strcmp(path,fixture_settings(MARKER_LEAF)) && flags==(VFS_WRITE|VFS_CREATE) && share==VFS_DENY_ALL && !attr); int e=disk(); return e ? e : 1; }
int vfs_write(struct vfs_table *table,int fd,const void *data,size_t bytes,size_t *done)
{
    CHECK(table==marker_table && fd==1 && bytes && strstr(data,"driver=vmwaresvga\npci=15ad:0405"));
    int e=disk(); if (!e) marker_size=(unsigned)bytes; *done=e ? 0 : bytes; return e;
}
int vfs_truncate(struct vfs_table *table,int fd,uint64_t size)
{ CHECK(table==marker_table && fd==1 && !size && !readonly_marker); int e=disk(); if (!e) marker_size=0; return e; }
int vfs_commit(struct vfs_table *table,int fd)
{ CHECK(table==marker_table && fd==1); int e=disk(); if (!e) commits++; return e; }
int vfs_close(struct vfs_table *table,int fd) { CHECK(table==marker_table && fd==1); return disk(); }

/* ---- the DDX boundary (ddx.h), faked on the fixture's device ----
 * A FIFO window of the real port reprograms MIN/MAX/NEXT_CMD/STOP
 * (VMWAREInitFIFO), sends its commands and leaves NEXT_CMD == STOP with
 * CONFIG_DONE 0 (VMWAREStopFIFO); the fake leaves exactly that state, and
 * the owner's fifo_returned must let the real engine re-base. */
static struct {
    unsigned starts, stops, closes, sets, moves, shows, hides, windows;
    int start_error, set_error, stop_error;
    bool hw_cursor, leave_enabled, describe_refuse;
    bool fail_record, resync; /* fx-vmsvga: ddx.c's failure record, a release that needed a second sync */
} fd;
/* What ddx.c records when vmware_port_fifo_release refuses a FIFO the
 * device did not empty (PATCHES.md item 12). */
static void fake_failure(struct vmsvga_ddx *d,const char *op,int e)
{
    if (!fd.fail_record || d->failure.count++) return;
    d->failure.op=op; d->failure.error=e; d->failure.fault="fifo_not_drained";
    d->failure.drain=(struct vmware_drain){.syncs=9001,.elapsed_us=500050,.min=1164,.max=262144,.next_cmd=18092,
        .stop=1164,.pending_word=19,.result=e};
}
bool vmsvga_ddx_describe(const struct fb_device *f,uint32_t vram,struct xddx_layout *l,struct xddx_mode *m)
{
    (void)vram;
    if (fd.describe_refuse || !f || !f->present) return false;
    *l=(struct xddx_layout){f->bpp,f->bpp==16 ? 16u : 24u,f->pitch/(f->bpp/8u)}; *m=(struct xddx_mode){f->width,f->height,0};
    return true;
}
int vmsvga_ddx_start(struct vmsvga_ddx *d,const struct xddx_pci *pci,const struct fb_device *f,uint32_t vram)
{
    fd.starts++;
    CHECK(d==&ddx && d->services==&services && d->fifo_returned && d->fifo_ctx==&engine && f==&fake.fb && vram);
    CHECK(pci->vendor==0x15ad && pci->device==0x0405 && pci->bar0==0x4560 && pci->bar[0]==0x4560 && pci->bar_bytes[0]==16);
    CHECK(pci->bar[1]==0xe0000000 && pci->bar[2]==0xe8000000 && pci->bar_bytes[2]==sizeof(fake.fifo));
    CHECK(!fake.regs[SVGA_REG_CONFIG_DONE] && ports.fifo && claims[C_VGA]>=0 && claims[C_MONO]>=0);
    d->port=(struct xddx *)&fd;
    d->failure=(struct vmsvga_ddx_failure){0};
    if (fd.start_error) {
        fake_failure(d,"attach",fd.start_error);
        d->reason="mode_refused";
        if (fd.start_error==-ETIMEDOUT) { d->screen=true; d->fifo=VMSVGA_DDX_FIFO_DRIVER; fake.regs[SVGA_REG_CONFIG_DONE]=1; }
        return fd.start_error;
    }
    d->screen=true; d->fifo=VMSVGA_DDX_FIFO_PRESENTER; d->reason="active";
    return 0;
}
int vmsvga_ddx_stop(struct vmsvga_ddx *d)
{
    fd.stops++;
    if (!d->screen) return 0;
    if (d->fifo==VMSVGA_DDX_FIFO_3D) return -EBUSY;
    if (fd.stop_error) return fd.stop_error;
    d->screen=false; d->fifo=VMSVGA_DDX_FIFO_DRIVER; fake.regs[SVGA_REG_CONFIG_DONE]=0;
    return 0;
}
void vmsvga_ddx_close(struct vmsvga_ddx *d) { fd.closes++; d->port=0; d->screen=false; d->fifo=VMSVGA_DDX_FIFO_DRIVER; }
bool vmsvga_ddx_cpu_ready(const struct vmsvga_ddx *d) { return !d->screen || d->fifo!=VMSVGA_DDX_FIFO_DRIVER; }
unsigned vmsvga_ddx_capabilities(const struct vmsvga_ddx *d)
{ return d->screen && d->fifo!=VMSVGA_DDX_FIFO_3D && fd.hw_cursor ? 2u : 0; }
int vmsvga_ddx_cursor_set(struct vmsvga_ddx *d,const struct accel_cursor *c)
{
    CHECK(c && d->screen);
    fd.sets++;
    if (d->fifo==VMSVGA_DDX_FIFO_3D) return -EBUSY;
    /* one window: VMWAREInitFIFO, DEFINE_CURSOR consumed, VMWAREStopFIFO */
    fd.windows++;
    uint32_t min=fake.fifo[SVGA_FIFO_MIN] ? fake.fifo[SVGA_FIFO_MIN] : 16;
    fake.fifo[SVGA_FIFO_MIN]=min; fake.fifo[SVGA_FIFO_MAX]=sizeof(fake.fifo);
    fake.fifo[SVGA_FIFO_NEXT_CMD]=fake.fifo[SVGA_FIFO_STOP]=min+4u*(8u+128u+4096u)%(sizeof(fake.fifo)-min);
    fake.regs[SVGA_REG_CONFIG_DONE]=fd.leave_enabled;
    if (fd.resync) { d->cost.resynced++; d->resync=(struct vmware_drain){.syncs=2,.elapsed_us=61,.min=1164,.max=262144,
        .next_cmd=1164+4u*(8u+128u+4096u),.stop=1164+4u*(8u+128u+4096u)}; }
    if (fd.set_error) { d->fifo=VMSVGA_DDX_FIFO_DRIVER; d->cost.window_failures++; fake_failure(d,"fifo_release",fd.set_error); return fd.set_error; }
    d->fifo=VMSVGA_DDX_FIFO_PRESENTER;
    d->shape=true;
    return d->fifo_returned(d->fifo_ctx);
}
int vmsvga_ddx_cursor_move(struct vmsvga_ddx *d,int32_t x,int32_t y)
{ (void)x; (void)y; fd.moves++; return d->fifo==VMSVGA_DDX_FIFO_3D ? -EBUSY : d->shape ? 0 : -EINVAL; }
int vmsvga_ddx_cursor_show(struct vmsvga_ddx *d,bool show)
{
    if (show) fd.shows++; else fd.hides++;
    if (d->fifo==VMSVGA_DDX_FIFO_3D) return show ? -EBUSY : 0;
    if (show && !d->shape) return -EOPNOTSUPP;
    d->visible=show; return 0;
}
int vmsvga_ddx_dpms(struct vmsvga_ddx *d,int mode) { (void)d; (void)mode; return -EOPNOTSUPP; }
/* ddx.c's 3D hand-over (cursor hidden, FIFO lent; back with a full update). */
static unsigned lends, reclaims;
static int lend_error;
int vmsvga_ddx_lend(struct vmsvga_ddx *d)
{
    if (!d->screen) return -EIO;
    if (lend_error) return lend_error;
    if (d->fifo!=VMSVGA_DDX_FIFO_PRESENTER) return -EBUSY;
    d->fifo=VMSVGA_DDX_FIFO_3D; d->visible=false; lends++; return 0;
}
int vmsvga_ddx_reclaim(struct vmsvga_ddx *d)
{
    if (!d->screen) return -EIO;
    if (d->fifo!=VMSVGA_DDX_FIFO_3D) return 0;
    d->fifo=VMSVGA_DDX_FIFO_PRESENTER; reclaims++; return 0;
}
void *vmsvga_ddx_arena_alloc(struct vmsvga_ddx_arena *a,size_t bytes) { (void)a; (void)bytes; CHECK(0); return 0; }
void vmsvga_ddx_arena_free(struct vmsvga_ddx_arena *a,void *p) { (void)a; (void)p; CHECK(0); }
int vmsvga_ddx_arena_reserve(struct vmsvga_ddx_arena *a) { a->backings++; return 0; }
void vmsvga_ddx_arena_trim(struct vmsvga_ddx_arena *a) { a->releases++; }
void vmware_port_info(const struct xddx *p,struct vmware_info *out)
{ memset(out,0,sizeof(*out)); if (p) { out->width=fake.fb.width; out->height=fake.fb.height; out->bpp=fake.fb.bpp; } }
/* The production port boundary of io.c: the DDX's raw port access is never
 * reached through the fake DDX; the preflight's services read the fixture. */
uint8_t vmsvga_io_in8(uint16_t port) { (void)port; CHECK(0); return 0; }
void vmsvga_io_out8(uint16_t port,uint8_t v) { (void)port; (void)v; CHECK(0); }
uint32_t vmsvga_io_in32(uint16_t port) { (void)port; CHECK(0); return 0; }
void vmsvga_io_out32(uint16_t port,uint32_t v) { (void)port; (void)v; CHECK(0); }
static uint32_t pre_index;
static unsigned preflights;
static int preflight_answer=-ENOSYS; /* stock QEMU v11; 0 with svga3d: an SVGA3D host */
static uint32_t pre_read(void *ctx,uint32_t port)
{
    struct vmsvga_vmwgfx_port *v=ctx;
    CHECK(v->ports==&ports && port==0x4561u); v->counts.value_reads++;
    return fake_read(&fake,pre_index);
}
static void pre_write(void *ctx,uint32_t port,uint32_t value)
{
    struct vmsvga_vmwgfx_port *v=ctx;
    CHECK(v->ports==&ports);
    if (port==0x4560u) { v->counts.index_selects++; pre_index=value; } else { v->counts.value_writes++; CHECK(0); }
}
/* io.c: one record per user, ctx is the record (counts never outlive it). */
struct vmw_port_io vmsvga_vmwgfx_io(struct vmsvga_vmwgfx_port *v)
{
    CHECK(v->ports==&ports);
    return (struct vmw_port_io){.ctx=v,.port_read=pre_read,.port_write=pre_write};
}
/* The vmwgfx object's preflight on the stock QEMU v11 profile
 * (tests/host/test_vmwgfx_port.py runs the real one): SVGA_REG_ID, then
 * SVGA_REG_CAPABILITIES, no pitch lock, nothing written. */
int vmw_port_preflight(const struct vmw_port_io *vio,const struct vmw_port_config *cfg,struct vmw_port_caps *c)
{
    preflights++;
    CHECK(in_probe==false && cfg->pci_device==0x0405 && cfg->io_base==0x4560 && cfg->fifo==fake.fifo &&
          cfg->fifo_bytes==sizeof(fake.fifo) && cfg->fifo_base==0xe8000000 && cfg->vram_base==0xe0000000);
    memset(c,0,sizeof(*c));
    vio->port_write(vio->ctx,cfg->io_base+SVGA_INDEX_PORT,SVGA_REG_ID); c->svga_id=vio->port_read(vio->ctx,cfg->io_base+SVGA_VALUE_PORT);
    vio->port_write(vio->ctx,cfg->io_base+SVGA_INDEX_PORT,SVGA_REG_CAPABILITIES); c->capabilities=vio->port_read(vio->ctx,cfg->io_base+SVGA_VALUE_PORT);
    if (!preflight_answer) { c->pitchlock=c->svga3d=true; return 0; }
    c->refusal="no_pitchlock";
    return preflight_answer;
}

static void setup(bool extended)
{
    fake_setup(32,extended); fake.engine=&engine;
    memset(&engine,0,sizeof(engine)); engine.cpu_safe=true; engine.reason="pending";
    memset(&ddx,0,sizeof(ddx)); memset(&fd,0,sizeof(fd)); fd.hw_cursor=true;
    own=(__typeof__(own)){.reason="pending"};
    recoveries=0; for (unsigned i=0;i<CLAIMS;i++) claims[i]=-1;
    authorized=marker_owned=blocked=logged=logged_quarantine=false;
    logged_resynced=0; log_all[0]=0; log_len=0;
    ports=(struct vmsvga_ports){0}; fifo_window=0; fifo_capacity=fifo_bytes=fifo_phys=0;
    claim_count=claim_failure=disk_failure=disk_step=commits=marker_size=probes=0;
    stale=probe_unsafe=readonly_marker=false;
    memset(resources,0,sizeof(resources));
    resources[0]=(struct resource){RES_MMIO,fake.fb.phys,fake.fb.phys+fake.fb.size,"fbdev",42,RS_ACTIVE,false};
    gpu=(struct pci_func){.vendor=0x15ad,.device=0x0405,.class_code=3,.command=3,
        .bar={0x4561,0xe0000000,0xe8000000}}; gpu_count=1;
    g_boot.display.vram_bytes=8*1024*1024;
    memset(&volume,0,sizeof(volume)); volume.mounted=true;
    memset(&fs,0,sizeof(fs)); fs.volumes[2]=&volume;
}
static const struct accel_ops *activate(void)
{
    CHECK(display_driver_bind(&fake.fb)==&vmwaresvga_driver);
    CHECK(eligible(&fake.fb) && !attempt_begin(&fs) && authorized);
    CHECK(marker_size && !fake.writes && !fake.packets);
    unsigned windows=fd.windows;
    const struct accel_ops *ops=start(&fake.fb,0);
    /* the DDX's window (an empty cursor defined, hidden), the transport's
     * four comparison packets on the ring it took back, CPU safe */
    CHECK(ops==&owner_ops && probes==1 && !authorized && engine.initialized && fake.packets==4 && owner_idle());
    CHECK(fd.windows==windows+1 && !fake.regs[SVGA_REG_CONFIG_DONE] && live_claims()==4);
    CHECK(!attempt_end(&fs) && !marker_size && !marker_owned);
    return ops;
}
static void lifecycle(void)
{
    setup(false);
    preflights=0; preflighted=false;
    uint8_t saved[sizeof(fake.pixels)];
    for (unsigned i=0;i<sizeof(saved);i++) saved[i]=fake.pixels[i]=(uint8_t)(i*131+7);
    const struct accel_ops *ops=activate();
    CHECK(!memcmp(saved,fake.pixels,sizeof(saved))); /* activation restores exactly */
    /* the vmwgfx preflight ran once: two register reads, no register write */
    CHECK(preflights==1);
    struct ciuki_display_engine_info info;
    display_driver_refresh(); display_driver_info(&info);
    CHECK(!strcmp(info.driver_id,"vmwaresvga") && !strcmp(info.display_name,"VMware SVGA II"));
    /* No rectangle primitive: the engine report names the software
     * renderer for drawing, with the DDX's hardware cursor (registry.c
     * display_driver_info: NATIVE needs capability bit 0). */
    CHECK(info.kind==CIUKI_ENGINE_SOFTWARE && info.capabilities==2u && info.pci_vendor==0x15ad && info.pci_device==0x0405);
    /* DDX: no 2D acceleration, the hardware cursor */
    CHECK(ops->capabilities(ops->ctx)==2u);
    struct fb_rect r={0,0,4,4};
    unsigned packets=fake.packets,writes=fake.writes;
    CHECK(ops->fill_rect(ops->ctx,&r,0x123456)==-EOPNOTSUPP && ops->copy_rect(ops->ctx,&r,4,4)==-EOPNOTSUPP);
    CHECK(fake.packets==packets && fake.writes==writes); /* nothing submitted */
    struct accel_cursor c={0};
    unsigned windows=fd.windows;
    CHECK(!ops->cursor_set(ops->ctx,&c) && fd.windows==windows+1 && ddx.shape);
    CHECK(!ops->cursor_move(ops->ctx,5,6) && !ops->cursor_show(ops->ctx,true) && ddx.visible);
    /* the transport still submits on its re-based ring after the window */
    CHECK(!engine_probe(&engine) && fake.packets==packets+4 && owner_idle());
    CHECK(!ops->cursor_off(ops->ctx) && !ddx.visible);
    CHECK(ops->sync(ops->ctx)==0 && ops->cpu_ready(ops->ctx));
    unsigned stops=fd.stops;
    CHECK(!ops->stop(ops->ctx) && fd.stops==stops+1 && !ports.fifo && live_claims()==0 && owner_idle());
    for (unsigned i=0;i<CLAIMS;i++) CHECK(claims[i]<0);
    /* fresh mode lease: the port stays open, no second preflight */
    CHECK(!attempt_begin(&fs)); CHECK(start(&fake.fb,0)==&owner_ops); CHECK(!attempt_end(&fs));
    CHECK(preflights==1 && fd.closes==0 && fd.starts==2);
    CHECK(!owner_ops.stop(owner_ops.ctx));
    puts("PASS VMware owner lifecycle: DDX owner, 4 claims, vmwgfx preflight once (read-only), "
         "no 2D primitive, cursor window + transport re-base, stop releases");
}
static void preflight_record(void)
{
    setup(false);
    preflights=0; preflighted=false; last_log[0]=0;
    CHECK(display_driver_bind(&fake.fb)==&vmwaresvga_driver && !attempt_begin(&fs));
    /* inspect the preflight's own record: claims and FIFO mapped, nothing else */
    claim_failure=0;
    const struct accel_ops *ops=start(&fake.fb,0);
    CHECK(ops && preflights==1);
    CHECK(!owner_ops.stop(owner_ops.ctx));
    /* the record line of the preflight is the first klog of start: re-run it */
    preflighted=false;
    ports.base=0x4560; ports.fifo=(volatile uint32_t *)fake.fifo; fifo_bytes=sizeof(fake.fifo); fifo_phys=0xe8000000;
    unsigned writes=fake.writes;
    vmwgfx_preflight(&gpu);
    CHECK(strstr(last_log,"[vmwaresvga] vmwgfx preflight result=-38 refusal=no_pitchlock") &&
          strstr(last_log,"reads=2 selects=2 writes=0 refused=0"));
    CHECK(fake.writes==writes); /* no SVGA register written */
    ports=(struct vmsvga_ports){0};
    puts("PASS vmwgfx preflight record: no_pitchlock, 2 register reads, 2 index selects, 0 register writes");
}
static void refusal(void)
{
    setup(false); CHECK(!start(&fake.fb,0) && !fake.writes && !claim_count); /* no durable authorization */
    const uint16_t pairs[][2]={{0x1234,0x1111},{0x1013,0xb8},{0x15ad,0x0710},{0x80ee,0xbeef}};
    for (unsigned i=0;i<ARRAY_SIZE(pairs);i++) {
        setup(false); gpu.vendor=pairs[i][0]; gpu.device=pairs[i][1];
        CHECK(!display_driver_bind(&fake.fb) && !probe(&gpu) && !fake.writes && !claim_count);
    }
    setup(false); gpu_count=2; CHECK(!display_driver_bind(&fake.fb));
    setup(false); gpu.bar[1]+=4096; CHECK(!display_driver_bind(&fake.fb));
    setup(false); gpu.bar[2]|=4; CHECK(!display_driver_bind(&fake.fb));
    setup(false); stale=true; CHECK(!display_driver_bind(&fake.fb));
    setup(false); gpu.command=2; CHECK(!display_driver_bind(&fake.fb));
    setup(false); g_boot.flags|=CBI_F_SAFE_MODE; CHECK(!eligible(&fake.fb) && attempt_begin(&fs) && !claim_count && !disk_step);
    setup(false); strcpy(g_boot.options,"quiet accel=0"); CHECK(!eligible(&fake.fb) && attempt_begin(&fs) && !fake.writes);
    /* a frame the DDX cannot attach to (below VMWAREPreInit's 800x600) */
    setup(false); fd.describe_refuse=true; CHECK(!eligible(&fake.fb) && attempt_begin(&fs) && !claim_count);
    setup(false); marker_size=1; CHECK(attempt_begin(&fs) && blocked && !authorized && marker_size==1 && !claim_count && !fake.writes);
    for (unsigned fail=1;fail<=6;fail++) {
        setup(false); disk_failure=fail; CHECK(attempt_begin(&fs) && !authorized && !claim_count && !fake.writes);
    }
    setup(false); volume.readonly=true; CHECK(attempt_begin(&fs) && !authorized && !fake.writes);
    for (unsigned fail=1;fail<=4;fail++) {
        setup(false); CHECK(!attempt_begin(&fs)); claim_failure=fail;
        CHECK(!start(&fake.fb,0) && !fake.packets && !ports.fifo && !fd.starts && live_claims()==0 && owner_idle());
    }
    setup(false); CHECK(!attempt_begin(&fs));
    g_boot.e820_count=1; g_boot.e820[0]=(struct ciuki_e820){.base=0xe8000000,.length=0x10000,.type=CBI_E820_RAM};
    CHECK(!start(&fake.fb,0) && !ports.fifo && !fake.fifo_writes && !fd.starts);
    /* The DDX refuses (mode, mapping): nothing kept, the port closed. */
    setup(false); CHECK(!attempt_begin(&fs)); fd.start_error=-EIO;
    CHECK(!start(&fake.fb,0) && fd.closes==1 && live_claims()==0 && !ports.fifo && owner_idle() && !engine.initialized);
    /* The device stopped answering inside the DDX: no idle proof, claims
     * kept, the guard refuses CPU access. */
    setup(false); CHECK(!attempt_begin(&fs)); fd.start_error=-ETIMEDOUT;
    CHECK(!start(&fake.fb,0) && owner_quarantined() && blocked && live_claims()==4);
    fd.stop_error=-ETIMEDOUT; /* LeaveVT's bounded wait on the same device */
    CHECK(fallback()==&owner_ops && !owner_ops.cpu_ready(owner_ops.ctx) && live_claims()==4);
    fd.start_error=fd.stop_error=0; ddx.fifo=VMSVGA_DDX_FIFO_PRESENTER; fake.regs[SVGA_REG_CONFIG_DONE]=0;
    CHECK(!owner_ops.stop(owner_ops.ctx) && live_claims()==0);
    /* No RECT_FILL (VirtualBox): the transport does not qualify, the DDX
     * still owns the screen; 3D stays refused (engine inactive). */
    setup(true); fake.regs[SVGA_REG_CAPABILITIES]&=~VMSVGA_CAP_FILL;
    CHECK(!attempt_begin(&fs));
    const struct accel_ops *ops=start(&fake.fb,0);
    CHECK(ops==&owner_ops && !engine.initialized && !engine.active && !strcmp(own.engine_reason,"native_fill_unavailable"));
    CHECK(!fake.fifo_writes && !fake.packets && ops->capabilities(ops->ctx)==2u && owner_idle());
    CHECK(!attempt_end(&fs) && !ops->stop(ops->ctx) && live_claims()==0);
    puts("PASS VMware owner refusals: identity, markers, 4 claims each refused cleanly, e820, DDX refusal and timeout, "
         "transport without RECT_FILL");
}
static void failures(void)
{
    setup(false); CHECK(!attempt_begin(&fs)); fake.corrupt_pixels=true;
    CHECK(start(&fake.fb,0) && !owner_quarantined() && owner_idle());
    CHECK(marker_size && !attempt_end(&fs)); CHECK(!owner_ops.stop(owner_ops.ctx));
    /* a wedged transport during activation */
    setup(false); CHECK(!attempt_begin(&fs)); fake.wedge=true;
    CHECK(!start(&fake.fb,0) && engine.quarantined && !engine.cpu_safe && probe_unsafe && fallback()==&owner_ops);
    CHECK(owner_ops.stop(owner_ops.ctx) && ports.fifo && live_claims()==4);
    CHECK(marker_size && attempt_end(&fs) && marker_size);
    fake.wedge=false; CHECK(!owner_ops.stop(owner_ops.ctx) && !ports.fifo && owner_idle() && !eligible(&fake.fb));
    /* the DDX left the FIFO enabled after its window: the transport refuses
     * to re-base (quarantined), activation fails, the guard holds */
    setup(false); CHECK(!attempt_begin(&fs)); fd.leave_enabled=true;
    CHECK(!start(&fake.fb,0) && engine.quarantined && !strcmp(engine.reason,"foreign_fifo") && owner_quarantined());
    fd.leave_enabled=false; fake.regs[SVGA_REG_CONFIG_DONE]=0;
    /* a DDX window that did not give the FIFO back: no CPU safety */
    setup(false); (void)activate();
    fd.set_error=-ETIMEDOUT;
    struct accel_cursor c={0};
    CHECK(owner_ops.cursor_set(owner_ops.ctx,&c)==-ETIMEDOUT && owner_quarantined() && !owner_ops.cpu_ready(owner_ops.ctx));
    CHECK(owner_ops.sync(owner_ops.ctx)==-EIO && !owner_ops.capabilities(owner_ops.ctx));
    fd.stop_error=-ETIMEDOUT;
    CHECK(owner_ops.stop(owner_ops.ctx)==-ETIMEDOUT && live_claims()==4);
    fd.stop_error=0; fd.set_error=0; ddx.fifo=VMSVGA_DDX_FIFO_PRESENTER;
    CHECK(!owner_ops.stop(owner_ops.ctx) && live_claims()==0);
    setup(false); (void)activate();
    /* A new marker clear failure quarantines and retains an idle-safe path. */
    marker_owned=true; marker_size=20; disk_failure=disk_step+4;
    CHECK(attempt_end(&fs) && !owner_quarantined() && !blocked && owner_idle());
    CHECK(!owner_ops.stop(owner_ops.ctx));
    puts("PASS VMware owner failures: wedged transport guarded, foreign FIFO refused, failed DDX window unsafe, marker");
}
/* fx-vmsvga: the serial names the operation behind an owner fault (the
 * VMware Workstation install lost the owner with only "reason=ddx_fault
 * windows=9 window_failures=1"), and a release that needed the legacy sync
 * again leaves evidence, rate-limited. */
static void fault_record(void)
{
    setup(false); (void)activate();
    fd.fail_record=true; fd.set_error=-EIO;
    struct accel_cursor c={0};
    CHECK(owner_ops.cursor_set(owner_ops.ctx,&c)==-EIO && owner_quarantined() && !strcmp(own.reason,"ddx_fault"));
    CHECK(!owner_ops.cpu_ready(owner_ops.ctx));
    CHECK(!log_count("[vmwaresvga] ddx fault")); /* nothing logged inside the request */
    record();
    CHECK(strstr(log_all,"[accel] driver=vmwaresvga owner=ddx ready=0 quarantined=1 cpu_ready=0 reason=ddx_fault windows=0 "
                         "window_failures=1 cursor_images=0"));
    CHECK(strstr(log_all,"[vmwaresvga] ddx fault op=fifo_release error=-5 fault=fifo_not_drained failures=1 drain_syncs=9001 "
                         "drain_us=500050 drain_result=-5 fifo_min=1164 fifo_max=262144 next_cmd=18092 stop=1164 pending=00000013"));
    record(); /* once per quarantine change */
    CHECK(log_count("[vmwaresvga] ddx fault")==1 && log_count("[accel] driver=vmwaresvga owner=ddx")==1);
    fd.stop_error=0; fd.set_error=0; fd.fail_record=false; ddx.fifo=VMSVGA_DDX_FIFO_PRESENTER;
    CHECK(!owner_ops.stop(owner_ops.ctx) && live_claims()==0);
    /* the DDX refused at start: the start record names the operation */
    setup(false); CHECK(!attempt_begin(&fs)); fd.start_error=-EIO; fd.fail_record=true;
    CHECK(!start(&fake.fb,0) && fd.closes==1 && live_claims()==0);
    CHECK(strstr(log_all,"[vmwaresvga] ddx start result=-5 reason=mode_refused") &&
          strstr(log_all,"[vmwaresvga] ddx fault op=attach error=-5 fault=fifo_not_drained failures=1"));
    /* resynced releases: the first four, then at powers of two */
    setup(false); (void)activate();
    fd.resync=true;
    for (unsigned i=0;i<9;i++) { CHECK(!owner_ops.cursor_set(owner_ops.ctx,&c)); record(); }
    CHECK(ddx.cost.resynced==9 && !owner_quarantined());
    CHECK(log_count("[vmwaresvga] fifo release resynced=")==5);
    CHECK(strstr(log_all,"[vmwaresvga] fifo release resynced=1 syncs=2 drain_us=61 result=0 fifo_min=1164 fifo_max=262144 "
                         "next_cmd=18092 stop=18092 pending=00000000"));
    CHECK(strstr(log_all,"resynced=8 ") && !strstr(log_all,"resynced=5 ") && !strstr(log_all,"resynced=9 "));
    CHECK(!log_count("[vmwaresvga] ddx fault"));
    fd.resync=false;
    CHECK(!owner_ops.stop(owner_ops.ctx) && live_claims()==0);
    puts("PASS VMware owner fault record: operation, port fault and FIFO registers on the serial, resyncs rate-limited");
}
static void charged_loss(void)
{
    setup(false); const struct accel_ops *a=activate();
    vmsvga_engine_quarantine(&engine,"render3d_fault");
    CHECK(owner_quarantined() && !a->capabilities(a->ctx));
    CHECK(!a->cursor_off(a->ctx) && !ddx.visible);
    CHECK(!a->stop(a->ctx) && !ports.fifo);
    const char *why=0;
    CHECK(recoverable("mode_change",&why) && !recover(&why));
    resources[0].generation=++fake.fb.generation;
    CHECK(!attempt_begin(&fs)); a=start(&fake.fb,0);
    CHECK(a && !attempt_end(&fs) && a->capabilities(a->ctx)==2u);
    struct accel_cursor c={0};
    CHECK(!a->cursor_set(a->ctx,&c) && !a->cursor_move(a->ctx,2,2) && !a->cursor_show(a->ctx,true));
    CHECK(ddx.visible && !a->stop(a->ctx));
    setup(false); a=activate();
    vmsvga_engine_quarantine(&engine,"render3d_fault");
    /* A queued writer, with the host no longer advancing its FIFO. */
    engine.cpu_safe=false; engine.pending=true; fake.wedge=true;
    fake.configured=true; fake.regs[SVGA_REG_CONFIG_DONE]=1;
    CHECK(a->stop(a->ctx)==-ETIMEDOUT && !engine.cpu_safe && ports.fifo);
    CHECK(!a->capabilities(a->ctx));
    CHECK(fallback()==&owner_ops && !owner_idle());
    CHECK(!recoverable("mode_change",&why)); fake.wedge=false;
    CHECK(!a->stop(a->ctx));
    puts("PASS VMware charged loss: idle stop, cursor off, production reactivation; busy stop guarded");
}
/* fx-svga round 4: an SVGA3D host. The preflight passes, the 3D owner of
 * the start is the complete stack: the family's backend is its, the f7-31
 * qualification never runs, and the module's hold on the device (begin/end)
 * is a VRAM claim beyond the scanout, a write-combined alias of all of VRAM
 * and the DDX's FIFO lend, undone in reverse order; refusals leave nothing
 * held; a lost module quarantines the owner; the stop asks the 3D owner
 * first. */
static void gallium_owner(void)
{
    setup(false);
    preflights=0; preflighted=false; preflight_answer=0;
    memset(&gal,0,sizeof(gal)); lends=reclaims=wc_aliases=wc_revokes=0; wc_refuse=false; lend_error=0;
    diagnostics=0;
    const struct accel_ops *ops=activate();
    CHECK(gal.configures==1 && !gal.preflight && vmsvga_gallium_selected());
    CHECK(vmwaresvga_driver.render3d->backend()==&gallium_sentinel);
    const struct vmsvga_gallium_host *h=&gal.host;
    CHECK(h->generation==fake.fb.generation && h->width==fake.fb.width && h->height==fake.fb.height && h->bpp==fake.fb.bpp);
    CHECK(h->cfg.pci_device==0x0405 && h->cfg.io_base==0x4560 && h->cfg.vram_base==0xe0000000u &&
          h->cfg.vram_bytes==g_boot.display.vram_bytes && h->cfg.fifo==fake.fifo && h->cfg.scanout_in_vram &&
          h->cfg.scanout_bytes==((fake.fb.size+4095u)&~4095u) && !h->cfg.vram && h->begin && h->end && h->lost);
    CHECK(h->io.port_read && h->io.port_write && h->io.bus_master==0);   /* the fixture's io: no PCI config */
    record();
    CHECK(!diagnostics);   /* one 3D owner per device: no f7-31 qualification */
    /* begin: claim, alias, lend */
    unsigned claims0=live_claims();
    struct vmw_port_config cfg=h->cfg;
    CHECK(!h->begin(h->ctx,&cfg) && cfg.vram==vram_va && ddx.fifo==VMSVGA_DDX_FIFO_3D && lends==1 && wc_aliases==1);
    CHECK(live_claims()==claims0+1 && vram_claim>=0 && resources[vram_claim].start==0xe0000000u+h->cfg.scanout_bytes &&
          resources[vram_claim].end==0xe0000000u+g_boot.display.vram_bytes && resources[vram_claim].state==RS_ACTIVE);
    /* while lent: the cursor is the module's to leave alone, the owner idle */
    struct accel_cursor c={0};
    CHECK(ops->cursor_set(ops->ctx,&c)==-EBUSY && !owner_quarantined() && owner_idle());
    /* end: alias revoked, claim released, FIFO reclaimed */
    CHECK(!h->end(h->ctx) && ddx.fifo==VMSVGA_DDX_FIFO_PRESENTER && reclaims==1 && wc_revokes==1 && live_claims()==claims0);
    CHECK(vram_claim<0);
    /* refusals leave nothing held: no write-combined VRAM, a lend refused */
    cfg=h->cfg; wc_refuse=true;
    CHECK(h->begin(h->ctx,&cfg)==-EOPNOTSUPP && !cfg.vram && live_claims()==claims0 && ddx.fifo==VMSVGA_DDX_FIFO_PRESENTER);
    wc_refuse=false; lend_error=-EIO;
    CHECK(h->begin(h->ctx,&cfg)==-EIO && live_claims()==claims0 && wc_revokes==2);
    lend_error=0;
    /* the stop asks the 3D owner first: a module that keeps the device keeps the stop refused */
    gal.stop_error=-EIO;
    unsigned stops=fd.stops;
    CHECK(ops->stop(ops->ctx)==-EIO && fd.stops==stops && gal.stops==1);
    gal.stop_error=0;
    CHECK(!ops->stop(ops->ctx) && gal.forgets==1 && !vmsvga_gallium_selected() && !ports.fifo);
    CHECK(vmwaresvga_driver.render3d->backend()==vmsvga3d_backend());
    /* a lost module quarantines the 2D owner */
    setup(false); preflighted=false; preflight_answer=0; memset(&gal,0,sizeof(gal));
    ops=activate();
    gal.host.lost(gal.host.ctx,"vmwgfx_lost");
    CHECK(owner_quarantined() && !strcmp(own.reason,"vmwgfx_lost") && !ops->capabilities(ops->ctx));
    CHECK(!ops->stop(ops->ctx));
    preflight_answer=-ENOSYS;
    puts("PASS VMware 3D owner hand-over: preflight selects the complete stack, begin/end (VRAM claim, WC alias, "
         "FIFO lend) in order, refusals hold nothing, lost module quarantines, stop asks the 3D owner first");
}
/* fx-kmod K2: VMSVGA.CKM. Nominated from the manifest alone, bound by the fake load, started on the
 * SVGA II model, refused an unload while a 3D client is open, stopped with no claim or alias, exit
 * returns the FIFO window (and the 3D owner's), and a reload works. */
static const struct kfam_meta metas[]={KFAM_META(vmwaresvga_driver)};
static void module_lifecycle(void)
{
    kfam_declarations(&ckm_module,0,&metas[0]);
    display_driver_unbind(); setup(false); memset(&gal,0,sizeof(gal));
    vram_window=0; vram_capacity=vram_bytes_mapped=0; vram_claim=-1; vram_alias=0;   /* a fresh load */
    window_releases=0; window_released_bytes=0; owner_releases=0; kfam_enters=kfam_leaves=0;
    const struct display_driver *stub=kfam_nominate(&fake.fb);
    CHECK(stub && display_driver_is_stub(stub) && !stub->probe && !stub->start && stub->match_count==1);
    CHECK(!strcmp(stub->id,"vmwaresvga") && !kfam_enters && !claim_count && !fake.writes && !fake.packets);
    const struct accel_ops *ops=activate();
    CHECK(ops==&owner_ops && fifo_window && ports.fifo);
    kfam_clients3d=1; CHECK(!strcmp(kfam_query(),"busy_3d")); kfam_clients3d=0; CHECK(!kfam_query());
    unsigned joins_before=joins3d;
    vmwaresvga_module_exit(); CHECK(!window_releases && owner_releases==1);   /* live: the FIFO window stays */
    CHECK(joins3d==joins_before+1);   /* the 3D worker joined first, even with the binding live */
    CHECK(!ops->stop(ops->ctx) && !ports.fifo && live_claims()==0);
    CHECK(!window_releases);
    vmwaresvga_module_exit();
    CHECK(window_releases==1); CHECK(window_released_bytes==sizeof(fake.fifo)); CHECK(!fifo_window); CHECK(!fifo_capacity);
    vmwaresvga_module_exit(); CHECK(window_releases==1);
    fake.writes=0; fake.packets=0; probes=0;
    ops=activate();                                                           /* reload: reserved again */
    CHECK(ops && fifo_window && !ops->stop(ops->ctx));
    vmwaresvga_module_exit(); CHECK(window_releases==2);
    display_driver_unbind(); CHECK(!display_driver_bound() && kfam_enters==kfam_leaves);
}
int main(void)
{
    kfam_load(&ckm_module,metas,1,NULL,0);
    CHECK(vmwaresvga_driver.render3d->status==R3D_UNQUALIFIED && vmwaresvga_driver.render3d->backend()==vmsvga3d_backend());
    CHECK(!strcmp(vmwaresvga_driver.attempt_files[1],"accel-3d-vmwaresvga-15ad-%04x.cfg"));
    lifecycle(); preflight_record(); refusal(); failures(); fault_record(); charged_loss(); gallium_owner(); module_lifecycle();
    CHECK(stops3d); /* every runtime stop first stops the 3D owner */
    puts("vmwaresvga registry/lifecycle: PASS (identity, claims, markers, DDX owner, transport sharing, quarantine)");
    return 0;
}
