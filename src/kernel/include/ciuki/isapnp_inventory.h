/* Kernel-private inventory of the shared whole Linux ISA PnP enumerator.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_ISAPNP_INVENTORY_H
#define CIUKI_ISAPNP_INVENTORY_H
#include <ciuki/registry.h>
struct ac97_io;
struct ciuki_isapnp_device {
    unsigned index,base,irq,span,id_count,active,dma;
    char ids[5][8];
};
int audiomore_pnp_inventory_scan(const struct ac97_io *);
int audiomore_pnp_inventory_select(unsigned,unsigned,struct ciuki_isapnp_device *);
int audiomore_pnp_inventory_activate(const struct ciuki_isapnp_device *,int,gen_t,int,gen_t,int,gen_t);
int audiomore_pnp_inventory_restore(unsigned);
/* fx-ndis round 33 (agent E, lead decision 6): a read-only description of
 * logical device index for the NDIS non-PCI path (src/kernel/ndis/
 * isa_kernel.c): the card's ID, serial number and logical device number,
 * whether the card has several logical devices, the logical device's IDs,
 * its current (boot) resources when active, its resource options (ISA PnP
 * 1.0a resource data: independent ones, then each dependent function with
 * its priority 0 good, 1 acceptable, 2 sub-optimal) and whether a native
 * network client leases it (native drivers keep priority). No
 * configuration I/O. 0, -ENODEV past the last device, -EIO after a failed
 * enumeration. */
#define CIUKI_ISAPNP_IO 1u
#define CIUKI_ISAPNP_MEM 2u
#define CIUKI_ISAPNP_IRQ 3u
#define CIUKI_ISAPNP_DMA 4u
#define CIUKI_ISAPNP_INDEPENDENT 0xffffu
struct ciuki_isapnp_option {
    unsigned type,set,priority;   /* set: dependent function number, or CIUKI_ISAPNP_INDEPENDENT */
    unsigned min,max,align,size;  /* I/O and memory: base bounds (ISA PnP descriptor), alignment, bytes */
    unsigned mask,flags;          /* IRQ/DMA: channel mask; flags as the resource data's information byte */
};
struct ciuki_isapnp_current { unsigned type,start,end,flags; };   /* end inclusive */
struct ciuki_isapnp_logical {
    unsigned index,ldn,devices_on_card,active,leased,id_count,option_count,dependent_sets,current_count;
    unsigned serial;
    char card_id[8],ids[5][8];
    struct ciuki_isapnp_current current[16];
    struct ciuki_isapnp_option option[64];
};
int audiomore_pnp_inventory_describe(unsigned,struct ciuki_isapnp_logical *);
/* Full logical-device assignment; one claim per range, in descriptor
 * order within each type. flags: IRQ bit0 level, memory bit5 32-bit;
 * otherwise the CM/LogConfig attributes (private kernel contract). */
#define CIUKI_ISAPNP_ASSIGNMENTS 16u
struct ciuki_isapnp_assigned {
    unsigned type,flags,start,length;
    int claim;
    gen_t generation;
};
struct ciuki_isapnp_assignment {
    unsigned index,id_count,count;
    char ids[5][8];
    struct ciuki_isapnp_assigned item[CIUKI_ISAPNP_ASSIGNMENTS];
};
int audiomore_pnp_inventory_configure(const struct ciuki_isapnp_assignment *);
#endif
