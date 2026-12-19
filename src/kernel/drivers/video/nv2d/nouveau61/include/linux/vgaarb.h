/* SPDX-License-Identifier: MIT
 * fx-nvops final round: <linux/vgaarb.h> of the nouveau module, for the
 * original nouveau_vga.c (Kbuild nouveau-y). The module is built with
 * CONFIG_VGA_ARB off: CiukiOS has no VGA arbiter, the display owner (nv2d)
 * is the only legacy-VGA decoder and keeps that decode (DOS/firmware
 * hand-off). On a single VGA device Linux's arbiter never asks a client to
 * drop legacy decode either (drivers/pci/vgaarb.c v6.1.100:1478-1500
 * vga_arbiter_notify_clients runs only once user space used the arbiter,
 * and then passes decode=false only while vga_count > 1).
 *
 * The declarations are Linux v6.1.100 include/linux/vgaarb.h (sha256
 * cc543cc887b147746c09545a23ff9f66d3f1567054592a395cc09a5533a7d47e,
 * https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/plain/include/linux/vgaarb.h?h=v6.1.100)
 * lines 37-45, its !CONFIG_VGA_ARB branch (lines 56-85) and lines 96-121,
 * reproduced here as the service header reproduces i2c-algo-bit.h: the original
 * header's <video/vga.h> (VGA register names and the asm/vga.h accessors)
 * is not used by any nouveau unit. */
#ifndef CIUKI_NV61_LINUX_VGAARB_H
#define CIUKI_NV61_LINUX_VGAARB_H
#include <ciuki_nv61_linux.h>

struct pci_dev;

/* Legacy VGA regions */
#define VGA_RSRC_NONE	       0x00
#define VGA_RSRC_LEGACY_IO     0x01
#define VGA_RSRC_LEGACY_MEM    0x02
#define VGA_RSRC_LEGACY_MASK   (VGA_RSRC_LEGACY_IO | VGA_RSRC_LEGACY_MEM)
/* Non-legacy access */
#define VGA_RSRC_NORMAL_IO     0x04
#define VGA_RSRC_NORMAL_MEM    0x08

static inline void vga_set_legacy_decoding(struct pci_dev *pdev,
		unsigned int decodes)
{
};
static inline int vga_get(struct pci_dev *pdev, unsigned int rsrc,
		int interruptible)
{
	return 0;
}
static inline void vga_put(struct pci_dev *pdev, unsigned int rsrc)
{
}
static inline struct pci_dev *vga_default_device(void)
{
	return NULL;
}
static inline void vga_set_default_device(struct pci_dev *pdev)
{
}
static inline int vga_remove_vgacon(struct pci_dev *pdev)
{
	return 0;
}
static inline int vga_client_register(struct pci_dev *pdev,
		unsigned int (*set_decode)(struct pci_dev *pdev, bool state))
{
	return 0;
}

static inline int vga_get_interruptible(struct pci_dev *pdev,
					unsigned int rsrc)
{
       return vga_get(pdev, rsrc, 1);
}

static inline int vga_get_uninterruptible(struct pci_dev *pdev,
					  unsigned int rsrc)
{
       return vga_get(pdev, rsrc, 0);
}

static inline void vga_client_unregister(struct pci_dev *pdev)
{
	vga_client_register(pdev, NULL);
}
#endif
