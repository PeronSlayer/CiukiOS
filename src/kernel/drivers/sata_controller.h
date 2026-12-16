/* Private fx-sata transport boundary. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_SATA_CONTROLLER_H
#define CIUKI_SATA_CONTROLLER_H
#include <ciuki/registry.h>

#define SATA_CONFIG 6u
#define SATA_LEGACY 7u
#define SATA_DMA_BYTES 65536u
#define SATA_TABLE_BYTES 4096u
#define SATA_NO_DEVICE (-19)
#define SATA_TIMEOUT (-110)
#define SATA_PACKET 1
/* fx-ataerr round 2: sata_recover's outcomes as libata's ata_eh_recover
 * tells them apart (Linux v6.12 libata-eh.c, libata-core.c): the reset
 * itself failed (ata_eh_reset -> "reset failed, giving up"), or after a good
 * reset another device answered (ata_dev_reread_id/ata_dev_same_device ->
 * -ENODEV). A failed IDENTIFY or transfer mode after a good reset stays
 * -FS_EIO (ata_dev_revalidate's -EIO). */
#define SATA_RESET_FAILED (-1000)
#define SATA_CHANGED (-1001)
enum sata_kind { SATA_NONE, SATA_SIL, SATA_VIA, SATA_NV, SATA_SIS,
    SATA_ULI, SATA_SVW, SATA_PDC, SATA_ICH, SATA_AHCI };
struct sata_id { uint16_t vendor, device; enum sata_kind kind; unsigned ports; const char *name; };
struct sata_reg { unsigned bar, offset; };
struct sata_io {
    uint32_t (*read)(void *, unsigned bar, unsigned offset, unsigned width);
    void (*write)(void *, unsigned bar, unsigned offset, unsigned width, uint32_t);
    uint64_t (*now)(void *);
    int (*delay)(void *, unsigned microseconds);
    uint32_t (*guard)(void *);
    void (*unguard)(void *, uint32_t);
    /* Optional owner logger; called before cleanup, once per physical port. */
    void (*start_failed)(void *, unsigned port, const char *step, int error, uint64_t waited_ms);
};
struct sata_host {
    const struct pci_func *pci;
    const struct sata_id *id;
    const struct sata_io *io;
    void *ctx;
    uint32_t bar_bytes[6], required[6];
    uint32_t implemented;
    unsigned ports; /* AHCI max(CAP.NP+1, highest PI bit+1), otherwise table count */
    uint32_t irq_pending, hotplug_pending;
    uint32_t start_reported;
    bool configured, failed;
};
struct sata_port {
    struct sata_host *host;
    unsigned number, units, max_sectors;
    struct sata_reg tf[8], control, bm, bm2, scr;
    uint8_t *table, *bounce;
    uint32_t table_phys, bounce_phys;
    uint8_t status, error;
    uint8_t command;
    bool issued; /* current command crossed the hardware issue boundary */
    uint64_t commands;
    volatile uint32_t irq_status, errors;
    volatile bool gone;
    bool active, dma, frozen, stopped, reset_done, pata, starting;
    /* fx-ataerr (ata_eh.h): the last failed command's libata class as the
     * donor interrupt handlers record it (err_mask AC_ERR_*), whether the
     * donor freezes the port or asks a reset for it (eh_reset); the SATA
     * link speed limit (libata link->sata_spd_limit, 0 = none recorded)
     * and the last negotiated speed; UDMA modes EH has taken away. */
    uint32_t err_mask, spd_limit;
    bool eh_reset;
    uint8_t sata_spd, udma_off[2];
    /* fx-ataerr round 2: the failed command's result taskfile LBA
     * (libata-core.c ata_tf_read_block of what libahci.c ahci_qc_fill_rtf
     * takes from the D2H Register FIS, or libata-sff.c ata_sff_tf_read /
     * sata_svw.c k2_sata_tf_read from the taskfile, HOB for LBA48), valid
     * when the device ended the command with ERR or DF; moved: the sectors
     * that crossed the link before the error (whole PIO blocks; a DMA or
     * AHCI command counts all, libata reports no residual for ATA). */
    bool lba_valid;
    uint64_t lba;
    uint32_t moved;
};
const struct sata_id *sata_match(const struct pci_func *);
const struct sata_id *sata_id_at(unsigned);
/* Pure planning: no reads or writes before all resource extents are owned. */
int sata_host_plan(struct sata_host *, const struct pci_func *, const uint32_t sizes[6],
                   const struct sata_io *, void *);
int sata_host_configure(struct sata_host *);
void sata_start_failed(struct sata_host *, unsigned port, const char *step, int error, uint64_t started_ms);
int sata_port_layout(struct sata_port *, struct sata_host *, unsigned);
int sata_port_start(struct sata_port *, void *table, uint32_t table_phys,
                     void *bounce, uint32_t bounce_phys);
int sata_identify(struct sata_port *, unsigned unit, uint8_t id[512]);
int sata_probe(struct sata_port *, unsigned unit, uint8_t id[512]);
void sata_port_interrupts(struct sata_port *, bool enable);
int sata_set_mode(struct sata_port *, unsigned unit, const uint8_t id[512]);
int sata_rw(struct sata_port *, unsigned unit, bool lba48, uint64_t lba,
             uint32_t sectors, void *, bool write, bool dma);
int sata_flush(struct sata_port *, unsigned unit, bool extended);
/* Absolute reset-attempt deadline in io->now() milliseconds (not caller expiry). */
int sata_recover(struct sata_port *, unsigned unit, const uint8_t expected[512], uint64_t deadline);
int sata_thaw(struct sata_port *);                       /* fx-ataerr: after an unfrozen device error */
int sata_down_spd_limit(struct sata_port *, unsigned unit); /* fx-ataerr: libata-sata.c, 0 when lowered */
bool sata_port_irq(struct sata_port *);
bool sata_port_stop(struct sata_port *);

struct ata_channel;
struct ata_device;
bool sata_native_match(const struct pci_func *);
/* Prepare every AHCI host before counting/binding its channel ordinals.
 * The native owner maps them to physical PI ports, present links first. */
unsigned sata_native_channels(const struct pci_func *);
void sata_native_prepare(const struct pci_func *, unsigned first_channel);
int sata_native_bind(struct ata_channel *, const struct pci_func *, unsigned);
bool sata_native_fence(struct ata_channel *);
bool sata_native_power_fence(struct ata_channel *);
int sata_native_registry_idle(int, uint32_t);
int sata_native_flush(struct ata_device *);
const char *sata_native_driver(const struct ata_channel *);
int ata_sata_pata_discover(struct ata_channel *);
#endif
