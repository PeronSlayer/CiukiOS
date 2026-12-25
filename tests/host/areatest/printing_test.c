/* Exact native recipe, production queue/renderers. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "../../../apps/libprint/areatest_root.h"
#include "../../../apps/wordpad/arguments.h"
#include "../../../sdk/netsurf/port/profile_argument.h"
struct app {int closed;};
static struct {int printing;char print_root[192];} ui;
static const char *scratch;
static void ui_path(const char *leaf,char *out,size_t size) {assert(snprintf(out,size,"%s/%s",scratch,leaf)>0);}
static uint64_t du_now(void) {struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000000u+t.tv_nsec;}
static unsigned elapsed_ms(uint64_t t) {return (unsigned)((du_now()-t)/1000000u);}
static void sleep_ms(struct app *a,unsigned ms) {(void)a;(void)ms;}
#include "../../../apps/areatest/printing.inc"
int main(int argc,char **argv) {
    assert(argc==2);scratch=argv[1];struct app app={0};
    assert(cp_areatest_root_valid("/Documents/SelfTest/AreaTest/Print"));
    assert(cp_areatest_root_valid("C:\\Documents\\SelfTest\\AreaTest\\Print"));
    assert(!cp_areatest_root_valid("/Documents/SelfTest/AreaTest/Print/../owner"));
    assert(!cp_areatest_root_valid("/WINDOWS/SPOOL"));
    int channel;const char *path,*profile="untouched";
    char *pad[]={"wordpad","--channel-fd=3","/Documents/SelfTest/AreaTest/print.txt",
                 "--areatest-print=/Documents/SelfTest/AreaTest/Print"};
    assert(!wp_arguments(4,pad,&channel,&path) && channel==3 && !strcmp(path,pad[2]));
    assert(!strcmp(getenv("CIUKI_AREATEST_PRINT_ROOT"),"/Documents/SelfTest/AreaTest/Print"));
    pad[3]="--areatest-print=/WINDOWS/SPOOL";assert(wp_arguments(4,pad,&channel,&path));
    pad[3]="second.txt";assert(wp_arguments(4,pad,&channel,&path));
    pad[3]="--unknown";assert(wp_arguments(4,pad,&channel,&path));
    pad[1]="--channel-fd=";assert(wp_arguments(3,pad,&channel,&path));
    assert(!unsetenv("CIUKI_AREATEST_PRINT_ROOT"));
    assert(ciuki_profile_argument("--ciuki-profile=/Documents/SelfTest/AreaTest/Browser",&profile)==1);
    assert(!strcmp(profile,"/Documents/SelfTest/AreaTest/Browser"));
    assert(ciuki_profile_argument("--ciuki-profile=",&profile)==-1);
    assert(ciuki_profile_argument("--ciuki-profile=relative",&profile)==-1);
    assert(!ciuki_profile_argument("file:///page.htm",&profile));
    assert(!ui_print_prepare() && ui.printing);
    struct cp_config c;assert(!cp_config_load(ui.print_root,&c) && c.default_printer==1);
    /* fx-u13integ2 / fx-u13uismall: this complete-config producer supplies
     * explicit dimensions, now marked known; unused slots stay exactly zero. */
    for(unsigned i=0;i<CP_PRINTERS;i++)
        assert(c.printers[i].present==(i<3 ? CP_PRESENT|CP_PAPER_KNOWN : 0));
    assert(!ui_print_drivers(&app));
    const char *names[]={"text.out","ps.out","pcl.out"};
    for(unsigned i=0;i<3;i++) {
        char path[256],data[4096];snprintf(path,sizeof(path),"%s/%s",ui.print_root,names[i]);
        FILE *f=fopen(path,"rb");assert(f);size_t n=fread(data,1,sizeof(data)-1,f);data[n]=0;assert(!fclose(f));
        assert(strstr(data,"AreaPrint42"));if(i==1)assert(!strncmp(data,"%!PS",4));
        if(i==2)assert(data[0]==27);
    }
    puts("PASS runtime native printing: exclusive private queue, three drivers, file output and no pending jobs");
}
