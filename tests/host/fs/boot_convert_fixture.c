/* Production converter fixture for assembled loader tests; no boot image. */
#include "fat.h"
#include "fake.h"
#include <ciuki/storage.h>
#include <ciuki/kernel.h>
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <ciuki/abi.h>
#pragma clang diagnostic pop
#include <stdio.h>
struct ciuki_boot_info g_boot;
void klog(const char *fmt,...) { (void)fmt; }
static uint32_t start=2048u;
#define START start
static uint32_t sectors;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"BOOT CONVERT %d: %s\n",__LINE__,#x); abort(); } } while (0)
#define OK(x) do { int e_=(x); if (e_) fprintf(stderr,"boot error %d: %s\n",e_,#x); CHECK(!e_); } while(0)
static struct fake disk;
static struct block_cache cache;
static struct fat_volume v;
static uint8_t payload[65539];
static struct storage storage;
static unsigned blank_writes,blank_flushes;
static int blank_read(struct blkdev *d,uint64_t lba,uint32_t count,void *b)
{ (void)d;(void)lba;memset(b,0,(size_t)count*512);return 0; }
static int blank_write(struct blkdev *d,uint64_t lba,uint32_t count,const void *b)
{ (void)d;(void)lba;(void)b;blank_writes+=count;return 0; }
static int blank_flush(struct blkdev *d) { (void)d;blank_flushes++;return 0; }
static void check_file(struct fat_volume *fat)
{
    struct fat_entry dir,file;size_t done;uint8_t b[1024];
    CHECK(fat->mounted && fat->type==32);
    OK(fat_lookup(fat,0,"SYSTEM",&dir));OK(fat_lookup(fat,dir.first,"VMM.ELF",&file));
    for (unsigned off=0;off<sizeof(payload);) {
        unsigned bytes=sizeof(payload)-off;if(bytes>sizeof(b))bytes=sizeof(b);
        OK(fat_read(fat,&file,off,b,bytes,&done));
        CHECK(done==bytes && !memcmp(b,payload+off,bytes));off+=bytes;
    }
}
static int (*physical_write)(struct blkdev *,uint64_t,uint32_t,const void *);
static int leased_write(struct blkdev *d,uint64_t lba,uint32_t count,const void *b)
{
    CHECK(storage.raw[12].lease.state==CIUKI_DISK_LEASE_HELD &&
          storage.raw[12].lease.io_active && d->identity_guard);
    return physical_write(d,lba,count,b);
}
static void conversion_mount_test(const char *mode)
{
    bool final=!strcmp(mode,"bind-final");
    bool setup=strcmp(mode,"bind")!=0 && !final,selected=!strcmp(mode,"lease");
    struct blkdev blank={.read=blank_read,.write=blank_write,.flush=blank_flush,
        .capacity=2097152,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED};
    struct blkdev *devices[STORAGE_DISKS]={0};devices[12]=&disk.dev;devices[14]=&blank;
    uint8_t mbr[512],locator[512];OK(fake_raw_read(&disk,0,mbr));OK(fake_raw_read(&disk,START,locator));
    CHECK(!memcmp(locator+3,"CIUKICVT",8) && !fs_rd16(locator+11));
    if(final) {
        /* Power loss after the partition-table redo but before the last
         * primary BPB write: the MBR says FAT32, the BPB is still a locator. */
        disk.undo_enabled=true;
        uint32_t journal=fs_rd32(locator+100),count=fs_rd32(locator+104);
        for(unsigned i=0;i+1<count;i++) {
            uint8_t h[512],b[512];
            OK(fake_raw_read(&disk,START+journal+2*i,h));
            OK(fake_raw_read(&disk,START+journal+2*i+1,b));
            uint32_t target=fs_rd32(h+8);
            OK(fake_raw_write(&disk,target==UINT32_MAX ? fs_rd32(locator+120) : START+target,b));
        }
    }
    OK(storage_setup(&storage,2*1024*1024));
    storage.setup_mode=setup;storage.next_drive=setup ? 4 : 3;
    storage.boot_identity=!setup;storage.system_disk=STORAGE_DISKS;
    storage.boot_signature=fs_rd32(mbr+440);storage.boot_partition_start=START;
    /* The FAT16 serial is preserved in the committed FAT32 BPB. */
    storage.boot_partition_count=sectors;storage.boot_volume_id=fs_rd32(locator+39);
    unsigned before=disk.writes,flushed=disk.flushes;
    if(setup) { physical_write=disk.dev.write;disk.dev.write=leased_write; }
    disk.undo_enabled=true;
    OK(storage_add_disks(&storage,devices));
    struct storage_volume *vol=&storage.volumes[setup ? 4 : 2];
    if(vol->error || !vol->read_gate || vol->disk!=12)
        fprintf(stderr,"conversion mount mode=%s diskerr=%d present=%u disk=%u error=%d reasons=%x gate=%u type=%u\n",
                mode,storage.disk_errors[12],vol->present,vol->disk,vol->error,vol->fat.ro_reasons,vol->read_gate,vol->fat.type);
    CHECK(!vol->error && vol->read_gate && vol->disk==12);
    if(setup) CHECK(vol->fat.readonly && !vol->io.write && !vol->io.flush &&
                    disk.writes==before && disk.flushes==flushed);
    else CHECK(storage.system_disk==12);
    check_file(&vol->fat);
    if(setup) {
        struct storage_caller caller={.pid=42,.setup_capability=true,.administrator=true,.system=true};
        struct ciuki_disk_info info={.version=CIUKI_DISK_VERSION,.size=sizeof(info)};
        struct ciuki_disk_request request={CIUKI_DISK_VERSION,sizeof(request),0,0};
        OK(storage_disk_control(&storage,14,&caller,DISK_LEASE_ACQUIRE,&info,sizeof(info)));
        CHECK(storage_disk_io(&storage,14,&caller,true,0,mbr,512)==512);
        OK(storage_disk_flush(&storage,14,&caller));
        OK(storage_disk_control(&storage,14,&caller,DISK_LEASE_RELEASE,&request,sizeof(request)));
        CHECK(blank_writes==1 && blank_flushes && disk.writes==before && disk.flushes==flushed);
        check_file(&vol->fat); /* non-target view survives another disk's lease */
        if(selected) {
            OK(storage_disk_control(&storage,12,&caller,DISK_LEASE_ACQUIRE,&info,sizeof(info)));
            CHECK(disk.writes==before && disk.flushes==flushed);
            /* A first raw write to the unused boot gap must first replay
             * the old partition table and journal under the same lease. */
            CHECK(storage_disk_io(&storage,12,&caller,true,512,mbr,512)==512);
            CHECK(disk.writes>before && disk.flushes>flushed);
            OK(fake_raw_read(&disk,START,locator));CHECK(fs_rd16(locator+11)==512);
            OK(storage_disk_control(&storage,12,&caller,DISK_LEASE_RELEASE,&request,sizeof(request)));
        }
    }
    storage_destroy(&storage);
    if(setup)disk.dev.write=physical_write;
    fake_reset(&disk); /* sector undo restores this exact committed journal */
    printf("PASS fx-isosata conversion %s: files visible, correct disk authority and recovery\n",mode);
}
static void mount_volume(bool write) {
    OK(cache_init(&cache,2*1024*1024)); OK(fat_mount(&v,&cache,&disk.dev,START,sectors,write));
}
static void install(const char *mbr,const char *loader) {
    uint8_t b[512]; FILE *f=fopen(mbr,"rb"); CHECK(f && fread(b,512,1,f)==1); fclose(f);
    b[446]=0x80; b[450]=0x0e; fs_wr32(b+454,START); fs_wr32(b+458,sectors);
    OK(fake_raw_write(&disk,0,b)); f=fopen(loader,"rb"); CHECK(f);
    for (unsigned i=1;i<=48;i++) { CHECK(fread(b,512,1,f)==1); OK(fake_raw_write(&disk,i,b)); }
    fclose(f);
}
static void foreign_loader(const char *mbr,const char *loader)
{
    uint8_t old[512],block[512],template[512];FILE *f=fopen(mbr,"rb");CHECK(f && fread(template,512,1,f)==1);fclose(f);
    memset(old,0,512);memcpy(old,"FOREIGN",7);fs_wr32(old+440,0x12345678);old[446]=0x80;old[450]=0x0e;fs_wr32(old+454,START);fs_wr32(old+458,sectors);fs_wr16(old+510,0xaa55);
    OK(fake_raw_write(&disk,0,old));memset(block,0xa5,512);OK(fake_raw_write(&disk,1,block));OK(fake_raw_write(&disk,2,block));
    mount_volume(true);struct fat_entry system,boot,file;size_t done;
    OK(fat_create(&v,0,"SYSTEM",FAT_ATTR_DIR,&system));OK(fat_create(&v,system.first,"VMM.ELF",0,&file));OK(fat_write(&v,&file,0,payload,sizeof(payload),&done));
    OK(fat_create(&v,system.first,"BOOT",FAT_ATTR_DIR,&boot));
    OK(fat_create(&v,boot.first,"MBR.BIN",0,&file));OK(fat_write(&v,&file,0,template,512,&done));
    OK(fat_create(&v,boot.first,"CIUKILDR.BIN",0,&file));f=fopen(loader,"rb");CHECK(f);
    for(unsigned i=0;i<48;i++){CHECK(fread(block,512,1,f)==1);OK(fat_write(&v,&file,i*512,block,512,&done));}fclose(f);
    OK(fat_unmount(&v));cache_destroy(&cache);disk.undo_enabled=true;unsigned trials=0;
    for(unsigned mode=0;mode<4;mode++) {
        disk.cut_mode=mode;disk.reorder=mode!=3;mount_volume(false);
        unsigned before=disk.events;OK(fat_convert_boot_prepare(&v,&disk.dev,START,sectors,false));CHECK(before==disk.events);
        OK(fat_convert_boot_prepare(&v,&disk.dev,START,sectors,true));OK(fat_convert_boot_loader(&disk.dev,START,sectors));
        unsigned events=disk.events-before;cache_destroy(&cache);fake_power_loss(&disk);fake_reset(&disk);
        for(unsigned cut=1;cut<=events;cut++) {
            mount_volume(false);disk.cut_at=disk.events+cut;
            (void)fat_convert_boot_prepare(&v,&disk.dev,START,sectors,true);cache_destroy(&cache);fake_power_loss(&disk);
            OK(fake_raw_read(&disk,0,block));CHECK(!memcmp(block+440,old+440,72));
            if(memcmp(block,"FOREIGN",7))OK(fat_convert_boot_loader(&disk.dev,START,sectors));else CHECK(!memcmp(block,old,512));
            for(unsigned sector=1;sector<=2;sector++){OK(fake_raw_read(&disk,sector,block));for(unsigned i=0;i<512;i++)CHECK(block[i]==0xa5);}
            fake_reset(&disk);trials++;
        }
    }
    mount_volume(false);OK(fat_convert_boot_prepare(&v,&disk.dev,START,sectors,true));OK(fat_unmount(&v));cache_destroy(&cache);
    printf("PASS foreign loader: query writes zero, protected templates, zero-gap staging, disk signature/table/old stages preserved, %u interruption boundaries\n",trials);
}
int main(int argc,char **argv) {
    CHECK(argc==6 || argc==7);if(argc==7)start=(uint32_t)strtoul(argv[6],0,10); sectors=(uint32_t)strtoul(argv[5],0,10); OK(fake_open(&disk,argv[1]));
    for (unsigned i=0;i<sizeof(payload);i++) payload[i]=(uint8_t)(i*29+(i>>8));
    memcpy(payload,"\177ELF",4);
    if(!strcmp(argv[4],"setup") || !strcmp(argv[4],"lease") || !strcmp(argv[4],"bind") || !strcmp(argv[4],"bind-final")) {
        conversion_mount_test(argv[4]);fake_close(&disk);return 0;
    }
    if(!strcmp(argv[4],"foreign")){foreign_loader(argv[2],argv[3]);fake_close(&disk);return 0;}
    if (!strcmp(argv[4],"seed")) {
        install(argv[2],argv[3]); mount_volume(true);
        struct fat_entry dir,file; size_t done;
        OK(fat_create(&v,0,"SYSTEM",FAT_ATTR_DIR,&dir));
        OK(fat_create(&v,dir.first,"VMM.ELF",0,&file));
        OK(fat_write(&v,&file,0,payload,sizeof(payload),&done)); CHECK(done==sizeof(payload));
        OK(fat_convert_boot_schedule(&v,&disk.dev,START));
        bool pending=false; OK(fat_convert_boot_pending(&disk.dev,START,sectors,&pending)); CHECK(pending);
        OK(fat_unmount(&v)); cache_destroy(&cache);
    } else if (!strcmp(argv[4],"commit")) {
        disk.undo_enabled=true; mount_volume(false); OK(fat_convert_boot(&v,&disk.dev,START));
        unsigned cut=0;
        for (unsigned i=0;i<disk.events;i++) if (disk.trace[i].kind=='W' && disk.trace[i].lba==START) { cut=i+2; break; }
        CHECK(cut); cache_destroy(&cache); fake_power_loss(&disk); fake_reset(&disk);
        mount_volume(false); disk.cut_at=disk.events+cut;
        (void)fat_convert_boot(&v,&disk.dev,START); cache_destroy(&cache); fake_power_loss(&disk);
        uint8_t b[512]; OK(fake_raw_read(&disk,START,b)); CHECK(!memcmp(b+3,"CIUKICVT",8));
    } else if (!strcmp(argv[4],"recover")) {
        OK(fat_convert_recover(&disk.dev,START,sectors)); mount_volume(false); CHECK(v.type==32);
        struct fat_entry dir,file; size_t done; uint8_t b[1024];
        OK(fat_lookup(&v,0,"SYSTEM",&dir)); OK(fat_lookup(&v,dir.first,"VMM.ELF",&file));
        for (unsigned off=0;off<sizeof(payload);) {
            unsigned bytes=sizeof(payload)-off; if (bytes>sizeof(b)) bytes=sizeof(b);
            OK(fat_read(&v,&file,off,b,bytes,&done)); CHECK(done==bytes && !memcmp(b,payload+off,bytes)); off+=bytes;
        }
        OK(fat_unmount(&v)); cache_destroy(&cache);
    } else CHECK(false);
    fake_close(&disk); puts("PASS boot conversion fixture"); return 0;
}
