/* Independent lock class checks through the production VM trap path.
 * The real DOS/4GW LE counterpart is src/probes/vm/dpmi_lock_dos4gw.c.
 * SPDX-License-Identifier: GPL-2.0-only */
/* Defined in dosvm_workloads_test.inc, included later by every build of dosvm_test.c. */
static void client_desc(struct dosvm *, unsigned, uint32_t, uint32_t, uint8_t, uint8_t);
static void lock_region_call(struct dosvm *v, unsigned ax, uint32_t linear, uint32_t bytes)
{
    /* High halves of these registers are not part of the split DPMI ABI. */
    cur.tf.ebx = 0xa5a50000u | (linear >> 16);
    cur.tf.ecx = 0x5a5a0000u | (uint16_t)linear;
    cur.tf.esi = 0xabcd0000u | (bytes >> 16);
    cur.tf.edi = 0xdcba0000u | (uint16_t)bytes;
    int31(v, ax);
}
static void test_dpmi_lock(void)
{
    for (unsigned bits = 0; bits < 2; bits++) {
        struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, bits != 0);
        CHECK(in_pm());
        cur.tf.ebx = 2; cur.tf.ecx = 0; int31(v, 0x0501); CHECK(!cf());
        uint32_t linear = ((uint32_t)r16(cur.tf.ebx) << 16) | r16(cur.tf.ecx);
        uint32_t handle = ((uint32_t)r16(cur.tf.esi) << 16) | r16(cur.tf.edi);
        uint32_t pinned = v->memory.pool.pinned;
        /* A relocated LE code object, data crossing pages, an untouched
         * 0501h extent with a nonzero size high word, conventional memory. */
        client_desc(v, 900, linear, 0x1ffff, 0xfa, bits ? 0x40 : 0);
        client_desc(v, 901, linear, 0x1ffff, 0xf2, bits ? 0x40 : 0);
        for (unsigned object = 0; object < 2; object++) {
            cur.tf.ebx = DPMI_SEL(900 + object); int31(v, 0x0006); CHECK(!cf());
            uint32_t base = ((uint32_t)r16(cur.tf.ecx) << 16) | r16(cur.tf.edx);
            CHECK(base == linear);
            uint32_t offset = object ? 0xff00 : 0xc620, length = object ? 0x10084 : 0x84;
            lock_region_call(v, 0x0600, base + offset, length); CHECK(!cf());
            lock_region_call(v, 0x0601, base + offset, length); CHECK(!cf());
        }
        lock_region_call(v, 0x0600, 0x410, 2); CHECK(!cf());
        lock_region_call(v, 0x0601, 0x410, 2); CHECK(!cf());
        for (unsigned n = 0; n < 260; n++) {
            lock_region_call(v, 0x0600, linear + 0xc620, 0x84); CHECK(!cf());
        }
        uint32_t page = (linear + 0xc620) >> 12;
        CHECK(v->dpmi.lock[page] == 260 && v->memory.pool.pinned == pinned + 1);
        /* Force 0503h relocation past a neighbouring extent: counts must
         * keep all 16 bits when copied to the new allocation. */
        cur.tf.ebx = 0; cur.tf.ecx = 4096; int31(v, 0x0501); CHECK(!cf());
        cur.tf.ebx = 3; cur.tf.ecx = 0; cur.tf.esi = handle >> 16; cur.tf.edi = handle;
        int31(v, 0x0503); CHECK(!cf());
        uint32_t moved = ((uint32_t)r16(cur.tf.ebx) << 16) | r16(cur.tf.ecx);
        CHECK(moved != linear && !v->dpmi.lock[page]);
        CHECK(v->dpmi.lock[(moved + 0xc620) >> 12] == 260);
        for (unsigned n = 0; n < 260; n++) {
            lock_region_call(v, 0x0601, moved + 0xc620, 0x84); CHECK(!cf());
        }
        CHECK(v->memory.pool.pinned == pinned);
        destroy(v, true); empty();
    }

    struct dosvm *v = dpmi_vm(true); v86_start(); enter(v, true); CHECK(in_pm());
    cur.tf.ebx = 0; cur.tf.ecx = 0x4000; int31(v, 0x0501); CHECK(!cf());
    uint32_t linear = ((uint32_t)r16(cur.tf.ebx) << 16) | r16(cur.tf.ecx);
    uint32_t first = linear >> 12, pinned = v->memory.pool.pinned;
    unsigned logs = dpmi_fail_logs;
    lock_region_call(v, 0x0600, linear + 0x3ff0, 0x20); CHECK(cf());
    CHECK(dpmi_fail_logs == logs + 1 && strstr(last_dpmi_fail_log, "fn=0600") &&
          strstr(last_dpmi_fail_log, "check=page_invalid") && strstr(last_dpmi_fail_log, "state=zero"));
    CHECK(!v->dpmi.lock[first + 3] && v->memory.pool.pinned == pinned);
    g_ticks += 1000;
    lock_region_call(v, 0x0600, 0xfffffff0, 32); CHECK(cf());
    CHECK(strstr(last_dpmi_fail_log, "check=range") && strstr(last_dpmi_fail_log, "page=fffff000"));

    /* Saturation is still contained and atomic, now at the logical 32-bit
     * counter limit. The preceding page must not acquire a partial lock. */
    lock_region_call(v, 0x0600, linear + 4096, 1); CHECK(!cf());
    v->dpmi.lock[first + 1] = DPMI_LOCK_MAX;
    g_ticks += 1000;
    lock_region_call(v, 0x0600, linear, 8192); CHECK(cf());
    CHECK(strstr(last_dpmi_fail_log, "check=lock_saturated") && !v->dpmi.lock[first]);
    CHECK(v->dpmi.lock[first + 1] == DPMI_LOCK_MAX && v->memory.pool.pinned == pinned + 1);
    v->dpmi.lock[first + 1] = 1;
    lock_region_call(v, 0x0601, linear + 4096, 1); CHECK(!cf());

    /* Two untouched pages: materialize/pin the first, then fail allocating
     * the second. Roll back the pin, preserving counts on the whole range. */
    fail_at = allocation_calls + 3;
    g_ticks += 1000;
    lock_region_call(v, 0x0600, linear + 8192, 8192); CHECK(cf());
    fail_at = 0;
    CHECK(strstr(last_dpmi_fail_log, "check=pin_failed") && strstr(last_dpmi_fail_log, "rc=-12"));
    CHECK(!v->dpmi.lock[first + 2] && !v->dpmi.lock[first + 3] && v->memory.pool.pinned == pinned);
    lock_region_call(v, 0x0600, linear + 8192, 8192); CHECK(!cf());
    lock_region_call(v, 0x0601, linear + 8192, 8192); CHECK(!cf());

    /* Every function has an independent first-failure budget, including
     * unknown functions. Repeated errors cannot flood ordinary boot logs. */
    logs = dpmi_fail_logs;
    for (unsigned n = 0; n < 100; n++) { lock_region_call(v, 0x0601, linear + 0x4000, 1); CHECK(cf()); }
    CHECK(dpmi_fail_logs == logs + 1 && strstr(last_dpmi_fail_log, "check=page_invalid"));
    for (unsigned n = 0; n < 8; n++) { g_ticks += 1000; int31(v, 0xffff); CHECK(cf()); }
    CHECK(v->dpmi_fail.emitted[DPMI_FAIL_BUCKETS - 1] == 4);
    logs = dpmi_fail_logs;
    g_ticks += 1000;
    lock_region_call(v, 0x0600, linear + 0x3ff0, 0x20); CHECK(cf());
    CHECK(dpmi_fail_logs == logs); /* four records already emitted for 0600h */
    destroy(v, true); empty();

    /* Measure the actual production default quota, including the resident
     * host stack. There is no second, smaller pin-page ceiling. The T23
     * profile's configured 512 MiB is a comparison, not a QEMU RAM ledger. */
    v = dpmi_vm_commitment(true, 0); v86_start(); enter(v, true); CHECK(in_pm());
    uint32_t bytes = v->memory.quota - DPMI_HSTACK_BYTES;
    cur.tf.ebx = bytes >> 16; cur.tf.ecx = bytes; int31(v, 0x0501); CHECK(!cf());
    linear = ((uint32_t)r16(cur.tf.ebx) << 16) | r16(cur.tf.ecx);
    lock_region_call(v, 0x0600, linear, bytes); CHECK(!cf());
    CHECK(v->memory.pool.pinned == v->memory.pool.pages && v->memory.pool.pages == 6144);
    printf("DPMI default pool measured: quota_pages=%u pinned_pages=%u bytes=%u; configured qemu-t23 RAM=512 MiB, pool=3/64 RAM\n",
           v->memory.pool.pages, v->memory.pool.pinned, v->memory.quota);
    lock_region_call(v, 0x0601, linear, bytes); CHECK(!cf());
    CHECK(v->memory.pool.pinned == v->dpmi.hstack.pages);
    destroy(v, true); empty();
    puts("DPMI locks: LE objects, selector bases, 0501h, low RAM, 260 nested/relocated locks, atomic refusals and bounded records PASS");
}
