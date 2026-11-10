/* fx-wc2-ems: LIM EMS 4.0 through the production trap transport. The owner
 * reported Warcraft II slow with EMS on real hardware and no measurement
 * existed; every INT 67h reflected to the F100:0000 stub (INT 67h trap, the
 * stub's INT FEh exit, its IRET without VME) and every map request rewrote
 * all sixteen frame PTEs. Checked here: one exit per call where the
 * guest's vector is the stub's own (V86 INT 67h, PM INT 67h register-only
 * functions, DPMI 0300h/0302h), reflection kept for a hooked vector and for
 * Functions 27/28 (55h/56h); only the windows a request changes are
 * rewritten (4 PTEs per window); an EMS 4.0 conformance subset over the
 * new route; the mapping-storm bound; the vm_perf_ems row.
 * Included by dosvm_test.c (and dosvm_exit_bench.c through it).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "dosvm_ems_replay.inc"
/* EMS 4.0 conformance subset over the direct route (LIM EMS 4.0, ch. 3:
 * Functions 1-5, 7-9, 12, 15-17, 23; error codes 83h, 8Ah, 8Bh, 8Dh, 8Eh). */
static void test_ems_conformance(bool locked)
{
    struct dosvm *v = ems_rm_vm(locked);
    struct ems_route r;
    uint32_t rm = v->perf.ems.rm;
    CHECK(!ems_rm(v, 0x4000, 0, 0, 0, &r) && r.exits == 1);                     /* 1 status */
    CHECK(!ems_rm(v, 0x4100, 0, 0, 0, 0) && (uint16_t)cur.tf.ebx == 0xE000);    /* 2 frame */
    CHECK(!ems_rm(v, 0x4200, 0, 0, 0, 0) && (uint16_t)cur.tf.edx == 256);       /* 3 pages */
    CHECK(!ems_rm(v, 0x4300, 8, 0, 0, 0)); unsigned h = (uint16_t)cur.tf.edx;    /* 4 allocate */
    CHECK(h == 1 && v->memory.ems[0].block.bytes == 8 * VM_EMS_PAGE);
    CHECK(!ems_rm(v, 0x4300, 4, 0, 0, 0)); unsigned h2 = (uint16_t)cur.tf.edx;
    /* 5 map/unmap: only the named window changes, four PTEs. */
    struct dosvm_ems_count c0 = v->perf.ems;
    CHECK(!ems_rm(v, 0x4401, 3, 0, h, &r) && r.exits == 1 && ems_window_is(v, 1, h, 3));
    CHECK(v->perf.ems.windows == c0.windows + 1 && v->perf.ems.ptes == c0.ptes + 4 && v->perf.ems.same == c0.same + 3);
    CHECK(ems_window_free(v, 0) && ems_window_free(v, 2) && ems_window_free(v, 3));
    c0 = v->perf.ems;
    CHECK(!ems_rm(v, 0x4401, 3, 0, h, 0) && ems_window_is(v, 1, h, 3));     /* same page: no PTE write */
    CHECK(v->perf.ems.ptes == c0.ptes && v->perf.ems.same == c0.same + 4 && v->perf.ems.maps == c0.maps);
    CHECK(ems_rm(v, 0x4401, 8, 0, h, 0) == 0x8A && ems_window_is(v, 1, h, 3));
    CHECK(ems_rm(v, 0x4404, 0, 0, h, 0) == 0x8B);
    CHECK(ems_rm(v, 0x4400, 0, 0, 9, 0) == 0x83);
    /* Bytes written through a window are the logical page's bytes. */
    uint8_t pattern[64], back[64];
    for (unsigned i = 0; i < sizeof(pattern); i++) pattern[i] = (uint8_t)(i * 13 + 5);
    CHECK(!dosvm_write(v, 0xE4000 + 0x2010, pattern, sizeof(pattern)));
    CHECK(!dosvm_read(v, v->memory.ems[0].block.base + 3 * VM_EMS_PAGE + 0x2010, back, sizeof(back)) &&
          !memcmp(back, pattern, sizeof(back)));
    CHECK(!ems_rm(v, 0x4401, 0xFFFF, 0, h, 0) && ems_window_free(v, 1));     /* unmap */
    /* 8/9 save/restore page map. */
    CHECK(!ems_rm(v, 0x4400, 2, 0, h2, 0) && !ems_rm(v, 0x4700, 0, 0, h, 0));
    CHECK(ems_rm(v, 0x4700, 0, 0, h, 0) == 0x8D);
    CHECK(!ems_rm(v, 0x4400, 5, 0, h, 0) && ems_window_is(v, 0, h, 5));
    CHECK(!ems_rm(v, 0x4800, 0, 0, h, 0) && ems_window_is(v, 0, h2, 2));
    CHECK(ems_rm(v, 0x4800, 0, 0, h, 0) == 0x8E);
    /* 17 map multiple (50h), by window number and by segment: one request,
     * every changed window rewritten once. */
    const uint16_t pairs[] = {0, 0, 1, 1, 2, 2, 3, 3};
    ems_write_pairs(v, pairs, 4);
    c0 = v->perf.ems;
    CHECK(!ems_rm(v, 0x5000, 0, 4, h, &r) && r.exits == 1);
    for (unsigned w = 0; w < 4; w++) CHECK(ems_window_is(v, w, h, w));
    CHECK(v->perf.ems.maps == c0.maps + 1 && v->perf.ems.windows == c0.windows + 4 && v->perf.ems.ptes == c0.ptes + 16);
    const uint16_t segments[] = {7, 0xE000, 6, 0xEC00};
    ems_write_pairs(v, segments, 2);
    c0 = v->perf.ems;
    CHECK(!ems_rm(v, 0x5001, 0, 2, h, 0) && ems_window_is(v, 0, h, 7) && ems_window_is(v, 3, h, 6) &&
          ems_window_is(v, 1, h, 1) && ems_window_is(v, 2, h, 2));
    CHECK(v->perf.ems.ptes == c0.ptes + 8 && v->perf.ems.same == c0.same + 2);
    const uint16_t bad[] = {1, 0, 9, 1};                                       /* 9 >= 8 pages */
    ems_write_pairs(v, bad, 2);
    CHECK(ems_rm(v, 0x5000, 0, 2, h, 0) == 0x8A && ems_window_is(v, 0, h, 7)); /* nothing applied */
    CHECK(ems_rm(v, 0x5000, 0, 5, h, 0) == 0x8B);
    /* 15 get/set page map (4Eh) round trip through the opaque record. */
    CHECK(!ems_rm(v, 0x4E00, 0, 0, 0, 0));
    CHECK(!ems_rm(v, 0x4400, 0xFFFF, 0, h, 0) && ems_window_free(v, 0));
    CHECK(!ems_rm(v, 0x4E01, 0, 0, 0, 0) && ems_window_is(v, 0, h, 7));
    /* 16 partial page map (4Fh): save window 3, change it, restore. */
    const uint16_t list[] = {1, 0xEC00};
    CHECK(!dosvm_write(v, EMS_CODE_SEG * 16 + EMS_DATA_OFF, list, sizeof(list)));
    cur.tf.esi = EMS_DATA_OFF;
    ems_rm_regs(0x4F00, 0, 0, 0); cur.tf.edi = EMS_DATA_OFF + 0x40; CHECK(ems_trap(v, 0).exits == 1 && !(cur.tf.eax >> 8 & 255));
    CHECK(!ems_rm(v, 0x4403, 0, 0, h2, 0) && ems_window_is(v, 3, h2, 0));
    ems_rm_regs(0x4F01, 0, 0, 0); cur.tf.esi = EMS_DATA_OFF + 0x40; CHECK(ems_trap(v, 0).exits == 1 && !(cur.tf.eax >> 8 & 255));
    CHECK(ems_window_is(v, 3, h, 6));
    /* 18 reallocate (51h): growth relocates past h2, windows follow. */
    CHECK(!ems_rm(v, 0x5100, 16, 0, h, 0) && v->memory.ems[0].block.bytes == 16 * VM_EMS_PAGE);
    CHECK(ems_window_is(v, 0, h, 7) && ems_window_is(v, 3, h, 6));
    CHECK(!ems_rm(v, 0x5100, 7, 0, h, 0) && ems_window_free(v, 0) && ems_window_is(v, 3, h, 6)); /* page 7 gone */
    /* 23 move (57h): conventional -> EMS, read back through a window. */
    uint8_t move[18] = {0};
    CHECK(!dosvm_write(v, 0x20000, pattern, sizeof(pattern)));
    vm_w32(move, sizeof(pattern)); move[4] = 0; vm_w16(move + 5, 0); vm_w16(move + 7, 0); vm_w16(move + 9, 0x2000);
    move[11] = 1; vm_w16(move + 12, h); vm_w16(move + 14, 0x100); vm_w16(move + 16, 6);
    CHECK(!dosvm_write(v, EMS_CODE_SEG * 16 + EMS_DATA_OFF, move, sizeof(move)));
    c0 = v->perf.ems;
    CHECK(!ems_rm(v, 0x5700, 0, 0, 0, 0) && v->perf.ems.moves == c0.moves + 1 && v->perf.ems.move_bytes == c0.move_bytes + sizeof(pattern));
    CHECK(!dosvm_read(v, 0xEC000 + 0x100, back, sizeof(back)) && !memcmp(back, pattern, sizeof(back)));
    /* 6 deallocate: the windows naming it are unmapped. */
    CHECK(!ems_rm(v, 0x4500, 0, 0, h, 0) && ems_window_free(v, 3) && !v->memory.ems[0].block.used);
    CHECK(!ems_rm(v, 0x4500, 0, 0, h2, 0) && !v->memory.ems_bytes);
    CHECK(v->perf.ems.rm > rm && v->perf.ems.calls >= v->perf.ems.rm);
    /* Every call above took one exit and no stub: all rm. */
    CHECK(v->perf.ems.rm - rm == v->perf.ems.calls);
    destroy(v, true); empty();
    printf("fx-wc2-ems: EMS 4.0 conformance subset over the direct route (%s pool) PASS\n", locked ? "locked" : "paged");
}
/* The route: one exit where the vector is the stub's; reflection kept for a
 * hooked vector and for 55h/56h, which need the stub's IRET frame. */
static void test_ems_route(void)
{
    struct dosvm *v = ems_rm_vm(false);
    struct ems_route r;
    unsigned lean = v->perf.lean_exits;
    CHECK(!ems_rm(v, 0x4300, 4, 0, 0, &r) && r.exits == 1 && v->perf.lean_exits == lean); unsigned h = (uint16_t)cur.tf.edx;
    CHECK(dosvm_ems_lean_ok(0x4400) && dosvm_ems_lean_ok(0x5001) && !dosvm_ems_lean_ok(0x5002) &&
          !dosvm_ems_lean_ok(0x4300) && !dosvm_ems_lean_ok(0x4500) && !dosvm_ems_lean_ok(0x5100) && !dosvm_ems_lean_ok(0x5700));
    CHECK(!ems_rm(v, 0x4402, 1, 0, h, &r) && ems_window_is(v, 2, h, 1));
    CHECK(r.exits == 1 && !r.irets && v->perf.lean_exits == lean + 1);       /* lean return */
    /* A refused lean route (here a pending reschedule) still answers at the
     * first trap, on the ordinary tail (interrupt_dispatch). */
    uint32_t rm = v->perf.ems.rm;
    g_need_resched = true;
    CHECK(!ems_rm(v, 0x4403, 2, 0, h, &r) && ems_window_is(v, 3, h, 2));
    g_need_resched = false;
    CHECK(r.exits == 1 && v->perf.lean_exits == lean + 1 && v->perf.ems.rm == rm + 1);
    /* A TSR hooking INT 67h sees the call: no direct answer. */
    const uint16_t hook[2] = {0x0000, 0x0051};
    const uint8_t iret = 0xCF;
    CHECK(!dosvm_write(v, 0x510, &iret, 1) && !dosvm_write(v, 0x67 * 4, hook, sizeof(hook)));
    uint32_t calls = v->perf.ems.calls;
    ems_rm_regs(0x4402, 2, 0, h); ems_exit(v, 13, 0);
    CHECK(!left && cur.tf.cs == 0x0051 && cur.tf.eip == 0 && v->perf.ems.calls == calls && ems_window_is(v, 2, h, 1));
    ems_vector_stub(v);
    /* 55h Alter Page Map and Jump: through the stub, which owns the frame. */
    uint8_t jump[9] = {0};
    vm_w32(jump, (EMS_CODE_SEG << 16) | 0x0300);
    jump[4] = 1; vm_w32(jump + 5, (EMS_CODE_SEG << 16) | (EMS_DATA_OFF + 0x20));
    const uint16_t pair[2] = {3, 0};
    CHECK(!dosvm_write(v, EMS_CODE_SEG * 16 + EMS_DATA_OFF, jump, sizeof(jump)) &&
          !dosvm_write(v, EMS_CODE_SEG * 16 + EMS_DATA_OFF + 0x20, pair, sizeof(pair)));
    rm = v->perf.ems.rm;
    ems_rm_regs(0x5500, 0, 0, h);
    unsigned exits = 0;
    ems_exit(v, 13, 0); exits++;
    CHECK(!left && cur.tf.cs == 0xF100 && !cur.tf.eip);
    while (!(cur.tf.cs == EMS_CODE_SEG && cur.tf.eip == 0x0300)) { CHECK(exits < 6); ems_exit(v, 13, 0); exits++; }
    CHECK(v->perf.ems.rm == rm && ems_window_is(v, 0, h, 3) && !(cur.tf.eax >> 8 & 255));
    struct v86_frame f = cur; f.tf.eax = 0x5600;
    CHECK(dosvm_ems_direct(v, &f, DOSVM_EMS_RM) == -ENOSYS);
    f.tf.eax = 0x5602; CHECK(!dosvm_ems_direct(v, &f, DOSVM_EMS_RM) && (uint16_t)f.tf.ebx == 10);
    destroy(v, true); empty();
    /* Protected mode: register-only functions in one exit; a pointer
     * function keeps the reflection (no real-mode segment for DS:SI). */
    v = ems_pm_vm();
    v->dpmi.cli_settled = true; v->dpmi.cli_miss_tick = 0; if (g_ticks < 5000) g_ticks = 5000;
    lean = v->perf.lean_exits;
    CHECK(!ems_pm(v, 0x4300, 4, 0, &r) && r.exits == 1); h = (uint16_t)cur.tf.edx;
    CHECK(v->perf.lean_exits == lean);                    /* allocation: the ordinary tail, one exit */
    v->monitor.vif = false;                                                    /* IF clear: ordinary route */
    CHECK(!ems_pm(v, 0x4C00, 0, h, &r) && r.exits == 1 && (uint16_t)cur.tf.ebx == 4 && v->perf.lean_exits == lean);
    v->monitor.vif = true;
    CHECK(!ems_pm(v, 0x4401, 2, h, &r) && r.exits == 1 && ems_window_is(v, 1, h, 2));
    CHECK(v->perf.lean_exits == lean + 1);                /* mapping: the lean return */
    CHECK(!ems_pm(v, 0x4200, 0, 0, &r) && r.exits == 1 && (uint16_t)cur.tf.edx == 256);
    CHECK(v->perf.ems.pm == 4);
    CHECK(dosvm_ems_register_only(0x4400) && !dosvm_ems_register_only(0x5000) && !dosvm_ems_register_only(0x4D00) &&
          dosvm_ems_register_only(0x4E03) && !dosvm_ems_register_only(0x4E00) && !dosvm_ems_register_only(0x5700));
    calls = v->perf.ems.calls;
    CHECK(ems_pm(v, 0x5000, 0, h, &r) != 0x84 && r.exits > 1 && v->perf.ems.pm == 4 && v->perf.ems.calls == calls + 1);
    /* DPMI 0300h and 0302h: the structure's DS:SI, one exit. */
    const uint16_t pairs[] = {1, 0, 3, 3};
    ems_write_pairs(v, pairs, 2);
    CHECK(!ems_rmcall(v, 0x0300, 0x5000, 0, 2, h, &r) && r.exits == 1 && ems_window_is(v, 0, h, 1) && ems_window_is(v, 3, h, 3));
    CHECK(!ems_rmcall(v, 0x0302, 0x4402, 2, 0, h, &r) && r.exits == 1 && ems_window_is(v, 2, h, 2));
    CHECK(ems_rmcall(v, 0x0300, 0x4400, 9, 0, h, &r) == 0x8A && r.exits == 1);
    CHECK(v->perf.ems.call == 3 && in_pm());
    destroy(v, true); empty();
    printf("fx-wc2-ems: INT 67h in one exit (V86, PM, DPMI 0300h/0302h); hooked vector and 55h reflect PASS\n");
}
/* Mapping storm: the access pattern of an EMS page cache (sprite or level
 * data in 16 KiB pages): 44h on rotating windows and pages with repeats,
 * and 50h of four pairs. Bound: one exit per call, four PTEs per changed
 * window, none for an unchanged one, over 4096 calls. */
static void test_ems_storm(void)
{
    struct dosvm *v = ems_rm_vm(false);
    CHECK(!ems_rm(v, 0x4300, 64, 0, 0, 0)); unsigned h = (uint16_t)cur.tf.edx;
    struct dosvm_ems_count c0 = v->perf.ems;
    unsigned exits = 0, irets = 0, calls = 0;
    for (unsigned i = 0; i < 4096; i++) {
        struct ems_route r;
        if (i % 8 == 7) {
            uint16_t pairs[8];
            for (unsigned w = 0; w < 4; w++) { pairs[w * 2] = (uint16_t)((i / 8 + w * 5) % 64); pairs[w * 2 + 1] = (uint16_t)w; }
            ems_write_pairs(v, pairs, 4);
            CHECK(!ems_rm(v, 0x5000, 0, 4, h, &r));
        } else CHECK(!ems_rm(v, (uint16_t)(0x4400 | (i & 3)), (uint16_t)((i * 7 / 3) % 64), 0, h, &r));
        exits += r.exits; irets += r.irets; calls++;
    }
    struct dosvm_ems_count c = v->perf.ems;
    CHECK(exits == calls && !irets);
    CHECK(c.ptes - c0.ptes == 4 * (c.windows - c0.windows));
    CHECK(c.windows - c0.windows + c.same - c0.same == 4 * calls);  /* every request names all four windows */
    printf("fx-wc2-ems: storm calls=%u exits=%u windows=%u same=%u ptes=%u PASS\n", calls, exits,
           c.windows - c0.windows, c.same - c0.same, c.ptes - c0.ptes);
    /* The window's vm_perf_ems row (perf_live, as the 5 s report runs it). */
    struct dosvm_perf_sample s; struct dosvm_disk_cost disk;
    memset(&s, 0, sizeof(s)); memset(&disk, 0, sizeof(disk));
    ems_row[0] = 0;
    perf_live(v, &s, 7, &disk);
    CHECK(strstr(ems_row, "group=vm_perf_ems ") && strstr(ems_row, " n=7 ") && strstr(ems_row, " map="));
    char route[48]; snprintf(route, sizeof(route), "route=%u/0/0/0", c.rm);
    CHECK(strstr(ems_row, route));
    ems_row[0] = 0; perf_live(v, &s, 8, &disk); CHECK(!ems_row[0]);          /* no EMS work, no row */
    /* The widest row of a 5 s window stays inside the 240-byte record:
     * seven-digit call counts (one call per 0.5 us), eight-digit PTE and
     * window figures, a five-digit generation and sample number. */
    v->info.key.generation = 99999;
    v->perf.ems = (struct dosvm_ems_count){9999999u, 9999999u, 0, 0, 9999999u, 9999999u, 39999996u, 39999996u,
        999999u, 9999999ull << 10, 0};
    v->perf.last_ems = (struct dosvm_ems_count){0};
    perf_live(v, &s, 99999, &disk); CHECK(strstr(ems_row, "group=vm_perf_ems "));
    destroy(v, true); empty();
}
static void test_ems_wc2(void)
{
    test_ems_conformance(true);
    test_ems_conformance(false);
    test_ems_route();
    test_ems_storm();
}
