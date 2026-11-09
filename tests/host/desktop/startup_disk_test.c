/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_STARTUP_HEADER
#define CIUKI_STARTUP_HEADER "../../../apps/control/startup_disk.h"
#endif
#include CIUKI_STARTUP_HEADER
#include <assert.h>
#include <sys/stat.h>
#include <unistd.h>
static const void *find_bytes(const void *hay,size_t n,const void *needle,size_t k)
{ for(size_t i=0;k<=n && i<=n-k;i++) if(!memcmp((const char *)hay+i,needle,k)) return (const char *)hay+i; return NULL; }
int main(int argc,char **argv)
{
    assert(argc==4);unsigned sectors=(unsigned)strtoul(argv[2],NULL,10);uint8_t *image;
    if(sectors==720) {assert(cp_startup_disk(argv[1],sectors,&image)==-ENOSPC && !image);puts("PASS full repair payload refuses insufficient 360 KiB capacity");return 0;}
    assert(!cp_startup_disk(argv[1],sectors,&image) && image);
    assert(image[510]==0x55 && image[511]==0xaa && !memcmp(image+54,"FAT12   ",8));
    unsigned root=(1+2*(unsigned)(image[22]|image[23]<<8))*512,found=0;
    for(unsigned i=0;i<(unsigned)(image[17]|image[18]<<8);i++)
        if(!memcmp(image+root+i*32,"DOSFSCK EXE",11))found++;
    assert(found==1 && "Startup Disk must contain the actual FAT32 checker");
    FILE *f=fopen(argv[3],"wb");assert(f && fwrite(image,512,sectors,f)==sectors && !fclose(f));free(image);
    assert(cp_startup_disk(argv[1],2000,&image)==-EINVAL && !image);
    assert(cp_startup_disk("/not-present",sectors,&image)==-ENOENT && !image);
    /* fx-l10n: Italian without IT\COMMAND.COM keeps the English disk; with it
     * the disk carries the Italian menu, COUNTRY=039 and the Italian shell. */
    static const char marker[]="FAKE-ITALIAN-FREECOM";
    assert(!ciuki_intl_set_language("it"));
    assert(!cp_startup_disk(argv[1],sectors,&image) && image);
    assert(!find_bytes(image,(size_t)sectors*512,"COUNTRY=039",11));free(image);
    char path[512];snprintf(path,sizeof(path),"%s/IT",argv[1]);mkdir(path,0755);
    snprintf(path,sizeof(path),"%s/IT/COMMAND.COM",argv[1]);
    f=fopen(path,"wb");assert(f && fwrite(marker,1,sizeof(marker)-1,f)==sizeof(marker)-1 && !fclose(f));
    assert(!cp_startup_disk(argv[1],sectors,&image) && image);
    assert(find_bytes(image,(size_t)sectors*512,"COUNTRY=039",11) && find_bytes(image,(size_t)sectors*512,"MENU Disco di avvio di CiukiOS",30) &&
           find_bytes(image,(size_t)sectors*512,marker,sizeof(marker)-1) && find_bytes(image,(size_t)sectors*512,"unit\x85 CD",8));
    free(image);assert(!unlink(path));snprintf(path,sizeof(path),"%s/IT",argv[1]);assert(!rmdir(path));
    assert(!ciuki_intl_set_language("en"));
    puts("PASS runtime Startup Disk formatter, exact geometry, missing source and invalid capacity refusals");
    return 0;
}
