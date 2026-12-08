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
/* ---- fx-i740 round 3: the 3D session on the production owner -------------
 * The DRM frontend (i740_3d_drm.c, private driver id 19) on owner.c and the real
 * shared transport (drm.c, render3d.c): QUERY/OPEN through the display lease,
 * the durable 3D marker, kernel batch pages and the AGP texture range from the
 * agpgart seam, a copied CONTROL stream through the real verifier and executor
 * into kernel batch buffers that the register model hands to the 3D chip model,
 * the fence, packed-row plane transfers, AGP texture uploads, PRESENT_PLANE,
 * refusal, a 2D operation ending the session, CLOSE and the owner's stop. */
#include "../../src/kernel/drivers/video/render3d.h"
#include "../../src/kernel/drivers/video/drm/drm.h"
#include "../../src/kernel/drivers/video/i740/i740_3d_drm.h"
#include "../../src/kernel/drivers/video/i740/i740_3d_exec.h"
#include "../../src/kernel/drivers/video/i740/gl3d.h"
#include "../../sdk/mesa-historical/i740/i740_wire.h"
#include "../../sdk/mesa-historical/i740/i740_hw.h"
#include "drm_transport_model.h"
#include "i740_3d_chip.h"
#include <ciuki/agp.h>
#include <ciuki/ledger.h>
#include <ciuki/system_settings.h>
int i740_3d_active(void);
struct task *g_current; /* task_current() (task.h): one task in the fixture */
static struct task fixture_task;
#define DMA_PHYS 0x00800000u
#define DMA_PAGES (I740_3D_BATCH_BYTES / 4096u + 1u)
#define AGP_BUS 0x40000000u
/* round 4: 64 MiB of RAM, a 64 MiB aperture and agpgart's agp_find_max for
 * 64 MiB (28 MiB): Intel's budget (52 MiB) within what agpgart can allocate. */
#define AGP_RAM_PAGES 16384u
#define AGP_ALLOWED (28u << 20)
#define AGP_BYTES AGP_ALLOWED
#define AGP_PIECE (1u << 20)
#define AGP_PIECES (AGP_BYTES / AGP_PIECE)
static uint8_t *dma_mem, *agp_mem;
static unsigned dma_allocs, dma_frees, pins, unpins, wbinvds, markers_set, markers_cleared, enters, leaves;
static bool dma_live, marker_present, in_section, agp_switch = true, hang_in_section;
static bool agp_live[AGP_PIECES], agp_bound[AGP_PIECES];
static uint32_t agp_offset[AGP_PIECES], agp_enabled_mode, agp_allocs;
static unsigned agp_count(void) { unsigned n = 0; for (unsigned i = 0; i < AGP_PIECES; ++i) n += agp_live[i]; return n; }
#define agp_allocated (agp_count() != 0)
static const struct accel_ops *owner_ops;
int fbdev_render3d_enter(uint32_t generation)
{
    CHECK(!in_section);
    if (generation != live_frame.generation) return -EBUSY;
    in_section = true; enters++;
    /* the real presenter section proves the engine idle through the 2D owner's sync */
    int e = owner_ops && owner_ops->sync ? owner_ops->sync(owner_ops->ctx) : 0;
    if (e) { in_section = false; return e; }
    if (hang_in_section) model.hang = true; /* the stall starts once the section is held */
    return 0;
}
void fbdev_render3d_leave(void) { CHECK(in_section); in_section = false; leaves++; }
/* fx-gpuedges E1: fbdev's prepare pin as fbdev.c fbdev_render3d_prepare_cancel takes it: outside any section, the
 * accelerator's sync and then its resident_release (the resident band retired) under the presenter. */
static unsigned prepares, prepareds;
static bool pinned;
static int prepare_error;
int fbdev_render3d_prepare(uint32_t generation)
{
    CHECK(!in_section && !pinned);
    if (prepare_error) return prepare_error;
    if (generation != live_frame.generation) return -EBUSY;
    int e = owner_ops && owner_ops->sync ? owner_ops->sync(owner_ops->ctx) : 0;
    if (!e && owner_ops && owner_ops->resident_release) e = owner_ops->resident_release(owner_ops->ctx);
    if (!e) { pinned = true; prepares++; }
    return e;
}
void fbdev_render3d_prepared(void) { CHECK(pinned && !in_section); pinned = false; prepareds++; }
int display_attempt_marker(struct vfs *v, const char *id, uint16_t vendor, uint16_t device, const char *legacy,
                           bool clear, bool *previous, const char *diagnostic)
{
    (void)v; (void)legacy; (void)diagnostic;
    CHECK(!strcmp(id, "i740-3d") && vendor == 0x8086 && device == 0x7800 && !in_section);
    if (clear) { marker_present = false; markers_cleared++; return 0; }
    *previous = marker_present;
    if (!marker_present) { marker_present = true; markers_set++; }
    return 0;
}
uint32_t pmm_alloc_contig(uint32_t pages)
{
    if (dma_live || pages != DMA_PAGES) return 0;
    dma_live = true; dma_allocs++; memset(dma_mem, 0xa5, DMA_PAGES * 4096u);
    return DMA_PHYS;
}
void pmm_free(uint32_t phys)
{
    CHECK(dma_live && phys >= DMA_PHYS && phys < DMA_PHYS + DMA_PAGES * 4096u && !(phys & 4095u));
    if (++dma_frees % DMA_PAGES == 0) dma_live = false;
}
int mm_pin(struct mm_pin *p) { CHECK(p->first_pfn == DMA_PHYS / 4096u && p->pages == DMA_PAGES); p->ticket = 1; pins++; return 0; }
int mm_unpin(struct mm_pin *p, uint32_t generation) { CHECK(p->ticket && generation == p->generation); p->ticket = 0; unpins++; return 0; }
void *i740_test_p2v(uint32_t phys)
{ CHECK(phys >= DMA_PHYS && phys < DMA_PHYS + DMA_PAGES * 4096u); return dma_mem + (phys - DMA_PHYS); }
void i740_test_wbinvd(void) { wbinvds++; }
bool system_agp_enabled(void) { return agp_switch; }
unsigned system_agp_setting(void) { return SYSTEM_AGP_AUTO; }   /* agp=auto: the i740's family default (on) */
/* fx-i740 round 5: display3d.cfg agp_rate (Intel's Force1XRate); `--owner-3d 1x` forces 1x. */
static unsigned agp_rate_setting = SYSTEM_AGP_RATE_AUTO;
static uint32_t agp_expected_mode = 0x07000202u;
unsigned system_agp_rate_setting(void) { return agp_rate_setting; }
uint32_t pmm_total_usable(void) { return AGP_RAM_PAGES; }
int ciuki_agp_bringup(const struct ciuki_agp_pci *r, struct ciuki_agp_status *s)
{ CHECK(r->vendor == 0x8086 && r->device == 0x7800); s->up = true; s->reason = "up"; return 0; }
int ciuki_agp_set_master(void) { return 0; }
int ciuki_agp_pci_master(const struct ciuki_agp_pci *r) { (void)r; return 0; }
int ciuki_agp_drm_acquire(void) { return 0; }
int ciuki_agp_drm_release(void) { return 0; }
int ciuki_agp_drm_info(struct ciuki_agp_info *o)
{
    /* 440BX status (RQ 32, SBA, 2x|1x) and the i740's (RQ 8, SBA, 2x|1x) */
    *o = (struct ciuki_agp_info){.mode = 0x1f000203u, .aperture_base = AGP_BUS, .aperture_bytes = 64u << 20,
        .memory_allowed = AGP_ALLOWED, .device_mode = 0x07000203u};
    return 0;
}
int ciuki_agp_drm_enable(uint32_t mode) { agp_enabled_mode = mode; CHECK(mode == agp_expected_mode); return 0; }
/* agpgart pieces: handle = slot + 1, pages bound at their place in the window */
static bool agp_slot(uint32_t handle) { return handle && handle <= AGP_PIECES && agp_live[handle - 1]; }
static bool agp_out_of_memory;   /* fx-i740 round 5: agpgart refuses every new allocation */
int ciuki_agp_drm_alloc(uint32_t bytes, uint32_t *handle)
{
    CHECK(bytes == AGP_PIECE);
    if (agp_out_of_memory) return -ENOMEM;
    for (unsigned i = 0; i < AGP_PIECES; ++i)
        if (!agp_live[i]) { agp_live[i] = true; agp_bound[i] = false; agp_allocs++; *handle = i + 1u; return 0; }
    return -ENOMEM;
}
int ciuki_agp_drm_bind(uint32_t handle, uint32_t offset, uint32_t *bus)
{
    CHECK(agp_slot(handle) && !agp_bound[handle - 1] && !(offset % AGP_PIECE) && offset + AGP_PIECE <= AGP_BYTES);
    for (unsigned i = 0; i < AGP_PIECES; ++i) if (agp_live[i] && agp_bound[i] && agp_offset[i] == offset) return -EBUSY;
    agp_bound[handle - 1] = true; agp_offset[handle - 1] = offset; *bus = AGP_BUS + offset;
    return 0;
}
int ciuki_agp_drm_free(uint32_t handle) { CHECK(agp_slot(handle)); agp_live[handle - 1] = agp_bound[handle - 1] = false; return 0; }
int ciuki_agp_ready(uint32_t handle) { return agp_slot(handle) && agp_bound[handle - 1] ? 0 : -EIO; }
int ciuki_agp_write(uint32_t handle, uint32_t offset, const void *data, uint32_t bytes)
{
    CHECK(agp_slot(handle) && agp_bound[handle - 1] && offset + bytes <= AGP_PIECE);
    memcpy(agp_mem + agp_offset[handle - 1] + offset, data, bytes); wbinvds++; return 0;
}
int ciuki_agp_read(uint32_t handle, uint32_t offset, void *data, uint32_t bytes)
{
    CHECK(agp_slot(handle) && agp_bound[handle - 1] && offset + bytes <= AGP_PIECE);
    memcpy(data, agp_mem + agp_offset[handle - 1] + offset, bytes); return 0;
}
int render3d_scalar_slice(const struct render3d_request *q, struct render3d_resource *const r[R3D_REFS],
                          struct render3d_job *j, const struct render3d_host *h)
{ (void)q; (void)r; (void)j; (void)h; return -EOPNOTSUPP; }
/* The chip's batch engine: the chain the kick names, every length and tail checked;
 * the instructions run on the 3D chip model; the fence store lands in system memory. */
static unsigned batch_runs, batch_buffers, batch_errors;
static uint32_t batch_words[I740_3D_MAX_DWORDS + 64];
static void batch_engine(void *ctx, uint32_t head, uint32_t bus)
{
    (void)ctx;
    uint32_t q = (head & 0xffffu) + 1u;
    unsigned n = 0;
    batch_runs++;
    for (unsigned hop = 0; hop <= I740_3D_BUFFERS; ++hop) {
        if (bus < DMA_PHYS || (bus & 7u) || bus - DMA_PHYS + q * 8u > I740_3D_BATCH_BYTES) { batch_errors++; return; }
        const uint32_t *b = (const uint32_t *)(dma_mem + (bus - DMA_PHYS));
        unsigned len = q * 2u, at = 0;
        uint32_t next = 0;
        batch_buffers++;
        while (at < len) {
            unsigned k = i740_3d_insn_dwords(b + at, len - at);
            if (!k) { batch_errors++; return; }
            if (b[at] >> 16 == I740_3D_BATCH >> 16) {
                if (at + 2u != len || (at & 1u)) { batch_errors++; return; }
                q = (b[at] & 0xffffu) + 1u; next = b[at + 1];
            } else if (b[at] == I740_3D_STORE) {
                if (i740_chip3d_run(batch_words, n)) batch_errors++;
                n = 0;
                uint32_t to = b[at + 1];
                if (to < DMA_PHYS || to + 4u > DMA_PHYS + DMA_PAGES * 4096u) { batch_errors++; return; }
                memcpy(dma_mem + (to - DMA_PHYS), &b[at + 2], 4);
            } else if (b[at] != I740_3D_NOP) {
                for (unsigned i = 0; i < k; ++i) batch_words[n++] = b[at + i];
            }
            at += k;
        }
        if (!next) break;
        bus = next;
    }
    if (n) batch_errors++; /* every chain ends with the kernel's fence */
}
static struct render3d_service svc;
static void *host_alloc(void *c, size_t n) { (void)c; return calloc(1, n); }
static void host_free(void *c, void *p) { (void)c; free(p); }
static uint64_t host_now(void *c) { (void)c; return model.time; }
static const struct render3d_host drm_host = {.alloc = host_alloc, .free = host_free, .now_us = host_now};
static struct ciuki_w32_render3d_args drm_args(unsigned kind, uint32_t token, uint32_t context, uint32_t bytes)
{
    return (struct ciuki_w32_render3d_args){.action = CIUKI_R3D_DRM, .kind = kind, .token = token,
        .generation = live_frame.generation, .context = context, .width = 640, .height = 480, .bytes = bytes};
}
static int drm_call(struct ciuki_w32_render3d_args *a, void *data, bool lease)
{ return drm_model_dispatch(&svc, 50, a, data, &live_frame, lease); }
static uint16_t vram16(uint32_t at) { uint16_t v; memcpy(&v, model.frame + at, 2); return v; }

static unsigned scene(uint32_t *w, const struct ciuki_drm_info *i, int textured)
{
    struct i740_emit e;
    i740_emit_init(&e, w, 1024);
    i740_emit_flush(&e);
    i740_emit_colour(&e, i->back, i->color_pitch, i->height);
    i740_emit_depth(&e, i->depth, i->depth_pitch);
    i740_emit_fill(&e, i->color_pitch, i->back, 0x0010, i->width, i->height);
    i740_emit_fill(&e, i->depth_pitch, i->depth, 0xffff, i->width, i->height);
    i740_emit_reg(&e, I740_R_ZTEST, 1); i740_emit_reg(&e, I740_R_ZMODE, 3);
    uint32_t *v = i740_emit_prim(&e, I740_KIND_TRIANGLES, 1);
    i740_vertex(v, 20, 20, 0.5f, 1, 0xffff0000u, 0xff000000u, 0, 0);
    i740_vertex(v + 8, 200, 20, 0.5f, 1, 0xffff0000u, 0xff000000u, 0, 0);
    i740_vertex(v + 16, 20, 200, 0.5f, 1, 0xffff0000u, 0xff000000u, 0, 0);
    if (textured) {
        const uint32_t bus[1] = {i->agp_texture};
        i740_emit_texture(&e, 1, I740_TF_RGB565, I740_TL_WIDE, 3, 3, bus);
        i740_emit_reg(&e, I740_R_TEXTURE, 1); i740_emit_reg(&e, I740_R_TEXBLEND, 0);
        v = i740_emit_prim(&e, I740_KIND_TRIANGLES, 1);
        i740_vertex(v, 300, 300, 0.25f, 1, 0xffffffffu, 0xff000000u, 0, 0);
        i740_vertex(v + 8, 364, 300, 0.25f, 1, 0xffffffffu, 0xff000000u, 1, 0);
        i740_vertex(v + 16, 300, 364, 0.25f, 1, 0xffffffffu, 0xff000000u, 0, 1);
        i740_emit_reg(&e, I740_R_TEXTURE, 0);
    }
    i740_emit_flush(&e);
    return e.overflow ? 0 : e.n;
}

static int owner_3d(void)
{
    setup(); live_frame = frame(); live_gpu = gpu(); g_boot.display.vram_bytes = I740_RAM;
    model.width = 640; model.height = 480; model.pitch = 1280;
    model.cr[1] = 79; model.cr[0x12] = 0xdf; model.cr[0x31] = 1; model.cr[0x13] = 160; model.xr[0x81] = 5; model.xr[0x20] = 0x10;
    resources[0].end = I740_FB + live_frame.size;
    memset(&volume_vfs, 0, sizeof(volume_vfs)); memset(&volume, 0, sizeof(volume));
    volume.mounted = true; volume_vfs.volumes[2] = &volume;
    dma_mem = calloc(1, DMA_PAGES * 4096u); agp_mem = calloc(1, AGP_BYTES);
    g_current = &fixture_task;
    model.batch = batch_engine;
    const struct display_driver *d = display_driver_bind(&live_frame); CHECK(d == &i740_driver);
    CHECK(d->render3d && d->render3d->status == R3D_UNQUALIFIED && d->render3d->backend);
    CHECK(d->eligible(&live_frame) && !d->attempt_begin(&volume_vfs));
    owner_ops = d->start(&live_frame, &volume_vfs); CHECK(owner_ops && !d->attempt_end(&volume_vfs));
    /* the wire numbers of the kernel, the client and opengl32 agree */
    CHECK(I740_DRM_DRIVER_ID == CM_I740_DRIVER_ID && I740_DRM_CHIPSET == CM_I740_CHIPSET &&
          I740_DRM_CMD_SUBMIT == CM_I740_CMD_SUBMIT && I740_DRM_CMD_IDLE == CM_I740_CMD_IDLE &&
          I740_3D_MAX_DWORDS == CM_I740_MAX_DWORDS);
    const struct render3d_backend *b = d->render3d->backend();
    CHECK(b->drm && b->drm->id == 19);
    CHECK(!b->attach(&svc, &drm_host, live_frame.generation) && b->qualified(svc.device, live_frame.generation));
    /* QUERY: the layout only (planes above the DDX's offscreen end, the AGP range planned) */
    struct ciuki_drm_info info = {0};
    struct ciuki_w32_render3d_args a = drm_args(CIUKI_DRM_QUERY, 0, 0, sizeof(info)); a.generation = 0;
    CHECK(!drm_call(&a, &info, false));
    CHECK(info.driver == 19 && info.chipset == 0x7800 && info.width == 640 && info.height == 480 && info.front == 0 &&
          info.color_pitch == 1280 && info.back >= 640u * 480u * 2u && !(info.back & 4095u) &&
          info.depth >= info.back + 1280u * 480u && info.depth + 1280u * 480u <= I740_RAM &&
          info.aperture_pitch == 640u * 4u && info.agp_texture_bytes == AGP_BYTES && !info.texture_bytes);
    CHECK(!marker_present && !dma_live && !agp_allocated && !i740_3d_active());
    /* OPEN: marker, batch pages, AGP range, owner session */
    a = drm_args(CIUKI_DRM_OPEN, CIUKI_DRM_DESKTOP_TOKEN, 0, sizeof(info));
    CHECK(drm_call(&a, &info, true) == -EOPNOTSUPP && !marker_present);
    a = drm_args(CIUKI_DRM_OPEN, 0x77, 0, sizeof(info)); a.width = 320;
    CHECK(drm_call(&a, &info, true) == -EOPNOTSUPP && !marker_present);
    a = drm_args(CIUKI_DRM_OPEN, 0x77, 0, sizeof(info));
    CHECK(!drm_call(&a, &info, true) && a.context);
    CHECK(i740_3d_active() && marker_present && markers_set == 1 && dma_live && dma_allocs == 1 && pins == 1 &&
          !agp_allocated && info.agp_texture == AGP_BUS && info.agp_texture_bytes == AGP_BYTES &&
          agp_enabled_mode == agp_expected_mode);                              /* reserved, nothing committed */
    CHECK(enters == leaves && !in_section);
    uint32_t handle = a.context;
    struct i740_3d_binding bind = {.owner = 1, .generation = 1, .width = 640, .height = 480, .pitch = 1280,
        .front = info.front, .back = info.back, .depth = info.depth, .local_bytes = I740_RAM,
        .texture_bus = info.agp_texture, .texture_bytes = info.agp_texture_bytes};
    i740_chip3d_bind(&bind, model.frame, agp_mem);
    /* the texture reaches the AGP range through the kernel (CIUKI_DRM_AGP_TEXTURE) */
    uint16_t img[64]; uint8_t strip[2048] = {0};
    for (unsigned y = 0; y < 8; ++y) for (unsigned x = 0; x < 8; ++x) img[y * 8 + x] = ((x ^ y) & 1) ? 0xf800 : 0x07e0;
    i740_tex_store(I740_TF_RGB565, 8, 8, img, strip);
    struct ciuki_w32_render3d_args up = drm_args(CIUKI_DRM_UPLOAD, 0x77, handle, sizeof(strip));
    up.format = CIUKI_DRM_AGP_TEXTURE; up.resource = 0;
    { int ue = drm_call(&up, strip, true); if (ue) fprintf(stderr, "agp upload %d\n", ue); CHECK(!ue && !memcmp(agp_mem, strip, sizeof(strip))); }
    CHECK(agp_count() == 1 && agp_allocs == 1);                                /* the first write commits one piece */
    {   /* an upload across a piece boundary commits the next piece at its place; reads of
         * a piece never written are zeros and commit nothing; the end of the range holds */
        uint8_t span[4096], back[4096];
        for (unsigned i = 0; i < sizeof span; ++i) span[i] = (uint8_t)(i * 13u + 1u);
        up = drm_args(CIUKI_DRM_UPLOAD, 0x77, handle, sizeof span); up.format = CIUKI_DRM_AGP_TEXTURE;
        up.resource = AGP_PIECE - 2048u;
        CHECK(!drm_call(&up, span, true) && agp_count() == 2 && !memcmp(agp_mem + AGP_PIECE - 2048u, span, sizeof span));
        struct ciuki_w32_render3d_args rd = drm_args(CIUKI_DRM_READ, 0x77, handle, sizeof back);
        rd.format = CIUKI_DRM_AGP_TEXTURE; rd.resource = AGP_PIECE - 2048u;
        CHECK(!drm_call(&rd, back, true) && !memcmp(back, span, sizeof back));
        memset(back, 0x5a, sizeof back); rd.resource = 5u * AGP_PIECE;
        CHECK(!drm_call(&rd, back, true) && agp_count() == 2 && !back[0] && !back[sizeof back - 1]);
        up.resource = AGP_BYTES - sizeof span;
        CHECK(!drm_call(&up, span, true) && agp_count() == 3 && !memcmp(agp_mem + AGP_BYTES - sizeof span, span, sizeof span));
        up.resource = AGP_BYTES - 2048u;
        CHECK(drm_call(&up, span, true) == -EINVAL && agp_count() == 3);    /* past the range */
        /* fx-i740 round 5: agpgart out of memory. A write into a piece not yet
         * committed comes back -ENOMEM with nothing committed (the client's
         * texture manager then evicts into written pages, i740_context.c
         * make_resident); writes into committed pieces still succeed. */
        agp_out_of_memory = true;
        up.resource = 7u * AGP_PIECE;
        CHECK(drm_call(&up, span, true) == -ENOMEM && agp_count() == 3);
        up.resource = AGP_PIECE - 2048u;
        CHECK(!drm_call(&up, span, true) && agp_count() == 3);
        agp_out_of_memory = false;
    }
    /* CONTROL SUBMIT: copied, verified, laid out in batch buffers, kicked, fenced, idle-proved */
    uint32_t words[1024];
    unsigned n = scene(words, &info, 1);
    CHECK(n > 0);
    unsigned before = model.batches;
    struct ciuki_w32_render3d_args c = drm_args(CIUKI_DRM_CONTROL, 0x77, handle, n * 4u);
    c.resource = I740_DRM_CMD_SUBMIT;
    CHECK(!drm_call(&c, words, true));
    CHECK(model.batches == before + 2 && batch_runs == 2 && !batch_errors && !i740_chip3d_violations()); /* prologue, stream */
    uint32_t fence; memcpy(&fence, dma_mem + I740_3D_BATCH_BYTES, 4); CHECK(fence == 2);
    CHECK(wbinvds >= 4);
    CHECK(vram16(info.back + 50u * 1280u + 50u * 2u) == 0xf800);                /* the red triangle */
    CHECK(vram16(info.back + 400u * 1280u + 600u * 2u) == 0x0010);              /* the clear */
    CHECK(vram16(info.back + 301u * 1280u + 301u * 2u) == 0x07e0 &&            /* texel (0,0) green */
          vram16(info.back + 301u * 1280u + 309u * 2u) == 0xf800);             /* texel (1,0) red */
    CHECK(vram16(info.depth + 50u * 1280u + 50u * 2u) == 0x8000 || vram16(info.depth + 50u * 1280u + 50u * 2u) == 0x7fff);
    /* a forged depth record is refused whole: nothing reaches the chip */
    unsigned runs = batch_runs;
    words[5] ^= 0x1000u;
    CHECK(drm_call(&c, words, true) == -EINVAL && batch_runs == runs);
    words[5] ^= 0x1000u;
    /* IDLE, plane transfers (packed rows onto the pitch), PRESENT_PLANE */
    c = drm_args(CIUKI_DRM_CONTROL, 0x77, handle, 0); c.resource = I740_DRM_CMD_IDLE;
    CHECK(!drm_call(&c, NULL, true));
    uint8_t row[1280 + 64];
    for (unsigned i = 0; i < sizeof row; ++i) row[i] = (uint8_t)(i * 7u + 3u);
    struct ciuki_w32_render3d_args t = drm_args(CIUKI_DRM_UPLOAD, 0x77, handle, sizeof row);
    t.format = CIUKI_DRM_BACK; t.resource = 10u * 1280u;   /* packed row 10 (640*2 bytes) and 64 bytes of row 11 */
    CHECK(!drm_call(&t, row, true));
    CHECK(!memcmp(model.frame + info.back + 10u * 1280u, row, 1280) &&
          !memcmp(model.frame + info.back + 11u * 1280u, row + 1280, 64));
    uint8_t back_row[1280];
    t = drm_args(CIUKI_DRM_READ, 0x77, handle, sizeof back_row); t.format = CIUKI_DRM_BACK; t.resource = 10u * 1280u;
    CHECK(!drm_call(&t, back_row, true) && !memcmp(back_row, row, 1280));
    t = drm_args(CIUKI_DRM_READ, 0x77, handle, 64); t.format = CIUKI_DRM_BACK; t.resource = 640u * 480u * 2u - 32u;
    CHECK(drm_call(&t, back_row, true) == -EINVAL);                             /* past the plane */
    struct ciuki_w32_render3d_args pp = drm_args(CIUKI_DRM_PRESENT_PLANE, 0x77, handle, 0); pp.resource = CIUKI_DRM_BACK;
    CHECK(!drm_call(&pp, NULL, true) && !memcmp(model.frame + info.front, model.frame + info.back, 1280u * 480u));
    struct ciuki_w32_render3d_args pr = drm_args(CIUKI_DRM_PRESENT, 0x77, handle, 0);
    CHECK(!drm_call(&pr, NULL, true));
    /* a 2D operation ends the session (idle proof, hand-back, memory returned) */
    CHECK(!owner_ops->fill_rect(owner_ops->ctx, &(struct fb_rect){0, 0, 4, 4}, 0x1234));
    CHECK(!i740_3d_active() && !dma_live && unpins == 1 && !agp_allocated && model_pixel(&model, 1, 1) == 0x1234);
    c = drm_args(CIUKI_DRM_CONTROL, 0x77, handle, n * 4u); c.resource = I740_DRM_CMD_SUBMIT;
    CHECK(drm_call(&c, words, true) == -ESTALE);
    struct ciuki_w32_render3d_args cl = drm_args(CIUKI_DRM_CLOSE, 0x77, handle, 0);
    { int ce = drm_call(&cl, NULL, true); if (ce) fprintf(stderr, "close %d\n", ce); CHECK(!ce && !marker_present && markers_cleared == 1); }
    /* a second session, then the owner's stop closes the client and keeps the marker owed */
    a = drm_args(CIUKI_DRM_OPEN, 0x77, 0, sizeof(info));
    CHECK(!drm_call(&a, &info, true) && i740_3d_active() && marker_present);
    CHECK(!owner_ops->stop(owner_ops->ctx) && !i740_3d_active() && !dma_live && !agp_allocated);
    CHECK(marker_present);                                                      /* no file I/O under the presenter */
    CHECK(d->attempt_retire && !d->attempt_retire(&volume_vfs) && !marker_present);
    /* a stream whose fence never arrives (the chip hangs) quarantines the owner and
     * ends the device for this boot; the marker stays for the next boot */
    resources[0].generation++; live_frame.generation++;
    CHECK(d->eligible(&live_frame) && !d->attempt_begin(&volume_vfs));
    owner_ops = d->start(&live_frame, &volume_vfs); CHECK(owner_ops && !d->attempt_end(&volume_vfs));
    memset(&svc, 0, sizeof(svc));
    CHECK(!b->attach(&svc, &drm_host, live_frame.generation));
    a = drm_args(CIUKI_DRM_OPEN, 0x78, 0, sizeof(info));
    CHECK(!drm_call(&a, &info, true) && i740_3d_active());
    n = scene(words, &info, 0);
    c = drm_args(CIUKI_DRM_CONTROL, 0x78, a.context, n * 4u); c.resource = I740_DRM_CMD_SUBMIT;
    hang_in_section = true;
    int hung = drm_call(&c, words, true);
    hang_in_section = false;
    if (hung != -EIO || !svc.quarantined) fprintf(stderr, "hung %d quarantined %d marker %d\n", hung, (int)svc.quarantined, (int)marker_present);
    CHECK(hung == -EIO && svc.quarantined && marker_present);
    model.hang = false;
    CHECK(drm_call(&c, words, true) == -EACCES);                               /* the service refuses everything now */
    struct ciuki_w32_render3d_args cl2 = drm_args(CIUKI_DRM_CLOSE, 0x78, a.context, 0);
    (void)drm_call(&cl2, NULL, true);
    (void)owner_ops->stop(owner_ops->ctx);
    CHECK(marker_present);                                                      /* the next boot does not retry */
    model_fini(&model);
    free(dma_mem); free(agp_mem);
    printf("i740 3D owner: DRM id 19 query/open/submit/fence/transfers/present/refusal/2D yield/stop, %u batches, %u buffers, agp %s PASS\n",
           batch_runs, batch_buffers, agp_enabled_mode & 2u ? "2x" : "1x");
    return 0;
}
/* fx-gpuedges E1/E6 on the production owner and port: the desktop's resident band is the framebuffer manager's
 * largest area, up to the top of VRAM. Before, the 3D planes were planned past it, so QUERY and OPEN answered
 * -ENOSPC while the desktop held it. Now QUERY plans without the band, OPEN retires it through the presenter's
 * prepare step and places the planes, no band is allocated while the session holds them, and the same band is
 * planned again after CLOSE. A band still held refuses the OPEN (never overlapped). */
static int band_copy(void *c, void *k, const void *u, unsigned n) { (void)c; (void)k; (void)u; (void)n; return -EFAULT; }
static int owner_3d_band(void)
{
    setup(); live_frame = frame(); live_gpu = gpu(); g_boot.display.vram_bytes = I740_RAM;
    model.width = 640; model.height = 480; model.pitch = 1280;
    model.cr[1] = 79; model.cr[0x12] = 0xdf; model.cr[0x31] = 1; model.cr[0x13] = 160; model.xr[0x81] = 5; model.xr[0x20] = 0x10;
    resources[0].end = I740_FB + live_frame.size;
    memset(&volume_vfs, 0, sizeof(volume_vfs)); memset(&volume, 0, sizeof(volume));
    volume.mounted = true; volume_vfs.volumes[2] = &volume;
    dma_mem = calloc(1, DMA_PAGES * 4096u); agp_mem = calloc(1, AGP_BYTES);
    g_current = &fixture_task;
    model.batch = batch_engine;
    const struct display_driver *d = display_driver_bind(&live_frame); CHECK(d == &i740_driver);
    CHECK(d->eligible(&live_frame) && !d->attempt_begin(&volume_vfs));
    owner_ops = d->start(&live_frame, &volume_vfs); CHECK(owner_ops && !d->attempt_end(&volume_vfs));
    const struct render3d_backend *b = d->render3d->backend();
    CHECK(!b->attach(&svc, &drm_host, live_frame.generation));
    uint32_t first = 0, end = owner_ops->offscreen(owner_ops->ctx, &first);
    const uint32_t band_first = first, band_end = end;
    CHECK(end > first + 480u && first >= 480u && (uint64_t)end * 1280u + 4096u >= I740_RAM);   /* to the top */
    struct ciuki_drm_info info = {0};
    struct ciuki_w32_render3d_args a = drm_args(CIUKI_DRM_QUERY, 0, 0, sizeof(info)); a.generation = 0;
    CHECK(!drm_call(&a, &info, false));
    CHECK(info.back >= 640u * 480u * 2u && info.back < (uint64_t)band_end * 1280u && info.depth + 1280u * 480u <= I740_RAM);
    prepare_error = -EBUSY;   /* a refused pin refuses OPEN: the band stays, nothing is placed */
    a = drm_args(CIUKI_DRM_OPEN, 0x77, 0, sizeof(info));
    CHECK(drm_call(&a, &info, true) == -EBUSY && !i740_3d_active() && !marker_present && !prepares);
    prepare_error = 0;
    a = drm_args(CIUKI_DRM_OPEN, 0x77, 0, sizeof(info));
    { int oe = drm_call(&a, &info, true); if (oe) fprintf(stderr, "band open %d\n", oe); CHECK(!oe); }
    CHECK(i740_3d_active() && prepares == 1 && prepareds == 1 && !pinned && enters == leaves);
    CHECK(info.back < (uint64_t)band_end * 1280u);   /* the planes lie where the retired band was */
    CHECK(!owner_ops->offscreen(owner_ops->ctx, &first));   /* no band while the session holds the planes */
    struct ciuki_w32_render3d_args cl = drm_args(CIUKI_DRM_CLOSE, 0x77, a.context, 0);
    CHECK(!drm_call(&cl, NULL, true) && !i740_3d_active());
    end = owner_ops->offscreen(owner_ops->ctx, &first);
    CHECK(first == band_first && end == band_end);   /* the same band again after CLOSE */
    {   /* a held band is never overlapped: the owner's OPEN refuses before it plans */
        struct i740_3d_lease lease;
        CHECK(!i740_3d_attempt_begin(&volume_vfs));
        CHECK(!fbdev_render3d_enter(live_frame.generation));
        CHECK(i740_3d_open(9, &(struct i740_3d_client){.copy_from = band_copy}, 0, 0, &lease) == -EBUSY &&
              !i740_3d_active());
        fbdev_render3d_leave();
        CHECK(!i740_3d_attempt_end(&volume_vfs) && !marker_present);
    }
    CHECK(!owner_ops->stop(owner_ops->ctx) && !i740_3d_active());
    CHECK(!d->attempt_retire || !d->attempt_retire(&volume_vfs));
    model_fini(&model);
    free(dma_mem); free(agp_mem);
    puts("fx-gpuedges E1 i740: QUERY and OPEN plan without the desktop's resident band (before: -ENOSPC past it), OPEN "
         "retires it under the presenter's prepare pin, no band while the session holds the planes, the same band after "
         "CLOSE, a refused pin refuses OPEN PASS");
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
    if(argc==2 && !strcmp(argv[1],"--owner-3d"))return owner_3d();
    if(argc==2 && !strcmp(argv[1],"--owner-3d-band"))return owner_3d_band();   /* fx-gpuedges E1 */
    if(argc==3 && !strcmp(argv[1],"--owner-3d") && !strcmp(argv[2],"1x")) {   /* agp_rate=1x */
        agp_rate_setting = SYSTEM_AGP_RATE_1X; agp_expected_mode = 0x07000201u; return owner_3d();
    }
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
