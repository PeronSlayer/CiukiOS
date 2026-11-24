/* The actual capture store shared by NET USE, Printers, GDI and DOS.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/print.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
int main(int argc,char **argv)
{
    assert(argc==2);setvbuf(stdout,NULL,_IONBF,0);const char *root=argv[1];assert(!cp_init(root));
    char target[CP_PATH];assert(cp_capture_target(root,0,target)==-1&&errno==ENOENT);
    unsigned printer;assert(!cp_add_printer(root,"Network Laser","\\\\server\\laser",CP_PCL,&printer));
    assert(!cp_capture_connect(root,0,"\\\\server\\laser"));
    unsigned owner;assert(!cp_capture_get(root,0,&owner)&&owner==printer);
    assert(!cp_capture_target(root,0,target)&&!strcmp(target,"\\\\server\\laser"));
    struct cp_config config;assert(!cp_config_load(root,&config)&&config.printers[printer].driver==CP_PCL);
    assert(!cp_capture_connect(root,1,"\\\\server\\raw"));assert(!cp_capture_target(root,1,target)&&!strcmp(target,"\\\\server\\raw"));
    assert(cp_capture_connect(root,3,"\\\\server\\raw")==-1&&errno==EINVAL);
    assert(cp_capture_connect(root,0,"/dev/lpt0")==-1&&errno==EINVAL);
    assert(!cp_capture_set(root,0,CP_PRINTERS));assert(cp_capture_target(root,0,target)==-1&&errno==ENOENT);
    assert(!cp_capture_target(root,1,target));
    puts("PASS persistent per-user LPT capture, existing queue/driver reuse, RAW queue creation, query/end and invalid devices");return 0;
}
