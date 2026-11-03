/* TP/BP7 CRT calibration signature, real instruction execution and #DE
 * dispatch through production dosvm_trap. Only the BIOS-tick measurement's
 * returned count is supplied by a stub. No game payload is required.
 * Research: docs/validation/fx-rte200.md. SPDX-License-Identifier: GPL-2.0-only */
#define RTE200_START 0x300u
#define RTE200_DIV (RTE200_START + 14)
static const uint8_t rte200_code[] = {
    0xB8, 0xE4, 0xFF,                    /* MOV AX,-28 */
    0x99,                                /* CWD */
    0xE8, 0x29, 0x00,                    /* CALL DelayLoop (measurement stub) */
    0xF7, 0xD0, 0xF7, 0xD2,             /* NOT AX; NOT DX */
    0xB9, 0x37, 0x00,                    /* MOV CX,55 */
    0xF7, 0xF1,                          /* DIV CX */
    0xA3, 0x00, 0x09,                    /* MOV [0900h],AX (DelayCnt) */
    0xE6, 0xE8                           /* OUT E8h,AL: continuation checkpoint */
};
static struct dosvm *rte200_vm(bool pm)
{
    struct dosvm *v = dpmi_vm(true);
    v86_start();
    if (pm) enter(v, false);
    device_out(v, 0x21, 0xFF); device_out(v, 0xA1, 0xFF);
    v->monitor.pic[0].irr = v->monitor.pic[1].irr = 0;
    cur.tf.eip = RTE200_START;
    CHECK(!dosvm_write(v, cs_linear(v), rte200_code, sizeof(rte200_code)));
    return v;
}

/* Real/protected INT 0 must still see the original faulting IP. */
static void rte200_int0(struct dosvm *v, bool pm, uint32_t ip)
{
    uint16_t code = (uint16_t)cur.tf.cs;
    if (pm) v->dpmi.vec[0] = (struct dpmi_vec){.sel = code, .off = 0x780};
    else {
        const uint16_t ivt[] = {0x780, code};
        CHECK(!dosvm_write(v, 0, ivt, sizeof(ivt)));
    }
    unsigned logs = rte200_logs;
    uint32_t ax = cur.tf.eax, dx = cur.tf.edx;
    cur.tf.eip = ip;
    step(v, 0, 0);
    CHECK(cur.tf.cs == code && cur.tf.eip == 0x780 && rte200_logs == logs &&
          cur.tf.eax == ax && cur.tf.edx == dx);
    uint16_t saved_ip;
    uint32_t base = pm ? seg_base(v, (uint16_t)cur.tf.user_ss) : cur.tf.user_ss << 4;
    CHECK(!dosvm_read(v, base + (uint16_t)cur.tf.user_esp, &saved_ip, 2) && saved_ip == ip);
}

static void rte200_rejections(void)
{
    for (unsigned pm = 0; pm < 2; pm++) {
        /* One changed fixed byte at a time, including the store opcode. */
        for (unsigned i = 0; i < 17; i++) {
            if (i == 5 || i == 6) continue;  /* linked CALL displacement */
            struct dosvm *v = rte200_vm(pm);
            uint8_t changed = rte200_code[i] ^ 1;
            CHECK(!dosvm_write(v, cs_linear(v) + i, &changed, 1));
            cur.tf.eax = 0x13572468; cur.tf.edx = 0x24680037; cur.tf.ecx = 55;
            rte200_int0(v, pm, RTE200_DIV);
            destroy(v, true); empty();
        }
        /* Unrelated DIV BX overflow, zero divisor, nonoverflow and IP bounds. */
        for (unsigned i = 0; i < 5; i++) {
            struct dosvm *v = rte200_vm(pm);
            cur.tf.eax = 0x13572468; cur.tf.edx = 0x24680037; cur.tf.ecx = 55;
            uint32_t ip = RTE200_DIV;
            if (!i) {
                uint8_t divbx[] = {0xF7, 0xF3}; cur.tf.ebx = 55;
                CHECK(!dosvm_write(v, cs_linear(v) + 14, divbx, sizeof(divbx)));
            } else if (i == 1) cur.tf.ecx = 0;
            else if (i == 2) cur.tf.edx = 54;
            else ip = i == 3 ? 1 : 0xFFFC;
            rte200_int0(v, pm, ip);
            destroy(v, true); empty();
        }
    }
    struct dosvm *v = rte200_vm(true);
    uint16_t cs = (uint16_t)cur.tf.cs;
    uint32_t desc[2]; memcpy(desc, v->dpmi.ldt[cs >> 3], sizeof(desc));
    cur.tf.eip = RTE200_DIV; cur.tf.ecx = 55; cur.tf.edx = 55;
    struct v86_frame f = cur, before = cur;
    /* Identical bytes in a default-32-bit CS do not encode this CRT. */
    v->dpmi.ldt[cs >> 3][1] |= 1u << 22;
    CHECK(!dosvm_compat_rte200(v, &f) && !memcmp(&f, &before, sizeof(f)));
    memcpy(v->dpmi.ldt[cs >> 3], desc, sizeof(desc));
    /* Signature extends beyond the selector limit. */
    dpmi_desc_set(v->dpmi.ldt[cs >> 3], seg_base(v, cs), RTE200_DIV + 1, 0xFA, 0);
    CHECK(!dosvm_compat_rte200(v, &f) && !memcmp(&f, &before, sizeof(f)));
    memcpy(v->dpmi.ldt[cs >> 3], desc, sizeof(desc));
    /* Never invoked as a workaround for another exception or software INT. */
    f.tf.vector = 13; before = f;
    CHECK(!dosvm_compat_rte200(v, &f) && !memcmp(&f, &before, sizeof(f)));
    destroy(v, true); empty();
}

#ifdef CIUKI_DOSVM_GUEST_CPU
static int rte200_cpu(struct dosvm *v, struct gcpu_event *ev)
{
    bool pm = in_pm();
    struct gcpu_state s = {.eax=cur.tf.eax, .ebx=cur.tf.ebx, .ecx=cur.tf.ecx, .edx=cur.tf.edx,
        .esi=cur.tf.esi, .edi=cur.tf.edi, .ebp=cur.tf.ebp, .esp=cur.tf.user_esp,
        .eip=cur.tf.eip, .eflags=cur.tf.eflags, .cs=cur.tf.cs, .ss=cur.tf.user_ss,
        .ds=pm ? cur.tf.ds : cur.ds, .es=pm ? cur.tf.es : cur.es,
        .fs=pm ? cur.tf.fs : cur.fs, .gs=pm ? cur.tf.gs : cur.gs,
        .ldt_limit=DPMI_LDT_ENTRIES * 8 - 1, .pm=pm};
    if_cpu_vm = v;
    int rc = gcpu_run(&s, 32, ev);
    cur.tf.eax=s.eax; cur.tf.ebx=s.ebx; cur.tf.ecx=s.ecx; cur.tf.edx=s.edx;
    cur.tf.esi=s.esi; cur.tf.edi=s.edi; cur.tf.ebp=s.ebp; cur.tf.user_esp=s.esp;
    cur.tf.eip=s.eip; cur.tf.eflags=s.eflags | (pm ? 0 : V86_VM);
    return rc;
}
static void rte200_execution(void)
{
    const struct gcpu_ops ops = {if_cpu_read, if_cpu_write, if_cpu_descriptor, if_cpu_unexpected, 0};
    gcpu_init(&ops);
    /* Below/at overflow, just at the maximum valid quotient, and maximum
     * calibration count. The same input is checked in V86 and PM16. */
    const uint32_t counts[] = {55u * 1000, 55u * 65536 - 1, 55u * 65536, 0xFFFFFFFFu};
    for (unsigned pm = 0; pm < 2; pm++) for (unsigned n = 0; n < sizeof(counts) / sizeof(counts[0]); n++) {
        struct dosvm *v = rte200_vm(pm);
        uint32_t base = cs_linear(v) - RTE200_START;
        uint32_t raw = ~counts[n];
        const uint8_t measurement[] = {0xB8, raw, raw >> 8, 0xBA, raw >> 16, raw >> 24, 0xC3};
        CHECK(!dosvm_write(v, base + RTE200_START + 0x30, measurement, sizeof(measurement)));
        cur.tf.eax = 0xABCD0000; cur.tf.edx = 0xDCBA0000;
        cur.tf.ebx = 0x12345678; cur.tf.ecx = 0x56780000;
        unsigned logs = rte200_logs, exceptions = v->dpmi.stats.exceptions;
        struct gcpu_event ev;
        bool overflow = counts[n] / 55 > 0xFFFF;
        CHECK(rte200_cpu(v, &ev) == (overflow ? GCPU_FAULT : GCPU_TRAP));
        if (overflow) {
            CHECK(ev.vector == 0 && ev.fault && cur.tf.eip == RTE200_DIV);
            struct v86_frame before = cur;
            step(v, ev.vector, ev.err);
            CHECK(cur.tf.eip == RTE200_DIV + 2 && cur.tf.eax == 0xABCDFFFF &&
                  cur.tf.edx == before.tf.edx && cur.tf.ecx == before.tf.ecx &&
                  cur.tf.ebx == before.tf.ebx && cur.tf.user_esp == before.tf.user_esp &&
                  cur.tf.user_ss == before.tf.user_ss && cur.tf.cs == before.tf.cs &&
                  (cur.tf.eflags & 0xFFFF) == (before.tf.eflags & 0xFFFF) &&
                  rte200_logs == logs + 1 && strstr(rte200_log, ":030e vm=") &&
                  v->dpmi.stats.exceptions == exceptions && !v->dpmi.depth);
            CHECK(rte200_cpu(v, &ev) == GCPU_TRAP);
        }
        CHECK(ev.vector == 13 && cur.tf.eip == RTE200_START + 19);
        uint16_t stored;
        uint32_t ds = pm ? seg_base(v, (uint16_t)cur.tf.ds) : cur.ds << 4;
        CHECK(!dosvm_read(v, ds + 0x900, &stored, sizeof(stored)) &&
              stored == (overflow ? 0xFFFF : counts[n] / 55));
        CHECK(rte200_logs == logs + overflow);
        uint8_t after[sizeof(rte200_code)];
        CHECK(!dosvm_read(v, base + RTE200_START, after, sizeof(after)) &&
              !memcmp(after, rte200_code, sizeof(after)));
        destroy(v, true); empty();
    }
    /* Real CPU divide faults with an unrelated DIV operand or a single
     * changed calibration byte must reach the existing INT 0 route. */
    for (unsigned pm = 0; pm < 2; pm++) for (unsigned other = 0; other < 2; other++) {
        struct dosvm *v = rte200_vm(pm);
        uint32_t base = cs_linear(v) - RTE200_START;
        const uint8_t measurement[] = {0xB8, 0, 0, 0xBA, 0, 0, 0xC3};
        CHECK(!dosvm_write(v, base + RTE200_START + 0x30, measurement, sizeof(measurement)));
        uint8_t changed = other ? 0xF3 : 0xE5; /* DIV BX, or MOV AX,-27 */
        CHECK(!dosvm_write(v, base + RTE200_START + (other ? 15 : 1), &changed, 1));
        cur.tf.ebx = 55;
        struct gcpu_event ev;
        CHECK(rte200_cpu(v, &ev) == GCPU_FAULT && ev.vector == 0 && ev.fault && cur.tf.eip == RTE200_DIV);
        rte200_int0(v, pm, RTE200_DIV);
        destroy(v, true); empty();
    }
    gcpu_done(); if_cpu_vm = 0;
    puts("fx-rte200 CPU: real CRT calibration divides, clamps only on overflow and continues to DelayCnt store; V86/PM16 PASS");
}
#endif
static void test_rte200(void)
{
#ifdef CIUKI_DOSVM_GUEST_CPU
    rte200_execution();
#else
    CHECK(!"fx-rte200 needs libx86emu to verify real CRT instruction execution");
#endif
    rte200_rejections();
    puts("fx-rte200: near misses, unrelated DIV, zero divisor, code size and bounds retain INT 0/exception delivery PASS");
}
