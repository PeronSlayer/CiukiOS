/* MS-DOS API translation for protected-mode INT 21h (directive fx-dpmi21).
 * The host advertises the "MS-DOS" extensions (INT 2Fh/168Ah, fx-dpmi16),
 * so a client's INT 21h behaves as under Windows 98's DPMI host: pointer
 * arguments reach DOS as copies in the translation buffer (TLB) or, for
 * file buffers below 1 MiB, as their real-mode address; DOS's pointer and
 * segment results come back as selectors; 25h/35h use the protected-mode
 * vectors and 48h-4Ah client memory; the calls the extension document
 * lists as unsupported fail without reaching DOS, never with a selector
 * passed as a segment. Register-only functions keep the default
 * reflection of dpmi_dispatch.c. Microsoft, "MS-DOS API Extensions for
 * DPMI Hosts" 0.04, sections 5-8; function table, sources and decisions:
 * docs/validation/fx-dpmi21.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "dosvm_internal.h"

#define XL_TLB ((uint32_t)DPMI_TLB_SEG << 4)
#define XL_PATH 272u                    /* 260-byte long path, NUL, paragraph rounding */
#define XL_CHUNK 2048u                  /* 09h string bytes per DOS call */
enum { XR_BX, XR_DX, XR_SI, XR_DI, XR_BP }; /* pointer offset registers, restore bits */
#define XB_IN 1u                        /* client bytes copied into the TLB first */
#define XB_OUT 2u                       /* TLB bytes copied back when DOS returns */
#define XB_STR 4u                       /* ASCIIZ: in stops at NUL, out copies through it */
#define XB_CLAMP 8u                     /* a segment may hold fewer bytes than asked */
#define XE_TLB (-ENOSPC)
#define XE_PTR (-EFAULT)

struct xl_plan { struct v86_frame n; struct dpmi_xlat s; uint16_t top; unsigned outs; };

static struct dpmi_client *xl_client(struct dosvm *v) { return &v->dpmi.client[v->dpmi.clients - 1]; }
static uint32_t xl_value(const struct v86_frame *f, unsigned r)
{
    switch (r) {
    case XR_BX: return f->tf.ebx;
    case XR_DX: return f->tf.edx;
    case XR_SI: return f->tf.esi;
    case XR_DI: return f->tf.edi;
    default: return f->tf.ebp;
    }
}
static uint32_t *xl_reg(struct v86_frame *f, unsigned r)
{
    switch (r) {
    case XR_BX: return &f->tf.ebx;
    case XR_DX: return &f->tf.edx;
    case XR_SI: return &f->tf.esi;
    case XR_DI: return &f->tf.edi;
    default: return &f->tf.ebp;
    }
}
/* A pointer result's offset: zero-extended for a 32-bit client (section 5:
 * calls that return pointers modify the extended register). */
static void xl_offset(const struct dosvm *v, uint32_t *r, uint16_t off)
{ if (v->dpmi.bits32) *r = off; else dpmi_low(r, off); }

static bool xl_copy(struct dosvm *v, uint32_t dst, uint32_t src, uint32_t n)
{
    uint8_t b[256];
    while (n) {
        uint32_t k = n < sizeof(b) ? n : sizeof(b);
        if (dosvm_read(v, src, b, k) || dosvm_write(v, dst, b, k)) return false;
        src += k; dst += k; n -= k;
    }
    return true;
}
/* Bytes at sel:off the client may use, at most want; XB_CLAMP accepts a
 * shorter segment, otherwise every byte must be there. XB_OUT: writable. */
static uint32_t xl_range(struct dosvm *v, uint16_t sel, uint32_t off, uint32_t want, unsigned flags, uint32_t *lin)
{
    struct dpmi_seg s;
    if (!want || !dpmi_seg(v, sel, &s) || !s.present) return 0;
    uint32_t n = want;
    if ((flags & XB_CLAMP) && !s.down) {
        if (off > s.limit) return 0;
        if (s.limit - off < n - 1) n = s.limit - off + 1;
    }
    if (!dpmi_ptr(v, sel, off, n, (flags & XB_OUT) != 0, lin)) return 0;
    /* fx-kfix-r7 (review P2-3): DOS's output reaches the client's buffer
     * through the VMM (TLB copy-back, the fast 3Fh read, a direct buffer
     * below 1 MiB): with Protected it may not be the DOS system area. The
     * caller then refuses the call with AX=5, as for a V86 INT 21h. */
    return (flags & XB_OUT) && !dosvm_user_buffer(v, *lin, n) ? 0 : n;
}
/* TLB space below the current top; every record gives its space back. */
static bool xl_take(struct xl_plan *p, uint32_t bytes, uint16_t *at)
{
    bytes = bytes ? (bytes + 15u) & ~15u : 16u;
    if (p->top < DPMI_TLB_DATA || p->top - DPMI_TLB_DATA < bytes) return false;
    p->top = (uint16_t)(p->top - bytes);
    *at = p->top;
    return true;
}
/* ASCIIZ at sel:off into the TLB (at most max-1 bytes, then a NUL). Reads
 * stop at the terminator, the segment limit or the end of mapped memory. */
static bool xl_string(struct dosvm *v, uint16_t sel, uint32_t off, uint16_t at, uint32_t max)
{
    uint8_t b[64];
    uint32_t done = 0, lin;
    bool seen = false;
    while (done < max - 1) {
        uint32_t want = max - 1 - done < sizeof(b) ? max - 1 - done : sizeof(b);
        uint32_t k = xl_range(v, sel, off + done, want, XB_CLAMP, &lin);
        if (!k) break;
        seen = true;
        if (dosvm_read(v, lin, b, k)) return false;
        uint32_t n = 0;
        while (n < k && b[n]) n++;
        if (n && dosvm_write(v, XL_TLB + at + done, b, n)) return false;
        done += n;
        if (n < k) break;
    }
    uint8_t z = 0;
    return seen && !dosvm_write(v, XL_TLB + at + done, &z, 1);
}
static uint32_t xl_strlen(struct dosvm *v, uint16_t at, uint32_t max)
{
    uint8_t b[64];
    for (uint32_t done = 0; done < max; ) {
        uint32_t k = max - done < sizeof(b) ? max - done : sizeof(b);
        if (dosvm_read(v, XL_TLB + at + done, b, k)) return 0;
        for (uint32_t i = 0; i < k; i++) if (!b[i]) return done + i + 1;
        done += k;
    }
    return max;
}

/* A pointer argument at DS or ES:reg of the caller: its bytes go to a TLB
 * buffer and the real-mode frame points DOS there; output buffers are
 * kept for the return. The register gets its protected-mode value back. */
static int xl_arg(struct dosvm *v, const struct v86_frame *f, struct xl_plan *p, bool es, unsigned r,
               uint32_t size, unsigned flags)
{
    uint16_t sel = (uint16_t)(es ? f->tf.es : f->tf.ds), at;
    uint32_t off = dpmi_off(v, xl_value(f, r)), lin = 0, n = 0;
    if (!xl_take(p, size, &at)) return XE_TLB;
    if ((flags & (XB_IN | XB_STR)) == (XB_IN | XB_STR)) {
        if (!xl_string(v, sel, off, at, size)) return XE_PTR;
    } else if (flags & XB_IN) {
        if (!(n = xl_range(v, sel, off, size, flags & XB_CLAMP, &lin)) || !xl_copy(v, XL_TLB + at, lin, n)) return XE_PTR;
    }
    if (flags & XB_OUT) {
        unsigned how = (flags & (XB_CLAMP | XB_STR) ? XB_CLAMP : 0) | XB_OUT;
        if (p->outs >= 2 || !(n = xl_range(v, sel, off, size, how, &lin))) return XE_PTR;
        p->s.out[p->outs++] = (struct dpmi_xbuf){lin, at, (uint16_t)n, (uint8_t)flags};
    }
    if (es) p->n.es = DPMI_TLB_SEG; else p->n.ds = DPMI_TLB_SEG;
    dpmi_low(xl_reg(&p->n, r), at);
    p->s.restore |= (uint8_t)(1u << r);
    return 0;
}
/* 4Eh/4Fh/11h/12h with a protected-mode DTA above 1 MiB: DOS writes the
 * client's mirror (its real-mode DTA since 1Ah), the result goes back. */
static int xl_dta(struct dosvm *v, struct xl_plan *p, uint32_t size)
{
    struct dpmi_client *cl = xl_client(v);
    uint32_t lin, n;
    uint16_t at = (uint16_t)((v->dpmi.clients - 1) * DPMI_TLB_DTA);
    if (!cl->dta_set || !cl->dta_mirror || p->outs >= 2) return 0;
    if (!(n = xl_range(v, cl->dta_sel, cl->dta_off, size, XB_CLAMP | XB_OUT, &lin))) return 0;
    if (!xl_copy(v, XL_TLB + at, lin, n)) return XE_PTR;
    p->s.out[p->outs++] = (struct dpmi_xbuf){lin, at, (uint16_t)n, XB_IN | XB_OUT};
    return 0;
}

static void xl_note(struct dosvm *v, const struct v86_frame *f, const char *why)
{
    struct dpmi *d = &v->dpmi;
    uint64_t now = g_ticks;
    d->xlat_refused++;
    if (d->xlat_records >= 8 && now - d->xlat_record_tick < 1000) return;
    d->xlat_records++;
    d->xlat_record_tick = now;
    klog("[dpmi] dos_refused vm=%u client=%u ax=%04x bx=%04x cx=%04x dx=%04x ds=%04x es=%04x why=%s",
         v->info.key.id, d->clients, (uint16_t)f->tf.eax, (uint16_t)f->tf.ebx, (uint16_t)f->tf.ecx,
         (uint16_t)f->tf.edx, (uint16_t)f->tf.ds, (uint16_t)f->tf.es, why);
}
/* Refused in protected mode: CF set with a DOS error in AX, or AL=FFh for
 * the FCB calls (section 8.1: "They will fail if called"). DOS never runs.
 * Returns 1: the call is answered. */
static int xl_refuse(struct dosvm *v, struct v86_frame *f, uint16_t error, const char *why)
{
    xl_note(v, f, why);
    if (error == 0xFF) f->tf.eax |= 0xFFu; else dpmi_low(&f->tf.eax, error);
    dpmi_carry(f, true);
    return 1;
}
/* No TLB space, transition record or host stack left (AX=8), or a pointer
 * argument outside the client's memory (AX=5). */
static int xl_failed(struct dosvm *v, struct v86_frame *f, int e)
{
    return e == XE_TLB ? xl_refuse(v, f, 0x0008, "space") : xl_refuse(v, f, 0x0005, "pointer");
}

/* Enter DOS's INT 21h (or the BIOS's INT 10h, fx-modex) in V86 with the
 * translated registers, as the default reflection does (host real-mode
 * stack, IRET frame to the return stub). */
static int xl_issue_int(struct dosvm *v, struct v86_frame *f, struct xl_plan *p, uint8_t vector)
{
    struct dpmi *d = &v->dpmi;
    unsigned depth = d->depth;
    struct dpmi_record *r;
    int e = dpmi_push_record(v, f, DPMI_REC_REFLECT, &r);
    if (e) return e;
    r->vector = vector;
    r->flags = DPMI_RF_XLAT;
    r->xlat = p->s;
    d->tlb_top = p->top;
    uint16_t ss, sp;
    if ((e = dpmi_rm_stack(v, &ss, &sp))) { dpmi_unwind(v, depth); return e; }
    p->n.tf.user_ss = ss;
    p->n.tf.user_esp = sp;
    uint16_t image = (uint16_t)((f->tf.eflags & 0x0CD5u) | (v86_vif(&v->monitor) ? V86_IF : 0) | 2u);
    bool vif = v86_vif(&v->monitor);
    if ((e = dpmi_real_int(v, &p->n, vector, image))) { v86_set_vif(&v->monitor, vif); dpmi_unwind(v, depth); return e; }
    dpmi_set_pm(v, false);
    *f = p->n;
    d->stats.soft_reflected++;
    d->xlat_calls++;
    return 0;
}
static int xl_issue(struct dosvm *v, struct v86_frame *f, struct xl_plan *p) { return xl_issue_int(v, f, p, 0x21); }
static void xl_init(struct dosvm *v, const struct v86_frame *f, struct xl_plan *p)
{
    memset(p, 0, sizeof(*p));
    dpmi_gprs(&p->n, f);
    p->top = v->dpmi.tlb_top;
}

/* 3Fh/40h from s->done: straight into a client buffer below 1 MiB, else
 * through the TLB, as many DOS calls as the count needs (section 8.2.4). */
static int xl_rw(struct dosvm *v, struct v86_frame *f, struct xl_plan *p)
{
    struct dpmi_xlat *s = &p->s;
    uint32_t left = s->total - s->done, lin = s->lin + s->done;
    uint16_t at = 0;
    s->direct = left && lin < 0x100000u && left <= 0x100000u - lin;
    if (s->direct) s->chunk = (uint16_t)(left < 0xFFF0u ? left : 0xFFF0u);
    else if (left) {
        uint32_t room = p->top > DPMI_TLB_DATA ? (uint32_t)(p->top - DPMI_TLB_DATA) & ~15u : 0;
        if (!room) return XE_TLB;
        s->chunk = (uint16_t)(left < room ? left : room);
        if (!xl_take(p, s->chunk, &at)) return XE_TLB;
        if ((uint8_t)(f->tf.eax >> 8) == 0x40 && !xl_copy(v, XL_TLB + at, lin, s->chunk)) return XE_PTR;
    } else s->chunk = 0;
    s->tlb = at;
    p->n.ds = s->direct ? lin >> 4 : DPMI_TLB_SEG;
    dpmi_low(&p->n.tf.edx, s->direct ? lin & 15u : at);
    dpmi_low(&p->n.tf.ecx, s->chunk);
    return xl_issue(v, f, p);
}
/* 09h: the '$'-terminated string, at most XL_CHUNK bytes per DOS call and
 * 64 KiB in all; a string cut by the segment limit ends there. */
static int xl_print(struct dosvm *v, struct v86_frame *f, struct xl_plan *p)
{
    struct dpmi_xlat *s = &p->s;
    uint16_t sel = (uint16_t)f->tf.ds, at;
    uint32_t off = dpmi_off(v, f->tf.edx) + s->done, lin, k = 0;
    uint32_t room = p->top > DPMI_TLB_DATA ? (uint32_t)(p->top - DPMI_TLB_DATA) & ~15u : 0;
    if (room > XL_CHUNK) room = XL_CHUNK;
    if (room < 16 || !xl_take(p, room, &at)) return XE_TLB;
    uint8_t b[64];
    bool found = false, end = false;
    while (!found && !end && k < room - 1) {
        uint32_t want = room - 1 - k < sizeof(b) ? room - 1 - k : sizeof(b), i = 0;
        if (want > 0x10000u - s->done - k) want = 0x10000u - s->done - k;
        uint32_t n = want ? xl_range(v, sel, off + k, want, XB_CLAMP, &lin) : 0;
        if (!n) { end = true; break; }
        if (dosvm_read(v, lin, b, n)) return XE_PTR;
        while (i < n && b[i] != '$') i++;
        if (i < n) { i++; found = true; }
        if (dosvm_write(v, XL_TLB + at + k, b, i)) return XE_PTR;
        k += i;
    }
    if (!s->done && !k) return XE_PTR;
    if (!found) {
        uint8_t dollar = '$';
        if (dosvm_write(v, XL_TLB + at + k, &dollar, 1)) return XE_PTR;
    }
    s->chunk = (uint16_t)k;
    s->last = found || end || s->done + k >= 0x10000u;
    p->n.ds = DPMI_TLB_SEG;
    dpmi_low(&p->n.tf.edx, at);
    s->restore |= 1u << XR_DX;
    return xl_issue(v, f, p);
}

/* ---- 48h-4Ah: client memory (section 8.2.7). A block is DPMI memory
 * (0501h) with one data selector for a 32-bit client and 64 KiB tiles for
 * a 16-bit client, the first covering the whole block as 0100h does. ---- */
static void xl_describe(struct dosvm *v, unsigned first, unsigned count, uint32_t base, uint32_t bytes)
{
    struct dpmi *d = &v->dpmi;
    for (unsigned i = 0; i < count; i++) {
        uint32_t left = bytes - i * 0x10000u;
        uint32_t limit = i == 0 ? bytes - 1 : (left > 0x10000u ? 0xFFFFu : left - 1);
        dpmi_desc_set(d->ldt[first + i], base + i * 0x10000u, limit, 0xF2, d->bits32 ? 0x40 : 0);
    }
}
static unsigned xl_count(const struct dosvm *v, uint32_t bytes)
{ return v->dpmi.bits32 ? 1 : (bytes + 0xFFFFu) >> 16; }
static struct dpmi_xmem *xl_find(struct dosvm *v, uint16_t sel)
{
    struct dpmi_client *cl = xl_client(v);
    for (unsigned i = 0; i < DPMI_XMEM; i++)
        if (cl->xmem[i].count && cl->xmem[i].sel == sel) return &cl->xmem[i];
    return 0;
}
static uint32_t xl_paras_in(const struct dosvm *v, const struct v86_frame *f)
{ return v->dpmi.bits32 ? f->tf.ebx : (uint16_t)f->tf.ebx; }
static void xl_paras_out(const struct dosvm *v, struct v86_frame *f, uint32_t paras)
{
    if (v->dpmi.bits32) f->tf.ebx = paras;
    else dpmi_low(&f->tf.ebx, paras > 0xFFFEu ? 0xFFFEu : paras);
}
static uint32_t xl_largest(struct dosvm *v)
{
    uint32_t largest, total;
    dosvm_pool_query(v, &largest, &total);
    uint32_t room = dosvm_limit_room(v->memory.dpmi_kb, v->memory.dpmi_bytes);
    return (largest < room ? largest : room) >> 4;
}
static bool xl_handle(struct dosvm *v, const struct v86_frame *f, unsigned ax, uint32_t size, uint32_t handle,
                        uint32_t *base, uint32_t *out)
{
    struct v86_frame t = *f;
    t.tf.eax = ax;
    dpmi_low(&t.tf.ebx, size >> 16); dpmi_low(&t.tf.ecx, size);
    dpmi_low(&t.tf.esi, handle >> 16); dpmi_low(&t.tf.edi, handle);
    if (dpmi_int31(v, &t) < 0 || (t.tf.eflags & V86_CF)) return false;
    if (base) *base = ((uint32_t)(uint16_t)t.tf.ebx << 16) | (uint16_t)t.tf.ecx;
    if (out) *out = ((uint32_t)(uint16_t)t.tf.esi << 16) | (uint16_t)t.tf.edi;
    return true;
}
static int xl_alloc(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi_client *cl = xl_client(v);
    uint32_t paras = xl_paras_in(v, f);
    unsigned slot = 0;
    while (slot < DPMI_XMEM && cl->xmem[slot].count) slot++;
    bool query = v->dpmi.bits32 ? paras >= 0x10000000u : paras == 0xFFFFu;
    if (!query && slot < DPMI_XMEM) {
        uint32_t bytes = (paras ? paras : 1) * 16u, base, handle;
        unsigned count = xl_count(v, bytes);
        int first = dpmi_alloc_ldt(v, count, DPMI_CLIENT, dpmi_id(v));
        if (first >= 0) {
            if (xl_handle(v, f, 0x0501, bytes, 0, &base, &handle)) {
                xl_describe(v, (unsigned)first, count, base, bytes);
                cl->xmem[slot] = (struct dpmi_xmem){handle, DPMI_SEL(first), (uint16_t)count, (uint16_t)(paras > 0xFFFFu ? 0xFFFFu : paras)};
                dpmi_low(&f->tf.eax, DPMI_SEL(first));
                dpmi_carry(f, false);
                return 0;
            }
            for (unsigned i = 0; i < count; i++) dpmi_free_ldt(v, (unsigned)first + i);
        }
    }
    xl_paras_out(v, f, slot < DPMI_XMEM ? xl_largest(v) : 0);
    dpmi_low(&f->tf.eax, 8);
    dpmi_carry(f, true);
    return 0;
}
/* 49h/4Ah on a selector that is neither a 48h block nor a 0100h block:
 * DOS memory addressed by a conventional selector reaches DOS by segment. */
static int xl_block(struct dosvm *v, struct v86_frame *f, uint8_t ah)
{
    struct dpmi *d = &v->dpmi;
    uint16_t es = (uint16_t)f->tf.es, seg;
    struct dpmi_xmem *m = xl_find(v, es);
    if (m && ah == 0x49) {
        if (!xl_handle(v, f, 0x0502, 0, m->handle, 0, 0)) return xl_refuse(v, f, 9, "memory_free");
        for (unsigned i = 0; i < m->count; i++) dpmi_free_ldt(v, (es >> 3) + i);
        memset(m, 0, sizeof(*m));
        dpmi_zero_segments(v, f, es);
        dpmi_carry(f, false);
        return 0;
    }
    if (m) {
        uint32_t paras = xl_paras_in(v, f), bytes = (paras ? paras : 1) * 16u, base, handle;
        unsigned first = es >> 3, count = xl_count(v, bytes);
        bool ok = true;
        for (unsigned i = first + m->count; i < first + count && ok; i++)
            ok = i <= DPMI_IDX_LAST_CLIENT && d->kind[i] == DPMI_FREE;
        if (ok) for (unsigned i = first + m->count; i < first + count; i++) { d->kind[i] = DPMI_CLIENT; d->owner[i] = dpmi_id(v); }
        if (!ok || !xl_handle(v, f, 0x0503, bytes, m->handle, &base, &handle)) {
            if (ok) for (unsigned i = first + m->count; i < first + count; i++) dpmi_free_ldt(v, i);
            uint32_t most = xl_largest(v);
            xl_paras_out(v, f, most > m->paras ? most : m->paras);
            dpmi_low(&f->tf.eax, 8);
            dpmi_carry(f, true);
            return 0;
        }
        for (unsigned i = first + count; i < first + m->count; i++) dpmi_free_ldt(v, i);
        xl_describe(v, first, count, base, bytes);
        m->handle = handle; m->count = (uint16_t)count; m->paras = (uint16_t)(paras > 0xFFFFu ? 0xFFFFu : paras);
        dpmi_carry(f, false);
        return 0;
    }
    for (unsigned i = 0; i < DPMI_DOS_BLOCKS; i++)
        if (d->dos[i].count && d->dos[i].owner == dpmi_id(v) && d->dos[i].sel == es) {
            /* A 0100h block: 0101h/0102h, completed asynchronously; the
             * caller gets its own AX/DX back unless DOS reports an error. */
            struct v86_frame t = *f;
            dpmi_low(&t.tf.eax, ah == 0x49 ? 0x0101 : 0x0102);
            dpmi_low(&t.tf.edx, es);
            int e = dpmi_int31(v, &t);
            if (e < 0) return e;
            if (!v->frame_pm && d->depth) { d->rec[d->depth - 1].saved.tf.eax = f->tf.eax; d->rec[d->depth - 1].saved.tf.edx = f->tf.edx; }
            else { t.tf.edx = f->tf.edx; if (!(t.tf.eflags & V86_CF)) t.tf.eax = f->tf.eax; }
            *f = t;
            return 0;
        }
    if (!dpmi_selector_segment(v, es, &seg)) return xl_refuse(v, f, 9, "memory_block");
    struct xl_plan p;
    xl_init(v, f, &p);
    p.n.es = seg;
    return xl_issue(v, f, &p);
}

/* 4Bh/00h: program path and parameter block. The 16-bit block is the
 * real-mode one with selectors; the 32-bit block has no environment and
 * 8-byte FWORD pointers (HDPMI's EXECPM, "used by Win9x"). The command tail
 * (128 bytes) and FCBs (37) are copied; a missing one is blank. */
static int xl_exec(struct dosvm *v, struct v86_frame *f, struct xl_plan *p)
{
    struct dpmi *d = &v->dpmi;
    uint8_t b[24], blk[14];
    uint32_t lin, size = d->bits32 ? 24 : 14;
    uint16_t env = 0, sel[3], at[4];
    uint32_t off[3];
    int e;
    if ((e = xl_arg(v, f, p, false, XR_DX, XL_PATH, XB_IN | XB_STR))) return e;
    if (!xl_range(v, (uint16_t)f->tf.es, dpmi_off(v, f->tf.ebx), size, 0, &lin) || dosvm_read(v, lin, b, size)) return XE_PTR;
    for (unsigned i = 0; i < 3; i++) {
        if (d->bits32) { off[i] = vm_u32(b + 8 * i); sel[i] = vm_u16(b + 8 * i + 4); }
        else { off[i] = vm_u16(b + 2 + 4 * i); sel[i] = vm_u16(b + 4 + 4 * i); }
    }
    /* Section 8.2.8: the environment is ignored (0: the parent's copy); a
     * 16-bit block's selector of DOS memory still names its segment. */
    if (d->bits32 || !vm_u16(b) || !dpmi_selector_segment(v, vm_u16(b), &env)) env = 0;
    if (!xl_take(p, sizeof(blk), &at[0]) || !xl_take(p, 128, &at[1]) || !xl_take(p, 37, &at[2]) || !xl_take(p, 37, &at[3]))
        return XE_TLB;
    static const uint8_t tail[2] = {0, '\r'};
    uint8_t fcb[37];
    memset(fcb, 0, sizeof(fcb)); memset(fcb + 1, ' ', 11);
    for (unsigned i = 0; i < 3; i++) {
        uint32_t want = i ? sizeof(fcb) : 128, n = xl_range(v, sel[i], off[i], want, XB_CLAMP, &lin);
        if (n ? !xl_copy(v, XL_TLB + at[i + 1], lin, n) :
            dosvm_write(v, XL_TLB + at[i + 1], i ? (const void *)fcb : tail, i ? sizeof(fcb) : sizeof(tail)))
            return XE_PTR;
    }
    vm_w16(blk, env);
    for (unsigned i = 0; i < 3; i++) { vm_w16(blk + 2 + 4 * i, at[i + 1]); vm_w16(blk + 4 + 4 * i, DPMI_TLB_SEG); }
    if (dosvm_write(v, XL_TLB + at[0], blk, sizeof(blk))) return XE_PTR;
    p->n.es = DPMI_TLB_SEG;
    dpmi_low(&p->n.tf.ebx, at[0]);
    p->s.restore |= 1u << XR_BX;
    return 0;
}

/* Plan one call: 0 issue, XE_* refuse, -ENOSYS plain register reflection,
 * 1 answered in protected mode (no DOS call). */
static int xl_plan(struct dosvm *v, struct v86_frame *f, struct xl_plan *p)
{
    struct dpmi *d = &v->dpmi;
    struct dpmi_client *cl = xl_client(v);
    uint8_t ah = (uint8_t)(f->tf.eax >> 8), al = (uint8_t)f->tf.eax, cl8 = (uint8_t)f->tf.ecx;
    uint16_t seg;
    uint32_t lin, n;
    int e;
    switch (ah) {
    case 0x09: return 2;
    case 0x0A: case 0x0C: {             /* 0C0Ah flushes, then buffered input */
        uint8_t max;
        if (ah == 0x0C && al != 0x0A) return -ENOSYS;
        if (!xl_range(v, (uint16_t)f->tf.ds, dpmi_off(v, f->tf.edx), 1, 0, &lin) || dosvm_read(v, lin, &max, 1)) return XE_PTR;
        return xl_arg(v, f, p, false, XR_DX, max + 2u, XB_IN | XB_OUT | XB_CLAMP);
    }
    case 0x0F: case 0x10: case 0x14: case 0x15: case 0x16: case 0x21: case 0x22: case 0x23: case 0x24:
    case 0x27: case 0x28:
        return xl_refuse(v, f, 0xFF, "fcb_unsupported");
    case 0x11: case 0x12: case 0x13: case 0x17: {
        uint8_t first;
        if (!xl_range(v, (uint16_t)f->tf.ds, dpmi_off(v, f->tf.edx), 1, 0, &lin) || dosvm_read(v, lin, &first, 1)) return XE_PTR;
        n = first == 0xFF ? 44 : 37;
        if ((e = xl_arg(v, f, p, false, XR_DX, n, XB_IN | XB_OUT | XB_CLAMP))) return e;
        return ah <= 0x12 ? xl_dta(v, p, n) : 0;
    }
    case 0x1A: {
        uint32_t off = dpmi_off(v, f->tf.edx);
        if (!xl_range(v, (uint16_t)f->tf.ds, off, 1, 0, &lin)) return XE_PTR;
        bool mirror = lin > 0x100000u - DPMI_TLB_DTA;
        p->n.ds = mirror ? DPMI_TLB_SEG : lin >> 4;
        dpmi_low(&p->n.tf.edx, mirror ? (d->clients - 1) * DPMI_TLB_DTA : lin & 15u);
        p->s.restore |= 1u << XR_DX;
        p->s.direct = !mirror;
        return 0;
    }
    case 0x2F:
        if (!cl->dta_set) return 0;
        f->tf.es = cl->dta_sel;
        if (d->bits32) f->tf.ebx = cl->dta_off; else dpmi_low(&f->tf.ebx, cl->dta_off);
        return 1;
    case 0x1B: case 0x1C: case 0x1F: case 0x32: case 0x34: case 0x51: case 0x52: case 0x59: case 0x62:
        return 0;                       /* pointer or PSP results, translated on return */
    case 0x25: case 0x35: {
        struct v86_frame t = *f;
        t.tf.ebx = al;
        if (ah == 0x25) { t.tf.eax = 0x0205; t.tf.ecx = (uint16_t)f->tf.ds; }
        else t.tf.eax = 0x0204;
        if (dpmi_int31(v, &t) < 0) return -EFAULT;
        if (ah == 0x35) {
            f->tf.es = (uint16_t)t.tf.ecx;
            if (d->bits32) f->tf.ebx = t.tf.edx; else dpmi_low(&f->tf.ebx, t.tf.edx);
        } else if (t.tf.eflags & V86_CF) xl_note(v, f, "vector");
        return 1;
    }
    case 0x26: case 0x55:
        if (!dpmi_selector_segment(v, (uint16_t)f->tf.edx, &seg)) return XE_PTR;
        dpmi_low(&p->n.tf.edx, seg);
        p->s.restore |= 1u << XR_DX;
        return 0;
    case 0x29:
        if ((e = xl_arg(v, f, p, false, XR_SI, 128, XB_IN | XB_CLAMP)) || (e = xl_arg(v, f, p, true, XR_DI, 37, XB_IN | XB_OUT | XB_CLAMP)))
            return e;
        p->s.tlb = (uint16_t)p->n.tf.esi;
        p->s.restore &= (uint8_t)~(1u << XR_SI);
        return 0;
    case 0x38:
        if ((uint16_t)f->tf.edx == 0xFFFF) return -ENOSYS;
        return xl_arg(v, f, p, false, XR_DX, 34, XB_IN | XB_OUT | XB_CLAMP);
    case 0x39: case 0x3A: case 0x3B: case 0x3C: case 0x3D: case 0x41: case 0x43: case 0x5B:
        return xl_arg(v, f, p, false, XR_DX, XL_PATH, XB_IN | XB_STR);
    case 0x3F: case 0x40:
        return 3;
    case 0x44:
        switch (al) {
        case 0x02: case 0x03: case 0x04: case 0x05: {
            uint16_t cx = (uint16_t)f->tf.ecx;
            if (!cx) { p->n.ds = DPMI_TLB_SEG; dpmi_low(&p->n.tf.edx, 0); p->s.restore |= 1u << XR_DX; return 0; }
            return xl_arg(v, f, p, false, XR_DX, cx, al == 0x02 || al == 0x04 ? XB_IN | XB_OUT : XB_IN);
        }
        case 0x0C:
            if (cl8 != 0x45 && cl8 != 0x65) return xl_refuse(v, f, 1, "ioctl_0c");
            return xl_arg(v, f, p, false, XR_DX, 2, XB_IN | XB_OUT);
        case 0x0D:
            switch (cl8) {
            case 0x46: case 0x66: return xl_arg(v, f, p, false, XR_DX, 25, XB_IN | XB_OUT | XB_CLAMP);
            case 0x47: case 0x67: case 0x68: return xl_arg(v, f, p, false, XR_DX, 2, XB_IN | XB_OUT);
            case 0x60: return xl_arg(v, f, p, false, XR_DX, 0x50, XB_IN | XB_OUT | XB_CLAMP);
            case 0x4A: case 0x4B: case 0x6A: case 0x6B: case 0x6C: case 0x70: case 0x71: return -ENOSYS;
            default: return xl_refuse(v, f, 1, "ioctl_0d");
            }
        default: return -ENOSYS;
        }
    case 0x47:
        return xl_arg(v, f, p, false, XR_SI, 64, XB_OUT | XB_STR | XB_CLAMP);
    case 0x48: xl_alloc(v, f); return 1;
    case 0x49: case 0x4A: return (e = xl_block(v, f, ah)) < 0 ? e : 1;
    case 0x4B:
        if (al) return xl_refuse(v, f, 1, "exec_mode");
        return xl_exec(v, f, p);
    case 0x4E:
        if ((e = xl_arg(v, f, p, false, XR_DX, XL_PATH, XB_IN | XB_STR))) return e;
        return xl_dta(v, p, 43);
    case 0x4F:
        return xl_dta(v, p, 43);
    case 0x50:
        if (!dpmi_selector_segment(v, (uint16_t)f->tf.ebx, &seg)) return XE_PTR;
        dpmi_low(&p->n.tf.ebx, seg);
        p->s.restore |= 1u << XR_BX;
        return 0;
    case 0x53:
        if ((e = xl_arg(v, f, p, false, XR_SI, 0x35, XB_IN | XB_CLAMP))) return e;
        return xl_arg(v, f, p, true, XR_BP, 0x3D, XB_IN | XB_OUT | XB_CLAMP);
    case 0x56:
        if ((e = xl_arg(v, f, p, false, XR_DX, XL_PATH, XB_IN | XB_STR))) return e;
        return xl_arg(v, f, p, true, XR_DI, XL_PATH, XB_IN | XB_STR);
    case 0x57:
        if (al == 0x02 || al == 0x03) return xl_refuse(v, f, 1, "extended_attributes");
        return -ENOSYS;
    case 0x5A:
        return xl_arg(v, f, p, false, XR_DX, XL_PATH, XB_IN | XB_OUT | XB_STR);
    case 0x5D:
        if (al == 0x06 || al == 0x0B) return 0;
        if (al >= 0x07 && al <= 0x09) return -ENOSYS;
        if (al == 0x0A) return xl_arg(v, f, p, false, XR_DX, 0x16, XB_IN);
        return xl_refuse(v, f, 1, "server_call");
    case 0x5E:
        switch (al) {
        case 0x00: return xl_arg(v, f, p, false, XR_DX, 16, XB_IN | XB_OUT | XB_CLAMP);
        case 0x01: return xl_arg(v, f, p, false, XR_DX, 16, XB_IN | XB_CLAMP);
        case 0x02: return xl_arg(v, f, p, false, XR_SI, (uint16_t)f->tf.ecx > 64 ? 64 : (uint16_t)f->tf.ecx, XB_IN | XB_CLAMP);
        case 0x03: return xl_arg(v, f, p, true, XR_DI, 64, XB_IN | XB_OUT | XB_CLAMP);
        case 0x04: case 0x05: return -ENOSYS;
        default: return xl_refuse(v, f, 1, "network");
        }
    case 0x5F:
        switch (al) {
        case 0x00: case 0x01: case 0x07: case 0x08: return -ENOSYS;
        case 0x02: case 0x05:
            if ((e = xl_arg(v, f, p, false, XR_SI, 16, XB_IN | XB_OUT | XB_CLAMP))) return e;
            return xl_arg(v, f, p, true, XR_DI, 128, XB_IN | XB_OUT | XB_CLAMP);
        case 0x03:
            if ((e = xl_arg(v, f, p, false, XR_SI, XL_PATH, XB_IN | XB_STR))) return e;
            return xl_arg(v, f, p, true, XR_DI, 128, XB_IN | XB_CLAMP);
        case 0x04: return xl_arg(v, f, p, false, XR_SI, XL_PATH, XB_IN | XB_STR);
        default: return xl_refuse(v, f, 1, "redirection");
        }
    case 0x60:
        if ((e = xl_arg(v, f, p, false, XR_SI, XL_PATH, XB_IN | XB_STR))) return e;
        return xl_arg(v, f, p, true, XR_DI, 128, XB_OUT | XB_STR | XB_CLAMP);
    case 0x63:
        return al ? -ENOSYS : 0;
    case 0x65:
        switch (al) {
        case 0x00: case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07: {
            uint32_t room = p->top > DPMI_TLB_DATA ? (uint32_t)(p->top - DPMI_TLB_DATA) & ~15u : 0;
            uint32_t cx = (uint16_t)f->tf.ecx;
            if (!cx) return -ENOSYS;
            if (cx > room) cx = room;
            return xl_arg(v, f, p, true, XR_DI, cx, al ? XB_IN | XB_OUT | XB_CLAMP : XB_IN | XB_CLAMP);
        }
        case 0x20: case 0x23: case 0xA0: return -ENOSYS;
        case 0x21: case 0xA1:
            if (!(uint16_t)f->tf.ecx) return -ENOSYS;
            return xl_arg(v, f, p, false, XR_DX, (uint16_t)f->tf.ecx, XB_IN | XB_OUT);
        case 0x22: case 0xA2: return xl_arg(v, f, p, false, XR_DX, XL_PATH, XB_IN | XB_OUT | XB_STR);
        default: return xl_refuse(v, f, 1, "nls");
        }
    case 0x69:
        if (al > 1) return xl_refuse(v, f, 1, "serial");
        return xl_arg(v, f, p, false, XR_DX, 25, XB_IN | XB_OUT | XB_CLAMP);
    case 0x6C:
        return xl_arg(v, f, p, false, XR_SI, XL_PATH, XB_IN | XB_STR);
    case 0x70:
        if (al <= 0x02) return xl_refuse(v, f, 1, "w95_nls");
        return -ENOSYS;
    case 0x71:
        switch (al) {
        case 0x39: case 0x3A: case 0x3B: case 0x41: case 0x43:
            return xl_arg(v, f, p, false, XR_DX, XL_PATH, XB_IN | XB_STR);
        case 0x42: return xl_arg(v, f, p, false, XR_DX, 8, XB_IN | XB_OUT);
        case 0x47: return xl_arg(v, f, p, false, XR_SI, 261, XB_OUT | XB_STR | XB_CLAMP);
        case 0x4E:
            if ((e = xl_arg(v, f, p, false, XR_DX, XL_PATH, XB_IN | XB_STR))) return e;
            return xl_arg(v, f, p, true, XR_DI, 0x13E, XB_IN | XB_OUT);
        case 0x4F: return xl_arg(v, f, p, true, XR_DI, 0x13E, XB_IN | XB_OUT);
        case 0xA1: return -ENOSYS;
        case 0x56:
            if ((e = xl_arg(v, f, p, false, XR_DX, XL_PATH, XB_IN | XB_STR))) return e;
            return xl_arg(v, f, p, true, XR_DI, XL_PATH, XB_IN | XB_STR);
        case 0x60: case 0xA8:
            if ((e = xl_arg(v, f, p, false, XR_SI, XL_PATH, XB_IN | XB_STR))) return e;
            return xl_arg(v, f, p, true, XR_DI, 261, XB_OUT | XB_STR | XB_CLAMP);
        case 0x6C: case 0xA9: return xl_arg(v, f, p, false, XR_SI, XL_PATH, XB_IN | XB_STR);
        case 0xA0: {
            uint32_t cx = (uint16_t)f->tf.ecx;
            if ((e = xl_arg(v, f, p, false, XR_DX, XL_PATH, XB_IN | XB_STR))) return e;
            return cx ? xl_arg(v, f, p, true, XR_DI, cx > 64 ? 64 : cx, XB_OUT | XB_STR | XB_CLAMP) : 0;
        }
        case 0xA6: return xl_arg(v, f, p, false, XR_DX, 52, XB_IN | XB_OUT);
        case 0xA7:
            if (!(uint8_t)f->tf.ebx) return xl_arg(v, f, p, false, XR_SI, 8, XB_IN);
            return xl_arg(v, f, p, true, XR_DI, 8, XB_IN | XB_OUT);
        case 0xAA:
            if ((uint8_t)(f->tf.ebx >> 8) == 1) return -ENOSYS;
            return xl_arg(v, f, p, false, XR_DX, XL_PATH, (uint8_t)(f->tf.ebx >> 8) == 2 ? XB_OUT | XB_STR | XB_CLAMP : XB_IN | XB_STR);
        default: return xl_refuse(v, f, 0x7100, "lfn");
        }
    case 0x73:
        switch (al) {
        case 0x00: return -ENOSYS;
        case 0x02: {
            uint32_t cx = (uint16_t)f->tf.ecx;
            return xl_arg(v, f, p, true, XR_DI, cx > 0x100 ? 0x100 : cx ? cx : 1, XB_IN | XB_OUT | XB_CLAMP);
        }
        case 0x03: {
            uint32_t cx = (uint16_t)f->tf.ecx;
            if ((e = xl_arg(v, f, p, false, XR_DX, XL_PATH, XB_IN | XB_STR))) return e;
            return xl_arg(v, f, p, true, XR_DI, cx > 0x100 ? 0x100 : cx ? cx : 1, XB_IN | XB_OUT | XB_CLAMP);
        }
        default: return xl_refuse(v, f, 0x7300, "fat32");
        }
    default:
        return -ENOSYS;
    }
}

/* Protected-mode INT 21h through the host's default handler: 0 handled
 * (answered here or DOS entered in V86), -ENOSYS plain reflection, <0 a
 * VM fault. */
int dpmi_dos_int21(struct dosvm *v, struct v86_frame *f)
{
    if (!v->dpmi.clients) return -ENOSYS;
    struct xl_plan p;
    xl_init(v, f, &p);
    uint8_t ah = (uint8_t)(f->tf.eax >> 8);
    int e = xl_plan(v, f, &p);
    if (e == -ENOSYS) return e;
    if (e == 1) return 0;
    if (e == 2) {                       /* 09h */
        e = xl_print(v, f, &p);
        if (e == XE_PTR) { xl_note(v, f, "string"); f->tf.eax = (f->tf.eax & ~0xFFu) | '$'; return 0; }
    } else if (e == 3) {                /* 3Fh/40h */
        /* The transfer ends at the buffer's segment limit (a longer count
         * reads or writes what the segment holds); no byte at all: AX=5. */
        uint32_t count = v->dpmi.bits32 ? f->tf.ecx : (uint16_t)f->tf.ecx, flags = XB_CLAMP | (ah == 0x3F ? XB_OUT : 0);
        if (count && !(p.s.total = xl_range(v, (uint16_t)f->tf.ds, dpmi_off(v, f->tf.edx), count, flags, &p.s.lin))) {
            xl_refuse(v, f, 5, "buffer");
            return 0;
        }
        /* fx-t34-dos: a read the monitor answers for the kernel goes
         * straight into the client's buffer, the whole count in one call,
         * with no TLB chunk round trips (section 8.2.4's result: the total
         * count in AX/EAX, CF clear). */
        struct dosvm_fast21 q = {0x3F, (uint8_t)f->tf.eax, (uint16_t)f->tf.ebx, p.s.lin, p.s.total, 0, 0};
        if (ah == 0x3F && count && dosvm_file_fast21 && dosvm_file_fast21(v, &q)) {
            if (v->dpmi.bits32) f->tf.eax = q.result; else dpmi_low(&f->tf.eax, (uint16_t)q.result);
            dpmi_carry(f, false);
            return 0;
        }
        e = xl_rw(v, f, &p);
    } else if (!e) e = xl_issue(v, f, &p);
    if (e == XE_TLB || e == XE_PTR) xl_failed(v, f, e);
    return e == XE_TLB || e == XE_PTR ? 0 : e;
}

/* fx-modex: protected-mode INT 10h through the host's default handler.
 * The advertised MS-DOS extensions (section 9.1) support every AH=10h
 * subfunction and AH=13h with a string of at most 2 KiB; the other
 * functions are register based or, with a pointer, "not supported under
 * DPMI" (AH=11h, 12h, 14h, 15h, 1Bh, 1Ch) and keep the plain reflection.
 * Jazz Jackrabbit (Borland RTM, 16-bit) loads its menu and level palettes
 * with AX=1012h from ES:DX and reads the DAC with AX=1017h. Reflected with
 * ES=0 (DPMI 0.9 section 3.2), the BIOS took 768 bytes at 0000:DX as the
 * palette and stored the DAC over conventional memory at 0000:DX
 * (docs/validation/fx-modex.md, calibration 5626a244). The buffer goes
 * through the TLB as for INT 21h; AX=1009h/1017h copy it back.
 * A buffer the client cannot address, or one larger than the 2 KiB this
 * host gives a video call, is refused before the BIOS: INT 10h reports no
 * error, so the registers come back unchanged. 0 handled, -ENOSYS plain
 * reflection, <0 a VM fault. */
#define XL_VIDEO_MAX 2048u
int dpmi_dos_int10(struct dosvm *v, struct v86_frame *f)
{
    if (!v->dpmi.clients) return -ENOSYS;
    /* fx-dosvesa2: the VBE 4F0Ah entries no longer arrive here as private
     * AX=C14Fh/C24Fh calls (a client's own INT 10h hook, DOS/4GW's, never
     * passed them on); they far-call the DPMI_PM_VBE_* host stubs. */
    uint8_t ah = (uint8_t)(f->tf.eax >> 8), al = (uint8_t)f->tf.eax;
    uint32_t bytes;
    unsigned reg = XR_DX, flags = XB_IN;
    if (ah == 0x10) {
        switch (al) {
        case 0x02: bytes = 17; break;                                    /* palette registers and border */
        case 0x09: bytes = 17; flags = XB_OUT; break;
        case 0x12: bytes = (uint16_t)f->tf.ecx * 3u; break;              /* DAC block from BX, CX entries */
        case 0x17: bytes = (uint16_t)f->tf.ecx * 3u; flags = XB_OUT; break;
        default: return -ENOSYS;
        }
    } else if (ah == 0x13) {                                             /* ES:BP, CX cells, AL bit 1: with attributes */
        bytes = (uint16_t)f->tf.ecx * (al & 2 ? 2u : 1u);
        reg = XR_BP;
    } else return -ENOSYS;
    if (!bytes) return -ENOSYS;                                          /* no buffer byte is used */
    struct xl_plan p;
    xl_init(v, f, &p);
    int e = bytes > XL_VIDEO_MAX ? XE_TLB : xl_arg(v, f, &p, true, reg, bytes, flags);
    if (!e) e = xl_issue_int(v, f, &p, 0x10);
    if (e == XE_TLB || e == XE_PTR) { xl_note(v, f, e == XE_TLB ? "video_length" : "video_pointer"); return 0; }
    return e;
}

/* A DOS segment result as the client sees it. */
static uint16_t xl_selector(struct dosvm *v, const struct v86_frame *f, uint16_t seg)
{
    uint16_t sel = dpmi_segment_selector(v, seg);
    if (!sel) xl_note(v, f, "alias");
    return sel;
}

/* Last 3Fh/40h chunk or the next one: AX/EAX is the total count, CF only
 * when no byte moved (a later error ends the transfer short). */
static int xl_rw_return(struct dosvm *v, struct v86_frame *f, const struct dpmi_record *rec, const struct v86_frame *res)
{
    struct dpmi_xlat s = rec->xlat;
    bool cf = res->tf.eflags & V86_CF, read = (uint8_t)(rec->saved.tf.eax >> 8) == 0x3F;
    uint32_t got = cf ? 0 : (uint16_t)res->tf.eax;
    if (got > s.chunk) got = s.chunk;
    if (read && !s.direct && got && !xl_copy(v, s.lin + s.done, XL_TLB + s.tlb, got)) return -EFAULT;
    s.done += got;
    if (!cf && got && got == s.chunk && s.done < s.total) {
        struct xl_plan p;
        xl_init(v, f, &p);
        p.s = s;
        int e = xl_rw(v, f, &p);
        if (e == XE_TLB || e == XE_PTR) cf = false; else return e;
    }
    f->tf.eflags = (f->tf.eflags & ~0x08D5u) | (res->tf.eflags & 0x08D5u);
    if (cf && !s.done) {
        if (v->dpmi.bits32) f->tf.eax = (uint16_t)res->tf.eax; else dpmi_low(&f->tf.eax, res->tf.eax);
        dpmi_carry(f, true);
        return 0;
    }
    if (v->dpmi.bits32) f->tf.eax = s.done; else dpmi_low(&f->tf.eax, s.done);
    dpmi_carry(f, false);
    return 0;
}

/* DOS returned to the host stub: the protected-mode caller's frame is in f
 * (record popped, mode and virtual IF restored); res is DOS's frame. */
int dpmi_dos_return(struct dosvm *v, struct v86_frame *f, const struct dpmi_record *rec, const struct v86_frame *res)
{
    struct dpmi *d = &v->dpmi;
    const struct dpmi_xlat *s = &rec->xlat;
    const struct v86_frame *pm = &rec->saved;
    uint8_t ah = (uint8_t)(pm->tf.eax >> 8);
    bool cf = res->tf.eflags & V86_CF;
    if (!rec->client || rec->client > d->clients) return 0;
    struct dpmi_client *cl = &d->client[rec->client - 1];
    bool dos = rec->vector == 0x21;     /* fx-modex: INT 10h has only buffers and registers */
    if (dos && (ah == 0x3F || ah == 0x40)) return xl_rw_return(v, f, rec, res);
    if (dos && ah == 0x09 && !s->last) {
        struct xl_plan p;
        xl_init(v, f, &p);
        p.s = *s;
        p.s.done += s->chunk;
        int e = xl_print(v, f, &p);
        if (e != XE_TLB && e != XE_PTR) return e;
    }
    /* Registers and arithmetic flags as the default reflection (DPMI 0.9
     * section 3.2); pointer arguments keep their protected-mode values. */
    dpmi_gprs(f, res);
    f->tf.eflags = (f->tf.eflags & ~0x08D5u) | (res->tf.eflags & 0x08D5u);
    for (unsigned r = XR_BX; r <= XR_BP; r++)
        if (s->restore & (1u << r)) *xl_reg(f, r) = xl_value(pm, r);
    for (unsigned i = 0; i < 2; i++) {
        const struct dpmi_xbuf *b = &s->out[i];
        uint32_t n = b->size;
        if (!b->flags || ((b->flags & XB_STR) && cf)) continue;
        if (b->flags & XB_STR) n = xl_strlen(v, b->tlb, b->size);
        if (n && !xl_copy(v, b->lin, XL_TLB + b->tlb, n)) return -EFAULT;
    }
    uint16_t rbx = (uint16_t)res->tf.ebx, rds = (uint16_t)res->ds, res_es = (uint16_t)res->es;
    switch (dos ? ah : 0) {
    case 0x1A:
        cl->dta_set = true; cl->dta_sel = (uint16_t)pm->tf.ds; cl->dta_off = dpmi_off(v, pm->tf.edx);
        cl->dta_mirror = !s->direct;
        break;
    case 0x2F:
        /* Section 7: the DTA selector is the PSP selector while the DTA is
         * PSP:80h, otherwise a descriptor for its segment. */
        f->tf.es = res_es == cl->psp && rbx == 0x80 ? cl->psp_sel : xl_selector(v, pm, res_es);
        xl_offset(v, &f->tf.ebx, rbx);
        break;
    case 0x1B: case 0x1C: case 0x1F: case 0x32:
        if ((uint8_t)res->tf.eax == 0xFF) break;
        f->tf.ds = xl_selector(v, pm, rds);
        xl_offset(v, &f->tf.ebx, rbx);
        break;
    case 0x34: case 0x52:
        f->tf.es = xl_selector(v, pm, res_es);
        xl_offset(v, &f->tf.ebx, rbx);
        break;
    case 0x59:
        if ((uint16_t)res->tf.eax != 0x22) break;
        f->tf.es = xl_selector(v, pm, res_es);
        xl_offset(v, &f->tf.edi, (uint16_t)res->tf.edi);
        break;
    case 0x5D: case 0x63:
        if (cf || (ah == 0x63 && (uint8_t)res->tf.eax)) break;
        f->tf.ds = xl_selector(v, pm, rds);
        xl_offset(v, &f->tf.esi, (uint16_t)res->tf.esi);
        break;
    case 0x51: case 0x62: {
        uint16_t sel = rbx == cl->psp ? cl->psp_sel : 0;
        for (unsigned c = 0; c + 1 < d->clients && !sel; c++)
            if (d->client[c].psp == rbx) sel = d->client[c].psp_sel;
        dpmi_low(&f->tf.ebx, sel ? sel : xl_selector(v, pm, rbx));
        break;
    }
    case 0x29:
        /* SI advanced past the parsed name in the TLB copy. */
        if (d->bits32) f->tf.esi = pm->tf.esi + (uint16_t)((uint16_t)res->tf.esi - s->tlb);
        else dpmi_low(&f->tf.esi, (uint16_t)(pm->tf.esi + (uint16_t)res->tf.esi - s->tlb));
        break;
    default: break;
    }
    return 0;
}
