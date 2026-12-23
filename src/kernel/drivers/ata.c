#include "../../shared/ata_identity.h"
#include <ciuki/system_settings.h>
#include <ciuki/setup_mode.h>
#pragma weak setup_mode
/* SFF ATA PIO/DMA, one sleepable transaction per channel, never BIOS/retry.
 * Research: T13 ATA/ATAPI-6 d1410r3a, sections 6.20, 7, 8.12-8.15,
 * 8.34-8.35, 8.62-8.63, 9.2, 9.5-9.6, 9.12 and 10.2.2 (table 67):
 * https://www.read.seas.harvard.edu/~kohler/class/04f-aos/ref/hardware/ATA-d1410r3a.pdf
 * The existing sync.c wait queue enqueues/checks atomically; trap.c owns
 * the PIC EOI and spurious IRQ15. Only Status reads acknowledge INTRQ;
 * polling uses Alternate Status. No legacy VM/PIC implementation is copied.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/hardware_check.h>
#include <ciuki/cpu.h>
#include <ciuki/arch.h>
#include <ciuki/task.h>
#include <ciuki/registry.h>
#include <ciuki/work.h>
#include <ciuki/ata.h>
#include <ciuki/ata_power.h>
#include <ciuki/power_sleep.h>
#include <ciuki/timing.h>
#include <ciuki/mm.h>
#include <ciuki/boot_buffers.h>
#include <ciuki/kpages.h>
#include "sata_controller.h"
/* Standalone SFF host harnesses can link without native PCI glue. */
#pragma weak sata_native_match
#pragma weak sata_native_channels
#pragma weak sata_native_prepare
#pragma weak sata_native_bind
#pragma weak sata_native_fence
#pragma weak sata_native_power_fence
#pragma weak sata_native_registry_idle
#pragma weak sata_native_flush
#pragma weak sata_match

#define ATA_ERR 0x01u
#define ATA_DRQ 0x08u
#define ATA_DF  0x20u
#define ATA_DRDY 0x40u
#define ATA_BSY 0x80u
#define ATA_NIEN 0x02u
#define ATA_SRST 0x04u
#define ATA_IDENTIFY 0xecu

static struct ata_buffers {struct ata_channel channels[ATA_CHANNELS];} *ata_storage;
#define channels (ata_storage->channels)
int ata_buffers_reserve(void)
{
    if (ata_storage) return 0;
    ata_storage=kpages_alloc(sizeof(*ata_storage));
    return ata_storage ? 0 : -ENOMEM;
}
static int ata_emergency_write(struct blkdev *,uint64_t,const void *);
static void eh_init_device(struct ata_device *, const uint8_t[512]); /* fx-ataerr, ata_eh_sff.inc */
/* fx-ataerr round 2: the packet path runs under the same EH (ata_eh_sff.inc). */
static void eh_begin(struct ata_channel *, bool io, bool flush);
static bool eh_session(struct ata_device *, bool write);
static int eh_retry_budget(struct ata_device *, unsigned *retries, bool retry, uint8_t command, unsigned allowed);
static bool initialized;
static int command_data(struct ata_device *, uint64_t, uint32_t, uint8_t *, bool);
static const char *const owners[ATA_CHANNELS] = { "ata0", "ata1", "ata2", "ata3", "ata4", "ata5", "ata6", "ata7" };
static struct kmutex addin_mutex;
static bool addin_mutex_ready;
static void ata_lock(struct ata_channel *c)
{
retry:
    while (c->sleeping && !c->stopped && c->sleep_owner != g_current) task_sleep_ms(1);
    if(!ata_addin_match(c->pci)) {
        kmutex_lock(&c->mutex);
        if (c->sleeping && !c->stopped && c->sleep_owner != g_current) { kmutex_unlock(&c->mutex); goto retry; }
        return;
    }
    if((uintptr_t)&addin_mutex<(uintptr_t)&c->mutex) {
        kmutex_lock(&addin_mutex);kmutex_lock(&c->mutex);
    } else {kmutex_lock(&c->mutex);kmutex_lock(&addin_mutex);}
}
static void ata_unlock(struct ata_channel *c)
{
    if(!ata_addin_match(c->pci)) {kmutex_unlock(&c->mutex);return;}
    if((uintptr_t)&addin_mutex<(uintptr_t)&c->mutex) {
        kmutex_unlock(&c->mutex);kmutex_unlock(&addin_mutex);
    } else {kmutex_unlock(&addin_mutex);kmutex_unlock(&c->mutex);}
}
int ata_addin_wait(struct ata_channel *c, unsigned ms)
{
    if(c->native) {task_sleep_ms(ms);return 0;}
    for(unsigned i=0;i<ms;i++) if(c->ops->delay_us(c->port_ctx,1000)) return -FS_EIO;
    return 0;
}
const char *ata_channel_owner(unsigned i) { return i<ATA_CHANNELS ? owners[i] : "ata?"; }
bool ata_setup_install_allowed(const struct ata_device *d)
{
    if(d && d->channel->sata)return d->raid_checked && !d->raid_member &&
        !d->channel->stopped && !d->channel->quiescing && blkdev_durable((struct blkdev *)&d->block);
    return d && !ata_addin_match(d->channel->pci) && !d->raid_member && !d->block.quarantined;
}
static unsigned mmio_port(struct ata_channel *c, unsigned p)
{
    static const uint8_t offsets[]={0,5,10,15,16,21,26,31};
    return p>=c->base && p<c->base+8u ? c->base+offsets[p-c->base] : p;
}
void proc_launch_dma_read(uint32_t bytes, uint64_t ms, bool bounce);
#pragma weak proc_launch_dma_read

static uint8_t native_in8(void *ctx, uint16_t p) {
    struct ata_channel *c=ctx;
    if(c && c->mmio_phys && !c->mmio && p!=0xcfc) return 0xff;
    return c && c->mmio && p!=0xcfc ? c->mmio[mmio_port(c,p)] : inb(p);
}
static void native_out8(void *ctx, uint16_t p, uint8_t v) {
    struct ata_channel *c=ctx;
    if(c && c->mmio_phys && !c->mmio && p!=0xcfc) return;
    /* Flush posted task-file writes with Alternate Status. Reading back
     * the Command address would read Status and acknowledge INTRQ. */
    if(c && c->mmio && p!=0xcfc) {c->mmio[mmio_port(c,p)]=v;(void)c->mmio[c->control];}
    else outb(p,v);
}
static uint16_t native_in16(void *ctx, uint16_t p)
{
    struct ata_channel *c=ctx;
    if(c && c->mmio_phys && !c->mmio && p!=0xcfc) return 0xffff;
    if(c && c->mmio && p!=0xcfc) return *(volatile uint16_t *)(c->mmio+mmio_port(c,p));
    uint16_t v;
    __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(p));
    return v;
}
static void native_out16(void *ctx, uint16_t p, uint16_t v)
{
    struct ata_channel *c=ctx;
    if(c && c->mmio_phys && !c->mmio && p!=0xcfc) return;
    if(c && c->mmio && p!=0xcfc) {*(volatile uint16_t *)(c->mmio+mmio_port(c,p))=v;return;}
    __asm__ volatile("outw %0, %1" :: "a"(v), "Nd"(p));
}
static uint64_t native_now(void *ctx) { (void)ctx; return deadline_after_ms(0); }
static void native_insw(void *ctx, uint16_t port, void *buffer, uint32_t words)
{
    struct ata_channel *c=ctx;
    if(c && c->mmio_phys && !c->mmio) return;
    if(c && c->mmio) {uint8_t *b=buffer;while(words--) {fs_wr16(b,native_in16(ctx,port));b+=2;}return;}
    __asm__ volatile("cld; rep insw" : "+D"(buffer), "+c"(words) : "d"(port) : "memory");
}
static void native_outsw(void *ctx, uint16_t port, const void *buffer, uint32_t words)
{
    struct ata_channel *c=ctx;
    if(c && c->mmio_phys && !c->mmio) return;
    if(c && c->mmio) {const uint8_t *b=buffer;while(words--) {native_out16(ctx,port,fs_rd16(b));b+=2;}return;}
    __asm__ volatile("cld; rep outsw" : "+S"(buffer), "+c"(words) : "d"(port) : "memory");
}
static uint64_t native_deadline(void *ctx, uint64_t d) { (void)ctx; return d; }
static int native_delay(void *ctx, uint32_t us) { (void)ctx; return udelay(us); }
static const struct ata_port_ops native_ops = {
    native_in8, native_out8, native_in16, native_out16, native_now, native_deadline, native_delay,
    native_insw, native_outsw,
};

static uint8_t reg_read(struct ata_channel *c, unsigned r)
{
    return c->ops->in8(c->port_ctx, (uint16_t)(c->base + r));
}
static void reg_write(struct ata_channel *c, unsigned r, uint8_t v)
{
    if (r == 6) c->selected_shadow = v;
    c->ops->out8(c->port_ctx, (uint16_t)(c->base + r), v);
}
static uint8_t alternate(struct ata_channel *c)
{
    return c->ops->in8(c->port_ctx, c->control);
}
static void device_control(struct ata_channel *c, uint8_t v)
{
    bool changed = c->control_shadow != v;
    bool reset = (c->control_shadow | v) & ATA_SRST;
    c->control_shadow = v;
    c->ops->out8(c->port_ctx, c->control, v);
    /* pata_via.c via_tf_load: changing IEN may reset Device/Head.
     * SRST has its own selection protocol; don't restore across reset. */
    if (changed && c->chipset.family == ATA_CHIP_VIA && !reset && !c->stopped && !c->quiescing)
        c->ops->out8(c->port_ctx, (uint16_t)(c->base + 6), c->selected_shadow);
}
static uint64_t now(struct ata_channel *c) { return c->ops->now_ms(c->port_ctx); }
/* f1-92: why a command boundary expired, for the fault/quarantine records. */
enum { ATA_EXPIRY_NONE, ATA_EXPIRY_DEADLINE, ATA_EXPIRY_CHECK, ATA_EXPIRY_NO_BM_IRQ };
#define ATA_DMA_IRQ_GRACE_MS 10u
/* Device deadline only. ATA-6 has no way to withdraw an issued command short
 * of a reset (9.x protocols end only in the device's idle states), so a
 * caller's cancellation or request budget (f3-49b request seam) must not end
 * an issued command: that turned cancelled prefetch/DOS reads into DMA and
 * channel quarantines on the T23 (f1-92). Interruption is honoured only
 * before a command is issued (ata_transfer). The hardware check keeps its
 * own explicit I/O cut-off. */
static bool expired(struct ata_channel *c, uint64_t d) {
    if (hardware_check_io_cancelled && hardware_check_io_cancelled()) { c->expiry = ATA_EXPIRY_CHECK; return true; }
    if (now(c) - d < (1ull << 63)) { c->expiry = ATA_EXPIRY_DEADLINE; return true; }
    return false;
}
static bool request_interrupted(void) { return blk_request_interrupted && blk_request_interrupted(); }
/* Bounded per-unit records: the first four, then each power of two. */
static bool record_due(uint32_t count) { return count <= 4 || !(count & (count - 1)); }
static const char *fault_cause(struct ata_device *d, uint8_t status, uint8_t bm, bool dma)
{
    struct ata_channel *c = d->channel;
    uint8_t expiry = c->expiry;
    c->expiry = ATA_EXPIRY_NONE;
    if (c->quiescing) return "quiesce";
    if (expiry == ATA_EXPIRY_CHECK) return "check_cancel";
    if (expiry == ATA_EXPIRY_NO_BM_IRQ) return "bm_no_interrupt";
    if (expiry == ATA_EXPIRY_DEADLINE) return "timeout";
    if (dma && !d->issued) return "dma_prepare";
    if (status == 0xff || (!status && !d->atapi)) return "no_device"; /* 00h is a valid packet end */
    if (status & (ATA_ERR | ATA_DF)) return "device_error";
    if (dma && (bm & ATA_BM_ERROR)) return "bm_error";
    if (dma && !c->dma.started) return "dma_not_started";
    if (dma && (bm & ATA_BM_ACTIVE)) return "bm_active";
    if (dma && !(bm & ATA_BM_IRQ)) return "bm_no_interrupt";
    return "protocol";
}
static int pace(struct ata_channel *c)
{
    /* 9.5/9.6: >=400 ns after Command, >=one PIO cycle after a data
     * block. udelay has microsecond granularity: round UP to 1 us.
     * IDENTIFY and port backends without string I/O retain their
     * original individual-word pacing; ATAPI data phases use bursts
     * (fx-hlis5, packet_raw) like ATA data blocks (transfer_block).
     * Chipset DIOR-/DIOW-/IORDY timing remains firmware configured. */
    return c->ops->delay_us(c->port_ctx, 1);
}

static void channel_init(struct ata_channel *c, unsigned index, const struct ata_port_ops *ops, void *ctx);
int ata_channel_setup(struct ata_channel *c, unsigned index, const struct ata_port_ops *ops, void *ctx)
{
    if (!c || index >= ATA_CHANNELS || !ops || !ops->in8 || !ops->out8 || !ops->in16 ||
        !ops->out16 || !ops->now_ms || !ops->deadline_ticks || !ops->delay_us)
        return -FS_EINVAL;
    for(unsigned i=0;i<ATA_CHANNELS;i++)
        if(c==&channels[i] && (c->native || c->discovered || c->stopped)) return -FS_EQUARANTINED;
    channel_init(c, index, ops, ctx);
    return 0;
}
static void channel_init(struct ata_channel *c, unsigned index, const struct ata_port_ops *ops, void *ctx)
{
    if(!addin_mutex_ready) {kmutex_init(&addin_mutex);addin_mutex_ready=true;}
    memset(c, 0, sizeof(*c));
    c->ops = ops;
    c->index = index;
    c->selected_shadow = 0xa0;
    c->port_ctx = ctx;
    c->base = index ? 0x170 : 0x1f0;
    c->control = index ? 0x376 : 0x3f6;
    c->irq = index ? 15 : 14;
    c->dma.claim = -1;
    c->addin_claim = -1;
    c->peer_claims[0]=c->peer_claims[1]=-1;
    c->control_shadow = ATA_NIEN;   /* ATA-6: all other implemented bits zero */
    kmutex_init(&c->mutex);
    blk_queue_init(&c->requests,owners[index],BLKREQ_COMMAND_BYTES);
    kwait_init(&c->wait);
    for (unsigned i = 0; i < 3; i++)
        c->claims[i] = -1;
    for (unsigned i = 0; i < ATA_DEVICES; i++) {
        c->devices[i].channel = c;
        c->devices[i].unit = i;
        c->devices[i].firmware_udma = -1;
        c->devices[i].block.ctx = &c->devices[i];
        c->devices[i].block.stats_unit = i;
        c->devices[i].block.sector_size = BLKDEV_SECTOR_SIZE;
        c->devices[i].block.queue = &c->requests;
    }
}

void ata_channel_irq(struct ata_channel *c)
{
    /* Always acknowledge the device, including an unarmed late edge. Never
     * transfer data, log, allocate, sleep or send PIC EOI here. */
    if (c->dma.armed) ata_dma_irq(c);
    uint8_t status = reg_read(c, 7);
    if (!c->active || c->stopped || c->quiescing || !c->request_generation ||
        (c->native && !registry_valid(c->claims[2], c->generations[2])))
        return;
    c->irq_status = status;
    c->irq_generation = c->request_generation;
    c->irq_sequence++;
    if (status && status != 0xff && !(status & ATA_BSY)) kwait_wake_irq(&c->wait, true);
    else kwait_wake_irq(&c->wait, false);
}

static void primary_irq(struct trap_frame *tf) { (void)tf; ata_channel_irq(&channels[0]); }
static void secondary_irq(struct trap_frame *tf) { (void)tf; ata_channel_irq(&channels[1]); }

static bool ata_pci_interrupt(unsigned irq, const char *owner)
{
    for (unsigned i = 0; i < ATA_CHANNELS; i++) {
        struct ata_channel *c = &channels[i];
        if (!c->native_irq || c->irq != irq || strncmp(owner, owners[i], 5) || !c->dma.ops) continue;
        uint8_t s = c->dma.ops->in8(c->dma.ctx, (uint16_t)(c->dma.base + 2));
        if (!ata_addin_irq_pending(c)) return false;
        bool armed = c->dma.armed;
        ata_channel_irq(c);
        if (!armed) c->dma.ops->out8(c->dma.ctx, (uint16_t)(c->dma.base + 2), (s & 0x60) | ATA_BM_IRQ);
        return true;
    }
    return false;
}

static int failure(struct ata_device *d, uint64_t start, uint8_t status);
static int contain(struct ata_device *d, uint64_t start, uint8_t status, const char *cause);
/* fx-ataerr: libata's EH (ata_eh.h) owns a failed command while c->eh_mode
 * is set, for the causes it classifies per request (libata-eh.c
 * ata_eh_link_autopsy): a timeout (also the f1-92 missing BM Interrupt
 * grace), a device error (ERR/DF, ata_eh_analyze_tf decides), a bus-master
 * error (AC_ERR_HOST_BUS, ata_bmdma_port_intr), a DMA set-up that never
 * issued (AC_ERR_SYSTEM, ata_qc_issue sys_err) and any other protocol end
 * (AC_ERR_HSM, ata_sff_hsm_move). Quiesce/power fences, the hardware
 * check's cut-off and explicit controller faults keep the containment. */
static bool eh_owns(struct ata_channel *c, const char *cause, uint32_t *mask)
{
    if (!c->eh_mode || c->stopped || c->quiescing || !cause) return false;
    static const struct { const char *cause; uint32_t mask; } map[] = {
        { "timeout", ATA_AC_TIMEOUT }, { "bm_no_interrupt", ATA_AC_TIMEOUT },
        { "device_error", 0 }, { "bm_error", ATA_AC_HOST_BUS }, { "dma_prepare", ATA_AC_SYSTEM },
        { "no_device", ATA_AC_HSM }, { "dma_not_started", ATA_AC_HSM }, { "bm_active", ATA_AC_HSM },
        { "protocol", ATA_AC_HSM },
    };
    for (unsigned i = 0; i < ARRAY_SIZE(map); i++)
        if (!strncmp(cause, map[i].cause, 32)) { *mask = map[i].mask; return true; }
    return false;
}
/* libata-core.c ata_tf_read_block of the result taskfile (libata-sff.c
 * ata_sff_tf_read: HOB through Device Control for LBA48, written directly so
 * the VIA Device/Head rewrite of device_control cannot clear HOB). After a
 * failed READ/WRITE/FLUSH the LBA registers name the first sector in error
 * (ATA/ATAPI-6 T13/1410D r3a "Error outputs": 8.12.6 FLUSH CACHE, 8.25.6 READ
 * DMA, 8.34.6 READ SECTOR(S), 8.55.6 WRITE DMA, 8.62.6 WRITE SECTOR(S); the
 * EXT forms read LBA 47:24 with HOB set). */
static uint64_t eh_result_lba(struct ata_device *d)
{
    struct ata_channel *c = d->channel;
    uint64_t lba = reg_read(c, 3) | (uint64_t)reg_read(c, 4) << 8 | (uint64_t)reg_read(c, 5) << 16;
    if (d->lba48) {
        c->ops->out8(c->port_ctx, c->control, (uint8_t)(c->control_shadow | 0x80));
        lba |= (uint64_t)reg_read(c, 3) << 24 | (uint64_t)reg_read(c, 4) << 32 | (uint64_t)reg_read(c, 5) << 40;
        c->ops->out8(c->port_ctx, c->control, c->control_shadow);
    } else lba |= (uint64_t)(reg_read(c, 6) & 15) << 24;
    return lba;
}
/* Record the failed command as libata's completion leaves it for EH (err_mask
 * and the result taskfile) and freeze the port (libata-sff.c ata_sff_freeze:
 * nIEN, then a Status read retires a pending INTRQ). A timeout or HSM
 * violation freezes; the first failure of a command is the one analysed. */
static int eh_record(struct ata_device *d, uint32_t mask, uint8_t status, const char *cause)
{
    struct ata_channel *c = d->channel;
    struct ata_eh_qc *qc = &c->eh_qc;
    bool valid = status != 0xff && !(status & ATA_BSY);
    d->error = valid ? reg_read(c, 1) : 0;
    d->status = status;
    if (!c->eh_failed) {
        c->eh_failed = true; c->eh_dev = d; c->eh_cause = cause;
        qc->err_mask |= mask; qc->status = status; qc->error = d->error;
        qc->frozen = (mask & (ATA_AC_TIMEOUT | ATA_AC_HSM)) != 0;
        qc->lba_valid = valid && (status & (ATA_ERR | ATA_DF)) && !d->atapi;
        qc->lba = qc->lba_valid ? eh_result_lba(d) : 0;
    }
    d->eh_stale = true;
    device_control(c, c->control_shadow | ATA_NIEN);
    (void)reg_read(c, 7);
    return -FS_EIO;
}
static int dma_failure(struct ata_device *d, uint64_t start, uint8_t status)
{
    struct ata_channel *c = d->channel;
    bool unstarted = c->dma.armed && d->issued && !c->dma.started && !(status & ATA_ERR);
    uint8_t bm = c->dma.irq_status | c->dma.ops->in8(c->dma.ctx, c->dma.base + 2);
    const char *cause = fault_cause(d, status, bm, true);
    bool idle = ata_dma_stop(c);
    if (!idle) ata_dma_revoke(c);
    c->dma.armed = false;
    uint32_t mask;
    if (idle && !d->dma_configuring && !c->chipset.timing_unlatched && eh_owns(c, cause, &mask)) {
        /* libata-sff.c ata_bmdma_error_handler: the engine is stopped first;
         * "BMDMA controllers indicate host bus error by setting DMA_ERR bit
         * and timing out": such a timeout is a host bus error, not frozen. */
        if ((mask & ATA_AC_TIMEOUT) && (bm & ATA_BM_ERROR)) mask = ATA_AC_HOST_BUS;
        d->dma_errors++;
        d->elapsed_ms = now(c) - start;
        if (record_due(d->dma_errors > UINT32_MAX ? UINT32_MAX : (uint32_t)d->dma_errors))
            klog("[ata%u] dma error unit=%u mode=%s%u generation=%u command=%02x issued=%u bm=%02x status=%02x elapsed_ms=%llu cause=%s count=%llu",
                 c->index, d->unit, d->mwdma ? "mwdma" : "udma", d->udma_mode, d->generation, d->command, d->issued, bm, status, d->elapsed_ms, cause, d->dma_errors);
        return eh_record(d, mask, status, cause);
    }
    d->dma_enabled = false; d->dma_quarantined = true; d->dma_configuring = false;
    d->dma_errors++;
    d->status = status; d->error = reg_read(c, 1); d->elapsed_ms = now(c) - start;
    uint8_t ending = alternate(c);
    /* fx-dosvideo: DRDY is not part of the PACKET completion (SFF-8020i
     * 5.2, see packet_raw); a packet unit is idle with BSY/DRQ/DF clear. */
    bool fallback = idle && !unstarted && !c->quiescing && (d->atapi || (ending & ATA_DRDY)) && ending != 0xff &&
                    !(ending & (ATA_BSY | ATA_DRQ | ATA_DF));
    klog("[ata%u] dma quarantine unit=%u mode=%s%u generation=%u command=%02x issued=%u bm=%02x status=%02x error=%02x elapsed_ms=%llu fallback=%s cause=%s",
         c->index, d->unit, d->mwdma ? "mwdma" : "udma", d->udma_mode, d->generation, d->command, d->issued, bm,
         status, d->error, d->elapsed_ms, fallback ? "pio" : "blocked", cause);
    if (fallback) klog("[ata%u] dma fallback unit=%u generation=%u command=%02x bm=%02x status=%02x mode=pio",
         c->index, d->unit, d->generation, d->command, bm, ending);
    if (fallback && c->chipset.timing_unlatched) {
        /* Host PIO timing was prepared before UDMA, as in ata_do_set_mode.
         * Keep that plan for resume; never replay the failed DMA enable. */
        c->dma.started = false; /* ata_dma_stop above proved the engine idle. */
        d->power_timing = d->pio_timing;
        d->power_timing_valid = d->pio_timing.count != 0;
        d->eh.xfer.dma = false; d->eh.xfer.udma_mask = 0; d->eh.xfer.mwdma_mask = 0;
        d->packet_dma_reason = "dma_failed_after_unlatched_timing";
        klog("[ata%u] dma fallback unit=%u mode=pio%u reason=dma_failed_after_unlatched_timing cause=%s",
             c->index, d->unit, d->pio_mode, cause);
    }
    /* The failed DMA command itself is never resumed. With both engines
     * proven idle, ata_transfer repeats the same request once through PIO
     * (f1-92) before any error reaches the volume. Busy/DRQ/DF or missing
     * devices retain the old whole-channel quarantine and pinned memory. */
    if (!fallback) return contain(d, start, ending, cause);
    return -FS_EIO;
}
static int failure(struct ata_device *d, uint64_t start, uint8_t status)
{
    struct ata_channel *c = d->channel;
    if (c->dma.armed || d->dma_configuring) return dma_failure(d, start, status);
    const char *explicit = c->fault_cause;
    const char *cause = explicit ? explicit : fault_cause(d, status, 0, false);
    c->fault_cause = 0;
    uint32_t mask;
    if (!explicit && eh_owns(c, cause, &mask)) {
        d->elapsed_ms = now(c) - start;
        return eh_record(d, mask, status, cause);
    }
    return contain(d, start, status, cause);
}
/* The channel containment: what libata's EH gives up on (a reset that never
 * succeeds, ata_eh_recover "reset failed, giving up"), a bus master that
 * cannot be proven stopped, and every failure outside EH (discovery, power
 * and unsafe controller programming), as before fx-ataerr. */
static int contain(struct ata_device *d, uint64_t start, uint8_t status, const char *cause)
{
    struct ata_channel *c = d->channel;
    c->fault_cause = 0;
    c->eh_mode = false;
    d->status = status;
    d->error = reg_read(c, 1);       /* diagnostic only while BSY is set */
    d->elapsed_ms = now(c) - start;
    /* f1-acceptance/storage ownership quarantines the entire controller
     * after an issued failure, including IDENTIFY/FLUSH. This also covers
     * stuck BSY: never select/reset a sibling on an uncertain channel. */
    c->stopped = true;
    for (unsigned i = 0; i < ATA_DEVICES; i++)
        c->devices[i].block.quarantined = true;
    if(c->native && ata_addin_match(c->pci)) for(unsigned j=0;j<ATA_CHANNELS;j++) {
        struct ata_channel *peer=&channels[j];
        if(peer!=c && peer->pci==c->pci) {
            peer->stopped=true;
            for(unsigned u=0;u<ATA_DEVICES;u++) peer->devices[u].block.quarantined=true;
        }
    }
    device_control(c, c->control_shadow | ATA_NIEN);
    if (c->native) {
        if (!c->native_irq) pic_mask(c->irq);
        for (unsigned i = 0; i < 3; i++)
            if (c->claims[i] >= 0)
                registry_quarantine(c->claims[i], c->generations[i]);
        if (c->dma.claim >= 0) registry_quarantine(c->dma.claim, c->dma.generation);
        if (c->addin_claim >= 0) registry_quarantine(c->addin_claim, c->addin_generation);
        for(unsigned i=0;i<2;i++) if(c->peer_claims[i]>=0) registry_quarantine(c->peer_claims[i],c->peer_generations[i]);
        klog("[ata%u] fault unit=%u command=%02x issued=%u status=%02x error=%02x elapsed_ms=%llu cause=%s",
             c->index, d->unit, d->command, d->issued, d->status, d->error, d->elapsed_ms, cause);
    }
    return -FS_EIO;
}

static uint32_t read_signature(struct ata_channel *c)
{
    uint32_t value = reg_read(c, 2);
    value |= (uint32_t)reg_read(c, 3) << 8;
    value |= (uint32_t)reg_read(c, 4) << 16;
    return value | (uint32_t)reg_read(c, 5) << 24;
}
static bool packet_signature(uint32_t value)
{
    /* libata ata_dev_classify: some PACKET units only publish Mid/High. */
    return (value >> 16) == 0xeb14;
}
static void log_signature(struct ata_device *d, uint8_t status, uint32_t value)
{
    klog("[ata%u] unit=%u status=%02x signature=%02x%02x%02x%02x",
         d->channel->index, d->unit, status, value & 255,
         (value >> 8) & 255, (value >> 16) & 255, value >> 24);
}

/* ATA-6 8.15.5.2, 9.12 / QEMU cmd_identify: EC on a PACKET unit restores its
 * signature and aborts. This is classification, never a failed I/O retry.
 * Call only for IDENTIFY, after checking the deadline and clearing BSY. */
static bool packet_identify_abort(struct ata_device *d, uint8_t s)
{
    struct ata_channel *c = d->channel;
    if (!(s & ATA_ERR) || (s & (ATA_BSY | ATA_DRQ | ATA_DF)) || reg_read(c, 1) != 0x04)
        return false;
    uint32_t value = read_signature(c);
    log_signature(d, s, value);
    return packet_signature(value);
}
/* G11: a non-data command the device rejects (ATA-6 6.2: ERR with only ABRT
 * in the Error register, not BSY/DRQ/DF) is a refusal of that command, never
 * a channel fault. Only for optional power-management commands. */
#define ATA_CLASSIFY_PACKET 1
#define ATA_CLASSIFY_ABORT 2
static bool command_abort(struct ata_device *d, uint8_t s)
{
    return (s & ATA_ERR) && !(s & (ATA_BSY | ATA_DRQ | ATA_DF)) && reg_read(d->channel, 1) == 0x04;
}
/* A refused (or packet-aborted) command still ended with ERR in Status,
 * which persists until the next command is written: the next selection must
 * wait only for BSY and DRQ, as after a failed command (libata
 * ata_dev_select). Without this the first command after an aborted IDLE (E3h,
 * VirtualBox 7.2) failed its selection on the old ERR, went through EH as
 * "command=e3 device_error" and was recorded as a write fault, so FAT[1]
 * got the hard-error bit and the next start ran ScanDisk (shakedown
 * 2026-12-23). */
static int refused(struct ata_device *d)
{
    d->eh_stale = true;
    return 1;
}

/* Poll only bounded status transitions at reset/selection or within a
 * data phase. BSY makes every other status bit invalid (7.15). Sleep after
 * short sampling so a stuck device cannot monopolize this UP kernel. */
static int poll_status_result(struct ata_device *d, uint64_t start, uint64_t deadline,
                              uint8_t required, uint8_t forbidden, int classify)
{
    struct ata_channel *c = d->channel;
    for (unsigned samples = 0;; samples++) {
        uint8_t s = alternate(c);
        d->status = s;
        if (c->stopped || c->quiescing || expired(c, deadline))
            return failure(d, start, s);
        if (!(s & ATA_BSY)) {
            if (classify == ATA_CLASSIFY_PACKET && packet_identify_abort(d, s)) return refused(d);
            if (classify == ATA_CLASSIFY_ABORT && command_abort(d, s)) return refused(d);
            if (!s || s == 0xff || (s & (ATA_ERR | ATA_DF)))
                return failure(d, start, s);
            if ((s & required) == required && !(s & forbidden))
                return 0;
        }
        if (pace(c))
            return failure(d, start, s);
        if ((samples & 31) == 31)
            task_sleep_ms(1);
    }
}
static int poll_status(struct ata_device *d, uint64_t start, uint64_t deadline,
                       uint8_t required, uint8_t forbidden)
{
    return poll_status_result(d, start, deadline, required, forbidden, false);
}

struct irq_wait { struct ata_channel *channel; uint32_t sequence; gen_t generation; };
static bool irq_ready(void *arg)
{
    struct irq_wait *w = arg;
    /* f1-92: no request-interruption term. An issued command waits for its
     * device interrupt or its own device deadline, never for a caller. */
    return w->channel->stopped || w->channel->quiescing ||
        (w->channel->irq_sequence != w->sequence && w->channel->irq_generation == w->generation);
}

static int wait_irq_until(struct ata_device *d, uint32_t *sequence, uint64_t start,
                          uint64_t deadline, int classify, uint8_t timeout_cause)
{
    uint64_t check = hardware_check_io_deadline ? hardware_check_io_deadline() : 0;
    if (check && check < deadline) deadline = check;
    struct ata_channel *c = d->channel;
    struct irq_wait w = { c, *sequence, c->request_generation };
    if (expired(c, deadline) || !kwait_wait_until(&c->wait, irq_ready, &w,
                                                c->ops->deadline_ticks(c->port_ctx, deadline))) {
        if (c->expiry != ATA_EXPIRY_CHECK) c->expiry = timeout_cause;
        return failure(d, start, alternate(c));
    }
    uint32_t f = irq_save();
    uint8_t s = c->irq_status;
    *sequence = c->irq_sequence;
    irq_restore(f);
    d->status = s;
    if (c->stopped || c->quiescing || expired(c, deadline)) {
        if (c->expiry == ATA_EXPIRY_DEADLINE) c->expiry = timeout_cause;
        return failure(d, start, s);
    }
    if (classify == ATA_CLASSIFY_PACKET && packet_identify_abort(d, s)) return refused(d);
    if (classify == ATA_CLASSIFY_ABORT && !(s & ATA_BSY) && command_abort(d, s)) return refused(d);
    if (!(s & ATA_BSY) && (s & (ATA_ERR | ATA_DF)))
        return failure(d, start, s);
    return 0;
}
static int wait_irq_result(struct ata_device *d, uint32_t *sequence, uint64_t start,
                           uint64_t deadline, int classify)
{
    return wait_irq_until(d, sequence, start, deadline, classify, ATA_EXPIRY_DEADLINE);
}
static int wait_irq(struct ata_device *d, uint32_t *sequence, uint64_t start, uint64_t deadline)
{
    return wait_irq_result(d, sequence, start, deadline, false);
}
/* f1-92: an interrupt edge that was not the awaited event (early, stale or a
 * late edge of an earlier command). Thread context only; bounded records. */
static void early_irq(struct ata_device *d, const char *phase, uint8_t status, uint8_t bm)
{
    struct ata_channel *c = d->channel;
    if (d->early_irqs != UINT32_MAX) d->early_irqs++;
    if (record_due(d->early_irqs))
        klog("[ata%u] early_irq unit=%u phase=%s command=%02x generation=%u status=%02x bm=%02x count=%u",
             c->index, d->unit, phase, d->command, d->generation, status, bm, d->early_irqs);
}

static int select_device(struct ata_device *d, uint64_t start, uint64_t deadline, uint8_t head)
{
    struct ata_channel *c = d->channel;
    /* The previous selection may be an absent slave or skipped ATAPI.
     * Its non-BSY status is not the requested ATA device's ending status. */
    for (;;) {
        uint8_t s = alternate(c);
        if (s == 0xff || !(s & (ATA_BSY | ATA_DRQ)))
            break;
        if (expired(c, deadline))
            return failure(d, start, s);
        task_sleep_ms(1);
    }
    reg_write(c, 6, (uint8_t)(0xa0 | d->unit << 4 | head));
    if (pace(c))
        return failure(d, start, alternate(c));
    /* ERR from a completed failed DMA command persists until the next
     * command. It is not the next PIO command's ending status. fx-ataerr:
     * the same after any failed command (libata ata_dev_select waits only
     * for BSY and DRQ before the next command). */
    if (d->dma_quarantined || d->eh_stale) {
        uint8_t s = alternate(c);
        if ((s & ATA_DRDY) && !(s & (ATA_BSY | ATA_DRQ | ATA_DF)) && s != 0xff) return 0;
    }
    return poll_status(d, start, deadline, ATA_DRDY, ATA_DRQ);
}

static int issue(struct ata_device *d, uint8_t command, uint64_t start, uint32_t *sequence)
{
    struct ata_channel *c = d->channel;
    /* Drain any old source before publishing a fresh generation. The IRQ
     * condition remains latched even if the edge precedes wait enqueue. */
    reg_read(c, 7);
    if (c->native_irq && !c->dma.armed && c->dma.ops) {
        uint8_t bm = c->dma.ops->in8(c->dma.ctx, (uint16_t)(c->dma.base + 2));
        c->dma.ops->out8(c->dma.ctx, (uint16_t)(c->dma.base + 2), (bm & 0x60) | ATA_BM_IRQ);
    }
    gen_t generation = gen_alloc();
    if (!generation)
        return failure(d, start, alternate(c));
    uint32_t f = irq_save();
    c->active = d;
    c->request_generation = generation;
    d->generation = generation;
    *sequence = c->irq_sequence;
    d->command = command;
    d->issued = true;
    d->eh_stale = false;
    d->commands++;
    c->commands++;
    reg_write(c, 7, command);
    irq_restore(f);
    if (pace(c))
        return failure(d, start, alternate(c));
    return 0;
}

static void disarm(struct ata_channel *c)
{
    uint32_t f = irq_save();
    c->active = 0;
    c->dma.armed = false;
    c->request_generation = 0;
    irq_restore(f);
    /* ATA-6 7.8.6: nIEN gates the device INTRQ. The registered PIC line
     * stays open between requests; late edges only acknowledge Status. */
    device_control(c, c->control_shadow | ATA_NIEN);
}

static int data_block(struct ata_device *d, uint8_t *buf, bool write, uint64_t start, uint64_t deadline)
{
    struct ata_channel *c = d->channel;
    for (unsigned i = 0; i < 256; i++) {
        if (expired(c, deadline))
            return failure(d, start, alternate(c));
        if (write)
            c->ops->out16(c->port_ctx, c->base, fs_rd16(buf + i * 2));
        else
            fs_wr16(buf + i * 2, c->ops->in16(c->port_ctx, c->base));
        if (pace(c))
            return failure(d, start, alternate(c));
    }
    return 0;
}

static int ata_flush(struct blkdev *b);
static int ata_read(struct blkdev *b, uint64_t lba, uint32_t n, void *buf);
static int ata_write(struct blkdev *b, uint64_t lba, uint32_t n, const void *buf);

/* ATAPI accepts a non-busy selection without ATA's DRDY requirement. */
static int packet_select(struct ata_device *d, uint64_t start, uint64_t deadline)
{
    struct ata_channel *c = d->channel;
    while (alternate(c) & (ATA_BSY | ATA_DRQ)) {
        if (expired(c, deadline)) return failure(d, start, alternate(c));
        task_sleep_ms(1);
    }
    reg_write(c, 6, (uint8_t)(0xa0 | d->unit << 4));
    if (pace(c)) return failure(d, start, alternate(c));
    while (alternate(c) & ATA_BSY) {
        if (expired(c, deadline)) return failure(d, start, alternate(c));
        task_sleep_ms(1);
    }
    return 0;
}
static void media_changed(struct ata_device *d, enum atapi_media state)
{
    if (d->block.media_generation == UINT32_MAX) {
        /* Generations are never recycled: the unit is retired (not an EH
         * case, so contained even inside an EH-owned command). */
        (void)contain(d, now(d->channel), alternate(d->channel), "media_generation");
        return;
    }
    ++d->block.media_generation;
    d->block.capacity = 0;
    d->media = state;
    d->toc.valid = false; d->audio_only = false; d->cd_playing = false;
}
/* fx-safedisc round 2 (F2): data a pass-through drive sends beyond the
 * caller's buffer is read from the data register and discarded, as Linux
 * appends its ATAPI_MAX_DRAIN buffer to passthrough data-in requests
 * (libata-scsi.c ata_scsi_dev_config, ata_scsi_dma_need_drain: "ATAPI
 * commands which transfer variable length data to host might overflow due
 * to application error or hardware bug"). The drain is bounded by the
 * packet's own transfer (atapi_passthrough_transfer). */
static int packet_discard(struct ata_device *d, uint32_t words, uint64_t start, uint64_t deadline)
{
    struct ata_channel *c = d->channel;
    uint16_t sink[64];
    while (words) {
        if (expired(c, deadline) || c->stopped || c->quiescing) return failure(d, start, alternate(c));
        uint32_t take = words < 64 ? words : 64;
        if (c->ops->insw) c->ops->insw(c->port_ctx, c->base, sink, take);
        else for (uint32_t i = 0; i < take; i++) {
            (void)c->ops->in16(c->port_ctx, c->base);
            if (pace(c)) return failure(d, start, alternate(c));
        }
        words -= take;
    }
    return 0;
}
/* Returns CHECK CONDITION separately so REQUEST SENSE remains under the
 * same owner mutex. No unrelated command may intervene and clear sense.
 * pass (NULL for the kernel's own packets): a MEDIA_CD_SCSI packet, whose
 * byte count limit covers its own transfer and whose excess data is
 * drained into pass->overrun. */
static int packet_raw(struct ata_device *d, const uint8_t *packet, unsigned length,
                      void *buffer, uint32_t capacity, uint32_t *done, uint32_t limit,
                      struct atapi_passthrough *pass)
{
    struct ata_channel *c = d->channel;
    uint64_t start = now(c), deadline = start + limit;
    uint32_t sequence;
    *done = 0;
    if (pass) pass->overrun = 0;
    if (c->stopped || c->quiescing || d->block.quarantined) return -FS_EQUARANTINED;
    device_control(c, c->control_shadow | ATA_NIEN);
    d->issued = false;
    int e = packet_select(d, start, deadline);
    if (e) return e;
    reg_write(c, 1, 0); /* PIO, no overlap */
    reg_write(c, 2, 0); reg_write(c, 3, 0);
    uint32_t want = capacity + (pass ? pass->drain : 0);
    uint32_t phase_limit = want ? (want > 0xfffe ? 0xfffe : (want + 1) & ~1u) : 2048;
    reg_write(c, 4, (uint8_t)phase_limit); reg_write(c, 5, (uint8_t)(phase_limit >> 8));
    e = issue(d, 0xa0, start, &sequence);
    bool sent = false, odd = false;
    unsigned phases = 0;
    while (!e) {
        uint8_t status = alternate(c);
        d->status = status;
        /* SFF-8020i 5.2: DRDY is not required for PACKET. A zero
         * completion status is valid when CoD/I/O report completion. */
        if (expired(c, deadline) || c->stopped || c->quiescing || status == 0xff || (status & ATA_DF)) {
            e = failure(d, start, status); break;
        }
        if (status & ATA_BSY) { task_sleep_ms(1); continue; }
        uint8_t reason = reg_read(c, 2) & 7;
        if (status & ATA_ERR) {
            if ((status & ATA_DRQ) || reason != 3 || !sent) e = failure(d, start, status);
            else { d->error = reg_read(c, 1); e = -FS_EAGAIN; }
            break;
        }
        if (!(status & ATA_DRQ)) {
            if (!sent || reason != 3) e = failure(d, start, status);
            break;
        }
        if (++phases > ATAPI_MAX_BYTES + 1) { e = failure(d, start, status); break; }
        reg_read(c, 7); /* acknowledge optional packet/data interrupt */
        if (!sent) {
            if (reason != 1) { e = failure(d, start, status); break; }
            for (unsigned i = 0; i < d->packet_bytes; i += 2) {
                uint16_t word = i < length ? packet[i] : 0;
                if (i + 1 < length) word |= (uint16_t)packet[i + 1] << 8;
                c->ops->out16(c->port_ctx, c->base, word);
                if (pace(c) || expired(c, deadline)) { e = failure(d, start, alternate(c)); break; }
            }
            sent = true; d->packet_commands++;
        } else if (pass && pass->out) {
            /* Round 4: an administrator's data-out command (ATA/ATAPI-6 9.8,
             * PIO data-out: CoD=0, IO=0, byte count from the drive). The
             * drive may take at most the caller's bytes; an odd count ends
             * the transfer, padded to a word. */
            uint32_t bytes = reg_read(c, 4) | (uint32_t)reg_read(c, 5) << 8;
            if (reason != 0 || !bytes || bytes > phase_limit || bytes > capacity - *done || odd) {
                e = failure(d, start, status); break;
            }
            const uint8_t *in = (const uint8_t *)buffer + *done;
            uint32_t even = bytes & ~1u;
            if (c->ops->outsw) {
                for (uint32_t i = 0; i < even;) {
                    if (expired(c, deadline) || c->stopped || c->quiescing) { e = failure(d, start, alternate(c)); break; }
                    uint32_t take = even - i;
                    if (take > 2048) take = 2048;
                    c->ops->outsw(c->port_ctx, c->base, in + i, take / 2);
                    i += take;
                    if (i < even) task_yield();
                }
            } else for (uint32_t i = 0; i < even; i += 2) {
                if (expired(c, deadline)) { e = failure(d, start, alternate(c)); break; }
                c->ops->out16(c->port_ctx, c->base, (uint16_t)(in[i] | (uint16_t)in[i + 1] << 8));
                if (pace(c)) { e = failure(d, start, alternate(c)); break; }
                if ((i & 127) == 126) task_yield();
            }
            if (!e && (bytes & 1)) c->ops->out16(c->port_ctx, c->base, in[bytes - 1]);
            if (e) break;
            *done += bytes; odd = !!(bytes & 1);
        } else {
            uint32_t bytes = reg_read(c, 4) | (uint32_t)reg_read(c, 5) << 8;
            uint32_t room = capacity - *done, extra = bytes > room ? bytes - room : 0;
            if (reason != 2 || !bytes || bytes > phase_limit || odd ||
                (extra && (!pass || extra > pass->drain - pass->overrun))) {
                e = failure(d, start, status); break;
            }
            /* keep: the bytes of this phase that fit; the rest (extra) is
             * drained after them. An odd keep shares its last word with the
             * first drained byte. */
            uint32_t keep = bytes - extra, total_words = (bytes + 1) / 2;
            uint8_t *out = keep ? (uint8_t *)buffer + *done : 0;
            if (c->ops->insw) {
                /* fx-hlis5: the DRQ block as string input in bursts of at most
                 * 2048 bytes, as transfer_block does for ATA since f1-39: the
                 * host controller owns PIO cycle/IORDY timing (ATA/ATAPI-6
                 * 10.2.2), software pacing follows the block, not each word
                 * (Linux ata_sff_data_xfer: ioread16_rep). One inw, one 1 us
                 * delay and a yield every 64 words made a 2048-byte READ(10)
                 * CPU-bound (storage worker 72% of a CPU while the Half-Life
                 * menu loaded, QEMU c02b6731). An odd final byte comes from
                 * one more word, as before. */
                uint32_t even = keep & ~1u;
                for (uint32_t i = 0; i < even;) {
                    if (expired(c, deadline) || c->stopped || c->quiescing) { e = failure(d, start, alternate(c)); break; }
                    uint32_t take = even - i;
                    if (take > 2048) take = 2048;
                    c->ops->insw(c->port_ctx, c->base, out + i, take / 2);
                    i += take;
                    if (i < even) task_yield();
                }
                if (!e && (keep & 1)) out[keep - 1] = (uint8_t)c->ops->in16(c->port_ctx, c->base);
            } else for (uint32_t i = 0; i < keep; i += 2) {
                if (expired(c, deadline)) { e = failure(d, start, alternate(c)); break; }
                uint16_t word = c->ops->in16(c->port_ctx, c->base);
                out[i] = (uint8_t)word;
                if (i + 1 < keep) out[i + 1] = (uint8_t)(word >> 8);
                if (pace(c)) { e = failure(d, start, alternate(c)); break; }
                if ((i & 127)==126) task_yield();
            }
            if (!e && extra) {
                e = packet_discard(d, total_words - (keep + 1) / 2, start, deadline);
                if (!e) pass->overrun += extra;
            }
            if (e) break;
            *done += keep; odd = !!(bytes & 1);
        }
        if (!e && pace(c)) e = failure(d, start, alternate(c));
        task_yield();
    }
    reg_read(c, 7);
    disarm(c);
    d->elapsed_ms = now(c) - start;
    if (d->elapsed_ms > d->max_packet_ms) d->max_packet_ms = d->elapsed_ms;
    if (!e && *done) d->block.stats.pio++;
    return e;
}
/* fx-dosvideo: ATAPI READ through the SFF-8038i/Intel bus master, as
 * Windows 98 ESDI_506.PDR does for a CD-ROM whose Device Manager "DMA" box
 * is checked (Resource Kit chapter 26, "Optimizing I/O Transfers by Using
 * Direct Memory Access") and as Linux does: libata atapi_xlat/ata_bmdma
 * (Features bit 0 DMA, bit 2 DMADIR from atapi_id_dmadir; byte count
 * registers still loaded, min(bytes, 63 KiB), because some controllers
 * snoop them), old ide-cd (DMA only for block reads, length a multiple of
 * 16 bytes) and ata_check_atapi_dma (the same modulo-16 rule).
 * ATA/ATAPI-6 8.23 PACKET (Features bit 0 DMA) and 9.8 (PACKET protocol, DMA data transfer):
 * PRDs and direction are loaded, PACKET is issued, the command packet goes
 * out by PIO at DRQ with CoD=1/IO=0, then the master is started
 * (libata atapi_send_cdb: bmdma_start after the CDB) and the command ends
 * with one INTRQ, BSY=0 DRQ=0. ERR at that end is CHECK CONDITION: the
 * master is stopped, -FS_EAGAIN returns and REQUEST SENSE follows by PIO;
 * it never quarantines DMA. Every other end is a DMA failure under the
 * f1-92 rules (dma_failure: PIO repeat once when both engines are idle). */
static bool packet_uses_dma(const struct ata_device *d, const uint8_t *p, uint32_t capacity)
{
    return d->dma_enabled && d->channel->dma.ops && capacity && !(capacity & 15) &&
        capacity <= ATA_DMA_BYTES && (p[0] == 0x28 || p[0] == 0xbe);
}
static int packet_dma_wait(struct ata_device *d, uint32_t *sequence, uint64_t start, uint64_t deadline)
{
    struct ata_channel *c = d->channel;
    uint64_t limit = deadline;
    uint8_t cause = ATA_EXPIRY_DEADLINE;
    for (;;) {
        uint64_t check = hardware_check_io_deadline ? hardware_check_io_deadline() : 0;
        if (check && check < limit) limit = check;
        struct irq_wait w = { c, *sequence, c->request_generation };
        if (expired(c, limit) || !kwait_wait_until(&c->wait, irq_ready, &w,
                                                    c->ops->deadline_ticks(c->port_ctx, limit))) {
            if (c->expiry != ATA_EXPIRY_CHECK) c->expiry = cause;
            return failure(d, start, alternate(c));
        }
        uint32_t f = irq_save();
        uint8_t bm = c->dma.irq_status, snapshot = c->irq_status;
        *sequence = c->irq_sequence;
        irq_restore(f);
        d->status = snapshot;
        if (c->stopped || c->quiescing) return failure(d, start, snapshot);
        if (bm & (ATA_BM_IRQ | ATA_BM_ERROR)) return 0;
        /* An interrupt-DRQ unit's command-packet edge, or another stray
         * edge: the master is still running (ata_dma_irq). */
        early_irq(d, "packet_dma", snapshot, bm);
        uint8_t s = alternate(c);
        if (s != 0xff && (s & (ATA_BSY | ATA_DRQ)) && !(s & (ATA_ERR | ATA_DF))) {
            limit = deadline; cause = ATA_EXPIRY_DEADLINE;
            continue;
        }
        uint64_t grace = now(c) + ATA_DMA_IRQ_GRACE_MS;
        if (grace < limit) { limit = grace; cause = ATA_EXPIRY_NO_BM_IRQ; }
    }
}
static int packet_dma(struct ata_device *d, const uint8_t *packet, unsigned length,
                      void *buffer, uint32_t capacity, uint32_t *done, uint32_t limit)
{
    struct ata_channel *c = d->channel;
    uint64_t start = now(c), deadline = start + limit;
    uint64_t first_start = !c->dma_completion_logged && g_tsc_per_ms ? ktime_cycles() : 0;
    uint32_t sequence = 0;
    *done = 0;
    if (c->stopped || c->quiescing || d->block.quarantined) return -FS_EQUARANTINED;
    device_control(c, c->control_shadow | ATA_NIEN);
    d->issued = false;
    int e = packet_select(d, start, deadline);
    if (e) return e;
    if (ata_dma_prepare(c, buffer, capacity, false)) return dma_failure(d, start, alternate(c));
    device_control(c, (uint8_t)(c->control_shadow & ~ATA_NIEN));
    reg_write(c, 1, (uint8_t)(1u | (d->packet_dmadir ? 4u : 0u)));
    reg_write(c, 2, 0); reg_write(c, 3, 0);
    uint32_t count = capacity > 63u * 1024u ? 63u * 1024u : capacity;
    reg_write(c, 4, (uint8_t)count); reg_write(c, 5, (uint8_t)(count >> 8));
    e = issue(d, 0xa0, start, &sequence);
    for (unsigned samples = 0; !e; samples++) {
        uint8_t status = alternate(c);
        d->status = status;
        if (expired(c, deadline) || c->stopped || c->quiescing || status == 0xff || (status & ATA_DF)) {
            e = failure(d, start, status); break;
        }
        if (status & ATA_BSY) {
            if (pace(c)) { e = failure(d, start, alternate(c)); break; }
            if ((samples & 31) == 31) task_sleep_ms(1);
            continue;
        }
        if ((status & ATA_ERR) || !(status & ATA_DRQ) || (reg_read(c, 2) & 7) != 1) e = failure(d, start, status);
        break;
    }
    if (!e) {
        /* An interrupt-DRQ unit (IDENTIFY PACKET word 0 bits 6:5 = 01b)
         * raised INTRQ with this packet request. Acknowledge it, clear the
         * master's Interrupt latch (write one, master idle) and take the
         * edge sequence BEFORE the packet goes out: every later edge,
         * including a CHECK CONDITION end before Start, belongs to the
         * command (the master latches it, libata ata_bmdma_port_intr). */
        uint32_t f = irq_save();
        reg_read(c, 7);
        uint8_t bm = c->dma.ops->in8(c->dma.ctx, (uint16_t)(c->dma.base + 2));
        c->dma.ops->out8(c->dma.ctx, (uint16_t)(c->dma.base + 2), (uint8_t)((bm & 0x60) | ATA_BM_IRQ));
        c->dma.irq_status = 0;
        sequence = c->irq_sequence;
        irq_restore(f);
        for (unsigned i = 0; i < d->packet_bytes && !e; i += 2) {
            uint16_t word = i < length ? packet[i] : 0;
            if (i + 1 < length) word |= (uint16_t)packet[i + 1] << 8;
            c->ops->out16(c->port_ctx, c->base, word);
            if (pace(c) || expired(c, deadline)) e = failure(d, start, alternate(c));
        }
    }
    if (!e) {
        d->packet_commands++;
        uint32_t f = irq_save();
        ata_dma_start(c);
        irq_restore(f);
        uint64_t waiting=now(c);
        e = packet_dma_wait(d, &sequence, start, deadline);
        c->packet_wait_ms+=(uint32_t)(now(c)-waiting);
    }
    bool check = false;
    uint8_t s = alternate(c), bm = c->dma.irq_status;
    if (!e) {
        bool ended = c->dma.started && (bm & ATA_BM_IRQ) && !(bm & ATA_BM_ERROR) && s != 0xff &&
                     !(s & (ATA_BSY | ATA_DRQ | ATA_DF));
        if (ended && (s & ATA_ERR)) check = true;              /* Active may remain: early end */
        else if (!ended || (bm & ATA_BM_ACTIVE)) e = dma_failure(d, start, s);
    }
    if (!ata_dma_stop(c) && !e) { check = false; e = dma_failure(d, start, s); }
    ata_dma_finish(c, buffer, false, !e && !check);
    reg_read(c, 7);
    disarm(c);
    d->elapsed_ms = now(c) - start;
    if (d->elapsed_ms > d->max_packet_ms) d->max_packet_ms = d->elapsed_ms;
    if (e) return e;
    if (check) { d->error = reg_read(c, 1); return -FS_EAGAIN; }
    *done = capacity;
    d->block.stats.dma++;
    d->packet_dma_commands++;
    d->dma_requests++; d->dma_bytes += capacity;
    if (c->dma.bounced) d->dma_bounces++;
    if (!c->dma_completion_logged) {
        c->dma_completion_logged = true;
        uint64_t us = first_start ? (ktime_cycles() - first_start) * 1000 / g_tsc_per_ms : d->elapsed_ms * 1000;
        klog("[ata%u] dma first-completion unit=%u kind=atapi opcode=%02x bytes=%u elapsed_us=%u",
             c->index, d->unit, packet[0], capacity, us > UINT32_MAX ? UINT32_MAX : (uint32_t)us);
    }
    return 0;
}
/* One packet transaction: DMA when admitted, else (and once after a DMA
 * failure that proved both engines idle, f1-92) the PIO protocol.
 * fx-safedisc round 2 (F1): a pass-through packet is never DMA. Its CDB and
 * buffer length are the caller's, independent of each other, and the
 * SFF-8038i bus master reports no residual: a short transfer would complete
 * as `capacity` bytes (stale bounce contents) or leave Active set (a DMA
 * failure and a channel reset). Linux keeps such transfers off DMA too
 * (libata-core.c atapi_check_dma: no DMA unless a multiple of 16 bytes,
 * "Quite a few ATAPI devices choke on such DMA requests"). */
static int packet_transfer(struct ata_device *d, const uint8_t *p, unsigned length,
                           void *buf, uint32_t cap, uint32_t *done, uint32_t limit,
                           struct atapi_passthrough *pass)
{
    struct ata_channel *c = d->channel;
    if (pass || !packet_uses_dma(d, p, cap)) {
        int e = packet_raw(d, p, length, buf, cap, done, limit, pass);
        if (!e && cap && (p[0] == 0x28 || p[0] == 0xbe)) d->packet_pio_commands++;
        return e;
    }
    uint64_t start = now(c);
    int e = packet_dma(d, p, length, buf, cap, done, limit);
    if (e == -FS_EIO && d->dma_quarantined && !d->dma_enabled &&
        !c->stopped && !c->quiescing && !d->block.quarantined) {
        if (d->dma_retries != UINT32_MAX) d->dma_retries++;
        gen_t failed = d->generation;
        uint64_t elapsed = now(c) - start;
        e = elapsed < limit ? packet_raw(d, p, length, buf, cap, done, (uint32_t)(limit - elapsed), 0) : -FS_EIO;
        if (!e) d->packet_pio_commands++;
        klog("[ata%u] dma retry unit=%u kind=atapi generation=%u command=a0 opcode=%02x mode=pio result=%d count=%u",
             c->index, d->unit, failed, p[0], e, d->dma_retries);
    }
    return e;
}
/* good (NULL for a passthrough packet): for the block layer's READ(10) that
 * ended in CHECK CONDITION, the blocks before the failing one now in buf
 * (fx-ataerr round 2, sr_done). */
static void packet_sense_state(struct ata_device *d, const uint8_t *p, const uint8_t *sense);
struct packet_observation { bool sense_valid; uint8_t key, asc, ascq; };
static int packet_checked(struct ata_device *d, const uint8_t *p, unsigned length,
                          void *buf, uint32_t cap, uint32_t *done, uint32_t deadline, uint32_t *good,
                          struct atapi_passthrough *pass, struct packet_observation *observation)
{
    *observation = (struct packet_observation){0};
    uint64_t start=now(d->channel), elapsed=0;
    uint32_t moved=0;
    bool dma=!pass && packet_uses_dma(d, p, cap);
    if (good) *good=0;
    /* fx-hlautorun: the other spin-up behaviour. A drive that answers a
     * medium access during spin-up with CHECK CONDITION, NOT READY, 04/01
     * "logical unit is in process of becoming ready" (instead of holding
     * BSY) has not changed its medium: the command is repeated after
     * ATAPI_BECOMING_READY_MS, within the same medium deadline, as Linux
     * scsi_io_completion_action gives NOT READY 04/01 ACTION_DELAYED_RETRY.
     * Only that sense and only medium-access packets; nothing was
     * transferred (CHECK CONDITION before data), so a repeat is the same
     * request. Other senses keep the single-shot rule below. */
    bool medium = atapi_packet_deadline_ms(p, length) == ATAPI_MEDIUM_MS;
    unsigned becoming = 0;
    int e;
    uint8_t request[12] = { 3, 0, 0, 0, 18 }, sense[18]; uint32_t n;
    for (;;) {
        e = packet_transfer(d, p, length, buf, cap, done, (uint32_t)(deadline-elapsed), pass);
        if (e != -FS_EAGAIN) {
            if (e) *done=0;
            if (becoming)
                klog("[optical] media channel=%u unit=%u stage=becoming-ready opcode=%02x retries=%u elapsed_ms=%llu result=%d",
                     d->channel->index, d->unit, p[0], becoming, (unsigned long long)(now(d->channel)-start), e);
            return e;
        }
        moved=*done;
        *done=0;
        elapsed=now(d->channel)-start;
        if (elapsed>=deadline) return failure(d,start,d->status);
        e = packet_raw(d, request, sizeof(request), sense, sizeof(sense), &n, (uint32_t)(deadline-elapsed), 0);
        if (e || n < 14 || (sense[0] & 0x7e) != 0x70 || sense[7] < 6)
            return failure(d, now(d->channel), d->status);
        elapsed=now(d->channel)-start;
        if (!medium || (sense[2] & 15) != 2 || sense[12] != 4 || sense[13] != 1 ||
            elapsed + ATAPI_BECOMING_READY_MS >= deadline) break;
        if (!becoming)
            klog("[optical] media channel=%u unit=%u stage=becoming-ready opcode=%02x generation=%u elapsed_ms=%llu",
                 d->channel->index, d->unit, p[0], d->block.media_generation, (unsigned long long)elapsed);
        becoming++;
        task_sleep_ms(ATAPI_BECOMING_READY_MS);
        elapsed=now(d->channel)-start;
        if (elapsed>=deadline) break;
    }
    if (becoming)
        klog("[optical] media channel=%u unit=%u stage=becoming-ready opcode=%02x retries=%u elapsed_ms=%llu result=%d",
             d->channel->index, d->unit, p[0], becoming, (unsigned long long)elapsed, -FS_EIO);
    /* fx-ataerr round 2: drivers/scsi/sr.c sr_done, the partial success of
     * a READ(10) that ended in MEDIUM ERROR, VOLUME OVERFLOW or ILLEGAL
     * REQUEST: the blocks before the information field's block complete.
     * PIO data is in buf already (no more than the phases moved); a bounced
     * DMA transfer's prefix is copied from the channel bounce, which the PIO
     * REQUEST SENSE did not touch. A failing block within 75 blocks of the
     * end trims the capacity, as sr does for the run-out area. sr_done is
     * the completion of sr's own block requests only (good != NULL, the
     * block layer's READ(10)); a passthrough packet gets neither. */
    if (good && p[0] == 0x28 && length >= 9 && n >= 7) {
        uint32_t lba = (uint32_t)p[2] << 24 | (uint32_t)p[3] << 16 | (uint32_t)p[4] << 8 | p[5];
        uint32_t blocks = (uint32_t)p[7] << 8 | p[8], error_block;
        bool trim;
        uint32_t ok = ata_eh_sr_good_blocks(sense, n, lba, blocks, d->block.capacity, &trim, &error_block);
        if (!dma && ok > moved / 2048) ok = moved / 2048;
        struct ata_channel *c = d->channel;
        if (ok && dma && c->dma.bounced) memcpy(buf, c->dma.bounce, (size_t)ok * 2048);
        if (good) *good = ok;
        if (trim) {
            klog("[optical] media channel=%u unit=%u stage=capacity-trim sectors=%llu error_lba=%u generation=%u",
                 c->index, d->unit, (unsigned long long)d->block.capacity, error_block, d->block.media_generation);
            d->block.capacity = error_block;
        }
    }
    /* fx-safedisc: the whole fixed-format sense for the pass-through (n is
     * at least 14 here; the drive may return fewer than 18 bytes). */
    *observation = (struct packet_observation){true, sense[2] & 15, sense[12], sense[13]};
    d->last_sense_bytes = (uint8_t)(n < ATAPI_SENSE_BYTES ? n : ATAPI_SENSE_BYTES);
    memcpy(d->last_sense, sense, d->last_sense_bytes);
    packet_sense_state(d, p, sense);
    d->elapsed_ms=now(d->channel)-start;
    if (d->elapsed_ms>d->max_packet_ms) d->max_packet_ms=d->elapsed_ms;
    return -FS_EIO; /* a failed data request is never retried */
}
/* The medium state a fixed-format sense reports (at least 14 bytes): a
 * UNIT ATTENTION is a possible medium change, NOT READY 3A no medium.
 * Called under the channel owner by packet_checked (auto-sense) and, since
 * fx-safedisc round 2 (F4), for a pass-through REQUEST SENSE, which may
 * consume a UNIT ATTENTION before the media poller's TEST UNIT READY sees
 * it (SPC-2 7.20: the device clears the sense data it returned). */
static void packet_sense_state(struct ata_device *d, const uint8_t *p, const uint8_t *sense)
{
    bool new_sense = d->sense_key != (sense[2] & 15) || d->asc != sense[12] || d->ascq != sense[13];
    d->sense_key = sense[2] & 15; d->asc = sense[12]; d->ascq = sense[13];
    if (d->sense_key == 6) media_changed(d, ATAPI_CHANGED);
    else if (d->sense_key == 2) {
        enum atapi_media m = d->asc == 0x3a ? ATAPI_NO_MEDIUM : ATAPI_NOT_READY;
        if (d->media != m) media_changed(d, m);
    }
    if (new_sense || d->sense_key == 6)
        klog("[optical] media channel=%u unit=%u stage=sense opcode=%02x key=%02x asc=%02x ascq=%02x generation=%u result=%d",
             d->channel->index, d->unit, p[0], d->sense_key, d->asc, d->ascq,
             d->block.media_generation, -FS_EIO);
}
/* The elapsed deadline of one packet, REQUEST SENSE included. Explicit
 * (non-immediate) START STOP UNIT keeps ten seconds. fx-hlautorun: a command
 * that reads the medium may first spin an idle drive up, BSY all the while
 * (MMC-3 power conditions: Idle/Standby go Active on a media access); it
 * gets ATAPI_MEDIUM_MS, as Linux sr gives every such command SR_TIMEOUT
 * (30 s). TEST UNIT READY, REQUEST SENSE, INQUIRY, MODE SENSE, PREVENT
 * ALLOW, STOP PLAY and the immediate start never wait for the spindle and
 * keep the ordinary two seconds, so the media poller stays bounded. */
uint32_t atapi_packet_deadline_ms(const uint8_t *p, unsigned length)
{
    if (!p || !length) return ATAPI_COMMAND_MS;
    switch (p[0]) {
    case 0x1b: return length < 2 || !(p[1] & 1) ? ATAPI_START_MS : ATAPI_COMMAND_MS;
    case 0x25: case 0x28: case 0x42: case 0x43: case 0x47: case 0x4b: case 0xbe: return ATAPI_MEDIUM_MS;
    /* fx-safedisc pass-through: the further medium reads and the seek;
     * round 2 (F5): SET CD SPEED, during which a drive may hold BSY while it
     * re-clocks its spindle (Linux sr gives every packet SR_TIMEOUT). */
    case 0x2b: case 0x44: case 0x51: case 0x52: case 0xa8: case 0xad: case 0xb9: case 0xbb: return ATAPI_MEDIUM_MS;
    default: return ATAPI_COMMAND_MS;
    }
}
/* fx-ataerr round 2: a packet command under libata EH, as ata_scsi_translate
 * queues every ATAPI qc: a timeout, HSM violation or bus-master error
 * freezes the port and goes through reset, revalidation and
 * atapi_eh_clear_ua (ata_eh_sff.inc) instead of the channel containment;
 * CHECK CONDITION stays per request (packet_checked fetches the sense under
 * the same owner, as atapi_eh_request_sense makes it SENSE_VALID). The
 * retry budget is the SCSI midlayer's: a block-layer READ(10) gets sr's
 * cmd->allowed (MAX_RETRIES) unless it is a read-ahead; every other packet
 * is a passthrough request (sr_ioctl/cdrom generic packets, sr_check_events'
 * TEST UNIT READY) that scsi_noretry_cmd never retries. */
static int packet_eh_run(struct ata_device *d, const uint8_t *p, unsigned length, void *buf, uint32_t cap,
                     uint32_t *done, uint32_t deadline, unsigned allowed, uint32_t *good,
                     struct atapi_passthrough *pass, struct packet_observation *observation)
{
    struct ata_channel *c = d->channel;
    for (unsigned retries = 0;;) {
        eh_begin(c, false, false);
        c->eh_qc.atapi = true;
        int e = packet_checked(d, p, length, buf, cap, done, deadline, good, pass, observation);
        if (!e || !c->eh_failed || c->stopped) { c->eh_mode = false; return e; }
        *done = 0;
        if (good) *good = 0;
        uint8_t command = d->command;
        bool retry = eh_session(d, false);
        c->eh_mode = false;
        int r = eh_retry_budget(d, &retries, retry, command, allowed);
        if (r) return r;
    }
}
#define READ_TRACE_LOG klog
#define READ_TRACE_SUMMARY(...) klog("[optical] trace-summary family=read-result dropped=%u total_dropped=%u window_tick=%u",__VA_ARGS__)
#include "../core/optical_read_trace.h"
static int packet_eh(struct ata_device *d,const uint8_t *p,unsigned length,void *buf,uint32_t cap,
                     uint32_t *done,uint32_t deadline,unsigned allowed,uint32_t *good,struct atapi_passthrough *pass,
                     uint32_t channel_ms,bool poll_busy)
{
    struct ata_channel *c=d->channel;
    uint64_t start=now(c),commands=d->packet_commands,dma=d->packet_dma_commands;
    uint32_t irq=c->irq_sequence,wait=c->packet_wait_ms;
    struct packet_observation observation;
    int e=packet_eh_run(d,p,length,buf,cap,done,deadline,allowed,good,pass,&observation);
    uint64_t elapsed=now(d->channel)-start;
    if(length>=10 && (p[0]==0x28 || p[0]==0xbe || p[0]==0xb9 || p[0]==0xa8) && elapsed+channel_ms>=250)
        read_trace_emit((uint32_t)(start+elapsed),"[optical] read-result channel=%u unit=%u opcode=%02x address=%u bytes=%u done=%u ms=%llu commands=%llu deadline_ms=%u result=%d key=%02x asc=%02x ascq=%02x sense_valid=%u start_tick=%llu end_tick=%llu channel_ms=%u poll_busy=%u polls=%u deferred=%u forced=%u dma=%u irqs=%u irq_ms=%u",
            d->channel->index,d->unit,p[0],(uint32_t)p[2]<<24|(uint32_t)p[3]<<16|(uint32_t)p[4]<<8|p[5],
            cap,*done,(unsigned long long)elapsed,(unsigned long long)(d->packet_commands-commands),deadline,e,
            observation.key,observation.asc,observation.ascq,observation.sense_valid,
            (unsigned long long)start,(unsigned long long)(start+elapsed),channel_ms,poll_busy,
            c->media_polls,c->poll_deferred,c->poll_forced,(unsigned)(d->packet_dma_commands-dma),
            c->irq_sequence-irq,c->packet_wait_ms-wait);
    return e;
}
/* fx-safedisc round 3: the pass-through commands a drive executes without
 * ending its audio play. MMC-3 r10g 5.11 (PLAY AUDIO (10)): "The following
 * commands shall be executed without disturbing the PLAY or SCAN command:
 * REQUEST SENSE, READ SUB-CHANNEL, current position, PAUSE/RESUME, INQUIRY,
 * READ CAPACITY. All other commands that may effect the termination of PLAY
 * or SCAN are implementation specific." TEST UNIT READY is the media
 * poller's own command during play. Every other pass-through command is
 * sent while the drive plays, as Windows 98's ASPI layer sends it (lead
 * decision, round 3: round 2's refusal is gone); if the drive ends the play
 * for it, the play ends, as on Windows 98. Afterwards the kernel asks the
 * drive (READ SUB-CHANNEL, current position, as atapi_cd_position) so that
 * its record of its own PLAY AUDIO MSF (MEDIA_CD_PLAY, the tray's EBUSY)
 * follows what the drive did. */
static bool passthrough_keeps_play(uint8_t opcode)
{ return opcode == 0x00 || opcode == 0x03 || opcode == 0x12 || opcode == 0x25 || opcode == 0x42; }
/* Under the channel owner: cd_playing is cleared by STOP or a READ
 * SUB-CHANNEL that no longer reports play (or held paused play); a failed
 * query keeps the record, a medium change has already cleared it. */
static void passthrough_play_refresh(struct ata_device *d)
{
    uint8_t sub[12] = { 0x42, 0, 0x40, 1, 0, 0, 0, 0, 16 }, data[16] = {0};
    uint32_t n = 0;
    if (packet_eh(d, sub, sizeof(sub), data, sizeof(data), &n, atapi_packet_deadline_ms(sub, sizeof(sub)), 0, 0, 0, 0, false)) return;
    d->cd_playing = n >= 2 && (data[1] == 0x11 || data[1] == 0x12);
}
static int packet_admit(struct ata_device *d, const uint8_t *p, unsigned length,
                 void *buf, uint32_t cap, uint32_t *done, bool check_generation, uint32_t generation,
                 unsigned allowed, uint32_t *good, struct atapi_passthrough *pass)
{
    if (!d || !d->identified || !d->atapi || !p || !length || length > d->packet_bytes ||
        !done || cap > ATAPI_MAX_BYTES || (cap && !buf)) return -FS_EINVAL;
    switch (p[0]) {
    case 0: case 3: case 0x12: case 0x25: case 0x28: case 0x43: case 0x1b: case 0x1e: break;
    /* f5-12B2 CD audio (optical_cd.c): MODE SENSE(10), READ CD, READ
     * SUB-CHANNEL, PLAY AUDIO MSF, PAUSE/RESUME, STOP PLAY/SCAN. Still
     * device-to-host only; the audio play commands carry no data. */
    case 0x5a: case 0xbe: case 0x42: case 0x47: case 0x4b: case 0x4e: break;
    /* fx-safedisc: the further read-only MMC commands of the MEDIA_CD_SCSI
     * pass-through (atapi_passthrough_allowed): SEEK(10), READ HEADER, GET
     * CONFIGURATION, GET EVENT STATUS NOTIFICATION, READ DISC/TRACK
     * INFORMATION, READ(12), READ DISC STRUCTURE, READ CD MSF, SET CD SPEED,
     * MECHANISM STATUS. Device-to-host or no data, as every case above. */
    case 0x2b: case 0x44: case 0x46: case 0x4a: case 0x51: case 0x52: case 0xa8: case 0xad:
    case 0xb9: case 0xbb: case 0xbd: break;
    /* Round 4: an administrator's pass-through sends any command (Windows
     * XP SPTI); atapi_passthrough_full has checked its direction. */
    default: if (!pass || !pass->admin) return -FS_EOPNOTSUPP;
    }
    uint32_t deadline = atapi_packet_deadline_ms(p, length);
    if (pass && pass->admin && !atapi_passthrough_allowed(p, length) && deadline < ATAPI_MEDIUM_MS)
        deadline = ATAPI_MEDIUM_MS;
    /* Round 5 (review R2-4): an administrator's SPTI TimeOutValue, as
     * Windows XP's port driver times a pass-through request by it (a long
     * BLANK, FORMAT UNIT, CLOSE TRACK/SESSION or SYNCHRONIZE CACHE without
     * Immed). Only a longer deadline is taken: a shorter one could only turn
     * a slow drive's answer into a channel reset. */
    if (pass && pass->admin && pass->timeout_ms > deadline) deadline = pass->timeout_ms;
    struct ata_channel *c = d->channel;
    uint64_t queued=now(c);
    bool poll_busy=c->polling;
    kmutex_lock(&c->mutex);
    d->last_sense_bytes = 0;
    int e;
    /* The kernel's own eject (MEDIA_CD_TRAY) waits for the end of a play;
     * an administrator's is sent, as Windows XP sends it. */
    if (p[0] == 0x1b && length > 4 && (p[4] & 3) == 2 && d->cd_playing && !(pass && pass->admin)) {
        *done = 0;
        e = -FS_EBUSY;
    } else if (check_generation && (generation != d->block.media_generation || d->media != ATAPI_READY)) {
        *done = 0;
        e = -FS_EAGAIN;
    } else {
        e = packet_eh(d, p, length, buf, cap, done, deadline, allowed, good, pass, (uint32_t)(now(c)-queued), poll_busy);
        /* fx-safedisc: CHECK CONDITION with the unit still up (not stopped or
         * quarantined by a transport failure) hands its sense to the caller. */
        if (e == -FS_EIO && pass && d->last_sense_bytes && !c->stopped && !d->block.quarantined) {
            memcpy(pass->sense, d->last_sense, d->last_sense_bytes);
            pass->sense_bytes = d->last_sense_bytes;
        }
        if (!e) {
            d->sense_key = d->asc = d->ascq = d->error = 0;
            /* Round 4: an administrator's PLAY AUDIO (10) and (12) too
             * (MMC-3 5.10, 5.11); the refresh below asks the drive. */
            if (p[0] == 0x47 || p[0] == 0x45 || p[0] == 0xa5) d->cd_playing = true;
            else if (p[0] == 0x4e) d->cd_playing = false;
            else if (p[0] == 0x42 && *done >= 2) {
                uint8_t status = ((const uint8_t *)buf)[1];
                d->cd_playing = status == 0x11 || status == 0x12;
            } else if (p[0] == 0x03 && pass && *done >= 14 && (((const uint8_t *)buf)[0] & 0x7e) == 0x70) {
                /* F4: the sense a pass-through REQUEST SENSE consumed keeps
                 * the media poller's view (atapi_passthrough reads at least
                 * the 18 fixed-format bytes for it). */
                uint8_t key = ((const uint8_t *)buf)[2] & 15;
                if (key == 6 || key == 2) packet_sense_state(d, p, buf);
            }
        }
        /* Round 3: a pass-through command may have ended the drive's play. */
        if (pass && d->cd_playing && !passthrough_keeps_play(p[0]) && !c->stopped && !d->block.quarantined)
            passthrough_play_refresh(d);
    }
    if (pass) {
        uint32_t f = irq_save();
        pass->contended = c->mutex.wait.head != 0;
        irq_restore(f);
    }
    kmutex_unlock(&c->mutex);
    return e;
}
int atapi_packet(struct ata_device *d, const uint8_t *p, unsigned length,
                 void *buf, uint32_t cap, uint32_t *done)
{ return packet_admit(d, p, length, buf, cap, done, false, 0, 0, 0, 0); }
int atapi_packet_generation(struct ata_device *d, const uint8_t *p, unsigned length,
                 void *buf, uint32_t cap, uint32_t *done, uint32_t generation)
{ return packet_admit(d, p, length, buf, cap, done, true, generation, 0, 0, 0); }
/* fx-safedisc: the opcodes MEDIA_CD_SCSI may send, a subset of the ones
 * packet_admit admits. Every one is device-to-host or carries no data (MMC-3
 * r10g chapter 5; SPC-2 for INQUIRY, REQUEST SENSE, TEST UNIT READY). START
 * STOP UNIT may only spin the disc up: round 2 (F3) admits it only as
 * byte 4 = 01h (Start, no LoEj, Power Conditions 0: MMC-3 5.19, a non-zero
 * Power Conditions field makes the drive ignore Start and LoEj and enter
 * Idle, Standby or Sleep, which only a reset leaves) with byte 1 holding at
 * most Immed. LoEj (eject or load) goes through MEDIA_CD_TRAY and the mount
 * preflight, and a stop would end another session's CD audio. The analog
 * audio transport (PLAY AUDIO MSF, PAUSE/RESUME, STOP PLAY/SCAN) goes
 * through MEDIA_CD_PLAY and MEDIA_CD_PAUSE. PREVENT ALLOW MEDIUM REMOVAL is
 * refused so that no process can leave the tray locked. */
bool atapi_passthrough_allowed(const uint8_t *p, unsigned length)
{
    if (!p || !length) return false;
    switch (p[0]) {
    case 0x00: case 0x03: case 0x12: case 0x25: case 0x28: case 0x2b: case 0x42: case 0x43: case 0x44:
    case 0x46: case 0x4a: case 0x51: case 0x52: case 0x5a: case 0xa8: case 0xad: case 0xb9: case 0xbb:
    case 0xbd: case 0xbe:
        return true;
    case 0x1b: return length >= 5 && !(p[1] & 0xfe) && p[4] == 0x01;
    default: return false;
    }
}
static uint32_t pt_be16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
/* READ CD / READ CD MSF: the largest number of bytes one sector can
 * return for the Expected Sector Type (byte 1 bits 4-2), the main-channel
 * selection of byte 9 (Sync, Header codes, User Data, EDC/ECC) and its C2
 * error information (bits 2-1), and the Sub-channel selection of byte 10,
 * MMC-3 r10g 5.24-5.25 (Tables 233-236; ECMA-130 sector layouts): Mode 1
 * 12 + 4 + 2,048 + 288, Mode 2 formless 12 + 4 + 2,336, Mode 2 Form 1
 * 12 + 4 + 8 + 2,048 + 280, Form 2 12 + 4 + 8 + 2,324 + 4, CD-DA or any type
 * 2,352; C2 294 bytes (296 with the block error byte and pad); raw or R-W
 * sub-channel 96, formatted Q 16. */
static uint32_t pt_cd_sector(const uint8_t *p)
{
    static const uint16_t user[6] = { 2352, 2352, 2048, 2336, 2048, 2324 }, edc[6] = { 0, 0, 288, 0, 280, 4 };
    unsigned type = (p[1] >> 2) & 7, flags = p[9], headers = (flags >> 5) & 3;
    uint32_t per = 0;
    if (type < 2 || type > 5) per = (flags & 0xf8) ? 2352u : 0;
    else {
        if (flags & 0x80) per += 12;
        if (headers & 1) per += 4;
        if ((headers & 2) && type >= 4) per += 8;
        if (flags & 0x10) per += user[type];
        if (flags & 0x08) per += edc[type];
        if (per > 2352) per = 2352;
    }
    unsigned c2 = (flags >> 1) & 3, sub = p[10] & 7;
    per += c2 == 1 ? 294u : c2 ? 296u : 0;
    per += sub == 2 ? 16u : sub ? 96u : 0;
    return per;
}
/* fx-safedisc round 2 (F2): the most data-in bytes the packet asks the
 * drive for, from its own allocation length or transfer length (SPC-2,
 * MMC-3 r10g chapter 5). READ(10)/(12) count 2,048-byte logical blocks (the
 * MMC block size; MODE SELECT, the only way to change it, is refused). A
 * packet asking for more than ATAPI_MAX_BYTES returns UINT32_MAX. */
uint32_t atapi_passthrough_transfer(const uint8_t *p, unsigned length)
{
    if (!p || !length) return UINT32_MAX;
    uint64_t bytes = 0;
    switch (p[0]) {
    case 0x00: case 0x1b: case 0x2b: case 0xbb: break;               /* no data */
    case 0x03: bytes = length > 4 ? p[4] : 0; break;                  /* allocation length, byte 4 */
    case 0x12: bytes = length > 4 ? (uint32_t)p[3] << 8 | p[4] : 0; break; /* SPC-3 bytes 3-4 cover SPC-2's byte 4 */
    case 0x25: bytes = 8; break;
    case 0x28: bytes = length > 8 ? (uint64_t)pt_be16(p + 7) * 2048u : 0; break;
    case 0x42: case 0x43: case 0x44: case 0x46: case 0x4a: case 0x51: case 0x52: case 0x5a:
        bytes = length > 8 ? pt_be16(p + 7) : 0; break;               /* allocation length, bytes 7-8 */
    case 0xad: case 0xbd: bytes = length > 9 ? pt_be16(p + 8) : 0; break; /* bytes 8-9 */
    case 0xa8:
        bytes = length > 9 ? (uint64_t)((uint32_t)p[6] << 24 | (uint32_t)p[7] << 16 | (uint32_t)p[8] << 8 | p[9]) * 2048u : 0;
        break;
    case 0xbe:
        if (length > 10) bytes = (uint64_t)((uint32_t)p[6] << 16 | (uint32_t)p[7] << 8 | p[8]) * pt_cd_sector(p);
        break;
    case 0xb9:
        if (length > 10) {
            uint32_t from = ((uint32_t)p[3] * 60u + p[4]) * 75u + p[5], to = ((uint32_t)p[6] * 60u + p[7]) * 75u + p[8];
            bytes = to > from ? (uint64_t)(to - from) * pt_cd_sector(p) : 0; /* the ending address is excluded */
        }
        break;
    default: return UINT32_MAX;
    }
    return bytes > ATAPI_MAX_BYTES ? UINT32_MAX : (uint32_t)bytes;
}
/* Round 5 (review R2-1): the data-in bytes a listed pass-through command may
 * receive before the drive breaks the protocol, as Linux bounds an SG_IO
 * packet. libata-scsi.c atapi_xlat loads an even byte count limit ("If the
 * number of bytes to transfer is 2n+1 ... transfer 2n+2 bytes where the last
 * byte is padding"; `if (nbytes & 0x1) nbytes++`) and ata_sff_data_xfer reads
 * a trailing odd byte as one whole word, so the pad byte of an odd
 * allocation is consumed, not a protocol error: `want` is rounded up to even.
 * For every command but the block reads (atapi_cmd_type: READ(10), READ(12),
 * READ CD, READ CD MSF are ATAPI_READ/ATAPI_READ_CD, the rest ATAPI_MISC)
 * ata_scsi_dma_need_drain appends the ATAPI_MAX_DRAIN (16 KiB) drain buffer
 * to the caller's ("ATAPI commands which transfer variable length data to
 * host might overflow due to application error or hardware bug"), so a
 * drive that ignores a small allocation length is drained too: such a
 * command may receive the caller's buffer plus ATAPI_PT_DRAIN, within
 * ATAPI_MAX_BYTES. The block reads keep their exact transfer (blocks times
 * the sector size). */
uint32_t atapi_passthrough_drain_bound(const uint8_t *p, unsigned length, uint32_t want, uint32_t cap)
{
    if (!p || !length || want == UINT32_MAX) return want;
    if (want & 1) want++;
    if (p[0] != 0x28 && p[0] != 0xa8 && p[0] != 0xbe && p[0] != 0xb9) {
        uint32_t misc = cap + ATAPI_PT_DRAIN;
        if (misc > ATAPI_MAX_BYTES) misc = ATAPI_MAX_BYTES;
        if (misc > want) want = misc;
    }
    return want > ATAPI_MAX_BYTES ? ATAPI_MAX_BYTES : want;
}
/* F6: the fair hand-off. kmutex_unlock wakes every waiter but hands the
 * channel to none, so a process looping on the pass-through could take it
 * again before a woken waiter runs. After a packet another task waited for,
 * the caller waits until a waiter owns the channel (or none waits any more),
 * at most ATAPI_HANDOFF_MS. */
static void passthrough_handoff(struct ata_device *d)
{
    struct ata_channel *c = d->channel;
    uint64_t start = now(c);
    for (;;) {
        uint32_t f = irq_save();
        bool waiting = c->mutex.wait.head && !c->mutex.owner;
        irq_restore(f);
        if (!waiting || now(c) - start >= ATAPI_HANDOFF_MS) return;
        task_sleep_ms(1);
    }
}
bool atapi_opcode_once(uint32_t bitmap[8], uint8_t opcode)
{
    uint32_t bit = 1u << (opcode & 31), f = irq_save();
    bool first = !(bitmap[opcode >> 5] & bit);
    bitmap[opcode >> 5] |= bit;
    irq_restore(f);
    return first;
}
static int passthrough(struct ata_device *d, const uint8_t *p, unsigned length, void *buf, uint32_t cap,
                       bool admin, bool out, uint32_t timeout_seconds, struct atapi_passthrough *pt)
{
    if (!pt) return -FS_EINVAL;
    memset(pt, 0, sizeof(*pt));
    if (timeout_seconds > ATAPI_PT_TIMEOUT_MAX_S) return -FS_EINVAL;
    bool listed = atapi_passthrough_allowed(p, length);
    if (!listed && !admin) return -FS_EOPNOTSUPP;
    if (!p || !length) return -FS_EINVAL;
    /* Round 4: outside the list (administrators only) the caller's buffer
     * bounds the transfer; data-in beyond it is drained, as for a listed
     * command beyond its own allocation length. */
    uint32_t want = !listed ? (out ? cap : ATAPI_MAX_BYTES) : atapi_passthrough_transfer(p, length);
    if (want == UINT32_MAX) return -FS_EFBIG;
    if (cap > ATAPI_MAX_BYTES || (cap && !buf) || (listed && out && cap)) return -FS_EINVAL;
    pt->admin = admin;
    /* Round 5 (review R2-6): data-out without data is a command without a
     * data phase, as Windows XP SPTI sends DataTransferLength 0 whatever its
     * DataIn (SRB_FLAGS_NO_DATA_TRANSFER). */
    pt->out = out && cap;
    pt->timeout_ms = admin ? timeout_seconds * 1000u : 0;
    if (!listed && d && atapi_opcode_once(d->passthrough_admin, p[0])) {
        klog("[optical] scsi channel=%u unit=%u opcode=%02x stage=administrator direction=%s bytes=%u",
             d->channel ? d->channel->index : 0u, d->unit, p[0], out ? "out" : "in", cap);
    }
    int e;
    if (p[0] == 0x03) {
        /* F4: REQUEST SENSE reads the drive's whole fixed-format sense (an
         * allocation length of at least 18) so that a UNIT ATTENTION it
         * consumes reaches the medium state; the caller gets the bytes its
         * own allocation length asked for, exactly as the drive returns its
         * sense data for a shorter allocation (SPC-2 7.20: the data are the
         * same, truncated). */
        uint8_t q[16] = {0}, data[256] = {0};
        memcpy(q, p, length < sizeof(q) ? length : sizeof(q));
        if (q[4] < ATAPI_SENSE_BYTES) q[4] = ATAPI_SENSE_BYTES;
        e = packet_admit(d, q, length, data, sizeof(data), &pt->done, false, 0, 0, 0, pt);
        uint32_t asked = want < pt->done ? want : pt->done;
        pt->done = asked < cap ? asked : cap;
        pt->overrun = asked - pt->done;
        if (!e && pt->done) memcpy(buf, data, pt->done);
        if (e) pt->done = pt->overrun = 0;
    } else {
        /* Round 5 (R2-1): REQUEST SENSE above keeps the caller's own
         * allocation (the kernel asks for the rest itself). */
        if (listed) want = atapi_passthrough_drain_bound(p, length, want, cap);
        pt->drain = want > cap ? want - cap : 0;
        e = packet_admit(d, p, length, buf, cap, &pt->done, false, 0, 0, 0, pt);
        if (e) pt->overrun = 0;
    }
    if (pt->contended) passthrough_handoff(d);
    return e;
}
int atapi_passthrough(struct ata_device *d, const uint8_t *p, unsigned length, void *buf, uint32_t cap,
                      struct atapi_passthrough *pt)
{ return passthrough(d, p, length, buf, cap, false, false, 0, pt); }
int atapi_passthrough_full(struct ata_device *d, const uint8_t *p, unsigned length, void *buf, uint32_t cap,
                           bool out, uint32_t timeout_seconds, struct atapi_passthrough *pt)
{ return passthrough(d, p, length, buf, cap, true, out, timeout_seconds, pt); }
static uint32_t packet_be32(const uint8_t *p)
{ return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static int ready_result(struct ata_device *d, const char *stage, int e, uint32_t bytes)
{
    if (!d) return e;
    if (d->ready_stage != stage || d->ready_error != e)
        klog("[optical] media channel=%u unit=%u stage=%s result=%d bytes=%u status=%02x error=%02x key=%02x asc=%02x ascq=%02x generation=%u sectors=%llu session=%u quarantined=%u",
             d->channel->index, d->unit, stage, e, bytes, d->status, d->error,
             d->sense_key, d->asc, d->ascq, d->block.media_generation,
             d->block.capacity, d->session_lba, d->block.quarantined);
    d->ready_stage = stage; d->ready_error = e;
    return e;
}
static int atapi_read(struct blkdev *b, uint64_t lba, uint32_t count, void *buf)
{
    int e = blkdev_range(b, lba, count);
    if (e || !buf || lba > UINT32_MAX || count > ATAPI_MAX_BYTES / 2048) return e ? e : -FS_EINVAL;
    struct ata_device *d = b->ctx; uint32_t gen = b->media_generation, done, good = 0;
    uint8_t p[12] = { 0x28, 0, (uint8_t)(lba >> 24), (uint8_t)(lba >> 16),
        (uint8_t)(lba >> 8), (uint8_t)lba, 0, (uint8_t)(count >> 8), (uint8_t)count };
    /* fx-ataerr round 2: the block layer's READ(10) is sr's: retried up to
     * MAX_RETRIES after EH unless it is a read-ahead (REQ_FAILFAST_MASK). */
    unsigned allowed = blk_request_failfast && blk_request_failfast() ? 0 : ATA_EH_SR_MAX_RETRIES;
    e = packet_admit(d, p, sizeof(p), buf, count * 2048, &done, false, 0, allowed, &good, 0);
    if (!e && (done != count * 2048 || gen != b->media_generation)) e = -FS_EIO;
    if (!e) d->read_blocks += count;
    else if (e == -FS_EIO && good && gen == b->media_generation) {
        d->read_blocks += good;
        if (blk_request_partial) blk_request_partial(good);
    }
    return e;
}
static int packet_ready(struct ata_device *d, bool poll)
{
    uint8_t p[12] = { 0 }; uint32_t n;
    if (!d || !d->identified || !d->atapi) return -FS_EINVAL;
    /* SFF-8020i 10.6: reset/change attention may reject a readiness
     * command. Consume up to three queued attentions in one bounded TUR
     * transaction. READ(10) is never retried. */
    int e = -FS_EIO;
    struct ata_channel *c=d->channel;
    if (poll) {
        /* Never queue TUR ahead of a prepared block request or behind a
         * channel owner. Recheck the queue under the channel turn without
         * sleeping or holding its lock across transport. */
        struct blk_queue *q=&c->requests;
        if (c->mutex.owner || !kmutex_lock_until(&c->mutex,deadline_after_ms(0))) {
            c->poll_deferred++; return -FS_EBUSY;
        }
        bool busy=true;
        if (fs_lock_try_take(&q->lock)) {
            busy=q->requests || q->head || q->active;
            fs_lock_drop(&q->lock);
        }
        if (busy) { c->poll_deferred++; kmutex_unlock(&c->mutex); return -FS_EBUSY; }
        c->polling=true; c->media_polls++;
    } else kmutex_lock(&c->mutex);
    uint64_t start = now(d->channel);
    for (unsigned attempt = 0; attempt < 3; attempt++) {
        uint64_t elapsed = now(d->channel) - start;
        if (elapsed >= ATAPI_COMMAND_MS) break;
        e = packet_eh(d, p, sizeof(p), 0, 0, &n, (uint32_t)(ATAPI_COMMAND_MS - elapsed), 0, 0, 0, 0, false);
        if (!e || d->block.quarantined || d->sense_key != 6) break;
    }
    if (!e) d->sense_key = d->asc = d->ascq = d->error = 0;
    c->polling=false;
    kmutex_unlock(&d->channel->mutex);
    if (e) {
        ready_result(d, "tur", e, 0);
        /* SFF-8020i 10.8.26: 02/04/02 requests initialization. Start
         * without loading/closing the tray (LoEj=0), once per generation.
         * IMMED keeps spin-up asynchronous; later TUR polls prove ready. */
        if (!d->block.quarantined && d->sense_key == 2 && d->asc == 4 && d->ascq == 2 &&
            d->spinup_generation != d->block.media_generation) {
            d->spinup_generation = d->block.media_generation;
            uint8_t spin[12] = { 0x1b, 1, 0, 0, 1 };
            int spin_error = atapi_packet(d, spin, sizeof(spin), 0, 0, &n);
            klog("[optical] media channel=%u unit=%u stage=spinup generation=%u result=%d",
                 d->channel->index, d->unit, d->block.media_generation, spin_error);
            if (spin_error) return ready_result(d, "spinup", spin_error, n);
        }
        return e;
    }
    if (d->media == ATAPI_READY && d->block.capacity) return 0;
    uint8_t inquiry[36]; memset(p,0,sizeof(p)); p[0]=0x12; p[4]=sizeof(inquiry);
    e=atapi_packet(d,p,sizeof(p),inquiry,sizeof(inquiry),&n);
    if (!e && (n<36 || (inquiry[0]&31)!=5)) e = -FS_EOPNOTSUPP;
    ready_result(d, "inquiry", e, n); if (e) return e;
    memset(p,0,sizeof(p)); p[0] = 0x25; uint8_t capacity[8];
    e = atapi_packet(d, p, sizeof(p), capacity, sizeof(capacity), &n);
    if (!e && (n != 8 || packet_be32(capacity + 4) != 2048 || packet_be32(capacity) == UINT32_MAX)) e = -FS_EOPNOTSUPP;
    /* f5-12B2: some drives refuse READ CAPACITY on a CD-DA disc (ILLEGAL
     * REQUEST / MEDIUM ERROR) or report a block length other than 2048.
     * Only those answers allow the TOC to decide; a missing medium, a
     * transport failure or quarantine still ends the readiness attempt
     * here, exactly as in F4. */
    bool capacity_unknown = e && !d->block.quarantined && d->media != ATAPI_NO_MEDIUM &&
        (e == -FS_EOPNOTSUPP || (e == -FS_EIO && (d->sense_key == 3 || d->sense_key == 5)));
    uint32_t capacity_bytes = n;
    if (!capacity_unknown) { ready_result(d, "capacity", e, n); if (e) return e; }
    int capacity_error = e;
    if (!e) d->block.capacity = (uint64_t)packet_be32(capacity) + 1;
    /* The whole TOC (format 0, LBA; cached for CD audio), then last-session
     * information. QEMU/SFF encode format 1 in byte 9, unlike later MMC's
     * additional byte-2 field. */
    e = atapi_cd_toc(d, true);
    if (e || !capacity_error)
        ready_result(d, "toc", e, d->toc.valid ? 4u + 8u * (d->toc.count + 1u) : 0);
    if (e) return capacity_error ? ready_result(d, "capacity", capacity_error, capacity_bytes) : e;
    d->audio_only = d->toc.audio_only;
    if (d->toc.first_audio) {
        /* f5-12B2 (lead decision 4): an audio first track is ready for the
         * CD-audio interface and never mounted; no file system is probed.
         * F4 keeps mounting only a disc whose first track is data. The
         * "capacity" of a disc whose READ CAPACITY failed is its lead-out
         * LBA, so the repeat-poll fast path above still applies. */
        if (capacity_error) d->block.capacity = d->toc.leadout ? d->toc.leadout : 1;
        d->session_lba = 0; d->media = ATAPI_READY;
        ready_result(d, "audio", 0, d->toc.count);
        return 0;
    }
    /* A data disc whose capacity is unusable keeps the F4 refusal. */
    if (capacity_error) return ready_result(d, "capacity", capacity_error, capacity_bytes);
    d->session_lba = d->toc.start[0];
    uint8_t toc[12];
    memset(p, 0, sizeof(p)); p[0] = 0x43; p[8] = 12; p[9] = 0x40;
    e = atapi_packet(d, p, sizeof(p), toc, 12, &n);
    if (!e && (n != 12 || packet_be32(toc + 8) >= d->block.capacity)) e = -FS_EIO;
    ready_result(d, "session", e, n); if (e) return e;
    d->session_lba = packet_be32(toc + 8);
    d->media = ATAPI_READY;
    ready_result(d, "ready", 0, n);
    return 0;
}
int atapi_ready(struct ata_device *d) { return packet_ready(d,false); }
int atapi_poll_ready(struct ata_device *d) { return packet_ready(d,true); }
int atapi_eject(struct ata_device *d)
{
    uint8_t p[12] = { 0x1e }; uint32_t n;
    int e = atapi_packet(d, p, sizeof(p), 0, 0, &n);
    if (!e) { p[0] = 0x1b; p[4] = 2; e = atapi_packet(d, p, sizeof(p), 0, 0, &n); }
    if (!e) media_changed(d, ATAPI_NO_MEDIUM);
    return e;
}
int atapi_start(struct ata_device *d)
{
    uint8_t p[12] = { 0x1b, 0, 0, 0, 3 }; uint32_t n;
    return atapi_packet(d, p, sizeof(p), 0, 0, &n);
}
/* The optical service and command sense publish changes. Checking an
 * existing mount (including both sides of a cache hit) must never issue
 * TUR or wait for the channel. Explicit readiness still probes the unit.
 * Exception: while a process disables media change notification the poll
 * skips the slot, so the check is the base's TEST UNIT READY (NT CDFS
 * CdVerifyVcb, filesys/cdfs/verfysup.c, pings removable media on every
 * create); a swapped disc then fails the next check instead of serving
 * the old disc's cached data. */
static int atapi_check_block(struct blkdev *b)
{
    struct ata_device *d=b->ctx;
    if (d->mcn_off) return atapi_ready(d);
    return !b->quarantined && b->capacity && d->media==ATAPI_READY ? 0 : -FS_EIO;
}
/* IDENTIFY PACKET DEVICE (A1h) data in, nIEN polled (discovery and the
 * fx-dosvideo mode verification). */
static int packet_identify_until(struct ata_device *d, uint8_t data[512], uint32_t limit)
{
    struct ata_channel *c = d->channel;
    uint64_t start = now(c), deadline = start + limit; uint32_t sequence;
    d->issued = false;
    unsigned stage = 0;
    int e = packet_select(d, start, deadline); stage = 1;
    if (!e) { e = issue(d, 0xa1, start, &sequence); stage = 2; }
    if (!e) { e = poll_status(d, start, deadline, ATA_DRQ, 0); stage = 3; }
    if (!e) { e = data_block(d, data, false, start, deadline); stage = 4; }
    if (!e) { e = poll_status(d, start, deadline, 0, ATA_DRQ); stage = 5; }
    disarm(c);
    if (e) /* Lead diagnostics (QEMU evidence of 2026-10-11): which stage failed. */
        klog("[ata%u] atapi identify unit=%u stage=%u error=%d status=%02x error_reg=%02x", c->index, d->unit, stage, e, alternate(c), reg_read(c, 1));
    return e;
}
static int packet_identify_data(struct ata_device *d, uint8_t data[512])
{ return packet_identify_until(d, data, ATAPI_COMMAND_MS); }
/* IDENTIFY (PACKET) DEVICE words 27-46, as Linux ata_id_c_string():
 * byte-swapped words, trailing spaces removed, inner spaces preserved.
 * Shared with the EH revalidation (ata_dev_same_device). */
static void model_text(char out[41], const uint8_t data[512], bool unknown_if_empty)
{
    ata_identity_decode(out, data, 27, 40);
    if (unknown_if_empty && !out[0]) memcpy(out, "unknown", 8);
}
/* IDENTIFY (PACKET) DEVICE word 80, major version number: the highest
 * supported ATA/ATAPI version bit (libata ata_id_major_version). */
static unsigned identify_major(const uint8_t data[512])
{
    uint16_t w = fs_rd16(data + 80 * 2);
    if (!w || w == 0xffff) return 0;
    unsigned v = 0;
    for (unsigned i = 1; i < 15; i++) if (w & (1u << i)) v = i;
    return v;
}
/* A PIIX4 host timing refusal precedes SET FEATURES. Keep the proven PIO path
 * only after checked rollback or a peer-busy classification. An unsafe first
 * observation must retain containment even if the device later looks idle.
 * No reset or mode-setting command is needed to continue using PIO. */
static bool chipset_pio_fallback(struct ata_device *d, int error)
{
    struct ata_channel *c = d->channel;
    const struct ata_chipset *s = &c->chipset;
    if (!s->pci || s->family != ATA_CHIP_PIIX ||
        s->pci->vendor != 0x8086 || s->pci->device != 0x7111 || !s->reason ||
        !((error == -FS_EIO && !strncmp(s->reason, "chipset_readback", sizeof("chipset_readback"))) ||
          (error == -FS_EBUSY && !strncmp(s->reason, "chipset_peer_busy", sizeof("chipset_peer_busy"))))) return false;
    if (c->mutex.owner != g_current || !g_current ||
        c->active || c->dma.armed || c->dma.started || c->stopped || c->quiescing ||
        c->sleeping || c->modes_published || (c->dma.ops && !c->dma.ops->in8) ||
        (ata_addin_match(c->pci) && !ata_addin_idle(c))) return false;
    uint16_t base = c->dma.ops ? c->dma.base : ata_dma_pci_base(s->pci, s->channel);
    if (!base) return false;
    uint8_t status = alternate(c);
    uint8_t command = c->dma.ops ? c->dma.ops->in8(c->dma.ctx, base) : c->ops->in8(c->port_ctx, base);
    uint8_t bm = c->dma.ops ? c->dma.ops->in8(c->dma.ctx, (uint16_t)(base + 2)) :
                             c->ops->in8(c->port_ctx, (uint16_t)(base + 2));
    if (status == 0xff || (!status && !d->atapi) || (status & (ATA_BSY | ATA_DRQ | ATA_ERR | ATA_DF)) ||
        (command & 1) || (bm & ATA_BM_ACTIVE)) return false;
    d->dma_enabled = false;
    d->power_timing_valid = false;
    klog("[ata%u] unit=%u kind=%s mode=pio reason=%s error=%d status=%02x bm_command=%02x bm_status=%02x",
         c->index, d->unit, d->atapi ? "atapi" : "ata", c->chipset.reason, error, status, command, bm);
    return true;
}
static void piix_record_pio(struct ata_device *d, const uint8_t id[512])
{
    struct ata_timing_plan p = {0};
    int mode = ata_piix_pio_plan(&d->channel->chipset, d->unit, id, &p);
    if (mode < 0) return;
    d->pio_mode = (uint8_t)mode;
    d->pio_iordy = mode > 2 || (fs_rd16(id + 98) & 0x800);
    d->pio_timing = p;
}
/* No DMA mode was accepted. Program the same host PIO timing used in the
 * UDMA plan, then SET FEATURES PIO when IORDY is needed (Linux v6.12
 * libata-core.c ata_dev_set_xfermode). Firmware PIO is retained when the
 * existing peer-busy recovery or missing bus-master access forbids writes. */
static int piix_pio_enable(struct ata_device *d, const uint8_t id[512])
{
    struct ata_channel *c = d->channel;
    struct ata_timing_plan p = {0};
    int mode = ata_piix_pio_plan(&c->chipset, d->unit, id, &p);
    if (mode < 0 || (!c->dma.ops && !ata_dma_pci_base(c->chipset.pci, c->chipset.channel))) return 0;
    int e = d->pio_timing.count ? 0 : ata_chipset_program_pio(c, &p);
    if (e) {
        if (chipset_pio_fallback(d, e)) return 0;
        c->fault_cause = "chipset_pio_program";
        return failure(d, now(c), alternate(c));
    }
    /* PIO <= 2 on a device without IORDY needs no SET FEATURES. */
    if (mode > 2 || (fs_rd16(id + 98) & 0x800)) {
        uint64_t start = now(c), end = start + (d->atapi ? ATAPI_COMMAND_MS : ATA_COMMAND_MS);
        uint32_t sequence;
        e = d->atapi ? packet_select(d, start, end) : select_device(d, start, end, 0);
        if (!e) {
            /* Linux v6.12 libata-core.c ata_dev_set_xfermode polls:
             * some controllers and ATAPI devices omit this interrupt. */
            device_control(c, c->control_shadow | ATA_NIEN);
            reg_write(c, 1, 3); reg_write(c, 2, (uint8_t)(0x08 | mode));
            e = issue(d, 0xef, start, &sequence);
        }
        if (!e) e = poll_status(d, start, end, 0, ATA_DRQ);
        disarm(c);
        if (e) return e;
    }
    piix_record_pio(d, id);
    d->power_timing = p; d->power_timing_valid = true;
    klog("[ata%u] unit=%u kind=%s mode=pio%u reason=%s", c->index, d->unit,
         d->atapi ? "atapi" : "ata", d->pio_mode,
         d->atapi && d->packet_dma_reason ? d->packet_dma_reason : c->chipset.reason);
    return 0;
}
/* fx-piixmwdma: the DMA mode an IDENTIFY block reports as selected, checked
 * with the planner's drive-side cable rule (cable: when it applies). Round 2:
 * an ATA_QUIRK_IVB unit's word 93 is decoded as libata's ata_is_40wire does. */
static int selected_dma_mode(const struct ata_device *d, const uint8_t data[512], bool cable)
{
    if (d->mwdma) return ata_dma_mwdma_mode(data);
    if (!(d->quirks & ATA_QUIRK_IVB)) return ata_dma_mode_cable(data, cable);
    int mode = ata_dma_mode_cable(data, false);
    return cable && mode > 2 && ata_is_40wire(data, d->quirks) ? -1 : mode;
}
/* fx-dosvideo: UDMA for a packet unit, negotiated like an ATA disk on the
 * same controller (ata_chipset_plan_packet: PIIX/ICH only), then SET
 * FEATURES 03h (mandatory for PACKET devices, ATA-6 8.46) and a second
 * IDENTIFY PACKET that must report exactly that mode. A refusal (ABRT), a
 * missing bus master or an unqualified chipset keeps PIO with a reason;
 * an ambiguous SET FEATURES end is a DMA failure under f1-92 (PIO stays,
 * or the channel is quarantined when the unit is not idle). */
__attribute__((noinline)) static int packet_dma_enable(struct ata_device *d, const uint8_t data[512])
{
    struct ata_channel *c = d->channel;
    d->packet_dma_reason = !c->dma.ops ? "bm_unavailable" : !c->chipset.pci ? "firmware_mode_unavailable" : 0;
    if (d->packet_dma_reason) return 0;
    struct ata_timing_plan plan;
    int mode = ata_chipset_plan_packet(&c->chipset, d->unit, data, &plan);
    if (mode < 0) { d->packet_dma_reason = c->chipset.reason; return 0; }
    int program_error = ata_chipset_program(c, &plan);
    if (program_error) {
        d->packet_dma_reason = c->chipset.reason;
        if (chipset_pio_fallback(d, program_error)) return 0;
        c->fault_cause = "chipset_program";
        return failure(d, now(c), alternate(c));
    }
    piix_record_pio(d, data);
    d->udma_mode = (uint8_t)mode;
    d->mwdma = plan.mwdma;
    uint64_t start = now(c), deadline = start + ATAPI_COMMAND_MS;
    uint32_t sequence;
    d->issued = false;
    int e = packet_select(d, start, deadline);
    if (!e) {
        d->dma_configuring = true;
        device_control(c, c->control_shadow | ATA_NIEN);
        reg_write(c, 1, 3); reg_write(c, 2, ata_dma_xfer(d));
        e = issue(d, 0xef, start, &sequence);
    }
    for (unsigned samples = 0; !e; samples++) {
        uint8_t st = alternate(c);
        d->status = st;
        if (c->stopped || c->quiescing || expired(c, deadline) || st == 0xff) { e = failure(d, start, st); break; }
        if (!(st & ATA_BSY)) {
            if (command_abort(d, st)) e = 1;
            else if (st & (ATA_ERR | ATA_DF | ATA_DRQ)) e = failure(d, start, st);
            break;
        }
        if (pace(c)) { e = failure(d, start, st); break; }
        if ((samples & 31) == 31) task_sleep_ms(1);
    }
    d->dma_configuring = false;
    disarm(c);
    if (c->stopped) return e;
    if (e == 1) { d->packet_dma_reason = "set_features_refused"; return 0; }
    if (e) { d->packet_dma_reason = "set_features_failed"; return 0; }  /* dma_failure: PIO fallback */
    uint8_t after[512];
    e = packet_identify_data(d, after);
    if (e) return e;
    if (selected_dma_mode(d, after, true) != mode ||
        memcmp(after + 54, data + 54, 40)) {
        /* PIO timing is independent of the DMA fields: stay PIO. */
        d->packet_dma_reason = "mode_verify";
        return 0;
    }
    d->packet_dmadir = identify_major(after) >= 7 && (fs_rd16(after + 62 * 2) & 0x8000);
    d->power_timing = plan; d->power_timing_valid = true;
    d->dma_enabled = true;
    d->packet_dma_reason = "negotiated";
    return 0;
}
static int identify_packet(struct ata_device *d)
{
    if(ata_addin_match(d->channel->pci)) return -FS_EOPNOTSUPP;
    struct ata_channel *c = d->channel; uint8_t data[512];
    int e = packet_identify_data(d, data);
    if (e) return e;
    uint16_t config = fs_rd16(data);
    d->packet_type = (config >> 8) & 31;
    if ((config & 0xc000) != 0x8000 || (config & 3) > 1) return -FS_EOPNOTSUPP;
    d->packet_bytes = (config & 3) ? 16 : 12;
    if (d->packet_type != 5) return -FS_EOPNOTSUPP;
    model_text(d->model, data, false);
    d->quirks = ata_id_quirks(data);
    d->identified = true; d->block.request_read = atapi_read; d->block.read = blkdev_read; d->block.write = 0; d->block.flush = 0;
    d->block.sector_size = 2048; d->block.media_generation = 1; d->block.media_check = atapi_check_block;
    e = packet_dma_enable(d, data);
    if (!e && !d->dma_enabled) e = piix_pio_enable(d, data);
    if (d->dma_enabled)
        klog("[ata%u] unit=%u kind=atapi type=%u packet_bytes=%u mode=%s%u bm=%04x dmadir=%u reason=%s",
             c->index, d->unit, d->packet_type, d->packet_bytes, d->mwdma ? "mwdma" : "udma", d->udma_mode, c->dma.base, d->packet_dmadir,
             d->packet_dma_reason);
    else
        klog("[ata%u] unit=%u kind=atapi type=%u packet_bytes=%u mode=pio%u reason=%s",
             c->index, d->unit, d->packet_type, d->packet_bytes,
             d->pio_mode,
             d->packet_dma_reason ? d->packet_dma_reason : "atapi_pio");
    eh_init_device(d, data);
    return e;
}

/* A separate frame keeps the IDENTIFY buffer out of its caller's frame.
 * Verify both the selected transfer mode and the disk that accepted it. */
__attribute__((noinline)) static int verify_udma(struct ata_device *d, int mode, const uint8_t before[512])
{
    struct ata_channel *c = d->channel;
    uint8_t data[512]; uint32_t sequence;
    uint64_t start = now(c), deadline = start + ATA_COMMAND_MS;
    int e = select_device(d, start, deadline, 0);
    if (!e) device_control(c, (uint8_t)(c->control_shadow & ~ATA_NIEN));
    if (!e) e = issue(d, ATA_IDENTIFY, start, &sequence);
    if (!e) e = wait_irq(d, &sequence, start, deadline);
    if (!e) e = poll_status(d, start, deadline, ATA_DRQ, 0);
    if (!e) e = data_block(d, data, false, start, deadline);
    if (!e) e = poll_status(d, start, deadline, 0, ATA_DRQ);
    disarm(c);
    if (e) return e;
    if (selected_dma_mode(d, data, c->chipset.family != ATA_CHIP_NV) != mode ||
        memcmp(data + 20, before + 20, 20) ||
        memcmp(data + 46, before + 46, 48) || memcmp(data + 120, before + 120, 4) ||
        memcmp(data + 200, before + 200, 8)) {
        c->fault_cause = "mode_verify";
        return failure(d, start, alternate(c));
    }
    return 0;
}

static void identity_text(char *out, const uint8_t *words, unsigned chars)
{
    unsigned n = 0;
    for (unsigned i = 0; i < chars; i++) {
        uint8_t ch = words[i ^ 1u];
        if (!n && ch == ' ') continue;
        out[n++] = ch >= 32 && ch <= 126 && ch != '=' ? (char)(ch == ' ' ? '_' : ch) : '_';
    }
    while (n && out[n - 1] == '_') n--;
    out[n] = 0;
}

static int identify(struct ata_device *d)
{
    struct ata_channel *c = d->channel;
    uint8_t data[512];
    uint64_t start = now(c), deadline = start + ATA_COMMAND_MS;
    uint32_t sequence;
    d->issued = false;
    int e = select_device(d, start, deadline, 0);
    if (!e)
        e = issue(d, ATA_IDENTIFY, start, &sequence);
    if (!e)
        e = wait_irq_result(d, &sequence, start, deadline, ATA_CLASSIFY_PACKET);
    if (!e)
        e = poll_status_result(d, start, deadline, ATA_DRQ, 0, ATA_CLASSIFY_PACKET);
    if (e == 1) {
        /* Retire EC's IRQ/generation and restore nIEN before issuing A1.
         * All reset signatures have already been captured by pass 1. */
        disarm(c);
        d->atapi = true;
        klog("[ata%u] unit=%u identify=packet_signature", c->index, d->unit);
        return identify_packet(d);
    }
    if (!e)
        e = data_block(d, data, false, start, deadline);
    /* 9.5 HPIOI2:HI0: the final data read ends the command; there is
     * NO extra completion IRQ. Observe post-data BSY/DRQ after pacing. */
    if (!e)
        e = poll_status(d, start, deadline, 0, ATA_DRQ);
    disarm(c);
    if (e)
        return e;
    uint16_t w49 = fs_rd16(data + 49 * 2), w83 = fs_rd16(data + 83 * 2);
    uint16_t w82 = fs_rd16(data + 82 * 2), w85 = fs_rd16(data + 85 * 2);
    uint16_t w87 = fs_rd16(data + 87 * 2), w106 = fs_rd16(data + 106 * 2);
    bool supported_valid = (w83 & 0xc000) == 0x4000;
    bool enabled_valid = (w87 & 0xc000) == 0x4000;
    d->lba48 = supported_valid && (w83 & (1u << 10));
    uint64_t cap = fs_rd32(data + 60 * 2);
    if (d->lba48)
        cap = fs_rd32(data + 100 * 2) | (uint64_t)fs_rd32(data + 102 * 2) << 32;
    /* ATA-6 uses 512-byte sectors. Also reject a later declaration of
     * longer logical sectors: ATA8-ACS, word 106 bit 12 (words 117-118),
     * https://www.t13.org/system/files/Project%20Drafts/2008/D1699r6-ATA8-ACS_2.pdf
     * An asserted bit 12 declares >256 words, even if its length is bad. */
    if (!(w49 & (1u << 9)) || !cap || cap > (d->lba48 ? (1ull << 48) : (1ull << 28)) ||
        (fs_rd16(data) & 0x8000) ||
        ((w106 & 0xc000) == 0x4000 && (w106 & (1u << 12))))
        return failure(d, start, d->status);
    model_text(d->model, data, true);
    /* f9-02 disk identity (ATA/ATAPI-6 d1410r3a 8.15 IDENTIFY DEVICE: serial
     * number words 10-19, firmware revision words 23-26; ASCII, two characters
     * per word, the first in bits 15:8). Trim the padding; data only, no I/O. */
    identity_text(d->serial, data + 20, 20);
    identity_text(d->firmware, data + 46, 8);
    /* fx-piixmwdma round 2: libata-core.c ata_dev_configure (line 2821). */
    d->quirks = ata_id_quirks(data);
    enum blkdev_cache_state cache = BLKDEV_CACHE_UNKNOWN;
    /* 8.15.42/43: honour validity bits before interpreting words 82/85. */
    if (supported_valid && !(w82 & (1u << 5)))
        cache = BLKDEV_CACHE_DISABLED;
    else if (supported_valid && enabled_valid)
        cache = w85 & (1u << 5) ? BLKDEV_CACHE_ENABLED : BLKDEV_CACHE_DISABLED;
    d->flush_ext = d->lba48 && (w83 & (1u << 13));
    /* G11: 8.15.38 word 82 bit 3, Power Management feature set (IDLE E3h). */
    d->power_mgmt = supported_valid && (w82 & (1u << 3));
    d->block.capacity = cap;
    d->block.write_cache_state = cache;
    d->block.request_read = ata_read; d->block.read = blkdev_read;
    d->block.request_write = ata_write; d->block.write = blkdev_write;
    d->block.emergency_write=ata_emergency_write;
    d->block.request_flush = supported_valid && ((w83 & (1u << 12)) || d->flush_ext) ? ata_flush : 0;
    d->block.flush = d->block.request_flush ? blkdev_flush : 0;
    /* 8.15.22/28: word 47 advertises support independently of word 59's
     * bit 8, which validates only the current (possibly disabled) setting. */
    unsigned maximum = fs_rd16(data + 47 * 2) & 255;
    uint16_t current = fs_rd16(data + 59 * 2);
    if (maximum && maximum <= 128 && !(maximum & (maximum - 1))) {
        d->multiple_max = (uint8_t)maximum;
        d->multiple_sectors = (current & 0x100) && (current & 255) <= maximum ?
                              (uint8_t)current : 0;
        /* 8.49/9.4: explicitly establish the block size after reset. An
         * issued SET failure follows the usual quarantine/no-retry rule. */
        start = now(c); deadline = start + ATA_COMMAND_MS;
        e = select_device(d, start, deadline, 0);
        if (!e) {
            device_control(c, (uint8_t)(c->control_shadow & ~ATA_NIEN));
            reg_write(c, 2, (uint8_t)maximum);
            e = issue(d, 0xc6, start, &sequence);
        }
        if (!e) e = wait_irq(d, &sequence, start, deadline);
        if (!e) e = poll_status(d, start, deadline, 0, ATA_DRQ);
        disarm(c);
        if (e) { d->multiple_sectors = 0; return e; }
        d->multiple_sectors = (uint8_t)maximum;
    }
    d->identified = true;
    struct ata_timing_plan plan;
    bool negotiated = c->chipset.pci != 0;
    int mode = -1;
    /* An ATA_QUIRK_NODMA unit gets no DMA on either path (ata_dev_xfermask):
     * chipset_plan refuses it, and the firmware's mode is not restored. */
    if (c->dma.ops) mode = negotiated ? ata_chipset_plan(&c->chipset, d->unit, data, &plan) :
                           (d->quirks & ATA_QUIRK_NODMA) ? -1 : ata_dma_restore_mode(d->firmware_udma, data);
    if (mode >= 0 && d->lba48 && c->chipset.no_lba48_dma) {
        /* This transport always uses EXT commands on LBA48 disks. ALi C2-C4
         * cannot DMA those commands, even for low addresses. */
        mode = -1; c->chipset.reason = c->chipset.family==ATA_CHIP_PDC_OLD ? "promise_ext_pio" : "ali_lba48_pio";
    }
    if (mode >= 0 && negotiated) {
        e = ata_chipset_program(c, &plan);
        if (e) {
            if (!chipset_pio_fallback(d, e)) {
                c->fault_cause = "chipset_program";
                return failure(d, now(c), alternate(c));
            }
            mode = -1;
        } else {
            d->power_timing=plan;d->power_timing_valid=true;
            piix_record_pio(d, data);
        }
    }
    if (mode >= 0) {
        d->udma_mode = (uint8_t)mode;
        d->mwdma = negotiated && plan.mwdma;
        start = now(c); deadline = start + ATA_COMMAND_MS;
        e = select_device(d, start, deadline, 0);
        if (!e) {
            d->dma_configuring = !negotiated;
            d->issued = false;
            device_control(c, c->control_shadow | ATA_NIEN);
            reg_write(c, 1, 3); reg_write(c, 2, ata_dma_xfer(d));
            e = issue(d, 0xef, start, &sequence);
        }
        int classify = negotiated && c->chipset.family == ATA_CHIP_PIIX ? ATA_CLASSIFY_ABORT : 0;
        if (!e) e = poll_status_result(d, start, deadline, 0, ATA_DRQ, classify);
        d->dma_configuring = false;
        disarm(c);
        if (c->stopped) return e;
        if (e == 1) c->chipset.reason = "set_features_refused";
        if(!e && negotiated && ata_addin_post_mode(d)) {
            c->fault_cause="promise_autotiming_readback";
            return failure(d,now(c),alternate(c));
        }
        if (!e && negotiated) e = verify_udma(d, mode, data);
        if (c->stopped) return e;
        d->dma_enabled = !e;
        if (!e) klog("[ata%u] dma mode=%s%u unit=%u bm=%04x cable80=%u buffer_bytes=%u",
                      c->index, d->mwdma ? "mwdma" : "udma", d->udma_mode, d->unit, c->dma.base,
                      (!negotiated || c->chipset.cable80) && !ata_identify_is_sata(data) &&
                      !ata_is_40wire(data, d->quirks), ATA_DMA_BYTES);
    }
    if (!d->dma_enabled) {
        e = piix_pio_enable(d, data);
        if (e) return e;
    }
    klog("[ata%u] chipset family=%u pci=%04x:%04x revision=%02x native=%u unit=%u mode=%s reason=%s clock_mhz=%u cable80=%u",
         c->index, c->chipset.family, c->pci ? c->pci->vendor : 0, c->pci ? c->pci->device : 0,
         c->pci ? c->pci->revision : 0, c->native_irq, d->unit,
         d->dma_enabled ? (d->mwdma ? "mwdma" : "udma") : "pio", d->dma_enabled ? (negotiated ? "negotiated" : "firmware_restore") :
         !c->dma.ops ? "bm_unavailable" : negotiated ? c->chipset.reason :
         (d->quirks & ATA_QUIRK_NODMA) ? "nodma_quirk" : "firmware_mode_unavailable",
         c->chipset.clock_mhz,c->chipset.cable80);
    eh_init_device(d, data);
    d->elapsed_ms = now(c) - start;
    return 0;
}

/* ATA-6 6.6.1 permits SRST to revert to MWDMA. Measure the firmware's
 * selected UDMA BEFORE resetting, so SET FEATURES can restore exactly that
 * timing without guessing at vendor registers or accelerating the channel.
 * Firmware leaves each channel idle. Probe with nIEN and bounded polling;
 * an IDENTIFY ABRT with the ATAPI signature is the expected packet case. */
static int firmware_mode(struct ata_device *d)
{
    struct ata_channel *c = d->channel;
    uint8_t data[512]; uint32_t sequence;
    uint64_t start = now(c), deadline = start + ATA_COMMAND_MS;
    d->issued = false;
    uint8_t status;
    /* An unselected/absent unit may read FFh. It must not be interpreted
     * as a real device asserting BSY/DRQ, before or after selection. */
    while ((status = alternate(c)) != 0xff && (status & (ATA_BSY | ATA_DRQ))) {
        if (expired(c, deadline)) return failure(d, start, status);
        task_sleep_ms(1);
    }
    reg_write(c, 6, (uint8_t)(0xa0 | d->unit << 4));
    if (pace(c)) return failure(d, start, alternate(c));
    for (;;) {
        status = alternate(c);
        if (status == 0xff) return 0;
        if (!(status & ATA_BSY)) break;
        if (expired(c, deadline)) return failure(d, start, status);
        task_sleep_ms(1);
    }
    uint32_t value = read_signature(c);
    log_signature(d, status, value);
    if (packet_signature(value) || !status) return 0;
    int e = issue(d, ATA_IDENTIFY, start, &sequence);
    while (!e) {
        status = alternate(c);
        if (expired(c, deadline)) { e = failure(d, start, status); break; }
        if (status & ATA_BSY) { task_sleep_ms(1); continue; }
        if (packet_identify_abort(d, status)) break;
        /* The abort may arrive between the status sample above and the
         * DRQ poll. Classify it there too, before generic containment. */
        e = poll_status_result(d, start, deadline, ATA_DRQ, 0, ATA_CLASSIFY_PACKET);
        if (e == 1) { e = 0; break; }
        if (!e) e = data_block(d, data, false, start, deadline);
        if (!e) e = poll_status(d, start, deadline, 0, ATA_DRQ);
        if (!e) d->firmware_udma = (int8_t)ata_dma_mode(data);
        break;
    }
    reg_read(c, 7); disarm(c);
    return e;
}

struct reset_signature { uint32_t value; uint8_t status; bool present; };

static int read_reset_signature(struct ata_device *d, struct reset_signature *sig)
{
    struct ata_channel *c = d->channel;
    uint64_t start = now(c), deadline = start + ATA_COMMAND_MS;
    /* Wait for the previous selection before switching, then wait for the
     * newly selected unit. DRDY is deliberately not required for PACKET. */
    for (;;) {
        uint8_t s = alternate(c);
        if (expired(c, deadline)) return failure(d, start, s);
        if (s == 0xff || !(s & ATA_BSY)) break;
        task_sleep_ms(1);
    }
    reg_write(c, 6, (uint8_t)(0xa0 | d->unit << 4));
    if (pace(c)) return failure(d, start, alternate(c));
    bool sampled = false;
    uint32_t previous = 0;
    uint8_t previous_status = 0;
    for (;;) {
        uint8_t s = alternate(c);
        if (expired(c, deadline) || c->stopped || c->quiescing)
            return failure(d, start, s);
        if (s == 0xff) return 0;
        if (!(s & ATA_BSY)) {
            uint32_t value = read_signature(c);
            /* Bracket the task file with BSY-clear status. PACKET's
             * Mid/High pair is decisive even while SC/Low or DRDY/DSC
             * change; other signatures still need identical snapshots. */
            uint8_t ending = alternate(c);
            if (!sampled || value != previous || s != previous_status)
                log_signature(d, s, value);
            bool packet = packet_signature(value);
            if (ending != 0xff && !(ending & ATA_BSY) && (ending == s || packet)) {
                if (sampled && (packet ? packet_signature(previous) :
                                          value == previous && s == previous_status)) {
                    sig->value = value; sig->status = s;
                    sig->present = s || packet;
                    return 0;
                }
                sampled = true; previous = value; previous_status = s;
            } else sampled = false;
        } else sampled = false;
        task_sleep_ms(1);
    }
}

static int ata_raid_screen(struct ata_device *d)
{
    uint64_t locations[54]; uint8_t data[512];
    unsigned count=ata_raid_locations(d->block.capacity,locations,ARRAY_SIZE(locations));
    bool dma=d->dma_enabled;d->dma_enabled=false;
    int e=count ? 0 : -FS_EIO;
    for(unsigned i=0;i<count && !e;i++) {
        e=command_data(d,locations[i],1,data,false);
        if(e) break;
        d->raid_reason=ata_raid_signature(data);
        if(d->raid_reason) {d->raid_member=true;break;}
    }
    d->raid_checked=!e;
    d->dma_enabled=dma && !e && !d->raid_member;
    if(e || d->raid_member) {
        d->block.quarantined=true;
        d->block.write=0;d->block.request_write=0;d->block.flush=0;
        d->block.request_flush=0;d->block.emergency_write=0;
        if(e) d->raid_reason="raid_metadata_unreadable";
    }
    klog("[ata%u] unit=%u raid=%s reason=%s setup_install=unqualified",
        d->channel->index,d->unit,e ? "unknown" : d->raid_member ? "member" : "plain",
        d->raid_reason ? d->raid_reason : "metadata_absent");
    return e;
}
int ata_channel_discover(struct ata_channel *c)
{
    if (!c || !c->ops)
        return -FS_EINVAL;
    ata_lock(c);
    if (c->discovered || c->stopped || c->quiescing) {
        int e = c->stopped || c->quiescing ? -FS_EQUARANTINED : 0;
        ata_unlock(c);
        return e;
    }
    c->discovered = true;
    int e = 0;
    bool addin=ata_addin_match(c->pci);
    if(addin) {
        for(unsigned i=0;c->native && i<c->index;i++) if(channels[i].pci==c->pci) {
            struct ata_chipset *p=&channels[i].chipset;
            if(channels[i].stopped) {e=-FS_EQUARANTINED;break;}
            if(p->prepared) {
                c->chipset.prepared=true;c->chipset.layout=p->layout;
                c->chipset.clock_mhz=p->clock_mhz;c->chipset.maximum=p->maximum;
                c->chipset.pci_mhz=p->pci_mhz;
            }
        }
        if(c->native && c->pci->vendor==0x1103 && c->pci->device==8 && (c->pci->fn&1))
            for(unsigned i=0;i<c->index;i++) {
                const struct ata_channel *p=&channels[i];
                if(p->pci && p->pci->bus==c->pci->bus && p->pci->dev==c->pci->dev &&
                    p->pci->fn+1==c->pci->fn && !p->stopped && p->chipset.prepared)
                    c->chipset.pci_mhz=p->chipset.pci_mhz;
            }
        if(!e) e=ata_addin_prepare(c);
        if(e) {
            c->fault_cause="addin_prepare";
            klog("[ata%u] mode=pio unavailable=1 reason=%s clock_mhz=%u",c->index,c->chipset.reason,c->chipset.clock_mhz);
            failure(&c->devices[0],now(c),alternate(c));
            ata_unlock(c);return e;
        }
    }
    if (c->dma.ops) {
        device_control(c, c->control_shadow | ATA_NIEN);
        for (unsigned i = 0; i < ATA_DEVICES && !e; i++) e = firmware_mode(&c->devices[i]);
        if (e) { ata_unlock(c); return e; }
    }
    /* 9.2: SRST >=5 us, then >=2 ms before inspecting reset signature.
     * Discovery is the only reset; failures never rearm native channels. */
    device_control(c, c->control_shadow | ATA_NIEN | ATA_SRST);
    e = c->ops->delay_us(c->port_ctx, 5);
    device_control(c, (uint8_t)(c->control_shadow & ~ATA_SRST));
    task_sleep_ms(2);
    uint64_t start = now(c);
    int found = 0;
    /* Pass 1: read every unit's reset signature before any command on the
     * channel. Task-file writes reach both devices (QEMU ide/core.c writes
     * the Sector Count of both drives; libata-sff classifies dev0 and dev1
     * right after the soft reset): the SET FEATURES that programs the
     * master's UDMA mode left 0x45 in the slave's Sector Count and the old
     * single pass then skipped a present slave (gate evidence 2026-10-16). */
    struct reset_signature sig[ATA_DEVICES] = {{0}};
    for (unsigned i = 0; i < ATA_DEVICES && !e; i++) {
        struct ata_device *d = &c->devices[i];
        d->issued = false;
        e = read_reset_signature(d, &sig[i]);
    }
    /* Pass 2: classify and identify. Commands may now change task files. */
    for (unsigned i = 0; i < ATA_DEVICES && !e; i++) {
        struct ata_device *d = &c->devices[i];
        if (!sig[i].present)
            continue;
        reg_write(c, 6, (uint8_t)(0xa0 | i << 4));
        if (pace(c)) { e = failure(d, start, alternate(c)); break; }
        if (packet_signature(sig[i].value)) {
            if(addin) {klog("[ata%u] unit=%u reason=addin_plain_disk_only",c->index,i);continue;}
            d->present = d->atapi = true;
            e = identify_packet(d);
            if (e == -FS_EOPNOTSUPP) { e = 0; continue; }
            if (!e) found++;
            continue;
        }
        if (sig[i].value != 0x00000101u)
            continue;
        d->present = true;
        /* Edge handler is published before native discovery; nIEN is
         * cleared only for an ATA IDENTIFY, never for skipped ATAPI. */
        device_control(c, (uint8_t)(c->control_shadow & ~ATA_NIEN));
        e = identify(d);
        device_control(c, c->control_shadow | ATA_NIEN);
        if (e == -FS_EOPNOTSUPP && d->atapi) { e = 0; continue; }
        if (!e)
            found++;
    }
    /* No member or unexamined disk reaches a request worker or a mount. */
    for(unsigned i=0;addin && i<ATA_DEVICES && !e;i++) {
        struct ata_device *d=&c->devices[i];
        if(!d->identified || d->atapi) continue;
        e=ata_raid_screen(d);
        if(d->raid_member) found--;
    }
    if (e && !c->stopped)
        e = failure(&c->devices[0], start, alternate(c));
    ata_unlock(c);
    return e ? e : found;
}

int ata_sata_pata_discover(struct ata_channel *c)
{
    if(!c || !c->sata || !c->sata_sff || !c->pci || c->discovered || c->active)return -FS_EINVAL;
    unsigned local=c->chipset.channel;
    if(c->native) {c->ops=&native_ops;c->port_ctx=c;}
    c->selected_shadow=0xa0;c->control_shadow=ATA_NIEN;
    c->chipset=(struct ata_chipset){.pci=c->pci,.channel=local,.maximum=-1,.ops=&ata_native_config,
        .reason="combined_pata_optical_pio"};
    for(unsigned u=0;u<ATA_DEVICES;u++) {
        struct ata_device *d=&c->devices[u];memset(d,0,sizeof(*d));
        d->channel=c;d->unit=u;d->firmware_udma=-1;d->block.ctx=d;d->block.queue=&c->requests;
        d->block.stats_unit=u;d->block.sector_size=512;
    }
    int found=ata_channel_discover(c);
    if(found>0) {
        ata_lock(c);
        for(unsigned u=0;u<ATA_DEVICES;u++) {
            struct ata_device *d=&c->devices[u];
            if(d->identified && !d->atapi) {
                int e=ata_raid_screen(d);if(e) {found=e;break;}
                if(d->raid_member)found--;
            }
        }
        ata_unlock(c);
    }
    return found;
}

/* 9.5/9.6: one DRQ/IRQ per multiple block, possibly a short final block.
 * Firmware owns bus cycle/IORDY timing (10.2.2). Software pacing belongs
 * after the block, not after each word. Small bursts bound cooperative work
 * even when a device advertises a 64 KiB multiple block. IF stays enabled. */
static int transfer_block(struct ata_device *d, uint8_t *buf, unsigned sectors,
                          bool write, uint64_t start, uint64_t deadline)
{
    struct ata_channel *c = d->channel;
    for (unsigned off = 0, bytes = sectors * 512; off < bytes;) {
        if (c->stopped || c->quiescing || expired(c, deadline))
            return failure(d, start, alternate(c));
        unsigned take = bytes - off;
        if (take > 2048) take = 2048;
        if (write && c->ops->outsw)
            c->ops->outsw(c->port_ctx, c->base, buf + off, take / 2);
        else if (!write && c->ops->insw)
            c->ops->insw(c->port_ctx, c->base, buf + off, take / 2);
        else for (unsigned i = 0; i < take; i += 2) {
            if (write) c->ops->out16(c->port_ctx, c->base, fs_rd16(buf + off + i));
            else fs_wr16(buf + off + i, c->ops->in16(c->port_ctx, c->base));
        }
        off += take;
        if (off < bytes) task_yield();
    }
    if (pace(c) || expired(c, deadline)) return failure(d, start, alternate(c));
    return 0;
}

/* f1-92: an edge counted between the DMA command and Start. ATA-6 9.7: a DMA
 * data command interrupts once, after all of its data or on an abort with
 * ERR; with the master never started no data can have moved, so an edge
 * without ERR/DF from a present drive (BSY, DRQ/DMARQ or a stale DRDY) and a
 * master without Active/Error is not this command's end. The ISR already
 * acknowledged the drive and cleared the master's Interrupt bit (W1C):
 * consume the edge, start the master and keep the command's deadline.
 * Anything else stays a DMA failure with the existing classification. */
static int dma_early(struct ata_device *d, uint32_t *sequence, uint64_t start)
{
    struct ata_channel *c = d->channel;
    uint32_t f = irq_save();
    uint8_t snapshot = c->irq_status, bm = c->dma.irq_status;
    irq_restore(f);
    uint8_t s = alternate(c);
    bm |= c->dma.ops->in8(c->dma.ctx, c->dma.base + 2);
    uint8_t fault = (uint8_t)((s | snapshot) & (ATA_ERR | ATA_DF));
    if (fault || s == 0xff || !s || snapshot == 0xff || (bm & (ATA_BM_ACTIVE | ATA_BM_ERROR))) {
        d->status = fault && !(s & fault) ? snapshot : s;
        return dma_failure(d, start, d->status);
    }
    early_irq(d, "before_start", snapshot, bm);
    f = irq_save();
    *sequence = c->irq_sequence;
    c->dma.irq_status = 0;
    ata_dma_start(c);
    irq_restore(f);
    return 0;
}
/* f1-92: after Start, return at the bus-master completion (Interrupt or
 * Error captured by the ISR). A stray edge left the master running (see
 * ata_dma_irq): while the drive shows BSY or DRQ the transfer is live, wait
 * on with the same deadline (ATA-6 9.7 HDMA1/HDMA2). If the drive already
 * reports the end of the command without a latched Interrupt, the real edge
 * is either in flight or missing: wait a bounded grace, then fail as
 * bm_no_interrupt (the timeout path stops the master and proves idle).
 * ATA_DMA_IRQ_GRACE_MS is defined with the expiry causes above. */
static int dma_wait(struct ata_device *d, uint32_t *sequence, uint64_t start, uint64_t deadline)
{
    struct ata_channel *c = d->channel;
    uint64_t limit = deadline;
    uint8_t cause = ATA_EXPIRY_DEADLINE;
    for (;;) {
        int e = wait_irq_until(d, sequence, start, limit, false, cause);
        if (e) return e;
        uint32_t f = irq_save();
        uint8_t bm = c->dma.irq_status, snapshot = c->irq_status;
        irq_restore(f);
        if (bm & (ATA_BM_IRQ | ATA_BM_ERROR)) return 0;
        early_irq(d, "dma_active", snapshot, bm);
        uint8_t s = alternate(c);
        if (s != 0xff && (s & (ATA_BSY | ATA_DRQ)) && !(s & (ATA_ERR | ATA_DF))) {
            limit = deadline; cause = ATA_EXPIRY_DEADLINE;
            continue;
        }
        uint64_t grace = now(c) + ATA_DMA_IRQ_GRACE_MS;
        if (grace < limit) { limit = grace; cause = ATA_EXPIRY_NO_BM_IRQ; }
    }
}

static int command_data(struct ata_device *d, uint64_t lba, uint32_t n, uint8_t *buf, bool write)
{
    struct ata_channel *c = d->channel;
    if (c->stopped || c->quiescing)
        return -FS_EQUARANTINED;
    uint64_t start = now(c), deadline = start + ATA_COMMAND_MS;
    uint64_t first_start = d->dma_enabled && !c->dma_completion_logged && g_tsc_per_ms ? ktime_cycles() : 0;
    uint32_t sequence;
    d->issued = false;
    d->xfer_sectors = 0;
    uint8_t head = (uint8_t)(0x40 | (d->lba48 ? 0 : (lba >> 24) & 15));
    int e = select_device(d, start, deadline, head);
    if (e)
        return e;
    bool dma = d->dma_enabled && !(d->lba48 && c->chipset.no_lba48_dma);
    if (dma) {
        e = ata_dma_prepare(c, buf, n * 512, write);
        if (e) return dma_failure(d, start, alternate(c));
        if(ata_addin_dma_begin(d,n*512,write)) {
            c->fault_cause="addin_dma_clock";
            /* A failed clock change cannot authorize the generic PIO retry. */
            (void)ata_dma_stop(c);c->dma.armed=false;
            ata_dma_finish(c,buf,write,false);
            return failure(d,start,alternate(c));
        }
    }
    device_control(c, (uint8_t)(c->control_shadow & ~ATA_NIEN));
    /* 6.20/8.35/8.63: LBA48 high-order task file first, then low-order.
     * 256 encodes as 00/01 for EXT and 00 (meaning 256) for LBA28. */
    if (d->lba48) {
        reg_write(c, 1, 0);
        reg_write(c, 2, (uint8_t)(n >> 8));
        reg_write(c, 3, (uint8_t)(lba >> 24));
        reg_write(c, 4, (uint8_t)(lba >> 32));
        reg_write(c, 5, (uint8_t)(lba >> 40));
    }
    reg_write(c, 1, 0);
    reg_write(c, 2, (uint8_t)n);
    reg_write(c, 3, (uint8_t)lba);
    reg_write(c, 4, (uint8_t)(lba >> 8));
    reg_write(c, 5, (uint8_t)(lba >> 16));
    bool multiple = d->multiple_sectors != 0;
    uint8_t command = write ? (d->lba48 ? 0x34 : 0x30) : (d->lba48 ? 0x24 : 0x20);
    if (multiple) command = write ? (d->lba48 ? 0x39 : 0xc5) : (d->lba48 ? 0x29 : 0xc4);
    if (dma) command = write ? (d->lba48 ? 0x35 : 0xca) : (d->lba48 ? 0x25 : 0xc8);
    if (write) d->write_commands++; /* f9-01 diagnostic: every issued write command */
    e = issue(d, command, start, &sequence);
    if (dma) {
        /* SFF/Intel bus master 3.1: command, then Start. An edge counted in
         * between is classified by dma_early (f1-92) before any Start. */
        bool early = false;
        if (!e) {
            uint32_t f = irq_save();
            early = c->irq_sequence != sequence;
            if (!early) ata_dma_start(c);
            irq_restore(f);
        }
        if (!e && early) e = dma_early(d, &sequence, start);
        if (!e) e = dma_wait(d, &sequence, start, deadline);
        uint8_t s = alternate(c), bm = c->dma.irq_status;
        if (!e && (!c->dma.started || (bm & (ATA_BM_ACTIVE | ATA_BM_ERROR | ATA_BM_IRQ)) != ATA_BM_IRQ || !(s & ATA_DRDY) ||
                   (s & (ATA_BSY | ATA_DRQ | ATA_ERR | ATA_DF)))) e = dma_failure(d, start, s);
        if (!ata_dma_stop(c) && !e) e = dma_failure(d, start, s);
        /* fx-ataerr round 2: no residual for an ATA DMA command (libata);
         * a failed read's sectors before the LBA its result taskfile names
         * left the bounce only through this copy (engine proven stopped:
         * EH owns only an idle master). */
        d->xfer_sectors = n;
        if (e && !write && c->dma.bounced && c->eh_failed && c->eh_dev == d && c->eh_qc.lba_valid &&
            c->eh_qc.lba > lba && c->eh_qc.lba < lba + n)
            memcpy(buf, c->dma.bounce, (size_t)(c->eh_qc.lba - lba) * 512);
        ata_dma_finish(c, buf, write, !e);
        disarm(c);
        d->elapsed_ms = now(c) - start;
        if (!e) {
            d->block.stats.dma++;
            if (!c->dma_completion_logged) {
                c->dma_completion_logged = true;
                uint64_t us = first_start ? (ktime_cycles()-first_start)*1000/g_tsc_per_ms : d->elapsed_ms*1000;
                klog("[ata%u] dma first-completion unit=%u elapsed_us=%u",
                    c->index, d->unit, us>UINT32_MAX ? UINT32_MAX : (uint32_t)us);
            }
            d->dma_requests++; d->dma_bytes += n * 512;
            if (c->dma.bounced) d->dma_bounces++;
            if (!write && proc_launch_dma_read) proc_launch_dma_read(n * 512, d->elapsed_ms, c->dma.bounced);
        }
        return e;
    }
    for (unsigned i = 0; i < n && !e;) {
        unsigned sectors = multiple ? d->multiple_sectors : 1;
        if (sectors > n - i) sectors = n - i;
        /* 9.6: first WRITE DRQ is NOT accompanied by INTRQ. All READ
         * blocks and subsequent WRITE blocks require an IRQ. */
        if (!write || i) {
            e = wait_irq(d, &sequence, start, deadline);
            /* f1-92, ATA-6 9.5/9.6: the drive asserts INTRQ only with BSY=0
             * (DRQ for a block, or the error/end status). A BSY snapshot is
             * an early or stale edge; the DRQ poll below waits for the real
             * block, which is the data phase (status 58h), never a fault. */
            if (!e && (c->irq_status & ATA_BSY)) early_irq(d, "pio", c->irq_status, 0);
        }
        if (!e)
            e = poll_status(d, start, deadline, ATA_DRQ, 0);
        if (!e)
            e = transfer_block(d, buf + i * 512, sectors, write, start, deadline);
        if (!e) d->xfer_sectors = i + sectors;  /* fx-ataerr round 2: whole blocks moved */
        i += sectors;
        if (!e && i < n)
            task_yield();
    }
    if (!e && write) {
        e = wait_irq(d, &sequence, start, deadline);
        if (!e && (c->irq_status & ATA_BSY)) early_irq(d, "pio", c->irq_status, 0);
    }
    if (!e)
        e = poll_status(d, start, deadline, 0, ATA_DRQ);
    disarm(c);
    d->elapsed_ms = now(c) - start;
    if (!e) d->block.stats.pio++;
    return e;
}

#include "ata_eh_sff.inc"

static int ata_transfer(struct blkdev *b, uint64_t lba, uint32_t n, void *buf, bool write)
{
    if (hardware_check_io_cancelled && hardware_check_io_cancelled()) return -FS_EAGAIN;
    int e = blkdev_range(b, lba, n);
    size_t bytes = (size_t)n * BLKDEV_SECTOR_SIZE;
    if (e || !buf || bytes / BLKDEV_SECTOR_SIZE != n)
        return e ? e : -FS_EINVAL;
    struct ata_device *d = b->ctx;
    struct ata_channel *c = d->channel;
    ata_lock(c);
    bool addin=ata_addin_match(c->pci);
    /* Recheck after sleeping behind a failed request. No port write on
     * invalid/quarantined requests, including requests queued on a sibling. */
    e = blkdev_range(b, lba, n);
    if (!e && (!d->identified || c->stopped || c->quiescing))
        e = -FS_EQUARANTINED;
    if(!e && addin && (!d->raid_checked || d->raid_member)) e=-FS_EQUARANTINED;
    if (!e && write && b->identity_guard) {
        uint8_t id[512];
        bool was=c->eh_mode; c->eh_mode=true;
        e=eh_revalidate(d,id) ? -FS_EIO : 0;
        c->eh_mode=was;
        if(e)b->quarantined=true;
    }
    uint8_t *p = buf;
    uint32_t completed = 0;
    while (!e && n) {
        /* f1-92: a cancelled or out-of-budget request stops here, between
         * commands, with no port access; an issued command always ends on
         * the device's own terms. */
        if (request_interrupted()) { e = -FS_EAGAIN; break; }
        uint32_t chunk = n > BLKDEV_READ_SECTORS ? BLKDEV_READ_SECTORS : n;
        uint64_t started = now(c);
        /* fx-ataerr: a failed command goes through libata's EH (autopsy,
         * reset/revalidation, speed-down) and is retried as the SCSI
         * midlayer retries a failed sd command; a media error fails this
         * request only. Transfer mode changes by libata's speed-down rules,
         * except the f1-92 PIO repeat after unlatched timing (fx-vmdma). */
        uint32_t good = 0;
        e = eh_command(d, lba, chunk, p, write, &good);
        if (d->issued && request_interrupted()) {
            if (d->interrupted_inflight != UINT32_MAX) d->interrupted_inflight++;
            if (record_due(d->interrupted_inflight))
                klog("[ata%u] interrupted_inflight unit=%u command=%02x result=%d elapsed_ms=%llu count=%u",
                     c->index, d->unit, d->command, e, now(c) - started, d->interrupted_inflight);
        }
        if (e) {
            completed += good;
            break;
        }
        completed += chunk;
        lba += chunk;
        n -= chunk;
        p += chunk * BLKDEV_SECTOR_SIZE;
        if (n)
            task_yield();
    }
    ata_unlock(c);
    /* fx-ataerr round 2: the sectors before the bad one completed (sd's
     * good_bytes; the earlier chunks of this request included). */
    if (e == -FS_EIO && completed && blk_request_partial) blk_request_partial(completed);
    return e;
}

static int ata_read(struct blkdev *b, uint64_t lba, uint32_t n, void *buf)
{
    return ata_transfer(b, lba, n, buf, false);
}
static int ata_write(struct blkdev *b, uint64_t lba, uint32_t n, const void *buf)
{
    return ata_transfer(b, lba, n, (void *)buf, true);
}
static int flush_command(struct ata_device *d)
{
    struct ata_channel *c = d->channel;
    /* 8.12.8 permits >30 s; f1-acceptance sets a 60 s flush limit. */
    uint64_t start = now(c), deadline = start + ATA_FLUSH_MS;
    uint32_t sequence;
    d->issued = false;
    int e = select_device(d, start, deadline, 0);
    if (!e) {
        device_control(c, (uint8_t)(c->control_shadow & ~ATA_NIEN));
        d->write_commands++;
        e = issue(d, d->flush_ext ? 0xea : 0xe7, start, &sequence);
    }
    if (!e)
        e = wait_irq(d, &sequence, start, deadline);
    if (!e)
        e = poll_status(d, start, deadline, 0, ATA_DRQ);
    disarm(c);
    d->elapsed_ms = now(c) - start;
    return e;
}
static int ata_flush(struct blkdev *b)
{
    if (hardware_check_io_cancelled && hardware_check_io_cancelled()) return -FS_EAGAIN;
    struct ata_device *d = b->ctx;
    struct ata_channel *c = d->channel;
    if(c->sata && !c->sata_sff && sata_native_flush)return sata_native_flush(d);
    ata_lock(c);
    bool addin=ata_addin_match(c->pci);
    int e = b->quarantined || c->stopped || c->quiescing ? -FS_EQUARANTINED : 0;
    if(!e && addin && (!d->raid_checked || d->raid_member)) e=-FS_EQUARANTINED;
    if (!e && b->identity_guard) {
        uint8_t id[512];
        bool was=c->eh_mode; c->eh_mode=true;
        e=eh_revalidate(d,id) ? -FS_EIO : 0;
        c->eh_mode=was;
        if(e)b->quarantined=true;
    }
    /* fx-ataerr: FLUSH under libata EH (not ATA_QCFLAG_IO): a device error
     * is reported at once (cached data was lost), anything else is reset,
     * retried inside EH (ata_eh_maybe_retry_flush) and by the midlayer. */
    for (unsigned retries = 0; !e;) {
        eh_begin(c, false, true);
        e = flush_command(d);
        if (!e || !c->eh_failed || c->stopped) { c->eh_mode = false; break; }
        uint8_t command = d->command;
        bool retry = eh_session(d, true);
        c->eh_mode = false;
        e = eh_retry_budget(d, &retries, retry, command, ATA_EH_SD_MAX_RETRIES);
        if (e) break;
    }
    ata_unlock(c);
    return e;
}

/* G11 (docs/design/power-policy.md): ATA/ATAPI-6 8.14 IDLE (E3h) with the
 * standby timer in the Count register, a non-data command. Only on a fixed
 * disk whose IDENTIFY word 82 bit 3 advertises the Power Management feature
 * set. An ABRT is that disk's refusal (recorded, the channel stays in
 * service); any other failure keeps the whole-channel quarantine rule. The
 * drive returns to Active by itself at the next media access. */
int ata_standby_timer(struct ata_device *d, uint8_t count)
{
    struct ata_channel *c = d->channel;
    if(c->sata)return -FS_EOPNOTSUPP;
    if (!d->identified || d->atapi || !d->power_mgmt) return -FS_EOPNOTSUPP;
    if (hardware_check_io_cancelled && hardware_check_io_cancelled()) return -FS_EAGAIN;
    ata_lock(c);
    bool addin = ata_addin_match(c->pci);
    int e = d->block.quarantined || c->stopped || c->quiescing ? -FS_EQUARANTINED : 0;
    if (!e && addin && (!d->raid_checked || d->raid_member)) e = -FS_EQUARANTINED;
    if (!e) {
        uint64_t start = now(c), deadline = start + ATA_COMMAND_MS;
        uint32_t sequence;
        d->issued = false;
        e = select_device(d, start, deadline, 0);
        if (!e) {
            device_control(c, (uint8_t)(c->control_shadow & ~ATA_NIEN));
            reg_write(c, 2, count);
            e = issue(d, 0xe3, start, &sequence);
        }
        if (!e) e = wait_irq_result(d, &sequence, start, deadline, ATA_CLASSIFY_ABORT);
        if (!e) e = poll_status_result(d, start, deadline, 0, ATA_DRQ, ATA_CLASSIFY_ABORT);
        disarm(c);
        d->elapsed_ms = now(c) - start;
        if (e == 1) { d->error = 0x04; e = -FS_EOPNOTSUPP; }
    }
    d->standby_refused = e == -FS_EOPNOTSUPP;
    if (!e) d->standby_count = count;
    ata_unlock(c);
    return e;
}
int ata_standby_timer_all(uint32_t seconds, struct ata_standby_result *out)
{
    uint32_t applied;
    uint8_t count = ata_standby_count(seconds, &applied);
    *out = (struct ata_standby_result){0, 0, applied, 0};
    unsigned fixed = 0;
    if (!ata_storage) return 0;
    for (unsigned i = 0; i < ATA_CHANNELS; i++) for (unsigned u = 0; u < ATA_DEVICES; u++) {
        struct ata_channel *c = &channels[i];
        struct ata_device *d = &c->devices[u];
        if (!c->ops || !d->identified || d->atapi) continue;
        fixed++;
        int e = ata_standby_timer(d, count);
        if (!e) out->disks++;
        else { out->refused++; if (!out->error) out->error = e; }
        klog("[ata%u] standby_timer unit=%u count=%u seconds=%u result=%d", c->index, u, count, applied, e);
    }
    return (int)fixed;
}

/* ATA-6 STANDBY IMMEDIATE E0h / IDLE IMMEDIATE E1h. No SRST and no
 * allocation/claim retirement; ordinary I/O waits at channel admission. */
static bool power_asleep[ATA_CHANNELS][ATA_DEVICES];
static bool power_context_lost;
void ata_power_context_lost(void){power_context_lost=true;}
bool ata_power_resume_ready(void)
{
    if (!ata_storage) return true;
    for (unsigned i = 0; i < ATA_CHANNELS; i++) {
        struct ata_channel *c = &channels[i];
        if (!c->discovered || c->hotplug) continue;   /* fx-cardbus: the PC Card stage's */
        if(c->sata)return false; /* no unqualified suspend context replay */
        if (c->stopped || c->quiescing || !ata_addin_power_ready(c)) return false;
        for (unsigned u = 0; u < ATA_DEVICES; u++) {
            struct ata_device *d = &c->devices[u];
            if (d->present && (!d->identified || d->block.quarantined || d->power_sleep_refused ||
                (!d->atapi && !d->power_mgmt))) return false;
        }
    }
    return true;
}
static int ata_power_command(struct ata_device *d, uint8_t command)
{
    struct ata_channel *c = d->channel;
    uint64_t start = now(c), end = start + ATA_COMMAND_MS;
    uint32_t sequence;
    d->issued = false;
    /* fx-dosvideo: a packet unit restores its UDMA mode with SET FEATURES
     * too; its selection never waits for DRDY (packet_select). */
    int e = d->atapi ? packet_select(d, start, end) : select_device(d, start, end, 0);
    if (!e) {
        device_control(c, command == 0xef ? c->control_shadow | ATA_NIEN : (uint8_t)(c->control_shadow & ~ATA_NIEN));
        if (command == 0xef) {
            reg_write(c, 1, 3);
            reg_write(c, 2, (uint8_t)(!d->dma_enabled && d->pio_timing.count ?
                                     0x08 | d->pio_mode : ata_dma_xfer(d)));
        }
        if(command==0xc6)reg_write(c,2,d->multiple_sectors);
        if(command==0xe3)reg_write(c,2,d->standby_count);
        e = issue(d, command, start, &sequence);
    }
    if (!e && command != 0xef) e = wait_irq_result(d, &sequence, start, end, ATA_CLASSIFY_ABORT);
    if (!e) e = poll_status_result(d, start, end, 0, ATA_DRQ, ATA_CLASSIFY_ABORT);
    disarm(c);
    if (e==1) {d->power_sleep_refused=true;e=-FS_EOPNOTSUPP;}
    return e;
}
static int ata_power_restore_device(struct ata_device *d, bool asleep)
{
    struct ata_channel *c = d->channel;
    if (c->stopped || c->quiescing) return -FS_EQUARANTINED;
    int e = asleep ? ata_power_command(d, 0xe1) : 0;
    if (!e && power_context_lost && d->power_timing_valid) e = ata_chipset_restore(d);
    if (!e && power_context_lost && (d->dma_enabled || (d->pio_timing.count && d->pio_iordy)))
        e = ata_power_command(d, 0xef);
    if (!e && power_context_lost && !d->atapi && d->multiple_sectors) e = ata_power_command(d, 0xc6);
    if (!e && power_context_lost && !d->atapi) e = ata_power_command(d, 0xe3);
    if (e && power_context_lost) {
        /* A partially restored timing/mode is not a qualified PIO fallback.
         * Contain it before ordinary I/O can leave the channel sleep fence. */
        for (unsigned u = 0; u < ATA_DEVICES; u++) c->devices[u].dma_enabled = false;
        if (!c->stopped) {
            c->fault_cause = "power_mode_restore";
            (void)failure(d, now(c), alternate(c));
        }
    }
    return e;
}
int ata_power_resume(void)
{
    if (!ata_storage) return 0;
    int first = 0;
    for (unsigned i = 0; i < ATA_CHANNELS; i++) {
        struct ata_channel *c = &channels[i];
        if (!c->sleeping || c->hotplug) continue;
        ata_lock(c);
        int restore=ata_addin_power_restore(c);
        if(restore && !first)first=restore;
        if(restore && !c->stopped)(void)failure(&c->devices[0],now(c),alternate(c));
        for (unsigned u = 0; u < ATA_DEVICES; u++) {
            struct ata_device *d=&c->devices[u];
            if(!power_asleep[i][u] && !(power_context_lost && d->identified && d->present))continue;
            int e=restore;
            if(!e)e=ata_power_restore_device(d,power_asleep[i][u]);
            if (e && !first) first = e;
            power_asleep[i][u] = false;
        }
        c->sleeping = false; c->sleep_owner = NULL;
        ata_unlock(c);
    }
    power_context_lost=false;
    return first;
}
int ata_power_suspend(void)
{
    if (!ata_storage) return 0;
    if (!ata_power_resume_ready()) return -FS_EOPNOTSUPP;
    int e = 0;
    for (unsigned i = 0; !e && i < ATA_CHANNELS; i++) {
        struct ata_channel *c = &channels[i];
        if (!c->discovered || c->hotplug) continue;
        for (unsigned u = 0; !e && u < ATA_DEVICES; u++) {
            struct ata_device *d = &c->devices[u];
            if (d->identified && !d->atapi) e = ata_flush(&d->block);
        }
        if (e) break;
        ata_lock(c);
        e=ata_addin_power_save(c);
        if(e){ata_unlock(c);break;}
        c->sleep_owner = g_current; c->sleeping = true;
        for (unsigned u = 0; !e && u < ATA_DEVICES; u++) {
            struct ata_device *d = &c->devices[u];
            if (!d->identified || d->atapi) continue;
            /* Also wake a disk whose standby command returned uncertain. */
            power_asleep[i][u] = true;
            e = ata_power_command(d, 0xe0);
        }
        ata_unlock(c);
    }
    if (e) { int r = ata_power_resume(); return r ? r : e; }
    return 0;
}

/* Emergency recorder: no mutex, scheduler, DMA, logging or command replay.
 * Panic holds IF clear. Refuse a channel whose former owner/phase is unknown.
 * A finite port-poll budget also works when timer interrupts have stopped. */
static int emergency_poll(struct ata_channel *c, uint8_t required) {
    for (unsigned i=0;i<200000;i++) {
        uint8_t status=alternate(c);
        if (!(status&ATA_BSY)) {
            if (!status || status==0xff || (status&(ATA_ERR|ATA_DF))) return -FS_EIO;
            if ((status&ATA_DRDY) && (status&ATA_DRQ)==required) return 0;
        }
    }
    return -FS_EIO;
}
static int ata_emergency_write(struct blkdev *b,uint64_t lba,const void *data) {
    struct ata_device *d=b->ctx;struct ata_channel *c=d->channel;
    if (ata_addin_match(c->pci) || (read_eflags()&0x200) || !data || blkdev_range(b,lba,1) || !d->identified || d->atapi ||
        c->stopped || c->quiescing || c->active || c->mutex.owner || c->dma.armed)
        return -FS_EBUSY;
    if (c->dma.ops && ((c->dma.ops->in8(c->dma.ctx,c->dma.base)&1) ||
        (c->dma.ops->in8(c->dma.ctx,c->dma.base+2)&ATA_BM_ACTIVE))) return -FS_EBUSY;
    uint8_t status=alternate(c);
    /* Discovery can leave an absent slave selected (status zero). An idle
     * channel may select the known target; a busy/data/fault phase may not. */
    if (status==0xff || (status&(ATA_BSY|ATA_DRQ|ATA_DF))) return -FS_EBUSY;
    uint8_t control=c->control_shadow;
    device_control(c,control|ATA_NIEN);
    reg_write(c,6,(uint8_t)(0xe0|(d->unit<<4)|(d->lba48 ? 0 : (lba>>24)&15)));
    for (unsigned i=0;i<4;i++) (void)alternate(c);
    int e=emergency_poll(c,0);
    if (!e) {
        if (d->lba48) {
            reg_write(c,1,0);reg_write(c,2,0);reg_write(c,3,(uint8_t)(lba>>24));
            reg_write(c,4,(uint8_t)(lba>>32));reg_write(c,5,(uint8_t)(lba>>40));
        }
        reg_write(c,1,0);reg_write(c,2,1);reg_write(c,3,(uint8_t)lba);
        reg_write(c,4,(uint8_t)(lba>>8));reg_write(c,5,(uint8_t)(lba>>16));
        d->write_commands++;
        reg_write(c,7,d->lba48 ? 0x34 : 0x30);
        for (unsigned i=0;i<4;i++) (void)alternate(c);
        e=emergency_poll(c,ATA_DRQ);
        if (!e) {
            for (unsigned i=0;i<256;i++) c->ops->out16(c->port_ctx,c->base,fs_rd16((const uint8_t *)data+i*2));
            for (unsigned i=0;i<4;i++) (void)alternate(c);
            e=emergency_poll(c,0);
        }
        if (!e && b->write_cache_state!=BLKDEV_CACHE_DISABLED) {
            d->write_commands++;
            reg_write(c,7,d->flush_ext ? 0xea : 0xe7);
            for (unsigned i=0;i<4;i++) (void)alternate(c);
            e=emergency_poll(c,0);
        }
    }
    /* An uncertain command is terminal here. Panic will halt immediately. */
    (void)reg_read(c,7);device_control(c,control);
    return e;
}

static bool channel_fence_master(struct ata_channel *c, bool device_present, bool *master_contained)
{
    if (!c)
        return false;
    if(c->sata && sata_native_fence) {
        bool idle=sata_native_fence(c);
        if(master_contained)*master_contained=idle;
        return idle;
    }
    c->quiescing = true;            /* rejects even submissions queued on the mutex */
    device_control(c, c->control_shadow | ATA_NIEN);
    kwait_wake_all(&c->wait);        /* an issued waiter aborts, never issues another command */
    bool master_idle = ata_dma_stop(c);
    if (!master_idle) ata_dma_revoke(c);
    /* ata_dma_revoke clears PCI bus mastering and verifies it by readback
     * (it halts when it cannot); without a configuration address it writes
     * nothing, and the master is then not proved contained. */
    if (master_contained) *master_contained = master_idle || c->dma.pci_config;
    /* No queued driver callbacks exist. An uncertain busy device/master
     * cannot supply a release proof; quarantine retains its claims. A
     * channel discovery found empty has no device to read: its floating
     * status (FFh) is not BSY|DRQ (review 4, finding 4). */
    bool idle = !c->active && !c->mutex.owner && master_idle && !c->stopped &&
                (!device_present || !(alternate(c) & (ATA_BSY | ATA_DRQ)));
    if (c->native) {
        if (c->native_irq) {
            if (idle && c->native_irq_attached) {
                if (irq_chain_remove(c->irq, ata_pci_interrupt, owners[c->index])) idle = false;
                else c->native_irq_attached = false;
            }
        } else {
            if (idle) irq_set_handler(c->irq, 0); /* no callback outlives a released claim */
            else pic_mask(c->irq);  /* failed idle proof: quarantine containment */
        }
    }
    return idle;
}
static bool channel_fence(struct ata_channel *c, bool device_present)
{ return channel_fence_master(c, device_present, NULL); }
bool ata_channel_idle(struct ata_channel *c) { return channel_fence(c, true); }
/* A channel discovery found empty (no present device, QEMU's secondary
 * channel, a laptop's unused connector): bus mastering and the interrupt
 * source are still stopped, the status register is not consulted. */
bool ata_channel_fence_empty(struct ata_channel *c) { return channel_fence(c, false); }

/* T23 c42f556e (review 3, finding 3): the power path's storage fence.
 * Every discovered channel stops taking submissions (quiescing rejects even
 * those queued on the mutex), masks its interrupt and stops or revokes bus
 * mastering, without waiting on a stuck owner; a channel with a present
 * device that cannot prove itself idle is quarantined with its claims; a
 * confirmed-empty channel is fenced without reading its floating status
 * (review 4, finding 4). 0 when every channel proved idle, -FS_EBUSY
 * otherwise. Terminal for the boot, as the orderly shutdown's device stop is. */
/* fx-hlautorun (beta-img13 trial): an ATAPI READ(10) that outlived its
 * deadline stopped the CD-ROM's channel (failure() above); the orderly
 * power-off from the logon screen then failed with EBUSY (16) because a
 * stopped channel could never prove itself idle here, for the rest of the
 * boot. A stopped channel runs no command: failure() set nIEN, masked or
 * quarantined its interrupt and claims, and the fence below stops or
 * revokes its bus master. When it holds only packet devices (read-only, no
 * write cache whose data the power-off could lose) and no task still owns
 * it, it is contained, which is what soft-off needs. A stopped channel with
 * a fixed disk, a channel still owned or active, or a live channel whose
 * device stays BSY/DRQ keeps refusing, as before. */
static uint32_t power_refused = UINT32_MAX;
static const char *power_refused_cause;
uint32_t ata_power_refused_channel(const char **cause)
{
    if (cause) *cause = power_refused_cause;
    return power_refused;
}
int ata_channel_power_fence(struct ata_channel *c)
{
    if (!c) return -FS_EBUSY;
    if(c->sata && sata_native_power_fence) {
        if(sata_native_power_fence(c))return 0;
        power_refused=c->index;power_refused_cause="sata_fence";return -FS_EBUSY;
    }
    bool present = false, fixed = false;
    for (unsigned u = 0; u < ATA_DEVICES; u++) {
        present |= c->devices[u].present;
        fixed |= c->devices[u].present && !c->devices[u].atapi;
    }
    bool faulted = c->stopped, master = false;
    if (channel_fence_master(c, present, &master)) return 0;
    const char *cause = c->active ? "active" : c->mutex.owner ? "owner" : !master ? "bus_master" :
        !faulted ? "device_busy" : fixed ? "stopped_disk" : NULL;
    if (!cause) {
        klog("[ata%u] power fence contained cause=stopped_packet status=%02x", c->index, alternate(c));
        return 0;
    }
    power_refused = c->index; power_refused_cause = cause;
    klog("[ata%u] power fence refused cause=%s stopped=%u status=%02x", c->index, cause, faulted, alternate(c));
    return -FS_EBUSY;
}
/* Read-only preflight for call 73 (no lock, no register access): the
 * channel the fence will refuse whatever happens, a stopped channel with a
 * fixed disk. Transient owners or BSY phases are not predicted. */
int ata_power_quiesce_blocked(uint32_t *channel)
{
    if (!ata_storage) return 0;
    for (unsigned i = 0; i < ATA_CHANNELS; i++) {
        const struct ata_channel *c = &channels[i];
        if (!c->discovered || !c->stopped) continue;
        for (unsigned u = 0; u < ATA_DEVICES; u++)
            if (c->devices[u].present && !c->devices[u].atapi) { if (channel) *channel = i; return -FS_EBUSY; }
    }
    return 0;
}
int ata_power_quiesce(void)
{
    if (!ata_storage) return 0;
    int e = 0;
    /* Each attempt names its own refusal: the first channel that refused. */
    uint32_t first = UINT32_MAX; const char *first_cause = NULL;
    for (unsigned i = 0; i < ATA_CHANNELS; i++) {
        struct ata_channel *c = &channels[i];
        if (!c->discovered) continue;
        if (ata_channel_power_fence(c)) {
            e = -FS_EBUSY;
            if (first == UINT32_MAX) { first = power_refused; first_cause = power_refused_cause; }
        }
    }
    power_refused = first; power_refused_cause = first_cause;
    return e;
}
bool ata_registry_idle(int handle, gen_t generation)
{
    if(sata_native_registry_idle) {
        int result=sata_native_registry_idle(handle,generation);
        if(result>=0)return result!=0;
    }
    if (!ata_storage) return false;
    bool matched=false, idle=true;
    for (unsigned i = 0; i < ATA_CHANNELS; i++) {
        struct ata_channel *c = &channels[i];
        if(!c->native) continue;
        bool owns=(c->dma.claim==handle && gen_matches(c->dma.generation,generation)) ||
            (c->addin_claim==handle && gen_matches(c->addin_generation,generation));
        for (unsigned j = 0; j < 3; j++)
            if(c->claims[j]==handle && gen_matches(c->generations[j],generation)) owns=true;
        if(owns) {
            matched=true;
            if(!(c->quiescing && c->mmio_phys && !c->mmio) && !ata_channel_idle(c)) idle=false;
        }
    }
    if(matched && idle) for(unsigned i=0;i<ATA_CHANNELS;i++) {
        struct ata_channel *c=&channels[i];
        if(c->native && c->mmio && c->addin_claim==handle && gen_matches(c->addin_generation,generation)) {
            volatile uint8_t *mapped=c->mmio;
            vmm_revoke_mmio((void *)mapped,0x4000);
            for(unsigned j=0;j<ATA_CHANNELS;j++) if(channels[j].mmio==mapped) channels[j].mmio=0;
        }
    }
    return matched && idle;
}

static int claim_channel(struct ata_channel *c, unsigned index)
{
    const enum res_type types[3] = { RES_PORT, RES_PORT, RES_IRQ };
    uint32_t starts[3] = { c->base, c->control, c->irq };
    uint32_t ends[3] = { c->base + 8u, c->control + 1u, c->irq + 1u };
    if (c->native_irq) { starts[1] -= 2; ends[1] = starts[1] + 4; }
    for (unsigned i = 0; i < 3; i++) {
        if(c->mmio_phys && i<2) {
            c->claims[i]=c->addin_claim;c->generations[i]=c->addin_generation;continue;
        }
        if(ata_addin_match(c->pci) && i<2) {
            if(c->claims[i]<0) return -FS_EINVAL;
            continue; /* Both channels were claimed before any clock mutation. */
        }
        int h = registry_claim(types[i], starts[i], ends[i], owners[index], i == 2 && c->native_irq);
        if (h < 0) {
            /* Partial claims may include retained add-in aliases. Keep
             * this conservative quarantine policy; conflict causes no I/O. */
            for (unsigned j = 0; j < i; j++)
                registry_quarantine(c->claims[j], c->generations[j]);
            return h;
        }
        c->claims[i] = h;
        c->generations[i] = registry_get((unsigned)h)->generation;
    }
    return 0;
}

static int ata_bind_resources(struct ata_channel *c, unsigned index)
{
    const struct pci_func *selected = 0;
    unsigned local=index;
    if(index>=2) {
        unsigned slot=2;
        for(unsigned j=0;j<pci_count();j++) {
            const struct pci_func *p=pci_get(j);
            bool sata=sata_native_match && sata_native_match(p);
            if(!ata_addin_match(p) && !sata) continue;
            unsigned n=sata ? sata_native_channels(p) : ata_addin_channels(p);
            if(index>=slot && index<slot+n) {
                if(!sata && slot+n>ATA_CHANNELS) return -FS_EOPNOTSUPP;
                selected=p;local=index-slot;break;
            }
            slot+=n;
        }
        if(!selected) return -FS_EOPNOTSUPP;
    }
    if(index<2)
    for (unsigned j = 0; j < pci_count(); j++) {
        const struct pci_func *p = pci_get(j);
        if(ata_addin_match(p)) continue;
        if(sata_native_match && sata_native_match(p)) continue;
        if (p->class_code != 1 || p->subclass != 1 || (p->header_type & 0x7f)) continue;
        if (selected) return -FS_EBUSY; /* never probe an ambiguous legacy alias */
        selected = p;
    }
    if (!selected) {
        /* ICH combined/compatibility mode is owned by the SATA function.
         * Do not probe its taskfile a second time as an ISA controller. */
        if(index<2 && sata_match)for(unsigned j=0;j<pci_count();j++) {
            const struct pci_func *p=pci_get(j);const struct sata_id *id=sata_match(p);
            if(id && id->kind==SATA_ICH && !(p->prog_if&(1u<<(2*index))))return -FS_EOPNOTSUPP;
        }
        return 0;
    }
    if(sata_native_match && sata_native_match(selected)) {
        c->pci=selected;c->chipset.channel=local;return 0;
    }
    struct ata_resources r;
    bool native_irq = ata_addin_match(selected) || !!(selected->prog_if & (1u << (2 * local)));
    int e = ata_pci_resources(selected, local, native_irq && pci_irq_routed(selected), &r);
    if (e) return e;
    c->pci = selected; c->native_irq = r.native_irq;
    c->base = r.base; c->control = r.control; c->irq = r.irq;
    c->mmio_phys=r.mmio;
    c->addin_base=(uint16_t)(r.bm-8*local);
    c->chipset.channel=local;
    return 0;
}

static int addin_claim(struct ata_channel *c)
{
    if(!ata_addin_match(c->pci)) return 0;
    for(unsigned i=0;i<c->index;i++) if(channels[i].pci==c->pci && channels[i].addin_claim>=0) {
        struct ata_channel *peer=&channels[i];
        if(peer->stopped) return -FS_EQUARANTINED;
        c->addin_claim=peer->addin_claim;c->addin_generation=peer->addin_generation;
        for(unsigned k=0;k<2;k++) {c->claims[k]=peer->peer_claims[k];c->generations[k]=peer->peer_generations[k];}
        c->mmio=peer->mmio; return 0;
    }
    unsigned base=c->mmio_phys ? c->mmio_phys : c->addin_base;
    unsigned size=c->mmio_phys ? 0x4000 : c->pci->vendor==0x1103 ? 256 : 64;
    int h=registry_claim(c->mmio_phys ? RES_MMIO : RES_PORT,base,base+size,owners[c->index],false);
    if(h<0) return h;
    c->addin_claim=h;c->addin_generation=registry_get((unsigned)h)->generation;
    if(!c->mmio_phys) {
        int error=0;
        for(unsigned ch=0;ch<ata_addin_channels(c->pci) && !error;ch++) {
            struct ata_resources r;
            error=ata_addin_resources(c->pci,ch,true,&r);
            for(unsigned k=0;k<2 && !error;k++) {
                unsigned start=k ? r.control-2u : r.base, size=k ? 4 : 8;
                int handle=registry_claim(RES_PORT,start,start+size,owners[c->index+ch],false);
                if(handle<0) {error=handle;break;}
                gen_t gen=registry_get((unsigned)handle)->generation;
                if(ch) {c->peer_claims[k]=handle;c->peer_generations[k]=gen;}
                else {c->claims[k]=handle;c->generations[k]=gen;}
            }
        }
        if(error) {
            for(unsigned k=0;k<2;k++) {
                if(c->claims[k]>=0) registry_quarantine(c->claims[k],c->generations[k]);
                if(c->peer_claims[k]>=0) registry_quarantine(c->peer_claims[k],c->peer_generations[k]);
            }
            registry_quarantine(h,c->addin_generation);return error;
        }
    }
    if(c->mmio_phys) {
        c->mmio=vmm_map_mmio(c->mmio_phys,0x4000,true);
        if(!c->mmio) {registry_quarantine(h,c->addin_generation);return -FS_ENOMEM;}
    }
    return 0;
}
static int activate_once(int h, gen_t generation)
{
    const struct resource *r=h>=0 ? registry_get((unsigned)h) : 0;
    return r && r->generation==generation && r->state==RS_ACTIVE ? 0 : registry_activate(h,generation);
}

int ata_init(void)
{
    if (!ata_storage) return -ENOMEM;
    if (initialized)
        return 0;
    if (!(read_eflags() & 0x200) || !g_current)
        return -FS_EINVAL;
    int e = kwork_init();
    if (e)
        return e;
    initialized = true;
    unsigned slots=2;
    for(unsigned j=0;j<pci_count();j++) {
        const struct pci_func *p=pci_get(j);
        bool sata=sata_native_match && sata_native_match(p);
        if(!ata_addin_match(p) && !sata) continue;
        if(sata && sata_native_prepare)sata_native_prepare(p,slots);
        slots+=sata ? sata_native_channels(p) : ata_addin_channels(p);
        if(slots>ATA_CHANNELS) klog("[ata] pci=%04x:%04x bus=%u device=%u function=%u reason=channel_capacity limit=%u",
            p->vendor,p->device,p->bus,p->dev,p->fn,ATA_CHANNELS);
    }
    int found[ATA_CHANNELS] = {0};
    for (unsigned i = 0; i < ATA_CHANNELS; i++) {
        struct ata_channel *c = &channels[i];
        ata_channel_setup(c, i, &native_ops, 0);
        c->port_ctx=c;
        e = ata_bind_resources(c, i);
        if(!e && sata_native_match && sata_native_match(c->pci)) {
            e=sata_native_bind(c,c->pci,c->chipset.channel);
            if(e<0) {
                c->stopped=true;for(unsigned u=0;u<2;u++)c->devices[u].block.quarantined=true;
                klog("[ata%u] transport=sata pci=%04x:%04x port=%u error=%d",i,c->pci->vendor,c->pci->device,c->chipset.channel,e);
            }
            continue;
        }
        if(!e) e=addin_claim(c);
        if (!e) e = claim_channel(c, i);
        if (e) {
            klog("[ata%u] mode=pio unavailable=1 reason=resources error=%d", i, e);
            c->stopped = true;
            continue;
        }
        unsigned local=c->chipset.channel;
        if (c->pci) ata_chipset_init(&c->chipset, c->pci, local, &ata_native_config, 0);
        if(ata_addin_match(c->pci)) {c->addin_ops=&ata_addin_native_ops;c->addin_ctx=c;}
        ata_dma_attach(c, i);
        c->native = true;
        if (c->native_irq && !c->dma.ops) {
            failure(&c->devices[0], now(c), 0);
            continue;
        }
        /* Suppress inherited device INTRQ before opening the registered
         * line once. Requests thereafter gate only ATA-6 nIEN (7.8.6). */
        if (!c->stopped) {
            device_control(c, c->control_shadow | ATA_NIEN);
            if (c->native_irq) {
                if (registry_activate(c->claims[2], c->generations[2]) ||
                    irq_chain_add(c->irq, ata_pci_interrupt, owners[i])) {
                    failure(&c->devices[0], now(c), 0);
                    continue;
                }
                c->native_irq_attached = true;
            } else {
                irq_set_handler(c->irq, i ? secondary_irq : primary_irq);
                pic_unmask(c->irq);
            }
        }
        found[i] = ata_channel_discover(c);
    }
    /* No request worker or block device is published until ALL boot-only
     * timing transactions are finished, including shared PCI fields. */
    for (unsigned i = 0; i < ATA_CHANNELS; i++) channels[i].modes_published = true;
    for (unsigned i = 0; i < ATA_CHANNELS; i++) {
        struct ata_channel *c = &channels[i];
        if(c->sata) {
            if(!c->stopped && c->discovered) {
                bool present=false;for(unsigned u=0;u<2;u++)present|=c->devices[u].identified && !c->devices[u].block.quarantined;
                if(present && blk_queue_start(&c->requests)) {
                    c->stopped=true;for(unsigned u=0;u<2;u++)c->devices[u].block.quarantined=true;
                }
            }
            continue;
        }
        if (found[i] > 0 && !c->stopped) {
            if (blk_queue_start(&c->requests)) {
                klog("[storage] queue name=%s worker=unavailable",owners[i]);
                c->stopped=true;
                for (unsigned unit=0;unit<ATA_DEVICES;unit++) c->devices[unit].block.quarantined=true;
                continue;
            }
            for (unsigned j = 0; j < (c->native_irq ? 2u : 3u); j++)
                if (activate_once(c->claims[j], c->generations[j])) {
                    failure(&c->devices[0], now(c), alternate(c));
                    break;
                }
            if (!c->stopped && c->dma.claim >= 0 && activate_once(c->dma.claim, c->dma.generation))
                failure(&c->devices[0], now(c), alternate(c));
        }
        /* IDENTIFY completed before activation. IRQ source is off while
         * idle; each request enables it only after serialized selection. */
        klog("[ata%u] identified=%d quarantined=%u", i, found[i] > 0 ? found[i] : 0, c->stopped);
    }
    return 0;
}

struct ata_device *ata_device_get(unsigned channel, unsigned unit)
{
    if (!ata_storage || !initialized || channel >= ATA_CHANNELS || unit >= ATA_DEVICES)
        return 0;
    struct ata_device *d = &channels[channel].devices[unit];
    /* PnP discovery may identify a disabled optical unit; binding/mounting
     * must not publish it. Setup retains its boot optical dependency. */
    if (d->atapi && !(setup_mode && setup_mode()) && !system_admit(0x40100u + channel * 2 + unit, "ata-pio")) return 0;
    return d->identified && !d->block.quarantined && !d->channel->quiescing ? d : 0;
}

const struct ata_device *ata_inventory_get(unsigned channel, unsigned unit)
{
    if (!ata_storage || !initialized || channel >= ATA_CHANNELS || unit >= ATA_DEVICES) return 0;
    const struct ata_device *d = &channels[channel].devices[unit];
    return d->identified ? d : 0;
}

uint64_t ata_command_count(void)
{
    if (!ata_storage) return 0;
    uint64_t n = 0;
    for (unsigned i = 0; i < ATA_CHANNELS; i++)
        n += channels[i].commands;
    return n;
}

/* ---------------------------------------------------------------- hot plug */
/* fx-cardbus round 2 (ata.h; docs/design/pccard-cardbus.md 9): the channel of
 * a PC Card ATA function. pata_pcmcia (through the PC Card port's libata
 * facade) found its ports and line; this layer runs the channel as any other
 * PIO channel. The PC Card port holds the I/O window and the line, so the
 * channel is not native (no registry claim or PIC line of its own). */
static struct kmutex hotplug_mutex;
static bool hotplug_mutex_ready;
static bool hotplug_slot_free(const struct ata_channel *c)
{
    if (c->hotplug) return c->hotplug_free;
    /* a slot the boot scan left without hardware: no bus binding, claim,
     * discovery or request worker */
    return c->ops && c->stopped && !c->native && !c->discovered && !c->pci && !c->sata &&
        c->addin_claim < 0 && c->dma.claim < 0 && c->claims[0] < 0 && c->claims[1] < 0 && c->claims[2] < 0 &&
        !c->requests.worker;
}
int ata_hotplug_slot(void)
{
    if (!ata_storage || !initialized) return -FS_EBUSY;
    if (!hotplug_mutex_ready) { kmutex_init(&hotplug_mutex); hotplug_mutex_ready = true; }
    kmutex_lock(&hotplug_mutex);
    int slot = -FS_EBUSY;
    for (unsigned i = 0; i < ATA_CHANNELS; i++)
        if (hotplug_slot_free(&channels[i])) {
            /* taken: hotplug without hotplug_free until init or a release */
            channels[i].hotplug = true; channels[i].hotplug_free = false;
            slot = (int)i; break;
        }
    kmutex_unlock(&hotplug_mutex);
    return slot;
}
struct ata_channel *ata_hotplug_channel(unsigned index)
{ return ata_storage && index < ATA_CHANNELS ? &channels[index] : 0; }
int ata_hotplug_init(struct ata_channel *c, unsigned index, const struct ata_port_ops *ops, void *ctx,
                     uint16_t base, uint16_t control, unsigned irq)
{
    if (!c || index >= ATA_CHANNELS || !ops || !ops->in8 || !ops->out8 || !ops->in16 || !ops->out16 ||
        !ops->now_ms || !ops->deadline_ticks || !ops->delay_us || !base || !control || irq >= 16)
        return -FS_EINVAL;
    channel_init(c, index, ops, ctx);
    c->hotplug = true;
    c->base = base; c->control = control; c->irq = irq;
    /* no boot-only timing transaction follows: requests may run at once */
    c->modes_published = true;
    klog("[ata%u] pccard cmd=0x%x ctl=0x%x irq=%u", index, base, control, irq);
    return 0;
}
int ata_hotplug_discover(struct ata_channel *c)
{
    if (!c || !c->hotplug || c->discovered) return -FS_EINVAL;
    int found = ata_channel_discover(c);
    klog("[ata%u] pccard identified=%d", c->index, found);
    return found;
}
int ata_hotplug_start(struct ata_channel *c, const bool keep[ATA_DEVICES])
{
    if (!c || !c->hotplug || !c->discovered || c->stopped) return -FS_EINVAL;
    unsigned kept = 0;
    for (unsigned u = 0; u < ATA_DEVICES; u++) {
        struct ata_device *d = &c->devices[u];
        if (!d->identified) continue;
        if (!keep[u]) {
            /* pata_pcmcia's ghost slave (ata_dev_disable): never published */
            d->block.quarantined = true;
            klog("[ata%u] pccard unit=%u dropped (ghost of the master)", c->index, u);
            continue;
        }
        kept++;
    }
    if (!kept) return -FS_ENOENT;
    int e = blk_queue_start(&c->requests);
    if (e) {
        c->stopped = true;
        for (unsigned u = 0; u < ATA_DEVICES; u++) c->devices[u].block.quarantined = true;
    }
    return e;
}
void ata_hotplug_remove(struct ata_channel *c, bool surprise)
{
    if (!c || !c->hotplug || c->hotplug_free) return;
    /* Stop: the card is still powered, its write cache is flushed first
     * (Windows 98 Stop, Linux's ata_port_detach after a clean shutdown) */
    for (unsigned u = 0; !surprise && u < ATA_DEVICES; u++) {
        struct ata_device *d = &c->devices[u];
        if (c->discovered && !c->stopped && d->identified && !d->atapi && !d->block.quarantined)
            (void)ata_flush(&d->block);
    }
    for (unsigned u = 0; u < ATA_DEVICES; u++) {
        c->devices[u].block.quarantined = true;
        blk_queue_cancel_device(&c->requests, &c->devices[u].block);
    }
    ata_lock(c);
    c->quiescing = true;
    ata_unlock(c);
    /* blkreq.c: the worker ends once its cancelled requests completed */
    int e = 0;
    for (unsigned i = 0; i < 2000 && (e = blk_queue_destroy(&c->requests)); i++) task_sleep_ms(1);
    c->stopped = true;
    if (e) { klog("[ata%u] pccard removal: queue still busy, slot retained", c->index); return; }
    c->hotplug_free = true;
    klog("[ata%u] pccard removed surprise=%u", c->index, surprise);
}
int ata_hotplug_suspend(struct ata_channel *c)
{
    if (!c || !c->hotplug || c->hotplug_free || !c->discovered || c->stopped) return 0;
    int e = 0;
    for (unsigned u = 0; !e && u < ATA_DEVICES; u++) {
        struct ata_device *d = &c->devices[u];
        if (d->identified && !d->atapi && !d->block.quarantined) e = ata_flush(&d->block);
    }
    if (e) return e;
    ata_lock(c);
    c->sleep_owner = g_current; c->sleeping = true;
    for (unsigned u = 0; u < ATA_DEVICES; u++) {
        struct ata_device *d = &c->devices[u];
        if (!d->identified || d->atapi || d->block.quarantined) continue;
        int s = ata_power_command(d, 0xe0);
        if (s && s != -FS_EOPNOTSUPP) e = s;
    }
    ata_unlock(c);
    if (e) { ata_lock(c); c->sleeping = false; c->sleep_owner = NULL; ata_unlock(c); }
    return e;
}
int ata_hotplug_resume(struct ata_channel *c)
{
    if (!c || !c->hotplug || !c->sleeping) return 0;
    int first = 0;
    ata_lock(c);
    /* The socket was off: the card starts from its power-on defaults. */
    for (unsigned u = 0; u < ATA_DEVICES; u++) {
        struct ata_device *d = &c->devices[u];
        if (!d->identified || d->atapi || d->block.quarantined) continue;
        int e = ata_power_command(d, 0xe1);
        if (!e && d->multiple_sectors) e = ata_power_command(d, 0xc6);
        if (!e && d->power_mgmt) e = ata_power_command(d, 0xe3);
        if (e == -FS_EOPNOTSUPP) e = 0;
        if (e && !first) first = e;
    }
    c->sleeping = false; c->sleep_owner = NULL;
    ata_unlock(c);
    return first;
}
bool ata_hotplug_irq(struct ata_channel *c)
{
    if (!c || !c->hotplug) return false;
    bool waiting = c->active && c->request_generation && !c->stopped && !c->quiescing;
    ata_channel_irq(c);
    return waiting;
}
