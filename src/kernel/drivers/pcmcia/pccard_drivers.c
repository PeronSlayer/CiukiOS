/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus: the 16-bit PC Card drivers CiukiOS registers with Linux's
 * ds.c (docs/design/pccard-cardbus.md 9), in drivers/pcmcia/Makefile's
 * and the client directories' link order. Round 2: serial_cs (Linux v6.12
 * drivers/tty/serial/8250/serial_cs.c over the COM driver, serial8250.c),
 * pata_pcmcia (drivers/ata/pata_pcmcia.c over the ATA layer, libata.c). */
#include "pcmcia_linux.h"
#include "pccard.h"
int pcl_initcall_serial_cs(void);
int pcl_initcall_pata_pcmcia(void);
/* The NICs pcnet_cs and 3c589_cs (Linux v6.12 drivers/net/ethernet/8390,
 * 3com) run in the network layer's Linux environment over the port's
 * client bridge (pccard_client.c, netlinux/pccard.c); weak for the hosts
 * without it. */
int nlc_pccard_drivers_register(void) __attribute__((weak));
int ndis_pccard_register(void) __attribute__((weak));
int pccard_drivers_register(void)
{
    int e = pcl_initcall_serial_cs();
    if (e) pcl_printk(KERN_WARNING "pccard: serial_cs: %d\n", e);
    int a = pcl_initcall_pata_pcmcia();
    if (a) pcl_printk(KERN_WARNING "pccard: pata_pcmcia: %d\n", a);
    if (!e) e = a;
    if (nlc_pccard_drivers_register) {
        int n = nlc_pccard_drivers_register();
        if (n) pcl_printk(KERN_WARNING "pccard: network drivers: %d\n", n);
        if (!e) e = n;
    }
    if(ndis_pccard_register) {
        int n=ndis_pccard_register();
        if(n) pcl_printk(KERN_WARNING "pccard: NDIS fallback: %d\n",n);
        if(!e) e=n;
    }
    return e;
}
