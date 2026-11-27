/* fx-themes: every supplied scheme and theme through the production shell,
 * compositor and libdeskui, and the theme round trip.
 * Host-only review material; never guest evidence. SPDX-License-Identifier: MIT
 *
 *   theme_frames PORTRAIT.xrgb WALLPAPER OUTDIR frames
 *       OUTDIR/<case>-{desktop,dialogs,icons}.ppm for the two skins, each
 *       supplied scheme (Appearance page), Ciuki Blue at 120 DPI and the
 *       High Contrast Black desktop theme (Themes page).
 *   theme_frames PORTRAIT.xrgb WALLPAPER OUTDIR roundtrip
 *       applies each scheme and each supplied theme, returns to Ciuki Blue and
 *       requires the saved settings text and the three frames to equal a
 *       fresh Ciuki Blue; prints one line per check and exits 1 on a failure.
 * THEME_FRAMES_BEFORE builds against the tree before fx-themes (review frames
 * and the same round trip through the functions that tree had). */
#define LOOK_CAPTURE_NO_MAIN
#include "look_capture.c"

enum { F_DESKTOP, F_DIALOGS, F_ICONS, FRAMES };
static const char *const frame_names[FRAMES] = {"desktop", "dialogs", "icons"};
static uint32_t *portrait_pixels;
static uint8_t *wall_data; static size_t wall_size;
static int failures;

static void render(const struct ciuki_settings *cfg, int frame, uint32_t *out)
{
    static uint32_t a[520 * 430], b[440 * 300], c[300 * 200];
    static struct du_ui ua, ub, uc; static struct du_textarea ta;
    struct desktop *d = calloc(1, sizeof(*d)); assert(d);
    desk_init(d, &fake_ops, W, H);
    d->pixels = out; d->portrait = portrait_pixels; d->icon = store_icon; d->realtime_second = 12 * 3600 + 34 * 60 + 56;
    d->sh.cfg = *cfg;
    static const char *const programs[] = {"ciuknote", "demo", "dosbox", "files", "lua", "tasks"};
    for (int i = 0; i < 6; i++) {
        snprintf(d->programs[i].name, sizeof(d->programs[i].name), "%s", programs[i]);
        snprintf(d->programs[i].path, sizeof(d->programs[i].path), "/Programs/%s", programs[i]);
    }
    d->program_count = 6;
    desk_shell_enable(d);
    if (frame == F_ICONS) {
        if (!strcmp(cfg->wallpaper, "/system/wallpapers/Ciuk2.png")) {
            assert(!desk_image_decode(wall_data, wall_size, &d->sh.image));
            assert(!desk_shell_wallpaper_update(d));
        }
        d->sh.icon_selected = 1;
        desk_composite(d, (struct desk_box){0, 0, W, H});
        if (d->sh.image.pixels) desk_image_free(&d->sh.image);
        free(d->sh.wall); free(d);
        return;
    }
    d->sh.cfg.desktop_icons = frame == F_DESKTOP;
    controls(&ua, a, 520, 430);
    note(&ub, &ta, b, 440, 300);
    du_init(&uc, c, 300, 200);
    if (frame == F_DESKTOP) {
        window(d, 2, "Task Manager", c, 300, 200, 600, 70, 0);
        window(d, 1, "notes.txt - CiukNote", b, 440, 300, 572, 340, DESK_APP_NOTE);
        window(d, 0, "Display Properties", a, 520, 430, 136, 60, DESK_APP_FILES);
        desk_collapse(d, 2);
        d->focus = 0;
        du_window_focus(&ub, 0);
    } else {
        static const char *const yes[] = {"&Yes", "&No", "Cancel"};
        du_message(&ua, 9, "Apply Theme", "Switch the desktop to this theme?\nOpen windows repaint at once.",
                   DU_DLG_ICON_QUESTION, yes, 3, 0, 2);
        du_window_focus(&ua, 0);
        window(d, 0, "Display Properties", a, 520, 430, 36, 300, DESK_APP_FILES);
        window(d, 1, "notes.txt - CiukNote", b, 440, 300, 572, 60, DESK_APP_NOTE);
        du_menu_open(&ub, 0, 1);
        desk_menu_open(d, SH_MENU_START, 0, 0);
        d->focus = 1;
    }
    du_render(&ua); du_render(&ub); du_render(&uc);
    desk_composite(d, (struct desk_box){0, 0, W, H});
    du_dialog_close(&ua); du_dialog_close(&ub); du_ta_free(&ta);
    free(d->sh.wall); free(d);
}

static void write_ppm(const uint32_t *pixels, const char *dir, const char *name, const char *what)
{
    char path[512], slug[96]; size_t n = 0;
    for (const char *s = name; *s && n + 1 < sizeof(slug); s++) {
        char ch = (char)(*s >= 'A' && *s <= 'Z' ? *s | 0x20 : *s);
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) slug[n++] = ch;
        else if (n && slug[n - 1] != '-') slug[n++] = '-';
    }
    while (n && slug[n - 1] == '-') n--;
    slug[n] = 0;
    snprintf(path, sizeof(path), "%s/%s-%s.ppm", dir, slug, what);
    FILE *f = fopen(path, "wb"); assert(f);
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int k = 0; k < W * H; k++) {
        unsigned char rgb[3] = {(unsigned char)(pixels[k] >> 16), (unsigned char)(pixels[k] >> 8), (unsigned char)pixels[k]};
        fwrite(rgb, 1, 3, f);
    }
    assert(!fclose(f));
}

static void emit(const struct ciuki_settings *cfg, const char *dir, const char *name)
{
    static uint32_t screen[W * H];
    for (int f = 0; f < FRAMES; f++) { render(cfg, f, screen); write_ppm(screen, dir, name, frame_names[f]); }
    printf("FRAMES %s\n", name);
}

static void scheme_use(struct ciuki_settings *s, int index, int theme_page)
{
#ifdef THEME_FRAMES_BEFORE
    /* apps/control/app.c appearance_event before fx-themes. */
    assert(!cfg_scheme_use(s, ap_builtin_name(index)));
    if (theme_page) {
        strcpy(s->wallpaper, index == 5 ? "/system/wallpapers/Ciuk2.png" : "ciuki");
        s->wallpaper_mode = CFG_WALL_CENTER; s->saver_kind = 1; s->saver_enabled = 1; s->saver_seconds = 600;
        (void)cfg_pointer_select(s, index == 1 || index == 2 ? 1 : 0);
        if (s->pointer_scheme) s->appearance.effects |= AP_LARGE_ICONS;
        snprintf(s->desktop_theme_name, sizeof(s->desktop_theme_name), "%s", ap_builtin_name(index));
    }
    s->appearance_set = 1; s->desktop_color = s->appearance.item[AP_DESKTOP].colour;
#else
    if (theme_page) assert(!cfg_builtin_theme_use(s, (unsigned)index));
    else assert(!cfg_scheme_use(s, ap_builtin_name(index)));
#endif
}

static int frames_frames(const char *dir)
{
    static struct ciuki_settings s;
    cfg_defaults(&s); emit(&s, dir, "skin-ciuki-blue");
    cfg_defaults(&s); snprintf(s.theme, sizeof(s.theme), "Platinum"); cfg_parse(&s, "", 0); emit(&s, dir, "skin-platinum");
    for (int i = 0; i < AP_BUILTINS; i++) {
        if (i == 5) continue;
        cfg_defaults(&s); scheme_use(&s, i, 0);
        emit(&s, dir, ap_builtin_name(i));
    }
    cfg_defaults(&s); s.appearance.dpi = 120; s.appearance_set = 1; emit(&s, dir, "ciuki-blue-120dpi");
    cfg_defaults(&s); scheme_use(&s, 1, 1); emit(&s, dir, "theme-high-contrast-black");
    /* What the owner saw: any scheme, then Ciuki Blue again. */
    cfg_defaults(&s); scheme_use(&s, 0, 0); scheme_use(&s, 5, 0); emit(&s, dir, "ciuki-blue-after-windows-standard");
    return 0;
}

static uint32_t reference[FRAMES][W * H];
static char reference_text[CFG_TEXT_MAX];
static size_t reference_size;

static void check(const struct ciuki_settings *s, const char *what, const char *dir)
{
    static char text[CFG_TEXT_MAX]; static uint32_t screen[W * H];
    size_t n = cfg_format(s, text, sizeof(text));
    int bad = !n || n != reference_size || memcmp(text, reference_text, n);
    if (bad) {
        size_t at = 0; while (at < n && at < reference_size && text[at] == reference_text[at]) at++;
        size_t line = at; while (line && text[line - 1] != '\n') line--;
        printf("FAIL %s: settings differ at byte %zu: %.60s\n", what, at, text + line);
    }
    for (int f = 0; f < FRAMES; f++) {
        render(s, f, screen);
        unsigned different = 0;
        for (int k = 0; k < W * H; k++) different += screen[k] != reference[f][k];
        if (different) {
            printf("FAIL %s: %s frame differs in %u pixels\n", what, frame_names[f], different); bad = 1;
            if (dir) write_ppm(screen, dir, what, frame_names[f]);
        }
    }
    if (bad) failures++; else printf("PASS %s\n", what);
}

static void reference_take(const struct ciuki_settings *s)
{
    reference_size = cfg_format(s, reference_text, sizeof(reference_text)); assert(reference_size);
    for (int f = 0; f < FRAMES; f++) render(s, f, reference[f]);
}

static int frames_roundtrip(const char *dir)
{
    static struct ciuki_settings fresh, s; char what[160];
    /* A moved desktop icon, a taskbar customisation and a renamed icon must survive every change. */
    cfg_defaults(&fresh);
    assert(cfg_icon_move_at(&fresh, "Documents", W, H, 400, 300));
    fresh.taskbar_size = 40; fresh.start_small = 1; fresh.quick_launch = 0;
    reference_take(&fresh);
    /* The owner's symptom: the top bar is the skin's dark blue, not the 3-D face. */
    uint32_t bar = reference[F_DESKTOP][10 * W + 600];
    assert(((bar >> 16 & 255) + (bar >> 8 & 255) + (bar & 255)) / 3 < 96);
    for (int page = 0; page < 2; page++)
        for (int i = 0; i < AP_BUILTINS; i++) {
            if (i == 5) continue;
            s = fresh; scheme_use(&s, i, page);
            int x = 0, y = 0;
            assert(cfg_icon_position_at(&s, "Documents", W, H, &x, &y) && x == 400 && y == 300);
            assert(s.taskbar_size == 40 && s.start_small == 1 && !s.quick_launch);
            scheme_use(&s, 5, page);
            snprintf(what, sizeof(what), "%s %s then Ciuki Blue", page ? "theme" : "scheme", ap_builtin_name(i));
            check(&s, what, dir);
        }
#ifndef THEME_FRAMES_BEFORE
    /* The skin's own appearance value draws the skin: stored as set, and the value saved before fx-themes. */
    s = fresh; s.appearance_set = 1; reference_size = cfg_format(&s, reference_text, sizeof(reference_text));
    check(&s, "Ciuki Blue stored as an appearance", dir);
    desk_skin_appearance_legacy(desk_theme_named("Ciuki Blue"), &s.appearance, desk_theme_named("Ciuki Blue")->desktop);
    {
        static char text[CFG_TEXT_MAX]; static struct ciuki_settings parsed;
        size_t n = cfg_format(&s, text, sizeof(text)); assert(n);
        cfg_defaults(&parsed); assert(!cfg_parse(&parsed, text, n));
        /* Reading it gives the fresh settings: the appearance is not set any more. */
        assert(!parsed.appearance_set);
        reference_size = cfg_format(&fresh, reference_text, sizeof(reference_text));
        check(&parsed, "Ciuki Blue saved by an earlier image", dir);
        /* At 120 DPI the earlier value stays an appearance and still draws the skin's blue bar. */
        s.appearance.dpi = 120; n = cfg_format(&s, text, sizeof(text)); assert(n);
        cfg_defaults(&parsed); assert(!cfg_parse(&parsed, text, n) && parsed.appearance_set);
        assert(desk_skin_appearance_is(desk_theme_named("Ciuki Blue"), &parsed.appearance, 0));
    }
    /* Platinum and back, through the skin selector. */
    reference_take(&fresh);
    s = fresh; assert(!cfg_skin_use(&s, "Platinum") && !cfg_skin_use(&s, "Ciuki Blue"));
    check(&s, "skin Platinum then Ciuki Blue", dir);
    s = fresh; assert(!cfg_skin_use(&s, "Platinum")); reference_take(&s);
    scheme_use(&s, 3, 0); assert(!cfg_skin_use(&s, "Platinum"));
    check(&s, "Platinum, scheme Desert, then Platinum", dir);
    /* Font size (DPI) and Effects are not part of a scheme: kept, and Ciuki Blue at 120 DPI keeps its blue bar. */
    s = fresh; s.appearance.dpi = 120; s.appearance.effects &= (uint16_t)~AP_MENU_ANIMATION; cfg_appearance_normalise(&s);
    assert(s.appearance_set); reference_take(&s);
    bar = reference[F_DESKTOP][10 * W + 600];
    assert(((bar >> 16 & 255) + (bar >> 8 & 255) + (bar & 255)) / 3 < 96);
    scheme_use(&s, 6, 0); assert(s.appearance.dpi == 120); scheme_use(&s, 5, 0);
    check(&s, "120 DPI: scheme Brick then Ciuki Blue", dir);
    /* A saved desktop theme restores the whole desktop it captured, scheme name included. */
    struct sound_scheme sounds; memset(&sounds, 0, sizeof(sounds));
    s = fresh; scheme_use(&s, 3, 0); snprintf(s.wallpaper, sizeof(s.wallpaper), "none"); s.wallpaper_mode = CFG_WALL_TILE;
    s.wallpaper_pattern = 2;
    assert(!cfg_desktop_theme_save(&s, "Mine", &sounds)); reference_take(&s);
    scheme_use(&s, 6, 1); assert(strcmp(s.scheme, "Desert"));
    assert(!cfg_desktop_theme_use(&s, "Mine", &sounds) && !strcmp(s.scheme, "Desert"));
    check(&s, "saved theme, theme Brick, saved theme again", dir);
    /* "Previous settings": the desktop as it was, then a supplied theme, then back. */
    s = fresh; scheme_use(&s, 20, 0); s.appearance.item[AP_MENU].size = 26; reference_take(&s);
    assert(!cfg_desktop_theme_save(&s, CFG_PREVIOUS_THEME, &sounds));
    {
        static struct ciuki_settings saved; saved = s; reference_size = cfg_format(&saved, reference_text, sizeof(reference_text));
    }
    scheme_use(&s, 5, 1); assert(!cfg_desktop_theme_use(&s, CFG_PREVIOUS_THEME, &sounds));
    check(&s, "Previous settings restored after theme Ciuki Blue", dir);
    /* An icon moved a moment ago (its save still pending) survives the settings reload that Display
     * Properties triggers when it applies a theme from its older copy of the file. */
    {
        static uint32_t screen[W * H]; static struct ciuki_settings unsaved;
        struct desktop *d = calloc(1, sizeof(*d)); assert(d);
        desk_init(d, &fake_ops, W, H);
        d->pixels = screen; d->portrait = portrait_pixels; d->icon = store_icon;
        cfg_defaults(&d->sh.cfg);
        desk_shell_enable(d);
        desk_composite(d, (struct desk_box){0, 0, W, H});
        assert(d->sh.icon_count >= 3);
        unsaved = d->sh.cfg;
        assert(cfg_icon_move_at(&unsaved, "/Documents", W, H, 500, 320));
        scheme_use(&d->sh.cfg, 6, 1);   /* the reloaded file: theme Brick, without the new position */
        int x = 0, y = 0;
        assert(!cfg_icon_position_at(&d->sh.cfg, "/Documents", W, H, &x, &y));
        d->sh.want_save = 0; desk_shell_positions_keep(d, &unsaved);
        if (cfg_icon_position_at(&d->sh.cfg, "/Documents", W, H, &x, &y) && x == 500 && y == 320 && d->sh.want_save)
            puts("PASS unsaved icon position kept across a settings reload");
        else { puts("FAIL unsaved icon position lost across a settings reload"); failures++; }
        free(d->sh.wall); free(d);
    }
#endif
    printf("%s theme round trip: %d failure(s)\n", failures ? "FAIL" : "PASS", failures);
    return failures != 0;
}

int main(int argc, char **argv)
{
    assert(argc == 5);
    (void)lister; (void)wallpaper_frames;   /* look_capture.c's own frames */
    portrait_pixels = malloc(256 * 256 * 4); assert(portrait_pixels);
    FILE *f = fopen(argv[1], "rb"); assert(f && fread(portrait_pixels, 4, 256 * 256, f) == 256 * 256 && !fclose(f));
    f = fopen(argv[2], "rb"); assert(f);
    assert(!fseek(f, 0, SEEK_END)); long n = ftell(f); assert(n > 0 && !fseek(f, 0, SEEK_SET));
    wall_data = malloc((size_t)n); assert(wall_data && fread(wall_data, 1, (size_t)n, f) == (size_t)n && !fclose(f));
    wall_size = (size_t)n;
    int r = !strcmp(argv[4], "roundtrip") ? frames_roundtrip(argv[3]) : frames_frames(argv[3]);
    free(wall_data); free(portrait_pixels);
    return r;
}
