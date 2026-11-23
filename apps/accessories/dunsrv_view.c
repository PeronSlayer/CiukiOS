/* SPDX-License-Identifier: MIT
 * Dial-Up Server window (Windows 98 Dial-Up Networking > Connections >
 * Dial-Up Server): caller access, password, comment, status, Disconnect
 * User and Server Type; OK, Cancel, Apply. Closing the window leaves the
 * server answering, as in Windows; No caller access stops it. */
#include "dunsrv.h"
#include "l10n.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static void set_text(struct dunsrv_app *a, int id, const char *text)
{
    struct du_widget *w = du_get(a->ui, id);
    if (w && strcmp(w->text, text)) { du_set_text(w, text); du_invalidate(a->ui, w->box); }
}
static void set_disabled(struct dunsrv_app *a, int id, int disabled)
{
    struct du_widget *w = du_get(a->ui, id);
    if (w && w->disabled != disabled) { w->disabled = (uint8_t)disabled; du_invalidate(a->ui, w->box); }
}
static int call(struct dunsrv_app *a, unsigned op, struct ciuki_dialup *r)
{ return a->backend && a->backend->call ? a->backend->call(a->backend->ctx, op, r) : -ENOSYS; }
static void refresh(struct dunsrv_app *a)
{
    struct ciuki_dialup r = { .version = CIUKI_DUN_VERSION, .size = sizeof(r) };
    if (!call(a, CIUKI_DUN_GET, &r)) a->live = r;
}
static int active(const struct ciuki_dialup *d) { return d->state >= CIUKI_DUN_DIALING && d->state <= CIUKI_DUN_CONNECTED; }
static int serving(const struct dunsrv_app *a) { return active(&a->live) && (a->live.flags & CIUKI_DUN_ANSWER); }
static void error_box(struct dunsrv_app *a, const char *text)
{
    static const char *ok[1]; ok[0] = "OK";
    du_message(a->ui, DUNSRV_D_ERROR, _("Dial-Up Server"), text, DU_DLG_ICON_ERROR, ok, 1, 0, 0);
}
static void show(struct dunsrv_app *a)
{
    int allow = du_get(a->ui, DUNSRV_ALLOW)->value;
    set_disabled(a, DUNSRV_PASSWORD, !allow); set_disabled(a, DUNSRV_COMMENT, !allow);
    set_disabled(a, DUNSRV_TYPE, !allow);
    set_disabled(a, DUNSRV_DISCONNECT, !(serving(a) && a->live.state == CIUKI_DUN_CONNECTED));
    char status[160]; dunsrv_status(&a->live, status, sizeof(status));
    if (a->restart) snprintf(status, sizeof(status), "%s", _("Restarting the server with the new settings..."));
    set_text(a, DUNSRV_STATUS, status);
    set_text(a, DUNSRV_PASSWORD_LABEL, a->password[0] ? _("Password protection: set for this session.") :
             a->settings.password_on ? _("Password protection: type the password with Change Password.") : _("Password protection: none."));
}
static void capture(struct dunsrv_app *a)
{
    a->settings.allow = (unsigned)du_get(a->ui, DUNSRV_ALLOW)->value;
    int port = du_get(a->ui, DUNSRV_PORT)->value, baud = du_get(a->ui, DUNSRV_BAUD)->value;
    if (port >= 0 && port < DUNSRV_PORTS) a->settings.port = (unsigned)port;
    if (baud >= 0 && baud < DUNSRV_BAUDS) a->settings.baud = dunsrv_bauds[baud];
    const char *comment = du_get(a->ui, DUNSRV_COMMENT)->text;
    if (strlen(comment) < sizeof(a->settings.comment)) snprintf(a->settings.comment, sizeof(a->settings.comment), "%s", comment);
}
static int start(struct dunsrv_app *a)
{
    struct ciuki_dialup r;
    if (a->settings.password_on && !a->password[0]) {
        error_box(a, _("Click Change Password and type the password callers must use. Passwords are not saved.")); return -EINVAL;
    }
    int e = dunsrv_record(&a->settings, a->password, a->live.generation, &r);
    if (!e) e = call(a, CIUKI_DUN_CONNECT, &r);
    memset(r.password, 0, sizeof(r.password));
    if (e) { char text[200]; error_box(a, dunsrv_error_text(e, text, sizeof(text), a->settings.port)); return e; }
    a->live = r; a->password_changed = 0; return 0;
}
static void stop(struct dunsrv_app *a, uint32_t flags)
{
    struct ciuki_dialup r = a->live; r.flags = flags;
    if (!call(a, CIUKI_DUN_DISCONNECT, &r)) a->live = r;
}
int dunsrv_apply(struct dunsrv_app *a)
{
    capture(a); refresh(a);
    int ok = 1;
    if (a->settings.allow) {
        if (active(&a->live) && !(a->live.flags & CIUKI_DUN_ANSWER)) {
            error_box(a, _("Another Dial-Up Networking connection is using the modem port. Disconnect it first.")); ok = 0;
        } else if (serving(a)) {
            /* New settings apply to future calls: restart once idle. */
            unsigned want = CIUKI_DUN_ANSWER | CIUKI_DUN_COMPRESS | (a->settings.encrypted ? CIUKI_DUN_ENCRYPTED_PASSWORD : 0);
            if (a->live.port != a->settings.port || a->live.baud != a->settings.baud || (a->live.flags & ~CIUKI_DUN_CALLER) != want || a->password_changed) {
                if (a->settings.password_on && !a->password[0]) { start(a); ok = 0; }
                else { a->restart = 1; stop(a, 0); }
            }
        } else if (start(a)) ok = 0;
    } else if (serving(a)) stop(a, 0);
    char text[256];
    if (dunsrv_settings_format(&a->settings, text, sizeof(text)) > 0 && a->backend && a->backend->save) (void)a->backend->save(a->backend->ctx, text);
    show(a); return ok;
}
void dunsrv_poll(struct dunsrv_app *a)
{
    refresh(a);
    if (a->restart && !active(&a->live)) { a->restart = 0; (void)start(a); }
    show(a);
}
static int password_accept(struct du_ui *ui, int button, void *ctx)
{
    struct dunsrv_app *a = ctx;
    if (button == 1) return 0;
    const char *first = ui->dialog.items[5].text, *second = ui->dialog.items[7].text;
    /* fx-nestdlg: a message box owned by the dialog, as Windows' Dial-Up Server password dialog. */
    if (strcmp(first, second)) return du_dialog_problem(ui, DU_DLG_ICON_WARNING, "%s", _("The passwords do not match. Type them again."));
    for (const unsigned char *p = (const void *)first; *p; p++)
        if (*p < 32 || *p > 126) return du_dialog_problem(ui, DU_DLG_ICON_WARNING, "%s", _("Use letters, digits and punctuation only."));
    if (strlen(first) >= sizeof(a->password)) return 1;
    snprintf(a->password, sizeof(a->password), "%s", first);
    a->settings.password_on = first[0] != 0; a->password_changed = 1;
    show(a); return 0;
}
static void password_open(struct dunsrv_app *a)
{
    static const char *buttons[2]; buttons[0] = "OK"; buttons[1] = _("Cancel");
    du_form_dialog(a->ui, DUNSRV_D_PASSWORD, _("Dial-Up Networking Password"),
                   _("Type the password callers must use (empty: none)."), 400, 230, buttons, 2, 1);
    a->ui->dialog.accept = password_accept; a->ui->dialog.accept_ctx = a;
    du_property_control(a->ui, 4, DU_LABEL, 0, (struct du_rect){ 16, 58, 160, 20 }, _("&New password:"));
    du_property_control(a->ui, 5, DU_EDIT, 360, (struct du_rect){ 180, 54, 200, 24 }, "")->secret = 1;
    du_property_control(a->ui, 6, DU_LABEL, 0, (struct du_rect){ 16, 92, 160, 20 }, _("&Confirm new password:"));
    du_property_control(a->ui, 7, DU_EDIT, 361, (struct du_rect){ 180, 88, 200, 24 }, "")->secret = 1;
    du_property_control(a->ui, 8, DU_LABEL, 0, (struct du_rect){ 16, 124, 364, 20 }, "");
    a->ui->dialog.focus = 5;
}
static int type_accept(struct du_ui *ui, int button, void *ctx)
{
    struct dunsrv_app *a = ctx;
    if (button == 1) return 0;
    unsigned type = (unsigned)ui->dialog.items[5].value;
    if (type >= DUNSRV_TYPES) return 1;
    if (type == DUNSRV_TYPE_RAS) return du_dialog_problem(ui, DU_DLG_ICON_WARNING, "%s", _("This type needs NetBEUI RAS, which CiukiOS does not provide."));
    a->settings.type = type; a->settings.encrypted = (unsigned)!!ui->dialog.items[7].value;
    return 0;
}
static void type_open(struct dunsrv_app *a)
{
    static const char *buttons[2]; buttons[0] = "OK"; buttons[1] = _("Cancel");
    for (unsigned i = 0; i < DUNSRV_TYPES; i++) a->type_items[i] = (struct du_item){ .text = { dunsrv_type_label(i) } };
    du_form_dialog(a->ui, DUNSRV_D_TYPE, _("Server Types"), _("Type of Dial-Up Server:"), 440, 280, buttons, 2, 1);
    a->ui->dialog.accept = type_accept; a->ui->dialog.accept_ctx = a;
    struct du_widget *w = du_property_control(a->ui, 5, DU_COMBO, 362, (struct du_rect){ 16, 40, 408, 24 }, "");
    w->items = a->type_items; w->count = DUNSRV_TYPES; w->value = (int)a->settings.type;
    du_property_control(a->ui, 4, DU_LABEL, 0, (struct du_rect){ 16, 78, 408, 20 }, _("Advanced options:"));
    /* lwIP negotiates no CCP compression (Stac/MPPC): shown off and unavailable. */
    w = du_property_control(a->ui, 6, DU_CHECKBOX, 363, (struct du_rect){ 32, 102, 392, 22 }, _("Enable software &compression"));
    w->value = 0; w->disabled = 1;
    du_property_control(a->ui, 7, DU_CHECKBOX, 364, (struct du_rect){ 32, 128, 392, 22 }, _("Require &encrypted password"))->value = (int)a->settings.encrypted;
    du_property_control(a->ui, 8, DU_LABEL, 0, (struct du_rect){ 16, 160, 408, 20 }, _("Default answers with PPP, the protocol of every supported caller."));
    du_property_control(a->ui, 9, DU_LABEL, 0, (struct du_rect){ 16, 184, 408, 20 }, "");
}
void dunsrv_event(struct du_ui *u, const struct du_event *e, void *user)
{
    struct dunsrv_app *a = user; (void)u;
    if (e->type == DU_EV_TICK && e->id == DUNSRV_T_POLL) { dunsrv_poll(a); return; }
    if (e->type == DU_EV_CHANGE && (e->id == DUNSRV_ALLOW || e->id == DUNSRV_NONE)) {
        du_get(a->ui, DUNSRV_ALLOW)->value = e->id == DUNSRV_ALLOW ? 1 : 0; du_get(a->ui, DUNSRV_NONE)->value = e->id == DUNSRV_NONE ? 1 : 0;
        show(a); du_invalidate(a->ui, (struct du_rect){ 0, 0, DUNSRV_W, DUNSRV_H }); return;
    }
    if (e->type != DU_EV_ACTIVATE) return;
    switch (e->id) {
    case DUNSRV_PASSWORD: password_open(a); break;
    case DUNSRV_TYPE: type_open(a); break;
    case DUNSRV_DISCONNECT: if (serving(a)) stop(a, CIUKI_DUN_CALLER); show(a); break;
    case DUNSRV_APPLY: (void)dunsrv_apply(a); break;
    case DUNSRV_OK: if (dunsrv_apply(a)) a->closing = 1; break;
    case DUNSRV_CANCEL: a->closing = 1; break;
    default: break;
    }
}
void dunsrv_paint(struct du_ui *u, void *user)
{
    (void)user; struct du_widget *w = du_get(u, DUNSRV_STATUS);
    if (!w || w->hidden) return;
    du_fill(&u->canvas, w->box, DU_FACE); du_text_wrap(&u->canvas, w->box, w->text, DU_INK);
}
void dunsrv_attach(struct dunsrv_app *a, struct du_ui *u, const struct dunsrv_backend *b)
{
    memset(a, 0, sizeof(*a)); a->ui = u; a->backend = b;
    dunsrv_settings_default(&a->settings);
    char text[256];
    if (b && b->load) { int n = b->load(b->ctx, text, sizeof(text)); if (n > 0 && (size_t)n < sizeof(text)) { text[n] = 0; (void)dunsrv_settings_parse(text, &a->settings); } }
    refresh(a);
    /* A running server shows its own settings. */
    if (serving(a)) { a->settings.allow = 1; a->settings.port = a->live.port < DUNSRV_PORTS ? a->live.port : 0; a->settings.baud = a->live.baud; }
    static const char *const ports[DUNSRV_PORTS] = { N_("Modem on COM1"), N_("Modem on COM2"), N_("Modem on COM3"), N_("Modem on COM4") };
    for (unsigned i = 0; i < DUNSRV_PORTS; i++) a->port_items[i] = (struct du_item){ .text = { _(ports[i]) } };
    static char bauds[DUNSRV_BAUDS][16];
    for (unsigned i = 0; i < DUNSRV_BAUDS; i++) { snprintf(bauds[i], sizeof(bauds[i]), "%u bps", dunsrv_bauds[i]); a->baud_items[i] = (struct du_item){ .text = { bauds[i] } }; }
    du_add(u, DU_LABEL, DUNSRV_PORT_LABEL, (struct du_rect){ 20, 18, 90, 20 }, _("&Modem:"));
    struct du_widget *w = du_add(u, DU_COMBO, DUNSRV_PORT, (struct du_rect){ 110, 14, 190, 24 }, "");
    w->items = a->port_items; w->count = DUNSRV_PORTS; w->value = (int)a->settings.port;
    w = du_add(u, DU_COMBO, DUNSRV_BAUD, (struct du_rect){ 310, 14, 130, 24 }, "");
    w->items = a->baud_items; w->count = DUNSRV_BAUDS;
    for (unsigned i = 0; i < DUNSRV_BAUDS; i++) if (dunsrv_bauds[i] == a->settings.baud) w->value = (int)i;
    w = du_add(u, DU_RADIO, DUNSRV_NONE, (struct du_rect){ 20, 54, 420, 22 }, _("&No caller access")); w->total = 1; w->value = !a->settings.allow;
    w = du_add(u, DU_RADIO, DUNSRV_ALLOW, (struct du_rect){ 20, 80, 420, 22 }, _("&Allow caller access")); w->total = 1; w->value = (int)a->settings.allow;
    du_add(u, DU_LABEL, DUNSRV_PASSWORD_LABEL, (struct du_rect){ 20, 116, 420, 20 }, "");
    du_add(u, DU_BUTTON, DUNSRV_PASSWORD, (struct du_rect){ 20, 140, 170, 26 }, _("Change &Password..."));
    du_add(u, DU_LABEL, DUNSRV_COMMENT_LABEL, (struct du_rect){ 20, 182, 90, 20 }, _("Co&mment:"));
    du_add(u, DU_EDIT, DUNSRV_COMMENT, (struct du_rect){ 110, 178, 330, 24 }, a->settings.comment);
    du_add(u, DU_LABEL, DUNSRV_STATUS_LABEL, (struct du_rect){ 20, 218, 70, 20 }, _("Status:"));
    du_add(u, DU_CANVAS, DUNSRV_STATUS, (struct du_rect){ 90, 218, 350, 40 }, "")->no_tabstop=1;
    du_add(u, DU_BUTTON, DUNSRV_DISCONNECT, (struct du_rect){ 20, 266, 150, 26 }, _("&Disconnect User"));
    du_add(u, DU_BUTTON, DUNSRV_TYPE, (struct du_rect){ 180, 266, 150, 26 }, _("Server &Type..."));
    w = du_add(u, DU_BUTTON, DUNSRV_OK, (struct du_rect){ 176, 318, 84, 26 }, "OK"); w->def = 1;
    du_add(u, DU_BUTTON, DUNSRV_CANCEL, (struct du_rect){ 266, 318, 84, 26 }, _("Cancel"));
    du_add(u, DU_BUTTON, DUNSRV_APPLY, (struct du_rect){ 356, 318, 84, 26 }, _("&Apply"));
    u->event = dunsrv_event; u->user = a; u->paint = dunsrv_paint;
    show(a);
    du_timer_start(u, DUNSRV_T_POLL, 500000000ull, 1);
}
