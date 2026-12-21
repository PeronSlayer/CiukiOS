/* fx-tdfxfin Part 11: trapped user windows (ciuki/user_trap.h).
 *
 * The faulting thread's instruction runs in the CiukiOS memory-operand
 * emulator (vga_x86.c, Intel SDM Vol. 2 semantics) when the emulator
 * implements it, otherwise in the executors below (also Intel SDM Vol. 2,
 * compared instruction by instruction with the host processor itself by
 * tests/host/user_trap_test.c). Memory:
 *   - window bytes: the driver's callback. An operand of 1, 2 or 4 bytes is
 *     one call of its own width and address (cvx_bus.operand); a wider one
 *     (x87, MMX, SSE, CMPXCHG8B, BOUND, far pointers) is the ascending
 *     doubleword pieces a 32-bit bus carries (a piece within one aligned
 *     doubleword; three bytes are the halfword and the byte). An operand
 *     that straddles the window's edge is split at the edge;
 *   - every other byte: the process's memory through the permission-checked
 *     ua_user_read/ua_user_write, which resolve demand pages as the
 *     processor's own access would and refuse what it would refuse. Those
 *     bytes are accessed before the window's, so a fault there retires no
 *     device access;
 *   - instruction bytes: user-readable memory outside the window (an
 *     instruction fetched from device memory is refused).
 * Segments: the user GDT selectors with the base and limit the processor
 * applies (arch_user_segment); LDT selectors (Win16, DPMI) never reach this
 * path and are refused.
 *
 * Retirement follows cvx_execute: DONE retires the instruction; PARTIAL
 * (a REP string over its element budget) keeps EIP and the count/index
 * registers it advanced, exactly an interrupted REP; anything else retires
 * nothing. A burst then continues with the following instructions while
 * they keep using the window, so an application loop of stores costs one
 * fault per burst rather than one per pixel.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stddef.h>
#include <ciuki/arch.h>
#include <ciuki/uaddr.h>
#include <ciuki/user_trap.h>
#include "vga_x86.h"
#include "../ndis/x87.h"

void fpu_x87_load_eval(const uint8_t *state, uint8_t *after, const uint8_t *src, unsigned selector);

#define F_CF 0x1u
#define F_PF 0x4u
#define F_AF 0x10u
#define F_ZF 0x40u
#define F_SF 0x80u
#define F_TF 0x100u
#define F_OF 0x800u
#define EFLAGS_ARITH 0x8d5u                /* CF PF AF ZF SF OF */
/* No user address at or above (CIUKI_MAIN_STACK_LIMIT). The host tests run
 * the executor in i386 Linux processes, whose user space ends at 4 GiB. */
#ifndef USER_TRAP_TOP
#define USER_TRAP_TOP CIUKI_MAIN_STACK_LIMIT
#endif
#define USER_TOP ((uint32_t)USER_TRAP_TOP)

struct run {
    const struct uaddr *u;
    const struct user_trap_window *w;
    struct user_trap_result *r;
    uint32_t window_ops;
    int error;
    /* A LOCK-prefixed integer instruction runs in the emulator as its
     * unlocked bytes: fetches of [code_at, code_at + code_len) come from
     * code[] (the module's lock serializes every access to the window). */
    const uint8_t *code;
    uint32_t code_at, code_len;
};

static void copy(void *d, const void *s, unsigned n)
{
    uint8_t *a = d;
    const uint8_t *b = s;
    while (n--) *a++ = *b++;
}
static uint32_t get(const uint8_t *p, unsigned n)
{
    uint32_t v = 0;
    for (unsigned i = 0; i < n && i < 4u; i++) v |= (uint32_t)p[i] << (8u * i);
    return v;
}
static void put(uint8_t *p, uint32_t v, unsigned n)
{
    for (unsigned i = 0; i < n && i < 4u; i++) p[i] = (uint8_t)(v >> (8u * i));
}

static bool inside(const struct run *x, uint32_t linear)
{
    return linear - x->w->base < x->w->bytes;
}
static int window(struct run *x, uint32_t linear, unsigned bytes, int store, uint32_t *value)
{
    int e = x->w->operand(x->w->ctx, linear - x->w->base, bytes, store != 0, value);
    if (e) { if (!x->error) x->error = e; return -1; }
    x->window_ops++;
    return 0;
}
static int CVGA_CALL bus_read(void *c, uint32_t linear, uint8_t *value)
{
    struct run *x = c;
    if (inside(x, linear)) {
        uint32_t v = 0;
        if (window(x, linear, 1, 0, &v)) return -1;
        *value = (uint8_t)v;
        return 0;
    }
    return ua_user_read(x->u, value, linear, 1) ? -1 : 0;
}
static int CVGA_CALL bus_write(void *c, uint32_t linear, uint8_t value)
{
    struct run *x = c;
    if (inside(x, linear)) {
        uint32_t v = value;
        return window(x, linear, 1, 1, &v);
    }
    return ua_user_write(x->u, linear, &value, 1) ? -1 : 0;
}
static int CVGA_CALL bus_fetch(void *c, uint32_t linear, uint8_t *value)
{
    struct run *x = c;
    if (x->code && linear - x->code_at < x->code_len) { *value = x->code[linear - x->code_at]; return 0; }
    if (inside(x, linear)) return -1;
    return ua_user_read(x->u, value, linear, 1) ? -1 : 0;
}
/* Window bytes [linear, linear + n), wholly inside: the widest accesses the
 * bus carries for them. `whole`: an operand of 1, 2 or 4 bytes is one
 * access whatever its alignment (the emulator's operands). */
static int window_bytes(struct run *x, uint32_t linear, uint8_t *b, unsigned n, int store, bool whole)
{
    if (whole && (n == 1u || n == 2u || n == 4u)) {
        uint32_t v = store ? get(b, n) : 0u;
        if (window(x, linear, n, store, &v)) return -1;
        if (!store) put(b, v, n);
        return 0;
    }
    while (n) {
        unsigned k = 4u - (linear & 3u);
        if (k > n) k = n;
        if (k == 3u) k = (linear & 1u) ? 1u : 2u;
        uint32_t v = store ? get(b, k) : 0u;
        if (window(x, linear, k, store, &v)) return -1;
        if (!store) put(b, v, k);
        linear += k; b += k; n -= k;
    }
    return 0;
}
/* Any operand [linear, linear + n): the bytes outside the window first
 * (user memory, permission checked), then the window part. */
static int operand_bytes(struct run *x, uint32_t linear, uint8_t *b, unsigned n, int store, bool whole)
{
    if (!n) return 0;
    if (linear > USER_TOP - n) return -1;
    uint32_t lo = x->w->base, hi = x->w->base + x->w->bytes;
    uint32_t a = linear < lo ? lo : linear, e = linear + n > hi ? hi : linear + n;
    if (a >= e) return store ? (ua_user_write(x->u, linear, b, n) ? -1 : 0) : (ua_user_read(x->u, b, linear, n) ? -1 : 0);
    if (a > linear) {
        unsigned k = a - linear;
        if (store ? ua_user_write(x->u, linear, b, k) : ua_user_read(x->u, b, linear, k)) return -1;
    }
    if (e < linear + n) {
        unsigned k = linear + n - e;
        uint8_t *t = b + (e - linear);
        if (store ? ua_user_write(x->u, e, t, k) : ua_user_read(x->u, t, e, k)) return -1;
    }
    return window_bytes(x, a, b + (a - linear), e - a, store, whole && a == linear && e == linear + n);
}
static int bus_operand(void *c, uint32_t linear, unsigned size, int write, uint32_t *value)
{
    struct run *x = c;
    uint32_t last = linear + size - 1u;
    if (last < linear) return 0;
    if (!inside(x, linear) && !inside(x, last) && !(linear < x->w->base && last >= x->w->base)) return 0;
    uint8_t b[4];
    put(b, write ? *value : 0u, size);
    if (operand_bytes(x, linear, b, size, write, true)) return -1;
    if (!write) *value = get(b, size);
    return 1;
}
static int segment(uint16_t selector, uint32_t *base, uint32_t *limit)
{
    return arch_user_segment(selector, base, limit, NULL);
}
static uint32_t CVGA_CALL bus_base(void *c, uint16_t selector)
{
    (void)c;
    uint32_t base = 0, limit = 0;
    return segment(selector, &base, &limit) ? 0u : base;
}
static int bus_validate(void *c, uint16_t selector, uint32_t offset, unsigned size, int write)
{
    (void)c; (void)write;
    uint32_t base, limit;
    if (segment(selector, &base, &limit)) return -1;
    return offset > limit || size - 1u > limit - offset ? -1 : 0;
}

static void load(cvx_cpu *c, const struct trap_frame *tf)
{
    *c = (cvx_cpu){0};
    c->gpr[CVX_EAX] = tf->eax; c->gpr[CVX_ECX] = tf->ecx; c->gpr[CVX_EDX] = tf->edx; c->gpr[CVX_EBX] = tf->ebx;
    c->gpr[CVX_ESP] = tf->user_esp; c->gpr[CVX_EBP] = tf->ebp; c->gpr[CVX_ESI] = tf->esi; c->gpr[CVX_EDI] = tf->edi;
    c->eip = tf->eip; c->eflags = tf->eflags;
    c->sreg[CVX_ES] = (uint16_t)tf->es; c->sreg[CVX_CS] = (uint16_t)tf->cs; c->sreg[CVX_SS] = (uint16_t)tf->user_ss;
    c->sreg[CVX_DS] = (uint16_t)tf->ds; c->sreg[CVX_FS] = (uint16_t)tf->fs; c->sreg[CVX_GS] = (uint16_t)tf->gs;
    c->code32 = 1;
}
static void store(struct trap_frame *tf, const cvx_cpu *c, bool eip)
{
    tf->eax = c->gpr[CVX_EAX]; tf->ecx = c->gpr[CVX_ECX]; tf->edx = c->gpr[CVX_EDX]; tf->ebx = c->gpr[CVX_EBX];
    tf->user_esp = c->gpr[CVX_ESP]; tf->ebp = c->gpr[CVX_EBP]; tf->esi = c->gpr[CVX_ESI]; tf->edi = c->gpr[CVX_EDI];
    if (eip) tf->eip = c->eip;
    /* The emulator changes the arithmetic flags only; system flags stay. */
    tf->eflags = (tf->eflags & ~(uint32_t)EFLAGS_ARITH) | (c->eflags & EFLAGS_ARITH);
}
/* The opcode after the prefixes is a string instruction (A4-A7, AA-AF). */
static bool string_opcode(const cvx_result *r)
{
    for (unsigned i = 0; i < r->length && i < sizeof(r->bytes); i++) {
        uint8_t b = r->bytes[i];
        if (b == 0x26 || b == 0x2e || b == 0x36 || b == 0x3e || b == 0x64 || b == 0x65 || b == 0x66 || b == 0x67 ||
            b == 0xf2 || b == 0xf3) continue;
        return (b >= 0xa4 && b <= 0xa7) || (b >= 0xaa && b <= 0xaf);
    }
    return false;
}

/* ---- the executors beside the emulator ---------------------------------- */
enum { X_REFUSE, X_DONE, X_FAULT, X_RAISE };

struct xop {
    uint8_t c[15];
    unsigned len;                    /* bytes of the instruction */
    int seg;                         /* segment override (CVX_*), or -1 */
    bool o16, a16, lock;
    unsigned rep;                    /* 0, 0xf2 or 0xf3 */
    unsigned op;                     /* one-byte opcode, or 0x100 | the byte after 0F */
    unsigned modrm, mod, reg, rm;
    unsigned imm;                    /* index of the byte after ModRM, SIB and displacement */
    /* effective address: base and index register (-1 none), scale, displacement */
    int base, index;
    unsigned scale;
    uint32_t disp;
    unsigned eseg;                   /* the segment the operand uses */
};

static uint32_t reg32(const struct trap_frame *tf, unsigned r)
{
    switch (r & 7u) {
    case 0: return tf->eax;
    case 1: return tf->ecx;
    case 2: return tf->edx;
    case 3: return tf->ebx;
    case 4: return tf->user_esp;
    case 5: return tf->ebp;
    case 6: return tf->esi;
    default: return tf->edi;
    }
}
static void reg32_set(struct trap_frame *tf, unsigned r, uint32_t v)
{
    switch (r & 7u) {
    case 0: tf->eax = v; break;
    case 1: tf->ecx = v; break;
    case 2: tf->edx = v; break;
    case 3: tf->ebx = v; break;
    case 4: tf->user_esp = v; break;
    case 5: tf->ebp = v; break;
    case 6: tf->esi = v; break;
    default: tf->edi = v; break;
    }
}
static uint32_t mask_of(unsigned n) { return n >= 4u ? 0xffffffffu : (1u << (8u * n)) - 1u; }
static uint32_t sign_of(unsigned n) { return 1u << (8u * n - 1u); }
/* Register r of width n (1: AL..BH, 2: AX.., 4: EAX..). */
static uint32_t reg_get(const struct trap_frame *tf, unsigned r, unsigned n)
{
    if (n == 1u) return r < 4u ? reg32(tf, r) & 0xffu : (reg32(tf, r - 4u) >> 8) & 0xffu;
    return reg32(tf, r) & mask_of(n);
}
static void reg_set(struct trap_frame *tf, unsigned r, unsigned n, uint32_t v)
{
    if (n == 1u) {
        if (r < 4u) reg32_set(tf, r, (reg32(tf, r) & ~0xffu) | (v & 0xffu));
        else reg32_set(tf, r - 4u, (reg32(tf, r - 4u) & ~0xff00u) | ((v & 0xffu) << 8));
    } else if (n == 2u) reg32_set(tf, r, (reg32(tf, r) & ~0xffffu) | (v & 0xffffu));
    else reg32_set(tf, r, v);
}

static uint32_t parity(uint32_t v)
{
    v &= 0xffu; v ^= v >> 4; v ^= v >> 2; v ^= v >> 1;
    return (v & 1u) ? 0u : F_PF;
}
static uint32_t szp(uint32_t r, unsigned n)
{
    r &= mask_of(n);
    return (r ? 0u : F_ZF) | ((r & sign_of(n)) ? F_SF : 0u) | parity(r);
}
static void flags_set(struct trap_frame *tf, uint32_t which, uint32_t value)
{
    tf->eflags = (tf->eflags & ~which) | (value & which);
}
static uint32_t add_flags(uint32_t a, uint32_t b, unsigned n)
{
    uint32_t m = mask_of(n), r = (a + b) & m;
    a &= m; b &= m;
    return szp(r, n) | (r < a ? F_CF : 0u) | ((((a ^ r) & (b ^ r)) & sign_of(n)) ? F_OF : 0u) | ((a ^ b ^ r) & F_AF);
}
static uint32_t sub_flags(uint32_t a, uint32_t b, unsigned n)
{
    uint32_t m = mask_of(n), r = (a - b) & m;
    a &= m; b &= m;
    return szp(r, n) | (a < b ? F_CF : 0u) | ((((a ^ b) & (a ^ r)) & sign_of(n)) ? F_OF : 0u) | ((a ^ b ^ r) & F_AF);
}
static bool condition(uint32_t f, unsigned cc)
{
    bool r;
    switch ((cc >> 1) & 7u) {
    case 0: r = (f & F_OF) != 0; break;
    case 1: r = (f & F_CF) != 0; break;
    case 2: r = (f & F_ZF) != 0; break;
    case 3: r = (f & (F_CF | F_ZF)) != 0; break;
    case 4: r = (f & F_SF) != 0; break;
    case 5: r = (f & F_PF) != 0; break;
    case 6: r = !(f & F_SF) != !(f & F_OF); break;
    default: r = (f & F_ZF) || !(f & F_SF) != !(f & F_OF); break;
    }
    return (cc & 1u) ? !r : r;
}

/* CPUID features the executors need (Intel SDM Vol. 2A CPUID; AMD CPUID
 * Specification 25481 for the extended MMX and 3DNow! bits). */
enum {
    CPU_CX8 = 1u << 0, CPU_CMOV = 1u << 1, CPU_CLFSH = 1u << 2, CPU_MMX = 1u << 3, CPU_FXSR = 1u << 4,
    CPU_SSE = 1u << 5, CPU_SSE2 = 1u << 6, CPU_SSE3 = 1u << 7, CPU_POPCNT = 1u << 8, CPU_MMXEXT = 1u << 9,
    CPU_ABM = 1u << 10, CPU_BMI1 = 1u << 11,
};
static void xcpuid(uint32_t leaf, uint32_t sub, uint32_t r[4])
{
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(sub));
}
static uint32_t cpu_features(void)
{
    static uint32_t known;
    if (known) return known;
    uint32_t r[4], f = 0x80000000u, max;
    xcpuid(0, 0, r);
    max = r[0];
    if (max >= 1u) {
        xcpuid(1, 0, r);
        if (r[3] & (1u << 8)) f |= CPU_CX8;
        if (r[3] & (1u << 15)) f |= CPU_CMOV;
        if (r[3] & (1u << 19)) f |= CPU_CLFSH;
        if (r[3] & (1u << 23)) f |= CPU_MMX;
        if (r[3] & (1u << 24)) f |= CPU_FXSR;
        if (r[3] & (1u << 25)) f |= CPU_SSE | CPU_MMXEXT;
        if (r[3] & (1u << 26)) f |= CPU_SSE2;
        if (r[2] & 1u) f |= CPU_SSE3;
        if (r[2] & (1u << 23)) f |= CPU_POPCNT;
    }
    if (max >= 7u) {
        xcpuid(7, 0, r);
        if (r[1] & (1u << 3)) f |= CPU_BMI1;
    }
    xcpuid(0x80000000u, 0, r);
    if (r[0] >= 0x80000001u) {
        xcpuid(0x80000001u, 0, r);
        if (r[3] & (1u << 22)) f |= CPU_MMXEXT;
        if (r[2] & (1u << 5)) f |= CPU_ABM;
    }
    return known = f;
}

static bool fetch(struct run *x, const struct trap_frame *tf, struct xop *d, uint8_t *b)
{
    if (d->len >= sizeof(d->c)) return false;
    uint32_t at = tf->eip + d->len;
    if (at >= USER_TOP || inside(x, at) || ua_user_read(x->u, b, at, 1)) return false;
    d->c[d->len++] = *b;
    return true;
}
static bool fetch_n(struct run *x, const struct trap_frame *tf, struct xop *d, unsigned n)
{
    uint8_t b;
    while (n--) if (!fetch(x, tf, d, &b)) return false;
    return true;
}
/* ModRM, SIB and displacement (Intel SDM Vol. 2A 2.1.5). */
static bool decode_modrm(struct run *x, const struct trap_frame *tf, struct xop *d)
{
    uint8_t b;
    if (!fetch(x, tf, d, &b)) return false;
    d->modrm = b; d->mod = b >> 6; d->reg = (b >> 3) & 7u; d->rm = b & 7u;
    d->base = d->index = -1; d->scale = 0; d->disp = 0;
    unsigned dsz = 0;
    bool stack = false;
    if (d->mod == 3u) { d->imm = d->len; return true; }
    if (d->a16) {
        static const int8_t base16[8] = {3, 3, 5, 5, 6, 7, 5, 3}, index16[8] = {6, 7, 6, 7, -1, -1, -1, -1};
        if (d->mod == 0u && d->rm == 6u) dsz = 2;
        else {
            d->base = base16[d->rm];
            d->index = index16[d->rm];
            stack = d->rm == 2u || d->rm == 3u || d->rm == 6u;
            dsz = d->mod == 1u ? 1u : d->mod == 2u ? 2u : 0u;
        }
    } else {
        unsigned rm = d->rm;
        if (rm == 4u) {
            if (!fetch(x, tf, d, &b)) return false;
            d->scale = b >> 6;
            if (((b >> 3) & 7u) != 4u) d->index = (b >> 3) & 7u;
            rm = b & 7u;
            if (rm == 5u && d->mod == 0u) dsz = 4;
            else d->base = (int)rm;
        } else if (rm == 5u && d->mod == 0u) dsz = 4;
        else d->base = (int)rm;
        if (d->mod == 1u) dsz = 1;
        else if (d->mod == 2u) dsz = 4;
        stack = d->base == 4 || d->base == 5;
    }
    uint32_t disp = 0;
    for (unsigned i = 0; i < dsz; i++) {
        if (!fetch(x, tf, d, &b)) return false;
        disp |= (uint32_t)b << (8u * i);
    }
    if (dsz == 1u) disp = (uint32_t)(int32_t)(int8_t)disp;
    else if (dsz == 2u && d->mod == 2u) disp = (uint32_t)(int32_t)(int16_t)disp;
    d->disp = disp;
    d->eseg = d->seg >= 0 ? (unsigned)d->seg : stack ? CVX_SS : CVX_DS;
    d->imm = d->len;
    return true;
}
/* The effective offset with ESP raised by `esp_plus` (POP r/m computes an
 * ESP-based address after the pop). */
static uint32_t ea(const struct xop *d, const struct trap_frame *tf, uint32_t esp_plus)
{
    uint32_t v = d->disp;
    if (d->base >= 0) v += reg32(tf, (unsigned)d->base) + (d->base == 4 ? esp_plus : 0u);
    if (d->index >= 0) v += reg32(tf, (unsigned)d->index) << (d->a16 ? 0u : d->scale);
    return d->a16 ? v & 0xffffu : v;
}
static uint16_t sel_of(const struct trap_frame *tf, unsigned s)
{
    switch (s) {
    case CVX_ES: return (uint16_t)tf->es;
    case CVX_CS: return (uint16_t)tf->cs;
    case CVX_SS: return (uint16_t)tf->user_ss;
    case CVX_DS: return (uint16_t)tf->ds;
    case CVX_FS: return (uint16_t)tf->fs;
    default: return (uint16_t)tf->gs;
    }
}
/* [offset, offset + n) of segment s as one linear range, within its limit. */
static bool linear_of(const struct trap_frame *tf, unsigned s, uint32_t offset, unsigned n, bool a16, uint32_t *linear)
{
    uint32_t base, limit;
    if (segment(sel_of(tf, s), &base, &limit)) return false;
    if (!n || offset > limit || n - 1u > limit - offset || (a16 && offset + n > 0x10000u)) return false;
    *linear = base + offset;
    return *linear >= base && *linear <= USER_TOP - n;
}
static int raise(struct trap_frame *tf, unsigned vector, uint32_t err)
{
    tf->vector = vector;
    tf->err = err;
    return X_RAISE;
}
/* The memory operand [ea, ea + n) of d. */
static int mem(struct run *x, const struct trap_frame *tf, const struct xop *d, uint32_t offset, uint8_t *b,
               unsigned n, int st)
{
    uint32_t linear;
    if (!linear_of(tf, d->eseg, offset, n, d->a16, &linear)) return -1;
    return operand_bytes(x, linear, b, n, st, n <= 4u);
}

/* x87 memory forms (Intel SDM Vol. 1 8.1.8, 8.5, 8.6; Vol. 2 D8-DF). */
static unsigned x87_load_bytes(unsigned op, unsigned reg, bool small, int *selector)
{
    switch (op) {
    case 0xd8: *selector = (int)reg; return 4;
    case 0xdc: *selector = 8 + (int)reg; return 8;
    case 0xda: *selector = 16 + (int)reg; return 4;
    case 0xde: *selector = 24 + (int)reg; return 2;
    case 0xd9:
        if (reg == 0u) { *selector = 32; return 4; }
        if (reg == 4u) { *selector = small ? 41 : 40; return small ? 14u : 28u; }
        if (reg == 5u) { *selector = 39; return 2; }
        return 0;
    case 0xdd:
        if (reg == 0u) { *selector = 33; return 8; }
        if (reg == 4u) { *selector = small ? 43 : 42; return small ? 94u : 108u; }
        return 0;
    case 0xdb:
        if (reg == 0u) { *selector = 35; return 4; }
        if (reg == 5u) { *selector = 34; return 10; }
        return 0;
    case 0xdf:
        if (reg == 0u) { *selector = 36; return 2; }
        if (reg == 4u) { *selector = 38; return 10; }
        if (reg == 5u) { *selector = 37; return 8; }
        return 0;
    default: return 0;
    }
}
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (unsigned)p[1] << 8); }
static bool x87_pending(const uint8_t *fnsave) { return (le16(fnsave + 4) & ~le16(fnsave) & 0x3fu) != 0; }
__attribute__((noinline)) static int x87(struct run *x, struct trap_frame *tf, const struct xop *d)
{
    unsigned op = d->op;
    bool small = d->o16;
    uint32_t off = ea(d, tf, 0), linear;
    uint16_t ds = sel_of(tf, d->eseg);
    uint8_t state[108], data[108];
    unsigned n = ndis_x87_store_bytes(op, d->modrm, small);
    if (n) {
        if (!linear_of(tf, d->eseg, off, n, d->a16, &linear)) return X_FAULT;
        bool fisttp = (cpu_features() & CPU_SSE3) != 0;
        arch_user_x87_export(state);
        uint32_t token = arch_user_fpu_enter();
        for (unsigned i = 0; i < sizeof(data); i++) data[i] = 0;
        int r = ndis_x87_store(op, d->modrm, small, fisttp, tf->eip, (uint16_t)tf->cs, off, ds, state, data);
        arch_user_fpu_leave(token);
        if (r == 2) return raise(tf, 16, 0);
        if (r != 1) return raise(tf, 6, 0);          /* FISTTP without SSE3 */
        /* An unmasked invalid-operation, overflow or underflow exception
         * leaves a memory destination unchanged (SDM Vol. 1 8.5.1, 8.5.4,
         * 8.5.5; Vol. 2 FST/FIST/FBSTP); the control stores never raise. */
        bool control = (op == 0xd9 && d->reg >= 6u) || (op == 0xdd && d->reg >= 6u);
        bool kept = !control && (le16(state + 4) & ~le16(state) & 0x19u);
        if (!kept && operand_bytes(x, linear, data, n, 1, n <= 4u)) return X_FAULT;
        arch_user_x87_import(state);
        return X_DONE;
    }
    int selector = -1;
    n = x87_load_bytes(op, d->reg, small, &selector);
    if (!n) return X_REFUSE;
    if (!linear_of(tf, d->eseg, off, n, d->a16, &linear)) return X_FAULT;
    uint8_t src[108], after[108];
    if (operand_bytes(x, linear, src, n, 0, n <= 4u)) return X_FAULT;
    arch_user_x87_export(state);
    if (x87_pending(state)) return raise(tf, 16, 0);
    uint32_t token = arch_user_fpu_enter();
    fpu_x87_load_eval(state, after, src, (unsigned)selector);
    arch_user_fpu_leave(token);
    if (selector < 39) {
        /* a data instruction: the thread's own instruction and operand */
        put(after + 12, tf->eip, 4);
        put(after + 16, (uint16_t)tf->cs, 2);
        put(after + 18, ((op & 7u) << 8) | d->modrm, 2);
        put(after + 20, off, 4);
        put(after + 24, ds, 2);
    } else if (selector == 39) copy(after + 12, state + 12, 14);   /* FLDCW: a control instruction */
    arch_user_x87_import(after);
    return X_DONE;
}

/* MMX/SSE data transfer on the thread's FPU image (Intel SDM Vol. 2 MOVD/
 * MOVQ, MOVUPS..., Vol. 1 9.5.1: an MMX instruction sets TOP 0 and tags every
 * register valid; a write sets bits 64-79 of its register to ones). */
struct fpimg {
    uint8_t b[512];
    bool fx;
};
static unsigned st_at(const struct fpimg *f, unsigned i) { return f->fx ? 32u + 16u * i : 28u + 10u * i; }
static unsigned sw_at(const struct fpimg *f) { return f->fx ? 2u : 4u; }
static void mmx_enter(struct fpimg *f)
{
    unsigned sw = sw_at(f), top = (le16(f->b + sw) >> 11) & 7u, stride = f->fx ? 16u : 10u;
    if (top) {
        uint8_t old[160];
        copy(old, f->b + st_at(f, 0), 8u * stride);
        for (unsigned i = 0; i < 8u; i++) copy(f->b + st_at(f, i), old + ((i - top) & 7u) * stride, 10);
    }
    put(f->b + sw, le16(f->b + sw) & ~0x3800u, 2);
    if (f->fx) f->b[4] = 0xff;
    else { f->b[8] = 0; f->b[9] = 0; }
}
static void mm_get(const struct fpimg *f, unsigned r, uint8_t out[8]) { copy(out, f->b + st_at(f, r), 8); }
static void mm_set(struct fpimg *f, unsigned r, const uint8_t in[8])
{
    copy(f->b + st_at(f, r), in, 8);
    f->b[st_at(f, r) + 8] = 0xff;
    f->b[st_at(f, r) + 9] = 0xff;
}
static uint8_t *xmm(struct fpimg *f, unsigned r) { return f->b + 160u + 16u * r; }
/* An unmasked x87 exception is pending: an MMX instruction raises #MF. */
static bool fp_pending(const struct fpimg *f)
{
    return (le16(f->b + sw_at(f)) & ~le16(f->b) & 0x3fu) != 0;
}

enum { K_NONE, K_MMX, K_SSE };
struct simd {
    unsigned kind;                   /* K_MMX: MMX registers; K_SSE: XMM registers */
    uint32_t feature;
    unsigned bytes;
    bool store, align;
    unsigned how;                    /* placement of a load (L_*) or source of a store (S_*) */
};
enum { L_ZX, L_LOW, L_HIGH, L_DUP64, L_SLDUP, L_SHDUP, L_WORD, S_LOW, S_HIGH };
static bool simd_form(const struct xop *d, struct simd *s)
{
    unsigned p = d->rep == 0xf3 ? 2u : d->rep == 0xf2 ? 3u : d->o16 ? 1u : 0u, o = d->op & 0xffu;
    *s = (struct simd){K_SSE, CPU_SSE, 16, false, false, L_ZX};
    if (d->op < 0x100) return false;
    switch (o) {
    case 0x10: case 0x11:
        s->store = o == 0x11;
        if (p == 1u) s->feature = CPU_SSE2;
        else if (p == 2u) { s->bytes = 4; s->how = s->store ? S_LOW : L_ZX; }
        else if (p == 3u) { s->feature = CPU_SSE2; s->bytes = 8; s->how = s->store ? S_LOW : L_ZX; }
        return true;
    case 0x12: case 0x16:
        if (p <= 1u) { s->feature = p ? CPU_SSE2 : CPU_SSE; s->bytes = 8; s->how = o == 0x12 ? L_LOW : L_HIGH; return true; }
        s->feature = CPU_SSE3;
        if (p == 2u) { s->how = o == 0x12 ? L_SLDUP : L_SHDUP; return true; }
        if (o == 0x12) { s->bytes = 8; s->how = L_DUP64; return true; }
        return false;
    case 0x13: case 0x17:
        if (p > 1u) return false;
        s->feature = p ? CPU_SSE2 : CPU_SSE; s->bytes = 8; s->store = true; s->how = o == 0x13 ? S_LOW : S_HIGH;
        return true;
    case 0x28: case 0x29: case 0x2b:
        if (p > 1u) return false;
        s->feature = p ? CPU_SSE2 : CPU_SSE; s->store = o != 0x28; s->align = true;
        return true;
    case 0x6e: case 0x7e:
        if (p == 2u && o == 0x7e) { s->feature = CPU_SSE2; s->bytes = 8; return true; }   /* MOVQ xmm, m64 */
        if (p > 1u) return false;
        s->kind = p ? K_SSE : K_MMX; s->feature = p ? CPU_SSE2 : CPU_MMX; s->bytes = 4;
        s->store = o == 0x7e; s->how = s->store ? S_LOW : L_ZX;
        return true;
    case 0x6f: case 0x7f:
        s->store = o == 0x7f;
        if (p == 0u) { s->kind = K_MMX; s->feature = CPU_MMX; s->bytes = 8; s->how = s->store ? S_LOW : L_ZX; return true; }
        if (p == 3u) return false;
        s->feature = CPU_SSE2; s->align = p == 1u;
        return true;
    case 0xd6:
        if (p != 1u) return false;
        s->feature = CPU_SSE2; s->bytes = 8; s->store = true; s->how = S_LOW;
        return true;
    case 0xe7:
        if (p > 1u) return false;
        s->store = true;
        if (p == 0u) { s->kind = K_MMX; s->feature = CPU_MMXEXT; s->bytes = 8; s->how = S_LOW; }
        else { s->feature = CPU_SSE2; s->align = true; }
        return true;
    case 0xf0:
        if (p != 3u) return false;
        s->feature = CPU_SSE3;
        return true;
    case 0xc4:
        if (p > 1u) return false;
        s->kind = p ? K_SSE : K_MMX; s->feature = p ? CPU_SSE2 : CPU_MMXEXT; s->bytes = 2; s->how = L_WORD;
        return true;
    default:
        return false;
    }
}
__attribute__((noinline)) static int simd_move(struct run *x, struct trap_frame *tf, const struct xop *d, const struct simd *s)
{
    if (!(cpu_features() & s->feature)) return raise(tf, 6, 0);
    if (s->kind == K_SSE && !(arch_user_simd() & 1u)) return raise(tf, 6, 0);
    uint32_t off = ea(d, tf, 0), linear;
    if (!linear_of(tf, d->eseg, off, s->bytes, d->a16, &linear)) return X_FAULT;
    if (s->align && (linear & 15u)) return raise(tf, 13, 0);
    struct fpimg f;
    uint8_t m[16] = {0};
    if (!s->store && operand_bytes(x, linear, m, s->bytes, 0, s->bytes <= 4u)) return X_FAULT;
    f.fx = arch_user_fpu_export(f.b);
    if (s->kind == K_SSE && !f.fx) return raise(tf, 6, 0);
    if (s->kind == K_MMX) {
        if (fp_pending(&f)) return raise(tf, 16, 0);
        mmx_enter(&f);
    }
    unsigned r = d->reg;
    uint8_t v[16];
    if (s->kind == K_MMX) mm_get(&f, r, v);
    else copy(v, xmm(&f, r), 16);
    if (s->store) {
        if (operand_bytes(x, linear, v + (s->how == S_HIGH ? 8u : 0u), s->bytes, 1, s->bytes <= 4u)) return X_FAULT;
        if (s->kind == K_MMX) arch_user_fpu_import(f.b);    /* the MMX transition */
        return X_DONE;
    }
    unsigned width = s->kind == K_MMX ? 8u : 16u;
    switch (s->how) {
    case L_ZX: for (unsigned i = 0; i < width; i++) v[i] = i < s->bytes ? m[i] : 0; break;
    case L_LOW: copy(v, m, 8); break;
    case L_HIGH: copy(v + 8, m, 8); break;
    case L_DUP64: copy(v, m, 8); copy(v + 8, m, 8); break;
    case L_SLDUP: copy(v, m, 4); copy(v + 4, m, 4); copy(v + 8, m + 8, 4); copy(v + 12, m + 8, 4); break;
    case L_SHDUP: copy(v, m + 4, 4); copy(v + 4, m + 4, 4); copy(v + 8, m + 12, 4); copy(v + 12, m + 12, 4); break;
    case L_WORD: {
        if (d->imm >= d->len) return X_REFUSE;
        unsigned word = d->c[d->imm] & (s->kind == K_MMX ? 3u : 7u);
        copy(v + 2u * word, m, 2);
        break;
    }
    default: return X_REFUSE;
    }
    if (s->kind == K_MMX) mm_set(&f, r, v);
    else copy(xmm(&f, r), v, 16);
    arch_user_fpu_import(f.b);
    return X_DONE;
}
/* MASKMOVQ/MASKMOVDQU (0F F7, register form): the bytes of `reg` whose mask
 * byte (`rm`) has bit 7 set, to DS:EDI (SDM Vol. 2 MASKMOVQ). */
__attribute__((noinline)) static int maskmov(struct run *x, struct trap_frame *tf, const struct xop *d)
{
    bool sse = d->o16;
    if (d->rep || !(cpu_features() & (sse ? CPU_SSE2 : CPU_MMXEXT))) return raise(tf, 6, 0);
    if (sse && !(arch_user_simd() & 1u)) return raise(tf, 6, 0);
    struct fpimg f;
    f.fx = arch_user_fpu_export(f.b);
    if (sse && !f.fx) return raise(tf, 6, 0);
    uint8_t v[16], k[16];
    unsigned n = sse ? 16u : 8u;
    if (!sse) {
        if (fp_pending(&f)) return raise(tf, 16, 0);
        mmx_enter(&f);
        mm_get(&f, d->reg, v);
        mm_get(&f, d->rm, k);
    } else {
        copy(v, xmm(&f, d->reg), 16);
        copy(k, xmm(&f, d->rm), 16);
    }
    uint32_t off = d->a16 ? tf->edi & 0xffffu : tf->edi, linear;
    unsigned s = d->seg >= 0 ? (unsigned)d->seg : CVX_DS;
    if (!linear_of(tf, s, off, n, d->a16, &linear)) return X_FAULT;
    for (unsigned i = 0; i < n;) {
        if (!(k[i] & 0x80u)) { i++; continue; }
        unsigned e = i;
        while (e < n && (k[e] & 0x80u) && (e == i || ((linear + e) & 3u))) e++;
        if (operand_bytes(x, linear + i, v + i, e - i, 1, false)) return X_FAULT;
        i = e;
    }
    if (!sse) arch_user_fpu_import(f.b);
    return X_DONE;
}
/* FXSAVE/FXRSTOR/LDMXCSR/STMXCSR/CLFLUSH (0F AE memory forms). */
__attribute__((noinline)) static int group_ae(struct run *x, struct trap_frame *tf, const struct xop *d)
{
    uint32_t features = cpu_features(), off = ea(d, tf, 0), linear;
    unsigned os = arch_user_simd();
    if (d->rep || d->o16) return X_REFUSE;
    if (d->reg == 7u) {                     /* CLFLUSH: no data access */
        if (!(features & CPU_CLFSH)) return raise(tf, 6, 0);
        return linear_of(tf, d->eseg, off, 1, d->a16, &linear) ? X_DONE : X_FAULT;
    }
    if (d->reg > 3u) return X_REFUSE;
    if (d->reg <= 1u ? !(features & CPU_FXSR) : (!(features & CPU_SSE) || !(os & 1u))) return raise(tf, 6, 0);
    struct fpimg f;
    f.fx = arch_user_fpu_export(f.b);
    if (!f.fx) return raise(tf, 6, 0);
    if (d->reg == 2u || d->reg == 3u) {
        if (!linear_of(tf, d->eseg, off, 4, d->a16, &linear)) return X_FAULT;
        if (d->reg == 3u) return operand_bytes(x, linear, f.b + 24, 4, 1, true) ? X_FAULT : X_DONE;
        uint8_t m[4];
        if (operand_bytes(x, linear, m, 4, 0, true)) return X_FAULT;
        if (get(m, 4) & ~arch_user_mxcsr_mask()) return raise(tf, 13, 0);
        copy(f.b + 24, m, 4);
        arch_user_fpu_import(f.b);
        return X_DONE;
    }
    /* In protected mode FXSAVE/FXRSTOR use bytes 0-287 (the x87 and MMX
     * state, MXCSR and XMM0-7); without CR4.OSFXSR, MXCSR and XMM are not
     * saved or restored (SDM Vol. 2A FXSAVE, Table 3-53). */
    if (!linear_of(tf, d->eseg, off, 288, d->a16, &linear)) return X_FAULT;
    if (linear & 15u) return raise(tf, 13, 0);
    if (d->reg == 0u) {
        if (os & 1u) return operand_bytes(x, linear, f.b, 288, 1, false) ? X_FAULT : X_DONE;
        if (operand_bytes(x, linear, f.b, 24, 1, false) || operand_bytes(x, linear + 32u, f.b + 32, 128, 1, false))
            return X_FAULT;
        return X_DONE;
    }
    uint8_t m[288];
    if (operand_bytes(x, linear, m, 288, 0, false)) return X_FAULT;
    if ((os & 1u) && (get(m + 24, 4) & ~arch_user_mxcsr_mask())) return raise(tf, 13, 0);
    copy(f.b, m, 24);
    copy(f.b + 32, m + 32, 128);
    if (os & 1u) { copy(f.b + 24, m + 24, 4); copy(f.b + 160, m + 160, 128); }
    arch_user_fpu_import(f.b);
    return X_DONE;
}
/* A segment register load (MOV Sreg, LDS/LES/LSS/LFS/LGS): SDM Vol. 2 MOV,
 * "Operation" for protected mode. */
static int load_segment(struct trap_frame *tf, unsigned s, uint16_t sel)
{
    uint32_t base, limit;
    uint8_t type = 0;
    if (!(sel & 0xfffcu)) {
        if (s == CVX_SS) return raise(tf, 13, 0);
    } else {
        bool ok = arch_user_segment(sel, &base, &limit, &type) == 0;
        bool data = ok && !(type & 8u), code = ok && (type & 8u);
        if (s == CVX_SS ? !(data && (type & 2u)) : !(data || (code && (type & 2u))))
            return raise(tf, 13, sel & 0xfffcu);
    }
    switch (s) {
    case CVX_ES: tf->es = sel; break;
    case CVX_SS: tf->user_ss = sel; break;
    case CVX_DS: tf->ds = sel; break;
    case CVX_FS: tf->fs = sel; break;
    default: tf->gs = sel; break;
    }
    return X_DONE;
}
static uint32_t stack_linear(const struct trap_frame *tf, uint32_t esp, unsigned n, bool *ok)
{
    uint32_t base, limit;
    *ok = !segment((uint16_t)tf->user_ss, &base, &limit) && esp <= limit && n - 1u <= limit - esp &&
          base + esp <= USER_TOP - n;
    return base + esp;
}
static unsigned popcount(uint32_t v)
{
    unsigned c = 0;
    while (v) { v &= v - 1u; c++; }
    return c;
}
/* The integer instructions the emulator does not implement. */
__attribute__((noinline)) static int integer(struct run *x, struct trap_frame *tf, const struct xop *d)
{
    unsigned op = d->op, n = d->o16 ? 2u : 4u;
    uint32_t features = cpu_features(), off = ea(d, tf, 0), v = 0, src;
    uint8_t b[8] = {0};
    if (op >= 0x140 && op <= 0x14f) {                              /* CMOVcc */
        if (d->rep || !(features & CPU_CMOV)) return d->rep ? X_REFUSE : raise(tf, 6, 0);
        if (mem(x, tf, d, off, b, n, 0)) return X_FAULT;
        if (condition(tf->eflags, op & 15u)) reg_set(tf, d->reg, n, get(b, n));
        return X_DONE;
    }
    switch (op) {
    case 0x1a3: case 0x1ab: case 0x1b3: case 0x1ba: case 0x1bb: {  /* BT, BTS, BTR, BTC */
        unsigned kind, bit;
        if (d->rep) return X_REFUSE;
        if (op == 0x1ba) {
            if (d->reg < 4u || d->imm >= d->len) return X_REFUSE;
            kind = d->reg - 4u;
            bit = d->c[d->imm] & (8u * n - 1u);
        } else {
            kind = op == 0x1a3 ? 0u : op == 0x1ab ? 1u : op == 0x1b3 ? 2u : 3u;
            int32_t index = n == 2u ? (int16_t)reg_get(tf, d->reg, 2) : (int32_t)reg_get(tf, d->reg, 4);
            int32_t unit = index >> (n == 2u ? 4 : 5);                 /* floor division */
            off += (uint32_t)unit * n;
            if (d->a16) off &= 0xffffu;
            bit = (uint32_t)index & (8u * n - 1u);
        }
        if (mem(x, tf, d, off, b, n, 0)) return X_FAULT;
        v = get(b, n);
        uint32_t m = 1u << bit;
        flags_set(tf, F_CF, (v & m) ? F_CF : 0u);
        if (!kind) return X_DONE;
        v = kind == 1u ? v | m : kind == 2u ? v & ~m : v ^ m;
        put(b, v, n);
        return mem(x, tf, d, off, b, n, 1) ? X_FAULT : X_DONE;
    }
    case 0x1a4: case 0x1a5: case 0x1ac: case 0x1ad: {              /* SHLD, SHRD */
        if (d->rep) return X_REFUSE;
        unsigned count = (op & 1u) ? tf->ecx & 0xffu : (d->imm < d->len ? d->c[d->imm] : 0u);
        count &= 31u;
        if (mem(x, tf, d, off, b, n, 0)) return X_FAULT;
        if (!count) return X_DONE;
        uint32_t dest = get(b, n), s2 = reg_get(tf, d->reg, n), bits = 8u * n, r, cf;
        uint64_t wide;
        if (op <= 0x1a5) {                                         /* SHLD: dest:src shifted left */
            wide = ((uint64_t)dest << bits | s2) << count;
            r = (uint32_t)(wide >> bits) & mask_of(n);
            cf = count <= bits ? (dest >> (bits - count)) & 1u : 0u;
            if (n == 2u && count > 16u) {
                /* the result is undefined for 16-bit counts above 16 */
                wide = ((uint64_t)dest << 32 | (uint64_t)s2 << 16 | dest) << count;
                r = (uint32_t)(wide >> 32) & 0xffffu;
                cf = (uint32_t)(wide >> 48) & 1u;
            }
        } else {                                                   /* SHRD: src:dest shifted right */
            wide = ((uint64_t)s2 << bits | dest) >> count;
            r = (uint32_t)wide & mask_of(n);
            cf = (uint32_t)(((uint64_t)s2 << bits | dest) >> (count - 1u)) & 1u;
            if (n == 2u && count > 16u) {
                uint64_t w = (uint64_t)dest << 32 | (uint64_t)s2 << 16 | dest;
                r = (uint32_t)(w >> count) & 0xffffu;
                cf = (uint32_t)(w >> (count - 1u)) & 1u;
            }
        }
        uint32_t f = szp(r, n) | (cf ? F_CF : 0u);
        if (((r ^ dest) & sign_of(n))) f |= F_OF;
        flags_set(tf, F_CF | F_PF | F_ZF | F_SF | (count == 1u ? F_OF : 0u), f);
        put(b, r, n);
        return mem(x, tf, d, off, b, n, 1) ? X_FAULT : X_DONE;
    }
    case 0x1b0: case 0x1b1: {                                      /* CMPXCHG */
        if (d->rep) return X_REFUSE;
        if (op == 0x1b0) n = 1;
        if (mem(x, tf, d, off, b, n, 0)) return X_FAULT;
        uint32_t dest = get(b, n), acc = reg_get(tf, 0, n);
        flags_set(tf, EFLAGS_ARITH, sub_flags(acc, dest, n));
        /* The destination is written in both cases (SDM Vol. 2A CMPXCHG). */
        if (acc == dest) put(b, reg_get(tf, d->reg, n), n);
        if (mem(x, tf, d, off, b, n, 1)) return X_FAULT;
        if (acc != dest) reg_set(tf, 0, n, dest);
        return X_DONE;
    }
    case 0x1c7: {                                                  /* CMPXCHG8B */
        if (d->rep || d->reg != 1u) return X_REFUSE;
        if (!(features & CPU_CX8)) return raise(tf, 6, 0);
        if (mem(x, tf, d, off, b, 8, 0)) return X_FAULT;
        uint32_t lo = get(b, 4), hi = get(b + 4, 4);
        bool equal = lo == tf->eax && hi == tf->edx;
        if (equal) { put(b, tf->ebx, 4); put(b + 4, tf->ecx, 4); }
        if (mem(x, tf, d, off, b, 8, 1)) return X_FAULT;
        if (!equal) { tf->eax = lo; tf->edx = hi; }
        flags_set(tf, F_ZF, equal ? F_ZF : 0u);
        return X_DONE;
    }
    case 0x1c0: case 0x1c1: {                                      /* XADD */
        if (d->rep) return X_REFUSE;
        if (op == 0x1c0) n = 1;
        if (mem(x, tf, d, off, b, n, 0)) return X_FAULT;
        uint32_t dest = get(b, n);
        src = reg_get(tf, d->reg, n);
        put(b, dest + src, n);
        if (mem(x, tf, d, off, b, n, 1)) return X_FAULT;
        flags_set(tf, EFLAGS_ARITH, add_flags(dest, src, n));
        reg_set(tf, d->reg, n, dest);
        return X_DONE;
    }
    case 0x1b8: case 0x1bc: case 0x1bd: {                          /* POPCNT, BSF/TZCNT, BSR/LZCNT */
        bool counts = d->rep == 0xf3 &&
                      (op == 0x1b8 ? (features & CPU_POPCNT) : op == 0x1bc ? (features & CPU_BMI1) : (features & CPU_ABM));
        if (op == 0x1b8 && !counts) return d->rep == 0xf3 ? raise(tf, 6, 0) : X_REFUSE;
        if (d->rep == 0xf2) return X_REFUSE;
        if (mem(x, tf, d, off, b, n, 0)) return X_FAULT;
        src = get(b, n);
        if (op == 0x1b8) {
            v = popcount(src);
            reg_set(tf, d->reg, n, v);
            flags_set(tf, EFLAGS_ARITH, src ? 0u : F_ZF);
        } else if (counts) {
            v = 0;
            if (op == 0x1bc) while (v < 8u * n && !((src >> v) & 1u)) v++;
            else while (v < 8u * n && !((src >> (8u * n - 1u - v)) & 1u)) v++;
            reg_set(tf, d->reg, n, v);
            flags_set(tf, F_CF | F_ZF, (src ? 0u : F_CF) | (v ? 0u : F_ZF));
        } else if (!src) flags_set(tf, F_ZF, F_ZF);                /* destination unchanged */
        else {
            v = 0;
            if (op == 0x1bc) while (!((src >> v) & 1u)) v++;
            else { v = 8u * n - 1u; while (!((src >> v) & 1u)) v--; }
            reg_set(tf, d->reg, n, v);
            flags_set(tf, F_ZF, 0u);
        }
        return X_DONE;
    }
    case 0x1c3:                                                    /* MOVNTI */
        if (d->rep || d->o16) return X_REFUSE;
        if (!(features & CPU_SSE2)) return raise(tf, 6, 0);
        put(b, reg_get(tf, d->reg, 4), 4);
        return mem(x, tf, d, off, b, 4, 1) ? X_FAULT : X_DONE;
    case 0x100: case 0x101: {                                      /* SLDT/STR, SGDT/SIDT/SMSW */
        unsigned which;
        if (op == 0x100 && d->reg <= 1u) which = d->reg;
        else if (op == 0x101 && d->reg <= 1u) which = 2u + d->reg;
        else if (op == 0x101 && d->reg == 4u) which = 4;
        else return X_REFUSE;
        unsigned k = which == 2u || which == 3u ? 6u : 2u;
        if (!arch_user_system(which, d->o16, b)) return raise(tf, 13, 0);
        return mem(x, tf, d, off, b, k, 1) ? X_FAULT : X_DONE;
    }
    case 0x1b2: case 0x1b4: case 0x1b5: case 0xc4: case 0xc5: {    /* LSS, LFS, LGS, LES, LDS */
        if (mem(x, tf, d, off, b, n + 2u, 0)) return X_FAULT;
        unsigned s = op == 0x1b2 ? CVX_SS : op == 0x1b4 ? CVX_FS : op == 0x1b5 ? CVX_GS : op == 0xc4 ? CVX_ES : CVX_DS;
        int e = load_segment(tf, s, (uint16_t)get(b + n, 2));
        if (e != X_DONE) return e;
        reg_set(tf, d->reg, n, get(b, n));
        return X_DONE;
    }
    case 0x8e: {                                                   /* MOV Sreg, m16 */
        static const int8_t sreg[8] = {CVX_ES, -1, CVX_SS, CVX_DS, CVX_FS, CVX_GS, -1, -1};
        if (sreg[d->reg] < 0) return raise(tf, 6, 0);
        if (mem(x, tf, d, off, b, 2, 0)) return X_FAULT;
        return load_segment(tf, (unsigned)sreg[d->reg], (uint16_t)get(b, 2));
    }
    case 0x62: {                                                   /* BOUND */
        if (mem(x, tf, d, off, b, 2u * n, 0)) return X_FAULT;
        int32_t lo = n == 2u ? (int16_t)get(b, 2) : (int32_t)get(b, 4);
        int32_t hi = n == 2u ? (int16_t)get(b + 2, 2) : (int32_t)get(b + 4, 4);
        int32_t i = n == 2u ? (int16_t)reg_get(tf, d->reg, 2) : (int32_t)reg_get(tf, d->reg, 4);
        return i < lo || i > hi ? raise(tf, 5, 0) : X_DONE;
    }
    case 0x8f: {                                                   /* POP r/m */
        bool ok;
        if (d->reg) return X_REFUSE;
        uint32_t sp = stack_linear(tf, tf->user_esp, n, &ok);
        if (!ok || ua_user_read(x->u, b, sp, n)) return X_FAULT;
        if (mem(x, tf, d, ea(d, tf, n), b, n, 1)) return X_FAULT;
        tf->user_esp += n;
        return X_DONE;
    }
    case 0xff: {                                                   /* CALL, JMP, PUSH r/m */
        bool ok;
        if (d->reg != 2u && d->reg != 4u && d->reg != 6u) return X_REFUSE;
        if (mem(x, tf, d, off, b, n, 0)) return X_FAULT;
        v = get(b, n);
        uint32_t next = tf->eip + d->len;
        if (d->reg != 6u) {
            uint32_t cs_base, cs_limit;
            if (segment((uint16_t)tf->cs, &cs_base, &cs_limit) || v > cs_limit) return raise(tf, 13, 0);
            if (d->reg == 4u) { tf->eip = v; return X_DONE; }
            put(b, next, n);
        }
        uint32_t sp = stack_linear(tf, tf->user_esp - n, n, &ok);
        if (!ok || ua_user_write(x->u, sp, b, n)) return X_FAULT;
        tf->user_esp -= n;
        if (d->reg == 2u) tf->eip = v;
        return X_DONE;
    }
    default:
        return X_REFUSE;
    }
}
/* LOCK is valid only on these read-modify-write forms with a memory
 * destination (SDM Vol. 2A LOCK); anything else raises #UD. */
static bool lockable(const struct xop *d)
{
    unsigned op = d->op;
    if (d->mod == 3u) return false;
    if (op < 0x40) return (op & 7u) <= 1u && (op >> 3) != 7u;
    if (op >= 0x80 && op <= 0x83) return d->reg != 7u;
    if (op == 0x86 || op == 0x87) return true;
    if (op == 0xf6 || op == 0xf7) return d->reg == 2u || d->reg == 3u;
    if (op == 0xfe || op == 0xff) return d->reg <= 1u;
    if (op == 0x1ab || op == 0x1b3 || op == 0x1bb || op == 0x1b0 || op == 0x1b1 || op == 0x1c0 || op == 0x1c1) return true;
    if (op == 0x1ba) return d->reg >= 5u;
    return op == 0x1c7 && d->reg == 1u;
}
/* One instruction the emulator refused, if one of the executors above
 * implements it and its memory operand touches the window. */
static int extended(struct run *x, struct trap_frame *tf, bool first)
{
    struct xop d = {.seg = -1};
    uint8_t b;
    for (;;) {
        if (!fetch(x, tf, &d, &b)) return X_REFUSE;
        switch (b) {
        case 0x26: d.seg = CVX_ES; continue;
        case 0x2e: d.seg = CVX_CS; continue;
        case 0x36: d.seg = CVX_SS; continue;
        case 0x3e: d.seg = CVX_DS; continue;
        case 0x64: d.seg = CVX_FS; continue;
        case 0x65: d.seg = CVX_GS; continue;
        case 0x66: d.o16 = true; continue;
        case 0x67: d.a16 = true; continue;
        case 0xf0: d.lock = true; continue;
        case 0xf2: case 0xf3: d.rep = b; continue;
        default: break;
        }
        break;
    }
    unsigned prefixes = d.len - 1u;
    d.op = b;
    if (b == 0x0f) {
        if (!fetch(x, tf, &d, &b)) return X_REFUSE;
        d.op = 0x100u | b;
        if (b == 0x0f || b == 0x38 || b == 0x3a) return X_REFUSE;    /* 3DNow!, SSSE3 and later: not executed */
    } else if (!(b == 0x62 || b == 0x8e || b == 0x8f || b == 0xc4 || b == 0xc5 || b == 0xff || (b >= 0xd8 && b <= 0xdf) ||
                 (d.lock && (b < 0x40 || (b >= 0x80 && b <= 0x87) || b == 0xf6 || b == 0xf7 || b == 0xfe))))
        return X_REFUSE;
    if (!decode_modrm(x, tf, &d)) return X_REFUSE;
    bool reg_form = d.mod == 3u;
    if (d.op == 0x1f7 && reg_form) {
        /* MASKMOVQ/MASKMOVDQU: the implicit destination DS:EDI */
        uint32_t edi = d.a16 ? tf->edi & 0xffffu : tf->edi, linear;
        unsigned s = d.seg >= 0 ? (unsigned)d.seg : CVX_DS;
        if (d.lock) return raise(tf, 6, 0);
        if (!linear_of(tf, s, edi, d.o16 ? 16u : 8u, d.a16, &linear)) return X_REFUSE;
        if (!(linear - x->w->base < x->w->bytes || (linear < x->w->base && linear + (d.o16 ? 16u : 8u) > x->w->base)))
            return X_REFUSE;
        int e = maskmov(x, tf, &d);
        if (e == X_DONE) tf->eip += d.len;
        return e;
    }
    if (reg_form) return X_REFUSE;
    /* immediates after the memory operand */
    unsigned imm = 0;
    if (d.op == 0x1a4 || d.op == 0x1ac || d.op == 0x1ba || d.op == 0x1c4 || d.op == 0x80 || d.op == 0x82 || d.op == 0x83)
        imm = 1;
    else if (d.op == 0x81) imm = d.o16 ? 2u : 4u;
    else if ((d.op == 0xf6 || d.op == 0xf7) && d.reg < 2u) imm = d.op == 0xf6 ? 1u : d.o16 ? 2u : 4u;
    if (!fetch_n(x, tf, &d, imm)) return X_REFUSE;
    /* the operand must touch the window (the emulator handles the rest) */
    uint32_t probe;
    if (!linear_of(tf, d.eseg, ea(&d, tf, d.op == 0x8f ? (d.o16 ? 2u : 4u) : 0u), 1, d.a16, &probe)) return X_REFUSE;
    uint32_t span = d.op == 0x1ae ? 512u : 128u;
    if (!(inside(x, probe) || (probe < x->w->base && probe + span > x->w->base))) {
        if (!first) return X_REFUSE;
    }
    if (d.lock) {
        if (!lockable(&d)) return raise(tf, 6, 0);
        if (d.op < 0x100) {
            /* the emulator executes the same bytes without LOCK */
            uint8_t code[15];
            unsigned n = 0;
            for (unsigned i = 0; i < d.len; i++) if (i >= prefixes || d.c[i] != 0xf0) code[n++] = d.c[i];
            struct run y = *x;
            y.code = code; y.code_at = tf->eip; y.code_len = n;
            cvx_bus bus = {.read = bus_read, .write = bus_write, .fetch = bus_fetch, .context = &y,
                           .segment_base = bus_base, .validate = bus_validate, .operand = bus_operand};
            cvx_cpu c;
            cvx_result res = {0};
            load(&c, tf);
            int status = cvx_execute(&c, &bus, 1, &res);
            x->window_ops += y.window_ops;
            if (y.error && !x->error) x->error = y.error;
            if (status != CVX_DONE) return status == CVX_UNSUPPORTED ? X_REFUSE : X_FAULT;
            store(tf, &c, false);
            tf->eip += d.len;
            return X_DONE;
        }
    }
    int e;
    if (d.op >= 0xd8 && d.op <= 0xdf) {
        if (d.rep) return X_REFUSE;
        e = x87(x, tf, &d);
    } else if (d.op == 0x1ae) e = group_ae(x, tf, &d);
    else {
        struct simd s;
        e = simd_form(&d, &s) ? simd_move(x, tf, &d, &s) : integer(x, tf, &d);
    }
    if (e == X_DONE && !(d.op == 0xff && (d.reg == 2u || d.reg == 4u))) tf->eip += d.len;
    return e;
}

bool user_trap_execute(const struct uaddr *u, struct trap_frame *tf, uint32_t address,
                       const struct user_trap_window *w, struct user_trap_result *r)
{
    struct user_trap_result none;
    if (!r) r = &none;
    *r = (struct user_trap_result){0};
    if (!u || !tf || !w || !w->operand || !w->bytes || w->base + w->bytes < w->base || address - w->base >= w->bytes ||
        (tf->cs & 3u) != 3u || (tf->eflags & 0x20000u)) return false;
    uint32_t base, limit;
    if (segment((uint16_t)tf->cs, &base, &limit) || base) return false;      /* flat 32-bit code only */
    struct run x = {u, w, r, 0, 0, NULL, 0, 0};
    const cvx_bus bus = {.read = bus_read, .write = bus_write, .fetch = bus_fetch, .context = &x,
                         .segment_base = bus_base, .validate = bus_validate, .operand = bus_operand};
    unsigned idle = 0;
    for (uint32_t n = 0; n < USER_TRAP_BURST; n++) {
        cvx_cpu c;
        cvx_result res = {0};
        load(&c, tf);
        x.window_ops = 0;
        int status = cvx_execute(&c, &bus, USER_TRAP_ELEMENTS, &res);
        r->status = status;
        if (status == CVX_DONE) {
            store(tf, &c, true);
            r->instructions++;
            r->operands += x.window_ops;
        } else if (status == CVX_PARTIAL) {
            store(tf, &c, false);              /* EIP stays: the REP resumes natively */
            r->elements += res.elements;
            r->operands += x.window_ops;
            return true;
        } else if (status == CVX_UNSUPPORTED) {
            struct trap_frame t = *tf;
            int e = extended(&x, &t, n == 0);
            if (x.error && !r->error) r->error = x.error;
            if (e == X_DONE) {
                *tf = t;
                r->instructions++;
                r->extended++;
                r->operands += x.window_ops;
            } else if (e == X_RAISE && n == 0) {
                /* the exception the instruction raised, at the instruction */
                tf->vector = t.vector;
                tf->err = t.err;
                return false;
            } else return r->instructions != 0;
        } else {
            if (status == CVX_DIVIDE_ERROR && n == 0) {
                tf->vector = 0;
                tf->err = 0;
                return false;
            }
            /* Count/index registers of the string elements already retired
             * (cvx_execute advances them after each element; EIP stays).
             * Only the first instruction can report its fault. */
            if (status == CVX_BUS_FAULT && res.elements && string_opcode(&res)) {
                store(tf, &c, false);
                r->elements += res.elements;
                r->operands += x.window_ops;
            }
            if (x.error && !r->error) r->error = x.error;
            return r->instructions != 0;
        }
        if (x.error && !r->error) r->error = x.error;
        if (tf->eflags & F_TF) {
            /* The single step the processor would have taken: #DB after the
             * instruction (SDM Vol. 3A 18.3.1.4). */
            tf->vector = 1;
            tf->err = 0;
            return false;
        }
        if (x.window_ops) idle = 0;
        else if (++idle >= USER_TRAP_IDLE) break;
    }
    return r->instructions != 0;
}
