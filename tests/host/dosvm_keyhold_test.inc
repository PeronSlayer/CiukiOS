/* fx-dukekeys supersedes the minimum hold policy. The independent game
 * model samples an INT 9 key table each frame. A tap already released on
 * the physical device must not become a synthetic held control. Production
 * 8042/PIC/reflection/IRET in all six routes, no game bytes.
 * SPDX-License-Identifier: GPL-2.0-only */
#define KEYHOLD_WINDOW_US 200000u
#define KEYHOLD_FRAME_US 16667u
struct keyhold_guest {
    uint8_t table[256], got[64];
    unsigned at, frames, extended;
    uint64_t clock, next_frame;
};
/* One 0.5 ms slice of the guest: IRQ 1 if due, then guest time runs on. */
static void keyhold_slice(struct dosvm *v, unsigned mode, struct keyhold_guest *g, uint8_t watch, unsigned *down)
{
    step(v, 0x20, 0);
    while (kbdloss_take(v, mode, 0, g->got, g->at)) {
        uint8_t b = g->got[g->at++];
        if (b == 0xE0) { g->extended = 0x80; continue; }
        g->table[(b & 0x7F) | g->extended] = !(b & 0x80); g->extended = 0;
        step(v, 0x20, 0);
    }
    pit_advance_us(v, 500); g->clock += 500;
    if (g->clock >= g->next_frame) {
        g->next_frame += KEYHOLD_FRAME_US; g->frames++;
        if (g->table[watch]) (*down)++;
    }
}
static void keyhold_run(struct dosvm *v, unsigned mode, struct keyhold_guest *g, unsigned us, uint8_t watch, unsigned *down)
{
    for (unsigned t = 0; t < us; t += 500) keyhold_slice(v, mode, g, watch, down);
}
static struct dosvm *keyhold_vm(unsigned mode, struct keyhold_guest *g)
{
    struct dosvm *v = dospic_vm(mode);
    if (mode == 1 || mode == 2) v->dpmi.vec[9] = (struct dpmi_vec){.sel=v->dpmi.vec[8].sel, .off=0x740};
    device_out(v, 0x21, 0xFD); /* IRQ 1 only: the frame clock is the model's */
    memset(g, 0, sizeof(*g)); g->next_frame = KEYHOLD_FRAME_US;
    return v;
}
static void keyhold_expect(const struct keyhold_guest *g, const uint8_t *bytes, unsigned n, const char *what, unsigned mode)
{
    if (g->at != n || memcmp(g->got, bytes, n)) {
        fprintf(stderr, "keyhold %s mode=%u got=%u:", what, mode, g->at);
        for (unsigned i = 0; i < g->at; i++) fprintf(stderr, " %02x", g->got[i]);
        fprintf(stderr, "\n");
    }
    CHECK(g->at == n && !memcmp(g->got, bytes, n));
}
static void test_keyhold(void)
{
    uint64_t calibration = g_tsc_per_ms; g_tsc_per_ms = 0;
    for (unsigned mode = 0; mode < 6; mode++) {
        struct keyhold_guest g; unsigned down = 0;
        struct dosvm *v = keyhold_vm(mode, &g);
        /* An off-CPU burst is not stretched to satisfy a sampled poller. */
        CHECK(dosvm_kbd_event(v, 0x15, 1) && dosvm_kbd_event(v, 0x15, 0));
        CHECK(dosvm_kbd_event(v, 0x1F, 1) && dosvm_kbd_event(v, 0x1F, 0));
        keyhold_slice(v, mode, &g, 0x15, &down);
        static const uint8_t ys[] = {0x15, 0x95, 0x1F, 0x9F};
        keyhold_expect(&g, ys, sizeof(ys), "Y+S", mode);
        keyhold_run(v, mode, &g, KEYHOLD_WINDOW_US, 0x15, &down);
        CHECK(!down && !g.table[0x15] && !g.table[0x1F] && !v->kbd.count);
        CHECK(v->monitor.stats.delivered[1] == 4 && !v->kbd.stats.drops && !v->kbd.stats.paced);
        /* A real long press remains down until its actual release. */
        CHECK(dosvm_kbd_event(v, 0x1E, 1));
        keyhold_run(v, mode, &g, KEYHOLD_WINDOW_US + 40000, 0x1E, &down);
        CHECK(down && g.table[0x1E] && dosvm_kbd_event(v, 0x1E, 0));
        keyhold_slice(v, mode, &g, 0x1E, &down);
        CHECK(!g.table[0x1E] && !v->kbd.count && !v->kbd.stats.paced);
        /* Extended sequences and only device-supplied typematic. */
        unsigned at = g.at;
        CHECK(dosvm_kbd_event(v, 0x148, 1) && dosvm_kbd_event(v, 0x148, 2) && dosvm_kbd_event(v, 0x148, 0));
        keyhold_slice(v, mode, &g, 0xC8, &down);
        static const uint8_t up[] = {0xE0,0x48,0xE0,0x48,0xE0,0xC8};
        CHECK(g.at == at + sizeof(up) && !memcmp(g.got + at, up, sizeof(up)) && !g.table[0xC8]);
        /* Focus releases held keys once; queued taps are preserved. */
        at = g.at;
        CHECK(dosvm_kbd_event(v, 0x10, 1) && dosvm_kbd_event(v, 0x10, 0) && dosvm_kbd_event(v, 0x30, 1));
        dosvm_kbd_release(v); dosvm_kbd_release(v);
        keyhold_slice(v, mode, &g, 0x10, &down);
        static const uint8_t focus[] = {0x10,0x90,0x30,0xB0};
        CHECK(g.at == at + sizeof(focus) && !memcmp(g.got + at, focus, sizeof(focus)) && !v->kbd.count);
        /* Replies follow the physical release without a clock deadline. */
        at = g.at;
        CHECK(dosvm_kbd_event(v, 0x11, 1) && dosvm_kbd_event(v, 0x11, 0));
        device_out(v, 0x60, 0xEE);
        keyhold_slice(v, mode, &g, 0x11, &down);
        CHECK(g.at == at + 3 && g.got[at + 1] == 0x91 && g.got[at + 2] == 0xEE && !v->kbd.count);
        destroy(v, true); empty();
    }
    g_tsc_per_ms = calibration;
    puts("fx-dukekeys keyboard: no forced hold for queued taps, real long press, E0/device typematic, focus and replies in six IRQ routes PASS");
}
