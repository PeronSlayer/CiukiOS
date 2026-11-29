/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gap61 (G5): seam of the Linux v4.4 DRI1 radeon module port. The whole
 * module (radeon_cp.c, radeon_state.c, radeon_mem.c, radeon_irq.c,
 * drm_buffer.c, ati_pcigart.c) is linked into one object that exports only
 * radeon_mesa_* (see build.py). Two instances run the same original code:
 *  - the verifier: the original load/firstopen/master/CP-init lifecycle on a
 *    private register file, then every client ioctl through the original
 *    handlers into a staging ring; nothing in it reaches hardware;
 *  - the transport: the same lifecycle on the owner's MMIO with a private
 *    PCI GART, which replays the verifier's completed staging ring.
 * No PCI discovery, client pointer, mapping or interrupt is part of it. */
#ifndef CIUKI_RADEON_MESA_H
#define CIUKI_RADEON_MESA_H
#include <stdint.h>
#include <stddef.h>

/* Private GART layout (bytes from the GART start); one contiguous coherent
 * allocation of RADEON_MESA_GART_BYTES backs it. */
#define RADEON_MESA_RING_BYTES 65536u
#define RADEON_MESA_RPTR_OFFSET 65536u        /* ring read pointer and scratch writeback */
#define RADEON_MESA_BUFFERS_OFFSET 131072u    /* RADEON_MESA_BUFFERS x 64 KiB DMA buffers */
#define RADEON_MESA_BUFFER_BYTES 65536u
/* fx-legacydrm round 5 (design L.8.1, L.9): 4 DMA buffers aged by the
 * hardware's LAST_DISPATCH, so the asynchronous CP can read one while the
 * next request fills another; the client heap moved from 256 to 384 KiB. */
#define RADEON_MESA_BUFFERS 4u
#define RADEON_MESA_HEAP_OFFSET 393216u       /* client GART heap (radeon_mem.c region GART) */
/* fx-legacydrm round 6, lead decision R5-2: the client GART heap is the
 * GART texture area of the xf86-video-ati 6.14.6 DDX's default layout for
 * R100/R200 (radeon_driver.c 2438-2445: RADEON_DEFAULT_GART_SIZE 8 MB,
 * RADEON_DEFAULT_RING_SIZE 1 MB, RADEON_DEFAULT_BUFFER_SIZE 2 MB,
 * radeon_dri.h 42-46; radeon_dri.c 653-680 RADEONDRIInitGARTValues: ring
 * map 1 MiB + 4 KiB, the read-pointer page, 2 MiB of buffers, the rest
 * s = 8 MiB - 3 MiB - 8 KiB = 5234688 rounded down to its texture
 * granularity 2^RADEONMinBits((s - 1) / 64) = 2^17: 39 x 128 KiB). The
 * ring and the 4 DMA buffers keep this port's measured sizes (L.9.4); the
 * private GART grows to hold the DDX's heap after them (5.25 MiB, was
 * 1 MiB with a 640 KiB heap). */
#define RADEON_MESA_DDX_GART_TEX_BYTES 5111808u
#define RADEON_MESA_HEAP_BYTES RADEON_MESA_DDX_GART_TEX_BYTES
#define RADEON_MESA_GART_BYTES (RADEON_MESA_HEAP_OFFSET + RADEON_MESA_HEAP_BYTES)
#define RADEON_MESA_STAGING_BYTES 262144u     /* verifier staging ring */

/* Owner services. read/write/write8 are the existing owner's bounded MMIO
 * accessors (transport only). dma_alloc returns pinned, coherent,
 * physically contiguous pages below 4 GiB; *bus is authoritative. */
struct radeon_mesa_io {
    void *ctx;
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    uint32_t (*read)(void *, unsigned);
    void (*write)(void *, unsigned, uint32_t);
    void (*write8)(void *, unsigned, uint8_t);
    void (*delay_us)(void *, unsigned);
    void *(*dma_alloc)(void *, uint32_t, uint32_t *);
    void (*dma_free)(void *, void *, uint32_t, uint32_t);
    void (*barrier)(void *);
    /* fx-legacydrm round 5, optional: one step of a bounded wait of the
     * asynchronous CP (ring space), outside nothing the caller holds but its
     * own section: 0 to test again (after a presenter sleep), nonzero once
     * the caller's bound has passed. NULL: no second test. */
    int (*pause)(void *);
};

/* Chip identity, as Linux passes it to radeon_driver_load: family is the
 * radeon_family value (CHIP_R100 .. CHIP_RV280) and flags the rest of the
 * drm_pciids.h driver_data (RADEON_IS_MOBILITY, RADEON_SINGLE_CRTC, ...);
 * r200 selects the R200 CP microcode and init function. */
struct radeon_mesa_chip {
    uint32_t pci_id, family, flags, r200;
    uint32_t mc_fb_location, config_aper_size; /* owner register values, read once */
};

/* The private client: color/depth targets and the texture extent are
 * card offsets inside the owner's exclusive VRAM heap. */
struct radeon_mesa_config {
    struct radeon_mesa_chip chip;
    uint32_t width, height, color_bits, depth_bits;
    uint32_t heap_first, heap_bytes, front, back, depth, color_pitch, depth_pitch;
    uint32_t texture, texture_bytes;
    /* fx-legacydrm: the transport's installed interrupt line, which the
     * verifier's GETPARAM RADEON_PARAM_IRQ_NR answers (Linux pdev->irq);
     * 0: none installed (Mesa takes its no-IRQ path). */
    uint32_t irq;
    /* fx-legacydrm round 5 (docs/design/mesa-drm-port.md L.10): 1 when the
     * owner laid front and back out as CRTC scanouts of the leased mode
     * (abi.h CIUKI_DRM_INFO_PAGE_FLIP): DRM_RADEON_FLIP is admitted. The
     * CRTC_OFFSET_CNTL and CRTC2_OFFSET_CNTL the owner read then seed the
     * register file, which radeon_do_init_pageflip reads (RADEON_READ) to
     * add the flip latch in the ring. */
    uint32_t flip, crtc_offset_cntl, crtc2_offset_cntl;
};

/* staged_bytes (fx-q3cpu round 5): CONTROL_REF command-buffer bytes that
 * drm_buffer_copy_from_user found already in place (one copy, not two). */
struct radeon_mesa_stats { uint64_t submissions, words, draws, rejected, gart_bytes, texture_bytes, staged_bytes; };

/* One staged DMA buffer copy for the transport (texture uploads). */
struct radeon_mesa_dma { uint32_t offset; const void *data; uint32_t bytes; };

struct radeon_mesa_user;
struct radeon_mesa_host {
    void *ctx;
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    /* Synchronous: returns after the transport proved completion. On error
     * the owner retains every resource and quarantines. */
    int (*submit)(void *, const uint32_t *, unsigned, const struct radeon_mesa_dma *, unsigned);
    int (*idle)(void *);
    /* Copy into the client GART heap (offset from its start). */
    int (*gart_write)(void *, uint32_t, const void *, uint32_t);
    /* CPU access to the exclusive VRAM heap at a card offset. */
    int (*memory)(void *, uint32_t, void *, uint32_t, int);
    /* fx-q3cpu round 6, optional: the caller's bytes (user, address) copied
     * straight into the client GART heap at offset, the one copy of a
     * CONTROL_REF GART write (gart_write then needs no kernel staging).
     * -EFAULT if the caller's range cannot be read. */
    int (*gart_write_user)(void *, uint32_t, const struct radeon_mesa_user *, uint32_t, uint32_t);
    /* fx-legacydrm round 5 (lead decisions 1 and R4-1; mesa-drm-port.md
     * L.8.1, L.9), optional, both or neither: the asynchronous CP.
     * queue replaces submit: the DMA buffer copies, then the words to the
     * running CP; nothing waits for the engine (ring space only, bounded).
     * ages returns the hardware's SCRATCH_REG0-3 (GET_SCRATCH: LAST_FRAME,
     * LAST_DISPATCH, LAST_CLEAR, LAST_SWI); with reg < 4 it first waits,
     * bounded, until scratch[reg] >= target (upstream's unsigned tests:
     * radeon_freelist_get, radeon_wait_irq, Mesa's frame and BO waits), on
     * the module's software interrupt for reg 3 when one is installed.
     * Never called inside the verifier's port section. */
    int (*queue)(void *, const uint32_t *, unsigned, const struct radeon_mesa_dma *, unsigned);
    int (*ages)(void *, uint32_t *, unsigned reg, uint32_t target);
    /* fx-legacydrm round 5 (L.10), with config.flip: the console's scanout
     * written back by the owner (CRTC_OFFSET/CNTL as the 2D owner qualified
     * them, CRTC2's as read at OPEN), after the module's own flip-back. */
    int (*scanout_home)(void *);
};

/* fx-legacydrm round 5: ages() reg for "no wait". */
#define RADEON_MESA_NO_WAIT 4u
/* Results of one control (copied back to the client in the wire args).
 * scratch: SCRATCH_REG0-3 as the client reads them (synchronous transport:
 * the emulated completion; asynchronous: the hardware's); sarea: the
 * module's SAREA last_frame/last_dispatch/last_clear (what it dispatched,
 * fx-legacydrm round 5). */
struct radeon_mesa_result { uint32_t scratch[4]; uint32_t value; uint32_t sarea[3]; };

struct radeon_mesa;
struct radeon_mesa *radeon_mesa_create(const struct radeon_mesa_host *, const struct radeon_mesa_config *);
void radeon_mesa_destroy(struct radeon_mesa *);
int radeon_mesa_control(struct radeon_mesa *, unsigned, const void *, uint32_t, struct radeon_mesa_result *);
/* fx-q3cpu round 5: the transport's copy_from_user (render3d drm.h
 * drm_user_copy), restated so the verifier needs no framework header. */
struct radeon_mesa_user { void *ctx; int (*read)(void *, void *, uint32_t, uint32_t); };
/* CONTROL_REF (ciuki_drm_ioctl_ref): argument is the kernel's copy of the
 * cm_radeon_wire header, the payload is the caller's data range: a command
 * buffer is copied once, to the pages radeon_cp_cmdbuf's drm_buffer takes;
 * texture rows, stipple mask and depth boxes are copied by upstream's own
 * copy_from_user; a GART write is copied once, from the caller into the
 * GART heap (host.gart_write_user; without it, one kernel staging copy). */
int radeon_mesa_control_ref(struct radeon_mesa *, unsigned, const void *, uint32_t, uint32_t, uint32_t,
                            const struct radeon_mesa_user *, struct radeon_mesa_result *);
/* Raw byte access to a private extent (CIUKI_DRM_FRONT/BACK/DEPTH/TEXTURE). */
int radeon_mesa_transfer(struct radeon_mesa *, uint32_t, uint32_t, void *, uint32_t, int);
void radeon_mesa_get_stats(const struct radeon_mesa *, struct radeon_mesa_stats *);
/* fx-legacydrm round 5: the asynchronous verifier's counts (host models). */
struct radeon_mesa_async_stats { uint64_t queued, buffer_waits, irq_waits, frame_waits; };
void radeon_mesa_get_async_stats(const struct radeon_mesa *, struct radeon_mesa_async_stats *);
/* Bytes of verifier RAM one client charges (staging ring, buffers, arena). */
uint32_t radeon_mesa_resident_bytes(void);
/* PRESENT: the original radeon_cp_dispatch_swap with the private front
 * buffer as source and the leased scanout (card offset, pitch in bytes,
 * 64-byte multiple) as destination, one box of the drawable size. */
int radeon_mesa_present(struct radeon_mesa *, uint32_t, uint32_t);
/* fx-gpuhist round 24: PRESENT_WINDOW, radeon_cp_dispatch_swap's blit per rectangle rect[i] = {sx, sy, dx, dy, width,
 * height} from the client's plane at card offset `plane` (its front or back) to the leased scanout (card offset,
 * pitch in bytes, 64-byte multiple); callers admit the boxes (drm_window_boxes_check). At most RADEON_MESA_WINDOW_RECTS. */
#define RADEON_MESA_WINDOW_RECTS 32u
int radeon_mesa_present_rects(struct radeon_mesa *, uint32_t scanout, uint32_t pitch, uint32_t plane,
                              const uint32_t (*rect)[6], unsigned count);
/* fx-legacydrm round 5 (L.10): nonzero once a DRM_RADEON_FLIP reached the
 * module (radeon_do_init_pageflip), until radeon_mesa_flip_cleanup: the CRTC
 * may show the client's planes and PRESENT is refused. */
int radeon_mesa_flipping(const struct radeon_mesa *);
/* fx-legacydrm round 6 (lead decision R5-6; L.12.1): while flipping, the
 * VRAM offset of the plane the module's last radeon_cp_dispatch_flip shows
 * (back_offset once pfCurrentPage became 1, front_offset once it became 0;
 * frame x/y are 0 here) and that flip's frame age (LAST_FRAME = SCRATCH_REG0
 * once it ran). 0 without a flip. */
int radeon_mesa_shown(const struct radeon_mesa *, uint32_t *offset, uint32_t *frame);
/* The client's close: radeon_master_destroy's flip back to page 0
 * (radeon_cp_dispatch_flip when pfCurrentPage is 1) submitted and proven
 * idle, radeon_driver_preclose's page_flipping = 0, then host.scanout_home
 * (also after a failure: the error stands, the caller keeps the heap), since
 * page 0 here is the client's private front, not the X server's front
 * buffer. 0 without flipping. */
int radeon_mesa_flip_cleanup(struct radeon_mesa *);

/* Transport. */
struct radeon_mesa_cp;
struct radeon_mesa_cp *radeon_mesa_cp_create(const struct radeon_mesa_io *, const struct radeon_mesa_chip *,
                                             const void *, size_t);
/* Original radeon_driver_load/firstopen/master_create, NEW_MEMMAP and
 * radeon_cp_init (forced PCI GART). On failure nothing stays enabled
 * except what radeon_mesa_cp_destroy can prove released. */
int radeon_mesa_cp_begin(struct radeon_mesa_cp *);
int radeon_mesa_cp_submit(struct radeon_mesa_cp *, const uint32_t *, unsigned, const struct radeon_mesa_dma *, unsigned);
int radeon_mesa_cp_gart_write(struct radeon_mesa_cp *, uint32_t, const void *, uint32_t);
/* fx-q3cpu round 6: the same bounds, the bytes read from the caller
 * (copy_from_user straight into the GART pages); -EFAULT if unreadable. */
int radeon_mesa_cp_gart_write_user(struct radeon_mesa_cp *, uint32_t, const struct radeon_mesa_user *, uint32_t, uint32_t);
int radeon_mesa_cp_idle(struct radeon_mesa_cp *);
/* fx-legacydrm round 5 (L.9): the asynchronous CP. queue copies the DMA
 * buffers, starts the CP if stopped (radeon_do_cp_start) and writes the
 * words with the original ring macros; it waits for ring space with the
 * original radeon_wait_ring (bounded by io.pause) and refuses (-EBUSY,
 * the rest unwritten) beyond, where upstream's BEGIN_RING ignores the
 * timeout. The CP then keeps running. release: radeon_do_cp_idle (flush,
 * purge, wait-until-idle) and radeon_do_cp_stop, the end of every
 * synchronous submission. ages: GET_SCRATCH 0-3. wait_irq: the original
 * radeon_irq_wait on the installed software interrupt (DRM_WAIT_ON 3 s);
 * -EOPNOTSUPP without an installed interrupt. running: the CP retained. */
int radeon_mesa_cp_queue(struct radeon_mesa_cp *, const uint32_t *, unsigned, const struct radeon_mesa_dma *, unsigned);
int radeon_mesa_cp_release(struct radeon_mesa_cp *);
int radeon_mesa_cp_ages(struct radeon_mesa_cp *, uint32_t *);
int radeon_mesa_cp_wait_irq(struct radeon_mesa_cp *, uint32_t);
int radeon_mesa_cp_running(const struct radeon_mesa_cp *);
/* fx-legacydrm: the module's interrupt on the shared DRI1 core
 * (src/kernel/drivers/video/drm/dri1_irq.h), after radeon_mesa_cp_begin, as
 * the X.Org DDX calls drmCtlInstHandler after radeon_cp_init. irq_init
 * runs dri1_init(vbl) with the original radeon_irq.c hooks and the CRTC
 * count radeon_driver_load passed drm_vblank_init; the platform binds its
 * chain slot to vbl next, then irq_install runs drm_legacy_irq_install
 * (preinstall, the shared line, postinstall). vbl is the platform's and
 * must stay valid until radeon_mesa_cp_destroy returned 0, whose original
 * lastclose (radeon_do_cleanup_cp) uninstalls it; after a refused free_irq
 * the core keeps vbl bound but never enters the transport again, so vbl
 * (not the transport) must outlive the platform's dri1_kernel_release.
 * A refused free_irq after a failed postinstall keeps the transport
 * (-EBUSY from irq_install, broken). */
struct dri1_device;
struct dri1_platform;
struct dri1_wait_vblank;
int radeon_mesa_cp_irq_init(struct radeon_mesa_cp *, struct dri1_device *, const struct dri1_platform *, unsigned slot);
int radeon_mesa_cp_irq_install(struct radeon_mesa_cp *, unsigned irq);
/* drm_wait_vblank_ioctl on the installed interrupt; -EOPNOTSUPP without. */
int radeon_mesa_cp_wait_vblank(struct radeon_mesa_cp *, struct dri1_wait_vblank *);
/* The installed line (GETPARAM RADEON_PARAM_IRQ_NR's pdev->irq), 0 none. */
unsigned radeon_mesa_cp_irq(const struct radeon_mesa_cp *);
/* fx-legacydrm round 3 (lead decision 6): power, as upstream. suspend: the
 * CP idled and stopped if running (the DDX's LeaveVT CP_STOP), then the
 * original radeon_suspend (GEN_INT_CNTL 0); submissions answer -EAGAIN
 * until resume. resume: the original radeon_resume (irq_enable_reg back),
 * then radeon_cp_resume -> radeon_do_resume_cp (PCI GART, microcode, ring
 * buffer, engine reset, SW interrupt), as the DDX's EnterVT runs
 * RADEONDRIResume. The client, its verifier, the GART heap and the
 * interrupt stay. A failure marks the transport broken (the owner
 * quarantines; nothing is freed). */
int radeon_mesa_cp_suspend(struct radeon_mesa_cp *);
int radeon_mesa_cp_resume(struct radeon_mesa_cp *);
/* Stops the CP, disables the PCI GART and frees its pages; on failure all
 * DMA backing stays pinned. */
int radeon_mesa_cp_destroy(struct radeon_mesa_cp *);
#endif
