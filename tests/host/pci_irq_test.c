/* fx-pirq: PCI interrupt steering (src/kernel/core/pci_irq.c) on modelled
 * machines: a BIOS area with $PIR/$IRT tables, configuration mechanism #1,
 * the ELCR pair, the routers' own ports, the registry's inventory and IRQ
 * claims. Every write to the model is counted, so "kept bit for bit" is a
 * count of zero and an unchanged configuration space. The machine shapes are models built from the public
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
static uint8_t bios[65536], lowmem[0x500], elcr[2], cfg[BUSES][256][256];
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
    if (port == 0xcf8) { assert(!flags); return address; }      /* the selector, saved around a resume */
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

/* The BIOS area F0000h-FFFFFh and the first 500h bytes (the BIOS data area). */
#define P2V(p) ((void *)((p) >= 0xf0000 ? bios + ((p) - 0xf0000) : lowmem + (p)))
#include "../../src/kernel/core/pci_irq.c"

/* ---- machine builder ---- */
static uint8_t table[32 + 40 * 16];
static unsigned table_slots;
static void machine(void)
{
    memset(bios, 0, sizeof(bios)); memset(lowmem, 0, sizeof(lowmem)); memset(cfg, 0xff, sizeof(cfg)); memset(elcr, 0, sizeof(elcr));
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
/* A firmware resume: the records of the resume alone. */
static void resume(void)
{
    cfg_writes = elcr_writes = port_writes = 0; record_count = 0;
    pci_irq_resume();
    assert(flags == 0x200 && record_count <= 1);
}
/* The claims i8042.c acquire() and biosvm.c claim_input() refuse (any
 * reservation on IRQ 1 or 12 that is not their own firmware lease), and
 * the exclusive claim ata.c claim_channel() makes for a compatibility-mode
 * channel: after steering they must still succeed. */
static bool legacy_owners_can_claim(void)
{
    for (unsigned i = 0; i < claim_count; i++)
        if (claims[i].type == RES_IRQ && (claims[i].start == 1 || claims[i].start == 12)) return false;
    unsigned before = claim_count, refused = conflicts;
    bool ok = registry_claim(RES_IRQ, 12, 13, "i8042", false) >= 0 && registry_claim(RES_IRQ, 14, 15, "ata0", false) >= 0 &&
              registry_claim(RES_IRQ, 15, 16, "ata1", false) >= 0;
    claim_count = before; conflicts = refused;
    return ok;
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
    /* CardBus socket 0: PIRQA had no route and the function no line. The
     * display on the same link has the firmware's line 11, which the
     * bitmap allows: the link takes it (round 2, F8), not a bitmap choice
     * that would leave the display in conflict. */
    assert(r[0x60] == 11 && line(0, 4, 0) == 11 && wrote(0, 4 << 3, 0x3c, 11));
    assert(fn_has(0, 4, 0, "pin=A entry=00:04/A link=60 mask=0e20 firmware_line=255 readback=0 route=programmed irq=11"));
    /* Socket 1: PIRQB, no sibling with a line: the bitmap's IRQ with the
     * lowest penalty. IRQ 5 carries the typical-ISA penalty (round 2, F3:
     * an ISA Sound Blaster), 11 four functions: 9. */
    assert(r[0x61] == 9 && line(0, 4, 1) == 9 && fn_has(0, 4, 1, "route=programmed irq=9"));
    /* e100: the firmware's line 11 on unrouted PIRQC: the link is
     * programmed with the function's own line (Linux "assigned" with
     * newirq = dev->irq), and 3Ch is not rewritten. */
    assert(r[0x62] == 11 && line(0, 9, 0) == 11 && !wrote(0, 9 << 3, 0x3c, 11));
    assert(fn_has(0, 9, 0, "firmware_line=11 readback=0 route=programmed irq=11"));
    /* The display behind the AGP bridge: INTA of device 0 on bus 1 is INTA
     * of the bridge's slot (swizzle), link PIRQA, programmed above to the
     * display's own line: no conflict. */
    assert(line(1, 0, 0) == 11 && fn_has(1, 0, 0, "entry=00:01/A link=60") && fn_has(1, 0, 0, "route=programmed irq=11 wanted=0"));
    assert(!records_with("route=conflict"));
    /* Level in the ELCR for every routed IRQ; IRQ 5 and the IDE lines
     * untouched. */
    assert(elcr[0] == 0x00 && elcr[1] == 0x0a);
    assert(held(9) && held(11) && !held(5) && !held(10) && !conflicts && legacy_owners_can_claim());
    assert(record("[pirq] table=$PIR addr=fdf80 version=0100 bytes=96 entries=4 exclusive=0000 compatible=8086:7110 router_at=00:07.0"));
    assert(record("[pirq] router=PIIX/ICH at=00:07.0 id=8086:7110 steering=on elcr=0800 legacy_isa=0000"));
    assert(records_with("[pirq] entry=") == 4 && record("[pirq] entry=0 dev=00:04.0 slot=0 a=60/0e20 b=61/0e20 c=00/0e20 d=00/0e20"));
    assert(record("[pirq] done kept=1 programmed=4 other=0 unrouted=0 writes=6 held=0a00 elcr=0800->0a00"));
    assert(cfg_writes == 5 && elcr_writes == 1);
    /* Every function is usable now, the CardBus bridges included. */
    for (unsigned i = 0; i < functions; i++)
        assert(pci_irq_routed(&inventory[i]) == (inventory[i].irq_pin != 0));
    /* A second boot of the same state changes nothing. */
    run();
    assert(!cfg_writes && !elcr_writes && r[0x60] == 11 && r[0x61] == 9 && r[0x62] == 11 && r[0x63] == 11);
    assert(fn_has(0, 4, 0, "route=kept irq=11") && fn_has(0, 9, 0, "route=kept irq=11"));

    /* Safe mode: the same machine, records only (round 2, F6). Nothing
     * written, no holder in the registry, the inventory as the firmware
     * left it; the records say what steering would have programmed. */
    e500(); g_boot.flags = CBI_F_SAFE_MODE; run();
    r = cfg[0][7 << 3];
    assert(!cfg_writes && !elcr_writes && r[0x60] == 0x80 && r[0x62] == 0x80 && elcr[1] == 0x08);
    assert(line(0, 4, 0) == 0xff && line(0, 9, 0) == 11 && line(0, 7, 2) == 11);
    assert(fn_has(0, 4, 0, "route=none irq=0 wanted=11 reason=safe_mode") && fn_has(0, 4, 0, "claim=none"));
    assert(fn_has(0, 9, 0, "route=firmware irq=11 wanted=11 reason=safe_mode"));
    assert(fn_has(0, 7, 2, "route=kept irq=11 wanted=0 reason=ok") && fn_has(0, 7, 2, "claim=none"));
    assert(claim_count == 2 && !held(11) && record("held=0000"));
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
    assert(cfg[0][7 << 3][0x60] == 11 && line(0, 4, 0) == 11);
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
    /* A link that reads back a line an exclusive owner holds: the function
     * keeps the firmware's line, and nothing else happens: no holder claim,
     * no registry conflict, no ELCR write (round 2, F2). */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x0018); r[0x60] = 4;
    cfg[0][10 << 3][0x3c] = 4; inventory[1].irq_line = 4;
    (void)registry_claim(RES_IRQ, 4, 5, "uart", false);
    run();
    assert(fn_has(0, 10, 0, "route=firmware irq=4 wanted=4 reason=legacy_owner") && fn_has(0, 10, 0, "claim=none"));
    assert(!held(4) && !conflicts && !elcr_writes && !cfg_writes && elcr[0] == 0);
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
    /* Bit for bit: no configuration byte of any function, no ELCR bit and
     * no line of the inventory changes (round 2, F7: the compatibility-mode
     * IDE function of the ICH, which has a pin and no line, is not given
     * its link's IRQ). */
    assert(!memcmp(cfg, before, sizeof(cfg)) && !cfg_writes);
    for (unsigned i = 0; i < functions; i++) assert(inventory[i].irq_line == lines[i].irq_line);
    assert(elcr[0] == e0 && elcr[1] == e1 && !elcr_writes && !port_writes);
    assert(!records_with("route=programmed") && record(" writes=0 ") && legacy_owners_can_claim());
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
    assert(record("router=PIIX/ICH at=00:1f.0 id=8086:248c") && record("kept=10 programmed=0 other=0 unrouted=1 writes=0 held=0800 elcr=0800->0800"));
    assert(!records_with("route=conflict"));
    assert(fn_has(0, 29, 1, "pin=B entry=00:1d/B link=63") && fn_has(0, 29, 1, "route=kept irq=11"));
    assert(fn_has(2, 8, 0, "entry=02:08/A link=68") && fn_has(2, 8, 0, "route=kept irq=11"));
    assert(fn_has(2, 0, 1, "pin=B entry=02:00/B link=61") && fn_has(2, 0, 1, "route=kept irq=11"));
    /* No write at all. The compatibility-mode IDE function (pin A, no
     * line) is recorded with its link's IRQ and left alone: its channels
     * interrupt on 14 and 15, and ata.c reads the PCI line only for a
     * native-mode channel. It is the one `unrouted` function. */
    assert(!cfg_writes && cfg[0][31 << 3 | 1][0x3c] == 0xff && inventory[7].irq_line == 0xff);
    assert(fn_has(0, 31, 1, "firmware_line=255 readback=11 route=none irq=0 wanted=11 reason=compat_ide") && fn_has(0, 31, 1, "claim=none"));
    assert(held(11) && claim_count == 3);
    for (unsigned i = 0; i < functions; i++) assert(pci_irq_routed(&inventory[i]) == (inventory[i].irq_pin != 0 && i != 7));
    /* A firmware resume that kept its routes: nothing is written. */
    resume();
    assert(!cfg_writes && !elcr_writes && record("[pirq] resume links=5 reapplied=0 mismatch=0 refused=0 lines=0 writes=0 elcr=0800->0800"));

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
        /* A link the firmware left on 12, 14 or 15 is not adopted: the
         * functions keep their lines and the legacy owners their IRQs. */
        assert(!held(12) && !held(14) && !held(15) && legacy_owners_can_claim());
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
    /* Round 3, N6: nor a legacy owner's line. This machine has no IDE
     * function, so 14 and 15 are the ISA channels'; 12 is the PS/2
     * controller's (test_routed_legacy has the other cases). */
    for (unsigned l = 0; l < 256; l++) {
        p.irq_line = (uint8_t)l;
        assert(pci_irq_routed(&p) == (l < 16 && l != 0 && l != 1 && l != 2 && l != 8 && l != 13 && l != 12 && l != 14 && l != 15));
    }
    assert(!pci_irq_routed(NULL));
}


/* ---- round 2: the independent review's findings (docs/directives/fx-pirq.md) ---- */

/* A PIIX4 desktop: USB on PIRQD, one slot card on PIRQA. */
static uint8_t *desktop(unsigned usb_line, unsigned card_line)
{
    machine();
    add(0, 0, 0, 0x8086, 0x7190, 6, 0, 0, 0);
    add(0, 7, 0, 0x8086, 0x7110, 6, 1, 0, 0);
    add(0, 7, 2, 0x8086, 0x7112, 12, 3, 4, usb_line);
    add(0, 9, 0, 0x10ec, 0x8139, 2, 0, 1, card_line);
    uint8_t *r = cfg[0][7 << 3];
    memset(r + 0x60, 0x80, 4);
    pir(0, 7 << 3, 0, 0x8086, 0x7110);
    slot(0, 7 << 3, LINKS(0, 0, 0, 0x63), 0xdef8, 0);
    slot(0, 9 << 3, LINKS(0x60, 0x61, 0x62, 0x63), 0xdef8, 1);
    pir_install(0xd000);
    return r;
}

/* F1: IRQ 12 is the PS/2 controller's. i8042.c and the firmware-input
 * fallback refuse any other reservation on IRQ 1 or 12 and then fail
 * whole, keyboard included. */
static void test_irq12(void)
{
    /* The firmware routed PIRQD to 12 (no PS/2 mouse at POST): the USB
     * function keeps its line; no holder, no ELCR write, no line for a
     * function that had none. */
    uint8_t *r = desktop(12, 10);
    add(0, 10, 0, 0x1274, 0x1371, 4, 1, 1, 0xff);
    slot(0, 10 << 3, LINKS(0x63, 0x60, 0x61, 0x62), 0xdef8, 2); pir_install(0xd000);
    r[0x60] = 10; r[0x63] = 12; elcr[1] = 0x14;
    run();
    assert(fn_has(0, 7, 2, "firmware_line=12 readback=12 route=firmware irq=12 wanted=12 reason=legacy_owner") && fn_has(0, 7, 2, "claim=none"));
    assert(fn_has(0, 10, 0, "route=none irq=0 wanted=12 reason=legacy_owner") && line(0, 10, 0) == 0xff);
    assert(fn_has(0, 9, 0, "route=kept irq=10") && held(10) && !held(12));
    assert(!cfg_writes && !elcr_writes && elcr[1] == 0x14 && r[0x63] == 12 && legacy_owners_can_claim());
    assert(record("held=0400"));
    /* The same with the ELCR bit still edge: it stays edge. */
    r = desktop(12, 10); r[0x60] = 10; r[0x63] = 12; elcr[1] = 0x04;
    run();
    assert(elcr[1] == 0x04 && !elcr_writes && !held(12) && legacy_owners_can_claim());
    /* An unrouted link whose bitmap offers only 12 is not programmed, and a
     * function's own line 12 is not programmed into its link. */
    r = desktop(11, 0xff); r[0x63] = 11; elcr[1] = 0x08;
    table[32 + 16 + 3] = 0x00; table[32 + 16 + 4] = 0x10; pir_install(0xd000);     /* the card's INTA bitmap: 1000h */
    run();
    assert(r[0x60] == 0x80 && fn_has(0, 9, 0, "route=none irq=0 wanted=0 reason=no_irq") && !cfg_writes && !held(12));
    r = desktop(11, 12); r[0x63] = 11; elcr[1] = 0x08;
    run();
    assert(r[0x60] == 0x80 && elcr[1] == 0x08 && !cfg_writes && !elcr_writes && !held(12));
    assert(fn_has(0, 9, 0, "route=firmware irq=12 wanted=12 reason=legacy_owner") && legacy_owners_can_claim());
    /* A hardcoded link to 12 and a one-IRQ bitmap without a router: the
     * same refusal. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0xfc, 0x1000); run();
    assert(fn_has(0, 10, 0, "route=none irq=0 wanted=12 reason=legacy_owner") && line(0, 10, 0) == 0 && !cfg_writes && !held(12));
    one_link(0x1234, 0x5678, 0x1234, 0x5678, 3, 0x1000); run();
    assert(fn_has(0, 10, 0, "route=none irq=0") && line(0, 10, 0) == 0 && !cfg_writes && !held(12));
}

/* F2: IRQ 14 and 15 belong to the IDE channels unless the inventory proves
 * the channel native. ata.c claims a compatibility-mode channel's IRQ
 * exclusively; a level ELCR bit or a holder on it loses the boot disk. */
static void test_ide_irqs(void)
{
    /* The review's probe A: a VIA 686 whose compatibility-mode IDE function
     * has pin A and firmware line 14, on a link the router leaves unrouted,
     * with a slot card on the same link. The card gets another IRQ; 14
     * stays edge, unheld, and the IDE function's 3Ch is not written. */
    machine();
    add(0, 0, 0, 0x1106, 0x0305, 6, 0, 0, 0);
    add(0, 7, 0, 0x1106, 0x0686, 6, 1, 0, 0);
    add(0, 7, 1, 0x1106, 0x0571, 1, 1, 1, 14)->prog_if = 0x8a;
    add(0, 7, 2, 0x1106, 0x3038, 12, 3, 4, 11);
    add(0, 9, 0, 0x10ec, 0x8139, 2, 0, 1, 0xff);
    uint8_t *r = cfg[0][7 << 3];
    r[0x55] = 0x00; r[0x56] = 0x00; r[0x57] = 0xb0;
    elcr[1] = 0x08;
    pir(0, 7 << 3, 0, 0x1106, 0x0686);
    slot(0, 7 << 3, LINKS(1, 2, 3, 4), 0xdef8, 0);
    slot(0, 9 << 3, LINKS(1, 2, 3, 4), 0xdef8, 1);
    pir_install(0xd000);
    run();
    assert(r[0x55] == 0x90 && line(0, 9, 0) == 9 && fn_has(0, 9, 0, "route=programmed irq=9"));
    assert(fn_has(0, 7, 1, "firmware_line=14 readback=0 route=firmware irq=14 wanted=0 reason=compat_ide") && fn_has(0, 7, 1, "claim=none"));
    assert(cfg[0][7 << 3 | 1][0x3c] == 14 && !wrote(0, 7 << 3 | 1, 0x3c, 9) && inventory[2].irq_line == 14);
    assert(elcr[1] == 0x0a && !held(14) && held(9) && held(11) && legacy_owners_can_claim());
    /* The review's probe E: a link that reads back 14 with the ELCR bit
     * edge, a compatibility-mode IDE controller present. Nothing is
     * adopted: no ELCR write, no line, no holder. */
    r = desktop(11, 0xff); r[0x60] = 14; r[0x63] = 11; elcr[1] = 0x08;
    add(0, 7, 1, 0x8086, 0x7111, 1, 1, 0, 0)->prog_if = 0x80;
    run();
    assert(fn_has(0, 9, 0, "readback=14 route=none irq=0 wanted=14 reason=legacy_owner") && fn_has(0, 9, 0, "claim=none"));
    assert(elcr[1] == 0x08 && !elcr_writes && !cfg_writes && line(0, 9, 0) == 0xff && !held(14) && legacy_owners_can_claim());
    /* The same readback, 15, and no IDE function in the inventory at all:
     * ata.c then probes the ISA channels and claims 14 and 15. */
    r = desktop(11, 0xff); r[0x60] = 15; r[0x63] = 11; elcr[1] = 0x08;
    run();
    assert(fn_has(0, 9, 0, "wanted=15 reason=legacy_owner") && elcr[1] == 0x08 && !cfg_writes && !held(15) && legacy_owners_can_claim());
    /* A function's own firmware line 14 or 15 on an unrouted link is not
     * programmed into the link (Linux "assigned" with dev->irq). */
    for (unsigned irq = 14; irq <= 15; irq++) {
        r = desktop(11, irq); r[0x63] = 11; elcr[1] = 0x08;
        add(0, 7, 1, 0x8086, 0x7111, 1, 1, 0, 0)->prog_if = 0x80;
        run();
        assert(r[0x60] == 0x80 && elcr[1] == 0x08 && !cfg_writes && !elcr_writes && !held(irq) && legacy_owners_can_claim());
        assert(fn_has(0, 9, 0, irq == 14 ? "route=firmware irq=14 wanted=14 reason=legacy_owner" : "route=firmware irq=15 wanted=15 reason=legacy_owner"));
    }
    /* A bitmap of 14 and 15 only, no IDE function: not programmed. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0xc000); cfg[0][7 << 3][0x60] = 0x80; run();
    assert(cfg[0][7 << 3][0x60] == 0x80 && fn_has(0, 10, 0, "route=none") && !cfg_writes && !elcr_writes);
    /* One native and one compatibility-mode controller: the channel is not
     * proven free. Both native: it is. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x4000); cfg[0][7 << 3][0x60] = 0x80;
    add(0, 7, 1, 0x8086, 0x7111, 1, 1, 0, 0)->prog_if = 0x80;
    add(0, 11, 0, 0x1095, 0x0649, 1, 1, 0, 0)->prog_if = 0x8f;
    run();
    assert(cfg[0][7 << 3][0x60] == 0x80 && !elcr_writes);
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x4000); cfg[0][7 << 3][0x60] = 0x80;
    add(0, 7, 1, 0x8086, 0x7111, 1, 1, 0, 0)->prog_if = 0x8f;
    add(0, 11, 0, 0x1095, 0x0649, 1, 1, 0, 0)->prog_if = 0x8f;
    run();
    assert(cfg[0][7 << 3][0x60] == 14 && elcr[1] == 0x40 && held(14));
}

/* F3: the typical ISA IRQs. Steering runs before any ISA device is known,
 * so IRQ 5 (an ISA Sound Blaster) loses to 9, 10 and 11, and the legacy COM
 * ports the BIOS data area lists are penalised as active ISA users. */
/* The review's probe D: a desktop whose BIOS left every link unrouted
 * ("PnP OS installed"), full bitmaps, no exclusive list. */
static void unrouted_agp_desktop(void)
{
    machine();
    add(0, 0, 0, 0x8086, 0x7190, 6, 0, 0, 0);
    add(0, 7, 0, 0x8086, 0x7110, 6, 1, 0, 0);
    add(0, 7, 2, 0x8086, 0x7112, 12, 3, 4, 0xff);
    add(0, 9, 0, 0x10ec, 0x8139, 2, 0, 1, 0xff);
    add(0, 10, 0, 0x1274, 0x1371, 4, 1, 1, 0xff);
    add(1, 0, 0, 0x121a, 0x0005, 3, 0, 1, 0xff);
    bridge(0, 1, 1, 1, 0, 0);
    memset(cfg[0][7 << 3] + 0x60, 0x80, 4);
    pir(0, 7 << 3, 0, 0x8086, 0x7110);
    slot(0, 7 << 3, LINKS(0, 0, 0, 0x63), 0xdef8, 0);
    slot(0, 9 << 3, LINKS(0x60, 0x61, 0x62, 0x63), 0xdef8, 1);
    slot(0, 10 << 3, LINKS(0x61, 0x62, 0x63, 0x60), 0xdef8, 2);
    slot(0, 1 << 3, LINKS(0x60, 0x61, 0, 0), 0xdef8, 0);
    pir_install(0xd000);
}
static void test_isa_typical(void)
{
    unrouted_agp_desktop();
    uint8_t *r = cfg[0][7 << 3];
    run();
    assert(r[0x63] == 9 && r[0x60] == 10 && r[0x61] == 11 && r[0x62] == 0x80);
    assert(elcr[0] == 0x00 && elcr[1] == 0x0e && !held(5) && held(9) && held(10) && held(11));
    assert(line(0, 7, 2) == 9 && line(0, 9, 0) == 10 && line(0, 10, 0) == 11 && line(1, 0, 0) == 10 && legacy_owners_can_claim());
    /* An ISA sound card's exclusive claim of IRQ 5 (audio/backend.c) is
     * still granted. */
    assert(registry_claim(RES_IRQ, 5, 6, "audio-sb16", false) >= 0 && !conflicts);
    /* 5 before 3, 4, 6, 7 only when nothing better is in the bitmap, and a
     * PCI function the firmware put on 5 makes it a PCI IRQ (the penalty is
     * cleared as Linux clears it for 3, 4, 6, 7). */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x0e20); cfg[0][7 << 3][0x60] = 0x80; run();
    assert(cfg[0][7 << 3][0x60] == 9);
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x00f8); cfg[0][7 << 3][0x60] = 0x80; run();
    assert(cfg[0][7 << 3][0x60] == 3);
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x0e20); cfg[0][7 << 3][0x60] = 0x80;
    add(0, 11, 0, 0x1274, 0x1371, 4, 1, 1, 5); cfg[0][7 << 3][0x61] = 5; elcr[0] = 0x20;
    add(0, 12, 0, 0x1274, 0x1371, 4, 1, 1, 9); add(0, 13, 0, 0x1274, 0x1371, 4, 1, 1, 10); add(0, 14, 0, 0x1274, 0x1371, 4, 1, 1, 11);
    add(0, 15, 0, 0x1274, 0x1371, 4, 1, 1, 9); add(0, 16, 0, 0x1274, 0x1371, 4, 1, 1, 10); add(0, 17, 0, 0x1274, 0x1371, 4, 1, 1, 11);
    slot(0, 11 << 3, LINKS(0x61, 0, 0, 0), 0x0e20, 2); pir_install(0x8000);
    run();
    assert(cfg[0][7 << 3][0x60] == 5 && fn_has(0, 11, 0, "route=kept irq=5"));
    /* The BIOS data area's COM ports (com.c com_bda_discover: 3F8h/3E8h on
     * 4, 2F8h/2E8h on 3) own their IRQs (round 3, N1; round 2 penalised
     * them): with COM2 present a link that can take 3 or 4 takes 4; with
     * COM1 it takes 3; with both and 5 in the bitmap, 5. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x0018); cfg[0][7 << 3][0x60] = 0x80;
    lowmem[0x402] = 0xf8; lowmem[0x403] = 0x02;
    run();
    assert(cfg[0][7 << 3][0x60] == 4 && record("legacy_isa=0008"));
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x0018); cfg[0][7 << 3][0x60] = 0x80;
    lowmem[0x400] = 0xf8; lowmem[0x401] = 0x03;
    run();
    assert(cfg[0][7 << 3][0x60] == 3 && record("legacy_isa=0010"));
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x0038); cfg[0][7 << 3][0x60] = 0x80;
    lowmem[0x400] = 0xf8; lowmem[0x401] = 0x03; lowmem[0x402] = 0xf8; lowmem[0x403] = 0x02;
    lowmem[0x404] = 0xe8; lowmem[0x405] = 0x03; lowmem[0x406] = 0x20; lowmem[0x407] = 0x02;      /* COM3, and a base with no convention */
    run();
    assert(cfg[0][7 << 3][0x60] == 5 && record("legacy_isa=0018"));
    /* Without a table the record still carries them. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0x60, 0x0038); memset(bios, 0, sizeof(bios));
    lowmem[0x400] = 0xf8; lowmem[0x401] = 0x03;
    run();
    assert(record("[pirq] table=none steering=on elcr=0000 legacy_isa=0010"));
}

/* F4: the bridge walk stops at the root bus. The review's probe B: a
 * bus-0 function without a table entry, and a CardBus bridge on bus 2
 * whose CardBus bus number the firmware left 0. */
static void test_root_bus(void)
{
    machine();
    add(0, 0, 0, 0x8086, 0x7190, 6, 0, 0, 0);
    add(0, 7, 0, 0x8086, 0x7110, 6, 1, 0, 0);
    add(0, 7, 2, 0x8086, 0x7112, 12, 3, 4, 11);
    add(0, 12, 0, 0x1274, 0x1371, 4, 1, 1, 0xff);
    bridge(0, 30, 2, 1, 0, 0);
    struct pci_func *cb = add(2, 3, 0, 0x104c, 0xac1b, 6, 7, 1, 10);
    cb->header_type = 2;
    cfg[2][3 << 3][0x18] = 2; cfg[2][3 << 3][0x19] = 0;
    uint8_t *r = cfg[0][7 << 3];
    r[0x60] = 10; r[0x61] = 0x80; r[0x62] = 0x80; r[0x63] = 11;
    elcr[1] = 0x0c;
    pir(0, 7 << 3, 0, 0x8086, 0x7110);
    slot(0, 7 << 3, LINKS(0, 0, 0, 0x63), 0x0e20, 0);
    slot(2, 3 << 3, LINKS(0x60, 0x61, 0x62, 0x63), 0x0e20, 0);
    pir_install(0xd000);
    run();
    assert(fn_has(0, 12, 0, "entry=00:00/- link=00") && fn_has(0, 12, 0, "route=none irq=0 wanted=0 reason=no_entry"));
    assert(line(0, 12, 0) == 0xff && !cfg_writes && fn_has(2, 3, 0, "route=kept irq=10"));
    /* A bridge that names a bus at or below its own as its secondary bus is
     * not a parent either (and cannot make the walk loop). */
    machine();
    add(0, 7, 0, 0x8086, 0x7110, 6, 1, 0, 0);
    bridge(0, 10, 3, 1, 0, 0);
    bridge(3, 2, 3, 1, 0, 0);            /* on bus 3, secondary 3 */
    bridge(4, 2, 2, 1, 0, 0);            /* on bus 4, secondary 2 */
    add(2, 5, 0, 0x10ec, 0x8139, 2, 0, 1, 0xff);
    add(3, 6, 0, 0x10ec, 0x8139, 2, 0, 1, 0xff);
    r = cfg[0][7 << 3]; memset(r + 0x60, 11, 4); elcr[1] = 0x08;
    pir(0, 7 << 3, 0, 0x8086, 0x7110);
    slot(0, 10 << 3, LINKS(0x60, 0x61, 0x62, 0x63), 0x0e00, 0);
    slot(4, 2 << 3, LINKS(0x60, 0x61, 0x62, 0x63), 0x0e00, 0);
    pir_install(0xd000);
    run();
    assert(fn_has(2, 5, 0, "reason=no_entry") && line(2, 5, 0) == 0xff);
    assert(fn_has(3, 6, 0, "entry=00:0a/C link=62") && fn_has(3, 6, 0, "route=kept irq=11") && line(3, 6, 0) == 11);
}

/* F5: a firmware resume (S3, S4BIOS, APM) leaves the router with the
 * firmware's own values. The links steering programmed get their IRQ back,
 * as Linux re-routes when a driver re-enables its device. */
static void test_resume(void)
{
    e500(); run();
    uint8_t *r = cfg[0][7 << 3];
    assert(r[0x60] == 11 && r[0x61] == 9 && r[0x62] == 11 && elcr[1] == 0x0a);
    /* The firmware's resume: PIRQA-C unrouted again, the ELCR as at POST
     * (the APM case; the ACPI path restores the ELCR itself). */
    r[0x60] = r[0x61] = r[0x62] = 0x80; elcr[1] = 0x08;
    address = 0x80001234;
    resume();
    assert(r[0x60] == 11 && r[0x61] == 9 && r[0x62] == 11 && r[0x63] == 11 && elcr[0] == 0 && elcr[1] == 0x0a);
    assert(cfg_writes == 3 && elcr_writes == 1 && address == 0x80001234);
    assert(record("[pirq] resume links=4 reapplied=3 mismatch=0 refused=0 lines=0 writes=4 elcr=0800->0a00"));
    /* No Interrupt Line is rewritten: the firmware left them (after ACPI
     * S3 arch/sleep.c restores the headers). */
    for (unsigned i = 0; i < cfg_writes; i++) assert(cfg_log[i].off >= 0x60 && cfg_log[i].off <= 0x63 && cfg_log[i].devfn == 7 << 3);
    /* A second resume, and one after the ACPI path restored the ELCR. */
    resume();
    assert(!cfg_writes && !elcr_writes && record("links=4 reapplied=0 mismatch=0 refused=0 lines=0 writes=0"));
    r[0x61] = 0x80;
    resume();
    assert(r[0x61] == 9 && cfg_writes == 1 && !elcr_writes && record("reapplied=1"));
    /* The firmware routed a link elsewhere: left, and counted. */
    r[0x61] = 10;
    resume();
    assert(r[0x61] == 10 && !cfg_writes && record("links=4 reapplied=0 mismatch=1"));
    /* A kept link the firmware did not restore is re-applied too. */
    r[0x61] = 9; r[0x63] = 0x80;
    resume();
    assert(r[0x63] == 11 && cfg_writes == 1 && record("reapplied=1 mismatch=0"));
    /* An exclusive owner that has the IRQ by now: not re-applied. */
    r[0x61] = 0x80;
    for (unsigned i = 0; i < claim_count; i++) if (claims[i].start == 9) { claims[i].shareable = false; claims[i].owner = "isa-card"; }
    resume();
    assert(r[0x61] == 0x80 && !cfg_writes && record("reapplied=0 mismatch=0 refused=1"));
    /* Safe mode and a machine without a table: nothing, not even a record. */
    e500(); g_boot.flags = CBI_F_SAFE_MODE; run();
    cfg[0][7 << 3][0x63] = 0x80;
    resume();
    assert(!cfg_writes && !elcr_writes && !record_count && cfg[0][7 << 3][0x63] == 0x80);
    e500(); memset(bios, 0, sizeof(bios)); run();
    resume();
    assert(!cfg_writes && !elcr_writes && !record_count);
    /* A router with its own sensitivity register (FinALi, 44h behind the
     * lock): the link and the register are re-applied. */
    one_link(0x10b9, 0x1489, 0x10b9, 0x1489, 0x21, 0x0400); pcconf[0x44] = 0x0f; run();
    assert(pcconf[0x43] == 0x03 && pcconf[0x44] == 0x0d && elcr[1] == 0x04);
    pcconf[0x43] = 0; pcconf[0x44] = 0x0f; elcr[1] = 0;
    resume();
    assert(pcconf[0x43] == 0x03 && pcconf[0x44] == 0x0d && pcconf[0x03] == 0 && elcr[1] == 0x04 && record("reapplied=1"));
    /* Round 3, N6: a resume that finds the router as it was writes
     * nothing, the sensitivity register included; a register the firmware
     * reset alone is written back, once. */
    resume();
    assert(pcconf[0x44] == 0x0d && pcconf[0x03] == 0 && record("links=1 reapplied=0 mismatch=0 refused=0 lines=0 writes=0 elcr=0400->0400"));
    pcconf[0x44] = 0x0f;
    resume();
    assert(pcconf[0x44] == 0x0d && pcconf[0x03] == 0 && record("links=1 reapplied=0 mismatch=0 refused=0 lines=0 writes=1"));
}

/* F6: Safe mode only records. F7: a compatibility-mode IDE function is not
 * steered; a native-mode channel's function is. */
static void test_safe_mode_and_ide(void)
{
    /* A kept link and a function without a line (the ICH desktop's slot
     * card): in Safe mode the inventory keeps "no line", the record says
     * which IRQ the link has, no holder is taken. */
    uint8_t *r = desktop(11, 0xff); r[0x60] = 10; r[0x63] = 11; elcr[1] = 0x0c;
    g_boot.flags = CBI_F_SAFE_MODE;
    run();
    assert(inventory[3].irq_line == 0xff && cfg[0][9 << 3][0x3c] == 0xff && !cfg_writes && !elcr_writes);
    assert(fn_has(0, 9, 0, "readback=10 route=none irq=0 wanted=10 reason=safe_mode") && fn_has(0, 9, 0, "claim=none"));
    assert(claim_count == 2 && !held(10) && !held(11) && record("held=0000"));
    /* The same machine with steering on: the line and the holder. */
    r = desktop(11, 0xff); r[0x60] = 10; r[0x63] = 11; elcr[1] = 0x0c;
    run();
    assert(line(0, 9, 0) == 10 && held(10) && held(11) && fn_has(0, 9, 0, "route=kept irq=10"));
    /* No guess in Safe mode: one IRQ in the bitmap and no router. */
    one_link(0x1234, 0x5678, 0x1234, 0x5678, 3, 0x0400); g_boot.flags = CBI_F_SAFE_MODE; run();
    assert(fn_has(0, 10, 0, "route=none irq=0") && inventory[1].irq_line == 0 && !cfg_writes && claim_count == 2);
    one_link(0x1234, 0x5678, 0x1234, 0x5678, 3, 0x0400);
    cfg[0][10 << 3][0x3c] = 10; inventory[1].irq_line = 10; g_boot.flags = CBI_F_SAFE_MODE; run();
    assert(fn_has(0, 10, 0, "route=firmware irq=10") && claim_count == 2 && !held(10));
    /* A hardcoded link in Safe mode: recorded, not written. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0xf5, 0x0020); g_boot.flags = CBI_F_SAFE_MODE; run();
    assert(fn_has(0, 10, 0, "link=f5") && fn_has(0, 10, 0, "route=none irq=0 wanted=5 reason=safe_mode") && !cfg_writes && claim_count == 2);

    /* F7. A compatibility-mode IDE function with a pin and no line on a
     * routed link: 3Ch and the inventory stay; on an unrouted link no IRQ is
     * chosen for it and the link stays unrouted. */
    for (unsigned routed = 0; routed < 2; routed++) {
        r = desktop(11, 11); r[0x60] = 11; r[0x63] = 11; elcr[1] = 0x08;
        add(0, 7, 1, 0x8086, 0x7111, 1, 1, 1, 0xff)->prog_if = 0x8a;
        slot(0, 7 << 3, LINKS(0x62, 0, 0, 0x63), 0x0e20, 0);     /* a second entry is ignored: the first slot match wins */
        table[32 + 2] = 0x62; pir_install(0xd000);               /* 00:07 INTA on PIRQC */
        r[0x62] = routed ? 11 : 0x80;
        run();
        assert(!cfg_writes && !elcr_writes && cfg[0][7 << 3 | 1][0x3c] == 0xff && r[0x62] == (routed ? 11 : 0x80));
        assert(fn_has(0, 7, 1, routed ? "readback=11 route=none irq=0 wanted=11 reason=compat_ide" : "readback=0 route=none irq=0 wanted=0 reason=compat_ide"));
        assert(!pci_irq_routed(&inventory[4]) && legacy_owners_can_claim());
    }
    /* The same function with a firmware line of its own (some BIOSes write
     * one): the unrouted link is not programmed on its behalf. */
    r = desktop(11, 11); r[0x60] = 11; r[0x63] = 11; elcr[1] = 0x08;
    add(0, 7, 1, 0x8086, 0x7111, 1, 1, 1, 10)->prog_if = 0x80;
    table[32 + 2] = 0x62; pir_install(0xd000);
    r[0x62] = 0x80;
    run();
    assert(r[0x62] == 0x80 && !cfg_writes && !elcr_writes && elcr[1] == 0x08 && !held(10));
    assert(fn_has(0, 7, 1, "firmware_line=10 readback=0 route=firmware irq=10 wanted=0 reason=compat_ide"));
    /* A hardcoded link that names no IRQ (F0h) is not a router register:
     * nothing is written at F0h of the router for a function with a line. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0xf0, 0x0400);
    cfg[0][10 << 3][0x3c] = 10; inventory[1].irq_line = 10; cfg[0][7 << 3][0xf0] = 0x5a;
    run();
    assert(!cfg_writes && !elcr_writes && cfg[0][7 << 3][0xf0] == 0x5a);
    /* A native-mode channel (programming interface bit 0 or 2 set) uses the
     * function's PCI interrupt: it is steered like any function. */
    for (unsigned mode = 0; mode < 2; mode++) {
        r = desktop(11, 11); r[0x60] = 11; r[0x63] = 11; elcr[1] = 0x08;
        add(0, 7, 1, 0x8086, 0x7111, 1, 1, 1, 0xff)->prog_if = mode ? 0x8f : 0x81;
        table[32 + 2] = 0x62; pir_install(0xd000);
        r[0x62] = 0x80;
        run();
        assert(r[0x62] == 9 && line(0, 7, 1) == 9 && wrote(0, 7 << 3 | 1, 0x3c, 9) && fn_has(0, 7, 1, "route=programmed irq=9"));
        assert(pci_irq_routed(&inventory[4]));
    }
}

/* F8: on an unrouted link a function without a line takes a sibling's
 * firmware line when the bitmap and the legacy owners allow it. */
static void test_sibling_line(void)
{
    /* Two cards on PIRQA: the second has the firmware's line 10, the first
     * none. Both end on 10 (round 1 chose for the first alone and left the
     * second in conflict). */
    uint8_t *r = desktop(11, 0xff); r[0x63] = 11; elcr[1] = 0x08;
    add(0, 10, 0, 0x1274, 0x1371, 4, 1, 1, 10);
    slot(0, 10 << 3, LINKS(0x60, 0x61, 0x62, 0x63), 0xdef8, 2); pir_install(0xd000);
    run();
    assert(r[0x60] == 10 && line(0, 9, 0) == 10 && line(0, 10, 0) == 10 && !records_with("route=conflict"));
    assert(fn_has(0, 9, 0, "route=programmed irq=10") && fn_has(0, 10, 0, "route=programmed irq=10") && elcr[1] == 0x0c);
    /* A sibling's line outside the bitmap, or one of a legacy owner, is not
     * taken: the bitmap choice, and the sibling's conflict is recorded. */
    r = desktop(11, 0xff); r[0x63] = 11; elcr[1] = 0x08;
    add(0, 10, 0, 0x1274, 0x1371, 4, 1, 1, 7);
    slot(0, 10 << 3, LINKS(0x60, 0x61, 0x62, 0x63), 0x0e00, 2);
    table[32 + 16 + 3] = 0x00; table[32 + 16 + 4] = 0x0e; pir_install(0xd000);     /* PIRQA bitmap 0E00h for both */
    run();
    assert(r[0x60] == 9 && line(0, 9, 0) == 9 && fn_has(0, 10, 0, "route=conflict irq=7 wanted=9"));
    r = desktop(11, 0xff); r[0x63] = 11; elcr[1] = 0x08;
    add(0, 10, 0, 0x1274, 0x1371, 4, 1, 1, 12);
    slot(0, 10 << 3, LINKS(0x60, 0x61, 0x62, 0x63), 0xdef8, 2); pir_install(0xd000);
    run();
    assert(r[0x60] == 9 && line(0, 9, 0) == 9 && line(0, 10, 0) == 12 && !held(12) && legacy_owners_can_claim());
}

/* ---- round 3: the second review's findings (docs/directives/fx-pirq.md) ---- */

/* The BDA's COM1 (3F8h, IRQ 4) and COM2 (2F8h, IRQ 3). */
static void bda_com(bool com1, bool com2)
{
    if (com1) { lowmem[0x400] = 0xf8; lowmem[0x401] = 0x03; }
    if (com2) { lowmem[0x402] = 0xf8; lowmem[0x403] = 0x02; }
}
/* com.c reserve_route(): the exclusive com-isa claims of IRQ 4 and 3. */
static bool com_can_claim(void)
{
    unsigned before = claim_count, refused = conflicts;
    bool ok = registry_claim(RES_IRQ, 4, 5, "com-isa", false) >= 0 && registry_claim(RES_IRQ, 3, 4, "com-isa", false) >= 0;
    claim_count = before; conflicts = refused;
    return ok;
}
/* N1: the IRQ of a COM port the BIOS data area lists is its owner's. com.c
 * claims it exclusively and the port fails when the claim is refused, so a
 * link never takes it: not adopted from a readback, not programmed from a
 * function's line or from the bitmap, never level, never held. */
static void test_com_owner(void)
{
    /* The review's probe Q1: PIRQA reads back 4, the ELCR bit is edge. */
    uint8_t *r = desktop(11, 0xff); r[0x60] = 4; r[0x63] = 11; elcr[1] = 0x08; bda_com(true, true);
    run();
    assert(record("legacy_isa=0018") && fn_has(0, 9, 0, "readback=4 route=none irq=0 wanted=4 reason=legacy_owner") && fn_has(0, 9, 0, "claim=none"));
    assert(elcr[0] == 0 && elcr[1] == 0x08 && !elcr_writes && !cfg_writes && line(0, 9, 0) == 0xff && !held(4) && !held(3) && com_can_claim());
    /* The same with the ELCR bit already level: still not adopted. */
    r = desktop(11, 0xff); r[0x60] = 4; r[0x63] = 11; elcr[0] = 0x10; elcr[1] = 0x08; bda_com(true, false);
    run();
    assert(fn_has(0, 9, 0, "route=none irq=0 wanted=4 reason=legacy_owner") && !elcr_writes && !cfg_writes && !held(4) && com_can_claim());
    /* Without the port in the BDA the firmware's route is kept as before. */
    r = desktop(11, 0xff); r[0x60] = 4; r[0x63] = 11; elcr[1] = 0x08; bda_com(false, true);
    run();
    assert(fn_has(0, 9, 0, "route=kept irq=4") && line(0, 9, 0) == 4 && elcr[0] == 0x10 && held(4) && !held(3));
    /* Q2: the function's own stale line 4 on an unrouted link (Linux
     * "assigned" with dev->irq): the link stays unrouted, the line stays. */
    r = desktop(11, 4); r[0x63] = 11; elcr[1] = 0x08; bda_com(true, true);
    run();
    assert(r[0x60] == 0x80 && fn_has(0, 9, 0, "firmware_line=4 readback=0 route=firmware irq=4 wanted=4 reason=legacy_owner"));
    assert(elcr[0] == 0 && !elcr_writes && !cfg_writes && !held(4) && com_can_claim());
    /* Such a line is not a usable PCI line (N6): the driver polls, whatever
     * the start order of com.c and the driver. */
    assert(!pci_irq_routed(&inventory[3]) && pci_irq_routed(&inventory[2]));
    /* Q3: a bitmap of 3 and 4 only, both ports present: not programmed. */
    r = desktop(11, 0xff); r[0x63] = 11; elcr[1] = 0x08;
    table[32 + 16 + 3] = 0x18; table[32 + 16 + 4] = 0x00; pir_install(0xd000); bda_com(true, true);
    run();
    assert(r[0x60] == 0x80 && fn_has(0, 9, 0, "route=none irq=0 wanted=0 reason=no_irq") && line(0, 9, 0) == 0xff);
    assert(elcr[0] == 0 && !elcr_writes && !cfg_writes && !held(3) && !held(4) && com_can_claim());
    /* A hardcoded link to 4 and a one-IRQ bitmap without a router. */
    one_link(0x8086, 0x7110, 0x8086, 0x7110, 0xf4, 0x0010); bda_com(true, false); run();
    assert(fn_has(0, 10, 0, "route=none irq=0 wanted=4 reason=legacy_owner") && line(0, 10, 0) == 0 && !cfg_writes && !elcr_writes && !held(4));
    one_link(0x1234, 0x5678, 0x1234, 0x5678, 3, 0x0008); bda_com(false, true); run();
    assert(fn_has(0, 10, 0, "route=none irq=0") && line(0, 10, 0) == 0 && !cfg_writes && !held(3) && com_can_claim());
    /* A link kept on 3 at boot whose IRQ an exclusive owner has at resume
     * is covered by test_resume; a link on a BDA port's IRQ is never
     * recorded for resume at all. */
    r = desktop(11, 0xff); r[0x60] = 4; r[0x63] = 11; elcr[1] = 0x08; bda_com(true, true);
    run(); r[0x63] = 0x80;
    resume();
    assert(r[0x60] == 4 && r[0x63] == 11 && record("links=1 reapplied=1"));
}

/* N2: the sibling rule (F8) goes around the penalties, so it takes only 9,
 * 10 or 11. The review's probe P4: an AGP card with a stale firmware line 5
 * on unrouted PIRQA and a slot card without a line on the same link. */
static void agp_sibling(unsigned vga_line)
{
    uint8_t *r = desktop(11, 0xff); r[0x63] = 11; elcr[1] = 0x08;
    bridge(0, 1, 1, 1, 0, 0);
    add(1, 0, 0, 0x121a, 0x0005, 3, 0, 1, vga_line);
    slot(0, 1 << 3, LINKS(0x60, 0x61, 0, 0), 0xdef8, 0); pir_install(0xd000);
}
static void test_sibling_limit(void)
{
    uint8_t *r = cfg[0][7 << 3];
    agp_sibling(5); run();
    assert(r[0x60] == 9 && line(0, 9, 0) == 9 && fn_has(0, 9, 0, "route=programmed irq=9") && fn_has(1, 0, 0, "route=conflict irq=5 wanted=9"));
    assert(elcr[0] == 0 && elcr[1] == 0x0a && !held(5) && held(9));
    /* The ISA sound card's exclusive claim of IRQ 5 is still granted. */
    assert(registry_claim(RES_IRQ, 5, 6, "audio-sb16", false) >= 0 && !conflicts);
    /* The other typical-ISA lines of a sibling, display or not. */
    static const uint8_t isa_lines[] = { 3, 4, 5, 6, 7 };
    for (unsigned i = 0; i < ARRAY_SIZE(isa_lines); i++) {
        agp_sibling(isa_lines[i]); run();
        assert(r[0x60] == 9 && !(elcr[0] & (1u << isa_lines[i])) && !held(isa_lines[i]));
        /* A slot card as the sibling, later in the inventory: the function
         * without a line chooses from the bitmap, the sibling's conflict is
         * recorded. */
        desktop(11, 0xff); r[0x63] = 11; elcr[1] = 0x08;
        add(0, 10, 0, 0x1274, 0x1371, 4, 1, 1, isa_lines[i]);
        slot(0, 10 << 3, LINKS(0x60, 0x61, 0x62, 0x63), 0xdef8, 2); pir_install(0xd000);
        run();
        assert(r[0x60] == 9 && line(0, 9, 0) == 9 && line(0, 10, 0) == isa_lines[i] && records_with("route=conflict") == 1);
    }
    /* Above 11 too: with both IDE channels native 14 is a PCI IRQ, and a
     * sibling's line 14 is still not taken before the bitmap's choice. */
    desktop(11, 0xff); r[0x63] = 11; elcr[1] = 0x08;
    add(0, 7, 1, 0x8086, 0x7111, 1, 1, 0, 0)->prog_if = 0x8f;
    add(0, 10, 0, 0x1274, 0x1371, 4, 1, 1, 14);
    slot(0, 10 << 3, LINKS(0x60, 0x61, 0x62, 0x63), 0xdef8, 2); pir_install(0xd000);
    run();
    assert(r[0x60] == 9 && line(0, 9, 0) == 9 && line(0, 10, 0) == 14 && !(elcr[1] & 0x40) && !held(14));
    /* 9, 10 and 11 are taken, from a display function too: the E500 shape
     * (socket 0 and the display on PIRQA) depends on it. */
    for (unsigned irq = 9; irq <= 11; irq++) {
        agp_sibling(irq); run();
        assert(r[0x60] == irq && line(0, 9, 0) == irq && line(1, 0, 0) == irq && !records_with("route=conflict"));
    }
}

/* N3: the table's PCI-exclusive list names the IRQs without an ISA user.
 * IRQ 5's typical-ISA penalty (not in Linux's irq.c table) yields to it.
 * The review's probe P1: every link unrouted, full bitmaps. */
static void unrouted_desktop(unsigned exclusive, unsigned mask)
{
    machine();
    add(0, 0, 0, 0x8086, 0x7190, 6, 0, 0, 0);
    add(0, 7, 0, 0x8086, 0x7110, 6, 1, 0, 0);
    add(0, 7, 1, 0x8086, 0x7111, 1, 1, 0, 0)->prog_if = 0x80;
    add(0, 7, 2, 0x8086, 0x7112, 12, 3, 4, 0xff);
    add(0, 9, 0, 0x10ec, 0x8139, 2, 0, 1, 0xff);
    memset(cfg[0][7 << 3] + 0x60, 0x80, 4);
    pir(0, 7 << 3, exclusive, 0x8086, 0x7110);
    slot(0, 7 << 3, LINKS(0, 0, 0, 0x63), mask, 0);
    slot(0, 9 << 3, LINKS(0x60, 0x61, 0x62, 0x63), mask, 1);
    pir_install(0xd000);
}
static void test_exclusive_list(void)
{
    uint8_t *r = cfg[0][7 << 3];
    /* exclusive=0020h: IRQ 5 is PCI-only, 9-11 are not. Linux gives both
     * links 5 (penalty 0 and 1 against 100). */
    unrouted_desktop(0x0020, 0xdef8); run();
    assert(record("exclusive=0020") && r[0x63] == 5 && r[0x60] == 5 && elcr[0] == 0x20 && elcr[1] == 0 && held(5));
    /* 5, 10 and 11 exclusive: 5, then 10 (Linux: the same). */
    unrouted_desktop(0x0c20, 0xdef8); run();
    assert(r[0x63] == 5 && r[0x60] == 10 && elcr[0] == 0x20 && elcr[1] == 0x04);
    /* A list without 5, and no list: 5 keeps the typical-ISA penalty. */
    unrouted_desktop(0x0e00, 0xdef8); run();
    assert(r[0x63] == 9 && r[0x60] == 10 && elcr[0] == 0);
    unrouted_desktop(0, 0xdef8); run();
    assert(r[0x63] == 9 && r[0x60] == 10 && elcr[0] == 0);
    /* The penalties Linux's own table keeps for a listed IRQ stay: 3 and 7
     * in the list do not come before 9. */
    unrouted_desktop(0x0e88, 0xdef8); run();
    assert(r[0x63] == 9 && r[0x60] == 10 && elcr[0] == 0);
    /* A listed 5 that an exclusive owner holds is still refused. */
    unrouted_desktop(0x0020, 0xdef8); (void)registry_claim(RES_IRQ, 5, 6, "audio-sb16", false); run();
    assert(r[0x63] == 9 && r[0x60] == 10 && elcr[0] == 0 && !conflicts);
}

/* N5: the Interrupt Line register after a resume. A VIA south bridge routes
 * its internal devices by it, and the APM path restores no header. The
 * review's probe P7: VIA 686, the internal USB function without a line. */
static void test_resume_lines(void)
{
    machine();
    add(0, 0, 0, 0x1106, 0x0305, 6, 0, 0, 0);
    add(0, 7, 0, 0x1106, 0x0686, 6, 1, 0, 0);
    add(0, 7, 2, 0x1106, 0x3038, 12, 3, 4, 0xff);
    uint8_t *r = cfg[0][7 << 3];
    r[0x55] = 0; r[0x56] = 0; r[0x57] = 0;
    pir(0, 7 << 3, 0, 0x1106, 0x0686);
    slot(0, 7 << 3, LINKS(1, 2, 3, 4), 0xdef8, 0);
    pir_install(0xd000);
    run();
    assert(r[0x57] == 0x90 && line(0, 7, 2) == 9 && elcr[1] == 0x02);
    /* The firmware's APM resume: the link, the ELCR and 3Ch as at POST. */
    r[0x57] = 0; cfg[0][7 << 3 | 2][0x3c] = 0xff; elcr[0] = elcr[1] = 0;
    address = 0x80004321;
    resume();
    assert(r[0x57] == 0x90 && elcr[1] == 0x02 && cfg[0][7 << 3 | 2][0x3c] == 9 && inventory[2].irq_line == 9 && address == 0x80004321);
    assert(wrote(0, 7 << 3 | 2, 0x3c, 9) && cfg_writes == 2 && elcr_writes == 1);
    assert(record("[pirq] resume links=1 reapplied=1 mismatch=0 refused=0 lines=1 writes=3 elcr=0000->0200"));
    resume();
    assert(!cfg_writes && !elcr_writes && record("links=1 reapplied=0 mismatch=0 refused=0 lines=0 writes=0"));
    /* The E500 shape: the lines steering wrote and the firmware's own are
     * written back where the register differs; a function that is not there
     * now (a card without power, an undocked device) is not written. */
    e500(); run();
    cfg[0][4 << 3][0x3c] = 0xff; cfg[0][4 << 3 | 1][0x3c] = 0; cfg[0][9 << 3][0x3c] = 0;
    memset(cfg[1][0], 0xff, 256);
    resume();
    assert(cfg[0][4 << 3][0x3c] == 11 && cfg[0][4 << 3 | 1][0x3c] == 9 && cfg[0][9 << 3][0x3c] == 11 && cfg[1][0][0x3c] == 0xff);
    assert(cfg_writes == 3 && !elcr_writes && record("links=4 reapplied=0 mismatch=0 refused=0 lines=3 writes=3"));
    /* A compatibility-mode IDE function's register is never written (F7),
     * nor one of a function without a pin or without a valid line. */
    uint8_t *d = desktop(11, 10); d[0x60] = 10; d[0x63] = 11; elcr[1] = 0x0c;
    add(0, 7, 1, 0x8086, 0x7111, 1, 1, 1, 14)->prog_if = 0x8a;
    add(0, 12, 0, 0x1274, 0x1371, 4, 1, 0, 5);
    run();
    assert(!cfg_writes);
    cfg[0][7 << 3 | 1][0x3c] = 0; cfg[0][12 << 3][0x3c] = 0; cfg[0][7 << 3 | 2][0x3c] = 0;
    resume();
    assert(cfg[0][7 << 3 | 1][0x3c] == 0 && cfg[0][12 << 3][0x3c] == 0 && cfg[0][7 << 3 | 2][0x3c] == 11 && cfg_writes == 1 && record("lines=1 writes=1"));
    /* A table without a known router: a guessed line is written back. */
    one_link(0x1234, 0x5678, 0x1234, 0x5678, 3, 0x0400); run();
    assert(fn_has(0, 10, 0, "route=guessed irq=10") && cfg[0][10 << 3][0x3c] == 10);
    cfg[0][10 << 3][0x3c] = 0;
    resume();
    assert(cfg[0][10 << 3][0x3c] == 10 && record("links=0 reapplied=0 mismatch=0 refused=0 lines=1 writes=1"));
    /* Safe mode and a machine without a table: nothing, not even a record. */
    e500(); g_boot.flags = CBI_F_SAFE_MODE; run();
    cfg[0][9 << 3][0x3c] = 0;
    resume();
    assert(!cfg_writes && !record_count && cfg[0][9 << 3][0x3c] == 0);
    e500(); memset(bios, 0, sizeof(bios)); run();
    cfg[0][9 << 3][0x3c] = 0;
    resume();
    assert(!cfg_writes && !record_count && cfg[0][9 << 3][0x3c] == 0);
}

/* N6: the Safe mode records are a dry run of steering: for every function
 * the link's IRQ in a Safe mode boot (`wanted`, or the line kept) is the one
 * a boot with steering gives it, and Safe mode still writes nothing. */
static void two_unrouted_links(void) { unrouted_desktop(0, 0xdef8); }
static void agp_sibling_5(void) { agp_sibling(5); }
static void agp_sibling_11(void) { agp_sibling(11); }
static void com_stale_line(void) { uint8_t *r = desktop(11, 4); r[0x63] = 11; elcr[1] = 0x08; bda_com(true, true); }
/* Two functions without a line on a kept link, three with line 10 on
 * another, and first in the inventory a function on an unrouted link that
 * can take 9 or 10: its choice depends on how often the kept link's
 * functions were counted before it (once each, as with steering on). */
static void counted_once(void)
{
    machine();
    add(0, 7, 0, 0x8086, 0x7110, 6, 1, 0, 0);
    add(0, 8, 0, 0x10ec, 0x8139, 2, 0, 1, 0xff);
    add(0, 9, 0, 0x1274, 0x1371, 4, 1, 1, 0xff);
    add(0, 10, 0, 0x1274, 0x1371, 4, 1, 1, 0xff);
    for (unsigned dev = 11; dev <= 13; dev++) add(0, dev, 0, 0x1274, 0x1371, 4, 1, 1, 10);
    uint8_t *r = cfg[0][7 << 3];
    r[0x60] = 9; r[0x61] = 10; r[0x62] = 0x80; r[0x63] = 0x80; elcr[1] = 0x06;
    pir(0, 7 << 3, 0, 0x8086, 0x7110);
    slot(0, 8 << 3, LINKS(0x62, 0, 0, 0), 0x0600, 1);
    slot(0, 9 << 3, LINKS(0x60, 0, 0, 0), 0x0600, 2);
    slot(0, 10 << 3, LINKS(0x60, 0, 0, 0), 0x0600, 3);
    for (unsigned dev = 11; dev <= 13; dev++) slot(0, dev << 3, LINKS(0x61, 0, 0, 0), 0x0600, dev);
    pir_install(0xd000);
}
static uint32_t dry_seed;
#define DRY_RND() (dry_seed = dry_seed * 1664525u + 1013904223u, dry_seed >> 8)
/* A generated PIIX4 machine: some links routed, some not, functions with
 * and without a firmware line, a display and an IDE function among them. */
static void generated(void)
{
    static const uint8_t lines[] = { 0xff, 0xff, 0xff, 0, 3, 4, 5, 7, 9, 10, 11, 12, 14 };
    static const uint8_t routed[] = { 0x80, 0x80, 0x80, 0, 5, 9, 10, 11, 12, 3 };
    static const uint16_t masks[] = { 0xdef8, 0x0e20, 0x0c00, 0x0e00, 0x0020, 0x0038, 0x1e00, 0x0200 };
    static const uint16_t lists[] = { 0, 0, 0x0e00, 0x0020, 0x0c20, 0x0e20 };
    machine();
    add(0, 7, 0, 0x8086, 0x7110, 6, 1, 0, 0);
    uint8_t *r = cfg[0][7 << 3];
    for (unsigned i = 0; i < 4; i++) r[0x60 + i] = routed[DRY_RND() % ARRAY_SIZE(routed)];
    pir(0, 7 << 3, lists[DRY_RND() % ARRAY_SIZE(lists)], 0x8086, 0x7110);
    unsigned devices = 2 + DRY_RND() % 5;
    for (unsigned d = 0; d < devices; d++) {
        unsigned dev = 8 + d, kind = DRY_RND() % 8, pin = 1 + DRY_RND() % 4;
        struct pci_func *p = add(0, dev, 0, 0x1234, 0x1000 + d, kind == 0 ? 3 : kind == 1 ? 1 : 2, kind == 1 ? 1 : 0, pin,
                                 lines[DRY_RND() % ARRAY_SIZE(lines)]);
        if (kind == 1) p->prog_if = (uint8_t)(0x80 | (DRY_RND() % 3 ? 0 : 5));
        unsigned first = DRY_RND() % 4;
        slot(0, dev << 3, LINKS((uint8_t)(0x60 + first), (uint8_t)(0x60 + (first + 1) % 4), (uint8_t)(0x60 + (first + 2) % 4),
                                (uint8_t)(0x60 + (first + 3) % 4)), masks[DRY_RND() % ARRAY_SIZE(masks)], d + 1);
    }
    pir_install(0xd000);
    bool com1 = DRY_RND() % 3 == 0, com2 = DRY_RND() % 3 == 0;
    bda_com(com1, com2);
}
static void dry_run_matches(void (*build)(void), const char *name)
{
    uint8_t real[ARRAY_SIZE(inventory)];
    uint32_t seed = dry_seed;
    build(); run();
    assert(functions <= PIRQ_FUNCS);
    for (unsigned i = 0; i < functions; i++) {
        real[i] = pirq_fn[i].wanted ? pirq_fn[i].wanted : pirq_fn[i].irq;
        /* What steering gave a function is in the inventory and in its
         * Interrupt Line register, whichever function routed the link. */
        if (pirq_fn[i].irq) assert(inventory[i].irq_line == pirq_fn[i].irq && cfg[inventory[i].bus][inventory[i].dev << 3 | inventory[i].fn][0x3c] == pirq_fn[i].irq);
    }
    dry_seed = seed;
    build(); g_boot.flags = CBI_F_SAFE_MODE; run();
    assert(!cfg_writes && !elcr_writes && claim_count == 2 && record("held=0000"));
    for (unsigned i = 0; i < functions; i++) {
        unsigned dry = pirq_fn[i].wanted ? pirq_fn[i].wanted : pirq_fn[i].irq;
        if (dry != real[i]) {
            fprintf(stderr, "%s: function %u (%02x:%02x.%u): Safe mode says IRQ %u, steering gives %u\n", name, i, inventory[i].bus,
                    inventory[i].dev, inventory[i].fn, dry, real[i]);
            assert(!"the Safe mode dry run differs from a boot with steering");
        }
        /* Safe mode leaves the inventory and the register as they were. */
        assert(inventory[i].irq_line == pirq_fn[i].firmware_line && cfg[inventory[i].bus][inventory[i].dev << 3 | inventory[i].fn][0x3c] == inventory[i].irq_line);
    }
}
static void test_dry_run(void)
{
    /* The review's probe P9: two unrouted links. A boot with steering gives
     * 9 and 10; round 2's Safe mode records said 9 for both. */
    two_unrouted_links(); g_boot.flags = CBI_F_SAFE_MODE; run();
    assert(fn_has(0, 7, 2, "route=none irq=0 wanted=9 reason=safe_mode") && fn_has(0, 9, 0, "route=none irq=0 wanted=10 reason=safe_mode"));
    assert(!cfg_writes && !elcr_writes && claim_count == 2);
    /* A function with a line on a link another function chose for: its
     * record names the link's IRQ, and the route is not called a conflict
     * (the link is not routed). */
    agp_sibling(5); g_boot.flags = CBI_F_SAFE_MODE; run();
    assert(fn_has(0, 9, 0, "route=none irq=0 wanted=9 reason=safe_mode") && fn_has(1, 0, 0, "route=firmware irq=5 wanted=9 reason=safe_mode"));
    /* A refusal is recorded as on a boot with steering. */
    com_stale_line(); g_boot.flags = CBI_F_SAFE_MODE; run();
    assert(fn_has(0, 9, 0, "route=firmware irq=4 wanted=4 reason=legacy_owner"));
    dry_run_matches(e500, "E500");
    dry_run_matches(t23, "T23");
    dry_run_matches(qemu_piix3, "QEMU PIIX3");
    dry_run_matches(two_unrouted_links, "two unrouted links");
    dry_run_matches(unrouted_agp_desktop, "unrouted AGP desktop");
    dry_run_matches(agp_sibling_5, "AGP sibling on 5");
    dry_run_matches(agp_sibling_11, "AGP sibling on 11");
    dry_run_matches(com_stale_line, "stale line on a COM IRQ");
    counted_once(); run();
    assert(cfg[0][7 << 3][0x62] == 9 && line(0, 8, 0) == 9);
    dry_run_matches(counted_once, "kept link counted once");
    dry_seed = 0x2468ace;
    for (unsigned round = 0; round < 3000; round++) dry_run_matches(generated, "generated machine");
}

/* Found by the dry-run comparison: a function that cannot program its link
 * (a display function, Linux's VGA rule) and comes before the function
 * that does. Round 1 and 2 wrote each function's line in its own turn, so
 * the display was left without one although its link was routed. Linux
 * gives every function on the link the IRQ (dev2->irq). */
static void test_link_order(void)
{
    machine();
    add(0, 0, 0, 0x8086, 0x7190, 6, 0, 0, 0);
    add(0, 7, 0, 0x8086, 0x7110, 6, 1, 0, 0);
    add(0, 8, 0, 0x121a, 0x0005, 3, 0, 1, 0xff);
    add(0, 9, 0, 0x10ec, 0x8139, 2, 0, 1, 0xff);
    uint8_t *r = cfg[0][7 << 3];
    memset(r + 0x60, 0x80, 4);
    pir(0, 7 << 3, 0, 0x8086, 0x7110);
    slot(0, 8 << 3, LINKS(0x60, 0x61, 0x62, 0x63), 0xdef8, 1);
    slot(0, 9 << 3, LINKS(0x60, 0x61, 0x62, 0x63), 0xdef8, 2);
    pir_install(0xd000);
    run();
    assert(r[0x60] == 9 && line(0, 9, 0) == 9 && line(0, 8, 0) == 9 && wrote(0, 8 << 3, 0x3c, 9) && wrote(0, 9 << 3, 0x3c, 9));
    assert(fn_has(0, 8, 0, "route=programmed irq=9 wanted=0 reason=ok") && fn_has(0, 8, 0, "claim=held") && fn_has(0, 9, 0, "route=programmed irq=9"));
    assert(record("[pirq] done kept=0 programmed=2 other=0 unrouted=0 writes=4 held=0200 elcr=0000->0200") && pci_irq_routed(&inventory[2]));
    /* Alone on its link the display function still gets nothing. */
    table[32 + 16 + 2] = 0x61; pir_install(0xd000);     /* the card's INTA on PIRQB */
    memset(r + 0x60, 0x80, 4); cfg[0][8 << 3][0x3c] = cfg[0][9 << 3][0x3c] = 0xff; inventory[2].irq_line = inventory[3].irq_line = 0xff;
    elcr[1] = 0; claim_count = 2;
    run();
    assert(r[0x60] == 0x80 && r[0x61] == 9 && line(0, 8, 0) == 0xff && fn_has(0, 8, 0, "route=none irq=0 wanted=0 reason=vga_not_assigned"));
    /* Safe mode names the same IRQ for it. */
    table[32 + 16 + 2] = 0x60; pir_install(0xd000);
    memset(r + 0x60, 0x80, 4); cfg[0][9 << 3][0x3c] = 0xff; inventory[3].irq_line = 0xff; elcr[1] = 0; claim_count = 2;
    g_boot.flags = CBI_F_SAFE_MODE;
    run();
    assert(fn_has(0, 8, 0, "route=none irq=0 wanted=9 reason=safe_mode") && fn_has(0, 9, 0, "route=none irq=0 wanted=9 reason=safe_mode") && !cfg_writes);
}

/* N6: a line of a legacy owner is not reported as a usable PCI line. */
static void test_routed_legacy(void)
{
    static const struct { uint8_t line, ide_prog_if; bool com1, routed; } cases[] = {
        { 12, 0x80, false, false },     /* the PS/2 controller's */
        { 14, 0x80, false, false },     /* a compatibility-mode primary channel */
        { 15, 0x80, false, false },
        { 14, 0x8f, false, true },      /* both channels native: a PCI IRQ */
        { 15, 0x81, false, false },     /* primary native, secondary compatibility */
        { 4, 0x80, true, false },       /* COM1 in the BDA */
        { 4, 0x80, false, true },
        { 5, 0x80, true, true }, { 9, 0x80, true, true }, { 11, 0x80, true, true },
    };
    for (unsigned i = 0; i < ARRAY_SIZE(cases); i++) {
        uint8_t *r = desktop(11, cases[i].line); r[0x63] = 11; elcr[1] = 0x08; bda_com(cases[i].com1, false);
        add(0, 7, 1, 0x8086, 0x7111, 1, 1, 0, 0)->prog_if = cases[i].ide_prog_if;
        run();
        if (pci_irq_routed(&inventory[3]) != cases[i].routed) {
            fprintf(stderr, "case %u: line %u\n", i, cases[i].line);
            assert(!"pci_irq_routed on a legacy owner's line");
        }
        assert(pci_irq_routed(&inventory[2]));
    }
    /* No IDE function at all: ata.c probes the ISA channels on 14 and 15. */
    desktop(11, 14); run();
    assert(!pci_irq_routed(&inventory[3]));
}

/* Round 4, R1 (the review's probes G1, G2): a display function without a
 * line, whose bitmap holds one IRQ, on a link the router reads as unrouted.
 * The VGA rule keeps it from programming the link; it must not take the
 * "guessed" line either, or it holds IRQ 5 with nothing routed there and a
 * later slot card programs the link to 5 around the penalties. */
static uint8_t *vga_and_card(unsigned rtr_vendor, unsigned rtr_device, unsigned card_link)
{
    machine();
    add(0, 0, 0, 0x8086, 0x7190, 6, 0, 0, 0);
    add(0, 7, 0, rtr_vendor, rtr_device, 6, 1, 0, 0);
    add(0, 7, 1, 0x8086, 0x7111, 1, 1, 0, 0)->prog_if = 0x80;
    add(0, 8, 0, 0x121a, 0x0005, 3, 0, 1, 0xff);
    add(0, 9, 0, 0x10ec, 0x8139, 2, 0, 1, 0xff);
    uint8_t *r = cfg[0][7 << 3];
    memset(r + 0x60, 0x80, 4);
    pir(0, 7 << 3, 0, rtr_vendor, rtr_device);
    slot(0, 8 << 3, LINKS(0x60, 0, 0, 0), 0x0020, 1);
    slot(0, 9 << 3, LINKS((uint8_t)card_link, 0, 0, 0), 0xdef8, 2);
    pir_install(0xd000);
    return r;
}

/* G1: the display alone on unrouted PIRQA (bitmap 0020h), the card on
 * PIRQB. */
static void test_vga_guess_alone(void)
{
    uint8_t *r = vga_and_card(0x8086, 0x7110, 0x61);
    run();
    assert(r[0x60] == 0x80 && r[0x61] == 9 && line(0, 8, 0) == 0xff && !held(5) && !(elcr[0] & 0x20));
    assert(fn_has(0, 8, 0, "route=none irq=0 wanted=0 reason=vga_not_assigned") && fn_has(0, 8, 0, "claim=none"));
    assert(!pci_irq_routed(&inventory[3]));
    assert(record("[pirq] done kept=0 programmed=1 other=0 unrouted=1 writes=3 held=0200 elcr=0000->0200"));
    assert(registry_claim(RES_IRQ, 5, 6, "audio-sb16", false) >= 0 && !conflicts);
}

/* G2: the display before a slot card (full bitmap, no line) on the same
 * link: the card chooses by the penalties, and the display uses the link
 * the card programmed (decision 16). */
static void test_vga_guess_before_card(void)
{
    uint8_t *r = vga_and_card(0x8086, 0x7110, 0x60);
    run();
    assert(r[0x60] == 9 && line(0, 8, 0) == 9 && line(0, 9, 0) == 9 && !held(5) && held(9) && elcr[0] == 0 && elcr[1] == 0x02);
    assert(fn_has(0, 8, 0, "route=programmed irq=9 wanted=0 reason=ok") && fn_has(0, 9, 0, "route=programmed irq=9 wanted=0 reason=ok"));
    assert(registry_claim(RES_IRQ, 5, 6, "audio-sb16", false) >= 0 && !conflicts);
    /* Without a router Linux's guess stays, for a display function too. */
    r = vga_and_card(0x1234, 0x5678, 0x61);
    run();
    assert(record("[pirq] router=none") && fn_has(0, 8, 0, "route=guessed irq=5") && line(0, 8, 0) == 5 && !elcr_writes);
}


/* ---- fx-vmpolish: the route proof of the PCI audio backends
 * (drivers/audio_pci.c) over the machine models above. Both read the same
 * modelled registers. */
#include "../../src/kernel/drivers/audio_pci.c"
static uint32_t audio_io_read(void *cookie, uint16_t port, unsigned width)
{
    (void)cookie;
    if (width == 4) return inl(port);
    assert(width == 1);
    return inb(port);
}
static void audio_io_write(void *cookie, uint16_t port, uint32_t value, unsigned width)
{ (void)cookie; assert(port == 0xcf8 && width == 4); outl(port, value); }
static const struct ac97_io audio_io = { .read = audio_io_read, .write = audio_io_write };
static struct pci_func *inventory_at(unsigned bus, unsigned dev, unsigned fn)
{
    for (unsigned i = 0; i < functions; i++)
        if (inventory[i].bus == bus && inventory[i].dev == dev && inventory[i].fn == fn) return &inventory[i];
    assert(!"function not in the model");
    return NULL;
}
/* A backend works on a copy of the inventory record. Reads only. */
static bool audio_route(unsigned bus, unsigned dev, unsigned fn)
{
    struct pci_func copy = *inventory_at(bus, dev, fn);
    unsigned before = cfg_writes + elcr_writes + port_writes;
    bool ok = audio_pci_routed(&audio_io, &copy);
    assert(cfg_writes + elcr_writes + port_writes == before && flags == 0x200);
    return ok;
}
/* The records of evidence rc17-vmw/serial.log, lines 30-55: VMware
 * Workstation, 440BX, the PIIX4 ISA bridge at 00:07.0, a $PIR table of 20
 * entries whose compatible router is 8086:122e, BIOS lines 9, 11, 10. */
static void vmware(void)
{
    machine();
    add(0, 0, 0, 0x8086, 0x7190, 6, 0, 0, 0);
    add(0, 1, 0, 0x8086, 0x7191, 6, 4, 0, 0);
    add(0, 7, 0, 0x8086, 0x7110, 6, 1, 0, 0);
    add(0, 7, 1, 0x8086, 0x7111, 1, 1, 0, 0)->prog_if = 0x8a;
    add(0, 0x0f, 0, 0x15ad, 0x0405, 3, 0, 1, 9);
    add(0, 0x10, 0, 0x8086, 0x100f, 2, 0, 1, 11);
    add(0, 0x11, 0, 0x1274, 0x1371, 4, 1, 1, 10);
    memcpy(cfg[0][7 << 3] + 0x60, LINKS(9, 11, 10, 0x80), 4);
    elcr[1] = 0x0e;
    pir(0, 7 << 3, 0, 0x8086, 0x122e);
    for (unsigned i = 0; i < 20; i++) {
        unsigned dev = i < 17 ? 15 + i : i == 17 ? 0 : i == 18 ? 7 : 1;
        slot(0, dev << 3, LINKS((uint8_t)(0x60 + (i & 3)), (uint8_t)(0x60 + ((i + 1) & 3)), (uint8_t)(0x60 + ((i + 2) & 3)),
                                (uint8_t)(0x60 + ((i + 3) & 3))), 0xdef8, i < 17 ? i + 1 : 0);
    }
    pir_install(0xde80);
}
/* rc17-vbox/serial.log, lines 34-71: VirtualBox 7, PIIX3 at 00:01.0, the
 * 82801AA AC'97 as an ordinary slot device at 00:05.0 on link 60h, IRQ 11. */
static void virtualbox(void)
{
    machine();
    add(0, 0, 0, 0x8086, 0x1237, 6, 0, 0, 0);
    add(0, 1, 0, 0x8086, 0x7000, 6, 1, 0, 0);
    add(0, 2, 0, 0x15ad, 0x0405, 3, 0, 1, 10);
    add(0, 3, 0, 0x8086, 0x100e, 2, 0, 1, 9);
    add(0, 4, 0, 0x80ee, 0xcafe, 8, 0x80, 1, 11);
    add(0, 5, 0, 0x8086, 0x2415, 4, 1, 1, 11);
    add(0, 7, 0, 0x8086, 0x7113, 6, 0x80, 1, 9);
    memcpy(cfg[0][1 << 3] + 0x60, LINKS(11, 10, 9, 11), 4);
    elcr[1] = 0x0e;
    pir(0, 1 << 3, 0, 0x8086, 0x7000);
    for (unsigned dev = 1; dev <= 30; dev++)
        slot(0, dev << 3, LINKS((uint8_t)(0x60 + ((dev - 1) & 3)), (uint8_t)(0x60 + (dev & 3)), (uint8_t)(0x60 + ((dev + 1) & 3)),
                                (uint8_t)(0x60 + ((dev + 2) & 3))), 0xdef8, dev);
    pir_install(0xf160);
}
static void test_audio_route(void)
{
    vmware(); run();
    assert(fn_has(0, 0x11, 0, "pin=A entry=00:11/A link=62 mask=def8 firmware_line=10 readback=10 route=kept irq=10 "
                              "wanted=0 reason=ok mask_mismatch=0 claim=held"));
    assert(record("[pirq] done kept=3 programmed=0 other=0 unrouted=0 writes=0 held=0e00 elcr=0e00->0e00"));
    assert(audio_route(0, 0x11, 0) && pci_irq_confirmed(inventory_at(0, 0x11, 0)));
    /* Faults: the router gives another IRQ, reads disabled or floats; the
     * line is edge; the ELCR floats; INTx is off; no pin; the line moved. */
    uint8_t *link = &cfg[0][7 << 3][0x62];
    static const uint8_t wrong[] = { 11, 0x80, 0x8a, 0, 0xff };
    for (unsigned i = 0; i < ARRAY_SIZE(wrong); i++) { *link = wrong[i]; assert(!audio_route(0, 0x11, 0)); }
    *link = 10;
    elcr[1] = 0x0a; assert(!audio_route(0, 0x11, 0));
    elcr[1] = 0xff; assert(!audio_route(0, 0x11, 0));
    elcr[1] = 0x0e;
    struct pci_func *card = inventory_at(0, 0x11, 0);
    card->command = 0x400; assert(!pci_irq_confirmed(card)); card->command = 0;
    card->irq_pin = 0; assert(!audio_route(0, 0x11, 0)); card->irq_pin = 1;
    card->irq_line = 11; assert(!audio_route(0, 0x11, 0)); card->irq_line = 10;
    assert(audio_route(0, 0x11, 0));
    /* Safe mode steers nothing; the firmware's route is still proved. */
    vmware(); g_boot.flags = CBI_F_SAFE_MODE; run(); assert(audio_route(0, 0x11, 0) && !cfg_writes && !elcr_writes);
    /* Only the firmware's word for the line: no table, or no known router. */
    vmware(); memset(bios, 0, sizeof(bios)); run(); assert(pci_irq_routed(inventory_at(0, 0x11, 0)) && !audio_route(0, 0x11, 0));
    vmware(); inventory_at(0, 7, 0)->device = 0x4321; table[12] = table[13] = table[14] = table[15] = 0; pir_install(0xde80); run();
    assert(!audio_route(0, 0x11, 0));
    /* A route steering programmed is proved like the firmware's. */
    vmware(); inventory_at(0, 0x11, 0)->irq_line = 0; cfg[0][0x11 << 3][0x3c] = 0; cfg[0][7 << 3][0x62] = 0x80; elcr[1] = 0x0a; run();
    assert(fn_has(0, 0x11, 0, "route=programmed") && audio_route(0, 0x11, 0));

    virtualbox(); run();
    assert(fn_has(0, 5, 0, "link=60 mask=def8 firmware_line=11 readback=11 route=kept irq=11") && audio_route(0, 5, 0));
    cfg[0][1 << 3][0x60] = 10; assert(!audio_route(0, 5, 0));

    /* QEMU, with and without the SMBIOS flag; a slot the table omits. */
    for (unsigned piix4 = 0; piix4 < 2; piix4++) {
        qemu(piix4 ? 0x7110 : 0x7000); run(); assert(audio_route(0, 4, 0));
        g_boot.flags = 0; assert(audio_route(0, 4, 0) && !audio_route(0, 8, 0));
    }
    /* The other routers of the table, one link each: a routed line is
     * proved, a changed readback is not. */
    static const struct { uint16_t vendor, device; uint8_t link, reg, good, bad; } routers[] = {
        { 0x8086, 0x7000, 0x61, 0x61, 11, 10 },     /* PIIX3 */
        { 0x8086, 0x7110, 0x63, 0x63, 11, 0x80 },   /* PIIX4 */
        { 0x8086, 0x248c, 0x68, 0x68, 11, 0x80 },   /* ICH3-M PIRQE, above the old 60h-63h limit */
        { 0x1106, 0x0596, 2, 0x56, 0x0b, 0x0a },    /* VIA 82C596: nibbles at 55h */
        { 0x1106, 0x0586, 2, 0x56, 0x0b, 0x0a },    /* VIA 82C586: link 2 is nibble 2 */
        { 0x1039, 0x0008, 0x41, 0x41, 11, 0x8b },   /* SiS 85C503 */
        { 0x10b9, 0x1533, 1, 0x48, 9, 1 },          /* ALi M1533: 9 means IRQ 11 */
        { 0x1022, 0x7443, 1, 0x56, 0x0b, 0x0a },    /* AMD-768 */
    };
    for (unsigned i = 0; i < ARRAY_SIZE(routers); i++) {
        machine();
        add(0, 7, 0, routers[i].vendor, routers[i].device, 6, 1, 0, 0);
        add(0, 9, 0, 0x1274, 0x1371, 4, 1, 1, 11);
        cfg[0][7 << 3][routers[i].reg] = routers[i].good; elcr[1] = 0x08;
        pir(0, 7 << 3, 0, routers[i].vendor, routers[i].device);
        slot(0, 9 << 3, LINKS(routers[i].link, 0, 0, 0), 0xdef8, 1); pir_install(0x1000); run();
        assert(fn_has(0, 9, 0, "route=kept irq=11") && audio_route(0, 9, 0));
        cfg[0][7 << 3][routers[i].reg] = routers[i].bad; assert(!audio_route(0, 9, 0));
    }
    /* Behind a PCI-PCI bridge the pin is swizzled to the bridge's entry. */
    machine();
    add(0, 7, 0, 0x8086, 0x7110, 6, 1, 0, 0); bridge(0, 9, 1, 1, 0, 0); add(1, 5, 0, 0x1274, 0x1371, 4, 1, 1, 11);
    cfg[0][7 << 3][0x61] = 11; elcr[1] = 0x08; pir(0, 7 << 3, 0, 0x8086, 0x122e);
    slot(0, 9 << 3, LINKS(0x60, 0x61, 0x62, 0x63), 0xdef8, 1); pir_install(0x1000); run();
    assert(audio_route(1, 5, 0)); cfg[0][7 << 3][0x61] = 0x80; assert(!audio_route(1, 5, 0));
    /* Two functions on one unrouted link with different lines: the link's
     * IRQ is proved for one only. */
    vmware(); inventory_at(0, 0x10, 0)->irq_line = 9; cfg[0][0x10 << 3][0x3c] = 9; run();
    assert(fn_has(0, 0x10, 0, "route=conflict") && !audio_route(0, 0x10, 0) && audio_route(0, 0x11, 0));
    puts("fx-vmpolish audio route proof: VMware and VirtualBox records, QEMU PIIX3/PIIX4, eight routers, bridge swizzle, "
         "programmed route; wrong/disabled/floating link, edge or floating ELCR, conflict, no table, no router refused PASS");
}

int main(void)
{
    test_audio_route();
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
    test_irq12();
    test_ide_irqs();
    test_isa_typical();
    test_root_bus();
    test_resume();
    test_safe_mode_and_ide();
    test_sibling_line();
    test_com_owner();
    test_sibling_limit();
    test_exclusive_list();
    test_resume_lines();
    test_dry_run();
    test_link_order();
    test_routed_legacy();
    test_vga_guess_alone();
    test_vga_guess_before_card();
    puts("PCI interrupt steering: E500 shape (unrouted CardBus links and e100 programmed, USB kept, Safe mode records only), "
         "ICH, VIA, SiS, ALi, AMD and the other Linux routers, compatible-router entry, docking-station bridges, "
         "bad/absent tables and $IRT, ISA conflicts and penalties, QEMU PIIX3/PIIX4 and T23 routes kept with no write, "
         "bounded records; round 2: IRQ 12 and IDE 14/15 never steered, IRQ 5 and BDA COM penalties, root-bus stop, "
         "resume re-route, compatibility-mode IDE left alone, sibling line; round 3: BDA COM IRQs never steered, "
         "sibling line only 9-11, IRQ 5 by the exclusive list, 3Ch after resume, Safe mode dry run equals steering on "
         "3000 generated machines, legacy lines not reported routed; round 4: no guessed line for a display function on a routable link PASS");
}
