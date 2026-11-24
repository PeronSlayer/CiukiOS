/* SPDX-License-Identifier: MIT
 * fx-logonui: every LOGON_UI screen rendered with the production view
 * (apps/logon/ui.c), the production full-display mapping (frame.c) and the
 * desktop compositor's system scene, at physical screen sizes, and checked:
 *  - layout: every text and control inside its region (the card's inner
 *    area, the top bar's zones, the footer's corners), no two overlapping,
 *    every caption inside its control, the clock's longest date inside the
 *    clock's rectangle, the identity and tagline inside their band zones;
 *  - mapping: at every screen size each control's centre maps back to the
 *    control and shows the design's pixel; the clock stays centred;
 *  - contrast: every text role of every palette at least 4.5:1 (WCAG 2).
 * A scripted LOGON answers UI_STATE, AUTH LIST and the enrollment source.
 * Usage: logon_screens <out-dir|-> <portrait.xrgb|-> <WxH>[,<WxH>...] [palette [theme]]
 * Writes <out-dir>/<screen>-<W>x<H>.xrgb (32-bit XRGB rows) unless "-". The
 * language is the process's (LC_MESSAGES, CIUKI_LOCALE_DIR). Prints one
 * ISSUE line per finding and fails when there is any. */
#define _POSIX_C_SOURCE 200809L
#include "../../../apps/logon/frame.h"
#include "../../../apps/desktop/theme.h"
#include "../../../apps/logon/l10n.h"
#ifdef LUI_PALETTES
#include "../../../apps/logon/look.h"
#endif
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct lgn_state script;
static uint64_t now = 1000;
static int enroll_plan, many;   /* many: six accounts and sixteen source rows with long names */
static const char *const long_names[] = {"Massimiliano Rossi", "WWWWWWWWWWWWWWWWWWWW", "Anna", "Bartolomeo Lunghi",
                                         "Mamma e Papà Ciuki", "Guest"};
static uint64_t host_now(void *ctx) { (void)ctx; return now; }
static void put32(uint8_t *p, uint32_t v) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static int host_call(void *ctx, unsigned service, uint32_t op, const void *body, size_t n, void *reply, size_t cap,
                     size_t *used, int *status)
{
    (void)ctx; (void)body; (void)n; *used = 0; *status = 0;
    if (service == LGN_SERVICE_AUTH) {
        static const char *const names[] = {"CiukiUser", "Alberto", "Guest"};
        unsigned n = many ? 6 : 3;
        uint8_t *r = reply; size_t need = 16 + 144 * n; assert(cap >= need);
        memset(r, 0, need); put32(r, 1); put32(r + 4, n);
        for (unsigned i = 0; i < n; i++) {
            put32(r + 16 + 144 * i, i == n - 1 ? 501 : 1000 + i); put32(r + 16 + 144 * i + 8, 1);
            strcpy((char *)r + 16 + 144 * i + 16, many ? long_names[i] : names[i]);
        }
        *used = need; return 0;
    }
    if (op == LGN_OP_UI_STATE) {
        script.generation++;
        assert(!lgn_state_encode(&script, reply, cap)); *used = LGN_UI_STATE_BYTES; return 0;
    }
    if (op == LGN_OP_ENROLL_SOURCE) {
        struct lgn_source s; memset(&s, 0, sizeof(s));
        s.count = many ? 16 : 3; s.flags = enroll_plan ? LGN_SOURCE_PLAN : 0; s.generation = enroll_plan ? 1 : 0;
        static const char *const names[] = {"Alberto", "Mamma", "Ospite"};
        for (unsigned i = 0; i < s.count; i++) {
            s.rows[i].old_id = 10 + i; s.rows[i].uid = enroll_plan ? 1000 + i : 0;
            if (many) snprintf(s.rows[i].name, sizeof(s.rows[i].name), "%s %02u", i % 2 ? "Francesca" : "Utente", i);
            else strcpy(s.rows[i].name, names[i]);
        }
        s.rows[2].flags = LGN_SOURCE_REPLACE;
        size_t bytes = LGN_SOURCE_BYTES(s.count);
        assert(cap >= bytes && !lgn_source_encode(&s, reply, cap, used)); return 0;
    }
    return -EIO;
}
static void host_log(void *ctx, const char *line) { (void)ctx; (void)line; }
static const struct lui_host host = {NULL, host_now, host_call, host_log, NULL, NULL, NULL};
#ifdef LUI_CLOCK
/* Tuesday 17 November 2026, 23:47 local time. */
static int64_t host_wall(void *ctx) { (void)ctx; return 1794959220; }
#endif
static struct lui ui;
static struct lui_frame frame;
static struct desktop d;
static uint32_t portrait[256 * 256];
static const char *out;
static unsigned sizes[8][2], size_count;

static int no_upload(int display, int surface, const struct ciuki_rect *r) { (void)display; (void)surface; (void)r; return 0; }
static unsigned issues;
static const char *screen_name;
static void issue(const char *what, const char *text, struct du_rect b)
{
    printf("ISSUE %s %s '%s' box=%d,%d,%d,%d\n", screen_name, what, text ? text : "", b.x, b.y, b.w, b.h);
    issues++;
}
static int within(struct du_rect b, struct du_rect area)
{ return b.x >= area.x && b.y >= area.y && b.x + b.w <= area.x + area.w && b.y + b.h <= area.y + area.h; }
static int overlap(struct du_rect a, struct du_rect b)
{ return a.w > 0 && a.h > 0 && b.w > 0 && b.h > 0 && a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; }
#ifdef LUI_PALETTES
static const struct du_rect bar_right = {LUI_ZONE_R, 0, LUI_W - LUI_ZONE_R, LUI_TOP - 1};
static int caption_font(int style) { return style == LUI_STYLE_PRIMARY || style == LUI_STYLE_CHOICE ? desk_theme->font_bold : desk_theme->font_ui; }
static void check_layout(void)
{
    struct du_rect inner = {ui.card.x + 12, ui.card.y + 12, ui.card.w - 24, ui.card.h - 24};
    for (unsigned i = 0; i < ui.text_count; i++) {
        const struct lui_text *t = &ui.texts[i];
        struct du_rect area = t->role == LUI_TEXT_PILL ? bar_right :
            t->role == LUI_TEXT_SAFE ? (struct du_rect){0, LUI_BOTTOM, LUI_W, LUI_H - LUI_BOTTOM} : inner;
        if (!within(t->box, area)) issue("text-outside", t->text, t->box);
        if (t->role == LUI_TEXT_SAFE && !(t->box.x + t->box.w <= LUI_ZONE_L || t->box.x >= LUI_ZONE_R)) issue("safe-zone", t->text, t->box);
        if (t->role == LUI_TEXT_PILL && du_text_width_font(t->font, t->text) + 8 > t->box.w) issue("pill-fit", t->text, t->box);
        for (unsigned j = i + 1; j < ui.text_count; j++)
            if (overlap(t->box, ui.texts[j].box)) issue("text-overlap", ui.texts[j].text, ui.texts[j].box);
        for (unsigned j = 0; j < ui.item_count; j++)
            if (overlap(t->box, ui.items[j].box)) issue("text-over-control", t->text, ui.items[j].box);
        for (unsigned j = 0; j < ui.chrome_count; j++)
            if (overlap(t->box, ui.chrome[j].box)) issue("text-over-bar-button", t->text, ui.chrome[j].box);
    }
    for (unsigned i = 0; i < ui.item_count + ui.chrome_count; i++) {
        const struct lui_item *it = i < ui.item_count ? &ui.items[i] : &ui.chrome[i - ui.item_count];
        const char *label = it->label ? it->label : "";
        if (!within(it->box, it->style == LUI_STYLE_ICON ? bar_right : inner)) issue("control-outside", label, it->box);
        for (unsigned j = i + 1; j < ui.item_count + ui.chrome_count; j++) {
            const struct lui_item *o = j < ui.item_count ? &ui.items[j] : &ui.chrome[j - ui.item_count];
            if (overlap(it->box, o->box)) issue("control-overlap", o->label, o->box);
        }
        int w = it->label ? du_text_width_font(caption_font(it->style), label) : 0;
        switch (it->style) {
        case LUI_STYLE_BUTTON: case LUI_STYLE_PRIMARY: case LUI_STYLE_CHOICE:
            if (w + 24 > it->box.w) issue("caption-clipped", label, it->box);
            break;
        case LUI_STYLE_TILE: {
            int font; size_t split;
            if (!lui_tile_name(label, it->box.w - it->box.h - 12, &font, &split)) issue("name-clipped", label, it->box);
            break;
        }
        case LUI_STYLE_LINK:
            if (du_text_width_font(desk_theme->font_ui, label) + 8 > it->box.w) issue("link-clipped", label, it->box);
            break;
        case LUI_STYLE_ROW: {   /* as ui.c draws it: name, " *" to rename, the administrator mark */
            char row[96]; int tick;
            lui_row_text(&ui, it->index, label, row, sizeof(row), it->box.w - 16, &tick);
            if (du_text_width_font(desk_theme->font_ui, row) + 16 + (tick ? 16 : 0) > it->box.w) issue("row-clipped", row, it->box);
            break;
        }
        default: break;
        }
    }
}
#endif
/* Every control's centre, through the physical mapping, hits the control
 * and shows the design's pixel; the clock's centre stays on the screen's. */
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
#ifdef LUI_CLOCK
    d.mouse_x = (int)d.width / 2; d.mouse_y = 10; lui_frame_pointer(&d, &ui);
    if (ui.mouse_x < LUI_W / 2 - 1 || ui.mouse_x > LUI_W / 2) issue("clock-not-centred", "", lui_clock_rect());
#endif
    ui.mouse_x = ui.mouse_y = -1000;
}
static void capture(const char *name)
{
    screen_name = name;
    for (unsigned s = 0; s < size_count; s++) {
        du_screen_init(&d, sizes[s][0], sizes[s][1]);
        d.pixels = calloc((size_t)sizes[s][0] * sizes[s][1], 4); assert(d.pixels);
        d.ops.present = no_upload; d.pointer_resync = 0;
        d.mouse_x = -100; d.mouse_y = -100;
        lui_frame_invalidate(&frame); lui_static_invalidate();
        ui.dirty = 1;
        lui_frame_bind(&d, &frame, &ui);
        d.system_paint(&d, (struct desk_box){0, 0, (int)d.width, (int)d.height});
#ifdef LUI_PALETTES
        if (!s) check_layout();
#endif
        check_mapping();
        if (strcmp(out, "-")) {
            char path[1024]; snprintf(path, sizeof(path), "%s/%s-%ux%u.xrgb", out, name, d.width, d.height);
            FILE *f = fopen(path, "wb"); assert(f);
            assert(fwrite(d.pixels, 4, (size_t)d.width * d.height, f) == (size_t)d.width * d.height); fclose(f);
        }
        desk_render_release(&d); free(d.pixels); d.pixels = NULL;
    }
}
/* One screen: LOGON's state, then the view the user reached. */
static void show(const char *name, uint32_t mode, uint32_t flags, int view, const char *status)
{
    memset(&script, 0, sizeof(script));
    script.mode = mode; script.flags = flags; script.session = mode == LGN_MODE_WELCOME ? 0 : 3; script.console = 1;
    script.owner_uid = 1001; strcpy(script.owner_name, many ? "WWWWWWWWWWWWWWWWWWWW" : "Alberto");
    if (mode == LGN_MODE_POWER && (flags & LGN_STATE_POWER_STOPPED)) script.error = -ENOTSUP;
    if (mode == LGN_MODE_POWER && (flags & LGN_STATE_POWER_UNCERTAIN)) script.error = -EIO;
    if (mode == LGN_MODE_UNAVAILABLE) script.error = -EIO;
    lui_init(&ui, &host, portrait[0] ? portrait : NULL, 0);
#ifdef LUI_CLOCK
    lui_set_clock(&ui, host_wall);
#endif
    now += 5000; lui_tick(&ui);
    if (view >= 0) {
        ui.view = (enum lui_view)view;
        if (view == LUI_VIEW_PASSWORD && mode == LGN_MODE_WELCOME) ui.selected = 1;
    }
    if (status) snprintf(ui.status, sizeof(ui.status), "%s", status);
    if (mode == LGN_MODE_ENROLL && many) ui.first_admin = 1;   /* the administrator mark on a long row */
    ui.mouse_x = ui.mouse_y = -1000;   /* no hover in review frames */
    capture(name);
}

#ifdef LUI_PALETTES
/* WCAG 2 contrast of two XRGB colours. */
static double channel(unsigned v) { double c = v / 255.0; return c <= 0.03928 ? c / 12.92 : 0; }
static double luminance(uint32_t c)
{
    /* (c+0.055)/1.055)^2.4 without libm: exp/log replaced by a table-free
     * power series is overkill; 2.4 = 2 + 0.4, x^0.4 by Newton on x^0.2. */
    double l[3]; unsigned v[3] = {(c >> 16) & 255, (c >> 8) & 255, c & 255};
    for (int i = 0; i < 3; i++) {
        double x = v[i] / 255.0;
        if (x <= 0.03928) { l[i] = channel(v[i]); continue; }
        double b = (x + 0.055) / 1.055, r = b;   /* r = b^0.2: r^5 = b */
        for (int k = 0; k < 40; k++) r = r - (r * r * r * r * r - b) / (5 * r * r * r * r);
        l[i] = b * b * r * r;                      /* b^2 * b^0.4 */
    }
    return 0.2126 * l[0] + 0.7152 * l[1] + 0.0722 * l[2];
}
static double ratio(uint32_t a, uint32_t b)
{ double x = luminance(a), y = luminance(b); return x > y ? (x + 0.05) / (y + 0.05) : (y + 0.05) / (x + 0.05); }
static void contrast(void)
{
    for (int i = 0; i < LUI_PALETTES; i++) {
        const struct lui_palette *p = lui_palette_get(i);
        struct { const char *role; uint32_t ink, face; } pairs[] = {
            {"title/card", p->title, p->card}, {"text/card", p->text, p->card}, {"soft/card", p->soft, p->card},
            {"soft/bg", p->soft, p->bg}, {"label/card", p->label, p->card}, {"field_text/field", p->field_text, p->field},
            {"accent_text/accent", p->accent_text, p->accent}, {"accent_text/accent_hot", p->accent_text, p->accent_hot},
            {"button_text/button", p->button_text, p->button}, {"button_text/button_hot", p->button_text, p->button_hot},
            {"link/card", p->link, p->card}, {"link_hot/card", p->link_hot, p->card}, {"warn/card", p->warn, p->card},
            {"warn/bg", p->warn, p->bg}, {"bar_text/bar", p->bar_text, p->bar}, {"bar_text/bar_hot", p->bar_text, p->bar_hot},
            {"soft/bg_bottom", p->soft, p->bg_bottom}, {"warn/bg_bottom", p->warn, p->bg_bottom},
            {"bar_text/bar_bottom", p->bar_text, p->bar_bottom},
            {"title/tile_sel", p->title, p->tile_sel}, {"title/tile_hot", p->title, p->tile_hot},
            {"avatar_text/avatar", p->avatar_text, p->avatar}};
        for (unsigned k = 0; k < sizeof(pairs) / sizeof(pairs[0]); k++) {
            double r = ratio(pairs[k].ink, pairs[k].face);
            printf("CONTRAST %s %s %.1f\n", lui_palette_name(i), pairs[k].role, r);
            if (r < 4.5) { printf("ISSUE palette %s %s %.2f:1\n", lui_palette_name(i), pairs[k].role, r); issues++; }
        }
    }
}
/* The band zones: identity left, the clock's longest date centred, the
 * tagline centred, Safe Mode in the corners. */
static void bands(void)
{
    if (34 + du_text_width_font(desk_theme->font_bold, "CiukiOS") > LUI_ZONE_L - 4) { printf("ISSUE band identity\n"); issues++; }
    struct du_rect clock = lui_clock_rect(); int widest = 0; char text[96], longest[96] = "";
    for (int64_t day = 0; day < 7; day++) for (int month = 0; month < 12; month++) {
        /* 2026-01-28 + month, any weekday: day numbers 28, the time 23:59. */
        static const int64_t first[12] = {20481, 20512, 20540, 20571, 20601, 20632, 20662, 20693, 20724, 20754, 20785, 20815};
        int64_t minute = (first[month] + 27 + day) * 1440 + 23 * 60 + 59;
        lui_clock_text(minute, text, sizeof(text));
        int w = du_text_width_font(desk_theme->font_ui, text);
        if (w > widest) { widest = w; snprintf(longest, sizeof(longest), "%s", text); }
    }
    printf("CLOCK widest '%s' %d px of %d\n", longest, widest, clock.w);
    if (widest > clock.w - 8) { printf("ISSUE band clock '%s'\n", longest); issues++; }
    if (du_text_width_font(desk_theme->font_ui, "Classic computing, one woof at a time.") > LUI_ZONE_R - LUI_ZONE_L - 8) {   /* l10n-ignore: the tagline */
        printf("ISSUE band tagline\n"); issues++;
    }
}
#endif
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
#ifdef LUI_PALETTES
    if (argc >= 5) assert(!lui_palette_use(atoi(argv[4])));
    if (argc >= 6) assert(!desk_theme_use(argv[5]));
    contrast();
    bands();
#endif
    show("01-welcome", LGN_MODE_WELCOME, 0, -1, NULL);
    show("02-welcome-password", LGN_MODE_WELCOME, 0, LUI_VIEW_PASSWORD, NULL);
    show("03-welcome-typed", LGN_MODE_WELCOME, 0, LUI_VIEW_TYPED, NULL);
    show("04-welcome-incorrect", LGN_MODE_WELCOME, 0, LUI_VIEW_PASSWORD,
         _("The user name or password is incorrect. Check the name and type the password again."));
    show("05-welcome-turn-off", LGN_MODE_WELCOME, 0, LUI_VIEW_CONFIRM_POWER, NULL);
    show("06-welcome-safe-mode", LGN_MODE_WELCOME, LGN_STATE_SAFE, -1, NULL);
    show("07-welcome-scandisk", LGN_MODE_WELCOME, LGN_STATE_SCANDISK, -1,
         _("C: is read-only because disk metadata is damaged. Restart and let ScanDisk check the disk."));
    show("08-locked", LGN_MODE_LOCKED, LGN_STATE_SESSION, -1, NULL);
    show("09-locked-no-password", LGN_MODE_LOCKED, LGN_STATE_SESSION | LGN_STATE_BLANK, -1, NULL);
    show("10-locked-administrator", LGN_MODE_LOCKED, LGN_STATE_SESSION, LUI_VIEW_OVERRIDE, NULL);
    show("11-security", LGN_MODE_SECURITY, LGN_STATE_SESSION, -1, NULL);
    show("12-security-log-off", LGN_MODE_SECURITY, LGN_STATE_SESSION, LUI_VIEW_CONFIRM_LOGOFF, NULL);
    show("13-security-set-password", LGN_MODE_SECURITY, LGN_STATE_SESSION, LUI_VIEW_BLANK_LOCK, NULL);
    show("14-security-turn-off", LGN_MODE_SECURITY, LGN_STATE_SESSION, LUI_VIEW_CONFIRM_POWER, NULL);
    show("15-wait-starting", LGN_MODE_STARTING, 0, -1, NULL);
    show("16-wait-logging-on", LGN_MODE_LOADING, 0, -1, NULL);
    show("17-wait-logging-off", LGN_MODE_ENDING, 0, -1, NULL);
    show("18-wait-shutting-down", LGN_MODE_POWER, 0, -1, NULL);
    show("19-wait-restarting", LGN_MODE_POWER, LGN_STATE_RESTART, -1, NULL);
    show("20-safe-to-turn-off", LGN_MODE_POWER, LGN_STATE_POWER_STOPPED, -1, NULL);
    show("21-shutdown-incomplete", LGN_MODE_POWER, LGN_STATE_POWER_UNCERTAIN, -1, NULL);
    show("22-logon-unavailable", LGN_MODE_UNAVAILABLE, 0, -1, NULL);
    enroll_plan = 0; show("23-convert-accounts", LGN_MODE_ENROLL, 0, -1, NULL);
    enroll_plan = 1; show("24-convert-password", LGN_MODE_ENROLL, 0, -1, NULL);
    /* Worst cases: six accounts with long names and a long status, sixteen
     * imported accounts, an owner name of twenty wide characters. */
    many = 1;
    show("25-welcome-six-accounts", LGN_MODE_WELCOME, LGN_STATE_SCANDISK, -1,
         _("C: is read-only because its integrity check is still running. Wait, or restart and let ScanDisk check the disk."));
    show("26-welcome-six-password", LGN_MODE_WELCOME, 0, LUI_VIEW_PASSWORD,
         _("The user name or password is incorrect. Check the name and type the password again."));
    enroll_plan = 0; show("27-convert-sixteen", LGN_MODE_ENROLL, 0, -1,
         _("Every account needs a name of up to 20 characters, without \" / \\ [ ] : ; | = , + * ? < >."));
    show("28-locked-long-name", LGN_MODE_LOCKED, LGN_STATE_SESSION, -1, _("Please wait a moment, then try again."));
    show("29-locked-no-password-long", LGN_MODE_LOCKED, LGN_STATE_SESSION | LGN_STATE_BLANK, -1, NULL);
    show("30-locked-administrator-error", LGN_MODE_LOCKED, LGN_STATE_SESSION, LUI_VIEW_OVERRIDE,
         _("The user name or password is incorrect. Check the name and type the password again."));
    show("31-security-long-name", LGN_MODE_SECURITY, LGN_STATE_SESSION, -1, NULL);
    many = 0;
    if (issues) { printf("FAIL logon screens: %u layout issues\n", issues); return 1; }
    printf("PASS logon screens rendered\n");
    return 0;
}
