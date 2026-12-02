/* Native parser results for the translated compatibility command lines.
 * SPDX-License-Identifier: MIT */
#include "../desktop/replay_base.h"
int ciuki_dosvm(uint32_t,struct ciuki_dosvm_command *);
#define main files_guest_main
#include "../../../apps/files/files.c"
#undef main
#include "../../../apps/control/control.h"
#include "../../../apps/accessories/scandisk.h"
#include <assert.h>
/* Manifest I/O is outside these argument cases; never opened by the parser. */
static const struct fm_vfs empty_fs;
const struct fm_vfs *fm_native_vfs(void) { return &empty_fs; }
int main(void)
{
    assert(cp_page_index("display")==CP_DISPLAY);
    assert(cp_page_index("datetime")==CP_DATETIME);
    struct files_request *r=malloc(sizeof(*r));assert(r);files_request_init(r);
    char *explore[]={"files","--explore","--select=/WINDOWS/CALC.EXE"};
    assert(!files_parse(r,3,explore,0)&&r->presentation==2&&!strcmp(r->path,"/WINDOWS")&&
        !strcmp(r->select_target,"/WINDOWS/CALC.EXE"));
    files_request_init(r);char *open[]={"files","--open","/WINDOWS"};
    assert(!files_parse(r,3,open,0)&&r->presentation==1&&!strcmp(r->path,"/WINDOWS"));
    files_request_init(r);char *defrag[]={"files","--disk-tool=defrag:D"};
    assert(!files_parse(r,2,defrag,0)&&r->disk_tool==FM_TOOL_DEFRAG&&r->disk_tool_drive==3);
    int channel,test,preview;const char *path;
    char *scan[]={"scandisk","--preview","/mnt/d/"};
    assert(!scandisk_arguments(3,scan,&channel,&test,&path,&preview)&&channel==3&&preview&&scandisk_drive_of(path)==3);
    char *just_preview[]={"scandisk","--preview"};
    assert(!scandisk_arguments(2,just_preview,&channel,&test,&path,&preview)&&!path&&preview);
    char *bad[]={"scandisk","--bad"};assert(scandisk_arguments(2,bad,&channel,&test,&path,&preview));
    free(r);puts("PASS stock compatibility native parsers: display panel, Explorer presentation/selection, Defrag D:, ScanDisk D: and preview");
    return 0;
}
