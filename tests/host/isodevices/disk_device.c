#include "device_fixture.h"
#include "../ata_test.c"
static struct fake shared_disk;
static void (*shared_dispatch)(void);
static unsigned completed_reads;
static void disk_raise(void)
{
    CHECK(shared_disk.dma_in_flight && channels[0].dma.armed && channels[0].active);
    CHECK(channels[0].request_generation && channels[0].request_generation!=channels[0].irq_generation);
    dma_bus_finish(&shared_disk);
}
static bool disk_pending(void) {return shared_disk.pending || (shared_disk.bm_status&ATA_BM_IRQ);}
static void disk_context(bool irq) {flags=irq?0:0x200;if(!irq)CHECK(!masked[11]);}
static void disk_service(void) {}
static void disk_finish(void) {CHECK(completed_reads && !failures);}
static void disk_schedule(void)
{
    CHECK(shared_dispatch && g_current->state==T_BLOCKED && channels[0].dma.armed);
    gen_t generation=channels[0].request_generation;
    shared_dispatch();
    CHECK(channels[0].irq_generation==generation && (channels[0].dma.irq_status&ATA_BM_IRQ));
    CHECK(channels[0].wait.notify_active && !shared_disk.pending);
    if(failures)exit(1);
}
void iso_disk_read(void (*dispatch)(void))
{
    _Alignas(4) uint8_t bytes[512];memset(bytes,0,sizeof(bytes));
    shared_dispatch=dispatch;on_schedule=disk_schedule;
    unsigned before=shared_disk.dma_completions,slept=schedules,woken=wakes;
    uint64_t lba=19+completed_reads;
    CHECK(!channels[0].devices[0].block.read(&channels[0].devices[0].block,lba,1,bytes));
    CHECK(schedules==slept+1 && shared_disk.dma_completions==before+1);
    CHECK(wakes==woken+1 && g_current->state==T_RUNNING);
    CHECK(!channels[0].dma.armed && !channels[0].active && !shared_disk.dma_aborts);
    for(unsigned i=0;i<256;i++)CHECK(fs_rd16(bytes+2*i)==sector_word(lba,i));
    shared_dispatch=NULL;completed_reads++;CHECK(!failures);
}
const struct iso_device *iso_disk_setup(void)
{
    (void)dma_qualify(&shared_disk,false);
    channels[0]=shared_disk.channel;channels[0].native_irq=true;channels[0].irq=11;
    for(unsigned i=0;i<2;i++) {
        struct ata_device *d=&channels[0].devices[i];d->channel=&channels[0];
        d->block.ctx=d;d->block.queue=&channels[0].requests;
    }
    dma_model_channel=&channels[0];shared_disk.dma_deferred=true;
    static const struct iso_device result={ata_pci_interrupt,"ata0",disk_raise,disk_pending,disk_context,disk_service,disk_finish};
    return &result;
}
