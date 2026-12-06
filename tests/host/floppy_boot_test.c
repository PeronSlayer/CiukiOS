/* fx-kstart: floppy boot qualification (the attach worker's decisions) and
 * attach through the fake 82077AA controller. SPDX-License-Identifier: GPL-2.0-only */
#include "floppy_fixture.h"
#include <string.h>
#include <ciuki/firmware_abi.h>
static struct ciuki_firmware_record fdc_record(void)
{
    /* A typical ACPI FDC _CRS: IO(3F0h,6) IO(3F7h,1) IRQNoFlags(){6} DMA(2).
     * acpi/inventory.c marks it ROUTING_UNQUALIFIED for its IRQ and gives the
     * IRQ descriptor's flags: edge 1 | exclusive 2 | active-high 4. */
    struct ciuki_firmware_record r={.origin=CIUKI_FIRMWARE_ACPI,.state=CIUKI_FIRMWARE_ROUTING_UNQUALIFIED,
        .resource_count=4};
    strcpy(r.hid,"PNP0700");
    r.resources[0]=(struct ciuki_firmware_resource){RES_PORT,0,0x3f0,0x3f6};
    r.resources[1]=(struct ciuki_firmware_resource){RES_PORT,0,0x3f7,0x3f8};
    r.resources[2]=(struct ciuki_firmware_resource){RES_IRQ,7,6,7};
    r.resources[3]=(struct ciuki_firmware_resource){RES_DMA,0,2,3};
    return r;
}
static bool routed(const struct ciuki_firmware_record *r)
{
    struct fdc_evidence ev; (void)fdc_discover(&ev,0x41,0x40);
    assert(fdc_firmware_record(&ev,r,false));
    return ev.routed && ev.pnp && !fdc_boot_gate(&ev,0,true,false,0x40);
}
static void qualification(void)
{
    struct fdc_evidence ev;
    /* No drive configured: refused before any controller access. */
    int d=fdc_discover(&ev,0x41,0);
    assert(d==-FS_ENOENT && !strcmp(fdc_boot_gate(&ev,d,false,false,0),"fdc_not_present"));
    d=fdc_discover(&ev,0x41,0x60);
    assert(!strcmp(fdc_boot_gate(&ev,d,false,false,0x60),"fdc_cmos_type_unsupported"));
    /* Equipment word says no drive and firmware describes nothing. */
    d=fdc_discover(&ev,0x40,0x40);
    assert(d==-FS_ENOENT && !strcmp(fdc_boot_gate(&ev,d,false,false,0x40),"fdc_not_present"));
    /* Legacy machine (no firmware record): BDA and CMOS agree. */
    d=fdc_discover(&ev,0x41,0x40);
    assert(!d && !fdc_boot_gate(&ev,d,false,false,0x40));
    assert(!strcmp(fdc_boot_gate(&ev,d,false,true,0x40),"fdc_irq6_level_triggered"));
    /* The inventory's actual record shape attaches (it never did before). */
    struct ciuki_firmware_record r=fdc_record();
    assert(routed(&r));
    r.state=CIUKI_FIRMWARE_DISCOVERED; assert(routed(&r));
    r.state=CIUKI_FIRMWARE_UNSUPPORTED; assert(!routed(&r));
    r=fdc_record(); r.flags=CIUKI_FIRMWARE_INCOMPLETE; assert(!routed(&r));
    /* Only an edge, active-high, exclusive IRQ 6 is the ISA route. */
    unsigned bad_flags[]={0,1,2,3,4,5,6};
    for (unsigned i=0;i<sizeof(bad_flags)/sizeof(bad_flags[0]);i++) {
        r=fdc_record(); r.resources[2].flags=bad_flags[i]; assert(!routed(&r));
    }
    r=fdc_record(); r.resources[2].start=7; r.resources[2].end=8; assert(!routed(&r));
    r=fdc_record(); r.resources[3].start=3; r.resources[3].end=4; assert(!routed(&r));
    r=fdc_record(); r.resources[1]=(struct ciuki_firmware_resource){RES_PORT,0,0x370,0x376}; assert(!routed(&r));
    r=fdc_record(); r.resource_count=3; assert(!routed(&r)); /* no DMA */
    /* One range covering 3F0h-3F7h serves both register blocks. */
    r=fdc_record(); r.resources[0].end=0x3f8; r.resources[1]=r.resources[3]; r.resource_count=3; assert(routed(&r));
    /* A compatible ID names the controller too. */
    r=fdc_record(); strcpy(r.hid,"VEND0001"); r.cid_count=1; strcpy(r.cid[0],"PNP0700"); assert(routed(&r));
    r=fdc_record(); strcpy(r.hid,"PNP0701"); assert(!fdc_firmware_record(&ev,&r,false));
    /* Two described controllers are ambiguous: no probe. */
    r=fdc_record(); d=fdc_discover(&ev,0x41,0x40);
    assert(fdc_firmware_record(&ev,&r,false) && ev.routed);
    assert(fdc_firmware_record(&ev,&r,true) && !ev.routed);
    assert(!strcmp(fdc_boot_gate(&ev,d,true,false,0x40),"fdc_firmware_resources_unqualified"));
    puts("floppy boot: PASS qualification (absent drive, CMOS types, legacy, ACPI ROUTING_UNQUALIFIED record, IRQ flags, ambiguity)");
}
static int attach_with(struct floppy_fixture *m, const struct fdc_evidence *ev)
{
    memset(m,0,sizeof(*m)); resource_count=0;
    struct fdc_geometry g; assert(fdc_geometry(4,&g));
    m->bytes=g.cylinders*g.heads*g.sectors*512; m->disk=calloc(1,m->bytes); assert(m->disk); m->media_type=4; m->mask=15;
    m->disk_b=calloc(1,720u*1024); assert(m->disk_b);
    m->pin=(struct mm_pin){.generation=1,.first_pfn=0x200,.pages=1,.ticket=1,
        .address_mask=0xffffff,.alignment=4096,.boundary=65536,.direction=MM_PIN_BIDIRECTIONAL};
    struct fdc_io io={fixture_read,fixture_write,fixture_now,fixture_pause,fixture_exclude,fixture_restore,
        fixture_enable,fixture_cancelled,m};
    return fdc_attach(&m->fdc,&io,ev,m->bounce,0x200000,&m->pin);
}
static void attach(void)
{
    /* Fake controller described by the firmware record: attach, both drives. */
    struct fdc_evidence ev; int d=fdc_discover(&ev,0x41,0x43);
    struct ciuki_firmware_record r=fdc_record();
    assert(!d && fdc_firmware_record(&ev,&r,false) && !fdc_boot_gate(&ev,d,true,false,0x43));
    struct floppy_fixture *m=calloc(1,sizeof(*m)); assert(m);
    assert(!attach_with(m,&ev));
    assert(m->fdc.ready && !m->fdc.quarantined && !strcmp(m->fdc.reason,"fdc_ready"));
    assert(m->fdc.drive[0].present && m->fdc.drive[1].present && m->fdc.claim_count==6);
    assert(m->resets==1 && !(m->dor&0xf0)); /* reset proven, motors off after attach */
    fixture_close(m);
    for (unsigned i=0;i<resource_count;i++) assert(resources[i].state==RS_RELEASED);
    /* A controller that never interrupts after reset (absent or dead): a
     * bounded 2 s wait in 1 ms sleeps, then every claim released. */
    ev.routed=true;
    memset(m,0,sizeof(*m)); m->suppress_irq=true;
    struct floppy_fixture *dead=m;
    resource_count=0;
    struct fdc_geometry g; assert(fdc_geometry(4,&g));
    dead->disk=calloc(1,g.cylinders*g.heads*g.sectors*512); dead->disk_b=calloc(1,720u*1024); dead->mask=15;
    dead->pin=(struct mm_pin){.generation=1,.first_pfn=0x200,.pages=1,.ticket=1,
        .address_mask=0xffffff,.alignment=4096,.boundary=65536,.direction=MM_PIN_BIDIRECTIONAL};
    struct fdc_io io={fixture_read,fixture_write,fixture_now,fixture_pause,fixture_exclude,fixture_restore,
        fixture_enable,fixture_cancelled,dead};
    assert(fdc_attach(&dead->fdc,&io,&ev,dead->bounce,0x200000,&dead->pin)==-FS_EIO);
    assert(!dead->fdc.ready && !dead->fdc.quarantined && !strcmp(dead->fdc.reason,"fdc_reset_failed"));
    assert(dead->now<=2100 && !dead->irq_enabled && !dead->fdc.claim_count);
    for (unsigned i=0;i<resource_count;i++) assert(resources[i].state==RS_RELEASED);
    free(dead->disk); free(dead->disk_b); free(m);
    puts("floppy boot: PASS fake controller attach from the firmware record; silent controller bounded and released");
}
int main(void)
{
    (void)fixture_open; /* attach_with builds its evidence from the firmware record */
    qualification();
    attach();
    fflush(stdout);
    return 0;
}
