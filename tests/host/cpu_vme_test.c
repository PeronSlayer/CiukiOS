/* CPUID capability, independent of the software-IF execution policy.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#define CIUKI_CPU_H
#include <ciuki/kernel.h>
static uint32_t feature_edx, max_leaf;
static void cpuid(uint32_t leaf, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d)
{
    *a = leaf ? 0x6B1 : max_leaf;
    *b = *c = 0; *d = leaf ? feature_edx : 0;
}
#include "../../src/kernel/core/cpu.c"
int main(void)
{
    max_leaf = 1;
    feature_edx = (1u << 1) | (1u << 4) | (1u << 13);
    cpu_detect();
    assert(g_cpu_vme && g_cpu_tsc && g_cpu_pge);
    feature_edx &= ~(1u << 1);  /* TCG: Pentium III model without VME */
    cpu_detect();
    assert(!g_cpu_vme && g_cpu_tsc && g_cpu_pge);
    feature_edx = 1u << 1; cpu_detect(); assert(g_cpu_vme);
    max_leaf = 0; cpu_detect(); assert(!g_cpu_vme);
    puts("cpu VME/PVI: CPUID present, absent/TCG, and no leaf 1 PASS");
    return 0;
}
