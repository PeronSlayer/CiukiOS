/* PC Card (PCMCIA) Properties (docs/design/pccard-cardbus.md 8).
 * Windows 98's two-tab PC Card applet.
 * Socket Status: the sockets and their cards, Stop before a card is removed
 * (RK wrkc15_7.htm: "You can click the PC Card icon on the taskbar to remove
 * the card"; the applet's Stop is the same request, call 107), "Show control
 * on taskbar" and "Display warning if card is removed before it is stopped".
 * The status follows the kernel's generation once a second while open.
 * Global Settings: "Card services shared memory" (RK wrkc24_4.htm, "To change
 * the memory window for a PC Card device": Automatic selection off, a Start
 * address, restart) and "Disable PC card sound effects".
 * The three check boxes are the user's own (desktop.cfg, pccard_prefs.h; the
 * shell follows them at once); the memory window is the machine's (SYSTEM
 * SETTING 13, pccard.cfg, administrators, read at the next start).
 * SPDX-License-Identifier: MIT */
enum { PC_LIST = 9300, PC_STOP, PC_REFRESH, PC_STATUS, PC_INTRO,
       /* round 2, appended */
       PC_TRAY, PC_WARNING, PC_SOUNDS, PC_GROUP, PC_AUTO, PC_START, PC_END, PC_LENGTH,
       PC_START_LABEL, PC_END_LABEL, PC_LENGTH_LABEL, PC_APPLY, PC_NOTE, PC_HINT };
static int secure_pref_save(struct cp_app *a, const char *key, int value);
/* ---- Global Settings ------------------------------------------------------ */
static void pccard_hex(char *out, size_t size, uint32_t value) { snprintf(out, size, "%08X", (unsigned)value); }
/* Windows 98 shows the addresses as bare hexadecimal; "0x" is accepted too. */
static int pccard_parse_hex(const char *text, uint32_t *out)
{
    while (*text == ' ') text++;
    if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) text += 2;
    size_t n = strlen(text);
    while (n && text[n - 1] == ' ') n--;
    return n && n <= 8 && system_uint(text, n, 16, out);
}
static void pccard_window_fields(struct cp_app *a, uint32_t start, uint32_t end)
{
    for (unsigned i = 0; i < 3; i++) a->pccard_field[i][0] = 0;
    if (end > start) {
        pccard_hex(a->pccard_field[0], sizeof(a->pccard_field[0]), start);
        pccard_hex(a->pccard_field[1], sizeof(a->pccard_field[1]), end);
        pccard_hex(a->pccard_field[2], sizeof(a->pccard_field[2]), end - start + 1);
    }
    memcpy(a->pccard_shown, a->pccard_field, sizeof(a->pccard_shown));
}
/* On opening the page: the user's three options and the saved window
 * (pccard.cfg may already hold a choice that waits for the restart). */
static void pccard_load(struct cp_app *a)
{
    static struct ciuki_settings now;
    if (load(a, &now)) now = a->cfg;
    a->pccard_prefs = desk_pccard_prefs(now.extra);
    const struct ciuki_pccard_info *info = &a->pccard.info;
    int manual = a->pccard_ok && (info->flags & CIUKI_PCCARD_INFO_MEMORY_MANUAL);
    uint32_t start = a->pccard_ok ? info->memory_start : 0, end = a->pccard_ok ? info->memory_end : 0;
    a->pccard_auto = !manual; a->pccard_pending = 0;
    char text[160]; int n = a->host.pccard_config ? a->host.pccard_config(a->host.ctx, text, sizeof(text)) : -ENOENT;
    struct system_pccard saved;
    if (n >= 0 && system_pccard_parse(text, (size_t)n, &saved)) {
        a->pccard_pending = saved.manual != (manual != 0) || (saved.manual && (saved.start != start || saved.end != end));
        a->pccard_auto = !saved.manual;
        if (saved.manual) { start = saved.start; end = saved.end; }
    }
    pccard_window_fields(a, start, end);
    snprintf(a->pccard_note, sizeof(a->pccard_note), "%s", a->pccard_pending ? _("The saved setting takes effect when the computer restarts.") : "");
    a->pccard_loaded = 1;
}
static void pccard_capture(struct cp_app *a)
{
    static const int ids[3] = {PC_START, PC_END, PC_LENGTH};
    for (unsigned i = 0; i < 3; i++) {
        struct du_widget *w = du_get(a->ui, ids[i]);
        if (w) snprintf(a->pccard_field[i], sizeof(a->pccard_field[i]), "%s", w->text);
    }
}
static void pccard_global_build(struct cp_app *a)
{
    int locked = a->machine_locked || !a->host.pccard_setting, fields = locked || a->pccard_auto;
    add(a, DU_GROUP, PC_GROUP, 16, 44, CP_WIDTH - 32, 176, _("Card services shared memory"));
    struct du_widget *w = add(a, DU_CHECKBOX, PC_AUTO, 32, 66, 300, 22, _("&Automatic selection"));
    w->value = a->pccard_auto; w->disabled = (uint8_t)locked;
    static const char *const labels[3] = {N_("&Start:"), N_("&End:"), N_("&Length:")};
    for (int i = 0; i < 3; i++) {
        add(a, DU_LABEL, PC_START_LABEL + i, 32, 100 + i * 30, 100, 16, _(labels[i]));   /* never disabled: a disabled label shows its '&' */
        add(a, DU_EDIT, PC_START + i, 136, 96 + i * 30, 110, 22, a->pccard_field[i])->disabled = (uint8_t)fields;
    }
    add(a, DU_LABEL, PC_HINT, 262, 96, CP_WIDTH - 294, 84,
        a->machine_locked ? _("You must be an administrator to change these settings.") :
        _("Addresses are hexadecimal. Change the Start address only if a PC Card is not recognized; the new setting takes effect after a restart."));
    add(a, DU_BUTTON, PC_APPLY, 32, 186, 110, 24, _("Apply"))->disabled = (uint8_t)locked;
    add(a, DU_LABEL, PC_NOTE, 16, 228, CP_WIDTH - 32, 34, a->pccard_note);
    w = add(a, DU_CHECKBOX, PC_SOUNDS, 24, 270, 500, 22, _("&Disable PC card sound effects")); w->value = !a->pccard_prefs.sounds;
}
static void pccard_note(struct cp_app *a, const char *s)
{ snprintf(a->pccard_note, sizeof(a->pccard_note), "%s", s); text(a, PC_NOTE, a->pccard_note); }
/* Apply: SYSTEM SETTING 13, "memory=auto" or "memory=0xSTART-0xEND". An
 * edited Length moves End unless End was edited too. */
static void pccard_apply(struct cp_app *a)
{
    pccard_capture(a);
    char line[48]; int n;
    if (a->pccard_auto) n = snprintf(line, sizeof(line), "memory=auto\n");
    else {
        uint32_t start = 0, end = 0, length = 0;
        int ok = pccard_parse_hex(a->pccard_field[0], &start);
        int end_edited = strcmp(a->pccard_field[1], a->pccard_shown[1]) != 0, length_edited = strcmp(a->pccard_field[2], a->pccard_shown[2]) != 0;
        if (ok && length_edited && !end_edited) {
            ok = pccard_parse_hex(a->pccard_field[2], &length) && length && length - 1 <= UINT32_MAX - start;
            if (ok) end = start + (length - 1);
        } else ok = ok && pccard_parse_hex(a->pccard_field[1], &end);
        if (!ok || !system_pccard_window_valid(start, end)) {
            pccard_note(a, _("Enter Start and End as hexadecimal addresses on 4 KB boundaries, at or above 000C0000 (for example 000D0000 and 000DFFFF)."));
            return;
        }
        pccard_window_fields(a, start, end);
        n = snprintf(line, sizeof(line), "memory=0x%08x-0x%08x\n", (unsigned)start, (unsigned)end);
    }
    int e = a->host.pccard_setting ? a->host.pccard_setting(a->host.ctx, line, (size_t)n) : -ENOSYS;
    if (!e) a->pccard_pending = 1;
    snprintf(a->pccard_note, sizeof(a->pccard_note), "%s",
             !e ? _("Settings saved. Restart the computer for the changes to take effect.") :
             e == -EPERM || e == -EACCES ? _("You must be an administrator to change these settings.") :
             _("The setting could not be saved."));
    build(a);
}
/* ---- Socket Status -------------------------------------------------------- */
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
                            working ? C_("PC Card status", "Working") : bound ? _("Driver loaded") : _("No driver");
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
    a->pccard_generation = a->pccard.info.generation;
    if (!a->pccard_loaded) pccard_load(a);
    if (a->pccard_tab == 1) { pccard_global_build(a); return; }
    add(a, DU_LABEL, PC_INTRO, 24, 44, 504, 20, _("To remove a PC Card, select it in the list and click Stop."));
    struct du_widget *w = add(a, DU_LISTVIEW, PC_LIST, 24, 68, 504, 156, "");
    w->items = a->pccard_items; w->count = a->pccard_rows; w->view = DU_DETAILS; w->inactive_selection = 1;
    w->column_count = 3; w->active = a->pccard_row < 0 ? 0 : a->pccard_row;
    w->columns[0] = (struct du_column){_("Socket"), 90, 0};
    w->columns[1] = (struct du_column){_("PC Card"), 290, 0};
    w->columns[2] = (struct du_column){_("Status"), 110, 0};
    add(a, DU_BUTTON, PC_STOP, 24, 232, 110, 24, _("Stop"))->disabled = !a->pccard_rows;
    add(a, DU_BUTTON, PC_REFRESH, 146, 232, 110, 24, _("Refresh"));
    add(a, DU_LABEL, PC_STATUS, 24, 264, 504, 34, "");
    w = add(a, DU_CHECKBOX, PC_TRAY, 24, 304, 500, 22, _("Show &control on taskbar")); w->value = a->pccard_prefs.tray;
    w = add(a, DU_CHECKBOX, PC_WARNING, 24, 328, 500, 22, _("&Display warning if card is removed before it is stopped")); w->value = a->pccard_prefs.warning;
    pccard_status(a);
}
/* One of the user's three options: saved into his desktop.cfg at once; the
 * desktop reloads it (DESK_SETTINGS_RELOAD) and the tray follows. */
static void pccard_pref(struct cp_app *a, int *field, const char *key, int value)
{
    if (secure_pref_save(a, key, value)) {
        const char *failed = _("The setting could not be saved.");
        if (a->pccard_tab == 1) snprintf(a->pccard_note, sizeof(a->pccard_note), "%s", failed);
        else pccard_capture(a);
        build(a);
        if (a->pccard_tab == 0) text(a, PC_STATUS, failed);
        return;
    }
    *field = value;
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
    if (e->type == DU_EV_CHANGE) {
        if (e->id == PC_TRAY) pccard_pref(a, &a->pccard_prefs.tray, DESK_PCCARD_TRAY, e->index != 0);
        else if (e->id == PC_WARNING) pccard_pref(a, &a->pccard_prefs.warning, DESK_PCCARD_WARNING, e->index != 0);
        else if (e->id == PC_SOUNDS) { pccard_capture(a); pccard_pref(a, &a->pccard_prefs.sounds, DESK_PCCARD_SOUNDS, e->index == 0); }
        else if (e->id == PC_AUTO && !a->machine_locked) { pccard_capture(a); a->pccard_auto = e->index != 0; build(a); }
        return;
    }
    if (e->type != DU_EV_ACTIVATE) return;
    if (e->id == PC_APPLY) { if (!a->machine_locked) pccard_apply(a); }
    else if (e->id == PC_STOP) pccard_stop(a);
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
    if (a->pccard.info.generation == a->pccard_generation) return;
    /* Global Settings shows no card: the user's edits stay as they are. */
    if (a->pccard_tab == 1) a->pccard_generation = a->pccard.info.generation;
    else build(a);
}
