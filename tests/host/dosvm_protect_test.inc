/* fx-bc-dos3: page-level PIF "Protected" on the production monitor
 * (dosvm_protect.inc, dosvm_trap, vme_return, dosvm_range, dosvm_set_a20).
 * The CPU model (libx86emu, dosvm_guest_cpu.c) stores through the VM's page
 * tables for the protected pages as a CPL-3 CPU does (Intel SDM Vol. 3A
 * 4.6: R/W=0 refuses a user write with #PF error P|W|U, CR2 the address).
 * Synthetic layout: system code 0060:0000-07FF:000F (kernel image), the
 * kernel data range 2000h-3FFFh and text range 4000h-5FFFh, the kernel's
 * INT 21h entry at 0700:0000; the application at CODE_SEG:0100.
 * DOS3_BASELINE leaves the map unarmed (the code before fx-bc-dos3): the
 * application's store lands in kernel data and the fixture fails.
 * Included by dosvm_test.c. SPDX-License-Identifier: GPL-2.0-only */
#define WP_KERNEL_SEG 0x0700u
static struct dosvm_wp_map wp_test_map(void)
{
    struct dosvm_wp_map m = {.systems = 1, .ranges = 2};
    m.system[0] = (struct dosvm_wp_span){0x600, 0x8000};
    m.range[0] = (struct dosvm_wp_span){0x1F80, 0x4000}; m.name[0] = "kernel data";   /* page 1 partial: not protected */
    m.range[1] = (struct dosvm_wp_span){0x4000, 0x6000}; m.name[1] = "kernel text"; m.text[1] = true;
    m.stack = m.range[0];
    return m;
}
/* dosvm_protect_arm classifies the trap frame it is called from (v->frame). */
static int wp_arm_at(struct dosvm *v, const struct dosvm_wp_map *m)
{
    v->frame = cur; v->frame_pm = !(cur.tf.eflags & V86_VM);
    return dosvm_protect_arm(v, m);
}
static uint32_t *wp_test_pte(struct dosvm *v, uint32_t linear)
{
    uint32_t pde = ((uint32_t *)P2V(v->as.pd_phys))[linear >> 22];
    CHECK(pde & PTE_P);
    return &((uint32_t *)P2V(pde & ~0xFFFu))[(linear >> 12) & 1023];
}
static bool wp_test_writable(struct dosvm *v, uint32_t linear) { return *wp_test_pte(v, linear) & PTE_W; }
#ifdef CIUKI_DOSVM_GUEST_CPU
static int wp_test_arm(struct dosvm *v, const struct dosvm_wp_map *m)
{
#ifdef DOS3_BASELINE
    (void)v; (void)m; return 0;
#else
    v->frame = cur; v->frame_pm = !(cur.tf.eflags & V86_VM);   /* armed at a trap of this frame */
    return dosvm_protect_arm(v, m);
#endif
}
static bool wp_fault_present;
static uint32_t wp_fault_cr2;
static bool wp_cpu_write(uint32_t at, const void *buffer, unsigned bytes)
{
    struct dosvm *v = if_cpu_vm;
    for (uint32_t page = at & ~0xFFFu; page < at + bytes; page += PAGE_SIZE)
        if (page < 0x110000u && !(*wp_test_pte(v, page) & PTE_W) && (*wp_test_pte(v, page) & PTE_U)) {
            wp_fault_present = true; wp_fault_cr2 = page > at ? page : at;
            gcpu_fault_restartable();
            return false;
        }
    return !dosvm_write(v, at, buffer, bytes);
}
/* Run the V86 guest until it executes HLT at the application or the VM
 * stops; every trap goes through step() (the production dosvm_trap). */
static unsigned wp_run(struct dosvm *v, unsigned limit)
{
    unsigned traps = 0;
    while (v->info.state < DOSVM_STOPPING && traps < limit) {
        struct gcpu_state st = {.eax=cur.tf.eax, .ebx=cur.tf.ebx, .ecx=cur.tf.ecx, .edx=cur.tf.edx,
            .esi=cur.tf.esi, .edi=cur.tf.edi, .ebp=cur.tf.ebp, .esp=cur.tf.user_esp, .eip=cur.tf.eip,
            .eflags=cur.tf.eflags, .cs=(uint16_t)cur.tf.cs, .ss=(uint16_t)cur.tf.user_ss,
            .ds=(uint16_t)cur.ds, .es=(uint16_t)cur.es, .fs=(uint16_t)cur.fs, .gs=(uint16_t)cur.gs, .pm=false};
        memcpy(st.dr, debug_addr, sizeof(st.dr)); st.dr7 = debug_dr7;   /* fx-kfix-r7: the return breakpoint */
        struct gcpu_event ev;
        wp_fault_present = false;
        int rc = gcpu_run(&st, 64, &ev);
        cur.tf.eax=st.eax; cur.tf.ebx=st.ebx; cur.tf.ecx=st.ecx; cur.tf.edx=st.edx;
        cur.tf.esi=st.esi; cur.tf.edi=st.edi; cur.tf.ebp=st.ebp; cur.tf.user_esp=st.esp;
        cur.tf.eip=st.eip; cur.tf.cs=st.cs; cur.tf.user_ss=st.ss; cur.tf.eflags=st.eflags|V86_VM;
        cur.ds=st.ds; cur.es=st.es; cur.fs=st.fs; cur.gs=st.gs;
        CHECK(rc == GCPU_TRAP || (rc == GCPU_FAULT && ev.vector == 14));   /* #PF: a restartable fault */
        uint8_t op = 0; CHECK(!dosvm_read(v, cs_linear(v), &op, 1));
        if (ev.vector == 13 && op == 0xF4 && cur.tf.cs == CODE_SEG) break;
        if (ev.vector == 14) {
            CHECK(wp_fault_present);
            ev.err |= 1u; ev.cr2 = wp_fault_cr2; fake_cr2 = ev.cr2;
        }
        traps++;
        if (ev.vector == 1) debug_dr6 = ev.dr6;
        step(v, ev.vector, ev.err);
    }
    return traps;
}
/* fx-kfix-r7 (review P2-1): K2043 ends INT 25h/26h with RETF (MS-DOS leaves
 * the flags on the stack) and INT 2Fh AH=11h with RETF 2: no trap. The
 * application's return point, recorded at the DOS entry, is an instruction
 * breakpoint while the pages are open, so its first instruction closes
 * them. Before the fix the pages stayed open and the store below landed. */
static void test_protect_cpu_retf(void)
{
    const struct gcpu_ops ops = {if_cpu_read, wp_cpu_write, if_cpu_descriptor, if_cpu_unexpected, 0};
    gcpu_init(&ops);
    bool vme = g_cpu_vme; g_cpu_vme = false;
    struct dosvm *v = dpmi_vm(false); v86_start(); if_cpu_vm = v;
    uint16_t ivt[2] = {0, WP_KERNEL_SEG};
    CHECK(!dosvm_write(v, 0x25 * 4, ivt, 4));
    const uint8_t kernel[] = {0x31, 0xDB, 0x8E, 0xDB,    /* ds = 0 */
                              0xA2, 0x00, 0x20,          /* mov [2000h],al: data, open at the DOS entry */
                              0xA2, 0x00, 0x40,          /* mov [4000h],al: text, a system write fault */
                              0xCB};                     /* retf: INT 25h's return, flags left on the stack */
    const uint8_t app[] = {0xB0, 0x5A,                   /* mov al,5Ah */
                           0xCD, 0x25,                   /* int 25h */
                           0x83, 0xC4, 0x02,             /* add sp,2: drop the flags (no trap) */
                           0x31, 0xDB, 0x8E, 0xDB,       /* ds = 0 */
                           0xA2, 0x04, 0x20,             /* mov [2004h],al: the violation */
                           0xF4};
    CHECK(!dosvm_write(v, WP_KERNEL_SEG << 4, kernel, sizeof(kernel)));
    CHECK(!dosvm_write(v, cs_linear(v), app, sizeof(app)));
    struct dosvm_wp_map m = wp_test_map();
    CHECK(!wp_test_arm(v, &m));
    CHECK(wp_run(v, 1) == 1 && cur.tf.cs == WP_KERNEL_SEG && cur.tf.eip == 0);    /* INT 25h reflected */
    CHECK(v->wp.state == DOSVM_WP_DATA && v->wp.returns == 1 && v->wp.ret[0] == (CODE_SEG << 4) + 0x104);
    CHECK(v->wp.bp_dr7 && v->wp.bp_slot < 4 && (debug_dr7 & v->wp.bp_dr7) && debug_addr[v->wp.bp_slot] == (CODE_SEG << 4) + 0x104);
    CHECK(wp_run(v, 1) == 1 && v->wp.state == DOSVM_WP_ALL && v->wp.bp_dr7);       /* text fault: still armed */
    CHECK(wp_run(v, 1) == 1 && cur.tf.cs == CODE_SEG && cur.tf.eip == 0x104);       /* RETF, then the #DB fault */
    CHECK(v->wp.state == DOSVM_WP_CLOSED && v->wp.return_hits == 1 && !v->wp.returns && !v->wp.bp_dr7 && !debug_dr7);
    CHECK(!wp_test_writable(v, 0x2000) && !wp_test_writable(v, 0x4000));
    wp_run(v, 6);
    uint8_t b = 0;
    CHECK(v->info.state == DOSVM_STOPPING && v->info.reason == DOSVM_FAULT && v->wp.violations == 1);
    CHECK(!dosvm_read(v, 0x2004, &b, 1) && b != 0x5A);
    destroy(v, true); empty(); gcpu_done(); if_cpu_vm = 0; g_cpu_vme = vme;
    puts("PASS fx-kfix-r7 Protected RETF return: INT 25h's far return closes the pages at the application's "
         "first instruction (return breakpoint), the later store stops the VM");
}
/* fx-kfix2 (review P2-3): an application TSR hooks INT 21h and INT 25h and
 * chains into DOS with PUSHF / CALL FAR, so the DOS entry is never a trap
 * (wp_dos_entry does not see it). The return point is recorded at the
 * trapped INT itself and committed when DOS's first store opens the pages:
 * INT 25h's RETF (DOS) and the TSR's RETF then reach the application, whose
 * first instruction hits the return breakpoint. INT 21h's IRET back into
 * the TSR traps and hands the record back, so nothing piles up. Before the
 * fix the pages stayed open after INT 25h and the later store landed. */
#define WP_TSR_SEG 0x3000u
static void test_protect_cpu_tsr(void)
{
    const struct gcpu_ops ops = {if_cpu_read, wp_cpu_write, if_cpu_descriptor, if_cpu_unexpected, 0};
    gcpu_init(&ops);
    bool vme = g_cpu_vme; g_cpu_vme = false;
    struct dosvm *v = dpmi_vm(false); v86_start(); if_cpu_vm = v;
    uint16_t ivt25[2] = {0x00, WP_TSR_SEG}, ivt21[2] = {0x10, WP_TSR_SEG};
    CHECK(!dosvm_write(v, 0x25 * 4, ivt25, 4) && !dosvm_write(v, 0x21 * 4, ivt21, 4));
    const uint8_t tsr[] = {0x9C, 0x9A, 0x00, 0x00, 0x00, 0x07,   /* 00: pushf; call far 0700:0000 (DOS INT 25h) */
                           0x83, 0xC4, 0x02, 0xCB,               /*     add sp,2; retf: DOS's flag image stays */
                           0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
                           0x9C, 0x9A, 0x20, 0x00, 0x00, 0x07,   /* 10: pushf; call far 0700:0020 (DOS INT 21h) */
                           0xCF};                                /*     iret */
    const uint8_t kernel25[] = {0x31, 0xDB, 0x8E, 0xDB, 0xA2, 0x00, 0x20,   /* ds = 0; mov [2000h],al: opens */
                                0xA2, 0x00, 0x40, 0xCB};                    /* mov [4000h],al; retf */
    const uint8_t kernel21[] = {0x31, 0xDB, 0x8E, 0xDB, 0xA2, 0x00, 0x20, 0xCF};   /* ...; iret */
    const uint8_t app[] = {0xB0, 0x5A,                   /* 100: mov al,5Ah */
                           0xCD, 0x21,                   /* 102: int 21h (TSR, IRET) */
                           0xCD, 0x25,                   /* 104: int 25h (TSR, RETF) */
                           0x83, 0xC4, 0x02,             /* 106: add sp,2 */
                           0x31, 0xDB, 0x8E, 0xDB,       /* ds = 0 */
                           0xA2, 0x04, 0x20,             /* mov [2004h],al: the violation */
                           0xF4};
    CHECK(!dosvm_write(v, WP_TSR_SEG << 4, tsr, sizeof(tsr)));
    CHECK(!dosvm_write(v, WP_KERNEL_SEG << 4, kernel25, sizeof(kernel25)));
    CHECK(!dosvm_write(v, (WP_KERNEL_SEG << 4) + 0x20, kernel21, sizeof(kernel21)));
    CHECK(!dosvm_write(v, cs_linear(v), app, sizeof(app)));
    struct dosvm_wp_map m = wp_test_map();
    CHECK(!wp_test_arm(v, &m));
    const uint32_t r21 = (CODE_SEG << 4) + 0x104, r25 = (CODE_SEG << 4) + 0x106;
    /* INT 21h: reflected into the TSR; the return point is noted at the INT. */
    CHECK(wp_run(v, 1) == 1 && cur.tf.cs == WP_TSR_SEG && cur.tf.eip == 0x10);
    CHECK(v->wp.int_ret == r21 && !v->wp.returns && v->wp.state == DOSVM_WP_CLOSED);
    /* The TSR's PUSHF, then DOS's first store: the pages open, the noted
     * return is committed and armed. */
    while (v->wp.state == DOSVM_WP_CLOSED && v->info.state < DOSVM_STOPPING) CHECK(wp_run(v, 1) == 1);
    CHECK(v->wp.state == DOSVM_WP_ALL && v->wp.returns == 1 && v->wp.ret[0] == r21 && (v->wp.ret_fault & 1u));
    CHECK(v->wp.bp_dr7 && debug_addr[v->wp.bp_slot] == r21 && !v->wp.int_ret);
    /* DOS's IRET into the TSR traps: the pages close and the record goes
     * back to int_ret; the TSR's IRET to the application clears it. */
    CHECK(wp_run(v, 1) == 1 && cur.tf.cs == WP_TSR_SEG && v->wp.state == DOSVM_WP_CLOSED);
    CHECK(!v->wp.returns && !v->wp.ret_fault && v->wp.int_ret == r21 && !v->wp.bp_dr7);
    CHECK(wp_run(v, 1) == 1 && cur.tf.cs == CODE_SEG && cur.tf.eip == 0x104 && !v->wp.int_ret && !v->wp.returns);
    /* INT 25h: the same chain, but DOS and the TSR return with RETF. */
    CHECK(wp_run(v, 1) == 1 && cur.tf.cs == WP_TSR_SEG && cur.tf.eip == 0 && v->wp.int_ret == r25);
    while (v->wp.state == DOSVM_WP_CLOSED && v->info.state < DOSVM_STOPPING) CHECK(wp_run(v, 1) == 1);
    CHECK(v->wp.state == DOSVM_WP_ALL && v->wp.returns == 1 && v->wp.ret[0] == r25 && v->wp.bp_dr7);
    unsigned hits = v->wp.return_hits;
    CHECK(wp_run(v, 1) == 1 && cur.tf.cs == CODE_SEG && cur.tf.eip == 0x106);       /* two RETFs, then the #DB */
    CHECK(v->wp.state == DOSVM_WP_CLOSED && v->wp.return_hits == hits + 1 && !v->wp.returns && !v->wp.int_ret);
    CHECK(!wp_test_writable(v, 0x2000) && !wp_test_writable(v, 0x4000) && !v->wp.return_dropped);
    wp_run(v, 6);
    uint8_t b = 0;
    CHECK(v->info.state == DOSVM_STOPPING && v->info.reason == DOSVM_FAULT && v->wp.violations == 1);
    CHECK(!dosvm_read(v, 0x2004, &b, 1) && b != 0x5A);
    destroy(v, true); empty(); gcpu_done(); if_cpu_vm = 0; g_cpu_vme = vme;
    puts("PASS fx-kfix2 Protected TSR hook: INT 21h/25h chained into DOS by an application TSR (PUSHF/CALL FAR) "
         "record their return at the trapped INT; the RETF return closes the pages, the IRET hands the record back");
}
static void test_protect_cpu(void)
{
    const struct gcpu_ops ops = {if_cpu_read, wp_cpu_write, if_cpu_descriptor, if_cpu_unexpected, 0};
    gcpu_init(&ops);
    bool vme = g_cpu_vme; g_cpu_vme = false;   /* the software IRET route of a CPU without VME */
    struct dosvm *v = dpmi_vm(false); v86_start(); if_cpu_vm = v;
    uint16_t ivt[2] = {0, WP_KERNEL_SEG};
    CHECK(!dosvm_write(v, 0x21 * 4, ivt, 4));
    const uint8_t kernel[] = {0x31, 0xDB,                 /* xor bx,bx */
                              0x8E, 0xDB,                 /* mov ds,bx */
                              0xA2, 0x00, 0x20,           /* mov [2000h],al: data, open at the DOS entry */
                              0xA2, 0x00, 0x40,           /* mov [4000h],al: text, a system write fault */
                              0xA2, 0x00, 0x10,           /* mov [1000h],al: partial page, never protected */
                              0xCF};                      /* iret */
    const uint8_t app[] = {0xB0, 0x5A,                    /* mov al,5Ah */
                           0xCD, 0x21,                    /* int 21h */
                           0x31, 0xDB, 0x8E, 0xDB,        /* ds = 0 */
                           0xA2, 0x04, 0x20,              /* mov [2004h],al: the violation */
                           0xF4};                         /* hlt (never reached) */
    CHECK(!dosvm_write(v, WP_KERNEL_SEG << 4, kernel, sizeof(kernel)));
    CHECK(!dosvm_write(v, cs_linear(v), app, sizeof(app)));
    struct dosvm_wp_map m = wp_test_map();
    CHECK(!wp_test_arm(v, &m));
    /* The VMM's own stores into a protected page stay allowed. */
    uint8_t mark = 0x11;
    CHECK(!dosvm_write(v, 0x2100, &mark, 1) && !dosvm_write(v, 0x4100, &mark, 1));
#ifdef DOS3_BASELINE
    /* The code before fx-bc-dos3: nothing traps the store, the VM runs on. */
    wp_run(v, 8);
    uint8_t landed = 0; CHECK(!dosvm_read(v, 0x2004, &landed, 1));
    printf("DOS3_BASELINE: state=%u byte[2004h]=%02x violations=%u\n", (unsigned)v->info.state, landed, v->wp.violations);
    CHECK(v->info.state == DOSVM_STOPPING && landed != 0x5A);
#endif
    CHECK(wp_run(v, 1) == 1 && cur.tf.cs == WP_KERNEL_SEG && cur.tf.eip == 0);   /* INT 21h reflected */
    CHECK(v->wp.state == DOSVM_WP_DATA && v->wp.opens == 1);
    CHECK(wp_test_writable(v, 0x2000) && wp_test_writable(v, 0x3000) && !wp_test_writable(v, 0x4000));
    CHECK(wp_run(v, 1) == 1 && v->wp.system_faults == 1 && v->wp.state == DOSVM_WP_ALL);
    CHECK(wp_test_writable(v, 0x4000) && wp_test_writable(v, 0x5000));
    unsigned closes = v->wp.closes;
    CHECK(wp_run(v, 1) == 1 && cur.tf.cs == CODE_SEG && cur.tf.eip == 0x104);   /* the kernel's IRET trapped */
    CHECK(v->wp.state == DOSVM_WP_CLOSED && v->wp.closes == closes + 1);
    CHECK(!wp_test_writable(v, 0x2000) && !wp_test_writable(v, 0x4000) && wp_test_writable(v, 0x1000));
    uint8_t b[3];
    CHECK(!dosvm_read(v, 0x2000, b, 1) && b[0] == 0x5A && !dosvm_read(v, 0x4000, b + 1, 1) && b[1] == 0x5A &&
          !dosvm_read(v, 0x1000, b + 2, 1) && b[2] == 0x5A);
    unsigned logs = protect_logs;
    wp_run(v, 4);
    CHECK(v->info.state == DOSVM_STOPPING && v->info.reason == DOSVM_FAULT && v->wp.violations == 1);
    CHECK(!dosvm_read(v, 0x2004, b, 1) && b[0] != 0x5A);  /* the application's byte never landed */
    CHECK(protect_logs == logs + 1 && strstr(protect_log, "[dosvm] protected_violation vm=") &&
          strstr(protect_log, "structure=kernel data") && strstr(protect_log, "source=page linear=02004 pm=0 cs=1100"));
    CHECK(v->info.fault_vector == 14 && v->info.fault_address == 0x2004 && v->info.fault_error == 7);
    destroy(v, true); empty(); gcpu_done(); if_cpu_vm = 0; g_cpu_vme = vme;
    puts("PASS fx-bc-dos3 Protected pages on the CPU model: INT 21h opens kernel data at the DOS entry, a kernel text "
         "write opens the rest, the kernel IRET closes them, an application store stops the VM (protected_violation)");
}
#endif
static void test_protect_paths(void)
{
    /* A20 off: the wrapped alias of a protected low page is read-only too;
     * A20 on maps the real HMA, untouched. */
    struct dosvm *v = dpmi_vm(false); v86_start();
    struct dosvm_wp_map m = wp_test_map();
    CHECK(!wp_arm_at(v, &m) && v->wp.pages == 4 && v->wp.data_pages == 2);
    CHECK(wp_arm_at(v, &m) == -EINVAL);                              /* once per VM */
    CHECK(!dosvm_set_a20(v, false));
    CHECK(!wp_test_writable(v, 0x102000) && wp_test_writable(v, 0x101000) && dosvm_protect_covers(v, 0x102000));
    CHECK(!dosvm_set_a20(v, true));
    CHECK(wp_test_writable(v, 0x102000) && !dosvm_protect_covers(v, 0x102000));
    CHECK(!dosvm_set_a20(v, false) && !wp_test_writable(v, 0x102000));
    /* A V86 store through FFFF:2010 (linear 102000h) from the application. */
    unsigned logs = protect_logs;
    fake_cr2 = 0x102000; step(v, 14, 7);
    CHECK(left && v->info.state == DOSVM_STOPPING && v->wp.violations == 1 && protect_logs == logs + 1 &&
          strstr(protect_log, "linear=02000"));
    destroy(v, true); empty();

    /* A write fault from system code opens every page and restarts; the
     * next exit that resumes application code closes them. */
    v = dpmi_vm(false); v86_start();
    CHECK(!wp_arm_at(v, &m));
    struct v86_frame saved = cur;
    fake_cr2 = 0x2000; cur.tf.cs = WP_KERNEL_SEG; cur.tf.eip = 0; step(v, 14, 7);
    CHECK(!left && v->wp.system_faults == 1 && v->wp.state == DOSVM_WP_ALL && v->info.state < DOSVM_STOPPING);
    cur = saved; cur.tf.eip = 0x100;
    op1(v, 0xFA);      /* CLI: any exit resuming at the application closes the pages */
    CHECK(v->wp.state == DOSVM_WP_CLOSED && !wp_test_writable(v, 0x2000));
    destroy(v, true); empty();

    /* Application code running on the kernel's stack (an IRQ handler that
     * interrupted DOS, a TSR the kernel called) pushes into DGROUP: system. */
    v = dpmi_vm(false); v86_start();
    CHECK(!wp_arm_at(v, &m));
    cur.tf.user_ss = 0x0200; cur.tf.user_esp = 0x1F00;          /* SS:SP 3F00h, inside kernel data */
    fake_cr2 = 0x3EFE; step(v, 14, 7);
    CHECK(!left && v->wp.system_faults == 1 && v->wp.state == DOSVM_WP_ALL && v->wp.violations == 0);
    v86_start();                                                 /* back on the application's stack */
    op1(v, 0xFA);
    CHECK(v->wp.state == DOSVM_WP_CLOSED);
    /* The kernel resumed in the middle of a DOS call (on its own stack, e.g.
     * after an IRQ ran in a DPMI client's PM handler): the data pages open
     * at that return, so its next push does not fault. */
    cur.tf.cs = WP_KERNEL_SEG; cur.tf.eip = 0x20; cur.tf.user_ss = 0x0200; cur.tf.user_esp = 0x1F00;
    op1(v, 0xFA);
    CHECK(v->wp.state == DOSVM_WP_DATA && wp_test_writable(v, 0x2000) && !wp_test_writable(v, 0x4000) &&
          v->wp.system_faults == 1);
    v86_start(); op1(v, 0xFA);
    CHECK(v->wp.state == DOSVM_WP_CLOSED);
    destroy(v, true); empty();

    /* A protected-mode client's store is always application code. */
    v = dpmi_vm(true); v86_start(); enter(v, false);
    CHECK(in_pm());
    CHECK(!wp_arm_at(v, &m));
    logs = protect_logs;
    fake_cr2 = 0x4010; step(v, 14, 7);
    CHECK(left && v->info.state == DOSVM_STOPPING && v->wp.violations == 1 && protect_logs == logs + 1 &&
          strstr(protect_log, "structure=kernel text") && strstr(protect_log, "pm=1"));
    destroy(v, true); empty();

    /* Armed from a trap of system code (the DFV2 gate in CIUKIDF) the pages
     * start open, so the driver's next store does not fault; the next
     * return to the application closes them. */
    v = dpmi_vm(false); v86_start();
    cur.tf.cs = WP_KERNEL_SEG; cur.tf.eip = 0x10;
    CHECK(!wp_arm_at(v, &m) && v->wp.state == DOSVM_WP_ALL && wp_test_writable(v, 0x2000) && !v->wp.opens);
    v86_start(); op1(v, 0xFA);
    CHECK(v->wp.state == DOSVM_WP_CLOSED && !wp_test_writable(v, 0x2000) && !wp_test_writable(v, 0x4000));
    destroy(v, true); empty();

    /* fx-kfix-r7 (review P2-1): while armed, every DOS vector traps under
     * VME too, so the entry (and its return point) is always seen. */
    v = dpmi_vm(false); v86_start();
    v->vme_map_valid = false; vme_bitmap(v);
    CHECK(!(v->int_redirection[0x25 >> 3] & (1u << (0x25 & 7))) && !(v->int_redirection[0x26 >> 3] & (1u << (0x26 & 7))));
    CHECK(!wp_arm_at(v, &m) && !v->vme_map_valid);
    vme_bitmap(v);
    for (unsigned vector = 0x20; vector <= 0x2F; vector++) CHECK(v->int_redirection[vector >> 3] & (1u << (vector & 7)));
    destroy(v, true); empty();

    /* fx-kfix-r7 (review P2-2, P2-3): a buffer a VMM service writes for its
     * caller. Application code may not name the DOS system area, directly
     * or through the A20-off alias; DOS itself and code on its stack may;
     * a firmware/VMM stub is judged by the return address it was called
     * from. EMS/XMS moves and output structures (vm_buffer) ask the same. */
    v = dpmi_vm(false); v86_start();
    CHECK(!wp_arm_at(v, &m));
    v->frame = cur; v->frame_pm = false;                                    /* application code */
    CHECK(!dosvm_user_buffer(v, 0x2010, 16) && !dosvm_user_buffer(v, 0x5FF0, 32) && dosvm_user_buffer(v, 0x6000, 16));
    CHECK(dosvm_user_buffer(v, 0x1F70, 16) && !dosvm_user_buffer(v, 0x1F70, 17));
    CHECK(dosvm_set_a20(v, true) == 0 && dosvm_user_buffer(v, 0x102010, 16));             /* the HMA */
    CHECK(dosvm_set_a20(v, false) == 0 && !dosvm_user_buffer(v, 0x102010, 16));           /* FFFF:2020 = 2010h */
    CHECK(!dosvm_user_buffer(v, 0xFFFF8, 0x2000) && dosvm_user_buffer(v, 0xFFFF8, 8));
    CHECK(dosvm_copy_region(v, 0x30000, 0x2100, 64, false) == -EFAULT);                   /* EMS/XMS move */
    CHECK(dosvm_copy_region(v, 0x2100, 0x30000, 64, true) == -EFAULT);                    /* exchange: both sides */
    CHECK(dosvm_copy_region(v, 0x2100, 0x30000, 64, false) == 0);                         /* reading it is no write */
    CHECK(!vm_buffer(v, 0x0200, 0x0010, 16, true) && vm_buffer(v, 0x0200, 0x0010, 16, false));
    unsigned refused = v->wp.refused;
    CHECK(refused >= 6);
    v->frame.tf.cs = WP_KERNEL_SEG; v->frame.tf.eip = 0x20;                 /* DOS: its own buffers */
    CHECK(dosvm_user_buffer(v, 0x2010, 16) && dosvm_copy_region(v, 0x30000, 0x2100, 64, false) == 0);
    v->frame = cur; v->frame.tf.user_ss = 0x0200; v->frame.tf.user_esp = 0x1F00;   /* on DOS's stack */
    CHECK(dosvm_user_buffer(v, 0x2010, 16));
    /* A stub at F000h: its caller's return address decides. */
    uint16_t back[2] = {0x0104, CODE_SEG};
    CHECK(!dosvm_write(v, (STACK_SEG << 4) + 0x100, back, 4));
    v->frame = cur; v->frame.tf.cs = 0xF000; v->frame.tf.eip = 0x1234;
    v->frame.tf.user_ss = STACK_SEG; v->frame.tf.user_esp = 0x100;
    CHECK(!dosvm_user_buffer(v, 0x2010, 16));
    back[1] = WP_KERNEL_SEG; CHECK(!dosvm_write(v, (STACK_SEG << 4) + 0x100, back, 4));
    CHECK(dosvm_user_buffer(v, 0x2010, 16));
    v->frame_pm = true;                                                     /* a DPMI client: application */
    CHECK(!dosvm_user_buffer(v, 0x2010, 16) && !dosvm_client_buffer(v, 0x3000, 0x32) && dosvm_client_buffer(v, 0x6000, 0x32));
    CHECK(v->wp.refused == refused + 3);
    destroy(v, true); empty();

    /* fx-kfix2 (review P2-2): a DPMI client's execute watchpoint (0B00h) on
     * the same instruction as Protected's return breakpoint: one #DB with
     * both B-bits. Protected closes the pages and the client's hit is still
     * recorded for 0B02h (before the fix the branch consumed the #DB). */
    v = dpmi_vm(false); v86_start();
    CHECK(!wp_arm_at(v, &m) && v->wp.state == DOSVM_WP_CLOSED);
    const uint32_t back_at = (CODE_SEG << 4) + 0x104;
    v->dpmi.watch[0] = (struct dpmi_watch){.used = true, .size = 1, .type = 0, .addr = back_at};
    dpmi_reload_debug(v);
    wp_return_push(&v->wp, back_at, false);
    wp_open(v, DOSVM_WP_DATA);
    CHECK(v->wp.state == DOSVM_WP_DATA && v->wp.bp_dr7 && v->wp.bp_slot != 0 && v->wp.bp_slot < 4);
    cur.tf.eip = 0x104;
    debug_dr6 = (1u << v->wp.bp_slot) | 1u;
    step(v, 1, 0);
    CHECK(!left && v->wp.state == DOSVM_WP_CLOSED && v->wp.return_hits == 1 && !v->wp.returns);
    CHECK(v->dpmi.watch[0].hit && (cur.tf.eflags & (1u << 16)) && cur.tf.eip == 0x104);
    /* A hit of the client's slot alone takes the ordinary path, as before. */
    v->dpmi.watch[0].hit = false;
    debug_dr6 = 1u; step(v, 1, 0);
    CHECK(!left && v->dpmi.watch[0].hit);
    destroy(v, true); empty();

    /* Refused maps: no protected page, no system span. */
    v = dpmi_vm(false);
    struct dosvm_wp_map none = m; none.range[0] = (struct dosvm_wp_span){0x2010, 0x2FF0}; none.ranges = 1;
    CHECK(wp_arm_at(v, &none) == -EINVAL && !v->wp.armed);
    none = m; none.systems = 0;
    CHECK(wp_arm_at(v, &none) == -EINVAL && !v->wp.armed);
    destroy(v, true); empty();
    puts("PASS fx-bc-dos3 Protected paths: A20-off alias read-only, system write fault opens and the next "
         "application return closes, PM client store is a violation, empty maps refused");
}
/* fx-kfix-r7 (review P2-3): a DPMI client's 3Fh into the DOS system area
 * (a selector over kernel data) is refused with CF and AX=5 before DOS runs;
 * before the fix the translation sent the buffer to DOS directly. */
static void test_protect_dpmi21(void)
{
    uint16_t psp;
    struct dosvm *v = t21_start(1, &psp);
    uint16_t data = r16(cur.tf.ds);
    struct dosvm_wp_map m = wp_test_map();
    CHECK(!wp_arm_at(v, &m) && v->wp.state == DOSVM_WP_CLOSED);
    cur.tf.ecx = 1; int31(v, 0x0000); CHECK(!cf());
    uint16_t sel = r16(cur.tf.eax);
    cur.tf.ebx = sel; cur.tf.ecx = 0; cur.tf.edx = 0x2000; int31(v, 0x0007); CHECK(!cf());
    cur.tf.ebx = sel; cur.tf.ecx = 0; cur.tf.edx = 0x0FFF; int31(v, 0x0008); CHECK(!cf());
    uint8_t before[16], after[16];
    CHECK(!dosvm_read(v, 0x2000, before, sizeof(before)));
    unsigned calls = dos_calls;
    dos_file_pos = 0; dos_file_size = 30000;
    cur.tf.ds = sel; cur.tf.ebx = 5; cur.tf.ecx = 16; cur.tf.edx = 0; cur.tf.eax = 0x3F00;
    pm_int(v, 0x21);
    CHECK(in_pm() && cf() && r16(cur.tf.eax) == 5 && dos_calls == calls);
    CHECK(!dosvm_read(v, 0x2000, after, sizeof(after)) && !memcmp(before, after, sizeof(before)));
    /* The client's own memory still reads. */
    cur.tf.ds = data; cur.tf.ebx = 5; cur.tf.ecx = 16; cur.tf.edx = 0x400; cur.tf.eax = 0x3F00;
    CHECK(pm_dos(v) == 1 && !cf() && r16(cur.tf.eax) == 16);
    t21_end(v);
    puts("PASS fx-kfix-r7 Protected DPMI 3Fh: a client buffer over kernel data is refused (AX=5) before DOS runs");
}
static void test_protect(void)
{
#ifdef CIUKI_DOSVM_GUEST_CPU
    test_protect_cpu();
    test_protect_cpu_retf();
    test_protect_cpu_tsr();
#endif
    test_protect_dpmi21();
#ifndef DOS3_BASELINE
    test_protect_paths();
#else
    (void)test_protect_paths;
#endif
}
