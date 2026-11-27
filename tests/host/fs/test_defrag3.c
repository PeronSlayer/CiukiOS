/* Real FAT directory/low-space compaction, including every durable cut.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "fat.h"
#include "fake.h"
#include "scan.h"
#include <stdio.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"DEFRAG3 %d: %s\n",__LINE__,#x);abort();}}while(0)
#define OK(x) CHECK((x)==0)
static struct fake disk;
static struct fat_volume v;
static struct block_cache cache;
static uint8_t payload[1536];
static bool directories;
static void mount_volume(void){OK(cache_init(&cache,2*1024*1024));OK(fat_mount(&v,&cache,&disk.dev,0,disk.dev.capacity,true));CHECK(!v.readonly);}
static void abandon(void){fat_discard_pending(&v);cache_destroy(&cache);fake_power_loss(&disk);}
static struct fat_entry lookup(void)
{
    struct fat_entry f,d;
    if(directories) {
        OK(fat_lookup(&v,0,"Root",&d));uint32_t parent=d.first;
        OK(fat_lookup(&v,parent,"Child",&d));uint32_t child=d.first;
        OK(fat_lookup(&v,child,"..",&f));CHECK(f.first==parent);
        OK(fat_lookup(&v,child,".",&f));CHECK(f.first==child);
        OK(fat_lookup(&v,child,"Data.bin",&f));
    } else OK(fat_lookup(&v,0,"Data.bin",&f));
    return f;
}
static void verify(void)
{
    struct fat_entry f=lookup();uint8_t b[1536];size_t done;
    OK(fat_read(&v,&f,0,b,sizeof(b),&done));CHECK(done==sizeof(b) && !memcmp(b,payload,sizeof(b)));
    CHECK(!(v.ro_reasons&(FAT_RO_CORRUPT|FAT_RO_COPIES|FAT_RO_LOST)));
}
static int step(bool *moved){return fat_defrag_step(&v,directories ? 1 : 0,v.mutation_sequence,moved);}
static void entry_patch(const struct fat_entry *f,uint32_t first,uint32_t size)
{
    uint64_t s=f->parent ? v.data_sector+(f->parent-2)*v.spc+f->index/16 : v.root_sector+f->index/16;
    uint8_t b[512];OK(fake_raw_read(&disk,s,b));uint8_t *p=b+(f->index%16)*32;
    fs_wr16(p+26,(uint16_t)first);fs_wr16(p+20,v.type==32 ? (uint16_t)(first>>16) : 0);fs_wr32(p+28,size);
    OK(fake_raw_write(&disk,s,b));
}
static void fat_value(uint8_t *fat,uint32_t c,uint32_t n)
{
    unsigned off=v.type==12 ? c+c/2 : c*(v.type/8);
    if(v.type==12){unsigned old=fs_rd16(fat+off);fs_wr16(fat+off,(uint16_t)((c&1) ? (old&15)|(n<<4) : (old&0xf000)|n));}
    else if(v.type==16)fs_wr16(fat+off,(uint16_t)n);else fs_wr32(fat+off,n);
}
static void seed(void)
{
    mount_volume();struct fat_entry f,pad,d,child;size_t done;
    if(directories) {
        OK(fat_create(&v,0,"Pad.bin",0,&pad));uint8_t b[512]={0};
        for(unsigned i=0;i<32;i++)OK(fat_write(&v,&pad,i*512,b,512,&done));
        OK(fat_create(&v,0,"Root",FAT_ATTR_DIR,&d));
        OK(fat_create(&v,d.first,"Child",FAT_ATTR_DIR,&child));
        OK(fat_create(&v,child.first,"Data.bin",0,&f));
        OK(fat_write(&v,&f,0,payload,sizeof(payload),&done));
        OK(fat_remove(&v,&pad,false));
        OK(fat_unmount(&v));cache_destroy(&cache);
    } else {
        OK(fat_create(&v,0,"Data.bin",0,&f));OK(fat_write(&v,&f,0,payload,sizeof(payload),&done));
        OK(fat_create(&v,0,"Filler.bin",0,&pad));
        OK(fat_unmount(&v));cache_destroy(&cache);
        uint8_t *fat=calloc(v.fat_sectors,512);CHECK(fat);
        for(unsigned s=0;s<v.fat_sectors;s++)OK(fake_raw_read(&disk,v.reserved+s,fat+s*512));
        uint32_t end=v.type==12 ? 0xfff : v.type==16 ? 0xffff : 0xfffffff;
        uint32_t prev=0,first=0,count=0;
        for(uint32_t c=2;c<v.clusters+2;c++) {
            if(v.type==32 && c==v.root)continue;
            bool hole=c==100 || c==200 || c==300 || (c>=v.clusters-12 && c<=v.clusters-2 && !(c&1));
            if(hole || (c>=1000 && c<1003)){fat_value(fat,c,hole ? 0 : c==1002 ? end : c+1);continue;}
            fat_value(fat,c,end);if(prev)fat_value(fat,prev,c);else first=c;prev=c;count++;
        }
        for(unsigned copy=0;copy<2;copy++)for(unsigned s=0;s<v.fat_sectors;s++)OK(fake_raw_write(&disk,v.reserved+copy*v.fat_sectors+s,fat+s*512));
        for(unsigned i=0;i<3;i++)OK(fake_raw_write(&disk,v.data_sector+1000-2+i,payload+i*512));
        entry_patch(&f,1000,sizeof(payload));entry_patch(&pad,first,count*512);
        if(v.type==32){uint8_t b[512];OK(fake_raw_read(&disk,v.fsinfo,b));fs_wr32(b+488,UINT32_MAX);fs_wr32(b+492,UINT32_MAX);OK(fake_raw_write(&disk,v.fsinfo,b));if(v.backup)OK(fake_raw_write(&disk,v.backup+v.fsinfo,b));}
        free(fat);
    }
    disk.undo_enabled=true;disk.events=disk.writes=disk.flushes=0;
}
int main(int argc,char **argv)
{
    CHECK(argc==3);directories=!strcmp(argv[2],"directories");
    for(unsigned i=0;i<sizeof(payload);i++)payload[i]=(uint8_t)(i*19+(i>>8));
    OK(fake_open(&disk,argv[1]));seed();unsigned trials=0,type=v.type;
    for(unsigned mode=0;mode<4;mode++) {
        disk.reorder=mode!=3;disk.cut_mode=mode;mount_volume();verify();
        unsigned begin=disk.events;bool moved=false;OK(step(&moved));CHECK(moved);verify();
        struct fat_entry f=lookup();if(!directories)CHECK(f.first==100);
        unsigned events=disk.events-begin;abandon();fake_reset(&disk);
        for(unsigned cut=1;cut<=events;cut++) for(unsigned path=0;path<3;path++) {
            mount_volume();disk.cut_at=disk.events+cut;(void)step(&moved);abandon();
            /* Production storage attaches read-only first. No journal or
             * repair write precedes the full ownership proof. Paths: fixed
             * mount; removable header mount (redo-log lookup deferred) with
             * the full upgrade; and with the cheap removable write gate. */
            OK(cache_init(&cache,2*1024*1024));unsigned before=disk.writes;
            if(path==0)OK(fat_mount(&v,&cache,&disk.dev,0,disk.dev.capacity,false));
            else OK(fat_prepare_removable(&v,&cache,&disk.dev,0,disk.dev.capacity));
            CHECK(disk.writes==before && v.readonly);
            struct fat_entry readable=lookup();uint8_t bytes[1536];size_t got;
            OK(fat_read(&v,&readable,0,bytes,sizeof(bytes),&got));
            CHECK(got==sizeof(bytes) && !memcmp(bytes,payload,sizeof(bytes)));
            OK(path==2 ? fat_enable_write_removable(&v) : fat_enable_write(&v));verify();
            if(path==2) { /* the cheap gate leaves orphan reclamation to a later full check */
                size_t done;struct fat_entry probe;OK(fat_create(&v,0,"Probe.bin",0,&probe));
                OK(fat_write(&v,&probe,0,payload,512,&done));CHECK(done==512);OK(fat_remove(&v,&probe,false));verify();
            }
            OK(fat_unmount(&v));
            if(path==2) { /* the next fixed mount's full proof repairs what the cheap gate left */
                cache_destroy(&cache);OK(cache_init(&cache,2*1024*1024));
                OK(fat_mount(&v,&cache,&disk.dev,0,disk.dev.capacity,false));OK(fat_enable_write(&v));verify();OK(fat_unmount(&v));
            }
            struct scan_result scan=independent_scan(disk.fd,0);
            CHECK(!scan.crosslinks && !scan.corrupt && !scan.divergent && !scan.lost);
            abandon();fake_reset(&disk);trials++;
        }
    }
    mount_volume();bool moved=false;OK(step(&moved));CHECK(moved);verify();OK(fat_unmount(&v));cache_destroy(&cache);
    printf("PASS FAT%u %s: %u power-cut recoveries (fixed mount, removable full upgrade, removable cheap gate), payload/dot references intact, independent FAT oracle clean\n",type,argv[2],trials);
    fake_close(&disk);return 0;
}
