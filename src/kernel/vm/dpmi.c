/* Kernel-owned DPMI 0.9 host for DOS VMs (directive f3-04): discovery and
 * entry (INT 2Fh/1686h/1687h), client lifetime and cleanup, the complete
 * INT 31h table of dos-dpmi-contract.md with its refusals, and the V86
 * monitor hooks. DPMI 0.9 (July 1990) sections 4-19; DJGPP DPMI index for
 * numbering; DPMI 1.0 notes on 0.9 version numbers (DL/AL = 90 decimal).
 * Research and decisions: docs/design/f3-acceptance.md, f3-04.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "dosvm_internal.h"

/* INT 31h row index: the 0.9 table plus the DPMI 1.0-only functions the
 * contract lists as unsupported, in numeric order (77 rows). */
static const uint16_t rows[] = {
    0x0000, 0x0001, 0x0002, 0x0003, 0x0004, 0x0005, 0x0006, 0x0007, 0x0008, 0x0009, 0x000A, 0x000B,
    0x000C, 0x000D, 0x000E, 0x000F, 0x0100, 0x0101, 0x0102, 0x0200, 0x0201, 0x0202, 0x0203, 0x0204,
    0x0205, 0x0210, 0x0211, 0x0212, 0x0213, 0x0300, 0x0301, 0x0302, 0x0303, 0x0304, 0x0305, 0x0306,
    0x0400, 0x0401, 0x0500, 0x0501, 0x0502, 0x0503, 0x0504, 0x0505, 0x0506, 0x0507, 0x0508, 0x0509,
    0x050A, 0x050B, 0x0600, 0x0601, 0x0602, 0x0603, 0x0604, 0x0700, 0x0701, 0x0702, 0x0703, 0x0800,
    0x0801, 0x0900, 0x0901, 0x0902, 0x0A00, 0x0B00, 0x0B01, 0x0B02, 0x0B03, 0x0C00, 0x0C01, 0x0D00,
    0x0D01, 0x0D02, 0x0D03, 0x0E00, 0x0E01,
};
_Static_assert(sizeof(rows) / sizeof(rows[0]) <= DPMI_ROW_WORDS * 32, "row bitmap");
int dpmi_row(unsigned ax)
{
    for (unsigned i = 0; i < sizeof(rows) / sizeof(rows[0]); i++)
        if (rows[i] == ax) return (int)i;
    return -1;
}
static void mark(struct dosvm *v, unsigned ax, bool ok)
{
    int r = dpmi_row(ax);
    if (r < 0) return;
    uint32_t *w = ok ? v->dpmi.stats.rows_ok : v->dpmi.stats.rows_fail;
    w[r / 32] |= 1u << (r % 32);
}

struct dpmi_refusal { const char *check; uint32_t page; int pin_error; };
static void failure_record(struct dosvm *v, unsigned ax, const struct v86_frame *input,
                           const struct v86_frame *output, const struct dpmi_refusal *why)
{
    int row = dpmi_row(ax);
    unsigned bucket = row < 0 ? DPMI_FAIL_BUCKETS - 1 : (unsigned)row;
    struct dpmi_fail_log *log = &v->dpmi_fail;
    uint64_t now = g_ticks;
    /* Every function gets its first record, then at most three repeats,
     * at least one second apart. Unknown functions share one budget. */
    if (log->emitted[bucket] >= 4 ||
        (log->emitted[bucket] && now - log->tick[bucket] < 1000)) return;
    log->emitted[bucket]++;
    log->tick[bucket] = now;
    uint32_t state = dosvm_pool_page_state(v, why->page << 12);
    const char *name = why->page < DOSVM_PAGES ? "low" :
        state == VM_PAGE_ZERO ? "zero" : state == VM_PAGE_RESIDENT ? "resident" :
        state == VM_PAGE_SWAPPED ? "swapped" : "outside";
    klog("[dpmi] fail vm=%u fn=%04x bx=%08x cx=%08x dx=%08x si=%08x di=%08x error=%04x check=%s page=%08x state=%s pinned=%u limit=%u rc=%d",
         v->info.key.id, ax, input->tf.ebx, input->tf.ecx, input->tf.edx,
         input->tf.esi, input->tf.edi, (uint16_t)output->tf.eax, why->check,
         why->page << 12, name,
         v->memory.pool.pinned, v->memory.pool.pages, why->pin_error);
    if (ax == 0x0501) {
        uint32_t largest, total;
        dosvm_pool_query(v, &largest, &total);
        unsigned handles = 0;
        for (unsigned i = 0; i < DPMI_BLOCKS; i++) handles += v->dpmi.block[i].b.used;
        /* Same bounded budget as the refusal above. Preserve the last
         * successful query so the next title replay can compare sizes. */
        klog("[dpmi] memory vm=%u request=%08x queries=%u reported=%08x largest=%08x free=%08x room=%08x handles=%u/%u commit=%u reserve=%u",
             v->info.key.id, ((uint32_t)(uint16_t)input->tf.ebx << 16) | (uint16_t)input->tf.ecx,
             v->perf.memory.queries, v->perf.memory.largest, largest, total,
             dosvm_limit_room(v->memory.dpmi_kb, v->memory.dpmi_bytes), handles, DPMI_BLOCKS,
             v->memory.pool.commit, v->memory.pool.reserve);
    }
}

/* ROM stubs: "INT FEh; HLT; HLT" real-mode entries at F000:1040h-11FFh and
 * HLT-only protected-mode stubs at F1200h-F13FFh (page F1000h is shared
 * with the EMS entry F100:0000 and the INT 33h continuation F000:1020). */
int dpmi_rom_init(struct dosvm *v)
{
    uint8_t *page = P2V(v->frames[0xF1]);
    for (uint32_t off = DPMI_RM_ENTRY; off < DPMI_RM_END; off += 4) {
        if (off > DPMI_RM_SAVE && off < DPMI_RM_CALLBACK) continue;
        page[(off & 0xFFF)] = 0xCD; page[(off & 0xFFF) + 1] = 0xFE;
        page[(off & 0xFFF) + 2] = 0xF4; page[(off & 0xFFF) + 3] = 0xF4;
    }
    memset(page + (DPMI_PM_BASE & 0xFFF), 0xF4, DPMI_PM_LIMIT + 1);
    return 0;
}

bool dpmi_linear_owned(struct dosvm *v, uint32_t linear, uint32_t bytes)
{
    struct dpmi *d = &v->dpmi;
    if (linear < DOSVM_LINEAR_END && bytes <= DOSVM_LINEAR_END - linear) return true;
    const struct vm_block *video=&v->vbe_buffer;
    if (video->used && linear>=video->base && bytes<=video->bytes && linear-video->base<=video->bytes-bytes)
        return true;
    for (unsigned i = 0; i < DPMI_BLOCKS; i++) {
        const struct vm_block *b = &d->block[i].b;
        if (b->used && d->block[i].owner && d->block[i].owner <= d->clients &&
            linear >= b->base && bytes <= b->pages * PAGE_SIZE && linear - b->base <= b->pages * PAGE_SIZE - bytes)
            return true;
    }
    for (unsigned i = 0; i < VM_MEM_HANDLES; i++) {
        const struct vm_block *b = &v->memory.xms[i];
        if (b->used && linear >= b->base && bytes <= b->pages * PAGE_SIZE &&
            linear - b->base <= b->pages * PAGE_SIZE - bytes)
            return true;
    }
    return false;
}

void dpmi_reload_debug(struct dosvm *v)
{
    struct dpmi *d = &v->dpmi;
    uint32_t flags = irq_save();
    uint32_t address[4] = {0}, dr7 = 0;
    static const uint8_t len[5] = {0, 0, 1, 0, 3}, rw[3] = {0, 1, 3};
    for (unsigned i = 0; i < DPMI_WATCH; i++) {
        if (!d->watch[i].used) continue;
        address[i] = d->watch[i].addr;
        dr7 |= (1u << (i * 2)) | ((uint32_t)rw[d->watch[i].type] << (16 + i * 4)) |
               ((uint32_t)len[d->watch[i].size] << (18 + i * 4));
    }
    /* Unallocated slots carry no client state. Keeping the temporary
     * address there also lets the existing task-switch hook reload it;
     * .used and .hit remain exclusively the client's 0Bxx service state. */
    for (unsigned i = 0; i < DPMI_WATCH; i++)
        if (!d->watch[i].used) d->watch[i].addr = 0;
    d->return_slot = DPMI_WATCH;
    if (!v->return_tracker_tf && d->return_steps && !d->return_step && v->frame_pm &&
        d->depth == d->return_depth && d->clients == d->return_client) {
        for (unsigned i = DPMI_WATCH; i-- > 0;) if (!d->watch[i].used) {
            d->return_slot = (uint8_t)i;
            d->watch[i].addr = address[i] = d->return_linear;
            dr7 |= 1u << (i * 2);       /* local, execute, length 1 */
            break;
        }
    }
    if (dr7) dr7 |= 1u << 8;            /* LE: exact data breakpoints */
    d->dr7 = dr7;
    /* fx-kfix-r7 (review P2-1): Protected's return breakpoint (V86, only
     * while the DOS pages are open) in a slot no client watchpoint or return
     * checkpoint holds. It stays out of d->dr7, which gates the DPMI fast
     * paths and the client's DR6 view (dpmi_debug_status). */
    v->wp.bp_slot = DPMI_WATCH; v->wp.bp_dr7 = 0;
    if (v->wp.bp_linear)
        for (unsigned i = 0; i < DPMI_WATCH; i++) if (!d->watch[i].used && i != d->return_slot) {
            v->wp.bp_slot = (uint8_t)i; v->wp.bp_dr7 = 1u << (i * 2);   /* local, execute, length 1 */
            d->watch[i].addr = address[i] = v->wp.bp_linear;
            break;
        }
    if (g_current == v->task) arch_debug_load(address, dr7 | v->wp.bp_dr7);
    irq_restore(flags);
}

void dpmi_return_cancel(struct dosvm *v)
{
    if (!v->dpmi.return_steps && !v->dpmi.return_step && v->dpmi.return_slot >= DPMI_WATCH) return;
    v->dpmi.return_steps = 0;
    v->dpmi.return_step = v->dpmi.return_replan = false;
    dpmi_reload_debug(v);
}

/* f3-46 (DPMI 0.9 section 15): a lock count above zero keeps a pool page
 * pinned resident; low pages are always resident. Clearing returns the pin. */
static void lock_clear(struct dosvm *v, uint32_t page)
{
    if (page >= DPMI_LOCK_PAGES || !v->dpmi.lock[page]) return;
    if (page >= DOSVM_PAGES) dosvm_pool_unpin(v, page << 12, 1);
    v->dpmi.lock[page] = 0;
}
/* Free every host resource without guest help; stats survive. */
static void reset(struct dosvm *v)
{
    struct dpmi *d = &v->dpmi;
    struct dpmi_stats stats = d->stats;
    for (uint32_t p = DOSVM_PAGES; p < DPMI_LOCK_PAGES; p++) lock_clear(v, p);
    for (unsigned i = 0; i < DPMI_BLOCKS; i++)
        if (d->block[i].b.used) dosvm_pool_free(v, &d->block[i].b);
    v->memory.dpmi_bytes = 0;   /* fx-pif: nothing is held against the DPMI limit */
    if (d->hstack.used) {
        dosvm_pool_unpin(v, d->hstack.base, d->hstack.pages);
        dosvm_pool_free(v, &d->hstack);
    }
    memset(d, 0, sizeof(*d));
    d->stats = stats;
    if (g_current == v->task) arch_ldt_load(0, 0);
    /* fx-kfix-r7 review P2-1: the client's watchpoints are gone, Protected's
     * return breakpoint (v->wp) is not; reload instead of clearing DR7. */
    dpmi_reload_debug(v);
}
void dpmi_close(struct dosvm *v)
{
    if (v->dpmi.active) reset(v);
}

static int activate(struct dosvm *v, bool bits32)
{
    struct dpmi *d = &v->dpmi;
    struct dpmi_stats stats = d->stats;
    memset(d, 0, sizeof(*d));
    d->stats = stats;
    d->bits32 = bits32;
    if (!dosvm_pool_alloc(v, &d->hstack, DPMI_HSTACK_BYTES)) { d->stats.entry_failures++; return -ENOMEM; }
    /* f3-46: the locked host stack takes interrupt/exception frames from
     * the monitor; it stays resident for the host's lifetime. */
    if (dosvm_pool_pin(v, d->hstack.base, d->hstack.pages)) {
        dosvm_pool_free(v, &d->hstack); d->stats.entry_failures++; return -ENOMEM;
    }
    d->active = true;
    d->kind[DPMI_IDX_CODE] = d->kind[DPMI_IDX_STACK] = DPMI_HOST;
    dpmi_desc_set(d->ldt[DPMI_IDX_CODE], DPMI_PM_BASE, DPMI_PM_LIMIT, 0xFA, 0);
    dpmi_desc_set(d->ldt[DPMI_IDX_STACK], d->hstack.base, DPMI_HSTACK_BYTES - 1, 0xF2, bits32 ? 0x40 : 0);
    for (unsigned i = 0; i < 256; i++) d->vec[i] = (struct dpmi_vec){DPMI_PM_INT + i, DPMI_HOST_CS};
    for (unsigned i = 0; i < 32; i++) d->exc[i] = (struct dpmi_vec){DPMI_PM_EXC + i, DPMI_HOST_CS};
    d->lock_top = DPMI_HSTACK_BYTES;
    d->rstack_top = DPMI_RSTACK_BYTES;
    d->tlb_top = DPMI_TLB_BYTES;
    d->rm_a20 = v->a20;
    if (g_current == v->task) arch_ldt_load(d->ldt, DPMI_LDT_ENTRIES);
    dpmi_reload_debug(v);
    return 0;
}

static int entry_fail(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    uint16_t ip, cs;
    struct v86_frame n = *f;
    if (!dpmi_rm_pop(v, &n, &ip) || !dpmi_rm_pop(v, &n, &cs)) return -EFAULT;
    n.tf.eip = ip; n.tf.cs = cs;
    dpmi_carry(&n, true);
    *f = n;
    d->stats.entry_failures++;
    if (d->active && !d->clients && !d->depth) reset(v);
    return 0;
}

/* Far call to F000:DPMI_RM_ENTRY (0.9 section 5.2). The PSP comes from a
 * real-mode INT 21h/62h issued by the host, then the switch completes. */
int dpmi_entry(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    bool bits32 = f->tf.eax & 1;
    if (!v->dpmi_enabled || d->clients >= DPMI_CLIENTS || (d->clients && d->bits32 != bits32))
        return entry_fail(v, f);
    if (!d->active && activate(v, bits32)) return entry_fail(v, f);
    struct v86_frame regs;
    memset(&regs, 0, sizeof(regs));
    regs.tf.eax = 0x6200;
    if (dpmi_hostcall(v, f, DPMI_OP_ENTRY, &regs)) return entry_fail(v, f);
    return 0;
}

static uint32_t env_limit(struct dosvm *v, uint16_t env)
{
    uint8_t mcb[5];
    if (!env || dosvm_read(v, ((uint32_t)env - 1) << 4, mcb, sizeof(mcb))) return 0xFFFF;
    uint16_t paras = vm_u16(mcb + 3);
    if ((mcb[0] != 'M' && mcb[0] != 'Z') || !paras || paras > 0x1000) return 0xFFFF;
    return (uint32_t)paras * 16 - 1;
}

int dpmi_entry_complete(struct dosvm *v, struct v86_frame *f, uint16_t psp)
{
    struct dpmi *d = &v->dpmi;
    struct v86_frame n = *f;
    uint16_t ip, rcs, env = 0;
    if (!dpmi_rm_pop(v, &n, &ip) || !dpmi_rm_pop(v, &n, &rcs)) return -EFAULT;
    unsigned c = d->clients;
    uint8_t id = (uint8_t)(c + 1);
    uint16_t rds = (uint16_t)f->ds, rss = (uint16_t)n.tf.user_ss;
    int ics = dpmi_alloc_ldt(v, 1, DPMI_CLIENT, id);
    if (ics >= 0) dpmi_desc_set(d->ldt[ics], (uint32_t)rcs << 4, 0xFFFF, 0xFA, 0);
    int ids = dpmi_seg_data(v, DPMI_CLIENT, id, (uint32_t)rds << 4, 0xFFFF, d->bits32);
    int iss = rss == rds ? ids : dpmi_seg_data(v, DPMI_CLIENT, id, (uint32_t)rss << 4, 0xFFFF, d->bits32);
    int ipsp = dpmi_seg_data(v, DPMI_FIXED, id, (uint32_t)psp << 4, 0xFF, false);
    int ienv = 0;
    if (dosvm_read(v, ((uint32_t)psp << 4) + 0x2C, &env, 2)) env = 0;
    if (env) ienv = dpmi_seg_data(v, DPMI_FIXED, id, (uint32_t)env << 4, env_limit(v, env), false);
    uint16_t env_sel = ienv > 0 ? DPMI_SEL(ienv) : 0;
    if (ics < 0 || ids < 0 || iss < 0 || ipsp < 0 || ienv < 0 ||
        (env && dosvm_write(v, ((uint32_t)psp << 4) + 0x2C, &env_sel, 2))) {
        for (unsigned i = 0; i < DPMI_LDT_ENTRIES; i++) if (d->owner[i] == id) dpmi_free_ldt(v, i);
        return entry_fail(v, f);
    }
    struct dpmi_client *cl = &d->client[c];
    memset(cl, 0, sizeof(*cl));
    cl->used = true;
    cl->psp = psp; cl->env = env;
    cl->psp_sel = DPMI_SEL(ipsp); cl->env_sel = env_sel;
    cl->rm_ss = rss; cl->rm_sp = (uint16_t)n.tf.user_esp;
    cl->rm_cs = rcs; cl->rm_ip = ip;
    cl->depth_base = d->depth;
    memcpy(cl->saved_vec, d->vec, sizeof(d->vec));
    memcpy(cl->saved_exc, d->exc, sizeof(d->exc));
    if (c) {
        d->client[c - 1].suspended_if_armed = d->if_armed;
        memcpy(d->client[c - 1].suspended_armed, d->armed, sizeof(d->armed));
    }
    d->clients++;
    dpmi_cli_sites_reset(v); /* fx-16: proofs belong to one client's code */
    struct v86_frame p;
    memset(&p, 0, sizeof(p));
    p.tf.eax = n.tf.eax; p.tf.ebx = n.tf.ebx; p.tf.ecx = n.tf.ecx; p.tf.edx = n.tf.edx;
    p.tf.esi = n.tf.esi; p.tf.edi = n.tf.edi; p.tf.ebp = n.tf.ebp;
    p.tf.cs = DPMI_SEL(ics);
    p.tf.eip = ip;
    p.tf.user_ss = DPMI_SEL(iss);
    p.tf.user_esp = (uint16_t)n.tf.user_esp;   /* 32-bit client: high word zero */
    p.tf.ds = DPMI_SEL(ids);
    p.tf.es = DPMI_SEL(ipsp);
    p.tf.eflags = (n.tf.eflags & 0x0CD5u & ~(V86_TF | V86_CF)) | V86_IF | 2u;
    dpmi_set_pm(v, true);
    *f = p;
    d->if_armed = false;
    d->decode_valid = true;
    d->decode_cs = (uint16_t)p.tf.cs;
    d->decode_eip = p.tf.eip;
    d->decode_stack_valid = d->decode_ds_valid = false; /* entry is a new stack context */
    d->stats.entries++;
    return 0;
}

/* fx-dosvm-beta1: INT 21h/31h (terminate and stay resident) from the
 * current client. The host advertises the MS-DOS extensions (168Ah), whose
 * section 8.2.2 keeps "all protected mode memory allocated through Int 31h
 * or protected mode calls to DOS function 48h": the client's memory,
 * descriptors, callbacks and vectors stay, so its resident real-mode code
 * can re-enter it through the raw switch (Borland RTM.000 goes resident,
 * then JAZZ.EXE's loader calls F000:104Ch and F000:1048h). Only the
 * abandoned protected-mode call stack is unwound. No guest code runs. */
void dpmi_resident(struct dosvm *v)
{
    struct dpmi *d = &v->dpmi;
    if (!d->clients) return;
    d->decode_valid = false;
    dpmi_cli_sites_reset(v);
    uint8_t id = (uint8_t)d->clients;
    if (d->return_steps && d->return_client == id) dpmi_return_cancel(v);
    struct dpmi_client *cl = &d->client[d->clients - 1];
    dpmi_unwind(v, cl->depth_base);
    cl->resident = true;
    klog("[dpmi] resident vm=%u client=%u psp=%04x selectors_kept=1 memory_kept=1", v->info.key.id, id, cl->psp);
}
/* One cleanup path for 4Ch/00h/INT 20h/27h from either mode and for
 * fault termination: records, memory, callbacks, watchpoints, selectors,
 * the environment pointer and the parent's vectors. No guest code runs. */
int dpmi_terminate(struct dosvm *v, bool from_pm)
{
    struct dpmi *d = &v->dpmi;
    (void)from_pm;
    if (!d->clients) return 0;
    d->decode_valid = false;
    dpmi_cli_sites_reset(v);
    unsigned c = d->clients - 1;
    v->vbe_mapped[c]=false;
    memset(v->vbe_map_address[c],0,sizeof(v->vbe_map_address[c]));
    memset(v->vbe_map_refs[c],0,sizeof(v->vbe_map_refs[c]));
    uint8_t id = (uint8_t)(c + 1);
    if (d->return_steps && d->return_client == id) dpmi_return_cancel(v);
    struct dpmi_client *cl = &d->client[c];
    /* fx-dosvm-beta1: a client that ends inside its own hardware interrupt
     * handler (an extender's crash path) leaves that IRQ in service: no
     * EOI is invented (VPICD keeps a VM's unacknowledged virtual IRQ in
     * service too), but the record names it for the next run.
     * fx-descent2 round 3 (lead decision): such an end ran no shutdown code
     * either; it counts as an abnormal end, and the outer EXEC return
     * resets the audio devices (dosvm.c, dosvm_audio_abnormal_reset). The
     * innermost such handler is the one recorded. */
    for (unsigned i = cl->depth_base; i < d->depth; i++) {
        const struct dpmi_record *r = &d->rec[i];
        if (!(r->flags & DPMI_RF_HWINT) || r->isr_irq >= 16) continue;
        uint16_t isr = v->monitor.pic[0].isr | (uint16_t)v->monitor.pic[1].isr << 8;
        klog("[dpmi] exit_in_irq vm=%u client=%u irq=%u depth=%u/%u isr=%04x exceptions=%u",
             v->info.key.id, c + 1, r->isr_irq, i, d->depth, isr, d->stats.exceptions);
        v->audio.abnormal_irq = (uint8_t)(r->isr_irq + 1u);
    }
    dpmi_unwind(v, cl->depth_base);
    dosvm_mouse_callback_free(v, 0xF000, DPMI_RM_CALLBACK + 4 * c * DPMI_CALLBACKS, 4 * DPMI_CALLBACKS);
    if (cl->env_sel) dosvm_write(v, ((uint32_t)cl->psp << 4) + 0x2C, &cl->env, 2);
    for (unsigned i = 0; i < DPMI_BLOCKS; i++)
        if (d->block[i].b.used && d->block[i].owner == id) {
            uint32_t first = d->block[i].b.base >> 12;
            for (uint32_t p = 0; p < d->block[i].b.pages && first + p < DPMI_LOCK_PAGES; p++) lock_clear(v, first + p);
            v->memory.dpmi_bytes -= d->block[i].b.bytes;
            dosvm_pool_free(v, &d->block[i].b);
            memset(&d->block[i], 0, sizeof(d->block[i]));
        }
    for (unsigned i = 0; i < DPMI_DOS_BLOCKS; i++)
        if (d->dos[i].owner == id) memset(&d->dos[i], 0, sizeof(d->dos[i]));
    for (unsigned i = 0; i < DPMI_WATCH; i++)
        if (d->watch[i].owner == id) memset(&d->watch[i], 0, sizeof(d->watch[i]));
    for (unsigned i = 0; i < DPMI_LDT_ENTRIES; i++)
        if (d->owner[i] == id && d->kind[i] != DPMI_ALIAS) dpmi_free_ldt(v, i);
    memcpy(d->vec, cl->saved_vec, sizeof(d->vec));
    memcpy(d->exc, cl->saved_exc, sizeof(d->exc));
    memset(cl, 0, sizeof(*cl));
    d->clients--;
    d->stats.terminations++;
    /* fx-tfleak: the ended client's loose tokens and its own TF state. */
    unsigned loose = 0;
    for (unsigned i = 0; i < d->if_loose; i++) if (d->loose[i].client <= d->clients) d->loose[loose++] = d->loose[i];
    d->if_loose = (uint8_t)loose;
    d->client_tf = false;
    if (!d->clients) { dpmi_unwind(v, 0); reset(v); }
    else {
        d->if_armed = d->client[d->clients - 1].suspended_if_armed;
        memcpy(d->armed, d->client[d->clients - 1].suspended_armed, sizeof(d->armed));
        dpmi_reload_debug(v);
    }
    return 0;
}

/* fx-jazznp: one record per client termination (INT 20h/27h, INT 21h
 * 00h/4Ch, from either mode): the exit code the program's runtime chose
 * (Borland Pascal's is its run-time error number, 216 = D8h after a GP
 * fault) and the last exception of the VM, written or suppressed. Jazz
 * Jackrabbit's start-up exits (a99e03ba, 78cd2fa9) left neither. */
void dpmi_exit_record(struct dosvm *v, uint8_t vector, uint16_t ax, bool from_pm)
{
    struct dpmi *d = &v->dpmi;
    const struct dpmi_exc_note *e = &d->exc_last;
    bool any = d->stats.exceptions != 0;
    klog("[dpmi] exit vm=%u client=%u mode=%s int=%02x ax=%04x code=%02x exceptions=%u suppressed=%u last=%02x error=%08x cs=%04x eip=%08x ss=%04x esp=%08x depth=%u age_ms=%llu",
         v->info.key.id, d->clients, from_pm ? "pm" : "v86", vector, ax,
         vector == 0x21 && (ax >> 8) == 0x4C ? (uint8_t)ax : 0, (unsigned)d->stats.exceptions, d->exc_suppressed,
         any ? e->vector : 0xFFu, e->error, e->cs, e->eip, e->ss, e->esp, e->depth,
         any ? (unsigned long long)(g_ticks - e->tick) : 0ull);
}

/* Terminating DOS call issued by the client in protected mode (directly,
 * through the default handler, or through 0300h): clean up, then run the
 * call in V86 on the host real-mode stack. DOS does not return here. */
int dpmi_terminate_int(struct dosvm *v, struct v86_frame *f, uint8_t vector, const struct v86_frame *regs)
{
    struct dpmi *d = &v->dpmi;
    struct v86_frame n;
    memset(&n, 0, sizeof(n));
    if (regs) n = *regs;
    else {
        n.tf.eax = f->tf.eax; n.tf.ebx = f->tf.ebx; n.tf.ecx = f->tf.ecx; n.tf.edx = f->tf.edx;
        n.tf.esi = f->tf.esi; n.tf.edi = f->tf.edi; n.tf.ebp = f->tf.ebp;
    }
    uint16_t image = (uint16_t)((f->tf.eflags & 0x0CD5u) | (v86_vif(&v->monitor) ? V86_IF : 0) | 2u);
    /* The DOS call carries the program's own return CS:IP (its entry far
     * return): CIUKIDOS selects the COM or MZ termination trampoline from
     * the INT 21h caller's CS (int21 exit path, current_com_load_seg). */
    uint16_t rcs = d->clients ? d->client[d->clients - 1].rm_cs : 0xF000;
    uint16_t rip = d->clients ? d->client[d->clients - 1].rm_ip : DPMI_RM_RETURN;
    dpmi_set_pm(v, false);
    if (vector == 0x21 && (uint8_t)(n.tf.eax >> 8) == 0x31) dpmi_resident(v);
    else { dpmi_exit_record(v, vector, (uint16_t)n.tf.eax, true); dpmi_terminate(v, true); }
    uint16_t ss = DPMI_RSTACK_SEG, sp = DPMI_RSTACK_BYTES;
    if (d->active && dpmi_rm_stack(v, &ss, &sp)) { ss = DPMI_RSTACK_SEG; sp = DPMI_RSTACK_LEVEL; }
    n.tf.user_ss = ss;
    n.tf.user_esp = sp;
    if (dpmi_real_int(v, &n, vector, image)) return -EFAULT;
    /* fx-claude-vme: the kernel's IRET to the parent's EXEC frame must trap.
     * The record holds the caller level of the frame just pushed. */
    struct v86_frame caller = n; caller.tf.user_esp = (uint16_t)(n.tf.user_esp + 6);
    dosvm_observe_arm(v, &caller, false); dosvm_observe_termination(v);
    /* Replace the host return address dpmi_real_int pushed (IP, CS). */
    uint32_t frame = ((uint32_t)ss << 4) + (uint16_t)n.tf.user_esp;
    if (dosvm_write(v, frame, &rip, 2) || dosvm_write(v, frame + 2, &rcs, 2)) return -EFAULT;
    *f = n;
    return 0;
}

/* ---- DOS memory 0100h-0102h through the personality (real-mode INT 21h
 * 48h/49h/4Ah issued by the host, owned by the client's PSP). ---- */
static void dos_desc(struct dosvm *v, unsigned first, unsigned count, uint16_t seg, uint16_t paras)
{
    uint32_t total = (uint32_t)paras * 16;
    for (unsigned i = 0; i < count; i++) {
        uint32_t start = i * 0x10000u, remain = total > start ? total - start : 0;
        uint32_t limit = i == 0 ? (total ? total - 1 : 0) : (remain > 0x10000u ? 0xFFFFu : (remain ? remain - 1 : 0));
        dpmi_desc_set(v->dpmi.ldt[first + i], ((uint32_t)seg << 4) + start, limit, 0xF2, 0);
    }
}
static unsigned dos_count(uint16_t paras) { return paras ? (paras + 0xFFFu) >> 12 : 1; }
static int dos_find(struct dosvm *v, uint16_t sel)
{
    for (unsigned i = 0; i < DPMI_DOS_BLOCKS; i++)
        if (v->dpmi.dos[i].owner == dpmi_id(v) && v->dpmi.dos[i].sel == sel && v->dpmi.dos[i].count) return (int)i;
    return -1;
}
static int dos_memory(struct dosvm *v, struct v86_frame *f, unsigned ax)
{
    struct dpmi *d = &v->dpmi;
    uint16_t bx = (uint16_t)f->tf.ebx, dx = (uint16_t)f->tf.edx;
    struct v86_frame regs;
    memset(&regs, 0, sizeof(regs));
    int slot = -1;
    if (ax == 0x0100) {
        for (unsigned i = 0; i < DPMI_DOS_BLOCKS && slot < 0; i++) if (!d->dos[i].count) slot = (int)i;
        unsigned count = dos_count(bx);
        int first = slot < 0 ? -1 : dpmi_alloc_ldt(v, count, DPMI_DOS, dpmi_id(v));
        regs.tf.eax = 0x4800; regs.tf.ebx = bx;
        if (first < 0 || dpmi_hostcall(v, f, DPMI_OP_DOS_ALLOC, &regs)) {
            if (first >= 0) for (unsigned i = 0; i < count; i++) dpmi_free_ldt(v, (unsigned)first + i);
            dpmi_low(&f->tf.eax, 8); dpmi_low(&f->tf.ebx, 0);
            return 1;
        }
        struct dpmi_record *r = &d->rec[d->depth - 1];
        r->arg[0] = (uint32_t)first; r->arg[1] = count; r->arg[2] = (uint32_t)slot; r->arg[3] = bx;
        return 2;
    }
    if ((slot = dos_find(v, dx)) < 0) { dpmi_low(&f->tf.eax, 9); return 1; }
    struct dpmi_dos *b = &d->dos[slot];
    if (ax == 0x0101) {
        regs.tf.eax = 0x4900; regs.es = b->seg;
        if (dpmi_hostcall(v, f, DPMI_OP_DOS_FREE, &regs)) return 1;
        d->rec[d->depth - 1].arg[2] = (uint32_t)slot;
        return 2;
    }
    unsigned count = dos_count(bx), first = b->sel >> 3;
    if (count > b->count) {
        for (unsigned i = first + b->count; i < first + count; i++)
            if (i > DPMI_IDX_LAST_CLIENT || d->kind[i] != DPMI_FREE) {
                dpmi_low(&f->tf.eax, 8); dpmi_low(&f->tf.ebx, b->paras);
                return 1;
            }
        for (unsigned i = first + b->count; i < first + count; i++) { d->kind[i] = DPMI_DOS; d->owner[i] = dpmi_id(v); }
    }
    regs.tf.eax = 0x4A00; regs.tf.ebx = bx; regs.es = b->seg;
    if (dpmi_hostcall(v, f, DPMI_OP_DOS_RESIZE, &regs)) {
        for (unsigned i = first + b->count; i < first + count; i++) dpmi_free_ldt(v, i);
        return 1;
    }
    struct dpmi_record *r = &d->rec[d->depth - 1];
    r->arg[1] = count; r->arg[2] = (uint32_t)slot; r->arg[3] = bx;
    return 2;
}
int dpmi_dos_complete(struct dosvm *v, struct v86_frame *f, struct dpmi_record *rec, const struct v86_frame *res)
{
    struct dpmi *d = &v->dpmi;
    bool cf = res->tf.eflags & V86_CF;
    unsigned slot = rec->arg[2];
    if (slot >= DPMI_DOS_BLOCKS) return -EFAULT;
    struct dpmi_dos *b = &d->dos[slot];
    if (rec->op == DPMI_OP_DOS_ALLOC) {
        unsigned first = rec->arg[0], count = rec->arg[1];
        if (cf) {
            for (unsigned i = 0; i < count; i++) dpmi_free_ldt(v, first + i);
            dpmi_low(&f->tf.eax, res->tf.eax); dpmi_low(&f->tf.ebx, res->tf.ebx);
        } else {
            uint16_t seg = (uint16_t)res->tf.eax;
            dos_desc(v, first, count, seg, (uint16_t)rec->arg[3]);
            *b = (struct dpmi_dos){seg, (uint16_t)rec->arg[3], DPMI_SEL(first), (uint16_t)count, dpmi_id(v)};
            dpmi_low(&f->tf.eax, seg); dpmi_low(&f->tf.edx, DPMI_SEL(first));
        }
        mark(v, 0x0100, !cf);
    } else if (rec->op == DPMI_OP_DOS_FREE) {
        if (cf) dpmi_low(&f->tf.eax, res->tf.eax);
        else {
            for (unsigned i = 0; i < b->count; i++) dpmi_free_ldt(v, (b->sel >> 3) + i);
            memset(b, 0, sizeof(*b));
        }
        mark(v, 0x0101, !cf);
    } else {
        unsigned count = rec->arg[1], first = b->sel >> 3;
        if (cf) {
            for (unsigned i = first + b->count; i < first + count; i++) dpmi_free_ldt(v, i);
            dpmi_low(&f->tf.eax, res->tf.eax); dpmi_low(&f->tf.ebx, res->tf.ebx);
        } else {
            for (unsigned i = first + count; i < first + b->count; i++) dpmi_free_ldt(v, i);
            dos_desc(v, first, count, b->seg, (uint16_t)rec->arg[3]);
            b->paras = (uint16_t)rec->arg[3]; b->count = (uint16_t)count;
        }
        mark(v, 0x0102, !cf);
    }
    dpmi_carry(f, cf);
    if (cf) {
        const struct dpmi_refusal why = {"dos_memory", 0, 0};
        failure_record(v, (uint16_t)rec->saved.tf.eax, &rec->saved, f, &why);
    }
    return 0;
}

/* ---- 0500h-0503h: the per-VM pool shared with XMS/EMS (f3-03). ---- */
static struct dpmi_block *block_find(struct dosvm *v, uint32_t handle)
{
    for (unsigned i = 0; i < DPMI_BLOCKS; i++)
        if (v->dpmi.block[i].b.used && v->dpmi.block[i].handle == handle && v->dpmi.block[i].owner == dpmi_id(v))
            return &v->dpmi.block[i];
    return 0;
}
static uint32_t new_handle(struct dosvm *v, unsigned slot)
{ return ((++v->dpmi.serial & 0xFFFFFFu) << 8) | (slot + 1); }
static void put32(uint32_t *hi, uint32_t *lo, uint32_t value) { dpmi_low(hi, value >> 16); dpmi_low(lo, value); }
static uint32_t get32(uint32_t hi, uint32_t lo) { return ((uint32_t)(uint16_t)hi << 16) | (uint16_t)lo; }
static int block_slot(const struct dpmi *d)
{
    for (unsigned i = 0; i < DPMI_BLOCKS; i++) if (!d->block[i].b.used) return (int)i;
    return -1;
}

static int memory_service(struct dosvm *v, struct v86_frame *f, unsigned ax, struct dpmi_refusal *why)
{
    struct dpmi *d = &v->dpmi;
    if (ax == 0x0500) {
        uint32_t lin, largest, total, info[12];
        if (!dpmi_client_ptr(v, f, (uint16_t)f->tf.es, f->tf.edi, sizeof(info), true, &lin)) return 1;
        dosvm_pool_query(v, &largest, &total);
        /* fx-pif: the PIF DPMI limit caps what a client may still take. */
        uint32_t room = dosvm_limit_room(v->memory.dpmi_kb, v->memory.dpmi_bytes) & ~(PAGE_SIZE - 1);
        uint32_t span = dosvm_limit_bytes(v->memory.dpmi_kb);
        if (span > v->memory.quota) span = v->memory.quota;
        if (largest > room) largest = room;
        if (total > room) total = room;
        /* fx-dosvm-beta1: Terminal Velocity's DOS/4GW (host replay of
         * GAME.EXE) allocates seven blocks after this query, then asks for
         * the reported size minus their byte total rounded up to one page.
         * The pool gives each block whole pages (332 against 330), so the
         * request missed by 8 KiB (343a6682: 0501h 01621000h refused with
         * 0161F000h free). Windows grows its swap file under that figure;
         * this pool cannot, so it reports DPMI_QUERY_RESERVE less. The
         * reported block itself always allocates; 0501h may use it all. */
        if (largest > 2 * DPMI_QUERY_RESERVE) {
            largest -= DPMI_QUERY_RESERVE;
            total = total > DPMI_QUERY_RESERVE ? total - DPMI_QUERY_RESERVE : 0;
        }
        /* 0501h also needs a handle, even with committed free pool pages.
         * Keep free-space totals separate from the largest allocation. */
        if (block_slot(d) < 0) largest = 0;
        for (unsigned i = 0; i < 12; i++) info[i] = 0xFFFFFFFFu;
        info[0] = largest;
        info[1] = info[2] = largest / PAGE_SIZE;
        info[3] = span / PAGE_SIZE;
        info[5] = total / PAGE_SIZE;
        info[6] = span / PAGE_SIZE;
        info[7] = total / PAGE_SIZE;
        if (dosvm_write(v, lin, info, sizeof(info))) return 1;
        uint32_t flags = irq_save();
        struct dosvm_memory_cost *m = &v->perf.memory;
        if (!m->queries++) { m->first_largest = largest; m->first_total = total; }
        m->largest = largest; m->total = total;
        irq_restore(flags);
        return 0;
    }
    uint32_t size = get32(f->tf.ebx, f->tf.ecx), handle = get32(f->tf.esi, f->tf.edi);
    if (ax == 0x0501) {
        int slot = block_slot(d);
        if (!size) { why->check = "memory_size"; return 1; }
        if (slot < 0) { why->check = "memory_handles"; return 1; }
        if (size > dosvm_limit_room(v->memory.dpmi_kb, v->memory.dpmi_bytes)) {
            why->check = "memory_limit"; return 1;
        }
        if (!dosvm_pool_alloc(v, &d->block[slot].b, size)) {
            why->check = "memory_pool"; return 1;
        }
        v->memory.dpmi_bytes += d->block[slot].b.bytes;
        d->block[slot].owner = dpmi_id(v);
        d->block[slot].handle = new_handle(v, (unsigned)slot);
        /* Reporting only: keep the allocator, handles and returned registers
         * unchanged. Emit at the regular perf cadence, never on this path. */
        uint32_t largest, total;
        dosvm_pool_query(v, &largest, &total);
        uint32_t flags = irq_save();
        v->perf.memory.allocations++; v->perf.memory.requested = size;
        v->perf.memory.after_largest = largest; v->perf.memory.after_total = total;
        irq_restore(flags);
        put32(&f->tf.ebx, &f->tf.ecx, d->block[slot].b.base);
        put32(&f->tf.esi, &f->tf.edi, d->block[slot].handle);
        return 0;
    }
    struct dpmi_block *b = block_find(v, handle);
    if (!b) return 1;
    uint32_t first = b->b.base >> 12, pages = b->b.pages;
    if (ax == 0x0502) {
        for (uint32_t p = 0; p < pages; p++) lock_clear(v, first + p);
        v->memory.dpmi_bytes -= b->b.bytes;
        dosvm_pool_free(v, &b->b);
        memset(b, 0, sizeof(*b));
        return 0;
    }
    if (ax == 0x0503) {
        uint32_t before = b->b.bytes;
        if (!size || (size > before && size - before > dosvm_limit_room(v->memory.dpmi_kb, v->memory.dpmi_bytes)) ||
            !dosvm_pool_resize(v, &b->b, size)) return 1;
        v->memory.dpmi_bytes = v->memory.dpmi_bytes - before + b->b.bytes;
        uint32_t now = b->b.base >> 12;
        if (now != first) {
            /* Locks follow the relocated pages: pin the new page before
             * the old one's pin returns (a failed pin drops that lock). */
            for (uint32_t p = 0; p < pages && p < b->b.pages; p++) {
                uint32_t n = d->lock[first + p];
                if (n && !dosvm_pool_pin(v, (now + p) << 12, 1)) d->lock[now + p] = n;
                lock_clear(v, first + p);
            }
            for (uint32_t p = 0; p < pages; p++) lock_clear(v, first + p);
            b->handle = new_handle(v, (unsigned)(b - d->block));
        } else for (uint32_t p = b->b.pages; p < pages; p++) lock_clear(v, first + p);
        put32(&f->tf.ebx, &f->tf.ecx, b->b.base);
        put32(&f->tf.esi, &f->tf.edi, b->handle);
        return 0;
    }
    return 1;
}

/* ---- 0600h-0604h, 0702h/0703h: validated page ranges. f3-46: the pool
 * is pageable; lock counts pin pool pages resident (0.9 sections 14-15). ---- */
static bool page_valid(struct dosvm *v, uint32_t page)
{
    if (page < DOSVM_PAGES) return true;
    uint32_t k = page - DOSVM_PAGES;
    return k < v->memory.quota / PAGE_SIZE && v->memory.occupied[k];
}
static bool range(uint32_t lin, uint32_t size, uint32_t *first, uint32_t *last)
{
    if (!size || lin + size - 1 < lin) return false;
    *first = lin >> 12;
    *last = (lin + size - 1) >> 12;
    return *last < DPMI_LOCK_PAGES;
}
static struct dpmi_block *block_of(struct dosvm *v, uint32_t lin, uint32_t size)
{
    for (unsigned i = 0; i < DPMI_BLOCKS; i++) {
        struct dpmi_block *b = &v->dpmi.block[i];
        if (b->b.used && b->owner == dpmi_id(v) && lin >= b->b.base &&
            size <= b->b.pages * PAGE_SIZE && lin - b->b.base <= b->b.pages * PAGE_SIZE - size)
            return b;
    }
    return 0;
}
static int paging_service(struct dosvm *v, struct v86_frame *f, unsigned ax, struct dpmi_refusal *why)
{
    struct dpmi *d = &v->dpmi;
    uint32_t lin = get32(f->tf.ebx, f->tf.ecx), size = get32(f->tf.esi, f->tf.edi), first, last;
    why->page = lin >> 12;
    if (ax == 0x0604) { dpmi_low(&f->tf.ebx, 0); dpmi_low(&f->tf.ecx, PAGE_SIZE); return 0; }
    if (!size) return 0;                /* empty region: nothing to validate or change */
    if (ax == 0x0602 || ax == 0x0603) {
        /* Real-mode region: below 1 MiB; only whole pages change state. */
        uint32_t end = lin + size;      /* same modulo end as 0600h/0601h */
        if (lin >= 0x100000u || end > 0x100000u) { why->check = "range"; return 1; }
        uint32_t lo = (lin + PAGE_SIZE - 1) >> 12, hi = end >> 12;
        for (uint32_t p = lo; p < hi; p++) {
            if (ax == 0x0602) d->pageable[p / 8] |= (uint8_t)(1u << (p % 8));
            else d->pageable[p / 8] &= (uint8_t)~(1u << (p % 8));
        }
        return 0;
    }
    if (ax == 0x0600 || ax == 0x0601) {
        /* CWSDPMI r7's forward loop uses a modulo-32-bit end after
         * aligning the start. Descent's -4 length touches one page, while
         * an end behind that page touches none. Never iterate across the
         * address-space boundary. Research: fx-dpmiconf-host.md. */
        uint32_t end = lin + size;
        first = lin >> 12;
        if (first >= DPMI_LOCK_PAGES) { why->check = "range"; return 1; }
        if (end <= (lin & ~(PAGE_SIZE - 1u))) return 0;
        last = (end - 1u) >> 12;
        if (last >= DPMI_LOCK_PAGES) { why->check = "range"; return 1; }
    } else if (!range(lin, size, &first, &last)) { why->check = "range"; return 1; }
    for (uint32_t p = first; p <= last; p++) if (!page_valid(v, p)) {
        why->check = "page_invalid"; why->page = p; return 1;
    }
    switch (ax) {
    case 0x0600:
        for (uint32_t p = first; p <= last; p++) if (d->lock[p] == DPMI_LOCK_MAX) {
            why->check = "lock_saturated"; why->page = p; return 1;
        }
        /* f3-46: a first lock pins (resolving) the pool page; on any
         * failure none of the region is locked (DPMI 0.9, 0600h). */
        for (uint32_t p = first; p <= last; p++) {
            int error = !d->lock[p] && p >= DOSVM_PAGES ? dosvm_pool_pin(v, p << 12, 1) : 0;
            if (error) {
                for (uint32_t q = first; q < p; q++)
                    if (!d->lock[q] && q >= DOSVM_PAGES) dosvm_pool_unpin(v, q << 12, 1);
                why->check = "pin_failed"; why->page = p; why->pin_error = error;
                return 1;
            }
        }
        for (uint32_t p = first; p <= last; p++) d->lock[p]++;
        return 0;
    case 0x0601:
        /* Tolerate cleanup of an already pageable region (CWSDPMI).
         * Counted locks still require matching unlocks; zero never wraps. */
        for (uint32_t p = first; p <= last; p++)
            if (d->lock[p] && !--d->lock[p] && p >= DOSVM_PAGES) dosvm_pool_unpin(v, p << 12, 1);
        return 0;
    case 0x0702: {
        /* Advisory: whole pages become early replacement candidates;
         * contents are preserved (DPMI 0.9, 0702h). */
        uint32_t lo = (lin + PAGE_SIZE - 1) >> 12, hi = (lin + size) >> 12;
        if (hi > lo) dosvm_pool_advise(v, lo << 12, hi - lo);
        return 0;
    }
    case 0x0703: {
        /* Discard whole pages of the client's own memory blocks only;
         * partial edge pages keep their contents (0.9 15.3). */
        if (!block_of(v, lin, size)) { why->check = "not_owned"; return 1; }
        uint32_t lo = (lin + PAGE_SIZE - 1) >> 12, hi = (lin + size) >> 12;
        /* f3-46: locked pages are not discarded (0.9, 0703h); others
         * return to demand-zero, releasing frame and pager slot. */
        for (uint32_t p = lo; p < hi; p++) if (!d->lock[p]) dosvm_pool_zero(v, p << 12, 1);
        return 0;
    }
    default: return 1;
    }
}

static int watch_service(struct dosvm *v, struct v86_frame *f, unsigned ax)
{
    struct dpmi *d = &v->dpmi;
    unsigned h = (uint16_t)f->tf.ebx;
    if (ax == 0x0B00) {
        uint32_t lin = get32(f->tf.ebx, f->tf.ecx);
        uint8_t size = (uint8_t)f->tf.edx, type = (uint8_t)(f->tf.edx >> 8);
        if ((size != 1 && size != 2 && size != 4) || type > 2 || (type == 0 && size != 1) || (lin & (size - 1u)) ||
            !dosvm_range(v, lin, size, false))
            return 1;
        for (unsigned i = 0; i < DPMI_WATCH; i++) if (!d->watch[i].used) {
            d->watch[i] = (struct dpmi_watch){true, false, dpmi_id(v), size, type, lin};
            dpmi_reload_debug(v);
            dpmi_low(&f->tf.ebx, i);
            return 0;
        }
        return 1;
    }
    if (h >= DPMI_WATCH || !d->watch[h].used || d->watch[h].owner != dpmi_id(v)) return 1;
    switch (ax) {
    case 0x0B01: memset(&d->watch[h], 0, sizeof(d->watch[h])); dpmi_reload_debug(v); return 0;
    case 0x0B02: dpmi_low(&f->tf.eax, d->watch[h].hit ? 1 : 0); return 0;
    case 0x0B03: d->watch[h].hit = false; return 0;
    default: return 1;
    }
}

static bool vector_ok(struct dosvm *v, uint16_t sel, uint32_t off, uint32_t base, unsigned count)
{
    if (sel == DPMI_HOST_CS) return off >= base && off < base + count;
    return dpmi_code_selector(v, sel, off);
}
static void put_offset(struct dosvm *v, uint32_t *reg, uint32_t value)
{ if (v->dpmi.bits32) *reg = value; else dpmi_low(reg, value); }

/* fx-dosvm-beta1: what BX named when a descriptor service fails, so a
 * refused 0001h/000Bh says why (DOS/4GW's selector sweep frees 0100h and
 * 0002h selectors too and ignores the refusal). */
static const char *selector_check(const struct dosvm *v, uint16_t sel)
{
    unsigned i = sel >> 3;
    if (!(sel & ~3u)) return "selector:null";
    if (!(sel & 4) || i >= DPMI_LDT_ENTRIES) return "selector:gdt";
    static const char *const kinds[] = {"selector:free", "selector", "selector:fixed", "selector:dos",
                                        "selector:alias", "selector:host"};
    unsigned k = v->dpmi.kind[i];
    if (k == DPMI_CLIENT && v->dpmi.owner[i] != dpmi_id(v)) return "selector:other_client";
    return k < sizeof(kinds) / sizeof(kinds[0]) ? kinds[k] : "selector";
}
/* Returns 0 success, 1 failure (CF), 2 transition started, <0 VM fault. */
static int service(struct dosvm *v, struct v86_frame *f, unsigned ax, struct dpmi_refusal *why)
{
    struct dpmi *d = &v->dpmi;
    uint8_t bl = (uint8_t)f->tf.ebx;
    uint16_t cx = (uint16_t)f->tf.ecx, dx = (uint16_t)f->tf.edx;
    switch (ax >> 8) {
    case 0x00:
        if (ax <= 0x000D && ax != 0x0004 && ax != 0x0005)
            why->check = ax == 0x0000 || ax == 0x0002 || ax == 0x0003 ? "selector" : selector_check(v, (uint16_t)f->tf.ebx);
        return dpmi_ldt_service(v, f, ax);
    case 0x01:
        if (ax <= 0x0102) { why->check = "dos_memory"; return dos_memory(v, f, ax); }
        return 1;
    case 0x02:
        why->check = ax <= 0x0205 ? "vector" : "unsupported";
        switch (ax) {
        case 0x0200: {
            uint16_t ivt[2];
            if (dosvm_read(v, (uint32_t)bl * 4, ivt, 4)) return 1;
            dpmi_low(&f->tf.ecx, ivt[1]); dpmi_low(&f->tf.edx, ivt[0]);
            return 0;
        }
        case 0x0201: {
            uint16_t ivt[2] = {dx, cx};
            int e = dosvm_write(v, (uint32_t)bl * 4, ivt, 4) ? 1 : 0;
            if (!e) dosvm_trace(v, DOSVM_TRACE_VECTOR, f, (ax << 8) | bl, cx, dx);
            return e;
        }
        case 0x0202: case 0x0204: {
            if (ax == 0x0202 && bl > 0x1F) return 1;
            struct dpmi_vec h = ax == 0x0202 ? d->exc[bl] : d->vec[bl];
            dpmi_low(&f->tf.ecx, h.sel); put_offset(v, &f->tf.edx, h.off);
            return 0;
        }
        case 0x0203: case 0x0205: {
            uint32_t off = dpmi_off(v, f->tf.edx);
            if (ax == 0x0203) {
                if (bl > 0x1F || !vector_ok(v, cx, off, DPMI_PM_EXC, 32)) return 1;
                d->exc[bl] = (struct dpmi_vec){off, cx};
            } else {
                if (!vector_ok(v, cx, off, DPMI_PM_INT, 256)) return 1;
                d->vec[bl] = (struct dpmi_vec){off, cx};
                if (bl >= 8 && bl <= 15)
                    dpmi_trace_irq_target(v, f, "pm_irq_vector", bl, d->vec[bl]);
            }
            dosvm_trace(v, DOSVM_TRACE_VECTOR, f, (ax << 8) | bl, cx, off);
            return 0;
        }
        default: return 1;              /* 0210h-0213h are DPMI 1.0 */
        }
    case 0x03:
        why->check = ax <= 0x0306 ? "translation" : "unsupported";
        switch (ax) {
        case 0x0300: case 0x0301: case 0x0302: {
            int e = dpmi_translation(v, f, ax);
            return e == 0 ? 2 : e == 3 ? 0 : e;
        }
        case 0x0303: {
            uint32_t lin, off = dpmi_off(v, f->tf.esi), soff = dpmi_off(v, f->tf.edi);
            if (!d->clients || !dpmi_code_selector(v, (uint16_t)f->tf.ds, off) ||
                !dpmi_ptr(v, (uint16_t)f->tf.es, soff, 0x32, true, &lin)) return 1;
            struct dpmi_client *cl = &d->client[d->clients - 1];
            for (unsigned k = 0; k < DPMI_CALLBACKS; k++) if (!cl->cb[k].used) {
                cl->cb[k] = (struct dpmi_callback){true, (uint16_t)f->tf.ds, (uint16_t)f->tf.es, off, soff};
                dpmi_low(&f->tf.ecx, 0xF000);
                dpmi_low(&f->tf.edx, DPMI_RM_CALLBACK + 4 * ((d->clients - 1) * DPMI_CALLBACKS + k));
                return 0;
            }
            return 1;
        }
        case 0x0304: {
            unsigned base = DPMI_RM_CALLBACK + 4 * (d->clients - 1) * DPMI_CALLBACKS;
            if (!d->clients || cx != 0xF000 || dx < base || dx >= base + 4 * DPMI_CALLBACKS || (dx - base) % 4) return 1;
            struct dpmi_callback *cb = &d->client[d->clients - 1].cb[(dx - base) / 4];
            if (!cb->used) return 1;
            dosvm_mouse_callback_free(v, cx, dx, 4);
            memset(cb, 0, sizeof(*cb));
            return 0;
        }
        case 0x0305:
            dpmi_low(&f->tf.eax, 0);
            dpmi_low(&f->tf.ebx, 0xF000); dpmi_low(&f->tf.ecx, DPMI_RM_SAVE);
            dpmi_low(&f->tf.esi, DPMI_HOST_CS); put_offset(v, &f->tf.edi, DPMI_PM_SAVE);
            return 0;
        case 0x0306:
            dpmi_low(&f->tf.ebx, 0xF000); dpmi_low(&f->tf.ecx, DPMI_RM_RAW);
            dpmi_low(&f->tf.esi, DPMI_HOST_CS); put_offset(v, &f->tf.edi, DPMI_PM_RAW);
            return 0;
        default: return 1;
        }
    case 0x04:
        if (ax != 0x0400) return 1;     /* 0401h is DPMI 1.0 */
        dpmi_low(&f->tf.eax, 0x005A);   /* 0.90: AH=0, AL=90 decimal */
        dpmi_low(&f->tf.ebx, 1);        /* 386 host; V86 reflection; no virtual memory */
        f->tf.ecx = (f->tf.ecx & ~0xFFu) | arch_cpu_family();
        dpmi_low(&f->tf.edx, ((uint16_t)v->monitor.pic[0].base << 8) | v->monitor.pic[1].base);
        return 0;
    case 0x05:
        if (ax <= 0x0503) { why->check = "memory"; return memory_service(v, f, ax, why); }
        if (ax == 0x0506 || ax == 0x0507) {
            /* DPMI 1.0 page attributes require 0504h blocks. Win9x and
             * this host report 0.9; do not touch the buffer or reinterpret
             * a 0501h handle. See docs/validation/fx-dpmi10.md. */
            why->check = "version:0.9";
            dpmi_low(&f->tf.eax, 0x8001);
        }
        return 1;
    case 0x06: return ax <= 0x0604 ? paging_service(v, f, ax, why) : 1;
    case 0x07: return ax == 0x0702 || ax == 0x0703 ? paging_service(v, f, ax, why) : 1;
    case 0x08:
        if (ax == 0x0800 || ax == 0x0801) why->check = "vbe_mapping";
        return dosvm_vbe_map(v,f,ax); /* only the private VBE token */
    case 0x09: {
        if (ax > 0x0902) return 1;
        bool old = v86_vif(&v->monitor);
        if (ax == 0x0900) {
            v86_set_vif(&v->monitor, false);
            d->if_waiting = false;
            d->if_steps = 0;
        }
        else if (ax == 0x0901) dosvm_vif_restore(v, true, DOSVM_IF_API);
        f->tf.eax = (f->tf.eax & ~0xFFu) | (old ? 1u : 0u);
        return 0;
    }
    case 0x0A:
        if (ax != 0x0A00) return 1;
        if (dpmi_vendor_entry(v, f)) return 0;
        /* A supported lookup can legitimately find no matching vendor.
         * Preserve ES:(E)DI and use the documented extension-not-found
         * result, rather than classifying the opcode as unimplemented. */
        why->check = "vendor:not_found";
        dpmi_low(&f->tf.eax, 0x8001);
        return 1;
    case 0x0B:
        if (ax <= 0x0B03) { why->check = "watchpoint"; return watch_service(v, f, ax); }
        return 1;
    default: return 1;                  /* unknown and 1.0-only: CF, no state change */
    }
}

int dpmi_int31(struct dosvm *v, struct v86_frame *f)
{
    unsigned ax = (uint16_t)f->tf.eax;
    const struct v86_frame input = *f;
    struct dpmi_refusal why = {"unsupported", 0, 0};
    int r = service(v, f, ax, &why);
    if (r < 0) return r;
    if (r == 2) {                       /* completion sets CF and marks DOS rows */
        if (ax > 0x0102) mark(v, ax, true);
        return 0;
    }
    dpmi_carry(f, r != 0);
    if (r && !strncmp(why.check, "unsupported", sizeof("unsupported"))) dpmi_low(&f->tf.eax, 0x8001);
    mark(v, ax, r == 0);
    if (r) failure_record(v, ax, &input, f, &why);
    return 0;
}

/* ---- V86 monitor hooks ---- */
static int termcheck(struct dosvm *v, struct v86_frame *f, uint8_t vector)
{
    struct v86_frame regs;
    memset(&regs, 0, sizeof(regs));
    regs.tf.eax = 0x6200;
    if (dpmi_hostcall(v, f, DPMI_OP_TERMCHECK, &regs)) return -ENOSYS;
    v->dpmi.rec[v->dpmi.depth - 1].vector = vector;
    return 0;
}
int dpmi_v86_int(struct dosvm *v, struct v86_frame *f, uint8_t vector)
{
    struct dpmi *d = &v->dpmi;
    uint16_t ax = (uint16_t)f->tf.eax;
    if (vector == 0x2F && ax == 0x1687 && (v->dpmi_enabled || DOSVM_DPMI_PUBLIC)) {
        /* 0.9 section 5.1; version 0.90 as DH=0, DL=90 decimal. */
        dpmi_low(&f->tf.eax, 0);
        dpmi_low(&f->tf.ebx, 1);
        f->tf.ecx = (f->tf.ecx & ~0xFFu) | arch_cpu_family();
        dpmi_low(&f->tf.edx, 0x005A);
        dpmi_low(&f->tf.esi, 0);
        f->es = 0xF000;
        dpmi_low(&f->tf.edi, DPMI_RM_ENTRY);
        return 0;
    }
    if (!d->clients) return -ENOSYS;
    if ((vector == 0x21 && ((ax >> 8) == 0x4C || (ax >> 8) == 0x00 || (ax >> 8) == 0x31)) ||
        vector == 0x20 || vector == 0x27)
        return termcheck(v, f, vector);
    if ((vector == 0x1C || vector == 0x23 || vector == 0x24) &&
        !(d->vec[vector].sel == DPMI_HOST_CS && d->vec[vector].off < 0x100))
        return dpmi_enter_pm_handler(v, f, vector, vector == 0x1C ? 0 : DPMI_RF_RESULTS);
    return -ENOSYS;
}
int dpmi_v86_stub(struct dosvm *v, struct v86_frame *f)
{
    uint32_t at = f->tf.eip - 2;
    if (f->tf.cs != 0xF000 || at < DPMI_RM_ENTRY || at >= DPMI_RM_END || (at & 3)) return -ENOSYS;
    if (at == DPMI_RM_ENTRY) return dpmi_entry(v, f);
    /* fx-dosvm-beta1: 0305h reports a zero state size, so the real-mode
     * save/restore routine is a plain far return (DPMI 0.9, INT 31h 0305h:
     * called with a FAR CALL, AL=0 save / AL=1 restore). It holds no host
     * state and must not depend on one: Borland RTM's loader calls it after
     * its client has terminated (Jazz Jackrabbit, 739f5e99: the VM stopped
     * with #GP at F000:104Ch). */
    if (at == DPMI_RM_SAVE) return dpmi_far_return(v, f);
    if (!v->dpmi.active) return -V86_EPERM;
    if (at == DPMI_RM_RETURN) return dpmi_v86_return(v, f);
    if (at == DPMI_RM_RAW) return dpmi_raw_to_pm(v, f);
    if (at >= DPMI_RM_CALLBACK) return dpmi_callback_enter(v, f, (at - DPMI_RM_CALLBACK) / 4);
    return -V86_EPERM;
}

void dpmi_info_fill(struct dosvm *v, struct dpmi_info *out)
{
    struct dpmi *d = &v->dpmi;
    memset(out, 0, sizeof(*out));
    out->active = d->active;
    out->bits32 = d->bits32;
    out->clients = d->clients;
    out->depth = d->depth;
    out->stats = d->stats;
    out->hstack = d->hstack.used;
    out->pool_used = v->info.pool_used;
    for (unsigned i = 0; i < DPMI_LDT_ENTRIES; i++)
        out->selectors += d->kind[i] != DPMI_FREE && d->kind[i] != DPMI_HOST;
    for (unsigned i = 0; i < DPMI_BLOCKS; i++) out->blocks += d->block[i].b.used;
    for (unsigned i = 0; i < DPMI_DOS_BLOCKS; i++) out->dos_blocks += d->dos[i].count != 0;
    for (unsigned c = 0; c < DPMI_CLIENTS; c++)
        for (unsigned k = 0; k < DPMI_CALLBACKS; k++) out->callbacks += d->client[c].cb[k].used;
    for (unsigned i = 0; i < DPMI_WATCH; i++) out->watchpoints += d->watch[i].used;
}
