/* SPDX-License-Identifier: GPL-2.0-only
 * fx-chromeh6 part 2: the port record shared by glue.c and device.c (the
 * module side; chrome9_port.h is the seam the owner sees). */
#ifndef CIUKI_CHROME9_PORT_INTERNAL_H
#define CIUKI_CHROME9_PORT_INTERNAL_H
#include "chrome9_drv.h"
#include "chrome9_port.h"

/* BAR0 and BAR1 are 16 MiB register apertures (docs/research/
 * chrome9-hd-hardware.md, "Identity and address spaces"). pcim_iomap of
 * either hands out a cookie in the kernel's user half (below
 * KERNEL_VBASE 0xC0000000, src/kernel/include/ciuki/cpu.h) that no plain
 * access of the module can name: readl/writel give it to the owner's
 * accessor (glue.c), as the i915 port's cookies (intel2d/i915/port.h). */
#define CIUKI_CHROME9_REG_BYTES 0x01000000ul
#define CIUKI_CHROME9_COOKIE 0x48000000ul       /* BAR b at COOKIE + b * REG_BYTES, b = 0, 1 */
#define CIUKI_CHROME9_BRIDGES 3u                /* 00:00.0, 00:00.2, 00:00.3 */

struct chrome9_port {
    struct chrome9_port_io io;
    struct chrome9_port_config cfg;
    struct linuxdrm_device *dev;                /* the layer's bound device */
    struct pci_bus bus0;
    struct pci_dev gpu, bridge[CIUKI_CHROME9_BRIDGES];
    struct pci_driver *pci_driver;              /* registered by chrome9_drv.c's module_init */
    void __iomem *iomap[DEVICE_COUNT_RESOURCE]; /* pcim_iomap_table of the GPU function */
    struct drm_device *drm;                     /* pci_get_drvdata after the probe */
    bool in_use, registered, probed, lost, retained;
    unsigned vga_nesting;                       /* vga_get users (vgaarb.c io_lock_cnt) */
    struct chrome9_port_stats stats;
};

extern struct chrome9_port *ciuki_chrome9_current;
/* chrome9_engine.c (patch 0005-engine-cpu-access-object): the body of
 * chrome9_gem_cpu_access_ioctl after its handle lookup, flags admitted. */
int chrome9_gem_cpu_access_object(struct drm_device *drm, struct drm_gem_object *obj,
                                  struct drm_chrome9_gem_cpu_access *args);
/* The owner revoked the lease (io.valid false): count it once and have the
 * owner quarantine the device (linuxdrm_quarantine_by_owner). */
bool ciuki_chrome9_lease_ok(struct chrome9_port *);
void ciuki_chrome9_log(const char *fmt, ...) __printf(1, 2);

#endif
