/* Whole NV03 DDX lifecycle and register/pixel model. SPDX-License-Identifier: MIT */
#include "riva_ddx_model.h"
static unsigned checks;
#define CHECK(x) do { checks++;if(!(x)){fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);abort();} } while(0)
static struct riva_model chip;
static struct xddx *port;
static struct xddx_services sv;
static struct xddx_pci pci;
static void open_model(unsigned depth)
{
    model_init(&chip,depth);sv=model_services(&chip);pci=model_pci();
    CHECK(!riva_port_open(&pci,&sv,0,0,&port));
}
static void destroy(void)
{ CHECK(!riva_port_destroy(port));port=0;model_fini(&chip); }
static void enter(unsigned depth,bool keep)
{
    struct xddx_layout l={chip.bpp,depth,640};struct xddx_mode m={640,480,0};
    int e=keep?riva_port_attach(port,&l,&m):riva_port_enter(port,&l,&m);
    if(e)fprintf(stderr,"enter depth %u keep %u result %d fault=%s\n",depth,keep,e,riva_port_fault(port));
    CHECK(!e);
}
static void pixels(unsigned depth)
{
    open_model(depth);
    uint8_t cr[256],seq[256],attr[32],dac[768];
    memcpy(cr,chip.cr,256);memcpy(seq,chip.seq,256);memcpy(attr,chip.attr,32);memcpy(dac,chip.dac,768);
    uint32_t config=word(chip.reg+0x100200),pll=word(chip.reg+0x680508);
    enter(depth,true);
    CHECK(riva_port_enter(NULL,NULL,NULL)==-22);
    CHECK(riva_port_attach(NULL,NULL,NULL)==-22);
    riva_port_destroy(NULL);
    struct riva_port_info state;riva_port_info(port,&state);CHECK(state.kept && state.state==XDDX_ACTIVE);
    CHECK(word(chip.reg+0x100200)==config && word(chip.reg+0x680508)==pll);
    CHECK(!memcmp(attr,chip.attr,32) && !memcmp(dac,chip.dac,768));
    /* Access protection/selectors and DDC output are not scanout timing. */
    for(unsigned i=0;i<25;i++)if(i!=0x11)CHECK(cr[i]==chip.cr[i]);
    for(unsigned i=0;i<5;i++)CHECK(seq[i]==chip.seq[i]);
    uint32_t fg=depth==24?0x123456:depth==15?0x1234:0x56;
    CHECK(!riva_port_fill(port,1,2,16,12,fg));
    CHECK(model_pixel(&chip,1,2)==fg);
    CHECK(model_pixel(&chip,16,13)==fg);
    CHECK(!model_pixel(&chip,0,2));
    CHECK(!riva_port_copy(port,1,2,5,6,16,12));
    CHECK(model_pixel(&chip,20,17)==fg);
    for(unsigned k=0;k<4;k++) {
        int sx=k&1?1:5,dx=k&1?5:1,sy=k&2?2:6,dy=k&2?6:2;
        CHECK(!riva_port_copy(port,sx,sy,dx,dy,12,8));
    }
    CHECK(!riva_port_resident_rows(port,1024));chip.height=1024;
    CHECK(!riva_port_fill(port,4,513,9,7,fg));CHECK(model_pixel(&chip,4,513)==fg);
    CHECK(!riva_port_copy(port,4,513,4,30,9,7));CHECK(model_pixel(&chip,4,30)==fg);
    CHECK(riva_port_fill(port,0,1023,2,2,0)==-22);
    CHECK(!riva_port_adjust_frame(port,512));
    uint32_t address=(uint32_t)chip.cr[0x0d]|(uint32_t)chip.cr[0x0c]<<8|
        (uint32_t)(chip.cr[0x19]&31u)<<16|(uint32_t)(chip.cr[0x2d]&0x60u)<<16;
    CHECK(address==512u*chip.pitch/4u);
    CHECK(!riva_port_adjust_frame(port,0));CHECK(!chip.cr[0x0c] && !chip.cr[0x0d]);
    CHECK(!riva_port_resident_rows(port,0));chip.height=480;
    CHECK(riva_port_fill(port,0,513,2,2,0)==-22);
    uint8_t pat[8]={0x81,0x42,0x24,0x18,0xc3,0xa5,0x5a,0xff};
    uint32_t a=depth==24?0x112233:depth==15?0x1234:0x34,b=depth==24?0xaabbcc:depth==15?0x4567:0x67;
    CHECK(!riva_port_pattern(port,32,24,16,16,pat,a,b));
    for(unsigned y=24;y<40;y++)for(unsigned x=32;x<48;x++)
        CHECK(model_pixel(&chip,x,y)==((pat[y&7]>>(7-(x&7)))&1?a:b));
    uint8_t source[512]={0},mask[512]={0};source[0]=1;mask[0]=3;
    CHECK(!riva_port_cursor_colors(port,0x00ff00,0xff0000));
    CHECK(!riva_port_cursor_image(port,source,mask));
    CHECK(word(chip.reg+0xc07800)==0x83e0fc00u);
    CHECK(!riva_port_cursor_move(port,-7,19));
    CHECK(word(chip.reg+0x680300)==0x0013fff9u);
    CHECK(!riva_port_cursor_show(port,true));CHECK(chip.cr[0x31]&1);
    CHECK(!riva_port_cursor_show(port,false));CHECK(!(chip.cr[0x31]&1));
    for(int state=0;state<4;state++) {
        CHECK(!riva_port_dpms(port,state));
        CHECK((chip.cr[0x1a]&0xc0)==(state==1?0x80:state==2?0x40:state==3?0xc0:0));
    }
    CHECK(!riva_port_dpms(port,0));
    CHECK(!riva_port_leave(port));
    CHECK(riva_port_fill(port,0,0,2,2,0)<0);
    struct xddx_layout l={chip.bpp,depth,640};struct xddx_mode m={640,480,0};
    CHECK(!riva_port_enter(port,&l,&m)); /* explicit mode after kept VT */
    CHECK(!riva_port_sync(port));
    fprintf(stderr,"depth=%u mode/2D/cursor/DPMS/VT digest=%016llx\n",depth,(unsigned long long)chip.digest);
    destroy();
}
static void resident_kept_restore(unsigned depth)
{
    open_model(depth);
    uint8_t cr[25];memcpy(cr,chip.cr,sizeof(cr));
    uint8_t extended=chip.cr[0x19],horiz=chip.cr[0x2d],pan=chip.attr[0x13];
    uint32_t config=word(chip.reg+0x100200),pll=word(chip.reg+0x680508);
    enter(depth,true);
    CHECK(!riva_port_resident_rows(port,1024));
    CHECK(!riva_port_adjust_frame(port,512));
    CHECK(chip.cr[0x0c] || chip.cr[0x0d] || (chip.cr[0x19]&31u));
    struct riva_port_info state;riva_port_info(port,&state);CHECK(state.kept);
    CHECK(word(chip.reg+0x100200)==config && word(chip.reg+0x680508)==pll);
    for(unsigned i=0;i<25;i++)if(i!=0x11 && i!=0x0c && i!=0x0d)CHECK(chip.cr[i]==cr[i]);
    unsigned writes=chip.writes;
    CHECK(riva_port_adjust_frame(port,1024)==-22 && chip.writes==writes);
    /* Leave while the resident page is still visible: no prior home or
     * DPMS call may mask a missing saved-scanout restoration. */
    CHECK(!riva_port_leave(port));
    CHECK(!memcmp(cr,chip.cr,sizeof(cr)));
    CHECK(chip.cr[0x19]==extended && chip.cr[0x2d]==horiz && chip.attr[0x13]==pan);
    CHECK(word(chip.reg+0x100200)==config && word(chip.reg+0x680508)==pll);
    destroy();
    fprintf(stderr,"NV03 resident kept restore depth=%u: viewport only, refused row untouched, LeaveVT restores saved scanout PASS\n",depth);
}
static void modes(void)
{
    open_model(24);
    uint32_t old_config=word(chip.reg+0x100200),old_pll=word(chip.reg+0x680508);
    uint8_t oldcr[25],oldseq[5],oldattr[21],olddac[768];
    memcpy(oldcr,chip.cr,25);memcpy(oldseq,chip.seq,5);memcpy(oldattr,chip.attr,21);memcpy(olddac,chip.dac,768);
    enter(24,false);
    struct xddx_layout l={32,24,800};struct xddx_mode m={800,600,60};
    CHECK(!riva_port_enter(port,&l,&m));
    CHECK(word(chip.reg+0x100200)==0x1319);
    struct riva_port_info info;riva_port_info(port,&info);
    CHECK(info.width==800 && info.height==600 && info.pitch==3200 && info.accel && info.cursor);
    CHECK(!riva_port_leave(port));
    CHECK(word(chip.reg+0x100200)==old_config);CHECK(word(chip.reg+0x680508)==old_pll);
    CHECK(!memcmp(oldcr,chip.cr,25));CHECK(!memcmp(oldseq,chip.seq,5));
    CHECK(!memcmp(oldattr,chip.attr,21));CHECK(!memcmp(olddac,chip.dac,768));
    CHECK(!riva_port_enter(port,&l,&m));CHECK(!riva_port_leave(port));
    destroy();
}
static void failures(void)
{
    struct xddx_layout l={32,24,640};struct xddx_mode m={640,480,0};
    for(int cut=0;cut<15;cut++) {
        open_model(24);chip.fail_map=cut;
        CHECK(riva_port_enter(port,&l,&m)<0);
        destroy();
    }
    for(int cut=0;cut<55;cut++) {
        open_model(24);chip.fail_alloc=cut;chip.alloc_calls=0;
        (void)riva_port_enter(port,&l,&m);
        destroy();
    }
    open_model(24);pci.device=0x20;struct xddx *other=0;
    CHECK(riva_port_open(&pci,&sv,0,0,&other)==-16); /* one owner in this namespace */
    destroy();
    model_init(&chip,24);sv=model_services(&chip);pci=model_pci();pci.device=0x20;
    CHECK(riva_port_open(&pci,&sv,0,0,&port)==-19);model_fini(&chip);
    CHECK(riva_port_mode_valid(0x18,&(struct xddx_layout){16,16,640},&m,4096)<0);
    CHECK(riva_port_mode_valid(0x18,&l,&(struct xddx_mode){2048,2048,0},4096)<0);
    open_model(24);chip.dacmask=0x7f;CHECK(riva_port_attach(port,&l,&m)<0);CHECK(chip.dacmask==0x7f && !chip.launches);destroy();
    open_model(24);chip.cr[0x31]|=1;CHECK(riva_port_attach(port,&l,&m)<0);CHECK(!chip.launches);destroy();
    const uint32_t bad_clocks[]={0,0x100,0x701ff,0xffffffffu};
    for(unsigned i=0;i<4;i++) {
        open_model(24);putword(chip.reg+0x680504,bad_clocks[i]);
        CHECK(riva_port_enter(port,&l,&m)<0);CHECK(!chip.launches);destroy();
    }
    for(unsigned frozen=0;frozen<2;frozen++) {
        open_model(24);enter(24,true);chip.hang=true;chip.frozen=frozen;
        unsigned reads=chip.reads,writes=chip.writes;
        CHECK(riva_port_sync(port)==-110);CHECK(chip.reads-reads<=1048576u);
        CHECK(chip.writes==writes);CHECK(riva_port_fill(port,0,0,4,4,0)==-110);
        chip.hang=false;chip.frozen=false;riva_port_fault_clear(port);
        CHECK(!riva_port_sync(port));destroy();
    }
}
static void memory_sizes(void)
{
    const unsigned straps[]={0,1,2,0x20,0x21,0x22,0x20};
    const unsigned kb[]={8192,2048,4096,8192,2048,4096,8192};
    for(unsigned i=0;i<7;i++) {
        open_model(24);chip.ram=kb[i]*1024;
        putword(chip.reg+0x100000,straps[i]);putword(chip.reg,i==6?0x20:0x22);
        enter(24,true);struct riva_port_info info;riva_port_info(port,&info);
        CHECK(info.vram_bytes==chip.ram);
        CHECK(word(chip.reg+0xc00000+0x501*4)==chip.ram-1);
        if(chip.ram<0x800000)CHECK(!word(chip.reg+0xc00000+(0x502+chip.ram/4096)*4));
        destroy();
    }
}
static void expansion(void)
{
    for(unsigned buffered=0;buffered<2;buffered++) {
        open_model(24);if(buffered)chip.fifo_free=32;
        enter(24,true);chip.fifo_free=0xfffc;
        enum { WIDTH=513, STRIDE=68 };
        uint8_t bits[STRIDE*3];for(unsigned i=0;i<sizeof(bits);i++)bits[i]=(uint8_t)(i*71+3);
        CHECK(!riva_port_expand(port,4,10,WIDTH,3,bits,STRIDE,0x123456,0x654321));
        for(unsigned y=0;y<3;y++)for(unsigned x=0;x<WIDTH;x++)
            CHECK(model_pixel(&chip,x+4,y+10)==((bits[y*STRIDE+x/8]>>(7-(x&7)))&1?0x123456:0x654321));
        chip.dead=true;unsigned written=chip.writes;
        CHECK(riva_port_cursor_move(port,3,4)<0);CHECK(chip.writes==written+1);
        written=chip.writes;CHECK(riva_port_cursor_move(port,5,6)<0 && chip.writes==written);
        chip.dead=false;CHECK(!riva_port_cursor_off(port));
        CHECK(riva_port_fault(port)!=NULL);riva_port_fault_clear(port);
        destroy();
    }
}
static void checksum(uint8_t *raw)
{unsigned sum=0;raw[127]=0;for(unsigned i=0;i<127;i++)sum+=raw[i];raw[127]=(uint8_t)(0u-sum);}
static void transition_failures(void)
{
    struct xddx_layout l={32,24,640},wide={32,24,800},bad={16,16,640};
    struct xddx_mode m={640,480,0},big={800,600,0},shorter={640,400,0};
    for(unsigned action=0;action<7;action++) {
        open_model(24);enter(24,action<4 || action==6);
        CHECK(!riva_port_cursor_show(port,true));
        unsigned maps=chip.maps,writes=chip.writes;
        struct riva_port_info before,after;riva_port_info(port,&before);
        /* Refusal precedes any closing of the active generation. */
        CHECK(riva_port_enter(port,&bad,&m)==-22);
        CHECK(riva_port_attach(port,&bad,&m)==-22);
        riva_port_info(port,&after);
        CHECK(after.state==XDDX_ACTIVE && before.kept==after.kept);
        CHECK(chip.maps==maps && chip.writes==writes);
        chip.hang=true;
        int e=0;
        if(action==0)e=riva_port_leave(port);
        else if(action==1)e=riva_port_close(port);
        else if(action==2 || action==4)e=riva_port_enter(port,&wide,&big);
        else if(action==3)e=riva_port_attach(port,&l,&m);
        else if(action==5)e=riva_port_enter(port,&l,&shorter);
        else e=riva_port_destroy(port);
        CHECK(e==-110);
        riva_port_info(port,&after);
        CHECK(after.state==XDDX_ACTIVE && after.width==before.width && after.height==before.height);
        CHECK(after.kept==before.kept && chip.maps==maps && chip.writes==writes);
        CHECK(chip.cr[0x31]&1); /* failed drain must not forget the visible cursor */
        chip.hang=false;riva_port_fault_clear(port);
        CHECK(!riva_port_idle(port));
        if(action==0)CHECK(!riva_port_leave(port));
        else if(action==1)CHECK(!riva_port_close(port));
        else if(action==2 || action==4)CHECK(!riva_port_enter(port,&wide,&big));
        else if(action==3)CHECK(!riva_port_attach(port,&l,&m));
        else if(action==5)CHECK(!riva_port_enter(port,&l,&shorter));
        destroy();
    }
    for(unsigned kept=0;kept<2;kept++)for(unsigned action=0;action<3;action++) {
        open_model(8);
        uint8_t cr[25],dac[768];memcpy(cr,chip.cr,25);memcpy(dac,chip.dac,768);
        uint32_t config=word(chip.reg+0x100200),pll=word(chip.reg+0x680508);
        enter(8,kept);
        CHECK(!riva_port_dpms(port,3));
        uint8_t color[3]={0x12,0x34,0x56};CHECK(!riva_port_palette(port,7,1,color));
        unsigned maps=chip.maps;
        chip.fail_write=10; /* fail part way through saved-state restoration */
        int e;
        if(action==0)e=riva_port_close(port);
        else if(action==1)e=riva_port_leave(port);
        else e=riva_port_destroy(port);
        CHECK(e==-5 && riva_port_fault(port));
        struct riva_port_info info;riva_port_info(port,&info);
        CHECK(info.state==XDDX_ACTIVE && chip.maps==maps);
        riva_port_fault_clear(port);CHECK(!riva_port_idle(port));
        CHECK(!riva_port_close(port));
        CHECK(word(chip.reg+0x100200)==config && word(chip.reg+0x680508)==pll);
        CHECK(!memcmp(cr,chip.cr,25) && !memcmp(dac,chip.dac,768));
        destroy();
    }
    /* Partial palette/DPMS updates also require the full firmware restore. */
    for(unsigned palette=0;palette<2;palette++) {
        open_model(8);uint8_t seq[5],cr[25],dac[768];
        memcpy(seq,chip.seq,5);memcpy(cr,chip.cr,25);memcpy(dac,chip.dac,768);
        enter(8,true);
        chip.fail_write=palette?3:2;
        uint8_t colors[6]={0x12,0x34,0x56,0x78,0x9a,0xbc};
        CHECK((palette?riva_port_palette(port,7,2,colors):riva_port_dpms(port,3))==-5);
        CHECK(memcmp(seq,chip.seq,5) || memcmp(cr,chip.cr,25) || memcmp(dac,chip.dac,768));
        riva_port_fault_clear(port);CHECK(!riva_port_idle(port));
        CHECK(!riva_port_close(port));
        CHECK(!memcmp(seq,chip.seq,5) && !memcmp(cr,chip.cr,25) && !memcmp(dac,chip.dac,768));
        destroy();
    }
}
static void edid(void)
{
    for(unsigned kind=0;kind<4;kind++) {
        open_model(24);chip.ddc_present=true;
        uint8_t *e=chip.edid;
        memset(e,0,1024);memset(e+1,255,6);e[8]=0x4c;e[9]=0x2d;e[18]=1;e[19]=4;
        /* A non-default 960x600 @60 timing: 45 MHz, totals 1200x625. */
        uint8_t *d=e+54;unsigned clock=4500,w=960,h=600,hb=240,vb=25;
        d[0]=(uint8_t)clock;d[1]=(uint8_t)(clock>>8);d[2]=(uint8_t)w;d[3]=(uint8_t)hb;
        d[4]=(uint8_t)((w>>8)<<4|(hb>>8));d[5]=(uint8_t)h;d[6]=(uint8_t)vb;d[7]=(uint8_t)((h>>8)<<4);
        d[8]=32;d[9]=96;d[10]=0x23;d[17]=6;
        if(kind==1) {e[126]=1;uint8_t *ext=e+128;ext[0]=2;ext[1]=3;ext[2]=4;checksum(ext);}
        checksum(e);
        if(kind==2)e[127]^=1;
        if(kind==3)chip.ddc_stuck=true;
        struct xddx_layout l={32,24,kind<2?960:640};
        struct xddx_mode m={kind<2?960:640,kind<2?600:480,0};
        int result=riva_port_enter(port,&l,&m);
        if(result)fprintf(stderr,"EDID kind=%u bytes=%u result=%d fault=%s\n",kind,chip.edid_reads,result,riva_port_fault(port));
        CHECK(!result);
        if(kind<2) {
            CHECK(chip.edid_reads>=128u*(kind==1?2:1));
            CHECK(word(chip.reg+0x100200)==0x131e);
        }
        destroy();
    }
}
static void failed_start_recovery(void)
{
    struct xddx_layout l={32,24,640},wide={32,24,800};
    struct xddx_mode m={640,480,0},big={800,600,0};
    for(unsigned action=0;action<5;action++) {
        open_model(24);
        uint8_t cr[25],seq[5],dac[768];
        memcpy(cr,chip.cr,25);memcpy(seq,chip.seq,5);memcpy(dac,chip.dac,768);
        uint32_t config=word(chip.reg+0x100200),pll=word(chip.reg+0x680508);
        /* Second PFIFO table store: mode loading has started, but the kept
         * ScreenInit has not installed its CloseScreen wrapper yet. */
        chip.fail_write_at=0x3200;
        CHECK(riva_port_attach(port,&l,&m)==-5);
        CHECK(!chip.fail_write_at && chip.maps);
        unsigned maps=chip.maps,allocs=chip.allocs,writes=chip.writes;
        chip.hang=true;
        int e=action==0?riva_port_destroy(port):action==1?riva_port_close(port):
            action==2?riva_port_enter(port,&l,&m):action==3?riva_port_enter(port,&wide,&big):
            riva_port_attach(port,&l,&m);
        CHECK(e==-110);
        CHECK(chip.maps==maps && chip.allocs==allocs && chip.writes==writes);
        struct riva_port_info info;riva_port_info(port,&info);
        CHECK(info.state==XDDX_CLOSED); /* incomplete owner offers no drawing */
        CHECK(riva_port_fill(port,0,0,4,4,1)<0);
        chip.hang=false;
        chip.fail_write=10;
        CHECK(riva_port_close(port)==-5); /* mid-restoration retry retains VT */
        CHECK(chip.maps==maps && chip.allocs==allocs);
        CHECK(!riva_port_close(port));
        CHECK(!chip.maps);
        CHECK(riva_port_idle(port)==-5); /* closed generation has no MMIO aliases */
        riva_port_fault_clear(port);
        CHECK(word(chip.reg+0x100200)==config && word(chip.reg+0x680508)==pll);
        CHECK(!memcmp(cr,chip.cr,25) && !memcmp(seq,chip.seq,5) && !memcmp(dac,chip.dac,768));
        CHECK(!riva_port_enter(port,action==3?&wide:&l,action==3?&big:&m));
        CHECK(!riva_port_leave(port));
        CHECK(word(chip.reg+0x100200)==config && word(chip.reg+0x680508)==pll);
        destroy();
    }
    /* A direct retry must recover before a new ScreenInit can replace the
     * snapshot, including when the requested layout needs another slot. */
    for(unsigned action=0;action<5;action++) {
        open_model(24);
        uint8_t cr[25],seq[5],dac[768];
        memcpy(cr,chip.cr,25);memcpy(seq,chip.seq,5);memcpy(dac,chip.dac,768);
        uint32_t config=word(chip.reg+0x100200),pll=word(chip.reg+0x680508);
        chip.fail_write_at=0x3200;
        CHECK(riva_port_attach(port,&l,&m)==-5);
        int e=action==0?riva_port_destroy(port):action==1?riva_port_close(port):
            action==2?riva_port_enter(port,&l,&m):action==3?riva_port_enter(port,&wide,&big):
            riva_port_attach(port,&l,&m);
        CHECK(!e);
        if(action==0) {port=0;CHECK(!chip.maps && !chip.allocs);}
        else {CHECK(!riva_port_destroy(port));port=0;}
        CHECK(word(chip.reg+0x100200)==config && word(chip.reg+0x680508)==pll);
        CHECK(!memcmp(cr,chip.cr,25) && !memcmp(seq,chip.seq,5) && !memcmp(dac,chip.dac,768));
        model_fini(&chip);
    }
    open_model(24);chip.fail_write_at=0x3200;
    CHECK(riva_port_attach(port,&l,&m)==-5);
    riva_port_fault_clear(port);CHECK(!riva_port_idle(port));
    unsigned maps=chip.maps;
    CHECK(!riva_port_restore_failed(port));
    CHECK(chip.maps==maps); /* production does a final idle proof before release */
    CHECK(!riva_port_idle(port));
    destroy();
}
static void scan_modes(void)
{
    open_model(24);
    struct xddx_layout low={32,24,320};struct xddx_mode low_clock={320,240,60};
    CHECK(riva_port_enter(port,&low,&low_clock)==-5);
    CHECK(!strcmp(riva_port_fault(port),"pixel_clock_invalid"));
    CHECK(!chip.launches);
    destroy();
    /* xf86ModeVRefresh applies scan flags as well as clock/total ratios. */
    open_model(24);
    struct xddx_layout small={32,24,416};struct xddx_mode double_scan={400,300,60};
    CHECK(!riva_port_enter(port,&small,&double_scan));
    CHECK(chip.cr[9]&0x80);
    destroy();
    open_model(24);
    struct xddx_layout large={32,24,1024};struct xddx_mode interlace={1024,768,87};
    CHECK(!riva_port_enter(port,&large,&interlace));
    CHECK(chip.cr[0x39]!=0xff);
    destroy();
    /* The first descriptor is ordinary interlace; the second is a CEA
     * field-height descriptor. A stereo variant must not become a mode. */
    for(unsigned kind=0;kind<3;kind++) {
        open_model(24);chip.ddc_present=true;
        uint8_t *e=chip.edid,*d=e+54;
        memset(e,0,1024);memset(e+1,255,6);e[8]=0x4c;e[9]=0x2d;e[18]=1;e[19]=4;
        unsigned w=kind==1?1440:960,h=kind==1?240:600;
        unsigned hb=kind==1?276:240,vb=kind==1?22:25,clock=kind==1?2700:4500;
        d[0]=(uint8_t)clock;d[1]=(uint8_t)(clock>>8);d[2]=(uint8_t)w;d[3]=(uint8_t)hb;
        d[4]=(uint8_t)((w>>8)<<4|(hb>>8));d[5]=(uint8_t)h;d[6]=(uint8_t)vb;d[7]=(uint8_t)((h>>8)<<4);
        d[8]=kind==1?16:32;d[9]=kind==1?62:96;d[10]=0x33;
        d[17]=kind==2?0x3e:0x9e;checksum(e);
        struct xddx_layout l={32,24,kind==1?1440:960};
        struct xddx_mode m={w,kind==1?480:600,kind==0?120:60};
        int result=riva_port_enter(port,&l,&m);
        if(kind==2) { CHECK(result==-22);CHECK(!chip.launches); }
        else {
            CHECK(!result);CHECK(chip.cr[0x39]!=0xff);
            struct riva_port_info info;riva_port_info(port,&info);
            CHECK(info.width==w && info.height==m.height);
        }
        destroy();
    }
}
int main(void)
{
    pixels(8);pixels(15);pixels(24);
    resident_kept_restore(8);resident_kept_restore(15);resident_kept_restore(24);
    modes();failures();edid();memory_sizes();expansion();transition_failures();failed_start_recovery();scan_modes();
    fprintf(stderr,"Riva DDX: %u checks PASS\n",checks);return 0;
}
