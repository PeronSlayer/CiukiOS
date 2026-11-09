/* SPDX-License-Identifier: MIT
 * fx-notify section 7: Control Panel > Notifications
 * (docs/design/notifications.md). Show notifications, notification sounds,
 * do not disturb over full-screen programs and the applications whose
 * notifications are hidden (added by the notification's right-click "Don't
 * show notifications from <app>", removed here). Each change merges only
 * these keys into desktop.cfg (changed(), the shared settings path) and asks
 * the desktop to reload, which applies it at once; nothing is written when
 * nothing changed. Private to app.c. */
enum { C_NF_SHOW = 8960, C_NF_SOUNDS, C_NF_DND, C_NF_LIST, C_NF_UNMUTE, C_NF_LABEL, C_NF_LIST_LABEL, C_NF_HINT };

static unsigned nf_count(const struct ciuki_settings *s)
{
    unsigned n = 0;
    for (unsigned k = 0; k < CFG_NOTIFY_MUTES; k++) n += s->notify_mute[k][0] != 0;
    return n;
}
/* Mutes are kept packed at the front (the desktop's right-click fills the first free slot). */
static void nf_pack(struct ciuki_settings *s)
{
    unsigned n = 0;
    for (unsigned k = 0; k < CFG_NOTIFY_MUTES; k++) if (s->notify_mute[k][0]) {
        if (n != k) memcpy(s->notify_mute[n], s->notify_mute[k], sizeof(s->notify_mute[n]));
        n++;
    }
    for (; n < CFG_NOTIFY_MUTES; n++) memset(s->notify_mute[n], 0, sizeof(s->notify_mute[n]));
}
static void nf_merge(const struct cp_app *a, struct ciuki_settings *now)
{
    now->notify_off = a->cfg.notify_off; now->notify_silent = a->cfg.notify_silent;
    now->notify_fullscreen = a->cfg.notify_fullscreen;
    memcpy(now->notify_mute, a->cfg.notify_mute, sizeof(now->notify_mute));
}
static void nf_sync(struct cp_app *a)
{
    struct du_widget *w;
    nf_pack(&a->cfg);
    unsigned count = nf_count(&a->cfg);
    if (a->nf_selected >= count) a->nf_selected = count ? count - 1 : 0;
    for (unsigned k = 0; k < count; k++)
        a->nf_items[k] = (struct du_item){.text = {a->cfg.notify_mute[k]}, .selected = k == a->nf_selected};
    if ((w = du_get(a->ui, C_NF_SHOW))) w->value = !a->cfg.notify_off;
    if ((w = du_get(a->ui, C_NF_SOUNDS))) { w->value = !a->cfg.notify_silent; w->disabled = a->cfg.notify_off; }
    if ((w = du_get(a->ui, C_NF_DND))) { w->value = !a->cfg.notify_fullscreen; w->disabled = a->cfg.notify_off; }
    if ((w = du_get(a->ui, C_NF_LIST))) { w->items = a->nf_items; w->count = count; w->active = a->nf_selected; }
    if ((w = du_get(a->ui, C_NF_UNMUTE))) w->disabled = !count;
}
static void nf_build(struct cp_app *a)
{
    add(a, DU_LABEL, C_NF_LABEL, 24, 44, CP_WIDTH - 48, 18, _("Notifications appear below the top bar and stay in the notification history."));
    add(a, DU_CHECKBOX, C_NF_SHOW, 24, 70, CP_WIDTH - 48, 24, _("Show notifications"));
    add(a, DU_CHECKBOX, C_NF_SOUNDS, 24, 102, CP_WIDTH - 48, 24, _("Play a sound for warnings and errors"));
    add(a, DU_CHECKBOX, C_NF_DND, 24, 134, CP_WIDTH - 48, 24, _("Do not disturb while a program runs full screen"));
    add(a, DU_LABEL, C_NF_LIST_LABEL, 24, 172, CP_WIDTH - 48, 18, _("Applications whose notifications are not shown:"));
    struct du_widget *w = add(a, DU_LISTVIEW, C_NF_LIST, 24, 194, CP_WIDTH - 48, 110, "");
    list_style(w, _("Application"));
    add(a, DU_BUTTON, C_NF_UNMUTE, 24, 312, 140, 24, _("Show again"));
    add(a, DU_LABEL, C_NF_HINT, 24, 346, CP_WIDTH - 48, 18, _("Right-click a notification to hide those of its application."));
    nf_sync(a);
}
static int nf_event(struct cp_app *a, const struct du_event *e)
{
    if (a->page != CP_NOTIFICATIONS || e->id < C_NF_SHOW || e->id > C_NF_UNMUTE) return 0;
    int toggle = e->type == DU_EV_CHANGE || e->type == DU_EV_ACTIVATE, save = 0;
    switch (e->id) {
    case C_NF_SHOW: if (toggle) { a->cfg.notify_off = !a->cfg.notify_off; save = 1; } break;
    case C_NF_SOUNDS: if (toggle) { a->cfg.notify_silent = !a->cfg.notify_silent; save = 1; } break;
    case C_NF_DND: if (toggle) { a->cfg.notify_fullscreen = !a->cfg.notify_fullscreen; save = 1; } break;
    case C_NF_LIST:
        if ((e->type == DU_EV_SELECT || e->type == DU_EV_CHANGE) && e->index >= 0 && (unsigned)e->index < nf_count(&a->cfg))
            a->nf_selected = (unsigned)e->index;
        break;
    case C_NF_UNMUTE:
        if (e->type == DU_EV_ACTIVATE && a->nf_selected < nf_count(&a->cfg)) {
            memset(a->cfg.notify_mute[a->nf_selected], 0, sizeof(a->cfg.notify_mute[0]));
            nf_pack(&a->cfg); save = 1;
        }
        break;
    default: break;
    }
    if (save) changed(a);
    nf_sync(a);
    du_invalidate_widget(a->ui, C_NF_LIST);
    for (int id = C_NF_SHOW; id <= C_NF_UNMUTE; id++) du_invalidate_widget(a->ui, id);
    return 1;
}
