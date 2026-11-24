/* Volume Control host tests: level mapping, fake mixer, window input.
 * SPDX-License-Identifier: MIT */
#include "mixer.h"
#include "acc_test.h"
#include <errno.h>
#include "l10n.h"
static struct ciuki_mixer_master device = { .version = 1, .size = 32, .left = 50, .right = 50, .save_state = CIUKI_MIXER_DEFAULTS };
static unsigned sets; static uint32_t last_l, last_r, last_mute; static int fail_get;
static int get(void *ctx, struct ciuki_mixer_master *m) { (void)ctx; if (fail_get) return -ENOENT; *m = device; return 0; }
static int set(void *ctx, uint32_t l, uint32_t r, uint32_t mute) { (void)ctx; sets++; last_l = l; last_r = r; last_mute = mute; return 0; }
static struct ciuki_mixer_line lines[2][9]; static unsigned line_sets;static int fail_line_set;
static int get_line(void *ctx,struct ciuki_mixer_line *l) {
    (void)ctx; *l=lines[l->recording][l->line]; return 0;
}
static int set_line(void *ctx,const struct ciuki_mixer_line *l) {
    (void)ctx;if(fail_line_set)return -EIO; line_sets++; lines[l->recording][l->line]=*l;
    lines[l->recording][l->line].available=1;
    if (l->recording && l->selected) lines[1][9-l->line].selected=0;
    return 0;
}
static void dialog_keys(struct du_ui *u)
{
    unsigned used[128]={0};
    for (unsigned i=0;i<u->dialog.count;i++) {
        const struct du_widget *w=&u->dialog.items[i];if (w->hidden || w->disabled) continue;
        char plain[DU_TEXT_MAX];unsigned mark=0;ciuki_intl_accel(w->text,plain,sizeof(plain),&mark);
        assert(w->box.x>=0 && w->box.y>=0 && w->box.x+w->box.w<=u->canvas.width && w->box.y+w->box.h<=u->canvas.height);
        if (w->kind==DU_BUTTON || w->kind==DU_CHECKBOX || w->kind==DU_RADIO)
            assert(du_label_width(w->text)+(w->kind==DU_BUTTON ? 8 : 19)<=w->box.w);
        if (!mark) continue;
        unsigned c=(unsigned char)plain[mark-1];if(c>='A' && c<='Z')c+='a'-'A';
        assert(c<128 && !used[c]);used[c]=1;
    }
}
static void desktop_applies(struct mixer_app *a)
{
    device.left = last_l; device.right = last_r; device.mute = last_mute; device.save_state = CIUKI_MIXER_SAVED;
    mixer_result(a, 0);
}
static void count_quit(void *host) { ++*(unsigned *)host; }
int main(int argc, char **argv)
{
    const char *folder = argc > 1 ? argv[1] : NULL;
    uint32_t l, r; int v, b;
    mixer_split(80, 0, &l, &r); assert(l == 80 && r == 80);
    mixer_split(80, 50, &l, &r); assert(l == 40 && r == 80);
    mixer_split(80, -100, &l, &r); assert(l == 80 && r == 0);
    mixer_split(150, 0, &l, &r); assert(l == 100);
    mixer_join(40, 80, &v, &b); assert(v == 80 && b == 50);
    mixer_join(80, 0, &v, &b); assert(v == 80 && b == -100);
    mixer_join(0, 0, &v, &b); assert(v == 0 && b == 0);
    for (int vol = 0; vol <= 100; vol += 5) for (int bal = -100; bal <= 100; bal += 25) {
        mixer_split(vol, bal, &l, &r); mixer_join(l, r, &v, &b);
        assert(v == vol && (vol < 50 || abs(b - bal) <= 2));   /* integer channel levels: coarse balance at low volume */
    }
    unsigned quits = 0;
    static const struct mixer_backend backend = { get, set, NULL, get_line, set_line };
    static uint32_t pixels[MIXER_W * MIXER_H];
    static struct du_ui ui; static struct mixer_app app;
    du_init(&ui, pixels, MIXER_W, MIXER_H);
    for (unsigned rec=0;rec<2;rec++) for (unsigned i=1;i<=5;i++)
        lines[rec][i]=(struct ciuki_mixer_line){.version=1,.size=sizeof(struct ciuki_mixer_line),.line=i,.recording=rec,
            .left=100,.right=100,.available=!rec || i>=4,.selected=rec && i==5};
    lines[0][CIUKI_MIXER_MIC_BOOST]=(struct ciuki_mixer_line){.version=1,.size=sizeof(struct ciuki_mixer_line),.line=CIUKI_MIXER_MIC_BOOST,.available=1};
    mixer_attach(&app, &ui, &backend);
    assert(app.boost_available && !app.boost);
    struct du_event boost_event={.type=DU_EV_ACTIVATE,.id=MX_BOOST};
    mixer_event(&ui,&boost_event,&app);assert(app.boost && lines[0][6].left==100);
    mixer_event(&ui,&boost_event,&app);assert(!app.boost && !lines[0][6].left);
    line_sets=0;
    assert(app.available && app.volume == 50 && app.balance == 0 && strstr(app.status, "Default"));
    du_render(&ui);
    at_save(folder, "mixer-default", &ui);
    /* Keyboard: PgUp twice (+20), Right twice (balance +10); applied once after the pause. */
    at_tap(&ui, DU_KEY_PGUP); at_tap(&ui, DU_KEY_PGUP); at_tap(&ui, DU_KEY_RIGHT); at_tap(&ui, DU_KEY_RIGHT);
    assert(app.volume == 70 && app.balance == 10 && app.pending && !sets);
    du_tick(&ui, ui.now + 200000000ull);
    assert(sets == 1 && last_l == 63 && last_r == 70 && !last_mute && app.waiting);
    desktop_applies(&app);
    assert(!app.waiting && strstr(app.status, "Saved") && app.volume == 70 && app.balance == 10);
    /* fx-areafix2 item 7 (upd12j acc.mixer): in a user session the kernel
     * applies the master for the session only (save_error -EOPNOTSUPP, sec-k04)
     * and the desktop saves it in the user's profile; that is not an error. */
    device.save_state = CIUKI_MIXER_UNSAVED; device.save_error = -EOPNOTSUPP;
    mixer_refresh(&app);
    assert(strstr(app.status, "Saved in your user profile") && !strstr(app.status, "error"));
    at_tap(&ui, DU_KEY_PGDN); du_tick(&ui, ui.now + 200000000ull);
    assert(app.waiting && last_l == 54 && last_r == 60);
    device.left = last_l; device.right = last_r;                 /* applied for the session */
    mixer_result(&app, -EROFS);                                  /* ... the profile save failed */
    assert(strstr(app.status, "error"));
    char unsaved[64]; snprintf(unsaved, sizeof(unsaved), "Applied, not saved (error %d)", -EROFS);
    mixer_refresh(&app);                                         /* the next poll keeps the truth */
    assert(strstr(app.status, unsaved));
    at_tap(&ui, DU_KEY_PGUP); du_tick(&ui, ui.now + 200000000ull);
    device.left = last_l; device.right = last_r; mixer_result(&app, 0);
    assert(strstr(app.status, "Saved in your user profile"));
    device.save_state = CIUKI_MIXER_UNSAVED; device.save_error = -EROFS;   /* a machine-default save failure */
    mixer_refresh(&app); assert(strstr(app.status, unsaved));
    device.save_error = 0; device.save_state = CIUKI_MIXER_SAVED;
    sets = 1;
    /* Mute applies at once. */
    at_click_widget(&ui, MX_MUTE);
    assert(sets == 2 && last_mute == 1);
    desktop_applies(&app);
    assert(app.mute && du_get(&ui, MX_MUTE)->value && !strcmp(du_get(&ui, MX_MUTE)->text, "&Mute"));
    /* Each real source has its own volume/balance/mute; recording uses an
     * exclusive Select control, with absent destinations disabled. */
    struct du_widget *wave=du_get(&ui,MX_LINE_BASE+10);
    wave->value=65;
    struct du_event change={.type=DU_EV_CHANGE,.id=wave->id}; mixer_event(&ui,&change,&app);
    du_tick(&ui,ui.now+200000000ull);
    assert(line_sets==1 && lines[0][1].left==35 && app.line_volume[1]==35);
    at_click_widget(&ui,MX_LINE_BASE+12); assert(line_sets==2 && lines[0][1].mute);
    at_click_widget(&ui,MX_MODE); assert(app.recording && du_get(&ui,MX_VOLUME)->disabled);
    assert(du_get(&ui,MX_LINE_BASE+10)->disabled && !du_get(&ui,MX_LINE_BASE+40)->disabled);
    at_click_widget(&ui,MX_LINE_BASE+42);
    assert(lines[1][4].selected && !lines[1][5].selected && app.lines[4].selected);
    at_click_widget(&ui,MX_MODE); assert(!app.recording && !du_get(&ui,MX_VOLUME)->disabled);
    /* Clicking the slider's track pages the volume down. */
    struct du_widget *s = du_get(&ui, MX_VOLUME);
    at_click(&ui, s->box.x + s->box.w / 2, s->box.y + s->box.h - 24);
    assert(app.volume < 70 && app.pending);
    du_tick(&ui, ui.now + 200000000ull);
    assert(sets == 3);
    mixer_result(&app, -EPERM);
    assert(strstr(app.status, "access denied"));
    du_render(&ui);
    at_save(folder, "mixer-muted", &ui);
    /* No device. */
    fail_get = 1; mixer_refresh(&app);
    assert(!app.available && du_get(&ui, MX_VOLUME)->disabled && strstr(app.status, "unavailable"));
    /* fx-area-accessories: Options > Exit asks the host to close the window (Windows 98 Volume Control). */
    assert(app.menus[0].count == 5 && app.options_items[4].id == MX_M_EXIT);
    mixer_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = MX_M_EXIT}, &app); assert(!quits);
    app.quit = count_quit; app.host = &quits;
    mixer_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = MX_M_EXIT}, &app); assert(quits == 1);
    fail_get=0;mixer_refresh(&app);
    for(unsigned i=7;i<=8;i++) lines[0][i]=(struct ciuki_mixer_line){.version=1,.size=sizeof(struct ciuki_mixer_line),.line=i,.left=50,.right=50,.available=1};
    /* Cancel is transactional. Visibility is independent for playback and
     * recording; switching the radio refreshes the actual driver lines. */
    mixer_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=MX_M_PROPERTIES},&app);
    assert(ui.dialog.id==MX_D_PROPERTIES && ui.dialog.items[5].disabled);
    struct du_widget *check=&ui.dialog.items[13];
    at_click(&ui,check->box.x+8,check->box.y+10);assert(!check->value);
    at_tap(&ui,DU_KEY_ESC);assert(app.visible[0]==63);
    mixer_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=MX_M_PROPERTIES},&app);
    check=&ui.dialog.items[13];at_click(&ui,check->box.x+8,check->box.y+10);
    struct du_rect ok=du_dialog_button(&ui,0);at_click(&ui,ok.x+ok.w/2,ok.y+ok.h/2);
    assert(!(app.visible[0]&2) && du_get(&ui,MX_LINE_BASE+10)->hidden && app.visible[1]==63);
    mixer_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=MX_M_PROPERTIES},&app);
    struct du_widget *radio=&ui.dialog.items[8];at_click(&ui,radio->box.x+8,radio->box.y+10);
    assert(app.properties_mode==1 && ui.dialog.items[12].disabled && ui.dialog.items[13].disabled);
    ok=du_dialog_button(&ui,0);at_click(&ui,ok.x+ok.w/2,ok.y+ok.h/2);
    assert(app.recording && !app.other && app.visible[1]==63);
    mixer_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=MX_MODE},&app);
    /* Real modal trackbar and checkbox changes use the line setter. */
    mixer_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=MX_M_ADVANCED},&app);
    assert(app.advanced_enabled && (app.options_items[2].flags&DU_ITEM_CHECKED));
    assert(!du_get(&ui,MX_MASTER_ADV)->hidden && !du_get(&ui,MX_LINE_BASE+55)->hidden);
    at_click_widget(&ui,MX_MASTER_ADV);
    assert(ui.dialog.id==MX_D_ADVANCED && ui.dialog.items[9].hidden);
    assert(ui.dialog.items[5].value==50 && !ui.dialog.items[5].disabled);
    unsigned before=line_sets;at_click(&ui,ui.dialog.items[5].box.x+220,ui.dialog.items[5].box.y+12);
    assert(line_sets>before && lines[0][7].left>50 && lines[0][7].left==lines[0][7].right);
    int held=ui.dialog.items[5].value;fail_line_set=1;
    at_click(&ui,ui.dialog.items[5].box.x+8,ui.dialog.items[5].box.y+12);
    assert(ui.dialog.items[5].value==held && strstr(ui.dialog.items[11].text,"could not"));fail_line_set=0;
    du_dialog_close(&ui);
    at_click_widget(&ui,MX_LINE_BASE+55);
    assert(ui.dialog.id==MX_D_ADVANCED && ui.dialog.items[5].hidden && ui.dialog.items[7].hidden && !ui.dialog.items[9].hidden);
    unsigned boost_before=lines[0][6].left;
    at_click(&ui,ui.dialog.items[9].box.x+8,ui.dialog.items[9].box.y+10);
    assert(lines[0][6].left!=boost_before);du_dialog_close(&ui);
    mixer_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=MX_M_ADVANCED},&app);
    assert(!app.advanced_enabled && du_get(&ui,MX_MASTER_ADV)->hidden && du_get(&ui,MX_LINE_BASE+55)->hidden);
    lines[0][7].available=lines[0][8].available=0;
    mixer_refresh(&app);mixer_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=MX_M_ADVANCED},&app);
    assert(du_get(&ui,MX_MASTER_ADV)->hidden && !du_get(&ui,MX_LINE_BASE+55)->hidden);
    lines[0][7].available=lines[0][8].available=1;mixer_refresh(&app);
    for(unsigned language=0;language<2;language++) {
        assert(!ciuki_intl_set_language(language ? "it" : "en"));
        static struct du_ui review;static struct mixer_app model;
        memset(&model,0,sizeof(model));du_init(&review,pixels,MIXER_W,MIXER_H);assert(!du_theme_use(&review,"Ciuki Blue"));mixer_attach(&model,&review,&backend);
        mixer_event(&review,&(struct du_event){.type=DU_EV_ACTIVATE,.id=MX_M_ADVANCED},&model);
        du_render(&review);at_save(folder,language ? "mixer-buttons-it" : "mixer-buttons-en",&review);
        at_click_widget(&review,MX_MASTER_ADV);dialog_keys(&review);
        du_render(&review);at_save(folder,language ? "mixer-master-advanced-it" : "mixer-master-advanced-en",&review);du_dialog_close(&review);
        at_click_widget(&review,MX_LINE_BASE+55);dialog_keys(&review);
        du_render(&review);at_save(folder,language ? "mixer-mic-advanced-it" : "mixer-mic-advanced-en",&review);du_dialog_close(&review);
        mixer_event(&review,&(struct du_event){.type=DU_EV_ACTIVATE,.id=MX_M_PROPERTIES},&model);
        dialog_keys(&review);du_render(&review);at_save(folder,language ? "mixer-properties-it" : "mixer-properties-en",&review);
        radio=&review.dialog.items[8];at_click(&review,radio->box.x+8,radio->box.y+10);
        dialog_keys(&review);du_render(&review);at_save(folder,language ? "mixer-recording-properties-it" : "mixer-recording-properties-en",&review);
        radio=&review.dialog.items[9];at_click(&review,radio->box.x+8,radio->box.y+10);
        assert(model.properties_mode==2 && review.dialog.items[15].hidden);
        dialog_keys(&review);du_render(&review);at_save(folder,language ? "mixer-other-properties-it" : "mixer-other-properties-en",&review);
        ok=du_dialog_button(&review,0);at_click(&review,ok.x+ok.w/2,ok.y+ok.h/2);
        assert(model.other && du_get(&review,MX_GROUP)->hidden && !du_get(&review,MX_OTHER_OPEN)->hidden);
        du_render(&review);at_save(folder,language ? "mixer-other-it" : "mixer-other-en",&review);
        at_click_widget(&review,MX_OTHER_OPEN);
        dialog_keys(&review);du_render(&review);at_save(folder,language ? "mixer-advanced-it" : "mixer-advanced-en",&review);du_dialog_close(&review);
    }
    assert(!ciuki_intl_set_language("en"));
    puts("mixer: PASS");fflush(stdout);
    return 0;
}
