/* SPDX-License-Identifier: MIT -- fx-gap61 axr3: the OLE Link Source stream reader (apps/wordpad/linksrc.c). */
#include "linksrc.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static const uint8_t file_clsid[16] = {0x03, 0x03, 0, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46};
static const uint8_t composite_clsid[16] = {0x09, 0x03, 0, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46};
static const uint8_t item_clsid[16] = {0x04, 0x03, 0, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46};
struct buf { uint8_t b[2048]; uint32_t n; };
static void put(struct buf *s, const void *p, uint32_t n) { memcpy(s->b + s->n, p, n); s->n += n; }
static void u16(struct buf *s, unsigned v) { uint8_t x[2] = {(uint8_t)v, (uint8_t)(v >> 8)}; put(s, x, 2); }
static void u32(struct buf *s, uint32_t v) { u16(s, v & 0xffff); u16(s, v >> 16); }
/* One File moniker as [MS-OSHARED] 2.3.7.8 lays it out, after its CLSID. */
static void moniker(struct buf *s, const char *ansi, const uint16_t *unicode, unsigned units, unsigned anti)
{
    put(s, file_clsid, 16); u16(s, anti); u32(s, (uint32_t)strlen(ansi) + 1); put(s, ansi, (uint32_t)strlen(ansi) + 1);
    u16(s, 0xffff); u16(s, 0xdead); { uint8_t zero[20] = {0}; put(s, zero, 20); }
    if (!units) { u32(s, 0); return; }
    u32(s, units * 2 + 6); u32(s, units * 2); u16(s, 3);
    for (unsigned i = 0; i < units; i++) u16(s, unicode[i]);
}
static void tail(struct buf *s) { uint8_t clsid[16] = {1, 2, 3}; put(s, clsid, 16); }   /* the source object's CLSID */
static int path(const struct buf *s, char *out, size_t cap) { return wp_link_source_path(s->b, s->n, out, cap); }

int main(void)
{
    char out[128]; struct buf s;
    /* A plain File moniker: drive C is the native root. */
    memset(&s, 0, sizeof(s)); moniker(&s, "C:\\Documents\\chart.bmp", NULL, 0, 0); tail(&s);
    assert(!path(&s, out, sizeof(out)) && !strcmp(out, "/Documents/chart.bmp"));
    /* Another drive maps under /mnt. */
    memset(&s, 0, sizeof(s)); moniker(&s, "d:\\data\\a b.doc", NULL, 0, 0); tail(&s);
    assert(!path(&s, out, sizeof(out)) && !strcmp(out, "/mnt/d/data/a b.doc"));
    /* The Unicode path wins when ANSI could not hold it. */
    { uint16_t u[] = {'C', ':', '\\', 0x4e2d, '\\', 'x'}; memset(&s, 0, sizeof(s)); moniker(&s, "C:\\?\\x", u, 6, 0); tail(&s);
      assert(!path(&s, out, sizeof(out)) && !strcmp(out, "/\xe4\xb8\xad/x")); }
    /* A Composite moniker: the file first, then an item (the part of the document). */
    memset(&s, 0, sizeof(s)); put(&s, composite_clsid, 16); u32(&s, 2); moniker(&s, "C:\\Documents\\book.xls", NULL, 0, 0);
    put(&s, item_clsid, 16); u32(&s, 1); put(&s, "!", 1); u32(&s, 3); put(&s, "A1", 3); tail(&s);
    assert(!path(&s, out, sizeof(out)) && !strcmp(out, "/Documents/book.xls"));
    /* Not a source WordPad can link to. */
    memset(&s, 0, sizeof(s)); moniker(&s, "relative\\file.doc", NULL, 0, 0); tail(&s); assert(path(&s, out, sizeof(out)) == -EINVAL);
    memset(&s, 0, sizeof(s)); moniker(&s, "C:\\Documents\\..\\System\\x", NULL, 0, 2); tail(&s); assert(path(&s, out, sizeof(out)) == -EINVAL);
    memset(&s, 0, sizeof(s)); moniker(&s, "C:\\a\\\\b", NULL, 0, 0); tail(&s); assert(path(&s, out, sizeof(out)) == -EINVAL);   /* empty component */
    memset(&s, 0, sizeof(s)); moniker(&s, "C:\\a/b", NULL, 0, 0); tail(&s); assert(path(&s, out, sizeof(out)) == -EINVAL);
    memset(&s, 0, sizeof(s)); moniker(&s, "\\\\server\\share\\x", NULL, 0, 0); tail(&s); assert(path(&s, out, sizeof(out)) == -EINVAL);
    memset(&s, 0, sizeof(s)); moniker(&s, "C:\\Documents\\chart.bmp", NULL, 0, 0); s.b[0] = 0x05; assert(path(&s, out, sizeof(out)) == -EINVAL);   /* another moniker class */
    memset(&s, 0, sizeof(s)); moniker(&s, "C:\\Documents\\chart.bmp", NULL, 0, 0); assert(path(&s, out, 8) == -ENAMETOOLONG);
    /* Every truncation and a flipped version number are refused without reading past the end. */
    memset(&s, 0, sizeof(s)); moniker(&s, "C:\\Documents\\chart.bmp", NULL, 0, 0); tail(&s);
    for (uint32_t cut = 0; cut < s.n - 16; cut++) assert(wp_link_source_path(s.b, cut, out, sizeof(out)) == -EINVAL);
    { struct buf t = s; t.b[16 + 6 + 23 + 2] ^= 1; assert(path(&t, out, sizeof(out)) == -EINVAL); }
    assert(wp_link_source_path(NULL, 0, out, sizeof(out)) == -EINVAL && wp_link_source_path(s.b, s.n, NULL, 0) == -EINVAL);
    puts("PASS wordpad Link Source reader: file and composite monikers, Unicode path, relative, traversal, truncation");
    return 0;
}
