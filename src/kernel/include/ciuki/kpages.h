/* Large kernel buffers outside the 16 MiB boot map (lowmem2).
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * The boot map covers only the first 16 MiB (arch/entry.asm); every byte of
 * image .data/.bss is resident there and the build guard in
 * scripts/build_kernel.py keeps 2 MiB of it free for the kernel page tables
 * and early ISA DMA (docs/validation/fx-lowmem.md). Buffers too large for the
 * small heap (KHEAP_MAX_REQUEST) that are needed only while a driver owns its
 * hardware, or while a diagnostic runs, take a zeroed page run from NORMAL
 * memory instead (as fx-lowmem's dosvm_init and the Savage DDX glue do) and
 * give it back when that use ends. NORMAL pages are in the kernel's linear
 * map (P2V); the run never consumes ISA DMA memory. A failed allocation
 * returns NULL and the caller refuses its start cleanly.
 *
 * Hosted builds (host fixtures that compile the drivers as they are) use the
 * C library heap; the freestanding kernel uses the PMM.
 *
 * fx-bootmap: the _owner forms charge the run to a ledger owner other than
 * MM_KERNEL (MM_NET for the network objects that used to live in the image's
 * net BSS region, which net_stack_init counts against the network ceiling).
 * Free a run with the owner it was charged to. */
#ifndef CIUKI_KPAGES_H
#define CIUKI_KPAGES_H
#include <stddef.h>
#include <stdint.h>
#if __STDC_HOSTED__
/* Prototypes rather than <stdlib.h>: fixtures include this before abi.h,
 * whose CLOCKS_PER_SEC must not meet the C library's time headers first. */
void *calloc(size_t, size_t);
void free(void *);
static inline void *kpages_alloc(size_t bytes) { return bytes ? calloc(1, bytes) : NULL; }
static inline void kpages_free(void *p, size_t bytes) { (void)bytes; free(p); }
#define kpages_alloc_owner(bytes, owner) kpages_alloc(bytes)
#define kpages_free_owner(p, bytes, owner) kpages_free((p), (bytes))
#else
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/ledger.h>
/* Largest run a caller may ask for (16 MiB); the boot-map buffers moved here
 * are at most a few hundred KiB. */
#define KPAGES_MAX_BYTES (16u * 1024u * 1024u)
static inline uint32_t kpages_count(size_t bytes) { return (uint32_t)((bytes + PAGE_SIZE - 1) / PAGE_SIZE); }
static inline void *kpages_alloc_owner(size_t bytes, enum mm_owner owner)
{
    if (!bytes || bytes > KPAGES_MAX_BYTES) return NULL;
    uint32_t pages = kpages_count(bytes);
    uint32_t phys = pmm_alloc_normal_run(pages);
    if (!phys) return NULL;
    mm_claim(phys, pages, owner);
    void *p = P2V(phys);
    memset(p, 0, (size_t)pages * PAGE_SIZE);
    return p;
}
static inline void kpages_free_owner(void *p, size_t bytes, enum mm_owner owner)
{
    if (!p || !bytes) return;
    uint32_t phys = V2P(p), pages = kpages_count(bytes);
    for (uint32_t i = 0; i < pages; i++) mm_free(phys + i * PAGE_SIZE, owner);
}
static inline void *kpages_alloc(size_t bytes) { return kpages_alloc_owner(bytes, MM_KERNEL); }
static inline void kpages_free(void *p, size_t bytes) { kpages_free_owner(p, bytes, MM_KERNEL); }
#endif
#endif
