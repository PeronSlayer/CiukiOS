/* SPDX-License-Identifier: MIT
 * fx-sessionend: the full-screen session-end card. Every state of the
 * desktop's phase (desk_sescreen_compose: asking the programs, waiting for
 * a named program, not responding with End Now, a DOS program, a veto,
 * saving settings, some programs still running, forcing, the interim
 * desktop's "safe to turn off") and LOGON_UI's own session-end screens
 * (logging off, shutting down, restarting, safe to turn off) rendered with
 * the production view (apps/logon/ui.c), mapping (frame.c) and compositor
 * system scene at physical screen sizes, and checked:
 *  - layout: texts and controls inside the card, no overlap, captions fit,
 *    every control reachable through the screen mapping;
 *  - hand-over: the desktop's last card (saving settings) and LOGON_UI's
 *    screen that replaces it differ only inside the status text; for Log
 *    Off the two frames are identical; the medallion and the title stay
 *    where LOGON's screens have them through the whole desktop phase;
 *  - repaint: a progress or status change repaints only its texts, a focus
 *    move only its two buttons, and a partial repaint equals a full one;
 *  - input: Tab, Enter, Esc and the access keys choose the expected action.
 * Usage: sessionend_screens <out-dir|-> <portrait.xrgb|-> <WxH>[,<WxH>...]
 * Writes <out-dir>/<state>-<W>x<H>.xrgb unless "-". Language from the
 * process (LC_MESSAGES, CIUKI_LOCALE_DIR). */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/logon/frame.h"
#include "../../../apps/desktop/theme.h"
#include "../../../apps/desktop/session_screen.h"
#include "../../../apps/desktop/l10n.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct lgn_state script;
static uint64_t now = 1000;
static uint64_t host_now(void *ctx) { (void)ctx; return now; }
static int host_call(void *ctx, unsigned service, uint32_t op, const void *body, size_t n, void *reply, size_t cap,
                     size_t *used, int *status)
{
    (void)ctx; (void)body; (void)n; *used = 0; *status = 0;
    if (service == LGN_SERVICE_LOGON && op == LGN_OP_UI_STATE) {
        script.generation++;
        assert(!lgn_state_encode(&script, reply, cap)); *used = LGN_UI_STATE_BYTES; return 0;
    }
    return -EIO;
}
static const struct lui_host host = {NULL, host_now, host_call, NULL, NULL, NULL, NULL};
static int64_t host_wall(void *ctx) { (void)ctx; return 1794959220; }   /* Tuesday 17 November 2026, 23:47 */

static struct lui ui;
static struct lui_frame frame;
static struct desktop d;
static uint32_t portrait[256 * 256];
static const char *out;
static unsigned sizes[8][2], size_count;
static unsigned issues;
static const char *state_name;
static int no_upload(int display, int surface, const struct ciuki_rect *r) { (void)display; (void)surface; (void)r; return 0; }
static void issue(const char *what, const char *text, struct du_rect b)
{
    printf("ISSUE %s %s '%s' box=%d,%d,%d,%d\n", state_name, what, text ? text : "", b.x, b.y, b.w, b.h);
    issues++;
}
static int within(struct du_rect b, struct du_rect a) { return b.x >= a.x && b.y >= a.y && b.x + b.w <= a.x + a.w && b.y + b.h <= a.y + a.h; }
static int overlap(struct du_rect a, struct du_rect b)
{ return a.w > 0 && a.h > 0 && b.w > 0 && b.h > 0 && a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; }
static int caption_font(int style) { return style == LUI_STYLE_PRIMARY ? desk_theme->font_bold : desk_theme->font_ui; }
static void check_layout(void)
{
    struct du_rect inner = {ui.card.x + 12, ui.card.y + 12, ui.card.w - 24, ui.card.h - 24};
    int medal = 0, title = 0;
    for (unsigned i = 0; i < ui.text_count; i++) {
        const struct lui_text *t = &ui.texts[i];
        if (t->role == LUI_TEXT_AVATAR) medal++;
        if (t->role == LUI_TEXT_TITLE || t->role == LUI_TEXT_HEAD) title++;
        if (t->role == LUI_TEXT_PILL) issue("keyboard-pill", t->text, t->box);   /* no field on the card */
        struct du_rect area = t->role == LUI_TEXT_SAFE ? (struct du_rect){0, LUI_BOTTOM, LUI_W, LUI_H - LUI_BOTTOM} : inner;
        if (!within(t->box, area)) issue("text-outside", t->text, t->box);
        if (t->role != LUI_TEXT_SAFE && t->role != LUI_TEXT_AVATAR && t->role != LUI_TEXT_PROGRESS && t->box.w > ui.card.w - 2 * 28)
            issue("text-too-wide", t->text, t->box);
        for (unsigned j = i + 1; j < ui.text_count; j++)
            if (overlap(t->box, ui.texts[j].box)) issue("text-overlap", ui.texts[j].text, ui.texts[j].box);
        for (unsigned j = 0; j < ui.item_count; j++)
            if (overlap(t->box, ui.items[j].box)) issue("text-over-control", t->text, ui.items[j].box);
    }
    if (!title) issue("no-title", "", ui.card);
    if (medal > 1) issue("medallions", "", ui.card);
    for (unsigned i = 0; i < ui.item_count; i++) {
        const struct lui_item *it = &ui.items[i];
        if (!within(it->box, inner)) issue("control-outside", it->label, it->box);
        for (unsigned j = i + 1; j < ui.item_count; j++) if (overlap(it->box, ui.items[j].box)) issue("control-overlap", it->label, it->box);
        if (it->label && du_text_width_font(caption_font(it->style), it->label) + 24 > it->box.w) issue("caption-clipped", it->label, it->box);
    }
}
static void check_mapping(void)
{
    for (unsigned i = 0; i < ui.item_count; i++) {
        struct du_rect b = ui.items[i].box;
        int cx = b.x + b.w / 2, cy = b.y + b.h / 2, found = 0;
        for (unsigned y = 0; y < d.height && !found; y++) {
            d.mouse_x = (int)d.width / 2; d.mouse_y = (int)y; lui_frame_pointer(&d, &ui);
            if (ui.mouse_y != cy) continue;
            for (unsigned x = 0; x < d.width && !found; x++) {
                d.mouse_x = (int)x; lui_frame_pointer(&d, &ui);
                if (ui.mouse_x == cx && ui.mouse_y == cy) {
                    found = 1;
                    if (d.pixels[(size_t)y * d.width + x] != frame.design[(size_t)cy * LUI_W + cx]) issue("mapped-pixel", ui.items[i].label, b);
                }
            }
        }
        if (!found) issue("unreachable", ui.items[i].label, b);
    }
    ui.mouse_x = ui.mouse_y = -1000;
}
/* Physical frames of the current view at every size (checks, files). */
static void capture(const char *name)
{
    state_name = name;
    for (unsigned s = 0; s < size_count; s++) {
        du_screen_init(&d, sizes[s][0], sizes[s][1]);
        d.pixels = calloc((size_t)sizes[s][0] * sizes[s][1], 4); assert(d.pixels);
        d.ops.present = no_upload; d.pointer_resync = 0; d.mouse_x = d.mouse_y = -100;
        lui_frame_invalidate(&frame); lui_static_invalidate();
        ui.dirty = 1; ui.mouse_x = ui.mouse_y = -1000;
        lui_frame_bind(&d, &frame, &ui);
        d.system_paint(&d, (struct desk_box){0, 0, (int)d.width, (int)d.height});
        if (!s) check_layout();
        check_mapping();
        if (strcmp(out, "-")) {
            char path[1024]; snprintf(path, sizeof(path), "%s/%s-%ux%u.xrgb", out, name, d.width, d.height);
            FILE *f = fopen(path, "wb"); assert(f);
            assert(fwrite(d.pixels, 4, (size_t)d.width * d.height, f) == (size_t)d.width * d.height); fclose(f);
        }
        desk_render_release(&d); free(d.pixels); d.pixels = NULL;
    }
}
static void fresh(void)
{
    lui_init(&ui, &host, portrait[0] ? portrait : NULL, 0);
    lui_set_clock(&ui, host_wall);
}
/* The desktop's card for one state. */
static void card(const struct desk_se_facts *f)
{
    struct lui_session s;
    desk_sescreen_compose(f, &s);
    fresh();
    lui_session_show(&ui, &s);
}
/* LOGON_UI's own screen (its scripted LOGON state). */
static void logon(uint32_t mode, uint32_t flags, int error)
{
    memset(&script, 0, sizeof(script));
    script.mode = mode; script.flags = flags; script.session = 3; script.console = 1; script.error = error;
    script.owner_uid = 1001; strcpy(script.owner_name, "Alberto");
    fresh();
    now += 5000; lui_tick(&ui);
}
/* The design canvas of the current view, fully repainted. */
static void design(uint32_t *pixels)
{
    struct du_canvas c = {pixels, LUI_W, LUI_H, {0, 0, LUI_W, LUI_H}};
    desk_theme_logical(1); ui.dirty = 1; lui_paint(&ui, &c); desk_theme_logical(0);
}
static struct du_rect role_box(int role)
{
    struct du_rect r = {0, 0, 0, 0};
    for (unsigned i = 0; i < ui.text_count; i++) if (ui.texts[i].role == role) {
        const struct du_rect b = ui.texts[i].box;
        if (!r.w) r = b;
        else {
            int x0 = r.x < b.x ? r.x : b.x, y0 = r.y < b.y ? r.y : b.y;
            int x1 = r.x + r.w > b.x + b.w ? r.x + r.w : b.x + b.w, y1 = r.y + r.h > b.y + b.h ? r.y + r.h : b.y + b.h;
            r = (struct du_rect){x0, y0, x1 - x0, y1 - y0};
        }
    }
    return r;
}
static uint32_t card_px[LUI_W * LUI_H], logon_px[LUI_W * LUI_H], full_px[LUI_W * LUI_H];
/* The desktop's last card and LOGON_UI's next screen: pixels differ only
 * inside the two status texts (identical when the texts are). */
static void handover(const char *name, int action, uint32_t mode, uint32_t flags)
{
    state_name = name;
    struct desk_se_facts f = {.action = action, .phase = DESK_SE_SAVING, .cancelable = 1};
    card(&f); design(card_px);
    struct du_rect a = role_box(LUI_TEXT_BODY), ta = role_box(LUI_TEXT_TITLE), ma = role_box(LUI_TEXT_AVATAR);
    logon(mode, flags, 0); design(logon_px);
    struct du_rect b = role_box(LUI_TEXT_BODY), tb = role_box(LUI_TEXT_TITLE), mb = role_box(LUI_TEXT_AVATAR);
    if (memcmp(&ta, &tb, sizeof(ta))) issue("title-moved", "", tb);
    if (memcmp(&ma, &mb, sizeof(ma))) issue("medallion-moved", "", mb);
    unsigned outside = 0, differ = 0;
    for (int y = 0; y < LUI_H; y++) for (int x = 0; x < LUI_W; x++) {
        if (card_px[y * LUI_W + x] == logon_px[y * LUI_W + x]) continue;
        differ++;
        int in = (x >= a.x - 3 && x < a.x + a.w + 3 && y >= a.y - 3 && y < a.y + a.h + 3) ||
                 (x >= b.x - 3 && x < b.x + b.w + 3 && y >= b.y - 3 && y < b.y + b.h + 3);
        if (!in) outside++;
    }
    printf("HANDOVER %s differ_px=%u outside_status_px=%u\n", name, differ, outside);
    if (outside) issue("handover-outside-status", "", (struct du_rect){0, 0, LUI_W, LUI_H});
    if (action == 3 && differ) issue("logoff-handover-not-identical", "", a);
}
/* The desktop phase keeps LOGON's medallion and title. */
static void continuity(const char *name, const struct desk_se_facts *f, uint32_t mode, uint32_t flags)
{
    state_name = name;
    card(f); design(card_px);
    struct du_rect t = role_box(LUI_TEXT_TITLE), m = role_box(LUI_TEXT_AVATAR);
    logon(mode, flags, 0); design(logon_px);
    struct du_rect lt = role_box(LUI_TEXT_TITLE), lm = role_box(LUI_TEXT_AVATAR);
    if (memcmp(&t, &lt, sizeof(t)) || memcmp(&m, &lm, sizeof(m))) issue("title-or-medallion-moved", "", t);
}
static unsigned area_sum(void)
{
    struct du_rect r[4]; unsigned n = lui_repaint_areas(&ui, r), sum = 0;
    for (unsigned i = 0; i < n; i++) sum += (unsigned)(r[i].w * r[i].h);
    return sum;
}
/* A partial repaint into the bound frame equals a full repaint. */
static void repaint_equal(const char *what)
{
    struct du_rect r[4]; unsigned n = lui_repaint_areas(&ui, r);
    desk_theme_logical(1);
    for (unsigned i = 0; i < n; i++) { struct du_canvas c = {frame.design, LUI_W, LUI_H, r[i]}; lui_paint(&ui, &c); }
    desk_theme_logical(0);
    ui.dirty = 0;
    struct du_canvas c = {full_px, LUI_W, LUI_H, {0, 0, LUI_W, LUI_H}};
    desk_theme_logical(1); lui_paint(&ui, &c); desk_theme_logical(0);
    if (memcmp(full_px, frame.design, sizeof(full_px))) issue("partial-differs", what, ui.card);
}
static void repaint(void)
{
    state_name = "repaint";
    struct desk_se_facts f = {.action = 2, .phase = DESK_SE_CLOSING, .cancelable = 1, .done = 1, .total = 5, .name = "CiukNote"};
    card(&f);
    struct du_canvas c = {frame.design, LUI_W, LUI_H, {0, 0, LUI_W, LUI_H}};
    desk_theme_logical(1); lui_paint(&ui, &c); desk_theme_logical(0);
    struct lui_session s;
    f.done = 2; f.name = "Paint"; desk_sescreen_compose(&f, &s); lui_session_show(&ui, &s);
    unsigned a = area_sum();
    printf("REPAINT progress painted_px=%u dirty=%d\n", a, ui.dirty);
    if (ui.dirty != 2 || a > LUI_W * LUI_H / 6) issue("progress-repaint-too-large", "", ui.card);
    repaint_equal("progress");
    struct lui_session same = s; lui_session_show(&ui, &same);
    if (ui.dirty) issue("unchanged-state-repaints", "", ui.card);
    /* Some programs are still running: Force and Cancel; Tab moves the focus. */
    f.phase = DESK_SE_BUSY; f.text = "Some programs are still running:\nPaint";
    desk_sescreen_compose(&f, &s); lui_session_show(&ui, &s);
    repaint_equal("busy");
    struct ciuki_input_event tab = {.type = CIUKI_INPUT_KEY, .code = DU_KEY_TAB, .value = 1};
    if (lui_session_input(&ui, &tab) != -1) issue("tab-activated", "", ui.card);
    a = area_sum();
    printf("REPAINT tab-focus painted_px=%u dirty=%d\n", a, ui.dirty);
    if (ui.dirty != 2 || a > LUI_W * LUI_H / 12) issue("focus-repaint-too-large", "", ui.card);
    repaint_equal("focus");
    /* Hover over a button: only that button. */
    struct du_rect b = ui.items[0].box;
    struct ciuki_input_event motion = {.type = CIUKI_INPUT_MOTION, .value = b.x + b.w / 2, .value2 = b.y + b.h / 2};
    (void)lui_session_input(&ui, &motion);
    a = area_sum();
    printf("REPAINT hover-button painted_px=%u dirty=%d\n", a, ui.dirty);
    if (ui.dirty != 2 || a > (unsigned)((b.w + 12) * (b.h + 12))) issue("hover-repaint-too-large", "", b);
    repaint_equal("hover");
    (void)lui_session_input(&ui, &motion);
    if (ui.dirty) issue("motion-without-change-repaints", "", b);
}
static int key(unsigned code) { struct ciuki_input_event e = {.type = CIUKI_INPUT_KEY, .code = (int)code, .value = 1}; return lui_session_input(&ui, &e); }
static void input(void)
{
    state_name = "input";
    struct desk_se_facts f = {.action = 2, .phase = DESK_SE_HUNG, .name = "SETUP"};
    card(&f); design(card_px);
    if (key(DU_KEY_ENTER) != DESK_SE_CANCEL) issue("hung-enter-not-cancel", "", ui.card);
    if (key(DU_KEY_ESC) != DESK_SE_CANCEL) issue("hung-esc-not-cancel", "", ui.card);
    char plain[48]; unsigned end = desk_sescreen_label(_("&End Now"), plain, sizeof(plain));
    if (!end || key(end) != DESK_SE_END_NOW) issue("hung-access-key", plain, ui.card);
    (void)key(DU_KEY_TAB);
    if (key(DU_KEY_ENTER) != DESK_SE_END_NOW) issue("hung-tab-enter-not-end-now", "", ui.card);
    struct du_rect b = ui.items[0].box;
    struct ciuki_input_event click = {.type = CIUKI_INPUT_BUTTON, .code = CIUKI_BUTTON_LEFT, .value = 1};
    ui.mouse_x = b.x + 4; ui.mouse_y = b.y + 4;
    if (lui_session_input(&ui, &click) != DESK_SE_END_NOW) issue("hung-click", "", b);
    f.phase = DESK_SE_DOS; card(&f); design(card_px);
    unsigned yes = desk_sescreen_label(_("&Yes"), plain, sizeof(plain));
    if (key(DU_KEY_ENTER) != DESK_SE_NO || key(DU_KEY_ESC) != DESK_SE_NO || key(yes) != DESK_SE_YES) issue("dos-keys", "", ui.card);
    f.phase = DESK_SE_BUSY; f.cancelable = 1; f.text = "x"; card(&f); design(card_px);
    unsigned force = desk_sescreen_label(_("&Force"), plain, sizeof(plain));
    if (key(DU_KEY_ESC) != DESK_SE_CANCEL || key(DU_KEY_ENTER) != DESK_SE_CANCEL || key(force) != DESK_SE_FORCE_NOW) issue("busy-keys", "", ui.card);
    f.phase = DESK_SE_VETO; card(&f); design(card_px);
    if (key(DU_KEY_ENTER) != DESK_SE_OK || key(DU_KEY_ESC) != DESK_SE_OK) issue("veto-keys", "", ui.card);
    f.phase = DESK_SE_CLOSING; f.total = 3; f.done = 1; f.name = "Paint"; card(&f); design(card_px);
    if (key(DU_KEY_ENTER) != DESK_SE_CANCEL || key(DU_KEY_ESC) != DESK_SE_CANCEL) issue("closing-keys", "", ui.card);
    f.phase = DESK_SE_QUERY; card(&f); design(card_px);
    if (key(DU_KEY_ENTER) != -1 || key(DU_KEY_ESC) != -1) issue("query-has-no-controls", "", ui.card);
    f.phase = DESK_SE_FORCE; f.text = "Shutting down...\nWaiting."; card(&f); design(card_px);
    if (key(DU_KEY_ESC) != -1 || key(DU_KEY_ENTER) != -1) issue("force-has-no-controls", "", ui.card);
}
int main(int argc, char **argv)
{
    assert(argc >= 4); out = argv[1];
    if (strcmp(argv[2], "-")) {
        FILE *f = fopen(argv[2], "rb"); assert(f);
        assert(fread(portrait, 1, sizeof(portrait), f) == sizeof(portrait)); fclose(f);
    }
    for (char *p = argv[3]; *p && size_count < 8;) {
        unsigned w = (unsigned)strtoul(p, &p, 10); assert(*p == 'x'); p++;
        unsigned h = (unsigned)strtoul(p, &p, 10);
        sizes[size_count][0] = w; sizes[size_count][1] = h; size_count++;
        if (*p == ',') p++;
    }
    assert(!lui_palette_use(0));
    char busy[400];
    snprintf(busy, sizeof(busy), "%s\nQuake III Arena\nSETUP.EXE - InstallShield Wizard\nCiukNote - Lettera alla nonna.txt%s",
             _("Some programs are still running:"), _("\nThe Windows programs have not finished ending their session."));
    const struct { const char *name; struct desk_se_facts f; } states[] = {
        {"01-closing-programs", {.action = 3, .phase = DESK_SE_QUERY, .done = 1, .total = 4, .name = "CiukNote - Lettera alla nonna.txt"}},
        {"02-waiting-for-program", {.action = 2, .phase = DESK_SE_CLOSING, .cancelable = 1, .done = 2, .total = 5, .name = "Quake III Arena"}},
        {"03-not-responding", {.action = 2, .phase = DESK_SE_HUNG, .name = "SETUP.EXE - InstallShield Wizard"}},
        {"04-dos-program", {.action = 1, .phase = DESK_SE_DOS, .name = "DOOM"}},
        {"05-veto", {.action = 3, .phase = DESK_SE_VETO, .name = "WordPad - Documento senza titolo"}},
        {"06-saving-settings", {.action = 3, .phase = DESK_SE_SAVING, .cancelable = 1}},
        {"07-programs-still-running", {.action = 2, .phase = DESK_SE_BUSY, .cancelable = 1, .text = busy}},
        {"08-forcing-restart", {.action = 1, .phase = DESK_SE_FORCE, .text = _("Shutting down...\nForcing the computer to restart.")}},
        {"09-restart-closing", {.action = 1, .phase = DESK_SE_CLOSING, .cancelable = 1, .done = 0, .total = 2, .name = "Paint"}},
        {"10-dos-mode", {.action = 4, .phase = DESK_SE_CLOSING, .cancelable = 1, .total = 1}},
        {"11-done-interim", {.action = 2, .phase = DESK_SE_DONE, .stopped = 1, .text = _("Programs are closed and devices have stopped.\nIt is now safe to turn off your computer.")}},
        {"12-safe-mode", {.action = 2, .phase = DESK_SE_QUERY, .done = 0, .total = 2, .safe = 1, .name = "Paint"}},
    };
    for (unsigned i = 0; i < sizeof(states) / sizeof(states[0]); i++) { card(&states[i].f); capture(states[i].name); }
    logon(LGN_MODE_ENDING, 0, 0); capture("20-logon-logging-off");
    logon(LGN_MODE_POWER, 0, 0); capture("21-logon-shutting-down");
    logon(LGN_MODE_POWER, LGN_STATE_RESTART, 0); capture("22-logon-restarting");
    logon(LGN_MODE_POWER, LGN_STATE_POWER_STOPPED, -ENOTSUP); capture("23-logon-safe-to-turn-off");
    handover("handover-logoff", 3, LGN_MODE_ENDING, 0);
    handover("handover-shutdown", 2, LGN_MODE_POWER, 0);
    handover("handover-restart", 1, LGN_MODE_POWER, LGN_STATE_RESTART);
    continuity("continuity-query", &states[0].f, LGN_MODE_ENDING, 0);
    continuity("continuity-closing", &states[1].f, LGN_MODE_POWER, 0);
    continuity("continuity-restart", &states[8].f, LGN_MODE_POWER, LGN_STATE_RESTART);
    repaint();
    input();
    if (issues) { printf("FAIL session-end screens: %u issues\n", issues); return 1; }
    printf("PASS session-end screens rendered\n");
    return 0;
}
