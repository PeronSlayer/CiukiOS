/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus round 2: the libata functions drivers/ata/pata_pcmcia.c (Linux
 * v6.12) calls, over CiukiOS's ATA layer (libata.h; docs/design/
 * pccard-cardbus.md 9). Each function names the v6.12 one it stands for;
 * the protocol work (reset, IDENTIFY, PIO commands, error handling) is the
 * ATA layer's (drivers/ata.c), reached through platform.h pcp_ata_*. */
#include "libata.h"
#include <pcmcia/ss.h>
#include <pcmcia/cistpl.h>
#include <pcmcia/ds.h>

static LIST_HEAD(hosts);
static DEFINE_MUTEX(hosts_lock);

/* ------------------------------------------------- lib/iomap.c ports */
void __iomem *pcl_devm_ioport_map(struct device *dev, unsigned long port, unsigned int nr)
{
    (void)dev;
    if (port > 0xffff || nr > 0x10000 - port) return 0;
    return (void __iomem *)(PCL_PIO_OFFSET + port);
}
static bool pio(const void __iomem *a, unsigned long *port)
{
    unsigned long v = (unsigned long)a;
    if (v < PCL_PIO_OFFSET || v >= PCL_PIO_RESERVED) { pcl_warn(true, "libata: not an I/O port cookie"); return false; }
    *port = v - PCL_PIO_OFFSET;
    return true;
}
u8 pcl_ata_ioread8(const void __iomem *a) { unsigned long p; return pio(a, &p) ? (u8)pcp_port_read(p, 1) : 0xff; }
void pcl_ata_iowrite8(u8 v, void __iomem *a) { unsigned long p; if (pio(a, &p)) pcp_port_write(p, 1, v); }
void pcl_ata_ioread8_rep(const void __iomem *a, void *buf, unsigned long n)
{ unsigned long p; if (pio(a, &p)) for (unsigned long i = 0; i < n; i++) ((u8 *)buf)[i] = (u8)pcp_port_read(p, 1); }
void pcl_ata_iowrite8_rep(void __iomem *a, const void *buf, unsigned long n)
{ unsigned long p; if (pio(a, &p)) for (unsigned long i = 0; i < n; i++) pcp_port_write(p, 1, ((const u8 *)buf)[i]); }

/* ------------------------------------------------ libata-sff.c, core */
/* ata_sff_std_ports: the taskfile registers at their offsets from cmd_addr */
void ata_sff_std_ports(struct ata_ioports *ioaddr)
{
    u8 __iomem *cmd = ioaddr->cmd_addr;
    ioaddr->data_addr = cmd + 0;
    ioaddr->error_addr = cmd + 1;
    ioaddr->feature_addr = cmd + 1;
    ioaddr->nsect_addr = cmd + 2;
    ioaddr->lbal_addr = cmd + 3;
    ioaddr->lbam_addr = cmd + 4;
    ioaddr->lbah_addr = cmd + 5;
    ioaddr->device_addr = cmd + 6;
    ioaddr->status_addr = cmd + 7;
    ioaddr->command_addr = cmd + 7;
}
/* The data-transfer method of the ports: 16/32-bit PIO is the ATA layer's
 * own; ata_sff_data_xfer32 is the method pata_pcmcia names for it. */
unsigned int ata_sff_data_xfer32(struct ata_queued_cmd *qc, unsigned char *buf, unsigned int buflen, int rw)
{ (void)qc; (void)buf; (void)rw; return buflen; }
static u8 sff_check_status(struct ata_port *ap) { return ioread8(ap->ioaddr.status_addr); }
const struct ata_port_operations ata_sff_port_ops = { .sff_check_status = sff_check_status };
irqreturn_t ata_sff_interrupt(int irq, void *dev_instance) { (void)irq; (void)dev_instance; return IRQ_NONE; }
int ata_cable_40wire(struct ata_port *ap) { (void)ap; return 1; /* ATA_CBL_PATA40 */ }
/* ata_do_set_mode: the PIO mode the layer runs (PIO 0 timing is the card's
 * own: a PC Card's ATA registers are I/O cycles of the socket) */
int ata_do_set_mode(struct ata_link *link, struct ata_device **r_failed_dev) { (void)link; *r_failed_dev = 0; return 0; }
/* libata-core.c ata_dev_disable: the unit is not used */
void ata_dev_disable(struct ata_device *dev)
{
    if (!ata_dev_enabled(dev)) return;
    pcl_printk(KERN_INFO "ata: unit %u disabled\n", dev->devno);
    dev->class++;                       /* ATA_DEV_ATA -> ATA_DEV_ATA_UNSUP, as v6.12 */
}
struct ata_host *ata_host_alloc(struct device *dev, int max_ports)
{
    if (max_ports < 1 || max_ports > 2) return 0;
    struct ata_host *host = kzalloc(sizeof(*host), GFP_KERNEL);
    if (!host) return 0;
    host->dev = dev; host->n_ports = (unsigned)max_ports;
    INIT_LIST_HEAD(&host->pcl_node);
    for (int i = 0; i < max_ports; i++) {
        struct ata_port *ap = &host->pcl_ports[i];
        ap->host = host; ap->port_no = (unsigned)i; ap->link.ap = ap;
        for (unsigned u = 0; u < 2; u++) { ap->link.device[u].link = &ap->link; ap->link.device[u].devno = u; }
        host->ports[i] = ap;
    }
    return host;
}
void ata_port_desc(struct ata_port *ap, const char *fmt, ...)
{
    va_list ap_list;
    va_start(ap_list, fmt);
    pcl_vsnprintf(ap->pcl_desc, sizeof(ap->pcl_desc), fmt, ap_list);
    va_end(ap_list);
}
/* the driver's own set_mode (pata_pcmcia: the ghost-slave check), or the
 * inherited one */
static int set_mode(struct ata_port *ap)
{
    for (const struct ata_port_operations *o = ap->ops; o; o = o->inherits) {
        if (!o->set_mode) continue;
        struct ata_device *failed = 0;
        return o->set_mode(&ap->link, &failed);
    }
    return 0;
}
static bool port_bits8(const struct ata_port *ap)
{
    for (const struct ata_port_operations *o = ap->ops; o; o = o->inherits)
        if (o->sff_data_xfer) return o->sff_data_xfer != ata_sff_data_xfer32;
    return false;
}
static void port_end(struct ata_port *ap, bool surprise)
{
    if (ap->pcl_channel) pcp_ata_remove(ap->pcl_channel, surprise);
    ap->pcl_channel = 0;
}
/* ata_host_activate: each port's channel in the ATA layer on the card's
 * line, its units identified, the driver's set_mode, the kept units
 * published (libata: ata_host_register, the port probe, then the SCSI
 * devices of the enabled units). */
int ata_host_activate(struct ata_host *host, int irq, irq_handler_t handler, unsigned long irq_flags,
                      const struct scsi_host_template *sht)
{
    (void)handler; (void)irq_flags; (void)sht;
    if (!host || irq <= 0) return -EINVAL;
    struct pcp_ata_unit *units = kzalloc(2 * sizeof(*units), GFP_KERNEL);
    if (!units) return -ENOMEM;
    int e = 0;
    unsigned started = 0;
    for (unsigned p = 0; p < host->n_ports && !e; p++) {
        struct ata_port *ap = host->ports[p];
        unsigned long cmd, ctl;
        if (!pio(ap->ioaddr.cmd_addr, &cmd) || !pio(ap->ioaddr.ctl_addr, &ctl)) { e = -EINVAL; break; }
        memset(units, 0, 2 * sizeof(*units));
        void *channel = pcp_ata_add((unsigned)cmd, (unsigned)ctl, (unsigned)irq, port_bits8(ap), units, &e);
        if (!channel) {
            /* a second port that answers nothing is no error (libata: an
             * empty port stays registered without devices) */
            if (p && e == -ENODEV) { e = 0; continue; }
            break;
        }
        ap->pcl_channel = channel;
        for (unsigned u = 0; u < 2; u++) {
            struct ata_device *dev = &ap->link.device[u];
            dev->class = !units[u].present ? ATA_DEV_NONE : units[u].atapi ? ATA_DEV_ATAPI : ATA_DEV_ATA;
            memcpy(dev->id, units[u].id, sizeof(dev->id));
        }
        e = set_mode(ap);
        bool keep[2] = { ata_dev_enabled(&ap->link.device[0]), ata_dev_enabled(&ap->link.device[1]) };
        if (!e) e = pcp_ata_start(channel, keep);
        if (!e) started++;
        dev_info(host->dev, "ata port %u: %s units %d/%d %s\n", p, ap->pcl_desc, keep[0], keep[1],
                 port_bits8(ap) ? "8-bit" : "16-bit");
    }
    kfree(units);
    if (!e && !started) e = -ENODEV;
    if (e) {
        /* the driver's error path never touches the host again; libata's
         * devres would free it with the device */
        for (unsigned p = 0; p < host->n_ports; p++) port_end(host->ports[p], false);
        kfree(host);
        return e;
    }
    mutex_lock(&hosts_lock);
    list_add_tail(&host->pcl_node, &hosts);
    mutex_unlock(&hosts_lock);
    return 0;
}
/* ata_host_detach: Stop with the card in (the cache is flushed), or a
 * removal (the card's registers are gone: nothing is issued). */
void ata_host_detach(struct ata_host *host)
{
    if (!host) return;
    struct pcmcia_device *p = host->dev ? to_pcmcia_dev(host->dev) : 0;
    unsigned int status = SS_DETECT;
    struct pcmcia_socket *s = p ? p->socket : 0;
    if (s && s->ops && s->ops->get_status) (void)s->ops->get_status(s, &status);
    bool surprise = !(status & SS_DETECT);
    mutex_lock(&hosts_lock);
    if (!list_empty(&host->pcl_node)) list_del_init(&host->pcl_node);
    mutex_unlock(&hosts_lock);
    for (unsigned i = 0; i < host->n_ports; i++) port_end(host->ports[i], surprise);
    kfree(host);
}
int pcl_ata_suspend_all(void)
{
    int e = 0;
    struct ata_host *h;
    mutex_lock(&hosts_lock);
    list_for_each_entry(h, &hosts, pcl_node)
        for (unsigned i = 0; i < h->n_ports && !e; i++)
            if (h->ports[i]->pcl_channel) e = pcp_ata_suspend(h->ports[i]->pcl_channel);
    mutex_unlock(&hosts_lock);
    if (e) pcl_ata_resume_all();
    return e;
}
int pcl_ata_resume_all(void)
{
    struct ata_host *h;
    int first = 0;
    mutex_lock(&hosts_lock);
    list_for_each_entry(h, &hosts, pcl_node)
        for (unsigned i = 0; i < h->n_ports; i++)
            if (h->ports[i]->pcl_channel) {
                int e = pcp_ata_resume(h->ports[i]->pcl_channel);
                if (e && !first) first = e;
            }
    mutex_unlock(&hosts_lock);
    return first;
}

/* Stop is fallible; the upstream remove callback is void. Do storage's
 * preflight before entering that irreversible callback, for every ATA
 * channel on this socket together. skt_mutex excludes driver replacement. */
int pcl_ata_prepare_stop(struct pcmcia_socket *s)
{
    void *channels[16];                 /* up to 8 PCMCIA devices, 2 ports each */
    unsigned n = 0;
    struct ata_host *h;
    int e = 0;
    mutex_lock(&hosts_lock);
    list_for_each_entry(h, &hosts, pcl_node) {
        struct pcmcia_device *p = h->dev ? to_pcmcia_dev(h->dev) : 0;
        if (!p || p->socket != s) continue;
        for (unsigned i = 0; i < h->n_ports; i++) if (h->ports[i]->pcl_channel) {
            if (n == ARRAY_SIZE(channels)) { e = -E2BIG; goto out; }
            channels[n++] = h->ports[i]->pcl_channel;
        }
    }
    if (n) e = pcp_ata_prepare_stop(channels, n);
out:
    mutex_unlock(&hosts_lock);
    return e;
}
