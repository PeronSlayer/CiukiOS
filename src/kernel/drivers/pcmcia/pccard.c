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
 *                     tray, the PC Card sounds and the device registry;
 *   pccard_suspend,   round 2: Linux's PM core phases (drivers/base/power/
 *   pccard_resume_*   main.c dpm_suspend/dpm_suspend_noirq, dpm_resume_noirq/
 *                     dpm_resume/dpm_complete) over the port's devices in
 *                     dpm_list order, wired into the CiukiOS standby path. */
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
    unsigned insertions, surprises;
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
    /* Round 2: Windows 98's Global Settings. With Automatic selection off
     * the configured window is the only memory range written (config.opts'
     * port ranges stay); rsrc_nonstatic probes it as any other range. */
    u32 manual_start = 0, manual_end = 0;
    bool manual = pcp_memory_window(&manual_start, &manual_end);
    for (unsigned i = 0; i < ARRAY_SIZE(config_opts) + (manual ? 1 : 0); i++) {
        char text[40];
        bool memory = i < ARRAY_SIZE(config_opts) ? config_opts[i].memory : true;
        unsigned long start = i < ARRAY_SIZE(config_opts) ? config_opts[i].start : manual_start;
        unsigned long end = i < ARRAY_SIZE(config_opts) ? config_opts[i].end : manual_end;
        if (manual && memory && i < ARRAY_SIZE(config_opts)) continue;
        pcl_snprintf(text, sizeof(text), "0x%08lx - 0x%08lx", start, end);
        int e = store(s, memory ? "available_resources_mem" : "available_resources_io", text);
        if (e) dev_info(&s->dev, "pcmcia-socket-startup: %s %s: %d\n", memory ? "memory" : "port", text, e);
    }
    if (manual) dev_info(&s->dev, "pcmcia-socket-startup: memory window 0x%08lx-0x%08lx (Global Settings)\n",
                         (unsigned long)manual_start, (unsigned long)manual_end);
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
static void card_counted(struct pcmcia_socket *s, bool added, bool resume_rebind)
{
    struct socket_record *r = record_of(s);
    if (!r) return;
    if (added) {
        if (!r->functions++) { r->insertions++; r->stopped = r->surprise = r->unsupported = false; }
    } else if (r->functions) {
        if (!--r->functions) {
            if (r->stop_requested) { r->stopped = true; r->stop_requested = false; }
            else if (!resume_rebind) { r->surprise = true; r->surprises++; }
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
    card_counted(p->socket, added, false);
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
        if (s->cb_dev && s->cb_dev->subordinate == dev->bus) { card_counted(s, added, dev->pcl_resume_rebind); break; }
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
static void pci_function(struct ciuki_pccard_function *f, struct pci_dev *d, unsigned card_bus)
{
    f->number = d->devfn | (d->bus->number != card_bus ? (u32)d->bus->number << 8 : 0);
    f->flags = CIUKI_PCCARD_FN_CARDBUS;
    f->manf_id = d->vendor; f->card_id = d->device; f->func_id = d->class; f->irq = d->irq;
    pcl_snprintf(f->product, sizeof(f->product), "CardBus %04x:%04x", d->vendor, d->device);
    if (d->pcl_unconfigured) { f->flags |= CIUKI_PCCARD_FN_RESOURCE_FAILED; return; }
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
/* The card's functions, and (round 2) those behind a bridge on the card. */
static void pci_functions(struct ciuki_pccard_socket *o, unsigned *n, struct pci_bus *bus, unsigned card_bus, unsigned depth)
{
    struct pci_dev *d;
    list_for_each_entry(d, &bus->devices, bus_list) {
        if (*n < CIUKI_PCCARD_FUNCTIONS) pci_function(&o->functions[(*n)++], d, card_bus);
        if (d->subordinate && depth < 4) pci_functions(o, n, d->subordinate, card_bus, depth + 1);
    }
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
        o->insertions = r->insertions; o->surprises = r->surprises;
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
        pci_functions(o, &n, b->subordinate, b->subordinate->number, 0);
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
    u32 start, end;
    if (pcp_memory_window(&start, &end)) {
        out->flags |= CIUKI_PCCARD_INFO_MEMORY_MANUAL; out->memory_start = start; out->memory_end = end;
    }
    struct pcmcia_socket *s;
    down_read(&pcmcia_socket_list_rwsem);
    list_for_each_entry(s, &pcmcia_socket_list, socket_list) {
        /* automatic: the window cistpl.c set_cis_map took for the CIS */
        if (!out->memory_end && s->cis_mem.res) { out->memory_start = s->cis_mem.res->start; out->memory_end = s->cis_mem.res->end; }
        if (out->socket_count == CIUKI_PCCARD_SOCKETS) continue;
        socket_info(&out->sockets[out->socket_count++], s, record_of(s));
    }
    up_read(&pcmcia_socket_list_rwsem);
    return 0;
}

/* ---------------------------------------------------------------- stop */
struct stop_wait { struct pcmcia_socket *s; };
int pcl_ata_prepare_stop(struct pcmcia_socket *) __attribute__((weak));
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
    /* Serialize with pccardd and PM. No client or socket teardown is
     * committed until storage accepts removal (open files/cwd may veto). */
    mutex_lock(&s->skt_mutex);
    if (!(s->state & SOCKET_PRESENT)) {
        mutex_unlock(&s->skt_mutex);
        return r->stopped ? -EALREADY : -ENODEV;
    }
    if ((s->state & SOCKET_SUSPEND) || r->stop_requested) { mutex_unlock(&s->skt_mutex); return -EBUSY; }
    struct device_attribute *a = pcl_sysfs_find(&s->dev, "card_eject");
    if (!a || !a->store) { mutex_unlock(&s->skt_mutex); return -ENOENT; }
    int e = pcl_ata_prepare_stop ? pcl_ata_prepare_stop(s) : 0;
    if (e) { mutex_unlock(&s->skt_mutex); return e; }
    r->stop_requested = true;
    /* Windows 98 orderly Stop: drivers first, power second. Linux v6.12
     * cs.c socket_shutdown calls cb_free AFTER yenta powered off; use
     * cardbus.c's unchanged removal path here while registers still exist.
     * The queued shutdown's second cb_free sees an empty bus. */
    if (s->state & SOCKET_CARDBUS) cb_free(s);
    e = store(s, "card_eject", "1");
    mutex_unlock(&s->skt_mutex);
    if (e) { r->stop_requested = false; return e; }
    struct stop_wait w = { s };
    if (!pcp_wait(card_gone, &w, pcp_jiffies() + CIUKI_PCCARD_STOP_MS)) return -ETIMEDOUT;
    /* A card whose functions never appeared (no driver, failed setup)
     * leaves without a function event: it is stopped all the same. */
    if (r->stop_requested) { r->stop_requested = false; r->stopped = true; bump(); }
    return 0;
}

/* ------------------------------------------------- suspend and resume */
/* Round 2. Linux's PM core runs every device's callbacks phase by phase,
 * children before parents on the way down and parents first on the way
 * back (drivers/base/power/main.c: dpm_list in registration order). The
 * port's devices, parent first: each yenta bridge (pci_dev, yenta_pm_ops:
 * suspend_noirq/resume_noirq; the PCI core's pci_pm_suspend_noirq /
 * pci_pm_resume_noirq save and restore its header around them), its socket
 * (pcmcia_socket_class pm: suspend_noirq socket_suspend, resume_noirq
 * socket_early_resume, resume socket_late_resume, complete
 * socket_complete_resume), then the 16-bit card functions (pcmcia_bus_type
 * pm: suspend pcmcia_dev_suspend, resume pcmcia_dev_resume) and the
 * CardBus functions, whose drivers are CiukiOS's own (the network layer
 * suspends and resumes them in its own stage) but whose headers the PCI
 * core saves at suspend_noirq and restores at resume_noirq, after the
 * socket powered the card again (pci_pm_suspend_noirq/pci_pm_resume_noirq:
 * pci_save_state/pci_restore_state). CiukiOS's standby stages run in task
 * context with interrupts on, as Linux's do ("noirq" means the devices'
 * interrupt handlers are off, kernel/irq/pm.c, not the CPU's interrupts). */
static bool suspended;
static void cardbus_functions(struct pci_bus *bus, void (*fn)(struct pci_dev *), bool parents_first)
{
    struct pci_dev *d;
    if (parents_first) {
        list_for_each_entry(d, &bus->devices, bus_list) { fn(d); if (d->subordinate) cardbus_functions(d->subordinate, fn, true); }
    } else {
        list_for_each_entry_reverse(d, &bus->devices, bus_list) { if (d->subordinate) cardbus_functions(d->subordinate, fn, false); fn(d); }
    }
}
static void save_function(struct pci_dev *d) { pci_save_state(d); }
static void restore_function(struct pci_dev *d) { pci_restore_state(d); }
static bool cardbus_card(struct pcmcia_socket *s)
{ return (s->state & SOCKET_CARDBUS) && s->cb_dev && s->cb_dev->subordinate; }
static const struct dev_pm_ops *yenta_pm(struct pcmcia_socket *s)
{ return s->cb_dev && s->cb_dev->dev.driver ? s->cb_dev->dev.driver->pm : 0; }
/* dpm_suspend for the 16-bit functions, children of their socket. */
static int suspend_functions(struct pcmcia_socket *s)
{
    struct pcmcia_device *p;
    int e = 0;
    mutex_lock(&s->ops_mutex);
    struct pcmcia_device *list[CIUKI_PCCARD_FUNCTIONS * 2];
    unsigned n = 0;
    list_for_each_entry(p, &s->devices_list, socket_device_list) if (n < ARRAY_SIZE(list)) list[n++] = p;
    mutex_unlock(&s->ops_mutex);
    while (n-- && !e) {
        const struct dev_pm_ops *pm = list[n]->dev.bus ? list[n]->dev.bus->pm : 0;
        if (pm && pm->suspend) e = pm->suspend(&list[n]->dev);
    }
    return e;
}
/* pccard_client.c (weak for the hosts without the client glue). */
void pcc_client_resumed(struct pcmcia_device *) __attribute__((weak));
void pcc_power_transition(bool begin) __attribute__((weak));
static void power_transition(bool begin) { if (pcc_power_transition) pcc_power_transition(begin); }
static int resume_functions(struct pcmcia_socket *s)
{
    struct pcmcia_device *p;
    mutex_lock(&s->ops_mutex);
    struct pcmcia_device *list[CIUKI_PCCARD_FUNCTIONS * 2];
    unsigned n = 0;
    list_for_each_entry(p, &s->devices_list, socket_device_list) if (n < ARRAY_SIZE(list)) list[n++] = p;
    mutex_unlock(&s->ops_mutex);
    int first = 0;
    for (unsigned i = 0; i < n; i++) {
        const struct dev_pm_ops *pm = list[i]->dev.bus ? list[i]->dev.bus->pm : 0;
        if (pm && pm->resume) {
            int e = pm->resume(&list[i]->dev);
            if (e && !first) first = e;
            /* fx-ndis: the configuration pcmcia_dev_resume requested again
             * gets a client's explicit register values back */
            if (!e && pcc_client_resumed) pcc_client_resumed(list[i]);
        }
    }
    return first;
}
static unsigned socket_list(struct pcmcia_socket **out, unsigned max)
{
    struct pcmcia_socket *s;
    unsigned n = 0;
    down_read(&pcmcia_socket_list_rwsem);
    list_for_each_entry(s, &pcmcia_socket_list, socket_list) if (n < max) out[n++] = s;
    up_read(&pcmcia_socket_list_rwsem);
    return n;
}
int pccard_resume_early(void);
/* libata.c: the ATA ports below the 16-bit functions (weak for the hosts
 * without the client drivers). */
int pcl_ata_suspend_all(void) __attribute__((weak));
int pcl_ata_resume_all(void) __attribute__((weak));
/* dpm_suspend, then dpm_suspend_noirq; an error resumes what was already
 * suspended (dpm_resume_noirq/dpm_resume of the suspended part) and is
 * returned, as Linux's suspend_devices_and_enter does. */
int pccard_suspend(void)
{
    struct pcmcia_socket *sk[CIUKI_PCCARD_SOCKETS];
    unsigned n = socket_list(sk, ARRAY_SIZE(sk));
    if (suspended) return -EBUSY;
    /* fx-ndis round 2: no Card Services reset runs inside the stage */
    power_transition(true);
    /* children first: an ATA port before its 16-bit function */
    int e = pcl_ata_suspend_all ? pcl_ata_suspend_all() : 0;
    if (e) { power_transition(false); return e; }
    for (unsigned i = n; i-- && !e;) e = suspend_functions(sk[i]);
    if (e) {
        for (unsigned i = 0; i < n; i++) resume_functions(sk[i]);
        if (pcl_ata_resume_all) pcl_ata_resume_all();
        power_transition(false);
        return e;
    }
    for (unsigned i = n; i--;) if (cardbus_card(sk[i])) cardbus_functions(sk[i]->cb_dev->subordinate, save_function, false);
    pcl_suspend_device_irqs();
    for (unsigned i = n; i--;) {
        const struct dev_pm_ops *pm = sk[i]->dev.class ? sk[i]->dev.class->pm : 0;
        if (pm && pm->suspend_noirq && (e = pm->suspend_noirq(&sk[i]->dev)))
            dev_err(&sk[i]->dev, "suspend_noirq failed: %d\n", e);
    }
    for (unsigned i = n; i--;) {
        const struct dev_pm_ops *pm = yenta_pm(sk[i]);
        if (pm && pm->suspend_noirq) (void)pm->suspend_noirq(&sk[i]->cb_dev->dev);
    }
    suspended = true;
    pcl_printk(KERN_INFO "pccard: %u socket(s) suspended\n", n);
    bump();
    return 0;
}
/* dpm_resume_noirq, then dpm_resume (before the system's other drivers
 * resume: the CardBus functions' headers are back for their drivers). */
int pccard_resume_early(void)
{
    struct pcmcia_socket *sk[CIUKI_PCCARD_SOCKETS];
    unsigned n = socket_list(sk, ARRAY_SIZE(sk));
    if (!suspended) return 0;
    int first = 0;
    for (unsigned i = 0; i < n; i++) {
        const struct dev_pm_ops *pm = yenta_pm(sk[i]);
        if (!pm || !pm->resume_noirq) continue;
        pci_restore_state(sk[i]->cb_dev);              /* pci_pm_resume_noirq: pci_pm_default_resume_early */
        int e = pm->resume_noirq(&sk[i]->cb_dev->dev);
        if (e && !first) first = e;
    }
    for (unsigned i = 0; i < n; i++) {
        const struct dev_pm_ops *pm = sk[i]->dev.class ? sk[i]->dev.class->pm : 0;
        if (pm && pm->resume_noirq) (void)pm->resume_noirq(&sk[i]->dev);
        if (cardbus_card(sk[i])) cardbus_functions(sk[i]->cb_dev->subordinate, restore_function, true);
    }
    pcl_resume_device_irqs();
    for (unsigned i = 0; i < n; i++) {
        const struct dev_pm_ops *pm = sk[i]->dev.class ? sk[i]->dev.class->pm : 0;
        if (pm && pm->resume) { int e = pm->resume(&sk[i]->dev); if (e && !first) first = e; }
        int e = resume_functions(sk[i]);
        if (e && !first) first = e;
    }
    /* then the ATA ports below them, on configured cards */
    if (pcl_ata_resume_all) {
        int e = pcl_ata_resume_all();
        if (e && !first) first = e;
    }
    suspended = false;
    power_transition(false);
    pcl_printk(KERN_INFO "pccard: %u socket(s) resumed: %d\n", n, first);
    bump();
    return first;
}
/* dpm_complete: socket_complete_resume ("We can't be sure the CardBus card
 * is the same as the one previously inserted. Therefore, remove and
 * re-add..."), after the network layer resumed so the hot-plug removal and
 * addition reach it. */
void pccard_resume_complete(void)
{
    struct pcmcia_socket *sk[CIUKI_PCCARD_SOCKETS];
    unsigned n = socket_list(sk, ARRAY_SIZE(sk));
    for (unsigned i = n; i--;) {
        const struct dev_pm_ops *pm = sk[i]->dev.class ? sk[i]->dev.class->pm : 0;
        /* up_cs.c selects the old functions inside __pcmcia_pm_op's
         * skt_mutex, then runs the unchanged complete callback body. */
        if (pm && pm->complete) pcl_socket_resume_complete(&sk[i]->dev);
    }
    bump();
}
bool pccard_suspended(void) { return suspended; }
