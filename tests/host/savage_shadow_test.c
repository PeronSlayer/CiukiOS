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
static unsigned threshold_hi(void) { return (m.reg[0x48c10/4]&0xffffu)<<5; }
static unsigned threshold_lo(void) { return (m.reg[0x48c10/4]>>16)<<5; }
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
    if (offset!=SAVAGE_STATUS && offset!=SAVAGE_EVENT_STATUS) return model_read(ctx,offset);
    bus.cpu_ns+=bus.read_ns; bus.reads++; if (bus.in_queue) bus.status_reads_in_queue++;
    retire();
    if (offset==SAVAGE_EVENT_STATUS) return bus.event;
    return bus.count ? bus.count : 0x00e00000u;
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
static void start_super(void)
{
    prepare(32); m.exact_clock=true;
    CHECK(!test_engine.ops.stop(&test_engine));
    memset(&test_engine,0,sizeof(test_engine));
    struct savage_io io=model_io();
    CHECK(!savage2d_start_chip(&test_engine,&io,&device,SAVAGE_SUPER,m.cursor_page,0x100000,0x7e0000));
    test_engine.render3d_qualified=true;
    memset(&chip,0,sizeof(chip)); memset(shadow_page,0xee,sizeof(shadow_page));
    bind_bus(&test_engine);
}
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
int main(void)
{
    feed_model();
    shadow_on_stream();
    shadow_event_poll();
    shadow_refused();
    shadow_latency();
    shadow_lifecycle();
    shadow_disable();
    return failures ? 1 : 0;
}
