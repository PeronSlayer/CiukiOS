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
#endif
