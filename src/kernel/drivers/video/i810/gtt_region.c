/* i81x GTT backing qualification, exported by the kernel to INTEL.CKM.
 * SPDX-License-Identifier: GPL-2.0-only
 * Moved verbatim from i810/driver.c (integration fix 2026-12-22): fx-intelops
 * round 7 retired driver.c from every build while round 11 exported this
 * function from VMM.ELF for the INTEL.CKM i810 3D owner (i8103d_owner.c), so
 * the canonical kernel link had no definition. Register reference: Linux v6.7
 * drivers/char/agp/intel-gtt.c. */
#include "driver.h"
#include "registers.h"
#define GTT_ENTRIES 16384u

/* Existing system-memory GTT pages only. A valid PTE is not an ownership
 * proof: reserved E820 backing, no table/status/kernel alias and uniqueness
 * throughout the complete 64-KiB GTT are required as well. */
bool i810_gtt_region(struct i810_engine *e, uint32_t offset, uint32_t bytes, uint32_t *physical)
{
    struct video_native *s=&e->native;
    if (!bytes || (offset&4095) || (bytes&4095) || (uint64_t)offset+bytes>GTT_ENTRIES*4096u) return false;
    uint32_t root=video_read(s,32,PGTBL_CTL), first=0;
    if (root==UINT32_MAX || !(root&1) || !video_reserved(root&~4095u,65536)) return false;
    for (unsigned n=0;n<bytes/4096;n++) {
        uint32_t entry=video_read(s,32,GTT+(offset/4096+n)*4), p=entry&~4095u;
        if ((entry&0xfff)!=1 || !video_reserved(p,4096) ||
            !video_disjoint(p,4096,root&~4095u,65536) ||
            !video_disjoint(p,4096,video_read(s,32,HWS_PGA)&~4095u,4096) ||
            !video_disjoint(p,4096,s->fb.phys,s->fb.size)) return false;
        if (!n) first=p;
        else if (p!=(uint64_t)first+n*4096) return false;
    }
    /* Contiguous backing makes the complete-table alias proof linear. This
     * covers aliases within the run as well as outside it without one full
     * 16K-entry scan per page of a full-size 3D reservation. */
    for (unsigned i=0;i<GTT_ENTRIES;i++) {
        uint32_t other=video_read(s,32,GTT+i*4),p=other&~4095u;
        if ((other&1u) && p>=first && (uint64_t)p<(uint64_t)first+bytes &&
            i!=offset/4096+(p-first)/4096) return false;
    }
    *physical=first; return true;
}
