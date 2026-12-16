/* SPDX-License-Identifier: MIT
 * Drive the actual collector confirmation, worker and completion paths. */
#include "../../apps/hwreport/collect_ui.c"
#include <assert.h>
#include <time.h>
static uint32_t pixels[640*480];
static unsigned saves, uploads;
static int save_error, hold;
static enum hr_upload_status outcome;
static unsigned entered;
static unsigned hold_stage;
int hr_collect_save(struct hr_collect *c,const struct hr_bundle_progress *p)
{
    saves++;assert(p && p->cancel);c->saved=save_error;
    if(p->step){p->step(p->ctx,0,1,1,2);p->step(p->ctx,0,1,2,2);}
    if (hold_stage) {
        p->step(p->ctx,hold_stage,1,2,2);
        __atomic_store_n(&entered,1,__ATOMIC_RELEASE);
        for (unsigned i=0;!*p->cancel && i<2000;i++) {struct timespec t={.tv_nsec=1000000};nanosleep(&t,NULL);}
        c->saved=-ECANCELED;return c->saved;
    }
    if(!save_error){strcpy(c->saved_path,"/mnt/f/CIUKILOG.ZIP");c->result.bytes=1234;}
    return save_error;
}
void hr_collect_select(struct hr_collect *c,unsigned n) { c->selected=n; }
void du_window_close(struct du_window *w) { (void)w; }
void hr_upload_file(const char *path,int checked,const char *description,volatile int *cancel,struct hr_upload_result *r)
{
    uploads++;assert(!strcmp(path,"/mnt/f/CIUKILOG.ZIP") && !strcmp(description,"A collector problem"));
    __atomic_store_n(&entered,1,__ATOMIC_RELEASE);
    for(unsigned i=0;hold && !*cancel && i<1000;i++) {struct timespec t={.tv_nsec=1000000};nanosleep(&t,NULL);}
    *r=(struct hr_upload_result){.status=*cancel ? HR_UPLOAD_CANCELED : checked ? outcome : HR_UPLOAD_SKIPPED};
    if(r->status==HR_UPLOAD_OK)strcpy(r->code,"ABCD1234");
}
static struct collect_app *fixture(void)
{
    struct collect_app *a=calloc(1,sizeof(*a));assert(a);du_init(&a->ui,pixels,640,480);
    assert(!du_ta_init(&a->details,16384));build_widgets(a);
    a->prepared=1;a->c.dest_count=1;a->c.dests[0].kind=HR_DEST_USB;a->c.dests[0].drive=5;
    strcpy(a->dest_label[0],"F: USB");du_set_text(du_get(&a->ui,C_DESCRIPTION),"A collector problem");
    buttons(a);saves=uploads=entered=hold_stage=0;save_error=hold=0;outcome=HR_UPLOAD_OK;return a;
}
static void start(struct collect_app *a)
{
    unsigned before=saves;
    struct du_event e={.type=DU_EV_ACTIVATE,.id=C_SAVE};event(&a->ui,&e,a);
    assert(a->ui.dialog.kind && saves==before);du_dialog_close(&a->ui);
    e=(struct du_event){.type=DU_EV_DIALOG,.id=C_CONFIRM,.index=0};event(&a->ui,&e,a);
    assert(a->saving && du_get(&a->ui,C_SEND)->disabled && du_get(&a->ui,C_DESCRIPTION)->disabled);
}
static void finish(struct collect_app *a)
{
    for(unsigned i=0;!du_job_ready(&a->job) && i<2000;i++){struct timespec t={.tv_nsec=1000000};nanosleep(&t,NULL);}
    assert(du_job_ready(&a->job));idle(a);assert(!a->saving && !a->job.started && saves==1);
    assert(!du_get(&a->ui,C_SEND)->disabled);
}
static void destroy(struct collect_app *a)
{du_ta_free(&a->details);free(a->details_text);free(a);}
int main(void)
{
    for(unsigned mode=0;mode<5;mode++) {
        struct collect_app *a=fixture();assert(du_get(&a->ui,C_SEND)->value==1);
        if(mode==1)du_get(&a->ui,C_SEND)->value=0;
        if(mode==2)outcome=HR_UPLOAD_OFFLINE;
        if(mode==3)outcome=HR_UPLOAD_TLS;
        if(mode==4)save_error=-EIO;
        start(a);finish(a);assert(uploads==(mode==4 ? 0u : 1u));
        if(mode==4)assert(!a->ui.dialog.kind);
        else {
            assert(a->ui.dialog.kind && strstr(du_get(&a->ui,C_STATUS)->text,"CIUKILOG.ZIP"));
            if(mode==0)assert(strstr(a->ui.dialog.text,"ABCD1234"));
            else assert(strstr(a->ui.dialog.text,CIUKI_REPORT_URL));
            if(mode==1)assert(!a->uploading && strstr(a->ui.dialog.text,"Upload disabled. The ZIP is saved."));
            if(mode==2)assert(strstr(a->ui.dialog.text,"Offline: no Internet route. The ZIP is saved."));
            assert(a->upload.status==(mode==0?HR_UPLOAD_OK:mode==1?HR_UPLOAD_SKIPPED:mode==2?HR_UPLOAD_OFFLINE:HR_UPLOAD_TLS));
        }
        destroy(a);
    }
    /* A second failed save must not retain the preceding upload's receipt.
     * The diagnostic completion record also consumes this state. */
    struct collect_app *again=fixture();start(again);finish(again);
    assert(again->upload.status==HR_UPLOAD_OK && again->upload.code[0]);
    du_dialog_close(&again->ui);save_error=-ENODEV;start(again);
    for(unsigned i=0;!du_job_ready(&again->job) && i<2000;i++){struct timespec t={.tv_nsec=1000000};nanosleep(&t,NULL);}
    assert(du_job_ready(&again->job));idle(again);
    assert(again->c.saved==-ENODEV && again->upload.status==HR_UPLOAD_SKIPPED && !again->upload.code[0]);
    destroy(again);
    struct collect_app *a=fixture();hold=1;start(a);
    for(unsigned i=0;!__atomic_load_n(&entered,__ATOMIC_ACQUIRE) && i<2000;i++){struct timespec t={.tv_nsec=1000000};nanosleep(&t,NULL);}
    assert(__atomic_load_n(&entered,__ATOMIC_ACQUIRE));idle(a);
    assert(strstr(du_get(&a->ui,C_STATUS)->text,"ciukios.com"));
    a->ui.dirty=0;idle(a);assert(!a->ui.dirty); /* unchanged progress must let du_run block */
    struct du_event close={.type=DU_EV_ACTIVATE,.id=C_CLOSE};event(&a->ui,&close,a);
    assert(a->cancel);finish(a);assert(a->upload.status==HR_UPLOAD_CANCELED && strstr(a->ui.dialog.text,CIUKI_REPORT_URL));destroy(a);
    const unsigned stages[]={HR_PROGRESS_FINALISING,HR_PROGRESS_SYNCING,HR_PROGRESS_PUBLISHING};
    const char *const names[]={"Finalising","Syncing","Publishing"};
    for (unsigned i=0;i<3;i++) {
        a=fixture();hold_stage=stages[i];start(a);
        for(unsigned j=0;!__atomic_load_n(&entered,__ATOMIC_ACQUIRE) && j<2000;j++){struct timespec t={.tv_nsec=1000000};nanosleep(&t,NULL);}
        assert(__atomic_load_n(&entered,__ATOMIC_ACQUIRE));idle(a);
        assert(strstr(du_get(&a->ui,C_STATUS)->text,names[i]));
        a->ui.dirty=0;idle(a);assert(!a->ui.dirty);
        event(&a->ui,&close,a);assert(strstr(du_get(&a->ui,C_STATUS)->text,"Canceling"));
        finish(a);assert(a->c.saved==-ECANCELED && !uploads);destroy(a);
    }
    puts("PASS logupload collector: checked default, confirmation before save, consent/description snapshot, worker progress and cancel, saved path preserved, report code/failure/manual fallback, no upload after save failure");
    return 0;
}
