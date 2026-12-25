/* ISA FDC boot binding; all register work goes through the tested engine.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/task.h>
#include <ciuki/arch.h>
#include <ciuki/firmware.h>
#include <ciuki/storage.h>
#include "floppy.h"
static struct fdc controller;
static struct mm_pin buffer_pin;
static bool initialized;
static bool native_mounted[2];
static uint8_t real_read(void *arg, uint16_t port) { (void)arg; return inb(port); }
static void real_write(void *arg, uint16_t port, uint8_t b) { (void)arg; outb(port,b); }
static uint64_t real_now(void *arg)
{ (void)arg; uint32_t f=irq_save(); uint64_t tick=g_ticks; irq_restore(f); return tick; }
static void real_pause(void *arg, unsigned ms) { (void)arg; task_sleep_ms(ms); }
static uint32_t real_exclude(void *arg) { (void)arg; return irq_save(); }
static void real_restore(void *arg, uint32_t f) { (void)arg; irq_restore(f); }
static bool real_cancelled(void *arg) { (void)arg; return fs_request_check()!=0; }
static void physical_irq(struct trap_frame *f) { (void)f; fdc_irq(&controller); }
static void real_irq(void *arg, bool enable)
{
    (void)arg;
    if (enable) { irq_set_handler(6,physical_irq); pic_unmask(6); }
    else { pic_mask(6); irq_set_handler(6,0); }
}
static uint16_t boot_equipment;
static uint8_t boot_types;
static int boot_discovery;
static struct fdc_evidence boot_evidence;
/* One record per boot on every outcome, absent controller included. */
static void attach_record(int e, const struct fdc_evidence *ev)
{
    klog("[floppy] result=%d ready=%u pnp=%u drives=%02x reason=%s",e,controller.ready,ev->pnp,boot_types,
         controller.reason ? controller.reason : "fdc_pin_failed");
}
static void attach_thread(void *arg)
{
    (void)arg;
    struct fdc_evidence ev=boot_evidence;
    struct ciuki_firmware_page page;
    bool found=false;
    /* Firmware inventory runs on its own worker. No AML is evaluated here.
     * fx-kstart: 10 ms steps, the same 3 s bound. */
    for (unsigned wait=0;wait<300;wait++) {
        memset(&page,0,sizeof(page)); page.version=CIUKI_FIRMWARE_VERSION; page.size=sizeof(page);
        int e=firmware_inventory_page(&page);
        if (e || !(page.flags&CIUKI_FIRMWARE_PENDING)) break;
        task_sleep_ms(10);
    }
    for (unsigned pages=0;pages<16;pages++) {
        for (unsigned i=0;i<page.count && i<4;i++)
            if (fdc_firmware_record(&ev,&page.records[i],found)) found=true;
        if (!page.next) break;
        page.cursor=page.next;
        if (firmware_inventory_page(&page)) { ev.routed=false; break; }
    }
    const char *refused=fdc_boot_gate(&ev,boot_discovery,found,(inb(0x4d0)&0x40)!=0,boot_types);
    if (refused) {
        controller.evidence=ev; controller.reason=refused;
        attach_record(found ? -FS_EOPNOTSUPP : -FS_ENOENT,&ev); return;
    }
    controller.evidence=ev;
    uint32_t physical=pmm_alloc_dma_run(1,1);
    if (!physical) { controller.reason="fdc_dma_memory_unavailable"; attach_record(-FS_ENOMEM,&ev); return; }
    mm_claim(physical,1,MM_DMA);
    buffer_pin=(struct mm_pin){.generation=1,.first_pfn=physical/PAGE_SIZE,.pages=1,
        .address_mask=0xffffff,.alignment=PAGE_SIZE,.boundary=65536,.direction=MM_PIN_BIDIRECTIONAL};
    int e=mm_pin ? mm_pin(&buffer_pin) : -ENOMEM;
    if (e) controller.reason="fdc_pin_failed";
    if (!e) {
        const struct fdc_io io={real_read,real_write,real_now,real_pause,real_exclude,real_restore,
            real_irq,real_cancelled,0};
        e=fdc_attach(&controller,&io,&ev,P2V(physical),physical,&buffer_pin);
    }
    if (e && !controller.quarantined) {
        bool retired=!buffer_pin.ticket || (mm_unpin && !mm_unpin(&buffer_pin,buffer_pin.generation));
        if (retired) mm_free(physical,MM_DMA);
        else { controller.quarantined=true; controller.reason="fdc_pin_retirement_failed"; }
    }
    attach_record(e,&ev);
    if (e) return;
    /* fx-emptydrive: A:/B: belong to the drive whether or not a diskette is
     * in it (Win32 GetLogicalDrives/GetDriveType, "not ready" when empty). */
    for (unsigned i=0;i<2;i++) if (controller.drive[i].present) storage_reserve_floppy(i);
    for (unsigned i=0;i<2;i++) if (controller.drive[i].present) (void)floppy_mount(i);
    /* A single task observes DIR for leased drives. Guest port polling only
     * reads cached state. Media loss expires native cache/handles before
     * releasing the native lease; a DOS lease stays assigned until VM reset
     * explicitly revalidates the replacement medium. */
    for (;;) {
        task_sleep_ms(1000);
        fdc_idle(&controller);
        for (unsigned i=0;i<2;i++) {
            struct fdc_drive *d=&controller.drive[i];
            if (!d->owner || controller.quarantined) continue;
            struct fdc_lease lease={&controller,d->owner,d->owner_generation,d->serial,i};
            int r=fdc_check(&lease);
            if (r==-FS_EAGAIN && lease.owner==FDC_NATIVE && native_mounted[i]) {
                if (!floppy_unmount(i,true)) {
                    d->block.quarantined=false;
                    (void)floppy_mount(i);
                }
            }
        }
    }
}
/* fx-kstart: the BDA equipment word and CMOS 10h are read here, so a machine
 * without a configured drive costs that read and one record, no worker (Linux
 * floppy.c config_types also takes the drive types from CMOS). The worker is
 * started: before, task_create_kernel's T_BLOCKED task never ran. */
void floppy_init(void)
{
    if (initialized || (g_boot.flags&CBI_F_SAFE_MODE)) return;
    initialized=true;
    memcpy(&boot_equipment,P2V(0x410),2);
    boot_types=fs_floppy_cmos_types();
    boot_discovery=fdc_discover(&boot_evidence,boot_equipment,boot_types);
    if (!(boot_types>>4) && !(boot_types&15)) {
        controller.evidence=boot_evidence; controller.reason="fdc_not_present";
        attach_record(-FS_ENOENT,&boot_evidence); return;
    }
    struct task *t=task_create_kernel("floppy",attach_thread,0,P_DEVICE);
    if (!t) { controller.reason="fdc_worker_unavailable"; attach_record(-FS_ENOMEM,&boot_evidence); }
    else task_start(t);
}
struct fdc *floppy_controller(void) { return controller.ready ? &controller : 0; }
const struct fdc *floppy_inventory(void) { return &controller; }
int floppy_native_open(unsigned drive, struct blkdev **out)
{ return controller.ready ? fdc_native_open(&controller,drive,out) : -FS_ENOENT; }
int floppy_native_close(unsigned drive)
{ return drive<2 && native_mounted[drive] ? -FS_EBUSY : fdc_native_close(&controller,drive); }
bool floppy_drive_present(unsigned drive)
{ return drive<2 && controller.ready && !controller.quarantined && controller.drive[drive].present; }
bool floppy_native_mounted(unsigned drive) { return drive<2 && native_mounted[drive]; }
int floppy_mount(unsigned drive)
{
    /* fx-17b: Retry from Files on a drive whose diskette is already
     * mounted is a no-op; a DOS lease keeps the drive (EBUSY). */
    if (drive<2 && native_mounted[drive]) return 0;
    struct blkdev *b; int e=floppy_native_open(drive,&b);
    bool blank=false;
    if (e==-FS_EIO && !controller.quarantined) { e=fdc_native_blank(&controller,drive,&b); blank=!e; }
    if (e) return e;
    e=blank ? storage_add_blank_floppy(storage_get(),b,drive) : storage_add_floppy(storage_get(),b,drive);
    if (e) (void)floppy_native_close(drive);
    else { native_mounted[drive]=true; (void)storage_activate_removable(storage_get(),b); }
    return e;
}
int floppy_unmount(unsigned drive, bool surprise)
{
    if (drive>=2 || !native_mounted[drive] || controller.drive[drive].owner!=FDC_NATIVE) return -FS_EINVAL;
    int e=storage_remove_removable(storage_get(),&controller.drive[drive].block,surprise);
    if (!e) e=fdc_native_close(&controller,drive);
    if (!e) native_mounted[drive]=false;
    return e;
}

/* Called only by the namespace-reserved removable formatter. The existing
 * FDC native lease remains held across FORMAT TRACK and the FAT write. */
int floppy_format_track(struct blkdev *dev, unsigned cylinder, unsigned head)
{
    for (unsigned d=0;d<2;d++) if (dev==&controller.drive[d].block && native_mounted[d])
        return fdc_format(&controller.drive[d].native,cylinder,head,0xf6);
    return -FS_EBUSY;
}
