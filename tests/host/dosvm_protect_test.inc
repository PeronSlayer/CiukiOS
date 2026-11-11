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
        step(v, ev.vector, ev.err);
    }
    return traps;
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
static void test_protect(void)
{
#ifdef CIUKI_DOSVM_GUEST_CPU
    test_protect_cpu();
#endif
#ifndef DOS3_BASELINE
    test_protect_paths();
#else
    (void)test_protect_paths;
#endif
}
