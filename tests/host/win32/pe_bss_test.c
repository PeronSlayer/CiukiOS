/* fx-inst-engines round 3: a section whose PointerToRawData is 0 has no file data and stays zero-filled
 * (Wine 10.0 dlls/ntdll/unix/virtual.c map_image_into_view), whatever its SizeOfRawData says. Setup
 * Factory 5's VIC32.DLL has such a .bss (SizeOfRawData 0x800): copied from offset 0 it held the MZ header.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../sdk/pe/pe.h"
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "pe bss line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }
int main(void) {
    static uint8_t f[0x600], image[0x3000];
    memcpy(f, "MZ", 2);
    memcpy(f + 0x40, "This program cannot be run in DOS mode.", 39);   /* the stub's text */
    put32(f + 60, 0x80);
    uint8_t *pe = f + 0x80, *o = pe + 24;
    put32(pe, 0x4550); put16(pe + 4, 0x14c); put16(pe + 6, 2); put16(pe + 20, 224); put16(pe + 22, 0x2102);
    put16(o, 0x10b); put32(o + 16, 0x1000); put32(o + 28, 0x10000000); put32(o + 32, 0x1000); put32(o + 36, 0x200);
    put32(o + 56, 0x3000); put32(o + 60, 0x400); put16(o + 68, 2); put32(o + 92, 16);
    uint8_t *t = o + 224;
    memcpy(t, ".text", 5); put32(t + 8, 0x10); put32(t + 12, 0x1000); put32(t + 16, 0x200); put32(t + 20, 0x400);
    put32(t + 36, 0x60000020);
    t += 40;
    memcpy(t, ".bss", 4); put32(t + 8, 0x798); put32(t + 12, 0x2000); put32(t + 16, 0x200); put32(t + 20, 0);
    put32(t + 36, 0xc0000080);
    f[0x400] = 0xc3;   /* ret */
    struct pe_image p;
    struct pe_error e;
    CHECK(pe_parse(&p, f, sizeof(f), &e, 0));
    CHECK(pe_copy_image(&p, image));
    CHECK(image[0x1000] == 0xc3);
    for (unsigned i = 0; i < 0x1000; i++)
        CHECK(!image[0x2000 + i]);   /* not "MZ..." */
    puts("PASS fx-inst-engines PE section without file data (PointerToRawData 0) zero-filled");
    return 0;
}
