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
    assert(!ui_print_prepare() && ui.printing);
    struct cp_config c;assert(!cp_config_load(ui.print_root,&c) && c.default_printer==1);
    for(unsigned i=0;i<CP_PRINTERS;i++)assert(c.printers[i].present==(i<3));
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
