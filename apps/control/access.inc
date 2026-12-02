/* G25: Accessibility Options, included by app.c.
 * Windows 98 model (Resource Kit appendix H, "Configuring Accessibility Features Using Control Panel"): the applet
 * has Keyboard, Sound, Display, Mouse and General tabs; each feature has a check box and a Settings button that
 * opens its own dialog, here a page of its own inside the tab control with OK and Cancel. The settings are the
 * Win32 accessibility records (apps/desktop/access.h) stored as the access_* keys of desktop.cfg; the desktop
 * applies them at once through DESK_SETTINGS_RELOAD.
 * SPDX-License-Identifier: MIT */
enum {
    C_AC_TABS = 2000, C_AC_OK, C_AC_CANCEL,
    C_AC_STICKY_ON, C_AC_STICKY_SET, C_AC_FILTER_ON, C_AC_FILTER_SET, C_AC_TOGGLE_ON, C_AC_TOGGLE_SET,
    C_AC_SENTRY_ON, C_AC_SENTRY_SET, C_AC_SHOW_ON, C_AC_HC_ON, C_AC_HC_SET, C_AC_POINTERS, C_AC_MAG_ON, C_AC_MAG_SET,
    C_AC_MOUSE_ON, C_AC_MOUSE_SET,
    C_AC_TIMEOUT_ON, C_AC_TIMEOUT_MIN, C_AC_TIMEOUT_V, C_AC_FEEDBACK, C_AC_STATUS_ON, C_AC_SERIAL,
    C_AC_NOTE0, C_AC_NOTE1, C_AC_NOTE2, C_AC_NOTE3, C_AC_NOTE4,
    C_AC_HOTKEY, C_AC_CONFIRM, C_AC_SOUND, C_AC_INDICATOR,
    C_AC_S_LOCK, C_AC_S_TWO, C_AC_S_AUDIBLE,
    C_AC_F_MODE0, C_AC_F_MODE1, C_AC_F_MODE2, C_AC_F_WAIT, C_AC_F_WAIT_V, C_AC_F_DELAY, C_AC_F_DELAY_V,
    C_AC_F_REPEAT, C_AC_F_REPEAT_V, C_AC_F_BOUNCE, C_AC_F_BOUNCE_V, C_AC_F_NOREPEAT, C_AC_F_CLICK,
    C_AC_SS0, C_AC_SS1, C_AC_SS2, C_AC_SS3,
    C_AC_SCHEMES,
    C_AC_M_NUM0, C_AC_M_NUM1, C_AC_M_MOD, C_AC_M_SPEED, C_AC_M_SPEED_V, C_AC_M_TIME, C_AC_M_TIME_V, C_AC_M_CTRL, C_AC_M_CTRL_V,
    C_AC_G_LEVEL, C_AC_G_LEVEL_V, C_AC_G_MOUSE, C_AC_G_FOCUS, C_AC_G_TEXT, C_AC_G_INVERT, C_AC_G_TOP, C_AC_G_BOTTOM,
    C_AC_G_SIZE, C_AC_G_SIZE_V, C_AC_G_ON, C_AC_DOS0, C_AC_DOS2, C_AC_DOS3,
    /* fx-bc-acc1: SerialKeys settings (AC-6) and the Magnifier's High Contrast switch (AC-7) */
    C_AC_SERIAL_SET, C_AC_SK_PORT, C_AC_SK_BAUD, C_AC_G_CONTRAST,
    /* fx-bc-acc1 AC-7: the Accessibility Wizard (pages of radio pairs: control id + 2 * choice) */
    C_AC_WIZ_START, C_AC_WZ_BACK, C_AC_WZ_NEXT, C_AC_WZ_CANCEL, C_AC_WZ_TEXT0, C_AC_WZ_TEXT1, C_AC_WZ_TEXT2,
    C_AC_WZ_FONT, C_AC_WZ_MAG, C_AC_WZ_VISION, C_AC_WZ_HEARING, C_AC_WZ_MOBILITY, C_AC_WZ_ADMIN,
    C_AC_WZ_COLOR0, C_AC_WZ_COLOR4 = C_AC_WZ_COLOR0 + 4, C_AC_WZ_POINTER0, C_AC_WZ_POINTER3 = C_AC_WZ_POINTER0 + 3,
    C_AC_WZ_YES0, C_AC_WZ_LAST_YES = C_AC_WZ_YES0 + 2 * 6 - 1, C_AC_WZ_TIMEOUT, C_AC_WZ_TIMEOUT_V, C_AC_WZ_SUMMARY,
    /* fx-bc-acc1 AC-7 round 2: wizard settings files (.acw) */
    C_AC_WZ_SAVE, C_AC_ACW_SAVE_FILE, C_AC_ACW_CONFIRM, C_AC_STATUS_FLOAT, C_AC_STATUS_SIZE
};
enum { AC_KEYBOARD, AC_SOUND, AC_DISPLAY, AC_MOUSE, AC_GENERAL, AC_TABS };
enum { AC_V_MAIN, AC_V_STICKY, AC_V_FILTER, AC_V_TOGGLE, AC_V_SENTRY, AC_V_CONTRAST, AC_V_MOUSE, AC_V_MAGNIFIER, AC_V_SERIAL,
       AC_V_WIZARD, AC_V_COUNT };
/* fx-bc-acc1 AC-7, the Accessibility Wizard. Windows 98 Resource Kit appendix H ("Configuring Accessibility Features
 * with the Accessibility Wizard", "Features Available Through Control Panel"): one place that presents the features
 * with examples; vision, hearing and mobility pages follow the options the user chooses. */
enum { WZ_TEXT, WZ_DISPLAY, WZ_OPTIONS, WZ_COLOR, WZ_SOUND, WZ_KEYS, WZ_MOUSE, WZ_ADMIN, WZ_FINISH, WZ_PAGES };
#define WZ_VISION 1u
#define WZ_HEARING 2u
#define WZ_MOBILITY 4u
#define WZ_ADMIN_OPT 8u
static const char *const wz_titles[WZ_PAGES] = {N_("Accessibility Wizard: Text Size"), N_("Accessibility Wizard: Display Settings"),
    N_("Accessibility Wizard: Set Wizard Options"), N_("Accessibility Wizard: Display Color Settings"),
    N_("Accessibility Wizard: SoundSentry and ShowSounds"), N_("Accessibility Wizard: Keyboard"), N_("Accessibility Wizard: Mouse"),
    N_("Accessibility Wizard: Automatic Time-out"), N_("Accessibility Wizard: Finished")};
static const uint16_t wz_dpi[3] = {96, 120, 144};
/* The page that follows (or precedes) `page` for the chosen options; pure, so the order is tested alone. */
static int ac_wiz_step(int page, unsigned options, int direction)
{
    for (int next = page + direction; next >= 0 && next < WZ_PAGES; next += direction) {
        if (next == WZ_COLOR && !(options & WZ_VISION)) continue;
        if (next == WZ_SOUND && !(options & WZ_HEARING)) continue;
        if ((next == WZ_KEYS || next == WZ_MOUSE) && !(options & WZ_MOBILITY)) continue;
        if (next == WZ_ADMIN && !(options & WZ_ADMIN_OPT)) continue;
        return next;
    }
    return page;
}
/* acc_high_contrast_names index of base scheme 0..3 (Black, White, #1, #2) at text size 0..2. */
static unsigned ac_wiz_scheme(unsigned base, unsigned size) { return size ? 4u + 2u * base + (size - 1u) : base; }
static const char *const ac_tab_names[AC_TABS] = {N_("Keyboard"), N_("Sound"), N_("Display"), N_("Mouse"), N_("General")};
static const char *const ac_view_names[] = {N_("Accessibility Options"), N_("Settings for StickyKeys"), N_("Settings for FilterKeys"),
    N_("Settings for ToggleKeys"), N_("Settings for SoundSentry"), N_("Settings for High Contrast"), N_("Settings for MouseKeys"), N_("Settings for Magnifier"),
    N_("Settings for SerialKeys"), N_("Accessibility Wizard")};
/* The slider steps: the slowest and the fastest the Windows 98 dialogs offer, in milliseconds. */
static const unsigned ac_wait_ms[] = {300, 500, 700, 1000, 1400, 1700, 2000};
static const unsigned ac_bounce_ms[] = {500, 700, 1000, 1400, 1700, 2000};
static const unsigned ac_repeat_ms[] = {300, 500, 700, 1000, 1400, 1700, 2000};
static const unsigned ac_speed_steps[] = {20, 40, 80, 120, 160, 200, 240, 300, 360};
static const unsigned ac_time_ms[] = {1000, 1500, 2000, 2500, 3000, 3500, 4000, 4500, 5000};
static const unsigned ac_ctrl_steps[] = {2, 4, 8, 12, 16, 20};
#define AC_COUNT(x) ((unsigned)(sizeof(x) / sizeof((x)[0])))

static unsigned ac_nearest(const unsigned *steps, unsigned count, unsigned value)
{
    unsigned best = 0;
    for (unsigned i = 1; i < count; i++) {
        unsigned a = steps[i] > value ? steps[i] - value : value - steps[i], b = steps[best] > value ? steps[best] - value : value - steps[best];
        if (a < b) best = i;
    }
    return best;
}
static struct du_widget *ac_check(struct cp_app *a, int id, int x, int y, int w, const char *label, unsigned flags, unsigned bit)
{
    struct du_widget *c = add(a, DU_CHECKBOX, id, x, y, w, 22, label);
    c->value = (flags & bit) != 0;
    return c;
}
static struct du_widget *ac_slider(struct cp_app *a, int id, int x, int y, int w, unsigned steps, unsigned value)
{
    /* Win98 trackbar; the rows sit 22 px apart, so the box is 22 high (thumb 21) and centred on the 17 px row. */
    struct du_widget *s = add(a, DU_TRACKBAR, id, x, y - 3, w, 22, "");
    du_trackbar_set(s, 0, (int)steps - 1, (int)value, 1, 1, 0);
    return s;
}
static void ac_seconds(struct cp_app *a, int id, unsigned ms)
{
    char s[24]; snprintf(s, sizeof(s), "%u%s%u s", ms / 1000, CIUKI_SIZEFMT_DECIMAL(), ms % 1000 / 100);   /* user's decimal separator */
    text(a, id, s);
}

static void ac_save(struct cp_app *a);
static void ac_sync(struct cp_app *a);
static void ac_flag(uint32_t *word, unsigned bit, int on);
/* ---- merge and save ---- */
/* Only what this panel changed is written: the desktop may have switched a feature with a hot key meanwhile. */
static void ac_merge(struct cp_app *a, struct ciuki_settings *now)
{
    uint32_t *mine = (uint32_t *)&a->cfg.access, *theirs = (uint32_t *)&now->access, *was = (uint32_t *)&a->access_loaded;
    unsigned name_first=offsetof(struct access_settings,scheme)/4;
    unsigned name_end=name_first+sizeof(a->cfg.access.scheme)/4;
    /* A string is one setting: bytes after an old NUL are not independent
     * DWORD preferences. A parser zeroes those bytes on the next read. */
    for (unsigned i = 0; i < sizeof(struct access_settings) / 4; i++)
        if((i<name_first || i>=name_end) && mine[i] != was[i]) theirs[i] = mine[i];
    if(strcmp(a->cfg.access.scheme,a->access_loaded.scheme))
        snprintf(now->access.scheme,sizeof(now->access.scheme),"%s",a->cfg.access.scheme);
    a->cfg.access = now->access; a->access_loaded = now->access;
    /* The wizard also sets the text size (Display > Appearance DPI, G23) and the mouse buttons (Mouse > Buttons). */
    if (a->ac_wiz_dpi_set) { now->appearance.dpi = a->ac_wiz_dpi_set; now->appearance_set = 1; a->ac_wiz_dpi_set = 0; }
    if (a->ac_wiz_swap_set) { now->mouse_swap = a->ac_wiz_swap; a->ac_wiz_swap_set = 0; }
}
static void ac_wiz_open(struct cp_app *a)
{
    a->ac_backup = a->cfg.access; a->ac_view = AC_V_WIZARD; a->ac_wiz_page = WZ_TEXT;
    a->ac_wiz_dpi_before = a->cfg.appearance.dpi ? a->cfg.appearance.dpi : 96;
    a->ac_wiz_appearance_before=a->cfg.appearance_set;
    a->ac_wiz_text = a->ac_wiz_dpi_before >= 144 ? 2 : a->ac_wiz_dpi_before >= 120 ? 1 : 0;
    a->ac_wiz_font = 0; a->ac_wiz_options = 0; a->ac_wiz_swap = a->cfg.mouse_swap ? 1 : 0; a->ac_wiz_swap_before = a->ac_wiz_swap;
    build(a);
}
/* Cancel: the access record, the text size and the mouse buttons go back to what the wizard found. */
static void ac_wiz_cancel(struct cp_app *a)
{
    a->cfg.access = a->ac_backup;
    if (a->ac_wiz_font) { a->ac_wiz_dpi_set = a->ac_wiz_dpi_before; a->cfg.appearance.dpi = a->ac_wiz_dpi_before; a->cfg.appearance_set=a->ac_wiz_appearance_before; }
    if (a->ac_wiz_swap != a->ac_wiz_swap_before) { a->ac_wiz_swap = a->ac_wiz_swap_before; a->ac_wiz_swap_set = 1; a->cfg.mouse_swap = a->ac_wiz_swap; }
    ac_save(a);
    a->ac_view = AC_V_MAIN; build(a);
}
static void ac_wiz_font_apply(struct cp_app *a)
{
    uint16_t dpi = a->ac_wiz_font ? wz_dpi[a->ac_wiz_text] : a->ac_wiz_dpi_before;
    if (a->cfg.appearance.dpi == dpi) return;
    a->cfg.appearance.dpi = dpi; a->cfg.appearance_set=a->ac_wiz_font ? 1 : a->ac_wiz_appearance_before;
    a->ac_wiz_dpi_set = dpi; ac_save(a);
}
/* fx-bc-acc1 AC-7: "save your settings to a disk that can be used on another computer" (Windows 98 Resource Kit,
 * appendix H, "Configuring Accessibility Features with the Accessibility Wizard"); opening the file applies the
 * settings after OK (Microsoft KB 256956). The file format is CiukiOS's own (settings.h acw_format). */
static void ac_status(struct cp_app *a, const char *s) { snprintf(a->status, sizeof(a->status), "%s", s); text(a, C_STATUS, a->status); }
static int ac_acw_save(struct cp_app *a, const char *chosen)
{
    char path[CFG_PATH_MAX + 8]; size_t n = strlen(chosen);
    if (!n || n >= CFG_PATH_MAX) return -ENAMETOOLONG;
    snprintf(path, sizeof(path), "%s%s", chosen, n > 4 && !strcasecmp(chosen + n - 4, ".acw") ? "" : ".acw");
    struct acw_settings w = { .access = a->cfg.access, .dpi = a->cfg.appearance.dpi ? a->cfg.appearance.dpi : 96, .mouse_swap = a->cfg.mouse_swap };
    if (w.dpi != 120 && w.dpi != 144) w.dpi = 96;
    static char body[ACW_FILE_MAX]; size_t length = acw_format(&w, body, sizeof(body));   /* UI thread only */
    if (!length) return -EFBIG;
    FILE *f = fopen(path, "wb"); if (!f) return -errno;
    int e = fwrite(body, 1, length, f) == length ? 0 : -EIO;
    if (fclose(f) && !e) e = -EIO;
    return e;
}
static int ac_acw_read(const char *path, struct acw_settings *w)
{
    FILE *f = fopen(path, "rb"); if (!f) return -errno;
    static char body[ACW_FILE_MAX + 1]; size_t length = fread(body, 1, sizeof(body), f);   /* UI thread only */
    int e = ferror(f) ? -EIO : 0; fclose(f);
    return e ? e : acw_parse(w, body, length);
}
static void ac_acw_open(struct cp_app *a, const char *path)
{
    a->ac_import = (struct acw_settings){ .access = a->cfg.access, .dpi = a->cfg.appearance.dpi ? a->cfg.appearance.dpi : 96, .mouse_swap = a->cfg.mouse_swap };
    int e = ac_acw_read(path, &a->ac_import);
    build(a);
    static char body[CFG_PATH_MAX + 160];
    const char *name = strrchr(path, '/'); name = name ? name + 1 : path;
    if (e) {
        snprintf(body, sizeof(body), _("%s is not an Accessibility Wizard settings file, or it is damaged."), name);
        du_message(a->ui, D_INFO, _("Accessibility Wizard"), body, DU_DLG_ICON_ERROR, NULL, 0, 0, 0);
        return;
    }
    static const char *buttons[2]; buttons[0] = _("OK"); buttons[1] = _("Cancel");
    snprintf(body, sizeof(body), _("Load the accessibility settings saved in %s?"), name);
    du_message(a->ui, C_AC_ACW_CONFIRM, _("Accessibility Wizard"), body, DU_DLG_ICON_QUESTION, buttons, 2, 0, 1);
}
static void ac_acw_apply(struct cp_app *a)
{
    a->cfg.access = a->ac_import.access;
    if (a->cfg.appearance.dpi != a->ac_import.dpi) { a->cfg.appearance.dpi = a->ac_import.dpi; a->cfg.appearance_set=1; a->ac_wiz_dpi_set = a->ac_import.dpi; }
    if ((a->cfg.mouse_swap ? 1 : 0) != a->ac_import.mouse_swap) { a->ac_wiz_swap = a->ac_import.mouse_swap; a->ac_wiz_swap_set = 1; a->cfg.mouse_swap = a->ac_import.mouse_swap; }
    ac_save(a); build(a);
    ac_status(a, _("Changes are pending. Choose Apply to save."));
}
static int ac_wiz_event(struct cp_app *a, const struct du_event *e)
{
    struct access_settings *s = &a->cfg.access;
    int act = e->type == DU_EV_ACTIVATE, pick = e->type == DU_EV_CHANGE && e->index;
    int on = du_get(a->ui, e->id) ? du_get(a->ui, e->id)->value != 0 : 0, change = e->type == DU_EV_CHANGE || act;
    switch (e->id) {
    case C_AC_WZ_NEXT:
        if (!act) return 1;
        if (a->ac_wiz_page == WZ_FINISH) { a->ac_view = AC_V_MAIN; build(a); return 1; }
        a->ac_wiz_page = ac_wiz_step(a->ac_wiz_page, a->ac_wiz_options, 1); build(a); return 1;
    case C_AC_WZ_BACK: if (act && a->ac_wiz_page) { a->ac_wiz_page = ac_wiz_step(a->ac_wiz_page, a->ac_wiz_options, -1); build(a); } return 1;
    case C_AC_WZ_CANCEL: if (act) ac_wiz_cancel(a); return 1;
    case C_AC_WZ_TEXT0: case C_AC_WZ_TEXT1: case C_AC_WZ_TEXT2:
        if (pick) { a->ac_wiz_text = e->id - C_AC_WZ_TEXT0; if (a->ac_wiz_font) ac_wiz_font_apply(a); } return 1;
    case C_AC_WZ_FONT: if (change) { a->ac_wiz_font = on; ac_wiz_font_apply(a); } return 1;
    case C_AC_WZ_MAG: if (change) { s->mag_on = on; ac_save(a); } return 1;
    case C_AC_WZ_VISION: if (change) ac_flag(&a->ac_wiz_options, WZ_VISION, on); return 1;
    case C_AC_WZ_HEARING: if (change) ac_flag(&a->ac_wiz_options, WZ_HEARING, on); return 1;
    case C_AC_WZ_MOBILITY: if (change) ac_flag(&a->ac_wiz_options, WZ_MOBILITY, on); return 1;
    case C_AC_WZ_ADMIN: if (change) ac_flag(&a->ac_wiz_options, WZ_ADMIN_OPT, on); return 1;
    case C_AC_WZ_TIMEOUT:
        if (e->type == DU_EV_CHANGE && e->index >= 0 && e->index < 6) { s->timeout_ms = (uint32_t)(e->index + 1) * 300000u; ac_save(a); ac_sync(a); }
        return 1;
    case C_AC_WZ_SAVE:
        if (act) du_file_dialog(a->ui, C_AC_ACW_SAVE_FILE, 1, _("Save Accessibility Settings"), "C:\\Documents", "Accessibility.acw", NULL, NULL);
        return 1;
    case C_AC_ACW_SAVE_FILE:
        if (e->type == DU_EV_DIALOG && !e->index && e->text && e->text[0])
            ac_status(a, ac_acw_save(a, e->text) ? _("The settings file could not be saved.") : _("The accessibility settings were saved."));
        return 1;
    default: break;
    }
    if (e->id >= C_AC_WZ_COLOR0 && e->id <= C_AC_WZ_COLOR4) {
        if (pick) {
            if (e->id == C_AC_WZ_COLOR0) s->contrast &= ~ACC_ON;
            else {
                s->contrast |= ACC_ON;
                snprintf(s->scheme, sizeof(s->scheme), "%s", acc_high_contrast_names[ac_wiz_scheme((unsigned)(e->id - C_AC_WZ_COLOR0 - 1), (unsigned)a->ac_wiz_text)]);
            }
            ac_save(a);
        }
        return 1;
    }
    if (e->id >= C_AC_WZ_POINTER0 && e->id <= C_AC_WZ_POINTER3) { if (pick) { s->pointer = (uint32_t)(e->id - C_AC_WZ_POINTER0); ac_save(a); } return 1; }
    if (e->id >= C_AC_WZ_YES0 && e->id <= C_AC_WZ_LAST_YES) {
        if (!pick) return 1;
        int row = (e->id - C_AC_WZ_YES0) / 2, yes = !((e->id - C_AC_WZ_YES0) & 1);
        switch (row) {
        case 0: if (a->ac_wiz_page == WZ_SOUND) {
                    ac_flag(&s->sentry, ACC_ON, yes);
                    if (yes && !s->sentry_effect) s->sentry_effect = ACC_SS_WINDOW;   /* the wizard's choice: flash the active window */
                } else ac_flag(&s->sticky, ACC_ON, yes);
                break;
        case 1: if (a->ac_wiz_page == WZ_SOUND) s->show_sounds = (uint32_t)yes;
                else {   /* BounceKeys: FilterKeys on with a bounce time, the other three times zero (FILTERKEYS) */
                    ac_flag(&s->filter, ACC_ON, yes);
                    if (yes) { if (!s->filter_bounce) s->filter_bounce = 500; s->filter_wait = s->filter_delay = s->filter_repeat = 0; }
                }
                break;
        case 2: ac_flag(&s->toggle, ACC_ON, yes); break;
        case 3: ac_flag(&s->mouse, ACC_ON, yes); break;
        case 4: a->ac_wiz_swap = !yes; a->ac_wiz_swap_set = 1; a->cfg.mouse_swap = a->ac_wiz_swap; break;   /* Right-handed (0) / Left-handed (1) */
        case 5: ac_flag(&s->timeout, ACC_ATF_ON, yes); { struct du_widget *w = du_get(a->ui, C_AC_WZ_TIMEOUT); if (w) w->disabled = !yes; } break;
        default: return 1;
        }
        ac_save(a);
        return 1;
    }
    return 0;
}
/* upd13b: in the wizard every page applies at once and Cancel restores at once, as Windows 98's Accessibility
 * Wizard (the sheet's Apply is not under it any more). */
static void ac_save(struct cp_app *a) { changed(a); if (a->preferences && a->ac_view == AC_V_WIZARD) (void)preferences_apply(a, 0); }
static void ac_refresh_from_file(struct cp_app *a)
{
    if(preferences_dirty(a)) return;
    static struct ciuki_settings now;
    if (load(a,&now)) return;
    if (!memcmp(&now,&a->cfg,sizeof(now))) return;
    a->cfg=now; a->access_loaded=now.access;
    preferences_access_loaded(a);
}

/* ---- pages ---- */
/* Labels do not wrap: the note is broken at word boundaries into one label per line. */
static char ac_lines[16][128];
static unsigned ac_line_count;
static int ac_note(struct cp_app *a, int id, int x, int y, int w, const char *s)
{
    char line[128]; size_t length = 0;
    int first = 1;
    while (*s) {
        const char *end = s; size_t fit = 0;
        for (const char *p = s;; p++) {
            if (*p == ' ' || !*p) {
                size_t n = (size_t)(p - s);
                char probe[128]; if (n >= sizeof(probe)) break;
                memcpy(probe, s, n); probe[n] = 0;
                if (fit && du_text_width(probe) > w) break;
                fit = n; end = p;
            }
            if (!*p) break;
        }
        if (!fit) { fit = strlen(s); end = s + fit; }
        length = fit < sizeof(line) - 1 ? fit : sizeof(line) - 1;
        memcpy(line, s, length); line[length] = 0;
        if (ac_line_count < 16) {
            memcpy(ac_lines[ac_line_count], line, length + 1);
            add(a, DU_LABEL, first ? id : 2200 + (int)ac_line_count, x, y, w, 14, ac_lines[ac_line_count]);
            ac_line_count++;
        }
        first = 0; y += 14;
        s = end; while (*s == ' ') s++;
    }
    return y;
}
static void ac_ok_cancel(struct cp_app *a)
{
    struct du_widget *w = add(a, DU_BUTTON, C_AC_OK, CP_WIDTH - 196, CP_HEIGHT - 110, 84, 24, "OK"); w->def = 1;
    add(a, DU_BUTTON, C_AC_CANCEL, CP_WIDTH - 104, CP_HEIGHT - 110, 84, 24, _("Cancel"));
}
static void ac_hotkey_block(struct cp_app *a, int y, unsigned flags, const char *hotkey)
{
    ac_check(a, C_AC_HOTKEY, 28, y, 500, hotkey, flags, ACC_HOTKEY);
    ac_check(a, C_AC_CONFIRM, 28, y + 24, 500, _("&Give warning message when turning a setting on"), flags, ACC_CONFIRM);
    ac_check(a, C_AC_SOUND, 28, y + 48, 500, _("&Make a sound when turning a setting on or off"), flags, ACC_SOUND);
}
static void ac_build_main(struct cp_app *a)
{
    const struct access_settings *s = &a->cfg.access;
    struct du_widget *w;
    switch (a->ac_tab) {
    case AC_KEYBOARD:
        add(a, DU_GROUP, 2100, 20, 40, 516, 88, _("StickyKeys"));
        ac_check(a, C_AC_STICKY_ON, 32, 60, 360, _("Use S&tickyKeys"), s->sticky, ACC_ON);
        ac_note(a, C_AC_NOTE0, 32, 82, 380, _("Use StickyKeys if you want to use Shift, Ctrl, or Alt by pressing one key at a time."));
        fit(add(a, DU_BUTTON, C_AC_STICKY_SET, 436, 66, 88, 24, _("S&ettings...")));
        add(a, DU_GROUP, 2101, 20, 136, 516, 88, _("FilterKeys"));
        ac_check(a, C_AC_FILTER_ON, 32, 156, 360, _("Use &FilterKeys"), s->filter, ACC_ON);
        ac_note(a, C_AC_NOTE1, 32, 178, 380, _("Use FilterKeys if you want CiukiOS to ignore brief or repeated keystrokes, or slow the repeat rate."));
        fit(add(a, DU_BUTTON, C_AC_FILTER_SET, 436, 162, 88, 24, _("Se&ttings...")));
        add(a, DU_GROUP, 2102, 20, 232, 516, 88, _("ToggleKeys"));
        ac_check(a, C_AC_TOGGLE_ON, 32, 252, 360, _("Use &ToggleKeys"), s->toggle, ACC_ON);
        ac_note(a, C_AC_NOTE2, 32, 274, 380, _("Use ToggleKeys if you want to hear tones when pressing Caps Lock, Num Lock, and Scroll Lock."));
        fit(add(a, DU_BUTTON, C_AC_TOGGLE_SET, 436, 258, 88, 24, _("Set&tings...")));
        break;
    case AC_SOUND:
        add(a, DU_GROUP, 2100, 20, 40, 516, 100, _("SoundSentry"));
        ac_check(a, C_AC_SENTRY_ON, 32, 60, 360, _("Use Sound&Sentry"), s->sentry, ACC_ON);
        ac_note(a, C_AC_NOTE0, 32, 84, 390, _("Use SoundSentry if you want CiukiOS to use visual warnings when your system makes a sound."));
        fit(add(a, DU_BUTTON, C_AC_SENTRY_SET, 436, 66, 88, 24, _("S&ettings...")));
        add(a, DU_GROUP, 2101, 20, 150, 516, 100, _("ShowSounds"));
        ac_check(a, C_AC_SHOW_ON, 32, 170, 400, _("Use S&howSounds"), s->show_sounds ? ACC_ON : 0, ACC_ON);
        ac_note(a, C_AC_NOTE1, 32, 194, 490, _("Use ShowSounds if you want programs to display captions for the speech and sounds they make. "
                "The desktop shows a caption for its own alert sounds."));
        break;
    case AC_DISPLAY:
        add(a, DU_GROUP, 2100, 20, 40, 516, 76, _("High Contrast"));
        ac_check(a, C_AC_HC_ON, 32, 58, 380, _("Use &High Contrast"), s->contrast, ACC_ON);
        ac_note(a, C_AC_NOTE0, 32, 80, 390, _("Use High Contrast if you want CiukiOS to use colors and fonts designed for easy reading."));
        fit(add(a, DU_BUTTON, C_AC_HC_SET, 436, 62, 88, 24, _("Se&ttings...")));
        add(a, DU_GROUP, 2101, 20, 124, 516, 116, _("Mouse pointer"));
        for (unsigned k = 0; k < ACC_POINTERS; k++) a->ac_items[k] = (struct du_item){.text = {acc_pointer_names[k]}, .selected = k == s->pointer};
        w = add(a, DU_LISTVIEW, C_AC_POINTERS, 32, 144, 300, 88, ""); w->items = a->ac_items; w->count = ACC_POINTERS; w->active = s->pointer;
        list_style(w, _("Pointer scheme"));
        ac_note(a, C_AC_NOTE1, 344, 144, 184, _("Large pointers use the bigger drawings; inverted ones swap black and white."));
        add(a, DU_GROUP, 2102, 20, 248, 516, 80, _("Magnifier"));
        ac_check(a, C_AC_MAG_ON, 32, 266, 380, _("Use &Magnifier"), s->mag_on ? ACC_ON : 0, ACC_ON);
        ac_note(a, C_AC_NOTE2, 32, 290, 390, _("Magnifier enlarges part of the screen in a panel along its top or bottom edge."));
        fit(add(a, DU_BUTTON, C_AC_MAG_SET, 436, 272, 88, 24, _("Set&tings...")));
        break;
    case AC_MOUSE:
        add(a, DU_GROUP, 2100, 20, 40, 516, 100, _("MouseKeys"));
        ac_check(a, C_AC_MOUSE_ON, 32, 60, 380, _("Use &MouseKeys"), s->mouse, ACC_ON);
        ac_note(a, C_AC_NOTE0, 32, 84, 390, _("Use MouseKeys if you want to control the pointer with the numeric keypad on your keyboard."));
        fit(add(a, DU_BUTTON, C_AC_MOUSE_SET, 436, 66, 88, 24, _("Se&ttings...")));
        break;
    default:   /* AC_GENERAL */
        /* fx-gaps-a added a third Notification row; the groups share the
         * 40..328 band so the two-line SerialKey note stays inside its frame. */
        add(a, DU_GROUP, 2100, 20, 40, 516, 84, _("Automatic reset"));
        ac_check(a, C_AC_TIMEOUT_ON, 32, 60, 500, _("Turn off accessibility features after &idle for:"), s->timeout, ACC_ATF_ON);
        ac_slider(a, C_AC_TIMEOUT_MIN, 48, 90, 300, 6, 0);
        add(a, DU_LABEL, C_AC_TIMEOUT_V, 360, 90, 120, 17, "");
        add(a, DU_GROUP, 2101, 20, 132, 516, 108, _("Notification"));
        ac_check(a, C_AC_FEEDBACK, 32, 152, 500, _("Give warning when turning a feature off by the time-out"), s->timeout, ACC_ATF_FEEDBACK);
        ac_check(a, C_AC_STATUS_ON, 32, 176, 500, _("Show &status indicator on screen"), s->status ? ACC_ON : 0, ACC_ON);
        ac_check(a,C_AC_STATUS_FLOAT,32,200,300,_("Show in a &floating window"),s->status_floating ? ACC_ON : 0,ACC_ON);
        a->ac_items[0]=(struct du_item){.text={_("Small")}};
        a->ac_items[1]=(struct du_item){.text={_("Medium")}};
        a->ac_items[2]=(struct du_item){.text={_("Large")}};
        w=add(a,DU_COMBO,C_AC_STATUS_SIZE,360,200,164,22,"");
        w->items=a->ac_items;w->count=3;w->active=s->status_size>=1 && s->status_size<=3 ? s->status_size-1 : 0;
        add(a, DU_GROUP, 2102, 20, 248, 516, 80, _("SerialKey devices"));
        ac_check(a, C_AC_SERIAL, 32, 268, 380, _("Support &SerialKey devices"), s->serial, ACC_ON);
        ac_note(a, C_AC_NOTE1, 32, 292, 390, _("SerialKey devices allow alternative access to keyboard and mouse features."));
        fit(add(a, DU_BUTTON, C_AC_SERIAL_SET, 436, 274, 88, 24, _("Se&ttings...")));
        fit(add(a, DU_BUTTON, C_AC_WIZ_START, 20, 336, 200, 24, _("Accessibility &Wizard...")));
        break;
    }
}
static void ac_wiz_radio(struct cp_app *a, int id, int x, int y, int w, const char *label, int group, int value)
{ struct du_widget *r = add(a, DU_RADIO, id, x, y, w, 22, label); r->total = group; r->value = value; }
/* A Yes/No question: two radios C_AC_WZ_YES0 + 2 * row (+1 for No). */
static int ac_wiz_question(struct cp_app *a, unsigned row, int y, const char *question, int yes)
{
    int choices=ac_note(a, C_AC_NOTE0 + (int)row % 5, 28, y, 500, question)+4;
    ac_wiz_radio(a, C_AC_WZ_YES0 + 2 * (int)row, 48, choices, 120, _("Yes"), 10 + (int)row, yes);
    ac_wiz_radio(a, C_AC_WZ_YES0 + 2 * (int)row + 1, 180, choices, 120, _("No"), 10 + (int)row, !yes);
    return choices+30;
}
static void ac_build_wizard(struct cp_app *a)
{
    const struct access_settings *s = &a->cfg.access;
    switch (a->ac_wiz_page) {
    case WZ_TEXT:
        ac_note(a, C_AC_NOTE0, 28, 50, 500, _("This wizard helps you configure CiukiOS for your vision, hearing and mobility needs. "
                "Click the smallest text you can read:"));
        ac_wiz_radio(a, C_AC_WZ_TEXT0, 40, 96, 480, _("Usual text size (96 dpi)"), 1, a->ac_wiz_text == 0);
        ac_wiz_radio(a, C_AC_WZ_TEXT1, 40, 124, 480, _("Large text (120 dpi)"), 1, a->ac_wiz_text == 1);
        ac_wiz_radio(a, C_AC_WZ_TEXT2, 40, 152, 480, _("Extra large text (144 dpi)"), 1, a->ac_wiz_text == 2);
        break;
    case WZ_DISPLAY:
        ac_note(a, C_AC_NOTE0, 28, 50, 500, _("Choose the display settings that make the screen easier to read:"));
        ac_check(a, C_AC_WZ_FONT, 40, 82, 480, _("&Change the font size to the text size you chose"), a->ac_wiz_font ? 1 : 0, 1);
        ac_check(a, C_AC_WZ_MAG, 40, 108, 480, _("Use &Magnifier"), s->mag_on ? 1 : 0, 1);
        break;
    case WZ_OPTIONS:
        ac_note(a, C_AC_NOTE0, 28, 50, 500, _("Select the statements that apply to you:"));
        ac_check(a, C_AC_WZ_VISION, 40, 80, 480, _("I am blind or have difficulty &seeing things on screen"), a->ac_wiz_options, WZ_VISION);
        ac_check(a, C_AC_WZ_HEARING, 40, 106, 480, _("I am deaf or have difficulty &hearing sounds from the computer"), a->ac_wiz_options, WZ_HEARING);
        ac_check(a, C_AC_WZ_MOBILITY, 40, 132, 480, _("I have difficulty using the &keyboard or mouse"), a->ac_wiz_options, WZ_MOBILITY);
        ac_check(a, C_AC_WZ_ADMIN, 40, 158, 480, _("I want to set &administrative options"), a->ac_wiz_options, WZ_ADMIN_OPT);
        break;
    case WZ_COLOR: {
        int on = (s->contrast & ACC_ON) != 0;
        ac_note(a, C_AC_NOTE0, 28, 46, 500, _("Choose a colour scheme:"));
        ac_wiz_radio(a, C_AC_WZ_COLOR0, 40, 64, 480, _("Default colour scheme"), 2, !on);
        for (unsigned k = 0; k < 4; k++) {
            const char *name = acc_high_contrast_names[ac_wiz_scheme(k, (unsigned)a->ac_wiz_text)];
            ac_wiz_radio(a, C_AC_WZ_COLOR0 + 1 + (int)k, 40, 88 + 24 * (int)k, 480, D_("desktop", name), 2, on && !strcmp(s->scheme, name));
        }
        add(a, DU_LABEL, C_AC_NOTE1, 28, 192, 500, 16, _("Choose a mouse pointer:"));
        for (unsigned k = 0; k < ACC_POINTERS; k++)
            ac_wiz_radio(a, C_AC_WZ_POINTER0 + (int)k, 40 + 250 * (int)(k % 2), 212 + 24 * (int)(k / 2), 240, _(acc_pointer_names[k]), 3, s->pointer == k);
        break;
    }
    case WZ_SOUND: {
        int y=ac_wiz_question(a, 0, 50, _("Do you want visual warnings when the computer makes a sound (SoundSentry)?"), (s->sentry & ACC_ON) != 0);
        ac_wiz_question(a, 1, y, _("Do you want programs to show captions for the speech and sounds they make (ShowSounds)?"), s->show_sounds != 0);
        break;
    }
    case WZ_KEYS: {
        int y=ac_wiz_question(a, 0, 46, _("Do you want to press Shift, Ctrl or Alt one key at a time (StickyKeys)?"), (s->sticky & ACC_ON) != 0);
        y=ac_wiz_question(a, 1, y, _("Do you want to ignore quickly repeated keystrokes (BounceKeys)?"), (s->filter & ACC_ON) && s->filter_bounce);
        ac_wiz_question(a, 2, y, _("Do you want to hear a tone when pressing Caps Lock, Num Lock or Scroll Lock (ToggleKeys)?"), (s->toggle & ACC_ON) != 0);
        break;
    }
    case WZ_MOUSE:
        ac_wiz_question(a, 3, 46, _("Do you want to move the pointer with the numeric keypad (MouseKeys)?"), (s->mouse & ACC_ON) != 0);
        ac_note(a, C_AC_NOTE2, 28, 104, 500, _("Which hand do you use for the mouse?"));
        ac_wiz_radio(a, C_AC_WZ_YES0 + 8, 48, 122, 160, _("Right-handed"), 14, !a->ac_wiz_swap);
        ac_wiz_radio(a, C_AC_WZ_YES0 + 9, 220, 122, 160, _("Left-handed"), 14, a->ac_wiz_swap == 1);
        break;
    case WZ_ADMIN:
        ac_wiz_question(a, 5, 46, _("Do you want to turn off the accessibility features when the computer is idle?"), (s->timeout & ACC_ATF_ON) != 0);
        add(a, DU_LABEL, 2150, 48, 116, 120, 16, _("Idle time:"));
        { struct du_widget *w = ac_slider(a, C_AC_WZ_TIMEOUT, 180, 110, 220, 6, s->timeout_ms / 300000u ? s->timeout_ms / 300000u - 1 : 0); w->disabled = !(s->timeout & ACC_ATF_ON); }
        add(a, DU_LABEL, C_AC_WZ_TIMEOUT_V, 410, 116, 110, 17, "");
        ac_note(a, C_AC_NOTE3, 28, 160, 500, _("To use these settings on another computer, save them to a file and open the file there."));
        fit(add(a, DU_BUTTON, C_AC_WZ_SAVE, 48, 204, 150, 24, _("&Save Settings...")));
        break;
    default: { /* WZ_FINISH */
        static char summary[256];
        snprintf(summary, sizeof(summary), _("You have finished the Accessibility Wizard. Text size: %u dpi. Click Finish to keep the settings, "
                 "or Cancel to restore the previous ones."), a->ac_wiz_font ? (unsigned)wz_dpi[a->ac_wiz_text] : (unsigned)a->ac_wiz_dpi_before);
        ac_note(a, C_AC_WZ_SUMMARY, 28, 50, 500, summary);
        break;
    }
    }
    /* upd13b: on the window's command row (app.c leaves it to the wizard), Back and Next together, Cancel apart. */
    /* upd13c: on the first page Back is there, unavailable, as in every Windows 98 wizard. */
    {
        struct du_widget *back = fit(add(a, DU_BUTTON, C_AC_WZ_BACK, CP_WIDTH - 278, CP_HEIGHT - 34, 84, 24, _("< &Back")));
        back->anchors = DU_ANCHOR_RIGHT | DU_ANCHOR_BOTTOM; back->disabled = !a->ac_wiz_page;
    }
    struct du_widget *next = add(a, DU_BUTTON, C_AC_WZ_NEXT, CP_WIDTH - 194, CP_HEIGHT - 34, 84, 24,
                                 a->ac_wiz_page == WZ_FINISH ? _("Finish") : _("&Next >"));
    next->def = 1; next->anchors = DU_ANCHOR_RIGHT | DU_ANCHOR_BOTTOM;
    add(a, DU_BUTTON, C_AC_WZ_CANCEL, CP_WIDTH - 92, CP_HEIGHT - 34, 84, 24, _("Cancel"))->anchors = DU_ANCHOR_RIGHT | DU_ANCHOR_BOTTOM;
}
static void ac_build_sub(struct cp_app *a)
{
    if (a->ac_view == AC_V_WIZARD) { ac_build_wizard(a); return; }
    const struct access_settings *s = &a->cfg.access;
    struct du_widget *w;
    switch (a->ac_view) {
    case AC_V_STICKY:
        ac_hotkey_block(a, 50, s->sticky, _("&Use shortcut (Press the Shift key five times to turn StickyKeys on or off)"));
        ac_check(a, C_AC_S_LOCK, 28, 120, 500, _("Press modifier key t&wice to lock"), s->sticky, ACC_SKF_TRISTATE);
        ac_check(a, C_AC_S_TWO, 28, 144, 500, _("T&urn StickyKeys off if two keys are pressed at once"), s->sticky, ACC_SKF_TWOKEYSOFF);
        ac_check(a, C_AC_S_AUDIBLE, 28, 168, 500, _("Make &sounds when modifier key is pressed"), s->sticky, ACC_SKF_AUDIBLE);
        ac_check(a, C_AC_INDICATOR, 28, 192, 500, _("Show StickyKeys status on &screen"), s->sticky, ACC_INDICATOR);
        break;
    case AC_V_FILTER: {
        ac_check(a, C_AC_HOTKEY, 28, 46, 500, _("&Use shortcut (Hold the right Shift key for eight seconds to turn FilterKeys on or off)"), s->filter, ACC_HOTKEY);
        const unsigned mode = s->filter_bounce ? 2 : 1;
        w = add(a, DU_RADIO, C_AC_F_MODE1, 28, 72, 500, 22, _("Ignore quick keystrokes and slow down the repeat rate (SlowKeys and RepeatKeys)"));
        w->total = 1; w->value = mode == 1;
        add(a, DU_LABEL, 2110, 48, 98, 150, 14, _("Acceptance delay:"));
        ac_slider(a, C_AC_F_WAIT, 200, 98, 220, AC_COUNT(ac_wait_ms), ac_nearest(ac_wait_ms, AC_COUNT(ac_wait_ms), s->filter_wait ? s->filter_wait : 1000));
        add(a, DU_LABEL, C_AC_F_WAIT_V, 430, 98, 90, 17, "");
        add(a, DU_LABEL, 2111, 48, 120, 150, 14, _("Repeat delay:"));
        ac_slider(a, C_AC_F_DELAY, 200, 120, 220, AC_COUNT(ac_repeat_ms), ac_nearest(ac_repeat_ms, AC_COUNT(ac_repeat_ms), s->filter_delay ? s->filter_delay : 1000));
        add(a, DU_LABEL, C_AC_F_DELAY_V, 430, 120, 90, 17, "");
        add(a, DU_LABEL, 2112, 48, 142, 150, 14, _("Repeat rate:"));
        ac_slider(a, C_AC_F_REPEAT, 200, 142, 220, AC_COUNT(ac_repeat_ms), ac_nearest(ac_repeat_ms, AC_COUNT(ac_repeat_ms), s->filter_repeat ? s->filter_repeat : 500));
        add(a, DU_LABEL, C_AC_F_REPEAT_V, 430, 142, 90, 17, "");
        ac_check(a, C_AC_F_NOREPEAT, 48, 162, 480, _("&No keyboard repeat"), s->filter, ACC_FKF_NOREPEAT);
        w = add(a, DU_RADIO, C_AC_F_MODE2, 28, 192, 500, 22, _("Ignore repeated keystrokes (BounceKeys)"));
        w->total = 1; w->value = mode == 2;
        add(a, DU_LABEL, 2113, 48, 218, 150, 14, _("Wait before accepting:"));
        ac_slider(a, C_AC_F_BOUNCE, 200, 218, 220, AC_COUNT(ac_bounce_ms), ac_nearest(ac_bounce_ms, AC_COUNT(ac_bounce_ms), s->filter_bounce ? s->filter_bounce : 500));
        add(a, DU_LABEL, C_AC_F_BOUNCE_V, 430, 218, 90, 17, "");
        ac_check(a, C_AC_F_CLICK, 28, 242, 500, _("&Beep when keys pressed or accepted"), s->filter, ACC_FKF_CLICK);
        ac_check(a, C_AC_INDICATOR, 28, 264, 500, _("Show FilterKey status on &screen"), s->filter, ACC_INDICATOR);
        ac_check(a, C_AC_CONFIRM, 28, 286, 250, _("&Give warning message"), s->filter, ACC_CONFIRM);
        ac_check(a, C_AC_SOUND, 280, 286, 250, _("Make a &sound"), s->filter, ACC_SOUND);
        break;
    }
    case AC_V_TOGGLE:
        ac_hotkey_block(a, 50, s->toggle, _("&Use shortcut (Hold down Num Lock for five seconds to turn ToggleKeys on or off)"));
        break;
    case AC_V_SENTRY: {
        add(a, DU_LABEL, C_AC_NOTE0, 28, 50, 500, 16, _("Choose the warning for sounds from programs and windowed DOS programs:"));
        const char *const effects[4] = {_("&None"), _("Flash source &caption bar"), _("Flash source &window"), _("Flash &desktop")};
        for (unsigned k = 0; k < 4; k++) {
            w = add(a, DU_RADIO, C_AC_SS0 + (int)k, 40, 76 + (int)k * 28, 400, 22, effects[k]);
            w->total = 2; w->value = s->sentry_effect == k;
        }
        add(a, DU_LABEL, C_AC_NOTE1, 28, 200, 490, 16, _("Full-screen DOS (graphics uses a display flash):"));
        const char *const dos_effects[]={_("None"), _("Flash screen border"), _("Flash display")};
        static const unsigned dos_values[]={0,2,3};
        for (unsigned k=0;k<3;k++) {
            w=add(a,DU_RADIO,C_AC_DOS0+(int)k,40,226+(int)k*28,400,22,dos_effects[k]);
            w->total=3; w->value=s->sentry_dos==dos_values[k];
        }
        break;
    }
    case AC_V_CONTRAST:
        ac_hotkey_block(a, 50, s->contrast, _("&Use shortcut (Press left Alt+left Shift+Print Screen to turn High Contrast on or off)"));
        add(a, DU_LABEL, C_AC_NOTE0, 28, 128, 300, 16, _("Choose a high contrast scheme:"));
        for (unsigned k = 0; acc_high_contrast_names[k]; k++)
            a->ac_items[k] = (struct du_item){.text = {D_("desktop", acc_high_contrast_names[k]), D_("desktop", hc_palettes[k].description)}, .selected = !strcmp(s->scheme, acc_high_contrast_names[k])};
        w = add(a, DU_LISTVIEW, C_AC_SCHEMES, 28, 148, 500, 90, ""); w->items = a->ac_items; w->count = HC_COUNT; w->view = DU_DETAILS;
        w->column_count = 2; w->columns[0] = (struct du_column){_("Scheme"), 254, 0}; w->columns[1] = (struct du_column){_("Colours"), 226, 0};
        for (unsigned k = 0; k < HC_COUNT; k++) if (!strcmp(s->scheme, acc_high_contrast_names[k])) w->active = k;
        du_list_ensure(w,w->active);
        ac_note(a, C_AC_NOTE1, 28, 246, 500, _("The scheme applies to the desktop, the Control Panel and every program that follows the system theme."));
        break;
    case AC_V_MOUSE: {
        ac_hotkey_block(a, 46, s->mouse, _("&Use shortcut (Press left Alt+left Shift+Num Lock to turn MouseKeys on or off)"));
        add(a, DU_LABEL, 2120, 28, 120, 230, 16, _("Use MouseKeys when Num Lock is:"));
        w = add(a, DU_RADIO, C_AC_M_NUM0, 270, 118, 70, 22, _("O&n")); w->total = 3; w->value = (s->mouse & ACC_MKF_REPLACENUMBERS) != 0;
        w = add(a, DU_RADIO, C_AC_M_NUM1, 346, 118, 70, 22, _("O&ff")); w->total = 3; w->value = !(s->mouse & ACC_MKF_REPLACENUMBERS);
        add(a, DU_LABEL, 2121, 28, 148, 150, 14, _("Top speed:"));
        ac_slider(a, C_AC_M_SPEED, 180, 148, 230, AC_COUNT(ac_speed_steps), ac_nearest(ac_speed_steps, AC_COUNT(ac_speed_steps), s->mouse_max));
        add(a, DU_LABEL, C_AC_M_SPEED_V, 420, 148, 100, 17, "");
        add(a, DU_LABEL, 2122, 28, 172, 150, 14, _("Acceleration:"));
        ac_slider(a, C_AC_M_TIME, 180, 172, 230, AC_COUNT(ac_time_ms), ac_nearest(ac_time_ms, AC_COUNT(ac_time_ms), s->mouse_time));
        add(a, DU_LABEL, C_AC_M_TIME_V, 420, 172, 100, 17, "");
        ac_check(a, C_AC_M_MOD, 28, 198, 500, _("&Hold down Ctrl to speed up and Shift to slow down"), s->mouse, ACC_MKF_MODIFIERS);
        add(a, DU_LABEL, 2123, 48, 224, 130, 14, _("Ctrl speed-up:"));
        ac_slider(a, C_AC_M_CTRL, 180, 224, 230, AC_COUNT(ac_ctrl_steps), ac_nearest(ac_ctrl_steps, AC_COUNT(ac_ctrl_steps), s->mouse_ctrl));
        add(a, DU_LABEL, C_AC_M_CTRL_V, 420, 224, 100, 17, "");
        ac_check(a, C_AC_INDICATOR, 28, 250, 500, _("Show MouseKey status on &screen"), s->mouse, ACC_INDICATOR);
        break;
    }
    case AC_V_MAGNIFIER:
        ac_check(a, C_AC_G_ON, 28, 46, 400, _("Use &Magnifier"), s->mag_on ? ACC_ON : 0, ACC_ON);
        add(a, DU_LABEL, 2130, 28, 78, 150, 14, _("Magnification level:"));
        ac_slider(a, C_AC_G_LEVEL, 180, 78, 230, ACC_MAG_LEVEL_MAX, s->mag_level - 1);
        add(a, DU_LABEL, C_AC_G_LEVEL_V, 420, 78, 100, 17, "");
        add(a, DU_LABEL, 2131, 28, 106, 150, 14, _("Panel height:"));
        ac_slider(a, C_AC_G_SIZE, 180, 106, 230, (ACC_MAG_PERCENT_MAX - ACC_MAG_PERCENT_MIN) / 5 + 1, (s->mag_percent - ACC_MAG_PERCENT_MIN) / 5);
        add(a, DU_LABEL, C_AC_G_SIZE_V, 420, 106, 100, 17, "");
        add(a, DU_LABEL, 2132, 28, 136, 400, 14, _("Tracking:"));
        ac_check(a, C_AC_G_MOUSE, 48, 156, 210, _("Follow &mouse cursor"), s->mag_follow, ACC_MAG_MOUSE);
        ac_check(a, C_AC_G_FOCUS, 48, 180, 210, _("Follow &keyboard focus"), s->mag_follow, ACC_MAG_FOCUS);
        ac_check(a, C_AC_G_TEXT, 48, 204, 210, _("Follow &text editing"), s->mag_follow, ACC_MAG_TEXT);
        ac_check(a, C_AC_G_INVERT, 28, 232, 230, _("&Invert colours"), s->mag_invert ? ACC_ON : 0, ACC_ON);
        /* Windows 98 Magnifier, Colors: "Use High Contrast scheme" switches the system-wide High Contrast flag. */
        ac_check(a, C_AC_G_CONTRAST, 28, 256, 230, _("Use &High Contrast scheme"), s->contrast, ACC_ON);
        w = add(a, DU_RADIO, C_AC_G_TOP, 270, 156, 240, 22, _("Dock at the &top")); w->total = 4; w->value = s->mag_dock == ACC_DOCK_TOP;
        w = add(a, DU_RADIO, C_AC_G_BOTTOM, 270, 180, 240, 22, _("Dock at the &bottom")); w->total = 4; w->value = s->mag_dock == ACC_DOCK_BOTTOM;
        ac_note(a, C_AC_NOTE1, 270, 204, 250, _("Win+Up and Win+Down change the level, Win+Page Up inverts, Win+Page Down toggles mouse tracking."));
        break;
    case AC_V_SERIAL: {
        /* Windows 98 Settings for SerialKeys: the serial port and the baud rate of the communications aid. */
        add(a, DU_LABEL, C_AC_NOTE0, 28, 50, 500, 16, _("Choose the serial port and the baud rate of your SerialKey device:"));
        add(a, DU_LABEL, 2140, 28, 84, 120, 16, _("Serial &port:"));
        for (unsigned k = 0; k < SK_PORT_MAX; k++) {
            snprintf(a->ac_port_text[k], sizeof(a->ac_port_text[k]), "COM%u", k + 1);
            a->ac_ports[k] = (struct du_item){.text = {a->ac_port_text[k]}};
        }
        w = add(a, DU_COMBO, C_AC_SK_PORT, 160, 80, 140, 24, ""); du_combo_set(w, a->ac_ports, SK_PORT_MAX, (int)s->serial_port - 1);
        add(a, DU_LABEL, 2141, 28, 118, 120, 16, _("&Baud rate:"));
        int baud = 0;
        for (unsigned k = 0; k < SK_BAUD_RATES; k++) {
            snprintf(a->ac_baud_text[k], sizeof(a->ac_baud_text[k]), "%u", (unsigned)sk_baud_rates[k]);
            a->ac_bauds[k] = (struct du_item){.text = {a->ac_baud_text[k]}};
            if (sk_baud_rates[k] == s->serial_baud) baud = (int)k;
        }
        w = add(a, DU_COMBO, C_AC_SK_BAUD, 160, 114, 140, 24, ""); du_combo_set(w, a->ac_bauds, SK_BAUD_RATES, baud);
        ac_note(a, C_AC_NOTE1, 28, 156, 500, _("The device sends GIDEI commands. While SerialKeys is on, the port is not available to other programs; "
                "three NUL characters reset the device link to 300 baud."));
        break;
    }
    default: break;
    }
    ac_ok_cancel(a);
}
static void ac_sync(struct cp_app *a)
{
    const struct access_settings *s = &a->cfg.access;
    char t[40];
    if (a->ac_view == AC_V_FILTER) {
        ac_seconds(a, C_AC_F_WAIT_V, ac_wait_ms[ac_nearest(ac_wait_ms, AC_COUNT(ac_wait_ms), s->filter_wait ? s->filter_wait : 1000)]);
        ac_seconds(a, C_AC_F_DELAY_V, ac_repeat_ms[ac_nearest(ac_repeat_ms, AC_COUNT(ac_repeat_ms), s->filter_delay ? s->filter_delay : 1000)]);
        ac_seconds(a, C_AC_F_REPEAT_V, ac_repeat_ms[ac_nearest(ac_repeat_ms, AC_COUNT(ac_repeat_ms), s->filter_repeat ? s->filter_repeat : 500)]);
        ac_seconds(a, C_AC_F_BOUNCE_V, ac_bounce_ms[ac_nearest(ac_bounce_ms, AC_COUNT(ac_bounce_ms), s->filter_bounce ? s->filter_bounce : 500)]);
        int bounce = s->filter_bounce != 0;
        struct du_widget *w;
        if ((w = du_get(a->ui, C_AC_F_WAIT))) w->disabled = bounce;
        if ((w = du_get(a->ui, C_AC_F_DELAY))) w->disabled = bounce;
        if ((w = du_get(a->ui, C_AC_F_REPEAT))) w->disabled = bounce || (s->filter & ACC_FKF_NOREPEAT);
        if ((w = du_get(a->ui, C_AC_F_NOREPEAT))) w->disabled = 0;
        if ((w = du_get(a->ui, C_AC_F_BOUNCE))) w->disabled = !bounce;
    } else if (a->ac_view == AC_V_MOUSE) {
        snprintf(t, sizeof(t), "%u pixels/s", s->mouse_max); text(a, C_AC_M_SPEED_V, t);
        ac_seconds(a, C_AC_M_TIME_V, s->mouse_time);
        snprintf(t, sizeof(t), P_("%u times", "%u times", s->mouse_ctrl), s->mouse_ctrl); text(a, C_AC_M_CTRL_V, t);
        struct du_widget *w;
        if ((w = du_get(a->ui, C_AC_M_CTRL))) w->disabled = !(s->mouse & ACC_MKF_MODIFIERS);
    } else if (a->ac_view == AC_V_MAGNIFIER) {
        snprintf(t, sizeof(t), "%ux", s->mag_level); text(a, C_AC_G_LEVEL_V, t);
        snprintf(t, sizeof(t), _("%u%% of the screen"), s->mag_percent); text(a, C_AC_G_SIZE_V, t);
    } else if (a->ac_view == AC_V_WIZARD && a->ac_wiz_page == WZ_ADMIN) {
        unsigned minutes = s->timeout_ms / 60000u;
        snprintf(t, sizeof(t), P_("%u minutes", "%u minutes", minutes), minutes); text(a, C_AC_WZ_TIMEOUT_V, t);
    } else if (a->ac_view == AC_V_MAIN && a->ac_tab == AC_GENERAL) {
        unsigned minutes = s->timeout_ms / 60000u;
        snprintf(t, sizeof(t), P_("%u minutes", "%u minutes", minutes), minutes); text(a, C_AC_TIMEOUT_V, t);
        struct du_widget *w;
        if ((w = du_get(a->ui, C_AC_TIMEOUT_MIN))) { w->value = (int)(minutes / 5u ? minutes / 5u - 1 : 0); w->disabled = !(s->timeout & ACC_ATF_ON); }
        if ((w = du_get(a->ui, C_AC_FEEDBACK))) w->disabled = !(s->timeout & ACC_ATF_ON);
    }
}
static void ac_build(struct cp_app *a)
{
    struct du_widget *w = du_get(a->ui, C_TABS);
    ac_line_count = 0;
    if (a->ac_view == AC_V_MAIN) {
        for (unsigned k = 0; k < AC_TABS; k++) a->ac_tabs[k].text[0] = _(ac_tab_names[k]);
        w->id = C_AC_TABS; w->items = a->ac_tabs; w->count = AC_TABS; w->active = (unsigned)a->ac_tab;
        ac_build_main(a);
    } else {
        a->ac_tabs[0].text[0] = a->ac_view == AC_V_WIZARD ? _(wz_titles[a->ac_wiz_page]) : _(ac_view_names[a->ac_view]);
        w->id = C_AC_TABS; w->items = a->ac_tabs; w->count = 1; w->active = 0;
        ac_build_sub(a);
    }
    ac_sync(a);
}
static void ac_goto(struct cp_app *a, int view)
{
    if (view != AC_V_MAIN && a->ac_view == AC_V_MAIN) a->ac_backup = a->cfg.access;
    a->ac_view = view;
    build(a);
}
/* The flag word a sub-view's common check boxes edit. */
static uint32_t *ac_flags(struct cp_app *a)
{
    struct access_settings *s = &a->cfg.access;
    switch (a->ac_view) {
    case AC_V_STICKY: return &s->sticky;
    case AC_V_FILTER: return &s->filter;
    case AC_V_TOGGLE: return &s->toggle;
    case AC_V_CONTRAST: return &s->contrast;
    case AC_V_MOUSE: return &s->mouse;
    case AC_V_SERIAL: return &s->serial;
    default: return NULL;
    }
}
static void ac_flag(uint32_t *word, unsigned bit, int on) { if (on) *word |= bit; else *word &= ~bit; }

/* 1 when the event belongs to Accessibility Options. */
static int ac_event(struct cp_app *a, const struct du_event *e)
{
    if (a->page != CP_ACCESS) return 0;
    if (e->id == C_AC_ACW_CONFIRM) { if (e->type == DU_EV_DIALOG && !e->index) ac_acw_apply(a); return 1; }
    if (a->ac_view == AC_V_WIZARD && ac_wiz_event(a, e)) return 1;
    struct access_settings *s = &a->cfg.access;
    struct du_ui *u = a->ui;
    int change = e->type == DU_EV_CHANGE || e->type == DU_EV_ACTIVATE;
    int on = e->id >= C_AC_STICKY_ON && u && du_get(u, e->id) ? du_get(u, e->id)->value != 0 : 0;
    uint32_t *flags = ac_flags(a);
    switch (e->id) {
    case C_AC_TABS:
        if (e->type == DU_EV_SELECT && a->ac_view == AC_V_MAIN && e->index >= 0 && e->index < AC_TABS && e->index != a->ac_tab) { a->ac_tab = e->index; build(a); }
        return 1;
    case C_AC_OK: if (e->type == DU_EV_ACTIVATE) { ac_save(a); ac_goto(a, AC_V_MAIN); } return 1;
    case C_AC_CANCEL:
        if (e->type == DU_EV_ACTIVATE) { a->cfg.access = a->ac_backup; ac_save(a); ac_goto(a, AC_V_MAIN); }
        return 1;
    /* main page */
    case C_AC_STICKY_ON: if (change) { ac_flag(&s->sticky, ACC_ON, on); ac_save(a); } return 1;
    case C_AC_FILTER_ON: if (change) { ac_flag(&s->filter, ACC_ON, on); ac_save(a); } return 1;
    case C_AC_TOGGLE_ON: if (change) { ac_flag(&s->toggle, ACC_ON, on); ac_save(a); } return 1;
    case C_AC_SENTRY_ON:
        if (change) {
            ac_flag(&s->sentry, ACC_ON, on);
            if (on && !s->sentry_effect) s->sentry_effect = ACC_SS_DISPLAY;   /* switched on with no warning chosen: flash the desktop */
            ac_save(a);
        }
        return 1;
    case C_AC_SHOW_ON: if (change) { s->show_sounds = on; ac_save(a); } return 1;
    case C_AC_HC_ON: if (change) { ac_flag(&s->contrast, ACC_ON, on); ac_save(a); } return 1;
    case C_AC_MAG_ON: if (change) { s->mag_on = on; ac_save(a); } return 1;
    case C_AC_MOUSE_ON: if (change) { ac_flag(&s->mouse, ACC_ON, on); ac_save(a); } return 1;
    case C_AC_STICKY_SET: if (e->type == DU_EV_ACTIVATE) ac_goto(a, AC_V_STICKY); return 1;
    case C_AC_FILTER_SET: if (e->type == DU_EV_ACTIVATE) ac_goto(a, AC_V_FILTER); return 1;
    case C_AC_TOGGLE_SET: if (e->type == DU_EV_ACTIVATE) ac_goto(a, AC_V_TOGGLE); return 1;
    case C_AC_SENTRY_SET: if (e->type == DU_EV_ACTIVATE) ac_goto(a, AC_V_SENTRY); return 1;
    case C_AC_HC_SET: if (e->type == DU_EV_ACTIVATE) ac_goto(a, AC_V_CONTRAST); return 1;
    case C_AC_MOUSE_SET: if (e->type == DU_EV_ACTIVATE) ac_goto(a, AC_V_MOUSE); return 1;
    case C_AC_MAG_SET: if (e->type == DU_EV_ACTIVATE) ac_goto(a, AC_V_MAGNIFIER); return 1;
    case C_AC_POINTERS:
        if (e->type == DU_EV_SELECT && e->index >= 0 && e->index < ACC_POINTERS) {
            s->pointer = (uint32_t)e->index; ac_save(a);
            for (unsigned k = 0; k < ACC_POINTERS; k++) a->ac_items[k].selected = k == s->pointer;
        }
        return 1;
    case C_AC_TIMEOUT_ON: if (change) { ac_flag(&s->timeout, ACC_ATF_ON, on); ac_save(a); ac_sync(a); } return 1;
    case C_AC_TIMEOUT_MIN:
        if (e->type == DU_EV_CHANGE) { s->timeout_ms = (uint32_t)(e->index + 1) * 5u * 60000u; ac_save(a); ac_sync(a); }
        return 1;
    case C_AC_FEEDBACK: if (change) { ac_flag(&s->timeout, ACC_ATF_FEEDBACK, on); ac_save(a); } return 1;
    case C_AC_STATUS_ON: if (change) { s->status = on; ac_save(a); } return 1;
    case C_AC_STATUS_FLOAT: if(change) {s->status_floating=on;ac_save(a);} return 1;
    case C_AC_STATUS_SIZE:
        if(e->type==DU_EV_SELECT && e->index>=0 && e->index<3) {s->status_size=(unsigned)e->index+1;ac_save(a);} return 1;
    case C_AC_SERIAL: if (change) { ac_flag(&s->serial, ACC_ON, on); ac_save(a); } return 1;
    case C_AC_SERIAL_SET: if (e->type == DU_EV_ACTIVATE) ac_goto(a, AC_V_SERIAL); return 1;
    case C_AC_WIZ_START: if (e->type == DU_EV_ACTIVATE) ac_wiz_open(a); return 1;
    case C_AC_SK_PORT:
        if (e->type == DU_EV_SELECT && e->index >= 0 && (unsigned)e->index < SK_PORT_MAX) { s->serial_port = (uint32_t)e->index + 1; ac_save(a); }
        return 1;
    case C_AC_SK_BAUD:
        if (e->type == DU_EV_SELECT && e->index >= 0 && (unsigned)e->index < SK_BAUD_RATES) { s->serial_baud = sk_baud_rates[e->index]; ac_save(a); }
        return 1;
    case C_AC_G_CONTRAST: if (change) { ac_flag(&s->contrast, ACC_ON, on); ac_save(a); } return 1;
    /* sub-views: the shared check boxes */
    case C_AC_HOTKEY: if (change && flags) { ac_flag(flags, ACC_HOTKEY, on); ac_save(a); } return 1;
    case C_AC_CONFIRM: if (change && flags) { ac_flag(flags, ACC_CONFIRM, on); ac_save(a); } return 1;
    case C_AC_SOUND: if (change && flags) { ac_flag(flags, ACC_SOUND, on); ac_save(a); } return 1;
    case C_AC_INDICATOR: if (change && flags) { ac_flag(flags, ACC_INDICATOR, on); ac_save(a); } return 1;
    case C_AC_S_LOCK: if (change) { ac_flag(&s->sticky, ACC_SKF_TRISTATE, on); ac_save(a); } return 1;
    case C_AC_S_TWO: if (change) { ac_flag(&s->sticky, ACC_SKF_TWOKEYSOFF, on); ac_save(a); } return 1;
    case C_AC_S_AUDIBLE: if (change) { ac_flag(&s->sticky, ACC_SKF_AUDIBLE, on); ac_save(a); } return 1;
    /* FilterKeys */
    case C_AC_F_MODE1: case C_AC_F_MODE2:
        if (e->type == DU_EV_CHANGE && e->index) {
            if (e->id == C_AC_F_MODE2) {   /* BounceKeys excludes the other two (FILTERKEYS: iBounceMSec) */
                if (!s->filter_bounce) s->filter_bounce = 500;
                s->filter_wait = s->filter_delay = s->filter_repeat = 0;
            } else {
                s->filter_bounce = 0;
                if (!s->filter_wait) s->filter_wait = 1000;
                if (!s->filter_delay) s->filter_delay = 1000;
                if (!s->filter_repeat) s->filter_repeat = 500;
            }
            ac_save(a); ac_sync(a);
        }
        return 1;
    case C_AC_F_WAIT: if (e->type == DU_EV_CHANGE && e->index >= 0 && (unsigned)e->index < AC_COUNT(ac_wait_ms)) { s->filter_wait = ac_wait_ms[e->index]; s->filter_bounce = 0; ac_save(a); ac_sync(a); } return 1;
    case C_AC_F_DELAY: if (e->type == DU_EV_CHANGE && e->index >= 0 && (unsigned)e->index < AC_COUNT(ac_repeat_ms)) { s->filter_delay = ac_repeat_ms[e->index]; s->filter_bounce = 0; ac_save(a); ac_sync(a); } return 1;
    case C_AC_F_REPEAT: if (e->type == DU_EV_CHANGE && e->index >= 0 && (unsigned)e->index < AC_COUNT(ac_repeat_ms)) { s->filter_repeat = ac_repeat_ms[e->index]; s->filter_bounce = 0; ac_save(a); ac_sync(a); } return 1;
    case C_AC_F_BOUNCE: if (e->type == DU_EV_CHANGE && e->index >= 0 && (unsigned)e->index < AC_COUNT(ac_bounce_ms)) { s->filter_bounce = ac_bounce_ms[e->index]; s->filter_wait = s->filter_delay = s->filter_repeat = 0; ac_save(a); ac_sync(a); } return 1;
    case C_AC_F_NOREPEAT: if (change) { ac_flag(&s->filter, ACC_FKF_NOREPEAT, on); ac_save(a); ac_sync(a); } return 1;
    case C_AC_F_CLICK: if (change) { ac_flag(&s->filter, ACC_FKF_CLICK, on); ac_save(a); } return 1;
    /* SoundSentry */
    case C_AC_SS0: case C_AC_SS1: case C_AC_SS2: case C_AC_SS3:
        if (e->type == DU_EV_CHANGE && e->index) { s->sentry_effect = (uint32_t)(e->id - C_AC_SS0); ac_save(a); }
        return 1;
    case C_AC_DOS0: case C_AC_DOS2: case C_AC_DOS3:
        if (e->type==DU_EV_CHANGE && e->index) {
            static const unsigned effects[]={0,2,3};
            s->sentry_dos=effects[e->id-C_AC_DOS0]; ac_save(a);
        }
        return 1;
    /* High Contrast */
    case C_AC_SCHEMES:
        if (e->type == DU_EV_SELECT && e->index >= 0 && (unsigned)e->index < HC_COUNT) {
            snprintf(s->scheme, sizeof(s->scheme), "%s", acc_high_contrast_names[e->index]); ac_save(a);
            for (unsigned k = 0; k < HC_COUNT; k++) a->ac_items[k].selected = k == (unsigned)e->index;
        }
        return 1;
    /* MouseKeys */
    case C_AC_M_NUM0: case C_AC_M_NUM1:
        if (e->type == DU_EV_CHANGE && e->index) { ac_flag(&s->mouse, ACC_MKF_REPLACENUMBERS, e->id == C_AC_M_NUM0); ac_save(a); }
        return 1;
    case C_AC_M_MOD: if (change) { ac_flag(&s->mouse, ACC_MKF_MODIFIERS, on); ac_save(a); ac_sync(a); } return 1;
    case C_AC_M_SPEED: if (e->type == DU_EV_CHANGE && e->index >= 0 && (unsigned)e->index < AC_COUNT(ac_speed_steps)) { s->mouse_max = ac_speed_steps[e->index]; ac_save(a); ac_sync(a); } return 1;
    case C_AC_M_TIME: if (e->type == DU_EV_CHANGE && e->index >= 0 && (unsigned)e->index < AC_COUNT(ac_time_ms)) { s->mouse_time = ac_time_ms[e->index]; ac_save(a); ac_sync(a); } return 1;
    case C_AC_M_CTRL: if (e->type == DU_EV_CHANGE && e->index >= 0 && (unsigned)e->index < AC_COUNT(ac_ctrl_steps)) { s->mouse_ctrl = ac_ctrl_steps[e->index]; ac_save(a); ac_sync(a); } return 1;
    /* Magnifier */
    case C_AC_G_ON: if (change) { s->mag_on = on; ac_save(a); } return 1;
    case C_AC_G_LEVEL: if (e->type == DU_EV_CHANGE && e->index >= 0 && e->index < (int)ACC_MAG_LEVEL_MAX) { s->mag_level = (uint32_t)e->index + 1; ac_save(a); ac_sync(a); } return 1;
    case C_AC_G_SIZE: if (e->type == DU_EV_CHANGE && e->index >= 0 && e->index <= (int)((ACC_MAG_PERCENT_MAX - ACC_MAG_PERCENT_MIN) / 5)) { s->mag_percent = ACC_MAG_PERCENT_MIN + (uint32_t)e->index * 5; ac_save(a); ac_sync(a); } return 1;
    case C_AC_G_MOUSE: if (change) { ac_flag(&s->mag_follow, ACC_MAG_MOUSE, on); ac_save(a); } return 1;
    case C_AC_G_FOCUS: if (change) { ac_flag(&s->mag_follow, ACC_MAG_FOCUS, on); ac_save(a); } return 1;
    case C_AC_G_TEXT: if (change) { ac_flag(&s->mag_follow, ACC_MAG_TEXT, on); ac_save(a); } return 1;
    case C_AC_G_INVERT: if (change) { s->mag_invert = on; ac_save(a); } return 1;
    case C_AC_G_TOP: case C_AC_G_BOTTOM:
        if (e->type == DU_EV_CHANGE && e->index) { s->mag_dock = e->id == C_AC_G_BOTTOM ? ACC_DOCK_BOTTOM : ACC_DOCK_TOP; ac_save(a); }
        return 1;
    default: return 0;
    }
}
/* Once a second: the desktop may have switched a feature with a hot key. */
static void ac_tick(struct cp_app *a)
{
    if (a->page != CP_ACCESS) return;
    struct access_settings before = a->cfg.access;
    ac_refresh_from_file(a);
    if (memcmp(&before, &a->cfg.access, sizeof(before))) build(a);
}
