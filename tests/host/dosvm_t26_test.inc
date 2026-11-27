/* fx-t26: img26 gen=7438, idle refused=70209, lean=fast=0.
 * The CPU's native VME IRET must not hide an observed keyboard return.
 * Production monitor; independent VME instruction oracle and fake transport.
 * SPDX-License-Identifier: GPL-2.0-only */
static void t26_iret(struct dosvm *v)
{
    /* Unlike rom_int/idle_pm_rom, take the exit only if the CPU would. */
    if (!vme_native(v, &cur, 0xCF, 0)) step(v, 13, 0);
    CHECK(!left);
}
static void t26_poll(struct dosvm *v, unsigned fn, bool hooked)
{
    cur.tf.eax = fn << 8;
    cur.tf.eflags |= V86_ZF;
    v86_int(v, 0x16);
    CHECK(v->idle.depth == 1);
    if (!hooked) step(v, 13, 0); /* synthetic BIOS INT FEh, then IRET */
    t26_iret(v);
}
static void test_t26_vme_poll(void)
{
    for (unsigned hooked = 0; hooked < 2; hooked++) {
        for (unsigned key = 0; key < 2; key++) {
            struct dosvm *v = idle_test_vm(); v86_start();
            v->monitor.pic[0].imr = v->monitor.pic[1].imr = 0xFF;
            dosvm_opl_init(v);
            if (hooked) {
                uint16_t ivt[] = {0, IRET_SEG};
                CHECK(!dosvm_write(v, 0x16 * 4, ivt, sizeof(ivt)));
            }
            if (key) CHECK(dosvm_keyboard(v->info.key, 0x3062));
            vme_arm(v);
            for (unsigned fn = 1; fn <= 0x11; fn += 0x10) {
                t26_poll(v, fn, hooked != 0);
                if (v->idle.depth)
                    fprintf(stderr, "t26: VME keyboard return lost: hook=%u key=%u depth=%u\n", hooked, key, v->idle.depth);
                CHECK(!v->idle.depth && !v->observed_count && !v->idle.blocks);
                if (!hooked) CHECK(!!(cur.tf.eflags & V86_ZF) == !key);
                /* The first busy port exit must use the already implemented
                 * OPL entry handler, not the ordinary idle-refused tail. */
                const uint8_t in[] = {0xEC, 0x90};
                CHECK(!dosvm_write(v, cs_linear(v), in, sizeof(in)));
                cur.tf.edx = 0x222;
                unsigned fast = v->perf.fast_exits;
                CHECK(step_entry(v) && v->perf.fast_exits == fast + 1);
                CHECK(!v->perf.pm_flags.lean_refused[DOSVM_LEAN_IDLE]);
            }
            g_cpu_vme = false; arch_vme_install(0, false);
            destroy(v, true); empty();
        }
    }
    /* A hooked poll may call the BIOS through another intercepted INT16.
     * Consuming its inner record must preserve the outer return guard. */
    struct dosvm *v = idle_test_vm(); v86_start();
    v->monitor.pic[0].imr = v->monitor.pic[1].imr = 0xFF;
    uint16_t hook[] = {0, IRET_SEG}, rom[] = {0x160, 0xF000};
    CHECK(!dosvm_write(v, 0x16 * 4, hook, sizeof(hook)));
    vme_arm(v); cur.tf.eax = 0x0100; v86_int(v, 0x16);
    CHECK(v->idle.depth == 1);
    /* Use the ROM for the inner call; leave an IRET after its call site. */
    CHECK(!dosvm_write(v, 0x16 * 4, rom, sizeof(rom)));
    const uint8_t outer[] = {0xFB, 0x90, 0xCD, 0x16, 0xCF};
    CHECK(!dosvm_write(v, IRET_SEG << 4, outer, sizeof(outer)));
    step(v, 13, 0); /* the hook reenables IF before calling BIOS */
    cur.tf.eip++; /* native NOP retires the STI shadow */
    cur.tf.eax = 0x1100; step(v, 13, 0);
    CHECK(v->idle.depth == 2);
    step(v, 13, 0); t26_iret(v);
    CHECK(v->idle.depth == 1 && !vme_installed);
    t26_iret(v);
    CHECK(!v->idle.depth && !v->observed_count);
    g_cpu_vme = false; arch_vme_install(0, false);
    destroy(v, true); empty(); idle_vm = 0;
    puts("fx-t26: VME BIOS/hooked/nested INT16 AH=01/11 returns retire idle observers; busy OPL entry route PASS");
}
static void test_t26_poll_irq(void)
{
    struct dosvm *v = idle_test_vm(); v86_start();
    v->monitor.pic[0].imr = v->monitor.pic[1].imr = 0xFF;
    cur.tf.eax = 0x0100; v86_int(v, 0x16); step(v, 13, 0);
    CHECK(v->idle.depth == 1);
    /* IRQ1 becomes deliverable precisely when IRET restores virtual IF.
     * The caller's returned ZF and frame must be seen before injection. */
    unsigned delivered = v->monitor.stats.delivered[1];
    v->monitor.pic[0].imr = 0xFD; v->monitor.pic[0].irr |= 2;
    step(v, 13, 0);
    CHECK(!left && v->monitor.stats.delivered[1] == delivered + 1);
    CHECK(!v->idle.depth && v->idle.polls == 1 && !v->idle.blocks);
    destroy(v, true); empty(); idle_vm = 0;
    puts("fx-t26: poll result consumed before IRQ1 replaces the returned frame PASS");
}
static void test_t26_recorded_mix(void)
{
    /* BOOT1.LOG lines 1808, 1833, 1847–1855: replay every recorded hot
     * exit, with a real VME keyboard poll before entering the PM game. */
    uint64_t saved_rate = g_tsc_per_ms;
    g_tsc_per_ms = 1130000; /* frozen fake TSC: only retired I/O advances PIT */
    struct dosvm *v = dpmi_vm(true); v86_start();
    v->info.dos_ready = true;
    v->monitor.pic[0].imr = v->monitor.pic[1].imr = 0xFF;
    dosvm_pit_init(v); dosvm_opl_init(v); vme_arm(v);
    t26_poll(v, 1, false);
    enter(v, true); CHECK(in_pm());
    client_desc(v, 900, 0, UINT32_MAX, 0xFA, 0x40);
    client_desc(v, 901, 0, UINT32_MAX, 0xF2, 0x40);
    cur.tf.cs = DPMI_SEL(900); cur.tf.ds = cur.tf.es = cur.tf.user_ss = DPMI_SEL(901);
    cur.tf.user_esp = 0x2F000;
    v->dpmi.cli_settled = true; v->dpmi.cli_miss_tick = 0;
    if (g_ticks < 5000) g_ticks = 5000;
    const uint8_t code[] = {0x90, 0xFA, 0xFB, 0x90, 0xEC, 0x90, 0xEE, 0x90};
    CHECK(!dosvm_write(v, 0x30000, code, sizeof(code)));
    unsigned lean = v->perf.lean_exits, fast = v->perf.fast_exits;
    uint32_t refused = v->perf.pm_flags.lean_refused[DOSVM_LEAN_IDLE];
    for (unsigned i = 0; i < 41016; i++) {
        if (i < 20075) { cur.tf.eip = 0x30001; CHECK(step_entry(v)); }
        cur.tf.eip = 0x30002; CHECK(step_entry(v));
    }
    CHECK(v->perf.fast_exits == fast + 61091);
    const struct { uint16_t port; unsigned count; } ports[] = {
        {0x222, 3094}, {0x220, 3060}, {0x388, 408}, {0xC4, 364}, {0x20, 309}
    };
    for (unsigned p = 0; p < ARRAY_SIZE(ports); p++) {
        for (unsigned i = 0; i < ports[p].count; i++) {
            cur.tf.eip = ports[p].port == 0x20 ? 0x30006 : 0x30004;
            cur.tf.edx = ports[p].port; cur.tf.eax = 0x20;
            unsigned retired = v->perf.lean_exits;
            bool entry = step_entry(v);
            CHECK(!left && v->perf.lean_exits == retired + 1);
            CHECK(entry == (ports[p].port != 0xC4)); /* DMA stays on lean */
        }
    }
    CHECK(v->perf.lean_exits == lean + 68326 && v->perf.fast_exits == fast + 67962);
    CHECK(v->perf.pm_flags.lean_refused[DOSVM_LEAN_IDLE] == refused && !v->idle.depth);
    printf("fx-t26 recorded mix: exits=68326 fast=%u lean=%u idle_refused=%u PASS\n",
           v->perf.fast_exits - fast, v->perf.lean_exits - lean - (v->perf.fast_exits - fast),
           v->perf.pm_flags.lean_refused[DOSVM_LEAN_IDLE] - refused);
    g_cpu_vme = false; arch_vme_install(0, false);
    destroy(v, true); empty(); g_tsc_per_ms = saved_rate;
}
static void test_t26(const char *only)
{
    if (!strcmp(only, "vme") || !strcmp(only, "all")) test_t26_vme_poll();
    if (!strcmp(only, "irq") || !strcmp(only, "all")) test_t26_poll_irq();
    if (!strcmp(only, "mix") || !strcmp(only, "all")) test_t26_recorded_mix();
}
