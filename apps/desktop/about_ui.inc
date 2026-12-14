/* SPDX-License-Identifier: MIT
 * About CiukiOS (fx-aboutui): the one About window, in the CiukiOS design language
 * (docs/design/ciukios-design-language.md, Ciuki Blue). Included by shell.c only, after the helpers
 * it uses (painter, bold, line_h, push_button, label_key, launch_named, desk_shell_message).
 *
 *   General   Ciuki Blue header band (the approved portrait, product name, tagline, version), the
 *             dedication to Ciuki and a summary of this computer from the kernel's real inventory
 *             (about_facts.h), in Windows units.
 *   Credits   the components CiukiOS is built with: name and version, grouped, scrolling.
 *   Licences  the same components with their licences, the project's own licences and the button
 *             that opens every notice file (/system/licenses) in Files.
 *   Buttons   System Information (the detailed hardware report, the Windows 98 System Properties /
 *             MSInfo split), Copy (the English support report on the clipboard), OK.
 *
 * Primary sources: Microsoft, "Windows Interface Guidelines for Software Design" (tab controls,
 * property sheets, default and focused command buttons, keyboard interface: Tab, Shift+Tab,
 * Ctrl+Tab and Ctrl+Shift+Tab move between pages, mnemonics); Windows 98 Resource Kit, chapter 27
 * "Troubleshooting Tools", Table 27.1 (Microsoft System Information is the detailed report; the
 * About page keeps the short summary). Layout is derived from the font metrics and the translated
 * labels, never from fixed English widths. */
struct credit { unsigned char group; const char *name, *version, *licence; };
#define CREDIT(group, name, version, licence) {group, name, version, licence},
static const struct credit credits_list[] = {
#include "credits.inc"
};
#undef CREDIT
static const char *const credit_groups[] = {CREDIT_GROUPS};
#define CREDIT_COUNT (sizeof(credits_list) / sizeof(credits_list[0]))
#define CREDIT_GROUP_COUNT (sizeof(credit_groups) / sizeof(credit_groups[0]))
#define CREDIT_ROWS (CREDIT_COUNT + CREDIT_GROUP_COUNT)

enum { ABOUT_GENERAL, ABOUT_CREDITS, ABOUT_LICENCES, ABOUT_TABS };
enum { ABOUT_FOCUS_TABS, ABOUT_FOCUS_SYSINFO, ABOUT_FOCUS_COPY, ABOUT_FOCUS_LICENCES, ABOUT_FOCUS_OK, ABOUT_FOCUS_COUNT };
static const char *const about_tabs[ABOUT_TABS] = {N_("General"), N_("Credits"), N_("Licenses")};
#define ABOUT_WIDTH 540
#define ABOUT_BAND 88
#define ABOUT_PORTRAIT 72
#define ABOUT_PAD 12
#define ABOUT_FACT_ROWS 8
#define ABOUT_SCROLL_W 14

/* fx-l10nfit: a tab is 76 px (the English labels) or as wide as its label in the bold face plus the
 * toolkit's 18 px ("Riconoscimenti"); the tabs follow one another. */
static int about_tab_width(int k)
{ int w = du_text_width_font(desk_theme->font_bold, _(about_tabs[k])) + 18; return w > 76 ? w : 76; }
static struct desk_box about_tab(struct desk_box content, int k)
{
    int x = content.x + 10;
    for (int i = 0; i < k; i++) x += about_tab_width(i);
    return (struct desk_box){x, content.y + 8, about_tab_width(k), DU_TAB_H};
}
/* The page panel's height for the General page at the current font: 1 px edge, band, dedication
 * (two lines), summary group (caption + rows) and the margins between them. */
/* The band is 88 px at the standard font and grows with the name, tagline and version stack of a larger one. */
static int about_band_height(void)
{
    int L = line_h(), stack = desk_font_line(desk_theme->font_large) + 4 + L + 4 + L + 16;
    int band = desk_scale(ABOUT_BAND);   /* the band and the portrait follow the DPI setting like the window's width */
    return stack > band ? stack : band;
}
static int about_page_height(void)
{
    int L = line_h();
    return 1 + about_band_height() + 10 + 2 * L + 8 + (L / 2 + 10 + ABOUT_FACT_ROWS * (L + 3) + 8) + 6 + 1;
}
static int about_content_height(void) { return 27 + about_page_height() + 42; }
struct about_layout {
    struct desk_box page, band, portrait, dedication, group, intro, header, view, bottom, sysinfo, copy, licences, ok;
    int rows, label_w, name_w;
};
static int about_button_width(const char *label)
{ int w = du_label_width(label) + 24; return w < 75 ? 75 : w; }
static struct desk_box about_page_box(struct desk_box content)
{ return (struct desk_box){content.x + 8, content.y + 8 + DU_TAB_H - 1, content.w - 16, content.h - 27 - 42}; }
/* Width of the widest text of a column in the current UI font, cached per font. */
/* The two version fields that are words, not numbers, in the credits data (credits.inc). */
static const char *about_version_text(const char *version)
{
    if (!strcmp(version, "this release")) return _("this release");
    if (!strcmp(version, "see fonts")) return _("see fonts");
    return version;
}
static int about_column_width(int which)
{
    static int cache[3], cached_font = -1;
    int font = desk_theme->font_ui;
    if (cached_font != font) { memset(cache, 0, sizeof(cache)); cached_font = font; }
    if (!cache[which]) {
        int w = 0;
        for (unsigned k = 0; k < CREDIT_COUNT; k++) {
            const char *s = which == 0 ? credits_list[k].name : which == 1 ? about_version_text(credits_list[k].version) : credits_list[k].licence;
            int t = du_text_width(s); if (t > w) w = t;
        }
        cache[which] = w;
    }
    return cache[which];
}
static void about_layout(struct desk_box content, struct about_layout *g)
{
    int L = line_h();
    memset(g, 0, sizeof(*g));
    g->page = about_page_box(content);
    struct desk_box p = g->page;
    /* General */
    g->band = (struct desk_box){p.x + 1, p.y + 1, p.w - 2, about_band_height()};
    int portrait = desk_scale(ABOUT_PORTRAIT);
    g->portrait = (struct desk_box){g->band.x + 16, g->band.y + (g->band.h - portrait) / 2, portrait, portrait};
    g->dedication = (struct desk_box){p.x + ABOUT_PAD, g->band.y + g->band.h + 10, p.w - 2 * ABOUT_PAD, 2 * L};
    int gy = g->dedication.y + g->dedication.h + 8;
    g->group = (struct desk_box){p.x + ABOUT_PAD, gy, p.w - 2 * ABOUT_PAD, p.y + p.h - 6 - 1 - gy};
    static const char *const labels[ABOUT_FACT_ROWS] = {N_("Processor:"), N_("Memory:"), N_("Display adapter:"), N_("Screen mode:"),
                                                        N_("Sound:"), N_("Network:"), N_("Disk space (C:):"), N_("Up time:")};
    for (int k = 0; k < ABOUT_FACT_ROWS; k++) { int w = du_text_width(_(labels[k])); if (w > g->label_w) g->label_w = w; }
    /* Credits and Licences */
    g->intro = (struct desk_box){p.x + ABOUT_PAD, p.y + 10, p.w - 2 * ABOUT_PAD, 2 * L};
    g->header = (struct desk_box){p.x + ABOUT_PAD, g->intro.y + g->intro.h + 6, p.w - 2 * ABOUT_PAD, L + 4};
    /* The row under the lists holds a button (23 px) beside a two-line hint on Licences: it is as tall as the hint, so a larger
     * font (higher DPI) never pushes the hint into the list above. */
    int bottom_h = 2 * L > 23 ? 2 * L : 23;
    g->bottom = (struct desk_box){p.x + ABOUT_PAD, p.y + p.h - 10 - bottom_h, p.w - 2 * ABOUT_PAD, bottom_h};
    int top = g->header.y + g->header.h;
    g->view = (struct desk_box){g->header.x, top, g->header.w, g->bottom.y - 8 - top};
    g->rows = (g->view.h - 4) / L;
    g->name_w = about_column_width(0) + 12;
    /* Buttons under the page: System Information and Copy at the left, OK at the right. */
    int by = content.y + content.h - 33;
    int sw = about_button_width(_("&System Information...")), cw = about_button_width(_("&Copy"));
    g->sysinfo = (struct desk_box){content.x + 10, by, sw, 23};
    g->copy = (struct desk_box){g->sysinfo.x + sw + 6, by, cw, 23};
    g->ok = (struct desk_box){content.x + content.w - 10 - 75, by, 75, 23};
    g->licences = (struct desk_box){g->bottom.x, g->bottom.y + (bottom_h - 23) / 2, about_button_width(_("&License files...")), 23};
}
static int about_scroll_max(struct desk_box content)
{
    struct about_layout g; about_layout(content, &g);
    return (int)CREDIT_ROWS > g.rows ? (int)CREDIT_ROWS - g.rows : 0;
}
static void about_scroll_to(struct desktop *d, int index, int row)
{
    struct desk_box content = desk_content(&d->clients[index]);
    int max = about_scroll_max(content);
    row = row < 0 ? 0 : row > max ? max : row;
    if (row == d->sh.about_scroll) return;
    d->sh.about_scroll = row;
    damage(d, desk_outer(&d->clients[index]));
}
static void about_select_tab(struct desktop *d, int index, int tab)
{
    tab = (tab % ABOUT_TABS + ABOUT_TABS) % ABOUT_TABS;
    if (tab == d->sh.about_tab) return;
    d->sh.about_tab = tab; d->sh.about_scroll = 0; d->sh.about_copied = 0;
    if (d->sh.about_focus == ABOUT_FOCUS_LICENCES && tab != ABOUT_LICENCES) d->sh.about_focus = ABOUT_FOCUS_TABS;
    damage(d, desk_outer(&d->clients[index]));
}
static void about_open_licences(struct desktop *d)
{
    if (desk_task_launch(d, "files", "/system/licenses") < 0)
        desk_shell_message(d, _("Licenses"), _("Files could not be started.\n\nThe notices are in the system Licenses folder."), 1);
}
static void about_system_information(struct desktop *d) { launch_named(d, "sysinfo", NULL); }
/* "1.0.0 Beta 1" (the build's version_display: ciuki_version_name of the kernel's SemVer) and, when the kernel
 * knows it, the build number: "Version 1.0.0 Beta 1 (build 5768)". */
static void about_version_line(const struct desktop *d, char *out, size_t cap)
{
    char human[96];
    ciuki_version_name(human, sizeof(human), d->version);
    if (d->sh.about.build_number) snprintf(out, cap, _("Version %s (build %u)"), human, d->sh.about.build_number);
    else snprintf(out, cap, _("Version %s"), human);
}
/* The window title: "About CiukiOS", or "About <program>" for a program's own About. */
static void about_title(const struct desktop *d, char *out, size_t cap)
{
    if (d->sh.about_app.active) snprintf(out, cap, _("About %s"), d->sh.about_app.name);
    else snprintf(out, cap, "%s", _("About CiukiOS"));
}
/* The support report goes to the clipboard in English whatever the UI language. */
static void about_copy(struct desktop *d, int index)
{
    char product[160], text[1536], human[96];
    ciuki_version_name(human, sizeof(human), d->version);
    snprintf(product, sizeof(product), "CiukiOS %s", human);   /* l10n-ignore: product name and version */
    size_t n = about_report(text, sizeof(text), &d->sh.about, product, d->build_identity, d->width, d->height, d->now_ns,
                            d->sh.about_app.active ? d->sh.about_app.name : NULL);
    if (!n || du_clipboard_set_n(text, n)) desk_shell_message(d, _("Copy"), _("The information could not be copied to the clipboard."), 1);
    else d->sh.about_copied = 1;
    damage(d, desk_outer(&d->clients[index]));
}
static void about_activate(struct desktop *d, int index, int control)
{
    if (control == ABOUT_FOCUS_SYSINFO) about_system_information(d);
    else if (control == ABOUT_FOCUS_COPY) about_copy(d, index);
    else if (control == ABOUT_FOCUS_LICENCES) about_open_licences(d);
    else desk_request_close(d, index);
}
static int about_focus_present(const struct desktop *d, int control)
{ return control != ABOUT_FOCUS_LICENCES || d->sh.about_tab == ABOUT_LICENCES; }

/* ---- painting ---------------------------------------------------------------------------------- */
static void about_tab_strip(struct du_canvas *c, struct desk_box content, int active, int focused)
{
    /* The toolkit's tab control (widgets.c draw_tabs) on the fixed About tabs. */
    const struct desk_theme *t = desk_theme;
    int platinum = t->control_style == DESK_CONTROLS_PLATINUM, base = content.y + 8 + DU_TAB_H - 1;
    for (int k = 0; k < ABOUT_TABS; k++) {
        struct desk_box tb = about_tab(content, k);
        int sel = k == active;
        struct du_rect r = {tb.x - (sel ? 2 : 0), tb.y + (sel ? 0 : 2), tb.w + (sel ? 4 : 0), DU_TAB_H - (sel ? 0 : 2)};
        if (platinum) {
            struct desk_paint p = painter(c);
            desk_paint_vgradient(&p, r.x + 1, r.y + 1, r.w - 2, r.h - 1, sel ? t->face_top : desk_mix(DU_SHADOW, t->face_top, 50),
                                 sel ? DU_FACE : desk_mix(DU_SHADOW, t->face_bottom, 60));
            uint32_t edge = desk_mix(t->outline, DU_FACE, 150);
            du_hline(c, r.x + 2, r.y, r.w - 4, edge); du_vline(c, r.x, r.y + 2, r.h - 2, edge); du_vline(c, r.x + r.w - 1, r.y + 2, r.h - 2, edge);
            du_fill(c, (struct du_rect){r.x + 1, r.y + 1, 1, 1}, edge); du_fill(c, (struct du_rect){r.x + r.w - 2, r.y + 1, 1, 1}, edge);
            du_hline(c, r.x + 2, r.y + 1, r.w - 4, DU_HILITE); du_vline(c, r.x + 1, r.y + 2, r.h - 2, DU_HILITE);
            if (sel) { du_hline(c, r.x + 1, base, r.w - 2, DU_FACE); du_hline(c, r.x + 3, r.y + 1, r.w - 6, t->accent); }
        } else {
            du_fill(c, r, DU_FACE);
            du_hline(c, r.x + 2, r.y, r.w - 4, DU_HILITE); du_vline(c, r.x, r.y + 2, r.h - 2, DU_HILITE);
            du_fill(c, (struct du_rect){r.x + 1, r.y + 1, 1, 1}, DU_HILITE);
            du_vline(c, r.x + r.w - 1, r.y + 2, r.h - 2, DU_DARK); du_vline(c, r.x + r.w - 2, r.y + 1, r.h - 1, DU_SHADOW);
            if (sel) du_hline(c, r.x + 1, base, r.w - 3, DU_FACE);
        }
        int font = sel ? t->font_bold : t->font_ui, tw = du_text_width_font(font, _(about_tabs[k]));
        if (tw + 6 > tb.w) DESK_TEXT_AUDIT("box:tabs", _(about_tabs[k]), (size_t)-1, tb.x, tb.y, tw + 6, DU_TAB_H, tb.x, tb.y, tb.w, DU_TAB_H);
        int ty = r.y + (DU_TAB_H - 2 - DU_GLYPH_H) / 2 + (sel ? 1 : 0);
        du_text_font(c, font, r.x + (r.w - tw) / 2, ty, _(about_tabs[k]), SH_INK);
        if (sel && focused) du_focus_ring(c, (struct du_rect){r.x + (r.w - tw) / 2 - 3, ty - 2, tw + 6, DU_GLYPH_H + 4});
    }
}
/* The approved portrait, box-filtered (deterministic area average of the exact 256 x 256 asset).
 * fx-deskopen: the filtered image is kept for its size and source, and each paint copies only the
 * rows and columns inside the canvas clip. Before, every paint of any part of the About window
 * (each damaged box: a caption band, a slice) filtered the whole portrait again: about 65,000
 * source reads and one clipped fill per output pixel (0.15 ms on the host per band row, several a
 * frame; 44-111 ms frames on the T23, upd12h). */
static struct { const uint32_t *src; int w, h; uint32_t *pixels; } about_portrait_cache;
static void about_portrait(struct du_canvas *c, const uint32_t *src, struct desk_box b)
{
    if (b.w <= 0 || b.h <= 0 || b.w > DESK_PORTRAIT_SIZE * 4 || b.h > DESK_PORTRAIT_SIZE * 4) return;
    if (about_portrait_cache.src != src || about_portrait_cache.w != b.w || about_portrait_cache.h != b.h || !about_portrait_cache.pixels) {
        uint32_t *pixels = realloc(about_portrait_cache.pixels, (size_t)b.w * (size_t)b.h * 4u);
        if (!pixels) return;
        for (int y = 0; y < b.h; y++) {
            int y0 = y * DESK_PORTRAIT_SIZE / b.h, y1 = (y + 1) * DESK_PORTRAIT_SIZE / b.h;
            for (int x = 0; x < b.w; x++) {
                int x0 = x * DESK_PORTRAIT_SIZE / b.w, x1 = (x + 1) * DESK_PORTRAIT_SIZE / b.w;
                uint32_t r = 0, g = 0, bl = 0, n = 0;
                for (int yy = y0; yy < y1; yy++) for (int xx = x0; xx < x1; xx++) {
                    uint32_t v = src[yy * DESK_PORTRAIT_SIZE + xx];
                    r += (v >> 16) & 255; g += (v >> 8) & 255; bl += v & 255; n++;
                }
                pixels[(size_t)y * (size_t)b.w + (size_t)x] = n ? (r / n) << 16 | (g / n) << 8 | bl / n : 0;
            }
        }
        about_portrait_cache.src = src; about_portrait_cache.w = b.w; about_portrait_cache.h = b.h; about_portrait_cache.pixels = pixels;
    }
    struct du_rect v = du_intersection(du_intersection(c->clip, (struct du_rect){0, 0, c->width, c->height}), (struct du_rect){b.x, b.y, b.w, b.h});
    if (v.w <= 0 || v.h <= 0) return;
    for (int y = v.y; y < v.y + v.h; y++)
        memcpy(c->pixels + (size_t)y * (size_t)c->width + (size_t)v.x,
               about_portrait_cache.pixels + (size_t)(y - b.y) * (size_t)b.w + (size_t)(v.x - b.x), (size_t)v.w * 4u);
}
static void about_size_value(char *out, size_t cap, uint64_t bytes)
{
    unsigned whole, tenth; int unit;
    about_size_parts(bytes, &whole, &tenth, &unit);
    /* The user's decimal separator (Regional Settings), as Files and every size (upd13 self-test: "56.2 GB"). */
    if (unit == ABOUT_UNIT_GB) snprintf(out, cap, _("%u%s%u GB"), whole, CIUKI_SIZEFMT_DECIMAL(), tenth);
    else if (unit == ABOUT_UNIT_MB) snprintf(out, cap, _("%u MB"), whole);
    else snprintf(out, cap, _("%u KB"), whole);
}
/* fx-deskaccel round 5: the Up time value cell of the General page (the last fact row, laid out
 * as about_general_page does), the only pixels the per-second repaint changes; empty when a
 * clamped window drops that row. Damaging the whole content every second recomposed 540x393
 * pixels a second and, during a drag, cancelled that motion's engine copy (more than half of
 * the carried window damaged, client.c desk_move). */
static struct desk_box about_uptime_cell(struct desk_box content)
{
    struct about_layout g; about_layout(content, &g);
    int L = line_h();
    int32_t lx = g.group.x + 14, vx = lx + g.label_w + 10, vw = g.group.x + g.group.w - 12 - vx;
    int32_t ry = g.group.y + L / 2 + 10 + (ABOUT_FACT_ROWS - 1) * (L + 3);
    if (vw <= 0 || ry + L > g.group.y + g.group.h - 4) return (struct desk_box){0, 0, 0, 0};
    return (struct desk_box){vx, ry - 2, vw, L + 5};
}
static void about_general_page(struct desktop *d, struct du_canvas *c, const struct about_layout *g)
{
    const struct desk_theme *t = desk_theme;
    const struct about_facts *f = &d->sh.about;
    int L = line_h();
    /* Header band: Ciuki Blue (the title gradient). CiukiOS: the portrait, name, tagline and version. A program's own
     * About (Windows 98 ShellAbout): its icon, its name and its own lines; CiukiOS's version moves below the band. */
    const struct about_app *app = d->sh.about_app.active ? &d->sh.about_app : NULL;
    struct desk_paint p = painter(c);
    desk_paint_hgradient(&p, g->band.x, g->band.y, g->band.w, g->band.h, t->title[0], t->title[1]);
    du_hline(c, g->band.x, g->band.y + g->band.h - 1, g->band.w, desk_mix(t->outline, t->title[0], 140));
    if (!app && d->portrait) {
        du_outline(c, (struct du_rect){g->portrait.x - 1, g->portrait.y - 1, g->portrait.w + 2, g->portrait.h + 2}, desk_mix(0xffffffu, t->title[0], 150));
        about_portrait(c, d->portrait, g->portrait);
    } else if (app) {
        int size = app->has_pixels ? 32 : 48;
        const uint32_t *pixels = app->has_pixels ? app->pixels : desk_shell_icon(app->icon, 48);
        if (pixels) du_icon_blit(c, g->portrait.x + (g->portrait.w - size) / 2, g->portrait.y + (g->portrait.h - size) / 2, pixels, size, DU_ICON_NORMAL);
    }
    int32_t tx = g->portrait.x + g->portrait.w + 16, tw = g->band.x + g->band.w - tx - 12;
    char line[200];
    about_version_line(d, line, sizeof(line));
    int name_h = desk_font_line(t->font_large);
    int stack = name_h + 4 + L + 4 + L, y = g->band.y + (g->band.h - stack) / 2;
    static const char tagline[] = "Classic computing, one woof at a time.";   /* l10n-ignore: the tagline stays English (owner 2026-10-12) */
    if (app) {
        char first[ABOUT_APP_TEXT], second[ABOUT_APP_TEXT];
        const char *eol = strchr(app->text, '\n');
        size_t n = eol ? (size_t)(eol - app->text) : strlen(app->text);
        snprintf(first, sizeof(first), "%.*s", (int)n, app->text);
        snprintf(second, sizeof(second), "%s", eol ? eol + 1 : "");
        du_text_font(c, t->font_large, tx, y, app->name, t->title_text);
        if (du_text_width_font(t->font_large, app->name) > tw) DESK_TEXT_AUDIT("box:about-program", app->name, (size_t)-1, tx, y, du_text_width_font(t->font_large, app->name), name_h, tx, y, tw, name_h);
        y += name_h + 4;
        du_text_fit(c, tx, y, tw, first, t->title_text);
        y += L + 4;
        du_text_fit(c, tx, y, tw, second, t->title_text);
    } else {
        du_text_font(c, t->font_large, tx, y, "CiukiOS", t->title_text);   /* l10n-ignore: product name */
        y += name_h + 4;
        if (du_text_width(tagline) > tw) DESK_TEXT_AUDIT("box:about-tagline", tagline, (size_t)-1, tx, y, du_text_width(tagline), L, tx, y, tw, L);
        du_text(c, tx, y, tagline, t->title_text);
        y += L + 4;
        if (du_text_width_font(t->font_bold, line) > tw) DESK_TEXT_AUDIT("box:about-version", line, (size_t)-1, tx, y, du_text_width_font(t->font_bold, line), L, tx, y, tw, L);
        du_text_font(c, t->font_bold, tx, y, line, t->title_text);
    }
    /* CiukiOS: the dedication to Ciuki. A program: the system it runs on. */
    struct du_rect dr = {g->dedication.x, g->dedication.y, g->dedication.w, g->dedication.h};
    if (app) {
        char system[320];
        snprintf(system, sizeof(system), "CiukiOS - %s\n%s", line, tagline);   /* l10n-ignore: product name, version line and tagline */
        if (du_text_wrap(NULL, dr, system, SH_INK) > 2) DESK_TEXT_AUDIT("box:about-system", system, (size_t)-1, dr.x, dr.y, dr.w, 3 * L, dr.x, dr.y, dr.w, dr.h);
        du_text_wrap(c, dr, system, SH_INK);
    } else {
        const char *dedication = _("Dedicated to Ciuki, in loving memory.\nYour memory lives on every time this system starts.");
        if (du_text_wrap(NULL, dr, dedication, SH_INK) > 2) DESK_TEXT_AUDIT("box:about-dedication", dedication, (size_t)-1, dr.x, dr.y, dr.w, 3 * L, dr.x, dr.y, dr.w, dr.h);
        du_text_wrap(c, dr, dedication, SH_INK);
    }
    /* The summary: an etched group, label column and value column. */
    struct du_rect gb = {g->group.x, g->group.y + L / 2, g->group.w, g->group.h - L / 2};
    du_edge(c, gb, DU_ETCHED);
    const char *caption = _("Your computer");
    int cw = bold_width(caption);
    du_fill(c, (struct du_rect){g->group.x + 10, g->group.y, cw + 8, L}, SH_FACE);
    bold(c, g->group.x + 14, g->group.y + 1, caption, SH_INK);
    if (d->sh.about_copied) {
        const char *done = _("Copied to the clipboard.");
        int dw = du_text_width(done);
        du_fill(c, (struct du_rect){g->group.x + g->group.w - 14 - dw - 4, g->group.y, dw + 8, L}, SH_FACE);
        du_text(c, g->group.x + g->group.w - 14 - dw, g->group.y + 1, done, DU_GRAY);
    }
    char value[ABOUT_NAME + 40], size_a[40], size_b[40], up[40];
    const char *none = _("Not detected");
    static const char *const labels[ABOUT_FACT_ROWS] = {N_("Processor:"), N_("Memory:"), N_("Display adapter:"), N_("Screen mode:"),
                                                        N_("Sound:"), N_("Network:"), N_("Disk space (C:):"), N_("Up time:")};
    int32_t lx = g->group.x + 14, vx = lx + g->label_w + 10, vw = g->group.x + g->group.w - 12 - vx, ry = g->group.y + L / 2 + 10;
    for (int k = 0; k < ABOUT_FACT_ROWS; k++, ry += L + 3) {
        if (ry + L > g->group.y + g->group.h - 4) break;   /* a window clamped by a tiny screen drops rows, never overdraws */
        const char *text = value; uint32_t ink = SH_INK;
        value[0] = 0;
        switch (k) {
        case 0: text = f->cpu[0] ? f->cpu : none; break;
        case 1:
            if (!f->memory_valid) { text = _("Unknown"); ink = DU_GRAY; break; }
            about_size_value(size_a, sizeof(size_a), desk_ram_figure_kb(f->memory_total_k) * 1024); about_size_value(size_b, sizeof(size_b), f->memory_free_k * 1024);
            snprintf(value, sizeof(value), _("%s RAM, %s free"), size_a, size_b);
            break;
        case 2: text = f->adapter[0] ? f->adapter : none; break;
        case 3: snprintf(value, sizeof(value), _("%u x %u pixels, %u-bit color"), (unsigned)d->width, (unsigned)d->height, f->bpp ? f->bpp : 32u); break;
        case 4: text = f->sound[0] ? f->sound : none; break;
        case 5: text = f->network[0] ? f->network : none; break;
        case 6:
            about_size_value(size_a, sizeof(size_a), f->disk_free); about_size_value(size_b, sizeof(size_b), f->disk_total);
            if (f->disk_state == ABOUT_DISK_KNOWN) snprintf(value, sizeof(value), _("%s free of %s"), size_a, size_b);
            else if (f->disk_state == ABOUT_DISK_COUNTING) snprintf(value, sizeof(value), _("%s, counting free space..."), size_b);
            else { text = _("Unknown"); ink = DU_GRAY; }
            break;
        default:
            /* fx-deskaccel round 5 (window-model gate, engine run 2 step 142): the up time is
             * painted only from a read summary and at the second desk_shell_reconcile last
             * damaged the window for (d->about_windows); before the read it ticked with the
             * desktop clock without any damage, so a partial repaint (pointer, hover) showed
             * a newer second than the rest of the row. */
            if (!f->uptime_ns) { text = _("Unknown"); ink = DU_GRAY; break; }
            about_uptime_text(up, sizeof(up), d->about_windows >= 0 ? (uint32_t)d->about_windows : about_uptime(f, d->now_ns));
            text = up; break;
        }
        if (text == none) ink = DU_GRAY;
        du_text(c, lx, ry, _(labels[k]), t->dark);
        du_text_fit(c, vx, ry, vw, text, ink);
    }
}
static void about_column_headers(struct du_canvas *c, const struct about_layout *g, int tab, int32_t *second_x)
{
    const struct desk_theme *t = desk_theme;
    struct du_rect h = {g->header.x, g->header.y, g->header.w, g->header.h};
    struct desk_paint p = painter(c);
    desk_paint_vgradient(&p, h.x, h.y, h.w, h.h, t->face_top, t->face_bottom);
    du_outline(c, h, desk_mix(t->outline, DU_FACE, 150));
    *second_x = g->view.x + 6 + g->name_w + 12;
    bold(c, g->view.x + 6, h.y + 3, _("Component"), SH_INK);
    bold(c, *second_x, h.y + 3, tab == ABOUT_CREDITS ? _("Version") : _("License"), SH_INK);
}
static void about_list_page(struct desktop *d, struct du_canvas *c, struct desk_box content, const struct about_layout *g)
{
    const struct desk_theme *t = desk_theme;
    int L = line_h(), tab = d->sh.about_tab;
    const char *intro = tab == ABOUT_CREDITS ?
        _("CiukiOS stands on the work of many projects. Thank you to everyone who built the software below.") :
        _("CiukiOS and its programs are free software. Each component below keeps its own license; the full notices are in the license files.");
    struct du_rect ir = {g->intro.x, g->intro.y, g->intro.w, g->intro.h};
    if (du_text_wrap(NULL, ir, intro, SH_INK) > 2) DESK_TEXT_AUDIT("box:about-intro", intro, (size_t)-1, ir.x, ir.y, ir.w, 3 * L, ir.x, ir.y, ir.w, ir.h);
    du_text_wrap(c, ir, intro, SH_INK);
    int32_t second_x;
    about_column_headers(c, g, tab, &second_x);
    du_well(c, (struct du_rect){g->view.x, g->view.y, g->view.w, g->view.h}, SH_WINDOW);
    int32_t name_x = g->view.x + 6, text_right = g->view.x + g->view.w - ABOUT_SCROLL_W - 4;
    int skip = d->sh.about_scroll, row = 0, shown = 0;
    int32_t ly0 = g->view.y + 2;
    for (unsigned grp = 0; grp < CREDIT_GROUP_COUNT && shown < g->rows; grp++) {
        if (row++ >= skip) { bold(c, name_x, ly0 + shown * L + 1, _(credit_groups[grp]), t->select); shown++; }
        for (unsigned k = 0; k < CREDIT_COUNT && shown < g->rows; k++) {
            if (credits_list[k].group != grp) continue;
            if (row++ < skip) continue;
            int32_t ly = ly0 + shown * L + 1;
            const char *second = tab == ABOUT_CREDITS ? about_version_text(credits_list[k].version) : credits_list[k].licence;
            du_text_fit(c, name_x + 8, ly, second_x - name_x - 8 - 8, credits_list[k].name, SH_INK);
            du_text_fit(c, second_x, ly, text_right - second_x, second, tab == ABOUT_CREDITS ? t->dark : SH_INK);
            shown++;
        }
    }
    int max = about_scroll_max(content);
    if (max > 0) {   /* scroll bar: track and raised thumb */
        struct du_rect track = {g->view.x + g->view.w - ABOUT_SCROLL_W - 1, g->view.y + 1, ABOUT_SCROLL_W, g->view.h - 2};
        du_fill(c, track, desk_mix(DU_SHADOW, DU_FACE, 60));
        int th = track.h * g->rows / (int)CREDIT_ROWS; if (th < 16) th = 16;
        int ty = (track.h - th) * d->sh.about_scroll / max;
        struct du_rect thumb = {track.x, track.y + ty, track.w, th};
        du_fill(c, thumb, SH_FACE);
        du_raised(c, thumb, 0, 0);
    }
    if (tab == ABOUT_LICENCES) {
        push_button(c, g->licences, _("&License files..."), 0);
        if (d->sh.about_focus == ABOUT_FOCUS_LICENCES) du_focus_ring(c, (struct du_rect){g->licences.x + 3, g->licences.y + 3, g->licences.w - 6, g->licences.h - 6});
        int32_t hx = g->licences.x + g->licences.w + 10, hw = g->bottom.x + g->bottom.w - hx;
        const char *hint = _("The Ciuki portrait is a separate project asset, not part of the Public Domain Tango icons.");
        struct du_rect hr = {hx, g->bottom.y + (g->bottom.h - 2 * L) / 2, hw, 2 * L};
        if (du_text_wrap(NULL, hr, hint, DU_GRAY) > 2) DESK_TEXT_AUDIT("box:about-hint", hint, (size_t)-1, hr.x, hr.y, hr.w, 3 * L, hr.x, hr.y, hr.w, hr.h);
        du_text_wrap(c, hr, hint, DU_GRAY);
    } else {
        const char *copyright = _("Copyright Alcybercloud.it and the CiukiOS contributors.");
        if (du_text_width(copyright) > g->bottom.w) DESK_TEXT_AUDIT("box:about-copyright", copyright, (size_t)-1, g->bottom.x, g->bottom.y, du_text_width(copyright), L, g->bottom.x, g->bottom.y, g->bottom.w, L);
        du_text(c, g->bottom.x, g->bottom.y + (g->bottom.h - DU_GLYPH_H) / 2, copyright, DU_GRAY);
    }
}
static void about_page(struct desktop *d, struct du_canvas *c, struct desk_box content)
{
    const struct desk_theme *t = desk_theme;
    int platinum = t->control_style == DESK_CONTROLS_PLATINUM;
    struct about_layout g; about_layout(content, &g);
    struct desk_box page = g.page;
    du_fill(c, R(page), SH_FACE);
    if (platinum) {
        du_outline(c, R(page), desk_mix(t->outline, DU_FACE, 150));
        du_hline(c, page.x + 1, page.y + 1, page.w - 2, DU_HILITE); du_vline(c, page.x + 1, page.y + 1, page.h - 2, DU_HILITE);
    } else {
        du_hline(c, page.x, page.y, page.w, DU_HILITE); du_vline(c, page.x, page.y, page.h, DU_HILITE);
        du_vline(c, page.x + page.w - 1, page.y, page.h, DU_DARK); du_vline(c, page.x + page.w - 2, page.y + 1, page.h - 2, DU_SHADOW);
        du_hline(c, page.x, page.y + page.h - 1, page.w, DU_DARK); du_hline(c, page.x + 1, page.y + page.h - 2, page.w - 2, DU_SHADOW);
    }
    about_tab_strip(c, content, d->sh.about_tab, d->sh.about_focus == ABOUT_FOCUS_TABS);
    if (d->sh.about_tab == ABOUT_GENERAL) about_general_page(d, c, &g);
    else about_list_page(d, c, content, &g);
    /* Command buttons: the focused one is the default (Windows), else OK. */
    int focus = d->sh.about_focus;
    int def_sysinfo = focus == ABOUT_FOCUS_SYSINFO, def_copy = focus == ABOUT_FOCUS_COPY;
    push_button(c, g.sysinfo, _("&System Information..."), def_sysinfo);
    push_button(c, g.copy, _("&Copy"), def_copy);
    push_button(c, g.ok, _("OK"), !def_sysinfo && !def_copy && focus != ABOUT_FOCUS_LICENCES);
    struct desk_box fb = focus == ABOUT_FOCUS_SYSINFO ? g.sysinfo : focus == ABOUT_FOCUS_COPY ? g.copy : focus == ABOUT_FOCUS_OK ? g.ok : (struct desk_box){0, 0, 0, 0};
    if (fb.w) du_focus_ring(c, (struct du_rect){fb.x + 3, fb.y + 3, fb.w - 6, fb.h - 6});
}

/* ---- input ------------------------------------------------------------------------------------- */
/* fx-animoff: a change of the focused control moves the default-button
 * frame and the focus ring (about_paint): the tab strip, the command
 * buttons and the licence button are repainted. The mouse and access-key
 * paths changed about_focus without any damage; a click was covered only
 * by the whole-window repaint that every activation click used to cause. */
static void about_set_focus(struct desktop *d, int index, int control)
{
    if (d->sh.about_focus == control) return;
    d->sh.about_focus = control;
    struct desk_box content = desk_content(&d->clients[index]);
    struct about_layout g; about_layout(content, &g);
    for (int k = 0; k < ABOUT_TABS; k++) damage(d, about_tab(content, k));
    damage(d, g.sysinfo); damage(d, g.copy); damage(d, g.ok);
    if (d->sh.about_tab == ABOUT_LICENCES) damage(d, g.licences);
}
/* Returns 1 when the click was handled (the window swallows every click). */
static int about_click(struct desktop *d, int index, struct desk_box content, int x, int y)
{
    struct about_layout g; about_layout(content, &g);
    for (int k = 0; k < ABOUT_TABS; k++)
        if (desk_contains(about_tab(content, k), x, y)) { d->sh.about_focus = ABOUT_FOCUS_TABS; about_select_tab(d, index, k); damage(d, desk_outer(&d->clients[index])); return 1; }
    if (desk_contains(g.sysinfo, x, y)) { about_set_focus(d, index, ABOUT_FOCUS_SYSINFO); about_activate(d, index, ABOUT_FOCUS_SYSINFO); return 1; }
    if (desk_contains(g.copy, x, y)) { about_set_focus(d, index, ABOUT_FOCUS_COPY); about_activate(d, index, ABOUT_FOCUS_COPY); return 1; }
    if (desk_contains(g.ok, x, y)) { desk_request_close(d, index); return 1; }
    if (d->sh.about_tab == ABOUT_LICENCES && desk_contains(g.licences, x, y)) { about_set_focus(d, index, ABOUT_FOCUS_LICENCES); about_open_licences(d); return 1; }
    if (d->sh.about_tab != ABOUT_GENERAL && desk_contains(g.view, x, y) && x >= g.view.x + g.view.w - ABOUT_SCROLL_W - 1) {
        int max = about_scroll_max(content), span = g.view.h > 2 ? g.view.h - 2 : 1;
        about_scroll_to(d, index, max ? (y - g.view.y - 1) * (max + g.rows) / span - g.rows / 2 : 0);   /* the thumb centres on the click */
    }
    return 1;
}
/* The rectangle of an About control, for the host tests (control: ABOUT_CTL_*); empty when no About window is open. */
struct desk_box desk_about_control(const struct desktop *d, int control)
{
    struct desk_box none = {0, 0, 0, 0};
    if (!d || d->about < 0 || !d->clients[d->about].window) return none;
    struct desk_box content = desk_content(&d->clients[d->about]);
    struct about_layout g; about_layout(content, &g);
    if (control >= ABOUT_CTL_TAB && control < ABOUT_CTL_TAB + ABOUT_TABS) return about_tab(content, control - ABOUT_CTL_TAB);
    switch (control) {
    case ABOUT_CTL_SYSINFO: return g.sysinfo;
    case ABOUT_CTL_COPY: return g.copy;
    case ABOUT_CTL_OK: return g.ok;
    case ABOUT_CTL_LICENCES: return g.licences;
    case ABOUT_CTL_LIST: return g.view;
    default: return none;
    }
}
static int about_next_focus(const struct desktop *d, int from, int step)
{
    int k = from;
    do { k = (k + step + ABOUT_FOCUS_COUNT) % ABOUT_FOCUS_COUNT; } while (!about_focus_present(d, k));
    return k;
}
/* One key press; returns 1 (the About window owns the keyboard while it has the focus). */
static int about_key(struct desktop *d, int index, unsigned code)
{
    struct desk_box content = desk_content(&d->clients[index]);
    unsigned mods = d->sh.modifiers;
    if (code == DU_KEY_ESC) { desk_request_close(d, index); return 1; }
    if (code == DU_KEY_ENTER) {
        about_activate(d, index, d->sh.about_focus == ABOUT_FOCUS_TABS ? ABOUT_FOCUS_OK : d->sh.about_focus);
        return 1;
    }
    if (code == DU_KEY_TAB && (mods & DU_CTRL)) { about_select_tab(d, index, d->sh.about_tab + ((mods & DU_SHIFT) ? -1 : 1)); return 1; }
    if ((code == DU_KEY_PGDN || code == DU_KEY_PGUP) && (mods & DU_CTRL)) { about_select_tab(d, index, d->sh.about_tab + (code == DU_KEY_PGUP ? -1 : 1)); return 1; }
    if (code == DU_KEY_TAB) {
        d->sh.about_focus = about_next_focus(d, d->sh.about_focus, (mods & DU_SHIFT) ? -1 : 1);
        damage(d, desk_outer(&d->clients[index]));
        return 1;
    }
    if ((code == DU_KEY_LEFT || code == DU_KEY_RIGHT) && d->sh.about_focus == ABOUT_FOCUS_TABS) {
        about_select_tab(d, index, d->sh.about_tab + (code == DU_KEY_LEFT ? -1 : 1));
        return 1;
    }
    if (d->sh.about_tab != ABOUT_GENERAL && (code == DU_KEY_UP || code == DU_KEY_DOWN || code == DU_KEY_PGUP || code == DU_KEY_PGDN ||
                                              code == DU_KEY_HOME || code == DU_KEY_END)) {
        struct about_layout g; about_layout(content, &g);
        int max = about_scroll_max(content), at = d->sh.about_scroll;
        about_scroll_to(d, index, code == DU_KEY_UP ? at - 1 : code == DU_KEY_DOWN ? at + 1 : code == DU_KEY_PGUP ? at - g.rows + 1 :
                                   code == DU_KEY_PGDN ? at + g.rows - 1 : code == DU_KEY_HOME ? 0 : max);
        return 1;
    }
    if (label_key(_("&System Information..."), code)) { about_set_focus(d, index, ABOUT_FOCUS_SYSINFO); about_activate(d, index, ABOUT_FOCUS_SYSINFO); }
    else if (label_key(_("&Copy"), code)) { about_set_focus(d, index, ABOUT_FOCUS_COPY); about_activate(d, index, ABOUT_FOCUS_COPY); }
    else if (d->sh.about_tab == ABOUT_LICENCES && label_key(_("&License files..."), code)) { about_set_focus(d, index, ABOUT_FOCUS_LICENCES); about_open_licences(d); }
    return 1;
}
