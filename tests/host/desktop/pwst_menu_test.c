/* SPDX-License-Identifier: MIT */
#include <ciuki/abi.h>
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include "../../../apps/desktop/disk_tools_io.h"
#include <assert.h>
int main(int argc,char **argv)
{
    assert(argc==2); char a[CFG_PATH_MAX],b[CFG_PATH_MAX],path[CFG_PATH_MAX];
    assert(!sh_join(a,sizeof(a),argv[1],"User A/Programs") && !sh_join(b,sizeof(b),argv[1],"User B/Programs"));
    assert(!sh_disk_tools_seed(a));
    struct desk_launch_record *record=calloc(1,sizeof(*record)); assert(record);
    for (unsigned k=0;k<FM_DISK_TOOL_COUNT;k++) {
        char relative[160]; snprintf(relative,sizeof(relative),"Accessories/System Tools/%s.lnk",fm_disk_tools[k].label);
        assert(!sh_join(path,sizeof(path),a,relative) && !sh_shortcut_read(path,record));
        assert(!strcmp(record->target,"/Programs/files") && !strcmp(record->arguments,fm_disk_tools[k].argument));
    }
    assert(!sh_join(path,sizeof(path),a,"Accessories/System Tools/Disk Cleanup.lnk"));
    assert(!unlink(path) && !sh_disk_tools_seed(a));
    struct stat st; assert(stat(path,&st) && errno==ENOENT);
    assert(!sh_disk_tools_seed(b));
    assert(stat(path,&st) && errno==ENOENT);
    assert(!sh_join(path,sizeof(path),b,"Accessories/System Tools/Disk Cleanup.lnk") && !stat(path,&st));
    free(record); puts("PASS pwst menu: current-profile links, exact targets/arguments, independent users and retained deletion"); fflush(stdout);
    return 0;
}
