/* SPDX-License-Identifier: MIT
 * Absolute layout audit shared by every instrumented host render. */
#include "../../../../apps/libdeskui/deskui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ciuki_text_audit(const char *, const char *, size_t, int, int, int, int, int, int, int, int);
void ciuki_layout_audit(const struct du_widget *, unsigned, struct du_rect);
/* The shim (fit/clang) links this file into every instrumented harness, also one without the toolkit:
 * l10n.test_apps' Files transfer report (fx-isofollow 418b7d720) links apps/files/model.c only. Only the
 * toolkit (widgets.c, dialog.c) and the cpui_review.h harnesses, which link it, call ciuki_layout_audit,
 * so its toolkit references are weak: unresolved only in a binary that never runs the audit. */
#pragma weak desk_theme
#pragma weak desk_font_line
#pragma weak du_label_width
#pragma weak du_list_body
#pragma weak du_list_cell
#pragma weak du_list_text_width
#pragma weak du_text_width
#pragma weak du_text_wrap

static int contains(struct du_rect a, struct du_rect b)
{ return b.x >= a.x && b.y >= a.y && b.x+b.w <= a.x+a.w && b.y+b.h <= a.y+a.h; }
static int overlaps(struct du_rect a, struct du_rect b)
{ return a.x < b.x+b.w && b.x < a.x+a.w && a.y < b.y+b.h && b.y < a.y+a.h; }
static int container(enum du_kind k)
{ return k == DU_GROUP || k == DU_TABS || k == DU_TOOLBAR; }
/* Empty statics paint no pixels and have no hit target. */
static int visible(const struct du_widget *w)
{ return !w->hidden && w->box.w>0 && w->box.h>0 && (w->kind!=DU_LABEL || w->text[0]); }
static void issue(const char *kind, const struct du_widget *w, int other, int need, int have)
{
    char text[384];
    snprintf(text,sizeof(text),"id=%d kind=%d other=%d box=%d,%d,%d,%d %s",w->id,w->kind,other,
             w->box.x,w->box.y,w->box.w,w->box.h,w->text);
    ciuki_text_audit(kind,text,(size_t)-1,w->box.x,w->box.y,need,w->box.h,0,0,have,w->box.h);
}
void ciuki_layout_audit(const struct du_widget *widgets, unsigned count, struct du_rect bounds)
{
    for (unsigned i=0;i<count;i++) {
        const struct du_widget *w=&widgets[i];
        if (!visible(w)) continue;
        if (!contains(bounds,w->box)) issue("layout:bounds",w,0,1,0);
        for (unsigned j=i+1;j<count;j++) {
            const struct du_widget *v=&widgets[j];
            if (!visible(v) || !overlaps(w->box,v->box)) continue;
            if ((container(w->kind) && contains(w->box,v->box)) || (container(v->kind) && contains(v->box,w->box))) continue;
            issue("layout:overlap",w,v->id,1,0);
        }
        if (w->kind==DU_LABEL && w->text[0]) {
            int line=desk_font_line(desk_theme->font_ui)+1;
            if (w->box.h>=2*line && !strchr(w->text,'&') && !strchr(w->text,'\n') && du_text_width(w->text)>w->box.w) {
                int lines=du_text_wrap(NULL,(struct du_rect){0,0,w->box.w,32767},w->text,0);
                if (lines*line>w->box.h) issue("layout:lines",w,0,lines*line,w->box.h);
            } else {
                char copy[DU_TEXT_MAX]; snprintf(copy,sizeof(copy),"%s",w->text);
                int lines=0, width=0; char *s=copy;
                do { char *end=strchr(s,'\n'); if (end) *end=0;
                    int tw=du_label_width(s); if(tw>width)width=tw; lines++;
                    s=end ? end+1 : NULL;
                } while(s);
                if(width>w->box.w) issue("layout:label",w,0,width,w->box.w);
                if(lines>1 && lines*line>w->box.h) issue("layout:lines",w,0,lines*line,w->box.h);
            }
        }
        if(w->kind==DU_LISTVIEW && w->view==DU_TILES && w->items) {
            for(unsigned row=0;row<w->count;row++) {
                int tile_width,tile_height;
                if(du_list_cell(w,&tile_width,&tile_height))abort();
                for(unsigned col=0;col<2;col++) {
                    int need=w->items[row].text[col] ? du_text_width(w->items[row].text[col]) : 0;
                    if(need>tile_width-44)issue("layout:tile-caption",w,(int)row,need,tile_width-44);
                }
            }
        }
        if(w->kind==DU_LISTVIEW && w->view==DU_DETAILS && w->items) {
            int x=w->box.x+2, edge=du_list_body(w).x+du_list_body(w).w;
            for(unsigned c=0;c<w->column_count;c++) {
                int have=w->columns[c].width-(c ? 12 : 26);
                /* filesperf3: a virtual Details list (du_widget.item_shown, Files) has fixed default column widths as
                 * Windows 98's Explorer: longer data is ellipsized and the user resizes or auto-fits the column;
                 * its headings must fit. Other lists keep fitting their data. */
                int need=w->item_shown ? (w->columns[c].title ? du_text_width(w->columns[c].title) : 0) : du_list_text_width(w,c);
                /* fx-u13integ2 / fx-u13uismall: scrollable Details columns
                 * fit their logical width; the viewport intentionally clips
                 * them until scrolled. Non-scrolling lists must still fit. */
                if (!(w->list_options&DU_LIST_SCROLL_COLUMNS)) {
                    int shown=edge-x-(c ? 10 : 26);
                    if (have>shown)have=shown;
                }
                if(need>have)issue("layout:column",w,(int)c,need,have);
                x+=w->columns[c].width;
            }
        }
    }
}
