/* Real DDX + production kernel transport, fake registry/MMIO only. MIT */
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include <ciuki/timing.h>
#include "../../src/kernel/drivers/video/i740/platform.h"
#include "../../src/kernel/drivers/video/i740/ddx.h"
#include "i740_ddx_model.h"
#include <errno.h>
static struct resource resources[256];
#ifdef I740_OWNER_HOST_TEST
#include <ciuki/display_driver.h>
#include <ciuki/display.h>
#include <ciuki/dos_video_modes.h>
#include "../../src/kernel/fs/vfs.h"
extern const struct display_driver i740_driver;
extern void i740_module_release(void);
void i810_module_release(void) {}
int i8103d_probe_join(void) {return 0;}
#include "../../src/kernel/drivers/video/intel2d/module.c"
#include "kmod_family_fixture.h"
static const struct kfam_meta module_metas[]={KFAM_META(i740_driver),KFAM_META(i810_driver),
    KFAM_META(intel2d_gen2_driver),KFAM_META(intel2d_gen3_driver)};
static struct fb_device live_frame;
static struct pci_func live_gpu;
static struct vfs volume_vfs;
static struct fat_volume volume;
static size_t marker_size;
static bool marker_error;
static unsigned commits;
unsigned pci_count(void) {return 1;}
const struct pci_func *pci_get(unsigned i) {return i?NULL:&live_gpu;}
const struct fb_device *fbdev_get(void) {return &live_frame;}
unsigned fbdev_native_capabilities(void) {return 0;}
bool fbdev_cpu_ready(void) {return true;}
int fbdev_accel_probe(const struct fb_device *fb,int (*probe)(void *),void *ctx)
{assert(fb==&live_frame);return probe(ctx);}
int display_fullscreen_checkpoint(const char *site,int elapsed)
{(void)site;(void)elapsed;return 0;}
int registry_quarantine(int h,gen_t g) {assert(resources[h].generation==g);resources[h].state=RS_QUARANTINED;return 0;}
bool registry_valid(int h,gen_t g)
{const struct resource *r=h>=0?registry_get((unsigned)h):NULL;return r && r->generation==g && r->state!=RS_RELEASED && r->state!=RS_QUARANTINED;}
int vfs_table_init(struct vfs *v,struct vfs_table *t,unsigned drive)
{assert(v==&volume_vfs && drive==2);memset(t,0,sizeof(*t));return 0;}
void vfs_table_destroy(struct vfs_table *t) {(void)t;}
int vfs_stat(struct vfs_table *t,const char *path,struct fat_entry *out)
{(void)t;if(marker_error)return -FS_EIO;out->size=strstr(path,"/accel.cfg")?0:marker_size;return 0;}
int vfs_open(struct vfs_table *t,const char *path,unsigned flags,enum vfs_share share,uint8_t attr)
{(void)t;(void)attr;assert(path && flags==(VFS_WRITE|VFS_CREATE) && share==VFS_DENY_ALL);return 0;}
int vfs_write(struct vfs_table *t,int fd,const void *p,size_t n,size_t *done)
{(void)t;(void)fd;assert(p && n);*done=marker_size=n;return 0;}
int vfs_truncate(struct vfs_table *t,int fd,uint64_t size)
{(void)t;(void)fd;assert(!size);marker_size=0;return 0;}
int vfs_commit(struct vfs_table *t,int fd) {(void)t;(void)fd;commits++;return 0;}
int vfs_close(struct vfs_table *t,int fd) {(void)t;(void)fd;return 0;}
#endif
struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks;
uint64_t g_tsc_per_ms;
bool g_cpu_tsc;
static struct i740_model model;
static unsigned used, claims, releases, revokes, io_reads, io_writes, maps, framebuffer_drains;
static int claim_cut, map_cut, activate_cut, release_cut;
static bool wc, alias_refused;
static unsigned checks;
unsigned windows_returned;
#define CHECK(x) do {checks++;if(!(x)){fprintf(stderr,"platform line %d: %s\n",__LINE__,#x);abort();}}while(0)
void framebuffer_write_drain(void)
{
    CHECK(!model.hang && !model.dead && !model.fifo_count);
    framebuffer_drains++;
}
const struct resource *registry_get(unsigned i) {return i<used?&resources[i]:NULL;}
uint32_t pci_bar_bytes(const struct pci_func *p, unsigned bar)
{(void)p;return bar==0?0x1000000:bar==1?I740_REGISTER_BYTES:0;}
int registry_claim(enum res_type type, uint32_t start, uint32_t end, const char *owner, bool share)
{
    CHECK(!share && end>start && used<256);
    if(claim_cut>=0 && (int)claims++==claim_cut)return -EBUSY;
    for(unsigned i=0;i<used;i++)if(resources[i].state!=RS_RELEASED && resources[i].type==type)
        CHECK(end<=resources[i].start || start>=resources[i].end);
    unsigned at=used++;
    resources[at]=(struct resource){.type=type,.start=start,.end=end,.owner=owner,.generation=at+1,.state=RS_CLAIMED};
    return (int)at;
}
int registry_activate(int handle, gen_t generation)
{
    CHECK(resources[handle].generation==generation && resources[handle].state==RS_CLAIMED);
    if(activate_cut==handle)return -EIO;
    resources[handle].state=RS_ACTIVE;return 0;
}
int registry_quiesce(int handle, gen_t generation, bool (*idle)(int,gen_t))
{
    CHECK(resources[handle].generation==generation && resources[handle].state==RS_ACTIVE);
    CHECK(idle(handle,generation));resources[handle].state=RS_QUIESCING;return 0;
}
int registry_release(int handle, uint32_t generation)
{
    CHECK(resources[handle].generation==generation);
    CHECK(resources[handle].state==RS_CLAIMED || resources[handle].state==RS_QUIESCING);
    if(release_cut==handle)return -EIO;
    resources[handle].state=RS_RELEASED;releases++;return 0;
}
void *vmm_reserve_mmio(uint32_t capacity)
{
    return capacity==I740_REGISTER_BYTES?model.reg:capacity==I740_FONT_BYTES?model.vga:
        capacity==16u*1024u*1024u?model.frame:NULL;
}
void vmm_release_mmio(void *window,uint32_t bytes)
{
    CHECK((window==model.reg && bytes==I740_REGISTER_BYTES) ||
          (window==model.frame && bytes==(16u*1024u*1024u)) || (window==model.vga && bytes==I740_FONT_BYTES));
    windows_returned++;
}
static void *map_window(void *window,uint32_t capacity,uint32_t physical,uint32_t bytes)
{
    CHECK(bytes && bytes<=capacity);
    CHECK(!(physical&(PAGE_SIZE-1)) && !(bytes&(PAGE_SIZE-1)) && !((uintptr_t)window&15));
    if(map_cut>=0 && (int)maps++==map_cut)return NULL;
    if(physical>=I740_FB && (uint64_t)physical+bytes<=(uint64_t)I740_FB+I740_RAM)
        CHECK(window==model.frame+(physical-I740_FB));
    else if(physical==I740_REG)CHECK(window==model.reg && bytes==I740_REGISTER_BYTES);
    else CHECK(physical==0xa0000 && window==model.vga && bytes==I740_FONT_BYTES);
    return window;
}
void *vmm_replace_mmio(void *window,uint32_t capacity,uint32_t physical,uint32_t bytes)
{return map_window(window,capacity,physical,bytes);}
void *vmm_alias_write_combined(void *window,uint32_t capacity,uint32_t physical,uint32_t bytes)
{CHECK(wc && physical==I740_FB);return map_window(window,capacity,physical,bytes);}
bool vmm_cache_alias_ok(uint32_t physical,uint32_t bytes,uint32_t cache)
{
    (void)bytes;
    if(alias_refused)return false;
    return physical!=I740_FB || cache==(wc?0:PTE_PCD|PTE_PWT);
}
void vmm_revoke_mmio(void *window,uint32_t bytes)
{
    CHECK((window==model.reg && bytes==I740_REGISTER_BYTES) ||
        (window==model.frame && bytes==I740_RAM) || (window==model.vga && bytes==I740_FONT_BYTES));revokes++;
}
uint32_t i740_host_read(volatile uint8_t *p,unsigned width)
{
    uint32_t v=0;io_reads++;
    CHECK(!model_read(&model,I740_REG+(uintptr_t)(p-model.reg),width,&v));return v;
}
void i740_host_write(volatile uint8_t *p,unsigned width,uint32_t value)
{io_writes++;CHECK(!model_write(&model,I740_REG+(uintptr_t)(p-model.reg),width,value));}
uint8_t i740_host_in(uint16_t port) {io_reads++;return model_vga_in(&model,port);}
void i740_host_out(uint16_t port,uint8_t value) {io_writes++;model_vga_out(&model,port,value);}
int udelay(uint32_t us) {model.time+=us;g_ticks=model.time/1000;return 0;}
void kpreempt_point(void) {}
uint64_t ktime_cycles(void) {return model.time;}
void klog(const char *format,...) {(void)format;}
int kvsnprintf(char *b,size_t bytes,const char *format,va_list args) {return vsnprintf(b,bytes,format,args);}
static struct pci_func gpu(void)
{return (struct pci_func){.vendor=0x8086,.device=0x7800,.class_code=3,.command=3,.bar={I740_FB,I740_REG}};}
static struct fb_device frame(void)
{return (struct fb_device){.present=true,.phys=I740_FB,.size=640*480*2,.pitch=1280,.width=640,.height=480,.bpp=16,
    .red_size=5,.red_pos=11,.green_size=6,.green_pos=5,.blue_size=5,
    .mapped=model.frame,.handle=0,.generation=1};}
static void setup(void)
{
    model_init(&model,16);memset(resources,0,sizeof(resources));memset(&g_boot,0,sizeof(g_boot));
    used=1;claims=releases=revokes=io_reads=io_writes=maps=framebuffer_drains=0;
    claim_cut=map_cut=activate_cut=release_cut=-1;alias_refused=wc=false;g_ticks=0;
    resources[0]=(struct resource){.type=RES_MMIO,.start=I740_FB,.end=I740_FB+0x100000,.owner="fbdev",.state=RS_ACTIVE,.generation=1};
    g_boot.kernel_start=0x100000;g_boot.kernel_end=0x800000;
    g_boot.e820_count=1;g_boot.e820[0]=(struct ciuki_e820){.base=0x100000,.length=0xff00000,.type=CBI_E820_RAM};
}
static void finished(struct i740_platform *p)
{
    CHECK(!i740_platform_release(p,true));CHECK(!p->pool.base);
    for(unsigned i=1;i<used;i++)CHECK(resources[i].state==RS_RELEASED);
    model_fini(&model);
}
static void handoffs(void)
{
    for(unsigned cut=0;cut<9;cut++) {
        setup();struct i740_ddx d;i740_ddx_init(&d);struct pci_func pci=gpu();struct fb_device fb=frame();
        CHECK(!i740_ddx_start(&d,&pci,&fb,I740_RAM,true));
        CHECK(i740_platform_handoff(&d.platform,d.port)==-EBUSY && !revokes);
        struct accel_cursor cursor={.foreground=0xffff};cursor.image[0]=cursor.mask[0]=0x80000000;
        CHECK(!i740_ddx_cursor_set(&d,&cursor) && !i740_ddx_cursor_show(&d,true));
        CHECK(!i740_ddx_suspend(&d) && i740_port_suspended(d.port) && !d.platform.acquired);
        CHECK(d.platform.pool.base && d.platform.pool.used); /* original save still alive */
        unsigned reads=io_reads,writes=io_writes;
        const uint8_t bits[8]={0};
        CHECK(!i740_port_capabilities(d.port));
        CHECK(i740_port_fill(d.port,0,0,8,8,1)<0 && i740_port_copy(d.port,0,0,4,4,8,8)<0);
        CHECK(i740_port_pattern(d.port,0,0,8,8,bits,1,0)<0 && i740_port_expand(d.port,0,0,8,8,bits,1,1,0)<0);
        CHECK(i740_port_cursor_image(d.port,bits,bits)<0 && i740_port_cursor_colors(d.port,0,1)<0);
        CHECK(i740_port_cursor_move(d.port,0,0)<0 && i740_port_cursor_show(d.port,false)<0);
        CHECK(i740_port_dpms(d.port,0)<0 && i740_port_palette(d.port,0,0,bits)<0 && i740_port_sync(d.port)<0);
        CHECK(i740_port_attach(d.port,&d.layout,&d.mode)<0 && i740_port_enter(d.port,&d.layout,&d.mode)<0);
        CHECK(i740_port_leave(d.port)<0 && i740_port_close(d.port)<0 && i740_port_destroy(d.port)<0);
        CHECK(reads==io_reads && writes==io_writes);
        resources[0].generation++;fb.generation++;
        resources[0].end=fb.phys+fb.size;
        claims=maps=0;
        if(cut<5)claim_cut=(int)cut;else map_cut=(int)cut-5;
        CHECK(i740_ddx_reacquire(&d,&pci,&fb,false)<0 && i740_port_suspended(d.port));
        CHECK(!d.platform.acquired && d.platform.pool.used);
        for(unsigned i=1;i<used;i++)CHECK(resources[i].state==RS_RELEASED);
        claim_cut=map_cut=-1;
        CHECK(!i740_ddx_reacquire(&d,&pci,&fb,false) && d.active);
        CHECK(!i740_ddx_fill(&d,&(struct fb_rect){0,0,4,4},0x1234));
        CHECK(!i740_ddx_suspend(&d));
        CHECK(!i740_ddx_reacquire(&d,&pci,&fb,true) && !d.active);
        CHECK(!i740_ddx_stop(&d));finished(&d.platform);
    }
    puts("i740 handoff: suspended entry points, all claim/map cuts, retained save and retry PASS");
}
static void events(void)
{
    for(unsigned app=0;app<2;app++) {
        setup();struct i740_ddx d;i740_ddx_init(&d);struct pci_func pci=gpu();struct fb_device fb=frame();
        model.cr[1]=79;model.cr[0x12]=0xdf;model.cr[0x31]=1;model.cr[0x13]=160;model.xr[0x81]=5;model.xr[0x20]=0x10;
        CHECK(!i740_ddx_start(&d,&pci,&fb,I740_RAM,app!=0) && d.active);
        struct fb_rect r={0,0,16,16};CHECK(!i740_ddx_fill(&d,&r,0x1234));
        CHECK(!i740_ddx_copy(&d,&r,4,4) && model_pixel(&model,19,19)==0x1234);
        const uint8_t bits[8]={0x81,0x42,0x24,0x18,0xff,0,0xa5,0x5a};
        CHECK(!i740_ddx_pattern(&d,&r,bits,0x5678,0x9abc));
        unsigned writes=io_writes;
        CHECK(i740_ddx_copy(&d,&r,INT32_MAX,INT32_MAX)==-EOPNOTSUPP && writes==io_writes);
        struct accel_cursor cursor={.foreground=0xf800,.background=0x7e0};cursor.image[0]=0x80000000;cursor.mask[0]=0xc0000000;
        CHECK(!i740_ddx_cursor_set(&d,&cursor));CHECK(!i740_ddx_cursor_move(&d,-7,9));CHECK(!i740_ddx_cursor_show(&d,true));
        CHECK(model.xr[0xa4]==7 && model.xr[0xa5]==0x80 && model.xr[0xa6]==9);
        CHECK(model.cursor_dac[12]==0 && model.cursor_dac[13]==(app?255:63) && model.cursor_dac[14]==0);
        CHECK(model.cursor_dac[15]==(app?255:63) && model.cursor_dac[16]==0 && model.cursor_dac[17]==0);
        CHECK(!i740_ddx_dpms(&d,3));CHECK((model.xr[0x61]&10)==10);CHECK(!i740_ddx_dpms(&d,0));
        CHECK(!i740_ddx_sync(&d));
        if(app) {
            struct fb_device other=fb;other.width=640;other.height=400;
            CHECK(!i740_ddx_set_mode(&d,&other));CHECK(d.mode.height==400);
            CHECK(!i740_ddx_set_mode(&d,&fb));
        } else CHECK(i740_ddx_set_mode(&d,&fb)==-EIO);
        CHECK(!i740_ddx_stop(&d));CHECK(!d.port && !d.active && !d.platform.acquired && !d.platform.pool.base);
        /* Firmware/DOS changes the resource generations between sessions. */
        resources[0].generation++;fb.generation++;
        CHECK(!i740_ddx_start(&d,&pci,&fb,I740_RAM,app!=0));CHECK(!i740_ddx_stop(&d));
        finished(&d.platform);
    }
    setup();struct i740_ddx d;i740_ddx_init(&d);struct pci_func pci=gpu();struct fb_device fb=frame();
    CHECK(!i740_ddx_start(&d,&pci,&fb,I740_RAM,true));
    model.hang=true;
    CHECK(i740_ddx_fill(&d,&(struct fb_rect){0,0,4,4},0x1234)<0 && d.quarantined && !d.active);
    CHECK(i740_ddx_stop(&d)<0 && d.port && d.platform.acquired && !revokes);
    model.hang=false;CHECK(!i740_ddx_stop(&d) && !d.port && !d.platform.acquired);
    CHECK(i740_ddx_start(&d,&pci,&fb,I740_RAM,true)==-EIO); /* quarantine survives stop */
    finished(&d.platform);
    setup();i740_ddx_init(&d);pci=gpu();fb=frame();
    CHECK(!i740_ddx_start(&d,&pci,&fb,I740_RAM,true));
    resources[0].generation++;
    unsigned writes=io_writes,reads=io_reads;
    CHECK(i740_ddx_fill(&d,&(struct fb_rect){0,0,4,4},0x1234)==-EIO && d.quarantined);
    CHECK(writes==io_writes && reads==io_reads && !revokes);
    CHECK(i740_ddx_stop(&d)<0 && d.port && !revokes);
    resources[0].generation--;CHECK(!i740_ddx_stop(&d));finished(&d.platform);
    puts("i740 display events: preserved scanout, pixels/cursor/DPMS, explicit modes, generation return and guarded stop PASS");
}
#ifdef I740_OWNER_HOST_TEST
static int owner_fixture(void)
{
    setup();live_frame=frame();live_gpu=gpu();g_boot.display.vram_bytes=I740_RAM;
    live_frame.width=1024;live_frame.height=768;live_frame.pitch=2048;live_frame.size=2048*768;
    resources[0].end=I740_FB+live_frame.size;
    model.width=1024;model.height=768;model.pitch=2048;
    model.cr[1]=127;model.cr[0x12]=0xff;model.cr[0x31]=2;model.cr[0x13]=0;model.cr[0x41]=1;
    model.xr[0x80]=0x80;model.xr[0x81]=5;model.xr[0x20]=0x10;
    memset(&volume_vfs,0,sizeof(volume_vfs));memset(&volume,0,sizeof(volume));
    volume.mounted=true;volume_vfs.volumes[2]=&volume;
    const struct display_driver *d=display_driver_bind(&live_frame);CHECK(d==&i740_driver);
    CHECK(d->eligible(&live_frame));
    marker_error=true;CHECK(d->attempt_begin(&volume_vfs)<0);CHECK(!d->start(&live_frame,&volume_vfs));
    /* A failed marker is a permanent attempt for that boot. The healthy
     * scenario below runs in a separate process (no test-only owner reset). */
    CHECK(!io_reads && !io_writes && used==1);
    puts("i740 candidate owner: failed durable marker refuses hardware PASS");
    model_fini(&model);return 0;
}
static int owner_healthy(void)
{
    setup();live_frame=frame();live_gpu=gpu();g_boot.display.vram_bytes=I740_RAM;
    live_frame.width=1024;live_frame.height=768;live_frame.pitch=2048;live_frame.size=2048*768;
    resources[0].end=I740_FB+live_frame.size;
    model.width=1024;model.height=768;model.pitch=2048;
    model.cr[1]=127;model.cr[0x12]=0xff;model.cr[0x31]=2;model.cr[0x13]=0;model.cr[0x41]=1;
    model.xr[0x80]=0x80;model.xr[0x81]=5;model.xr[0x20]=0x10;
    memset(&volume_vfs,0,sizeof(volume_vfs));memset(&volume,0,sizeof(volume));
    volume.mounted=true;volume_vfs.volumes[2]=&volume;
    const struct display_driver *d=display_driver_bind(&live_frame);CHECK(d==&i740_driver);
    g_boot.flags|=CBI_F_SAFE_MODE;
    CHECK(!d->eligible(&live_frame) && !d->modes->supported(&live_frame,0x111));
    CHECK(d->attempt_begin(&volume_vfs)<0 && !io_reads && !io_writes && used==1);
    g_boot.flags&=~CBI_F_SAFE_MODE;
    CHECK(d->eligible(&live_frame));CHECK(!d->attempt_begin(&volume_vfs) && marker_size==4 && commits==1);
    uint8_t saved[2048];memcpy(saved,model.frame,sizeof(saved));
    const struct accel_ops *ops=d->start(&live_frame,&volume_vfs);
    CHECK(ops && (ops->capabilities(ops->ctx)&1) && ops->cpu_ready(ops->ctx));
    CHECK(!memcmp(saved,model.frame,sizeof(saved)));CHECK(!d->attempt_end(&volume_vfs) && !marker_size && commits==2);
    i740_module_release();CHECK(!windows_returned); /* still bound/active */
    CHECK(!ops->fill_rect(ops->ctx,&(struct fb_rect){40,40,8,8},0x1234));CHECK(model_pixel(&model,43,43)==0x1234);
    uint32_t first=0,end=ops->offscreen(ops->ctx,&first);CHECK(first>=live_frame.height && end>first+2);
    const uint16_t upload[4]={0x1256,0x3478,0x569a,0x78bc};
    struct fb_rect destination={2,(int32_t)first,2,2};
    uint32_t guard=model_pixel(&model,1,first);
    CHECK(!ops->write_rect(ops->ctx,&destination,&destination,upload,4));
    CHECK(framebuffer_drains==1 && model_pixel(&model,2,first)==0x1256 && model_pixel(&model,3,first+1)==0x78bc);
    CHECK(model_pixel(&model,1,first)==guard);
    CHECK(ops->write_rect(ops->ctx,&destination,&destination,upload,3)<0 && framebuffer_drains==1);
    CHECK(!ops->flip(ops->ctx,first,false));model.no_retrace=true;
    unsigned releases_before=releases;
    for(unsigned retry=0;retry<2;retry++) {
        CHECK(ops->resident_release(ops->ctx)==-ETIMEDOUT && releases==releases_before);
        CHECK(ops->capabilities(ops->ctx)&1u);
    }
    model.no_retrace=false;
    CHECK(!ops->stop(ops->ctx) && !d->fallback());
    const struct display_mode_provider *m=d->modes;
    CHECK(m && m->supported(&live_frame,0x111));CHECK(!m->supported(&live_frame,0x133));
    CHECK(!m->prepare(&live_frame,0x111));resources[0].state=RS_QUIESCING;
    CHECK(!m->begin(0x111));struct display_lfb lfb;CHECK(!m->lfb(&lfb) && lfb.width==640 && lfb.bpp==16);
    const uint8_t bytes[4]={1,2,3,4};CHECK(!m->write(0,bytes,4) && !memcmp(model.frame,bytes,4));
    CHECK(m->write(DOS_VBE_LEGACY_BYTES-1,bytes,4)<0);
    for(unsigned i=0;i<4;i++) {
        const uint16_t ids[]={0x101,0x103,0x111,0x114};
        CHECK(!m->set_mode(ids[i]));CHECK(!m->lfb(&lfb));
        CHECK(lfb.width==(i&1?800:640) && lfb.bpp==(i<2?8:16));
    }
    CHECK(!m->end());m->complete(true);resources[0].state=RS_ACTIVE;
    CHECK(m->lfb(&lfb)<0); /* no stale alias after end */
    resources[0].generation++;live_frame.generation++;
    CHECK(d->eligible(&live_frame));CHECK(!d->attempt_begin(&volume_vfs));
    ops=d->start(&live_frame,&volume_vfs);CHECK(ops);CHECK(!d->attempt_end(&volume_vfs));
    model.hang=true;unsigned before=revokes;
    CHECK(ops->fill_rect(ops->ctx,&(struct fb_rect){0,0,4,4},0)<0);
    CHECK(!ops->cpu_ready(ops->ctx));CHECK(ops->stop(ops->ctx)<0 && revokes==before);
    model.hang=false;CHECK(!ops->stop(ops->ctx));CHECK(!d->eligible(&live_frame));
    for(unsigned i=1;i<used;i++)CHECK(resources[i].state==RS_RELEASED);
    model_fini(&model);
    i740_module_release();CHECK(windows_returned==3);
    i740_module_release();CHECK(windows_returned==3);
    display_driver_unbind();
    CHECK(display_driver_bind(&live_frame)==&i740_driver && i740_driver.eligible(&live_frame));
    i740_module_release();CHECK(windows_returned==3);
    puts("i740 module owner: stub, metadata, markers, start, refused release, stop, exit and reload PASS");
    return 0;
}
static int owner_publication(unsigned scenario)
{
    setup();live_frame=frame();live_gpu=gpu();g_boot.display.vram_bytes=I740_RAM;
    live_frame.width=1024;live_frame.height=768;live_frame.pitch=2048;live_frame.size=2048*768;
    resources[0].end=I740_FB+live_frame.size;
    model.width=1024;model.height=768;model.pitch=2048;
    model.cr[1]=127;model.cr[0x12]=0xff;model.cr[0x31]=2;model.cr[0x13]=0;model.cr[0x41]=1;
    model.xr[0x80]=0x80;model.xr[0x81]=5;model.xr[0x20]=0x10;
    model.xr[0xa4]=17;model.xr[0xa6]=23;model.xr[0x61]=2;
    uint8_t cr[25],dac[768],cursor_dac[6];
    memcpy(cr,model.cr,sizeof(cr));memcpy(dac,model.dac,sizeof(dac));
    memcpy(cursor_dac,model.cursor_dac+12,sizeof(cursor_dac));
    memset(&volume_vfs,0,sizeof(volume_vfs));memset(&volume,0,sizeof(volume));
    volume.mounted=true;volume_vfs.volumes[2]=&volume;
    const struct display_driver *d=display_driver_bind(&live_frame);CHECK(d==&i740_driver);
    const struct display_mode_provider *m=d->modes;
    const struct fb_device desktop=live_frame;
    CHECK(m->publish && m->supported(&live_frame,0x111));
    unsigned cycles=scenario==0?3:1;
    if(scenario==11)wc=true;
    for(unsigned cycle=0;cycle<cycles;cycle++) {
        uint16_t id=(cycle&1 || scenario==11)?0x114:0x111;
        CHECK(!m->prepare(&live_frame,id));resources[live_frame.handle].state=RS_QUIESCING;
        CHECK(!m->begin(id));
        struct fb_device next={0};struct display_lfb lfb;
        if(scenario==1 || scenario==2) {
            unsigned before=revokes;
            if(scenario==1)model.hang=true;
            else release_cut=(int)used-3; /* MMIO claim */
            CHECK(m->publish(&next)<0);
            if(scenario==1)CHECK(revokes==before);
            else CHECK(revokes==before+3 && resources[release_cut].state==RS_QUIESCING);
            model.hang=false;release_cut=-1;
            CHECK(!m->end());m->complete(true);
            goto restored;
        }
        if(scenario==3) { /* indexed publication has its own DAC contract */
            CHECK(!m->set_mode(0x101));unsigned before=revokes;
            CHECK(m->publish(&next)==-EOPNOTSUPP && revokes==before);
            CHECK(!m->end());m->complete(true);goto restored;
        }
        unsigned before=revokes;
        CHECK(!m->publish(&next) && revokes==before+3 && !next.mapped && next.handle==-1);
        CHECK(next.width==(id==0x114?800:640) && next.bpp==16 && next.mode_id==id);
        CHECK(((unsigned)model.cr[1]+1)*8==next.width);
        CHECK((((unsigned)model.cr[0x31]<<8)|model.cr[0x12])+1==next.height);
        CHECK((((unsigned)model.cr[0x41]<<8)|model.cr[0x13])*8==next.pitch);
        CHECK((model.xr[0x81]&15)==5); /* programmed RGB565, not requested geometry alone */
        model.width=next.width;model.height=next.height;model.pitch=next.pitch;model.bpp=next.bpp;
        CHECK(m->publish(&next)<0 && m->lfb(&lfb)<0 && m->write(0,"x",1)<0 && m->set_mode(0x114)<0);
        for(unsigned i=1;i<used;i++)if((int)i!=live_frame.handle)CHECK(resources[i].state==RS_RELEASED);
        /* fbdev_change_commit: retire the old lease and claim the exact
         * packed extent, including the non-page-aligned 800x600 boundary. */
        CHECK(!registry_release(live_frame.handle,live_frame.generation));
        next.handle=registry_claim(RES_MMIO,next.phys,next.phys+next.size,"fbdev",false);
        next.generation=resources[next.handle].generation;CHECK(!registry_activate(next.handle,next.generation));
        next.present=true;next.mapped=model.frame;live_frame=next;
        if(scenario==4) { /* return without any accelerator reattachment */
            resources[live_frame.handle].state=RS_QUIESCING;
            CHECK(!m->end());m->complete(true);goto restored;
        }
        CHECK(d->eligible(&live_frame));CHECK(!d->attempt_begin(&volume_vfs));
        if((scenario>=5 && scenario<=8) || scenario==12) {
            if(scenario==5)live_frame.generation++;
            if(scenario==6)live_frame.pitch+=16;
            if(scenario==7) {map_cut=0;maps=0;}
            if(scenario==8) {claim_cut=0;claims=0;}
            if(scenario==12)model.hang=true;
            unsigned writes=io_writes,reads=io_reads;
            CHECK(!d->start(&live_frame,&volume_vfs));
            if(scenario==5 || scenario==6)CHECK(io_writes==writes && io_reads==reads);
            if(scenario==5)live_frame.generation--;
            if(scenario==6)live_frame.pitch-=16;
            map_cut=claim_cut=-1;
            resources[live_frame.handle].state=RS_QUIESCING;
            if(scenario==12) {
                unsigned before=revokes;
                CHECK(m->end()<0 && revokes==before); /* failed resume consumed the old idle proof */
                model.hang=false;
            }
            CHECK(!m->end());m->complete(true);goto restored;
        }
        const struct accel_ops *ops=d->start(&live_frame,&volume_vfs);CHECK(ops);
        CHECK(!d->attempt_end(&volume_vfs) && !marker_size);
        CHECK(!ops->fill_rect(ops->ctx,&(struct fb_rect){4,4,8,8},0x1234));CHECK(model_pixel(&model,7,7)==0x1234);
        struct accel_cursor c={.background=0x7e0,.foreground=0xf800};c.image[0]=c.mask[0]=0x80000000;
        CHECK(!ops->cursor_set(ops->ctx,&c));CHECK(!ops->cursor_show(ops->ctx,true));
        CHECK(model.xr[0x80]&0x10);
        if(scenario==9) {
            model.hang=true;before=revokes;
            CHECK(ops->stop(ops->ctx)<0 && revokes==before && !ops->cpu_ready(ops->ctx));
            model.hang=false;
        }
        CHECK(!ops->stop(ops->ctx) && !(model.xr[0x80]&0x10));
        CHECK(model.cr[1]==(id==0x114?99:79)); /* stop keeps application scanout */
        before=io_writes;CHECK(ops->fill_rect(ops->ctx,&(struct fb_rect){0,0,4,4},0)<0 && io_writes==before);
        resources[live_frame.handle].state=RS_QUIESCING;
        if(scenario==10) {
            model.drop_cursor_restore=true;before=revokes;
            CHECK(m->end()<0 && revokes==before);
            model.drop_cursor_restore=false;
        }
        CHECK(!m->end());m->complete(true);
restored:
        CHECK(!memcmp(model.cr,cr,sizeof(cr)) && !memcmp(model.dac,dac,sizeof(dac)));
        CHECK(!memcmp(model.cursor_dac+12,cursor_dac,sizeof(cursor_dac)));
        CHECK(model.xr[0xa4]==17 && model.xr[0xa6]==23 && model.xr[0x61]==2);
        CHECK(!m->end() && m->lfb(&lfb)<0);
        for(unsigned i=1;i<used;i++)if((int)i!=live_frame.handle)CHECK(resources[i].state==RS_RELEASED);
        CHECK(!registry_release(live_frame.handle,live_frame.generation));
        live_frame=desktop;
        live_frame.handle=registry_claim(RES_MMIO,desktop.phys,desktop.phys+desktop.size,"fbdev",false);
        live_frame.generation=resources[live_frame.handle].generation;
        CHECK(!registry_activate(live_frame.handle,live_frame.generation));
    }
    model_fini(&model);
    printf("i740 native publication scenario %u: snapshot, authority, return PASS\n",scenario);
    return 0;
}
#endif
int main(int argc,char **argv)
{
#ifdef I740_OWNER_HOST_TEST
    kfam_load(&ckm_module,module_metas,4,NULL,0);
    kfam_declarations(&ckm_module,0,&module_metas[0]);
#endif
#ifdef I740_OWNER_HOST_TEST
    if(argc==3 && !strcmp(argv[1],"--owner-publish"))return owner_publication((unsigned)strtoul(argv[2],NULL,10));
    if(argc==2 && !strcmp(argv[1],"--owner-marker"))return owner_fixture();
    if(argc==2 && !strcmp(argv[1],"--owner"))return owner_healthy();
#else
    (void)argc;(void)argv;
#endif
    handoffs();
    for(unsigned cache=0;cache<2;cache++) {
        setup();wc=cache!=0;
        struct i740_platform p;i740_platform_init(&p);struct pci_func pci=gpu();struct fb_device fb=frame();
        CHECK(!i740_platform_acquire(&p,&pci,&fb,I740_RAM) && i740_platform_live(&p));
        CHECK(i740_platform_acquire(&p,&pci,&fb,I740_RAM)==-EBUSY);
        struct xddx *port=NULL;CHECK(!i740_port_open(&p.pci,&p.services,NULL,0,&port));
        const struct xddx_layout l={16,16,640};const struct xddx_mode m={640,480,60};
        CHECK(!i740_port_enter(port,&l,&m));CHECK(!i740_port_fill(port,0,0,8,8,0x4567));
        CHECK(model_pixel(&model,3,3)==0x4567);
        CHECK(i740_platform_release(&p,false)==-EBUSY && i740_platform_live(&p) && !revokes);
        for(unsigned lease=0;lease<I740_LEASES+1;lease++) {
            unsigned handle=lease==I740_LEASES?0:(unsigned)p.handle[lease];
            gen_t saved=resources[handle].generation;resources[handle].generation++;
            CHECK(!i740_platform_live(&p));unsigned reads=io_reads,writes=io_writes;
            uint32_t value=0;void *mapped=(void *)1;
            CHECK(p.services.physical_read(&p,I740_REG,32,&value)==-EIO);
            CHECK(p.services.physical_write(&p,I740_REG,32,0)==-EIO);
            CHECK(p.services.map(&p,XDDX_MAP_FRAMEBUFFER,I740_FB,I740_RAM,&mapped)==-EIO && !mapped);
            CHECK(p.services.port_in(&p,0x3c0)==255);p.services.port_out(&p,0x3c0,0);
            CHECK(reads==io_reads && writes==io_writes);resources[handle].generation=saved;
        }
        unsigned writes=io_writes;uint32_t value;
        CHECK(p.services.physical_write(&p,I740_REG+1,32,0)==-EIO);
        CHECK(p.services.physical_write(&p,I740_REG,7,0)==-EIO);
        CHECK(p.services.physical_read(&p,I740_REG+I740_REGISTER_BYTES,8,&value)==-EIO);
        p.services.port_out(&p,0x3bc,0);CHECK(writes==io_writes);
        CHECK(!i740_port_destroy(port));CHECK(!p.pool.base);
        void *rw=p.register_window,*fw=p.frame_window,*vw=p.font_window;
        CHECK(!i740_platform_release(&p,true) && revokes==3);
        CHECK(!i740_platform_acquire(&p,&pci,&fb,I740_RAM));
        CHECK(rw==p.register_window && fw==p.frame_window && vw==p.font_window);
        finished(&p);
    }
    for(int cut=0;cut<5;cut++) {
        setup();struct i740_platform p;i740_platform_init(&p);struct pci_func pci=gpu();struct fb_device fb=frame();
        claim_cut=cut;CHECK(i740_platform_acquire(&p,&pci,&fb,I740_RAM)<0);CHECK(!io_reads && !io_writes);finished(&p);
        setup();i740_platform_init(&p);pci=gpu();fb=frame();activate_cut=cut+1;
        CHECK(i740_platform_acquire(&p,&pci,&fb,I740_RAM)<0);CHECK(!io_reads && !io_writes);finished(&p);
    }
    for(int cut=0;cut<4;cut++) {
        setup();struct i740_platform p;i740_platform_init(&p);struct pci_func pci=gpu();struct fb_device fb=frame();
        map_cut=cut;CHECK(i740_platform_acquire(&p,&pci,&fb,I740_RAM)<0);CHECK(!io_reads && !io_writes);finished(&p);
    }
    for(unsigned fault=0;fault<6;fault++) {
        setup();struct i740_platform p;i740_platform_init(&p);struct pci_func pci=gpu();struct fb_device fb=frame();
        if(fault==0)pci.bar[1]=I740_FB;
        if(fault==1)pci.bar[1]=0x200000;
        if(fault==2)fb.generation++;
        if(fault==3)resources[0].end=I740_FB+I740_RAM+4096;
        if(fault==4)pci.device=0x7121;
        if(fault==5)alias_refused=true;
        CHECK(i740_platform_acquire(&p,&pci,&fb,I740_RAM)<0);CHECK(!io_reads && !io_writes);finished(&p);
    }
    setup();struct i740_platform p;i740_platform_init(&p);struct pci_func pci=gpu();struct fb_device fb=frame();
    CHECK(!i740_platform_acquire(&p,&pci,&fb,I740_RAM));release_cut=p.handle[I740_REGISTERS];
    CHECK(i740_platform_release(&p,true)<0 && p.handle[I740_REGISTERS]==release_cut && !p.acquired);
    CHECK(i740_platform_acquire(&p,&pci,&fb,I740_RAM)==-EBUSY);
    release_cut=-1;finished(&p);
    events();
    printf("i740 platform: %u checks, actual DDX, leases/cache/rollback/reacquire PASS\n",checks);
    return 0;
}
