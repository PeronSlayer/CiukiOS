/* fx-wc2-ems: INT 67h replay helpers over the production trap transport
 * (fake CPU frames, dosvm_dpmi_test.inc step()). Shared by the EMS checks
 * (dosvm_ems_test.inc) and the mapping-storm cost bench
 * (dosvm_exit_bench.c), which also builds against the pre-fix sources to
 * measure the old route. SPDX-License-Identifier: GPL-2.0-only */
#ifndef DOSVM_EMS_REPLAY_INC
#define DOSVM_EMS_REPLAY_INC
#define EMS_CODE_SEG 0x3000u
#define EMS_CODE_IP 0x0200u
#define EMS_DATA_OFF 0x0400u   /* DS:SI / ES:DI buffers at 3000:0400 */
#define EMS_PM_CODE 0x30300u   /* flat PM client code */
#define EMS_PM_STRUCT 0x29000u /* DPMI real-mode call structure */
#define EMS_POOL_BYTES (4u * 1024u * 1024u)
/* The transport one exit goes through: step() here, the trap-entry offer
 * plus step() in the exit bench (cost_step). */
static void (*ems_exit)(struct dosvm *, unsigned, uint32_t);
static void ems_exit_step(struct dosvm *v, unsigned vector, uint32_t err) { step(v, vector, err); }
struct ems_route { unsigned exits, irets; };
static bool ems_at_iret(struct dosvm *v)
{
    uint8_t op = 0;
    return !in_pm() && !dosvm_read(v, cs_linear(v), &op, 1) && op == 0xCF;
}
/* One guest INT n (V86 or PM) or INT 31h from the current CS:EIP, run
 * through the trap transport until the next instruction of the caller
 * retires. irets: exits that were the stub's IRET, which a VME CPU retires
 * without an exit (Intel SDM 3B 20.3/20.4: IRET with VIP clear). */
static struct ems_route ems_trap(struct dosvm *v, uint32_t err)
{
    bool pm = in_pm();
    uint32_t cs = cur.tf.cs, ip = cur.tf.eip + 2;
    struct ems_route r = {0, 0};
    if (!ems_exit) ems_exit = ems_exit_step;
    ems_exit(v, 13, err); r.exits++;
    while (!(in_pm() == pm && cur.tf.cs == cs && cur.tf.eip == ip)) {
        CHECK(r.exits < 8);  /* left: a mode switch (PM reflection, return stub) */
        if (ems_at_iret(v)) r.irets++;
        ems_exit(v, 13, 0); r.exits++;
    }
    return r;
}
static void ems_vector_stub(struct dosvm *v)
{ const uint16_t entry[2] = {0x0000, 0xF100}; CHECK(!dosvm_write(v, 0x67 * 4, entry, sizeof(entry))); }
/* A booted real-mode VM with a 4 MiB pool; code at 3000:0200 is INT 67h. */
static struct dosvm *ems_rm_vm(bool locked)
{
    struct dosvm *v; struct dosvm_config c = {.commitment = DOSVM_LOW_CAP + EMS_POOL_BYTES, .memory_locked = locked};
    CHECK(dosvm_create(&c, &v) == 0 && v);
    CHECK(!dosvm_boot(v)); v86_start();
    v->info.dos_ready = true;
    v->monitor.pic[0].imr = v->monitor.pic[1].imr = 0xFF;
    v->monitor.state = V86_RUNNING;
    ems_vector_stub(v);
    const uint8_t code[] = {0xCD, 0x67, 0x90};
    CHECK(!dosvm_write(v, EMS_CODE_SEG * 16 + EMS_CODE_IP, code, sizeof(code)));
    return v;
}
/* A 32-bit DPMI client (flat selectors 900/901) whose IVT 67h is the stub. */
static struct dosvm *ems_pm_vm(void)
{
    struct dosvm *v = dpmi_vm(true);
    v86_start(); enter(v, true);
    client_desc(v, 900, 0, UINT32_MAX, 0xFA, 0x40);
    client_desc(v, 901, 0, UINT32_MAX, 0xF2, 0x40);
    memset(&cur, 0, sizeof(cur));
    cur.tf.cs = DPMI_SEL(900); cur.tf.user_ss = cur.tf.ds = cur.tf.es = DPMI_SEL(901);
    cur.tf.user_esp = 0x28000; cur.tf.eflags = V86_IF | 2;
    v->monitor.pic[0].imr = v->monitor.pic[1].imr = 0xFF;
    ems_vector_stub(v);
    return v;
}
static void ems_rm_regs(uint16_t ax, uint16_t bx, uint16_t cx, uint16_t dx)
{
    cur.tf.cs = EMS_CODE_SEG; cur.tf.eip = EMS_CODE_IP;
    cur.ds = cur.es = EMS_CODE_SEG; cur.tf.esi = cur.tf.edi = EMS_DATA_OFF;
    cur.tf.eax = ax; cur.tf.ebx = bx; cur.tf.ecx = cx; cur.tf.edx = dx;
}
/* V86 INT 67h at 3000:0200. Returns AH; *route gets the exits. */
static uint8_t ems_rm(struct dosvm *v, uint16_t ax, uint16_t bx, uint16_t cx, uint16_t dx, struct ems_route *route)
{
    ems_rm_regs(ax, bx, cx, dx);
    struct ems_route r = ems_trap(v, 0);
    if (route) *route = r;
    return (uint8_t)(cur.tf.eax >> 8);
}
static uint8_t ems_pm(struct dosvm *v, uint16_t ax, uint16_t bx, uint16_t dx, struct ems_route *route)
{
    const uint8_t code[] = {0xCD, 0x67, 0x90};
    CHECK(!dosvm_write(v, EMS_PM_CODE, code, sizeof(code)));
    cur.tf.cs = DPMI_SEL(900); cur.tf.eip = EMS_PM_CODE;
    cur.tf.eax = ax; cur.tf.ebx = bx; cur.tf.edx = dx;
    struct ems_route r = ems_trap(v, 0x67u << 3 | 2);
    if (route) *route = r;
    return (uint8_t)(cur.tf.eax >> 8);
}
/* DPMI 0300h BL=67h (or 0302h to F100:0000) with a real-mode call
 * structure; DS:SI and ES:DI of the structure are 3000:0400. Returns the
 * structure's AH. */
static uint8_t ems_rmcall(struct dosvm *v, uint16_t fn, uint16_t ax, uint16_t bx, uint16_t cx, uint16_t dx,
                          struct ems_route *route)
{
    uint8_t s[0x32] = {0};
    vm_w32(s, EMS_DATA_OFF); vm_w32(s + 4, EMS_DATA_OFF);
    vm_w32(s + 0x10, bx); vm_w32(s + 0x14, dx); vm_w32(s + 0x18, cx); vm_w32(s + 0x1C, ax);
    vm_w16(s + 0x20, 0x0202); vm_w16(s + 0x22, EMS_CODE_SEG); vm_w16(s + 0x24, EMS_CODE_SEG);
    if (fn == 0x0302) { vm_w16(s + 0x2A, 0); vm_w16(s + 0x2C, 0xF100); }
    CHECK(!dosvm_write(v, EMS_PM_STRUCT, s, sizeof(s)));
    const uint8_t code[] = {0xCD, 0x31, 0x90};
    CHECK(!dosvm_write(v, EMS_PM_CODE, code, sizeof(code)));
    cur.tf.cs = DPMI_SEL(900); cur.tf.eip = EMS_PM_CODE;
    cur.tf.eax = fn; cur.tf.ebx = 0x67; cur.tf.ecx = 0; cur.tf.edi = EMS_PM_STRUCT; cur.es = DPMI_SEL(901);
    struct ems_route r = ems_trap(v, 0x31u << 3 | 2);
    if (route) *route = r;
    CHECK(!(cur.tf.eflags & V86_CF));
    CHECK(!dosvm_read(v, EMS_PM_STRUCT, s, sizeof(s)));
    return s[0x1D];
}
/* The window page w names logical page `page` of handle h. */
static bool ems_window_is(struct dosvm *v, unsigned window, unsigned handle, unsigned page)
{
    const struct vm_ems_handle *h = &v->memory.ems[handle - 1];
    for (unsigned j = 0; j < 4; j++) {
        uint32_t index = (h->block.base - VM_POOL_BASE) / PAGE_SIZE + page * 4 + j;
        if (v->memory.pool.window[window * 4 + j] != index + 1) return false;
        uint32_t alias = as_lookup(&v->as, 0xE0000 + (window * 4 + j) * PAGE_SIZE, 0);
        if (alias && alias != as_lookup(&v->as, h->block.base + (page * 4 + j) * PAGE_SIZE, 0)) return false;
    }
    return true;
}
static __attribute__((unused)) bool ems_window_free(struct dosvm *v, unsigned window)
{
    for (unsigned j = 0; j < 4; j++)
        if (v->memory.pool.window[window * 4 + j] ||
            as_lookup(&v->as, 0xE0000 + (window * 4 + j) * PAGE_SIZE, 0) != v->frames[0xE0 + window * 4 + j]) return false;
    return true;
}
static void ems_write_pairs(struct dosvm *v, const uint16_t *pairs, unsigned count)
{ CHECK(!dosvm_write(v, EMS_CODE_SEG * 16 + EMS_DATA_OFF, pairs, count * 4)); }

#endif
