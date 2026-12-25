/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus: the port's notifications on CiukiOS (docs/design/
 * pccard-cardbus.md 7-8). The Linux structures are read here and handed to
 * the registry as plain records:
 *   a CardBus function added (cardbus.c cb_alloc -> pci_bus_add_devices):
 *     registry_pci_add with its assigned BARs, sizes and the bridge's line;
 *     the registry tells its subscribers (the network layer, the NDIS host);
 *   removed (cb_free -> pci_stop_and_remove_bus_device): registry_pci_remove
 *     after the subscribers stopped their driver;
 *   a 16-bit function added or removed: Device Manager's view moves on;
 *   the CardBus bridges the port drives: their space is the port's.
 * Also the kernel entry points: the start in init (pccard_kernel_start),
 * Device Manager's query and call 107 (pccard_syscall). */
#include <ciuki/abi.h>
#include "pcmcia_linux.h"
#include <pcmcia/ss.h>
#include <pcmcia/cistpl.h>
#include <pcmcia/ds.h>
#include "pccard.h"
#include "kernel_platform.h"

static void record(struct pci_dev *d, struct pck_pci_record *f)
{
    memset(f, 0, sizeof(*f));
    f->bus = d->bus->number; f->dev = PCI_SLOT(d->devfn); f->fn = PCI_FUNC(d->devfn);
    f->vendor = d->vendor; f->device = d->device;
    f->sub_vendor = d->subsystem_vendor; f->sub_device = d->subsystem_device;
    f->class_code = (d->class >> 16) & 255; f->subclass = (d->class >> 8) & 255; f->prog_if = d->class & 255;
    f->revision = d->revision; f->header_type = d->hdr_type | (d->multifunction ? 0x80 : 0);
    f->irq_pin = d->pin; f->irq_line = d->pin ? d->irq : 0;
    u16 cmd; pci_read_config_word(d, PCI_COMMAND, &cmd); f->command = cmd;
    for (int b = 0; b < 6; b++) {
        u32 v; pci_read_config_dword(d, PCI_BASE_ADDRESS_0 + 4 * b, &v);
        f->bar[b] = d->hdr_type == PCI_HEADER_TYPE_NORMAL ? v : 0;
    }
    for (unsigned b = 0; b < 7; b++) {
        struct resource *r = &d->resource[b];
        f->size[b] = r->flags && !(r->flags & IORESOURCE_UNSET) ? resource_size(r) : 0;
        f->flags[b] = f->size[b] ? (u32)r->flags : 0;
    }
}
void pcp_pci_added(struct pci_dev *d)
{
    struct pck_pci_record f;
    record(d, &f);
    d->pcl_inventory = pck_pci_add(&f);
    if (d->pcl_inventory < 0) dev_warn(&d->dev, "not added to the device inventory: %d\n", d->pcl_inventory);
}
void pcp_pci_removing(struct pci_dev *d)
{
    if (d->pcl_inventory < 0) return;
    pck_pci_remove(d->bus->number, PCI_SLOT(d->devfn), PCI_FUNC(d->devfn));
    d->pcl_inventory = -1;
}
void pcp_pci_bus_retired(unsigned secondary, unsigned subordinate)
{
    pck_pci_remove_bus(secondary, subordinate);
}
void pcp_cardbus_bridge(unsigned bus, unsigned devfn, unsigned secondary, unsigned subordinate)
{
    pck_managed_bridge(bus, devfn, secondary, subordinate);
}
/* The CiukiOS owner of the function: the registry claim on one of its BARs
 * (a NIC driver's "net-<n>", the NDIS host's adapter name). */
const char *pcp_pci_driver_name(struct pci_dev *d)
{
    for (int b = 0; b < PCI_STD_NUM_BARS; b++) {
        struct resource *r = &d->resource[b];
        if (!r->parent || !(r->flags & (IORESOURCE_IO | IORESOURCE_MEM))) continue;
        const char *owner = pck_claim_owner(r->flags & IORESOURCE_IO, r->start);
        if (owner) return owner;
    }
    return 0;
}
void pcp_card_added(struct pcmcia_device *p) { (void)p; pck_inventory_changed(); }
void pcp_card_removed(struct pcmcia_device *p) { (void)p; pck_inventory_changed(); }
void pcp_inventory_changed(void) { pck_inventory_changed(); }

/* ------------------------------------------------------- kernel entry */
static bool started;
static int start_result;
/* init, task context, before the network layer starts: Linux's PC Card
 * start; the cards then come asynchronously (pccardd). */
int pccard_kernel_start(void)
{
    if (started) return start_result;
    started = true;
    start_result = pccard_start();
    if (start_result < 0) pcl_printk(KERN_ERR "pccard: start failed: %d\n", start_result);
    return start_result;
}
bool pccard_kernel_running(void) { return started && start_result > 0; }
/* Device Manager and call 107: the status, in task context. */
int pccard_kernel_query(struct ciuki_pccard_info *out)
{
    if (!pccard_kernel_running()) {
        memset(out, 0, sizeof(*out));
        out->version = CIUKI_PCCARD_VERSION; out->size = sizeof(*out);
        return 0;
    }
    return pccard_query(out);
}
int pccard_kernel_stop(unsigned socket)
{
    if (!pccard_kernel_running()) return -ENODEV;
    return pccard_stop(socket);
}

/* --------------------------------------------- standby (power_quiesce.c) */
/* Round 2: the PC Card stage of core/power_quiesce.c (after USB, before
 * the disks on the way down; the early part before USB and the completion
 * after the network on the way back). */
bool pccard_power_resume_ready(void) { return true; }
int pccard_power_suspend(void)
{
    if (!pccard_kernel_running()) return 0;
    int e = pccard_suspend();
    pcl_printk(KERN_INFO "pccard: standby suspend result=%d\n", e);
    return e;
}
int pccard_power_resume_early(void)
{
    if (!pccard_kernel_running()) return 0;
    int e = pccard_resume_early();
    pcl_printk(KERN_INFO "pccard: standby resume result=%d\n", e);
    return e;
}
void pccard_power_resume_complete(void)
{
    if (pccard_kernel_running()) pccard_resume_complete();
}
