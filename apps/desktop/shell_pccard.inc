/* SPDX-License-Identifier: MIT
 * fx-cardbus round 2 (docs/design/pccard-cardbus.md 8): Windows 98's PC Card
 * taskbar control. Included by shell.c.
 *
 * Windows 98 (Resource Kit wrkc15_7: "You can click the PC Card icon on the
 * taskbar to remove the card without shutting down Windows 98"; wrkc24_2:
 * the computer "beeps when the device is configured and loaded"):
 *   - the icon stands in the notification area while a card is in a socket
 *     and "Show control on taskbar" is set;
 *   - a left click lists one "Stop <card>" command per card, a right click
 *     offers "Adjust PC Card Properties", a double click opens the properties;
 *   - Stop ends with "You may safely remove this device.";
 *   - a card configured by its driver beeps low then high, a card stopped or
 *     removed beeps high then low ("Disable PC card sound effects");
 *   - a card pulled out before Stop brings the warning ("Display warning if
 *     card is removed before it is stopped").
 * The sockets come from call 107 (pccard.c polls it off the UI thread); the
 * three options are per-user lines of desktop.cfg (pccard_prefs.h). */
#include "pccard_prefs.h"

static struct desk_box pccard_icon_box(const struct desktop *d) { return desk_shell_tray_icon_box(d, SH_TRAY_PCCARD); }
static int pccard_menu_open(const struct desktop *d)
{ return d->sh.levels && (d->sh.menus[0].kind == SH_MENU_PCCARD || d->sh.menus[0].kind == SH_MENU_PCCARD_PROPERTIES); }
/* The icon left the tray or the cards changed: nothing may keep pointing at it. */
static void pccard_dismiss(struct desktop *d)
{
    if (d->sh.tooltip == 11) tooltip_hide(d);
    if (pccard_menu_open(d)) desk_menu_close(d);
}
void desk_shell_pccard_config(struct desktop *d)
{
    int width = desk_shell_tray_box(d).w, shown = desk_shell_pccard_shown(d);
    struct desk_pccard_prefs p = desk_pccard_prefs(d->sh.cfg.extra);
    d->sh.pccard_hidden = !p.tray; d->sh.pccard_no_warning = !p.warning; d->sh.pccard_quiet = !p.sounds;
    if (!d->shell || shown == desk_shell_pccard_shown(d)) return;
    pccard_dismiss(d);
    desk_shell_tray_damage(d, width);
}
/* "Stop <card>": the product string is the card's CIS text (up to 63 bytes),
 * a menu label holds 43; a longer one ends in "..." on a character boundary. */
static void pccard_stop_label(char *label, size_t size, const char *product)
{
    char full[128];
    snprintf(full, sizeof(full), _("Stop %s"), product);
    size_t n = strlen(full);
    if (n < size) { memcpy(label, full, n + 1); return; }
    n = size - 4;
    while (n && ((unsigned char)full[n] & 0xc0) == 0x80) n--;
    while (n && full[n - 1] == ' ') n--;
    memcpy(label, full, n); memcpy(label + n, "...", 4);
}
static void pccard_menu(struct desktop *d, struct sh_menu *m)
{
    const struct sh_pccard *p = &d->sh.pccard;
    for (unsigned i = 0; i < p->count && i < CIUKI_PCCARD_SOCKETS; i++) if (p->socket[i].card) {
        char label[sizeof(m->items[0].label)];
        pccard_stop_label(label, sizeof(label), p->socket[i].product);
        item(m, label, NULL, SH_ACT_PCCARD_STOP, (int)p->socket[i].number, 0);
    }
}
static void pccard_tooltip(const struct desktop *d, char *text, size_t size)
{
    const struct sh_pccard *p = &d->sh.pccard;
    int n = snprintf(text, size, "%s", C_("PC Card tray status", "PC Card (PCMCIA)"));
    for (unsigned i = 0; i < p->count && i < CIUKI_PCCARD_SOCKETS && n > 0 && (size_t)n < size; i++)
        if (p->socket[i].card) n += snprintf(text + n, size - (size_t)n, "\n%s", p->socket[i].product);
}
static void pccard_tone(struct desktop *d, unsigned tone)
{ if (!d->sh.pccard_quiet && d->sound_tone) d->sound_tone(d, tone); }
static const struct sh_pccard_socket *pccard_socket(const struct sh_pccard *p, uint32_t number)
{
    for (unsigned i = 0; i < p->count && i < CIUKI_PCCARD_SOCKETS; i++) if (p->socket[i].number == number) return &p->socket[i];
    return NULL;
}
void desk_shell_pccard_update(struct desktop *d, const struct ciuki_pccard_info *info)
{
    struct sh_pccard now, *old = &d->sh.pccard;
    memset(&now, 0, sizeof(now));
    now.valid = 1; now.generation = info->generation;
    now.count = info->socket_count < CIUKI_PCCARD_SOCKETS ? info->socket_count : CIUKI_PCCARD_SOCKETS;
    for (unsigned i = 0; i < now.count; i++) {
        const struct ciuki_pccard_socket *k = &info->sockets[i];
        struct sh_pccard_socket *s = &now.socket[i];
        s->number = k->number; s->surprises = k->surprises;
        s->card = (k->flags & CIUKI_PCCARD_PRESENT) && !(k->flags & CIUKI_PCCARD_STOPPED);
        for (unsigned f = 0; s->card && f < k->function_count && f < CIUKI_PCCARD_FUNCTIONS; f++)
            if (k->functions[f].flags & CIUKI_PCCARD_FN_CONFIGURED) s->configured = 1;
        const char *product = s->card && k->function_count && k->functions[0].product[0] ? k->functions[0].product : "";
        snprintf(s->product, sizeof(s->product), "%.*s", (int)sizeof(s->product) - 1, product[0] ? product : _("PC Card"));
        if (!s->card) s->product[0] = 0;
    }
    if (!memcmp(old, &now, sizeof(now))) return;
    /* The first record only describes the session's start: the cards that
     * were there make no sound and earlier removals bring no warning. */
    int in = 0, out = 0, surprise = 0;
    if (old->valid) for (unsigned i = 0; i < now.count; i++) {
        const struct sh_pccard_socket *s = &now.socket[i], *was = pccard_socket(old, s->number);
        if (!was) { in |= s->configured; continue; }
        if (s->surprises != was->surprises) surprise = 1;
        if (was->card && !s->card) out = 1;
        if (s->configured && !was->configured) in = 1;
    }
    int width = desk_shell_tray_box(d).w;
    if (d->shell) pccard_dismiss(d);   /* a Stop menu or the tooltip would list the old cards */
    memcpy(old, &now, sizeof(now));    /* with its padding: the comparison above is memcmp */
    if (d->shell) desk_shell_tray_damage(d, width);
    if (in) pccard_tone(d, ACC_TONE_CARD_IN);
    else if (out) pccard_tone(d, ACC_TONE_CARD_OUT);
    if (surprise) {
        fprintf(stderr, "[desktop] pccard removed-before-stop warning=%d\n", !d->sh.pccard_no_warning);
        if (!d->sh.pccard_no_warning)
            desk_shell_notice_class(d, _("PC Card (PCMCIA)"),
                _("A PC Card was removed before it was stopped. This can lose data or make programs stop responding.\n\n"
                  "Before you remove a PC Card, click the PC Card icon on the taskbar, and then click the Stop command for the card."),
                DU_DLG_ICON_WARNING);
    }
}
void desk_shell_pccard_stopped(struct desktop *d, unsigned socket, int result)
{
    const struct sh_pccard_socket *s = pccard_socket(&d->sh.pccard, socket);
    char text[256];
    fprintf(stderr, "[desktop] pccard stop socket=%u result=%d\n", socket, result);
    if (!result || result == -EALREADY) {
        /* Windows 98's message, under the card's name. */
        if (s && s->product[0]) snprintf(text, sizeof(text), "%s\n\n%s", s->product, _("You may safely remove this device."));
        else snprintf(text, sizeof(text), "%s", _("You may safely remove this device."));
        desk_shell_notice_class(d, _("PC Card (PCMCIA)"), text, DU_DLG_ICON_INFO);
        return;
    }
    desk_shell_notice_class(d, _("PC Card (PCMCIA)"),
        result == -ENODEV ? _("There is no card in this socket.") :
        result == -EACCES || result == -EPERM ? _("Only the logged-on user or an administrator can stop a PC Card.") :
        result == -EBUSY ? _("The device cannot be stopped now. Close the programs that use it and try again.") :
        result == -ETIMEDOUT ? _("The card did not stop in time. Close the programs that use it and try again.") :
        _("The card could not be stopped."), DU_DLG_ICON_WARNING);
}
/* A press on the icon; 1 when it was taken. */
static int pccard_press(struct desktop *d, int32_t x, int32_t y, int button)
{
    if (!desk_shell_pccard_shown(d) || !desk_contains(pccard_icon_box(d), x, y)) return 0;
    if (button != CIUKI_BUTTON_LEFT && button != CIUKI_BUTTON_RIGHT) return 0;
    if (d->sh.volume_open) damage(d, outer(volume_popup(d)));
    if (d->sh.network_open) damage(d, outer(network_popup(d)));
    if (d->sh.media_open) damage(d, outer(media_popup(d)));
    d->sh.volume_open = d->sh.network_open = d->sh.media_open = 0;
    power_flyout_close(d);
    if (button == CIUKI_BUTTON_RIGHT) { d->sh.pccard_click_ns = 0; desk_menu_open(d, SH_MENU_PCCARD_PROPERTIES, x, y); return 1; }
    if (d->sh.pccard_click_ns && d->now_ns - d->sh.pccard_click_ns <= (uint64_t)d->sh.cfg.double_click_ms * 1000000ull) {
        /* The second click of a double click: the first one's Stop menu is
         * already closed (a click outside a menu closes it). */
        d->sh.pccard_click_ns = 0;
        if (program_index(d, "control") >= 0) launch_named(d, "control", "--panel=pccard");
        return 1;
    }
    d->sh.pccard_click_ns = d->now_ns ? d->now_ns : 1;
    struct desk_box b = pccard_icon_box(d);
    desk_menu_open(d, SH_MENU_PCCARD, b.x, b.y + b.h + SH_TRAY_GAP);
    return 1;
}
