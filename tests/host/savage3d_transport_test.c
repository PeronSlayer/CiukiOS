/* Extend, without editing, the frozen 2D model with a small 3D FIFO parser.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "savage2d_fixture.inc"
/* FX_T29_BEFORE compiles the behavioural fx-t29 checks against the previous
 * sources (no stream API or new evidence fields): they must fail there. */
#ifdef FX_T29_BEFORE
#define T29(x) 1
#else
#define T29(x) (x)
#endif
/* FX_T30_BEFORE: the fx-t30 checks against the fx-t29 sources (every 3D
 * stream wait still bounded by the 2D 20 ms deadline). */
#ifdef FX_T30_BEFORE
#define T30(x) 1
#define T30_POLLS SLICED_POLLS
#else
#define T30(x) (x)
#define T30_POLLS RENDER3D_POLLS
#endif
/* FX_T30R_BEFORE: the fx-t30 review checks against b86cc0422 (no stream
 * yield field; per-wait 500 ms bounds). */
/* FX_T30S_BEFORE: the review-2 checks against 3d0506707 (no step/bytes
 * fields; CR39 left at A0h, so the mock drops the CR6F gate write). */
#if defined(FX_T30S_BEFORE) || defined(FX_T30R_BEFORE) || defined(FX_T30_BEFORE)
#define T30S(x) 1
#else
#define T30S(x) (x)
#endif
#if defined(FX_T30R_BEFORE) || defined(FX_T30_BEFORE)
#define T30R(x) 1
#define T30R_RESET_US 20000
#define T30R_DELAYS 2
#else
#define T30R(x) (x)
#define T30R_RESET_US 40000
#define T30R_DELAYS 6
#endif
static uint32_t stream[32];
static unsigned stream_words;
static bool drop_event;
static void write3d(void *ctx,uint32_t offset,uint32_t value)
{
    struct model *p=ctx;
    if (m.ddx_reprogramming) {model_write(ctx,offset,value);return;}
    if (offset<SAVAGE_BCI || offset>=SAVAGE_BCI+32*4) { model_write(ctx,offset,value); return; }
    CHECK(offset==SAVAGE_BCI+stream_words*4);
    CHECK(stream_words<32);
    stream[stream_words++]=value;
    if ((value&0xffff0000u)==0x98000000u && stream_words==24) {
        CHECK(stream[0]==0x800300c8 && stream[22]==0xc0030000 && (value&65535));
        if (!drop_event) p->reg[SAVAGE_EVENT_STATUS/4]=value&65535;
    }
}
static void transport(unsigned variant)
{
    prepare(32); struct savage2d *s=&test_engine;
    s->io.write32=write3d; stream_words=0; drop_event=false;
    uint32_t words[22]={0x800300c8};
    CHECK(savage2d_render3d_packet(s,words,22)==-EOPNOTSUPP && !stream_words);
    s->render3d_qualified=true;
    CHECK(savage2d_render3d_packet(s,words,31)==-EINVAL && !stream_words);
    s->chip=SAVAGE_4;
    CHECK(savage2d_render3d_packet(s,words,22)==-EOPNOTSUPP && !stream_words);
    s->chip=SAVAGE_SUPER;
    if (variant==1) m.reg[SAVAGE_EVENT_STATUS/4]=65535;
    if (variant==2) { m.stuck=true; m.frozen=true; }
    if (variant==3) m.dead=true;
    if (variant==4) { drop_event=true; m.reg[SAVAGE_EVENT_STATUS/4]=0; m.frozen=true; }
    if (variant==5) { drop_event=true; m.event_dead=true; }
    if (variant==6) { m.fifo_model=true; m.fifo_used=1; m.fifo_drain=1; }
    int e=savage2d_render3d_packet(s,words,22);
    bool good=variant==0 || variant==1 || variant==6;
    CHECK((!e)==good && stream_words==(variant==5 ? 0u : 24u));
    /* fx-t26 lead decision: a submitted 3D packet that never completes is
     * reset (CR66) before the quarantine; only an engine the reset brings
     * back to idle (the missing event, 4) is CPU-safe again. Dead event
     * MMIO (5) fails before submission: an ordinary 2D fault. */
    CHECK(s->quarantined==!good && s->cpu_safe==(good || variant==5 || variant==4));
    if (!good) CHECK(s->render3d_hang==(variant!=5) && s->render3d_fault==(variant!=5) &&
        s->render3d_reset==(variant==4) && !s->event_pending);
    if (good) {
        CHECK(!s->event_pending && s->event_tag==1);
        s->io.write32=model_write;
        struct fb_rect r={0,0,1,1}; CHECK(!s->ops.fill_rect(s,&r,0xabcdef));
    } else {
        unsigned before=stream_words;
        CHECK(savage2d_render3d_packet(s,words,22)==-EIO && stream_words==before);
    }
    finish();
}
/* img26: an established SuperSavage returned 07400000 during the first
 * mode-size clear. The old 256 * 5-us poll cap expired before its 20-ms
 * deadline. Completion times below are models, not measured T23 timings. */
static uint64_t clear_started, clear_done;
static unsigned clear_variant, clear_pauses;
static int clear_pause(void *ctx) { (void)ctx; clear_pauses++; return 0; }
static void clear_write(void *ctx,uint32_t offset,uint32_t value)
{
    if (m.ddx_reprogramming || offset<SAVAGE_BCI || offset>=SAVAGE_BCI+128) { model_write(ctx,offset,value); return; }
    CHECK(offset==SAVAGE_BCI+stream_words*4 && stream_words<8);
    stream[stream_words++]=value;
    if (stream_words==8) {
        CHECK(stream[0]==0x4bcc8c00 && stream[6]==0xc0030000 && value==0x9800008f);
        clear_started=m.us;
    }
}
static uint32_t clear_read(void *ctx,uint32_t reg)
{
    if (stream_words!=8) return model_read(ctx,reg);
    bool done=m.us-clear_started>=clear_done;
    if (reg==SAVAGE_STATUS) {
        m.status_reads++;
        return done && clear_variant!=2 ? 0x07e00000u : 0x07400000u;
    }
    if (reg==SAVAGE_EVENT_STATUS) {
        m.event_reads++;
        return done && clear_variant!=1 ? 0x8fu : 0x8eu;
    }
    return model_read(ctx,reg);
}
static int frozen_delay(void *ctx,uint32_t us) { (void)ctx; (void)us; m.delays++; return 0; }
static void clear_completion(unsigned variant,unsigned done_us)
{
    prepare(32); struct savage2d *s=&test_engine;
    stream_words=clear_pauses=0; clear_variant=variant; clear_done=done_us;
    m.exact_clock=true; m.reg[SAVAGE_EVENT_STATUS/4]=0x8e;
    s->io.write32=clear_write; s->io.read32=clear_read;
    s->pause=clear_pause; s->render3d_qualified=true;
    /* Bound a stopped timer AND a delay that returns without progress. */
    if (variant==3) { m.frozen=true; s->io.delay_us=frozen_delay; }
    const uint32_t words[]={0x4bcc8c00,0x00301000,0x11200280,0xff102030,0,0x01e00280};
    unsigned delays=m.delays;
    int e=savage2d_render3d_packet(s,words,ARRAY_SIZE(words));
    /* fx-savprobe: a 3D packet's completion has the 3D bound of a stream
     * (RENDER3D_WAIT_US), not the 20 ms of a 2D fill: the 20005 us and 25 ms
     * clears complete (the old code reset a working engine there). */
    bool good=!variant && done_us<=RENDER3D_WAIT_US;
    /* fx-t26: after the deadline the CR66 reset runs; the engine that
     * finished late (0) or only lost its event (1) proves idle again. */
    bool reset_ok=!good && variant<=1;
    CHECK((e==0)==good && stream_words==8 && !clear_pauses && s->pause==clear_pause);
    CHECK(s->quarantined==!good && s->active==good && s->cpu_safe==(good || reset_ok));
    if (good) {
        CHECK(!s->event_pending && s->event_status==0x8f && s->status==0x07e00000);
        CHECK(m.us-clear_started>=done_us && m.us-clear_started<=RENDER3D_WAIT_US+POLL_US);
        s->pause=0; s->io.write32=model_write; s->io.read32=model_read;
        m.reg[SAVAGE_EVENT_STATUS/4]=0x8f;
        struct fb_rect r={0,0,1,1}; CHECK(!s->ops.fill_rect(s,&r,0xabcdef));
    } else {
        /* Bounded: the 3D wait (RENDER3D_WAIT_US, fx-savprobe; 20 ms
         * before), the 2D and (fx-t30 review H1) 3D resets of 2 x 10 ms
         * each, and one 20 ms idle check. */
        CHECK(!s->event_pending && m.us-clear_started<=390000+RENDER3D_WAIT_US+3*POLL_US &&
            m.delays-delays<=4000+64+WAIT_POLLS+RENDER3D_POLLS);
        CHECK(s->render3d_hang && s->render3d_fault && s->render3d_reset==reset_ok &&
            s->hang_status==(variant==1 ? 0x07e00000u : 0x07400000u));
        CHECK(savage2d_render3d_packet(s,words,ARRAY_SIZE(words))==-EIO && stream_words==8);
    }
    finish();
    printf("img26 clear status=07400000 completion=%u us variant=%u admitted=%u bounded=%u us\n",done_us,variant,e==0,RENDER3D_WAIT_US);
}
static unsigned batch_words,batch_variant,pressure_reads,command_left,partial_reads;
static bool fence_wait,fence_ok;
static uint64_t stall_at_us;
static unsigned stall_after_words;
static uint32_t batch_read(void *ctx,uint32_t reg)
{
    if (reg==SAVAGE_STATUS && command_left) partial_reads++;
    if (reg==SAVAGE_STATUS && batch_variant>=4 && batch_variant<=5) {
        m.fifo_drain=(++pressure_reads%8)==0 ? 1 : 0;
        return model_read(ctx,reg);
    }
    if (reg==SAVAGE_STATUS && m.fifo_used==32) {
        if (batch_variant==2) return UINT32_MAX;
        m.fifo_drain=batch_variant==1 || (++pressure_reads&1) ? 0 : 8;
    }
    return model_read(ctx,reg);
}
/* A stand-in 3D command parser: every header starts a 22/28-word command,
 * the WAIT and EVENT words are only legal at a command boundary (a parser
 * fed a WAIT inside a triangle would take it as vertex data). */
static void batch_write(void *ctx,uint32_t reg,uint32_t value)
{
    if (m.ddx_reprogramming || reg<SAVAGE_BCI || reg>=SAVAGE_BCI+128) {model_write(ctx,reg,value);return;}
    CHECK(reg>=SAVAGE_BCI && reg<SAVAGE_BCI+128 && !(reg&3));
    m.fifo_used++; if (m.fifo_used>m.fifo_peak) m.fifo_peak=m.fifo_used;
    CHECK(m.fifo_used<=32); batch_words++;
    /* img29 model of a CPU stall (an SMI or a long interrupt) after some
     * whole-command words: the clock jumps past the old 20 ms budget. */
    if (stall_after_words && batch_words==stall_after_words) m.us+=stall_at_us;
    if (command_left) { command_left--; return; }
    if (value==0x80030008u || value==0x800300c8u) { command_left=value==0x80030008u ? 27 : 21; return; }
    if (value==0xc0030000u) { CHECK(!fence_wait); fence_wait=true; return; }
    CHECK(fence_wait && (value&0xffff0000u)==0x98000000u && (value&65535));
    fence_wait=false; fence_ok=true;
    if (batch_variant!=3) m.reg[SAVAGE_EVENT_STATUS/4]=value&65535;
}
static void batch_reset(unsigned variant)
{
    prepare(32); batch_words=pressure_reads=command_left=partial_reads=0; batch_variant=variant;
    fence_wait=fence_ok=false; stall_after_words=0; stall_at_us=0;
    m.exact_clock=m.fifo_model=true; m.fifo_used=m.fifo_peak=0; m.fifo_drain=8;
    m.frozen=variant==1 || variant==3 || variant==4;
    test_engine.io.read32=batch_read; test_engine.io.write32=batch_write;
    test_engine.render3d_qualified=true;
}
static void batch_transport(unsigned variant)
{
    batch_reset(variant);
    static uint32_t words[7168]; memset(words,0,sizeof(words));
    for (unsigned at=0;at<7168;at+=28) words[at]=0x80030008u;
    CHECK(savage2d_render3d_batch(&test_engine,words,7167)==-EINVAL && !batch_words);
    CHECK(savage2d_render3d_batch(&test_engine,words,7169)==-EINVAL && !batch_words);
    static uint32_t too_many[257*22];
    for (unsigned at=0;at<ARRAY_SIZE(too_many);at+=22) too_many[at]=0x800300c8u;
    CHECK(savage2d_render3d_batch(&test_engine,too_many,ARRAY_SIZE(too_many))==-EINVAL && !batch_words);
    uint64_t started=m.us;
    int e=savage2d_render3d_batch(&test_engine,words,7168);
    CHECK(m.fifo_peak<=32);
    if (!variant) CHECK(!e && batch_words==7170 && test_engine.cpu_safe && !test_engine.event_pending && test_engine.fifo_waits>0);
    else if (variant>=4) {
        /* fx-t29: a list that outlasts its window (a frozen clock's read
         * count, 4; a slowly draining queue, 5) is cut only between whole
         * commands, fenced and proven complete: a contained refusal with
         * the engine idle, never a half-written triangle and a reset. */
        CHECK(e==-ETIMEDOUT && !command_left && fence_ok && !fence_wait);
        CHECK(batch_words>32 && batch_words<7170 && (batch_words-2)%28==0);
        CHECK(test_engine.active && !test_engine.quarantined && test_engine.cpu_safe && !test_engine.event_pending);
        CHECK(!test_engine.render3d_hang && !test_engine.render3d_fault && T29(test_engine.stream.closed));
        CHECK(T29(!strcmp(test_engine.stream.stage,"done") && test_engine.stream.words==batch_words-2));
        if (variant==5) CHECK(m.us-started<=3*WAIT_US+2*POLL_US);
#ifndef FX_T29_BEFORE
        /* The rest of the list continues in further windows (savage3d.c). */
        unsigned done=test_engine.stream.words,windows=1;
        while (done<7168 && windows<64) {
            unsigned consumed=0;
            int w=savage2d_render3d_stream(&test_engine,words+done,7168-done,&consumed);
            CHECK(!w && consumed>0 && consumed%28==0 && !command_left && fence_ok);
            if (w || !consumed) break;
            done+=consumed; windows++;
        }
        CHECK(done==7168 && batch_words==7168+2*windows && windows>1);
        printf("fx-t29 %s: %u windows of whole triangles, each fenced and complete PASS\n",
            variant==4 ? "frozen clock" : "slow queue",windows);
#endif
    } else {
        CHECK(e==-EIO);
        /* fx-t30: a frozen clock's 3D FIFO wait ends at the 3D read cap. */
        CHECK(test_engine.quarantined && !test_engine.active && test_engine.fifo_waits<=T30_POLLS+2);
        /* fx-t26: submitted words without a completion proof are reset. */
        CHECK(test_engine.render3d_hang && test_engine.render3d_fault);
        unsigned before=batch_words;
        CHECK(savage2d_render3d_batch(&test_engine,words,7168)==-EIO && batch_words==before);
    }
    finish();
}
/* fx-t29 (T23 img29 BOOT.LOG 342-350): the 256-triangle full-size scene, 7168
 * words, with a CPU stall of 25 ms after 100 whole triangles (any stall, an
 * SMI or a long interrupt, past the old stream budget). The old transport
 * checked its one 20 ms budget between FIFO chunks, stopped inside the next
 * triangle without a fence and reset an engine left mid-primitive. Now the
 * triangle in flight and the fence are completed: no reset, no quarantine. */
static void img29_stall(void)
{
    batch_reset(0);
    static uint32_t words[7168]; memset(words,0,sizeof(words));
    for (unsigned at=0;at<7168;at+=28) words[at]=0x80030008u;
    stall_after_words=100*28+5; stall_at_us=25000;
    int e=savage2d_render3d_batch(&test_engine,words,7168);
    CHECK(!command_left && !fence_wait);
    CHECK(e==-ETIMEDOUT && fence_ok && test_engine.active && !test_engine.quarantined && test_engine.cpu_safe);
    CHECK(!test_engine.render3d_hang && !test_engine.event_pending && T29(test_engine.stream.words==101*28));
    CHECK(T29(test_engine.stream.max_gap_us>=25000 && test_engine.stream.closed));
#ifndef FX_T29_BEFORE
    /* The same list split in windows completes (savage3d.c draw_stream). */
    unsigned done=test_engine.stream.words;
    for (unsigned windows=0;done<7168 && windows<64;windows++) {
        unsigned consumed=0;
        int w=savage2d_render3d_stream(&test_engine,words+done,7168-done,&consumed);
        CHECK(!w && consumed);
        if (w || !consumed) break;
        done+=consumed;
    }
    CHECK(done==7168 && test_engine.active && !test_engine.quarantined);
#endif
    finish();
    printf("img29 256-triangle stream with a 25 ms CPU stall: whole triangles, fenced, completed, no reset %s\n",
        failures ? "FAIL" : "PASS");
}
/* fx-t29: X.Org SavageGEReset's test after the CR66 pulse, with the img29
 * post-reset MM48C60 07c00000 (bit 21 clear, graphics engine idle, FIFO
 * empty). The whole-engine proof still fails; only the 3D unit is unproven. */
static void img29_reset_status(uint32_t after,bool ge)
{
    prepare(32); struct savage2d *s=&test_engine;
    s->io.write32=write3d; stream_words=0; drop_event=true;
    s->render3d_qualified=true;
    m.status_value=after; m.reg[SAVAGE_EVENT_STATUS/4]=0x12a;
    uint32_t words[22]={0x800300c8};
    CHECK(savage2d_render3d_packet(s,words,22)==-EIO);
    CHECK(s->quarantined && s->render3d_hang && !s->render3d_reset && !s->cpu_safe);
    CHECK(T29((!ge || s->last_raw==after) && s->ge_idle==ge) && s->hang_reset_error<0);
    finish();
    printf("img29 post-reset status %08x: whole engine unproven, SavageGEReset test %s PASS\n",after,ge ? "met" : "not met");
}
/* fx-t30 (T23 img30 BOOT.LOG 357-360, 373-374): the two full-screen
 * 1024x768 trilinear, blended, two-texture triangles of full-size index 3
 * need about 25 ms of drawing (640x480: 9.6 ms measured, 2.56x the pixels).
 * The fence wait ended at the 2D 20 ms deadline with MM48C60=07800000 (3D
 * unit busy, graphics engine idle), the CR66 pulse reset a working engine
 * and the record said engine_hang. A 3D stream wait is now bounded like
 * upstream bounds it (Linux savage_bci.c: 1 s per FIFO wait, 5 s per
 * event; X.Org WaitIdleEmpty4: MAXLOOP 0xffffff reads), by RENDER3D_WAIT_US; a real
 * hang is still contained after that bound. */
static uint64_t fence_started,fence_done_us;
static uint32_t fence_tag;
static bool fence_pending,fence_never;
static unsigned fence_resets,fence_index;
/* fx-t30 review F2: the runtime job's presenter yield, past WAIT_US of a
 * window's wait, in SLICE_US slices; and a FIFO that stays full for
 * fifo_stall_us after the first triangle (the window's waits share one
 * deadline: a stalled feed plus a dead fence end at 500 ms, not 800). */
static unsigned fence_yields;
static uint64_t fence_last_yield,fence_yield_gap_max,fence_stall_until,fifo_stall_us;
static __attribute__((unused)) void fence_yield(void *arg)
{
    CHECK(arg==&m);
    if (fence_yields && m.us-fence_last_yield>fence_yield_gap_max) fence_yield_gap_max=m.us-fence_last_yield;
    fence_last_yield=m.us; fence_yields++;
}
/* fx-t30 review H1: CR3F bit 3 pulses (the 3D engine reset), whether CR6F
 * bit 0 gated them (RE046-B p. 93) and was cleared again afterwards. */
static __attribute__((unused)) unsigned fence_resets3d,fence_cr6f_gated,fence_cr6f_left,fence_cr6f_dropped;
static bool fence_only3d; /* the hang ends only on the 3D reset */
/* Review: RE046-B p. 76/93: CR6F accepts a write only after A5h in CR39
 * (the hardware reads CR39 back with bit 3 set, as the activation log
 * shows A0h -> A8h); the mock drops the write otherwise, and a CR3F bit-3
 * pulse counts as a 3D reset only while CR6F bit 0 is set. */
static void fence_outb(void *ctx,uint16_t port,uint8_t value)
{
    if (port==0x3d4) fence_index=value;
    else if (port==0x3d5 && fence_index==0x66 && (value&2u)) fence_resets++;
    else if (port==0x3d5 && fence_index==0x3f && (value&8u)) { if (m.cr[0x6f]&1u) { fence_resets3d++; fence_cr6f_gated++; } }
    else if (port==0x3d5 && fence_index==0x6f) {
        if ((m.cr[0x39]&0xf7u)!=0xa5u) { fence_cr6f_dropped++; return; }
        fence_cr6f_left=value&1u;
    }
    model_port_write(ctx,port,value);
}
static void fence_write(void *ctx,uint32_t reg,uint32_t value)
{
    if (m.ddx_reprogramming || reg<SAVAGE_BCI || reg>=SAVAGE_BCI+128) {model_write(ctx,reg,value);return;}
    CHECK(reg>=SAVAGE_BCI && reg<SAVAGE_BCI+128 && !(reg&3));
    batch_words++;
    if (command_left) {
        if (!--command_left && fifo_stall_us && !fence_stall_until) fence_stall_until=m.us+fifo_stall_us;
        return;
    }
    if (value==0x80030008u || value==0x800300c8u) { command_left=value==0x80030008u ? 27 : 21; return; }
    if (value==0xc0030000u) { CHECK(!fence_wait); fence_wait=true; return; }
    CHECK(fence_wait && (value&0xffff0000u)==0x98000000u && (value&65535));
    fence_wait=false; fence_tag=value&65535; fence_started=m.us; fence_pending=true;
}
static uint32_t fence_read(void *ctx,uint32_t reg)
{
    if (fence_pending && !fence_never && m.us-fence_started>=fence_done_us) {
        fence_pending=false; m.reg[SAVAGE_EVENT_STATUS/4]=fence_tag;
    }
    /* The CR66 pulse ends a hung 3D unit (the img30 reset=ok outcome), or
     * only the CR3F bit-3 pulse does (fence_only3d: a 3D unit the 2D reset
     * leaves running, img29's 07c00000). */
    if (fence_pending && fence_never && (fence_only3d ? fence_resets3d : fence_resets)) { fence_pending=false; fence_never=false; }
    if (reg==SAVAGE_STATUS) {
        m.status_reads++;
        if (fence_stall_until && m.us<fence_stall_until) return 0x07800000u|32u; /* FIFO full */
        return fence_pending ? 0x07800000u : 0x07e00000u;
    }
    return model_read(ctx,reg);
}
static void img30_fence(uint64_t done_us,bool never)
{
    prepare(32); struct savage2d *s=&test_engine;
    batch_words=command_left=0; fence_wait=fence_ok=false;
    fence_pending=false; fence_never=never; fence_done_us=done_us; fence_tag=0; fence_resets=0;
    fence_yields=0; fence_yield_gap_max=0; fence_stall_until=0;
    fence_resets3d=fence_cr6f_gated=0; fence_cr6f_left=0; fence_cr6f_dropped=0;
    uint8_t cr39_before __attribute__((unused))=m.cr[0x39];
    m.exact_clock=true; m.reg[SAVAGE_EVENT_STATUS/4]=0x12a;
    s->io.write32=fence_write; s->io.read32=fence_read; s->io.write_port=fence_outb; s->render3d_qualified=true;
#ifndef FX_T30R_BEFORE
    s->stream_yield=fence_yield; s->stream_yield_arg=&m; /* a runtime job */
#endif
    static uint32_t words[56]; memset(words,0,sizeof(words));
    words[0]=words[28]=0x80030008u;
    uint64_t started=m.us; unsigned delays=m.delays;
    int e=savage2d_render3d_batch(s,words,56);
    CHECK(!command_left && !fence_wait && batch_words==58);
    if (!never) {
        /* Drawn in done_us: completed, no reset, no quarantine, the stream
         * record carries the real duration and the last status. */
        /* Behavioural checks, unguarded: they must fail on the fx-t29
         * sources (a hang at 20 ms, a CR66 pulse, -EIO). */
        CHECK(!e && !s->quarantined && s->active && s->cpu_safe && !s->render3d_hang && !s->event_pending);
        CHECK(!strcmp(s->stream.stage,"done") && s->stream.us>=done_us && s->stream.last_status==0x07e00000u);
        CHECK(s->event_status==0x12b && !fence_pending && !fence_resets);
        CHECK(m.us-started<done_us+2*POLL_US+WAIT_US);
        /* kstall: service peers from the first slice, including short waits.
         * An implementation that waits 20 ms before yielding must fail. */
        unsigned expected_yields=(unsigned)(done_us/SLICE_US);
        if (!(fence_yields+1>=expected_yields && fence_yields<=expected_yields+2 && fence_yield_gap_max<=SLICE_US+2*POLL_US))
            fprintf(stderr,"fence pacing: done_us=%llu yields=%u expected=%u max_gap_us=%llu bound_us=%u\n",
                (unsigned long long)done_us,fence_yields,expected_yields,
                (unsigned long long)fence_yield_gap_max,SLICE_US+2*POLL_US);
        CHECK(fence_yields+1>=expected_yields && fence_yields<=expected_yields+2 && fence_yield_gap_max<=SLICE_US+2*POLL_US);
        CHECK(T30R(s->stream.yields==fence_yields));
        printf("img30 1024x768 fence drawn in %llu us: completed, no engine_hang, %u presenter yields %s\n",
            (unsigned long long)done_us,fence_yields,failures ? "FAIL" : "PASS");
    } else {
        /* Never completed: contained after the 3D bound, not before it. */
        CHECK(e==-EIO && s->quarantined && s->render3d_hang && s->render3d_fault && s->render3d_reset==!fence_only3d && fence_resets==1);
        CHECK(s->hang_status==0x07800000u && !s->event_pending && s->cpu_safe==!fence_only3d);
        /* Recovery executes only SavageGEReset. A 3D-only lockup that
         * this upstream path cannot retire remains quarantined. */
        CHECK(!fence_resets3d && !fence_cr6f_gated && s->reset3d_done && !strcmp(s->reset3d_step,"upstream_ge_cr66"));
        CHECK(s->stream.us>=500000 && s->stream.us<500000+20*POLL_US);
        CHECK(m.us-started<=500000+410000+20*POLL_US); /* bound, 2D and 3D pulses, idle */
        CHECK(m.delays-delays<=100001+64+WAIT_POLLS+8);
        /* The hung wait services peers every slice from its start; detection
         * and the one upstream GE reset remain bounded. */
        CHECK(fence_yields>=500000/SLICE_US-1 && fence_yield_gap_max<=SLICE_US+2*POLL_US);
        printf("img30 fence never completes: engine_hang after the 3D bound (%llu us), reset proves idle, %u yields %s\n",
            (unsigned long long)s->stream.us,fence_yields,failures ? "FAIL" : "PASS");
    }
#ifndef FX_T30R_BEFORE
    s->stream_yield=0;
#endif
    finish();
}
/* fx-t30 review F2: a 300 ms FIFO stall while feeding the second triangle,
 * then a fence that never completes. Every wait of the window shares one
 * 500 ms deadline from the window start: the hang is declared at 500 ms
 * from the window start (b86cc0422 restarted 500 ms per wait: 800 ms). */
static void img30_shared(void)
{
    prepare(32); struct savage2d *s=&test_engine;
    batch_words=command_left=0; fence_wait=fence_ok=false;
    fence_pending=false; fence_never=true; fence_done_us=0; fence_tag=0; fence_resets=0;
    fence_yields=0; fence_yield_gap_max=0; fence_stall_until=0; fifo_stall_us=300000;
    m.exact_clock=true; m.reg[SAVAGE_EVENT_STATUS/4]=0x12a;
    s->io.write32=fence_write; s->io.read32=fence_read; s->io.write_port=fence_outb; s->render3d_qualified=true;
#ifndef FX_T30R_BEFORE
    s->stream_yield=fence_yield; s->stream_yield_arg=&m;
#endif
    static uint32_t words[56]; memset(words,0,sizeof(words));
    words[0]=words[28]=0x80030008u;
    uint64_t started=m.us;
    int e=savage2d_render3d_batch(s,words,56);
    CHECK(!command_left && !fence_wait && batch_words==58 && fence_stall_until && m.us>fence_stall_until);
    CHECK(e==-EIO && s->quarantined && s->render3d_hang && s->render3d_reset==!fence_only3d && fence_resets==1);
    CHECK(s->stream.us>=500000 && s->stream.us<500000+2*SLICE_US);
    CHECK(m.us-started<=500000+20000+2*20000+20000+2*SLICE_US);
    CHECK(fence_yields>=(500000-WAIT_US)/SLICE_US-2);
    printf("img30 shared window deadline: 300 ms FIFO stall + dead fence contained at %llu us (not 800 ms), %u yields %s\n",
        (unsigned long long)s->stream.us,fence_yields,failures ? "FAIL" : "PASS");
    fifo_stall_us=0;
#ifndef FX_T30R_BEFORE
    s->stream_yield=0;
#endif
    finish();
}
int main(void)
{
    for (unsigned i=0;i<7;i++) transport(i);
    for (unsigned i=0;i<6;i++) batch_transport(i);
    img29_stall();
    img29_reset_status(0x07c00000u,true);
    img29_reset_status(0x07400000u,false);
    img29_reset_status(0x07c00001u,false);
    img30_fence(24000,false);
    img30_fence(19995,false);
    img30_fence(60000,false);
    img30_fence(0,true);
    /* H1: a 3D unit the 2D reset leaves running is stopped by CR3F bit 3. */
    fence_only3d=true; img30_fence(0,true); fence_only3d=false;
    img30_shared();
    clear_completion(0,1702); clear_completion(0,4000);
    clear_completion(0,19995); clear_completion(0,20000); clear_completion(0,20005);
    /* fx-savprobe: busy for 25 ms and up to the 3D bound completes; past it, and never, is a contained hang. */
    clear_completion(0,25000); clear_completion(0,RENDER3D_WAIT_US-5); clear_completion(0,RENDER3D_WAIT_US+5000);
    for (unsigned i=1;i<=3;i++) clear_completion(i,1702);
    printf("shared 2D/3D FIFO, both-engine wait/event, 16-bit wrap, frozen clock, dead MMIO, quarantine and 2D return: %s\n",failures ? "FAIL" : "PASS");
    fflush(stdout);
    return failures ? 1 : 0;
}
