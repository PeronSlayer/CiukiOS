/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 5: radeon2d's render3d backend for the R300/R4xx KMS module
 * on the shared Linux DRM layer (docs/design/f7-family-radeon-r300.md
 * section 13.6; gpu-platform-complete.md 4.1, 4.8 and 12; the interface
 * fx-gpuplat published in linuxdrm/adapter.h and fx-svga's kernel platform
 * linuxdrm/kernel.h). It mirrors vmwaresvga/vmwgfx_owner.c, the first
 * owner of that interface:
 *
 *   start (radeon2d)        radeon_kms_backend_configure with the active 2D
 *                           engine, the PCI function, the BAR mappings and
 *                           the 3D heap: the backend is the family's only
 *                           for an ID of the frozen list (radeon_kms_identify)
 *   render3d attach         the service, registered with the adapter
 *                           (device NULL: QUERY plans layouts, nothing bound)
 *   first client's OPEN     render3d reserve: linuxdrm_kernel_init, then the
 *                           handover owner (radeon_kms/owner.h) prepares and
 *                           loads the module inside radeon2d's presenter
 *                           section; the adapter gets the bound device
 *   DRM_IOCTL_RADEON_CS     one 3D request each (the module's engine hook:
 *                           radeon2d's presenter section, 2D idle and saved,
 *                           the CP restarted when not retained; round 7, D19
 *                           replaced: the claim then parks with the CP running
 *                           the queued work, and the adapter's poll releases it
 *                           after RADEON_KMS_HOLD_US or for a mode change)
 *   OPEN of the whole mode  round 7 (D18 replaced): the scanout object's
 *                           flink name in ciuki_drm_info.front and its pitch
 *                           in color_pitch: the client's GPU blit into it is
 *                           the present (a CS writing it is waited for)
 *   CIUKI_DRM_IOCTL_PRESENT the CPU fallback: present_bo releases a retained
 *                           CP, then the module's present (the writers'
 *                           fences, D7 on expiry) whose owner hook copies the
 *                           rows into the scanout at (0,0), clipped to the mode;
 *                           a window drawable's client: recorded by the adapter
 *   PRESENT_WINDOW          fx-gpuhist round 24: the same CPU fallback per box
 *                           (radeon_kms_present_rects, h_present at the box);
 *                           a window's OPEN never gets the scanout's name
 *   last client's CLOSE     render3d unreserve: the module unloaded, the CP
 *                           and bus mastering off, radeon2d's 2D context back
 *   2D owner's stop         radeon_kms_backend_stop before radeon2d's
 *                           runtime_stop: render3d_close of the service, the
 *                           owner's stop
 *   lost                    the owner's quarantine hook: radeon2d's engine
 *                           quarantined (VESA fallback), the service lost,
 *                           3D off for the boot
 *
 * The module is staged, not linked into VMM.ELF yet (design 13.7): this
 * file is compiled with it into radeon_kms_staged.o, and radeon2d's
 * driver.c reaches it through weak references once it is linked. */
#ifndef CIUKI_RADEON2D_KMS_OWNER_H
#define CIUKI_RADEON2D_KMS_OWNER_H
#include <stdbool.h>
#include <stdint.h>

/* CG_FAMILY_R300 of sdk/gallium/ciuki_gallium.h (ciuki_drm_info.driver). */
#define RADEON_KMS_GALLIUM_FAMILY 11u

struct radeon_engine;
struct render3d_backend;
struct linuxdrm_platform;
/* Round 6 (design 14.1), round 7 (15.3): what radeon2d lends for one
 * module lifetime: the module's aperture length (the whole VRAM, the DDX's
 * FbMapSize; the module's BAR0 length), the 3D heap (VRAM offsets: all but
 * radeon2d's part) and the on-demand CPU mappings of the aperture
 * (io_map/io_unmap: the layer's ioremap, linuxdrm.h; aperture_window NULL).
 * A grant with aperture_window and no io_map is the round-6 form (host
 * tests of a pre-mapped window). */
struct radeon_kms_vram_grant {
    void *aperture_window;
    uint64_t aperture_bytes, heap_first, heap_end;
    void *io_ctx;
    void *(*io_map)(void *ctx, unsigned int offset, unsigned int bytes, int caching);
    void (*io_unmap)(void *ctx, void *address, unsigned int bytes);
    int (*io_query)(void *ctx, const void *address, unsigned int bytes,
                     unsigned long long *physical, int *applied);
};
struct radeon_kms_backend_host {
    int (*firmware_restore)(void *ctx, const unsigned int scratch[8]);
    void *ctx;
    struct radeon_engine *engine;          /* radeon2d's active engine (registers, scanout, quarantine) */
    uint32_t generation;                   /* the scanout generation the 2D owner serves */
    unsigned int vendor, device, irq;      /* the owner's PCI function */
    uint64_t aperture_base, aperture_bytes, register_base;
    void *aperture_window, *register_window;   /* radeon2d's CPU mappings of BAR0 and BAR2 */
    unsigned int register_bytes;
    uint64_t heap_first, heap_end;         /* the 3D heap in VRAM (byte offsets, page aligned) */
    /* PCI configuration space of the function (bus mastering of the CP). */
    int (*config)(void *ctx, int write, unsigned int where, unsigned int bytes, unsigned int *value);
    int (*rom)(void *ctx, const unsigned char **data, size_t *bytes);
    void (*rom_release)(void *ctx, const unsigned char *data, size_t bytes);
    /* One byte register write through radeon2d's mapping (RADEON PLL index
     * writes, WREG8): 0 or -errno. Optional. */
    int (*write8)(void *ctx, unsigned int reg, unsigned char value);
    /* The caller's memory for radeon_kms_ioctl clients (radeon_kms_owner_host
     * copy_from_user/copy_to_user). NULL in the kernel: the adapter's
     * clients copy through the layer (struct linuxdrm_user); the host tests
     * drive module-level clients. */
    unsigned long (*copy_from_user)(void *ctx, void *to, unsigned long long from, unsigned long n);
    unsigned long (*copy_to_user)(void *ctx, unsigned long long to, const void *from, unsigned long n);
    /* The kernel's linuxdrm platform (linuxdrm_kernel_platform()); the host
     * tests pass their own. */
    const struct linuxdrm_platform *services;
    /* Round 6 (directive item 1): radeon2d's VRAM for the module's lifetime
     * (kms_host.c over kms_vram.c): at the first OPEN the heap is planned
     * against the live claims, claimed and mapped in the aperture window
     * (0 and the grant, else -errno with nothing held); after the unload it
     * is unmapped and released. NULL: the static aperture/heap fields above
     * (the round-5 host tests). */
    int (*vram_hold)(void *ctx, struct radeon_kms_vram_grant *out);
    void (*vram_release)(void *ctx);
    /* Attempt history of the module's first lifetime (key "3d-r300kms").
     * BEGIN before the first load, END after clean unload/bounded refusal.
     * Previous attempts and store errors are diagnostic only (fx-gpugates);
     * shutdown cancellation still stops new work. NULL: no marker. */
    int (*marker)(void *ctx, bool clear, bool *previous);
    /* Round 8 (appended): the function's subsystem IDs (pci_func sub_vendor,
     * sub_device), for upstream's AGP-mode quirk list (radeon_agp.c 275-286). */
    unsigned int subsystem_vendor, subsystem_device;
    /* D27: SYSTEM_AGP_* policy; separate durable bring-up attempt. NULL
     * marker is for model callers predating this interface. */
    unsigned int agp_mode;
    int (*agp_marker)(void *ctx, bool clear, bool *previous);
    int (*agp_fallback)(void *ctx);
};

/* After radeon2d's activation of a start: replaces the previous start's
 * record (refused while a module is loaded); a family lost earlier keeps
 * 3D off for the boot. */
void radeon_kms_backend_configure(const struct radeon_kms_backend_host *);
bool radeon_kms_backend_selected(void);
const struct render3d_backend *radeon_kms_backend(void);
/* Before radeon2d's runtime_stop: the service closed (its client, the
 * module, the engine given back). 0, -EBUSY (transient: a client
 * transaction runs), or -EIO (the module keeps the device). */
int radeon_kms_backend_stop(void);
/* The 2D owner stopped (after radeon_kms_backend_stop succeeded). */
void radeon_kms_backend_forget(void);

struct radeon_kms_backend_stats {
    bool configured, selected, loaded, lost;
    int last_error;
    const char *reason;
    uint32_t attaches, loads, load_failures, unloads, layouts, presents;
    uint32_t scanout_offers, present_failures;   /* round 7: GPU present names given, CPU fallback failures */
    bool provider;                               /* c21: serving clients on the KMS provider */
    uint32_t back_offers, provider_presents, authentications;   /* c21 */
    bool away;                                   /* c22: the provider's device is with the firmware */
    uint32_t aways, resumes, away_refusals;      /* c22 */
    uint32_t window_offers, window_presents;     /* c22: window backs named; window copies (c22 provider, fx-gpuhist round 24 guest) */
    uint32_t lease_epoch, kept_stops;            /* c23: the epoch clients are kept under, guest stops that kept them */
    uint32_t invalidates, stale_refusals;        /* c24: server invalidations seen, stale PRESENTs answered ESTALE */
    const char *marker;                          /* round 7 (D23): none, armed, ended, kept, retained, failed */
    bool back_held, window_held;                 /* fx-radeonops final round: the lease's DRI2 and window backs */
    uint32_t client_closes;                      /* fx-radeonops final round: lease holder closes (client_closed) */
};
void radeon_kms_backend_get_stats(struct radeon_kms_backend_stats *);
/* Round 7 (D23): an earlier boot's unfinished attempt keeps 3D off for this
 * boot (radeon2d's summary then reports DISPLAY_ATTEMPT_RETAINED). */
bool radeon_kms_backend_attempt_retained(void);
/* fx-r300 c21 (docs/design/f7-family-radeon-r300.md 21.34): production
 * Gallium PRESENT on the KMS provider. While RADEON.CKM's worker has the
 * activated ATI KMS server's front attached as the display's frame (the
 * module loaded by the provider, not by this backend), it provides these
 * operations on that server; the backend then serves 3D clients as Mesa's
 * DRI2 loader is served by an X server: a whole-mode OPEN gets the
 * server's VRAM back buffer by name (ciuki_drm_info.back, color_pitch) on
 * a primary file the server authenticated, and PRESENT of that object is
 * the server's GPU copy into the front (DRI2CopyRegion). Each operation is
 * one server turn; the backend runs it inside the display's presenter
 * section (fbdev_render3d_enter of `generation`, the attached frame's).
 * NULL (radeon_kms_backend_provide): withdrawn (the worker unloads the
 * module); the backend's clients are closed first, the back released.
 * fx-r300 c22 (design 21.35): the worker hands the device back to the
 * firmware with the module kept loaded and the server away from its VT
 * (Linux keeps radeon.ko and its clients across a VT switch). It gives the
 * same record again with `away` set: the backend keeps its clients and the
 * back and answers every request with -EAGAIN (libdrm's drmIoctl repeats
 * it) until the record comes again without `away`, its generation then the
 * new frame's; `epoch` names the server's screen, a new one (the screen
 * re-created for another layout) took the old back with it. */
struct radeon_kms_backend_provider {
    void *ctx;
    uint32_t generation, width, height, bpp;
    int (*authenticate)(void *ctx, unsigned int magic);
    int (*acquire)(void *ctx, unsigned int *token, unsigned int *name, unsigned int *pitch);
    int (*submit)(void *ctx, unsigned int token);
    int (*release)(void *ctx, unsigned int token);
    bool away;                 /* c22 */
    uint32_t epoch;            /* c22 */
    /* c22 (design 21.36): DRI2 of a GL window on the server (DRI2GetBuffers
     * BackLeft of a window of width x height; DRI2CopyRegion of the window
     * at x,y through box[i] = {x1, y1, x2, y2}, its visible boxes in screen
     * coordinates, 1..32; release). One server turn each. */
    int (*window_acquire)(void *ctx, unsigned int width, unsigned int height, unsigned int *token,
                          unsigned int *name, unsigned int *pitch);
    int (*window_submit)(void *ctx, unsigned int token, int x, int y, const int (*box)[4], unsigned int count);
    int (*window_release)(void *ctx, unsigned int token);
    /* c24 (design 21.42): the server's DRI2 invalidations of this screen
     * (a mode or size set through it): a change with the same epoch keeps
     * the clients and makes the backs they held stale (ESTALE, then
     * CIUKI_DRM_BUFFERS), as DRI2InvalidateBuffers does. */
    uint32_t invalidations;
};
void radeon_kms_backend_provide(const struct radeon_kms_backend_provider *);
/* fx-r300 c22 (design 21.36): the provider-mode halves of the adapter hooks
 * a window drawable's client reaches (fx-gpuhist round 24, lead decision 4
 * of 2026-11-29: drm.c marks the client's service window_open and the
 * adapter calls present_window_bo). window_layout: the client's OPEN gets
 * its own back of the window's size by name (info->back, color_pitch), as
 * DRI2GetBuffers gives a window its back on X.Org; a QUERY plans without
 * acquiring. present_window: the recorded object must be that back, whole
 * and in its pitch; rect[i] = {source x, y, destination x, y, width,
 * height} (drm.c drm_window_rects, already clipped to the screen); every
 * rectangle must place the back at one window origin; the server copies
 * the back through those boxes (DRI2CopyRegion for a window); count 0: 0.
 * -EAGAIN while the provider is away, -ENODEV lost or a back that died with
 * its screen, -EOPNOTSUPP without the provider or the back. */
struct render3d_service;
struct ciuki_w32_render3d_args;
struct ciuki_drm_info;
struct ciuki_drm_present;
struct linuxdrm_file;
struct fb_device;
int radeon_kms_backend_window_layout(const struct render3d_service *, const struct ciuki_w32_render3d_args *,
                                     struct ciuki_drm_info *);
/* c24 (design 21.41): `frame` is the object the adapter holds for the
 * record (fx-gpuhist round 25, adapter.h present_window_bo): its flink name
 * must be the window's back; record->handle is never resolved again. */
struct drm_gem_object;
int radeon_kms_backend_present_window(void *ctx, struct linuxdrm_file *, struct drm_gem_object *frame,
                                      const struct ciuki_drm_present *record, const struct ciuki_drm_info *lease,
                                      const struct fb_device *fb, const uint32_t (*rect)[6], unsigned count);

/* fx-kmod K2 (docs/design/kernel-modules.md KM2, KM14 step 4, section 5 K2
 * "radeon2d's weak radeon_kms_backend* references become provider
 * operations"): the 2D owner's side of this backend as one operation table.
 * radeon2d's kms_host.c used to name each entry point as a weak symbol,
 * NULL until the staged KMS object was linked; a module may not carry a
 * weak undefined reference (every undefined symbol of a .CKM is an import
 * the kernel must export, KM2), and RADEON.CKM always links the KMS object.
 * kms_host.c therefore reaches the backend through this table only, an
 * ordinary reference inside the module, as a Linux driver reaches an
 * optional part through an ops structure the part defines rather than
 * through weak symbols (for example struct drm_driver's hooks,
 * include/drm/drm_drv.h v6.12). Defined by kms_owner.c. */
struct radeon_kms_backend_operations {
    void (*configure)(const struct radeon_kms_backend_host *);
    bool (*selected)(void);
    const struct render3d_backend *(*backend)(void);
    int (*stop)(void);
    void (*forget)(void);
    bool (*attempt_retained)(void);
    void (*provide)(const struct radeon_kms_backend_provider *);   /* fx-r300 c21 */
};
extern const struct radeon_kms_backend_operations radeon_kms_backend_operations;
#endif
