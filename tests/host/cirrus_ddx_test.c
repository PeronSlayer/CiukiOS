/* Full DDX host behavior, including GD5446 QEMU replay. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86DDC.h"
#include "xf86Modes.h"
#include "cirrus_ddx_model.h"
#define CHECK(x) do { if(!(x)){fprintf(stderr,"FAIL line %u: %s (last log: %s)\n",__LINE__,#x,c.log);abort();} }while(0)
static struct cir_model c;
static struct xddx_services sv;
static struct xddx *port;
static void start(unsigned device,bool mmio)
{
    cm_init(&c,device);sv=cm_services(&c);struct xddx_pci p=cm_pci(device,mmio);
    static const struct xddx_option options[]={{"HWcursor","true"}};
    CHECK(cirrus_port_open(&p,&sv,options,1,&port)==0);
}
static void finish(void)
{
    cirrus_port_destroy(port);port=NULL;
    CHECK(c.live==0);
    for(unsigned i=0;i<3;i++)CHECK(c.maps[i]==c.unmaps[i]);
    CHECK(!c.bad);free(c.vram);
}
static void replay(bool mmio,unsigned bpp,unsigned width,unsigned height)
{
    start(0xb8,mmio);
    struct xddx_layout l={bpp,bpp==24?24:bpp,width};struct xddx_mode m={width,height,60};
    CHECK(cirrus_port_enter(port,&l,&m)==0);
    struct cirrus_info info;cirrus_port_info(port,&info);
    CHECK(info.state==XDDX_ACTIVE && info.video_ram_kb==4096);
    CHECK(info.pitch_bytes==width*bpp/8 && info.width==width && info.height==height && info.accel && info.hw_cursor);
    CHECK((c.sr[7]&0x0e)==(bpp==8?0:bpp==16?6:4));
    CHECK(cirrus_port_fill(port,3,4,16,8,0x123456)==0);
    CHECK(cirrus_port_sync(port)==0);
    unsigned bytes=bpp/8,pitch=width*bytes;
    for(unsigned y=4;y<12;y++)for(unsigned x=3;x<19;x++)for(unsigned b=0;b<bytes;b++)
        CHECK(c.vram[y*pitch+x*bytes+b]==(uint8_t)(0x123456u>>(8*b)));
    CHECK(cirrus_port_copy(port,3,4,7,6,16,8)==0);
    CHECK(cirrus_port_sync(port)==0);
    for(unsigned y=6;y<14;y++)for(unsigned x=7;x<23;x++)for(unsigned b=0;b<bytes;b++)
        CHECK(c.vram[y*pitch+x*bytes+b]==(uint8_t)(0x123456u>>(8*b)));
    uint8_t src[512],mask[512];memset(src,0x55,sizeof(src));memset(mask,0xff,sizeof(mask));
    CHECK(cirrus_port_cursor_image(port,src,mask)==0);
    CHECK(cirrus_port_cursor_colors(port,0,0xffffff)==0);
    CHECK(cirrus_port_cursor_move(port,123,89)==0);
    CHECK(c.cursor_x==123 && c.cursor_y==89);
    CHECK(cirrus_port_cursor_show(port,true)==0 && (c.sr[0x12]&1));
    CHECK(cirrus_port_cursor_show(port,false)==0 && !(c.sr[0x12]&1));
    for(int power=0;power<4;power++){
        CHECK(cirrus_port_dpms(port,power)==0);
        CHECK((c.sr[1]&0x20)==(power?0x20:0) && (c.gr[0x0e]&6)==(unsigned)power*2);
    }
    CHECK(cirrus_port_leave(port)==0);
    CHECK(c.sr[7]==1 && c.cr[0x13]==80 && c.cr[1]==79);
    CHECK(cirrus_port_enter(port,&l,&m)==0);
    CHECK(cirrus_port_fill(port,0,0,2,2,0x42)==0);
    fprintf(stderr,"%s %s %u-bpp: commands=%u digest=%016llx\n",width==640?"GD5446":"GD5446-boot1024",mmio?"MMIO":"PIO",bpp,c.starts,(unsigned long long)c.digest);
    finish();
}
static void failures(void)
{
    struct xddx_layout l={16,16,640};struct xddx_mode m={640,480,60};
    start(0xb8,false);
    CHECK(cirrus_port_enter(port,&l,&m)==0);
    c.hang=true;uint64_t before=c.now;
    CHECK(cirrus_port_sync(port)==-110);
    CHECK(cirrus_port_fault(port)!=NULL && c.now-before<1000000);
    unsigned starts=c.starts;
    CHECK(cirrus_port_fill(port,0,0,1,1,1)<0 && c.starts==starts);
    c.hang=false;finish();
    start(0xb8,false);CHECK(cirrus_port_enter(port,&l,&m)==0);
    c.hang=true;c.freeze_clock=true;c.status_reads=0;
    CHECK(cirrus_port_sync(port)==-110 && c.status_reads<=1048578u);
    CHECK(c.status_reads>0);c.hang=false;c.freeze_clock=false;finish();
    for(unsigned fail=1;fail<=4;fail++){
        start(0xb8,true);c.fail_map=fail;
        CHECK(cirrus_port_enter(port,&l,&m)<0);finish();
    }
    start(0xb8,false);struct xddx_layout bad={32,24,640};
    unsigned writes=c.writes;CHECK(cirrus_port_enter(port,&bad,&m)<0);CHECK(c.writes==writes);finish();
    /* xf86Mode.c 1366-1372 (fx-intelops round 6, R5-3): a virtual width
     * outside the accelerated pitch list (alp_driver.c GetAccelPitchValues)
     * is rounded up to xInc (648), then to the first list member holding
     * it (768); the CRTC offset is the DDX's pitch, which the port reports. */
    start(0xb8,false);l.pitch_pixels=641;
    CHECK(cirrus_port_enter(port,&l,&m)==0);
    {struct cirrus_info info;cirrus_port_info(port,&info);CHECK(info.pitch_bytes==768u*2u && c.cr[0x13]==192);}
    finish();
}
static void kept(void)
{
    start(0xb8,false);
    struct xddx_layout l={8,8,640};struct xddx_mode m={640,480,60};
    CHECK(cirrus_port_attach(port,&l,&m)==0);
    struct cirrus_info info;cirrus_port_info(port,&info);CHECK(info.scanout_kept);
    CHECK(c.sr[7]==1 && c.cr[0x13]==80 && c.cr[1]==79);
    CHECK(cirrus_port_leave(port)==0);CHECK(cirrus_port_attach(port,&l,&m)==0);
    CHECK(cirrus_port_enter(port,&l,&m)==0);cirrus_port_info(port,&info);CHECK(!info.scanout_kept);
    finish();
    start(0xb8,false);c.cr[0x13]=81;CHECK(cirrus_port_attach(port,&l,&m)<0);finish();
}
static void families(void)
{
    static const unsigned ids[]={0x38,0x40,0x4c,0xa0,0xa4,0xa8,0xac,0xbc,0xd0,0xd4,0xd5,0xd6};
    struct xddx_layout l={16,16,640};struct xddx_mode m={640,480,60};
    for(unsigned i=0;i<sizeof(ids)/sizeof(ids[0]);i++){
        start(ids[i],ids[i]>=0xd0);
        CHECK(cirrus_port_enter(port,&l,&m)==0);
        struct cirrus_info info;cirrus_port_info(port,&info);
        CHECK(info.width==640 && info.height==480 && info.pitch_bytes==1280 && info.accel);
        CHECK(cirrus_port_fill(port,10,12,15,16,0x1234)==0);
        CHECK(cirrus_port_copy(port,10,12,40,40,15,16)==0);
        CHECK(c.vram[40*1280+40*2]==0x34 && c.vram[40*1280+40*2+1]==0x12);
        uint8_t expected[64];for(unsigned j=0;j<64;j++)expected[j]=c.vram[j]=(uint8_t)(j*7);
        memmove(expected+6,expected,50);CHECK(cirrus_port_copy(port,0,0,3,0,25,1)==0);
        CHECK(!memcmp(expected,c.vram,64));
        for(int power=0;power<4;power++)CHECK(cirrus_port_dpms(port,power)==0);
        if(ids[i]>=0xd0){
            uint8_t source[512],mask[512];memset(source,0x55,sizeof(source));memset(mask,255,sizeof(mask));
            CHECK(!cirrus_port_cursor_image(port,source,mask));CHECK(c.host_count==512);
            for(unsigned j=0;j<512;j++)CHECK(c.host_words[j]==(j<256?0:(j&3)<2?0x55555555u:~0u));
            CHECK(!cirrus_port_cursor_colors(port,0x123456,0xabcdef));
            CHECK(!cirrus_port_cursor_move(port,123,45));
            CHECK(c.regs[0xe0]==123 && c.regs[0xe2]==45);
            CHECK(!cirrus_port_cursor_show(port,true) && (c.regs[0xe6]&1));
            CHECK(!cirrus_port_cursor_show(port,false) && !(c.regs[0xe6]&1));
        }
        CHECK(cirrus_port_leave(port)==0);CHECK(cirrus_port_enter(port,&l,&m)==0);
        if(ids[i]>=0xd0){
            uint8_t source[512]={0},mask[512]={0};
            c.hang=true;CHECK(cirrus_port_cursor_image(port,source,mask)==-110);
            CHECK(c.host_count==512);c.hang=false;
        }
        finish();
    }
}
static void panel_and_small_cursor(void)
{
    start(0x38,false);c.cr[0x2c]=0xc0;c.cr[9]=4;
    struct xddx_layout l={16,16,640};struct xddx_mode m={640,480,60};
    CHECK(!cirrus_port_enter(port,&l,&m));struct cirrus_info info;cirrus_port_info(port,&info);
    CHECK(info.lcd_width==800 && info.lcd_height==600);finish();
    start(0xa0,false);c.sr[0x0f]=8;l=(struct xddx_layout){8,8,640};
    CHECK(!cirrus_port_enter(port,&l,&m));cirrus_port_info(port,&info);
    CHECK(info.cursor_width==32 && info.cursor_height==32 && info.video_ram_kb==512);
    uint8_t source[512],mask[512];memset(source,0x55,512);memset(mask,255,512);
    CHECK(!cirrus_port_cursor_image(port,source,mask));CHECK(c.vram[info.cursor_offset]==0xaa);
    CHECK(c.vram[info.cursor_offset+128]==255);CHECK(!cirrus_port_cursor_move(port,-2,-1));finish();
}
static uint8_t edid[128];
static Bool edid_address(I2CDevPtr dev,I2CSlaveAddr address){(void)dev;return address==0xa0;}
static void edid_stop(I2CDevPtr dev){(void)dev;}
static Bool edid_read(I2CDevPtr dev,I2CByte *write,int nw,I2CByte *read,int nr)
{
    if(dev->SlaveAddr!=0xa0 || nw!=1 || write[0] || nr!=128)return FALSE;
    memcpy(read,edid,128);return TRUE;
}
static void monitor(void)
{
    start(0xb8,false);struct xddx_layout l={16,16,640};struct xddx_mode m={640,480,60};
    CHECK(cirrus_port_enter(port,&l,&m)==0);
    XF86VideoAdaptorPtr *adaptors=(void *)(uintptr_t)1;
    CHECK(xf86XVListGenericAdaptors(xddx_current->current->scrn,&adaptors)==0 && adaptors==NULL);
    /* Valid EDID 1.3: established VGA 640x480@60 and explicit safe ranges.
     * DDC transport, checksum, parsing, mode enumeration and server
     * monitor constraints all run from the imported 1.7.7 modules. */
    memset(edid,0,sizeof(edid));for(unsigned i=1;i<7;i++)edid[i]=255;
    edid[8]=0x4c;edid[9]=0x2d;edid[18]=1;edid[19]=3;edid[20]=0x80;edid[21]=30;edid[22]=23;edid[35]=0x20;
    edid[57]=0xfd;edid[59]=50;edid[60]=75;edid[61]=30;edid[62]=70;edid[63]=8;
    for(unsigned i=38;i<54;i+=2){edid[i]=1;edid[i+1]=1;}
    unsigned sum=0;for(unsigned i=0;i<127;i++)sum+=edid[i];edid[127]=(uint8_t)(0u-sum);
    I2CBusPtr bus=xf86CreateI2CBusRec();CHECK(bus!=NULL);
    bus->BusName="host EDID";bus->scrnIndex=0;bus->I2CWriteRead=edid_read;bus->I2CAddress=edid_address;bus->I2CStop=edid_stop;
    CHECK(xf86I2CBusInit(bus));
    xf86MonPtr mon=xf86DoEDID_DDC2(0,bus);CHECK(mon && mon->ver.version==1 && mon->ver.revision==3);
    DisplayModePtr modes=xf86DDCGetModes(0,mon);CHECK(modes && modes->HDisplay==640 && modes->VDisplay==480);
    ScrnInfoPtr scrn=xddx_current->current->scrn;
    /* Test an independent monitor record: the live mode list is circular. */
    MonRec monitor={0};MonPtr old=scrn->monitor;scrn->monitor=&monitor;
    CHECK(xf86SetDDCproperties(scrn,mon));CHECK(monitor.nHsync && monitor.nVrefresh && monitor.maxPixClock==80000);
    extern Bool xddx_monitor_mode_allowed(ScrnInfoPtr,DisplayModePtr);
    CHECK(xddx_monitor_mode_allowed(scrn,modes));
    DisplayModeRec fast=*modes;fast.Clock=200000;CHECK(!xddx_monitor_mode_allowed(scrn,&fast));
    scrn->monitor=old;
    edid[127]^=1;CHECK(!xf86DoEDID_DDC2(0,bus));
    xf86DestroyI2CBusRec(bus,TRUE,TRUE);
    finish();
}
static void resident_frames(void)
{
    start(0xb8,false);struct xddx_layout l={16,16,640};struct xddx_mode m={640,480,60};
    CHECK(!cirrus_port_enter(port,&l,&m));
    CHECK(cirrus_port_fill(port,0,512,8,4,0x55aa)==-22);
    CHECK(!cirrus_port_resident_rows(port,1536));
    CHECK(!cirrus_port_fill(port,0,512,8,4,0x55aa));
    CHECK(c.vram[514*1280+6]==0xaa && c.vram[514*1280+7]==0x55);
    CHECK(!cirrus_port_copy(port,0,512,0,0,8,4));
    CHECK(c.vram[2*1280+6]==0xaa && c.vram[2*1280+7]==0x55);
    CHECK(cirrus_port_fill(port,0,1535,8,2,0)==-22);
    CHECK(!cirrus_port_adjust_frame(port,512));
    unsigned base=(512u*1280u)/4u;
    CHECK(c.cr[0xc]==((base>>8)&255) && c.cr[0xd]==(base&255));
    CHECK((c.cr[0x1b]&0x0d)==((base>>16)&1u | (base>>15)&0x0cu));
    cirrus_port_home(port);CHECK(!c.cr[0xc] && !c.cr[0xd] && !(c.cr[0x1b]&0x0d) && !(c.cr[0x1d]&0x80));
    CHECK(!cirrus_port_wait_vblank(port));
    CHECK(!cirrus_port_resident_rows(port,0));CHECK(cirrus_port_adjust_frame(port,512)==-22);
    finish();
}
int main(void)
{
    static const unsigned ids[]={0x38,0x40,0x4c,0xa0,0xa4,0xa8,0xac,0xb8,0xbc,0xd0,0xd4,0xd5,0xd6};
    for(unsigned i=0;i<sizeof(ids)/sizeof(ids[0]);i++)CHECK(cirrus_port_device(0x1013,(uint16_t)ids[i]));
    CHECK(!cirrus_port_device(0x1013,0xb0));CHECK(!cirrus_port_device(0x5333,0xb8));
    for(unsigned mmio=0;mmio<2;mmio++)for(unsigned bpp=8;bpp<=24;bpp+=8)replay(mmio!=0,bpp,640,480);
    replay(false,24,1024,768);replay(true,24,1024,768);
    kept();failures();families();panel_and_small_cursor();monitor();resident_frames();
    fprintf(stderr,"Cirrus DDX model: PASS\n");return 0;
}
