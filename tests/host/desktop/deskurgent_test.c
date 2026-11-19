/* SPDX-License-Identifier: MIT
 * fx-deskurgent item 1: the notification that shows the speaker level draws
 * the speaker (Tango audio-volume-muted/low/medium/high), not the removable
 * media icon the "device" category gave it, and every shell notification
 * kind keeps its own icon. Real data: the pinned Tango store and portrait,
 * the production shell and compositor at 1024x768.
 *
 * usage: deskurgent portrait.xrgb tango.cis frames-dir
 */
#include "fake.h"
#include "../../../apps/libdeskui/deskui.h"
#include "../../../apps/files/model.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 1024
#define H 768
#define MS 1000000ull
static struct desktop d;
static uint32_t pixels[W * H], portrait[256 * 256];
static const char *out;

static const uint32_t *icon(const char *name, unsigned size) { return du_icon_argb(du_icon_name(name), size); }
static void tick(uint64_t ns) { d.now_ns += ns; desk_shell_tick(&d); }
static void settle(void) { for (int k = 0; k < 10; k++) tick(40 * MS); }
static void composite(void) { desk_composite(&d, (struct desk_box){0, 0, W, H}); }
static void frame(const char *name)
{
    char path[512]; snprintf(path, sizeof(path), "%s/%s-%dx%d-.xrgb", out, name, W, H);
    FILE *f = fopen(path, "wb"); assert(f); assert(fwrite(pixels, 4, W * H, f) == W * H); assert(!fclose(f));
}
static void clear_all(void)
{
    for (unsigned k = 0; k < d.sh.notify.visible_count; k++)
        if (!d.sh.notify.visible[k].closing) nc_close(&d.sh.notify, d.sh.notify.visible[k].id, NC_DISMISSED, d.now_ns);
    d.sh.notify.queue_count = 0; settle(); nc_history_clear(&d.sh.notify); settle();
    assert(!d.sh.notify.visible_count);
}
/* The 32x32 icon slot (14,8) of the newest panel. */
static struct desk_box panel(void)
{
    struct desk_box all[SH_OVERLAYS]; unsigned n = desk_shell_occluders(&d, all);
    for (unsigned j = 0; j < n; j++) if (all[j].w == 300 && all[j].x == W - 8 - 300) return all[j];
    abort();
}
static void slot(uint32_t *copy)
{
    struct desk_box p = panel();
    for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) copy[y * 32 + x] = pixels[(p.y + 8 + y) * W + p.x + 14 + x] & 0xffffffu;
}
static int same(const uint32_t *a, const uint32_t *b) { return !memcmp(a, b, 32 * 32 * 4); }

/* Posts the volume notice for (volume, muted) the way the shell does and
 * returns its icon slot after the entry animation. */
static void volume_toast(int volume, int muted, uint32_t *copy, const char *name)
{
    clear_all();
    d.sh.volume = volume; d.sh.muted = muted;
    char text[64]; snprintf(text, sizeof(text), muted ? "Volume: %d%% (muted)" : "Volume: %d%%", volume);
    desk_shell_notify(&d, "Volume", text, DU_DLG_ICON_INFO, SH_NOTIFY_VOLUME);
    settle(); composite(); slot(copy);
    if (name) frame(name);
}
/* The same panel with an icon the test names: the reference the shell must match. */
static void named_toast(const char *name, uint32_t *copy)
{
    clear_all();
    struct nc_spec s; memset(&s, 0, sizeof(s));
    s.source = NC_SRC_SHELL; s.urgency = NC_NORMAL; s.timeout_ms = -1; s.dlg_icon = DU_DLG_ICON_INFO; s.kind = SH_NOTIFY_DETAILS;
    nc_copy(s.app, sizeof(s.app), "CiukiOS"); nc_copy(s.summary, sizeof(s.summary), "Volume"); nc_copy(s.body, sizeof(s.body), "x");
    nc_copy(s.icon, sizeof(s.icon), name);
    desk_shell_notify_post(&d, &s);
    settle(); composite(); slot(copy);
}

int main(int argc, char **argv)
{
    assert(argc == 4); out = argv[3];
    FILE *f = fopen(argv[1], "rb"); assert(f && fread(portrait, 4, 256 * 256, f) == 256 * 256 && !fclose(f));
    fake_reset(); desk_init(&d, &fake_ops, W, H); d.pixels = pixels; d.portrait = portrait; d.icon = icon;
    desk_shell_enable(&d); d.now_ns = 1000 * MS; d.hw_cursor = 1; d.sh.mixer_state = 2;

    /* The level-to-icon rule, with its boundaries. */
    assert(!strcmp(desk_volume_icon_name(0, 0), "audio-volume-muted"));
    assert(!strcmp(desk_volume_icon_name(80, 1), "audio-volume-muted"));
    assert(!strcmp(desk_volume_icon_name(1, 0), "audio-volume-low") && !strcmp(desk_volume_icon_name(33, 0), "audio-volume-low"));
    assert(!strcmp(desk_volume_icon_name(34, 0), "audio-volume-medium") && !strcmp(desk_volume_icon_name(66, 0), "audio-volume-medium"));
    assert(!strcmp(desk_volume_icon_name(67, 0), "audio-volume-high") && !strcmp(desk_volume_icon_name(100, 0), "audio-volume-high"));

    /* Each state: the toast shows exactly that Tango icon, and the four differ. */
    static uint32_t shown[4][32 * 32], want[4][32 * 32], media[32 * 32], net[32 * 32];
    static const struct { int volume, muted; const char *icon, *frame; } cases[4] = {
        {50, 1, "audio-volume-muted", "volume-muted"}, {20, 0, "audio-volume-low", "volume-low"},
        {50, 0, "audio-volume-medium", "volume-medium"}, {90, 0, "audio-volume-high", "volume-high"}};
    for (int k = 0; k < 4; k++) {
        assert(du_icon_name(cases[k].icon) != NULL && icon(cases[k].icon, 32));
        volume_toast(cases[k].volume, cases[k].muted, shown[k], cases[k].frame);
        named_toast(cases[k].icon, want[k]);
        assert(same(shown[k], want[k]));
        printf("PASS volume %d%% muted=%d draws %s\n", cases[k].volume, cases[k].muted, cases[k].icon);
    }
    for (int a = 0; a < 4; a++) for (int b = a + 1; b < 4; b++) assert(!same(shown[a], shown[b]));
    puts("PASS the four speaker states are four different icons");

    /* The old result: a "device"-category notice shows the removable-media icon. */
    named_toast("drive-removable-media", media);
    for (int k = 0; k < 4; k++) assert(!same(shown[k], media));
    puts("PASS the speaker is not the removable media icon");

    /* Class: each shell kind picks its own icon with no explicit one. */
    static const struct { int kind; const char *icon; } kinds[] = {
        {SH_NOTIFY_MEDIA, "drive-removable-media"}, {SH_NOTIFY_NETWORK, "network-wired"},
        {SH_NOTIFY_UPDATE, "software-update-available"}, {SH_NOTIFY_DEVICE, "computer"}};
    for (unsigned k = 0; k < sizeof(kinds) / sizeof(*kinds); k++) {
        clear_all();
        desk_shell_notify(&d, "Title", "Body", DU_DLG_ICON_INFO, kinds[k].kind);
        settle(); composite(); slot(net);
        /* The same panel with the icon named by the sender: pixels must match. */
        assert(d.sh.notify.visible_count == 1 && !d.sh.notify.visible[0].s.icon[0]);
        nc_copy(d.sh.notify.visible[0].s.icon, sizeof(d.sh.notify.visible[0].s.icon), kinds[k].icon);
        composite(); slot(want[0]);
        if (!same(net, want[0])) { fprintf(stderr, "kind %d does not show %s\n", kinds[k].kind, kinds[k].icon); abort(); }
    }
    puts("PASS every shell notification kind keeps its own icon");


    /* The tray speaker follows the same states. */
    for (int k = 0; k < 4; k++) {
        d.sh.volume = cases[k].volume; d.sh.muted = cases[k].muted; clear_all(); composite();
        struct desk_box vi = desk_shell_tray_icon_box(&d, SH_TRAY_VOLUME);
        static uint32_t tray[16 * 16], expected[16 * 16];
        for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) tray[y * 16 + x] = pixels[(vi.y + y) * W + vi.x + x] & 0xffffffu;
        /* a second desktop state with the other icon must differ */
        d.sh.muted = !cases[k].muted; d.sh.volume = cases[k].muted ? 90 : 0; composite();
        for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) expected[y * 16 + x] = pixels[(vi.y + y) * W + vi.x + x] & 0xffffffu;
        assert(memcmp(tray, expected, sizeof(tray)));
    }
    puts("PASS the tray speaker changes with the level");
    /* Files: a shortcut never shows ".lnk", with "Hide file extensions" off as well. */
    {
        struct fm_model *model = calloc(1, sizeof(*model)); assert(model);
        struct fm_entry e; memset(&e, 0, sizeof(e)); e.meta.type = FM_FILE;
        model->hide_extensions = 0;
        snprintf(e.name, sizeof(e.name), "CiukiGram Messaging.lnk"); assert(fm_hidden_extension(model, &e));
        snprintf(e.name, sizeof(e.name), "Other.LNK"); assert(fm_hidden_extension(model, &e));
        snprintf(e.name, sizeof(e.name), "notes.txt"); assert(!fm_hidden_extension(model, &e));
        snprintf(e.name, sizeof(e.name), ".lnk"); assert(!fm_hidden_extension(model, &e));
        free(model);
        puts("PASS Files hides .lnk whatever Hide file extensions says");
    }
    puts("PASS deskurgent");
    return 0;
}
