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
static unsigned stock_mode;
#define STOCK_MODE stock_mode
static char command[32767];
static int append(unsigned *at,const char *s)
{
    size_t n=strlen(s);if(n>=sizeof(command)-*at)return 0;
    memcpy(command+*at,s,n+1);*at+=(unsigned)n;return 1;
}
#include "../../../apps/accessories/stock_arguments.h"
static int translated(unsigned mode,const char *tail,char **argv)
{
    unsigned at=0;command[0]=0;stock_mode=mode;
    assert(!stock_arguments(&at,tail));
    int n=stock_split(command);assert(n>=0);argv[0]="files";
    for(int k=0;k<n;k++)argv[k+1]=stock_argv[k];
    return n+1;
}
static int stat_path(void *ctx,const char *path,struct fm_meta *meta)
{(void)ctx;*meta=(struct fm_meta){.type=strstr(path,"file.txt")?FM_FILE:FM_DIR};return 0;}
static int list_path(void *ctx,const char *path,unsigned flags,fm_emit emit,void *out)
{
    (void)ctx;(void)path;(void)flags;
    const char *names[]={"mnt","d","Games","A B","file.txt"};
    for(unsigned k=0;k<sizeof(names)/sizeof(*names);k++) {
        struct fm_meta meta={.type=FM_DIR};
        int result=emit(names[k],&meta,out);if(result)return result;
    }
    return 0;
}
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
    static const struct {const char *name,*panel;} panels[]={
        {"desk.cpl","display"},{"desktop","display"},{"color","display"},
        {"sysdm.cpl","system"},{"timedate.cpl","datetime"},{"date/time","datetime"},
        {"intl.cpl","regional"},{"international","regional"},{"main.cpl","mouse"},
        {"mouse","mouse"},{"keyboard","keyboard"},{"printers","printers"},
        {"mmsys.cpl","multimedia"},{"joy.cpl","joystick"},{"inetcpl.cpl","internet"},
        {"appwiz.cpl","programs"},{"powercfg.cpl","power"},{"access.cpl","access"},
        {"netcpl.cpl","network"},{"telephon.cpl","telephony"}
    };
    char *args[33];
    for(unsigned k=0;k<sizeof(panels)/sizeof(*panels);k++) {
        for(int uppercase=0;uppercase<2;uppercase++) {
            char alias[64];snprintf(alias,sizeof(alias),"%s",panels[k].name);
            if(uppercase)for(char *c=alias;*c;c++)if(*c>='a'&&*c<='z')*c-=32;
            assert(translated(1,alias,args)==2&&!strncmp(args[1],"--panel=",8));
            assert(!strcmp(args[1]+8,panels[k].panel)&&cp_page_index(args[1]+8)==cp_page_index(panels[k].panel));
            assert(cp_page_index(args[1]+8)>=0);
        }
    }
    const struct {const char *tail,*folder,*selection;} paths[]={
        {"/e,D:\\..\\Games","/mnt/d/Games",""},
        {"/e,D:\\.\\Games\\..\\..\\Games","/mnt/d/Games",""},
        {"/e,D:\\\\Games\\.\\","/mnt/d/Games",""},
        {"/e,/select,D:\\..\\Games\\file.txt","/mnt/d/Games","/mnt/d/Games/file.txt"},
        {"/e,/select,D:\\Games\\..\\..\\Games\\.\\file.txt","/mnt/d/Games","/mnt/d/Games/file.txt"},
        {"/e,C:\\..\\Games","/Games",""}
    };
    struct fm_vfs fs={.list=list_path,.stat_path=stat_path};char canonical[FM_PATH];
    for(unsigned k=0;k<sizeof(paths)/sizeof(*paths);k++) {
        int argc=translated(2,paths[k].tail,args);files_request_init(r);
        assert(!files_parse(r,argc,args,0)&&r->presentation==2);
        assert(!strcmp(r->path,paths[k].folder)&&!strcmp(r->select_target?r->select_target:"",paths[k].selection));
        assert(!fm_canonical(&fs,r->path,canonical)&&!strcmp(canonical,paths[k].folder));
        if(r->select_target&&r->select_target[0])assert(fm_canonical(&fs,r->select_target,canonical)==-ENOTDIR);
    }
    free(r);puts("PASS stock compatibility native parsers: display panel, Explorer presentation/selection, Defrag D:, ScanDisk D: and preview");
    return 0;
}
