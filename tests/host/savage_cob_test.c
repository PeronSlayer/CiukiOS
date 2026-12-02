/* SPDX-License-Identifier: MIT
 * fx-savagecob: the production owner transport with the upstream command
 * overflow buffer (COB) and a timed bus/GPU model.
 *
 * Upstream path: xf86-video-savage 2.3.9 SavageInitialize2DEngine enables
 * the 128 KiB COB on SuperSavage unless DisableCOB (savage_accel.c,
 * savage_driver.c PreInit/layout); Linux v6.1 savage_bci.c
 * savage_bci_wait_fifo_s4 admits n words while used <= cob_size + 32 - n
 * and savage_fake_dma_flush feeds PIO in SAVAGE_DMA_PAGE_SIZE pages.
 *
 * The model's costs (UC write, status read, per-word parse, per-draw raster)
 * are inputs calibrated on the trial-machine records quoted in
 * docs/validation/fx-savagecob.md. The results are model figures, not
 * hardware measurements. */
#include "savage2d_fixture.inc"

#define RING (1u<<16)
#define COB_ENTRIES (SAVAGE_COB_BYTES/4u)
static struct bus {
    uint64_t cpu_ns, gpu_free_ns, write_ns, read_ns, parse_ns, raster_ns;
    uint64_t finish[RING];
    unsigned head, count, capacity, peak, overflow, left;
    bool vertex;
    struct { uint64_t at; uint16_t tag; } tags[256];
    unsigned tag_head, tag_count;
    uint16_t event;
    uint64_t words, reads;
    uint64_t busy_ns; /* fx-savage16: the model GPU's own busy time */
    uint64_t blit_ns; /* fx-agpport Part B: one screen-sized 0x4bcc0900 copy */
    bool blit;
    bool shadow;      /* fx-hlperf: the DRI shadow status page carries the status (trial shadow=1) */
} bus;
/* fx-hlperf: the shadow status page the engine writes (Linux savage_bci.c
 * status_ptr[0] the queue count, [1] the event tag), refreshed whenever the
 * model's clock is read or a word is written. */
static uint32_t shadow_page[1024];
static void retire(void)
{
    while (bus.count && bus.finish[bus.head]<=bus.cpu_ns) { bus.head=(bus.head+1)%RING; bus.count--; }
    while (bus.tag_count && bus.tags[bus.tag_head].at<=bus.cpu_ns) {
        bus.event=bus.tags[bus.tag_head].tag; bus.tag_head=(bus.tag_head+1)%256u; bus.tag_count--;
    }
}
static void shadow_refresh(void)
{
    if (!bus.shadow) return;
    shadow_page[0]=bus.count ? bus.count : 0x00e00000u; shadow_page[1]=bus.event;
}
static void bus_write(void *ctx,uint32_t offset,uint32_t value)
{
    if (offset<SAVAGE_BCI || offset>=SAVAGE_BCI+120*1024) { model_write(ctx,offset,value); return; }
    bus.cpu_ns+=bus.write_ns; retire(); bus.words++;
    /* The BCI never accepts more than the on-chip queue plus the COB. */
    if (bus.count>=bus.capacity) bus.overflow++;
    uint64_t cost=bus.parse_ns;
    if (!bus.left) {
        /* The EXA copy's blit follows its E2-E5 register packet. */
        bus.blit=value==0x4bcc0900u;
        unsigned size=bus.blit ? 4 : mesa_packet_words(value);
        CHECK(size!=0);
        bus.left=size ? size : 1; bus.vertex=(value&0xf8000000u)==0x80000000u;
    }
    if (!--bus.left && bus.vertex) cost+=bus.raster_ns;
    if (!bus.left && bus.blit) cost+=bus.blit_ns;
    uint64_t start=bus.gpu_free_ns>bus.cpu_ns ? bus.gpu_free_ns : bus.cpu_ns;
    bus.gpu_free_ns=start+cost; bus.busy_ns+=cost;
    CHECK(bus.count<RING);
    bus.finish[(bus.head+bus.count++)%RING]=bus.gpu_free_ns;
    if (bus.count>bus.peak) bus.peak=bus.count;
    if ((value&0xffff0000u)==0x98000000u) {
        CHECK(bus.tag_count<256);
        bus.tags[(bus.tag_head+bus.tag_count++)%256u].at=bus.gpu_free_ns;
        bus.tags[(bus.tag_head+bus.tag_count-1)%256u].tag=(uint16_t)value;
    }
    shadow_refresh();
}
static uint32_t bus_read(void *ctx,uint32_t offset)
{
    if (offset!=SAVAGE_STATUS && offset!=SAVAGE_EVENT_STATUS) return model_read(ctx,offset);
    bus.cpu_ns+=bus.read_ns; bus.reads++; retire();
    if (offset==SAVAGE_EVENT_STATUS) return bus.event;
    /* MM48C60: engines idle (bits 23:21) once the queue is empty; bits
     * 20:0 count the entries still queued (X.Org WaitQueue4 mask). */
    return bus.count ? 0x00000000u|bus.count : 0x00e00000u;
}
static uint64_t bus_now(void *ctx) { (void)ctx; if (bus.shadow) { retire(); shadow_refresh(); } return bus.cpu_ns/1000u; }
static int bus_delay(void *ctx,uint32_t us) { (void)ctx; bus.cpu_ns+=(uint64_t)us*1000u; return 0; }
static void bus_drain(void *ctx) { (void)ctx; }

/* One Quake III-sized frame (fx-q3front: 36,051,954 words / 1558 frames =
 * about 23k words): 182 surfaces, each a 4-register state packet and a
 * 12-vertex primitive with the full 10-word vertex (Mesa savage
 * savage_emit... through the verified Linux DRM output shapes). */
#define SURFACES 182u
#define SURFACE_WORDS (5u+1u+12u*10u)
static uint32_t frame[SURFACES*SURFACE_WORDS];
static unsigned frame_words(void)
{
    unsigned n=0;
    for (unsigned i=0;i<SURFACES;i++) {
        frame[n++]=0x96000000u|(4u<<16)|0x20u;
        for (unsigned r=0;r<4;r++) frame[n++]=0x1000u*i+r;
        frame[n++]=0x80000000u|(12u<<16);
        for (unsigned v=0;v<120;v++) frame[n++]=0x3f800000u+v;
    }
    return n;
}
static void start_cob(uint32_t cob)
{
    prepare(32); m.exact_clock=true;
    CHECK(!test_engine.ops.stop(&test_engine));
    memset(&test_engine,0,sizeof(test_engine));
    struct savage_io io=model_io();
    CHECK(!savage2d_start_chip(&test_engine,&io,&device,SAVAGE_SUPER,m.cursor_page,0x100000,cob));
    test_engine.render3d_qualified=true;
}
static void bind_bus(unsigned capacity)
{
    struct savage2d *s=&test_engine;
    memset(&bus,0,sizeof(bus)); bus.capacity=capacity; bus.event=(uint16_t)m.reg[SAVAGE_EVENT_STATUS/4];
    s->io.write32=bus_write; s->io.read32=bus_read; s->io.now_us=bus_now; s->io.delay_us=bus_delay; s->io.drain=bus_drain;
}
struct run { uint64_t frame_us, submit_us, fifo_wait_us, stalls, fence_us, reads; unsigned peak, overflow; int error; };
/* Mesa flushes its command buffer several times per frame (savageioctl.c
 * savageFlushCmdBuf), so game/TNL CPU work interleaves with submission and
 * the GPU drains earlier buffers meanwhile. The present drains the queue
 * (savage-async-submission.md item 7), then the desktop runs. */
static struct run run_frames(unsigned frames,uint64_t gpu_ns,uint64_t cpu_ns,uint64_t desktop_ns)
{
    struct savage2d *s=&test_engine;
    s->drm_overlap=false;  /* fx-agpport: the drained presentation (present_overlap=0) */
    unsigned n=frame_words();
    bus.write_ns=450; bus.read_ns=1000; bus.parse_ns=50;
    bus.raster_ns=(gpu_ns-(uint64_t)n*bus.parse_ns)/SURFACES;
    struct run r={0};
    uint64_t start=bus.cpu_ns,wait0=s->fifo_wait_us,stall0=s->fifo_waits,reads0=s->fifo_samples;
    const unsigned chunks=8,per=n/chunks;
    for (unsigned f=0;f<frames && !r.error;f++) {
        for (unsigned c=0;c<chunks && !r.error;c++) {
            bus.cpu_ns+=cpu_ns/chunks;
            unsigned from=c*per,to=c==chunks-1 ? n : from+per;
            /* Chunks end at surface boundaries. */
            from=from/SURFACE_WORDS*SURFACE_WORDS; if (c!=chunks-1) to=to/SURFACE_WORDS*SURFACE_WORDS;
            uint64_t t=bus.cpu_ns;
            for (unsigned at=from;at<to && !r.error;) {
                unsigned done=0;
                r.error=savage2d_drm_queue(s,frame+at,to-at,&done,!c && at==from);
                if (!r.error && !done) r.error=-EIO;
                at+=done;
            }
            r.submit_us+=(bus.cpu_ns-t)/1000u;
        }
        uint64_t t=bus.cpu_ns;
        if (!r.error) r.error=savage2d_drm_finish(s);
        r.fence_us+=(bus.cpu_ns-t)/1000u;
        bus.cpu_ns+=desktop_ns;
    }
    r.frame_us=(bus.cpu_ns-start)/1000u/frames;
    r.submit_us/=frames; r.fence_us/=frames;
    r.fifo_wait_us=(s->fifo_wait_us-wait0)/frames; r.stalls=(s->fifo_waits-stall0)/frames;
    r.reads=(s->fifo_samples-reads0)/frames; /* MM48C60 reads of the queue-space wait */ r.peak=bus.peak; r.overflow=bus.overflow;
    return r;
}
static void report(const char *name,unsigned cob,uint64_t gpu_ms,const struct run *r)
{
    printf("SAVAGE_COB_MODEL case=%s cob_entries=%u gpu_ms=%llu frame_us=%llu fps_x10=%llu submit_us=%llu fifo_wait_us=%llu stalls=%llu fifo_samples=%llu fence_us=%llu fifo_peak=%u overflow=%u\n",
        name,cob,(unsigned long long)gpu_ms,(unsigned long long)r->frame_us,
        (unsigned long long)(r->frame_us ? 10000000u/r->frame_us : 0),(unsigned long long)r->submit_us,
        (unsigned long long)r->fifo_wait_us,(unsigned long long)r->stalls,(unsigned long long)r->reads,
        (unsigned long long)r->fence_us,r->peak,r->overflow);
}
/* The trial records (fx-q3front, 15 frames per second): game 106 ms/s,
 * display submission 640 ms/s of which FIFO wait 440 ms/s, present 100 ms/s
 * of which fence wait 99 ms/s. CPU without waits per frame: about 7 ms game,
 * 13 ms submission (verifier included: 3 ms on top of the modelled PIO),
 * about 4 ms desktop. The GPU's own time per frame lies between the waits
 * (29.4+6.6 = 36 ms) and the submission plus tail (42.7+6.6 = 49 ms). */
static void cost_model(void)
{
    static const uint64_t gpu_ms[]={36,45,49};
    for (unsigned g=0;g<3;g++) {
        uint64_t gpu=gpu_ms[g]*1000000u,cpu=10000000u,desk=4000000u;
        start_cob(0); bind_bus(BCI_FIFO_WORDS);
        struct run off=run_frames(6,gpu,cpu,desk);
        CHECK(!off.error && !test_engine.quarantined);
        report("disablecob",0,gpu_ms[g],&off); finish();
        start_cob(0x7e0000); bind_bus(BCI_FIFO_WORDS+COB_ENTRIES);
        struct run on=run_frames(6,gpu,cpu,desk);
        CHECK(!on.error && !test_engine.quarantined);
        report("cob",COB_ENTRIES,gpu_ms[g],&on); finish();
        /* Without the COB the transport never exceeds the 32 entries and
         * spends most of the submission waiting (the trial record). */
        CHECK(!off.overflow && off.peak<=BCI_FIFO_WORDS);
        CHECK(off.fifo_wait_us*2>off.submit_us && off.stalls>200);
        /* With the COB the frame fits the overflow buffer: no queue wait,
         * the GPU time moves to the present's fence, and the frame takes
         * about the GPU's own time instead of CPU + GPU serialised. */
        CHECK(!on.overflow && on.peak>BCI_FIFO_WORDS && on.peak<=BCI_FIFO_WORDS+COB_ENTRIES);
        CHECK(on.fifo_wait_us*100<off.fifo_wait_us+100 && on.stalls*50<off.stalls+50);
        CHECK(on.reads*20<off.reads);
        CHECK(on.frame_us*100<off.frame_us*90);
        CHECK(on.submit_us*2<off.submit_us);
    }
    puts("Savage COB: timed bus/GPU model (36/45/49 ms GPU per Quake III frame), queue waits move to the present fence, no overflow PASS");
}
/* A frame larger than the COB still waits for capacity, never overflowing
 * the BCI (Linux savage_bci_wait_fifo_s4: used <= cob_size + 32 - n). */
static void cob_full(void)
{
    start_cob(0x7e0000); bind_bus(BCI_FIFO_WORDS+COB_ENTRIES);
    struct savage2d *s=&test_engine;
    unsigned n=frame_words();
    /* A GPU slower than the CPU: 200 us per draw, the PIO three times
     * faster, so three frames outrun the 32 + 32768 entries. */
    bus.write_ns=450; bus.read_ns=1000; bus.parse_ns=50; bus.raster_ns=200000;
    unsigned total=0; int e=0;
    for (unsigned rep=0;rep<3 && !e;rep++)
        for (unsigned at=0;at<n && !e;) { unsigned done=0; e=savage2d_drm_queue(s,frame+at,n-at,&done,!rep && !at); at+=done; total+=done; }
    CHECK(!e && total==3*n && !s->quarantined);
    CHECK(!bus.overflow && bus.peak<=BCI_FIFO_WORDS+COB_ENTRIES && bus.peak+2048>BCI_FIFO_WORDS+COB_ENTRIES);
    CHECK(s->fifo_waits>0 && s->fifo_used_max<=BCI_FIFO_WORDS+COB_ENTRIES);
    CHECK(!savage2d_drm_finish(s) && s->cpu_safe && !s->event_pending);
    finish();
    puts("Savage COB: a stream beyond the overflow buffer waits for capacity and never overflows the BCI PASS");
}
/* The previous transport refused the shared 3D owner on any COB-enabled
 * engine (s->cob_offset) and credited only the 32 on-chip entries. */
static void cob_admission(void)
{
    start_cob(0x7e0000);
    struct savage2d *s=&test_engine;
    CHECK(s->cob_offset==0x7e0000 && s->cob_entries==COB_ENTRIES);
    CHECK(m.reg[0x48c14/4]==((0x7e0000u>>11)|(2u<<29)) && (m.reg[BCI_CONTROL/4]&0xcu)==0xcu);
    bind_bus(BCI_FIFO_WORDS+COB_ENTRIES);
    unsigned n=frame_words(),done=0;
    bus.write_ns=450; bus.read_ns=1000; bus.parse_ns=50; bus.raster_ns=100000;
    CHECK(!savage2d_drm_queue(s,frame,n,&done,true) && done==n);
    /* One status read admits the whole frame: no 32-word refills. */
    CHECK(bus.reads<=3 && !s->fifo_waits && bus.peak>BCI_FIFO_WORDS && !bus.overflow);
    const uint32_t restore_bitmap[4]={1,2,3,4};
    CHECK(!savage2d_drm_finish(s) && !savage2d_drm_restore(s,UINT32_MAX,restore_bitmap));
    uint32_t packet[]={0x96010020u,0};
    CHECK(!savage2d_render3d_packet(s,packet,2));
    finish();
    /* Disabled COB keeps the 32-entry credit (Linux cob_size == 0). */
    start_cob(0); CHECK(!test_engine.cob_entries && !(m.reg[BCI_CONTROL/4]&4u)); finish();
    puts("Savage COB: SuperSavage 3D transport admitted with the upstream COB, one status read per frame PASS");
}
/* Upstream layout over the installed memory (savage_driver.c PreInit CR36
 * probe) when the firmware total is short, as on the trial machine. */
static void cob_plan(void)
{
    struct savage_ddx_layout l;
    CHECK(savage_ddx_installed_vram(0x8c2e,0x06,0)==16u<<20);
    CHECK(savage_ddx_installed_vram(0x8c2e,0x00,0)==2u<<20);
    CHECK(savage_ddx_installed_vram(0x8a22,0xe0,0)==32u<<20); /* Savage4 code 7 */
    CHECK(savage_ddx_installed_vram(0x8a22,0x20,0x40)==8u<<20); /* CR68 4x2Mx32 quirk */
    CHECK(!savage_ddx_cob_plan(0x8c2e,15532032,16u<<20,&l));
    CHECK(l.cob==0xfe0000 && l.cob_bytes==0x20000 && l.cob_index==2 && l.vram==16u<<20);
    CHECK(l.cursor<=15532032-4096 && l.usable<=l.cursor && l.threshold_hi==32768+32-2560);
    /* A probe that disagrees with the firmware total falls back to it. */
    CHECK(!savage_ddx_cob_plan(0x8c2e,15532032,2u<<20,&l) && !l.cob_bytes && l.vram==15532032);
    CHECK(!savage_ddx_cob_plan(0x8c2e,8u<<20,0,&l) && l.cob==0x7e0000 && l.cursor==0x7df000);
    /* Early chips keep the mandatory COB and refuse without one. */
    CHECK(!savage_ddx_cob_plan(0x8a20,8u<<20,8u<<20,&l) && l.cob==0x7e0000 && l.cob_index==7);
    CHECK(savage_ddx_cob_plan(0x8a20,15532032,2u<<20,&l)<0);
    puts("Savage COB: upstream layout over the installed memory, firmware fallback and DisableCOB only when no COB fits PASS");
}
/* fx-savage16: the [3d] gpu record's estimate against the model GPU's
 * own busy time. busy_us only adds time proven by reads the transport
 * already makes, so it never exceeds the GPU's busy time (beyond the
 * sub-microsecond gaps of a GPU faster than PIO between two words and
 * whole-microsecond clock steps); pending_us adds the observation latency
 * (this model polls only at the present, so it spans the frame's CPU work).
 * Old code: neither counter exists. */
static void gpu_estimate(void)
{
    static const struct { const char *name; uint64_t gpu_ns, cpu_ns; } cases[]={
        {"gpu_bound",90000000u,10000000u},  /* 90 ms GPU, 10 ms CPU a frame */
        {"cpu_bound",3000000u,60000000u},   /*  3 ms GPU, 60 ms CPU a frame */
        {"trial_like",45000000u,20000000u}, /* fx-savagecob's 45 ms, game+verifier */
    };
    for (unsigned i=0;i<3;i++) {
        struct savage2d *s=&test_engine;
        start_cob(0x7e0000); bind_bus(BCI_FIFO_WORDS+COB_ENTRIES);
        uint64_t t0=bus.cpu_ns,busy0=s->gpu_busy_us,pending0=s->gpu_pending_us,wait0=s->poll_us+s->fifo_wait_us;
        struct run r=run_frames(6,cases[i].gpu_ns,cases[i].cpu_ns,4000000u);
        CHECK(!r.error && !s->quarantined);
        uint64_t now=bus.cpu_ns/1000u; savage2d_gpu_split(s,now);
        uint64_t window=now-t0/1000u,busy=s->gpu_busy_us-busy0,pending=s->gpu_pending_us-pending0,truth=bus.busy_ns/1000u;
        uint64_t wait=s->poll_us+s->fifo_wait_us-wait0;
        printf("SAVAGE_GPU_MODEL case=%s window_us=%llu true_busy_us=%llu busy_us=%llu pending_us=%llu wait_us=%llu frame_us=%llu\n",
            cases[i].name,(unsigned long long)window,(unsigned long long)truth,(unsigned long long)busy,
            (unsigned long long)pending,(unsigned long long)wait,(unsigned long long)r.frame_us);
        CHECK(busy<=truth+truth/50+64 && pending>=busy && pending<=window && !s->gpu_proof_open && !s->gpu_pending_open);
        if (i==0) CHECK(truth*10>=window*8 && busy*10>=window*8);      /* bound=gpu */
        if (i==1) CHECK(truth*4<window && busy*10<window*8 && wait*5<window); /* bound=cpu */
        if (i==2) CHECK(busy*10>=truth*9);
        finish();
    }
    puts("Savage GPU estimate: proven busy never exceeds the model GPU, gpu-bound >= 80%, cpu-bound waits < 20% PASS");
}
/* fx-agpport Part B: presentation overlap in the timed model.
 *
 * Each frame is Mesa's own sequence on the production transport: eight
 * command-buffer flushes with game/TNL work between them, then
 * savageSwapBuffers (Mesa 7.11.2 savageioctl.c:440-474): wait for the
 * previous swap's event (lastSwap), queue SAVAGE_CMD_SWAP, emit an event;
 * then the lease presentation and the rest of the system (desktop_ns).
 *   old: the presentation drains the ring (savage2d_drm_finish), gives the
 *        shared state back, copies front -> scanout with two synchronous
 *        packets, and the next frame sets the claim up again;
 *   new: it waits for the previous presentation's ticket only and queues
 *        the mask and the copy behind the SWAP (savage3d_mesa_present).
 * blit_ns is a model input (a screen-sized engine copy), like the costs
 * above; the figures are model results, not hardware measurements. */
struct overlap { uint64_t frame_us, present_us, swap_wait_us, busy_us, wait_us, window_us, truth_us; unsigned ring_max; int error; };
static struct overlap run_present(unsigned frames,unsigned warm,uint64_t gpu_ns,uint64_t cpu_ns,uint64_t desktop_ns,bool overlap)
{
    struct savage2d *s=&test_engine;
    s->drm_overlap=overlap;  /* fx-agpport: display3d.cfg present_overlap */
    unsigned n=frame_words();
    bus.write_ns=450; bus.read_ns=1000; bus.parse_ns=50; bus.blit_ns=1500000;
    bus.raster_ns=(gpu_ns-(uint64_t)n*bus.parse_ns)/SURFACES;
    const uint32_t swap[]={0x960400e2u,0x900000u,0x11200320u,0xa00000u,0x11200320u,0x4bcc0900u,0,0,(600u<<16)|800u};
    const uint32_t mask[]={0x960100d7u,UINT32_MAX};
    const uint32_t copy[]={0x960400e2u,0,0x10200320u,0x900000u,0x11200320u,0x4bcc0900u,0,0,(600u<<16)|800u};
    uint32_t queued[11]; memcpy(queued,mask,sizeof(mask)); memcpy(queued+2,copy,sizeof(copy));
    const uint32_t bitmap[4]={1,2,3,4};
    struct overlap r={0};
    uint64_t last_swap=0,last_copy=0,start=0,busy0=0,wait0=0,truth0=0;
    const unsigned chunks=8,per=n/chunks;
    bool setup=true;
    for (unsigned f=0;f<frames && !r.error;f++) {
        if (f==warm) {
            start=bus.cpu_ns; savage2d_gpu_split(s,start/1000u);
            busy0=s->gpu_busy_us; wait0=s->poll_us+s->fifo_wait_us; s->drm_high_water=s->drm_count;
            truth0=bus.busy_ns;
        }
        for (unsigned c=0;c<chunks && !r.error;c++) {
            bus.cpu_ns+=cpu_ns/chunks;
            unsigned from=c*per,to=c==chunks-1 ? n : from+per;
            from=from/SURFACE_WORDS*SURFACE_WORDS; if (c!=chunks-1) to=to/SURFACE_WORDS*SURFACE_WORDS;
            for (unsigned at=from;at<to && !r.error;) {
                unsigned done=0;
                r.error=savage2d_drm_queue(s,frame+at,to-at,&done,setup);
                if (!r.error && !done) r.error=-EIO;
                at+=done; setup=false;
            }
        }
        /* savageSwapBuffers: lastSwap wait, SWAP, new event. */
        uint64_t t=bus.cpu_ns; unsigned done=0;
        if (!r.error && last_swap>s->drm_done) r.error=savage2d_drm_wait(s,last_swap);
        if (f>=warm) r.swap_wait_us+=(bus.cpu_ns-t)/1000u;
        if (!r.error) r.error=savage2d_drm_queue(s,swap,9,&done,false);
        last_swap=s->drm_tail;
        /* The lease presentation. */
        t=bus.cpu_ns;
        if (!overlap) {
            if (!r.error) r.error=savage2d_drm_finish(s);
            if (!r.error) r.error=savage2d_drm_restore(s,UINT32_MAX,bitmap);
            if (!r.error) r.error=savage2d_render3d_packet(s,mask,2);
            if (!r.error) r.error=savage2d_render3d_packet(s,copy,9);
            setup=true;
        } else {
            /* One frame in flight: copy N-1 is proven before copy N is
             * queued, and SWAP N precedes copy N in the ring. */
            if (!r.error && last_copy>s->drm_done) r.error=savage2d_drm_wait(s,last_copy);
            CHECK(r.error || (s->drm_done>=last_copy && last_swap>last_copy));
            s->drm_visible=s->drm_tail+1;
            if (!r.error) r.error=savage2d_drm_queue(s,queued,11,&done,false);
            CHECK(r.error || (done==11 && s->drm_tail==last_swap+1));
            s->drm_visible=last_copy=s->drm_tail;
        }
        if (f>=warm) r.present_us+=(bus.cpu_ns-t)/1000u;
        bus.cpu_ns+=desktop_ns;
    }
    uint64_t now=bus.cpu_ns/1000u; savage2d_gpu_split(s,now);
    unsigned measured=frames-warm;
    r.window_us=now-start/1000u; r.frame_us=r.window_us/measured;
    r.present_us/=measured; r.swap_wait_us/=measured;
    r.busy_us=s->gpu_busy_us-busy0; r.wait_us=s->poll_us+s->fifo_wait_us-wait0; r.ring_max=s->drm_high_water;
    r.truth_us=(bus.busy_ns-truth0)/1000u;
    if (!r.error) r.error=savage2d_drm_finish(s);
    return r;
}
static const char *overlap_bound(const struct overlap *r)
{ return r->busy_us*10>=r->window_us*8 ? "gpu" : r->wait_us*5<r->window_us ? "cpu" : "mixed"; }
static void overlap_model(void)
{
    static const struct { const char *name; uint64_t gpu_ns, cpu_ns; } cases[]={
        {"gpu_bound",90000000u,10000000u},  /* 90 ms GPU, 10 ms CPU a frame */
        {"trial_like",45000000u,20000000u}, /* fx-savagecob's 45 ms, game+verifier */
        {"balanced",30000000u,30000000u},
        {"cpu_bound",3000000u,60000000u},   /*  3 ms GPU, 60 ms CPU a frame */
    };
    for (unsigned i=0;i<ARRAY_SIZE(cases);i++) {
        struct overlap r[2];
        for (unsigned overlap=0;overlap<2;overlap++) {
            start_cob(0x7e0000); bind_bus(BCI_FIFO_WORDS+COB_ENTRIES);
            r[overlap]=run_present(18,8,cases[i].gpu_ns,cases[i].cpu_ns,4000000u,overlap);
            CHECK(!r[overlap].error && !test_engine.quarantined && !bus.overflow);
            CHECK(test_engine.cpu_safe && !test_engine.event_pending && test_engine.drm_done==test_engine.drm_tail);
            finish();
        }
        uint64_t gpu_us=cases[i].gpu_ns/1000u+3000u; /* frame + SWAP + copy */
        long long gain=((long long)r[0].frame_us-(long long)r[1].frame_us)*1000/(long long)r[0].frame_us;
        printf("SAVAGE_OVERLAP_MODEL case=%s gpu_us=%llu cpu_us=%llu old_frame_us=%llu new_frame_us=%llu old_fps_x10=%llu new_fps_x10=%llu gain_permille=%lld old_present_us=%llu new_present_us=%llu old_swap_wait_us=%llu new_swap_wait_us=%llu old_bound=%s new_bound=%s new_ring_max=%u\n",
            cases[i].name,(unsigned long long)gpu_us,(unsigned long long)(cases[i].cpu_ns/1000u),
            (unsigned long long)r[0].frame_us,(unsigned long long)r[1].frame_us,
            (unsigned long long)(10000000u/r[0].frame_us),(unsigned long long)(10000000u/r[1].frame_us),gain,
            (unsigned long long)r[0].present_us,(unsigned long long)r[1].present_us,
            (unsigned long long)r[0].swap_wait_us,(unsigned long long)r[1].swap_wait_us,overlap_bound(&r[0]),overlap_bound(&r[1]),r[1].ring_max);
        /* Never slower; the drain is gone from the presentation. */
        CHECK(r[1].frame_us<=r[0].frame_us+r[0].frame_us/200);
        if (i<3) CHECK(r[1].present_us*4<r[0].present_us+400);
        /* GPU-bound: the frame takes the GPU's own time (the CPU's work and
         * the rest of the system overlap it) instead of GPU + serial CPU. */
        if (i<2) CHECK(r[1].frame_us<=gpu_us+gpu_us/50 && r[1].frame_us*100<=r[0].frame_us*96 &&
            !strcmp(overlap_bound(&r[1]),"gpu"));
        /* CPU-bound: nothing to overlap, nothing lost. */
        if (i==3) CHECK(!strcmp(overlap_bound(&r[1]),"cpu") && r[1].frame_us+r[1].frame_us/100>=r[0].frame_us-4000);
    }
    puts("Savage presentation overlap: one frame in flight on the timed model, SWAP before copy, previous copy proven before the next, never slower PASS");
}
/* fx-q3disp (T23 5d2ebc6c, Quake III GPU-bound at 20 fps: [3d] cpu
 * display_us 446-755 ms a second, [3d] driver fifo_wait_us 330-470 ms and
 * fence_poll_us 100-610 ms, [3d] queue fifo_avg=32776/32800): the display
 * worker polled the full COB and the swap event for the whole GPU time.
 * A runtime job (stream_sleep set) now sleeps through backpressure that
 * queued work covers. In the model a sleep is one 1 ms tick in which the
 * CPU belongs to other tasks; the busy poll is every waited microsecond
 * that was not a sleep. Old code: no stream_sleep, the waits poll for the
 * whole GPU time (this test does not build on it; the "poll" run below is
 * the old behaviour, kept for every wait without the hook). */
static struct { uint64_t sleeps; bool refuse; } sleeper;
static int bus_sleep(void *ctx)
{
    (void)ctx;
    if (sleeper.refuse) return -ENOSYS;
    bus.cpu_ns+=1000000u; sleeper.sleeps++; return 0;
}
struct sleep_run { struct overlap o; uint64_t total_us, spin_us, sleep_us, fifo_sleeps, fence_sleeps, idle_sleeps; };
static struct sleep_run run_sleep(uint64_t gpu_ns,uint64_t cpu_ns,bool sleep)
{
    struct savage2d *s=&test_engine;
    start_cob(0x7e0000); bind_bus(BCI_FIFO_WORDS+COB_ENTRIES);
    memset(&sleeper,0,sizeof(sleeper));
    s->stream_sleep=sleep ? bus_sleep : 0; s->stream_sleep_arg=0;
    uint64_t wait0=s->poll_us+s->fifo_wait_us,sleep0=s->sleep_us;
    uint64_t f0=s->fifo_sleeps,e0=s->fence_sleeps,i0=s->idle_sleeps;
    uint64_t t0=bus.cpu_ns;
    struct sleep_run r={.o=run_present(18,8,gpu_ns,cpu_ns,4000000u,true)};
    r.total_us=(bus.cpu_ns-t0)/1000u; /* the whole run, as the wait counters */
    uint64_t wait=s->poll_us+s->fifo_wait_us-wait0;
    r.sleep_us=s->sleep_us-sleep0; r.spin_us=wait>r.sleep_us ? wait-r.sleep_us : 0;
    r.fifo_sleeps=s->fifo_sleeps-f0; r.fence_sleeps=s->fence_sleeps-e0; r.idle_sleeps=s->idle_sleeps-i0;
    CHECK(!r.o.error && !s->quarantined && !bus.overflow && s->cpu_safe && !s->event_pending);
    CHECK(sleep || (!r.fifo_sleeps && !r.fence_sleeps && !r.idle_sleeps && !r.sleep_us));
    s->stream_sleep=0;
    finish();
    return r;
}
static void sleep_model(void)
{
    static const struct { const char *name; uint64_t gpu_ns, cpu_ns; } cases[]={
        {"gpu_bound",90000000u,10000000u},
        {"trial_like",45000000u,20000000u},  /* the 5d2ebc6c gameplay seconds: 49 ms frames */
        {"fence_bound",30000000u,8000000u},  /* one frame in the COB: the swap event waits */
        {"cpu_bound",3000000u,60000000u},
    };
    for (unsigned i=0;i<ARRAY_SIZE(cases);i++) {
        struct sleep_run poll=run_sleep(cases[i].gpu_ns,cases[i].cpu_ns,false);
        struct sleep_run slept=run_sleep(cases[i].gpu_ns,cases[i].cpu_ns,true);
        uint64_t window=slept.total_us;
        printf("SAVAGE_SLEEP_MODEL case=%s poll_frame_us=%llu sleep_frame_us=%llu window_us=%llu poll_spin_us=%llu sleep_spin_us=%llu sleep_us=%llu fifo_sleeps=%llu fence_sleeps=%llu idle_sleeps=%llu\n",
            cases[i].name,(unsigned long long)poll.o.frame_us,(unsigned long long)slept.o.frame_us,
            (unsigned long long)window,(unsigned long long)poll.spin_us,(unsigned long long)slept.spin_us,
            (unsigned long long)slept.sleep_us,(unsigned long long)slept.fifo_sleeps,
            (unsigned long long)slept.fence_sleeps,(unsigned long long)slept.idle_sleeps);
        /* The frame rate the GPU sets is kept (within 2 % plus one tick). */
        CHECK(slept.o.frame_us<=poll.o.frame_us+poll.o.frame_us/50+1000);
        if (i<3) {
            /* The old poll held the CPU for a quarter or more of the run... */
            CHECK(poll.spin_us*4>=poll.total_us);
            /* ...the sleeping waits poll under 5 % of it. */
            CHECK(slept.spin_us*20<window && slept.sleep_us*10>=poll.spin_us*7);
            CHECK(slept.fence_sleeps>0);
        }
        if (!i) CHECK(slept.fifo_sleeps>0); /* two 90 ms frames outgrow the COB */
    }
    /* A hook that refuses (no fbdev, a host fixture) keeps the old poll. */
    {
        struct savage2d *s=&test_engine;
        start_cob(0x7e0000); bind_bus(BCI_FIFO_WORDS+COB_ENTRIES);
        memset(&sleeper,0,sizeof(sleeper)); sleeper.refuse=true;
        s->stream_sleep=bus_sleep;
        struct overlap o=run_present(6,2,90000000u,10000000u,4000000u,true);
        CHECK(!o.error && !s->quarantined && !sleeper.sleeps && !s->sleep_us);
        s->stream_sleep=0; finish();
    }
    /* A GPU that never drains is still contained at the 3D bound.
     * fx-savageagp: with no engine drain ever measured the feed rule
     * polls (Linux), so this run may not sleep at all; feed_model checks
     * that sleeps after a measured drain move no deadline either. */
    {
        struct savage2d *s=&test_engine;
        start_cob(0x7e0000); bind_bus(BCI_FIFO_WORDS+COB_ENTRIES);
        memset(&sleeper,0,sizeof(sleeper));
        s->stream_sleep=bus_sleep;
        unsigned n=frame_words();
        bus.write_ns=450; bus.read_ns=1000; bus.parse_ns=50; bus.raster_ns=4000000000ull;
        int e=0; uint64_t t0=bus.cpu_ns;
        for (unsigned rep=0;rep<3 && !e;rep++)
            for (unsigned at=0;at<n && !e;) { unsigned done=0; e=savage2d_drm_queue(s,frame+at,n-at,&done,!rep && !at); at+=done; }
        uint64_t us=(bus.cpu_ns-t0)/1000u;
        printf("SAVAGE_SLEEP_HANG error=%d elapsed_us=%llu sleeps=%llu quarantined=%u\n",e,(unsigned long long)us,
            (unsigned long long)sleeper.sleeps,(unsigned)s->quarantined);
        CHECK(e && s->quarantined && s->render3d_hang && us>=RENDER3D_WAIT_US && us<=RENDER3D_WAIT_US*3);
        s->stream_sleep=0; finish();
    }
    puts("Savage sleeping waits: GPU-bound and fence-bound frames keep their rate, the display worker polls < 5 % of the window, hangs still contained PASS");
}
/* fx-savageagp: Mesa 7.11.2 waits for the engine before every texture
 * upload (savagetex.c savageUploadTexImages 1036-1048, WAIT_IDLE_EMPTY or
 * the heap's event), so a level load is batch, idle wait, CPU upload,
 * batch... The fx-q3disp waits polled 200 us and then slept whole ticks,
 * so a batch that completed inside a tick left the engine idle for the
 * rest of it while the CPU slept. The feed rule (owner.c
 * feed_covers_sleep) sleeps only while the queued words cover two ticks at
 * the measured drain rate: here (8 surfaces, about 1.9 ms of engine work
 * per batch) it polls, so the sleeping run keeps the polling run's time
 * and no sleep is ever followed by an idle, empty engine. On the previous
 * owner.c the sleeping run took about a third longer (checked by building
 * this case against it, docs/validation/fx-savageagp.md). */
struct sync_run { uint64_t total_us, fence_sleeps, starved, fed, spin_us; int error; };
static struct sync_run run_sync(bool sleep)
{
    struct savage2d *s=&test_engine;
    start_cob(0x7e0000); bind_bus(BCI_FIFO_WORDS+COB_ENTRIES);
    memset(&sleeper,0,sizeof(sleeper));
    s->stream_sleep=sleep ? bus_sleep : 0; s->stream_sleep_arg=0;
    (void)frame_words();
    bus.write_ns=450; bus.read_ns=1000; bus.parse_ns=50; bus.raster_ns=230000;
    const unsigned batch=8u*SURFACE_WORDS;
    struct sync_run r={0};
    uint64_t f0=s->fence_sleeps,st0=s->starved_sleeps,fed0=s->fed_sleeps,w0=s->poll_us+s->fifo_wait_us,sl0=s->sleep_us;
    uint64_t t0=bus.cpu_ns;
    for (unsigned i=0;i<40 && !r.error;i++) {
        for (unsigned at=0;at<batch && !r.error;) {
            unsigned done=0;
            r.error=savage2d_drm_queue(s,frame+at,batch-at,&done,!at);
            if (!r.error && !done) r.error=-EIO;
            at+=done;
        }
        if (!r.error) r.error=savage2d_drm_finish(s);   /* WAIT_IDLE_EMPTY before the upload */
        bus.cpu_ns+=300000u;                              /* the CPU's texture upload */
    }
    r.total_us=(bus.cpu_ns-t0)/1000u;
    r.fence_sleeps=s->fence_sleeps-f0; r.starved=s->starved_sleeps-st0; r.fed=s->fed_sleeps-fed0;
    uint64_t wait=s->poll_us+s->fifo_wait_us-w0, slept=s->sleep_us-sl0;
    r.spin_us=wait>slept ? wait-slept : 0;
    CHECK(!r.error && !s->quarantined && !bus.overflow && s->cpu_safe && !s->event_pending);
    s->stream_sleep=0; finish();
    return r;
}
static void sync_model(void)
{
    struct sync_run poll=run_sync(false), slept=run_sync(true);
    printf("SAVAGE_SYNC_MODEL poll_total_us=%llu sleep_total_us=%llu fence_sleeps=%llu fed_sleeps=%llu starved_sleeps=%llu sleep_spin_us=%llu\n",
        (unsigned long long)poll.total_us,(unsigned long long)slept.total_us,(unsigned long long)slept.fence_sleeps,
        (unsigned long long)slept.fed,(unsigned long long)slept.starved,(unsigned long long)slept.spin_us);
    /* fx-kstall: completion can happen during a tick sleep. Keep the
     * throughput bound and prove that the CPU was actually relinquished. */
    CHECK(slept.total_us<=poll.total_us+poll.total_us/50);
    CHECK(slept.fence_sleeps && slept.starved==slept.fence_sleeps);
    CHECK(slept.spin_us*2<poll.spin_us);
    puts("Savage completion waits: upload-sync throughput within 2 %, CPU spin below half, completion during a tick sleep accounted PASS");
}
/* fx-savageagp: the status word classifies every runtime read; a GPU that
 * stops consuming is named (feed-stop, frozen=1) before the 3d-hang line
 * and the CR66 reset. */
static char feed_notice[256];
static unsigned feed_notices;
static void cob_notice(void *ctx,const char *line,unsigned flush_ms)
{
    (void)ctx; (void)flush_ms;
    if (strstr(line,"feed-stop")) { snprintf(feed_notice,sizeof(feed_notice),"%s",line); feed_notices++; }
}
static void feed_model(void)
{
    struct savage2d *s=&test_engine;
    start_cob(0x7e0000); bind_bus(BCI_FIFO_WORDS+COB_ENTRIES);
    memset(&sleeper,0,sizeof(sleeper)); feed_notices=0;
    s->stream_sleep=bus_sleep; s->stream_notice=cob_notice;
    unsigned n=frame_words();
    bus.write_ns=450; bus.read_ns=1000; bus.parse_ns=50; bus.raster_ns=150000;
    /* A healthy GPU-bound burst: reads classified, sleeps audited as fed. */
    uint64_t busy0=s->feed_busy+s->feed_queued;
    for (unsigned rep=0;rep<3;rep++)
        for (unsigned at=0;at<n;) { unsigned done=0; CHECK(!savage2d_drm_queue(s,frame+at,n-at,&done,!rep && !at)); at+=done; }
    CHECK(!savage2d_drm_finish(s));
    CHECK(s->feed_busy+s->feed_queued>busy0 && s->feed_idle>0 && s->drain_peak_wpms>0);
    CHECK(s->fed_sleeps>0 && !s->frozen_stops && !feed_notices);
    CHECK(s->starved_sleeps<=s->fence_sleeps+s->idle_sleeps);
    printf("SAVAGE_FEED_MODEL reads busy_or_queued=%llu idle=%llu fed_sleeps=%llu drain_wpms=%u tick_us=%u\n",
        (unsigned long long)(s->feed_busy+s->feed_queued),(unsigned long long)s->feed_idle,
        (unsigned long long)s->fed_sleeps,s->drain_peak_wpms,s->sleep_tick_us);
    /* Then the GPU stops consuming (a 4 s raster): contained at the 3D
     * bound, named frozen with the queued count first. */
    bus.raster_ns=4000000000ull;
    int e=0;
    uint64_t sleeps0=sleeper.sleeps,t0=bus.cpu_ns;
    for (unsigned rep=0;rep<3 && !e;rep++)
        for (unsigned at=0;at<n && !e;) { unsigned done=0; e=savage2d_drm_queue(s,frame+at,n-at,&done,false); at+=done; }
    uint64_t us=(bus.cpu_ns-t0)/1000u;
    CHECK(e && s->quarantined && s->render3d_hang && s->frozen_stops==1 && feed_notices==1);
    /* Sleeping (the queue covers two ticks at the measured rate) moves no
     * deadline: contained within the 3D bound of the queue call. */
    CHECK(sleeper.sleeps>sleeps0 && us>=RENDER3D_WAIT_US && us<=RENDER3D_WAIT_US*3);
    CHECK(strstr(feed_notice,"[accel] savage feed-stop status=") && strstr(feed_notice," frozen=1 ") && strstr(feed_notice," agp=0"));
    printf("SAVAGE_FEED_STOP %s\n",feed_notice);
    s->stream_sleep=0; s->stream_notice=0; finish();
    puts("Savage feed: status-word classes, fed sleeps, frozen engine named before the reset PASS");
}
/* fx-hlperf (trial upd12t, Half-Life on the Savage: "[3d] gpu
 * busy_us=1010501 window_us=1010502 bound=gpu" at 31 frames/s while the
 * CPU waited 101 us a second for the GPU and every feed read found the
 * engine idle): with the shadow status page (shadow=1) no queue-count read
 * ever closes the proof, and each batch queued before the next read
 * extended it, so busy_us followed the window. The presentation-overlap
 * frames on the shadow page: the proof stays a lower bound of the model
 * GPU's busy time, a CPU-bound game reads cpu, a GPU-bound one still gpu.
 * On the previous owner.c the cpu_bound case read busy_us = window_us,
 * bound=gpu (built against it, docs/validation/fx-hlperf.md). */
static void shadow_estimate(void)
{
    static const struct { const char *name; uint64_t gpu_ns, cpu_ns; } cases[]={
        {"hl_like",3000000u,26000000u},     /* trial upd12t: 31 frames/s, the GPU mostly idle */
        {"gpu_bound",90000000u,10000000u},
    };
    for (unsigned i=0;i<ARRAY_SIZE(cases);i++) {
        start_cob(0x7e0000); bind_bus(BCI_FIFO_WORDS+COB_ENTRIES);
        struct savage2d *s=&test_engine;
        bus.shadow=true; memset(shadow_page,0,sizeof(shadow_page)); shadow_refresh();
        s->shadow=shadow_page; s->shadow_on=true; s->shadow_hi=30240; s->shadow_lo=27680;   /* the trial's thresholds */
        uint64_t mmio0=s->mmio_reads;
        struct overlap r=run_present(18,8,cases[i].gpu_ns,cases[i].cpu_ns,4000000u,true);
        CHECK(!r.error && !test_engine.quarantined && !bus.overflow);
        printf("SAVAGE_SHADOW_ESTIMATE case=%s window_us=%llu true_busy_us=%llu busy_us=%llu wait_us=%llu frame_us=%llu bound=%s mmio_reads=%llu\n",
            cases[i].name,(unsigned long long)r.window_us,(unsigned long long)r.truth_us,(unsigned long long)r.busy_us,
            (unsigned long long)r.wait_us,(unsigned long long)r.frame_us,overlap_bound(&r),
            (unsigned long long)(s->mmio_reads-mmio0));
        CHECK(r.busy_us<=r.truth_us+r.truth_us/50+64);
        if (!i) CHECK(!strcmp(overlap_bound(&r),"cpu") && r.busy_us*4<r.window_us);
        else CHECK(!strcmp(overlap_bound(&r),"gpu"));
        s->shadow_on=false; s->shadow=0; bus.shadow=false;
        finish();
    }
    puts("Savage GPU estimate on the shadow page: proven busy stays below the model GPU, a CPU-bound game reads cpu, a GPU-bound one gpu PASS");
}
int main(void)
{
    cob_plan();
    cob_admission();
    cob_full();
    cost_model();
    gpu_estimate();
    overlap_model();
    shadow_estimate();
    sleep_model();
    sync_model();
    feed_model();
    return failures ? 1 : 0;
}
