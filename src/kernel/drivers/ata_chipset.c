/* Boot-only ATA chipset adapter; no foreign driver framework.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/ata.h>
#include <ciuki/task.h>

static uint8_t ata_cfg_read(void *ctx, const struct pci_func *p, unsigned reg)
{
    (void)ctx;
    uint32_t f = irq_save();
    outl(0xcf8, 0x80000000u | (uint32_t)p->bus << 16 | p->dev << 11 | p->fn << 8 | (reg & 0xfcu));
    uint8_t v = (uint8_t)(inl(0xcfc) >> (8 * (reg & 3)));
    irq_restore(f);
    return v;
}
static void ata_cfg_write(void *ctx, const struct pci_func *p, unsigned reg, uint8_t v)
{
    (void)ctx;
    uint32_t f = irq_save();
    outl(0xcf8, 0x80000000u | (uint32_t)p->bus << 16 | p->dev << 11 | p->fn << 8 | (reg & 0xfcu));
    outb((uint16_t)(0xcfc + (reg & 3)), v); /* byte access avoids PCI Status W1C */
    irq_restore(f);
}
const struct ata_config_ops ata_native_config = { ata_cfg_read, ata_cfg_write };

int ata_pci_resources(const struct pci_func *p, unsigned ch, bool routed, struct ata_resources *r)
{
    if (ata_addin_match(p)) return ata_addin_resources(p, ch, routed, r);
    if (!p || !r || ch >= 2 || p->class_code != 1 || p->subclass != 1 ||
        (p->header_type & 0x7f) || !(p->command & 1)) return -FS_EINVAL;
    if (p->vendor == 0x8086 && (p->device == 0x248a || p->device == 0x248b) && (p->prog_if & 5))
        return -FS_EOPNOTSUPP; /* ICH3 erratum 18 covers the entire function */
    struct ata_resources v = { .base = ch ? 0x170 : 0x1f0,
        .control = ch ? 0x376 : 0x3f6, .irq = ch ? 15 : 14 };
    v.native_irq = !!(p->prog_if & (1u << (ch * 2)));
    if (v.native_irq) {
        if (!routed || (p->command & 0x400) || !p->irq_pin || p->irq_pin > 4 || p->irq_line < 3 ||
            p->irq_line > 15 || p->irq_line == 8 || p->irq_line == 13)
            return -FS_EOPNOTSUPP;
        uint32_t b = p->bar[ch * 2], ctl = p->bar[ch * 2 + 1];
        if (!(b & 1) || !(ctl & 1) || (ctl & 2) || !(b & ~3u) || !(ctl & ~3u) ||
            (b & ~3u) > 0xfff8 || (b & 6) || (ctl & ~3u) > 0xfffc)
            return -FS_EINVAL;
        v.base = (uint16_t)(b & ~3u); v.control = (uint16_t)((ctl & ~3u) + 2);
        v.irq = p->irq_line;
    }
    if (p->prog_if & 0x80) {
        uint32_t b = p->bar[4];
        if (!(b & 1) || !(b & ~3u) || (b & 14) || (b & ~3u) > 0xfff0) return -FS_EINVAL;
        v.bm = (uint16_t)((b & ~3u) + ch * 8);
    }
    /* Validate all occupied extents, including the native control BAR's
     * four decoded ports, even though only +2 is used. */
    unsigned ctlbase = v.native_irq ? v.control - 2u : v.control;
    unsigned ctlend = ctlbase + (v.native_irq ? 4u : 1u);
    unsigned bm = v.bm ? v.bm - ch * 8u : 0;
    if ((v.base < ctlend && ctlbase < v.base + 8u) ||
        (bm && ((v.base < bm + 16 && bm < v.base + 8u) ||
                (ctlbase < bm + 16 && bm < ctlend)))) return -FS_EINVAL;
    if (v.native_irq && !v.bm) return -FS_EOPNOTSUPP; /* shared IRQ source proof */
    /* Reject cross-channel aliases before either channel probes hardware. */
    unsigned peer = ch ^ 1u;
    bool peer_native = !!(p->prog_if & (1u << (peer * 2)));
    unsigned peerbase = peer ? 0x170 : 0x1f0, peerctl = peer ? 0x376 : 0x3f6;
    unsigned peerctlsize = 1;
    if (peer_native) {
        uint32_t b = p->bar[peer * 2], ctl = p->bar[peer * 2 + 1];
        if (!(b & 1) || !(ctl & 1) || (ctl & 2) || !(b & ~3u) || !(ctl & ~3u) ||
            (b & ~3u) > 0xfff8 || (b & 6) || (ctl & ~3u) > 0xfffc) return -FS_EINVAL;
        peerbase = b & ~3u; peerctl = ctl & ~3u; peerctlsize = 4;
    }
    unsigned starts[] = {v.base, ctlbase, peerbase, peerctl, bm};
    unsigned sizes[] = {8, ctlend - ctlbase, 8, peerctlsize, bm ? 16u : 0};
    for (unsigned i = 0; i < 5; i++) for (unsigned j = i + 1; j < 5; j++)
        if (sizes[i] && sizes[j] && starts[i] < starts[j] + sizes[j] && starts[j] < starts[i] + sizes[i])
            return -FS_EINVAL;
    *r = v;
    return 0;
}

unsigned ata_chip_read(const struct ata_chipset *s, unsigned reg, unsigned bytes)
{
    unsigned v = 0;
    for (unsigned i = 0; i < bytes; i++) v |= (unsigned)s->ops->read(s->ctx, s->pci, reg + i) << (8 * i);
    return v;
}
const struct pci_func *ata_chip_bridge(const struct ata_chipset *s, uint16_t vendor, uint16_t id)
{
    const struct pci_func *found = 0;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (p->vendor != vendor || p->device != id || p->bus != s->pci->bus || p->class_code != 6) continue;
        if (found) return 0;
        found = p;
    }
    return found;
}
void ata_chipset_init(struct ata_chipset *s, const struct pci_func *p, unsigned ch,
                      const struct ata_config_ops *ops, void *ctx)
{
    *s = (struct ata_chipset){ .pci = p, .channel = ch, .ops = ops, .ctx = ctx,
        .maximum = -1, .reason = "unsupported_chipset" };
    if (!p || ch >= 2 || !ops || !ops->read || !ops->write) return;
    switch (p->vendor) {
    case 0x105a: case 0x1103: ata_addin_detect(s); break;
    case 0x8086: ata_piix_detect(s); break;
    case 0x1106: ata_via_detect(s); break;
    case 0x1039: ata_sis_detect(s); break;
    case 0x10b9: ata_ali_detect(s); break;
    case 0x10de: ata_nv_detect(s); break;
    case 0x1022: ata_amd_detect(s); break;
    }
}
bool ata_plan_add(struct ata_timing_plan *p, unsigned reg, unsigned mask, unsigned v)
{
    if (p->count >= ATA_TIMING_WRITES || reg > 255 || !mask || mask > 255 || (v & ~mask)) return false;
    p->writes[p->count++] = (struct ata_timing_write){ (uint8_t)reg, (uint8_t)mask, (uint8_t)v };
    return true;
}
static int chipset_plan(struct ata_chipset *s, unsigned unit, const uint8_t id[512], struct ata_timing_plan *p,
                        bool packet)
{
    if (!s || !id || !p || unit >= 2) return -1;
    p->count = 0; p->mwdma = false;
    /* fx-piixmwdma: a PIIX/ICH port also has multiword DMA (PIIX3 has
     * nothing else); libata picks the fastest mode, so MWDMA only when no
     * UDMA mode is usable (ata_xfer_mask2mode over the packed mask). */
    bool mwdma = s->family == ATA_CHIP_PIIX && s->mwdma_mask;
    if ((s->maximum < 0 && !mwdma) || s->maximum > 6) return -1;
    if (packet && s->family != ATA_CHIP_PIIX) { s->reason = "atapi_dma_unqualified"; return -1; }
    /* fx-piixmwdma round 2: Linux v6.12 libata-core.c ata_dev_xfermask
     * (line 4361) clears MWDMA and UDMA for a device ata_dev_nodma() names,
     * on every port: an ATA_QUIRK_NODMA row of __ata_dev_quirks (ata_quirks.c).
     * Its other clause (ATA_FLAG_PIO_POLLING with a CDB-interrupt ATAPI unit)
     * needs a port flag no ported family sets. */
    unsigned quirks = ata_id_quirks(id);
    if (quirks & ATA_QUIRK_NODMA) { s->reason = "nodma_quirk"; return -1; }
    /* A port without Ultra DMA (PIIX3) refuses DMA of either kind here. */
    s->reason = s->maximum < 0 ? "identify_no_dma" : "identify_no_udma";
    /* Word 0: ATA devices clear bit 15; PACKET devices report 10b in bits
     * 15:14 (ATA/ATAPI-6 8.15 IDENTIFY DEVICE, 8.16 IDENTIFY PACKET
     * DEVICE); words 49/53/63/65/88/93 have the same meaning in both blocks. */
    bool kind = packet ? (fs_rd16(id) & 0xc000) == 0x8000 : !(fs_rd16(id) & 0x8000);
    bool udma = s->maximum >= 0 && (fs_rd16(id + 106) & 4);
    if (!(fs_rd16(id + 98) & 0x100) || (!udma && !mwdma) || !kind) return -1;
    unsigned supported = udma ? fs_rd16(id + 176) & 0x7f : 0;
    int mode = s->maximum;
    /* NVIDIA's host and drive cable reports are unreliable (nv_mode_filter).
     * Its per-drive cached BIOS ceiling below is the evidence instead.
     * The drive side is libata's ata_is_40wire (ATA_QUIRK_IVB relaxed). */
    if (s->family != ATA_CHIP_NV && (!s->cable80 || ata_is_40wire(id, quirks))) {
        if (mode > 2) mode = 2;
    }
    if (s->family == ATA_CHIP_NV) {
        static const int limit[] = { 2, 1, 0, -1, 3, 4, 5, 6 };
        unsigned saved = s->saved_udma[unit];
        int ceiling = (saved & 0xc0) == 0xc0 ? limit[saved & 7] : 2;
        if (ceiling < 2) ceiling = 2;
        if (mode > ceiling) mode = ceiling;
    }
    if (s->family == ATA_CHIP_SIS && s->layout == 3) {
        unsigned base = (ata_chip_read(s, 0x54, 4) & 0x40000000) ? 0x70 : 0x40;
        if (!(ata_chip_read(s, base + 8 * s->channel + 4 * unit, 1) & 8) && mode > 5) mode = 5;
    }
    if (s->family == ATA_CHIP_VIA && s->bridge && s->bridge->device == 0x0586) {
        const char bad[] = "TS64GSSD25-M";
        bool match = true;
        for (unsigned i = 0; i < 40; i++) {
            unsigned ch = id[54 + (i ^ 1)];
            if (i < sizeof(bad) - 1 ? ch != (unsigned)bad[i] : ch != ' ' && ch != 0) match = false;
        }
        if (match) { s->reason = "via_ssd_erratum"; return -1; }
    }
    while (mode >= 0 && (supported & ((1u << (mode + 1)) - 1)) != ((1u << (mode + 1)) - 1)) mode--;
    if (s->family >= ATA_CHIP_PDC_OLD) mode = ata_addin_limit(s, unit, id, mode);
    if (mode < 0 && mwdma) {
        /* ata_do_set_mode steps 2-3 for an MWDMA dma_mode (ata_piix.c). */
        if (ata_piix_mwdma_mode(s, id) < 0) { s->reason = "identify_no_dma"; return -1; }
        p->count = 0;
        mode = ata_piix_mwdma_plan(s, unit, id, p);
        s->reason = mode >= 0 ? "negotiated" : "timing_plan_refused";
        if (mode < 0) p->mwdma = false;
        return mode;
    }
    if (mode < 0) return -1;
    bool ok = false;
    switch (s->family) {
    case ATA_CHIP_PDC_OLD: case ATA_CHIP_PDC_NEW: case ATA_CHIP_HPT36:
    case ATA_CHIP_HPT37: case ATA_CHIP_HPTN: ok = ata_addin_plan(s, unit, (unsigned)mode, p); break;
    case ATA_CHIP_PIIX:
        ok = ata_piix_pio_plan(s, unit, id, p) >= 0 && ata_piix_plan(s, unit, (unsigned)mode, p);
        break;
    case ATA_CHIP_VIA: ok = ata_via_plan(s, unit, (unsigned)mode, p); break;
    case ATA_CHIP_SIS: ok = ata_sis_plan(s, unit, (unsigned)mode, p); break;
    case ATA_CHIP_ALI: ok = ata_ali_plan(s, unit, (unsigned)mode, p); break;
    case ATA_CHIP_NV: case ATA_CHIP_AMD: ok = ata_amd_plan(s, unit, (unsigned)mode, id, p); break;
    default: break;
    }
    s->reason = ok ? "negotiated" : "timing_plan_refused";
    return ok ? mode : -1;
}
int ata_chipset_plan(struct ata_chipset *s, unsigned unit, const uint8_t id[512], struct ata_timing_plan *p)
{ return chipset_plan(s, unit, id, p, false); }
int ata_chipset_plan_packet(struct ata_chipset *s, unsigned unit, const uint8_t id[512], struct ata_timing_plan *p)
{ return chipset_plan(s, unit, id, p, true); }
static int chipset_refused(struct ata_channel *c, const char *reason, int error)
{
    if (c) {
        c->chipset.reason = reason;
        klog("[ata%u] chipset program refused reason=%s error=%d", c->index, reason, error);
    }
    return error;
}
/* No device command has been issued. Restore only our bits, in reverse
 * order (PIIX's UDMA enable occurs twice), before admitting firmware PIO.
 * This also protects PIO fields in AMD/NVIDIA plans after a partial write. */
static bool chipset_rollback(struct ata_channel *c, const struct ata_timing_plan *p,
                             const uint8_t before[ATA_TIMING_WRITES], unsigned count, bool eh)
{
    const struct ata_chipset *s = &c->chipset;
    bool restored = true;
    while (count) {
        unsigned i = --count;
        const struct ata_timing_write *w = &p->writes[i];
        uint32_t f = eh ? irq_save() : 0;
        uint8_t current = s->ops->read(s->ctx, s->pci, w->reg);
        uint8_t v = (uint8_t)((current & ~w->mask) | (before[i] & w->mask));
        if (v != current) s->ops->write(s->ctx, s->pci, w->reg, v);
        uint8_t observed = s->ops->read(s->ctx, s->pci, w->reg);
        if (eh) irq_restore(f);
        if ((observed ^ v) & w->mask) {
            restored = false;
            klog("[ata%u] chipset rollback reg=%02x mask=%02x expected=%02x observed=%02x",
                 c->index, w->reg, w->mask, v, observed);
        }
    }
    return restored;
}
static int chipset_program(struct ata_channel *c, const struct ata_timing_plan *p, bool restore, bool pio, bool reset_safe)
{
    if (!c || !p || p->count > ATA_TIMING_WRITES || !c->chipset.pci ||
        !c->chipset.ops || !c->chipset.ops->read || !c->chipset.ops->write ||
        !c->ops || !c->ops->in8 ||
        (c->dma.ops ? !c->dma.ops->in8 : !pio || c->chipset.family != ATA_CHIP_PIIX) ||
        c->mutex.owner != g_current || !g_current ||
        c->active || c->dma.armed || c->dma.started || c->stopped || c->quiescing ||
        (reset_safe && (!c->eh_mode || c->sleeping)) ||
        (restore ? !c->sleeping || c->sleep_owner != g_current : c->modes_published && !c->eh_mode))
        return chipset_refused(c, "chipset_fence", -FS_EBUSY);
    /* fx-ataerr: after publication only libata's EH (c->eh_mode, channel
     * mutex held, its own engine stopped) reprograms a unit, for a speed-down
     * (libata-core.c ata_do_set_mode -> ->set_dmamode). Linux serializes the
     * shared PIIX fields with a lock (ata_piix.c piix_lock), not by idling
     * the other channel: only the unit's own fields change (masked writes). */
    bool eh = !restore && (c->modes_published || reset_safe);
    /* Promise MMIO timing is repaired after hardware SET FEATURES autotiming.
     * Even an empty plan must respect the same sleep/owner/publication fence. */
    if (c->chipset.family == ATA_CHIP_PDC_NEW && !p->count)
        return ata_addin_idle(c) ? 0 : chipset_refused(c, "chipset_master_busy", -FS_EBUSY);
    if (!p->count) return chipset_refused(c, "chipset_empty_plan", -FS_EBUSY);
    const struct ata_chipset *s = &c->chipset;
    /* A buffer/PRD allocation failure does not hide the PCI BM status ports.
     * PIO-only setup may read those validated I/O ports through the task-file
     * port adapter. It never arms or starts DMA or changes its ownership. */
    uint16_t bm_base = c->dma.ops ? c->dma.base : ata_dma_pci_base(s->pci, s->channel);
    if (!bm_base) return chipset_refused(c, "chipset_master_unavailable", -FS_EBUSY);
    if (s->family == ATA_CHIP_AMD || s->family == ATA_CHIP_NV) {
        struct ata_chipset checked;
        ata_chipset_init(&checked, s->pci, s->channel, s->ops, s->ctx);
        if (checked.maximum < 0 || checked.family != s->family || checked.layout != s->layout)
            return chipset_refused(c, "chipset_recheck", -FS_EOPNOTSUPP);
    }
    uint8_t drive_status = c->ops->in8(c->port_ctx, c->control);
    /* Linux v6.12 libata-eh.c ata_eh_reset installs PIO0 even on a
     * failed/busy link. Only the private reset wrapper constructs this
     * conservative plan; it never authorizes I/O or relaxes engine fences. */
    if (!drive_status || drive_status == 0xff || (!reset_safe && (drive_status & 0xa9))) {
        klog("[ata%u] chipset device status=%02x", c->index, drive_status);
        return chipset_refused(c, "chipset_device_busy", -FS_EBUSY);
    }
    /* Both engines must be idle before touching shared PCI timing fields. */
    uint16_t base = (uint16_t)(bm_base - s->channel * 8);
    unsigned engines=ata_addin_match(s->pci) ? ata_addin_channels(s->pci) : 2;
    for (unsigned i = 0; i < engines; i++) {
        if (eh && i != s->channel) continue;
        unsigned port = base + i * 8;
        uint8_t command = c->dma.ops ? c->dma.ops->in8(c->dma.ctx, (uint16_t)port) :
                                     c->ops->in8(c->port_ctx, (uint16_t)port);
        uint8_t status = c->dma.ops ? c->dma.ops->in8(c->dma.ctx, (uint16_t)(port + 2)) :
                                    c->ops->in8(c->port_ctx, (uint16_t)(port + 2));
        if ((command & 1) || (status & ATA_BM_ACTIVE)) {
            klog("[ata%u] chipset master channel=%u command=%02x status=%02x", c->index, i, command, status);
            return chipset_refused(c, i == s->channel ? "chipset_master_busy" : "chipset_peer_busy", -FS_EBUSY);
        }
    }
    /* An EH reprogram may meet the other channel's EH on a shared field:
     * each read-modify-write is atomic on this uniprocessor kernel. */
    uint8_t before[ATA_TIMING_WRITES];
    for (unsigned i = 0; i < p->count; i++) {
        const struct ata_timing_write *w = &p->writes[i];
        uint32_t f = eh ? irq_save() : 0;
        before[i] = s->ops->read(s->ctx, s->pci, w->reg);
        uint8_t v = (uint8_t)((before[i] & ~w->mask) | w->value);
        s->ops->write(s->ctx, s->pci, w->reg, v);
        uint8_t observed = s->ops->read(s->ctx, s->pci, w->reg);
        if (eh) irq_restore(f);
        if ((observed ^ v) & w->mask) {
            /* Linux v6.12 drivers/ata/ata_piix.c piix_set_timings and
             * do_pata_set_dmamode do not gate their writes on readback.
             * VMware may not latch UDMATIM/UDMACTL. Keep the whole sequence;
             * SET FEATURES/IDENTIFY and functional I/O decide the mode. */
            if (s->family == ATA_CHIP_PIIX && s->pci->vendor == 0x8086) {
                if (!c->chipset.timing_unlatched)
                    klog("[ata%u] chipset readback pci=%04x:%04x step=%u reg=%02x mask=%02x before=%02x expected=%02x observed=%02x policy=continue",
                         c->index, s->pci->vendor, s->pci->device, i, w->reg, w->mask, before[i], v, observed);
                c->chipset.timing_unlatched = true;
                continue;
            }
            klog("[ata%u] chipset readback pci=%04x:%04x step=%u reg=%02x mask=%02x before=%02x expected=%02x observed=%02x",
                 c->index, s->pci->vendor, s->pci->device, i, w->reg, w->mask, before[i], v, observed);
            bool restored = chipset_rollback(c, p, before, i + 1, eh);
            return chipset_refused(c, restored ? "chipset_readback" : "chipset_rollback",
                                   restored ? -FS_EIO : -FS_EQUARANTINED);
        }
    }
    return 0;
}
int ata_chipset_program(struct ata_channel *c, const struct ata_timing_plan *p)
{ return chipset_program(c, p, false, false, false); }
int ata_chipset_program_pio(struct ata_channel *c, const struct ata_timing_plan *p)
{ return chipset_program(c, p, false, true, false); }
int ata_chipset_reset_pio(struct ata_device *d)
{
    if (!d || !d->channel || d->unit >= ATA_DEVICES ||
        &d->channel->devices[d->unit] != d || !d->present || !d->identified ||
        !d->pio_timing.count) return -FS_EINVAL;
    /* Synthetic legacy IDENTIFY selects exactly PIO0 without IORDY.
     * piix_set_piomode also disables this unit's UDMA bit. Keep d's
     * negotiated mode and saved plans intact until EH restores them. */
    uint8_t id[512] = {0};
    id[1] = d->atapi ? 0x80 : 0;
    struct ata_timing_plan p = {0};
    if (ata_piix_pio_plan(&d->channel->chipset, d->unit, id, &p) != 0) return -FS_EINVAL;
    return chipset_program(d->channel, &p, false, true, true);
}
int ata_chipset_restore(struct ata_device *d)
{
    if (!d || !d->channel || d->unit >= ATA_DEVICES ||
        &d->channel->devices[d->unit] != d || !d->present || !d->identified ||
        !d->power_timing_valid) return -FS_EINVAL;
    return chipset_program(d->channel, &d->power_timing, true, !d->dma_enabled && d->pio_timing.count, false);
}
