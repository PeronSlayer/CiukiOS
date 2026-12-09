/* fx-resize: the Registry Editor (apps/regedit, the resizable CiukiOS mode) at its minimum (400x240, main.c
 * du_window_open_resizable), default (620x380, acc_window_size on a 1024x768 desktop) and maximised sizes, with a
 * registry of real-looking keys and the Desktop\Appearance key selected (its values in the list).
 * SPDX-License-Identifier: MIT */
#include "regedit.h"
#include <ciuki/devices.h>
#include <ciuki/registry.h>
#include "resize_audit.h"
#include "device_fixture.h"
#include <assert.h>
#include <sys/stat.h>

int ciuki_devices(struct ciuki_devices_info *s) { device_fixture(s); return 0; }

static void populate(const char *dir)
{
    struct reg_root *sys = reg_open_root_at("System", dir), *desk = reg_open_root_at("Desktop", dir),
                    *prog = reg_open_root_at("Programs", dir);
    assert(sys && desk && prog);
    assert(!reg_set_string(sys, "System\\Version", "Product", "CiukiOS"));
    assert(!reg_set_string(sys, "System\\Version", "Release", "1.0 Beta"));
    assert(!reg_set_int32(sys, "System\\Version", "Build", 1293));
    assert(!reg_set_string(sys, "System\\Display", "Mode", "1024x768x32"));
    assert(!reg_set_int32(sys, "System\\Display", "RefreshRate", 75));
    assert(!reg_set_string(sys, "System\\Keyboard", "Layout", "it"));
    assert(!reg_set_bool(sys, "System\\Power", "SuspendOnLid", 1));
    assert(!reg_set_string(desk, "Desktop\\Appearance", "Scheme", "Windows Standard"));
    assert(!reg_set_string(desk, "Desktop\\Appearance", "Wallpaper", "C:\\System\\Wallpapers\\Ciuki.bmp"));
    assert(!reg_set_string(desk, "Desktop\\Appearance", "WallpaperStyle", "Center"));
    assert(!reg_set_int32(desk, "Desktop\\Appearance", "CaptionHeight", 18));
    assert(!reg_set_int32(desk, "Desktop\\Appearance", "IconSpacing", 75));
    assert(!reg_set_bool(desk, "Desktop\\Appearance", "FontSmoothing", 1));
    assert(!reg_set_bool(desk, "Desktop\\Appearance", "ShowWindowContentsWhileDragging", 1));
    static const unsigned char colours[] = { 0x00, 0x80, 0x80, 0x00, 0xc0, 0xc0, 0xc0, 0x00, 0x00, 0x00, 0x80, 0x00 };
    assert(!reg_set_binary(desk, "Desktop\\Appearance", "Colors", colours, sizeof(colours)));
    assert(!reg_set_string(desk, "Desktop\\Screen Saver", "Name", "Flying Ciuki"));
    assert(!reg_set_int32(desk, "Desktop\\Screen Saver", "Timeout", 600));
    assert(!reg_set_string(prog, "Programs\\CiukNote", "Font", "Fixedsys 9"));
    assert(!reg_set_bool(prog, "Programs\\CiukNote", "WordWrap", 0));
    assert(!reg_set_string(prog, "Programs\\WordPad", "LastFolder", "C:\\My Documents"));
    assert(!reg_set_string(prog, "Programs\\Media Player", "Volume", "80"));
    reg_close_root(sys); reg_close_root(desk); reg_close_root(prog);
}

int main(int argc, char **argv)
{
    char dir[1024]; const char *tmp = getenv("TMPDIR");
    snprintf(dir, sizeof(dir), "%s/registry", tmp ? tmp : ".");
    assert(!mkdir(dir, 0755));
    populate(dir);
    static struct du_ui ui; static struct re_app app;
    uint32_t *pixels = calloc(RE_WIDTH * RE_HEIGHT, 4); assert(pixels);
    du_init(&ui, pixels, RE_WIDTH, RE_HEIGHT);
    assert(!re_attach(&app, &ui, dir));
    assert(!re_select(&app, "Desktop\\Appearance"));
    du_render(&ui);
    struct ra_case c = { .name = "regedit-appearance", .default_w = RE_WIDTH, .default_h = RE_HEIGHT, .min_w = 400, .min_h = 240,
                         .folder = argc > 1 ? argv[1] : NULL };
    int failures = ra_run(&c, &ui, &pixels);
    re_destroy(&app);
    du_release(&ui);
    free(pixels);
    return failures ? 1 : 0;
}
