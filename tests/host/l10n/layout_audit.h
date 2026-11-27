/* fx-l10n control lane: text-fit audit of a rendered libdeskui window.
 *
 * Prints one "ISSUE" line per visible text that does not fit: a button,
 * check box, radio button or group title wider than its box, a tab strip
 * whose labels exceed the strip, or a label whose text runs past its box
 * into another visible control or past the window edge. The Python side
 * runs English and Italian and requires that Italian adds no issue
 * (docs/validation/fx-l10n-cp.md). Host review harness, never guest code.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_L10N_LAYOUT_AUDIT_H
#define CIUKI_L10N_LAYOUT_AUDIT_H
#include "../../../apps/libdeskui/deskui.h"
#include <stdio.h>
#include <string.h>
#ifdef CIUKI_CPUI
#include "cpui_review.h"
#else
static inline void la_prepare(void) {}
#endif

static const char *la_kind(enum du_kind k)
{
    switch (k) {
    case DU_LABEL: return "label"; case DU_BUTTON: return "button"; case DU_CHECKBOX: return "check";
    case DU_RADIO: return "radio"; case DU_GROUP: return "group"; case DU_TABS: return "tabs";
    default: return "other";
    }
}
static int la_overlap(struct du_rect a, struct du_rect b)
{ return a.w > 0 && a.h > 0 && b.w > 0 && b.h > 0 && a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; }
static int la_container(enum du_kind k)
{ return k == DU_GROUP || k == DU_TABS || k == DU_TOOLBAR || k == DU_CANVAS || k == DU_SEPARATOR; }
static void la_issue(const char *frame, const struct du_widget *w, const char *why, int need, const char *text)
{
    char plain[128]; size_t n = 0;
    for (const char *s = text; *s && n + 1 < sizeof(plain); s++) plain[n++] = *s == ' ' ? '_' : *s == '\n' ? '/' : *s;
    plain[n] = 0;
    printf("ISSUE %s %d %s %s %d %d %s box=%d,%d,%d,%d\n", frame, w->id, la_kind(w->kind), why, need, w->box.w, plain,
           w->box.x,w->box.y,w->box.w,w->box.h);
}
/* width: canvas width (the window); widgets are in canvas coordinates. */
static unsigned la_audit(const struct du_ui *u, const char *frame, int width)
{
#ifdef CIUKI_CPUI
    cpui_audit(u, frame);
#endif
    unsigned issues = 0;
    for (unsigned i = 0; i < u->count; i++) {
        const struct du_widget *w = &u->widgets[i];
        if (w->hidden) continue;
        if (w->kind == DU_TABS && w->count > 1) {
            int labels = 0;
            for (unsigned k = 0; k < w->count; k++)
                labels += du_text_width_font(desk_theme->font_bold, w->items[k].text[0] ? w->items[k].text[0] : "") + 6;
            if (labels > w->box.w - 6) { la_issue(frame, w, "tabs", labels, w->items[0].text[0] ? w->items[0].text[0] : ""); issues++; }
            continue;
        }
        if ((w->kind == DU_LISTVIEW || w->kind == DU_HEADER) && w->column_count)   /* headers keep room for the 14 px sort arrow */
            for (unsigned c = 0; c < w->column_count && c < DU_COLUMNS; c++)
                if (w->columns[c].title && du_text_width(w->columns[c].title) + 14 > w->columns[c].width) {
                    la_issue(frame, w, "column", du_text_width(w->columns[c].title) + 14, w->columns[c].title); issues++;
                }
        if (w->kind == DU_STATUS && w->text[0]) {   /* tab-separated panels, text inset 5 px, width - 8 (draw_status) */
            const char *s = w->text; int x = w->box.x;
            for (int k = 0; k < 4 && s; k++) {
                int width = w->panels[k] > 0 ? w->panels[k] : w->box.x + w->box.w - x;
                if (width <= 0) break;
                const char *end = strchr(s, '\t'); char part[256]; size_t n = end ? (size_t)(end - s) : strlen(s);
                if (n >= sizeof(part)) n = sizeof(part) - 1;
                memcpy(part, s, n); part[n] = 0;
                if (du_text_width(part) > width - 10) { la_issue(frame, w, "panel", du_text_width(part) + 10, part); issues++; }
                x += width; s = end ? end + 1 : NULL;
            }
            continue;
        }
        if (!w->text[0]) continue;
        int tw = du_label_width(w->text), need = 0, x0 = w->box.x;
        switch (w->kind) {
        case DU_BUTTON: need = tw + 8; if (w->icon) need += w->icon_size + 4; break;
        case DU_CHECKBOX: case DU_RADIO: need = tw + 18; break;
        case DU_GROUP: need = tw + 18; break;
        case DU_LABEL: need = tw; break;
        default: continue;
        }
        if (w->kind != DU_LABEL) {
            if (need > w->box.w) { la_issue(frame, w, "box", need, w->text); issues++; }
            continue;
        }
        /* The renderer wraps paragraph labels inside their model bounds. */
        int line=desk_font_line(desk_theme->font_ui)+1;
        if (w->box.h>=2*line && !strchr(w->text,'&') && !strchr(w->text,'\n') && tw>w->box.w &&
            du_text_wrap(NULL,(struct du_rect){0,0,w->box.w,32767},w->text,0)*line<=w->box.h) continue;
        if (x0 + need > width - 10) { la_issue(frame, w, "edge", need, w->text); issues++; continue; }   /* window and tab frame */
        if (need <= w->box.w) continue;
        struct du_rect spill = {x0 + w->box.w, w->box.y, need - w->box.w, w->box.h};
        for (unsigned j = 0; j < u->count; j++) {
            const struct du_widget *v = &u->widgets[j];
            if (j == i || v->hidden || la_container(v->kind)) continue;
            if (la_overlap(spill, v->box)) { la_issue(frame, w, "overlap", need, w->text); issues++; break; }
        }
    }
    return issues;
}
static void la_save(const char *folder, const char *frame, const uint32_t *pixels, int width, int height)
{
    if (!folder) return;
#ifdef CIUKI_CPUI
    pixels = cpui_screen(pixels, &width, &height);
#endif
    char path[1024]; snprintf(path, sizeof(path), "%s/%s.xrgb", folder, frame);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite(pixels, 4, (size_t)width * (size_t)height, f); fclose(f);
    snprintf(path, sizeof(path), "%s/%s.size", folder, frame);
    f = fopen(path, "w");
    if (f) { fprintf(f, "%d %d\n", width, height); fclose(f); }
}
#ifdef CIUKI_CPUI
/* Capture every page of an opened property sheet through its real keyboard
 * route, then restore the selected page and focus for the calling fixture. */
static void cpui_dialog_pages(struct du_ui *u,const char *folder,const char *base,const uint32_t *pixels)
{
    if (!u->dialog.kind) return;
    for(unsigned i=0;i<u->dialog.count;i++) {
        struct du_widget *tabs=&u->dialog.items[i];
        if(tabs->hidden || tabs->kind!=DU_TABS || tabs->count<2)continue;
        unsigned initial=tabs->active,count=tabs->count;int focus=u->dialog.focus;
        for(unsigned k=1;k<count;k++) {
            u->dialog.focus=(int)i;du_dialog_key(u,DU_KEY_RIGHT);
            if(tabs->active==(initial+k-1)%count)break;
            char name[160];snprintf(name,sizeof(name),"%s-dialog-tab%u",base,tabs->active);
            la_prepare();u->dirty=1;du_render(u);
            la_save(folder,name,pixels,u->canvas.width,u->canvas.height);la_audit(u,name,u->canvas.width);
        }
        while(tabs->active!=initial){u->dialog.focus=(int)i;unsigned old=tabs->active;du_dialog_key(u,DU_KEY_RIGHT);if(tabs->active==old)break;}
        u->dialog.focus=focus;break;
    }
}
#endif
#endif
