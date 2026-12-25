// SPDX-License-Identifier: GPL-2.0-or-later
/*
 *    ata_piix.c - Intel PATA/SATA controllers
 *
 *    Maintained by:  Tejun Heo <tj@kernel.org>
 *    		    Please ALWAYS copy linux-ide@vger.kernel.org
 *		    on emails.
 *
 *	Copyright 2003-2005 Red Hat Inc
 *	Copyright 2003-2005 Jeff Garzik
 *
 *	Copyright header from piix.c:
 *
 *  Copyright (C) 1998-1999 Andrzej Krzysztofowicz, Author and Maintainer
 *  Copyright (C) 1998-2000 Andre Hedrick <andre@linux-ide.org>
 *  Copyright (C) 2003 Red Hat Inc
 *
 *  libata documentation is available via 'make {ps|pdf}docs',
 *  as Documentation/driver-api/libata.rst
 *
 *  Hardware documentation available at http://developer.intel.com/
 *
 * Documentation
 *	Publicly available from Intel web site. Errata documentation
 * is also publicly available. As an aide to anyone hacking on this
 * driver the list of errata that are relevant is below, going back to
 * PIIX4. Older device documentation is now a bit tricky to find.
 *
 * The chipsets all follow very much the same design. The original Triton
 * series chipsets do _not_ support independent device timings, but this
 * is fixed in Triton II. With the odd mobile exception the chips then
 * change little except in gaining more modes until SATA arrives. This
 * driver supports only the chips with independent timing (that is those
 * with SITRE and the 0x44 timing register). See pata_oldpiix and pata_mpiix
 * for the early chip drivers.
 *
 * Errata of note:
 *
 * Unfixable
 *	PIIX4    errata #9	- Only on ultra obscure hw
 *	ICH3	 errata #13     - Not observed to affect real hw
 *				  by Intel
 *
 * Things we must deal with
 *	PIIX4	errata #10	- BM IDE hang with non UDMA
 *				  (must stop/start dma to recover)
 *	440MX   errata #15	- As PIIX4 errata #10
 *	PIIX4	errata #15	- Must not read control registers
 * 				  during a PIO transfer
 *	440MX   errata #13	- As PIIX4 errata #15
 *	ICH2	errata #21	- DMA mode 0 doesn't work right
 *	ICH0/1  errata #55	- As ICH2 errata #21
 *	ICH2	spec c #9	- Extra operations needed to handle
 *				  drive hotswap [NOT YET SUPPORTED]
 *	ICH2    spec c #20	- IDE PRD must not cross a 64K boundary
 *				  and must be dword aligned
 *	ICH2    spec c #24	- UDMA mode 4,5 t85/86 should be 6ns not 3.3
 *	ICH7	errata #16	- MWDMA1 timings are incorrect
 *
 * Should have been BIOS fixed:
 *	450NX:	errata #19	- DMA hangs on old 450NX
 *	450NX:  errata #20	- DMA hangs on old 450NX
 *	450NX:  errata #25	- Corruption with DMA on old 450NX
 *	ICH3    errata #15      - IDE deadlock under high load
 *				  (BIOS must set dev 31 fn 0 bit 23)
 *	ICH3	errata #18	- Don't use native mode
 */
/* Ciuki adaptation of Linux v6.12 drivers/ata/ata_piix.c:
 * piix_set_timings/piix_set_piomode and do_pata_set_dmamode (UDMA and,
 * since fx-piixmwdma, MWDMA), piix_port_info[] masks, piix_check_450nx_errata.
 * Original notice in docs/licenses/ata-chipset-NOTICES.txt.
 */
#include <ciuki/ata_chipset.h>
void ata_piix_detect(struct ata_chipset *s)
{
    s->family = ATA_CHIP_PIIX;
    unsigned id = s->pci->device;
    /* piix_pci_tbl/piix_port_info: every PATA entry has an MWDMA mask,
     * ATA_MWDMA12_ONLY (ICH2 erratum 21, ICH0/1 erratum 55: MWDMA0), or
     * ATA_MWDMA2_ONLY for ich_pata_100_nomwdma1 (ICH7 erratum 16: MWDMA1).
     * piix_pata_mwdma (PIIX3) has no udma_mask: maximum stays -1. */
    uint8_t mwdma = 0x06;
    switch (id) {
    case 0x7010: break;
    case 0x7111: case 0x7199: case 0x7601: case 0x84ca: s->maximum = 2; break;
    case 0x2421: s->maximum = 2; s->layout = 1; break;
    case 0x2411: s->maximum = 4; s->layout = 1; break;
    case 0x27df: case 0x269e: s->maximum = 5; s->layout = 1; mwdma = 0x04; break;
    case 0x244a: case 0x244b: case 0x248a: case 0x248b: case 0x24c1:
    case 0x24ca: case 0x24cb: case 0x24db: case 0x245b: case 0x25a2:
    case 0x266f: case 0x2850:
        s->maximum = 5; s->layout = 1; break;
    default: return;
    }
    /* piix_init_one: the 450NX errata clear mwdma_mask and udma_mask of
     * both ports, PIIX3 included. */
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (p->vendor != 0x8086 || p->device != 0x84cb) continue;
        unsigned cfg = s->ops->read(s->ctx, p, 0x41) | (unsigned)s->ops->read(s->ctx, p, 0x42) << 8;
        if (!p->revision || (p->revision < 5 && (cfg & 0x4000))) {
            s->maximum = -1; s->reason = "intel_450nx_erratum"; return;
        }
    }
    if (!(ata_chip_read(s, 0x41 + s->channel * 2, 1) & 0x80)) {
        s->maximum = -1; s->reason = "channel_disabled"; return;
    }
    s->cable80 = s->layout && (ata_chip_read(s, 0x54, 1) & (0x30u << (2 * s->channel)));
    s->mwdma_mask = mwdma;
    s->reason = "ready";
}
/* IDENTIFY cycle times (ns), libata-pata-timings.c ata_timing[] for PIO0-4.
 * PIIX's ISP/RTC pairs give exactly the PIO2-4 cycles at the 33 MHz PCI
 * clock (Intel 290550-001 2.3.10 IDETIM: ISP 5/4/3/2, RTC 4/3/2/1 clocks:
 * 8, 6 and 4 clocks); PIO0/1 run on the compatible timing (TIME clear). */
static const unsigned piix_pio_cycle[] = {600, 383, 240, 180, 120};
/* ata_id_xfermask's PIO mode and ata_timing_compute's cycle (word 67 up to
 * PIO2, word 68 above). Unlike its computed timings PIIX has discrete
 * ISP/RTC encodings, so lower the mode until its cycle is at least the
 * reported minimum. */
static unsigned piix_pio_mode(const uint8_t id[512])
{
    unsigned valid = id[106] | (unsigned)id[107] << 8;
    unsigned mode = valid & 2 ? (id[128] & 2 ? 4 : id[128] & 1 ? 3 : 2) : id[103];
    if (mode > 4) mode = 0;
    if (valid & 2) while (mode) {
        unsigned word = mode > 2 ? 68 : 67;
        unsigned ns = id[word * 2] | (unsigned)id[word * 2 + 1] << 8;
        if (!ns || ns == 0xffff || ns <= piix_pio_cycle[mode]) break;
        mode--;
    }
    return mode;
}
/* Linux v6.12 piix_set_timings(ap, adev, pio): pio selects the ISP/RTC
 * pair, device_pio is adev->pio_mode. TIME when pio >= 2; IE when
 * ata_pio_need_iordy (PIO3 and up, or IDENTIFY word 49 bit 11); PPE for
 * ATA disks only; DTE when "the drive MWDMA is faster than it can do PIO"
 * (adev->pio_mode < pio: IDETIM DTE, the fast bank for DMA only, PIO in
 * compatible timing). SITRE always; UDMACTL cleared when the port has UDMA
 * (ap->udma_mask), "it will be turned back on if UDMA is selected". */
static bool piix_set_timings(struct ata_chipset *s, unsigned u, unsigned pio, unsigned device_pio,
                             const uint8_t id[512], struct ata_timing_plan *p)
{
    static const uint8_t timing[][2] = {{0,0},{0,0},{1,0},{2,1},{2,3}};
    unsigned cap = id[98] | (unsigned)id[99] << 8;
    unsigned control = (pio >= 2 ? 1u : 0) | (device_pio > 2 || (cap & 0x800) ? 2u : 0) |
                       (!(id[1] & 0x80) ? 4u : 0) | (device_pio < pio ? 8u : 0);
    unsigned port = 0x40 + 2 * s->channel;
    if (!ata_plan_add(p, port, u ? 0xf0 : 0x0f, control << (4 * u)) ||
        !ata_plan_add(p, port + 1, u ? 0x40 : 0x73,
                      0x40 | (u ? 0 : (timing[pio][0] << 4) | timing[pio][1]))) return false;
    if (u && !ata_plan_add(p, 0x44, 0x0fu << (4 * s->channel),
                           ((timing[pio][0] << 2) | timing[pio][1]) << (4 * s->channel))) return false;
    return s->maximum < 0 || ata_plan_add(p, 0x48, 1u << (2 * s->channel + u), 0);
}
int ata_piix_pio_plan(struct ata_chipset *s, unsigned u, const uint8_t id[512], struct ata_timing_plan *p)
{
    if (!s || !s->pci || s->family != ATA_CHIP_PIIX || u > 1 || !id || !p ||
        (s->maximum < 0 && (s->pci->device != 0x7010 ||
         !(ata_chip_read(s, 0x41 + 2 * s->channel, 1) & 0x80)))) return -1;
    unsigned mode = piix_pio_mode(id);
    return piix_set_timings(s, u, mode, mode, id, p) ? (int)mode : -1;
}
/* do_pata_set_dmamode, MWDMA branch: "MWDMA is driven by the PIO timings",
 * needed_pio[] = { XFER_PIO_0, XFER_PIO_3, XFER_PIO_4 }. */
static const uint8_t piix_mwdma_pio[3] = {0, 3, 4};
/* libata ata_dev_xfermask: the port's mwdma_mask and the drive's
 * (ata_id_xfermask: IDENTIFY word 63 bits 2:0); ata_xfer_mask2mode takes
 * the highest. ata_timing_compute (Linux v6.12 libata-pata-timings.c)
 * lengthens an MWDMA0-2 cycle to word 65, the drive's minimum, when word 53
 * bit 1 validates words 64-70; it does not read word 66 (the recommended
 * cycle). Linux's ata_piix does not call it: it programs needed_pio[] for
 * the highest mode whatever word 65 says. PIIX cannot lengthen a cycle, so
 * CiukiOS keeps the rule piix_pio_mode applies to words 67/68: a mode is
 * lowered, within the allowed modes, while the cycle of the PIO timing
 * programmed for it (needed_pio: 600/180/120 ns) is shorter than word 65. */
int ata_piix_mwdma_mode(const struct ata_chipset *s, const uint8_t id[512])
{
    if (!s || s->family != ATA_CHIP_PIIX || !id) return -1;
    unsigned mask = id[126] & 7u & s->mwdma_mask;
    unsigned valid = id[106] | (unsigned)id[107] << 8;
    unsigned ns = id[130] | (unsigned)id[131] << 8;
    for (int mode = 2; mode >= 0; mode--) {
        if (!(mask & (1u << mode))) continue;
        if ((valid & 2) && ns && ns != 0xffff && ns > piix_pio_cycle[piix_mwdma_pio[mode]]) continue;
        return mode;
    }
    return -1;
}
/* libata-core.c ata_do_set_mode: step 2 ->set_piomode (piix_set_piomode),
 * step 3 ->set_dmamode (do_pata_set_dmamode: piix_set_timings with
 * needed_pio[mwdma] and adev->pio_mode). The same PIIX/ICH bus master
 * then moves the data (SFF-8038i, as for UDMA). */
int ata_piix_mwdma_plan(struct ata_chipset *s, unsigned u, const uint8_t id[512], struct ata_timing_plan *p)
{
    int mode = ata_piix_mwdma_mode(s, id);
    if (mode < 0 || !p) return -1;
    int pio = ata_piix_pio_plan(s, u, id, p);
    if (pio < 0 || !piix_set_timings(s, u, piix_mwdma_pio[mode], (unsigned)pio, id, p)) return -1;
    p->mwdma = true;
    return mode;
}
bool ata_piix_plan(struct ata_chipset *s, unsigned u, unsigned m, struct ata_timing_plan *p)
{
    unsigned dn = s->channel * 2 + u, shift = (dn & 1) * 4;
    unsigned speed = m == 0 ? 0 : (m & 1) ? 1 : 2;
    /* Linux v6.12 do_pata_set_dmamode: PIO setup already cleared UDMACTL;
     * write UDMATIM, ICH clock selection, then enable this device's UDMA. */
    if (!ata_plan_add(p, 0x4a + dn / 2, 3u << shift, speed << shift)) return false;
    if (s->layout) {
        if (!ata_plan_add(p, 0x54, 1u << dn, m > 2 && m != 5 ? 1u << dn : 0) ||
            !ata_plan_add(p, 0x55, 0x10u << dn, m == 5 ? 0x10u << dn : 0)) return false;
    }
    return ata_plan_add(p, 0x48, 1u << dn, 1u << dn);
}
