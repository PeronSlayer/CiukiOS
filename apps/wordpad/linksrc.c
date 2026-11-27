/* SPDX-License-Identifier: MIT -- Link Source clipboard stream reader (linksrc.h). */
#include "linksrc.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static const uint8_t clsid_file[16] = {0x03, 0x03, 0, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46};        /* CLSID_FileMoniker */
static const uint8_t clsid_composite[16] = {0x09, 0x03, 0, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46};   /* CLSID_CompositeMoniker */

struct reader { const uint8_t *p; uint32_t n, at; };
static int take(struct reader *r, uint32_t k, const uint8_t **out)
{
    if (k > r->n - r->at) return -EINVAL;
    *out = r->p + r->at; r->at += k; return 0;
}
static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }
/* One code point appended as UTF-8; 0 when it does not fit. */
static int put(char *out, size_t cap, size_t *at, uint32_t c)
{
    unsigned n = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    if (*at + n + 1 > cap) return 0;
    if (n == 1) out[(*at)++] = (char)c;
    else {
        out[(*at)++] = (char)((n == 2 ? 0xc0 : n == 3 ? 0xe0 : 0xf0) | (c >> (6 * (n - 1))));
        for (unsigned k = n - 1; k; k--) out[(*at)++] = (char)(0x80 | ((c >> (6 * (k - 1))) & 63));
    }
    return 1;
}
/* The windows path of a File moniker's data (the CLSID is already consumed), as UTF-8 in `win`. */
static int file_moniker(struct reader *r, char *win, size_t cap)
{
    const uint8_t *p;
    if (take(r, 6, &p)) return -EINVAL;
    uint32_t ansi = le32(p + 2);
    if (ansi < 1 || ansi > 32767 || take(r, ansi, &p)) return -EINVAL;
    const uint8_t *ansi_path = p; size_t at = 0;
    if (take(r, 24, &p) || le16(p + 2) != 0xdead) return -EINVAL;   /* endServer, versionNumber, 16 + 4 reserved bytes */
    const uint8_t *size;
    if (take(r, 4, &size)) return -EINVAL;
    uint32_t unicode = le32(size);
    if (unicode) {   /* the path ANSI cannot hold: cbUnicodePathBytes, usKeyValue (3), unicodePath */
        if (unicode < 6 || take(r, unicode, &p)) return -EINVAL;
        uint32_t bytes = le32(p);
        if (le16(p + 4) != 3 || bytes != unicode - 6 || (bytes & 1)) return -EINVAL;
        for (uint32_t i = 0; i < bytes; i += 2) {
            uint32_t c = le16(p + 6 + i);
            if (c >= 0xd800 && c <= 0xdbff && i + 3 < bytes) {
                uint32_t low = le16(p + 8 + i);
                if (low >= 0xdc00 && low <= 0xdfff) { c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00); i += 2; }
            }
            if (!c || (c >= 0xd800 && c <= 0xdfff)) return -EINVAL;
            if (!put(win, cap, &at, c)) return -ENAMETOOLONG;
        }
    } else {   /* ANSI: the ASCII range as is, the rest as Latin-1 */
        for (uint32_t i = 0; i + 1 < ansi; i++) if (!put(win, cap, &at, ansi_path[i])) return -ENAMETOOLONG;
        if (ansi_path[ansi - 1]) return -EINVAL;
    }
    win[at] = 0;
    return 0;
}
int wp_link_source_path(const void *data, uint32_t bytes, char *out, size_t cap)
{
    if (!data || !out || cap < 8) return -EINVAL;
    struct reader r = {data, bytes, 0};
    const uint8_t *p;
    char win[1024];
    if (take(&r, 16, &p)) return -EINVAL;
    if (!memcmp(p, clsid_composite, 16)) {
        if (take(&r, 4, &p) || !le32(p) || take(&r, 16, &p)) return -EINVAL;   /* the member count, then the first member's CLSID */
    }
    if (memcmp(p, clsid_file, 16)) return -EINVAL;
    int e = file_moniker(&r, win, sizeof(win));
    if (e) return e;
    /* A drive-absolute path without control characters or "." / ".." components (a relative moniker is not a source). */
    if (!((win[0] >= 'A' && win[0] <= 'Z') || (win[0] >= 'a' && win[0] <= 'z')) || win[1] != ':' || win[2] != '\\' || !win[3]) return -EINVAL;
    for (const char *c = win + 3;;) {
        const char *end = strchr(c, '\\'); size_t len = end ? (size_t)(end - c) : strlen(c);
        if (!len && !end) break;                                                   /* a trailing separator */
        if (!len || (len == 1 && c[0] == '.') || (len == 2 && c[0] == '.' && c[1] == '.')) return -EINVAL;
        if (!end) break;
        c = end + 1;
    }
    for (const unsigned char *c = (const unsigned char *)win; *c; c++) if (*c < 32 || *c == 127 || *c == '/') return -EINVAL;
    char drive = (char)(win[0] | 0x20);
    int n = drive == 'c' ? snprintf(out, cap, "/%s", win + 3) : snprintf(out, cap, "/mnt/%c/%s", drive, win + 3);
    if (n < 0 || (size_t)n >= cap) return -ENAMETOOLONG;
    for (char *c = out; *c; c++) if (*c == '\\') *c = '/';
    return 0;
}
