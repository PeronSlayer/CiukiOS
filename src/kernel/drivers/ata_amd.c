// SPDX-License-Identifier: GPL-2.0-only
/* AMD/NVIDIA timing_setup port from Linux v6.12 pata_amd.c
 * (C) 2005-2006 Red Hat Inc; Alan Cox. Timing helper adapted from
 * libata-pata-timings.c, Copyright 2003-2004 Red Hat, Inc. / Jeff Garzik,
 * originally Vojtech Pavlik. Exact donors and changes:
 * third_party/linux-pata-amd/{UPSTREAM.json,PATCHES.md}.
 */
#include <ciuki/ata_chipset.h>

void ata_amd_detect(struct ata_chipset *s)
{
    const struct pci_func *p = s->pci;
    s->maximum = -1;
    s->cable80 = false;
    if (!p || p->vendor != 0x1022 || s->channel >= 2 || p->class_code != 1 ||
        p->subclass != 1 || (p->header_type & 0x7f) || !(p->command & 1)) return;
    s->family = ATA_CHIP_AMD;
    switch (p->device) {
    case 0x7401: s->maximum = 2; s->layout = 1; break;
    case 0x7409: s->maximum = 4; s->layout = 2; break;
    case 0x7411: case 0x7441: s->maximum = 5; s->layout = 3; break;
    case 0x7469:
        s->maximum = p->sub_vendor == 0x1022 && p->sub_device == 0x36c0 ? 5 : 6;
        s->layout = 4; break;
    default: return;
    }
    /* No separate bridge lookup in upstream amd_init_one. All these IDE
     * functions identify the timing layout directly. SWDMA is never used. */
    if (!(ata_chip_read(s, 0x40, 1) & (2u >> s->channel))) {
        s->maximum = -1; s->reason = "channel_disabled"; return;
    }
    s->cable80 = s->layout == 2 || s->layout == 3 ||
        (s->layout == 4 && (ata_chip_read(s, 0x42, 1) & (3u << (2 * s->channel))));
    s->reason = "ready";
}

static unsigned amd_max(unsigned a, unsigned b) { return a > b ? a : b; }
static unsigned amd_clamp(unsigned v, unsigned low, unsigned high)
{ return v < low ? low : v > high ? high : v; }
static unsigned amd_ticks(unsigned ns, unsigned period)
{ return (ns * 1000 + period - 1) / period; }
static void amd_merge(struct ata_amd_timing *a, const struct ata_amd_timing *b)
{
    a->setup = amd_max(a->setup, b->setup);
    a->act8b = amd_max(a->act8b, b->act8b);
    a->rec8b = amd_max(a->rec8b, b->rec8b);
    a->cyc8b = amd_max(a->cyc8b, b->cyc8b);
    a->active = amd_max(a->active, b->active);
    a->recover = amd_max(a->recover, b->recover);
    a->cycle = amd_max(a->cycle, b->cycle);
    a->udma = amd_max(a->udma, b->udma);
}
bool ata_amd_timing(unsigned speed, unsigned pio, const uint8_t id[512],
                    unsigned clock, struct ata_amd_timing *t)
{
    static const struct ata_amd_timing pt[] = {
        {70,290,240,600,165,150,600,0}, {50,290,93,383,125,100,383,0},
        {30,290,40,330,100,90,240,0}, {30,80,70,180,80,70,180,0},
        {25,70,25,120,70,25,120,0}
    };
    static const struct ata_amd_timing mt[] = {
        {60,0,0,0,215,215,480,0}, {45,0,0,0,80,50,150,0}, {25,0,0,0,70,25,120,0}
    };
    static const unsigned ut[] = {120,80,60,45,30,20,15};
    if (!id || !t || pio > 4 || clock < 1 || clock > 4) return false;
    bool ispio = speed >= ATA_AMD_PIO0 && speed <= ATA_AMD_PIO0 + 4;
    bool ismwdma = speed >= ATA_AMD_MWDMA0 && speed <= ATA_AMD_MWDMA0 + 2;
    if (ispio) *t = pt[speed - ATA_AMD_PIO0];
    else if (ismwdma) *t = mt[speed - ATA_AMD_MWDMA0];
    else if (speed >= ATA_AMD_UDMA0 && speed <= ATA_AMD_UDMA0 + 6)
        *t = (struct ata_amd_timing){.udma = ut[speed - ATA_AMD_UDMA0]};
    else return false;
    if ((id[106] & 2) && (ispio || ismwdma)) {
        unsigned word = ispio ? (speed <= ATA_AMD_PIO0 + 2 ? 67 : 68) : 65;
        unsigned cycle = (unsigned)id[2 * word] | (unsigned)id[2 * word + 1] << 8;
        t->cycle = amd_max(t->cycle, cycle);
        if (ispio) t->cyc8b = amd_max(t->cyc8b, cycle);
    }
    /* pata_amd uses T=30000ps and UT=T/2 for every multiplier >=2. */
    t->setup = amd_ticks(t->setup, 30000);
    t->act8b = amd_ticks(t->act8b, 30000);
    t->rec8b = amd_ticks(t->rec8b, 30000);
    t->cyc8b = amd_ticks(t->cyc8b, 30000);
    t->active = amd_ticks(t->active, 30000);
    t->recover = amd_ticks(t->recover, 30000);
    t->cycle = amd_ticks(t->cycle, 30000);
    t->udma = amd_ticks(t->udma, clock == 1 ? 30000 : 15000);
    if (!ispio) {
        struct ata_amd_timing p;
        if (!ata_amd_timing(ATA_AMD_PIO0 + pio, pio, id, clock, &p)) return false;
        amd_merge(t, &p);
    }
    if (t->act8b + t->rec8b < t->cyc8b) {
        t->act8b += (t->cyc8b - t->act8b - t->rec8b) / 2;
        t->rec8b = t->cyc8b - t->act8b;
    }
    if (t->active + t->recover < t->cycle) {
        t->active += (t->cycle - t->active - t->recover) / 2;
        t->recover = t->cycle - t->active;
    }
    t->cycle = amd_max(t->cycle, t->active + t->recover);
    return true;
}

bool ata_amd_mode_plan(struct ata_chipset *s, unsigned unit, unsigned speed,
                       unsigned pio, const uint8_t id[512], unsigned peer_pio,
                       const uint8_t *peer_id, bool preserve, struct ata_timing_plan *plan)
{
    if (!s || !plan || !s->ops || !s->ops->read || unit > 1 ||
        (s->family != ATA_CHIP_AMD && s->family != ATA_CHIP_NV)) return false;
    /* Recheck admission before creating any writes, including callers of
     * the lower-level PIO/MWDMA planner. No PCI mutation during detection. */
    struct ata_chipset checked = *s;
    if (s->family == ATA_CHIP_AMD) ata_amd_detect(&checked); else ata_nv_detect(&checked);
    if (checked.maximum < 0 || checked.layout != s->layout ||
        (speed >= ATA_AMD_UDMA0 && speed > ATA_AMD_UDMA0 + (unsigned)checked.maximum)) return false;
    struct ata_amd_timing t;
    if (!ata_amd_timing(speed, pio, id, s->layout, &t)) return false;
    if (peer_id) {
        struct ata_amd_timing peer;
        if (!ata_amd_timing(ATA_AMD_PIO0 + peer_pio, peer_pio, peer_id, s->layout, &peer)) return false;
        t.act8b = amd_max(t.act8b, peer.act8b);
        t.rec8b = amd_max(t.rec8b, peer.rec8b);
        t.cyc8b = amd_max(t.cyc8b, peer.cyc8b);
    }
    /* Saturating a value that cannot fit would violate a drive minimum.
     * Upstream clamps; the Ciuki boot seam instead leaves firmware PIO. */
    if (t.setup > 4 || t.act8b > 16 || t.rec8b > 16 || t.active > 16 || t.recover > 16) return false;
    unsigned base = s->family == ATA_CHIP_AMD ? 0x40 : 0x50;
    unsigned dn = s->channel * 2 + unit, shift = (3 - dn) * 2;
    unsigned cmd = base + 0x0e + (1 - s->channel), data = base + 8 + (3 - dn);
    if (preserve) {
        unsigned setup = (ata_chip_read(s, base + 12, 1) >> shift) & 3;
        unsigned c = ata_chip_read(s, cmd, 1), d = ata_chip_read(s, data, 1);
        t.setup = amd_max(t.setup, setup + 1);
        t.act8b = amd_max(t.act8b, (c >> 4) + 1);
        t.rec8b = amd_max(t.rec8b, (c & 15) + 1);
        t.active = amd_max(t.active, (d >> 4) + 1);
        t.recover = amd_max(t.recover, (d & 15) + 1);
    }
    struct ata_timing_plan p = *plan;
    if (s->family == ATA_CHIP_AMD && !ata_plan_add(&p, 0x41, 0xc0u >> (2 * s->channel), 0)) return false;
    if (!ata_plan_add(&p, base + 12, 3u << shift, (t.setup - 1) << shift) ||
        !ata_plan_add(&p, cmd, 255, ((t.act8b - 1) << 4) | (t.rec8b - 1)) ||
        !ata_plan_add(&p, data, 255, ((t.active - 1) << 4) | (t.recover - 1))) return false;
    if (t.udma) {
        static const unsigned cyc2udma[] = {6,6,5,4,0,1,1,2,2,3,3,3,3,3,3,7};
        if (speed == ATA_AMD_UDMA0 + 5) t.udma = 1;
        if (speed == ATA_AMD_UDMA0 + 6) t.udma = 15;
        unsigned val = s->layout == 1 ? amd_clamp(t.udma, 2, 5) - 2 :
            cyc2udma[amd_clamp(t.udma, s->layout == 2 ? 2 : 1, s->layout == 4 ? 15 : 10)];
        if (!ata_plan_add(&p, base + 16 + (3 - dn), 255, 0xc0 | val)) return false;
    }
    *plan = p;
    return true;
}

bool ata_amd_plan(struct ata_chipset *s, unsigned unit, unsigned mode,
                  const uint8_t id[512], struct ata_timing_plan *plan)
{
    if (mode > 6) return false;
    return ata_amd_mode_plan(s, unit, ATA_AMD_UDMA0 + mode, 0, id, 0, 0, true, plan);
}
