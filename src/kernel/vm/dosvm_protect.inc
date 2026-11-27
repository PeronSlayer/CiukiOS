/* fx-bc-dos3: page-level PIF "Protected" in the V86 monitor.
 *
 * Windows 98 offers a per-program global memory-protection attribute that
 * "allows the MS-DOS system area to be protected from errant MS-DOS-based
 * applications" (Resource Kit ch. 25, wrkc25_1.htm); a VM's errant access
 * ends the application with a notice (wrkc25_5.htm). Microsoft's Windows 95
 * Reviewer's Guide adds that the mode is off by default "because of the
 * overhead required to validate memory access requests": the protection is
 * a page-level check of the VM's writes, not only an INT 21h check.
 *
 * Here (docs/validation/fx-bc-dos3.md):
 * - Protected pages: the 4 KiB pages lying wholly inside the system ranges
 *   the DFV2 final bind records (fx-bc-dos2: kernel DGROUP, resident kernel
 *   text, the CIUKIDF driver extent), conventional memory only, never page 0
 *   (IVT/BIOS data). Partial pages at a range edge may hold arena or program
 *   bytes and stay writable.
 * - While application code runs they are read-only for ring-3 guest code
 *   (Intel SDM Vol. 3A 4.6: a user-mode write to a page with R/W=0 is a #PF
 *   with error code P|W|U). The monitor's own writes (dosvm_write, DMA, the
 *   DFV2 IFS) use the frames directly and are not affected.
 * - System code may write them: the kernel image from 0060:0000 to the first
 *   MCB and every DOS-owned "SD" arena block (FreeDOS KernelAllocPara puts
 *   DEVICE=/DEVICEHIGH drivers, FILES, BUFFERS, STACKS and the CDS there).
 *   A write fault from system code opens every protected page and the
 *   instruction restarts; a write fault from application code (V86 outside
 *   the system spans, or any protected-mode client code) stops the VM with
 *   the protected_violation record.
 * - Bounded cost: an INT 21h whose IVT target is the kernel opens the data
 *   pages at that exit (the trap exists already), so the kernel's normal
 *   writes (InDOS, its stacks, the SDA) never fault; text pages are opened
 *   only by a system write fault (K2043 keeps no resident variables in
 *   HMA_TEXT). Every return to application code closes the pages; while
 *   they are open the VM runs without VME so the kernel's IRET back to the
 *   application traps and closes them exactly there.
 * - fx-kfix-r7 (review P2-1): a return that is not an IRET does not trap
 *   (K2043 entry.asm ends INT 25h/26h with RETF, MS-DOS's contract that
 *   leaves the flags on the stack; int2f.asm ends AH=11h with RETF 2). At
 *   every DOS entry from application code the caller's return CS:IP (the
 *   frame the INT pushed) is recorded; while the pages are open the newest
 *   one is an instruction breakpoint (Intel SDM Vol. 3B 18.2.4, 18.3.1.1:
 *   a fault before the instruction executes, at the linear address CS*16+IP
 *   in V86), so the application's first instruction after any kind of
 *   return closes them. While armed, the DOS vectors 20h-2Fh trap under
 *   VME too, so that every DOS entry is seen.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "dos_unified.h"

#define DOSVM_WP_KERNEL_FIRST 0x600u      /* FreeDOS LOADSEG 0060h */


static inline bool wp_bit(const uint32_t *map, unsigned page)
{
    return page < 256u && ((map[page >> 5] >> (page & 31u)) & 1u);
}
/* The low page a guest linear address reaches: with A20 off, 100000h-
 * 10FFEFh wraps onto the first 64 KiB (dosvm_set_a20 maps the alias). */
static inline int wp_page(const struct dosvm *v, uint32_t linear)
{
    uint32_t page = linear >> 12;
    if (page >= 0x100u && page < 0x110u && !v->a20) page -= 0x100u;
    return page < 0x100u ? (int)page : -1;
}
static inline bool wp_writable(const struct dosvm_wp *w, unsigned page)
{
    return !wp_bit(w->page, page) || w->state == DOSVM_WP_ALL ||
        (w->state == DOSVM_WP_DATA && wp_bit(w->data, page));
}
/* dosvm_range: a monitor store into a protected page is the VMM's own
 * write (kernel provenance), never refused for the page's guest R/W bit. */
static inline bool dosvm_protect_covers(const struct dosvm *v, uint32_t linear)
{
    int page;
    return v->wp.armed && (page = wp_page(v, linear)) >= 0 && wp_bit(v->wp.page, (unsigned)page);
}
/* PTE flags of the A20-off alias of low page i (dosvm_set_a20). */
static inline uint32_t dosvm_protect_alias_flags(const struct dosvm *v, unsigned page)
{
    return v->wp.armed && !wp_writable(&v->wp, page) ? PTE_U : PTE_U | PTE_W;
}
static uint32_t *wp_pte(struct dosvm *v, unsigned page)
{
    uint32_t *pd = P2V(v->as.pd_phys);
    if (!(pd[0] & PTE_P)) return 0;
    return &((uint32_t *)P2V(pd[0] & ~0xFFFu))[page];
}
static void wp_set(struct dosvm *v, unsigned page, bool writable)
{
    for (unsigned at = page; at < page + 0x200u; at += 0x100u) {
        if (at != page && (page >= 16u || v->a20)) break; /* the alias exists only with A20 off */
        uint32_t *pte = wp_pte(v, at);
        if (!pte || !(*pte & PTE_P)) continue;
        uint32_t next = writable ? *pte | PTE_W : *pte & ~PTE_W;
        if (next == *pte) continue;
        *pte = next;
        if (read_cr3() == v->as.pd_phys) invlpg(at * PAGE_SIZE);
    }
}
/* fx-kfix-r7: the newest pending return is a breakpoint while the pages
 * are open (dpmi_reload_debug places it beside the client's watchpoints). */
static void wp_debug(struct dosvm *v)
{
    struct dosvm_wp *w = &v->wp;
    uint32_t want = w->state != DOSVM_WP_CLOSED && w->returns ? w->ret[w->returns - 1] : 0;
    if (want == w->bp_linear) return;
    w->bp_linear = want;
    dpmi_reload_debug(v);
    if (want && !w->bp_dr7) w->return_unarmed++;    /* every debug slot is the client's */
}
static void wp_apply(struct dosvm *v, enum dosvm_wp_state state)
{
    struct dosvm_wp *w = &v->wp;
    if (w->state == state) return;
    if (state > w->state) w->opens++; else w->closes++;
    w->state = (uint8_t)state;
    for (unsigned word = 0; word < 8; word++)
        for (uint32_t bits = w->page[word]; bits; bits &= bits - 1) {
            unsigned page = word * 32u + (unsigned)__builtin_ctz(bits);
            wp_set(v, page, wp_writable(w, page));
        }
    wp_debug(v);
}
/* Linear address of a V86 frame's CS:IP, wrapped like the CPU with A20 off. */
static inline uint32_t wp_code(const struct dosvm *v, const struct v86_frame *f)
{
    uint32_t at = (((uint32_t)f->tf.cs & 0xFFFFu) << 4) + (uint16_t)f->tf.eip;
    return at >= 0x100000u && !v->a20 ? at & 0xFFFFFu : at;
}
/* SYSTEM: may write the protected pages. NEUTRAL: firmware and VMM stubs
 * (system ROM and the F000h/F100h stubs, video ROM and the XMS entry page,
 * the IVT/BIOS data area), which the kernel calls with its own buffers and
 * whose returns keep the current state. Everything else is APP. */
static enum dosvm_wp_class wp_class(const struct dosvm *v, uint32_t at)
{
    const struct dosvm_wp_map *m = &v->wp.map;
    for (unsigned i = 0; i < m->systems; i++)
        if (at - m->system[i].first < m->system[i].end - m->system[i].first) return DOSVM_WP_SYSTEM;
    if (at < DOSVM_WP_KERNEL_FIRST || (at >= 0xC0000u && at < 0xC9000u) || (at >= 0xF0000u && at < 0x100000u))
        return DOSVM_WP_NEUTRAL;
    return DOSVM_WP_APP;
}
/* A V86 frame's provenance. Code running on the kernel's own stack (SS:SP
 * inside DGROUP, where K2043 switches for every INT 21h) runs on the
 * kernel's behalf: a TSR it calls through INT 2Fh (SHARE, loaded high) or
 * an application's IRQ handler that interrupted DOS. Its pushes land in
 * DGROUP like the kernel's own (measured on the host runner: SHARE at
 * C977:02F0 and Wolfenstein 3-D's handler at 2C7D:02C7, both SS=00D9h). */
static bool wp_kernel_stack(const struct dosvm *v, const struct v86_frame *f)
{
    const struct dosvm_wp_span *k = &v->wp.map.stack;
    uint32_t sp = (((uint32_t)f->tf.user_ss & 0xFFFFu) << 4) + (uint16_t)f->tf.user_esp;
    return sp - k->first < k->end - k->first;
}
static enum dosvm_wp_class wp_frame_class(const struct dosvm *v, const struct v86_frame *f)
{
    enum dosvm_wp_class c = wp_class(v, wp_code(v, f));
    if (c != DOSVM_WP_APP) return c;
    return wp_kernel_stack(v, f) ? DOSVM_WP_SYSTEM : DOSVM_WP_APP;
}
/* The resume point is one of the DOS vectors' IVT targets (INT 20h-2Fh,
 * K2043 main.c: 20h-28h, 2Ah and 2Fh, 23h-3Fh default handlers): a DOS
 * call is starting, from a V86 INT, a PM reflection or DPMI 0300h/0302h.
 * Only system code reaches this test (the caller checked the class). */
static bool wp_dos_entry(const struct dosvm *v, const struct v86_frame *f)
{
    if (!v->frames[0]) return false;
    const uint8_t *ivt = (const uint8_t *)P2V(v->frames[0]) + 0x20 * 4;
    for (unsigned n = 0; n < 16; n++, ivt += 4) {
        uint16_t ip = (uint16_t)(ivt[0] | ivt[1] << 8), cs = (uint16_t)(ivt[2] | ivt[3] << 8);
        if ((uint16_t)f->tf.cs == cs && (uint16_t)f->tf.eip == ip) return true;
    }
    return false;
}
/* fx-kfix-r7: the unwrapped linear address of a V86 CS:IP, the address an
 * instruction breakpoint compares (paging maps the A20-off alias). */
static inline uint32_t wp_linear(uint16_t cs, uint16_t ip) { return ((uint32_t)cs << 4) + ip; }
/* Push a return point (fault: committed from int_ret, review P2-3); the
 * oldest record goes when the list is full. */
static void wp_return_push(struct dosvm_wp *w, uint32_t at, bool fault)
{
    if (w->returns == DOSVM_WP_RETURNS) {
        memmove(w->ret, w->ret + 1, (DOSVM_WP_RETURNS - 1) * sizeof(w->ret[0]));
        w->returns--; w->return_dropped++; w->ret_fault >>= 1;
    }
    if (fault) w->ret_fault |= (uint8_t)(1u << w->returns);
    else w->ret_fault &= (uint8_t)~(1u << w->returns);
    w->ret[w->returns++] = at;
}
/* The return point of a V86 CS:IP when it is application code (the
 * class of the A20-wrapped address), else 0. */
static uint32_t wp_app_return(const struct dosvm *v, uint16_t cs, uint16_t ip)
{
    uint32_t at = wp_linear(cs, ip), low = at >= 0x100000u && !v->a20 ? at & 0xFFFFFu : at;
    return wp_class(v, low) == DOSVM_WP_APP ? at : 0;
}
/* A DOS entry from application code: the INT's frame is at SS:SP (IP, CS,
 * FLAGS). Its return point is recorded when it is application code; a
 * PM reflection or DPMI 0300h returns to the host's F000h stub, which
 * traps anyway. The INT trap noted the same point (int_ret): one record. */
static void wp_return_record(struct dosvm *v, const struct v86_frame *f)
{
    struct dosvm_wp *w = &v->wp;
    uint32_t ss = ((uint32_t)f->tf.user_ss & 0xFFFFu) << 4;
    uint16_t sp = (uint16_t)f->tf.user_esp, ip, cs;
    if (dosvm_read(v, ss + sp, &ip, 2) || dosvm_read(v, ss + (uint16_t)(sp + 2u), &cs, 2)) return;
    uint32_t at = wp_app_return(v, cs, ip);
    if (!at) return;
    if (w->int_ret == at) w->int_ret = 0;
    wp_return_push(w, at, false);
}
/* fx-kfix2 (review P2-3): a DOS vector INT trapped from application code
 * (interrupt_service, before the VMM serves or reflects it). While
 * Protected is armed the DOS vectors trap under VME too (vme_bitmap), so
 * every such INT is seen here, whether the IVT names DOS or a TSR's hook;
 * f's CS:IP is already past the INT, the application's return point. */
static inline void dosvm_protect_int(struct dosvm *v, const struct v86_frame *f, uint8_t vector)
{
    if (!v->wp.armed || vector < 0x20 || vector > 0x2F) return;
    uint32_t at = wp_app_return(v, (uint16_t)f->tf.cs, (uint16_t)f->tf.eip);
    if (at) v->wp.int_ret = at;
}
/* The application resumed at linear `at`: the newest DOS call returning
 * there is complete, and so is every later one (a termination or an abort
 * that never returned to its caller). */
static bool wp_returned(struct dosvm *v, uint32_t at)
{
    struct dosvm_wp *w = &v->wp;
    if (w->int_ret == at) w->int_ret = 0;
    for (unsigned i = w->returns; i-- > 0;)
        if (w->ret[i] == at) {
            w->returns = (uint8_t)i; w->ret_fault &= (uint8_t)((1u << i) - 1u);
            return true;
        }
    return false;
}
/* Open the pages for system code from closed (a DOS entry, a system write
 * fault): a DOS vector INT the application issued that no entry recorded
 * (its IVT names a TSR that chained into DOS with PUSHF/CALL FAR; K2043
 * then returns with RETF, which does not trap) becomes the newest return
 * point, so the breakpoint closes the pages when the application resumes. */
static void wp_open(struct dosvm *v, enum dosvm_wp_state state)
{
    struct dosvm_wp *w = &v->wp;
    if (w->state == DOSVM_WP_CLOSED && w->int_ret) {
        wp_return_push(w, w->int_ret, true);
        w->int_ret = 0;
    }
    wp_apply(v, state);
}
/* Every return to the guest (vme_return): close the pages for application
 * code; open the data pages for system code at a DOS entry, or resuming a
 * DOS call in progress (on the kernel's stack: the kernel interrupted by an
 * IRQ the DPMI host ran in the client's protected-mode handler, measured on
 * DOOM's DOS/4GW file calls). */
static inline void dosvm_protect_boundary(struct dosvm *v, const struct v86_frame *f)
{
    struct dosvm_wp *w = &v->wp;
    if (!w->armed) return;
    if (!(f->tf.eflags & V86_VM)) {
        if (w->state != DOSVM_WP_CLOSED) wp_apply(v, DOSVM_WP_CLOSED);
        return;
    }
    enum dosvm_wp_class c = wp_frame_class(v, f);
    if (c == DOSVM_WP_APP) {
        bool returned = wp_returned(v, wp_linear((uint16_t)f->tf.cs, (uint16_t)f->tf.eip));
        /* fx-kfix2: the pages close at application code that is not the
         * newest return point (a TSR hook DOS returned to with IRET): a
         * record committed from int_ret goes back there, so it neither
         * piles up in ret[] nor is lost if the hook calls DOS again; a DOS
         * vector INT trapped since (this very reflection) is the newer. */
        if (!returned && w->state != DOSVM_WP_CLOSED && w->returns && (w->ret_fault & (1u << (w->returns - 1)))) {
            w->returns--; w->ret_fault &= (uint8_t)~(1u << w->returns);
            if (!w->int_ret) w->int_ret = w->ret[w->returns];
        }
        if (w->state != DOSVM_WP_CLOSED) wp_apply(v, DOSVM_WP_CLOSED);
    } else if (c == DOSVM_WP_SYSTEM && w->state == DOSVM_WP_CLOSED && w->data_pages) {
        bool entry = wp_dos_entry(v, f);
        if (!entry && !wp_kernel_stack(v, f)) return;
        if (!entry) { wp_apply(v, DOSVM_WP_DATA); return; }
        wp_return_record(v, f);
        wp_open(v, DOSVM_WP_DATA);
    }
}
/* fx-kfix-r7 (review P2-1): the #DB of the return breakpoint (V86, a fault
 * before the application's instruction). The call is complete and the
 * application runs from here: close now, before any IRQ the tail delivers;
 * RF lets the instruction execute if a stale breakpoint were left.
 * fx-kfix2 (review P2-2): only Protected's own B-bit is consumed (cleared
 * in *dr6); the caller passes the rest (a DPMI client's watchpoint that hit
 * in the same #DB, SDM Vol. 3B 18.2.3: several B0-B3 can be set at once,
 * and BS) on to the client paths as before. */
static bool dosvm_protect_debug(struct dosvm *v, struct v86_frame *f, uint32_t *dr6)
{
    struct dosvm_wp *w = &v->wp;
    if (!w->armed || !w->bp_dr7 || w->bp_slot >= 4 || !(*dr6 & (1u << w->bp_slot))) return false;
    *dr6 &= ~(1u << w->bp_slot);           /* before closing: wp_debug moves bp_slot */
    w->return_hits++;
    f->tf.eflags |= 1u << 16;
    wp_returned(v, wp_linear((uint16_t)f->tf.cs, (uint16_t)f->tf.eip));
    if (w->state != DOSVM_WP_CLOSED) wp_apply(v, DOSVM_WP_CLOSED);
    else wp_debug(v);
    return true;
}
/* fx-kfix-r7 (review P2-3): who asked the VMM for this buffer. The frame
 * is the service's trapped frame: code at CS:IP, or for a firmware or VMM
 * stub (the F000h entry an IVT vector names) the caller its INT or far
 * CALL left at SS:SP; anything on the kernel's stack runs for DOS. A DPMI
 * client is always an application (decision 2 of fx-bc-dos3). */
static enum dosvm_wp_class wp_caller_class(struct dosvm *v, const struct v86_frame *f, bool pm)
{
    if (pm || !(f->tf.eflags & V86_VM)) return DOSVM_WP_APP;
    if (wp_kernel_stack(v, f)) return DOSVM_WP_SYSTEM;
    enum dosvm_wp_class c = wp_class(v, wp_code(v, f));
    if (c != DOSVM_WP_NEUTRAL) return c;
    uint32_t ss = ((uint32_t)f->tf.user_ss & 0xFFFFu) << 4;
    uint16_t sp = (uint16_t)f->tf.user_esp, ip, cs;
    if (dosvm_read(v, ss + sp, &ip, 2) || dosvm_read(v, ss + (uint16_t)(sp + 2u), &cs, 2)) return DOSVM_WP_APP;
    uint32_t at = wp_linear(cs, ip);
    return wp_class(v, at >= 0x100000u && !v->a20 ? at & 0xFFFFFu : at);
}
/* The DOS system area as the bind recorded it (the same text, data and
 * CIUKIDF ranges dos2's INT 21h checks use), reached directly or, with A20
 * off, through the 100000h-10FFFFh alias of the first 64 KiB. */
static bool wp_range_hit(const struct dosvm_wp_map *m, uint64_t first, uint64_t end)
{
    for (unsigned i = 0; i < m->ranges; i++) if (first < m->range[i].end && m->range[i].first < end) return true;
    return false;
}
static bool wp_system_range(const struct dosvm *v, uint32_t linear, uint32_t bytes)
{
    uint64_t first = linear, end = (uint64_t)linear + bytes;
    if (wp_range_hit(&v->wp.map, first, end)) return true;
    if (v->a20 || first >= 0x110000u || end <= 0x100000u) return false;
    uint64_t a = first < 0x100000u ? 0x100000u : first, b = end < 0x110000u ? end : 0x110000u;
    return wp_range_hit(&v->wp.map, a - 0x100000u, b - 0x100000u);
}
static bool wp_refuse(struct dosvm *v, const char *source, uint32_t linear, uint32_t bytes)
{
    if (v->wp.refused++ < 8 && !v->protect_logged)
        klog("[dosvm] protected_refused vm=%u source=%s linear=%05x bytes=%u pm=%u cs=%04x eip=%08x", v->info.key.id,
             source, linear, bytes, v->frame_pm ? 1u : 0u, (unsigned)v->frame.tf.cs & 0xFFFFu, v->frame.tf.eip);
    return false;
}
bool dosvm_client_buffer(struct dosvm *v, uint32_t linear, uint32_t bytes)
{
    /* Before the pages are armed the DOS boot (INIT code, the bind) runs
     * alone; the dos2 INT 21h checks already apply then. */
    if (!v->wp.armed || !bytes || !wp_system_range(v, linear, bytes)) return true;
    return wp_refuse(v, "client", linear, bytes);
}
bool dosvm_user_buffer(struct dosvm *v, uint32_t linear, uint32_t bytes)
{
    if (!v->wp.armed || !bytes || !wp_system_range(v, linear, bytes)) return true;
    if (wp_caller_class(v, &v->frame, v->frame_pm) != DOSVM_WP_APP) return true;
    return wp_refuse(v, "service", linear, bytes);
}
int dosvm_protect_arm(struct dosvm *v, const struct dosvm_wp_map *m)
{
    struct dosvm_wp *w = &v->wp;
    if (w->armed || !m || !m->systems || m->systems > DOSVM_WP_SPANS || !m->ranges ||
        m->ranges > DOSVM_WP_RANGES || !v->as.pd_phys) return -EINVAL;
    for (unsigned i = 0; i < m->systems; i++)
        if (m->system[i].first >= m->system[i].end || m->system[i].end > 0x110000u) return -EINVAL;
    struct dosvm_wp next = {.map = *m};
    for (unsigned i = 0; i < m->ranges; i++) {
        if (m->range[i].first >= m->range[i].end) return -EINVAL;
        uint32_t first = (m->range[i].first + PAGE_SIZE - 1) / PAGE_SIZE, end = m->range[i].end / PAGE_SIZE;
        if (first < 1) first = 1;            /* page 0: IVT and BIOS data, never protected */
        if (end > 0xA0u) end = 0xA0u;        /* conventional memory only */
        for (uint32_t page = first; page < end; page++) {
            if (!wp_bit(next.page, page)) next.pages++;
            next.page[page >> 5] |= 1u << (page & 31u);
            if (!m->text[i] && !wp_bit(next.data, page)) {
                next.data[page >> 5] |= 1u << (page & 31u);
                next.data_pages++;
            }
        }
    }
    if (!next.pages) return -EINVAL;
    /* Close from a fully writable state, then start the counters at zero.
     * Armed from a trap of system code (the DFV2 gate in CIUKIDF), the pages
     * stay open until the next return to the application closes them. */
    next.armed = true; next.state = DOSVM_WP_ALL; next.bp_slot = 4;
    *w = next;
    v->vme_map_valid = false;   /* fx-kfix-r7: the DOS vectors trap from now on (vme_bitmap) */
    if (v->frame_pm || wp_frame_class(v, &v->frame) == DOSVM_WP_APP) wp_apply(v, DOSVM_WP_CLOSED);
    w->opens = w->closes = 0;
    return 0;
}
/* A #PF on a protected page. 0: handled (opened for system code, the write
 * restarts; or a violation, the VM stopping); -ENOENT: not this feature's. */
static int dosvm_protect_fault(struct dosvm *v, struct v86_frame *f, uint32_t cr2, uint32_t err, bool pm)
{
    struct dosvm_wp *w = &v->wp;
    if (!w->armed || (err & 7u) != 7u) return -ENOENT;     /* present, write, user */
    int page = wp_page(v, cr2);
    if (page < 0 || !wp_bit(w->page, (unsigned)page)) return -ENOENT;
    if (!pm && wp_frame_class(v, f) != DOSVM_WP_APP) {
        /* Already open: not a protection fault of ours (no restart loop). */
        if (w->state == DOSVM_WP_ALL) return -ENOENT;
        w->system_faults++; w->last_code = wp_code(v, f); w->last_store = cr2;
        wp_open(v, DOSVM_WP_ALL);
        return 0;
    }
    w->violations++;
    uint32_t linear = ((uint32_t)page << 12) | (cr2 & 0xFFFu);
    const char *name = "DOS system area";
    for (unsigned i = 0; i < w->map.ranges; i++)
        if (linear >= w->map.range[i].first && linear < w->map.range[i].end && w->map.name[i]) name = w->map.name[i];
    struct dos_unified *u = v->unified;
    if (u && !u->protect.violated) { u->protect.violated = true; u->protect.violation = name; }
    if (!v->protect_logged) {
        v->protect_logged = true;
        klog("[dosvm] protected_violation vm=%u generation=%u structure=%s verified=%u refused=%u "
             "source=page linear=%05x pm=%u cs=%04x eip=%08x",
             v->info.key.id, v->info.key.generation, name, u ? u->protect.verified : 0, u ? u->protect.refused : 0,
             linear, pm ? 1u : 0u, (unsigned)f->tf.cs & 0xFFFFu, f->tf.eip);
    }
    v->info.fault_vector = 14; v->info.fault_address = cr2; v->info.fault_error = err;
    v->info.fault_eip = pm ? f->tf.eip : wp_code(v, f);
    dosvm_stop(v->info.key, DOSVM_FAULT);
    return 0;
}
/* One summary per VM at stop: the lead's "no fault on the normal path"
 * evidence (system_faults) and the number of open/close transitions. */
static void dosvm_protect_report(struct dosvm *v)
{
    const struct dosvm_wp *w = &v->wp;
    if (!w->armed) return;
    klog("[dosvm] protected_pages_stats vm=%u generation=%u pages=%u opens=%u closes=%u system_faults=%u violations=%u "
         "last=%05x>%05x return_hits=%u return_unarmed=%u return_dropped=%u refused=%u", v->info.key.id,
         v->info.key.generation, w->pages, w->opens, w->closes, w->system_faults, w->violations, w->last_code,
         w->last_store, w->return_hits, w->return_unarmed, w->return_dropped, w->refused);
}
