/* fx-bciwc: stores into a write-combining alias of the Savage BCI window.
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * DEVIATION FROM UPSTREAM (owner decision 2026-12-06 11:25, directive
 * fx-bciwc, listed in docs/validation/fx-mesasavage.md): Linux v6.1.100
 * savage_bci.c maps the MMIO BAR, BCI window included, as _DRM_REGISTERS
 * (uncached; savage_driver_firstopen, drm_legacy_addmap at 641-643) and
 * xf86-video-savage 2.3.9 as VIDMEM_MMIO (savage_driver.c 3039-3052,
 * BciMem = MapBase + 0x10000). Both write the faked-DMA page with one
 * uncached store a word (savage_bci.c 549-551 BCI_WRITE). CiukiOS may write
 * the same words, in the same ascending order from the window start,
 * through a second mapping of the window that is write-combining, where the
 * machine passed the owner's word-order qualification (owner.c
 * savage2d_bciwc_qualify). Everything else keeps the uncached mapping.
 *
 * Why this is not a plain memcpy. The BCI window is a FIFO port: the chip
 * takes the words in the order they reach the bus and ignores the offset
 * (X.Org rewinds with BCI_RESET, savage_bci.h:48). Write-combining memory is
 * weakly ordered (Intel SDM Vol. 3A, "Buffering of Write Combining Memory
 * Locations", 12.3.1 in the edition this repository cites, 11.3.1 before):
 *   - "Ordering is not maintained between the successive allocation/
 *     deallocation of WC buffers" (buffer 2 may reach the bus before
 *     buffer 1);
 *   - a full buffer leaves in one burst transaction (32 bytes on the P6
 *     family, 64 from the Pentium 4 on); a buffer with bytes software did
 *     not write leaves as partial writes of 8-byte chunks and "there is no
 *     guaranteed ordering between successive partial writes";
 *   - a partly filled buffer may be written out at the next serialising
 *     event: "an SFENCE or MFENCE instruction, CPUID execution, a read or
 *     write to uncached memory, an interrupt occurrence, or a LOCK
 *     instruction execution" (12.3, the WC type).
 * So the store keeps at most ONE buffer in use, fills it completely and
 * drains it before the next word:
 *   1. only whole buffer lines go through the alias (`line_words` words at
 *      a line-aligned offset: the window starts page aligned and every
 *      burst starts at the window, as upstream's); the words left over (a
 *      burst shorter than a line, the tail of a longer one) are written by
 *      the caller through the uncached mapping, as before;
 *   2. the words of a line are loaded into locals first, so no cache miss
 *      or page walk of the source falls between the stores of a line (the
 *      eviction protocol is implementation dependent: nothing else is given
 *      a reason to need a buffer while a line is being filled);
 *   3. interrupts are off from the first store of a line to its fence (an
 *      interrupt is a serialising event: it would write a part line out as
 *      unordered chunks). One line: eight or sixteen stores and one burst
 *      on the bus; a safe point (hw_poll_bulk_point) only between lines;
 *   4. the fence follows the last store of every line, and it is Linux's
 *      wmb() for 32-bit x86 ("Force strict CPU ordering. And yes, this
 *      might be required on UP too when we're talking to devices"): SFENCE
 *      on a CPU with SSE, a locked add on the others (bci_wc_use_sfence).
 *      fx-q3fps4: SSE is the key Linux used from 2.6.24 until 2016 (v2.6.24
 *      include/asm-x86/system_32.h, v2.6.32 arch/x86/include/asm/system.h,
 *      v3.4 arch/x86/include/asm/barrier.h: `#define wmb()
 *      alternative("lock; addl $0,0(%%esp)", "sfence", X86_FEATURE_XMM)`;
 *      v2.6.12 include/asm-i386/system.h the same under CONFIG_X86_OOSTORE).
 *      Commit bd922477d935 ("locking/x86: Add cc clobber for ADDL", 2016)
 *      raised it to X86_FEATURE_XMM2 (SSE2) without saying so, which is
 *      what v6.1 has; commit d824ed130768 ("x86/locking: Use sfence for
 *      wmb() if SSE is available", 2026, Fixes: bd922477, Cc: stable)
 *      restored it: "the alternative() condition to use sfence was
 *      incorrectly raised from X86_FEATURE_XMM to X86_FEATURE_XMM2.
 *      Restore the correct constraint for potential better performance on
 *      machines without SSE2". X86_FEATURE_XMM is CPUID.1:EDX[25] (v6.1
 *      arch/x86/include/asm/cpufeatures.h). SFENCE is an SSE instruction
 *      (SDM Vol. 2B SFENCE: "Orders processor execution relative to all
 *      memory stores prior to the SFENCE instruction"; CPUID feature flag
 *      SSE), so the Pentium III (CPUID 0x6b1 on the trial T23) runs it.
 *      The locked operation stays for a CPU without SSE (Pentium Pro and
 *      II, the AMD K7 before the Athlon XP); it is also what 3dfx Glide
 *      fences its command FIFO with on the P6 (P6FENCE, xchg with memory,
 *      glide3x cvg/init/sst1init.h 116-145), and both are in the SDM's list
 *      of events that write the WC buffers out (12.3 above).
 * After bci_wc_lines returns no word is in a WC buffer: every later access
 * of the driver (a FIFO credit read, the shadow status load, an event or
 * idle wait, a 2D word, a hand-over to another task) finds the engine with
 * all the words the CPU sent, in order. What only the hardware can show is
 * that the bridge and the chip keep the word order inside one burst: that
 * is the qualification's job (driver rule 1).
 *
 * Not excluded by construction: an SMI or NMI between the stores of a line
 * (it writes the part line out as up to four or eight chunks, whose order
 * the SDM does not guarantee). CiukiOS's own P6 NMI watchdog (core/
 * hangdiag.c) fires about once a second, so round 2 counts the lines an NMI
 * interrupted (bci_wc_line `nmi`, record [3d] store-path nmi_in_line=) and
 * the owner contains a runtime hang or fault on a qualified machine: the
 * path goes uncached for the boot and the durable attempt keeps the next
 * boots uncached (owner.c bciwc_contain, savage3d_owner.c). SMIs cannot be
 * counted on the P6 (no MSR_SMI_COUNT). See docs/validation/fx-bciwc.md.
 *
 * Host tests replace the three hooks below with a bus model that reorders
 * buffers and chunks wherever the SDM allows it (tests/host/savage_bciwc_test.c). */
#ifndef CIUKI_SAVAGE_BCI_WC_H
#define CIUKI_SAVAGE_BCI_WC_H
#include <stdbool.h>
#include <stdint.h>

#define BCI_WC_WINDOW_BYTES 0x10000u   /* the command aperture mapped WC: MMIO 0x10000-0x1ffff */
#define BCI_WC_LINE_MAX 16u            /* words of the largest buffer line (64 bytes) */

/* Mapping method of the alias (owner record method=...). */
#define BCI_WC_NONE 0
#define BCI_WC_PAT 1    /* PTE PWT, PAT index 1 programmed WC (core/mtrr.c mtrr_pat_write_combining) */
#define BCI_WC_MTRR 2   /* a WC variable MTRR over the window, UC- PTE (PCD) under it */

/* The words of one WC buffer of this CPU, 0 when it is not known (then no
 * WC path: a wrong line would evict part buffers or two buffers at once).
 * CPUID.1:EDX[19] (CLFSH) gives the line in EBX[15:8] * 8 bytes (SDM Vol. 2A
 * CPUID): Pentium 4, Pentium M and later, Athlon 64 and later. Without it:
 * the Intel P6 family (family 6: Pentium Pro, II, III) has 32-byte buffers
 * (SDM 12.3.1: "all 32 bytes ... (P6 family)"), the AMD Athlon/Duron
 * (family 6) 64-byte ones (AMD Athlon Processor x86 Code Optimization Guide
 * 22007J, August 2001, Appendix C: "combines multiple memory-write cycles
 * to a 64-byte buffer"; "Only one line-sized buffer can be open for write
 * combining at a time"; a lock "closes write combining"). */
static inline unsigned bci_wc_line_words(bool intel, bool amd, unsigned family, bool clflush, unsigned clflush_bytes)
{
    if (clflush) return clflush_bytes == 32 ? 8u : clflush_bytes == 64 ? 16u : 0u;
    if (intel && family == 6) return 8u;
    if (amd && family == 6) return 16u;
    return 0u;
}

/* fx-q3fps4: the fence of bci_wc_fence for a CPU, from CPUID.1:EDX: SFENCE
 * when SSE (bit 25, Linux X86_FEATURE_XMM) is present, else the locked add
 * (rule 4 above). */
static inline bool bci_wc_use_sfence(uint32_t cpuid1_edx) { return (cpuid1_edx >> 25) & 1u; }

#ifndef BCI_WC_STORE
#define BCI_WC_STORE(line, index, value) ((line)[index] = (value))
#endif
/* A word of the burst's tail through the uncached mapping (a plain store;
 * a hook only so the host bus model sees it). */
#ifndef BCI_UC_STORE
#define BCI_UC_STORE(window, index, value) ((window)[index] = (value))
#endif
#ifndef BCI_WC_FENCE
#if defined(__i386__) || defined(__x86_64__)
/* always_inline (round 2, review F1): the SFENCE must stay inside
 * hw_write_bci_wc, the one SAVAGE.CKM function the FPU/SIMD audit allows it
 * in (scripts/build_kernel.py FPU_ALLOWED_PER_FUNCTION), at every
 * optimisation level. */
__attribute__((always_inline)) static inline void bci_wc_fence(bool sfence)
{
    if (sfence) __asm__ volatile("sfence" ::: "memory");
    else {
        /* Linux wmb() without X86_FEATURE_XMM (SSE); ciuki/cpu.h cpu_write_drain. */
        uint32_t fence = 0;
        __asm__ volatile("lock; addl $0, %0" : "+m"(fence) :: "memory", "cc");
    }
}
#else
static inline void bci_wc_fence(bool sfence) { (void)sfence; }
#endif
#define BCI_WC_FENCE(sfence) bci_wc_fence(sfence)
#endif
#ifndef BCI_WC_IRQ_OFF
#if !__STDC_HOSTED__ && defined(__i386__)
/* Not irq_save(): no critical-section timing call between the stores. */
#define BCI_WC_IRQ_OFF(flags) __asm__ volatile("pushfl; popl %0; cli" : "=r"(flags) :: "memory")
#define BCI_WC_IRQ_ON(flags) do { if ((flags) & 0x200u) __asm__ volatile("sti" ::: "memory"); } while (0)
#else
#define BCI_WC_IRQ_OFF(flags) ((flags) = 0)
#define BCI_WC_IRQ_ON(flags) ((void)(flags))
#endif
#endif

/* One buffer line: `line_words` (8 or 16) words to the line-aligned `line`.
 * Round 2 (review F4): `nmi`, when not NULL, is the kernel's count of NMIs
 * taken (core/hangdiag.c hangdiag_nmi_counter; the P6 watchdog fires about
 * once a second). It is read after CLI and before the first store, and
 * again after the fence; true when it moved, that is when an NMI may have
 * written this line out as partial chunks. Two loads of cacheable memory:
 * not one of the SDM's serialising events, so the line is not disturbed. */
__attribute__((always_inline)) static inline bool bci_wc_line(volatile uint32_t *line, const uint32_t *words,
                                                              unsigned line_words, bool sfence,
                                                              const volatile uint32_t *nmi)
{
    uint32_t t[BCI_WC_LINE_MAX];
    for (unsigned k = 0; k < line_words; k++) t[k] = words[k];
    /* The loads are complete here: the compiler may not move them between the stores. */
    __asm__ volatile("" : : "r"(t) : "memory");
    uint32_t flags;
    BCI_WC_IRQ_OFF(flags);
    const uint32_t before = nmi ? *nmi : 0u;
    for (unsigned k = 0; k < line_words; k++) BCI_WC_STORE(line, k, t[k]);
    BCI_WC_FENCE(sfence);
    const bool hit = nmi && *nmi != before;
    BCI_WC_IRQ_ON(flags);
    return hit;
}
/* The whole lines of words[0..count) at `window + done`; returns how many
 * words that is (a multiple of line_words). The caller writes the rest
 * uncached and offers its safe point between calls. *nmi_hits (optional)
 * counts the lines an NMI interrupted. */
__attribute__((always_inline)) static inline unsigned bci_wc_lines(volatile uint32_t *window, const uint32_t *words,
                                                                   unsigned count, unsigned line_words, bool sfence,
                                                                   const volatile uint32_t *nmi, uint32_t *nmi_hits)
{
    unsigned done = 0;
    if (line_words != 8u && line_words != 16u) return 0;
    for (; count - done >= line_words; done += line_words)
        if (bci_wc_line(window + done, words + done, line_words, sfence, nmi) && nmi_hits) (*nmi_hits)++;
    return done;
}
#endif
