/* Shared X server service layer of the DDX ports (lead decision 2026-11-16
 * 15:12): the platform services every ported X.Org driver's server glue
 * runs on. A kernel broker implements them (vm/biosvm.c for INT 10h/VBE and
 * the VGA ports); host models implement them in tests. Private kernel
 * boundary, not a userspace or SDK ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_H
#define CIUKI_XDDX_H
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One real-mode software interrupt, as xf86ExecX86int10 issues it. */
struct xddx_regs {
    uint32_t ax, bx, cx, dx, si, di;
    uint16_t es;
    uint8_t num;
    int entityIndex, scrnIndex, Flags, bp, flags;
};
/* Platform services. Every hardware access of the driver goes through them;
 * a driver port owns no device, lease or mapping. int10/port_* return a negative
 * errno for a transport failure (never for a VBE status): the port then
 * issues no further access in that operation and returns the error. */
struct xddx_mode;
struct xddx_vga;
struct xddx_services {
    void *ctx;
    int (*int10)(void *, struct xddx_regs *);
    /* xf86Int10AllocPages: zeroed 4 KiB pages below 1 MiB, in one segment. */
    void *(*real_alloc)(void *, unsigned pages, uint32_t *linear);
    void (*real_free)(void *, void *base, unsigned pages);
    /* xf86int10Addr: at least 1024 readable bytes at a real-mode linear
     * address (BIOS strings and the mode list), or NULL. */
    const void *(*real_view)(void *, uint32_t linear);
    int (*port_read)(void *, uint16_t port, uint8_t *value);
    int (*port_write)(void *, uint16_t port, uint8_t value);
    /* Linear frame buffers are owned by the display service: the driver
     * only records their address, so map may return an opaque token. The
     * legacy window (0xA0000, 64 KiB) must be a readable/writable alias. */
    void *(*map)(void *, uint32_t physical, uint32_t bytes, bool framebuffer);
    void (*unmap)(void *, void *mapped, uint32_t bytes);
    void *(*alloc)(void *, size_t bytes);
    void (*free)(void *, void *, size_t bytes); /* bytes as passed to alloc */
    void (*log)(void *, const char *format, va_list);
    /* The monitor section of the X configuration: may this size be shown? */
    bool (*mode_allowed)(void *, unsigned width, unsigned height);
    /* Optional monitor protection for an explicit refresh: the clock the
     * BIOS will really program (4F0Bh answer) with the totals of the request.
     * false refuses the configuration before any mode is set. */
    bool (*timing_allowed)(void *, uint32_t clock_hz, unsigned htotal, unsigned vtotal);
    /* Optional: the VBE/FP PanelID size the driver read (no DDC monitor). */
    void (*panel)(void *, unsigned width, unsigned height);
    /* Checked MMIO/VGA extension; maps borrow existing resource leases. */
    int (*checked_map)(void *, uint64_t physical, uint32_t bytes, bool framebuffer, void **);
    int (*checked_unmap)(void *, void *, uint32_t bytes);
    int (*read)(void *, uint32_t offset, unsigned width, uint32_t *);
    int (*write)(void *, uint32_t offset, unsigned width, uint32_t value);
    int (*delay_us)(void *, unsigned);
    int (*vga_init)(void *, const struct xddx_mode *, struct xddx_vga *);
    int (*vga_save)(void *, struct xddx_vga *, unsigned flags);
    int (*vga_restore)(void *, const struct xddx_vga *, unsigned flags);
    int (*vga_protect)(void *, bool);
    int (*int10_data)(void *, struct xddx_regs *, void *, unsigned bytes);
    int (*fb_write)(void *, uint32_t offset, const void *, uint32_t bytes);
};
#endif
