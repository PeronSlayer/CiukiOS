/* PCI INTx routing through the BIOS IRQ routing table and the chipset's
 * PIRQ router (fx-pirq; sources and decisions in docs/validation/fx-pirq.md).
 *
 * This is Linux v6.12 arch/x86/pci/irq.c in the CiukiOS registry model:
 * pirq_find_routing_table ($PIR, then AMI's $IRT), pirq_find_router with
 * every router of its table and the table's compatible-router entry,
 * pcibios_irq_init's penalties, pcibios_fixup_irqs and pcibios_lookup_irq
 * (a link the firmware routed is kept; an unrouted link gets the IRQ of its
 * bitmap with the lowest penalty; the IRQ becomes level-triggered in the
 * ELCR, elcr_set_level_irq). Windows 98 steers the same way from the same
 * table and holds each steered IRQ away from ISA use ("IRQ Holder for PCI
 * Steering", Microsoft KB 182604): the registry claim `pci-steering`.
 *
 * Where CiukiOS differs from Linux, and why:
 *  - every function with an interrupt pin is routed once at boot. This is
 *    a CiukiOS choice: in PIC mode Linux routes a device at
 *    pci_enable_device (pirq_enable_irq); its boot loop over all devices
 *    runs only under the I/O APIC with pci=routeirq (irq.c:1682). The
 *    CiukiOS drivers read the line from the registry inventory before
 *    they start;
 *  - the function's Interrupt Line register (3Ch) is written with the
 *    routed IRQ when it differs (the directive; Linux keeps dev->irq in
 *    memory and writes 3Ch only for VIA, quirk_via_vlink);
 *  - can_request_irq (pirq_can_request) knows the legacy owners whose
 *    claims are exclusive in this kernel, whenever they start: IRQ 12
 *    (i8042 and the firmware-input fallback claim 1 and 12 together and
 *    fail whole on a foreign reservation), IRQ 14/15 unless every IDE
 *    function of the inventory has that channel in native mode (ata.c
 *    claims a compatibility-mode or ISA channel's IRQ exclusively), the
 *    IRQs of the legacy COM ports the BIOS data area lists (com.c claims
 *    them exclusively as com-isa), and the registry's exclusive claims
 *    (timer, cascade, the logger's UART). Such an IRQ is never programmed
 *    into a link, never taken from a link that reads it back, never made
 *    level-triggered, never held and never written by steering to a
 *    function's line (pci_irq_resume only writes back the boot value of
 *    3Ch, which may be a legacy owner's line the firmware left there):
 *    Linux's own IDE, i8042 and 8250 handlers survive what Linux does
 *    there, these owners do not. Linux only penalises an active ISA IRQ
 *    (pirq_penalize_isa_irq) because it assigns after the ISA PnP and
 *    ACPI resource scans; steering runs before them;
 *  - IRQ 5 carries the "typical ISA" penalty of Linux
 *    drivers/acpi/pci_link.c (acpi_isa_irq_penalty: "IRQ5 sometimes
 *    SoundBlaster") unless the table's PCI-exclusive list names it: then
 *    it is 0 as in irq.c's own table, and steering chooses what Linux
 *    chooses;
 *  - a function without a line on an unrouted link takes the firmware's
 *    line of another function on that link before a bitmap choice, when
 *    that line is 9, 10 or 11 (in Linux the first driver to enable its
 *    device decides);
 *  - a compatibility-mode IDE function (class 01/01, both channels on
 *    14/15) is not steered: no link is programmed for it and its 3Ch is
 *    not written;
 *  - an IRQ the PIIX4 data sheet reserves (0, 1, 2, 8, 13; 82371AB 4.1.10
 *    and 4.2.2.9-10) is never assigned and never made level-triggered;
 *  - Safe mode only records (the "Use IRQ Steering" check box of Windows
 *    98 cleared: the firmware's routes are used as they are): no hardware
 *    write, no inventory change, no holder, no guessed line. Its records
 *    are a dry run: `wanted` is the IRQ a boot with steering gives the
 *    function's link;
 *  - pci_irq_resume re-applies after a firmware suspend what Linux
 *    re-routes when a driver re-enables its device (pci_enable_device ->
 *    pcibios_enable_irq -> pcibios_lookup_irq "assigned") and restores
 *    with the ELCR (i8259A_resume, restore_ELCR) and with the saved
 *    header (pci_restore_state: the Interrupt Line register).
 * Not ported from Linux: the two DMI quirks (broken_hp_bios_irq9 for HP
 * Pavilion N5400 notebooks, acer_tm360_irqrouting for the TravelMate 360),
 * pci=usepirqmask (PCI_USE_PIRQ_MASK; a line outside the bitmap is kept
 * and flagged, Linux's default), pirq_peer_trick (peer root buses named
 * only by the table), the PCI BIOS call for the table (PCI_BIOS_IRQ_SCAN)
 * and the I/O APIC paths.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/registry.h>

#define PIRQ_FUNCS 32u                  /* registry.c MAX_PCI */
#define PIRQ_HEADER 32u                 /* struct irq_routing_table */
#define PIRQ_SLOT 16u                   /* struct irq_info */
#define PIRQ_ENTRY_RECORDS 32u          /* table entries logged at boot */
/* IRQs a PCI link may use: PIIX4 4.1.10 (3-7, 9-12, 14, 15). */
#define PIRQ_VALID 0xdef8u
/* Linux pcibios_irq_mask: "Never use: 0, 1, 2". */
#define PIRQ_LINUX_MASK 0xfff8u
#define PIRQ_OWNER "pci-steering"

enum pirq_route {
    PIRQ_NONE,          /* no pin, or nothing known and no firmware line */
    PIRQ_FIRMWARE,      /* the firmware's line, no table route (Linux: dev->irq as it is) */
    PIRQ_KEPT,          /* Linux "found": the router already routes the link */
    PIRQ_PROGRAMMED,    /* Linux "assigned": this boot programmed the link */
    PIRQ_HARDCODED,     /* link F0h-FFh */
    PIRQ_GUESSED,       /* one IRQ in the bitmap, no router readback */
    PIRQ_CONFLICT,      /* the function's line and its link disagree; the line stays */
};
enum pirq_reason {
    PIRQ_R_OK, PIRQ_R_NO_PIN, PIRQ_R_NO_TABLE, PIRQ_R_NO_ENTRY, PIRQ_R_NOT_CONNECTED,
    PIRQ_R_NO_ROUTER, PIRQ_R_NO_IRQ, PIRQ_R_VGA, PIRQ_R_SAFE_MODE, PIRQ_R_RESERVED_IRQ,
    PIRQ_R_LEGACY_OWNER,    /* the IRQ belongs to an exclusive legacy owner (12, 14/15, a registry claim) */
    PIRQ_R_COMPAT_IDE,      /* a compatibility-mode IDE function: its interrupt is IRQ 14/15, not its pin */
};
struct pirq_fn {
    uint8_t route, reason, link, pin;   /* pin: after swizzling, at the table entry */
    uint8_t irq;                        /* Linux dev->irq */
    uint8_t firmware_line;              /* 3Ch at enumeration */
    uint8_t entry_bus, entry_dev;       /* the table entry used */
    uint8_t readback;                   /* the router's answer before any write */
    uint8_t mismatch;                   /* the firmware's line is not in the bitmap */
    uint8_t wanted;                     /* the link's IRQ the function did not take (conflict, Safe mode, legacy) */
    uint8_t dry;                        /* Safe mode: the IRQ a boot with steering gives a function without a line */
    uint16_t mask;
};
/* The routers of Linux's pirq_routers table, by its names. */
enum pirq_kind {
    PIRQ_K_NONE, PIRQ_K_ESC, PIRQ_K_PIIX, PIRQ_K_IB, PIRQ_K_VIA, PIRQ_K_FINALI, PIRQ_K_ALI, PIRQ_K_ITE, PIRQ_K_OPTI,
    PIRQ_K_SIS497, PIRQ_K_SIS503, PIRQ_K_CYRIX, PIRQ_K_VLSI, PIRQ_K_SERVERWORKS, PIRQ_K_AMD756, PIRQ_K_AMD766,
    PIRQ_K_AMD768, PIRQ_K_PICO, PIRQ_K_PICO_BB,
};
static const char *const pirq_kind_name[] = {
    "none", "PCEB/ESC", "PIIX/ICH", "PSC/IB", "VIA", "FinALi", "ALI", "ITE", "OPTI", "SiS85C497", "SiS85C503", "NatSemi",
    "VLSI 82C534", "ServerWorks", "AMD756", "AMD766", "AMD768", "PicoPower PT86C523", "PicoPower PT86C523 rev. BB+",
};
_Static_assert(sizeof(pirq_kind_name) / sizeof(pirq_kind_name[0]) == PIRQ_K_PICO_BB + 1, "one name per router kind");
struct pirq_router {
    unsigned kind;
    int (*get)(unsigned pirq);
    int (*set)(unsigned pirq, unsigned irq);
    void (*lvl)(unsigned pirq, unsigned irq);
};

static const uint8_t *pirq_table;       /* $PIR image, or the converted $IRT */
static uint32_t pirq_table_phys;
static bool pirq_table_irt;
static unsigned pirq_entries;
static struct pirq_router pirq_router;
static const struct pci_func *pirq_router_dev;
static unsigned pirq_penalty[16];
static struct pirq_fn pirq_fn[PIRQ_FUNCS];
static uint8_t pirq_set_links[32];      /* links this boot programmed */
/* The IRQ of each link found routed or programmed (for resume); in Safe
 * mode also the one steering would have programmed (for the records). */
static uint8_t pirq_link_irq[256];
static uint16_t pirq_legacy_isa;        /* IRQs of the legacy COM ports the BIOS data area lists */
static uint16_t pirq_level_done;        /* elcr_set_level_irq's elcr_irq_mask */
static uint16_t pirq_held;              /* lines with a pci-steering claim */
static bool pirq_steer;
static unsigned pirq_writes;            /* router, ELCR and 3Ch writes of this boot */
/* $IRT has no alignment or size word: Linux converts it to a $PIR image
 * (pirq_convert_irt_table, kzalloc). At most 255 entries. */
static uint8_t pirq_irt_image[PIRQ_HEADER + 255u * PIRQ_SLOT];

static unsigned pirq_le16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }

/* ---- configuration mechanism #1, byte access (Linux arch/x86/pci/
 * direct.c pci_conf1_read/write: the byte at data port CFCh + (reg & 3)) */
static uint32_t pirq_cfg32(unsigned bus, unsigned devfn, unsigned off)
{
    uint32_t f = irq_save();
    outl(0xcf8, 0x80000000u | (uint32_t)bus << 16 | (uint32_t)devfn << 8 | (off & 0xfc));
    uint32_t v = inl(0xcfc);
    irq_restore(f);
    return v;
}
static uint8_t pirq_cfg8(unsigned bus, unsigned devfn, unsigned off)
{
    uint32_t f = irq_save();
    outl(0xcf8, 0x80000000u | (uint32_t)bus << 16 | (uint32_t)devfn << 8 | (off & 0xfc));
    uint8_t v = inb((uint16_t)(0xcfc + (off & 3)));
    irq_restore(f);
    return v;
}
static void pirq_cfg8_write(unsigned bus, unsigned devfn, unsigned off, uint8_t v)
{
    uint32_t f = irq_save();
    outl(0xcf8, 0x80000000u | (uint32_t)bus << 16 | (uint32_t)devfn << 8 | (off & 0xfc));
    outb((uint16_t)(0xcfc + (off & 3)), v);
    irq_restore(f);
    pirq_writes++;
}
static unsigned pirq_devfn(const struct pci_func *p) { return (unsigned)p->dev << 3 | p->fn; }
static uint8_t router_read(unsigned off) { return pirq_cfg8(pirq_router_dev->bus, pirq_devfn(pirq_router_dev), off & 255); }
static void router_write(unsigned off, unsigned v)
{ pirq_cfg8_write(pirq_router_dev->bus, pirq_devfn(pirq_router_dev), off & 255, (uint8_t)v); }

/* ---- the routers (Linux v6.12 arch/x86/pci/irq.c, lines 243-951) ---- */

/* elcr_set_level_irq. The reserved bits of ELCR1/ELCR2 stay zero. */
static void pirq_elcr_set(unsigned irq)
{
    uint16_t port = (uint16_t)(0x4d0 + (irq >> 3));
    uint8_t mask = (uint8_t)(1u << (irq & 7)), val = inb(port);
    if (!(val & mask)) { outb(port, val | mask); pirq_writes++; }
}
static void pirq_elcr_level(unsigned irq)
{
    if (irq >= 16 || !(PIRQ_VALID & (1u << irq)) || (pirq_level_done & (1u << irq)) || !pirq_steer) return;
    pirq_level_done |= (uint16_t)(1u << irq);
    pirq_elcr_set(irq);
}

/* The PC configuration register pair 22h/23h (asm/pc-conf-reg.h). */
static uint8_t pc_conf_get(uint8_t reg) { outb(0x22, reg); return inb(0x23); }
static void pc_conf_set(uint8_t reg, uint8_t data) { outb(0x22, reg); outb(0x23, data); }

/* "Common IRQ routing practice: nibbles in config space". */
static unsigned read_config_nybble(unsigned offset, unsigned nr)
{
    uint8_t x = router_read(offset + (nr >> 1));
    return (nr & 1) ? (x >> 4) : (x & 0xf);
}
static void write_config_nybble(unsigned offset, unsigned nr, unsigned val)
{
    unsigned reg = offset + (nr >> 1);
    uint8_t x = router_read(reg);
    x = (nr & 1) ? (uint8_t)((x & 0x0f) | (val << 4)) : (uint8_t)((x & 0xf0) | val);
    router_write(reg, x);
}

/* ALi M1487 (FinALi), identified by the M1489: index 42h/43h behind lock
 * register 03h (key C5h); sensitivity register 44h. */
static int pirq_finali_get(unsigned pirq)
{
    static const uint8_t irqmap[16] = { 0, 9, 3, 10, 4, 5, 7, 6, 0, 11, 0, 12, 0, 14, 0, 15 };
    unsigned index = (pirq & 1) << 1 | (pirq & 8) >> 3;
    uint32_t f = irq_save();
    pc_conf_set(0x03, 0xc5);
    uint8_t reg = pc_conf_get((uint8_t)(0x42 + (index >> 1)));
    pc_conf_set(0x03, 0);
    irq_restore(f);
    return irqmap[(index & 1) ? reg >> 4 : reg & 0xf];
}
static int pirq_finali_set(unsigned pirq, unsigned irq)
{
    static const uint8_t irqmap[16] = { 0, 0, 0, 2, 4, 5, 7, 6, 0, 1, 3, 9, 11, 0, 13, 15 };
    uint8_t val = irqmap[irq & 15];
    if (!val) return 0;
    unsigned index = (pirq & 1) << 1 | (pirq & 8) >> 3;
    uint8_t reg = (uint8_t)(0x42 + (index >> 1));
    uint32_t f = irq_save();
    pc_conf_set(0x03, 0xc5);
    uint8_t x = pc_conf_get(reg);
    x = (index & 1) ? (uint8_t)((x & 0x0f) | (val << 4)) : (uint8_t)((x & 0xf0) | val);
    pc_conf_set(reg, x);
    pc_conf_set(0x03, 0);
    irq_restore(f);
    pirq_writes++;
    return 1;
}
static void pirq_finali_lvl(unsigned pirq, unsigned irq)
{
    uint8_t mask = (uint8_t)~((pirq & 0xf0u) >> 4);
    pirq_elcr_level(irq);
    if (!pirq_steer) return;
    uint32_t f = irq_save();
    pc_conf_set(0x03, 0xc5);
    uint8_t trig = pc_conf_get(0x44);
    bool change = (trig & mask) != trig;
    /* Linux writes the register back unconditionally; the value is the
     * same. Written only when a bit changes, so that a resume that finds
     * the router as it was counts no write. */
    if (change) pc_conf_set(0x44, trig & mask);
    pc_conf_set(0x03, 0);
    irq_restore(f);
    if (change) pirq_writes++;
}

/* "ALI pirq entries are damn ugly": nibbles at 48h, IRQ numbers mapped. */
static int pirq_ali_get(unsigned pirq)
{
    static const uint8_t irqmap[16] = { 0, 9, 3, 10, 4, 5, 7, 6, 1, 11, 0, 12, 0, 14, 0, 15 };
    if (!pirq || pirq > 16) return 0;
    return irqmap[read_config_nybble(0x48, pirq - 1)];
}
static int pirq_ali_set(unsigned pirq, unsigned irq)
{
    static const uint8_t irqmap[16] = { 0, 8, 0, 2, 4, 5, 7, 6, 0, 1, 3, 9, 11, 0, 13, 15 };
    unsigned val = irqmap[irq & 15];
    if (!val || !pirq || pirq > 16) return 0;
    write_config_nybble(0x48, pirq - 1, val);
    return 1;
}

/* Intel 82374 ESC, identified by the 82375 PCEB: index 60h-63h behind the
 * ESC ID register 02h (key 0Fh); PIIX semantics. */
static int pirq_esc_get(unsigned pirq)
{
    unsigned reg = pirq >= 1 && pirq <= 4 ? pirq + 0x60 - 1 : pirq;
    uint32_t f = irq_save();
    pc_conf_set(0x02, 0x0f);
    uint8_t x = pc_conf_get((uint8_t)reg);
    pc_conf_set(0x02, 0);
    irq_restore(f);
    return x < 16 ? x : 0;
}
static int pirq_esc_set(unsigned pirq, unsigned irq)
{
    unsigned reg = pirq >= 1 && pirq <= 4 ? pirq + 0x60 - 1 : pirq;
    uint32_t f = irq_save();
    pc_conf_set(0x02, 0x0f);
    pc_conf_set((uint8_t)reg, (uint8_t)irq);
    pc_conf_set(0x02, 0);
    irq_restore(f);
    pirq_writes++;
    return 1;
}

/* "The Intel PIIX4 pirq rules are fairly simple: "pirq" is just a pointer
 * to the config space." PIRQRC[A:D] 60h-63h, ICH PIRQ[E:H] 68h-6Bh; bit 7
 * set is routing disabled (82371AB 4.1.10), read as "not routed". */
static int pirq_piix_get(unsigned pirq)
{
    uint8_t x = router_read(pirq);
    return x < 16 ? x : 0;
}
static int pirq_piix_set(unsigned pirq, unsigned irq) { router_write(pirq, irq); return 1; }

/* Intel 82426EX IB: 66h and 67h, PIIX semantics. */
static int pirq_ib_get(unsigned pirq)
{
    uint8_t x = router_read(pirq >= 1 && pirq <= 2 ? pirq + 0x66 - 1 : pirq);
    return x < 16 ? x : 0;
}
static int pirq_ib_set(unsigned pirq, unsigned irq)
{ router_write(pirq >= 1 && pirq <= 2 ? pirq + 0x66 - 1 : pirq, irq); return 1; }

/* VIA: nibbles at 55h, "PIRQD is in the upper instead of lower 4 bits". */
static int pirq_via_get(unsigned pirq) { return (int)read_config_nybble(0x55, pirq == 4 ? 5 : pirq); }
static int pirq_via_set(unsigned pirq, unsigned irq) { write_config_nybble(0x55, pirq == 4 ? 5 : pirq, irq); return 1; }
/* VIA 82C586: another nibble map. */
static const uint8_t via586_map[5] = { 3, 2, 5, 1, 1 };
static int pirq_via586_get(unsigned pirq)
{ return pirq >= 1 && pirq <= 5 ? (int)read_config_nybble(0x55, via586_map[pirq - 1]) : 0; }
static int pirq_via586_set(unsigned pirq, unsigned irq)
{
    if (pirq < 1 || pirq > 5) return 0;
    write_config_nybble(0x55, via586_map[pirq - 1], irq);
    return 1;
}

/* ITE 8330G: nibbles at 43h. */
static const uint8_t ite_map[4] = { 1, 0, 2, 3 };
static int pirq_ite_get(unsigned pirq)
{ return pirq >= 1 && pirq <= 4 ? (int)read_config_nybble(0x43, ite_map[pirq - 1]) : 0; }
static int pirq_ite_set(unsigned pirq, unsigned irq)
{
    if (pirq < 1 || pirq > 4) return 0;
    write_config_nybble(0x43, ite_map[pirq - 1], irq);
    return 1;
}

/* OPTi: "high four bits are nibble pointer", nibbles at B8h. */
static int pirq_opti_get(unsigned pirq) { return (int)read_config_nybble(0xb8, pirq >> 4); }
static int pirq_opti_set(unsigned pirq, unsigned irq) { write_config_nybble(0xb8, pirq >> 4, irq); return 1; }

/* Cyrix 5520: nibbles at 5Ch, INTA/INTB and INTC/INTD swapped in pairs. */
static int pirq_cyrix_get(unsigned pirq) { return pirq ? (int)read_config_nybble(0x5c, (pirq - 1) ^ 1) : 0; }
static int pirq_cyrix_set(unsigned pirq, unsigned irq)
{
    if (!pirq) return 0;
    write_config_nybble(0x5c, (pirq - 1) ^ 1, irq);
    return 1;
}

/* SiS 85C497 (in the 85C496's space): C0h-C3h, bit 7 enables. */
static int pirq_sis497_get(unsigned pirq)
{
    uint8_t x = router_read(pirq >= 1 && pirq <= 4 ? pirq + 0xc0 - 1 : pirq);
    return (x & 0x80) ? (x & 0x0f) : 0;
}
static int pirq_sis497_set(unsigned pirq, unsigned irq)
{
    unsigned reg = pirq >= 1 && pirq <= 4 ? pirq + 0xc0 - 1 : pirq;
    uint8_t x = router_read(reg);
    x &= (uint8_t)~(0x0f | 0x80);
    x |= irq ? (uint8_t)(0x80 | irq) : 0x0f;
    router_write(reg, x);
    return 1;
}

/* SiS 85C503: 41h-44h for INTA-INTD (link 1-4 or 41h-44h), bit 7 set is
 * disabled, bits 6:4 belong to on-chip devices and are preserved. */
static int pirq_sis503_get(unsigned pirq)
{
    uint8_t x = router_read(pirq >= 1 && pirq <= 4 ? pirq + 0x40 : pirq);
    return (x & 0x80) ? 0 : (x & 0x0f);
}
static int pirq_sis503_set(unsigned pirq, unsigned irq)
{
    unsigned reg = pirq >= 1 && pirq <= 4 ? pirq + 0x40 : pirq;
    uint8_t x = router_read(reg);
    x &= (uint8_t)~(0x0f | 0x80);
    x |= irq ? (uint8_t)irq : 0x80;
    router_write(reg, x);
    return 1;
}

/* VLSI 82C534: nibbles at 74h, PIRQ 1-8. */
static int pirq_vlsi_get(unsigned pirq) { return pirq >= 1 && pirq <= 8 ? (int)read_config_nybble(0x74, pirq - 1) : 0; }
static int pirq_vlsi_set(unsigned pirq, unsigned irq)
{
    if (pirq < 1 || pirq > 8) return 0;
    write_config_nybble(0x74, pirq - 1, irq);
    return 1;
}

/* ServerWorks: index C00h (the link value), redirect C01h. */
static int pirq_serverworks_get(unsigned pirq)
{
    uint32_t f = irq_save();
    outb(0xc00, (uint8_t)pirq);
    int irq = inb(0xc01) & 0xf;
    irq_restore(f);
    return irq;
}
static int pirq_serverworks_set(unsigned pirq, unsigned irq)
{
    uint32_t f = irq_save();
    outb(0xc00, (uint8_t)pirq);
    outb(0xc01, (uint8_t)irq);
    irq_restore(f);
    pirq_writes++;
    return 1;
}

/* AMD 756/766/768: nibbles at 56h, PIRQA-PIRQD. */
static int pirq_amd756_get(unsigned pirq) { return pirq >= 1 && pirq <= 4 ? (int)read_config_nybble(0x56, pirq - 1) : 0; }
static int pirq_amd756_set(unsigned pirq, unsigned irq)
{
    if (pirq >= 1 && pirq <= 4) write_config_nybble(0x56, pirq - 1, irq);
    return 1;
}

/* PicoPower PT86C523: index 24h, data 26h, nibbles from index 10h. */
static int pirq_pico_get(unsigned pirq)
{
    if (!pirq) return 0;
    uint32_t f = irq_save();
    outb(0x24, (uint8_t)(0x10 + ((pirq - 1) >> 1)));
    uint8_t x = inb(0x26);
    irq_restore(f);
    return ((pirq - 1) & 1) ? (x >> 4) : (x & 0xf);
}
static int pirq_pico_set(unsigned pirq, unsigned irq)
{
    if (!pirq) return 0;
    uint32_t f = irq_save();
    outb(0x24, (uint8_t)(0x10 + ((pirq - 1) >> 1)));
    uint8_t x = inb(0x26);
    x = ((pirq - 1) & 1) ? (uint8_t)((x & 0x0f) | (irq << 4)) : (uint8_t)((x & 0xf0) | irq);
    outb(0x26, x);
    irq_restore(f);
    pirq_writes++;
    return 1;
}

/* ---- router recognition (intel_router_probe ... pico_router_probe) ---- */
static bool pirq_present(unsigned vendor, unsigned device)
{
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (p && p->vendor == vendor && p->device == device) return true;
    }
    return false;
}
static bool pirq_use(struct pirq_router *r, unsigned kind, int (*get)(unsigned), int (*set)(unsigned, unsigned))
{
    r->kind = kind; r->get = get; r->set = set;
    return true;
}
static bool intel_router_probe(struct pirq_router *r, const struct pci_func *router, unsigned device)
{
    (void)router;
    /* "440GX has a proprietary PIRQ router -- don't use it" */
    if (pirq_present(0x8086, 0x71a0) || pirq_present(0x8086, 0x71a2)) return false;
    static const uint16_t piix[] = {
        0x122e, 0x7000, 0x7110, 0x1234, 0x7198,         /* 82371FB/SB/AB/MX, 82443MX */
        0x2410, 0x2420, 0x2440, 0x244c, 0x2480, 0x248c, /* 82801AA/AB/BA/BAM/CA/CAM */
        0x24c0, 0x2450, 0x24d0, 0x25a1,                 /* 82801DB/E/EB, 6300ESB */
        0x2640, 0x2641, 0x27b8, 0x27b9, 0x27b0, 0x27bd, 0x27bc, 0x2670, /* ICH6, ICH7, TGP, ESB2 */
        0x2810, 0x2811, 0x2812, 0x2814, 0x2815,         /* ICH8 */
        0x2910, 0x2917, 0x2912, 0x2913, 0x2914, 0x2919, /* ICH9 */
        0x5031, 0x3a14, 0x3a16, 0x3a18, 0x3a1a, 0x1d40, 0x1d41, /* EP80579, ICH10, Patsburg */
    };
    if (device == 0x0482) return pirq_use(r, PIRQ_K_ESC, pirq_esc_get, pirq_esc_set);
    for (unsigned i = 0; i < ARRAY_SIZE(piix); i++)
        if (device == piix[i]) return pirq_use(r, PIRQ_K_PIIX, pirq_piix_get, pirq_piix_set);
    if (device == 0x0486) return pirq_use(r, PIRQ_K_IB, pirq_ib_get, pirq_ib_set);
    if ((device >= 0x3b00 && device <= 0x3b1f) || (device >= 0x1c41 && device <= 0x1c5f) ||
        (device >= 0x2310 && device <= 0x231f) || (device >= 0x1e40 && device <= 0x1e5f))
        return pirq_use(r, PIRQ_K_PIIX, pirq_piix_get, pirq_piix_set);
    return false;
}
static bool via_router_probe(struct pirq_router *r, const struct pci_func *router, unsigned device)
{
    /* "workarounds for some buggy BIOSes": Asus K7M, A7V-X and A7V600
     * report a 686, 8235 or 8237 as 586-compatible. */
    if (device == 0x0586 && (router->device == 0x0686 || router->device == 0x3177 || router->device == 0x3227))
        device = router->device;
    if (device == 0x0586) return pirq_use(r, PIRQ_K_VIA, pirq_via586_get, pirq_via586_set);
    if (device == 0x0596 || device == 0x0686 || device == 0x8231 || device == 0x3147 || device == 0x3177 ||
        device == 0x3227)
        return pirq_use(r, PIRQ_K_VIA, pirq_via_get, pirq_via_set);
    return false;
}
static bool ali_router_probe(struct pirq_router *r, const struct pci_func *router, unsigned device)
{
    (void)router;
    if (device == 0x1489) {
        r->lvl = pirq_finali_lvl;
        return pirq_use(r, PIRQ_K_FINALI, pirq_finali_get, pirq_finali_set);
    }
    if (device == 0x1533 || device == 0x1563) return pirq_use(r, PIRQ_K_ALI, pirq_ali_get, pirq_ali_set);
    return false;
}
static bool ite_router_probe(struct pirq_router *r, const struct pci_func *router, unsigned device)
{ (void)router; return device == 0xe886 && pirq_use(r, PIRQ_K_ITE, pirq_ite_get, pirq_ite_set); }
static bool opti_router_probe(struct pirq_router *r, const struct pci_func *router, unsigned device)
{ (void)router; return device == 0xc700 && pirq_use(r, PIRQ_K_OPTI, pirq_opti_get, pirq_opti_set); }
static bool sis_router_probe(struct pirq_router *r, const struct pci_func *router, unsigned device)
{
    (void)router;
    if (device == 0x0496) return pirq_use(r, PIRQ_K_SIS497, pirq_sis497_get, pirq_sis497_set);
    if (device == 0x0008) return pirq_use(r, PIRQ_K_SIS503, pirq_sis503_get, pirq_sis503_set);
    return false;
}
static bool cyrix_router_probe(struct pirq_router *r, const struct pci_func *router, unsigned device)
{ (void)router; return device == 0x0002 && pirq_use(r, PIRQ_K_CYRIX, pirq_cyrix_get, pirq_cyrix_set); }
static bool vlsi_router_probe(struct pirq_router *r, const struct pci_func *router, unsigned device)
{ (void)router; return device == 0x0102 && pirq_use(r, PIRQ_K_VLSI, pirq_vlsi_get, pirq_vlsi_set); }
static bool serverworks_router_probe(struct pirq_router *r, const struct pci_func *router, unsigned device)
{
    (void)router;
    return (device == 0x0200 || device == 0x0201) &&
           pirq_use(r, PIRQ_K_SERVERWORKS, pirq_serverworks_get, pirq_serverworks_set);
}
static bool amd_router_probe(struct pirq_router *r, const struct pci_func *router, unsigned device)
{
    (void)router;
    if (device == 0x740b) return pirq_use(r, PIRQ_K_AMD756, pirq_amd756_get, pirq_amd756_set);
    if (device == 0x7413) return pirq_use(r, PIRQ_K_AMD766, pirq_amd756_get, pirq_amd756_set);
    if (device == 0x7443) return pirq_use(r, PIRQ_K_AMD768, pirq_amd756_get, pirq_amd756_set);
    return false;
}
static bool pico_router_probe(struct pirq_router *r, const struct pci_func *router, unsigned device)
{
    (void)router;
    if (device == 0x0002) return pirq_use(r, PIRQ_K_PICO, pirq_pico_get, pirq_pico_set);
    if (device == 0x8002) return pirq_use(r, PIRQ_K_PICO_BB, pirq_pico_get, pirq_pico_set);
    return false;
}
static const struct {
    uint16_t vendor;
    bool (*probe)(struct pirq_router *r, const struct pci_func *router, unsigned device);
} pirq_routers[] = {
    { 0x8086, intel_router_probe }, { 0x10b9, ali_router_probe }, { 0x1283, ite_router_probe },
    { 0x1106, via_router_probe }, { 0x1045, opti_router_probe }, { 0x1039, sis_router_probe },
    { 0x1078, cyrix_router_probe }, { 0x1004, vlsi_router_probe }, { 0x1166, serverworks_router_probe },
    { 0x1022, amd_router_probe }, { 0x1066, pico_router_probe },
};
/* pirq_try_router: "First look for a router match", the table's
 * compatible router, then "Fall back to a device match". */
static bool pirq_try_router(struct pirq_router *r, const struct pci_func *dev)
{
    unsigned vendor = pirq_le16(pirq_table + 12), device = pirq_le16(pirq_table + 14);
    for (unsigned i = 0; i < ARRAY_SIZE(pirq_routers); i++) {
        if (vendor == pirq_routers[i].vendor && pirq_routers[i].probe(r, dev, device)) return true;
        if (dev->vendor == pirq_routers[i].vendor && pirq_routers[i].probe(r, dev, dev->device)) return true;
    }
    return false;
}
/* pirq_find_router. The router device is the one the table names when it
 * gives a compatible vendor, else the first function a handler accepts. */
static void pirq_find_router(void)
{
    pirq_router = (struct pirq_router){ .kind = PIRQ_K_NONE };
    pirq_router_dev = NULL;
    bool named = pirq_le16(pirq_table + 12) != 0;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (!p || p->vendor == 0xffff) continue;
        if (named && (p->bus != pirq_table[8] || pirq_devfn(p) != pirq_table[9])) continue;
        struct pirq_router r = { .kind = PIRQ_K_NONE };
        if (pirq_try_router(&r, p)) { pirq_router = r; pirq_router_dev = p; return; }
        if (named) return;
    }
}

/* ---- the table (pirq_check_routing_table, pirq_convert_irt_table,
 * pirq_find_routing_table) ---- */
static bool pirq_check_table(const uint8_t *addr, uint32_t room)
{
    if (room < PIRQ_HEADER || memcmp(addr, "$PIR", 4) || pirq_le16(addr + 4) != 0x0100) return false;
    unsigned size = pirq_le16(addr + 6);
    if (size % 16 || size < PIRQ_HEADER || size > room) return false;
    uint8_t sum = 0;
    for (unsigned i = 0; i < size; i++) sum = (uint8_t)(sum + addr[i]);
    return !sum;
}
static bool pirq_convert_irt(const uint8_t *addr, uint32_t room)
{
    if (room < 8 || memcmp(addr, "$IRT", 4) || !addr[5] || addr[4] < addr[5]) return false;
    unsigned used = addr[5];
    if (8 + used * PIRQ_SLOT > room) return false;
    memset(pirq_irt_image, 0, sizeof(pirq_irt_image));
    unsigned size = PIRQ_HEADER + used * PIRQ_SLOT;
    memcpy(pirq_irt_image, "$PIR", 4);
    pirq_irt_image[4] = 0x00; pirq_irt_image[5] = 0x01;
    pirq_irt_image[6] = (uint8_t)size; pirq_irt_image[7] = (uint8_t)(size >> 8);
    pirq_irt_image[10] = addr[6]; pirq_irt_image[11] = addr[7];     /* exclusive IRQs */
    memcpy(pirq_irt_image + PIRQ_HEADER, addr + 8, used * PIRQ_SLOT);
    uint8_t sum = 0;
    for (unsigned i = 0; i < size; i++) sum = (uint8_t)(sum + pirq_irt_image[i]);
    pirq_irt_image[31] = (uint8_t)-sum;
    return true;
}
static void pirq_find_table(void)
{
    const uint8_t *area = (const uint8_t *)P2V(0xf0000);
    pirq_table = NULL; pirq_table_phys = 0; pirq_table_irt = false; pirq_entries = 0;
    for (uint32_t off = 0; off < 0x10000 - PIRQ_HEADER; off += 16)
        if (pirq_check_table(area + off, 0x10000 - off)) {
            pirq_table = area + off; pirq_table_phys = 0xf0000 + off;
            break;
        }
    for (uint32_t off = 0; !pirq_table && off < 0x10000 - 8; off++)
        if (pirq_convert_irt(area + off, 0x10000 - off)) {
            pirq_table = pirq_irt_image; pirq_table_phys = 0xf0000 + off; pirq_table_irt = true;
        }
    if (pirq_table) pirq_entries = (pirq_le16(pirq_table + 6) - PIRQ_HEADER) / PIRQ_SLOT;
}

/* pirq_get_dev_info: "if a complete match is found, then give it
 * precedence over a slot match". */
static const uint8_t *pirq_dev_info(unsigned bus, unsigned devfn)
{
    const uint8_t *slot = NULL;
    for (unsigned i = 0; i < pirq_entries; i++) {
        const uint8_t *info = pirq_table + PIRQ_HEADER + i * PIRQ_SLOT;
        if (info[0] != bus) continue;
        if (info[1] == devfn) return info;
        if (!slot && (info[1] >> 3) == (devfn >> 3)) slot = info;
    }
    return slot;
}
/* The bridge (PCI-PCI or CardBus) whose secondary bus is `bus`: Linux
 * dev->bus->self. NULL for a root bus: bus 0 has no parent (Linux stops
 * at bus->parent == NULL), and a bridge the firmware did not number reads
 * secondary bus 0. Buses are numbered depth first, so a secondary bus is
 * above its bridge's own bus; requiring that also bounds the walk. */
static const struct pci_func *pirq_bus_bridge(unsigned bus)
{
    if (!bus) return NULL;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *b = pci_get(i);
        if (!b || b->vendor == 0xffff || b->bus >= bus) continue;
        unsigned type = b->header_type & 0x7f;
        if (type != 1 && type != 2) continue;
        if (((pirq_cfg32(b->bus, pirq_devfn(b), 0x18) >> 8) & 255) == bus) return b;
    }
    return NULL;
}
/* pirq_get_info: "walk the tree of bridges up adjusting the pin number
 * accordingly" (drivers/pci/irq.c pci_swizzle_interrupt_pin). */
static const uint8_t *pirq_get_info(const struct pci_func *dev, unsigned *pin)
{
    const uint8_t *info = pirq_dev_info(dev->bus, pirq_devfn(dev));
    unsigned temp_pin = *pin;
    for (unsigned depth = 0; !info && depth < 8; depth++) {
        const struct pci_func *bridge = pirq_bus_bridge(dev->bus);
        if (!bridge) break;
        temp_pin = ((temp_pin - 1 + dev->dev) % 4) + 1;
        info = pirq_dev_info(bridge->bus, pirq_devfn(bridge));
        dev = bridge;
    }
    *pin = temp_pin;
    return info;
}

/* A compatibility-mode IDE function: both channels on IRQ 14/15 (PCI IDE
 * Controller Specification 1.0, programming interface bits 0 and 2 clear).
 * Its interrupt pin is not its interrupt, and ata.c reads its line only for
 * a native-mode channel. */
static bool pirq_compat_ide(const struct pci_func *p)
{ return p->class_code == 1 && p->subclass == 1 && !(p->prog_if & 5); }
/* An IRQ (below 16) of a legacy owner whose claim is exclusive in this
 * kernel, whenever that owner starts:
 *  - IRQ 12: i8042.c acquire() and biosvm.c claim_input() claim IRQ 1 and
 *    12 as one transaction and refuse any other reservation on them, so a
 *    PCI claim of 12 takes the keyboard too;
 *  - IRQ 14 and 15: ata.c claim_channel() claims the IRQ of a
 *    compatibility-mode channel exclusively, and probes the ISA channels
 *    when the inventory has no IDE function at all. The IRQ is free only
 *    on evidence: at least one IDE function (class 01/01) and each one
 *    with that channel in native mode (bit 0 / bit 2 set);
 *  - the IRQ of a legacy COM port the BIOS data area lists: com.c
 *    reserve_route() claims it exclusively as com-isa and the port fails
 *    when the claim is refused. A BIOS lists a port only when it is
 *    enabled, so a PCI route on its IRQ is a firmware inconsistency. */
static bool pirq_legacy_owned(unsigned irq)
{
    if (irq == 12 || (pirq_legacy_isa & (1u << irq))) return true;
    if (irq == 14 || irq == 15) {
        bool native = false;
        for (unsigned i = 0; i < pci_count(); i++) {
            const struct pci_func *p = pci_get(i);
            if (!p || p->vendor == 0xffff || p->class_code != 1 || p->subclass != 1) continue;
            if (!(p->prog_if & (irq == 14 ? 1u : 4u))) return true;
            native = true;
        }
        return !native;
    }
    return false;
}
/* Linux can_request_irq(irq, IRQF_SHARED) for the lines of this kernel: a
 * PCI link may take the IRQ only when no legacy owner claims it
 * exclusively, now (an exclusive registry claim: timer, cascade, the
 * logger's UART) or when its driver starts (pirq_legacy_owned). */
static bool pirq_can_request(unsigned irq)
{
    if (irq >= 16 || !(PIRQ_VALID & (1u << irq)) || pirq_legacy_owned(irq)) return false;
    for (unsigned i = 0; i < registry_count(); i++) {
        const struct resource *r = registry_get(i);
        if (r && r->type == RES_IRQ && r->state != RS_RELEASED && r->start == irq && !r->shareable) return false;
    }
    return true;
}
/* Linux dev->irq: the function's line, or in Safe mode (which assigns
 * nothing) the one a boot with steering would have given it by now. */
static unsigned pirq_line_of(const struct pirq_fn *f) { return f->irq ? f->irq : f->dry; }
static void pirq_level(unsigned pirq, unsigned irq)
{
    if (pirq_router.lvl) pirq_router.lvl(pirq, irq);
    else pirq_elcr_level(irq);
}

/* The firmware's line of another function on the same link, when that
 * line is one the link may take. Linux has no such step: there the first
 * driver to enable its device chooses for the link, and a function whose
 * line differs is left with "IRQ routing conflict". Taking the line the
 * firmware already gave a sibling removes the dependence on order.
 * Only 9, 10 or 11: a sibling's line goes around the penalties, and the
 * sibling may be a display function, whose line Linux never lets program
 * a link ("assigned" excludes PCI_CLASS_DISPLAY_VGA) and which may be
 * stale. A stale line 5 on an AGP card must not take IRQ 5 from an ISA
 * sound card; among 9, 10 and 11 the bitmap choice could have given the
 * same IRQ. */
static unsigned pirq_sibling_line(unsigned index, unsigned pirq, unsigned mask)
{
    for (unsigned j = 0; j < pci_count() && j < PIRQ_FUNCS; j++) {
        const struct pci_func *dev2 = pci_get(j);
        unsigned line = pirq_line_of(&pirq_fn[j]);
        if (j == index || !dev2 || dev2->vendor == 0xffff || !dev2->irq_pin || dev2->irq_pin > 4 || line < 9 ||
            line > 11 || !(mask & (1u << line)) || pirq_compat_ide(dev2) || !pirq_can_request(line)) continue;
        unsigned pin2 = dev2->irq_pin;
        const uint8_t *info2 = pirq_get_info(dev2, &pin2);
        if (info2 && info2[2 + (pin2 - 1) * 3] == pirq) return line;
    }
    return 0;
}

/* pcibios_lookup_irq. */
static int pirq_lookup(unsigned index, bool assign)
{
    const struct pci_func *dev = pci_get(index);
    struct pirq_fn *st = &pirq_fn[index];
    unsigned dpin = dev->irq_pin, irq = 0;
    const struct pirq_fn before = *st;
    st->route = st->irq ? PIRQ_FIRMWARE : PIRQ_NONE;
    st->wanted = 0; st->mismatch = 0;
    if (!dpin || dpin > 4) { st->reason = PIRQ_R_NO_PIN; return 0; }
    if (!pirq_table) { st->reason = PIRQ_R_NO_TABLE; return 0; }
    unsigned pin = dpin;
    const uint8_t *info = pirq_get_info(dev, &pin);
    if (!info) { st->reason = PIRQ_R_NO_ENTRY; return 0; }
    unsigned pirq = info[2 + (pin - 1) * 3], mask = pirq_le16(info + 3 + (pin - 1) * 3);
    st->entry_bus = info[0]; st->entry_dev = info[1] >> 3; st->pin = (uint8_t)pin;
    st->link = (uint8_t)pirq; st->mask = (uint16_t)mask;
    if (!pirq) { st->reason = PIRQ_R_NOT_CONNECTED; return 0; }
    mask &= PIRQ_LINUX_MASK;
    bool ide = pirq_compat_ide(dev), vga = dev->class_code == 3 && dev->subclass == 0;
    /* "Find the best IRQ to assign: use the one reported by the device if
     * possible." */
    unsigned newirq = pirq_line_of(st);
    st->mismatch = newirq && !((1u << newirq) & mask);
    if (!newirq && assign && !ide && !(newirq = pirq_sibling_line(index, pirq, mask)))
        for (unsigned i = 0; i < 16; i++) {
            if (!(mask & (1u << i))) continue;
            if (pirq_penalty[i] < pirq_penalty[newirq] && pirq_can_request(i)) newirq = i;
        }
    bool fixed = (pirq & 0xf0) == 0xf0;
    unsigned route = PIRQ_NONE;
    st->reason = PIRQ_R_NO_IRQ;
    if (fixed) {
        irq = pirq & 0xf;
        route = PIRQ_HARDCODED;
    } else if (pirq_router.get && (irq = (unsigned)pirq_router.get(pirq)) != 0) {
        route = (pirq_set_links[pirq >> 3] & (1u << (pirq & 7))) ? PIRQ_PROGRAMMED : PIRQ_KEPT;
    }
    /* Safe mode writes nothing, so its records are a dry run: the IRQ an
     * earlier function chose for this unrouted link stands in for the
     * router's answer, and the penalties count as on a boot with steering,
     * so that `wanted` is that boot's IRQ for every link. `dry`: the link
     * is not routed and the function's route stays what the firmware left. */
    bool dry = false;
    if (!irq && !fixed && !pirq_steer && pirq_link_irq[pirq]) { irq = pirq_link_irq[pirq]; dry = true; }
    if (irq) {
        /* What the link gives is used only when a PCI link may have that
         * IRQ. Otherwise nothing is touched: no ELCR bit, no line, no
         * holder; the function keeps the line the firmware gave it. */
        if (!(PIRQ_VALID & (1u << irq))) { st->reason = PIRQ_R_RESERVED_IRQ; st->wanted = (uint8_t)irq; return 0; }
        if (!pirq_can_request(irq)) { st->reason = PIRQ_R_LEGACY_OWNER; st->wanted = (uint8_t)irq; return 0; }
        if (!fixed) {
            pirq_link_irq[pirq] = (uint8_t)irq;
            pirq_level(pirq, irq);
        }
    } else if (!fixed && newirq && pirq_router.set && !vga && !ide && pirq_can_request(newirq)) {
        if (!pirq_steer) {
            pirq_link_irq[pirq] = (uint8_t)newirq;
            irq = newirq;
            dry = true;
        } else if (pirq_router.set(pirq, newirq)) {
            pirq_set_links[pirq >> 3] |= (uint8_t)(1u << (pirq & 7));
            pirq_link_irq[pirq] = (uint8_t)newirq;
            pirq_level(pirq, newirq);
            route = PIRQ_PROGRAMMED;
            irq = newirq;
        }
    } else if (!fixed) {
        st->reason = !pirq_router.get && !pirq_router.set ? PIRQ_R_NO_ROUTER : ide ? PIRQ_R_COMPAT_IDE :
                     !newirq ? PIRQ_R_NO_IRQ : vga ? PIRQ_R_VGA :
                     !pirq_can_request(newirq) ? PIRQ_R_LEGACY_OWNER : PIRQ_R_NO_IRQ;
        /* What steering was refused. */
        if (st->reason == PIRQ_R_LEGACY_OWNER) st->wanted = (uint8_t)newirq;
    }
    if (!irq) {
        /* "guessed": one IRQ in the bitmap and no answer from a router.
         * Not for a display function on a link a router can program (round
         * 4, R1): the router has just read the link as unrouted, the VGA
         * rule kept the function from programming it, and a guess would
         * hold an IRQ nothing is routed to and hand it to the link's later
         * functions around the penalties (as N2 closed for the sibling
         * line). Linux guesses there (irq.c:1502-1504); without a router
         * the guess stays. */
        if (!ide && !(vga && pirq_router.set) && newirq && mask == (1u << newirq) && pirq_can_request(newirq)) {
            route = PIRQ_GUESSED;
            irq = newirq;
            dry = !pirq_steer;
        } else {
            /* Nothing for the link from this function. What another
             * function's guess for the link already gave it stays (a link
             * that reads unrouted has an IRQ only by a guess). */
            if (before.route == PIRQ_GUESSED || (!pirq_steer && before.dry)) {
                st->route = before.route; st->reason = before.reason; st->wanted = before.wanted;
            }
            return 0;
        }
    }
    /* "Update IRQ for all devices with the same pirq value"; "We refuse to
     * override the dev->irq information." A function without a line takes
     * the IRQ whichever function's lookup routed the link (Linux sets
     * dev2->irq for all of them), so its route is recorded here too: a
     * display function never programs a link, but it uses the one a later
     * function programmed. */
    for (unsigned j = 0; j < pci_count() && j < PIRQ_FUNCS; j++) {
        const struct pci_func *dev2 = pci_get(j);
        if (!dev2 || dev2->vendor == 0xffff || !dev2->irq_pin || dev2->irq_pin > 4) continue;
        unsigned pin2 = dev2->irq_pin;
        const uint8_t *info2 = pirq_get_info(dev2, &pin2);
        if (!info2 || info2[2 + (pin2 - 1) * 3] != pirq) continue;
        if (pirq_compat_ide(dev2)) {
            if (j == index) { st->wanted = (uint8_t)irq; st->reason = PIRQ_R_COMPAT_IDE; }
            continue;
        }
        if (pirq_line_of(&pirq_fn[j]) && pirq_line_of(&pirq_fn[j]) != irq) {
            if (j != index) continue;
            st->wanted = (uint8_t)irq;
            if (dry) st->reason = PIRQ_R_SAFE_MODE;
            else { st->route = PIRQ_CONFLICT; st->reason = PIRQ_R_OK; }
            continue;
        }
        pirq_penalty[irq]++;
        struct pirq_fn *to = &pirq_fn[j];
        if (!to->irq && !pirq_steer) {
            /* Safe mode: the link's IRQ is recorded, the function is left
             * without a line as the firmware left it. */
            to->dry = to->wanted = (uint8_t)irq;
            to->reason = PIRQ_R_SAFE_MODE;
            continue;
        }
        if (!to->irq || j == index) {
            if (dry) { to->wanted = (uint8_t)irq; to->reason = PIRQ_R_SAFE_MODE; }
            else { to->route = (uint8_t)route; to->wanted = 0; to->reason = PIRQ_R_OK; }
        }
        to->irq = (uint8_t)irq;
    }
    return 1;
}

static const char *pirq_route_name(unsigned route)
{
    switch (route) {
    case PIRQ_FIRMWARE: return "firmware";
    case PIRQ_KEPT: return "kept";
    case PIRQ_PROGRAMMED: return "programmed";
    case PIRQ_HARDCODED: return "hardcoded";
    case PIRQ_GUESSED: return "guessed";
    case PIRQ_CONFLICT: return "conflict";
    default: return "none";
    }
}
static const char *pirq_reason_name(unsigned reason)
{
    switch (reason) {
    case PIRQ_R_OK: return "ok";
    case PIRQ_R_NO_PIN: return "no_pin";
    case PIRQ_R_NO_TABLE: return "no_table";
    case PIRQ_R_NO_ENTRY: return "no_entry";
    case PIRQ_R_NOT_CONNECTED: return "not_connected";
    case PIRQ_R_NO_ROUTER: return "no_router";
    case PIRQ_R_VGA: return "vga_not_assigned";
    case PIRQ_R_SAFE_MODE: return "safe_mode";
    case PIRQ_R_RESERVED_IRQ: return "reserved_irq";
    case PIRQ_R_LEGACY_OWNER: return "legacy_owner";
    case PIRQ_R_COMPAT_IDE: return "compat_ide";
    default: return "no_irq";
    }
}
static const char *pirq_claim_name(int claim)
{
    return claim > 0 ? "held" : !claim ? "none" : claim == -1 ? "exclusive_owner" : "refused";
}
/* The registry's holder of a steered line (Windows 98 "IRQ Holder for PCI
 * Steering": the IRQ is in PCI mode and unavailable to ISA devices). A
 * shareable claim: PCI drivers add theirs beside it; an exclusive ISA
 * claim of the line is refused. That is why the holder never takes an IRQ
 * an exclusive legacy owner claims later (pirq_can_request): the holder
 * would be there first. 1: held; -1: a legacy owner's IRQ (no claim, no
 * conflict record); -2: the registry refused. */
static int pirq_hold(unsigned irq)
{
    if (irq >= 16 || !(PIRQ_VALID & (1u << irq))) return 0;
    if (pirq_held & (1u << irq)) return 1;
    if (!pirq_can_request(irq)) return -1;
    if (registry_claim(RES_IRQ, irq, irq + 1, PIRQ_OWNER, true) < 0) return -2;
    pirq_held |= (uint16_t)(1u << irq);
    return 1;
}
static unsigned pirq_elcr(void) { return inb(0x4d0) | (unsigned)inb(0x4d1) << 8; }

/* The ISA users known when steering runs. Linux's ISA PnP, PnP BIOS and
 * ACPI resource code report theirs (pirq_penalize_isa_irq) before any PCI
 * IRQ is assigned; here steering runs before those scans (ISA PnP
 * isolation and the ACPI _CRS inventory start with the drivers), so the
 * only ones known are the legacy COM ports of the BIOS data area (40:00h),
 * with the IRQs com.c com_bda_discover gives them. They are legacy owners
 * (pirq_legacy_owned). The BDA's LPT ports carry no IRQ in lpt.c. */
static void pirq_legacy_ports(void)
{
    uint16_t bases[4];
    memcpy(bases, P2V(0x400), sizeof(bases));
    pirq_legacy_isa = 0;
    for (unsigned i = 0; i < 4; i++) {
        unsigned irq = bases[i] == 0x3f8 || bases[i] == 0x3e8 ? 4 : bases[i] == 0x2f8 || bases[i] == 0x2e8 ? 3 : 0;
        if (irq) pirq_legacy_isa |= (uint16_t)(1u << irq);
    }
}

void pci_irq_init(void)
{
    /* Linux pirq_penalty, with IRQ 5 in the class Linux's other allocator
     * gives it (drivers/acpi/pci_link.c acpi_isa_irq_penalty:
     * PIRQ_PENALTY_ISA_TYPICAL for 3, 4, 5, 6, 7: "IRQ5 sometimes
     * SoundBlaster"): 9, 10 and 11 are tried first, and a PCI function the
     * firmware put on 5 clears the penalty as it does for 3, 4, 6, 7. */
    static const unsigned penalty[16] = {
        1000000, 1000000, 1000000, 1000, 1000, 1000, 1000, 1000, 0, 0, 0, 0, 1000, 100000, 100000, 100000
    };
    memcpy(pirq_penalty, penalty, sizeof(pirq_penalty));
    memset(pirq_fn, 0, sizeof(pirq_fn));
    memset(pirq_set_links, 0, sizeof(pirq_set_links));
    memset(pirq_link_irq, 0, sizeof(pirq_link_irq));
    pirq_legacy_ports();
    pirq_level_done = 0; pirq_held = 0; pirq_writes = 0;
    pirq_router = (struct pirq_router){ .kind = PIRQ_K_NONE };
    pirq_router_dev = NULL;
    pirq_steer = !(g_boot.flags & CBI_F_SAFE_MODE);
    unsigned count = pci_count() < PIRQ_FUNCS ? pci_count() : PIRQ_FUNCS;
    unsigned elcr_before = pirq_elcr();

    pirq_find_table();
    if (pirq_table) {
        pirq_find_router();
        unsigned exclusive = pirq_le16(pirq_table + 10);
        /* The table's PCI-exclusive list is the firmware's statement of
         * the IRQs without an ISA user. IRQ 5's typical-ISA penalty, which
         * irq.c's own table does not have, yields to it; the penalties
         * Linux itself keeps for a listed IRQ (3, 4, 6, 7, 12) stay. */
        if (exclusive & (1u << 5)) pirq_penalty[5] = 0;
        /* pcibios_irq_init: an IRQ outside the list may have an ISA user. */
        if (exclusive)
            for (unsigned i = 0; i < 16; i++)
                if (!(exclusive & (1u << i))) pirq_penalty[i] += 100;
        klog("[pirq] table=%s addr=%05x version=%04x bytes=%u entries=%u exclusive=%04x compatible=%04x:%04x "
             "router_at=%02x:%02x.%u miniport=%08x",
             pirq_table_irt ? "$IRT" : "$PIR", pirq_table_phys, pirq_le16(pirq_table + 4), pirq_le16(pirq_table + 6),
             pirq_entries, exclusive, pirq_le16(pirq_table + 12), pirq_le16(pirq_table + 14), pirq_table[8],
             pirq_table[9] >> 3, pirq_table[9] & 7,
             pirq_table[16] | (uint32_t)pirq_table[17] << 8 | (uint32_t)pirq_table[18] << 16 |
             (uint32_t)pirq_table[19] << 24);
        /* The router found, or (router=none) the place the table names. */
        klog("[pirq] router=%s at=%02x:%02x.%u id=%04x:%04x steering=%s elcr=%04x legacy_isa=%04x",
             pirq_kind_name[pirq_router.kind], pirq_router_dev ? pirq_router_dev->bus : pirq_table[8],
             pirq_router_dev ? pirq_router_dev->dev : pirq_table[9] >> 3,
             pirq_router_dev ? pirq_router_dev->fn : pirq_table[9] & 7, pirq_router_dev ? pirq_router_dev->vendor : 0,
             pirq_router_dev ? pirq_router_dev->device : 0, pirq_steer ? "on" : "safe_mode", elcr_before,
             pirq_legacy_isa);
        for (unsigned i = 0; i < pirq_entries && i < PIRQ_ENTRY_RECORDS; i++) {
            const uint8_t *e = pirq_table + PIRQ_HEADER + i * PIRQ_SLOT;
            klog("[pirq] entry=%u dev=%02x:%02x.%u slot=%u a=%02x/%04x b=%02x/%04x c=%02x/%04x d=%02x/%04x", i, e[0],
                 e[1] >> 3, e[1] & 7, e[14], e[2], pirq_le16(e + 3), e[5], pirq_le16(e + 6), e[8], pirq_le16(e + 9),
                 e[11], pirq_le16(e + 12));
        }
        if (pirq_entries > PIRQ_ENTRY_RECORDS)
            klog("[pirq] entries_omitted=%u", pirq_entries - PIRQ_ENTRY_RECORDS);
    } else {
        klog("[pirq] table=%s steering=%s elcr=%04x legacy_isa=%04x", "none", pirq_steer ? "on" : "safe_mode",
             elcr_before, pirq_legacy_isa);
    }

    /* pcibios_fixup_irqs: "If the BIOS has set an out of range IRQ number,
     * just ignore it"; "If the IRQ is already assigned to a PCI device,
     * ignore its ISA use penalty". */
    for (unsigned i = 0; i < count; i++) {
        const struct pci_func *p = pci_get(i);
        if (!p || p->vendor == 0xffff) continue;
        pirq_fn[i].firmware_line = p->irq_line;
        unsigned irq = p->irq_pin && p->irq_line < 16 ? p->irq_line : 0;
        pirq_fn[i].irq = (uint8_t)irq;
        if (pirq_penalty[irq] >= 100 && pirq_penalty[irq] < 100000) pirq_penalty[irq] = 0;
        pirq_penalty[irq]++;
    }
    /* For the records: what the firmware left in the router for each
     * function's link, read before anything is written. */
    for (unsigned i = 0; pirq_table && pirq_router.get && i < count; i++) {
        const struct pci_func *p = pci_get(i);
        if (!p || p->vendor == 0xffff || !p->irq_pin || p->irq_pin > 4) continue;
        unsigned pin = p->irq_pin;
        const uint8_t *info = pirq_get_info(p, &pin);
        unsigned link = info ? info[2 + (pin - 1) * 3] : 0;
        if (link && (link & 0xf0) != 0xf0) pirq_fn[i].readback = (uint8_t)pirq_router.get(link);
    }
    /* "Still no IRQ? Try to lookup one..." (no assignment yet). */
    for (unsigned i = 0; i < count; i++) {
        const struct pci_func *p = pci_get(i);
        if (p && p->vendor != 0xffff && p->irq_pin && !pirq_fn[i].irq && !pirq_fn[i].dry) (void)pirq_lookup(i, false);
    }
    /* pirq_enable_irq for every function, at boot (a CiukiOS choice: Linux
     * in PIC mode does it at pci_enable_device). All the lookups come
     * before any function's line is written: a link may be programmed by a
     * function later in the inventory than one that shares it. */
    for (unsigned i = 0; i < count; i++) {
        const struct pci_func *p = pci_get(i);
        if (p && p->vendor != 0xffff && p->irq_pin) (void)pirq_lookup(i, true);
    }
    unsigned kept = 0, programmed = 0, other = 0, none = 0;
    for (unsigned i = 0; i < count; i++) {
        const struct pci_func *p = pci_get(i);
        if (!p || p->vendor == 0xffff || !p->irq_pin) continue;
        struct pirq_fn *st = &pirq_fn[i];
        unsigned irq = st->irq;
        if (irq && !(PIRQ_VALID & (1u << irq))) irq = 0;
        int claim = 0;
        bool steered = st->route == PIRQ_KEPT || st->route == PIRQ_PROGRAMMED || st->route == PIRQ_HARDCODED ||
                       st->route == PIRQ_GUESSED;
        if (pirq_steer && irq && irq != p->irq_line) {
            /* The inventory and the Interrupt Line register take the
             * routed IRQ. A VIA south bridge routes its internal devices
             * by this register (Linux quirk_via_vlink). Never in Safe
             * mode, and never for a compatibility-mode IDE function or an
             * IRQ of a legacy owner: pirq_lookup gives those no IRQ. */
            pirq_cfg8_write(p->bus, pirq_devfn(p), 0x3c, (uint8_t)irq);
            (void)registry_pci_set_irq_line(p->bus, p->dev, p->fn, (uint8_t)irq);
        }
        if (pirq_steer && irq && steered) claim = pirq_hold(irq);
        if (st->route == PIRQ_KEPT) kept++;
        else if (st->route == PIRQ_PROGRAMMED) programmed++;
        else if (st->route == PIRQ_NONE) none++;
        else other++;
        klog("[pirq] fn=%02x:%02x.%u id=%04x:%04x class=%02x%02x pin=%c entry=%02x:%02x/%c link=%02x mask=%04x "
             "firmware_line=%u readback=%u route=%s irq=%u wanted=%u reason=%s mask_mismatch=%u claim=%s",
             p->bus, p->dev, p->fn, p->vendor, p->device, p->class_code, p->subclass, 'A' + (p->irq_pin - 1) % 4,
             st->entry_bus, st->entry_dev, st->pin ? 'A' + st->pin - 1 : '-', st->link, st->mask, st->firmware_line,
             st->readback, pirq_route_name(st->route), irq, st->wanted, pirq_reason_name(st->reason), st->mismatch,
             pirq_claim_name(claim));
    }
    klog("[pirq] done kept=%u programmed=%u other=%u unrouted=%u writes=%u held=%04x elcr=%04x->%04x", kept, programmed,
         other, none, pirq_writes, pirq_held, elcr_before, pirq_elcr());
}

/* After a firmware suspend (ACPI S3/S4BIOS, APM): the firmware's resume
 * code programs the router with its own values, so a link this boot
 * programmed reads "not routed" again while the functions' lines and the
 * drivers still use its IRQ. Linux re-routes when a driver re-enables its
 * device (pci_enable_device -> pcibios_enable_device -> pcibios_enable_irq
 * -> pcibios_lookup_irq(dev, 1): the link reads 0, "assigned" with
 * dev->irq) and restores the ELCR it saved (arch/x86/kernel/i8259.c
 * i8259A_resume, restore_ELCR). Here: every link found routed or
 * programmed at boot that reads unrouted gets its IRQ back, and the IRQs
 * steering made level are level again. A link the firmware routed
 * elsewhere is left and counted (Linux "IRQ routing conflict").
 * The Interrupt Line register of every present function is written back
 * where it differs from the inventory: a VIA south bridge routes its
 * internal devices by it (quirk_via_vlink, an enable fixup, so Linux runs
 * it again on resume), and Linux restores it with the header on every
 * resume (pci_restore_state -> pci_restore_config_space, dword 15 of all
 * three header types). arch/sleep.c restores the header after ACPI S3;
 * nothing does on the APM path. A compatibility-mode IDE function's
 * register is never written.
 * Called with the devices still quiesced, before they resume. */
void pci_irq_resume(void)
{
    if (!pirq_steer || !pirq_table) return;
    unsigned links = 0, reapplied = 0, mismatch = 0, refused = 0, lines = 0, writes = pirq_writes;
    unsigned elcr_before = pirq_elcr();
    uint32_t f = irq_save();
    uint32_t selector = inl(0xcf8);
    irq_restore(f);
    for (unsigned link = 1; pirq_router.get && pirq_router.set && link < 0xf0; link++) {
        unsigned irq = pirq_link_irq[link];
        if (!irq) continue;
        links++;
        unsigned now = (unsigned)pirq_router.get(link);
        if (now && now != irq) { mismatch++; continue; }
        if (!pirq_can_request(irq)) { refused++; continue; }
        if (!now) {
            if (!pirq_router.set(link, irq)) { refused++; continue; }
            reapplied++;
        }
        /* The ELCR bit, and a router's own sensitivity register (FinALi):
         * each written only where the firmware changed it. */
        if (pirq_router.lvl) pirq_router.lvl(link, irq);
        pirq_elcr_set(irq);
    }
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (!p || p->vendor == 0xffff || !p->irq_pin || p->irq_pin > 4 || p->irq_line >= 16 ||
            !(PIRQ_VALID & (1u << p->irq_line)) || pirq_compat_ide(p)) continue;
        unsigned devfn = pirq_devfn(p);
        /* A function that is not there now (undocked, a card without
         * power) reads FFFFh. */
        if ((pirq_cfg32(p->bus, devfn, 0) & 0xffff) != p->vendor) continue;
        if (pirq_cfg8(p->bus, devfn, 0x3c) == p->irq_line) continue;
        pirq_cfg8_write(p->bus, devfn, 0x3c, p->irq_line);
        lines++;
    }
    f = irq_save();
    outl(0xcf8, selector);
    irq_restore(f);
    klog("[pirq] resume links=%u reapplied=%u mismatch=%u refused=%u lines=%u writes=%u elcr=%04x->%04x", links,
         reapplied, mismatch, refused, lines, pirq_writes - writes, elcr_before, pirq_elcr());
}

/* fx-ndis round 17: the PCI-to-CardBus bridge whose CardBus bus (config
 * 19h, Linux pci_regs.h PCI_CB_CARD_BUS) is p's bus, or NULL. */
static const struct pci_func *cardbus_bridge(const struct pci_func *p)
{
    if (!p->bus) return NULL;
    for (unsigned j = 0; j < pci_count(); j++) {
        const struct pci_func *b = pci_get(j);
        if (!b || (b->header_type & 0x7f) != 2 || b->class_code != 6 || b->subclass != 7) continue;
        if (((pirq_cfg32(b->bus, pirq_devfn(b), 0x18) >> 8) & 255) == p->bus) return b;
    }
    return NULL;
}
/* fx-pirq (directive item 3, driver rule 1): the function has a usable
 * INTx line. No route oracle: the line pci_irq_init left in the inventory
 * (the firmware's, or the one it routed) is used as Linux uses dev->irq,
 * and a driver whose own functional test sees no interrupt falls back by
 * itself. What remains is what makes a line unusable at all: no pin, a
 * line the 8259 pair cannot give a PCI link (PIIX4 4.1.10), a line of an
 * exclusive legacy owner (pirq_legacy_owned), INTx disabled
 * in the command register. */
bool pci_irq_routed(const struct pci_func *p)
{
    if (!p || !p->irq_pin || p->irq_pin > 4 || p->irq_line >= 16 ||
        !(PIRQ_VALID & (1u << p->irq_line)) || (p->command & 0x400)) return false;
    /* A line of a legacy owner (pirq_legacy_owned) is not a PCI line here:
     * its owner's exclusive claim refuses the driver's shared one, and the
     * answer must not depend on which of the two starts first. */
    if (pirq_legacy_owned(p->irq_line)) return false;
    /* A CardBus function interrupts through its bridge (the card's CINT#):
     * its line is the bridge's. */
    const struct pci_func *bridge = cardbus_bridge(p);
    if (bridge) return bridge != p && bridge->irq_line == p->irq_line && pci_irq_routed(bridge);
    return true;
}
/* fx-vmpolish: the router itself confirms the function's line. The same
 * table entry, bridge swizzle and router handler as pirq_lookup, read live,
 * so a route the firmware or steering changed afterwards is not confirmed.
 * True for what the boot record calls route=kept, programmed or hardcoded
 * with irq == the function's line; never for a guess, for a line only the
 * firmware names (no table, no entry, no known router) or for a conflict. */
bool pci_irq_confirmed(const struct pci_func *p)
{
    if (!pirq_table || !pci_irq_routed(p)) return false;
    unsigned pin = p->irq_pin;
    const uint8_t *info = pirq_get_info(p, &pin);
    unsigned link = info ? info[2 + (pin - 1) * 3] : 0;
    if (!link) return false;
    if ((link & 0xf0) == 0xf0) return (link & 0xf) == p->irq_line;
    return pirq_router.get && (unsigned)pirq_router.get(link) == p->irq_line;
}
