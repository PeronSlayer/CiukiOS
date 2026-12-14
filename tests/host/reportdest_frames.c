/* SPDX-License-Identifier: MIT
 * Exercise the collector's production summary, final status and widget layout.
 * The native worker is excluded by section GC; no filesystem or upload calls. */
#include "../../apps/hwreport/collect_ui.c"
#include "../../apps/accessories/help.h"
#include <assert.h>
static uint32_t pixels[640*480];
int main(int argc,char **argv)
{
    assert(argc==2);
    struct collect_app *a=calloc(1,sizeof(*a));assert(a);
    du_init(&a->ui,pixels,640,480);
    assert(!du_ta_init(&a->details,16384));
    build_widgets(a);
    assert(du_get(&a->ui,C_SEND)->kind==DU_CHECKBOX && du_get(&a->ui,C_SEND)->value==1);
    assert(du_get(&a->ui,C_DESCRIPTION)->kind==DU_EDIT);
    assert(du_text_width(du_get(&a->ui,C_SEND)->text)+30<=du_get(&a->ui,C_SEND)->box.w);
    assert(du_text_width(du_get(&a->ui,13)->text)<=du_get(&a->ui,13)->box.w);
    a->c.dest_count=1;a->c.dests[0].kind=HR_DEST_USB;a->c.dests[0].drive=5;
    strcpy(a->c.saved_path,"/drives/F/CIUKIL01.ZIP");
    int it=ciuki_intl_language()==CIUKI_LANG_IT;
    summary(a);
    assert(strstr(a->summary[8],CIUKI_REPORT_URL));
    assert(strstr(a->summary[9],it?"modulo":"form"));
    assert(strstr(a->summary[9],it?"descrizione":"description"));
    for(unsigned i=0;i<SUMMARY_LINES;i++) {
        struct du_widget *w=du_get(&a->ui,C_SUMMARY+(int)i);
        assert(du_text_width(a->summary[i])<=w->box.w);
        assert(w->box.y+w->box.h<=du_get(&a->ui,C_DETAILS)->box.y);
        assert(strlen(a->summary[i])<sizeof(a->summary[i])-1);
    }
    for(unsigned partial=0;partial<2;partial++) {
        a->c.result.missing=partial;
        finished_status(a);
        assert(strstr(du_get(&a->ui,C_STATUS)->text,"CIUKIL01.ZIP"));
        assert(strstr(a->summary[8],CIUKI_REPORT_URL));
        du_render(&a->ui);
        char path[1024];snprintf(path,sizeof(path),"%s/collect-%u.xrgb",argv[1],partial);
        FILE *fp=fopen(path,"wb");assert(fp);assert(fwrite(pixels,4,640*480,fp)==640*480);assert(!fclose(fp));
    }
    int topic=help_topic_find("reportproblem");assert(topic>=0);
    const char *help=help_text((unsigned)topic);
    assert(strstr(help,CIUKI_REPORT_URL) && !strstr(help,"%s"));
    assert(strstr(help,it?"modulo":"form") && strstr(help,it?"descrizione":"description"));
    du_ta_free(&a->details);free(a);
    puts("PASS report destination: collector complete/partial frames, fit, translated Help and manual form instruction");
    return 0;
}
