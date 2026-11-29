/* PC Card (PCMCIA) Properties, Socket Status (docs/design/pccard-cardbus.md 8).
 * Windows 98's PC Card applet: the sockets and their cards, Stop before a card
 * is removed (RK wrkc15_7.htm: "You can click the PC Card icon on the taskbar
 * to remove the card"; the applet's Stop is the same request, call 107).
 * The status follows the kernel's generation once a second while open.
 * SPDX-License-Identifier: MIT */
enum { PC_LIST = 9300, PC_STOP, PC_REFRESH, PC_STATUS, PC_INTRO };
/* One row per socket, as Windows 98's Socket Status lists each card once:
 * its product string (the first function's CIS VERS_1 or the CardBus IDs),
 * Working when a function is configured, else the driver state. */
static void pccard_rows(struct cp_app *a)
{
    unsigned n = 0;
    const struct ciuki_pccard_info *info = &a->pccard.info;
    for (unsigned s = 0; a->pccard_ok && s < info->socket_count && s < CIUKI_PCCARD_SOCKETS && n < CP_PCCARD_ROWS; s++, n++) {
        const struct ciuki_pccard_socket *k = &info->sockets[s];
        const struct ciuki_pccard_function *fn = k->function_count ? &k->functions[0] : NULL;
        bool working = false, bound = false;
        for (unsigned f = 0; f < k->function_count && f < CIUKI_PCCARD_FUNCTIONS; f++) {
            working |= (k->functions[f].flags & CIUKI_PCCARD_FN_CONFIGURED) != 0;
            bound |= (k->functions[f].flags & CIUKI_PCCARD_FN_BOUND) != 0;
        }
        snprintf(a->pccard_cells[n][0], sizeof(a->pccard_cells[n][0]), _("Socket %u"), k->number + 1);
        if (fn) snprintf(a->pccard_cells[n][1], sizeof(a->pccard_cells[n][1]), "%s", fn->product);
        else snprintf(a->pccard_cells[n][1], sizeof(a->pccard_cells[n][1]), "%s",
                      k->flags & CIUKI_PCCARD_STOPPED ? _("(Stopped: you may remove the card)") : _("(Empty)"));
        const char *state = !fn ? (k->flags & CIUKI_PCCARD_STOPPED ? _("Stopped") : "") :
                            working ? _("Working") : bound ? _("Driver loaded") : _("No driver");
        snprintf(a->pccard_cells[n][2], sizeof(a->pccard_cells[n][2]), "%s", state);
        memset(&a->pccard_items[n], 0, sizeof(a->pccard_items[n]));
        for (unsigned c = 0; c < 3; c++) a->pccard_items[n].text[c] = a->pccard_cells[n][c];
        a->pccard_items[n].selected = (int)n == a->pccard_row;
        a->pccard_row_socket[n] = k->number;
    }
    a->pccard_rows = n;
    if (a->pccard_row >= (int)n) a->pccard_row = n ? 0 : -1;
}
static void pccard_refresh(struct cp_app *a)
{
    memset(&a->pccard, 0, sizeof(a->pccard));
    a->pccard.version = CIUKI_PCCARD_VERSION; a->pccard.size = sizeof(a->pccard); a->pccard.operation = CIUKI_PCCARD_QUERY;
    a->pccard_ok = a->host.pccard && !a->host.pccard(a->host.ctx, &a->pccard);
    pccard_rows(a);
}
static void pccard_status(struct cp_app *a)
{
    const char *s = !a->pccard_ok ? _("PC Card status is unavailable.") :
                    !a->pccard.info.socket_count ? _("This computer has no PC Card sockets.") : "";
    if (a->pccard_ok) for (unsigned i = 0; i < a->pccard.info.socket_count; i++)
        if (a->pccard.info.sockets[i].flags & CIUKI_PCCARD_SURPRISE) s = _("A PC Card was removed before it was stopped.");
    text(a, PC_STATUS, s);
}
static void pccard_build(struct cp_app *a)
{
    pccard_refresh(a);
    add(a, DU_LABEL, PC_INTRO, 24, 50, 504, 36, _("To remove a PC Card, select it in the list and click Stop."));
    struct du_widget *w = add(a, DU_LISTVIEW, PC_LIST, 24, 92, 504, 180, "");
    w->items = a->pccard_items; w->count = a->pccard_rows; w->view = DU_DETAILS; w->inactive_selection = 1;
    w->column_count = 3; w->active = a->pccard_row < 0 ? 0 : a->pccard_row;
    w->columns[0] = (struct du_column){_("Socket"), 90, 0};
    w->columns[1] = (struct du_column){_("PC Card"), 290, 0};
    w->columns[2] = (struct du_column){_("Status"), 110, 0};
    add(a, DU_BUTTON, PC_STOP, 24, 284, 110, 24, _("Stop"))->disabled = !a->pccard_rows;
    add(a, DU_BUTTON, PC_REFRESH, 146, 284, 110, 24, _("Refresh"));
    add(a, DU_LABEL, PC_STATUS, 24, 320, 504, 40, "");
    a->pccard_generation = a->pccard.info.generation;
    pccard_status(a);
}
static void pccard_stop(struct cp_app *a)
{
    if (a->pccard_row < 0 || a->pccard_row >= (int)a->pccard_rows) { text(a, PC_STATUS, _("Select a PC Card first.")); return; }
    unsigned socket = a->pccard_row_socket[a->pccard_row];
    memset(&a->pccard, 0, sizeof(a->pccard));
    a->pccard.version = CIUKI_PCCARD_VERSION; a->pccard.size = sizeof(a->pccard);
    a->pccard.operation = CIUKI_PCCARD_STOP; a->pccard.socket = socket;
    int e = a->host.pccard ? a->host.pccard(a->host.ctx, &a->pccard) : -ENODEV;
    int r = e ? e : a->pccard.result;
    a->pccard_ok = !e;
    build(a);
    text(a, PC_STATUS, !r ? _("You may safely remove this device.") :
         r == -EALREADY ? _("This card is already stopped. You may remove it.") :
         r == -ENODEV ? _("There is no card in this socket.") :
         r == -EACCES || r == -EPERM ? _("Only the logged-on user or an administrator can stop a PC Card.") :
         r == -ETIMEDOUT ? _("The card did not stop in time. Close the programs that use it and try again.") :
         _("The card could not be stopped."));
}
static void pccard_event(struct cp_app *a, const struct du_event *e)
{
    if (e->id == PC_LIST && e->type == DU_EV_SELECT && e->index >= 0 && e->index < (int)a->pccard_rows) {
        a->pccard_row = e->index;
        for (unsigned i = 0; i < a->pccard_rows; i++) a->pccard_items[i].selected = (int)i == e->index;
        return;
    }
    if (e->type != DU_EV_ACTIVATE) return;
    if (e->id == PC_STOP) pccard_stop(a);
    else if (e->id == PC_REFRESH) build(a);
}
/* Once a second while the page is open: a card inserted, removed or
 * stopped elsewhere (the tray) rebuilds the list. */
static void pccard_tick(struct cp_app *a)
{
    if (!a->host.pccard) return;
    memset(&a->pccard, 0, sizeof(a->pccard));
    a->pccard.version = CIUKI_PCCARD_VERSION; a->pccard.size = sizeof(a->pccard); a->pccard.operation = CIUKI_PCCARD_QUERY;
    if (a->host.pccard(a->host.ctx, &a->pccard)) return;
    if (a->pccard.info.generation != a->pccard_generation) build(a);
}
