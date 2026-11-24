/* SPDX-License-Identifier: MIT */
#define main preferences_main
#include "control_preferences_test.c"
#undef main
static void frame(const char *folder,const char *name)
{
    char label[128]; const char *language=getenv("CXDESKICONS_LANGUAGE");
    snprintf(label,sizeof(label),"cxdeskicons-%s-%s",language ? language : "en",name);
    at_save(folder,label,&ui);
}
int main(int argc,char **argv)
{
    (void)preferences_main;
    defaults(); open_page(CP_VISUAL_EFFECTS);
    for(unsigned k=0;k<CFG_SYSTEM_ICONS;k++) {
        struct du_widget *w=du_get(&ui,4390+(int)k);
        assert(w && w->kind==DU_CHECKBOX && w->value);
        at_click_widget(&ui,w->id); assert(app.cfg.system_icon_hidden[k]);
    }
    assert(!writes && app.display_dirty);
    du_render(&ui); frame(argc>1 ? argv[1] : NULL,"desktop-icons-unchecked");
    emit(DU_EV_ACTIVATE,CP_APPLY,0); assert(writes==1 && reloads==1);
    for(unsigned k=0;k<CFG_SYSTEM_ICONS;k++) assert(app.cfg.system_icon_hidden[k]);
    /* Cancel after Apply keeps that boundary, including icon pictures. */
    at_click_widget(&ui,4390); assert(!app.cfg.system_icon_hidden[0]);
    assert(cp_close(&app)); cp_detach(&app);
    open_page(CP_VISUAL_EFFECTS); assert(app.cfg.system_icon_hidden[0]);
    for(unsigned k=0;k<CFG_SYSTEM_ICONS;k++) {
        emit(DU_EV_SELECT,4395,(int)k); at_click_widget(&ui,4396);
        assert(ui.dialog.kind && ui.dialog.items[4].count==(k ? 2u : 1u));
        assert(ui.dialog.items[4].items[0].icon32);
        du_render(&ui); if(k==CFG_ICON_DOCUMENTS) frame(argc>1 ? argv[1] : NULL,"desktop-change-icon");
        at_tap(&ui,DU_KEY_ESC); assert(!ui.dialog.kind);
    }
    emit(DU_EV_SELECT,4395,CFG_ICON_DOCUMENTS); at_click_widget(&ui,4396);
    struct du_widget *list=&ui.dialog.items[4];
    at_click(&ui,list->box.x+40,list->box.y+12); at_tap(&ui,DU_KEY_RIGHT);
    assert(app.desktop_picture_choice==1);
    at_tap(&ui,DU_KEY_ENTER); assert(!ui.dialog.kind && app.cfg.document_icon==1);
    emit(DU_EV_ACTIVATE,CP_APPLY,0); assert(!app.display_dirty);
    at_click_widget(&ui,4397); assert(!app.cfg.document_icon);
    assert(cp_close(&app)); cp_detach(&app);
    open_page(CP_VISUAL_EFFECTS); assert(app.cfg.document_icon==1);
    /* Another applet's edit of another checkbox survives Apply. */
    static struct ciuki_settings other; cfg_defaults(&other); cfg_parse(&other,saved,saved_n);
    other.system_icon_hidden[CFG_ICON_NETWORK]=0; saved_n=cfg_format(&other,saved,sizeof(saved)); assert(saved_n);
    at_click_widget(&ui,4390); emit(DU_EV_ACTIVATE,CP_APPLY,0);
    cfg_defaults(&other); cfg_parse(&other,saved,saved_n);
    assert(!other.system_icon_hidden[CFG_ICON_COMPUTER] && !other.system_icon_hidden[CFG_ICON_NETWORK]);
    /* A failed Apply leaves the draft pending and retryable. */
    at_click_widget(&ui,4391); fail_save=1; emit(DU_EV_ACTIVATE,CP_APPLY,0);
    assert(app.display_dirty); fail_save=0;
    if(ui.dialog.kind) at_tap(&ui,DU_KEY_ENTER);
    emit(DU_EV_ACTIVATE,CP_APPLY,0); assert(!app.display_dirty);
    du_render(&ui); frame(argc>1 ? argv[1] : NULL,"desktop-icons-applied");
    cp_detach(&app);
    puts("PASS desktop icon checkboxes, Apply/Cancel, Change Icon, Restore Default, independent merge and failed save retry");
    return 0;
}
