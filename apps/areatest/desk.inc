/* fx-t23verify: the desktop shell itself driven by keys (kind desk), included by
 * areatest_main.c after ui.inc (its catalogue lookup ui_translate).
 *
 * desk.newfile (recipe newfile, owner's trial upd12o): New > Text file on the
 * desktop, as a user reaches it from the keyboard (the desktop takes the
 * focus, nothing selected, Shift+F10: AREATEST DESKTOP action 1, then the
 * access keys of "&New" and "&Text file" in the session's language). The
 * inline name editor must open on the file New made (AREATEST DESKTOP action
 * 0: the item's name; the desktop also writes "[desktop] label-edit begin"),
 * the typed name with two Backspace corrections (AT_DESK_NEWFILE_TYPING) must
 * be the editor's text, and after Enter the file must carry the corrected
 * name (AT_DESK_NEWFILE_NAME plus the created file's extension) and the
 * created name must be gone. The file is then deleted for good (unlink: it
 * is the check's own and does not go through this user's Recycle Bin).
 * Design: docs/design/area-selftest.md section 11.
 * SPDX-License-Identifier: MIT */

#define DESK_STEP_MS 10000u
struct desk_view { uint32_t flags; char folder[DESK_AT_PAYLOAD_MAX + 1], name[DESK_AT_PAYLOAD_MAX + 1], edit[DESK_AT_PAYLOAD_MAX + 1]; };
static int desk_view(struct app *a, struct desk_view *v)
{
    int r = at_call(a, DESK_AT_DESKTOP, 0, 0, 0, 2000);
    if (r) return r;
    if (a->payload_n < 7) return -EPROTO;
    const unsigned char *p = (const unsigned char *)a->payload;
    v->flags = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
    char *out[3] = {v->folder, v->name, v->edit};
    unsigned at = 4;
    for (unsigned k = 0; k < 3; k++) {
        size_t len = at < a->payload_n ? strnlen(a->payload + at, a->payload_n - at) : 0;
        memcpy(out[k], a->payload + at, len); out[k][len] = 0;
        at += (unsigned)len + 1;
    }
    return 0;
}
/* The folder's names, '\n'-separated with a leading '\n' (membership: "\n<name>\n"). */
static size_t desk_names(const char *folder, char *out, size_t cap)
{
    size_t at = 0;
    out[0] = 0;
    DIR *d = opendir(folder);
    if (!d) return 0;
    if (cap > 1) { out[at++] = '\n'; out[at] = 0; }
    for (struct dirent *e; (e = readdir(d));) {
        size_t n = strlen(e->d_name);
        if (at + n + 2 >= cap) break;
        memcpy(out + at, e->d_name, n); at += n; out[at++] = '\n'; out[at] = 0;
    }
    closedir(d);
    return at;
}
static int desk_listed(const char *names, const char *name)
{
    char probe[DESK_AT_PAYLOAD_MAX + 3];
    snprintf(probe, sizeof(probe), "\n%s\n", name);
    return strstr(names, probe) != NULL;
}
static int desk_press_label(struct app *a, struct at_check *c, const char *spec, unsigned *keys)
{
    const char *label = ui_translate(spec);
    int code = at_char_code((int)at_label_mnemonic(label));
    if (code < 0) { at_figure(c->figures, sizeof(c->figures), "label", label); return -EINVAL; }
    char chord[8]; snprintf(chord, sizeof(chord), "%d", code);
    int e = send_chords(a, chord, keys);
    sleep_ms(a, 400);
    return e;
}
static unsigned check_desk_newfile(struct app *a, struct at_check *c)
{
    unsigned status = AT_PASS, keys = 0;
    static struct desk_view v;
    static char before[32768];
    char path[400], expected[96], decimal[AT_TEXT_MAX], typed[64];
    int e = desk_view(a, &v);
    if (e == -EINVAL) { at_set_reason(c, "desktop_without_request"); return AT_SKIP; }   /* a desktop older than fx-t23verify */
    if (e) { fail(c, &status, "desktop_state_refused", e); return status; }
    if (!v.folder[0]) { at_set_reason(c, "no_desktop_folder"); return AT_SKIP; }
    if (v.flags & DESK_AT_DESKTOP_EDITING) { fail(c, &status, "editor_already_open", 0); return status; }
    if (at_desk_typed(AT_DESK_NEWFILE_TYPING, typed, sizeof(typed)) < 0 || at_key_chords(AT_DESK_NEWFILE_TYPING, decimal, sizeof(decimal)) < 0) {
        fail(c, &status, "bad_typing", 0); return status;
    }
    /* the check's own name: a leftover of an interrupted run is removed first */
    static const char *const extensions[] = {".txt", ""};
    for (unsigned k = 0; k < 2; k++) { snprintf(path, sizeof(path), "%s/%s%s", v.folder, typed, extensions[k]); (void)unlink(path); }
    desk_names(v.folder, before, sizeof(before));
    e = at_call(a, DESK_AT_DESKTOP, 1, 0, 0, 2000);
    if (e) { fail(c, &status, "desktop_menu_refused", e); return status; }
    sleep_ms(a, 400);
    e = desk_press_label(a, c, "desktop|menu:desktop|&New", &keys);
    if (!e) e = desk_press_label(a, c, "desktop|menu:new|&Text file", &keys);
    if (e) { fail(c, &status, "menu_keys_refused", e); goto cleanup; }
    /* the editor opens once the desktop's worker made the file */
    uint64_t t = du_now();
    for (e = -ETIMEDOUT; elapsed_ms(t) < DESK_STEP_MS && !a->closed; sleep_ms(a, 100))
        if (!desk_view(a, &v) && (v.flags & DESK_AT_DESKTOP_EDITING)) { e = 0; break; }
    if (e) { fail(c, &status, "no_editor", 0); goto cleanup; }
    at_figure_u(c->figures, sizeof(c->figures), "editor_ms", elapsed_ms(t));
    at_figure(c->figures, sizeof(c->figures), "edit_on", v.name);
    snprintf(path, sizeof(path), "%s/%s", v.folder, v.name);
    struct stat st;
    if (desk_listed(before, v.name) || stat(path, &st)) { fail(c, &status, "editor_not_on_new_file", 0); goto cleanup; }
    char created[DESK_AT_PAYLOAD_MAX + 1];
    snprintf(created, sizeof(created), "%s", v.name);
    const char *dot = strrchr(created, '.');
    snprintf(expected, sizeof(expected), "%s%s", typed, dot ? dot : "");
    sleep_ms(a, 300);
    e = send_chords(a, decimal, &keys);
    sleep_ms(a, 400);
    if (!e) e = desk_view(a, &v);
    if (e) { fail(c, &status, "typing_refused", e); goto cleanup; }
    at_figure(c->figures, sizeof(c->figures), "typed", v.edit);
    if (!(v.flags & DESK_AT_DESKTOP_EDITING) || strcmp(v.edit, expected)) { fail(c, &status, "typed_text_wrong", 0); goto cleanup; }
    e = send_chords(a, "28", &keys);   /* Enter commits (desk_folder_rename_commit) */
    if (e) { fail(c, &status, "enter_refused", e); goto cleanup; }
    char renamed[400];
    snprintf(renamed, sizeof(renamed), "%s/%s", v.folder, expected);
    t = du_now();
    for (e = -ETIMEDOUT; elapsed_ms(t) < DESK_STEP_MS && !a->closed; sleep_ms(a, 100))
        if (!stat(renamed, &st) && stat(path, &st) && errno == ENOENT) { e = 0; break; }
    if (e) { fail(c, &status, "rename_not_applied", 0); goto cleanup; }
    at_figure_u(c->figures, sizeof(c->figures), "rename_ms", elapsed_ms(t));
    at_figure(c->figures, sizeof(c->figures), "name", expected);
    if (!desk_view(a, &v) && (v.flags & DESK_AT_DESKTOP_EDITING)) fail(c, &status, "editor_still_open", 0);
    (void)take_shot(a, c, "desktop", NULL);
    e = unlink(renamed) ? -errno : 0;
    at_figure(c->figures, sizeof(c->figures), "deleted", e ? "failed" : "1");
    if (e && status == AT_PASS) fail(c, &status, "delete_failed", e);
    at_figure_u(c->figures, sizeof(c->figures), "keys", keys);
    return status;
cleanup:
    /* back out as a user does (a menu or the editor), then remove what the check made */
    (void)send_chords(a, "1", &keys); (void)send_chords(a, "1", &keys);
    sleep_ms(a, 500);
    if (v.name[0] && !strchr(v.name, '/') && strcmp(v.name, ".") && strcmp(v.name, "..") && !desk_listed(before, v.name)) {
        snprintf(path, sizeof(path), "%s/%s", v.folder, v.name);
        (void)unlink(path);
    }
    snprintf(path, sizeof(path), "%s/%s.txt", v.folder, typed); (void)unlink(path);
    at_figure_u(c->figures, sizeof(c->figures), "keys", keys);
    return status;
}
static unsigned check_desk(struct app *a, struct at_check *c, uint64_t t0)
{
    (void)t0;
    switch (at_desk_recipe(c->arg)) {
    case AT_DESK_NEWFILE: return check_desk_newfile(a, c);
    default: at_set_reason(c, "unknown_recipe"); return AT_FAIL;
    }
}
