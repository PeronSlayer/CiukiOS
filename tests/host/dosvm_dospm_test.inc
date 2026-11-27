/* Production guarded PVI policy and transports; independent CPU oracle.
 * These are host instruction models, not native CPU/PVI measurements.
 * SPDX-License-Identifier: GPL-2.0-only */
static bool pvi_installed(void) { return (vme_cr4 & 3u) == 2u; }
static void dospm_return(struct dosvm *v)
{ cli(); vme_return(v, &cur); sti(); }
static void dospm_import(struct dosvm *v, unsigned vector)
{
    cur.tf.vector = vector;
    g_current = v->task; v->continuation = 1;
    cli(); dosvm_vme_enter(&cur.tf); sti(); g_current = &caller;
    cur.tf.vector = 0;
}
/* Intel SDM 23.4/CLI/STI: a native CLI changes only VIF, and a pending
 * virtual interrupt faults before STI retires. Check the general GP rule
 * even for non-flag instructions. No monitor code is called by this oracle. */
static bool dospm_native(uint8_t op)
{
    if (!pvi_installed() || (cur.tf.eflags & V86_VM) || (cur.tf.cs & 3) != 3 ||
        (cur.tf.eflags & 0x3000u) == 0x3000u ||
        (cur.tf.eflags & (V86_VIF | V86_VIP)) == (V86_VIF | V86_VIP)) return false;
    if (op == 0xFA) cur.tf.eflags &= ~V86_VIF;
    else if (op == 0xFB) {
        if (cur.tf.eflags & V86_VIP) return false;
        cur.tf.eflags |= V86_VIF;
    } else if (op != 0x90) return false;
    cur.tf.eip++;
    return true;
}
static void dospm_region(struct dosvm *v, bool bits)
{
    v86_start(); enter(v, bits); perfdos_settled(v);
    perfdos_code(v, bits, 0xFFFFu, 0x3FF);
    const uint8_t code[] = {0x9C, 0x58, 0xFA, 0xFA, 0xFB, 0x90, 0x90};
    CHECK(!dosvm_write(v, cs_linear(v), code, sizeof(code)));
    /* Native PUSHF precedes the first trapped CLI. CS.D selects its size. */
    uint32_t image = (cur.tf.eflags & 0x00240CD5u) | V86_IF | 2u;
    cur.tf.eax = image; /* CPU PUSHF; POP (E)AX leaves an unlocated image. */
    cur.tf.eip += 2;
    step(v, 13, 0);
    CHECK(v->dpmi.if_armed == 1 && !v86_vif(&v->monitor));
}
static void test_dospm_policy(void)
{
    for (unsigned bits = 0; bits < 2; bits++) for (unsigned cpu = 0; cpu < 2; cpu++)
    for (unsigned disabled = 0; disabled < 2; disabled++) {
        struct dosvm *v = dpmi_vm(true);
        g_cpu_vme = cpu != 0; v->vme_allowed = !disabled;
        dospm_region(v, bits != 0);
        bool enabled = cpu && !disabled;
        CHECK(pvi_installed() == enabled && v->pvi_live == enabled && !v->vme_live);
        CHECK((cur.tf.eflags & (V86_VIF | V86_VIP)) == (enabled ? V86_VIP : 0));
        CHECK((cur.tf.eflags & (V86_IF | 0x7000u)) == V86_IF);
        CHECK(v->perf.pm_flags.cli == 1 && v->perf.pm_flags.cli_armed == 1);
        if (enabled) {
            CHECK(dospm_native(0xFA)); /* redundant CLI retires with no exit */
            CHECK(cur.tf.eip == 0x403 && !v86_vif(&v->monitor));
            struct v86_frame before = cur;
            CHECK(!dospm_native(0xFB) && !memcmp(&before, &cur, sizeof(cur)));
        } else step(v, 13, 0);
        step(v, 13, 0); /* STI must still take the normal ordering path */
        CHECK(v86_vif(&v->monitor) && v->dpmi.shadow && cur.tf.eip == 0x404);
        CHECK(!pvi_installed() && !v->pvi_live && !(cur.tf.eflags & (V86_VIF | V86_VIP)));
        CHECK(v->perf.pm_flags.cli == (enabled ? 1u : 2u) && v->perf.pm_flags.sti == 1);
        CHECK(v->perf.pm_flags.cli_off == !enabled);
        /* The API uses virtual state, not the physical IF or old VIP. */
        int31(v, 0x0900); CHECK((uint8_t)cur.tf.eax == 1 && !v86_vif(&v->monitor));
        int31(v, 0x0902); CHECK(!(uint8_t)cur.tf.eax);
        int31(v, 0x0901); CHECK(!(uint8_t)cur.tf.eax && v86_vif(&v->monitor));
        destroy(v, true); empty(); g_cpu_vme = false;
    }
    puts("DOS PM: PM16/PM32, CPUID and per-program opt-out, first CLI repair, redundant CLI and guarded STI PASS");
}
static void test_dospm_transport(void)
{
    struct dosvm *v = dpmi_vm(true); g_cpu_vme = true;
    dospm_region(v, true); CHECK(pvi_installed());
    static const unsigned vectors[] = {13, 14, 1, 3, 0x20, 0x27, 0x80};
    for (unsigned i = 0; i < ARRAY_SIZE(vectors); i++) for (unsigned vif = 0; vif < 2; vif++) {
        v86_set_vif(&v->monitor, false); dospm_return(v); CHECK(pvi_installed());
        /* Import the CPU frame even when the software value is stale.
         * IF-set is a defensive transport case, not an allowed native STI. */
        cur.tf.eflags = (cur.tf.eflags & ~V86_VIF) | (vif ? V86_VIF : 0);
        dospm_import(v, vectors[i]);
        CHECK(v86_vif(&v->monitor) == !!vif && !v->pvi_live && !pvi_installed());
        v86_set_vif(&v->monitor, !vif);
        dospm_import(v, vectors[i]); CHECK(v86_vif(&v->monitor) == !vif); /* once only */
    }
    v86_set_vif(&v->monitor, false); dospm_return(v);
    struct v86_frame saved;
    dosvm_context_save(v, &saved, &cur);
    CHECK(!(saved.tf.eflags & (V86_VIF | V86_VIP))); /* current PIC, not guarded VIP */
    saved.tf.eflags |= V86_VIP;
    dospm_import(v, 14); dosvm_context_restore(v, &cur, &saved);
    CHECK(!v86_vif(&v->monitor) && !(cur.tf.eflags & (V86_VIF | V86_VIP)));
    dospm_return(v); CHECK(pvi_installed());
    cli(); dosvm_task_switch(&caller); sti(); CHECK(!(vme_cr4 & 3));
    cli(); dosvm_task_switch(v->task); sti(); CHECK(pvi_installed());
    for (unsigned n = 0; n < 32; n++) CHECK(g_tss.int_redirection[n] == 0xFF);
    /* General VIF+VIP #GP must not retire even an ordinary NOP. */
    cur.tf.eflags |= V86_VIF;
    struct v86_frame before = cur;
    CHECK(!dospm_native(0x90) && !memcmp(&before, &cur, sizeof(cur)));
    dospm_import(v, 13);
    CHECK(v86_vif(&v->monitor)); dospm_return(v); CHECK(!pvi_installed());
    destroy(v, true); empty(); g_cpu_vme = false;
    puts("DOS PM: VIF before GP/PF/DB/IRQ/syscall dispatch, once-only import, suspended flags, stale VIP and task isolation PASS");
}
static void test_dospm_guards(void)
{
    struct dosvm *v = dpmi_vm(true); g_cpu_vme = true;
    dospm_region(v, true); CHECK(pvi_installed());
    struct v86_frame original = cur;
    /* Public/guest flags must never select physical IF/IOPL/NT for PVI. */
    const uint32_t forbidden[] = {V86_TF, 0x1000u, 0x2000u, 0x4000u, V86_VM};
    for (unsigned n = 0; n < ARRAY_SIZE(forbidden); n++) {
        cur = original; cur.tf.eflags |= forbidden[n]; dospm_return(v); CHECK(!pvi_installed());
    }
    cur = original; cur.tf.eflags &= ~V86_IF; dospm_return(v); CHECK(!pvi_installed());
    cur = original;
#define PVI_REFUSE(field, value) do { \
    __typeof__(v->field) old = v->field; v->field = (value); \
    dospm_return(v); CHECK(!pvi_installed()); v->field = old; cur = original; \
} while (0)
    PVI_REFUSE(dpmi.active, false);
    PVI_REFUSE(dpmi.if_traced, false); PVI_REFUSE(dpmi.shadow, true);
    PVI_REFUSE(dpmi.client_tf, true); PVI_REFUSE(dpmi.if_waiting, true);
    PVI_REFUSE(dpmi.if_step, true); PVI_REFUSE(dpmi.if_restore_step, true);
    PVI_REFUSE(dpmi.return_steps, 1); PVI_REFUSE(dpmi.return_step, true);
    PVI_REFUSE(dpmi.return_replan, true); PVI_REFUSE(dpmi.dr7, 1);
    PVI_REFUSE(network_attached, true);
    PVI_REFUSE(dpmi.armed[0].client, v->dpmi.clients + 1);
    PVI_REFUSE(dpmi.armed[0].depth, v->dpmi.depth + 1);
    PVI_REFUSE(dpmi.armed[0].stack, true);
#undef PVI_REFUSE
    v->dpmi.if_armed = 2;
    v->dpmi.armed[1] = (struct dpmi_armed){.stack=true, .client=v->dpmi.clients, .depth=v->dpmi.depth + 1};
    dospm_return(v); CHECK(!pvi_installed()); /* another depth can still enclose this image */
    v->dpmi.armed[1].popped = true;
    dospm_return(v); CHECK(pvi_installed()); /* an observed pop cannot become enclosing again */
    v->dpmi.if_armed = 1; cur = original;
    uint8_t nop = 0x90, saved_op = 0xFA;
    CHECK(!dosvm_write(v, cs_linear(v), &nop, 1));
    dospm_return(v); CHECK(!pvi_installed()); /* do not pay CR4 cost without a CLI */
    CHECK(!dosvm_write(v, cs_linear(v), &saved_op, 1));
    v->monitor.pic[0].imr = 0xFE; v->monitor.pic[0].irr = 1;
    dospm_return(v); CHECK(!pvi_installed());
    v->monitor.pic[0].irr = 0;
    v->mouse.mask = v->mouse.pending_mask = 1;
    dospm_return(v); CHECK(!pvi_installed());
    v->mouse.mask = v->mouse.pending_mask = 0;
    v86_set_vif(&v->monitor, true); dospm_return(v); CHECK(!pvi_installed());
    destroy(v, true); empty(); g_cpu_vme = false;
    puts("DOS PM: pending PIC/mouse, flags, recovery, stepping, callbacks and compatibility guards PASS");
}
static void test_dospm_run_proof(void)
{
    for (unsigned bits = 0; bits < 2; bits++) {
        struct dosvm *v = dpmi_vm(true); g_cpu_vme = true;
        dospm_region(v, bits != 0);
        uint32_t base = cs_linear(v) - cur.tf.eip;
        uint8_t code[129]; memset(code, 0xFA, sizeof(code));
        cur.tf.eip = 0x700;
        /* Accept the last byte inside the budget, refuse the first byte
         * outside it, and never enable PVI just for an immediate STI. */
        const unsigned ends[] = {0, 1, 127, 128};
        for (unsigned i = 0; i < ARRAY_SIZE(ends); i++) {
            memset(code, 0xFA, sizeof(code)); code[ends[i]] = 0xFB;
            CHECK(!dosvm_write(v, cs_linear(v), code, sizeof(code)));
            dospm_return(v); CHECK(pvi_installed() == (ends[i] && ends[i] < 128));
        }
        static const uint8_t refused[] = {0x9C, 0x9D, 0xCF, 0x8E, 0x17, 0xEB,
            0xE9, 0xFF, 0x66, 0x67, 0xF0, 0xF2, 0xF3, 0x26, 0x2E, 0x36, 0x3E, 0x64, 0x65};
        for (unsigned i = 0; i < ARRAY_SIZE(refused); i++) {
            const uint8_t run[] = {0xFA, refused[i], 0xFA, 0xFB};
            CHECK(!dosvm_write(v, cs_linear(v), run, sizeof(run)));
            dospm_return(v); CHECK(!pvi_installed());
        }
        /* A terminal byte on a nonresident/borrowed page must not be
         * fetched through P2V or faulted in while returning IRQ-off. */
        cur.tf.eip = 0xFFF;
        const uint8_t run[] = {0xFA, 0xFB};
        CHECK(!dosvm_write(v, cs_linear(v), run, sizeof(run)));
        uint32_t *pte = window_pte(v, base + 0x1000), saved = *pte;
        for (unsigned bad = 0; bad < 3; bad++) {
            *pte = bad == 0 ? 0 : bad == 1 ? saved | PTE_BORROWED : saved & ~PTE_U;
            unsigned calls = allocation_calls;
            dospm_return(v); CHECK(!pvi_installed() && allocation_calls == calls);
        }
        *pte = saved;
        dospm_return(v); CHECK(pvi_installed());
        /* Code limit and PM16 IP wrap are separate bounds. */
        cur.tf.eip = 0xFFFF;
        CHECK(!dosvm_write(v, base + 0xFFFF, run, sizeof(run)));
        const uint8_t sti_op = 0xFB;
        CHECK(!dosvm_write(v, base, &sti_op, 1));
        dospm_return(v); CHECK(!pvi_installed());
        if (!bits) {
            dpmi_desc_set(v->dpmi.ldt[cur.tf.cs >> 3], base, 0x1FFFF, 0xFA, 0);
            dospm_return(v); CHECK(!pvi_installed()); /* limit permits it, IP would wrap */
        }
        destroy(v, true); empty(); g_cpu_vme = false;
    }
    puts("DOS PM: bounded CLI/STI proof, restore/SS/branch/prefix rejection, resident-only terminal, code limit and IP-wrap guards PASS");
}
/* Native PM POPF loads ordinary flags, retaining physical IF/IOPL and
 * VIF/VIP; PUSHFD clears RF/VM. Model only these unprivileged instructions,
 * with the production stack accessors and a real BS through step(). */
static void dospm_popf(struct dosvm *v, unsigned width)
{
    uint32_t image;
    CHECK(dpmi_pop(v, &cur, &image, width));
    uint32_t mask = width == 4 ? 0x00240DD5u : 0x0DD5u;
    cur.tf.eflags = (cur.tf.eflags & ~mask) | (image & mask);
    cur.tf.eip++;
}
static void dospm_pushf(struct dosvm *v, unsigned width)
{
    CHECK(dpmi_push(v, &cur, cur.tf.eflags & ~0x30000u, width));
    cur.tf.eip++;
}
/* Same-ring IRET/IRETD at CPL3, IOPL0: ordinary flags load, IF/VIF/VIP
 * unchanged (Intel SDM 23.4). Unlike pm_iret's host-stub fixture, retain
 * the CPU transport bits so a native-PVI successor cannot hide their loss.
 * These tests supply a valid same-CS return with NT/VM/IOPL clear. */
static void dospm_iret(struct dosvm *v, unsigned width)
{
    uint32_t ip, sel, image;
    CHECK(dpmi_pop(v, &cur, &ip, width));
    CHECK(dpmi_pop(v, &cur, &sel, width));
    CHECK(dpmi_pop(v, &cur, &image, width));
    CHECK(sel == cur.tf.cs && !(image & (V86_VM | 0x7000u)));
    uint32_t mask = width == 4 ? 0x00250DD5u : 0x0DD5u;
    cur.tf.eflags = (cur.tf.eflags & ~mask) | (image & mask);
    cur.tf.eip = ip;
}
static void test_dospm_restore_kind(bool iret)
{
    /* CPU instruction model, not monitor-import calls: POPF/IRET load TF;
     * BS is due after its successor, or after MOV/POP SS's successor.
     * The pre-0018 policy runs that CLI natively and repairs IF too late.
     * Prefixes here are valid ignored CLI prefixes, never LOCK. NOP is
     * the control: ordinary successors must still restore virtual IF. */
    static const uint8_t prefixes[] = {0, 0x66, 0x67, 0xF2, 0xF3, 0x26, 0x2E, 0x36, 0x3E, 0x64, 0x65};
    for (unsigned bits = 0; bits < 2; bits++) for (unsigned native = 0; native < 2; native++)
    for (unsigned ss = 0; ss < 3; ss++) for (unsigned pre = 0; pre < ARRAY_SIZE(prefixes); pre++)
    for (unsigned disable = 0; disable < 2; disable++) {
        struct dosvm *v = dpmi_vm(true); g_cpu_vme = true; v->vme_allowed = native;
        v86_start(); enter(v, bits != 0); perfdos_settled(v);
        perfdos_code(v, bits != 0, 0xFFFF, 0x500);
        unsigned width = bits ? 4 : 2, n = 0;
        uint8_t code[32] = {0x9C, 0x58, 0xFA, 0xFA}; n = 4;
        if (ss == 2) code[n++] = 0x16; /* PUSH SS, below the saved image */
        code[n++] = 0x50; /* PUSH (E)AX: the armed FLAGS image */
        unsigned target = 0;
        if (iret) {
            code[n++] = 0x0E; /* PUSH CS */
            code[n++] = 0x68; /* PUSH immediate return IP */
            target = n; n += width;
        }
        code[n++] = iret ? 0xCF : 0x9D;
        uint32_t resume = 0x500 + n;
        if (iret) {
            if (width == 4) vm_w32(code + target, resume);
            else vm_w16(code + target, (uint16_t)resume);
        }
        if (ss == 1) { code[n++] = 0x8E; code[n++] = 0xD1; } /* MOV SS,CX */
        if (ss == 2) code[n++] = 0x17; /* POP SS */
        if (pre) code[n++] = prefixes[pre];
        code[n++] = disable ? 0xFA : 0x90; code[n++] = 0x90;
        CHECK(!dosvm_write(v, cs_linear(v), code, n));
        dospm_pushf(v, width); CHECK(dpmi_pop(v, &cur, &cur.tf.eax, width)); cur.tf.eip++;
        step(v, 13, 0); CHECK(v->dpmi.if_armed == 1);
        if (!dospm_native(0xFA)) step(v, 13, 0);
        if (ss == 2) { CHECK(dpmi_push(v, &cur, cur.tf.user_ss, width)); cur.tf.eip++; }
        CHECK(dpmi_push(v, &cur, cur.tf.eax, width)); cur.tf.eip++;
        if (iret) {
            CHECK(dpmi_push(v, &cur, cur.tf.cs, width)); cur.tf.eip++;
            CHECK(dpmi_push(v, &cur, resume, width)); cur.tf.eip += 1 + width;
            dospm_iret(v, width);
        } else dospm_popf(v, width);
        CHECK(cur.tf.eip == resume && (cur.tf.eflags & V86_TF));
        if (ss == 1) { cur.tf.ecx = cur.tf.user_ss; cur.tf.eip += 2; }
        if (ss == 2) {
            uint32_t selector; CHECK(dpmi_pop(v, &cur, &selector, width));
            CHECK((uint16_t)selector == cur.tf.user_ss); cur.tf.eip++;
        }
        unsigned restored = v->dpmi.stats.if_restored, exceptions = v->dpmi.stats.exceptions;
        if (disable && !pvi_installed()) step(v, 13, 0); /* #GP before CLI retires */
        else {
            if (pre) cur.tf.eip++;
            if (disable) CHECK(dospm_native(0xFA)); else cur.tf.eip++;
            debug_dr6 = 1u << 14; step(v, 1, 0); /* BS after the successor */
        }
        bool vif = v86_vif(&v->monitor);
        CHECK(v->dpmi.stats.if_restored == restored + 1 && v->dpmi.stats.exceptions == exceptions);
        CHECK(!v->dpmi.if_armed && !(cur.tf.eflags & (V86_TF | V86_VIF | V86_VIP)));
        v->dpmi.vec[8] = (struct dpmi_vec){.sel=(uint16_t)cur.tf.cs, .off=0x700};
        v->monitor.pic[0].imr = 0xFE; CHECK(dosvm_irq_raise(dosvm_key(v), 0));
        step(v, 0x20, 0);
        if (vif != !disable || v->monitor.stats.delivered[0] != !disable)
            fprintf(stderr, "DOS PM restore successor: iret=%u pm=%u native=%u ss=%u prefix=%02x cli=%u vif=%u irq=%u\n",
                iret, bits ? 32 : 16, native, ss, prefixes[pre], disable, vif, (unsigned)v->monitor.stats.delivered[0]);
        CHECK(vif == !disable && v->monitor.stats.delivered[0] == !disable);
        CHECK(!pvi_installed());
        destroy(v, true); empty(); g_cpu_vme = false;
    }
    printf("DOS PM: PM16/PM32 %s successor CLI/NOP, all valid legacy prefixes, MOV/POP SS debug shadows, software/PVI IF and IRQ equivalence PASS\n",
           iret ? "IRET" : "POPF");
}
static void test_dospm_restore(void)
{
    test_dospm_restore_kind(false);
    test_dospm_restore_kind(true);
}
static void test_dospm_consecutive_images(void)
{
    for (unsigned native = 0; native < 2; native++) {
        struct dosvm *v = dpmi_vm(true); g_cpu_vme = true; v->vme_allowed = native;
        v86_start(); enter(v, true); perfdos_settled(v);
        perfdos_code(v, true, 0xFFFF, 0x402);
        const uint8_t code[] = {0xFA, 0x50, 0x9D, 0x9C, 0x58, 0xFA, 0xFA, 0xEB, 0xF8};
        CHECK(!dosvm_write(v, cs_linear(v), code, sizeof(code)));
        cur.tf.eip = 0x405; step(v, 0x20, 0); /* CPU boundary before the first PUSHFD */
        dospm_pushf(v, 4); CHECK(dpmi_pop(v, &cur, &cur.tf.eax, 4)); cur.tf.eip++;
        step(v, 13, 0); CHECK(v->dpmi.if_armed == 1); /* learn the save site */
        unsigned exceptions = v->dpmi.stats.exceptions;
        for (unsigned round = 0; round < 3; round++) {
            CHECK(cur.tf.eip == 0x408);
            if (!dospm_native(0xFA)) step(v, 13, 0); /* JMP/POPF refuses PVI */
            cur.tf.eip = 0x403; /* subsequent rounds take the encoded JMP */
            CHECK(dpmi_push(v, &cur, cur.tf.eax, 4)); cur.tf.eip++; /* PUSH EAX */
            dospm_popf(v, 4); CHECK(cur.tf.eflags & V86_TF);
            dospm_pushf(v, 4); /* POPFD's stepped successor is PUSHFD */
            CHECK(cur.tf.eip == 0x406);
            unsigned restored = v->dpmi.stats.if_restored, hits = v->dpmi.cli.hits;
            debug_dr6 = 1u << 14; step(v, 1, 0);
            CHECK(v86_vif(&v->monitor) && !v->dpmi.if_armed && !(cur.tf.eflags & V86_TF));
            CHECK(v->dpmi.stats.if_restored == restored + 1 && v->dpmi.stats.exceptions == exceptions);
            CHECK(dpmi_pop(v, &cur, &cur.tf.eax, 4)); cur.tf.eip++;
            CHECK(!(cur.tf.eax & (V86_TF | V86_VIP)));
            step(v, 13, 0); /* POP EAX; CLI must accept the CPU-produced VIP */
            CHECK(!v86_vif(&v->monitor) && v->dpmi.if_armed == 1 && (cur.tf.eax & V86_TF));
            CHECK(!pvi_installed()); /* the following CLI/JMP cannot stay native */
            CHECK(v->dpmi.cli.hits > hits); /* learned site must also arm */
        }
        destroy(v, true); empty(); g_cpu_vme = false;
    }
    puts("DOS PM: consecutive PM32 POPFD/PUSHFD/POP EAX/CLI, bounded policy and cached-site repair PASS");
}
static void test_dospm_image_proof(void)
{
    for (unsigned stack = 0; stack < 2; stack++) {
        struct dosvm *v = dpmi_vm(true); g_cpu_vme = true;
        v86_start(); enter(v, true); perfdos_settled(v);
        perfdos_code(v, true, 0xFFFF, 0x500);
        const uint8_t code[] = {0x9C, stack ? 0x90 : 0x58, 0xFA, 0x90};
        CHECK(!dosvm_write(v, cs_linear(v), code, sizeof(code)));
        /* Stack proof is adjacent PUSHFD; CLI, register proof has POP EAX. */
        if (stack) { uint8_t pushf = 0x9C; CHECK(!dosvm_write(v, cs_linear(v) + 1, &pushf, 1)); }
        struct dpmi_seg cs; CHECK(dpmi_seg(v, cur.tf.cs, &cs));
        const uint32_t invalid[] = {0, V86_TF, 0x1000, 0x2000, 0x4000, 0x10000, V86_VM, 1};
        for (unsigned transport = 0; transport < 4; transport++)
        for (unsigned bad = 0; bad < ARRAY_SIZE(invalid); bad++) {
            cur.tf.eip = 0x502; cur.tf.eflags = V86_IF | 2 | 0x00240000;
            uint32_t image = cur.tf.eflags | (transport & 1 ? V86_VIF : 0) |
                (transport & 2 ? V86_VIP : 0) | invalid[bad];
            cur.tf.eax = image;
            if (stack) CHECK(dpmi_push(v, &cur, image, 4));
            struct dpmi_armed planted;
            CHECK(arm_flags_image(v, &cur, &cs, &planted) == !bad);
            if (!bad) {
                if (stack) {
                    uint32_t armed; CHECK(dpmi_pop(v, &cur, &armed, 4));
                    CHECK(armed == (image | V86_TF));
                } else CHECK(cur.tf.eax == (image | V86_TF));
            } else if (stack) { uint32_t same; CHECK(dpmi_pop(v, &cur, &same, 4)); CHECK(same == image); }
        }
        destroy(v, true); empty(); g_cpu_vme = false;
    }
    puts("DOS PM: stack/register PM32 images accept only VIF/VIP variation, preserve AC/ID and reject TF/IOPL/NT/RF/VM/status mismatches PASS");
}
static void test_dospm_stack_observation(void)
{
    for (unsigned native = 0; native < 2; native++) {
        struct dosvm *v = dpmi_vm(true); g_cpu_vme = true; v->vme_allowed = native;
        v86_start(); enter(v, true); perfdos_settled(v);
        perfdos_code(v, true, 0xFFFF, 0x300);
        const uint8_t code[] = {0x9C,0xFA,0xFA,0x83,0xC4,4,0xFA,0x83,0xEC,0x24,
                                0xFB,0x9C,0xFA,0x9D,0x90,0xFA,0x90,0x90};
        CHECK(!dosvm_write(v, cs_linear(v), code, sizeof(code)));
        dospm_pushf(v, 4); step(v, 13, 0);
        CHECK(v->dpmi.if_armed == 1 && v->dpmi.armed[0].stack);
        /* Follow the installed policy: the pre-review window bypasses
         * both CLI observations here, leaving a false enclosing owner. */
        if (!dospm_native(0xFA)) step(v, 13, 0);
        cur.tf.user_esp += 4; cur.tf.eip += 3; /* ADD ESP,4 */
        if (!dospm_native(0xFA)) step(v, 13, 0);
        cur.tf.user_esp -= 0x24; cur.tf.eip += 3; /* SUB ESP,24h */
        step(v, 13, 0); /* STI, then save the inner region */
        CHECK(v86_vif(&v->monitor));
        dospm_pushf(v, 4); step(v, 13, 0);
        CHECK(v->dpmi.if_armed >= 1);
        dospm_popf(v, 4); cur.tf.eip++; /* successor NOP */
        debug_dr6 = 1u << 14; step(v, 1, 0);
        CHECK(!v->dpmi.if_armed && v86_vif(&v->monitor));
        step(v, 13, 0); /* plain CLI, followed by pending IRQ recovery */
        v->monitor.pic[0].imr = 0xFE; CHECK(dosvm_irq_raise(dosvm_key(v), 0));
        step(v, 0x20, 0);
        CHECK(v->dpmi.if_waiting && v->dpmi.if_step && (cur.tf.eflags & V86_TF));
        CHECK(!pvi_installed() && !v86_vif(&v->monitor));
        destroy(v, true); empty(); g_cpu_vme = false;
    }
    puts("DOS PM: stack contraction/re-expansion across CLI, nested restore leaves no stale owner and IRQ recovery steps PASS");
}
static void test_dospm_irq(void)
{
    for (unsigned bits = 0; bits < 2; bits++) for (unsigned boundary = 0; boundary < 2; boundary++) {
        struct dosvm *v = dpmi_vm(true); g_cpu_vme = true;
        dospm_region(v, bits != 0); CHECK(pvi_installed());
        v->dpmi.vec[8] = (struct dpmi_vec){.sel=(uint16_t)cur.tf.cs, .off=0x700};
        if (boundary) CHECK(dospm_native(0xFA));
        v->monitor.pic[0].imr = 0xFE;
        CHECK(dosvm_irq_raise(v->info.key, 0)); step(v, 0x20, 0);
        CHECK(!pvi_installed() && !v86_vif(&v->monitor) && !v->monitor.stats.delivered[0]);
        if (!boundary) step(v, 13, 0); /* redundant CLI took fallback after IRQ entry */
        CHECK(cur.tf.eip == 0x403);
        step(v, 13, 0); /* STI */
        CHECK(v86_vif(&v->monitor) && v->dpmi.shadow && !v->monitor.stats.delivered[0]);
        CHECK(cur.tf.eip == 0x404 && (cur.tf.eflags & V86_TF));
        cur.tf.eip++; debug_dr6 = 1u << 14; step(v, 1, 0); /* retire the successor NOP */
        CHECK(v->monitor.stats.delivered[0] == 1 && v->dpmi.depth == 1);
        CHECK(cur.tf.eip == 0x700 && !v86_vif(&v->monitor) && !pvi_installed());
        destroy(v, true); empty(); g_cpu_vme = false;
    }
    puts("DOS PM: timer at each redundant-CLI boundary, no early IRQ, exactly one IRQ after STI successor PASS");
}
/* These tests execute production dispatch and return stubs. The CPU oracle
 * supplies unprivileged instruction effects, never the monitor transports. */
static void dospm_check_flags(struct dosvm *v, bool pm, bool vif)
{
    CHECK(v->frame_pm == pm && in_pm() == pm && v86_vif(&v->monitor) == vif);
    CHECK((cur.tf.eflags & (V86_IF | 0x7000u)) == V86_IF);
    if (pm) {
        CHECK((cur.tf.eflags & (V86_VIF | V86_VIP)) == (v->pvi_live ? V86_VIP : 0));
        CHECK(!v->vme_live && pvi_installed() == v->pvi_live);
        if (v->pvi_live) CHECK(!vif);
    } else {
        bool pending = dosvm_pic_pending(&v->monitor) >= 0;
        CHECK(!v->pvi_live && !pvi_installed());
        CHECK(!!(cur.tf.eflags & V86_VIF) == vif);
        /* fx-claude-vme: VIP only for a deferred request while VIF is clear (SDM 23.3.2). */
        CHECK(!!(cur.tf.eflags & V86_VIP) == (pending && !vif));
        CHECK((vme_cr4 & 3u) == (v->vme_live ? 1u : 0u));
    }
}
static void dospm_rearm(struct dosvm *v)
{
    CHECK(in_pm() && !v86_vif(&v->monitor));
    const uint8_t code[] = {0xFA, 0xFA, 0xFB};
    exec(v, code, sizeof(code), 13, 0);
    CHECK(pvi_installed() && v->pvi_live);
    dospm_check_flags(v, true, false);
}
static void test_dospm_irq_roundtrip(void)
{
    for (unsigned bits = 0; bits < 2; bits++) for (unsigned reflected = 0; reflected < 2; reflected++) {
        struct dosvm *v = dpmi_vm(true); g_cpu_vme = true;
        dospm_region(v, bits); CHECK(dospm_native(0xFA));
        uint16_t cs = cur.tf.cs;
        if (reflected) {
            uint16_t ivt[] = {0, IRET_SEG}; CHECK(!dosvm_write(v, 8 * 4, ivt, sizeof(ivt)));
        } else v->dpmi.vec[8] = (struct dpmi_vec){.sel=cs, .off=0x700};
        v->monitor.pic[0].imr = 0xFE;
        CHECK(dosvm_irq_raise(dosvm_key(v), 0));
        v86_set_vif(&v->monitor, true); /* CPU VIF-clear must win before delivery */
        step(v, 0x20, 0); /* physical IRQ really enters from a live PVI window */
        dospm_check_flags(v, true, false); CHECK(!pvi_installed());
        step(v, 13, 0); /* STI, still no virtual IRQ before its successor */
        CHECK(v->dpmi.shadow && !v->dpmi.depth);
        cur.tf.eip++; debug_dr6 = 1u << 14; step(v, 1, 0);
        CHECK(v->dpmi.depth == 1 && v->monitor.stats.delivered[0] == 1);
        dospm_check_flags(v, !reflected, false);
        struct dpmi_record *r = &v->dpmi.rec[0];
        CHECK(r->saved_pm && (r->saved.tf.eflags & V86_VIF));
        r->saved.tf.eflags |= V86_VIP; /* stale pending state must not return */
        device_out(v, 0x20, 0x20); CHECK(!v->monitor.pic[0].isr);
        if (reflected) rm_iret_roundtrip(v);
        else { pm_iret(v); at_stub(v, DPMI_PM_IRQRET); }
        CHECK(!v->dpmi.depth && cur.tf.cs == cs && cur.tf.eip == 0x405);
        dospm_check_flags(v, true, true);
        CHECK(!pvi_installed() && !(cur.tf.eflags & V86_VIP));
        destroy(v, true); empty(); g_cpu_vme = false;
    }
    puts("DOS PM transport: live PVI physical IRQ, PM handler/default V86 reflection, EOI and full return, fresh VIP PM16/PM32 PASS");
}
static void test_dospm_exception_roundtrip(void)
{
    for (unsigned bits = 0; bits < 2; bits++) for (unsigned restored = 0; restored < 2; restored++) {
        struct dosvm *v = dpmi_vm(true); g_cpu_vme = true;
        dospm_region(v, bits); CHECK(dospm_native(0xFA));
        struct v86_frame before = cur;
        v->dpmi.exc[0] = (struct dpmi_vec){.sel=(uint16_t)cur.tf.cs, .off=0x760};
        /* Stale software IF deliberately disagrees with the live CPU VIF. */
        v86_set_vif(&v->monitor, true);
        step(v, 0, 0); /* real #DE dispatch/locked exception frame */
        CHECK(v->dpmi.depth == 1 && v->dpmi.rec[0].kind == DPMI_REC_EXCEPTION);
        CHECK(!(v->dpmi.rec[0].saved.tf.eflags & V86_VIF));
        dospm_check_flags(v, true, false);
        unsigned w = bits ? 4 : 2;
        uint32_t fl = 0, linear = v->dpmi.hstack.base + cur.tf.user_esp + 5 * w;
        CHECK(!dosvm_read(v, linear, &fl, w) && !(fl & V86_IF));
        fl = (fl & ~V86_IF) | (restored ? V86_IF : 0);
        CHECK(!dosvm_write(v, linear, &fl, w));
        v->dpmi.rec[0].saved.tf.eflags |= V86_VIP;
        /* Handler changes its own IF; return must use the exception frame. */
        op1(v, 0xFB); CHECK(v86_vif(&v->monitor));
        pm_retf(v); at_stub(v, DPMI_PM_EXCRET);
        CHECK(!v->dpmi.depth && cur.tf.cs == before.tf.cs && cur.tf.eip == before.tf.eip &&
              cur.tf.user_esp == before.tf.user_esp);
        dospm_check_flags(v, true, restored); CHECK(!pvi_installed());
        if (!restored) dospm_rearm(v);
        destroy(v, true); empty(); g_cpu_vme = false;
    }
    puts("DOS PM transport: live PVI exception entry, imported VIF, editable exception IF, far-return stub and fresh guard PM16/PM32 PASS");
}
static void test_dospm_translation_roundtrip(void)
{
    for (unsigned bits = 0; bits < 2; bits++) for (unsigned service = 0x300; service <= 0x302; service++) {
        struct dosvm *v = dpmi_vm(true); g_cpu_vme = true;
        dospm_region(v, bits); CHECK(dospm_native(0xFA));
        uint16_t data = cur.tf.ds;
        uint16_t ivt[] = {0, IRET_SEG}; CHECK(!dosvm_write(v, 0x61 * 4, ivt, sizeof(ivt)));
        rmcs_set(v, 0x2222, 0, 0x0002, 0,
                 service == 0x301 ? RETF_SEG : IRET_SEG, 0, 0, 0);
        cur.tf.ebx = 0x61; cur.tf.ecx = 0; cur.tf.es = data; cur.tf.edi = 0x200;
        v86_set_vif(&v->monitor, true); /* prove entry imports CPU IF-clear */
        int31(v, service);
        CHECK(!in_pm() && v->dpmi.depth == 1 && v->dpmi.stats.realcalls == 1);
        CHECK(!(v->dpmi.rec[0].saved.tf.eflags & (V86_VIF | V86_VIP)));
        dospm_check_flags(v, false, false);
        v->dpmi.rec[0].saved.tf.eflags |= V86_VIP;
        if (service == 0x301) {
            cur.tf.eip = rm_pop16(v); cur.tf.cs = rm_pop16(v);
            CHECK(cur.tf.cs == 0xF000 && cur.tf.eip == DPMI_RM_RETURN);
            step(v, 13, 0);
        } else rm_iret_roundtrip(v);
        CHECK(in_pm() && !cf() && !v->dpmi.depth && rmcs32(v, 0x1C) == 0x2222);
        dospm_check_flags(v, true, false); CHECK(!pvi_installed());
        dospm_rearm(v);
        destroy(v, true); empty(); g_cpu_vme = false;
    }
    puts("DOS PM transport: live PVI INT31 0300/0301/0302, V86 IRET/RETF, saved IF and stale VIP PM16/PM32 PASS");
}
static void test_dospm_raw_roundtrip(void)
{
    for (unsigned bits = 0; bits < 2; bits++) {
        struct dosvm *v = dpmi_vm(true); g_cpu_vme = true; dospm_region(v, bits);
        uint16_t code = cur.tf.cs, data = cur.tf.ds, ss = cur.tf.user_ss;
        uint32_t sp = cur.tf.user_esp;
        int31(v, 0x0306); CHECK(!cf());
        uint16_t back_cs = cur.tf.ebx, back_ip = cur.tf.ecx;
        uint16_t raw_cs = cur.tf.esi; uint32_t raw_ip = cur.tf.edi;
        dospm_rearm(v); CHECK(dospm_native(0xFA));
        cur.tf.eax = DATA_SEG; cur.tf.ecx = DATA_SEG; cur.tf.edx = STACK_SEG;
        cur.tf.ebx = 0x600; cur.tf.esi = CODE_SEG; cur.tf.edi = 0x200;
        cur.tf.cs = raw_cs; cur.tf.eip = raw_ip;
        v86_set_vif(&v->monitor, true); step(v, 13, 0);
        CHECK(cur.tf.cs == CODE_SEG && cur.tf.eip == 0x200 && v->dpmi.stats.raw_switches == 1);
        dospm_check_flags(v, false, false); CHECK(v->vme_live);
        cur.tf.eax = data; cur.tf.ecx = data; cur.tf.edx = ss;
        cur.tf.ebx = sp; cur.tf.esi = code; cur.tf.edi = 0x500;
        cur.tf.cs = back_cs; cur.tf.eip = back_ip;
        v86_set_vif(&v->monitor, true); step(v, 13, 0);
        CHECK(cur.tf.cs == code && cur.tf.eip == 0x500 && v->dpmi.stats.raw_switches == 2);
        dospm_check_flags(v, true, false); CHECK(!pvi_installed()); dospm_rearm(v);
        destroy(v, true); empty(); g_cpu_vme = false;
    }
    puts("DOS PM transport: live PVI raw PM->V86->PM, VME import and fresh return guard PM16/PM32 PASS");
}
static void test_dospm_callback_roundtrip(void)
{
    for (unsigned bits = 0; bits < 2; bits++) {
        struct dosvm *v = dpmi_vm(true); g_cpu_vme = true; dospm_region(v, bits);
        uint16_t code = cur.tf.cs, data = cur.tf.ds;
        cur.tf.ds = code; cur.tf.esi = 0x600; cur.tf.es = data; cur.tf.edi = 0x200;
        int31(v, 0x0303); CHECK(!cf()); uint16_t cb = cur.tf.edx;
        cur.tf.ds = data; dospm_rearm(v); CHECK(dospm_native(0xFA));
        rmcs_set(v, 0, 0, 0x0002, 0, 0xF000, cb, 0, 0);
        cur.tf.ecx = 0; cur.tf.es = data; cur.tf.edi = 0x200;
        v86_set_vif(&v->monitor, true); int31(v, 0x0302);
        CHECK(cur.tf.cs == 0xF000 && cur.tf.eip == cb && v->dpmi.depth == 1);
        dospm_check_flags(v, false, false);
        step(v, 13, 0); CHECK(in_pm() && cur.tf.eip == 0x600 && v->dpmi.depth == 2);
        CHECK(v->dpmi.rec[1].kind == DPMI_REC_CALLBACK &&
              !(v->dpmi.rec[1].saved.tf.eflags & V86_VIF));
        dospm_check_flags(v, true, false);
        uint16_t rm_ss = rmcs16(v, 0x30), rm_sp = rmcs16(v, 0x2E), ret[3];
        CHECK(!dosvm_read(v, ((uint32_t)rm_ss << 4) + rm_sp, ret, sizeof(ret)));
        uint8_t st[0x32]; CHECK(!dosvm_read(v, rmcs(), st, sizeof(st)));
        vm_w16(st + 0x2A, ret[0]); vm_w16(st + 0x2C, ret[1]); vm_w16(st + 0x20, ret[2]);
        vm_w16(st + 0x2E, rm_sp + 6); CHECK(!dosvm_write(v, rmcs(), st, sizeof(st)));
        op1(v, 0xFB); /* callback's IF must not replace the returned structure's IF */
        pm_iret(v); at_stub(v, DPMI_PM_CBRET);
        CHECK(!in_pm() && cur.tf.cs == 0xF000 && cur.tf.eip == DPMI_RM_RETURN && v->dpmi.depth == 1);
        dospm_check_flags(v, false, false);
        v->dpmi.rec[0].saved.tf.eflags |= V86_VIP;
        step(v, 13, 0); CHECK(in_pm() && !v->dpmi.depth && !cf());
        dospm_check_flags(v, true, false); CHECK(!pvi_installed()); dospm_rearm(v);
        destroy(v, true); empty(); g_cpu_vme = false;
    }
    puts("DOS PM transport: live PVI 0302->V86 callback->locked PM procedure->CBRET->V86->PM PM16/PM32 PASS");
}
static void test_dospm_client_roundtrip(void)
{
    for (unsigned bits = 0; bits < 2; bits++) {
        struct dosvm *v = dpmi_vm(true); g_cpu_vme = true; dospm_region(v, bits);
        CHECK(dospm_native(0xFA));
        uint16_t parent_cs = cur.tf.cs;
        rmcs_set(v, 0x4B00, 0, 0x0202, 0, 0, 0, 0, 0);
        cur.tf.ebx = 0x21; cur.tf.ecx = 0; cur.tf.es = cur.tf.ds; cur.tf.edi = 0x200;
        v86_set_vif(&v->monitor, true); int31(v, 0x0300);
        CHECK(!in_pm() && cur.tf.cs == DOS_SEG && v->dpmi.depth == 1);
        CHECK(!(v->dpmi.rec[0].saved.tf.eflags & V86_VIF));
        dospm_check_flags(v, false, false);
        struct v86_frame exec_call = cur;
        v86_start(); cur.tf.cs = 0x2100; cur.tf.user_ss = 0x2200; cur.ds = 0x2200;
        enter(v, bits); CHECK(in_pm() && v->dpmi.clients == 2 && !v->dpmi.if_armed);
        CHECK(v->dpmi.client[0].suspended_if_armed == 1);
        dospm_check_flags(v, true, false);
        CHECK(!pvi_installed() && !v->pvi_live && !(cur.tf.eflags & (V86_VIF | V86_VIP)));
        cur.tf.eax = 0x4C00; pm_int(v, 0x21);
        CHECK(!in_pm() && cur.tf.cs == DOS_SEG && v->dpmi.clients == 1 && v->dpmi.depth == 1);
        CHECK(v->dpmi.if_armed == 1 && !v->dpmi.client[1].used && !pvi_installed());
        dospm_check_flags(v, false, false);
        dos_service(v); cur = exec_call;
        v->dpmi.rec[0].saved.tf.eflags |= V86_VIP;
        rm_iret_roundtrip_dos(v);
        CHECK(in_pm() && cur.tf.cs == parent_cs && !v->dpmi.depth && !cf());
        dospm_check_flags(v, true, false); CHECK(!pvi_installed()); dospm_rearm(v);
        destroy(v, true); empty(); g_cpu_vme = false;
    }
    puts("DOS PM transport: live PVI EXEC, nested client entry/termination, suspended owner and parent IF restoration PM16/PM32 PASS");
}
static void test_dospm_task_roundtrip(void)
{
    struct dosvm *a = dpmi_vm(true), *b = dpmi_vm(true), *off = dpmi_vm(true);
    g_cpu_vme = true; dospm_region(a, true); a->frame = cur;
    struct v86_frame pm = cur;
    v86_start(); perfdos_settled(b); v86_set_vif(&b->monitor, false); dospm_return(b); b->frame = cur;
    CHECK(b->vme_live && (vme_cr4 & 3) == 1);
    off->vme_allowed = false; v86_start(); v86_set_vif(&off->monitor, false);
    dospm_return(off); off->frame = cur;
    struct task firmware = {.id=777};
    for (unsigned round = 0; round < 2; round++) {
        const struct task *tasks[] = {a->task, b->task, off->task, &caller, &firmware, a->task};
        const unsigned expected[] = {2,1,0,0,0,2};
        for (unsigned i = 0; i < ARRAY_SIZE(tasks); i++) {
            cli(); dosvm_task_switch(tasks[i]); sti(); CHECK((vme_cr4 & 3u) == expected[i]);
            if (expected[i] != 1)
                for (unsigned n = 0; n < 32; n++) CHECK(g_tss.int_redirection[n] == 0xFF);
            if (tasks[i] == b->task) {
                cur = b->frame; v86_set_vif(&b->monitor, true); step(b, 0x20, 0);
                dospm_check_flags(b, false, false); CHECK(b->vme_live); b->frame = cur;
            } else if (tasks[i] == off->task) {
                cur = off->frame; cur.tf.eflags |= V86_VIF | V86_VIP;
                step(off, 0x20, 0); dospm_check_flags(off, false, false);
                CHECK(!off->vme_live && !(vme_cr4 & 3)); off->frame = cur;
            }
        }
        /* Resume the exact PVI CPU frame and enter a real physical IRQ. */
        cur = pm; v86_set_vif(&a->monitor, true); step(a, 0x20, 0);
        dospm_check_flags(a, true, false); CHECK(pvi_installed()); pm = cur;
        CHECK(!b->pvi_live && b->vme_live && !off->pvi_live && !off->vme_live);
    }
    cli(); dosvm_task_switch(&caller); sti();
    destroy(a, true); destroy(b, true); destroy(off, true); empty(); g_cpu_vme = false;
    puts("DOS PM transport: PVI/VME/opt-out/native/firmware task switches and real resumed PM IRQ import, no CR4/bitmap leakage PASS");
}
static void test_dospm_accounting(void)
{
    struct dosvm *v = create();
    g_tsc_per_ms = 1000; fake_tsc = 1000;
    v->perf.pm_flags = (struct dosvm_pm_flags_count){
        .cli=11, .sti=7, .cli_off=3, .cli_armed=4, .pvi_returns=2, .pvi_gp=1};
    g_ticks += DOSVM_PERF_INTERVAL; dosvm_perf_report(v);
    CHECK(v->perf.sample_count == 1);
    CHECK(!memcmp(&v->perf.sample[0].pm_flags, &v->perf.pm_flags, sizeof(v->perf.pm_flags)));
    CHECK(strstr(pm_flags_row, "cli=11 sti=7 cli_off=3 armed=4 pvi_returns=2 pvi_gp=1"));
    v->perf.pm_flags.cli += 5; v->perf.pm_flags.sti += 2;
    g_ticks += DOSVM_PERF_INTERVAL; dosvm_perf_report(v);
    const struct dosvm_pm_flags_count *pm = &v->perf.sample[1].pm_flags;
    CHECK(pm->cli == 5 && pm->sti == 2 && !pm->cli_off && !pm->cli_armed && !pm->pvi_returns && !pm->pvi_gp);
    CHECK(v->perf.pm_flags.cli == 16 && v->perf.pm_flags.sti == 9);
    /* Unsigned cumulative rollover remains an ordinary window delta. */
    v->perf.pm_flags.cli = UINT32_MAX - 1;
    g_ticks += DOSVM_PERF_INTERVAL; dosvm_perf_report(v);
    v->perf.pm_flags.cli += 3;
    g_ticks += DOSVM_PERF_INTERVAL; dosvm_perf_report(v);
    CHECK(v->perf.sample[3].pm_flags.cli == 3);
    destroy(v, true); empty(); g_tsc_per_ms = 0;
    puts("DOS PM: cumulative counters, nonoverlapping five-second deltas and wrap PASS");
}
static void test_dospm_reduction(void)
{
    for (unsigned bits = 0; bits < 2; bits++) {
        unsigned trapped[2];
        for (unsigned native = 0; native < 2; native++) {
            struct dosvm *v = dpmi_vm(true); g_cpu_vme = true;
            v->vme_allowed = native != 0;
            dospm_region(v, bits != 0);
            uint8_t run[66]; memset(run, 0xFA, 64); run[64] = 0xFB; run[65] = 0x90;
            CHECK(!dosvm_write(v, cs_linear(v), run, sizeof(run)));
            dospm_return(v); CHECK(pvi_installed() == !!native); /* prove the actual run */
            for (unsigned i = 0; i < 64; i++) {
                if (native) CHECK(dospm_native(0xFA));
                else step(v, 13, 0);
                CHECK(!v86_vif(&v->monitor) && v->dpmi.if_armed == 1);
            }
            if (native) CHECK(!dospm_native(0xFB));
            step(v, 13, 0);
            CHECK(v86_vif(&v->monitor) && v->dpmi.shadow && cur.tf.eip == 0x443);
            trapped[native] = v->perf.pm_flags.cli + v->perf.pm_flags.sti;
            CHECK(trapped[native] == (native ? 2u : 66u));
            destroy(v, true); empty(); g_cpu_vme = false;
        }
        printf("DOS PM instruction model PM%u: 64 redundant CLI, flags exits=%u->%u avoided=%u (not Warcraft/hardware evidence)\n",
            bits ? 32 : 16, trapped[0], trapped[1], trapped[0] - trapped[1]);
    }
}
static void test_dospm_paths(void)
{
    test_dospm_irq_roundtrip(); test_dospm_exception_roundtrip(); test_dospm_translation_roundtrip();
    test_dospm_raw_roundtrip(); test_dospm_callback_roundtrip(); test_dospm_client_roundtrip();
    test_dospm_task_roundtrip();
}
#include "dosvm_pvi2_test.inc"
static void test_dospm(void)
{
    const char *only = getenv("CIUKI_VM_DOSPM");
    if (only && !strcmp(only, "images")) {
        test_dospm_consecutive_images(); test_dospm_image_proof(); return;
    }
    if (only && !strcmp(only, "ownership")) { test_dospm_stack_observation(); return; }
    if (only && !strcmp(only, "paths")) { test_dospm_paths(); return; }
    if (only && !strcmp(only, "successors")) { test_dospm_restore(); return; }
    if (only && !strcmp(only, "iret-successors")) { test_dospm_restore_kind(true); return; }
    if (only && !strcmp(only, "pvi2")) { test_pvi2(); return; }
    if (only && !strcmp(only, "pvi2-plain")) { test_pvi2_plain(); return; }
    test_dospm_policy(); test_dospm_transport(); test_dospm_guards();
    test_dospm_run_proof();
    test_dospm_restore(); test_dospm_irq(); test_dospm_accounting();
    test_dospm_consecutive_images(); test_dospm_image_proof(); test_dospm_stack_observation();
    test_dospm_paths();
    test_dospm_reduction();
    test_pvi2();
    arch_vme_install(0, false);
}
