/* fx-savprobe: the qualification on the merged tree's model with the timing
 * of the trial machine's upd13d records (boots 116 and 117: every probe
 * ended -110 with the engine idle, the event counter advanced and the drawn
 * and copied pixels right). Paced like the production worker (checkpoint
 * between windows, the desktop presenting at each one). Time taken beside a
 * completed CPU window or between two completed commands is not a device
 * fault; an engine that is still drawing after 20 ms is working; an engine
 * that never completes and a bus that does not answer are still refused. */
enum {
    SAVPROBE_GUARD_LATE=1,   /* one guard window of 128 reads takes 1100 us */
    SAVPROBE_ALIAS_LATE,     /* one aperture window takes 4551 us (boot 116 step 8) */
    SAVPROBE_COMMAND_GAP,    /* 25 ms pass after a completed clear, engine idle (boot 116 phase=3) */
    SAVPROBE_ENGINE_BUSY,    /* each clear keeps the engine busy 25 ms, then completes */
    SAVPROBE_ENGINE_STUCK,   /* a clear never completes */
    SAVPROBE_BUS_STOPPED,    /* one guard window takes a whole phase allowance */
};
static uint32_t savprobe_read3d(void *ctx,uint32_t reg)
{
    if (clear_busy_until3d && reg==SAVAGE_STATUS) {
        if (m.us<clear_busy_until3d) { m.status_reads++; return 0x07400000; }
        m.reg[SAVAGE_EVENT_STATUS/4]=clear_event3d;
        clear_event3d=0; clear_busy_until3d=0;
    }
    return read_t23_3d(ctx,reg);
}
static void savprobe_arm3d(void)
{
    test_engine.io.read32=savprobe_read3d;
    clear_busy_count3d=0; clear_busy_until3d=0; clear_event3d=0;
    switch (savprobe_case3d) {
    case SAVPROBE_GUARD_LATE: guard_stall_us3d=1100; break;
    case SAVPROBE_ALIAS_LATE: read_stall_us3d=4551; break;
    case SAVPROBE_COMMAND_GAP: savprobe_gap_us3d=25000; break;
    case SAVPROBE_ENGINE_BUSY: clear_busy_us3d=25000; break;
    case SAVPROBE_ENGINE_STUCK: clear_hang3d=true; break;
    case SAVPROBE_BUS_STOPPED: guard_stall_us3d=SAVAGE3D_PROBE_PHASE_US+1000; break;
    }
}
static void savprobe_check3d(int e)
{
    static const char *const name[]={"","guard-window-late","aperture-window-late","command-gap","engine-busy-25ms",
        "engine-stuck","bus-stopped"};
    bool pass=savprobe_case3d<=SAVPROBE_ENGINE_BUSY;
    if ((e==0)!=pass) fprintf(stderr,"savprobe case=%s error=%d phase=%u late=%u max_us=%llu\n",name[savprobe_case3d],e,
        gpu3d.failed_phase,gpu3d.late_windows,(unsigned long long)gpu3d.late_window_us);
    CHECK((e==0)==pass && gpu3d.qualified==pass && !locks && !drawing && !accel_inflight);
    CHECK(!guard_stall_us3d && !read_stall_us3d && !savprobe_gap_us3d && !clear_hang3d);
    if (pass) {
        CHECK(draw3d==3 && copy3d==3 && !gpu3d.lost && !gpu3d.refused && !gpu3d.failed_phase);
        CHECK(test_engine.active && !test_engine.quarantined && test_engine.cpu_safe && !test_engine.event_pending &&
            !test_engine.render3d_hang);
        CHECK(!m.reg[0x48c40/4] && m.reg[0x48c24/4]==firmware_power3d);
        for (unsigned i=0;i<3;i++) CHECK(gpu3d.evidence.results[i].valid && !gpu3d.evidence.results[i].failures);
    }
    switch (savprobe_case3d) {
    case SAVPROBE_GUARD_LATE: CHECK(gpu3d.late_windows==1 && gpu3d.late_window_us>=1100 && gpu3d.late_window_us<1200); break;
    case SAVPROBE_ALIAS_LATE: CHECK(gpu3d.late_windows==1 && gpu3d.late_window_us>=4551 && gpu3d.late_window_us<4700); break;
    case SAVPROBE_COMMAND_GAP: CHECK(!gpu3d.late_windows); break;
    case SAVPROBE_ENGINE_BUSY: CHECK(clear_busy_count3d>=2 && !clear_busy_until3d && !gpu3d.late_windows); break;
    case SAVPROBE_ENGINE_STUCK:
        /* The 3D wait's own bound and the CR66 reset, as before the fix. */
        CHECK(e==-EIO && test_engine.render3d_hang && test_engine.render3d_fault && test_engine.quarantined && !draw3d);
        break;
    case SAVPROBE_BUS_STOPPED:
        CHECK(e==-ETIMEDOUT && gpu3d.late_windows==1 && gpu3d.late_window_us>=SAVAGE3D_PROBE_PHASE_US);
        CHECK(gpu3d.window_refused);   /* fx-savprobe3: the owner treats it as a phase overrun (contention) */
        CHECK(!gpu3d.lost && test_engine.active && !test_engine.quarantined && test_engine.cpu_safe);
        break;
    }
    printf("fx-savprobe case=%s result=%d qualified=%u late_windows=%u max_us=%llu draws=%u copies=%u %s\n",
        name[savprobe_case3d],e,gpu3d.qualified,gpu3d.late_windows,(unsigned long long)gpu3d.late_window_us,draw3d,copy3d,
        failures ? "FAIL" : "PASS");
    clear_busy_us3d=0; clear_hang3d=false; guard_stall_us3d=read_stall_us3d=savprobe_gap_us3d=0;
    clear_busy_until3d=0; clear_event3d=0;
}
