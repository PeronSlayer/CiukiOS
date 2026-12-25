/* SPDX-License-Identifier: MIT
 * fx-resize: Files (Windows Explorer and My Computer, apps/files) at its minimum (600x360, files.c
 * du_window_open_resizable), default (760x520, the size files.c opens in test mode) and maximised sizes, through the
 * production controller, model and toolkit over the fake disk files_keys_test.c uses: a folder of Italian long names
 * with accents in Details view with the folder tree, then My Computer in Large Icons. Windows 98 lays Explorer out
 * again on WM_SIZE: the toolbar, address bar and status bar span the width, the tree keeps its width (the splitter
 * stays where it is) and the list fills the rest (Windows 98 Resource Kit, Chapter 25 wrkc25_6.htm: a maximised
 * window covers the work area, not the taskbar). */
#include "replay_base.h"
#include "fake_vfs.h"
#pragma clang diagnostic ignored "-Wunused-function"
#include "../../../apps/files/app.c"
#include "resize_audit.h"
#include <assert.h>
#include "files_wait.h"

static const char *const italian[] = {
    "Èlite della città – relazione finale del progetto di ricerca.doc", "àncora nel porto di Genova.txt",
    "Perché sì.txt", "Però no.txt", "Più tardi.txt", "Università degli Studi di Bologna – Facoltà di Ingegneria.pdf",
    "Caffè e cornetto al bar della stazione.txt", "Così è (se vi pare).txt", "Lunedì mattina.txt", "Zucchero filato.txt"};
static struct files_app app;
static struct du_ui ui;
static void command_id(int id) { struct du_event e = {.type = DU_EV_ACTIVATE, .id = id}; files_event(&ui, &e, &app); }

static int run(const char *folder, const char *name, const char *path, int command)
{
    uint32_t *pixels = calloc(760 * 520, 4); assert(pixels);
    memset(&app, 0, sizeof(app)); du_init(&ui, pixels, 760, 520);
    assert(!files_setup(&app, &ui, &fake_vfs, path));
    if (command) { command_id(command); files_update(&app); }
    du_render(&ui);
    struct ra_case c = { .name = name, .default_w = 760, .default_h = 520, .min_w = 600, .min_h = 360, .folder = folder };
    int failures = ra_run(&c, &ui, &pixels);
    files_destroy(&app);
    free(pixels);
    return failures;
}
int main(int argc, char **argv)
{
    const char *folder = argc > 1 ? argv[1] : NULL;
    fake_image_tree();
    fake_create("/Documents/Italiano", FM_DIR);
    for (unsigned i = 0; i < sizeof(italian) / sizeof(*italian); i++) {
        char p[FM_PATH]; snprintf(p, sizeof(p), "/Documents/Italiano/%s", italian[i]); fake_file(p, 2048 + 977 * i, (unsigned char)i);
    }
    int failures = run(folder, "files-details", "/Documents/Italiano", C_DETAILS);
    failures += run(folder, "files-computer", "", C_ICONS);
    fake_assert_clean();
    printf("resize-audit files failures=%d\n", failures);
    return failures ? 1 : 0;
}
