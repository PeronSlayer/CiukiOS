/* SPDX-License-Identifier: GPL-2.0-only
 * CPUID cache-size decoding for the device inventory (fx-aboutui): pure functions, no CPU access, so
 * the host tests feed them the registers of real processors.
 *
 * Primary sources (fetched 2026-11-19; see docs/validation/2026-11-19-aboutui-cpuid.md):
 *  - Intel, "Intel Processor Identification and the CPUID Instruction", application note 485, order number
 *    241618-031 (September 2006), section 3.1.3 "Cache Descriptors (Function 2)", tables 3-6 and 3-7:
 *    https://kib.kiev.ua/x86docs/Intel/AppNote485/241618-031.pdf
 *  - AMD, "AMD Processor Recognition Application Note for Processors Prior to AMD Family 0Fh Processors",
 *    publication 20734 revision 3.13 (December 2005), sections 2.4 and 2.5 (extended functions 8000_0005h
 *    and 8000_0006h):
 *    https://kib.kiev.ua/x86docs/AMD/AMD-CPUID-Spec/20734-r3.13.pdf
 * Not decoded (outside the supported 1998-2004 hardware): the P4 trace cache (70h-73h, counted in
 * micro-ops, not KB) and the deterministic cache parameters of function 4. */
#ifndef CIUKI_CPUID_CACHE_H
#define CIUKI_CPUID_CACHE_H
#include <stdint.h>

struct cpu_cache_kb { uint32_t l1d, l1i, l2, l3; };

/* One descriptor byte of function 2 (Intel table 3-7). Descriptor 49h is a third-level cache except on
 * family 6 model 0Fh (Core 2), where Intel lists it as second-level. TLB, prefetch and null descriptors
 * are ignored. */
static inline void cpu_cache_descriptor(struct cpu_cache_kb *out, uint8_t d, unsigned family, unsigned model)
{
    switch (d) {
    case 0x0A: out->l1d = 8; break;
    case 0x0C: out->l1d = 16; break;
    case 0x2C: out->l1d = 32; break;
    case 0x60: out->l1d = 16; break;
    case 0x66: out->l1d = 8; break;
    case 0x67: out->l1d = 16; break;
    case 0x68: out->l1d = 32; break;
    case 0x06: out->l1i = 8; break;
    case 0x08: out->l1i = 16; break;
    case 0x30: out->l1i = 32; break;
    case 0x39: case 0x3B: case 0x41: case 0x79: out->l2 = 128; break;
    case 0x3A: out->l2 = 192; break;
    case 0x3C: case 0x42: case 0x7A: case 0x82: out->l2 = 256; break;
    case 0x3D: out->l2 = 384; break;
    case 0x3E: case 0x43: case 0x7B: case 0x7F: case 0x83: case 0x86: out->l2 = 512; break;
    case 0x44: case 0x78: case 0x7C: case 0x84: case 0x87: out->l2 = 1024; break;
    case 0x45: case 0x7D: case 0x85: out->l2 = 2048; break;
    case 0x49: if (family == 6 && model == 0x0F) out->l2 = 4096; else out->l3 = 4096; break;
    case 0x22: out->l3 = 512; break;
    case 0x23: out->l3 = 1024; break;
    case 0x25: out->l3 = 2048; break;
    case 0x29: case 0x46: out->l3 = 4096; break;
    case 0x4A: out->l3 = 6144; break;
    case 0x47: case 0x4B: out->l3 = 8192; break;
    case 0x4C: out->l3 = 12288; break;
    case 0x4D: out->l3 = 16384; break;
    default: break;
    }
}
/* The four registers of one execution of function 2 (eax, ebx, ecx, edx). AL of EAX is the repeat count and
 * is not a descriptor; a register with bit 31 set holds no valid descriptors. Returns AL. */
static inline unsigned cpu_cache_leaf2(struct cpu_cache_kb *out, const uint32_t r[4], unsigned family, unsigned model)
{
    for (unsigned i = 0; i < 4; i++) {
        if (r[i] & 0x80000000u) continue;
        for (unsigned b = i == 0 ? 1 : 0; b < 4; b++) cpu_cache_descriptor(out, (uint8_t)(r[i] >> (8 * b)), family, model);
    }
    return r[0] & 255u;
}
/* AMD function 8000_0005h ECX/EDX (L1 data and instruction: size in KB in bits 31:24) and 8000_0006h ECX
 * (L2: size in KB in bits 31:16). A zero field means the processor reports none. */
static inline void cpu_cache_amd_l1(struct cpu_cache_kb *out, uint32_t ecx, uint32_t edx)
{ out->l1d = ecx >> 24; out->l1i = edx >> 24; }
static inline void cpu_cache_amd_l2(struct cpu_cache_kb *out, uint32_t ecx)
{ out->l2 = ecx >> 16; }
#endif
