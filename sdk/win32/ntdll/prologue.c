/* fx-safedisc round 7: the prologue share of KERNEL32, USER32 and GDI32,
 * measured when they load in a traced process, so the trial log shows it.
 *
 * SafeDisc 2.x "analyze[s] the API code" of every named export of
 * kernel32, user32 and gdi32 and fails ("debugger detected", or
 * ExitProcess(0xFEEDFACE)) when the share of exports with a call within
 * their first 8 instructions reaches 0x3C (60 %) in any of them: Wine bug
 * 10273 (A. Focht, 2007), comments 0, 8, 9, 16, 18, "it is the fact that
 * there is a call at all"; Wine bug 27349 (2011-2012), comments 4, 9, 14,
 * 20, 22, "counting decoded/disassembled _instructions_, not bytes". The
 * exact decoder SafeDisc uses is not public, so two counts are kept: a
 * call among the first 8 instructions decoded linearly (call), and a call
 * before the first RET or JMP among them (before_stop, the count of the
 * llvm-objdump approximation of round 6). Nothing here reads more than
 * the export table and 8 instructions per export; the record carries the
 * counts only, never code bytes.
 *
 * The length decoder follows the IA-32 opcode maps of the Intel SDM
 * Vol. 2, Appendix A ("Opcode Map", one-byte and two-byte tables, the 0F 38
 * and 0F 3A three-byte escapes) and 2.1 ("Instruction Format": prefixes,
 * ModR/M, SIB, displacement, immediate; Table 2-1 and 2-2 for the 16- and
 * 32-bit addressing forms), in 32-bit code: prefixes 66h and 67h select the
 * 16-bit operand and address sizes.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/ldr.h>
#include <ciuki/abi.h>
#include <w32/services.h>
#include "prologue.h"

/* One-byte map, 16 opcodes a row. n none, m ModR/M, b imm8, w imm16,
 * z imm16/32 (operand size), B ModR/M+imm8, Z ModR/M+imm16/32, p prefix,
 * e 0F escape, E ENTER (imm16+imm8), a far pointer (imm16/32 + imm16),
 * o moffs (address size), g group 3 (TEST takes an immediate: /0 and /1). */
static const char map1[] =
    "mmmmbznnmmmmbzne" "mmmmbznnmmmmbznn" "mmmmbzpnmmmmbzpn" "mmmmbzpnmmmmbzpn"
    "nnnnnnnnnnnnnnnn" "nnnnnnnnnnnnnnnn" "nnmmppppzZbBnnnn" "bbbbbbbbbbbbbbbb"
    "BZBBmmmmmmmmmmmm" "nnnnnnnnnnannnnn" "oooonnnnbznnnnnn" "bbbbbbbbzzzzzzzz"
    "BBwnmmBZEnwnnbnn" "mmmmbbnnmmmmmmmm" "bbbbbbbbzzabnnnn" "pnppnnggnnnnnnmm";
/* Two-byte map (0F xx): x undefined, 8 the 0F 38 escape (ModR/M), 3 the
 * 0F 3A escape (ModR/M+imm8); 0F 0F is 3DNow! (ModR/M, then an imm8 suffix),
 * 0F A6/A7 VIA PadLock (ModR/M), 0F 78 VMREAD, or with 66h/F2h AMD
 * EXTRQ/INSERTQ (ModR/M+imm8+imm8, AMD64 APM Vol. 4). */
static const char map2[] =
    "mmmmxnnnnnxnxmnB" "mmmmmmmmmmmmmmmm" "mmmmmxmxmmmmmmmm" "nnnnnnxn8x3xxxxx"
    "mmmmmmmmmmmmmmmm" "mmmmmmmmmmmmmmmm" "mmmmmmmmmmmmmmmm" "BBBBmmmnmmxxmmmm"
    "zzzzzzzzzzzzzzzz" "mmmmmmmmmmmmmmmm" "nnnmBmmmnnnmBmmm" "mmmmmmmmmmBmmmmm"
    "mmBmBBBmnnnnnnnn" "mmmmmmmmmmmmmmmm" "mmmmmmmmmmmmmmmm" "mmmmmmmmmmmmmmmm";
_Static_assert(sizeof(map1) == 257 && sizeof(map2) == 257, "opcode maps");

static int prefix(uint8_t b) {
    return b == 0xf0 || b == 0xf2 || b == 0xf3 || b == 0x2e || b == 0x36 || b == 0x3e ||
           b == 0x26 || b == 0x64 || b == 0x65 || b == 0x66 || b == 0x67;
}
unsigned w32_x86_length(const uint8_t *code, unsigned avail, unsigned *kind) {
    unsigned i = 0, op16 = 0, ad16 = 0, rep2 = 0, reg = 0;
    *kind = W32_X86_OTHER;
    if (avail > 15)
        avail = 15;
    while (i < avail && prefix(code[i])) {
        if (code[i] == 0x66) op16 = 1;
        if (code[i] == 0x67) ad16 = 1;
        if (code[i] == 0xf2) rep2 = 1;
        i++;
    }
    if (i >= avail)
        return 0;
    uint8_t op = code[i++];
    char type = map1[op];
    int two = 0;
    if (type == 'e') {
        if (i >= avail)
            return 0;
        uint8_t op2 = code[i++];
        two = 1;
        type = map2[op2];
        if (op2 == 0x78 && (op16 || rep2) && i < avail && code[i] >= 0xc0)
            type = 'W'; /* EXTRQ/INSERTQ xmm, imm8, imm8: register form only */
        if (type == '8' || type == '3') {
            if (i >= avail)
                return 0;
            i++;
            type = type == '8' ? 'm' : 'B';
        }
    }
    if (type == 'x' || type == 'p')
        return 0;
    if (type == 'm' || type == 'B' || type == 'Z' || type == 'g' || type == 'W') {
        if (i >= avail)
            return 0;
        uint8_t modrm = code[i++];
        unsigned mod = modrm >> 6, rm = modrm & 7;
        reg = (modrm >> 3) & 7;
        if (ad16) {
            if (mod == 0 && rm == 6) i += 2;
            else if (mod == 1) i += 1;
            else if (mod == 2) i += 2;
        } else {
            if (mod != 3 && rm == 4) {
                if (i >= avail)
                    return 0;
                uint8_t sib = code[i++];
                if (mod == 0 && (sib & 7) == 5) i += 4;
            }
            if (mod == 0 && rm == 5) i += 4;
            else if (mod == 1) i += 1;
            else if (mod == 2) i += 4;
        }
    }
    unsigned z = op16 ? 2 : 4;
    switch (type) {
    case 'b': case 'B': i += 1; break;
    case 'w': case 'W': i += 2; break;
    case 'z': case 'Z': i += z; break;
    case 'E': i += 3; break;
    case 'a': i += z + 2; break;
    case 'o': i += ad16 ? 2 : 4; break;
    case 'g': if (reg < 2) i += op == 0xf6 ? 1 : z; break;
    default: break;
    }
    if (i > avail)
        return 0;
    if (!two) {
        if (op == 0xe8 || op == 0x9a || (op == 0xff && (reg == 2 || reg == 3))) *kind = W32_X86_CALL;
        else if (op == 0xe9 || op == 0xeb || op == 0xea || (op == 0xff && (reg == 4 || reg == 5))) *kind = W32_X86_JMP;
        else if (op == 0xc2 || op == 0xc3 || op == 0xca || op == 0xcb) *kind = W32_X86_RET;
    }
    return i;
}

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static int inside(const struct pe_image *pe, uint32_t rva, uint32_t n) { return rva <= pe->size && n <= pe->size - rva; }
/* The bytes left in RVA's executable section, or 0 outside one
 * (IMAGE_SCN_CNT_CODE 0x20 or IMAGE_SCN_MEM_EXECUTE 0x20000000). */
static uint32_t code_left(const struct pe_image *pe, uint32_t rva) {
    for (unsigned k = 0; k < pe->section_count && k < 96; k++) {
        const struct pe_section *s = &pe->sections[k];
        if (rva >= s->rva && rva - s->rva < s->span && (s->flags & 0x20000020u)) {
            uint32_t left = s->span - (rva - s->rva);
            return inside(pe, rva, left) ? left : (rva < pe->size ? pe->size - rva : 0);
        }
    }
    return 0;
}
int w32_prologue_share(const struct pe_image *pe, struct w32_prologue_share *out) {
    *out = (struct w32_prologue_share){0};
    if (!pe || !pe->image)
        return 0;
    uint32_t dir = pe->dirs[0].rva, dir_size = pe->dirs[0].size;
    if (!dir || !inside(pe, dir, 40))
        return 0;
    const uint8_t *e = pe->image + dir;
    uint32_t functions = rd32(e + 20), names = rd32(e + 24), table = rd32(e + 28), name_table = rd32(e + 32),
             ordinals = rd32(e + 36);
    if (functions > 65536 || names > 65536 || !inside(pe, table, functions * 4) || !inside(pe, name_table, names * 4) ||
        !inside(pe, ordinals, names * 2))
        return 0;
    for (uint32_t n = 0; n < names; n++) {
        const uint8_t *o = pe->image + ordinals + 2 * n;
        uint32_t index = (uint32_t)o[0] | (uint32_t)o[1] << 8;
        if (index >= functions)
            continue;
        uint32_t rva = rd32(pe->image + table + 4 * index);
        if (rva >= dir && rva - dir < dir_size)
            continue; /* a forwarder */
        out->exports++;
        uint32_t left = code_left(pe, rva);
        if (!left)
            continue;
        out->analysed++;
        const uint8_t *code = pe->image + rva;
        unsigned at = 0, decoded = 0, call = 0, stop = 0, before = 0;
        for (; decoded < W32_PROLOGUE_WINDOW; decoded++) {
            unsigned kind, length = at < left ? w32_x86_length(code + at, left - at < 15 ? left - at : 15, &kind) : 0;
            if (!length)
                break;
            if (kind == W32_X86_CALL) {
                call = 1;
                if (!stop) before = 1;
            } else if (kind == W32_X86_JMP || kind == W32_X86_RET)
                stop = 1;
            at += length;
        }
        out->call += call;
        out->before_stop += before;
        if (decoded < W32_PROLOGUE_WINDOW)
            out->undecoded++;
    }
    return 1;
}

/* ---- the record ----------------------------------------------------------
 * "[win32] protect pid=P tid=T site=prologue-share detail=dll-NAME:exports-N:
 * analysed-N:call-N:beforestop-N:undecoded-N:percent-N" (decimal), percent
 * the call share of the analysed exports, once per load of KERNEL32, USER32
 * or GDI32 in a traced process (kernel diagnostics.c w32_protect_note: the
 * SafeDisc process, shim secdrv@1, and the processes it creates). Whether
 * the process is traced is asked once with the "query" check, which the
 * kernel answers without logging; an untraced process asks once in its
 * life and measures nothing. */
static int prologue_state; /* 0 unknown, 1 traced, -1 untraced */
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int core_dll(const char *name) {
    static const char *const core[] = {"kernel32.dll", "user32.dll", "gdi32.dll"};
    const char *base = name;
    for (const char *p = name; *p; p++)
        if (*p == '/' || *p == '\\') base = p + 1;
    for (unsigned k = 0; k < 3; k++) {
        const char *a = base, *b = core[k];
        while (*a && *b && lower((uint8_t)*a) == *b) a++, b++;
        if (!*a && !*b) return (int)k + 1;
    }
    return 0;
}
static unsigned put(char *out, unsigned at, unsigned cap, const char *s) {
    while (*s && at + 1 < cap) out[at++] = *s++;
    out[at] = 0;
    return at;
}
static unsigned put_number(char *out, unsigned at, unsigned cap, uint32_t n) {
    char digits[12];
    unsigned k = 0;
    do digits[k++] = (char)('0' + n % 10); while ((n /= 10) && k < sizeof(digits));
    while (k && at + 1 < cap) out[at++] = digits[--k];
    out[at] = 0;
    return at;
}
/* The record's status (kernel abi.h CIUKI_W32_DIAG_PROTECT_*), or 0. */
static uint32_t protect_send(const char *check) {
    struct ciuki_w32_diagnostic a = {.header = {1, sizeof(a), W32_DIAGNOSTIC, 0}, .kind = 1};
    unsigned at = put((char *)a.payload, 0, sizeof(a.payload), "protect check=");
    at = put((char *)a.payload, at, sizeof(a.payload), check);
    put((char *)a.payload, at, sizeof(a.payload), " module=ntdll.dll");
    return w32_ciuki_call(&a, sizeof(a)) ? 0 : a.status;
}
void w32_prologue_note(const struct pe_image *pe, const char *name) {
    int dll = name ? core_dll(name) : 0;
    if (!dll || __atomic_load_n(&prologue_state, __ATOMIC_RELAXED) < 0)
        return;
    if (!__atomic_load_n(&prologue_state, __ATOMIC_RELAXED)) {
        uint32_t status = protect_send("query");
        if (status != CIUKI_W32_DIAG_PROTECT_TRACED && status != CIUKI_W32_DIAG_PROTECT_UNTRACED)
            return; /* not yet configured: asked again at the next load */
        __atomic_store_n(&prologue_state, status == CIUKI_W32_DIAG_PROTECT_TRACED ? 1 : -1, __ATOMIC_RELAXED);
        if (status != CIUKI_W32_DIAG_PROTECT_TRACED)
            return;
    }
    struct w32_prologue_share s;
    char check[128];
    unsigned at = put(check, 0, sizeof(check), "prologue-share:dll-");
    at = put(check, at, sizeof(check), dll == 1 ? "kernel32.dll" : dll == 2 ? "user32.dll" : "gdi32.dll");
    if (!w32_prologue_share(pe, &s)) {
        put(check, at, sizeof(check), ":exports-none");
        protect_send(check);
        return;
    }
    const char *names[] = {":exports-", ":analysed-", ":call-", ":beforestop-", ":undecoded-", ":percent-"};
    uint32_t values[] = {s.exports, s.analysed, s.call, s.before_stop, s.undecoded,
                         /* 32-bit: call <= analysed <= 65536 (w32_prologue_share); the H1 host adapter links no __udivdi3 */
                         s.analysed ? s.call * 100u / s.analysed : 0};
    for (unsigned k = 0; k < 6; k++) {
        at = put(check, at, sizeof(check), names[k]);
        at = put_number(check, at, sizeof(check), values[k]);
    }
    protect_send(check);
}
