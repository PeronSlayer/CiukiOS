/* Real registry and native lifecycle, with resource/VFS boundaries faked.
 * Includes only Ciuki adaptation glue to exercise the private marker path.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/swdib.h>
#include "../../src/kernel/drivers/video/nv2d/nv2d.h"
/* Keep the complete production lifecycle; substitute only its I/O boundary. */
int nv2d_fixture_init(struct nv2d *,const struct nv2d_io *,const struct fb_device *,
                      uint16_t,uint32_t,volatile uint8_t *);
#define nv2d_engine_init nv2d_fixture_init
/* fx-nv30 round 9: test_nv2d.py's mutants compile a changed scratch copy */
#ifndef NV2D_ADAPTER_SOURCE
#define NV2D_ADAPTER_SOURCE "../../src/kernel/drivers/video/nv2d/adapter.c"
#endif
#include NV2D_ADAPTER_SOURCE
/* fx-mesanv stage 2: the descriptor names the DRM-only nouveau backend of
 * nv2d/mesa_platform.c; this fixture links its unqualified state (no hardware
 * probe ran: no native features, every attachment declined). */
static bool nouveau_unqualified_check(void *d,uint32_t g) { (void)d; (void)g; return false; }
static int nouveau_declined(struct render3d_service *s,const struct render3d_host *h,uint32_t g)
{ (void)s; (void)h; (void)g; return -ENODEV; }
static const struct render3d_backend nouveau_unqualified={.features=0,.qualified=nouveau_unqualified_check,
                                                          .attach=nouveau_declined};
const struct render3d_backend *render3d_nouveau_backend(void) { return &nouveau_unqualified; }
#undef nv2d_engine_init
#define NV2D_ADAPTER_FIXTURE
#include "nv2d_fixture.h"
#include "folder_fixture.h" /* fx-folderids: layout fact + expected folder paths, both layouts */
#include "../../src/kernel/drivers/video/nv2d/module.c"   /* fx-kmod K2: NVIDIA.CKM's records */
#include "kmod_family_fixture.h"
int nv2d_fixture_init(struct nv2d *s,const struct nv2d_io *io_arg,const struct fb_device *f,
                     uint16_t id,uint32_t vram,volatile uint8_t *tail_arg)
{
    assert(io_arg==&io && io_valid(NULL));
    return nv2d_engine_init(s,&model_io,f,id,vram,tail_arg);
}
struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks;
bool g_cpu_tsc;
uint64_t g_tsc_per_ms;
const struct display_driver s3savage_driver={0};
static struct fb_device fb;
static struct pci_func pci[2];
static unsigned functions=1, claims, maps, file_ops, opens, commits, closes, destroys;
static struct resource lease, extra[32];
static const char *offered[32];
static bool allow_maps;
static bool front_view_live;
static unsigned probes;
static struct vfs filesystem;
static struct fat_volume volume;
static bool exists, short_write;
static uint32_t file_size;
static int stat_error, init_error, open_error, commit_error, close_error, write_error, truncate_error;
static char last_path[64], stored[64];
unsigned pci_count(void) { return functions; }
const struct pci_func *pci_get(unsigned n) { return n<functions ? pci+n : NULL; }
/* fx-nv30 round 9: the registry's BAR sizes (core/registry.c pci_size_bars);
 * BAR1 is the framebuffer aperture (0: not sized). */
static uint32_t bar1_bytes;
/* fx-gpunv A3: pci[1] is the nForce host bridge 0:0.1 when present */
static uint32_t bridge_bar_bytes;
uint32_t pci_bar_bytes(const struct pci_func *f,unsigned bar)
{ assert(f==pci || f==pci+1);return f==pci ? (bar==1 ? bar1_bytes : 0) : (bar==0 ? bridge_bar_bytes : 0); }
static uint32_t bridge_value, bridge_reads, bridge_offset;
static int bridge_error;
int nv2d_host_bridge_read(unsigned offset,uint32_t *value)
{ bridge_reads++;bridge_offset=offset;*value=bridge_error ? UINT32_MAX : bridge_value;return bridge_error; }
/* fx-gpunv review r1 finding 1: the shared stolen-memory answer
 * (linuxdrm/stolen_kernel.c, linked unchanged) reads the BAR flags as
 * __pci_read_base leaves them (registry.h PCI_RES_*): memory or I/O from
 * the value, 64-bit from its type bits, unset or disabled from the test. */
static uint32_t bridge_bar_extra_flags;
uint32_t pci_bar_flags(const struct pci_func *f,unsigned bar)
{
    if (!pci_bar_bytes(f,bar)) return 0;
    uint32_t v=f->bar[bar];
    if (v&1) return PCI_RES_IO;
    return PCI_RES_MEM|((v&6)==4 ? PCI_RES_MEM_64 : 0)|(f==pci+1 ? bridge_bar_extra_flags : 0);
}
/* The memory manager's answer (pmm.c pmm_is_reserved): a page lent to the
 * OS inside the IGP's interval is the "pmm_owned" refusal. */
static uint32_t pmm_lent_page=UINT32_MAX;
static unsigned reserved_questions;
bool pmm_is_reserved(uint32_t phys) { reserved_questions++;return phys!=pmm_lent_page; }
void kpreempt_point(void) { }
void display_test_stolen_reset(void);
static bool cached_alias;
static uint32_t alias_base, alias_bytes;
bool vmm_cache_alias_ok(uint32_t phys,uint32_t bytes,uint32_t flags)
{ assert(flags==(PTE_PCD|PTE_PWT));alias_base=phys;alias_bytes=bytes;return !cached_alias; }
bool registry_valid(int h,gen_t gen)
{
    const struct resource *r=h>=0 ? registry_get((unsigned)h) : NULL;
    return r && gen==r->generation && r->state==RS_ACTIVE;
}
const struct resource *registry_get(unsigned n)
{ return n==0 ? &lease : n<=32 ? &extra[n-1] : NULL; }
/* fx-nv30 round 6: overlapping exclusive claims conflict, as in
 * core/registry.c; released slots stay released (fresh slots per claim). */
static unsigned quiesces, releases, revokes;
static int activate_error;
int registry_claim(enum res_type t,uint32_t a,uint32_t b,const char *owner,bool share)
{
    assert(t==RES_MMIO && !share);claims++;
    if (!allow_maps) return -EBUSY;
    assert(claims<=32);
    for (unsigned i=0;i<=32;i++) {
        const struct resource *r=i ? &extra[i-1] : &lease;
        if (i && r->state==RS_QUARANTINED && offered[i-1] && !strcmp(offered[i-1],owner) && r->start==a && r->end==b) {
            extra[i-1].state=RS_CLAIMED;extra[i-1].generation++;extra[i-1].owner=owner;offered[i-1]=NULL;return (int)i;
        }
        if (r->state!=RS_RELEASED && r->end>r->start && a<r->end && b>r->start) return -EBUSY;
    }
    extra[claims-1]=(struct resource){.type=t,.start=a,.end=b,.owner=owner,.generation=9,.state=RS_CLAIMED};
    return (int)claims;
}
int registry_activate(int h,gen_t gen)
{ assert(h>0 && h<=32 && gen==extra[h-1].generation);if (activate_error) return activate_error;extra[h-1].state=RS_ACTIVE;return 0; }
int registry_quarantine(int h,gen_t gen)
{ assert(h>0 && h<=32 && gen==extra[h-1].generation);extra[h-1].state=RS_QUARANTINED;return 0; }
int registry_quiesce(int h,gen_t gen,registry_idle_proof_fn proof)
{
    if (front_view_live && h==heap_front_view.parent) return -EBUSY;
    assert(h>0 && h<=32 && gen==extra[h-1].generation && extra[h-1].state==RS_ACTIVE && proof);
    quiesces++;extra[h-1].state=RS_QUIESCING;
    if (!proof(h,gen)) { extra[h-1].state=RS_QUARANTINED;return -EFAULT; }
    return 0;
}
int registry_release(int h,uint32_t gen)
{
    if (h==0) {
        assert(gen==lease.generation && lease.state==RS_QUIESCING && !fb.present);
        lease.state=RS_RELEASED;releases++;return 0;
    }
    assert(h>0 && h<=32 && gen==extra[h-1].generation);
    if (extra[h-1].state!=RS_CLAIMED && extra[h-1].state!=RS_QUIESCING) return -EINVAL;
    extra[h-1].state=RS_RELEASED;releases++;return 0;
}
int registry_offer_takeover(int h,gen_t gen,const char *next,registry_idle_proof_fn proof)
{
    assert(h>0 && gen==extra[h-1].generation && proof);
    extra[h-1].state=RS_QUARANTINED;
    assert(proof(h,gen));offered[h-1]=next;return 0;
}
int registry_mmio_partition(int h,gen_t gen,uint32_t first,uint32_t end,int pieces[3])
{
    assert(h>0 && gen==extra[h-1].generation && extra[h-1].state==RS_QUIESCING);
    struct resource old=extra[h-1];assert(first>old.start && end<old.end);
    pieces[0]=h;pieces[1]=(int)++claims;pieces[2]=(int)++claims;assert(claims<=32);
    const uint32_t bounds[]={old.start,first,end,old.end};
    for (unsigned i=0;i<3;i++) {
        extra[pieces[i]-1]=old;extra[pieces[i]-1].start=bounds[i];extra[pieces[i]-1].end=bounds[i+1];
        extra[pieces[i]-1].generation=gen+i+1;extra[pieces[i]-1].state=RS_CLAIMED;
    }
    return 0;
}
int registry_mmio_view_open(int h,gen_t gen,uint32_t first,uint32_t end,struct registry_mmio_view *out)
{
    const struct resource *r=registry_get((unsigned)h);
    if(front_view_live || !r || r->state!=RS_ACTIVE || r->generation!=gen || first<r->start || end>r->end)return -EBUSY;
    *out=(struct registry_mmio_view){.slot=1,.generation=1,.parent=h,.parent_generation=gen,.start=first,.end=end};
    front_view_live=true;return 0;
}
bool registry_mmio_view_valid(const struct registry_mmio_view *v)
{ return front_view_live && registry_valid(v->parent,v->parent_generation); }
int registry_mmio_view_close(const struct registry_mmio_view *v,registry_mmio_view_proof_fn proof,void *ctx)
{ assert(front_view_live && v->slot==1 && proof(ctx));front_view_live=false;return 0; }
int registry_mmio_join(const int pieces[3],const gen_t generations[3],int *handle,gen_t *generation)
{
    int first=pieces[0];assert(first>0);
    struct resource merged=extra[first-1];
    for(unsigned i=0;i<3;i++)if(pieces[i]>=0){
        struct resource *r=&extra[pieces[i]-1];
        assert(r->generation==generations[i] && r->state==RS_QUIESCING);
        if(i)assert(r->start==merged.end);
        merged.end=r->end;r->state=RS_RELEASED;
    }
    merged.generation+=10;merged.state=RS_CLAIMED;extra[first-1]=merged;
    *handle=first;*generation=merged.generation;return 0;
}
void vmm_revoke_mmio(void *p,uint32_t n) { (void)p;(void)n;revokes++; }
/* fx-kmod K2 (KM10.5): NVIDIA.CKM's exit gives the windows of this load back once. */
static unsigned window_releases, mesa_module_releases;
static int mesa_unload_result;
static bool mesa_pending_end;
static unsigned mesa_maintains;
void nv2d_mesa_maintain(void) {
    mesa_maintains++;
    if (mesa_pending_end) { mesa_pending_end=false;mesa_unload_result=0; }
}
int nv2d_mesa_unload_ready(void) { return mesa_unload_result; }
void vmm_release_mmio(void *p,uint32_t n) { assert(p && n); window_releases++; }
/* mesa_platform.c's own release (its ioremap cookie range) is test_nv2d.py's Mesa platform case. */
void nv2d_mesa_module_release(void) { mesa_module_releases++; }
void *vmm_reserve_mmio(uint32_t n)
{
    maps++;
    return n==NV2D_MMIO_BYTES ? (void *)m.regs : (void *)m.tail;
}
void *vmm_replace_mmio(void *w,uint32_t n,uint32_t p,uint32_t b)
{ assert(n>=b && p);maps++;return w; }
void *vmm_replace_framebuffer(void *w,uint32_t n,uint32_t p,uint32_t b)
{ return vmm_replace_mmio(w,n,p,b); }
const struct fb_device *fbdev_get(void) { return &fb; }
bool fbdev_firmware_ready(void) {
    const struct resource *r=fb.handle>=0 ? registry_get((unsigned)fb.handle) : NULL;
    return !fb.present && r && r->state==RS_QUIESCING;
}
unsigned fbdev_native_capabilities(void)
{ return engine.ops.capabilities ? engine.ops.capabilities(&engine) : 0; }
bool fbdev_cpu_ready(void) { return !engine.touched || engine.cpu_safe; }
int fbdev_accel_probe(const struct fb_device *f,int (*fn)(void *),void *ctx)
{
    /* the take-back (nv2d_mesa_restart, round 6 lend tests) probes with the activation's copy */
    assert((f==&fb || f==&activation_fb) && persisted && f->generation==activation_fb.generation);probes++;return fn(ctx);
}
int fbdev_accel_diagnostic(struct vfs *v,uint64_t d,bool (*c)(void *),void *ctx,uint32_t *out)
{ (void)v;(void)d;(void)c;(void)ctx;*out=0;return -EOPNOTSUPP; }
void framebuffer_write_drain(void) { }
uint64_t ktime_cycles(void) { return 0; }
int udelay(uint32_t us) { (void)us;return 0; }
static char last_klog[256];   /* fx-gpunv A3: the last uma= record */
void klog(const char *fmt,...)
{
    if (!strstr(fmt,"uma=")) return;
    va_list a;va_start(a,fmt);vsnprintf(last_klog,sizeof(last_klog),fmt,a);va_end(a);
}
int vfs_table_init(struct vfs *v,struct vfs_table *t,unsigned drive)
{ assert(v==&filesystem && t==marker_table && drive==2);file_ops++;return init_error; }
void vfs_table_destroy(struct vfs_table *t) { assert(t==marker_table);destroys++; }
int vfs_stat(struct vfs_table *t,const char *path,struct fat_entry *out)
{
    assert(t==marker_table);file_ops++;
    char expected[96];snprintf(expected,sizeof(expected),"%snv2d%04x.cfg",fixture_settings(""),pci[0].device);
    assert(!strcmp(path,expected));
    if (stat_error) return stat_error;
    if (!exists) return -FS_ENOENT;
    out->size=file_size;return 0;
}
int vfs_open(struct vfs_table *t,const char *path,unsigned flags,enum vfs_share share,uint8_t attr)
{
    assert(t==marker_table && flags==(VFS_WRITE|VFS_CREATE) && share==VFS_DENY_ALL && !attr);
    opens++;snprintf(last_path,sizeof(last_path),"%s",path);
    if (open_error) return open_error;
    exists=true;return 7;
}
int vfs_write(struct vfs_table *t,int fd,const void *data,size_t n,size_t *done)
{
    assert(t==marker_table && fd==7 && n<sizeof(stored));
    if (write_error) return write_error;
    *done=short_write ? n-1 : n;memcpy(stored,data,*done);stored[*done]=0;file_size=(uint32_t)*done;
    return 0;
}
int vfs_truncate(struct vfs_table *t,int fd,uint64_t size)
{ assert(t==marker_table && fd==7 && !size);if (!truncate_error) file_size=0;return truncate_error; }
int vfs_commit(struct vfs_table *t,int fd)
{ assert(t==marker_table && fd==7);commits++;return commit_error; }
int vfs_close(struct vfs_table *t,int fd)
{ assert(t==marker_table && fd==7);closes++;return close_error; }
static void baseline(void)
{
    memset(&g_boot,0,sizeof(g_boot)); memset(&engine,0,sizeof(engine)); memset(&m,0,sizeof(m));
    memset(extra,0,sizeof(extra));display_test_stolen_reset();   /* a fresh boot: no stolen-memory claim */
    memset(offered,0,sizeof(offered));heap_split=false;heap_hole_phys=heap_hole_bytes=0;
    for (unsigned i=0;i<3;i++) heap_parts[i]=-1;
    register_claim=tail_claim=-1;registers=tail_mapping=NULL;register_window=tail_window=NULL;
    heap_claim=-1;heap_mapping=NULL;heap_window=NULL;heap_window_bytes=0;heap_phys=heap_bytes=0;
    quiesces=releases=revokes=0;activate_error=0;
    claims=maps=file_ops=probes=opens=commits=closes=destroys=0;allow_maps=false;
    exists=short_write=false;file_size=0;
    stat_error=init_error=open_error=commit_error=close_error=write_error=truncate_error=0;
    m.valid=true;m.width=m.height=16;m.bytes=4;m.pitch=64;
    m.tail_offset=m.scratch_offset=(8<<20)-NV2D_TAIL_BYTES;
    m.regs[0x600860/4]=0x1000;m.regs[0x10020c/4]=8<<20;
    fb=(struct fb_device){.width=16,.height=16,.pitch=64,.size=16*16*4,.mapped=m.pixels,
        .phys=0xe0000000,.bpp=32,.red_size=8,.red_pos=16,.green_size=8,.green_pos=8,
        .blue_size=8,.present=true,.handle=0,.generation=9};
    lease=(struct resource){.type=RES_MMIO,.start=fb.phys,.end=fb.phys+fb.size,
        .owner="fbdev",.generation=9,.state=RS_ACTIVE};
    pci[0]=(struct pci_func){.vendor=0x10de,.device=0x0250,.class_code=3,.command=2,
        .bar={0xf0000000,0xe0000008}};
    functions=1;g_boot.display.vram_bytes=8<<20;bar1_bytes=128u<<20;
    filesystem.volumes[2]=&volume;volume.mounted=true;volume.readonly=false;
    blocked=persisted=diagnostic_marker=false;declined="pending";native_grant=0;
    native_guards[0]=native_guards[1]=-1;
    assert(display_driver_bind(&fb)==&nv2d_driver);
}
/* Configure the model's VRAM layout independently for each transport. */
static void device_baseline(uint16_t id)
{
    baseline();
    pci[0].device=id;
    uint16_t chip=id==0x00f1 ? 0x0040 : id==0x02e0 ? 0x0391 : id;  /* bridges resolve through BAR0+1800 */
    unsigned arch=nv2d_architecture(chip);
    m.regs[0x1800/4]=((uint32_t)chip<<16)|0x10de;
    m.tail_offset=(8<<20)-nv2d_tail_bytes(arch);
    m.scratch_offset=arch>=0x40 ? (8<<20)-576*1024 : m.tail_offset;
    assert(display_driver_bind(&fb)==&nv2d_driver);
}
static void selection(void)
{
    baseline();
    for (unsigned i=0;i<nv2d_driver.match_count;i++) {
        pci[0].device=nv2d_driver.matches[i].device;
        assert(probe(&pci[0]) && display_driver_bind(&fb)==&nv2d_driver);
    }
    /* fx-nv30 round 5: GeForce 7 (016a, 0290, ...) joined the table; G80 0191 and MCP73 07e0 stay out */
    const uint16_t refuse[]={0x0018,0x0021,0x0189,0x0329,0x032f,0x00f5,0x0191,0x07e0,0xffff};
    for (unsigned i=0;i<ARRAY_SIZE(refuse);i++) {
        pci[0].device=refuse[i];assert(!probe(&pci[0]) && !display_driver_bind(&fb));
    }
    baseline();pci[0].vendor=0x12d2;assert(!probe(&pci[0]) && !display_driver_bind(&fb));
    baseline();pci[0].subclass=1;assert(!probe(&pci[0]));
    baseline();pci[0].command=0;assert(!display_driver_bind(&fb));
    baseline();pci[0].bar[1]+=0x100000;assert(!display_driver_bind(&fb));
    baseline();lease.generation=9;fb.generation++;assert(!display_driver_bind(&fb));
    baseline();lease.end--;assert(!display_driver_bind(&fb));
    baseline();lease.owner="foreign";assert(!display_driver_bind(&fb));
    baseline();functions=2;pci[1]=pci[0];assert(!display_driver_bind(&fb));
    baseline();g_boot.e820_count=1;g_boot.e820[0]=(struct ciuki_e820){.base=fb.phys,.length=8<<20,.type=CBI_E820_RAM};
    assert(!display_driver_bind(&fb));
    baseline();g_boot.e820_count=1;g_boot.e820[0]=(struct ciuki_e820){.base=0xf0000000,.length=NV2D_MMIO_BYTES,.type=CBI_E820_RAM};
    assert(!nv2d_driver.eligible(&fb)); /* BAR0 RAM alias is an extra port gate */
    baseline();assert(!claims && !maps && !file_ops && !m.traced);
}
static void policy_and_records(void)
{
    baseline();assert(transport_reviewed && ring_transport_reviewed);
    assert(eligible(&fb));
    struct ciuki_display_engine_info info;
    display_driver_info(&info);
    assert(!strcmp(info.driver_id,"nv2d") && !strcmp(info.display_name,"NVIDIA TNT-GeForce6"));
    assert(info.kind==CIUKI_ENGINE_SOFTWARE && !info.ready && !info.native_used && info.cpu_ready);
    const uint16_t approved[]={0x0322,0x0040,0x00f1,0x0091,0x01d1,0x0290,0x0391,0x016a,0x02e0};
    for (unsigned i=0;i<ARRAY_SIZE(approved);i++) {
        pci[0].device=approved[i];assert(eligible(&fb));
    }
    /* fx-gpunv A3: the sized IGPs are eligible, their memory is proved at
     * activation (uma below); the Aladdin TNT2 has no proof */
    const uint16_t uma_sized[]={0x01a0,0x01f0,0x0240,0x0242,0x03d0,0x03d5,0x0531,0x053e};
    for (unsigned i=0;i<ARRAY_SIZE(uma_sized);i++) {
        pci[0].device=uma_sized[i];assert(eligible(&fb));
    }
    pci[0].device=0x00a0;assert(!eligible(&fb) && !strcmp(declined,"uma_ownership_unproved"));
    pci[0].device=0x0250;
    g_boot.flags=CBI_F_SAFE_MODE;assert(!eligible(&fb) && !strcmp(declined,"safe_mode"));
    g_boot.flags=0;strcpy(g_boot.options,"accel=0");
    assert(!eligible(&fb) && !strcmp(declined,"boot_disabled"));
    assert(!claims && !maps && !file_ops);
}
/* fx-nv30 round 3 (D1/D2): PMC_BOOT_0 sends a board to exactly one 3D port
 * probe, the Linux v3.3 one (NV04-NV2x, PCI IDs it admits) or the Linux
 * 6.1.100 one (NV30-NV4x, NV6x IGPs); NV50+, NV03 and a lost device to none. */
static unsigned mesa_probes, nv61_probes;
int nv2d_mesa_probe(uint32_t generation) { (void)generation; mesa_probes++; return 0; }
int nv2d_nv61_probe(uint32_t generation) { (void)generation; nv61_probes++; return 0; }
static void route_3d(uint16_t id)
{
    static const struct { uint32_t boot0; int port; } route[]={
        {0x20004000u,NV2D_3D_V33},{0x20104000u,NV2D_3D_V33},{0x025000a1u,NV2D_3D_V33},{0x02a000a1u,NV2D_3D_V33},
        {0x030000a1u,NV2D_3D_NV61},{0x034000a1u,NV2D_3D_NV61},{0x040000a1u,NV2D_3D_NV61},{0x04e000a1u,NV2D_3D_NV61},
        {0x063000a1u,NV2D_3D_NV61},{0x068000a1u,NV2D_3D_NV61},{0x050000a2u,NV2D_3D_NONE},{0x0ab000a1u,NV2D_3D_NONE},
        {0x00000000u,NV2D_3D_NONE},{0xffffffffu,NV2D_3D_NONE}};
    const struct pci_func *p=display_driver_owner();
    uint32_t saved=m.regs[0];
    assert(p && p->device==id);
    for (unsigned i=0;i<ARRAY_SIZE(route);i++) {
        m.regs[0]=route[i].boot0;mesa_probes=nv61_probes=0;
        assert(nv2d_3d_port(route[i].boot0)==route[i].port);
        int e=nv2d_driver.qualify_3d(p,&activation_fb);
        int mesa=route[i].port==NV2D_3D_V33 && id>=0x0020 && id<0x0300;
        assert(mesa_probes==(unsigned)mesa && nv61_probes==(route[i].port==NV2D_3D_NV61));
        assert(e==(mesa || route[i].port==NV2D_3D_NV61 ? 0 : -ENOSYS));
    }
    m.regs[0]=saved;
}
static void activation(uint16_t id)
{
    device_baseline(id);allow_maps=true;exists=false;file_size=0;
    assert(!start(&fb,&filesystem) && !claims); /* marker first */
    assert(!attempt_begin(&filesystem));
    uint8_t saved[16*16*4];memcpy(saved,m.pixels,sizeof(saved));
    const struct accel_ops *ops=start(&fb,&filesystem);
    assert(ops==&engine.ops && engine.active && !engine.quarantined && engine.cpu_safe);
    assert(probes==1 && claims==2 && maps==4);
    assert(engine.dma==(nv2d_architecture(engine.device)>=0x30));
    assert(!engine.dma || (m.packets && engine.put==reg(NV2D_GET)/4));
    engine.ops.set_pause(&engine,pause_wait,&m);
    struct ciuki_display_engine_info info;
    display_driver_info(&info);
    assert(info.ready && info.kind==CIUKI_ENGINE_NATIVE && !info.native_used && info.cpu_ready);
    assert(!strcmp(info.display_name,"NVIDIA TNT-GeForce6"));
    assert(!memcmp(saved,m.pixels,sizeof(saved)) && io_valid(NULL));
    route_3d(id);
    assert(!attempt_end(&filesystem) && !file_size);
    assert(!ops->stop(ops->ctx));
    assert(!attempt_begin(&filesystem) && start(&fb,&filesystem)==ops);
    assert(claims==2 && maps==4 && probes==2); /* exact reservations reused */
    assert(!attempt_end(&filesystem));
    fb.generation++; assert(!io_valid(NULL));fb.generation--;
    assert(!ops->stop(ops->ctx));
    device_baseline(id);allow_maps=true;exists=false;m.drop_draw=true;
    assert(!attempt_begin(&filesystem));
    assert(start(&fb,&filesystem) && !engine.quarantined && engine.cpu_safe && file_size);
    assert(probes==1 && !attempt_end(&filesystem));
    display_driver_info(&info);
    assert(info.ready && info.cpu_ready);
    assert(!engine.ops.stop(&engine));
}
/* fx-gpunv A3 (lead decision D4 A3): an IGP binds only when its memory,
 * sized as the original drivers size it, is the device's stolen memory;
 * fx-gpunv review r1 finding 1: that answer is the shared rule
 * (display_stolen_memory, linuxdrm/stolen_kernel.c linked unchanged): the
 * E820 top-of-memory rule, every managed page reserved in the PMM, no
 * cached kernel alias, no assigned PCI memory BAR, and the range claimed in
 * the resource registry for the boot. Every other case refuses the bind
 * with one record naming the shared reason. */
static void uma_map(bool reserved)
{
    g_boot.e820_count=4;
    g_boot.e820[0]=(struct ciuki_e820){.base=0x100000,.length=0x1fef0000,.type=CBI_E820_RAM};
    g_boot.e820[1]=(struct ciuki_e820){.base=0x1fff0000,.length=0x8000,.type=3};
    g_boot.e820[2]=(struct ciuki_e820){.base=0x1fff8000,.length=0x8000,.type=4};
    g_boot.e820[3]=reserved ? (struct ciuki_e820){.base=0x20000000,.length=8u<<20,.type=2}
                            : (struct ciuki_e820){.base=0xfec00000,.length=0x1400000,.type=2};
}
static void uma_device(uint16_t id,bool reserved)
{
    device_baseline(id);allow_maps=true;exists=false;file_size=0;
    functions=2;pci[1]=(struct pci_func){.vendor=0x10de,.device=0x01eb,.bus=0,.dev=0,.fn=1,.class_code=5};
    bridge_value=id==0x01a0 ? 7u<<6 : 7u<<4;   /* 8 MiB */
    bridge_reads=bridge_offset=0;bridge_error=0;bridge_bar_bytes=0;bridge_bar_extra_flags=0;cached_alias=false;
    alias_base=alias_bytes=0;pmm_lent_page=UINT32_MAX;reserved_questions=0;
    last_klog[0]=0;uma_map(reserved);
    assert(!attempt_begin(&filesystem));
}
static void uma_refused(const char *proof)
{
    assert(!start(&fb,&filesystem) && !engine.active && !strcmp(declined,"uma_stolen_unproved"));
    assert(strstr(last_klog,"[accel] driver=nv2d uma=refused") && strstr(last_klog,proof));
    assert(!attempt_end(&filesystem));
}
/* The registry's "stolen-memory" claims over [start, end). */
static unsigned stolen_claims(uint32_t start,uint32_t end)
{
    unsigned n=0;
    for (unsigned i=0;i<32;i++)
        if (extra[i].state!=RS_RELEASED && extra[i].owner && !strcmp(extra[i].owner,"stolen-memory")) {
            assert(extra[i].type==RES_MMIO && extra[i].start==start && extra[i].end==end);
            n++;
        }
    return n;
}
static void uma(uint16_t id)
{
    for (int reserved=0;reserved<2;reserved++) {
        uma_device(id,reserved);
        const struct accel_ops *ops=start(&fb,&filesystem);
        assert(ops==&engine.ops && engine.active && !engine.quarantined && active_vram==(8u<<20));
        assert(strstr(last_klog,"uma=owned") && strstr(last_klog,"bytes=8388608 base=0x20000000") &&
               strstr(last_klog,reserved ? "proof=e820_reserved" : "proof=top_of_memory"));
        assert(alias_base==0x20000000u && alias_bytes==(8u<<20) && reserved_questions==(8u<<20)/4096u);
        if (id==0x01a0 || id==0x01f0) assert(bridge_reads==1 && bridge_offset==(id==0x01a0 ? 0x7cu : 0x84u));
        else assert(!bridge_reads);
        /* The boot's claim: a CardBus window (or any other claim) inside it
         * is refused; the owner's stop keeps it, its next start reuses it. */
        assert(stolen_claims(0x20000000u,0x20800000u)==1);
        assert(registry_claim(RES_MMIO,0x20400000u,0x20401000u,"pccard",false)==-EBUSY);
        assert(!attempt_end(&filesystem) && !ops->stop(ops->ctx));
        assert(stolen_claims(0x20000000u,0x20800000u)==1);
        assert(!attempt_begin(&filesystem) && start(&fb,&filesystem)==&engine.ops);
        assert(strstr(last_klog,"uma=owned") && stolen_claims(0x20000000u,0x20800000u)==1);
        assert(!attempt_end(&filesystem) && !engine.ops.stop(&engine));
    }
    if (id==0x01a0 || id==0x01f0) {
        uma_device(id,false);functions=1;uma_refused("proof=uma_bridge_absent");
        uma_device(id,false);bridge_error=-ENODEV;uma_refused("proof=uma_bridge_absent");
    } else {
        uma_device(id,false);m.regs[0x10020c/4]=0;uma_refused("proof=uma_size_unread");
    }
    /* The derivation's refusals (no shared question asked) */
    uma_device(id,false);g_boot.e820[2].length=0x7000;uma_refused("proof=uma_top_unaligned");
    assert(!reserved_questions && !stolen_claims(0,0));
    uma_device(id,false);g_boot.e820_count=0;uma_refused("proof=uma_map_absent");
    /* The shared answer's refusals, nothing claimed */
    uma_device(id,false);g_boot.e820[3]=(struct ciuki_e820){.base=0x20400000,.length=0x1000,.type=5};
    uma_refused("proof=e820_firmware");
    assert(!stolen_claims(0,0));
    uma_device(id,false);pmm_lent_page=0x20400000u;uma_refused("proof=pmm_owned");
    uma_device(id,false);cached_alias=true;uma_refused("proof=cached_alias");
    uma_device(id,false);pci[1].bar[0]=0x20400000;bridge_bar_bytes=0x1000;uma_refused("proof=pci_bar");
    assert(!stolen_claims(0,0));
    uma_device(id,false);pci[1].bar[0]=0x20400001;bridge_bar_bytes=0x100;   /* an I/O BAR: no memory */
    assert(start(&fb,&filesystem)==&engine.ops && !attempt_end(&filesystem) && !engine.ops.stop(&engine));
    uma_device(id,false);pci[1].bar[0]=0x20400000;bridge_bar_bytes=0x1000;bridge_bar_extra_flags=PCI_RES_UNSET;
    assert(start(&fb,&filesystem)==&engine.ops && !attempt_end(&filesystem) && !engine.ops.stop(&engine));
    /* A live claim inside the range before the bind (a CardBus window the
     * PC Card port placed first): "claimed", and the window stays. */
    uma_device(id,false);
    int window=registry_claim(RES_MMIO,0x20400000u,0x20401000u,"pccard",false);
    assert(window>0);
    uma_refused("proof=claimed");
    assert(!stolen_claims(0,0) && extra[window-1].state==RS_CLAIMED);
    /* Another range of the same boot already claimed: "other_range_claimed" */
    uma_device(id,false);
    const char *why=NULL;
    assert(!display_stolen_memory(0x20000000u,4u<<20,&why) && !strcmp(why,"top_of_memory"));
    uma_refused("proof=other_range_claimed");
    assert(stolen_claims(0x20000000u,0x20400000u)==1);
    bridge_bar_bytes=0;bridge_bar_extra_flags=0;cached_alias=false;pmm_lent_page=UINT32_MAX;functions=1;
    display_test_stolen_reset();
    printf("nv2d adapter UMA %04x: binds on the E820 top-of-memory hole and on a reserved entry (8 MiB at 512 MiB) "
           "through the shared stolen-memory answer, which claims the range for the boot (a window inside "
           "refused, the stop keeps it, the restart reuses it); refuses with one record: bridge/size unread, "
           "unaligned top, no map, e820_firmware, pmm_owned, cached_alias, pci_bar, claimed, other_range_claimed "
           "(I/O and unset BARs ignored) PASS\n",id);
}
/* fx-nv30 round 6 (the DOS hand-off adopted by the v3.3 port; design
 * f7-family-nvidia-nv30.md 18.1-18.2): both ports lend the engines with
 * their owner stop, the take-back forgets it, and the 3D heap claim lives
 * from a port's begin to its clean unload, so a later, larger mode's
 * framebuffer is never blocked by it. */
static unsigned owner_stops;
static int owner_stop_fixture(void *ctx)
{ assert(ctx==&owner_stops);owner_stops++;nv2d_mesa_unlend();return 0; }
static void lend_and_heap(uint16_t id)
{
    device_baseline(id);allow_maps=true;exists=false;
    assert(!attempt_begin(&filesystem) && start(&fb,&filesystem)==&engine.ops && claims==2);
    assert(nv2d_mesa_lend(NULL,NULL)==-EINVAL && engine.active && !engine.lent);
    assert(!nv2d_mesa_lend(owner_stop_fixture,&owner_stops));
    assert(engine.lent && !engine.active && engine.port_stop==owner_stop_fixture && engine.port_ctx==&owner_stops);
    assert(!nv2d_mesa_restart() && !engine.lent && !engine.port_stop && !engine.port_ctx && engine.active);
    assert(!nv2d_nv61_lend(owner_stop_fixture,&owner_stops) && engine.port_stop==owner_stop_fixture);
    /* nv2d's stop while lent runs the owner stop, then proves PFIFO off. */
    owner_stops=0;assert(!engine.ops.stop(&engine) && owner_stops==1 && !engine.lent && !engine.port_stop);
    assert(engine.cpu_safe && !engine.active);
    assert(!nv2d_mesa_restart() && engine.active);
    /* The heap: claimed for a port's load, released after its unload. */
    uint32_t tail=nv2d_tail_bytes(nv2d_architecture(engine.device)), top=(8u<<20)-tail;
    volatile uint8_t *h1=nv2d_mesa_heap(1u<<20,top-(1u<<20));
    assert(h1 && claims==3 && extra[2].state==RS_ACTIVE && !strcmp(extra[2].owner,"nouveau-heap"));
    assert(nv2d_mesa_heap(1u<<20,top-(1u<<20))==h1 && !nv2d_mesa_heap(2u<<20,top-(2u<<20)));
    /* A larger mode's framebuffer (3 MiB, the old one's claim gone with
     * the mode set) conflicts with the held claim... */
    lease.state=RS_RELEASED;
    assert(registry_claim(RES_MMIO,fb.phys,fb.phys+(3u<<20),"fbdev-next",false)==-EBUSY);
    assert(!nv2d_mesa_heap_release() && quiesces==1 && releases==1 && revokes==1 && extra[3-1].state==RS_RELEASED);
    /* ...and claims once the port released it. */
    int next=registry_claim(RES_MMIO,fb.phys,fb.phys+(3u<<20),"fbdev-next",false);
    assert(next>0 && !registry_release(next,9));
    lease.state=RS_ACTIVE;
    /* The new mode's layout claims its own heap with the same window. */
    void *window=heap_window;
    volatile uint8_t *h2=nv2d_mesa_heap(3u<<20,top-(3u<<20));
    assert(h2 && heap_window==window && heap_phys==fb.phys+(3u<<20));
    assert(!nv2d_mesa_heap_release() && !nv2d_mesa_heap_release() && releases==3);
    /* Refusals: below the scanout, beyond the owner's tail. */
    assert(!nv2d_mesa_heap(0,1u<<20) && !nv2d_mesa_heap(1u<<20,top) && heap_claim<0);
    /* A claim that cannot be activated is quarantined and never reused. */
    activate_error=-EIO;
    assert(!nv2d_mesa_heap(1u<<20,2u<<20) && heap_claim>0 && extra[heap_claim-1].state==RS_QUARANTINED);
    activate_error=0;
    assert(!nv2d_mesa_heap(1u<<20,2u<<20) && nv2d_mesa_heap_release()==-EIO);
    assert(!attempt_end(&filesystem));
    assert(!engine.ops.stop(&engine));
}
static void activation_refusals(uint16_t id)
{
    /* Refusals reach their predicates rather than a transport constant. */
    device_baseline(id);allow_maps=true;exists=false;m.regs[0x600860/4]=0;
    assert(!attempt_begin(&filesystem) && !start(&fb,&filesystem) && !engine.touched);
    device_baseline(id);allow_maps=true;exists=false;m.regs[0x600800/4]=64;
    assert(!attempt_begin(&filesystem) && !start(&fb,&filesystem) && !engine.touched);
    device_baseline(id);fb.bpp=24;assert(!eligible(&fb) && !claims);
    device_baseline(id);allow_maps=true;exists=false;m.regs[0x3220/4]=1;
    assert(!attempt_begin(&filesystem) && !start(&fb,&filesystem) && !engine.touched);
    if (id==0x0040 || id==0x00f1) {
        /* fx-nv30 round 9 (design 21.1): a firmware figure below the VRAM is
         * the 2D window on NV40 too (the instance storage at VRAM's end is
         * reached through BAR0 PRAMIN only); before, "instance_extent_unproved" */
        device_baseline(id);allow_maps=true;exists=false;g_boot.display.vram_bytes=4<<20;
        unsigned arch=nv2d_architecture(id==0x00f1 ? 0x0040 : id);
        m.tail_offset=(4<<20)-nv2d_tail_bytes(arch);m.scratch_offset=(4<<20)-576*1024;
        assert(!attempt_begin(&filesystem) && start(&fb,&filesystem)==&engine.ops);
        assert(active_vram==(4u<<20) && tail_phys==fb.phys+(4u<<20)-tail_bytes && reg(0x712004)==(4u<<20)-1);
        assert(!attempt_end(&filesystem) && !engine.ops.stop(&engine));
    }
    if (id==0x00f1) {
        device_baseline(id);allow_maps=true;m.regs[0x1800/4]=0x019110de;   /* G80 behind the bridge */
        assert(!attempt_begin(&filesystem) && !start(&fb,&filesystem));
        assert(!strcmp(declined,"chipset_unproved") && !engine.touched && !m.traced && claims==1);
    }
}
static bool framebuffer_idle_fixture(int h,gen_t g) { (void)h;(void)g;return !fb.present; }
static void native_handoff(bool consume)
{
    device_baseline(0x0250);allow_maps=true;exists=false;
    assert(!attempt_begin(&filesystem) && start(&fb,&filesystem)==&engine.ops);
    assert(!attempt_end(&filesystem) && nv2d_mesa_native_ready(&fb));
    struct nv2d_mesa_view view;
    assert(nv2d_mesa_native_begin(&view)==-EBUSY && engine.active);
    assert(!engine.ops.stop(&engine));
    assert(nv2d_mesa_native_begin(&view)==-EBUSY); /* framebuffer still live */
    fb.present=false;
    assert(nv2d_mesa_native_begin(&view)==-EBUSY); /* no registry idle proof */
    lease.state=RS_QUIESCING;
    fb.generation++;
    assert(nv2d_mesa_native_begin(&view)==-EBUSY);fb.generation--;
    assert(!nv2d_mesa_native_begin(&view) && native_grant==1 && io_valid(NULL));
    assert(lease.state==RS_RELEASED && tail_claim<0 && !tail_mapping && heap_claim<0);
    assert(!fb.present && view.bar1==activation_fb.phys && view.vram_bytes==active_vram);
    assert(!eligible(&fb) && nv2d_mesa_native_begin(&view)==-EBUSY);
    /* The entire BAR1 has no live child claim at the POST boundary. */
    int whole=registry_claim(RES_MMIO,view.bar1,view.bar1+bar1_bytes,"bios-test",false);
    assert(whole>0 && !registry_release(whole,9));
    assert(!nv2d_mesa_native_heap(1u<<20,4u<<20) && native_grant==2 && io_valid(NULL));
    assert(nv2d_mesa_native_heap(1u<<20,4u<<20)==-EBUSY);
    assert(registry_claim(RES_MMIO,view.bar1,view.bar1+4096,"intruder",false)==-EBUSY);
    assert(registry_claim(RES_MMIO,view.bar1+(6u<<20),view.bar1+(6u<<20)+4096,"intruder",false)==-EBUSY);
    assert(nv2d_mesa_heap(1u<<20,4u<<20));
    assert(nv2d_mesa_native_end()==-EIO); /* BO backing must still be retained */
    assert(!nv2d_mesa_native_publish(2u<<20,2u*4096) && heap_split);
    int hole=heap_parts[1];gen_t hole_gen=heap_part_generations[1];
    assert(!strcmp(offered[hole-1],"fbdev") && extra[hole-1].state==RS_QUARANTINED);
    if (consume) {
        int frame=registry_claim(RES_MMIO,heap_hole_phys,heap_hole_phys+heap_hole_bytes,"fbdev",false);
        assert(frame==hole && extra[frame-1].generation!=hole_gen);
        fb.phys=heap_hole_phys;fb.size=heap_hole_bytes;fb.handle=frame;fb.generation=extra[frame-1].generation;
        assert(!registry_activate(frame,fb.generation));fb.present=true;
        fb.mapped=(uint8_t *)heap_window+(heap_hole_phys-heap_phys);
        assert(!nv2d_mesa_native_cpu_begin(&fb) && heap_front_live && front_view_live);
        assert(!nv2d_mesa_native_cpu_begin(&fb)); /* one retained view, same generation */
        struct fb_device stale=fb;stale.generation++;
        assert(nv2d_mesa_native_cpu_begin(&stale)==-EIO);
        assert(nv2d_mesa_native_reclaim()==-EBUSY);
        assert(registry_quiesce(frame,fb.generation,framebuffer_idle_fixture)==-EBUSY);
        unsigned old_revokes=revokes;
        assert(!nv2d_mesa_native_cpu_end() && !heap_front_live && !front_view_live && revokes==old_revokes+1);
        assert(!nv2d_mesa_native_cpu_end());
        assert(nv2d_mesa_native_reclaim()==-EIO); /* live fbdev alias cannot be borrowed */
        fb.present=false;assert(!registry_quiesce(frame,fb.generation,framebuffer_idle_fixture));
    }
    assert(!nv2d_mesa_native_reclaim() && extra[heap_parts[1]-1].state==RS_ACTIVE);
    assert(!offered[heap_parts[1]-1] && heap_part_generations[1]!=hole_gen);
    /* A refused sleep can re-offer the reclaimed front with all temporary
     * aliases retired, then reclaim it again without an old grant. */
    gen_t reclaimed = heap_generation;
    assert(!nv2d_mesa_native_publish(2u<<20,2u*4096));
    assert(extra[heap_parts[1]-1].state==RS_QUARANTINED && !strcmp(offered[heap_parts[1]-1],"fbdev"));
    assert(!nv2d_mesa_native_reclaim() && heap_generation!=reclaimed);
    /* A mode change can move and resize the BO. The old split is joined
     * without a free/reclaim gap, then a different exact front is offered. */
    assert(!nv2d_mesa_native_publish(3u<<20,4u*4096));
    assert(heap_hole_phys==view.bar1+(3u<<20) && heap_hole_bytes==4u*4096);
    assert(!nv2d_mesa_native_reclaim());
    /* Successful retained sleep returns every BAR1 claim, including tail,
     * without unloading BAR0/device; POST precedes fresh heap claims. */
    assert(!nv2d_mesa_heap_release() && !nv2d_mesa_native_pause() && native_grant==1 && io_valid(NULL));
    whole=registry_claim(RES_MMIO,view.bar1,view.bar1+bar1_bytes,"resume-bios-test",false);
    assert(whole>0 && !registry_release(whole,9));
    assert(!nv2d_mesa_native_heap(1u<<20,4u<<20) && nv2d_mesa_heap(1u<<20,4u<<20));
    assert(!nv2d_mesa_heap_release() && !nv2d_mesa_native_end() && !native_grant);
    assert(native_guards[0]<0 && native_guards[1]<0);
    assert(!io_valid(NULL)); /* the renderer never accepts the revoked old frame */
    lease.state=RS_ACTIVE;fb=activation_fb;fb.present=true;
    assert(!attempt_begin(&filesystem) && io_valid(NULL) && !nv2d_mesa_restart());
    assert(!attempt_end(&filesystem));
    assert(!engine.ops.stop(&engine));
    puts("nv2d native: stopped writer, exact revoked generation, whole BAR1 before heap, restoration/reuse PASS");
}
/* fx-nv30 round 9 (directive "Round 9"; design 21.1): a board with more
 * VRAM than BAR1 (512 MiB GeForce 6/7, 256 MiB BAR1) gets its 2D in the
 * BAR-sized window, as xf86-video-nv clamps (nv_setup.c:319-320) and places
 * every limit at FbMapSize - 1 (nv_hw.c:962, 978, 1000, 1186-1187), whether
 * the firmware reports the whole VRAM or the BAR's size. Without the
 * registry's BAR1 size a 512 MiB figure from the firmware would reach past
 * 4 GiB (BAR1 at 0xe0000000) and the board is refused, as before. */
static void larger_than_bar(uint16_t id)
{
    static const uint32_t firmware[]={512u<<20,256u<<20};
    unsigned arch=nv2d_architecture(id==0x00f1 ? 0x0040 : id);
    for (unsigned i=0;i<ARRAY_SIZE(firmware);i++) {
        device_baseline(id);allow_maps=true;exists=false;file_size=0;
        m.regs[0x10020c/4]=512u<<20;bar1_bytes=256u<<20;g_boot.display.vram_bytes=firmware[i];
        m.tail_offset=(256u<<20)-nv2d_tail_bytes(arch);
        m.scratch_offset=arch>=0x40 ? (256u<<20)-576*1024 : m.tail_offset;
        assert(eligible(&fb) && !attempt_begin(&filesystem));
        assert(start(&fb,&filesystem)==&engine.ops && engine.active && !engine.quarantined);
        assert(active_vram==(256u<<20) && tail_phys==fb.phys+(256u<<20)-tail_bytes);
        assert(extra[1].start==tail_phys && extra[1].end==(uint64_t)fb.phys+(256u<<20));
        /* every limit the window's: the VRAM DMA object, PGRAPH, tiles */
        assert(reg(0x712004)==(256u<<20)-1);
        assert(!engine.dma || engine.ring_offset<(256u<<20));
        struct nv2d_mesa_view v;
        assert(!nv2d_mesa_view(&v) && v.vram_bytes==(256u<<20) && v.bar1_bytes==(256u<<20));
        assert(!attempt_end(&filesystem) && !engine.ops.stop(&engine));
    }
    /* the BAR1 size unknown and a 512 MiB firmware figure: [BAR1, +512 MiB)
     * reaches 4 GiB, the ownership check refuses the board untouched */
    device_baseline(id);allow_maps=true;exists=false;
    m.regs[0x10020c/4]=512u<<20;bar1_bytes=0;g_boot.display.vram_bytes=512u<<20;
    assert(!eligible(&fb) && !strcmp(declined,"ownership_or_format") && !claims && !m.traced);
}
static void markers(void)
{
    baseline();bool previous;
    assert(!marker(&filesystem,false,true,&previous) && !previous && !opens);
    assert(!marker(&filesystem,false,false,&previous) && !previous);
    assert(!strcmp(stored,"driver=nv2d\npci=10de:0250\nstate=attempt\n"));
    assert(opens==1 && commits==1 && closes==1 && file_size);
    unsigned n=opens;
    assert(!marker(&filesystem,false,false,&previous) && previous && n==opens);
    assert(!marker(&filesystem,false,true,&previous) && previous && n==opens);
    persisted=false;assert(!attempt_end(&filesystem) && n==opens); /* cannot clear an unowned marker */
    persisted=true;assert(!attempt_end(&filesystem) && !file_size && !persisted);
    assert(!marker(&filesystem,false,false,&previous));
    engine.quarantined=true;assert(attempt_end(&filesystem)==-EIO && file_size);
    engine.quarantined=false;blocked=true;assert(attempt_end(&filesystem)==-EIO);
    blocked=false;diagnostic_marker=true;assert(attempt_end(&filesystem)==-EIO);
    diagnostic_marker=false;exists=false;file_size=0;
    volume.readonly=true;assert(marker(&filesystem,false,false,&previous)==-FS_EROFS);
    volume.readonly=false;stat_error=-FS_EIO;
    assert(marker(&filesystem,false,false,&previous)==-FS_EIO);
    stat_error=0;init_error=-FS_EIO;
    assert(marker(&filesystem,false,false,&previous)==-FS_EIO);
    init_error=0;open_error=-FS_EIO;
    assert(marker(&filesystem,false,false,&previous)==-FS_EIO);
    open_error=0;short_write=true;
    assert(marker(&filesystem,false,false,&previous)==-FS_EIO);
    short_write=false;exists=false;commit_error=-FS_EIO;
    assert(marker(&filesystem,false,false,&previous)==-FS_EIO && file_size);
    commit_error=0;exists=false;close_error=-FS_EIO;
    assert(marker(&filesystem,false,false,&previous)==-FS_EIO && file_size);
    close_error=0;exists=false;write_error=-FS_EIO;
    assert(marker(&filesystem,false,false,&previous)==-FS_EIO);
    write_error=0;truncate_error=-FS_EIO;
    assert(marker(&filesystem,true,false,&previous)==-FS_EIO);
    assert(destroys && closes && !strcmp(last_path,fixture_settings("nv2d0250.cfg")));
}
/* fx-kmod K2: NVIDIA.CKM. The stub is nominated from the manifest alone (no module code), the fake load
 * commits the real provider, start works on the NV25 model, the unload query refuses while a DOS full
 * screen is up, stop keeps only the two claims pinned for the next start (map_claim), exit returns them
 * with the register and tail windows (and the Mesa platform its own), and a reload claims and starts. */
static const struct kfam_meta metas[]={KFAM_META(nv2d_driver)};
static void module_lifecycle(void)
{
    kfam_declarations(&ckm_module,0,&metas[0]);
    assert(ckm_module.exit==nv2d_module_exit && !ckm_module.init);
    device_baseline(0x0250);                                   /* binds: the fake load commits */
    display_driver_unbind(); kfam_enters=kfam_leaves=0;
    const struct display_driver *stub=kfam_nominate(&fb);
    assert(stub && display_driver_is_stub(stub) && !stub->probe && !stub->start && !stub->eligible);
    assert(!strcmp(stub->id,"nv2d") && stub->match_count==nv2d_driver.match_count && !claims && !maps);
    assert(display_driver_bind(&fb)==&nv2d_driver && display_driver_bound()==&nv2d_driver);
    allow_maps=true; exists=false; file_size=0; window_releases=mesa_module_releases=0;
    assert(!attempt_begin(&filesystem));
    const struct accel_ops *ops=start(&fb,&filesystem);
    assert(ops==&engine.ops && engine.active && claims==2 && maps==4);
    kfam_fullscreen=1; assert(!strcmp(kfam_query(),"busy_fullscreen")); kfam_fullscreen=0; assert(!kfam_query());
    nv2d_module_exit(); assert(!window_releases && !mesa_module_releases && register_claim>=0);   /* live */
    assert(!attempt_end(&filesystem) && !ops->stop(ops->ctx) && !engine.active);
    assert(register_claim>=0 && tail_claim>=0 && heap_claim<0);   /* pinned for the next start, no heap */
    assert(nv2d_driver.unbind_ready && !nv2d_driver.unbind_ready());
    mesa_pending_end=true;mesa_unload_result=-EBUSY;
    unsigned maintained=mesa_maintains;
    assert(!nv2d_driver.unbind_ready() && !mesa_pending_end && mesa_maintains==maintained+1);
    mesa_unload_result=-EBUSY;
    assert(nv2d_driver.unbind_ready()==-EBUSY);
    nv2d_module_exit();assert(!window_releases && !releases && register_claim>=0 && tail_claim>=0);
    mesa_unload_result=0;
    nv2d_module_exit();
    assert(register_claim<0 && tail_claim<0 && !registers && !tail_mapping && releases==2);
    assert(window_releases==2 && mesa_module_releases==1 && !register_window && !tail_window && !heap_window);
    nv2d_module_exit(); assert(window_releases==2 && releases==2);             /* nothing left to give back */
    display_driver_unbind(); assert(!display_driver_bound());
    device_baseline(0x0250); allow_maps=true; exists=false; file_size=0;     /* reload */
    assert(!attempt_begin(&filesystem) && start(&fb,&filesystem)==&engine.ops && claims==2 && maps==4);
    assert(!attempt_end(&filesystem) && !engine.ops.stop(&engine)); nv2d_module_exit();
    assert(register_claim<0 && tail_claim<0 && window_releases==4 && kfam_enters==kfam_leaves);
    puts("nv2d adapter: NVIDIA.CKM stub nomination, bind, start, query, stop, exit (pinned claims and windows), reload PASS");
}
/* fx-nvops round A6 (design 33.1): the driver's power op outside the
 * presenter. The 6.1 port's answer stands when it ran the cycle (0) or
 * refused it (-errno, display.c's stop path); its 1 (not its cycle: no DDX
 * left, another board, the stop path) gives the firmware's state
 * save/restore, as display.c calls it for a driver without the op. */
static int nv61_power_answer, nv61_power_calls, firmware_power_calls;
static bool nv61_power_resume;
int nv2d_nv61_power(bool resume) { nv61_power_calls++; nv61_power_resume=resume; return nv61_power_answer; }
int biosvm_video_power_state(bool restore) { firmware_power_calls++; return restore ? 7 : 5; }
static void power_op(void)
{
    struct fb_device fb={0};
    assert(nv2d_driver.power);
    int saved_port=board_port;
    board_port=NV2D_3D_V33;   /* an NV04-NV2x board: the firmware's, the 6.1 port not asked */
    nv61_power_answer=0;
    assert(nv2d_driver.power(&fb,false)==5 && firmware_power_calls==1 && !nv61_power_calls);
    firmware_power_calls=0;
    board_port=NV2D_3D_NV61;
    assert(nv2d_driver.power(&fb,false)==0 && nv61_power_calls==1 && !nv61_power_resume && !firmware_power_calls);
    nv61_power_answer=-EBUSY;
    assert(nv2d_driver.power(&fb,true)==-EBUSY && nv61_power_calls==2 && nv61_power_resume && !firmware_power_calls);
    nv61_power_answer=-EIO;
    assert(nv2d_driver.power(&fb,true)==-EIO && !firmware_power_calls);
    nv61_power_answer=1;
    assert(nv2d_driver.power(&fb,false)==5 && nv2d_driver.power(&fb,true)==7 && firmware_power_calls==2 &&
           nv61_power_calls==5);
    board_port=saved_port;
    puts("nv2d power op: the 6.1 port's cycle or refusal stands, otherwise the firmware's state save/restore PASS");
}
int main(void)
{
    kfam_load(&ckm_module,metas,1,NULL,0);
    power_op();
    selection();policy_and_records();
    const uint16_t devices[]={0x0250,0x0322,0x0040,0x00f1,0x0091,0x01d1,0x0291,0x0391,0x02e0};
    for (unsigned i=0;i<ARRAY_SIZE(devices);i++) {
        activation(devices[i]);activation_refusals(devices[i]);
    }
    larger_than_bar(0x0040);larger_than_bar(0x0091);larger_than_bar(0x0291);larger_than_bar(0x0322);
    uma(0x01a0);uma(0x01f0);uma(0x0240);uma(0x03d0);uma(0x0531);   /* fx-gpunv A3 */
    lend_and_heap(0x0250);   /* NV25: the Linux v3.3 port */
    lend_and_heap(0x0040);   /* NV40: the Linux 6.1.100 port */
    native_handoff(false);native_handoff(true);
    markers();
    module_lifecycle();
    puts("nv2d adapter: exact PCI table, registry ownership/refusal, approved PIO/NV30/NV40/bridge DM9 pass/mismatch, independent refusals, generic display identity and durable marker failure paths, lend with owner stops and the per-load 3D heap claim, a 512 MiB board in its 256 MiB BAR1 window (round 9) PASS");
    return 0;
}
