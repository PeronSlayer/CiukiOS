/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus: the part of the Linux v6.12 PCI core that CardBus needs, on
 * configuration mechanism #1 through platform.h. Each function names the
 * upstream function it follows (drivers/pci/probe.c, setup-res.c, bus.c,
 * remove.c, pci.c; arch/x86/pci/i386.c); pci_setup_cardbus and
 * pci_bus_size_cardbus are the unchanged setup-bus.c text that build.py
 * cuts out (setup_bus_cardbus.inc). Only CardBus bridges, the PCI-PCI
 * bridges above them and the functions of a CardBus card get pci_dev
 * objects: every other function stays the registry's (core/registry.c),
 * whose BARs and windows the platform's space check reports as busy.
 * docs/design/pccard-cardbus.md 5. */
#include "pcmcia_linux.h"
void pccard_pci_event(struct pci_dev *dev, bool added);

#define MAX_BUSES 12
static struct pci_bus *buses[MAX_BUSES];
static unsigned nbuses;
static DEFINE_MUTEX(rescan_mutex);
static struct pci_driver *drivers[2];

/* ------------------------------------------------------------ config access */
static u32 cfg_read(const struct pci_bus *bus, unsigned devfn, int where, unsigned bytes)
{
    return pcp_config_read(bus->number, devfn, (unsigned)where, bytes);
}
int pcl_pci_read_config_byte(const struct pci_dev *d, int where, u8 *v)
{ *v = (u8)cfg_read(d->bus, d->devfn, where, 1); return 0; }
int pcl_pci_read_config_word(const struct pci_dev *d, int where, u16 *v)
{ *v = (u16)cfg_read(d->bus, d->devfn, where, 2); return 0; }
int pcl_pci_read_config_dword(const struct pci_dev *d, int where, u32 *v)
{ *v = cfg_read(d->bus, d->devfn, where, 4); return 0; }
int pcl_pci_write_config_byte(const struct pci_dev *d, int where, u8 v)
{ pcp_config_write(d->bus->number, d->devfn, (unsigned)where, 1, v); return 0; }
int pcl_pci_write_config_word(const struct pci_dev *d, int where, u16 v)
{ pcp_config_write(d->bus->number, d->devfn, (unsigned)where, 2, v); return 0; }
int pcl_pci_write_config_dword(const struct pci_dev *d, int where, u32 v)
{ pcp_config_write(d->bus->number, d->devfn, (unsigned)where, 4, v); return 0; }
int pcl_pci_bus_read_config_dword(struct pci_bus *bus, unsigned int devfn, int where, u32 *v)
{ *v = cfg_read(bus, devfn, where, 4); return 0; }
#define pci_info(pdev_, fmt, ...) dev_info(&(pdev_)->dev, fmt, ##__VA_ARGS__)
#define pci_warn(pdev_, fmt, ...) dev_warn(&(pdev_)->dev, fmt, ##__VA_ARGS__)
#define pci_err(pdev_, fmt, ...) dev_err(&(pdev_)->dev, fmt, ##__VA_ARGS__)
#define pci_dbg(pdev_, fmt, ...) dev_dbg(&(pdev_)->dev, fmt, ##__VA_ARGS__)

/* ------------------------------------------------------------- objects */
static struct pci_bus *find_bus(unsigned nr)
{
    for (unsigned i = 0; i < nbuses; i++) if (buses[i]->number == nr) return buses[i];
    return 0;
}
/* probe.c pci_alloc_bus + pci_add_new_bus/pci_alloc_child_bus: the child
 * bus of `bridge` on `parent`, its window resources the bridge's own. */
static struct pci_bus *add_bus(struct pci_bus *parent, struct pci_dev *bridge, unsigned nr)
{
    if (nbuses == MAX_BUSES) return 0;
    struct pci_bus *b = pcl_kmalloc(sizeof(*b), GFP_KERNEL);
    if (!b) return 0;
    INIT_LIST_HEAD(&b->children); INIT_LIST_HEAD(&b->devices); INIT_LIST_HEAD(&b->node);
    b->parent = parent; b->self = bridge; b->number = (u8)nr;
    b->primary = parent ? parent->number : 0;
    b->busn_res.start = nr; b->busn_res.end = 0xff; b->busn_res.flags = IORESOURCE_BUS;
    b->busn_res.name = b->name;
    if (bridge) {
        bridge->subordinate = b;
        for (unsigned i = 0; i < PCI_BRIDGE_RESOURCE_NUM; i++)
            b->resource[i] = &bridge->resource[PCI_BRIDGE_RESOURCES + i];
    } else {
        b->resource[0] = &ioport_resource;
        b->resource[1] = &iomem_resource;
    }
    if (parent) list_add_tail(&b->node, &parent->children);
    pcl_device_initialize(&b->dev);
    pcl_dev_set_name(&b->dev, "pci%04x:%02x", 0, nr);
    buses[nbuses++] = b;
    return b;
}
static void pci_dev_release(struct device *d) { pcl_kfree(to_pci_dev(d)); }
static struct pci_dev *alloc_dev(struct pci_bus *bus, unsigned devfn)
{
    struct pci_dev *d = pcl_kmalloc(sizeof(*d), GFP_KERNEL);
    if (!d) return 0;
    INIT_LIST_HEAD(&d->bus_list);
    d->bus = bus; d->devfn = devfn; d->pcl_inventory = -1;
    pcl_device_initialize(&d->dev);
    d->dev.release = pci_dev_release;
    d->dev.parent = bus->self ? &bus->self->dev : 0;
    pcl_dev_set_name(&d->dev, "%04x:%02x:%02x.%d", 0, bus->number, PCI_SLOT(devfn), PCI_FUNC(devfn));
    d->dma_mask = 0xffffffffu;
    d->dev.dma_mask = &d->dma_mask;
    for (unsigned i = 0; i < DEVICE_COUNT_RESOURCE; i++) d->resource[i].name = pcl_dev_name(&d->dev);
    return d;
}

/* --------------------------------------------- BARs (probe.c pci_read_bases) */
static u64 pci_size(u64 base, u64 maxbase, u64 mask)
{
    u64 size = mask & maxbase;          /* probe.c pci_size */
    if (!size) return 0;
    size = size & ~(size - 1);
    if (base == maxbase && ((base | (size - 1)) & mask) != mask) return 0;
    return size;
}
/* probe.c __pci_read_base: decode off around the sizing write (the
 * command word, as pci_read_bases does), the size from the read-back,
 * the resource left with its flags and the BAR's current address. */
static int read_base(struct pci_dev *dev, struct resource *res, unsigned pos, bool rom)
{
    u32 l = 0, sz = 0, mask = rom ? PCI_ROM_ADDRESS_MASK : ~0u;
    pcl_pci_read_config_dword(dev, (int)pos, &l);
    pcl_pci_write_config_dword(dev, (int)pos, l | mask);
    pcl_pci_read_config_dword(dev, (int)pos, &sz);
    pcl_pci_write_config_dword(dev, (int)pos, l);
    if (sz == 0xffffffffu) sz = 0;
    if (l == 0xffffffffu) l = 0;
    res->name = pcl_dev_name(&dev->dev);
    u64 l64, sz64, mask64;
    if (!rom) {
        if (l & PCI_BASE_ADDRESS_SPACE_IO) {
            res->flags = IORESOURCE_IO | (l & ~PCI_BASE_ADDRESS_IO_MASK);
            l64 = l & PCI_BASE_ADDRESS_IO_MASK; sz64 = sz & PCI_BASE_ADDRESS_IO_MASK; mask64 = PCI_BASE_ADDRESS_IO_MASK & IO_SPACE_LIMIT;
        } else {
            res->flags = IORESOURCE_MEM | (l & ~PCI_BASE_ADDRESS_MEM_MASK);
            if (l & PCI_BASE_ADDRESS_MEM_PREFETCH) res->flags |= IORESOURCE_PREFETCH;
            if ((l & PCI_BASE_ADDRESS_MEM_TYPE_MASK) == PCI_BASE_ADDRESS_MEM_TYPE_64) res->flags |= IORESOURCE_MEM_64;
            l64 = l & PCI_BASE_ADDRESS_MEM_MASK; sz64 = sz & PCI_BASE_ADDRESS_MEM_MASK; mask64 = (u32)PCI_BASE_ADDRESS_MEM_MASK;
        }
    } else {
        if (l & PCI_ROM_ADDRESS_ENABLE) res->flags |= IORESOURCE_ROM_ENABLE;
        l64 = l & PCI_ROM_ADDRESS_MASK; sz64 = sz & PCI_ROM_ADDRESS_MASK; mask64 = PCI_ROM_ADDRESS_MASK;
        res->flags |= IORESOURCE_MEM | IORESOURCE_READONLY;
    }
    bool wide = res->flags & IORESOURCE_MEM_64;
    if (wide) {
        u32 h = 0, hs = 0;
        pcl_pci_read_config_dword(dev, (int)pos + 4, &h);
        pcl_pci_write_config_dword(dev, (int)pos + 4, ~0u);
        pcl_pci_read_config_dword(dev, (int)pos + 4, &hs);
        pcl_pci_write_config_dword(dev, (int)pos + 4, h);
        l64 |= (u64)h << 32; sz64 |= (u64)hs << 32; mask64 |= (u64)~0u << 32;
    }
    if (!sz64 && !wide) goto fail;
    sz64 = pci_size(l64, sz64, mask64);
    if (!sz64) goto fail;
    if (sz64 > 0xffffffffull || l64 > 0xffffffffull) {
        /* A 32-bit kernel: a BAR above 4 GiB is left unset (probe.c). */
        res->flags |= IORESOURCE_UNSET | IORESOURCE_DISABLED;
        res->start = 0; res->end = (u32)(sz64 - 1);
        return wide;
    }
    res->flags |= IORESOURCE_SIZEALIGN;
    res->start = (u32)l64; res->end = (u32)(l64 + sz64 - 1);
    if (!l64) res->flags |= IORESOURCE_UNSET;
    return wide;
fail:
    res->flags = 0;
    return wide;
}
static void read_bases(struct pci_dev *dev, unsigned howmany, int rom)
{
    u16 orig_cmd = 0;
    pcl_pci_read_config_word(dev, PCI_COMMAND, &orig_cmd);
    if (orig_cmd & (PCI_COMMAND_IO | PCI_COMMAND_MEMORY))
        pcl_pci_write_config_word(dev, PCI_COMMAND, orig_cmd & ~(PCI_COMMAND_IO | PCI_COMMAND_MEMORY));
    for (unsigned pos = 0; pos < howmany; pos++)
        pos += (unsigned)read_base(dev, &dev->resource[pos], PCI_BASE_ADDRESS_0 + (pos << 2), false);
    if (rom) {
        dev->resource[PCI_ROM_RESOURCE].flags = IORESOURCE_MEM | IORESOURCE_PREFETCH | IORESOURCE_READONLY;
        read_base(dev, &dev->resource[PCI_ROM_RESOURCE], (unsigned)rom, true);
    }
    if (orig_cmd & (PCI_COMMAND_IO | PCI_COMMAND_MEMORY))
        pcl_pci_write_config_word(dev, PCI_COMMAND, orig_cmd);
}
/* probe.c pci_setup_device (the header-type switch) and pci_read_irq; the
 * interrupt line the platform routes (pcibios_enable_irq on x86). */
static int setup_device(struct pci_dev *dev)
{
    u8 hdr; u32 class; u16 cmd;
    pcl_pci_read_config_byte(dev, PCI_HEADER_TYPE, &hdr);
    dev->hdr_type = hdr & 0x7f; dev->multifunction = !!(hdr & 0x80);
    pcl_pci_read_config_dword(dev, PCI_CLASS_REVISION, &class);
    dev->revision = class & 0xff; dev->class = class >> 8;
    pcl_pci_read_config_word(dev, PCI_COMMAND, &cmd);
    switch (dev->hdr_type) {
    case PCI_HEADER_TYPE_NORMAL:
        pcl_pci_read_config_byte(dev, PCI_INTERRUPT_PIN, &dev->pin);
        read_bases(dev, 6, PCI_ROM_ADDRESS);
        pcl_pci_read_config_word(dev, PCI_SUBSYSTEM_VENDOR_ID, &dev->subsystem_vendor);
        pcl_pci_read_config_word(dev, PCI_SUBSYSTEM_ID, &dev->subsystem_device);
        break;
    case PCI_HEADER_TYPE_BRIDGE:
        pcl_pci_read_config_byte(dev, PCI_INTERRUPT_PIN, &dev->pin);
        read_bases(dev, 2, PCI_ROM_ADDRESS1);
        break;
    case PCI_HEADER_TYPE_CARDBUS:
        if ((dev->class >> 8) != PCI_CLASS_BRIDGE_CARDBUS) return -EIO;
        pcl_pci_read_config_byte(dev, PCI_INTERRUPT_PIN, &dev->pin);
        read_bases(dev, 1, 0);
        pcl_pci_read_config_word(dev, PCI_CB_SUBSYSTEM_VENDOR_ID, &dev->subsystem_vendor);
        pcl_pci_read_config_word(dev, PCI_CB_SUBSYSTEM_ID, &dev->subsystem_device);
        break;
    default:
        return -EIO;
    }
    dev->irq = dev->pin ? pcp_pci_irq(dev->bus->number, dev->devfn) : 0;
    return 0;
}
static struct pci_dev *scan_device(struct pci_bus *bus, unsigned devfn)
{
    u32 l = cfg_read(bus, devfn, PCI_VENDOR_ID, 4);
    if (l == 0xffffffffu || l == 0 || l == 0x0000ffffu || l == 0xffff0000u) return 0;
    struct pci_dev *dev = alloc_dev(bus, devfn);
    if (!dev) return 0;
    dev->vendor = l & 0xffff; dev->device = (l >> 16) & 0xffff;
    if (setup_device(dev)) { pcl_put_device(&dev->dev); return 0; }
    list_add_tail(&dev->bus_list, &bus->devices);
    return dev;
}

/* ------------------------------------------ the resource tree (setup-res.c) */
/* pci.c pci_find_parent_resource: the bus window that contains res. */
struct resource *pcl_pci_find_parent_resource(const struct pci_dev *dev, struct resource *res)
{
    const struct pci_bus *bus = dev->bus;
    struct resource *r;
    int i;
    pci_bus_for_each_resource(bus, r, i) {
        if (!r) continue;
        if (res->start && r->start <= res->start && res->end <= r->end) {
            if ((res->flags ^ r->flags) & (IORESOURCE_IO | IORESOURCE_MEM)) continue;
            if (r->flags & IORESOURCE_PREFETCH && !(res->flags & IORESOURCE_PREFETCH)) return 0;
            return r;
        }
    }
    return 0;
}
/* setup-res.c pci_claim_resource. */
int pcl_pci_claim_resource(struct pci_dev *dev, int resource)
{
    struct resource *res = &dev->resource[resource];
    if (res->flags & IORESOURCE_UNSET) return -EINVAL;
    if (!(res->flags & (IORESOURCE_IO | IORESOURCE_MEM))) return -EINVAL;
    struct resource *root = pcl_pci_find_parent_resource(dev, res);
    if (!root) {
        pci_info(dev, "BAR %d %pR: can't claim; no compatible bridge window\n", resource, res);
        res->flags |= IORESOURCE_UNSET;
        return -EINVAL;
    }
    if (pcl_request_resource(root, res)) {
        pci_info(dev, "BAR %d %pR: can't claim; address conflict\n", resource, res);
        return -EBUSY;
    }
    return 0;
}
void pcl_pcibios_resource_to_bus(struct pci_bus *bus, struct pci_bus_region *region, struct resource *res)
{ (void)bus; region->start = res->start; region->end = res->end; }
void pcl_pcibios_bus_to_resource(struct pci_bus *bus, struct resource *res, struct pci_bus_region *region)
{ (void)bus; res->start = region->start; res->end = region->end; }
/* arch/x86/pci/i386.c pcibios_align_resource; skip_isa_ioresource_align is
 * false (pci_probe without PCI_CAN_SKIP_ISA_ALIGN). BIOS_END 0x100000. */
static resource_size_t pcibios_align_resource(void *data, const struct resource *res, resource_size_t size,
                                              resource_size_t align)
{
    (void)data; (void)size; (void)align;
    resource_size_t start = res->start;
    if (res->flags & IORESOURCE_IO) {
        if (start & 0x300) start = (start + 0x3ff) & ~0x3ffu;
    } else if (res->flags & IORESOURCE_MEM) {
        if (start < 0x100000) start = 0x100000;
    }
    return start;
}
/* bus.c pci_bus_alloc_from_region (the 32-bit region of a 32-bit kernel). */
int pcl_pci_bus_alloc_resource(struct pci_bus *bus, struct resource *res, resource_size_t size, resource_size_t align,
                               resource_size_t min, unsigned long type_mask, resource_alignf alignf, void *data)
{
    struct resource *r;
    int i;
    type_mask |= IORESOURCE_TYPE_BITS;
    pci_bus_for_each_resource(bus, r, i) {
        resource_size_t min_used = min;
        if (!r) continue;
        if ((res->flags ^ r->flags) & type_mask) continue;
        if ((r->flags & IORESOURCE_PREFETCH) && !(res->flags & IORESOURCE_PREFETCH)) continue;
        if (r->start) min_used = r->start;
        resource_size_t max = r->end;
        if ((u64)size > (u64)max - min_used + 1) continue;
        if (!pcl_allocate_resource(r, res, size, min_used, max, align, alignf, data)) return 0;
    }
    return -ENOMEM;
}
/* setup-res.c __pci_assign_resource. */
static int assign_one(struct pci_bus *bus, struct pci_dev *dev, int resno, resource_size_t size, resource_size_t align)
{
    struct resource *res = dev->resource + resno;
    resource_size_t min = (res->flags & IORESOURCE_IO) ? PCIBIOS_MIN_IO : PCIBIOS_MIN_MEM;
    int ret = pcl_pci_bus_alloc_resource(bus, res, size, align, min, IORESOURCE_PREFETCH | IORESOURCE_MEM_64,
                                         pcibios_align_resource, dev);
    if (!ret) return 0;
    if ((res->flags & (IORESOURCE_PREFETCH | IORESOURCE_MEM_64)) == (IORESOURCE_PREFETCH | IORESOURCE_MEM_64)) {
        ret = pcl_pci_bus_alloc_resource(bus, res, size, align, min, IORESOURCE_PREFETCH, pcibios_align_resource, dev);
        if (!ret) return 0;
    }
    if (res->flags & (IORESOURCE_PREFETCH | IORESOURCE_MEM_64))
        ret = pcl_pci_bus_alloc_resource(bus, res, size, align, min, 0, pcibios_align_resource, dev);
    return ret;
}
/* setup-res.c pci_std_update_resource: the BAR written with the address,
 * its read-only type bits kept; a 64-bit BAR's upper half zero. */
static void update_resource(struct pci_dev *dev, int resno)
{
    struct resource *res = dev->resource + resno;
    if (!res->flags || (res->flags & IORESOURCE_UNSET)) return;
    u32 mask, new = res->start;
    int reg;
    if (res->flags & IORESOURCE_IO) { mask = (u32)PCI_BASE_ADDRESS_IO_MASK; new |= res->flags & ~PCI_BASE_ADDRESS_IO_MASK; }
    else if (resno == PCI_ROM_RESOURCE) mask = PCI_ROM_ADDRESS_MASK;
    else { mask = (u32)PCI_BASE_ADDRESS_MEM_MASK; new |= res->flags & ~PCI_BASE_ADDRESS_MEM_MASK; }
    if (resno < PCI_ROM_RESOURCE) reg = PCI_BASE_ADDRESS_0 + 4 * resno;
    else if (resno == PCI_ROM_RESOURCE) {
        if (!(res->flags & IORESOURCE_ROM_ENABLE)) return;
        reg = dev->hdr_type == PCI_HEADER_TYPE_BRIDGE ? PCI_ROM_ADDRESS1 : PCI_ROM_ADDRESS;
        new |= PCI_ROM_ADDRESS_ENABLE;
    } else return;
    u16 cmd = 0;
    bool disable = (res->flags & IORESOURCE_MEM_64) != 0;
    if (disable) {
        pcl_pci_read_config_word(dev, PCI_COMMAND, &cmd);
        pcl_pci_write_config_word(dev, PCI_COMMAND, cmd & ~PCI_COMMAND_MEMORY);
    }
    pcl_pci_write_config_dword(dev, reg, new);
    u32 check = 0;
    pcl_pci_read_config_dword(dev, reg, &check);
    if ((new ^ check) & mask) pci_err(dev, "BAR %d: error updating (%#010x != %#010x)\n", resno, new, check);
    if (res->flags & IORESOURCE_MEM_64) pcl_pci_write_config_dword(dev, reg + 4, 0);
    if (disable) pcl_pci_write_config_word(dev, PCI_COMMAND, cmd);
}
/* setup-res.c pci_resource_alignment / pci_assign_resource. */
static resource_size_t resource_alignment(struct pci_dev *dev, struct resource *res)
{
    (void)dev;
    if (res->flags & IORESOURCE_STARTALIGN) return res->start;
    if (res->flags & IORESOURCE_SIZEALIGN) return resource_size(res);
    return 0;
}
static int assign_resource(struct pci_dev *dev, int resno)
{
    struct resource *res = dev->resource + resno;
    res->flags |= IORESOURCE_UNSET;
    resource_size_t align = resource_alignment(dev, res);
    if (!align) { pci_info(dev, "BAR %d %pR: can't assign; bogus alignment\n", resno, res); return -EINVAL; }
    resource_size_t size = resource_size(res);
    struct pci_bus *bus = dev->bus;
    int ret;
    while ((ret = assign_one(bus, dev, resno, size, align))) {
        if (!bus->parent || !bus->self || !bus->self->transparent) break;
        bus = bus->parent;
    }
    if (ret < 0) { pci_info(dev, "BAR %d %pR: can't assign; no space\n", resno, res); return ret; }
    res->flags &= ~(IORESOURCE_UNSET | IORESOURCE_STARTALIGN);
    pci_info(dev, "BAR %d %pR: assigned\n", resno, res);
    if (resno < PCI_BRIDGE_RESOURCES) update_resource(dev, resno);
    return 0;
}
/* setup-bus.c __dev_sort_resources + assign_requested_resources_sorted:
 * the device's unassigned resources, the largest alignment first. */
static void assign_device(struct pci_dev *dev, int first, int last)
{
    int order[DEVICE_COUNT_RESOURCE], n = 0;
    for (int i = first; i <= last; i++) {
        struct resource *r = &dev->resource[i];
        if (!(r->flags & (IORESOURCE_IO | IORESOURCE_MEM)) || r->parent) continue;
        if (i == PCI_ROM_RESOURCE) continue;            /* pci_assign_unassigned: ROMs are not enabled */
        if (!resource_alignment(dev, r)) continue;
        int k = n++;
        while (k && resource_alignment(dev, &dev->resource[order[k - 1]]) < resource_alignment(dev, r)) {
            order[k] = order[k - 1]; k--;
        }
        order[k] = i;
    }
    for (int k = 0; k < n; k++) assign_resource(dev, order[k]);
}

/* The unchanged setup-bus.c CardBus window sizing and programming. */
static unsigned long pci_cardbus_io_size = 256;               /* drivers/pci/pci.c DEFAULT_CARDBUS_IO_SIZE */
static unsigned long pci_cardbus_mem_size = 64 * 1024 * 1024; /* drivers/pci/pci.c DEFAULT_CARDBUS_MEM_SIZE */
static void add_to_list(struct list_head *head, struct pci_dev *dev, struct resource *res,
                        resource_size_t add_size, resource_size_t min_align)
{ (void)head; (void)dev; (void)res; (void)add_size; (void)min_align; }
#include "setup_bus_cardbus.inc"

/* -------------------- bus numbers (probe.c pci_scan_bridge_extend, CardBus) */
#define CARDBUS_LATENCY_TIMER 176
static int scan_child_bus(struct pci_bus *bus);
static int scan_bridge(struct pci_bus *bus, struct pci_dev *dev, int max, int pass)
{
    int is_cardbus = dev->hdr_type == PCI_HEADER_TYPE_CARDBUS;
    u32 buses_reg, i, j = 0;
    u16 bctl;
    int broken = 0;
    pcl_pci_read_config_dword(dev, PCI_PRIMARY_BUS, &buses_reg);
    u8 primary = buses_reg & 0xff, secondary = (buses_reg >> 8) & 0xff, subordinate = (buses_reg >> 16) & 0xff;
    if (!primary && (primary != dev->bus->number) && secondary && subordinate) primary = dev->bus->number;
    if (!pass && (primary != dev->bus->number || secondary <= dev->bus->number || secondary > subordinate)) {
        if (!is_cardbus) pci_info(dev, "bridge configuration invalid ([bus %02x-%02x]), reconfiguring\n", secondary, subordinate);
        broken = 1;
    }
    pcl_pci_read_config_word(dev, PCI_BRIDGE_CONTROL, &bctl);
    pcl_pci_write_config_word(dev, PCI_BRIDGE_CONTROL, bctl & ~PCI_BRIDGE_CTL_MASTER_ABORT);
    struct pci_bus *child;
    if ((secondary || subordinate) && !is_cardbus && !broken) {
        if (pass) goto out;
        child = find_bus(secondary);
        if (!child) {
            child = add_bus(dev->bus, dev, secondary);
            if (!child) goto out;
            child->primary = primary;
            child->busn_res.start = secondary; child->busn_res.end = subordinate;
            child->bridge_ctl = bctl;
        }
        int cmax = scan_child_bus(child);
        if (cmax > subordinate) pci_warn(dev, "bridge has subordinate %02x but max busn %02x\n", subordinate, cmax);
        if (subordinate > max) max = subordinate;
    } else if (!is_cardbus) {
        /* A PCI-PCI bridge the firmware left unconfigured: the registry's
         * inventory does not descend it either; it stays as it is. */
        if (pass) pci_warn(dev, "unconfigured PCI-PCI bridge left alone\n");
    } else {
        if (!pass) {
            /* "Temporarily disable forwarding of the configuration cycles"
             * of the CardBus bridge before the second pass; the platform
             * drops the functions its inventory had on the old bus. */
            if (secondary && subordinate >= secondary) pcp_pci_bus_retired(secondary, subordinate);
            pcl_pci_write_config_dword(dev, PCI_PRIMARY_BUS, buses_reg & ~0xffffffu);
            goto out;
        }
        pcl_pci_write_config_word(dev, PCI_STATUS, 0xffff);
        int next_busnr = max + 1;
        child = find_bus((unsigned)next_busnr);
        if (!child) {
            child = add_bus(dev->bus, dev, (unsigned)next_busnr);
            if (!child) goto out;
            child->busn_res.end = dev->bus->busn_res.end;
        }
        max++;
        buses_reg = (buses_reg & 0xff000000u) | ((u32)child->primary << 0) | ((u32)child->busn_res.start << 8) |
                    ((u32)child->busn_res.end << 16);
        buses_reg &= ~0xff000000u;
        buses_reg |= (u32)CARDBUS_LATENCY_TIMER << 24;
        pcl_pci_write_config_dword(dev, PCI_PRIMARY_BUS, buses_reg);
        /* "For CardBus bridges, we leave 4 bus numbers as cards with a
         * PCI-to-PCI bridge can be inserted later." */
        for (i = 0; i < CARDBUS_RESERVE_BUSNR; i++) {
            struct pci_bus *parent = dev->bus;
            if (find_bus((unsigned)max + i + 1)) break;
            while (parent->parent) {
                if ((parent->busn_res.end > (resource_size_t)max) && (parent->busn_res.end <= (resource_size_t)max + i)) j = 1;
                parent = parent->parent;
            }
            if (j) { i /= 2; break; }
        }
        max += (int)i;
        child->busn_res.end = (resource_size_t)max;
        pcl_pci_write_config_byte(dev, PCI_SUBORDINATE_BUS, (u8)max);
        pcp_cardbus_bridge(dev->bus->number, dev->devfn, child->number, (unsigned)max);
        pcl_snprintf(child->name, sizeof(child->name), "PCI CardBus %04x:%02x", 0, child->number);
        for (struct pci_bus *b = dev->bus; b->parent; b = b->parent) {
            if (child->busn_res.end > b->busn_res.end || child->number > b->busn_res.end ||
                child->number < b->number || child->busn_res.end < b->number) {
                dev_info(&dev->dev, "devices behind bridge are unusable because %pR cannot be assigned for them\n",
                         &child->busn_res);
                break;
            }
        }
    }
out:
    pcl_pci_write_config_word(dev, PCI_BRIDGE_CONTROL, bctl);
    return max;
}
/* probe.c pci_scan_child_bus_extend: every function of the bus is looked
 * at; bridges get pci_dev objects; configured bridges first (pass 0), then
 * the ones that need numbers (pass 1). */
static int scan_child_bus(struct pci_bus *bus)
{
    int max = (int)bus->busn_res.start;
    for (unsigned devfn = 0; devfn < 256; devfn += 8) {
        for (unsigned fn = 0; fn < 8; fn++) {
            u32 l = cfg_read(bus, devfn + fn, PCI_VENDOR_ID, 4);
            if (l == 0xffffffffu || l == 0 || l == 0x0000ffffu || l == 0xffff0000u) { if (!fn) break; continue; }
            u8 hdr = (u8)cfg_read(bus, devfn + fn, PCI_HEADER_TYPE, 1);
            u8 type = hdr & 0x7f;
            if (type == PCI_HEADER_TYPE_BRIDGE || type == PCI_HEADER_TYPE_CARDBUS) scan_device(bus, devfn + fn);
            if (!fn && !(hdr & 0x80)) break;
        }
    }
    struct pci_dev *dev;
    for_each_pci_bridge(dev, bus) max = scan_bridge(bus, dev, max, 0);
    for_each_pci_bridge(dev, bus) max = scan_bridge(bus, dev, max, 1);
    return max;
}
/* probe.c pci_read_bridge_io/mmio/mmio_pref for the windows of the
 * PCI-PCI bridges above a CardBus bridge: they become the child bus's
 * resources, in the tree as system scopes (pcl_scope: allocations inside
 * them are checked against the other functions of that bus). */
static void read_bridge_windows(struct pci_dev *dev)
{
    u16 io = (u16)cfg_read(dev->bus, dev->devfn, PCI_IO_BASE, 2);
    u32 io_hi = cfg_read(dev->bus, dev->devfn, PCI_IO_BASE_UPPER16, 4);
    u32 mem = cfg_read(dev->bus, dev->devfn, PCI_MEMORY_BASE, 4);
    u32 pref = cfg_read(dev->bus, dev->devfn, PCI_PREF_MEMORY_BASE, 4);
    struct resource *r = &dev->resource[PCI_BRIDGE_IO_WINDOW];
    u32 base = (io & PCI_IO_RANGE_MASK) << 8, limit = (u32)((io >> 8) & PCI_IO_RANGE_MASK) << 8;
    if ((io & PCI_IO_RANGE_TYPE_MASK) == PCI_IO_RANGE_TYPE_32) { base |= (io_hi & 0xffff) << 16; limit |= io_hi & 0xffff0000u; }
    if (base <= limit) { r->flags = IORESOURCE_IO; r->start = base; r->end = limit + 0xfff; }
    r = &dev->resource[PCI_BRIDGE_MEM_WINDOW];
    base = (mem & PCI_MEMORY_RANGE_MASK) << 16; limit = (mem >> 16 & PCI_MEMORY_RANGE_MASK) << 16;
    if (base <= limit) { r->flags = IORESOURCE_MEM; r->start = base; r->end = limit + 0xfffff; }
    r = &dev->resource[PCI_BRIDGE_PREF_MEM_WINDOW];
    base = (pref & PCI_PREF_RANGE_MASK) << 16; limit = (pref >> 16 & PCI_PREF_RANGE_MASK) << 16;
    if (base <= limit) { r->flags = IORESOURCE_MEM | IORESOURCE_PREFETCH; r->start = base; r->end = limit + 0xfffff; }
    for (int i = PCI_BRIDGE_IO_WINDOW; i <= PCI_BRIDGE_PREF_MEM_WINDOW; i++) {
        r = &dev->resource[i];
        if (!r->flags) continue;
        r->pcl_scope = true; r->pcl_window = true;
        struct resource *root = pcl_pci_find_parent_resource(dev, r);
        if (!root || pcl_insert_scope(root, r)) { r->flags = 0; pci_warn(dev, "bridge window %d not inserted\n", i); }
    }
}

/* ------------------------------------- enumeration, windows, the driver */
/* x86 boot order (arch/x86/pci/legacy.c pci_legacy_init -> pci_scan_root_bus;
 * arch/x86/pci/i386.c pcibios_resource_survey, then fs_initcall
 * pcibios_assign_resources -> pci_assign_unassigned_resources): the bus
 * numbers, the windows of every PCI-PCI bridge on the way, the CardBus
 * bridges' BAR 0 claimed, then setup-bus.c's CardBus windows sized,
 * assigned from the bridge's bus and programmed (pci_setup_cardbus). */
int pcl_pci_enumerate(void)
{
    if (nbuses) return 0;
    struct pci_bus *root = add_bus(0, 0, 0);
    if (!root) return -ENOMEM;
    root->busn_res.start = 0; root->busn_res.end = 0xff;
    pcl_snprintf(root->name, sizeof(root->name), "PCI Bus %04x:%02x", 0, 0);
    scan_child_bus(root);
    unsigned found = 0;
    for (unsigned b = 0; b < nbuses; b++) {
        struct pci_dev *dev;
        list_for_each_entry(dev, &buses[b]->devices, bus_list) {
            if (dev->hdr_type == PCI_HEADER_TYPE_BRIDGE) read_bridge_windows(dev);
        }
    }
    for (unsigned b = 0; b < nbuses; b++) {
        struct pci_dev *dev;
        list_for_each_entry(dev, &buses[b]->devices, bus_list) {
            if (dev->hdr_type != PCI_HEADER_TYPE_CARDBUS || !dev->subordinate) continue;
            if (dev->resource[0].flags && !(dev->resource[0].flags & IORESOURCE_UNSET))
                pcl_pci_claim_resource(dev, 0);
            else if (dev->resource[0].flags)
                assign_resource(dev, 0);
            pci_bus_size_cardbus(dev->subordinate, NULL);
            for (int i = PCI_BRIDGE_RESOURCES; i <= PCI_BRIDGE_RESOURCE_END; i++) {
                struct resource *r = &dev->resource[i];
                r->pcl_window = true;
                if (r->flags && !r->parent && resource_size(r)) assign_resource(dev, i);
                if (!r->parent) r->flags = 0, r->start = r->end = 0;
            }
            pci_setup_cardbus(dev->subordinate);
            found++;
        }
    }
    return (int)found;
}
const struct pci_device_id *pcl_pci_match_id(const struct pci_device_id *ids, struct pci_dev *dev)
{
    for (; ids && (ids->vendor || ids->subvendor || ids->class_mask); ids++) {
        if ((ids->vendor == (u32)PCI_ANY_ID || ids->vendor == dev->vendor) &&
            (ids->device == (u32)PCI_ANY_ID || ids->device == dev->device) &&
            (ids->subvendor == (u32)PCI_ANY_ID || ids->subvendor == dev->subsystem_vendor) &&
            (ids->subdevice == (u32)PCI_ANY_ID || ids->subdevice == dev->subsystem_device) &&
            !((ids->class ^ dev->class) & ids->class_mask))
            return ids;
    }
    return 0;
}
int pcl_pci_driver_bind(struct pci_driver *drv, struct pci_dev *dev)
{
    if (dev->driver) return -EBUSY;
    const struct pci_device_id *id = pcl_pci_match_id(drv->id_table, dev);
    if (!id) return -ENODEV;
    int e = drv->probe(dev, id);
    if (!e) { dev->driver = drv; dev->dev.driver = &drv->driver; }
    return e;
}
/* drivers/pci/pci-driver.c __pci_register_driver: every CardBus bridge
 * found by pcl_pci_enumerate is offered to the driver. */
int pcl_pci_register_driver(struct pci_driver *drv)
{
    for (unsigned i = 0; i < ARRAY_SIZE(drivers); i++) if (!drivers[i]) { drivers[i] = drv; break; }
    drv->driver.name = drv->name;
    for (unsigned b = 0; b < nbuses; b++) {
        struct pci_dev *dev, *n;
        list_for_each_entry_safe(dev, n, &buses[b]->devices, bus_list)
            if (dev->hdr_type == PCI_HEADER_TYPE_CARDBUS && !dev->is_added) pcl_pci_driver_bind(drv, dev);
    }
    return 0;
}
void pcl_pci_unregister_driver(struct pci_driver *drv)
{
    for (unsigned b = 0; b < nbuses; b++) {
        struct pci_dev *dev;
        list_for_each_entry(dev, &buses[b]->devices, bus_list)
            if (dev->driver == drv) { if (drv->remove) drv->remove(dev); dev->driver = 0; dev->dev.driver = 0; }
    }
    for (unsigned i = 0; i < ARRAY_SIZE(drivers); i++) if (drivers[i] == drv) drivers[i] = 0;
}
struct pci_dev *pcl_pci_bridge_add(unsigned bus, unsigned devfn)
{
    struct pci_bus *b = find_bus(bus);
    if (!b) return 0;
    struct pci_dev *dev;
    list_for_each_entry(dev, &b->devices, bus_list) if (dev->devfn == devfn) return dev;
    return 0;
}

/* -------------------------------------------- device enable (pci.c etc.) */
/* setup-res.c pci_enable_resources over the BARs and windows with flags
 * (pci.c pci_enable_device_flags); the interrupt is the platform's. */
int pcl_pci_enable_device(struct pci_dev *dev)
{
    u16 cmd, old;
    pcl_pci_read_config_word(dev, PCI_COMMAND, &cmd);
    old = cmd;
    for (int i = 0; i < DEVICE_COUNT_RESOURCE; i++) {
        struct resource *r = &dev->resource[i];
        if (i > PCI_STD_RESOURCE_END && i < PCI_BRIDGE_RESOURCES) continue;
        if (!(r->flags & (IORESOURCE_IO | IORESOURCE_MEM))) continue;
        if (r->flags & IORESOURCE_UNSET) { pci_err(dev, "BAR %d %pR: not assigned; can't enable device\n", i, r); return -EINVAL; }
        if (!r->parent) { pci_err(dev, "BAR %d %pR: not claimed; can't enable device\n", i, r); return -EINVAL; }
        if (r->flags & IORESOURCE_IO) cmd |= PCI_COMMAND_IO;
        if (r->flags & IORESOURCE_MEM) cmd |= PCI_COMMAND_MEMORY;
    }
    if (cmd != old) {
        pci_info(dev, "enabling device (%04x -> %04x)\n", old, cmd);
        pcl_pci_write_config_word(dev, PCI_COMMAND, cmd);
    }
    return 0;
}
/* pci.c do_pci_disable_device: bus mastering off. */
void pcl_pci_disable_device(struct pci_dev *dev)
{
    u16 cmd;
    pcl_pci_read_config_word(dev, PCI_COMMAND, &cmd);
    if (cmd & PCI_COMMAND_MASTER) pcl_pci_write_config_word(dev, PCI_COMMAND, cmd & ~PCI_COMMAND_MASTER);
    dev->is_busmaster = false;
}
/* pci.c __pci_set_master + arch/x86/pci/i386.c pcibios_set_master. */
void pcl_pci_set_master(struct pci_dev *dev)
{
    u16 cmd;
    pcl_pci_read_config_word(dev, PCI_COMMAND, &cmd);
    if (!(cmd & PCI_COMMAND_MASTER)) pcl_pci_write_config_word(dev, PCI_COMMAND, cmd | PCI_COMMAND_MASTER);
    dev->is_busmaster = true;
    u8 lat;
    pcl_pci_read_config_byte(dev, PCI_LATENCY_TIMER, &lat);
    if (lat < 16) lat = 64; else if (lat > 255) lat = 255; else return;
    pcl_pci_write_config_byte(dev, PCI_LATENCY_TIMER, lat);
}
int pcl_pci_request_regions(struct pci_dev *dev, const char *name)
{
    for (int i = 0; i < PCI_STD_NUM_BARS; i++) {
        struct resource *r = &dev->resource[i];
        if (!pci_resource_len(dev, i) || !(r->flags & (IORESOURCE_IO | IORESOURCE_MEM))) continue;
        struct resource *got = pcl_request_region(r->flags & IORESOURCE_IO ? &ioport_resource : &iomem_resource,
                                                  r->start, (resource_size_t)pci_resource_len(dev, i), name, 0);
        if (!got) {
            for (int k = 0; k < i; k++) {
                struct resource *q = &dev->resource[k];
                if (pci_resource_len(dev, k) && (q->flags & (IORESOURCE_IO | IORESOURCE_MEM)))
                    pcl_release_region(q->flags & IORESOURCE_IO ? &ioport_resource : &iomem_resource, q->start,
                                       (resource_size_t)pci_resource_len(dev, k));
            }
            pci_warn(dev, "BAR %d %pR: can't reserve\n", i, r);
            return -EBUSY;
        }
    }
    return 0;
}
void pcl_pci_release_regions(struct pci_dev *dev)
{
    for (int i = 0; i < PCI_STD_NUM_BARS; i++) {
        struct resource *r = &dev->resource[i];
        if (!pci_resource_len(dev, i) || !(r->flags & (IORESOURCE_IO | IORESOURCE_MEM))) continue;
        pcl_release_region(r->flags & IORESOURCE_IO ? &ioport_resource : &iomem_resource, r->start,
                           (resource_size_t)pci_resource_len(dev, i));
    }
}
/* pci.c pci_set_cacheline_size with x86's pci_cache_line_size
 * (arch/x86/pci/common.c: the CPU's line in dwords, 32 bytes on P6). */
int pcl_pci_set_cacheline_size(struct pci_dev *dev)
{
    u8 cls, want = L1_CACHE_BYTES >> 2;
    pcl_pci_read_config_byte(dev, PCI_CACHE_LINE_SIZE, &cls);
    if (cls >= want && (cls % want) == 0) return 0;
    pcl_pci_write_config_byte(dev, PCI_CACHE_LINE_SIZE, want);
    pcl_pci_read_config_byte(dev, PCI_CACHE_LINE_SIZE, &cls);
    return cls == want ? 0 : -EINVAL;
}
int pcl_pci_save_state(struct pci_dev *dev)
{
    for (int i = 0; i < 16; i++) pcl_pci_read_config_dword(dev, i * 4, &dev->pcl_saved[i]);
    return 0;
}
void pcl_pci_restore_state(struct pci_dev *dev)
{
    for (int i = 15; i >= 0; i--) pcl_pci_write_config_dword(dev, i * 4, dev->pcl_saved[i]);
}
struct pci_dev *pcl_pci_get_slot(struct pci_bus *bus, unsigned int devfn)
{
    struct pci_dev *dev;
    list_for_each_entry(dev, &bus->devices, bus_list)
        if (dev->devfn == devfn) { pcl_get_device(&dev->dev); return dev; }
    return 0;
}
void pcl_pci_dev_put(struct pci_dev *dev) { if (dev) pcl_put_device(&dev->dev); }
void pcl_pci_lock_rescan_remove(void) { pcl_mutex_lock(&rescan_mutex); }
void pcl_pci_unlock_rescan_remove(void) { pcl_mutex_unlock(&rescan_mutex); }
void pcl_pci_fixup_cardbus(struct pci_bus *bus) { (void)bus; }   /* pci.c: __weak, empty on x86 */

/* ----------------------------------------- the card's functions (cb_alloc) */
/* probe.c pci_scan_slot / next_fn: function 0, then 1..7 of a
 * multi-function device. Returns the number of new functions. */
int pcl_pci_scan_slot(struct pci_bus *bus, int devfn)
{
    int nr = 0;
    for (int fn = 0; fn < 8; fn++) {
        struct pci_dev *dev = scan_device(bus, (unsigned)(devfn + fn));
        if (dev) { nr++; if (fn > 0) dev->multifunction = 1; }
        else if (fn == 0) break;
        if (!fn && dev && !dev->multifunction) break;
    }
    return nr;
}
/* A PCI-PCI bridge on a CardBus card (docking cards) is not configured. */
int pcl_pci_scan_bridge(struct pci_bus *bus, struct pci_dev *dev, int max, int pass)
{
    (void)bus;
    if (pass) pci_warn(dev, "PCI-PCI bridge on a CardBus card is not supported\n");
    return max;
}
void pcl_pci_bus_size_bridges(struct pci_bus *bus) { (void)bus; }
/* setup-bus.c __pci_bus_assign_resources (pbus_assign_resources_sorted). */
void pcl_pci_bus_assign_resources(const struct pci_bus *bus)
{
    struct pci_dev *dev;
    list_for_each_entry(dev, &bus->devices, bus_list) {
        if (dev->is_added) continue;
        assign_device(dev, 0, dev->hdr_type == PCI_HEADER_TYPE_NORMAL ? PCI_ROM_RESOURCE : PCI_STD_RESOURCE_END);
    }
}
/* bus.c pci_bus_add_devices / pci_bus_add_device: the platform learns of
 * each new function (inventory, Device Manager, drivers). */
void pcl_pci_bus_add_devices(const struct pci_bus *bus)
{
    struct pci_dev *dev;
    list_for_each_entry(dev, &bus->devices, bus_list) {
        if (dev->is_added) continue;
        dev->is_added = true;
        pcp_pci_added(dev);
        pccard_pci_event(dev, true);
    }
}
/* remove.c pci_stop_and_remove_bus_device: the platform first tells the
 * function's driver to stop and drops it from the inventory, then its
 * resources leave the tree and the object goes. */
void pcl_pci_stop_and_remove_bus_device(struct pci_dev *dev)
{
    if (dev->is_added) { pcp_pci_removing(dev); dev->is_added = false; pccard_pci_event(dev, false); }
    for (int i = 0; i < DEVICE_COUNT_RESOURCE; i++)
        if (dev->resource[i].parent) pcl_release_resource(&dev->resource[i]);
    list_del(&dev->bus_list);
    pcl_put_device(&dev->dev);
}
