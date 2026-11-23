/* fx-nestdlg: nested modal dialogs of libdeskui drawn inside the window (no
 * window glue: host renders, the in-window fallback when the desktop refuses
 * an owned window). The owned-window path is covered by owned_dialogs_test.c.
 * Windows 98 model (docs/validation/fx-nestdlg.md): a dialog opened from a
 * dialog is owned by it; the owner stays, disabled, with its controls, state
 * and focus, and comes back when the child ends; keys go to the innermost
 * dialog; a press on a disabled owner beeps and flashes the active modal.
 * usage: nested_dialogs_test frames-dir
 * Built with -Wl,--wrap=malloc,--wrap=free to measure the stack's memory.
 * SPDX-License-Identifier: MIT */
#include "deskui.h"
#include "../../../apps/desktop/sounds.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- live allocations of one dialog level (struct du_dialog_level) ---- */
void *__real_malloc(size_t);
void __real_free(void *);
static void *levels_live[16]; static unsigned levels_count, levels_peak;
void *__wrap_malloc(size_t n)
{
    void *p = __real_malloc(n);
    if (p && n == sizeof(struct du_dialog_level)) {
        for (unsigned k = 0; k < 16; k++) if (!levels_live[k]) { levels_live[k] = p; break; }
        if (++levels_count > levels_peak) levels_peak = levels_count;
    }
    return p;
}
void __wrap_free(void *p)
{
    if (p) for (unsigned k = 0; k < 16; k++) if (levels_live[k] == p) { levels_live[k] = NULL; levels_count--; break; }
    __real_free(p);
}

#define W 800
#define H 600
static struct du_ui ui;
static uint32_t pixels[W * H];
static const char *out;
static uint64_t now = 1000000000ull;
static unsigned beeps, beep_last;
static void sound(void *ctx, unsigned id) { (void)ctx; beeps++; beep_last = id; }
static struct du_event events[64]; static char event_text[64][DU_TEXT_MAX]; static unsigned event_count;
static void event(struct du_ui *u, const struct du_event *e, void *ctx)
{ (void)u; (void)ctx; if (event_count < 64) {
    events[event_count]=*e;
    if (e->text) { snprintf(event_text[event_count],DU_TEXT_MAX,"%s",e->text); events[event_count].text=event_text[event_count]; }
    event_count++;
} }
static const struct du_event *last_dialog(void)
{
    for (unsigned k = event_count; k > 0; k--) if (events[k - 1].type == DU_EV_DIALOG) return &events[k - 1];
    return NULL;
}
static void input(int type, int code, int value, int value2)
{
    struct ciuki_input_event e = {.type = type, .code = code, .value = value, .value2 = value2, .monotonic_ns = now};
    du_input(&ui, &e);
}
static void key(unsigned code) { input(CIUKI_INPUT_KEY, (int)code, 1, 0); input(CIUKI_INPUT_KEY, (int)code, 0, 0); }
static void click(int x, int y) { input(CIUKI_INPUT_MOTION, 0, x, y); input(CIUKI_INPUT_BUTTON, 1, 1, 0); input(CIUKI_INPUT_BUTTON, 1, 0, 0); now += 700000000ull; }
static void click_item(unsigned i) { struct du_rect b = ui.dialog.items[i].box; click(b.x + b.w / 2, b.y + b.h / 2); }
static void frame(const char *name)
{
    ui.dirty = 1; du_render(&ui);
    if (!out) return;
    char path[1024]; snprintf(path, sizeof(path), "%s/nestdlg-%s.xrgb", out, name);
    FILE *f = fopen(path, "wb"); assert(f); assert(fwrite(pixels, 4, W * H, f) == W * H); fclose(f);
    /* The harness's review copies (frame_review.py) take the size from here. */
    snprintf(path, sizeof(path), "%s/nestdlg-%s.size", out, name);
    f = fopen(path, "w"); assert(f); fprintf(f, "%d %d\n", W, H); fclose(f);
}
static uint32_t at(int x, int y) { return pixels[(size_t)y * W + (size_t)x]; }

/* Each level has Next... (slot 4) and an edit (slot 5); Next... opens the
 * next level from the level's own callback, so it stacks on it. */
enum { NEXT = 9450, FIELD = 9451, BASE = 9400 };
static void level_changed(struct du_ui *u, const struct du_event *e, void *ctx);
static void open_level(unsigned n)
{
    static const char *const buttons[2] = {"OK", "Cancel"};
    char title[32]; snprintf(title, sizeof(title), "Level %u", n + 1);
    du_form_dialog(&ui, BASE + (int)n, title, "A dialog owned by the one below it.", 420 - (int)n * 30, 230 - (int)n * 20, buttons, 2, 1);
    ui.dialog.changed = level_changed;
    du_property_control(&ui, 4, DU_BUTTON, NEXT, (struct du_rect){14, 40, 110, 24}, "&Next...");
    char text[16]; snprintf(text, sizeof(text), "level %u", n + 1);
    du_property_control(&ui, 5, DU_EDIT, FIELD, (struct du_rect){14, 74, 160, 22}, text);
}
static void level_changed(struct du_ui *u, const struct du_event *e, void *ctx)
{
    (void)ctx;
    if (e->type != DU_EV_ACTIVATE || e->id != NEXT) return;
    unsigned n = (unsigned)(u->dialog.id - BASE);
    if (n + 1 < DU_DIALOG_DEPTH) open_level(n + 1);
    else du_message(u, BASE + 9, "Level 5", "The fifth dialog: four owners below it.", DU_DLG_ICON_INFO, NULL, 0, 0, 0);
}

static void five_levels(void)
{
    du_init(&ui, pixels, W, H); ui.event = event; ui.sound = sound; ui.focused_window = 1;
    du_add(&ui, DU_BUTTON, 1, (struct du_rect){10, 10, 120, 24}, "Main &button");
    open_level(0);
    unsigned serial[5]; struct du_rect box[5];
    serial[0] = ui.dialog.serial; box[0] = ui.dialog.box;
    for (unsigned n = 1; n < 5; n++) {
        if (n == 2) { ui.dialog.focus = 4; key(DU_KEY_SPACE); }   /* the keyboard opens level 3 */
        else click_item(4);                                       /* the mouse opens the others */
        assert(du_dialog_depth(&ui) == n && du_dialog_level(&ui, n - 1)->serial == serial[n - 1]);
        serial[n] = ui.dialog.serial; box[n] = ui.dialog.box;
        assert(serial[n] != serial[n - 1]);
    }
    assert(ui.dialog.kind == DU_DLG_MESSAGE && du_dialog_depth(&ui) == DU_DIALOG_DEPTH && !last_dialog());
    /* Memory: one heap level per owner, nothing on the stack; the current
     * dialog lives in du_ui. */
    assert(levels_count == DU_DIALOG_DEPTH && levels_peak == DU_DIALOG_DEPTH);
    printf("NESTDLG memory: %u levels below the current dialog, %zu bytes each, %zu bytes in all (du_ui %zu bytes)\n",
           levels_count, sizeof(struct du_dialog_level), (size_t)levels_count * sizeof(struct du_dialog_level), sizeof(struct du_ui));
    for (unsigned k = 0; k < DU_DIALOG_DEPTH; k++) assert(du_dialog_level(&ui, k)->serial == serial[k]);
    frame("five-levels");
    /* The parents are drawn below, inactive: level 1's frame shows outside the others. */
    assert(at(box[0].x + 4, box[0].y + box[0].h - 4) != 0 && at(box[0].x + 4, box[0].y + 4) != 0);

    /* A full stack: an owned error box is refused (a beep), nothing replaced. */
    unsigned before = beeps;
    assert(du_dialog_alert(&ui, DU_DLG_ICON_ERROR, NULL, "no room") == -1);
    assert(beeps == before + 1 && ui.dialog.serial == serial[4] && du_dialog_depth(&ui) == DU_DIALOG_DEPTH);

    /* A press on a disabled owner (level 1, outside every dialog above it)
     * beeps and flashes the current dialog; nothing below reacts. */
    int px = box[0].x + 8, py = box[0].y + box[0].h - 8;
    assert(px < box[4].x || py > box[4].y + box[4].h);
    unsigned events_before = event_count; before = beeps;
    click(px, py);
    assert(beeps == before + 1 && beep_last == SOUND_INFORMATION && ui.dialog_flash == 6 && event_count == events_before);
    frame("flash-inverted");
    uint32_t inverted = at(box[4].x + box[4].w / 2, box[4].y + 8);
    unsigned phases = 0;
    while (ui.dialog_flash) { now += 70000000ull; du_tick(&ui, now); phases++; assert(phases <= 6); }
    assert(phases == 6);
    frame("flash-done");
    assert(at(box[4].x + box[4].w / 2, box[4].y + 8) != inverted);   /* the caption is active again */
    /* A press on the main window behind the stack: the same. */
    before = beeps; click(20, 20); assert(beeps == before + 1 && ui.dialog_flash == 6 && event_count == events_before);
    while (ui.dialog_flash) { now += 70000000ull; du_tick(&ui, now); }

    /* Enter goes to the innermost dialog only. */
    key(DU_KEY_ENTER);
    const struct du_event *e = last_dialog();
    assert(e && e->id == BASE + 9 && e->index == 0);
    assert(du_dialog_depth(&ui) == 3 && ui.dialog.serial == serial[3] && levels_count == 3);
    /* Level 4 came back with the focus on the button that opened level 5. */
    assert(ui.dialog.focus == 4);
    /* Typing reaches level 4's field only. */
    ui.dialog.focus = 5; ui.dialog.items[5].cursor = ui.dialog.items[5].anchor = strlen(ui.dialog.items[5].text);
    input(CIUKI_INPUT_KEY, 0x2d, 1, 0); input(CIUKI_INPUT_KEY, 0x2d, 0, 0);   /* X */
    assert(!strcmp(ui.dialog.items[5].text, "level 4x"));
    for (unsigned k = 0; k < 3; k++) {
        char text[16]; snprintf(text, sizeof(text), "level %u", k + 1);
        assert(!strcmp(du_dialog_level(&ui, k)->items[5].text, text));
    }
    /* Application code opening a dialog from outside a callback stacks it with
     * du_dialog_nest; level 4 keeps the focus it had on its field. */
    du_dialog_nest(&ui);
    du_message(&ui, BASE + 8, "Owned", "Opened by the program for level 4.", DU_DLG_ICON_WARNING, NULL, 0, 0, 0);
    assert(du_dialog_depth(&ui) == 4);
    key(DU_KEY_ESC);
    e = last_dialog(); assert(e && e->id == BASE + 8);
    assert(du_dialog_depth(&ui) == 3 && ui.dialog.serial == serial[3] && ui.dialog.focus == 5 && !strcmp(ui.dialog.items[5].text, "level 4x"));
    /* Esc cancels level 4; level 3, opened from the keyboard, has its focus back on Next.... */
    key(DU_KEY_ESC);
    e = last_dialog(); assert(e && e->id == BASE + 3 && e->index == 1);
    assert(du_dialog_depth(&ui) == 2 && ui.dialog.serial == serial[2] && ui.dialog.focus == 4);
    /* An owned error box (du_dialog_alert) from level 3: reported to nobody. */
    unsigned count = event_count;
    assert(!du_dialog_alert(&ui, DU_DLG_ICON_WARNING, NULL, "Enter a valid value."));
    assert(du_dialog_depth(&ui) == 3 && ui.dialog.kind == DU_DLG_MESSAGE && !strcmp(ui.dialog.title, "Level 3"));
    key(DU_KEY_ENTER);
    assert(event_count == count && du_dialog_depth(&ui) == 2 && ui.dialog.serial == serial[2]);
    du_dialog_close_all(&ui);
    assert(!ui.dialog.kind && !du_dialog_depth(&ui) && levels_count == 0);
    for (unsigned k = 0; k < DU_DIALOG_DEPTH; k++) assert(!ui.dialog_stack[k]);
    puts("PASS fx-nestdlg five levels: each owned by the one below, keys to the innermost, owner press beeps and flashes, focus and state come back, memory freed");
}

/* Explorer's copy: an error box owned by the progress window, which stays
 * below it and is updated in place (du_progress with the same id). */
static void progress_owned_prompt(void)
{
    du_init(&ui, pixels, W, H); ui.event = event; ui.sound = sound; ui.focused_window = 1;
    du_progress(&ui, 500, "Copying...", "Copying: a.txt", 10, 100);
    unsigned progress = ui.dialog.serial;
    du_dialog_nest(&ui);
    static const char *const retry[2] = {"&Retry", "Cancel"};
    du_message(&ui, 501, "Error Copying File or Folder", "Cannot copy a.txt: the disk is full.", DU_DLG_ICON_ERROR, retry, 2, 0, 1);
    unsigned prompt = ui.dialog.serial;
    assert(du_dialog_depth(&ui) == 1);
    du_progress(&ui, 500, "Copying...", "Copying: b.txt", 60, 100);
    assert(ui.dialog.serial == prompt && du_dialog_depth(&ui) == 1);   /* the prompt stays current */
    const struct du_dialog *below = du_dialog_level(&ui, 0);
    assert(below->serial == progress && below->progress == 60 && !strcmp(below->text, "Copying: b.txt") && below->items[1].value == 60);
    frame("progress-prompt");
    key(DU_KEY_ENTER);   /* Retry */
    const struct du_event *e = last_dialog(); assert(e && e->id == 501 && e->index == 0);
    assert(ui.dialog.serial == progress && ui.dialog.kind == DU_DLG_PROGRESS && ui.dialog.progress == 60);
    du_progress(&ui, 500, "Copying...", "Copying: c.txt", 70, 100);
    assert(ui.dialog.serial == progress && ui.dialog.progress == 70);   /* current again: updated in place */
    du_dialog_close_all(&ui); assert(!levels_count);
    puts("PASS fx-nestdlg progress window owns its error box: kept below, updated in place, current again after the answer");
}

/* A nested dialog's on_result runs as the owner's callback: what it opens
 * stacks on the owner instead of replacing it. */
static void result_owner(struct du_ui *u, int index, const char *text, void *ctx)
{
    (void)text; (void)ctx;
    if (index == 0) du_message(u, 602, "Done", "Opened from the child's result.", DU_DLG_ICON_INFO, NULL, 0, 0, 0);
}
static void result_from_parent(void)
{
    du_init(&ui, pixels, W, H); ui.event = event; ui.sound = sound; ui.focused_window = 1;
    open_level(0); unsigned parent = ui.dialog.serial;
    du_dialog_nest(&ui);
    du_input_box(&ui, 601, "Child", "Name:", "x");
    ui.dialog.on_result = result_owner;
    key(DU_KEY_ENTER);
    assert(ui.dialog.id == 602 && du_dialog_depth(&ui) == 1 && du_dialog_level(&ui, 0)->serial == parent);
    key(DU_KEY_ENTER);
    assert(ui.dialog.serial == parent && !du_dialog_depth(&ui));
    du_dialog_close_all(&ui); assert(!levels_count);
    puts("PASS fx-nestdlg on_result runs for the owner: a dialog it opens stacks on the owner");
}

/* fx-nestdlg round 2 (lead decision 4): at full depth a new dialog never
 * replaces the current one. It is refused with the beep (and the caption
 * flash inside the window), the constructor returns DU_DIALOG_REFUSED, and a
 * caller that ignores it and keeps writing to u->dialog writes to a scratch
 * that the toolkit discards: the open dialog is unchanged. */
static int refused_result = 1;
static void careless_changed(struct du_ui *u, const struct du_event *e, void *ctx)
{
    (void)ctx;
    if (e->type != DU_EV_ACTIVATE || e->id != NEXT) return;
    refused_result = du_message(u, 777, "Refused", "A sixth dialog.", DU_DLG_ICON_ERROR, NULL, 0, 0, 0);
    /* What a caller that does not check writes after the constructor. */
    u->dialog.on_result = result_owner; u->dialog.id = 778;
    snprintf(u->dialog.title, sizeof(u->dialog.title), "clobbered");
}
static void full_depth_refused(void)
{
    du_init(&ui, pixels, W, H); ui.event = event; ui.sound = sound; ui.focused_window = 1;
    open_level(0);
    for (unsigned n = 1; n < 5; n++) { du_dialog_nest(&ui); open_level(n); }   /* the program stacks them (du_dialog_nest) */
    assert(du_dialog_depth(&ui) == DU_DIALOG_DEPTH && levels_count == DU_DIALOG_DEPTH && ui.dialog.id == BASE + 4);
    ui.dialog.changed = careless_changed; ui.dialog.focus = 5;
    unsigned top = ui.dialog.serial; struct du_rect box = ui.dialog.box;
    char field[DU_TEXT_MAX]; snprintf(field, sizeof(field), "%s", ui.dialog.items[5].text);

    /* From the top dialog's callback (FROM_DIALOG): refused, restored when it returns. */
    unsigned before = beeps; event_count = 0;
    click_item(4);
    assert(refused_result == DU_DIALOG_REFUSED && beeps == before + 1 && beep_last == SOUND_INFORMATION);
    assert(!ui.dialog_parked && ui.dialog.serial == top && ui.dialog.id == BASE + 4 && !strcmp(ui.dialog.title, "Level 5"));
    assert(ui.dialog.changed == careless_changed && !ui.dialog.on_result && ui.dialog.box.x == box.x && ui.dialog.box.w == box.w);
    assert(!strcmp(ui.dialog.items[5].text, field) && du_dialog_depth(&ui) == DU_DIALOG_DEPTH && levels_count == DU_DIALOG_DEPTH);
    assert(!last_dialog());
    assert(ui.dialog_flash == 6);
    for (unsigned k = 0; k < DU_DIALOG_DEPTH; k++) assert(du_dialog_level(&ui, k)->id == BASE + (int)k);
    frame("refused");

    /* From the program (du_dialog_nest, outside any callback): every
     * constructor refuses; the scratch takes the program's writes and goes
     * at the toolkit's next turn (input, tick or paint). */
    static const char *const buttons[2] = {"OK", "Cancel"};
    du_dialog_nest(&ui);
    assert(du_property_sheet(&ui, 880, "Sheet", 300, 200, NULL, 0) == DU_DIALOG_REFUSED);
    assert(ui.dialog_parked && ui.dialog.sheet == 1 && du_dialog_id(&ui) == 880 && levels_count == DU_DIALOG_DEPTH + 1);
    assert(du_property_control(&ui, 4, DU_EDIT, 881, (struct du_rect){10, 10, 100, 22}, "scratch"));   /* the scratch is a real sheet */
    du_dialog_close(&ui);   /* closes the scratch only */
    assert(!ui.dialog.kind && du_dialog_depth(&ui) == DU_DIALOG_DEPTH && ui.dialog_parked);
    du_tick(&ui, now);
    assert(!ui.dialog_parked && ui.dialog.serial == top && levels_count == DU_DIALOG_DEPTH);
    before = beeps;
    du_dialog_nest(&ui); assert(du_input_box(&ui, 882, "Name", "Name:", "x") == DU_DIALOG_REFUSED); ui.dialog.on_result = result_owner;
    du_dialog_nest(&ui); assert(du_form_dialog(&ui, 883, "Form", "", 300, 200, buttons, 2, 1) == DU_DIALOG_REFUSED);   /* replaces the scratch */
    du_dialog_nest(&ui); assert(du_progress(&ui, 884, "Copying...", "c.txt", 1, 10) == DU_DIALOG_REFUSED);
    du_dialog_nest(&ui); assert(du_file_dialog(&ui, 885, 1, "Save As", "/", "a.txt", NULL, NULL) == DU_DIALOG_REFUSED);
    du_dialog_nest(&ui); assert(du_find_dialog(&ui, 886, 0, NULL, NULL, NULL) == DU_DIALOG_REFUSED);
    du_dialog_nest(&ui); assert(du_color_dialog(&ui, 887, 0xff0000, NULL, 0) == DU_DIALOG_REFUSED);
    du_dialog_nest(&ui); assert(du_font_dialog(&ui, 888, NULL, NULL, 0, 0, NULL, NULL) == DU_DIALOG_REFUSED);
    struct du_folder_options fo = {.title = "Browse"};
    du_dialog_nest(&ui); assert(du_folder_dialog(&ui, 889, &fo) == DU_DIALOG_REFUSED);
    assert(du_dialog_alert(&ui, DU_DLG_ICON_ERROR, NULL, "no room") == -1);
    /* One beep per refusal: the first parks; while parked the next ones
     * replace the scratch (already refused) and stay silent. */
    assert(beeps == before + 1 && ui.dialog_parked && levels_count == DU_DIALOG_DEPTH + 1);
    ui.dirty = 1; du_render(&ui);
    assert(!ui.dialog_parked && ui.dialog.serial == top && !ui.dialog.on_result && levels_count == DU_DIALOG_DEPTH);

    /* Keys still go to the top dialog; Esc unwinds the stack. */
    for (unsigned k = 5; k-- > 0;) {
        assert(ui.dialog.id == BASE + (int)k);
        key(DU_KEY_ESC);
    }
    assert(!ui.dialog.kind && !du_dialog_depth(&ui) && !levels_count);
    du_dialog_close_all(&ui);
    puts("PASS fx-nestdlg full depth: a sixth dialog is refused (beep, flash, DU_DIALOG_REFUSED), never replaces the top; careless writes land in a discarded scratch");
}

static int save_list(void *ctx,const char *path,struct du_file_entry *v,unsigned cap,unsigned *count)
{
    (void)ctx; (void)path; *count=cap ? 1 : 0;
    if (cap) { memset(v,0,sizeof(*v)); strcpy(v[0].name,"a.txt"); }
    return 0;
}
static void file_owned_prompt(void)
{
    du_init(&ui,pixels,W,H); ui.event=event; ui.sound=sound;
    event_count=0;
    assert(!du_file_dialog(&ui,9500,1,"Save As","/","a.txt",save_list,NULL));
    unsigned owner=ui.dialog.serial; int focus=ui.dialog.focus;
    key(DU_KEY_ENTER);
    assert(ui.dialog.kind==DU_DLG_MESSAGE && ui.dialog_depth==1);
    const struct du_dialog *saved=du_dialog_level(&ui,0);
    assert(saved->serial==owner && saved->kind==DU_DLG_SAVE && saved->focus==focus);
    assert(!last_dialog()); frame("file-overwrite");
    key(DU_KEY_ESC);
    assert(ui.dialog.serial==owner && ui.dialog.kind==DU_DLG_SAVE && ui.dialog.focus==focus && !ui.dialog_depth && !last_dialog());
    key(DU_KEY_ENTER); ui.dialog.focus=0; key(DU_KEY_ENTER);
    assert(!ui.dialog.kind && last_dialog() && last_dialog()->id==9500 && last_dialog()->index==0 && !strcmp(last_dialog()->text,"/a.txt"));
    /* At full depth the overwrite request is refused; the file dialog survives unchanged. */
    event_count=0; open_level(0);
    for (unsigned i=1;i<DU_DIALOG_DEPTH;i++) { du_dialog_nest(&ui); open_level(i); }
    du_dialog_nest(&ui); assert(!du_file_dialog(&ui,9501,1,"Save As","/","a.txt",save_list,NULL));
    assert(ui.dialog_depth==DU_DIALOG_DEPTH); owner=ui.dialog.serial;
    unsigned before=beeps; key(DU_KEY_ENTER);
    assert(ui.dialog.serial==owner && ui.dialog.kind==DU_DLG_SAVE && !ui.dialog.sub && !ui.dialog_parked && beeps==before+1 && !last_dialog());
    du_dialog_close_all(&ui); assert(!levels_count);
    puts("PASS fx-uismall embedded Save As owns overwrite: No/Escape restores focus, Yes accepts once, full-depth refusal preserves the picker");
}

int main(int argc, char **argv)
{
    out = argc > 1 ? argv[1] : NULL;
    five_levels();
    progress_owned_prompt();
    result_from_parent();
    full_depth_refused();
    file_owned_prompt();
    return 0;
}
