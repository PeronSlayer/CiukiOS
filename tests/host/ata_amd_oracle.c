/* Replay the exact pinned upstream helper, with names isolated from the OS.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "ata_amd_oracle.h"
#define ata_timing_compute ciuki_amd_oracle_compute
#define ata_timing_merge ciuki_amd_oracle_merge
#define ata_timing_find_mode ciuki_amd_oracle_find_mode
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include "../../third_party/linux-pata-amd/upstream/drivers/ata/libata-pata-timings.c"
#pragma clang diagnostic pop

void ata_amd_oracle(unsigned speed, unsigned pio, const unsigned char id[512],
                    unsigned clock, unsigned result[8])
{
    u16 words[256];
    for (unsigned i = 0; i < 256; i++) words[i] = id[2*i] | (unsigned)id[2*i+1] << 8;
    struct ata_device device = {.id=words, .pio_mode=XFER_PIO_0+pio};
    struct ata_timing t;
    (void)ata_timing_compute(&device, (unsigned short)speed, &t, 30000, clock == 1 ? 30000 : 15000);
    result[0]=t.setup; result[1]=t.act8b; result[2]=t.rec8b; result[3]=t.cyc8b;
    result[4]=t.active; result[5]=t.recover; result[6]=t.cycle; result[7]=t.udma;
}
