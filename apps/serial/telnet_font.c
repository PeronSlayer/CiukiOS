/* SPDX-License-Identifier: MIT
 * Telnet terminal font (NW-10, fx-gap61); see telnet_font.h. */
#include "telnet_font.h"
#include "../libdeskui/internal.h"
#include <ciuki/font.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define BUILTIN_W 7
#define BUILTIN_H 16

void telnet_font_init(struct telnet_font *f)
{ memset(f, 0, sizeof(*f)); f->cell_w = BUILTIN_W; f->cell_h = BUILTIN_H; }

static int fixed_pitch(struct ciuki_font_face *face)
{
    struct ciuki_font_classification c;
    /* PANOSE Latin Text (family kind 2) proportion 9 is "monospaced" (OS/2 panose, bProportion). */
    if (!ciuki_font_get_classification(face, &c) && c.panose[0] == 2 && c.panose[3] == 9) return 1;
    int32_t narrow = 0, wide = 0;
    if (ciuki_font_measure(face, 1024, "i", 1, &narrow) || ciuki_font_measure(face, 1024, "W", 1, &wide)) return 0;
    return narrow > 0 && narrow == wide;
}
static void add(struct telnet_font *f, const char *path)
{
    if (f->count == TELNET_FONT_FACES || strlen(path) >= sizeof(f->faces[0].path)) return;
    struct ciuki_font_face *face = NULL; struct ciuki_font_metrics m; struct ciuki_font_classification c;
    if (ciuki_font_open(path, &face)) return;
    unsigned glyph = 0;
    int ok = !ciuki_font_get_metrics(face, &m) && !ciuki_font_get_classification(face, &c) && m.family[0] &&
             strlen(m.family) < sizeof(f->faces[0].family) && !ciuki_font_lookup(face, 'A', &glyph) && glyph && fixed_pitch(face);
    ciuki_font_close(face);
    if (!ok || !strcasecmp(m.family, TELNET_FONT_DEFAULT)) return;   /* the built-in face keeps its name */
    unsigned style = (c.weight >= 600 ? DU_FONT_BOLD : 0) | (c.selection & 1 ? DU_FONT_ITALIC : 0);
    for (unsigned i = 0; i < f->count; i++) if (!strcasecmp(f->faces[i].family, m.family) && f->faces[i].style == style) return;
    struct telnet_face *out = &f->faces[f->count++];
    snprintf(out->family, sizeof(out->family), "%s", m.family); snprintf(out->path, sizeof(out->path), "%s", path); out->style = style;
}
unsigned telnet_font_scan(struct telnet_font *f, const char *directory)
{
    unsigned before = f->count; DIR *d = opendir(directory); if (!d) return 0;
    struct dirent *e;
    for (unsigned i = 0; i < 1024 && (e = readdir(d)); i++) {
        size_t n = strlen(e->d_name);
        if (n < 4 || strcasecmp(e->d_name + n - 4, ".ttf")) continue;
        char path[300]; int k = snprintf(path, sizeof(path), "%s/%s", directory, e->d_name);
        if (k > 0 && (size_t)k < sizeof(path)) add(f, path);
    }
    closedir(d);
    return f->count - before;
}
unsigned telnet_font_families(const struct telnet_font *f, const char **out, unsigned cap)
{
    unsigned n = 0; if (cap) out[n++] = TELNET_FONT_DEFAULT;
    for (unsigned i = 0; i < f->count && n < cap; i++) {
        unsigned j = 0; while (j < n && strcasecmp(out[j], f->faces[i].family)) j++;
        if (j == n) out[n++] = f->faces[i].family;
    }
    return n;
}
static int match(const struct telnet_font *f, const char *family, unsigned style)
{
    for (unsigned i = 0; i < f->count; i++) if (!strcasecmp(f->faces[i].family, family) && f->faces[i].style == style) return (int)i;
    return -1;
}
int telnet_font_supported(const struct telnet_font *f, const char *family, unsigned style)
{ return !strcasecmp(family, TELNET_FONT_DEFAULT) ? style == 0 : match(f, family, style) >= 0; }
int telnet_font_apply(struct telnet_font *f, const char *family, unsigned points, unsigned style)
{
    if (points < TELNET_FONT_MIN_POINTS || points > TELNET_FONT_MAX_POINTS || style > 3) return -EINVAL;
    if (!family[0] || !strcasecmp(family, TELNET_FONT_DEFAULT)) {
        /* The built-in face exists in one size and weight (DU_FONT_FIXED_CELL). */
        if (style || points != TELNET_FONT_DEFAULT_POINTS) return -EINVAL;
        if (f->active) ciuki_font_close(f->active);
        f->active = NULL; f->em = 0; f->ascent = 0; f->cell_w = BUILTIN_W; f->cell_h = BUILTIN_H; return 0;
    }
    int at = match(f, family, style); if (at < 0) return -ENOENT;
    struct ciuki_font_face *next = NULL; struct ciuki_font_size_metrics m; int32_t advance = 0;
    unsigned em = points * 256u / 3u;           /* points at 96 dpi in 26.6 pixels */
    if (ciuki_font_open(f->faces[at].path, &next)) return -ENOENT;
    if (ciuki_font_get_size_metrics(next, em, &m) || ciuki_font_measure(next, em, "M", 1, &advance) || advance <= 0) { ciuki_font_close(next); return -EINVAL; }
    if (f->active) ciuki_font_close(f->active);
    f->active = next; f->em = em;
    f->ascent = m.ascent > 0 ? (unsigned)(m.ascent + 63) / 64 : 1;
    int height = (int)f->ascent + (m.descent < 0 ? (-m.descent + 63) / 64 : 0) + (m.line_gap > 0 ? (m.line_gap + 63) / 64 : 0);
    f->cell_w = (advance + 32) / 64; if (f->cell_w < 4) f->cell_w = 4;
    f->cell_h = height < 8 ? 8 : height;
    return 0;
}
void telnet_font_close(struct telnet_font *f)
{ if (f->active) ciuki_font_close(f->active); f->active = NULL; }
void telnet_font_draw(const struct telnet_font *f, struct du_canvas *c, int x, int y, unsigned char ch, uint32_t ink)
{
    if (!f->active) { char letter[2] = {(char)ch, 0}; du_text_font(c, DESK_FONT_MONO, x, y + 2, letter, ink); return; }
    char text[3]; size_t n = 0;                 /* the terminal's bytes are ISO 8859-1 */
    if (ch < 0x80) text[n++] = (char)ch; else { text[n++] = (char)(0xc0 | ch >> 6); text[n++] = (char)(0x80 | (ch & 0x3f)); }
    text[n] = 0;
    (void)du_text_face(c, f->active, f->em, x, y + (int)f->ascent, text, ink);
}
