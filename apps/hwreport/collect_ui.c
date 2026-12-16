/* SPDX-License-Identifier: MIT
 * fx-testerlogs: the "Collect logs for CiukiOS" window (/Programs/hwreport
 * --collect). Start > Programs > Accessories > System Tools, the Hardware
 * Report window, Help's Help menu, the program-fault and shut-down-failure
 * dialogs all open it. The tester reads what is included and what is
 * removed, picks a destination (a USB stick, a floppy, another disk or a
 * mapped network drive, or Documents), sees the size estimate, saves, and
 * follows the progress. Upload is confined to this open window. */
#include "collect.h"
#include "upload.h"
#include "report_destination.h"
#include "l10n.h"
#include "../accessories/acc.h"
#include "../libdeskui/textarea.h"
#include "../libdeskui/job.h"
#include <ciuki/sizefmt.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { C_DETAILS=1, C_DEST, C_SAVE, C_CLOSE, C_STATUS, C_SIZE, C_CONFIRM,
       C_SEND, C_DESCRIPTION, C_UPLOAD_RESULT, C_SUMMARY=40 };
#define SUMMARY_LINES 11
struct collect_app {
    struct du_window window;
    struct du_ui ui;
    struct du_textarea details;
    struct du_job job;
    struct hr_native native;
    struct hr_collect c;
    char dest_label[HR_DESTS][64];
    char summary[SUMMARY_LINES][112];
    char size_text[160];
    char *details_text;
    int prepared, saving, finished;
    volatile int cancel;
    unsigned progress_item, progress_percent; /* 32-bit: atomic on i686 */
    unsigned uploading, phase;
    unsigned progress_reported;
    int send_checked;
    char description[DU_TEXT_MAX];
    struct hr_upload_result upload;
};
static void status(struct collect_app *a,const char *text)
{
    struct du_widget *w=du_get(&a->ui,C_STATUS);
    if (!strcmp(w->text,text)) return;
    du_set_text(w,text); du_invalidate_widget(&a->ui,C_STATUS);
}
static void dest_names(struct collect_app *a)
{
    for (unsigned i=0;i<a->c.dest_count;i++) {
        const struct hr_dest *d=&a->c.dests[i]; char free_text[32]="";
        if (d->free_known) { char size[24]; ciuki_format_size(size,sizeof(size),d->free); snprintf(free_text,sizeof(free_text),_(" (%s free)"),size); }
        if (d->kind==HR_DEST_DOCUMENTS) snprintf(a->dest_label[i],sizeof(a->dest_label[i]),_("Documents%s"),free_text);
        else snprintf(a->dest_label[i],sizeof(a->dest_label[i]),"%c: %s%s",'A'+d->drive,
                      d->kind==HR_DEST_USB ? _("USB stick") : d->kind==HR_DEST_FLOPPY ? _("floppy disk") : _("disk"),free_text);
    }
}
static const char *boot_word(unsigned end)
{
    return end==HR_BOOT_CLEAN ? _("ended normally") : end==HR_BOOT_FAILED ? _("did not end normally") :
           end==HR_BOOT_RUNNING ? _("running now") : _("end not recorded");
}
/* The short summary: what is included, what is removed, upload consent. */
static void summary(struct collect_app *a)
{
    const struct hr_bundle_plan *p=&a->c.plan; unsigned n=0;
    snprintf(a->summary[n++],sizeof(a->summary[0]),"%s",_("One file, CIUKILOG.ZIP, with what the CiukiOS team needs to study a problem:"));
    snprintf(a->summary[n++],sizeof(a->summary[0]),"%s",_("- the hardware report, the installed build and the driver states;"));
    if (p->boot_kept[2])
        snprintf(a->summary[n++],sizeof(a->summary[0]),_("- the logs of this boot, the previous one and the last failed one (%s);"),boot_word(p->boot_end[2]));
    else if (p->boot_kept[1]) snprintf(a->summary[n++],sizeof(a->summary[0]),_("- the logs of this boot and the previous one (%s);"),boot_word(p->boot_end[1]));
    else if (p->boot_kept[0]) snprintf(a->summary[n++],sizeof(a->summary[0]),"%s",_("- the log of this boot (there is no earlier one);"));
    else snprintf(a->summary[n++],sizeof(a->summary[0]),"%s",_("- no boot log could be read (see the list);"));
    snprintf(a->summary[n++],sizeof(a->summary[0]),"%s",_("- black box, crash, hang and startup records, the last self-test report."));
    snprintf(a->summary[n++],sizeof(a->summary[0]),"%s",_("Removed before saving: user, computer and network names, user folders and"));
    snprintf(a->summary[n++],sizeof(a->summary[0]),"%s",_("personal file names, addresses, e-mail and chat names, typed text."));
    snprintf(a->summary[n++],sizeof(a->summary[0]),"%s",_("Program, module, symbol and shortcut names are kept, installed or portable."));
    snprintf(a->summary[n++],sizeof(a->summary[0]),"%s",_("Only this window sends the scrubbed ZIP, when the box below is checked."));
    snprintf(a->summary[n++],sizeof(a->summary[0]),_("Open %s; the report page is linked there."),CIUKI_REPORT_URL);
    snprintf(a->summary[n++],sizeof(a->summary[0]),"%s",_("Upload the ZIP by hand through the form, with a description of the problem."));
    snprintf(a->summary[n++],sizeof(a->summary[0]),"%s",_("You can use another computer with Internet access."));
    while (n<SUMMARY_LINES) a->summary[n++][0]=0;
    for (unsigned i=0;i<SUMMARY_LINES;i++) { du_set_text(du_get(&a->ui,C_SUMMARY+(int)i),a->summary[i]); du_invalidate_widget(&a->ui,C_SUMMARY+(int)i); }
}
static const char *state_word(const struct hr_bundle_item *it)
{
    switch (it->state) {
    case HR_ITEM_MISSING: return _("not present");
    case HR_ITEM_FAILED: return it->error==-EPERM || it->error==-EACCES ? _("needs an administrator") : _("cannot be read");
    case HR_ITEM_OMITTED: return it->boot<3 && !strcmp(it->note,"not the last failed boot") ? _("left out: not the last failed boot") : _("left out: too large");
    case HR_ITEM_PARTIAL: return _("partly read");
    case HR_ITEM_DONE: return _("saved");
    default: return _("included");
    }
}
/* The details pane: each part, its size and state; the missing ones say why. */
static void details(struct collect_app *a)
{
    const struct hr_bundle_plan *p=&a->c.plan;
    size_t cap=16u*1024u; char *t=realloc(a->details_text,cap); if (!t) return;
    a->details_text=t; size_t n=0;
    n+=(size_t)snprintf(t+n,cap-n,"%s\n",a->c.level==HR_BUNDLE_COMPACT ?
        _("Smaller collection for this destination: the start and the end of each log.") :
        _("Full collection."));
    n+=(size_t)snprintf(t+n,cap-n,"%-26s %s\n","HARDWARE/CIUKIREP.TXT",a->c.report_error ? _("cannot be read") : _("included"));
    for (unsigned i=0;i<p->count && n<cap-200;i++) {
        const struct hr_bundle_item *it=&p->items[i]; char size[24]="";
        if (it->size) ciuki_format_size(size,sizeof(size),it->size);
        n+=(size_t)snprintf(t+n,cap-n,"%-26s %-9s %s\n",it->zip_name,size,state_word(it));
    }
    n+=(size_t)snprintf(t+n,cap-n,"%-26s %s\n","STATE/STATE.TXT",a->c.state_error ? _("cannot be read") : _("included"));
    (void)du_ta_set_text(&a->details,t,n);
    du_invalidate_widget(&a->ui,C_DETAILS);
}
static void size_line(struct collect_app *a)
{
    char estimate[24],upper[24];
    ciuki_format_size(estimate,sizeof(estimate),a->c.plan.estimate);
    ciuki_format_size(upper,sizeof(upper),a->c.plan.upper);
    const struct hr_dest *d=a->c.dest_count ? &a->c.dests[a->c.selected] : NULL;
    if (d && d->free_known && d->free<a->c.plan.estimate)
        snprintf(a->size_text,sizeof(a->size_text),_("About %s: not enough free space here."),estimate);
    else snprintf(a->size_text,sizeof(a->size_text),_("About %s (at most %s)."),estimate,upper);
    du_set_text(du_get(&a->ui,C_SIZE),a->size_text); du_invalidate_widget(&a->ui,C_SIZE);
}
static void prepare(void *ctx) { struct collect_app *a=ctx; hr_collect_prepare(&a->c,&a->native); }
static void step(void *ctx,unsigned item,unsigned items,uint64_t done,uint64_t total)
{
    struct collect_app *a=ctx;
    if (item==HR_PROGRESS_FINALISING || item==HR_PROGRESS_SYNCING || item==HR_PROGRESS_PUBLISHING) {
        unsigned previous=__atomic_exchange_n(&a->phase,item,__ATOMIC_RELAXED);
        if (previous!=item) {
            fprintf(stderr,"[collector] event=stage phase=%s\n", /* l10n-ignore: bounded diagnostic record */
                    item==HR_PROGRESS_FINALISING ? "finalising" : item==HR_PROGRESS_SYNCING ? "syncing" : "publishing");
            du_wake(&a->ui);
        }
        return;
    }
    if (!a->progress_reported) {
        a->progress_reported=1;
        fprintf(stderr,"[collector] event=progress item=%u\n",item); /* l10n-ignore: bounded diagnostic record */
    }
    (void)items;
    unsigned percent=total ? (unsigned)(done*100u/total) : 0u;
    __atomic_store_n(&a->progress_item,item,__ATOMIC_RELAXED); __atomic_store_n(&a->progress_percent,percent>100u ? 100u : percent,__ATOMIC_RELAXED);
    du_wake(&a->ui);
}
static void save(void *ctx)
{
    struct collect_app *a=ctx;
    struct hr_bundle_progress p={a,step,&a->cancel};
    if (!hr_collect_save(&a->c,&p)) {
        if (a->send_checked) {
            __atomic_store_n(&a->uploading,1,__ATOMIC_RELAXED); du_wake(&a->ui);
            fprintf(stderr,"[collector] event=stage phase=uploading\n"); /* l10n-ignore: bounded diagnostic record */
        }
        hr_upload_file(a->c.saved_path,a->send_checked,a->description,&a->cancel,&a->upload);
    }
}
static void buttons(struct collect_app *a)
{
    du_get(&a->ui,C_SAVE)->disabled=!a->prepared || a->saving || !a->c.dest_count || a->c.plan_error;
    du_get(&a->ui,C_DEST)->disabled=!a->prepared || a->saving || a->c.dest_count<2;
    du_get(&a->ui,C_SEND)->disabled=a->saving;
    du_get(&a->ui,C_DESCRIPTION)->disabled=a->saving;
    du_set_text(du_get(&a->ui,C_CLOSE),a->saving ? C_("button:collect logs","&Cancel") : C_("button:collect logs","&Close"));
    du_invalidate(&a->ui,(struct du_rect){0,0,640,480});
}
static void finished_status(struct collect_app *a)
{
    char text[256], where[64]; const struct hr_dest *d=&a->c.dests[a->c.selected];
    /* Round 2: the file actually published (CIUKILOG.ZIP, or CIUKILnn.ZIP where it cannot be replaced safely). */
    const char *leaf=strrchr(a->c.saved_path,'/'); leaf=leaf && leaf[1] ? leaf+1 : HR_BUNDLE_FILE;
    if (d->kind==HR_DEST_DOCUMENTS) snprintf(where,sizeof(where),_("Documents\\%s"),leaf);
    else snprintf(where,sizeof(where),"%c:\\%s",'A'+d->drive,leaf);
    int e=a->c.saved;
    if (e==-ECANCELED) snprintf(text,sizeof(text),"%s",_("Canceled. Nothing was saved."));
    else if (e==-ENOSPC) snprintf(text,sizeof(text),_("Not enough space on %s. Nothing was saved: choose another destination."),a->dest_label[a->c.selected]);
    else if (e==-ENODEV) snprintf(text,sizeof(text),"%s",_("The medium was removed or changed. Nothing was saved."));
    else if (e) snprintf(text,sizeof(text),_("Saving failed: %s (%d). Nothing was saved."),ciuki_strerror(-e),-e);
    else {
        char size[24]; ciuki_format_size(size,sizeof(size),a->c.result.bytes);
        unsigned left=a->c.result.missing+a->c.result.failed+a->c.result.partial;
        if (left) snprintf(text,sizeof(text),_("Saved %s (%s). %u parts could not be collected: see the list."),where,size,left);
        else snprintf(text,sizeof(text),_("Saved %s (%s)."),where,size);
    }
    status(a,text);
}
static void idle(void *ctx)
{
    struct collect_app *a=ctx;
    if (a->saving && !du_job_ready(&a->job)) {
        unsigned percent=__atomic_load_n(&a->progress_percent,__ATOMIC_RELAXED), item=__atomic_load_n(&a->progress_item,__ATOMIC_RELAXED);
        unsigned phase=__atomic_load_n(&a->phase,__ATOMIC_RELAXED);
        char text[160];
        if (a->cancel) snprintf(text,sizeof(text),"%s",_("Canceling..."));
        else if (__atomic_load_n(&a->uploading,__ATOMIC_RELAXED)) snprintf(text,sizeof(text),"%s",_("Sending the saved ZIP to ciukios.com... Cancel stops the upload."));
        else if (phase==HR_PROGRESS_SYNCING) snprintf(text,sizeof(text),"%s",_("Syncing the ZIP. Keep the medium connected. Cancel stops saving."));
        else if (phase==HR_PROGRESS_PUBLISHING) snprintf(text,sizeof(text),"%s",_("Publishing CIUKILOG.ZIP. Keep the medium connected."));
        else if (phase==HR_PROGRESS_FINALISING || percent==100) snprintf(text,sizeof(text),"%s",_("Finalising the ZIP. Keep the medium connected. Cancel stops saving."));
        else snprintf(text,sizeof(text),_("Collecting and saving: %u%% (%s). Keep the medium connected."),percent,
                      item<a->c.plan.count ? a->c.plan.items[item].zip_name : "");
        status(a,text);
        return;
    }
    if (!du_job_ready(&a->job)) return;
    du_job_finish(&a->job);
    if (!a->prepared) {
        a->prepared=1;
        if (!a->c.dest_count) status(a,_("No writable destination. Insert a USB stick or a floppy disk and open this window again."));
        else if (a->c.plan_error) status(a,_("The logs cannot be listed. Restart the computer and try again."));
        else {
            const struct hr_bundle_item *boot=&a->c.plan.items[0];
            status(a,boot->state==HR_ITEM_FAILED && (boot->error==-EPERM || boot->error==-EACCES) ?
                _("Reading the system logs needs an administrator: only the other parts will be saved.") :
                _("Review the list, choose where to save, then click Save."));
        }
        dest_names(a);
        if (a->c.dest_count) du_set_text(du_get(&a->ui,C_DEST),a->dest_label[a->c.selected]);
        summary(a); details(a); size_line(a);
        if (a->c.dest_count) du_focus(&a->ui,C_DETAILS);
        fprintf(stderr,"[collector] event=ready destinations=%u selected=%u kind=%u plan_error=%d\n", /* l10n-ignore: bounded diagnostic record */
                a->c.dest_count,a->c.selected,a->c.dest_count ? a->c.dests[a->c.selected].kind : 0,a->c.plan_error);
    } else if (a->saving) {
        a->saving=0; a->finished=1;
        details(a); finished_status(a);
        if (!a->c.saved) {
            char text[700];
            snprintf(text,sizeof(text),"%s %s\n\n%s",hr_upload_message(a->upload.status),a->upload.code,
                     a->upload.status==HR_UPLOAD_OK ? "" : CIUKI_REPORT_URL);
            du_message(&a->ui,C_UPLOAD_RESULT,_("Collect logs for CiukiOS"),text,
                       a->upload.status==HR_UPLOAD_OK || a->upload.status==HR_UPLOAD_SKIPPED ? DU_DLG_ICON_INFO : DU_DLG_ICON_WARNING,
                       NULL,0,0,0);
        }
        fprintf(stderr,"[collector] event=finished error=%d upload=%u code=%s\n", /* l10n-ignore: no paths, description or identities */
                a->c.saved,(unsigned)a->upload.status,a->upload.code[0] ? a->upload.code : "-");
    }
    buttons(a);
}
static void event(struct du_ui *ui,const struct du_event *e,void *ctx)
{
    struct collect_app *a=ctx;
    if (e->type!=DU_EV_ACTIVATE && e->type!=DU_EV_DIALOG) return;
    if (e->type==DU_EV_ACTIVATE && e->id==C_CLOSE) {
        if (a->saving) { a->cancel=1; status(a,_("Canceling...")); }
        else du_window_close(&a->window);
        return;
    }
    if (!a->prepared || a->saving || a->job.started) return;
    if (e->type==DU_EV_ACTIVATE && e->id==C_DEST && a->c.dest_count) {
        hr_collect_select(&a->c,(a->c.selected+1)%a->c.dest_count);
        du_set_text(du_get(ui,C_DEST),a->dest_label[a->c.selected]);
        details(a); size_line(a); summary(a); buttons(a);
    }
    if (e->type==DU_EV_ACTIVATE && e->id==C_SAVE && a->c.dest_count) {
        const char *choices[]={C_("dialog:collect logs","&Save"),C_("dialog:collect logs","&Cancel")};
        char text[384];   /* the Italian text and a long destination label */
        snprintf(text,sizeof(text),_("Save CIUKILOG.ZIP on %s?\nAn earlier CIUKILOG.ZIP is replaced only by a complete new file; where that is not safe the new file is CIUKIL01.ZIP or the next free name."),a->dest_label[a->c.selected]);
        du_message(ui,C_CONFIRM,_("Collect logs for CiukiOS"),text,DU_DLG_ICON_QUESTION,choices,2,0,1);
    }
    if (e->type==DU_EV_DIALOG && e->id==C_CONFIRM && e->index==0) {
        a->cancel=0; a->saving=1; a->progress_percent=0; a->progress_item=0; a->uploading=0; a->phase=0; a->progress_reported=0;
        a->upload=(struct hr_upload_result){.status=HR_UPLOAD_SKIPPED};
        a->send_checked=du_get(ui,C_SEND)->value;
        snprintf(a->description,sizeof(a->description),"%s",du_get(ui,C_DESCRIPTION)->text);
        int error=du_job_start_ui(&a->job,save,a,&a->ui);
        if (error) { a->saving=0; status(a,_("Unable to start saving.")); }
        else status(a,_("Collecting and saving: 0%. Keep the medium connected."));
        buttons(a);
    }
}
static void build_widgets(struct collect_app *a)
{
    for (unsigned i=0;i<SUMMARY_LINES;i++) du_add(&a->ui,DU_LABEL,C_SUMMARY+(int)i,(struct du_rect){12,8+16*(int)i,616,16},"");
    struct du_widget *w=du_add(&a->ui,DU_TEXTAREA,C_DETAILS,(struct du_rect){12,190,616,120},"");
    w->data=&a->details; a->details.readonly=1;
    du_add(&a->ui,DU_CHECKBOX,C_SEND,(struct du_rect){12,318,616,20},_("Send to ciukios.com when connected"))->value=1;
    du_add(&a->ui,DU_LABEL,13,(struct du_rect){12,347,184,20},_("Description (optional):"));
    du_add(&a->ui,DU_EDIT,C_DESCRIPTION,(struct du_rect){200,342,428,24},"");
    du_add(&a->ui,DU_LABEL,12,(struct du_rect){12,383,90,20},_("Save on:"));
    du_add(&a->ui,DU_BUTTON,C_DEST,(struct du_rect){104,378,300,26},"")->disabled=1;
    du_add(&a->ui,DU_LABEL,C_SIZE,(struct du_rect){412,383,216,20},"");
    du_add(&a->ui,DU_BUTTON,C_SAVE,(struct du_rect){348,414,136,26},C_("button:collect logs","&Save"))->disabled=1;
    du_add(&a->ui,DU_BUTTON,C_CLOSE,(struct du_rect){492,414,136,26},C_("button:collect logs","&Close"));
    du_add(&a->ui,DU_STATUS,C_STATUS,(struct du_rect){0,452,640,28},_("Looking for the logs and the hardware report..."));
}
int hr_collect_main(int channel)
{
    struct collect_app *a=calloc(1,sizeof(*a)); if (!a) return 1;
    if (du_ta_init(&a->details,16u*1024u)) { free(a); return 1; }
    if (du_window_open(&a->window,&a->ui,channel,640,480,_("Collect logs for CiukiOS"))) { du_ta_free(&a->details); free(a); return 1; }
    du_help_topic(&a->ui,"reportproblem");
    a->window.user=a; a->ui.user=a; a->ui.event=event;
    build_widgets(a);
    if (du_job_start_ui(&a->job,prepare,a,&a->ui)) status(a,_("Unable to start collection worker."));
    int r=du_run(&a->window,idle,a);
    a->cancel=1; du_job_finish(&a->job);
    hr_collect_free(&a->c); hr_native_free(&a->native); du_ta_free(&a->details); free(a->details_text);
    du_window_destroy(&a->window); free(a); return r<0 ? 1 : 0;
}
