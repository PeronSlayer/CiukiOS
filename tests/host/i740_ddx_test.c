/* The real upstream DDX on an independent register model. MIT. */
#include "config.h"
#include "xddx.h"
#include "xf86fbman.h"
#include "i740.h"
#include "i740_ddx_model.h"
#include <ciuki/swdib.h>
static unsigned checks;
#define CHECK(x) do {checks++;if(!(x)){fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);abort();}}while(0)
static void drain_and_destroy(struct i740_model *c,struct xddx *p)
{
    c->hang=c->dead=false;c->fail_map=c->fail_alloc=c->fail_write=-1;
    i740_port_fault_clear(p);
    CHECK(!i740_port_destroy(p));model_fini(c);
}
static void modes_and_pixels(unsigned bpp,unsigned depth,uint16_t vendor,uint16_t device)
{
    struct i740_model c;model_init(&c,bpp);
    struct xddx_services sv=model_services(&c);struct xddx_pci pci=model_pci(vendor,device);
    struct xddx *p=NULL;CHECK(!i740_port_open(&pci,&sv,NULL,0,&p));
    struct xddx_layout l={bpp,depth,640};struct xddx_mode m={640,480,60};
    int e=i740_port_enter(p,&l,&m);
    if(e)fprintf(stderr,"enter %u/%u: %d %s\n",bpp,depth,e,i740_port_fault(p));
    CHECK(!e);
    if(bpp==32)CHECK(i740_port_fill(p,1,2,16,12,0x123456)==-95);
    else {
        size_t bytes=(size_t)c.pitch*c.height;
        uint8_t *reference=calloc(1,bytes);CHECK(reference);
        struct fb_device ref={.present=true,.mapped=reference,.size=(uint32_t)bytes,
            .width=c.width,.height=c.height,.pitch=c.pitch,.bpp=(uint8_t)bpp};
        uint32_t color=bpp==24?0x123456:depth==15?0x1234:depth==16?0x5678:0x56;
        CHECK(!i740_port_fill(p,1,2,16,12,color));
        struct fb_rect r={1,2,16,12};swdib_fill(&ref,&r,color);CHECK(!memcmp(reference,c.frame,bytes));
        CHECK(model_pixel(&c,1,2)==color && model_pixel(&c,16,13)==color && !model_pixel(&c,0,2));
        CHECK(!i740_port_copy(p,1,2,5,6,16,12));swdib_copy(&ref,&r,5,6);
        CHECK(!memcmp(reference,c.frame,bytes) && model_pixel(&c,20,17)==color);
        for(unsigned k=0;k<4;k++) {
            unsigned sx=k&1?1:5,dx=k&1?5:1,sy=k&2?2:6,dy=k&2?6:2;
            r=(struct fb_rect){(int)sx,(int)sy,12,8};
            CHECK(!i740_port_copy(p,(int)sx,(int)sy,(int)dx,(int)dy,12,8));
            swdib_copy(&ref,&r,(int)dx,(int)dy);CHECK(!memcmp(reference,c.frame,bytes));
        }
        uint8_t pattern[8]={0x81,0x42,0x24,0x18,0xa5,0x5a,0xff,0};
        CHECK(!i740_port_pattern(p,32,24,16,16,pattern,color,0));
        r=(struct fb_rect){32,24,16,16};swdib_pattern(&ref,&r,pattern,color,0);CHECK(!memcmp(reference,c.frame,bytes));
        for(unsigned y=24;y<40;y++)for(unsigned x=32;x<48;x++)
            CHECK(model_pixel(&c,x,y)==(pattern[y&7]&(0x80u>>(x&7))?color:0));
        CHECK(!i740_port_pattern(p,32,24,16,16,pattern,color,UINT32_MAX));
        swdib_pattern(&ref,&r,pattern,color,UINT32_MAX);CHECK(!memcmp(reference,c.frame,bytes));
        uint8_t bits[16]={0};unsigned writes=c.writes;
        CHECK(i740_port_expand(p,0,0,8,4,bits,4,color,0)==-95);CHECK(c.writes==writes);
        CHECK(i740_port_fill(p,-1,0,2,2,color)<0);
        free(reference);
    }
    uint8_t source[512]={0},mask[512]={0};source[0]=0x80;mask[0]=0xc0;
    CHECK(!i740_port_cursor_image(p,source,mask));
    CHECK(!i740_port_cursor_colors(p,0xff00,0xff0000));
    CHECK(!i740_port_cursor_move(p,-7,19));
    CHECK(!i740_port_cursor_show(p,true));CHECK(c.xr[0x80]&0x10);
    CHECK(!xddx_cursor_use(p,0,0));
    CHECK(!i740_port_cursor_show(p,false));CHECK(!(c.xr[0x80]&0x10));
    I740Ptr chip=I740PTR(p->current->scrn);unsigned saved_start=chip->CursorStart;
    chip->CursorStart=4u*1024u*1024u;unsigned cursor_writes=c.writes;
    CHECK(!(i740_port_capabilities(p)&2));
    CHECK(i740_port_cursor_image(p,source,mask)==-95 && i740_port_cursor_show(p,true)==-95);
    CHECK(c.writes==cursor_writes);chip->CursorStart=saved_start;
    for(int mode=0;mode<4;mode++) {
        CHECK(!i740_port_dpms(p,mode));
        CHECK((c.xr[0x61]&10)==(mode==1?2:mode==2?8:mode==3?10:0));
    }
    CHECK(!i740_port_leave(p));CHECK(i740_port_fill(p,0,0,1,1,0)<0);
    CHECK(!i740_port_enter(p,&l,&m));CHECK(!i740_port_close(p));
    CHECK(!i740_port_destroy(p));model_fini(&c);
    printf("i740 %04x:%04x %u/%u mode/pixels/cursor/DPMS/VT PASS\n",vendor,device,bpp,depth);
}
static void attachment_and_reservations(void)
{
    struct i740_model c;model_init(&c,16);
    c.cr[1]=79;c.cr[0x12]=0xdf;c.cr[0x31]=1;c.cr[0x13]=(uint8_t)(c.pitch/8);
    c.cr[0x41]=(uint8_t)(c.pitch/8>>8);c.xr[0x81]=5;c.xr[0x20]=0x10;
    uint8_t cr[256],seq[256],dac[768];memcpy(cr,c.cr,256);memcpy(seq,c.seq,256);memcpy(dac,c.dac,768);
    struct xddx_services sv=model_services(&c);struct xddx_pci pci=model_pci(0x8086,0x7800);
    struct xddx *p=NULL;CHECK(!i740_port_open(&pci,&sv,NULL,0,&p));
    struct xddx_layout l={16,16,640};struct xddx_mode m={640,480,0};
    CHECK(!i740_port_attach(p,&l,&m));
    CHECK(!i740_port_destroy(NULL)); /* free(NULL) must not drop the keep flag */
    CHECK(p->driver->scanout_kept());
    CHECK(!memcmp(cr,c.cr,256) && !memcmp(seq,c.seq,256) && !memcmp(dac,c.dac,768));
    CHECK(!i740_port_cursor_colors(p,0x129834,0xabcdef));
    CHECK(c.cursor_dac[12]==(0x12>>2) && c.cursor_dac[13]==(0x98>>2) && c.cursor_dac[14]==(0x34>>2));
    ScreenPtr screen=&p->current->screen;
    unsigned live=c.allocs;FBAreaPtr a=xf86AllocateOffscreenArea(screen,16,3,8,NULL,NULL,NULL);
    CHECK(a && a->box.y1>=p->current->scrn->virtualY && a->box.x1==0);
    FBAreaPtr b=xf86AllocateOffscreenArea(screen,16,2,0,NULL,NULL,NULL);
    CHECK(b && b->box.y1>=a->box.y2);
    CHECK(!xf86ResizeOffscreenArea(a,16,6)); /* next pinned reservation cannot move */
    CHECK(!xf86AllocateOffscreenArea(screen,641,1,0,NULL,NULL,NULL));
    CHECK(!xf86AllocateOffscreenArea(screen,1,-1,0,NULL,NULL,NULL));
    xf86FreeOffscreenArea(b);CHECK(xf86ResizeOffscreenArea(a,16,6));
    int w=0,h=0;CHECK(xf86QueryLargestOffscreenArea(screen,&w,&h,0,0,0) && w==640 && h>0);
    xf86FreeOffscreenArea(a);CHECK(c.allocs==live);
    c.fail_alloc=0;c.alloc_calls=0;CHECK(!xf86AllocateOffscreenArea(screen,8,1,0,NULL,NULL,NULL));
    c.fail_alloc=1;c.alloc_calls=0;CHECK(!xf86AllocateOffscreenArea(screen,8,1,0,NULL,NULL,NULL));
    CHECK(c.allocs==live);c.fail_alloc=-1;
    CHECK(!i740_port_leave(p));CHECK(i740_port_idle(p)==-22);
    unsigned reads=c.reads;CHECK(i740_port_fill(p,0,0,1,1,0)<0);CHECK(c.reads==reads);
    CHECK(!i740_port_enter(p,&l,&m));
    CHECK(!i740_port_close(p));
    /* A new generation must return every cursor, video and pattern cache
     * allocation; persistent screen configuration remains stable. */
    live=c.allocs;
    for(unsigned cycle=0;cycle<4;cycle++) {
        CHECK(!i740_port_enter(p,&l,&m));CHECK(!i740_port_close(p));
        if(c.allocs!=live)fprintf(stderr,"generation %u: allocations %u, baseline %u\n",cycle,c.allocs,live);
        CHECK(c.allocs==live);
    }
    drain_and_destroy(&c,p);

    model_init(&c,16);sv=model_services(&c);CHECK(!i740_port_open(&pci,&sv,NULL,0,&p));
    CHECK(i740_port_attach(p,&l,&m)<0); /* absent/mismatching boot geometry */
    drain_and_destroy(&c,p);
    puts("i740: preserved boot scanout, pinned offscreen areas, bounds, allocation rollback and generation balance PASS");
}
static void failures(void)
{
    const struct xddx_layout l={16,16,640};const struct xddx_mode m={640,480,60};
    const struct xddx_pci pci=model_pci(0x8086,0x7800);
    for(int cut=0;cut<120;cut++) {
        struct i740_model c;model_init(&c,16);struct xddx_services sv=model_services(&c);
        c.fail_alloc=cut;struct xddx *p=NULL;
        int e=i740_port_open(&pci,&sv,NULL,0,&p);
        if(!e){(void)i740_port_enter(p,&l,&m);drain_and_destroy(&c,p);}
        else {CHECK(!p);model_fini(&c);}
    }
    for(int cut=0;cut<5;cut++) {
        struct i740_model c;model_init(&c,16);struct xddx_services sv=model_services(&c);struct xddx *p=NULL;
        CHECK(!i740_port_open(&pci,&sv,NULL,0,&p));c.fail_map=cut;
        CHECK(i740_port_enter(p,&l,&m)<0);drain_and_destroy(&c,p);
    }
    for(unsigned frozen=0;frozen<2;frozen++) {
        struct i740_model c;model_init(&c,16);struct xddx_services sv=model_services(&c);struct xddx *p=NULL;
        CHECK(!i740_port_open(&pci,&sv,NULL,0,&p));CHECK(!i740_port_enter(p,&l,&m));
        c.hang=true;c.frozen=frozen!=0;unsigned reads=c.reads,launches=c.launches,maps=c.maps;
        CHECK(i740_port_fill(p,0,0,4,4,0x1234)==-110);
        CHECK(c.reads-reads<=262144 && c.launches==launches && p->engine_timeouts);
        CHECK(i740_port_destroy(p)<0 && c.maps==maps); /* failure retains authority */
        CHECK(i740_port_enter(p,&l,&m)<0);
        c.hang=false;i740_port_fault_clear(p);CHECK(!i740_port_idle(p));drain_and_destroy(&c,p);
    }
    for(int cut=0;cut<12;cut++) {
        struct i740_model c;model_init(&c,16);struct xddx_services sv=model_services(&c);struct xddx *p=NULL;
        CHECK(!i740_port_open(&pci,&sv,NULL,0,&p));CHECK(!i740_port_enter(p,&l,&m));
        c.fail_write=cut;unsigned launches=c.launches,maps=c.maps;
        CHECK(i740_port_fill(p,0,0,4,4,0x1234)<0 && c.launches==launches);
        CHECK(i740_port_destroy(p)<0 && c.maps==maps);
        c.fail_write=-1;i740_port_fault_clear(p);
        if(c.fifo_count)CHECK(i740_port_idle(p)<0); /* partial packet is no idle proof */
        c.fifo_count=0; /* model external drain; never replay the original rectangle */
        i740_port_fault_clear(p);CHECK(!i740_port_idle(p));drain_and_destroy(&c,p);
    }
    struct i740_model c;model_init(&c,16);struct xddx_services sv=model_services(&c);
    struct xddx_pci invalid=pci;invalid.device=0x7121;struct xddx *p=NULL;
    CHECK(i740_port_open(&invalid,&sv,NULL,0,&p)==-19 && !p && !c.allocs);
    model_fini(&c);
    puts("i740: allocation/map cuts, moving/frozen engine, partial packets, guard retention and unsupported PCI refusal PASS");
}
static void ddc_and_options(void)
{
    const struct xddx_layout l={16,16,640};const struct xddx_mode m={640,480,60};
    const struct xddx_pci pci=model_pci(0x003d,0x00d1);
    for(unsigned kind=0;kind<4;kind++) {
        struct i740_model c;model_init(&c,16);
        c.ddc_present=kind!=0;c.ddc_stuck=kind==3;
        memset(c.edid+1,255,6);c.edid[8]=0x0d;c.edid[9]=0x29;c.edid[18]=1;c.edid[19]=4;
        c.edid[21]=40;c.edid[22]=30;c.edid[23]=120;c.edid[35]=0x20;
        for(unsigned i=38;i<54;i++)c.edid[i]=1;
        unsigned sum=0;for(unsigned i=0;i<127;i++)sum+=c.edid[i];c.edid[127]=(uint8_t)(0-sum);
        if(kind==2)c.edid[127]^=1;
        struct xddx_services sv=model_services(&c);struct xddx *p=NULL;
        struct xddx_option option={"UsePIO","true"};
        CHECK(!i740_port_open(&pci,&sv,kind==0?&option:NULL,kind==0?1:0,&p));
        CHECK(!i740_port_enter(p,&l,&m));
        if(kind==1)CHECK(c.edid_reads>=128 && p->current->monitor.DDC);
        else CHECK(!p->current->monitor.DDC);
        CHECK(!i740_port_fill(p,0,0,4,4,0x1234));drain_and_destroy(&c,p);
    }
    puts("i740: actual upstream DDC pins, EDID valid/corrupt/missing/stuck, PIO sync and bounded fallback PASS");
}
static void mode_switches(void)
{
    struct i740_model c;model_init(&c,16);c.width=1600;c.height=1200;c.pitch=3200;
    struct xddx_services sv=model_services(&c);const struct xddx_pci pci=model_pci(0x8086,0x7800);
    struct xddx *p=NULL;CHECK(!i740_port_open(&pci,&sv,NULL,0,&p));
    const struct xddx_layout layout={16,16,1600};
    const struct xddx_mode modes[]={{640,480,60},{800,600,60},{1024,768,60},{1280,1024,60},{1600,1200,60}};
    for(unsigned i=0;i<sizeof(modes)/sizeof(*modes);i++) {
        CHECK(!i740_port_enter(p,&layout,&modes[i]));
        CHECK(((unsigned)c.cr[1]+1)*8==modes[i].width);
        CHECK((((unsigned)c.cr[0x31]<<8)|c.cr[0x12])+1==modes[i].height);
        CHECK(p->mode.width==modes[i].width && p->mode.height==modes[i].height);
    }
    DisplayModeRec interlaced={.name="interlace",.Flags=V_INTERLACE};
    CHECK(p->current->scrn->ValidMode(p->current->scrn->scrnIndex,&interlaced,FALSE,0)==MODE_BAD);
    CHECK(!i740_port_leave(p));CHECK(!i740_port_enter(p,&layout,&modes[0]));
    drain_and_destroy(&c,p);
    puts("i740: actual SwitchMode/EnterVT sequences, five resolutions through 1600x1200 and interlace refusal PASS");
}
static void restoration(void)
{
    const struct xddx_layout l={16,16,640};const struct xddx_mode m={640,480,60};
    const struct xddx_pci pci=model_pci(0x8086,0x7800);
    for(unsigned cycle=0;cycle<3;cycle++) {
        struct i740_model c;model_init(&c,16);
        /* Distinct firmware cursor, palette and borrowed framebuffer bytes.
         * Explicit modes must restore an enabled cursor; boot attachment
         * still refuses it until presenter cursor ownership is qualified. */
        c.xr[0x80]=0x90;c.dacmask=0xa5;
        c.xr[0x61]=2;c.cr[0x40]=0x85;c.cr[0x42]=3;c.seq[1]=0x20;
        c.mr[0x3d]=0xc5;c.mr[0x40]=0x13;
        for(unsigned i=0xa0;i<=0xa7;i++)c.xr[i]=(uint8_t)(i*3+cycle);
        for(unsigned i=0;i<I740_RAM;i++)c.frame[i]=(uint8_t)(i*31+cycle);
        uint8_t cursor[8],dac[768],cursor_dac[768];
        memcpy(cursor,c.xr+0xa0,8);memcpy(dac,c.dac,768);memcpy(cursor_dac,c.cursor_dac,768);
        uint8_t *backing=malloc(I740_RAM);CHECK(backing);memcpy(backing,c.frame,I740_RAM);
        struct xddx_services sv=model_services(&c);struct xddx *p=NULL;
        CHECK(!i740_port_open(&pci,&sv,NULL,0,&p));CHECK(!i740_port_enter(p,&l,&m));
        for(unsigned vt=0;vt<3;vt++) {
            uint8_t source[512]={0},mask[512]={0};source[0]=1;mask[0]=3;
            CHECK(!i740_port_cursor_image(p,source,mask));
            CHECK(!i740_port_cursor_colors(p,0x128934,0xabcdef));
            CHECK(!i740_port_cursor_move(p,-9,43));CHECK(!i740_port_cursor_show(p,true));
            CHECK(!i740_port_dpms(p,3));
            const uint8_t pattern[8]={0x81,0x42,0x24,0x18,0xa5,0x5a,0xff,0};
            CHECK(!i740_port_pattern(p,0,0,8,8,pattern,0x1234,0x4321));
            unsigned maps=c.maps,live=c.allocs;
            if(cycle==1) {
                c.drop_cursor_restore=true;
                CHECK(i740_port_leave(p)<0 && i740_port_fault(p));
                CHECK(p->state==XDDX_ACTIVE && c.maps==maps && c.allocs==live);
                CHECK(i740_port_destroy(p)<0 && c.maps==maps);
                c.drop_cursor_restore=false;i740_port_fault_clear(p);
            } else if(cycle==2) {
                c.fail_write=5;CHECK(i740_port_leave(p)<0);
                CHECK(p->state==XDDX_ACTIVE && c.maps==maps && c.allocs==live);
                c.fail_write=-1;i740_port_fault_clear(p);
            }
            CHECK(!i740_port_leave(p));
            CHECK(!memcmp(cursor,c.xr+0xa0,8) && c.xr[0x80]==0x90);
            CHECK(c.xr[0x61]==2 && c.cr[0x40]==0x85 && c.cr[0x42]==3 && c.seq[1]==0x20);
            CHECK(c.mr[0x3d]==0xc5 && c.mr[0x40]==0x13);
            if(memcmp(dac,c.dac,768) || memcmp(cursor_dac,c.cursor_dac,768) || c.dacmask!=0xa5)
                fprintf(stderr,"restore cycle %u vt %u: dac %d cursor_dac %d mask %x\n",cycle,vt,memcmp(dac,c.dac,768),memcmp(cursor_dac,c.cursor_dac,768),c.dacmask);
            CHECK(!memcmp(dac,c.dac,768) && !memcmp(cursor_dac,c.cursor_dac,768) && c.dacmask==0xa5);
            /* Drawing changes visible pixels; every offscreen byte is borrowed. */
            CHECK(!memcmp(backing+c.pitch*480,c.frame+c.pitch*480,I740_RAM-c.pitch*480));
            CHECK(!p->current->mono_original_valid);
            if(vt<2) {
                /* Simulate a different DOS/firmware owner during the away
                 * interval. EnterVT must snapshot it, not the boot state. */
                c.xr[0xa4]++;cursor[4]++;
                c.dac[17]++;dac[17]++;c.cursor_dac[13]++;cursor_dac[13]++;
                for(unsigned i=c.pitch*480;i<I740_RAM;i++)c.frame[i]^=0x55;
                memcpy(backing,c.frame,I740_RAM);
                CHECK(!i740_port_enter(p,&l,&m));
            }
        }
        free(backing);drain_and_destroy(&c,p);
    }
    puts("i740: cursor registers/banks/backing, DAC mask, mono backing, fresh VT snapshots and failed-restore retention PASS");
}
static void font_aperture(void)
{
    struct i740_model c;model_init(&c,16);c.attr[0x10]=0; /* text owner */
    for(unsigned i=0;i<0x10000;i++)c.vga[i]=(uint8_t)(i*7+3);
    const struct xddx_layout l={16,16,640};const struct xddx_mode m={640,480,60};
    const struct xddx_pci pci=model_pci(0x8086,0x7800);
    struct xddx_services sv=model_services(&c);struct xddx *p=NULL;
    CHECK(!i740_port_open(&pci,&sv,NULL,0,&p));
    for(unsigned vt=0;vt<3;vt++) {
        CHECK(!i740_port_enter(p,&l,&m));
        vgaHWPtr v=VGAHWPTR(p->current->scrn);
        CHECK(v->FontInfo1 && v->FontInfo2 && v->TextInfo);
        memset(c.vga,0xa5,0x10000);CHECK(!i740_port_leave(p));
        for(unsigned i=0;i<0x10000;i++)CHECK(c.vga[i]==(uint8_t)(i*7+3+vt));
        CHECK(!(c.attr[0x10]&1));
        for(unsigned i=0;i<0x10000;i++)c.vga[i]++;
    }
    drain_and_destroy(&c,p);
    puts("i740: real vgaHW font/text buffers, aperture restoration, fresh snapshots and allocation balance PASS");
}
static void resident_frames(void)
{
    struct i740_model c;model_init(&c,16);struct xddx_services sv=model_services(&c);
    struct xddx_pci pci=model_pci(0x8086,0x7800);struct xddx *p=NULL;
    CHECK(!i740_port_open(&pci,&sv,NULL,0,&p));
    struct xddx_layout l={16,16,640};struct xddx_mode m={640,480,60};
    CHECK(!i740_port_enter(p,&l,&m));
    CHECK(p->sv->physical_read && !p->fb_bytes); /* real PCI mapping table topology */
    CHECK(i740_port_resident_rows(p,I740_RAM/c.pitch+1)==-95);
    unsigned frame_map=32;
    for(unsigned i=0;i<32;i++) if(p->maps[i].address==c.frame && p->maps[i].kind==XDDX_MAP_FRAMEBUFFER)frame_map=i;
    CHECK(frame_map<32);
    uint32_t mapped_bytes=p->maps[frame_map].bytes;
    /* fx-gpuedges E6: a band the server refuses at the call that allocated it was never published: the
     * area goes back to the framebuffer manager (xf86FreeOffscreenArea), so the manager's end, where the
     * 3D planes start (i740_port_offscreen_end), is not held at the top of VRAM until the generation ends. */
    unsigned first=0,end=0;
    struct xddx_screen *xs=p->current;   /* XAA's cached mono pattern first, as the port allocates it */
    xs->mono_pattern=xf86AllocateOffscreenArea(&xs->screen,8,1,8,NULL,NULL,NULL);CHECK(xs->mono_pattern);
    const uint32_t before_end=xddx_fbman_end(p);
    const unsigned mode_height=p->mode.height;
    p->mode.height=65535;   /* the server refuses rows below the mode height: every band is refused */
    CHECK(i740_port_resident_band(p,&first,&end)==-95 && !first && !end);
    p->mode.height=mode_height;
    const uint32_t refused_end=xddx_fbman_end(p);
    CHECK(refused_end==before_end);   /* the refused area went back (before: held to the top of VRAM) */
    CHECK(!i740_port_resident_band(p,&first,&end));CHECK(first>=480 && end>first+480);
    CHECK(refused_end<=first*c.pitch && xddx_fbman_end(p)>=end*c.pitch);   /* before: refused_end>=end*pitch */
    p->maps[frame_map].bytes=end*c.pitch-1; /* last byte lies outside this mapping */
    CHECK(i740_port_resident_rows(p,end)==-95);
    p->maps[frame_map].bytes=mapped_bytes;
    p->maps[frame_map].kind=XDDX_MAP_REGISTERS;
    CHECK(i740_port_resident_rows(p,end)==-95);
    p->maps[frame_map].kind=XDDX_MAP_FRAMEBUFFER;
    CHECK(!i740_port_resident_rows(p,end));
    I740Ptr r=I740PTR(p->current->scrn);
    CHECK((uint64_t)first*c.pitch>=r->CursorStart+1024u);
    CHECK(!i740_port_fill(p,0,(int)first,8,4,0x55aa));CHECK(model_pixel(&c,3,first+2)==0x55aa);
    CHECK(!i740_port_copy(p,0,(int)first,0,0,8,4));CHECK(model_pixel(&c,3,2)==0x55aa);
    CHECK(i740_port_fill(p,0,(int)end-1,8,2,0)==-22);
    CHECK(!i740_port_adjust_frame(p,first));
    unsigned base=first*c.pitch/4;CHECK(c.cr[0x0c]==((base>>8)&255) && c.cr[0x0d]==(base&255));
    i740_port_home(p);CHECK(!c.cr[0x0c] && !c.cr[0x0d] && c.cr[0x40]==0x80 && !c.cr[0x42]);
    CHECK(!i740_port_resident_rows(p,0));CHECK(i740_port_adjust_frame(p,first)==-22);
    drain_and_destroy(&c,p);
}
int main(void)
{
    for(unsigned id=0;id<4;id++)for(unsigned format=0;format<5;format++) {
        static const unsigned bpp[]={8,16,16,24,32},depth[]={8,15,16,24,24};
        modes_and_pixels(bpp[format],depth[format],id&2?0x003d:0x8086,id&1?0x00d1:0x7800);
    }
    attachment_and_reservations();failures();ddc_and_options();mode_switches();restoration();font_aperture();resident_frames();
    printf("i740 DDX: %u checks PASS\n",checks);
    return 0;
}
