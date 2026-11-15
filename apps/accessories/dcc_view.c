/* SPDX-License-Identifier: MIT
 * Direct Cable Connection window: the Windows 98 wizard choices (host or
 * guest, port, password) on one page, then the connection status page with
 * Listen/Connect, View Host, Change and Close. The host goes back to waiting
 * when its guest hangs up, as the Windows host does. */
#include "dcc.h"
#include "l10n.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static int setup_ids[] = { DCC_INTRO, DCC_ROLE_HOST, DCC_ROLE_GUEST, DCC_PORT_LABEL, DCC_PORT, DCC_BAUD_LABEL, DCC_BAUD,
                           DCC_USE_PASSWORD, DCC_PASSWORD_LABEL, DCC_PASSWORD, DCC_FINISH, DCC_CANCEL };
static int status_ids[] = { DCC_STATUS, DCC_DETAIL, DCC_START, DCC_VIEW, DCC_CHANGE, DCC_CLOSE };
static void set_text(struct dcc_app *a, int id, const char *text)
{
    struct du_widget *w = du_get(a->ui, id);
    if (w && strcmp(w->text, text)) { du_set_text(w, text); du_invalidate(a->ui, w->box); }
}
static void set_state(struct dcc_app *a, int id, int hidden, int disabled)
{
    struct du_widget *w = du_get(a->ui, id);
    if (w && (w->hidden != hidden || w->disabled != disabled)) { w->hidden = (uint8_t)hidden; w->disabled = (uint8_t)disabled; du_invalidate(a->ui, w->box); }
}
static int active(const struct dcc_app *a)
{ return a->live.state >= CIUKI_DUN_DIALING && a->live.state <= CIUKI_DUN_CONNECTED; }
static void setup_show(struct dcc_app *a)
{
    int host = a->settings.role == DCC_HOST;
    du_get(a->ui, DCC_ROLE_HOST)->value = host; du_get(a->ui, DCC_ROLE_GUEST)->value = !host;
    du_get(a->ui, DCC_PORT)->value = (int)a->settings.port;
    unsigned baud = 0; for (unsigned i = 0; i < DCC_BAUDS; i++) if (dcc_bauds[i] == a->settings.baud) baud = i;
    du_get(a->ui, DCC_BAUD)->value = (int)baud;
    du_get(a->ui, DCC_USE_PASSWORD)->value = (int)a->settings.password_on;
    set_text(a, DCC_USE_PASSWORD, C_("dialog:dcc-setup", "&Use password protection"));
    set_text(a, DCC_PASSWORD_LABEL, host ? _("Password:") : _("Host password (if any):"));
    set_state(a, DCC_USE_PASSWORD, 0, !host);
    set_state(a, DCC_PASSWORD, 0, host && !a->settings.password_on);
    du_invalidate(a->ui, (struct du_rect){ 0, 0, DCC_W, DCC_H });
}
static void describe(struct dcc_app *a)
{
    const char *port = dcc_port_label(a->settings.port); int host = a->settings.role == DCC_HOST;
    char peer[24] = ""; if (a->live.peer) { const uint8_t *b = (const uint8_t *)&a->live.peer; snprintf(peer, sizeof(peer), "%u.%u.%u.%u", b[0], b[1], b[2], b[3]); }
    a->detail[0] = 0;
    switch (a->live.state) {
    case CIUKI_DUN_DIALING:
        snprintf(a->status, sizeof(a->status), host ? _("Waiting for the guest computer to connect over %s...") : _("Connecting to the host computer over %s..."), port); break;
    case CIUKI_DUN_NEGOTIATING:
        snprintf(a->status, sizeof(a->status), host ? _("Checking the guest computer's password...") : _("Verifying user name and password...")); break;
    case CIUKI_DUN_CONNECTED:
        if (host) snprintf(a->status, sizeof(a->status), _("Connected to the guest computer (%s) over %s."), peer, port);
        else if (a->host_name[0]) snprintf(a->status, sizeof(a->status), _("Connected to host %s (%s) over %s."), a->host_name, peer, port);
        else snprintf(a->status, sizeof(a->status), _("Connected to the host computer (%s) over %s."), peer, port);
        snprintf(a->detail, sizeof(a->detail), host ? _("The guest can use the folders and printers this computer shares.") :
                 _("Click View Host to browse the host computer's shared folders."));
        break;
    case CIUKI_DUN_FAILED:
        dcc_error_text(a->live.error, a->status, sizeof(a->status), a->settings.port); break;
    default:
        snprintf(a->status, sizeof(a->status), host ? _("Not listening. Click Listen to wait for the guest computer on %s.") :
                 _("Not connected. Click Connect to connect to the host computer on %s."), port);
        break;
    }
    if (host && !a->detail[0] && !a->sharing)
        snprintf(a->detail, sizeof(a->detail), _("File and Printer Sharing is off: the guest will not see any shared folders."));
}
static void status_show(struct dcc_app *a)
{
    describe(a);
    set_text(a, DCC_STATUS, a->status); set_text(a, DCC_DETAIL, a->detail);
    int host = a->settings.role == DCC_HOST, busy = active(a);
    set_text(a, DCC_START, busy ? C_("dcc start", "&Disconnect") : host ? C_("dcc start", "&Listen") : C_("dialog:dcc-status", "&Connect"));
    set_state(a, DCC_START, 0, 0);
    set_state(a, DCC_VIEW, host, !(a->live.state == CIUKI_DUN_CONNECTED && a->live.peer));
}
static void show_page(struct dcc_app *a, int page)
{
    a->page = page;
    for (unsigned i = 0; i < sizeof(setup_ids) / sizeof(setup_ids[0]); i++) set_state(a, setup_ids[i], page != DCC_PAGE_SETUP, 0);
    for (unsigned i = 0; i < sizeof(status_ids) / sizeof(status_ids[0]); i++) set_state(a, status_ids[i], page != DCC_PAGE_STATUS, 0);
    if (page == DCC_PAGE_SETUP) { setup_show(a); du_focus(a->ui, a->settings.role == DCC_HOST ? DCC_ROLE_HOST : DCC_ROLE_GUEST); }
    else { status_show(a); du_focus(a->ui, DCC_START); }
    du_invalidate(a->ui, (struct du_rect){ 0, 0, DCC_W, DCC_H });
}
static int call(struct dcc_app *a, unsigned op, struct ciuki_dialup *r)
{ return a->backend && a->backend->call ? a->backend->call(a->backend->ctx, op, r) : -ENOSYS; }
static void refresh(struct dcc_app *a)
{
    struct ciuki_dialup r = { .version = CIUKI_DUN_VERSION, .size = sizeof(r) };
    if (!call(a, CIUKI_DUN_GET, &r)) a->live = r;
}
static void error_box(struct dcc_app *a, const char *text)
{
    static const char *const ok[] = { "OK" };
    du_message(a->ui, DCC_D_ERROR, _("Direct Cable Connection"), text, DU_DLG_ICON_ERROR, ok, 1, 0, 0);
}
static void start(struct dcc_app *a)
{
    refresh(a);
    if (active(a) && !(a->live.flags & (CIUKI_DUN_CABLE_HOST | CIUKI_DUN_CABLE_GUEST))) {
        error_box(a, _("Another Dial-Up Networking connection is using the serial connection. Disconnect it first.")); return;
    }
    struct ciuki_dialup r; struct du_widget *pw = du_get(a->ui, DCC_PASSWORD);
    if (a->settings.role == DCC_HOST && a->settings.password_on && pw && !pw->text[0]) {
        error_box(a, _("Passwords are not saved. Click Change and type the password the guest computer must use.")); return;
    }
    int e = dcc_record(&a->settings, pw ? pw->text : "", a->live.generation, &r);
    a->sharing = a->backend && a->backend->sharing ? a->backend->sharing(a->backend->ctx) : -1;
    if (!e) e = call(a, CIUKI_DUN_CONNECT, &r);
    memset(r.password, 0, sizeof(r.password));
    if (e) { char text[160]; error_box(a, dcc_error_text(e, text, sizeof(text), a->settings.port)); return; }
    a->running = 1; a->host_name[0] = 0; a->nb_tries = 0; a->live = r;
    status_show(a);
}
static void stop(struct dcc_app *a)
{
    a->running = 0; refresh(a);
    if (active(a) && (a->live.flags & (CIUKI_DUN_CABLE_HOST | CIUKI_DUN_CABLE_GUEST))) {
        struct ciuki_dialup r = a->live; (void)call(a, CIUKI_DUN_DISCONNECT, &r); a->live = r;
    }
}
void dcc_poll(struct dcc_app *a)
{
    uint32_t before = a->live.state;
    refresh(a);
    int ours = (a->live.flags & (CIUKI_DUN_CABLE_HOST | CIUKI_DUN_CABLE_GUEST)) != 0;
    /* The Windows host waits again when its guest disconnects. */
    if (a->running && a->settings.role == DCC_HOST && before == CIUKI_DUN_CONNECTED && a->live.state == CIUKI_DUN_OFFLINE && ours && !a->closing) {
        start(a); return;
    }
    if (a->running && (a->live.state == CIUKI_DUN_OFFLINE || a->live.state == CIUKI_DUN_FAILED)) a->running = 0;
    if (a->settings.role == DCC_GUEST && a->live.state == CIUKI_DUN_CONNECTED && a->live.peer && !a->host_name[0] && a->backend) {
        uint8_t reply[600];
        int n = a->backend->answer ? a->backend->answer(a->backend->ctx, reply, sizeof(reply)) : -ENOSYS;
        if (n > 0 && !dcc_nbstat_parse(reply, (size_t)n, a->nb_id, a->host_name)) {}
        else if (a->nb_tries < 3 && a->ui->now >= a->nb_next && a->backend->query) {
            uint8_t q[50]; a->nb_id = (uint16_t)(0x4443 + a->nb_tries); dcc_nbstat_query(q, a->nb_id);
            (void)a->backend->query(a->backend->ctx, a->live.peer, q, sizeof(q));
            a->nb_tries++; a->nb_next = a->ui->now + 700000000ull;
        }
    }
    if (a->page == DCC_PAGE_STATUS) status_show(a);
}
static void finish(struct dcc_app *a)
{
    struct dcc_settings s = a->settings;
    s.role = du_get(a->ui, DCC_ROLE_HOST)->value ? DCC_HOST : DCC_GUEST;
    s.port = (unsigned)du_get(a->ui, DCC_PORT)->value; s.baud = dcc_bauds[du_get(a->ui, DCC_BAUD)->value % DCC_BAUDS];
    s.password_on = s.role == DCC_HOST && du_get(a->ui, DCC_USE_PASSWORD)->value;
    if (s.port == DCC_LPT) {
        static const char *const ok[] = { "OK" };
        du_message(a->ui, DCC_D_PARALLEL, _("Direct Cable Connection"),
                   _("Parallel cable connections are not available: CiukiOS has no network transport for the LPT port. "
                   "Connect the computers with a null-modem serial cable and choose its COM port."), DU_DLG_ICON_WARNING, ok, 1, 0, 0);
        return;
    }
    if (s.password_on && !du_get(a->ui, DCC_PASSWORD)->text[0]) { error_box(a, _("Type the password the guest computer must use.")); return; }
    a->settings = s;
    char text[128];
    if (dcc_settings_format(&s, text, sizeof(text)) > 0 && a->backend && a->backend->save) (void)a->backend->save(a->backend->ctx, text);
    show_page(a, DCC_PAGE_STATUS); start(a);
}
int dcc_close(struct dcc_app *a)
{
    a->closing = 1;
    if (a->running || active(a)) stop(a);
    return 1;
}
void dcc_event(struct du_ui *u, const struct du_event *e, void *user)
{
    struct dcc_app *a = user; (void)u;
    if (e->type == DU_EV_TICK && e->id == DCC_T_POLL) { dcc_poll(a); return; }
    if (e->type == DU_EV_CHANGE && (e->id == DCC_ROLE_HOST || e->id == DCC_ROLE_GUEST || e->id == DCC_USE_PASSWORD)) {
        a->settings.role = du_get(u, DCC_ROLE_HOST)->value ? DCC_HOST : DCC_GUEST;
        a->settings.password_on = (unsigned)du_get(u, DCC_USE_PASSWORD)->value;
        setup_show(a); return;
    }
    if (e->type == DU_EV_SELECT && e->id == DCC_PORT && e->index >= 0 && e->index < DCC_PORTS) { a->settings.port = (unsigned)e->index; return; }
    if (e->type != DU_EV_ACTIVATE) return;
    switch (e->id) {
    case DCC_FINISH: finish(a); break;
    case DCC_CANCEL: show_page(a, DCC_PAGE_STATUS); break;
    case DCC_START: refresh(a); if (active(a) && (a->live.flags & (CIUKI_DUN_CABLE_HOST | CIUKI_DUN_CABLE_GUEST))) { stop(a); status_show(a); } else start(a); break;
    case DCC_VIEW: {
        char unc[32];
        if (!dcc_host_path(a->live.peer, unc, sizeof(unc)) && a->backend && a->backend->open_host && a->backend->open_host(a->backend->ctx, unc))
            error_box(a, _("Files could not be opened on the host computer's shared folders."));
        break;
    }
    case DCC_CHANGE: stop(a); show_page(a, DCC_PAGE_SETUP); break;
    case DCC_CLOSE: dcc_close(a); break;
    default: break;
    }
}
/* Wrapped text panels (labels draw a single line). */
void dcc_paint(struct du_ui *u, void *user)
{
    (void)user; static const int ids[] = { DCC_INTRO, DCC_STATUS, DCC_DETAIL };
    for (unsigned i = 0; i < 3; i++) {
        struct du_widget *w = du_get(u, ids[i]);
        if (!w || w->hidden) continue;
        du_fill(&u->canvas, w->box, DU_FACE); du_text_wrap(&u->canvas, w->box, w->text, DU_INK);
    }
}
void dcc_attach(struct dcc_app *a, struct du_ui *u, const struct dcc_backend *b)
{
    memset(a, 0, sizeof(*a)); a->ui = u; a->backend = b;
    dcc_settings_default(&a->settings);
    char text[256]; int configured = 0;
    if (b && b->load) { int n = b->load(b->ctx, text, sizeof(text)); if (n > 0 && (size_t)n < sizeof(text)) { text[n] = 0; configured = !dcc_settings_parse(text, &a->settings); } }
    for (unsigned i = 0; i < DCC_PORTS; i++) a->port_items[i] = (struct du_item){ .text = { dcc_port_label(i) } };
    static char bauds[DCC_BAUDS][16];
    for (unsigned i = 0; i < DCC_BAUDS; i++) { snprintf(bauds[i], sizeof(bauds[i]), "%u bps", dcc_bauds[i]); a->baud_items[i] = (struct du_item){ .text = { bauds[i] } }; }
    /* Setup page. */
    du_add(u, DU_CANVAS, DCC_INTRO, (struct du_rect){ 20, 12, 460, 40 },
           _("Direct Cable Connection links two computers with a null-modem serial cable. The guest computer uses the folders the host computer shares."))->no_tabstop=1;
    struct du_widget *w = du_add(u, DU_RADIO, DCC_ROLE_HOST, (struct du_rect){ 30, 60, 440, 22 }, C_("dialog:dcc-setup", "&Host: this computer has the information you want"));
    w->total = 1;
    w = du_add(u, DU_RADIO, DCC_ROLE_GUEST, (struct du_rect){ 30, 86, 440, 22 }, C_("dialog:dcc-setup", "&Guest: this computer uses the host's information"));
    w->total = 1;
    du_add(u, DU_LABEL, DCC_PORT_LABEL, (struct du_rect){ 30, 122, 120, 20 }, C_("dialog:dcc-setup", "&Port:"));
    w = du_add(u, DU_COMBO, DCC_PORT, (struct du_rect){ 160, 118, 220, 24 }, ""); w->items = a->port_items; w->count = DCC_PORTS;
    du_add(u, DU_LABEL, DCC_BAUD_LABEL, (struct du_rect){ 30, 156, 120, 20 }, C_("dialog:dcc-setup", "&Speed:"));
    w = du_add(u, DU_COMBO, DCC_BAUD, (struct du_rect){ 160, 152, 220, 24 }, ""); w->items = a->baud_items; w->count = DCC_BAUDS;
    du_add(u, DU_CHECKBOX, DCC_USE_PASSWORD, (struct du_rect){ 30, 192, 300, 22 }, C_("dialog:dcc-setup", "&Use password protection"));
    du_add(u, DU_LABEL, DCC_PASSWORD_LABEL, (struct du_rect){ 30, 226, 180, 20 }, _("Password:"));
    w = du_add(u, DU_EDIT, DCC_PASSWORD, (struct du_rect){ 210, 222, 170, 24 }, ""); w->secret = 1;
    w = du_add(u, DU_BUTTON, DCC_FINISH, (struct du_rect){ 280, 292, 96, 26 }, C_("dialog:dcc-setup", "&Finish")); w->def = 1;
    du_add(u, DU_BUTTON, DCC_CANCEL, (struct du_rect){ 384, 292, 96, 26 }, _("Cancel"));
    /* Status page. */
    du_add(u, DU_CANVAS, DCC_STATUS, (struct du_rect){ 20, 24, 460, 60 }, "")->no_tabstop=1;
    du_add(u, DU_CANVAS, DCC_DETAIL, (struct du_rect){ 20, 96, 460, 60 }, "")->no_tabstop=1;
    du_add(u, DU_BUTTON, DCC_START, (struct du_rect){ 20, 292, 104, 26 }, C_("dialog:dcc-status", "&Connect"));
    du_add(u, DU_BUTTON, DCC_VIEW, (struct du_rect){ 132, 292, 104, 26 }, C_("dialog:dcc-status", "&View Host"));
    du_add(u, DU_BUTTON, DCC_CHANGE, (struct du_rect){ 244, 292, 104, 26 }, C_("dialog:dcc-status", "C&hange..."));
    du_add(u, DU_BUTTON, DCC_CLOSE, (struct du_rect){ 376, 292, 104, 26 }, _("Close"));
    u->event = dcc_event; u->user = a; u->paint = dcc_paint;
    refresh(a);
    a->sharing = b && b->sharing ? b->sharing(b->ctx) : -1;
    show_page(a, configured ? DCC_PAGE_STATUS : DCC_PAGE_SETUP);
    du_timer_start(u, DCC_T_POLL, 250000000ull, 1);
}
