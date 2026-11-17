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
} bus;
static void retire(void)
{
    while (bus.count && bus.finish[bus.head]<=bus.cpu_ns) { bus.head=(bus.head+1)%RING; bus.count--; }
    while (bus.tag_count && bus.tags[bus.tag_head].at<=bus.cpu_ns) {
        bus.event=bus.tags[bus.tag_head].tag; bus.tag_head=(bus.tag_head+1)%256u; bus.tag_count--;
    }
}
static void bus_write(void *ctx,uint32_t offset,uint32_t value)
{
    if (offset<SAVAGE_BCI || offset>=SAVAGE_BCI+120*1024) { model_write(ctx,offset,value); return; }
    bus.cpu_ns+=bus.write_ns; retire(); bus.words++;
    /* The BCI never accepts more than the on-chip queue plus the COB. */
    if (bus.count>=bus.capacity) bus.overflow++;
    uint64_t cost=bus.parse_ns;
    if (!bus.left) {
        unsigned size=mesa_packet_words(value);
        CHECK(size!=0);
        bus.left=size ? size : 1; bus.vertex=(value&0xf8000000u)==0x80000000u;
    }
    if (!--bus.left && bus.vertex) cost+=bus.raster_ns;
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
static uint64_t bus_now(void *ctx) { (void)ctx; return bus.cpu_ns/1000u; }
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
int main(void)
{
    cob_plan();
    cob_admission();
    cob_full();
    cost_model();
    gpu_estimate();
    return failures ? 1 : 0;
}
