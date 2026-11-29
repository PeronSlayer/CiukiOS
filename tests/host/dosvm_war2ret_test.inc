/* fx-war2ret: acc-dos-games war2 on Beta images 847d5a3b and ee36794b (run
 * 07899f25, VM generation 9905). After its first mode 13h set started full
 * screen, Warcraft II installed its Miles SB16.DIG again; the driver's IRQ
 * check waits at most 35 vertical retraces, polling Input Status 1, for the
 * interrupt of a one-frame 16-bit DMA output. QEMU's std VGA answers that
 * register with VR inverted on every read (hw/display/vga.c
 * vga_dumb_retrace), so the wait ended after about 70 reads, the install
 * failed and the game stopped in text mode ("Error resetting digital
 * sound.", Press any key): the window after the Alt+Enter return showed
 * that text mode. docs/validation/fx-war2ret.md.
 * SPDX-License-Identifier: GPL-2.0-only */

/* One guest IN AL,DX in a VGA full screen: a port the I/O bitmap passes is
 * an adapter cycle without an exit; a denied one exits to the monitor. */
static uint8_t w2r_in(struct dosvm *v, uint16_t port)
{
    if (fs_ports && !(fs_bitmap[port / 8] & (1u << (port % 8)))) return inb(port);
    return (uint8_t)port_in(v, port, 1);
}
static bool w2r_passed(uint16_t port) { return fs_ports && !(fs_bitmap[port / 8] & (1u << (port % 8))); }

/* SB16.DIG (Miles AIL 3.03, 18-Jun-95) offset 303h: AX vertical retraces
 * from [0040:0063]+6, each "wait while VR clear, then while VR set";
 * VERIFY_IO (offset 844h) calls it 35 times with AX=1 after DSP 41h 5622h,
 * B0h 30h 0000h. Each guest status read is charged 10 us of guest time
 * (the order of a trapped exit on the T23; an untrapped QEMU device read
 * is faster, which only shortens the failing wait). */
static unsigned w2r_retraces(struct dosvm *v, unsigned count, unsigned *reads)
{
    uint64_t began = g_ticks;
    unsigned n = 0;
    for (unsigned r = 0; r < count; r++) {
        for (bool set = false; !set;) {
            set = w2r_in(v, 0x3DA) & 8;
            if (!(++n % 100)) g_ticks++;
            CHECK(n < 2000000);
        }
        for (bool set = true; set;) {
            set = w2r_in(v, 0x3DA) & 8;
            if (!(++n % 100)) g_ticks++;
            CHECK(n < 2000000);
        }
    }
    *reads = n;
    return (unsigned)(g_ticks - began);
}

static struct dosvm *w2r_vm(bool pm, struct dosvm_key *key)
{
    window_fixtures(); fs_vbe_available = true; fs_direct_available = false;
    memset(fs_bitmap, 0xFF, sizeof(fs_bitmap));
    (void)dosvm_fullscreen_input(INPUT_RESYNC, 0, 0);
    struct dosvm *v = fx27_vm(pm);                 /* mode 13h in the window */
    *key = dosvm_key(v); v->owner_pid = 10; fs_expected_owner = v;
    CHECK(dosvm_input_focus(*key, true));
    return v;
}
static void w2r_enter(struct dosvm *v)
{
    v->fullscreen_parked = true;
    war2_alt_enter(); dosvm_fullscreen_poll();
    v->fullscreen_parked = false; /* resume the modeled guest after entry */
    CHECK(v->fullscreen && fs_display && !fullscreen_linear && dosvm_vga_ports_batchable(v));
    dosvm_fullscreen_switch(v->task);              /* the I/O bitmap of the VM's turn */
    CHECK(fs_ports);
}
static void w2r_close(struct dosvm *v)
{
    if (v->fullscreen) CHECK(!dosvm_fullscreen_leave(dosvm_key(v), false));
    dosvm_fullscreen_switch(&caller); CHECK(!fs_ports);
    fs_dumb_retrace = false;
    destroy(v, true); empty();
    g_current = &caller;
}

/* 1. The failing wait: mode 13h full screen on QEMU's adapter. */
static void test_war2ret_status(void)
{
    struct dosvm_key key;
    struct dosvm *v = w2r_vm(false, &key);
    fs_dumb_retrace = true;
    unsigned records = status_logs, adapter = fs_status_reads;
    w2r_enter(v);
    uint64_t period_us = vga_frame_us(&v->vga);   /* 449 lines at 31.469 kHz */
    unsigned reads = 0, ms = w2r_retraces(v, 35, &reads);
    printf("fx-war2ret status: QEMU dumb retrace, 35 retraces in %u ms (%u reads, frame %llu us), 3DAh %s, record=%s\n",
           ms, reads, (unsigned long long)period_us, w2r_passed(0x3DA) ? "passed" : "trapped",
           status_logs > records ? last_status_log : "-");
    /* The driver's IRQ deadline is real time, as on a VGA whose VR follows
     * its scanout: 35 retraces span at least 33 whole frames (the first
     * may be under way and the second come less than a frame later). */
    CHECK(ms * 1000ull >= 33 * period_us);
    CHECK(!w2r_passed(0x3DA) && !w2r_passed(0x3BA));
    CHECK(status_logs == records + 1 && strstr(last_status_log, " adapter=toggling reads=16 source=vm-clock"));
    /* fx-dosvga: read-only aliases pass; cursor/extension pairs trap. */
    static const uint16_t passed[] = {0x3CA,0x3CC};
    for (unsigned i = 0; i < ARRAY_SIZE(passed); i++) CHECK(w2r_passed(passed[i]));
    /* The trapped read is still an adapter read: it resets the attribute
     * flip-flop (IBM VGA, Input Status 1). */
    unsigned before = fs_status_reads;
    fs_card.attr_data_phase = 1;
    (void)w2r_in(v, 0x3DA);
    CHECK(!fs_card.attr_data_phase && fs_status_reads == before + 1);
    CHECK(fs_status_reads - adapter > reads);   /* 16 entry probes and every guest read */
    /* The same IN from a V86 and a 32-bit PM guest instruction. */
    for (unsigned pm = 0; pm < 2; pm++) {
        if (pm) {
            w2r_close(v);
            v = w2r_vm(true, &key); fs_dumb_retrace = true; w2r_enter(v);
            CHECK(!w2r_passed(0x3DA));
        }
        unsigned vr = 0, n = 0;
        uint64_t began = g_ticks;
        while (g_ticks - began < 100) {
            fs_card.attr_data_phase = 1;
            vr += (doomfs2_port(v, pm, 0x3DA, false, 0) & 8) != 0;
            CHECK(!fs_card.attr_data_phase);
            if (!(++n % 100)) g_ticks++;
        }
        printf("fx-war2ret status %s IN 3DAh: %u reads over 100 ms, %u with VR\n", pm ? "PM" : "V86", n, vr);
        CHECK(vr >= 5 * 4 && vr <= 8 * 4);          /* about 7 frames at 70 Hz, VR for 4 reads each */
    }
    w2r_close(v);
    /* A VGA whose VR follows its scanout keeps the plain Windows 98 path:
     * the status register passes like the others, no record (fx-t30-dosvga:
     * the direct owner holds it with the attribute controller). */
    v = w2r_vm(false, &key);
    records = status_logs;
    w2r_enter(v);
    CHECK(w2r_passed(0x3DA) && w2r_passed(0x3BA) && w2r_passed(0x3C0) && status_logs == records);
    w2r_close(v);
    puts("PASS fx-war2ret status: QEMU's toggling Input Status 1 follows the VM's retrace clock (35 retraces >= 33 frames, flip-flop reset, V86/PM); scanout-timed status passes to the direct owner");
}

/* 2. What the evidence showed: the game's text-mode error in full screen,
 *    then the Alt+Enter return; the window states and shows that text. */
static void test_war2ret_text(void)
{
    struct dosvm_key key;
    struct dosvm *v = w2r_vm(false, &key);
    fs_dumb_retrace = true;
    w2r_enter(v);
    hardware = qv_bus;                           /* QEMU's memory model, as fx-modex */
    cvga_init(&fs_card);
    memset(qv_vram, 0x5A, sizeof(qv_vram));
    vga_hardware_load(&v->vga, &hardware);
    fullscreen_dirty = 0;
    for (unsigned i = 0xA0; i < 0xC0; i++) *window_pte(v, i << 12) &= ~DOSVM_PTE_DIRTY;
    /* WAR2.EXE 4C898h: INT 3, the shutdown chain (text mode), then
     * "ERROR:" and the message through DOS to INT 10h AH=0Eh. */
    mx_full_int10(v, 0x0003, 0, 0, 0, 0);
    static const char text[] = "ERROR:";
    for (unsigned i = 0; text[i]; i++) mx_full_int10(v, 0x0E00 | (uint8_t)text[i], 0x0007, 0, 0, 0);
    /* fx-egavideo round 3: a text mode set in full screen keeps the card
     * BIOS's nine-dot clock (IBM mode 03h table SR01h 00h): a 720x400
     * raster, which the window draws 640x400 with eight dots per cell. */
    cvga_geometry g;
    CHECK(cvga_get_geometry(&v->vga, &g) && g.text && g.width == 720 && g.height == 400);
    char qemu[13] = {0};
    for (unsigned n = 0; n < 12; n++) { uint8_t c = qv_vram[n * 4]; qemu[n] = c >= 32 && c < 127 ? (char)c : '.'; }
    printf("fx-war2ret text: QEMU text cells 0-11 in full screen \"%s\" (model cell n at plane offset 2n)\n", qemu);
    war2_alt_enter(); dosvm_fullscreen_poll();
    CHECK(!v->fullscreen && !fs_display && !v->fullscreen_hold && v->fullscreen_cause == DOSVM_FS_HOTKEY);
    CHECK(strstr(last_return_log, "capture=complete capture_pages=0/0"));
    struct ciuki_rect d;
    memset(frame_buffer, 0, sizeof(frame_buffer));
    CHECK(dosvm_vga_present(v, capture_row, frame_buffer, g_ticks, &d) == 1);
    uint64_t want = 1ull << 63 | (uint64_t)720 << 16 | (uint64_t)400 << 1 | 1u;
    unsigned lit = 0;
    for (unsigned i = 0; i < sizeof(frame_buffer); i += 4) lit += (frame_buffer[i] | frame_buffer[i + 1] | frame_buffer[i + 2]) != 0;
    printf("fx-war2ret text: window record vbe=0 720x400 text=1 %s, %u lit pixels\n",
           v->window_video_key == want ? "stated" : "missing", lit);
    CHECK(v->window_video_key == want && lit > 100);
    for (unsigned i = 0; text[i]; i++) CHECK(cvga_peek_vram(&v->vga, 0xB8000 + i * 2) == (uint8_t)text[i]);
    w2r_close(v);
    puts("PASS fx-war2ret text: a text mode set in full screen is the window's mode after the return, stated and drawn");
}

/* 3. The directive's sequence: mode 13h, full screen, VBE 101h set by a
 *    protected-mode INT 10h while in full screen; the window shows 101h. */
static struct dosvm *w2r_worker_vm;
static unsigned w2r_worker_runs;
static void w2r_display_worker(void)
{
    struct dosvm *v = w2r_worker_vm;
    if (!v->fullscreen_parked || !v->fullscreen_hold) return;
    struct task *guest = g_current;
    g_current = &caller;
    dosvm_fullscreen_poll();                     /* the ordered mode-change return */
    g_current = guest;
    w2r_worker_runs++; sleep_hook = 0;
}
static void test_war2ret_vbe(void)
{
    struct dosvm_key key;
    struct dosvm *v = w2r_vm(true, &key);
    fs_dumb_retrace = true;
    w2r_enter(v);
    w2r_worker_vm = v; w2r_worker_runs = 0; sleep_hook = w2r_display_worker;
    cur.tf.eax = 0x4F02; cur.tf.ebx = 0x0101;
    pm_int(v, 0x10);
    CHECK(!in_pm() && cur.tf.cs == 0xF000 && cur.tf.eip == 0x10 * 16);
    step(v, 13, 0);                              /* INT FEh: 4F02h in full screen, VM parks */
    sleep_hook = 0;
    CHECK(!w2r_worker_runs && v->fullscreen && fs_display && !v->fullscreen_hold);
    CHECK(!fullscreen_return && v->vbe_mode==0x101 && !v->vbe_linear);
    v->fullscreen_parked=true; CHECK(!dosvm_fullscreen_leave(key,false));
    step(v, 13, 0);                              /* IRET of the ROM stub */
    CHECK(!in_pm() && cur.tf.cs == 0xF000 && cur.tf.eip == DPMI_RM_RETURN);
    step(v, 13, 0);
    CHECK(in_pm() && !v->dpmi.depth && r16(cur.tf.eax) == 0x004F);
    dosvm_fullscreen_switch(v->task); CHECK(!fs_ports);  /* VBE ports are the model's */
    struct ciuki_rect d;
    memset(frame_buffer, 0, sizeof(frame_buffer));
    (void)dosvm_vga_present(v, capture_row, frame_buffer, g_ticks, &d);
    uint64_t want = 1ull << 63 | (uint64_t)0x101 << 32 | (uint64_t)640 << 16 | (uint64_t)480 << 1;
    printf("fx-war2ret vbe: PM INT 10h 4F02h 0101h in full screen: retained lease then explicit leave, window record %s\n",
           v->window_video_key == want ? "vbe=101 640x480 text=0" : "wrong");
    CHECK(v->window_video_key == want);
    w2r_close(v);
    puts("PASS fx-war2ret vbe: a protected-mode VBE mode set retains full screen; explicit leave states and shows 101h");
}

static void test_war2ret(const char *only)
{
    bool all = !only || !*only || !strcmp(only, "1");
    bool available = fs_vbe_available, direct = fs_direct_available;
    struct vga_hardware_bus bus = hardware;
    if (all || !strcmp(only, "status")) test_war2ret_status();
    if (all || !strcmp(only, "text")) test_war2ret_text();
    if (all || !strcmp(only, "vbe")) test_war2ret_vbe();
    fs_vbe_available = available; fs_direct_available = direct; hardware = bus;
    fs_expected_owner = 0;
    fflush(stdout);
}
