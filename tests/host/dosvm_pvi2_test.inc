/* fx-t24-pvi2: reason accounting and bounded, ownerless CLI/NOP windows.
 * Synthetic instruction traces only; no commercial game code.
 * SPDX-License-Identifier: GPL-2.0-only */
static void pvi2_refused(struct dosvm *v, enum dosvm_pvi_refusal why)
{
    struct dosvm_pm_flags_count before = v->perf.pm_flags;
    unsigned allocations = allocation_calls;
    dospm_return(v);
    CHECK(!pvi_installed() && !v->pvi_live && allocation_calls == allocations);
    CHECK(v->perf.pm_flags.pvi_checks == before.pvi_checks + 1);
    for (unsigned i = 0; i < DOSVM_PVI_REFUSALS; i++)
        CHECK(v->perf.pm_flags.pvi_refused[i] == before.pvi_refused[i] + (i == (unsigned)why));
}
static void test_pvi2_reasons(void)
{
    for (unsigned bits = 0; bits < 2; bits++) {
        struct dosvm *v = dpmi_vm(true); g_cpu_vme = true;
        dospm_region(v, bits != 0);
        struct v86_frame original = cur;
#define PVI2_REASON(field, value, reason) do { \
    __typeof__(v->field) saved = v->field; v->field = (value); \
    pvi2_refused(v, reason); v->field = saved; cur = original; \
} while (0)
        PVI2_REASON(vme_allowed, false, DOSVM_PVI_CONFIG);
        g_cpu_vme = false; pvi2_refused(v, DOSVM_PVI_CONFIG); g_cpu_vme = true; cur = original;
        PVI2_REASON(frame_pm, false, DOSVM_PVI_STATE);
        v86_set_vif(&v->monitor, true); pvi2_refused(v, DOSVM_PVI_IF_ON);
        v86_set_vif(&v->monitor, false); cur = original;
        PVI2_REASON(network_attached, true, DOSVM_PVI_PENDING);
        PVI2_REASON(dpmi.if_traced, false, DOSVM_PVI_RECOVERY);
        PVI2_REASON(dpmi.if_restore_step, true, DOSVM_PVI_RECOVERY);
        PVI2_REASON(dpmi.armed[0].client, v->dpmi.clients + 1, DOSVM_PVI_OWNERSHIP);
        PVI2_REASON(dpmi.armed[0].stack, true, DOSVM_PVI_OWNERSHIP);
#undef PVI2_REASON
        static const struct {
            uint8_t code[4]; enum dosvm_pvi_refusal why;
        } cases[] = {
            {{0xFA, 0x66, 0xFA, 0xFB}, DOSVM_PVI_PREFIX},
            {{0xFA, 0xEB, 0, 0xFB}, DOSVM_PVI_NO_STI},
            {{0xFA, 0x9D, 0xFA, 0xFB}, DOSVM_PVI_RESTORE},
            {{0xFA, 0xCF, 0xFA, 0xFB}, DOSVM_PVI_RESTORE},
            {{0xFA, 0x17, 0xFA, 0xFB}, DOSVM_PVI_SS_LOAD},
            {{0xFA, 0x8E, 0xD0, 0xFB}, DOSVM_PVI_SS_LOAD},
            {{0xFA, 0x0F, 0xB2, 0}, DOSVM_PVI_SS_LOAD},
            {{0xFA, 0x8E, 0xD8, 0xFB}, DOSVM_PVI_NO_STI},
            {{0x90, 0x90, 0xFB, 0x90}, DOSVM_PVI_NO_CLI},
        };
        for (unsigned i = 0; i < ARRAY_SIZE(cases); i++) {
            CHECK(!dosvm_write(v, cs_linear(v), cases[i].code, sizeof(cases[i].code)));
            pvi2_refused(v, cases[i].why);
        }
        uint8_t code[129]; memset(code, 0x90, sizeof(code)); code[0] = 0xFA; code[128] = 0xFB;
        CHECK(!dosvm_write(v, cs_linear(v), code, sizeof(code)));
        pvi2_refused(v, DOSVM_PVI_LENGTH);
        code[127] = 0xFB; CHECK(!dosvm_write(v, cs_linear(v), code, sizeof(code)));
        dospm_return(v); CHECK(pvi_installed()); /* last permitted byte with NOPs */
        uint32_t base = cs_linear(v) - cur.tf.eip;
        cur.tf.eip = 0xFFF;
        const uint8_t run[] = {0xFA, 0x90, 0xFB};
        CHECK(!dosvm_write(v, cs_linear(v), run, sizeof(run)));
        uint32_t *pte = window_pte(v, base + 0x1000), saved = *pte;
        for (unsigned bad = 0; bad < 3; bad++) {
            *pte = bad == 0 ? 0 : bad == 1 ? saved | PTE_BORROWED : saved & ~PTE_U;
            pvi2_refused(v, DOSVM_PVI_NONRESIDENT);
        }
        *pte = saved;
        cur.tf.eip = 0xFFFF;
        CHECK(!dosvm_write(v, cs_linear(v), run, sizeof(run)));
        pvi2_refused(v, DOSVM_PVI_LENGTH);
        if (!bits) {
            dpmi_desc_set(v->dpmi.ldt[cur.tf.cs >> 3], base, 0x1FFFF, 0xFA, 0);
            pvi2_refused(v, DOSVM_PVI_LENGTH);
        }
        destroy(v, true); empty(); g_cpu_vme = false;
    }
    puts("PVI2: all refusal reasons, SS variants, resident-only NOP proof, budget/limit/wrap, no allocations PASS");
}
static void test_pvi2_plain(void)
{
    for (unsigned bits = 0; bits < 2; bits++) {
        struct dosvm *v = dpmi_vm(true); g_cpu_vme = true;
        v86_start(); enter(v, bits != 0); perfdos_settled(v);
        perfdos_code(v, bits != 0, 0xFFFF, 0x700);
        /* First CLI traps. No flags image exists; the remaining run has
         * no instruction that can restore flags, change SP or write code. */
        const uint8_t code[] = {0xFA, 0x90, 0xFA, 0x90, 0xFB, 0x90};
        CHECK(!dosvm_write(v, cs_linear(v), code, sizeof(code)));
        dospm_return(v); CHECK(!pvi_installed()); /* IF still enabled */
        unsigned cli_before = v->perf.pm_flags.cli;
        step(v, 13, 0);
        CHECK(v->perf.pm_flags.cli == cli_before + 1 && !v->dpmi.if_armed);
        CHECK(pvi_installed() && v->pvi_live && (vme_cr4 & 3u) == 2u);
        CHECK(dospm_native(0x90) && dospm_native(0xFA) && dospm_native(0x90));
        CHECK(!v86_vif(&v->monitor) && !(cur.tf.eflags & V86_VIF));
        struct v86_frame before = cur;
        CHECK(!dospm_native(0xFB) && !memcmp(&before, &cur, sizeof(cur)));
        step(v, 13, 0);
        CHECK(v86_vif(&v->monitor) && v->dpmi.shadow && !pvi_installed());
        CHECK(v->perf.pm_flags.cli == cli_before + 1 && v->perf.pm_flags.pvi_gp == 1);
        destroy(v, true); empty(); g_cpu_vme = false;
    }
    puts("PVI2: first CLI monitored, ownerless CLI/NOP run installs CR4.PVI, terminal STI faults before retirement PM16/PM32 PASS");
}
static void test_pvi2_accounting(void)
{
    static const char *const reasons[] = {"config", "state", "if_on", "pending", "recovery", "ownership",
        "prefix", "nonresident", "no_sti", "ss_load", "restore", "length", "no_cli"};
    CHECK(ARRAY_SIZE(reasons) == DOSVM_PVI_REFUSALS);
    struct dosvm *v = create();
    g_tsc_per_ms = 1000; fake_tsc = 1000;
    v->perf.pm_flags.pvi_checks = 100;
    for (unsigned i = 0; i < DOSVM_PVI_REFUSALS; i++) v->perf.pm_flags.pvi_refused[i] = i + 1;
    unsigned disk = pvi_row_count, serial = pvi_serial_count;
    g_ticks += DOSVM_PERF_INTERVAL; dosvm_perf_report(v);
    CHECK(pvi_row_count == disk + DOSVM_PVI_REFUSALS + 1);
    CHECK(pvi_serial_count == serial + DOSVM_PVI_REFUSALS + 1);
    for (unsigned i = 0; i <= DOSVM_PVI_REFUSALS; i++) {
        const char *row = pvi_rows[(disk + i) % ARRAY_SIZE(pvi_rows)];
        const char *log = pvi_serial[(serial + i) % ARRAY_SIZE(pvi_serial)];
        if (!i) { CHECK(strstr(row, "checks=100 enabled=0") && strstr(log, "checks=100 enabled=0")); }
        else {
            char expected[80]; snprintf(expected, sizeof(expected), "reason=%s refused=%u", reasons[i - 1], i);
            CHECK(strstr(row, expected) && strstr(log, expected));
        }
    }
    v->perf.pm_flags.pvi_checks += 3;
    v->perf.pm_flags.pvi_refused[DOSVM_PVI_PREFIX] += 3;
    g_ticks += DOSVM_PERF_INTERVAL; dosvm_perf_report(v);
    CHECK(v->perf.sample[1].pm_flags.pvi_checks == 3);
    for (unsigned i = 0; i < DOSVM_PVI_REFUSALS; i++)
        CHECK(v->perf.sample[1].pm_flags.pvi_refused[i] == (i == DOSVM_PVI_PREFIX ? 3u : 0u));
    /* Worst-width records remain under the production 240-byte limit. */
    struct dosvm_perf_sample sample = {0}; struct dosvm_disk_cost cost = {0};
    sample.pm_flags.pvi_checks = sample.pm_flags.pvi_returns = UINT32_MAX;
    for (unsigned i = 0; i < DOSVM_PVI_REFUSALS; i++) sample.pm_flags.pvi_refused[i] = UINT32_MAX;
    perf_live(v, &sample, UINT32_MAX, &cost);
    v->perf.pm_flags.pvi_checks = UINT32_MAX - 1;
    v->perf.pm_flags.pvi_refused[DOSVM_PVI_LENGTH] = UINT32_MAX - 1;
    g_ticks += DOSVM_PERF_INTERVAL; dosvm_perf_report(v);
    v->perf.pm_flags.pvi_checks += 3; v->perf.pm_flags.pvi_refused[DOSVM_PVI_LENGTH] += 3;
    g_ticks += DOSVM_PERF_INTERVAL; dosvm_perf_report(v);
    CHECK(v->perf.sample[3].pm_flags.pvi_checks == 3 &&
          v->perf.sample[3].pm_flags.pvi_refused[DOSVM_PVI_LENGTH] == 3);
    destroy(v, true); empty(); g_tsc_per_ms = 0;
    puts("PVI2: all serial/disk reasons, five-second deltas, rollover and maximum-width record bounds PASS");
}
static void test_pvi2_plain_irq(void)
{
    for (unsigned bits = 0; bits < 2; bits++) for (unsigned native = 0; native < 2; native++)
    for (unsigned irq_at = 1; irq_at <= 4; irq_at++) {
        struct dosvm *v = dpmi_vm(true); g_cpu_vme = true; v->vme_allowed = native;
        v86_start(); enter(v, bits != 0); perfdos_settled(v);
        perfdos_code(v, bits != 0, 0xFFFF, 0x700);
        const uint8_t code[] = {0xFA, 0x90, 0xFA, 0x90, 0xFB, 0x90};
        CHECK(!dosvm_write(v, cs_linear(v), code, sizeof(code)));
        v->dpmi.vec[8] = (struct dpmi_vec){.sel=(uint16_t)cur.tf.cs, .off=0x900};
        step(v, 13, 0);
        CHECK(pvi_installed() == !!native && !v->dpmi.if_armed);
        for (unsigned i = 1; i <= 4; i++) {
            if (i == irq_at) {
                v->monitor.pic[0].imr = 0xFE;
                CHECK(dosvm_irq_raise(dosvm_key(v), 0));
                step(v, 0x20, 0); /* real monitor entry from the current CPU frame */
                CHECK(!pvi_installed() && !v86_vif(&v->monitor));
                CHECK(!v->monitor.stats.delivered[0]);
            }
            if (code[i] == 0x90) {
                if (!dospm_native(0x90)) cur.tf.eip++;
                if (cur.tf.eflags & V86_TF) { debug_dr6 = 1u << 14; step(v, 1, 0); }
            } else if (!dospm_native(code[i])) step(v, 13, 0);
            CHECK(!v->monitor.stats.delivered[0]);
            CHECK(v86_vif(&v->monitor) == (i == 4));
        }
        CHECK(v->dpmi.shadow && (cur.tf.eflags & V86_TF));
        cur.tf.eip++; debug_dr6 = 1u << 14; step(v, 1, 0);
        CHECK(v->monitor.stats.delivered[0] == 1 && cur.tf.eip == 0x900);
        CHECK(!pvi_installed() && !v->dpmi.stats.exceptions);
        destroy(v, true); empty(); g_cpu_vme = false;
    }
    puts("PVI2: ownerless live-PVI IRQ at every CLI/NOP/STI boundary, recovery fallback and exact virtual STI shadow PM16/PM32 PASS");
}
static void test_pvi2_trace(void)
{
    /* Recorded synthetic trace, aggregate-matched to img23 Warcraft II
     * gen=62081 n=2: 9697*(CLI;STI) + 13866*(CLI;NOP;CLI;NOP;STI)
     * + 24635*STI. The directive's gen=57754 is Duke Nukem 3D.
     * This chooses an eligible location for each of the 13866 redundant CLI
     * observations. The log has no opcode trace: these are constructed
     * opportunities, an upper-bound model, not recovered game execution. */
    static const struct { unsigned repeat, length; uint8_t code[6]; } trace[] = {
        {9697, 3, {0xFA, 0xFB, 0x90}},
        {13866, 6, {0xFA, 0x90, 0xFA, 0x90, 0xFB, 0x90}},
        {24635, 2, {0xFB, 0x90}},
    };
    for (unsigned bits = 0; bits < 2; bits++) {
        unsigned exits[2];
        for (unsigned native = 0; native < 2; native++) {
            struct dosvm *v = dpmi_vm(true); g_cpu_vme = true; v->vme_allowed = native;
            v86_start(); enter(v, bits != 0); perfdos_settled(v);
            perfdos_code(v, bits != 0, 0xFFFF, 0x700);
            uint32_t start = cur.tf.eip;
            unsigned native_cli = 0;
            for (unsigned row = 0; row < ARRAY_SIZE(trace); row++) {
                cur.tf.eip = start;
                CHECK(!dosvm_write(v, cs_linear(v), trace[row].code, trace[row].length));
                for (unsigned n = 0; n < trace[row].repeat; n++) {
                    cur.tf.eip = start;
                    for (unsigned i = 0; i < trace[row].length; i++) {
                        uint8_t op = trace[row].code[i];
                        if (op == 0x90) {
                            if (!dospm_native(op)) cur.tf.eip++;
                            if (cur.tf.eflags & V86_TF) { debug_dr6 = 1u << 14; step(v, 1, 0); }
                        } else if (op == 0xFA && dospm_native(op)) native_cli++;
                        else step(v, 13, 0);
                        CHECK(cur.tf.eip == start + i + 1);
                    }
                    /* With no pending IRQ the monitor need not plant TF
                     * for the STI shadow. A physical timer after the NOP
                     * observes its completion through the production path. */
                    if (v->dpmi.shadow) step(v, 0x20, 0);
                    CHECK(v86_vif(&v->monitor) && !v->dpmi.if_armed && !v->dpmi.shadow);
                }
            }
            CHECK(v->perf.pm_flags.cli == 37429u - native_cli && v->perf.pm_flags.sti == 48198);
            CHECK(native_cli == (native ? 13866u : 0u));
            exits[native] = v->perf.pm_flags.cli + v->perf.pm_flags.sti;
            destroy(v, true); empty(); g_cpu_vme = false;
        }
        printf("PVI2 synthetic Warcraft-like trace PM%u: flags exits=%u->%u avoided=%u (aggregate-matched upper bound, not hardware)\n",
            bits ? 32 : 16, exits[0], exits[1], exits[0] - exits[1]);
    }
}
static void test_pvi2(void)
{
    test_pvi2_reasons(); test_pvi2_plain(); test_pvi2_plain_irq();
    test_pvi2_accounting(); test_pvi2_trace();
}
