/* fx-keyhold: a key pressed while the VM did not run reaches the guest as a
 * make and a break back to back. Raptor (f3fbac42 run be88e53e) read Y's 15h
 * and 95h in one record interval at "Abort Mission?" and ignored the key,
 * because it samples its INT 9 key table once per frame. Independent model,
 * no game bytes: the guest's IRQ 1 handler reads port 60h twice (as Raptor
 * does), acknowledges through port 61h, EOIs and keeps a key-down table;
 * the game loop samples the table every 16.7 ms frame of guest time (PIT
 * timeline, 0.5 ms steps). 8042, PIC and IRQ 1 delivery are production, in
 * all six routes. Before the fix the key is never down in any frame.
 * SPDX-License-Identifier: GPL-2.0-only */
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
    uint64_t calibration = g_tsc_per_ms; g_tsc_per_ms = 0; /* guest time is the model's PIT advance */
    unsigned min_down = ~0u;
    for (unsigned mode = 0; mode < 6; mode++) {
        struct keyhold_guest g; unsigned down = 0;
        /* 1: Y pressed and released while the VM was off CPU, then S. */
        struct dosvm *v = keyhold_vm(mode, &g);
        CHECK(dosvm_kbd_event(v, 0x15, 1) && dosvm_kbd_event(v, 0x15, 0));
        CHECK(dosvm_kbd_event(v, 0x1F, 1) && dosvm_kbd_event(v, 0x1F, 0));
        unsigned s_down = 0;
        keyhold_run(v, mode, &g, DOSVM_KBD_HOLD_US, 0x15, &down);
        keyhold_run(v, mode, &g, DOSVM_KBD_HOLD_US + 80000, 0x1F, &s_down);
        static const uint8_t ys[] = {0x15, 0x95, 0x1F, 0x9F};
        keyhold_expect(&g, ys, sizeof(ys), "Y+S", mode);
        printf("fx-keyhold back-to-back make/break mode=%u: Y down in %u of %u frames, S down in %u frames\n",
               mode, down, DOSVM_KBD_HOLD_US / KEYHOLD_FRAME_US, s_down);
        CHECK(down >= 1 && s_down >= 1 && !g.table[0x15] && !g.table[0x1F] && !v->kbd.count);
        CHECK(v->monitor.stats.delivered[1] == 4 && !v->kbd.stats.drops);
        if (down < min_down) min_down = down;
#ifdef DOSVM_KBD_HOLD_US
        CHECK(v->kbd.stats.paced == 2);
        /* 2: a break that arrives after the hold elapsed is not delayed. */
        CHECK(dosvm_kbd_event(v, 0x1E, 1)); keyhold_run(v, mode, &g, DOSVM_KBD_HOLD_US + 40000, 0x1E, &down);
        CHECK(g.table[0x1E] && dosvm_kbd_event(v, 0x1E, 0));
        keyhold_slice(v, mode, &g, 0x1E, &down);
        CHECK(!g.table[0x1E] && !v->kbd.count && v->kbd.stats.paced == 2);
        /* 3: an E0 sequence stays whole: E0 48 now, E0 C8 together after
         * the hold; typematic repeats are never held, and the break counts
         * from the first make the guest read. */
        unsigned at = g.at, up = 0;
        CHECK(dosvm_kbd_event(v, 0x148, 1) && dosvm_kbd_event(v, 0x148, 2) && dosvm_kbd_event(v, 0x148, 0));
        keyhold_run(v, mode, &g, 1000, 0xC8, &up);
        CHECK(g.at == at + 4 && g.got[at + 3] == 0x48 && v->kbd.hold_until && v->kbd.bytes[v->kbd.head] == 0xE0);
        keyhold_run(v, mode, &g, DOSVM_KBD_HOLD_US - 5000, 0xC8, &up);
        CHECK(g.at == at + 4 && g.table[0xC8]);
        keyhold_run(v, mode, &g, 10000, 0xC8, &up);
        CHECK(g.at == at + 6 && g.got[at + 4] == 0xE0 && g.got[at + 5] == 0xC8 && !g.table[0xC8] && up >= 3);
        /* 4: a focus change ends a hold; later keys and the held key's
         * synthesized break follow in order. */
        at = g.at;
        CHECK(dosvm_kbd_event(v, 0x10, 1) && dosvm_kbd_event(v, 0x10, 0) && dosvm_kbd_event(v, 0x30, 1));
        keyhold_slice(v, mode, &g, 0x10, &down);
        CHECK(g.at == at + 1 && v->kbd.hold_until);
        dosvm_kbd_release(v); CHECK(!v->kbd.hold_until);
        keyhold_slice(v, mode, &g, 0x10, &down);
        static const uint8_t focus[] = {0x10, 0x90, 0x30, 0xB0};
        CHECK(g.at == at + 4 && !memcmp(g.got + at, focus, sizeof(focus)) && !v->kbd.count);
        /* 5: a command reply ends a hold and follows the break. */
        at = g.at;
        CHECK(dosvm_kbd_event(v, 0x11, 1) && dosvm_kbd_event(v, 0x11, 0));
        keyhold_slice(v, mode, &g, 0x11, &down);
        CHECK(g.at == at + 1 && v->kbd.hold_until);
        device_out(v, 0x60, 0xEE); CHECK(!v->kbd.hold_until);
        keyhold_slice(v, mode, &g, 0x11, &down);
        CHECK(g.at == at + 3 && g.got[at + 1] == 0x91 && g.got[at + 2] == 0xEE && !v->kbd.count);
#endif
        destroy(v, true); empty();
    }
    g_tsc_per_ms = calibration;
    printf("fx-keyhold keyboard: back-to-back make/break seen down in >=%u 16.7 ms frames in six IRQ routes; late break, E0 sequence, typematic, focus change, command reply PASS\n", min_down);
}
