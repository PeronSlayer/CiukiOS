// SPDX-License-Identifier: GPL-2.0-only
/*
 * pata_amd.c 	- AMD PATA for new ATA layer
 *			  (C) 2005-2006 Red Hat Inc
 *
 *  Based on pata-sil680. Errata information is taken from data sheets
 *  and the amd74xx.c driver by Vojtech Pavlik. Nvidia SATA devices are
 *  claimed by sata-nv.c.
 *
 *  TODO:
 *	Variable system clock when/if it makes sense
 *	Power management on ports
 *
 *
 *  Documentation publicly available.
 */
/* Ciuki adaptation of Linux v6.12 drivers/ata/pata_amd.c: NVIDIA admission.
 * Original notice in docs/licenses/ata-chipset-NOTICES.txt.
 */
#include <ciuki/ata_chipset.h>
void ata_nv_detect(struct ata_chipset *s)
{
    s->maximum = -1;
    s->cable80 = false;
    if (!s->pci || s->pci->vendor != 0x10de || s->channel >= 2 ||
        s->pci->class_code != 1 || s->pci->subclass != 1 ||
        (s->pci->header_type & 0x7f) || !(s->pci->command & 1)) return;
    s->family = ATA_CHIP_NV;
    switch (s->pci->device) {
    case 0x01bc: s->maximum = 5; break;
    case 0x0065: case 0x0085: case 0x00d5: case 0x00e5: case 0x0053: case 0x0035:
        s->maximum = 6; break;
    default: return;
    }
    s->layout = s->maximum == 5 ? 3 : 4;
    if (!(ata_chip_read(s, 0x50, 1) & (2u >> s->channel))) {
        s->maximum = -1; s->reason = "channel_disabled"; return;
    }
    for (unsigned u = 0; u < 2; u++) {
        s->saved_udma[u] = (uint8_t)ata_chip_read(s, 0x63 - 2 * s->channel - u, 1);
        /* Diagnostic only; admission uses each drive's BIOS byte. */
        if ((s->saved_udma[u] & 0xc0) == 0xc0 && (s->saved_udma[u] & 7) >= 4) s->cable80 = true;
    }
    s->reason = "ready";
}
