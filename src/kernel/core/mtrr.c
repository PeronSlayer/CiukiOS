/* F1-24: conservative framebuffer MTRR allocation, before any LFB alias.
 * Research/combination: docs/design/framebuffer-write-combining.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mtrr.h>

#define MTRR_CAP       0xFEu
#define MTRR_BASE      0x200u
#define MTRR_DEF       0x2FFu
#define PAT_MSR        0x277u
#define MTRR_VALID     (1ull << 11)
#define MTRR_ENABLE    (1ull << 11)
#define MTRR_FIXED     (1ull << 10)
#define MTRR_CAP_FIXED (1ull << 8)
#define MTRR_CAP_WC    (1ull << 10)
#define TYPE_UC        0u
#define TYPE_WC        1u
#define TYPE_WB        6u

struct mtrr_pair { uint64_t base, mask; };
struct mtrr_state {
    unsigned bits, count;
    uint64_t cap, def;
    struct mtrr_pair pair[256]; /* VCNT is eight bits; no large stack frame */
};
/* fx-dosvesa: a VBE aperture is rarely a power of two (the trial adapter
 * reports 237 x 64 KiB = 15532032 bytes), so one window may need several
 * aligned power-of-two pairs (Intel SDM Vol. 3A 12.11.3: each variable
 * range is a power of two, naturally aligned). Eight is the P6/K7 VCNT. */
#define WC_RANGES 8u
struct wc_range { uint64_t base, size; unsigned slot; };
struct wc_plan { unsigned count; uint64_t covered; struct wc_range range[WC_RANGES]; };
static struct mtrr_state state;
static struct wc_plan owned;
static struct mtrr_pair original[WC_RANGES];
static bool attempted, enabled;
static uint32_t framebuffer_phys, framebuffer_bytes;

static bool power_of_two(uint64_t n) { return n && !(n & (n - 1)); }
static uint64_t round_power(uint64_t n)
{
    uint64_t size = PAGE_SIZE;
    while (size < n) size <<= 1;
    return size;
}
static uint64_t address_mask(unsigned bits) { return ((1ull << bits) - 1) & ~0xFFFull; }
static bool overlaps(uint64_t a, uint64_t n, uint64_t b, uint64_t m)
{
    return a < b + m && b < a + n;
}
static bool type_valid(unsigned type)
{
    return type == 0 || type == 1 || type == 4 || type == 5 || type == 6;
}

/* Validate even ranges above 4 GiB: silently dropping upper mask bits would
 * mistake a BIOS RAM range for an unused hole. Discontinuous masks fail closed. */
static bool decode_pair(const struct mtrr_state *s, const struct mtrr_pair *p,
                        uint64_t *base, uint64_t *size)
{
    uint64_t am = address_mask(s->bits), pm = am | 0xFFFull;
    if ((p->base & ~(am | 0xFFull)) || (p->mask & ~(am | MTRR_VALID)) ||
        !type_valid((unsigned)(p->base & 0xFF))) return false;
    *base = p->base & am;
    *size = ((~(p->mask & am)) & pm) + 1;
    return power_of_two(*size) && !(*base & (*size - 1));
}

static bool range_safe(const struct mtrr_state *s, uint64_t base, uint64_t size,
                       uint64_t limit)
{
    if (base < 0x100000 || (base & (size - 1)) || base + size > limit) return false;
    for (unsigned i = 0; i < s->count; i++) {
        if (!(s->pair[i].mask & MTRR_VALID)) continue;
        uint64_t b, n;
        if (!decode_pair(s, &s->pair[i], &b, &n) || overlaps(base, size, b, n)) return false;
    }
    for (unsigned i = 0; i < g_boot.e820_count; i++) {
        const struct ciuki_e820 *e = &g_boot.e820[i];
        /* Only ordinary reserved descriptors may describe the PCI aperture. */
        if (!e->length || e->type == 2u) continue; /* E820 reserved */
        if (e->length > UINT64_MAX - e->base || overlaps(base, size, e->base, e->length)) return false;
    }
    return true;
}

/* fx-tlb: a variable pair matches a granule when (address ^ base) & mask
 * is zero over the address bits (SDM 12.11.2.3). Inside a size-aligned
 * block only the mask bits below `size` vary: none set, every granule
 * shares the block's membership; some set, the block holds both members
 * and non-members unless its upper bits already miss the pair. Exact for
 * discontinuous masks too. Without MTRRs (or with them disabled: all UC)
 * the PTE alone decides. Read-only: no MSR or CR is written. */
bool mtrr_range_uniform(uint32_t base, uint32_t size)
{
    uint32_t a, b, c, d;
    if (size < PAGE_SIZE || (size & (size - 1)) || (base & (size - 1))) return false;
    cpuid(0, &a, &b, &c, &d);
    if (a < 1) return true;
    cpuid(1, &a, &b, &c, &d);
    if (!(d & (1u << 12))) return true;
    if (!(d & (1u << 5))) return false;         /* MTRRs present but unreadable */
    uint64_t cap = rdmsr(MTRR_CAP), def = rdmsr(MTRR_DEF);
    if (!(def & MTRR_ENABLE)) return true;
    if (base < 0x100000u && (cap & MTRR_CAP_FIXED) && (def & MTRR_FIXED)) return false;
    uint64_t inside = (uint64_t)size - 1;
    for (unsigned i = 0; i < (cap & 0xFF); i++) {
        uint64_t mask = rdmsr(MTRR_BASE + 2 * i + 1);
        if (!(mask & MTRR_VALID)) continue;
        mask &= ~0xFFFull;
        if (!(mask & inside)) continue;
        if (((base ^ rdmsr(MTRR_BASE + 2 * i)) & mask & ~inside) != 0) continue;
        return false;
    }
    return true;
}

/* A valid variable pair overlapping [base, base+size) whose type is not UC.
 * Pages outside every pair take the default type (SDM 12.11.2.1). */
static bool cacheable_pair(const struct mtrr_state *s, uint64_t base, uint64_t size)
{
    for (unsigned i = 0; i < s->count; i++) {
        uint64_t b, n;
        if (!(s->pair[i].mask & MTRR_VALID)) continue;
        if (!decode_pair(s, &s->pair[i], &b, &n) || (overlaps(base, size, b, n) && (s->pair[i].base & 0xFF)))
            return true;
    }
    return false;
}

/* Pure range planning against a synthetic/BIOS MSR snapshot. No MSR writes
 * occur unless the entire plan has been accepted.
 *
 * fx-dosvesa: cover [phys, phys + bytes) with naturally aligned power-of-two
 * blocks walking up from the base: at each step the remainder is taken in
 * one padded block when that block is aligned and safe (only the last block
 * may pad, never past the aperture), otherwise the largest aligned block that
 * does not pass the end of the frame. Linux's vesafb does the same search
 * from the top (largest power of two, halving until mtrr_add accepts it;
 * drivers/video/fbdev/vesafb.c), but keeps only one range; arch_phys_wc_add
 * (arch/x86/kernel/cpu/mtrr/mtrr.c) also needs one aligned power of two.
 * When the free pairs run out before the end, the covered prefix is kept
 * only if the default type is UC and no cacheable pair touches the rest:
 * the caller maps the whole window with PAT index 0 (WB), so the uncovered
 * tail stays UC through the MTRR default (SDM Table 12-7: UC MTRR + WB PAT =
 * UC). The prefix holds the visible frame and the DOS VM's window. */
static const char *plan_wc(const struct mtrr_state *s, uint32_t phys, uint32_t bytes,
                           uint64_t aperture_bytes, struct wc_plan *p)
{
    memset(p, 0, sizeof(*p));
    if (s->bits < 32 || s->bits > 52 || s->count > 255) return "physical-width";
    if (!(s->cap & MTRR_CAP_WC)) return "no-wc";
    if (!(s->cap & MTRR_CAP_FIXED) || (s->def & (MTRR_ENABLE | MTRR_FIXED)) !=
        (MTRR_ENABLE | MTRR_FIXED)) return "mtrrs-disabled";
    if (!bytes || phys < 0x100000 || (phys & (PAGE_SIZE - 1)) ||
        (uint64_t)phys + bytes > 0x100000000ull) return "invalid-range";
    uint64_t needed = ((uint64_t)bytes + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    if (aperture_bytes < needed) return "aperture-size";
    uint64_t limit = (uint64_t)phys + aperture_bytes;
    if (limit > 0x100000000ull) limit = 0x100000000ull;
    unsigned free_slots[WC_RANGES], free_count = 0;
    for (unsigned i = 0; i < s->count; i++) {
        if (s->pair[i].mask & MTRR_VALID) {
            uint64_t b, n;
            if (!decode_pair(s, &s->pair[i], &b, &n)) return "invalid-bios-range";
        } else if (free_count < WC_RANGES) free_slots[free_count++] = i;
    }
    if (!free_count) return "no-free-range";
    struct wc_range blocks[64];
    unsigned count = 0;
    uint64_t at = phys, end = (uint64_t)phys + needed;
    while (at < end) {
        uint64_t left = end - at, align = at & (0 - at);
        uint64_t pad = round_power(left);
        if (count == ARRAY_SIZE(blocks)) return "unsafe-range";
        if (!(at & (pad - 1)) && range_safe(s, at, pad, limit)) {
            blocks[count++] = (struct wc_range){ at, pad, 0 };
            break;
        }
        uint64_t size = align;
        while (size > left) size >>= 1;
        if (!range_safe(s, at, size, limit)) return "unsafe-range";
        blocks[count++] = (struct wc_range){ at, size, 0 };
        at += size;
    }
    unsigned used = count < free_count ? count : free_count;
    uint64_t covered = blocks[used - 1].base + blocks[used - 1].size - phys;
    if (covered > needed) covered = needed;
    if (used < count) {
        /* Partial: the uncovered tail must already be UC by the MTRRs. */
        if ((s->def & 0xFF) != 0 || cacheable_pair(s, (uint64_t)phys + covered, needed - covered))
            return "no-free-range";
    }
    p->count = used;
    p->covered = covered;
    for (unsigned i = 0; i < used; i++) {
        p->range[i] = blocks[i];
        p->range[i].slot = free_slots[i];
    }
    return used < count ? "partial" : "ok";
}

/* IF is already off. Intel SDM §12.11.8 UP sequence, including globals:
 * the steps before the MTRR writes (set_begin) and after them (set_end).
 * Preserve CR0, CR4, DEF_TYPE and all BIOS-owned valid pairs. */
struct set_regs { uint32_t cr0, cr4, cr3; };
static struct set_regs set_begin(uint64_t def)
{
    struct set_regs r = {read_cr0(), read_cr4(), read_cr3()};
    write_cr0((r.cr0 | CR0_CD) & ~CR0_NW);
    wbinvd();
    if (r.cr4 & CR4_PGE) write_cr4(r.cr4 & ~CR4_PGE);
    else write_cr3(r.cr3);
    wrmsr(MTRR_DEF, def & ~MTRR_ENABLE);
    return r;
}
static void set_end(uint64_t def, struct set_regs r)
{
    wrmsr(MTRR_DEF, def);
    wbinvd();
    write_cr3(r.cr3); /* PGE is still clear, so this also flushes global entries */
    write_cr0(r.cr0);
    if (r.cr4 & CR4_PGE) write_cr4(r.cr4);
}
static bool program_wc(const struct mtrr_state *s, const struct wc_plan *p)
{
    struct set_regs regs = set_begin(s->def);
    /* All aliases were revoked. Retire only verified OS-owned pairs. */
    for (unsigned i = 0; i < owned.count; i++) {
        uint32_t msr = MTRR_BASE + 2 * owned.range[i].slot;
        wrmsr(msr + 1, 0);
        wrmsr(msr, original[i].base);
        wrmsr(msr + 1, original[i].mask);
    }
    for (unsigned i = 0; i < p->count; i++) {
        const struct wc_range *r = &p->range[i];
        uint32_t msr = MTRR_BASE + 2 * r->slot;
        wrmsr(msr + 1, 0); /* disable the free pair before replacing stale fields */
        wrmsr(msr, r->base | TYPE_WC);
        wrmsr(msr + 1, (address_mask(s->bits) & ~(r->size - 1)) | MTRR_VALID);
    }
    set_end(s->def, regs);
    bool ok = rdmsr(MTRR_DEF) == s->def;
    for (unsigned i = 0; i < owned.count; i++) {
        unsigned slot = owned.range[i].slot;
        bool reused = false;
        for (unsigned j = 0; j < p->count; j++)
            if (p->range[j].slot == slot) reused = true;
        if (!reused && (rdmsr(MTRR_BASE + 2 * slot) != original[i].base ||
                        rdmsr(MTRR_BASE + 2 * slot + 1) != original[i].mask)) ok = false;
    }
    for (unsigned i = 0; i < p->count; i++) {
        const struct wc_range *r = &p->range[i];
        uint32_t msr = MTRR_BASE + 2 * r->slot;
        if (rdmsr(msr) != (r->base | TYPE_WC) || rdmsr(msr + 1) !=
            ((address_mask(s->bits) & ~(r->size - 1)) | MTRR_VALID)) ok = false;
    }
    return ok;
}

/* The video memory behind the frame: bootinfo v2's extent, else VBE's
 * TotalMemory, else the page-rounded frame. */
static uint64_t aperture_extent(uint32_t bytes)
{
    uint64_t aperture = ((uint64_t)bytes + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    if (g_boot.flags & CBI_F_VBE_CTRL_VALID) {
        uint32_t units = g_boot.vbe_ctrl[18] | (uint32_t)g_boot.vbe_ctrl[19] << 8;
        if (units) aperture = (uint64_t)units << 16;
    }
    if (g_boot.version >= 2 && g_boot.display.tag == CBI_DISPLAY_TAG &&
        g_boot.display.size == sizeof(g_boot.display) && g_boot.display.vram_bytes)
        aperture = g_boot.display.vram_bytes;
    return aperture;
}

static bool framebuffer_configure(uint32_t phys, uint32_t bytes, bool runtime)
{
    if (!runtime && ((g_boot.flags & CBI_F_TEXT_MODE) || phys != g_boot.fb_phys || !phys ||
        (uint64_t)g_boot.fb_pitch * g_boot.fb_height != bytes)) return false;
    uint32_t flags = irq_save();
    if (attempted && !runtime) {
        /* fx-animfluid round 4: an extended range (mtrr_framebuffer_extend)
         * still holds the boot frame. */
        bool wc = enabled && phys == framebuffer_phys &&
            (bytes == framebuffer_bytes || (uint64_t)bytes <= owned.covered);
        irq_restore(flags);
        return wc;
    }
    attempted = true;
    enabled = false;
    framebuffer_phys = phys; framebuffer_bytes = bytes;
    const char *why = "no-cpuid";
    const char *hypervisor = "none";
    uint32_t a, b, c, d;
    struct wc_plan plan = {0};
    cpuid(0, &a, &b, &c, &d);
    if (a < 1) goto done;
    cpuid(1, &a, &b, &c, &d);
    bool pat = !!(d & (1u << 16));
    if (c & (1u << 31)) {
        cpuid(0x40000000, &a, &b, &c, &d);
        hypervisor = b == 0x54474354 && c == 0x43544743 && d == 0x47435447 ? "qemu-tcg" : "other";
        cpuid(1, &a, &b, &c, &d);
    }
    why = "no-mtrr";
    if (!(d & (1u << 12))) goto done;
    why = "no-msr";
    if (!(d & (1u << 5))) goto done;
    why = "caches-disabled";
    if (read_cr0() & (CR0_CD | CR0_NW)) goto done;
    state.bits = 36;
    cpuid(0x80000000, &a, &b, &c, &d);
    if (a >= 0x80000008) {
        cpuid(0x80000008, &a, &b, &c, &d);
        state.bits = a & 0xFF;
    }
    why = "physical-width";
    if (state.bits < 32 || state.bits > 52) goto done;
    state.cap = rdmsr(MTRR_CAP);
    state.count = state.cap & 0xFF;
    state.def = rdmsr(MTRR_DEF);
    why = "no-wc";
    if (!(state.cap & MTRR_CAP_WC)) goto done;
    why = "mtrrs-disabled";
    if (!(state.cap & MTRR_CAP_FIXED) || (state.def & (MTRR_ENABLE | MTRR_FIXED)) !=
        (MTRR_ENABLE | MTRR_FIXED)) goto done;
    if (pat) {
        uint64_t value = rdmsr(PAT_MSR);
        why = "pat-layout";
        if ((value & 0xFF) != TYPE_WB || ((value >> 24) & 0xFF) != 0) goto done;
    }
    for (unsigned i = 0; i < state.count; i++) {
        state.pair[i].base = rdmsr(MTRR_BASE + 2 * i);
        state.pair[i].mask = rdmsr(MTRR_BASE + 2 * i + 1);
    }
    /* The BIOS may have touched MTRRs while changing video mode. Never
     * silently reclaim a pair that no longer contains our exact values. */
    for (unsigned i = 0; i < owned.count; i++) {
        const struct wc_range *r = &owned.range[i];
        const struct mtrr_pair *pair = &state.pair[r->slot];
        why = "owned-range-changed";
        if (r->slot >= state.count || pair->base != (r->base | TYPE_WC) ||
            pair->mask != ((address_mask(state.bits) & ~(r->size - 1)) | MTRR_VALID)) goto done;
    }
    for (unsigned i = 0; i < owned.count; i++)
        state.pair[owned.range[i].slot] = original[i];
    why = plan_wc(&state, phys, bytes, aperture_extent(bytes), &plan);
    if (!plan.count) goto done;
    enabled = program_wc(&state, &plan);
    for (unsigned i = 0; i < plan.count; i++)
        original[i] = state.pair[plan.range[i].slot];
    owned = plan;
    if (!enabled) why = "readback-failed";
done:
    irq_restore(flags);
    /* fx-dosvesa: covered= is the write-combined prefix (all of `size`
     * unless result=partial); one record per programmed pair follows. */
    klog("[display] mtrr wc base=%08x size=%u result=%s ranges=%u covered=%llu hypervisor=%s",
         phys, bytes, why, plan.count, enabled ? plan.covered : 0ull, hypervisor);
    if (enabled) for (unsigned i = 0; i < plan.count; i++)
        klog("[display] mtrr wc base=%08x size=%llu result=ok slot=%u",
             (uint32_t)plan.range[i].base, plan.range[i].size, plan.range[i].slot);
    return enabled;
}

bool mtrr_framebuffer_enable(uint32_t phys, uint32_t bytes)
{ return framebuffer_configure(phys, bytes, false); }

bool mtrr_framebuffer_reconfigure(uint32_t phys, uint32_t bytes)
{ return framebuffer_configure(phys, bytes, true); }

/* fx-animfluid round 4: grow the framebuffer's WC range from its base to
 * [phys, phys + bytes) while aliases of the frame stay mapped: the display
 * driver's off-screen rows after the scanout (Linux's savage DRM covers the
 * whole frame buffer with arch_phys_wc_add at runtime, savage_bci.c
 * savage_driver_firstopen; the X driver maps it write-combined). Only a plan
 * that covers every byte of the request, and so every byte the current pairs
 * cover (same base), is programmed: pages already WC stay WC, newly covered
 * pages have no PAT-0 alias yet, and a UC PTE inside stays UC (PAT UC
 * overrides MTRR WC, SDM Table 12-7). Same SDM 12.11.8 sequence, interrupts
 * off; nothing changes when the plan is refused. True when the range is now
 * write-combined (also when it already was). */
bool mtrr_framebuffer_extend(uint32_t phys, uint32_t bytes)
{
    uint32_t flags = irq_save();
    const char *why = "not-enabled";
    struct wc_plan plan = {0};
    bool done_ok = false, programmed = false, full = false;
    if (!enabled || phys != framebuffer_phys || !bytes || (uint64_t)phys + bytes > 0x100000000ull) goto done;
    if ((uint64_t)bytes <= owned.covered) { irq_restore(flags); return true; }
    why = "caches-disabled";
    if (read_cr0() & (CR0_CD | CR0_NW)) goto done;
    state.def = rdmsr(MTRR_DEF);
    for (unsigned i = 0; i < state.count; i++) {
        state.pair[i].base = rdmsr(MTRR_BASE + 2 * i);
        state.pair[i].mask = rdmsr(MTRR_BASE + 2 * i + 1);
    }
    for (unsigned i = 0; i < owned.count; i++) {
        const struct wc_range *r = &owned.range[i];
        const struct mtrr_pair *pair = &state.pair[r->slot];
        why = "owned-range-changed";
        if (r->slot >= state.count || pair->base != (r->base | TYPE_WC) ||
            pair->mask != ((address_mask(state.bits) & ~(r->size - 1)) | MTRR_VALID)) goto done;
    }
    for (unsigned i = 0; i < owned.count; i++)
        state.pair[owned.range[i].slot] = original[i];
    why = plan_wc(&state, phys, bytes, aperture_extent(bytes), &plan);
    full = why[0] == 'o' && why[1] == 'k' && !why[2];   /* plan_wc: "ok", not "partial" */
    if (!full || plan.covered < bytes || plan.covered < owned.covered) {
        if (full) why = "smaller";
        plan.count = 0;
        goto done;
    }
    programmed = true;
    done_ok = program_wc(&state, &plan);
    for (unsigned i = 0; i < plan.count; i++)
        original[i] = state.pair[plan.range[i].slot];
    owned = plan;
    framebuffer_bytes = bytes;
    if (!done_ok) { enabled = false; why = "readback-failed"; }
done:
    irq_restore(flags);
    klog("[display] mtrr wc extend base=%08x size=%u result=%s ranges=%u covered=%llu",
         phys, bytes, why, programmed ? plan.count : 0u, done_ok ? plan.covered : 0ull);
    if (done_ok) for (unsigned i = 0; i < plan.count; i++)
        klog("[display] mtrr wc base=%08x size=%llu result=ok slot=%u",
             (uint32_t)plan.range[i].base, plan.range[i].size, plan.range[i].slot);
    return done_ok;
}

bool mtrr_framebuffer_covers(uint32_t phys, uint32_t bytes)
{
    uint32_t flags = irq_save();
    bool inside = enabled && bytes && phys >= framebuffer_phys &&
        (uint64_t)phys + bytes <= (uint64_t)framebuffer_phys + owned.covered;
    irq_restore(flags);
    return inside;
}

/* fx-gpuplat round 4 (docs/design/gpu-platform-complete.md 13.1): PAT
 * index 1 (PTE PWT=1, PCD=0, PAT=0) becomes write-combining, in the layout
 * Linux v6.1.100 programs for the PAT-erratum parts (arch/x86/mm/pat/
 * memtype.c pat_init 351-375: Intel family 6 models <= 0xd and family 0xf
 * models <= 6 use only the lower four entries, WB WC UC- UC, repeated in the
 * upper four). CiukiOS never sets the PAT bit of an entry, so that layout
 * serves every CPU of the baseline: indices 0, 2 and 3 keep their power-on
 * types (WB, UC-, UC; Intel SDM Vol. 3A 12.12.2, Table 12-12), which every
 * existing kernel encoding (0 or PCD|PWT) uses; index 1 changes from WT to
 * WC, an encoding no mapping used before (no PWT-only entry exists).
 * Programmed once: at boot (core/main.c, fx-gpuplat round 5, as Linux's
 * boot CPU does in mtrr_bp_init), the first request for write-combining
 * then finds it done; in the sequence Linux runs pat_init in (mtrr_bp_pat_init: prepare_set,
 * pat_init, post_set; mtrr/generic.c 729-792) and Intel SDM Vol. 3A 12.12.4
 * requires (the 12.11.8 procedure): interrupts off, CR0.CD set and NW clear,
 * WBINVD, CR4.PGE clear and a CR3 reload (every TLB entry, globals too),
 * MTRRs disabled with the default type UC, WBINVD, the PAT write, a CR3
 * reload, MTRRs, CR0 and CR4 restored. Refused, nothing written, without
 * CPUID.1:EDX.PAT[16] or MSR[5], with caches disabled, or when entries 0-7
 * hold another layout than the power-on one (another owner programmed
 * them). The suspend path saves and restores the MSR (arch/sleep.c). */
#define PAT_POWER_ON 0x0007040600070406ull
#define PAT_CIUKI    0x0007010600070106ull
static int pat_state;   /* 0 not tried, 1 index 1 is WC, -1 refused */
/* fx-patwc: refused, nothing written, also on the CPUs whose PAT erratum
 * may turn WC under an MTRR UC range into UC (mtrr_pat_wc_erratum), as
 * Linux v6.1 clears X86_FEATURE_PAT there (intel.c early_init_intel
 * 309-319) and pat_bp_init then disables PAT ("PAT not supported by the
 * CPU", memtype.c 247-249): every caller takes its no-PAT path (WC from a
 * variable MTRR or UC-; init_cache_modes 297-317 "When WC or WP is used,
 * it is redirected to UC-"), and the record names the reason and CPU. */
bool mtrr_pat_write_combining(void)
{
    uint32_t flags = irq_save();
    if (pat_state) { bool wc = pat_state > 0; irq_restore(flags); return wc; }
    const char *why = "no-cpuid";
    uint32_t a, b, c, d, signature = 0;
    cpuid(0, &a, &b, &c, &d);
    if (a < 1) goto done;
    cpuid(1, &a, &b, &c, &d);
    signature = a;
    why = "no-pat";
    if (!(d & (1u << 16)) || !(d & (1u << 5))) goto done;
    why = "pat-erratum";
    if (mtrr_pat_wc_erratum()) goto done;
    why = "caches-disabled";
    if (read_cr0() & (CR0_CD | CR0_NW)) goto done;
    uint64_t pat = rdmsr(PAT_MSR);
    why = "ok";
    if (pat == PAT_CIUKI) { pat_state = 1; goto done; }
    why = "pat-layout";
    if (pat != PAT_POWER_ON) goto done;
    bool mtrr = !!(d & (1u << 12));
    uint32_t cr0 = read_cr0(), cr4 = read_cr4(), cr3 = read_cr3();
    uint64_t def = mtrr ? rdmsr(MTRR_DEF) : 0;
    write_cr0((cr0 | CR0_CD) & ~CR0_NW);
    wbinvd();
    if (cr4 & CR4_PGE) write_cr4(cr4 & ~CR4_PGE);
    write_cr3(cr3);
    if (mtrr) wrmsr(MTRR_DEF, def & ~0xCFFull);
    wbinvd();
    wrmsr(PAT_MSR, PAT_CIUKI);
    write_cr3(cr3);
    if (mtrr) wrmsr(MTRR_DEF, def);
    write_cr0(cr0);
    if (cr4 & CR4_PGE) write_cr4(cr4);
    why = rdmsr(PAT_MSR) == PAT_CIUKI ? "ok" : "readback-failed";
    if (why[0] == 'o') pat_state = 1;
done:
    if (!pat_state) pat_state = -1;
    bool wc = pat_state > 0;
    irq_restore(flags);
    klog("[mm] pat write-combining result=%s cpu=%08x", why, signature);
    return wc;
}

/* fx-bciwc round 2 (review F2): the CPUs on which Linux does not use PAT
 * write-combining at all. Linux v6.1 arch/x86/kernel/cpu/intel.c
 * early_init_intel 309-319: "There is a known erratum on Pentium III and
 * Core Solo and Core Duo CPUs. " Page with PAT set to WC while associated
 * MTRR is UC may consolidate to UC " Because of this erratum, it is better
 * to stick with setting WC in MTRR rather than using PAT on these CPUs.
 * Enable PAT WC only on P4, Core 2 or later CPUs." and clears
 * X86_FEATURE_PAT when c->x86 == 6 && c->x86_model < 15 (the model with
 * the extended-model bits, Intel SDM Vol. 2A CPUID: DisplayModel for
 * family 6 and 15). That is the Pentium Pro, II, III (the trial machine's
 * Pentium III-M, model 0xB), Pentium M and Core Solo/Duo. A device range
 * in the PCI hole is UC by MTRR (the default type or a BIOS UC pair), the
 * erratum's case, so a PAT WC alias of it may run uncached there. The
 * existing PAT layout (mtrr_pat_write_combining) is unchanged; only the
 * device alias (vmm_alias_device_wc) consults this. Read-only, no MSR. */
static int erratum_state;   /* fx-patwc: 0 not read, 1 erratum part, -1 not (CPUID never changes) */
bool mtrr_pat_wc_erratum(void)
{
    if (erratum_state) return erratum_state > 0;
    uint32_t a, b, c, d, vendor[3];
    bool erratum = false;
    cpuid(0, &a, &vendor[0], &vendor[2], &vendor[1]);
    if (a >= 1 && !memcmp(vendor, "GenuineIntel", 12)) {
        cpuid(1, &a, &b, &c, &d);
        const unsigned family = (a >> 8) & 15u;
        const unsigned model = ((a >> 4) & 15u) | (family == 6u || family == 15u ? ((a >> 16) & 15u) << 4 : 0u);
        erratum = family == 6u && model < 15u;
    }
    erratum_state = erratum ? 1 : -1;
    return erratum;
}

/* fx-voodoo12 round 3 (docs/design/f7-family-3dfx-voodoo.md, "Kernel:
 * detection at QUERY and write combining without PAT"): the variable pairs
 * Glide programs for a Voodoo add-in board, used on CPUs whose PAT cannot
 * give WC. Glide sst1 sst1InitCachingOn (sst1/init/initvg/sst1init.c:
 * 872-904): one WC pair over the board's 16 MiB, an existing exact WC pair
 * reused (pciFindMTRRMatch). Glide cvg sst1InitCaching (cvg/init/
 * sst1init.c:1135-1215): WC over the first 8 MiB (registers, command FIFO,
 * LFB) and UC over the first 4 KiB, which takes precedence where they
 * overlap (Intel SDM Vol. 3A 12.11.4.1), and "we only succeed if we have
 * them both". Linux v6.1 sstfb.c maps the board with plain ioremap
 * (:1371-1378) and programs no MTRR. Refused, nothing written, when the
 * MTRRs or WC are unavailable, a valid pair overlaps the range without
 * matching it exactly (a BIOS UC pair over the PCI hole would win anyway),
 * an E820 descriptor other than reserved overlaps it, or too few pairs are
 * free. A repeated call for the same range answers the first result
 * (fx-patwc: one entry per range, below). Same SDM 12.11.8 sequence as the
 * framebuffer's pairs. */
static struct mtrr_state device_state;
/* fx-patwc: one entry per device range (Savage BCI window, Voodoo board,
 * a linuxdrm module's arch_phys_wc_add), instead of one device a boot: on
 * the PAT-erratum CPUs every write-combining user needs its own pair. The
 * budget is the hardware's: only pairs that are not valid are taken, a
 * range overlapping any valid pair (BIOS, framebuffer, another device) is
 * refused unless one exactly equal pair of the same type is there already
 * and nobody here owns it, as Linux mtrr_add_page refuses an overlap
 * ("overlaps existing", mtrr/mtrr.c 341-379). An entry is one holder (no
 * reference count): a repeated identical request answers its first result,
 * and mtrr_device_release gives its pairs back. */
#define DEVICE_RANGES 8u
struct device_range { uint32_t phys, wc_bytes, uc_bytes; bool tried, ok; unsigned programmed, slot[2]; };
static struct device_range devices[DEVICE_RANGES];
static bool exact_pair(const struct mtrr_state *s, const struct mtrr_pair *p, uint64_t base, uint64_t size,
                       unsigned type)
{
    uint64_t b, n;
    return (p->mask & MTRR_VALID) && decode_pair(s, p, &b, &n) && b == base && n == size && (p->base & 0xFF) == type;
}
/* A pair this module programmed and still holds: the framebuffer's or a
 * device entry's. Such a pair is never "reused" by another request. */
static bool slot_held(unsigned slot)
{
    for (unsigned i = 0; i < owned.count; i++)
        if (owned.range[i].slot == slot) return true;
    for (unsigned i = 0; i < DEVICE_RANGES; i++)
        for (unsigned k = 0; k < 2; k++)
            if (devices[i].ok && (devices[i].programmed & (1u << k)) && devices[i].slot[k] == slot) return true;
    return false;
}
static struct device_range *device_find(uint32_t phys, uint32_t wc_bytes, uint32_t uc_bytes)
{
    for (unsigned i = 0; i < DEVICE_RANGES; i++)
        if (devices[i].tried && devices[i].phys == phys && devices[i].wc_bytes == wc_bytes &&
            devices[i].uc_bytes == uc_bytes) return &devices[i];
    return 0;
}
bool mtrr_device_write_combining(uint32_t phys, uint32_t wc_bytes, uint32_t uc_bytes)
{
    uint32_t flags = irq_save();
    struct mtrr_state *s = &device_state;
    struct { uint64_t base, size; unsigned type, slot; bool have; } r[2] = {
        {phys, wc_bytes, TYPE_WC, 0, false}, {phys, uc_bytes, TYPE_UC, 0, false}};
    unsigned n = uc_bytes ? 2u : 1u, programmed = 0;
    const char *why = "invalid-range";
    bool ok = false;
    uint32_t a, b, c, d;
    struct device_range *dev = device_find(phys, wc_bytes, uc_bytes);
    if (dev) {
        ok = dev->ok;
        irq_restore(flags);
        return ok;
    }
    if (!power_of_two(wc_bytes) || wc_bytes < PAGE_SIZE || (phys & (wc_bytes - 1)) || phys < 0x100000u ||
        (uint64_t)phys + wc_bytes > 0x100000000ull ||
        (uc_bytes && (!power_of_two(uc_bytes) || uc_bytes < PAGE_SIZE || uc_bytes > wc_bytes))) goto done;
    why = "no-entry";
    for (unsigned i = 0; i < DEVICE_RANGES && !dev; i++)
        if (!devices[i].tried) dev = &devices[i];
    if (!dev) goto done;
    *dev = (struct device_range){.phys = phys, .wc_bytes = wc_bytes, .uc_bytes = uc_bytes, .tried = true};
    why = "no-cpuid";
    cpuid(0, &a, &b, &c, &d);
    if (a < 1) goto done;
    cpuid(1, &a, &b, &c, &d);
    why = "no-mtrr";
    if (!(d & (1u << 12))) goto done;
    why = "no-msr";
    if (!(d & (1u << 5))) goto done;
    why = "caches-disabled";
    if (read_cr0() & (CR0_CD | CR0_NW)) goto done;
    s->bits = 36;
    cpuid(0x80000000, &a, &b, &c, &d);
    if (a >= 0x80000008) { cpuid(0x80000008, &a, &b, &c, &d); s->bits = a & 0xFF; }
    why = "physical-width";
    if (s->bits < 32 || s->bits > 52) goto done;
    s->cap = rdmsr(MTRR_CAP);
    s->count = s->cap & 0xFF;
    s->def = rdmsr(MTRR_DEF);
    why = "no-wc";
    if (!(s->cap & MTRR_CAP_WC)) goto done;
    why = "mtrrs-disabled";
    if (!(s->cap & MTRR_CAP_FIXED) || (s->def & (MTRR_ENABLE | MTRR_FIXED)) != (MTRR_ENABLE | MTRR_FIXED)) goto done;
    for (unsigned i = 0; i < s->count; i++) {
        s->pair[i].base = rdmsr(MTRR_BASE + 2 * i);
        s->pair[i].mask = rdmsr(MTRR_BASE + 2 * i + 1);
    }
    for (unsigned i = 0; i < s->count; i++) {
        if (!(s->pair[i].mask & MTRR_VALID)) continue;
        uint64_t pb, pn;
        why = "invalid-bios-range";
        if (!decode_pair(s, &s->pair[i], &pb, &pn)) goto done;
        bool matched = false;
        if (!slot_held(i))
            for (unsigned k = 0; k < n; k++)
                if (!r[k].have && exact_pair(s, &s->pair[i], r[k].base, r[k].size, r[k].type)) { r[k].have = true; matched = true; }
        why = "range-in-use";
        if (!matched && overlaps(phys, wc_bytes, pb, pn)) goto done;
    }
    why = "unsafe-range";
    for (unsigned i = 0; i < g_boot.e820_count; i++) {
        const struct ciuki_e820 *e = &g_boot.e820[i];
        if (!e->length || e->type == 2u) continue; /* E820 reserved */
        if (e->length > UINT64_MAX - e->base || overlaps(phys, wc_bytes, e->base, e->length)) goto done;
    }
    for (unsigned i = 0, k = 0; i < s->count && k < n; i++) {
        if (s->pair[i].mask & MTRR_VALID) continue;
        while (k < n && r[k].have) k++;
        if (k < n) { r[k].slot = i; programmed |= 1u << k; k++; }
    }
    why = "no-free-range";
    for (unsigned k = 0; k < n; k++)
        if (!r[k].have && !(programmed & (1u << k))) goto done;
    why = "ok";
    if (programmed) {
        struct set_regs regs = set_begin(s->def);
        for (unsigned k = 0; k < n; k++) {
            if (!(programmed & (1u << k))) continue;
            uint32_t msr = MTRR_BASE + 2 * r[k].slot;
            wrmsr(msr + 1, 0); /* disable the free pair before replacing stale fields */
            wrmsr(msr, r[k].base | r[k].type);
            wrmsr(msr + 1, (address_mask(s->bits) & ~(r[k].size - 1)) | MTRR_VALID);
        }
        set_end(s->def, regs);
        if (rdmsr(MTRR_DEF) != s->def) why = "readback-failed";
        for (unsigned k = 0; k < n; k++) {
            if (!(programmed & (1u << k))) continue;
            uint32_t msr = MTRR_BASE + 2 * r[k].slot;
            if (rdmsr(msr) != (r[k].base | r[k].type) ||
                rdmsr(msr + 1) != ((address_mask(s->bits) & ~(r[k].size - 1)) | MTRR_VALID)) why = "readback-failed";
        }
    }
    ok = why[0] == 'o';
    dev->ok = ok;
    if (ok) { dev->programmed = programmed; dev->slot[0] = r[0].slot; dev->slot[1] = r[1].slot; }
done:
    irq_restore(flags);
    klog("[mm] mtrr device wc base=%08x size=%u uc=%u result=%s programmed=%u reused=%u",
         phys, wc_bytes, uc_bytes, why, (programmed & 1u) + (programmed >> 1 & 1u),
         (unsigned)r[0].have + (unsigned)(n > 1 && r[1].have));
    return ok;
}

/* fx-bciwc round 2 (review F6), fx-patwc: give a device range back. The
 * holder of [phys, phys + wc_bytes) releases it with its UC part, if any:
 * each pair this module programmed for it is disabled again, in one SDM
 * 12.11.8 sequence, when it still holds exactly the values written (a pair
 * that was already present, BIOS or earlier, is left as it was), as Linux
 * mtrr_del_page clears a pair whose use count drops to zero (mtrr.c
 * 514-519) and Glide's shutdown turns its caching off (sst1InitCaching
 * with enable FALSE). The entry is then free: the next request for the
 * range is decided afresh. The caller has revoked its write-combining
 * aliases; an uncached alias stays UC (Table 12-7). Thread context, UP. */
bool mtrr_device_release(uint32_t phys, uint32_t wc_bytes)
{
    uint32_t flags = irq_save();
    struct device_range *dev = 0;
    for (unsigned i = 0; i < DEVICE_RANGES && !dev; i++)
        if (devices[i].tried && devices[i].ok && devices[i].phys == phys && devices[i].wc_bytes == wc_bytes)
            dev = &devices[i];
    if (!dev) { irq_restore(flags); return false; }
    const char *why = "ok";
    unsigned released = 0, clear = 0;
    const uint32_t size[2] = {dev->wc_bytes, dev->uc_bytes};
    const unsigned type[2] = {TYPE_WC, TYPE_UC};
    for (unsigned k = 0; k < 2; k++) {
        if (!(dev->programmed & (1u << k))) continue;
        const uint32_t msr = MTRR_BASE + 2 * dev->slot[k];
        /* Only the pair as this module wrote it. */
        if (rdmsr(msr) != (phys | type[k]) ||
            rdmsr(msr + 1) != ((address_mask(device_state.bits) & ~(uint64_t)(size[k] - 1)) | MTRR_VALID))
            why = "changed";
        else clear |= 1u << k;
    }
    if (clear) {
        const uint64_t def = rdmsr(MTRR_DEF);
        struct set_regs regs = set_begin(def);
        for (unsigned k = 0; k < 2; k++) {
            if (!(clear & (1u << k))) continue;
            const uint32_t msr = MTRR_BASE + 2 * dev->slot[k];
            wrmsr(msr + 1, 0);
            wrmsr(msr, 0);
            released++;
        }
        set_end(def, regs);
        for (unsigned k = 0; k < 2; k++)
            if ((clear & (1u << k)) && (rdmsr(MTRR_BASE + 2 * dev->slot[k] + 1) & MTRR_VALID)) why = "readback-failed";
        if (rdmsr(MTRR_DEF) != def) why = "readback-failed";
    }
    memset(dev, 0, sizeof(*dev));
    irq_restore(flags);
    klog("[mm] mtrr device wc release base=%08x size=%u result=%s released=%u", phys, wc_bytes, why, released);
    return why[0] == 'o';
}

/* fx-patwc: true when every page of [phys, phys + bytes) is write-combined
 * by a variable MTRR this module programmed or reused: the framebuffer's
 * covered prefix, or a device entry's WC range outside its UC part (the UC
 * pair wins where they overlap, SDM Vol. 3A 12.11.4.1). A PAT-index-0 or
 * UC- (PCD) page there is WC (Table 12-7, 12-6); vmm_ioremap reports it.
 * Read-only: no MSR is read or written. */
bool mtrr_wc_covers(uint32_t phys, uint32_t bytes)
{
    if (!bytes) return false;
    if (mtrr_framebuffer_covers(phys, bytes)) return true;
    uint32_t flags = irq_save();
    bool inside = false;
    const uint64_t end = (uint64_t)phys + bytes;
    for (unsigned i = 0; i < DEVICE_RANGES && !inside; i++) {
        const struct device_range *dev = &devices[i];
        if (!dev->tried || !dev->ok) continue;
        inside = phys >= dev->phys && end <= (uint64_t)dev->phys + dev->wc_bytes &&
            (!dev->uc_bytes || phys >= dev->phys + dev->uc_bytes);
    }
    irq_restore(flags);
    return inside;
}

/* fx-patwc: Linux arch_phys_wc_add/arch_phys_wc_del (v6.1 arch/x86/kernel/
 * cpu/mtrr/mtrr.c 565-598) for the Linux DRM ports (radeon_bo_init's VRAM
 * aperture, radeon's AGP aperture, i915's GMADR): nothing to do (0) where
 * the PAT gives WC ("if (pat_enabled() || !mtrr_enabled()) return 0"),
 * else a WC variable MTRR, the handle MTRR_PHYS_WC_OFFSET + the device
 * entry, as Linux returns its register + MTRR_TO_PHYS_WC_OFFSET. A range
 * that starts at the framebuffer's base grows the framebuffer's own pairs
 * instead (mtrr_framebuffer_extend, as radeon2d and nouveau61 do; Linux's
 * mtrr_add_page lets a new WC range enclose an existing WC one, 352-358),
 * a range the framebuffer pairs already cover needs nothing; both answer
 * 0 and stay with the framebuffer. Any other range that holds the frame's
 * first byte is refused rather than given a device pair the framebuffer's
 * later plan would collide with. A refusal answers a negative errno
 * (Linux: "Failed to add WC MTRR ... performance may suffer"): the mapping
 * stays UC-, which is UC there. Thread context, UP. */
int mtrr_phys_wc_add(uint32_t phys, uint32_t bytes)
{
    if (mtrr_pat_write_combining()) return 0;
    if (!bytes || (uint64_t)phys + bytes > 0x100000000ull) return -EINVAL;
    uint32_t flags = irq_save();
    const bool frame = enabled && phys == framebuffer_phys;
    /* The frame's range belongs to the framebuffer's pairs: a device pair
     * there would make the framebuffer's (re)plan refuse it (range_safe). */
    const bool holds_frame = (attempted && framebuffer_phys && overlaps(phys, bytes, framebuffer_phys, 1)) ||
        (!(g_boot.flags & CBI_F_TEXT_MODE) && g_boot.fb_phys && overlaps(phys, bytes, g_boot.fb_phys, 1));
    irq_restore(flags);
    if (frame) return mtrr_framebuffer_extend(phys, bytes) ? 0 : -ENOSPC;
    if (mtrr_framebuffer_covers(phys, bytes)) return 0;
    if (holds_frame) {
        klog("[mm] mtrr phys wc base=%08x size=%u result=framebuffer-range", phys, bytes);
        return -ENOSPC;
    }
    if (!mtrr_device_write_combining(phys, bytes, 0)) return -ENOSPC;
    const struct device_range *dev = device_find(phys, bytes, 0);
    return dev ? MTRR_PHYS_WC_OFFSET + (int)(dev - devices) : 0;
}
void mtrr_phys_wc_del(int handle)
{
    if (handle < MTRR_PHYS_WC_OFFSET || handle >= MTRR_PHYS_WC_OFFSET + (int)DEVICE_RANGES) return;
    const struct device_range *dev = &devices[handle - MTRR_PHYS_WC_OFFSET];
    if (dev->tried && dev->ok && !dev->uc_bytes) (void)mtrr_device_release(dev->phys, dev->wc_bytes);
}

void framebuffer_write_drain(void) { if (enabled) cpu_write_drain(); }
uint64_t framebuffer_cycles(void) { return read_tsc_serialized(); }
