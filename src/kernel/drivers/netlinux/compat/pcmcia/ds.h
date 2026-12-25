/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus round 2: Linux v6.12 include/pcmcia/ds.h (with cistpl.h,
 * device_id.h and the pcmcia_device_id of include/linux/mod_devicetable.h)
 * for the PC Card NIC units compiled in this environment (pcnet_cs.c,
 * 3c589_cs.c; docs/design/pccard-cardbus.md 9). struct pcmcia_device is the
 * upstream record with the fields these drivers use; it is the client side
 * of the PC Card port's bridge (src/kernel/drivers/pcmcia/pccard_client.h):
 * every pcmcia_* function below is the port's unchanged Linux function on
 * the bound device, called through netlinux/pccard.c. Constants are
 * upstream's. */
#ifndef CIUKI_NETLINUX_PCMCIA_DS_H
#define CIUKI_NETLINUX_PCMCIA_DS_H
#include "../../linux.h"

typedef unsigned short u_short;
typedef unsigned int u_int;
typedef unsigned long u_long;
typedef long off_t;                     /* __kernel_off_t */
#ifndef local_irq_save
#define local_irq_save(f) ((f) = irq_save())
#define local_irq_restore(f) irq_restore(f)
#endif
/* include/linux/log2.h */
static inline unsigned long nlc_pcmcia_roundup_pow_of_two(unsigned long n)
{ unsigned long r = 1; while (r < n) r <<= 1; return r; }
#ifndef roundup_pow_of_two
#define roundup_pow_of_two nlc_pcmcia_roundup_pow_of_two
#endif
/* include/linux/ioport.h: the fields of struct resource a PC Card driver
 * uses. The kernel's own struct resource (ciuki/registry.h) is another
 * record: in a unit that includes this header the name is the PC Card's. */
#define resource nlc_pcmcia_resource
struct resource { resource_size_t start, end; const char *name; unsigned long flags; };
#ifndef resource_size
#define resource_size(r) ((r)->end - (r)->start + 1)
#endif

/* include/linux/mod_devicetable.h (v6.12) */
struct pcmcia_device_id {
    u16 match_flags;
    u16 manf_id;
    u16 card_id;
    u8 func_id;
    u8 function;
    u8 device_no;
    u32 prod_id_hash[4];
    const char *prod_id[4];
    unsigned long driver_info;
    char *cisfile;
};
#define PCMCIA_DEV_ID_MATCH_MANF_ID 0x0001
#define PCMCIA_DEV_ID_MATCH_CARD_ID 0x0002
#define PCMCIA_DEV_ID_MATCH_FUNC_ID 0x0004
#define PCMCIA_DEV_ID_MATCH_FUNCTION 0x0008
#define PCMCIA_DEV_ID_MATCH_PROD_ID1 0x0010
#define PCMCIA_DEV_ID_MATCH_PROD_ID2 0x0020
#define PCMCIA_DEV_ID_MATCH_PROD_ID3 0x0040
#define PCMCIA_DEV_ID_MATCH_PROD_ID4 0x0080
#define PCMCIA_DEV_ID_MATCH_DEVICE_NO 0x0100
#define PCMCIA_DEV_ID_MATCH_FAKE_CIS 0x0200
#define PCMCIA_DEV_ID_MATCH_ANONYMOUS 0x0400
#ifndef __KERNEL__
#define __KERNEL__ 1
#define NLC_PCMCIA_KERNEL
#endif
#include "../../../../../../third_party/linux-pcmcia-6.12/include/pcmcia/device_id.h"
#include "../../../../../../third_party/linux-pcmcia-6.12/include/pcmcia/cistpl.h"
#ifdef NLC_PCMCIA_KERNEL
#undef __KERNEL__
#undef NLC_PCMCIA_KERNEL
#endif

enum {
    PCMCIA_IOPORT_0,
    PCMCIA_IOPORT_1,
    PCMCIA_IOMEM_0,
    PCMCIA_IOMEM_1,
    PCMCIA_IOMEM_2,
    PCMCIA_IOMEM_3,
    PCMCIA_NUM_RESOURCES,
};
struct nlc_pccard;
struct pcmcia_device {
    char *devname;
    u8 device_no;
    u8 func;
    unsigned int irq;
    struct resource *resource[PCMCIA_NUM_RESOURCES];
    resource_size_t card_addr;
    unsigned int vpp;
    unsigned int config_flags;
    unsigned int config_base;
    unsigned int config_index;
    unsigned int config_regs;
    unsigned int io_lines;
    u16 suspended:1;
    u16 has_manf_id:1;
    u16 has_card_id:1;
    u16 has_func_id:1;
    u8 func_id;
    u16 manf_id;
    u16 card_id;
    char *prod_id[4];
    struct device dev;
    void *priv;
    unsigned int open;
    /* CiukiOS: the bridge record (netlinux/pccard.c) */
    struct nlc_pccard *pcl_bridge;
    struct resource pcl_resource[PCMCIA_NUM_RESOURCES];
};
struct pcmcia_driver {
    const char *name;
    int (*probe)(struct pcmcia_device *);
    void (*remove)(struct pcmcia_device *);
    int (*suspend)(struct pcmcia_device *);
    int (*resume)(struct pcmcia_device *);
    void *owner;
    const struct pcmcia_device_id *id_table;
};
#define THIS_MODULE ((void *)0)
#define to_pcmcia_dev(n) container_of(n, struct pcmcia_device, dev)

int nlc_pcmcia_loop_config(struct pcmcia_device *, int (*)(struct pcmcia_device *, void *), void *);
struct pcmcia_device *nlc_pcmcia_dev_present(struct pcmcia_device *);
int nlc_pcmcia_read_config_byte(struct pcmcia_device *, off_t, u8 *);
int nlc_pcmcia_write_config_byte(struct pcmcia_device *, off_t, u8);
int nlc_pcmcia_request_io(struct pcmcia_device *);
int nlc_pcmcia_request_irq(struct pcmcia_device *, irqreturn_t (*)(int, void *));
int nlc_pcmcia_enable_device(struct pcmcia_device *);
int nlc_pcmcia_request_window(struct pcmcia_device *, struct resource *, unsigned int);
int nlc_pcmcia_release_window(struct pcmcia_device *, struct resource *);
int nlc_pcmcia_map_mem_page(struct pcmcia_device *, struct resource *, unsigned int);
void nlc_pcmcia_disable_device(struct pcmcia_device *);
size_t nlc_pcmcia_get_tuple(struct pcmcia_device *, cisdata_t, u8 **);
#define pcmcia_loop_config nlc_pcmcia_loop_config
#define pcmcia_dev_present nlc_pcmcia_dev_present
#define pcmcia_read_config_byte nlc_pcmcia_read_config_byte
#define pcmcia_write_config_byte nlc_pcmcia_write_config_byte
#define pcmcia_request_io nlc_pcmcia_request_io
#define pcmcia_request_irq nlc_pcmcia_request_irq
#define pcmcia_enable_device nlc_pcmcia_enable_device
#define pcmcia_request_window nlc_pcmcia_request_window
#define pcmcia_release_window nlc_pcmcia_release_window
#define pcmcia_map_mem_page nlc_pcmcia_map_mem_page
#define pcmcia_disable_device nlc_pcmcia_disable_device
#define pcmcia_get_tuple nlc_pcmcia_get_tuple
/* module_pcmcia_driver (ds.h, module_driver): the unit's driver, which
 * netlinux/pccard.c registers with the port (nlc_pccard_register). */
#define module_pcmcia_driver(d) const struct pcmcia_driver *const NLC_PCCARD_UNIT = &(d)

#define IO_DATA_PATH_WIDTH	0x18
#define IO_DATA_PATH_WIDTH_8	0x00
#define IO_DATA_PATH_WIDTH_16	0x08
#define IO_DATA_PATH_WIDTH_AUTO	0x10
#define WIN_MEMORY_TYPE_CM	0x00
#define WIN_MEMORY_TYPE_AM	0x20
#define WIN_DATA_WIDTH_8	0x00
#define WIN_DATA_WIDTH_16	0x02
#define WIN_ENABLE		0x01
#define WIN_USE_WAIT		0x40
#define WIN_FLAGS_MAP		0x63
#define WIN_FLAGS_REQ		0x1c
#define PRESENT_OPTION		0x001
#define PRESENT_STATUS		0x002
#define PRESENT_PIN_REPLACE	0x004
#define PRESENT_COPY		0x008
#define PRESENT_EXT_STATUS	0x010
#define PRESENT_IOBASE_0	0x020
#define PRESENT_IOBASE_1	0x040
#define PRESENT_IOBASE_2	0x080
#define PRESENT_IOBASE_3	0x100
#define PRESENT_IOSIZE		0x200
#define CONF_ENABLE_IRQ         0x0001
#define CONF_ENABLE_SPKR        0x0002
#define CONF_ENABLE_PULSE_IRQ   0x0004
#define CONF_ENABLE_ESR         0x0008
#define CONF_ENABLE_IOCARD	0x0010
#define CONF_ENABLE_ZVCARD	0x0020
#define CONF_AUTO_CHECK_VCC	0x0100
#define CONF_AUTO_SET_VPP	0x0200
#define CONF_AUTO_AUDIO		0x0400
#define CONF_AUTO_SET_IO	0x0800
#define CONF_AUTO_SET_IOMEM	0x1000
#endif
