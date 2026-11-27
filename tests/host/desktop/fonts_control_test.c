/* SPDX-License-Identifier: MIT */
#include "control.h"
#include <assert.h>
#include <time.h>
#include <stdio.h>
#include <string.h>
static void send(struct cp_app *a, int type, int id, int index)
{
    struct du_event e = {.type = type, .id = id, .index = index};
    a->ui->event(a->ui, &e, a->ui->user);
}
static void press(struct du_ui *ui, unsigned code)
{
    struct ciuki_input_event key = {.type = CIUKI_INPUT_KEY, .code = code, .value = 1};
    du_input(ui, &key); key.value = 0; du_input(ui, &key);
}
static void view_command(struct cp_app *a, unsigned item)
{
    send(a, DU_EV_ACTIVATE, CP_FONT_VIEW, 0);
    assert(a->ui->popup && a->ui->popup_count == 2);
    assert(!strcmp(a->ui->popup[0].label, "Hide Variations (Bold, Italic, etc.)"));
    assert(!strcmp(a->ui->popup[1].label, "List Fonts By Similarity"));
    for (unsigned i = 0; i <= item; i++) press(a->ui, DU_KEY_DOWN);
    press(a->ui, DU_KEY_ENTER); assert(!a->ui->popup);
}
static unsigned find_font(struct cp_app *a, const char *file)
{
    for (unsigned i = 0; i < a->font_count; i++) if (!strcmp(a->fonts[i].file, file)) return i;
    assert(0); return 0;
}
static void views(struct cp_app *a)
{
    struct du_widget *list = du_get(a->ui, CP_FONT_LIST), *chooser = du_get(a->ui, CP_FONT_REFERENCE);
    assert(chooser && chooser->disabled && chooser->count == 12);
    unsigned bold = find_font(a, "LiberationSans-Bold.ttf"), regular = find_font(a, "LiberationSans-Regular.ttf");
    send(a, DU_EV_SELECT, CP_FONT_LIST, (int)bold);
    view_command(a, 0);
    assert(a->font_hide_variations && a->font_visible == 3 && list->count == 3);
    assert(a->font_selected == regular && a->font_face);
    assert(a->font_view_items[0].flags & DU_ITEM_CHECKED);
    for (unsigned i = 0; i < 3; i++) assert(!strcmp(list->items[i].text[1], "Regular"));
    send(a, DU_EV_SELECT, CP_FONT_LIST, 2);
    assert(!strcmp(a->fonts[a->font_selected].file, "LiberationSerif-Regular.ttf"));
    /* Reference chooser keeps all faces, including hidden Bold and Italic. */
    view_command(a, 1); assert(a->font_similarity && !chooser->disabled && chooser->count == 12);
    for (unsigned i = 0; i < a->font_count; i++) {
        send(a, DU_EV_SELECT, CP_FONT_REFERENCE, (int)i);
        assert(a->font_reference == i && a->font_visible == 3);
        assert(!strcmp(list->items[0].text[0], a->fonts[i].family));
        assert(a->font_selected == find_font(a, "LiberationSerif-Regular.ttf"));
    }
    view_command(a, 0); assert(list->count == 12);
    for (unsigned i = 0; i < a->font_count; i++) {
        send(a, DU_EV_SELECT, CP_FONT_REFERENCE, (int)i);
        assert(a->font_order[0] == i);
        for (unsigned j = 0; j < 4; j++) assert(!strcmp(list->items[j].text[0], a->fonts[i].family));
        for (unsigned j = 0; j < 12; j++) {
            send(a, DU_EV_SELECT, CP_FONT_LIST, (int)j);
            struct ciuki_font_metrics m;
            assert(a->font_face && !ciuki_font_get_metrics(a->font_face, &m));
            assert(!strcmp(m.family, list->items[j].text[0]) && !strcmp(m.style, list->items[j].text[1]));
        }
    }
    /* Real keyboard selection in the combo changes the reference and ordering. */
    du_focus(a->ui, CP_FONT_REFERENCE); press(a->ui, DU_KEY_HOME);
    assert(a->font_reference == 0 && a->font_order[0] == 0);
    press(a->ui, DU_KEY_DOWN); assert(a->font_reference == 1 && a->font_order[0] == 1);
    unsigned selected = a->font_selected;
    view_command(a, 1); assert(!a->font_similarity && chooser->disabled && a->font_selected == selected);
    for (unsigned i = 0; i < 12; i++) assert(a->font_order[i] == i);
    /* Without PANOSE, same class/slant/weight precede other weights/classes. */
    struct cp_font_entry saved[CP_FONTS_MAX]; memcpy(saved, a->fonts, sizeof(saved));
    for (unsigned i = 0; i < 12; i++) memset(a->fonts[i].classification.panose, 0, 10);
    view_command(a, 1); send(a, DU_EV_SELECT, CP_FONT_REFERENCE, (int)regular);
    assert(a->font_order[0] == regular);
    assert(!strcmp(list->items[1].text[0], "Liberation Mono") && !strcmp(list->items[1].text[1], "Regular"));
    for (unsigned i = 0; i < 8; i++) assert(strcmp(list->items[i].text[0], "Liberation Serif"));
    /* Mixed metadata and Any/No Fit remain deterministic and selectable. */
    memcpy(a->fonts, saved, sizeof(saved)); memset(a->fonts[regular].classification.panose, 1, 10);
    send(a, DU_EV_SELECT, CP_FONT_REFERENCE, (int)regular);
    assert(a->font_order[0] == regular && list->count == 12);
    memcpy(a->fonts, saved, sizeof(saved)); view_command(a, 1);
    send(a, DU_EV_SELECT, CP_FONT_LIST, 0);
}
int main(int argc, char **argv)
{
    assert(argc == 3); static struct cp_app a; static struct du_ui ui; static uint32_t pixels[CP_WIDTH * CP_HEIGHT];
    a.host.fonts_path = argv[1];
    du_init(&ui, pixels, CP_WIDTH, CP_HEIGHT); ui.focused_window = 1;
    assert(cp_page_index("fonts") == CP_FONTS); assert(!cp_attach(&a, &ui, CP_FONTS));
    struct du_widget *list = du_get(&ui, CP_FONT_LIST);
    assert(list && list->count == 12 && list->column_count == 3 && list->items == a.font_items && a.font_face);
    assert(!strcmp(list->columns[0].title, "Family") && !strcmp(list->columns[1].title, "Style") && !strcmp(list->columns[2].title, "File"));
    for (unsigned i = 0; i < a.font_count; i++) {
        assert(strstr(a.fonts[i].family, "Liberation ") == a.fonts[i].family && a.fonts[i].style[0] && strstr(a.fonts[i].file, ".ttf"));
        struct du_event ev = {.type = DU_EV_SELECT, .id = CP_FONT_LIST, .index = (int)i}; ui.event(&ui, &ev, ui.user);
        du_render(&ui); assert(a.font_selected == i && a.font_face);
        unsigned aa = 0;
        for (int y = 272; y < 289; y++) for (int x = 32; x < CP_WIDTH - 32; x++) {
            uint32_t p = pixels[y * CP_WIDTH + x] & 0xffffff;
            if (p != DU_WINDOW && p != DU_INK) aa++;
        }
        assert(aa > 30);  /* Both styles and all families draw grey coverage. */
    }
    /* The real list keyboard path changes the selected face and invalidates its preview. */
    du_focus(&ui, CP_FONT_LIST);
    struct ciuki_input_event key = {.type = CIUKI_INPUT_KEY, .code = DU_KEY_HOME, .value = 1};
    du_input(&ui, &key); du_render(&ui); assert(a.font_selected == 0);
    views(&a); du_render(&ui);
    struct ciuki_font_cache_stats stats;
    assert(!ciuki_font_cache_info(a.font_face, &stats) && stats.glyphs > 20);
    uint64_t misses = stats.misses;
    ui.dirty = 1; du_render(&ui);
    assert(!ciuki_font_cache_info(a.font_face, &stats) && stats.misses == misses && stats.hits > 0);
    struct ciuki_font_face *face=a.font_face;
    const char *theme=du_theme_name();
    for (int i=0;i<desk_theme_count();i++) {
        assert(!du_theme_use(&ui,desk_theme_at(i)->name)); du_render(&ui);
        assert(a.font_face==face && !ciuki_font_cache_info(face,&stats) && stats.misses==misses);
    }
    assert(!du_theme_use(&ui,theme)); du_render(&ui);
    FILE *f = fopen(argv[2], "wb"); assert(f && fwrite(pixels, sizeof(*pixels), CP_WIDTH * CP_HEIGHT, f) == CP_WIDTH * CP_HEIGHT); fclose(f);
    cp_open(&a,CP_HOME); assert(a.font_face==face && a.font_count==12);
    cp_open(&a, CP_FONTS); assert(a.font_face && a.font_count == 12);
    cp_detach(&a); assert(!a.font_face);
    /* A missing store is a visible empty list, with safe page exit. */
    a.host.fonts_path = "/ciuki-missing-font-store"; cp_open(&a, CP_FONTS); du_render(&ui);
    assert(!a.font_count && !a.font_face && strstr(a.font_status, "unavailable")); cp_detach(&a);
    a.host.fonts_path=argv[1]; a.host.fonts_async=1; cp_open(&a,CP_FONTS);
    assert(a.fonts_loaded==-1 && !a.font_face); du_render(&ui); /* first frame precedes enumeration */
    view_command(&a, 0); view_command(&a, 1); /* toggles survive the worker result */
    for(unsigned i=0;i<2000 && a.fonts_loaded!=1;i++) { cp_fonts_poll(&a); if(a.fonts_loaded!=1)nanosleep(&(struct timespec){.tv_nsec=1000000},NULL); }
    assert(a.fonts_loaded==1 && a.font_count==12 && a.font_visible==3 && a.font_face);
    assert(du_get(&ui, CP_FONT_REFERENCE)->count==12 && !du_get(&ui, CP_FONT_REFERENCE)->disabled);
    du_render(&ui);
    cp_open(&a, CP_HOME); cp_open(&a, CP_FONTS);
    assert(a.font_hide_variations && a.font_similarity && du_get(&ui, CP_FONT_LIST)->count==3);
    cp_detach(&a);
    puts("PASS control fonts: twelve faces, real preview, keyboard selection, cache, lifetime, family/similarity views, fallback and async views");
    return 0;
}
