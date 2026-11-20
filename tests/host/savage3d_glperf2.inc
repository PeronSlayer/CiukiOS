/* fx-glperf2: one copy per frame (deferred presentation copy, front on the
 * scanout) and native render3d jobs on the retained ring (switch
 * present_overlap=1). Production render3d.c and savage3d.c over the
 * savage2d model; the timed serial GPU of savage3d_async.inc. */
struct glperf2_ctx { unsigned c,color,depth,linear; struct render3d_resource *rc,*rd,*rl; };
/* A quarantined service keeps its memory for the boot (render3d_device_lost):
 * each service is checked against the allocations before it. */
static unsigned glperf2_base3d;
static uint32_t glperf2_screen3d(unsigned x,unsigned y)
{ uint32_t v; memcpy(&v,device.mapped+y*device.pitch+x*4,4); return v&0xffffffu; }
static unsigned glperf2_events3d(unsigned from)
{
    unsigned n=0;
    for (unsigned i=from;i<async_logged3d;i++) if ((async_log3d[i]&0xffff0000u)==0x98000000u) n++;
    return n;
}
static void glperf2_open3d(struct glperf2_ctx *g,bool overlap,uint64_t gpu_us)
{
    async_prepare3d(); async_hold3d=false; async_gpu_us3d=gpu_us;
    gpu3d.present_overlap=overlap; test_engine.drm_overlap=overlap;
    device.width=64; glperf2_base3d=allocations3d;
    struct render3d_host host={0,allocate3d,free3d,clock3d,0};
    render3d_init(&scratch3d,&host,42,savage3d_backend(),&gpu3d,gpu3d.heap); gpu3d.consumer=&scratch3d;
    *g=(struct glperf2_ctx){0};
    CHECK(!render3d_create_context(&scratch3d,7,R3D_HARDWARE_REQUIRED,&g->c));
    CHECK(!render3d_create_resource(&scratch3d,7,g->c,R3D_COLOR,64,64,0,0,&g->color));
    CHECK(!render3d_create_resource(&scratch3d,7,g->c,R3D_D16,64,64,0,0,&g->depth));
    CHECK(!render3d_create_resource(&scratch3d,7,g->c,R3D_LINEAR_COLOR,64,64,0,0,&g->linear));
    g->rc=&scratch3d.contexts[0].resources[0]; g->rd=&scratch3d.contexts[0].resources[1];
    g->rl=&scratch3d.contexts[0].resources[2];
}
/* The provider's frame: clear colour and depth, one triangle (colour 0x804020
 * over the top-left half), then the COPY job of present() (provider.inc). */
static void glperf2_draw3d(struct glperf2_ctx *g,uint32_t clear)
{
    static struct render3d_request q;
    q=(struct render3d_request){.target=g->color,.depth=g->depth,.count=3,
        .flags=R3D_CLEAR_COLOR|R3D_CLEAR_DEPTH|R3D_DEPTH_TEST|R3D_DEPTH_WRITE,.clear_color=clear,.clear_depth=65535};
    q.vertices[0]=(struct render3d_vertex){0,0,16384,65536,0xff804020,0,0};
    q.vertices[1]=(struct render3d_vertex){0,64<<16,16384,65536,0xff804020,0,65536};
    q.vertices[2]=(struct render3d_vertex){64<<16,0,16384,65536,0xff804020,65536,0};
    struct render3d_fence fence;
    CHECK(!render3d_submit(&scratch3d,7,g->c,&q,sizeof(q),&fence) && render3d_step(&scratch3d)==1);
    CHECK(!render3d_wait(&scratch3d,7,g->c,fence,0));
}
static void glperf2_copy3d(struct glperf2_ctx *g)
{
    static struct render3d_request q;
    q=(struct render3d_request){.target=g->color,.copy_target=g->linear,.flags=R3D_COPY};
    struct render3d_fence fence;
    CHECK(!render3d_submit(&scratch3d,7,g->c,&q,sizeof(q),&fence) && render3d_step(&scratch3d)==1);
}
static int glperf2_present3d(struct glperf2_ctx *g)
{
    struct ciuki_w32_render3d_args a={.context=g->c,.resource=g->linear,.width=64,.height=64,.generation=42};
    return render3d_scanout(&scratch3d,7,&a,&device);
}
static void glperf2_read3d(struct glperf2_ctx *g,unsigned h,uint32_t *pixels)
{ CHECK(!render3d_readback(&scratch3d,7,g->c,h,pixels,64*64*4)); }
/* Decision 1 with the switch off: a frame is one blit (the scanout), the
 * linear front is copied only when read or before its source changes. */
static void glperf2_one_copy3d(void)
{
    struct glperf2_ctx g;
    static uint32_t pixels[64*64];
    glperf2_open3d(&g,false,0);
    /* Frame 1: the linear front is not resident yet, its copy executes. */
    unsigned copies=copy3d,shown=scanout_copies3d;
    glperf2_draw3d(&g,0xff102030); glperf2_copy3d(&g);
    CHECK(copy3d==copies+1 && g.rl->resident && g.rl->front==R3D_FRONT_NONE && !scratch3d.deferred_copies);
    CHECK(!glperf2_present3d(&g) && scanout_copies3d==shown+1 && copy3d==copies+2);
    /* Frames 2-5: one blit per frame, the COPY job touches nothing. */
    for (unsigned frame=2;frame<=5;frame++) {
        uint32_t clear=0xff000000u|(frame*0x111111u);
        copies=copy3d; glperf2_draw3d(&g,clear);
        unsigned writes=writes3d,waits=(unsigned)test_engine.idle_waits,accesses=memory3d;
        glperf2_copy3d(&g);
        CHECK(writes3d==writes && test_engine.idle_waits==waits && memory3d==accesses);
        CHECK(g.rl->front==R3D_FRONT_DEFERRED && g.rl->copied_from==g.color && scratch3d.deferred_copies==frame-1);
        accesses=memory3d;
        CHECK(!glperf2_present3d(&g) && copy3d==copies+1 && g.rl->front==R3D_FRONT_SCANOUT);
        /* Source, depth and linear guard pages sampled: 3 x 32 words. */
        CHECK(memory3d-accesses==3*32);
        CHECK(glperf2_screen3d(63,63)==(clear&0xffffffu) && glperf2_screen3d(1,1)==0x804020);
    }
    CHECK(!scratch3d.materialized_copies && !scratch3d.captures && !gpu3d.materialized);
    puts("fx-glperf2 one copy per frame: first frame copies once, later COPY jobs complete without device access, one scanout blit per frame, all attachment guards sampled at the scanout PASS");
    /* The front of a direct presentation is the screen: READ copies it
     * back once (framebuffer -> linear), then downloads it. */
    copies=copy3d;
    glperf2_read3d(&g,g.linear,pixels);
    CHECK(scratch3d.captures==1 && gpu3d.captures==1 && copy3d==copies+1 && g.rl->front==R3D_FRONT_NONE);
    CHECK((pixels[63*64+63]&0xffffffu)==0x555555 && (pixels[64+1]&0xffffffu)==0x804020);
    glperf2_read3d(&g,g.linear,pixels);
    CHECK(scratch3d.captures==1 && copy3d==copies+1);
    /* A deferred copy is executed before its source is drawn again. */
    glperf2_draw3d(&g,0xff0a0b0c); glperf2_copy3d(&g);
    CHECK(g.rl->front==R3D_FRONT_DEFERRED);
    copies=copy3d; glperf2_draw3d(&g,0xff0d0e0f);
    CHECK(scratch3d.materialized_copies==1 && gpu3d.materialized==1 && g.rl->front==R3D_FRONT_NONE && copy3d==copies+1);
    glperf2_read3d(&g,g.linear,pixels);
    CHECK((pixels[63*64+63]&0xffffffu)==0x0a0b0c && (pixels[64+1]&0xffffffu)==0x804020);
    /* The CPU presentation path reads a deferred front: copied on demand. */
    glperf2_copy3d(&g);
    CHECK(g.rl->front==R3D_FRONT_DEFERRED);
    glperf2_read3d(&g,g.linear,pixels);
    CHECK(scratch3d.materialized_copies==2 && (pixels[63*64+63]&0xffffffu)==0x0d0e0f);
    /* An upload to, or the release of, the source executes it first. */
    glperf2_copy3d(&g);
    for (unsigned i=0;i<64*64;i++) pixels[i]=0xff00ff00u;
    CHECK(!render3d_upload(&scratch3d,7,g.c,g.color,pixels,sizeof(pixels)));
    CHECK(scratch3d.materialized_copies==3 && g.rl->front==R3D_FRONT_NONE);
    glperf2_read3d(&g,g.linear,pixels);
    CHECK((pixels[63*64+63]&0xffffffu)==0x0d0e0f);
    /* A scanout of another generation owns no pixels: READ succeeds, no
     * read-back copy (OpenGL 1.1 section 4.1.1). */
    glperf2_draw3d(&g,0xff445566); glperf2_copy3d(&g);
    CHECK(!glperf2_present3d(&g) && g.rl->front==R3D_FRONT_SCANOUT);
    struct fb_device stale=device; stale.generation=43;
    const struct fb_device *scanned=test_engine.fb; test_engine.fb=&stale; copies=copy3d;
    glperf2_read3d(&g,g.linear,pixels);
    test_engine.fb=scanned;
    CHECK(scratch3d.captures==1 && copy3d==copies && g.rl->front==R3D_FRONT_NONE);
    glperf2_draw3d(&g,0xff778899); glperf2_copy3d(&g);
    CHECK(!render3d_destroy_resource(&scratch3d,7,g.c,g.color) && scratch3d.materialized_copies==4);
    glperf2_read3d(&g,g.linear,pixels);
    CHECK((pixels[63*64+63]&0xffffffu)==0x778899 && !gpu3d.lost && !test_engine.quarantined);
    CHECK(!render3d_close(&scratch3d) && allocations3d==glperf2_base3d && !locks && m.reg[0x8128/4]==0x12345678);
    finish();
    puts("fx-glperf2 front buffer: screen read-back on READ, deferred copy before a redraw, on a CPU read, before an upload or release of its source, foreign generation undefined without error PASS");
    /* An overrun of the depth attachment is caught at the scanout. */
    glperf2_open3d(&g,false,0);
    glperf2_draw3d(&g,0xff102030); glperf2_copy3d(&g);
    CHECK(!glperf2_present3d(&g));
    glperf2_draw3d(&g,0xff102030); glperf2_copy3d(&g);
    store3d(g.rd->offset+256,0,4);
    CHECK(glperf2_present3d(&g)==-EIO && gpu3d.guard_offset==g.rd->offset+256);
    CHECK(gpu3d.lost && scratch3d.quarantined && test_engine.quarantined && !locks);
    finish();
    puts("fx-glperf2 guard sample: depth overrun detected by the scanout, charged quarantine PASS");
}
/* Decision 2: the switch on. Jobs are one fenced batch each, the CPU waits
 * only for FIFO space and for the previous presentation's ticket. */
static void glperf2_ring3d(void)
{
    struct glperf2_ctx g;
    static uint32_t pixels[64*64];
    /* The synchronous reference fences every packet; its 20 ms engine
     * window bounds the per-fence model cost. */
    const uint64_t gpu=500;
    /* Reference: the synchronous path's fences for the same frame. */
    glperf2_open3d(&g,false,gpu);
    glperf2_draw3d(&g,0xff102030); glperf2_copy3d(&g); CHECK(!glperf2_present3d(&g));
    unsigned logged=async_logged3d,waits=(unsigned)test_engine.idle_waits;
    uint64_t t0=m.us;
    glperf2_draw3d(&g,0xff203040); glperf2_copy3d(&g); CHECK(!glperf2_present3d(&g));
    unsigned sync_events=glperf2_events3d(logged),sync_waits=(unsigned)test_engine.idle_waits-waits;
    uint64_t sync_us=m.us-t0;
    CHECK(sync_events>=20 && sync_waits>=20 && sync_us>=sync_events*gpu);
    CHECK(!render3d_close(&scratch3d) && allocations3d==glperf2_base3d); finish();
    /* The ring. Frame 1 makes the attachments resident synchronously. */
    glperf2_open3d(&g,true,gpu);
    glperf2_draw3d(&g,0xff102030); glperf2_copy3d(&g);
    CHECK(!gpu3d.mesa_active && g.rc->resident && g.rd->resident && g.rl->resident);
    CHECK(!glperf2_present3d(&g) && gpu3d.mesa_active && gpu3d.native_ring && gpu3d.mesa_parked && !locks);
    uint64_t previous=gpu3d.present_ticket;
    CHECK(previous==test_engine.drm_tail && test_engine.drm_visible==previous);
    unsigned ring_events=0,ring_waits=0; uint64_t ring_us=0;
    for (unsigned frame=2;frame<=6;frame++) {
        uint32_t clear=0xff000000u|(frame*0x101010u);
        logged=async_logged3d; waits=(unsigned)test_engine.idle_waits; t0=m.us;
        uint64_t tail=test_engine.drm_tail;
        glperf2_draw3d(&g,clear);
        /* One batch, one fence, posted without waiting for the GPU. */
        CHECK(test_engine.drm_tail==tail+1 && glperf2_events3d(logged)==1 && test_engine.idle_waits==waits);
        CHECK(m.us-t0<gpu && test_engine.drm_done<test_engine.drm_tail && gpu3d.mesa_active && !locks);
        unsigned writes=writes3d;
        glperf2_copy3d(&g);
        CHECK(writes3d==writes && g.rl->front==R3D_FRONT_DEFERRED);
        CHECK(!glperf2_present3d(&g));
        /* The presentation waited for the previous presentation alone. */
        CHECK(gpu3d.present_ticket==tail+2 && test_engine.drm_done>=previous && test_engine.drm_done<gpu3d.present_ticket);
        CHECK(test_engine.drm_visible==gpu3d.present_ticket && g.rl->front==R3D_FRONT_SCANOUT);
        CHECK(glperf2_screen3d(63,63)==(clear&0xffffffu) && glperf2_screen3d(1,1)==0x804020);
        previous=gpu3d.present_ticket;
        ring_events=glperf2_events3d(logged); ring_waits=(unsigned)test_engine.idle_waits-waits; ring_us=m.us-t0;
        CHECK(ring_events==2 && !ring_waits);
    }
    printf("fx-glperf2 model frame (1 triangle, colour+depth clear, present; %llu us per fenced batch): "
        "synchronous events=%u idle_waits=%u cpu_us=%llu; ring events=%u idle_waits=%u cpu_us=%llu\n",
        (unsigned long long)gpu,sync_events,sync_waits,(unsigned long long)sync_us,ring_events,ring_waits,
        (unsigned long long)ring_us);
    CHECK(m.reg[0x8128/4]!=0x12345678 || gpu3d.dirty);
    /* A CPU read drains the ring and gives the shared state back. */
    uint64_t drains=gpu3d.native_drains;
    glperf2_read3d(&g,g.color,pixels);
    CHECK(gpu3d.native_drains==drains+1 && !gpu3d.mesa_active && !gpu3d.native_ring && !gpu3d.dirty && !locks);
    CHECK(test_engine.drm_done==test_engine.drm_tail && m.reg[0x8128/4]==0x12345678 && m.reg[SAVAGE3D_BCI_POWER/4]==0x3f00);
    CHECK((pixels[63*64+63]&0xffffffu)==0x606060 && (pixels[64+1]&0xffffffu)==0x804020);
    /* The worker's maintenance releases an idle claim after the hold. */
    glperf2_draw3d(&g,0xff111111);
    CHECK(gpu3d.mesa_active && !render3d_step(&scratch3d) && gpu3d.mesa_active);
    m.us+=gpu+SAVAGE3D_MESA_HOLD_US;
    CHECK(!render3d_step(&scratch3d) && !gpu3d.mesa_active && !gpu3d.dirty && !locks);
    CHECK(m.reg[0x8128/4]==0x12345678 && m.reg[SAVAGE3D_BCI_POWER/4]==0x3f00);
    /* A job that needs a CPU upload drains first and runs synchronously. */
    glperf2_draw3d(&g,0xff222222);
    CHECK(gpu3d.mesa_active);
    drains=gpu3d.native_drains;
    for (unsigned i=0;i<64*64;i++) pixels[i]=0xff123456u;
    CHECK(!render3d_upload(&scratch3d,7,g.c,g.color,pixels,sizeof(pixels)) && !g.rc->resident);
    static struct render3d_request q;
    q=(struct render3d_request){.target=g.color,.depth=g.depth,.flags=R3D_CLEAR_DEPTH,.clear_depth=1000};
    struct render3d_fence fence;
    CHECK(!render3d_submit(&scratch3d,7,g.c,&q,sizeof(q),&fence) && render3d_step(&scratch3d)==1);
    CHECK(gpu3d.native_drains==drains+1 && g.rc->resident && !gpu3d.mesa_active);
    /* Close with the ring active: drained, restored, released. */
    glperf2_draw3d(&g,0xff333333); glperf2_copy3d(&g); CHECK(!glperf2_present3d(&g) && gpu3d.mesa_active);
    CHECK(!render3d_close(&scratch3d) && allocations3d==glperf2_base3d && !gpu3d.mesa_active && !locks);
    CHECK(test_engine.drm_done==test_engine.drm_tail && m.reg[0x8128/4]==0x12345678 && !gpu3d.lost);
    finish();
    puts("fx-glperf2 native ring: one fenced batch per job, no idle wait, presentation waits for the previous presentation only, CPU read and upload drain and restore, maintenance release, close PASS");
    /* Containment: a batch that never completes is a hang at its deadline;
     * the job's completed receipt does not make the ring's ticket done. */
    glperf2_open3d(&g,true,gpu);
    glperf2_draw3d(&g,0xff102030); glperf2_copy3d(&g); CHECK(!glperf2_present3d(&g));
    async_stuck3d=true;
    glperf2_draw3d(&g,0xff203040);
    uint64_t stuck=test_engine.drm_tail;
    m.us+=600000;
    render3d_step(&scratch3d);
    CHECK(test_engine.render3d_hang && gpu3d.lost && scratch3d.quarantined && test_engine.drm_done<stuck);
    CHECK(render3d_readback(&scratch3d,7,g.c,g.color,pixels,sizeof(pixels))==-EIO);
    finish();
    /* A guard overrun by the frame in flight is caught one presentation
     * later, after the ring is drained and the state given back. */
    glperf2_open3d(&g,true,gpu);
    glperf2_draw3d(&g,0xff102030); glperf2_copy3d(&g); CHECK(!glperf2_present3d(&g));
    glperf2_draw3d(&g,0xff203040); glperf2_copy3d(&g); CHECK(!glperf2_present3d(&g));
    glperf2_draw3d(&g,0xff304050); glperf2_copy3d(&g);
    store3d(g.rd->offset+g.rd->reserved-4096+512,0,4);
    unsigned shown=scanout_copies3d;
    CHECK(glperf2_present3d(&g)==-EIO && gpu3d.guard_offset==g.rd->offset+g.rd->reserved-4096+512);
    CHECK(scanout_copies3d==shown && gpu3d.lost && test_engine.quarantined && !gpu3d.mesa_active && !locks);
    CHECK(test_engine.drm_done==test_engine.drm_tail && m.reg[0x8128/4]==0x12345678);
    finish();
    puts("fx-glperf2 native ring containment: stuck batch is a hang at its 500 ms deadline (never completed), guard overrun charged at the next presentation after drain and restore PASS");
}
/* fx-glwindow merged with fx-glperf2: the windowed swap keeps its per-box
 * copy (render3d_scanout_window) with either switch. The source is the
 * colour target, so a deferred front stays deferred (the screen holds only
 * the visible boxes, which capture cannot restore): READ or the next redraw
 * executes its copy. On the ring the box copies are one batch that has
 * completed when the swap returns; the lease present keeps its direct path. */
static int glperf2_window_present3d(struct glperf2_ctx *g,const struct render3d_window *w,unsigned *copied)
{
    struct ciuki_w32_render3d_args a={.context=g->c,.resource=g->linear,.width=64,.height=64,.generation=42};
    return render3d_scanout_window(&scratch3d,7,&a,&device,w,copied);
}
static void glperf2_sentinel3d(void)
{
    for (unsigned y=0;y<device.height;y++) for (unsigned x=0;x<device.width;x++) {
        uint32_t v=0x00777777; memcpy(device.mapped+y*device.pitch+x*4,&v,4);
    }
}
static void glperf2_window3d(void)
{
    struct glperf2_ctx g;
    static uint32_t pixels[64*64];
    /* Drawable at (16,8); its lower right part (48..64 x 24..64) is covered. */
    const struct render3d_window w={.x=16,.y=8,.count=2,.box={{16,8,48,64},{48,8,64,24}}};
    for (unsigned ring=0;ring<2;ring++) {
        glperf2_open3d(&g,ring!=0,ring ? 500 : 0);
        /* Frame 1: the linear front is not resident yet, its copy executes. */
        glperf2_draw3d(&g,0xff102030); glperf2_copy3d(&g);
        CHECK(g.rl->resident && g.rl->front==R3D_FRONT_NONE);
        for (unsigned frame=1;frame<=3;frame++) {
            uint32_t clear=frame==1 ? 0xff102030u : 0xff000000u|(frame*0x111111u);
            unsigned materialized=scratch3d.materialized_copies;
            if (frame>1) {
                /* Frame 3 redraws the source of frame 2's deferred front. */
                glperf2_draw3d(&g,clear);
                CHECK(scratch3d.materialized_copies==materialized+(frame==3));
                materialized=scratch3d.materialized_copies;
                unsigned writes=writes3d;
                glperf2_copy3d(&g);
                CHECK(writes3d==writes && g.rl->front==R3D_FRONT_DEFERRED && g.rl->copied_from==g.color);
            }
            glperf2_sentinel3d();
            unsigned copied=0,shown=scanout_copies3d,boxes=(unsigned)gpu3d.window_copies,accesses=memory3d;
            CHECK(!glperf2_window_present3d(&g,&w,&copied) && copied==2);
            CHECK(scanout_copies3d==shown+2 && gpu3d.window_copies==boxes+2 && !locks);
            /* Source, depth and linear guard pages sampled: 3 x 32 words. */
            CHECK(memory3d-accesses==3*32);
            CHECK(g.rl->front==(frame==1 ? R3D_FRONT_NONE : R3D_FRONT_DEFERRED));
            CHECK(scratch3d.materialized_copies==materialized && !scratch3d.captures);
            if (ring) CHECK(gpu3d.mesa_active && gpu3d.native_ring && gpu3d.mesa_parked &&
                test_engine.drm_done==gpu3d.present_ticket && test_engine.drm_done==test_engine.drm_tail);
            else CHECK(!gpu3d.mesa_active);
            /* Boxes at (box - origin) of the frame; covered and outside untouched. */
            CHECK(glperf2_screen3d(16,8)==0x804020 && glperf2_screen3d(47,63)==(clear&0xffffffu) &&
                glperf2_screen3d(40,60)==(clear&0xffffffu) && glperf2_screen3d(63,23)==0x804020);
            CHECK(glperf2_screen3d(56,40)==0x777777 && glperf2_screen3d(15,8)==0x777777 &&
                glperf2_screen3d(16,7)==0x777777 && glperf2_screen3d(0,63)==0x777777);
        }
        /* GL_FRONT after a windowed swap: the deferred copy, the whole frame
         * (covered part included), no screen read-back. */
        unsigned drains=(unsigned)gpu3d.native_drains;
        glperf2_read3d(&g,g.linear,pixels);
        CHECK(g.rl->front==R3D_FRONT_NONE && !scratch3d.captures && !gpu3d.captures);
        CHECK((pixels[63*64+63]&0xffffffu)==0x333333 && (pixels[64+1]&0xffffffu)==0x804020);
        CHECK(!ring || gpu3d.native_drains==drains+1);
        /* A redraw after a windowed swap executes the deferred copy first. */
        glperf2_draw3d(&g,0xff444444); glperf2_copy3d(&g);
        CHECK(g.rl->front==R3D_FRONT_DEFERRED);
        unsigned copied=0,materialized=scratch3d.materialized_copies;
        CHECK(!glperf2_window_present3d(&g,&w,&copied) && copied==2 && g.rl->front==R3D_FRONT_DEFERRED);
        glperf2_draw3d(&g,0xff555555);
        CHECK(scratch3d.materialized_copies==materialized+1 && g.rl->front==R3D_FRONT_NONE);
        glperf2_read3d(&g,g.linear,pixels);
        CHECK((pixels[63*64+63]&0xffffffu)==0x444444);
        /* The lease present of the same service keeps the direct path. */
        glperf2_copy3d(&g);
        unsigned shown=scanout_copies3d;
        CHECK(!glperf2_present3d(&g) && g.rl->front==R3D_FRONT_SCANOUT);
        if (ring) CHECK(gpu3d.native_ring && test_engine.drm_visible==gpu3d.present_ticket);
        else CHECK(scanout_copies3d==shown+1);
        CHECK(!render3d_close(&scratch3d) && allocations3d==glperf2_base3d && !gpu3d.mesa_active && !locks);
        CHECK(test_engine.drm_done==test_engine.drm_tail && m.reg[0x8128/4]==0x12345678 && !gpu3d.lost);
        CHECK(glperf2_screen3d(63,63)==0x555555);
        finish();
    }
    puts("fx-glperf2 with fx-glwindow: windowed swap per box with the switch off and on (ring batch completed on return), deferred front kept and copied on READ or redraw, lease present direct PASS");
}
static void glperf23d(void) { glperf2_one_copy3d(); glperf2_ring3d(); glperf2_window3d(); }
