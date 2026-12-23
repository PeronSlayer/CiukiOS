/* CPUID feature detection.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>

bool g_cpu_fxsr, g_cpu_sse, g_cpu_pse, g_cpu_pge, g_cpu_tsc;
bool g_cpu_vme;
bool g_cpu_hypervisor;
char g_cpu_vendor[13];
uint32_t g_cpu_signature;

void cpu_detect(void)
{
    uint32_t a, b, c, d;
    g_cpu_vme = false;
    cpuid(0, &a, &b, &c, &d);
    memcpy(g_cpu_vendor, &b, 4);
    memcpy(g_cpu_vendor + 4, &d, 4);
    memcpy(g_cpu_vendor + 8, &c, 4);
    g_cpu_vendor[12] = 0;
    if (a < 1)
        return;
    cpuid(1, &a, &b, &c, &d);
    g_cpu_signature = a;
    /* Intel SDM 23.3/23.4: the same CPUID bit qualifies VME and PVI.
     * The TSS is initialized before main enables VME. DPMI enables PVI
     * only in guarded CLI/STI runs (validation/fx-t20-dospm.md). */
    g_cpu_vme = !!(d & (1u << 1));
    g_cpu_hypervisor = !!(c & (1u << 31));
    g_cpu_tsc = d & (1u << 4);
    g_cpu_pse = d & (1u << 3);
    g_cpu_pge = d & (1u << 13);
    g_cpu_fxsr = d & (1u << 24);
    g_cpu_sse = g_cpu_fxsr && (d & (1u << 25));
    /* No fast syscall ABI. Intel SDM SYSENTER: a zero CS MSR raises #GP.
     * Early P6 models can advertise SEP without usable SYSENTER/MSRs. */
    unsigned family = (a >> 8) & 15, model = (a >> 4) & 15;
    if ((d & (1u << 11)) && !(family == 6 && model < 3))
        __asm__ volatile("wrmsr" :: "c"(0x174u), "a"(0u), "d"(0u) : "memory");
}
