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
static const struct fb_device *stopped_scanout;
const struct fb_device *fbdev_get(void){return stopped_scanout;}
static unsigned claim_count,fail_claim,fail_activate,revokes;
static bool fail_vga_map;
static void *fail_map;
static bool fail_frame_map;
static int fail_release=-1;
const struct resource *registry_get(unsigned n){assert(n<64);return &resources[n];}
int registry_claim(enum res_type type,uint32_t start,uint32_t end,const char *name,bool share)
{
    assert(!share && end>start && !strcmp(name,"matrox-ddx"));
    unsigned n=++claim_count;if(n==fail_claim)return -EBUSY;assert(n<64);
    resources[n]=(struct resource){.type=type,.start=start,.end=end,.owner=name,.generation=9,.state=RS_CLAIMED};return (int)n;
}
int registry_activate(int h,gen_t g){assert(resources[h].generation==g && resources[h].state==RS_CLAIMED);if((unsigned)h==fail_activate)return -EIO;resources[h].state=RS_ACTIVE;return 0;}
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof){assert(resources[h].state==RS_ACTIVE && proof(h,g));resources[h].state=RS_QUIESCING;return 0;}
int registry_release(int h,gen_t g){assert(resources[h].generation==g);if(h==fail_release)return -EIO;resources[h].state=RS_RELEASED;return 0;}
void *vmm_reserve_mmio(uint32_t n){if(n==0x10000)return chip.vga;if(n==0x4000)return chip.mmio;if(n==4096)return chip.fb+RAM-4096;assert(n==DOS_VBE_LEGACY_BYTES);return chip.fb;}
void *vmm_replace_mmio(void *p,uint32_t cap,uint32_t phys,uint32_t n){(void)phys;assert(n==cap && (p==chip.vga || p==chip.mmio || p==chip.fb+RAM-4096));return (fail_vga_map && p==chip.vga) || p==fail_map?0:p;}
void *vmm_replace_framebuffer(void *p,uint32_t cap,uint32_t phys,uint32_t n){assert(p==chip.fb && cap==DOS_VBE_LEGACY_BYTES && n==cap && phys==0xe0000000);return fail_frame_map?0:p;}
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
static void detached_requests(struct matrox_engine *s)
{
    unsigned before=chip.writes,operations=s->operations;
    struct fb_rect rect={0,0,1,1};struct accel_cursor image={.exact_rgb=true};
    assert(!s->active && !s->shape && !s->ops.capabilities(s));
    assert(s->ops.fill_rect(s,&rect,1)==-ENODEV);
    assert(s->ops.copy_rect(s,&rect,1,1)==-ENODEV);
    assert(s->ops.cursor_set(s,&image)==-ENODEV);
    assert(s->ops.cursor_move(s,1,1)==-ENODEV);
    assert(s->ops.cursor_show(s,true)==-ENODEV);
    assert(s->ops.cursor_off(s)==-ENODEV);
    assert(s->ops.dpms(s,0)==-ENODEV);
    assert(s->ddx_restore && s->ddx_restore(s)==-EIO);
    assert(chip.writes==before && s->operations==operations);
    unsigned failures=s->failures;
    uint8_t drawing[0x400];memcpy(drawing,chip.mmio+0x1c00,sizeof(drawing));
    assert(!s->ops.sync(s) && s->cpu_safe && !s->quarantined && s->failures==failures);
    assert(!memcmp(drawing,chip.mmio+0x1c00,sizeof(drawing)));
}
static void blocked_start(const struct fb_device *fb,const struct matrox_io *io,const struct pci_func *gpu)
{
    struct matrox_engine next={0},*saved_owner=owner;
    unsigned before=chip.writes,claims=claim_count,unmaps=revokes,live=chip.live;
    assert(matrox_ddx_start(&next,fb,io,chip.mmio,chip.fb+RAM-4096,RAM-4096,gpu,RAM)==-EBUSY);
    assert(!memcmp(&next,&(struct matrox_engine){0},sizeof(next)) && owner==saved_owner);
    assert(chip.writes==before && claim_count==claims && revokes==unmaps && chip.live==live);
}
int main(void)
{
    chip.fb=calloc(1,RAM);assert(chip.fb);chip.bpp=32;chip.fifo_depth=64;chip.misc=1;
    bios[0]=0x55;bios[1]=0xaa;bios[2]=128;bios[0x18]=0x20;memcpy(bios+0x20,"PCIR",4);bios[0x24]=0x2b;bios[0x25]=0x10;bios[0x26]=0x21;bios[0x27]=5;bios[0x2f]=3;
    struct pci_func gpu={.vendor=0x102b,.device=0x521,.revision=3,.command=3,.bar={0xe0000000,0xf0000000}};
    struct fb_device fb={.present=true,.mapped=chip.fb,.phys=0xe0000000,.width=640,.height=480,.bpp=32,
        .pitch=2560,.size=640*480*4,.blue_size=8,.green_size=8,.red_size=8,.green_pos=8,.red_pos=16};
    struct matrox_io io={&chip,io_read,io_write,io_read8,io_write8,now,drain};
    struct matrox_engine engine={0};
    /* Invalid framebuffer/transport requests must leave the caller, owner,
     * claim ledger and hardware untouched, including bpp/8 == 0. */
    for(unsigned invalid=0;invalid<20;invalid++){
        struct fb_device bad=fb;struct pci_func bad_gpu=gpu;
        uint32_t bytes=RAM;
        switch(invalid){
        case 0:bad.bpp=0;break;case 1:bad.bpp=1;break;case 2:bad.bpp=4;break;
        case 3:bad.bpp=7;break;case 4:bad.bpp=15;break;case 5:bad.bpp=64;break;
        case 6:bad.pitch++;break;case 7:bad.pitch=512;break;
        case 8:bad.size--;break;case 9:bad.phys+=4096;break;
        case 10:bad.red_pos=0;bad.blue_pos=16;break;case 11:bad.green_size=0;break;
        case 12:bad.present=false;break;case 13:bad_gpu.vendor=0x1234;break;
        case 14:bad_gpu.device=0x1234;break;case 15:bad_gpu.bar[1]|=1;break;
        case 16:bytes=fb.size;break;case 17:bytes=RAM-1;break;
        case 18:bad.width=4096;break;case 19:bad.height=UINT32_MAX;break;
        }
        assert(matrox_ddx_start(&engine,&bad,&io,chip.mmio,chip.fb+bytes-4096,bytes-4096,&bad_gpu,bytes)==-EOPNOTSUPP);
        assert(!memcmp(&engine,&(struct matrox_engine){0},sizeof(engine)));
        assert(!owner && !port && !chip.writes && !chip.live && !claim_count && !revokes);
    }
    for(unsigned missing=0;missing<6;missing++){
        struct matrox_io bad=io;
        switch(missing){
        case 0:bad.read32=0;break;case 1:bad.write32=0;break;case 2:bad.read8=0;break;
        case 3:bad.write8=0;break;case 4:bad.now_us=0;break;case 5:bad.drain=0;break;
        }
        assert(matrox_ddx_start(&engine,&fb,&bad,chip.mmio,chip.fb+RAM-4096,RAM-4096,&gpu,RAM)==-EINVAL);
        assert(!owner && !port && !chip.writes && !chip.live && !claim_count);
    }
    assert(!matrox_ddx_start(&engine,&fb,&io,chip.mmio,chip.fb+RAM-4096,RAM-4096,&gpu,RAM));
    assert(engine.active && engine.cpu_safe && engine.ddx_restore && engine.ops.capabilities(&engine)==3);
    struct fb_rect r={3,4,5,6};assert(!engine.ops.fill_rect(&engine,&r,0xabcdef));
    uint32_t pixel;memcpy(&pixel,chip.fb+(4*640+3)*4,4);assert(pixel==0xabcdef);
    assert(!matrox_ddx_resident_rows(&engine,512,1536));
    struct fb_rect back={5,513,9,7},gap={0,490,2,2};
    assert(!engine.ops.fill_rect(&engine,&back,0x13579b));
    memcpy(&pixel,chip.fb+513*fb.pitch+5*4,4);assert(pixel==0x13579b);
    assert(!engine.ops.copy_rect(&engine,&back,5,30));
    memcpy(&pixel,chip.fb+30*fb.pitch+5*4,4);assert(pixel==0x13579b);
    assert(engine.ops.fill_rect(&engine,&gap,0)==-EOPNOTSUPP);
    chip.retrace_toggle=true;
    assert(engine.ops.flip(&engine,1536-fb.height+1,false)==-EINVAL);
    assert(!engine.ops.flip(&engine,512,false));
    assert((chip.mmio[0x1fdf]&15u)==((512u*fb.pitch/8u)>>16));
    /* Display-start flipping never pans logical cursor coordinates. */
    assert(!engine.ops.cursor_move(&engine,100,200));
    assert(reg32(&chip,0x3c0c)==(164u|(8u<<16)|(1u<<24)));
    engine.ops.panic_home(&engine);assert(!engine.scanout_row && !chip.crtc[0x0c] && !chip.crtc[0x0d]);
    assert(!engine.ops.cursor_move(&engine,100,200));
    assert(reg32(&chip,0x3c0c)==(164u|(8u<<16)|(1u<<24)));
    assert(!matrox_ddx_resident_rows(&engine,0,0));
    assert(engine.ops.fill_rect(&engine,&back,0)==-EOPNOTSUPP);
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
    /* Refuse destruction after a successful LeaveVT. The port and VGA
     * claims must remain owned and retryable, with no release or revocation. */
    chip.refuse_release_at=chip.release_checks+2;
    unsigned revokes_before=revokes,live_before=chip.live;
    assert(matrox_ddx_stop(&engine)==-EBUSY);
    assert(port && engine.ddx_restore && chip.live==live_before && revokes==revokes_before);
    assert(!engine.active && !engine.shape && !engine.ops.capabilities(&engine));
    for(unsigned i=1;i<4;i++)assert(resources[i].state==RS_ACTIVE);
    chip.refuse_release_at=0;
    assert(!matrox_ddx_stop(&engine));assert(revokes==1 && !engine.ddx_restore && !port);
    for(unsigned i=1;i<4;i++)assert(resources[i].state==RS_RELEASED);
    /* Every VGA claim/activation/map failure unwinds even a merely CLAIMED
     * resource. No upstream allocation or stale restore hook may survive. */
    for(unsigned failure=0;failure<7;failure++){
        claim_count=0;memset(&engine,0,sizeof(engine));
        fail_claim=failure<3?failure+1:0;
        fail_activate=failure>=3 && failure<6?failure-2:0;
        fail_vga_map=failure==6;
        int expected=fail_claim?-EBUSY:fail_activate?-EIO:-ENOMEM;
        assert(matrox_ddx_start(&engine,&fb,&io,chip.mmio,chip.fb+RAM-4096,RAM-4096,&gpu,RAM)==expected);
        assert(!port && !engine.ddx_restore && !engine.active && !chip.live && !vga);
        assert(vga_claim<0 && mono_claim<0 && colour_claim<0);
        for(unsigned i=1;i<=claim_count;i++)assert(resources[i].state==RS_RELEASED || !resources[i].generation || i==fail_claim);
        fail_claim=fail_activate=0;fail_vga_map=false;
    }
    /* A failed ordinary teardown retains its claims after closing the port.
     * A new owner cannot reuse them or replace the old stop authority. */
    for(unsigned failure=0;failure<3;failure++){
        claim_count=0;memset(&engine,0,sizeof(engine));
        assert(!matrox_ddx_start(&engine,&fb,&io,chip.mmio,chip.fb+RAM-4096,RAM-4096,&gpu,RAM));
        fail_release=failure==0?vga_claim:failure==1?mono_claim:colour_claim;
        assert(matrox_ddx_stop(&engine)==-EIO && !port && engine.ddx_restore);
        assert(resources[fail_release].state==RS_QUIESCING);
        detached_requests(&engine);blocked_start(&fb,&io,&gpu);
        fail_release=-1;assert(!matrox_ddx_stop(&engine));
        assert(!engine.ddx_restore && !chip.live);
        for(unsigned i=1;i<=claim_count;i++)assert(resources[i].state==RS_RELEASED);
    }
    claim_count=0;mode_gpu=&gpu;gpu.class_code=3;g_boot.display.vram_bytes=RAM;
    resources[0]=(struct resource){.type=RES_MMIO,.start=fb.phys,.end=fb.phys+fb.size,.generation=7,.state=RS_ACTIVE};
    fb.handle=0;fb.generation=7;mode_io=io;
    assert(matrox_ddx_modes.supported(&fb,0x111));assert(!matrox_ddx_modes.supported(&fb,0x120));
    assert(!matrox_ddx_modes.prepare(&fb,0x111));assert(matrox_ddx_modes.begin(0x111)==-EIO);
    resources[0].state=RS_QUIESCING;chip.bpp=16;
    assert(!matrox_ddx_modes.begin(0x111));
    struct display_lfb lfb;assert(!matrox_ddx_modes.lfb(&lfb) && lfb.pitch==1280 && lfb.width==640);
    uint8_t row[4]={1,2,3,4};assert(!matrox_ddx_modes.write(0,row,4) && !memcmp(chip.fb,row,4));
    /* The upload path must enforce the same borrowed lease as LFB lookup,
     * even if its old alias still exists. Refused writes cannot touch pixels. */
    for(unsigned lost=0;lost<5;lost++){
        struct resource saved=resources[0];
        switch(lost){
        case 0:resources[0].state=RS_ACTIVE;break;
        case 1:resources[0].generation++;break;
        case 2:resources[0].start+=4096;break;
        case 3:resources[0].end=resources[0].start+DOS_VBE_LEGACY_BYTES-1;break;
        case 4:resources[0].type=RES_PORT;break;
        }
        assert(matrox_ddx_modes.write(0,(uint8_t[]){9,9,9,9},4)==-EIO);
        assert(matrox_ddx_modes.lfb(&lfb)==-EOPNOTSUPP && !memcmp(chip.fb,row,4));
        resources[0]=saved;
    }
    /* G-series pitch granularity (upstream mga_dacG.c Roundings): 800 pixels at
     * 8 bpp is not a multiple of 64, so 0x103 stays with the firmware path and
     * a refused switch keeps the active mode; 0x114 (800 pixels, 16 bpp) runs. */
    chip.bpp=8;assert(!matrox_ddx_modes.supported(&fb,0x103));assert(matrox_ddx_modes.set_mode(0x103)==-EOPNOTSUPP);
    assert(!matrox_ddx_modes.lfb(&lfb) && lfb.pitch==1280 && lfb.width==640);
    chip.bpp=16;assert(!matrox_ddx_modes.set_mode(0x114));assert(!matrox_ddx_modes.lfb(&lfb) && lfb.pitch==1600 && lfb.width==800);
    assert(!matrox_ddx_modes.end());assert(!port && !current_mode && !linear);
    for(unsigned i=1;i<6;i++)assert(resources[i].state==RS_RELEASED);
    matrox_ddx_modes.complete(true);
    /* Each provider claim and activation, every MMIO alias and the final
     * linear map can fail. End must restore/retire the screen and all guards. */
    for(unsigned failure=0;failure<14;failure++){
        claim_count=0;mode_strikes=0;
        chip.crtc[1]=79;uint8_t desktop=chip.crtc[1];
        assert(!matrox_ddx_modes.prepare(&fb,0x114));
        fail_claim=failure<5?failure+1:0;
        fail_activate=failure>=5 && failure<10?failure-4:0;
        fail_map=failure==10?chip.mmio:failure==11?chip.fb+RAM-4096:failure==12?chip.vga:0;
        fail_frame_map=failure==13;
        int expected=fail_claim?-EBUSY:fail_activate?-EIO:-ENOMEM;
        assert(matrox_ddx_modes.begin(0x114)==expected);
        fail_claim=fail_activate=0;fail_map=0;fail_frame_map=false;
        assert(!matrox_ddx_modes.end());
        assert(!port && !mode_engine.ddx_restore && !chip.live && !current_mode && !linear &&
               !mode_regs && !mode_cursor && !vga && chip.crtc[1]==desktop);
        assert(mode_regs_claim<0 && mode_cursor_claim<0 && vga_claim<0 && mono_claim<0 && colour_claim<0);
        for(unsigned i=1;i<=claim_count;i++)assert(resources[i].state==RS_RELEASED || !resources[i].generation);
        matrox_ddx_modes.complete(true);
    }
    /* Failed mode-guard release cannot be adopted by the next preparation
     * or by begin. Retain framebuffer/PCI and DAC metadata for end's retry. */
    for(unsigned failure=0;failure<4;failure++){
        claim_count=0;mode_strikes=0;
        assert(!matrox_ddx_modes.lease_prepare(&fb,0x101));chip.bpp=8;
        fail_map=failure>=2?chip.mmio:0;
        assert(matrox_ddx_modes.begin(0x101)==(fail_map?-ENOMEM:0));
        fail_map=0;
        fail_release=(failure&1)?mode_regs_claim:mode_cursor_claim;
        assert(matrox_ddx_modes.end()==-EIO);
        assert(!port && !linear && !mode_regs && !mode_cursor && mode_regs_claim>=0 && indexed_lease);
        unsigned claims=claim_count,unmaps=revokes,before=chip.writes,live=chip.live;
        struct fb_device candidate=fb;candidate.handle=63;candidate.generation++;
        assert(matrox_ddx_modes.prepare(&candidate,0x114)==-EBUSY);
        assert(matrox_ddx_modes.lease_prepare(&candidate,0x101)==-EBUSY);
        assert(matrox_ddx_modes.begin(0x111)==-EBUSY);
        assert(matrox_ddx_modes.set_mode(0x114)==-EOPNOTSUPP);
        assert(frame_claim==fb.handle && frame_gen==fb.generation && indexed_lease);
        assert(claim_count==claims && revokes==unmaps && chip.writes==before && chip.live==live);
        fail_release=-1;assert(!matrox_ddx_modes.end());
        for(unsigned i=1;i<=claim_count;i++)assert(resources[i].state==RS_RELEASED || !resources[i].generation);
        matrox_ddx_modes.complete(true);
    }
    mode_strikes=0;chip.bpp=32;
    /* Prepare is allowed before stopping the ordinary active desktop. */
    claim_count=0;memset(&engine,0,sizeof(engine));
    assert(!matrox_ddx_start(&engine,&fb,&io,chip.mmio,chip.fb+RAM-4096,RAM-4096,&gpu,RAM));
    assert(!matrox_ddx_modes.prepare(&fb,0x114));
    assert(!matrox_ddx_stop(&engine));chip.bpp=16;
    assert(!matrox_ddx_modes.begin(0x114));assert(!matrox_ddx_modes.end());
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
        app.present=true; /* fbdev_change_commit publishes the metadata */
        assert(published && detached && port && !linear && !mode_regs && !mode_cursor && !vga);
        assert(!memcmp(app_crtc,chip.crtc,sizeof(app_crtc)));
        for(unsigned i=1;i<=claim_count;i++)assert(resources[i].state==RS_RELEASED || !resources[i].generation);
        assert(matrox_ddx_modes.write(0,row,4)==-EIO);
        assert(matrox_ddx_modes.set_mode(0x111)==-EOPNOTSUPP);
        /* A common stopped transaction supplies a fresh framebuffer
         * generation; retain the desktop snapshot over both replacements. */
        struct fb_device stopped=app;stopped.present=false;stopped.handle=0;
        stopped.generation=8;stopped.size=fb.size;resources[0].generation=8;
        stopped_scanout=&stopped;
        assert(!matrox_ddx_modes.set_mode(0x111));
        assert(!matrox_ddx_modes.publish(&stopped) && stopped.width==640);
        stopped.present=false;stopped.handle=0;stopped.generation=9;stopped.size=fb.size;
        resources[0].generation=9;
        assert(!matrox_ddx_modes.set_mode(0x114));
        assert(!matrox_ddx_modes.publish(&app) && app.width==800);
        app.present=true;stopped_scanout=NULL;resources[0].generation=fb.generation;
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
        unsigned saved_claims=claim_count,saved_revokes=revokes;
        assert(current_mode==0x114);
        assert(matrox_ddx_modes.end()==-EBUSY); /* app engine still owns the registers */
        assert(current_mode==0x114 && claim_count==saved_claims && revokes==saved_revokes);
        if(!board && !cycle){
            fail_release=mono_claim;
            assert(matrox_ddx_stop(&engine)==-EIO && port && published && detached);
            detached_requests(&engine);blocked_start(&app,&io,&gpu);
            fail_release=-1;
        }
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
    for(unsigned failure=0;failure<3;failure++){
        claim_count=0;chip.crtc[1]=79;
        uint8_t desktop=chip.crtc[1];
        assert(!matrox_ddx_modes.prepare(&fb,0x114));
        assert(!matrox_ddx_modes.begin(0x114));
        fail_release=failure==0?vga_claim:failure==1?mono_claim:colour_claim;
        struct fb_device refused;
        assert(matrox_ddx_modes.publish(&refused)==-EIO);
        assert(detached && published && port && linear && !vga);
        assert(resources[fail_release].state==RS_QUIESCING);
        detached_requests(&mode_engine);blocked_start(&mode_engine.fb,&io,&gpu);
        fail_release=-1;
        assert(!matrox_ddx_modes.end());
        assert(!port && !published && !detached && chip.crtc[1]==desktop);
        for(unsigned i=1;i<=claim_count;i++)assert(resources[i].state==RS_RELEASED || !resources[i].generation);
        matrox_ddx_modes.complete(true);
    }
    /* Indexed publication: palette goes through the driver's LoadPalette,
     * including the G400+ deferred block callback, under registers only. */
    const uint8_t colours[]={0x33,0x22,0x11,0,0xcc,0xbb,0xaa,0};
    for(unsigned board=0;board<5;board++){
        gpu.device=devices[board];gpu.revision=revisions[board];
        bios[0x26]=(uint8_t)gpu.device;bios[0x27]=(uint8_t)(gpu.device>>8);
        claim_count=0;chip.bpp=8;
        unsigned before=chip.writes;
        assert(matrox_ddx_modes.lease_palette(1,2,colours)==-EBUSY);
        assert(matrox_ddx_modes.lease_vblank()==-EBUSY && chip.writes==before);
        assert(matrox_ddx_modes.lease_prepare(&fb,0x114)==-EOPNOTSUPP);
        assert(matrox_ddx_modes.lease_prepare(&fb,0x103)==-EOPNOTSUPP);
        uint8_t desktop_palette[768];memcpy(desktop_palette,chip.palette,sizeof(desktop_palette));
        assert(!matrox_ddx_modes.lease_prepare(&fb,0x101));
        assert(!matrox_ddx_modes.begin(0x101));
        before=revokes;
        /* Refused callbacks must not revoke an unpublished mode's mapping. */
        assert(matrox_ddx_modes.lease_palette(1,2,colours)==-EBUSY);
        assert(matrox_ddx_modes.lease_vblank()==-EBUSY && revokes==before && mode_regs && linear);
        struct fb_device indexed;
        assert(!matrox_ddx_modes.publish(&indexed));
        indexed.present=true; /* fbdev_change_commit publishes the metadata */
        assert(indexed.bpp==8 && indexed.pitch==640 && !indexed.red_size && !indexed.green_size && !indexed.blue_size);
        assert(matrox_ddx_modes.lease_dac_bits()==8 && detached && published);
        before=chip.writes;
        assert(matrox_ddx_modes.lease_palette(255,2,colours)==-EINVAL);
        assert(matrox_ddx_modes.lease_palette(0,0,colours)==-EINVAL && chip.writes==before);
        unsigned claims=claim_count;
        assert(!matrox_ddx_modes.lease_palette(1,2,colours));
        assert(claim_count==claims+1 && resources[claim_count].start==(gpu.bar[1]&~15u));
        assert(resources[claim_count].end-resources[claim_count].start==MATROX_MMIO_BYTES);
        assert(resources[claim_count].state==RS_RELEASED && !mode_regs && !linear && !mode_cursor && !vga);
        assert(!memcmp(chip.palette+3,(uint8_t[]){0x11,0x22,0x33,0xaa,0xbb,0xcc},6));
        chip.retrace_toggle=true;chip.retrace_reads=0;
        assert(!matrox_ddx_modes.lease_vblank() && chip.retrace_reads>=3);
        chip.retrace_toggle=false;
        assert(matrox_ddx_modes.lease_vblank()==-ETIMEDOUT); /* stuck inside retrace */
        chip.retrace_off=true;chip.frozen=true;
        assert(matrox_ddx_modes.lease_vblank()==-ETIMEDOUT); /* stopped clock + no retrace */
        chip.retrace_off=false;chip.frozen=false;
        assert(!mode_regs && resources[claim_count].state==RS_RELEASED);
        if(!board){
            fail_claim=claim_count+1;
            assert(matrox_ddx_modes.lease_palette(1,2,colours)==-EBUSY && !mode_regs);
            fail_claim=0;
            fail_release=(int)claim_count+1;
            assert(matrox_ddx_modes.lease_palette(1,2,colours)==-EIO);
            assert(resources[fail_release].state==RS_QUIESCING && !mode_regs);
            before=chip.writes;
            assert(matrox_ddx_modes.lease_palette(1,2,colours)==-EBUSY && chip.writes==before);
            fail_release=-1;
            /* A fresh application cannot replace the provider's authority
             * while the palette callback's register claim awaits cleanup. */
            blocked_start(&indexed,&io,&gpu);
            assert(!matrox_ddx_modes.end());matrox_ddx_modes.complete(true);
            assert(!matrox_ddx_modes.lease_prepare(&fb,0x101));
            assert(!matrox_ddx_modes.begin(0x101));
            assert(!matrox_ddx_modes.publish(&indexed));indexed.present=true;
        }
        memset(&engine,0,sizeof(engine));
        assert(!matrox_ddx_start(&engine,&indexed,&io,chip.mmio,next_fb+RAM-4096,RAM-4096,&gpu,RAM));
        struct accel_cursor indexed_cursor=image;indexed_cursor.exact_rgb=false;
        before=chip.writes;
        assert(engine.ops.cursor_set(&engine,&indexed_cursor)==-EOPNOTSUPP && chip.writes==before);
        assert(!engine.shape && !engine.quarantined && !engine.failures && engine.cpu_safe);
        indexed_cursor.exact_rgb=true;engine.dma_pending=true;engine.cpu_safe=false;chip.dma_running=true;
        assert(!engine.ops.cursor_set(&engine,&indexed_cursor));
        assert(chip.dac[0xc]==0x11 && chip.dac[8]==0xaa && engine.dma_pending && !engine.cpu_safe);
        unsigned claims_before=claim_count,revokes_saved=revokes;
        before=chip.writes;
        assert(matrox_ddx_modes.end()==-EBUSY);
        assert(current_mode==0x101 && matrox_ddx_modes.lease_dac_bits()==8);
        assert(owner==&engine && engine.dma_pending && !engine.cpu_safe && !detached);
        assert(claim_count==claims_before && revokes==revokes_saved && chip.writes==before);
        chip.dma_running=false;assert(!engine.ops.sync(&engine));
        assert(!matrox_ddx_stop(&engine));
        assert(!matrox_ddx_modes.end());
        assert(!port && !published && !detached && !memcmp(desktop_palette,chip.palette,sizeof(desktop_palette)));
        for(unsigned i=1;i<=claim_count;i++)assert(resources[i].state==RS_RELEASED || !resources[i].generation);
        matrox_ddx_modes.complete(true);assert(!matrox_ddx_modes.lease_dac_bits());
    }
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
