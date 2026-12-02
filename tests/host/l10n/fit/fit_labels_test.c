/* fx-l10nfit: du_fit_labels() sizes push buttons, check boxes, radio buttons
 * and static labels from their measured text.
 *
 * Regression: before fx-l10nfit du_render clipped every control to a box
 * laid out for the English text, so a longer Italian label was cut ("Applica
 * modifiche" in an 80 px button, a 162 px label in a 160 px box).
 * SPDX-License-Identifier: MIT */
#include "../../desktop/present_stub.h"
#include "../../../../apps/libdeskui/deskui.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint32_t pixels[560 * 436];
static struct du_ui u;

static struct du_widget *add(enum du_kind kind, int id, int x, int y, int w, int h, const char *text)
{ return du_add(&u, kind, id, (struct du_rect){x, y, w, h}, text); }
static int right(const struct du_widget *w) { return w->box.x + w->box.w; }
static int fits(const struct du_widget *w)
{
    int tw = du_label_width(w->text);
    return w->kind == DU_BUTTON ? tw + 8 <= w->box.w : w->kind == DU_LABEL ? tw <= w->box.w : tw + 19 <= w->box.w;
}
static void start(void) { du_init(&u, pixels, 560, 436); }

void overlap_fixture(void);

int main(void)
{
    /* 1. English: every label fits, nothing moves, the pass reports no change. */
    start();
    struct du_widget *ok = add(DU_BUTTON, 1, 288, 402, 80, 24, "OK"), *cancel = add(DU_BUTTON, 2, 376, 402, 80, 24, "Cancel"),
                     *apply = add(DU_BUTTON, 3, 464, 402, 88, 24, "Apply");
    struct du_widget *label = add(DU_LABEL, 4, 24, 202, 160, 14, "Pointer trails:");
    assert(!du_fit_labels(&u));
    assert(ok->box.x == 288 && ok->box.w == 80 && cancel->box.x == 376 && apply->box.x == 464 && apply->box.w == 88 && label->box.w == 160);

    /* 2. A right-aligned row: the last button grows to the left and moves its neighbours along. */
    start();
    ok = add(DU_BUTTON, 1, 288, 402, 80, 24, "OK"); cancel = add(DU_BUTTON, 2, 376, 402, 80, 24, "Annulla");
    apply = add(DU_BUTTON, 3, 464, 402, 88, 24, "Applica le modifiche");
    int edge = right(apply);
    assert(!fits(apply));
    assert(du_fit_labels(&u));
    assert(fits(apply) && fits(cancel) && fits(ok));
    assert(right(apply) == edge);                                   /* the row keeps its right edge */
    assert(right(cancel) <= apply->box.x && right(ok) <= cancel->box.x);   /* no overlap */
    assert(ok->box.x >= 6 && ok->box.w == 80 && cancel->box.w == 80);
    assert(!du_fit_labels(&u));                                     /* stable */

    /* 3. A left-aligned button grows to the right, up to the control beside it. */
    start();
    struct du_widget *browse = add(DU_BUTTON, 1, 24, 100, 60, 24, "Sfoglia cartelle...");
    struct du_widget *edit = add(DU_EDIT, 2, 300, 100, 200, 24, "");
    assert(du_fit_labels(&u) && fits(browse) && browse->box.x == 24 && right(browse) <= edit->box.x && edit->box.x == 300);

    /* 4. A label cut by its box takes the free room, but never runs into the next control. */
    start();
    label = add(DU_LABEL, 1, 24, 202, 60, 14, "Scia del puntatore (0/1 = no):");
    struct du_widget *slider = add(DU_TRACKBAR, 2, 24 + du_label_width(label->text) + 20, 194, 200, 24, "");
    assert(du_fit_labels(&u) && fits(label) && right(label) <= slider->box.x);
    start();
    label = add(DU_LABEL, 1, 24, 202, 60, 14, "Scia del puntatore (0/1 = no):");
    slider = add(DU_TRACKBAR, 2, 100, 194, 200, 24, "");
    du_fit_labels(&u);      /* the slider is the caption's field: it gives up its left edge, not its right */
    assert(fits(label) && right(label) <= slider->box.x && right(slider) == 300 && slider->box.w >= 100);
    start();                /* a control that is not a field is never moved: the caption takes what is free */
    label = add(DU_LABEL, 1, 24, 202, 60, 14, "Scia del puntatore (0/1 = no):");
    struct du_widget *list = add(DU_LISTVIEW, 2, 100, 194, 200, 24, "");
    du_fit_labels(&u);
    assert(right(label) <= list->box.x && list->box.x == 100 && list->box.w == 200);

    /* 5. A check box inside a group box stays inside the group. */
    start();
    struct du_widget *group = add(DU_GROUP, 1, 20, 40, 200, 80, "Opzioni");
    struct du_widget *check = add(DU_CHECKBOX, 2, 30, 60, 100, 18, "Mostra l'orologio");
    struct du_widget *wide = add(DU_CHECKBOX, 3, 30, 84, 100, 18, "Nascondi automaticamente la barra delle applicazioni");
    assert(du_fit_labels(&u) && fits(check));
    assert(right(check) <= right(group) - 6 && right(wide) <= right(group) - 6 && check->box.x == 30);

    /* 6. Hidden controls (another tab page) neither grow nor block. */
    start();
    browse = add(DU_BUTTON, 1, 24, 100, 60, 24, "Sfoglia cartelle...");
    struct du_widget *other = add(DU_BUTTON, 2, 90, 100, 60, 24, "Altro"); other->hidden = 1;
    struct du_widget *unseen = add(DU_BUTTON, 3, 24, 140, 20, 24, "Pagina nascosta"); unseen->hidden = 1;
    assert(du_fit_labels(&u) && fits(browse) && other->box.x == 90 && unseen->box.w == 20);

    /* 8. A caption stopped by its field moves the column of fields, which stays aligned. */
    start();
    label = add(DU_LABEL, 1, 20, 60, 100, 22, "Etichetta del volume principale:");
    struct du_widget *other_label = add(DU_LABEL, 2, 20, 90, 100, 22, "Nome:");
    struct du_widget *f1 = add(DU_EDIT, 3, 124, 60, 300, 22, ""), *f2 = add(DU_COMBO, 4, 124, 90, 300, 22, "");
    assert(du_fit_labels(&u) && fits(label) && right(label) <= f1->box.x && f1->box.x == f2->box.x && f1->box.x > 124);
    assert(right(f1) == 424 && right(f2) == 424 && other_label->box.w == 100 && !du_fit_labels(&u));

    /* 9. The controls of an open dialog are fitted inside the dialog. */
    start();
    u.dialog.kind = DU_DLG_INPUT; u.dialog.box = (struct du_rect){100, 100, 300, 120}; u.dialog.count = 2;
    u.dialog.items[0] = (struct du_widget){.kind = DU_LABEL, .id = 1, .box = {114, 140, 60, 22}};
    du_set_text(&u.dialog.items[0], "Cartella di ripristino:");
    u.dialog.items[1] = (struct du_widget){.kind = DU_EDIT, .id = 2, .box = {178, 140, 200, 22}};
    assert(du_fit_labels(&u) && fits(&u.dialog.items[0]) && right(&u.dialog.items[0]) <= u.dialog.items[1].box.x);
    assert(right(&u.dialog.items[1]) == 378);
    u.dialog.kind = 0; u.dialog.count = 0;

    /* 7. du_render applies the pass: the drawn button is the grown one. */
    start();
    apply = add(DU_BUTTON, 3, 464, 402, 88, 24, "Applica le modifiche");
    u.dirty = 1; du_render(&u);
    assert(fits(apply) && right(apply) == 552);
    overlap_fixture();
    puts("PASS fit labels");
    return 0;
}
