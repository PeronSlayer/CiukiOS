/* fx-resize: CiukNote (apps/ciuknote) at its minimum (440x280, main.c du_window_open_resizable), default (640x440,
 * the --test and 1024x768 size) and maximised sizes, with a real text document open; then with the Replace bar.
 * SPDX-License-Identifier: MIT */
#include "app.h"
#include "resize_audit.h"
#include <assert.h>
#include <errno.h>

#define NW 640
#define NH 440
static int f_stat(void *ctx, const char *path, struct cn_stat *st)
{ (void)ctx; if (!strcmp(path, "/") || !strcmp(path, "/Documents")) { *st = (struct cn_stat){1, 0, 0}; return 0; } return -ENOENT; }
static int f_list(void *ctx, const char *dir, cn_emit emit, void *arg) { (void)ctx; (void)dir; (void)emit; (void)arg; return 0; }
static int f_load(void *ctx, const char *path, char *buf, size_t cap, size_t *len)
{ (void)ctx; (void)path; (void)buf; (void)cap; (void)len; return -ENOENT; }
static int f_save(void *ctx, const char *path, const char *data, size_t len) { (void)ctx; (void)path; (void)data; (void)len; return 0; }
static const struct cn_fs fake_fs = {NULL, f_stat, f_list, f_load, f_save};
static time_t host_now(void *p) { (void)p; return 1791711660; }
static void host_quit(void *p) { (void)p; }
static const char text[] =
    "CiukiOS README\r\n==============\r\n\r\n"
    "CiukiOS is a modern retro gaming operating system for PCs of the 1998-2004 era.\r\n"
    "It boots from a FAT32 disk, runs native 32-bit programs and DOS games in virtual machines,\r\n"
    "and is dedicated to Ciuki, the dog in the boot splash.\r\n\r\n"
    "Contents of this folder\r\n-----------------------\r\n"
    "  AUTOEXEC.BAT   start-up commands of the DOS sessions\r\n"
    "  CONFIG.SYS     DOS device drivers and memory settings\r\n"
    "  SYSTEM.INI     driver settings for the Windows 3.1 compatibility layer\r\n"
    "  WIN.INI        program settings and file associations\r\n\r\n"
    "Keyboard shortcuts\r\n------------------\r\n"
    "  Ctrl+O  Open      Ctrl+S  Save      Ctrl+F  Find      F3  Find Next\r\n"
    "  Ctrl+H  Replace   Ctrl+A  Select All   F5  Time/Date\r\n\r\n"
    "Classic computing, one woof at a time.\r\n";

int main(int argc, char **argv)
{
    static struct du_ui ui; static struct cn_app app;
    int failures = 0;
    static const char *names[] = { "ciuknote-document", "ciuknote-replace" };
    for (int view = 0; view < 2; view++) {
        uint32_t *pixels = calloc(NW * NH, 4); assert(pixels);
        memset(&app, 0, sizeof(app));
        du_init(&ui, pixels, NW, NH);
        app.fs = &fake_fs; app.now = host_now; app.quit = host_quit;
        assert(!cn_attach(&app, &ui));
        assert(!cn_open_bytes(&app, "/Documents/README.TXT", text, sizeof(text) - 1));
        if (view == 1) { app.find_mode = 2; cn_layout(&app); }
        struct ra_case c = { .name = names[view], .default_w = NW, .default_h = NH, .min_w = 440, .min_h = 280,
                             .folder = argc > 1 ? argv[1] : NULL };
        failures += ra_run(&c, &ui, &pixels);
        cn_detach(&app);
        du_release(&ui);
        free(pixels);
    }
    return failures ? 1 : 0;
}
