/* Production common presenter + fbdev, independent VRAM pixel model.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_FRAMES_MAIN existing_frames_main
#include "display_present_frames_test.c"
static unsigned r_fills,r_copies,r_writes,r_flips;
static int r_error;
static uint32_t r_end;
static uint32_t r_offscreen(void *ctx,uint32_t *first)
{ (void)ctx; *first=device.height; return r_end; }
static uint8_t *r_at(unsigned x,unsigned y)
{ return (y<device.height ? device.mapped+(size_t)y*device.pitch : flip_vram+(size_t)(y-device.height)*device.pitch)+x*(device.bpp/8); }
static int r_fill(void *ctx,const struct fb_rect *r,uint32_t colour)
{
    (void)ctx; r_fills++; if (r_error) return r_error;
    for (int y=0;y<r->height;y++) for (int x=0;x<r->width;x++)
        for (unsigned b=0;b<device.bpp/8;b++) r_at((unsigned)(r->x+x),(unsigned)(r->y+y))[b]=(uint8_t)(colour>>(b*8));
    return 0;
}
static int r_copy(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{
    (void)ctx; r_copies++; if (r_error) return r_error;
    for (int i=0;i<r->height;i++) {
        int j=y>r->y ? r->height-1-i : i;
        memmove(r_at((unsigned)x,(unsigned)(y+j)),r_at((unsigned)r->x,(unsigned)(r->y+j)),(size_t)r->width*(device.bpp/8));
    }
    return 0;
}
static int r_write(void *ctx,const struct fb_rect *r,const struct fb_rect *clip,const void *rows,uint32_t stride)
{
    (void)ctx; assert(!memcmp(r,clip,sizeof(*r))); r_writes++; if (r_error) return r_error;
    for (int i=0;i<r->height;i++) memcpy(r_at((unsigned)r->x,(unsigned)(r->y+i)),(const uint8_t *)rows+(size_t)i*stride,(size_t)r->width*(device.bpp/8));
    return 0;
}
static int r_flip(void *ctx,uint32_t row,bool wait)
{ (void)ctx; (void)wait; r_flips++; if (r_error) return r_error; flip_row_shown=row; return 0; }
static int r_call(struct ciuki_present2d *q)
{
    memcpy(user+64,q,sizeof(*q));
    struct ciuki_w32_display_args a={.action=W32_DISPLAY_SURFACE,.token=held.token,.generation=held.generation,
        .address=64,.count=sizeof(*q)};
    assert(ciuki_w32_display_record_valid(&a));
    w32_display_call(&game_thread,&a);
    memcpy(q,user+64,sizeof(*q));
    assert(!pins_live && !frame_running && !game_thread.cleanup);
    return (int)a.error;
}
static uint32_t r_create(unsigned kind,unsigned w,unsigned h)
{
    struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_CREATE,.source=kind,.width=w,.height=h};
    assert(!r_call(&q) && q.id && q.pitch==device.pitch); return q.id;
}
static int r_drm(void *opaque,uint32_t pid,struct ciuki_w32_render3d_args *r,void *data,uint32_t bytes,const struct fb_device *fb)
{ (void)opaque;(void)pid;(void)r;(void)data;(void)bytes;(void)fb;return 0; }
static void run_visible(void)
{
    lease_extra=0;
    lease_mode(0x111,(struct ciuki_present_surface){640,480,1280,640*480*2,CIUKI_PRESENT_RGB565},1);
    struct accel_ops engine={.sync=fake_sync,.cpu_ready=fake_ready,.capabilities=fake_caps,.stop=fake_stop,
        .fill_rect=r_fill,.copy_rect=r_copy};
    acceleration=&engine;
    uint32_t id=r_create(0,640,480);
    assert(!resident_find(id)->row);
    struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_CREATE,.source=1,.width=640,.height=480};
    assert(r_call(&q)==ENOMEM); /* no invented heap behind a missing callback */
    q=(struct ciuki_present2d){.size=sizeof(q),.operation=CIUKI_PRESENT2D_FILL,.id=id,.width=640,.height=480,.colour=0x5a39};
    assert(!r_call(&q) && device.mapped[0]==0x39);
    unsigned writes=r_writes;
    q.operation=CIUKI_PRESENT2D_SHOW;
    assert(!r_call(&q) && r_writes==writes);
    q.operation=CIUKI_PRESENT2D_WRITE; q.x=3;q.y=5;q.width=7;q.height=3;q.pitch=16;q.address=USER_BASE;
    memset(user_frame,0x71,4096);
    assert(!r_call(&q) && device.mapped[5*device.pitch+6]==0x71 && device.mapped[5*device.pitch+4]==0x39);
    acceleration=0; unlease();
}
static void run_resident(unsigned depth,bool flips)
{
    lease_extra=depth==8 ? 0x105 : 0;
    lease_mode(depth==8 ? 0x105 : depth==16 ? 0x111 : 0x112,
        (struct ciuki_present_surface){640,480,640*(depth/8),640*480*(depth/8),depth==8 ? CIUKI_PRESENT_INDEX8 : depth==16 ? CIUKI_PRESENT_RGB565 : CIUKI_PRESENT_XRGB8888},1);
    struct accel_ops engine={.sync=fake_sync,.cpu_ready=fake_ready,.capabilities=fake_caps,.stop=fake_stop,
        .copy_rect=r_copy,.fill_rect=r_fill,.write_rect=r_write,.offscreen=r_offscreen,.flip=flips ? r_flip : 0,.panic_home=fake_panic_home};
    acceleration=&engine; r_end=device.height*5; r_error=0;
    flip_vram_bytes=(size_t)device.pitch*(r_end-device.height); flip_vram=calloc(1,flip_vram_bytes); assert(flip_vram);
    capture_window=0; capture_capacity=0; reserve_hook=capture_reserve;
    if (g_boot.display.vram_bytes<device.pitch*r_end) g_boot.display.vram_bytes=device.pitch*r_end;
    if (depth!=8) {
        uint8_t red_pos=device.red_pos; device.red_pos^=1;
        struct ciuki_present2d wrong={.size=sizeof(wrong),.operation=CIUKI_PRESENT2D_CREATE,.width=640,.height=480};
        assert(r_call(&wrong)==EOPNOTSUPP);device.red_pos=red_pos;
    }
    uint32_t primary_id=r_create(0,640,480), back=r_create(1,640,480);
    assert(r_create(0,640,480)==primary_id);
    struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_FILL,.id=back,.width=640,.height=480,.colour=0x5a39};
    unsigned reads_before=read_bytes;
    unsigned copies=r_copies;
    assert(!r_call(&q) && read_bytes==reads_before && r_copies==copies);
    q.operation=CIUKI_PRESENT2D_COPY; q.id=primary_id; q.source=back;
    assert(!r_call(&q) && read_bytes==reads_before && r_copies==copies+1);
    q.operation=CIUKI_PRESENT2D_SHOW;
    unsigned flips_before=r_flips;
    assert(!r_call(&q) && !awaiting_first_frame && read_bytes==reads_before);
    if (flips) assert(r_flips==flips_before+1 && flip_row_shown);
    else assert(device.mapped[0]==0x39);
    /* A second present never transfers pixels over the CPU/frame boundary. */
    unsigned writes=r_writes;
    assert(!r_call(&q) && r_writes==writes && read_bytes==reads_before);
    capture_user=calloc(1,4096); capture_user_bytes=4096;
    q.operation=CIUKI_PRESENT2D_READ; q.width=7; q.height=3; q.x=3; q.y=5; q.address=CAPTURE_USER; q.pitch=32;
    assert(!r_call(&q));
    for (unsigned y=0;y<3;y++) for (unsigned x=0;x<7;x++) assert(capture_user[y*32+x*(depth/8)]==0x39);
    free(capture_user); capture_user=0; capture_user_bytes=0;
    memset(user_frame,0x71,4096);
    q.operation=CIUKI_PRESENT2D_WRITE; q.address=USER_BASE;
    assert(!r_call(&q) && read_bytes-reads_before==7u*3u*(depth/8));
    struct resident_surface *s=resident_find(primary_id); assert(s);
    assert(r_at(3,s->row+5)[0]==0x71 && r_at(2,s->row+5)[0]==0x39);
    if (depth!=8) {
        /* Software gamma reads VRAM only when requested, keeps its raw
         * contents and resumes the zero-copy hardware path at identity. */
        for (unsigned y=0;y<device.height;y++) memcpy(user_frame+y*held.surface.pitch,r_at(0,s->row+y),device.width*(depth/8));
        for (unsigned i=0;i<256;i++) gamma.red[i]=(uint16_t)((255-i)*257);
        reference(NULL);
        struct ciuki_present2d show={.size=sizeof(show),.operation=CIUKI_PRESENT2D_SHOW,.id=primary_id,.width=640,.height=480};
        assert(!r_call(&show)); same("resident software gamma");
        for (unsigned i=0;i<256;i++) gamma.red[i]=(uint16_t)(i*257);
        assert(!r_call(&show) && !strcmp(record.path,"resident") && !record.bytes);
    }
    uint32_t cursor[4]={0xffffffff,0xff123456,0xff654321,0xff000000};
    assert(!fbdev_cursor_argb(device.generation,12,10,2,2,true,cursor));
    struct ciuki_present2d under={.size=sizeof(under),.operation=CIUKI_PRESENT2D_FILL,.id=primary_id,
        .x=12,.y=10,.width=2,.height=2,.colour=0x4433};
    assert(!r_call(&under));
    capture_user=calloc(1,64);capture_user_bytes=64;
    under.operation=CIUKI_PRESENT2D_READ;under.address=CAPTURE_USER;under.pitch=16;
    assert(!r_call(&under) && capture_user[0]==0x33); /* no pointer pixels */
    free(capture_user);capture_user=0;capture_user_bytes=0;
    assert(!fbdev_cursor_argb(device.generation,12,10,2,2,false,cursor));
    q.operation=CIUKI_PRESENT2D_FILL; q.address=q.pitch=0; q.x=639; q.width=2;
    unsigned fills=r_fills;
    assert(r_call(&q)==EINVAL && r_fills==fills);
    q.x=0; q.width=4; r_error=-EIO;
    assert(r_call(&q)==EIO && r_fills==fills+1); r_error=0;
    video_cache_epoch++;
    fills=r_fills; assert(r_call(&q)==EAGAIN && r_fills==fills);
    uint32_t renewed=r_create(0,640,480); assert(renewed!=primary_id);
    assert(!r_at(3,resident_find(renewed)->row+5)[0]); /* reused VRAM is cleared before publication */
    struct ciuki_w32_render3d_args drm={.token=held.token,.generation=held.generation,.width=640,.height=480,.kind=CIUKI_DRM_OPEN};
    assert(!display_present_drm_control(0,other.pid,&drm,0,0,r_drm) && resident_gpu_opens==1 && !resident_ready);
    struct ciuki_present2d probe={.size=sizeof(probe),.operation=CIUKI_PRESENT2D_CREATE,.width=640,.height=480};
    assert(r_call(&probe)==EOPNOTSUPP);
    drm.kind=CIUKI_DRM_CLOSE;
    assert(!display_present_drm_control(0,other.pid,&drm,0,0,r_drm) && !resident_gpu_opens);
    assert(r_create(0,640,480)!=renewed); /* a board query does not disable 2D for the lease */
    /* Revocation closes both the tuple and every surface handle. */
    fbdev_scanout_home(); assert(!flip_row_shown || !flips);
    acceleration=0;
    struct ciuki_w32_display_args revoke_args=held; revoke_args.action=W32_DISPLAY_REVOKE;
    w32_display_call(&desk_thread,&revoke_args);
    if (revoke_args.error) fprintf(stderr,"revoke depth=%u flip=%u error=%u record=%s\n",depth,flips,revoke_args.error,revoke_record);
    assert(!revoke_args.error && !display_present_active());
    assert(r_call(&q)==EACCES);
    acceleration=0; free(flip_vram); flip_vram=0; flip_vram_bytes=0;
    reserve_hook=0; capture_window=0;
}
int main(void)
{
    run_visible();
    for (unsigned bpp=8;bpp<=32;bpp*=2) { run_resident(bpp,true); run_resident(bpp,false); }
    free(expected); free(aperture); free(window); free(firmware_window);
    puts("PASS fx-hlaccel resident primary: visible-only and offscreen 8/16/32-bpp engine fill/copy, hardware flips, blit-only engines, bounded native Lock read/write, shared GDI/DD primary, software gamma, software pointer, failed engine never replayed, bounds/epoch/revoke, GL query OPEN/CLOSE, zero CPU frame uploads");
    return 0;
}
