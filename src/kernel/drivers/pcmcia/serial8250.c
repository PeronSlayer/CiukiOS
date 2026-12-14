/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus round 2: the 8250 core serial_cs.c registers its UARTs with
 * (Linux v6.12 drivers/tty/serial/8250/8250_core.c
 * serial8250_register_8250_port / serial8250_unregister_port /
 * serial8250_suspend_port / serial8250_resume_port), on CiukiOS's COM
 * driver (drivers/com.c com_pccard_*) through platform.h:
 *   register    the UART's I/O window is a range the PC Card port already
 *               holds for the card (pcmcia_request_io -> the socket's window,
 *               a registry claim): its claim is handed over as the COM
 *               port's borrowed lease; the line is the card's (p_dev->irq:
 *               the socket's PCI line or an ISA line the autoprobe found).
 *               UPF_BOOT_AUTOCONF/UPF_SKIP_TEST/UPF_BUGGY_UART select
 *               Linux's autoconfig; com.c classifies the UART with its own
 *               probe (docs/design/pccard-cardbus.md 9). The result is the
 *               COM index, the "line" serial_cs keeps;
 *   unregister  com_pccard_remove (an open owner sees -ENODEV);
 *   suspend/resume  the card loses power in standby: com.c reprograms an
 *               open port. */
#include "pcmcia_linux.h"
#include <pcmcia/ss.h>
#include <pcmcia/cistpl.h>
#include <pcmcia/ds.h>

/* The registry claim that holds [start, end]: the resource of the card's
 * window, or the first ancestor of it the port took below a root. */
static int lease_of(struct pcmcia_device *p, resource_size_t start, resource_size_t end)
{
    for (unsigned i = 0; i < PCMCIA_NUM_RESOURCES; i++) {
        struct resource *r = p->resource[i];
        if (!r || !r->parent || !(r->flags & IORESOURCE_IO) || start < r->start || end > r->end) continue;
        for (; r; r = r->parent) if (r->pcl_claimed) return r->pcl_claim;
    }
    return -1;
}
int pcl_serial8250_register_8250_port(const struct uart_8250_port *up)
{
    if (!up || !up->port.dev || !up->port.iobase || !up->port.uartclk) return -EINVAL;
    struct pcmcia_device *p = to_pcmcia_dev(up->port.dev);
    int lease = lease_of(p, up->port.iobase, up->port.iobase + 7);
    if (lease < 0) {
        dev_warn(&p->dev, "serial8250: no I/O window holds 0x%04lx\n", up->port.iobase);
        return -EBUSY;
    }
    bool pci = up->port.irq && up->port.irq == p->socket->pci_irq;
    int line = pcp_serial_add((unsigned)up->port.iobase, up->port.irq, pci, up->port.uartclk, lease);
    if (line >= 0)
        dev_info(&p->dev, "0x%04lx (irq = %u, %s line) is COM%d\n", up->port.iobase, up->port.irq,
                 pci ? "the socket's PCI" : "an ISA", line + 1);
    return line;
}
void pcl_serial8250_unregister_port(int line) { if (line >= 0) pcp_serial_remove(line); }
void pcl_serial8250_suspend_port(int line) { if (line >= 0) pcp_serial_suspend(line); }
void pcl_serial8250_resume_port(int line) { if (line >= 0) pcp_serial_resume(line); }
