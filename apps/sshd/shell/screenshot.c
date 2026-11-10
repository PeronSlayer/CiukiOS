/* fx-ota ssh: ciuki-screenshot <file.bmp>: the panel snapshot through the
 * DISPLAY_GET_CAPTURE devctl (SSH service lineage; display_present.c
 * display_capture_system) written as a bottom-up 24-bit Windows BMP, the
 * format Paint and every host viewer open. SPDX-License-Identifier: MIT */
#include "shell.h"
#include "l10n.h"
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
_Static_assert(sizeof(struct ciuki_display_capture) == 48, "display capture ABI");

static void put32(uint8_t *p, uint32_t v) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

static int write_all(int fd, const void *data, size_t n)
{
    const uint8_t *p = data;
    while (n) {
        ssize_t w = write(fd, p, n);
        if (w < 0) { if (errno == EINTR) continue; return -1; }
        p += (size_t)w; n -= (size_t)w;
    }
    return 0;
}

int shell_screenshot(struct shell *s, const char *path)
{
    struct ciuki_display_capture q;
    memset(&q, 0, sizeof(q));
    q.version = CIUKI_DISPLAY_CAPTURE_VERSION; q.size = sizeof(q);
    if (ciuki_devctl(-1, DISPLAY_GET_CAPTURE, &q, sizeof(q)) < 0) {
        shell_printf(s, _("ciuki-screenshot: capture query: %s\n"), ciuki_strerror(errno));
        return 1;
    }
    if (!q.width || !q.height || q.width > 2048 || q.height > 2048) { shell_printf(s, _("ciuki-screenshot: no panel\n")); return 1; }
    uint32_t bytes = q.width * q.height * 4;
    uint8_t *pixels = malloc(bytes);
    if (!pixels) { shell_printf(s, _("ciuki-screenshot: out of memory\n")); return 1; }
    q.address = (uint32_t)(uintptr_t)pixels; q.capacity = bytes; q.bytes = 0;
    if (ciuki_devctl(-1, DISPLAY_GET_CAPTURE, &q, sizeof(q)) < 0) {
        shell_printf(s, _("ciuki-screenshot: capture: %s\n"), ciuki_strerror(errno));
        free(pixels);
        return 1;
    }
    uint32_t row = (q.width * 3 + 3) & ~3u, image = row * q.height;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { shell_printf(s, _("ciuki-screenshot: %s: %s\n"), path, ciuki_strerror(errno)); free(pixels); return 1; }
    uint8_t header[54];
    memset(header, 0, sizeof(header));
    header[0] = 'B'; header[1] = 'M';
    put32(header + 2, 54 + image); put32(header + 10, 54);
    put32(header + 14, 40); put32(header + 18, q.width); put32(header + 22, q.height);
    put16(header + 26, 1); put16(header + 28, 24); put32(header + 34, image);
    put32(header + 38, 2835); put32(header + 42, 2835);
    int e = write_all(fd, header, sizeof(header));
    uint8_t *line = calloc(1, row);
    for (uint32_t y = q.height; y-- && !e && line;) {
        const uint8_t *src = pixels + y * q.pitch;
        for (uint32_t x = 0; x < q.width; x++) { line[x * 3] = src[x * 4]; line[x * 3 + 1] = src[x * 4 + 1]; line[x * 3 + 2] = src[x * 4 + 2]; }
        e = write_all(fd, line, row);
    }
    if (!line) e = -1;
    free(line); free(pixels);
    if (close(fd)) e = -1;
    if (e) { shell_printf(s, _("ciuki-screenshot: write %s: %s\n"), path, ciuki_strerror(errno)); return 1; }
    shell_audit(s, "screenshot %s %ux%u", path, q.width, q.height);  /* l10n-ignore */
    shell_printf(s, _("ciuki-screenshot: %s (%ux%u, %u bytes)\n"), path, q.width, q.height, 54 + image);
    return 0;
}
