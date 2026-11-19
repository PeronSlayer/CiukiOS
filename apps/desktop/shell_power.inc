/* SPDX-License-Identifier: MIT
 * fx-powerdisp (docs/design/power-display.md), included by shell.c after
 * the G11 power section: the tray battery gauge, the battery flyout with the
 * brightness slider and the brightness OSD.
 *
 * Windows 98 behaviour (Power Management Properties, Power Meter; the tray
 * "power meter" icon: a battery whose fill is the charge, a plug on AC, the
 * tooltip "1 hr 25 min (78%) remaining"), CiukiOS visuals: the gauge is drawn
 * in the bar's ink with the theme accent as charge, amber at the user's
 * low-battery alarm level and red at the critical level. A left click opens
 * the flyout (each battery, the source, the scheme — a click on it opens the
 * G11 scheme menu —, brightness, Power Options and Power Meter); the right
 * click keeps the G11 menu. The OSD shows firmware/Fn-key brightness changes
 * for two seconds, never over a full-screen lease, the screen saver or a
 * monitor in power saving. */

#define PF_PAD 10
#define PF_SLIDER_H 22
#define PF_LINK_H 20
#define PF_MIN_W 240
#define PF_MAX_W 440
#define OSD_W 240
#define OSD_H 64
#define OSD_NS 2000000000ull

static struct desk_box power_icon_box(const struct desktop *d) { return desk_shell_tray_icon_box(d, SH_TRAY_POWER); }

/* ---- gauge --------------------------------------------------------------- */
static int power_level_colour(const struct desktop *d, int percent, uint32_t *colour)
{
    const struct pp_config *c = &d->sh.power_cfg;
    int critical = c->critical.enabled ? c->critical.level : 3, low = c->low.enabled ? c->low.level : 10;
    *colour = percent <= critical ? 0xd02a2au : percent <= low ? 0xe8a317u : desk_theme->accent;
    return percent <= critical ? 2 : percent <= low ? 1 : 0;
}
static void glyph(struct du_canvas *c, int x, int y, const uint8_t *rows, int n, uint32_t ink)
{
    for (int r = 0; r < n; r++) for (int col = 0; col < 8; col++)
        if (rows[r] & (0x80u >> col)) du_fill(c, (struct du_rect){x + col, y + r, 1, 1}, ink);
}
/* 16 x 16: the battery body (14 x 9) with its terminal, the charge inside;
 * a plug above it on AC, a bolt over the charge while charging. Unknown
 * charge: a hatched body. The empty bay of an APM laptop does not change
 * the drawing (fx-18). */
static void power_gauge(struct desktop *d, struct du_canvas *c, struct desk_box b)
{
    const struct pp_summary *s = &d->sh.power_summary;
    uint32_t ink = desk_theme->topbar_text, dim = desk_mix(desk_theme->topbar_text, desk_theme->topbar, 110);
    struct du_rect body = {b.x, b.y + 5, 14, 9};
    du_outline(c, body, ink);
    du_fill(c, (struct du_rect){b.x + 14, b.y + 7, 2, 5}, ink);
    struct du_rect inner = {body.x + 2, body.y + 2, body.w - 4, body.h - 4};
    if (s->valid && s->batteries && s->percent >= 0) {
        uint32_t colour; power_level_colour(d, s->percent, &colour);
        int w = (s->percent * inner.w + 50) / 100;
        if (!w && s->percent > 0) w = 1;
        if (w) du_fill(c, (struct du_rect){inner.x, inner.y, w, inner.h}, colour);
    } else if (s->valid && s->batteries) du_checker(c, inner, dim, desk_theme->topbar);
    if (s->valid && s->ac == 1) {
        static const uint8_t plug[5] = {0x48, 0x48, 0xfc, 0x78, 0x30};   /* two prongs, the head, the cable */
        glyph(c, b.x + 3, b.y, plug, 5, ink);
    }
    if (s->valid && s->charging) {
        static const uint8_t bolt[7] = {0x18, 0x30, 0x60, 0xf8, 0x30, 0x60, 0x40};
        glyph(c, b.x + 4, body.y + 1, bolt, 7, 0xffd84au);
    }
}

/* ---- flyout -------------------------------------------------------------- */
struct power_layout {
    struct desk_box box, scheme, slider, links[2];
    int rows, brightness, settable, hint_y, label_y, title_y, first_row_y, source_y;
    char title[96], lines[CIUKI_POWER_BATTERIES][112], source[80], scheme_text[80], label[80], hint[112];
};
static int power_shown_index(const struct desktop *d)
{
    const struct ciuki_backlight *b = &d->sh.backlight;
    if (d->sh.brightness_pick) return d->sh.brightness_pick - 1;
    return b->current < b->levels ? (int)b->current : -1;
}
static void power_layout(const struct desktop *d, struct power_layout *l)
{
    memset(l, 0, sizeof(*l));
    const struct pp_summary *s = &d->sh.power_summary;
    const struct ciuki_power_status *p = &d->sh.power_status;
    const struct pp_config *c = &d->sh.power_cfg;
    pp_tooltip(s, NULL, l->title, sizeof(l->title));
    unsigned bays = p->version == CIUKI_POWER_VERSION && p->battery_count <= CIUKI_POWER_BATTERIES ? p->battery_count : 0;
    for (unsigned i = 0; i < bays; i++) pp_battery_line(&p->batteries[i], i + 1, l->lines[l->rows++], sizeof(l->lines[0]));
    snprintf(l->source, sizeof(l->source), _("Power source: %s"), !s->valid || (s->ac == 2 && !s->on_battery) ? C_("power source","Unknown") :
             s->on_battery ? _("Batteries") : _("AC power"));
    snprintf(l->scheme_text, sizeof(l->scheme_text), _("Power scheme: %s"), _(c->schemes[pp_active(c, s)].name));
    l->brightness = pp_backlight_usable(&d->sh.backlight);
    l->settable = l->brightness && (d->sh.backlight.flags & CIUKI_BACKLIGHT_CAN_SET);
    if (l->brightness) {
        struct ciuki_backlight shown = d->sh.backlight;
        int index = power_shown_index(d);
        shown.current = index >= 0 ? (uint32_t)index : CIUKI_POWER_UNKNOWN;
        pp_backlight_label(&shown, l->label, sizeof(l->label));
        if (!l->settable) snprintf(l->hint, sizeof(l->hint), "%s", d->sh.backlight.method == CIUKI_BACKLIGHT_THINKPAD ?
                                   _("Use Fn+Home and Fn+End to change the brightness.") :
                                   _("Use the computer's brightness keys to change the brightness."));
    }
    int line = line_h(), w = PF_MIN_W;
    int widest = bold_width(l->title);
    for (int i = 0; i < l->rows; i++) { int t = du_text_width(l->lines[i]); if (t > widest) widest = t; }
    const char *more[] = {l->source, l->scheme_text, l->label, l->hint};
    for (unsigned i = 0; i < 4; i++) { int t = du_text_width(more[i]) + (i == 1 ? 16 : 0); if (t > widest) widest = t; }
    int links = du_text_width(_("Power Options")) + du_text_width(_("Power Meter")) + 24;
    if (links > widest) widest = links;
    if (widest + 2 * PF_PAD > w) w = widest + 2 * PF_PAD;
    if (w > PF_MAX_W) w = PF_MAX_W;
    if (w > (int)d->width - 8) w = (int)d->width - 8;
    int y = PF_PAD;
    l->title_y = y; y += line + 6;
    l->first_row_y = y; y += l->rows * line + 4;
    l->source_y = y; y += line + 2;
    l->scheme = (struct desk_box){PF_PAD - 4, y - 3, w - 2 * PF_PAD + 8, line + 6}; y += line + 8;
    if (l->brightness) {
        y += 4; l->label_y = y; y += line + 2;
        if (l->settable) { l->slider = (struct desk_box){PF_PAD, y, w - 2 * PF_PAD, PF_SLIDER_H}; y += PF_SLIDER_H + 4; }
        else { l->hint_y = y; y += line + 4; }
    }
    y += 6;
    int a = du_text_width(_("Power Options")), b = du_text_width(_("Power Meter"));
    l->links[0] = (struct desk_box){PF_PAD, y, a, PF_LINK_H};
    l->links[1] = (struct desk_box){w - PF_PAD - b, y, b, PF_LINK_H};
    y += PF_LINK_H + PF_PAD - 4;
    l->box = tray_popup(d, power_icon_box(d), w, y);
    struct desk_box *boxes[] = {&l->scheme, &l->slider, &l->links[0], &l->links[1]};
    for (unsigned i = 0; i < 4; i++) if (boxes[i]->w) { boxes[i]->x += l->box.x; boxes[i]->y += l->box.y; }
}
static struct desk_box power_flyout(const struct desktop *d)
{ struct power_layout l; power_layout(d, &l); return l.box; }
static struct desk_box slider_track(const struct power_layout *l)
{ return (struct desk_box){l->slider.x + 6, l->slider.y + l->slider.h / 2 - 2, l->slider.w - 12, 4}; }
static void draw_power_flyout(struct desktop *d, struct desk_box clip)
{
    struct power_layout l; power_layout(d, &l);
    struct desk_box p = l.box, b;
    if (!desk_intersect(outer(p), clip, &b)) return;
    struct du_canvas c = canvas(d, b);
    popup_face(d, &c, p);
    int line = line_h();
    bold(&c, p.x + PF_PAD, p.y + l.title_y, l.title, SH_INK);
    for (int i = 0; i < l.rows; i++) du_text_fit(&c, p.x + PF_PAD, p.y + l.first_row_y + i * line, p.w - 2 * PF_PAD, l.lines[i], SH_INK);
    du_text_fit(&c, p.x + PF_PAD, p.y + l.source_y, p.w - 2 * PF_PAD, l.source, SH_INK);
    if (d->sh.power_flyout_hot == 1) hot_row(&c, R(l.scheme));
    uint32_t scheme_ink = d->sh.power_flyout_hot == 1 ? SH_HOT_INK : SH_INK;
    du_text_fit(&c, l.scheme.x + 4, l.scheme.y + 3, l.scheme.w - 20, l.scheme_text, scheme_ink);
    du_triangle(&c, l.scheme.x + l.scheme.w - 10, l.scheme.y + l.scheme.h / 2, 1, 4, scheme_ink);
    du_hline(&c, p.x + PF_PAD, l.scheme.y + l.scheme.h + 3, p.w - 2 * PF_PAD, DU_SHADOW);
    if (l.brightness) {
        du_text_fit(&c, p.x + PF_PAD, p.y + l.label_y, p.w - 2 * PF_PAD, l.label, SH_INK);
        if (l.settable) {
            struct desk_box t = slider_track(&l);
            du_well(&c, R(t), SH_WINDOW);
            uint32_t levels = d->sh.backlight.levels;
            int index = power_shown_index(d);
            if (levels <= 16) for (uint32_t k = 0; k < levels; k++)
                du_vline(&c, t.x + (int)(k * (uint32_t)(t.w - 1) / (levels - 1)), t.y + t.h + 3, 3, DU_SHADOW);
            if (index >= 0) {
                int x = t.x + (int)((uint32_t)index * (uint32_t)(t.w - 1) / (levels - 1));
                if (x > t.x) du_fill(&c, (struct du_rect){t.x + 1, t.y + 1, x - t.x, t.h - 2}, desk_theme->accent);
                du_raised(&c, (struct du_rect){x - 5, l.slider.y + 1, 11, l.slider.h - 6}, d->sh.brightness_drag, 0);
            }
        } else du_text_fit(&c, p.x + PF_PAD, p.y + l.hint_y, p.w - 2 * PF_PAD, l.hint, DU_SHADOW);
        du_hline(&c, p.x + PF_PAD, l.links[0].y - 5, p.w - 2 * PF_PAD, DU_SHADOW);
    }
    for (unsigned k = 0; k < 2; k++) {
        const char *text = k ? _("Power Meter") : _("Power Options");
        uint32_t ink = d->sh.power_flyout_hot == 2 + (int)k ? desk_mix(desk_theme->accent, 0, 160) : desk_theme->accent;
        du_text(&c, l.links[k].x, l.links[k].y + 3, text, ink);
        du_hline(&c, l.links[k].x, l.links[k].y + 3 + text_h() + 1, l.links[k].w, ink);
    }
}
static void power_flyout_damage(struct desktop *d)
{ if (d->sh.power_open) damage(d, outer(power_flyout(d))); }
static void power_flyout_close(struct desktop *d)
{
    if (!d->sh.power_open) return;
    power_flyout_damage(d);
    d->sh.power_open = d->sh.brightness_drag = 0; d->sh.power_flyout_hot = 0;
}
/* Store the user's level for the current source (desktop.cfg) after a slider change. */
static void brightness_commit(struct desktop *d)
{
    if (!d->sh.brightness_dirty) return;
    d->sh.brightness_dirty = 0;
    if (pp_store(&d->sh.power_cfg, d->sh.cfg.extra, sizeof(d->sh.cfg.extra))) {
        desk_shell_notify_error(d, _("Brightness not saved"), ENOSPC); return;
    }
    d->sh.want_save = 1;
}
static void brightness_pick(struct desktop *d, uint32_t index)
{
    const struct ciuki_backlight *b = &d->sh.backlight;
    if (!pp_backlight_usable(b) || !(b->flags & CIUKI_BACKLIGHT_CAN_SET) || index >= b->levels) return;
    if ((int)index == power_shown_index(d)) return;
    d->sh.brightness_pick = (int)index + 1; d->sh.want_backlight = index + 1;
    if (pp_backlight_user(&d->sh.power_cfg, &d->sh.power_summary, b, index)) d->sh.brightness_dirty = 1;
    power_flyout_damage(d);
}
static void brightness_from_x(struct desktop *d, int x)
{
    struct power_layout l; power_layout(d, &l);
    if (!l.settable) return;
    struct desk_box t = slider_track(&l);
    uint32_t levels = d->sh.backlight.levels;
    int at = x - t.x; if (at < 0) at = 0; if (at > t.w - 1) at = t.w - 1;
    brightness_pick(d, (uint32_t)((at * (int)(levels - 1) + (t.w - 1) / 2) / (t.w - 1)));
}
/* 1: the press belongs to the flyout (inside it, or it closed the flyout
 * over its own icon). */
static int power_flyout_press(struct desktop *d, int x, int y, int button)
{
    struct power_layout l; power_layout(d, &l);
    if (!desk_contains(l.box, x, y)) {
        power_flyout_close(d);
        return desk_contains(power_icon_box(d), x, y);
    }
    if (button != CIUKI_BUTTON_LEFT) return 1;
    if (desk_contains(l.scheme, x, y)) {
        power_flyout_close(d);
        desk_menu_open(d, SH_MENU_POWER, l.scheme.x, l.scheme.y + l.scheme.h);
        return 1;
    }
    if (l.settable && desk_contains((struct desk_box){l.slider.x - 4, l.slider.y, l.slider.w + 8, l.slider.h}, x, y)) {
        d->sh.brightness_drag = 1; brightness_from_x(d, x); power_flyout_damage(d); return 1;
    }
    for (unsigned k = 0; k < 2; k++) if (desk_contains(l.links[k], x, y)) {
        power_flyout_close(d);
        if (program_index(d, "control") >= 0) launch_named(d, "control", k ? "--panel=power-meter" : "--panel=power");
        return 1;
    }
    return 1;
}
static void power_flyout_motion(struct desktop *d, int x, int y)
{
    if (!d->sh.power_open) return;
    if (d->sh.brightness_drag) { brightness_from_x(d, x); return; }
    struct power_layout l; power_layout(d, &l);
    int hot = desk_contains(l.scheme, x, y) ? 1 : desk_contains(l.links[0], x, y) ? 2 : desk_contains(l.links[1], x, y) ? 3 : 0;
    if (hot != d->sh.power_flyout_hot) { d->sh.power_flyout_hot = hot; power_flyout_damage(d); }
}
static int power_flyout_release(struct desktop *d)
{
    if (!d->sh.brightness_drag) return 0;
    d->sh.brightness_drag = 0; brightness_commit(d); power_flyout_damage(d);
    return 1;
}
static int power_flyout_key(struct desktop *d, int code, int value)
{
    if (!d->sh.power_open) return 0;
    if (code == DU_KEY_ESC) { if (value) power_flyout_close(d); return 1; }
    /* fx-deskurgent: the slider's whole keyboard (as the toolkit's slider and
     * Windows' trackbar): arrows and Page keys step, Home and End jump. */
    if (code == DU_KEY_LEFT || code == DU_KEY_RIGHT || code == DU_KEY_UP || code == DU_KEY_DOWN ||
        code == DU_KEY_PGUP || code == DU_KEY_PGDN || code == DU_KEY_HOME || code == DU_KEY_END) {
        int index = power_shown_index(d), levels = (int)d->sh.backlight.levels;
        if (value && index >= 0 && levels > 1) {
            int page = levels / 5 > 1 ? levels / 5 : 1, next = index;
            switch (code) {
            case DU_KEY_LEFT: case DU_KEY_DOWN: next = index - 1; break;
            case DU_KEY_RIGHT: case DU_KEY_UP: next = index + 1; break;
            case DU_KEY_PGDN: next = index - page; break;
            case DU_KEY_PGUP: next = index + page; break;
            case DU_KEY_HOME: next = 0; break;
            default: next = levels - 1; break;
            }
            if (next < 0) next = 0;
            if (next > levels - 1) next = levels - 1;
            if (next != index) { brightness_pick(d, (uint32_t)next); brightness_commit(d); }
        }
        return 1;
    }
    return 0;
}
static void power_flyout_toggle(struct desktop *d)
{
    if (d->sh.power_open) { power_flyout_close(d); return; }
    if (d->sh.volume_open) damage(d, outer(volume_popup(d)));
    if (d->sh.network_open) damage(d, outer(network_popup(d)));
    if (d->sh.media_open) damage(d, outer(media_popup(d)));
    d->sh.volume_open = d->sh.network_open = d->sh.media_open = 0;
    tooltip_hide(d);
    d->sh.power_open = 1; d->sh.power_flyout_hot = 0; d->sh.backlight_poll_ns = 0;   /* a fresh record at once */
    power_flyout_damage(d);
}

/* ---- brightness OSD ------------------------------------------------------ */
static int osd_visible(const struct desktop *d)
{ return d->sh.osd_until_ns && !d->v3_lease_state && !d->monitor_off && !d->saver_active && !d->sh.user_gate && pp_backlight_usable(&d->sh.backlight); }
static struct desk_box osd_box(const struct desktop *d)
{
    int w = OSD_W < (int)d->width - 16 ? OSD_W : (int)d->width - 16;
    return (struct desk_box){((int)d->width - w) / 2, (int)d->height * 3 / 4 - OSD_H / 2, w, OSD_H};
}
uint64_t desk_shell_osd_deadline(const struct desktop *d) { return d->sh.osd_until_ns; }
static void sun(struct du_canvas *c, int cx, int cy, uint32_t ink)
{
    for (int y = -6; y <= 6; y++) for (int x = -6; x <= 6; x++) if (x * x + y * y <= 30) du_fill(c, (struct du_rect){cx + x, cy + y, 1, 1}, ink);
    static const int rays[8][2] = {{0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}};
    for (unsigned k = 0; k < 8; k++) {
        int diagonal = rays[k][0] && rays[k][1];
        for (int r = diagonal ? 7 : 9; r <= (diagonal ? 9 : 12); r++)
            du_fill(c, (struct du_rect){cx + rays[k][0] * r, cy + rays[k][1] * r, 2, 2}, ink);
    }
}
static void draw_osd(struct desktop *d, struct desk_box clip)
{
    struct desk_box p = osd_box(d), b;
    if (!desk_intersect(outer(p), clip, &b)) return;
    struct du_canvas c = canvas(d, b);
    popup_face(d, &c, p);
    sun(&c, p.x + 26, p.y + p.h / 2, SH_INK);
    int x = p.x + 52, w = p.w - 52 - 14;
    bold(&c, x, p.y + 10, _("Brightness"), SH_INK);
    const struct ciuki_backlight *bl = &d->sh.backlight;
    int index = power_shown_index(d);
    struct du_rect bar = {x, p.y + 34, w, 14};
    if (bl->levels <= 20) {
        int gap = 2, seg = (w - gap * ((int)bl->levels - 1)) / (int)bl->levels;
        for (int k = 0; k < (int)bl->levels; k++) {
            struct du_rect s = {x + k * (seg + gap), bar.y, seg, bar.h};
            if (index >= 0 && k <= index) du_fill(&c, s, desk_theme->accent);
            else du_well(&c, s, SH_WINDOW);
        }
    } else {
        du_well(&c, bar, SH_WINDOW);
        if (index > 0) du_fill(&c, (struct du_rect){bar.x + 1, bar.y + 1, (bar.w - 2) * index / ((int)bl->levels - 1), bar.h - 2}, desk_theme->accent);
    }
}
static void osd_show(struct desktop *d)
{
    if (d->v3_lease_state || d->monitor_off || d->saver_active || d->sh.user_gate) return;
    d->sh.osd_until_ns = (d->now_ns ? d->now_ns : 1) + OSD_NS;
    damage(d, outer(osd_box(d)));
}
static void osd_tick(struct desktop *d)
{
    if (d->sh.osd_until_ns && (d->now_ns >= d->sh.osd_until_ns || !osd_visible(d))) {
        damage(d, outer(osd_box(d))); d->sh.osd_until_ns = 0;
    }
}

/* ---- the call-73 record ---------------------------------------------------- */
void desk_shell_backlight_update(struct desktop *d, const struct ciuki_backlight *b)
{
    struct desk_shell *sh = &d->sh;
    if (!b || b->version != CIUKI_BACKLIGHT_VERSION || b->size != sizeof(*b)) return;
    int changed = memcmp(&sh->backlight, b, sizeof(*b)) != 0;
    if (changed) power_flyout_damage(d);
    sh->backlight = *b;
    /* The slider shows the user's pick until the method answered it. */
    if (!(b->flags & CIUKI_BACKLIGHT_PENDING) && !sh->brightness_drag && !sh->want_backlight) sh->brightness_pick = 0;
    if (changed) {
        power_flyout_damage(d);
        if (sh->osd_until_ns) damage(d, outer(osd_box(d)));
    }
    /* The policy needs the power source: wait for the first status record. */
    if (sh->power_status.version != CIUKI_POWER_VERSION || sh->gate) return;
    uint32_t index = 0, resumes = sh->power_events_valid ? sh->power_events.resumes : sh->backlight_state.resumes;
    int r = pp_backlight_step(&sh->backlight_state, &sh->power_cfg, &sh->power_summary, b, resumes, &index);
    if ((r & PP_BL_APPLY) && index != b->current) sh->want_backlight = index + 1;
    if (r & PP_BL_STORED) { sh->brightness_dirty = 1; brightness_commit(d); }
    if (r & PP_BL_OSD) osd_show(d);
}
/* Host checks and accessibility: the flyout's parts (zero boxes when closed
 * or absent) and the OSD box (zero when hidden). */
void desk_shell_power_flyout_parts(const struct desktop *d, struct desk_box parts[5])
{
    memset(parts, 0, 5 * sizeof(parts[0]));
    if (!d->sh.power_open) return;
    struct power_layout l; power_layout(d, &l);
    parts[0] = l.box; parts[1] = l.scheme; parts[2] = l.slider; parts[3] = l.links[0]; parts[4] = l.links[1];
}
struct desk_box desk_shell_osd_box(const struct desktop *d)
{ return osd_visible(d) ? osd_box(d) : (struct desk_box){0}; }
