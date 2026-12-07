/* SPDX-License-Identifier: MIT
 * fx-q3submit: the production Savage owner transport with the deferred
 * submission queue (src/kernel/drivers/video/drm/submitq.h, owner.c
 * defer_drain) on a timed bus/GPU model, the one of savage_cob_test.c: a
 * BCI of 32 + 32768 entries the model GPU consumes at its own rate, the DRI
 * shadow status page, and a runtime sleep hook that costs one 1 ms tick.
 *
 * What it proves against the code before fx-q3submit (run without the
 * queue's queue_storage, which is that code path unchanged):
 *  - the caller of a submission no longer sleeps for FIFO credit while the
 *    engine works through the words before it (0 sleeps inside the
 *    submission calls; the old path sleeps);
 *  - the BCI receives exactly the same words in exactly the same order,
 *    fences and tags included;
 *  - a full queue still waits (back-pressure), never overflows the BCI and
 *    never drops or reorders a word;
 *  - a ticket whose fence still waits is handed over and completed by the
 *    wait that names it, nothing after it is written early;
 *  - words left deferred reach the engine through polls alone (the display
 *    worker), without one wait;
 *  - an engine that stops consuming is contained by the FIFO wait's own
 *    bound across the hand-overs (fifo_timeout, quarantine, queue dropped).
 * Model figures are not hardware measurements. */
#include "savage2d_fixture.inc"

#define RING (1u<<16)
#define SURFACES 480u
#define COB_ENTRIES (SAVAGE_COB_BYTES/4u)
#define LOG_WORDS (1u<<20)
static struct bus {
    uint64_t cpu_ns, gpu_free_ns, write_ns, read_ns, parse_ns, raster_ns;
    uint64_t finish[RING];
    unsigned head, count, capacity, peak, overflow, left;
    bool vertex, frozen;
    struct { uint64_t at; uint16_t tag; } tags[256];
    unsigned tag_head, tag_count;
    uint16_t event;
    uint64_t words, sleeps;
    /* The frame's large operations first (the clears, the sky and the
     * world's big surfaces: fill-rate work of milliseconds behind a few
     * words), then many cheap words: the first `heavy` primitives of every
     * SURFACES cost heavy_ns each, the others raster_ns. */
    unsigned heavy, prims;
    uint64_t heavy_ns;
    /* fx-q3cpu3, the chip as its drivers describe it (off in the fx-q3submit
     * cases). threshold_page: status word 0 is rewritten only when the queue
     * rises to bciThresholdHi or falls below bciThresholdLo (xf86-video-
     * savage savage_accel.c 166-170), by a cycle of the chip's own that
     * needs page_gap_ns without a BCI store on the bus. retry: a store the
     * queue has no entry for is held until the engine frees one (X's
     * pci_retry option; WaitQueue4 returns at once without NoPCIRetry),
     * counted in stalled / stall_ns. The gap is the model's assumption for
     * the trial machine's slow hand-overs, not a measured chip figure. */
    bool threshold_page, retry, page_high;
    uint64_t page_gap_ns, last_store_ns, stall_ns;
    unsigned stalled, status_reads;
} bus;
static uint32_t shadow_page[1024];
static uint32_t *bci_log;
static unsigned bci_logged;
static void retire(void)
{
    if (bus.frozen) return;
    while (bus.count && bus.finish[bus.head]<=bus.cpu_ns) { bus.head=(bus.head+1)%RING; bus.count--; }
    while (bus.tag_count && bus.tags[bus.tag_head].at<=bus.cpu_ns) {
        bus.event=bus.tags[bus.tag_head].tag; bus.tag_head=(bus.tag_head+1)%256u; bus.tag_count--;
    }
}
/* Linux savage_bci.c status_ptr[0] the queue count, [1] the event tag. The
 * model page is exact (the chip's threshold-crossing updates are bounded by
 * the qualification, owner.c SHADOW_LATENCY_US). */
static void shadow_refresh(void)
{
    shadow_page[1]=bus.event;
    if (!bus.threshold_page) { shadow_page[0]=bus.count ? bus.count : 0x00e00000u; return; }
    const bool high=bus.count>=test_engine.shadow_hi ? true : bus.count<test_engine.shadow_lo ? false : bus.page_high;
    if (high==bus.page_high || bus.cpu_ns-bus.last_store_ns<bus.page_gap_ns) return;
    bus.page_high=high; shadow_page[0]=bus.count ? bus.count : 0x00e00000u;
}
static void bus_write(void *ctx,uint32_t offset,uint32_t value)
{
    if (offset<SAVAGE_BCI || offset>=SAVAGE_BCI+120*1024) { model_write(ctx,offset,value); return; }
    bus.cpu_ns+=bus.write_ns; retire(); bus.words++;
    CHECK(bci_logged<LOG_WORDS); bci_log[bci_logged++]=value;
    if (bus.retry && bus.count>=bus.capacity && !bus.frozen) {
        /* The chip holds the store until its engine frees an entry. */
        uint64_t held=bus.finish[bus.head]>bus.cpu_ns ? bus.finish[bus.head]-bus.cpu_ns : 0;
        bus.cpu_ns+=held; bus.stall_ns+=held; bus.stalled++; retire();
    }
    if (bus.count>=bus.capacity) bus.overflow++;
    bus.last_store_ns=bus.cpu_ns;
    uint64_t cost=bus.parse_ns;
    if (!bus.left) {
        unsigned size=mesa_packet_words(value);
        CHECK(size!=0);
        bus.left=size ? size : 1; bus.vertex=(value&0xf8000000u)==0x80000000u;
    }
    if (!--bus.left && bus.vertex) cost+=bus.prims++%SURFACES<bus.heavy ? bus.heavy_ns : bus.raster_ns;
    uint64_t start=bus.gpu_free_ns>bus.cpu_ns ? bus.gpu_free_ns : bus.cpu_ns;
    bus.gpu_free_ns=start+cost;
    CHECK(bus.count<RING);
    bus.finish[(bus.head+bus.count++)%RING]=bus.gpu_free_ns;
    if (bus.count>bus.peak) bus.peak=bus.count;
    if ((value&0xffff0000u)==0x98000000u) {
        CHECK(bus.tag_count<256);
        bus.tags[(bus.tag_head+bus.tag_count)%256u].at=bus.gpu_free_ns;
        bus.tags[(bus.tag_head+bus.tag_count++)%256u].tag=(uint16_t)value;
    }
    shadow_refresh();
}
static uint32_t bus_read(void *ctx,uint32_t offset)
{
    if (offset!=SAVAGE_STATUS && offset!=SAVAGE_EVENT_STATUS) return model_read(ctx,offset);
    bus.cpu_ns+=bus.read_ns; retire(); shadow_refresh();
    if (offset==SAVAGE_EVENT_STATUS) return bus.event;
    bus.status_reads++;
    return bus.count ? 0x00000000u|bus.count : 0x00e00000u;
}
/* fx-q3dm17: owner clock readings (io.now_us, owner.c hw_now on the T23). */
static uint64_t clock_reads;
static uint64_t bus_now(void *ctx) { (void)ctx; clock_reads++; retire(); shadow_refresh(); return bus.cpu_ns/1000u; }
static int bus_delay(void *ctx,uint32_t us) { (void)ctx; bus.cpu_ns+=(uint64_t)us*1000u; return 0; }
static void bus_drain(void *ctx) { (void)ctx; }
/* fbdev_render3d_sleep: the job sleeps one scheduler tick. */
static int bus_sleep(void *ctx) { (void)ctx; bus.cpu_ns+=1000000u; bus.sleeps++; return 0; }
static void bus_yield(void *ctx) { (void)ctx; }

/* One heavy frame: 480 surfaces of a 4-register state packet and a
 * 12-vertex primitive of 10-word vertices = 60,480 words, the size of the
 * trial machine's median Quake III frame at 1024x768 (boot 124: 7.5 MB of
 * vertices a second at 33 frames). */
#define SURFACE_WORDS (5u+1u+12u*10u)
static uint32_t frame[SURFACES*SURFACE_WORDS];
static unsigned frame_words(void)
{
    unsigned n=0;
    for (unsigned i=0;i<SURFACES;i++) {
        frame[n++]=0x96000000u|(4u<<16)|0x20u;
        for (unsigned r=0;r<4;r++) frame[n++]=0x1000u*i+r;
        frame[n++]=0x80000000u|(12u<<16);
        for (unsigned v=0;v<120;v++) frame[n++]=0x3f800000u+v+(i<<8);
    }
    return n;
}
static uint32_t *queue_storage;
/* fx-q3net2: lendable chunks at the end of the storage (0: none), as the
 * 3D owner attaches them (savage3d_owner.c SAVAGE_DEFER_CHUNKS). */
static unsigned queue_chunks;
static void start(uint32_t queue_words)
{
    prepare(32); m.exact_clock=true;
    CHECK(!test_engine.ops.stop(&test_engine));
    memset(&test_engine,0,sizeof(test_engine));
    struct savage_io io=model_io();
    CHECK(!savage2d_start_chip(&test_engine,&io,&device,SAVAGE_SUPER,m.cursor_page,0x100000,0x7e0000));
    struct savage2d *s=&test_engine;
    s->render3d_qualified=true;
    memset(&bus,0,sizeof(bus)); bus.capacity=BCI_FIFO_WORDS+COB_ENTRIES; bus.event=(uint16_t)m.reg[SAVAGE_EVENT_STATUS/4];
    s->io.write32=bus_write; s->io.read32=bus_read; s->io.now_us=bus_now; s->io.delay_us=bus_delay; s->io.drain=bus_drain;
    bus.write_ns=110; bus.read_ns=1000; bus.parse_ns=50;
    bci_logged=0;
    /* The trial machine's state: one frame in flight, the shadow status
     * page, a runtime job that may sleep. */
    s->drm_overlap=true;
    s->shadow=shadow_page; s->shadow_on=true; shadow_refresh();
    s->stream_sleep=bus_sleep; s->stream_yield=bus_yield;
    /* The feed rule's measured drain rate (owner.c feed_covers_sleep): the
     * trial machine's [3d] feed drain_wpms=138, so a FIFO wait behind a
     * queue above the shadow thresholds sleeps a tick, as there. */
    s->drain_peak_wpms=138;
    free(queue_storage); queue_storage=0;
    if (queue_words) {
        queue_storage=malloc(queue_words*sizeof(*queue_storage)); CHECK(queue_storage!=0);
        CHECK(!savage2d_drm_defer_attach(s,queue_storage,queue_words,queue_chunks ? 4096u : 0u,queue_chunks));
    }
}
static void stop(void)
{
    struct savage2d *s=&test_engine;
    CHECK(!savage2d_drm_defer_attach(s,0,0,0,0));
    s->shadow_on=false; s->shadow=0; s->stream_sleep=0; s->stream_yield=0;
    free(queue_storage); queue_storage=0;
    finish();
}
struct run {
    uint64_t frame_us, submit_us, submit_sleeps, swap_sleeps, fifo_wait_us;
    uint64_t deferred, returns, drains, backpressure;
    /* fx-q3cpu3: stores the model chip held (bus.retry) inside the calls
     * that must not wait for the engine: the submissions. */
    uint64_t submit_stalled, submit_stall_us;
    unsigned peak, overflow, logged, high;
    int error;
    /* fx-q3net2: deferred words copied into the ring and lent (no copy). */
    uint64_t copied, lent;
};
/* fx-q3net2: the verifier's emission. Each flush's words are first written
 * into the faked-DMA buffer, as mesa_drm.c does: the queue's emitter chunk
 * (savage2d_drm_defer_buffer) or, without one, the verifier's own buffer,
 * and submitted from there. After every flush every free chunk is poisoned:
 * a word handed to the engine from a chunk the queue did not own would
 * change the BCI stream, which every case compares word for word. */
static bool emit_mode;
static uint32_t own_buffer[4096];
static void poison_free_chunks(void)
{
    const struct drm_submitq *q=&test_engine.defer;
    for (unsigned c=0;c<q->chunk_count;c++)
        if (q->free_chunks&(1u<<c)) for (unsigned i=0;i<q->chunk_words;i++) q->chunks[c*q->chunk_words+i]=0xdeadbe00u|c;
}
static const uint32_t *emit_flush(const uint32_t *words,unsigned n)
{
    uint32_t *b=savage2d_drm_defer_buffer(&test_engine,queue_storage);
    if (!b) b=own_buffer;
    CHECK(n<=4096u);
    memcpy(b,words,n*sizeof(*words));
    return b;
}
/* Mesa's frame on the production transport: the game's own work
 * (logic_ns), then `chunks` command-buffer flushes with TNL work between
 * them (the control's faked-DMA flushes: every second one unfenced,
 * savage2d_drm_queue_more), then savageSwapBuffers (Mesa 7.11.2
 * savageioctl.c 440-474): wait for the previous swap's event only, then the
 * frame's last fence. The engine's time for the frame is heavy_ms in its
 * first `heavy` primitives and light_ms in all the others. */
static struct run run_frames(unsigned frames,unsigned heavy,uint64_t heavy_ms,uint64_t light_ms,
                             uint64_t logic_ns,uint64_t cpu_ns,unsigned chunks)
{
    struct savage2d *s=&test_engine;
    unsigned n=frame_words();
    bus.heavy=heavy; bus.heavy_ns=heavy ? heavy_ms*1000000u/heavy : 0; bus.prims=0;
    bus.raster_ns=(light_ms*1000000u-(uint64_t)n*bus.parse_ns)/(SURFACES-heavy);
    struct run r={0};
    uint64_t begin=bus.cpu_ns,wait0=s->fifo_wait_us,previous_swap=0;
    const unsigned per=n/chunks;
    for (unsigned f=0;f<frames && !r.error;f++) {
        bus.cpu_ns+=logic_ns;
        for (unsigned c=0;c<chunks && !r.error;c++) {
            bus.cpu_ns+=cpu_ns/chunks;
            unsigned from=c*per/SURFACE_WORDS*SURFACE_WORDS,to=c==chunks-1 ? n : (c+1)*per/SURFACE_WORDS*SURFACE_WORDS;
            uint64_t t=bus.cpu_ns,sleeps=bus.sleeps,stalled=bus.stalled,stall_ns=bus.stall_ns;
            const uint32_t *source=emit_mode ? emit_flush(frame+from,to-from) : frame+from;
            for (unsigned at=from;at<to && !r.error;) {
                unsigned done=0;
                /* Every second flush closes a control (fenced). */
                r.error=(c&1u) || c==chunks-1 ? savage2d_drm_queue(s,source+(at-from),to-at,&done,!f && !c && at==from) :
                    savage2d_drm_queue_more(s,source+(at-from),to-at,&done,!f && !c && at==from);
                if (!r.error && !done) r.error=-EIO;
                at+=done;
            }
            if (emit_mode) poison_free_chunks();
            r.submit_us+=(bus.cpu_ns-t)/1000u; r.submit_sleeps+=bus.sleeps-sleeps;
            r.submit_stalled+=bus.stalled-stalled; r.submit_stall_us+=(bus.stall_ns-stall_ns)/1000u;
        }
        uint64_t swap=s->drm_tail,sleeps=bus.sleeps;
        if (!r.error && previous_swap) r.error=savage2d_drm_wait(s,previous_swap);
        r.swap_sleeps+=bus.sleeps-sleeps;
        previous_swap=swap;
    }
    r.frame_us=(bus.cpu_ns-begin)/1000u/frames; r.submit_us/=frames;
    r.fifo_wait_us=(s->fifo_wait_us-wait0)/frames;
    r.deferred=s->defer.accepted_words; r.returns=s->defer_returns; r.drains=s->defer_drains;
    r.backpressure=s->defer_backpressure; r.high=s->defer.high_water;
    r.copied=s->defer.copied_words; r.lent=s->defer.lent_total;
    if (!r.error) r.error=savage2d_drm_finish(s);
    r.peak=bus.peak; r.overflow=bus.overflow; r.logged=bci_logged;
    return r;
}
static void report(const char *name,const struct run *r)
{
    printf("SAVAGE_DEFER_MODEL case=%s frame_us=%llu fps_x10=%llu submit_us=%llu submit_sleeps=%llu swap_sleeps=%llu fifo_wait_us=%llu deferred_words=%llu returns=%llu drains=%llu backpressure=%llu queue_high=%u fifo_peak=%u overflow=%u bci_words=%u\n",
        name,(unsigned long long)r->frame_us,(unsigned long long)(r->frame_us ? 10000000u/r->frame_us : 0),
        (unsigned long long)r->submit_us,(unsigned long long)r->submit_sleeps,(unsigned long long)r->swap_sleeps,
        (unsigned long long)r->fifo_wait_us,(unsigned long long)r->deferred,(unsigned long long)r->returns,
        (unsigned long long)r->drains,(unsigned long long)r->backpressure,r->high,r->peak,r->overflow,r->logged);
}
/* The shape of the trial machine's median second (boot 124, 1024x768x16,
 * 33 frames): about 20 ms of game CPU outside the PIO a frame, of which
 * 12 ms before the first flush, eleven controls, an engine that needs about
 * 16 ms for the frame, most of it in the first large operations. */
static void overlap(void)
{
    const unsigned frames=8,chunks=22;
#define RUN_OVERLAP() run_frames(frames,12,12,4,12000000u,8000000u,chunks)
    uint32_t *old_log=malloc(LOG_WORDS*sizeof(*old_log)); CHECK(old_log!=0);
    start(0);
    struct run old=RUN_OVERLAP();
    CHECK(!old.error && !test_engine.quarantined && test_engine.cpu_safe && !test_engine.event_pending);
    unsigned old_logged=bci_logged; memcpy(old_log,bci_log,old_logged*sizeof(*old_log));
    report("wait_in_caller",&old); stop();
    start(262144);
    struct run new=RUN_OVERLAP();
    CHECK(!new.error && !test_engine.quarantined && test_engine.cpu_safe && !test_engine.event_pending);
    CHECK(!drm_submitq_pending(&test_engine.defer) && test_engine.drm_done==test_engine.drm_tail && !test_engine.drm_count);
    report("deferred",&new);
    /* Before: the caller slept for FIFO credit inside its submissions. */
    CHECK(old.submit_sleeps>=frames && old.fifo_wait_us>=1000 && !old.deferred);
    /* After: not once; the words waited in the queue instead. */
    CHECK(!new.submit_sleeps && !new.fifo_wait_us && new.deferred>0 && new.returns>0 && new.drains>0);
    CHECK(!new.backpressure || new.swap_sleeps);   /* only the swap's own wait may hand over with a wait */
    /* Never beyond the engine's 32 + COB entries, in either path. */
    CHECK(!old.overflow && !new.overflow && new.peak<=BCI_FIFO_WORDS+COB_ENTRIES);
    /* The BCI stream is word for word the old one: order, fences, tags. */
    CHECK(new.logged==old_logged && !memcmp(bci_log,old_log,old_logged*sizeof(*old_log)));
    /* The waits overlap the game's work: the frame is shorter by about the
     * time the caller used to sleep. */
    CHECK(new.frame_us+old.submit_sleeps*1000u/frames*8u/10u<=old.frame_us);
    CHECK(new.submit_us*2<old.submit_us+2000);
    stop(); free(old_log);
    puts("fx-q3submit: the caller no longer sleeps for FIFO credit while a batch drains; same BCI words, order, fences and tags; frame shorter by the waits PASS");
}
/* A queue too small for the backlog: the old bounded waits return
 * (back-pressure), nothing overflows, nothing is lost or reordered. */
static void backpressure(void)
{
    const uint64_t gpu=44000000u;   /* the engine far slower than the CPU: 40 + 4 ms a frame */
#define RUN_GPU_BOUND() run_frames(8,40,40,4,1000000u,3000000u,22)
    uint32_t *old_log=malloc(LOG_WORDS*sizeof(*old_log)); CHECK(old_log!=0);
    start(0);
    struct run old=RUN_GPU_BOUND();
    CHECK(!old.error && !test_engine.quarantined);
    unsigned old_logged=bci_logged; memcpy(old_log,bci_log,old_logged*sizeof(*old_log));
    report("gpu_bound_wait_in_caller",&old); stop();
    start(4096);
    struct run small=RUN_GPU_BOUND();
    CHECK(!small.error && !test_engine.quarantined && test_engine.cpu_safe && !test_engine.event_pending);
    report("gpu_bound_queue_4096",&small);
    CHECK(small.backpressure>0 && small.submit_sleeps>0 && small.high<=4096 && test_engine.defer.refused==0);
    CHECK(!small.overflow && small.peak<=BCI_FIFO_WORDS+COB_ENTRIES);
    CHECK(small.logged==old_logged && !memcmp(bci_log,old_log,old_logged*sizeof(*old_log)));
    /* A GPU-bound frame is the engine's: neither path is faster than it. */
    CHECK(small.frame_us*10>=gpu/1000u*8 && old.frame_us*10>=gpu/1000u*8);
    stop();
    /* The full-size queue on the same load: bounded by the swap's wait for
     * the previous frame (one frame in flight), same stream. */
    start(262144);
    struct run big=RUN_GPU_BOUND();
    CHECK(!big.error && !test_engine.quarantined);
    report("gpu_bound_queue_262144",&big);
    CHECK(!big.overflow && big.high<=262144 && big.swap_sleeps>0);
    CHECK(big.logged==old_logged && !memcmp(bci_log,old_log,old_logged*sizeof(*old_log)));
    CHECK(big.frame_us*10>=gpu/1000u*8 && big.frame_us<=old.frame_us+old.frame_us/10);
    stop(); free(old_log);
    puts("fx-q3submit: a full queue waits as before (back-pressure), the BCI never overflows, the stream is unchanged; a GPU-bound frame stays the engine's PASS");
}
/* Tickets: a fence still in the queue is written and completed by the wait
 * that names it, the batches behind it stay behind it; polls alone hand the
 * rest over without a wait. */
static void tickets(void)
{
    start(262144);
    struct savage2d *s=&test_engine;
    unsigned n=frame_words(),done=0;
    bus.raster_ns=100000;   /* 48 ms a frame: the FIFO fills */
    /* Three fenced batches of one frame each: the first overruns the FIFO. */
    CHECK(!savage2d_drm_queue(s,frame,n,&done,true) && done==n);
    CHECK(drm_submitq_pending(&s->defer) && s->drm_tail==1 && !s->drm_count && !bus.sleeps);
    CHECK(!strcmp(s->stream.stage,"deferred") && s->drm_open && s->event_pending && !s->cpu_safe);
    CHECK(!savage2d_drm_queue(s,frame,n,&done,false) && done==n && s->drm_tail==2);
    CHECK(!savage2d_drm_queue_more(s,frame,SURFACE_WORDS*4u,&done,false) && done==SURFACE_WORDS*4u);
    CHECK(!savage2d_drm_queue(s,frame,n,&done,false) && done==n && s->drm_tail==3);
    CHECK(drm_submitq_fences(&s->defer)==3 && !bus.sleeps && !s->fifo_sleeps && !s->drm_count);
    const unsigned total=3u*n+SURFACE_WORDS*4u+2u /* setup mask */;
    CHECK(bus.words<total && bus.words+drm_submitq_words(&s->defer)==total);
    /* The first ticket: its fence is written, it completes, the rest waits. */
    CHECK(!savage2d_drm_wait(s,1));
    CHECK(s->drm_done>=1 && bus.sleeps>0 && drm_submitq_pending(&s->defer) && drm_submitq_fences(&s->defer)<=2);
    CHECK(bci_log[2+n]==(BCI_WAIT_2D|0x00010000u) && (bci_log[2+n+1]&0xffff0000u)==BCI_EVENT);
    /* A ticket never issued is refused as before. */
    CHECK(savage2d_drm_wait(s,4)==-EIO && !s->quarantined);
    /* The display worker: polls alone, the model's time passing. */
    uint64_t sleeps=bus.sleeps,waits=s->fifo_waits;
    for (unsigned i=0;i<400 && drm_submitq_pending(&s->defer);i++) {
        bus.cpu_ns+=1000000u;
        CHECK(!savage2d_drm_poll(s));
    }
    CHECK(!drm_submitq_pending(&s->defer) && bus.sleeps==sleeps && s->fifo_waits==waits && s->defer_drains>0);
    CHECK(bus.words==total+3u*2u && !bus.overflow);
    /* Fences in ticket order with consecutive tags. */
    const unsigned at[3]={2+n,2+n+2+n,2+n+2+n+SURFACE_WORDS*4u+2+n};
    for (unsigned i=0;i<3;i++)
        CHECK(bci_log[at[i]]==(BCI_WAIT_2D|0x00010000u) && bci_log[at[i]+1]==(BCI_EVENT|(uint16_t)(bci_log[at[0]+1]+i)));
    CHECK(!savage2d_drm_finish(s) && s->drm_done==3 && s->cpu_safe && !s->event_pending && !s->drm_open);
    /* The idle queue costs a submission nothing: it is written directly. */
    uint64_t returns=s->defer_returns;
    bus.raster_ns=0;
    CHECK(!savage2d_drm_queue(s,frame,SURFACE_WORDS*8u,&done,false) && done==SURFACE_WORDS*8u);
    CHECK(s->defer_returns==returns && !drm_submitq_pending(&s->defer) && s->drm_count==1 && !strcmp(s->stream.stage,"queued"));
    CHECK(!savage2d_drm_finish(s));
    stop();
    puts("fx-q3submit: a queued fence is written and completed by the wait that names it, later batches stay behind; polls alone hand the rest over; fences in ticket order PASS");
}
/* Without one frame in flight (present_overlap off) or without a runtime
 * sleep hook the path is the old one, queue_storage or not. */
static void switches(void)
{
    for (unsigned i=0;i<2;i++) {
        start(262144);
        struct savage2d *s=&test_engine;
        if (i) s->stream_sleep=0; else s->drm_overlap=false;
        unsigned n=frame_words(),done=0;
        bus.raster_ns=100000;
        unsigned at=0;
        while (at<n) { CHECK(!savage2d_drm_queue(s,frame+at,n-at,&done,!at) && done); at+=done; }
        CHECK(!s->defer.accepted_words && !drm_submitq_pending(&s->defer) && s->fifo_waits>0 && s->drm_count>=1);
        CHECK(strcmp(s->stream.stage,"deferred"));
        CHECK(!savage2d_drm_finish(s));
        stop();
    }
    puts("fx-q3submit: present_overlap off or no runtime sleep hook keeps the waiting submission PASS");
}
/* The engine stops consuming with words deferred: the hand-overs see no
 * room for the FIFO wait's bound and contain it like that wait. */
static void hang(void)
{
    start(262144);
    struct savage2d *s=&test_engine;
    unsigned n=frame_words(),done=0;
    bus.raster_ns=100000;
    CHECK(!savage2d_drm_queue(s,frame,n,&done,true) && done==n && drm_submitq_pending(&s->defer));
    bus.frozen=true;
    int e=0; unsigned polls=0;
    for (;polls<1000 && !e;polls++) { bus.cpu_ns+=1000000u; e=savage2d_drm_poll(s); }
    CHECK(e==-EIO && s->quarantined && s->render3d_hang && polls>=490 && polls<=520);
    CHECK(!drm_submitq_pending(&s->defer) && !strcmp(s->hang_shadow ? "shadow" : "mmio","shadow"));
    CHECK(savage2d_drm_wait(s,1)==-EIO && savage2d_drm_finish(s)==-EIO && !bus.overflow);
    CHECK(savage2d_drm_queue(s,frame,n,&done,false)==-EIO);
    bus.frozen=false;
    CHECK(!savage2d_drm_defer_attach(s,0,0,0,0));
    s->shadow_on=false; s->shadow=0; s->stream_sleep=0; s->stream_yield=0;
    free(queue_storage); queue_storage=0;
    puts("fx-q3submit: an engine that stops consuming is contained after the FIFO wait's bound (quarantine, queue dropped, tickets never complete) PASS");
}
/* fx-q3cpu3: the feed that does not wait takes its credit from the exact
 * count (owner.c fifo_space), so it never writes a word the queue has no
 * entry for, whatever the age of the status page's word.
 *
 * The chip of this case rewrites the page only at a threshold crossing and
 * only in a gap between BCI stores, and holds a store it has no entry for.
 * A feed that trusts the page writes on through the crossing, page after
 * page, until the queue is full and every further store costs the engine's
 * time for an entry: the code before fx-q3cpu3 fails the `stalled`
 * assertions here. */
static struct run run_chip(uint32_t queue_words,bool gpu_bound,unsigned *stalled,uint64_t *stall_us,
                           unsigned *status_reads,unsigned *peak)
{
    start(queue_words);
    struct savage2d *s=&test_engine;
    bus.threshold_page=true; bus.retry=true; bus.page_gap_ns=3000; bus.page_high=false;
    shadow_page[0]=0x00e00000u;
    struct run r=gpu_bound ? run_frames(8,40,40,4,1000000u,3000000u,22) : run_frames(8,12,12,4,12000000u,8000000u,22);
    CHECK(!r.error && !s->quarantined && s->cpu_safe && !s->event_pending && !drm_submitq_pending(&s->defer));
    *stalled=bus.stalled; *stall_us=bus.stall_ns/1000u; *status_reads=bus.status_reads; *peak=bus.peak;
    return r;
}
static void exact_credit(void)
{
    uint32_t *plain=malloc(LOG_WORDS*sizeof(*plain)); CHECK(plain!=0);
    start(262144);
    struct run reference=run_frames(8,12,12,4,12000000u,8000000u,22);
    CHECK(!reference.error);
    unsigned plain_logged=bci_logged; memcpy(plain,bci_log,plain_logged*sizeof(*plain));
    stop();
    for (unsigned gpu_bound=0;gpu_bound<2;gpu_bound++) {
        unsigned stalled=0,reads=0,peak=0; uint64_t stall_us=0;
        struct run r=run_chip(262144,gpu_bound,&stalled,&stall_us,&reads,&peak);
        struct savage2d *s=&test_engine;
        report(gpu_bound ? "chip_gpu_bound" : "chip_overlap",&r);
        printf("SAVAGE_EXACT_CREDIT case=%s submit_stalled=%llu submit_stall_us=%llu all_stalled=%u all_stall_us=%llu status_reads=%u exact_reads=%llu exact_blocked=%llu fifo_peak=%u hi=%u queue_words=%llu queue_us=%llu queue_slow=%u queue_stalled=%u wait_words=%llu wait_us=%llu wait_stalled=%u\n",
            gpu_bound ? "gpu_bound" : "overlap",(unsigned long long)r.submit_stalled,(unsigned long long)r.submit_stall_us,
            stalled,(unsigned long long)stall_us,reads,
            (unsigned long long)s->exact_reads,(unsigned long long)s->exact_blocked,peak,s->shadow_hi,
            (unsigned long long)s->store[SAVAGE_STORE_QUEUE].words,(unsigned long long)s->store[SAVAGE_STORE_QUEUE].us,
            s->store[SAVAGE_STORE_QUEUE].slow,s->store[SAVAGE_STORE_QUEUE].stalled,
            (unsigned long long)s->store[SAVAGE_STORE_QUEUE_WAIT].words,(unsigned long long)s->store[SAVAGE_STORE_QUEUE_WAIT].us,
            s->store[SAVAGE_STORE_QUEUE_WAIT].stalled);
        /* Not one store of a submission was held by the chip: the game's
         * call never pays the engine's time for an entry. (The hand-overs
         * that wait, the swap's and the finish's, keep the page rule and
         * are the engine's time by definition.) */
        CHECK(!r.submit_stalled && !r.submit_stall_us && !r.overflow);
        /* The same stream as with an exact page: order, fences, tags. */
        if (!gpu_bound) CHECK(r.logged==plain_logged && !memcmp(bci_log,plain,plain_logged*sizeof(*plain)));
        /* The words were deferred and handed over without a wait in the
         * submissions, as before. */
        CHECK(r.deferred>0 && r.returns>0 && !r.submit_sleeps);
        /* The store record: the hand-overs without a wait were timed and
         * cost the bus (110 ns a word in this model: slow by the record's
         * 100 ns rule, never stalled). */
        const struct savage_store_stats *q=&s->store[SAVAGE_STORE_QUEUE];
        CHECK(q->words>0 && !q->stalled && q->us*1000u<=q->words*(bus.write_ns+20u));
        /* The credit reads are bursts apart, not entries apart: a queue at
         * its bound is refused once per hand-over, never fed word by word. */
        CHECK(s->exact_reads>0 && s->exact_blocked>0 && s->exact_reads<=reads);
        CHECK((uint64_t)s->exact_reads*64u<=bus.words);
        stop();
    }
    /* A hand-over in front of a queue with less than a burst of room writes
     * nothing: no partial page at the engine's pace. */
    start(262144);
    struct savage2d *s=&test_engine;
    bus.threshold_page=true; bus.retry=true; bus.page_gap_ns=3000; shadow_page[0]=0x00e00000u;
    unsigned n=frame_words(),done=0;
    bus.raster_ns=100000;
    CHECK(!savage2d_drm_queue(s,frame,n,&done,true) && done==n && drm_submitq_pending(&s->defer));
    CHECK(bus.count<=s->shadow_hi && bus.count+DMA_PAGE_WORDS>s->shadow_hi && !bus.stalled);
    for (unsigned i=0;i<40;i++) {
        /* The engine frees a few entries between two hand-overs. */
        bus.cpu_ns+=300000u;
        uint64_t words=bus.words; unsigned waiting=drm_submitq_words(&s->defer);
        CHECK(!savage2d_drm_poll(s));
        uint64_t wrote=bus.words-words;
        CHECK(!wrote || wrote>=DMA_PAGE_WORDS || wrote>=waiting);
        CHECK(bus.count<=s->shadow_hi && !bus.stalled);
    }
    CHECK(!savage2d_drm_finish(s) && !bus.overflow);
    stop(); free(plain);
    puts("fx-q3cpu3: the feed that does not wait writes only what the exact count proves: no store held by the chip behind a stale status page, bursts admitted whole, same BCI stream PASS");
}
/* fx-q3net2: the deferred words without their second copy. The same
 * frames as overlap() (and the GPU-bound load of backpressure()) on the
 * verifier's emission path: before, the words the FIFO had no room for were
 * copied from the faked-DMA buffer into the ring; with lendable chunks they
 * are lent where the verifier wrote them. Same BCI stream as the caller
 * that waits, word for word, with every free chunk poisoned after every
 * flush (a lent chunk handed back to the emitter early, or a word fed from
 * a chunk the queue did not own, would change it). */
static void lent_case(const char *name,struct run (*load)(void),const uint32_t *reference,unsigned reference_logged,
                      struct run *copied,struct run *lent)
{
    emit_mode=true;
    queue_chunks=0; start(262144);
    *copied=load();
    CHECK(!copied->error && !test_engine.quarantined && test_engine.cpu_safe && !test_engine.event_pending);
    CHECK(copied->logged==reference_logged && !memcmp(bci_log,reference,reference_logged*sizeof(*reference)));
    CHECK(copied->deferred>0 && copied->copied==copied->deferred && !copied->lent);
    stop();
    queue_chunks=32; start(262144);
    *lent=load();
    struct drm_submitq *q=&test_engine.defer;
    CHECK(!lent->error && !test_engine.quarantined && test_engine.cpu_safe && !test_engine.event_pending);
    CHECK(lent->logged==reference_logged && !memcmp(bci_log,reference,reference_logged*sizeof(*reference)));
    CHECK(lent->deferred>0 && lent->lent>0 && lent->copied+lent->lent==lent->deferred);
    CHECK(!drm_submitq_pending(q) && __builtin_popcount(q->free_chunks)==31 && !(q->free_chunks&(1u<<q->emitter)));
    printf("SAVAGE_LENT case=%s deferred_words=%llu copied_before=%llu copied_after=%llu lent=%llu copied_bytes_per_frame_before=%llu after=%llu frame_us_before=%llu after=%llu submit_us_before=%llu after=%llu queue_high=%u\n",
        name,(unsigned long long)lent->deferred,(unsigned long long)copied->copied,(unsigned long long)lent->copied,
        (unsigned long long)lent->lent,(unsigned long long)(copied->copied*4u/8u),(unsigned long long)(lent->copied*4u/8u),
        (unsigned long long)copied->frame_us,(unsigned long long)lent->frame_us,
        (unsigned long long)copied->submit_us,(unsigned long long)lent->submit_us,lent->high);
    stop(); queue_chunks=0; emit_mode=false;
}
static struct run load_overlap(void) { return run_frames(8,12,12,4,12000000u,8000000u,22); }
static struct run load_gpu_bound(void) { return run_frames(8,40,40,4,1000000u,3000000u,22); }
static void lent_buffers(void)
{
    uint32_t *reference=malloc(LOG_WORDS*sizeof(*reference)); CHECK(reference!=0);
    struct run (*loads[2])(void)={load_overlap,load_gpu_bound};
    static const char *const names[2]={"overlap","gpu_bound"};
    for (unsigned i=0;i<2;i++) {
        start(0);
        struct run old=loads[i]();
        CHECK(!old.error);
        unsigned logged=bci_logged; memcpy(reference,bci_log,logged*sizeof(*reference));
        stop();
        struct run copied,lent;
        lent_case(names[i],loads[i],reference,logged,&copied,&lent);
        /* The overlap frames: every deferred word is lent, none copied. */
        if (!i) CHECK(!lent.copied);
        /* The deferral itself is unchanged: the same words wait and the
         * caller never sleeps for FIFO credit in either variant. */
        CHECK(lent.deferred==copied.deferred && lent.submit_sleeps==copied.submit_sleeps);
    }
    /* Host cost of the copy that is gone (this host, not a Pentium III):
     * the deferred words of one modelled overlap frame, copied 2000 times. */
    {
        queue_chunks=0; emit_mode=true; start(262144);
        struct run r=load_overlap(); CHECK(!r.error);
        stop(); emit_mode=false;
        const unsigned words=(unsigned)(r.copied/8u);
        uint32_t *a=malloc(words*4u),*b=malloc(words*4u); CHECK(a && b);
        for (unsigned i=0;i<words;i++) a[i]=i;
        struct timespec t0,t1; clock_gettime(CLOCK_MONOTONIC,&t0);
        for (unsigned k=0;k<2000;k++) { memcpy(b,a,words*4u); __asm__ volatile("" ::"r"(b):"memory"); a[k%words]^=b[(k*7)%words]; }
        clock_gettime(CLOCK_MONOTONIC,&t1);
        uint64_t ns=(uint64_t)(t1.tv_sec-t0.tv_sec)*1000000000u+(uint64_t)(t1.tv_nsec-t0.tv_nsec);
        printf("SAVAGE_LENT_COPY_COST words_per_frame=%u bytes_per_frame=%u host_ns_per_frame=%llu (removed)\n",
            words,words*4u,(unsigned long long)(ns/2000u));
        free(a); free(b);
    }
    /* A fault mid-feed with lent batches: the engine stops consuming, the
     * hand-overs contain it after the FIFO wait's bound, the queue is
     * dropped and every lent chunk is free again; the emitter's chunk is
     * valid and the next submission is refused (quarantine). */
    queue_chunks=32; start(262144);
    struct savage2d *s=&test_engine;
    unsigned n=frame_words(),done=0;
    bus.raster_ns=100000;
    unsigned lent_batches=0;
    const unsigned slice=32u*SURFACE_WORDS;
    for (unsigned at=0;at+slice<=n && lent_batches<6;at+=slice) {
        const uint32_t *b=emit_flush(frame+at,slice);
        int q=savage2d_drm_queue_more(s,b,slice,&done,!at);
        if (q || done!=slice) printf("fault-case queue_more=%d done=%u at=%u\n",q,done,at);
        CHECK(!q && done==slice);
        lent_batches=(unsigned)(31-__builtin_popcount(s->defer.free_chunks));
        poison_free_chunks();
    }
    CHECK(lent_batches>=2 && s->defer.lent_words>0 && drm_submitq_pending(&s->defer));
    bus.frozen=true;
    int e=0;
    for (unsigned polls=0;polls<1000 && !e;polls++) { bus.cpu_ns+=1000000u; e=savage2d_drm_poll(s); }
    CHECK(e==-EIO && s->quarantined && !drm_submitq_pending(&s->defer) && !s->defer.lent_words);
    CHECK(__builtin_popcount(s->defer.free_chunks)==31 && savage2d_drm_defer_buffer(s,queue_storage));
    CHECK(savage2d_drm_queue(s,frame,n,&done,false)==-EIO && !bus.overflow);
    bus.frozen=false;
    stop(); queue_chunks=0;
    /* Attach refuses chunks that leave the ring less than half. */
    start(0);
    uint32_t *small=malloc(8192*4u); CHECK(small!=0);
    CHECK(savage2d_drm_defer_attach(&test_engine,small,8192,4096,2)==-EINVAL);
    CHECK(savage2d_drm_defer_attach(&test_engine,small,8192,4096,33)==-EINVAL);
    CHECK(!savage2d_drm_defer_attach(&test_engine,small,8192,2048,2) && test_engine.defer.capacity==4096);
    CHECK(savage2d_drm_defer_buffer(&test_engine,small)==small+4096 && !savage2d_drm_defer_buffer(&test_engine,small+1));
    CHECK(!savage2d_drm_defer_attach(&test_engine,0,0,0,0));
    free(small);
    stop();
    free(reference);
    puts("fx-q3net2: deferred words are lent in the verifier's buffer instead of copied (0 bytes copied on the overlap frames), same BCI stream with free chunks poisoned, a fault drops the queue and frees every lent chunk PASS");
}
/* fx-q3dm17: how often the production transport reads the owner's clock
 * (io.now_us, owner.c hw_now on the hardware: three 64-bit divisions each
 * before fx-q3dm17, none after) for a Quake III frame, with the 3D owner's
 * configuration (32 lent chunks, 262144-word queue, emitter buffers). The
 * calls of savage3d.c/savage3d_owner.c around each job (mesa_clock twice,
 * mesa_queued_us) and around each control come on top. */
static void clock_count(void)
{
    struct run (*loads[2])(void)={load_overlap,load_gpu_bound};
    static const char *const names[2]={"overlap","gpu_bound"};
    for (unsigned i=0;i<2;i++) {
        queue_chunks=32; emit_mode=true; start(262144);
        const uint64_t before=clock_reads;
        struct run r=loads[i](); CHECK(!r.error);
        const uint64_t reads=(clock_reads-before)/8u;
        const unsigned words=frame_words();
        CHECK(reads>0);
        printf("SAVAGE_CLOCK_READS case=%s words_per_frame=%u flushes_per_frame=22 now_us_per_frame=%llu per_1000_words_x10=%llu per_flush_x10=%llu udiv_helper_calls_per_frame_before=%llu after=0\n",
            names[i],words,(unsigned long long)reads,(unsigned long long)(reads*10000u/words),
            (unsigned long long)(reads*10u/22u),(unsigned long long)(reads*3u));
        stop(); queue_chunks=0; emit_mode=false;
    }
}
int main(void)
{
    bci_log=malloc(LOG_WORDS*sizeof(*bci_log)); CHECK(bci_log!=0);
    clock_count();
    lent_buffers();
    overlap();
    exact_credit();
    backpressure();
    tickets();
    switches();
    hang();
    free(bci_log);
    return failures ? 1 : 0;
}
