#include "boot_buffers_fixture.h"
/* Registry + production NV3 lifecycle with fake register/VFS/resource services.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "riva_ddx_model.h"
#include <ciuki/kernel.h>
#include <ciuki/swdib.h>
#include "../../src/kernel/drivers/video/riva128/nv3.h"
#include "../../src/kernel/drivers/video/render3d.h"
#include "../../src/kernel/drivers/video/drm/drm.h"
#include "drm_transport_model.h"
#include "../../sdk/utah-historical/riva_drm.h"
#include "../../sdk/utah-historical/riva_wire.h"
static struct riva_model chip;
static struct { struct fb_device fb; unsigned drains; } fake;
#include "../../src/kernel/drivers/video/riva128/driver.c"
#include "../../src/kernel/drivers/video/riva128/nv3_3d_drm.c"
#include "../../src/kernel/drivers/video/registry.c"
#include "../../src/kernel/drivers/video/riva128/module.c"
#include "kmod_family_fixture.h"
#include "folder_fixture.h" /* fx-folderids: layout fact + expected folder paths, both layouts */

struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks;
bool g_cpu_tsc;
uint64_t g_tsc_per_ms;
static struct pci_func cards[2];
static unsigned card_count,resource_count,claim_calls,releases,maps,revokes,probe_calls;
static int claim_fail_after,map_fail_after;
static bool exclusive,fail_probe,fail_release,reject_activation;
static struct resource resources[64];
static struct vfs fs;
static struct fat_volume volume;
static char marker_data[128];
static size_t marker_size,legacy_size;
static unsigned commits,closes,opens,truncates,fs_calls;
static bool marker_exists,committed,short_write;
static int stat_error,write_error,commit_error,close_error,truncate_error,open_error,table_error;
static struct nv3_io device_io;
const struct display_driver s3savage_driver={0};
unsigned pci_count(void) { return card_count; }
const struct pci_func *pci_get(unsigned i) { return i<card_count ? &cards[i] : 0; }
/* fx-gpuedges E1: a presenter query of the resident 2D rows (resident_heap_rows claims the heap lazily) */
static bool resident_query;
const struct resource *registry_get(unsigned i) { return i<resource_count ? &resources[i] : 0; }
bool registry_valid(int h,gen_t gen)
{ return h>=0 && (unsigned)h<resource_count && resources[h].generation==gen && resources[h].state==RS_ACTIVE; }
int registry_claim(enum res_type type,uint32_t start,uint32_t end,const char *owner,bool share)
{
    claim_calls++; assert((marker_size && committed) || (exclusive && mode_pci) || resident_query); assert(start<end && !share);
    if (claim_fail_after==0) return -EBUSY;
    if (claim_fail_after>0) claim_fail_after--;
    for (unsigned i=0;i<resource_count;i++) if (resources[i].state!=RS_RELEASED &&
        start<resources[i].end && end>resources[i].start) return -EBUSY;
    assert(resource_count<ARRAY_SIZE(resources));
    unsigned h=resource_count++;
    resources[h]=(struct resource){type,start,end,owner,h+7,RS_CLAIMED,false};
    return (int)h;
}
int registry_activate(int h,gen_t gen)
{ assert(resources[h].generation==gen); if (reject_activation) return -EIO; resources[h].state=RS_ACTIVE; return 0; }
int registry_quiesce(int h,gen_t gen,registry_idle_proof_fn fn)
{
    assert(resources[h].generation==gen && resources[h].state==RS_ACTIVE);
    if (fail_release) return -EIO;
    resources[h].state=RS_QUIESCING;
    return fn(h,gen) ? 0 : -EIO;
}
int registry_release(int h,gen_t gen)
{ assert(resources[h].generation==gen && (resources[h].state==RS_CLAIMED || resources[h].state==RS_QUIESCING)); resources[h].state=RS_RELEASED; releases++; return 0; }
static unsigned window_releases; static uint32_t window_released_bytes;
void vmm_release_mmio(void *window,uint32_t bytes)
{ assert(window && bytes); window_releases++; window_released_bytes+=bytes; free(window); }
void *vmm_reserve_mmio(uint32_t bytes) { return calloc(1,bytes); }
static bool alias_wc_ok,alias_uc_ok=true;static unsigned view_maps,view_revokes;static void *view_window;
void *vmm_alias_write_combined(void *window,uint32_t capacity,uint32_t phys,uint32_t bytes)
{ /* fx-gpuhist round 16: the kernel's own view of the leased VRAM */
    assert(window && capacity>=bytes && phys==RIVA_BAR1 && bytes<=RIVA_RAM);
    if(!alias_wc_ok)return 0;view_maps++;view_window=window;return chip.frame;
}
void *vmm_replace_mmio(void *window,uint32_t capacity,uint32_t phys,uint32_t bytes)
{
    if(window==view_window || (phys==RIVA_BAR1 && capacity>bytes && bytes>=RIVA_RAM-0x8000u)) {
        assert(capacity>=bytes && phys==RIVA_BAR1);view_maps++;view_window=window;return chip.frame;
    }
    maps++; assert(capacity==bytes && phys>=0xa0000 && window);
    if (map_fail_after==0) return 0;
    if (map_fail_after>0) map_fail_after--;
    return window;
}
void vmm_revoke_mmio(void *window,uint32_t bytes)
{ assert(window && bytes); if(window==chip.frame){view_revokes++;return;} revokes++; }
void framebuffer_write_drain(void) { fake.drains++; }
uint64_t ktime_cycles(void) { return 0; }
int udelay(uint32_t us) { chip.time+=us; return 0; }
void klog(const char *fmt,...) { (void)fmt; }
const struct fb_device *fbdev_get(void) { return &fake.fb; }
bool fbdev_cpu_ready(void) { return engine.cpu_safe; }
unsigned fbdev_native_capabilities(void) { return engine.ops.capabilities ? engine.ops.capabilities(&engine) : 0; }
int fbdev_accel_probe(const struct fb_device *fb,int (*callback)(void *),void *ctx)
{
    assert(fb==&fake.fb && !exclusive && marker_size && committed);
    probe_calls++;
    if (fail_probe) return -EBUSY;
    exclusive=true; int e=callback(ctx); exclusive=false; return e;
}
static void owned_write(void *ctx,uint32_t reg,uint32_t v)
{
    /* Commands, setup and activation all hold the probe's exclusive drawing
     * claim. Teardown/diagnostic calls below simulate the same ownership. */
    assert(exclusive); (void)model_write(ctx,(uint64_t)(reg>=NV3_INSTANCE?RIVA_BAR1:RIVA_BAR0)+reg,32,v);
}
static void file_call(void) { assert(!exclusive); fs_calls++; }
int vfs_table_init(struct vfs *vfs,struct vfs_table *table,unsigned drive)
{ file_call(); assert(drive==2); table->vfs=vfs; return table_error; }
void vfs_table_destroy(struct vfs_table *table) { file_call(); table->vfs=0; }
int vfs_stat(struct vfs_table *table,const char *path,struct fat_entry *entry)
{
    file_call(); assert(table->vfs==&fs);
    if (stat_error) return stat_error;
    if (!strcmp(path,fixture_settings(LEGACY_MARKER_LEAF))) {
        if (!legacy_size) return -FS_ENOENT;
        entry->size=legacy_size; return 0;
    }
    assert(!strcmp(path,fixture_settings(MARKER_LEAF)));
    if (!marker_exists) return -FS_ENOENT;
    entry->size=marker_size; return 0;
}
int vfs_open(struct vfs_table *table,const char *path,unsigned flags,enum vfs_share share,uint8_t attr)
{
    file_call(); (void)table; assert(!strcmp(path,fixture_settings(MARKER_LEAF)) && flags==(VFS_WRITE|VFS_CREATE) && share==VFS_DENY_ALL && !attr);
    opens++; marker_exists=true; return open_error ? open_error : 5;
}
int vfs_write(struct vfs_table *table,int fd,const void *data,size_t size,size_t *done)
{
    file_call(); (void)table; assert(fd==5 && size<sizeof(marker_data));
    if (write_error) return write_error;
    marker_size=*done=short_write ? size-1 : size;
    memcpy(marker_data,data,marker_size); marker_data[marker_size]=0; return 0;
}
int vfs_truncate(struct vfs_table *table,int fd,uint64_t size)
{ file_call(); (void)table; assert(fd==5 && !size); truncates++; if (truncate_error) return truncate_error; marker_size=0; return 0; }
int vfs_commit(struct vfs_table *table,int fd)
{ file_call(); (void)table; assert(fd==5); commits++; if (commit_error) return commit_error; committed=true; return 0; }
int vfs_close(struct vfs_table *table,int fd)
{ file_call(); (void)table; assert(fd==5); closes++; return close_error; }

void *vmm_replace_framebuffer(void *window,uint32_t capacity,uint32_t phys,uint32_t bytes)
{ assert(window && capacity>=bytes && phys==RIVA_BAR1 && bytes<=RIVA_RAM);return chip.frame; }
bool vmm_cache_alias_ok(uint32_t p,uint32_t n,uint32_t flags)
{ (void)flags;return alias_uc_ok && p==RIVA_BAR1 && n<=RIVA_RAM; }
struct task *g_current; static struct task fake_task;
/* fbdev_render3d_enter/leave: the presenter section, entered through the 2D owner's sync as the
 * real one does (adapter_sync inside it). */
static unsigned section_enters,section_leaves;static bool in_section,section_busy,hang_in_section;
int fbdev_render3d_enter(uint32_t generation)
{
    assert(!in_section && !exclusive);
    if(section_busy || generation!=fake.fb.generation)return -EBUSY;
    in_section=true;exclusive=true;section_enters++;
    int e=engine.ops.sync ? ops.sync(&engine) : -EIO;
    if(e){in_section=false;exclusive=false;return -EIO;}
    if(hang_in_section)chip.hang=true; /* the stall starts once the section is held */
    return 0;
}
void fbdev_render3d_leave(void){assert(in_section);in_section=false;exclusive=false;section_leaves++;}
/* fx-gpuedges E1: fbdev's prepare pin as fbdev.c fbdev_render3d_prepare_cancel takes it: outside any section, the
 * accelerator's sync and then its resident_release (the 2D rows retired) under the presenter. */
static unsigned prepares,prepareds;static bool pinned;static int prepare_error;
int fbdev_render3d_prepare(uint32_t generation)
{
    assert(!in_section && !pinned && !exclusive);
    if(prepare_error || generation!=fake.fb.generation)return prepare_error ? prepare_error : -EBUSY;
    exclusive=true;
    int e=ops.sync ? ops.sync(&engine) : 0;
    if(!e && ops.resident_release)e=ops.resident_release(&engine);
    exclusive=false;
    if(!e){pinned=true;prepares++;}
    return e;
}
void fbdev_render3d_prepared(void){assert(pinned && !in_section);pinned=false;prepareds++;}
int render3d_scalar_slice(const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS],
                          struct render3d_job *j,const struct render3d_host *h)
{ (void)q;(void)r;(void)j;(void)h;return -EOPNOTSUPP; }
int display_fullscreen_checkpoint(const char *step,int result) { (void)step;return result; }
static uint32_t test_read32(void *ctx,uint32_t reg)
{uint32_t v;model_read(ctx,(uint64_t)(reg>=NV3_INSTANCE?RIVA_BAR1:RIVA_BAR0)+reg,32,&v);return v;}
static uint16_t test_read16(void *ctx,uint32_t reg)
{uint32_t v;model_read(ctx,(uint64_t)RIVA_BAR0+reg,16,&v);return (uint16_t)v;}
static uint8_t test_read8(void *ctx,uint32_t reg)
{uint32_t v;model_read(ctx,(uint64_t)RIVA_BAR0+reg,8,&v);return (uint8_t)v;}
static void test_write8(void *ctx,uint32_t reg,uint8_t value)
{assert(exclusive);(void)model_write(ctx,(uint64_t)RIVA_BAR0+reg,8,value);}
static int test_delay(void *ctx,uint32_t us) { model_delay(ctx,us);return 0; }
static void test_drain(void *ctx) { (void)ctx;fake.drains++; }
static void cleanup(void)
{
    if(engine.port) {
        exclusive=true;chip.hang=chip.dead=false;riva_port_fault_clear(engine.port);
        (void)engine.ops.sync(&engine);riva_port_destroy(engine.port);engine.port=0;exclusive=false;
        assert(!engine.allocated);
    }
    if(chip.reg)model_fini(&chip);
    for(unsigned i=0;i<ARRAY_SIZE(windows);i++){free(windows[i].reservation);windows[i].reservation=windows[i].mapping=0;}
    free(linear_window);linear_window=0;linear=0;
}
static void reset(unsigned depth)
{
    cleanup();model_init(&chip,depth);
    memset(&engine,0,sizeof(engine));memset(&ops,0,sizeof(ops));
    fake.fb=(struct fb_device){.present=true,.phys=RIVA_BAR1,.mapped=chip.frame,.width=640,.height=480,
        .bpp=chip.bpp,.pitch=chip.pitch,.size=chip.pitch*480,.handle=0,.generation=7};
    if(depth==15){fake.fb.red_size=fake.fb.green_size=fake.fb.blue_size=5;fake.fb.red_pos=10;fake.fb.green_pos=5;}
    else if(depth==24){fake.fb.red_size=fake.fb.green_size=fake.fb.blue_size=8;fake.fb.red_pos=16;fake.fb.green_pos=8;}
    reason="pending";authorized=attempted=marker_pending=blocked=reported=false;
    release_safe=true;for(unsigned i=0;i<ARRAY_SIZE(claims);i++){claims[i]=-1;generations[i]=0;}
    device_io=(struct nv3_io){.ctx=&chip,.read32=test_read32,.write32=owned_write,.read16=test_read16,
        .read8=test_read8,.write8=test_write8,.now_us=model_now,.delay_us=test_delay,.drain=test_drain,
        .pci=&xpci,.vga=chip.vga,.port_in=model_in,.port_out=model_out};transport=&device_io;
    memset(&g_boot,0,sizeof(g_boot));g_boot.display.vram_bytes=RIVA_RAM;
    g_boot.kernel_start=0x100000;g_boot.kernel_end=0x200000;
    g_boot.e820_count=1;g_boot.e820[0]=(struct ciuki_e820){.base=0,.length=0x10000000,.type=CBI_E820_RAM};
    memset(cards,0,sizeof(cards));cards[0]=(struct pci_func){.vendor=0x12d2,.device=0x18,.class_code=3,.command=2,
        .bar={RIVA_BAR0,RIVA_BAR1}};card_count=1;
    memset(resources,0,sizeof(resources));resource_count=1;
    resources[0]=(struct resource){RES_MMIO,RIVA_BAR1,RIVA_BAR1+fake.fb.size,"fbdev",7,RS_ACTIVE,false};
    memset(&fs,0,sizeof(fs));memset(&volume,0,sizeof(volume));volume.mounted=true;fs.volumes[2]=&volume;
    memset(marker_data,0,sizeof(marker_data));marker_size=legacy_size=0;marker_exists=committed=short_write=false;
    commits=closes=opens=truncates=fs_calls=0;
    stat_error=write_error=commit_error=close_error=truncate_error=open_error=table_error=0;
    claim_fail_after=map_fail_after=-1;claim_calls=releases=maps=revokes=probe_calls=0;
    fail_probe=fail_release=exclusive=reject_activation=false;
    bound=0;owner=0;snprintf(software_reason,sizeof(software_reason),"%s","pending"); /* a copy since fx-kmod K1 (KM10.7 rule 1) */
    memset(native_count,0,sizeof(native_count));memset(software_count,0,sizeof(software_count));
    mode_pci=0;linear_mode=0;published=restore_failed=false;strikes=0;
    free(gl3d_rec);gl3d_rec=0;gl3d_floor=0;memset(&gl3d_client,0,sizeof(gl3d_client));gl3d_marker=gl3d_view_revoked=false;
    gl3d_view=0;free(gl3d_window);gl3d_window=0;view_window=0;gl3d_vfs=0;gl3d_entering=0;alias_wc_ok=true;alias_uc_ok=true;
    in_section=section_busy=hang_in_section=false;section_enters=section_leaves=0;view_maps=view_revokes=0;g_current=&fake_task;
    pinned=resident_query=false;prepares=prepareds=0;prepare_error=0;
}
static const struct accel_ops *activate(void)
{
    assert(display_driver_bind(&fake.fb)==&riva128_driver);
    assert(riva128_driver.eligible(&fake.fb));
    assert(!riva128_driver.attempt_begin(&fs));
    assert(marker_size && commits==1 && closes==1 && !claim_calls);
    return riva128_driver.start(&fake.fb,&fs);
}
static void success(unsigned depth)
{
    reset(depth);
    uint8_t saved[16*16*4];unsigned row=16*(fake.fb.bpp/8);
    for(unsigned y=0;y<16;y++)memcpy(saved+y*row,chip.frame+y*chip.pitch,row);
    const struct accel_ops *o=activate();
    if(!o)fprintf(stderr,"adapter refused: %s\n",reason);
    assert(o && engine.active && engine.cpu_safe && !engine.quarantined);
    assert(!attempt_end(&fs) && !marker_size);
    for(unsigned y=0;y<16;y++)assert(!memcmp(saved+y*row,chip.frame+y*chip.pitch,row));
    assert(o->capabilities(o->ctx)==3);
    exclusive=true;assert(!o->stop(o->ctx));exclusive=false;
    assert(engine.cpu_safe && !engine.port && !engine.allocated && releases==6 && revokes==9);
}
static void refusals(void)
{
    reset(24);cards[0].device=0x20;assert(!riva128_driver.probe(&cards[0]));
    reset(15);fake.fb.green_size=6;fake.fb.red_pos=11;assert(!riva128_driver.eligible(&fake.fb));
    reset(24);legacy_size=1;assert(attempt_begin(&fs)<0 && blocked && !claim_calls);
    reset(24);commit_error=-FS_EIO;assert(attempt_begin(&fs)==-FS_EIO && !claim_calls);
    for(int cut=0;cut<6;cut++){reset(24);claim_fail_after=cut;assert(!activate());assert(!chip.launches);}
    for(int cut=0;cut<9;cut++){reset(24);map_fail_after=cut;assert(!activate());assert(!chip.writes);}
    reset(24);g_boot.display.vram_bytes=8u<<20;assert(!activate() && !chip.launches && !engine.touched);
    reset(24);putword(chip.reg+0x100200,0);assert(!activate() && !chip.launches);
}
static void timeout_and_release(void)
{
    reset(24);chip.hang=true;assert(!activate());assert(engine.quarantined && !engine.cpu_safe);
    exclusive=true;const struct accel_ops *o=fallback();assert(o && !o->cpu_ready(o->ctx));
    assert(o->stop(o->ctx)<0 && !releases && !revokes);
    chip.hang=false;assert(!o->sync(o->ctx) && o->cpu_ready(o->ctx));
    assert(!o->stop(o->ctx));exclusive=false;assert(releases==6 && revokes==9);
    reset(24);o=activate();assert(o && !attempt_end(&fs));
    fail_release=true;exclusive=true;assert(o->stop(o->ctx)==-EIO && engine.cpu_safe);exclusive=false;
    assert(engine.quarantined && !engine.port);
}
static void provider(void)
{
    reset(24);uint32_t firmware_config=word(chip.reg+0x100200),firmware_pll=word(chip.reg+0x680508);
    assert(!mode_prepare(&fake.fb,0x101));resources[0].state=RS_QUIESCING;exclusive=true;chip.hang=true;
    assert(mode_begin(0x101)<0 && engine.quarantined);assert(mode_end()<0 && !releases);
    chip.hang=false;assert(!mode_end());exclusive=false;
    assert(word(chip.reg+0x100200)==firmware_config && word(chip.reg+0x680508)==firmware_pll);
    reset(24);assert(mode_supported(&fake.fb,0x101));assert(mode_supported(&fake.fb,0x103));
    assert(!mode_supported(&fake.fb,0x111)); /* RGB565 is not NV03 depth 15. */
    assert(!mode_prepare(&fake.fb,0x101));
    resources[0].state=RS_QUIESCING;exclusive=true;
    assert(!mode_begin(0x101));struct display_lfb lfb;assert(!mode_lfb(&lfb) && lfb.bpp==8 && lfb.pitch==640);
    uint8_t bytes[4]={1,2,3,4};assert(!mode_write(0,bytes,4) && !memcmp(chip.frame,bytes,4));
    assert(!mode_set(0x103));assert(!mode_lfb(&lfb) && lfb.width==800 && lfb.pitch==800);
    assert(!mode_end());exclusive=false;assert(!engine.port && !engine.mode_lease && !engine.allocated);
    mode_complete(true);
    reset(24);assert(!mode_prepare(&fake.fb,0x101));resources[0].state=RS_QUIESCING;exclusive=true;
    assert(!mode_begin(0x101));struct fb_device f;assert(!mode_publish(&f) && f.bpp==8 && !linear);
    /* New framebuffer generation owns the published picture. */
    resources[0].state=RS_ACTIVE;resources[0].generation=8;fake.fb=f;fake.fb.present=true;fake.fb.handle=0;fake.fb.generation=8;fake.fb.mapped=chip.frame;
    resources[0].end=fake.fb.phys+fake.fb.size;
    exclusive=false;int begun=attempt_begin(&fs);if(begun)fprintf(stderr,"published attempt reason=%s error=%d active=%u quarantined=%u blocked=%u\n",reason,begun,engine.active,engine.quarantined,blocked);assert(!begun);
    const struct accel_ops *o=start(&fake.fb,0);assert(o && !attempt_end(&fs));
    uint8_t palette[4]={0x33,0x22,0x11,0};exclusive=true;assert(!lease_palette(4,1,palette));
    assert(!o->stop(o->ctx));assert(!mode_end());exclusive=false;
    assert(!engine.port && !engine.mode_lease);
}
/* fx-gpuhist round 15: the Utah-GLX 3D session on the production owner: mode admission,
 * durable marker, claim, copied streams through the real verifier/executor, the 2D engine
 * taking the screen back (revoke + idle + hand-back), refusal and retry. */
static unsigned g3_copies,g3_revokes;static int g3_revoke_fail,g3_copy_fail;
static int g3_copy(void *ctx,void *kernel,const void *client,unsigned bytes)
{ (void)ctx;g3_copies++;if(g3_copy_fail)return -EFAULT;memcpy(kernel,client,bytes);return 0; }
static int g3_revoke(void *ctx){ (void)ctx;if(g3_revoke_fail)return -EBUSY;g3_revokes++;return 0; }
static uint32_t g3_f(float v){union{float f;uint32_t u;}b;b.f=v;return b.u;}
static unsigned g3_stream(struct nv3_3d_pair *p,const struct nv3_3d_client_view *v)
{
    unsigned n=0;
#define PUT(o,x) do{p[n].offset=(o);p[n].value=(x);n++;}while(0)
    PUT(NV3_3D_SET_OBJECT,NV3_3D_OBJ_SURF3D_COLOUR);PUT(NV3_3D_SURFACE_OFFSET,v->buffer_offset[1]);
    PUT(NV3_3D_SET_OBJECT,NV3_3D_OBJ_SURF3D_DEPTH);PUT(NV3_3D_SURFACE_OFFSET,v->buffer_offset[2]);
    PUT(NV3_3D_SET_OBJECT,NV3_3D_OBJ_TRIANGLE);
    const uint32_t st[6]={v->buffer_offset[3],0x22300000u,0,0,0x04481160u,0x800};
    for(unsigned i=0;i<6;i++)PUT(NV3_3D_STATE+4*i,st[i]);
    const float xy[3][2]={{100.25f,380.25f},{400.25f,360.25f},{200.25f,100.25f}};
    const uint32_t idx[3]={0,1,0x102};
    for(unsigned k=0;k<3;k++) {
        const uint32_t w[8]={idx[k],0xff808080u,g3_f(xy[k][0]),g3_f(xy[k][1]),g3_f(0.5f),g3_f(1.0f),g3_f(0.0f),g3_f(0.0f)};
        for(unsigned i=0;i<8;i++)PUT(NV3_3D_VERTEX+4*i,w[i]);
    }
#undef PUT
    return n;
}
/* the marker steps run outside the display reservation, like attempt_begin/attempt_end */
static int g3_begin(void){bool x=exclusive;exclusive=false;int e=riva128_3d_attempt_begin(&fs);exclusive=x;return e;}
static int g3_end(void){bool x=exclusive;exclusive=false;int e=riva128_3d_attempt_end(&fs);exclusive=x;return e;}
static void gl3d_session(void)
{
    struct riva128_3d_client cl={.copy_from=g3_copy,.revoke_view=g3_revoke};
    struct riva128_3d_lease lease;static struct nv3_3d_pair pairs[64];
    /* only the RGB555 boot scanout of an active owner qualifies */
    for(unsigned depth=8;depth<=24;depth+=depth==8?7:9) {
        reset(depth);const struct accel_ops *o=activate();assert(o && engine.active);assert(!attempt_end(&fs));
        assert(!g3_begin());exclusive=true;
        assert(riva128_3d_open(7,&cl,&lease)==(depth==15?0:-EOPNOTSUPP));
        if(depth==15)assert(!riva128_3d_close(7,lease.generation));
        assert(!riva128_3d_active() && claims[GL3D_CLAIM]<0);
        assert(!g3_end() && !marker_size && !marker_pending);
        assert(!o->stop(o->ctx));exclusive=false;
    }
    reset(15);g3_copies=g3_revokes=0;const struct accel_ops *o=activate();assert(o && !attempt_end(&fs));
    /* open needs the durable marker first; a stale marker blocks the session */
    exclusive=true;assert(riva128_3d_open(7,&cl,&lease)==-EPERM && !riva128_3d_active());exclusive=false;
    legacy_size=1;assert(g3_begin()==-EIO && blocked && !gl3d_marker);legacy_size=0;blocked=false;
    assert(!g3_begin() && marker_size && marker_pending && g3_begin()==-EBUSY);
    exclusive=true;
    assert(riva128_3d_open(0,&cl,&lease)==-EINVAL && riva128_3d_open(7,0,&lease)==-EINVAL &&
           riva128_3d_open(7,&cl,0)==-EINVAL);
    struct riva128_3d_client no_copy=cl;no_copy.copy_from=0;assert(riva128_3d_open(7,&no_copy,&lease)==-EINVAL);
    claim_fail_after=0;assert(riva128_3d_open(7,&cl,&lease)==-EBUSY && !riva128_3d_active() && claims[GL3D_CLAIM]<0);
    claim_fail_after=-1;
    assert(!riva128_3d_open(7,&cl,&lease) && riva128_3d_active() && marker_size && marker_pending);
    assert(lease.physical==RIVA_BAR1 && lease.bytes==RIVA_RAM-0x8000u && lease.generation==1 &&
           lease.view.bpp==15 && lease.view.width==640 && lease.view.pitch_colour==1280 &&
           lease.view.ram_kbytes==(RIVA_RAM-0x8000u)/1024 && lease.view.buffer_offset[0]==0);
    /* fx-gpuedges E1: the claim covers every plane, back and depth included, from the first page past the frame */
    assert(claims[GL3D_CLAIM]>=0 && resources[claims[GL3D_CLAIM]].end==RIVA_BAR1+lease.bytes &&
           resources[claims[GL3D_CLAIM]].start==RIVA_BAR1+((fake.fb.size+4095u)&~4095u) &&
           resources[claims[GL3D_CLAIM]].start<=RIVA_BAR1+lease.view.buffer_offset[1]);
    assert(riva128_3d_open(7,&cl,&lease)==-EBUSY);
    assert(!o->cpu_ready(o->ctx) && mode_prepare(&fake.fb,0x101)==-EBUSY);
    unsigned n=g3_stream(pairs,&lease.view);
    assert(riva128_3d_submit(8,1,pairs,n)==-EPERM && riva128_3d_submit(7,2,pairs,n)==-ESTALE && !g3_copies);
    g3_copy_fail=1;assert(riva128_3d_submit(7,1,pairs,n)==-EFAULT);g3_copy_fail=0;
    struct nv3_3d_pair bad[64];memcpy(bad,pairs,sizeof(bad));bad[1].value=0x13370;
    unsigned launches=chip.launches,before=chip.writes;
    assert(riva128_3d_submit(7,1,bad,n)==-EINVAL && chip.launches==launches && chip.writes==before);
    assert(!riva128_3d_submit(7,1,pairs,n) && chip.writes>before);
    assert(word(chip.reg+0x800000+NV3_3D_VERTEX+4*7)==g3_f(0.0f) &&
           word(chip.reg+0x800000+NV3_3D_STATE)==lease.view.buffer_offset[3] &&   /* TextureOffset */
           word(chip.reg+0x800000+NV3_3D_STATE+4)==0x22300000u);
    /* a 2D operation takes the screen back: revoke the view, idle, 2D objects, claim */
    struct fb_rect r={10,10,8,8};
    assert(!o->fill_rect(o->ctx,&r,0x7fff) && g3_revokes==1 && !riva128_3d_active() && claims[GL3D_CLAIM]<0 &&
           o->cpu_ready(o->ctx));
    assert(word(chip.reg+0x800300)==0xcc && word(chip.reg+0x802300)==0 && model_pixel(&chip,10,10)==0x7fff);
    assert(marker_pending && !g3_end() && !marker_size && !marker_pending);   /* marker cleared after hand-back */
    /* the next session gets the next generation; sync yields too */
    assert(!g3_begin() && !riva128_3d_open(7,&cl,&lease) && lease.generation==2);
    assert(!o->sync(o->ctx) && !riva128_3d_active() && g3_revokes==2 && !g3_end());
    /* a view that cannot be revoked keeps the whole session, the claim and the marker */
    assert(!g3_begin() && !riva128_3d_open(7,&cl,&lease));
    g3_revoke_fail=1;
    assert(o->sync(o->ctx)==-EBUSY && riva128_3d_active() && claims[GL3D_CLAIM]>=0 && marker_pending);
    assert(g3_end()==-EBUSY && riva128_3d_close(9,lease.generation)==-EPERM);
    g3_revoke_fail=0;assert(!riva128_3d_close(7,lease.generation) && !riva128_3d_active());
    assert(!riva128_3d_close(7,lease.generation) && !g3_end() && !marker_size);   /* idempotent */
    /* a stalled chip: the stream stops, the engine is quarantined, no further admission */
    assert(!g3_begin() && !riva128_3d_open(7,&cl,&lease));
    chip.hang=true;
    assert(riva128_3d_submit(7,lease.generation,pairs,n)==-EBUSY && engine.quarantined && blocked);
    assert(riva128_3d_submit(7,lease.generation,pairs,n)==-EIO);
    chip.hang=false;
    assert(riva128_3d_submit(7,lease.generation,pairs,n)==-EIO);        /* quarantine is sticky */
    exclusive=false;exclusive=true;
    assert(!riva128_3d_close(7,lease.generation) && !riva128_3d_active() && claims[GL3D_CLAIM]<0);
    exclusive=false;
    assert(marker_size && marker_pending);   /* the marker stays after a hung stream: the next boot does not retry */
    /* stopping the 2D owner ends an open session first; a view that cannot be revoked refuses the stop */
    reset(15);g3_revokes=0;o=activate();assert(o && !attempt_end(&fs) && !g3_begin());
    exclusive=true;assert(!riva128_3d_open(7,&cl,&lease));
    n=g3_stream(pairs,&lease.view);assert(!riva128_3d_submit(7,1,pairs,n));
    g3_revoke_fail=1;assert(o->stop(o->ctx)==-EBUSY && riva128_3d_active() && engine.quarantined && claims[GL3D_CLAIM]>=0);
    g3_revoke_fail=0;exclusive=false;
    reset(15);g3_revokes=0;o=activate();assert(o && !attempt_end(&fs) && !g3_begin());
    exclusive=true;assert(!riva128_3d_open(7,&cl,&lease));
    n=g3_stream(pairs,&lease.view);assert(!riva128_3d_submit(7,1,pairs,n));
    assert(!o->stop(o->ctx) && !riva128_3d_active() && g3_revokes==1 && !engine.port);
    for(unsigned i=0;i<ARRAY_SIZE(claims);i++)assert(claims[i]<0);
    exclusive=false;assert(!g3_end() && !marker_size);
}
/* fx-gpuhist round 16: the DRM frontend (nv3_3d_drm.c) on the production owner and the real shared
 * transport (drm.c, render3d.c): QUERY/OPEN through the display lease, the durable marker, a copied
 * CONTROL stream through the real verifier and executor, bounded VRAM transfers through the kernel's own
 * view, the idle barrier, windowed and desktop refusals, a 2D operation or the owner's stop ending the
 * client, retained marker retirement, and the quarantine of a hung stream. */
static struct render3d_service svc;
static void *host_alloc(void *c,size_t n){(void)c;return calloc(1,n);}
static void host_free(void *c,void *p){(void)c;free(p);}
static uint64_t host_now(void *c){(void)c;return model_now(&chip);}
static const struct render3d_host drm_host={.alloc=host_alloc,.free=host_free,.now_us=host_now};
static struct ciuki_w32_render3d_args drm_args(unsigned kind,uint32_t token,uint32_t context,uint32_t bytes)
{
    return (struct ciuki_w32_render3d_args){.action=CIUKI_R3D_DRM,.kind=kind,.token=token,.generation=7,
        .context=context,.width=640,.height=480,.bytes=bytes};
}
static int drm_call(struct ciuki_w32_render3d_args *a,void *data,uint32_t pid,bool lease)
{ return drm_model_dispatch(&svc,pid,a,data,&fake.fb,lease); }
static const struct accel_ops *drm_up(void)
{
    reset(15);
    /* A quarantined service keeps its client record for the boot (drm.c: the refused CLOSE retains it); this
     * new boot of the driver drops that previous boot's record before clearing the service. */
    if(svc.drm && svc.quarantined) host_free(NULL,(void *)svc.drm);
    memset(&svc,0,sizeof(svc));memset(&drm_model,0,sizeof(drm_model));
    memset(&rec,0,sizeof(rec));memset(&plat,0,sizeof(plat)); /* a new boot of the driver */
    const struct accel_ops *o=activate();assert(o && !attempt_end(&fs));
    const struct render3d_backend *b=riva128_driver.render3d->backend();
    assert(riva128_driver.render3d->status==R3D_UNQUALIFIED && b && b->drm==&riva128_drm_driver);
    assert(!b->attach(&svc,&drm_host,7) && svc.backend==b && svc.admission && b->qualified(svc.device,7));
    assert(!b->qualified(svc.device,8) && b->attach(&svc,&drm_host,8)==-ENODEV);
    return o;
}
/* fx-gpuedges E1: the DRM OPEN claims the session's planes under the presenter's prepare pin, which retires the
 * resident 2D heap first (before, a live heap made the claim -EBUSY); a 2D query while the session is open plans
 * around the claim and never on the back, depth or texture planes (before, the claim began after the depth plane and
 * left [frame, texture) to the heap); the CLOSE re-plans the whole extent; a refused pin refuses OPEN untouched. */
static void gl3d_vram_bracket(void)
{
    struct ciuki_drm_info info={0};
    const struct accel_ops *o=drm_up();
    uint32_t first=0,end=0,whole_first=0,whole_end=0;
    resident_query=true;
    whole_end=o->offscreen(o->ctx,&whole_first);
    assert(whole_end && whole_first*1280u>=fake.fb.size && resident_heap_live(&resident));
    struct ciuki_w32_render3d_args a=drm_args(CIUKI_DRM_OPEN,0x77,0,sizeof(info));
    assert(!drm_call(&a,&info,50,true) && riva128_3d_active() && prepares==1 && prepareds==1 && !pinned);
    assert(!resident_heap_live(&resident) && section_enters==section_leaves && !in_section);
    const struct resource *c=&resources[claims[GL3D_CLAIM]];
    assert(c->start==RIVA_BAR1+fake.fb.size && c->start<=RIVA_BAR1+info.back &&
           c->end==RIVA_BAR1+info.heap_first+info.heap_bytes);
    end=o->offscreen(o->ctx,&first);
    assert(!end || (uint64_t)first*1280u>=c->end-RIVA_BAR1 || (uint64_t)end*1280u<=c->start-RIVA_BAR1);
    struct ciuki_w32_render3d_args cl=drm_args(CIUKI_DRM_CLOSE,0x77,a.context,0);
    assert(!drm_call(&cl,0,50,true) && !riva128_3d_active() && claims[GL3D_CLAIM]<0 && prepares==2 && prepareds==2);
    end=o->offscreen(o->ctx,&first);
    assert(first==whole_first && end==whole_end && resident_heap_live(&resident));   /* the whole extent again */
    prepare_error=-EBUSY;
    unsigned enters=section_enters;
    a=drm_args(CIUKI_DRM_OPEN,0x77,0,sizeof(info));
    assert(drm_call(&a,&info,50,true)==-EBUSY && !riva128_3d_active() && claims[GL3D_CLAIM]<0 &&
           section_enters==enters && !marker_size && resident_heap_live(&resident));
    prepare_error=0;
    resident_query=false;
    exclusive=true;assert(!o->stop(o->ctx));exclusive=false;
    assert(!resident_heap_live(&resident));
    puts("fx-gpuedges E1 riva128: OPEN under the presenter's prepare pin (2D heap retired first), the claim covers back/"
         "depth/texture from the first page past the frame, a 2D query during the session stays off the planes, "
         "CLOSE re-plans the whole extent, a refused pin refuses OPEN PASS");
}
static void gl3d_drm(void)
{
    struct ciuki_drm_info info={0};
    struct nv3_3d_pair *pairs=calloc(NV3_3D_MAX_PAIRS+1,sizeof(*pairs));
    const struct accel_ops *o=drm_up();
    /* QUERY plans the layout and opens nothing */
    struct ciuki_w32_render3d_args q=drm_args(CIUKI_DRM_QUERY,0,0,sizeof(info));q.generation=0;
    assert(!drm_call(&q,&info,50,false));
    assert(info.driver==RIVA128_DRM_DRIVER_ID && info.chipset==0x18 && info.width==640 && info.height==480 &&
           info.color_bits==16 && info.depth_bits==16 && info.front==0 && info.color_pitch==1280 &&
           info.back==614400 && info.depth==1228800 && info.texture==1843200 &&
           info.heap_first+info.heap_bytes==RIVA_RAM-0x8000u && info.texture+info.texture_bytes==RIVA_RAM-0x8000u &&
           info.generation==7 && info.flags==0);
    assert(!riva128_3d_active() && !marker_size && claims[GL3D_CLAIM]<0 && !view_maps);
    struct ciuki_drm_info plan=info;
    /* OPEN: the desktop's token, a window-sized context and a missing lease are refused untouched */
    struct ciuki_w32_render3d_args a=drm_args(CIUKI_DRM_OPEN,CIUKI_DRM_DESKTOP_TOKEN,0,sizeof(info));
    assert(drm_call(&a,&info,50,true)==-EOPNOTSUPP);
    a=drm_args(CIUKI_DRM_OPEN,0x77,0,sizeof(info));a.width=320;a.height=240;
    assert(drm_call(&a,&info,50,true)==-EOPNOTSUPP);
    a=drm_args(CIUKI_DRM_OPEN,0x77,0,sizeof(info));
    assert(drm_call(&a,&info,50,false)==-EACCES && !marker_size && !riva128_3d_active());
    gl3d_vfs=0;assert(drm_call(&a,&info,50,true)==-ENODEV && !marker_size);gl3d_vfs=&fs;
    /* a view that cannot be made refuses the open and ends the marker */
    alias_wc_ok=false;alias_uc_ok=false;
    assert(drm_call(&a,&info,50,true)==-EOPNOTSUPP && !riva128_3d_active() && claims[GL3D_CLAIM]<0 && !marker_size &&
           !marker_pending && !gl3d_marker && !view_maps);
    alias_wc_ok=true;
    assert(!drm_call(&a,&info,50,true));
    assert(riva128_3d_active() && gl3d_marker && marker_size && claims[GL3D_CLAIM]>=0 && gl3d_view && view_maps==1 &&
           info.driver==RIVA128_DRM_DRIVER_ID && !memcmp(&info,&plan,sizeof(info)) && a.context!=0);
    assert(section_enters==section_leaves && !in_section);
    assert(drm_call(&a,&info,50,true)==-EBUSY);                    /* one client per service */
    struct ciuki_w32_render3d_args other=drm_args(CIUKI_DRM_OPEN,0x78,0,sizeof(info));
    assert(drm_call(&other,&info,51,true)==-EBUSY);
    uint32_t handle=a.context;
    /* CONTROL: the stream is copied once, verified, executed and idle-proved */
    struct nv3_3d_client_view v={.buffer_offset={info.front,info.back,info.depth,info.texture,info.texture}};
    unsigned n=g3_stream(pairs,&v);
    struct ciuki_w32_render3d_args c=drm_args(CIUKI_DRM_CONTROL,0x77,handle,n*8u);c.resource=RIVA128_DRM_CMD_SUBMIT;
    unsigned before=chip.writes;
    assert(!drm_call(&c,pairs,50,true) && chip.writes>before && drm_model.controls==1 && drm_model.copied==n*8u);
    assert(word(chip.reg+0x800000+NV3_3D_STATE)==info.texture && section_enters==section_leaves);
    /* a refused stream touches nothing; a foreign process, token or generation never reaches the owner */
    struct nv3_3d_pair *bad=calloc(n,sizeof(*bad));memcpy(bad,pairs,n*sizeof(*bad));bad[1].value=0x13370;
    unsigned launches=chip.launches;before=chip.writes;
    assert(drm_call(&c,bad,50,true)==-EINVAL && chip.writes==before && chip.launches==launches);free(bad);
    assert(drm_call(&c,pairs,51,true)==-EACCES);
    struct ciuki_w32_render3d_args f=c;f.token=0x99;assert(drm_call(&f,pairs,50,true)==-EACCES);
    f=c;f.generation=9;assert(drm_call(&f,pairs,50,true)==-EACCES);
    f=c;f.bytes=0;assert(drm_call(&f,pairs,50,true)==-EINVAL);
    f=c;f.bytes=n*8u-4u;assert(drm_call(&f,pairs,50,true)==-EINVAL);
    f=c;f.resource=99;assert(drm_call(&f,pairs,50,true)==-ENOTTY);
    /* the presenter is busy (desktop drawing, a mode change): transient, nothing written */
    section_busy=true;before=chip.writes;assert(drm_call(&c,pairs,50,true)==-EBUSY && chip.writes==before);section_busy=false;
    /* idle barrier */
    struct ciuki_w32_render3d_args idle=drm_args(CIUKI_DRM_CONTROL,0x77,handle,0);idle.resource=RIVA128_DRM_CMD_IDLE;
    assert(!drm_call(&idle,0,50,true));
    f=idle;f.bytes=4;uint32_t junk=0;assert(drm_call(&f,&junk,50,true)==-EINVAL);
    /* transfers go through the kernel's view, bounded to the plane */
    uint8_t row[256],back[256];for(unsigned i=0;i<sizeof(row);i++)row[i]=(uint8_t)(i*7+1);
    struct ciuki_w32_render3d_args up=drm_args(CIUKI_DRM_UPLOAD,0x77,handle,sizeof(row));up.format=CIUKI_DRM_TEXTURE;up.resource=512;
    assert(!drm_call(&up,row,50,true) && !memcmp(chip.frame+info.texture+512,row,sizeof(row)));
    struct ciuki_w32_render3d_args rd=up;rd.kind=CIUKI_DRM_READ;
    assert(!drm_call(&rd,back,50,true) && !memcmp(back,row,sizeof(row)));
    up.format=CIUKI_DRM_BACK;up.resource=1280u*479u;assert(!drm_call(&up,row,50,true) && !memcmp(chip.frame+info.back+1280u*479u,row,sizeof(row)));
    up.format=CIUKI_DRM_DEPTH;up.resource=0;assert(!drm_call(&up,row,50,true) && !memcmp(chip.frame+info.depth,row,sizeof(row)));
    up.format=CIUKI_DRM_FRONT;up.resource=0;assert(!drm_call(&up,row,50,true));
    up.format=CIUKI_DRM_BACK;up.resource=1280u*480u-255u;assert(drm_call(&up,row,50,true)==-EINVAL);       /* one byte over */
    up.format=CIUKI_DRM_TEXTURE;up.resource=info.texture_bytes-255u;assert(drm_call(&up,row,50,true)==-EINVAL);
    up.format=CIUKI_DRM_TEXTURE;up.resource=0xffffff00u;assert(drm_call(&up,row,50,true)==-EINVAL);
    up.format=CIUKI_DRM_AGP_TEXTURE;up.resource=0;assert(drm_call(&up,row,50,true)==-EINVAL);
    up.format=CIUKI_DRM_TEXTURE;up.resource=info.texture_bytes-256u;
    assert(!drm_call(&up,row,50,true) && !memcmp(chip.frame+RIVA_RAM-0x8000u-256u,row,256) && /* the last usable bytes */
           !memcmp(chip.frame+RIVA_RAM-0x8000u,"\0\0\0\0",4));                                   /* PRAMIN words untouched */
    f=up;f.token=0x99;assert(drm_call(&f,row,50,true)==-EACCES);
    /* no PRESENT, no windowed swap, no plane present */
    struct ciuki_w32_render3d_args pr=drm_args(CIUKI_DRM_PRESENT,0x77,handle,0);
    assert(drm_call(&pr,0,50,true)==-EOPNOTSUPP);
    assert(!drm_window_open_refused(&svc));                                      /* round 19: the family presents windows */
    /* CLOSE: revoke, idle, hand-back, claim, view, marker */
    struct ciuki_w32_render3d_args cl=drm_args(CIUKI_DRM_CLOSE,0x77,handle,0);
    assert(drm_call(&cl,0,51,true)==-EACCES && riva128_3d_active());
    assert(!drm_call(&cl,0,50,true) && !riva128_3d_active() && claims[GL3D_CLAIM]<0 && !gl3d_view && view_revokes==1 &&
           !marker_size && !marker_pending && !gl3d_marker && section_enters==section_leaves);
    assert(word(chip.reg+0x800300)==0xcc && word(chip.reg+0x802300)==0);          /* 2D objects handed back */
    assert(drm_call(&c,pairs,50,true)==-EACCES);                                   /* the client is gone */
    /* the next client gets the next session generation */
    a=drm_args(CIUKI_DRM_OPEN,0x77,0,sizeof(info));assert(!drm_call(&a,&info,50,true) && rec.generation==2 && view_maps==2);
    handle=a.context;
    /* a 2D operation of the desktop ends the session (revoke, hand-back, claim, view); the client then
     * sees a stale session, never a stream on a screen that is not its own, and may still close */
    struct fb_rect r={10,10,8,8};
    exclusive=true;int fe=o->fill_rect(o->ctx,&r,0x7fff);exclusive=false;
    assert(!fe && !riva128_3d_active() && claims[GL3D_CLAIM]<0 && !gl3d_view);
    c=drm_args(CIUKI_DRM_CONTROL,0x77,handle,n*8u);c.resource=RIVA128_DRM_CMD_SUBMIT;
    assert(drm_call(&c,pairs,50,true)==-ESTALE);
    up.format=CIUKI_DRM_TEXTURE;up.resource=0;up.context=handle;assert(drm_call(&up,row,50,true)==-ESTALE);
    cl=drm_args(CIUKI_DRM_CLOSE,0x77,handle,0);assert(!drm_call(&cl,0,50,true) && !marker_size && !gl3d_marker);
    /* the owner's stop (a mode change) with the client open: closed as its CLOSE closes it, the marker is owed
     * (no file I/O under the presenter) and cleared by attempt_retire; the qualification ends */
    a=drm_args(CIUKI_DRM_OPEN,0x77,0,sizeof(info));assert(!drm_call(&a,&info,50,true));handle=a.context;
    c=drm_args(CIUKI_DRM_CONTROL,0x77,handle,n*8u);c.resource=RIVA128_DRM_CMD_SUBMIT;
    assert(!drm_call(&c,pairs,50,true));
    exclusive=true;assert(!o->stop(o->ctx));exclusive=false;
    assert(!riva128_3d_active() && claims[GL3D_CLAIM]<0 && !gl3d_view && !svc.drm && !svc.admission);
    assert(marker_size && gl3d_marker);                                           /* owed, not lost */
    assert(!riva128_attempt_retire(&fs) && !marker_size && !gl3d_marker);
    assert(!svc.backend || !svc.backend->qualified(svc.device,7));
    free(pairs);
    /* a stream that stalls after the section was entered: the owner quarantines (blocked), the transport's
     * -EBUSY becomes -EIO, the device is lost for the boot, the marker stays; then a stall caught by the
     * engine proof at section entry ends the device the same way */
    for(unsigned variant=0;variant<2;variant++){
        pairs=calloc(NV3_3D_MAX_PAIRS+1,sizeof(*pairs));
        o=drm_up();a=drm_args(CIUKI_DRM_OPEN,0x77,0,sizeof(info));assert(!drm_call(&a,&info,50,true));handle=a.context;
        v=(struct nv3_3d_client_view){.buffer_offset={info.front,info.back,info.depth,info.texture,info.texture}};
        n=g3_stream(pairs,&v);c=drm_args(CIUKI_DRM_CONTROL,0x77,handle,n*8u);c.resource=RIVA128_DRM_CMD_SUBMIT;
        if(variant==0)hang_in_section=true;else chip.hang=true;
        int hung=drm_call(&c,pairs,50,true);
        hang_in_section=false;
        assert(hung==-EIO && engine.quarantined && plat.lost && svc.quarantined && (variant || blocked));
        chip.hang=false;
        assert(drm_call(&c,pairs,50,true)==-EACCES);                               /* the service refuses everything now */
        cl=drm_args(CIUKI_DRM_CLOSE,0x77,handle,0);
        (void)drm_call(&cl,0,50,true);
        assert(marker_size);                                                      /* the next boot does not retry */
        free(pairs);
    }
    (void)o;
}
/* fx-gpuhist round 16: the client library of the Utah module (sdk/utah-historical riva_client.c, riva_wire.c) on
 * the production DRM frontend and the chip model: the shadow's coherence rules, byte for byte. */
static int client_exchange(void *ctx,struct ciuki_w32_render3d_args *a,void *data)
{ (void)ctx;return drm_model_dispatch(&svc,50,a,data,&fake.fb,true); }
/* fx-gpuhist round 19 (lead decision 1): a windowed session on the production owner, the real shared transport and the
 * real verifier/executor: a window drawable's OPEN that asks for it (and only that one), the desktop's boxes into the
 * verifier through the backend hook, a draw on the screen plane inside and outside the boxes, the kernel-composed
 * PRESENT_WINDOW, the 2D objects handed back after every request, no CPU access to the screen plane, and the desktop's
 * own 2D operations not ending the session. */
static unsigned sync_calls;static int (*sync_wrapped)(void *);
static int counting_sync(void *e){sync_calls++;return sync_wrapped(e);}
static void gl3d_window_drm(void)
{
    struct ciuki_drm_info info={0};
    struct nv3_3d_pair *pairs=calloc(NV3_3D_MAX_PAIRS+1,sizeof(*pairs));
    const struct accel_ops *o=drm_up();
    const struct render3d_backend *b=riva128_driver.render3d->backend();
    struct render3d_window w={.x=100,.y=50,.count=2,.box={{100,50,300,250},{300,50,420,150}}};
    struct ciuki_w32_render3d_args a=drm_args(CIUKI_DRM_OPEN,0x77,0,sizeof(info));a.width=320;a.height=240;
    assert(!drm_window_open_refused(&svc) && b->drm_window_clip);
    /* a window drawable's OPEN without the request (a client of rounds 16-18) stays refused, untouched */
    assert(drm_dispatch(&svc,50,&a,&info,sizeof(info),&fake.fb,true)==-EOPNOTSUPP && !riva128_3d_active() && !marker_size &&
           claims[GL3D_CLAIM]<0 && !rec.open);
    a.resource=RIVA128_DRM_OPEN_WINDOWED;a.width=641;
    assert(drm_dispatch(&svc,50,&a,&info,sizeof(info),&fake.fb,true)==-EINVAL && !riva128_3d_active());   /* larger than the screen */
    a.width=320;a.height=0;
    assert(drm_dispatch(&svc,50,&a,&info,sizeof(info),&fake.fb,true)==-EINVAL && !riva128_3d_active());
    a.height=240;
    /* round 21: a QUERY naming the windowed session plans a window's size (the metadata a client asks before it opens one, and
     * what opengl32 asks to find the family of a window-first process); a plain QUERY of that size is the lease's rule, refused */
    {
        struct ciuki_w32_render3d_args q=drm_args(CIUKI_DRM_QUERY,0x21,0,sizeof(info));
        q.generation=0;q.width=320;q.height=240;
        assert(drm_call(&q,&info,50,false)==-EOPNOTSUPP && !riva128_3d_active());
        q.resource=RIVA128_DRM_OPEN_WINDOWED;
        assert(!drm_call(&q,&info,50,false) && info.driver==RIVA128_DRM_DRIVER_ID && info.width==640 && info.height==480 &&
               !riva128_3d_active() && !marker_size && claims[GL3D_CLAIM]<0 && !view_maps && !rec.open);
        q.width=641;assert(drm_call(&q,&info,50,false)==-EINVAL);
        q.width=320;q.height=0;assert(drm_call(&q,&info,50,false)==-EINVAL);
    }
    /* the lease's OPEN is not a window's: it needs the screen-sized context and ignores the request */
    struct ciuki_w32_render3d_args la=a;
    assert(drm_call(&la,&info,50,true)==-EOPNOTSUPP && !riva128_3d_active());
    assert(!drm_dispatch(&svc,50,&a,&info,sizeof(info),&fake.fb,true));
    assert(riva128_3d_active() && rec.open && rec.windowed && gl3d_rec->binding.clip.active && !gl3d_rec->binding.clip.count &&
           info.driver==RIVA128_DRM_DRIVER_ID && info.width==640 && info.height==480 && a.context!=0);
    uint32_t handle=a.context;
    struct nv3_3d_client_view v={.buffer_offset={info.front,info.back,info.depth,info.texture,info.texture}};
    /* nothing of the window is visible yet: no draw reaches the screen plane */
    struct nv3_3d_pair *scr=pairs;unsigned n=0;
#define PUT(o2,x2) do{scr[n].offset=(o2);scr[n].value=(x2);n++;}while(0)
#define SCREEN_DRAW(cx,cy,cw,ch,vx1) do{ n=0; \
    PUT(NV3_3D_CLIP_TOPLEFT,((uint32_t)(cy)<<16)|(uint32_t)(cx));PUT(NV3_3D_CLIP_WIDTHHEIGHT,((uint32_t)(ch)<<16)|(uint32_t)(cw)); \
    PUT(NV3_3D_SET_OBJECT,NV3_3D_OBJ_SURF3D_COLOUR);PUT(NV3_3D_SURFACE_OFFSET,info.front); \
    PUT(NV3_3D_SET_OBJECT,NV3_3D_OBJ_SURF3D_DEPTH);PUT(NV3_3D_SURFACE_OFFSET,info.depth);PUT(NV3_3D_SET_OBJECT,NV3_3D_OBJ_TRIANGLE); \
    { const uint32_t st[6]={info.texture,0x22300000u,0,0,0x04481160u,0x800}; for(unsigned i_=0;i_<6;i_++)PUT(NV3_3D_STATE+4*i_,st[i_]); } \
    { const float xy[3][2]={{150.0f,100.0f},{(vx1),110.0f},{190.0f,190.0f}};const uint32_t idx[3]={0,1,0x102}; \
      for(unsigned k_=0;k_<3;k_++){const uint32_t w_[8]={idx[k_],0xff808080u,g3_f(xy[k_][0]),g3_f(xy[k_][1]),g3_f(0.5f),g3_f(1.0f),g3_f(0.0f),g3_f(0.0f)}; \
        for(unsigned i_=0;i_<8;i_++)PUT(NV3_3D_VERTEX+4*i_,w_[i_]);} } }while(0)
    struct ciuki_w32_render3d_args c=drm_args(CIUKI_DRM_CONTROL,0x77,handle,0);c.resource=RIVA128_DRM_CMD_SUBMIT;
    SCREEN_DRAW(110,60,180,150,250.0f);c.bytes=n*8u;
    unsigned before=chip.writes;
    assert(drm_call(&c,scr,50,true)==-EINVAL && chip.writes==before);                 /* no boxes yet: refused whole, nothing written */
    /* the desktop's boxes arrive through the backend hook (the drawable lock is the transport's business) */
    assert(!b->drm_window_clip(svc.device,&w) && gl3d_rec->binding.clip.count==2 && gl3d_rec->binding.clip.box[1].x2==420);
    w.count=33;assert(b->drm_window_clip(svc.device,&w)==-EINVAL && gl3d_rec->binding.clip.count==2);   /* clamped to 32 boxes, the empty ones refused: the old boxes stay */
    w.count=2;assert(!b->drm_window_clip(svc.device,&w) && gl3d_rec->binding.clip.count==2);
    /* a draw on the screen plane through a clip inside box 0 is verified, executed, idle-proved and the 2D objects go back */
    SCREEN_DRAW(110,60,180,150,250.0f);c.bytes=n*8u;
    before=chip.writes;
    assert(!drm_call(&c,scr,50,true) && section_enters==section_leaves && !in_section);
    /* H: what giving the 2D objects back writes (8 pairs of the canned stream and the upstream 2D re-arm) */
    const unsigned H=chip.writes-before-n;assert(H>=8u);
    assert(word(chip.reg+0x800000+NV3_3D_STATE)==info.texture);
    assert(word(chip.reg+0x800300)==0xcc && word(chip.reg+0x802300)==0);   /* handed back */
    assert(!gl3d_rec->vstate.surf3d && !gl3d_rec->vstate.clip_known);                    /* and the verifier forgot */
    /* the same draw wider than the box (a vertex at x=450) through a clip that leaves the boxes: refused whole, nothing written, no hand-back needed */
    SCREEN_DRAW(0,0,640,480,450.0f);c.bytes=n*8u;before=chip.writes;
    assert(drm_call(&c,scr,50,true)==-EINVAL && chip.writes==before);
    SCREEN_DRAW(110,60,300,150,450.0f);c.bytes=n*8u;
    assert(drm_call(&c,scr,50,true)==-EINVAL && chip.writes==before);                    /* across both boxes */
    /* the client's own back plane is not bounded by the boxes */
    n=g3_stream(pairs,&v);c.bytes=n*8u;before=chip.writes;
    assert(!drm_call(&c,pairs,50,true) && chip.writes==before+n+H);
    /* PRESENT_WINDOW: the kernel composes the copy of the back plane through the clip into each box */
    struct ciuki_w32_render3d_args pa=drm_args(CIUKI_DRM_PRESENT_WINDOW,0x77,handle,0);pa.resource=CIUKI_DRM_BACK;
    before=chip.writes;
    assert(!drm_present_window(&svc,50,&pa,&fake.fb,&w) && chip.writes==before+6u+10u+H);
    assert(word(chip.reg+0x800000+NV3_3D_BLT_SIZE)==((100u<<16)|120u) && word(chip.reg+0x800000+NV3_3D_BLT_DST)==((50u<<16)|300u));
    assert(word(chip.reg+0x800300)==0xcc && word(chip.reg+0x802300)==0);               /* handed back after the copy */
    pa.resource=CIUKI_DRM_FRONT;before=chip.writes;                                       /* the desktop's repaint names the last frame */
    assert(!drm_present_window(&svc,50,&pa,&fake.fb,&w) && chip.writes==before+6u+10u+H);
    pa.resource=CIUKI_DRM_DEPTH;assert(drm_present_window(&svc,50,&pa,&fake.fb,&w)==-EINVAL);
    pa.resource=CIUKI_DRM_BACK;pa.bytes=4;assert(drm_present_window(&svc,50,&pa,&fake.fb,&w)==-EINVAL);pa.bytes=0;
    pa.token=0x99;assert(drm_present_window(&svc,50,&pa,&fake.fb,&w)==-EACCES);pa.token=0x77;
    assert(drm_present_window(&svc,51,&pa,&fake.fb,&w)==-EACCES);
    w.count=0;before=chip.writes;assert(!drm_present_window(&svc,50,&pa,&fake.fb,&w) && chip.writes==before+H);w.count=2;   /* nothing visible: only the hand-back */
    /* fx-gpuhist round 26 (lead decision 2): x1r5g5b5 frames on a r5g6b5 desktop are converted inside the copy. The
     * screen (a RAM model of the scanout, the kernel passes its own fb) holds drm_pixel_1555_to_0565(back plane) in the
     * boxes and the old pixels outside; the engine's blit (6+10 pairs) was NOT issued (only the hand-back wrote); the
     * screen was never read (a read-trap on the model is the converter's contract: drm_present_convert_test.c). The
     * same layout (5:5:5) keeps the engine's blit and leaves the CPU model untouched. */
    {
        int (*real_sync)(void *)=engine.ops.sync;
        sync_wrapped=real_sync;engine.ops.sync=counting_sync;
        struct fb_device d565=fake.fb,d555=fake.fb;
        const unsigned pitch=gl3d_rec->layout.pitch,sp=640u*2u;
        uint8_t *shadow565=malloc(sp*480u),*shadow555=malloc(sp*480u),*keep=malloc(sp*480u);
        assert(shadow565 && shadow555 && keep);
        for(unsigned i=0;i<sp*480u;i+=2){shadow565[i]=0x5d;shadow565[i+1]=0xdd;shadow555[i]=0x5d;shadow555[i+1]=0xdd;}
        memcpy(keep,shadow565,sp*480u);
        d565.bpp=16;d565.green_size=6;d565.red_size=5;d565.blue_size=5;d565.red_pos=11;d565.green_pos=5;d565.pitch=sp;d565.mapped=shadow565;d565.windowed=false;
        d555.bpp=16;d555.green_size=5;d555.red_size=5;d555.blue_size=5;d555.red_pos=10;d555.green_pos=5;d555.pitch=sp;d555.mapped=shadow555;d555.windowed=false;
        for(unsigned y=0;y<480u;y++)for(unsigned x=0;x<640u;x++){
            uint16_t px=(uint16_t)(((x*131u+y*17u+0x1234u)&0x7fffu)|(((x^y)&1u)?0x8000u:0u));   /* x1 padding bit varies: it is not read */
            memcpy(chip.frame+info.back+(size_t)y*pitch+x*2u,&px,2);
        }
        /* the engine idle barrier is observable: every request that ends in an idle proof calls engine.ops.sync (gl3d_idle);
         * the converted present must make the same number of syncs as the engine's blit (the blit's stream idle proof is the
         * convert's idle barrier), so removing the barrier is caught */
        before=chip.writes;
        sync_calls=0;
        assert(!drm_present_window(&svc,50,&pa,&d565,&w));
        const unsigned sync_converted=sync_calls;
        assert(chip.writes==before+H);                                                     /* no engine copy: the hand-back only */
        for(unsigned y=0;y<480u;y++)for(unsigned x=0;x<640u;x++){
            uint16_t got,src;
            const bool in=(x>=100&&x<300&&y>=50&&y<250)||(x>=300&&x<420&&y>=50&&y<150);
            memcpy(&got,shadow565+(size_t)y*sp+x*2u,2);
            if(in){memcpy(&src,chip.frame+info.back+(size_t)(y-50u)*pitch+(x-100u)*2u,2);assert(got==drm_pixel_1555_to_0565(src));}
            else assert(got==0xdd5du && !memcmp(shadow565+(size_t)y*sp+x*2u,keep+(size_t)y*sp+x*2u,2));
        }
        /* the repaint (FRONT, REPAINT) and a smaller box set convert the same way */
        {
            struct render3d_window rp=w;rp.count=1;rp.flags=R3D_WINDOW_RELEASE|R3D_WINDOW_REPAINT;pa.resource=CIUKI_DRM_FRONT;
            memcpy(shadow565,keep,sp*480u);
            before=chip.writes;
            assert(!drm_present_window(&svc,50,&pa,&d565,&rp) && chip.writes==before+H);
            for(unsigned y=50;y<250;y++)for(unsigned x=100;x<300;x++){
                uint16_t got,src;memcpy(&got,shadow565+(size_t)y*sp+x*2u,2);
                memcpy(&src,chip.frame+info.back+(size_t)(y-50u)*pitch+(x-100u)*2u,2);assert(got==drm_pixel_1555_to_0565(src));
            }
            uint16_t untouched;memcpy(&untouched,shadow565+(size_t)60u*sp+350u*2u,2);assert(untouched==0xdd5du);   /* box 1 not in this call */
            pa.resource=CIUKI_DRM_BACK;
        }
        /* a rectangle the plane cannot hold is refused whole: nothing reaches the screen */
        {
            struct render3d_window bad=w;bad.x=700;memcpy(shadow565,keep,sp*480u);
            assert(drm_present_window(&svc,50,&pa,&d565,&bad)!=0 && !memcmp(shadow565,keep,sp*480u));
        }
        /* the same layout: the engine's blit, the CPU model untouched */
        before=chip.writes;
        sync_calls=0;
        assert(!drm_present_window(&svc,50,&pa,&d555,&w) && chip.writes==before+6u+10u+H && !memcmp(shadow555,keep,sp*480u));
        assert(sync_calls>=2u && sync_calls==sync_converted);                              /* the idle barrier before the CPU read */
        /* a desktop without a linear mapping (a RAM shadow) cannot take the converted copy: refused, not unconverted */
        {
            struct fb_device nomap=d565;nomap.mapped=0;
            assert(drm_present_window(&svc,50,&pa,&nomap,&w)!=0);
        }
        free(shadow565);free(shadow555);free(keep);
        engine.ops.sync=real_sync;
    }
    /* the screen plane is not transferable (pixels of the desktop and other windows); the client's own planes are */
    uint8_t row[64];memset(row,0x5a,sizeof(row));
    struct ciuki_w32_render3d_args up=drm_args(CIUKI_DRM_UPLOAD,0x77,handle,sizeof(row));up.format=CIUKI_DRM_FRONT;up.resource=0;
    assert(drm_call(&up,row,50,true)==-EPERM);
    struct ciuki_w32_render3d_args rd=up;rd.kind=CIUKI_DRM_READ;assert(drm_call(&rd,row,50,true)==-EPERM);
    up.format=CIUKI_DRM_BACK;assert(!drm_call(&up,row,50,true) && !memcmp(chip.frame+info.back,row,sizeof(row)));
    up.format=CIUKI_DRM_TEXTURE;assert(!drm_call(&up,row,50,true));
    /* round 22: the desktop's exposure repaint (R3D_WINDOW_REPAINT) shows the last completed frame from the back plane, the one
     * picture of this family: it copies only while the client has not begun the next frame (a stream ran, or the CPU painted the
     * plane, since its last swap); the client's own swap, which never carries the flag, completes the frame */
    {
        struct render3d_window rp=w,swap_w=w;
        const unsigned copy=6u+10u+H;
        rp.flags=R3D_WINDOW_RELEASE|R3D_WINDOW_REPAINT;swap_w.flags=R3D_WINDOW_RELEASE;
        pa.resource=CIUKI_DRM_FRONT;
        assert(drm_present_window(&svc,50,&pa,&fake.fb,&rp)==-EAGAIN);                    /* the upload above painted the plane since the last swap */
        assert(!drm_present_window(&svc,50,&pa,&fake.fb,&swap_w));                       /* the client's swap completes that frame */
        before=chip.writes;                                                              /* a whole frame: repaint copies it */
        assert(!drm_present_window(&svc,50,&pa,&fake.fb,&rp) && chip.writes==before+copy);
        n=g3_stream(pairs,&v);c.bytes=n*8u;assert(!drm_call(&c,pairs,50,true));          /* the client begins the next frame */
        before=chip.writes;
        assert(drm_present_window(&svc,50,&pa,&fake.fb,&rp)==-EAGAIN && chip.writes==before);   /* a partial frame: nothing is written */
        assert(!drm_present_window(&svc,50,&pa,&fake.fb,&swap_w) && chip.writes==before+copy);   /* its own swap shows the frame whole */
        before=chip.writes;
        assert(!drm_present_window(&svc,50,&pa,&fake.fb,&rp) && chip.writes==before+copy);       /* complete again: repaint copies */
        up.format=CIUKI_DRM_BACK;before=chip.writes;                                     /* the CPU paints the back plane (a software fallback) */
        assert(!drm_call(&up,row,50,true));
        assert(drm_present_window(&svc,50,&pa,&fake.fb,&rp)==-EAGAIN);
        assert(!drm_present_window(&svc,50,&pa,&fake.fb,&swap_w) && !drm_present_window(&svc,50,&pa,&fake.fb,&rp));
        up.format=CIUKI_DRM_DEPTH;assert(!drm_call(&up,row,50,true));                    /* depth is not a picture: no dirt */
        assert(!drm_present_window(&svc,50,&pa,&fake.fb,&rp));
        up.format=CIUKI_DRM_BACK;assert(drm_call(&rd,row,50,true)==-EPERM);              /* (the screen plane read stays refused) */
        rd.format=CIUKI_DRM_BACK;assert(!drm_call(&rd,row,50,true));                     /* a read of the back plane is no dirt either */
        assert(!drm_present_window(&svc,50,&pa,&fake.fb,&rp));
        rd.format=CIUKI_DRM_FRONT;
    }
    /* the desktop keeps drawing: its own 2D operations do not end a windowed session, and use the objects given back */
    struct fb_rect r={10,10,8,8};
    exclusive=true;int fe=o->fill_rect(o->ctx,&r,0x7fff);exclusive=false;
    assert(!fe && riva128_3d_active() && rec.open && claims[GL3D_CLAIM]>=0 && model_pixel(&chip,10,10)==0x7fff);
    n=g3_stream(pairs,&v);c.bytes=n*8u;assert(!drm_call(&c,pairs,50,true));              /* and the session still serves */
    /* CLOSE: the session ends as any other, the hook then refuses */
    struct ciuki_w32_render3d_args cl=drm_args(CIUKI_DRM_CLOSE,0x77,handle,0);
    assert(!drm_call(&cl,0,50,true) && !riva128_3d_active() && claims[GL3D_CLAIM]<0 && !marker_size && !gl3d_marker);
    assert(b->drm_window_clip(svc.device,&w)==-EACCES && drm_present_window(&svc,50,&pa,&fake.fb,&w)==-EACCES);
    a=drm_args(CIUKI_DRM_OPEN,0x78,0,sizeof(info));
    assert(!drm_call(&a,&info,50,true) && rec.open && !rec.windowed);
    assert(b->drm_window_clip(svc.device,&w)==-EACCES);                                  /* a lease client is no window */
    cl=drm_args(CIUKI_DRM_CLOSE,0x78,a.context,0);assert(!drm_call(&cl,0,50,true));
    /* the owner's stop (mode change) ends a windowed session as it ends any */
    a=drm_args(CIUKI_DRM_OPEN,0x77,0,sizeof(info));a.width=320;a.height=240;a.resource=RIVA128_DRM_OPEN_WINDOWED;
    assert(!drm_dispatch(&svc,50,&a,&info,sizeof(info),&fake.fb,true) && rec.windowed);
    exclusive=true;assert(!o->stop(o->ctx));exclusive=false;
    assert(!riva128_3d_active() && claims[GL3D_CLAIM]<0 && !svc.drm && marker_size && gl3d_marker);
    assert(!riva128_attempt_retire(&fs) && !marker_size && !gl3d_marker);
#undef SCREEN_DRAW
#undef PUT
    free(pairs);
}
/* fx-gpuhist round 19: the module's lease rebinding (cm_device_follow: ciuki_riva_drm_rebind and the client library's rebind)
 * against the REAL kernel adapter, owner, verifier and transport (the module test of round 18 ran it against a model of the
 * kernel's records): the lease ends (the transport's reap closes the client, the card's memory is lost), the next request
 * is refused and marks the session lost, the next lease of the same layout opens a new session (the next generation) and the
 * shadow replays the whole texture heap; then the program draws again and closes. */
static bool rb_gone(uint32_t pid,uint32_t token,uint32_t generation){(void)pid;(void)token;(void)generation;return false;}
static void gl3d_utah_rebind(void)
{
    struct ciuki_riva_layout lay;struct ciuki_riva_config cfg;struct ciuki_riva_client_stats st;
    struct nv3_3d_pair *pairs=calloc(NV3_3D_MAX_PAIRS+1,sizeof(*pairs));
    const struct accel_ops *o=drm_up();(void)o;
    gl3d_vfs=&fs;
    struct nv3_3d_layout plan;assert(!riva128_3d_query(&plan));
    for(unsigned i=0;i<plan.texture_bytes;i++)chip.frame[plan.texture+i]=(uint8_t)(i*13u+(i>>9));
    assert(!ciuki_riva_drm_query(client_exchange,0,640,480,&lay));
    assert(!ciuki_riva_drm_open(client_exchange,0,0x77,7,640,480,&cfg) && riva128_3d_active() && rec.generation==1);
    uint8_t *shadow=cfg.linear_base;
    struct nv3_3d_client_view v={.buffer_offset={lay.front,plan.back,plan.depth,plan.texture,plan.texture}};
    unsigned n=g3_stream(pairs,&v);struct ciuki_riva_pair *cp=(struct ciuki_riva_pair *)pairs;
    /* the program changes a texture page: it reaches the card */
    cfg.transport.texture_touch(cfg.transport.ctx);shadow[plan.texture+3*4096+5]^=0x77;
    assert(!cfg.transport.submit(cfg.transport.ctx,cp,n) && !ciuki_riva_drm_lost());
    assert(!memcmp(chip.frame+plan.texture,shadow+plan.texture,plan.texture_bytes));
    /* a rebind while the old session is alive: refused by the kernel, nothing changes */
    unsigned long long replayed=0;
    assert(ciuki_riva_drm_rebind(0x78,7,&replayed)!=0 && !ciuki_riva_drm_lost() && riva128_3d_active() && rec.generation==1);
    /* the lease ends: the transport closes the client, the card's memory is gone (another program's) */
    drm_reap(&svc,rb_gone);
    assert(!riva128_3d_active() && !svc.drm && claims[GL3D_CLAIM]<0);
    memset(chip.frame+plan.texture,0xa5,plan.texture_bytes);
    assert(cfg.transport.submit(cfg.transport.ctx,cp,n)==0 && ciuki_riva_drm_lost());   /* refused with EACCES: lost, the frame is dropped */
    ciuki_riva_client_stats(&st);unsigned rebinds=st.rebinds;
    assert(cfg.transport.submit(cfg.transport.ctx,cp,n)==0 && !riva128_3d_active());   /* discarded, the program keeps running */
    /* the next lease of the same layout: a new session on the next generation, the whole heap replayed */
    assert(!ciuki_riva_drm_rebind(0x78,7,&replayed) && !ciuki_riva_drm_lost());
    assert(riva128_3d_active() && rec.generation==2 && rec.token==0x78 && replayed>=plan.texture_bytes);
    assert(!memcmp(chip.frame+plan.texture,shadow+plan.texture,plan.texture_bytes));
    ciuki_riva_client_stats(&st);assert(st.rebinds==rebinds+1);
    /* and the program draws again through the new session; a kernel that refuses the layout leaves the old state alone */
    unsigned writes=chip.writes;
    assert(!cfg.transport.submit(cfg.transport.ctx,cp,n) && chip.writes>writes);
    assert(!ciuki_riva_drm_close() && !riva128_3d_active() && claims[GL3D_CLAIM]<0 && !marker_size);
    free(pairs);
}
/* fx-gpuhist round 20: the client library's windowed session (riva_wire.c ciuki_riva_drm_open_window / present_window / rebind,
 * riva_client.c) on the REAL kernel adapter, owner, verifier, executor and shared transport: the OPEN with the explicit request
 * and the drawable's size, the screen layout in the answer, the desktop's boxes handed over under the drawable lock (as
 * display_drawable_drm_control does) before every CONTROL, PRESENT_WINDOW with the window's position (the blit's source is
 * the box minus the origin, the destination the box), the 2D objects handed back after every request, no CPU access to the
 * screen plane through the client library, and the rebinding of a window after the transport's reap. The Utah module
 * above the library (glue replay, window record, cm_* entries) is tested in riva_module_test.c against a model that
 * runs this same owner. */
static struct render3d_window win_desktop={.x=100,.y=50,.count=2,.box={{100,50,300,250},{300,50,420,150}}};
static unsigned win_stamp=1;
static int client_window_exchange(void *ctx,struct ciuki_w32_render3d_args *a,void *data)
{
    int e;
    (void)ctx;
    if(a->kind==CIUKI_DRM_PRESENT_WINDOW) {                              /* display_drawable_drm_control: under the drawable lock */
        e=drm_present_window(&svc,50,a,&fake.fb,&win_desktop);
        if(!e){a->levels=win_desktop.count;a->ordinal_lo=win_stamp;a->width=320;a->height=240;}
        return e;
    }
    if((a->kind==CIUKI_DRM_CONTROL || a->kind==CIUKI_DRM_CONTROL_REF) && drm_window_clip_wanted(&svc,a)) {
        e=drm_window_clip(&svc,50,a,&win_desktop);
        if(e) return e;
    }
    /* a window drawable's OPEN is drm_dispatch with the authority verified (the drawable, display_drawable_drm_control), never the lease's */
    if(a->kind==CIUKI_DRM_OPEN) return drm_dispatch(&svc,50,a,data,a->bytes,&fake.fb,true);
    return drm_model_dispatch(&svc,50,a,data,&fake.fb,true);
}
static void gl3d_utah_window(void)
{
    struct ciuki_riva_config cfg;struct ciuki_riva_client_stats st;unsigned out[4]={9,9,9,9};
    struct nv3_3d_pair *pairs=calloc(NV3_3D_MAX_PAIRS+1,sizeof(*pairs));
    const struct accel_ops *o=drm_up();(void)o;
    gl3d_vfs=&fs;
    struct nv3_3d_layout plan;assert(!riva128_3d_query(&plan));
    for(unsigned i=0;i<plan.texture_bytes;i++)chip.frame[plan.texture+i]=(uint8_t)(i*13u+(i>>9));
    assert(CIUKI_RIVA_OPEN_WINDOWED==RIVA128_DRM_OPEN_WINDOWED);
    /* a window larger than the screen, without a size, or the lease's call for a window are refused; nothing is opened */
    assert(ciuki_riva_drm_open_window(client_window_exchange,0,0x77,7,641,240,&cfg)!=0 && !riva128_3d_active() && !ciuki_riva_drm_windowed());
    assert(ciuki_riva_drm_open_window(client_window_exchange,0,0x77,7,0,240,&cfg)!=0 && !riva128_3d_active());
    assert(ciuki_riva_drm_open_window(0,0,0x77,7,320,240,&cfg)==-22);
    assert(ciuki_riva_drm_present_window(CIUKI_DRM_BACK,out)==-22 && !out[0] && !out[3]);    /* no session */
    /* OPEN with the request: the layout is the screen's, the config says windowed */
    assert(!ciuki_riva_drm_open_window(client_window_exchange,0,0x77,7,320,240,&cfg) && riva128_3d_active() && rec.open && rec.windowed);
    assert(ciuki_riva_drm_windowed() && cfg.windowed==1 && cfg.width==640 && cfg.height==480 && cfg.pitch_colour==1280 &&
           cfg.buffer_offset[1]==plan.back && cfg.buffer_offset[3]==plan.texture);
    assert(gl3d_rec->binding.clip.active && !gl3d_rec->binding.clip.count);                 /* nothing visible until the boxes arrive */
    uint8_t *shadow=cfg.linear_base;
    assert(!memcmp(shadow+plan.texture,chip.frame+plan.texture,plan.texture_bytes));       /* the heap travels through the texture region */
    struct nv3_3d_client_view v={.buffer_offset={plan.front,plan.back,plan.depth,plan.texture,plan.texture}};
    unsigned n=g3_stream(pairs,&v);struct ciuki_riva_pair *cp=(struct ciuki_riva_pair *)pairs;
    /* the client's stream draws into its back plane: verified against nothing but the plane, executed, the objects handed back */
    unsigned before=chip.writes;
    assert(!cfg.transport.submit(cfg.transport.ctx,cp,n) && chip.writes>before+n);
    assert(!gl3d_rec->vstate.surf3d && !gl3d_rec->vstate.clip_known);                       /* the verifier forgot what the stream set */
    assert(word(chip.reg+0x800300)==0xcc && word(chip.reg+0x802300)==0);
    /* a second stream that relies on the first one's surfaces is refused whole (the glue replays them: riva_module_test.c) */
    {
        struct ciuki_riva_pair vertices_only[8];
        memcpy(vertices_only,cp+27,sizeof(vertices_only));                                  /* the triangle's trigger vertex: no surfaces, no state */
        before=chip.writes;
        assert(cfg.transport.submit(cfg.transport.ctx,vertices_only,8)!=0 && chip.writes==before);
    }
    /* PRESENT_WINDOW through the library: the blit's source is the box minus the window's origin (100,50) */
    before=chip.writes;
    assert(!ciuki_riva_drm_present_window(CIUKI_DRM_BACK,out) && out[0]==2 && out[1]==win_stamp && out[2]==320 && out[3]==240);
    assert(chip.writes>before+6u+10u);
    assert(word(chip.reg+0x800000+NV3_3D_BLT_SRC)==((0u<<16)|200u) && word(chip.reg+0x800000+NV3_3D_BLT_DST)==((50u<<16)|300u) &&
           word(chip.reg+0x800000+NV3_3D_BLT_SIZE)==((100u<<16)|120u));                     /* box 1: source (200,0), destination (300,50) */
    assert(word(chip.reg+0x800300)==0xcc && word(chip.reg+0x802300)==0);                    /* handed back after the copy */
    assert(!ciuki_riva_drm_present_window(CIUKI_DRM_FRONT,out) && out[0]==2);               /* the desktop's repaint names FRONT */
    assert(ciuki_riva_drm_present_window(CIUKI_DRM_DEPTH,out)==-22 && ciuki_riva_drm_present_window(9,out)==-22);
    /* the boxes move with the window: the same present, another origin, a window that left (no box) copies nothing */
    win_desktop=(struct render3d_window){.x=300,.y=100,.count=1,.box={{300,100,620,340}}};++win_stamp;
    assert(!ciuki_riva_drm_present_window(CIUKI_DRM_BACK,out) && out[0]==1 && out[1]==win_stamp);
    assert(word(chip.reg+0x800000+NV3_3D_BLT_SRC)==0u && word(chip.reg+0x800000+NV3_3D_BLT_DST)==((100u<<16)|300u));
    win_desktop.count=0;++win_stamp;before=chip.writes;
    assert(!ciuki_riva_drm_present_window(CIUKI_DRM_BACK,out) && out[0]==0 && chip.writes>before);   /* only the hand-back */
    win_desktop=(struct render3d_window){.x=100,.y=50,.count=2,.box={{100,50,300,250},{300,50,420,150}}};
    /* CPU access: the client's back plane is readable and writable through the library; round 22: the window's FRONT plane IS that plane
     * (riva_wire.c layout_of names the back plane for it), so plane 0 is the same access, and the screen plane is never asked of the kernel
     * (it would be -EPERM) nor marked dirty */
    assert(!cfg.transport.cpu_plane(cfg.transport.ctx,1,10) && !cfg.transport.cpu_plane(cfg.transport.ctx,2,10));
    ciuki_riva_client_stats(&st);
    {
        const unsigned errors=st.errors;
        assert(!cfg.transport.cpu_plane(cfg.transport.ctx,0,10));
        ciuki_riva_client_stats(&st);assert(st.errors==errors);
    }
    /* a lease client of the same adapter is no window: the window's session ended first */
    /* the transport's reap ends the session; the next grant of the window (a new generation of the drawable) is opened with the request again */
    drm_reap(&svc,rb_gone);
    assert(!riva128_3d_active() && !svc.drm && claims[GL3D_CLAIM]<0);
    memset(chip.frame+plan.texture,0xa5,plan.texture_bytes);
    assert(cfg.transport.submit(cfg.transport.ctx,cp,n)==0 && ciuki_riva_drm_lost());       /* the frame is dropped, the program goes on */
    assert(ciuki_riva_drm_present_window(CIUKI_DRM_BACK,out)==0 && out[0]==0 && ciuki_riva_drm_lost());
    unsigned long long replayed=0;
    assert(!ciuki_riva_drm_rebind(0x78,7,&replayed) && !ciuki_riva_drm_lost() && riva128_3d_active() && rec.windowed &&
           rec.generation==2 && rec.token==0x78 && gl3d_rec->binding.clip.active && replayed>=plan.texture_bytes);
    assert(ciuki_riva_drm_windowed() && !memcmp(chip.frame+plan.texture,shadow+plan.texture,plan.texture_bytes));
    assert(!ciuki_riva_drm_present_window(CIUKI_DRM_BACK,out) && out[0]==2);                  /* the new session presents the window */
    assert(!ciuki_riva_drm_close() && !riva128_3d_active() && claims[GL3D_CLAIM]<0 && !marker_size && !ciuki_riva_drm_windowed());
    free(pairs);
}
static void gl3d_utah_client(void)
{
    struct ciuki_riva_layout lay;struct ciuki_riva_config cfg;struct ciuki_riva_client_stats st;
    struct nv3_3d_pair *pairs=calloc(NV3_3D_MAX_PAIRS+1,sizeof(*pairs));
    /* the wire numbers of both sides agree */
    assert(CIUKI_RIVA_DRIVER_ID==RIVA128_DRM_DRIVER_ID && CIUKI_RIVA_CHIPSET==RIVA128_DRM_CHIPSET &&
           CIUKI_RIVA_CMD_SUBMIT==RIVA128_DRM_CMD_SUBMIT && CIUKI_RIVA_CMD_IDLE==RIVA128_DRM_CMD_IDLE &&
           CIUKI_RIVA_MAX_PAIRS==NV3_3D_MAX_PAIRS && sizeof(struct ciuki_riva_pair)==sizeof(struct nv3_3d_pair));
    const struct accel_ops *o=drm_up();(void)o;
    gl3d_vfs=&fs;
    /* a texture heap with known content, so that the first read and the first diff are exact */
    struct nv3_3d_layout plan;assert(!riva128_3d_query(&plan));
    for(unsigned i=0;i<plan.texture_bytes;i++)chip.frame[plan.texture+i]=(uint8_t)(i*13u+(i>>9));
    assert(!ciuki_riva_drm_query(client_exchange,0,640,480,&lay) && lay.texture==plan.texture && lay.pitch==1280 &&
           lay.texture_bytes==plan.texture_bytes && lay.usable_bytes==RIVA_RAM-0x8000u && lay.bpp==15 && !riva128_3d_active());
    assert(ciuki_riva_drm_query(client_exchange,0,320,240,&lay)!=0);                    /* the 3D surfaces are the whole screen */
    /* open: the shadow holds the card's heap, the config is what the glue needs */
    assert(!ciuki_riva_drm_open(client_exchange,0,0x77,7,640,480,&cfg) && riva128_3d_active());
    assert(cfg.bpp==15 && cfg.ram_kbytes==(RIVA_RAM-0x8000u)/1024u && cfg.linear_size==RIVA_RAM-0x8000u &&
           cfg.buffer_offset[3]==plan.texture && cfg.buffer_offset[0]==0 && cfg.pitch_colour==1280 &&
           cfg.transport.cpu_plane && cfg.transport.texture_touch && cfg.transport.submit && cfg.transport.idle);
    uint8_t *shadow=cfg.linear_base;
    assert(!memcmp(shadow+plan.texture,chip.frame+plan.texture,plan.texture_bytes));
    ciuki_riva_client_stats(&st);assert(st.reads>=plan.texture_bytes/65536u && st.read_bytes==plan.texture_bytes && !st.uploads);
    assert(ciuki_riva_drm_open(client_exchange,0,0x77,7,640,480,&cfg)==-22);           /* one session per process */
    struct nv3_3d_client_view v={.buffer_offset={lay.front,plan.back,plan.depth,plan.texture,plan.texture}};
    unsigned n=g3_stream(pairs,&v);
    struct ciuki_riva_pair *cp=(struct ciuki_riva_pair *)pairs;
    /* a stream without an armed heap uploads nothing, even if the shadow differs (the arm is the driver's address) */
    shadow[plan.texture+100]^=0xff;
    assert(!cfg.transport.submit(cfg.transport.ctx,cp,n));
    ciuki_riva_client_stats(&st);assert(!st.uploads && !st.diffs && chip.frame[plan.texture+100]!=shadow[plan.texture+100]);
    /* armed: only the pages whose content changed travel, as runs */
    cfg.transport.texture_touch(cfg.transport.ctx);
    shadow[plan.texture+5*4096+7]^=0x55;shadow[plan.texture+9*4096]^=0x11;shadow[plan.texture+10*4096+4095]^=0x22;
    assert(!cfg.transport.submit(cfg.transport.ctx,cp,n));
    ciuki_riva_client_stats(&st);
    assert(st.diffs==1 && st.uploads==3 && st.upload_bytes==4u*4096u &&   /* page 0 (the unarmed write above), 5, and the run 9-10 */
           !memcmp(chip.frame+plan.texture,shadow+plan.texture,plan.texture_bytes));
    cfg.transport.texture_touch(cfg.transport.ctx);                                      /* armed, nothing changed */
    assert(!cfg.transport.submit(cfg.transport.ctx,cp,n));
    ciuki_riva_client_stats(&st);assert(st.diffs==2 && st.uploads==3);
    /* a run longer than one transfer record is split */
    cfg.transport.texture_touch(cfg.transport.ctx);
    for(unsigned i=0;i<100u*1024u;i+=1024)shadow[plan.texture+8192+i]^=0x5a;
    assert(!cfg.transport.submit(cfg.transport.ctx,cp,n));
    ciuki_riva_client_stats(&st);assert(st.uploads==3+2 && st.upload_bytes>=100u*1024u &&
           !memcmp(chip.frame+plan.texture,shadow+plan.texture,plan.texture_bytes));
    /* CPU planes: a stream made them stale; the first pixel refreshes the whole back plane */
    unsigned reads=st.reads;
    /* the chip model does not rasterize 3D (the host harness of gpuhist_utah_test.c does); stand in for the engine */
    *(uint16_t *)(chip.frame+plan.back+1280u*300u+2u*200u)=0x7abc;*(uint16_t *)(chip.frame+plan.depth+1280u*10u)=0x1357;
    assert(!cfg.transport.cpu_plane(cfg.transport.ctx,1,240));
    ciuki_riva_client_stats(&st);assert(st.reads>reads && !memcmp(shadow+plan.back,chip.frame+plan.back,1280u*480u));
    uint16_t hw=*(uint16_t *)(shadow+plan.back+1280u*300u+2u*200u);
    assert(hw==0x7abc);                                                                 /* the engine's pixel arrived */
    reads=st.reads;assert(!cfg.transport.cpu_plane(cfg.transport.ctx,1,241));
    ciuki_riva_client_stats(&st);assert(st.reads==reads);                              /* fresh: no second read */
    /* rows 240..242 written by the CPU: exactly those rows are uploaded before the next stream */
    *(uint16_t *)(shadow+plan.back+1280u*240u+20u)=0x1234;*(uint16_t *)(shadow+plan.back+1280u*242u+40u)=0x2345;
    assert(!cfg.transport.cpu_plane(cfg.transport.ctx,1,242));
    unsigned before_bytes=st.upload_bytes;
    assert(!cfg.transport.submit(cfg.transport.ctx,cp,n));
    ciuki_riva_client_stats(&st);assert(st.upload_bytes==before_bytes+3u*1280u);
    assert(*(uint16_t *)(chip.frame+plan.back+1280u*240u+20u)==0x1234 && *(uint16_t *)(chip.frame+plan.back+1280u*242u+40u)==0x2345);
    assert(!memcmp(shadow+plan.back+1280u*240u,chip.frame+plan.back+1280u*240u,1280u*3u));
    /* the stream just sent may have drawn: the next access reads the plane again */
    *(uint16_t *)(chip.frame+plan.back+1280u*400u+8u)=0x6dad;
    assert(!cfg.transport.cpu_plane(cfg.transport.ctx,1,400) && *(uint16_t *)(shadow+plan.back+1280u*400u+8u)==0x6dad);
    /* depth and front planes follow the same rules; texture/cache and rows past the height do not exist for the CPU */
    assert(!cfg.transport.cpu_plane(cfg.transport.ctx,2,0) && !cfg.transport.cpu_plane(cfg.transport.ctx,0,479));
    assert(*(uint16_t *)(shadow+plan.depth+1280u*10u)==0x1357);                          /* the depth plane was read too */
    assert(cfg.transport.cpu_plane(cfg.transport.ctx,3,0)==-22 && cfg.transport.cpu_plane(cfg.transport.ctx,1,480)==-22);
    /* a refused stream: the error reaches the driver, the stale rule still applies */
    struct ciuki_riva_pair bad[4];memcpy(bad,cp,sizeof(bad));bad[1].value=0x13370;
    unsigned writes=chip.writes;
    assert(cfg.transport.submit(cfg.transport.ctx,bad,4)!=0 && chip.writes==writes);
    ciuki_riva_client_stats(&st);assert(st.errors>=1);
    assert(cfg.transport.submit(cfg.transport.ctx,cp,0)==-22 && cfg.transport.submit(cfg.transport.ctx,cp,CIUKI_RIVA_MAX_PAIRS+1)==-22);
    assert(!cfg.transport.idle(cfg.transport.ctx));
    /* close hands the engine back and frees the shadow; everything afterwards is refused */
    assert(!ciuki_riva_drm_close() && !riva128_3d_active() && claims[GL3D_CLAIM]<0 && !gl3d_view && !marker_size);
    assert(cfg.transport.submit(cfg.transport.ctx,cp,n)==-22);
    assert(!ciuki_riva_drm_close());
    /* a library that cannot be created closes the DRM client again (a refused layout) */
    chip.frame[0]=0;
    assert(ciuki_riva_drm_open(client_exchange,0,0x77,7,800,600,&cfg)!=0 && !riva128_3d_active());
    free(pairs);
}
/* fx-kmod K2: RIVA128.CKM nominated, bound, started, refused while a full screen is up, stopped,
 * exited (the nine register windows) and reloaded. */
static const struct kfam_meta metas[]={KFAM_META(riva128_driver)};
/* CKM_MODULE is aligned(4) for the i686 module; the 64-bit host fixture reads an aligned copy. */
static struct ckm_module_info module_copy;
static void module_lifecycle(void)
{
    kfam_declarations(&module_copy,0,&metas[0]);
    reset(24);display_driver_unbind();window_releases=0;window_released_bytes=0;kfam_enters=kfam_leaves=0;
    const struct display_driver *stub=kfam_nominate(&fake.fb);
    assert(stub && display_driver_is_stub(stub) && !stub->probe && !stub->start && stub->match_count==1);
    assert(!strcmp(stub->id,"riva128") && !kfam_enters && !claim_calls && !maps && !chip.writes);
    const struct accel_ops *o=activate();
    assert(o && display_driver_bound()==&riva128_driver && engine.active);
    kfam_fullscreen=1;assert(!strcmp(kfam_query(),"busy_fullscreen"));kfam_fullscreen=0;assert(!kfam_query());
    riva128_module_exit();assert(!window_releases);
    assert(!attempt_end(&fs));
    exclusive=true;assert(!o->stop(o->ctx));exclusive=false;
    for(unsigned i=0;i<ARRAY_SIZE(windows);i++)assert(!windows[i].mapping);
    for(unsigned i=0;i<ARRAY_SIZE(claims);i++)assert(claims[i]<0);
    uint32_t bytes=0;for(unsigned i=0;i<ARRAY_SIZE(windows);i++){assert(windows[i].reservation);bytes+=windows[i].bytes;}
    assert(!window_releases);
    riva128_module_exit();
    assert(window_releases==ARRAY_SIZE(windows) && window_released_bytes==bytes);
    for(unsigned i=0;i<ARRAY_SIZE(windows);i++)assert(!windows[i].reservation);
    riva128_module_exit();assert(window_releases==ARRAY_SIZE(windows));
    commits=closes=opens=truncates=0;claim_calls=0;
    o=activate();assert(o && engine.active);                  /* reload: the windows are reserved again */
    for(unsigned i=0;i<ARRAY_SIZE(windows);i++)assert(windows[i].reservation);
    assert(!attempt_end(&fs));exclusive=true;assert(!o->stop(o->ctx));exclusive=false;
    riva128_module_exit();assert(window_releases==2*ARRAY_SIZE(windows));
    display_driver_unbind();assert(!display_driver_bound());
    assert(display_driver_bind(&fake.fb)==&riva128_driver && kfam_enters==kfam_leaves);
}
int main(void)
{
    memcpy(&module_copy,&ckm_module,sizeof(module_copy));
    kfam_load(&module_copy,metas,1,0,0);
    success(8);success(15);success(24);refusals();timeout_and_release();provider();gl3d_session();gl3d_vram_bracket();gl3d_drm();gl3d_window_drm();gl3d_utah_client();gl3d_utah_rebind();gl3d_utah_window();module_lifecycle();cleanup();
    puts("NV03 DDX owner: markers, claims, activation, formats, timeout/idle/release, provider and published lease PASS");
    return 0;
}
