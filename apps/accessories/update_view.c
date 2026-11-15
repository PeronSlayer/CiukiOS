/* SPDX-License-Identifier: MIT
 * CiukiOS Update window (fx-bc-ux1, SY-14): the installation's status, the
 * update packages found in the update folders, on removable disks or chosen
 * with Browse, Install (stage + restart), Confirm, Cancel and Restore
 * previous version, as Windows 98's Windows Update product list and Restore
 * page (Resource Kit wrkc27_2.htm). */
#include "update_centre.h"
#include "l10n.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static void set_text(struct upd_app *a, int id, const char *text)
{
    struct du_widget *w = du_get(a->ui, id);
    if (w && strcmp(w->text, text)) { du_set_text(w, text); du_invalidate(a->ui, w->box); }
}
static void set_disabled(struct upd_app *a, int id, int disabled)
{
    struct du_widget *w = du_get(a->ui, id);
    if (w && w->disabled != !!disabled) { w->disabled = (uint8_t)!!disabled; du_invalidate(a->ui, w->box); }
}
static int call(struct upd_app *a, uint32_t action, const char *path)
{
    struct ciuki_update_job j; memset(&j, 0, sizeof(j));
    j.version = CIUKI_UPDATE_VERSION; j.size = sizeof(j); j.action = action;
    if (path) snprintf(j.path, sizeof(j.path), "%s", path);
    int r = a->host && a->host->call ? a->host->call(a->host->ctx, &j) : -ENOSYS;
    if (!r || action == CIUKI_UPDATE_STATUS) { a->status = j; }
    return r;
}
static void info(struct upd_app *a, int id, const char *text, int icon)
{
    du_message(a->ui, id, _("CiukiOS Update"), text, icon, NULL, 0, 0, 0);
}
static void ask(struct upd_app *a, int id, const char *text)
{
    static const char *buttons[2]; buttons[0] = _("&Yes"); buttons[1] = _("&No");
    du_message(a->ui, id, _("CiukiOS Update"), text, DU_DLG_ICON_QUESTION, buttons, 2, 0, 1);
}
static void show(struct upd_app *a)
{
    upd_status_text(&a->status, a->status_text, sizeof(a->status_text));
    if (a->status_error) snprintf(a->status_text, sizeof(a->status_text), "%s", upd_error_text(a->status_error));
    set_text(a, UPD_STATUS, a->status_text);
    for (unsigned i = 0; i < a->count; i++) {
        const struct upd_package *p = &a->packages[i];
        const char *name = strrchr(p->path, '/');
        snprintf(a->labels[i], sizeof(a->labels[i]), "%.47s", p->version[0] ? p->version : (name ? name + 1 : p->path));
        a->items[i] = (struct du_item){ .text = { a->labels[i], upd_state_text(p->state), name ? name + 1 : p->path },
                                        .selected = (int)i == a->selected };
    }
    struct du_widget *list = du_get(a->ui, UPD_LIST);
    list->items = a->items; list->count = (int)a->count; list->value = a->selected; du_invalidate(a->ui, list->box);
    const struct upd_package *p = a->selected >= 0 && (unsigned)a->selected < a->count ? &a->packages[a->selected] : NULL;
    if (!p) snprintf(a->details, sizeof(a->details), "%s", a->count ? _("Select an update to see its details.") :
                     _("No update packages were found. Copy a CiukiOS update package (.cup) to the Updates folder of Documents, "
                       "insert the disk that holds it and click Check Removable Disks, or click Browse."));
    else if (p->state == UPD_INVALID) snprintf(a->details, sizeof(a->details), _("%.200s is not a valid CiukiOS update package."), p->path);
    else snprintf(a->details, sizeof(a->details),
                  _("Version %s, built %s: %u files (%u from patches, %u removed), %llu KB to copy. Source: %.160s. "
                    "CiukiOS checks the signature and every file before installing it."),
                  p->version, p->created[0] ? p->created : "?", p->files, p->patches, p->removes,
                  (unsigned long long)((p->payload + 1023) / 1024), p->path);
    set_text(a, UPD_DETAILS, a->details);
    int pending = (a->status.flags & CIUKI_UPDATE_FLAG_PENDING) != 0;
    set_disabled(a, UPD_INSTALL, !p || p->state != UPD_READY || pending);
    set_disabled(a, UPD_RESTART, !pending);
    set_disabled(a, UPD_CANCEL_STAGED, !pending);
    set_disabled(a, UPD_CONFIRM, !(a->status.state == CIUKI_UPDATE_STATE_ARMED && (a->status.flags & CIUKI_UPDATE_FLAG_HELD)));
    set_disabled(a, UPD_RESTORE, !(a->status.flags & CIUKI_UPDATE_FLAG_ROLLBACK_SET) || pending);
}
static void classify_all(struct upd_app *a)
{
    for (unsigned i = 0; i < a->count; i++) upd_classify(&a->packages[i], &a->status);
}
void upd_refresh(struct upd_app *a, int removable)
{
    char keep[256] = "";
    if (a->selected >= 0 && (unsigned)a->selected < a->count) snprintf(keep, sizeof(keep), "%s", a->packages[a->selected].path);
    a->status_error = call(a, CIUKI_UPDATE_STATUS, NULL);
    /* Browse-chosen packages stay listed while their file exists; the
     * folders are scanned again (upd_scan skips listed paths). */
    unsigned kept = 0;
    for (unsigned i = 0; i < a->count; i++) {
        struct upd_package p;
        if (upd_read(a->packages[i].path, &p) == -ENOENT) continue;
        a->packages[kept++] = p;
    }
    a->count = kept;
    a->count = upd_scan(UPD_FOLDER, a->packages, a->count, UPD_PACKAGES);
    if (removable && a->host && a->host->removable) {
        char roots[26][32]; unsigned n = a->host->removable(a->host->ctx, roots, 26);
        for (unsigned i = 0; i < n && i < 26; i++) {
            a->count = upd_scan(roots[i], a->packages, a->count, UPD_PACKAGES);
            char sub[48]; snprintf(sub, sizeof(sub), "%s/Updates", roots[i]);
            a->count = upd_scan(sub, a->packages, a->count, UPD_PACKAGES);
        }
    }
    classify_all(a);
    a->selected = -1;
    for (unsigned i = 0; i < a->count; i++) if (keep[0] && !strcmp(a->packages[i].path, keep)) a->selected = (int)i;
    /* Windows Update offers what applies: select the newest ready package. */
    if (a->selected < 0) for (unsigned i = 0; i < a->count; i++) if (a->packages[i].state == UPD_READY) a->selected = (int)i;
    show(a);
}
static void add_path(struct upd_app *a, const char *path)
{
    int at = -1;
    for (unsigned i = 0; i < a->count; i++) if (!strcmp(a->packages[i].path, path)) at = (int)i;
    if (at < 0) {
        if (a->count == UPD_PACKAGES) { info(a, UPD_D_INFO, _("The list is full. Remove packages you do not need from the Updates folder."), DU_DLG_ICON_WARNING); return; }
        at = (int)a->count++;
    }
    (void)upd_read(path, &a->packages[at]);
    upd_classify(&a->packages[at], &a->status);
    a->selected = at; show(a);
    if (a->packages[at].state == UPD_INVALID) info(a, UPD_D_INFO, a->details, DU_DLG_ICON_WARNING);
}
int upd_install(struct upd_app *a)
{
    if (a->selected < 0 || (unsigned)a->selected >= a->count) return -EINVAL;
    const struct upd_package *p = &a->packages[a->selected];
    if (p->state != UPD_READY) return -EINVAL;
    int r = call(a, CIUKI_UPDATE_STAGE, p->path);
    if (r) { info(a, UPD_D_INFO, upd_error_text(r), DU_DLG_ICON_ERROR); return r; }
    (void)call(a, CIUKI_UPDATE_STATUS, NULL); classify_all(a); show(a);
    ask(a, UPD_D_RESTART, _("The update is ready. CiukiOS installs it while restarting and keeps the previous version. Restart now?"));
    return 0;
}
static void simple(struct upd_app *a, uint32_t action, const char *done)
{
    int r = call(a, action, NULL);
    (void)call(a, CIUKI_UPDATE_STATUS, NULL); classify_all(a); show(a);
    if (r) info(a, UPD_D_INFO, upd_error_text(r), DU_DLG_ICON_ERROR);
    else if (action == CIUKI_UPDATE_ROLLBACK) ask(a, UPD_D_RESTART, done);
    else info(a, UPD_D_INFO, done, DU_DLG_ICON_INFO);
}
static void restart(struct upd_app *a)
{
    int r = a->host && a->host->restart ? a->host->restart(a->host->ctx) : -ENOSYS;
    if (r) info(a, UPD_D_INFO, _("CiukiOS could not restart now. Restart from Start > Shut Down to install the update."), DU_DLG_ICON_WARNING);
}
static void browse(struct upd_app *a)
{
    static struct du_file_filter filter[2];
    filter[0] = (struct du_file_filter){ _("CiukiOS update packages (*.cup)"), "*.cup" };
    filter[1] = (struct du_file_filter){ _("All files (*.*)"), "*.*" };
    struct du_file_options o = { .flags = DU_FILE_FILE_MUST_EXIST | DU_FILE_NO_NEW_FOLDER, .title = _("Browse"),
                                 .folder = UPD_FOLDER, .filters = filter, .filter_count = 2,
                                 .lister = a->host ? a->host->lister : NULL, .lister_ctx = a->host ? a->host->ctx : NULL };
    if (du_file_open(a->ui, UPD_D_BROWSE, &o)) { o.folder = "/"; (void)du_file_open(a->ui, UPD_D_BROWSE, &o); }
}
void upd_event(struct du_ui *u, const struct du_event *e, void *user)
{
    struct upd_app *a = user; (void)u;
    if ((e->type == DU_EV_SELECT || e->type == DU_EV_OPEN) && e->id == UPD_LIST) {
        a->selected = e->index >= 0 && (unsigned)e->index < a->count ? e->index : -1; show(a);
        if (e->type == DU_EV_OPEN && a->selected >= 0 && a->packages[a->selected].state == UPD_READY && !du_get(u, UPD_INSTALL)->disabled)
            upd_event(u, &(struct du_event){ .type = DU_EV_ACTIVATE, .id = UPD_INSTALL }, a);
        return;
    }
    if (e->type == DU_EV_DIALOG) {
        if (e->id == UPD_D_BROWSE && !e->index && e->text && e->text[0]) add_path(a, e->text);
        else if (e->id == UPD_D_INSTALL && !e->index) (void)upd_install(a);
        else if (e->id == UPD_D_RESTORE && !e->index)
            simple(a, CIUKI_UPDATE_ROLLBACK, _("The previous version of CiukiOS is restored while restarting. Restart now?"));
        else if (e->id == UPD_D_RESTART && !e->index) restart(a);
        return;
    }
    if (e->type != DU_EV_ACTIVATE) return;
    switch (e->id) {
    case UPD_INSTALL: {
        if (a->selected < 0) break;
        char text[240];
        snprintf(text, sizeof(text), _("Install CiukiOS version %.40s? Save your work first: the update is installed when CiukiOS restarts."),
                 a->packages[a->selected].version);
        ask(a, UPD_D_INSTALL, text); break;
    }
    case UPD_BROWSE: browse(a); break;
    case UPD_SCAN: upd_refresh(a, 1); break;
    case UPD_RESTART: restart(a); break;
    case UPD_CONFIRM: simple(a, CIUKI_UPDATE_CONFIRM, _("The new version is confirmed. The previous version stays available from the Startup menu.")); break;
    case UPD_CANCEL_STAGED: simple(a, CIUKI_UPDATE_CANCEL, _("The update was cancelled. Nothing changes at the next restart.")); break;
    case UPD_RESTORE: ask(a, UPD_D_RESTORE, _("Restore the previous version of CiukiOS? The files of the last update are replaced by the saved ones.")); break;
    case UPD_CLOSE: a->closing = 1; break;
    default: break;
    }
}
void upd_paint(struct du_ui *u, void *user)
{
    (void)user;
    static const int ids[2] = { UPD_STATUS, UPD_DETAILS };
    for (unsigned i = 0; i < 2; i++) {
        struct du_widget *w = du_get(u, ids[i]);
        if (!w || w->hidden) continue;
        du_fill(&u->canvas, w->box, DU_FACE); du_text_wrap(&u->canvas, w->box, w->text, DU_INK);
    }
}
/* Buttons in a row, widened to their translated labels. */
static int button(struct du_ui *u, int id, int x, int y, int w, const char *text)
{
    int need = du_label_width(text) + 16; if (need > w) w = need;
    du_add(u, DU_BUTTON, id, (struct du_rect){ x, y, w, 26 }, text);
    return x + w + 8;
}
void upd_attach(struct upd_app *a, struct du_ui *u, const struct upd_host *host)
{
    memset(a, 0, sizeof(*a)); a->ui = u; a->host = host; a->selected = -1;
    du_add(u, DU_LABEL, UPD_HEADING, (struct du_rect){ 16, 10, 508, 20 }, _("CiukiOS Update keeps this computer up to date with signed CiukiOS packages."));
    du_add(u, DU_CANVAS, UPD_STATUS, (struct du_rect){ 16, 34, 508, 54 }, "")->no_tabstop=1;
    du_add(u, DU_LABEL, UPD_LIST_LABEL, (struct du_rect){ 16, 94, 508, 18 }, _("&Available updates:"));
    struct du_widget *list = du_add(u, DU_LISTVIEW, UPD_LIST, (struct du_rect){ 16, 114, 508, 140 }, "");
    list->view = DU_DETAILS; list->inactive_selection = 1; list->column_count = 3;
    list->columns[0] = (struct du_column){ _("Version"), 170, 0 };
    list->columns[1] = (struct du_column){ _("Status"), 190, 0 };
    list->columns[2] = (struct du_column){ _("Package"), 140, 0 };
    du_add(u, DU_CANVAS, UPD_DETAILS, (struct du_rect){ 16, 260, 508, 58 }, "")->no_tabstop=1;
    int x = button(u, UPD_INSTALL, 16, 326, 100, _("&Install..."));
    x = button(u, UPD_BROWSE, x, 326, 100, _("&Browse..."));
    (void)button(u, UPD_SCAN, x, 326, 170, _("Check Removable &Disks"));
    x = button(u, UPD_RESTART, 16, 362, 100, _("Restart &Now"));
    x = button(u, UPD_CONFIRM, x, 362, 100, _("Con&firm"));
    x = button(u, UPD_CANCEL_STAGED, x, 362, 110, _("&Cancel Update"));
    (void)button(u, UPD_RESTORE, 16, 398, 150, _("&Restore Previous Version"));
    du_add(u, DU_BUTTON, UPD_CLOSE, (struct du_rect){ 444, 398, 80, 26 }, _("Close"));
    u->event = upd_event; u->user = a; u->paint = upd_paint;
    upd_refresh(a, 0);
    du_focus(u, UPD_LIST);
}
