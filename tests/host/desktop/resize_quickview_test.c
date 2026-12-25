/* fx-resize: Quick View (apps/accessories/quickview_*) at its minimum (320x200, quickview_main.c
 * du_window_open_resizable), default (600x440, QV_W x QV_H) and maximised sizes, showing a text file (AUTOEXEC.BAT
 * with comments) and then a 160x120 bitmap. SPDX-License-Identifier: MIT */
#include "quickview.h"
#include "resize_audit.h"
#include <assert.h>
int setenv(const char *, const char *, int);

static void put(const char *path, const void *data, size_t n)
{ FILE *f = fopen(path, "wb"); assert(f); assert(fwrite(data, 1, n, f) == n); fclose(f); }
static void le(uint8_t *p, uint32_t v, int n) { for (int i = 0; i < n; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void bitmap(const char *path)
{
    enum { W = 160, H = 120, ROW = W * 3 };
    static uint8_t file[54 + ROW * H];
    file[0] = 'B'; file[1] = 'M'; le(file + 2, sizeof(file), 4); le(file + 10, 54, 4); le(file + 14, 40, 4);
    le(file + 18, W, 4); le(file + 22, H, 4); le(file + 26, 1, 2); le(file + 28, 24, 2); le(file + 34, ROW * H, 4);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint8_t *p = file + 54 + (H - 1 - y) * ROW + x * 3;
            int dx = x - 80, dy = y - 70;
            int dog = dx * dx / 3 + dy * dy < 600;
            p[0] = dog ? 0x40 : y < 80 ? 0xe0 : 0x30; p[1] = dog ? 0x80 : y < 80 ? 0xa0 : 0x90; p[2] = dog ? 0xc0 : y < 80 ? 0x60 : 0x30;
        }
    put(path, file, sizeof(file));
}
int main(int argc, char **argv)
{
    const char *tmp = getenv("TMPDIR"); if (!tmp) tmp = ".";
    setenv("HOME", tmp, 1);
    char text[1024], picture[1024];
    snprintf(text, sizeof(text), "%s/AUTOEXEC.BAT", tmp); snprintf(picture, sizeof(picture), "%s/Ciuki.bmp", tmp);
    static const char autoexec[] =
        "@ECHO OFF\r\nREM CiukiOS DOS session start-up\r\nPROMPT $p$g\r\nPATH C:\\DOS;C:\\WINDOWS;C:\\WINDOWS\\COMMAND;C:\\GAMES\\UTILS\r\n"
        "SET TEMP=C:\\TEMP\r\nSET BLASTER=A220 I5 D1 H5 P330 T6\r\nSET ULTRASND=240,3,3,5,5\r\n"
        "LH C:\\DOS\\MOUSE.COM /Y\r\nLH C:\\DOS\\DOSKEY.COM /INSERT\r\nLH C:\\DOS\\SMARTDRV.EXE 2048 512\r\n"
        "REM The CD-ROM driver is loaded by CONFIG.SYS (OAKCDROM.SYS)\r\nLH C:\\DOS\\MSCDEX.EXE /D:MSCD001 /L:D\r\n"
        "IF EXIST C:\\GAMES\\MENU.BAT CALL C:\\GAMES\\MENU.BAT\r\nECHO Classic computing, one woof at a time.\r\n";
    put(text, autoexec, sizeof(autoexec) - 1);
    bitmap(picture);
    static struct du_ui ui; static struct qv_app app;
    static const char *names[] = { "quickview-text", "quickview-picture" };
    const char *paths[] = { text, picture };
    int failures = 0;
    for (int view = 0; view < 2; view++) {
        uint32_t *pixels = calloc(QV_W * QV_H, 4); assert(pixels);
        memset(&app, 0, sizeof(app));
        du_init(&ui, pixels, QV_W, QV_H);
        assert(!qv_attach(&app, &ui));
        assert(!qv_open(&app, paths[view]));
        assert(app.content == (view ? QV_IMAGE : QV_TEXT));
        du_render(&ui);
        struct ra_case c = { .name = names[view], .default_w = QV_W, .default_h = QV_H, .min_w = 320, .min_h = 200,
                             .folder = argc > 1 ? argv[1] : NULL };
        failures += ra_run(&c, &ui, &pixels);
        qv_detach(&app);
        du_release(&ui);
        free(pixels);
    }
    return failures ? 1 : 0;
}
