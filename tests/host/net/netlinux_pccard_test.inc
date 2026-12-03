/* fx-cardbus round 2: the unchanged Linux v6.12 pcnet_cs.c and 3c589_cs.c
 * over the PC Card bridge (src/kernel/drivers/netlinux/pccard.c) and the
 * network layer's PC Card interfaces (net.c net_pccard_add/_remove), on the
 * NE2000 and EL3 register models of the ISA tests and the port model of
 * netlinux_pccard_port.inc:
 *   - both drivers registered with the port, their id tables the upstream
 *     ones (pcnet_cs's KTI PE520 entry with its replacement CIS, 3c589_cs's
 *     3Com 0x0101/0x0589);
 *   - a card bound before the network layer waits, then attaches: the
 *     driver's probe configures it through the bridge (pcmcia_loop_config,
 *     the I/O window the interface decodes, pcmcia_enable_device, the
 *     attribute window pcnet_cs reads the PreMax PE-200 address from, the
 *     3c589 EEPROM), the interrupt member is the port's;
 *   - frames both ways through the card's interrupt (the port member);
 *   - standby: the interface masked, the driver's own suspend/resume;
 *   - Stop: the driver's remove inside the interface stop, every lease back,
 *     the slot vacant and reused by the next card;
 *   - surprise removal: all-ones reads are the card's absence, no fault, no
 *     quarantine;
 *   - a card the driver refuses (no station address): the slot stays
 *     vacant, nothing retained.
 * SPDX-License-Identifier: GPL-2.0-only */
int nlc_pccard_drivers_register(void);
void nlc_pccard_net_ready(void);
extern const struct netif_driver nlc_net_pcnet_cs, nlc_net_3c589_cs;
struct pc_id {                           /* include/linux/mod_devicetable.h */
    u16 match_flags, manf_id, card_id;
    u8 func_id, function, device_no;
    u32 prod_id_hash[4];
    const char *prod_id[4];
    unsigned long driver_info;
    char *cisfile;
};
_Static_assert(sizeof(struct pc_id) == PCC_DEVICE_ID_SIZE, "pcmcia_device_id layout");
static bool pc_has_id(const struct pcc_driver *d, bool (*want)(const struct pc_id *))
{
    for (const struct pc_id *i = d->id_table; i->match_flags; i++) if (want(i)) return true;
    return false;
}
static bool pc_pe520(const struct pc_id *i)
{
    return i->match_flags == 0x0230 && i->prod_id[0] && !strcmp(i->prod_id[0], "KTI") && i->prod_id[1] &&
        !strcmp(i->prod_id[1], "PE520 PLUS") && i->cisfile && !strcmp(i->cisfile, "cis/PE520.cis") &&
        i->prod_id_hash[0] == 0xad180345 && i->prod_id_hash[1] == 0x9d58d392;
}
static bool pc_3c589(const struct pc_id *i) { return i->match_flags == 3 && i->manf_id == 0x0101 && i->card_id == 0x0589; }
static void pc_world(void)
{
    memset(&device, 0, sizeof(device)); memset(resources, 0, sizeof(resources));
    resource_count = physical_pages = physical_released = irq_added = irq_removed = mmio_maps = mmio_unmaps = 0;
    devices[0] = &device; device_count = 0; g_boot.flags = 0; worker = (struct task *)1; worker_wait_ready = false;
    initialized = true; shutting_down = net_sleeping = false; kmutex_init(&registration_mutex);
}
static void pc_card(unsigned driver, unsigned io_length, unsigned config_index)
{
    struct pcc_driver *d = pc_drivers[driver];
    memset(&pc, 0, sizeof(pc));
    pc.driver = d; pc.config_index = config_index; pc.io_length = io_length; pc.irq = 11; pc.present = pc.detect = true;
}
static struct pcc_state pc_bound(u16 manf, u16 card, const char *p1, const char *p2)
{
    struct pcc_state s;
    memset(&s, 0, sizeof(s));
    s.irq = pc.irq; s.manf_id = manf; s.card_id = card; s.has_manf_id = s.has_card_id = true;
    s.func_id = 6; s.has_func_id = true; s.prod_id[0] = p1; s.prod_id[1] = p2; s.devname = "0.0";
    s.resource[0].end = 0;
    return s;
}
static void pc_released(void)
{
    T(!device.running && !device.driver_context && !device.irq_attached && device.vacant && !device.pccard);
    T(!device.quarantined && !allocations && !physical_pages && !pc.irq_member && !pc.io_requested && !pc.client);
    for (unsigned i = 0; i < resource_count; i++) T(resources[i].state == RS_RELEASED);
}
/* pcnet_cs's DL10019 probe reads 0x14-0x1b: no such registers on the model */
static u32 pcn_read(void *cookie, u16 port, unsigned width)
{
    unsigned r = port - device.base;
    if (!ni.missing && r > 16 && r < 31) return width == 1 ? 0 : 0;
    return ni_read(cookie, port, width);
}
static void pc_frames(unsigned count, bool ne)
{
    u8 frame[1514];
    for (unsigned i = 0; i < sizeof(frame); i++) frame[i] = (u8)(i * 7);
    for (unsigned i = 0; i < count; i++) {
        unsigned bytes = i & 1 ? 1514 : 60;
        T(!netif_transmit(&device, device.generation, frame, bytes));
        if (ne) { T(ni.tx_bytes == bytes && !memcmp(ni.frame, frame, bytes)); ni_receive(frame, bytes); }
        else { T(!memcmp(el.frame, frame, bytes)); el_receive(frame, bytes); }
        T(pc.irq_handler(11, pc.irq_cookie));
        T(ne ? !ni.mask : !el.mask);
        T(netif_poll(&device));
        struct net_packet p;
        T(netif_pop(&device, &p) && p.length == bytes && !memcmp(p.data, frame, bytes));
        T(ne ? (!ni.status && ni.mask) : (el.mask != 0));
    }
}
static void framework_pccard_pcnet_test(void)
{
    memset(&ni, 0, sizeof(ni)); ni.command = 0x21;
    pc_read = pcn_read; pc_write = ni_write;
    pc_world();
    T(!nlc_pccard_drivers_register() && pc_driver_count == 2);
    T(!strcmp(pc_drivers[0]->name, "pcnet_cs") && pc_has_id(pc_drivers[0], pc_pe520));
    T(!strcmp(pc_drivers[1]->name, "3c589_cs") && pc_has_id(pc_drivers[1], pc_3c589));
    /* PreMax PE-200 (pcnet_cs hw_info: attribute 0x07f0 holds 00 20 e0) */
    pc_card(0, 32, 0x20);
    static const u8 mac[6] = { 0x00, 0x20, 0xe0, 0x12, 0x34, 0x56 };
    for (unsigned j = 0; j < 6; j++) pc.card_attr[0x7f0 + 2 * j] = mac[j];
    struct pcc_state s = pc_bound(0x0161, 0x0010, "KTI", "PE520 PLUS");
    /* bound before net_init: waits, nothing configured */
    T(!pc_drivers[0]->probe(&pc, &s) && pc.client && !device.driver && !pc.requests && !pc.enabled);
    nlc_pccard_net_ready();
    T(device.driver == &nlc_net_pcnet_cs && device.running && device.ready && device.irq_attached && device.pccard == pc.client);
    T(device.base == 0x300 && pc.enabled && pc.enables == 1 && pc.irq_member && !pc.window && pc.windows == 1 && pc.pages >= 1);
    T(!memcmp(device.address, mac, 6) && device.pci.irq_line == 11);
    pc_frames(16, true);
    /* standby: masked; the driver's own suspend (detach) and resume
     * (pcnet_reset_8390, NS8390_init) around the power loss */
    T(!net_power_suspend());
    T(device.suspended && !ni.mask && device.driver_context);
    T(!pc_drivers[0]->suspend(&pc));
    ni.command = 0x21; ni.mask = 0;
    T(!pc_drivers[0]->resume(&pc));
    T(!net_power_resume());
    T(device.running && device.ready && ni.mask && !device.quarantined);
    pc_frames(4, true);
    /* Stop: ds.c removes the function with the card still in */
    pc.present = false;
    pc_drivers[0]->remove(&pc);
    pc_released();
    T((ni.command & 1) && pc.disables >= 1);
    T(net_power_resume_ready() && !net_power_suspend() && !net_power_resume());   /* the vacant slot does not refuse standby */
    /* A replacement is discovered during socket resume, while networking
     * still sleeps. A queued requery/ready call can run in that interval. */
    T(!net_power_suspend());
    memset(&ni, 0, sizeof(ni)); ni.command = 0x21;
    pc_card(0, 32, 0x20);
    for (unsigned j = 0; j < 6; j++) pc.card_attr[0x7f0 + 2 * j] = mac[j];
    s = pc_bound(0x0161, 0x0010, "KTI", "PE520 PLUS");
    T(!pc_drivers[0]->probe(&pc, &s) && pc.client && !pc.requests);
    nlc_pccard_net_ready();
    T(pc.client && !pc.requests && !device.running);
    pc.present = false;
    pc_drivers[0]->remove(&pc);
    pc_released();                 /* pending removal must cancel its retry */
    pc_card(0, 32, 0x20);
    for (unsigned j = 0; j < 6; j++) pc.card_attr[0x7f0 + 2 * j] = mac[j];
    s = pc_bound(0x0161, 0x0010, "KTI", "PE520 PLUS");
    T(!pc_drivers[0]->probe(&pc, &s) && pc.client && !pc.requests);
    T(!net_power_resume());
    T(device.running && device.ready && pc.client == device.pccard && pc.enables == 1);
    pc_frames(2, true);
    pc.present = false;
    pc_drivers[0]->remove(&pc);
    pc_released();
    /* the same card again: the vacant slot */
    memset(&ni, 0, sizeof(ni)); ni.command = 0x21;
    pc_card(0, 32, 0x20);
    for (unsigned j = 0; j < 6; j++) pc.card_attr[0x7f0 + 2 * j] = mac[j];
    s = pc_bound(0x0161, 0x0010, "KTI", "PE520 PLUS");
    T(!pc_drivers[0]->probe(&pc, &s));
    T(device_count == 1 && device.running && !device.vacant && device.pccard == pc.client);
    pc_frames(2, true);
    /* surprise removal: the card's registers float before ds.c knows */
    ni.missing = true; pc.detect = false;
    T(!pc.irq_handler(11, pc.irq_cookie));
    (void)netif_poll(&device);
    T(!device.quarantined && !device.fault_pending);
    pc.present = false;
    pc_drivers[0]->remove(&pc);
    pc_released();
    /* a card the driver refuses: no station address anywhere */
    memset(&ni, 0, sizeof(ni)); ni.command = 0x21;
    pc_card(0, 32, 0x20);
    s = pc_bound(0x0161, 0x0010, "KTI", "PE520 PLUS");
    T(pc_drivers[0]->probe(&pc, &s) == -ENODEV);
    T(device.vacant && !device.quarantined && !pc.client && !allocations && !physical_pages && !pc.enabled && !pc.irq_member);
    T(pc.enables == 2);                  /* pcnet_config's second try with 16 I/O lines */
}
/* 3c589_cs: RX_STATUS reads "incomplete" when no frame is waiting */
static u32 tc_read(void *cookie, u16 port, unsigned width)
{
    unsigned r = port - device.base;
    if (!el.missing && el.window == 1 && r == 8 && width == 2 && !el.rx_length) return 0x8000;
    return el_read(cookie, port, width);
}
static void framework_pccard_3c589_test(void)
{
    memset(&el, 0, sizeof(el));
    el.eeprom[0] = 0x0060; el.eeprom[1] = 0x0812; el.eeprom[2] = 0x3456;   /* 00:60:08:12:34:56 */
    pc_read = tc_read; pc_write = el_write;
    pc_world();
    pc_card(1, 16, 1);
    struct pcc_state s = pc_bound(0x0101, 0x0589, "3Com Corporation", "3C589");
    T(!pc_drivers[1]->probe(&pc, &s));
    T(device.driver == &nlc_net_3c589_cs && device.running && device.irq_attached && device.base == 0x300);
    T(!memcmp(device.address, "\x00\x60\x08\x12\x34\x56", 6) && pc.enabled && pc.tuples == 1);
    pc_frames(16, false);
    T(!net_power_suspend());
    T(!pc_drivers[1]->suspend(&pc) && !pc_drivers[1]->resume(&pc));
    T(!net_power_resume());
    T(device.running && el.mask && !device.quarantined);
    pc_frames(2, false);
    pc.present = false;
    pc_drivers[1]->remove(&pc);
    pc_released();
    /* surprise removal */
    memset(&el, 0, sizeof(el));
    el.eeprom[0] = 0x0060; el.eeprom[1] = 0x0812; el.eeprom[2] = 0x3456;
    pc_card(1, 16, 1);
    s = pc_bound(0x0101, 0x0589, "3Com Corporation", "3C589");
    T(!pc_drivers[1]->probe(&pc, &s) && device.running);
    el.missing = true; pc.detect = false;
    T(!pc.irq_handler(11, pc.irq_cookie));
    (void)netif_poll(&device);
    T(!device.quarantined && !device.fault_pending);
    pc.present = false;
    pc_drivers[1]->remove(&pc);
    pc_released();
}
/* A CardBus NIC (here the SiS900 model on the PCI path) that leaves with its
 * card: net.c's hot-plug removal stops it and leaves the slot vacant, so
 * standby is not refused by a stopped interface and the next card may take
 * the slot. */
static void framework_pccard_vacancy_test(void)
{
    framework_attach(0, 0x900);
    T(device.running && device_count == 1);
    initialized = true; shutting_down = net_sleeping = false; kmutex_init(&registration_mutex);
    struct pci_func p = device.pci;
    net_pci_hotplug(&p, false);
    T(device.vacant && !device.running && !device.quarantined && !strcmp(device.reason, "removed"));
    T(!allocations && !physical_pages);
    for (unsigned i = 0; i < resource_count; i++) T(resources[i].state == RS_RELEASED);
    T(net_power_resume_ready() && !net_power_suspend() && !net_power_resume());
    /* a second removal event for the same function changes nothing */
    net_pci_hotplug(&p, false);
    T(device.vacant);
}
