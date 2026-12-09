/* fx-safedisc round 7: the prologue share of KERNEL32, USER32 and GDI32
 * measured at their load in a traced process (prologue.c).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_W32_PROLOGUE_H
#define CIUKI_W32_PROLOGUE_H
#include <stdint.h>
struct pe_image;
/* Instruction classes the share needs (IA-32 one-byte map: CALL E8, 9A,
 * FF /2, FF /3; JMP E9, EB, EA, FF /4, FF /5; RET C2, C3, CA, CB). */
enum { W32_X86_OTHER, W32_X86_CALL, W32_X86_JMP, W32_X86_RET };
/* The length (1-15) of the IA-32 instruction at CODE in 32-bit code, or 0
 * when it is not decoded (an opcode the map leaves undefined, or AVAIL
 * bytes end first); *KIND receives its class. */
unsigned w32_x86_length(const uint8_t *code, unsigned avail, unsigned *kind);
#define W32_PROLOGUE_WINDOW 8u
struct w32_prologue_share {
    uint32_t exports;    /* named exports that are not forwarders */
    uint32_t analysed;   /* of them, in an executable section */
    uint32_t call;       /* a call in the first 8 instructions, decoded linearly */
    uint32_t before_stop; /* a call before any RET or JMP in the first 8 */
    uint32_t undecoded;  /* the 8 instructions could not all be decoded */
};
/* The share of IMAGE's named exports (PE export directory). 0 when the
 * image has no readable export directory. */
int w32_prologue_share(const struct pe_image *image, struct w32_prologue_share *out);
/* The loader's hook (sdk/win32/ldr/loader.c): KERNEL32, USER32 or GDI32
 * mapped in a traced process gets one "[win32] protect" record. */
void w32_prologue_note(const struct pe_image *image, const char *name);
#endif
