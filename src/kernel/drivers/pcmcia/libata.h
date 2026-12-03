/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus round 2: the part of Linux v6.12 libata (include/linux/libata.h,
 * include/linux/ata.h, include/scsi/scsi_host.h, lib/iomap.c) that
 * drivers/ata/pata_pcmcia.c uses, for the unchanged driver in the port's
 * private Linux API (docs/design/pccard-cardbus.md 9). The ATA protocol is
 * CiukiOS's own ATA layer (drivers/ata.c ata_hotplug_*, through platform.h
 * pcp_ata_*): ata_host_activate hands each port's command and control
 * blocks and the card's line over, runs the driver's set_mode on the units
 * the layer identified (pata_pcmcia's ghost-slave check) and publishes the
 * units it keeps; ata_host_detach ends them. Values and layouts follow
 * v6.12 where the driver reads them. */
#ifndef CIUKI_PCMCIA_LIBATA_H
#define CIUKI_PCMCIA_LIBATA_H
#include "pcmcia_linux.h"

/* include/linux/ata.h */
#define ATA_ID_WORDS 256
enum {
    ATA_ID_SERNO = 10, ATA_ID_FW_REV = 23, ATA_ID_PROD = 27,
    ATA_ID_SERNO_LEN = 20, ATA_ID_FW_REV_LEN = 8, ATA_ID_PROD_LEN = 40,
};
#define ATA_PIO0 (1 << 0)
#define ATA_DRQ (1 << 3)
/* include/linux/libata.h */
enum {
    ATA_DEV_UNKNOWN = 0, ATA_DEV_ATA = 1, ATA_DEV_ATA_UNSUP = 2, ATA_DEV_ATAPI = 3, ATA_DEV_ATAPI_UNSUP = 4,
    ATA_DEV_PMP = 5, ATA_DEV_PMP_UNSUP = 6, ATA_DEV_SEMB = 7, ATA_DEV_SEMB_UNSUP = 8, ATA_DEV_ZAC = 9,
    ATA_DEV_ZAC_UNSUP = 10, ATA_DEV_NONE = 11,
};
#define ATA_FLAG_SLAVE_POSS (1 << 0)
#ifndef READ
#define READ 0
#define WRITE 1
#endif
#ifndef DMA_TO_DEVICE
#define DMA_TO_DEVICE 1
#endif
struct ata_ioports {
    void __iomem *cmd_addr, *data_addr, *error_addr, *feature_addr, *nsect_addr, *lbal_addr, *lbam_addr,
        *lbah_addr, *device_addr, *status_addr, *command_addr, *altstatus_addr, *ctl_addr, *bmdma_addr, *scr_addr;
};
struct ata_port;
struct ata_link;
struct ata_device {
    struct ata_link *link;
    unsigned int devno;
    unsigned int class;
    u16 id[ATA_ID_WORDS];
};
struct ata_link {
    struct ata_port *ap;
    struct ata_device device[2];
};
struct ata_queued_cmd {
    struct ata_port *ap;
    struct ata_device *dev;
    int dma_dir;
};
struct ata_port_operations {
    const struct ata_port_operations *inherits;
    int (*set_mode)(struct ata_link *, struct ata_device **);
    unsigned int (*sff_data_xfer)(struct ata_queued_cmd *, unsigned char *, unsigned int, int);
    int (*cable_detect)(struct ata_port *);
    void (*sff_drain_fifo)(struct ata_queued_cmd *);
    u8 (*sff_check_status)(struct ata_port *);
};
struct ata_host;
struct ata_port {
    struct ata_host *host;
    struct ata_port_operations *ops;
    unsigned long flags;
    unsigned int port_no;
    unsigned int pio_mask;
    struct ata_ioports ioaddr;
    struct ata_link link;
    char pcl_desc[80];
    void *pcl_channel;                  /* the ATA layer's channel (platform.h) */
};
struct ata_host {
    struct device *dev;
    unsigned int n_ports;
    void *private_data;
    struct ata_port *ports[2];
    struct ata_port pcl_ports[2];
    struct list_head pcl_node;          /* the facade's hosts (standby) */
    bool pcl_stop_prepared;             /* all socket units passed the fallible Stop transaction */
};
struct scsi_host_template { const char *name; };
#define ATA_BASE_SHT(drv_name) .name = (drv_name)
#define ATA_PIO_SHT(drv_name) ATA_BASE_SHT(drv_name)

extern const struct ata_port_operations ata_sff_port_ops;
irqreturn_t ata_sff_interrupt(int irq, void *dev_instance);
unsigned int ata_sff_data_xfer32(struct ata_queued_cmd *, unsigned char *, unsigned int, int);
int ata_cable_40wire(struct ata_port *);
int ata_do_set_mode(struct ata_link *, struct ata_device **);
void ata_dev_disable(struct ata_device *);
static inline bool ata_class_enabled(unsigned int class)
{
    return class == ATA_DEV_ATA || class == ATA_DEV_ATAPI || class == ATA_DEV_PMP || class == ATA_DEV_SEMB ||
        class == ATA_DEV_ZAC;
}
static inline bool ata_dev_enabled(const struct ata_device *dev) { return ata_class_enabled(dev->class); }
struct ata_host *ata_host_alloc(struct device *, int max_ports);
void ata_sff_std_ports(struct ata_ioports *);
void ata_port_desc(struct ata_port *, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
int ata_host_activate(struct ata_host *, int irq, irq_handler_t, unsigned long irq_flags,
                      const struct scsi_host_template *);
void ata_host_detach(struct ata_host *);
#define ata_dev_warn(dev, fmt, ...) pcl_printk(KERN_WARNING "ata: " fmt, ##__VA_ARGS__)
#define ata_port_warn(ap, fmt, ...) pcl_printk(KERN_WARNING "ata: " fmt, ##__VA_ARGS__)

/* lib/iomap.c (v6.12): an I/O port cookie is PIO_OFFSET + port */
#define PCL_PIO_OFFSET 0x10000UL
#define PCL_PIO_RESERVED 0x40000UL
void __iomem *pcl_devm_ioport_map(struct device *, unsigned long port, unsigned int nr);
u8 pcl_ata_ioread8(const void __iomem *);
void pcl_ata_iowrite8(u8, void __iomem *);
void pcl_ata_ioread8_rep(const void __iomem *, void *, unsigned long);
void pcl_ata_iowrite8_rep(void __iomem *, const void *, unsigned long);
#define devm_ioport_map pcl_devm_ioport_map
#undef ioread8
#undef iowrite8
#define ioread8 pcl_ata_ioread8
#define iowrite8 pcl_ata_iowrite8
#define ioread8_rep pcl_ata_ioread8_rep
#define iowrite8_rep pcl_ata_iowrite8_rep

/* pccard.c: the ATA ports below the 16-bit functions in standby (Linux's
 * dpm order: a child suspends before, and resumes after, its parent). */
int pcl_ata_suspend_all(void);
int pcl_ata_resume_all(void);
struct pcmcia_socket;
int pcl_ata_prepare_stop(struct pcmcia_socket *);
#endif
