/* fx-resize: WordPad (apps/wordpad) at its minimum (480x300, main.c du_window_open_resizable), default (700x520 on a
 * 1024x768 desktop, main.c) and maximised sizes, with a formatted RTF letter open; then in Print Preview.
 * The fake file system and fonts are wordpad_test.c's. SPDX-License-Identifier: MIT */
#include "app.h"
#include "resize_audit.h"
#include <assert.h>
#include <errno.h>

static int f_stat(void *ctx, const char *path, struct cn_stat *st)
{ (void)ctx; if (!strcmp(path, "/") || !strcmp(path, "/Documents")) { *st = (struct cn_stat){1, 0, 0}; return 0; } return -ENOENT; }
static int f_list(void *ctx, const char *dir, cn_emit emit, void *arg) { (void)ctx; (void)dir; (void)emit; (void)arg; return 0; }
static int f_load(void *ctx, const char *path, char *buf, size_t cap, size_t *len)
{ (void)ctx; (void)path; (void)buf; (void)cap; (void)len; return -ENOENT; }
static int f_save(void *ctx, const char *path, const char *data, size_t len) { (void)ctx; (void)path; (void)data; (void)len; return 0; }
static const struct cn_fs fake_fs = {NULL, f_stat, f_list, f_load, f_save};
/* wordpad_test.c's fake fonts: a character is size_hp / 2 pixels wide; text is a bar of that width. */
static int fw(void *c, unsigned fam, unsigned fl, unsigned size, const char *s, size_t n)
{ (void)c; (void)fam; (void)fl; int k = 0; for (size_t i = 0; i < n; i++) k += ((unsigned char)s[i] & 0xc0) != 0x80; return k * (int)size * 32; }
static void fv(void *c, unsigned fam, unsigned fl, unsigned size, int *a, int *d)
{ (void)c; (void)fam; (void)fl; int px = (int)size * 2 / 3; *a = px * 3 / 4; *d = px / 4 + 1; }
static void fd(void *c, struct du_canvas *cv, unsigned fam, unsigned fl, unsigned em, int x, int base, const char *s, size_t n, uint32_t rgb)
{
    (void)c; (void)fam; (void)fl;
    int chars = 0; for (size_t i = 0; i < n; i++) chars += ((unsigned char)s[i] & 0xc0) != 0x80;
    int px = (int)em / 64, w = chars * px / 2;
    du_fill(cv, (struct du_rect){x + 1, base - px * 3 / 4, w > 2 ? w - 2 : w, px * 3 / 4}, rgb);
}
static const struct wp_draw_ops fake_draw = {{NULL, fw, fv}, fd, NULL};
static time_t host_now(void *p) { (void)p; return 1791711660; }
static void host_quit(void *p) { (void)p; }
static void host_declined(void *p) { (void)p; }
static void host_print(void *p, const struct cp_page *initial) { (void)p; (void)initial; }
static const char letter[] =
    "{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0\\froman Times New Roman;}{\\f1\\fswiss Arial;}}\n"
    "{\\pard\\qc\\f1\\fs32\\b Ciuki Kennel Club\\b0\\par}\n"
    "{\\pard\\qr\\f0\\fs20 Bologna, 9 December 2026\\par}\n"
    "{\\pard\\f0\\fs24 Dear members,\\par}\n"
    "{\\pard\\fi360\\f0\\fs24 The winter meeting will take place on Saturday in the main hall. Please bring the "
    "registration forms of your dogs, the vaccination certificates and a photograph for the yearbook. "
    "\\i Ciuki\\i0  will open the meeting as usual.\\par}\n"
    "{\\pard\\li720\\f0\\fs24 \\bullet  Registration from 9:00\\par\\bullet  Show ring from 10:30\\par"
    "\\bullet  Lunch at 13:00\\par}\n"
    "{\\pard\\f0\\fs24\\ul Kind regards,\\ulnone\\par The Secretary\\par}\n}\n";

int main(int argc, char **argv)
{
    static struct du_ui ui; static struct wp_app app;
    const int W = 700, H = 520;
    int failures = 0;
    static const char *names[] = { "wordpad-document", "wordpad-preview" };
    for (int view = 0; view < 2; view++) {
        uint32_t *pixels = calloc((size_t)W * H, 4); assert(pixels);
        memset(&app, 0, sizeof(app));
        du_init(&ui, pixels, W, H);
        app.fs = &fake_fs; app.draw = &fake_draw; app.now = host_now; app.quit = host_quit; app.declined = host_declined;
        app.a4 = 1; app.print = host_print;
        assert(!wp_attach(&app, &ui));
        assert(!wp_open_bytes(&app, "/Documents/Meeting.rtf", letter, sizeof(letter) - 1));
        wp_refresh(&app);
        if (view == 1) {
            app.page = wp_default_page_setup(1);
            du_post(&ui, DU_EV_ACTIVATE, M_PREVIEW, 0);
            du_render(&ui);
        }
        struct ra_case c = { .name = names[view], .default_w = W, .default_h = H, .min_w = 480, .min_h = 300,
                             .folder = argc > 1 ? argv[1] : NULL };
        failures += ra_run(&c, &ui, &pixels);
        wp_detach(&app);
        du_release(&ui);
        free(pixels);
    }
    return failures ? 1 : 0;
}
