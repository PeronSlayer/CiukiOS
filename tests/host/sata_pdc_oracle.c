/* Compile the actual pinned Linux v6.12 packet helpers. */
#include <string.h>
#include "../../third_party/linux-sata/upstream/drivers/ata/sata_promise.h"
void sata_pdc_oracle(const uint8_t low[8],const uint8_t high[8],unsigned command,
                      int ext,int write,int dma,unsigned unit,uint8_t packet[128])
{
    struct ata_taskfile tf={.protocol=dma ? ATA_PROT_DMA : ATA_PROT_NODATA,
        .flags=ATA_TFLAG_DEVICE|(write ? ATA_TFLAG_WRITE : 0),.command=(u8)command,.device=low[6],
        .feature=low[1],.nsect=low[2],.lbal=low[3],.lbam=low[4],.lbah=low[5],
        .hob_feature=high[1],.hob_nsect=high[2],.hob_lbal=high[3],.hob_lbam=high[4],.hob_lbah=high[5]};
    memset(packet,0,128);
    unsigned i=pdc_pkt_header(&tf,0x200000,unit,packet);
    i=ext ? pdc_prep_lba48(&tf,packet,i) : pdc_prep_lba28(&tf,packet,i);
    (void)pdc_pkt_footer(&tf,packet,i);
}
