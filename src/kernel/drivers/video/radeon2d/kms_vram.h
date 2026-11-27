/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 6-7: the VRAM radeon2d lends the R300/R4xx KMS module
 * (radeon_kms/) for its lifetime, and the CPU mappings of the VRAM
 * aperture the module's ioremap asks for (docs/design/f7-family-radeon-r300.md
 * sections 14.1 and 15.3).
 *
 * Round 7 (owner decision 2026-11-25 14:35: "the whole VRAM aperture as the
 * ati 6.14.6 DDX / radeon module map it", decisions D21 and D22 replaced):
 *  - the 2D owner's part stays radeon2d's, as in round 6: the scanout of
 *    every listed linear mode (render3d_scanout_bytes, the DDX front buffer:
 *    ati 6.14.6 radeon_exa.c 731-741), the page after the current mode's
 *    scanout that fbdev flips a lease to ([page, 2 * page), fbdev.c
 *    lease_flip: the DDX's second screen-sized buffer, radeon_exa.c
 *    787-802), radeon2d's cursor page (the DDX cursor, radeon_exa.c 746-764)
 *    and every live resource claim inside VRAM;
 *  - the 3D heap is everything else: the largest free run after the 2D
 *    part (the lowest on a tie), no cap (D21's 32 MiB is gone) and no
 *    FBTexPercent share (D22's 50 % is gone). It must hold the module's
 *    pinned VRAM (stolen_vga_memory 256 KiB, Linux v6.1.100 radeon_ttm.c
 *    714-727; the PCIE GART table, 4 bytes per GPU page of radeon.gartsize,
 *    r300.c 144) plus one back and one depth buffer of the mode
 *    (radeon_exa.c 766-817), else 3D stays off ("no_room");
 *  - the module's VRAM aperture is the whole VRAM radeon2d vouches for (the
 *    DDX's FbMapSize: CONFIG_MEMSIZE cropped to the accessible VRAM and the
 *    PCI BAR, radeon_driver.c 1752-1795; the radeon module's visible VRAM,
 *    r100.c 2779-2789). The kernel cannot map it whole (its MMIO virtual
 *    window is 120 MiB for every device, core/vmm.c 16-17, and an X800 has
 *    256 MiB), so the CPU mappings are made on demand, as Linux ioremap maps
 *    only what a caller asks for (TTM: ttm_bo_util.c ttm_bo_ioremap,
 *    ttm_kmap_iter_linear_io_init; the PCIE GART table's kmap). Round 8
 *    (lead decision D24): each mapping is the kernel's freeable
 *    device-memory ioremap (core/vmm.c vmm_ioremap, in the vmap region,
 *    given back at its iounmap), no fixed window any more; write-combined
 *    as Linux maps the aperture (radeon_bo_init: arch_phys_wc_add over the
 *    aperture, radeon_object.c 390-400, an MTRR only on a CPU without PAT),
 *    uncached when asked, never weaker than the caller asked; this file
 *    keeps the owner's count of live mappings (its claim is released only
 *    with none).
 *
 * Pure code: the kernel services come through struct radeon_kms_vram_ops
 * (kms_host.c supplies registry_*, vmm_* and mtrr_*), so the host tests run
 * the same file. */
#ifndef CIUKI_RADEON2D_KMS_VRAM_H
#define CIUKI_RADEON2D_KMS_VRAM_H
#include <stdbool.h>
#include <stdint.h>

#define RADEON_KMS_VRAM_STOLEN (256u * 1024u)     /* radeon_ttm.c 714-716 */
#define RADEON_KMS_VRAM_GART_MIB 64u              /* decision D6: radeon_kms_default_params gartsize_mib */
#define RADEON_KMS_VRAM_BUSY_MAX 16u
#define RADEON_KMS_IO_MAPS 16u                    /* the layer's LDRM_MAX_IOMAPS */
/* linuxdrm.h LINUXDRM_CACHING_* (restated: this file includes no layer header) */
#define RADEON_KMS_IO_CACHED 0
#define RADEON_KMS_IO_WC 1
#define RADEON_KMS_IO_UC 2

struct radeon_kms_vram_busy { uint32_t first, end; };   /* VRAM byte offsets */

struct radeon_kms_vram_in {
    uint32_t vram;            /* VRAM bytes radeon2d vouches for (CONFIG_MEMSIZE, VBE, MC window) */
    uint32_t scanout;         /* render3d_scanout_bytes of the start (page aligned) */
    uint32_t cursor;          /* radeon2d's cursor page offset; 0: none */
    uint32_t width, height, pitch, cpp;   /* the current mode */
    uint32_t gart_mib;        /* radeon.gartsize; 0: RADEON_KMS_VRAM_GART_MIB */
    const struct radeon_kms_vram_busy *busy;   /* live claims inside VRAM */
    unsigned busy_count;
};

struct radeon_kms_vram_plan {
    uint32_t first, end;      /* the heap [first, end) */
    uint32_t reserved;        /* the 2D part: [0, reserved) */
    uint32_t statics, back, depth, minimum;
    uint32_t rest;            /* heap bytes beyond the minimum (textures, client buffers) */
    const char *refusal;      /* NULL when planned */
};

/* 0 and a heap, or -ENOMEM/-EINVAL with plan->refusal set. */
int radeon_kms_vram_plan(const struct radeon_kms_vram_in *in, struct radeon_kms_vram_plan *plan);

struct radeon_kms_vram_ops {
    void *ctx;
    /* Live resource claims overlapping [phys, phys + vram), as offsets. */
    unsigned (*busy)(void *ctx, uint32_t phys, uint32_t vram, struct radeon_kms_vram_busy *out, unsigned max);
    /* An exclusive claim of [start, end) for the module, activated: 0, or -errno with nothing held. */
    int (*claim)(void *ctx, uint32_t start, uint32_t end, int *handle, uint32_t *generation);
    /* Its release once nothing maps it (else quarantined): 0 or -errno. */
    int (*release)(void *ctx, int handle, uint32_t generation);
    /* Round 8 (D24): the kernel's freeable ioremap of [phys, phys + bytes):
     * uncached when `uncached`, else write-combined when the kernel can (*wc
     * tells which). Returns the address of `phys`, NULL when refused
     * (nothing mapped); iounmap gives back what ioremap made. */
    void *(*ioremap)(void *ctx, uint32_t phys, uint32_t bytes, bool uncached, bool *wc);
    void (*iounmap)(void *ctx, void *mapped, uint32_t bytes);
};

/* The module's live ioremaps (round 8: no window; the kernel's vmap region). */
struct radeon_kms_io {
    struct {
        uint32_t pages;
        void *address;
        uint32_t bytes;
        uint32_t physical;
        int applied;
    } maps[RADEON_KMS_IO_MAPS];
    uint32_t live, total, refusals, wc, uc, peak_pages, pages_live;
};

struct radeon_kms_vram_hold {
    uint32_t phys;            /* BAR0 bus address of the hold */
    uint32_t vram;            /* the module's aperture: [phys, phys + vram) */
    int handle;
    uint32_t generation;
    bool held;
    struct radeon_kms_vram_plan plan;
    struct radeon_kms_io io;
    const char *reason;       /* the last refusal */
};

/* The heap planned against the live claims and claimed for the module
 * (round 7: nothing is mapped here): 0, or -errno and nothing held. */
int radeon_kms_vram_take(struct radeon_kms_vram_hold *, const struct radeon_kms_vram_ops *,
                         const struct radeon_kms_vram_in *, uint32_t phys);
/* After the module is gone: its claim released. -EBUSY (nothing released)
 * while an io mapping is still live. */
int radeon_kms_vram_give(struct radeon_kms_vram_hold *, const struct radeon_kms_vram_ops *);
/* The module's ioremap of [offset, offset + bytes) of its aperture while the
 * hold exists: a CPU address of `offset`, or NULL (outside the aperture, 16
 * mappings live, the kernel refused the mapping). caching: RADEON_KMS_IO_*. */
void *radeon_kms_io_map(struct radeon_kms_vram_hold *, const struct radeon_kms_vram_ops *, uint32_t offset,
                        uint32_t bytes, int caching, bool *wc);
/* Its iounmap: the same address and bytes io_map returned/took. */
void radeon_kms_io_unmap(struct radeon_kms_vram_hold *, const struct radeon_kms_vram_ops *, void *address,
                         uint32_t bytes);
/* Authoritative retained-map metadata, not an access grant. Caller holds
 * the owner's exclusion. Outputs unchanged on refusal; no live hold/map,
 * crossing or overflowing intervals accepted. Uses RADEON_KMS_IO_* types. */
int radeon_kms_io_query(const struct radeon_kms_vram_hold *, const void *address,
                        uint32_t bytes, unsigned long long *physical, int *applied);
#endif
