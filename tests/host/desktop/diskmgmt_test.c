/* Real toolkit pointer/keyboard flows; effect seam verifies requests.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/systools/diskmgmt.h"
#include "acc_test.h"
#include <errno.h>
static struct dm_request request;
static struct dm_snapshot snapshot;
static int pending,release_job,error,restart,calls;
static char letter;
static int begin(void *ctx,const struct dm_request *q)
{ (void)ctx;assert(!pending);request=*q;pending=1;release_job=0;calls++;return 0; }
static int poll(void *ctx,struct dm_snapshot *s,int *e,char *l,int *r)
{ (void)ctx;if(!pending || !release_job)return 0;*s=snapshot;*e=error;*l=letter;*r=restart;pending=0;return 1; }
static void settle(struct dm_app *a) { release_job=1;dmv_poll(a);assert(!a->busy); }
static void choose(struct dm_app *a,unsigned i)
{
    struct du_widget *w=du_get(a->ui,DMV_LIST);
    at_click(a->ui,w->box.x+25,w->box.y+DU_ROW+DU_ROW*(int)i+DU_ROW/2);
    assert(a->selected==(int)i);
}
static void confirm(struct du_ui *u,unsigned which)
{ struct du_rect b=du_dialog_button(u,which);assert(b.w);at_click(u,b.x+b.w/2,b.y+b.h/2); }
static void frame(struct dm_app *a,const char *folder,const char *name)
{ a->ui->dirty=1;du_render(a->ui);at_save(folder,name,a->ui); }
int main(int argc,char **argv)
{
    assert(argc==2);const char *folder=argv[1];
    struct dm_app *a=calloc(1,sizeof(*a));struct du_ui *u=calloc(1,sizeof(*u));uint32_t *pixels=calloc(DM_WIDTH*DM_HEIGHT,4);assert(a && u && pixels);
    snapshot.disk[0].present=1;snapshot.disk[0].id.sectors=8388608;strcpy(snapshot.disk[0].id.model,"IBM Travelstar");
    snapshot.count=3;
    snapshot.region[0]=(struct dm_region){.disk=0,.number=1,.start=2048,.sectors=1048576,.system=1,.active=1,.mounted=1,.letter='C',.filesystem=32,.available=123*1048576u,.space_known=1};strcpy(snapshot.region[0].label,"CIUKIOS");
    snapshot.region[1]=(struct dm_region){.disk=0,.number=2,.start=1050624,.sectors=2097152,.filesystem=32};strcpy(snapshot.region[1].label,"GAMES");
    snapshot.region[2]=(struct dm_region){.disk=0,.start=3147776,.sectors=5240832,.free=1};
    du_init(u,pixels,DM_WIDTH,DM_HEIGHT);struct dm_host host={.administrator=1,.begin=begin,.poll=poll};dmv_init(a,u,&host);assert(a->busy);settle(a);
    choose(a,0);assert(du_get(u,DMV_DELETE)->disabled && du_get(u,DMV_FORMAT)->disabled);frame(a,folder,"diskmgmt-overview");
    choose(a,2);at_click_widget(u,DMV_NEW);assert(a->editing);assert(!strcmp(du_get(u,DMV_SIZE)->text,"2559"));frame(a,folder,"diskmgmt-new");
    du_set_text(du_get(u,DMV_SIZE),"128");at_click_widget(u,DMV_APPLY);assert(du_dialog_id(u)==DMV_CONFIRM);frame(a,folder,"diskmgmt-create-confirm");
    confirm(u,1);assert(!a->busy && a->editing);at_click_widget(u,DMV_EXTENDED);assert(a->pending.kind==PT_EXTENDED);
    at_click_widget(u,DMV_PRIMARY);assert(a->pending.kind==PT_PRIMARY);
    at_click_widget(u,DMV_APPLY);confirm(u,0);assert(a->busy && request.op==DM_CREATE && request.sectors==128*2048u);settle(a);
    choose(a,1);at_click_widget(u,DMV_FORMAT);assert(a->editing);du_set_text(du_get(u,DMV_LABEL),"GAMES");
    at_click_widget(u,DMV_QUICK);assert(!du_get(u,DMV_QUICK)->value);frame(a,folder,"diskmgmt-format-full");
    at_click_widget(u,DMV_APPLY);assert(du_dialog_id(u)==DMV_CONFIRM);frame(a,folder,"diskmgmt-format-confirm");confirm(u,0);
    assert(a->busy && request.op==DM_FORMAT && request.flags==0 && !strcmp(request.label,"GAMES"));
    letter='E';snapshot.region[1].letter='E';snapshot.region[1].mounted=1;settle(a);
    assert(du_dialog_id(u)==DMV_RESULT && strstr(a->message,"E:") && du_get(u,DMV_FORMAT)->disabled && !du_get(u,DMV_DELETE)->disabled);
    frame(a,folder,"diskmgmt-formatted");at_tap(u,DU_KEY_ENTER);letter=0;
    snapshot.region[1].letter=0;snapshot.region[1].mounted=0;at_click_widget(u,DMV_REFRESH);settle(a);
    choose(a,1);at_click_widget(u,DMV_FORMAT);at_click_widget(u,DMV_APPLY);confirm(u,0);assert(request.flags==CIUKI_FORMAT_QUICK);
    letter='E';snapshot.region[1].letter='E';snapshot.region[1].mounted=1;settle(a);assert(strstr(a->message,"E:"));frame(a,folder,"diskmgmt-mounted");at_tap(u,DU_KEY_ENTER);letter=0;
    choose(a,1);at_click_widget(u,DMV_DELETE);assert(du_dialog_id(u)==DMV_CONFIRM);frame(a,folder,"diskmgmt-delete-confirm");confirm(u,0);assert(a->busy && request.op==DM_DELETE);error=-EBUSY;settle(a);frame(a,folder,"diskmgmt-refused");at_tap(u,DU_KEY_ENTER);error=0;
    choose(a,1);at_click_widget(u,DMV_DELETE);confirm(u,0);snapshot.region[1].letter=0;snapshot.region[1].mounted=0;snapshot.region[1].free=1;
    settle(a);assert(!a->snapshot.region[1].letter);frame(a,folder,"diskmgmt-deleted");
    int before=calls;at_click_widget(u,DMV_REFRESH);assert(a->busy && calls==before+1 && request.op==DM_REFRESH);settle(a);
    /* A free extended interval defaults to logical; it cannot become an
     * overlapping primary. Invalid input never starts a worker. */
    snapshot.region[2].logical=1;at_click_widget(u,DMV_REFRESH);settle(a);choose(a,2);at_click_widget(u,DMV_NEW);
    assert(a->pending.kind==PT_LOGICAL && du_get(u,DMV_PRIMARY)->disabled);frame(a,folder,"diskmgmt-logical");
    du_set_text(du_get(u,DMV_SIZE),"-1");before=calls;at_click_widget(u,DMV_APPLY);assert(calls==before && du_dialog_id(u)==DMV_RESULT);at_tap(u,DU_KEY_ENTER);at_click_widget(u,DMV_CANCEL);
    a->host.administrator=0;at_click_widget(u,DMV_REFRESH);settle(a);assert(du_get(u,DMV_NEW)->disabled);frame(a,folder,"diskmgmt-standard");before=calls;
    dmv_event(u,&(struct du_event){.type=DU_EV_ACTIVATE,.id=DMV_DELETE},a);assert(calls==before);
    a->host.administrator=0; /* Guest follows the same refused mutation route. */
    dmv_event(u,&(struct du_event){.type=DU_EV_DIALOG,.id=DMV_CONFIRM,.index=0},a);assert(calls==before);
    du_release(u);free(pixels);free(u);free(a);
    puts("PASS diskmgmt UI: create primary/logical, size validation, format quick/full/label, destructive cancel/confirm, immediate letter/error, refresh, Standard/Guest refusal");return 0;
}
