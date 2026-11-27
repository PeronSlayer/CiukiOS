/* fx-accuninst host driver of src/kernel/vm/dos_titles.c with the production
 * FAT driver and dos_save journal (tests/host/dos/test_titles.py).
 * Usage: titles_test BASE JOURNAL SHA list|remove NAME|apply NAME FIRST|first NAME|export OUT|read PATH [CAP]
 * BASE is the unified-style image (MBR, FAT16 at LBA 63), JOURNAL a
 * namespace-0 dos_save file over it ("-" for none). Prints one result line.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <unistd.h>
#include "../../../src/kernel/vm/dos_titles.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include <ciuki/abi.h>
#pragma clang diagnostic pop
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static FILE *base,*journal;
static int base_read(void *ctx,uint32_t lba,uint32_t count,void *out)
{ (void)ctx; return fseek(base,(long)lba*512L,SEEK_SET) || fread(out,512,count,base)!=count ? -FS_EIO : 0; }
static int file_read(void *arg,uint32_t at,void *buf,unsigned n)
{ (void)arg; return fseek(journal,(long)at,SEEK_SET) || fread(buf,1,n,journal)!=n ? -FS_EIO : 0; }
static int file_write(void *arg,uint32_t at,const void *buf,unsigned n)
{ (void)arg; return fseek(journal,(long)at,SEEK_SET) || fwrite(buf,1,n,journal)!=n ? -FS_EIO : 0; }
static int file_flush(void *arg) { (void)arg; return fflush(journal) ? -FS_EIO : 0; }
static int file_resize(void *arg,uint32_t n) { (void)arg; return fflush(journal) || ftruncate(fileno(journal),n) ? -FS_EIO : 0; }
int main(int argc,char **argv)
{
    if (argc<5 || strlen(argv[3])!=64) return 2;
    base=fopen(argv[1],"rb"); if (!base) return 2;
    fseek(base,0,SEEK_END); long base_bytes=ftell(base);
    static struct block_cache cache; if (cache_init(&cache,1024*1024)) return 2;
    static struct dos_save save; static struct dos_titles_disk disk;
    disk=(struct dos_titles_disk){.base_read=base_read,.base_sectors=(uint32_t)(base_bytes/512),.cache=&cache};
    const char *op=argv[4];
    if (strcmp(argv[2],"-")) {
        journal=fopen(argv[2],"r+b"); if (!journal) return 2;
        fseek(journal,0,SEEK_END); long size=ftell(journal);
        struct dos_save_identity id={.game=DOS_SAVE_DESKTOP,.kernel=2}; memcpy(id.base,argv[3],65);
        struct dos_save_io io={file_read,file_write,file_flush,file_resize,0};
        /* TITLES_QUOTA: a smaller journal bound (a full journal refuses the removal). */
        if (getenv("TITLES_QUOTA")) save.quota=(uint32_t)strtoul(getenv("TITLES_QUOTA"),0,0);
        int e=dos_save_open(&save,&io,&id,(uint32_t)size);
        if (e) { printf("open error=%d\n",e); return 3; }
        disk.save=&save;
    }
    int e=0;
    if (!strcmp(op,"list")) {
        struct dos_title titles[DOS_TITLES_MAX]; unsigned n=0;
        e=dos_titles_list(&disk,titles,DOS_TITLES_MAX,&n);
        printf("list error=%d count=%u\n",e,n);
        for (unsigned i=0;!e && i<n;i++) printf("title %s kib=%u programs=%u\n",titles[i].name,titles[i].kib,titles[i].programs);
    } else if (!strcmp(op,"page")) {
        struct dos_title titles[DOS_TITLES_PAGE];unsigned n=0;bool more=false;
        e=dos_titles_page(&disk,titles,DOS_TITLES_PAGE,&n,argc>=6 ? argv[5] : 0,&more);
        printf("page error=%d count=%u more=%u\n",e,n,more);
        for(unsigned i=0;!e && i<n;i++)printf("title %s kib=%u programs=%u root=%s\n",titles[i].name,titles[i].kib,titles[i].programs,titles[i].location);
    } else if (!strcmp(op,"remove") && argc>=6) {
        uint32_t kib=0; e=dos_titles_remove(&disk,argv[5],&kib);
        printf("remove error=%d kib=%u\n",e,kib);
    } else if (!strcmp(op,"apply") && argc>=7) {
        struct dos_title_gone gone={.first=(uint32_t)strtoul(argv[6],0,0)};
        dos_title_copy(gone.name,argv[5]);
        unsigned removed=0; e=dos_titles_apply(&disk,&gone,1,&removed);
        printf("apply error=%d removed=%u\n",e,removed);
    } else if (!strcmp(op,"first") && argc>=6) {
        uint32_t first=0; e=dos_titles_base_first(&disk,argv[5],&first);
        printf("first error=%d cluster=%u\n",e,first);
    } else if (!strcmp(op,"read") && argc>=6) {
        /* fx-bc-dos2 PRIVATE_FILE: one file of the merged view; bytes as hex. */
        static uint8_t data[8192]; uint32_t n=0,cap=argc>=7 ? (uint32_t)strtoul(argv[6],0,0) : sizeof(data);
        if (cap>sizeof(data)) return 2;
        e=dos_titles_read(&disk,argv[5],data,cap,&n);
        printf("read error=%d bytes=%u sha=",e,n);
        for (uint32_t i=0;i<n;i++) printf("%02x",data[i]);
        printf("\n");
    } else if ((!strcmp(op,"entry") || !strcmp(op,"stat")) && argc>=6) {
        struct ciuki_dosvm_private_entry r={.version=1,.size=sizeof(r)};
        if (strlen(argv[5])>=sizeof(r.path)) return 2;
        strcpy(r.path,argv[5]);
        r.cursor=!strcmp(op,"stat") ? CIUKI_DOSVM_PRIVATE_STAT : argc>=7 ? (uint32_t)strtoul(argv[6],0,0) : 0;
        e=dos_titles_entry(&disk,&r);
        printf("entry error=%d cursor=%u name=%s attr=%u bytes=%u cluster=%u first=%u\n",e,r.cursor,r.name,r.attributes,r.file_size,r.cluster_bytes,r.first);
    } else if (!strcmp(op,"export") && argc>=6) {
        /* The merged view (journal over base) the VM would read. */
        FILE *out=fopen(argv[5],"wb"); if (!out) return 2;
        uint8_t sector[512];
        for (uint32_t lba=0;lba<disk.base_sectors && !e;lba++) {
            e=disk.save ? dos_save_read(disk.save,lba,sector) : -FS_ENOENT;
            if (e==-FS_ENOENT) e=base_read(0,lba,1,sector);
            if (!e && fwrite(sector,1,512,out)!=512) e=-FS_EIO;
        }
        if (fclose(out)) e=-FS_EIO;
        printf("export error=%d\n",e);
    } else return 2;
    if (disk.save) dos_save_release(&save);
    if (journal) fclose(journal);
    fclose(base); cache_destroy(&cache);
    fflush(stdout); /* preserve the operation result before sanitizer shutdown */
    return e ? 1 : 0;
}
