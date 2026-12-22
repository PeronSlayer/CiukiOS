/* Production owner/transport with delayed hardware event visibility. */
#include "../../src/kernel/drivers/video/drm/drm.h"
#include "../../src/kernel/drivers/video/s3savage/texture_stage.h"
static uint16_t async_tag3d;
static uint64_t async_due3d;
static bool async_hold3d;
static unsigned async_frees3d,async_unreserves3d,async_closes3d;
/* fx-agpport Part B: a serial timed GPU. With async_gpu_us3d set, every
 * fenced batch completes that long after the previous one (or after its
 * fence was written, whichever is later) and its tag becomes visible at
 * that time, in order; async_stuck3d withholds every later tag (a hang).
 * async_log3d records the BCI words in the order the engine receives them. */
static uint64_t async_gpu_us3d,async_gpu_free3d;
static struct { uint16_t tag; uint64_t due; } async_tags3d[64];
static unsigned async_tag_head3d,async_tag_count3d;
static bool async_stuck3d;
static uint32_t async_log3d[1024];
static unsigned async_logged3d;
static void async_write3d(void *ctx,uint32_t reg,uint32_t value)
{
    bool bci=reg>=SAVAGE_BCI && reg<SAVAGE_BCI+128;
    if (bci && async_gpu_us3d && async_logged3d<ARRAY_SIZE(async_log3d)) async_log3d[async_logged3d++]=value;
    if (bci && !count3d && (value&0xffff0000u)==0x98000000u && async_gpu_us3d) {
        uint64_t start=async_gpu_free3d>m.us ? async_gpu_free3d : m.us;
        async_gpu_free3d=start+async_gpu_us3d;
        CHECK(async_tag_count3d<64);
        unsigned slot=(async_tag_head3d+async_tag_count3d++)%64;
        async_tags3d[slot].tag=(uint16_t)value;async_tags3d[slot].due=async_gpu_free3d;
        writes3d++;return;
    }
    if (async_hold3d && bci && !count3d &&
        (value&0xffff0000u)==0x98000000u) { async_tag3d=(uint16_t)value;writes3d++;return; }
    write_engine3d(ctx,reg,value);
}
static uint32_t async_read3d(void *ctx,uint32_t reg)
{
    if (async_due3d && m.us>=async_due3d) {
        m.reg[SAVAGE_EVENT_STATUS/4]=async_tag3d;async_due3d=0;
    }
    while (!async_stuck3d && async_tag_count3d && async_tags3d[async_tag_head3d].due<=m.us) {
        m.reg[SAVAGE_EVENT_STATUS/4]=async_tags3d[async_tag_head3d].tag;
        async_tag_head3d=(async_tag_head3d+1)%64;async_tag_count3d--;
    }
    return model_read(ctx,reg);
}
static void async_park3d(void *ctx) { (void)ctx;fbdev_render3d_park(); }
static int async_resume3d(void *ctx,uint32_t generation) { (void)ctx;return fbdev_render3d_resume(generation); }
static struct mesa_drm_config async_config3d(void)
{
    return (struct mesa_drm_config){.width=64,.height=32,.color_bits=32,.depth_bits=16,
        .heap_first=0x800000,.heap_bytes=sizeof(ram3d),.front=0x801000,.back=0x811000,
        .depth=0x821000,.texture=0x831000,.texture_bytes=4096,.color_pitch=256,.depth_pitch=128};
}
static void async_prepare3d_bpp(unsigned bpp)
{
    prepare(bpp);m.exact_clock=true;count3d=need3d=writes3d=0;
    restore_pbd3d[0]=m.reg[0x8170/4];restore_pbd3d[1]=m.reg[0x8174/4];
    async_hold3d=true;async_due3d=0;async_tag3d=0;
    async_gpu_us3d=async_gpu_free3d=0;async_tag_head3d=async_tag_count3d=async_logged3d=0;async_stuck3d=false;
    gpu3d=(struct savage3d_device){.engine=&test_engine,.qualified=true,.generation=42,
        .heap={0x800000,sizeof(ram3d)},.memory={0,memory_read3d,memory_write3d,lock3d,unlock3d},
        .mesa_park=async_park3d,.mesa_resume=async_resume3d,.present_overlap=true};
    /* fx-agpport: the Part B cases run with display3d.cfg present_overlap=1;
     * present_switch_off3d covers the default (off). */
    test_engine.drm_overlap=true;
    test_engine.render3d_qualified=true;test_engine.io.write32=async_write3d;test_engine.io.read32=async_read3d;
    m.reg[0x8128/4]=0x12345678;m.reg[SAVAGE3D_BCI_POWER/4]=0x3f00;
    memset(ram3d,0x71,sizeof(ram3d));
}
static void async_prepare3d(void) { async_prepare3d_bpp(32); }
static void *async_alloc3d(void *ctx,size_t bytes) { (void)ctx;return calloc(1,bytes); }
static void async_free3d(void *ctx,void *p) { (void)ctx;async_frees3d++;free(p); }
static bool async_qualified3d(void *ctx,uint32_t g) { (void)ctx;return gpu3d.qualified && g==42; }
static void async_unreserve3d(void *ctx) { (void)ctx;async_unreserves3d++; }
static int async_open3d(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,
    struct ciuki_drm_info *info,void **p)
{ (void)s;(void)a;memset(info,0,sizeof(*info));*p=&gpu3d;return 0; }
static int async_close3d(void *p) { async_closes3d++;return savage3d_mesa_sync(p); }
static int async_poll3d(void *p) { return savage3d_mesa_poll(p); }
static bool async_live3d(uint32_t pid,uint32_t t,uint32_t g) { CHECK(pid==7 && t==11 && g==42);return true; }
static bool async_gone3d(uint32_t pid,uint32_t t,uint32_t g) { (void)async_live3d(pid,t,g);return false; }
/* fx-agpport Part B: presentation overlap, on the timed serial GPU.
 * A frame is what Mesa's verified stream holds: a clear of the back buffer
 * and SAVAGE_CMD_SWAP (back -> private front, the EXA copy). */
static void overlap_frame3d(const struct mesa_drm_config *c,uint32_t colour)
{
    const uint32_t tiled=0x11200040u;
    const uint32_t frame[]={0x4bcc8c00u,c->back,tiled,colour,0,(c->height<<16)|c->width,
        0x960400e2u,c->front,tiled,c->back,tiled,0x4bcc0900u,0,0,(c->height<<16)|c->width};
    CHECK(!savage3d_mesa_queue(&gpu3d,c,frame,ARRAY_SIZE(frame)));
}
static uint32_t overlap_screen3d(void)
{ uint32_t pixel;memcpy(&pixel,device.mapped+16*device.pitch+16*4,4);return pixel; }
/* Positions in the word log of each copy whose destination base is `to`. */
static unsigned overlap_copies3d(uint32_t to,unsigned at[],unsigned limit)
{
    unsigned n=0;
    for (unsigned i=0;i+5<async_logged3d;i++)
        if (async_log3d[i]==0x960400e2u && async_log3d[i+5]==0x4bcc0900u && async_log3d[i+1]==to && n<limit) at[n++]=i;
    return n;
}
/* fx-agpport: display3d.cfg present_overlap=0 (the default) keeps the
 * presentation and the ring deadlines exactly as before Part B: the ring is
 * drained, the copy runs synchronously, the front buffer's guards are read
 * after it (8x16 + 2x16 words), no ticket is retained, and a batch queued
 * behind another inherits its deadline. */
static void present_switch_off3d(void)
{
    struct mesa_drm_config c=async_config3d();
    const uint32_t words[]={0x4bcc8c00,c.front,0x11200040,0xffabcdef,0,0x00020002};
    async_prepare3d();async_hold3d=false;
    gpu3d.present_overlap=false;test_engine.drm_overlap=false;
    CHECK(!savage3d_mesa_guards(&gpu3d,&c,true));
    CHECK(!savage3d_mesa_queue(&gpu3d,&c,words,ARRAY_SIZE(words)));
    uint64_t first=test_engine.drm_ring[test_engine.drm_head].deadline;
    m.us+=1000;
    CHECK(!savage3d_mesa_queue(&gpu3d,&c,words,ARRAY_SIZE(words)) && test_engine.drm_count==2);
    CHECK(test_engine.drm_ring[(test_engine.drm_head+1)%SAVAGE_DRM_RING].deadline==first);
    unsigned accesses=memory3d,copies=scanout_copies3d;
    CHECK(!savage3d_mesa_present(&gpu3d,&c,&device));
    CHECK(scanout_copies3d==copies+1 && memory3d-accesses==8*16+2*16);
    CHECK(!gpu3d.mesa_active && !test_engine.drm_count && test_engine.drm_done==test_engine.drm_tail);
    CHECK(!gpu3d.present_ticket && !test_engine.drm_visible && !locks && !gpu3d.dirty);
    CHECK(m.reg[0x8128/4]==0x12345678);
    finish();
    /* Switch on: the second batch gets its own bound. */
    async_prepare3d();async_hold3d=false;
    CHECK(!savage3d_mesa_queue(&gpu3d,&c,words,ARRAY_SIZE(words)));
    first=test_engine.drm_ring[test_engine.drm_head].deadline;
    m.us+=1000;
    CHECK(!savage3d_mesa_queue(&gpu3d,&c,words,ARRAY_SIZE(words)));
    CHECK(test_engine.drm_ring[(test_engine.drm_head+1)%SAVAGE_DRM_RING].deadline==first+1000);
    CHECK(!savage3d_mesa_sync(&gpu3d));
    finish();
    puts("fx-agpport present_overlap=0 (default): drained synchronous presentation, front guards after the copy, no retained ticket, chained ring deadlines as before PASS");
}
/* fx-savageplane (D3D-2): CIUKI_DRM_PRESENT_PLANE shows the named drawable
 * plane with the presentation's own copy, on the synchronous and the
 * queued path. A flip chain keeps two intact planes: no SAVAGE_CMD_SWAP
 * precedes it and the copy only reads its source. */
static void plane_fill3d(const struct mesa_drm_config *c,uint32_t front,uint32_t back)
{
    const uint32_t tiled=0x11200040u;
    const uint32_t fills[]={0x4bcc8c00u,c->front,tiled,front,0,(c->height<<16)|c->width,
        0x4bcc8c00u,c->back,tiled,back,0,(c->height<<16)|c->width};
    CHECK(!savage3d_mesa_queue(&gpu3d,c,fills,ARRAY_SIZE(fills)));
}
static bool plane_intact3d(const struct mesa_drm_config *c,uint32_t front,uint32_t back)
{
    for (unsigned y=0;y<c->height;y+=c->height-1) for (unsigned x=0;x<c->width;x+=c->width-1)
        if (load3d(destination3d(c->front,256,4,x,y),4)!=front || load3d(destination3d(c->back,256,4,x,y),4)!=back) return false;
    return true;
}
static void present_plane3d(void)
{
    struct mesa_drm_config c=async_config3d();
    const uint32_t red=0xff0000aau,blue=0xff00bb00u;
    const uint64_t gpu=5000;
    for (unsigned overlap=0;overlap<2;overlap++) {
        async_prepare3d();async_hold3d=false;async_gpu_us3d=gpu;
        gpu3d.present_overlap=overlap;test_engine.drm_overlap=overlap;
        CHECK(!savage3d_mesa_guards(&gpu3d,&c,true));
        plane_fill3d(&c,red,blue);
        static const uint32_t order[4]={CIUKI_DRM_BACK,CIUKI_DRM_FRONT,CIUKI_DRM_FRONT,CIUKI_DRM_BACK};
        uint64_t previous=0;
        for (unsigned i=0;i<4;i++) {
            bool back=order[i]==CIUKI_DRM_BACK;
            unsigned accesses=memory3d,shown=scanout_copies3d,logged=async_logged3d;
            uint64_t tail=test_engine.drm_tail;
            CHECK(!savage3d_mesa_present_plane(&gpu3d,&c,&device,order[i]));
            CHECK(scanout_copies3d==shown+1 && overlap_screen3d()==(back ? blue : red));
            /* The one copy this presentation sent: destination the scanout,
             * source base the named plane, tiled descriptor; nothing aimed
             * at either drawable plane (no flip copy, no SWAP). */
            unsigned at[2],n=0,first=0;
            for (unsigned k=logged;k+5<async_logged3d;k++)
                if (async_log3d[k]==0x960400e2u && async_log3d[k+5]==0x4bcc0900u) { if (!n++) first=k; }
            CHECK(n==1 && !async_log3d[first+1] && async_log3d[first+3]==(back ? c.back : c.front) &&
                async_log3d[first+4]==0x11200040u);
            CHECK(overlap_copies3d(c.front,at,2)==0 && overlap_copies3d(c.back,at,2)==0);
            if (overlap) {
                /* Queued behind the client's work, one frame in flight; the
                 * next presentation waited for this ticket alone. */
                CHECK(gpu3d.present_ticket==tail+1 && test_engine.drm_visible==tail+1 && gpu3d.mesa_active && !locks);
                CHECK(test_engine.drm_done<gpu3d.present_ticket && test_engine.drm_done>=previous);
                CHECK(first>=logged+2 && async_log3d[logged]==0x960100d7u && async_log3d[logged+1]==UINT32_MAX);
                previous=gpu3d.present_ticket;
            } else {
                /* Drained, synchronous, the shown plane's own guard pages
                 * sampled after the copy: exactly the presentation's cost. */
                CHECK(memory3d-accesses==8*16+2*16 && !gpu3d.mesa_active && !gpu3d.present_ticket && !locks);
                CHECK(test_engine.drm_done==test_engine.drm_tail && m.reg[0x8128/4]==0x12345678);
            }
        }
        /* Invalid plane: refused before anything. A lost lease is answered
         * exactly as the presentation answers it (queued path: before any
         * wait or word), and never copies. */
        unsigned emitted=writes3d,shown=scanout_copies3d;uint64_t now=m.us,ticket=gpu3d.present_ticket;
        CHECK(savage3d_mesa_present_plane(&gpu3d,&c,&device,7)==-EINVAL);
        CHECK(savage3d_mesa_present_plane(&gpu3d,&c,&device,CIUKI_DRM_DEPTH)==-EINVAL);
        CHECK(writes3d==emitted && m.us==now);
        struct fb_device stale=device;stale.generation++;
        int refused=savage3d_mesa_present(&gpu3d,&c,&stale);
        CHECK(refused==-EOPNOTSUPP && savage3d_mesa_present_plane(&gpu3d,&c,&stale,CIUKI_DRM_BACK)==refused);
        stale=device;stale.phys+=4096;
        CHECK(savage3d_mesa_present_plane(&gpu3d,&c,&stale,CIUKI_DRM_FRONT)==-EOPNOTSUPP);
        gpu3d.generation++;
        refused=savage3d_mesa_present(&gpu3d,&c,&device);
        CHECK(refused && savage3d_mesa_present_plane(&gpu3d,&c,&device,CIUKI_DRM_BACK)==refused);
        if (overlap) CHECK(refused==-EOPNOTSUPP);
        gpu3d.generation--;
        if (overlap) CHECK(writes3d==emitted && m.us==now);
        CHECK(scanout_copies3d==shown && gpu3d.present_ticket==ticket);
        CHECK(!savage3d_mesa_sync(&gpu3d) && !gpu3d.mesa_active && !gpu3d.dirty && !locks);
        CHECK(plane_intact3d(&c,red,blue) && !gpu3d.lost && !test_engine.quarantined);
        CHECK(!savage3d_mesa_guards(&gpu3d,&c,false) && m.reg[0x8128/4]==0x12345678);
        /* A damaged guard of the shown back plane is still charged. */
        uint32_t back_tail=c.back+((c.color_pitch*((c.height+15)&~15u)+4095u)&~4095u);
        store3d(back_tail+256,0,4);
        CHECK(savage3d_mesa_present_plane(&gpu3d,&c,&device,CIUKI_DRM_BACK)==-EIO && gpu3d.guard_offset==back_tail+256);
        CHECK(gpu3d.lost && test_engine.quarantined && !gpu3d.mesa_active && !locks);
        CHECK(savage3d_mesa_present_plane(&gpu3d,&c,&device,CIUKI_DRM_BACK)==-EOPNOTSUPP);
        finish();
    }
    puts("fx-savageplane PRESENT_PLANE: front/back shown by the presentation copy from the named plane (synchronous and queued), planes intact, EINVAL, lease refusal, guard quarantine PASS");
}
/* fx-glwindow: the windowed DRI1 swap of a static-Mesa client. One copy per
 * visible box from the named plane at the box minus the window origin, no
 * border; the presentation returns only after its copy completed (queued
 * path: its own ticket waited), so the desktop may draw where a withdrawn
 * box was as soon as the swap returns. */
static uint32_t window_pixel3d(unsigned x,unsigned y)
{ uint32_t pixel;memcpy(&pixel,device.mapped+y*device.pitch+x*4,4);return pixel; }
static void present_window3d(void)
{
    struct mesa_drm_config c=async_config3d();
    const uint32_t red=0xff0000aau,blue=0xff00bb00u;
    for (unsigned overlap=0;overlap<2;overlap++) {
        async_prepare3d();async_hold3d=false;async_gpu_us3d=5000;
        gpu3d.present_overlap=overlap;test_engine.drm_overlap=overlap;
        CHECK(!savage3d_mesa_guards(&gpu3d,&c,true));
        plane_fill3d(&c,red,blue);
        for (unsigned y=0;y<device.height;y++) for (unsigned x=0;x<device.width;x++) {
            uint32_t sentinel=0x00777777u; memcpy(device.mapped+y*device.pitch+x*4,&sentinel,4);
        }
        /* The 64x32 drawable at (20,10); its right part covered. */
        struct render3d_window w={.x=20,.y=10,.count=2,.box={{20,10,52,42},{52,10,84,20}}};
        unsigned shown=scanout_copies3d,logged=async_logged3d;
        CHECK(!savage3d_mesa_present_window(&gpu3d,&c,&device,CIUKI_DRM_BACK,&w));
        CHECK(scanout_copies3d==shown+2 && test_engine.drm_done==test_engine.drm_tail && !locks);
        CHECK((window_pixel3d(20,10)&0xffffffu)==(blue&0xffffffu) && (window_pixel3d(51,41)&0xffffffu)==(blue&0xffffffu) &&
            (window_pixel3d(83,19)&0xffffffu)==(blue&0xffffffu));
        CHECK(window_pixel3d(60,30)==0x00777777u && window_pixel3d(19,10)==0x00777777u &&
            window_pixel3d(20,9)==0x00777777u && window_pixel3d(0,0)==0x00777777u);
        if (overlap) {
            unsigned n=0;
            for (unsigned k=logged;k+8<async_logged3d;k++)
                if (async_log3d[k]==0x960400e2u && async_log3d[k+5]==0x4bcc0900u) {
                    CHECK(!async_log3d[k+1] && async_log3d[k+3]==c.back);
                    CHECK(async_log3d[k+6]==(n ? 32u : 0u) && async_log3d[k+7]==(n ? (10u<<16)|52u : (10u<<16)|20u));
                    n++;
                }
            CHECK(n==2);
            for (unsigned k=logged;k<async_logged3d;k++) CHECK(async_log3d[k]!=0x4bcc8c00u);   /* no border fill */
        }
        /* Nothing visible: nothing queued. A box outside the plane: refused. */
        unsigned emitted=writes3d;
        w.count=0; CHECK(!savage3d_mesa_present_window(&gpu3d,&c,&device,CIUKI_DRM_FRONT,&w) && writes3d==emitted);
        w=(struct render3d_window){.x=20,.y=10,.count=1,.box={{20,10,90,20}}};
        CHECK(savage3d_mesa_present_window(&gpu3d,&c,&device,CIUKI_DRM_FRONT,&w)==-EINVAL && writes3d==emitted);
        CHECK(savage3d_mesa_present_window(&gpu3d,&c,&device,CIUKI_DRM_DEPTH,&w)==-EINVAL);
        CHECK(!savage3d_mesa_sync(&gpu3d) && plane_intact3d(&c,red,blue) && !gpu3d.lost && !test_engine.quarantined);
        CHECK(!savage3d_mesa_guards(&gpu3d,&c,false));
        finish();
    }
    puts("fx-glwindow Mesa windowed swap: one copy per box from the named plane at box minus origin, no border, completed before return (synchronous and queued), empty and out-of-plane windows PASS");
}
/* fx-gpuhist round 26 (lead decision 2): a 16-bit RGB565 frame on an X1R5G5B5 desktop. The 2D engine's copy cannot
 * convert, so the plane is read by the CPU through the tiled aperture after the engine's barrier and converted onto
 * the screen by the sink (the owner's sink is drm_convert_copy, mirrored here): no engine copy is queued, the
 * engine has retired every ticket when the first piece is read, and the screen holds exactly the converted source
 * inside the boxes (the centred plane with a black border for the lease's presentation). */
struct convert3d { const struct fb_device *fb; unsigned mode,pieces,busy_reads; };
static int convert_sink3d(void *ctx,const volatile void *line,uint32_t bytes,const uint32_t rect[6])
{
    struct convert3d *v=ctx;
    if (test_engine.drm_done!=test_engine.drm_tail || test_engine.event_pending || gpu3d.mesa_active) v->busy_reads++;
    v->pieces++;
    return drm_convert_copy(v->fb,line,bytes,bytes,(const uint32_t (*)[6])rect,1,v->mode);
}
static uint16_t convert_source3d(unsigned x,unsigned y) { return (uint16_t)(x*7u+y*13u+0x1234u); }
static uint16_t convert_pixel3d(unsigned x,unsigned y)
{ uint16_t pixel;memcpy(&pixel,device.mapped+y*device.pitch+x*2,2);return pixel; }
static void present_convert3d(void)
{
    struct mesa_drm_config c={.width=64,.height=32,.color_bits=16,.depth_bits=16,
        .heap_first=0x800000,.heap_bytes=sizeof(ram3d),.front=0x801000,.back=0x811000,
        .depth=0x821000,.texture=0x831000,.texture_bytes=4096,.color_pitch=128,.depth_pitch=128};
    const uint16_t sentinel=0x7777u,solid=0x7ce5u;
    for (unsigned overlap=0;overlap<2;overlap++) {
        async_prepare3d_bpp(16);async_hold3d=false;async_gpu_us3d=5000;
        gpu3d.present_overlap=overlap;test_engine.drm_overlap=overlap;
        CHECK(!savage3d_mesa_guards(&gpu3d,&c,true));
        /* the front plane written by the CPU, the back plane by a GPU fill still in flight */
        uint16_t pattern[64*32];
        for (unsigned y=0;y<32;y++) for (unsigned x=0;x<64;x++) pattern[y*64+x]=convert_source3d(x,y);
        CHECK(!savage3d_mesa_transfer(&gpu3d,&c,CIUKI_DRM_FRONT,0,pattern,sizeof(pattern),true));
        const uint32_t fill[]={0x4bcc8c00u,c.back,0x11100040u,solid,0,(32u<<16)|64u};
        CHECK(!savage3d_mesa_queue(&gpu3d,&c,fill,ARRAY_SIZE(fill)));
        CHECK(test_engine.drm_done!=test_engine.drm_tail);   /* the fill's ticket is still pending */
        struct fb_device d555=device;
        d555.red_size=5;d555.red_pos=10;d555.green_size=5;d555.green_pos=5;d555.blue_size=5;d555.blue_pos=0;
        struct convert3d v={&d555,DRM_CONVERT_0565_TO_1555,0,0};
        for (unsigned y=0;y<device.height;y++) for (unsigned x=0;x<device.width;x++)
            memcpy(device.mapped+y*device.pitch+x*2,&sentinel,2);
        /* the 64x32 drawable at (20,10) on the 96x64 desktop; its right part covered: BACK, still being filled */
        struct render3d_window w={.x=20,.y=10,.count=2,.box={{20,10,52,42},{52,10,84,20}}};
        unsigned shown=scanout_copies3d,logged=async_logged3d,copies=gpu3d.copies;
        CHECK(!savage3d_mesa_present_cpu(&gpu3d,&c,&d555,CIUKI_DRM_BACK,&w,convert_sink3d,&v));
        CHECK(v.pieces==32+10 && !v.busy_reads && scanout_copies3d==shown && gpu3d.copies==copies && !locks);
        for (unsigned k=logged;k<async_logged3d;k++) CHECK(async_log3d[k]!=0x4bcc0900u);   /* no engine copy queued */
        for (unsigned y=0;y<device.height;y++) for (unsigned x=0;x<device.width;x++) {
            bool inside=(x>=20 && x<52 && y>=10 && y<42) || (x>=52 && x<84 && y>=10 && y<20);
            CHECK(convert_pixel3d(x,y)==(inside ? drm_pixel_0565_to_1555(solid) : sentinel));
        }
        /* FRONT through the same boxes: the CPU-written pattern at the box minus the window origin */
        for (unsigned y=0;y<device.height;y++) for (unsigned x=0;x<device.width;x++)
            memcpy(device.mapped+y*device.pitch+x*2,&sentinel,2);
        v.pieces=0;
        CHECK(!savage3d_mesa_present_cpu(&gpu3d,&c,&d555,CIUKI_DRM_FRONT,&w,convert_sink3d,&v) && !v.busy_reads);
        for (unsigned y=0;y<device.height;y++) for (unsigned x=0;x<device.width;x++) {
            bool inside=(x>=20 && x<52 && y>=10 && y<42) || (x>=52 && x<84 && y>=10 && y<20);
            CHECK(convert_pixel3d(x,y)==(inside ? drm_pixel_0565_to_1555(convert_source3d(x-20,y-10)) : sentinel));
        }
        /* the lease's presentation (no window): the plane centred, the border cleared to black */
        v.pieces=0;
        CHECK(!savage3d_mesa_present_cpu(&gpu3d,&c,&d555,CIUKI_DRM_FRONT,0,convert_sink3d,&v) && v.pieces==32);
        for (unsigned y=0;y<device.height;y++) for (unsigned x=0;x<device.width;x++) {
            bool inside=x>=16 && x<80 && y>=16 && y<48;
            CHECK(convert_pixel3d(x,y)==(inside ? drm_pixel_0565_to_1555(convert_source3d(x-16,y-16)) : 0));
        }
        /* refusals touch nothing: a box outside the plane, a depth plane, no linear scanout mapping, the finish */
        for (unsigned y=0;y<device.height;y++) for (unsigned x=0;x<device.width;x++)
            memcpy(device.mapped+y*device.pitch+x*2,&sentinel,2);
        unsigned accesses=memory3d;v.pieces=0;
        struct render3d_window bad=(struct render3d_window){.x=20,.y=10,.count=1,.box={{20,10,90,20}}};
        CHECK(savage3d_mesa_present_cpu(&gpu3d,&c,&d555,CIUKI_DRM_FRONT,&bad,convert_sink3d,&v)==-EINVAL);
        CHECK(savage3d_mesa_present_cpu(&gpu3d,&c,&d555,CIUKI_DRM_DEPTH,&w,convert_sink3d,&v)==-EINVAL);
        struct fb_device unmapped=d555;unmapped.mapped=NULL;
        CHECK(savage3d_mesa_present_cpu(&gpu3d,&c,&unmapped,CIUKI_DRM_FRONT,&w,convert_sink3d,&v)==-EOPNOTSUPP);
        w.count=0;
        CHECK(savage3d_mesa_present_cpu(&gpu3d,&c,&d555,CIUKI_DRM_FRONT,&w,convert_sink3d,&v)==-EINVAL);
        CHECK(memory3d==accesses && !v.pieces);
        for (unsigned y=0;y<device.height;y++) for (unsigned x=0;x<device.width;x++) CHECK(convert_pixel3d(x,y)==sentinel);
        CHECK(!savage3d_mesa_sync(&gpu3d) && !gpu3d.lost && !test_engine.quarantined);
        CHECK(!savage3d_mesa_guards(&gpu3d,&c,false));
        /* a plane overrun is found before the first read, as for the engine copy: nothing reaches the screen */
        w.count=2; v.pieces=0;
        store3d(c.front-4096u,0xdeadbeefu,4);
        CHECK(savage3d_mesa_present_cpu(&gpu3d,&c,&d555,CIUKI_DRM_FRONT,&w,convert_sink3d,&v)!=0 && !v.pieces);
        for (unsigned y=0;y<device.height;y++) for (unsigned x=0;x<device.width;x++) CHECK(convert_pixel3d(x,y)==sentinel);
        finish();
    }
    puts("fx-gpuhist round 26 Savage: RGB565 frame on an X1R5G5B5 desktop read by the CPU after the barrier and converted (window boxes of BACK still in flight and FRONT, the centred lease presentation with a black border), no engine copy queued, refusals and a guard overrun read and write nothing PASS");
}
static void present_overlap3d(void)
{
    struct mesa_drm_config c=async_config3d();
    const uint64_t gpu=5000; /* one fenced batch of GPU work */
    /* 1. The regression: the presentation returns with the frame in flight.
     * The old sequence drained the ring first (savage3d_mesa_sync): the CPU
     * came back only after frame N and its copy had completed. */
    async_prepare3d();async_hold3d=false;async_gpu_us3d=gpu;
    CHECK(!savage3d_mesa_guards(&gpu3d,&c,true));
    uint64_t t0=m.us;
    overlap_frame3d(&c,0xff000011u);
    uint64_t frame1=test_engine.drm_tail;
    CHECK(!savage3d_mesa_present(&gpu3d,&c,&device));
    uint64_t copy1=gpu3d.present_ticket;
    CHECK(copy1==frame1+1 && copy1==test_engine.drm_tail && test_engine.drm_visible==copy1);
    CHECK(test_engine.drm_done<frame1 && test_engine.drm_count==2 && m.us-t0<gpu);
    CHECK(gpu3d.mesa_active && gpu3d.mesa_parked && !locks && accel_inflight && !test_engine.cpu_safe);
    CHECK(overlap_screen3d()==0xff000011u);
    printf("PRESENT_OVERLAP return_us=%llu gpu_frame_us=%llu ring=%u done=%llu tail=%llu\n",
        (unsigned long long)(m.us-t0),(unsigned long long)(2*gpu),test_engine.drm_count,
        (unsigned long long)test_engine.drm_done,(unsigned long long)test_engine.drm_tail);
    /* 2. Frame 2 is built and queued while the GPU still holds frame 1; its
     * presentation waits for copy 1 alone (lastSwap), never for frame 2. */
    overlap_frame3d(&c,0xff000022u);
    uint64_t frame2=test_engine.drm_tail,copy1_due=t0+2*gpu,frame2_due=t0+3*gpu;
    CHECK(frame2==copy1+1 && test_engine.drm_done<copy1 && m.us<copy1_due);
    unsigned logged=async_logged3d;
    CHECK(!savage3d_mesa_present(&gpu3d,&c,&device));
    uint64_t copy2=gpu3d.present_ticket;
    CHECK(copy2==frame2+1 && test_engine.drm_done==copy1 && m.us>=copy1_due && m.us<frame2_due);
    CHECK(test_engine.drm_count==2 && gpu3d.mesa_active && !locks);
    CHECK(overlap_screen3d()==0xff000022u);
    /* Order in the engine's own stream: SWAP 1, copy 1, SWAP 2, copy 2; the
     * second copy's first word was written only after copy 1 was proven. */
    unsigned swaps[4],copies[4];
    CHECK(overlap_copies3d(c.front,swaps,4)==2 && overlap_copies3d(0,copies,4)==2);
    CHECK(swaps[0]<copies[0] && copies[0]<swaps[1] && swaps[1]<copies[1] && copies[1]>=logged);
    /* Each copy carries the full write mask and the centring border fill
     * of the larger leased mode, and reads the tiled front. */
    CHECK(copies[0]>=8 && async_log3d[copies[0]-8]==0x960100d7u && async_log3d[copies[0]-7]==UINT32_MAX);
    CHECK(async_log3d[copies[0]-6]==0x4bcc8c00u && !async_log3d[copies[0]-5]);
    CHECK(async_log3d[copies[0]+3]==c.front && async_log3d[copies[0]+4]==0x11200040u);
    /* 3. Lease loss with a frame in flight: refused before any wait or
     * word. Generation, framebuffer identity, and the device generation. */
    unsigned emitted=writes3d;uint64_t now=m.us;
    struct fb_device stale=device;
    stale.generation++;
    CHECK(savage3d_mesa_present(&gpu3d,&c,&stale)==-EOPNOTSUPP);
    stale=device;stale.phys+=4096;
    CHECK(savage3d_mesa_present(&gpu3d,&c,&stale)==-EOPNOTSUPP);
    stale=device;stale.present=false;
    CHECK(savage3d_mesa_present(&gpu3d,&c,&stale)==-EOPNOTSUPP);
    gpu3d.generation++;
    CHECK(savage3d_mesa_present(&gpu3d,&c,&device)==-EOPNOTSUPP);
    gpu3d.generation--;
    CHECK(writes3d==emitted && m.us==now && gpu3d.present_ticket==copy2 && test_engine.drm_done==copy1);
    /* CPU access still synchronizes: everything completes, state returns. */
    CHECK(!savage3d_mesa_sync(&gpu3d));
    CHECK(test_engine.drm_done==copy2 && m.us>=t0+4*gpu && !gpu3d.mesa_active && !gpu3d.dirty && !accel_inflight && !locks);
    CHECK(m.reg[0x8128/4]==0x12345678 && m.reg[SAVAGE3D_BCI_POWER/4]==0x3f00);
    /* A presentation on the released engine starts a new claim. */
    CHECK(!savage3d_mesa_present(&gpu3d,&c,&device) && gpu3d.mesa_active && gpu3d.present_ticket==copy2+1);
    CHECK(!savage3d_mesa_sync(&gpu3d) && !gpu3d.mesa_active && m.reg[0x8128/4]==0x12345678);
    finish();
    puts("fx-agpport presentation overlap: return with the frame in flight, wait for the previous copy only, SWAP/copy order, lease refusal without a word, CPU barrier PASS");
    /* 4. An overrun by the frame in flight is caught one presentation
     * later: no new copy, the ring drained, the shared state given back,
     * then the charged quarantine. */
    async_prepare3d();async_hold3d=false;async_gpu_us3d=gpu;
    CHECK(!savage3d_mesa_guards(&gpu3d,&c,true));
    overlap_frame3d(&c,0xff000011u);
    CHECK(!savage3d_mesa_present(&gpu3d,&c,&device));
    uint32_t back_tail=c.back+((c.color_pitch*((c.height+15)&~15u)+4095u)&~4095u);
    overlap_frame3d(&c,0xff000022u);
    store3d(back_tail+256,0,4); /* frame 2's engine write past the back buffer */
    unsigned shown=scanout_copies3d;
    CHECK(savage3d_mesa_present(&gpu3d,&c,&device)==-EIO && gpu3d.guard_offset==back_tail+256);
    CHECK(scanout_copies3d==shown && overlap_screen3d()==0xff000011u);
    CHECK(gpu3d.lost && test_engine.quarantined && !gpu3d.mesa_active && !gpu3d.dirty && !locks);
    CHECK(test_engine.drm_done==test_engine.drm_tail && m.reg[0x8128/4]==0x12345678);
    CHECK(savage3d_mesa_present(&gpu3d,&c,&device)==-EOPNOTSUPP);
    finish();
    puts("fx-agpport presentation overlap: guard violation of the frame in flight quarantines at the next presentation, after drain and restore PASS");
    /* 5. Hang classification. a: a hung Mesa batch alone targets the 3D
     * heap; b: a ring that holds an unproven presentation copy targets the
     * scanout too, never "offscreen only"; c: once the copy is proven
     * complete a later Mesa batch is offscreen again. */
    for (unsigned variant=0;variant<3;variant++) {
        async_prepare3d();async_hold3d=false;async_gpu_us3d=gpu;
        CHECK(!savage3d_mesa_guards(&gpu3d,&c,true));
        if (variant!=1) async_stuck3d=variant==0;
        overlap_frame3d(&c,0xff000011u);
        if (variant) CHECK(!savage3d_mesa_present(&gpu3d,&c,&device));
        if (variant==1) async_stuck3d=true;
        if (variant==2) {
            m.us+=2*gpu;CHECK(!savage3d_mesa_poll(&gpu3d) && test_engine.drm_done==gpu3d.present_ticket);
            async_stuck3d=true;overlap_frame3d(&c,0xff000022u);
        }
        m.us+=600000; /* past the ring's deadline (RENDER3D_WAIT_US) */
        CHECK(savage3d_mesa_poll(&gpu3d)==-EIO && test_engine.render3d_hang && gpu3d.lost);
        uint32_t scanout_end=test_engine.offset+device.pitch*device.height;
        if (variant==1) {
            CHECK(!test_engine.hang_offscreen && test_engine.hang_first==test_engine.offset &&
                test_engine.hang_end==c.heap_first+c.heap_bytes && test_engine.hang_first<scanout_end);
            CHECK(test_engine.drm_visible>test_engine.drm_done);
        } else {
            CHECK(test_engine.hang_first==c.heap_first && test_engine.hang_end==c.heap_first+c.heap_bytes);
            CHECK(test_engine.hang_first>=scanout_end && test_engine.drm_visible<=test_engine.drm_done);
        }
        printf("PRESENT_HANG variant=%u offscreen=%u target=%08x-%08x visible=%llu done=%llu\n",variant,
            test_engine.hang_offscreen,test_engine.hang_first,test_engine.hang_end,
            (unsigned long long)test_engine.drm_visible,(unsigned long long)test_engine.drm_done);
        /* Host fixture disposal only (a parked claim keeps its exclusion). */
        if (gpu3d.mesa_active && gpu3d.mesa_parked) { CHECK(!fbdev_render3d_resume(42));fbdev_render3d_leave(); }
        async_gpu_us3d=0;finish();
    }
    puts("fx-agpport presentation overlap: a hung ring with an unproven scanout copy is never classified offscreen-only PASS");
}
/* fx-q3scanout (owner decision 2026-12-04): the front buffer of an exclusive
 * full-screen client is the scanout, on the timed serial GPU whose BCI model
 * executes the copies. A frame is a clear of the back plane and Mesa's
 * SAVAGE_CMD_SWAP. Before: the swap wrote the private front plane and the
 * presentation copied that plane to the scanout (two full-screen engine
 * copies a frame). Now the swap's destination words are the presentation
 * copy's (offset 0, the linear descriptor) and the presentation copies
 * nothing (one). */
static struct mesa_drm_config scanout_config3d(void)
{
    /* The model's 96x64 mode exactly (device, savage2d_test.c prepare). */
    return (struct mesa_drm_config){.width=96,.height=64,.color_bits=32,.depth_bits=16,
        .heap_first=0x800000,.heap_bytes=sizeof(ram3d),.front=0x801000,.back=0x809000,
        .depth=0x811000,.texture=0x817000,.texture_bytes=4096,.color_pitch=384,.depth_pitch=256};
}
static void scanout_frame3d(const struct mesa_drm_config *c,uint32_t colour,uint32_t to,uint32_t to_bd)
{
    const uint32_t tiled=0x11200060u;
    const uint32_t frame[]={0x4bcc8c00u,c->back,tiled,colour,0,(c->height<<16)|c->width,
        0x960400e2u,to,to_bd,c->back,tiled,0x4bcc0900u,0,0,(c->height<<16)|c->width};
    if (to) CHECK(!savage3d_mesa_queue(&gpu3d,c,frame,ARRAY_SIZE(frame)));
    else CHECK(!savage3d_mesa_queue_scanout(&gpu3d,c,frame,ARRAY_SIZE(frame),true));
}
/* The mode-sized client needs the owner's full-size admission (dimensions). */
static void scanout_prepare3d(uint64_t gpu)
{
    async_prepare3d();async_hold3d=false;async_gpu_us3d=gpu;
    gpu3d.fullsize_qualified=true;gpu3d.mode_width=device.width;gpu3d.mode_height=device.height;
}
static uint32_t scanout_pixel3d(unsigned x,unsigned y)
{ uint32_t pixel;memcpy(&pixel,device.mapped+y*device.pitch+x*4,4);return pixel; }
static void scanout_front3d(void)
{
    struct mesa_drm_config c=scanout_config3d();
    const uint64_t gpu=5000;
    const uint32_t tiled=0x11200060u;
    uint32_t offset=7,bd=0;
    unsigned at[8];
    /* 1. The proof and its refusals (nothing touched by any of them). */
    scanout_prepare3d(gpu);
    CHECK(!savage3d_mesa_guards(&gpu3d,&c,true));
    unsigned emitted=writes3d;
    CHECK(!savage3d_mesa_scanout_front(&gpu3d,&c,&device,&offset,&bd) && !offset && bd==(0x10200000u|(device.pitch/4)));
    struct mesa_drm_config small=async_config3d();              /* 64x32 centred in the mode */
    CHECK(savage3d_mesa_scanout_front(&gpu3d,&small,&device,&offset,&bd)==-EOPNOTSUPP);
    struct fb_device other=device;other.generation++;            /* another display generation */
    CHECK(savage3d_mesa_scanout_front(&gpu3d,&c,&other,&offset,&bd)==-EOPNOTSUPP);
    other=device;other.phys+=4096;                               /* not the engine's scanout */
    CHECK(savage3d_mesa_scanout_front(&gpu3d,&c,&other,&offset,&bd)==-EOPNOTSUPP);
    other=device;other.mapped=NULL;                              /* no linear mapping for the CPU */
    CHECK(savage3d_mesa_scanout_front(&gpu3d,&c,&other,&offset,&bd)==-EOPNOTSUPP);
    other=device;other.windowed=true;
    CHECK(savage3d_mesa_scanout_front(&gpu3d,&c,&other,&offset,&bd)==-EOPNOTSUPP);
    other=device;other.red_pos=10;other.green_size=5;            /* not the client's pixel layout */
    CHECK(savage3d_mesa_scanout_front(&gpu3d,&c,&other,&offset,&bd)==-EOPNOTSUPP);
    gpu3d.mesa_park=0;                                           /* no retained ring: no Mesa stream */
    CHECK(savage3d_mesa_scanout_front(&gpu3d,&c,&device,&offset,&bd)==-EOPNOTSUPP);
    CHECK(savage3d_mesa_publish(&gpu3d,&c,&device)==-EOPNOTSUPP);
    gpu3d.mesa_park=async_park3d;
    gpu3d.lost=true;
    CHECK(savage3d_mesa_scanout_front(&gpu3d,&c,&device,&offset,&bd)==-EOPNOTSUPP);
    gpu3d.lost=false;
    CHECK(writes3d==emitted && !gpu3d.mesa_active && !locks);
    CHECK(!savage3d_mesa_scanout_front(&gpu3d,&c,&device,&offset,&bd));
    /* 2. Before: two full-screen engine copies a frame. */
    unsigned logged=async_logged3d,shown=scanout_copies3d;
    scanout_frame3d(&c,0xff000011u,c.front,tiled);
    CHECK(!savage3d_mesa_present(&gpu3d,&c,&device));
    CHECK(!savage3d_mesa_sync(&gpu3d));
    unsigned before=overlap_copies3d(c.front,at,8)+overlap_copies3d(0,at,8);
    CHECK(before==2 && scanout_copies3d==shown+1 && scanout_pixel3d(0,0)==0xff000011u && scanout_pixel3d(95,63)==0xff000011u);
    CHECK(load3d(destination3d(c.front,384,4,95,63),4)==0xff000011u);
    (void)logged;
    finish();
    /* 3. Now: one. The presentation returns with the frame in flight, waits
     * only for the swap of the frame before, samples the guards and sends
     * no word; the private front plane is never written. */
    scanout_prepare3d(gpu);
    CHECK(!savage3d_mesa_guards(&gpu3d,&c,true));
    uint64_t t0=m.us;
    shown=scanout_copies3d;
    scanout_frame3d(&c,0xff000022u,0,bd);
    uint64_t swap1=test_engine.drm_tail;
    CHECK(gpu3d.present_ticket==swap1 && test_engine.drm_visible==swap1 && !gpu3d.present_previous);
    CHECK(gpu3d.scanout_written);gpu3d.scanout_written=false;   /* for the owner's park: the lease's pointer */
    emitted=writes3d;
    unsigned guards=memory3d;
    CHECK(!savage3d_mesa_publish(&gpu3d,&c,&device));
    CHECK(writes3d==emitted && memory3d-guards==8*16 && gpu3d.publishes==1);
    CHECK(test_engine.drm_done<swap1 && m.us-t0<gpu && gpu3d.mesa_active && gpu3d.mesa_parked && !locks);
    CHECK(gpu3d.present_ticket==swap1 && test_engine.drm_visible==swap1);
    /* Frame 2 queued behind frame 1: its presentation waits for swap 1 only. */
    scanout_frame3d(&c,0xff000033u,0,bd);
    uint64_t swap2=test_engine.drm_tail;
    CHECK(swap2==swap1+1 && gpu3d.present_previous==swap1 && gpu3d.present_ticket==swap2 && test_engine.drm_done<swap1);
    CHECK(!savage3d_mesa_publish(&gpu3d,&c,&device));
    CHECK(test_engine.drm_done==swap1 && m.us>=t0+gpu && m.us<t0+2*gpu && test_engine.drm_count==1);
    /* (the model executes a batch's words as they are written) */
    CHECK(scanout_pixel3d(0,0)==0xff000033u && scanout_pixel3d(95,63)==0xff000033u && scanout_pixel3d(48,32)==0xff000033u);
    CHECK(!savage3d_mesa_sync(&gpu3d));
    CHECK(scanout_pixel3d(0,0)==0xff000033u && scanout_pixel3d(95,63)==0xff000033u);
    unsigned now=overlap_copies3d(c.front,at,8)+overlap_copies3d(0,at,8);
    CHECK(now==2 && !overlap_copies3d(c.front,at,8) && scanout_copies3d==shown+2);    /* two frames, two copies */
    CHECK(load3d(destination3d(c.front,384,4,0,0),4)==0x71717171u);                    /* the private front untouched */
    CHECK(!gpu3d.mesa_active && !gpu3d.dirty && !accel_inflight && !locks && m.reg[0x8128/4]==0x12345678);
    printf("COPIES fx-q3scanout full-screen engine copies a frame: before=%u after=%u (frames=2: %u)\n",before,now/2,now);
    /* 4. A lease no longer this client's: refused before any wait or word. */
    emitted=writes3d;
    other=device;other.generation++;
    CHECK(savage3d_mesa_publish(&gpu3d,&c,&other)==-EOPNOTSUPP);
    uint32_t probe=0;
    CHECK(savage3d_mesa_transfer_scanout(&gpu3d,&c,&other,0,&probe,4,false)==-EOPNOTSUPP);
    CHECK(savage3d_mesa_capture(&gpu3d,&c,&other)==-EOPNOTSUPP && writes3d==emitted && !locks);
    /* 5. CPU access to the front buffer: the scanout's linear rows after the
     * engine's barrier (a frame still in flight completes first). */
    scanout_frame3d(&c,0xff000044u,0,bd);
    CHECK(test_engine.drm_done<test_engine.drm_tail);
    uint32_t rows[2*96];
    CHECK(!savage3d_mesa_transfer_scanout(&gpu3d,&c,&device,62*96*4,rows,sizeof(rows),false));
    CHECK(test_engine.drm_done==test_engine.drm_tail && !gpu3d.mesa_active && !locks);
    for (unsigned i=0;i<2*96;i++) CHECK(rows[i]==0xff000044u);
    gpu3d.scanout_written=false;
    for (unsigned i=0;i<2*96;i++) rows[i]=0x00c00000u+i;
    CHECK(!savage3d_mesa_transfer_scanout(&gpu3d,&c,&device,62*96*4,rows,4,false) && !gpu3d.scanout_written);   /* a read tells nothing */
    rows[0]=0x00c00000u;
    CHECK(!savage3d_mesa_transfer_scanout(&gpu3d,&c,&device,10*96*4+8*4,rows,96*4,true) && gpu3d.scanout_written);
    for (unsigned i=0;i<96;i++) CHECK(scanout_pixel3d((8+i)%96,10+(8+i)/96)==0x00c00000u+i);
    CHECK(scanout_pixel3d(7,10)==0xff000044u && scanout_pixel3d(8,11)==0xff000044u);
    CHECK(savage3d_mesa_transfer_scanout(&gpu3d,&c,&device,64*96*4-4,rows,8,false)==-EINVAL);   /* past the plane */
    CHECK(savage3d_mesa_transfer_scanout(&gpu3d,&c,&device,2,rows,4,false)==-EINVAL);           /* not a pixel */
    /* 6. The 3D engine is about to render into the front buffer: the
     * scanout's pixels (the CPU's row among them) are copied into the tiled
     * private plane, queued behind what was submitted. */
    scanout_frame3d(&c,0xff000055u,0,bd);
    logged=async_logged3d;
    CHECK(!savage3d_mesa_capture(&gpu3d,&c,&device) && gpu3d.front_captures==1);
    CHECK(test_engine.drm_visible==test_engine.drm_tail-1);      /* the capture writes the private heap only */
    CHECK(!savage3d_mesa_sync(&gpu3d));
    CHECK(overlap_copies3d(c.front,at,8)==1 && at[0]>=logged && async_log3d[at[0]+2]==tiled &&
        !async_log3d[at[0]+3] && async_log3d[at[0]+4]==bd);
    CHECK(at[0]>=2 && async_log3d[at[0]-2]==0x960100d7u && async_log3d[at[0]-1]==UINT32_MAX);
    for (unsigned y=0;y<64;y+=9) for (unsigned x=0;x<96;x+=7)
        CHECK(load3d(destination3d(c.front,384,4,x,y),4)==scanout_pixel3d(x,y) && scanout_pixel3d(x,y)==0xff000055u);
    CHECK(!savage3d_mesa_guards(&gpu3d,&c,false) && !gpu3d.lost && !test_engine.quarantined);
    /* 7. Words continued without a fence are the visible batch until the
     * control's fence covers them. */
    const uint32_t more[]={0x960400e2u,0,bd,c.back,tiled,0x4bcc0900u,0,0,(c.height<<16)|c.width};
    uint64_t tail=test_engine.drm_tail,ticket=gpu3d.present_ticket;
    CHECK(!savage3d_mesa_queue_scanout(&gpu3d,&c,more,ARRAY_SIZE(more),false));
    CHECK(test_engine.drm_tail==tail && test_engine.drm_visible==tail+1 && gpu3d.present_ticket==ticket);
    const uint32_t fence[]={0x4bcc8c00u,c.back,tiled,1,0,0x00010001u};
    CHECK(!savage3d_mesa_queue(&gpu3d,&c,fence,ARRAY_SIZE(fence)));
    CHECK(test_engine.drm_tail==tail+1 && test_engine.drm_visible==tail+1 && test_engine.drm_visible>test_engine.drm_done);
    CHECK(!savage3d_mesa_sync(&gpu3d) && test_engine.drm_visible<=test_engine.drm_done);
    finish();
    puts("fx-q3scanout front = scanout: proof and refusals, one copy a frame (swap -> screen, presentation without a word), wait for the swap before, CPU rows, capture into the private plane, unfenced words visible PASS");
    /* 7b. present_overlap off (the default): the SuperSavage's synchronous
     * presentation, without its copy: one barrier, the frame and its swap
     * complete when the presentation returns, nothing retained. */
    scanout_prepare3d(gpu);
    gpu3d.present_overlap=false;test_engine.drm_overlap=false;
    CHECK(!savage3d_mesa_guards(&gpu3d,&c,true));
    CHECK(!savage3d_mesa_scanout_front(&gpu3d,&c,&device,&offset,&bd));
    shown=scanout_copies3d;
    scanout_frame3d(&c,0xff000066u,0,bd);
    CHECK(test_engine.drm_done<test_engine.drm_tail);
    emitted=writes3d;
    CHECK(!savage3d_mesa_publish(&gpu3d,&c,&device));
    CHECK(test_engine.drm_done==test_engine.drm_tail && !gpu3d.mesa_active && !gpu3d.dirty && !accel_inflight && !locks);
    CHECK(scanout_copies3d==shown+1 && scanout_pixel3d(0,0)==0xff000066u && scanout_pixel3d(95,63)==0xff000066u);
    CHECK(!overlap_copies3d(c.front,at,8) && m.reg[0x8128/4]==0x12345678);
    (void)emitted;
    finish();
    /* 8. A plane overrun by the frame in flight is caught at the next
     * presentation, after the drain and the restore, as before. */
    scanout_prepare3d(gpu);
    CHECK(!savage3d_mesa_guards(&gpu3d,&c,true));
    scanout_frame3d(&c,0xff000011u,0,bd);
    CHECK(!savage3d_mesa_publish(&gpu3d,&c,&device));
    uint32_t back_tail=c.back+((c.color_pitch*((c.height+15)&~15u)+4095u)&~4095u);
    scanout_frame3d(&c,0xff000022u,0,bd);
    store3d(back_tail+256,0,4);
    CHECK(savage3d_mesa_publish(&gpu3d,&c,&device)==-EIO && gpu3d.guard_offset==back_tail+256);
    CHECK(gpu3d.lost && test_engine.quarantined && !gpu3d.mesa_active && !gpu3d.dirty && !locks);
    CHECK(test_engine.drm_done==test_engine.drm_tail && m.reg[0x8128/4]==0x12345678);
    CHECK(savage3d_mesa_publish(&gpu3d,&c,&device)==-EOPNOTSUPP);
    finish();
    /* 9. Hang classification: a hung swap to the scanout targets the scanout
     * (never "offscreen only"); once it is proven complete a later batch of
     * draws is offscreen again. */
    for (unsigned variant=0;variant<2;variant++) {
        scanout_prepare3d(gpu);
        CHECK(!savage3d_mesa_guards(&gpu3d,&c,true));
        if (!variant) async_stuck3d=true;
        scanout_frame3d(&c,0xff000011u,0,bd);
        if (variant) {
            m.us+=gpu;CHECK(!savage3d_mesa_poll(&gpu3d) && test_engine.drm_done==gpu3d.present_ticket);
            async_stuck3d=true;
            const uint32_t draw[]={0x4bcc8c00u,c.back,tiled,2,0,(c.height<<16)|c.width};
            CHECK(!savage3d_mesa_queue(&gpu3d,&c,draw,ARRAY_SIZE(draw)));
        }
        m.us+=600000;
        CHECK(savage3d_mesa_poll(&gpu3d)==-EIO && test_engine.render3d_hang && gpu3d.lost);
        uint32_t scanout_end=test_engine.offset+device.pitch*device.height;
        if (!variant) {
            CHECK(!test_engine.hang_offscreen && test_engine.hang_first==test_engine.offset &&
                test_engine.hang_end==c.heap_first+c.heap_bytes && test_engine.drm_visible>test_engine.drm_done);
        } else {
            CHECK(test_engine.hang_first==c.heap_first && test_engine.hang_first>=scanout_end &&
                test_engine.drm_visible<=test_engine.drm_done);
        }
        if (gpu3d.mesa_active && gpu3d.mesa_parked) { CHECK(!fbdev_render3d_resume(42));fbdev_render3d_leave(); }
        async_gpu_us3d=0;finish();
    }
    puts("fx-q3scanout front = scanout: guard violation of the frame in flight quarantines at the next presentation; a hung swap's range includes the scanout PASS");
}
/* fx-hllight (texture_stage.h): GPU-ordered texture uploads through the
 * production savage3d_mesa_stage_upload on the timed serial GPU. Part 2
 * (review r1 section 6, the fold): the bytes go to the ring without any
 * wait and the copy stays pending; the next control's first submission
 * (savage3d_mesa_queue_prefixed) carries it in front of its own words, the
 * interpreter executes them into the texture, slots retire with the
 * control's ticket, and every case the ring cannot take falls back
 * untouched. */
static unsigned block_calls3d;
static int block_result3d;
static int block_write3d(void *ctx,uint32_t offset,const void *src,uint32_t bytes)
{
    (void)ctx; CHECK(locks==1); block_calls3d++;
    if (block_result3d) return block_result3d;
    for (uint32_t i=0;i<bytes;i++) store3d(offset+i,((const unsigned char *)src)[i],1);
    memory3d++; return 0;
}
/* One prefix in front of the reader's words, as the owner feeds it in front
 * of a control's first submission (savage_stage_prefix closed). */
static uint64_t hllight_fold3d(struct savage_stage *st,const struct mesa_drm_config *t,const uint32_t *reader,unsigned n)
{
    unsigned np=savage_stage_prefix(st,true);
    CHECK(np && st->prefix[np-1]==SAVAGE_STAGE_WAIT && st->prefix[0]==SAVAGE_STAGE_WAIT);
    uint64_t ticket=0;
    CHECK(!savage3d_mesa_queue_prefixed(&gpu3d,t,st->prefix,np,reader,n,true,&ticket));
    CHECK(ticket==test_engine.drm_tail);
    unsigned pending=st->pending;
    CHECK(savage_stage_emit(st,ticket)==pending && !st->pending && !st->prefix_words);
    return ticket;
}
static void hllight_staged3d(void)
{
    static unsigned char bytes[0x9000];
    for (unsigned i=0;i<sizeof(bytes);i++) bytes[i]=(unsigned char)(i*7u+3u);
    for (unsigned bpp=16;bpp<=32;bpp+=16) {
        async_prepare3d_bpp(bpp);async_hold3d=false;async_gpu_us3d=1000;
        /* 32 bpp: the write-combined block path (owner memory_write_block);
         * 16 bpp: no alias, the uncached word stores. */
        block_calls3d=0;block_result3d=0;
        if (bpp==32) gpu3d.write_block=block_write3d;
        struct mesa_drm_config t=async_config3d();
        t.color_bits=bpp;t.color_pitch=bpp==16 ? 128u : 256u;t.texture_bytes=0x10000;
        static struct savage_stage st;
        savage_stage_init(&st,t.texture+t.texture_bytes+4096u,0x10000);
        const uint32_t reader[]={0x4bcc8c00,t.front,0x11200040,0xffabcdef,0,0x00020002};
        CHECK(!savage3d_mesa_queue(&gpu3d,&t,reader,ARRAY_SIZE(reader)));
        CHECK(test_engine.drm_tail==1 && !test_engine.drm_done && gpu3d.mesa_active && gpu3d.mesa_parked);
        unsigned logged=async_logged3d,copies=copy3d,reads=m.event_reads;
        /* 1. 2 rows of 2048 bytes and one 1024-byte row: the bytes are in the
         * ring, the copy is pending (no batch, no word, no event read, no
         * ticket), the texture still holds the old texels. */
        CHECK(!savage3d_mesa_stage_upload(&gpu3d,&t,&st,0x2000,bytes,5120));
        CHECK(test_engine.drm_tail==1 && !test_engine.drm_done && m.event_reads==reads);
        CHECK(async_logged3d==logged && copy3d==copies && gpu3d.staged_copies==1);
        CHECK(st.count==1 && st.pending==1 && !st.slot[st.first].ticket && st.staged==1 && st.staged_bytes==5120);
        CHECK(st.prefix_words==21 && st.range[0].at==0x2000 && st.range[0].bytes==5120);
        CHECK(gpu3d.mesa_active && gpu3d.mesa_parked && !gpu3d.locked && !locks);
        CHECK(bpp==32 ? block_calls3d==1 && gpu3d.texture_wc_bytes==5120 && !gpu3d.texture_uc_bytes :
              !block_calls3d && gpu3d.texture_uc_bytes==5120 && !gpu3d.texture_wc_bytes);
        const uint32_t bd=0x10000000u|(bpp<<16)|(2048u/(bpp/8u)),src=st.base,dst=t.texture+0x2000;
        for (unsigned i=0;i<5120;i++) CHECK(load3d(src+i,1)==bytes[i] && load3d(dst+i,1)==0x71);
        /* An unemitted slot never retires, whatever the engine has done. */
        savage_stage_retire(&st,UINT64_MAX-1,UINT64_MAX-1);
        CHECK(st.count==1 && !st.retired);
        /* 2. The next control: wait, planemask, the copies, wait, then its
         * own words under its fence; the copy executes before the reader. */
        uint64_t ticket=hllight_fold3d(&st,&t,reader,ARRAY_SIZE(reader));
        CHECK(ticket==2 && st.slot[st.first].ticket==2);
        const uint32_t expect[]={0xc0030000u,0x960100d7u,0xffffffffu,
            0x960400e2u,dst,bd,src,bd,0x4bcc0900u,0,0,(2u<<16)|(2048u/(bpp/8u)),
            0x960400e2u,dst+4096u,bd,src+4096u,bd,0x4bcc0900u,0,0,(1u<<16)|(1024u/(bpp/8u)),
            0xc0030000u};
        CHECK(async_logged3d-logged==ARRAY_SIZE(expect)+ARRAY_SIZE(reader)+2);
        CHECK(!memcmp(async_log3d+logged,expect,sizeof(expect)));
        CHECK(!memcmp(async_log3d+logged+ARRAY_SIZE(expect),reader,sizeof(reader)));
        CHECK(async_log3d[logged+ARRAY_SIZE(expect)+ARRAY_SIZE(reader)]==0xc0030000u);
        CHECK((async_log3d[logged+ARRAY_SIZE(expect)+ARRAY_SIZE(reader)+1]&0xffff0000u)==0x98000000u);
        CHECK(copy3d==copies+2);
        for (unsigned i=0;i<5120;i++) CHECK(load3d(dst+i,1)==bytes[i]);
        CHECK(load3d(dst-4,4)==0x71717171u && load3d(dst+5120,4)==0x71717171u);
        /* 3. Fill and wrap. B (16 KiB) goes with the next control; C and D
         * stay pending; E finds no room (the poll sees nothing passed):
         * -ENOSPC, nothing stored, nothing counted (the owner sends the
         * prefix, retries once and counts full). */
        CHECK(!savage3d_mesa_stage_upload(&gpu3d,&t,&st,0x4000,bytes,16384));
        CHECK(hllight_fold3d(&st,&t,reader,ARRAY_SIZE(reader))==3);
        CHECK(!savage3d_mesa_stage_upload(&gpu3d,&t,&st,0x8000,bytes+16,16384));
        CHECK(!savage3d_mesa_stage_upload(&gpu3d,&t,&st,0xc000,bytes+32,16384));
        CHECK(st.count==4 && st.pending==2 && st.prefix_words==3+9+9);
        unsigned before=memory3d;logged=async_logged3d;
        CHECK(savage3d_mesa_stage_upload(&gpu3d,&t,&st,0x8000,bytes+48,16384)==-ENOSPC);
        CHECK(memory3d==before && async_logged3d==logged && !st.full && st.count==4 && st.pending==2);
        CHECK(gpu3d.mesa_active && gpu3d.mesa_parked && !locks);
        /* The engine passes the first three batches, unseen until the store's
         * own poll (review r1 finding 4: one poll, retire, retry): A and B
         * come back (C and D have no ticket and stay), and E wraps to the
         * ring's start. */
        m.us+=3000;CHECK(test_engine.drm_done==0);
        CHECK(!savage3d_mesa_stage_upload(&gpu3d,&t,&st,0x8000,bytes+48,16384) && st.retired==2);
        CHECK(test_engine.drm_done==3);
        CHECK(st.count==3 && st.pending==3 && st.slot[(st.first+st.count-1)%SAVAGE_STAGE_SLOTS].at==st.base);
        /* C and E write the same pages: the prefix keeps their order. */
        CHECK(hllight_fold3d(&st,&t,reader,ARRAY_SIZE(reader))==4);
        for (unsigned i=0;i<16384;i+=257) {
            CHECK(load3d(t.texture+0x4000+i,1)==bytes[i]);
            CHECK(load3d(t.texture+0x8000+i,1)==bytes[48+i]);
            CHECK(load3d(t.texture+0xc000+i,1)==bytes[32+i]);
        }
        /* 4. Ranges the copy never takes (a record larger than half the ring,
         * an unaligned destination): -EAGAIN, counted; rejected arguments:
         * -EINVAL. Nothing written. */
        before=memory3d;logged=async_logged3d;unsigned count=st.count;
        CHECK(savage3d_mesa_stage_upload(&gpu3d,&t,&st,0x2000,bytes,0x8004)==-EAGAIN);
        CHECK(savage3d_mesa_stage_upload(&gpu3d,&t,&st,0x2004,bytes,64)==-EAGAIN);
        CHECK(st.unaligned==2 && !st.skip && !st.full);
        CHECK(savage3d_mesa_stage_upload(&gpu3d,&t,&st,0xfff0,bytes,32)==-EINVAL);
        CHECK(savage3d_mesa_stage_upload(&gpu3d,&t,&st,0x2002,bytes,64)==-EINVAL);
        CHECK(memory3d==before && async_logged3d==logged && st.count==count && !st.pending);
        if (bpp==32) {
            /* An alias that refuses the first window: the word stores instead. */
            block_result3d=-EOPNOTSUPP;uint64_t uc=gpu3d.texture_uc_bytes;
            m.us+=100000;CHECK(!savage3d_mesa_poll(&gpu3d));
            CHECK(!savage3d_mesa_queue(&gpu3d,&t,reader,ARRAY_SIZE(reader)));
            CHECK(!savage3d_mesa_stage_upload(&gpu3d,&t,&st,0xc000,bytes+64,256));
            CHECK(gpu3d.texture_uc_bytes==uc+256);
            ticket=hllight_fold3d(&st,&t,reader,ARRAY_SIZE(reader));
            m.us+=100000;CHECK(!savage3d_mesa_poll(&gpu3d) && test_engine.drm_done==ticket);
            for (unsigned i=0;i<256;i++) CHECK(load3d(t.texture+0xc000+i,1)==bytes[64+i]);
            /* A failing window is reported; nothing is appended or queued. */
            CHECK(!savage3d_mesa_queue(&gpu3d,&t,reader,ARRAY_SIZE(reader)));
            block_result3d=-EIO;uint64_t tail=test_engine.drm_tail;count=st.count;
            CHECK(savage3d_mesa_stage_upload(&gpu3d,&t,&st,0xc000,bytes,256)==-EIO);
            CHECK(test_engine.drm_tail==tail && !st.pending && st.count<=count && gpu3d.mesa_parked && !locks);
            block_result3d=0;
        }
        /* 5. Device liveness: all-ones -> -EIO, no byte, nothing appended,
         * the claim parked. */
        m.us+=100000;CHECK(!savage3d_mesa_poll(&gpu3d));
        CHECK(!savage3d_mesa_queue(&gpu3d,&t,reader,ARRAY_SIZE(reader)));
        uint32_t saved=m.reg[0x48c40/4];m.reg[0x48c40/4]=UINT32_MAX;
        before=memory3d;logged=async_logged3d;uint64_t staged=st.staged;
        CHECK(savage3d_mesa_stage_upload(&gpu3d,&t,&st,0,bytes,64)==-EIO);
        CHECK(memory3d==before && async_logged3d==logged && st.staged==staged && !st.pending);
        CHECK(gpu3d.mesa_active && gpu3d.mesa_parked && !locks);
        m.reg[0x48c40/4]=saved;
        /* 6. No retained claim (the full barrier gave it back): -EAGAIN,
         * counted as skip. */
        CHECK(!savage3d_mesa_sync(&gpu3d) && !gpu3d.mesa_active);
        before=memory3d;
        CHECK(savage3d_mesa_stage_upload(&gpu3d,&t,&st,0,bytes,64)==-EAGAIN && memory3d==before && st.skip==1);
        /* 7. The prefix holds 16 copies; the 17th is -ENOSPC, uncounted (the
         * owner sends the prefix first). Dropped copies never reach the
         * engine and give their slots back. */
        CHECK(!savage3d_mesa_queue(&gpu3d,&t,reader,ARRAY_SIZE(reader)));
        logged=async_logged3d;copies=copy3d;
        for (unsigned i=0;i<SAVAGE_STAGE_PREFIX_COPIES;i++)
            CHECK(!savage3d_mesa_stage_upload(&gpu3d,&t,&st,0x100u*i,bytes+4u*i,64));
        CHECK(st.pending==16 && st.count==16 && st.prefix_words==SAVAGE_STAGE_HEAD+16u*9u);
        before=memory3d;
        CHECK(savage3d_mesa_stage_upload(&gpu3d,&t,&st,0x2000,bytes,64)==-ENOSPC);
        CHECK(memory3d==before && !st.full && st.unaligned==2 && st.count==16);
        uint64_t dropped=st.dropped;
        CHECK(savage_stage_drop(&st)==16 && st.dropped==dropped+16 && !st.count && !st.head && !st.pending && !st.prefix_words);
        CHECK(async_logged3d==logged && copy3d==copies);
        /* A drop behind an emitted slot returns the head behind it. */
        CHECK(!savage3d_mesa_stage_upload(&gpu3d,&t,&st,0x3000,bytes,64));
        ticket=hllight_fold3d(&st,&t,reader,ARRAY_SIZE(reader));
        CHECK(!savage3d_mesa_stage_upload(&gpu3d,&t,&st,0x3100,bytes,64));
        CHECK(!savage3d_mesa_stage_upload(&gpu3d,&t,&st,0x3200,bytes,64));
        CHECK(savage_stage_drop(&st)==2 && st.count==1 && st.head==SAVAGE_STAGE_ALIGN);
        CHECK(!savage3d_mesa_stage_upload(&gpu3d,&t,&st,0x3100,bytes,64));
        CHECK(st.slot[(st.first+st.count-1)%SAVAGE_STAGE_SLOTS].at==st.base+SAVAGE_STAGE_ALIGN);
        savage_stage_drop(&st);
        gpu3d.write_block=0;CHECK(!savage3d_mesa_sync(&gpu3d));finish();
    }
    /* 8. Bookkeeping: 256 slots (review r1 finding 4), page-granular
     * overlap, the copy's shape. */
    static struct savage_stage big;
    savage_stage_init(&big,0x100000,1u<<20);
    uint32_t at=0;
    for (unsigned i=0;i<SAVAGE_STAGE_SLOTS;i++) {
        CHECK(!savage_stage_reserve(&big,2048,&at) && at==0x100000+2048u*i);
        savage_stage_commit(&big,at,2048,i+1u);
    }
    CHECK(savage_stage_reserve(&big,2048,&at)==-1 && big.count==SAVAGE_STAGE_SLOTS);
    savage_stage_retire(&big,1,SAVAGE_STAGE_SLOTS);
    CHECK(big.retired==1 && !savage_stage_reserve(&big,2048,&at));
    savage_stage_init(&big,0x100000,0x10000);
    uint32_t w[SAVAGE_STAGE_WORDS];
    unsigned n=savage_stage_words(w,&big,0x200000,0x10000,16,0x100000,0x201000,64);
    CHECK(n==12 && w[0]==SAVAGE_STAGE_WAIT && !savage_stage_prefix_add(&big,w,n,0x1000,64));
    CHECK(savage_stage_overlaps(&big,0x1ff0,4) && savage_stage_overlaps(&big,0,0x1001));
    CHECK(!savage_stage_overlaps(&big,0x2000,4) && !savage_stage_overlaps(&big,0,0x1000) && !savage_stage_overlaps(&big,0x1000,0));
    CHECK(savage_stage_shape(&big,0x201000,64) && !savage_stage_shape(&big,0x201008,64) &&
          !savage_stage_shape(&big,0x201000,62) && !savage_stage_shape(&big,0x201000,0) &&
          !savage_stage_shape(&big,0x201000,0x8004));
    CHECK(savage_stage_prefix_add(&big,w,SAVAGE_STAGE_HEAD,0,64)==-1 && big.pending==1);
    puts("fx-hllight GPU-ordered uploads (fold): stored copy pending until the next control, then wait/planemask/copies/wait in front of its words (16/32 bpp, row + rest), copies in order, unemitted slots never retire, ring fill/-ENOSPC/retire/wrap, unaligned/oversized counted, invalid untouched, liveness -EIO, no claim = skip, 16-copy prefix cap, drop restores the head, 256 slots, page overlap PASS");
}
static void mesa_async3d(void)
{
    struct mesa_drm_config c=async_config3d();
    const uint32_t words[]={0x4bcc8c00,c.front,0x11200040,0xffabcdef,0,0x00020002};
    /* fx-hlslow: CPU uploads after a verifier-provided reader ticket keep
     * later unrelated work and the saved 3D state. Full transfer/read paths
     * below still drain. The GPU clock advances only on status reads. */
    for(unsigned reader=0;reader<2;reader++) {
        async_prepare3d();async_hold3d=false;async_gpu_us3d=1000;
        CHECK(!savage3d_mesa_queue(&gpu3d,&c,words,ARRAY_SIZE(words)));
        CHECK(!savage3d_mesa_queue(&gpu3d,&c,words,ARRAY_SIZE(words)));
        CHECK(test_engine.drm_tail==2 && !test_engine.drm_done);
        unsigned emitted=writes3d,reads=m.event_reads;
        uint32_t value=0x456789ab;
        CHECK(savage3d_mesa_upload(&gpu3d,&c,0,&value,4,3)==-EINVAL);
        CHECK(savage3d_mesa_upload(&gpu3d,&c,4096,&value,4,reader)==-EINVAL);
        CHECK(!savage3d_mesa_upload(&gpu3d,&c,0,&value,4,reader));
        CHECK(load3d(c.texture,4)==value && load3d(c.texture+4,4)==0x71717171);
        CHECK(writes3d==emitted && test_engine.drm_done==reader && test_engine.drm_count==2-reader);
        CHECK(gpu3d.mesa_active && gpu3d.mesa_parked && gpu3d.dirty && accel_inflight && !locks);
        if(!reader) CHECK(m.event_reads==reads);
        CHECK(!savage3d_mesa_sync(&gpu3d) && !gpu3d.dirty && !gpu3d.mesa_active && !accel_inflight);
        finish();
    }
    puts("fx-hlslow ordered texture uploads: unread storage needs no event read; only the last reader retires, later work and retained state survive; invalid ticket/range no-write, full barrier restores PASS");
    hllight_staged3d();
    /* The liveness read applies to textures too, with either claim lifetime.
     * A dead device changes no texel and releases/parks the lock correctly. */
    for(unsigned access=0;access<3;access++) {
        async_prepare3d();async_hold3d=false;
        if(!access) CHECK(!savage3d_mesa_queue(&gpu3d,&c,words,ARRAY_SIZE(words)));
        uint32_t saved=m.reg[0x48c40/4],value=0x456789ab;
        unsigned before=memory3d;
        m.reg[0x48c40/4]=UINT32_MAX;
        int e=access==2 ? savage3d_mesa_transfer(&gpu3d,&c,CIUKI_DRM_TEXTURE,0,&value,4,false) :
            savage3d_mesa_upload(&gpu3d,&c,0,&value,4,0);
        CHECK(e==-EIO && memory3d==before && !locks && !gpu3d.locked);
        if(!access) CHECK(gpu3d.mesa_active && gpu3d.mesa_parked);
        else CHECK(!gpu3d.mesa_active);
        m.reg[0x48c40/4]=saved;
        CHECK(!savage3d_mesa_sync(&gpu3d));finish();
    }
    puts("fx-hlslow texture MMIO liveness: retained claim parked, ordinary upload/read leave, -EIO without copy PASS");
    for (unsigned access=0;access<4;access++) {
        async_prepare3d();
        unsigned reads=m.event_reads;
        CHECK(!savage3d_mesa_queue(&gpu3d,&c,words,ARRAY_SIZE(words)));
        CHECK(gpu3d.mesa_active && gpu3d.mesa_parked && !gpu3d.locked && !locks && accel_inflight && drawing);
        CHECK(test_engine.drm_count==1 && !test_engine.cpu_safe && !test_engine.drm_done && m.event_reads==reads+1);
        CHECK(gpu3d.job_saved==&gpu3d.mesa_saved && gpu3d.dirty && m.reg[SAVAGE3D_BCI_POWER/4]!=0x3f00);
        CHECK(!savage3d_mesa_poll(&gpu3d) && gpu3d.mesa_active && !locks);
        uint32_t invalid[]={0x4bcc8c00,c.front,0x11200040,0,0,0x20002,0x12345678};
        unsigned emitted=writes3d;
        CHECK(savage3d_mesa_queue(&gpu3d,&c,invalid,ARRAY_SIZE(invalid))==-EINVAL && writes3d==emitted);
        uint32_t value=0x33445566;unsigned memory=memory3d;
        CHECK(savage3d_mesa_transfer(&gpu3d,&c,CIUKI_DRM_TEXTURE,1,&value,4,true)==-EINVAL && memory3d==memory);
        async_due3d=m.us+50;
        async_hold3d=false; /* only queued fence is deferred, restore runs normally */
        int e=access==0 ? savage3d_mesa_transfer(&gpu3d,&c,CIUKI_DRM_TEXTURE,0,&value,4,true) :
            access==1 ? savage3d_mesa_transfer(&gpu3d,&c,CIUKI_DRM_FRONT,0,&value,4,false) :
            access==2 ? savage3d_mesa_guards(&gpu3d,&c,true) : savage3d_mesa_sync(&gpu3d);
        CHECK(!e && !async_due3d && test_engine.drm_done==1 && !gpu3d.mesa_active && !gpu3d.dirty && !accel_inflight && !drawing && !locks);
        CHECK(m.reg[0x8128/4]==0x12345678 && m.reg[SAVAGE3D_BCI_POWER/4]==0x3f00);
        if (!access) CHECK(load3d(c.texture,4)==0x33445566);
        if (access==1) CHECK(value==0xffabcdef);
        async_hold3d=false;finish();
    }
    puts("Async owner: durable saved state, deferred return, retained pin, invalid no-write and CPU texture/read/guard barriers with verified restoration PASS");
    unsigned before_words=0,before_reads=0;
    for (unsigned asynchronous=0;asynchronous<2;asynchronous++) {
        async_prepare3d();async_hold3d=false;
        unsigned reads=m.event_reads;
        for (unsigned job=0;job<3;job++) {
            int e=asynchronous ? savage3d_mesa_queue(&gpu3d,&c,words,ARRAY_SIZE(words)) :
                savage3d_mesa_submit(&gpu3d,&c,words,ARRAY_SIZE(words));
            CHECK(!e);
        }
        if (asynchronous) CHECK(gpu3d.mesa_active && !test_engine.drm_done && !locks);
        CHECK(!savage3d_mesa_sync(&gpu3d));
        CHECK(!gpu3d.dirty && !accel_inflight && !drawing && !locks && m.reg[0x8128/4]==0x12345678);
        CHECK(load3d(destination3d(c.front,256,4,0,0),4)==0xffabcdef);
        if (!asynchronous) { before_words=writes3d;before_reads=m.event_reads-reads; }
        else {
            CHECK(before_words==57 && writes3d==35 && before_reads==12 && m.event_reads-reads==4);
            printf("Q3ASYNC_OWNER jobs=3 payload_words=18 before_mmio_words=%u after_mmio_words=%u before_event_reads=%u after_event_reads=%u pixels_equal=1 state_restored=1\n",
                before_words,writes3d,before_reads,m.event_reads-reads);
        }
        finish();
    }
    const struct drm_driver driver={.id=1,.open=async_open3d,.close=async_close3d,.poll=async_poll3d};
    const struct render3d_backend backend={.drm=&driver,.qualified=async_qualified3d,.unreserve=async_unreserve3d};
    for (unsigned retirement=0;retirement<4;retirement++) {
        async_prepare3d();async_frees3d=async_closes3d=async_unreserves3d=0;
        struct render3d_service *s=calloc(1,sizeof(*s));CHECK(s);
        s->backend=&backend;s->device=&gpu3d;s->generation=42;s->admission=true;
        s->host=(struct render3d_host){.alloc=async_alloc3d,.free=async_free3d};
        struct ciuki_drm_info info;
        struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_OPEN,.token=11,.generation=42,
            .width=64,.height=32,.bytes=sizeof(info)};
        CHECK(!drm_dispatch(s,7,&a,&info,sizeof(info),&device,true));
        CHECK(!savage3d_mesa_queue(&gpu3d,&c,words,ARRAY_SIZE(words)));
        CHECK(!async_frees3d && !async_unreserves3d && accel_inflight);
        if (retirement==0) { /* live client, no subsequent control */
            drm_reap(s,async_live3d);CHECK(gpu3d.mesa_active && s->drm);
            async_hold3d=false;
            m.reg[SAVAGE_EVENT_STATUS/4]=async_tag3d;
            /* fx-q3mesa3: a drained stream inside the hold is retired but
             * keeps the claim (no 2D restore, no re-save on the next control). */
            unsigned held_writes=writes3d;
            drm_reap(s,async_live3d);
            CHECK(gpu3d.mesa_active && gpu3d.mesa_parked && !test_engine.drm_count && test_engine.drm_done==test_engine.drm_tail);
            CHECK(writes3d==held_writes && accel_inflight && s->drm);
            m.us=gpu3d.mesa_queued_us+SAVAGE3D_MESA_HOLD_US;
            drm_reap(s,async_live3d);
            CHECK(!gpu3d.mesa_active && !accel_inflight && s->drm && !async_frees3d);
            CHECK(m.reg[0x8128/4]==0x12345678 && m.reg[SAVAGE3D_BCI_POWER/4]==0x3f00);
            CHECK(!drm_close_service(s));
        } else {
            /* The production live predicate covers both lease revocation
             * and process death. Cleanup bypasses revoked qualification. */
            a.kind=CIUKI_DRM_CONTROL;a.bytes=0;
            CHECK(drm_dispatch(s,7,&a,0,0,&device,false)==-EACCES);
            gpu3d.qualified=false;test_engine.render3d_qualified=false;
            async_due3d=m.us+50;
            async_hold3d=false;
            if (retirement==3) { bad_restore3d=true;draw3d=1; }
            drm_reap(s,async_gone3d);
            if (retirement==3) {
                CHECK(s->drm && s->quarantined && !s->admission && !async_frees3d && !async_unreserves3d);
                CHECK(gpu3d.lost && gpu3d.mesa_active && gpu3d.mesa_parked && accel_inflight && drawing && !locks);
                unsigned emitted=writes3d;CHECK(savage3d_mesa_queue(&gpu3d,&c,words,ARRAY_SIZE(words))==-ENODEV && writes3d==emitted);
                /* Host fixture disposal only; production retains this state. */
                bad_restore3d=false;free(s->drm);s->drm=0;
                CHECK(!fbdev_render3d_resume(42));fbdev_render3d_leave();
            }
        }
        if (retirement!=3) CHECK(!s->drm && async_frees3d==1 && async_unreserves3d==1 && !accel_inflight && !drawing);
        free(s);async_hold3d=false;finish();
    }
    puts("Async retirement: periodic idle release, lease revocation/process death mid-batch, cleanup after admission loss and failed-restore client/heap/exclusion retention PASS");
    /* fx-q3mesa3 / fx-agpport Part B: one lease presentation per frame. The
     * per-frame sample of all four planes (4 x 2 pages x 16 words) runs
     * before the copy is queued; the copy joins the Mesa ring and the claim
     * is kept. The front buffer's own pages are two of those eight, sampled
     * again by the next presentation, after this copy has completed (the
     * synchronous path read them a second time in the same call). */
    for (unsigned fault=0;fault<3;fault++) {
        async_prepare3d();async_hold3d=false;
        CHECK(!savage3d_mesa_guards(&gpu3d,&c,true));
        CHECK(!savage3d_mesa_queue(&gpu3d,&c,words,ARRAY_SIZE(words)));
        /* 1: a drawing overrun into a sampled word of the depth plane's
         * trailing guard; 2: into an unsampled word (open/close catch it). */
        uint32_t depth_tail=c.depth+((c.depth_pitch*((c.height+15)&~15u)+4095u)&~4095u);
        if (fault==1) store3d(depth_tail+512,0,4);
        if (fault==2) store3d(depth_tail+516,0,4);
        unsigned accesses=memory3d,copies=scanout_copies3d;
        int e=savage3d_mesa_present(&gpu3d,&c,&device);
        if (fault==1) {
            /* Drained, shared state given back, then charged: the state in
             * which the synchronous presentation found an overrun. */
            CHECK(e==-EIO && gpu3d.guard_offset==depth_tail+512 && scanout_copies3d==copies);
            CHECK(gpu3d.lost && !gpu3d.mesa_active && !gpu3d.dirty && !locks && test_engine.quarantined);
            CHECK(test_engine.drm_done==test_engine.drm_tail && m.reg[0x8128/4]==0x12345678);
            CHECK(savage3d_mesa_present(&gpu3d,&c,&device)==-EOPNOTSUPP && scanout_copies3d==copies);
        }
        else {
            CHECK(!e && scanout_copies3d==copies+1 && memory3d-accesses==8*16);
            CHECK(gpu3d.mesa_active && gpu3d.mesa_parked && !locks && gpu3d.dirty && accel_inflight);
            CHECK(gpu3d.present_ticket==test_engine.drm_tail && test_engine.drm_visible==test_engine.drm_tail);
            CHECK(test_engine.drm_count==2 && !test_engine.drm_done);
            uint32_t pixel;memcpy(&pixel,device.mapped+16*device.pitch+16*4,4);CHECK(pixel==0xffabcdef);
            CHECK(!savage3d_mesa_sync(&gpu3d));
            CHECK(!gpu3d.mesa_active && !gpu3d.dirty && !accel_inflight && !drawing && !locks && m.reg[0x8128/4]==0x12345678);
            CHECK(test_engine.drm_done==gpu3d.present_ticket);
            if (fault==2) CHECK(savage3d_mesa_guards(&gpu3d,&c,false)==-EIO && gpu3d.guard_offset==depth_tail+516);
            if (!fault) printf("Q3MESA3_PRESENT guard_reads=%u (was 128+2048) copies=1 queued=1\n",memory3d-accesses);
        }
        finish();
    }
    puts("fx-q3mesa3 lease presentation: one claim, sampled plane guards, queued copy, overrun detection PASS");
    /* fx-savage16: an RGB565/D16 Mesa client (cpp=zpp=2, 64-pixel tiles)
     * presented to a 16 bpp lease scanout: the private tiled front is
     * copied with the 16-bit descriptors, centred, guards sampled. */
    {
        async_prepare3d_bpp(16);async_hold3d=false;
        struct mesa_drm_config c16={.width=64,.height=32,.color_bits=16,.depth_bits=16,
            .heap_first=0x800000,.heap_bytes=sizeof(ram3d),.front=0x801000,.back=0x811000,
            .depth=0x821000,.texture=0x831000,.texture_bytes=4096,.color_pitch=128,.depth_pitch=128};
        const uint32_t fill16[]={0x4bcc8c00,c16.front,0x11100040,0xabcd,0,0x00020002};
        CHECK(!savage3d_mesa_guards(&gpu3d,&c16,true));
        CHECK(!savage3d_mesa_queue(&gpu3d,&c16,fill16,ARRAY_SIZE(fill16)));
        unsigned copies=scanout_copies3d;
        CHECK(!savage3d_mesa_present(&gpu3d,&c16,&device) && scanout_copies3d==copies+1);
        CHECK(gpu3d.mesa_active && gpu3d.present_ticket==test_engine.drm_tail && !locks);
        /* A 32 bpp client never presents to the 16 bpp scanout: refused
         * before any wait or word, the frame in flight untouched. */
        struct mesa_drm_config c32=async_config3d();
        unsigned emitted=writes3d;
        CHECK(savage3d_mesa_present(&gpu3d,&c32,&device)==-EOPNOTSUPP && writes3d==emitted);
        CHECK(!savage3d_mesa_sync(&gpu3d));
        CHECK(!gpu3d.mesa_active && !gpu3d.dirty && !accel_inflight && !drawing && !locks);
        uint16_t pixel;memcpy(&pixel,device.mapped+16*device.pitch+16*2,2);CHECK(pixel==0xabcd);
        memcpy(&pixel,device.mapped+15*device.pitch+15*2,2);CHECK(pixel==0); /* centring border */
        finish();
    }
    puts("fx-savage16 lease presentation: RGB565 Mesa front to a 16 bpp scanout, 16-bit descriptors, centred, guards PASS");
    /* fx-q3mesa3 cost model: a CPU-bound game's ~22 controls per frame,
     * each stream drained before the worker's next poll. Before: every poll
     * released (2D restore, power back) and every control re-entered
     * (save, power on). After: one release, at the frame's barrier. */
    unsigned cost[2][4];
    for (unsigned held=0;held<2;held++) {
        async_prepare3d();async_hold3d=false;
        unsigned w=writes3d,p=power_writes3d,r=m.status_reads,h=m.half_reads,e=m.event_reads;
        for (unsigned i=0;i<22;i++) {
            CHECK(!savage3d_mesa_queue(&gpu3d,&c,words,ARRAY_SIZE(words)));
            if (!held) m.us=gpu3d.mesa_queued_us+SAVAGE3D_MESA_HOLD_US;
            CHECK(!savage3d_mesa_poll(&gpu3d) && gpu3d.mesa_active==(held!=0) && !locks);
        }
        CHECK(!savage3d_mesa_sync(&gpu3d) && !gpu3d.mesa_active && !gpu3d.dirty && !accel_inflight);
        CHECK(m.reg[0x8128/4]==0x12345678 && m.reg[SAVAGE3D_BCI_POWER/4]==0x3f00);
        CHECK(load3d(destination3d(c.front,256,4,0,0),4)==0xffabcdef);
        cost[held][0]=writes3d-w;cost[held][1]=power_writes3d-p;
        cost[held][2]=(m.status_reads-r)+(m.half_reads-h);cost[held][3]=m.event_reads-e;
        finish();
    }
    CHECK(cost[1][0]<cost[0][0] && cost[1][1]<cost[0][1] && cost[1][2]<cost[0][2]);
    printf("Q3MESA3_HOLD controls=22 bci_words before=%u after=%u power_writes before=%u after=%u status_half_reads before=%u after=%u event_reads before=%u after=%u\n",
        cost[0][0],cost[1][0],cost[0][1],cost[1][1],cost[0][2],cost[1][2],cost[0][3],cost[1][3]);
    puts("fx-q3mesa3 drained-stream hold: tickets retired every poll, one release per frame barrier, state and power restored PASS");
    present_overlap3d();
    present_switch_off3d();
    present_plane3d();
    present_window3d();
    present_convert3d();
    scanout_front3d();   /* fx-q3scanout */
}
