/* SPDX-License-Identifier: MIT
 * fx-i915 round 4 (gen3): the kernel seam of the Gallium i915 host test
 * (tests/host/gallium_i915_test.c, test_gallium_i915.py).
 *
 * The test drives the CiukiOS Gallium module (libciuki-gallium.so) only
 * through the cm_* boundary with display.driver = CG_FAMILY_I915. Whatever
 * the module asks of the kernel arrives at cm_display.ioctl; the test's
 * recorder checks each request there (number and argument size against
 * Linux v6.1.100 include/uapi/drm/i915_drm.h, the requests that must never
 * leave the client, every EXECBUFFER2 batch through libdrm 2.4.110's
 * drm_intel_decode) and hands it, unchanged, to ONE function of this
 * structure:
 *
 *     int ioctl(void *ctx, unsigned long request, void *arg);
 *
 *   request  the unchanged Linux ioctl number (_IOC_SIZE(request) is the
 *            size of *arg), or one of the module's private type-'C'
 *            requests of sdk/gallium/cg_drm.h (CG_DRM_IOCTL_PRESENT and,
 *            round 8, CG_DRM_IOCTL_MAP/UNMAP: libdrm.c cg_drm_mmap);
 *   arg      the caller's argument record, as drm_ioctl receives it after
 *            its copy_from_user; user pointers inside it (data_ptr,
 *            buffers_ptr, relocs_ptr, gp.value, the drm_version strings)
 *            are addresses in this process, read and written directly
 *            (copy_from_user/copy_to_user/put_user of the same process);
 *   returns  0 or -errno, the value Linux's ioctl handler returns.
 *
 * The recorder itself reads objects only through that function (GEM_PREAD
 * of the batch object before it forwards an EXECBUFFER2; round 8: a GTT map
 * of the colour object after a present), so it works with any kernel
 * behind the seam.
 *
 * Two kernels can stand behind it:
 *   - the recording stub of tests/host/gallium_i915_stub.c (this round): a
 *     GEM object table with PWRITE/PREAD, relocation processing and
 *     Linux v6.1.100's answers for the queries; it executes nothing
 *     (renders = 0), so only the client's requests and batches are
 *     evidence;
 *   - the real i915 kernel port with a gen3 GPU model (the end-to-end
 *     test): provide another gallium_i915_kernel_open whose ioctl enters
 *     the port's client ioctl path (the port's CONTROL_REF entry: argument
 *     copied in, handler, argument copied out) for one open client, set
 *     renders = 1, and link it in place of the stub. With renders = 1 the
 *     test also checks the pixels glReadPixels returns and that the object
 *     named by CG_DRM_IOCTL_PRESENT holds the frame.
 *
 * What a kernel must answer for this client (libdrm_intel 2.4.110 and the
 * Mesa 21.3.9 i915 winsys; the full table with argument sizes is in
 * build/codex/i915-gallium-notes.md):
 *   DRM_IOCTL_VERSION (name "i915"), DRM_IOCTL_I915_GETPARAM (CHIPSET_ID,
 *   HAS_EXECBUF2 must succeed; HAS_BSD, HAS_BLT, HAS_RELAXED_FENCING,
 *   HAS_EXEC_ASYNC, HAS_WAIT_TIMEOUT, HAS_LLC, HAS_VEBOX, HAS_EXEC_SOFTPIN,
 *   NUM_FENCES_AVAIL may fail), DRM_IOCTL_I915_GEM_GET_APERTURE, GEM_CREATE,
 *   DRM_IOCTL_GEM_CLOSE, GEM_PWRITE, GEM_PREAD, GEM_SET_DOMAIN (the wait),
 *   GEM_BUSY, GEM_MADVISE, GEM_EXECBUFFER2_WR (libdrm 2.4.110
 *   intel_bufmgr_gem.c:2369 always sends the _WR form), GEM_THROTTLE, and
 *   CG_DRM_IOCTL_PRESENT (or -ENOTTY: the client then reads the frame back
 *   and copies it into the display plane itself); round 7: GEM_SET_TILING
 *   (X) and GEM_GET_TILING; round 8: GEM_MMAP_GTT, CG_DRM_IOCTL_MAP of its
 *   offset (the address of a mapping of the object as the CPU sees it
 *   through the GTT) and CG_DRM_IOCTL_UNMAP.
 * What never arrives (the recorder fails the test if it does): GEM_MMAP,
 * GEM_MMAP_OFFSET, GEM_FLINK/GEM_OPEN, PRIME, USERPTR. */
#ifndef GALLIUM_I915_KERNEL_H
#define GALLIUM_I915_KERNEL_H
#include <stdint.h>

struct gallium_i915_kernel {
    /* The one entry: see above. */
    int (*ioctl)(void *ctx, unsigned long request, void *arg);
    /* GEM handles the client still holds (the leak check after cm_destroy);
     * NULL: not checked. */
    unsigned (*live_objects)(void *ctx);
    /* Release the kernel side (after the last cm_destroy). */
    void (*close)(void *ctx);
    void *ctx;
    /* The kernel executes the batches on a GPU model: pixel results are
     * evidence and the test checks them. */
    int renders;
};

/* GALLIUM_I915_KERNEL_NO_PRESENT: answer CG_DRM_IOCTL_PRESENT with -ENOTTY
 * (a kernel without that request), so the client's CPU read-back runs. */
#define GALLIUM_I915_KERNEL_NO_PRESENT 1u
/* fx-i915 round 5, GALLIUM_I915_KERNEL_PLATFORM: the end-to-end kernel binds
 * the module through the production gen3 platform
 * (src/kernel/drivers/video/intel2d/i915_platform.c: the hardware probe,
 * the render3d backend's attach, layout (family 14), reserve = the real
 * intel2d engine's gen3 hand-over + bind, present_bo into the leased
 * scanout, unreserve = unbind + take-back) instead of creating it on the
 * model's lease directly; the stub ignores it. */
#define GALLIUM_I915_KERNEL_PLATFORM 2u

/* One kernel with one open client for the PCI device ID `pci_device`
 * (vendor 8086). 0 or -errno. */
int gallium_i915_kernel_open(struct gallium_i915_kernel *, uint32_t pci_device, unsigned flags);
#endif
