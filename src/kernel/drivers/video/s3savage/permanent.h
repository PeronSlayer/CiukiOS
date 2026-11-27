/* Driver-lifetime storage for the Savage DDX glue (fx-q3lease).
 * SPDX-License-Identifier: MIT
 *
 * The X server allocates its screen private and vgaHW save areas when the
 * driver starts (savage_driver.c SavageGetRec, vgaHW.c vgaHWGetHWRec/
 * vgaHWSaveFonts), not in its image. The two retained VGA snapshots
 * (cvga_state with the font planes) and the DDX context of the mode provider
 * occupied about 570 KB of kernel .bss inside the 16 MiB boot map. They are
 * taken once from a permanent NORMAL-zone page run, as fx-lowmem's
 * dosvm_init does, owned by MM_KERNEL and never freed; a failed allocation
 * is a clean refusal of the caller (the firmware path stays available).
 * LP64 host fixtures of this driver use the C library heap. */
#ifndef CIUKI_SAVAGE_PERMANENT_H
#define CIUKI_SAVAGE_PERMANENT_H
#include <stddef.h>
#include <stdint.h>
#if UINTPTR_MAX == 0xffffffffu
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/ledger.h>
static inline void *savage_permanent(size_t bytes)
{
    uint32_t pages=(uint32_t)((bytes+PAGE_SIZE-1)/PAGE_SIZE);
    uint32_t phys=pmm_alloc_normal_run(pages);
    if (!phys) return NULL;
    mm_claim(phys,pages,MM_KERNEL);
    void *p=P2V(phys);
    memset(p,0,(size_t)pages*PAGE_SIZE);
    return p;
}
/* fx-kmod K2 (KM10.5): SAVAGE.CKM's exit returns the run savage_permanent took once per
 * load (a reload starts with a fresh .bss and would otherwise take a second run). */
static inline void savage_permanent_free(void *p,size_t bytes)
{
    uint32_t pages=(uint32_t)((bytes+PAGE_SIZE-1)/PAGE_SIZE),phys=V2P(p);
    if (!p) return;
    for (uint32_t i=0;i<pages;i++) mm_free(phys+i*PAGE_SIZE,MM_KERNEL);
}
#else
void *calloc(size_t,size_t);
void free(void *);
static inline void *savage_permanent(size_t bytes) { return calloc(1,bytes); }
static inline void savage_permanent_free(void *p,size_t bytes) { (void)bytes; free(p); }
#endif
#endif
