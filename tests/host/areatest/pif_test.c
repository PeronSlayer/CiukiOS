/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "../desktop/replay_base.h"
int ciuki_dosvm(uint32_t,struct ciuki_dosvm_command *);
#include "../../../apps/areatest/pif_fixture.h"
#include "../../../apps/dosbox/pif_launch.h"
#include <assert.h>
int main(void) {
    assert(!dosbox_pif_requires_waited(0,1,0,1,1)); /* cx2.pif, properties only */
    assert(dosbox_pif_requires_waited(0,1,0,1,0));  /* execution still waited */
    assert(dosbox_pif_requires_waited(0,1,0,0,1));
    assert(dosbox_pif_requires_waited(1,1,0,1,1));  /* cannot turn the witness into a shell */
    assert(dosbox_pif_requires_waited(0,1,1,1,1));
    uint8_t bytes[DOSBOX_PIF_BYTES];assert(!at_pif_fixture(bytes));
    /* Independent checks of the PIFEX chain and the 386 memory fields. */
    assert(!memcmp(bytes+0x171,"MICROSOFT PIFEX",14));
    unsigned at=0x171,next=0,start=0;
    for(unsigned count=0;count<5;count++) {
        assert(at+22<=sizeof(bytes));
        start=(unsigned)bytes[at+18]|(unsigned)bytes[at+19]<<8;
        if(!memcmp(bytes+at,"WINDOWS 386 3.0",15))break;
        next=(unsigned)bytes[at+16]|(unsigned)bytes[at+17]<<8;assert(next!=0xffff);at=next;
    }
    assert(!memcmp(bytes+at,"WINDOWS 386 3.0",15) && start+104<=sizeof(bytes));
    assert(((unsigned)bytes[start]|(unsigned)bytes[start+1]<<8)==200);
    assert(!bytes[start+8] && !bytes[start+9]); /* EMS None */
    assert(((unsigned)bytes[start+12]|(unsigned)bytes[start+13]<<8)==1024);
    struct dosbox_profile loaded;dosbox_profile_default(&loaded,"C:\\AREAPIF.COM");
    assert(!dosbox_pif_import(bytes,sizeof(bytes),&loaded));
    assert(loaded.conventional==200 && loaded.ems==DOSBOX_MEMORY_NONE && loaded.xms==1024 && loaded.dpmi==2048 && loaded.quickedit && loaded.screen==DOSBOX_SCREEN_GRAPHICS);
    assert(!setenv("CIUKI_AREATEST_DOS_SETTINGS","/Documents/SelfTest/AreaTest/DOS",1));
    char path[192];assert(!dosbox_profile_path(loaded.key,path,sizeof(path)) && !strncmp(path,"/Documents/SelfTest/AreaTest/DOS/",sizeof("/Documents/SelfTest/AreaTest/DOS/")-1));
    assert(!unsetenv("CIUKI_AREATEST_DOS_SETTINGS"));
    puts("PASS scratch PIF: independent section offsets, imported fields and isolated profile path");
}
