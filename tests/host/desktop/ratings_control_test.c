/* Actual Control Panel import/edit/save/reload and browser policy round trip.
 * SPDX-License-Identifier: MIT */
#include "present_stub.h"
#include "control.h"
#include "rating_storage.h"
#include "internet_storage.h"
#include "acc_test.h"
#include <sys/stat.h>
static struct cp_app app;static struct du_ui ui;static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
static char cfg[512];static int admin=1;
static int administrator(void *ctx) { (void)ctx;return admin; }
static int load(void *ctx,struct cp_internet_options *o) { (void)ctx;return internet_load_file(cfg,o); }
static int save(void *ctx,const struct cp_internet_options *o) { (void)ctx;return internet_save_file(cfg,o); }
static void select_item(int id,int index)
{ struct du_event e={.type=DU_EV_SELECT,.id=id,.index=index};ui.event(&ui,&e,ui.user); }
static void frame(const char *folder,const char *name)
{ du_render(&ui);at_save(folder,name,&ui); }
int main(int argc,char **argv)
{
    assert(argc==2);snprintf(cfg,sizeof(cfg),"%s/internet.cfg",argv[1]);assert(!mkdir(CP_ROOT,0700));assert(!mkdir(PICS_SERVICE_DIRECTORY,0755));
    char input[512];snprintf(input,sizeof(input),"%s/source.rat",argv[1]);FILE *f=fopen(input,"wb");assert(f);
    fputs("((PICS-version 1.1)(rating-system \"https://school.example/system\")(rating-service \"https://school.example/ratings\")(name \"School vocabulary\")(default (min 0)(max 4)(integer true))(category (transmit-as \"risk\")(name \"Risk\")(description \"Choose the maximum permitted risk.\"))(category (transmit-as \"topic\")(name \"Topics\")(description \"Select each permitted subject.\")(multivalue true)(unordered true)(label-only true)(label (name \"Nature\")(description \"The natural world\")(value 0))(label (name \"History\")(description \"Historical events\")(value 1))(label (name \"Industry\")(description \"Industrial topics\")(value 2))))",f);assert(!fclose(f));
    app.host=(struct cp_host){.internet_load=load,.internet_save=save,.self_admin=administrator};
    du_init(&ui,pixels,CP_WIDTH,CP_HEIGHT);ui.focused_window=1;assert(!cp_attach(&app,&ui,CP_INTERNET));
    du_post(&ui,DU_EV_ACTIVATE,1725,0);assert(du_get(&ui,8840));at_click_widget(&ui,8840);assert(app.internet_tab==8);
    frame(argv[1],"cp-rating-services-empty");struct du_event imported={.type=DU_EV_DIALOG,.id=8851,.index=0,.text=input};
    /* CP_RATING_FILE is the last member of the private ID sequence. */
    imported.id=8851;ui.event(&ui,&imported,ui.user);assert(app.rating_service && app.rating_service->count==2);
    du_set_text(du_get(&ui,8845),"0");du_set_text(du_get(&ui,8846),"2");at_click_widget(&ui,8849);
    frame(argv[1],"cp-rating-service-ordered");select_item(8844,1);assert(du_get(&ui,8848));
    at_click_widget(&ui,8848);select_item(8847,1);at_click_widget(&ui,8848);at_click_widget(&ui,8849);
    frame(argv[1],"cp-rating-service-enumerated");assert(app.rating_policy.categories[1].allowed==3);
    at_click_widget(&ui,8852);assert(ui.dialog.kind && strstr(ui.dialog.text,"Historical events"));frame(argv[1],"cp-rating-service-details");du_dialog_close(&ui);
    at_click_widget(&ui,8850);assert(app.internet_tab==5);at_click_widget(&ui,1704);
    struct cp_internet_options *loaded=calloc(1,sizeof(*loaded));assert(loaded);assert(!internet_load_file(cfg,loaded));assert(loaded->rating_paths[0][0]);
    struct pics_custom custom;assert(!pics_custom_load(&custom,loaded->rating_paths[0],loaded->rating_settings[0]));
    const char *allowed="(PICS-1.1 \"https://school.example/ratings\" l r (risk 2 topic (0 1)))";
    const char *denied="(PICS-1.1 \"https://school.example/ratings\" l r (risk 2 topic 2))";
    assert(pics_rating_services(allowed,strlen(allowed),"https://school.example/page",loaded->ratings,1800000000,&custom,1)==1);
    assert(pics_rating_services(denied,strlen(denied),"https://school.example/page",loaded->ratings,1800000000,&custom,1)==0);free(custom.service);
    cp_open(&app,CP_INTERNET);du_post(&ui,DU_EV_ACTIVATE,1725,0);at_click_widget(&ui,8840);assert(app.rating_service);assert(app.rating_policy.categories[0].maximum==2 && app.rating_policy.categories[1].allowed==3);
    admin=0;cp_open(&app,CP_INTERNET);du_post(&ui,DU_EV_ACTIVATE,1725,0);at_click_widget(&ui,8840);assert(du_get(&ui,8842)->disabled && du_get(&ui,8843)->disabled && du_get(&ui,8849)->disabled);
    frame(argv[1],"cp-rating-service-limited");char admitted[256];strcpy(admitted,loaded->rating_paths[0]);
    du_post(&ui,DU_EV_ACTIVATE,8843,0);assert(!strcmp(admitted,app.internet.rating_paths[0]));
    admin=1;cp_open(&app,CP_INTERNET);du_post(&ui,DU_EV_ACTIVATE,1725,0);at_click_widget(&ui,8840);at_click_widget(&ui,8843);assert(!app.internet.rating_paths[0][0]);at_click_widget(&ui,8850);at_click_widget(&ui,1704);assert(!internet_load_file(cfg,loaded) && !loaded->rating_paths[0][0]);
    cp_detach(&app);free(loaded);unlink(input);unlink(admitted);unlink(cfg);assert(!rmdir(PICS_SERVICE_DIRECTORY));assert(!rmdir(CP_ROOT));
    puts("PASS real custom-rating toolkit: import snapshot, ordered bounds, named multivalue permissions, Apply/persist/reload, browser admission/denial, administrator checks and removal");fflush(stdout);return 0;
}
