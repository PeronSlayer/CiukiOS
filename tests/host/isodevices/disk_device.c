#include "device_fixture.h"
#include "../ata_test.c"
static struct fake shared_disk;
static void disk_raise(void) {shared_disk.pending=true;shared_disk.bm_status|=ATA_BM_IRQ;}
static bool disk_pending(void) {return shared_disk.pending || (shared_disk.bm_status&ATA_BM_IRQ);}
static void disk_context(bool irq) {flags=irq?0:0x200;if(!irq)CHECK(!masked[11]);}
static void disk_service(void) {}
static void disk_finish(void) {CHECK(!failures);}
const struct iso_device *iso_disk_setup(void)
{
    dma_fresh(&shared_disk,false);
    channels[0]=shared_disk.channel;channels[0].native_irq=true;channels[0].irq=11;
    static const struct iso_device result={ata_pci_interrupt,"ata0",disk_raise,disk_pending,disk_context,disk_service,disk_finish};
    return &result;
}
