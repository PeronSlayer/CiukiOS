/* fx-rtfm: scripted user sessions (kind ui), included by areatest_main.c.
 * A ui check runs the steps= of its manifest line (model.h at_ui_parse) in
 * AT_SCRATCH_DIR: the folder is created empty before the first step and
 * removed after the last, whatever the verdict, so the check never touches a
 * file it did not create. Input reaches the program as the user's does:
 * keys through the desktop's input entry, to the focused window; a menu or
 * dialog control by its access key, looked up in the program's own message
 * catalogue (the UI language of the session), so a script works in English
 * and Italian alike. Results are read back from the file system (the effect
 * of the operation), the dialogs from the desktop's window list.
 * Design: docs/design/area-selftest.md section 10.
 * SPDX-License-Identifier: MIT */

/* <ciuki/intl.h> is not included: its _() would replace this program's
 * English-only l10n.h macro. The catalogue runtime is linked through
 * libdeskui (sdk/libciuki/intl_runtime.h). */
const char *ciuki_dgettext(const char *domain, const char *msgid);
const char *ciuki_dpgettext(const char *domain, const char *context, const char *msgid);
#include "../libdeskui/clipboard.h"

_Static_assert(AT_UI_MINIMIZED == DESK_AT_WINDOW_MINIMIZED && AT_UI_FOCUSED == DESK_AT_WINDOW_FOCUSED &&
               AT_UI_MAXIMIZED == DESK_AT_WINDOW_MAXIMIZED && AT_UI_TOPMOST == DESK_AT_WINDOW_TOPMOST &&
               AT_UI_BLOCKED == DESK_AT_WINDOW_BLOCKED, "window observation flags");

#define UI_KNOWN_MAX 32u
static struct {
    struct opened o;
    int open;
    uint32_t dialog;                        /* the window of the last dialog step, until gone */
    uint32_t known[UI_KNOWN_MAX]; unsigned known_count;   /* windows of the session that are not new dialogs */
    char program[AT_ID_MAX];
    int have_saved, clipboard;
    int32_t saved[4];
} ui;
static struct at_ui_step ui_steps[AT_UI_STEPS];

static int ui_known(uint32_t id)
{
    for (unsigned i = 0; i < ui.known_count; i++) if (ui.known[i] == id) return 1;
    return 0;
}
static void ui_know(uint32_t id)
{
    if (!ui_known(id) && ui.known_count < UI_KNOWN_MAX) ui.known[ui.known_count++] = id;
}
static int ui_ours(const struct app *a, uint32_t pid)
{
    return pid && pid != a->self && (pid == ui.o.pid || family_has(a, pid));
}
/* "<domain>|<context>|<msgid>" as the program translates it (an empty
 * context is a plain _() lookup). */
static const char *ui_translate(const char *spec)
{
    static char domain[32], context[64], msgid[AT_UI_OPERAND];
    const char *b1 = strchr(spec, '|'), *b2 = b1 ? strchr(b1 + 1, '|') : NULL;
    if (!b1 || !b2) return spec;
    snprintf(domain, sizeof(domain), "%.*s", (int)(b1 - spec), spec);
    snprintf(context, sizeof(context), "%.*s", (int)(b2 - b1 - 1), b1 + 1);
    snprintf(msgid, sizeof(msgid), "%s", b2 + 1);
    return context[0] ? ciuki_dpgettext(domain, context, msgid) : ciuki_dgettext(domain, msgid);
}
static void ui_path(const char *rel, char *out, size_t cap)
{
    if (!strcmp(rel, ".")) snprintf(out, cap, "%s", AT_SCRATCH_DIR);
    else snprintf(out, cap, "%s/%s", AT_SCRATCH_DIR, rel);
}
/* Removes a tree the check created; read-only files are made writable first
 * (a failed attribute step must not leave the folder behind). */
static void ui_remove_tree(const char *path, unsigned depth)
{
    struct stat st;
    if (stat(path, &st)) return;
    if (S_ISDIR(st.st_mode) && depth < 8) {
        DIR *d = opendir(path);
        if (d) {
            for (struct dirent *e; (e = readdir(d));) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                char child[192];
                if (snprintf(child, sizeof(child), "%s/%s", path, e->d_name) >= (int)sizeof(child)) continue;
                ui_remove_tree(child, depth + 1);
            }
            closedir(d);
        }
    }
    struct ciuki_file_info info;
    if (!ciuki_file_info_get(path, &info) && (info.attributes & CIUKI_ATTR_READONLY))
        (void)ciuki_set_attributes(path, info.attributes & CIUKI_ATTR_SETTABLE & ~CIUKI_ATTR_READONLY);
    if (S_ISDIR(st.st_mode)) (void)rmdir(path); else (void)unlink(path);
}
static int ui_write(const char *path, const char *text, unsigned long long size)
{
    static char block[65536];
    static int filled;
    if (!filled) {
        static const char line[] = "CiukiOS area self-test scratch file\r\n";
        for (size_t i = 0; i < sizeof(block); i++) block[i] = line[i % (sizeof(line) - 1)];
        filled = 1;
    }
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    if (fd < 0) return -errno;
    int e = 0;
    if (text) { size_t n = strlen(text); if (write(fd, text, n) != (ssize_t)n) e = -EIO; }
    else
        for (unsigned long long done = 0; done < size && !e;) {
            size_t n = size - done > sizeof(block) ? sizeof(block) : (size_t)(size - done);
            ssize_t w = write(fd, block, n);
            if (w <= 0) e = -EIO; else done += (unsigned long long)w;
        }
    if (close(fd) && !e) e = -EIO;
    return e;
}
static unsigned ui_count(const char *path, int folders_only)
{
    DIR *d = opendir(path);
    if (!d) return UINT32_MAX;
    unsigned n = 0;
    for (struct dirent *e; (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (folders_only) {
            char child[192]; struct stat st;
            if (snprintf(child, sizeof(child), "%s/%s", path, e->d_name) >= (int)sizeof(child) || stat(child, &st) || !S_ISDIR(st.st_mode)) continue;
        }
        n++;
    }
    closedir(d);
    return n;
}
/* A CiukiOS shortcut (CIUKLNK, sdk/win32/shell/link.c) among the folder's files. */
static int ui_has_link(const char *path)
{
    DIR *d = opendir(path);
    if (!d) return 0;
    int found = 0;
    for (struct dirent *e; !found && (e = readdir(d));) {
        char child[192], head[8];
        if (snprintf(child, sizeof(child), "%s/%s", path, e->d_name) >= (int)sizeof(child)) continue;
        int fd = open(child, O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        found = read(fd, head, 7) == 7 && !memcmp(head, "CIUKLNK", 7);
        close(fd);
    }
    closedir(d);
    return found;
}
/* fx-rtfm round 3: contains: the first 64 KiB of the file hold the text; same: two files byte for byte. */
static int ui_contains(const char *path, const char *text)
{
    static char data[65536 + 1];
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    size_t got = 0; ssize_t n;
    while (got < sizeof(data) - 1 && (n = read(fd, data + got, sizeof(data) - 1 - got)) > 0) got += (size_t)n;
    close(fd);
    size_t want = strlen(text);
    for (size_t i = 0; want && i + want <= got; i++) if (!memcmp(data + i, text, want)) return 1;
    return 0;
}
static int ui_same(const char *a_path, const char *b_path)
{
    static char a[4096], b[4096];
    int fa = open(a_path, O_RDONLY | O_CLOEXEC), fb = fa >= 0 ? open(b_path, O_RDONLY | O_CLOEXEC) : -1, same = fa >= 0 && fb >= 0;
    while (same) {
        ssize_t na = read(fa, a, sizeof(a)), nb = 0;
        while (na > 0 && nb < na) { ssize_t m = read(fb, b + nb, (size_t)(na - nb)); if (m <= 0) break; nb += m; }
        if (na < 0 || na != nb || memcmp(a, b, (size_t)na)) same = 0;
        else if (!na) { same = read(fb, b, 1) == 0; break; }
    }
    if (fa >= 0) close(fa);
    if (fb >= 0) close(fb);
    return same;
}
/* One result step, once: 1 holds, 0 not (yet). */
static int ui_holds(const struct at_ui_step *st)
{
    char path[192]; struct stat s;
    ui_path(st->operand, path, sizeof(path));
    switch (st->verb) {
    case AT_UI_EXISTS: return !stat(path, &s);
    case AT_UI_ABSENT: return stat(path, &s) && errno == ENOENT;
    case AT_UI_SIZE: return !stat(path, &s) && (unsigned long long)s.st_size == st->number;
    case AT_UI_COUNT: return ui_count(path, 0) == st->number;
    case AT_UI_DIRS: return ui_count(path, 1) == st->number;
    case AT_UI_LINK: return ui_has_link(path);
    case AT_UI_CONTAINS: return ui_contains(path, st->value);
    case AT_UI_SAME: { char other[192]; ui_path(st->value, other, sizeof(other)); return ui_same(path, other); }
    case AT_UI_TEXT: {
        char data[1024]; int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) return 0;
        ssize_t n = read(fd, data, sizeof(data));
        close(fd);
        return n >= 0 && at_text_equal(data, (size_t)n, st->value);
    }
    case AT_UI_READONLY: case AT_UI_WRITABLE: {
        struct ciuki_file_info info;
        if (ciuki_file_info_get(path, &info)) return 0;
        return ((info.attributes & CIUKI_ATTR_READONLY) != 0) == (st->verb == AT_UI_READONLY);
    }
    case AT_UI_ALIAS: {   /* FM-22: the FAT 8.3 alias Properties shows as the MS-DOS name */
        struct ciuki_file_info info;
        if (ciuki_file_info_get(path, &info) || !info.short_name[0] || !memchr(info.short_name, 0, sizeof(info.short_name))) return 0;
        const char *base = strrchr(path, '/') + 1;
        return strlen(info.short_name) <= 12 && strcasecmp(info.short_name, base) != 0;
    }
    default: return 0;
    }
}
/* Keys go to the focused window: a window of the session must hold the
 * focus (the desktop hands it to the open modal dialog); Switch To once
 * otherwise, as press_enter does. */
static int ui_focus(struct app *a)
{
    for (unsigned attempt = 0; attempt < 2; attempt++) {
        int n = windows(a);
        if (n < 0) return n;
        for (unsigned i = 0; i < a->list_count; i++)
            if (ui_ours(a, a->rows[i].pid) && (a->rows[i].flags & DESK_WINDOW_FOCUSED)) return 0;
        if (attempt) break;
        (void)switch_to(a, ui.dialog ? ui.dialog : ui.o.window);
        sleep_ms(a, 300);
    }
    return -EACCES;
}
static int ui_press(struct app *a, const char *decimal, unsigned settle_ms)
{
    int e = ui_focus(a);
    if (e) return e;
    unsigned keys = 0;
    e = send_chords(a, decimal, &keys);
    if (!e) sleep_ms(a, settle_ms);
    return e;
}
/* A title that names the expected text: "~text" contains it, "@d|c|m" starts
 * with the translated msgid (its access-key marker removed). */
static int ui_title_matches(const char *title, const char *spec)
{
    if (spec[0] == '~') return strstr(title, spec + 1) != NULL;
    char plain[DESK_TITLE_MAX + 1];
    at_label_plain(ui_translate(spec + 1), plain, sizeof(plain));
    return plain[0] && !strncmp(title, plain, strlen(plain));
}
static int ui_dialog_wait(struct app *a, struct at_check *c, const char *spec)
{
    uint64_t t = du_now();
    char last[DESK_TITLE_MAX + 1] = "";
    while (elapsed_ms(t) < AT_UI_STEP_MS && !a->closed) {
        if (windows(a) > 0) {
            if (ui.o.pid) (void)family_refresh(a);
            for (unsigned i = 0; i < a->list_count; i++) {
                const struct win *r = &a->rows[i];
                if (!ui_ours(a, r->pid) || r->id == ui.o.window || ui_known(r->id)) continue;
                snprintf(last, sizeof(last), "%s", r->title);
                int match = *spec ? ui_title_matches(r->title, spec) : (r->flags & DESK_WINDOW_FOCUSED) != 0;
                if (!match) continue;
                ui.dialog = r->id; ui_know(r->id);
                at_figure_u(c->figures, sizeof(c->figures), "dialog_ms", elapsed_ms(t));
                return 0;
            }
        }
        sleep_ms(a, 50);
    }
    if (last[0]) at_figure(c->figures, sizeof(c->figures), "dialog_title", last);
    return -ETIMEDOUT;
}
static int ui_gone(struct app *a)
{
    uint64_t t = du_now();
    while (elapsed_ms(t) < 2 * AT_UI_STEP_MS && !a->closed) {
        if (windows(a) >= 0 && find_window(a, ui.dialog) < 0) { ui.dialog = 0; return 0; }
        sleep_ms(a, 100);
    }
    return -ETIMEDOUT;
}
/* The session title names the folder: "Files - <folder>", or the whole path
 * when Folder Options shows it ("Files - C:\\...\\<folder>"). */
static int ui_title_names(const char *title, const char *folder)
{
    size_t n = strlen(title), k = strlen(folder);
    if (!k || n <= k || strcasecmp(title + n - k, folder)) return 0;
    char before = title[n - k - 1];
    return before == '\\' || before == '/' || (n >= k + 3 && !memcmp(title + n - k - 3, " - ", 3));
}
static int ui_title(struct app *a, struct at_check *c, const char *spec)
{
    char folder[DESK_TITLE_MAX + 1], title[DESK_TITLE_MAX + 1] = "";
    if (spec[0] == '@') at_label_plain(ui_translate(spec + 1), folder, sizeof(folder));
    else snprintf(folder, sizeof(folder), "%s", spec);
    uint64_t t = du_now();
    for (;;) {
        int e = window_title(a, ui.o.window, title, sizeof(title));
        if (e == -ENOENT) return -ENOENT;
        if (!e && ui_title_names(title, folder)) break;
        if (elapsed_ms(t) >= AT_UI_STEP_MS || a->closed) { at_figure(c->figures, sizeof(c->figures), "title", title); return -ETIMEDOUT; }
        sleep_ms(a, 50);
    }
    int e = settle_within(a, c, ui.o.window, AT_UI_STEP_MS);
    return e == -ESRCH ? -ENOENT : e;
}
/* open:/run: operand -> program and argument (%S: the scratch folder; Files' private Undo option first). */
static int ui_command(const char *operand, char *program, size_t program_cap, char *argument, size_t argument_cap)
{
    size_t name = strcspn(operand, " ");
    snprintf(program, program_cap, "%.*s", (int)name, operand);
    argument[0] = 0;
    const char *private_argument = at_ui_private_argument(program);   /* fx-rtfm round 2: Files' private Undo */
    if (private_argument) snprintf(argument, argument_cap, "%s%s", private_argument, operand[name] ? " " : "");
    for (const char *p = operand[name] ? operand + name + 1 : ""; *p;) {   /* %S: the scratch folder */
        size_t used = strlen(argument);
        if (p[0] == '%' && p[1] == 'S') { snprintf(argument + used, argument_cap - used, "%s", AT_SCRATCH_DIR); p += 2; }
        else if (used + 1 < argument_cap) { argument[used] = *p++; argument[used + 1] = 0; }
        else return -ENAMETOOLONG;
    }
    return 0;
}
/* fx-rtfm round 3: run: a program without a window (REGEDIT /S ...). It must end within the step time; one still
 * running then is ended (End Task) and the step fails. Its effect is proved by the result steps that follow. */
static int ui_run(struct app *a, struct at_check *c, const char *operand)
{
    char program[AT_ID_MAX], argument[AT_TEXT_MAX];
    int e = ui_command(operand, program, sizeof(program), argument, sizeof(argument));
    if (e) return e;
    int pid = launch(a, program, argument);
    if (pid <= 0) return pid < 0 ? pid : -ESRCH;
    if (!c->pid) { char text[16]; c->pid = (uint32_t)pid; snprintf(text, sizeof(text), "%d", pid); mark("pid", c->id, text); }
    uint64_t t = du_now();
    while (process_alive((uint32_t)pid) == 1) {
        if (elapsed_ms(t) >= AT_UI_STEP_MS || a->closed) { (void)end_task(a, 0, (uint32_t)pid); return -ETIMEDOUT; }
        sleep_ms(a, 50);
    }
    return 0;
}
static int ui_open(struct app *a, struct at_check *c, const char *operand, uint64_t t0)
{
    char program[AT_ID_MAX], argument[AT_TEXT_MAX];
    int command = ui_command(operand, program, sizeof(program), argument, sizeof(argument));
    if (command) return command;
    take_snapshot(a);
    uint64_t t = du_now();
    int pid = launch(a, program, argument);
    if (pid < 0) return pid;
    unsigned spent = elapsed_ms(t0), bound = c->bound_ms > spent ? c->bound_ms - spent : 1;
    memset(&ui.o, 0, sizeof(ui.o));
    int e = wait_window(a, (uint32_t)pid, t, bound < AT_UI_STEP_MS * 2 ? bound : AT_UI_STEP_MS * 2, &ui.o);
    if (e) return e;
    if (ui.o.reused) return -EBUSY;   /* never drive a window someone else is using */
    ui.open = 1; ui.dialog = 0; ui.known_count = 0; ui.have_saved = 0;
    snprintf(ui.program, sizeof(ui.program), "%s", program);
    if (!c->pid) {   /* the first session names the check's process for its log predicates (%PID%) */
        c->pid = ui.o.pid;
        char text[16]; snprintf(text, sizeof(text), "%u", (unsigned)ui.o.pid); mark("pid", c->id, text);
        at_figure_u(c->figures, sizeof(c->figures), "open_ms", ui.o.open_ms);
    }
    if (windows(a) > 0)
        for (unsigned i = 0; i < a->list_count; i++) if (ui_ours(a, a->rows[i].pid)) ui_know(a->rows[i].id);
    e = settle_within(a, c, ui.o.window, AT_UI_STEP_MS);
    return e == -ESRCH ? -ENOENT : e;
}
/* 0 done, 1 SKIP (reason set), <0 failed. */
static int ui_step(struct app *a, struct at_check *c, const struct at_ui_step *st, uint64_t t0, unsigned *status)
{
    char path[192], decimal[AT_TEXT_MAX];
    switch (st->verb) {
    case AT_UI_MKDIR: ui_path(st->operand, path, sizeof(path)); return mkdir(path, 0777) ? -errno : 0;
    case AT_UI_MKFILE: ui_path(st->operand, path, sizeof(path)); return ui_write(path, NULL, st->number);
    case AT_UI_MKTEXT: ui_path(st->operand, path, sizeof(path)); return ui_write(path, st->value, 0);
    case AT_UI_BINPOLICY: {
        /* apps/files/model.h fm_session_file(FM_SESSION_RECYCLE): this user's Recycle Bin Properties */
        char cfg[160], text[1024]; int confirm = 1, nuke = 0;
        if (desk_session_path(cfg, sizeof(cfg), "recycle.cfg")) {
            int fd = open(cfg, O_RDONLY | O_CLOEXEC);
            if (fd >= 0) {
                ssize_t n = read(fd, text, sizeof(text));
                close(fd);
                if (n > 0) at_bin_policy(text, (size_t)n, 'C', &confirm, &nuke);
            }
        }
        if (nuke) { at_set_reason(c, "recycle_bin_deletes_at_once"); return 1; }
        if (!confirm) { at_set_reason(c, "delete_confirmation_off"); return 1; }
        return 0;
    }
    case AT_UI_OPEN: return ui_open(a, c, st->operand, t0);
    case AT_UI_SETTLE: { int e = settle_within(a, c, ui.o.window, AT_UI_STEP_MS); return e == -ESRCH ? -ENOENT : e; }
    case AT_UI_RUN: return ui_run(a, c, st->operand);
    case AT_UI_CLIPEMPTY: {
        /* Refuse to overwrite the owner's data, including delayed formats.
         * No snapshot can preserve an arbitrary producer/owner-display callback. */
        struct desk_clip_wire q;
        int e = du_clip_open();
        if (e) return e;
        e = du_clip_query(&q);
        int close_error = du_clip_close();
        if (e || close_error) return e ? e : close_error;
        if (q.count) { at_set_reason(c, "clipboard_not_empty"); return 1; }
        ui.clipboard = 1;
        return 0;
    }
    case AT_UI_CLIPTEXT: {
        uint64_t t = du_now();
        for (;;) {
            const char *text = du_system_clipboard_text_get();
            if (!du_system_clipboard_text_error() && text && !strcmp(text, st->operand)) return 0;
            if (elapsed_ms(t) >= AT_UI_STEP_MS || a->closed) return -ETIMEDOUT;
            sleep_ms(a, 100);
        }
    }
    case AT_UI_REMEMBER: case AT_UI_STATE: {
        uint64_t t = du_now();
        for (;;) {
            struct winstate s = {0};
            int e = window_state(a, ui.o.window, &s);
            if (e) return e;
            int32_t rect[4] = {s.x, s.y, s.w, s.h};
            if (st->verb == AT_UI_REMEMBER) {
                if (!s.have_rect || s.w <= 0 || s.h <= 0) return -EPROTO;
                memcpy(ui.saved, rect, sizeof(rect)); ui.have_saved = 1;
                return 0;
            }
            if (at_ui_state_matches(st->operand, s.flags, s.have_rect ? rect : NULL, ui.have_saved ? ui.saved : NULL)) return 0;
            if (elapsed_ms(t) >= AT_UI_STEP_MS || a->closed) {
                at_figure_u(c->figures, sizeof(c->figures), "state_flags", s.flags);
                return -ETIMEDOUT;
            }
            sleep_ms(a, 100);
        }
    }
    case AT_UI_ENDED: {
        /* Observe the close; End Task would conceal a broken Alt+F4/WM_CLOSE. */
        int e = wait_exit(a, ui.o.window, ui.o.internal ? 0 : ui.o.pid, du_now(), AT_UI_STEP_MS);
        if (!e && ui.o.launched && ui.o.launched != ui.o.pid && process_alive(ui.o.launched) == 1) e = -EBUSY;
        if (!e) { ui.open = 0; ui.dialog = 0; }
        return e;
    }
    case AT_UI_CLOSE: {
        int e = close_program(a, c, &ui.o, 8000);
        ui.open = 0; ui.dialog = 0;
        return e;
    }
    case AT_UI_KEYS:
        if (at_key_chords(st->operand, decimal, sizeof(decimal)) < 0) return -EINVAL;
        return ui_press(a, decimal, 150);
    case AT_UI_TYPE:
        sleep_ms(a, AT_UI_TYPE_GAP_MS);   /* an earlier type-ahead run has ended */
        if (at_type_chords(st->operand, decimal, sizeof(decimal)) < 0) return -EINVAL;
        return ui_press(a, decimal, 150);
    case AT_UI_ALT: case AT_UI_LETTER: {
        const char *label = ui_translate(st->operand);
        int code = at_char_code((int)at_label_mnemonic(label));
        if (code < 0) { at_figure(c->figures, sizeof(c->figures), "label", label); return -EINVAL; }
        snprintf(decimal, sizeof(decimal), st->verb == AT_UI_ALT ? "56+%d" : "%d", code);
        return ui_press(a, decimal, 300);   /* a menu or a submenu opens */
    }
    case AT_UI_DIALOG: return ui_dialog_wait(a, c, st->operand);
    case AT_UI_GONE: return ui_gone(a);
    case AT_UI_TITLE: return ui_title(a, c, st->operand);
    case AT_UI_SHOT: (void)shoot_window(a, c, ui.dialog ? ui.dialog : ui.o.window, ui.program, status); return 0;
    case AT_UI_WAIT: sleep_ms(a, (unsigned)st->number); return 0;
    default: {
        uint64_t t = du_now();
        for (;;) {
            if (ui_holds(st)) return 0;
            if (elapsed_ms(t) >= AT_UI_STEP_MS || a->closed) return -ETIMEDOUT;
            sleep_ms(a, 100);
        }
    }
    }
}
static unsigned check_ui(struct app *a, struct at_check *c, uint64_t t0)
{
    unsigned status = AT_PASS;
    char error[80];
    int count = at_ui_parse(c->steps, ui_steps, AT_UI_STEPS, error, sizeof(error));
    if (count < 0) { fail(c, &status, "bad_steps", 0); return status; }
    memset(&ui, 0, sizeof(ui));
    (void)mkdir(AT_REPORT_DIR, 0777);
    ui_remove_tree(AT_SCRATCH_DIR, 0);   /* the leftover of an interrupted run: the folder belongs to the self-test */
    if (mkdir(AT_SCRATCH_DIR, 0777)) { fail(c, &status, "scratch_refused", -errno); return status; }
    int done = 0, skipped = 0;
    for (; done < count && status == AT_PASS && !a->closed; done++) {
        const struct at_ui_step *st = &ui_steps[done];
        char extra[40]; snprintf(extra, sizeof(extra), "n=%d,verb=%s", done + 1, at_ui_verb_name(st->verb));
        mark("step", c->id, extra);
        unsigned spent = elapsed_ms(t0) > shots.spent_ms ? elapsed_ms(t0) - (unsigned)shots.spent_ms : 0;   /* shots are outside the bound */
        if (spent >= c->bound_ms) { fail(c, &status, "deadline", 0); break; }
        int e = ui_step(a, c, st, t0, &status);
        if (e == 1) { skipped = 1; break; }
        if (e < 0) {
            char reason[AT_REASON_MAX];
            snprintf(reason, sizeof(reason), "step%d_%s", done + 1, at_ui_verb_name(st->verb));
            fail(c, &status, reason, e == -ETIMEDOUT ? 0 : e);
            break;
        }
    }
    at_figure_u(c->figures, sizeof(c->figures), "steps", (unsigned long long)done);
    /* Cleanup, whatever happened: the session ends as a user ends it (End
     * Task, which also answers "not responding"), then the folder goes. */
    if (ui.open && windows(a) >= 0 && find_window(a, ui.o.window) >= 0) {
        /* A failed step may have left a menu, an inline name editor or a
         * dialog open: Escape twice, as a user backs out, then End Task; a
         * second End Task opens "not responding", which close_program answers. */
        if (status != AT_PASS || skipped) { (void)ui_press(a, "1", 300); (void)ui_press(a, "1", 300); }
        if (close_program(a, c, &ui.o, 8000) && close_program(a, c, &ui.o, 8000))
            at_figure(c->figures, sizeof(c->figures), "cleanup_close", "failed");
    }
    ui.open = 0;
    if (ui.clipboard) {
        int e = du_clip_open();
        if (!e) { e = du_clip_empty(); int ce = du_clip_close(); if (!e) e = ce; }
        if (e) fail(c, &status, "clipboard_cleanup", e);
    }
    ui_remove_tree(AT_SCRATCH_DIR, 0);
    struct stat st;
    if (!stat(AT_SCRATCH_DIR, &st)) at_figure(c->figures, sizeof(c->figures), "scratch_left", "1");
    return skipped && status == AT_PASS ? AT_SKIP : status;
}
