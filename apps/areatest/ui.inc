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
#include "media.inc"
#include "pointer.h"
#include "points.h"
#include "widgets.h"
#include "pif_fixture.h"
#include "link_witness.h"
#include "zip_fixture.h"
#include "launch_pid.h"
#include "settings_transaction.h"
static struct at_settings_transaction ui_settings;
static int ui_settings_reload;
static struct {
    struct opened o;
    int open;
    uint32_t dialog;                        /* the window of the last dialog step, until gone */
    uint32_t known[UI_KNOWN_MAX]; unsigned known_count;   /* windows of the session that are not new dialogs */
    char program[AT_ID_MAX];
    char scratch[192];
    struct ui_media media;
    int have_saved, clipboard;
    unsigned screen_w,screen_h;
    int anchor_valid,anchor_x,anchor_y,scope;
    struct opened peers[4]; unsigned peer_count;
    char watching[8];uint32_t watch_ids[ROWS_MAX];unsigned watch_count;
    uint64_t watch_since;unsigned modifiers;
    int dragging,view_saved,scroll_x,scroll_y;
    int printing;char print_root[192];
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
    if (!strcmp(rel, ".")) snprintf(out, cap, "%s", ui.scratch);
    else snprintf(out, cap, "%s/%s", ui.scratch, rel);
}
/* Removes a tree the check created; read-only files are made writable first
 * (a failed attribute step must not leave the folder behind). */
static void ui_remove_tree(const char *path, unsigned depth)
{
    if (!ui_media_current(&ui.media)) return;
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
    case AT_UI_LINK: {
        char target[192];ui_path(st->value,target,sizeof(target));
        return at_ui_has_link(path,st->value[0] ? target:NULL);
    }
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
    const char *own_argument = operand[name] ? operand + name + 1 : "";
    const char *private_argument = at_ui_private_argument(program, own_argument);   /* Files' GUI Undo only */
    if (private_argument) snprintf(argument, argument_cap, "%s%s", private_argument, operand[name] ? " " : "");
    for (const char *p = own_argument; *p;) {   /* %S: the scratch folder */
        size_t used = strlen(argument);
        if (p[0] == '%' && p[1] == 'S') { snprintf(argument + used, argument_cap - used, "%s", ui.scratch); p += 2; }
        else if (used + 1 < argument_cap) { argument[used] = *p++; argument[used + 1] = 0; }
        else return -ENAMETOOLONG;
    }
    if(ui.printing && (!strcmp(program,"ciuknote") || !strcmp(program,"wordpad") || !strcmp(program,"paint") || !strcmp(program,"viewer") || !strcmp(program,"netsurf"))) {
        size_t used=strlen(argument);
        int n=snprintf(argument+used,argument_cap-used," --areatest-print=%s",ui.print_root);
        if(n<0 || (size_t)n>=argument_cap-used)return -ENAMETOOLONG;
        if(!strcmp(program,"netsurf")) {
            used=strlen(argument);
            n=snprintf(argument+used,argument_cap-used," --ciuki-profile=%s/Browser",ui.scratch);
            if(n<0 || (size_t)n>=argument_cap-used)return -ENAMETOOLONG;
        }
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
    ui.o.since_ns=t;
    ui.open = 1; ui.dialog = 0; ui.known_count = 0; ui.have_saved = 0;ui.anchor_valid=0;ui.view_saved=0;
    if(ui.scope) {int claim=at_call(a,DESK_AT_SCOPE,1,ui.o.window,0,2000);if(claim)return claim;}
    snprintf(ui.program, sizeof(ui.program), "%s", program);
    if (!c->pid) {   /* the first session names the check's process for its log predicates (%PID%) */
        c->pid = at_ui_log_pid(program,argument,(uint32_t)pid,ui.o.pid);
        char text[16]; snprintf(text, sizeof(text), "%u", (unsigned)c->pid); mark("pid", c->id, text);
        at_figure_u(c->figures, sizeof(c->figures), "open_ms", ui.o.open_ms);
    }
    if (windows(a) > 0)
        for (unsigned i = 0; i < a->list_count; i++) if (ui_ours(a, a->rows[i].pid)) ui_know(a->rows[i].id);
    e = settle_within(a, c, ui.o.window, AT_UI_STEP_MS);
    return e == -ESRCH ? -ENOENT : e;
}
static int ui_settings_idle(struct app *a)
{
    uint64_t t=du_now();
    for(;;) {
        int e=at_call(a,DESK_AT_RELOAD,0,0,0,2000);
        if(e!=-EBUSY)return e;
        if(a->closed || elapsed_ms(t)>=AT_UI_STEP_MS)return -ETIMEDOUT;
        sleep_ms(a,100);
    }
}
static int ui_settings_restore(struct app *a)
{
    int e=ui_settings_idle(a);
    if(!e && ui_settings.active) {e=at_settings_restore(&ui_settings);if(!e)ui_settings_reload=1;}
    if(!e && ui_settings_reload)e=at_call(a,DESK_AT_RELOAD,1,0,0,2000);
    if(!e){sleep_ms(a,100);e=ui_settings_idle(a);}
    if(!e)ui_settings_reload=0;
    return e;
}
static int ui_pointer_move(void *ctx,int x,int y) {
    if(ui.screen_w && ui.screen_h) {
        if(x<0)x=0;if(y<0)y=0;
        if(x>=(int)ui.screen_w)x=(int)ui.screen_w-1;
        if(y>=(int)ui.screen_h)y=(int)ui.screen_h-1;
    }
    return at_call(ctx,DESK_AT_POINTER,0,(uint32_t)x,(uint32_t)y,2000);
}
static int ui_pointer_button(void *ctx,unsigned button,int down) { return at_call(ctx,DESK_AT_POINTER,button,(unsigned)down,0,2000); }
static int ui_pointer_wait(void *ctx,unsigned ms) { struct app *a=ctx; sleep_ms(a,ms); return a->closed ? -ECANCELED:0; }
static int ui_points(struct app *a,struct at_point_record *p)
{
    (void)a;
    char path[96];snprintf(path,sizeof(path),AT_REPORT_DIR "/ATPOINT%u",ui.o.pid);
    int fd=open(path,O_RDONLY|O_CLOEXEC);if(fd<0)return -errno;
    ssize_t n=read(fd,p,sizeof(*p));close(fd);
    size_t root=strlen(ui.scratch);
    if(n!=(ssize_t)sizeof(*p) || p->magic!=AT_POINT_MAGIC || p->pid!=ui.o.pid || p->checksum!=at_point_checksum(p) ||
       (((uint64_t)p->born_hi<<32)|p->born_lo)<ui.o.since_ns || (((uint64_t)p->born_hi<<32)|p->born_lo)>du_now() ||
       !p->ready || p->selected>p->total || !memchr(p->folder,0,sizeof(p->folder)) || !memchr(p->name,0,sizeof(p->name)) || p->dpi<48 || p->dpi>384 ||
       strncmp(p->folder,ui.scratch,root) || (p->folder[root] && p->folder[root]!='/'))return -EPROTO;
    return 0;
}
static int ui_pointer_focus(struct app *a)
{
    /* A user brings the checked window forward before pointing at it.
     * TARGET still refuses any point covered by another window. Never
     * change focus mid-drag (that would cancel the operation under test). */
    if(!ui.dragging) {
        int focus=ui_focus(a);if(focus)return focus;
        struct winstate state={0};
        uint32_t target=ui.dialog ? ui.dialog:ui.o.window;
        if(!window_state(a,target,&state) && state.over) {
            int raised=switch_to(a,target);if(raised)return raised;
            sleep_ms(a,150);
        }
    }
    return 0;
}
static int ui_client_point(struct app *a,int x,int y,int *sx,int *sy)
{
    if(x<0 || y<0 || x>8192 || y>8192)return -ERANGE;
    int focus=ui_pointer_focus(a);if(focus)return focus;
    int e=at_call(a,DESK_AT_TARGET,ATP_CLIENT,ui.o.window,(unsigned)x|((unsigned)y<<16),2000);
    if(e || a->payload_n!=16)return e ? e:-EPROTO;
    *sx=(int32_t)desk_get32((const uint8_t *)a->payload);*sy=(int32_t)desk_get32((const uint8_t *)a->payload+4);
    ui.screen_w=desk_get32((const uint8_t *)a->payload+8);ui.screen_h=desk_get32((const uint8_t *)a->payload+12);return 0;
}
static int ui_selection(struct app *a,const char *name,int *x,int *y)
{
    uint64_t t=du_now();
    for(;;) {
        struct at_point_record p;
        if(!ui_points(a,&p) && p.name[0] && p.x>=0 && p.y>=0 && p.x<=8192 && p.y<=8192 && (!name || !strcmp(p.name,name)))
            return ui_client_point(a,p.x*(int)p.dpi/96,p.y*(int)p.dpi/96,x,y);
        if(a->closed || elapsed_ms(t)>=AT_UI_STEP_MS)return -ETIMEDOUT;
        sleep_ms(a,100);
    }
}
static int ui_modifiers(struct app *a,unsigned want)
{
    int first=0;
    for(unsigned bit=0;bit<2;bit++) if((ui.modifiers^want)&(1u<<bit)) {
        unsigned code=bit ? 42:29;
        int e=at_call(a,DESK_AT_INPUT,CIUKI_INPUT_KEY,code,!!(want&(1u<<bit)),2000);
        if(e && !first)first=e;
        /* Keep failed presses in the release set: delivery may have happened. */
        if(want&(1u<<bit))ui.modifiers|=1u<<bit;
        else if(!e)ui.modifiers&=~(1u<<bit);
    }
    return first;
}
static void ui_session(struct app *a,struct opened o,const char *program)
{
    ui.o=o;ui.open=1;ui.dialog=0;ui.have_saved=0;ui.known_count=0;ui.view_saved=0;
    a->family[0]=o.pid;a->family_count=o.pid ? 1:0;
    snprintf(ui.program,sizeof(ui.program),"%s",program);
    if(windows(a)>=0)for(unsigned i=0;i<a->list_count;i++)if(a->rows[i].pid==o.pid)ui_know(a->rows[i].id);
}
static int ui_watch(struct app *a,struct at_check *c,const char *program)
{
    int e=windows(a);if(e<0)return e;
    ui.watch_count=a->list_count;
    for(unsigned k=0;k<a->list_count;k++) {
        ui.watch_ids[k]=a->rows[k].id;
        if(!strcmp(program,"help") && at_game_path_equal("/Programs/help",a->rows[k].path)) {
            at_set_reason(c,"help_already_open");return 1;
        }
    }
    snprintf(ui.watching,sizeof(ui.watching),"%s",program);ui.watch_since=du_now();return 0;
}
static int ui_adopt(struct app *a,struct at_check *c,const char *program)
{
    if(strcmp(ui.watching,program) || ui.peer_count==4)return -EINVAL;
    char path[32];snprintf(path,sizeof(path),"/Programs/%s",program);
    uint64_t t=du_now();
    for(;;) {
        int e=windows(a);if(e<0)return e;
        for(unsigned k=0;k<a->list_count;k++) {
            const struct win *w=&a->rows[k];unsigned old=0;
            for(unsigned j=0;j<ui.watch_count;j++)old|=w->id==ui.watch_ids[j];
            if(old || !w->pid || !at_game_path_equal(path,w->path))continue;
            struct opened o={.pid=w->pid,.window=w->id,.launched=w->pid,.since_ns=ui.watch_since};
            ui.peers[ui.peer_count++]=ui.o;ui_session(a,o,program);ui.watching[0]=0;
            if(ui.scope) {e=at_call(a,DESK_AT_SCOPE,1,o.window,0,2000);if(e)return e;}
            return settle_within(a,c,o.window,AT_UI_STEP_MS);
        }
        if(a->closed || elapsed_ms(t)>=AT_UI_STEP_MS)return -ETIMEDOUT;
        sleep_ms(a,100);
    }
}
static int ui_widgets(struct app *a,struct at_widget_record *r)
{
    (void)a;
    char path[96];snprintf(path,sizeof(path),AT_REPORT_DIR "/ATWIDGET%u",ui.o.pid);
    int fd=open(path,O_RDONLY|O_CLOEXEC);if(fd<0)return -errno;
    ssize_t n=read(fd,r,sizeof(*r));close(fd);
    return n==(ssize_t)sizeof(*r) && r->magic==AT_WIDGET_MAGIC && r->pid==ui.o.pid && r->count<=AT_WIDGET_MAX &&
        (((uint64_t)r->born_hi<<32)|r->born_lo)>=ui.o.since_ns && (((uint64_t)r->born_hi<<32)|r->born_lo)<=du_now() &&
        r->dpi>=48 && r->dpi<=384 && r->checksum==at_widget_checksum(r) ? 0:-EPROTO;
}
static int ui_pointer(struct app *a,const char *text)
{
    struct at_pointer p;
    if(at_pointer_parse(text,&p)) return -EINVAL;
    if(p.target<=ATP_NW || p.target==ATP_CLOSE || p.target==ATP_CLIENT || p.target==ATP_WIDGET) {
        int focus=ui_pointer_focus(a);if(focus)return focus;
    }
    if(p.target==ATP_LISTBOTTOM) {
        struct at_point_record record;int e=ui_points(a,&record);if(e)return e;
        if(record.list_w<8 || record.list_h<8)return -ERANGE;
        int x,y;
        e=ui_client_point(a,(record.list_x+record.list_w/2)*(int)record.dpi/96,(record.list_y+record.list_h-3)*(int)record.dpi/96,&x,&y);
        if(e)return e;
        struct at_pointer_io io={a,ui_pointer_move,ui_pointer_button,ui_pointer_wait};return at_pointer_run(&p,x,y,&io);
    }
    if(p.target==ATP_WIDGET) {
        static struct at_widget_record r;
        int e=ui_widgets(a,&r);if(e)return e;
        for(unsigned k=0;k<r.count;k++) if(r.box[k].id==p.x && !!r.box[k].dialog==!!ui.dialog) {
            int x=(r.box[k].x+r.box[k].w/2)*(int)r.dpi/96,y=(r.box[k].y+r.box[k].h/2)*(int)r.dpi/96;
            e=at_call(a,DESK_AT_TARGET,ATP_CLIENT,ui.dialog ? ui.dialog:ui.o.window,(unsigned)x|((unsigned)y<<16),2000);
            if(e || a->payload_n!=16)return e ? e:-EPROTO;
            x=(int32_t)desk_get32((const uint8_t *)a->payload);y=(int32_t)desk_get32((const uint8_t *)a->payload+4);
            ui.screen_w=desk_get32((const uint8_t *)a->payload+8);ui.screen_h=desk_get32((const uint8_t *)a->payload+12);
            struct at_pointer_io io={a,ui_pointer_move,ui_pointer_button,ui_pointer_wait};return at_pointer_run(&p,x,y,&io);
        }
        return -ENOENT;
    }
    if(p.target==ATP_SELECTION) {
        int x,y;int e=ui_selection(a,NULL,&x,&y);if(e)return e;
        struct at_pointer_io io={a,ui_pointer_move,ui_pointer_button,ui_pointer_wait};return at_pointer_run(&p,x,y,&io);
    }
    int e=at_call(a,DESK_AT_TARGET,p.target,ui.dialog ? ui.dialog:ui.o.window,(unsigned)p.x|((unsigned)p.y<<16),2000);
    if(e || a->payload_n!=16) return e ? e:-EPROTO;
    int x=(int32_t)desk_get32((const uint8_t *)a->payload), y=(int32_t)desk_get32((const uint8_t *)a->payload+4);
    ui.screen_w=desk_get32((const uint8_t *)a->payload+8);ui.screen_h=desk_get32((const uint8_t *)a->payload+12);
    struct at_pointer_io io={a,ui_pointer_move,ui_pointer_button,ui_pointer_wait};
    return at_pointer_run(&p,x,y,&io);
}
/* A terminated fixture cannot run its normal unlink handlers. Remove only
 * its complete, checksummed record from this launch, never an old PID's
 * collision or a file still being published by a live program. */
static int ui_observer_cleanup(const struct opened *o)
{
    if(!o->pid || !o->since_ns || o->internal)return 0;
    if(process_alive(o->pid)==1)return -EBUSY;
    static union {struct at_point_record point;struct at_widget_record widget;} r;
    for(unsigned kind=0;kind<2;kind++) {
        char path[96];snprintf(path,sizeof(path),AT_REPORT_DIR "/%s%u",kind ? "ATWIDGET":"ATPOINT",o->pid);
        int fd=open(path,O_RDONLY|O_CLOEXEC);if(fd<0){if(errno==ENOENT)continue;return -errno;}
        size_t size=kind ? sizeof(r.widget):sizeof(r.point);ssize_t n=read(fd,&r,size);close(fd);
        if(n!=(ssize_t)size)return -EPROTO;
        uint32_t pid=kind ? r.widget.pid:r.point.pid;
        uint64_t born=kind ? ((uint64_t)r.widget.born_hi<<32)|r.widget.born_lo:((uint64_t)r.point.born_hi<<32)|r.point.born_lo;
        int valid=kind ? r.widget.magic==AT_WIDGET_MAGIC && r.widget.checksum==at_widget_checksum(&r.widget):
            r.point.magic==AT_POINT_MAGIC && r.point.checksum==at_point_checksum(&r.point);
        if(!valid || pid!=o->pid || born<o->since_ns || born>du_now())return -EEXIST;
        if(unlink(path) && errno!=ENOENT)return -errno;
    }
    return 0;
}
#include "printing.inc"
/* 0 done, 1 SKIP (reason set), <0 failed. */
static int ui_step(struct app *a, struct at_check *c, const struct at_ui_step *st, uint64_t t0, unsigned *status)
{
    char path[192], decimal[AT_TEXT_MAX];
    switch (st->verb) {
    case AT_UI_MEDIA: {
        char reason[AT_REASON_MAX];
        int e=ui_media_prepare(&ui.media,st->operand,reason,sizeof(reason));
        if (e==1) at_set_reason(c,reason);
        if (!e || ui.media.drive>=0) {
            int removed=rmdir(ui.scratch),remove_error=errno; /* still empty: media is the first step */
            snprintf(ui.scratch,sizeof(ui.scratch),"%s",ui.media.path);
            at_figure_u(c->figures,sizeof(c->figures),"drive",(unsigned)ui.media.drive);
            if (removed && remove_error!=ENOENT && !e) {
                at_figure(c->figures,sizeof(c->figures),"report_scratch_left","1");
                return -remove_error;
            }
        }
        return e;
    }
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
    case AT_UI_WATCH: return ui_watch(a,c,st->operand);
    case AT_UI_ADOPT: return ui_adopt(a,c,st->operand);
    case AT_UI_USE: {
        if(st->number>=ui.peer_count || ui.dialog)return -EINVAL;
        struct opened previous=ui.o,next=ui.peers[st->number];
        if(windows(a)<0)return -EIO;
        int k=find_window(a,next.window);if(k<0 || a->rows[k].pid!=next.pid)return -ENOENT;
        char program[AT_ID_MAX];snprintf(program,sizeof(program),"%s",at_game_path_equal("/Programs/files",a->rows[k].path)?"files":"peer");
        ui.peers[st->number]=previous;ui_session(a,next,program);
        return ui_focus(a);
    }
    case AT_UI_MODIFIERS:
        return ui_modifiers(a,(!strcmp(st->operand,"ctrl") ? 1:!strcmp(st->operand,"shift") ? 2:!strcmp(st->operand,"ctrl+shift") ? 3:0));
    case AT_UI_DRAGTO: {
        if(!ui.anchor_valid || ui.dragging)return -EINVAL;
        int x,y;int e=ui_selection(a,st->operand,&x,&y);if(e)return e;
        struct at_pointer_io io={a,ui_pointer_move,ui_pointer_button,ui_pointer_wait};
        ui.dragging=1;ui.anchor_valid=0;
        return at_pointer_drag_hold(ui.anchor_x,ui.anchor_y,x,y,&io);
    }
    case AT_UI_DRAGEND: {
        int e=ui_pointer_button(a,1,0);if(!e)ui.dragging=0;sleep_ms(a,150);return e;
    }
    case AT_UI_FILESVIEW: {
        uint64_t t=du_now();
        for(;;) {
            struct at_point_record p;
            if(!ui_points(a,&p)) {
                if(!strcmp(st->operand,"remember")) {ui.scroll_x=p.scroll_x;ui.scroll_y=p.scroll_y;ui.view_saved=1;return 0;}
                if(!strcmp(st->operand,"highlight") && p.highlight)return 0;
                if(!strcmp(st->operand,"scrolled") && ui.view_saved && (p.scroll_x!=ui.scroll_x || p.scroll_y!=ui.scroll_y))return 0;
            }
            if(a->closed || elapsed_ms(t)>=AT_UI_STEP_MS)return -ETIMEDOUT;
            sleep_ms(a,100);
        }
    }
    case AT_UI_ALLENDED:
        for(unsigned k=0;k<ui.peer_count;k++) {
            int e=wait_exit(a,ui.peers[k].window,ui.peers[k].pid,du_now(),AT_UI_STEP_MS);
            if(e)return e;
        }
        return 0;
    case AT_UI_SELECTED: {
        uint64_t t=du_now();
        for(;;) {
            struct at_point_record p;
            if(!ui_points(a,&p) && p.selected==st->number) {at_figure_u(c->figures,sizeof(c->figures),"selected",p.selected);return 0;}
            if(a->closed || elapsed_ms(t)>=AT_UI_STEP_MS)return -ETIMEDOUT;
            sleep_ms(a,100);
        }
    }
    case AT_UI_MARQUEE: {
        struct at_point_record p;int e=ui_points(a,&p);if(e)return e;
        /* Refuse a partly visible list or a list too small for a blank start. */
        if(!p.total || p.total>32 || p.list_w<12 || p.list_h<12 || p.last_bottom>=p.list_y+p.list_h-4)return -ERANGE;
        int x,y,tox,toy;
        e=ui_client_point(a,(p.list_x+p.list_w-3)*(int)p.dpi/96,(p.list_y+p.list_h-3)*(int)p.dpi/96,&x,&y);
        if(!e)e=ui_client_point(a,(p.list_x+2)*(int)p.dpi/96,(p.list_y+2)*(int)p.dpi/96,&tox,&toy);
        if(e)return e;
        struct at_pointer drag={.action=ATP_DRAG,.dx=tox-x,.dy=toy-y};
        struct at_pointer_io io={a,ui_pointer_move,ui_pointer_button,ui_pointer_wait};
        return at_pointer_run(&drag,x,y,&io);
    }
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
        if(!e){ui.open = 0; ui.dialog = 0;}
        return e;
    }
    case AT_UI_PRINTQUEUE:
        if(!strcmp(st->operand,"prepare"))return ui_print_prepare();
        if(!ui.printing)return -EINVAL;
        return !strcmp(st->operand,"drivers") ? ui_print_drivers(a):ui_print_drain(a);
    case AT_UI_FIXTURE: {
        if(!strcmp(st->operand,"cdrom")) {
            char reason[AT_REASON_MAX];int e=ui_cdrom_ready(reason,sizeof(reason));
            if(e==1)at_set_reason(c,reason);
            return e;
        }
        if(!strcmp(st->operand,"zip")) {
            ui_path("stage.zip",path,sizeof(path));
            return at_zip_fixture(FIXTURES "area-stage.zip",path);
        }
        if(!strcmp(st->operand,"list")) {
            for(unsigned k=0;k<60;k++) {
                char name[24];snprintf(name,sizeof(name),"item%02u.txt",k);ui_path(name,path,sizeof(path));
                int e=ui_write(path,"Scroll42",0);if(e)return e;
            }
            return 0;
        }
        if(!strcmp(st->operand,"pif")) {
            ui_path("DOS",path,sizeof(path));if(mkdir(path,0700))return -errno;
            uint8_t bytes[DOSBOX_PIF_BYTES];if(at_pif_fixture(bytes))return -errno;
            ui_path("probe.pif",path,sizeof(path));int fd=open(path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);if(fd<0)return -errno;
            int e=write(fd,bytes,sizeof(bytes))==(ssize_t)sizeof(bytes) ? 0:-EIO;int ce=close(fd);return e ? e:ce ? -errno:0;
        }
        unsigned char bmp[70]={'B','M',70,0,0,0,0,0,0,0,54,0,0,0,40,0,0,0,2,0,0,0,2,0,0,0,1,0,24};
        const unsigned char pixels[16]={0,0,255,0,255,0,0,0,255,0,0,255,255,255,0,0};
        memcpy(bmp+54,pixels,sizeof(pixels));ui_path("wall.bmp",path,sizeof(path));
        int fd=open(path,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);if(fd<0)return -errno;
        int e=write(fd,bmp,sizeof(bmp))==(ssize_t)sizeof(bmp)?0:-EIO;int ce=close(fd);return e ? e:ce ? -errno:0;
    }
    case AT_UI_PATH:
        ui_path(st->operand,path,sizeof(path));
        {int e=du_system_clipboard_text_set(path,strlen(path));return e ? e:ui_press(a,"29+47",150);}
    case AT_UI_HOLD: {
        if(at_key_chords(st->operand,decimal,sizeof(decimal))<0)return -EINVAL;
        int e=ui_focus(a);if(e)return e;
        uint32_t codes[6];unsigned n=0;
        for(char *p=decimal;*p && n<6;) {char *end;codes[n++]=(uint32_t)strtoul(p,&end,10);p=*end ? end+1:end;}
        unsigned pressed=0;
        for(;pressed<n;pressed++) {e=at_call(a,DESK_AT_INPUT,CIUKI_INPUT_KEY,codes[pressed],1,2000);if(e){pressed++;break;}}
        if(!e)e=ui_pointer_wait(a,(unsigned)st->number);
        while(pressed) {int r=at_call(a,DESK_AT_INPUT,CIUKI_INPUT_KEY,codes[--pressed],0,2000);if(!e)e=r;}
        return e;
    }
    case AT_UI_UISTATE: {
        uint64_t t=du_now();static struct at_widget_record r;
        for(;;) {
            if(!ui_widgets(a,&r)) {
                unsigned value=!strncmp(st->operand,"tip",3) ? r.tip:r.help;
                if(value==(unsigned)(st->operand[strlen(st->operand)-1]-'0'))return 0;
            }
            if(a->closed || elapsed_ms(t)>=AT_UI_STEP_MS)return -ETIMEDOUT;
            sleep_ms(a,100);
        }
    }
    case AT_UI_SCOPE:
        {int e=at_call(a,DESK_AT_SCOPE,!strcmp(st->operand,"begin")?0:2,0,0,2000);if(!e)ui.scope=!strcmp(st->operand,"begin");return e;}
    case AT_UI_PEER: {
        if(ui.peer_count==4)return -E2BIG;
        struct opened first=ui.o;char program[AT_ID_MAX];snprintf(program,sizeof(program),"%s",ui.program);
        int open=ui.open,have_saved=ui.have_saved,view_saved=ui.view_saved;
        int32_t saved[4];memcpy(saved,ui.saved,sizeof(saved));
        int e=ui_open(a,c,st->operand,t0);
        if(ui.open && ui.o.window && ui.o.window!=first.window && !ui.o.reused)ui.peers[ui.peer_count++]=ui.o;
        ui_session(a,first,program);ui.open=open;ui.have_saved=have_saved;ui.view_saved=view_saved;memcpy(ui.saved,saved,sizeof(saved));
        return e;
    }
    case AT_UI_ANCHOR:
        {int e=ui_selection(a,st->operand,&ui.anchor_x,&ui.anchor_y);ui.anchor_valid=!e;return e;}
    case AT_UI_DROPTO: {
        if(!ui.anchor_valid)return -EINVAL;
        int x,y;int e=ui_selection(a,strchr(st->operand,',')+1,&x,&y);if(e)return e;
        struct at_pointer p={.action=!strncmp(st->operand,"left,",5) ? ATP_DRAG:ATP_RDRAG,.dx=x-ui.anchor_x,.dy=y-ui.anchor_y};
        struct at_pointer_io io={a,ui_pointer_move,ui_pointer_button,ui_pointer_wait};ui.anchor_valid=0;
        return at_pointer_run(&p,ui.anchor_x,ui.anchor_y,&io);
    }
    case AT_UI_SETTINGS:
        if(!strcmp(st->operand,"save")) {int e=ui_settings_idle(a);return e ? e:at_settings_save(&ui_settings,profile_settings());}
        if(!strcmp(st->operand,"access")) {
            int e=ui_settings_idle(a);if(!e)e=at_settings_access(&ui_settings);
            if(!e)e=at_call(a,DESK_AT_RELOAD,1,0,0,2000);
            if(!e){sleep_ms(a,100);e=ui_settings_idle(a);}return e;
        }
        return ui_settings_restore(a);
    case AT_UI_CLIPFORMATS: {
        int e=at_call(a,DESK_AT_OBSERVE,1,ui.o.window,0,2000);
        if(e || a->payload_n<8 || desk_get32((const uint8_t *)a->payload)!=ui.o.pid)return e ? e:-EPROTO;
        struct desk_clip_wire q;
        e=du_clip_open(); if(e) return e;
        e=du_clip_query(&q);
        unsigned text=0,dib=0,oem=0,locale=0,custom=0,bitmap=0,files=0,meta=0,palette=0,private=0,ansi=0;
        if(!e) for(unsigned i=0;i<q.count && i<DESK_CLIP_LIST_MAX;i++) {
            unsigned format=q.formats[i];
            text|=format==13;dib|=format==8;oem|=format==7;locale|=format==16;custom|=format>=0xc000u;
            bitmap|=format==2;files|=format==15;meta|=format==3;palette|=format==9;private|=format==0x200;ansi|=format==1;
        }
        void *data=NULL;uint32_t bytes=0;
        if(!e && !(text && dib && oem && locale && custom && bitmap && files && meta && palette && private && ansi)) e=-EPROTO;
        if(!e) e=du_clip_get(7,&data,&bytes);
        if(!e && (bytes!=15 || memcmp(data,"CiukiFormats42",15))) e=-EIO;
        free(data);data=NULL;
        if(!e) e=du_clip_get(8,&data,&bytes);
        const uint32_t want[14]={40,2,(uint32_t)-2,0x00200001,0,16,0,0,0,0,0xff,0xff00,0xff0000,0xffffff};
        if(!e && (bytes!=sizeof(want) || memcmp(data,want,sizeof(want)))) e=-EIO;
        free(data);int ce=du_clip_close();if(!e)e=ce;
        if(!e) mark("formats",c->id,"text=1 unicode=1 dib=1 bitmap=1 oem=1 files=1 metafile=1 palette=1 private=1 registered=1 delayed=1");
        return e;
    }
    case AT_UI_CLIPIMAGE: {
        int e=du_clip_open();if(e)return e;
        void *data=NULL;uint32_t bytes=0;
        e=du_clip_get(DESK_CF_DIB,&data,&bytes);
        struct winstate ws={0};
        if(!e && !strcmp(st->operand,"window")) e=window_state(a,ui.o.window,&ws);
        unsigned width=0,height=0;
        if(!e && !strcmp(st->operand,"screen")) {
            e=at_call(a,DESK_AT_TARGET,ATP_CAPTION,ui.o.window,0,2000);
            if(!e && a->payload_n==16) {width=desk_get32((const uint8_t *)a->payload+8);height=desk_get32((const uint8_t *)a->payload+12);}
            else if(!e)e=-EPROTO;
        } else {width=(unsigned)ws.w;height=(unsigned)ws.h;}
        if(!e) {
            int32_t w=bytes>=40 ? (int32_t)desk_get32((const uint8_t *)data+4):0;
            int32_t h=bytes>=40 ? (int32_t)desk_get32((const uint8_t *)data+8):0;
            if(w!=(int32_t)width || (h!=(int32_t)height && h!=-(int32_t)height) || !width || !height) e=-EPROTO;
        }
        free(data);int ce=du_clip_close();return e ? e:ce;
    }
    case AT_UI_POINTER: {
        struct at_pointer p;if(at_pointer_parse(st->operand,&p))return -EINVAL;
        int e=ui_pointer(a,st->operand);
        if(e==-ENOENT && (p.target==ATP_NETWORK || p.target==ATP_POWER || p.target==ATP_MEDIA)) {
            at_set_reason(c,p.target==ATP_NETWORK ? "network_tray_unavailable":p.target==ATP_POWER ? "battery_tray_unavailable":"removable_tray_unavailable");return 1;
        }
        return e;
    }
    case AT_UI_OBSERVE: {
        uint64_t t=du_now();
        for(;;) {
            unsigned subtype=(!strncmp(st->operand,"networkopen=",12) || !strncmp(st->operand,"poweropen=",10) || !strncmp(st->operand,"mediaopen=",10) || !strncmp(st->operand,"powertip=",9) || !strncmp(st->operand,"mediatip=",9) || !strncmp(st->operand,"dragmenu=",9) || !strncmp(st->operand,"dragactive=",11)) ? 3:
                !strncmp(st->operand,"wallmode=",9) || !strncmp(st->operand,"pattern=",8) || !strncmp(st->operand,"scratchwall=",12) ? 2:
                !strncmp(st->operand,"at_min=",7) || !strncmp(st->operand,"at_max=",7) || !strncmp(st->operand,"bounded=",8) ? 4:
                !strncmp(st->operand,"placement=",10) ? 5:
                !strncmp(st->operand,"systemicons=",12) ? 6:
                !strncmp(st->operand,"effect=",7) || !strncmp(st->operand,"dragimage=",10) ? 7:
                !strncmp(st->operand,"sticky=",7) || !strncmp(st->operand,"filter=",7) || !strncmp(st->operand,"toggle=",7) || !strncmp(st->operand,"mouse=",6) || !strncmp(st->operand,"contrast=",9) ? 8:0;
            int e=at_call(a,DESK_AT_OBSERVE,subtype,ui.o.window,0,2000);
            if(e) return e;
            char pattern[AT_UI_OPERAND+3]; snprintf(pattern,sizeof(pattern),"%s ",st->operand);
            char observed[DESK_AT_PAYLOAD_MAX+2]; snprintf(observed,sizeof(observed),"%s ",a->payload);
            const char *match=strstr(observed,pattern);
            if(match && (match==observed || match[-1]==' ')) return 0;
            if(a->closed || elapsed_ms(t)>=AT_UI_STEP_MS) return -ETIMEDOUT;
            sleep_ms(a,100);
        }
    }
    case AT_UI_SHELLKEYS:
        if(at_key_chords(st->operand,decimal,sizeof(decimal))<0) return -EINVAL;
        { unsigned sent=0; int e=send_chords(a,decimal,&sent); if(!e) sleep_ms(a,150); return e; }
    case AT_UI_KEYS:
        if (at_key_chords(st->operand, decimal, sizeof(decimal)) < 0) return -EINVAL;
        return ui_press(a, decimal, 150);
    case AT_UI_TYPE:
        sleep_ms(a, AT_UI_TYPE_GAP_MS);   /* an earlier type-ahead run has ended */
        if (at_type_chords(st->operand, decimal, sizeof(decimal)) < 0) return -EINVAL;
        return ui_press(a, decimal, 150);
    case AT_UI_ALT: case AT_UI_LETTER: case AT_UI_SHELLLETTER: {
        const char *label = ui_translate(st->operand);
        int code = at_char_code((int)at_label_mnemonic(label));
        if (code < 0) { at_figure(c->figures, sizeof(c->figures), "label", label); return -EINVAL; }
        snprintf(decimal, sizeof(decimal), st->verb == AT_UI_ALT ? "56+%d" : "%d", code);
        if(st->verb==AT_UI_SHELLLETTER) {unsigned sent=0;int e=send_chords(a,decimal,&sent);if(!e)sleep_ms(a,300);return e;}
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
/* The crash writer runs off the desktop thread. Never remove or reuse its
 * scratch directory while a previous write still owns it. */
static int ui_fault_idle(struct app *a)
{
    uint64_t t=du_now();
    do {
        int e=at_call(a,DESK_AT_OBSERVE,9,0,0,2000);if(e)return e;
        if(!strcmp(a->payload,"faultio=0"))return 0;
        sleep_ms(a,50);
    } while(elapsed_ms(t)<AT_UI_STEP_MS);
    return -ETIMEDOUT;
}
static unsigned check_ui(struct app *a, struct at_check *c, uint64_t t0)
{
    unsigned status = AT_PASS;
    char error[80];
    int count = at_ui_parse(c->steps, ui_steps, AT_UI_STEPS, error, sizeof(error));
    if (count < 0) { fail(c, &status, "bad_steps", 0); return status; }
    memset(&ui, 0, sizeof(ui));
    ui.media.drive=-1;
    snprintf(ui.scratch,sizeof(ui.scratch),"%s",AT_SCRATCH_DIR);
    (void)mkdir(AT_REPORT_DIR, 0777);
    if(ui_fault_idle(a)) {fail(c,&status,"fault_io_busy",0);return status;}
    ui_remove_tree(AT_SCRATCH_DIR, 0);   /* the leftover of an interrupted run: the folder belongs to the self-test */
    if (mkdir(AT_SCRATCH_DIR, 0777)) { fail(c, &status, "scratch_refused", -errno); return status; }
    int done = 0, skipped = 0;
    for (; done < count && status == AT_PASS && !a->closed; done++) {
        const struct at_ui_step *st = &ui_steps[done];
        if (!ui_media_current(&ui.media)) { fail(c,&status,"media_changed",0); break; }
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
    if(a->closed && !skipped && status==AT_PASS)fail(c,&status,"cancelled",-ECANCELED);
    int was_closed=a->closed;a->closed=0;a->cleaning=1;
    int input_failed=ui_pointer_button(a,1,0)!=0;
    input_failed|=ui_pointer_button(a,2,0)!=0;
    input_failed|=ui_modifiers(a,0)!=0;
    if(input_failed)fail(c,&status,"input_release",-EIO);
    /* Restore the owner's settings before a slow/unresponsive fixture can
     * consume the desktop's cancellation grace period. */
    int rollback_failed=0,orphan=input_failed;
    if(ui_settings.active || ui_settings_reload) {
        int e=ui_settings_restore(a);
        if(e) {fail(c,&status,"settings_restore",e);rollback_failed=1;}
    }
    at_figure_u(c->figures, sizeof(c->figures), "steps", (unsigned long long)done);
    /* Cleanup, whatever happened: the session ends as a user ends it (End
     * Task, which also answers "not responding"), then the folder goes. */
    if (ui.open && windows(a) >= 0 && find_window(a, ui.o.window) >= 0) {
        /* A failed step may have left a menu, an inline name editor or a
         * dialog open: Escape twice, as a user backs out, then End Task; a
         * second End Task opens "not responding", which close_program answers. */
        if (status != AT_PASS || skipped) { (void)ui_press(a, "1", 300); (void)ui_press(a, "1", 300); }
        if (close_program(a, c, &ui.o, 8000) && close_program(a, c, &ui.o, 8000)) {
            fail(c, &status, "cleanup_close", 0);orphan=1;
        }
    }
    for(unsigned k=0;k<ui.peer_count;k++) if(close_program(a,c,&ui.peers[k],8000)){fail(c,&status,"peer_cleanup",0);orphan=1;}
    if(ui_observer_cleanup(&ui.o)) {fail(c,&status,"observer_cleanup",0);orphan=1;}
    for(unsigned k=0;k<ui.peer_count;k++)if(ui_observer_cleanup(&ui.peers[k])) {fail(c,&status,"observer_cleanup",0);orphan=1;}
    if(ui.scope) {int e=at_call(a,DESK_AT_SCOPE,2,0,0,2000);if(e) {fail(c,&status,"scope_cleanup",e);orphan=1;}ui.scope=0;}
    ui.open = 0;
    (void)ui_pointer_button(a,1,0); (void)ui_pointer_button(a,2,0);
    if (ui.clipboard) {
        int e = du_clip_open();
        if (!e) { e = du_clip_empty(); int ce = du_clip_close(); if (!e) e = ce; }
        if (e) fail(c, &status, "clipboard_cleanup", e);
    }
    int fault_busy=ui_fault_idle(a);
    if(fault_busy) {fail(c,&status,"fault_io_busy",fault_busy);orphan=1;}
    if (!fault_busy && ui_media_current(&ui.media)) ui_remove_tree(ui.scratch, 0);
    struct stat st;
    if (!ui_media_current(&ui.media)) {
        fail(c,&status,"media_changed",0); at_figure(c->figures,sizeof(c->figures),"scratch_left","1");
    } else if (!stat(ui.scratch, &st) || errno!=ENOENT) {
        at_figure(c->figures, sizeof(c->figures), "scratch_left", "1");
        fail(c,&status,"scratch_cleanup_failed",0);
    }
    a->cleaning=0;a->closed|=was_closed|rollback_failed|orphan;
    return skipped && status == AT_PASS ? AT_SKIP : status;
}
