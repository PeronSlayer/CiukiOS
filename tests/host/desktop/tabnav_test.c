/* Production keyboard-only navigation, including controls that request Tab.
 * SPDX-License-Identifier: MIT */
#include "deskui.h"
#include "textarea.h"
#include <assert.h>
#include <stdio.h>

static struct du_ui ui;
static uint32_t pixels[640 * 480];
static int activated, result, changed;
static void event(struct du_ui *u, const struct du_event *e, void *ctx)
{
    (void)u; (void)ctx;
    if (e->type == DU_EV_ACTIVATE) activated = e->id;
    if (e->type == DU_EV_DIALOG) result = e->index;
    if (e->type == DU_EV_CHANGE) changed = e->id;
}
static void edge(unsigned code, int value)
{
    struct ciuki_input_event e = {.type=CIUKI_INPUT_KEY,.code=(int)code,.value=value};
    du_input(&ui,&e);
}
static void key(unsigned code) { edge(code,1); edge(code,0); }
static void chord(unsigned mod, unsigned code) { edge(mod,1); key(code); edge(mod,0); }
static struct du_widget *add(enum du_kind kind, int id, int y, const char *text)
{ return du_add(&ui,kind,id,(struct du_rect){16,y,180,24},text); }
static void basic(void)
{
    du_init(&ui,pixels,640,480); ui.event=event;
    add(DU_BUTTON,9,400,"&OK")->def=1; /* footer registered before body */
    add(DU_BUTTON,10,400,"&Cancel")->box.x=210;
    add(DU_LABEL,11,8,"&Name:"); add(DU_EDIT,1,32,"");
    add(DU_BUTTON,12,40,"Disabled")->disabled=1;
    add(DU_BUTTON,13,44,"Hidden")->hidden=1;
    add(DU_CANVAS,14,48,"Description")->no_tabstop=1;
    add(DU_RADIO,2,72,"&One")->total=7;
    add(DU_RADIO,3,100,"&Two")->total=7; du_get(&ui,3)->value=1;
    add(DU_RADIO,4,124,"Three")->total=7; du_get(&ui,4)->disabled=1;
    add(DU_CHECKBOX,5,160,"&Enable");
    struct du_item rows[2]={ {.text={"First"}}, {.text={"Second"}} };
    struct du_widget *list=add(DU_LISTVIEW,6,200,""); list->items=rows; list->count=2;
    const int order[]={1,3,5,6,9,10};
    for (unsigned pass=0;pass<2;pass++) for (unsigned i=0;i<6;i++) { key(DU_KEY_TAB); assert(du_focused(&ui)==order[i]); }
    for (int i=4;i>=0;i--) { chord(DU_KEY_LSHIFT,DU_KEY_TAB); assert(du_focused(&ui)==order[i]); }
    chord(DU_KEY_LSHIFT,DU_KEY_TAB); assert(du_focused(&ui)==10);
    key(DU_KEY_TAB); key(DU_KEY_TAB); assert(du_focused(&ui)==3);
    key(DU_KEY_DOWN); assert(du_focused(&ui)==2 && changed==2 && du_get(&ui,2)->value && !du_get(&ui,3)->value);
    key(DU_KEY_UP); assert(du_focused(&ui)==3);
    key(DU_KEY_TAB); assert(du_focused(&ui)==5); key(DU_KEY_SPACE); assert(du_get(&ui,5)->value);
    key(DU_KEY_ENTER); assert(activated==9);
    du_set_text(du_get(&ui,1),"before");
    chord(DU_KEY_LALT,0x31); assert(du_focused(&ui)==1); /* N */
    assert(du_get(&ui,1)->anchor==0 && du_get(&ui,1)->cursor==6);
    chord(DU_KEY_LALT,0x12); assert(du_focused(&ui)==5 && !du_get(&ui,5)->value);
    key(DU_KEY_TAB); assert(du_focused(&ui)==6); key(DU_KEY_DOWN); assert(list->active==1 && du_focused(&ui)==6);
    key(DU_KEY_TAB); key(DU_KEY_TAB); activated=0; key(DU_KEY_ENTER); assert(activated==10);
    du_get(&ui,3)->hidden=1; du_focus(&ui,1); key(DU_KEY_TAB); assert(du_focused(&ui)==2);
    du_get(&ui,2)->hidden=1; key(DU_KEY_TAB); assert(du_focused(&ui)==5);
    /* Escaped ampersands do not create a false access key. */
    du_set_text(du_get(&ui,5),"Save && &Enable");
    chord(DU_KEY_LALT,0x12); assert(du_focused(&ui)==5 && du_get(&ui,5)->value);
}
static void text_and_pages(void)
{
    du_init(&ui,pixels,640,480); ui.event=event;
    struct du_textarea text; assert(!du_ta_init(&text,1024));
    struct du_widget *area=add(DU_TEXTAREA,1,20,""); area->data=&text;
    add(DU_BUTTON,2,320,"&OK");
    key(DU_KEY_TAB); assert(du_focused(&ui)==1); key(DU_KEY_TAB); assert(du_focused(&ui)==2 && !text.len);
    chord(DU_KEY_LSHIFT,DU_KEY_TAB); area->accepts_tab=1;
    key(DU_KEY_TAB); assert(du_focused(&ui)==1 && text.len==1 && text.text[0]=='\t');
    struct du_item pages[2]={ {.text={"First"}}, {.text={"Second"}} };
    struct du_widget *tabs=add(DU_TABS,3,0,""); tabs->items=pages; tabs->count=2;
    chord(DU_KEY_LCTRL,DU_KEY_TAB); assert(tabs->active==1);
    edge(DU_KEY_LCTRL,1); chord(DU_KEY_LSHIFT,DU_KEY_TAB); edge(DU_KEY_LCTRL,0); assert(!tabs->active);
    struct du_widget *tool=add(DU_TOOLBUTTON,4,40,"&Action");
    du_focus(&ui,tool->id); activated=0; key(DU_KEY_SPACE); assert(activated==4);
    activated=0; key(DU_KEY_ENTER); assert(activated==4);
    du_ta_free(&text);
}
static void dialogs(void)
{
    du_init(&ui,pixels,640,480); ui.event=event;
    const char *buttons[]={"&Yes","&No","&Cancel"};
    du_message(&ui,50,"Question","Proceed?",DU_DLG_ICON_QUESTION,buttons,3,1,2);
    /* Focus moves off the declared default, and rendering must not rewrite it. */
    key(DU_KEY_TAB); assert(ui.dialog.focus==2); key(DU_KEY_TAB); assert(ui.dialog.focus==0);
    chord(DU_KEY_LSHIFT,DU_KEY_TAB); assert(ui.dialog.focus==2);
    key(DU_KEY_ENTER); assert(result==2 && !ui.dialog.kind);
    du_message(&ui,57,"Question","Proceed?",DU_DLG_ICON_QUESTION,buttons,3,0,2);
    ui.dialog.items[0].disabled=1; result=-1; key(DU_KEY_ENTER);
    assert(ui.dialog.kind && result==-1); key(DU_KEY_ESC); assert(result==2);
    du_input_box(&ui,51,"Input","&Name:","");
    key(DU_KEY_ENTER); assert(result==0 && !ui.dialog.kind);
    du_input_box(&ui,52,"Input","Name:",""); key(DU_KEY_ESC); assert(result==1 && !ui.dialog.kind);
    du_message(&ui,53,"Question","Proceed?",DU_DLG_ICON_QUESTION,buttons,3,1,2);
    key(0x15); assert(result==0 && !ui.dialog.kind); /* Y mnemonic */
    du_form_dialog(&ui,55,"Default","",340,220,buttons,3,2);
    du_property_control(&ui,4,DU_EDIT,100,(struct du_rect){16,30,140,22},"text");
    ui.dialog.items[0].def=0; ui.dialog.items[1].def=1; ui.dialog.focus=4;
    du_render(&ui); key(DU_KEY_ENTER); assert(result==1 && !ui.dialog.kind);
    struct du_item pages[2]={ {.text={"First"}}, {.text={"Second"}} };
    du_property_sheet(&ui,56,"Pages",400,300,pages,2);
    struct du_widget *r=du_property_control(&ui,4,DU_RADIO,200,(struct du_rect){16,30,140,22},"&One"); r->total=8; r->value=1;
    r=du_property_control(&ui,5,DU_RADIO,201,(struct du_rect){16,60,140,22},"&Two"); r->total=8;
    ui.dialog.focus=4; key(DU_KEY_DOWN); assert(ui.dialog.focus==5 && ui.dialog.items[5].value && !ui.dialog.items[4].value);
    key(DU_KEY_TAB); assert(ui.dialog.items[ui.dialog.focus].kind!=DU_RADIO);
    chord(DU_KEY_LCTRL,DU_KEY_TAB); assert(ui.dialog.items[3].active==1);
    edge(DU_KEY_LCTRL,1); chord(DU_KEY_LSHIFT,DU_KEY_TAB); edge(DU_KEY_LCTRL,0); assert(!ui.dialog.items[3].active);
    key(DU_KEY_ESC); assert(result==1 && !ui.dialog.kind);
    du_message(&ui,54,"Question","Proceed?",DU_DLG_ICON_QUESTION,buttons,3,1,2);
    ui.dialog.items[1].disabled=1; key(DU_KEY_TAB); assert(ui.dialog.focus==2);
    chord(DU_KEY_LSHIFT,DU_KEY_TAB); assert(ui.dialog.focus==0); du_dialog_close(&ui);
}
/* fx-w98audit: Win32 dialog keyboard interface ("Dialog Box Programming
 * Considerations", Mnemonics): a button whose mnemonic is shared only gets
 * the focus; a unique one is pressed. Menus: a shared access key highlights
 * the next item, a unique one runs it. */
static void shared_mnemonics(void)
{
    du_init(&ui,pixels,640,480); ui.event=event;
    const char *buttons[]={"OK","Cancel","&Help"};
    du_form_dialog(&ui,60,"Find","",400,240,buttons,3,1);
    struct du_widget *c=du_property_control(&ui,4,DU_CHECKBOX,300,(struct du_rect){16,30,160,22},"&Match case");
    struct du_widget *m=du_property_control(&ui,5,DU_BUTTON,301,(struct du_rect){200,30,90,22},"&More");
    struct du_widget *w=du_property_control(&ui,6,DU_CHECKBOX,302,(struct du_rect){16,60,160,22},"&Wrap around");
    ui.dialog.focus=0; activated=0; result=-1;
    chord(DU_KEY_LALT,0x32); assert(ui.dialog.focus==4 && !c->value && !activated);   /* M: focus only */
    chord(DU_KEY_LALT,0x32); assert(ui.dialog.focus==5 && !activated && ui.dialog.kind); /* M again: the button, not pressed */
    chord(DU_KEY_LALT,0x32); assert(ui.dialog.focus==4 && !c->value);
    chord(DU_KEY_LALT,0x11); assert(ui.dialog.focus==6 && w->value);                    /* W is unique: toggled */
    m->disabled=1;
    chord(DU_KEY_LALT,0x32); assert(ui.dialog.focus==4 && c->value);                    /* M unique again: toggled */
    du_dialog_close(&ui);
    static const struct du_menu_item items[]={{"&Undo",401,0,0,0},{"&Update Link",402,0,0,0},{"&Redo",403,0,0,0}};
    du_popup(&ui,items,3,40,40,0); activated=0;
    key(0x16); assert(!activated && ui.popup);   /* U shared: highlight Undo */
    key(0x16); assert(!activated && ui.popup);   /* U again: Update Link */
    key(DU_KEY_ENTER); assert(activated==402);
    du_popup(&ui,items,3,40,40,0); activated=0;
    key(0x13); assert(activated==403);           /* R unique: runs */
    puts("PASS fx-w98audit mnemonics: shared dialog mnemonic moves focus without pressing, unique presses; shared menu key cycles, unique runs");
}
/* fx-w98audit: Enter in a list inside a dialog presses the default button
 * (the dialog manager gives Enter to the default push button); outside a
 * dialog the list still opens its item. */
static int opened;
static void open_event(struct du_ui *u, const struct du_event *e, void *ctx)
{ event(u,e,ctx); if (e->type == DU_EV_OPEN) opened = 1; }
static void dialog_list_enter(void)
{
    du_init(&ui,pixels,640,480); ui.event=open_event;
    const char *buttons[]={"OK","Cancel"};
    static struct du_item rows[2]={{.text={"First"}},{.text={"Second"}}};
    du_form_dialog(&ui,61,"Choose","",360,240,buttons,2,1);
    ui.dialog.items[0].def=1;
    struct du_widget *l=du_property_control(&ui,4,DU_LISTVIEW,310,(struct du_rect){16,30,200,120},"");
    l->items=rows; l->count=2; l->view=DU_DETAILS;
    ui.dialog.focus=4; ui.dialog.changed=open_event; opened=0; result=-1;
    key(DU_KEY_DOWN); assert(ui.dialog.kind && l->active==1);   /* arrows still move in the list */
    key(DU_KEY_ENTER); assert(result==0 && !opened && !ui.dialog.kind);
    du_form_dialog(&ui,62,"Choose","",360,240,buttons,2,1);
    for (unsigned i=0;i<2;i++) ui.dialog.items[i].def=0;     /* no default button: the list keeps Enter */
    l=du_property_control(&ui,4,DU_LISTVIEW,311,(struct du_rect){16,30,200,120},"");
    l->items=rows; l->count=2; l->view=DU_DETAILS;
    ui.dialog.focus=4; ui.dialog.changed=open_event; opened=0; result=-1;
    key(DU_KEY_ENTER); assert(opened && ui.dialog.kind); du_dialog_close(&ui);
    du_init(&ui,pixels,640,480); ui.event=open_event;
    l=add(DU_LISTVIEW,20,30,""); l->items=rows; l->count=2; l->view=DU_DETAILS;
    du_focus(&ui,20); opened=0; key(DU_KEY_ENTER); assert(opened);
    puts("PASS fx-w98audit dialog list: Enter presses the default button; a window list or a dialog without a default keeps Enter");
}
int main(void)
{
    basic(); text_and_pages(); dialogs(); shared_mnemonics(); dialog_list_enter();
    puts("PASS fx-tabnav: native order/wrap/skip, radio arrows/group exit, lists, defaults/cancel, mnemonics, explicit Tab and property pages");
    return 0;
}
