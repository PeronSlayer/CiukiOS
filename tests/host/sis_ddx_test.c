/* Real release DDX on indexed-port/MMIO/VRAM models. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "sis_ddx_model.h"
#include "xf86DDC.h"
/* The SiS config.h routes the driver's xf86InterpretEDID call here. */
xf86MonPtr xddx_interpret_edid_copy(int screen, Uchar *bytes);
static struct sis_chip chip;
static struct xddx_pci identity(uint16_t device)
{
    return (struct xddx_pci){.vendor=0x1039,.device=device,.revision=0x10,.bar0=SIS_TEST_FB,.primary=true,
        .bar={SIS_TEST_FB,SIS_TEST_MMIO,SIS_TEST_IO},.bar_bytes={SIS_TEST_VRAM,65536,128}};
}
static void finish(struct xddx *p)
{
    sis_port_destroy(p);
    assert(!chip.live && !chip.live_bytes && !chip.live_pages);
    for(unsigned i=0;i<3;i++) assert(chip.maps[i]==chip.unmaps[i]);
    free(chip.vram);
}
static void pixels(unsigned bpp)
{
    unsigned bytes=bpp/8, pitch=800*bytes;
    uint32_t color=0x123456u&((bpp==32) ? 0xffffffu : (1u<<bpp)-1);
    for(unsigned y=2;y<22;y++) for(unsigned x=1;x<11;x++) {
        uint32_t p=0; memcpy(&p,chip.vram+y*pitch+x*bytes,bytes); assert(p==color);
    }
}
static void parser_tests(struct xddx *p)
{
    chip.rom_present=true; chip.rom[0]=0x55; chip.rom[1]=0xaa; chip.rom[2]=128; chip.rom[4096]=0xa5;
    uint8_t *rom=malloc(65536); assert(rom);
    p->dev.rom_size=65536; assert(!pci_device_read_rom(&p->dev,rom)); assert(rom[4096]==0xa5);
    free(rom); p->dev.rom_size=0; chip.rom_present=false;
    unsigned char edid[128]={0,255,255,255,255,255,255,0};
    edid[18]=1; edid[19]=3; edid[21]=32; edid[22]=24; edid[23]=120;
    unsigned sum=0; for(unsigned i=0;i<127;i++) sum+=edid[i]; edid[127]=(uint8_t)(0u-sum);
    xf86MonPtr mon=xddx_interpret_edid_copy(0,edid);
    assert(mon && mon->features.hsize==32 && mon->features.vsize==24);
    assert(mon->rawData!=edid && !memcmp(mon->rawData,edid,128));
    edid[127]^=1; assert(!xddx_interpret_edid_copy(0,edid));
    xfree(mon->rawData); xfree(mon);
    DisplayModeRec timing={.Clock=40000,.HDisplay=800,.HSyncStart=840,.HSyncEnd=968,.HTotal=1056,
        .VDisplay=600,.VSyncStart=601,.VSyncEnd=605,.VTotal=628};
    MonRec monitor={.nHsync=1,.nVrefresh=1,.hsync={{.lo=30,.hi=50}},.vrefresh={{.lo=55,.hi=65}}};
    assert(xf86CheckModeForMonitor(&timing,&monitor)==MODE_OK);
    monitor.hsync[0].hi=35; assert(xf86CheckModeForMonitor(&timing,&monitor)==MODE_HSYNC);
    monitor.hsync[0].hi=50; monitor.vrefresh[0].hi=58;
    assert(xf86CheckModeForMonitor(&timing,&monitor)==MODE_VSYNC);
    monitor.vrefresh[0].hi=65; monitor.maxPixClock=35000;
    assert(xf86CheckModeForMonitor(&timing,&monitor)==MODE_CLOCK_HIGH);
    float f[3]={0}; int i=0,j=0;
    assert(xddx_sscanf("1.2 0.5 -2.25","%f %f %f",&f[0],&f[1],&f[2])==3);
    assert(f[0]>1.19f && f[0]<1.21f && f[1]==.5f && f[2]==-2.25f);
    assert(xddx_sscanf("-12 34","%d %d",&i,&j)==2 && i==-12 && j==34);
}
static void scenario(uint16_t device,unsigned bpp,bool hang)
{
    chip_init(&chip,device);
    struct xddx_services services=chip_services(&chip);
    struct xddx_pci pci=identity(device);
    struct xddx *p=NULL;
    assert(!sis_port_open(&pci,&services,NULL,0,&p));
    parser_tests(p);
    struct xddx_layout l={bpp,bpp==32 ? 24 : bpp,800};
    struct xddx_mode m={800,600,0};
    int e=sis_port_enter(p,&l,&m);
    if(e) fprintf(stderr,"SiS %04x bpp=%u enter=%d fault=%s\n",device,bpp,e,sis_port_fault(p));
    assert(!e);
    struct sis_info info; sis_port_info(p,&info);
    bool cursor=device!=0x310 && device!=0x315;
    assert(info.accel && info.cursor==cursor && info.vram_bytes==SIS_TEST_VRAM);
    assert(info.scratch_first>=SIS_TEST_VRAM-1024*1024);
    if(device==0x300 || device==0x325) fprintf(stderr,
        "SiS memory %04x/%u: VRAM=%u scratch=%u queue=%u at=%u cursor=%u Xbytes=%zu Xpages=%zu\n",
        device,bpp,info.vram_bytes,info.vram_bytes-info.scratch_first,info.queue_bytes,
        info.queue_offset,info.cursor_offset,chip.peak_bytes,chip.peak_pages);
    unsigned bytes=bpp/8;
    uint32_t color=0x123456u&((bpp==32) ? 0xffffffu : (1u<<bpp)-1);
    assert(!sis_port_fill(p,1,2,10,20,color));
    assert(!sis_port_sync(p)); pixels(bpp); assert(chip.commands);
    uint8_t before[32*32*4], expected[sizeof(before)];
    for(unsigned y=0;y<32;y++) for(unsigned x=0;x<32;x++) {
        uint32_t v=(y*32+x)*137u; memcpy(chip.vram+y*800*bytes+x*bytes,&v,bytes);
    }
    for(unsigned direction=0;direction<4;direction++) {
        for(unsigned y=0;y<32;y++) memcpy(before+y*32*bytes,chip.vram+y*800*bytes,32*bytes);
        memcpy(expected,before,sizeof(expected));
        unsigned sx=(direction&1) ? 4 : 0, sy=(direction&2) ? 4 : 0;
        unsigned dx=(direction&1) ? 0 : 4, dy=(direction&2) ? 0 : 4;
        for(unsigned y=0;y<24;y++) memcpy(expected+((dy+y)*32+dx)*bytes,before+((sy+y)*32+sx)*bytes,24*bytes);
        assert(!sis_port_copy(p,(int)sx,(int)sy,(int)dx,(int)dy,24,24));
        for(unsigned y=0;y<32;y++) assert(!memcmp(expected+y*32*bytes,chip.vram+y*800*bytes,32*bytes));
    }
    const uint8_t pattern[8]={0x81,0x42,0x24,0x18,0x18,0x24,0x42,0x81};
    assert(!sis_port_pattern(p,0,0,32,32,pattern,color,0));
    for(unsigned y=0;y<32;y++) for(unsigned x=0;x<32;x++) {
        uint32_t v=0; memcpy(&v,chip.vram+y*800*bytes+x*bytes,bytes);
        assert(v==((pattern[y&7]&(0x80u>>(x&7))) ? color : 0));
    }
    if(cursor) {
    uint8_t source[512]={0},mask[512]={0}; source[0]=mask[0]=1;
    assert(!sis_port_cursor_image(p,source,mask));
    assert(!sis_port_cursor_colors(p,0x102030,0xe0c080));
    assert(!sis_port_cursor_move(p,-3,17)); assert(!sis_port_cursor_show(p,true));
    assert(chip_reg(&chip,0x8500)&0x40000000u);
    assert(!sis_port_cursor_show(p,false)); assert(!(chip_reg(&chip,0x8500)&0x40000000u));
    } else assert(sis_port_cursor_show(p,true)==-95);
    for(int dpms=0;dpms<4;dpms++) assert(!sis_port_dpms(p,dpms));
    assert(!sis_port_dpms(p,0));
    if(device==0x300 || device==0x5300 || device==0x6300) {
        assert(!sis_port_lend(p,true));
        unsigned writes=chip.writes;
        assert(sis_port_fill(p,0,0,2,2,1)==-16 && chip.writes==writes);
        assert(sis_port_leave(p)==-16); assert(!sis_port_lend(p,false));
        assert(!sis_port_fill(p,0,0,2,2,1));
    } else assert(sis_port_lend(p,true)==-16);
    assert(!sis_port_leave(p)); assert(!sis_port_enter(p,&l,&m));
    m=(struct xddx_mode){640,480,0}; assert(!sis_port_enter(p,&l,&m));
    assert(!sis_port_wait_vblank(p));
    if(hang) {
        chip.hang=true; uint64_t start=chip.now;
        assert(sis_port_sync(p)==-110 && sis_port_fault(p));
        assert(chip.now-start<600000);
        unsigned writes=chip.writes;
        assert(sis_port_fill(p,0,0,2,2,1)==-110 && writes==chip.writes);
        /* Recovery is a separate idle proof, never a successful fallback
         * while the engine remains stuck. */
        chip.hang=false; sis_port_fault_clear(p); assert(!sis_port_sync(p));
    }
    printf("sis %04x %u digest %016llx commands %u packets %u\n",device,bpp,(unsigned long long)chip.digest,chip.commands,chip.ring_packets);
    finish(p);
}
static void panel_test(uint16_t device)
{
    chip_init(&chip,device);
    chip.indexed[0x14/2][0]=1; chip.indexed[0x14/2][1]=0xb1; /* SiS301B */
    chip.indexed[0x54/2][0x32]=0x28; /* CRT1 and LCD detected */
    chip.indexed[0x54/2][0x36]=2; /* 1024x768 panel */
    struct xddx_services services=chip_services(&chip);
    struct xddx_pci pci=identity(device);
    struct xddx *p=NULL;
    const struct xddx_option options[]={{"ForceCRT2Type","LCD"}};
    assert(!sis_port_open(&pci,&services,options,1,&p));
    struct xddx_layout l={32,24,800}; struct xddx_mode m={800,600,0};
    int e=sis_port_enter(p,&l,&m);
    if(e) fprintf(stderr,"panel %04x enter=%d fault=%s\n",device,e,sis_port_fault(p));
    assert(!e);
    struct sis_info info; sis_port_info(p,&info);
    assert(info.bridge_flags&2); assert(info.bridge_flags2&4);
    assert(!sis_port_dpms(p,3)); assert(!sis_port_dpms(p,0));
    assert(!sis_port_leave(p)); assert(!sis_port_enter(p,&l,&m));
    finish(p);
}
static void retrace_test(uint16_t device)
{
    chip_init(&chip,device);
    struct xddx_services services=chip_services(&chip);
    struct xddx_pci pci=identity(device); struct xddx *p=NULL;
    struct xddx_layout l={32,24,800}; struct xddx_mode m={800,600,0};
    assert(!sis_port_open(&pci,&services,NULL,0,&p)); assert(!sis_port_enter(p,&l,&m));
    /* A second or unsupported open cannot replace this owner's relocated
     * retrace descriptor with another card's I/O base. */
    struct xddx_pci other=pci;
    struct xddx *rejected=NULL;
    other.bar[2]+=0x100;
    unsigned writes=chip.writes,live=chip.live;
    assert(sis_port_open(&other,&services,NULL,0,&rejected)==-16 && !rejected);
    assert(chip.writes==writes && chip.live==live);
    assert(!sis_port_wait_vblank(p));
    other.device=0x6326;
    writes=chip.writes;
    assert(sis_port_open(&other,&services,NULL,0,&rejected)==-19 && !rejected);
    assert(chip.writes==writes && chip.live==live);
    assert(!sis_port_wait_vblank(p));
    uint8_t cr=chip.indexed[0x54/2][0x17],sr=chip.indexed[0x44/2][0x1f];
    chip.indexed[0x54/2][0x17]&=0x7f; assert(sis_port_wait_vblank(p)==-19);
    chip.indexed[0x54/2][0x17]=cr;
    chip.indexed[0x44/2][0x1f]|=0xc0; assert(sis_port_wait_vblank(p)==-19);
    chip.indexed[0x44/2][0x1f]=sr;
    chip.retrace_stuck=true;
    for(unsigned value=0;value<=8;value+=8) {
        chip.retrace_value=(uint8_t)value; uint64_t start=chip.now;
        assert(sis_port_wait_vblank(p)==-110 && chip.now-start<100000);
        assert(!sis_port_fault(p));
    }
    chip.retrace_stuck=false; assert(!sis_port_wait_vblank(p));
    assert(!sis_port_fill(p,0,0,2,2,1)); finish(p);
}
static void failures(void)
{
    chip_init(&chip,0x300);
    struct xddx_services services=chip_services(&chip);
    struct xddx_pci pci=identity(0x300);
    struct xddx *p=NULL;
    pci.device=0x6326; assert(sis_port_open(&pci,&services,NULL,0,&p)==-19 && !p);
    pci.device=0x300; pci.primary=false; assert(sis_port_open(&pci,&services,NULL,0,&p)==-19 && !p);
    pci.primary=true; chip.fail_alloc=1; assert(sis_port_open(&pci,&services,NULL,0,&p)==-12 && !p && !chip.live);
    chip.fail_alloc=0;
    assert(!sis_port_open(&pci,&services,NULL,0,&p));
    struct xddx_layout l={32,24,800}; struct xddx_mode m={800,600,0};
    chip.fail_map=true; assert(sis_port_enter(p,&l,&m)<0); finish(p);
}
static void handback_failures(void)
{
    chip_init(&chip,0x300);
    struct xddx_services services=chip_services(&chip);
    struct xddx_pci pci=identity(0x300);
    struct xddx *p=NULL;
    struct xddx_layout l={32,24,800}; struct xddx_mode m={800,600,0};
    assert(!sis_port_open(&pci,&services,NULL,0,&p));
    assert(!sis_port_enter(p,&l,&m));
    assert(sis_port_lend(p,false)==-22);
    chip.hang=true;
    uint64_t before=chip.now;
    assert(sis_port_lend(p,true)==-110 && chip.now-before<600000);
    /* A failed take never grants the 3D owner access. Clear the model fault
     * only after restoring the engine, as in the other teardown fixtures. */
    chip.hang=false; sis_port_fault_clear(p);
    assert(!sis_port_lend(p,true));
    unsigned writes=chip.writes,live=chip.live;
    assert(sis_port_lend(p,true)==-16);
    assert(sis_port_enter(p,&l,&m)==-16);
    assert(sis_port_close(p)==-16 && sis_port_leave(p)==-16);
    assert(sis_port_cursor_show(p,true)==-16);
    assert(sis_port_dpms(p,0)==-16 && sis_port_wait_vblank(p)==-16);
    sis_port_destroy(p);
    assert(chip.live==live && chip.writes==writes);
    chip.hang=true; before=chip.now;
    assert(sis_port_lend(p,false)==-110 && chip.now-before<600000);
    /* Failed return keeps the loan and every DDX allocation/mapping. */
    writes=chip.writes;
    assert(sis_port_fill(p,0,0,2,2,1)==-16);
    assert(sis_port_close(p)==-16 && chip.writes==writes);
    sis_port_destroy(p); assert(chip.live==live);
    chip.hang=false; sis_port_fault_clear(p);
    assert(!sis_port_lend(p,false));
    assert(!sis_port_fill(p,0,0,2,2,0x123456));
    assert(!sis_port_sync(p));
    uint32_t pixel=0; memcpy(&pixel,chip.vram,4); assert(pixel==0x123456);
    assert(!sis_port_leave(p)); assert(sis_port_lend(p,true)==-22);
    finish(p);
}
static void resident_test(uint16_t device)
{
    chip_init(&chip,device);struct xddx_services services=chip_services(&chip);
    struct xddx_pci pci=identity(device);struct xddx *p=NULL;
    struct xddx_layout l={16,16,800};struct xddx_mode m={800,600,0};
    assert(!sis_port_open(&pci,&services,NULL,0,&p));assert(!sis_port_enter(p,&l,&m));
    assert(!sis_port_resident_rows(p,1536));
    assert(!sis_port_fill(p,4,700,12,8,0x3456));assert(!sis_port_sync(p));
    for(unsigned y=700;y<708;y++)for(unsigned x=4;x<16;x++) {
        uint16_t pixel;memcpy(&pixel,chip.vram+y*1600+x*2,2);assert(pixel==0x3456);
    }
    assert(!sis_port_copy(p,4,700,5,702,12,8));assert(!sis_port_sync(p));
    for(unsigned y=702;y<710;y++)for(unsigned x=5;x<17;x++) {
        uint16_t pixel;memcpy(&pixel,chip.vram+y*1600+x*2,2);assert(pixel==0x3456);
    }
    assert(!sis_port_adjust_frame(p,640));uint32_t base=640*1600/4;
    assert(chip.indexed[0x54/2][0x0d]==(uint8_t)base && chip.indexed[0x54/2][0x0c]==(uint8_t)(base>>8));
    assert(chip.indexed[0x44/2][0x0d]==(uint8_t)(base>>16));
    sis_port_scanout_home(p);
    assert(!chip.indexed[0x54/2][0x0d] && !chip.indexed[0x54/2][0x0c] && !chip.indexed[0x44/2][0x0d]);
    assert(!sis_port_adjust_frame(p,0));assert(!sis_port_resident_rows(p,0));
    unsigned writes=chip.writes;assert(sis_port_fill(p,0,700,1,1,0)<0 && writes==chip.writes);
    assert(!sis_port_leave(p));finish(p);
    fprintf(stderr,"SiS resident %04x: offscreen pixels, overlap, upstream start and revocation PASS\n",device);
}
int main(void)
{
    setbuf(stdout,NULL);
    resident_test(0x300);resident_test(0x325);
    failures();
    handback_failures();
    panel_test(0x300); panel_test(0x325);
    retrace_test(0x300); retrace_test(0x325);
    const uint16_t ids[]={0x300,0x5300,0x6300,0x310,0x315,0x325,0x5315,0x6325,0x330,0x6330};
    for(unsigned i=0;i<sizeof(ids)/sizeof(*ids);i++)
        for(unsigned bpp=16;bpp<=32;bpp+=16) scenario(ids[i],bpp,true);
    scenario(0x300,8,false); scenario(0x315,8,false);
    fputs("SiS DDX: mode/output discovery, pixels, cursor, DPMS, VT, handback, faults PASS\n",stderr);
    return 0;
}
