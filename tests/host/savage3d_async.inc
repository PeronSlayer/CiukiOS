/* Production owner/transport with delayed hardware event visibility. */
#include "../../src/kernel/drivers/video/drm/drm.h"
static uint16_t async_tag3d;
static uint64_t async_due3d;
static bool async_hold3d;
static unsigned async_frees3d,async_unreserves3d,async_closes3d;
static void async_write3d(void *ctx,uint32_t reg,uint32_t value)
{
    if (async_hold3d && reg>=SAVAGE_BCI && reg<SAVAGE_BCI+128 && !count3d &&
        (value&0xffff0000u)==0x98000000u) { async_tag3d=(uint16_t)value;writes3d++;return; }
    write_engine3d(ctx,reg,value);
}
static uint32_t async_read3d(void *ctx,uint32_t reg)
{
    if (async_due3d && m.us>=async_due3d) {
        m.reg[SAVAGE_EVENT_STATUS/4]=async_tag3d;async_due3d=0;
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
    gpu3d=(struct savage3d_device){.engine=&test_engine,.qualified=true,.generation=42,
        .heap={0x800000,sizeof(ram3d)},.memory={0,memory_read3d,memory_write3d,lock3d,unlock3d},
        .mesa_park=async_park3d,.mesa_resume=async_resume3d};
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
static void mesa_async3d(void)
{
    struct mesa_drm_config c=async_config3d();
    const uint32_t words[]={0x4bcc8c00,c.front,0x11200040,0xffabcdef,0,0x00020002};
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
    /* fx-q3mesa3: one lease presentation per frame. The per-frame sample of
     * all four planes (4 x 2 pages x 16 words) and, after the copy, the
     * front buffer's own pages (2 x 16 words) under one barrier and claim.
     * The full check read 2 x 1024 words of the front pages every frame. */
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
        if (fault==1) { CHECK(e==-EIO && gpu3d.guard_offset==depth_tail+512 && scanout_copies3d==copies); }
        else {
            CHECK(!e && scanout_copies3d==copies+1 && memory3d-accesses==8*16+2*16);
            CHECK(!gpu3d.mesa_active && !gpu3d.dirty && !accel_inflight && !drawing && !locks && m.reg[0x8128/4]==0x12345678);
            uint32_t pixel;memcpy(&pixel,device.mapped+16*device.pitch+16*4,4);CHECK(pixel==0xffabcdef);
            if (fault==2) CHECK(savage3d_mesa_guards(&gpu3d,&c,false)==-EIO && gpu3d.guard_offset==depth_tail+516);
            if (!fault) printf("Q3MESA3_PRESENT guard_reads=%u (was 128+2048) copies=1\n",memory3d-accesses);
        }
        finish();
    }
    puts("fx-q3mesa3 lease presentation: one barrier/claim, sampled plane and front guards, overrun detection PASS");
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
        CHECK(!gpu3d.mesa_active && !gpu3d.dirty && !accel_inflight && !drawing && !locks);
        uint16_t pixel;memcpy(&pixel,device.mapped+16*device.pitch+16*2,2);CHECK(pixel==0xabcd);
        memcpy(&pixel,device.mapped+15*device.pitch+15*2,2);CHECK(pixel==0); /* centring border */
        /* A 32 bpp client never presents to the 16 bpp scanout. */
        struct mesa_drm_config c32=async_config3d();
        CHECK(savage3d_mesa_present(&gpu3d,&c32,&device)==-EOPNOTSUPP);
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
}
