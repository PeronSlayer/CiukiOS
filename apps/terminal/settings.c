/* SPDX-License-Identifier: MIT
 * fx-sshcmd round 2 (docs/design/ssh-admin.md section 4): SETTINGS, the
 * command over the Control Panel's per-user preferences, and the client half
 * of the same-user console bridge (settings.h, apps/desktop/console_bridge.h).
 *
 * No second implementation: every value is read and written with the code
 * the Control Panel applets use. The user's desktop.cfg is parsed and written
 * with the desktop's own cfg_parse/cfg_format (which validate each key), a
 * scheme, skin, desktop theme or pointer set with cfg_scheme_use, cfg_skin_use,
 * cfg_desktop_theme_use, cfg_builtin_theme_use and cfg_pointer_select, the
 * regional presets with reg_defaults, the power schemes with pp_load/pp_store
 * (power_policy.c), the sound scheme with sound_parse/sound_format and the
 * Sounds storage (sound_load_at/sound_save_at). Then, as the applets do, the
 * desktop is told: when this session's user is the user of the ACTIVE console
 * session, through the bridge (RELOAD, SOUND_RELOAD, DISPLAY, VOLUME), which
 * is the Control Panel's own DESK_SETTINGS request — Windows writes the user
 * profile and broadcasts WM_SETTINGCHANGE (SystemParametersInfo with
 * SPIF_UPDATEINIFILE | SPIF_SENDCHANGE). Otherwise the value stays in this
 * user's own profile and applies at the next logon, as HKEY_CURRENT_USER
 * does when the profile is loaded (Windows 98 Resource Kit, chapter 15
 * "User Profiles and System Policies"). */
#include "settings.h"
#include "l10n.h"
#include "../desktop/settings.h"
#include "../desktop/power_policy.h"
#include "../desktop/sounds.h"
#include "../desktop/console_bridge.h"
#include "admin_system.h"   /* fx-sshfix round 3: the machine's power.cfg */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int same(const char *a, const char *b) { return !strcasecmp(a, b); }
static const struct term_settings_host *host(const struct terminal *t) { return t->host.settings; }

/* ---- the applets ---- */
enum { K_CFG, K_POWER, K_SOUNDS, K_FONTS, K_JOYSTICK, K_DATETIME };
struct applet { const char *name; int kind; const char *const *keys; const char *prefix; const char *title; };
static const char *const display_keys[] = {"mode", "dpi", "theme", "scheme", "desktop_theme", "wallpaper", "wallpaper_mode", "wallpaper_pattern",
    "desktop_color", "saver_enabled", "saver_seconds", "saver_kind", "monitor_seconds", "icon_spacing_x", "icon_spacing_y", "icon_font",
    "document_icon", "recycle_icon", NULL};
static const char *const regional_keys[] = {"locale", "decimal", "thousand", "digits", "negative", "grouping", "currency", "mon_decimal",
    "mon_thousand", "mon_digits", "mon_negative", "mon_positive", "date", "long_date", "time", "am", "pm", "measure", "list", "lzero",
    "negsign", "mon_grouping", "possign", "firstday", "firstweek", "paper", "yearmonth", NULL};
static const char *const mouse_keys[] = {"mouse_speed", "mouse_spi_speed", "double_click_ms", "mouse_swap", "mouse_trails", "wheel_lines",
    "pointers", "pointer_scheme", "touchpad_tapping", "touchpad_scrolling", NULL};
static const char *const keyboard_keys[] = {"keyboard", "repeat_delay", "repeat_speed", "cursor_blink_ms", "layout_switch", "keyboard_mask",
    "keyboard_default", "language_indicator", NULL};
static const char *const multimedia_keys[] = {"audio_playback", "audio_capture", "audio_midi", NULL};
static const char *const power_keys[] = {"scheme", "standby_ac", "standby_dc", "monitor_ac", "monitor_dc", "disks_ac", "disks_dc",
    "alarm_low", "alarm_critical", "meter", "password", "hibernate", "brightness_ac", "brightness_dc", NULL};
static const char *const sound_keys_extra[] = {"enabled", "ui_volume", "scheme", "master_volume", "mute", NULL};
static const struct applet applets[] = {
    {"display", K_CFG, display_keys, NULL, N_("Display: mode, dpi, theme, scheme, wallpaper, screen saver, icons")},
    {"regional", K_CFG, regional_keys, "regional_", N_("Regional Settings: locale (it_IT, en_US) and number, currency, time and date formats")},
    {"mouse", K_CFG, mouse_keys, NULL, N_("Mouse: speed, double-click, buttons, trails, wheel, pointers")},
    {"keyboard", K_CFG, keyboard_keys, NULL, N_("Keyboard: layout, repeat delay and rate, cursor blink, layout switch")},
    {"accessibility", K_CFG, NULL, "access_", N_("Accessibility Options: the access_* settings")},
    {"multimedia", K_CFG, multimedia_keys, NULL, N_("Multimedia: preferred playback, recording and MIDI devices")},
    {"power", K_POWER, power_keys, NULL, N_("Power Management: scheme, timers, alarms, meter, password, hibernate")},
    {"sounds", K_SOUNDS, sound_keys_extra, NULL, N_("Sounds: scheme, events, volume of the sounds, master volume and mute")},
    {"fonts", K_FONTS, NULL, NULL, N_("Fonts: LIST, INSTALL file.ttf, REMOVE name")},
    {"joystick", K_JOYSTICK, NULL, NULL, N_("Game Controllers: GET [device]")},
    {"datetime", K_DATETIME, NULL, NULL, N_("Date/Time: use DATE, TIME and TZUTIL")},
};
static const struct applet *applet_named(const char *name)
{
    if (same(name, "access") || same(name, "accessibility_options")) name = "accessibility";
    if (same(name, "regional_settings") || same(name, "region")) name = "regional";
    if (same(name, "sound") || same(name, "audio")) name = "sounds";
    if (same(name, "game_controllers") || same(name, "joysticks")) name = "joystick";
    if (same(name, "power_management")) name = "power";
    for (size_t i = 0; i < sizeof(applets) / sizeof(*applets); i++) if (same(applets[i].name, name)) return &applets[i];
    return NULL;
}
static int key_known(const struct applet *a, const char *key)
{
    if (a->keys) for (const char *const *k = a->keys; *k; k++) if (same(*k, key)) return 1;
    if (a->kind == K_CFG && a->prefix && !a->keys) return 1;   /* any access_* line desktop.cfg writes (checked by set_cfg/cfg_lookup) */
    if (a->kind == K_SOUNDS) for (unsigned i = 0; i < SOUND_EVENTS; i++) if (same(sound_keys[i], key)) return 1;
    return 0;
}
/* The desktop.cfg key of an applet key ("decimal" -> "regional_decimal"). */
static void cfg_key(const struct applet *a, const char *key, char *out, size_t cap)
{
    if (a->prefix && strncasecmp(key, a->prefix, strlen(a->prefix))) snprintf(out, cap, "%s%s", a->prefix, key);
    else snprintf(out, cap, "%s", key);
    for (char *p = out; *p; p++) if (*p >= 'A' && *p <= 'Z') *p = (char)(*p + 32);
}

/* ---- who is at the console ---- */
/* fx-sshfix L5: CONSOLE_LOCKED, this user's console session behind the
 * trusted gate (locked, the logon, unlock or Ctrl+Alt+Del screen): the
 * console bridge acts on nothing then. */
enum { CONSOLE_SAME, CONSOLE_NOBODY, CONSOLE_OTHER, CONSOLE_LOCKED };
static int console_state(struct terminal *t, struct term_console_state *c)
{
    memset(c, 0, sizeof(*c));
    c->console_uid = CIUKI_UID_INVALID; c->self_uid = CIUKI_UID_INVALID;
    const struct term_settings_host *h = host(t);
    int e = h && h->console ? h->console(h->ctx, c) : -ENOSYS;
    if (!c->user[0]) { const char *u = term_getenv(t, "USER"); if (!u) u = getenv("USER"); snprintf(c->user, sizeof(c->user), "%s", u && *u ? u : _("this user")); }
    if (e) { c->console_session_id = 0; return CONSOLE_NOBODY; }
    if (!c->console_session_id || c->console_uid == CIUKI_UID_INVALID) return CONSOLE_NOBODY;
    if (c->console_uid != c->self_uid) return CONSOLE_OTHER;
    return c->console_state == CIUKI_SECURITY_CONSOLE_TRUSTED ? CONSOLE_LOCKED : CONSOLE_SAME;
}
/* The error of a refused console action: -ENOENT nobody logged on, else -EACCES. */
static int refusal_error(int who) { return who == CONSOLE_NOBODY ? -ENOENT : -EACCES; }
static int bridge(struct terminal *t, const struct term_console_state *c, uint32_t op, struct desk_bridge_request *q, struct desk_bridge_reply *r)
{
    static uint32_t serial;
    const struct term_settings_host *h = host(t);
    q->magic = DESK_BRIDGE_MAGIC; q->version = DESK_BRIDGE_VERSION; q->op = op; q->serial = ++serial;
    memset(r, 0, sizeof(*r));
    int e = h && h->bridge ? h->bridge(h->ctx, c->console_session_id, q, r) : -ENOSYS;
    if (!e && (r->magic != DESK_BRIDGE_MAGIC || r->op != op || r->serial != q->serial)) e = -EIO;
    if (!e) e = r->result;
    /* fx-sshfix L5: the kernel (CONNECT) or the desktop refused: the console
     * was locked after this session looked. */
    if (e == -EACCES) term_write(t, _("The console desktop refused the request: the console is locked or shows the logon screen.\n"));
    return e;
}
static void audit(struct terminal *t, const char *format, ...) __attribute__((format(printf, 2, 3)));
static void audit(struct terminal *t, const char *format, ...)
{
    if (!t->host.audit) return;
    char text[200]; va_list ap; va_start(ap, format); vsnprintf(text, sizeof(text), format, ap); va_end(ap);
    t->host.audit(t->host.ctx, text);
}
static void console_refusal(struct terminal *t, int who, const struct term_console_state *c)
{
    if (who == CONSOLE_NOBODY) term_write(t, _("Nobody is logged on at the console: there is no desktop to act on.\n"));
    else if (who == CONSOLE_LOCKED) term_write(t, _("The console is locked or shows the logon screen: unlock it to act on the console desktop.\n"));
    else term_printf(t, _("Another user is logged on at the console: only that user's own remote session can act on the console desktop (%s is not that user).\n"), c->user);
}

/* ---- desktop.cfg through the desktop's own model ---- */
struct cfg_job { struct ciuki_settings *s; char *text; size_t length; const char *path; };
static int cfg_open(struct terminal *t, struct cfg_job *j)
{
    memset(j, 0, sizeof(*j));
    const struct term_settings_host *h = host(t);
    j->path = h && h->profile_settings ? h->profile_settings(h->ctx) : NULL;
    if (!j->path || !h->read_file || !h->write_file) return -ENOSYS;
    j->s = malloc(sizeof(*j->s)); j->text = malloc(CFG_TEXT_MAX + 1);
    if (!j->s || !j->text) { free(j->s); free(j->text); return -ENOMEM; }
    cfg_defaults(j->s);
    int e = h->read_file(h->ctx, j->path, j->text, CFG_TEXT_MAX, &j->length);
    if (e == -ENOENT) { j->length = 0; e = 0; }
    if (e) { free(j->s); free(j->text); return e; }
    j->text[j->length] = 0;
    (void)cfg_parse(j->s, j->text, j->length);
    return 0;
}
static void cfg_close(struct cfg_job *j) { free(j->s); free(j->text); memset(j, 0, sizeof(*j)); }
static int cfg_save(struct terminal *t, struct cfg_job *j)
{
    size_t n = cfg_format(j->s, j->text, CFG_TEXT_MAX);
    if (!n) return -EFBIG;
    return host(t)->write_file(host(t)->ctx, j->path, j->text, n);
}
/* The value of one desktop.cfg line as cfg_format writes it. */
static int cfg_lookup(const struct ciuki_settings *s, const char *key, char *out, size_t cap)
{
    char *text = malloc(CFG_TEXT_MAX);
    if (!text) return -ENOMEM;
    size_t n = cfg_format(s, text, CFG_TEXT_MAX), k = strlen(key);
    int e = -ENOENT;
    for (size_t at = 0; n && at < n;) {
        char *line = text + at, *end = memchr(line, '\n', n - at);
        size_t length = end ? (size_t)(end - line) : n - at;
        if (length > k && line[k] == '=' && !strncmp(line, key, k)) {
            snprintf(out, cap, "%.*s", (int)(length - k - 1), line + k + 1); e = 0; break;
        }
        at += length + 1;
    }
    free(text);
    return e;
}
static int cfg_print(struct terminal *t, const struct ciuki_settings *s, const char *prefix)
{
    char *text = malloc(CFG_TEXT_MAX);
    if (!text) return -ENOMEM;
    size_t n = cfg_format(s, text, CFG_TEXT_MAX), k = strlen(prefix);
    for (size_t at = 0; n && at < n;) {
        char *line = text + at, *end = memchr(line, '\n', n - at);
        size_t length = end ? (size_t)(end - line) : n - at;
        if (!strncmp(line, prefix, k)) term_printf(t, "%.*s\n", (int)length, line);
        at += length + 1;
    }
    free(text);
    return 0;
}
/* One key=value line over the parsed settings: cfg_parse's own validation. */
static int cfg_line(struct ciuki_settings *s, const char *key, const char *value)
{
    char line[CFG_PATH_MAX + 64];
    if (strchr(value, '\n') || strchr(value, '\r')) return -EINVAL;
    int n = snprintf(line, sizeof(line), "%s=%s\n", key, value);
    if (n < 0 || (size_t)n >= sizeof(line)) return -ENAMETOOLONG;
    return cfg_parse(s, line, (size_t)n) ? -EINVAL : 0;
}
static int parse_number(const char *s, long lo, long hi, long *out)
{
    char *end; long v = strtol(s, &end, 0);
    if (!*s || *end || v < lo || v > hi) return -EINVAL;
    *out = v; return 0;
}

/* ---- the display mode ---- */
static int display_mode_named(struct terminal *t, const char *value, uint16_t *id, char *label, size_t cap)
{
    if (!t->host.display) return -ENOSYS;
    struct ciuki_display_info *d = calloc(1, sizeof(*d));
    if (!d) return -ENOMEM;
    d->version = CIUKI_DISPLAY_VERSION; d->size = sizeof(*d);
    int e = t->host.display(t->host.ctx, d);
    unsigned w = 0, h = 0, bpp = 0; char tail;
    int k = sscanf(value, "%ux%ux%u%c", &w, &h, &bpp, &tail);
    if (!e && (k < 2 || k > 3)) e = -EINVAL;
    int best = -1;
    for (unsigned i = 0; !e && i < d->mode_count && i < CIUKI_DISPLAY_MAX_MODES; i++) {
        const struct ciuki_display_mode *m = &d->modes[i];
        if (m->width != w || m->height != h || (bpp && m->bpp != bpp)) continue;
        if (best < 0 || m->bpp > d->modes[best].bpp) best = (int)i;
    }
    if (!e && best < 0) e = -ENOENT;
    if (!e) { *id = d->modes[best].id; snprintf(label, cap, "%ux%ux%u", d->modes[best].width, d->modes[best].height, d->modes[best].bpp); }
    free(d);
    return e;
}
static int display_mode_current(struct terminal *t, char *out, size_t cap)
{
    if (!t->host.display) return -ENOSYS;
    struct ciuki_display_info *d = calloc(1, sizeof(*d));
    if (!d) return -ENOMEM;
    d->version = CIUKI_DISPLAY_VERSION; d->size = sizeof(*d);
    int e = t->host.display(t->host.ctx, d);
    if (!e) snprintf(out, cap, "%ux%ux%u", d->width, d->height, d->bpp);
    free(d);
    return e;
}

/* ---- power (Power Management's power_* lines) ---- */
int term_settings_power_load(struct terminal *t, struct pp_config *c)
{
    struct cfg_job j; int e = cfg_open(t, &j);
    pp_defaults(c);
    if (e) return e;
    (void)pp_load(c, j.s->extra);
    cfg_close(&j);
    return 0;
}
/* ---- fx-sshfix round 3 (lead decision 3): the machine's power settings
 * (settings.h). Windows 98's Hibernate tab and Windows' powercfg /hibernate
 * set a feature of the computer, so "Enable hibernation" lives in power.cfg
 * beside the power buttons; POWERCFG, SETTINGS power hibernate, SHUTDOWN /H
 * and the Control Panel read and write that one value. ---- */
int term_power_machine_load(struct terminal *t, struct pp_machine *m)
{
    const struct term_system_host *h = t->host.system;
    pp_machine_defaults(m);
    if (!h || !h->setting_read) return -ENOSYS;
    char text[PP_MACHINE_MAX + 1] = "";
    int r = h->setting_read(h->ctx, TERM_SETTING_POWER, text, sizeof(text));
    if (r == -ENOENT) return 0;
    if (r < 0) return r;
    if (pp_machine_parse(m, text, (size_t)r)) pp_machine_defaults(m);   /* damaged: the defaults, as the desktop */
    return 0;
}
int term_power_machine_save(struct terminal *t, struct pp_machine *m)
{
    const struct term_system_host *h = t->host.system;
    if (!h || !h->setting_write) return -ENOSYS;
    if (!m->hibernate_set) {
        struct pp_config *c = malloc(sizeof(*c)); if (!c) return -ENOMEM;
        if (term_settings_power_load(t, c)) pp_defaults(c);
        (void)pp_machine_migrate(m, c);
        free(c);
    }
    char out[PP_MACHINE_MAX + 1]; size_t n = pp_machine_format(m, out, sizeof(out));
    if (!n) return -EOVERFLOW;
    return h->setting_write(h->ctx, TERM_SETTING_POWER, out, n);
}
int term_power_hibernate_enabled(struct terminal *t)
{
    struct pp_machine m;
    if (!term_power_machine_load(t, &m) && m.hibernate_set) return m.hibernate;
    struct pp_config *c = malloc(sizeof(*c)); if (!c) return 1;
    int enabled = term_settings_power_load(t, c) ? 1 : c->hibernate;
    free(c);
    return enabled;
}
int term_power_hibernate_set(struct terminal *t, int enabled)
{
    struct pp_machine m; int e = term_power_machine_load(t, &m);
    if (e) return e;
    m.hibernate = !!enabled; m.hibernate_set = 1;
    e = term_power_machine_save(t, &m);
    audit(t, "power hibernate=%d machine result=%d", !!enabled, e);   /* l10n-ignore */
    if (e == -EPERM) {
        term_write(t, _("Only an administrator can enable or disable hibernation: it is a setting of this computer for every user.\n"));
        return 1;
    }
    if (!e) term_write(t, enabled ? _("Hibernation is enabled for every user of this computer.\n") :
                       _("Hibernation is disabled for every user of this computer.\n"));
    return e;
}
/* The machine's hibernation over a user's configuration (what the
 * desktop applies, power_policy.h pp_machine_apply). */
static void power_machine_overlay(struct terminal *t, struct pp_config *c)
{
    struct pp_machine m;
    if (!term_power_machine_load(t, &m) && m.hibernate_set) c->hibernate = m.hibernate;
}
static int deliver(struct terminal *t, uint32_t op, const struct desk_bridge_request *in, int quiet);
int term_settings_power_store(struct terminal *t, const struct pp_config *c)
{
    struct cfg_job j; int e = cfg_open(t, &j);
    if (e) return e;
    if (pp_store(c, j.s->extra, sizeof(j.s->extra))) e = -EFBIG;
    if (!e) e = cfg_save(t, &j);
    cfg_close(&j);
    if (e) return e;
    return deliver(t, DESK_BRIDGE_RELOAD, NULL, 1);
}
static int parse_timer(const char *v, uint32_t *out)
{
    if (same(v, "never")) { *out = 0; return 0; }
    char *end; unsigned long n = strtoul(v, &end, 10);
    if (end == v) return -EINVAL;
    if (same(end, "min") || same(end, "m")) n *= 60;
    else if (same(end, "h")) n *= 3600;
    else if (*end && !same(end, "s")) return -EINVAL;
    if (n > PP_TIMER_MAX) return -ERANGE;
    *out = (uint32_t)n; return 0;
}
static int power_set(struct pp_config *c, const char *key, const char *value)
{
    static const char *const timers[] = {"standby_ac", "monitor_ac", "disks_ac", "standby_dc", "monitor_dc", "disks_dc"};
    if (same(key, "scheme")) {
        if (same(value, "auto")) { c->active = -1; return 0; }
        for (unsigned i = 0; i < c->count; i++) if (same(c->schemes[i].name, value)) { c->active = (int)i; return 0; }
        long n; if (parse_number(value, 0, (long)c->count - 1, &n)) return -ENOENT;
        c->active = (int)n; return 0;
    }
    for (unsigned i = 0; i < 6; i++) if (same(key, timers[i])) {
        uint32_t seconds; int e = parse_timer(value, &seconds); if (e) return e;
        struct pp_summary none; memset(&none, 0, sizeof(none));
        int active = pp_active(c, &none);
        if (active < 0 || (unsigned)active >= c->count) return -ENOENT;
        c->schemes[active].timer[i < 3 ? PP_AC : PP_BATTERY][i % 3] = seconds;
        return 0;
    }
    /* Alarms and the switches: Power Management's own line parser. */
    char line[160]; const char *name = same(key, "meter") ? "power_meter" : same(key, "password") ? "power_password" :
        same(key, "hibernate") ? "power_hibernate" : same(key, "alarm_low") ? "power_alarm_low" : same(key, "alarm_critical") ? "power_alarm_critical" :
        same(key, "brightness_ac") ? "power_brightness_ac" : same(key, "brightness_dc") ? "power_brightness_dc" : NULL;
    if (!name || strchr(value, '\n')) return -EINVAL;
    snprintf(line, sizeof(line), "%s=%s\n", name, value);
    return pp_load(c, line) ? -EINVAL : 0;
}
static void power_print(struct terminal *t, const struct pp_config *c, const char *only)
{
    char *text = malloc(CFG_EXTRA_MAX);
    if (!text) return;
    text[0] = 0;
    if (!pp_store(c, text, CFG_EXTRA_MAX)) {
        struct pp_summary none; memset(&none, 0, sizeof(none));
        int active = pp_active(c, &none);
        if (!only && active >= 0 && (unsigned)active < c->count) {
            const struct pp_scheme *s = &c->schemes[active];
            term_printf(t, _("Active scheme: %s\n"), s->name);
            term_printf(t, "standby_ac=%u\nmonitor_ac=%u\ndisks_ac=%u\nstandby_dc=%u\nmonitor_dc=%u\ndisks_dc=%u\n",
                        s->timer[PP_AC][PP_STANDBY], s->timer[PP_AC][PP_MONITOR], s->timer[PP_AC][PP_DISKS],
                        s->timer[PP_BATTERY][PP_STANDBY], s->timer[PP_BATTERY][PP_MONITOR], s->timer[PP_BATTERY][PP_DISKS]);
        }
        size_t k = only ? strlen(only) : 0;
        for (char *line = text; *line;) {
            char *end = strchr(line, '\n'); size_t n = end ? (size_t)(end - line) : strlen(line);
            if (!only || (n > k && !strncmp(line, only, k))) term_printf(t, "%.*s\n", (int)n, line);
            line += n + (end ? 1 : 0);
        }
    }
    free(text);
}

/* ---- telling the desktop ---- */
/* After a stored change: through the bridge when the console user is this
 * user (0 applied), otherwise saved for the next logon (1). quiet: no line. */
static int deliver(struct terminal *t, uint32_t op, const struct desk_bridge_request *in, int quiet)
{
    struct term_console_state c; int who = console_state(t, &c);
    if (who == CONSOLE_SAME) {
        struct desk_bridge_request q; struct desk_bridge_reply r;
        if (in) q = *in; else memset(&q, 0, sizeof(q));
        int e = bridge(t, &c, op, &q, &r);
        audit(t, "settings %s live result=%d", desk_bridge_op_name(op), e);   /* l10n-ignore */
        if (!e) { if (!quiet) term_write(t, _("The setting is applied.\n")); return 0; }
        if (!quiet) term_printf(t, _("The setting is saved; the desktop could not apply it now (%s). It applies the next time %s logs on.\n"), term_strerror(e < 0 ? -e : e), c.user);
        return 1;
    }
    if (who == CONSOLE_LOCKED) {   /* fx-sshfix L5 */
        audit(t, "settings %s saved: console locked", desk_bridge_op_name(op));   /* l10n-ignore */
        if (!quiet) term_printf(t, _("The setting is saved; the console is locked, so it applies the next time %s logs on.\n"), c.user);
        return 1;
    }
    if (!quiet) term_printf(t, _("The setting is saved and applies the next time %s logs on.\n"), c.user);
    return 1;
}

static int set_cfg(struct terminal *t, const struct applet *a, const char *key, const char *value)
{
    struct cfg_job j; int e = cfg_open(t, &j);
    if (e) return e;
    char name[64]; cfg_key(a, key, name, sizeof(name));
    uint16_t mode = 0; char label[32] = "";
    int display = a->keys == display_keys && same(key, "mode");
    if (display) {
        e = display_mode_named(t, value, &mode, label, sizeof(label));
        if (e == -ENOENT) term_printf(t, _("The display does not offer the mode %s. DISPLAY lists the modes.\n"), value);
        if (!e) { j.s->display_mode = mode; j.s->display_refresh = 0; }
    } else if (a->keys == display_keys && same(key, "dpi")) {
        long n; e = parse_number(value, 48, 240, &n);
        if (!e) { j.s->appearance.dpi = (uint16_t)n; cfg_appearance_normalise(j.s); }
    } else if (a->keys == display_keys && same(key, "theme")) e = cfg_skin_use(j.s, value) ? -ENOENT : 0;
    else if (a->keys == display_keys && same(key, "scheme")) e = cfg_scheme_use(j.s, value) ? -ENOENT : 0;
    else if (a->keys == display_keys && same(key, "desktop_theme")) {
        struct sound_scheme *sounds = calloc(1, sizeof(*sounds));
        const struct term_settings_host *h = host(t);
        e = sounds ? 0 : -ENOMEM;
        if (!e) { sound_defaults(sounds); if (h->sounds) (void)h->sounds(h->ctx, TERM_SOUNDS_LOAD, NULL, sounds); }
        if (!e && cfg_desktop_theme_use(j.s, value, sounds)) {
            e = -ENOENT;
            for (int i = 0; i < AP_BUILTINS; i++) if (ap_name_equal(value, ap_builtin_name(i))) { e = cfg_builtin_theme_use(j.s, (unsigned)i) ? -EINVAL : 0; break; }
        } else if (!e && h->sounds) e = h->sounds(h->ctx, TERM_SOUNDS_SAVE, NULL, sounds);
        free(sounds);
    } else if (a->keys == mouse_keys && same(key, "pointers")) {
        e = -ENOENT;
        for (unsigned i = 0; i < CFG_POINTER_BUILTINS; i++) if (same(cfg_pointer_names[i], value)) { e = cfg_pointer_select(j.s, i) ? -EINVAL : 0; break; }
        for (unsigned i = 0; e == -ENOENT && i < CFG_POINTER_USERS; i++)
            if (j.s->pointer_saved[i].name[0] && same(j.s->pointer_saved[i].name, value)) e = cfg_pointer_select(j.s, CFG_POINTER_BUILTINS + i) ? -EINVAL : 0;
    } else if (a->keys == regional_keys && same(key, "locale")) {
        int italian = same(value, "it_IT") || same(value, "it") || same(value, "italian") || same(value, "italiano");
        if (!italian && !same(value, "en_US") && !same(value, "en") && !same(value, "english")) e = -EINVAL;
        else reg_defaults(&j.s->regional, italian);   /* Regional Settings: a locale brings its own formats */
    } else {
        /* Only a key desktop.cfg already writes: cfg_parse keeps unknown keys verbatim. */
        char current[CFG_PATH_MAX];
        e = cfg_lookup(j.s, name, current, sizeof(current));
        if (e == -ENOENT) term_printf(t, _("%s has no setting named %s. SETTINGS %s lists them.\n"), a->name, key, a->name);
        if (!e) e = cfg_line(j.s, name, value);
    }
    if (!e) e = cfg_save(t, &j);
    cfg_close(&j);
    if (e) return e;
    audit(t, "settings %s %s=%s", a->name, key, value);   /* l10n-ignore */
    if (display) {
        struct term_console_state c; int who = console_state(t, &c);
        if (who == CONSOLE_SAME) {
            struct desk_bridge_request q; struct desk_bridge_reply r; memset(&q, 0, sizeof(q)); q.values[0] = mode;
            int r2 = bridge(t, &c, DESK_BRIDGE_DISPLAY, &q, &r);
            audit(t, "settings display live result=%d", r2);   /* l10n-ignore */
            if (!r2) { term_printf(t, _("The display changes to %s.\n"), label); return 0; }
        }
    }
    return deliver(t, DESK_BRIDGE_RELOAD, NULL, 0) < 0 ? -EIO : 0;
}
static int volume_set(struct terminal *t, const char *key, const char *value)
{
    struct term_console_state c; int who = console_state(t, &c);
    if (who != CONSOLE_SAME) { console_refusal(t, who, &c); return refusal_error(who); }
    struct desk_bridge_request q; struct desk_bridge_reply r; memset(&q, 0, sizeof(q));
    int e = bridge(t, &c, DESK_BRIDGE_QUERY, &q, &r);
    if (e) return e;
    uint32_t volume = r.values[3], mute = r.values[4];
    long n;
    if (same(key, "master_volume")) { if (parse_number(value, 0, 100, &n)) return -EINVAL; volume = (uint32_t)n; }
    else { if (parse_number(value, 0, 1, &n)) return -EINVAL; mute = (uint32_t)n; }
    return term_console_volume(t, volume, volume, mute) ? -EIO : (term_write(t, _("The setting is applied.\n")), 0);
}
static int set_sounds(struct terminal *t, const char *key, const char *value)
{
    if (same(key, "master_volume") || same(key, "mute")) return volume_set(t, key, value);
    const struct term_settings_host *h = host(t);
    if (!h || !h->sounds) return -ENOSYS;
    struct sound_scheme *s = calloc(1, sizeof(*s));
    if (!s) return -ENOMEM;
    sound_defaults(s);
    int e = h->sounds(h->ctx, TERM_SOUNDS_LOAD, NULL, s);
    if (!e && same(key, "scheme")) e = h->sounds(h->ctx, TERM_SOUNDS_SCHEME, value, s);
    else if (!e) {
        char line[SOUND_NAME_MAX + 48];
        int n = snprintf(line, sizeof(line), "%s=%s\n", key, value);
        e = n < 0 || (size_t)n >= sizeof(line) || strchr(value, '\n') ? -EINVAL : sound_parse(s, line, (size_t)n);
    }
    if (!e) e = h->sounds(h->ctx, TERM_SOUNDS_SAVE, NULL, s);
    free(s);
    if (e) return e;
    audit(t, "settings sounds %s=%s", key, value);   /* l10n-ignore */
    return deliver(t, DESK_BRIDGE_SOUND_RELOAD, NULL, 0) < 0 ? -EIO : 0;
}
static int get_sounds(struct terminal *t, const char *key, char *out, size_t cap)
{
    const struct term_settings_host *h = host(t);
    if (!h || !h->sounds) return -ENOSYS;
    struct sound_scheme *s = calloc(1, sizeof(*s)); char *text = malloc(SOUND_TEXT_MAX);
    int e = s && text ? 0 : -ENOMEM;
    if (!e) { sound_defaults(s); e = h->sounds(h->ctx, TERM_SOUNDS_LOAD, NULL, s); }
    size_t n = !e ? sound_format(s, text, SOUND_TEXT_MAX) : 0;
    if (!e && !n) e = -EIO;
    if (!e && !key) { if (out) snprintf(out, cap, "%.*s", (int)n, text); else term_printf(t, "%.*s", (int)n, text); }
    else if (!e) {
        size_t k = strlen(key); e = -ENOENT;
        for (size_t at = 0; at < n;) {
            char *line = text + at, *end = memchr(line, '\n', n - at); size_t length = end ? (size_t)(end - line) : n - at;
            if (length > k && line[k] == '=' && !strncasecmp(line, key, k)) { snprintf(out, cap, "%.*s", (int)(length - k - 1), line + k + 1); e = 0; break; }
            at += length + 1;
        }
    }
    free(s); free(text);
    return e;
}

int term_settings_get(struct terminal *t, const char *applet, const char *key, char *out, size_t cap)
{
    const struct applet *a = applet_named(applet);
    if (!a || !key || !out || !cap) return -EINVAL;
    if (!key_known(a, key)) return -ENOENT;
    if (a->kind == K_SOUNDS) {
        if (same(key, "master_volume") || same(key, "mute")) {
            struct term_console_state c; if (console_state(t, &c) != CONSOLE_SAME) return -ENOENT;
            struct desk_bridge_request q; struct desk_bridge_reply r; memset(&q, 0, sizeof(q));
            int e = bridge(t, &c, DESK_BRIDGE_QUERY, &q, &r); if (e) return e;
            snprintf(out, cap, "%u", same(key, "mute") ? r.values[4] : r.values[3]); return 0;
        }
        return get_sounds(t, key, out, cap);
    }
    if (a->kind == K_POWER) {
        struct pp_config *c = malloc(sizeof(*c)); if (!c) return -ENOMEM;
        int e = term_settings_power_load(t, c);
        if (!e) power_machine_overlay(t, c);   /* fx-sshfix round 3: hibernation is the machine's */
        struct pp_summary none; memset(&none, 0, sizeof(none));
        int active = pp_active(c, &none);
        static const char *const timers[] = {"standby_ac", "monitor_ac", "disks_ac", "standby_dc", "monitor_dc", "disks_dc"};
        if (!e && same(key, "scheme")) snprintf(out, cap, "%s", active >= 0 && (unsigned)active < c->count ? c->schemes[active].name : "auto");
        else if (!e) {
            e = -ENOENT;
            for (unsigned i = 0; i < 6; i++) if (same(key, timers[i]) && active >= 0 && (unsigned)active < c->count) {
                snprintf(out, cap, "%u", c->schemes[active].timer[i < 3 ? PP_AC : PP_BATTERY][i % 3]); e = 0;
            }
            if (e) {
                char *text = malloc(CFG_EXTRA_MAX); char prefix[48]; snprintf(prefix, sizeof(prefix), "power_%s=", key);
                if (text) { text[0] = 0; if (!pp_store(c, text, CFG_EXTRA_MAX)) { char *at = strstr(text, prefix);
                    if (at) { at += strlen(prefix); snprintf(out, cap, "%.*s", (int)strcspn(at, "\n"), at); e = 0; } } }
                free(text);
            }
        }
        free(c); return e;
    }
    if (a->kind != K_CFG) return -ENOENT;
    if (a->keys == display_keys && same(key, "mode")) return display_mode_current(t, out, cap);
    struct cfg_job j; int e = cfg_open(t, &j);
    if (e) return e;
    if (a->keys == display_keys && same(key, "dpi")) snprintf(out, cap, "%u", (unsigned)j.s->appearance.dpi);
    else if (a->keys == display_keys && same(key, "scheme")) snprintf(out, cap, "%s", j.s->scheme);
    else if (a->keys == display_keys && same(key, "desktop_theme")) snprintf(out, cap, "%s", j.s->desktop_theme_name);
    else if (a->keys == mouse_keys && same(key, "pointers"))
        snprintf(out, cap, "%s", j.s->pointer_name[0] ? j.s->pointer_name :
                 j.s->pointer_scheme >= 0 && j.s->pointer_scheme < (int)CFG_POINTER_BUILTINS ? cfg_pointer_names[j.s->pointer_scheme] : "");
    else if (a->keys == regional_keys && same(key, "locale")) snprintf(out, cap, "%s", reg_locale(&j.s->regional));
    else { char name[64]; cfg_key(a, key, name, sizeof(name)); e = cfg_lookup(j.s, name, out, cap); }
    cfg_close(&j);
    return e;
}
int term_settings_set(struct terminal *t, const char *applet, const char *key, const char *value)
{
    const struct applet *a = applet_named(applet);
    if (!a || !key || !value) return -EINVAL;
    if (a->kind == K_CFG && !a->keys && a->prefix && strncasecmp(key, a->prefix, strlen(a->prefix))) {
        char full[64]; snprintf(full, sizeof(full), "%s%s", a->prefix, key);
        return term_settings_set(t, applet, full, value);
    }
    if (!key_known(a, key)) { term_printf(t, _("%s has no setting named %s. SETTINGS %s lists them.\n"), a->name, key, a->name); return -ENOENT; }
    if (a->kind == K_CFG) return set_cfg(t, a, key, value);
    if (a->kind == K_SOUNDS) return set_sounds(t, key, value);
    if (a->kind == K_POWER) {
        if (same(key, "hibernate")) {   /* fx-sshfix round 3: the machine's setting, administrators only */
            int v;
            if (same(value, "0") || same(value, "off")) v = 0; else if (same(value, "1") || same(value, "on")) v = 1; else return -EINVAL;
            return term_power_hibernate_set(t, v);
        }
        struct pp_config *c = malloc(sizeof(*c)); if (!c) return -ENOMEM;
        int e = term_settings_power_load(t, c);
        if (!e) e = power_set(c, key, value);
        if (!e) { audit(t, "settings power %s=%s", key, value); e = term_settings_power_store(t, c); }   /* l10n-ignore */
        free(c);
        if (e < 0) return e;
        struct term_console_state s; (void)console_state(t, &s);
        if (e == 0) term_write(t, _("The setting is applied.\n"));
        else term_printf(t, _("The setting is saved and applies the next time %s logs on.\n"), s.user);
        return 0;
    }
    return -ENOENT;
}

/* ---- console actions ---- */
int term_console_power(struct terminal *t, unsigned action)
{
    /* fx-sshfix round 3: SHUTDOWN /F - Stand by or Hibernate without asking programs. */
    unsigned force = action & TERM_CONSOLE_FORCE; action &= ~(unsigned)TERM_CONSOLE_FORCE;
    if (action < TERM_CONSOLE_STANDBY || action > TERM_CONSOLE_LOGOFF || (force && action == TERM_CONSOLE_LOGOFF)) return -EINVAL;
    struct term_console_state c; int who = console_state(t, &c);
    if (who == CONSOLE_OTHER || who == CONSOLE_LOCKED || (who == CONSOLE_NOBODY && action == TERM_CONSOLE_LOGOFF)) {
        console_refusal(t, who, &c);
        audit(t, "refused console power %u: %s", action, who == CONSOLE_OTHER ? "another user" : who == CONSOLE_LOCKED ? "console locked" : "nobody logged on");   /* l10n-ignore */
        return refusal_error(who);
    }
    if (who == CONSOLE_NOBODY) return -ENOENT;   /* SHUTDOWN then uses the kernel path */
    struct desk_bridge_request q; struct desk_bridge_reply r; memset(&q, 0, sizeof(q)); q.values[0] = action;
    q.values[1] = force ? DESK_BRIDGE_POWER_FORCE : 0;
    int e = bridge(t, &c, DESK_BRIDGE_POWER, &q, &r);
    audit(t, "console power %u%s result=%d", action, force ? " forced" : "", e);   /* l10n-ignore */
    if (!e) term_write(t, action == TERM_CONSOLE_LOGOFF ? _("The console desktop logs off.\n") : action == TERM_CONSOLE_STANDBY ?
                       _("The computer goes into stand by.\n") : _("The computer hibernates.\n"));
    return e;
}
static int console_launch(struct terminal *t, const char *program, const char *argument, const char *const *args, unsigned count, int vector)
{
    if (!program || !*program) return -EINVAL;
    struct term_console_state c; int who = console_state(t, &c);
    if (who != CONSOLE_SAME) {
        console_refusal(t, who, &c);
        audit(t, "refused console launch %s%s%s: %s", program, argument ? " " : "", argument ? argument : "",   /* l10n-ignore */
              who == CONSOLE_OTHER ? "another user" : who == CONSOLE_LOCKED ? "console locked" : "nobody logged on");   /* l10n-ignore */
        return refusal_error(who);
    }
    struct desk_bridge_request q; struct desk_bridge_reply r; memset(&q, 0, sizeof(q));
    if (strlen(program) >= sizeof(q.program) || (argument && strlen(argument) >= sizeof(q.argument))) return -ENAMETOOLONG;
    snprintf(q.program, sizeof(q.program), "%s", program);
    if (vector) {
        int e = desk_bridge_pack_args(&q, args, count);
        if (e) return e;
    } else if (argument) snprintf(q.argument, sizeof(q.argument), "%s", argument);
    int e = bridge(t, &c, DESK_BRIDGE_LAUNCH, &q, &r);
    if (vector) audit(t, "console launch %s argc=%u result=%d", program, count, e);   /* l10n-ignore */
    else audit(t, "console launch %s%s%s result=%d", program, argument ? " " : "", argument ? argument : "", e);   /* l10n-ignore */
    return e;
}
int term_console_launch(struct terminal *t, const char *program, const char *argument)
{
    return console_launch(t, program, argument, NULL, 0, 0);
}
int term_console_launch_args(struct terminal *t, const char *program, const char *const *args, unsigned count)
{
    return console_launch(t, program, NULL, args, count, 1);
}
int term_console_volume(struct terminal *t, uint32_t left, uint32_t right, uint32_t mute)
{
    struct term_console_state c; int who = console_state(t, &c);
    if (who != CONSOLE_SAME) { console_refusal(t, who, &c); return refusal_error(who); }
    struct desk_bridge_request q; struct desk_bridge_reply r; memset(&q, 0, sizeof(q));
    q.values[0] = left; q.values[1] = right; q.values[2] = mute;
    int e = bridge(t, &c, DESK_BRIDGE_VOLUME, &q, &r);
    audit(t, "console volume %u/%u mute=%u result=%d", left, right, mute, e);   /* l10n-ignore */
    return e;
}

/* ---- fonts and game controllers (console desktop services) ---- */
static int fonts_command(struct terminal *t, int n, char **a)
{
    struct term_console_state c; int who = console_state(t, &c);
    if (who != CONSOLE_SAME) {
        term_write(t, _("Fonts are registered through the console desktop's Fonts folder service.\n"));
        console_refusal(t, who, &c); return refusal_error(who);
    }
    struct desk_bridge_request q; struct desk_bridge_reply r; memset(&q, 0, sizeof(q));
    if (n <= 3 || same(a[2], "LIST")) {
        if (n > 3) return -EINVAL;
        q.values[0] = DESK_BRIDGE_FONTS_LIST;
        for (unsigned guard = 0; guard < 64; guard++) {
            int e = bridge(t, &c, DESK_BRIDGE_FONTS, &q, &r);
            if (e) return e;
            r.text[sizeof(r.text) - 1] = 0; term_write(t, r.text);
            if (!r.values[0]) { term_printf(t, _("%u fonts.\n"), r.values[1]); return 0; }
            q.values[1] = r.values[0];
        }
        return -EIO;
    }
    if (n != 4 || (!same(a[2], "INSTALL") && !same(a[2], "REMOVE"))) return -EINVAL;
    q.values[0] = same(a[2], "INSTALL") ? DESK_BRIDGE_FONTS_INSTALL : DESK_BRIDGE_FONTS_REMOVE;
    char path[FM_PATH];
    if (q.values[0] == DESK_BRIDGE_FONTS_INSTALL) { int e = term_path(t, a[3], path); if (e) return e; } else snprintf(path, sizeof(path), "%s", a[3]);
    if (strlen(path) >= sizeof(q.argument)) return -ENAMETOOLONG;
    snprintf(q.argument, sizeof(q.argument), "%s", path);
    int e = bridge(t, &c, DESK_BRIDGE_FONTS, &q, &r);
    audit(t, "settings fonts %s %s result=%d", a[2], path, e);   /* l10n-ignore */
    if (!e) term_write(t, q.values[0] == DESK_BRIDGE_FONTS_INSTALL ? _("The font is installed.\n") : _("The font is removed.\n"));
    return e;
}
static int joystick_command(struct terminal *t, int n, char **a)
{
    if (n > 4 || (n >= 3 && !same(a[2], "GET"))) return -EINVAL;
    long device = 0;
    if (n == 4 && parse_number(a[3], 0, 15, &device)) return -EINVAL;
    struct term_console_state c; int who = console_state(t, &c);
    if (who != CONSOLE_SAME) { console_refusal(t, who, &c); return refusal_error(who); }
    struct desk_bridge_request q; struct desk_bridge_reply r; memset(&q, 0, sizeof(q));
    struct ciuki_joystick_control j; memset(&j, 0, sizeof(j));
    j.version = 1; j.size = sizeof(j); j.device = (uint32_t)device; j.operation = CIUKI_JOY_QUERY;
    memcpy(q.argument, &j, sizeof(j));
    int e = bridge(t, &c, DESK_BRIDGE_JOYSTICK, &q, &r);
    if (e) return e;
    memcpy(&j, r.text, sizeof(j));
    term_printf(t, _("Device %u: %s, %u axes, %u buttons, mode %s\n"), j.device, j.attached ? _("attached") : _("not attached"), j.axes, j.buttons,
                j.mode == CIUKI_JOY_TWO_STICKS ? _("two sticks") : j.mode == CIUKI_JOY_DISABLED ? _("disabled") : _("four axes"));
    return 0;
}

/* ---- SETTINGS ---- */
static int list_applets(struct terminal *t)
{
    term_write(t, _("Applet         Settings\n"));
    for (size_t i = 0; i < sizeof(applets) / sizeof(*applets); i++) term_printf(t, "%-14s %s\n", applets[i].name, _(applets[i].title));
    term_write(t, _("\nSETTINGS applet shows its settings; SETTINGS applet SET key=value changes one.\n"));
    return 0;
}
static int show_applet(struct terminal *t, const struct applet *a, const char *only)
{
    if (a->kind == K_DATETIME) { term_write(t, _("Use DATE and TIME to set the date and time, and TZUTIL for the time zone.\n")); return 0; }
    if (a->kind == K_SOUNDS) {
        int e = 0; char value[SOUND_NAME_MAX];
        if (only) { e = term_settings_get(t, a->name, only, value, sizeof(value)); if (!e) term_printf(t, "%s=%s\n", only, value); return e; }
        e = get_sounds(t, NULL, NULL, 0);
        if (!term_settings_get(t, a->name, "master_volume", value, sizeof(value))) term_printf(t, "master_volume=%s\n", value);
        if (!term_settings_get(t, a->name, "mute", value, sizeof(value))) term_printf(t, "mute=%s\n", value);
        return e;
    }
    if (a->kind == K_POWER) {
        struct pp_config *c = malloc(sizeof(*c)); if (!c) return -ENOMEM;
        int e = term_settings_power_load(t, c);
        if (!e) {
            power_machine_overlay(t, c);   /* fx-sshfix round 3 */
            if (only) { char v[96]; e = term_settings_get(t, a->name, only, v, sizeof(v)); if (!e) term_printf(t, "%s=%s\n", only, v); }
            else power_print(t, c, NULL);
        }
        free(c); return e;
    }
    if (a->kind != K_CFG) return -EINVAL;
    if (only) { char v[CFG_PATH_MAX]; int e = term_settings_get(t, a->name, only, v, sizeof(v)); if (!e) term_printf(t, "%s=%s\n", only, v); return e; }
    if (!a->keys) {
        struct cfg_job j; int e = cfg_open(t, &j);
        if (!e) { e = cfg_print(t, j.s, a->prefix); cfg_close(&j); }
        return e;
    }
    for (const char *const *k = a->keys; *k; k++) {
        char v[CFG_PATH_MAX];
        if (!term_settings_get(t, a->name, *k, v, sizeof(v))) term_printf(t, "%s=%s\n", *k, v);
    }
    return 0;
}
static int settings_command(struct terminal *t, int n, char **a)
{
    if (n == 1 || (n == 2 && same(a[1], "LIST"))) return list_applets(t);
    const struct applet *ap = applet_named(a[1]);
    if (!ap) { term_printf(t, _("There is no settings applet named %s. SETTINGS LIST shows them.\n"), a[1]); return -ENOENT; }
    if (ap->kind == K_FONTS) return fonts_command(t, n, a);
    if (ap->kind == K_JOYSTICK) return joystick_command(t, n, a);
    if (n == 2) return show_applet(t, ap, NULL);
    if (same(a[2], "GET")) { if (n > 4) return -EINVAL; return show_applet(t, ap, n == 4 ? a[3] : NULL); }
    if (!same(a[2], "SET") || n < 4) return -EINVAL;
    for (int i = 3; i < n; i++) {
        char *eq = strchr(a[i], '=');
        if (!eq || eq == a[i]) { term_printf(t, _("%s: the form is key=value.\n"), a[i]); return -EINVAL; }
        *eq = 0;
        int e = term_settings_set(t, ap->name, a[i], eq + 1);
        *eq = '=';
        if (e) return e;
    }
    return 0;
}

const struct term_usage_row term_settings_usage[] = {
    {"SETTINGS", N_("Shows or changes the Control Panel's settings of your account.\n\n"
                    "SETTINGS [LIST]\nSETTINGS applet [GET [key]]\nSETTINGS applet SET key=value [key=value ...]\n"
                    "SETTINGS fonts [LIST | INSTALL file.ttf | REMOVE name]\nSETTINGS joystick [GET [device]]\n\n"
                    "Applets: display, regional, mouse, keyboard, accessibility, multimedia, power, sounds, fonts, joystick, datetime.\n"
                    "When you are also the user logged on at the console, a change is applied to the desktop at once;\n"
                    "otherwise it is saved in your profile and applies the next time you log on.\n")},
    {NULL, NULL},
};
int term_settings(struct terminal *t, int n, char **a, int *result)
{
    if (!same(a[0], "SETTINGS")) return 0;
    *result = settings_command(t, n, a);
    return 1;
}
