/* Execute the actual AREAMEM.COM instructions against independent service
 * doubles. Checks the fixture's success/failure control flow, arguments and
 * releases; protected-mode and production allocator qualification is runtime.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <x86emu.h>

static unsigned calls, fail_at, released, exited, exit_code, count;
static char record[80];
static unsigned char extended[1024];
static x86emu_memio_handler_t memory;
static void segment(x86emu_t *e, unsigned index, unsigned value)
{ x86emu_set_seg_register(e, e->x86.seg + index, value); }
static unsigned io(x86emu_t *e, u32 address, u32 *value, unsigned type)
{
    if ((type & ~0xffu) == X86EMU_MEMIO_O) {
        assert(address == 0xe9 && count + 1 < sizeof(record));
        record[count++] = (char)*value; record[count] = 0; return 0;
    }
    return memory(e, address, value, type);
}
static int interrupt(x86emu_t *e, u8 number, unsigned type)
{
    assert(!(type & INTR_TYPE_FAULT));
    if (number == 0x21 && e->x86.R_AH == 0x4c) {
        exited = 1; exit_code = e->x86.R_AL; x86emu_stop(e); return 1;
    }
    unsigned fail = ++calls == fail_at;
    e->x86.R_FLG &= ~1u;
    switch (number) {
    case 0x21:
        assert(e->x86.R_AH == 0x4a || e->x86.R_AH == 0x48);
        if (fail) e->x86.R_FLG |= 1;
        else if (e->x86.R_AH == 0x48) { assert(e->x86.R_BX == 2); e->x86.R_AX = 0x3000; }
        break;
    case 0x67:
        switch (e->x86.R_AH) {
        case 0x41: e->x86.R_BX = 0xe000; break;
        case 0x43: assert(e->x86.R_BX == 1); e->x86.R_DX = 5; break;
        case 0x44:
            assert(e->x86.R_DX == 5 && e->x86.R_AL == 0);
            assert(e->x86.R_BX == 0 || e->x86.R_BX == 0xffff);
            if (e->x86.R_BX == 0xffff) assert(x86emu_read_word(e, 0xe0000) == 0x5aa5);
            break;
        case 0x45: assert(e->x86.R_DX == 5); if (!fail) released |= 1; break;
        default: assert(0);
        }
        e->x86.R_AH = fail ? 0x80 : 0;
        break;
    case 0x2f:
        if (e->x86.R_AX == 0x4300) e->x86.R_AL = fail ? 0 : 0x80;
        else if (e->x86.R_AX == 0x4310) {
            segment(e, R_ES_INDEX, fail ? 0 : 0xf000); e->x86.R_BX = 0;
            /* 4310h has no failure return in XMS; omit this failpoint. */
            assert(!fail);
        } else {
            assert(e->x86.R_AX == 0x1687);
            e->x86.R_AX = fail ? 1 : 0; e->x86.R_SI = 2;
            segment(e, R_ES_INDEX, 0xf000); e->x86.R_DI = 16;
        }
        break;
    case 0xf1: /* XMS's far-call entry stub: INT F1; RETF */
        switch (e->x86.R_AH) {
        case 0x09: assert(e->x86.R_DX == 1); e->x86.R_DX = 7; break;
        case 0x0b: {
            unsigned p = e->x86.R_DS_BASE + e->x86.R_SI;
            unsigned n = x86emu_read_dword(e, p), src = x86emu_read_word(e, p + 4), dst = x86emu_read_word(e, p + 10);
            unsigned from = x86emu_read_dword(e, p + 6), to = x86emu_read_dword(e, p + 12);
            assert(n == 4 && ((src == 0 && dst == 7) || (src == 7 && dst == 0)));
            if (!src) from = (from >> 16) * 16 + (from & 0xffff);
            if (!dst) to = (to >> 16) * 16 + (to & 0xffff);
            if (!fail) for (unsigned k = 0; k < n; k++) {
                unsigned byte = src ? extended[from + k] : x86emu_read_byte(e, from + k);
                if (dst) extended[to + k] = (unsigned char)byte; else x86emu_write_byte(e, to + k, byte);
            }
            break;
        }
        case 0x0a: assert(e->x86.R_DX == 7); if (!fail) released |= 2; break;
        case 0x10: assert(e->x86.R_DX == 16); e->x86.R_BX = 0xd000; e->x86.R_DX = 16; break;
        case 0x11:
            assert(e->x86.R_DX == 0xd000 && x86emu_read_word(e, 0xd0000) == 0xa55a);
            if (!fail) released |= 4;
            break;
        default: assert(0);
        }
        e->x86.R_AX = fail ? 0 : 1;
        break;
    case 0xf2: /* DPMI entry double: instruction-flow test stays real mode. */
        if (fail) e->x86.R_FLG |= 1;
        break;
    case 0x31:
        switch (e->x86.R_AX) {
        case 0x0100: assert(e->x86.R_BX == 16); e->x86.R_AX = e->x86.R_DX = 0x5000; break;
        case 0x0002: assert(e->x86.R_BX == 0x5000); e->x86.R_AX = 0x5000; break;
        case 0x0101: assert(e->x86.R_DX == 0x5000); if (!fail) released |= 8; break;
        default: assert(0);
        }
        if (fail) e->x86.R_FLG |= 1;
        break;
    default: assert(0);
    }
    return 1;
}
static unsigned execute(const unsigned char *com, size_t size, unsigned failure)
{
    calls = released = exited = exit_code = count = 0; record[0] = 0; fail_at = failure;
    memset(extended, 0, sizeof(extended));
    x86emu_t *e = x86emu_new(X86EMU_PERM_RWX, X86EMU_PERM_RW); assert(e);
    memory = x86emu_set_memio_handler(e, io);
    x86emu_set_intr_handler(e, interrupt);
    for (unsigned i = 0; i < size; i++) x86emu_write_byte(e, 0x10100 + i, com[i]);
    for (unsigned i = 0; i < 2; i++) {
        unsigned at = 0xf0000 + i * 16;
        x86emu_write_byte(e, at, 0xcd); x86emu_write_byte(e, at + 1, 0xf1 + i); x86emu_write_byte(e, at + 2, 0xcb);
    }
    segment(e, R_CS_INDEX, 0x1000); segment(e, R_DS_INDEX, 0x1000);
    segment(e, R_SS_INDEX, 0x1000); segment(e, R_ES_INDEX, 0x1000);
    e->x86.R_IP = 0x100; e->x86.R_SP = 0xfffe; e->x86.R_FLG = 0x202; e->max_instr = 100000;
    x86emu_run(e, X86EMU_RUN_MAX_INSTR);
    assert(exited);
    if (failure) { assert(exit_code == 1 && !strcmp(record, "AREAMEM FAIL\n")); }
    else { assert(exit_code == 0 && released == 15 && !strcmp(record, "AREAMEM PASS\n")); }
    unsigned total = calls; x86emu_done(e); return total;
}
int main(int argc, char **argv)
{
    assert(argc == 2); unsigned char com[4096]; FILE *f = fopen(argv[1], "rb"); assert(f);
    size_t size = fread(com, 1, sizeof(com), f); assert(!ferror(f) && feof(f)); fclose(f);
    unsigned total = execute(com, size, 0);
    for (unsigned i = 1; i <= total; i++) if (i != 8) execute(com, size, i); /* XMS 4310h cannot fail */
    printf("PASS AREAMEM instruction flow: %u services, %u injected failures\n", total, total - 1);
    fflush(stdout);
    return 0;
}
