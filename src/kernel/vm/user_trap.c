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
#define F_RF 0x10000u
#define F_AC 0x40000u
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
    /* fx-tdfxfin Part 12: alignment checks (CR0.AM, EFLAGS.AC, CPL3) and
     * the thread's enabled data breakpoints (DR7, DR0-DR3) with the B bits
     * the accesses of the current instruction hit. */
    bool ac, misaligned;
    uint32_t dr7, dr[4], hits;
    /* fx-tdfxfin Part 13 (review r1 findings 3, 6, 8c). `left`: the window
     * operands the call may still make (USER_TRAP_ELEMENTS at the fault).
     * `budget`: an operand beyond `left` stops the instruction unretired
     * (`spent`, no error), and the processor executes it natively later;
     * set for the emulator's instructions (one string element makes at
     * most four operands, so the fault's own instruction always retires an
     * element) and for every instruction after the first. `burst`: an
     * instruction after the first, which never stores to ordinary memory
     * (it is executed natively instead, so a store the processor would
     * fault on writes nothing). `fault`/`fault_at`/`fault_err`: the first
     * ordinary access of the instruction that failed (1 load, 2 store),
     * the page fault the processor reports for it. Part 14 (review r2
     * finding 2): `scratch_at`, a page of the single-step scratch that
     * could not be written (not resident under the board's lock). */
    uint32_t left;
    bool budget, burst, spent;
    uint8_t fault;
    uint32_t fault_at, fault_err;
    uint32_t scratch_at;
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
/* Intel SDM Vol. 3B 18.2.4/18.2.5: an enabled breakpoint whose R/W field is
 * 01 (data writes) or 11 (data reads or writes) matches an access touching
 * any byte of its LEN-aligned range (LEN 00: 1 byte, 01: 2, 11: 4, 10: 8). */
static uint32_t breakpoints(uint32_t dr7, const uint32_t dr[4], uint32_t linear, unsigned n, bool store)
{
    uint32_t hits = 0;
    for (unsigned i = 0; i < 4u && n; i++) {
        unsigned rw = (dr7 >> (16u + 4u * i)) & 3u, len = (dr7 >> (18u + 4u * i)) & 3u;
        if (!(dr7 & (3u << (2u * i))) || (rw != 3u && (rw != 1u || !store))) continue;
        uint32_t bytes = len == 0u ? 1u : len == 1u ? 2u : len == 2u ? 8u : 4u, low = dr[i] & ~(bytes - 1u);
        if (linear - low < bytes || low - linear < n) hits |= 1u << i;
    }
    return hits;
}
static void note(struct run *x, uint32_t linear, unsigned n, bool store)
{
    if (x->dr7) x->hits |= breakpoints(x->dr7, x->dr, linear, n, store);
}
static int window(struct run *x, uint32_t linear, unsigned bytes, int store, uint32_t *value)
{
    if (x->budget && x->window_ops >= x->left) { x->spent = true; return -1; }
    note(x, linear, bytes, store != 0);
    int e = x->w->operand(x->w->ctx, linear - x->w->base, bytes, store != 0, value);
    if (e) { if (!x->error) x->error = e; return -1; }
    x->window_ops++;
    return 0;
}
/* The page-fault error code of a user access at `at` that failed: user,
 * write, and present for a store to a resident page (ua_user_read_resident:
 * a write to read-only or copy-on-write memory already paged in is a
 * protection violation; a page not yet paged in, unmapped, PROT_NONE or a
 * guard page is not present, Intel SDM Vol. 3A 4.7). */
static uint32_t fault_code(const struct run *x, uint32_t at, bool store)
{
    uint8_t probe;
    return 4u | (store ? 2u : 0u) | (store && !ua_user_read_resident(x->u, &probe, at, 1u) ? 1u : 0u);
}
/* The first ordinary access of the instruction that failed, at `at` in
 * [linear, linear + n): the page fault the processor would report. */
static int refused(struct run *x, uint32_t linear, unsigned n, uint32_t at, bool store)
{
    if (!x->fault) {
        if (at - linear >= n) at = linear;
        x->fault = store ? 2u : 1u;
        x->fault_at = at;
        x->fault_err = fault_code(x, at, store);
    }
    return -1;
}
/* Part 13 (review r1 findings 6, 8c): ordinary memory [linear, linear + n),
 * one permission-checked transfer (all or nothing: transfer() checks the
 * whole range before it copies). A failure records the page fault the
 * processor would report. Part 14 (review r2 finding 2): at the byte the
 * transfer names (ua_user_read_at: the operand's first byte, or the first
 * byte of the later page that failed), never a guess from the extent
 * rights, so the page the kernel then resolves (user_trap_result.resolve)
 * is the one that failed. Part 15 (review r3 finding 2): a store is all
 * or nothing on resident pages too (ua_user_write_at makes every page
 * ready, ua_user_write_ready, before it copies), so a page-split store
 * whose later page is not resident writes nothing before the retry. A
 * store of a burst instruction is refused without an access. */
static int ordinary(struct run *x, uint32_t linear, void *b, unsigned n, bool store)
{
    if (!n) return 0;
    if (store && x->burst) { x->spent = true; return -1; }
    note(x, linear, n, store);
    uint32_t at = linear;
    if (!(store ? ua_user_write_at(x->u, linear, b, n, &at) : ua_user_read_at(x->u, b, linear, n, &at))) return 0;
    return refused(x, linear, n, at, store);
}
/* Part 15 (review r3 finding 2): ordinary bytes [linear, linear + n) of a
 * store are writable and resident now (ua_user_write_ready), without
 * writing them; else the fault is recorded as ordinary() records it. */
static int ready(struct run *x, uint32_t linear, unsigned n)
{
    uint32_t at = linear;
    if (!n || !ua_user_write_ready(x->u, linear, n, &at)) return 0;
    return refused(x, linear, n, at, true);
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
    return ordinary(x, linear, value, 1, false);
}
static int CVGA_CALL bus_write(void *c, uint32_t linear, uint8_t value)
{
    struct run *x = c;
    if (inside(x, linear)) {
        uint32_t v = value;
        return window(x, linear, 1, 1, &v);
    }
    return ordinary(x, linear, &value, 1, true);
}
static int CVGA_CALL bus_fetch(void *c, uint32_t linear, uint8_t *value)
{
    struct run *x = c;
    if (x->code && linear - x->code_at < x->code_len) { *value = x->code[linear - x->code_at]; return 0; }
    if (inside(x, linear)) return -1;
    return ua_user_read(x->u, value, linear, 1) ? -1 : 0;
}
/* The accesses window_bytes makes for [linear, linear + n). */
static unsigned pieces(uint32_t linear, unsigned n, bool whole)
{
    if (whole && (n == 1u || n == 2u || n == 4u)) return 1u;
    unsigned count = 0;
    while (n) {
        unsigned k = 4u - (linear & 3u);
        if (k > n) k = n;
        if (k == 3u) k = (linear & 1u) ? 1u : 2u;
        count++;
        linear += k; n -= k;
    }
    return count;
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
/* Part 15 (review r3 finding 2): the ordinary bytes a store to [linear,
 * linear + n) will write (the head below the window, the tail above it,
 * or the whole operand outside it) are writable and resident before any
 * byte of the store moves, checked head first (the lowest failing page is
 * the one named, as the processor's CR2). A store whose ordinary part must
 * first be resolved therefore makes no window access before the retry:
 * the board sees each store once (an LFB write through the pixel pipeline,
 * with blending or the depth/alpha test, is not idempotent). A burst
 * instruction stores to no ordinary memory (review r1 finding 6). */
static int store_ready(struct run *x, uint32_t linear, unsigned n)
{
    if (!n) return 0;
    if (linear > USER_TOP - n) return -1;
    uint32_t lo = x->w->base, hi = x->w->base + x->w->bytes;
    uint32_t a = linear < lo ? lo : linear, e = linear + n > hi ? hi : linear + n;
    unsigned head = a < e ? a - linear : n, tail = a < e ? linear + n - e : 0u;
    if (!head && !tail) return 0;
    if (x->burst) { x->spent = true; return -1; }
    return ready(x, linear, head) || ready(x, linear + n - tail, tail) ? -1 : 0;
}
/* Any operand [linear, linear + n). A load reads the bytes outside the
 * window first (user memory, permission checked), then the window part.
 * Part 13 (review r1 finding 6): a store checks that its ordinary part is
 * writable, makes the window part, then writes the ordinary part, so a
 * store the processor would fault on outside the window writes nothing;
 * Part 15 (review r3 finding 2): writable and resident (store_ready), so
 * the window part is made once. The window part's accesses fit the call's
 * budget or none is made. */
static int operand_bytes(struct run *x, uint32_t linear, uint8_t *b, unsigned n, int store, bool whole)
{
    if (!n) return 0;
    if (linear > USER_TOP - n) return -1;
    uint32_t lo = x->w->base, hi = x->w->base + x->w->bytes;
    uint32_t a = linear < lo ? lo : linear, e = linear + n > hi ? hi : linear + n;
    if (a >= e) return ordinary(x, linear, b, n, store != 0);
    bool one = whole && a == linear && e == linear + n;
    if (x->budget && x->window_ops + pieces(a, e - a, one) > x->left) { x->spent = true; return -1; }
    unsigned head = a - linear, tail = linear + n - e;
    uint8_t *t = b + (e - linear);
    if (store) {
        if (store_ready(x, linear, n)) return -1;
        if (window_bytes(x, a, b + head, e - a, store, one)) return -1;
        return ordinary(x, linear, b, head, true) || ordinary(x, e, t, tail, true) ? -1 : 0;
    }
    if (ordinary(x, linear, b, head, false) || ordinary(x, e, t, tail, false)) return -1;
    return window_bytes(x, a, b + head, e - a, store, one);
}
static int bus_operand(void *c, uint32_t linear, unsigned size, int write, uint32_t *value)
{
    struct run *x = c;
    /* Part 12: a word or doubleword operand on an unaligned address raises
     * #AC with alignment checks on (Intel SDM Vol. 3A 6.15, Table 6-7). The
     * faulting access itself passed (the processor checks it before the
     * page walk); the other operand of MOVS/CMPS may not. */
    if (x->ac && size > 1u && (linear & (size - 1u))) { x->misaligned = true; return -1; }
    uint32_t last = linear + size - 1u;
    if (last < linear) return 0;
    /* Part 13 (review r1 finding 6): an ordinary operand is one transfer
     * too, never the emulator's byte-wise stores. */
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
    CPU_ABM = 1u << 10, CPU_BMI1 = 1u << 11, CPU_CLFLUSHOPT = 1u << 12, CPU_CLWB = 1u << 13,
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
        if (r[1] & (1u << 23)) f |= CPU_CLFLUSHOPT;
        if (r[1] & (1u << 24)) f |= CPU_CLWB;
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
    /* Part 12: base + offset is 32-bit arithmetic, its carry discarded (the
     * processor wraps the linear address: glibc's %gs-relative TLS at
     * negative offsets relies on it) */
    *linear = base + offset;
    return *linear <= USER_TOP - n;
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
    /* Part 15 (review r3 finding 2, the same class): one instruction, one
     * store per run of selected bytes; every run's ordinary part is ready
     * before the first run reaches the window (pass 0), and the form runs
     * only as the fault's own instruction (no burst budget can stop it
     * between runs, review r4 finding 1), so a retry repeats no window
     * store */
    for (unsigned pass = 0; pass < 2u; pass++)
        for (unsigned i = 0; i < n;) {
            if (!(k[i] & 0x80u)) { i++; continue; }
            unsigned e = i;
            while (e < n && (k[e] & 0x80u) && (e == i || ((linear + e) & 3u))) e++;
            if (pass ? operand_bytes(x, linear + i, v + i, e - i, 1, false) : store_ready(x, linear + i, e - i))
                return X_FAULT;
            i = e;
        }
    if (!sse) arch_user_fpu_import(f.b);
    return X_DONE;
}
/* FXSAVE/FXRSTOR/LDMXCSR/STMXCSR/CLFLUSH (0F AE memory forms), CLWB and
 * CLFLUSHOPT (66 0F AE /6, /7), and the XSAVE family's #UD. */
__attribute__((noinline)) static int group_ae(struct run *x, struct trap_frame *tf, const struct xop *d)
{
    uint32_t features = cpu_features(), off = ea(d, tf, 0), linear;
    unsigned os = arch_user_simd();
    if (d->o16 && !d->rep && d->reg >= 6u) {        /* CLWB, CLFLUSHOPT: no data access */
        if (!(features & (d->reg == 6u ? CPU_CLWB : CPU_CLFLUSHOPT))) return raise(tf, 6, 0);
        return linear_of(tf, d->eseg, off, 1, d->a16, &linear) ? X_DONE : X_FAULT;
    }
    if (d->rep || d->o16) return X_REFUSE;
    if (d->reg == 7u) {                     /* CLFLUSH: no data access */
        if (!(features & CPU_CLFSH)) return raise(tf, 6, 0);
        return linear_of(tf, d->eseg, off, 1, d->a16, &linear) ? X_DONE : X_FAULT;
    }
    /* Part 12: XSAVE, XRSTOR, XSAVEOPT raise #UD while CR4.OSXSAVE is clear
     * (Intel SDM Vol. 2 XSAVE/XRSTOR/XSAVEOPT "Protected Mode Exceptions"),
     * before any memory access; CiukiOS never sets it (core/fpu.c). */
    if (d->reg > 3u) return (os & 4u) ? X_REFUSE : raise(tf, 6, 0);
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
        /* Part 15 (review r3 finding 2): two stores of one instruction,
         * both parts' ordinary bytes ready before the first reaches the
         * window */
        if (store_ready(x, linear, 24) || store_ready(x, linear + 32u, 128) ||
            operand_bytes(x, linear, f.b, 24, 1, false) || operand_bytes(x, linear + 32u, f.b + 32, 128, 1, false))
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
 * "Operation" for protected mode, at CPL 3. Part 13 (review r1 finding 8):
 * SS needs RPL 3 (RPL = CPL) and a writable data segment, a data register
 * a data or readable code segment of DPL 3 whatever its RPL (max(CPL, RPL)
 * <= DPL, Vol. 3A 5.7), else #GP(selector); a descriptor that passes those
 * checks but is not present raises #SS(selector) for SS and
 * #NP(selector) otherwise. */
static int load_segment(struct trap_frame *tf, unsigned s, uint16_t sel)
{
    uint32_t base, limit;
    uint8_t type = 0;
    if (!(sel & 0xfffcu)) {
        if (s == CVX_SS) return raise(tf, 13, 0);
    } else {
        int e = arch_user_segment(sel, &base, &limit, &type);
        bool known = e == 0 || e == -2;
        bool data = known && !(type & 8u), code = known && (type & 8u);
        if (s == CVX_SS ? (sel & 3u) != 3u || !(data && (type & 2u)) : !(data || (code && (type & 2u))))
            return raise(tf, 13, sel & 0xfffcu);
        if (e) return raise(tf, s == CVX_SS ? 12u : 11u, sel & 0xfffcu);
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
        /* Part 12: XRSTORS, XSAVEC, XSAVES: #UD while CR4.OSXSAVE is clear */
        if (d->reg >= 3u && d->reg <= 5u && !(arch_user_simd() & 4u)) return raise(tf, 6, 0);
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
        if (ok && x->ac && (sp & (n - 1u))) return raise(tf, 17, 0);        /* Part 12: the stack word */
        if (!ok || ordinary(x, sp, b, n, false)) return X_FAULT;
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
        if (ok && x->ac && (sp & (n - 1u))) return raise(tf, 17, 0);        /* Part 12: the stack word */
        if (!ok || ordinary(x, sp, b, n, true)) return X_FAULT;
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
        /* review r4 finding 1 (lead, 2026-12-22): one store per run of
         * selected bytes. A later burst instruction could spend the budget
         * after its first runs reached the window and the native
         * re-execution would store them again; it ends the burst instead
         * and runs as its own fault, indivisible. */
        if (!first) return X_REFUSE;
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
    } else if (d.op == 0x1ae) {
        /* review r4 finding 1: FXSAVE without CR4.OSFXSR is two stores of
         * one instruction (bytes 0-23, 32-159); as MASKMOVQ above, only as
         * the fault's own instruction */
        if (!first && d.reg == 0u && !d.rep && !d.o16 && !(arch_user_simd() & 1u)) return X_REFUSE;
        e = group_ae(x, tf, &d);
    }
    else {
        struct simd s;
        e = simd_form(&d, &s) ? simd_move(x, tf, &d, &s) : integer(x, tf, &d);
    }
    if (e == X_DONE && !(d.op == 0xff && (d.reg == 2u || d.reg == 4u))) tf->eip += d.len;
    return e;
}

/* ---- Part 12: the single-step executor ----------------------------------- */
/* An instruction with a ModRM memory operand in the window that the
 * executors above do not implement runs on the processor itself: its
 * operand is copied to the thread's scratch at the same page offset (so
 * alignment, #AC and the operand's own page split are the original's), a
 * copy of the instruction whose operand is that scratch address (ModRM
 * mod 00 r/m 101, a disp32 in a flat data segment: no base or index
 * register, so every register keeps its value and its role as data) runs
 * once with EFLAGS.TF set, and user_trap_step_finish completes it at the
 * single-step #DB (Intel SDM Vol. 3B 18.3.1.4: the trap follows the
 * instruction, EIP after it; a far transfer traps at its target). The copy
 * keeps every prefix except segment overrides and 67h, every opcode byte
 * (VEX included) and the original bytes after the displacement (immediate,
 * 3DNow! suffix): the processor takes the tail it needs, and its EIP at the
 * #DB gives the original instruction's length. */
enum { S_LOAD = 1, S_STORE = 2, S_RMW = 3 };
enum { M_ONE, M_0F, M_0F38, M_0F3A, M_3DNOW };
struct sform { unsigned access, bytes, far; bool arpl; };

/* Operand sizes by opcode map, opcode and mandatory prefix p (0 none, 1 66,
 * 2 F3, 3 F2; a VEX prefix's pp field), from the Intel SDM Vol. 2 entries
 * of each instruction (Appendix A opcode maps) and the AMD64 APM Vol. 4
 * (SSE4a MOVNTSS/MOVNTSD). A prefix combination the processor refuses
 * raises #UD while decoding, before any memory access, and never reaches
 * a window; only a valid form's size matters. */
static unsigned map_0f(unsigned op, unsigned p, unsigned reg, unsigned *a)
{
    static const uint8_t ps[4] = {16, 16, 4, 8};    /* PS, PD, SS, SD */
    switch (op) {
    case 0x00: return reg >= 2u && reg <= 5u ? 2u : 0u;             /* LLDT, LTR, VERR, VERW m16 */
    case 0x01: return reg == 2u || reg == 3u ? 6u : reg == 6u ? 2u : 0u;   /* LGDT, LIDT m16&32, LMSW m16 */
    case 0x02: case 0x03: return 2;                                  /* LAR, LSL r, m16 */
    case 0x14: case 0x15: return p <= 1u ? 16u : 0u;                 /* UNPCKLPS/PD, UNPCKHPS/PD */
    case 0x2a: return p <= 1u ? 8u : 4u;                             /* CVTPI2PS/PD m64, CVTSI2SS/SD m32 */
    case 0x2b: *a = S_STORE; return p == 2u ? 4u : p == 3u ? 8u : 0u; /* MOVNTSS m32, MOVNTSD m64 */
    case 0x2c: case 0x2d: return p == 0u ? 8u : p == 1u ? 16u : p == 2u ? 4u : 8u; /* CVT(T)PS2PI.. */
    case 0x2e: case 0x2f: return p == 0u ? 4u : p == 1u ? 8u : 0u;  /* (U)COMISS m32, (U)COMISD m64 */
    case 0x5a: return p == 0u ? 8u : p == 1u ? 16u : p == 2u ? 4u : 8u;   /* CVTPS2PD m64 .. */
    case 0x5b: return p <= 2u ? 16u : 0u;                            /* CVTDQ2PS, CVT(T)PS2DQ */
    case 0x70: return p ? 16u : 8u;                                  /* PSHUFD/HW/LW, PSHUFW */
    case 0x7c: case 0x7d: case 0xd0: return p == 1u || p == 3u ? 16u : 0u;  /* HADD, HSUB, ADDSUB */
    case 0xc2: return ps[p];                                         /* CMPPS/PD/SS/SD */
    case 0xc6: return p <= 1u ? 16u : 0u;                            /* SHUFPS/PD */
    case 0xe6: return p == 2u ? 8u : p ? 16u : 0u;                   /* CVTDQ2PD m64, CVT(T)PD2DQ */
    default: break;
    }
    if (op >= 0x51u && op <= 0x5fu) return ps[p];                    /* SQRT .. MAX */
    if (op >= 0x60u && op <= 0x6du) return p == 1u ? 16u : p ? 0u : op <= 0x62u ? 4u : op <= 0x6bu ? 8u : 0u;
    if (op >= 0x74u && op <= 0x76u) return p == 1u ? 16u : p ? 0u : 8u;
    if (op >= 0xd1u && op <= 0xfeu && op != 0xd6u && op != 0xd7u && op != 0xe7u && op != 0xf0u && op != 0xf7u)
        return p == 1u ? 16u : p ? 0u : 8u;                          /* MMX/SSE2 integer */
    return 0;
}
static unsigned map_0f38(unsigned op, unsigned p, bool o16, unsigned *a)
{
    static const uint8_t extend[6] = {8, 4, 2, 8, 4, 8};             /* PMOVSX/ZX BW BD BQ WD WQ DQ */
    if (op <= 0x0bu || (op >= 0x1cu && op <= 0x1eu)) return p == 1u ? 16u : p ? 0u : 8u;   /* SSSE3 */
    if (p == 1u && (op & 0xefu) >= 0x20u && (op & 0xefu) <= 0x25u) return extend[op & 0xfu];
    if (p == 1u && (op == 0x10u || op == 0x14u || op == 0x15u || op == 0x17u || (op >= 0x28u && op <= 0x2bu) ||
                    (op >= 0x37u && op <= 0x41u) || op == 0xcfu || (op >= 0xdbu && op <= 0xdfu))) return 16;
    if (p == 0u && op >= 0xc8u && op <= 0xcdu) return 16;                                   /* SHA */
    if ((op == 0xf0u || op == 0xf1u) && p <= 1u) { if (op == 0xf1u) *a = S_STORE; return o16 ? 2u : 4u; } /* MOVBE */
    if ((op == 0xf0u || op == 0xf1u) && p == 3u) return op == 0xf0u ? 1u : o16 ? 2u : 4u;  /* CRC32 */
    if (op == 0xf6u && (p == 1u || p == 2u)) return 4;                                      /* ADCX, ADOX */
    if (op == 0xf9u && p == 0u) { *a = S_STORE; return 4; }                                 /* MOVDIRI */
    return 0;
}
static unsigned map_0f3a(unsigned op, unsigned p, unsigned *a)
{
    if (op == 0x0fu) return p == 1u ? 16u : p ? 0u : 8u;                                    /* PALIGNR */
    if (op == 0xccu) return p ? 0u : 16u;                                                   /* SHA1RNDS4 */
    if (p != 1u) return 0;
    switch (op) {
    case 0x08: case 0x09: case 0x0c: case 0x0d: case 0x0e: return 16;    /* ROUND, BLEND */
    case 0x0a: return 4;                                                 /* ROUNDSS */
    case 0x0b: return 8;                                                 /* ROUNDSD */
    case 0x14: *a = S_STORE; return 1;                                   /* PEXTRB */
    case 0x15: *a = S_STORE; return 2;                                   /* PEXTRW */
    case 0x16: case 0x17: *a = S_STORE; return 4;                        /* PEXTRD, EXTRACTPS */
    case 0x20: return 1;                                                 /* PINSRB */
    case 0x21: case 0x22: return 4;                                      /* INSERTPS, PINSRD */
    case 0x40: case 0x41: case 0x42: case 0x44: case 0x60: case 0x61: case 0x62: case 0x63:
    case 0xce: case 0xcf: case 0xdf: return 16;   /* DPPS/PD, MPSADBW, PCLMULQDQ, PCMP?STR?, GF2P8AFFINE, AESKEYGENASSIST */
    default: return 0;
    }
}
static bool step_form(unsigned map, unsigned op, unsigned p, unsigned reg, bool vex, bool o16, struct sform *f)
{
    unsigned a = S_LOAD, n = 0;
    *f = (struct sform){0, 0, 0, false};
    if (vex) {
        /* VEX-encoded general-register forms (BMI1, BMI2), all m32 sources:
         * ANDN, BLSR/BLSMSK/BLSI, BZHI/PEXT/PDEP, MULX, BEXTR/SHLX/SARX/
         * SHRX, RORX. Their class (SDM Vol. 2A 2.5.1, Table 2-29 Type 13)
         * has no CR4.OSXSAVE condition; every VEX vector form has one. */
        if (map == M_0F38 && ((op == 0xf2u && !p) || (op == 0xf3u && !p && reg >= 1u && reg <= 3u) ||
                              (op == 0xf5u && p != 1u) || (op == 0xf6u && p == 3u) || op == 0xf7u)) n = 4;
        else if (map == M_0F3A && op == 0xf0u && p == 3u) n = 4;
    } else switch (map) {
    case M_ONE:
        if (op == 0x63u) { n = 2; a = S_RMW; f->arpl = true; }               /* ARPL r/m16, r16 */
        else if (op == 0xffu && (reg == 3u || reg == 5u)) {                 /* far CALL/JMP m16:16/32 */
            n = o16 ? 4u : 6u;
            f->far = (reg == 3u ? 2u : 1u) | (o16 ? 4u : 0u);
        }
        break;
    case M_0F: n = map_0f(op, p, reg, &a); break;
    case M_0F38: n = map_0f38(op, p, o16, &a); break;
    case M_0F3A: n = map_0f3a(op, p, &a); break;
    default: n = 8; break;                                     /* 3DNow!: mm, mm/m64 (AMD 21928) */
    }
    if (!n) return false;
    f->access = a;
    f->bytes = n;
    return true;
}
/* A flat data segment for the copy's operand (base 0, 4 GiB, writable):
 * DS, else ES or SS through an override prefix (0 none needed). */
static int flat_segment(const struct trap_frame *tf, uint8_t *prefix)
{
    static const struct { unsigned s; uint8_t prefix; } order[3] = {{CVX_DS, 0}, {CVX_ES, 0x26}, {CVX_SS, 0x36}};
    for (unsigned i = 0; i < 3u; i++) {
        uint32_t base, limit;
        uint8_t type = 0;
        if (arch_user_segment(sel_of(tf, order[i].s), &base, &limit, &type)) continue;
        if (!base && limit == 0xffffffffu && !(type & 8u) && (type & 2u)) { *prefix = order[i].prefix; return 0; }
    }
    return -1;
}
enum { X_STEP = 16 };
__attribute__((noinline)) static int step_arm(struct run *x, struct trap_frame *tf, uint32_t address)
{
    struct xop d = {.seg = -1};
    uint8_t b, v1 = 0, v2 = 0;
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
    unsigned prefixes = d.len - 1u, map = M_ONE, op = b, p = d.rep == 0xf3 ? 2u : d.rep == 0xf2 ? 3u : d.o16 ? 1u : 0u;
    bool vex = false;
    if (d.lock) return X_REFUSE;                  /* LOCK on these forms: #UD while decoding */
    if (b == 0x0f) {
        if (!fetch(x, tf, &d, &b)) return X_REFUSE;
        if (b == 0x38 || b == 0x3a) {
            map = b == 0x38 ? M_0F38 : M_0F3A;
            if (!fetch(x, tf, &d, &b)) return X_REFUSE;
        } else map = b == 0x0f ? M_3DNOW : M_0F;
        op = b;
    } else if (b == 0xc4 || b == 0xc5) {
        /* VEX in 32-bit mode: the next byte's bits 7:6 are 11 (LES/LDS
         * otherwise, the integer executor's); legacy 66/F2/F3 before VEX
         * raise #UD while decoding. */
        if (!fetch(x, tf, &d, &v1) || (v1 & 0xc0u) != 0xc0u || d.o16 || d.rep) return X_REFUSE;
        vex = true;
        if (b == 0xc5) { map = M_0F; v2 = v1; }
        else {
            unsigned mm = v1 & 0x1fu;
            if (mm < 1u || mm > 3u || !fetch(x, tf, &d, &v2)) return X_REFUSE;
            map = mm == 1u ? M_0F : mm == 2u ? M_0F38 : M_0F3A;
        }
        if (v2 & 4u) return X_REFUSE;            /* VEX.L 1: #UD for the general-register forms */
        p = v2 & 3u;
        if (!fetch(x, tf, &d, &b)) return X_REFUSE;
        op = b;
    }
    unsigned opcode_end = d.len;
    if (!decode_modrm(x, tf, &d) || d.mod == 3u) return X_REFUSE;
    struct sform f;
    if (!step_form(map, op, p, d.reg, vex, d.o16, &f)) return X_REFUSE;
    uint32_t linear;
    if (!linear_of(tf, d.eseg, ea(&d, tf, 0), f.bytes, d.a16, &linear)) return X_REFUSE;
    if (!(inside(x, linear) || (linear < x->w->base && linear + f.bytes > x->w->base))) return X_REFUSE;
    uint8_t segment_prefix = 0;
    if (flat_segment(tf, &segment_prefix)) return X_REFUSE;
    struct user_trap_step *s = arch_user_step(true);
    if (!s || !s->scratch) return X_REFUSE;
    /* the copy: prefixes without segment overrides and 67h, the flat
     * segment's override, the opcode bytes, ModRM 00 reg 101, disp32, then
     * the original bytes after the displacement */
    uint8_t code[15];
    unsigned n = 0;
    for (unsigned i = 0; i < prefixes; i++) {
        uint8_t c = d.c[i];
        if (c == 0x26 || c == 0x2e || c == 0x36 || c == 0x3e || c == 0x64 || c == 0x65 || c == 0x67) continue;
        code[n++] = c;
    }
    if (segment_prefix) code[n++] = segment_prefix;
    for (unsigned i = prefixes; i < opcode_end; i++) code[n++] = d.c[i];
    if (n + 5u >= sizeof(code)) return X_REFUSE;  /* every form's tail is at most one byte */
    uint32_t data = s->scratch + 4096u + (linear & 4095u);
    code[n++] = (uint8_t)(d.reg << 3 | 5u);
    put(code + n, data, 4);
    n += 4;
    unsigned copy_head = n, head = d.imm;
    for (unsigned i = head; n < sizeof(code); i++) {
        uint8_t t;
        if (i < d.len) t = d.c[i];
        else {
            uint32_t at = tf->eip + i;
            if (i >= 15u || at >= USER_TOP || inside(x, at) || ua_user_read(x->u, &t, at, 1)) break;
        }
        code[n++] = t;
    }
    /* Part 14 (review r2 finding 2): the scratch is ordinary private
     * memory, paged in on demand (a fresh mapping, or reclaimed since its
     * last use), which the address space refuses to resolve under the
     * board's lock. A page it cannot write yet is reported for resolution
     * (scratch_at) and the instruction is not executed now; the data page
     * is made resident before the operand's window loads, so a retry never
     * repeats them for the scratch's sake. */
    uint8_t m[16] = {0};
    uint32_t at = 0;
    if (ua_user_write_at(x->u, s->scratch, code, n, &at) ||
        ((f.access & S_LOAD) && ua_user_write_at(x->u, data, m, f.bytes, &at))) {
        x->scratch_at = at;
        return X_REFUSE;
    }
    x->hits = 0;
    if ((f.access & S_LOAD) && operand_bytes(x, linear, m, f.bytes, 0, f.bytes <= 4u)) return X_FAULT;
    if ((f.access & S_LOAD) && ua_user_write_at(x->u, data, m, f.bytes, &at)) {
        x->scratch_at = at;
        return X_REFUSE;
    }
    s->access = (uint8_t)f.access;
    s->far = (uint8_t)f.far;
    s->arpl = f.arpl;
    s->address = address;
    s->err = tf->err;
    s->window = x->w->base;
    s->linear = linear;
    s->bytes = f.bytes;
    s->data = data;
    s->head = head;
    s->copy_head = copy_head;
    s->copy_eip = s->scratch;
    s->hits = x->hits;
    s->frame = *tf;
    s->hidden = 0;
    s->armed = 1;
    (void)arch_user_dr6_take();        /* DR6 is sticky: the #DB's bits are the copy's */
    tf->eip = s->scratch;
    tf->eflags = (tf->eflags | F_TF) & ~F_RF;
    return X_STEP;
}
static bool same_frame(const struct trap_frame *a, const struct trap_frame *b)
{
    return a->gs == b->gs && a->fs == b->fs && a->es == b->es && a->ds == b->ds && a->edi == b->edi &&
           a->esi == b->esi && a->ebp == b->ebp && a->ebx == b->ebx && a->edx == b->edx && a->ecx == b->ecx &&
           a->eax == b->eax && a->eip == b->eip && a->cs == b->cs && a->eflags == b->eflags &&
           a->user_esp == b->user_esp && a->user_ss == b->user_ss;
}
/* The original instruction's frame and its page fault: the copy is not
 * completed (its window is gone, or a store to it failed). */
static bool step_unwind(const struct user_trap_step *s, struct trap_frame *tf, uint32_t *cr2)
{
    *tf = s->frame;
    tf->vector = 14;
    tf->err = s->err;
    if (cr2) *cr2 = s->address;
    return false;
}
/* fx-tdfxfin Part 15 (review r3 finding 1; lead decision 4 of Part 14): a
 * page the completion needs is not resident under the board's lock: the
 * scratch data page or a far CALL's stack, reclaimed while the #DB waited
 * for that lock, or the ordinary head or tail of a store straddling the
 * window, which the native step never touched (fresh, copy-on-write or
 * swapped out). The copy is undone and the instruction runs again once the
 * kernel has resolved the page (arch/trap.c, as for the executor's own
 * user_trap_result.resolve). Nothing has reached the window when this runs
 * (store_ready refuses the store before its window part), and every
 * stepped form that stores changes only the scratch and the registers of
 * s->frame (ARPL's ZF is in EFLAGS; a far CALL's pushes lie below the
 * restored ESP), so restoring the frame undoes the copy completely: EIP at
 * the instruction, the program's own TF. resolve names the page with the
 * access's error code; tf->err and *cr2 are the fault delivered when the
 * page cannot be resolved: the ordinary access's own (own_page), or the
 * window fault for the scratch, as the program sees no scratch. */
static bool step_retry(const struct user_trap_step *s, struct trap_frame *tf, struct user_trap_result *r,
                       uint32_t *cr2, uint32_t at, uint32_t err, bool own_page)
{
    *tf = s->frame;
    tf->vector = 14;
    tf->err = own_page ? err : s->err;
    r->cr2 = own_page ? at : s->address;
    if (cr2) *cr2 = r->cr2;
    r->resolve = (struct user_trap_page){at, err};
    return false;
}
bool user_trap_step_finish(const struct uaddr *u, struct trap_frame *tf, const struct user_trap_window *w,
                           struct user_trap_result *r, uint32_t *cr2)
{
    struct user_trap_result none;
    if (!r) r = &none;
    *r = (struct user_trap_result){0};
    struct user_trap_step *s = arch_user_step(false);
    if (!s || !s->armed || !u || !tf) return false;
    s->armed = 0;
    s->hidden = 0;
    uint32_t dr6 = arch_user_dr6_take(), done = tf->eip - s->copy_eip;
    unsigned far = s->far & 3u;
    /* Not the copy's single step (BS clear: the copy did not run) */
    if (!(dr6 & 0x4000u) || (!far && (done < s->copy_head || done > 15u))) return step_unwind(s, tf, cr2);
    struct run x = {.u = u, .w = w, .r = r};
    uint32_t hits = s->hits, length = s->head + (far ? 0u : done - s->copy_head);
    x.dr7 = arch_user_breakpoints(x.dr);
    if ((s->access & S_STORE) && !(s->arpl && !(tf->eflags & F_ZF))) {
        /* ARPL writes its destination only with ZF set (SDM Vol. 2A ARPL) */
        uint8_t m[16];
        uint32_t at = s->data;
        if (!w || w->base != s->window || !w->operand) return step_unwind(s, tf, cr2);    /* the board is gone */
        /* Part 15 (review r3 finding 1): the scratch data page reclaimed
         * since the step, or the store's ordinary head or tail not
         * resident (refused before the window part): undo and retry */
        if (ua_user_read_at(u, m, s->data, s->bytes, &at))
            return step_retry(s, tf, r, cr2, at, fault_code(&x, at, false), false);
        if (operand_bytes(&x, s->linear, m, s->bytes, 1, s->bytes <= 4u)) {
            if (x.fault && !x.error) return step_retry(s, tf, r, cr2, x.fault_at, x.fault_err, true);
            r->error = x.error;
            return step_unwind(s, tf, cr2);
        }
        hits |= x.hits;
    }
    if (far == 2u) {
        /* far CALL pushed the copy's return offset: the original's (Part
         * 15: a stack page reclaimed since the step is resolved and the
         * far CALL runs again) */
        bool ok;
        unsigned k = (s->far & 4u) ? 2u : 4u;
        uint8_t ret[4];
        put(ret, s->frame.eip + length, k);
        uint32_t sp = stack_linear(tf, tf->user_esp, k, &ok), at = sp;
        if (!ok) return step_unwind(s, tf, cr2);
        if (ua_user_write_at(u, sp, ret, k, &at)) return step_retry(s, tf, r, cr2, at, fault_code(&x, at, true), true);
    } else if (!far) tf->eip = s->frame.eip + length;
    tf->eflags = (tf->eflags & ~(F_TF | F_RF)) | (s->frame.eflags & F_TF);
    r->stepped = 2;
    r->instructions = 1;
    r->extended = 1;
    r->operands = x.window_ops;
    /* the program's own single step and data breakpoints: #DB after the
     * instruction (the copy's other accesses, a far CALL's stack, hit the
     * hardware breakpoints themselves: DR6 B0-B3 of the enabled ones) */
    for (unsigned i = 0; i < 4u; i++)
        if (x.dr7 & (3u << (2u * i))) hits |= dr6 & (1u << i);
    if (hits || (s->frame.eflags & F_TF)) {
        r->dr6 = hits | ((s->frame.eflags & F_TF) ? 0x4000u : 0u);
        arch_user_dr6_report(r->dr6);
        tf->vector = 1;
        tf->err = 0;
        return false;
    }
    return true;
}
uint32_t user_trap_step_window(void)
{
    struct user_trap_step *s = arch_user_step(false);
    return s && s->armed ? s->address : 0u;
}
bool user_trap_step_cancel(struct trap_frame *tf, uint32_t *cr2)
{
    struct user_trap_step *s = arch_user_step(false);
    if (!s || !s->armed || !tf) return false;
    s->armed = 0;
    s->hidden = 0;
    /* A fault leaves no state (SDM Vol. 3A 6.5): the copy's registers are
     * the original's; the fault's RF stays (SDM Vol. 3B 18.3.1.1). */
    tf->eip = s->frame.eip;
    tf->eflags = (s->frame.eflags & ~F_RF) | (tf->eflags & F_RF);
    if (tf->vector == 14 && cr2 && *cr2 - s->scratch < USER_TRAP_SCRATCH) {
        *cr2 = s->address;
        tf->err = s->err;
    }
    return true;
}
bool user_trap_step_hide(struct trap_frame *tf)
{
    struct user_trap_step *s = arch_user_step(false);
    if (!s || !s->armed || !tf || (tf->cs & 3u) != 3u || tf->eip != s->copy_eip) return false;
    s->hidden = 1;
    tf->eip = s->frame.eip;
    tf->eflags = s->frame.eflags;
    return true;
}
void user_trap_step_show(struct trap_frame *tf)
{
    struct user_trap_step *s = arch_user_step(false);
    if (!s || !s->hidden || !tf) return;
    s->hidden = 0;
    if (s->armed && same_frame(tf, &s->frame)) {
        tf->eip = s->copy_eip;
        tf->eflags = (tf->eflags | F_TF) & ~F_RF;
    } else s->armed = 0;               /* the frame changed: the instruction runs again from its own fault */
}

/* The fault's own instruction did not execute: deliver the page fault, at
 * the ordinary access that failed when one did (Part 13, review r1 finding
 * 8c), else the window fault as it came. Part 14 (review r2 finding 2):
 * that ordinary page, or a scratch page the single-step copy needed, is
 * also the page the kernel resolves before the instruction runs again
 * (user_trap_result.resolve). */
static bool unexecuted(const struct run *x, struct trap_frame *tf)
{
    if (x->fault && !x->error) {
        x->r->cr2 = x->fault_at;
        tf->err = x->fault_err;
        x->r->resolve = (struct user_trap_page){x->fault_at, x->fault_err};
    } else if (x->scratch_at && !x->error)
        x->r->resolve = (struct user_trap_page){x->scratch_at, fault_code(x, x->scratch_at, true)};
    return false;
}
void user_trap_step_drop(struct trap_frame *tf)
{
    struct user_trap_step *s = arch_user_step(false);
    if (!s || !s->armed || !tf) return;
    s->armed = 0;
    s->hidden = 0;
    tf->eflags = (tf->eflags & ~F_TF) | (s->frame.eflags & F_TF);
}

bool user_trap_execute(const struct uaddr *u, struct trap_frame *tf, uint32_t address,
                       const struct user_trap_window *w, struct user_trap_result *r)
{
    struct user_trap_result none;
    if (!r) r = &none;
    *r = (struct user_trap_result){0};
    r->cr2 = address;
    if (!u || !tf || !w || !w->operand || !w->bytes || w->base + w->bytes < w->base || address - w->base >= w->bytes ||
        (tf->cs & 3u) != 3u || (tf->eflags & 0x20000u)) return false;
    uint32_t base, limit;
    if (segment((uint16_t)tf->cs, &base, &limit) || base) return false;      /* flat 32-bit code only */
    struct run x = {.u = u, .w = w, .r = r, .left = USER_TRAP_ELEMENTS};
    /* Part 12: alignment checks and data breakpoints are the processor's
     * for the instruction it faulted on; while either is active the burst
     * is that instruction alone, and a string retires one element per
     * call, so each further access is checked here as it happens. */
    x.ac = (tf->eflags & F_AC) && arch_user_alignment();
    x.dr7 = arch_user_breakpoints(x.dr);
    bool single = x.ac || x.dr7;
    const cvx_bus bus = {.read = bus_read, .write = bus_write, .fetch = bus_fetch, .context = &x,
                         .segment_base = bus_base, .validate = bus_validate, .operand = bus_operand};
    unsigned idle = 0;
    for (uint32_t n = 0; n < USER_TRAP_BURST && x.left; n++) {
        cvx_cpu c;
        cvx_result res = {0};
        load(&c, tf);
        x.window_ops = 0;
        x.hits = 0;
        x.misaligned = false;
        x.fault = 0;
        x.spent = false;
        x.burst = n != 0;
        x.budget = true;                       /* a string element makes at most 4 operands */
        int status = cvx_execute(&c, &bus, x.dr7 ? 1u : x.left, &res);
        r->status = status;
        if (status == CVX_BUS_FAULT && x.spent && res.elements && string_opcode(&res)) status = CVX_PARTIAL;
        if (status == CVX_DONE) {
            store(tf, &c, true);
            r->instructions++;
            r->operands += x.window_ops;
        } else if (status == CVX_PARTIAL) {
            /* over the element or operand budget: EIP stays, the REP resumes natively */
            store(tf, &c, false);
            r->elements += res.elements;
            r->operands += x.window_ops;
            if (x.hits) break;                 /* the element's data breakpoint: #DB below */
            return true;
        } else if (status == CVX_UNSUPPORTED) {
            struct trap_frame t = *tf;
            x.window_ops = 0;
            x.fault = 0;
            x.spent = false;
            x.budget = n != 0;                 /* the fault's own instruction is indivisible */
            int e = extended(&x, &t, n == 0);
            if (e == X_REFUSE && n == 0) {
                /* Part 12: the processor executes a copy of the instruction */
                x.hits = 0;
                e = step_arm(&x, &t, address);
            }
            if (x.error && !r->error) r->error = x.error;
            if (e == X_STEP) {
                *tf = t;
                r->stepped = 1;
                r->operands += x.window_ops;
                return true;
            }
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
            } else if (n == 0) return unexecuted(&x, tf);
            else return true;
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
            if (status == CVX_BUS_FAULT && x.misaligned && n == 0) {
                /* Part 12: #AC on the instruction's other operand (SDM Vol. 3A 6.15) */
                tf->vector = 17;
                tf->err = 0;
                return false;
            }
            return n == 0 ? unexecuted(&x, tf) : true;
        }
        /* Part 13: the budget the instruction used, at least one */
        uint32_t used = x.window_ops > res.elements ? x.window_ops : res.elements;
        x.left = used >= x.left ? 0u : x.left - (used ? used : 1u);
        if (x.error && !r->error) r->error = x.error;
        if ((tf->eflags & F_TF) || x.hits) {
            /* The single step the processor would have taken, or a data
             * breakpoint the instruction hit: #DB after the instruction
             * (SDM Vol. 3B 18.3.1.2, 18.3.1.4). */
            r->dr6 = x.hits | ((tf->eflags & F_TF) && status != CVX_PARTIAL ? 0x4000u : 0u);
            arch_user_dr6_report(r->dr6);
            tf->vector = 1;
            tf->err = 0;
            return false;
        }
        if (single) break;
        if (x.window_ops) idle = 0;
        else if (++idle >= USER_TRAP_IDLE) break;
    }
    if (x.hits) {
        r->dr6 = x.hits;
        arch_user_dr6_report(r->dr6);
        tf->vector = 1;
        tf->err = 0;
        return false;
    }
    return r->instructions != 0;
}
