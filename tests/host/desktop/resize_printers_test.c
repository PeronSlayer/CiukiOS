/* fx-resize: the Printers window (apps/printers) at its minimum, default and maximised sizes, its two lists
 * holding a local and a network printer and a queue of three documents, then the Add Printer page.
 * SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#define main printers_program_main
#include "../../../apps/printers/main.c"
#undef main
#include "resize_audit.h"
#include <assert.h>

/* The window's message queue (the launch handler's replies) is not linked here; tests/host/l10n/printers_review.c
 * stubs it the same way. */
int du_window_queue(struct du_window *w, struct ciuki_message *m) { (void)w; (void)m; return 0; }
static struct du_item printers[2], jobs[3];
static void fill(struct printers *a)
{
    printers[0] = (struct du_item){.text = {"HP LaserJet 4 (PCL 5)", "LPT1:"}};
    printers[1] = (struct du_item){.text = {"Office Laser", "\\\\SERVER\\LASER"}};
    jobs[0] = (struct du_item){.text = {"Quarterly report.wri", "Printing", "ciuki", "4", "38 KB", "12/09/26 14:02:11", "LPT1:"}};
    jobs[1] = (struct du_item){.text = {"Invoice 2026-118.txt", "Waiting", "ciuki", "1", "2 KB", "12/09/26 14:03:40", "LPT1:"}};
    jobs[2] = (struct du_item){.text = {"Holiday photos.bmp", "Paused", "ciuki", "2", "1.2 MB", "12/09/26 14:05:02", "LPT1:"}};
    struct du_widget *l = du_get(&a->ui, LIST), *j = du_get(&a->ui, JOBS);
    l->items = printers; l->count = 2; j->items = jobs; j->count = 3;
    du_set_text(du_get(&a->ui, STATUS), "2 printers. HP LaserJet 4 (PCL 5): 3 documents in the queue.");
}
int main(int argc, char **argv)
{
    const char *folder = argc > 1 ? argv[1] : NULL;
    int failures = 0;
    for (int page = 0; page < 2; page++) {
        struct printers *a = calloc(1, sizeof(*a)); assert(a);
        uint32_t *pixels = calloc(PRINTERS_W * PRINTERS_H, 4); assert(pixels);
        a->dispatch = launch_handler;
        du_init(&a->ui, pixels, PRINTERS_W, PRINTERS_H);
        setup(a);
        fill(a);
        if (page) wizard(a, 1);
        struct ra_case c = { .name = page ? "printers-add" : "printers", .default_w = PRINTERS_W, .default_h = PRINTERS_H,
                             .min_w = PRINTERS_W, .min_h = PRINTERS_H, .folder = folder };
        if (page) {
            ra_allow(&c, PASSWORD, HAVE_DISK);       /* one of the two shows: Have Disk (local) or the password (network) */
            ra_allow(&c, PASSWORD_LABEL, HAVE_DISK);
            ra_allow(&c, CAPTURE_NEW, HD_LABEL);    /* likewise the LPT1 capture box and the Have Disk note */
        }
        failures += ra_run(&c, &a->ui, &pixels);
        du_release(&a->ui);
        free(pixels); free(a);
    }
    return failures ? 1 : 0;
}
