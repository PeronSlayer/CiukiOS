/* fx-war2cur: Warcraft II's pointer moved in steps (upd12r). Production
 * INT33 state, DPMI 0303h callback continuation, full-screen input filter,
 * VBE bank window, full-screen poll and copy flush; only the display device
 * and the scheduler's choice are modelled. Research and the trial figures:
 * docs/validation/fx-war2cur.md. SPDX-License-Identifier: GPL-2.0-only */

/* The display worker (core/display.c) is not linked into this harness:
 * dosvm_fullscreen.c references it weakly. */
static struct task war2cur_worker;
static bool war2cur_worker_on;
struct task *display_worker_task(void) { return war2cur_worker_on ? &war2cur_worker : 0; }

/* mouse_callback_finish up to the checked INT FD return, where the motion
 * that arrived while the handler ran is dispatched at once: the VM is back
 * at the extender's real-mode callback with the next call's registers. */
static void war2cur_finish_into_next(struct dosvm *v, unsigned x, unsigned y, uint16_t cbcs, uint16_t cbip)
{
    uint32_t at = (DATA_SEG << 4) + 0x300;
    uint8_t s[0x32]; CHECK(!dosvm_read(v, at, s, sizeof(s)));
    uint16_t ret[2];
    CHECK(!dosvm_read(v, seg_base(v, (uint16_t)cur.tf.ds) + cur.tf.esi, ret, sizeof(ret)));
    CHECK((vm_u32(s + 0x1C) & 1) && vm_u16(s + 0x18) == x && vm_u16(s + 0x14) == y);
    vm_w16(s + 0x2A, ret[0]); vm_w16(s + 0x2C, ret[1]); vm_w16(s + 0x2E, vm_u16(s + 0x2E) + 4);
    CHECK(!dosvm_write(v, at, s, sizeof(s)));
    pm_iret(v); at_stub(v, DPMI_PM_CBRET);
    CHECK(!in_pm() && cur.tf.eip == DOSVM_MOUSE_RETURN && v->mouse.active);
    step(v, 13, 0);   /* INT FD: checked return, then the pending call */
    CHECK(!in_pm() && v->mouse.active && v->mouse.callback_pm && cur.tf.cs == cbcs && cur.tf.eip == cbip);
}
static char mouse_row[256];
static void mouse_row_capture(const char *wire)
{ if (strstr(wire, "group=vm_perf_mouse ")) strcpy(mouse_row, wire); }

/* 1. Delivery rate through the real DOS/4GW-style path: INT33 0Ch with mask
 *    1Fh at a DPMI 0303h real-mode callback (the trial's F000:1104), War2's
 *    0..1278 x 0..479 range, a 125 Hz full-screen report stream (USB: X and
 *    Y of one report back to back). Every report gets its own handler call
 *    at the next eligible exit; the record states in=out, merged=0, the
 *    8 ms cadence in both histograms. Then the bursts the record must show:
 *    reports while the handler runs fold into its next call, and a 30 ms
 *    virtual-IF-clear section delays the call by 30 ms. */
static void test_war2cur_rate(bool bits32)
{
    uint64_t rate = g_tsc_per_ms, tsc = fake_tsc;
    g_tsc_per_ms = 1000000; fake_tsc = 1ull << 40;
    const uint64_t ms = g_tsc_per_ms, us = ms / 1000;
    struct dosvm *v = dpmi_vm(true);
    v86_start(); enter(v, bits32);
    uint16_t code = cur.tf.cs, data = cur.tf.ds;
    mouse_int33_pm(v, data, 0, 0, 0, 0, 0);
    v->vbe_mode = 0x101;
    mouse_int33_pm(v, data, 7, 0, 0, 1278, 0);
    mouse_int33_pm(v, data, 8, 0, 0, 479, 0);
    mouse_int33_pm(v, data, 0xF, 0, 8, 8, 0);   /* one mickey: one unit on each axis */
    mouse_int33_pm(v, data, 4, 0, 100, 100, 0);
    cur.tf.ds = code; cur.tf.esi = 0x600; cur.tf.es = data; cur.tf.edi = 0x300;
    int31(v, 0x303); CHECK(!cf());
    uint16_t cbcs = cur.tf.ecx, cbip = cur.tf.edx;
    mouse_int33_pm(v, data, 0xC, 0, 0x1F, cbip, cbcs);
    CHECK(dosvm_input_focus(v->info.key, true));
    v->monitor.pic[0].imr = v->monitor.pic[1].imr = 0xFF; /* no virtual IRQ besides the mouse */
    fullscreen_owner = v;
    memset(&v->cad, 0, sizeof(v->cad));
    v->perf.report_tick = g_ticks; mouse_row[0] = 0;
    unsigned x = 100, y = 100;
    for (unsigned i = 0; i < 125; i++) {
        fake_tsc += 8 * ms - 150 * us;
        CHECK(dosvm_fullscreen_input(INPUT_REL, INPUT_X, 3));
        fake_tsc += 20 * us;                     /* the same report's Y record */
        CHECK(dosvm_fullscreen_input(INPUT_REL, INPUT_Y, 2));
        x += 3; y += 2;
        fake_tsc += 30 * us;                     /* the VM's next exit */
        CHECK(dosvm_deliver_irq(v, &cur) == 1);
        step(v, 13, 0);                          /* DPMI real callback stub -> PM handler */
        fake_tsc += 100 * us;                    /* the handler's work */
        mouse_callback_finish(v, code, data, x, y);
    }
    g_ticks += DOSVM_PERF_INTERVAL; dosvm_perf_report(v);
    printf("fx-war2cur 125 Hz stream (%s): %s\n", bits32 ? "PM32" : "PM16", strstr(mouse_row, "group="));
    CHECK(strstr(mouse_row, " in=125 merged=0 out=125 polls=0 lat_us=50/50 cb_us=100 hin=0,124,0,0,0 hout=0,124,0,0,0"));
    /* Reports while the handler runs: the first makes the next call
     * pending, the second and third fold into it (merged=2); the call
     * waits for the handler's return (latency 16.1 ms). */
    mouse_row[0] = 0;
    fake_tsc += 8 * ms;
    CHECK(dosvm_fullscreen_input(INPUT_REL, INPUT_X, 1));
    CHECK(dosvm_deliver_irq(v, &cur) == 1); x += 1;
    step(v, 13, 0);
    for (unsigned i = 0; i < 3; i++) {
        fake_tsc += 8 * ms;
        CHECK(dosvm_fullscreen_input(INPUT_REL, INPUT_X, 1));
        CHECK(!dosvm_mouse_dispatch(v, &cur));   /* no nested call while active */
    }
    fake_tsc += 100 * us;
    war2cur_finish_into_next(v, x, y, cbcs, cbip); x += 3;
    step(v, 13, 0); mouse_callback_finish(v, code, data, x, y);
    /* A 30 ms virtual-IF-clear section: the report waits for STI. */
    fake_tsc += 8 * ms;
    CHECK(dosvm_fullscreen_input(INPUT_REL, INPUT_Y, 1)); y += 1;
    v->monitor.vif = false; CHECK(!dosvm_mouse_dispatch(v, &cur));
    fake_tsc += 30 * ms;
    v->monitor.vif = true; CHECK(dosvm_deliver_irq(v, &cur) == 1);
    step(v, 13, 0); mouse_callback_finish(v, code, data, x, y);
    g_ticks += DOSVM_PERF_INTERVAL; dosvm_perf_report(v);
    printf("fx-war2cur bursts (%s): %s\n", bits32 ? "PM32" : "PM16", strstr(mouse_row, "group="));
    CHECK(strstr(mouse_row, " in=5 merged=2 out=3 polls=0 lat_us=15366/30000 cb_us=24100 hin=0,5,0,0,0 hout=0,1,0,2,0"));
    fullscreen_owner = NULL;
    cur.tf.ecx = cbcs; cur.tf.edx = cbip; int31(v, 0x304); CHECK(!cf());
    v->vbe_mode = 0;
    destroy(v, true); empty();
    g_tsc_per_ms = rate; fake_tsc = tsc;
}

/* 2. The copy transport's presenter turn, in Warcraft II's own full screen:
 *    the T23 replay's 13h entry, 4F02h 101h without D14 (bank window, no
 *    LFB lease), the bank-2 title stores, Alt+Enter, the first frame. Then
 *    one simulated second at 1 ms ticks: a 125 Hz report stream moves the
 *    pointer along row 250 (bank 2); one millisecond after each report the
 *    game stores its pointer at the new position through the bank window
 *    (as its handler or main loop would); the modelled scheduler runs the
 *    display worker's poll whenever dosvm_task_present names it. Every
 *    pointer position reaches the panel (fs_linear) within FS_SCANOUT_MS of
 *    its store, and the worker copies once per FS_SCANOUT_MS, never while
 *    a guest IRQ or mouse handler is pending or running. */
static void test_war2cur_scanout(void)
{
    bool available = fs_vbe_available;
    window_fixtures(); fs_vbe_available = true; fs_direct_available = false;
    (void)dosvm_fullscreen_input(INPUT_RESYNC, 0, 0);
    struct dosvm *v = fx27_vm(false);
    struct dosvm_key key = dosvm_key(v); v->owner_pid = 10; fs_expected_owner = v;
    CHECK(dosvm_input_focus(key, true)); v->fullscreen_parked = true;
    war2_alt_enter(); dosvm_fullscreen_poll();
    v->fullscreen_parked = false;
    CHECK(v->fullscreen && fs_display && !fullscreen_linear);
    war2cur_worker_on = true;
    CHECK(!dosvm_fullscreen_presenter(v) && !dosvm_task_present()); /* a VGA full screen has no copy */
    struct v86_frame f = vf(0x4F02, 0x0101, 0, 0);
    CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F && v->vbe_mode == 0x101 && !v->vbe_linear);
    v->fullscreen_parked = true; CHECK(!dosvm_fullscreen_leave(key, false));
    CHECK(v->video_direct == VIDEO_BANK || dosvm_vga_retry(v, 0xA0000, 0x30000, false));
    f = vf(0x4F05, 0, 0, 2); CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F);
    vbe_window_maps(v, 2); vbe_window_store(v, 0x200, 0x22);
    war2_alt_enter(); dosvm_fullscreen_poll();
    v->fullscreen_parked = false;
    CHECK(v->fullscreen && fs_display && fullscreen_linear && !v->vbe_direct.pages && !fullscreen_frame_seen);
    CHECK(!dosvm_fullscreen_presenter(v));       /* no steady state before the first frame */
    CHECK(dosvm_vga_retry(v, 0xA0000, 0x30000, false)); vbe_window_maps(v, 2);
    vbe_window_store(v, 0x300, 0x23); dosvm_fullscreen_poll();
    CHECK(fullscreen_frame_seen && fs_linear[2 * 65536 + 0x300] == 0x23);
    /* The flush just ran: not due. FS_SCANOUT_MS later: the worker. */
    CHECK(!dosvm_fullscreen_presenter(v) && !dosvm_task_present());
    g_ticks += FS_SCANOUT_MS;
    CHECK(dosvm_fullscreen_presenter(v) == &war2cur_worker && dosvm_task_present() == &war2cur_worker);
    /* Guest handler work first: a mouse report the VM has made pending, a
     * handler running, a requested or in-service IRQ. */
    v->mouse.mask = 0x1F; v->mouse.pending_mask = 1; CHECK(!dosvm_task_present());
    v->mouse.pending_mask = 0; v->mouse.active = true; CHECK(!dosvm_task_present());
    v->mouse.active = false; v->monitor.pic[0].isr = 1; CHECK(!dosvm_task_present());
    v->monitor.pic[0].isr = 0; CHECK(dosvm_task_present() == &war2cur_worker);
    /* A transaction, another pin holder, a lease without a copy view, a
     * suspended or unfocused owner: no turn. The worker's own pin keeps it. */
    v->fullscreen_hold = true; CHECK(!dosvm_fullscreen_presenter(v)); v->fullscreen_hold = false;
    fullscreen_return = true; CHECK(!dosvm_fullscreen_presenter(v)); fullscreen_return = false;
    static struct task other;
    fullscreen_busy = true; fullscreen_service_task = &other; CHECK(!dosvm_fullscreen_presenter(v));
    fullscreen_service_task = &war2cur_worker; CHECK(dosvm_fullscreen_presenter(v) == &war2cur_worker);
    fullscreen_busy = false;
    v->vbe_direct.pages = 75; CHECK(!dosvm_fullscreen_presenter(v));
    v->vbe_copy_scanout = true; CHECK(dosvm_fullscreen_presenter(v) == &war2cur_worker);
    v->vbe_copy_scanout = false; v->vbe_direct.pages = 0;
    v->fullscreen_suspended = true; CHECK(!dosvm_fullscreen_presenter(v)); v->fullscreen_suspended = false;
    CHECK(dosvm_input_focus(key, false)); CHECK(!dosvm_task_present());
    CHECK(dosvm_input_focus(key, true)); v->mouse.mask = 0;
    war2cur_worker_on = false; CHECK(!dosvm_fullscreen_presenter(v)); war2cur_worker_on = true;
    /* One second of play. The pointer: War2's virtual columns 0..1278
     * (two per pixel) on row 250, bank 2 (offsets 131072..196607). */
    v->mouse.min_x = 0; v->mouse.max_x = 1278; v->mouse.min_y = 0; v->mouse.max_y = 479;
    v->mouse.ratio_x = v->mouse.ratio_y = 8; v->mouse.x = 200; v->mouse.y = 250;
    unsigned flushes = 0, gap_max = 0, latency_max = 0, last_flush = 0, pending = 0, stored_at = 0;
    unsigned stored_offset = 0, drawn = 0, shown = 0;
    uint8_t mark = 0x40;
    uint64_t begin = g_ticks;
    for (unsigned t = 1; t <= 1000; t++) {
        g_ticks = begin + t;
        if (t % 8 == 0) {                          /* a 125 Hz report */
            CHECK(dosvm_fullscreen_input(INPUT_REL, INPUT_X, 4));
            CHECK(dosvm_fullscreen_input(INPUT_REL, INPUT_Y, 0));
            pending = t + 1;
        }
        if (pending == t) {                        /* the game draws its pointer */
            unsigned offset = 250u * 640u + (unsigned)v->mouse.x / 2u - 2u * 65536u;
            CHECK(offset < 65536);
            vbe_window_store(v, offset, ++mark);
            stored_offset = offset; stored_at = t; drawn++;
        }
        if (dosvm_task_present() == &war2cur_worker) {
            dosvm_fullscreen_poll();
            if (flushes && t - last_flush > gap_max) gap_max = t - last_flush;
            last_flush = t; flushes++;
            if (stored_at && fs_linear[2 * 65536 + stored_offset] == mark) {
                if (t - stored_at > latency_max) latency_max = t - stored_at;
                stored_at = 0; shown++;
            }
        }
    }
    printf("fx-war2cur War2 101h full screen, 1 s at 125 Hz: flushes=%u gap_max_ms=%u pointer stores=%u shown=%u store_to_panel_max_ms=%u\n",
           flushes, gap_max, drawn, shown, latency_max);
    CHECK(flushes == 1000 / FS_SCANOUT_MS && gap_max == FS_SCANOUT_MS);
    CHECK(drawn == 124 && shown >= 95 && latency_max < FS_SCANOUT_MS); /* the report at 1000 ms draws after the second */
    /* The last store reaches the panel at the next turn, FS_SCANOUT_MS
     * after the previous flush at the latest. */
    unsigned waited = 0;
    while (dosvm_task_present() != &war2cur_worker && waited < FS_SCANOUT_MS) { g_ticks++; waited++; }
    CHECK(dosvm_task_present() == &war2cur_worker); dosvm_fullscreen_poll();
    CHECK(v->fullscreen && fs_display && !fullscreen_return && fs_linear[2 * 65536 + stored_offset] == mark);
    CHECK(!dosvm_fullscreen_leave(key, false) && !fs_display && !v->fullscreen);
    CHECK(!dosvm_fullscreen_presenter(v) && !dosvm_task_present());
    war2cur_worker_on = false;
    fs_vbe_available = available; fs_expected_owner = 0;
    destroy(v, true); empty();
}

static void test_war2cur(void)
{
    test_war2cur_rate(false); test_war2cur_rate(true);
    test_war2cur_scanout();
    puts("PASS fx-war2cur: 125 Hz reports reach the INT33 handler one call each (merged/held cases recorded), the VBE copy transport's presenter turn every 10 ms behind guest IRQ/mouse work, pointer stores on the panel within 10 ms");
}
