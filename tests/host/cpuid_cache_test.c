/* fx-aboutui: CPUID cache decoding (ciuki/cpuid_cache.h) against Intel AP-485 table 3-7 and AMD 20734
 * sections 2.4 and 2.5. SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <ciuki/cpuid_cache.h>

static struct cpu_cache_kb leaf2(uint32_t a, uint32_t b, uint32_t c, uint32_t d, unsigned family, unsigned model, unsigned *again)
{
    struct cpu_cache_kb k = {0, 0, 0, 0};
    uint32_t r[4] = {a, b, c, d};
    unsigned n = cpu_cache_leaf2(&k, r, family, model);
    if (again) *again = n;
    return k;
}
int main(void)
{
    unsigned again;
    /* Pentium III-M (Tualatin, family 6 model 11): 01h 02h 03h TLBs, 0Ch L1D 16 KB, 08h L1I 16 KB, 83h L2 512 KB. */
    struct cpu_cache_kb k = leaf2(0x03020101, 0, 0, 0x0C040883, 6, 11, &again);
    assert(again == 1 && k.l1d == 16 && k.l1i == 16 && k.l2 == 512 && !k.l3);
    /* Pentium III (Coppermine): 82h = 256 KB L2. Katmai: 43h = 512 KB L2. */
    k = leaf2(0x03020101, 0, 0, 0x0C040882, 6, 8, NULL); assert(k.l2 == 256 && k.l1d == 16 && k.l1i == 16);
    k = leaf2(0x03020101, 0, 0, 0x0C040843, 6, 7, NULL); assert(k.l2 == 512);
    /* Pentium 4 (table 3-8: 66h L1D 8 KB, 7Ah L2 256 KB, 70h trace cache, 40h no L3); the trace cache is not a KB size. */
    k = leaf2(0x665B5001, 0, 0, 0x007A7040, 15, 0, NULL); assert(k.l1d == 8 && !k.l1i && k.l2 == 256 && !k.l3);
    /* Third-level and large descriptors; 49h is L3 except on family 6 model 0Fh. */
    k = leaf2(0x00000001 | 0x23u << 8, 0, 0, 0, 15, 2, NULL); assert(k.l3 == 1024);
    k = leaf2(0x00000001 | 0x49u << 8, 0, 0, 0, 15, 6, NULL); assert(k.l3 == 4096 && !k.l2);
    k = leaf2(0x00000001 | 0x49u << 8, 0, 0, 0, 6, 15, NULL); assert(k.l2 == 4096 && !k.l3);
    /* A register with bit 31 set holds no descriptors; AL is not a descriptor even when it looks like one. */
    k = leaf2(0x00000043, 0, 0, 0x80000000u | 0x0C040883u, 6, 11, NULL); assert(!k.l2 && !k.l1d);
    k = leaf2(0x00000043u, 0, 0, 0, 6, 7, &again); assert(again == 0x43 && !k.l2);
    /* Unknown, TLB and prefetch descriptors change nothing. */
    k = leaf2(0x03020101, 0xB4B3F0F1u, 0x5B5C5D50u, 0, 6, 11, NULL); assert(!(k.l1d | k.l1i | k.l2 | k.l3));
    /* AMD Athlon (family 6 model 4): 8000_0005h ECX/EDX = 64 KB, 8000_0006h ECX = 256 KB. */
    k = (struct cpu_cache_kb){0, 0, 0, 0};
    cpu_cache_amd_l1(&k, 0x40020140u, 0x40010140u); cpu_cache_amd_l2(&k, 0x01004140u);
    assert(k.l1d == 64 && k.l1i == 64 && k.l2 == 256);
    cpu_cache_amd_l1(&k, 0x20080140u, 0x10040140u); assert(k.l1d == 32 && k.l1i == 16);   /* other field values */
    puts("PASS cpuid cache decoding");
    return 0;
}
