/* The runtime shortcut witness must decode and name the actual source.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/areatest/link_witness.h"
#include <assert.h>
static void put(const char *path,const void *bytes,size_t n)
{ FILE *f=fopen(path,"wb");assert(f && fwrite(bytes,1,n,f)==n && !fclose(f)); }
int main(int argc,char **argv)
{
    assert(argc==2);char path[192];snprintf(path,sizeof(path),"%s/probe.lnk",argv[1]);
    assert(!at_ui_has_link(argv[1],NULL));
    put(path,"CIUKLNK",7);assert(!at_ui_has_link(argv[1],NULL));
    struct desk_launch_record r={.label="alpha",.target="/scratch/alpha.txt",.show=1};
    uint8_t bytes[DESK_LINK_BYTES+1];unsigned n=desk_link_encode(&r,bytes,DESK_LINK_BYTES);assert(n);
    put(path,bytes,n);
    assert(at_ui_has_link(argv[1],NULL) && at_ui_has_link(argv[1],r.target));
    assert(!at_ui_has_link(argv[1],"/owner/file.txt"));
    put(path,bytes,n-1);assert(!at_ui_has_link(argv[1],r.target));
    strcpy(r.arguments,"owner-data");n=desk_link_encode(&r,bytes,DESK_LINK_BYTES);assert(n);put(path,bytes,n);
    assert(!at_ui_has_link(argv[1],r.target));
    memset(bytes,'x',sizeof(bytes));put(path,bytes,sizeof(bytes));assert(!at_ui_has_link(argv[1],NULL));
    assert(!unlink(path));assert(!at_ui_has_link(argv[1],NULL));
    puts("PASS runtime shortcut witness: full decode, exact target, no argument tail, corrupt/truncated/oversized/missing refusal");
}
