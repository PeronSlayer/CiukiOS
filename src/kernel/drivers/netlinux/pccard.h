/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus round 2: 16-bit PC Card NICs in this environment
 * (docs/design/pccard-cardbus.md 9): the unchanged Linux v6.12 pcnet_cs.c
 * and 3c589_cs.c over the PC Card port's client bridge
 * (src/kernel/drivers/pcmcia/pccard_client.h) and the network layer's
 * PC Card interfaces (net.h net_pccard_add). */
#ifndef CIUKI_NETLINUX_PCCARD_H
#define CIUKI_NETLINUX_PCCARD_H
#include "isa.h"
#include <pcmcia/ds.h>
#include "../pcmcia/pccard_client.h"

#define NLC_PCCARD_MAPS 4u
struct nlc_pccard_unit {
    struct pcc_driver pcc;                  /* what the port registers with ds.c */
    const struct pcmcia_driver *const *driver;  /* the unit's module_pcmcia_driver */
    const struct netif_driver *netif_driver;
};
struct nlc_pccard {
    struct pcmcia_device link;              /* the driver's struct pcmcia_device */
    struct pcc_state state;
    struct pcc_dev *dev;                    /* the port's bound device; 0 once it left */
    const struct nlc_pccard_unit *unit;
    struct netif *netif;
    struct nlc_pccard *next_pending;
    bool pending, probed, gone, irq_requested;
    irqreturn_t (*irq_handler)(int, void *);
    struct { void *virt; u32 phys, bytes; } maps[NLC_PCCARD_MAPS];
};
/* netlinux_port ops shared by the two units */
struct nlc_pccard *nlc_pccard_of(struct nlc_linux *);
int nlc_pccard_probe(struct nlc_linux *);
void nlc_pccard_remove(struct nlc_linux *);
/* The card left: register reads float (all ones). The units' guard, idle
 * and interrupt checks treat that as the card's absence, not a fault, so
 * the interface stops cleanly when the port removes the device. */
bool nlc_pccard_gone(struct nlc_linux *);
/* ioremap of a window the port assigned (pcmcia_request_window), and the
 * readb/readw/writew of the drivers on it, bounded by that mapping. */
void *nlc_pccard_ioremap(unsigned long phys, unsigned long bytes);
void nlc_pccard_iounmap(volatile void *virt);
u32 nlc_pccard_mem_read(const volatile void *p, unsigned width);
void nlc_pccard_mem_write(u32 value, volatile void *p, unsigned width);
/* request_irq of the units: the driver's handler behind a gate that keeps
 * it from running on a removed card. */
int nlc_pccard_request_irq(unsigned irq, irqreturn_t (*handler)(int, void *), unsigned flags, const char *name, void *cookie);
/* net.c's net_init, once interfaces can be added: the cards bound before
 * it are attached now (Linux: the client module loads after the core). */
void nlc_pccard_net_ready(void);
void nlc_pccard_net_resumed(void);
/* pcmcia/pccard_drivers.c: the units' drivers, registered with the port. */
int nlc_pccard_drivers_register(void);
extern const struct pcmcia_driver *const nlc_pccard_pcnet_cs, *const nlc_pccard_3c589_cs;
extern const struct netif_driver nlc_net_pcnet_cs, nlc_net_3c589_cs;
extern const struct nlc_port_ops nlc_pcnet_cs_port, nlc_3c589_cs_port;
#endif
