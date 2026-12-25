/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <stdarg.h>
#include <sys/stat.h>
#include "../../../apps/regedit/regedit.h"
#include "../../../apps/regedit/windows.h"
#include <ciuki/devices.h>
#include "acc_test.h"
#include "device_fixture.h"
static unsigned device_calls, quits;
static void host_quit(void *host) { ++*(unsigned *)host; }
int ciuki_devices(struct ciuki_devices_info *s) { device_calls++;device_fixture(s);return 0; }
static void action(struct re_app *a, int id)
{
    struct du_event e = {.type = DU_EV_ACTIVATE, .id = id}; re_event(a->ui, &e, a);
}
static void input(struct re_app *a, int id, const char *text)
{
    assert(du_dialog_id(a->ui) == id);
    /* The real toolkit emits DU_EV_DIALOG with a copied edit field. */
    du_set_text(&a->ui->dialog.items[2], text); at_tap(a->ui, DU_KEY_ENTER);
}
static void approve(struct re_app *a, int yes)
{
    assert(du_dialog_id(a->ui) == RE_CONFIRM);
    struct du_rect box = du_dialog_button(a->ui, yes ? 0 : 1); at_click(a->ui, box.x + box.w / 2, box.y + box.h / 2);
}
static void pick_value(struct re_app *a, const char *name)
{
    for (unsigned i = 0; i < a->value_count; i++) if (!strcmp(a->values[i].info.name, name)) { a->value_selected = i; du_get(a->ui, RE_VALUES)->active = i; du_focus(a->ui, RE_VALUES); return; }
    assert(!"value not listed");
}
static void dismiss(struct re_app *a) { at_tap(a->ui, DU_KEY_ESC); assert(!du_dialog_id(a->ui)); }
/* fx-rtfm round 3 (XF-5): the Windows 98 command line, as the area self-test's xf.reg_cmdline drives it. */
static int cmd(const char *directory, int expect_action, ...)
{
    char *argv[12] = {"regedit"}; int argc = 1; va_list ap; va_start(ap, expect_action);
    for (const char *s; (s = va_arg(ap, const char *));) argv[argc++] = (char *)s;
    va_end(ap);
    struct re_cmd c; int parsed = re_cmd_parse(argc, argv, &c);
    assert(c.action == expect_action); (void)parsed;
    return c.action == RE_CMD_GUI ? -100 : re_cmd_run(&c, directory);
}
static char *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb"); if (!f) return NULL;
    char *b = malloc(65536); assert(b); *n = fread(b, 1, 65535, f); b[*n] = 0; fclose(f); return b;
}
static void spit(const char *path, const void *data, size_t n)
{ FILE *f = fopen(path, "wb"); assert(f && fwrite(data, 1, n, f) == n && !fclose(f)); }
static void cmdline_tests(const char *directory)
{
    char seed[600], out[600], back[600], gone[600], mixed[600], wide[600], files[560]; size_t n1, n2;
    snprintf(files, sizeof(files), "%s-files", directory); assert(!mkdir(files, 0700));   /* libreg never writes into its own folder */
    snprintf(seed, sizeof(seed), "%s/seed.reg", files); snprintf(out, sizeof(out), "%s/out.reg", files);
    snprintf(back, sizeof(back), "%s/back.reg", files); snprintf(gone, sizeof(gone), "%s/gone.reg", files);
    snprintf(mixed, sizeof(mixed), "%s/mixed.reg", files); snprintf(wide, sizeof(wide), "%s/wide.reg", files);
    /* no command line (or only the launcher's own arguments): the window */
    assert(cmd(directory, RE_CMD_GUI, NULL) == -100 && cmd(directory, RE_CMD_GUI, "--channel-fd=3", NULL) == -100);
    assert(cmd(directory, RE_CMD_USAGE, "/?", NULL) == 0 && cmd(directory, RE_CMD_USAGE, "/Q", NULL) == 2);
    assert(cmd(directory, RE_CMD_CREATE, "/C", seed, NULL) == 2);   /* never replaces the registry */
    assert(cmd(directory, RE_CMD_USAGE, "/S", NULL) == 2 && cmd(directory, RE_CMD_USAGE, "/E", NULL) == 2);
    assert(cmd(directory, RE_CMD_USAGE, "/E", out, "Desktop\\A", "extra", NULL) == 2);
    /* the seed (CiukiOS text), imported silently; a native path beginning with '/' is a file, not a switch */
    const char text[] = "[Desktop\\AreaTestXF5\\Source]\r\nprobe = 1234\r\n";
    spit(seed, text, sizeof(text) - 1);
    assert(re_cmd_file_root(seed) == 1);
    assert(cmd(directory, RE_CMD_IMPORT, "/S", seed, NULL) == 0);
    struct reg_root *r = reg_open_root_at("Desktop", directory); int32_t v = 0;
    assert(r && !reg_get_int32(r, "Desktop\\AreaTestXF5\\Source", "probe", &v) && v == 1234);
    /* export: REGEDIT4, the CiukiOS exchange prefix, the DWORD; then delete and import back to the same bytes */
    assert(cmd(directory, RE_CMD_EXPORT, "/s", "/e", out, "Desktop\\AreaTestXF5", NULL) == 0);
    char *a = slurp(out, &n1); assert(a && !strncmp(a, "REGEDIT4\r\n\r\n", 12));
    assert(strstr(a, "[HKEY_LOCAL_MACHINE\\SOFTWARE\\CiukiOS\\Desktop\\AreaTestXF5\\Source]") && strstr(a, "\"probe\"=dword:000004d2"));
    assert(re_cmd_file_root(out) == 1);
    assert(cmd(directory, RE_CMD_DELETE, "/S", "/D", "Desktop\\AreaTestXF5", NULL) == 0);
    assert(reg_get_int32(r, "Desktop\\AreaTestXF5\\Source", "probe", &v) && errno == ENOENT);
    assert(cmd(directory, RE_CMD_EXPORT, "/S", "/E", gone, "Desktop\\AreaTestXF5", NULL) == 1 && access(gone, F_OK));
    assert(cmd(directory, RE_CMD_DELETE, "/S", "/D", "Desktop\\AreaTestXF5", NULL) == 1);   /* already gone */
    assert(cmd(directory, RE_CMD_IMPORT, "-s", out, NULL) == 0);
    assert(!reg_get_int32(r, "Desktop\\AreaTestXF5\\Source", "probe", &v) && v == 1234);
    assert(cmd(directory, RE_CMD_EXPORT, "/S", "/E", back, "Desktop\\AreaTestXF5", NULL) == 0);
    char *b = slurp(back, &n2); assert(b && n1 == n2 && !memcmp(a, b, n1));
    free(a); free(b);
    /* refusals: a root, an unknown root, no regpath, a file naming two roots, a missing file, a CREG-less hive */
    assert(cmd(directory, RE_CMD_DELETE, "/S", "/D", "Desktop", NULL) == 1);
    assert(cmd(directory, RE_CMD_DELETE, "/S", "/D", "Nowhere\\X", NULL) == 1);
    assert(cmd(directory, RE_CMD_EXPORT, "/S", "/E", gone, NULL) == 1 && access(gone, F_OK));
    const char two[] = "REGEDIT4\r\n\r\n[HKEY_LOCAL_MACHINE\\SOFTWARE\\CiukiOS\\Desktop\\X]\r\n\r\n[HKEY_LOCAL_MACHINE\\SOFTWARE\\CiukiOS\\Programs\\Y]\r\n";
    spit(mixed, two, sizeof(two) - 1);
    assert(re_cmd_file_root(mixed) == -EINVAL && cmd(directory, RE_CMD_IMPORT, "/S", mixed, NULL) == 1);
    assert(cmd(directory, RE_CMD_IMPORT, "/S", gone, NULL) == 1);
    /* Registry Editor 5.00 (UTF-16LE): the root from its section headers; a Windows key goes to System */
    const char five[] = "Windows Registry Editor Version 5.00\r\n\r\n[HKEY_CURRENT_USER\\Software\\AreaTestXF5]\r\n";
    unsigned char utf16[256] = {0xff, 0xfe}; size_t w = 2;
    for (size_t k = 0; k + 1 < sizeof(five); k++) { utf16[w++] = (unsigned char)five[k]; utf16[w++] = 0; }
    spit(wide, utf16, w);
    assert(re_cmd_file_root(wide) == 0);
    assert(cmd(directory, RE_CMD_IMPORT, "/S", wide, NULL) == 0);
    struct reg_root *system = reg_open_root_at("System", directory); char name[64];
    assert(system && !reg_enum_keys(system, "System\\HKEY_CURRENT_USER\\Software", 0, name, sizeof(name)) && !strcmp(name, "AreaTestXF5"));
    assert(cmd(directory, RE_CMD_DELETE, "/S", "/D", "System\\HKEY_CURRENT_USER", "Desktop\\AreaTestXF5", NULL) == 0);
    reg_close_root(system); reg_close_root(r);
    unlink(seed); unlink(out); unlink(back); unlink(mixed); unlink(wide); rmdir(files);
    puts("PASS fx-rtfm round 3 REGEDIT command line: /S import, /E REGEDIT4 export, /D delete, the round trip byte-identical, /C and bad switches refused, roots from the file");
}
/* fx-rtfm round 4: inside a desktop session REGEDIT file.reg confirms and reports in message boxes (KB 310516),
 * /S shows none, and without a desktop (no box can be shown) nothing is asked and the messages go to the console. */
struct box_log { int kinds[8]; char texts[8][700]; unsigned count; int answer, unavailable; };
static int record_box(void *ctx, int kind, const char *text)
{
    struct box_log *l = ctx;
    if (l->unavailable) return -1;
    assert(l->count < 8); l->kinds[l->count] = kind; snprintf(l->texts[l->count++], sizeof(l->texts[0]), "%s", text);
    return kind == RE_BOX_QUESTION ? l->answer : 0;
}
static int boxed(const char *directory, struct box_log *l, ...)
{
    char *argv[12] = {"regedit"}; int argc = 1; va_list ap; va_start(ap, l);
    for (const char *s; (s = va_arg(ap, const char *));) argv[argc++] = (char *)s;
    va_end(ap);
    struct re_cmd c; (void)re_cmd_parse(argc, argv, &c);
    c.box = record_box; c.box_ctx = l;
    return re_cmd_run(&c, directory);
}
static int answered;
static void answer_event(struct du_ui *u, const struct du_event *e, void *ctx)
{ (void)u; (void)ctx; if (e->type == DU_EV_DIALOG && e->id == 7) answered = e->index; }
static void box_tests(const char *directory)
{
    char files[560], seed[600], gone[600], expect[800];
    snprintf(files, sizeof(files), "%s-boxes", directory); assert(!mkdir(files, 0700));
    snprintf(seed, sizeof(seed), "%s/merge.reg", files); snprintf(gone, sizeof(gone), "%s/missing.reg", files);
    const char text[] = "REGEDIT4\r\n\r\n[HKEY_LOCAL_MACHINE\\SOFTWARE\\CiukiOS\\Desktop\\AreaTestMerge]\r\n\"probe\"=dword:00000007\r\n";
    spit(seed, text, sizeof(text) - 1);
    struct reg_root *r = reg_open_root_at("Desktop", directory); int32_t v = 0; assert(r);
    /* the launcher's channel is kept for the window; a bad one is ignored */
    struct re_cmd c; char *args[] = {"regedit", "--channel-fd=9", seed}; assert(!re_cmd_parse(3, args, &c) && c.channel == 9 && c.count == 1);
    char *bad[] = {"regedit", seed, "--channel-fd=999"}; assert(!re_cmd_parse(3, bad, &c) && c.channel == 3 && c.count == 1);
    /* No: the file is left alone, nothing else is shown, not a failure */
    struct box_log l = {.answer = 0};
    assert(boxed(directory, &l, seed, NULL) == 0 && l.count == 1 && l.kinds[0] == RE_BOX_QUESTION);
    snprintf(expect, sizeof(expect), "Are you sure you want to add the information in %s to the registry?", seed);
    assert(!strcmp(l.texts[0], expect));
    assert(reg_get_int32(r, "Desktop\\AreaTestMerge", "probe", &v) && errno == ENOENT);
    /* Yes: merged, then the completion box with the path as given */
    l = (struct box_log){.answer = 1};
    assert(boxed(directory, &l, seed, NULL) == 0 && l.count == 2 && l.kinds[1] == RE_BOX_INFO);
    snprintf(expect, sizeof(expect), "Information in %s has been successfully entered into the registry.", seed);
    assert(!strcmp(l.texts[1], expect) && !reg_get_int32(r, "Desktop\\AreaTestMerge", "probe", &v) && v == 7);
    assert(!reg_delete(r, "Desktop\\AreaTestMerge", NULL));
    /* /S: no box at all */
    l = (struct box_log){.answer = 0};
    assert(boxed(directory, &l, "/S", seed, NULL) == 0 && l.count == 0 && !reg_get_int32(r, "Desktop\\AreaTestMerge", "probe", &v));
    assert(!reg_delete(r, "Desktop\\AreaTestMerge", NULL));
    /* a missing file: asked, then the Windows 98 error box; two files: each asked on its own */
    l = (struct box_log){.answer = 1};
    assert(boxed(directory, &l, gone, seed, NULL) == 1 && l.count == 4);
    assert(l.kinds[0] == RE_BOX_QUESTION && l.kinds[1] == RE_BOX_ERROR && l.kinds[2] == RE_BOX_QUESTION && l.kinds[3] == RE_BOX_INFO);
    snprintf(expect, sizeof(expect), "Cannot import %s: Error opening the file. There may be a disk or file system error.", gone);
    assert(!strcmp(l.texts[1], expect) && !reg_get_int32(r, "Desktop\\AreaTestMerge", "probe", &v));
    /* other actions report failures in a box too */
    l = (struct box_log){.answer = 1};
    assert(boxed(directory, &l, "/D", "Desktop\\NoSuchKeyAtAll", NULL) == 1 && l.count == 1 && l.kinds[0] == RE_BOX_ERROR);
    assert(strstr(l.texts[0], "Cannot delete Desktop\\NoSuchKeyAtAll"));
    assert(!reg_delete(r, "Desktop\\AreaTestMerge", NULL));
    /* no desktop: nothing asked, merged, the message on standard output */
    l = (struct box_log){.unavailable = 1};
    assert(boxed(directory, &l, seed, NULL) == 0 && l.count == 0 && !reg_get_int32(r, "Desktop\\AreaTestMerge", "probe", &v) && v == 7);
    assert(!reg_delete(r, "Desktop\\AreaTestMerge", NULL));
    reg_close_root(r); unlink(seed); rmdir(files);
    /* The message box as the program's only window (libdeskui du_message_main): the canvas is its client area,
     * the frame (caption, borders) lies outside it, the buttons inside; Esc answers No, Enter the default Yes. */
    const char *const yes_no[] = {"&Yes", "&No"}; int w = 0, h = 0;
    assert(!du_message_client_size("Registry Editor", expect, DU_DLG_ICON_QUESTION, yes_no, 2, &w, &h) && w >= 300 && h >= 60);
    uint32_t *px = calloc((size_t)w * (size_t)h, 4); struct du_ui *mu = calloc(1, sizeof(*mu)); assert(px && mu);
    du_init(mu, px, w, h); mu->event = answer_event;
    for (int key = 0; key < 2; key++) {
        du_message_main(mu, 7, "Registry Editor", expect, DU_DLG_ICON_QUESTION, yes_no, 2, 0, 1);
        const struct du_rect box = mu->dialog.box;
        assert(box.x == -DESK_FRAME_BORDER && box.y == -DESK_FRAME_TITLE && box.w == w + 2 * DESK_FRAME_BORDER);
        assert(box.h == h + DESK_FRAME_TITLE + DESK_FRAME_BORDER && !mu->dialog_owned);
        du_render(mu);
        for (unsigned b = 0; b < 2; b++) {
            struct du_rect button = du_dialog_button(mu, b);
            assert(button.x >= 0 && button.y >= 0 && button.x + button.w <= w && button.y + button.h <= h);
        }
        assert(px[0] == DU_FACE && px[w - 1] == DU_FACE && px[(size_t)(h - 1) * (size_t)w] == DU_FACE);   /* no caption or border inside */
        answered = -1; at_tap(mu, key ? DU_KEY_ENTER : DU_KEY_ESC);
        assert(answered == (key ? 0 : 1) && !du_dialog_id(mu));
    }
    free(mu); free(px);
    puts("PASS fx-rtfm round 4 REGEDIT message boxes: confirmation (No leaves the file alone), completion and error boxes, /S silent, console without a desktop, the box as the only window");
}
int main(int argc, char **argv)
{
    assert(argc == 2); struct re_app *a = calloc(1, sizeof(*a)); struct du_ui *u = calloc(1, sizeof(*u));
    uint32_t *pixels = calloc(RE_WIDTH * RE_HEIGHT, 4); assert(a && u && pixels);
    du_init(u, pixels, RE_WIDTH, RE_HEIGHT); assert(!re_attach(a, u, argv[1]));
    assert(du_get(u, RE_TREE)->count == 9); /* five roots + Hardware children */
    du_render(u);
    du_tick(u,2000000000ull); assert(!u->dirty);
    du_message(u,RE_ERROR,"Question","Unchanged",0,NULL,0,0,0); du_render(u);
    du_tick(u,4000000000ull); assert(!u->dirty); du_dialog_close(u);
    action(a, RE_NEW_KEY); input(a, RE_NAME, "Test"); approve(a, 0);
    assert(re_select(a, "System\\Test") && errno == ENOENT);
    action(a, RE_NEW_KEY); input(a, RE_NAME, "Test"); approve(a, 1); assert(!re_select(a, "System\\Test"));
    action(a, RE_NEW_STRING); input(a, RE_NAME, "message"); input(a, RE_DATA, "\"hello\"");
    uint64_t g = reg_generation(a->roots[0]); approve(a, 0); assert(reg_generation(a->roots[0]) == g && !a->value_count);
    action(a, RE_NEW_STRING); input(a, RE_NAME, "message"); input(a, RE_DATA, "\"hello\""); approve(a, 1); assert(a->value_count == 1);
    /* Selection through the actual list/tree widgets, not synthetic app state. */
    struct du_widget *values = du_get(u, RE_VALUES); struct du_rect label = du_list_label(values, 0);
    at_click(u, label.x + 3, label.y + 6); assert(du_focused(u) == RE_VALUES);
    action(a, RE_EDIT); input(a, RE_DATA, "\"changed\""); approve(a, 1);
    char text[128]; size_t n = sizeof(text); assert(!reg_get_string(a->roots[0], "System\\Test", "message", text, &n) && !strcmp(text, "changed"));
    assert(!re_find(a, "CHANGED", 0) && a->value_selected == 0 && !strcmp(a->nodes[a->selected].path, "System\\Test"));
    action(a, RE_NEW_INT); input(a, RE_NAME, "count"); input(a, RE_DATA, "-12"); approve(a, 1);
    action(a, RE_NEW_BOOL); input(a, RE_NAME, "enabled"); input(a, RE_DATA, "true"); approve(a, 1);
    action(a, RE_NEW_BINARY); input(a, RE_NAME, "bytes"); input(a, RE_DATA, "hex:00ff"); approve(a, 1); assert(a->value_count == 4);
    /* Bad literals report an error without changing the persisted generation. */
    g = reg_generation(a->roots[0]); action(a, RE_NEW_INT); input(a, RE_NAME, "bad"); input(a, RE_DATA, "2147483648"); approve(a, 1);
    assert(du_dialog_id(u) == RE_ERROR && reg_generation(a->roots[0]) == g); dismiss(a);
    /* File dialog completion: exercise production routing with a host file path,
     * since the guest /Documents volume is not mounted on the host. */
    size_t cap = strlen(argv[1]) + 32; char *file = malloc(cap); assert(file); char *slash = strrchr(argv[1], '/'); assert(slash);
    snprintf(file, cap, "%.*s/export.reg", (int)(slash - argv[1]), argv[1]);
    action(a, RE_EXPORT); assert(du_dialog_id(u) == RE_FILE); du_dialog_close(u);
    struct du_event event = {.type = DU_EV_DIALOG, .id = RE_FILE, .index = 0, .text = file}; re_event(u, &event, a);
    assert(!access(file, F_OK));
    values = du_get(u, RE_VALUES); label = du_list_label(values, 0); at_click(u, label.x + 3, label.y + 6);
    action(a, RE_DELETE); approve(a, 0); assert(a->value_count == 4);
    action(a, RE_DELETE); approve(a, 1); assert(a->value_count == 3);
    action(a, RE_IMPORT); assert(du_dialog_id(u) == RE_FILE); du_dialog_close(u); re_event(u, &event, a); approve(a, 0); assert(a->value_count == 3);
    action(a, RE_IMPORT); assert(du_dialog_id(u) == RE_FILE); du_dialog_close(u); re_event(u, &event, a); approve(a, 1); assert(a->value_count == 4);
    assert(du_dialog_id(u) == RE_DONE); dismiss(a);   /* Windows 98: "Information in <file> has been successfully entered into the registry." */
    /* fx-area-accessories: Rename, Copy Key Name, View > Status Bar, context menus, Registry > Exit, Find Next. */
    struct reg_root *r0 = a->roots[0]; char exact[REG_NAME_BYTES + 1];
    assert(!reg_create_key(r0, "System\\Test\\Sub") && !reg_set_string(r0, "System\\Test\\Sub", "inner", "x") && !re_refresh(a));
    assert(!reg_create_key(r0, "System\\Other") && !re_refresh(a));
    assert(!re_select(a, "System\\Test")); du_focus(u, RE_TREE);
    action(a, RE_COPY_KEY); assert(!strcmp(du_clipboard_get(), "System\\Test"));
    action(a, RE_RENAME); input(a, RE_NAME, "Renamed");
    assert(re_select(a, "System\\Test") && errno == ENOENT && !re_select(a, "System\\Renamed") && a->value_count == 4);
    n = sizeof(text); assert(!reg_get_string(r0, "System\\Renamed\\Sub", "inner", text, &n) && !strcmp(text, "x"));
    n = sizeof(text); assert(!reg_get_string(r0, "System\\Renamed", "message", text, &n) && !strcmp(text, "changed"));
    action(a, RE_RENAME); input(a, RE_NAME, "RENAMED");   /* a change of case only */
    for (unsigned i = 0; !reg_enum_keys(r0, "System", i, exact, sizeof(exact)); i++) if (reg_name_equal(exact, "renamed")) break;
    assert(!strcmp(exact, "RENAMED") && !re_select(a, "System\\Renamed\\Sub"));
    assert(!re_select(a, "System\\RENAMED")); du_focus(u, RE_TREE);
    action(a, RE_RENAME); input(a, RE_NAME, "Other");   /* the name is taken: nothing changes */
    assert(du_dialog_id(u) == RE_ERROR); dismiss(a);
    assert(!re_select(a, "System\\RENAMED\\Sub") && !re_select(a, "System\\Other") && !re_select(a, "System\\RENAMED"));
    action(a, RE_RENAME); input(a, RE_NAME, "bad\\name"); assert(du_dialog_id(u) == RE_ERROR); dismiss(a);
    action(a, RE_RENAME); input(a, RE_NAME, "Test"); assert(!re_select(a, "System\\Test\\Sub"));
    /* Values: Rename keeps the type and data; an existing name and the (Default) value are refused. */
    assert(!re_select(a, "System\\Test")); pick_value(a, "count");
    assert(!(a->edit_menu[7].flags & DU_ITEM_DISABLED));
    action(a, RE_RENAME); input(a, RE_NAME, "total");
    int32_t count = 0; assert(!reg_get_int32(r0, "System\\Test", "total", &count) && count == -12);
    assert(reg_get_int32(r0, "System\\Test", "count", &count) && errno == ENOENT && a->value_count == 4);
    assert(a->value_selected < a->value_count && !strcmp(a->values[a->value_selected].info.name, "total"));
    action(a, RE_RENAME); input(a, RE_NAME, "message"); assert(du_dialog_id(u) == RE_ERROR); dismiss(a);
    assert(!reg_get_int32(r0, "System\\Test", "total", &count));
    action(a, RE_RENAME); input(a, RE_NAME, "TOTAL");
    for (unsigned i = 0; i < a->value_count; i++) if (reg_name_equal(a->values[i].info.name, "total")) assert(!strcmp(a->values[i].info.name, "TOTAL"));
    assert(!reg_get_int32(r0, "System\\Test", "total", &count) && count == -12 && a->value_count == 4);
    action(a, RE_RENAME); input(a, RE_NAME, "count");
    assert(!reg_create_key(r0, "System\\DefTest") && !reg_set_text(r0, "System\\DefTest", "", "\"d\"") && !re_refresh(a));
    assert(!re_select(a, "System\\DefTest")); a->value_selected = 0; du_focus(u, RE_VALUES);
    assert(a->edit_menu[7].flags & DU_ITEM_DISABLED);
    action(a, RE_RENAME); assert(du_dialog_id(u) == RE_ERROR); dismiss(a);
    assert(!reg_delete(r0, "System\\DefTest", NULL) && !reg_delete(r0, "System\\Other", NULL) && !re_refresh(a));
    /* Rename a root is refused (menu item disabled, command reports it). */
    assert(!re_select(a, "System")); du_focus(u, RE_TREE); du_render(u);
    action(a, RE_RENAME); assert(du_dialog_id(u) == RE_ERROR); dismiss(a);
    /* View > Status Bar hides the bar and gives its row to the lists. */
    assert(!re_select(a, "System\\Test")); struct du_widget *status = du_get(u, RE_STATUS), *list = du_get(u, RE_VALUES); int h0 = list->box.h;
    assert(a->status_visible && (a->view_menu[0].flags & DU_ITEM_CHECKED));
    action(a, RE_STATUS_BAR); assert(!a->status_visible && status->hidden && list->box.h == h0 + 22 && !(a->view_menu[0].flags & DU_ITEM_CHECKED));
    du_render(u); action(a, RE_STATUS_BAR); assert(a->status_visible && !status->hidden && list->box.h == h0);
    /* Context menus: a key (7 entries), a value (3), the empty list (4). */
    event = (struct du_event){.type = DU_EV_CONTEXT, .id = RE_TREE, .index = 0, .x = 20, .y = 60}; re_event(u, &event, a);
    assert(u->popup_count == 7 && u->popup[0].id == RE_TOGGLE && u->popup[5].id == RE_RENAME && (u->popup[5].flags & DU_ITEM_DISABLED));
    du_popups_close(u);
    assert(!re_select(a, "System\\Test"));
    event = (struct du_event){.type = DU_EV_CONTEXT, .id = RE_VALUES, .index = 0, .x = 200, .y = 80}; re_event(u, &event, a);
    assert(u->popup_count == 3 && u->popup[0].id == RE_EDIT && u->popup[2].id == RE_RENAME && !(u->popup[2].flags & DU_ITEM_DISABLED)); du_popups_close(u);
    event = (struct du_event){.type = DU_EV_CONTEXT, .id = RE_VALUES, .index = -1, .x = 200, .y = 300}; re_event(u, &event, a);
    assert(u->popup_count == 4 && u->popup[0].id == RE_NEW_STRING && u->popup[3].id == RE_NEW_BINARY); du_popups_close(u);
    /* Find Next with nothing to find opens Find; Exit asks the host to close the window. */
    a->search[0] = 0; action(a, RE_NEXT); assert(du_dialog_id(u) == RE_SEARCH); dismiss(a);
    a->quit = host_quit; a->host = &quits; action(a, RE_EXIT); assert(quits == 1);
    assert(!reg_delete(r0, "System\\Test\\Sub", NULL) && !re_refresh(a));   /* the later checks expect the pre-rename tree shape */
    assert(!re_select(a, "System\\Test")); event = (struct du_event){.type = DU_EV_DIALOG, .id = RE_FILE, .index = 0, .text = file};
    /* Poll follows writes from an owning app, and preserves tree selection. */
    struct reg_root *other = reg_open_root_at("System", argv[1]); assert(other);
    assert(!reg_set_bool(other, "System\\Test", "external", 1)); reg_close_root(other);
    du_render(u);
    event = (struct du_event){.type = DU_EV_TICK, .id = RE_POLL}; re_event(u, &event, a); assert(a->value_count == 5 && u->dirty);
    assert(!re_select(a, "Hardware\\PCI\\00:05.0")); assert(a->edit_menu[0].flags & DU_ITEM_DISABLED);
    action(a, RE_NEW_KEY); assert(du_dialog_id(u) == RE_ERROR); dismiss(a);
    action(a, RE_DELETE); assert(du_dialog_id(u) == RE_ERROR); dismiss(a);
    /* Tree collapse/expand through pointer input. */
    struct du_widget *tree = du_get(u, RE_TREE); unsigned before = tree->count;
    tree->active = 0; du_focus(u, RE_TREE); at_tap(u, DU_KEY_LEFT); assert(tree->count < before);
    at_tap(u, DU_KEY_RIGHT); assert(tree->count == before);
    assert(!re_select(a, "System\\Test")); du_focus(u, RE_TREE); action(a, RE_DELETE); approve(a, 1);
    assert(re_select(a, "System\\Test") && errno == ENOENT);
    du_render(u); re_destroy(a); du_release(u);
    memset(a,0,sizeof(*a));du_init(u,pixels,RE_WIDTH,RE_HEIGHT);
    unsigned calls=device_calls;assert(!re_attach_lazy(a,u,argv[1]));re_startup_poll(a);assert(device_calls==calls && !a->roots[0]);
    du_render(u); /* first frame before reading any registry root */
    for(unsigned i=0;i<2000 && a->startup;i++) { re_startup_poll(a);if(a->startup)nanosleep(&(struct timespec){.tv_nsec=1000000},NULL); }
    assert(!a->startup && a->count>=5 && a->roots[0] && device_calls>calls);du_render(u);re_destroy(a);
    memset(a,0,sizeof(*a));du_init(u,pixels,RE_WIDTH,RE_HEIGHT);assert(!re_attach_lazy(a,u,argv[1]));du_render(u);re_startup_poll(a);re_destroy(a); /* close during load */
    du_release(u);du_init(u,pixels,RE_WIDTH,RE_HEIGHT);
    struct re_windows *windows=re_windows_attach(u);assert(windows);
    struct du_widget *hives=du_get(u,203);assert(hives&&hives->count==6);
    assert(!strcmp(hives->items[0].text[0],"HKEY_CLASSES_ROOT")&&
        !strcmp(hives->items[1].text[0],"HKEY_CURRENT_USER"));
    du_render(u);re_windows_destroy(windows);du_release(u);
    char *windows_argv[]={"regedit","--windows"};struct re_cmd windows_command;
    assert(!re_cmd_parse(2,windows_argv,&windows_command)&&windows_command.windows_mode&&windows_command.action==RE_CMD_GUI);
    puts("PASS Windows Registry Editor view: Windows hive roots, native GUI mode dispatch and toolkit render");
    cmdline_tests(argv[1]);
    box_tests(argv[1]);
    free(file); free(pixels); free(u); free(a);
    puts("PASS Registry Editor: real toolkit tree/list/input/confirmation, typed CRUD, search, import/export, generation polling, Hardware read-only"); return 0;
}
