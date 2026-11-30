#include "boot_buffers_fixture.h"
/* Production SiS DDX owner/resource/marker glue on the same device model.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/swdib.h>
#include "sis_ddx_model.h"
static struct sis_chip chip;
#define CIUKI_SIS_HOST 1
#include "../../src/kernel/drivers/video/sis/register.c"
#include "../../src/kernel/drivers/video/registry.c"
#include "../../src/kernel/drivers/video/sis/module.c"
#include "kmod_family_fixture.h"
static unsigned sis3d_releases;
void sis3d_module_release(void) { sis3d_releases++; }   /* sis3d_owner.c is not part of this model */
/* fx-kmod K2: the exit joins the 3D owner's qualification worker first, unconditionally (lane unbind). */
static unsigned joins3d;
int sis3d_probe_join(void) { joins3d++; return 0; }
const struct render3d_backend *sis3d_backend(void) { return 0; }
void sis3d_bind_vfs(struct vfs *v) { (void)v; }
void sis3d_boot_diagnostic(struct sis_engine *s,const struct fb_device *fb) { (void)s; (void)fb; }
int sis3d_owner_stop(struct sis_engine *s) { assert(s->cpu_safe && !s->cursor_enabled); return 0; }
/* fx-sis315: the 3D session unit (sis315_3d_gl.c) is not part of this model. */
int sis315_3d_stop(void) { return 0; }
void sis315_3d_bind_vfs(struct vfs *v) { (void)v; }
void sis315_3d_module_release(void) {}
/* fx-sis315 round 3: the admitted descriptor's backend and the provider's attempt_retire hook. */
const struct render3d_backend *sis315_3d_backend(void) { return 0; }
int sis315_3d_attempt_retire(struct vfs *v) { (void)v; return 0; }
const struct display_driver s3savage_driver={0};
struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks;
bool g_cpu_tsc;
uint64_t g_tsc_per_ms;
static unsigned checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#c); failures++; } } while (0)
static struct fb_device display;
static struct pci_func cards[2];
static unsigned card_count, presenter, probes, claims, maps, revokes;
static bool claim_failure, mapping_failure, activation_failure;
static struct resource resources[64];
static unsigned resource_count;
uint32_t sis_host_read(unsigned off,unsigned width) { return chip_read(&chip,off,width); }
void sis_host_write(unsigned off,unsigned width,uint32_t value) { chip_write(&chip,off,width,value); }
uint8_t sis_host_index_read(bool cr,uint8_t i) { return chip.indexed[(cr ? 0x54 : 0x44)/2][i]; }
void sis_host_index_write(bool cr,uint8_t i,uint8_t v) { chip.indexed[(cr ? 0x54 : 0x44)/2][i]=v; }
uint64_t sis_host_now(void) { return chip_now(&chip); }
int display_fullscreen_checkpoint(const char *step,int result) { (void)step; return result; }
bool vmm_cache_alias_ok(uint32_t physical,uint32_t bytes,uint32_t flags)
{ (void)physical;(void)bytes;(void)flags; return true; }
uint8_t sis_host_in(uint16_t port) { return chip_in(&chip,port); }
void sis_host_out(uint16_t port,uint8_t value) { chip_out(&chip,port,value); }
uint32_t sis_host_config(const struct pci_func *p,unsigned off)
{ uint32_t v; if(p->class_code==3) chip_config(&chip,off,&v); else chip_pci_read(&chip,p->bus,p->dev,p->fn,off,&v); return v; }
void sis_host_config_write(const struct pci_func *p,unsigned off,unsigned width,uint32_t v)
{ assert(!chip_pci_write(&chip,p->bus,p->dev,p->fn,off,width,v)); }
const uint8_t *sis_host_bios(void) { return NULL; }
static uint8_t fake_index_read(void *ctx,bool cr,uint8_t index)
{ struct sis_chip *c=ctx; return c->indexed[(cr ? 0x54 : 0x44)/2][index]; }
static void fake_index_write(void *ctx,bool cr,uint8_t index,uint8_t v)
{ struct sis_chip *c=ctx; c->indexed[(cr ? 0x54 : 0x44)/2][index]=v; }
static void fake_drain(void *ctx) { (void)ctx; }
unsigned pci_count(void) { return card_count; }
const struct pci_func *pci_get(unsigned i) { return i<card_count ? &cards[i] : 0; }
unsigned registry_count(void) { return resource_count; }
const struct resource *registry_get(unsigned i) { return i<resource_count ? &resources[i] : 0; }
bool registry_valid(int h,gen_t gen)
{ return h>=0 && (unsigned)h<resource_count && resources[h].generation==gen && resources[h].state==RS_ACTIVE; }
int registry_claim(enum res_type type,uint32_t first,uint32_t end,const char *name,bool shared)
{
    CHECK(!presenter && !shared); claims++;
    if (claim_failure) return -EBUSY;
    CHECK(resource_count<ARRAY_SIZE(resources));
    unsigned n=resource_count++;
    resources[n]=(struct resource){type,first,end,name,100+n,RS_CLAIMED,false};
    return (int)n;
}
int registry_activate(int h,gen_t gen)
{ CHECK(!presenter && resources[h].generation==gen); if (activation_failure) return -EIO; resources[h].state=RS_ACTIVE; return 0; }
int registry_quiesce(int h,gen_t gen,registry_idle_proof_fn proof)
{ CHECK(resources[h].generation==gen && resources[h].state==RS_ACTIVE); CHECK(!presenter || (!engine.active && engine.cpu_safe)); if (!proof(h,gen)) return -EIO; resources[h].state=RS_QUIESCING; return 0; }
int registry_release(int h,gen_t gen)
{ CHECK((!presenter || (!engine.active && engine.cpu_safe)) && resources[h].generation==gen && (resources[h].state==RS_CLAIMED || resources[h].state==RS_QUIESCING)); resources[h].state=RS_RELEASED; return 0; }
int registry_quarantine(int h,gen_t gen)
{ CHECK(resources[h].generation==gen); resources[h].state=RS_QUARANTINED; return 0; }
void *vmm_replace_mmio(void *,uint32_t,uint32_t,uint32_t);
void *vmm_replace_framebuffer(void *window,uint32_t capacity,uint32_t phys,uint32_t size)
{ return vmm_replace_mmio(window,capacity,phys,size); }
void *vmm_reserve_mmio(uint32_t size)
{ CHECK(!presenter); return size==SIS_MMIO_BYTES ? (void *)chip.mmio : size==65536 ? chip.vga : chip.vram; }
void *vmm_replace_mmio(void *window,uint32_t capacity,uint32_t phys,uint32_t size)
{ CHECK(!presenter && window && size<=capacity && phys); maps++; return mapping_failure ? 0 : window; }
static unsigned window_releases; static uint32_t window_released_bytes;
void vmm_release_mmio(void *window,uint32_t capacity)
{ CHECK(window && (capacity==SIS_MMIO_BYTES || capacity==65536 || capacity==SIS_TEST_VRAM)); window_releases++; window_released_bytes+=capacity; }
void vmm_revoke_mmio(void *p,uint32_t size) { CHECK((!presenter || (!engine.active && engine.cpu_safe)) && p && size); revokes++; }
const struct fb_device *fbdev_get(void) { return &display; }
unsigned fbdev_native_capabilities(void) { return sis_capabilities(&engine); }
bool fbdev_cpu_ready(void) { return sis_cpu_ready(&engine); }
void framebuffer_write_drain(void) { (void)0; }
uint64_t ktime_cycles(void) { return chip.now; }
void klog(const char *fmt,...) { (void)fmt; }
int fbdev_accel_probe(const struct fb_device *d,int (*fn)(void *),void *ctx)
{
    CHECK(!presenter && d==&display); presenter=1; probes++;
    int e=fn(ctx);
    if (e) {
        const struct accel_ops *guard=fallback();
        CHECK(engine.cpu_safe || (guard && !guard->cpu_ready(guard->ctx)));
    }
    presenter=0; return e;
}
/* Durable marker fault model: files have independent legacy/new sizes. */
static struct fat_volume volume;
static struct vfs volume_fs;
static unsigned marker_size, legacy_size, commits, closes, destroys;
static int fs_failure;
int vfs_table_init(struct vfs *fs,struct vfs_table *table,unsigned drive)
{ (void)fs; (void)table; CHECK(!presenter && drive==2); return fs_failure==1 ? -FS_EIO : 0; }
void vfs_table_destroy(struct vfs_table *table) { (void)table; destroys++; }
int vfs_stat(struct vfs_table *table,const char *path,struct fat_entry *entry)
{
    (void)table; CHECK(!presenter);
    if (fs_failure==2) return -FS_EIO;
    entry->size=strstr(path,"accel.cfg") ? legacy_size : marker_size; return 0;
}
int vfs_open(struct vfs_table *table,const char *path,unsigned flags,enum vfs_share share,uint8_t attr)
{ (void)table; (void)attr; CHECK(!presenter && strstr(path,"sis") && flags==(VFS_WRITE|VFS_CREATE) && share==VFS_DENY_ALL); return fs_failure==3 ? -FS_EIO : 3; }
int vfs_write(struct vfs_table *table,int fd,const void *p,size_t size,size_t *done)
{
    (void)table; CHECK(!presenter && fd==3 && size && strstr(p,"pci=1039:") && strstr(p,"state=attempt"));
    *done=fs_failure==4 ? size-1 : size; marker_size=(unsigned)*done; return 0;
}
int vfs_truncate(struct vfs_table *table,int fd,uint64_t size)
{ (void)table; CHECK(!presenter && fd==3 && !size); marker_size=0; return 0; }
int vfs_commit(struct vfs_table *table,int fd)
{ (void)table; CHECK(!presenter && fd==3); commits++; return fs_failure==5 ? -FS_EIO : 0; }
int vfs_close(struct vfs_table *table,int fd)
{ (void)table; CHECK(!presenter && fd==3); closes++; return fs_failure==6 ? -FS_EIO : 0; }


static void setup(uint16_t device,unsigned bpp)
{
    chip_init(&chip,device);
    memset(&g_boot,0,sizeof(g_boot)); memset(&engine,0,sizeof(engine));
    engine.cpu_safe=true; engine.reason="pending";
    display=(struct fb_device){.width=800,.height=600,.pitch=800*(bpp/8),.size=800*600*(bpp/8),
        .phys=SIS_TEST_FB,.mapped=chip.vram,.bpp=bpp,.red_size=bpp==16 ? 5 : 8,.red_pos=bpp==16 ? 11 : 16,
        .green_size=bpp==16 ? 6 : 8,.green_pos=bpp==16 ? 5 : 8,.blue_size=bpp==16 ? 5 : 8,
        .present=true,.handle=0,.generation=42};
    memset(resources,0,sizeof(resources));
    resources[0]=(struct resource){RES_MMIO,display.phys,display.phys+display.size,"fbdev",42,RS_ACTIVE,false};
    resource_count=1; card_count=1;
    cards[0]=(struct pci_func){.vendor=0x1039,.device=device,.class_code=3,.command=3,.dev=1,
        .bar={SIS_TEST_FB|8,SIS_TEST_MMIO,SIS_TEST_IO|1}};
    g_boot.display.vram_bytes=SIS_TEST_VRAM;
    reg_claim=port_claim=scratch_claim=color_claim=mono_claim=vga_claim=mio_claim=-1;
    registers=0; cursor_mapping=0; vga_mapping=0; reg_window=cursor_window=vga_window=0;
    authorized=marker_owned=blocked=false; recoveries=0;
    presenter=probes=claims=maps=revokes=0;
    claim_failure=mapping_failure=activation_failure=false;
    marker_size=legacy_size=commits=closes=destroys=0; fs_failure=0;
    memset(&volume,0,sizeof(volume)); memset(&volume_fs,0,sizeof(volume_fs));
    volume.mounted=true; volume_fs.volumes[2]=&volume;
    CHECK(eligible(&display));
}
static void finish(void)
{
    CHECK(!engine.ddx);
    for(unsigned i=1;i<resource_count;i++) CHECK(resources[i].state==RS_RELEASED);
    CHECK(!registers && !cursor_mapping && !vga_mapping);
    free(chip.vram);
}
static void scenario(uint16_t device,unsigned bpp)
{
    setup(device,bpp);
    CHECK(display_driver_bind(&display)==(device==0x300 ? &sis300_driver : &sis315_driver));
    CHECK(!attempt_begin(&volume_fs) && marker_size && commits==1);
    CHECK(map_resources() && claims==6 && maps==3);
    struct xddx_services services=chip_services(&chip);
    sis_ddx_bind(&engine,gpu,&services);
    struct sis_io io={&chip,chip_read,chip_write,fake_index_read,fake_index_write,chip_now,fake_drain,0};
    const struct accel_ops *a=start_with_io(&display,&io);
    CHECK(a==&ops && probes==1 && engine.active && engine.cpu_safe && engine.ddx);
    CHECK(!attempt_end(&volume_fs) && !marker_size && commits==2);
    struct fb_rect r={0,0,8,8}; CHECK(!a->fill_rect(a->ctx,&r,0x1256));
    struct fb_rect bad={799,599,2,2}; unsigned writes=chip.writes;
    CHECK(a->fill_rect(a->ctx,&bad,1)==-EOPNOTSUPP && writes==chip.writes);
    CHECK(!a->dpms(a->ctx,3) && !a->dpms(a->ctx,0));
    struct accel_cursor c={.foreground=0xffff,.background=0,.exact_rgb=true,.foreground_rgb=0xa1b2c3};
    c.mask[0]=c.image[0]=0x80000000u;
    CHECK(!a->cursor_set(a->ctx,&c)); CHECK(!a->cursor_move(a->ctx,-2,3));
    CHECK(!a->cursor_show(a->ctx,true)); CHECK(chip_reg(&chip,0x8500)&0x40000000u);
    if(device==0x300 && bpp==16) {
        chip.hang=true;
        CHECK(a->sync(a->ctx)==-ETIMEDOUT && engine.quarantined && !engine.cpu_safe);
        unsigned stopped_writes=chip.writes;
        CHECK(a->fill_rect(a->ctx,&r,1)==-EIO && chip.writes==stopped_writes);
        CHECK(a->stop(a->ctx)==-ETIMEDOUT && engine.ddx && registers && cursor_mapping);
        CHECK(fallback()==&ops && !a->cpu_ready(a->ctx));
        cleanup(); CHECK(reg_claim>=0 && scratch_claim>=0 && vga_claim>=0);
        /* Test teardown only: restore the model and prove idle before
         * destroying retained access; this is not automatic fault recovery. */
        chip.hang=false; sis_port_fault_clear(engine.ddx); CHECK(!a->sync(a->ctx));
    }
    if(bpp==32) CHECK(!modes.prepare(&display,0x111));
    CHECK(!a->stop(a->ctx) && !engine.active && !engine.configured && engine.cpu_safe);
    if(bpp==32) {
        resources[0].state=RS_QUIESCING;
        CHECK(!modes.begin(0x111));
        struct display_lfb lfb; CHECK(!modes.lfb(&lfb) && lfb.width==640 && lfb.height==480 && lfb.bpp==16);
        const uint32_t pixel=0x12345678; CHECK(!modes.write(0,&pixel,4));
        CHECK(!memcmp(chip.vram,&pixel,4));
        CHECK(modes.write(DOS_VBE_LEGACY_BYTES,&pixel,4)==-EIO);
        CHECK(!modes.set_mode(0x101)); CHECK(!modes.lfb(&lfb) && lfb.bpp==8);
        CHECK(!modes.set_mode(0x103)); CHECK(!modes.set_mode(0x114));
        CHECK(!modes.end()); modes.complete(true);
        resources[0].state=RS_ACTIVE;
    }
    finish();
}
static void failures_test(void)
{
    setup(0x300,32); CHECK(!attempt_begin(&volume_fs));
    claim_failure=true; CHECK(!map_resources()); cleanup(); CHECK(marker_size); finish();
    setup(0x300,32); CHECK(!attempt_begin(&volume_fs));
    mapping_failure=true; CHECK(!map_resources()); cleanup(); CHECK(marker_size); finish();
    setup(0x300,32); fs_failure=5; CHECK(attempt_begin(&volume_fs)<0 && !authorized && blocked); cleanup(); finish();
    setup(0x300,32);
    struct xddx_pci_function f; uint32_t value;
    CHECK(!ddx_pci_at(0,0,&f) && f.vendor_id==0x1039);
    CHECK(ddx_pci_write(0,0,0,0,0x10,32,0)==-EPERM);
    CHECK(ddx_pci_read(0,0,31,0,0,&value)==-ENODEV);
    CHECK(ddx_rom(0,(uint8_t *)&value,4)==-ENODEV);
    CHECK(!engine.access_failed); ddx_out(0,0x1234,0); CHECK(engine.access_failed);
    CHECK(ddx_in(0,0x1234)==255);
    unsigned writes=chip.writes; ddx_write(0,0x823c,32,1); ddx_out(0,0x3c4,1);
    CHECK(chip.writes==writes && ddx_read(0,0x8240,32)==UINT32_MAX);
    engine.access_failed=false;
    cleanup(); finish();
    setup(0x6300,32); card_count=2;
    cards[1]=(struct pci_func){.vendor=0x1039,.device=0x0630,.class_code=6};
    CHECK(!ddx_pci_write(0,0,0,0,0x50,32,0x0a000000));
    CHECK(chip.bridge_config[0x50/4]==0x0a000000);
    CHECK(ddx_pci_write(0,0,0,0,0x50,32,0x0a000001)==-EPERM);
    CHECK(!ddx_pci_write(0,0,0,0,0xa0,32,0x05000000));
    cards[1].device=0x0730; chip.bridge_config[0x50/4]=0;
    CHECK(!ddx_pci_write(0,0,0,0,0x50,32,0x600));
    CHECK(ddx_pci_write(0,0,0,0,0x50,32,0x601)==-EPERM);
    CHECK(!ddx_pci_write(0,0,0,0,0xa0,32,0xf5000000));
    cards[1].device=0xffff;
    CHECK(ddx_pci_write(0,0,0,0,0xa0,32,0xf5000000)==-EPERM);
    cleanup(); finish();
}
/* fx-kmod K2: SIS.CKM (two providers). The stub of the device's generation is nominated from the
 * manifest alone, the fake load binds the real provider, the claims and aliases of map_resources
 * are returned by cleanup (stop), exit gives the three windows back once, and a reload works. */
static const struct kfam_meta metas[]={KFAM_META(sis300_driver),KFAM_META(sis315_driver)};
static void module_scenario(uint16_t device)
{
    const struct display_driver *want=device==0x300 ? &sis300_driver : &sis315_driver;
    display_driver_unbind(); setup(device,32); window_releases=0; window_released_bytes=0; kfam_enters=kfam_leaves=0;
    const struct display_driver *stub=kfam_nominate(&display);
    CHECK(stub && display_driver_is_stub(stub) && !stub->probe && !stub->start && !strcmp(stub->id,want->id));
    CHECK(display_driver_stub_provider(stub)==(device==0x300 ? 0 : 1) && !kfam_enters && !claims && !maps);
    CHECK(display_driver_bind(&display)==want);
    CHECK(!attempt_begin(&volume_fs) && map_resources() && claims==6 && maps==3);
    kfam_clients3d=1; CHECK(!strcmp(kfam_query(),"busy_3d")); kfam_clients3d=0; CHECK(!kfam_query());
    unsigned joins_before=joins3d;
    sis_module_exit(); CHECK(!window_releases);     /* live: the 2D windows stay */
    CHECK(joins3d==joins_before+1);   /* the 3D worker joined first, even with the binding live */
    cleanup(); CHECK(!registers && !cursor_mapping && !vga_mapping && reg_claim<0 && port_claim<0 && scratch_claim<0 &&
                     color_claim<0 && mono_claim<0 && vga_claim<0 && mio_claim<0);
    for(unsigned i=1;i<resource_count;i++) CHECK(resources[i].state==RS_RELEASED);
    CHECK(!window_releases);
    sis3d_releases=0; sis_module_exit();
    CHECK(window_releases==3 && window_released_bytes==SIS_MMIO_BYTES+65536+SIS_TEST_VRAM && sis3d_releases==1);
    CHECK(!reg_window && !cursor_window && !vga_window);
    sis_module_exit(); CHECK(window_releases==3);                     /* nothing left to give back */
    unsigned first=maps; CHECK(map_resources() && maps==first+3); cleanup();   /* reload: windows reserved again */
    sis_module_exit(); CHECK(window_releases==6);
    display_driver_unbind(); CHECK(!display_driver_bound() && kfam_enters==kfam_leaves);
    finish();
}
int main(void)
{
    kfam_load(&ckm_module,metas,2,NULL,0);
    kfam_declarations(&ckm_module,0,&metas[0]); kfam_declarations(&ckm_module,1,&metas[1]);
    module_scenario(0x300); module_scenario(0x325);
    failures_test(); scenario(0x300,16); scenario(0x300,32); scenario(0x325,16); scenario(0x325,32);
    fprintf(stderr,"SiS production DDX glue: %u checks, %u failures\n",checks,failures);
    return failures!=0;
}
