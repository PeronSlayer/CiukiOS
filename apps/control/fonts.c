/* SPDX-License-Identifier: MIT
 * Installed font enumeration, family/similarity views and preview. */
#include "control.h"
#include "job.h"
#include <stdlib.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

struct cp_font_job { struct cp_job job; struct cp_app *result; };
static const char *directory(struct cp_app *a) { return a->host.fonts_path ? a->host.fonts_path : "/System/fonts"; }
void cp_fonts_close(struct cp_app *a)
{
    if (a->font_job) {
        cp_job_finish(&a->font_job->job);
        ciuki_font_close(a->font_job->result->font_face); free(a->font_job->result); free(a->font_job); a->font_job=NULL;
    }
    ciuki_font_close(a->font_face); a->font_face = NULL;
    a->font_count = a->font_visible = a->font_reference = a->font_skipped = 0; a->fonts_loaded = 0;
}
static int path(struct cp_app *a, const char *name, char *out, size_t cap)
{
    int n = snprintf(out, cap, "%s/%s", directory(a), name);
    return n < 0 || (size_t)n >= cap ? -1 : 0;
}
static void preview_status(struct cp_app *a)
{
    if (a->font_skipped)
        snprintf(a->font_status, sizeof(a->font_status), "%u of %u fonts; %u unavailable or beyond the list limit.",
                 a->font_visible, a->font_count, a->font_skipped);
    else snprintf(a->font_status, sizeof(a->font_status), "%u of %u fonts. Preview at 96 dpi.", a->font_visible, a->font_count);
}
static void select_face(struct cp_app *a, unsigned selected)
{
    ciuki_font_close(a->font_face); a->font_face = NULL;
    a->font_selected = selected;
    for (unsigned i = 0; i < a->font_visible; i++) a->font_items[i].selected = a->font_order[i] == selected;
    char filename[512];
    if (selected < a->font_count && !path(a, a->fonts[selected].file, filename, sizeof(filename)) &&
        !ciuki_font_open(filename, &a->font_face))
        preview_status(a);
    else snprintf(a->font_status, sizeof(a->font_status), "Font preview unavailable: %s", strerror(errno));
}
static int before(const struct cp_font_entry *a, const struct cp_font_entry *b)
{
    int n = strcmp(a->family, b->family);
    if (!n) n = strcmp(a->style, b->style);
    if (!n) n = strcmp(a->file, b->file);
    return n < 0;
}
static int same_family(const struct cp_font_entry *a, const struct cp_font_entry *b)
{
    return a->family[0] && !strcasecmp(a->family, b->family);
}
static unsigned normal_distance(const struct cp_font_entry *font)
{
    /* Prefer an upright face, then the weight closest to Regular. */
    const struct ciuki_font_classification *c = &font->classification;
    return (c->selection & 1 ? 2000u : 0u) + (unsigned)abs((int)c->weight - 400);
}
static unsigned representative(struct cp_app *a, unsigned index)
{
    unsigned best = index;
    for (unsigned i = 0; i < a->font_count; i++) {
        if (!same_family(&a->fonts[index], &a->fonts[i])) continue;
        unsigned x = normal_distance(&a->fonts[i]), y = normal_distance(&a->fonts[best]);
        if (x < y || (x == y && before(&a->fonts[i], &a->fonts[best]))) best = i;
    }
    return best;
}
static int has_panose(const struct ciuki_font_classification *c)
{
    return c->panose[0] >= 2 && c->panose[0] <= 5;
}
static unsigned similarity_distance(const struct cp_font_entry *font, const struct cp_font_entry *reference)
{
    const struct ciuki_font_classification *x = &font->classification, *y = &reference->classification;
    if (has_panose(x) && has_panose(y)) {
        if (x->panose[0] != y->panose[0]) return 4096;
        static const unsigned mismatch[9] = {512, 64, 256, 32, 32, 32, 32, 32, 32};
        unsigned distance = 0;
        for (unsigned i = 1; i < 10; i++)
            if (x->panose[i] > 1 && y->panose[i] > 1 && x->panose[i] != y->panose[i]) distance += mismatch[i - 1];
        return distance;
    }
    unsigned distance = (unsigned)abs((int)x->weight - (int)y->weight);
    if (x->family_class >> 8 && y->family_class >> 8) {
        if ((x->family_class >> 8) != (y->family_class >> 8)) distance += 2048;
        else if (x->family_class != y->family_class) distance += 256;
    }
    if ((x->selection ^ y->selection) & 1) distance += 128;
    return distance;
}
static int view_before(struct cp_app *a, unsigned x, unsigned y)
{
    if (a->font_similarity) {
        if (x == a->font_reference || y == a->font_reference) return x == a->font_reference;
        unsigned dx = similarity_distance(&a->fonts[x], &a->fonts[a->font_reference]);
        unsigned dy = similarity_distance(&a->fonts[y], &a->fonts[a->font_reference]);
        if (dx != dy) return dx < dy;
    }
    return before(&a->fonts[x], &a->fonts[y]);
}
static void rebuild_view(struct cp_app *a)
{
    if (a->font_reference >= a->font_count) a->font_reference = 0;
    unsigned selected = a->font_selected;
    if (selected >= a->font_count) selected = 0;
    if (a->font_hide_variations && a->font_count) selected = representative(a, selected);
    a->font_visible = 0;
    for (unsigned i = 0; i < a->font_count; i++) {
        snprintf(a->font_reference_labels[i], sizeof(a->font_reference_labels[i]), "%s %s (%s)",
                 a->fonts[i].family, a->fonts[i].style, a->fonts[i].file);
        a->font_reference_items[i] = (struct du_item){.text = {a->font_reference_labels[i]}};
        if (a->font_hide_variations && representative(a, i) != i) continue;
        unsigned at = a->font_visible++;
        while (at && view_before(a, i, a->font_order[at - 1])) { a->font_order[at] = a->font_order[at - 1]; at--; }
        a->font_order[at] = i;
    }
    unsigned active = 0;
    for (unsigned i = 0; i < a->font_visible; i++) {
        struct cp_font_entry *font = &a->fonts[a->font_order[i]];
        a->font_items[i] = (struct du_item){.text = {font->family, font->style, font->file}, .selected = a->font_order[i] == selected};
        if (a->font_order[i] == selected) active = i;
    }
    if (a->font_count && (selected != a->font_selected || !a->font_face)) select_face(a, selected);
    else if (a->font_face) preview_status(a);
    a->font_view_items[0] = (struct du_menu_item){"Hide Variations (Bold, Italic, etc.)", CP_FONT_HIDE_VARIATIONS, 0, 0,
                                               a->font_hide_variations ? DU_ITEM_CHECKED : 0};
    a->font_view_items[1] = (struct du_menu_item){"List Fonts By Similarity", CP_FONT_SIMILARITY, 0, 0,
                                               a->font_similarity ? DU_ITEM_CHECKED : 0};
    /* The worker owns only its result. A completed job on another page must
     * not dirty that page; its widgets are populated on the next build. */
    if (!a->ui || a->page != CP_FONTS) return;
    struct du_widget *w = du_get(a->ui, CP_FONT_LIST);
    if (w) {
        w->items = a->font_items; w->count = a->font_visible; w->active = active; w->scroll = 0;
        du_invalidate_widget(a->ui, CP_FONT_LIST);
    }
    w = du_get(a->ui, CP_FONT_REFERENCE);
    if (w) {
        w->items = a->font_reference_items; w->count = a->font_count; w->value = (int)a->font_reference;
        w->disabled = !a->font_similarity || !a->font_count;
        du_invalidate_widget(a->ui, CP_FONT_REFERENCE);
    }
    du_invalidate(a->ui, (struct du_rect){24, 236, a->ui->canvas.width - 48, 114});
}
static void enumerate(struct cp_app *a)
{
    a->fonts_loaded = 1; a->font_count = a->font_selected = a->font_skipped = 0;
    DIR *d = opendir(directory(a));
    if (!d) { snprintf(a->font_status, sizeof(a->font_status), "Font store unavailable: %s", strerror(errno)); return; }
    struct dirent *entry; unsigned skipped = 0;
    while ((entry = readdir(d))) {
        size_t n = strlen(entry->d_name);
        if (n < 5 || strcasecmp(entry->d_name + n - 4, ".ttf")) continue;
        char filename[512]; struct ciuki_font_face *face;
        if (n >= sizeof(a->fonts[0].file) || a->font_count == CP_FONTS_MAX ||
            path(a, entry->d_name, filename, sizeof(filename)) || ciuki_font_open(filename, &face)) { skipped++; continue; }
        struct ciuki_font_metrics metrics;
        ciuki_font_get_metrics(face, &metrics);
        struct cp_font_entry value = {0};
        ciuki_font_get_classification(face, &value.classification); ciuki_font_close(face);
        memcpy(value.family, metrics.family, sizeof(value.family)); memcpy(value.style, metrics.style, sizeof(value.style));
        memcpy(value.file, entry->d_name, n + 1);
        unsigned at = a->font_count++;
        while (at && before(&value, &a->fonts[at - 1])) { a->fonts[at] = a->fonts[at - 1]; at--; }
        a->fonts[at] = value;
    }
    closedir(d);
    a->font_skipped = skipped;
    rebuild_view(a);
    if (!a->font_count) snprintf(a->font_status, sizeof(a->font_status), "No readable TrueType fonts installed.");
    if (skipped) snprintf(a->font_status, sizeof(a->font_status), "%u installed fonts; %u unavailable or beyond the list limit.", a->font_count, skipped);
}
void cp_fonts_build(struct cp_app *a)
{
    if (!a->fonts_loaded) {
        if (a->host.fonts_async) { a->fonts_loaded=-1; strcpy(a->font_status,"Loading installed fonts..."); }
        else enumerate(a);
    }
    du_add(a->ui, DU_BUTTON, CP_FONT_VIEW, (struct du_rect){24, 86, 80, 24}, "&View");
    du_add(a->ui, DU_LABEL, CP_FONT_REFERENCE_LABEL, (struct du_rect){24, 120, 212, 18}, "List fonts by similarity to:");
    struct du_widget *w = du_add(a->ui, DU_COMBO, CP_FONT_REFERENCE, (struct du_rect){236, 116, CP_WIDTH - 260, 24}, "");
    w->anchors = DU_ANCHOR_GROW_X;
    w = du_add(a->ui, DU_LISTVIEW, CP_FONT_LIST, (struct du_rect){24, 164, CP_WIDTH - 48, 66}, "");
    w->view = DU_DETAILS;
    w->inactive_selection = 1; w->column_count = 3; w->anchors = DU_ANCHOR_GROW_X;
    w->columns[0] = (struct du_column){"Family", 132, 0}; w->columns[1] = (struct du_column){"Style", 90, 0};
    w->columns[2] = (struct du_column){"File", 268, 0};
    rebuild_view(a);
}
static void read_fonts(void *arg) { enumerate(((struct cp_font_job *)arg)->result); }
void cp_fonts_poll(struct cp_app *a)
{
    if (a->fonts_loaded!=-1) return;
    if (!a->font_job) {
        struct cp_font_job *j=calloc(1,sizeof(*j));
        if (j) j->result=calloc(1,sizeof(*j->result));
        if (!j || !j->result) { free(j); a->fonts_loaded=1; strcpy(a->font_status,"Font list unavailable: not enough memory."); return; }
        j->result->host.fonts_path=a->host.fonts_path;
        if (cp_job_start(&j->job,read_fonts,j,a->host.job_notify,a->host.ctx)) { free(j->result); free(j); a->fonts_loaded=1; strcpy(a->font_status,"Font worker unavailable."); return; }
        a->font_job=j; return;
    }
    struct cp_font_job *j=a->font_job;
    if (!cp_job_ready(&j->job)) return;
    cp_job_finish(&j->job);
    memcpy(a->fonts,j->result->fonts,sizeof(a->fonts)); a->font_count=j->result->font_count;
    a->font_skipped=j->result->font_skipped;
    a->font_face=j->result->font_face; a->font_selected=0; a->fonts_loaded=1;
    strcpy(a->font_status,j->result->font_status);
    rebuild_view(a);
    free(j->result); free(j); a->font_job=NULL;
}
int cp_fonts_event(struct cp_app *a, const struct du_event *e)
{
    if (a->page != CP_FONTS) return 0;
    if (e->type == DU_EV_ACTIVATE && e->id == CP_FONT_VIEW) {
        struct du_widget *w = du_get(a->ui, CP_FONT_VIEW);
        du_popup(a->ui, a->font_view_items, 2, w->box.x, w->box.y + w->box.h, CP_FONT_VIEW);
        return 1;
    }
    if (e->type == DU_EV_ACTIVATE && (e->id == CP_FONT_HIDE_VARIATIONS || e->id == CP_FONT_SIMILARITY)) {
        if (e->id == CP_FONT_HIDE_VARIATIONS) a->font_hide_variations = !a->font_hide_variations;
        else a->font_similarity = !a->font_similarity;
        rebuild_view(a); return 1;
    }
    if (e->type == DU_EV_SELECT && e->id == CP_FONT_REFERENCE) {
        if (a->font_similarity && e->index >= 0 && (unsigned)e->index < a->font_count) {
            a->font_reference = (unsigned)e->index; rebuild_view(a);
        }
        return 1;
    }
    if (e->id != CP_FONT_LIST) return 0;
    if ((e->type == DU_EV_SELECT || e->type == DU_EV_OPEN) && e->index >= 0 && (unsigned)e->index < a->font_visible) {
        select_face(a,a->font_order[e->index]); du_invalidate_widget(a->ui,CP_FONT_LIST); du_invalidate(a->ui,(struct du_rect){24,236,a->ui->canvas.width-48,114});
    }
    return 1;
}
void cp_fonts_paint(struct cp_app *a, struct du_canvas *c)
{
    struct du_rect visible=du_intersection(c->clip,(struct du_rect){24,236,c->width-48,114});
    if (visible.w<=0 || visible.h<=0) return;
    static const char sample[] = "Classic computing, one woof at a time.";
    du_text_fit(c, 24, 236, c->width - 48, a->font_status, DU_INK);
    struct du_rect box = {24, 258, c->width - 48, 92};
    du_well(c, box, DU_WINDOW);
    struct du_canvas preview = *c;
    preview.clip = du_intersection(c->clip, (struct du_rect){box.x + 4, box.y + 4, box.w - 8, box.h - 8});
    du_text(&preview, 32, 262, "10 pt", DU_INK); du_text(&preview, 32, 305, "14 pt", DU_INK);
    if (a->font_face && (du_text_face(&preview, a->font_face, 853, 32, 286, sample, DU_INK) ||
                         du_text_face(&preview, a->font_face, 1195, 32, 335, sample, DU_INK))) {
        du_text_fit(&preview, 32, 270, box.w - 16, "Font rendering failed.", DU_INK);
    }
}
