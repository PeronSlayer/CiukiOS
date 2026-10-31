/* fx-dosvm-beta1: no make or break code is lost on its way to a guest
 * keyboard handler. Raptor (DOS/4GW, a59b7246) and Terminal Velocity
 * (1ffafeeb) ignored keys at dialogs. Independent model, no game bytes:
 * the host plays the guest's handler instructions (port 60h/61h/20h, IRET);
 * 8042, PIC, IRQ reflection to V86/PM handlers and INT 9 are production.
 * Handler styles: A reads 60h twice (it compares the byte), B reads it and
 * chains to the ROM INT 9, C sends EOI first and then reads. Keys arrive in
 * bursts while the VM is off CPU, while IF is clear and while IRQ 0's
 * handler is in service. Before the fix A and C lost every second byte
 * (the second read took the next one), B gave the BIOS the next byte, and a
 * focus or full-screen change flushed bytes the guest had not read yet.
 * SPDX-License-Identifier: GPL-2.0-only */
/* IRET of a modeled handler. A PM client's reflected V86 handler returns
 * through the host's real-mode return stub, unless the IRET's own exit
 * delivered the next IRQ on top of it (then that handler returns there). */
static void kbdloss_iret(struct dosvm *v, unsigned mode)
{
    if (mode == 1 || mode == 2) { pm_iret(v); at_stub(v, DPMI_PM_IRQRET); return; }
    op1(v, 0xCF);
    if (!in_pm() && cur.tf.cs == 0xF000 && cur.tf.eip == DPMI_RM_RETURN) step(v, 13, 0);
    CHECK(v->info.state < DOSVM_STOPPING);
}
static unsigned kbdloss_take(struct dosvm *v, unsigned mode, unsigned style, uint8_t *got, unsigned at)
{
    if (!dosvm_irq_held(v, 1)) return 0;
    uint8_t b;
    if (style == 2) { device_out(v, 0x20, 0x20); b = device_in(v, 0x60); }
    else b = device_in(v, 0x60);
    if (style == 0) CHECK(device_in(v, 0x60) == b);   /* the comparison read */
    uint8_t ppi = device_in(v, 0x61);
    device_out(v, 0x61, ppi | 0x80); device_out(v, 0x61, ppi);
    if (style == 1) CHECK(!dosvm_kbd_bios(v));        /* chained ROM INT 9 */
    if (style != 2) device_out(v, 0x20, 0x20);
    got[at] = b;
    kbdloss_iret(v, mode);
    return 1;
}
/* Run the guest until no IRQ 1 is due: host timer exits deliver it. A
 * break paced by fx-keyhold waits for guest time: the guest runs on, 1 ms
 * of PIT timeline per spin, and its timer handler acknowledges IRQ 0. */
static unsigned kbdloss_drain(struct dosvm *v, unsigned mode, unsigned style, uint8_t *got, unsigned at)
{
    for (unsigned spin = 0; spin < 4096; spin++) {
        if (kbdloss_take(v, mode, style, got, at)) { at++; continue; }
        if (dosvm_irq_held(v, 0)) { device_out(v, 0x20, 0x20); kbdloss_iret(v, mode); continue; }
        if (!v->kbd.count) break;
        if (v->kbd.hold_until) dosvm_pit_advance(v, 1);
        step(v, 0x20, 0);
    }
    return at;
}
static void test_kbdloss(void)
{
    static const uint8_t burst[] = {0x2A, 0x1C, 0x9C, 0xAA, 0xE0, 0x48, 0xE0, 0xC8, 0x39, 0xB9, 0x01, 0x81};
    for (unsigned mode = 0; mode < 6; mode++) for (unsigned style = 0; style < 3; style++) {
        struct dosvm *v = dospic_vm(mode);
        if (mode == 1 || mode == 2) v->dpmi.vec[9] = (struct dpmi_vec){.sel=v->dpmi.vec[8].sel, .off=0x740};
        device_out(v, 0x21, 0xFC); /* IRQ0 and IRQ1 */
        uint8_t got[64] = {0}, expected[64]; unsigned n = 0, at = 0;
        uint16_t words[32]; unsigned bios_keys = 0;
        /* 1: a burst while the VM is off CPU: every byte, in order. */
        for (unsigned i = 0; i < sizeof(burst); i++) {
            unsigned code = burst[i] == 0xE0 ? 0 : burst[i];
            if (!code) continue;
            bool extended = i && burst[i - 1] == 0xE0;
            CHECK(dosvm_kbd_event(v, (code & 0x7F) | (extended ? 0x100 : 0), !(code & 0x80)));
        }
        memcpy(expected, burst, sizeof(burst)); n = sizeof(burst);
        step(v, 0x20, 0); at = kbdloss_drain(v, mode, style, got, at);
        /* 2: keys typed while the guest runs with IF clear. */
        op1(v, 0xFA);
        CHECK(dosvm_kbd_event(v, 0x1E, 1) && dosvm_kbd_event(v, 0x1E, 0));
        step(v, 0x20, 0); CHECK(!dosvm_irq_held(v, 1) && v->kbd.count == 2);
        expected[n++] = 0x1E; expected[n++] = 0x9E;
        op1(v, 0xFB); cur.tf.eip++; /* STI and its successor */
        step(v, 0x20, 0); at = kbdloss_drain(v, mode, style, got, at);
        /* 3: keys typed while IRQ 0's handler is in service. */
        CHECK(dosvm_irq_raise(v->info.key, 0)); step(v, 0x20, 0); CHECK(dosvm_irq_held(v, 0));
        CHECK(dosvm_kbd_event(v, 0x1F, 1) && dosvm_kbd_event(v, 0x1F, 0) && dosvm_kbd_event(v, 0x11C, 1));
        expected[n++] = 0x1F; expected[n++] = 0x9F; expected[n++] = 0xE0; expected[n++] = 0x1C;
        step(v, 0x20, 0); CHECK(dosvm_irq_held(v, 0) && !dosvm_irq_held(v, 1));
        device_out(v, 0x20, 0x20); kbdloss_iret(v, mode);
        at = kbdloss_drain(v, mode, style, got, at);
        /* 4: a focus change with unread bytes queued keeps them, then the
         * held key's break follows (keypad Enter is still down). */
        CHECK(dosvm_kbd_event(v, 0x30, 1));
        expected[n++] = 0x30; expected[n++] = 0xB0; expected[n++] = 0xE0; expected[n++] = 0x9C;
        dosvm_kbd_release(v);
        step(v, 0x20, 0); at = kbdloss_drain(v, mode, style, got, at);
        if (at != n || memcmp(got, expected, n)) {
            fprintf(stderr, "kbdloss mode=%u style=%u got=%u expected=%u:", mode, style, at, n);
            for (unsigned i = 0; i < at; i++) fprintf(stderr, " %02x", got[i]);
            fprintf(stderr, "\n");
        }
        CHECK(at == n && !memcmp(got, expected, n) && !v->kbd.count && !v->kbd.stats.drops);
        CHECK(v->monitor.stats.delivered[1] == n && !(v->monitor.pic[0].irr & 2));
        if (style == 1) {
            /* The chained BIOS saw each byte once: Shift+Enter, Up, Space,
             * Esc, a, s, keypad Enter and b reached its buffer in order. */
            CHECK(!dosvm_keyboard_refresh(v)); bios_keys = v->key_count;
            for (unsigned i = 0; i < bios_keys; i++) words[i] = v->keyboard[(v->key_head + i) % 16];
            static const uint16_t bios[] = {0x1C0D, 0x4800, 0x3920, 0x011B, 0x1E61, 0x1F73, 0x1C0D, 0x3062};
            if (bios_keys != ARRAY_SIZE(bios) || memcmp(words, bios, sizeof(bios))) {
                fprintf(stderr, "kbdloss mode=%u BIOS keys=%u:", mode, bios_keys);
                for (unsigned i = 0; i < bios_keys; i++) fprintf(stderr, " %04x", words[i]);
                fprintf(stderr, "\n");
            }
            CHECK(bios_keys == ARRAY_SIZE(bios) && !memcmp(words, bios, sizeof(bios)));
        }
        destroy(v, true); empty();
    }
    puts("fx-dosvm-beta1 keyboard: six IRQ routes x double-read/BIOS-chain/EOI-first handlers, bursts off CPU, IF clear, IRQ0 in service, focus change: every byte once, in order PASS");
}
