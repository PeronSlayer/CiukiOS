/* fx-pirq: PCI interrupt steering (src/kernel/core/pci_irq.c) on modelled
 * machines: a BIOS area with $PIR/$IRT tables, configuration mechanism #1,
 * the ELCR pair, the routers' own ports, the registry's inventory and IRQ
 * claims. Every write to the model is counted, so "kept bit for bit" is a
 * count of zero. The machine shapes are models built from the public
 * layouts (SeaBIOS src/fw/pirtable.c and pciinit.c for QEMU's PIIX3; the
 * 82371AB and 82801CAM register maps); the owner's machines' real tables
 * are not in the tree. */
#include <assert.h>
#include <stdarg.h>
#include <string.h>
#include <stdio.h>
#include <ciuki/kernel.h>
#include <ciuki/registry.h>
#define CIUKI_CPU_H
#define BUSES 8u
static uint8_t bios[65536], elcr[2], cfg[BUSES][256][256];
static uint8_t pcconf[256], pcconf_index, sw[256], sw_index, pico[256], pico_index;
static uint32_t address, flags = 0x200;
static unsigned cfg_writes, elcr_writes, port_writes;
static struct { uint8_t bus, devfn, off, value; } cfg_log[64];
struct ciuki_boot_info g_boot;

static uint32_t irq_save_at(const char *section) { (void)section; uint32_t f = flags; flags = 0; return f; }
#define irq_save() irq_save_at(__func__)
static void irq_restore(uint32_t f) { flags = f; }
static uint8_t *cfg_at(unsigned off)
{
    unsigned bus = (address >> 16) & 255;
    assert((address & 0x80000000u) && bus < BUSES && !flags);
    return &cfg[bus][(address >> 8) & 255][(address & 0xfc) + off];
}
static void outl(uint16_t port, uint32_t value) { assert(port == 0xcf8 && !flags); address = value; }
static uint32_t inl(uint16_t port)
{
    assert(port == 0xcfc);
    const uint8_t *p = cfg_at(0);
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint8_t inb(uint16_t port)
{
    if (port >= 0xcfc && port <= 0xcff) return *cfg_at(port - 0xcfc);
    if (port == 0x4d0 || port == 0x4d1) return elcr[port - 0x4d0];
    if (port == 0x23) return pcconf[pcconf_index];
    if (port == 0xc01) return sw[sw_index];
    if (port == 0x26) return pico[pico_index];
    assert(!"unexpected port read");
    return 0xff;
}
static void outb(uint16_t port, uint8_t value)
{
    if (port >= 0xcfc && port <= 0xcff) {
        if (cfg_writes < ARRAY_SIZE(cfg_log)) {
            cfg_log[cfg_writes].bus = (address >> 16) & 255; cfg_log[cfg_writes].devfn = (address >> 8) & 255;
            cfg_log[cfg_writes].off = (uint8_t)((address & 0xfc) + port - 0xcfc); cfg_log[cfg_writes].value = value;
        }
        cfg_writes++;
        *cfg_at(port - 0xcfc) = value;
    } else if (port == 0x4d0 || port == 0x4d1) {
        /* 82371AB 4.2.2.9-10: the bits of IRQ 0, 1, 2, 8 and 13 must be 0. */
        assert(!(value & (port == 0x4d0 ? 0x07 : 0x21)));
        elcr[port - 0x4d0] = value; elcr_writes++;
    } else if (port == 0x22) pcconf_index = value;
    else if (port == 0x23) { pcconf[pcconf_index] = value; port_writes++; }
    else if (port == 0xc00) sw_index = value;
    else if (port == 0xc01) { sw[sw_index] = value; port_writes++; }
    else if (port == 0x24) pico_index = value;
    else if (port == 0x26) { pico[pico_index] = value; port_writes++; }
    else assert(!"unexpected port write");
}

/* ---- the registry's side ---- */
static struct pci_func inventory[40];
static unsigned functions;
unsigned pci_count(void) { return functions; }
const struct pci_func *pci_get(unsigned i) { return i < functions ? &inventory[i] : 0; }
static struct resource claims[32];
static unsigned claim_count, conflicts;
unsigned registry_count(void) { return claim_count; }
const struct resource *registry_get(unsigned i) { return i < claim_count ? &claims[i] : 0; }
int registry_claim(enum res_type type, uint32_t start, uint32_t end, const char *owner, bool share)
{
    for (unsigned i = 0; i < claim_count; i++)
        if (claims[i].type == type && claims[i].start == start && !(share && claims[i].shareable)) { conflicts++; return -22; }
    assert(claim_count < ARRAY_SIZE(claims));
    claims[claim_count] = (struct resource){ type, start, end, owner, 1, RS_CLAIMED, share };
    return (int)claim_count++;
}
int registry_pci_set_irq_line(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t line)
{
    for (unsigned i = 0; i < functions; i++)
        if (inventory[i].bus == bus && inventory[i].dev == dev && inventory[i].fn == fn) { inventory[i].irq_line = line; return 0; }
    return -2;
}
static bool held(unsigned irq)
{
    for (unsigned i = 0; i < claim_count; i++)
        if (claims[i].type == RES_IRQ && claims[i].start == irq && claims[i].shareable && !strcmp(claims[i].owner, "pci-steering"))
            return true;
    return false;
}

/* ---- the log: a bounded copy of the records of the last run ---- */
static char records[96][320];
static unsigned record_count;
void klog(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    if (record_count < ARRAY_SIZE(records)) vsnprintf(records[record_count], sizeof(records[0]), fmt, ap);
    va_end(ap);
    record_count++;
}
static const char *record(const char *needle)
{
    for (unsigned i = 0; i < record_count && i < ARRAY_SIZE(records); i++)
        if (strstr(records[i], needle)) return records[i];
    return NULL;
}
static unsigned records_with(const char *needle)
{
    unsigned n = 0;
    for (unsigned i = 0; i < record_count && i < ARRAY_SIZE(records); i++) n += strstr(records[i], needle) != NULL;
    return n;
}
/* The record of one function, and whether it carries a field. */
static bool fn_has(unsigned bus, unsigned dev, unsigned fn, const char *field)
{
    char key[32];
    snprintf(key, sizeof(key), "[pirq] fn=%02x:%02x.%u ", bus, dev, fn);
    const char *r = record(key);
    if (!r || !strstr(r, field)) { fprintf(stderr, "missing '%s' in: %s\n", field, r ? r : key); return false; }
    return true;
}

#define P2V(p) ((void *)(bios + ((p) - 0xf0000)))
#include "../../src/kernel/core/pci_irq.c"

/* ---- machine builder ---- */
static uint8_t table[32 + 40 * 16];
static unsigned table_slots;
static void machine(void)
{
    memset(bios, 0, sizeof(bios)); memset(cfg, 0xff, sizeof(cfg)); memset(elcr, 0, sizeof(elcr));
    memset(pcconf, 0, sizeof(pcconf)); memset(sw, 0, sizeof(sw)); memset(pico, 0, sizeof(pico));
    memset(inventory, 0, sizeof(inventory)); memset(claims, 0, sizeof(claims));
    functions = claim_count = conflicts = 0; g_boot.flags = 0;
    /* registry_init's exclusive lines. */
    (void)registry_claim(RES_IRQ, 0, 1, "timer", false);
    (void)registry_claim(RES_IRQ, 2, 3, "pic-cascade", false);
}
static struct pci_func *add(unsigned bus, unsigned dev, unsigned fn, unsigned vendor, unsigned device, unsigned class_code,
                            unsigned subclass, unsigned pin, unsigned line)
{
    assert(functions < ARRAY_SIZE(inventory) && bus < BUSES);
    struct pci_func *p = &inventory[functions++];
    *p = (struct pci_func){ .bus = (uint8_t)bus, .dev = (uint8_t)dev, .fn = (uint8_t)fn, .vendor = (uint16_t)vendor,
        .device = (uint16_t)device, .class_code = (uint8_t)class_code, .subclass = (uint8_t)subclass,
        .irq_pin = (uint8_t)pin, .irq_line = (uint8_t)line };
    uint8_t *c = cfg[bus][dev << 3 | fn];
    memset(c, 0, 256);
    c[0] = (uint8_t)vendor; c[1] = (uint8_t)(vendor >> 8); c[2] = (uint8_t)device; c[3] = (uint8_t)(device >> 8);
    c[0x3c] = (uint8_t)line; c[0x3d] = (uint8_t)pin;
    return p;
}
static struct pci_func *bridge(unsigned bus, unsigned dev, unsigned secondary, unsigned type, unsigned pin, unsigned line)
{
    struct pci_func *p = add(bus, dev, 0, type == 2 ? 0x104c : 0x1011, type == 2 ? 0xac1b : 0x0024, 6, type == 2 ? 7 : 4, pin, line);
    p->header_type = (uint8_t)type;
    uint8_t *c = cfg[bus][dev << 3];
    c[0x18] = (uint8_t)bus; c[0x19] = (uint8_t)secondary; c[0x1a] = (uint8_t)secondary;
    return p;
}
static void pir(unsigned rtr_bus, unsigned rtr_devfn, unsigned exclusive, unsigned vendor, unsigned device)
{
    memset(table, 0, sizeof(table)); table_slots = 0;
    memcpy(table, "$PIR", 4); table[5] = 1; table[8] = (uint8_t)rtr_bus; table[9] = (uint8_t)rtr_devfn;
    table[10] = (uint8_t)exclusive; table[11] = (uint8_t)(exclusive >> 8);
    table[12] = (uint8_t)vendor; table[13] = (uint8_t)(vendor >> 8); table[14] = (uint8_t)device; table[15] = (uint8_t)(device >> 8);
}
static void slot(unsigned bus, unsigned devfn, const uint8_t link[4], unsigned mask, unsigned number)
{
    assert(table_slots < 40);
    uint8_t *e = table + 32 + 16 * table_slots++;
    e[0] = (uint8_t)bus; e[1] = (uint8_t)devfn; e[14] = (uint8_t)number;
    for (unsigned i = 0; i < 4; i++) {
        e[2 + 3 * i] = link[i]; e[3 + 3 * i] = (uint8_t)mask; e[4 + 3 * i] = (uint8_t)(mask >> 8);
    }
}
#define LINKS(a, b, c, d) ((const uint8_t[4]){ a, b, c, d })
static void pir_install(unsigned at)
{
    unsigned size = 32 + 16 * table_slots;
    table[6] = (uint8_t)size; table[7] = (uint8_t)(size >> 8); table[31] = 0;
    uint8_t sum = 0;
    for (unsigned i = 0; i < size; i++) sum = (uint8_t)(sum + table[i]);
    table[31] = (uint8_t)-sum;
    assert(at % 16 == 0 && at + size <= sizeof(bios));
    memcpy(bios + at, table, size);
}
static void run(void)
{
    cfg_writes = elcr_writes = port_writes = 0; record_count = 0;
    pci_irq_init();
    assert(flags == 0x200);
    /* Bounded records: the table, the router, at most 32 entries and one
     * omission count, one per function with a pin, the summary. */
    assert(record_count <= 3 + 33 + functions);
}
static unsigned line(unsigned bus, unsigned dev, unsigned fn)
{
    for (unsigned i = 0; i < functions; i++)
        if (inventory[i].bus == bus && inventory[i].dev == dev && inventory[i].fn == fn) {
            /* The inventory and the Interrupt Line register agree unless
             * Safe mode kept the register. */
            if (!(g_boot.flags & CBI_F_SAFE_MODE)) assert(cfg[bus][dev << 3 | fn][0x3c] == inventory[i].irq_line);
            return inventory[i].irq_line;
        }
    assert(!"no such function");
    return 0;
}
static bool wrote(unsigned bus, unsigned devfn, unsigned off, unsigned value)
{
    for (unsigned i = 0; i < cfg_writes && i < ARRAY_SIZE(cfg_log); i++)
        if (cfg_log[i].bus == bus && cfg_log[i].devfn == devfn && cfg_log[i].off == off && cfg_log[i].value == value) return true;
    return false;
}

/* The Armada E500 shape (440BX, PIIX4 at 00:07.0): USB on PIRQD as the
 * firmware left it, the two CardBus sockets' links unrouted with no line,
 * the e100 with line 11 on a link the router does not route, the display
 * behind the AGP bridge. */
static void e500(void)
{
    machine();
    add(0, 0, 0, 0x8086, 0x7190, 6, 0, 0, 0);
    bridge(0, 1, 1, 1, 0, 0);
    struct pci_func *cb0 = add(0, 4, 0, 0x104c, 0xac1b, 6, 7, 1, 0xff), *cb1 = add(0, 4, 1, 0x104c, 0xac1b, 6, 7, 2, 0xff);
    cb0->header_type = cb1->header_type = 2;
    cfg[0][4 << 3][0x19] = 2; cfg[0][4 << 3 | 1][0x19] = 6;
    add(0, 7, 0, 0x8086, 0x7110, 6, 1, 0, 0);
    add(0, 7, 1, 0x8086, 0x7111, 1, 1, 0, 0)->prog_if = 0x80;      /* compatibility-mode IDE: IRQ 14 and 15 */
    add(0, 7, 2, 0x8086, 0x7112, 12, 3, 4, 11);
    add(0, 9, 0, 0x8086, 0x1229, 2, 0, 1, 11);
    add(1, 0, 0, 0x1002, 0x4c4d, 3, 0, 1, 11);
    uint8_t *r = cfg[0][7 << 3];
    r[0x60] = 0x80; r[0x61] = 0x80; r[0x62] = 0x80; r[0x63] = 11;
    elcr[1] = 0x08;
    pir(0, 7 << 3, 0, 0x8086, 0x7110);
    slot(0, 4 << 3, LINKS(0x60, 0x61, 0, 0), 0x0e20, 0);
    slot(0, 7 << 3, LINKS(0, 0, 0, 0x63), 0x0e20, 0);
    slot(0, 9 << 3, LINKS(0x62, 0, 0, 0), 0x0e20, 0);
    slot(0, 1 << 3, LINKS(0x60, 0x61, 0, 0), 0x0e20, 0);
    pir_install(0xdf80);
}
static void test_e500(void)
{
    e500(); run();
    uint8_t *r = cfg[0][7 << 3];
    /* USB: kept. */
    assert(r[0x63] == 11 && line(0, 7, 2) == 11 && fn_has(0, 7, 2, "route=kept irq=11") && fn_has(0, 7, 2, "readback=11"));
    /* CardBus socket 0: PIRQA had no route and the function no line; IRQ 5
     * is the bitmap's first IRQ with the lowest penalty (11 already carries
     * three functions). */
    assert(r[0x60] == 5 && line(0, 4, 0) == 5 && wrote(0, 4 << 3, 0x3c, 5));
    assert(fn_has(0, 4, 0, "pin=A entry=00:04/A link=60 mask=0e20 firmware_line=255 readback=0 route=programmed irq=5"));
    /* Socket 1: PIRQB, the next free IRQ of the bitmap. */
    assert(r[0x61] == 9 && line(0, 4, 1) == 9 && fn_has(0, 4, 1, "route=programmed irq=9"));
    /* e100: the firmware's line 11 on unrouted PIRQC: the link is
     * programmed with the function's own line (Linux "assigned" with
     * newirq = dev->irq), and 3Ch is not rewritten. */
    assert(r[0x62] == 11 && line(0, 9, 0) == 11 && !wrote(0, 9 << 3, 0x3c, 11));
    assert(fn_has(0, 9, 0, "firmware_line=11 readback=0 route=programmed irq=11"));
    /* The display behind the AGP bridge: INTA of device 0 on bus 1 is INTA
     * of the bridge's slot (swizzle), link PIRQA, programmed above to 5; the
     * function keeps its line 11 and the disagreement is recorded. */
    assert(line(1, 0, 0) == 11 && fn_has(1, 0, 0, "entry=00:01/A link=60") && fn_has(1, 0, 0, "route=conflict irq=11 wanted=5"));
    /* Level in the ELCR for every routed IRQ; the IDE lines untouched. */
    assert(elcr[0] == 0x20 && elcr[1] == 0x0a);
    assert(held(5) && held(9) && held(11) && !held(10) && !conflicts);
    assert(record("[pirq] table=$PIR addr=fdf80 version=0100 bytes=96 entries=4 exclusive=0000 compatible=8086:7110 router_at=00:07.0"));
    assert(record("[pirq] router=PIIX/ICH at=00:07.0 id=8086:7110 steering=on elcr=0800"));
    assert(records_with("[pirq] entry=") == 4 && record("[pirq] entry=0 dev=00:04.0 slot=0 a=60/0e20 b=61/0e20 c=00/0e20 d=00/0e20"));
    assert(record("[pirq] done kept=1 programmed=3 other=1 unrouted=0 writes=7 held=0a20 elcr=0800->0a20"));
    assert(cfg_writes == 5 && elcr_writes == 2);
    /* Every function is usable now, the CardBus bridges included. */
    for (unsigned i = 0; i < functions; i++)
        assert(pci_irq_routed(&inventory[i]) == (inventory[i].irq_pin != 0));
    /* A second boot of the same state changes nothing. */
    run();
    assert(!cfg_writes && !elcr_writes && r[0x60] == 5 && r[0x61] == 9 && r[0x62] == 11 && r[0x63] == 11);
    assert(fn_has(0, 4, 0, "route=kept irq=5") && fn_has(0, 9, 0, "route=kept irq=11"));

    /* Safe mode: the same machine, nothing written; the firmware's lines
     * stay and the unrouted functions stay without one. */
    e500(); g_boot.flags = CBI_F_SAFE_MODE; run();
    r = cfg[0][7 << 3];
    assert(!cfg_writes && !elcr_writes && r[0x60] == 0x80 && r[0x62] == 0x80 && elcr[1] == 0x08);
    assert(line(0, 4, 0) == 0xff && line(0, 9, 0) == 11 && line(0, 7, 2) == 11);
    assert(fn_has(0, 4, 0, "route=none irq=0") && fn_has(0, 9, 0, "route=firmware irq=11 wanted=0 reason=safe_mode"));
    assert(record("steering=safe_mode") && !pci_irq_routed(&inventory[2]) && pci_irq_routed(&inventory[7]));
}

/* An ICH2 desktop (82801BA at 00:1f.0): PIRQA-D at 60h-63h, PIRQE-H at
 * 68h-6Bh; the integrated LAN is on the hub bridge's bus and has its own
 * table entry. PIRQE is unrouted. */
static void test_ich(void)
{
    machine();
    add(0, 0, 0, 0x8086, 0x1130, 6, 0, 0, 0);
    bridge(0, 30, 2, 1, 0, 0);
    add(0, 31, 0, 0x8086, 0x2440, 6, 1, 0, 0);
    add(0, 31, 2, 0x8086, 0x2442, 12, 3, 4, 10);
    add(0, 31, 5, 0x8086, 0x2445, 4, 1, 2, 5);
    add(2, 8, 0, 0x8086, 0x2449, 2, 0, 1, 0);
    add(2, 9, 0, 0x10ec, 0x8139, 2, 0, 1, 0);        /* a card in a slot of bus 2, PIRQF */
    uint8_t *r = cfg[0][31 << 3];
    memset(r + 0x60, 0x80, 4); memset(r + 0x68, 0x80, 4);
    r[0x61] = 5; r[0x63] = 10; r[0x69] = 10;
    elcr[0] = 0x20; elcr[1] = 0x04;
    pir(0, 31 << 3, 0x0c20, 0x8086, 0x2440);
    slot(0, 31 << 3, LINKS(0x60, 0x61, 0x62, 0x63), 0xdef8, 0);
    slot(2, 8 << 3, LINKS(0x68, 0, 0, 0), 0xdef8, 0);
    slot(2, 9 << 3, LINKS(0x69, 0x6a, 0x6b, 0x68), 0xdef8, 1);
    pir_install(0x1230);
    run();
    assert(record("router=PIIX/ICH at=00:1f.0 id=8086:2440"));
    /* Kept: USB on PIRQD, audio on PIRQB. */
    assert(r[0x63] == 10 && r[0x61] == 5 && line(0, 31, 2) == 10 && line(0, 31, 5) == 5);
    assert(fn_has(0, 31, 2, "route=kept irq=10") && fn_has(0, 31, 5, "route=kept irq=5"));
    /* The card: its link PIRQF already routes to 10, the function had no
     * line: kept, and the line is written. */
    assert(line(2, 9, 0) == 10 && fn_has(2, 9, 0, "link=69") && fn_has(2, 9, 0, "route=kept irq=10") && wrote(2, 9 << 3, 0x3c, 10));
    /* The LAN: PIRQE unrouted. The table's PCI-exclusive IRQs are 5, 10
     * and 11: 11 is the one without a function. */
    assert(r[0x68] == 11 && line(2, 8, 0) == 11 && fn_has(2, 8, 0, "entry=02:08/A link=68") && fn_has(2, 8, 0, "route=programmed irq=11"));
    assert(elcr[0] == 0x20 && elcr[1] == 0x0c && held(5) && held(10) && held(11));
    /* Reserved bits 6:4 with a valid IRQ read as "not routed" (Linux
     * pirq_piix_get: x < 16); the link is rewritten with the line. */
    r[0x63] = 0x2a; run();
    assert(r[0x63] == 10 && fn_has(0, 31, 2, "readback=0 route=programmed irq=10"));
    /* 440GX: "a proprietary PIRQ router -- don't use it". */
    add(0, 1, 0, 0x8086, 0x71a0, 6, 0, 0, 0);
    r[0x68] = 0x80; cfg[2][8 << 3][0x3c] = 0; registry_pci_set_irq_line(2, 8, 0, 0);
    run();
    assert(record("[pirq] router=none") && r[0x68] == 0x80 && line(2, 8, 0) == 0 && !cfg_writes);
    assert(fn_has(2, 8, 0, "route=none irq=0 wanted=0 reason=no_router") && fn_has(0, 31, 2, "route=firmware irq=10"));
}

/* One device with INTA on `link`, the router at 00:07.0. */
static void one_link(unsigned vendor, unsigned device, unsigned compat_vendor, unsigned compat_device, unsigned link,
                     unsigned mask)
{
    machine();
    add(0, 7, 0, vendor, device, 6, 1, 0, 0);
    add(0, 10, 0, 0x10ec, 0x8139, 2, 0, 1, 0);
    pir(0, 7 << 3, 0, compat_vendor, compat_device);
    slot(0, 10 << 3, LINKS((uint8_t)link, 0, 0, 0), mask, 1);
    pir_install(0x8000);
}
static void test_via(void)
{
    uint8_t *r = cfg[0][7 << 3];
    /* VT82C686: link 1-3 and 5 are nibbles 1, 2, 3 and 5 from 55h; link 4
     * (PIRQD) is nibble 5 too. */
    static const struct { uint8_t link, reg, shift; } map[] = { {1, 0x55, 4}, {2, 0x56, 0}, {3, 0x56, 4}, {4, 0x57, 4}, {5, 0x57, 4} };
    for (unsigned i = 0; i < ARRAY_SIZE(map); i++) {
        one_link(0x1106, 0x0686, 0x1106, 0x0686, map[i].link, 0x0c00);
        r = cfg[0][7 << 3]; r[0x55] = 0x0f; r[0x56] = 0; r[0x57] = 0x03;
        uint8_t before = r[map[i].reg];
        run();
        assert(record("router=VIA at=00:07.0 id=1106:0686") && line(0, 10, 0) == 10 && fn_has(0, 10, 0, "route=programmed irq=10"));
        assert(r[map[i].reg] == (uint8_t)((before & ~(0xf << map[i].shift)) | 10 << map[i].shift));
        assert(cfg_writes == 2 && elcr[1] == 0x04);            /* one nibble, one Interrupt Line */
        /* Kept: the firmware's nibble. */
        one_link(0x1106, 0x0686, 0x1106, 0x0686, map[i].link, 0x0c00);
        r[map[i].reg] = (uint8_t)(11 << map[i].shift); cfg[0][10 << 3][0x3c] = 11; inventory[1].irq_line = 11; elcr[1] = 0x08;
        run();
        assert(!cfg_writes && !elcr_writes && fn_has(0, 10, 0, "route=kept irq=11"));
    }
    /* VT82C586: nibbles 3, 2, 5, 1, 1. */
    one_link(0x1106, 0x0586, 0x1106, 0x0586, 1, 0x0800); run();
    assert(r[0x56] == 0xb0 && line(0, 10, 0) == 11);
    /* "Asus k7m bios wrongly reports 82C686A as 586-compatible". */
    one_link(0x1106, 0x0686, 0x1106, 0x0586, 1, 0x0800); run();
    assert(r[0x55] == 0xb0 && r[0x56] == 0 && line(0, 10, 0) == 11);
    /* The compatible-router entry alone names the method: an unknown VIA
     * bridge declared 596-compatible. */
    one_link(0x1106, 0x9999, 0x1106, 0x0596, 2, 0x0800); run();
    assert(record("router=VIA at=00:07.0 id=1106:9999") && r[0x56] == 0x0b && line(0, 10, 0) == 11);
}
static void test_sis(void)
{
    uint8_t *r = cfg[0][7 << 3];
    /* SiS 85C503: link 1-4 or 41h-44h; bit 7 disables; bits 6:4 stay. */
    for (unsigned link = 1; link <= 4; link++)
        for (unsigned form = 0; form < 2; form++) {
            one_link(0x1039, 0x0008, 0x1039, 0x0008, form ? 0x40 + link : link, 0x0c00);
            r[0x40 + link] = 0x80;
            run();
            assert(record("router=SiS85C503") && r[0x40 + link] == 10 && line(0, 10, 0) == 10);
        }
    one_link(0x1039, 0x0008, 0x1039, 0x0008, 0x62, 0x0c00); r[0x62] = 0xc0; run();      /* USBIRQ: bit 6 enables OHCI */
    assert(r[0x62] == 0x4a && line(0, 10, 0) == 10);
    one_link(0x1039, 0x0008, 0x1039, 0x0008, 0x41, 0x0c00); r[0x41] = 0x0b;
    cfg[0][10 << 3][0x3c] = 11; inventory[1].irq_line = 11; elcr[1] = 0x08; run();
    assert(!cfg_writes && !elcr_writes && fn_has(0, 10, 0, "route=kept irq=11"));
    /* SiS 85C497: C0h-C3h, bit 7 enables. */
    one_link(0x1039, 0x0496, 0x1039, 0x0496, 2, 0x0c00); r[0xc1] = 0x0f; run();
    assert(record("router=SiS85C497") && r[0xc1] == 0x8a && line(0, 10, 0) == 10);
}
static void test_other_routers(void)
{
    uint8_t *r = cfg[0][7 << 3];
    /* ALi M1533: nibbles at 48h, IRQ numbers mapped (10 is 3, 11 is 9). */
    one_link(0x10b9, 0x1533, 0x10b9, 0x1533, 2, 0x0400); run();
    assert(record("router=ALI") && r[0x48] == 0x30 && line(0, 10, 0) == 10);
    one_link(0x10b9, 0x1533, 0x10b9, 0x1533, 1, 0x0800); r[0x48] = 0x09;
    cfg[0][10 << 3][0x3c] = 11; inventory[1].irq_line = 11; elcr[1] = 0x08; run();
    assert(!cfg_writes && fn_has(0, 10, 0, "route=kept irq=11"));
    /* An ALi nibble that maps to IRQ 1 is not a PCI route: nothing is made
     * level-triggered and nothing is written. */
    one_link(0x10b9, 0x1533, 0x10b9, 0x1533, 1, 0x0c00); r[0x48] = 0x08; run();
    assert(!cfg_writes && !elcr_writes && fn_has(0, 10, 0, "route=none irq=0 wanted=1 reason=reserved_irq"));
    /* AMD-756: nibbles at 56h; the router is the function the table names. */
    one_link(0x1022, 0x740b, 0x1022, 0x740b, 3, 0x0400); run();
    assert(record("router=AMD756") && r[0x57] == 0x0a && line(0, 10, 0) == 10);
    one_link(0x1022, 0x7413, 0x1022, 0x7413, 2, 0x0400); run();
    assert(record("router=AMD766") && r[0x56] == 0xa0);
    one_link(0x1022, 0x7443, 0x1022, 0x7443, 1, 0x0400); run();
    assert(record("router=AMD768") && r[0x56] == 0x0a);
    /* ITE 8330G (43h, nibbles 1, 0, 2, 3), OPTi (B8h, link's high nibble),
     * Cyrix 5520 (5Ch, pairs swapped), VLSI 82C534 (74h). */
    one_link(0x1283, 0xe886, 0x1283, 0xe886, 1, 0x0400); run();
    assert(record("router=ITE") && r[0x43] == 0xa0);
    one_link(0x1045, 0xc700, 0x1045, 0xc700, 0x30, 0x0400); run();
    assert(record("router=OPTI") && r[0xb9] == 0xa0);
    one_link(0x1078, 0x0002, 0x1078, 0x0002, 1, 0x0400); run();
    assert(record("router=NatSemi") && r[0x5c] == 0xa0);
    one_link(0x1004, 0x0102, 0x1004, 0x0102, 6, 0x0400); run();
    assert(record("router=VLSI 82C534") && r[0x76] == 0xa0);
    /* Intel 82426EX (66h/67h) and the 82375 PCEB's ESC (index 60h-63h
     * behind ESC ID 0Fh at 22h/23h). */
    one_link(0x8086, 0x0486, 0x8086, 0x0486, 2, 0x0400); r[0x67] = 0x80; run();
    assert(record("router=PSC/IB") && r[0x67] == 10);
    one_link(0x8086, 0x0482, 0x8086, 0x0482, 3, 0x0400); pcconf[0x62] = 0x80; run();
    assert(record("router=PCEB/ESC") && pcconf[0x62] == 10 && pcconf[0x02] == 0 && line(0, 10, 0) == 10);
    /* ALi M1487 behind the M1489: index 42h/43h behind lock 03h; the
     * sensitivity register's bit of the link is cleared (level). */
    one_link(0x10b9, 0x1489, 0x10b9, 0x1489, 0x21, 0x0400); pcconf[0x44] = 0x0f; run();
    assert(record("router=FinALi") && pcconf[0x43] == 0x03 && pcconf[0x44] == 0x0d && pcconf[0x03] == 0 && elcr[1] == 0x04);
    /* ServerWorks (C00h/C01h) and PicoPower (24h/26h). */
    one_link(0x1166, 0x0200, 0x1166, 0x0200, 0x1a, 0x0400); run();
    assert(record("router=ServerWorks") && sw[0x1a] == 10 && line(0, 10, 0) == 10);
    one_link(0x1066, 0x0002, 0x1066, 0x0002, 2, 0x0400); run();
    assert(record("router=PicoPower PT86C523") && pico[0x10] == 0xa0 && line(0, 10, 0) == 10);
    /* A table without a compatible router: the first function a handler
     * accepts ("try all"). */
    one_link(0x8086, 0x7110, 0, 0, 0x60, 0x0400); table[8] = 9; table[9] = 0x77; pir_install(0x8000); r[0x60] = 0x80; run();
    assert(record("router=PIIX/ICH at=00:07.0") && r[0x60] == 10);
    /* A named router that is not there, or is not one Linux knows: no
     * router. One IRQ in the bitmap is "guessed"; more are not. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x0c00); table[9] = 0x77; pir_install(0x8000); r[0x60] = 0x80; run();
    assert(record("[pirq] router=none at=00:0e.7 id=0000:0000") && r[0x60] == 0x80 && !cfg_writes);
    assert(fn_has(0, 10, 0, "route=none irq=0 wanted=0 reason=no_router"));
    /* (Linux guesses for a function without a line too: the bitmap's one
     * IRQ becomes its line; no router or ELCR write.) */
    one_link(0x1234, 0x5678, 0x1234, 0x5678, 3, 0x0400); run();
    assert(fn_has(0, 10, 0, "firmware_line=0 readback=0 route=guessed irq=10") && line(0, 10, 0) == 10 && cfg_writes == 1 && !elcr_writes);
    one_link(0x1234, 0x5678, 0x1234, 0x5678, 3, 0x0400);
    cfg[0][10 << 3][0x3c] = 10; inventory[1].irq_line = 10; run();
    assert(record("[pirq] router=none") && fn_has(0, 10, 0, "route=guessed irq=10") && held(10) && !cfg_writes && !elcr_writes);
    one_link(0x1234, 0x5678, 0x1234, 0x5678, 3, 0x0c00);
    cfg[0][10 << 3][0x3c] = 10; inventory[1].irq_line = 10; run();
    assert(fn_has(0, 10, 0, "route=firmware irq=10 wanted=0 reason=no_router") && !held(10) && pci_irq_routed(&inventory[1]));
    /* A hardcoded link (F0h + IRQ). */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0xf5, 0x0020); run();
    assert(line(0, 10, 0) == 5 && fn_has(0, 10, 0, "link=f5") && fn_has(0, 10, 0, "route=hardcoded irq=5") && cfg_writes == 1 && !elcr_writes);
    /* A display adapter's link is never programmed ("!= PCI_CLASS_DISPLAY_VGA"). */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x0c00); r[0x60] = 0x80;
    inventory[1].class_code = 3; inventory[1].subclass = 0; cfg[0][10 << 3][0x3c] = 10; inventory[1].irq_line = 10; run();
    assert(r[0x60] == 0x80 && !cfg_writes && fn_has(0, 10, 0, "route=firmware irq=10 wanted=0 reason=vga_not_assigned"));
}

/* A docking station: the dock's PCI-PCI bridge at 00:0a.0 (bus 3), a second
 * bridge in the dock (03:02.0, bus 4). Only the dock bridge's slot is in
 * the table: the devices behind it use its INTx lines, swizzled. */
static void test_dock(void)
{
    machine();
    add(0, 7, 0, 0x8086, 0x7110, 6, 1, 0, 0);
    bridge(0, 10, 3, 1, 0, 0);
    add(3, 5, 0, 0x10ec, 0x8139, 2, 0, 1, 0);         /* INTA of device 5: (0 + 5) % 4 = INTB of the bridge */
    add(3, 6, 0, 0x1102, 0x0002, 4, 1, 1, 0);         /* INTA of device 6: INTC */
    bridge(3, 2, 4, 1, 0, 0);
    add(4, 3, 0, 0x9004, 0x7178, 1, 0, 2, 0);         /* INTB of 04:03: INTA on bus 3 at device 2, then INTC */
    uint8_t *r = cfg[0][7 << 3];
    memset(r + 0x60, 0x80, 4); r[0x62] = 11; elcr[1] = 0x08;
    pir(0, 7 << 3, 0, 0x8086, 0x7110);
    slot(0, 10 << 3, LINKS(0x60, 0x61, 0x62, 0x63), 0x0e00, 0);
    pir_install(0xfdf0 - 32);
    run();
    assert(fn_has(3, 5, 0, "pin=A entry=00:0a/B link=61") && fn_has(3, 5, 0, "route=programmed irq=9") && r[0x61] == 9 && line(3, 5, 0) == 9);
    assert(fn_has(3, 6, 0, "entry=00:0a/C link=62") && fn_has(3, 6, 0, "route=kept irq=11") && line(3, 6, 0) == 11);
    assert(fn_has(4, 3, 0, "pin=B entry=00:0a/C link=62") && fn_has(4, 3, 0, "route=kept irq=11") && line(4, 3, 0) == 11 && r[0x62] == 11);
    assert(r[0x60] == 0x80 && r[0x63] == 0x80 && elcr[1] == 0x0a);
    /* A CardBus card's function (hot-plugged, its line the bridge's)
     * interrupts through its bridge. */
    struct pci_func *cb = bridge(0, 11, 5, 2, 1, 11);
    struct pci_func card = { .bus = 5, .vendor = 0x10ec, .device = 0x8139, .class_code = 2, .irq_pin = 1, .irq_line = 11 };
    assert(pci_irq_routed(cb) && pci_irq_routed(&card));
    card.irq_line = 10; assert(!pci_irq_routed(&card)); card.irq_line = 11;
    cb->irq_line = 0xff; assert(!pci_irq_routed(&card)); cb->irq_line = 11;
    cb->command = 0x400; assert(!pci_irq_routed(&card)); cb->command = 0;
}

/* A bad checksum, a bad version, an absent table: the firmware's lines are
 * used as they are and nothing is written. */
static void test_no_table(void)
{
    for (unsigned variant = 0; variant < 5; variant++) {
        e500();
        if (variant == 0) bios[0xdf80 + 40]++;                   /* checksum */
        if (variant == 1) { bios[0xdf80 + 4] = 1; bios[0xdf80 + 31]--; }         /* version 1.1, checksum repaired */
        if (variant == 2) memset(bios, 0, sizeof(bios));         /* absent */
        if (variant == 3) { memmove(bios + 0xdf88, bios + 0xdf80, 96); memset(bios + 0xdf80, 0, 8); }     /* not on 16 bytes */
        if (variant == 4) { bios[0xdf80 + 6] = 100; bios[0xdf80 + 31] -= 4; }    /* size not a multiple of 16 */
        run();
        assert(record("[pirq] table=none steering=on elcr=0800") && !cfg_writes && !elcr_writes && !port_writes);
        assert(record_count == 2 + 5 && claim_count == 2);
        assert(fn_has(0, 9, 0, "route=firmware irq=11 wanted=0 reason=no_table") && fn_has(0, 4, 0, "route=none irq=0 wanted=0 reason=no_table"));
        assert(pci_irq_routed(&inventory[7]) && pci_irq_routed(&inventory[6]) && !pci_irq_routed(&inventory[2]));
    }
    /* A table that runs past FFFFFh is not one. */
    e500(); memset(bios, 0, sizeof(bios)); memcpy(bios + 0x10000 - 80, table, 80); run();
    assert(record("[pirq] table=none"));
    /* The last place a table fits, and a table with no entries. */
    e500(); memset(bios, 0, sizeof(bios)); pir_install(0x10000 - 96); run();
    assert(record("[pirq] table=$PIR addr=fffa0"));
    e500(); memset(bios, 0, sizeof(bios)); table_slots = 0; pir_install(0x4000); run();
    assert(record("entries=0") && fn_has(0, 9, 0, "reason=no_entry") && !cfg_writes);
    /* AMI's $IRT (no alignment, no checksum): converted, the router found
     * by its device ID. */
    e500(); memset(bios, 0, sizeof(bios));
    memcpy(bios + 0x3333, "$IRT", 4); bios[0x3337] = 6; bios[0x3338] = 4;
    memcpy(bios + 0x333b, table + 32, 64);
    run();
    assert(record("[pirq] table=$IRT addr=f3333 version=0100 bytes=96 entries=4") && record("router=PIIX/ICH at=00:07.0"));
    assert(cfg[0][7 << 3][0x60] == 5 && line(0, 4, 0) == 5);
}

/* ISA users and the penalties. */
static void test_isa(void)
{
    uint8_t *r = cfg[0][7 << 3];
    /* The logger's UART holds IRQ 4 exclusively: a link that can only take
     * IRQ 4 stays unrouted. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x0010); r[0x60] = 0x80;
    (void)registry_claim(RES_IRQ, 4, 5, "uart", false);
    run();
    assert(r[0x60] == 0x80 && !cfg_writes && !elcr_writes && fn_has(0, 10, 0, "route=none irq=0 wanted=0 reason=no_irq") && !conflicts);
    assert(!pci_irq_routed(&inventory[1]));
    /* With IRQ 3 beside it, the link takes 3 (both carry the serial
     * penalty; 4 cannot be requested). */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x0018); r[0x60] = 0x80;
    (void)registry_claim(RES_IRQ, 4, 5, "uart", false);
    run();
    assert(r[0x60] == 3 && line(0, 10, 0) == 3 && elcr[0] == 0x08 && held(3) && !held(4));
    /* Linux's legacy penalties: 3, 4, 6, 7 and 12 lose to a free IRQ. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x14d8); r[0x60] = 0x80; run();
    assert(r[0x60] == 10);
    /* 14 and 15 are the last choice, and not at all for a compatibility-
     * mode IDE channel; a native-mode controller frees them. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0xc000); r[0x60] = 0x80;
    add(0, 7, 1, 0x8086, 0x7111, 1, 1, 0, 0)->prog_if = 0x80;
    run();
    assert(r[0x60] == 0x80 && fn_has(0, 10, 0, "route=none"));
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0xc000); r[0x60] = 0x80;
    add(0, 7, 1, 0x8086, 0x7111, 1, 1, 0, 0)->prog_if = 0x81;      /* primary native: 14 is free */
    run();
    assert(r[0x60] == 14 && elcr[1] == 0x40);
    /* IRQ 8 and 13 are never a PCI line (82371AB 4.1.10), whatever the
     * bitmap says. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x2107); r[0x60] = 0x80; run();
    assert(r[0x60] == 0x80 && !cfg_writes && !elcr_writes);
    /* The table's PCI-exclusive IRQs: the others carry a penalty. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x0e20); r[0x60] = 0x80;
    table[10] = 0x00; table[11] = 0x0c; pir_install(0x8000);
    run();
    assert(r[0x60] == 10);
    /* An IRQ a PCI function already uses loses its ISA penalty and gains
     * one per function: two unrouted links spread over two IRQs. */
    machine();
    add(0, 7, 0, 0x8086, 0x7110, 6, 1, 0, 0);
    add(0, 8, 0, 0x10ec, 0x8139, 2, 0, 1, 0);
    add(0, 9, 0, 0x10ec, 0x8139, 2, 0, 1, 0);
    add(0, 10, 0, 0x1102, 0x0002, 4, 1, 1, 5);
    r[0x60] = 0x80; r[0x61] = 0x80; r[0x62] = 5; elcr[0] = 0x20;
    pir(0, 7 << 3, 0, 0x8086, 0x7110);
    slot(0, 8 << 3, LINKS(0x60, 0, 0, 0), 0x0e20, 1);
    slot(0, 9 << 3, LINKS(0x61, 0, 0, 0), 0x0e20, 2);
    slot(0, 10 << 3, LINKS(0x62, 0, 0, 0), 0x0e20, 3);
    pir_install(0x100);
    run();
    assert(r[0x60] == 9 && r[0x61] == 10 && r[0x62] == 5 && elcr[0] == 0x20 && elcr[1] == 0x06);
    /* The firmware's line and the link disagree: Linux "IRQ routing
     * conflict: have IRQ 5, want IRQ 11": the function keeps its line, and
     * the line is not claimed as steered. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x0e20); r[0x60] = 11; elcr[1] = 0x08;
    cfg[0][10 << 3][0x3c] = 5; inventory[1].irq_line = 5;
    run();
    assert(r[0x60] == 11 && line(0, 10, 0) == 5 && !cfg_writes && fn_has(0, 10, 0, "route=conflict irq=5 wanted=11") && !held(5) && !held(11));
    /* A line outside the bitmap is kept and flagged ("IRQ %d doesn't match
     * PIRQ mask"). */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x0c00); r[0x60] = 5; elcr[0] = 0x20;
    cfg[0][10 << 3][0x3c] = 5; inventory[1].irq_line = 5;
    run();
    assert(fn_has(0, 10, 0, "route=kept irq=5") && fn_has(0, 10, 0, "mask_mismatch=1") && !cfg_writes && !elcr_writes);
    /* A kept route on a line the firmware left edge-triggered becomes
     * level (Linux "found": elcr_set_level_irq), once. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x0c00); r[0x60] = 11;
    cfg[0][10 << 3][0x3c] = 11; inventory[1].irq_line = 11;
    run();
    assert(elcr[1] == 0x08 && elcr_writes == 1 && !cfg_writes);
    /* A kept route on a line an exclusive owner holds: no holder claim and
     * no registry conflict. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x0018); r[0x60] = 4; elcr[0] = 0x10;
    cfg[0][10 << 3][0x3c] = 4; inventory[1].irq_line = 4;
    (void)registry_claim(RES_IRQ, 4, 5, "uart", false);
    run();
    assert(fn_has(0, 10, 0, "route=kept irq=4") && fn_has(0, 10, 0, "claim=exclusive_owner") && !held(4) && !conflicts);
}

/* QEMU's PIIX3 as SeaBIOS leaves it: PIRQA-D = 10, 10, 11, 11, ELCR 0C00h,
 * a six-entry table (devices 1-6, links rotating from 60h), each
 * function's line by (device - 1 + pin - 1) & 3. */
static void qemu(unsigned router_device)
{
    static const uint8_t irqs[4] = { 10, 10, 11, 11 };
    machine();
    g_boot.flags = CBI_F_SMBIOS_QEMU;
    add(0, 0, 0, 0x8086, 0x1237, 6, 0, 0, 0);
    add(0, 1, 0, 0x8086, router_device, 6, 1, 0, 0);
    add(0, 1, 1, 0x8086, 0x7010, 1, 1, 0, 0)->prog_if = 0x80;
    add(0, 1, 2, 0x8086, 0x7020, 12, 3, 4, irqs[(1 - 1 + 4 - 1) & 3]);
    add(0, 1, 3, 0x8086, 0x7113, 6, 0x80, 1, 9);                 /* ACPI: SCI on 9, not a PIRQ */
    add(0, 2, 0, 0x1234, 0x1111, 3, 0, 0, 0);
    add(0, 3, 0, 0x8086, 0x100e, 2, 0, 1, irqs[(3 - 1) & 3]);
    add(0, 4, 0, 0x8086, 0x2415, 4, 1, 1, irqs[(4 - 1) & 3]);
    add(0, 5, 0, 0x10ec, 0x8139, 2, 0, 1, irqs[(5 - 1) & 3]);
    add(0, 8, 0, 0x1af4, 0x1000, 2, 0, 1, irqs[(8 - 1) & 3]);    /* beyond the table's six slots */
    memcpy(cfg[0][1 << 3] + 0x60, irqs, 4);
    elcr[1] = 0x0c;
    pir(0, 1 << 3, 0, 0x8086, 0x122e);
    for (unsigned dev = 1; dev <= 6; dev++)
        slot(0, dev << 3, LINKS((uint8_t)(0x60 + ((dev - 1) & 3)), (uint8_t)(0x60 + (dev & 3)), (uint8_t)(0x60 + ((dev + 1) & 3)),
                                (uint8_t)(0x60 + ((dev + 2) & 3))), 0xdef8, dev - 1);
    pir_install(0x5b00);
}
/* The T23 shape (i830MP, ICH3-M 82801CAM at 00:1f.0): every link on IRQ 11,
 * the USB controllers on PIRQA/D/C, audio and modem on PIRQB, the LAN on
 * PIRQE behind the hub bridge, the CardBus sockets and the mini-PCI slot
 * on bus 2. */
static void t23(void)
{
    machine();
    add(0, 0, 0, 0x8086, 0x3575, 6, 0, 0, 0);
    bridge(0, 1, 1, 1, 0, 0);
    add(0, 29, 0, 0x8086, 0x2482, 12, 3, 1, 11);
    add(0, 29, 1, 0x8086, 0x2484, 12, 3, 2, 11);
    add(0, 29, 2, 0x8086, 0x2487, 12, 3, 3, 11);
    bridge(0, 30, 2, 1, 0, 0);
    add(0, 31, 0, 0x8086, 0x248c, 6, 1, 0, 0);
    add(0, 31, 1, 0x8086, 0x248a, 1, 1, 1, 0xff)->prog_if = 0x8a;     /* compatibility mode; pin A, no line */
    add(0, 31, 3, 0x8086, 0x2483, 12, 5, 2, 11);
    add(0, 31, 5, 0x8086, 0x2485, 4, 1, 2, 11);
    add(0, 31, 6, 0x8086, 0x2486, 7, 3, 2, 11);
    add(1, 0, 0, 0x5333, 0x8c2e, 3, 0, 1, 11);
    struct pci_func *cb0 = add(2, 0, 0, 0x104c, 0xac55, 6, 7, 1, 11), *cb1 = add(2, 0, 1, 0x104c, 0xac55, 6, 7, 2, 11);
    cb0->header_type = cb1->header_type = 2;
    cfg[2][0][0x19] = 3; cfg[2][1][0x19] = 7;
    add(2, 8, 0, 0x8086, 0x1031, 2, 0, 1, 11);
    uint8_t *r = cfg[0][31 << 3];
    memset(r + 0x60, 11, 4); memset(r + 0x68, 0x80, 4); r[0x68] = 11;
    elcr[1] = 0x08;
    pir(0, 31 << 3, 0, 0x8086, 0x248c);
    slot(0, 29 << 3, LINKS(0x60, 0x63, 0x62, 0), 0x0e20, 0);
    slot(0, 31 << 3, LINKS(0x62, 0x61, 0, 0), 0x0e20, 0);
    slot(0, 1 << 3, LINKS(0x60, 0x61, 0, 0), 0x0e20, 0);
    slot(2, 0 << 3, LINKS(0x60, 0x61, 0, 0), 0x0e20, 0);
    slot(2, 8 << 3, LINKS(0x68, 0, 0, 0), 0x0e20, 0);
    pir_install(0xe5a0);
}
static void snapshot_check(void (*build)(void), const char *name)
{
    static uint8_t before[BUSES][256][256];
    static struct pci_func lines[40];
    build();
    memcpy(before, cfg, sizeof(cfg));
    memcpy(lines, inventory, sizeof(lines));
    uint8_t e0 = elcr[0], e1 = elcr[1];
    run();
    /* The compatibility-mode IDE function of the ICH has a pin and no line:
     * its link (kept) gives it one, in 3Ch and the inventory. That is the
     * only write on these machines; the router and the ELCR are untouched. */
    for (unsigned b = 0; b < BUSES; b++)
        for (unsigned d = 0; d < 256; d++)
            for (unsigned o = 0; o < 256; o++)
                if (cfg[b][d][o] != before[b][d][o]) assert(o == 0x3c && before[b][d][o] == 0xff);
    for (unsigned i = 0; i < functions; i++)
        assert(inventory[i].irq_line == lines[i].irq_line || lines[i].irq_line == 0xff);
    assert(elcr[0] == e0 && elcr[1] == e1 && !elcr_writes && !port_writes);
    assert(!records_with("route=programmed"));
    printf("  %s: %u functions, %u config writes, router and ELCR unchanged\n", name, functions, cfg_writes);
}
static void qemu_piix3(void) { qemu(0x7000); }
static void qemu_piix4(void) { qemu(0x7110); }
static void test_kept(void)
{
    snapshot_check(qemu_piix3, "QEMU PIIX3");
    assert(!cfg_writes && record("router=PIIX/ICH at=00:01.0 id=8086:7000"));
    assert(fn_has(0, 3, 0, "link=62") && fn_has(0, 3, 0, "route=kept irq=11") && fn_has(0, 5, 0, "link=60") && fn_has(0, 5, 0, "route=kept irq=10"));
    assert(fn_has(0, 1, 2, "pin=D entry=00:01/D link=63") && fn_has(0, 1, 2, "route=kept irq=11"));
    /* The power-management function's line (9, the SCI) is not its slot's
     * link (PIRQA, 10): its line stays, as Linux leaves it. */
    assert(fn_has(0, 1, 3, "route=conflict irq=9 wanted=10") && inventory[4].irq_line == 9 && records_with("route=conflict") == 1);
    assert(fn_has(0, 8, 0, "route=firmware irq=11 wanted=0 reason=no_entry"));
    assert(held(10) && held(11) && !held(9));
    for (unsigned i = 0; i < functions; i++) assert(pci_irq_routed(&inventory[i]) == (inventory[i].irq_pin != 0));
    snapshot_check(qemu_piix4, "QEMU PIIX4");
    assert(!cfg_writes && record("router=PIIX/ICH at=00:01.0 id=8086:7110"));

    snapshot_check(t23, "T23 (ICH3-M)");
    assert(record("router=PIIX/ICH at=00:1f.0 id=8086:248c") && record("kept=11 programmed=0 other=0 unrouted=0"));
    assert(!records_with("route=conflict"));
    assert(fn_has(0, 29, 1, "pin=B entry=00:1d/B link=63") && fn_has(0, 29, 1, "route=kept irq=11"));
    assert(fn_has(2, 8, 0, "entry=02:08/A link=68") && fn_has(2, 8, 0, "route=kept irq=11"));
    assert(fn_has(2, 0, 1, "pin=B entry=02:00/B link=61") && fn_has(2, 0, 1, "route=kept irq=11"));
    /* The only write: the IDE function's Interrupt Line (it had none). */
    assert(cfg_writes == 1 && wrote(0, 31 << 3 | 1, 0x3c, 11) && fn_has(0, 31, 1, "firmware_line=255 readback=11 route=kept irq=11"));
    assert(held(11) && claim_count == 3);
    for (unsigned i = 0; i < functions; i++) assert(pci_irq_routed(&inventory[i]) == (inventory[i].irq_pin != 0));

    /* Any machine whose firmware routed every link and gave every function
     * its link's IRQ is left exactly as it was: 2000 generated machines
     * (PIIX4 or ICH, random slots, links, IRQs and bitmaps). */
    uint32_t seed = 0x1234567;
    unsigned checked = 0;
    for (unsigned round = 0; round < 2000; round++) {
#define RND() (seed = seed * 1664525u + 1013904223u, seed >> 8)
        static const uint8_t valid[] = { 3, 4, 5, 6, 7, 9, 10, 11, 12, 14, 15 };
        bool ich = RND() & 1;
        unsigned rdev = ich ? 31 : 7, nlinks = ich ? 8 : 4;
        uint8_t route[8];
        machine();
        add(0, rdev, 0, 0x8086, ich ? 0x24c0 : 0x7110, 6, 1, 0, 0);
        uint8_t *r = cfg[0][rdev << 3];
        for (unsigned l = 0; l < nlinks; l++) {
            route[l] = valid[RND() % ARRAY_SIZE(valid)];
            r[l < 4 ? 0x60 + l : 0x68 + l - 4] = route[l];
            elcr[route[l] >> 3] |= (uint8_t)(1u << (route[l] & 7));
        }
        pir(0, rdev << 3, RND() & 0xdef8, 0x8086, ich ? 0x24c0 : 0x7110);
        unsigned devices = 1 + RND() % 6;
        for (unsigned d = 0; d < devices; d++) {
            unsigned dev = 8 + d, l[4];
            uint8_t links[4];
            for (unsigned k = 0; k < 4; k++) { l[k] = RND() % nlinks; links[k] = (uint8_t)(l[k] < 4 ? 0x60 + l[k] : 0x68 + l[k] - 4); }
            slot(0, dev << 3, links, RND() & 0xffff, d + 1);
            unsigned fns = 1 + RND() % 3;
            for (unsigned fn = 0; fn < fns; fn++) {
                unsigned pin = 1 + RND() % 4;
                add(0, dev, fn, 0x10ec, 0x8139, 2, 0, pin, route[l[pin - 1]]);
            }
        }
        pir_install(16 * (RND() % 4000));
        static struct pci_func saved[40];
        memcpy(saved, inventory, sizeof(saved));
        uint8_t e0 = elcr[0], e1 = elcr[1];
        run();
        assert(!cfg_writes && !elcr_writes && !port_writes && elcr[0] == e0 && elcr[1] == e1);
        for (unsigned i = 0; i < functions; i++) assert(inventory[i].irq_line == saved[i].irq_line);
        assert(!records_with("route=programmed") && !records_with("route=conflict") && !records_with("route=none"));
        checked++;
    }
    printf("  generated routed machines: %u, no write on any\n", checked);
}

/* The record count is bounded by the function count and a 32-entry cap. */
static void test_records(void)
{
    machine();
    add(0, 7, 0, 0x8086, 0x7110, 6, 1, 0, 0);
    for (unsigned d = 8; d < 31; d++) add(0, d, 0, 0x10ec, 0x8139, 2, 0, 1, 11);
    memset(cfg[0][7 << 3] + 0x60, 11, 4); elcr[1] = 0x08;
    pir(0, 7 << 3, 0, 0x8086, 0x7110);
    for (unsigned d = 0; d < 40; d++) slot(d < 23 ? 0 : 1, ((d < 23 ? 8 + d : d) << 3) & 0xff, LINKS(0x60, 0x61, 0x62, 0x63), 0x0e00, d);
    pir_install(0x2000);
    run();
    assert(records_with("[pirq] entry=") == 32 && record("[pirq] entries_omitted=8") && records_with("[pirq] fn=") == 23);
    assert(record_count == 2 + 32 + 1 + 23 + 1 && !cfg_writes);
    /* More functions than the inventory holds are not walked. */
    assert(functions == 24);
    /* pci_irq_routed's own limits. */
    struct pci_func p = inventory[1];
    assert(pci_irq_routed(&p));
    p.command = 0x400; assert(!pci_irq_routed(&p)); p.command = 0;
    p.irq_pin = 0; assert(!pci_irq_routed(&p)); p.irq_pin = 5; assert(!pci_irq_routed(&p)); p.irq_pin = 4;
    for (unsigned l = 0; l < 256; l++) {
        p.irq_line = (uint8_t)l;
        assert(pci_irq_routed(&p) == (l < 16 && l != 0 && l != 1 && l != 2 && l != 8 && l != 13));
    }
    assert(!pci_irq_routed(NULL));
}

int main(void)
{
    test_e500();
    test_ich();
    test_via();
    test_sis();
    test_other_routers();
    test_dock();
    test_no_table();
    test_isa();
    test_kept();
    test_records();
    puts("PCI interrupt steering: E500 shape (unrouted CardBus links and e100 programmed, USB kept, Safe mode read-only), "
         "ICH, VIA, SiS, ALi, AMD and the other Linux routers, compatible-router entry, docking-station bridges, "
         "bad/absent tables and $IRT, ISA conflicts and penalties, QEMU PIIX3/PIIX4 and T23 routes kept, bounded records PASS");
}
