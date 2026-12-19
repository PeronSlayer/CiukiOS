/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus host tests: what the test needs to see inside the Linux units
 * (compiled under the port's compat layer, like the units). The 16-bit test
 * driver uses the PCMCIA client API exactly as Linux's pcnet_cs and
 * serial_cs do (pcmcia_loop_config with CONF_AUTO_SET_IO, pcmcia_request_io,
 * pcmcia_request_irq, pcmcia_enable_device; pcmcia_disable_device at
 * remove), so resource assignment, configuration and removal while in use
 * go through the unchanged pcmcia_resource.c and ds.c. */
#include "../../../src/kernel/drivers/pcmcia/pcmcia_linux.h"
#include <pcmcia/ss.h>
#include <pcmcia/cistpl.h>
#include <pcmcia/ds.h>
#include <pcmcia/cisreg.h>
#include "../../../third_party/linux-pcmcia-6.12/drivers/pcmcia/cs_internal.h"
#include "probe.h"

void tprobe_pci(struct pci_dev *d, unsigned *bus, unsigned *devfn, unsigned *vendor, unsigned *device, unsigned *irq,
                unsigned *class_code)
{
    *bus = d->bus->number; *devfn = d->devfn; *vendor = d->vendor; *device = d->device; *irq = d->irq;
    *class_code = d->class;
}
static struct pcmcia_socket *socket_nr(unsigned n) { return pcmcia_get_socket_by_nr(n); }
static struct pcmcia_socket *fault_socket;
static struct pccard_operations *original_ops,fault_ops;
static bool fault_active,fault_disabled;
static int fail_mem_map(struct pcmcia_socket *s,struct pccard_mem_map *map)
{
    if(map->map && ((map->flags&MAP_ACTIVE)?fault_active:fault_disabled)) return -EIO;
    return original_ops->set_mem_map(s,map);
}
bool tprobe_mem_fail(unsigned n,bool active,bool disabled)
{
    struct pcmcia_socket *s=socket_nr(n);
    if(!s || (fault_socket && fault_socket!=s)) return false;
    if(!active && !disabled) {
        if(fault_socket) s->ops=original_ops;
        fault_socket=0;return true;
    }
    if(!fault_socket) { fault_socket=s;original_ops=s->ops;fault_ops=*s->ops;fault_ops.set_mem_map=fail_mem_map;s->ops=&fault_ops; }
    fault_active=active;fault_disabled=disabled;return true;
}
static struct pcmcia_socket *configuration_fault_socket;
static struct pccard_operations *configuration_original_ops,configuration_fault_ops;
static bool configuration_socket_fail,configuration_io_fail;
static int fail_configuration_socket(struct pcmcia_socket *s,socket_state_t *state)
{ return configuration_socket_fail?-EIO:configuration_original_ops->set_socket(s,state); }
static int fail_configuration_io(struct pcmcia_socket *s,struct pccard_io_map *map)
{ return configuration_io_fail && !(map->flags&MAP_ACTIVE)?-EIO:configuration_original_ops->set_io_map(s,map); }
bool tprobe_configuration_fail(unsigned n,bool socket_fail,bool io_fail)
{
    struct pcmcia_socket *s=socket_nr(n);
    if(!s || (configuration_fault_socket && configuration_fault_socket!=s)) return false;
    if(!socket_fail && !io_fail) {
        if(configuration_fault_socket) s->ops=configuration_original_ops;
        configuration_fault_socket=NULL;return true;
    }
    if(!configuration_fault_socket) {
        configuration_fault_socket=s;configuration_original_ops=s->ops;configuration_fault_ops=*s->ops;
        configuration_fault_ops.set_socket=fail_configuration_socket;configuration_fault_ops.set_io_map=fail_configuration_io;
        s->ops=&configuration_fault_ops;
    }
    configuration_socket_fail=socket_fail;configuration_io_fail=io_fail;return true;
}
unsigned tprobe_socket_count(void)
{
    unsigned n = 0;
    struct pcmcia_socket *s;
    list_for_each_entry(s, &pcmcia_socket_list, socket_list) n++;
    return n;
}
bool tprobe_socket(unsigned n, struct tprobe_socket *o)
{
    struct pcmcia_socket *s = socket_nr(n);
    if (!s) return false;
    memset(o, 0, sizeof(*o));
    o->state = s->state; o->setup_done = s->resource_setup_done; o->pci_irq = s->pci_irq;
    o->irq_mask = s->irq_mask; o->features = s->features; o->vcc = s->socket.Vcc; o->vpp = s->socket.Vpp;
    o->bus = s->cb_dev->bus->number; o->devfn = s->cb_dev->devfn;
    o->card_bus = s->cb_dev->subordinate ? s->cb_dev->subordinate->number : 0;
    o->card_sub = s->cb_dev->subordinate ? (unsigned)s->cb_dev->subordinate->busn_res.end : 0;
    o->functions = s->functions;
    for (int i = 0; i < 4; i++) {
        struct resource *r = &s->cb_dev->resource[PCI_BRIDGE_RESOURCES + i];
        o->win_start[i] = r->start; o->win_end[i] = r->end; o->win_flags[i] = r->flags;
    }
    o->bar0 = s->cb_dev->resource[0].start;
    struct pcmcia_device *p;
    unsigned k = 0;
    mutex_lock(&s->ops_mutex);
    list_for_each_entry(p, &s->devices_list, socket_device_list) k++;
    mutex_unlock(&s->ops_mutex);
    o->devices = k;
    return true;
}
int tprobe_sysfs(unsigned n, const char *name, char *buf, size_t size)
{
    struct pcmcia_socket *s = socket_nr(n);
    if (!s) return -ENODEV;
    struct device_attribute *a = pcl_sysfs_find(&s->dev, name);
    if (!a || !a->show) return -ENOENT;
    char *page = pcl_kmalloc(PAGE_SIZE, GFP_KERNEL);
    ssize_t r = a->show(&s->dev, a, page);
    if (r >= 0) { size_t c = (size_t)r < size - 1 ? (size_t)r : size - 1; memcpy(buf, page, c); buf[c] = 0; }
    pcl_kfree(page);
    return r < 0 ? (int)r : 0;
}
bool tprobe_device(unsigned n, unsigned index, struct tprobe_device *o)
{
    struct pcmcia_socket *s = socket_nr(n);
    if (!s) return false;
    struct pcmcia_device *p;
    unsigned k = 0;
    bool found = false;
    mutex_lock(&s->ops_mutex);
    list_for_each_entry(p, &s->devices_list, socket_device_list) {
        if (k++ != index) continue;
        memset(o, 0, sizeof(*o));
        o->func = p->func; o->device_no = p->device_no; o->func_id = p->has_func_id ? p->func_id : 0xff;
        o->manf_id = p->has_manf_id ? p->manf_id : 0; o->card_id = p->has_card_id ? p->card_id : 0;
        o->has_manf = p->has_manf_id;
        for (int i = 0; i < 4; i++) pcl_snprintf(o->prod[i], sizeof(o->prod[i]), "%s", p->prod_id[i] ? p->prod_id[i] : "");
        o->config_base = p->config_base; o->config_index = p->config_index;
        o->irq = p->irq; o->bound = p->dev.driver != NULL; o->locked = p->_locked;
        for (int i = 0; i < 2; i++) if (p->resource[i] && p->resource[i]->parent) {
            o->io_start[i] = p->resource[i]->start; o->io_end[i] = p->resource[i]->end;
        }
        found = true;
    }
    mutex_unlock(&s->ops_mutex);
    return found;
}

/* ------------------------------------------------- the 16-bit test driver */
struct tdrv { unsigned base, irq_calls, probes, removes; bool enabled; struct pcmcia_device *p; };
static struct tdrv tdrv[8];
struct tprobe_driver_stats tprobe_driver;
static irqreturn_t test_irq(int irq, void *dev_id)
{
    struct tdrv *t = dev_id;
    t->irq_calls++;
    tprobe_driver.irq_calls++;
    /* An NE2000's ISR at base + 7: bit 0 pending; writing it back acks. */
    u8 isr = inb(t->base + 7);
    if (isr == 0xff || !(isr & 1)) return IRQ_NONE;
    outb(1, t->base + 7);
    return IRQ_HANDLED;
}
/* drivers/net/ethernet/8390/pcnet_cs.c try_io_port (v6.12): one window
 * of the card's size, or two 16-port windows; with no fixed base, the
 * addresses j ^ 0x300 are tried (io_lines 16) until pcmcia_request_io
 * succeeds; a fixed base is requested as it is (serial_cs). */
static int test_config_check(struct pcmcia_device *link, void *priv)
{
    int j, ret = -ENODEV;
    if (!link->resource[0]->end) return -ENODEV;
    link->resource[0]->flags &= ~IO_DATA_PATH_WIDTH;
    link->resource[1]->flags &= ~IO_DATA_PATH_WIDTH;
    if (!link->resource[1]->end) link->resource[0]->flags |= IO_DATA_PATH_WIDTH_AUTO;
    else { link->resource[0]->flags |= IO_DATA_PATH_WIDTH_8; link->resource[1]->flags |= IO_DATA_PATH_WIDTH_16; }
    if (link->resource[0]->start == 0) {
        resource_size_t first = link->resource[0]->end;
        for (j = 0; j < 0x400; j += 0x20) {
            link->resource[0]->start = j ^ 0x300;
            if (link->resource[1]->end) link->resource[1]->start = (j ^ 0x300) + first;
            link->io_lines = 16;
            ret = pcmcia_request_io(link);
            if (ret == 0) return ret;
        }
        return ret;
    }
    return pcmcia_request_io(link);
}
static int test_probe(struct pcmcia_device *p)
{
    struct tdrv *t = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(tdrv); i++) if (!tdrv[i].p) { t = &tdrv[i]; break; }
    if (!t) return -ENOMEM;
    memset(t, 0, sizeof(*t));
    t->p = p; t->probes++;
    tprobe_driver.probes++;
    p->priv = t;
    p->config_flags |= CONF_ENABLE_IRQ | CONF_AUTO_SET_IO;
    if (pcmcia_loop_config(p, test_config_check, NULL)) { t->p = 0; tprobe_driver.config_failures++; return -ENODEV; }
    t->base = p->resource[0]->start;
    tprobe_driver.last_base = t->base; tprobe_driver.last_end = p->resource[0]->end;
    if (pcmcia_request_irq(p, test_irq)) { pcmcia_disable_device(p); t->p = 0; tprobe_driver.irq_failures++; return -ENODEV; }
    tprobe_driver.last_irq = p->irq;
    if (pcmcia_enable_device(p)) { pcmcia_disable_device(p); t->p = 0; tprobe_driver.enable_failures++; return -ENODEV; }
    t->enabled = true;
    tprobe_driver.enabled++;
    tprobe_driver.last_index = p->config_index;
    return 0;
}
static void test_remove(struct pcmcia_device *p)
{
    struct tdrv *t = p->priv;
    tprobe_driver.removes++;
    if (t) { t->removes++; t->p = 0; }
    pcmcia_disable_device(p);
}
static struct pcmcia_device_id test_ids[10];
static struct pcmcia_driver test_driver = {
    .name = "pcmcia-test", .probe = test_probe, .remove = test_remove, .id_table = test_ids,
};
/* func_id network adapter and serial port, as pcnet_cs and serial_cs have
 * (PCMCIA_DEVICE_FUNC_ID), and one replacement-CIS entry for a card whose
 * own CIS names it "BROKEN" "NE2000" (PCMCIA_DEVICE_CIS_PROD_ID12, the
 * form pcnet_cs uses for its replacement CIS files). */
int tprobe_register_driver(void)
{
    static const char *v1 = "BROKEN", *v2 = "NE2000";
    test_ids[0] = (struct pcmcia_device_id){ .match_flags = PCMCIA_DEV_ID_MATCH_PROD_ID1 | PCMCIA_DEV_ID_MATCH_PROD_ID2 |
        PCMCIA_DEV_ID_MATCH_FAKE_CIS, .prod_id = { v1, v2, NULL, NULL },
        .prod_id_hash = { crc32(0, v1, strlen(v1)), crc32(0, v2, strlen(v2)), 0, 0 }, .cisfile = "cis/NE2K.cis" };
    test_ids[1] = (struct pcmcia_device_id){ .match_flags = PCMCIA_DEV_ID_MATCH_FUNC_ID, .func_id = 6 };
    test_ids[2] = (struct pcmcia_device_id){ .match_flags = PCMCIA_DEV_ID_MATCH_FUNC_ID, .func_id = 2 };
    /* multifunction and pseudo-multifunction cards bind by manufacturer and
     * card, as serial_cs and pcnet_cs list them (PCMCIA_DEVICE_MANF_CARD) */
    static const unsigned short mc[][2] = { { 0x0101, 0x0035 }, { 0x0101, 0x0556 }, { 0x0175, 0x0000 }, { 0x0143, 0xc0ab } };
    for (unsigned i = 0; i < ARRAY_SIZE(mc); i++)
        test_ids[3 + i] = (struct pcmcia_device_id){ .match_flags = PCMCIA_DEV_ID_MATCH_MANF_ID | PCMCIA_DEV_ID_MATCH_CARD_ID,
                                                     .manf_id = mc[i][0], .card_id = mc[i][1] };
    return pcmcia_register_driver(&test_driver);
}
unsigned tprobe_crc32(const char *s) { return crc32(0, s, strlen(s)); }
/* For wait conditions (they run in the scheduler and may not lock). */
unsigned tprobe_state(unsigned n)
{
    struct pcmcia_socket *s = socket_nr(n);
    return s ? s->state : 0;
}
bool tprobe_shutdown_waiting(unsigned n)
{
    struct pcmcia_socket *s = socket_nr(n);
    return s && mutex_is_locked(&s->skt_mutex) && mutex_is_locked(&s->ops_mutex) &&
        (s->state & SOCKET_PRESENT) && !(s->state & SOCKET_CARDBUS);
}
