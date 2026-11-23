/* fx-oplpoll: an OPL status-read delay retired in one exit.
 *
 * The AdLib/OPL programming rule is a status read delay after each register
 * index write (3.3 us) and data write (23 us) of an OPL2. DOS programs code
 * it as IN AL,DX repeated in line (id Software's alOut: 6 and 35 reads), as
 * IN AL,DX / LOOP (id's AdLib detection: 100 reads), or as a counted C loop
 * of inp() (Apogee Sound System AL_SendOutputToPort: 6 and 27 reads; DMX:
 * the same with the port reloaded from memory each pass). Each read is one
 * #GP exit; on the T23 Duke Nukem 3D's music cost 45,000 exits and 440 ms
 * per 5 s window (trial 93d20d3f, docs/validation/fx-exitcost.md).
 *
 * Here, after a trapped status read of an OPL alias retired, the
 * instructions that follow are decoded from the same code page and executed
 * on a scratch copy of the registers, as long as each one only changes
 * registers or flags (a register MOV/ALU/INC/DEC/TEST, an immediate load, a
 * DS-relative absolute load from an ordinary resident page, a short branch
 * or LOOP). When the scratch execution reaches another IN AL,DX (or AL,imm8)
 * of an OPL alias within DOSVM_OPL_POLL_GAP instructions, the scratch state
 * is committed to the frame at that boundary and the read is executed by the
 * same handler as an exit (dosvm_io_hot: one ISA microsecond on the PIT and
 * the OPL timer, status from the timer model at that time). Anything else
 * (an unadmitted opcode or prefix, memory outside the rules, another page,
 * a write to SP/ESP) discards the scratch state: the frame stays at the
 * boundary after the last read and the CPU executes the rest natively.
 * Each instruction is decoded once per exit (a 16-entry cache by EIP); the
 * loop's later passes only execute the decoded form.
 *
 * fx-wc2-pmflags: the run also retires the 8-bit and ModRM register forms
 * of INC/DEC (FE /0 /1, FF /0 /1 with mod 3: the AIL/Miles drivers'
 * `mov ah,6; L: in al,dx; dec ah; jnz L`, Warcraft II's real-mode OPL3
 * driver, 6 reads after the index and 8 after the data) and an OUT DX,AL
 * to an OPL alias, executed by the same handler as an exit. A register
 * write (index OUT, delay, data OUT, delay) is then one exit instead of one
 * per port access, and a run may start at a write exit as well. Windows 9x
 * gives the VM that owns the sound device its ports untrapped
 * (Disable_Local_Trapping; DOSBox: no trap, an I/O delay of about 1 us per
 * access, src/hardware/port.cpp IO_USEC_read_delay); here every access
 * still runs through the emulated device at its ISA microsecond, in order.
 *
 * Exactness: every committed boundary is an instruction boundary whose
 * registers, flags and EIP are what the CPU would have produced; a boundary
 * whose arithmetic flags depend on an architecturally undefined result (AF
 * after AND/OR/XOR/TEST) is never committed. Before each further read is
 * committed, the exit's own conditions are tested at the boundary of the
 * previous read (lean_before and lean_quiet: a pending virtual IRQ, a
 * reschedule, the DPMI return points and trackers, EXEC frames; the caller's
 * lean_after tests the last boundary), so the ordinary tail runs at the same
 * boundary as when every read was an exit. TF, debug registers, the fx-tfleak
 * return tracker and STI/MOV SS shadows refuse the run before it starts.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DOSVM_OPL_POLL_READS 64u    /* accesses one exit may add (the I/O burst bound) */
#define DOSVM_OPL_POLL_GAP 12u      /* instructions allowed between two reads */
#define OPLP_CF 0x001u
#define OPLP_PF 0x004u
#define OPLP_AF 0x010u
#define OPLP_ZF 0x040u
#define OPLP_SF 0x080u
#define OPLP_OF 0x800u
#define OPLP_ARITH (OPLP_CF | OPLP_PF | OPLP_AF | OPLP_ZF | OPLP_SF | OPLP_OF)
enum { OPLP_STOP, OPLP_DONE, OPLP_IN, OPLP_OUT };
/* Decoded forms. r1 is the destination (or the only register), r2 the
 * source; g the ALU group (0 ADD, 1 OR, 4 AND, 5 SUB, 6 XOR, 7 CMP), the
 * condition code or the LOOP opcode; imm the immediate, the DS offset or
 * the branch target. */
enum { OPLK_STOP, OPLK_NOP, OPLK_INC, OPLK_DEC, OPLK_MOV_RR, OPLK_MOV_RI, OPLK_LOAD,
       OPLK_ALU_RR, OPLK_ALU_RI, OPLK_JCC, OPLK_JMP, OPLK_LOOP, OPLK_IN_DX, OPLK_IN_IMM, OPLK_OUT_DX };
struct opl_insn {
    uint32_t eip, imm;
    uint8_t kind, len, size, r1, r2, g;
    bool write, target_ok;
};
#define OPLP_CACHE 16u
struct opl_poll {
    struct dosvm *v;
    const struct dpmi_seg *cs;
    uint16_t ds_sel;
    bool big;                   /* code segment default operand and address size */
    /* The code offsets lo..lo+span lie in one resident page, inside the
     * segment limit (and 64 KiB for 16-bit code); window maps offset lo. */
    uint32_t lo, span;
    const uint8_t *window;
    uint32_t r[8], eip, flags;
    uint32_t undef;             /* arithmetic flags the last writer left undefined */
    uint16_t cached;            /* valid entries of cache[] */
    /* fx-descent2 round 3 (dosvm_mpu_poll.inc): an MPU-401 status poll. Its
     * only port is IN AL,DX of 331h; no memory load, no OUT; near Jcc
     * (0F 80-8F, HMI SOS's mpu401.com) is admitted. */
    bool mpu;
    struct opl_insn cache[OPLP_CACHE];
};
/* The OPL aliases (the AdLib 388h-38Bh, the SB's own base+0..3, +8/9). */
static bool opl_poll_port(const struct dosvm *v, uint16_t port)
{
    uint16_t sb = v->audio.sb.base;
    return (port >= 0x388 && port <= 0x38B) ||
        (sb && ((port >= sb && port <= sb + 3) || port == sb + 8 || port == sb + 9));
}
/* A resident, user, not borrowed page outside the VGA aperture (lean_fetch's
 * rule); *host maps the byte at linear. */
static bool opl_poll_page(struct dosvm *v, uint32_t linear, unsigned bytes, const uint8_t **host)
{
    if ((linear & 0xFFFu) + bytes > 0x1000u) return false;
    if (linear + bytes > 0xA0000u && linear < 0xC0000u) return false;
    uint32_t pte = 0, phys = as_lookup(&v->as, linear, &pte);
    if (!phys || !(pte & PTE_U) || (pte & PTE_BORROWED)) return false;
    *host = (const uint8_t *)P2V(phys);
    return true;
}
/* The fetch window: the code page holding CS:EIP, as offsets of CS. */
static bool opl_poll_window(struct opl_poll *p, const struct v86_frame *f)
{
    uint32_t base = p->cs ? p->cs->base : (f->tf.cs & 0xFFFFu) << 4, eip = f->tf.eip, linear = base + eip;
    uint32_t limit = p->cs ? p->cs->limit : 0xFFFFu;
    if (eip > limit || linear < base || (!p->big && eip > 0xFFFFu)) return false;
    const uint8_t *host;
    if (!opl_poll_page(p->v, linear, 1, &host)) return false;
    uint32_t page = linear & ~0xFFFu, lo = page >= base ? page - base : 0, hi = page + 0xFFFu - base;
    if (hi > limit) hi = limit;
    if (!p->big && hi > 0xFFFFu) hi = 0xFFFFu;
    p->lo = lo; p->span = hi - lo;
    p->window = host - (eip - lo);
    return true;
}
static inline bool opl_poll_fetch(const struct opl_poll *p, uint32_t eip, unsigned at, uint8_t *byte)
{
    uint32_t off = eip + at;
    if (off < eip || off - p->lo > p->span) return false;
    *byte = p->window[off - p->lo];
    return true;
}
static bool opl_poll_imm(const struct opl_poll *p, uint32_t eip, unsigned at, unsigned bytes, uint32_t *value)
{
    uint32_t x = 0;
    for (unsigned i = 0; i < bytes; i++) {
        uint8_t b;
        if (!opl_poll_fetch(p, eip, at + i, &b)) return false;
        x |= (uint32_t)b << (8 * i);
    }
    *value = x;
    return true;
}
/* Decode the instruction at eip into *d (kind OPLK_STOP: not admitted).
 * Nothing executes here; SP/ESP destinations are refused (t23-dosperf's
 * armed-flags observations rely on every stack change being seen). */
static void opl_poll_decode(const struct opl_poll *p, uint32_t eip, struct opl_insn *d)
{
    uint8_t op, modrm;
    unsigned at = 0, osz = p->big ? 4 : 2, asz = p->big ? 4 : 2;
    bool prefix = false;
    *d = (struct opl_insn){.eip = eip, .kind = OPLK_STOP};
    if (!opl_poll_fetch(p, eip, at++, &op)) return;
    if (op == 0x66) {
        osz = 6 - osz; prefix = true;
        if (!opl_poll_fetch(p, eip, at++, &op)) return;
    }
    uint8_t kind = OPLK_STOP;
    if (op == 0xEC && !prefix) kind = OPLK_IN_DX;
    else if (op == 0xEE && !prefix) kind = OPLK_OUT_DX;     /* OUT DX,AL (fx-wc2-pmflags) */
    else if (op == 0xE4 && !prefix) {
        uint8_t imm;
        if (!opl_poll_fetch(p, eip, at++, &imm) || !opl_poll_port(p->v, imm)) return;
        d->imm = imm; kind = OPLK_IN_IMM;
    } else if ((op >= 0x70 && op <= 0x7F) || op == 0xEB || (op >= 0xE0 && op <= 0xE3)) {
        /* Short branches: no prefix; a target outside CS faults natively. */
        uint8_t disp;
        if (prefix || !opl_poll_fetch(p, eip, at++, &disp)) return;
        uint32_t next = eip + at, target = next + (uint32_t)(int32_t)(int8_t)disp;
        if (!p->big) {
            if (next > 0xFFFFu) return;
            target &= 0xFFFFu;
        }
        d->imm = target; d->target_ok = !p->cs || target <= p->cs->limit;
        d->g = op <= 0x7F ? op & 15u : op;
        d->size = (uint8_t)asz;
        kind = op <= 0x7F ? OPLK_JCC : op == 0xEB ? OPLK_JMP : OPLK_LOOP;
    } else if (op == 0x0F && p->mpu && !prefix) {
        /* fx-descent2: Jcc rel16/rel32 (0F 80-8F), the operand size's
         * displacement; with a 16-bit operand size EIP is truncated to 16
         * bits (Intel SDM Vol. 2A, Jcc). */
        uint8_t op2;
        uint32_t disp;
        if (!opl_poll_fetch(p, eip, at++, &op2) || op2 < 0x80 || op2 > 0x8F ||
            !opl_poll_imm(p, eip, at, osz, &disp)) return;
        at += osz;
        if (osz == 2) disp = (uint32_t)(int32_t)(int16_t)disp;
        uint32_t next = eip + at, target = next + disp;
        if (!p->big) {
            if (next > 0xFFFFu) return;
            target &= 0xFFFFu;
        }
        d->imm = target; d->target_ok = !p->cs || target <= p->cs->limit;
        d->g = op2 & 15u;
        d->size = (uint8_t)asz;
        kind = OPLK_JCC;
    } else if (op == 0x90) kind = OPLK_NOP;
    else if (op >= 0x40 && op <= 0x4F) {                       /* INC/DEC r */
        if ((op & 7u) == 4) return;
        d->r1 = op & 7u; d->size = (uint8_t)osz; kind = op < 0x48 ? OPLK_INC : OPLK_DEC;
    } else if (op == 0xFE || op == 0xFF) {                     /* INC/DEC r/m, register form */
        uint8_t m;
        if (!opl_poll_fetch(p, eip, at++, &m)) return;
        unsigned reg = (m >> 3) & 7u, rm = m & 7u, size = op == 0xFE ? 1 : osz;
        if ((m >> 6) != 3 || reg > 1 || (size > 1 && rm == 4)) return;
        d->r1 = (uint8_t)rm; d->size = (uint8_t)size; kind = reg ? OPLK_DEC : OPLK_INC;
    } else if (op >= 0xB0 && op <= 0xBF) {                     /* MOV r,imm */
        unsigned size = op < 0xB8 ? 1 : osz;
        if ((size > 1 && (op & 7u) == 4) || !opl_poll_imm(p, eip, at, size, &d->imm)) return;
        at += size;
        d->r1 = op & 7u; d->size = (uint8_t)size; kind = OPLK_MOV_RI;
    } else if (op == 0xA0 || op == 0xA1) {                     /* MOV AL/eAX,[moffs] */
        if (!opl_poll_imm(p, eip, at, asz, &d->imm)) return;
        at += asz;
        d->r1 = 0; d->size = (uint8_t)(op == 0xA0 ? 1 : osz); kind = OPLK_LOAD;
    } else if (op == 0xA8 || op == 0xA9 || (op < 0x40 && ((op & 7u) == 4 || (op & 7u) == 5))) {
        /* ALU/TEST AL or eAX with an immediate; no ADC/SBB. */
        unsigned g = op >= 0xA8 ? 4 : op >> 3, size = (op & 1u) ? osz : 1;
        if (g == 2 || g == 3 || !opl_poll_imm(p, eip, at, size, &d->imm)) return;
        at += size;
        d->r1 = 0; d->g = (uint8_t)g; d->size = (uint8_t)size; d->write = op < 0x40 && g != 7;
        kind = OPLK_ALU_RI;
    } else if ((op < 0x40 && (op & 7u) < 4) || op == 0x84 || op == 0x85 ||
               (op >= 0x88 && op <= 0x8B) || (op >= 0x80 && op <= 0x83 && op != 0x82)) {
        if (!opl_poll_fetch(p, eip, at++, &modrm)) return;
        unsigned mod = modrm >> 6, reg = (modrm >> 3) & 7u, rm = modrm & 7u;
        unsigned size = (op & 1u) ? osz : 1;
        d->size = (uint8_t)size;
        if (mod != 3) {
            /* Only MOV r,[disp] (8A/8B) through DS: disp32 (32-bit
             * addressing, rm 5) or disp16 (16-bit, rm 6). */
            if ((op != 0x8A && op != 0x8B) || mod != 0 || rm != (asz == 4 ? 5u : 6u) ||
                (size > 1 && reg == 4) || !opl_poll_imm(p, eip, at, asz, &d->imm)) return;
            at += asz;
            d->r1 = (uint8_t)reg; kind = OPLK_LOAD;
        } else if (op >= 0x88) {                               /* MOV r/m,r; MOV r,r/m */
            d->r1 = (uint8_t)(op & 2u ? reg : rm); d->r2 = (uint8_t)(op & 2u ? rm : reg);
            if (size > 1 && d->r1 == 4) return;
            kind = OPLK_MOV_RR;
        } else if (op >= 0x80 && op <= 0x83) {                 /* group 1, register form */
            unsigned bytes = op == 0x81 ? osz : 1;
            if (reg == 2 || reg == 3 || !opl_poll_imm(p, eip, at, bytes, &d->imm)) return;
            at += bytes;
            if (op == 0x83) d->imm = (uint32_t)(int32_t)(int8_t)d->imm;
            d->r1 = (uint8_t)rm; d->g = (uint8_t)reg; d->write = reg != 7;
            if (d->write && size > 1 && rm == 4) return;
            kind = OPLK_ALU_RI;
        } else {                                               /* ALU/TEST r,r */
            unsigned g = op >= 0x84 ? 4 : op >> 3;
            if (g == 2 || g == 3) return;
            d->r1 = (uint8_t)(op < 0x84 && (op & 2u) ? reg : rm);
            d->r2 = (uint8_t)(d->r1 == reg ? rm : reg);
            d->g = (uint8_t)g; d->write = op < 0x84 && g != 7;
            if (d->write && size > 1 && d->r1 == 4) return;
            kind = OPLK_ALU_RR;
        }
    } else return;
    if (!p->big && eip + at > 0xFFFFu) return;
    d->kind = kind; d->len = (uint8_t)at;
}
static inline uint32_t opl_poll_get(const struct opl_poll *p, unsigned r, unsigned size)
{
    if (size == 1) return r < 4 ? p->r[r] & 0xFFu : (p->r[r - 4] >> 8) & 0xFFu;
    return size == 2 ? p->r[r] & 0xFFFFu : p->r[r];
}
static inline void opl_poll_set(struct opl_poll *p, unsigned r, unsigned size, uint32_t x)
{
    if (size == 1) {
        if (r < 4) p->r[r] = (p->r[r] & ~0xFFu) | (x & 0xFFu);
        else p->r[r - 4] = (p->r[r - 4] & ~0xFF00u) | ((x & 0xFFu) << 8);
    } else p->r[r] = size == 2 ? (p->r[r] & 0xFFFF0000u) | (x & 0xFFFFu) : x;
}
static inline uint32_t opl_poll_szp(uint32_t r, unsigned size)
{
    uint32_t sign = 1u << (size * 8 - 1), low = r & 0xFFu;
    low ^= low >> 4; low ^= low >> 2; low ^= low >> 1;
    return (r & sign ? OPLP_SF : 0) | (!r ? OPLP_ZF : 0) | (low & 1 ? 0 : OPLP_PF);
}
/* ADD (0), OR (1), AND (4), SUB (5), XOR (6), CMP (7); flags as the SDM
 * defines them. AND/OR/XOR leave AF undefined: marked, never committed. */
static inline uint32_t opl_poll_alu(struct opl_poll *p, unsigned g, uint32_t a, uint32_t b, unsigned size)
{
    uint32_t mask = size == 4 ? UINT32_MAX : (1u << (size * 8)) - 1, sign = 1u << (size * 8 - 1), r, f = 0;
    a &= mask; b &= mask;
    if (g == 0) {
        r = (a + b) & mask;
        f = (r < a ? OPLP_CF : 0) | ((a ^ b ^ r) & OPLP_AF) | ((a ^ r) & (b ^ r) & sign ? OPLP_OF : 0);
    } else if (g == 5 || g == 7) {
        r = (a - b) & mask;
        f = (a < b ? OPLP_CF : 0) | ((a ^ b ^ r) & OPLP_AF) | ((a ^ b) & (a ^ r) & sign ? OPLP_OF : 0);
    } else r = g == 1 ? a | b : g == 4 ? a & b : a ^ b;
    p->flags = (p->flags & ~OPLP_ARITH) | f | opl_poll_szp(r, size);
    p->undef = g == 0 || g == 5 || g == 7 ? 0 : OPLP_AF;
    return r;
}
static inline bool opl_poll_cond(uint32_t f, unsigned cc)
{
    bool sf = f & OPLP_SF, of = f & OPLP_OF, r;
    switch (cc >> 1) {
    case 0: r = f & OPLP_OF; break;
    case 1: r = f & OPLP_CF; break;
    case 2: r = f & OPLP_ZF; break;
    case 3: r = f & (OPLP_CF | OPLP_ZF); break;
    case 4: r = sf; break;
    case 5: r = f & OPLP_PF; break;
    case 6: r = sf != of; break;
    default: r = (f & OPLP_ZF) || sf != of; break;
    }
    return cc & 1 ? !r : r;
}
/* MOV reg,[disp] through DS: the bytes the CPU would read, or false when
 * the access could fault, touch a device page or another page. */
static bool opl_poll_load(struct opl_poll *p, uint32_t off, unsigned bytes, uint32_t *value)
{
    uint32_t linear;
    if (p->cs) {
        if (!dpmi_ptr(p->v, p->ds_sel, off, bytes, false, &linear)) return false;
    } else {
        if (off + bytes > 0x10000u) return false;
        linear = ((uint32_t)p->ds_sel << 4) + off;
    }
    const uint8_t *host;
    if (!opl_poll_page(p->v, linear, bytes, &host)) return false;
    uint32_t x = 0;
    for (unsigned i = 0; i < bytes; i++) x |= (uint32_t)host[i] << (8 * i);
    *value = x;
    return true;
}
/* Retire one instruction on the scratch state. OPLP_IN/OPLP_OUT: p->eip is
 * at an IN AL,DX/AL,imm8 or OUT DX,AL of an OPL alias (*port, *len),
 * nothing executed. */
static int opl_poll_step(struct opl_poll *p, uint16_t *port, unsigned *len)
{
    unsigned slot = p->eip & (OPLP_CACHE - 1);
    struct opl_insn *d = &p->cache[slot];
    if (!(p->cached & (1u << slot)) || d->eip != p->eip) {
        opl_poll_decode(p, p->eip, d);
        p->cached |= (uint16_t)(1u << slot);
    }
    unsigned size = d->size;
    uint32_t x;
    switch (d->kind) {
    case OPLK_IN_DX:
    case OPLK_IN_IMM:
    case OPLK_OUT_DX:
        *port = d->kind == OPLK_IN_IMM ? (uint16_t)d->imm : (uint16_t)p->r[2];
        if (p->mpu ? d->kind != OPLK_IN_DX || *port != DOSVM_MPU_BASE + 1 : !opl_poll_port(p->v, *port))
            return OPLP_STOP;
        *len = d->len;
        return d->kind == OPLK_OUT_DX ? OPLP_OUT : OPLP_IN;
    case OPLK_JCC: case OPLK_JMP: case OPLK_LOOP: {
        bool taken;
        if (d->kind == OPLK_JCC) taken = opl_poll_cond(p->flags, d->g);
        else if (d->kind == OPLK_JMP) taken = true;
        else {
            uint32_t count = opl_poll_get(p, 1, size);
            if (d->g == 0xE3) taken = !count;
            else {
                count = (count - 1) & (size == 4 ? UINT32_MAX : 0xFFFFu);
                opl_poll_set(p, 1, size, count);
                taken = count && (d->g == 0xE2 || (d->g == 0xE1) == !!(p->flags & OPLP_ZF));
            }
        }
        if (taken && !d->target_ok) return OPLP_STOP;
        p->eip = taken ? d->imm : p->eip + d->len;
        return OPLP_DONE;
    }
    case OPLK_NOP: break;
    case OPLK_INC: case OPLK_DEC: {
        uint32_t mask = size == 4 ? UINT32_MAX : size == 2 ? 0xFFFFu : 0xFFu;
        uint32_t sign = size == 4 ? 0x80000000u : size == 2 ? 0x8000u : 0x80u;
        uint32_t a = opl_poll_get(p, d->r1, size);
        x = (d->kind == OPLK_INC ? a + 1 : a - 1) & mask;
        opl_poll_set(p, d->r1, size, x);
        bool of = d->kind == OPLK_INC ? x == sign : a == sign;
        p->flags = (p->flags & ~(OPLP_ARITH & ~OPLP_CF)) | opl_poll_szp(x, size) |
            ((a ^ x ^ 1u) & OPLP_AF) | (of ? OPLP_OF : 0);
        p->undef = 0;
        break;
    }
    case OPLK_MOV_RR: opl_poll_set(p, d->r1, size, opl_poll_get(p, d->r2, size)); break;
    case OPLK_MOV_RI: opl_poll_set(p, d->r1, size, d->imm); break;
    case OPLK_LOAD:
        /* An MPU poll reads no memory: the PIT's BIOS tick (40:6Ch) and
         * other memory may change at a time the retired reads charge. */
        if (p->mpu || !opl_poll_load(p, d->imm, size, &x)) return OPLP_STOP;
        opl_poll_set(p, d->r1, size, x);
        break;
    case OPLK_ALU_RR: case OPLK_ALU_RI:
        x = opl_poll_alu(p, d->g, opl_poll_get(p, d->r1, size),
                         d->kind == OPLK_ALU_RR ? opl_poll_get(p, d->r2, size) : d->imm, size);
        if (d->write) opl_poll_set(p, d->r1, size, x);
        break;
    default: return OPLP_STOP;
    }
    p->eip += d->len;
    return OPLP_DONE;
}
/* The conditions of an exit retired without the ordinary tail, at the
 * boundary f: lean_before (no obligation to serve here) and lean_quiet
 * (none raised by the instruction, the PIT synchronized first). */
static bool opl_poll_quiet(struct dosvm *v, const struct v86_frame *f)
{
    uint32_t flags = irq_save();
    uint8_t reason = v->route_reason; /* ledger: a boundary check is not a route decision */
    bool quiet = lean_before(v, f) && lean_quiet(v, f);
    v->route_reason = reason;
    irq_restore(flags);
    return quiet;
}
static void opl_poll_commit(struct v86_frame *f, const struct opl_poll *p)
{
    f->tf.eax = p->r[0]; f->tf.ecx = p->r[1]; f->tf.edx = p->r[2]; f->tf.ebx = p->r[3];
    f->tf.ebp = p->r[5]; f->tf.esi = p->r[6]; f->tf.edi = p->r[7];
    f->tf.eip = p->eip; f->tf.eflags = p->flags;
}
/* f is the boundary after a retired access to an OPL alias (a status
 * read, or since fx-wc2-pmflags an index or data write; its exit has not
 * returned yet). Returns 0, or the device error of a further access (f
 * then at that access's boundary). */
static int dosvm_opl_poll(struct dosvm *v, struct v86_frame *f, const struct dpmi_seg *cs)
{
    if ((f->tf.eflags & V86_TF) || v->dpmi.dr7 || v->dpmi.return_steps || v->dpmi.return_step ||
        (v->frame_pm ? v->dpmi.shadow : v->monitor.shadow)) return 0;
    if (v->frame_pm != !!cs) return 0;
    struct opl_poll p;
    p.v = v; p.cs = cs; p.ds_sel = (uint16_t)(cs ? f->tf.ds : f->ds); p.big = cs && cs->big; p.mpu = false;
    if (!opl_poll_window(&p, f)) return 0;
    p.cached = 0;
    p.r[0] = f->tf.eax; p.r[1] = f->tf.ecx; p.r[2] = f->tf.edx; p.r[3] = f->tf.ebx;
    p.r[4] = f->tf.user_esp; p.r[5] = f->tf.ebp; p.r[6] = f->tf.esi; p.r[7] = f->tf.edi;
    p.eip = f->tf.eip; p.flags = f->tf.eflags; p.undef = 0;
    unsigned reads = 0, writes = 0, insns = 0;
    int error = 0;
    while (reads + writes < DOSVM_OPL_POLL_READS) {
        uint16_t port = 0;
        unsigned len = 0, gap = 0;
        int r;
        while ((r = opl_poll_step(&p, &port, &len)) == OPLP_DONE)
            if (++gap > DOSVM_OPL_POLL_GAP) break;
        /* The boundary f (after the previous read) is tested only now: a
         * lone status read pays the decode, not the PIT and PIC checks. */
        if ((r != OPLP_IN && r != OPLP_OUT) || p.undef || !opl_poll_quiet(v, f)) break;
        bool write = r == OPLP_OUT;
        opl_poll_commit(f, &p);
        insns += gap;
        uint32_t value = f->tf.eax;
        int e = 0;
        if (!dosvm_io_hot(v, port, 1, write, &value, &e)) break;
        if (e) { error = e; break; }
        if (!write) f->tf.eax = p.r[0] = (f->tf.eax & ~0xFFu) | (value & 0xFFu);
        f->tf.eip = p.eip += len;
        if (write) writes++; else reads++;
        insns++;
        if (!v->frame_pm) v->monitor.stats.insn[write ? V86_OUT : V86_IN]++;
    }
    if (reads + writes) v->perf.oplpoll.runs++;
    v->perf.oplpoll.reads += reads;
    v->perf.oplpoll.writes += writes;
    v->perf.oplpoll.insns += insns;
    return error;
}
