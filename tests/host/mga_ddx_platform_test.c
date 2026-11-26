/* Real platform provider + whole DDX, fake leases and hardware. MIT. */
#define CIUKI_MGA_DDX_PLATFORM_TEST
#include "mga_ddx_test.c"
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
static uint32_t mock_irq_save(void){return 0x200;}
static void mock_irq_restore(uint32_t f){assert(f==0x200);}
static uint32_t config_offset;
static void mock_outl(uint16_t p,uint32_t v){if(p==0xcf8)config_offset=v&255;else {assert(p==0xcfc);chip.config[config_offset/4]=v;}}
static uint32_t mock_inl(uint16_t p){assert(p==0xcfc);return chip.config[config_offset/4];}
static uint8_t mock_inb(uint16_t p){return vin(&chip,p);}
static void mock_outb(uint16_t p,uint8_t v){vout(&chip,p,v);}
static uint8_t bios[0x20000];
#undef irq_save
#define irq_save mock_irq_save
#define irq_restore mock_irq_restore
#define outl mock_outl
#define inl mock_inl
#define outb mock_outb
#define inb mock_inb
#undef P2V
#define P2V(p) ((void)(p),bios)
#include "../../src/kernel/drivers/video/matrox/ddx.c"
static struct resource resources[64];
static unsigned claim_count,fail_claim,revokes;
static int fail_release=-1;
const struct resource *registry_get(unsigned n){assert(n<64);return &resources[n];}
int registry_claim(enum res_type type,uint32_t start,uint32_t end,const char *name,bool share)
{
    assert(!share && end>start && !strcmp(name,"matrox-ddx"));
    unsigned n=++claim_count;if(n==fail_claim)return -EBUSY;assert(n<64);
    resources[n]=(struct resource){.type=type,.start=start,.end=end,.owner=name,.generation=9,.state=RS_CLAIMED};return (int)n;
}
int registry_activate(int h,gen_t g){assert(resources[h].generation==g && resources[h].state==RS_CLAIMED);resources[h].state=RS_ACTIVE;return 0;}
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof){assert(resources[h].state==RS_ACTIVE && proof(h,g));resources[h].state=RS_QUIESCING;return 0;}
int registry_release(int h,gen_t g){assert(resources[h].generation==g);if(h==fail_release)return -EIO;resources[h].state=RS_RELEASED;return 0;}
void *vmm_reserve_mmio(uint32_t n){if(n==0x10000)return chip.vga;if(n==0x4000)return chip.mmio;if(n==4096)return chip.fb+RAM-4096;assert(n==DOS_VBE_LEGACY_BYTES);return chip.fb;}
void *vmm_replace_mmio(void *p,uint32_t cap,uint32_t phys,uint32_t n){(void)phys;assert(n==cap && (p==chip.vga || p==chip.mmio || p==chip.fb+RAM-4096));return p;}
void *vmm_replace_framebuffer(void *p,uint32_t cap,uint32_t phys,uint32_t n){assert(p==chip.fb && cap==DOS_VBE_LEGACY_BYTES && n==cap && phys==0xe0000000);return p;}
bool vmm_cache_alias_ok(uint32_t p,uint32_t n,uint32_t flags){(void)flags;return p==0xe0000000 && n==DOS_VBE_LEGACY_BYTES;}
void vmm_revoke_mmio(void *p,uint32_t n){assert(p && n);revokes++;}
/* fx-kmod K2 (KM10.5): MATROX.CKM's exit returns the glue's windows (matrox_ddx_module_release). */
static unsigned window_releases;
void vmm_release_mmio(void *p,uint32_t n){assert(p && n);window_releases++;}
int udelay(uint32_t us){chip.time+=us;return 0;}
void kpreempt_point(void){}
static uint32_t io_read(void *ctx,unsigned r){return readreg(ctx,r,32);}
static uint8_t io_read8(void *ctx,unsigned r){return (uint8_t)readreg(ctx,r,8);}
static void io_write(void *ctx,unsigned r,uint32_t v){writereg(ctx,r,32,v);}
static void io_write8(void *ctx,unsigned r,uint8_t v){writereg(ctx,r,8,v);}
static void drain(void *ctx){assert(ctx==&chip);}
struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks;
bool g_cpu_tsc;
uint64_t g_tsc_per_ms;
static const struct pci_func *mode_gpu;
unsigned pci_count(void){return 1;}
const struct pci_func *pci_get(unsigned n){return n?0:mode_gpu;}
bool matrox_ddx_allowed(void){return true;}
void framebuffer_write_drain(void){}
void klog(const char *format,...){(void)format;}
int display_fullscreen_checkpoint(const char *step,int result){(void)step;return result;}
int main(void)
{
    chip.fb=calloc(1,RAM);assert(chip.fb);chip.bpp=32;chip.fifo_depth=64;chip.misc=1;
    bios[0]=0x55;bios[1]=0xaa;bios[2]=128;bios[0x18]=0x20;memcpy(bios+0x20,"PCIR",4);bios[0x24]=0x2b;bios[0x25]=0x10;bios[0x26]=0x21;bios[0x27]=5;bios[0x2f]=3;
    struct pci_func gpu={.vendor=0x102b,.device=0x521,.revision=3,.command=3,.bar={0xe0000000,0xf0000000}};
    struct fb_device fb={.present=true,.mapped=chip.fb,.phys=0xe0000000,.width=640,.height=480,.bpp=32,
        .pitch=2560,.size=640*480*4,.blue_size=8,.green_size=8,.red_size=8,.green_pos=8,.red_pos=16};
    struct matrox_io io={&chip,io_read,io_write,io_read8,io_write8,now,drain};
    struct matrox_engine engine={0};
    assert(!matrox_ddx_start(&engine,&fb,&io,chip.mmio,chip.fb+RAM-4096,RAM-4096,&gpu,RAM));
    assert(engine.active && engine.cpu_safe && engine.ddx_restore && engine.ops.capabilities(&engine)==3);
    struct fb_rect r={3,4,5,6};assert(!engine.ops.fill_rect(&engine,&r,0xabcdef));
    uint32_t pixel;memcpy(&pixel,chip.fb+(4*640+3)*4,4);assert(pixel==0xabcdef);
    unsigned writes=chip.writes;r.x=-1;assert(engine.ops.fill_rect(&engine,&r,1)==-EOPNOTSUPP && chip.writes==writes);
    struct accel_cursor image={.foreground_rgb=0x112233,.background_rgb=0xaabbcc,.exact_rgb=true};image.mask[0]=image.image[0]=0x80000000;
    assert(!engine.ops.cursor_set(&engine,&image));assert(chip.dac[0xc]==0x11 && chip.dac[8]==0xaa);
    assert(!engine.ops.cursor_move(&engine,-1,-2));assert(!engine.ops.cursor_show(&engine,true));
    assert(!engine.ops.dpms(&engine,3));assert(!engine.ops.dpms(&engine,0));
    /* fx-xddxinteg round 3: a Mesa client's retained primary DMA under its
     * parked claim (mesa-drm-port.md L.8.1, L.12.2). fbdev passes only the
     * hardware cursor through such a claim (fx-hlcursor, fx-gldemo2), and
     * upstream's cursor callbacks run without CHECK_DMA_QUIESCENT or the XAA
     * Sync (mga_dacG.c 1945-1998: STATUS's retrace bit, the DAC, the cursor's
     * own VRAM). So: no wait for the DMA, the engine's state untouched (DMA
     * still pending, not CPU-safe), no quarantine, no drawing register written. */
    engine.dma_pending=true;engine.cpu_safe=false;chip.dma_running=true;
    uint8_t drawing[0x400];memcpy(drawing,chip.mmio+0x1c00,sizeof(drawing));
    uint8_t setup[0x400];memcpy(setup,chip.mmio+0x2c00,sizeof(setup));
    image.mask[1]=image.image[1]=0x40000000;
    assert(!engine.ops.cursor_set(&engine,&image));
    assert(!engine.ops.cursor_move(&engine,100,200));
    assert(!engine.ops.cursor_show(&engine,true));
    assert(!engine.ops.cursor_off(&engine));assert(!engine.ops.cursor_show(&engine,true));
    assert(engine.dma_pending && !engine.cpu_safe && engine.active && !engine.quarantined && !engine.failures);
    assert(!memcmp(drawing,chip.mmio+0x1c00,sizeof(drawing)) && !memcmp(setup,chip.mmio+0x2c00,sizeof(setup)));
    assert(reg32(&chip,0x3c0c)==(164u|(8u<<16)|(1u<<24)));   /* CURPOS x+64, y+64 (MGA1064_CUR_XLOW..YHI) */
    assert(engine.ddx_restore(&engine)==-EIO);   /* no DDX return before the DMA's idle proof */
    chip.dma_running=false;assert(!engine.ops.sync(&engine));
    assert(!engine.dma_pending && engine.cpu_safe);
    uint32_t bad=128;memcpy(chip.mmio+M_PITCH,&bad,4);assert(!engine.ddx_restore(&engine));assert(reg32(&chip,M_PITCH)==640);
    assert(!matrox_ddx_stop(&engine));assert(revokes==1 && !engine.ddx_restore && !port);
    for(unsigned i=1;i<4;i++)assert(resources[i].state==RS_RELEASED);
    claim_count=0;fail_claim=2;memset(&engine,0,sizeof(engine));
    assert(matrox_ddx_start(&engine,&fb,&io,chip.mmio,chip.fb+RAM-4096,RAM-4096,&gpu,RAM)==-EBUSY);
    assert(!port && !engine.ddx_restore && resources[1].state==RS_RELEASED);
    fail_claim=0;claim_count=0;mode_gpu=&gpu;gpu.class_code=3;g_boot.display.vram_bytes=RAM;
    resources[0]=(struct resource){.type=RES_MMIO,.start=fb.phys,.end=fb.phys+fb.size,.generation=7,.state=RS_ACTIVE};
    fb.handle=0;fb.generation=7;mode_io=io;
    assert(matrox_ddx_modes.supported(&fb,0x111));assert(!matrox_ddx_modes.supported(&fb,0x120));
    assert(!matrox_ddx_modes.prepare(&fb,0x111));assert(matrox_ddx_modes.begin(0x111)==-EIO);
    resources[0].state=RS_QUIESCING;chip.bpp=16;
    assert(!matrox_ddx_modes.begin(0x111));
    struct display_lfb lfb;assert(!matrox_ddx_modes.lfb(&lfb) && lfb.pitch==1280 && lfb.width==640);
    uint8_t row[4]={1,2,3,4};assert(!matrox_ddx_modes.write(0,row,4) && !memcmp(chip.fb,row,4));
    /* G-series pitch granularity (upstream mga_dacG.c Roundings): 800 pixels at
     * 8 bpp is not a multiple of 64, so 0x103 stays with the firmware path and
     * a refused switch keeps the active mode; 0x114 (800 pixels, 16 bpp) runs. */
    chip.bpp=8;assert(!matrox_ddx_modes.supported(&fb,0x103));assert(matrox_ddx_modes.set_mode(0x103)==-EOPNOTSUPP);
    assert(!matrox_ddx_modes.lfb(&lfb) && lfb.pitch==1280 && lfb.width==640);
    chip.bpp=16;assert(!matrox_ddx_modes.set_mode(0x114));assert(!matrox_ddx_modes.lfb(&lfb) && lfb.pitch==1600 && lfb.width==800);
    assert(!matrox_ddx_modes.end());assert(!port && !current_mode && !linear);
    for(unsigned i=1;i<6;i++)assert(resources[i].state==RS_RELEASED);
    matrox_ddx_modes.complete(true);
    /* Win32 publication must retain the original desktop, release every
     * alias/claim and attach the engine without saving the app as desktop. */
    uint8_t *next_fb=calloc(1,RAM);assert(next_fb);
    const uint16_t devices[]={0x520,0x521,0x525,0x525,0x2527};
    const uint8_t revisions[]={3,3,0x10,0x80,0x80};
    for(unsigned board=0;board<5;board++)for(unsigned cycle=0;cycle<2;cycle++){
        gpu.device=devices[board];gpu.revision=revisions[board];
        bios[0x26]=(uint8_t)gpu.device;bios[0x27]=(uint8_t)(gpu.device>>8);
        claim_count=0;chip.bpp=16;chip.crtc[1]=79;chip.crtc[0x12]=0xdf;
        uint8_t desktop_crtc[25];memcpy(desktop_crtc,chip.crtc,sizeof(desktop_crtc));
        assert(!matrox_ddx_modes.prepare(&fb,0x114));
        assert(!matrox_ddx_modes.begin(0x114));
        uint8_t app_crtc[25];memcpy(app_crtc,chip.crtc,sizeof(app_crtc));
        assert(memcmp(app_crtc,desktop_crtc,sizeof(app_crtc)));
        struct fb_device app;
        if(!board && !cycle){
            chip.full=true;unsigned before=revokes;
            assert(matrox_ddx_modes.publish(&app)==-ETIMEDOUT);
            assert(!published && !detached && port && linear && revokes==before);
            assert(matrox_ddx_modes.write(0,row,4)==-EIO);
            chip.full=false;
        }
        assert(!matrox_ddx_modes.publish(&app));
        assert(published && detached && port && !linear && !mode_regs && !mode_cursor && !vga);
        assert(!memcmp(app_crtc,chip.crtc,sizeof(app_crtc)));
        for(unsigned i=1;i<=claim_count;i++)assert(resources[i].state==RS_RELEASED || !resources[i].generation);
        assert(matrox_ddx_modes.write(0,row,4)==-EIO);
        assert(matrox_ddx_modes.set_mode(0x111)==-EOPNOTSUPP);
        memset(&engine,0,sizeof(engine));
        struct fb_device wrong=app;wrong.width=640;
        writes=chip.writes;
        assert(matrox_ddx_start(&engine,&wrong,&io,chip.mmio,next_fb+RAM-4096,RAM-4096,&gpu,RAM)==-EBUSY);
        wrong=app;wrong.phys+=4096;
        assert(matrox_ddx_start(&engine,&wrong,&io,chip.mmio,next_fb+RAM-4096,RAM-4096,&gpu,RAM)==-EBUSY);
        wrong=app;wrong.green_size=5;
        assert(matrox_ddx_start(&engine,&wrong,&io,chip.mmio,next_fb+RAM-4096,RAM-4096,&gpu,RAM)==-EBUSY);
        assert(chip.writes==writes && detached);
        assert(!matrox_ddx_start(&engine,&app,&io,chip.mmio,next_fb+RAM-4096,RAM-4096,&gpu,RAM));
        assert(published && !detached && !memcmp(app_crtc,chip.crtc,sizeof(app_crtc)));
        memset(chip.fb+RAM-4096,0,4096);
        assert(!engine.ops.cursor_set(&engine,&image));
        assert(memcmp(chip.fb+RAM-4096,next_fb+RAM-4096,4096));
        assert(!engine.ops.cursor_show(&engine,true));
        assert(!engine.ops.fill_rect(&engine,&(struct fb_rect){2,3,4,5},0x1234));
        assert(!engine.ddx_restore(&engine)); /* WARP-to-XAA still uses the retained server */
        assert(matrox_ddx_modes.end()==-EBUSY); /* app engine still owns the registers */
        assert(!matrox_ddx_stop(&engine));
        assert(detached && !engine.active && !vga && port);
        assert(!memcmp(app_crtc,chip.crtc,sizeof(app_crtc)));
        if(!board && !cycle){
            fail_claim=claim_count+1;
            assert(matrox_ddx_modes.end()==-EBUSY);
            assert(published && detached && port);
            assert(!memcmp(app_crtc,chip.crtc,sizeof(app_crtc)));
            fail_claim=0;
        }
        assert(!matrox_ddx_modes.end());
        assert(!published && !detached && !port);
        assert(!memcmp(desktop_crtc,chip.crtc,sizeof(desktop_crtc)));
        for(unsigned i=1;i<=claim_count;i++)assert(resources[i].state==RS_RELEASED || !resources[i].generation);
        matrox_ddx_modes.complete(true);
    }
    /* A failed release leaves a QUIESCING claim. End must finish releasing
     * it and acquire ACTIVE claims before touching the saved desktop. */
    claim_count=0;chip.crtc[1]=79;
    uint8_t desktop=chip.crtc[1];
    assert(!matrox_ddx_modes.prepare(&fb,0x114));
    assert(!matrox_ddx_modes.begin(0x114));
    fail_release=vga_claim;
    struct fb_device refused;
    assert(matrox_ddx_modes.publish(&refused)==-EIO);
    assert(detached && published && port && linear && !vga);
    assert(resources[fail_release].state==RS_QUIESCING);
    fail_release=-1;
    assert(!matrox_ddx_modes.end());
    assert(!port && !published && !detached && chip.crtc[1]==desktop);
    for(unsigned i=1;i<=claim_count;i++)assert(resources[i].state==RS_RELEASED || !resources[i].generation);
    matrox_ddx_modes.complete(true);
    /* fx-kmod K2 (KM10.5): MATROX.CKM's exit. The framebuffer claim this fixture lent at line 113 is
     * still QUIESCING (borrowed): the release keeps every window. The display class then takes the
     * claim back (fbdev_change_commit releases the old QUIESCING claim and claims the new frame), and
     * the exit gives each of the four windows back once, although frame_claim still names the old
     * handle (the borrowed handle is not the module's claim). */
    matrox_ddx_module_release();
    assert(!window_releases && vga_window && mode_regs_window && mode_cursor_window && linear_window);
    resources[0].state=RS_RELEASED;
    assert(frame_claim==0);
    matrox_ddx_module_release();
    assert(window_releases==4 && !vga_window && !mode_regs_window && !mode_cursor_window && !linear_window);
    matrox_ddx_module_release();assert(window_releases==4);
    free(next_fb);free(chip.fb);puts("MGA platform: leases, DOS/Win32 publication, rebinding, original desktop restore and WARP return PASS");return 0;
}
