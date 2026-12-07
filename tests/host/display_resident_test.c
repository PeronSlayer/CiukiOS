/* Production common presenter + fbdev, independent VRAM pixel model.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_FRAMES_MAIN existing_frames_main
#include "display_present_frames_test.c"
static unsigned r_fills,r_copies,r_writes,r_flips;
static int r_error,r_upload_error;
static unsigned r_flip_after_error;
static uint64_t r_wait_us;
static bool r_engine_busy;
static unsigned r_syncs;
static int r_sync(void *ctx)
{
    (void)ctx;r_syncs++;
    /* A real drain finishes queued work; it is not a free readiness poll. */
    if (r_engine_busy) { r_wait_us+=80000;r_engine_busy=false; }
    return 0;
}
static bool r_ready(void *ctx) { (void)ctx;return !r_engine_busy; }
static bool r_frame_probe,r_visible_write_unsupported,r_gamma_home_probe;
static uint32_t r_end;
static unsigned r_releases,r_offscreen_calls;
static int r_release_error;
static uint32_t r_release_expected_row;
static int r_flip(void *,uint32_t,bool);
static int r_release(void *ctx)
{
    (void)ctx;assert(presenter.owner && !drawing && !accel_inflight);
    r_releases++;
    assert(scanout_row==r_release_expected_row && flip_row_shown==r_release_expected_row);
    if (r_release_error) return r_release_error;
    if(r_release_expected_row)assert(!r_flip(ctx,0,true));
    r_end=0;return 0;
}
static uint32_t r_offscreen(void *ctx,uint32_t *first)
{ (void)ctx;r_offscreen_calls++; *first=device.height; return r_end; }
static uint8_t *r_at(unsigned x,unsigned y)
{ return (y<device.height ? device.mapped+(size_t)y*device.pitch : flip_vram+(size_t)(y-device.height)*device.pitch)+x*(device.bpp/8); }
/* Independent cache-alias boundary: the proof covers complete pages even
 * when a read starts at an odd resident row, and precedes either mapping. */
static bool r_alias_probe,r_alias_wc,r_alias_uc;
static uint32_t r_alias_base,r_alias_span,r_alias_phys,r_alias_bytes;
static unsigned r_wc_proofs,r_uc_proofs,r_wc_maps;
static bool r_cache_alias(uint32_t phys,uint32_t bytes,uint32_t flags)
{
    assert(!(phys&4095u) && bytes && !(bytes&4095u));
    assert(flags==0 || flags==(PTE_PCD|PTE_PWT));
    if (r_alias_probe) {
        assert(phys==r_alias_base && bytes==r_alias_span);
        if (!flags) { r_wc_proofs++;return r_alias_wc; }
        r_uc_proofs++;return r_alias_uc;
    }
    assert(phys>=PAGE_ALIGN_DOWN(device.phys+device.height*device.pitch) &&
        (uint64_t)phys+bytes<=PAGE_ALIGN_UP((uint64_t)device.phys+r_end*device.pitch));
    return flags==(PTE_PCD|PTE_PWT);
}
void *vmm_alias_write_combined(void *p,uint32_t capacity,uint32_t phys,uint32_t bytes)
{
    assert(r_alias_probe && r_alias_wc && r_wc_proofs && !r_uc_proofs);
    assert(p==capture_token && capacity==change_capacity && phys==r_alias_phys && bytes==r_alias_bytes);
    r_wc_maps++;
    return flip_vram+(phys-device.phys-device.height*device.pitch);
}
static int r_fill(void *ctx,const struct fb_rect *r,uint32_t colour)
{
    (void)ctx; r_fills++; if (r_error) return r_error;
    for (int y=0;y<r->height;y++) for (int x=0;x<r->width;x++)
        for (unsigned b=0;b<device.bpp/8;b++) r_at((unsigned)(r->x+x),(unsigned)(r->y+y))[b]=(uint8_t)(colour>>(b*8));
    return 0;
}
static int r_copy(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{
    (void)ctx; r_copies++; if (r_frame_probe) assert(frame_running);
    if (r_error) return r_error;
    for (int i=0;i<r->height;i++) {
        int j=y>r->y ? r->height-1-i : i;
        memmove(r_at((unsigned)x,(unsigned)(y+j)),r_at((unsigned)r->x,(unsigned)(r->y+j)),(size_t)r->width*(device.bpp/8));
    }
    return 0;
}
static int r_write(void *ctx,const struct fb_rect *r,const struct fb_rect *clip,const void *rows,uint32_t stride)
{
    (void)ctx; assert(!memcmp(r,clip,sizeof(*r))); r_writes++;
    if (r_error || r_upload_error) return r_error ? r_error : r_upload_error;
    if (r_visible_write_unsupported && r->y<(int32_t)device.height) return -EOPNOTSUPP;
    for (int i=0;i<r->height;i++) memcpy(r_at((unsigned)r->x,(unsigned)(r->y+i)),(const uint8_t *)rows+(size_t)i*stride,(size_t)r->width*(device.bpp/8));
    return 0;
}
static int r_flip(void *ctx,uint32_t row,bool wait)
{
    (void)ctx;r_flips++;
    if (wait) r_wait_us+=16667;
    if (r_gamma_home_probe && !row) assert(frame_running && wait);
    if (r_frame_probe && !row) {
        assert(frame_running && wait);
        if (resident[0].id) assert(resident[0].row); /* location published after latch */
    }
    if (r_error) return r_error;
    flip_row_shown=row;
    if (r_flip_after_error) { r_flip_after_error--;return -ETIMEDOUT; }
    return 0;
}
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
static void failed_flip_recovery(void)
{
    lease_mode(0x111,(struct ciuki_present_surface){640,480,1280,640*480*2,CIUKI_PRESENT_RGB565},1);
    struct accel_ops engine={.sync=fake_sync,.cpu_ready=fake_ready,.capabilities=fake_caps,.stop=fake_stop,
        .copy_rect=r_copy,.fill_rect=r_fill,.offscreen=r_offscreen,.flip=r_flip};
    acceleration=&engine;r_end=device.height*5;r_error=0;
    flip_vram_bytes=(size_t)device.pitch*(r_end-device.height);flip_vram=calloc(1,flip_vram_bytes);assert(flip_vram);
    uint32_t front=r_create(0,640,480),back=r_create(1,640,480);
    struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_SHOW,.id=front,.width=640,.height=480};
    assert(!r_call(&q));uint32_t former=scanout_row,target=resident_find(back)->row;
    /* The failed target was programmed, then the retrace wait timed out.
     * Recovery must restore the former front, or block all further work. */
    q.id=back;r_flip_after_error=2;assert(r_call(&q)==ETIMEDOUT);
    assert(resident[0].id==front);
    q.id=front;assert(!r_call(&q));
    assert(flip_row_shown==former && scanout_row==former);
    q.id=back;q.operation=CIUKI_PRESENT2D_DESTROY;assert(!r_call(&q));
    uint32_t replacement=r_create(1,640,480);
    assert(resident_find(replacement)->row==target && flip_row_shown==former);
    /* Keep recovery broken through destroy/reallocate. No clear may touch
     * a potentially displayed allocation until a checked recovery passes. */
    q=(struct ciuki_present2d){.size=sizeof(q),.operation=CIUKI_PRESENT2D_SHOW,.id=replacement,.width=640,.height=480};
    r_flip_after_error=100;assert(r_call(&q)==ETIMEDOUT);
    q.operation=CIUKI_PRESENT2D_DESTROY;assert(!r_call(&q));
    unsigned fills=r_fills;
    q=(struct ciuki_present2d){.size=sizeof(q),.operation=CIUKI_PRESENT2D_CREATE,.source=1,.width=640,.height=480};
    assert(r_call(&q)==ETIMEDOUT && r_fills==fills);
    r_flip_after_error=0;assert(!r_call(&q) && flip_row_shown==former);
    unlease();acceleration=0;free(flip_vram);flip_vram=0;flip_vram_bytes=0;
    puts("PASS post-display-start timeout: former SHOW recovers hardware, failed recovery blocks reuse");
}
static void resident_flip_flags(void)
{
    lease_extra=0;
    lease_mode(0x111,(struct ciuki_present_surface){640,480,1280,640*480*2,CIUKI_PRESENT_RGB565},1);
    struct accel_ops engine={.sync=r_sync,.cpu_ready=r_ready,.capabilities=fake_caps,.stop=fake_stop,
        .copy_rect=r_copy,.fill_rect=r_fill,.offscreen=r_offscreen,.flip=r_flip};
    acceleration=&engine;r_end=device.height*5;r_error=0;
    flip_vram_bytes=(size_t)device.pitch*(r_end-device.height);flip_vram=calloc(1,flip_vram_bytes);assert(flip_vram);
    capture_window=0;reserve_hook=capture_reserve;cache_alias_hook=r_cache_alias;
    uint32_t ids[]={r_create(0,640,480),r_create(1,640,480)};
    struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_SHOW,.id=ids[0],.width=640,.height=480};
    uint64_t before=r_wait_us;assert(!r_call(&q) && r_wait_us==before+16667);
    for (unsigned flags=1;flags<=3;flags++) {
        before=r_wait_us;q.flags=flags;q.id=resident[0].id==ids[0] ? ids[1]:ids[0];
        assert(!r_call(&q) && r_wait_us==before);
    }
    uint32_t front=resident[0].id;unsigned flips=r_flips;
    r_engine_busy=true;q.flags=2;q.id=front==ids[0] ? ids[1]:ids[0];
    assert(r_call(&q)==EBUSY && r_wait_us==before && r_flips==flips && resident[0].id==front);
    r_engine_busy=false;
    uint32_t cursor[4]={0xffffffff,0xff123456,0xff654321,0xff000000};
    assert(!fbdev_cursor_argb(device.generation,12,10,2,2,true,cursor));
    unsigned slot=lsc_shown();
    assert(lsc.sw && lsc.page[slot].drawn && !lsc.excluded);
    for (unsigned flags=2;flags<=3;flags++) {
        struct resident_surface saved[32];memcpy(saved,resident,sizeof(saved));
        struct fbdev_lease_cursor_stats stats=lsc.stats;
        uint8_t pixels[4];memcpy(pixels,r_at(12,scanout_row+10),sizeof(pixels));
        uint32_t row=scanout_row,shown=flip_row_shown;
        unsigned syncs=r_syncs,queries=r_offscreen_calls,copies=r_copies;
        unsigned fills=r_fills,writes=r_writes;
        before=r_wait_us;flips=r_flips;
        r_engine_busy=true;q.flags=flags;
        int error=r_call(&q);
        if (error!=EBUSY || r_wait_us!=before)
            fprintf(stderr,"drawn cursor DONOTWAIT: error=%d wait_us=%llu flips=%u\n",
                error,(unsigned long long)(r_wait_us-before),r_flips-flips);
        assert(error==EBUSY && r_wait_us==before && r_syncs==syncs && r_engine_busy);
        assert(r_flips==flips && r_copies==copies && r_fills==fills && r_writes==writes && r_offscreen_calls==queries);
        assert(scanout_row==row && flip_row_shown==shown && !memcmp(saved,resident,sizeof(saved)));
        assert(lsc.page[slot].drawn && !lsc.excluded && !memcmp(&stats,&lsc.stats,sizeof(stats)));
        assert(!memcmp(pixels,r_at(12,row+10),sizeof(pixels)));
    }
    /* The same request succeeds once idle; a blocking flip really drains
     * the 80-ms workload, proving the refusal above cannot hide a wait. */
    r_engine_busy=false;assert(!r_call(&q) && r_wait_us==before && resident[0].id==q.id);
    q.flags=0;q.id=front;r_engine_busy=true;before=r_wait_us;
    assert(!r_call(&q) && !r_engine_busy && r_wait_us==before+80000+16667);
    q.flags=4;assert(r_call(&q)==EINVAL);
    q.flags=1;q.operation=CIUKI_PRESENT2D_FILL;assert(r_call(&q)==EINVAL);
    unlease();acceleration=0;free(flip_vram);flip_vram=0;flip_vram_bytes=0;
    reserve_hook=NULL;capture_window=NULL;cache_alias_hook=NULL;
    puts("PASS resident wire flags: blocking waits 16667 us, NOVSYNC/DONOTWAIT 0 us, busy has no submission or association change");
    puts("PASS drawn software cursor DONOTWAIT: busy 0 us, no sync/preparation/front change; idle retry 0 us; blocking busy flip 96667 us");
}
static void r_raw_is(uint32_t id,const uint8_t *raw)
{
    capture_user=malloc(held.surface.size);assert(capture_user);capture_user_bytes=held.surface.size;
    struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_READ,.id=id,
        .width=device.width,.height=device.height,.pitch=held.surface.pitch,.address=CAPTURE_USER};
    assert(!r_call(&q) && !memcmp(capture_user,raw,held.surface.size));
    free(capture_user);capture_user=NULL;capture_user_bytes=0;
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
static void run_offscreen_first(void)
{
    lease_extra=0;
    lease_mode(0x111,(struct ciuki_present_surface){640,480,1280,640*480*2,CIUKI_PRESENT_RGB565},1);
    struct accel_ops engine={.sync=fake_sync,.cpu_ready=fake_ready,.capabilities=fake_caps,.stop=fake_stop,
        .copy_rect=r_copy,.fill_rect=r_fill,.write_rect=r_write,.offscreen=r_offscreen,.flip=r_flip,.panic_home=fake_panic_home};
    acceleration=&engine;r_end=device.height*3;r_error=0;
    flip_vram_bytes=(size_t)device.pitch*(r_end-device.height);flip_vram=calloc(1,flip_vram_bytes);assert(flip_vram);
    uint32_t id=r_create(CIUKI_PRESENT2D_OFFSCREEN,640,480);
    struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_FILL,.id=id,
        .width=640,.height=480,.colour=0x5a39};
    assert(!r_call(&q) && !resident[0].id);q.operation=CIUKI_PRESENT2D_SHOW;assert(!r_call(&q));
    struct resident_surface saved=*resident_find(id);
    uint32_t epoch=video_cache_epoch;
    assert(resident[0].id==id && saved.row && flip_row_shown==saved.row);
    assert(r_create(CIUKI_PRESENT2D_PRIMARY,640,480)==id);
    memset(user_frame,0x23,held.surface.size);reference(NULL);
    unsigned copies=r_copies,flips=r_flips;
    r_frame_probe=true;assert(!present(0,0));r_frame_probe=false;
    assert(r_copies==copies+1 && r_flips==flips+1 && !flip_row_shown && !scanout_row);
    assert(resident_ready && resident[0].id==id && resident_epoch==epoch && video_cache_epoch==epoch);
    uint32_t old_row=saved.row;saved.row=0;
    assert(!memcmp(resident_find(id),&saved,sizeof(saved)) && !flip_on && !lease_flip.row);
    same("RAM FRAME homes an offscreen-first scanout");
    for (unsigned y=0;y<saved.height;y++) for (unsigned x=0;x<saved.width;x++)
        assert(r_at(x,old_row+y)[0]==0x39 && r_at(x,old_row+y)[1]==0x5a);
    assert(!r_call(&q) && !flip_row_shown); /* the same primary now owns row 0 */
    unlease();acceleration=0;free(flip_vram);flip_vram=0;flip_vram_bytes=0;
}
static void run_rotating_primary(bool flips)
{
    lease_extra=0;
    lease_mode(0x111,(struct ciuki_present_surface){640,480,1280,640*480*2,CIUKI_PRESENT_RGB565},1);
    struct accel_ops engine={.sync=fake_sync,.cpu_ready=fake_ready,.capabilities=fake_caps,.stop=fake_stop,
        .copy_rect=r_copy,.fill_rect=r_fill,.write_rect=r_write,.offscreen=r_offscreen,
        .flip=flips ? r_flip : NULL,.panic_home=fake_panic_home};
    acceleration=&engine;r_end=device.height*5;r_error=0;
    flip_vram_bytes=(size_t)device.pitch*(r_end-device.height);flip_vram=calloc(1,flip_vram_bytes);assert(flip_vram);
    uint32_t ids[3];ids[0]=r_create(CIUKI_PRESENT2D_PRIMARY,640,480);
    for (unsigned i=1;i<3;i++) ids[i]=r_create(CIUKI_PRESENT2D_OFFSCREEN,640,480);
    uint32_t colours[3]={0x1b2c,0x3d4e,0x5f61},rows[3];
    struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_FILL,.width=640,.height=480};
    for (unsigned i=0;i<3;i++) {
        rows[i]=resident_find(ids[i])->row;q.id=ids[i];q.colour=colours[i];assert(!r_call(&q));
    }
    uint32_t epoch=video_cache_epoch;
    const unsigned order[4]={2,1,0,2};
    q.operation=CIUKI_PRESENT2D_SHOW;q.colour=0;
    for (unsigned n=0;n<4;n++) {
        unsigned front=order[n];q.id=ids[front];assert(!r_call(&q));
        assert(resident[0].id==ids[front] && r_create(CIUKI_PRESENT2D_PRIMARY,640,480)==ids[front]);
        assert(video_cache_epoch==epoch && resident_epoch==epoch);
        for (unsigned i=0;i<3;i++) assert(resident_find(ids[i])->row==rows[i]);
        unsigned shown=flips ? rows[front] : 0;
        assert(flip_row_shown==shown && r_at(0,shown)[0]==(uint8_t)colours[front]);
        assert(r_at(0,shown)[1]==(uint8_t)(colours[front]>>8));
    }
    /* A metadata lookup can race a completed Flip on another thread.
     * Its old-front proof refuses COPY and SHOW before any engine access. */
    unsigned proof_copies=r_copies,proof_flips=r_flips,proof_fills=r_fills,proof_writes=r_writes;
    struct ciuki_present2d stale={.size=sizeof(stale),.operation=CIUKI_PRESENT2D_COPY,
        .id=ids[0],.source=ids[1],.primary=ids[0],.width=640,.height=480};
    assert(r_call(&stale)==EAGAIN);
    stale.operation=CIUKI_PRESENT2D_SHOW;assert(r_call(&stale)==EAGAIN);
    assert(r_copies==proof_copies && r_flips==proof_flips && r_fills==proof_fills && r_writes==proof_writes);
    assert(resident[0].id==ids[2] && r_create(CIUKI_PRESENT2D_PRIMARY,640,480)==ids[2]);
    /* A refused hardware flip or primary blit never changes front identity
     * or replays the operation through a second presentation path. */
    struct resident_surface slots[32];memcpy(slots,resident,sizeof(slots));
    unsigned copies=r_copies,shown_flips=r_flips,writes=r_writes;
    q.id=ids[0];r_error=-EIO;assert(r_call(&q)==EIO);r_error=0;
    assert(!memcmp(slots,resident,sizeof(slots)) && r_create(CIUKI_PRESENT2D_PRIMARY,640,480)==ids[2]);
    assert(r_copies==copies+(flips ? 0u : 1u) && r_flips==shown_flips+(flips ? 2u : 0u) && r_writes==writes);
    /* The RAM bridge must copy the current front C, rather than the first
     * created primary A, while A/B retain both their IDs and pixel rows. */
    for (unsigned y=0;y<device.height;y++)
        memcpy(user_frame+y*held.surface.pitch,r_at(0,rows[2]+y),device.width*2);
    fill_damage(11,19,5,3);reference(NULL);
    uint8_t *saved_vram=malloc(flip_vram_bytes);assert(saved_vram);memcpy(saved_vram,flip_vram,flip_vram_bytes);
    copies=r_copies;r_frame_probe=true;assert(!present(pack(19,11),pack(3,5)));r_frame_probe=false;
    assert(r_copies==copies+1 && !scanout_row && !flip_row_shown && !flip_on && !lease_flip.row);
    assert(resident[0].id==ids[2] && !resident[0].row && r_create(CIUKI_PRESENT2D_PRIMARY,640,480)==ids[2]);
    for (unsigned i=0;i<2;i++) assert(resident_find(ids[i])->row==rows[i]);
    slots[0].row=0;assert(!memcmp(slots,resident,sizeof(slots)) && video_cache_epoch==epoch);
    assert(!memcmp(saved_vram,flip_vram,flip_vram_bytes));free(saved_vram);
    same("RAM FRAME follows the rotating three-buffer shared primary");
    uint8_t *old_front=malloc(held.surface.size);assert(old_front);
    for (unsigned y=0;y<device.height;y++)
        memcpy(old_front+y*held.surface.pitch,device.mapped+y*device.pitch,device.width*2);
    q.id=ids[0];assert(!r_call(&q));
    assert(resident[0].id==ids[0] && r_create(CIUKI_PRESENT2D_PRIMARY,640,480)==ids[0]);
    assert(resident_find(ids[2])->row==(flips ? 0u : rows[2]));
    for (unsigned y=0;y<device.height;y++)
        memcpy(user_frame+y*held.surface.pitch,r_at(0,rows[0]+y),device.width*2);
    fill_damage(5,7,3,2);reference(NULL);
    copies=r_copies;r_frame_probe=true;assert(!present(pack(7,5),pack(2,3)));r_frame_probe=false;
    assert(r_copies==copies+(flips ? 2u : 1u) && resident[0].id==ids[0] && !resident[0].row);
    assert(r_create(CIUKI_PRESENT2D_PRIMARY,640,480)==ids[0] && video_cache_epoch==epoch);
    assert(resident_find(ids[1])->row==rows[1] && resident_find(ids[2])->row==rows[2]);
    for (unsigned y=0;y<device.height;y++)
        assert(!memcmp(r_at(0,rows[2]+y),old_front+y*held.surface.pitch,device.width*2));
    free(old_front);
    same("flip FRAME flip-other FRAME preserves all three resident buffers");
    unlease();acceleration=0;free(flip_vram);flip_vram=0;flip_vram_bytes=0;
}
static void run_full_heap(bool flips)
{
    lease_extra=0;
    lease_mode(0x111,(struct ciuki_present_surface){640,480,1280,640*480*2,CIUKI_PRESENT_RGB565},1);
    struct accel_ops engine={.sync=fake_sync,.cpu_ready=fake_ready,.capabilities=fake_caps,.stop=fake_stop,
        .copy_rect=r_copy,.fill_rect=r_fill,.write_rect=r_write,.offscreen=r_offscreen,
        .flip=flips ? r_flip : NULL,.panic_home=fake_panic_home};
    acceleration=&engine;r_end=device.height*3;r_error=0;
    flip_vram_bytes=(size_t)device.pitch*(r_end-device.height);flip_vram=calloc(1,flip_vram_bytes);assert(flip_vram);
    uint32_t first=r_create(CIUKI_PRESENT2D_PRIMARY,640,480),second=r_create(CIUKI_PRESENT2D_OFFSCREEN,640,480);
    struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_FILL,.id=second,
        .width=640,.height=480,.colour=0x5a39};assert(!r_call(&q));
    q.id=first;q.colour=0x1b2c;assert(!r_call(&q));q.operation=CIUKI_PRESENT2D_SHOW;assert(!r_call(&q));
    memset(user_frame,0x23,held.surface.size);assert(!present(0,0));
    uint32_t blocker=r_create(CIUKI_PRESENT2D_OFFSCREEN,640,480);
    q.operation=CIUKI_PRESENT2D_FILL;q.id=blocker;q.colour=0x7d26;assert(!r_call(&q));
    assert(!resident_find(first)->row && resident_find(second)->row==2*device.height && resident_find(blocker)->row==device.height);
    uint32_t epoch=video_cache_epoch;
    unsigned queries=r_offscreen_calls,copies=r_copies,shown_flips=r_flips;
    assert(fbdev_resident_can_flip(device.generation,epoch)==flips);
    assert(!fbdev_resident_can_flip(device.generation+1,epoch) && !fbdev_resident_can_flip(device.generation,epoch+1));
    assert(r_offscreen_calls==queries && r_copies==copies && r_flips==shown_flips);
    size_t visible_bytes=(size_t)device.pitch*device.height;
    uint8_t *saved_visible=malloc(visible_bytes),*saved_vram=malloc(flip_vram_bytes);assert(saved_visible && saved_vram);
    memcpy(saved_visible,device.mapped,visible_bytes);memcpy(saved_vram,flip_vram,flip_vram_bytes);
    struct resident_surface slots[32];memcpy(slots,resident,sizeof(slots));
    q.operation=CIUKI_PRESENT2D_SHOW;q.id=second;
    assert(r_call(&q)==(flips ? 0 : ENOMEM));
    if (flips) {
        assert(r_flips==shown_flips+1 && r_copies==copies && resident[0].id==second);
        assert(resident_find(first)->row==0 && flip_row_shown==2*device.height);
        memcpy(slots,resident,sizeof(slots));
        assert(present(0,0)==ENOMEM); /* no free page for the row-zero owner */
    }
    assert(!memcmp(slots,resident,sizeof(slots)) && !memcmp(saved_visible,device.mapped,visible_bytes));
    assert(!memcmp(saved_vram,flip_vram,flip_vram_bytes) && video_cache_epoch==epoch && r_copies==copies);
    struct ciuki_present2d destroy={.size=sizeof(destroy),.operation=CIUKI_PRESENT2D_DESTROY,.id=blocker};assert(!r_call(&destroy));
    copies=r_copies;
    if (!flips) {
        assert(!r_call(&q) && r_copies==copies+2 && resident[0].id==second); /* preserve first, then blit */
        copies=r_copies;
    }
    memset(user_frame,0x39,held.surface.size);reference(NULL);
    assert(!present(0,0) && r_copies==copies+(flips ? 2u : 1u));
    assert(resident[0].id==second && !resident[0].row && resident_find(first)->row==device.height);
    assert(!resident_find(blocker) && video_cache_epoch==epoch);
    for (unsigned y=0;y<device.height;y++) assert(!memcmp(r_at(0,device.height+y),saved_visible+y*device.pitch,device.width*2));
    same("full-heap hole release preserves the former row-zero primary");
    free(saved_visible);free(saved_vram);
    unlease();acceleration=0;free(flip_vram);flip_vram=0;flip_vram_bytes=0;
}
static void run_gamma_frame(unsigned depth,bool flips)
{
    lease_extra=0;
    lease_mode(depth==16 ? 0x111 : 0x112,(struct ciuki_present_surface){640,480,640*(depth/8),
        640*480*(depth/8),depth==16 ? CIUKI_PRESENT_RGB565 : CIUKI_PRESENT_XRGB8888},1);
    struct accel_ops engine={.sync=fake_sync,.cpu_ready=fake_ready,.capabilities=fake_caps,.stop=fake_stop,
        .copy_rect=r_copy,.fill_rect=r_fill,.write_rect=r_write,.offscreen=r_offscreen,
        .flip=flips ? r_flip : NULL,.panic_home=fake_panic_home};
    acceleration=&engine;r_end=device.height*5;r_error=0;
    flip_vram_bytes=(size_t)device.pitch*(r_end-device.height);flip_vram=calloc(1,flip_vram_bytes);assert(flip_vram);
    capture_window=0;capture_capacity=0;reserve_hook=capture_reserve;cache_alias_hook=r_cache_alias;
    uint32_t id=r_create(CIUKI_PRESENT2D_PRIMARY,640,480),back=r_create(CIUKI_PRESENT2D_OFFSCREEN,640,480);
    struct resident_surface back_slot=*resident_find(back);
    struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_FILL,.id=back,
        .width=640,.height=480,.colour=0x7d26};assert(!r_call(&q));
    fill_source();
    q=(struct ciuki_present2d){.size=sizeof(q),.operation=CIUKI_PRESENT2D_WRITE,.id=id,
        .width=640,.height=480,.pitch=held.surface.pitch,.address=USER_BASE};assert(!r_call(&q));
    q.operation=CIUKI_PRESENT2D_SHOW;assert(!r_call(&q));
    uint32_t row=resident_find(id)->row,epoch=video_cache_epoch;
    assert(row && !gamma_hw);
    for (unsigned i=0;i<256;i++) gamma.red[i]=(uint16_t)((255-i)*257);
    size_t visible_bytes=(size_t)device.pitch*device.height;
    uint8_t *before=malloc(visible_bytes),*raw=malloc(held.surface.size);assert(before && raw);
    if (flips) {
        memcpy(before,device.mapped,visible_bytes);unsigned attempts=r_flips;
        r_gamma_home_probe=true;r_error=-EIO;
        assert(r_call(&q)==EIO);r_error=0;r_gamma_home_probe=false;
        assert(r_flips==attempts+2 && scanout_row==row && flip_row_shown==row);
        assert(resident[0].id==id && resident_find(id)->row==row && video_cache_epoch==epoch);
        assert(!memcmp(before,device.mapped,visible_bytes)); /* no converted row writes on refusal */
        assert(!memcmp(resident_find(back),&back_slot,sizeof(back_slot)));
    }
    r_gamma_home_probe=flips;
    reference(NULL);assert(!r_call(&q));same("resident software gamma before RAM damage");
    r_gamma_home_probe=false;
    assert(!scanout_row && !flip_row_shown);
    memcpy(before,device.mapped,visible_bytes);memcpy(raw,user_frame,held.surface.size);
    fill_damage(13,17,5,3);reference(NULL);
    unsigned writes=r_writes,input_reads=read_bytes;
    r_upload_error=-EIO;assert(present(pack(17,13),pack(3,5))==EIO);r_upload_error=0;
    assert(r_writes==writes+1 && read_bytes==input_reads+5u*3u*(depth/8));
    assert(!memcmp(before,device.mapped,visible_bytes) && resident[0].id==id && resident[0].row==row);
    r_raw_is(id,raw); /* refused raw upload is never replayed to the scanout */
    memcpy(raw,user_frame,held.surface.size);writes=r_writes;input_reads=read_bytes;
    assert(!present(pack(17,13),pack(3,5)));
    assert(r_writes==writes+1 && read_bytes==input_reads+5u*3u*(depth/8)); /* one raw snapshot */
    assert(resident[0].id==id && resident[0].row==row && video_cache_epoch==epoch && !scanout_row && !flip_row_shown);
    assert(!memcmp(resident_find(back),&back_slot,sizeof(back_slot)));
    r_raw_is(id,raw);same("RAM FRAME keeps raw resident damage and applies gamma once");
    for (unsigned y=0;y<device.height;y++) for (unsigned x=0;x<device.width;x++)
        if (x<13 || x>=18 || y<17 || y>=20)
            assert(!memcmp(device.mapped+y*device.pitch+x*(depth/8),before+y*device.pitch+x*(depth/8),depth/8));
    writes=r_writes;
    assert(!r_call(&q));same("resident SHOW after RAM damage has no double gamma");
    assert(!r_call(&q) && r_writes==writes);same("repeated resident SHOW has no double gamma");r_raw_is(id,raw);
    /* An identity FRAME can put the primary at row0. Enabling software
     * gamma then preserves its raw pixels in a free claimed band first. */
    for (unsigned i=0;i<256;i++) gamma.red[i]=(uint16_t)(i*257);
    assert(!present(0,0) && !resident_find(id)->row);
    for (unsigned i=0;i<256;i++) gamma.red[i]=(uint16_t)((255-i)*257);
    whole_frame=true;reference(NULL);
    unsigned copies=r_copies;writes=r_writes;input_reads=read_bytes;
    assert(!r_call(&q) && r_copies==copies+1 && r_writes==writes);
    assert(resident[0].id==id && resident[0].row && video_cache_epoch==epoch);
    same("row-zero primary relocated before software-gamma SHOW");r_raw_is(id,raw);
    for (unsigned i=0;i<256;i++) gamma.red[i]=(uint16_t)(i*257);
    assert(!present(0,0) && !resident_find(id)->row);
    for (unsigned i=0;i<256;i++) gamma.red[i]=(uint16_t)((255-i)*257);
    reference(NULL);
    copies=r_copies;writes=r_writes;input_reads=read_bytes;
    assert(!present(0,0) && r_copies==copies+1 && r_writes>writes && read_bytes==input_reads+held.surface.size);
    assert(resident[0].id==id && resident[0].row && video_cache_epoch==epoch);
    assert(!memcmp(resident_find(back),&back_slot,sizeof(back_slot)));
    r_raw_is(id,raw);same("row-zero primary relocated before software-gamma RAM FRAME");
    writes=r_writes;assert(!r_call(&q) && r_writes==writes);
    same("resident SHOW preserves relocated raw primary gamma");r_raw_is(id,raw);
    for (unsigned y=0;y<back_slot.height;y++) for (unsigned x=0;x<back_slot.width;x++) {
        assert(r_at(x,back_slot.row+y)[0]==0x26 && r_at(x,back_slot.row+y)[1]==0x7d);
        if (depth==32) assert(!r_at(x,back_slot.row+y)[2] && !r_at(x,back_slot.row+y)[3]);
    }
    free(before);free(raw);
    unlease();acceleration=0;free(flip_vram);flip_vram=0;flip_vram_bytes=0;
    reserve_hook=NULL;capture_window=NULL;cache_alias_hook=NULL;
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
    capture_window=0; capture_capacity=0; reserve_hook=capture_reserve;cache_alias_hook=r_cache_alias;
    if (g_boot.display.vram_bytes<device.pitch*r_end) g_boot.display.vram_bytes=device.pitch*r_end;
    if (depth!=8) {
        uint8_t red_pos=device.red_pos; device.red_pos^=1;
        struct ciuki_present2d wrong={.size=sizeof(wrong),.operation=CIUKI_PRESENT2D_CREATE,.width=640,.height=480};
        assert(r_call(&wrong)==EOPNOTSUPP);device.red_pos=red_pos;
    }
    uint32_t old_cache=video_cache_epoch;
    uint32_t primary_id=r_create(0,640,480), back=r_create(1,640,480);
    assert(video_cache_epoch==old_cache+1); /* old desktop cache withdrawn once */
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
    /* Fresh GGTT backing can extend beyond the boot VBE byte count. The
     * live driver's claimed resident band, plus compatible page attributes,
     * authenticates this read; neither denied cache type may be mapped. */
    uint32_t boot_vram=g_boot.display.vram_bytes;
    g_boot.display.vram_bytes=device.height*device.pitch;
    r_alias_phys=device.phys+(resident_find(primary_id)->row+5)*device.pitch;
    r_alias_bytes=3*device.pitch;r_alias_base=PAGE_ALIGN_DOWN(r_alias_phys);
    r_alias_span=PAGE_ALIGN_UP((r_alias_phys&4095u)+r_alias_bytes);
    assert(r_alias_phys&4095u);
    r_alias_probe=true;
    for (unsigned alias=0;alias<3;alias++) {
        r_alias_wc=alias==0;r_alias_uc=alias==1;
        r_wc_proofs=r_uc_proofs=r_wc_maps=0;
        unsigned mapped=capture_maps,fills_before=r_fills,copies_before=r_copies,writes_before=r_writes,flips_now=r_flips;
        memset(capture_user,0,4096);
        int read_error=r_call(&q);
        assert(read_error==(alias==2 ? EIO : 0));
        assert(r_wc_proofs==1 && r_uc_proofs==(alias==0 ? 0u : 1u));
        assert(r_wc_maps==(alias==0 ? 1u : 0u) && capture_maps==mapped+(alias==1 ? 1u : 0u));
        assert(r_fills==fills_before && r_copies==copies_before && r_writes==writes_before && r_flips==flips_now);
        if (alias!=2) for (unsigned y=0;y<3;y++) for (unsigned x=0;x<7;x++)
            assert(capture_user[y*32+x*(depth/8)]==0x39);
    }
    r_alias_probe=false;g_boot.display.vram_bytes=boot_vram;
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
    /* A system-memory FRAME updates the same primary without invalidating
     * GDI/window/back-buffer IDs or borrowing their rows for legacy flips. */
    uint32_t window_id=r_create(1,32,24);
    struct ciuki_present2d window_fill={.size=sizeof(window_fill),.operation=CIUKI_PRESENT2D_FILL,
        .id=window_id,.width=32,.height=24,.colour=0x7d26};
    assert(!r_call(&window_fill));
    struct resident_surface slots[32]; memcpy(slots,resident,sizeof(slots));
    uint8_t *saved_vram=malloc(flip_vram_bytes); assert(saved_vram);
    memcpy(saved_vram,flip_vram,flip_vram_bytes);
    uint32_t frame_epoch=video_cache_epoch,primary_row=s->row;
    for (unsigned y=0;y<device.height;y++)
        memcpy(user_frame+y*held.surface.pitch,r_at(0,primary_row+y),device.width*(depth/8));
    fill_damage(13,17,5,3);
    if (depth==8) memcpy(expected,user_frame,held.surface.size);else reference(NULL);
    unsigned frame_copies=r_copies,frame_flips=r_flips,frame_writes=r_writes;
    r_frame_probe=true;r_error=-EIO;
    assert(present(pack(17,13),pack(3,5))==EIO);
    r_error=0;
    assert(r_copies==frame_copies+1 && r_flips==frame_flips && r_writes==frame_writes);
    assert(resident_find(primary_id)->row==primary_row && video_cache_epoch==frame_epoch);
    assert(!memcmp(slots,resident,sizeof(slots)) && !memcmp(saved_vram,flip_vram,flip_vram_bytes));
    /* Even a corrupt/colliding allocation is refused before overwriting it. */
    struct resident_surface *window_slot=resident_find(window_id);assert(window_slot);
    uint32_t window_row=window_slot->row;window_slot->row=0;
    frame_copies=r_copies;
    assert(present(pack(17,13),pack(3,5))==EBUSY && r_copies==frame_copies);
    window_slot->row=window_row;
    assert(!present(pack(17,13),pack(3,5)));
    r_frame_probe=false;
    assert(resident_ready && resident_epoch==frame_epoch && video_cache_epoch==frame_epoch);
    assert(resident_find(primary_id)->row==0 && !flip_on && !lease_flip.row && !flip_row_shown);
    slots[0].row=0;
    assert(!memcmp(slots,resident,sizeof(slots)) && !memcmp(saved_vram,flip_vram,flip_vram_bytes));
    same("resident primary preserved across RAM FRAME");
    assert(r_create(0,640,480)==primary_id);
    struct ciuki_present2d retained={.size=sizeof(retained),.operation=CIUKI_PRESENT2D_SHOW,
        .id=primary_id,.width=640,.height=480};
    assert(!r_call(&retained) && !strcmp(record.path,"resident"));
    frame_copies=r_copies;
    fill_damage(23,29,3,2);
    if (depth==8) memcpy(expected,user_frame,held.surface.size);else reference(NULL);
    assert(!present(pack(29,23),pack(2,3)) && r_copies==frame_copies && video_cache_epoch==frame_epoch);
    same("resident row-zero primary updated by a second RAM FRAME");
    /* Some families' native upload callback handles offscreen rows only.
     * A clean refusal permits bounded visible CPU staging; a real failure
     * must leave the visible pixels intact without replay. */
    struct ciuki_present2d upload={.size=sizeof(upload),.operation=CIUKI_PRESENT2D_WRITE,
        .id=primary_id,.x=23,.y=29,.width=1,.height=1,.address=USER_BASE,.pitch=held.surface.pitch};
    uint32_t before_pixel=0;memcpy(&before_pixel,r_at(23,29),depth/8);
    user_frame[0]^=0x5a;r_visible_write_unsupported=true;r_error=-EIO;
    assert(r_call(&upload)==EIO && !memcmp(r_at(23,29),&before_pixel,depth/8));
    r_error=0;assert(!r_call(&upload) && !memcmp(r_at(23,29),user_frame,depth/8));
    r_visible_write_unsupported=false;
    assert(!memcmp(saved_vram,flip_vram,flip_vram_bytes));free(saved_vram);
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
    /* A 3D preparation cannot race a lazy 2D heap claim. Failed handoff
     * retains ownership, invalidates old coordinates and publishes no pin. */
    engine.resident_release=r_release;r_release_error=-EIO;
    r_release_expected_row=flips ? device.height : 0;
    scanout_row=flip_row_shown=r_release_expected_row;scanout_ops=flips ? &engine : NULL;
    scanout_generation=device.generation;
    unsigned releases=r_releases,queries=r_offscreen_calls,home_flips=r_flips;
    old_cache=video_cache_epoch;
    assert(fbdev_render3d_prepare(device.generation)==-EIO && !render3d_preparing);
    assert(r_releases==releases+1 && video_cache_epoch==old_cache+1);
    assert(scanout_row==r_release_expected_row && flip_row_shown==r_release_expected_row && r_flips==home_flips);
    struct fb_rect stale={0,0,2,2};
    assert(fbdev_resident_command(device.generation,old_cache,CIUKI_PRESENT2D_FILL,&stale,0,0,0,NULL,0)==-EAGAIN);
    assert(r_offscreen_calls==queries);
    r_release_error=0;
    assert(!fbdev_render3d_prepare(device.generation) && render3d_preparing && !r_end);
    assert(!scanout_row && !scanout_ops && !flip_row_shown && r_flips==home_flips+(flips ? 1u : 0u));
    uint32_t first,end,epoch;
    assert(fbdev_resident_info(device.generation,false,&first,&end,&epoch)==-EBUSY && r_offscreen_calls==queries);
    assert(fbdev_render3d_prepare(device.generation)==-EBUSY && r_releases==releases+2);
    fbdev_render3d_prepared();engine.resident_release=NULL;r_end=device.height*5;
    /* Revocation closes both the tuple and every surface handle. */
    fbdev_scanout_home(); assert(!flip_row_shown || !flips);
    acceleration=0;
    struct ciuki_w32_display_args revoke_args=held; revoke_args.action=W32_DISPLAY_REVOKE;
    w32_display_call(&desk_thread,&revoke_args);
    if (revoke_args.error) fprintf(stderr,"revoke depth=%u flip=%u error=%u record=%s\n",depth,flips,revoke_args.error,revoke_record);
    assert(!revoke_args.error && !display_present_active());
    assert(r_call(&q)==EACCES);
    acceleration=0; free(flip_vram); flip_vram=0; flip_vram_bytes=0;
    reserve_hook=0; capture_window=0;cache_alias_hook=NULL;
}
/* fx-hlblack2: resident storage that begins after RAM frames (the
 * accelerator finished its initialisation after the grant: trial upd13f,
 * "first-frame ... path=direct"). The primary is the lease's screen: a new
 * one in the offscreen rows starts as a copy of what row 0 shows, so a
 * consumer that draws only part of it shows the rest of the picture, and a
 * later partial RAM FRAME homes that picture, not cleared rows. */
static void run_late_primary(bool flips)
{
    lease_extra=0;
    lease_mode(0x111,(struct ciuki_present_surface){640,480,1280,640*480*2,CIUKI_PRESENT_RGB565},1);
    struct accel_ops engine={.sync=fake_sync,.cpu_ready=fake_ready,.capabilities=fake_caps,.stop=fake_stop,
        .copy_rect=r_copy,.fill_rect=r_fill,.write_rect=r_write,.offscreen=r_offscreen,
        .flip=flips ? r_flip : NULL,.panic_home=fake_panic_home};
    r_end=device.height*3;r_error=0;
    flip_vram_bytes=(size_t)device.pitch*(r_end-device.height);flip_vram=calloc(1,flip_vram_bytes);assert(flip_vram);
    /* RAM frames while the engine is not there yet. */
    fill_source();reference(NULL);assert(!present(0,0));same("RAM frame before resident storage");
    fill_damage(40,50,30,20);reference(NULL);assert(!present(pack(50,40),pack(20,30)));
    same("partial RAM frame before resident storage");
    acceleration=&engine;
    unsigned fills=r_fills;
    uint32_t id=r_create(CIUKI_PRESENT2D_PRIMARY,640,480);
    uint32_t row=resident_find(id)->row;
    assert(row>=device.height && !flip_row_shown && !scanout_row);
    /* The new primary is the picture on the screen, not cleared rows. */
    for (unsigned y=0;y<device.height;y++)
        assert(!memcmp(r_at(0,row+y),expected+(size_t)y*device.pitch,(size_t)device.width*2));
    assert(r_fills==fills);
    /* A consumer draws a part and shows it (USER over a program's frames,
     * a DirectDraw Blt): everything else is still the program's frame. */
    struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_FILL,.id=id,.primary=id,
        .x=100,.y=120,.width=16,.height=8,.colour=0x07e0};
    assert(!r_call(&q));
    q=(struct ciuki_present2d){.size=sizeof(q),.operation=CIUKI_PRESENT2D_SHOW,.id=id,.primary=id,.width=640,.height=480};
    assert(!r_call(&q));
    unsigned shown=flips ? row : 0;
    assert(flip_row_shown==shown);
    for (unsigned y=0;y<device.height;y++) for (unsigned x=0;x<device.width;x++) {
        bool patch=x>=100 && x<116 && y>=120 && y<128;
        const uint8_t *got=r_at(x,shown+y),*want=expected+(size_t)y*device.pitch+x*2;
        assert(patch ? got[0]==0xe0 && got[1]==0x07 : got[0]==want[0] && got[1]==want[1]);
    }
    /* A partial RAM FRAME afterwards homes the same picture. */
    for (unsigned y=120;y<128;y++) for (unsigned x=100;x<116;x++) {
        user_frame[(size_t)y*held.surface.pitch+x*2]=0xe0;user_frame[(size_t)y*held.surface.pitch+x*2+1]=0x07;
    }
    fill_damage(300,200,24,12);reference(NULL);assert(!present(pack(200,300),pack(12,24)));
    assert(!flip_row_shown && !scanout_row);
    same("partial RAM frame after a late resident primary");
    unlease();acceleration=0;free(flip_vram);flip_vram=0;flip_vram_bytes=0;
    reserve_hook=NULL;capture_window=NULL;cache_alias_hook=NULL;
}
/* fx-hlquit: the same start on an engine with no offscreen rows for the
 * primary (none offered, a 3D owner holds them, their proof still owed): it
 * is placed on the visible rows. Trial upd13m (boot 137, Half-Life's launcher
 * after the game): RAM frames ("first-frame ... path=direct"), the
 * accelerator ready 1.4 s later, "present2d method=visible ... row=0". The
 * creation cleared those rows: the screen went black between the last RAM
 * frame and the consumer's first upload. Once a frame was shown the visible
 * rows are the primary's picture; before the first frame the clear stays. */
static void run_late_visible_primary(void)
{
    for (unsigned shown_first=0;shown_first<2;shown_first++) {
        lease_extra=0;
        lease_mode(0x111,(struct ciuki_present_surface){640,480,1280,640*480*2,CIUKI_PRESENT_RGB565},1);
        struct accel_ops engine={.sync=fake_sync,.cpu_ready=fake_ready,.capabilities=fake_caps,.stop=fake_stop,
            .fill_rect=r_fill,.copy_rect=r_copy};
        if (shown_first) {
            fill_source();reference(NULL);assert(!present(0,0));same("RAM frame before a visible resident primary");
            fill_damage(40,50,30,20);reference(NULL);assert(!present(pack(50,40),pack(20,30)));
        } else memset(device.mapped,0x6b,(size_t)device.pitch*device.height);   /* whatever the mode set left */
        acceleration=&engine;
        unsigned fills=r_fills,copies=r_copies;
        uint32_t id=r_create(CIUKI_PRESENT2D_PRIMARY,640,480);
        assert(id && !resident_find(id)->row && !scanout_row);
        if (shown_first) {
            if (r_fills!=fills) fprintf(stderr,"late visible primary: %u fill(s) of the shown screen\n",r_fills-fills);
            assert(r_fills==fills && r_copies==copies);
            same("the screen after a visible resident primary is created over shown frames");
            /* The consumer draws a part and shows it: the rest is still the frame. */
            struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_FILL,.id=id,.primary=id,
                .x=100,.y=120,.width=16,.height=8,.colour=0x07e0};
            assert(!r_call(&q));
            q=(struct ciuki_present2d){.size=sizeof(q),.operation=CIUKI_PRESENT2D_SHOW,.id=id,.primary=id,.width=640,.height=480};
            assert(!r_call(&q) && !scanout_row);
            for (unsigned y=0;y<device.height;y++) for (unsigned x=0;x<device.width;x++) {
                bool patch=x>=100 && x<116 && y>=120 && y<128;
                const uint8_t *got=device.mapped+(size_t)y*device.pitch+x*2,*want=expected+(size_t)y*device.pitch+x*2;
                assert(patch ? got[0]==0xe0 && got[1]==0x07 : got[0]==want[0] && got[1]==want[1]);
            }
        } else {
            /* No frame yet: the primary starts cleared, as before. */
            assert(r_fills==fills+1);
            for (unsigned y=0;y<device.height;y+=97) for (unsigned x=0;x<device.width*2;x+=61)
                assert(!device.mapped[(size_t)y*device.pitch+x]);
        }
        acceleration=0;unlease();
    }
}
/* fx-hlmenu4 round 2 (lead decision 4): T23 upd13r boot 151, Half-Life's
 * menu lease 31239. The accelerator's start took 1.5 s after the grant (the
 * GDI primary's CREATE refused meanwhile: "resident-refused kind=primary
 * ... error=16"), RAM frames reached row 0, and the primary was then
 * created with no off-screen rows offered ("present2d primary ... row=0
 * first=480 end=0 start=kept", "method=visible" for the whole lease). Once
 * the engine offers the rows, the primary moves into them, as the first
 * lease's was placed there ("row=480 ... start=seed", "method=flip"): at
 * the next SHOW (asking fbdev at most every PRIMARY_ROWS_PROBE_MS) or the
 * next CREATE, its picture copied, the pointer excluded, one record. */
static void run_primary_moves_offscreen(bool flips, bool by_create)
{
    lease_extra=0;
    lease_mode(0x111,(struct ciuki_present_surface){640,480,1280,640*480*2,CIUKI_PRESENT_RGB565},1);
    struct accel_ops engine={.sync=fake_sync,.cpu_ready=fake_ready,.capabilities=fake_caps,.stop=fake_stop,
        .copy_rect=r_copy,.fill_rect=r_fill,.write_rect=r_write,.offscreen=r_offscreen,
        .flip=flips ? r_flip : NULL,.panic_home=fake_panic_home};
    r_end=0;r_error=0;
    flip_vram_bytes=(size_t)device.pitch*device.height*2;flip_vram=calloc(1,flip_vram_bytes);assert(flip_vram);
    /* The slow start: the primary is refused, RAM frames go to row 0. */
    acceleration=&engine;accel_initializing=true;
    struct ciuki_present2d create={.size=sizeof(create),.operation=CIUKI_PRESENT2D_CREATE,.width=640,.height=480};
    assert(r_call(&create)==EBUSY);
    fill_source();reference(NULL);assert(!present(0,0));same("RAM frame during the accelerator's start");
    accel_initializing=false;
    /* Ready, the rows not offered yet: the primary keeps the shown picture on row 0. */
    uint32_t id=r_create(CIUKI_PRESENT2D_PRIMARY,640,480);
    assert(!resident_find(id)->row && primary_wants_rows);
    struct ciuki_present2d fill={.size=sizeof(fill),.operation=CIUKI_PRESENT2D_FILL,.id=id,.primary=id,
        .x=100,.y=120,.width=16,.height=8,.colour=0x07e0};
    struct ciuki_present2d show={.size=sizeof(show),.operation=CIUKI_PRESENT2D_SHOW,.id=id,.primary=id,.width=640,.height=480};
    g_ticks+=PRIMARY_ROWS_PROBE_MS;
    assert(!r_call(&fill) && !r_call(&show) && !resident_find(id)->row && !scanout_row && primary_wants_rows);
    for (unsigned y=120;y<128;y++) for (unsigned x=100;x<116;x++) { expected[(size_t)y*device.pitch+x*2]=0xe0; expected[(size_t)y*device.pitch+x*2+1]=0x07; }
    same("the visible primary's SHOW");
    /* The rows appear (same cache epoch). */
    r_end=device.height*3;
    unsigned copies=r_copies;
    if (by_create) {
        /* A window's CREATE takes its rows, then the primary moves beside them. */
        g_ticks+=1;
        uint32_t w=r_create(CIUKI_PRESENT2D_OFFSCREEN,64,32);
        uint32_t row=resident_find(id)->row;
        assert(resident_find(w)->row>=device.height && row>=device.height && !primary_wants_rows);
        assert(row>=resident_find(w)->row+32 || row+device.height<=resident_find(w)->row);
    } else {
        /* A SHOW inside the probe interval does not ask; the next one moves it. */
        g_ticks+=1;
        assert(!r_call(&show) && !resident_find(id)->row && r_copies==copies && primary_wants_rows);
        g_ticks+=PRIMARY_ROWS_PROBE_MS;
    }
    uint32_t row=resident_find(id)->row;
    if (!by_create) { assert(!r_call(&show)); row=resident_find(id)->row; }
    assert(row>=device.height && r_copies>=copies+1 && !primary_wants_rows);
    for (unsigned y=0;y<device.height;y++)
        assert(!memcmp(r_at(0,row+y),expected+(size_t)y*device.pitch,(size_t)device.width*2));
    /* Drawn and shown from the off-screen rows: a flip to them, or the blit-only engine's copy to row 0. */
    fill.x=300;fill.y=200;fill.colour=0x001f;
    assert(!r_call(&fill) && !r_call(&show));
    for (unsigned y=200;y<208;y++) for (unsigned x=300;x<316;x++) { expected[(size_t)y*device.pitch+x*2]=0x1f; expected[(size_t)y*device.pitch+x*2+1]=0; }
    unsigned shown=flips ? row : 0;
    assert(flip_row_shown==shown && scanout_row==shown);
    for (unsigned y=0;y<device.height;y++)
        assert(!memcmp(r_at(0,shown+y),expected+(size_t)y*device.pitch,(size_t)device.width*2));
    /* Moved once: later SHOWs ask nothing. */
    copies=r_copies;
    g_ticks+=PRIMARY_ROWS_PROBE_MS; assert(!r_call(&show) && resident_find(id)->row==row);
    assert(!flips || r_copies==copies);
    unlease();acceleration=0;free(flip_vram);flip_vram=0;flip_vram_bytes=0;
    reserve_hook=NULL;capture_window=NULL;cache_alias_hook=NULL;
}
/* fx-hlblack2: the same start while the RAM frames were page-flipped. The
 * stopped flip shows row 0, which can be a frame old where the last frame
 * went to the other page: the next RAM FRAME is written whole even though
 * resident state now exists (it used to be the handoff's partial frame). */
static void run_late_primary_after_flip(void)
{
    lease_extra=0;
    lease_mode(0x111,(struct ciuki_present_surface){640,480,1280,640*480*2,CIUKI_PRESENT_RGB565},1);
    struct accel_ops engine={.sync=fake_sync,.cpu_ready=fake_ready,.capabilities=fake_caps,.stop=fake_stop,
        .copy_rect=r_copy,.fill_rect=r_fill,.write_rect=r_write,.offscreen=r_offscreen,
        .flip=r_flip,.panic_home=fake_panic_home};
    acceleration=&engine;r_end=device.height*3;r_error=0;
    flip_vram_bytes=(size_t)device.pitch*(r_end-device.height);flip_vram=calloc(1,flip_vram_bytes);assert(flip_vram);
    fill_source();assert(!present(0,0));
    assert(flip_on && flip_row_shown);
    /* This frame's damage reaches only the page it is shown from. */
    fill_damage(40,50,30,20);assert(!present(pack(50,40),pack(20,30)));
    assert(flip_on && !flip_row_shown);
    fill_damage(200,90,30,20);assert(!present(pack(90,200),pack(20,30)));
    assert(flip_on && flip_row_shown && !flip_stale);
    uint32_t id=r_create(CIUKI_PRESENT2D_PRIMARY,640,480);
    assert(id && !flip_on && !flip_row_shown && flip_stale);
    fill_damage(300,200,24,12);reference(NULL);assert(!present(pack(200,300),pack(12,24)));
    assert(!flip_stale && !flip_row_shown && !scanout_row);
    same("whole RAM frame after a flip stopped by resident storage");
    unlease();acceleration=0;free(flip_vram);flip_vram=0;flip_vram_bytes=0;
    reserve_hook=NULL;capture_window=NULL;cache_alias_hook=NULL;
}
/* fx-hlblack2: the READ's row copy (aligned 32-bit loads from video memory)
 * moves exactly the bytes asked for, at every source alignment. */
static void run_read_rows(void)
{
    uint8_t source[64],out[64];
    for (unsigned i=0;i<sizeof(source);i++) source[i]=(uint8_t)(i*37u+11u);
    for (unsigned at=0;at<8;at++) for (unsigned n=0;n<40;n++) for (unsigned to=0;to<4;to++) {
        memset(out,0xa5,sizeof(out));
        vram_read_row(out+8+to,source+8+at,n);
        assert(!memcmp(out+8+to,source+8+at,n));
        for (unsigned i=0;i<8+to;i++) assert(out[i]==0xa5);
        for (unsigned i=8+to+n;i<sizeof(out);i++) assert(out[i]==0xa5);
    }
}
/* fx-hlblack3: a resident primary shown by a display-start flip lives in the
 * offscreen rows (trial upd13g: "present2d method=flip ... row=480").
 *  - The lease's software pointer is drawn on the page the screen shows, not
 *    on row 0 (it was invisible for the whole lease), follows every later
 *    SHOW and leaves the shown page when hidden.
 *  - When the desktop takes the screen (W32_DISPLAY_COMPOSE) the scanout
 *    goes back to row 0: row 0 first receives the primary's picture, so the
 *    screen never shows the rows nobody wrote (black on the trial). */
static uint16_t r_px(unsigned x,unsigned y) { uint16_t v; memcpy(&v,r_at(x,y),2); return v; }
static void run_shown_page_pointer_and_compose(void)
{
    lease_extra=0;
    lease_mode(0x111,(struct ciuki_present_surface){640,480,1280,640*480*2,CIUKI_PRESENT_RGB565},1);
    struct accel_ops engine={.sync=fake_sync,.cpu_ready=fake_ready,.capabilities=fake_caps,.stop=fake_stop,
        .copy_rect=r_copy,.fill_rect=r_fill,.write_rect=r_write,.offscreen=r_offscreen,
        .flip=r_flip,.panic_home=fake_panic_home};
    acceleration=&engine;r_end=device.height*3;r_error=0;
    flip_vram_bytes=(size_t)device.pitch*(r_end-device.height);flip_vram=calloc(1,flip_vram_bytes);assert(flip_vram);
    capture_window=0;reserve_hook=capture_reserve;cache_alias_hook=r_cache_alias;
    uint32_t id=r_create(CIUKI_PRESENT2D_PRIMARY,640,480);
    assert(resident[0].id==id && resident[0].row==device.height);
    struct ciuki_present2d fill={.size=sizeof(fill),.operation=CIUKI_PRESENT2D_FILL,.id=id,.primary=id,
        .width=640,.height=480,.colour=0x1234};
    assert(!r_call(&fill));
    struct ciuki_present2d show={.size=sizeof(show),.operation=CIUKI_PRESENT2D_SHOW,.id=id,.primary=id,.width=640,.height=480};
    assert(!r_call(&show) && scanout_row==device.height && flip_row_shown==device.height);
    assert(r_px(12,device.height+10)==0x1234 && r_px(12,10)==0xa5a5);   /* row 0: the stale picture under the lease */
    /* An opaque white 2x2 pointer at 12,10. */
    uint32_t cursor[4]={0xffffffff,0xffffffff,0xffffffff,0xffffffff};
    uint16_t white=(uint16_t)swdib_pack(&device,0xffffffu);
    assert(!fbdev_cursor_argb(device.generation,12,10,2,2,true,cursor));
    assert(lsc.sw && lsc.visible && !lsc.stats.errors);
    assert(r_px(12,device.height+10)==white && r_px(13,device.height+11)==white);   /* on the shown page */
    assert(r_px(14,device.height+10)==0x1234);
    assert(r_px(12,10)==0xa5a5 && r_px(13,11)==0xa5a5);                             /* never on the hidden row 0 */
    /* A draw under the pointer and its SHOW: the new pixels, the pointer over them. */
    fill.x=0;fill.y=0;fill.width=64;fill.height=64;fill.colour=0x4321;
    assert(!r_call(&fill) && !r_call(&show));
    assert(r_px(12,device.height+10)==white && r_px(14,device.height+10)==0x4321 && r_px(12,10)==0xa5a5);
    /* Moved by the motion-time tracker: the old place shows the program's pixels again. */
    assert(!fbdev_cursor_track(device.generation,100,90));
    assert(r_px(12,device.height+10)==0x4321 && r_px(100,device.height+90)==white && r_px(100,90)==0xa5a5);
    /* Hidden: the shown page holds the program's pixels only. */
    struct ciuki_accel_request hide={.size=sizeof(hide),.operation=CIUKI_ACCEL_CURSOR_SHOW,.generation=device.generation};
    assert(!fbdev_accel_request(&hide));
    assert(r_px(100,device.height+90)==0x1234 && !lsc.stats.errors);
    puts("PASS fx-hlblack3 software pointer on a flipped resident primary (audit, unchanged code): drawn on the shown page, over later draws, moved and hidden there; row 0 untouched");
    /* The desktop composes (a system dialog above the drawable). */
    struct ciuki_w32_display_args c={.action=W32_DISPLAY_COMPOSE,.pid=other.pid,.token=held.token,
        .generation=held.generation,.first=1};
    unsigned copies=r_copies;
    assert(!w32_display_call(&desk_thread,&c) && !c.error);
    assert(composing && !resident_ready && r_copies==copies+1);
    assert(!scanout_row && !flip_row_shown);
    assert(r_px(12,10)==0x4321 && r_px(300,200)==0x1234 && r_px(639,479)==0x1234);   /* row 0 shows the primary's picture */
    c.first=0;
    assert(!w32_display_call(&desk_thread,&c) && !c.error && !composing);
    puts("PASS fx-hlblack3 composition handover: row 0 receives the flipped primary's picture before the scanout returns to it");
    unlease();acceleration=0;free(flip_vram);flip_vram=0;flip_vram_bytes=0;
    reserve_hook=NULL;capture_window=NULL;cache_alias_hook=NULL;
}
#ifndef DISPLAY_RESIDENT_MAIN
#define DISPLAY_RESIDENT_MAIN main
#endif
int DISPLAY_RESIDENT_MAIN(void)
{
    failed_flip_recovery();
    resident_flip_flags();
    run_visible();run_offscreen_first();run_rotating_primary(true);run_rotating_primary(false);
    run_full_heap(true);run_full_heap(false);
    for (unsigned depth=16;depth<=32;depth*=2) { run_gamma_frame(depth,true);run_gamma_frame(depth,false); }
    for (unsigned bpp=8;bpp<=32;bpp*=2) { run_resident(bpp,true); run_resident(bpp,false); }
    run_late_primary(true);run_late_primary(false);run_late_primary_after_flip();run_read_rows();
    run_late_visible_primary();
    run_primary_moves_offscreen(true,false);run_primary_moves_offscreen(false,false);
    run_primary_moves_offscreen(true,true);run_primary_moves_offscreen(false,true);
    puts("PASS fx-hlmenu4 round 2 primary off the visible rows: after a slow accelerator start a primary created on the "
         "visible rows moves into the off-screen rows once the engine offers them (next SHOW, asked at most every 100 ms, "
         "or next CREATE), its picture copied, then flipped to (or copied by a blit-only engine); moved once");
    puts("PASS fx-hlquit late visible resident primary: created on the visible rows after RAM frames it keeps the shown picture (no clear, no copy), a partial draw and SHOW keep the frame; before the first frame it starts cleared");
    run_shown_page_pointer_and_compose();
    puts("PASS fx-hlblack2 late resident primary: a primary created after RAM frames starts as the screen's picture (flip and blit-only engines), a partial draw and SHOW keep the frame, a later partial RAM FRAME homes it, the first RAM FRAME after a stopped page flip is whole; READ rows in aligned words at every alignment");
    free(expected); free(aperture); free(window); free(firmware_window);
    puts("PASS fx-hlaccel resident primary: visible-only and offscreen 8/16/32-bpp engine fill/copy, hardware flips, blit-only engines, authenticated extended-VRAM readback with compatible WC/UC aliases, bounded native Lock read/write, three-buffer shared GDI/DD primary rotation, software gamma retains raw RAM-frame damage without double conversion, software pointer, RAM FRAME preserves all resident IDs and offscreen pixels, failed engine never replayed, bounds/epoch/revoke, GL query OPEN/CLOSE, zero CPU frame uploads");
    return 0;
}
