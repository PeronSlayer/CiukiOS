/* fx-resize: System Information (apps/systools/sysinfo_view.c) at its minimum (SIV_MIN_WIDTH x SIV_MIN_HEIGHT,
 * 480x320, sysinfo_main.c du_window_open_resizable), default (640x480) and maximised sizes, over the device snapshot of
 * device_fixture.h (a Pentium III with timer, frame buffer, PS/2, ATA, ATAPI, audio and network), on the System
 * Summary page and on Hardware Resources > IRQs. SPDX-License-Identifier: MIT */
#include "sysinfo_view.h"
#include "resize_audit.h"
#include "device_fixture.h"
#include <assert.h>
#include <errno.h>

static int collect(void *ctx, struct ciuki_devices_info *info, struct si_input *in)
{
    (void)ctx; device_fixture(info);
    in->memory_total_kib = 131072; in->memory_free_kib = 90000; in->processes = 14; in->user_free_pct = 80; in->gdi_free_pct = 64;
    snprintf(in->os_build, sizeof(in->os_build), "CiukiOS 1.0 Beta (build 1293)");
    return 0;
}
static int launch(void *ctx, const char *program) { (void)ctx; (void)program; return 1; }
static int print(void *ctx, const char *title, const char *text, size_t length) { (void)ctx; (void)title; (void)text; (void)length; return 0; }
static int write_file(void *ctx, const char *path, const char *text, size_t length) { (void)ctx; (void)path; (void)text; (void)length; return 0; }
static void quit(void *ctx) { (void)ctx; }
static struct ciuki_devices_info devices; static struct si_tree tree; static struct sysinfo_app si; static struct du_ui ui;
static void key(int code) { struct ciuki_input_event e = { .type = CIUKI_INPUT_KEY, .code = code, .value = 1 }; du_input(&ui, &e); e.value = 0; du_input(&ui, &e); }
static void go(const char *label)
{
    du_focus(&ui, SIV_TREE); key(DU_KEY_HOME);
    for (int i = 0; i < 60 && strcmp(tree.n[si.selected].label, label); i++) key(DU_KEY_DOWN);
    assert(!strcmp(tree.n[si.selected].label, label));
}
int main(int argc, char **argv)
{
    static const char *names[] = { "sysinfo-summary", "sysinfo-irqs" };
    int failures = 0;
    for (int view = 0; view < 2; view++) {
        uint32_t *pixels = calloc(SIV_WIDTH * SIV_HEIGHT, 4); assert(pixels);
        memset(&si, 0, sizeof(si)); memset(&tree, 0, sizeof(tree)); memset(&devices, 0, sizeof(devices));
        du_init(&ui, pixels, SIV_WIDTH, SIV_HEIGHT);
        struct sysinfo_host host = { NULL, collect, launch, write_file, quit, print };
        assert(siv_init(&si, &ui, &host, &devices, &tree) == 0);
        if (view == 1) { go("Hardware Resources"); key(DU_KEY_RIGHT); go("IRQs"); }
        du_render(&ui);
        struct ra_case c = { .name = names[view], .default_w = SIV_WIDTH, .default_h = SIV_HEIGHT, .min_w = SIV_MIN_WIDTH,
                             .min_h = SIV_MIN_HEIGHT, .folder = argc > 1 ? argv[1] : NULL };
        failures += ra_run(&c, &ui, &pixels);
        du_release(&ui);
        free(pixels);
    }
    return failures ? 1 : 0;
}
