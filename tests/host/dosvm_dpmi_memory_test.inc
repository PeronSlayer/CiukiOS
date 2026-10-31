/* Query/allocate/free agreement through the production INT 31h trap path.
 * SPDX-License-Identifier: GPL-2.0-only */
static void memory_info(struct dosvm *v, uint16_t data, uint32_t info[12])
{
    cur.tf.es = data; cur.tf.edi = 0x300; int31(v, 0x0500); CHECK(!cf());
    CHECK(!dosvm_read(v, (DATA_SEG << 4) + 0x300, info, 48));
    CHECK(info[1] == info[0] / PAGE_SIZE && info[2] <= info[1]);
}
static uint32_t memory_alloc(struct dosvm *v, uint32_t bytes)
{
    /* Match the captured client's full ECX and split BX:CX ABI. */
    cur.tf.ebx = bytes >> 16; cur.tf.ecx = bytes; int31(v, 0x0501);
    CHECK(!cf());
    return ((uint32_t)r16(cur.tf.esi) << 16) | r16(cur.tf.edi);
}
static void memory_free(struct dosvm *v, uint32_t handle)
{
    cur.tf.esi = handle >> 16; cur.tf.edi = handle; int31(v, 0x0502); CHECK(!cf());
}
static void memory_repeat_largest(struct dosvm *v, uint16_t data)
{
    uint32_t info[12], first = 0, pinned = v->memory.pool.pinned;
    uint32_t commit = v->memory.pool.commit, reserve = v->memory.pool.reserve;
    for (unsigned n = 0; n < 3; n++) {
        memory_info(v, data, info);
        CHECK(info[0] && info[7] >= info[1]);
        if (!n) first = info[0]; else CHECK(info[0] == first);
        uint32_t used = v->memory.used_pages;
        uint32_t handle = memory_alloc(v, info[0]);
        CHECK(v->memory.pool.pinned == pinned && v->memory.pool.commit == commit &&
              v->memory.pool.reserve == reserve && v->memory.used_pages == used + first / PAGE_SIZE);
        memory_info(v, data, info); CHECK(info[0] <= first);
        memory_free(v, handle);
        CHECK(v->memory.used_pages == used);
    }
    printf("DPMI memory: host=%u MiB largest=%08x query/allocate/free repeated PASS\n",
           HOST_PAGES / 256u, first);
}
/* fx-dosvm-beta1: Terminal Velocity's DOS/4GW, from a host replay of
 * GAME.EXE on the production DPMI host: after its last 0500h it allocates
 * these seven blocks, then asks for the reported largest block minus their
 * byte total rounded up to one page. The pool spends whole pages per block
 * (332 against 330), so on 343a6682 the request (01621000h) missed by 8 KiB
 * with 0161F000h free. The query now keeps DPMI_QUERY_RESERVE back. */
static void memory_dos4gw_heap(bool bits32)
{
    struct dosvm *v = dpmi_vm_commitment(true, DOSVM_RESIDENT_CAP);
    v86_start(); enter(v, bits32); CHECK(in_pm());
    uint16_t data = r16(cur.tf.ds); uint32_t info[12];
    memory_alloc(v, 0x60000); memory_alloc(v, 0x1000);     /* before the query, as captured */
    memory_info(v, data, info);
    static const uint32_t blocks[] = {0x1370, 0x250, 0x43560, 0x4B000, 0x500, 0xB8000, 0x1000};
    uint32_t total = 0, pages = 0;
    for (unsigned i = 0; i < sizeof(blocks) / sizeof(blocks[0]); i++) {
        memory_alloc(v, blocks[i]); total += blocks[i]; pages += (blocks[i] + PAGE_SIZE - 1) / PAGE_SIZE;
    }
    CHECK(pages == 332 && (total + PAGE_SIZE - 1) / PAGE_SIZE == 330);
    uint32_t request = info[0] - ((total + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1));
    uint32_t largest, free; dosvm_pool_query(v, &largest, &free);
    cur.tf.ebx = request >> 16; cur.tf.ecx = request; int31(v, 0x0501);
    if (cf()) fprintf(stderr, "dos4gw heap bits32=%u request=%08x largest=%08x reported=%08x\n", bits32, request, largest, info[0]);
    CHECK(!cf() && request <= largest);
    printf("fx-dosvm-beta1 DOS/4GW heap bits32=%u: reported=%08x blocks=7 (%u pages for %u) request=%08x free=%08x PASS\n",
           bits32, info[0], pages, (total + PAGE_SIZE - 1) / PAGE_SIZE, request, largest);
    destroy(v, true); empty();
}
static void test_dpmi_memory(void)
{
    memory_dos4gw_heap(false); memory_dos4gw_heap(true);
    for (unsigned bits = 0; bits < 2; bits++) {
        struct dosvm *v = dpmi_vm_commitment(true, DOSVM_RESIDENT_CAP);
        v86_start(); enter(v, bits != 0); CHECK(in_pm());
        uint16_t data = r16(cur.tf.ds);
        CHECK(v->memory.pool.pages == 6144 && sizeof(v->dpmi.lock[0]) >= 2);
        memory_repeat_largest(v, data);
        /* Recreate the refused byte count exactly with sufficient space. */
        uint32_t prefix = memory_alloc(v, VM_POOL_CAP - DPMI_HSTACK_BYTES - 0x01621000u);
        uint32_t base = ((uint32_t)r16(cur.tf.ebx) << 16) | r16(cur.tf.ecx);
        lock_region_call(v, 0x0600, base, 109 * PAGE_SIZE); CHECK(!cf());
        CHECK(v->memory.pool.pinned == 113); /* captured Terminal Velocity pin count */
        memory_repeat_largest(v, data);
        memory_free(v, prefix);
        CHECK(v->memory.pool.pinned == v->dpmi.hstack.pages);
        destroy(v, true); empty();
    }
    /* A free extent is unusable for 0501h when every handle is occupied. */
    struct dosvm *v = dpmi_vm_commitment(true, DOSVM_RESIDENT_CAP);
    v86_start(); enter(v, true); CHECK(in_pm());
    uint16_t data = r16(cur.tf.ds); uint32_t handles[DPMI_BLOCKS], info[12];
    for (unsigned i = 0; i < DPMI_BLOCKS; i++) handles[i] = memory_alloc(v, PAGE_SIZE);
    memory_info(v, data, info);
    printf("DPMI memory: all %u handles occupied, largest=%08x free_linear=%u pages\n",
           DPMI_BLOCKS, info[0], info[7]); fflush(stdout);
    /* A nonzero promise must survive an immediate 0501h of that size.
     * Historical hosts fail in memory_alloc(), before the zero-report check. */
    if (info[0]) memory_free(v, memory_alloc(v, info[0]));
    CHECK(!info[0] && !info[1] && !info[2] && info[7]);
    unsigned logs = dpmi_memory_logs;
    cur.tf.ebx = 0; cur.tf.ecx = PAGE_SIZE; int31(v, 0x0501); CHECK(cf());
    CHECK(strstr(last_dpmi_fail_log, "check=memory_handles") &&
          dpmi_memory_logs == logs + 1 && strstr(last_dpmi_memory_log, "handles=128/128") &&
          strstr(last_dpmi_memory_log, "reported=00000000") &&
          strstr(last_dpmi_memory_log, "commit=6144 reserve=6144"));
    for (unsigned i = 0; i < 100; i++) { int31(v, 0x0501); CHECK(cf()); }
    CHECK(dpmi_memory_logs == logs + 1);
    memory_free(v, handles[0]);
    memory_repeat_largest(v, data);
    for (unsigned i = 1; i < DPMI_BLOCKS; i++) memory_free(v, handles[i]);
    destroy(v, true); empty();

    /* Fragmentation, XMS sharing and a PIF cap with a partial-page room. */
    v = dpmi_vm_commitment(true, DOSVM_RESIDENT_CAP);
    v86_start(); enter(v, true); CHECK(in_pm()); data = r16(cur.tf.ds);
    struct vm_block xms = {0}; CHECK(dosvm_pool_alloc(v, &xms, PAGE_SIZE));
    uint32_t a = memory_alloc(v, PAGE_SIZE), b = memory_alloc(v, 2 * PAGE_SIZE);
    uint32_t c = memory_alloc(v, PAGE_SIZE);
    uint32_t tail = memory_alloc(v, VM_POOL_CAP - DPMI_HSTACK_BYTES - 5 * PAGE_SIZE);
    memory_free(v, b); memory_free(v, a);
    memory_repeat_largest(v, data); /* three-page hole; the tail is occupied */
    memory_free(v, c); memory_free(v, tail); dosvm_pool_free(v, &xms);
    v->memory.dpmi_kb = 13;
    a = memory_alloc(v, 1001);
    memory_info(v, data, info); CHECK(info[0] == 3 * PAGE_SIZE && info[5] == 3);
    memory_repeat_largest(v, data);
    g_ticks += 1000;
    cur.tf.ebx = 0; cur.tf.ecx = 13 * 1024; int31(v, 0x0501); CHECK(cf());
    CHECK(strstr(last_dpmi_fail_log, "check=memory_limit"));
    memory_free(v, a);
    v->memory.dpmi_kb = CIUKI_DOSVM_LIMIT_NONE;
    memory_info(v, data, info); CHECK(!info[0] && !info[1] && !info[2]);
    v->memory.dpmi_kb = CIUKI_DOSVM_LIMIT_AUTO;
    g_ticks += 1000;
    cur.tf.ebx = 0; cur.tf.ecx = 0; int31(v, 0x0501); CHECK(cf());
    CHECK(strstr(last_dpmi_fail_log, "check=memory_size"));
    g_ticks += 1000;
    cur.tf.ebx = VM_POOL_CAP >> 16; cur.tf.ecx = VM_POOL_CAP; int31(v, 0x0501); CHECK(cf());
    CHECK(strstr(last_dpmi_fail_log, "check=memory_pool"));
    memory_repeat_largest(v, data);
    destroy(v, true); empty();
    puts("DPMI memory: handle exhaustion/reuse, fragmentation, shared pool, PIF rounding and bounded refusal attribution PASS");
}
