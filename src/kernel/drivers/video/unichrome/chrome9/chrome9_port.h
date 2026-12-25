/* SPDX-License-Identifier: GPL-2.0-only
 * fx-chromeh6 part 2: seam of the VIA Chrome9 HD DRM module (rxrbln/
 * via-chrome9 f27a5925, VX900 PCI 1106:7122) on the shared Linux DRM layer.
 *
 * The twelve upstream units the module's Makefile selects (build.py) are
 * compiled from the pristine import (four listed Linux 7.2 -> 6.1.100
 * patches, patches/) against the layer's Linux service header with the
 * family overlay include/ciuki_chrome9_overlay.h forced first, and linked
 * by scripts/linuxdrm_combine.py combine_module against the layer's
 * library; only chrome9_port_* stays global.
 *
 * Ownership. The display owner hands this port the GPU function as Linux's
 * driver core hands it to chrome9_pci_probe (the kernel owner
 * is unichrome/chrome9_owner.c since part 3; the host tests drive both):
 * its three BARs (BAR0/BAR1 the 16 MiB register apertures, BAR2 the frame
 * buffer aperture, docs/research/chrome9-hd-hardware.md "Identity and
 * address spaces"), its legacy VGA ports (vgaarb's legacy resources), its
 * configuration space and the north-bridge functions 00:00.0, 00:00.2 and
 * 00:00.3 the module reads (memory size and CBU routing), its interrupt
 * line, and bus mastering. Every register access goes through the owner:
 * BAR0/BAR1 are accessor windows (io.mmio_read/mmio_write: the owner's
 * gate sees each access and a lost lease answers all-ones), the VGA ports
 * are io.port_read/port_write, configuration space io.pci_read/pci_write
 * (writes only to the registers the module programs, see glue.c). BAR2 is
 * the owner's CPU mapping (cfg.fb_map) or, without one, the platform's
 * freeable ioremap of each range the module maps. Pages come
 * from the layer's page service within cfg.ram_pages.
 *
 * Lifecycle. chrome9_port_param sets a module parameter as the command line
 * `chrome9.<name>=<value>` would (before create; a 0600 parameter at any
 * time, as its sysfs file). chrome9_port_create binds the module
 * (linuxdrm_bind): its probe glue runs module_init (pci_register_driver of
 * chrome9_pci_driver) and calls chrome9_pci_probe with the owner's function
 * and the matching chrome9_pci_table entry. chrome9_port_destroy unbinds:
 * chrome9_pci_remove (engine quiesce, GART restore), the function's devres,
 * then module_exit, unless the module still holds itself (upstream's
 * reboot-scoped hold of a wedged or quarantined engine,
 * chrome9_take_quarantine_hold): the function is then unbound but the
 * module stays loaded with what upstream kept for the engine (its ring and
 * pages), and destroy answers -EIO (retained), as rmmod refuses a module in
 * use.
 *
 * Lost device (gpu-platform-complete.md section 6): an upstream BUG(), an
 * untimed wait past the layer's bound, or a lease the owner revoked
 * (io.valid false) quarantines the device: every later entry answers -EIO
 * and everything allocated stays retained; no register access follows. */
#ifndef CIUKI_CHROME9_PORT_H
#define CIUKI_CHROME9_PORT_H
#ifndef CIUKI_LINUXDRM_LINUX_H   /* the module side has the Linux types */
#include <stdint.h>
#include <stdbool.h>
#endif
#include <stddef.h>

#include "../../linuxdrm/linuxdrm.h"

#define CHROME9_PORT_VENDOR 0x1106u          /* chrome9_drv.h CHROME9_PCI_VENDOR_ID */
#define CHROME9_PORT_DEVICE_VX900 0x7122u    /* chrome9_drv.h CHROME9_PCI_DEVICE_VX900 */

struct chrome9_port_io {
    void *ctx;
    /* One register of BAR0 or BAR1 (bar 0 or 1) at `offset`, 1, 2 or 4 bytes. */
    uint32_t (*mmio_read)(void *ctx, unsigned bar, uint32_t offset, unsigned bytes);
    void (*mmio_write)(void *ctx, unsigned bar, uint32_t offset, uint32_t value, unsigned bytes);
    /* Configuration space of bus 0: devfn PCI_DEVFN(slot, function). The
     * port asks only for the GPU function and 00:00.0/00:00.2/00:00.3. */
    int (*pci_read)(void *ctx, unsigned devfn, unsigned where, uint32_t *value, unsigned bytes);
    int (*pci_write)(void *ctx, unsigned devfn, unsigned where, uint32_t value, unsigned bytes);
    /* A legacy VGA port 0x3b0-0x3df, 1 or 2 bytes (outw of video/vga.h's
     * VGA_OUTW_WRITE index/data pairs). */
    uint32_t (*port_read)(void *ctx, uint16_t port, unsigned bytes);
    void (*port_write)(void *ctx, uint16_t port, uint32_t value, unsigned bytes);
    /* x86 CLFLUSH of [address, address + bytes) of the kernel's write-back
     * mapping (clflush_cache_range: the module's non-snooped GART pages). */
    void (*clflush)(void *ctx, const void *address, unsigned long bytes);
    /* The lease is current (generation, ownership). */
    bool (*valid)(void *ctx);
};

struct chrome9_port_config {
    uint16_t pci_device, subsystem_vendor, subsystem_device;
    uint8_t revision, slot, function;
    /* Bus addresses and sizes of BAR0, BAR1 (registers) and BAR2 (frame
     * buffer aperture); fb_map the owner's CPU mapping of the whole BAR2, or
     * NULL (fx-chromeh6 part 3): the layer maps each BAR2 range the module
     * ioremaps through the platform's freeable ioremap (the kernel's
     * vmm_ioremap), as Linux ioremap does. */
    uint32_t bar_bus[3], bar_bytes[3];
    void *fb_map;
    uint32_t irq;                       /* INTx line, 0: polled */
    /* VRAM a client may map write-combined (linuxdrm_owner.vram_first/
     * vram_bytes of BAR2: the module's local objects). */
    uint32_t vram_first, vram_bytes;
    uint32_t ram_pages;                 /* most pages the module holds at once (the layer budget) */
};

struct chrome9_port_stats {
    uint32_t mmio_reads, mmio_writes, mmio_refused, port_reads, port_writes, port_refused;
    uint32_t pci_reads, pci_writes, pci_refused, clflushes, lease_lost;
    uint32_t module_refs;               /* __module_get/try_module_get minus module_put */
    uint32_t device_holds;              /* the engine's get_device on the function (beyond the
                                         * function's own and drm_dev_init's references) */
    /* engine_wedged: the engine holds the function (device_holds), which
     * chrome9_take_quarantine_hold does wherever chrome9_engine.c sets
     * engine->wedged; it is the driver's only get_device. */
    bool probed, engine_ready, engine_wedged, quarantined, retained;
    uint32_t debugfs_files, threads_run;
    uint32_t cpu_reads;                 /* fx-chromeh6 part 4: chrome9_port_cpu_read_object answered 0 */
    uint32_t layer_bugs, layer_hangs;
};

struct chrome9_port;

/* Module parameter `name` (module_param_named of the upstream units) from
 * its command-line text (param_set_bool/uint/ulong/int of
 * kernel/params.c). -ENOENT: no such parameter; -EINVAL: not a value of
 * its type; -EPERM: a 0400 parameter after create (its file is read-only). */
int chrome9_port_param(const char *name, const char *value);
/* Its current value as kernel/params.c param_get_* prints it (bool Y/N);
 * the length printed (snprintf), -ENOENT. */
int chrome9_port_param_get(const char *name, char *buffer, size_t bytes);

/* -ENODEV: not 1106:7122, the layer not initialised or no lease;
 * -EBUSY: another module bound; the probe's own error otherwise (-EIO: the
 * probe was unwound by a BUG or hung wait; the device stays quarantined). */
int chrome9_port_create(const struct chrome9_port_io *, const struct chrome9_port_config *, struct chrome9_port **);
/* fx-chromeh6 part 6 (review r1 finding 6): the error chrome9_cursor_init
 * returned in the probe of the last chrome9_port_create (kernel patch 0007:
 * chrome9_kms_init reports it through chrome9_port_cursor_refused before its
 * "cannot initialize opt-in IGA1 cursor"); 0 when that probe did not refuse
 * the cursor (another error, no probe, or a bound module). The owner binds
 * again with cursor_sf=0 for this refusal only. */
int chrome9_port_cursor_refusal(void);
void chrome9_port_cursor_refused(int error);
/* 0: unbound and unloaded. -EBUSY: a client is open. -EIO: the module is
 * retained (quarantined device, or upstream's reboot-scoped hold). */
int chrome9_port_destroy(struct chrome9_port *);
struct linuxdrm_device *chrome9_port_device(const struct chrome9_port *);
/* The sysfs files of chrome9_device_groups (dev_groups of the pci_driver):
 * engine_quiesce (write "1": engine_quiesce_store) and the admin-only
 * binary engine_timeout_segment (engine_timeout_segment_read). */
int chrome9_port_quiesce(struct chrome9_port *);
long chrome9_port_timeout_segment(struct chrome9_port *, void *buffer, uint64_t offset, size_t bytes);
void chrome9_port_get_stats(const struct chrome9_port *, struct chrome9_port_stats *);
/* fx-chromeh6 part 4: the CPU read of an object the caller holds (the
 * adapter's frame of a window present, adapter.h present_window_bo): the
 * module's DRM_IOCTL_CHROME9_GEM_CPU_ACCESS with PREPARE_READ over
 * [offset, offset + size) (size 0: to the object's end) on the object
 * itself, as one layer operation (chrome9_engine.c
 * chrome9_gem_cpu_access_object, patch 0005): the wait until the device no
 * longer uses it (5 s, -ETIMEDOUT), then, for a GART object the device
 * wrote, the invalidate of the range's CPU cache lines (CLFLUSH or WBINVD
 * through the owner). -EINVAL: no object, another device's or an imported
 * one, a range outside it; -EIO: a lost or retained device. */
struct drm_gem_object;
int chrome9_port_cpu_read_object(struct chrome9_port *, struct drm_gem_object *, uint64_t offset, uint64_t size);

#endif
