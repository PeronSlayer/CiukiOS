/* SPDX-License-Identifier: GPL-2.0-only
 * fx-chromeh6 part 3 (obligation 4a): the kernel owner of the VIA Chrome9 HD
 * function of the VX900 (PCI 1106:7122), the second display provider of
 * UNICHROM.CKM. It owns the board for the display class and binds the whole
 * Chrome9 DRM module (chrome9/, rxrbln/via-chrome9 f27a5925) on the shared
 * Linux DRM layer with the kernel's resources. Event map:
 *
 *   probe/eligible   1106:7122, display class, header 0, memory decode on,
 *                    bus 0 (chrome9_detect_vram reads D0F3 on the GPU's bus,
 *                    the CBU D0F0/D0F2/D0F3 on bus 0); BAR0/BAR1 16 MiB
 *                    memory BARs, BAR2 the frame buffer aperture holding the
 *                    firmware scanout inside its first 16 MiB (the module's
 *                    local pool begins at 16 MiB, chrome9_gem.c
 *                    chrome9_sl_init); the D0F3 DRAM controller 1106:3410
 *   attempt_begin    the keyed Automatic Skip Driver marker "chrome9"
 *   start            claims (BAR0, BAR1, BAR2 from 16 MiB to its end, the
 *                    colour and mono VGA port ranges), the register windows
 *                    (CHROME9_OWNER_REG_WINDOW of BAR0 and BAR1: every
 *                    register the module names lies below it), the layer's
 *                    kernel platform (linuxdrm_kernel_init: pages below the
 *                    module's dma_bits mask, freeable ioremap of BAR2
 *                    ranges, the routed INTx line), the module parameters
 *                    enable=1, engine=1, kms=1, fixed_iga1=1 and
 *                    cursor_sf=1, chrome9_port_create; the module stays bound while this
 *                    mode is in force (as Linux binds it once at boot); then
 *                    the presentation (part 3 obligation 4c, decision D2):
 *                    the X.Org modesetting DDX 0.9.0 in xddx (msddx/) opens
 *                    the module's primary node, sets the firmware mode's
 *                    size on IGA1 with its dumb front, the firmware picture
 *                    is copied into that front and fbdev borrows it
 *                    (fbdev_accel_scanout); the server's errors and
 *                    warnings go to klog ("[display] chrome9 ddx",
 *                    ratelimited as printk_ratelimited)
 *   render3d attach  the service registered with the adapter
 *                    (linuxdrm_ciuki_register) on the bound device
 *   stop             (ops->stop, the sole stop authority; a mode change,
 *                    DOS full screen, shutdown) the front copied back to the
 *                    firmware frame buffer and fbdev's view withdrawn, the
 *                    DDX destroyed (CloseScreen: CRTC off, its DRM file
 *                    closed), render3d_close of the service,
 *                    chrome9_port_destroy (chrome9_pci_remove:
 *                    engine quiesce, GART and SR restore, IRQ freed, bus
 *                    mastering off), the windows revoked, the claims
 *                    released after the idle proof; display.c then hands
 *                    the display to the firmware (VBE). A retained module
 *                    (wedged engine, quarantined device) keeps its claims
 *                    quarantined: the owner is lost for the boot
 *   lease            io.valid: every claim and the scanout's frame buffer
 *                    generation still current; a revoked lease makes the
 *                    module quarantine itself before any register access
 *
 * The 2D desktop draws with the CPU into the DDX's front (modesetting 0.9.0
 * has no 2D acceleration: capabilities 0); IGA1 scans it out through the
 * snooped GART. The cursor is the module's IGA1 hardware icon (cursor_sf=1,
 * its two images in the module's local pool, which the module maps page
 * range by page range: patches 0006-0008), driven through the DDX
 * (capability bit 1 when the DDX reports the cursor plane); a module that
 * cannot initialise it is bound again with upstream's default cursor_sf=0,
 * whose path continues without the pool, and the release's software cursor
 * applies. */
#ifndef CIUKI_UNICHROME_CHROME9_OWNER_H
#define CIUKI_UNICHROME_CHROME9_OWNER_H
#include <stdbool.h>
#include <stdint.h>

#define CHROME9_OWNER_VENDOR 0x1106u
#define CHROME9_OWNER_DEVICE 0x7122u
#define CHROME9_OWNER_D0F3 0x3410u              /* VX900 DRAM controller (chrome9_drv.c chrome9_detect_vram) */
#define CHROME9_OWNER_REG_BYTES 0x01000000u     /* BAR0/BAR1 (docs/research/chrome9-hd-hardware.md) */
#define CHROME9_OWNER_REG_WINDOW 0x00010000u    /* mapped part: 2D/3D/CR/DMA, MMIO VGA 83xx, HDMI/DDC Cxxx */
#define CHROME9_OWNER_LOCAL_FIRST 0x01000000u   /* chrome9_sl_init: the local pool begins at SZ_16M */
#define CHROME9_OWNER_GART_PAGES (0x10000u / 4u)   /* chrome9_engine.c CHROME9_GART_ENTRIES */
#define CHROME9_OWNER_TAIL_RESERVED (0x10000u + 2u * 4096u)  /* GART table, query and PPC pages */

struct chrome9_owner_stats {
    bool active, lost, blocked, registered, engine_ready, marker_persisted, marker_retained;
    const char *decision, *reason;
    int last_error, create_error;
    /* fx-chromeh6 part 6: the first chrome9_port_create's answer of the
     * last start (create_error is the final one, after a cursor rebind) and
     * the cursor refusal the module reported in that probe (0: none; only
     * then the owner binds again with cursor_sf=0) */
    int first_create_error, cursor_refusal;
    uint32_t starts, stops, creates, create_failures, destroys, retained;
    /* fx-chromeh6 part 4: binds repeated with cursor_sf=0 after the
     * cursor's refusal; the cursor_sf of the bound module */
    uint32_t cursor_rebinds;
    bool cursor_sf;
    /* fx-chromeh6 part 4: X server log lines written to klog, and those
     * the ratelimit suppressed */
    uint32_t ddx_log_lines, ddx_log_suppressed;
    uint32_t mmio_reads, mmio_writes, mmio_refused, port_reads, port_writes, port_refused;
    uint32_t cfg_reads, cfg_writes, cfg_refused, clflushes, wbinvds, lease_checks, lease_failures;
    uint32_t attaches, layouts, presents;
    /* fx-chromeh6 part 4: layouts granted to the Chrome9 Gallium client,
     * PRESENT/window copies that failed, window presents with boxes */
    uint32_t layouts_granted, present_failures, window_presents;
    uint32_t irq;
    /* the presentation (obligation 4c) */
    bool presenting;
    uint32_t ddx_starts, ddx_failures, ddx_refused, ddx_destroys;
    int ddx_error;
};
void chrome9_owner_get_stats(struct chrome9_owner_stats *);
/* The bound module (NULL when none): diagnostics and the host tests. */
struct chrome9_port *chrome9_owner_port(void);
/* UNICHROM.CKM's exit: the register windows reserved once per load. */
void chrome9_owner_module_release(void);
#endif
