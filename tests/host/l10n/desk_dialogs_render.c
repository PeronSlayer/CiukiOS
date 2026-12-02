#include "../desktop/present_stub.h"
#include "../desktop/tabnav_walk.h"
/* fx-l10n (lane desktop): the libdeskui common dialogs and message boxes
 * rendered by the production toolkit in the session language (LC_MESSAGES,
 * CIUKI_LOCALE_DIR). Usage: desk_dialogs_render <out-dir>; writes one XRGB
 * frame per dialog (640x480) and prints the translated labels it checks.
 * Host review fixture, never guest evidence. SPDX-License-Identifier: MIT */
#include "deskui.h"
#include "../../../sdk/libciuki/intl_runtime.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 640
#define H 480
static struct du_ui u;
static uint32_t pixels[W * H];
static const char *out;

static int lister(void *ctx, const char *path, struct du_file_entry *e, unsigned cap, unsigned *n)
{
    (void)ctx; *n = 0;
    static const struct { const char *name; int dir; uint64_t size; } docs[] = {
        {"Lettere", 1, 0}, {"Ricette", 1, 0}, {"Ciuki.bmp", 0, 18432}, {"Leggimi.txt", 0, 1200}, {"Note di viaggio.txt", 0, 5400}};
    if (strcmp(path, "/Documents") && strcmp(path, "/")) return 0;
    for (unsigned i = 0; i < sizeof(docs) / sizeof(docs[0]) && *n < cap; i++) {
        memset(&e[*n], 0, sizeof(e[*n]));
        snprintf(e[*n].name, sizeof(e[*n].name), "%s", !strcmp(path, "/") && i == 0 ? "Documents" : docs[i].name);
        e[*n].directory = docs[i].dir; e[*n].size = docs[i].size; (*n)++;
    }
    return 0;
}
static int make_dir(void *ctx, const char *path) { (void)ctx; (void)path; return 0; }
static void frame(const char *name)
{
    du_render(&u);
    char path[1024]; snprintf(path, sizeof(path), "%s/%s.xrgb", out, name);
    FILE *f = fopen(path, "wb"); assert(f);
    assert(fwrite(pixels, 4, (size_t)W * H, f) == (size_t)W * H); fclose(f);
    tabnav_walk(&u,name);
    du_dialog_close(&u);
}
static void label(const char *what, const char *text) { printf("LABEL %s=%s\n", what, text); }

int main(int argc, char **argv)
{
    assert(argc == 2); out = argv[1];
    du_init(&u, pixels, W, H); u.focused_window = 1;
    printf("LANGUAGE %s\n", ciuki_intl_language_code());

    /* Open (GetOpenFileName): titles, labels, buttons, columns, places. */
    assert(!du_file_dialog(&u, 1, 0, NULL, "/Documents", "", lister, NULL));
    label("file.title", u.dialog.title);
    frame("file-open");
    assert(!du_file_dialog(&u, 2, 1, NULL, "/Documents", "Lettera.txt", lister, NULL));
    label("file-save.title", u.dialog.title);
    frame("file-save");

    /* A message box with Yes/No and the toolkit's default OK. */
    const char *yes_no[] = {ciuki_dgettext("libdeskui", "&Yes"), ciuki_dgettext("libdeskui", "&No")};
    du_message(&u, 3, ciuki_dgettext("desktop", "Recycle Bin"),
               ciuki_dgettext("desktop", "This program is set to run in CiukiDOS mode and cannot run while other programs are running. "
                              "All other programs will close if you choose to continue.\n\nDo you want to continue?"),
               DU_DLG_ICON_QUESTION, yes_no, 2, 0, 1);
    label("message.yes", u.dialog.items[0].text);
    frame("message-yes-no");
    du_message(&u, 4, ciuki_dgettext("desktop", "Desktop"),
               ciuki_dgettext("desktop", "Another file operation is in progress.\nTry again when it has finished."), DU_DLG_ICON_WARNING, NULL, 0, 0, 0);
    label("message.ok", u.dialog.items[0].text);
    frame("message-ok");

    /* Find and Replace, Font, Color, Browse for Folder, an input box. */
    struct du_find f = {"Ciuki", "Ciuki il cane", DU_FIND_DOWN};
    assert(!du_find_dialog(&u, 5, 1, &f, NULL, NULL));
    label("replace.title", u.dialog.title);
    frame("replace");
    assert(!du_find_dialog(&u, 6, 0, &f, NULL, NULL));
    frame("find");
    static const char *const faces[] = {"Liberation Sans", "Liberation Serif", "Liberation Mono"};   /* l10n-ignore */
    assert(!du_font_dialog(&u, 7, NULL, faces, 3, 0, NULL, NULL));
    label("font.title", u.dialog.title);
    frame("font");
    uint32_t custom[16] = {0};
    assert(!du_color_dialog(&u, 8, 0x336699, custom, DU_COLOR_FULL_OPEN));
    label("color.title", u.dialog.title);
    frame("color");
    struct du_folder_options o = {.root = "/", .initial = "/Documents", .lister = lister, .make_dir = make_dir};
    assert(!du_folder_dialog(&u, 9, &o));
    label("folder.title", u.dialog.title);
    frame("folder");
    du_input_box(&u, 10, ciuki_dgettext("desktop", "Rename"), ciuki_dgettext("libdeskui", "Name of the new folder:"), "Ciuki");
    frame("input");
    printf("PASS desk dialogs rendered\n");
    return 0;
}
