/* fx-resize: CiukIDE (apps/ciukide) at its minimum (500x300, main.c du_window_open_resizable), default (760x500, the
 * size main.c opens on a 1024x768 desktop) and maximised sizes, with a three-file C project open in the editor; then
 * after a build that failed with an error and two warnings (the error list and the compiler output filled).
 * Only the file and process boundaries are fake, as in ciukide_test.c. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include "app.h"
#include "../../../apps/ciukide/app.h"
#include "resize_audit.h"
#include <assert.h>
#include <errno.h>
#include <sys/types.h>

static const char cfg[] = "sources=main.c window.c draw.c\noutput=kennel\nlibraries=deskui\n";
static const char main_c[] =
    "/* Kennel: a small CiukiOS window that lists the dogs of the club. */\n#include <deskui.h>\n#include \"kennel.h\"\n\n"
    "static const char *names[] = { \"Ciuki\", \"Birba\", \"Fido\", \"Laika\" };\n\n"
    "int main(int argc, char **argv)\n{\n    struct kennel k;\n    if (kennel_open(&k, argc, argv)) return 1;\n"
    "    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++)\n        kennel_add(&k, names[i], 2019 + i);\n"
    "    int r = kennel_run(&k)\n    kennel_close(&k);\n    return r;\n}\n";
static int load(void *ctx, const char *path, char *out, size_t cap, size_t *n)
{
    (void)ctx;
    const char *text = strstr(path, "project.cfg") ? cfg : strstr(path, "main.c") ? main_c
                     : strstr(path, "window.c") ? "#include \"kennel.h\"\nint kennel_open(struct kennel *k, int argc, char **argv)\n{\n    return 0;\n}\n"
                     : "#include \"kennel.h\"\nvoid kennel_draw(struct kennel *k)\n{\n}\n";
    *n = strlen(text); assert(*n < cap); memcpy(out, text, *n); return 0;
}
static int save(void *ctx, const char *path, const char *text, size_t n) { (void)ctx; (void)path; (void)text; (void)n; return 0; }
static const struct cn_fs fs = {NULL, NULL, NULL, load, save};
static const char *streams[2]; static size_t positions[2];
static int start(void *ctx, const char *compiler, char *const argv[], int fds[2])
{ (void)ctx; (void)compiler; (void)argv; fds[0] = 17; fds[1] = 18; return 42; }
static ssize_t take(void *ctx, int fd, char *out, size_t cap)
{
    (void)ctx; unsigned s = (unsigned)(fd - 17); size_t n = strlen(streams[s] + positions[s]); if (n > cap) n = cap;
    memcpy(out, streams[s] + positions[s], n); positions[s] += n; return (ssize_t)n;
}
static int reap(void *ctx, int pid, int *status) { (void)ctx; *status = 256; return pid; }
static void shut(void *ctx, int fd) { (void)ctx; (void)fd; }
static const struct ide_process_ops process = {start, take, reap, shut};

int main(int argc, char **argv)
{
    static const char *names[] = { "ciukide-editor", "ciukide-build-errors" };
    const int W = 760, H = 500;
    int failures = 0;
    for (int view = 0; view < 2; view++) {
        struct ide_app *a = calloc(1, sizeof(*a)); struct du_ui *u = calloc(1, sizeof(*u));
        uint32_t *pixels = calloc((size_t)W * H, 4); assert(a && u && pixels);
        du_init(u, pixels, W, H); a->fs = &fs; a->process = &process;
        assert(!ide_attach(a, u)); assert(!ide_open_project(a, "/Documents/Kennel"));
        if (view == 1) {
            streams[0] = "tcc -o /Documents/Kennel/kennel main.c window.c draw.c -ldeskui\n";
            streams[1] = "main.c:14: error: ';' expected (got \"kennel_close\")\n"
                         "window.c:2: warning: unused parameter 'argc'\nwindow.c:2: warning: unused parameter 'argv'\n";
            positions[0] = positions[1] = 0;
            ide_event(u, &(struct du_event){.type = DU_EV_ACTIVATE, .id = IDE_BUILD}, a);
            for (unsigned i = 0; a->job.pid && i < 200; i++) ide_idle(a);
            assert(!a->job.pid && a->model.errors == 1 && a->model.warnings == 2);
            ide_refresh(a);
        }
        du_render(u);
        struct ra_case c = { .name = names[view], .default_w = W, .default_h = H, .min_w = 500, .min_h = 300,
                             .folder = argc > 1 ? argv[1] : NULL };
        failures += ra_run(&c, u, &pixels);
        ide_detach(a); du_release(u); free(a); free(u); free(pixels);
    }
    return failures ? 1 : 0;
}
