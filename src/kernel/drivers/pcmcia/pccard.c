/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus: the CiukiOS PC Card service over the unchanged Linux v6.12
 * PC Card core (docs/design/pccard-cardbus.md 6-8). Platform-neutral: the
 * kernel and the host tests run this file unchanged.
 *   pccard_start      Linux's start order (cs, rsrc_nonstatic, ds, the PCI
 *                     scan and CardBus windows, yenta_socket) and the role
 *                     of pcmciautils' pcmcia-socket-startup for every socket
 *                     (src/startup.c: the config.opts ranges written to
 *                     available_resources_io/mem, then setup_done);
 *   pccard_query      the sockets, their cards and functions, as Windows 98's
 *                     PC Card (PCMCIA) Properties and Device Manager list them;
 *   pccard_stop       Windows 98's "Stop" (the PC Card tray icon): Linux's
 *                     pccardctl eject, the socket attribute card_eject;
 *   events            insertion, removal (and removal without Stop) for the
 *                     tray, the PC Card sounds and the device registry. */
#include <ciuki/abi.h>                   /* first: its records have a member `current` */
#include "pcmcia_linux.h"
#include <pcmcia/ss.h>
#include <pcmcia/cistpl.h>
#include <pcmcia/ds.h>
#include "../../../../third_party/linux-pcmcia-6.12/drivers/pcmcia/cs_internal.h"
#include "pccard.h"

/* pcmciautils-018 config/config.opts, the "include" lines in file order
 * (third_party/linux-pcmcia-6.12/pcmciautils/config.opts; the host tests
 * compare this table with that file). */
static const struct { bool memory; u32 start, end; } config_opts[] = {
    { false, 0x100, 0x3af }, { false, 0x3e0, 0x4ff }, { false, 0x820, 0x8ff }, { false, 0xc00, 0xcf7 },
    { true, 0xc0000, 0xfffff }, { true, 0xa0000000, 0xa0ffffff }, { true, 0x60000000, 0x60ffffff },
    { false, 0xa00, 0xaff },
};
const unsigned pccard_config_opts_count = ARRAY_SIZE(config_opts);
bool pccard_config_opt(unsigned i, bool *memory, uint32_t *start, uint32_t *end)
{
    if (i >= ARRAY_SIZE(config_opts)) return false;
    *memory = config_opts[i].memory; *start = config_opts[i].start; *end = config_opts[i].end;
    return true;
}

struct socket_record {
    struct pcmcia_socket *socket;
    unsigned functions;                 /* functions present (16-bit devices or CardBus PCI functions) */
    unsigned insertions;
    bool stop_requested, stopped, surprise, unsupported, started;
};
static struct socket_record records[CIUKI_PCCARD_SOCKETS];
static volatile uint32_t generation = 1;
static void bump(void) { uint32_t f = pcp_irq_save(); generation++; pcp_irq_restore(f); pcp_wake(); }
uint32_t pccard_generation(void) { return generation; }

static struct socket_record *record_of(struct pcmcia_socket *s)
{
    for (unsigned i = 0; i < ARRAY_SIZE(records); i++) if (records[i].socket == s) return &records[i];
    return 0;
}

/* --------------------------------------------- pcmcia-socket-startup */
/* pcmciautils src/startup.c add_available_resource ("0x%08lx - 0x%08lx")
 * and setup_done ("42"), through the socket's sysfs store functions. */
static int store(struct pcmcia_socket *s, const char *name, const char *text)
{
    struct device_attribute *a = pcl_sysfs_find(&s->dev, name);
    if (!a || !a->store) return -ENOENT;
    ssize_t n = a->store(&s->dev, a, text, strlen(text));
    return n < 0 ? (int)n : 0;
}
static int socket_startup(void *arg)
{
    struct pcmcia_socket *s = arg;
    /* udev runs the tool on the socket's add event, after pccardd added
     * the socket's own attributes (cs.c pccard_sysfs_add_socket). */
    for (unsigned waited = 0; !pcl_sysfs_find(&s->dev, "available_resources_setup_done"); waited += 10) {
        if (waited >= 5000) { dev_warn(&s->dev, "pcmcia-socket-startup: socket attributes missing\n"); return -ENOENT; }
        msleep(10);
    }
    for (unsigned i = 0; i < ARRAY_SIZE(config_opts); i++) {
        char text[40];
        pcl_snprintf(text, sizeof(text), "0x%08lx - 0x%08lx", (unsigned long)config_opts[i].start,
                     (unsigned long)config_opts[i].end);
        int e = store(s, config_opts[i].memory ? "available_resources_mem" : "available_resources_io", text);
        if (e) dev_info(&s->dev, "pcmcia-socket-startup: %s %s: %d\n", config_opts[i].memory ? "memory" : "port", text, e);
    }
    return store(s, "available_resources_setup_done", "42");
}
static int socket_add(struct device *dev)
{
    struct pcmcia_socket *s = dev_get_drvdata(dev);
    struct socket_record *r = record_of(0);
    if (r) { *r = (struct socket_record){ .socket = s }; }
    struct task_struct *t = kthread_run(socket_startup, s, "pcmcia-socket-startup");
    if (IS_ERR(t)) dev_warn(dev, "pcmcia-socket-startup could not run\n");
    bump();
    return 0;
}
static void socket_remove(struct device *dev)
{
    struct socket_record *r = record_of(dev_get_drvdata(dev));
    if (r) r->socket = 0;
    bump();
}
static struct class_interface startup_interface = {
    .class = &pcmcia_socket_class, .add_dev = socket_add, .remove_dev = socket_remove,
};

/* ------------------------------------------------------------- events */
static void card_counted(struct pcmcia_socket *s, bool added)
{
    struct socket_record *r = record_of(s);
    if (!r) return;
    if (added) {
        if (!r->functions++) { r->insertions++; r->stopped = r->surprise = r->unsupported = false; }
    } else if (r->functions) {
        if (!--r->functions) {
            if (r->stop_requested) { r->stopped = true; r->stop_requested = false; }
            else r->surprise = true;
        }
    }
    bump();
}
/* Every device the driver core adds or removes (linux_core.c): the 16-bit
 * functions of ds.c's pcmcia bus are counted per socket. */
void pccard_device_event(struct device *dev, bool added)
{
    if (dev->bus != &pcmcia_bus_type) return;
    struct pcmcia_device *p = container_of(dev, struct pcmcia_device, dev);
    card_counted(p->socket, added);
    if (added) {
        /* pcmciautils udev/rules-base: "the weak matching by func_id is
         * only allowed _after_ modprobe returns" -> ATTR{allow_func_id_match}
         * ="1". CiukiOS's drivers are built in and were offered the device
         * by device_add already (the strong matches); the store requeries
         * the socket so the func_id matches bind next. */
        struct device_attribute *a = pcl_sysfs_find(dev, "allow_func_id_match");
        if (a && a->store) a->store(dev, a, "1", 1);
    }
    if (added) pcp_card_added(p); else pcp_card_removed(p);
}
/* CardBus functions (pci_core.c pci_bus_add_devices / remove). */
void pccard_pci_event(struct pci_dev *dev, bool added)
{
    struct pcmcia_socket *s;
    down_read(&pcmcia_socket_list_rwsem);
    list_for_each_entry(s, &pcmcia_socket_list, socket_list)
        if (s->cb_dev && s->cb_dev->subordinate == dev->bus) { card_counted(s, added); break; }
    up_read(&pcmcia_socket_list_rwsem);
}

/* --------------------------------------------------------------- start */
int pcl_initcall_yenta_socket(void);
int pccard_start(void)
{
    static bool started;
    if (started) return 0;
    started = true;
    int e = pcmcia_core_start();
    if (e) return e;
    int bridges = pcl_pci_enumerate();
    if (bridges <= 0) return bridges;
    class_interface_register(&startup_interface);
    e = pccard_drivers_register();
    if (e) pcl_printk(KERN_WARNING "pccard: 16-bit drivers: %d\n", e);
    e = pcl_initcall_yenta_socket();
    return e ? e : bridges;
}

/* --------------------------------------------------------------- query */
static void copy_text(char *d, size_t n, const char *s)
{
    size_t i = 0;
    for (; s && s[i] && i + 1 < n; i++) d[i] = isprint((unsigned char)s[i]) ? s[i] : '?';
    d[i] = 0;
}
static const char *family(const struct pci_dev *d)
{
    switch (d->vendor) {
    case PCI_VENDOR_ID_TI: return "Texas Instruments";
    case PCI_VENDOR_ID_RICOH: return "Ricoh";
    case PCI_VENDOR_ID_O2: return "O2Micro";
    case PCI_VENDOR_ID_ENE: return "ENE";
    case PCI_VENDOR_ID_TOSHIBA: return "Toshiba ToPIC";
    default: return "Yenta";
    }
}
static void pci_function(struct ciuki_pccard_function *f, struct pci_dev *d)
{
    f->number = d->devfn; f->flags = CIUKI_PCCARD_FN_CARDBUS;
    f->manf_id = d->vendor; f->card_id = d->device; f->func_id = d->class; f->irq = d->irq;
    unsigned io = 0, mem = 0;
    for (int i = 0; i < PCI_STD_NUM_BARS; i++) {
        struct resource *r = &d->resource[i];
        if (!r->parent) continue;
        if ((r->flags & IORESOURCE_IO) && io < 2) { f->io_start[io] = r->start; f->io_end[io++] = r->end; }
        else if ((r->flags & IORESOURCE_MEM) && mem < 4) { f->mem_start[mem] = r->start; f->mem_end[mem++] = r->end; }
    }
    const char *driver = pcp_pci_driver_name(d);
    if (driver && *driver) { f->flags |= CIUKI_PCCARD_FN_BOUND | CIUKI_PCCARD_FN_CONFIGURED; copy_text(f->driver, sizeof(f->driver), driver); }
    pcl_snprintf(f->product, sizeof(f->product), "CardBus %04x:%04x", d->vendor, d->device);
}
static void card_function(struct ciuki_pccard_function *f, struct pcmcia_device *p)
{
    f->number = p->func;
    f->manf_id = p->has_manf_id ? p->manf_id : 0; f->card_id = p->has_card_id ? p->card_id : 0;
    f->func_id = p->has_func_id ? p->func_id : 0xff;
    f->irq = p->_irq ? p->irq : 0;
    for (unsigned i = 0; i < 2; i++) {
        struct resource *r = p->resource[PCMCIA_IOPORT_0 + i];
        if (r && r->parent) { f->io_start[i] = r->start; f->io_end[i] = r->end; }
    }
    for (unsigned i = 0; i < 4; i++) {
        struct resource *r = p->resource[PCMCIA_IOMEM_0 + i];
        if (r && r->parent) { f->mem_start[i] = r->start; f->mem_end[i] = r->end; }
    }
    char product[64] = "";
    for (unsigned i = 0; i < 2 && p->prod_id[i]; i++) {
        size_t n = strlen(product);
        pcl_snprintf(product + n, sizeof(product) - n, "%s%s", n ? " " : "", p->prod_id[i]);
    }
    copy_text(f->product, sizeof(f->product), product[0] ? product : "PC Card");
    if (p->dev.driver) { f->flags |= CIUKI_PCCARD_FN_BOUND; copy_text(f->driver, sizeof(f->driver), p->dev.driver->name); }
    if (p->_locked) f->flags |= CIUKI_PCCARD_FN_CONFIGURED;
}
static void socket_info(struct ciuki_pccard_socket *o, struct pcmcia_socket *s, struct socket_record *r)
{
    memset(o, 0, sizeof(*o));
    o->number = s->sock;
    struct pci_dev *b = s->cb_dev;
    if (b) {
        o->bus = b->bus->number; o->devfn = b->devfn; o->vendor = b->vendor; o->device = b->device;
        o->sub_vendor = b->subsystem_vendor; o->sub_device = b->subsystem_device;
        o->card_bus = b->subordinate ? b->subordinate->number : 0;
        copy_text(o->controller, sizeof(o->controller), family(b));
    }
    o->irq = s->pci_irq;
    if (!s->pci_irq) o->flags |= CIUKI_PCCARD_POLLED;
    if (s->state & SOCKET_PRESENT) o->flags |= CIUKI_PCCARD_PRESENT;
    if (s->state & SOCKET_CARDBUS) o->flags |= CIUKI_PCCARD_CARDBUS;
    if (s->state & SOCKET_SUSPEND) o->flags |= CIUKI_PCCARD_SUSPENDED;
    if (s->socket.Vcc) o->flags |= CIUKI_PCCARD_POWERED;
    o->vcc = s->socket.Vcc; o->vpp = s->socket.Vpp;
    if (r) {
        o->insertions = r->insertions;
        unsigned status = 0;
        if (r->stopped || r->surprise || r->unsupported) {
            /* A stopped card stays reported until it leaves the socket;
             * yenta_get_status only reads the socket's state registers. */
            s->ops->get_status(s, &status);
            if (!(status & SS_DETECT)) r->stopped = r->unsupported = false;
        }
        if (r->stopped) o->flags |= CIUKI_PCCARD_STOPPED;
        if (r->surprise) o->flags |= CIUKI_PCCARD_SURPRISE;
        if (r->unsupported) o->flags |= CIUKI_PCCARD_UNSUPPORTED;
    }
    unsigned n = 0;
    if ((s->state & SOCKET_CARDBUS) && b && b->subordinate) {
        struct pci_dev *d;
        list_for_each_entry(d, &b->subordinate->devices, bus_list)
            if (n < CIUKI_PCCARD_FUNCTIONS) pci_function(&o->functions[n++], d);
    } else {
        mutex_lock(&s->ops_mutex);
        struct pcmcia_device *p;
        list_for_each_entry(p, &s->devices_list, socket_device_list)
            if (n < CIUKI_PCCARD_FUNCTIONS) card_function(&o->functions[n++], p);
        mutex_unlock(&s->ops_mutex);
    }
    o->function_count = n;
}
int pccard_query(struct ciuki_pccard_info *out)
{
    memset(out, 0, sizeof(*out));
    out->version = CIUKI_PCCARD_VERSION; out->size = sizeof(*out);
    out->generation = generation;
    struct pcmcia_socket *s;
    down_read(&pcmcia_socket_list_rwsem);
    list_for_each_entry(s, &pcmcia_socket_list, socket_list) {
        if (out->socket_count == CIUKI_PCCARD_SOCKETS) break;
        socket_info(&out->sockets[out->socket_count++], s, record_of(s));
    }
    up_read(&pcmcia_socket_list_rwsem);
    return 0;
}

/* ---------------------------------------------------------------- stop */
struct stop_wait { struct pcmcia_socket *s; };
static bool card_gone(void *arg)
{
    struct pcmcia_socket *s = ((struct stop_wait *)arg)->s;
    return !(s->state & (SOCKET_PRESENT | SOCKET_INUSE));
}
int pccard_stop(unsigned number)
{
    struct pcmcia_socket *s = pcmcia_get_socket_by_nr(number);
    struct socket_record *r = s ? record_of(s) : 0;
    if (!s || !r) return -ENODEV;
    if (!(s->state & SOCKET_PRESENT)) return r->stopped ? -EALREADY : -ENODEV;
    r->stop_requested = true;
    int e = store(s, "card_eject", "1");
    if (e) { r->stop_requested = false; return e; }
    struct stop_wait w = { s };
    if (!pcp_wait(card_gone, &w, pcp_jiffies() + CIUKI_PCCARD_STOP_MS)) return -ETIMEDOUT;
    /* A card whose functions never appeared (no driver, failed setup)
     * leaves without a function event: it is stopped all the same. */
    if (r->stop_requested) { r->stop_requested = false; r->stopped = true; bump(); }
    return 0;
}
