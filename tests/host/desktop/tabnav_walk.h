/* Reusable acceptance walk over production application pages and dialogs.
 * Every independent control, one member of each radio group, both directions,
 * wrap and reverse order. No application actions or host I/O are invoked.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_HOST_TABNAV_WALK_H
#define CIUKI_HOST_TABNAV_WALK_H
#include "../../../apps/libdeskui/internal.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static inline int tn_control(const struct du_widget *w)
{
    if (w->hidden || w->disabled || w->no_tabstop) return 0;
    switch (w->kind) {
    case DU_EDIT: case DU_LISTVIEW: case DU_TREE: case DU_BUTTON: case DU_TOOLBUTTON:
    case DU_TABS: case DU_TEXTAREA: case DU_CHECKBOX: case DU_RADIO: case DU_CANVAS:
    case DU_COMBO: case DU_TRACKBAR: return 1;
    default: return 0;
    }
}
static inline void tn_edge(struct du_ui *u, unsigned code, int down)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=(int)code,.value=down};
    du_input(u,&e);
}
static inline void tn_tab(struct du_ui *u) { tn_edge(u,DU_KEY_TAB,1); tn_edge(u,DU_KEY_TAB,0); }
static inline void tabnav_walk(struct du_ui *u, const char *name)
{
    if (u->dialog.kind && u->dialog_shown && !u->dialog_view) {
        int entered=du_view_enter(u);
        if (entered) { tabnav_walk(u,name); du_view_leave(u,entered); }
        return;
    }
    if (u->menu >= 0 || u->popup || u->combo_open || u->key_wait || u->whats_this || u->capture >= 0) return;
    int modal=du_dialog_active(u);
    struct du_widget *items=modal ? u->dialog.items : u->widgets;
    unsigned count=modal ? u->dialog.count : u->count;
    int *focus=modal ? &u->dialog.focus : &u->focus;
    if (modal && u->dialog.capture >= 0) return;
    /* Editors explicitly own Tab; their text insertion is covered separately. */
    for (unsigned i=0;i<count;i++) if (tn_control(&items[i]) && items[i].accepts_tab &&
        (items[i].kind==DU_CANVAS || items[i].kind==DU_TEXTAREA)) return;
    int saved_focus=*focus, order[DU_WIDGETS], seen[DU_WIDGETS]={0}; unsigned n=0;
    size_t cursor[DU_WIDGETS], anchor[DU_WIDGETS], offset[DU_WIDGETS];
    for (unsigned i=0;i<count;i++) { cursor[i]=items[i].cursor; anchor[i]=items[i].anchor; offset[i]=items[i].offset; }
    unsigned modifiers=u->modifiers, dead=u->input_dead;
    uint8_t keys[sizeof(u->keys)]; memcpy(keys,u->keys,sizeof(keys));
    u->modifiers=0; memset(u->keys,0,sizeof(u->keys)); *focus=-1;
    tn_tab(u);
    if (*focus >= 0) {
        int first=*focus;
        do {
            if (*focus < 0 || (unsigned)*focus >= count || !tn_control(&items[*focus]) || seen[*focus] || n>=count) {
                fprintf(stderr,"fx-tabnav invalid focus/wrap: %s at=%d count=%u\n",name,*focus,count); assert(0);
            }
            seen[*focus]=1; order[n++]=*focus; tn_tab(u);
        } while (*focus != first);
        tn_edge(u,DU_KEY_LSHIFT,1);
        for (unsigned k=n;k>0;k--) { tn_tab(u); assert(*focus==order[k-1]); }
        tn_edge(u,DU_KEY_LSHIFT,0); assert(*focus==first);
    }
    for (unsigned i=0;i<count;i++) {
        if (!tn_control(&items[i])) continue;
        unsigned reached=0;
        if (items[i].kind==DU_RADIO) {
            for (unsigned j=0;j<count;j++) if (items[j].kind==DU_RADIO && items[j].total==items[i].total) reached+=(unsigned)seen[j];
        } else reached=(unsigned)seen[i];
        if (reached!=1) { fprintf(stderr,"fx-tabnav unreachable/duplicate group: %s id=%d reached=%u\n",name,items[i].id,reached); assert(0); }
    }
    *focus=saved_focus; u->modifiers=modifiers; u->input_dead=dead; memcpy(u->keys,keys,sizeof(keys));
    for (unsigned i=0;i<count;i++) { items[i].cursor=cursor[i]; items[i].anchor=anchor[i]; items[i].offset=offset[i]; }
    printf("PASS fx-tabnav walk %s stops=%u\n",name,n);
    fflush(stdout);
}
#endif
