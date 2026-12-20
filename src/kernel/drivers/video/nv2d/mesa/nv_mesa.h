/* SPDX-License-Identifier: GPL-2.0-only
 * fx-mesanv stage 2: seam of the Linux v3.3 nouveau DRM port. The whole port
 * (the nouveau units of the NV04-NV2x 3D path, TTM, drm_gem.c, drm_mm.c,
 * drm_hashtab.c, drm_global.c, lib/rbtree.c and the CiukiOS glue) is linked
 * into one object that exports only nv_mesa_* (see build.py).
 *
 * Lifecycle: nv_mesa_create loads the TTM and nouveau modules (their own
 * module_init), which probe the owner's PCI function through drm_pci_init
 * and run the original nouveau_load/nouveau_card_init on the owner's
 * registers; then it opens two DRM files with the drm_open semantics: the
 * display server's (the DRI2 buffers, the 2D channel for SWAP and PRESENT)
 * and the client's. Native display-only creation retains just the server
 * and channel; drawable acquire/release adds/drains a client and its DRI2
 * buffers without reloading the device or restoring KMS. Every client request then runs the original ioctl
 * handler (nouveau_ioctls[], drm_gem_*_ioctl). nv_mesa_destroy closes both
 * files and unloads the modules (nouveau_unload/nouveau_card_takedown,
 * ttm_exit). The display owner (nv2d) must have handed PFIFO, PGRAPH and
 * PRAMIN over before create and takes them back after destroy. */
#ifndef CIUKI_NV_MESA_H
#define CIUKI_NV_MESA_H
#include <stdint.h>
#include <stddef.h>

/* Owner services. read/write/read8/write8 reach BAR0 (offsets below
 * 0x01000000, PRAMIN at 0x700000 included); heap is the CPU mapping of the
 * exclusive VRAM heap (card offset heap_first, heap_bytes long), the only
 * VRAM the port maps. dma_alloc returns one pinned, coherent 4 KiB page
 * below 4 GiB and its bus address; the owner reserves at least ram_budget
 * bytes of such pages before create, so dma_alloc does not fail while TTM's
 * own accounting (objects up to half of ram_budget, page pools up to a
 * quarter) admits an allocation: ttm_page_pool_fill_locked miscounts its
 * pool when an allocation fails inside a fill (upstream defect, recorded in
 * docs/validation/fx-mesanv.md). step is one wait step of the owner (on
 * the host: the GPU model advances); it may be NULL. */
struct nv_mesa_environment {
    uint32_t power_provider;
    uint32_t ac; /* UINT32_MAX: unknown, 0: battery, 1: AC, 2: backup */
    uint32_t power_events;
    int32_t power_error;
    uint32_t backlight_method;
    uint32_t backlight_current;
    uint32_t backlight_percent;
    uint32_t backlight_sequence;
    int32_t backlight_error;
    uint32_t lid; /* UINT32_MAX: unknown/no lid, 0: closed, 1: open */
};
struct linuxdrm_agp;
struct nv_mesa_io {
    void *ctx;
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
    uint32_t (*read)(void *, uint32_t);
    void (*write)(void *, uint32_t, uint32_t);
    uint8_t (*read8)(void *, uint32_t);
    void (*write8)(void *, uint32_t, uint8_t);
    uint64_t (*now_ns)(void *);
    void (*delay_us)(void *, unsigned);
    void *(*dma_alloc)(void *, uint32_t *);
    void (*dma_free)(void *, void *, uint32_t);
    int (*bus_master)(void *, int);
    void (*step)(void *);
    void (*log)(void *, const char *);
    /* Optional platform services for the original VBIOS loader/interpreter.
     * rom_copy returns the image byte count (1..capacity) or -errno. The
     * owner alone enables ROM decode, claims/maps it, copies its PCI image
     * and restores decoding/mappings on every clean return. No pointer escapes.
     * -EIO means uncertain restoration/ownership: stop DMA, quarantine and
     * retain the module/claim; no subsequent source may rescue admission.
     * bios_fb_map lends the WHOLE BAR1 aperture exclusively, before TTM or
     * scanout creation (destructive INIT_COMPUTE_MEM). It must establish
     * every page up front; the v3.3 interpreter assumes page maps succeed.
     * A heap/scanout lease is insufficient. bios_fb_unmap returns the lease;
     * its mapping must remain CPU-valid until that call, including on fault.
     * The shared aperture owner refuses while scanout/heap/tail claims are
     * live. Missing/refused callbacks cause explicit initialization refusal. */
    /* Requester-bound shared AGP operations, optional as a complete group.
     * The owner must bind these to this PCI function, never linuxdrm_active().
     * map/unmap borrow CPU mappings of the acquired AGP aperture only.
     * Backing pages remain pinned until a successful unbind. No callback
     * may silently discard a failed unbind. Missing services use PCI GART. */
    const struct linuxdrm_agp *agp;
    /* Optional sticky platform error for the shared group's void free/release.
     * Nonzero means retain backing and quarantine, including after release. */
    int (*agp_status)(void *);
    void *(*agp_map)(void *, uint32_t bus, uint32_t bytes);
    void (*agp_unmap)(void *, void *, uint32_t bytes);
    int (*rom_copy)(void *, void *, uint32_t capacity);
    void *(*bios_fb_map)(void *, uint32_t bytes);
    void (*bios_fb_unmap)(void *, void *, uint32_t bytes);
    int (*bios_fb_status)(void *);
    /* Complete optional routed IRQ group. attach retains the supplied
     * service/context until synchronous detach succeeds. The service runs
     * under the presenter's reservation, never in hard IRQ context. -ENODEV
     * from attach selects polling; other errors fail initialization. */
    int (*irq_attach)(void *, int (*service)(void *), void *);
    int (*irq_detach)(void *);
    int (*irq_status)(void *);
    /* Optional deferred CPU heap grant. With cfg.heap == NULL, original
     * BIOS parsing/POST runs first; only its successful return calls this
     * service, before PM/VRAM/TTM initialization. It must have retired the
     * whole-BAR BIOS borrow and must return exactly the configured heap.
     * Refusal aborts load; -EIO retains uncertain platform backing. */
    int (*heap_acquire)(void *, uint32_t first, uint32_t bytes, volatile uint8_t **);
    /* Conventional PCI config, serialized by the owner. Peer functions may
     * be read for original nForce detection; writes are bound-function only.
     * Width is 1, 2 or 4, naturally aligned. Errors never return invented data.
     * Both callbacks are required together; PM refuses when absent. */
    int (*pci_read)(void *, uint16_t bdf, unsigned offset, unsigned width, uint32_t *);
    int (*pci_write)(void *, uint16_t bdf, unsigned offset, unsigned width, uint32_t);
    /* Optional cache-only platform snapshots for this bound owner. Never
     * evaluates AML or takes framebuffer/DRM ownership from a callback. */
    int (*environment)(void *, struct nv_mesa_environment *);
    /* Optional cache-only copy of the ACPI LCD output's _DDC EDID (Linux
     * acpi_video_get_edid(ACPI_VIDEO_DISPLAY_LCD)): whole 128-byte blocks,
     * at most `bytes`; returns bytes copied or a negative errno. */
    int (*acpi_panel_edid)(void *, uint8_t *, unsigned bytes);
    /* Retained sleep only: every BO map is detached, DMA/IRQ stopped.
     * Retire heap, reserved/tail and scanout BAR1 claims, keeping the virtual
     * reservation. Resume's heap_acquire must return that same VA with a
     * fresh mapping authority, after exclusive original POST. */
    int (*heap_release)(void *);
    /* Native CPU virtual views, a complete optional group. Frames are owner
     * physical addresses (x86 identity DMA), not arbitrary client bus values.
     * bind validates live backing/cache authority; NULL frames revokes PTEs.
     * A reservation survives backing changes/PM until its explicit release. */
    void *(*cpu_reserve)(void *, uint32_t bytes);
    int (*cpu_bind)(void *, void *, const uint32_t *frames, uint32_t count, int iomem);
    void (*cpu_release)(void *, void *, uint32_t bytes);
};

/* The adapter as the owner found it. bar0/bar1 are bus addresses; irq is
 * the PCI line Linux would request (routed when the complete IRQ group
 * attaches, otherwise master-masked polling). mmio_cookie is the base of a
 * reserved, never dereferenced 16 MiB virtual range used as the BAR0
 * ioremap cookie. Linux allocates objects only inside the heap: the port
 * reserves [0, heap_first) and everything above it as pinned objects the
 * moment TTM's VRAM manager exists. width/height/cpp/zcpp describe the DRI2
 * buffers; scanout_offset/scanout_pitch the leased scanout. */
struct nv_mesa_config {
    uint16_t pci_bdf;
    uint16_t pci_device, pci_subsystem_vendor, pci_subsystem_device;
    uint32_t bar0, bar1, bar1_bytes, irq;
    uint32_t vram_bytes;   /* the owner's sizing (nv2d_vram); Linux's own detection must agree */
    uintptr_t mmio_cookie;
    volatile uint8_t *heap;
    uint32_t heap_first, heap_bytes;
    uint32_t ram_budget;
    uint32_t width, height, cpp, zcpp;
    uint32_t scanout_offset, scanout_pitch;
    uint32_t debug;
    /* KMS server only: defer drawable BOs/client file until a GL borrow. */
    uint32_t display_only;
    /* Resolved GPU programming identity for a 00f/02e bridge alias. Zero
     * means pci_device on direct devices; PCI config/requester stays real. */
    uint16_t engine_device;
};

struct nv_mesa_stats {
    uint64_t ioctls, refused, pushbufs, interrupts, swaps, presents, bo_writes, bo_reads;
    uint64_t write_bytes, read_bytes, wait_steps, works;
    uint32_t chipset, vram_bytes, fb_available, gart_bytes, channels;
    uint32_t boot_core_khz, boot_memory_khz, performance_levels;
    uint32_t kms_crtcs, kms_connectors, kms_encoders;
    uint32_t kms_hotplug_generation;
    /* BIOS scripts ran before KMS saved its inherited graph. That graph
     * alone cannot prove the pre-POST firmware console on teardown. */
    uint32_t bios_restore_required;
    uint32_t platform_notifications;
};

struct nv_mesa;
/* Kernel-private display files. The caller serializes with the retained
 * device's owner reservation. These are never Linux records or process FDs.
 * One trusted display file can create names; authenticated primary clients
 * can import them only while that same master remains current. */
struct nv_mesa_display_file;
struct nv_mesa_display_map;
struct nv_mesa_scanout;
int nv_mesa_display_open(struct nv_mesa *, int display, struct nv_mesa_display_file **);
int nv_mesa_display_close(struct nv_mesa_display_file *);
int nv_mesa_display_ioctl(struct nv_mesa_display_file *, uint32_t, void *, uint32_t);
int nv_mesa_display_map(struct nv_mesa_display_file *, uint64_t, size_t, void **,
                        struct nv_mesa_display_map **);
int nv_mesa_display_unmap(struct nv_mesa_display_map *);
long nv_mesa_display_read(struct nv_mesa_display_file *, void *, size_t);
/* Owner-serialized CPU view retirement/reacquisition. GEM references and
 * retained pointer identities survive; no extra placement pin is taken.
 * Original KMS/channel pins remain with their original owners.
 * Resume requires the owner to have restored the exact backing mappings.
 * A failed reacquisition quarantines and keeps every lease rooted. */
int nv_mesa_display_cpu(struct nv_mesa *, int acquire);
/* Snapshot of the actual DDX-programmed CRTC/front, with no CPU pointer.
 * Refuses differing active fronts, an unowned framebuffer or lost device. */
int nv_mesa_display_scanout(struct nv_mesa *, struct nv_mesa_scanout *);
/* Kernel-private copied attribute view. IDs are monotonic for this retained
 * device and cannot name removed/replaced attributes. No store entry is
 * exported to clients; original stores stay private to the personality. */
struct nv_mesa_attribute {
    uint32_t id;
    uint32_t mode;
    char device[32];
    char name[64];
};
int nv_mesa_attribute_next(struct nv_mesa *, uint32_t after, struct nv_mesa_attribute *);
int nv_mesa_attribute_read(struct nv_mesa *, uint32_t id, char *, uint32_t bytes);
struct nv_mesa_scanout;
int nv_mesa_suspend(struct nv_mesa *);
int nv_mesa_resume(struct nv_mesa *, struct nv_mesa_scanout *);
struct linuxdrm_kms_output;
struct linuxdrm_kms_mode;
/* Read-only copied KMS records, using the shared platform's record format.
 * The matching v3.3 helpers perform detection/EDID; no Linux object pointer
 * or mode-setting ownership crosses this boundary. Presenter serialized. */
int nv_mesa_kms_output(struct nv_mesa *, uint32_t index, struct linuxdrm_kms_output *,
                      struct linuxdrm_kms_mode *, uint32_t max);
/* Kernel-private native scanout lease. The display owner serializes all
 * entries with render/IRQ service, stops CPU drawing before set/flip/restore,
 * and keeps its aperture lease throughout. Both linear buffers are pinned
 * and mapped until the next successful set or restore; failed calls do not
 * publish new pointers. A fault retains both old and candidate backing.
 * An initial set refuses an existing DRM scanout (another display owner).
 * output is the connector index used by kms_output; timing comes only from
 * the original connector's probed mode list. No Linux object escapes. */
struct nv_mesa_scanout {
    volatile uint8_t *pixels[2];
    uint32_t offset[2];
    uint32_t pitch, bytes, width, height, cpp, front;
    uint32_t connector_id, crtc_id, hotplug_generation;
};
int nv_mesa_kms_set(struct nv_mesa *, uint32_t output, uint32_t width, uint32_t height,
                   uint32_t cpp, struct nv_mesa_scanout *);
/* Synchronous original nouveau page flip: returns after channel/fence
 * completion, never just after crtc->fb has changed in software. */
int nv_mesa_kms_flip(struct nv_mesa *, unsigned buffer, struct nv_mesa_scanout *);
/* Disable the managed mode, restore original saved CRTC/encoder registers,
 * then unmap/unpin/free. Error retains the transaction for quarantine. */
int nv_mesa_kms_restore(struct nv_mesa *);
/* Detach both temporary BO CPU maps after a checked drain, before the
 * platform transfers front's page-aligned subrange to fbdev. Set/flip and
 * restore refuse while detached. Reacquire only after fbdev's mapping and
 * lease have returned and every heap VA has been re-established. */
int nv_mesa_kms_cpu(struct nv_mesa *, int acquire, struct nv_mesa_scanout *);
/* A failed create with -EIO ends hardware use for this boot. The owner
 * must retain its DMA reservation/heap and refuse module unload: the port
 * may retain backing while the original Linux initializer unwinds. */
int nv_mesa_create(const struct nv_mesa_io *, const struct nv_mesa_config *, struct nv_mesa **);
/* Closes both files, unloads the modules and frees every allocation. A
 * failure leaves the adapter quarantined (the GPU may still own pages). */
int nv_mesa_destroy(struct nv_mesa *);
/* One GL client may borrow a published native device. Original KMS/server
 * state stays alive; each acquire creates fresh DRI2 names and a client
 * file. release proves all channels idle before dropping any client/BO
 * reference. Neither entry restores the mode nor destroys the device.
 * All are private, serialized by the same owner/presenter as CONTROL. */
int nv_mesa_drawable_acquire(struct nv_mesa *, struct nv_mesa_config *);
int nv_mesa_drawable_release(struct nv_mesa *);
/* Checked fence drain for the native presenter's sync/stop. */
int nv_mesa_idle(struct nv_mesa *);
/* K2 unload query, serialized with all other port operations: -EBUSY for
 * a live instance or any quarantine retained for the boot, zero otherwise.
 * The owner must also drain presenter/provider entries and its own leases. */
int nv_mesa_unload_ready(void);
/* One copied wire request (sdk/mesa/drivers/nouveau/wire.h): payload holds
 * bytes of the record; the reply is written in place. */
int nv_mesa_control(struct nv_mesa *, uint32_t command, void *payload, uint32_t bytes);
/* The same request still in its wire header (struct cm_nouveau_wire):
 * version, command and length are checked before nv_mesa_control. */
int nv_mesa_wire(struct nv_mesa *, uint32_t command, void *record, uint32_t bytes);
/* fx-q3cpu round 5 (lead decision 2026-11-21 23:40 items 1-2): the
 * transport's copy_from_user/copy_to_user of the calling process (render3d
 * drm.h drm_user_copy; restated so the port needs no framework header). */
struct nv_mesa_user {
    void *ctx;
    int (*read)(void *, void *, uint32_t, uint32_t);
    int (*write)(void *, uint32_t, const void *, uint32_t);
};
/* CONTROL_REF (ciuki_drm_ioctl_ref): argument is the kernel's copy of the
 * wire header and the Linux ioctl record (Linux drm_ioctl's kdata, replies
 * written in place, copied back by the transport with nv_mesa_reply_bytes).
 * GEM_PUSHBUF keeps its three user pointers (buffers, push, relocs): the
 * original nouveau_gem_ioctl_pushbuf copies them with its own u_memcpya and
 * writes the presumed offsets back with DRM_COPY_TO_USER, here through user.
 * BO_WRITE/BO_READ name the bytes as the data range (one copy between the
 * caller and the object). */
int nv_mesa_control_ref(struct nv_mesa *, uint32_t command, void *argument, uint32_t argument_bytes,
                        uint32_t data_address, uint32_t data_bytes, const struct nv_mesa_user *);
/* Linux drm_ioctl's out_size for a CONTROL record (wire header first) or a
 * CONTROL_REF argument: the header and the ioctl record when the ioctl is
 * _IOR/_IOWR (the command's DRM_IOCTL_* direction in the ioctl table, as
 * drm_ioctl reads it), GEM_PUSHBUF's flattened buffer list (presumed
 * offsets) and BO_READ's bytes too on the inline record; 0 otherwise. */
uint32_t nv_mesa_reply_bytes(uint32_t command, const void *record, uint32_t bytes);
/* fx-gpunv render minor (render3d drm.h open_render; abi.h
 * CIUKI_DRM_RENDER_TOKEN): a render file, the file a Linux process opens on
 * the render node (v6.1.100 drm_drv.c DRM_MINOR_RENDER, drm_file.c
 * drm_open_helper: never master, no authentication). It opens on a loaded
 * device beside the server, the display files and a borrowed client and
 * owns only what it creates: no DRI2 buffer, name, swap or present. Each
 * request runs the original v3.3 handler after the v6.1.100 render-file
 * permission (drm_ioctl.c drm_ioctl_permit 531-553 with the
 * DRM_RENDER_ALLOW flags of nouveau_drm.c nouveau_ioctls[] 1183-1198 and
 * drm_ioctl.c drm_ioctls[] 650-652): GEM_FLINK, GEM_OPEN and SETPARAM
 * answer -EACCES, as do the private SWAP and ADMISSION (the lease holder's
 * present and provisional check). BO_WRITE/BO_READ reach the file's own
 * objects only, as a render node's mmap of its GEM offsets. Its channels
 * and work are excluded from the borrowed client's admission evidence.
 * close proves the file's channels idle, then releases it as drm_release
 * (nouveau_preclose, GEM release); -EIO retains it with the lost device.
 * nv_mesa_destroy and nv_mesa_suspend answer -EBUSY while one is open.
 * Serialized with every other entry by the owner, as CONTROL. */
struct nv_mesa_render;
int nv_mesa_render_open(struct nv_mesa *, struct nv_mesa_render **);
int nv_mesa_render_close(struct nv_mesa_render *);
/* nv_mesa_wire and nv_mesa_control_ref of a render file. */
int nv_mesa_render_wire(struct nv_mesa_render *, uint32_t command, void *record, uint32_t bytes);
int nv_mesa_render_control_ref(struct nv_mesa_render *, uint32_t command, void *argument, uint32_t argument_bytes,
                               uint32_t data_address, uint32_t data_bytes, const struct nv_mesa_user *);
/* fx-gpunv A9: CIUKI_DRM_WAIT_VBLANK of the lease holder's WGL client (abi.h
 * ciuki_drm_wait_vblank, the same four words): Linux v3.3 drm_irq.c
 * drm_wait_vblank on the client's file. The caller sleeps outside the
 * presenter section between calls: poll 1 checks once and answers
 * NV_MESA_VBLANK_PENDING while the target lies ahead, with type/sequence
 * rewritten to the absolute target (RELATIVE and NEXTONMISS consumed) for
 * the next call; poll 2 is the caller's 3 s bound (DRM_WAIT_ON's -EBUSY,
 * the reply filled). fx-gpunv review r1 finding 4: a state that refuses the
 * wait for now (the device in Stand by, the scanout lent to a full-screen
 * owner, the client's DRM file not open yet) answers -EAGAIN at once, never
 * -EBUSY, so the client fails that frame only and keeps its swap control
 * (-EBUSY withdraws it: sdk/gallium/frontend.c vblank_wait,
 * sdk/mesa/dri_platform.c drmWaitVBlank). Every other answer is upstream's
 * with the union copied back (_IOWR). EVENT is refused (-EINVAL): the WGL
 * client has no DRM file to read. */
#define NV_MESA_VBLANK_PENDING 1
struct nv_mesa_vblank { uint32_t type, sequence, tval_sec, tval_usec; };
int nv_mesa_wait_vblank(struct nv_mesa *, struct nv_mesa_vblank *, int poll);
/* Back to front (DRI2 SWAP) and front to the leased scanout (PRESENT), both
 * with the 2D engine on the server's channel (xf86-video-nouveau copy). */
int nv_mesa_swap(struct nv_mesa *);
int nv_mesa_present(struct nv_mesa *);
/* fx-gpuhist round 24: a window drawable's swap, the front (back 0) or back
 * (back 1) DRI2 buffer copied per rectangle rect[i] = {sx, sy in the buffer,
 * dx, dy on the scanout, width, height} with the same 2D engine, then the
 * scanout's fence waited (GEM_CPU_PREP); count 0 waits alone. A rectangle
 * outside the buffer or the scanout reservation: -EINVAL, nothing sent. */
int nv_mesa_present_window(struct nv_mesa *, uint32_t back, const uint32_t (*rect)[6], unsigned count);
/* fx-gpuhist round 26 (lead decision 2): the CPU copy of a 16-bit frame of the other layout than the desktop's. The
 * DRI2 front (back 0) or back (back 1) buffer is waited for (GEM_CPU_PREP) and mapped (nouveau_bo_map), then
 * copy(ctx, plane, pitch, plane_bytes) runs on it (the owner passes drm_convert_copy with the same rectangles
 * nv_mesa_present_window takes); the 2D engine is not used. -EINVAL for a rectangle outside the buffer: nothing
 * waited, mapped or copied. */
typedef int (*nv_mesa_cpu_copy)(void *ctx, const volatile void *plane, uint32_t pitch, uint64_t plane_bytes);
int nv_mesa_present_cpu(struct nv_mesa *, uint32_t back, const uint32_t (*rect)[6], unsigned count,
                        nv_mesa_cpu_copy copy, void *ctx);
/* Deliver pending interrupts and due work; nonzero after a lost device. */
int nv_mesa_poll(struct nv_mesa *);
void nv_mesa_get_stats(const struct nv_mesa *, struct nv_mesa_stats *);
#endif
