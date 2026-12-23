/* fx-ataerr: Linux v6.12 libata error handling on the SFF taskfile transport.
 * Included by ata.c before the request entry points; the policy (autopsy,
 * speed-down, sense) is ata_eh.c. Donors, tag v6.12
 * (third_party/linux-sata/upstream, docs/design/ata-error-handling.md):
 * drivers/ata/libata-eh.c ata_do_eh, ata_eh_recover, ata_eh_reset,
 * ata_eh_revalidate_and_attach, ata_eh_handle_dev_fail, ata_eh_dev_disable,
 * ata_eh_maybe_retry_flush, atapi_eh_clear_ua, ata_eh_finish;
 * drivers/ata/libata-sff.c ata_sff_error_handler, ata_bmdma_error_handler,
 * ata_sff_drain_fifo, ata_sff_prereset, ata_sff_softreset,
 * ata_bus_softreset, ata_sff_wait_after_reset, ata_sff_postreset,
 * ata_sff_freeze; drivers/ata/libata-core.c ata_dev_revalidate,
 * ata_dev_same_device, ata_do_set_mode, ata_dev_set_mode;
 * drivers/scsi/scsi_error.c scsi_eh_flush_done_q with sd's SD_MAX_RETRIES.
 * Thread context, channel mutex held; the whole session is one transaction
 * of the channel, as libata's EH owns its port.
 * SPDX-License-Identifier: GPL-2.0-only */

static bool eh_enabled(const struct ata_device *x)
{
    return x->present && x->identified && !x->eh.disabled && !x->block.quarantined;
}
/* The channel clock may be scaled (host fixtures, the ata-fault probe); a
 * bounded sleep step keeps every wait on that clock. */
static void eh_sleep_until(struct ata_channel *c, uint64_t until)
{
    for (;;) {
        uint64_t t = now(c);
        if (t - until < (1ull << 63)) return;
        uint64_t left = until - t;
        task_sleep_ms(left > 10 ? 10u : (uint32_t)left);
    }
}
static void eh_sleep(struct ata_channel *c, uint32_t ms) { eh_sleep_until(c, now(c) + ms); }

/* Before the first data command and after each mode change the transfer
 * is not verified (libata ata_set_mode sets ATA_DFLAG_DUBIOUS_XFER). PIO
 * timing stays at its boot setting (PIIX/ICH prepares it, other families
 * keep firmware PIO), so it is pio_fixed; a firmware-kept UDMA mode
 * and the add-in controllers' clock-dependent timing cannot be lowered
 * either (udma_fixed), only switched off. ata_id_is_sata stands for
 * ATA_CBL_SATA on a SATA disk behind an SFF interface. */
static void eh_init_device(struct ata_device *d, const uint8_t data[512])
{
    struct ata_channel *c = d->channel;
    uint16_t w53 = fs_rd16(data + 53 * 2), w64 = fs_rd16(data + 64 * 2);
    memset(&d->eh, 0, sizeof(d->eh));
    d->eh.xfer.pio_mask = (uint8_t)(0x07u | ((w53 & 2) ? (unsigned)(w64 & 3) << 3 : 0));
    if (d->pio_timing.count) d->eh.xfer.pio_mask = (uint8_t)((2u << d->pio_mode) - 1u);
    d->eh.xfer.udma_mask = d->dma_enabled && !d->mwdma ? (uint8_t)((2u << d->udma_mode) - 1u) : 0;
    /* fx-piixmwdma: libata's dev->mwdma_mask after ata_dev_xfermask (the
     * port's and IDENTIFY word 63's modes), reduced like udma_mask to the
     * negotiated mode and below; a UDMA unit never steps down into it. */
    d->eh.xfer.mwdma_mask = d->dma_enabled && d->mwdma ?
        (uint8_t)(c->chipset.mwdma_mask & fs_rd16(data + 63 * 2) & ((2u << d->udma_mode) - 1u)) : 0;
    d->eh.xfer.dma = d->dma_enabled;
    d->eh.xfer.atapi = d->atapi;
    d->eh.xfer.sata = !d->atapi && ata_identify_is_sata(data);
    d->eh.xfer.pio_fixed = true;
    d->eh.xfer.udma_fixed = !c->chipset.pci || ata_addin_match(c->pci);
    d->eh.dubious_xfer = true;
    d->eh_stale = false;
}

/* One EH-internal command: its failure is recorded, never contained. */
static void eh_internal(struct ata_channel *c)
{
    c->eh_failed = false; c->eh_dev = 0; c->eh_cause = 0;
    memset(&c->eh_qc, 0, sizeof(c->eh_qc));
}
/* ata_exec_internal's result as ata_eh_handle_dev_fail's errno class; a
 * timeout lengthens the next timeout of its class (ata_internal_cmd_timed_out). */
static int eh_internal_result(struct ata_device *x, uint8_t command, int e)
{
    struct ata_channel *c = x->channel;
    if (!e) return 0;
    if (c->eh_failed && (c->eh_qc.err_mask & ATA_AC_TIMEOUT)) ata_eh_cmd_timed_out(&x->eh, command);
    return ATA_EH_DEV_EIO;
}
static int eh_nodata(struct ata_device *x, uint8_t command, uint8_t feature, uint8_t count)
{
    struct ata_channel *c = x->channel;
    uint64_t start = now(c), end = start + ata_eh_cmd_timeout(&x->eh, command);
    uint32_t sequence;
    /* Linux v6.12 libata-core.c ata_dev_set_xfermode: ATA_TFLAG_POLLING. */
    bool polling = command == 0xef && feature == 3;
    eh_internal(c);
    x->issued = false;
    int e = x->atapi ? packet_select(x, start, end) : select_device(x, start, end, 0);
    if (!e) {
        device_control(c, polling ? c->control_shadow | ATA_NIEN : (uint8_t)(c->control_shadow & ~ATA_NIEN));
        reg_write(c, 1, feature);
        reg_write(c, 2, count);
        if (command == 0xe7 || command == 0xea) x->write_commands++;
        e = issue(x, command, start, &sequence);
    }
    if (!e && !polling) e = wait_irq(x, &sequence, start, end);
    if (!e) e = poll_status(x, start, end, 0, ATA_DRQ);
    disarm(c);
    return eh_internal_result(x, command, e);
}
static int eh_identify(struct ata_device *x, uint8_t data[512])
{
    struct ata_channel *c = x->channel;
    uint8_t command = x->atapi ? 0xa1 : ATA_IDENTIFY;
    uint32_t limit = ata_eh_cmd_timeout(&x->eh, command);
    eh_internal(c);
    int e;
    if (x->atapi) e = packet_identify_until(x, data, limit);
    else {
        uint64_t start = now(c), deadline = start + limit;
        uint32_t sequence;
        x->issued = false;
        e = select_device(x, start, deadline, 0);
        if (!e) {
            device_control(c, (uint8_t)(c->control_shadow & ~ATA_NIEN));
            e = issue(x, ATA_IDENTIFY, start, &sequence);
        }
        if (!e) e = wait_irq(x, &sequence, start, deadline);
        if (!e) e = poll_status(x, start, deadline, ATA_DRQ, 0);
        if (!e) e = data_block(x, data, false, start, deadline);
        if (!e) e = poll_status(x, start, deadline, 0, ATA_DRQ);
        disarm(c);
    }
    return eh_internal_result(x, command, e);
}
/* libata-core.c ata_dev_same_device (class, model, serial) and the
 * n_sectors check of ata_dev_revalidate. The HPA lock/unlock exceptions do
 * not apply: nothing in CiukiOS changes a disk's HPA. */
static bool eh_same_device(const struct ata_device *x, const uint8_t data[512])
{
    uint16_t w0 = fs_rd16(data);
    if (x->atapi ? (w0 & 0xc000) != 0x8000 : (w0 & 0x8000) != 0) return false;
    char text[41];
    model_text(text, data, !x->atapi);
    if (strncmp(text, x->model, sizeof(text))) return false;
    if (x->atapi) return true;
    identity_text(text, data + 20, 20);
    if (strncmp(text, x->serial, sizeof(x->serial))) return false;
    uint16_t w83 = fs_rd16(data + 83 * 2);
    bool lba48 = (w83 & 0xc000) == 0x4000 && (w83 & (1u << 10));
    uint64_t sectors = lba48 ? fs_rd32(data + 100 * 2) | (uint64_t)fs_rd32(data + 102 * 2) << 32
                             : fs_rd32(data + 60 * 2);
    return lba48 == x->lba48 && sectors == x->block.capacity;
}
/* ata_dev_revalidate: 0, or ata_eh_handle_dev_fail's class (EIO for a
 * failed IDENTIFY, ENODEV for another device). */
static int eh_revalidate(struct ata_device *x, uint8_t data[512])
{
    int e = eh_identify(x, data);
    if (e) return e;
    if (x->eh.revalidations != UINT32_MAX) x->eh.revalidations++;
    return eh_same_device(x, data) ? 0 : ATA_EH_DEV_ENODEV;
}
/* ata_dev_set_mode's post-SETMODE revalidation: the same device, and on a
 * negotiated channel the selected UDMA or MWDMA mode is the one just set
 * (verify_udma). */
static int eh_verify_mode(struct ata_device *x, int mode)
{
    struct ata_channel *c = x->channel;
    uint8_t data[512];
    int e = eh_identify(x, data);
    if (e) return e;
    if (!eh_same_device(x, data)) return ATA_EH_DEV_ENODEV;
    if (c->chipset.pci && selected_dma_mode(x, data, x->atapi || c->chipset.family != ATA_CHIP_NV) != mode)
        return ATA_EH_DEV_EIO;
    return 0;
}
/* ata_do_set_mode step 3 (->set_dmamode) for a lowered limit: the chipset
 * plan of the same IDENTIFY data with the UDMA modes above the limit masked
 * out of word 88 (the MWDMA modes out of word 63 for an MWDMA unit); the
 * plan must name that mode of the same kind. Only when udma_fixed is clear
 * (a negotiated chipset). */
static int eh_program_mode(struct ata_device *x, int target, const uint8_t *id)
{
    struct ata_channel *c = x->channel;
    uint8_t data[512];
    if (id) memcpy(data, id, sizeof(data));
    else if (eh_identify(x, data)) return ATA_EH_DEV_EIO;
    data[(x->mwdma ? 63 : 88) * 2] &= (uint8_t)((2u << target) - 1u);
    struct ata_timing_plan plan;
    int mode = x->atapi ? ata_chipset_plan_packet(&c->chipset, x->unit, data, &plan)
                        : ata_chipset_plan(&c->chipset, x->unit, data, &plan);
    if (mode != target || plan.mwdma != x->mwdma) return ATA_EH_DEV_EINVAL;
    (void)ata_dma_stop(c);
    c->dma.started = false;
    if (ata_chipset_program(c, &plan)) return ATA_EH_DEV_EIO;
    x->power_timing = plan; x->power_timing_valid = true;
    return 0;
}
/* Linux v6.12 libata-core.c ata_do_set_mode/ata_dev_set_mode: restore host
 * PIO after the reset-safe timing, then host DMA if still enabled, SET
 * FEATURES XFER and post-SETMODE revalidation. A unit left with no UDMA
 * goes PIO (ATA_DNXFER_FORCE_PIO), including SET FEATURES when it needs
 * IORDY. Firmware-only PIO remains unchanged. After a reset a disk gets its
 * READ/WRITE MULTIPLE block size back (identify() establishes it, as the
 * power resume path does). */
static int eh_set_mode(struct ata_device *x, bool did_reset, const uint8_t *id)
{
    struct ata_channel *c = x->channel;
    ata_eh_mode_changing(&x->eh);
    bool was_dma = x->dma_enabled;
    uint8_t was = x->udma_mode;
    int target = -1, e = 0;
    /* ata_xfer_mask2mode: UDMA while any is allowed, else MWDMA (fx-piixmwdma). */
    uint8_t allowed = x->mwdma ? x->eh.xfer.mwdma_mask : x->eh.xfer.udma_mask;
    for (int m = 7; m >= 0; m--) if (allowed & (1u << m)) { target = m; break; }
    if (target > x->udma_mode) target = x->udma_mode;
    if (x->dma_enabled && (target < 0 || !c->dma.ops)) {
        x->dma_enabled = false;
        /* Literal classes keep each field a word for scripts/gen_log_schema.py. */
        if (x->mwdma) klog("[ata%u] eh unit=%u mode=pio was=mwdma%u reason=speed_down", c->index, x->unit, was);
        else klog("[ata%u] eh unit=%u mode=pio was=udma%u reason=speed_down", c->index, x->unit, was);
    }
    if (x->pio_timing.count) e = ata_chipset_program_pio(c, &x->pio_timing) ? ATA_EH_DEV_EIO : 0;
    if (!e && x->dma_enabled) {
        /* PIO setup cleared UDMACTL, even if the selected mode is unchanged. */
        if (target != x->udma_mode || x->pio_timing.count) {
            e = eh_program_mode(x, target, id);
            /* A unit steps down within its own class (ata_down_xfermask_limit). */
            if (!e && target != was && x->mwdma)
                klog("[ata%u] eh unit=%u mode=mwdma%u was=mwdma%u reason=speed_down", c->index, x->unit, target, was);
            else if (!e && target != was)
                klog("[ata%u] eh unit=%u mode=udma%u was=udma%u reason=speed_down", c->index, x->unit, target, was);
        }
        /* As identify(): the unit's mode is recorded before SET FEATURES. */
        if (!e) { x->udma_mode = (uint8_t)target; e = eh_nodata(x, 0xef, 3, ata_dma_xfer(x)); }
        if (!e) e = eh_verify_mode(x, target);
    }
    if (!e && !x->dma_enabled && x->pio_timing.count) {
        if (x->pio_iordy) e = eh_nodata(x, 0xef, 3, (uint8_t)(0x08 | x->pio_mode));
        if (!e) { x->power_timing = x->pio_timing; x->power_timing_valid = true; }
    }
    if (!e && did_reset && !x->atapi && x->multiple_sectors) e = eh_nodata(x, 0xc6, 0, x->multiple_sectors);
    x->eh.xfer.dma = x->dma_enabled;
    ata_eh_mode_changed(&x->eh, x->dma_enabled != was_dma || x->udma_mode != was);
    return e;
}
/* libata-eh.c atapi_eh_clear_ua: the reset left the packet unit a UNIT
 * ATTENTION; TEST UNIT READY (sense key in Error bits 7:4, atapi_eh_tur) and
 * REQUEST SENSE consume it, at most ATA_EH_UA_TRIES times. CiukiOS polls
 * media by sense, not by GET EVENT STATUS NOTIFICATION as Linux sr does, so
 * a consumed "medium may have changed" (ASC 28h) is passed on as a change. */
static int eh_clear_ua(struct ata_device *x)
{
    for (unsigned i = 0; i < ATA_EH_UA_TRIES; i++) {
        static const uint8_t tur[16] = { 0 };
        uint8_t request[16] = { 3, 0, 0, 0, 18 }, sense[18];
        uint32_t n = 0;
        eh_internal(x->channel);
        int e = packet_raw(x, tur, x->packet_bytes, 0, 0, &n, ATAPI_COMMAND_MS, 0);
        if (!e) return 0;
        if (e != -FS_EAGAIN) return ATA_EH_DEV_EIO;
        if ((x->error >> 4) != ATA_SK_UNIT_ATTENTION) return 0;
        eh_internal(x->channel);
        e = packet_raw(x, request, x->packet_bytes, sense, sizeof(sense), &n, ATAPI_COMMAND_MS, 0);
        if (e) return ATA_EH_DEV_EIO;
        if (n >= 14 && (sense[2] & 15) == ATA_SK_UNIT_ATTENTION && sense[12] == 0x28)
            media_changed(x, ATAPI_CHANGED);
    }
    klog("[ata%u] eh unit=%u unit_attention=persists tries=%u", x->channel->index, x->unit, ATA_EH_UA_TRIES);
    return 0;
}
/* libata-eh.c ata_eh_maybe_retry_flush: a FLUSH that failed for a reason
 * other than the device's own error is issued once more after recovery; a
 * device error is reported to the caller (it lost cached data), with its
 * taskfile, and is not a recovery failure unless the port froze. */
static int eh_retry_flush(struct ata_device *x, bool *device_error)
{
    struct ata_channel *c = x->channel;
    int e = eh_nodata(x, x->flush_ext ? 0xea : 0xe7, 0, 0);
    if (!e) return 0;
    uint32_t mask = c->eh_qc.err_mask;
    (void)ata_eh_analyze_tf(c->eh_qc.status, c->eh_qc.error, false, &mask);
    if (!(mask & ATA_AC_DEV)) return ATA_EH_DEV_EIO;
    *device_error = true;
    x->eh.status = c->eh_qc.status; x->eh.error = c->eh_qc.error;
    x->eh.lba_valid = c->eh_qc.lba_valid; x->eh.lba = c->eh_qc.lba;
    ata_eh_sense(x->eh.status, x->eh.error, &x->eh.sense_key, &x->eh.asc, &x->eh.ascq);
    return c->eh_qc.frozen ? ATA_EH_DEV_EIO : 0;
}
/* libata-sff.c ata_sff_drain_fifo, before any reset ("several devices ...
 * will lock solid if we touch the data port post reset"): only when the
 * command was not host-to-device, at most 64 KiB, while DRQ is set. While
 * BSY is set DRQ is not valid (ATA/ATAPI-6 7.15): no data port read then. */
static void eh_drain_fifo(struct ata_channel *c, bool data_in)
{
    if (!data_in) return;
    unsigned count = 0;
    for (; (reg_read(c, 7) & (ATA_BSY | ATA_DRQ)) == ATA_DRQ && count < 65536; count += 2)
        (void)c->ops->in16(c->port_ctx, c->base);
    if (count) klog("[ata%u] eh drained bytes=%u", c->index, count);
}
/* ata_sff_check_ready through ata_sff_wait_ready: ready once BSY clears;
 * a floating FFh bus is "no device" (-ENODEV). */
static int eh_wait_ready(struct ata_channel *c, uint64_t deadline)
{
    for (;;) {
        uint8_t s = alternate(c);
        if (!(s & ATA_BSY)) return 0;
        if (s == 0xff) return -FS_ENXIO;
        if (now(c) - deadline < (1ull << 63)) return -FS_EBUSY;
        task_sleep_ms(1);
    }
}
/* libata-sff.c ata_sff_softreset -> ata_bus_softreset -> ata_sff_wait_after_reset
 * -> ata_sff_postreset. The unit mask is what discovery found (ata_devchk
 * probes registers only for a port never probed). Device Control keeps
 * nIEN: the port stays frozen until the next command. */
static int eh_softreset(struct ata_channel *c, uint64_t deadline)
{
    bool dev0 = c->devices[0].present, dev1 = c->devices[1].present;
    uint8_t ctl = (uint8_t)((c->control_shadow | ATA_NIEN) & ~ATA_SRST);
    reg_write(c, 6, 0xa0);                       /* "select device 0 again" */
    device_control(c, ctl);
    if (c->ops->delay_us(c->port_ctx, 20)) return -FS_EIO;
    device_control(c, (uint8_t)(ctl | ATA_SRST));
    if (c->ops->delay_us(c->port_ctx, 20)) return -FS_EIO;
    device_control(c, ctl);
    c->selected_shadow = 0xa0;                    /* "software reset. causes dev0 to be selected" */
    eh_sleep(c, ATA_EH_WAIT_AFTER_RESET_MS);
    int e = eh_wait_ready(c, deadline);
    if (e && e != -FS_ENXIO) return e;            /* "-ENODEV means the odd clown forgot the D7 pulldown" */
    if (!e && dev1) {
        reg_write(c, 6, 0xb0);
        /* "Some ATAPI devices fail to set nsect/lbal after reset": two looks. */
        for (unsigned i = 0; i < 2; i++) {
            if (reg_read(c, 2) == 1 && reg_read(c, 3) == 1) break;
            eh_sleep(c, 50);
        }
        e = eh_wait_ready(c, deadline);
        if (e && e != -FS_ENXIO) return e;
    }
    reg_write(c, 6, 0xa0);
    if (dev1) reg_write(c, 6, 0xb0);
    if (dev0) reg_write(c, 6, 0xa0);
    /* ata_sff_dev_classify: the reset signature is only logged; the
     * revalidation's IDENTIFY decides whether the same device answered. */
    for (unsigned u = 0; u < ATA_DEVICES && record_due(c->eh_resets); u++) {
        if (!c->devices[u].present) continue;
        reg_write(c, 6, (uint8_t)(0xa0 | u << 4));
        log_signature(&c->devices[u], alternate(c), read_signature(c));
    }
    return 0;
}
/* libata-eh.c ata_eh_reset for an SFF link: the cool-down between resets of
 * one EH session, ata_sff_prereset's wait for !BSY (PATA has no hardreset
 * to force when it expires) and the softreset tried with the
 * ata_eh_reset_timeouts deadlines, waiting out a failed try's deadline.
 * -FS_EIO: "reset failed, giving up". */
static int eh_reset(struct ata_channel *c, bool *did_reset)
{
    if (*did_reset) eh_sleep_until(c, c->eh_last_reset + ATA_EH_RESET_COOL_DOWN_MS);
    (void)eh_wait_ready(c, now(c) + ATA_EH_PRERESET_TIMEOUT_MS);
    for (unsigned attempt = 0; attempt < ATA_EH_RESET_TRIES; attempt++) {
        if (c->stopped || c->quiescing) return -FS_EQUARANTINED;
        uint64_t deadline = now(c) + ata_eh_reset_timeout(attempt);
        *did_reset = true;
        if (c->eh_resets != UINT32_MAX) c->eh_resets++;
        c->eh_last_reset = now(c);
        int e = eh_softreset(c, deadline);
        if (e || record_due(c->eh_resets))
            klog("[ata%u] eh reset=soft attempt=%u result=%d status=%02x count=%u",
                 c->index, attempt + 1, e, alternate(c), c->eh_resets);
        if (!e) { c->eh_last_reset = now(c); return 0; }
        if (attempt + 1 < ATA_EH_RESET_TRIES) eh_sleep_until(c, deadline);
    }
    return -FS_EIO;
}
/* libata-eh.c ata_eh_dev_disable / ata_dev_disable: the unit is offline
 * (NOT READY 04/21 to its requests); the channel and its peer stay. */
static void eh_disable(struct ata_device *x, int kind)
{
    x->eh.disabled = true;
    x->block.quarantined = true;
    x->dma_enabled = false;
    ata_ering_clear(&x->eh.ering);
    if (x->eh.disables != UINT32_MAX) x->eh.disables++;
    x->eh.sense_key = ATA_SK_NOT_READY; x->eh.asc = 0x04; x->eh.ascq = 0x21;
    klog("[ata%u] eh unit=%u disabled reason=%s", x->channel->index, x->unit,
         kind == ATA_EH_DEV_ENODEV ? "device_changed" : "revalidation_failed");
}
/* libata-eh.c ata_eh_recover for the units of this channel: reset when
 * asked, revalidate (after a reset every enabled unit, otherwise the
 * failed one, slave first), set the transfer modes, clear the packet
 * units' UNIT ATTENTION after a reset, retry a failed FLUSH; a unit whose
 * step fails consumes one of ATA_EH_DEV_TRIES and the channel is reset
 * again, a unit out of tries is disabled. -FS_EIO when the reset itself
 * failed (the caller gives up on the channel); -FS_EQUARANTINED when a
 * fence stopped it meanwhile. */
static int eh_recover(struct ata_channel *c, struct ata_device *failed, uint32_t action,
                      bool flush_retry, bool data_in, bool *flush_device_error)
{
    uint8_t id[ATA_DEVICES][512];
    bool have_id[ATA_DEVICES] = { false, false }, revalidate[ATA_DEVICES] = { false, false };
    bool did_reset = false, setmode = false, drained = false;
    for (unsigned u = 0; u < ATA_DEVICES; u++)
        if (eh_enabled(&c->devices[u])) c->devices[u].eh.tries = ATA_EH_DEV_TRIES;
    if (action & ATA_EH_ACT_REVALIDATE) revalidate[failed->unit] = true;
    for (;;) {
        struct ata_device *bad = 0;
        int kind = 0;
        if (c->stopped || c->quiescing) return -FS_EQUARANTINED;
        /* libata-eh.c ata_eh_reset (v6.12, lines 2509-2525): a reset
         * can leave the device at PIO0 while PCI timing remains fast.
         * Use safe host timing before SRST and IDENTIFY, including a
         * revalidation without reset; no saved negotiated plan is lost. */
        bool configure = (action & ATA_EH_ACT_RESET) != 0, timed = false;
        for (unsigned u = 0; u < ATA_DEVICES; u++) {
            configure |= revalidate[u];
            timed |= eh_enabled(&c->devices[u]) && c->devices[u].pio_timing.count;
        }
        if (configure && timed) {
            if (!ata_dma_stop(c)) return -FS_EIO;
            c->dma.started = false;
            for (unsigned u = 0; u < ATA_DEVICES; u++) {
                struct ata_device *x = &c->devices[u];
                if (eh_enabled(x) && x->pio_timing.count && ata_chipset_reset_pio(x)) return -FS_EIO;
            }
        }
        if (action & ATA_EH_ACT_RESET) {
            if (!drained) { eh_drain_fifo(c, data_in); drained = true; }
            int e = eh_reset(c, &did_reset);
            if (e) return e;
            action &= ~ATA_EH_ACT_RESET;
            for (unsigned u = 0; u < ATA_DEVICES; u++) revalidate[u] = eh_enabled(&c->devices[u]);
        }
        for (unsigned u = ATA_DEVICES; u-- > 0 && !bad;) {
            struct ata_device *x = &c->devices[u];
            if (!eh_enabled(x) || !revalidate[u]) continue;
            kind = eh_revalidate(x, id[u]);
            if (kind) { bad = x; break; }
            have_id[u] = true; revalidate[u] = false; setmode = true;
        }
        for (unsigned u = 0; u < ATA_DEVICES && !bad && setmode; u++) {
            struct ata_device *x = &c->devices[u];
            if (!eh_enabled(x)) continue;
            kind = eh_set_mode(x, did_reset, have_id[u] ? id[u] : 0);
            if (kind) bad = x;
        }
        if (!bad) setmode = false;
        for (unsigned u = 0; u < ATA_DEVICES && !bad && did_reset; u++) {
            struct ata_device *x = &c->devices[u];
            if (!eh_enabled(x) || !x->atapi) continue;
            kind = eh_clear_ua(x);
            if (kind) bad = x;
        }
        if (!bad && flush_retry && eh_enabled(failed)) {
            kind = eh_retry_flush(failed, flush_device_error);
            if (kind) bad = failed;
            else flush_retry = false;
        }
        if (c->stopped || c->quiescing) return -FS_EQUARANTINED;
        if (!bad) return 0;
        if (ata_eh_dev_fail(&bad->eh, kind, 0, 0)) eh_disable(bad, kind);
        else action |= ATA_EH_ACT_RESET;
        bool any = false;
        for (unsigned u = 0; u < ATA_DEVICES; u++) any |= eh_enabled(&c->devices[u]);
        if (!any) return 0;
    }
}
static const char *eh_action_text(uint32_t action)
{
    return action & ATA_EH_ACT_RESET ? "reset" : action & ATA_EH_ACT_REVALIDATE ? "revalidate" : "none";
}
/* libata-eh.c ata_do_eh for the failed command: autopsy (classification,
 * error ring, speed-down), the upper layer's sense (ata_gen_ata_sense),
 * recovery, finish. Returns true when the command is worth retrying
 * (ATA_QCFLAG_RETRY); the caller applies the midlayer's retry budget. */
static bool eh_session(struct ata_device *d, bool write)
{
    struct ata_channel *c = d->channel;
    struct ata_device *dev = c->eh_dev ? c->eh_dev : d;
    struct ata_eh_qc qc = c->eh_qc;
    const char *cause = c->eh_cause ? c->eh_cause : "unknown";
    uint8_t command = dev->command;
    struct ata_eh_verdict v;
    ata_eh_autopsy(&dev->eh, &qc, now(c), 0, 0, &v);
    struct ata_eh_device *eh = &dev->eh;
    eh->err_mask = v.err_mask; eh->status = qc.status; eh->error = qc.error;
    eh->lba_valid = qc.lba_valid; eh->lba = qc.lba;
    ata_eh_sense(qc.status, qc.error, &eh->sense_key, &eh->asc, &eh->ascq);
    if (eh->failures != UINT32_MAX) eh->failures++;
    if ((v.err_mask & ATA_AC_MEDIA) && eh->media_errors != UINT32_MAX) eh->media_errors++;
    if (record_due(eh->failures))
        klog("[ata%u] eh unit=%u command=%02x status=%02x error=%02x class=%s cause=%s lba=%llu sense=%x/%02x/%02x action=%s retry=%u category=%d count=%u",
             c->index, dev->unit, command, qc.status, qc.error, ata_eh_class(v.err_mask), cause,
             qc.lba_valid ? (unsigned long long)qc.lba : 0ull, eh->sense_key, eh->asc, eh->ascq,
             eh_action_text(v.action), v.retry, v.category, eh->failures);
    bool flush_device_error = false;
    int rc = eh_recover(c, dev, v.action, qc.flush && !(v.err_mask & ATA_AC_DEV), !write && !qc.flush,
                        &flush_device_error);
    c->eh_failed = false;
    if (rc == -FS_EIO) {
        /* ata_do_eh: "reset failed, giving up" disables every device. */
        c->fault_cause = "eh_reset_failed";
        (void)contain(dev, now(c), alternate(c), "eh_reset_failed");
        return false;
    }
    if (rc) return false;
    if (flush_device_error) { eh->err_mask |= ATA_AC_DEV; return false; }
    if (eh->disabled || dev != d) return false;
    return v.retry;
}
static void eh_begin(struct ata_channel *c, bool io, bool flush)
{
    eh_internal(c);
    c->eh_qc.io = io;
    c->eh_qc.flush = flush;
    c->eh_mode = true;
}
/* scsi_eh_flush_done_q / scsi_cmd_retry_allowed with the upper driver's
 * cmd->allowed (sd: SD_MAX_RETRIES, sr: MAX_RETRIES, passthrough: none): a
 * command EH marked worth retrying is issued again at most that many times;
 * a cancelled or out-of-budget request stops between commands (f1-92), with
 * no port access. fx-ataerr round 2: a read-ahead request is never retried
 * (REQ_RAHEAD -> REQ_FAILFAST_MASK, scsi_noretry_cmd: CHECK CONDITION with
 * REQ_FAILFAST_DEV), whatever EH made of it. */
static int eh_retry_budget(struct ata_device *d, unsigned *retries, bool retry, uint8_t command, unsigned allowed)
{
    if (retry && blk_request_failfast && blk_request_failfast()) retry = false;
    if (!retry || d->channel->stopped || d->block.quarantined || ++*retries > allowed) return -FS_EIO;
    if (request_interrupted()) return -FS_EAGAIN;
    if (d->eh.retries != UINT32_MAX) d->eh.retries++;
    if (record_due(d->eh.retries))
        klog("[ata%u] eh unit=%u retry=%u command=%02x count=%u", d->channel->index, d->unit, *retries,
             command, d->eh.retries);
    return 0;
}
/* One READ/WRITE chunk (ATA_QCFLAG_IO) under libata EH. *good: the sectors
 * the last attempt completed before its error (ata_eh_good_sectors: sd's
 * good_bytes when the final sense is MEDIUM or HARDWARE ERROR), n on success. */
static int eh_command(struct ata_device *d, uint64_t lba, uint32_t n, uint8_t *p, bool write, uint32_t *good)
{
    struct ata_channel *c = d->channel;
    *good = 0;
    for (unsigned retries = 0;;) {
        bool dma = d->dma_enabled && !(d->lba48 && c->chipset.no_lba48_dma);
        eh_begin(c, true, false);
        int e = command_data(d, lba, n, p, write);
        if (!e) {
            c->eh_mode = false;
            if (d->eh.dubious_xfer) ata_eh_verify_xfer(&d->eh, dma);
            *good = n;
            return 0;
        }
        /* fx-vmdma: a functional failure after an unlatched PIIX plan
         * already stopped DMA and proved the f1-92 PIO fallback safe.
         * Repeat this chunk once in PIO before exposing an error to the
         * volume. Preserve cancellation/failfast and the retry budget. */
        if (e == -FS_EIO && dma && c->chipset.timing_unlatched && d->dma_quarantined &&
            !d->dma_enabled && !c->stopped && !c->quiescing && !d->block.quarantined) {
            c->eh_mode = false;
            e = eh_retry_budget(d, &retries, true, d->command, 1);
            if (e) return e;
            if (d->dma_retries != UINT32_MAX) d->dma_retries++;
            klog("[ata%u] dma retry unit=%u mode=pio%u reason=dma_failed_after_unlatched_timing count=%u",
                 c->index, d->unit, d->pio_mode, d->dma_retries);
            continue;
        }
        if (!c->eh_failed || c->stopped) { c->eh_mode = false; return e; }
        uint8_t command = d->command;
        uint32_t moved = d->xfer_sectors;
        bool retry = eh_session(d, write);
        c->eh_mode = false;
        e = eh_retry_budget(d, &retries, retry, command, ATA_EH_SD_MAX_RETRIES);
        if (e) {
            if (e == -FS_EIO && !c->stopped) *good = ata_eh_good_sectors(&d->eh, lba, n, moved);
            return e;
        }
    }
}
