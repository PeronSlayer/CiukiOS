/* Shared platform boundary of every DDX port. Private kernel interface,
 * not a userspace or SDK ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_SERVICES_H
#define CIUKI_XDDX_SERVICES_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>

/* One real-mode software interrupt, as xf86ExecX86int10 issues it. */
struct xddx_regs {
    uint32_t ax, bx, cx, dx, si, di;
    uint16_t es;
    uint8_t num;
};
enum xddx_map_kind {
    XDDX_MAP_REGISTERS,  /* the driver's register aperture (a PCI memory range) */
    XDDX_MAP_FRAMEBUFFER,/* video memory (a write-combined PCI range); see xddx_services.map */
    XDDX_MAP_VGA         /* legacy A0000h window (font planes), 64 KiB */
};
/* Read-only PCI catalogue for chipset/UMA discovery by upstream DDX code. */
struct xddx_pci_function {
    uint8_t bus, device, function, revision;
    uint16_t vendor_id, device_id, subvendor_id, subdevice_id;
    uint32_t device_class;
};
struct xddx_crtc_mode;
struct xddx_vga;
struct xddx_option { const char *name, *value; };
/* AGP information is measured by the kernel provider, never inferred from
 * framebuffer dimensions. Page counts use the AGP ABI's 4 KiB pages. */
struct xddx_agp_info {
    uint32_t bridge_id, mode, base, size;
    uint32_t total_pages, system_pages, used_pages;
};
/* Platform services. Mappings and port access come from leases the caller
 * already owns; the port never creates a hardware owner of its own. */
/* Native VT admission around the complete original driver callbacks. The
 * optional provider retains client files/BOs; no event grants a VGA lease.
 * LEAVE_ABORT is issued only before LeaveVT starts. Once a callback has
 * failed, admission stays closed until a qualified owner recovery. */
enum xddx_dri1_vt_event {
    XDDX_DRI1_LEAVE_PREPARE = 1,
    XDDX_DRI1_LEAVE_ABORT,
    XDDX_DRI1_LEAVE_COMMIT,
    XDDX_DRI1_ENTER_PREPARE,
    XDDX_DRI1_ENTER_ABORT,
    XDDX_DRI1_ENTER_COMMIT,
    XDDX_DRI1_RECOVER_PREPARE,
    XDDX_DRI1_RECOVER_STOP,
    XDDX_DRI1_RECOVER_START,
    XDDX_DRI1_RECOVER_VERIFY,
    XDDX_DRI1_RECOVER_COMMIT,
    XDDX_DRI1_RECOVER_ABORT,
    XDDX_DRI1_ENTER_VERIFY
};
struct xddx_services {
    void *ctx;
    /* Optional native read-only files. Close relinquishes the opaque handle
     * even when it reports failure. Read returns bytes or negative errno,
     * never more than requested; no callback may retain the buffer. */
    int (*file_open)(void *, const char *path, void **handle);
    long (*file_read)(void *, void *handle, void *buffer, size_t bytes);
    int (*file_close)(void *, void *handle);
    /* Optional writable streams for upstream command decoders/AUB capture.
     * mode uses the C fopen vocabulary. Open returns a handle only on
     * success; close has the same consuming contract as file_close above.
     * Write returns a short count or negative errno. No CPU BO copies. */
    int (*stream_open)(void *, const char *path, const char *mode, void **handle);
    long (*stream_write)(void *, void *handle, const void *, size_t);
    int (*stream_flush)(void *, void *handle);
    /* Borrowed immutable option string, valid through this server session. */
    const char *(*environment)(void *, const char *name);
    /* Drivers may dereference the returned pointers directly (image transfer
     * areas, cursor images); each driver port documents which parts. All
     * other register access goes through reg_read/reg_write with the offset
     * inside the register aperture.
     * Between xddx_leave and the next xddx_enter the server accesses
     * none of its mappings: the platform may withdraw their backing (to give
     * the device to the firmware) provided the same addresses are valid
     * again before it enters. Otherwise it must close the port first. */
    int (*map)(void *, enum xddx_map_kind, uint64_t physical, uint32_t bytes, void **);
    void (*unmap)(void *, enum xddx_map_kind, void *, uint32_t bytes);
    uint32_t (*reg_read)(void *, uint32_t offset, unsigned width);
    void (*reg_write)(void *, uint32_t offset, unsigned width, uint32_t value);
    uint8_t (*port_in)(void *, uint16_t port);
    void (*port_out)(void *, uint16_t port, uint8_t value);
    /* Optional 32-bit port access (inl/outl) for drivers that program an
     * I/O-decoded register block (xf86-video-mach64 block or sparse I/O).
     * Same lease rules as port_in/port_out. When NULL the native profile
     * performs four byte accesses in ascending address order. */
    uint32_t (*port_in32)(void *, uint16_t port);
    void (*port_out32)(void *, uint16_t port, uint32_t value);
    void (*delay_us)(void *, unsigned);
    uint64_t (*now_us)(void *);
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *, size_t bytes); /* exact alloc size */
    /* First `bytes` of the video BIOS image; negative errno when unavailable. */
    int (*rom)(void *, uint8_t *out, unsigned bytes);
    /* Optional (fx-gap61 tdfxddx): one aligned dword of the driver's own PCI
     * function's configuration space (offset < 256), for drivers that read
     * their BARs and chip configuration registers there (xf86-video-tdfx
     * TDFXInitChips). Negative errno: unavailable. The separate optional
     * checked update below keeps write authorization with the platform;
     * without it the server refuses configuration writes. */
    int (*config_read)(void *, unsigned offset, uint32_t *value);
    /* Optional checked masked configuration update on the bound PCI function.
     * The provider restricts offsets/masks and owns serialization. Negative
     * errno latches config_write_failed and stops subsequent MMIO writes. */
    int (*config_write)(void *, unsigned offset, uint32_t mask, uint32_t value);
    /* Optional. printf-style message and its arguments. Native services
     * consume floating conversions without formatting them; the firmware
     * profile's generated views use integer messages. Never use FPU printf. */
    void (*log)(void *, const char *format, va_list);
    /* Firmware broker capability: required by the VBE profile only.
     * Transport failures latch and stop further accesses in that operation. */
    int (*int10)(void *, struct xddx_regs *);
    /* xf86Int10AllocPages: zeroed 4 KiB pages below 1 MiB, in one segment. */
    void *(*real_alloc)(void *, unsigned pages, uint32_t *linear);
    void (*real_free)(void *, void *base, unsigned pages);
    /* xf86int10Addr: at least 1024 readable bytes at a real-mode linear
     * address (BIOS strings and the mode list), or NULL. */
    const void *(*real_view)(void *, uint32_t linear);
    int (*port_read)(void *, uint16_t port, uint8_t *value);
    int (*port_write)(void *, uint16_t port, uint8_t value);
    /* Monitor configuration and optional protection of explicit timings. */
    bool (*mode_allowed)(void *, unsigned width, unsigned height);
    bool (*timing_allowed)(void *, uint32_t clock_hz, unsigned htotal, unsigned vtotal);
    void (*panel)(void *, unsigned width, unsigned height);
    /* Checked extensions: errors latch in the calling compilation view.
     * These borrow the caller's exact leases; no service acquires ownership.
     * checked_unmap may fail and must then retain its mapping ledger entry. */
    int (*checked_map)(void *, uint64_t physical, uint32_t bytes, bool framebuffer, void **);
    int (*checked_unmap)(void *, void *, uint32_t bytes);
    int (*read)(void *, uint32_t offset, unsigned width, uint32_t *);
    int (*write)(void *, uint32_t offset, unsigned width, uint32_t value);
    int (*checked_delay_us)(void *, unsigned);
    int (*vga_init)(void *, const struct xddx_crtc_mode *, struct xddx_vga *);
    int (*vga_save)(void *, struct xddx_vga *, unsigned flags);
    int (*vga_restore)(void *, const struct xddx_vga *, unsigned flags);
    int (*vga_protect)(void *, bool);
    /* Private scratch marshaling, bounded by the firmware provider. */
    int (*int10_data)(void *, struct xddx_regs *, void *, unsigned bytes);
    int (*fb_write)(void *, uint32_t offset, const void *, uint32_t bytes);
    /* Optional (fx-q3cpu round 7, Savage): one word of the status shadow
     * the platform programmed for the chip (the frame-buffer status area or
     * the DRI page), for the driver's ShadowWait/ShadowWaitQueue. Negative
     * errno (latched): unavailable or the platform's wait bound expired. */
    int (*status_read)(void *, unsigned word, uint32_t *value);
    /* Optional read-only PCI catalogue: index starts at 0; -ENOENT ends it.
     * No BAR probing. Config reads require a catalogue
     * entry supplied by this platform and an aligned offset below 256. */
    int (*pci_at)(void *, unsigned index, struct xddx_pci_function *);
    int (*pci_read)(void *, uint8_t bus, uint8_t device, uint8_t function,
                    unsigned offset, uint32_t *value);
    /* Optional chipset writes, only to a discovered catalogue function.
     * Platform validates ownership, offset, width (8/32) and writable bits;
     * failures latch a fault. This does not grant GPU BAR/decode writes. */
    int (*pci_write)(void *, uint8_t bus, uint8_t device, uint8_t function,
                     unsigned offset, unsigned width, uint32_t value);
    /* Native multi-aperture profile. Each PCI map is tracked separately;
     * accesses carry its validated physical address, including register
     * windows in a framebuffer BAR. Both callbacks are required together.
     * Negative errno latches a fault and suppresses further writes. */
    int (*physical_read)(void *, uint64_t address, unsigned width, uint32_t *value);
    int (*physical_write)(void *, uint64_t address, unsigned width, uint32_t value);
    /* Optional native AGP transport (fx-ddxintel). All seven callbacks are
     * required together. They borrow the display owner's kernel AGP context;
     * no callback creates a second GTT owner. info is a read-only query.
     * acquire/release are idempotent at the X service layer. alloc returns
     * a nonnegative key or negative errno; physical is meaningful for the
     * upstream memory type (i810: 0 normal, 1 dcache, 2 physical cursor).
     * Failed bind/unbind/free retain the provider's allocation. The shared
     * ledger retries cleanup and never frees a still-bound allocation. */
    int (*agp_info)(void *, struct xddx_agp_info *);
    int (*agp_acquire)(void *);
    int (*agp_release)(void *);
    int (*agp_alloc)(void *, uint32_t bytes, unsigned type, uint32_t *physical);
    int (*agp_free)(void *, int key);
    int (*agp_bind)(void *, int key, uint32_t offset);
    int (*agp_unbind)(void *, int key);
    /* Optional host bridge configuration (domain 0, bus 0, device 0,
     * function 0). Same aligned dword/error contract as config_read. Intel
     * i810 reads SMRAM_MISCC here to choose its aperture layout. */
    int (*host_config_read)(void *, unsigned offset, uint32_t *value);
    /* Optional base EDID notification to the platform's monitor catalogue.
     * Called synchronously after checksum/header/version validation; provider
     * must copy the 128 bytes and return 0 to install them. A refusal discards
     * the optional metadata. mode_allowed/timing_allowed then apply that
     * catalogue to native mode selection. Never retains the pointer. */
    int (*monitor_edid)(void *, const uint8_t base[128]);
    /* Optional bounded stop/idle proof after a DDX engine timeout or before
     * handback/close from a serialized 3D borrow. Called before ring refresh,
     * VT restore/unbind/free. Zero proves all GPU/3D accesses to the
     * borrowed mappings/AGP objects stopped; failure retains every resource.
     * The existing kernel display/DRM owner supplies this, never a new GTT
     * publisher. Must keep leases valid for the driver's saved-state restore. */
    int (*gpu_quiesce)(void *);
    /* Optional KMS DDX transport, serialized by the existing display owner.
     * Files and BO mappings are provider-owned opaque leases. Every failure
     * is negative errno; unmap/close failures retain the lease for retry. */
    const struct xddx_drm_ops *drm;
    void *drm_ctx;
    /* Optional (f7-family-radeon-r300 21.22): misprite's SetCursor for the
     * platform's software cursor (ramdac/xf86Cursor.c:296-374, 405-435,
     * xorg-server 1.7.7): true when the platform must draw the current
     * cursor (xddx_cursor_set), false when the hardware took it over (a
     * forced hardware cursor). Called on the display worker inside the
     * server entry that changed it; must not reenter the server. */
    void (*sprite)(void *, bool software);
    /* Optional paired VRAM allocation leases. Device BOs borrow the same
     * display generation; offsets are bytes from the framebuffer BAR.
     * Claim runs before publication, release before freeing backing. A
     * refusal must retain the live allocation and latch the server fault. */
    int (*vram_claim)(void *, uint32_t offset, uint32_t bytes);
    int (*vram_release)(void *, uint32_t offset, uint32_t bytes);
    /* Optional paired DMA backing for DDX transfers. The display owner
     * allocates/pins the complete run; ordinary alloc is not a substitute.
     * Release checks exact identity/extent and completion, returning a
     * negative errno while hardware or a stale generation retains it. */
    void *(*dma_alloc)(void *, size_t bytes);
    int (*dma_free)(void *, void *address, size_t bytes);
    /* Kernel-only DRI1 screen authority. Absent providers keep DRI1 refused.
     * Called before initialization, hardware locking and resource retirement.
     * The owner checks its captured generation and presenter serialization. */
    int (*dri1_authorize)(void *ctx);
    /* Bind a port's private record to this DRM transport's existing owner. */
    int (*dri1_attach)(void *drm_ctx, void *driver_private, size_t bytes);
    /* Check external client references before any display teardown. Busy
     * retains a usable screen for retry, rather than a transport fault. */
    int (*dri1_retire)(void *drm_ctx);
    int (*dri1_vt)(void *drm_ctx, unsigned event);
    /* Optional platform storage snapshot after admission/decoder/engine
     * exclusion, before original LeaveVT can modify firmware VRAM. */
    int (*vt_snapshot)(void *ctx);
};
#endif
