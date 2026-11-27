/* SPDX-License-Identifier: MIT
 * fx-q3cpu round 5 (lead decision 2026-11-21 23:40 item 5): the DRI shadow
 * status page on the production owner (owner.c) and the imported DDX.
 *
 * Upstream: xf86-video-savage 2.3.9 savage_dri.c 649-686 (ShadowStatus for
 * DRI, one 4096-byte DRM_CONSISTENT page), savage_accel.c 156-195
 * (SavageInitialize2DEngine: MM48C10 thresholds, MM48C0C = page | 1,
 * MM48C18 |= 0x0E with the COB), savage_driver.c 1937-1939 (bciThresholdHi
 * = COB/4 + 32 - 2560, Lo = Hi - 2560); Linux v6.1.100 savage_bci.c 53-79
 * (savage_bci_wait_fifo_shadow), 134-155 (savage_bci_wait_event_shadow).
 *
 * The chip model below writes the page the way the drivers expect it to:
 * status word 1 (the event tag) when a tag retires, status word 0 when the
 * queue crosses MM48C10's high threshold upward or its low threshold
 * downward, each after an optional bus latency; a "broken" chip never
 * writes. The update rule is the model's reading of the upstream code (the
 * Savage databook is not public); the CiukiOS qualification exists because
 * the real rule cannot be checked on the host. Model costs as
 * savage_cob_test.c: 0.45 us per UC BCI write, 1 us per MMIO status read
 * (docs/validation/fx-savagecob.md section 4); a page read costs nothing
 * in the model (RAM). */
#include "savage2d_fixture.inc"

#define RING (1u<<16)
#define COB_ENTRIES (SAVAGE_COB_BYTES/4u)
#define SHADOW_PHYS 0x00123000u
static uint32_t shadow_page[1024] __attribute__((aligned(4096)));
static struct shadow_chip {
    bool broken;
    uint64_t latency_ns;
    bool above;                   /* the last word-0 write was a high crossing */
    struct { bool pending; uint32_t value; uint64_t due; } word[2];
    unsigned writes0, writes1;
} chip;
static struct bus {
    uint64_t cpu_ns, gpu_free_ns, write_ns, read_ns, parse_ns, raster_ns;
    uint64_t finish[RING];
    unsigned head, count, capacity, peak, overflow, left;
    bool vertex;
    struct { uint64_t at; uint16_t tag; } tags[256];
    unsigned tag_head, tag_count;
    uint16_t event;
    uint64_t words, reads, status_reads_in_queue;
    bool in_queue;
} bus;
static bool shadow_enabled(void)
{
    uint32_t r=m.reg[0x48c0c/4];
    return !chip.broken && (r&1u) && (r&~1u)==SHADOW_PHYS && (m.reg[BCI_CONTROL/4]&2u);
}
/* MM48C10 on the Savage4 family (savage_accel.c 166-170):
 * ((lo & 0x1fffe0) << 11) | ((hi & 0x1fffe0) >> 5). */
static unsigned threshold_hi(void) { return (m.reg[0x48c10/4]&0xffffu) << (test_engine.chip==SAVAGE_3D || test_engine.chip==SAVAGE_MX ? 0 : 5); }
static unsigned threshold_lo(void) { return (m.reg[0x48c10/4]>>16) << (test_engine.chip==SAVAGE_3D || test_engine.chip==SAVAGE_MX ? 0 : 5); }
static void shadow_schedule(unsigned w,uint32_t value)
{
    chip.word[w].pending=true; chip.word[w].value=value; chip.word[w].due=bus.cpu_ns+chip.latency_ns;
}
static void shadow_tick(void)
{
    if (!shadow_enabled()) return;
    unsigned hi=threshold_hi(),lo=threshold_lo();
    if (!chip.above && bus.count>=hi) { chip.above=true; shadow_schedule(0,bus.count); }
    else if (chip.above && bus.count<lo) { chip.above=false; shadow_schedule(0,bus.count ? bus.count : 0x00e00000u); }
    for (unsigned w=0;w<2;w++) if (chip.word[w].pending && chip.word[w].due<=bus.cpu_ns) {
        shadow_page[w]=chip.word[w].value; chip.word[w].pending=false;
        if (w) chip.writes1++; else chip.writes0++;
    }
}
static void retire(void)
{
    while (bus.count && bus.finish[bus.head]<=bus.cpu_ns) { bus.head=(bus.head+1)%RING; bus.count--; }
    while (bus.tag_count && bus.tags[bus.tag_head].at<=bus.cpu_ns) {
        bus.event=bus.tags[bus.tag_head].tag; bus.tag_head=(bus.tag_head+1)%256u; bus.tag_count--;
        if (shadow_enabled()) shadow_schedule(1,bus.event);
    }
    shadow_tick();
}
static void bus_write(void *ctx,uint32_t offset,uint32_t value)
{
    if (offset<SAVAGE_BCI || offset>=SAVAGE_BCI+120*1024) { model_write(ctx,offset,value); return; }
    bus.cpu_ns+=bus.write_ns; retire(); bus.words++;
    if (bus.count>=bus.capacity) bus.overflow++;
    uint64_t cost=bus.parse_ns;
    if (!bus.left) {
        unsigned size=mesa_packet_words(value);
        CHECK(size!=0);
        bus.left=size ? size : 1; bus.vertex=(value&0xf8000000u)==0x80000000u;
    }
    if (!--bus.left && bus.vertex) cost+=bus.raster_ns;
    uint64_t start=bus.gpu_free_ns>bus.cpu_ns ? bus.gpu_free_ns : bus.cpu_ns;
    bus.gpu_free_ns=start+cost;
    CHECK(bus.count<RING);
    bus.finish[(bus.head+bus.count++)%RING]=bus.gpu_free_ns;
    if (bus.count>bus.peak) bus.peak=bus.count;
    if ((value&0xffff0000u)==0x98000000u) {
        CHECK(bus.tag_count<256);
        bus.tags[(bus.tag_head+bus.tag_count++)%256u].at=bus.gpu_free_ns;
        bus.tags[(bus.tag_head+bus.tag_count-1)%256u].tag=(uint16_t)value;
    }
    shadow_tick();
}
static uint32_t bus_read(void *ctx,uint32_t offset)
{
    if (offset!=test_engine.status_reg && offset!=(test_engine.chip==SAVAGE_3D || test_engine.chip==SAVAGE_MX ? 0x48c04u : SAVAGE_EVENT_STATUS)) return model_read(ctx,offset);
    bus.cpu_ns+=bus.read_ns; bus.reads++; if (bus.in_queue) bus.status_reads_in_queue++;
    retire();
    if (offset!=test_engine.status_reg) return bus.event;
    return bus.count ? bus.count : test_engine.chip==SAVAGE_3D || test_engine.chip==SAVAGE_MX ? 0x00080000u : 0x00e00000u;
}
static uint64_t bus_now(void *ctx) { (void)ctx; retire(); return bus.cpu_ns/1000u; }
static int bus_delay(void *ctx,uint32_t us) { (void)ctx; bus.cpu_ns+=(uint64_t)us*1000u; retire(); return 0; }
static void bus_drain(void *ctx) { (void)ctx; }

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
static void bind_bus(struct savage2d *s)
{
    memset(&bus,0,sizeof(bus)); bus.capacity=BCI_FIFO_WORDS+COB_ENTRIES; bus.event=(uint16_t)m.reg[SAVAGE_EVENT_STATUS/4];
    s->io.write32=bus_write; s->io.read32=bus_read; s->io.now_us=bus_now; s->io.delay_us=bus_delay; s->io.drain=bus_drain;
    bus.write_ns=450; bus.read_ns=1000; bus.parse_ns=50;
}
static uint32_t startup_read(void *ctx,uint32_t offset)
{
    if (offset==SAVAGE_EARLY_STATUS) return 0x00080000u;
    if (offset==0x48c04u) return model_read(ctx,SAVAGE_EVENT_STATUS);
    return model_read(ctx,offset);
}
static void start_status_chip(enum savage_chip family)
{
    prepare(32); m.exact_clock=true;
    CHECK(!test_engine.ops.stop(&test_engine));
    memset(&test_engine,0,sizeof(test_engine));
    struct savage_io io=model_io(); io.read32=startup_read;
    CHECK(!savage2d_start_chip(&test_engine,&io,&device,family,m.cursor_page,0x100000,0x7e0000));
    test_engine.render3d_qualified=true;
    memset(&chip,0,sizeof(chip)); memset(shadow_page,0xee,sizeof(shadow_page));
    bind_bus(&test_engine);
}
static void start_super(void) { start_status_chip(SAVAGE_SUPER); }
/* A GPU-bound stream: three Quake III-sized frames with a GPU slower than
 * the PIO, so the COB fills and the FIFO credit waits run. */
struct stream { int error; unsigned total; uint64_t reads_in_queue, fifo_waits, shadow_reads, shadow_waits; };
static struct stream gpu_bound_stream(struct savage2d *s)
{
    struct stream r={0};
    unsigned n=frame_words();
    bus.raster_ns=200000;
    uint64_t waits0=s->fifo_waits,sreads0=s->shadow_reads,swaits0=s->shadow_waits;
    for (unsigned rep=0;rep<3 && !r.error;rep++)
        for (unsigned at=0;at<n && !r.error;) {
            unsigned done=0;
            bus.in_queue=true;
            r.error=savage2d_drm_queue(s,frame+at,n-at,&done,!rep && !at);
            bus.in_queue=false;
            if (!r.error && !done) r.error=-EIO;
            at+=done; r.total+=done;
        }
    if (!r.error) r.error=savage2d_drm_finish(s);
    r.reads_in_queue=bus.status_reads_in_queue; r.fifo_waits=s->fifo_waits-waits0;
    r.shadow_reads=s->shadow_reads-sreads0; r.shadow_waits=s->shadow_waits-swaits0;
    return r;
}
/* Upstream programs the page through SavageInitialize2DEngine; the owner
 * qualifies it and the DRM waits read it. The same stream with the
 * registers (the transport before this change) reads MM48C60 inside every
 * credit wait. */
static void shadow_on_stream(void)
{
    start_super();
    struct savage2d *s=&test_engine;
    unsigned n=frame_words();
    /* Before: the MMIO transport (no page). */
    struct stream mmio=gpu_bound_stream(s);
    CHECK(!mmio.error && mmio.total==3*n && !bus.overflow && mmio.fifo_waits>0 && mmio.reads_in_queue>0 && !mmio.shadow_reads);
    finish();
    start_super(); s=&test_engine;
    chip.latency_ns=2000;
    unsigned before=log_matches("[accel] savage shadow on ");
    CHECK(!savage2d_shadow_enable(s,shadow_page,SHADOW_PHYS));
    CHECK(s->shadow_on && s->shadow_requested && !strcmp(s->shadow_reason,"on") && s->shadow_qualified==1);
    CHECK(m.reg[0x48c0c/4]==(SHADOW_PHYS|1u) && (m.reg[BCI_CONTROL/4]&0x0eu)==0x0eu);
    CHECK(threshold_hi()==COB_ENTRIES+32u-2560u && threshold_lo()==threshold_hi()-2560u);
    CHECK(s->shadow_hi==threshold_hi() && s->shadow_lo==threshold_lo() && chip.writes1==1);
    CHECK(log_matches("[accel] savage shadow on ")==before+1);
    bus.status_reads_in_queue=0;
    struct stream page=gpu_bound_stream(s);
    CHECK(!page.error && page.total==3*n && !s->quarantined);
    /* Upstream's rule never overflows the BCI even with a bus latency on
     * the page writes, and no credit wait reads the chip. */
    CHECK(!bus.overflow && bus.peak<=BCI_FIFO_WORDS+COB_ENTRIES);
    CHECK(page.fifo_waits>0 && page.shadow_waits>0 && page.shadow_reads>0);
    /* One register read remains in the queue calls: the event-tag rebase
     * of the first batch after an idle proof (savage2d_drm_queue with
     * cpu_safe), not a wait. */
    CHECK(page.reads_in_queue<=1);
    CHECK(chip.writes0>=2);
    printf("SAVAGE_SHADOW_MODEL stream=3x%u words mmio_reads_in_queue=%llu shadow_reads=%llu shadow_waits=%llu fifo_waits=%llu (registers: reads_in_queue=%llu fifo_waits=%llu) peak=%u\n",
        n,(unsigned long long)page.reads_in_queue,(unsigned long long)page.shadow_reads,
        (unsigned long long)page.shadow_waits,(unsigned long long)page.fifo_waits,
        (unsigned long long)mmio.reads_in_queue,(unsigned long long)mmio.fifo_waits,bus.peak);
    finish();
    puts("Savage shadow status: SavageInitialize2DEngine programs MM48C0C/MM48C18, the page qualifies, credit and event waits read RAM, upstream's threshold rule never overflows the BCI PASS");
}
/* Ring completions are observed through the page's event word: a poll
 * reads no register. */
static void shadow_event_poll(void)
{
    start_super();
    struct savage2d *s=&test_engine;
    CHECK(!savage2d_shadow_enable(s,shadow_page,SHADOW_PHYS) && s->shadow_on);
    bus.raster_ns=1000;
    unsigned done=0;
    CHECK(!savage2d_drm_queue(s,frame,SURFACE_WORDS,&done,true) && done==SURFACE_WORDS);
    uint64_t reads=bus.reads,sreads=s->shadow_reads;
    bus.cpu_ns+=10000000u; retire(); /* the batch completes, the chip writes the page */
    CHECK(!savage2d_drm_poll(s) && s->drm_done==s->drm_tail && !s->drm_count);
    CHECK(bus.reads==reads && s->shadow_reads==sreads+1);
    CHECK(!savage2d_drm_finish(s) && s->cpu_safe);
    finish();
    puts("Savage shadow status: ring completion from the page's event word, no register read PASS");
}
/* A chip (or bridge) that never delivers the page: the qualification
 * refuses it, upstream's off program runs (ShadowStatus reset,
 * SavageInitialize2DEngine again), and the registers carry the waits. */
static void shadow_refused(void)
{
    start_super();
    struct savage2d *s=&test_engine;
    chip.broken=true;
    unsigned before=log_matches("[accel] savage shadow refused reason=no_update ");
    CHECK(!savage2d_shadow_enable(s,shadow_page,SHADOW_PHYS));
    CHECK(!s->shadow_on && !s->shadow_requested && s->shadow_refused==1 && !strcmp(s->shadow_reason,"no_update"));
    CHECK(!(m.reg[0x48c0c/4]&1u) && !(m.reg[BCI_CONTROL/4]&2u) && (m.reg[BCI_CONTROL/4]&0x0cu)==0x0cu);
    CHECK(log_matches("[accel] savage shadow refused reason=no_update ")==before+1);
    CHECK(s->active && !s->quarantined && s->cpu_safe);
    /* No second attempt this boot. */
    uint32_t control=m.reg[BCI_CONTROL/4];
    CHECK(!savage2d_shadow_enable(s,shadow_page,SHADOW_PHYS) && !s->shadow_on && m.reg[BCI_CONTROL/4]==control);
    unsigned n=frame_words();
    bus.status_reads_in_queue=0;
    struct stream r=gpu_bound_stream(s);
    CHECK(!r.error && r.total==3*n && !bus.overflow && r.reads_in_queue>0 && !r.shadow_reads);
    finish();
    puts("Savage shadow status: a page that never updates is refused, upstream's off program runs and the register waits carry on PASS");
}
/* A page that never shows the tag within the qualification bound, or
 * shows it later than SHADOW_LATENCY_US, is refused; one within the lag
 * bound qualifies, and upstream's per-page rule never overflows the BCI
 * with that lag on every word-0 update. */
static void shadow_latency(void)
{
    start_super();
    chip.latency_ns=(uint64_t)(SHADOW_QUALIFY_US+5000u)*1000u;
    CHECK(!savage2d_shadow_enable(&test_engine,shadow_page,SHADOW_PHYS) && !test_engine.shadow_on);
    CHECK(!strcmp(test_engine.shadow_reason,"no_update"));
    finish();
    start_super();
    chip.latency_ns=(uint64_t)(SHADOW_LATENCY_US*5u)*1000u;
    CHECK(!savage2d_shadow_enable(&test_engine,shadow_page,SHADOW_PHYS) && !test_engine.shadow_on);
    CHECK(!strcmp(test_engine.shadow_reason,"slow_update") && !(m.reg[0x48c0c/4]&1u));
    finish();
    start_super();
    chip.latency_ns=(uint64_t)(SHADOW_LATENCY_US-10u)*1000u;
    CHECK(!savage2d_shadow_enable(&test_engine,shadow_page,SHADOW_PHYS) && test_engine.shadow_on);
    unsigned n=frame_words();
    struct stream r=gpu_bound_stream(&test_engine);
    CHECK(!r.error && r.total==3*n && !bus.overflow && r.reads_in_queue<=1);
    /* The rule's own tolerance: an update lag of 0.8 ms (beyond the bound,
     * never admitted by the qualification) still does not overrun. */
    chip.latency_ns=800000u; bus.status_reads_in_queue=0;
    r=gpu_bound_stream(&test_engine);
    CHECK(!r.error && r.total==3*n && !bus.overflow);
    finish();
    puts("Savage shadow status: no update or a slow update is refused, a lag within the bound qualifies; the per-page rule tolerates 0.8 ms without overrun PASS");
}
/* Lifecycle: a CR66 reset leaves the page unproven; a restart (DDX attach)
 * programs it again and re-qualifies; a restart on a chip that stopped
 * delivering it turns it off. Refusals before any program: engine busy. */
static void shadow_lifecycle(void)
{
    start_super();
    struct savage2d *s=&test_engine;
    CHECK(savage2d_shadow_enable(s,shadow_page,SHADOW_PHYS+4)==-EINVAL);
    s->cpu_safe=false;
    CHECK(savage2d_shadow_enable(s,shadow_page,SHADOW_PHYS)==-EBUSY && !s->shadow_requested);
    s->cpu_safe=true;
    CHECK(!savage2d_shadow_enable(s,shadow_page,SHADOW_PHYS) && s->shadow_on);
    CHECK(!reset_engine(s) && !s->shadow_on && s->shadow_requested);
    /* Restart with the page requested: the DDX attach programs it again
     * and start_engine re-qualifies it before any DRM wait reads it. */
    struct savage_io io=model_io();
    io.write32=bus_write; io.read32=bus_read; io.now_us=bus_now; io.delay_us=bus_delay; io.drain=bus_drain;
    CHECK(!s->ops.stop(s));
    m.reg[0x48c0c/4]=0; shadow_page[1]=0xeeeeu;
    uint64_t qualified=s->shadow_qualified;
    CHECK(!savage2d_start_chip(s,&io,&device,SAVAGE_SUPER,m.cursor_page,0x100000,0x7e0000));
    CHECK(m.reg[0x48c0c/4]==(SHADOW_PHYS|1u) && s->shadow_on && s->shadow_qualified==qualified+1);
    /* A restart on a chip that no longer delivers the page turns it off. */
    chip.broken=true;
    CHECK(!s->ops.stop(s));
    CHECK(!savage2d_start_chip(s,&io,&device,SAVAGE_SUPER,m.cursor_page,0x100000,0x7e0000));
    CHECK(!s->shadow_on && !s->shadow_requested && s->shadow_refused==1 && !(m.reg[0x48c0c/4]&1u));
    CHECK(s->active && !s->quarantined);
    finish();
    puts("Savage shadow status: CR66 reset drops the page until a restart re-qualifies it, a restart without updates turns it off; misaligned or busy enables refused PASS");
}
/* fx-q3cpu round 6: the 3D owner's off request (a durable shadow attempt
 * an earlier client left, or one that cannot be written while the page is
 * on): upstream's off program after queued 2D work drained; refused while
 * 3D work is queued; nothing to do when no page is programmed; no second
 * enable this boot; the register waits carry on. */
static void shadow_disable(void)
{
    start_super();
    struct savage2d *s=&test_engine;
    CHECK(!savage2d_shadow_disable(s,"previous_attempt") && !s->shadow_refused);   /* nothing programmed */
    CHECK(savage2d_shadow_disable(s,NULL)==-EINVAL);
    CHECK(!savage2d_shadow_enable(s,shadow_page,SHADOW_PHYS) && s->shadow_on);
    bus.raster_ns=1000;
    unsigned done=0;
    CHECK(!savage2d_drm_queue(s,frame,SURFACE_WORDS,&done,true) && done==SURFACE_WORDS && s->drm_count);
    CHECK(savage2d_shadow_disable(s,"previous_attempt")==-EBUSY && s->shadow_on && (m.reg[0x48c0c/4]&1u));
    bus.cpu_ns+=10000000u; retire();
    CHECK(!savage2d_drm_finish(s) && !s->drm_count);
    s->cpu_safe=false;   /* queued 2D work: drained by the request itself */
    unsigned before=log_matches("[accel] savage shadow off reason=previous_attempt ");
    CHECK(!savage2d_shadow_disable(s,"previous_attempt"));
    CHECK(!s->shadow_on && !s->shadow_requested && s->shadow_refused==1 && !strcmp(s->shadow_reason,"previous_attempt"));
    CHECK(!(m.reg[0x48c0c/4]&1u) && !(m.reg[BCI_CONTROL/4]&2u) && (m.reg[BCI_CONTROL/4]&0x0cu)==0x0cu);
    CHECK(log_matches("[accel] savage shadow off reason=previous_attempt ")==before+1 && s->cpu_safe && s->active);
    uint32_t control=m.reg[BCI_CONTROL/4];
    CHECK(!savage2d_shadow_enable(s,shadow_page,SHADOW_PHYS) && !s->shadow_on && m.reg[BCI_CONTROL/4]==control);
    unsigned n=frame_words();
    bus.status_reads_in_queue=0;
    struct stream r=gpu_bound_stream(s);
    CHECK(!r.error && r.total==3*n && !bus.overflow && r.reads_in_queue>0 && !r.shadow_reads);
    finish();
    puts("Savage shadow status: the 3D owner's off request runs upstream's off program after the queued work drained, refused while 3D work is queued, no second enable, register waits carry on PASS");
}
/* The model's [3d] feed figures for a CPU-bound Quake III second (the
 * round-1 trial: 29 frames, side=cpu, GPU busy 51 %): 26 controls a frame
 * of 25 surfaces (3150 words, round 4's 3096-word average), 1 ms of game
 * and Mesa CPU between controls, the GPU faster than the PIO. Each frame
 * ends as the presentation does: with present_overlap=0 (the default) the
 * ring is drained and the engine proven idle (savage2d_drm_finish); with
 * present_overlap=1 (fx-agpport Part B) one ring poll. Registers before,
 * the page after: status/event register reads and page reads. */
struct second { uint64_t mmio_reads, shadow_reads; int error; };
static struct second cpu_bound_second(struct savage2d *s,bool overlap)
{
    struct second r={0};
    s->drm_overlap=overlap;
    bus.raster_ns=20000;
    uint64_t reads0=bus.reads,sreads0=s->shadow_reads;
    const unsigned words=25u*SURFACE_WORDS;
    for (unsigned f=0;f<29 && !r.error;f++) {
        for (unsigned c=0;c<26 && !r.error;c++) {
            bus.cpu_ns+=1000000u;
            for (unsigned at=0;at<words && !r.error;) {
                unsigned done=0;
                r.error=savage2d_drm_queue(s,frame+at,words-at,&done,!f && !c && !at);
                if (!r.error && !done) r.error=-EIO;
                at+=done;
            }
        }
        if (!r.error) r.error=overlap ? savage2d_drm_poll(s) : savage2d_drm_finish(s);
    }
    if (!r.error) r.error=savage2d_drm_finish(s);
    r.mmio_reads=bus.reads-reads0; r.shadow_reads=s->shadow_reads-sreads0;
    return r;
}
static void feed_model(void)
{
    frame_words();
    for (unsigned overlap=0;overlap<2;overlap++) {
        start_super();
        struct second before=cpu_bound_second(&test_engine,overlap);
        CHECK(!before.error && !bus.overflow && !before.shadow_reads);
        finish();
        start_super();
        CHECK(!savage2d_shadow_enable(&test_engine,shadow_page,SHADOW_PHYS) && test_engine.shadow_on);
        struct second after=cpu_bound_second(&test_engine,overlap);
        CHECK(!after.error && !bus.overflow && after.shadow_reads>0 && after.mmio_reads<before.mmio_reads);
        printf("SAVAGE_SHADOW_FEED present_overlap=%u second=29x26 controls registers: mmio_reads=%llu (%llu.%llu/frame) page: mmio_reads=%llu (%llu.%llu/frame) shadow_reads=%llu (%llu.%llu/frame)\n",
            overlap,(unsigned long long)before.mmio_reads,(unsigned long long)(before.mmio_reads/29u),(unsigned long long)(before.mmio_reads*10u/29u%10u),
            (unsigned long long)after.mmio_reads,(unsigned long long)(after.mmio_reads/29u),(unsigned long long)(after.mmio_reads*10u/29u%10u),
            (unsigned long long)after.shadow_reads,(unsigned long long)(after.shadow_reads/29u),(unsigned long long)(after.shadow_reads*10u/29u%10u));
        finish();
    }
    puts("Savage shadow status: CPU-bound Quake III second on the model (present_overlap 0 and 1), the DRM waits' register reads become page reads PASS");
}
/* fx-q3cpu round 7 (lead decision 2026-11-22 04:38 item 1): display3d.cfg
 * shadow=1 is X's Option "ShadowStatus" "on" in full. Without the DRI page,
 * SavageInitShadowStatus (xf86-video-savage 2.3.9 savage_driver.c
 * 3192-3219) points the status area at the last 32 bytes of the 4 KiB
 * cursor area (FbRegion.base + CursorKByte*1024 + 4096 - 32), the chip
 * writes it in its own memory, and the DDX's 2D waits become
 * ShadowWaitQueue/ShadowWait (455-475, 429-452). The fixture's chip model
 * (savage2d_test.c model_write: 2D packets, WAIT_2D then the event tag)
 * gets a status writer: event word 1 of the area (or of the DRI page) when
 * a tag is published while MM48C0C enables it. Word 0 stays below the
 * thresholds (the model's queue never fills). */
#define AREA_CURSOR 0x100000u
#define AREA_PHYS (0xe0000000u+AREA_CURSOR+SAVAGE_SHADOW_AREA_OFFSET)
/* The cursor page the owner maps and the area's bus address: the
 * fixture's m.cursor_page at AREA_CURSOR, or the boot path's mapping. */
static uint8_t *area_page;
static uint32_t area_phys_model=AREA_PHYS;
static volatile uint32_t *area_status(void)
{ return (volatile uint32_t *)((area_page ? area_page : m.cursor_page)+SAVAGE_SHADOW_AREA_OFFSET); }
static struct { bool broken; unsigned writes, page_writes, programs, exclusive; } area_chip;
/* display3d.cfg shadow= as system_settings.c reads it (system_settings.h
 * declares it weak; auto unless a case sets it). */
static unsigned shadow_switch=SYSTEM_SHADOW_AUTO;
unsigned system_shadow_setting(void) { return shadow_switch; }
static void area_write(void *ctx,uint32_t offset,uint32_t value)
{
    unsigned events=m.events;
    /* The fixture's parser knows WAIT 2D only; the owner's probe waits for
     * both engines (BCI_WAIT_2D|3D), the same on a model with no 3D engine. */
    if (offset>=SAVAGE_BCI && offset<SAVAGE_BCI+120*1024 && !m.words && !m.image_active && !m.mono_active &&
        (value&0xfffcffffu)==0xc0000000u) value=0xc0020000u;
    /* fx-q3cpu round 8: the area's MM48C0C program, and whether it ran with
     * fbdev's drawing claim held (fbdev_accel_exclusive). */
    if (offset==0x48c0cu && (value&~1u)==area_phys_model && (value&1u)) {
        area_chip.programs++;
        if (__atomic_load_n(&drawing,__ATOMIC_RELAXED)==PRESENT_BUSY) area_chip.exclusive++;
    }
    model_write(ctx,offset,value);
    uint32_t r=m.reg[0x48c0c/4];
    if (m.events==events || area_chip.broken || !(r&1u) || !(m.reg[BCI_CONTROL/4]&2u)) return;
    uint32_t tag=m.reg[SAVAGE_EVENT_STATUS/4]&0xffffu;
    if ((r&~1u)==area_phys_model) { area_status()[1]=tag; area_chip.writes++; }
    else if ((r&~1u)==SHADOW_PHYS) { shadow_page[1]=tag; area_chip.page_writes++; }
}
static void start_area(bool shadow_on)
{
    prepare(32); m.exact_clock=true;
    CHECK(!test_engine.ops.stop(&test_engine));
    memset(&test_engine,0,sizeof(test_engine));
    memset(&area_chip,0,sizeof(area_chip));
    memset(m.cursor_page,0xee,sizeof(m.cursor_page)); memset(shadow_page,0xee,sizeof(shadow_page));
    /* init_with_io's switch: shadow=1 and an eligible engine. */
    test_engine.area_config=shadow_on && !savage2d_area_eligible(&test_engine,SAVAGE_SUPER,0x7e0000,m.cursor_page,AREA_CURSOR);
    struct savage_io io=model_io(); io.write32=area_write;
    int e=savage2d_start_chip(&test_engine,&io,&device,SAVAGE_SUPER,m.cursor_page,AREA_CURSOR,0x7e0000);
    if (e) fprintf(stderr,"start_area error=%d reason=%s area_reason=%s active=%u ddx=%p\n",e,test_engine.reason ? test_engine.reason : "-",test_engine.area_reason ? test_engine.area_reason : "-",test_engine.active,(void *)test_engine.ddx);
    CHECK(!e);
    test_engine.render3d_qualified=true;
}
static void restart_area(struct savage2d *s)
{
    struct savage_io io=model_io(); io.write32=area_write;
    CHECK(!s->ops.stop(s));
    CHECK(!savage2d_start_chip(s,&io,&device,SAVAGE_SUPER,m.cursor_page,AREA_CURSOR,0x7e0000));
}
static uint32_t pixel_at(unsigned x,unsigned y) { uint32_t v; memcpy(&v,device.mapped+y*device.pitch+x*4u,4); return v; }
/* One fill through the owner; *shadow: whether its DDX waits read the
 * status shadow (and no MM48C60), else the registers. */
static unsigned area_last_status, area_last_shadow;   /* the last fill's MM48C60 and shadow word reads */
static void area_fill(struct savage2d *s,uint32_t colour,bool shadow)
{
    uint64_t ops=s->ddx_shadow_ops,reads=s->ddx_shadow_reads,tags=s->ddx_tags,mmio=s->ddx_status_reads;
    unsigned status=m.status_reads,events=m.events;
    struct fb_rect r={4,4,16,8};
    CHECK(!s->ops.fill_rect(s,&r,colour) && s->cpu_safe && !s->quarantined && !s->ddx_status);
    CHECK(pixel_at(4,4)==colour && pixel_at(19,11)==colour && pixel_at(20,11)!=colour);
    if (shadow) {
        /* SavageEXASync -> WaitIdleEmpty = ShadowWait: WAIT_2D, one event
         * tag, the tag read back from the shadow; no status register read;
         * the owner's tag follows the DDX's counter (SAVAGEBlockHandler). */
        CHECK(s->ddx_shadow_ops==ops+1 && s->ddx_shadow_reads>reads && s->ddx_tags==tags+1 && s->ddx_status_reads==mmio);
        CHECK(m.events==events+1 && m.status_reads==status);
        CHECK(s->event_tag==(uint16_t)m.reg[SAVAGE_EVENT_STATUS/4]);
    } else {
        CHECK(s->ddx_shadow_ops==ops && s->ddx_shadow_reads==reads && s->ddx_tags==tags && s->ddx_status_reads>mmio);
        CHECK(m.events==events);
    }
    area_last_status=m.status_reads-status; area_last_shadow=(unsigned)(s->ddx_shadow_reads-reads);
}
static void area_eligible(void)
{
    struct savage2d probe={0};
    CHECK(!savage2d_area_eligible(&probe,SAVAGE_SUPER,0x7e0000,m.cursor_page,AREA_CURSOR));
    CHECK(!strcmp(savage2d_area_eligible(&probe,SAVAGE_4,0x7e0000,m.cursor_page,AREA_CURSOR),"chip"));
    CHECK(!strcmp(savage2d_area_eligible(&probe,SAVAGE_SUPER,0,m.cursor_page,AREA_CURSOR),"no_cob"));
    CHECK(!strcmp(savage2d_area_eligible(&probe,SAVAGE_SUPER,0x7e0000,NULL,AREA_CURSOR),"no_cursor"));
    CHECK(!strcmp(savage2d_area_eligible(&probe,SAVAGE_SUPER,0x7e0000,m.cursor_page,0),"no_cursor"));
    CHECK(!strcmp(savage2d_area_eligible(&probe,SAVAGE_SUPER,0x7e0000,m.cursor_page,AREA_CURSOR+1024u),"no_cursor"));
    puts("Savage shadow area: shadow=1 eligibility (SuperSavage, COB, a page-aligned cursor page) PASS");
}
/* shadow=1 without the page: the attach programs the area, the owner
 * proves it, the 2D waits read it; auto (and 0) keep MM48C0C clear and the
 * register waits. */
static void area_on(void)
{
    start_area(false);
    struct savage2d *s=&test_engine;
    CHECK(!s->area_config && !s->area_on && !s->area_qualified && !(m.reg[0x48c0c/4]&1u));
    CHECK(!savage_ddx_shadow_area(s->ddx,NULL));
    area_fill(s,0x00112233u,false);
    unsigned registers_status=area_last_status;
    finish();
    start_area(true);
    s=&test_engine;
    uint32_t phys=0;
    CHECK(s->area_config && s->area_on && s->area_qualified==1 && !strcmp(s->area_reason,"on") && !s->area_refused);
    CHECK(savage_ddx_shadow_area(s->ddx,&phys) && phys==AREA_PHYS && s->area_phys==AREA_PHYS);
    /* savage_accel.c 173-182: MM48C0C = ShadowPhysical | 1, MM48C18 |= 0x0E (COB). */
    CHECK(m.reg[0x48c0c/4]==(AREA_PHYS|1u) && (m.reg[BCI_CONTROL/4]&0x0eu)==0x0eu);
    CHECK(area_chip.writes>=1 && log_matches("[accel] savage shadow area on phys=e0100fe0 ")==1);
    /* The area lives past the 1 KiB cursor image (SavageLoadCursorImage). */
    CHECK(SAVAGE_SHADOW_AREA_OFFSET>=1024u && SAVAGE_SHADOW_AREA_OFFSET+32u==4096u);
    area_fill(s,0x00445566u,true);
    area_fill(s,0x00778899u,true);
    printf("SAVAGE_SHADOW_AREA fill 16x8: registers mmio_status_reads=%u; area mmio_status_reads=%u shadow_reads=%u event_tags=1\n",
        registers_status,area_last_status,area_last_shadow);
    struct fb_rect src={0,0,8,8};
    uint64_t ops=s->ddx_shadow_ops;
    CHECK(!s->ops.copy_rect(s,&src,40,20) && s->ddx_shadow_ops==ops+1 && !s->ddx_status);
    /* 3D words queued without a fence (savage2d_drm_queue_more): the 2D
     * ShadowWait (WAIT 2D only) cannot vouch for them: register waits. */
    s->drm_open=true;
    area_fill(s,0x00102030u,false);
    s->drm_open=false;
    area_fill(s,0x00405060u,true);
    /* A CR66 reset leaves the area unproven until a restart proves it. */
    CHECK(!reset_engine(s) && !s->area_on);
    restart_area(s);
    CHECK(s->area_on && s->area_qualified==2 && m.reg[0x48c0c/4]==(AREA_PHYS|1u));
    area_fill(s,0x00a0b0c0u,true);
    finish();
    puts("Savage shadow area: shadow=1 programs X's frame-buffer status area (MM48C0C = cursor page + 4064 | 1), the owner proves it, the DDX's ShadowWait reads it with no MM48C60 read and one shared tag sequence; queued unfenced 3D words and a reset return the waits to the registers; auto keeps them there PASS");
}
/* An area that never updates: refused for the boot with upstream's off
 * program (ConfigShadowStatus off, SavageInitShadowStatus,
 * SavageInitialize2DEngine: MM48C0C = 0, MM48C18 |= 0x0C); a restart does
 * not program it again; the register waits carry on. */
static void area_refused(void)
{
    start_area(true);
    struct savage2d *s=&test_engine;
    CHECK(s->area_on);
    finish();
    prepare(32); m.exact_clock=true;
    CHECK(!test_engine.ops.stop(&test_engine));
    memset(&test_engine,0,sizeof(test_engine));
    memset(&area_chip,0,sizeof(area_chip)); area_chip.broken=true;
    test_engine.area_config=true;
    unsigned before=log_matches("[accel] savage shadow area refused reason=no_update ");
    struct savage_io io=model_io(); io.write32=area_write;
    CHECK(!savage2d_start_chip(&test_engine,&io,&device,SAVAGE_SUPER,m.cursor_page,AREA_CURSOR,0x7e0000));
    s=&test_engine;
    CHECK(!s->area_on && s->area_refused && !strcmp(s->area_reason,"no_update") && s->active && !s->quarantined && s->cpu_safe);
    CHECK(!(m.reg[0x48c0c/4]&1u) && !(m.reg[BCI_CONTROL/4]&2u) && (m.reg[BCI_CONTROL/4]&0x0cu)==0x0cu);
    CHECK(log_matches("[accel] savage shadow area refused reason=no_update ")==before+1);
    CHECK(!savage_ddx_shadow_area(s->ddx,NULL));
    area_fill(s,0x00010203u,false);
    area_chip.broken=false;
    restart_area(s);
    CHECK(!s->area_on && s->area_refused && !(m.reg[0x48c0c/4]&1u) && !area_chip.writes);
    area_fill(s,0x00040506u,false);
    finish();
    puts("Savage shadow area: an area that never updates is refused for the boot with upstream's off program; restarts keep the registers PASS");
}
/* With shadow=1 the DRI page replaces the area (SAVAGEDRIScreenInit,
 * savage_dri.c 658-686) and the DDX's waits read the page; the page going
 * away runs X's sequence (ShadowVirtual/ShadowPhysical cleared, savage_dri.c
 * 1317-1319; "Resetting ShadowStatus", savage_driver.c 3483-3486), which
 * programs the area again, and the owner proves it again. */
static void area_and_page(void)
{
    start_area(true);
    struct savage2d *s=&test_engine;
    CHECK(s->area_on);
    CHECK(!savage2d_shadow_enable(s,shadow_page,SHADOW_PHYS));
    CHECK(s->shadow_on && !s->area_on && m.reg[0x48c0c/4]==(SHADOW_PHYS|1u) && area_chip.page_writes>=1);
    CHECK(!savage_ddx_shadow_area(s->ddx,NULL));
    unsigned page_writes=area_chip.page_writes;
    area_fill(s,0x00c0ffeeu,true);
    CHECK(area_chip.page_writes==page_writes+1);
    uint64_t qualified=s->area_qualified;
    CHECK(!savage2d_shadow_disable(s,"previous_attempt"));
    CHECK(!s->shadow_on && s->shadow_refused==1 && s->area_on && s->area_qualified==qualified+1);
    CHECK(m.reg[0x48c0c/4]==(AREA_PHYS|1u) && (m.reg[BCI_CONTROL/4]&0x0eu)==0x0eu);
    unsigned writes=area_chip.writes;
    area_fill(s,0x00beef00u,true);
    CHECK(area_chip.writes==writes+1);
    finish();
    puts("Savage shadow area: with shadow=1 the DRI page replaces the area for the DDX waits too; the page going away programs and proves the area again PASS");
}
/* The boot path: display3d.cfg shadow=1 read at boot, init_with_io's
 * switch (eligibility record), the program and the proof (since round 8
 * after the durable 2D attempt, under the area's own: area_attempt_*), then
 * desktop drawing through fbdev on the area. */
static void area_boot(void)
{
    shadow_switch=SYSTEM_SHADOW_ON; model_write_hook=area_write;
    boot_fixture_accel(false); g_boot.display.tag=CBI_DISPLAY_TAG;
    memset(&area_chip,0,sizeof(area_chip));
    area_page=binding_cursor; memset(binding_cursor,0xee,PAGE_SIZE);
    area_phys_model=device.phys+0x7df000u+SAVAGE_SHADOW_AREA_OFFSET;
    fbdev_accel_schedule(&settings_vfs); run_accel_init();
    CHECK(acceleration==&engine.ops && engine.active && engine.cpu_safe && !engine.quarantined);
    CHECK(engine.cursor_offset==0x7df000 && engine.cob_offset==0x7e0000);
    CHECK(engine.area_config && engine.area_on && engine.area_qualified==1 && !engine.area_refused);
    CHECK(m.reg[0x48c0c/4]==(area_phys_model|1u) && (m.reg[BCI_CONTROL/4]&0x0eu)==0x0eu && area_chip.writes>=1);
    CHECK(log_matches("[accel] savage shadow area switch=1 config=1 reason=eligible refused=0 phys=e07dffe0")==1);
    CHECK(log_matches("[accel] savage shadow area on phys=e07dffe0 ")==1);
    uint64_t ops=engine.ddx_shadow_ops,mmio=engine.ddx_status_reads;
    unsigned writes=area_chip.writes;
    struct fb_rect r={8,8,12,6};
    CHECK(!fbdev_fill(&r,0x00336699u));
    CHECK(engine.ddx_shadow_ops==ops+1 && engine.ddx_status_reads==mmio && area_chip.writes==writes+1);
    finish();
    /* auto: no area at boot, the same desktop fill on the registers. */
    shadow_switch=SYSTEM_SHADOW_AUTO;
    boot_fixture_accel(false); g_boot.display.tag=CBI_DISPLAY_TAG;
    memset(&area_chip,0,sizeof(area_chip));
    fbdev_accel_schedule(&settings_vfs); run_accel_init();
    CHECK(acceleration==&engine.ops && engine.active && !engine.area_config && !engine.area_on && !(m.reg[0x48c0c/4]&1u));
    CHECK(!log_matches("[accel] savage shadow area "));
    ops=engine.ddx_shadow_ops; mmio=engine.ddx_status_reads;
    CHECK(!fbdev_fill(&r,0x00996633u));
    CHECK(engine.ddx_shadow_ops==ops && engine.ddx_status_reads>mmio && !area_chip.writes);
    finish();
    model_write_hook=NULL; area_page=NULL; area_phys_model=AREA_PHYS;
    puts("Savage shadow area: boot with display3d.cfg shadow=1: init_with_io's switch (eligible), the area programmed and proven, desktop fills read it; auto boots on the registers PASS");
}
/* fx-q3cpu round 8 (lead decision 2026-11-22 08:21 item 1): auto with the
 * DRI page on routes the DDX's 2D waits to the page, as X hooks
 * ShadowWaitQueue/ShadowWait when DRI turned ShadowStatus on without the
 * option (savage_driver.c 3302-3307). Unfenced 3D words keep the registers;
 * the page going away (auto: no area) returns them to the registers. */
static void page_auto(void)
{
    start_area(false);
    struct savage2d *s=&test_engine;
    CHECK(!s->area_config && !s->area_on);
    area_fill(s,0x00010101u,false);
    CHECK(!savage2d_shadow_enable(s,shadow_page,SHADOW_PHYS));
    CHECK(s->shadow_on && !s->area_on && m.reg[0x48c0c/4]==(SHADOW_PHYS|1u));
    unsigned page_writes=area_chip.page_writes;
    area_fill(s,0x00020202u,true);
    CHECK(area_chip.page_writes==page_writes+1 && area_last_status==0);
    struct fb_rect src={0,0,8,8};
    uint64_t ops=s->ddx_shadow_ops;
    CHECK(!s->ops.copy_rect(s,&src,40,20) && s->ddx_shadow_ops==ops+1 && !s->ddx_status);
    s->drm_open=true;
    area_fill(s,0x00030303u,false);
    s->drm_open=false;
    area_fill(s,0x00040404u,true);
    CHECK(!savage2d_shadow_disable(s,"previous_attempt"));
    CHECK(!s->shadow_on && !s->area_on && !(m.reg[0x48c0c/4]&1u));
    area_fill(s,0x00050505u,false);
    finish();
    puts("Savage shadow status: with auto and the DRI page on, the DDX's 2D waits read the page (ShadowWait, no MM48C60 read); unfenced 3D words and the page going away return them to the registers PASS");
}
/* fx-q3cpu round 8 (lead decision 2026-11-22 08:21 item 2): the shadow=1
 * area under its own durable attempt (owner.c area_attempt_run). */
static unsigned area_edits;
static int area_edit_error;
int savage3d_area_fallback_edit(struct savage2d *e,char settings[96])
{
    /* savage3d_owner.c's display3d.cfg edit (test_render3d.py test_owner
     * variant 83); a recorder here. */
    CHECK(e==&engine);
    area_edits++;
    snprintf(settings,96,"%s","/System/Settings/display3d.cfg");
    return area_edit_error;
}
static int log_first(const char *part)
{
    for (unsigned i=0;i<accel_count && i<ACCEL_LOG_CAP;i++) if (strstr(accel_log[i],part)) return (int)i;
    return -1;
}
static void area_boot_start(void)
{
    shadow_switch=SYSTEM_SHADOW_ON; model_write_hook=area_write;
    boot_fixture_accel(false); g_boot.display.tag=CBI_DISPLAY_TAG;
    memset(&area_chip,0,sizeof(area_chip));
    area_page=binding_cursor; memset(binding_cursor,0xee,PAGE_SIZE);
    area_phys_model=device.phys+0x7df000u+SAVAGE_SHADOW_AREA_OFFSET;
}
static void area_boot_end(void)
{
    finish();
    model_write_hook=NULL; area_page=NULL; area_phys_model=AREA_PHYS; shadow_switch=SYSTEM_SHADOW_AUTO;
}
/* What an earlier boot left on disk: an unfinished area attempt or none. */
static void area_disk(bool left)
{ area_marker.disk_size=left ? 14u : 0u; area_marker.exists=left; }
static void area_desktop_fill(bool shadow)
{
    uint64_t ops=engine.ddx_shadow_ops,mmio=engine.ddx_status_reads;
    struct fb_rect r={8,8,12,6};
    CHECK(!fbdev_fill(&r,0x00336699u));
    if (shadow) CHECK(engine.ddx_shadow_ops==ops+1 && engine.ddx_status_reads==mmio);
    else CHECK(engine.ddx_shadow_ops==ops && engine.ddx_status_reads>mmio);
}
#define AREA_BEGIN "[accel] savage shadow area attempt begin reason=activation pci=5333:8c2e marker=C:/System/Settings/accel-shadow-area-5333-8c2e.cfg "
/* The boot: the attach runs without the area, the 2D attempt ends, then
 * the area's attempt begins and the area is programmed and proven on the
 * running engine (X's "Resetting ShadowStatus" sequence); a healthy stop
 * lets the next activation retire it. */
static void area_attempt_lifecycle(void)
{
    area_boot_start(); area_disk(false);
    fbdev_accel_schedule(&settings_vfs); run_accel_init();
    CHECK(acceleration==&engine.ops && engine.active && !engine.quarantined);
    CHECK(engine.area_eligible && engine.area_config && engine.area_on && engine.area_qualified==1);
    CHECK(area_attempt.open && !area_attempt.fallen && !area_attempt.pending);
    CHECK(area_marker.exists && area_marker.disk_size==14 && area_marker.commits==1);
    CHECK(log_matches(AREA_BEGIN "previous=0 error=0 ")==1);
    /* Order: the attach and BCI test without the area, the 2D marker clear,
     * then the area's BEGIN, then its proof. */
    int bci=log_first("[accel] savage bci_test"),clear=log_first("[accel] savage phase=marker_clear"),
        begin=log_first(AREA_BEGIN),on=log_first("[accel] savage shadow area on phys=e07dffe0 ");
    CHECK(accel_count<ACCEL_LOG_CAP && bci>=0 && clear>bci && begin>clear && on>begin);
    CHECK(m.reg[0x48c0c/4]==(area_phys_model|1u));
    /* Programmed once, by the area step, under the presenter and the
     * drawing claim (no CPU drawer's sync beside it); released after. */
    CHECK(area_chip.programs==1 && area_chip.exclusive==1 && !drawing);
    area_desktop_fill(true);
    /* The engine's healthy stop, then fbdev's worker before the next BEGIN. */
    CHECK(!acceleration->stop(acceleration->ctx) && !engine.active);
    CHECK(!savage2d_attempt_retire(&settings_vfs));
    CHECK(!area_attempt.open && !area_marker.disk_size && area_marker.commits==2);
    CHECK(log_matches("[accel] savage shadow area attempt end reason=stop pci=5333:8c2e marker=C:/System/Settings/accel-shadow-area-5333-8c2e.cfg previous=0 error=0 ")==1);
    CHECK(!savage2d_attempt_retire(&settings_vfs) && area_marker.commits==2);   /* nothing left to end */
    area_boot_end();
    puts("Savage shadow area attempt: begun once the 2D attempt has ended, the area programmed and proven on the running engine under it, the desktop on the area; the engine's healthy stop lets the next activation end it PASS");
}
/* A marker an earlier boot left: no area this boot (2D kept), display3d.cfg
 * shadow=auto (lead decision 2026-11-22 10:26 item 1: one notch down, the
 * page keeps its own attempt), the marker cleared once the file carries it,
 * no new BEGIN this boot; an edit that fails keeps the marker for the next
 * boot. */
static void area_attempt_fallback(void)
{
    area_boot_start(); area_disk(true); area_edits=0; area_edit_error=0;
    fbdev_accel_schedule(&settings_vfs); run_accel_init();
    CHECK(acceleration==&engine.ops && engine.active && !engine.quarantined && engine.cpu_safe);
    CHECK(!engine.area_config && !engine.area_on && !(m.reg[0x48c0c/4]&1u) && !area_chip.writes);
    CHECK(area_attempt.fallen && !area_attempt.open && area_edits==1 && !area_marker.disk_size);
    CHECK(engine.area_reason && !strcmp(engine.area_reason,"previous_attempt"));
    CHECK(log_matches(AREA_BEGIN "previous=1 error=0 ")==1);
    CHECK(log_matches("[accel] savage shadow area attempt end reason=fallback ")==1);
    CHECK(log_matches("[accel] savage shadow area fallback shadow=auto reason=previous_attempt display3d=shadow=auto error=0 marker_cleared=1 waits=mmio retry=\"ciuki-update display3d shadow=1\"")==1);
    area_desktop_fill(false);
    /* A later activation of the same boot (fbdev's worker after a mode
     * change; the owner's boot state carried over) begins nothing. */
    CHECK(!acceleration->stop(acceleration->ctx));
    __typeof__(area_attempt) kept=area_attempt;
    finish(); area_boot_start(); area_attempt=kept;
    fbdev_accel_schedule(&settings_vfs); run_accel_init();
    CHECK(acceleration==&engine.ops && !engine.area_on && !log_matches("[accel] savage shadow area attempt ") && area_edits==1);
    area_desktop_fill(false);
    finish();
    /* The edit fails: the marker stays, the next boot falls back again. */
    area_boot_start(); area_disk(true); area_edit_error=-EIO;
    fbdev_accel_schedule(&settings_vfs); run_accel_init();
    CHECK(area_edits==2 && area_marker.disk_size==14 && !engine.area_on && area_attempt.fallen);
    CHECK(log_matches("[accel] savage shadow area fallback shadow=auto reason=previous_attempt display3d=unchanged error=-5 marker_cleared=0 ")==1);
    area_edit_error=0;
    area_boot_end();
    puts("Savage shadow area attempt: a marker an earlier boot left turns the area off (2D kept), writes shadow=auto and clears the marker, nothing begins again this boot; a failed edit keeps it for the next boot PASS");
}
/* A quarantine while the area runs keeps the attempt (retire and the power
 * settle leave it, one record); the next boot falls back. */
static void area_attempt_fault(void)
{
    area_boot_start(); area_disk(false); area_edits=0;
    fbdev_accel_schedule(&settings_vfs); run_accel_init();
    CHECK(engine.area_on && area_attempt.open);
    (void)fault(&engine);
    CHECK(engine.quarantined);
    CHECK(!savage2d_attempt_retire(&settings_vfs) && area_attempt.open && area_marker.disk_size==14);
    fbdev_attempts_settle(true,100);
    CHECK(area_attempt.open && area_marker.disk_size==14 && !area_attempt.settled);
    CHECK(log_matches("[accel] savage shadow area fault reason=")==1 && log_matches("marker=retained next=shadow_auto")==1);
    finish();
    area_boot_start();   /* the next boot, the marker still on disk */
    fbdev_accel_schedule(&settings_vfs); run_accel_init();
    CHECK(acceleration==&engine.ops && !engine.area_on && area_attempt.fallen && area_edits==1 && !area_marker.disk_size);
    area_boot_end();
    puts("Savage shadow area attempt: a quarantine while the area runs keeps the attempt through retire and the power settle; the next boot falls back to shadow=auto PASS");
}
/* The power settle of a clean shutdown ends a healthy attempt while the
 * area still runs; a refused shutdown begins it again. */
static void area_attempt_settle(void)
{
    area_boot_start(); area_disk(false);
    fbdev_accel_schedule(&settings_vfs); run_accel_init();
    CHECK(engine.area_on && area_attempt.open);
    fbdev_attempts_settle(true,100);
    CHECK(!area_attempt.open && area_attempt.settled && !area_marker.disk_size && engine.area_on);
    CHECK(log_matches("[accel] savage shadow area attempt end reason=shutdown ")==1);
    fbdev_attempts_settle(false,100);
    CHECK(area_attempt.open && !area_attempt.settled && area_marker.disk_size==14);
    CHECK(log_matches("[accel] savage shadow area attempt begin reason=resumed ")==1);
    area_desktop_fill(true);
    /* While attempt.c refuses BEGIN (the shutdown latch), a refused
     * shutdown's resume begins nothing and the area runs on. */
    fbdev_attempts_settle(true,100);
    display_attempt_shutdown(true);
    fbdev_attempts_settle(false,100);
    display_attempt_shutdown(false);
    CHECK(!area_attempt.open && !area_attempt.settled && !area_marker.disk_size && engine.area_on);
    CHECK(log_matches("[accel] savage shadow area attempt begin reason=resumed pci=5333:8c2e marker=C:/System/Settings/accel-shadow-area-5333-8c2e.cfg previous=0 error=-125 ")==1);
    area_boot_end();
    puts("Savage shadow area attempt: the power settle ends a healthy attempt before the flush; a refused shutdown begins it again PASS");
}
/* A marker that cannot be written keeps the area off; a refused area ends
 * its attempt at once. */
static void area_attempt_closed(void)
{
    area_boot_start(); area_disk(false);
    fbdev_accel_schedule(&settings_vfs);
    area_marker.write_error=true;   /* after boot_fixture's reset, before the worker */
    run_accel_init();
    CHECK(acceleration==&engine.ops && engine.active && !engine.area_config && !engine.area_on && !area_attempt.open);
    CHECK(!(m.reg[0x48c0c/4]&1u) && !area_chip.writes && engine.area_reason && !strcmp(engine.area_reason,"marker_unavailable"));
    CHECK(log_matches("[accel] savage shadow area off reason=marker_unavailable error=-")==1);
    area_desktop_fill(false);
    finish();
    area_boot_start(); area_disk(false); area_chip.broken=true;
    fbdev_accel_schedule(&settings_vfs); run_accel_init();
    CHECK(acceleration==&engine.ops && engine.active && engine.area_refused && !engine.area_on && !area_attempt.open);
    CHECK(!area_marker.disk_size && area_marker.commits==2);
    CHECK(log_matches("[accel] savage shadow area refused reason=no_update ")==1);
    CHECK(log_matches("[accel] savage shadow area attempt end reason=unused ")==1);
    area_desktop_fill(false);
    finish();
    /* A drawer holding fbdev's drawing claim when the area step comes: no
     * area for this activation, the attempt ended (reason=busy). */
    area_boot_start(); area_disk(false);
    fbdev_accel_schedule(&settings_vfs);
    CHECK(accel_marker_request==ACCEL_MARKER_BEGIN); marker_thread_step();
    CHECK(accel_marker_request==ACCEL_MARKER_INIT); marker_thread_step();
    CHECK(accel_marker_request==ACCEL_MARKER_CLEAR);
    drawing=PRESENT_BUSY; marker_thread_step(); drawing=0;
    CHECK(acceleration==&engine.ops && engine.active && !engine.quarantined && !engine.area_config && !engine.area_on);
    CHECK(!area_attempt.open && !area_marker.disk_size && area_marker.commits==2 && !area_chip.programs);
    CHECK(engine.area_reason && !strcmp(engine.area_reason,"busy"));
    CHECK(log_matches("[accel] savage shadow area off reason=busy waits=mmio")==1);
    CHECK(log_matches("[accel] savage shadow area attempt end reason=busy ")==1);
    area_desktop_fill(false);
    area_boot_end();
    puts("Savage shadow area attempt: a marker that cannot be written keeps the area off; a refused area ends its attempt at once; a drawer holding the drawing claim leaves it off for the activation PASS");
}
/* Round 3: use the real DDX's class-specific page/threshold program and
 * the real owner's event/latency proof, including a broken bus-master path. */
static void family_status_pages(void)
{
    for (enum savage_chip family=SAVAGE_3D;family<=SAVAGE_SUPER;family++) {
        start_status_chip(family);
        CHECK(!savage2d_shadow_enable(&test_engine,shadow_page,SHADOW_PHYS));
        CHECK(test_engine.shadow_on && test_engine.shadow_qualified==1 && chip.writes1==1);
        CHECK(threshold_hi()==test_engine.shadow_hi && threshold_lo()==test_engine.shadow_lo);
        CHECK(!savage2d_shadow_disable(&test_engine,"test") && !test_engine.shadow_on);
        finish();
        start_status_chip(family); chip.broken=true;
        CHECK(!savage2d_shadow_enable(&test_engine,shadow_page,SHADOW_PHYS));
        CHECK(!test_engine.shadow_on && test_engine.shadow_refused==1 && !strcmp(test_engine.shadow_reason,"no_update"));
        CHECK(test_engine.active && test_engine.cpu_safe && !test_engine.quarantined);
        finish();
    }
    puts("Savage family shadow status: all seven DRI classes program upstream thresholds, prove the page, disable cleanly; broken page falls back to registers PASS");
}
int main(void)
{
    family_status_pages();
    feed_model();
    shadow_on_stream();
    shadow_event_poll();
    shadow_refused();
    shadow_latency();
    shadow_lifecycle();
    shadow_disable();
    area_eligible();
    area_on();
    area_refused();
    area_and_page();
    area_boot();
    page_auto();
    area_attempt_lifecycle();
    area_attempt_fallback();
    area_attempt_fault();
    area_attempt_settle();
    area_attempt_closed();
    return failures ? 1 : 0;
}
