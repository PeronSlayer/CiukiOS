/* SPDX-License-Identifier: MIT
 * fx-intelops round 4 item 3: xddx_drm_ops over the i810 DRM module
 * (docs/design/i810-drm-complete.md section 8). Glue only. */
#include "drm_provider.h"
#include "drm_owner.h"
#ifdef I810_DRM_OWNER_HOST
#include <errno.h>
#include <string.h>
#else
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#endif

/* drm_ioctl.c (Linux v6.1.100) 783-800: DRM_COMMAND_BASE 0x40 to
 * DRM_COMMAND_END 0xa0 is the driver's range; the rest is the core's. */
#define DRM_COMMAND_BASE 0x40u
#define DRM_COMMAND_END 0xa0u
/* A close during an i8103d low-ring borrow is retried (ci810_close -EBUSY):
 * the borrow is one bounded engine transaction (VIDEO_WAIT_US). */
#define CLOSE_RETRIES 2000u

static unsigned hex(char c) { return c >= '0' && c <= '9' ? (unsigned)(c - '0') : c >= 'a' && c <= 'f' ? (unsigned)(c - 'a' + 10) :
                                     c >= 'A' && c <= 'F' ? (unsigned)(c - 'A' + 10) : 99u; }
/* One field: digits in base up to the separator; *ok cleared on a bad digit
 * or an empty/overlong field. */
static unsigned field(const char **s, unsigned base, char end, bool *ok)
{
    unsigned v = 0, n = 0;
    for (; **s && **s != end; (*s)++, n++) {
        unsigned d = hex(**s);
        if (d >= base || n > 8) { *ok = false; return 0; }
        v = v * base + d;
    }
    if (!n || **s != end) *ok = false;
    if (**s) (*s)++;
    return v;
}
/* libdrm 2.4.110 xf86drm.c drmMatchBusID 322-365: "pci:DDDD:BB:SS.F"
 * (hexadecimal, drm_pci_set_busid) or the legacy "PCI:B:S:F" (decimal). */
static bool busid_match(struct i810_drm_owner *o, const char *busid)
{
    unsigned want_bus, want_slot, want_fn;
    if (i810_drm_owner_pci(o, &want_bus, &want_slot, &want_fn)) return false;
    bool ok = true;
    unsigned domain = 0, bus, slot, fn;
    if (!strncmp(busid, "pci:", 4)) {
        const char *s = busid + 4;
        domain = field(&s, 16, ':', &ok); bus = field(&s, 16, ':', &ok);
        slot = field(&s, 16, '.', &ok); fn = field(&s, 16, '\0', &ok);
    } else if (!strncmp(busid, "PCI:", 4)) {
        const char *s = busid + 4;
        bus = field(&s, 10, ':', &ok); slot = field(&s, 10, ':', &ok); fn = field(&s, 10, '\0', &ok);
    } else {
        return false;
    }
    return ok && !domain && bus == want_bus && slot == want_slot && fn == want_fn;
}

static int p_open(void *ctx, const char *driver, const char *busid, void **file)
{
    struct i810_drm_owner *o = ctx;
    *file = NULL;
    int e = i810_drm_owner_access(o);
    if (e) return e;
    /* drmOpenByName matches the driver's VERSION name (i810_drv.h DRIVER_NAME). */
    if ((driver && strncmp(driver, "i810", 5)) || (busid && !busid_match(o, busid))) return -ENODEV;
    struct ci810_device *d = i810_drm_owner_device(o);
    /* drm_file.c drm_master_open: the first opener with no master becomes
     * the master (the X server's DRIOpenDRMMaster), others are clients. */
    struct ci810_file *f = ci810_open_master(d);
    if (!f) f = ci810_open(d);
    if (!f) return -ENOMEM;
    *file = f;
    return 0;
}
static int p_close(void *ctx, void *file)
{
    struct i810_drm_owner *o = ctx;
    if (!file) return -EBADF;
    int access = i810_drm_owner_access(o);
    if (access) return access;
    bool master = ci810_file_master(file);
    int e = -EBUSY;
    for (unsigned n = 0; n < CLOSE_RETRIES && e == -EBUSY; n++) {
        e = ci810_close(file);
        if (e == -EBUSY) i810_drm_owner_sleep(o, 1000);
    }
    if (!e && master) i810_drm_owner_withdraw(o);
    return e;
}
static int p_ioctl(void *ctx, void *file, uint32_t request, void *argument, uint32_t bytes)
{
    struct i810_drm_owner *o = ctx;
    int e = i810_drm_owner_access(o);
    if (e) return e;
    if (!file) return -EBADF;
    /* _IOC: nr 0-7, type 8-15 ('d', DRM_IOCTL_BASE), size 16-29. */
    if (((request >> 8) & 0xffu) != 'd' || ((request >> 16) & 0x3fffu) != bytes || (bytes && !argument)) return -EINVAL;
    unsigned nr = request & 0xffu;
    if (nr >= DRM_COMMAND_BASE && nr < DRM_COMMAND_END) {
        unsigned driver_nr = nr - DRM_COMMAND_BASE;
        /* The record must be the module's (DRM_IOCTL_I810_* _IOC_SIZE). */
        if (bytes != ci810_record_bytes(driver_nr)) return -EINVAL;
        e = ci810_ioctl(file, driver_nr, argument);
        if (!e && !ci810_dma_ready(i810_drm_owner_device(o))) i810_drm_owner_withdraw(o);
        return e;
    }
    return ci810_core_ioctl(file, nr, argument, bytes);
}
/* drm_mmap of a map token: only the SAREA (D5). The lease is the address. */
static int p_map(void *ctx, void *file, uint64_t offset, size_t bytes, void **address, void **lease)
{
    struct i810_drm_owner *o = ctx;
    *address = *lease = NULL;
    int e = i810_drm_owner_access(o);
    if (e) return e;
    if (!file || bytes > UINT32_MAX) return -EINVAL;
    void *a = ci810_map_address(file, offset, (uint32_t)bytes);
    if (!a) return -EINVAL;
    *address = *lease = a;
    return 0;
}
static int p_unmap(void *ctx, void *lease) { (void)ctx; return lease ? 0 : -EINVAL; }
/* drm_read without events (no DRIVER_MODESET): O_NONBLOCK's -EAGAIN. */
static long p_read(void *ctx, void *file, void *buffer, size_t bytes)
{ (void)ctx; (void)buffer; (void)bytes; return file ? -EAGAIN : -EBADF; }
static int p_ready(void *ctx, void *file) { (void)ctx; (void)file; return 0; }

const struct xddx_drm_ops i810_drm_provider_ops = {
    .open = p_open, .close = p_close, .ioctl = p_ioctl, .map = p_map, .unmap = p_unmap, .read = p_read, .ready = p_ready,
    /* DRIVER_LEGACY: the DDX drives the LP ring itself (XAA under the DRM
     * lock); the server keeps the legacy recovery profile (xddx_drm.h). */
    .legacy = true,
};
