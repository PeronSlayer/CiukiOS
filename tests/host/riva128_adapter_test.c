#include "boot_buffers_fixture.h"
/* Registry + production NV3 lifecycle with fake register/VFS/resource services.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "riva_ddx_model.h"
#include <ciuki/kernel.h>
#include <ciuki/swdib.h>
#include "../../src/kernel/drivers/video/riva128/nv3.h"
static struct riva_model chip;
static struct { struct fb_device fb; unsigned drains; } fake;
#include "../../src/kernel/drivers/video/riva128/driver.c"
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
const struct resource *registry_get(unsigned i) { return i<resource_count ? &resources[i] : 0; }
bool registry_valid(int h,gen_t gen)
{ return h>=0 && (unsigned)h<resource_count && resources[h].generation==gen && resources[h].state==RS_ACTIVE; }
int registry_claim(enum res_type type,uint32_t start,uint32_t end,const char *owner,bool share)
{
    claim_calls++; assert((marker_size && committed) || (exclusive && mode_pci)); assert(start<end && !share);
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
void *vmm_replace_mmio(void *window,uint32_t capacity,uint32_t phys,uint32_t bytes)
{
    maps++; assert(capacity==bytes && phys>=0xa0000 && window);
    if (map_fail_after==0) return 0;
    if (map_fail_after>0) map_fail_after--;
    return window;
}
void vmm_revoke_mmio(void *window,uint32_t bytes)
{ assert(window && bytes); revokes++; }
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
{ (void)flags;return p==RIVA_BAR1 && n<=RIVA_RAM; }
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
}
static const struct accel_ops *activate(void)
{
    assert(display_driver_bind(&fake.fb)==&riva128_driver);
    assert(riva128_driver.eligible(&fake.fb));
    assert(!riva128_driver.attempt_begin(&fs));
    assert(marker_size && commits==1 && closes==1 && !claim_calls);
    return riva128_driver.start(&fake.fb,0);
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
    success(8);success(15);success(24);refusals();timeout_and_release();provider();module_lifecycle();cleanup();
    puts("NV03 DDX owner: markers, claims, activation, formats, timeout/idle/release, provider and published lease PASS");
    return 0;
}
