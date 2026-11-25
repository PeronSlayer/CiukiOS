/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 6 (directive item 1): the VRAM radeon2d lends the R300/R4xx
 * KMS module (radeon_kms/) for its lifetime: the 3D heap its TTM VRAM
 * manager covers and the CPU window of the VRAM aperture the module's
 * ioremap returns (docs/design/f7-family-radeon-r300.md section 14.1).
 *
 * Sizes, as the two upstream owners of an R300/R4xx board size them:
 *  - the 2D owner's part stays radeon2d's: the scanout of every listed
 *    linear mode (render3d_scanout_bytes, the DDX front buffer: ati 6.14.6
 *    radeon_exa.c 731-741), the page after the current mode's scanout that
 *    fbdev flips a lease to ([page, 2 * page), fbdev.c lease_flip: the
 *    DDX's second screen-sized buffer, radeon_exa.c 787-802), radeon2d's
 *    cursor page (driver.c start_with_io; the DDX cursor, radeon_exa.c
 *    746-764) and every live resource claim inside VRAM;
 *  - the module's own pinned VRAM: stolen_vga_memory, 256 KiB (Linux
 *    v6.1.100 radeon_ttm.c 714-727), and the PCIE GART table, 4 bytes per
 *    GPU page of radeon.gartsize (r300.c 144 rv370_pcie_gart_init; the DDX
 *    keeps it at the top of VRAM as FbSecureSize, radeon_driver.c 1818-1825,
 *    radeon_dri.c 2318-2333), counted for every board (the bus type is the
 *    module's to find: radeon_kms.c from the PCI capabilities);
 *  - the 3D buffers of the DDX with DRI (radeon_exa.c 766-835): a back
 *    buffer of the current mode's screen size, a depth buffer of
 *    align(height, 16) * align(width, 32) * depthCpp (24-bit depth: 4 bytes,
 *    16-bit: 2), and the texture heap: FBTexPercent (default 50,
 *    radeon_driver.c 3602-3616) percent of what remains, rounded down to a
 *    whole number of the 64 texture regions (RADEONLog2, at least 2^16:
 *    radeon_exa.c 78-91, 819-825), at least 512 KiB (two 256x256x32
 *    textures, radeon_exa.c 826-835); the rest is the X server's off-screen
 *    memory, i.e. 2D's, and is left alone here.
 * The heap is the lowest free run after the 2D part that holds that size
 * (else the largest free run, if it holds the minimum), bounded by
 * RADEON_KMS_HEAP_MAX (decision D21: the kernel's MMIO virtual window is
 * 120 MiB for every device, src/kernel/core/vmm.c 16-17, bump-allocated).
 *
 * The window: one kernel virtual range per boot that addresses BAR0 from
 * offset 0 to the heap's end (the layer's ioremap returns bar_map[0] plus
 * the offset, linuxdrm/mem.c ldrm_ioremap); only the heap is mapped in it
 * (write-combined, as radeon_bo_init maps the aperture: radeon_object.c
 * 390-400, else uncached), the 2D part below stays unmapped. The module's
 * BAR0 length is the window's (its visible VRAM: r100_vram_init_sizes,
 * r100.c 2779-2789); the memory controller top it programs is
 * max(CONFIG_MEMSIZE, CONFIG_APER_SIZE) all the same (r100.c 2810-2816,
 * the DDX's RADEONInitMemoryMap, radeon_driver.c 1441-1448), which the
 * handover owner checks against the live MC_FB_LOCATION (owner.c prepare).
 *
 * Pure code: the kernel services come through struct radeon_kms_vram_ops
 * (driver.c supplies registry_*, vmm_* and mtrr_*), so the host tests run
 * the same file. */
#ifndef CIUKI_RADEON2D_KMS_VRAM_H
#define CIUKI_RADEON2D_KMS_VRAM_H
#include <stdbool.h>
#include <stdint.h>

#define RADEON_KMS_VRAM_STOLEN (256u * 1024u)     /* radeon_ttm.c 714-716 */
#define RADEON_KMS_VRAM_GART_MIB 64u              /* decision D6: radeon_kms_default_params gartsize_mib */
#define RADEON_KMS_VRAM_TEX_PERCENT 50u           /* FBTexPercent default, radeon_driver.c 3602-3606 */
#define RADEON_KMS_VRAM_TEX_MIN (512u * 1024u)    /* radeon_exa.c 826-835 */
#define RADEON_KMS_VRAM_TEX_REGIONS 64u           /* RADEON_NR_TEX_REGIONS, radeon_drm.h 316 */
#define RADEON_KMS_VRAM_TEX_LOG_MIN 16u           /* RADEON_LOG_TEX_GRANULARITY, radeon_drm.h 317 */
#define RADEON_KMS_HEAP_MAX (32u << 20)           /* decision D21 (kernel MMIO window budget) */
#define RADEON_KMS_VRAM_BUSY_MAX 16u

struct radeon_kms_vram_busy { uint32_t first, end; };   /* VRAM byte offsets */

struct radeon_kms_vram_in {
    uint32_t vram;            /* VRAM bytes radeon2d vouches for (CONFIG_MEMSIZE, VBE, MC window) */
    uint32_t scanout;         /* render3d_scanout_bytes of the start (page aligned) */
    uint32_t cursor;          /* radeon2d's cursor page offset; 0: none */
    uint32_t width, height, pitch, cpp;   /* the current mode */
    uint32_t gart_mib;        /* radeon.gartsize; 0: RADEON_KMS_VRAM_GART_MIB */
    uint32_t window_max;      /* bytes the window may span; 0: unbounded but RADEON_KMS_HEAP_MAX */
    const struct radeon_kms_vram_busy *busy;   /* live claims inside VRAM */
    unsigned busy_count;
};

struct radeon_kms_vram_plan {
    uint32_t first, end;      /* the heap [first, end) */
    uint32_t reserved;        /* the 2D part: [0, reserved) */
    uint32_t statics, back, depth, textures, minimum, target;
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
    /* Its release once the window no longer maps it (else quarantined): 0 or -errno. */
    int (*release)(void *ctx, int handle, uint32_t generation);
    /* A kernel virtual range of bytes (boot-long), NULL when none is left. */
    void *(*reserve)(void *ctx, uint32_t bytes);
    /* Maps [phys, phys + bytes) at window; *wc tells the memory type. NULL: refused, nothing mapped. */
    void *(*map)(void *ctx, void *window, uint32_t capacity, uint32_t phys, uint32_t bytes, bool *wc);
    void (*revoke)(void *ctx, void *mapped, uint32_t bytes);
};

struct radeon_kms_vram_hold {
    void *window;             /* reserved once per boot, BAR0 offset 0 */
    uint32_t capacity;
    uint32_t phys;            /* BAR0 bus address of the hold */
    int handle;
    uint32_t generation;
    bool held, wc;
    struct radeon_kms_vram_plan plan;
    const char *reason;       /* the last refusal */
};

/* The heap claimed and mapped for the module: 0 and *window (BAR0 offset
 * 0), *window_bytes (= heap end), the heap; -errno and nothing held. */
int radeon_kms_vram_take(struct radeon_kms_vram_hold *, const struct radeon_kms_vram_ops *,
                         const struct radeon_kms_vram_in *, uint32_t phys);
/* After the module is gone: the heap unmapped, its claim released. */
int radeon_kms_vram_give(struct radeon_kms_vram_hold *, const struct radeon_kms_vram_ops *);
#endif
