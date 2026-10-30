/* Independently written fx-dpmiconf protocol probes; no title/library bytes.
 * Production DPMI, DSP/DMA, BIOS/PIC and transition paths; synthetic CPU
 * boundaries as in dosvm_dpmi_test.inc. Research: fx-dpmiconf-host.md.
 * SPDX-License-Identifier: GPL-2.0-only */
static void dpmiconf_bios_return(struct dosvm *v, unsigned vector, bool reflected)
{
    CHECK(!in_pm() && cur.tf.cs == 0xF000 && cur.tf.eip == vector * 16);
    step(v, 13, 0); /* synthetic BIOS service, at INT FEh */
    CHECK(cur.tf.cs == 0xF000 && cur.tf.eip == vector * 16 + 2);
    step(v, 13, 0); /* IRET */
    if (reflected) {
        CHECK(cur.tf.cs == 0xF000 && cur.tf.eip == DPMI_RM_RETURN);
        step(v, 13, 0);
    }
    CHECK(v->info.state < DOSVM_STOPPING);
}

static void dpmiconf_audio_sequence(bool bits32)
{
    struct dosvm *v = dpmi_vm(true);
    v86_start(); enter(v, bits32);
    uint16_t code = cur.tf.cs, data = cur.tf.ds;
    device_pic_reset(v, 1); device_out(v, 0x21, 0x7F); device_out(v, 0xA1, 0xFF);
    v->monitor.pic[0].irr = 0;
    cur.tf.ebx = 15; int31(v, 0x0204); CHECK(!cf());
    uint16_t old_cs = cur.tf.ecx; uint32_t old_ip = cur.tf.edx;
    cur.tf.ebx = 15; int31(v, 0x0200); CHECK(!cf());
    uint16_t rm_cs = cur.tf.ecx, rm_ip = cur.tf.edx;
    lock_region_call(v, 0x0600, CODE_SEG * 16 + 0x700, 0x100); CHECK(!cf());
    cur.tf.ds = code; cur.tf.esi = 0x740; cur.tf.es = data; cur.tf.edi = 0x200;
    int31(v, 0x0303); CHECK(!cf());
    uint16_t callback = cur.tf.edx;
    /* Independently encoded Apogee protocol: CALL FAR callback; IRET. */
    uint8_t trampoline[] = {0x9A, (uint8_t)callback, (uint8_t)(callback >> 8), 0, 0xF0, 0xCF};
    CHECK(!dosvm_write(v, (CODE_SEG << 4) + 0x900, trampoline, sizeof(trampoline)));
    cur.tf.ebx = 15; cur.tf.ecx = CODE_SEG; cur.tf.edx = 0x900;
    int31(v, 0x0201); CHECK(!cf());
    cur.tf.ds = data;
    cur.tf.ebx = 15; cur.tf.ecx = code; cur.tf.edx = 0x700;
    int31(v, 0x0205); CHECK(!cf());
    rottirq_start(v, false, true); /* one 256-byte DSP/DMA block */
    v->started = true; v->ticks = g_ticks;
    v->monitor.vif = true;
    ms(30); step(v, 0x20, 0);
    CHECK(in_pm() && cur.tf.cs == code && cur.tf.eip == 0x700);
    CHECK(v->dpmi.depth == 1 && v->monitor.stats.delivered[7] == 1);
    (void)a_in(v, SB + 0xE);
    cur.tf.eax = 0x20; const uint8_t out20[] = {0xE6, 0x20};
    exec(v, out20, sizeof(out20), 13, 0);
    CHECK(!(v->monitor.pic[0].isr & 0x80));
    pm_iret(v); at_stub(v, DPMI_PM_IRQRET);
    CHECK(!v->dpmi.depth && !v->irq.owed && !dosvm_irq_held(v, 7));

    /* Cleanup calls observed in the titles. Selector 0 must fail without
     * touching the output. Allocate through 0000h, including index 0247h,
     * and release the whole run, just as an extender can do for its client. */
    uint8_t sentinel[8]; memset(sentinel, 0xA5, sizeof(sentinel));
    CHECK(!dosvm_write(v, seg_base(v, data) + 0x100, sentinel, sizeof(sentinel)));
    cur.tf.ebx = 0; cur.tf.es = data; cur.tf.edi = 0x100;
    int31(v, 0x000B); CHECK(cf());
    uint8_t result[8]; CHECK(!dosvm_read(v, seg_base(v, data) + 0x100, result, sizeof(result)));
    CHECK(!memcmp(result, sentinel, sizeof(result)) && !v->dpmi.depth);
    cur.tf.ecx = 80; int31(v, 0x0000); CHECK(!cf());
    uint16_t first = cur.tf.eax;
    CHECK(first <= 0x247 && first + 79 * 8 >= 0x247);
    cur.tf.ebx = 0x247; int31(v, 0x000B); CHECK(!cf());
    cur.tf.ebx = 0x247; int31(v, 0x0001); CHECK(!cf());
    cur.tf.ebx = 0x247; int31(v, 0x0001); CHECK(cf());
    for (unsigned i = 0; i < 80; i++) {
        uint16_t sel = first + i * 8;
        if (sel == 0x247) continue;
        cur.tf.ebx = sel; int31(v, 0x0001); CHECK(!cf());
    }
    /* Restore only the PM default first. Reflection must reach exactly
     * one callback through the still-installed real-mode trampoline. */
    cur.tf.ebx = 15; cur.tf.ecx = old_cs; cur.tf.edx = old_ip;
    int31(v, 0x0205); CHECK(!cf());
    v->monitor.vif = true;
    CHECK(dosvm_irq_raise(dosvm_key(v), 7)); step(v, 0x20, 0);
    CHECK(!in_pm() && cur.tf.cs == CODE_SEG && cur.tf.eip == 0x900 && v->dpmi.depth == 1);
    rm_push16(v, CODE_SEG); rm_push16(v, 0x905); /* CPU executes CALL FAR */
    cur.tf.cs = 0xF000; cur.tf.eip = callback;
    step(v, 13, 0);
    CHECK(in_pm() && cur.tf.cs == code && cur.tf.eip == 0x740 && v->dpmi.depth == 2);
    CHECK(v->dpmi.stats.callbacks == 1 && v->monitor.stats.delivered[7] == 2);
    uint32_t rm_stack = seg_base(v, cur.tf.ds) + r16(cur.tf.esi);
    uint16_t ret[2]; CHECK(!dosvm_read(v, rm_stack, ret, sizeof(ret)));
    uint8_t regs[0x32]; CHECK(!dosvm_read(v, rmcs(), regs, sizeof(regs)));
    vm_w16(regs + 0x2A, ret[0]); vm_w16(regs + 0x2C, ret[1]);
    vm_w16(regs + 0x2E, r16(cur.tf.esi) + 4); /* callback implements RETF */
    CHECK(!dosvm_write(v, rmcs(), regs, sizeof(regs)));
    device_out(v, 0x20, 0x20);           /* sample callback owns the EOI */
    pm_iret(v); at_stub(v, DPMI_PM_CBRET);
    CHECK(!in_pm() && cur.tf.eip == 0x905 && v->dpmi.depth == 1);
    step(v, 13, 0);                    /* trampoline IRET to reflection return */
    CHECK(cur.tf.cs == 0xF000 && cur.tf.eip == DPMI_RM_RETURN);
    step(v, 13, 0);
    CHECK(in_pm() && !v->dpmi.depth && !v->monitor.pic[0].isr);
    /* Restore both vectors via their APIs. A later hardware request must
     * reach the BIOS once, with its own EOI and a balanced continuation. */
    cur.tf.ebx = 15; cur.tf.ecx = old_cs; cur.tf.edx = old_ip;
    int31(v, 0x0205); CHECK(!cf());
    cur.tf.ebx = 15; cur.tf.ecx = rm_cs; cur.tf.edx = rm_ip;
    int31(v, 0x0201); CHECK(!cf());
    cur.tf.ecx = 0xF000; cur.tf.edx = callback;
    int31(v, 0x0304); CHECK(!cf());
    lock_region_call(v, 0x0601, CODE_SEG * 16 + 0x700, 0x100); CHECK(!cf());
    v->monitor.vif = true;
    CHECK(dosvm_irq_raise(dosvm_key(v), 7)); step(v, 0x20, 0);
    CHECK(!in_pm() && v->monitor.pic[0].isr == 0x80 && v->dpmi.depth == 1);
    dpmiconf_bios_return(v, 15, true);
    CHECK(in_pm() && !v->monitor.pic[0].isr && !v->dpmi.depth && !v->irq.owed);
    CHECK(v->monitor.stats.delivered[7] == 3 && v->monitor.vif);
    dsp_reset(v); destroy(v, true); empty();
}

static void dpmiconf_lock_nesting(void)
{
    unsigned nesting = UINT16_MAX; nesting += 2;
    for (unsigned bits = 0; bits < 2; bits++) {
        struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, bits != 0);
        cur.tf.ebx = 0; cur.tf.ecx = 8192; int31(v, 0x0501); CHECK(!cf());
        uint32_t lin = ((uint32_t)r16(cur.tf.ebx) << 16) | r16(cur.tf.ecx);
        uint32_t handle = ((uint32_t)r16(cur.tf.esi) << 16) | r16(cur.tf.edi);
        uint32_t pinned = v->memory.pool.pinned;
        for (unsigned i = 0; i < nesting; i++) {
            cur.tf.eip = 0x500; /* CPU loop backedge, within a PM16 code segment */
            lock_region_call(v, 0x0600, lin + 4095, 2); CHECK(!cf());
        }
        CHECK(v->dpmi.lock[lin >> 12] == nesting && v->memory.pool.pinned == pinned + 2);
        /* Relocation must retain the high count bits, with one pool pin. */
        cur.tf.ebx = 0; cur.tf.ecx = 4096; int31(v, 0x0501); CHECK(!cf());
        cur.tf.ebx = 0; cur.tf.ecx = 16384; cur.tf.esi = handle >> 16; cur.tf.edi = handle;
        int31(v, 0x0503); CHECK(!cf());
        uint32_t moved = ((uint32_t)r16(cur.tf.ebx) << 16) | r16(cur.tf.ecx);
        CHECK(moved != lin && !v->dpmi.lock[lin >> 12] && v->dpmi.lock[moved >> 12] == nesting);
        for (unsigned i = 0; i < nesting; i++) {
            cur.tf.eip = 0x500;
            lock_region_call(v, 0x0601, moved + 4095, 2); CHECK(!cf());
        }
        CHECK(!v->dpmi.lock[moved >> 12] && v->memory.pool.pinned == pinned);
        lock_region_call(v, 0x0601, moved, 1); CHECK(!cf()); /* tolerant cleanup */
        destroy(v, true); empty();
    }
    puts("fx-dpmiconf: PM16/32 65537 nested locks, relocation and balanced pins PASS");
}

static void dpmiconf_ranges(bool bits32, bool descent)
{
    struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, bits32);
    cur.tf.ebx = 0x12; cur.tf.ecx = 0; int31(v, 0x0501); CHECK(!cf());
    uint32_t base = ((uint32_t)r16(cur.tf.ebx) << 16) | r16(cur.tf.ecx);
    CHECK(base <= 0x21169C && base + 0x120000 > 0x21E7CC);
    uint32_t pinned = v->memory.pool.pinned;
    if (descent) {
        lock_region_call(v, 0x0600, 0x0021169C, 0xFFFFFFFC); CHECK(!cf());
        CHECK(v->dpmi.lock[0x211] == 1 && v->memory.pool.pinned == pinned + 1);
        lock_region_call(v, 0x0601, 0x0021169C, 0xFFFFFFFC); CHECK(!cf());
        CHECK(!v->dpmi.lock[0x211] && v->memory.pool.pinned == pinned);
        /* Empty reverse intervals, zero size, near-zero end and normal
         * positive overflow must never traverse an address-space wrap. */
        for (unsigned fn = 0x0600; fn <= 0x0601; fn++) {
            lock_region_call(v, fn, 0x211001, 0xFFFFEFFF); CHECK(!cf());
            lock_region_call(v, fn, 0x211000, 0xFFDEF000); CHECK(!cf());
            lock_region_call(v, fn, 0x211000, 0); CHECK(!cf());
            lock_region_call(v, fn, 0xFFFFFFF0, 0x20); CHECK(cf());
            CHECK(v->memory.pool.pinned == pinned && !v->dpmi.lock[0x211]);
        }
        for (unsigned fn = 0x0602; fn <= 0x0603; fn++) {
            lock_region_call(v, fn, 0x1169C, 0xFFFFFFFC); CHECK(!cf());
            lock_region_call(v, fn, 0x11001, 0xFFFFEFFF); CHECK(!cf());
            lock_region_call(v, fn, 0x11000, 0); CHECK(!cf());
            lock_region_call(v, fn, 0xFFFF0, 0x20); CHECK(cf());
            lock_region_call(v, fn, 0x21169C, 0xFFFFFFFC); CHECK(cf()); /* above RM */
        }
        for (unsigned p = 0; p < sizeof(v->dpmi.pageable); p++) CHECK(!v->dpmi.pageable[p]);
    } else {
        lock_region_call(v, 0x0601, 0x21E78C, 0x40); CHECK(!cf()); /* Wacky's exact cleanup */
        CHECK(!v->dpmi.lock[0x21E] && v->memory.pool.pinned == pinned);
        /* Mixed zero/nonzero pages still decrement just the positive
         * counts. Invalid ranges fail atomically before any decrement. */
        lock_region_call(v, 0x0600, base + 4096, 4096); CHECK(!cf());
        lock_region_call(v, 0x0601, base, 8192); CHECK(!cf());
        CHECK(!v->dpmi.lock[(base >> 12) + 1] && v->memory.pool.pinned == pinned);
        lock_region_call(v, 0x0600, base + 0x11F000, 1); CHECK(!cf());
        lock_region_call(v, 0x0601, base + 0x11F000, 8192); CHECK(cf());
        CHECK(v->dpmi.lock[(base >> 12) + 0x11F] == 1 && v->memory.pool.pinned == pinned + 1);
        lock_region_call(v, 0x0601, base + 0x11F000, 1); CHECK(!cf());
    }
    CHECK(v->memory.pool.pinned == pinned);
    destroy(v, true); empty();
}

static void dpmiconf_default_irqs(bool bits32, bool real)
{
    struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, bits32);
    if (real) { dpmi_set_pm(v, false); v86_start(); }
    v->started = true; v->ticks = g_ticks;
    for (unsigned irq = 3; irq < 16; irq++) {
        device_pic_reset(v, 1); device_out(v, 0x21, irq < 8 ? (uint8_t)~(1u << irq) : 0xFB);
        device_out(v, 0xA1, irq < 8 ? 0xFF : (uint8_t)~(1u << (irq - 8)));
        v->monitor.pic[0].irr = v->monitor.pic[1].irr = 0;
        v->monitor.vif = true;
        uint32_t delivered = v->monitor.stats.delivered[irq];
        CHECK(dosvm_irq_raise(dosvm_key(v), irq)); step(v, 0x20, 0);
        CHECK(v->monitor.stats.delivered[irq] == delivered + 1);
        dpmiconf_bios_return(v, irq < 8 ? irq + 8 : irq + 0x68, !real);
        CHECK(!v->dpmi.depth && !v->irq.owed && !v->monitor.pic[0].isr && !v->monitor.pic[1].isr);
        CHECK(!dosvm_irq_held(v, irq));
    }
    /* Spurious 7: preserve unrelated master ISR. Spurious 15: only clear
     * cascade, preserving an unrelated slave service bit. */
    dpmi_set_pm(v, false); v86_start();
    v->monitor.pic[0].isr = 8; v->monitor.pic[1].isr = 0;
    rom_int(v, 15); CHECK(v->monitor.pic[0].isr == 8);
    v->monitor.pic[0].isr = 12; v->monitor.pic[1].isr = 8;
    rom_int(v, 0x77); CHECK(v->monitor.pic[0].isr == 8 && v->monitor.pic[1].isr == 8);
    v->monitor.pic[0].isr = 0x88;
    rom_int(v, 15); CHECK(v->monitor.pic[0].isr == 8);
    v->monitor.pic[0].sfnm = true;
    v->monitor.pic[0].isr = 12; v->monitor.pic[1].isr = 0x88;
    rom_int(v, 0x77); CHECK(v->monitor.pic[0].isr == 12 && v->monitor.pic[1].isr == 8);
    rom_int(v, 0x73); CHECK(v->monitor.pic[0].isr == 8 && !v->monitor.pic[1].isr);
    destroy(v, true); empty();
}

static void dpmiconf_stale_callback(bool bits32, unsigned stale)
{
    struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, bits32);
    uint16_t code = cur.tf.cs, data = cur.tf.ds;
    cur.tf.ds = code; cur.tf.esi = 0x740; cur.tf.es = data; cur.tf.edi = 0x200;
    int31(v, 0x0303); CHECK(!cf());
    uint16_t callback = cur.tf.edx;
    uint8_t trampoline[] = {0x9A, (uint8_t)callback, (uint8_t)(callback >> 8), 0, 0xF0, 0xCF};
    CHECK(!dosvm_write(v, (CODE_SEG << 4) + 0x900, trampoline, sizeof(trampoline)));
    cur.tf.ebx = 15; cur.tf.ecx = CODE_SEG; cur.tf.edx = 0x900;
    int31(v, 0x0201); CHECK(!cf());
    if (stale == 0) {
        cur.tf.ecx = 0xF000; cur.tf.edx = callback; int31(v, 0x0304); CHECK(!cf());
    } else if (stale == 1) v->dpmi.ldt[code >> 3][1] &= ~0x8000u; /* no longer present */
    else v->dpmi.client[0].cb[0].struct_off = 0xFFFF; /* stale register structure */
    CHECK(!dpmi_rm_target_live(v, CODE_SEG, 0x900) && !dpmi_rm_target_live(v, 0xF000, callback));
    device_pic_reset(v, 1); device_out(v, 0x21, 0x7F); device_out(v, 0xA1, 0xFF);
    v->monitor.pic[0].irr = 0x80; v->monitor.vif = true;
    for (unsigned real = 0; real < 2; real++) {
        if (real) { dpmi_set_pm(v, false); v86_start(); v->monitor.vif = true; }
        struct v86_frame before = cur;
        uint32_t delivered = v->monitor.stats.delivered[7];
        CHECK(dpmi_deliver(v, &cur) == -EFAULT);
        CHECK(!memcmp(&before, &cur, sizeof(cur)) && !v->dpmi.depth);
        CHECK(v->monitor.pic[0].irr == 0x80 && !v->monitor.pic[0].isr && !v->irq.owed);
        CHECK(v->monitor.stats.delivered[7] == delivered && !dosvm_irq_held(v, 7));
    }
    destroy(v, true); empty();
}

static void dpmiconf_unsupported(bool bits32)
{
    struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, bits32);
    const unsigned fn[] = {0x0506, 0x0507, 0x0A00, 0xFFFF};
    for (unsigned i = 0; i < sizeof(fn) / sizeof(fn[0]); i++) {
        uint32_t depth = v->dpmi.depth, pins = v->memory.pool.pinned;
        int31(v, fn[i]); CHECK(cf() && r16(cur.tf.eax) == 0x8001);
        CHECK(!v->monitor.pic[0].isr && v->dpmi.depth == depth && v->memory.pool.pinned == pins);
    }
    destroy(v, true); empty();
}

static void dpmiconf_stale_pm(bool bits32)
{
    struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, bits32);
    cur.tf.ecx = 1; int31(v, 0x0000); CHECK(!cf());
    uint16_t selector = cur.tf.eax;
    cur.tf.ebx = selector; cur.tf.ecx = CODE_SEG >> 12; cur.tf.edx = CODE_SEG << 4;
    int31(v, 0x0007); CHECK(!cf());
    cur.tf.ebx = selector; cur.tf.ecx = 0; cur.tf.edx = 0xFFFF;
    int31(v, 0x0008); CHECK(!cf());
    cur.tf.ebx = selector; cur.tf.ecx = bits32 ? 0x40FA : 0x00FA;
    int31(v, 0x0009); CHECK(!cf());
    cur.tf.ebx = 15; cur.tf.ecx = selector; cur.tf.edx = 0x740;
    int31(v, 0x0205); CHECK(!cf());
    cur.tf.ebx = selector; int31(v, 0x0001); CHECK(!cf());
    device_pic_reset(v, 1); device_out(v, 0x21, 0x7F); device_out(v, 0xA1, 0xFF);
    v->monitor.pic[0].irr = 0x80; v->monitor.vif = true;
    struct v86_frame before = cur;
    uint32_t delivered = v->monitor.stats.delivered[7];
    CHECK(dpmi_deliver(v, &cur) == -EFAULT);
    CHECK(!memcmp(&before, &cur, sizeof(cur)) && !v->dpmi.depth && !v->irq.owed);
    CHECK(!v->monitor.pic[0].isr && v->monitor.pic[0].irr == 0x80);
    CHECK(v->monitor.stats.delivered[7] == delivered && !dosvm_irq_held(v, 7));
    destroy(v, true); empty();
}

static void test_dpmiconf(void)
{
    const char *phase = getenv("CIUKI_VM_DPMICONF");
    /* Ordinary boolean selectors (including "1") run every probe. */
    if (phase && strcmp(phase, "irq") && strcmp(phase, "lock") &&
        strcmp(phase, "descent") && strcmp(phase, "unlock")) phase = 0;
    if (!phase || !strcmp(phase, "irq") || !strcmp(phase, "all")) {
        dpmiconf_audio_sequence(false); dpmiconf_audio_sequence(true);
        puts("fx-dpmiconf: PM16/32 one DMA block, IRQ7 EOI, descriptor cleanup and vector restoration PASS");
    }
    if (!phase || !strcmp(phase, "lock") || !strcmp(phase, "all")) dpmiconf_lock_nesting();
    for (unsigned bits = 0; bits < 2; bits++) {
        if (!phase || !strcmp(phase, "descent") || !strcmp(phase, "all")) dpmiconf_ranges(bits, true);
        if (!phase || !strcmp(phase, "unlock") || !strcmp(phase, "all")) dpmiconf_ranges(bits, false);
        if (!phase || !strcmp(phase, "all")) {
            dpmiconf_default_irqs(bits, false); dpmiconf_default_irqs(bits, true);
            for (unsigned stale = 0; stale < 3; stale++) dpmiconf_stale_callback(bits, stale);
            dpmiconf_stale_pm(bits);
            dpmiconf_unsupported(bits);
        }
    }
    puts("fx-dpmiconf: requested protocol probe phases completed");
}
