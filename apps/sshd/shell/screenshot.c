/* fx-ota ssh: ciuki-screenshot <file.bmp>: the panel snapshot through the
 * DISPLAY_GET_CAPTURE devctl (SSH service lineage; display_present.c
 * display_capture_system) written as a bottom-up 24-bit Windows BMP, the
 * format Paint and every host viewer open. SPDX-License-Identifier: MIT */
#include "shell.h"
#include "l10n.h"
#include "../../areatest/shots.h"
#include <ciuki/abi.h>
#include <ciuki/net.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* The installed SDK copy of ciuki/abi.h may predate the capture record
 * (sdk/build_sdk.py reinstalls it with the kernel headers); the layout is
 * frozen in the kernel header and tests/host/abi_layout_test.c. */
#ifndef DISPLAY_GET_CAPTURE
#define DISPLAY_GET_CAPTURE 0x53540007u
#define CIUKI_DISPLAY_CAPTURE_VERSION 1u
#define CIUKI_DISPLAY_CAPTURE_XRGB8888 1u
struct ciuki_display_capture {
    uint32_t version, size, width, height, pitch, format, address, capacity, bytes, reserved[3];
};
#endif
#ifndef CIUKI_DISPLAY_CAPTURE_ASLEEP
#define CIUKI_DISPLAY_CAPTURE_ASLEEP ENXIO   /* fx-areafix: the monitor sleeps (abi.h) */
#endif
_Static_assert(sizeof(struct ciuki_display_capture) == 48, "display capture ABI");

/* fx-areafix item 1: the capture's error said as the user sees it: a
 * sleeping monitor (DPMS) is not a missing device. */
static void capture_error(struct shell *s, const char *who, int query, int e)
{
    if (e == CIUKI_DISPLAY_CAPTURE_ASLEEP) shell_printf(s, _("%s: monitor asleep (power saving): nothing to capture until the display wakes\n"), who);
    else if (query) shell_printf(s, _("%s: capture query: %s\n"), who, ciuki_strerror(e));
    else shell_printf(s, _("%s: capture: %s\n"), who, ciuki_strerror(e));
}

struct bmp_file { int fd; };
static int bmp_sink(void *context, const void *data, size_t n)
{
    const struct bmp_file *f = context;
    const uint8_t *p = data;
    while (n) {
        ssize_t w = write(f->fd, p, n);
        if (w < 0) { if (errno == EINTR) continue; return -1; }
        p += (size_t)w; n -= (size_t)w;
    }
    return 0;
}

int shell_capture_panel(struct shell *s, const char *who, struct shell_capture *out)
{
    struct ciuki_display_capture q;
    memset(out, 0, sizeof(*out));
    memset(&q, 0, sizeof(q));
    q.version = CIUKI_DISPLAY_CAPTURE_VERSION; q.size = sizeof(q);
    if (ciuki_devctl(-1, DISPLAY_GET_CAPTURE, &q, sizeof(q)) < 0) {
        int e = errno;
        capture_error(s, who, 1, e);
        errno = e;
        return -1;
    }
    if (!q.width || !q.height || q.width > AT_SHOT_SCREEN_MAX || q.height > AT_SHOT_SCREEN_MAX) { shell_printf(s, _("%s: no panel\n"), who); errno = ENODEV; return -1; }
    uint32_t bytes = q.width * q.height * 4;
    uint8_t *pixels = malloc(bytes);
    if (!pixels) { shell_printf(s, _("%s: out of memory\n"), who); errno = ENOMEM; return -1; }
    q.address = (uint32_t)(uintptr_t)pixels; q.capacity = bytes; q.bytes = 0;
    if (ciuki_devctl(-1, DISPLAY_GET_CAPTURE, &q, sizeof(q)) < 0) {
        int e = errno;
        capture_error(s, who, 0, e);
        free(pixels);
        errno = e;
        return -1;
    }
    out->pixels = pixels; out->width = q.width; out->height = q.height; out->pitch = q.pitch;
    return 0;
}

/* The rectangle of a capture as a BMP file; 0, or -1 with errno. */
int shell_capture_write_bmp(const struct shell_capture *c, const struct at_shot_rect *rect, const char *path)
{
    size_t row = at_bmp_row_bytes(rect->w);
    uint8_t *scratch = malloc(row);
    if (!scratch) { errno = ENOMEM; return -1; }
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { int e = errno; free(scratch); errno = e; return -1; }
    struct bmp_file f = {fd};
    int e = at_bmp_write(c->pixels, c->pitch, rect, scratch, row, bmp_sink, &f);
    int saved = errno;
    free(scratch);
    if (close(fd)) e = -1;
    if (e) { errno = saved ? saved : EIO; return -1; }
    return 0;
}

int shell_screenshot(struct shell *s, const char *path)
{
    struct shell_capture c;
    if (shell_capture_panel(s, "ciuki-screenshot", &c)) return 1;
    struct at_shot_rect all = {0, 0, c.width, c.height};
    int e = shell_capture_write_bmp(&c, &all, path);
    int saved = errno;
    uint32_t width = c.width, height = c.height;
    size_t size = at_bmp_size(&all);
    free(c.pixels);
    if (e) { shell_printf(s, _("ciuki-screenshot: write %s: %s\n"), path, ciuki_strerror(saved)); return 1; }
    shell_audit(s, "screenshot %s %ux%u", path, width, height);  /* l10n-ignore */
    shell_printf(s, _("ciuki-screenshot: %s (%ux%u, %u bytes)\n"), path, width, height, (unsigned)size);
    return 0;
}
