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
    assert(argc==2); char a[CFG_PATH_MAX],b[CFG_PATH_MAX],path[CFG_PATH_MAX],ra[CFG_PATH_MAX],rb[CFG_PATH_MAX],cfg[CFG_PATH_MAX];
    assert(!sh_join(a,sizeof(a),argv[1],"User A/Programs") && !sh_join(b,sizeof(b),argv[1],"User B/Programs"));
    /* fx-gta3: each session's seed record beside its desktop.cfg (<profile>/Settings), never in Programs. */
    assert(!sh_join(cfg,sizeof(cfg),argv[1],"User A/Settings/desktop.cfg") && !sh_seed_record_at(ra,sizeof(ra),cfg,"disk-tools"));
    assert(!sh_join(cfg,sizeof(cfg),argv[1],"User B/Settings/desktop.cfg") && !sh_seed_record_at(rb,sizeof(rb),cfg,"disk-tools"));
    assert(!strcmp(ra+strlen(argv[1]),"/User A/Settings/start-menu-disk-tools.seed"));
    assert(!sh_disk_tools_seed(a,ra));
    struct desk_launch_record *record=calloc(1,sizeof(*record)); assert(record);
    for (unsigned k=0;k<FM_DISK_TOOL_COUNT;k++) {
        char relative[160]; snprintf(relative,sizeof(relative),"Accessories/System Tools/%s.lnk",fm_disk_tools[k].label);
        assert(!sh_join(path,sizeof(path),a,relative) && !sh_shortcut_read(path,record));
        assert(!strcmp(record->target,"/Programs/files") && !strcmp(record->arguments,fm_disk_tools[k].argument));
    }
    assert(!sh_join(path,sizeof(path),a,"Accessories/System Tools/Disk Cleanup.lnk"));
    assert(!unlink(path) && !sh_disk_tools_seed(a,ra));
    struct stat st; assert(stat(path,&st) && errno==ENOENT);
    assert(!sh_disk_tools_seed(b,rb));
    assert(stat(path,&st) && errno==ENOENT);
    assert(!sh_join(path,sizeof(path),b,"Accessories/System Tools/Disk Cleanup.lnk") && !stat(path,&st));
    char legacy[CFG_PATH_MAX];
    assert(!sh_join(legacy,sizeof(legacy),a,".fx-bc-disk-tools") && stat(legacy,&st) && errno==ENOENT);
    assert(!stat(ra,&st) && !stat(rb,&st));
    /* fx-gta3: a profile an earlier release seeded keeps its deletions; its dot file leaves Programs. */
    char c[CFG_PATH_MAX],rc[CFG_PATH_MAX];
    assert(!sh_join(c,sizeof(c),argv[1],"User C/Programs") && !sh_mkdirs(c));
    assert(!sh_join(cfg,sizeof(cfg),argv[1],"User C/Settings/desktop.cfg") && !sh_seed_record_at(rc,sizeof(rc),cfg,"disk-tools"));
    assert(!sh_join(legacy,sizeof(legacy),c,".fx-bc-disk-tools") && !sh_write_atomic(legacy,"1\n",2));
    assert(!sh_disk_tools_seed(c,rc));
    assert(stat(legacy,&st) && errno==ENOENT && !stat(rc,&st));
    assert(!sh_join(path,sizeof(path),c,"Accessories") && stat(path,&st) && errno==ENOENT);   /* nothing re-added */
    assert(!sh_disk_tools_seed(c,rc) && stat(path,&st) && errno==ENOENT);
    /* Both copies present (a crash between record and unlink): the dot file still goes. */
    assert(!sh_write_atomic(legacy,"1\n",2) && !sh_disk_tools_seed(c,rc) && stat(legacy,&st) && errno==ENOENT);
    /* Shown as a folder: an empty one goes too; one holding a file stays, and the seed still counts as done. */
    char d[CFG_PATH_MAX],rd[CFG_PATH_MAX],inside[CFG_PATH_MAX];
    assert(!sh_join(d,sizeof(d),argv[1],"User D/Programs") && !sh_join(legacy,sizeof(legacy),d,".fx-bc-disk-tools"));
    assert(!sh_mkdirs(legacy));
    assert(!sh_join(cfg,sizeof(cfg),argv[1],"User D/Settings/desktop.cfg") && !sh_seed_record_at(rd,sizeof(rd),cfg,"disk-tools"));
    assert(!sh_disk_tools_seed(d,rd) && stat(legacy,&st) && errno==ENOENT && !stat(rd,&st));
    assert(!sh_join(path,sizeof(path),d,"Accessories") && stat(path,&st) && errno==ENOENT);
    assert(!unlink(rd) && !sh_mkdirs(legacy) && !sh_join(inside,sizeof(inside),legacy,"note.txt") && !sh_write_atomic(inside,"x",1));
    assert(!sh_disk_tools_seed(d,rd) && !stat(inside,&st) && !stat(rd,&st) && stat(path,&st) && errno==ENOENT);
    free(record); puts("PASS pwst menu: current-profile links, exact targets/arguments, independent users and retained deletion");
    puts("PASS fx-gta3 seed record: beside desktop.cfg, never in Programs; an earlier release's .fx-bc-disk-tools migrated and removed (file or empty folder)"); fflush(stdout);
    return 0;
}
