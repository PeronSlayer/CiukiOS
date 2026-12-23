/* Private boot-time ATA negotiation v1. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_ATA_CHIPSET_H
#define CIUKI_ATA_CHIPSET_H
#include <ciuki/registry.h>
#define ATA_CHIPSET_ABI 1u
#define ATA_TIMING_WRITES 12u
/* Linux v6.12 include/linux/ata.h ata_id_is_sata, including its signed
 * ATA-5-or-later check. Word 76 is not this donor's bridge predicate. */
static inline bool ata_identify_is_sata(const uint8_t id[512])
{
    unsigned hardware=id[186]|(unsigned)id[187]<<8;
    int16_t major=(int16_t)(id[160]|(unsigned)id[161]<<8);
    return hardware==0 && major>=0x20;
}
/* fx-piixmwdma round 2: the Linux v6.12 libata device quirks that change PATA
 * transfer-mode selection (include/linux/libata.h __ATA_QUIRK_NODMA = 1,
 * __ATA_QUIRK_IVB = 7), from libata-core.c __ata_dev_quirks (ata_quirks.c). */
#define ATA_QUIRK_NODMA (1u << 1)   /* ata_dev_xfermask: no MWDMA, no UDMA */
#define ATA_QUIRK_IVB   (1u << 7)   /* ata_is_40wire: word 93 bit 13 alone */
/* lib/glob.c glob_match(); the quirks of the first matching row (0: none). */
bool ata_glob_match(const char *pattern, const char *string);
unsigned ata_id_quirks(const uint8_t id[512]);
/* Linux v6.12 libata-core.c ata_is_40wire: the drive-side cable decoding,
 * include/linux/ata.h ata_drive_40wire, or ata_drive_40wire_relaxed for an
 * ATA_QUIRK_IVB device. Word 93 is bytes 186-187. */
static inline bool ata_is_40wire(const uint8_t id[512], unsigned quirks)
{
    unsigned hw = id[186] | (unsigned)id[187] << 8;
    if (quirks & ATA_QUIRK_IVB) return (hw & 0x2000) != 0x2000;
    if (ata_identify_is_sata(id)) return false;
    return (hw & 0xe000) != 0x6000;
}
enum ata_family { ATA_CHIP_NONE, ATA_CHIP_PIIX, ATA_CHIP_VIA, ATA_CHIP_SIS, ATA_CHIP_ALI, ATA_CHIP_NV, ATA_CHIP_AMD,
    ATA_CHIP_PDC_OLD, ATA_CHIP_PDC_NEW, ATA_CHIP_HPT36, ATA_CHIP_HPT37, ATA_CHIP_HPTN };
struct ata_config_ops {
    uint8_t (*read)(void *, const struct pci_func *, unsigned);
    void (*write)(void *, const struct pci_func *, unsigned, uint8_t);
};
struct ata_chipset {
    const struct pci_func *pci, *bridge;
    const struct ata_config_ops *ops;
    void *ctx;
    enum ata_family family;
    unsigned channel, layout;
    int maximum;
    bool cable80, no_lba48_dma;
    uint8_t saved_udma[2];
    const char *reason;
    unsigned clock_mhz;
    unsigned pci_mhz;
    bool prepared;
    bool timing_unlatched; /* PIIX/ICH: diagnostic once; functional DMA decides. */
    /* fx-piixmwdma: the port's multiword DMA modes (Linux v6.12
     * drivers/ata/ata_piix.c piix_port_info[].mwdma_mask: ATA_MWDMA12_ONLY,
     * ATA_MWDMA2_ONLY on ICH7); 0 for other families and refused ports. */
    uint8_t mwdma_mask;
};
struct ata_timing_write { uint8_t reg, mask, value; };
/* mwdma: the plan programs the multiword DMA mode the planner returned
 * (SET FEATURES 03h, 20h|mode), not an Ultra DMA mode (40h|mode). */
struct ata_timing_plan { struct ata_timing_write writes[ATA_TIMING_WRITES]; unsigned count; bool mwdma; };
struct ata_resources { uint16_t base, control, bm; unsigned irq; bool native_irq; uint32_t mmio; };
struct ata_channel;
struct ata_device;
int ata_pci_resources(const struct pci_func *, unsigned, bool routed, struct ata_resources *);
void ata_chipset_init(struct ata_chipset *, const struct pci_func *, unsigned,
                      const struct ata_config_ops *, void *);
const struct pci_func *ata_chip_bridge(const struct ata_chipset *, uint16_t, uint16_t);
unsigned ata_chip_read(const struct ata_chipset *, unsigned, unsigned);
bool ata_plan_add(struct ata_timing_plan *, unsigned, unsigned, unsigned);
int ata_chipset_plan(struct ata_chipset *, unsigned, const uint8_t[512], struct ata_timing_plan *);
/* fx-dosvideo: the same UDMA negotiation for an IDENTIFY PACKET DEVICE
 * block (word 0 bits 15:14 = 10b); only the Intel PIIX/ICH family is
 * qualified for ATAPI DMA, every other family returns -1 with a reason. */
int ata_chipset_plan_packet(struct ata_chipset *, unsigned, const uint8_t[512], struct ata_timing_plan *);
int ata_chipset_program(struct ata_channel *, const struct ata_timing_plan *);
/* PIIX PIO-only setup can inspect BM ports without allocating DMA buffers. */
int ata_chipset_program_pio(struct ata_channel *, const struct ata_timing_plan *);
/* EH only: stopped engine, reset-safe PIIX PIO0 before reset/revalidation. */
int ata_chipset_reset_pio(struct ata_device *);
/* Replay only a saved device plan, under the owner's suspended-channel fence. */
int ata_chipset_restore(struct ata_device *);
extern const struct ata_config_ops ata_native_config;
/* Offsets are relative to BAR4 I/O or BAR5 MMIO, with donor access widths. */
struct ata_addin_ops {
    uint32_t (*read)(void *, unsigned, unsigned);
    void (*write)(void *, unsigned, unsigned, uint32_t);
};
bool ata_addin_match(const struct pci_func *);
unsigned ata_addin_channels(const struct pci_func *);
int ata_addin_resources(const struct pci_func *, unsigned, bool, struct ata_resources *);
void ata_addin_detect(struct ata_chipset *);
bool ata_addin_plan(struct ata_chipset *, unsigned, unsigned, struct ata_timing_plan *);
int ata_addin_prepare(struct ata_channel *);
int ata_addin_post_mode(struct ata_device *);
int ata_addin_dma_begin(struct ata_device *, uint32_t, bool);
bool ata_addin_dma_end(struct ata_channel *);
bool ata_addin_irq_pending(struct ata_channel *);
void ata_addin_dma_stopping(struct ata_channel *);
int ata_addin_limit(struct ata_chipset *, unsigned, const uint8_t *, int);
extern const struct ata_addin_ops ata_addin_native_ops;
uint32_t ata_addin_read(struct ata_channel *, unsigned, unsigned);
int ata_addin_write(struct ata_channel *, unsigned, unsigned, uint32_t);
int ata_addin_cfg(struct ata_chipset *, unsigned, unsigned, uint32_t);
int ata_addin_wait(struct ata_channel *, unsigned);
bool ata_addin_idle(struct ata_channel *);
bool ata_addin_power_ready(const struct ata_channel *);
int ata_addin_power_save(struct ata_channel *);
int ata_addin_power_restore(struct ata_channel *);
int ata_promise_prepare(struct ata_channel *);
int ata_highpoint_prepare(struct ata_channel *);
unsigned ata_raid_locations(uint64_t, uint64_t *, unsigned);
const char *ata_raid_signature(const uint8_t[512]);
void ata_piix_detect(struct ata_chipset *);
void ata_via_detect(struct ata_chipset *);
void ata_sis_detect(struct ata_chipset *);
void ata_ali_detect(struct ata_chipset *);
void ata_nv_detect(struct ata_chipset *);
void ata_amd_detect(struct ata_chipset *);
bool ata_piix_plan(struct ata_chipset *, unsigned, unsigned, struct ata_timing_plan *);
int ata_piix_pio_plan(struct ata_chipset *, unsigned, const uint8_t[512], struct ata_timing_plan *);
/* fx-piixmwdma: the fastest multiword DMA mode the port and the IDENTIFY
 * block allow (-1: none), and its plan: host PIO timing, then the MWDMA
 * timing (ata_do_set_mode steps 2 and 3). The plan returns the mode. */
int ata_piix_mwdma_mode(const struct ata_chipset *, const uint8_t[512]);
int ata_piix_mwdma_plan(struct ata_chipset *, unsigned, const uint8_t[512], struct ata_timing_plan *);
bool ata_via_plan(struct ata_chipset *, unsigned, unsigned, struct ata_timing_plan *);
bool ata_sis_plan(struct ata_chipset *, unsigned, unsigned, struct ata_timing_plan *);
bool ata_ali_plan(struct ata_chipset *, unsigned, unsigned, struct ata_timing_plan *);
/* Private pata_amd transfer codes, not syscall/SDK ABI. The transport still
 * negotiates UDMA only; the planner can also replay PIO and MWDMA modes. */
#define ATA_AMD_PIO0 0x08u
#define ATA_AMD_MWDMA0 0x20u
#define ATA_AMD_UDMA0 0x40u
struct ata_amd_timing {
    unsigned setup, act8b, rec8b, cyc8b, active, recover, cycle, udma;
};
bool ata_amd_timing(unsigned speed, unsigned pio, const uint8_t id[512],
                    unsigned clock, struct ata_amd_timing *);
bool ata_amd_mode_plan(struct ata_chipset *, unsigned unit, unsigned speed,
                       unsigned pio, const uint8_t id[512], unsigned peer_pio,
                       const uint8_t *peer_id, bool preserve, struct ata_timing_plan *);
bool ata_amd_plan(struct ata_chipset *, unsigned, unsigned, const uint8_t[512], struct ata_timing_plan *);
#endif
