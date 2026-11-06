/* SPDX-License-Identifier: MIT
 * G13 (ER-1, SY-8): text of a native program fault for the "illegal
 * operation" dialog's Details panel and for the crash file. Header-only so
 * the dialog (client.c) and the file writer (win32_crash.c) share one
 * layout. The record is W32_REPORT_NATIVE_FAULT of <ciuki/w32_diagnostics.h>:
 * code = vector | error code << 8, offset = faulting address. */
#ifndef DESK_FAULT_TEXT_H
#define DESK_FAULT_TEXT_H
#include <stdint.h>
#include <stdio.h>
#include <ciuki/w32_diagnostics.h>

static inline const char *desk_fault_vector_name(uint32_t vector)
{
    switch (vector) {
    case 0: return "divide error";
    case 6: return "invalid opcode";
    case 13: return "general protection fault";
    case 14: return "page fault";
    case 16: return "floating-point error";
    case 17: return "alignment check";
    case 19: return "SIMD floating-point exception";
    default: return "processor exception";
    }
}
/* One line: what happened, in words (also the crash file's second block). */
static inline int desk_native_fault_what(const struct ciuki_w32_fault *f, char *out, size_t cap)
{
    uint32_t vector = f->code & 0xffu, error = f->code >> 8;
    if (vector == 14)
        return snprintf(out, cap, "Page fault: %s of %s address %08X",
                        error & 2 ? "write" : "read", error & 1 ? "protected" : "unmapped", f->offset);
    if (vector == 13)
        return snprintf(out, cap, "General protection fault (selector %04X)", error & 0xffffu);
    return snprintf(out, cap, "%s", desk_fault_vector_name(vector));
}
/* Details panel, at most about 520 bytes; returns the length or a negative
 * value on truncation. */
static inline int desk_native_fault_text(const struct ciuki_w32_fault *f, char *out, size_t cap)
{
    char what[96];
    desk_native_fault_what(f, what, sizeof(what));
    int n = snprintf(out, cap,
        "Program: %.63s (PID %u, thread %u)\n%s\nException: %02X, error code %06X\nEIP: %08X\n"
        "EAX: %08X  EBX: %08X  ECX: %08X\nEDX: %08X  ESI: %08X  EDI: %08X\nEBP: %08X  ESP: %08X  EFLAGS: %08X\nStack:",
        f->exe, f->pid, f->tid, what, f->code & 0xffu, f->code >> 8, f->eip,
        f->registers[0], f->registers[1], f->registers[2], f->registers[3], f->registers[4], f->registers[5],
        f->registers[6], f->registers[7], f->registers[8]);
    for (unsigned i = 0; i < 8 && n > 0 && (size_t)n < cap; i++) {
        int k = f->valid & (1u << i) ? snprintf(out + n, cap - (size_t)n, "%s%08X", i % 4 ? " " : "\n", f->stack[i])
                                     : snprintf(out + n, cap - (size_t)n, "%s????????", i % 4 ? " " : "\n");
        if (k < 0 || (size_t)k >= cap - (size_t)n) return -1;
        n += k;
    }
    return n > 0 && (size_t)n < cap ? n : -1;
}
/* f5-19b: W32_REPORT_WIN16_FAULT carries the frozen 64-byte Win16 record
 * (<ciuki/w32_win16.h>, ABI rows in tests/host/abi_layout_test.c) in
 * `module`; decoded by offset so the desktop needs no kernel header. */
static inline uint32_t desk_w16_u32(const char *m, unsigned at)
{ const unsigned char *b = (const unsigned char *)m + at; return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
static inline uint16_t desk_w16_u16(const char *m, unsigned at)
{ const unsigned char *b = (const unsigned char *)m + at; return (uint16_t)(b[0] | b[1] << 8); }
static inline int desk_w16_stack(const struct ciuki_w32_fault *f, char *out, size_t cap, int n);
static inline int desk_win16_fault_text(const struct ciuki_w32_fault *f, char *out, size_t cap)
{
    const char *r = f->module;
    char module[9] = {0}, thunk[9] = {0};
    for (unsigned i = 0; i < 8; i++) { module[i] = r[28 + i]; thunk[i] = r[40 + i]; }
    char what[96];
    struct ciuki_w32_fault native = *f;
    desk_native_fault_what(&native, what, sizeof(what));
    /* A USE32 frame (f5-19e) gets 32-bit names and widths. */
    if (f->eip > 0xffffu || f->registers[7] > 0xffffu) {
        int n = snprintf(out, cap,
            "Program: %.63s (PID %u, thread %u)\n16-bit module: %.8s, segment %u\n%s\n"
            "CS:EIP %04X:%08X  SS:ESP %04X:%08X  DS %04X  ES %04X\n"
            "EAX %08X  EBX %08X  ECX %08X  EDX %08X\nESI %08X  EDI %08X  EBP %08X  EFLAGS %08X\n"
            "Last call: %.8s.%u\nGroup %u, generation %u",
            f->exe, f->pid, f->tid, module[0] ? module : "?", (unsigned char)r[37], what,
            desk_w16_u16(r, 16), f->eip, desk_w16_u16(r, 20), f->registers[7], desk_w16_u16(r, 24), desk_w16_u16(r, 26),
            f->registers[0], f->registers[1], f->registers[2], f->registers[3], f->registers[4], f->registers[5],
            f->registers[6], f->registers[8], thunk[0] ? thunk : "-", desk_w16_u16(r, 38), desk_w16_u32(r, 56),
            desk_w16_u32(r, 60));
        return desk_w16_stack(f, out, cap, n);
    }
    int n = snprintf(out, cap,
        "Program: %.63s (PID %u, thread %u)\n16-bit module: %.8s, segment %u\n%s\n"
        "CS:IP %04X:%04X  SS:SP %04X:%04X  DS %04X  ES %04X\n"
        "AX %04X  BX %04X  CX %04X  DX %04X  SI %04X  DI %04X  BP %04X  FLAGS %04X\n"
        "Last call: %.8s.%u\nGroup %u, generation %u",
        f->exe, f->pid, f->tid, module[0] ? module : "?", (unsigned char)r[37], what,
        desk_w16_u16(r, 16), desk_w16_u16(r, 18), desk_w16_u16(r, 20), desk_w16_u16(r, 22),
        desk_w16_u16(r, 24), desk_w16_u16(r, 26),
        f->registers[0] & 0xffffu, f->registers[1] & 0xffffu, f->registers[2] & 0xffffu, f->registers[3] & 0xffffu,
        f->registers[4] & 0xffffu, f->registers[5] & 0xffffu, f->registers[6] & 0xffffu, f->registers[8] & 0xffffu,
        thunk[0] ? thunk : "-", desk_w16_u16(r, 38), desk_w16_u32(r, 56), desk_w16_u32(r, 60));
    return desk_w16_stack(f, out, cap, n);
}
/* The eight dwords captured at SS:SP (review 1442): unreadable ones as ????????. */
static inline int desk_w16_stack(const struct ciuki_w32_fault *f, char *out, size_t cap, int n)
{
    if (n > 0 && (size_t)n < cap) {
        int k = snprintf(out + n, cap - (size_t)n, "\nStack (SS:SP):");
        if (k < 0 || (size_t)k >= cap - (size_t)n) return -1;
        n += k;
    }
    for (unsigned i = 0; i < 8 && n > 0 && (size_t)n < cap; i++) {
        int k = f->valid & (1u << i) ? snprintf(out + n, cap - (size_t)n, "%s%08X", i % 4 ? " " : "\n", f->stack[i])
                                     : snprintf(out + n, cap - (size_t)n, "%s????????", i % 4 ? " " : "\n");
        if (k < 0 || (size_t)k >= cap - (size_t)n) return -1;
        n += k;
    }
    return n > 0 && (size_t)n < cap ? n : -1;
}
#endif
