/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus: between kernel_platform.c (CiukiOS services, no Linux types)
 * and kernel_hooks.c (the Linux side of the port's notifications). */
#ifndef CIUKI_PCMCIA_KERNEL_PLATFORM_H
#define CIUKI_PCMCIA_KERNEL_PLATFORM_H
#ifndef ENOENT
#define ENOENT 2
#endif
/* A CardBus bridge the port drives, and the bus range behind it: their
 * BARs and windows are the port's, not the system's (pcp_space_busy). */
void pck_managed_bridge(unsigned bus, unsigned devfn, unsigned secondary, unsigned subordinate);
/* A CardBus function as the registry's inventory records it. */
struct pck_pci_record {
    unsigned bus, dev, fn, vendor, device, sub_vendor, sub_device;
    unsigned class_code, subclass, prog_if, revision, header_type, irq_line, irq_pin, command;
    uint32_t bar[6], size[7], flags[7];
};
int pck_pci_add(const struct pck_pci_record *r);
void pck_pci_remove(unsigned bus, unsigned dev, unsigned fn);
void pck_pci_remove_bus(unsigned first, unsigned last);
void pck_inventory_changed(void);
/* The owner of the live registry claim holding `address` (I/O or memory). */
const char *pck_claim_owner(bool io, uint32_t address);
/* kernel_hooks.c: the kernel's entry points into the port. */
struct ciuki_pccard_info;
int pccard_kernel_start(void);
bool pccard_kernel_running(void);
int pccard_kernel_query(struct ciuki_pccard_info *out);
int pccard_kernel_stop(unsigned socket);
#endif
