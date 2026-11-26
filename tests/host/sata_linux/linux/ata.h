/* Narrow types/constants for the unmodified Promise packet-header oracle.
 * This is host-test glue, never a runtime Linux header replacement. */
#ifndef CIUKI_SATA_ORACLE_ATA_H
#define CIUKI_SATA_ORACLE_ATA_H
#include <stdint.h>
#include <stdlib.h>
typedef uint8_t u8;
typedef uint32_t __le32;
typedef uint32_t dma_addr_t;
#define cpu_to_le32(v) (v)
#define BUG() abort()
#define ATA_PROT_DMA 1
#define ATA_PROT_NODATA 2
#define ATA_TFLAG_WRITE 1
#define ATA_TFLAG_DEVICE 2
#define ATA_DEVICE_OBS 0xa0
#define ATA_DEV1 0x10
#define ATA_REG_DEVICE 6
#define ATA_REG_CMD 7
#define ATA_REG_FEATURE 1
#define ATA_REG_NSECT 2
#define ATA_REG_LBAL 3
#define ATA_REG_LBAM 4
#define ATA_REG_LBAH 5
struct ata_taskfile {
    unsigned protocol,flags;
    u8 ctl,device,command,feature,nsect,lbal,lbam,lbah;
    u8 hob_feature,hob_nsect,hob_lbal,hob_lbam,hob_lbah;
};
#endif
