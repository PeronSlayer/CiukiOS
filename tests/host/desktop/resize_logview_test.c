/* fx-resize: the Log Viewer (apps/accessories/logview_*) at its minimum (440x280, logview_main.c
 * du_window_open_resizable), default (640x400, LV_W x LV_H) and maximised sizes, over a disk with a boot log, a Setup
 * log and two crash files (logview_test.c's layout), the boot log selected. SPDX-License-Identifier: MIT */
#include "logview.h"
#include "resize_audit.h"
#include <assert.h>
#include <errno.h>
#include <sys/stat.h>
int setenv(const char *, const char *, int);

static void put(const char *root, const char *relative, const char *text, size_t length)
{
    char path[1024]; snprintf(path, sizeof(path), "%s%s", root, relative);
    FILE *f = fopen(path, "wb"); assert(f); assert(fwrite(text, 1, length, f) == length); fclose(f);
}
static void dir(const char *root, const char *relative)
{
    char path[1024]; snprintf(path, sizeof(path), "%s%s", root, relative);
    assert(!mkdir(path, 0777) || errno == EEXIST);
}
int main(int argc, char **argv)
{
    char root[1024]; const char *tmp = getenv("TMPDIR");
    snprintf(root, sizeof(root), "%s/disk", tmp ? tmp : "."); dir(root, "");
    setenv("HOME", root, 1);
    dir(root, "/system"); dir(root, "/system/logs"); dir(root, "/WINDOWS"); dir(root, "/WINDOWS/CRASH"); dir(root, "/SYSTEM");
    static const char *events[] = { "ata: primary master ST320014A 19092 MiB, UDMA/66", "fat32: C: mounted, 512 MiB, cluster 4096",
        "pci: 00:1f.5 Intel 82801BA AC'97 audio, IRQ 11", "vbe: 1024x768x32 linear frame buffer at E0000000",
        "ps2: keyboard and IntelliMouse on the i8042", "desktop: session started for Ciuki", "net: rtl8139 link up, 100 Mbit/s full duplex" };
    static char boot[24 * 1024]; size_t length = 0;
    for (unsigned line = 0; length + 120 < sizeof(boot); line++)
        length += (size_t)snprintf(boot + length, 120, "[%5u.%03u] %s\r\n", line / 8, line * 37 % 1000, events[line % 7]);
    put(root, "/system/logs/BOOT.LOG", boot, length);
    put(root, "/SYSTEM/SETUP.LOG", "Setup started\nCopying files\nSetup done\n", 40);
    static const char crash1[] = "CiukiOS crash sequence=5\nExecutable: /System/tests/demo\nPID: 7 TID: 9\nNative fault\nPage fault: write of unmapped address 00000010\n";
    static const char crash2[] = "CiukiOS crash sequence=4\nExecutable: C:\\GAMES\\QUAKE.EXE\nPID: 12 TID: 14\nWin32 exception C0000005\n";
    put(root, "/system/logs/CRASH0.TXT", crash1, sizeof(crash1) - 1);
    put(root, "/WINDOWS/CRASH/CRASH0.TXT", crash2, sizeof(crash2) - 1);
    lv_root = root;
    static struct du_ui ui; static struct lv_app app;
    uint32_t *pixels = calloc(LV_W * LV_H, 4); assert(pixels);
    du_init(&ui, pixels, LV_W, LV_H);
    assert(!lv_attach(&app, &ui));
    assert(app.list.count >= 4);
    du_render(&ui);
    struct ra_case c = { .name = "logview-boot", .default_w = LV_W, .default_h = LV_H, .min_w = 440, .min_h = 280,
                         .folder = argc > 1 ? argv[1] : NULL };
    int failures = ra_run(&c, &ui, &pixels);
    lv_detach(&app);
    du_release(&ui);
    free(pixels);
    return failures ? 1 : 0;
}
