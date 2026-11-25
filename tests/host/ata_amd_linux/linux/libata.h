/* Only the data/services used by libata-pata-timings.c, not a driver shim. */
#define XFER_PIO_0 8
#define XFER_PIO_1 9
#define XFER_PIO_2 10
#define XFER_PIO_3 11
#define XFER_PIO_4 12
#define XFER_PIO_5 13
#define XFER_PIO_6 14
#define XFER_SW_DMA_0 16
#define XFER_SW_DMA_1 17
#define XFER_SW_DMA_2 18
#define XFER_MW_DMA_0 32
#define XFER_MW_DMA_1 33
#define XFER_MW_DMA_2 34
#define XFER_MW_DMA_3 35
#define XFER_MW_DMA_4 36
#define XFER_UDMA_0 64
#define XFER_UDMA_1 65
#define XFER_UDMA_2 66
#define XFER_UDMA_3 67
#define XFER_UDMA_4 68
#define XFER_UDMA_5 69
#define XFER_UDMA_6 70
#define ATA_ID_FIELD_VALID 53
#define ATA_ID_EIDE_PIO 67
#define ATA_ID_EIDE_PIO_IORDY 68
#define ATA_ID_EIDE_DMA_MIN 65
#define ATA_TIMING_SETUP 1
#define ATA_TIMING_ACT8B 2
#define ATA_TIMING_REC8B 4
#define ATA_TIMING_CYC8B 8
#define ATA_TIMING_ACTIVE 16
#define ATA_TIMING_RECOVER 32
#define ATA_TIMING_DMACK_HOLD 64
#define ATA_TIMING_CYCLE 128
#define ATA_TIMING_UDMA 256
#define ATA_TIMING_ALL 511
struct ata_timing {
    unsigned mode, setup, act8b, rec8b, cyc8b, active, recover, dmack_hold, cycle, udma;
};
struct ata_device { const u16 *id; unsigned pio_mode; };
static inline bool ata_id_is_cfa(const u16 *id) { return id[0] == 0x848a || id[0] == 0x844a; }
int ata_timing_compute(struct ata_device *, unsigned short, struct ata_timing *, int, int);
