/* SPDX-License-Identifier: GPL-2.0-only
 * fx-intelops round 2: include/linux/pci.h for drivers/acpi/video_detect.c:
 * the layer's (struct pci_dev), with drivers/pci/search.c pci_get_device
 * over the kernel's PCI list and pci_dev_put (the layer's devices are
 * kept for the boot: no reference to drop), and the one vendor id it
 * names (include/linux/pci_ids.h PCI_VENDOR_ID_TRIDENT). */
#ifndef CIUKI_LINUXDRM_GLUE_LINUX_PCI_H
#define CIUKI_LINUXDRM_GLUE_LINUX_PCI_H
#include_next <linux/pci.h>
#include <ciuki_linuxdrm_acpi.h>
#define pci_get_device(vendor, device, from) ldrm_acpi_pci_get_device((vendor), (device), (from))
#define pci_dev_put(dev) ((void)(dev))
#define PCI_VENDOR_ID_TRIDENT 0x1023
#endif
