/* SPDX-License-Identifier: MIT */
#include "fake_vfs.h"
#include "../../../apps/files/operations.h"
#include "../../../apps/w32srv/registry.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct wr_server registry;
static uint32_t exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{size_t count=0;uint32_t e=wr_dispatch(&registry,42,in,n,out,cap,&count);*used=(uint32_t)count;return e;}
static void installed(const char *id,const char *name,const char *version)
{
    char path[256];snprintf(path,sizeof(path),"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\%s",id);
    assert(!fm_registry_root_set(W32R_HKLM,path,"DisplayName",name));
    assert(!fm_registry_root_set(W32R_HKLM,path,"DisplayVersion",version));
}
int main(int argc,char **argv)
{
    assert(argc==2);fake_image_tree();struct fm_convert_compat c;
    assert(!fm_convert_compatibility(&fake_vfs,2,&c) && c.version==1 && !c.found && !c.incomplete && !c.blocked);
    fake_file("/Save2dsk.bin",12,0);fake_file("/SQUATDVR.SYS",12,0);
    assert(!fm_convert_compatibility(&fake_vfs,2,&c) && c.found==2 && !c.incomplete);
    assert(strstr(c.text,"Save2dsk.bin") && strstr(c.text,"SyQuest"));
    struct wr_io io;wr_posix_io(&io,argv[1]);assert(wr_init(&registry,&io,0));fm_registry_exchange=exchange;
    installed("SC","System Commander","2.9");installed("DM","Ontrack Disk Manager","7.03");
    installed("PD","PhDISK","4.99");installed("AD","ASPIDISK","4.00");
    assert(!fm_convert_compatibility(&fake_vfs,2,&c) && c.found==6 && c.blocked && !c.incomplete);
    installed("SC","System Commander","3.0");installed("DM","Ontrack Disk Manager","7.04");
    installed("PD","PhDISK","5.0");installed("AD","ASPIDISK","4.01");
    assert(!fm_convert_compatibility(&fake_vfs,2,&c) && c.found==2 && !c.blocked && !c.incomplete);
    installed("SC","System Commander","");
    assert(!fm_convert_compatibility(&fake_vfs,2,&c) && c.blocked && c.found==3);
    fm_registry_exchange=NULL;wr_destroy(&registry);fake_assert_clean();fake_reset();
    puts("PASS Converter catalogue: firmware files, legacy DOS drivers, real HKLM Uninstall, version boundaries and unknown System Commander blocked");
    fflush(stdout);
    return 0;
}
