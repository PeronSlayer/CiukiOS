/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus round 2: the network side of the PC Card port's client bridge
 * (pccard.h; docs/design/pccard-cardbus.md 9).
 *
 * For each card ds.c binds to pcnet_cs or 3c589_cs, the port calls
 * bridge_probe with the bound device; a struct nlc_pccard holds the
 * driver's struct pcmcia_device and the network layer gets a PC Card
 * interface (net_pccard_add), whose init runs the Linux driver's probe
 * (nlc_pccard_probe: pcnet_probe/tc589_probe configure the card through
 * the pcmcia_* functions below, then register_netdev) and whose start runs
 * its ndo_open, as an ISA unit's (ne.c, 3c509.c) do. A card bound before
 * the network layer started waits until net_init (Linux: the client module
 * loads after the network core) and is attached then. ds.c's remove stops
 * the interface: the driver's remove (pcnet_detach/tc589_detach) runs
 * inside the stop. ds.c's suspend/resume run the driver's own (Linux PM).
 *
 * Every pcmcia_* function is the port's unchanged one on the bound device
 * (pccard_client.c): the driver-visible fields go to the port before the
 * call and come back after it (from_link/to_link). */
#include <ciuki/kpages.h>
#include <ciuki/mm.h>
#include <ciuki/sync.h>
#include "pccard.h"
#include "native.h"

_Static_assert(sizeof(struct pcmcia_device_id) == PCC_DEVICE_ID_SIZE &&
               offsetof(struct pcmcia_device_id, prod_id) == offsetof(struct pcc_device_id_layout, prod_id) &&
               offsetof(struct pcmcia_device_id, cisfile) == offsetof(struct pcc_device_id_layout, cisfile),
               "pcmcia_device_id layout");
static struct kmutex bridge_mutex;
static bool bridge_ready, net_ready;
static struct nlc_pccard *pending;

/* --------------------------------------------------- state <-> the link */
static void to_link(struct nlc_pccard *b)
{
    struct pcmcia_device *x = &b->link;
    const struct pcc_state *s = &b->state;
    for (unsigned i = 0; i < PCMCIA_NUM_RESOURCES; i++) {
        x->resource[i] = &x->pcl_resource[i];
        x->pcl_resource[i].start = s->resource[i].start;
        x->pcl_resource[i].end = s->resource[i].end;
        x->pcl_resource[i].flags = s->resource[i].flags;
    }
    x->card_addr = s->card_addr; x->irq = s->irq; x->vpp = s->vpp;
    x->config_flags = s->config_flags; x->config_base = s->config_base; x->config_index = s->config_index;
    x->config_regs = s->config_regs; x->io_lines = s->io_lines;
    x->func_id = (u8)s->func_id; x->manf_id = (u16)s->manf_id; x->card_id = (u16)s->card_id;
    x->func = (u8)s->func; x->device_no = (u8)s->device_no;
    x->has_manf_id = s->has_manf_id; x->has_card_id = s->has_card_id; x->has_func_id = s->has_func_id;
    x->suspended = s->suspended;
    for (unsigned i = 0; i < 4; i++) x->prod_id[i] = (char *)s->prod_id[i];
    x->devname = (char *)s->devname;
}
static void from_link(struct nlc_pccard *b)
{
    const struct pcmcia_device *x = &b->link;
    struct pcc_state *s = &b->state;
    for (unsigned i = 0; i < PCMCIA_NUM_RESOURCES; i++) {
        const struct resource *r = x->resource[i];
        s->resource[i] = (struct pcc_resource){ (u32)r->start, (u32)r->end, (u32)r->flags };
    }
    s->card_addr = x->card_addr; s->vpp = x->vpp; s->config_flags = x->config_flags;
    s->config_index = x->config_index; s->config_regs = x->config_regs; s->io_lines = x->io_lines;
}
static struct nlc_pccard *bridge(struct pcmcia_device *x) { return x ? x->pcl_bridge : 0; }
static int resource_index(struct nlc_pccard *b, const struct resource *r)
{
    for (unsigned i = 0; i < PCMCIA_NUM_RESOURCES; i++) if (r == b->link.resource[i]) return (int)i;
    return -1;
}

/* ------------------------------------------- the pcmcia_* functions */
struct loop { struct nlc_pccard *b; int (*check)(struct pcmcia_device *, void *); void *priv; };
static int loop_check(struct pcc_state *s, void *data)
{
    struct loop *l = data;
    (void)s;                            /* == &l->b->state */
    to_link(l->b);
    int e = l->check(&l->b->link, l->priv);
    from_link(l->b);
    return e;
}
int nlc_pcmcia_loop_config(struct pcmcia_device *x, int (*check)(struct pcmcia_device *, void *), void *priv)
{
    struct nlc_pccard *b = bridge(x);
    if (!b || !b->dev || !check) return -ENODEV;
    struct loop l = { b, check, priv };
    from_link(b);
    int e = pcc_loop_config(b->dev, &b->state, loop_check, &l);
    to_link(b);
    return e;
}
/* The interface decodes what the window the port assigned covers. */
static void window_assigned(struct nlc_pccard *b)
{
    struct netif *d = b->netif;
    const struct pcc_resource *r = &b->state.resource[PCMCIA_IOPORT_0];
    if (d && r->start && r->end >= r->start) d->base = (u16)r->start;
}
int nlc_pcmcia_request_io(struct pcmcia_device *x)
{
    struct nlc_pccard *b = bridge(x);
    if (!b || !b->dev) return -ENODEV;
    from_link(b);
    int e = pcc_request_io(b->dev, &b->state);
    to_link(b);
    if (!e) window_assigned(b);
    return e;
}
/* ds.h pcmcia_request_irq: request_irq(p_dev->irq, handler, IRQF_SHARED,
 * p_dev->devname, p_dev->priv), released by pcmcia_disable_device. */
int nlc_pcmcia_request_irq(struct pcmcia_device *x, irqreturn_t (*handler)(int, void *))
{
    struct nlc_pccard *b = bridge(x);
    if (!b || !b->dev || !x->irq) return -EINVAL;
    int e = nlc_pccard_request_irq(x->irq, handler, IRQF_SHARED, x->devname, x->priv);
    if (!e) b->irq_requested = true;
    return e;
}
int nlc_pcmcia_enable_device(struct pcmcia_device *x)
{
    struct nlc_pccard *b = bridge(x);
    if (!b || !b->dev) return -ENODEV;
    from_link(b);
    int e = pcc_enable_device(b->dev, &b->state);
    to_link(b);
    return e;
}
void nlc_pcmcia_disable_device(struct pcmcia_device *x)
{
    struct nlc_pccard *b = bridge(x);
    if (!b) return;
    if (b->dev) {
        from_link(b);
        pcc_disable_device(b->dev, &b->state);
        to_link(b);
    }
    if (b->irq_requested) { free_irq(x->irq, x->priv); b->irq_requested = false; }
}
int nlc_pcmcia_request_window(struct pcmcia_device *x, struct resource *r, unsigned int speed)
{
    struct nlc_pccard *b = bridge(x);
    int i = b ? resource_index(b, r) : -1;
    if (i < 0 || !b->dev) return -EINVAL;
    from_link(b);
    int e = pcc_request_window(b->dev, &b->state, (unsigned)i, speed);
    to_link(b);
    return e;
}
int nlc_pcmcia_release_window(struct pcmcia_device *x, struct resource *r)
{
    struct nlc_pccard *b = bridge(x);
    int i = b ? resource_index(b, r) : -1;
    if (i < 0 || !b->dev) return -EINVAL;
    from_link(b);
    int e = pcc_release_window(b->dev, &b->state, (unsigned)i);
    to_link(b);
    return e;
}
int nlc_pcmcia_map_mem_page(struct pcmcia_device *x, struct resource *r, unsigned int offset)
{
    struct nlc_pccard *b = bridge(x);
    int i = b ? resource_index(b, r) : -1;
    if (i < 0 || !b->dev) return -EINVAL;
    from_link(b);
    int e = pcc_map_mem_page(b->dev, &b->state, (unsigned)i, offset);
    to_link(b);
    return e;
}
int nlc_pcmcia_read_config_byte(struct pcmcia_device *x, off_t where, u8 *v)
{
    struct nlc_pccard *b = bridge(x);
    if (!b || !b->dev || where < 0) return -EINVAL;
    from_link(b);
    int e = pcc_read_config_byte(b->dev, &b->state, (unsigned)where, v);
    to_link(b);
    return e;
}
int nlc_pcmcia_write_config_byte(struct pcmcia_device *x, off_t where, u8 v)
{
    struct nlc_pccard *b = bridge(x);
    if (!b || !b->dev || where < 0) return -EINVAL;
    from_link(b);
    int e = pcc_write_config_byte(b->dev, &b->state, (unsigned)where, v);
    to_link(b);
    return e;
}
/* pcmcia_cis.c pcmcia_get_tuple: a kmalloc'd copy the driver kfree()s. */
size_t nlc_pcmcia_get_tuple(struct pcmcia_device *x, cisdata_t code, u8 **buf)
{
    struct nlc_pccard *b = bridge(x);
    *buf = 0;
    if (!b || !b->dev) return 0;
    u8 tuple[256];
    size_t n = pcc_get_tuple(b->dev, code, tuple, sizeof(tuple));
    if (!n) return 0;
    *buf = kmalloc(n, GFP_KERNEL);
    if (!*buf) return 0;
    memcpy(*buf, tuple, n);
    return n;
}
struct pcmcia_device *nlc_pcmcia_dev_present(struct pcmcia_device *x)
{
    struct nlc_pccard *b = bridge(x);
    return b && b->dev && !b->gone && pcc_dev_present(b->dev) ? x : 0;
}

/* ---------------------------------------------------- the interrupt gate */
/* The driver's handler runs (in the worker, as for every unit here) only
 * while the card is there: a removed card reads all ones. */
static irqreturn_t irq_gate(int irq, void *cookie)
{
    struct nlc_linux *c = nlc_linux_active;
    struct nlc_pccard *b = nlc_pccard_of(c);
    if (!b || !b->irq_handler || nlc_pccard_gone(c)) return IRQ_NONE;
    return b->irq_handler(irq, cookie);
}
int nlc_pccard_request_irq(unsigned irq, irqreturn_t (*handler)(int, void *), unsigned flags, const char *name, void *cookie)
{
    struct nlc_pccard *b = nlc_pccard_of(nlc_linux_active);
    if (!b || !handler) return -EINVAL;
    b->irq_handler = handler;
    int e = nlc_linux_request_irq(irq, irq_gate, flags, name, cookie);
    if (e) b->irq_handler = 0;
    return e;
}

/* ------------------------------------------------- memory windows */
void *nlc_pccard_ioremap(unsigned long phys, unsigned long bytes)
{
    struct nlc_pccard *b = nlc_pccard_of(nlc_linux_active);
    if (!b || !bytes || phys > UINT32_MAX - bytes) return 0;
    unsigned slot = 0;
    while (slot < NLC_PCCARD_MAPS && b->maps[slot].virt) slot++;
    if (slot == NLC_PCCARD_MAPS) return 0;
    void *v = pcc_ioremap((u32)phys, (u32)bytes);
    if (v) b->maps[slot].virt = v, b->maps[slot].phys = (u32)phys, b->maps[slot].bytes = (u32)bytes;
    return v;
}
void nlc_pccard_iounmap(volatile void *virt)
{
    struct nlc_pccard *b = nlc_pccard_of(nlc_linux_active);
    for (unsigned i = 0; b && i < NLC_PCCARD_MAPS; i++)
        if (b->maps[i].virt && b->maps[i].virt == (void *)virt) { pcc_iounmap(b->maps[i].virt); b->maps[i].virt = 0; return; }
    nlc_linux_warn(true);
}
static volatile u8 *mapped(const volatile void *p, unsigned width)
{
    struct nlc_pccard *b = nlc_pccard_of(nlc_linux_active);
    const volatile u8 *a = p;
    for (unsigned i = 0; b && i < NLC_PCCARD_MAPS; i++) {
        const u8 *v = b->maps[i].virt;
        if (v && a >= v && (size_t)(a - v) + width <= b->maps[i].bytes) return (volatile u8 *)a;
    }
    return 0;
}
u32 nlc_pccard_mem_read(const volatile void *p, unsigned width)
{
    volatile u8 *a = mapped(p, width);
    if (!a || (width != 1 && width != 2)) { nlc_linux_warn(true); return width == 1 ? 0xffu : 0xffffu; }
    return width == 1 ? *a : *(volatile u16 *)a;
}
void nlc_pccard_mem_write(u32 value, volatile void *p, unsigned width)
{
    volatile u8 *a = mapped(p, width);
    if (!a || (width != 1 && width != 2)) { nlc_linux_warn(true); return; }
    if (width == 1) *a = (u8)value; else *(volatile u16 *)a = (u16)value;
}

/* ------------------------------------------------ the units' port ops */
struct nlc_pccard *nlc_pccard_of(struct nlc_linux *c) { return c && c->owner ? c->owner->pccard : 0; }
bool nlc_pccard_gone(struct nlc_linux *c)
{
    struct nlc_pccard *b = nlc_pccard_of(c);
    if (!b || b->gone || !b->dev) return true;
    if (!pcc_card_detect(b->dev)) b->gone = true;
    return b->gone;
}
int nlc_pccard_probe(struct nlc_linux *c)
{
    struct nlc_pccard *b = nlc_pccard_of(c);
    if (!b || !b->dev) return -ENODEV;
    b->netif = c->owner;
    b->link.dev.context = c;
    int e = (*b->unit->driver)->probe(&b->link);
    b->probed = !e;
    return e;
}
void nlc_pccard_remove(struct nlc_linux *c)
{
    struct nlc_pccard *b = nlc_pccard_of(c);
    if (!b || !b->probed) return;
    (*b->unit->driver)->remove(&b->link);
    b->probed = false;
    for (unsigned i = 0; i < NLC_PCCARD_MAPS; i++)
        if (b->maps[i].virt) { pcc_iounmap(b->maps[i].virt); b->maps[i].virt = 0; }
}

/* ---------------------------------------------- the port's callbacks */
static bool irq_member(unsigned irq, void *cookie) { (void)irq; return netif_irq(cookie); }
static int irq_attach(struct netif *d, bool attach)
{
    struct nlc_pccard *b = d ? d->pccard : 0;
    if (!b || !b->dev) return attach ? -ENODEV : 0;
    if (attach) return pcc_irq_attach(b->dev, irq_member, d, d->owner);
    pcc_irq_detach(b->dev, d);
    return 0;
}
/* the interface's net_io: the port's port I/O and clock */
static u32 io_read(void *cookie, u16 port, unsigned width) { (void)cookie; return pcc_port_read(port, width); }
static void io_write(void *cookie, u16 port, u32 value, unsigned width) { (void)cookie; pcc_port_write(port, width, value); }
static u64 io_now(void *cookie) { (void)cookie; return pcc_now_ms(); }
static void io_sleep(void *cookie, u32 ms) { (void)cookie; pcc_sleep_ms(ms); }
static int io_delay(void *cookie, u32 us) { (void)cookie; pcc_delay_us(us); return 0; }
static const struct net_io pccard_io = { 0, io_read, io_write, io_now, io_sleep, io_delay, 0, 0 };
/* bridge_mutex held */
static int attach(struct nlc_pccard *b)
{
    struct netif *d = 0;
    int e = net_pccard_add(b->unit->netif_driver, &pccard_io, b->state.irq, b, irq_attach, &d);
    if (!e) { b->netif = d; return 0; }
    /* A quarantined interface keeps its record (and this one, which its
     * driver context points into); the port's device is no longer used. */
    if (d && d->pccard == b) { b->netif = d; return e; }
    b->netif = 0;
    return e;
}
static void unlink_pending(struct nlc_pccard *b)
{
    for (struct nlc_pccard **p = &pending; *p; p = &(*p)->next_pending)
        if (*p == b) { *p = b->next_pending; b->next_pending = 0; break; }
    b->pending = false;
}
static void defer(struct nlc_pccard *b)
{
    b->pending = true; b->next_pending = pending; pending = b;
}
static void release(struct nlc_pccard *b) { kpages_free_owner(b, sizeof(*b), MM_NET); }
static int bridge_probe(struct pcc_dev *dev, const struct pcc_state *s)
{
    struct pcc_driver *pd = pcc_driver_of(dev);
    const struct nlc_pccard_unit *u = pd ? container_of(pd, struct nlc_pccard_unit, pcc) : 0;
    if (!u || !s->irq) return -ENODEV;
    struct nlc_pccard *b = kpages_alloc_owner(sizeof(*b), MM_NET);
    if (!b) return -ENOMEM;
    memset(b, 0, sizeof(*b));
    b->dev = dev; b->unit = u; b->state = *s; b->link.pcl_bridge = b;
    to_link(b);
    pcc_set_client(dev, b);
    kmutex_lock(&bridge_mutex);
    int e = 0;
    if (!net_ready) defer(b);
    else {
        e = attach(b);
        if (e == -EAGAIN && !b->netif) { defer(b); e = 0; }
        else if (e) {
            pcc_set_client(dev, 0);
            if (b->netif) b->dev = 0;   /* kept by the quarantined interface */
            else release(b);
        }
    }
    kmutex_unlock(&bridge_mutex);
    return e;
}
static void bridge_remove(struct pcc_dev *dev)
{
    struct nlc_pccard *b = pcc_client(dev);
    if (!b) return;
    kmutex_lock(&bridge_mutex);
    if (b->pending) { unlink_pending(b); pcc_set_client(dev, 0); kmutex_unlock(&bridge_mutex); release(b); return; }
    if (!pcc_card_detect(dev)) b->gone = true;
    struct netif *d = b->netif;
    if (d) net_pccard_remove(d);
    pcc_set_client(dev, 0);
    if (d && d->pccard == b) {
        /* the stop failed: the interface is quarantined and keeps the
         * record; the port's device goes */
        if (d->irq_attached && d->pccard_irq) (void)d->pccard_irq(d, false), d->irq_attached = false;
        b->dev = 0;
        kmutex_unlock(&bridge_mutex);
        return;
    }
    kmutex_unlock(&bridge_mutex);
    release(b);
}
/* ds.c pcmcia_dev_suspend/resume: the driver's own suspend/resume (Linux
 * PM; the network layer masked the interface before, net_power_resume
 * unmasks it after). */
static int bridge_pm(struct pcc_dev *dev, bool resume)
{
    struct nlc_pccard *b = pcc_client(dev);
    if (!b || b->pending || !b->probed || !b->netif || !b->netif->driver_context) return 0;
    const struct pcmcia_driver *drv = *b->unit->driver;
    int (*fn)(struct pcmcia_device *) = resume ? drv->resume : drv->suspend;
    if (!fn) return 0;
    struct nlc_linux *c = b->netif->driver_context;
    int e = nlc_linux_enter(c);
    if (e) return e;
    if (resume) { from_link(b); b->state.suspended = false; to_link(b); }
    e = fn(&b->link);
    nlc_linux_leave(c);
    if (e && resume) netif_quarantine(b->netif, "pccard_resume_failed");
    return e;
}
static int bridge_suspend(struct pcc_dev *dev) { return bridge_pm(dev, false); }
static int bridge_resume(struct pcc_dev *dev) { return bridge_pm(dev, true); }

static struct nlc_pccard_unit units[] = {
    { .pcc = { .probe = bridge_probe, .remove = bridge_remove, .suspend = bridge_suspend, .resume = bridge_resume },
      .driver = &nlc_pccard_pcnet_cs, .netif_driver = &nlc_net_pcnet_cs },
    { .pcc = { .probe = bridge_probe, .remove = bridge_remove, .suspend = bridge_suspend, .resume = bridge_resume },
      .driver = &nlc_pccard_3c589_cs, .netif_driver = &nlc_net_3c589_cs },
};
/* drivers/net/ethernet/8390/Makefile and 3com/Makefile order. */
int nlc_pccard_drivers_register(void)
{
    if (!bridge_ready) { kmutex_init(&bridge_mutex); bridge_ready = true; }
    int first = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(units); i++) {
        struct nlc_pccard_unit *u = &units[i];
        if (u->pcc.port) continue;
        u->pcc.name = (*u->driver)->name;
        u->pcc.id_table = (*u->driver)->id_table;
        int e = pcc_driver_register(&u->pcc);
        if (e && !first) first = e;
    }
    return first;
}
void nlc_pccard_net_ready(void)
{
    if (!bridge_ready) { kmutex_init(&bridge_mutex); bridge_ready = true; }
    kmutex_lock(&bridge_mutex);
    net_ready = true;
    /* Visit each record once: a premature requery during USB/audio resume
     * must retain a still-sleeping card without spinning on the same head. */
    struct nlc_pccard *b = pending;
    while (b) {
        struct nlc_pccard *next = b->next_pending;
        unlink_pending(b);
        struct pcc_dev *dev = b->dev;
        int e = attach(b);
        if (e == -EAGAIN && !b->netif) defer(b);
        else if (e) {
            /* the device stays bound to the port's driver, without an
             * interface (Linux: a probe that failed after binding) */
            pcc_set_client(dev, b->netif ? b : 0);
            if (!b->netif) release(b);
        }
        b = next;
    }
    kmutex_unlock(&bridge_mutex);
}
void nlc_pccard_net_resumed(void)
{
    /* A PM callback does not substitute for net_init's initial admission. */
    if (net_ready) nlc_pccard_net_ready();
}
