#include "../boot_buffers_fixture.h"
/* fx-deskspin: the layout-1 listing work of the kernel's directory reads
 * (proc/posixpath.c px_getdents_locked, fs/vfs.c FindFirst/FindNext) on the
 * view table of image d6b4284d (38 built-in views + the 65 rows of its
 * /System/Update/NATIVE.LAY), for the folders the desktop's shortcut worker
 * and Start menu scan list. The table is answered unsealed (the computation
 * before fx-deskspin: every nested view's parent mapped again, each mapping
 * a scan of the whole table) and sealed (nl_namespace_seal): the answers must
 * be identical and the sealed work at most a tenth. Also checks the ASCII
 * fast path of cu_unicode_upper against the table's binary search for every
 * BMP code. Counts: path_decode calls made by native_namespace.c (link with
 * -Wl,--wrap=path_decode,--wrap=path_equal).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "native_namespace.h"
#include "path.h"
#include "../../shared/unicode_upper.inc"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define CHECK(x) do { if(!(x)) { printf("FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while(0)
int __real_path_decode(const char **,uint16_t *);
bool __real_path_equal(const char *,const char *);
static unsigned long long decodes,equals;
int __wrap_path_decode(const char **s,uint16_t *c) { decodes++; return __real_path_decode(s,c); }
bool __wrap_path_equal(const char *a,const char *b) { equals++; return __real_path_equal(a,b); }
static const char marker[]=
    "CIUKI-NATIVE-LAYOUT 1\n"
    "view\t/Documents/Music\t/CiukiOS/Shared/Music\n"
    "view\t/Documents/Pictures\t/CiukiOS/Shared/Pictures\n"
    "view\t/Documents/Videos\t/CiukiOS/Shared/Videos\n"
    "view\t/DOCUME~1\t/CiukiOS/Shared/Documents\n"
    "view\t/Program Files/COMMON~1\t/Programs/Common Files\n"
    "view\t/Programs/areatest\t/CiukiOS/System/Applications/areatest\n"
    "view\t/Programs/briefcase\t/CiukiOS/System/Applications/briefcase\n"
    "view\t/Programs/calc\t/CiukiOS/System/Applications/calc\n"
    "view\t/Programs/charmap\t/CiukiOS/System/Applications/charmap\n"
    "view\t/Programs/ciukide\t/CiukiOS/System/Applications/ciukide\n"
    "view\t/Programs/ciuknote\t/CiukiOS/System/Applications/ciuknote\n"
    "view\t/Programs/clipbrd\t/CiukiOS/System/Applications/clipbrd\n"
    "view\t/Programs/clock\t/CiukiOS/System/Applications/clock\n"
    "view\t/Programs/control\t/CiukiOS/System/Applications/control\n"
    "view\t/Programs/dcc\t/CiukiOS/System/Applications/dcc\n"
    "view\t/Programs/demo\t/CiukiOS/System/Applications/demo\n"
    "view\t/Programs/desktop\t/CiukiOS/System/Applications/desktop\n"
    "view\t/Programs/diskmaint\t/CiukiOS/System/Applications/diskmaint\n"
    "view\t/Programs/diskmgmt\t/CiukiOS/System/Applications/diskmgmt\n"
    "view\t/Programs/dosbox\t/CiukiOS/System/Applications/dosbox\n"
    "view\t/Programs/files\t/CiukiOS/System/Applications/files\n"
    "view\t/Programs/freecell\t/CiukiOS/System/Applications/freecell\n"
    "view\t/Programs/gfxdemo\t/CiukiOS/System/Applications/gfxdemo\n"
    "view\t/Programs/hearts\t/CiukiOS/System/Applications/hearts\n"
    "view\t/Programs/hello\t/CiukiOS/System/Applications/hello\n"
    "view\t/Programs/help\t/CiukiOS/System/Applications/help\n"
    "view\t/Programs/hwreport\t/CiukiOS/System/Applications/hwreport\n"
    "view\t/Programs/libc_smoke\t/CiukiOS/System/Applications/libc_smoke\n"
    "view\t/Programs/logview\t/CiukiOS/System/Applications/logview\n"
    "view\t/Programs/lua\t/CiukiOS/System/Applications/lua\n"
    "view\t/Programs/mail\t/CiukiOS/System/Applications/mail\n"
    "view\t/Programs/mines\t/CiukiOS/System/Applications/mines\n"
    "view\t/Programs/mixer\t/CiukiOS/System/Applications/mixer\n"
    "view\t/Programs/mplayer\t/CiukiOS/System/Applications/mplayer\n"
    "view\t/Programs/msconfig\t/CiukiOS/System/Applications/msconfig\n"
    "view\t/Programs/music\t/CiukiOS/System/Applications/music\n"
    "view\t/Programs/netshare\t/CiukiOS/System/Applications/netshare\n"
    "view\t/Programs/netsurf\t/CiukiOS/System/Applications/netsurf\n"
    "view\t/Programs/paint\t/CiukiOS/System/Applications/paint\n"
    "view\t/Programs/printers\t/CiukiOS/System/Applications/printers\n"
    "view\t/Programs/quickview\t/CiukiOS/System/Applications/quickview\n"
    "view\t/Programs/recorder\t/CiukiOS/System/Applications/recorder\n"
    "view\t/Programs/regedit\t/CiukiOS/System/Applications/regedit\n"
    "view\t/Programs/resmeter\t/CiukiOS/System/Applications/resmeter\n"
    "view\t/Programs/scandisk\t/CiukiOS/System/Applications/scandisk\n"
    "view\t/Programs/schedtask\t/CiukiOS/System/Applications/schedtask\n"
    "view\t/Programs/sectest\t/CiukiOS/System/Applications/sectest\n"
    "view\t/Programs/serial\t/CiukiOS/System/Applications/serial\n"
    "view\t/Programs/solitaire\t/CiukiOS/System/Applications/solitaire\n"
    "view\t/Programs/sysinfo\t/CiukiOS/System/Applications/sysinfo\n"
    "view\t/Programs/sysmon\t/CiukiOS/System/Applications/sysmon\n"
    "view\t/Programs/tasks\t/CiukiOS/System/Applications/tasks\n"
    "view\t/Programs/tcc\t/CiukiOS/System/Applications/tcc\n"
    "view\t/Programs/telnet\t/CiukiOS/System/Applications/telnet\n"
    "view\t/Programs/terminal\t/CiukiOS/System/Applications/terminal\n"
    "view\t/Programs/update\t/CiukiOS/System/Applications/update\n"
    "view\t/Programs/viewer\t/CiukiOS/System/Applications/viewer\n"
    "view\t/Programs/welcome\t/CiukiOS/System/Applications/welcome\n"
    "view\t/Programs/wordpad\t/CiukiOS/System/Applications/wordpad\n"
    "view\t/PROGRA~1\t/Programs\n"
    "view\t/Windows/COMMAND/ciuki-shell\t/CiukiOS/System/Commands/ciuki-shell\n"
    "view\t/Windows/COMMAND/ciuki-update\t/CiukiOS/System/Commands/ciuki-update\n"
    "view\t/Windows/COMMAND/cmd\t/CiukiOS/System/Commands/cmd\n"
    "view\t/Windows/COMMAND/scp\t/CiukiOS/System/Commands/scp\n"
    "view\t/Windows/STARTM~1\t/CiukiOS/Shared/Start Menu\n"
    "end\n"
    ;
/* The physical folders listed and their entries (names only). Start Menu:
 * the All Users Programs tree the first logon seeds (start_layout.h). */
struct folder { const char *path; unsigned count; const char *names[24]; };
static const struct folder folders[]={
    {"/Programs",5,{"Common Files","Installers","telegram","telegram-licenses.txt","telegram.ico"}},
    {"/Programs/Installers",1,{"Quake III Arena Demo"}},
    {"/Programs/Installers/Quake III Arena Demo",3,{"Q3ADemo.exe","Q3A_EULA.txt","README.txt"}},
    {"/CiukiOS/Shared/Desktop",2,{"Quake III Arena Demo","CiukiGram Messaging.lnk"}},
    {"/CiukiOS/Shared/Start Menu/Programs",7,{"StartUp","CiukiGram Messaging.lnk","Accessories","Games","Developer",
        "Internet Explorer.lnk","Terminal.lnk"}},
    {"/CiukiOS/Shared/Start Menu/Programs/Accessories",14,{"Communications","Entertainment","System Tools","Calculator.lnk",
        "WordPad.lnk","Notepad.lnk","CiukPaint.lnk","Image Viewer.lnk","Briefcase.lnk","Clock.lnk","Files.lnk","Paint.lnk",
        "Character Map.lnk","Address Book.lnk"}},
    {"/CiukiOS/Shared/Start Menu/Programs/Accessories/System Tools",17,{"Hardware Report.lnk","ScanDisk.lnk",
        "System Configuration.lnk","Log Viewer.lnk","Clipboard Viewer.lnk","Resource Meter.lnk","Scheduled Tasks.lnk",
        "Disk Management.lnk","System Information.lnk","System Monitor.lnk","Welcome to CiukiOS.lnk","Registry Editor.lnk",
        "Character Map.lnk","Disk Cleanup.lnk","Disk Defragmenter.lnk","Backup.lnk","Drive Converter.lnk"}},
    {"/CiukiOS/Shared/Start Menu/Programs/Accessories/Entertainment",6,{"CD Player.lnk","Media Player.lnk",
        "Music Player.lnk","Volume Control.lnk","Sound Recorder.lnk","Quake III Arena Demo.lnk"}},
    {"/CiukiOS/Shared/Start Menu/Programs/Accessories/Communications",4,{"Phone Dialer.lnk","Serial Terminal.lnk",
        "Direct Cable Connection.lnk","Telnet.lnk"}},
    {"/CiukiOS/Shared/Start Menu/Programs/Games",2,{"Classic Games","DOS Games"}},
    {"/CiukiOS/Shared/Start Menu/Programs/Games/Classic Games",4,{"Minesweeper.lnk","Solitaire.lnk","FreeCell.lnk","Hearts.lnk"}},
    {"/CiukiOS/Shared/Start Menu/Programs/Games/DOS Games",8,{"Doom.lnk","Wolfenstein 3D.lnk","Warcraft II.lnk",
        "Duke Nukem 3D.lnk","Quake.lnk","Commander Keen.lnk","Prince of Persia.lnk","Lemmings.lnk"}},
    {"/CiukiOS/Shared/Start Menu/Programs/Developer",6,{"Hello.lnk","CiukIDE.lnk","Tiny C Compiler.lnk",
        "libc smoke test.lnk","lua.lnk","Graphics Demo.lnk"}},
    {"/CiukiOS/Shared/Start Menu/Programs/StartUp",0,{0}},
};
struct tally { unsigned long long decodes,equals,ns; unsigned hidden,kinds,views; char names[4096]; };
static unsigned long long now_ns(void)
{ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (unsigned long long)t.tv_sec*1000000000ull+(unsigned long long)t.tv_nsec; }
/* One complete listing as px_getdents_locked does it. */
static void list(const struct nl_namespace *n,const struct folder *f,struct tally *t)
{
    for(unsigned i=0;i<f->count;i++) {
        if(nl_namespace_child_hidden(n,f->path,f->names[i])) { t->hidden++; continue; }
        if(nl_namespace_entry_kind(n,f->path,f->names[i])) t->kinds++;
    }
    for(unsigned index=0;;index++) {
        const char *target=0,*leaf=nl_namespace_child_view(n,f->path,index,&target);
        if(!leaf) break;
        t->views++;
        size_t used=strlen(t->names);
        snprintf(t->names+used,sizeof(t->names)-used,"%s>%s;",leaf,target);
    }
}
static void measure(const struct nl_namespace *n,const struct folder *f,struct tally *t)
{
    memset(t,0,sizeof(*t)); decodes=equals=0;
    unsigned long long start=now_ns();
    list(n,f,t);
    t->ns=now_ns()-start; t->decodes=decodes; t->equals=equals;
}
static uint16_t reference_upper(uint16_t c)
{
    if(c>='a' && c<='z') return (uint16_t)(c-32);
    unsigned l=0,r=sizeof(cu_case_map)/sizeof(cu_case_map[0]);
    while(l<r) { unsigned m=l+(r-l)/2; if(cu_case_map[m].lower<c) l=m+1; else r=m; }
    return l<sizeof(cu_case_map)/sizeof(cu_case_map[0]) && cu_case_map[l].lower==c ? cu_case_map[l].upper : c;
}
int main(void)
{
    setvbuf(stdout,0,_IONBF,0);
    for(unsigned c=0;c<0x10000;c++) CHECK(cu_unicode_upper((uint16_t)c)==reference_upper((uint16_t)c) && path_upper((uint16_t)c)==reference_upper((uint16_t)c));
    puts("PASS fx-deskspin cu_unicode_upper: the ASCII fast path equals the table search for all 65536 BMP codes");
    struct nl_namespace *n=calloc(1,sizeof(*n)); CHECK(n);
    nl_namespace_init(n,1); CHECK(!nl_namespace_defaults(n)); unsigned builtin=n->count;
    CHECK(!nl_namespace_marker(n,marker,sizeof(marker)-1));
    printf("table builtin=%u image=%u views=%u\n",builtin,n->count-builtin,n->count);
    CHECK(n->count==103 && !n->sealed);
    unsigned long long before_decodes=0,after_decodes=0,before_ns=0,after_ns=0,before_equals=0,after_equals=0;
    for(unsigned i=0;i<sizeof(folders)/sizeof(*folders);i++) {
        struct tally *a=calloc(1,sizeof(*a)),*b=calloc(1,sizeof(*b)); CHECK(a && b);
        n->sealed=false; measure(n,&folders[i],a);
        nl_namespace_seal(n); CHECK(n->sealed); measure(n,&folders[i],b);
        CHECK(a->hidden==b->hidden && a->kinds==b->kinds && a->views==b->views && !strcmp(a->names,b->names));
        printf("listing %s entries=%u child_views=%u: unsealed decodes=%llu equals=%llu us=%llu, sealed decodes=%llu equals=%llu us=%llu\n",
               folders[i].path,folders[i].count,a->views,a->decodes,a->equals,a->ns/1000,b->decodes,b->equals,b->ns/1000);
        before_decodes+=a->decodes; after_decodes+=b->decodes; before_equals+=a->equals; after_equals+=b->equals;
        before_ns+=a->ns; after_ns+=b->ns;
        /* 54 bundled programs and /Program Files/COMMON~1 (/Programs/Common Files). */
        if(!strcmp(folders[i].path,"/Programs")) CHECK(a->views==55 && b->decodes*10<=a->decodes && b->equals*10<=a->equals);
        free(a); free(b);
    }
    CHECK(after_decodes*10<=before_decodes && after_equals*5<=before_equals);
    /* A view added after the seal is answered as before (the seal is cleared). */
    CHECK(!nl_namespace_add(n,"/Programs/zz-late","/CiukiOS/System/Applications/zz-late",NL_NS_MACHINE,0,0,false) && !n->sealed);
    const char *late=0; unsigned index=0; const char *leaf;
    while((leaf=nl_namespace_child_view(n,"/Programs",index++,0))) if(!strcmp(leaf,"zz-late")) late=leaf;
    CHECK(late);
    nl_namespace_seal(n); late=0; index=0;
    while((leaf=nl_namespace_child_view(n,"/Programs",index++,0))) if(!strcmp(leaf,"zz-late")) late=leaf;
    CHECK(late);
    printf("PASS fx-deskspin listing cost: %u folders of the shortcut and Start menu scans, identical answers; "
           "decodes %llu -> %llu, path_equal %llu -> %llu, host us %llu -> %llu\n",
           (unsigned)(sizeof(folders)/sizeof(*folders)),before_decodes,after_decodes,before_equals,after_equals,before_ns/1000,after_ns/1000);
    nl_namespace_free(n); free(n);
    return 0;
}
