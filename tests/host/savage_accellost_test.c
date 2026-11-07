/* fx-accellost: production fbdev + Savage 2D driver + register model, replaying
 * T23 74f361b1. A shared-3D-owner quarantine of the 2D engine must hide the
 * hardware cursor before the desktop's software pointer; a refused full-screen
 * stop must not leave the session unaccelerated; only a proven-idle 3D-fault
 * quarantine earns a bounded re-run of the production activation and BCI
 * self-test, and a real 2D failure keeps a recorded quarantine. The shared 3D
 * owner's own stop policy is savage3d_owner_test.c (variants 7 and 23).
 * FX_ACCELLOST_BEFORE compiles this replay against the previous sources.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "savage_fullscreen_fixture.inc"
#ifdef FX_ACCELLOST_BEFORE
static const bool quarantine_block=false; /* no such latch before */
#endif
/* FX_T29_BEFORE: the img29 replay against the previous sources (no ge_idle
 * or last_raw fields); its behavioural checks must fail there. */
#ifdef FX_T29_BEFORE
#define T29(x) 1
#else
#define T29(x) (x)
#endif
static unsigned owner_calls;
static int owner_error;
int savage3d_owner_stop(struct savage2d *s)
{
    CHECK(s==&engine);
    owner_calls++;
    if (owner_error) return owner_error; /* the lost-device owner before fx-accellost */
    /* savage3d_owner.c, lost device: fx-t29 accepts the 3D-only containment
     * (vendor reset test met, job proven offscreen), claims kept quarantined. */
    bool contained3d=T29(s->quarantined && s->render3d_hang && !s->render3d_reset &&
        s->ge_idle && s->hang_offscreen && !s->event_pending);
#ifdef FX_T29_BEFORE
    contained3d=false;
#endif
    return (!s->cpu_safe && !contained3d) || s->event_pending ? -EIO : 0;
}
/* savage3d.c quarantine(), engine half. Before fx-accellost the 3D owner set
 * the flags itself and released the leases; the fallback is that code. */
static void quarantine3d(struct savage2d *s,bool locked)
{
    s->render3d_qualified=false;
#ifndef FX_ACCELLOST_BEFORE
    savage2d_render3d_fault(s,locked);
#else
    (void)locked; s->quarantined=true; s->active=false; s->reason="render3d_fault";
    if (s->io.fault) s->io.fault(s->io.ctx);
#endif
}
static int recover(const char *trigger)
{
#ifndef FX_ACCELLOST_BEFORE
    return fbdev_accel_recover(trigger);
#else
    (void)trigger; return -ENOSYS; /* no recovery existed */
#endif
}
static int cursor_request(unsigned op,uint32_t colour)
{
    struct ciuki_accel_request q=request(op); q.colour=colour;
    if (op==CIUKI_ACCEL_CURSOR_SET) { q.cursor_mask[0]=0xc0000000u; q.cursor_image[0]=0x40000000u; }
    return fbdev_accel_request(&q);
}
static unsigned caps(void)
{ struct ciuki_accel_request q=request(CIUKI_ACCEL_QUERY); int c=fbdev_accel_request(&q); return c>0 ? (unsigned)c : 0u; }
static void cursor_visible(void)
{
    prepare(32);
    CHECK(!cursor_request(CIUKI_ACCEL_CURSOR_SET,0xffffff) && !cursor_request(CIUKI_ACCEL_CURSOR_SHOW,1));
    CHECK((m.cr[0x45]&1) && caps()==3);
}
static void start(void)
{
    boot_fixture_accel(false);
#ifndef FX_ACCELLOST_BEFORE
    recoveries=0; recover_pending=false; quarantine_block=false; /* a fresh boot */
#endif
    m.async_parser=m.exact_clock=true; m.status_value=0x07e00000;
    fbdev_accel_schedule(&settings_vfs); run_accel_init();
    CHECK(acceleration==&engine.ops && engine.active && engine.cpu_safe && !engine.event_pending);
    owner_calls=0; owner_error=0; accel_count=0;
}
/* The production marker/start/self-test sequence once more (counts relative). */
static void run_reinit(void)
{
    CHECK(accel_marker_request==ACCEL_MARKER_BEGIN && accel_queued);
    marker_commits=0; /* the fixture's per-activation marker accounting */
    marker_thread_step(); CHECK(accel_marker_request==ACCEL_MARKER_INIT);
    marker_thread_step(); CHECK(accel_marker_request==ACCEL_MARKER_CLEAR);
    marker_thread_step();
    CHECK(!accel_queued && !accel_marker_pending(NULL) && !disk_size);
}
static void software_frame(void)
{
    struct fb_rect r={16,16,4,4};
    CHECK(!fbdev_fill(&r,0x123456)); /* desktop draws; unlock refresh and record run */
}
#ifndef FX_ACCELLOST_BEFORE
/* fx-t26 (T23 img26 BOOT1 lines 333-335, 423-424, 896, 1349): a SuperSavage
 * 3D command that never completes. The plain 2D fault used to quarantine
 * 2D for the whole boot ("recover ... refused reason=engine_fault" at every
 * mode change). Lead decision 2026-11-06: reset at once; a reset that proves
 * idle earns the bounded re-initialisation, one that cannot keeps the
 * desktop on the DIB path with a recorded refusal. The 3D words go to a
 * stand-in parser that never publishes the event (the 3D WAIT word is not
 * a 2D model command). */
static void hang_write3d(void *ctx,uint32_t offset,uint32_t value)
{
    if (offset<SAVAGE_BCI || offset>=SAVAGE_BCI+4*BCI_FIFO_WORDS) model_write(ctx,offset,value);
}
/* target: 0 unknown (no job hook), 1 proven offscreen 3D heap, 2 overlapping
 * the scanout. Lead decision 2026-11-06 for a lockup (both resets fail):
 * only a proven-offscreen job lets the CPU desktop draw again (X.Org savage
 * falls back to software after a lockup); 2D acceleration stays off. */
static void img26_hang(bool reset_ends_it,unsigned target)
{
    start();
    engine.render3d_qualified=true;
    m.clear_on_reset=reset_ends_it;
    uint32_t scanout=engine.fb->pitch*engine.fb->height;
    if (target==1) { engine.render3d_first=0x200000; engine.render3d_end=0x240000; }
    if (target==2) { engine.render3d_first=scanout-4096; engine.render3d_end=scanout+0x40000; }
    CHECK(engine.cursor_offset+4096<=0x200000 || engine.cursor_offset>=0x240000);
    engine.io.write32=hang_write3d; m.stuck=true;
    const uint32_t clear[]={0x4bcc8c00,0x00301000,0x11200280,0xff102030,0,0x01e00280};
    int e=savage2d_render3d_packet(&engine,clear,ARRAY_SIZE(clear));
    engine.io.write32=model_write;
    CHECK(e==-EIO && engine.quarantined && !engine.active && engine.render3d_hang && engine.render3d_fault);
    CHECK(engine.render3d_reset==reset_ends_it && engine.cpu_safe==reset_ends_it && !engine.event_pending);
    CHECK(!caps());
    unsigned tests=log_matches("bci_test result=ok");
    struct fb_rect r={16,16,4,4};
    /* The desktop's next draw runs the record, which schedules the recovery.
     * A reset that ended the hang proved idle: the CPU path draws at once.
     * One that did not leaves the unchanged rule (no CPU access beside an
     * engine write that may still be outstanding) until the stop's second
     * reset or a firmware mode set (review P1, lead decision pending). */
    /* This draw's record already runs the recovery; when the stop's second
     * reset fails too, the lockup is confirmed before the CPU path decides. */
    CHECK((fbdev_fill(&r,0x123456)==0)==(reset_ends_it || target==1));
    CHECK(engine.hang_offscreen==(target==1));
    if (reset_ends_it) {
        CHECK(log_matches("[accel] recover trigger=render3d_fault driver=s3savage result=scheduled")==1);
        run_reinit();
        CHECK(caps()==1 && engine.active && !engine.quarantined && !engine.render3d_hang &&
              log_matches("bci_test result=ok")==tests+1);
    } else {
        CHECK(log_matches("[accel] recover trigger=render3d_fault driver=s3savage result=refused reason=stop_refused")==1);
        CHECK(!caps() && !accel_queued && log_matches("stop_reset error=")>=1 && engine.lockup_confirmed);
        /* Both resets failed: one record; the CPU desktop draws only when the
         * hung job is proven offscreen, and nothing re-arms 2D this boot. */
        CHECK(log_matches("[accel] savage lockup cpu=")==1);
        CHECK(log_matches(target==1 ? "[accel] savage lockup cpu=software target=00200000-00240000" :
            "[accel] savage lockup cpu=blocked")==1);
        CHECK((fbdev_fill(&r,0x123456)==0)==(target==1));
        CHECK((fbdev_fill(&r,0x654321)==0)==(target==1) && !caps());
        CHECK(recover("refused_stop")!=0 && !caps() && !accel_queued);
        CHECK(log_matches("[accel] recover trigger=refused_stop driver=s3savage result=refused reason=lockup")==1);
        CHECK(log_matches("savage lockup cpu=")==1); /* still one record */
    }
    CHECK(!log_matches("reason=engine_fault"));
    finish();
    printf("img26 3D hang: CR66 reset %s, target %s, %s %s\n",reset_ends_it ? "proves idle" : "cannot end it",
        target==1 ? "offscreen" : target==2 ? "over the scanout" : "unknown",
        reset_ends_it ? "2D re-initialised with its self-test" : target==1 ?
        "CPU desktop drawing resumes, 2D off for the boot" : "CPU-safety rule kept, 2D off for the boot",
        failures ? "FAIL" : "PASS");
}
/* fx-t29 (T23 img29 BOOT.LOG 344-350, 459-466; directive fx-t29 item 1): a
 * 3D command whose completion is never proven; the CR66 reset leaves
 * MM48C60 at 07c00000 (bit 21 clear: graphics engine idle, FIFO empty, the
 * whole engine not idle). The old code charged it as a lockup: both resets
 * "failed", 2D acceleration off for the boot, every recovery refused. X.Org
 * SavageGEReset accepts that reset; the job was proven offscreen. Now the
 * CPU desktop draws, the bounded recovery re-initialises the engine, and
 * 2D acceleration returns exactly when the strict idle after the BCI
 * re-enable and the BCI self-test pass (clears); otherwise 2D stays off
 * with the CPU desktop and no lockup. */
/* mode 0: the BCI re-initialisation ends it (07e00000); 1: it stays at
 * 07c00000 (strict idle fails, containment kept); 2: the graphics engine is
 * busy again after the BCI re-enable (07400000: the fx-t26 lockup); 3: a
 * mode in which the hung job's range is visible before the re-activation
 * (fx-t29 review item 3: lockup, CPU blocked). The production fault path
 * runs throughout: io.fault is hw_fault (lease release) and register reads
 * go through the production window (fx-t29 review item 1). */
static void img29_hang(unsigned mode)
{
    start();
    m.production_fault=m.production_reads=true;
    engine.render3d_qualified=true;
    engine.render3d_first=0x200000; engine.render3d_end=0x240000; /* the 3D heap */
    m.clear_on_reset=true; m.status_value=0x07c00000u;
    m.bci_off_status=mode==0 ? 0x07e00000u : mode==2 ? 0x07400000u : 0;
    engine.io.write32=hang_write3d; m.stuck=true;
    const uint32_t draw[]={0x800300c8,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
    int e=savage2d_render3d_packet(&engine,draw,ARRAY_SIZE(draw));
    engine.io.write32=model_write;
    engine.render3d_first=engine.render3d_end=0; /* the 3D job withdrew its range */
    CHECK(e==-EIO && engine.quarantined && engine.render3d_hang && !engine.render3d_reset);
    CHECK(T29(engine.ge_idle && engine.last_raw==0x07c00000u) && engine.hang_offscreen && !engine.cpu_safe && !engine.event_pending);
    /* The failing wait's own read (this stuck model answers 0), not a
     * retained earlier completion's 07e00000 (fx-t29 review item 5). */
    CHECK(engine.hang_status==0);
    /* hw_fault ran: the port lease went back, the MMIO leases and the
     * register window stay with the driver while bit 21 is unproven. */
    CHECK(m.fault_count && port_claim<0 && registers && reg_claim>=0 &&
          binding_resources[reg_claim].state==RS_ACTIVE);
    CHECK(!caps());
    unsigned tests=log_matches("bci_test result=ok"), ready=log_matches("[accel] savage ready");
    struct fb_rect r={16,16,4,4};
    /* The CPU desktop draws (nothing queued can reach a visible pixel); the
     * record schedules the recovery instead of a refused stop and a lockup. */
    CHECK(!fbdev_fill(&r,0x123456));
    CHECK(log_matches("[accel] savage quarantined reason=")==1 && log_matches("owner=render3d")==1);
    CHECK(log_matches("[accel] recover trigger=render3d_fault driver=s3savage result=scheduled")==1);
    CHECK(!log_matches("savage lockup") && !engine.lockup_confirmed);
    /* The stop released the leases (registry release, no takeover). */
    CHECK(reg_claim<0 && !registers);
#ifndef FX_T29_FIRST /* the first fx-t29 commit had no saved hang range */
    if (mode==3) engine.hang_first=0; /* now inside this mode's scanout */
#endif
    if (!mode) run_reinit();
    else {
        /* The production marker sequence of a failed activation (STATUS:
         * the attempt is annotated, as for any activation that fails). */
        CHECK(accel_marker_request==ACCEL_MARKER_BEGIN && accel_queued);
        marker_commits=0;
        marker_thread_step(); CHECK(accel_marker_request==ACCEL_MARKER_INIT);
        marker_thread_step(); CHECK(accel_marker_request==ACCEL_MARKER_STATUS);
        marker_thread_step(); CHECK(!accel_queued);
    }
    if (!mode) {
        CHECK(caps()==1 && engine.active && !engine.quarantined && !engine.render3d_hang && T29(!engine.ge_idle));
        CHECK(log_matches("bci_test result=ok")==tests+1 && log_matches("[accel] savage ready")==ready+1);
        CHECK(log_matches("[accel] summary accelerated=1 driver=savage reason=none")>=1);
    } else if (mode==1) {
        /* The 2D engine's own strict idle after the BCI re-enable fails:
         * 2D stays off, the CPU desktop keeps drawing, still no lockup. */
        CHECK(!caps() && engine.quarantined && engine.render3d_hang && T29(engine.ge_idle));
        CHECK(log_matches("bci_test result=ok")==tests && !log_matches("savage lockup"));
        CHECK(!fbdev_fill(&r,0x654321));
    } else {
        /* The re-check fails: the fx-t26 lockup, one record, 2D off. */
        CHECK(!caps() && engine.lockup_confirmed && T29(!engine.ge_idle) && log_matches("savage lockup cpu=")==1);
        CHECK(log_matches(mode==2 ? "savage lockup cpu=software" : "savage lockup cpu=blocked")==1);
        CHECK((fbdev_fill(&r,0x654321)==0)==(mode==2));
    }
    CHECK(!log_matches("reason=engine_fault"));
    finish();
    static const char *const what[]={"re-initialised 2D with its self-test (ready, accelerated=1)",
        "refused by the strict idle, 2D off, CPU desktop, no lockup",
        "graphics engine busy after the BCI re-enable: fx-t26 lockup, CPU desktop",
        "target visible in the new mode: fx-t26 lockup, CPU blocked"};
    printf("img29 3D hang through hw_fault, reset leaves 07c00000: recovery %s %s\n",what[mode],
        failures ? "FAIL" : "PASS");
}
/* fx-selftest2: the self-test's view (fbdev_selftest, display_driver.evidence). */
static struct fbdev_selftest view(bool read_cursor)
{
    struct fbdev_selftest v; CHECK(!fbdev_selftest(&v,read_cursor)); return v;
}
static void selftest_view(void)
{
    /* The T23 order with the lost-device owner refusing every stop. A 3D
     * fault without the presenter owes the hide: the read-back sees the
     * frozen copy, enabled beside a software pointer (no cursor capability). */
    start(); m.cr[0x45]|=1;
    struct fbdev_selftest before=view(false);
    CHECK(before.driver_evidence && before.accelerated && (before.capabilities&1u) && before.cursor==-ENODEV);
    owner_error=-EIO;
    quarantine3d(&engine,false);
    struct fbdev_selftest v=view(true);
    CHECK(v.cursor==1 && !(v.capabilities&2u) && (m.cr[0x45]&1) && m.cr[0x38]==0x48 && m.cr[0x39]==0xa0);
    /* The desktop's hide takes the owed one. */
    CHECK(!cursor_request(CIUKI_ACCEL_CURSOR_SHOW,0));
    software_frame(); /* the record's recovery meets the refusing owner */
    v=view(true);
    CHECK(v.cursor==0 && !(m.cr[0x45]&1));
    /* A mode change in progress keeps the read-back out. */
    changing=true; v=view(true); changing=false;
    CHECK(v.cursor==-EBUSY);
    v=view(true);
    CHECK(v.quarantine_latches==before.quarantine_latches+1 && v.blocked && v.quarantine_block && !v.capabilities);
    CHECK(v.recover_refused>before.recover_refused && !strcmp(v.last_recover_why,"stop_refused") &&
          !strcmp(v.last_recover_trigger,"render3d_fault") && v.last_recover_error);
    /* A mode set: the refused stop is abandoned (continuation=abandon). */
    CHECK(fbdev_change_begin()!=-EIO);
    v=view(true);
    CHECK(v.stop_abandoned==before.stop_abandoned+1 && v.stop_failures==before.stop_failures+1 &&
          v.last_stop_error==-EIO && !v.accelerated && v.blocks>before.blocks);
    /* The abandon freed the VGA port lease: the read-back claims the colour
     * ports for the read alone, sets the extension keys and restores them. */
    if (!changing) {
        unsigned claims=binding_claims; m.cr[0x38]=0x68; m.cr[0x39]=0xa8; m.cr[0x45]|=1;
        CHECK(port_claim<0);
        v=view(true);
        CHECK(v.cursor==1 && binding_claims==claims+1 && port_claim<0 && binding_resources[1].state==RS_RELEASED);
        CHECK(m.cr[0x38]==0x68 && m.cr[0x39]==0xa8);
        binding_port_conflict=true; v=view(true); binding_port_conflict=false;
        CHECK(v.cursor==-EBUSY && port_claim<0);   /* another owner keeps the ports */
    } else CHECK(!"the abandoned change is still in progress");
    finish();
    /* A stop that cannot prove idle resets the engine first (stop_reset). */
    start();
    unsigned resets=view(false).stop_resets;
    m.stuck=true; quarantine3d(&engine,false);
    CHECK(recover("refused_stop")!=0);
    v=view(false);
    CHECK(v.stop_resets==resets+1 && v.stop_reset_error && v.recover_refused>=1);
    finish();
    printf("Self-test evidence: cursor read-back of the owed hide, abandon, stop reset and recovery counters %s\n",
        failures ? "FAIL" : "PASS");
}
#endif
int main(void)
{
    /* 1. Pointer ownership. An entered 3D job's fault (presenter held): the
     * cursor is hidden at once; the desktop's later hide request succeeds. */
    cursor_visible();
    unsigned faults=m.fault_count;
    quarantine3d(&test_engine,true);
    CHECK(!(m.cr[0x45]&1) && test_engine.quarantined && caps()==0 && m.fault_count==faults+1);
    CHECK(!cursor_request(CIUKI_ACCEL_CURSOR_SHOW,0) && !(m.cr[0x45]&1));
    finish();
    /* A fault without the presenter must not write the CRTC pair; the hide
     * is owed and taken by the desktop's request before its software pointer
     * (before fx-accellost: EOPNOTSUPP and a frozen visible cursor). */
    cursor_visible();
    faults=m.fault_count;
    quarantine3d(&test_engine,false);
    CHECK(caps()==0 && test_engine.quarantined);
    CHECK(!cursor_request(CIUKI_ACCEL_CURSOR_SHOW,0) && !(m.cr[0x45]&1) && m.fault_count==faults+1);
    CHECK(!cursor_request(CIUKI_ACCEL_CURSOR_SHOW,0) && m.fault_count==faults+1); /* once */
    finish();
    /* A lease or grant takes the owed hide too (display_present, grants). */
    cursor_visible();
    quarantine3d(&test_engine,false);
    fbdev_cursor_hide();
    CHECK(!(m.cr[0x45]&1));
    finish();
    printf("Savage 3D-fault pointer ownership: locked hide, owed hide on the desktop request and lease %s\n",
        failures ? "FAIL" : "PASS");

    /* 2. T23 order: the runtime 3D probe faults inside its entered job and
     * the lost-device owner of the T23 image refuses every stop with EIO. */
    start();
    owner_error=-EIO; /* the lost-device owner before fx-accellost */
    quarantine3d(&engine,true);
    CHECK(engine.quarantined && !(m.cr[0x45]&1));
    software_frame(); /* the record's recovery meets the refusing owner */
    CHECK(!caps() && log_matches("savage quarantined reason=render3d_fault phase=draw")==1);
    CHECK(log_matches("[accel] recover trigger=render3d_fault driver=s3savage result=refused reason=stop_refused error=-5")==1);
    /* The Warcraft II revoke: an EIO stop no longer fails every later mode
     * set (3 h of framebuffer-begin EIO on the T23). The accelerator is
     * abandoned, recorded, and its VGA port lease is free for the firmware
     * path. This fixture has no framebuffer quiesce; display_test.c replays
     * the complete full screen and the Win32 274/273 leases. */
    CHECK(fbdev_change_begin()!=-EIO && log_matches("stop_step=render3d-owner error=-5")>=1 && owner_calls>=1);
    CHECK(!acceleration && accel_blocked && !quarantine_block && binding_resources[1].state==RS_RELEASED);
    finish();
    /* A busy owner (a GL consumer mid-job) still refuses the revoke; when
     * the window resumes, the fixed owner's proven-idle stop is accepted and
     * the production activation and its BCI self-test run again. */
    start();
    const uint8_t firmware50=engine.saved50; const uint32_t firmware_gbd=engine.saved_gbd[1];
    owner_error=-EBUSY;
    quarantine3d(&engine,true);
    CHECK(fbdev_change_begin()==-EBUSY && acceleration==&engine.ops && (!accel_blocked || quarantine_block));
    owner_error=0;
    unsigned tests=log_matches("bci_test result=ok"), ready=log_matches("[accel] savage ready");
    CHECK(!recover("refused_stop"));
    CHECK(log_matches("[accel] recover trigger=refused_stop driver=s3savage result=scheduled reason=render3d_fault")==1);
    run_reinit();
    CHECK(acceleration==&engine.ops && engine.active && !engine.quarantined && caps()==1);
    CHECK(log_matches("bci_test result=ok")==tests+1 && log_matches("[accel] savage ready")==ready+1);
    /* The re-run read the driver's own CR50/GBD; the next stop restores firmware's. */
    CHECK(m.cr[0x50]!=firmware50 && engine.saved50==firmware50 && engine.saved_gbd[1]==firmware_gbd);
    CHECK(log_matches("[accel] savage quarantined reason=render3d_fault phase=draw")==1 &&
          log_matches("[accel] summary accelerated=1 driver=savage reason=none")==1);
    software_frame(); CHECK(caps()==1 && !accel_blocked); /* no stale quarantine latch or record */
    CHECK(log_matches("[accel] savage quarantined")==1 && log_matches("[accel] summary accelerated=0")==1 &&
          log_matches("[accel] summary accelerated=1 driver=savage reason=none used=0")==1);
    printf("T23 stop after a 3D fault: EIO owner abandoned with its port lease freed, busy owner refused, window recovery re-ran init and BCI self-test %s\n",
        failures ? "FAIL" : "PASS");

    /* 3. The record trigger: the next desktop draw after the fault recovers
     * without any full-screen attempt (budget: two per boot). */
    quarantine3d(&engine,true);
    tests=log_matches("bci_test result=ok");
    software_frame();
    CHECK(log_matches("[accel] recover trigger=render3d_fault driver=s3savage result=scheduled")==1);
    run_reinit();
    CHECK(caps()==1 && log_matches("bci_test result=ok")==tests+1);
    quarantine3d(&engine,true);
    software_frame();
    CHECK(log_matches("[accel] recover trigger=render3d_fault driver=s3savage result=refused reason=budget")==1);
    CHECK(!caps() && !accel_queued && accel_blocked);
    finish();
    printf("Savage record recovery: re-run after a 3D fault, third fault refused by the per-boot budget %s\n",
        failures ? "FAIL" : "PASS");

    /* 4. A mode change re-initialises a 3D-faulted engine (Windows 98 model):
     * the accelerator half of fbdev_change_begin, then fbdev_change_end. The
     * fault without the presenter writes no CRTC pair; the stop takes the
     * owed cursor hide and restores the registers after its idle proof. */
    for (unsigned locked=0;locked<2;locked++) {
        start(); m.cr[0x45]|=1;
        quarantine3d(&engine,locked); /* no display call before the switch */
        CHECK(engine.quarantined && !engine.active && ((m.cr[0x45]&1u)==0)==(locked!=0));
        CHECK(!acceleration->stop(acceleration->ctx) && !(m.cr[0x45]&1));
        acceleration=NULL; changing=true;
        fbdev_change_end();
        CHECK(log_matches("[accel] recover trigger=mode_change driver=s3savage result=scheduled reason=render3d_fault")==1);
        run_reinit();
        CHECK(caps()==1 && engine.active && !engine.quarantined && !accel_blocked);
        finish();
    }
    printf("Savage mode change after a 3D fault: owed or immediate hide, re-initialised at fbdev_change_end %s\n",
        failures ? "FAIL" : "PASS");

    /* 5. Real failures stay recorded quarantines. A 3D fault on an engine
     * that never proves idle is refused at its stop; a 2D drawing fault is
     * never recoverable. */
    start();
    m.stuck=true; quarantine3d(&engine,false);
    CHECK(recover("refused_stop")!=0 && !caps() && !accel_queued);
    CHECK(log_matches("stop_reset error=-5")>=1 && log_matches("stop_step=engine-idle")>=1 &&
          log_matches("[accel] recover trigger=refused_stop driver=s3savage result=refused reason=stop_refused")==1);
    finish();
    start();
    engine.reason="idle_timeout"; (void)fault(&engine); /* a 2D fault, proven idle afterwards */
    CHECK(recover("refused_stop")!=0 && !caps() && !accel_queued);
    CHECK(log_matches("[accel] recover trigger=refused_stop driver=s3savage result=refused reason=engine_fault")==1);
    finish();
    printf("Savage recovery refusals: unproven idle and 2D faults keep recorded quarantines %s\n",
        failures ? "FAIL" : "PASS");
#ifndef FX_ACCELLOST_BEFORE
    selftest_view();
    img26_hang(true,1);
    img26_hang(false,0);
    img26_hang(false,1);
    img26_hang(false,2);
    for (unsigned mode=0;mode<4;mode++) img29_hang(mode);
#endif
    return failures ? 1 : 0;
}
