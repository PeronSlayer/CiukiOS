/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_STARTUP_HEADER
#define CIUKI_STARTUP_HEADER "../../../apps/control/startup_disk.h"
#endif
#include CIUKI_STARTUP_HEADER
#include <assert.h>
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
    puts("PASS runtime Startup Disk formatter, exact geometry, missing source and invalid capacity refusals");
    return 0;
}
