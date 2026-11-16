/* fx-cpui: model audit and production frame review on a 1024x768 screen.
 * Host-only; no pixel oracle is used for clipping or sibling intersections.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_CPUI_REVIEW_H
#define CIUKI_CPUI_REVIEW_H
#include <stdlib.h>
#include "../../../sdk/sysroot-overlay/include/ciuki/intl.h"
#include "../../../apps/libdeskui/internal.h"
#include "../../../apps/desktop/settings.h"
static const char *cpui_frame;
static const char *cpui_title;
void ciuki_layout_audit(const struct du_widget *, unsigned, struct du_rect);
void ciuki_text_audit(const char *kind, const char *text, size_t chars,
    int x, int y, int need, int h, int cx, int cy, int have, int ch)
{
    (void)chars; (void)h; (void)cx; (void)cy; (void)ch;
    printf("MODEL %s %s %d %d %d %d %s\n", cpui_frame, kind, x, y, need, have, text);
}
static void la_prepare(void)
{
    const char *scheme=getenv("CIUKI_CPUI_SCHEME");
    if (!scheme) return;
    struct ciuki_settings cfg; cfg_defaults(&cfg);
    if (cfg_scheme_use(&cfg,scheme)) abort();
    if (desk_theme_use("Ciuki Blue")) abort();
    if (cfg.appearance_set) desk_appearance_apply(&cfg.appearance);
}
/* fx-w98ui (design language, "Settings controls"): an on/off setting is a check box. A push button
 * whose caption carries the state ("[X] Animate menus", "Mute: Off", "Grassetto: si") breaks that rule.
 * The Control Panel wording and controls belong to lane fx-cpfunc; it converted those pages, so the
 * finding is a MODEL failure (it was a STATE review line before the conversion). */
static int cpui_state_caption(const char *t)
{
    if (!t || !t[0]) return 0;
    if (t[0]=='[' && (t[1]==' ' || t[1]=='X' || t[1]=='x') && t[2]==']') return 1;
    static const char *const states[]={": On",": Off",": Yes",": No",": S\xc3\xac",": s\xc3\xac",": no",": Attivato",": Disattivato"};
    size_t n=strlen(t);
    for (unsigned k=0;k<sizeof(states)/sizeof(*states);k++) {
        size_t m=strlen(states[k]);
        if (n>m && !strcmp(t+n-m,states[k])) return 1;
    }
    return 0;
}
static void cpui_state_buttons(const struct du_widget *items, unsigned count, const char *frame)
{
    for (unsigned i=0;i<count;i++) {
        const struct du_widget *w=&items[i];
        if (!w->hidden && w->kind==DU_BUTTON && cpui_state_caption(w->text))
            printf("MODEL %s control:state-button %d %d 0 0 id=%d box=%d,%d,%d,%d %s\n",
                frame,w->box.x,w->box.y,w->id,w->box.x,w->box.y,w->box.w,w->box.h,w->text);
    }
}
static void cpui_audit(const struct du_ui *u, const char *frame)
{
    cpui_frame=frame;
    cpui_state_buttons(u->widgets,u->count,frame);
    if (u->dialog.kind) cpui_state_buttons(u->dialog.items,u->dialog.count,frame);
    ciuki_layout_audit(u->widgets,u->count,(struct du_rect){0,0,u->canvas.width,u->canvas.height});
    for (unsigned i=0;i<u->count;i++) {
        const struct du_widget *w=&u->widgets[i];
        if(w->hidden || w->kind!=DU_LISTVIEW || w->view!=DU_ICONS)continue;
        for(unsigned j=0;j<w->count;j++) {
            struct du_rect cell=du_list_row(w,j);
            if(cell.w<=2 || cell.h<=0 || !w->items[j].text[0])continue;
            int lines=du_text_wrap(NULL,(struct du_rect){0,0,cell.w-2,32767},w->items[j].text[0],0);
            if(lines>2)printf("MODEL %s layout:icon-caption %d %d %d 2 id=%d item=%u box=%d,%d,%d,%d %s\n",
                frame,cell.x,cell.y,lines,w->id,j,cell.x,cell.y,cell.w,cell.h,w->items[j].text[0]);
        }
    }
    if (u->dialog.kind) {
        ciuki_layout_audit(u->dialog.items,u->dialog.count,u->dialog.box);
        for (unsigned i=0;i<u->dialog.count;i++) {
            const struct du_widget *w=&u->dialog.items[i];if(w->hidden)continue;
            int need=du_label_width(w->text);
            if(w->kind==DU_BUTTON)need+=8;
            else if(w->kind==DU_CHECKBOX || w->kind==DU_RADIO || w->kind==DU_GROUP)need+=18;
            else continue;
            if(need>w->box.w)printf("MODEL %s layout:caption %d %d %d %d id=%d box=%d,%d,%d,%d %s\n",
                frame,w->box.x,w->box.y,need,w->box.w,w->id,w->box.x,w->box.y,w->box.w,w->box.h,w->text);
        }
    }
}
static const uint32_t *cpui_screen(const uint32_t *client, int *width, int *height)
{
    static uint32_t screen[1024*768];
    struct desk_paint paint={screen,1024,768,0,0,1024,768};
    desk_paint_fill(&paint,0,0,1024,768,desk_theme->desktop);
    int w=*width,h=*height,b=DESK_FRAME_BORDER,t=DESK_FRAME_TITLE;
    int x=(1024-w-2*b)/2,y=(768-h-t-b)/2;
    /* Match the owner's browser position for its real client geometry. */
    if (w==738 && h==540) { x=216; y=72; }
    struct desk_frame_style style={.title=cpui_title ? cpui_title : ciuki_dgettext(w==660 ? "printers" : "control",w==660 ? "Printers" : "Control Panel"),.active=1,
        .buttons=DESK_TB_CLOSE|DESK_TB_MINIMIZE|DESK_TB_COLLAPSE};
    desk_paint_frame(&paint,x,y,w+2*b,h+t+b,&style);
    for (int row=0;row<h;row++)
        memcpy(screen+(y+t+row)*1024+x+b,client+row*w,(size_t)w*4);
    *width=1024; *height=768; return screen;
}
#endif
