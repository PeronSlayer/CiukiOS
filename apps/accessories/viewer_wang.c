/* SPDX-License-Identifier: MIT
 * Image Viewer: Wang/Kodak Imaging annotations (fx-bc-ax9).
 *
 * TIFF tag 32932 holds the annotation marks of a page in the eiStream
 * (Wang) annotation format that Windows 98 Imaging reads and writes. The
 * layout follows the format description quoted in ORPALIS WangTagReading
 * (WangAnnotationsReader.cs, WangAnnotationStructureReader.cs, 2017) and
 * the mark list of the AWare Systems TIFF tag reference:
 *
 *   4 bytes   reserved header, written as zero
 *   4 bytes   0 = 16-bit Intel INT/UINT, 1 = 32-bit Intel (Windows 98)
 *   blocks:   UINT type, UINT size, then size bytes
 *             2 = default named block, 5 = mark attributes (starts a mark),
 *             6 = named block of the current mark
 *   named:    char name[8], UINT data size (n), then n data bytes after
 *             the 12-byte block (16 in the 16-bit form)
 *   marks:    OIAN_MARK_ATTRIBUTES (164 bytes): uType, lrBounds (RECT),
 *             rgbColor1, rgbColor2 (RGBQUAD), bHighlighting, bTransparent,
 *             uLineSize, 2 reserved, LOGFONT (60), reserved, time,
 *             bVisible, dwReserved4 (0x0FF83F), lReserved[10]
 *   OiGroup and OiIndex (strings, required), OiAnoDat (AN_POINTS for
 *             lines: nMaxPoints, nPoints, POINT[] relative to the
 *             upper-left corner of lrBounds), OiAnText (OIAN_TEXTPRIVDATA:
 *             orientation, 1000, 72000/dpi, length, text).
 *
 * The Viewer edits straight and freehand lines, hollow and filled
 * rectangles, highlighters (filled rectangles with bHighlighting), typed
 * text, Attach-a-Note, text stamps and polygons. Other marks (embedded or
 * referenced images, forms, OCR regions) are kept byte for byte and move
 * with their bounds. Attribute records and named blocks the Viewer does
 * not edit (LOGFONT, time, hyperlinks, file names) are written back as read.
 * A 16-bit or malformed page block is kept whole and not edited.
 */
#include "viewer.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define WANG_ATTRIBUTES 164u
enum { WANG_IMAGE = 1, WANG_REFERENCE, WANG_LINE, WANG_FREEHAND, WANG_HOLLOW, WANG_FILLED, WANG_TEXT,
       WANG_TEXT_FILE, WANG_STAMP, WANG_NOTE, WANG_FORM = 12, WANG_OCR, WANG_POLYGON, WANG_FILLED_POLYGON };

static uint32_t rd32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static uint32_t rgb(const uint8_t *quad) { return (uint32_t)quad[2] << 16 | (uint32_t)quad[1] << 8 | quad[0]; }
static void quad(uint8_t *p, uint32_t color) { p[0] = (uint8_t)color; p[1] = (uint8_t)(color >> 8); p[2] = (uint8_t)(color >> 16); p[3] = 0; }

void viewer_note_release(struct viewer_annotation *n)
{
    free(n->point); free(n->long_text); free(n->wang);
    n->point = NULL; n->long_text = NULL; n->wang = NULL; n->points = 0; n->wang_size = 0;
}
int viewer_note_copy(struct viewer_annotation *d, const struct viewer_annotation *s)
{
    *d = *s; d->point = NULL; d->long_text = NULL; d->wang = NULL;
    if (s->points) { d->point = malloc((size_t)s->points * 8); if (d->point) memcpy(d->point, s->point, (size_t)s->points * 8); }
    if (s->long_text) d->long_text = strdup(s->long_text);
    if (s->wang_size) { d->wang = malloc(s->wang_size); if (d->wang) memcpy(d->wang, s->wang, s->wang_size); }
    if ((s->points && !d->point) || (s->long_text && !d->long_text) || (s->wang_size && !d->wang)) {
        viewer_note_release(d); return -ENOMEM;
    }
    return 0;
}
const char *viewer_note_text(const struct viewer_annotation *n) { return n->long_text ? n->long_text : n->text; }
static int uses_points(unsigned kind) { return kind == VIEWER_NOTE_FREEHAND || kind == VIEWER_NOTE_POLYGON || kind == VIEWER_NOTE_FILLED_POLYGON; }
void viewer_note_bounds(const struct viewer_annotation *n, int *l, int *t, int *r, int *b)
{
    int x0 = n->x < n->x2 ? n->x : n->x2, x1 = n->x < n->x2 ? n->x2 : n->x;
    int y0 = n->y < n->y2 ? n->y : n->y2, y1 = n->y < n->y2 ? n->y2 : n->y;
    if (uses_points(n->kind) && n->points) {
        x0 = x1 = n->point[0]; y0 = y1 = n->point[1];
        for (unsigned i = 1; i < n->points; i++) {
            int x = n->point[2 * i], y = n->point[2 * i + 1];
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
    }
    *l = x0; *t = y0; *r = x1; *b = y1;
}
static void turn_point(int *x, int *y, int turns, int w, int h)
{
    for (int i = 0; i < turns; i++) {   /* clockwise: (x, y) -> (h - 1 - y, x) */
        int nx = h - 1 - *y, ny = *x; *x = nx; *y = ny;
        int t = w; w = h; h = t;
    }
}
void viewer_note_turn(struct viewer_annotation *n, int turns, int w, int h)
{
    turns = ((turns % 4) + 4) % 4;
    if (!turns) return;
    turn_point(&n->x, &n->y, turns, w, h);
    turn_point(&n->x2, &n->y2, turns, w, h);
    for (unsigned i = 0; i < n->points; i++) turn_point(&n->point[2 * i], &n->point[2 * i + 1], turns, w, h);
    /* Boxes stay boxes: keep x,y the upper-left corner after the turn. */
    if (n->kind != VIEWER_NOTE_LINE) {
        int l = n->x < n->x2 ? n->x : n->x2, r = n->x < n->x2 ? n->x2 : n->x;
        int t = n->y < n->y2 ? n->y : n->y2, b = n->y < n->y2 ? n->y2 : n->y;
        n->x = l; n->y = t; n->x2 = r; n->y2 = b;
    }
    n->rotation = (n->rotation + (unsigned)turns) & 3;
}
void viewer_note_move(struct viewer_annotation *n, int dx, int dy)
{
    n->x += dx; n->y += dy; n->x2 += dx; n->y2 += dy;
    for (unsigned i = 0; i < n->points; i++) { n->point[2 * i] += dx; n->point[2 * i + 1] += dy; }
}

/* ---- reading ---------------------------------------------------------- */
struct wang_mark {
    uint8_t attributes[WANG_ATTRIBUTES];
    uint8_t *kept; size_t kept_size;          /* raw type-6 blocks kept verbatim */
    const uint8_t *points; uint32_t point_count;
    const uint8_t *text; uint32_t text_size; int orientation; unsigned scale; int has_text;
};
static int keep(struct wang_mark *m, const uint8_t *block, size_t n)
{
    if (n > VIEWER_MAX_FILE - m->kept_size) return -EFBIG;
    uint8_t *k = realloc(m->kept, m->kept_size + n);
    if (!k) return -ENOMEM;
    memcpy(k + m->kept_size, block, n); m->kept = k; m->kept_size += n; return 0;
}
static int finish(struct wang_mark *m, unsigned page, struct viewer_annotation *out)
{
    const uint8_t *a = m->attributes;
    unsigned type = rd32(a);
    int32_t left = (int32_t)rd32(a + 4), top = (int32_t)rd32(a + 8), right = (int32_t)rd32(a + 12), bottom = (int32_t)rd32(a + 16);
    memset(out, 0, sizeof(*out));
    out->page = page; out->color = rgb(a + 20); out->color2 = rgb(a + 24); out->highlight = rd32(a + 28) != 0;
    out->width = rd32(a + 36); out->hidden = rd32(a + 116) == 0; out->orientation = m->orientation; out->scale = m->scale;
    out->x = left; out->y = top; out->x2 = right > left ? right - 1 : left; out->y2 = bottom > top ? bottom - 1 : top;
    int e = 0;
    switch (type) {
    case WANG_LINE: case WANG_FREEHAND: case WANG_POLYGON: case WANG_FILLED_POLYGON:
        if (!m->points || m->point_count < (type == WANG_LINE ? 2u : 1u) || m->point_count > VIEWER_NOTE_POINTS) return -EINVAL;
        if (type == WANG_LINE && m->point_count == 2) {
            out->kind = VIEWER_NOTE_LINE;
            out->x = left + (int32_t)rd32(m->points); out->y = top + (int32_t)rd32(m->points + 4);
            out->x2 = left + (int32_t)rd32(m->points + 8); out->y2 = top + (int32_t)rd32(m->points + 12);
            break;
        }
        out->kind = type == WANG_POLYGON ? VIEWER_NOTE_POLYGON : type == WANG_FILLED_POLYGON ? VIEWER_NOTE_FILLED_POLYGON : VIEWER_NOTE_FREEHAND;
        if (type == WANG_LINE) out->wang_type = WANG_LINE;   /* a straight line of several segments */
        out->point = malloc((size_t)m->point_count * 8);
        if (!out->point) return -ENOMEM;
        out->points = m->point_count;
        for (uint32_t i = 0; i < m->point_count; i++) {
            out->point[2 * i] = left + (int32_t)rd32(m->points + 8 * i);
            out->point[2 * i + 1] = top + (int32_t)rd32(m->points + 8 * i + 4);
        }
        break;
    case WANG_HOLLOW: out->kind = VIEWER_NOTE_RECT; break;
    case WANG_FILLED: out->kind = out->highlight ? VIEWER_NOTE_HIGHLIGHT : VIEWER_NOTE_FILLED; break;
    case WANG_TEXT: case WANG_TEXT_FILE: case WANG_STAMP: case WANG_NOTE:
        if (!m->has_text) return -EINVAL;
        out->kind = type == WANG_STAMP ? VIEWER_NOTE_STAMP : type == WANG_NOTE ? VIEWER_NOTE_NOTE : VIEWER_NOTE_TEXT;
        if (type == WANG_TEXT_FILE) out->wang_type = WANG_TEXT_FILE;
        {
            size_t length = strnlen((const char *)m->text, m->text_size);
            if (length < sizeof(out->text)) { memcpy(out->text, m->text, length); out->text[length] = 0; }
            else {
                out->long_text = malloc(length + 1);
                if (!out->long_text) return -ENOMEM;
                memcpy(out->long_text, m->text, length); out->long_text[length] = 0;
            }
        }
        break;
    default:
        out->kind = VIEWER_NOTE_FOREIGN; out->wang_type = type; break;
    }
    /* Keep the attribute record and every named block not rebuilt here. */
    out->wang_size = WANG_ATTRIBUTES + m->kept_size;
    out->wang = malloc(out->wang_size);
    if (!out->wang) e = -ENOMEM;
    else { memcpy(out->wang, a, WANG_ATTRIBUTES); if (m->kept_size) memcpy(out->wang + WANG_ATTRIBUTES, m->kept, m->kept_size); }
    if (e) viewer_note_release(out);
    return e;
}
int viewer_wang_read(const uint8_t *p, size_t n, unsigned page, struct viewer_annotation *notes, unsigned room, unsigned *count)
{
    *count = 0;
    if (!p || n < 8) return -EINVAL;
    if (rd32(p + 4) != 1) return rd32(p + 4) == 0 ? -ENOTSUP : -EINVAL;
    struct wang_mark m = {0}; int active = 0, e = 0;
    size_t at = 8;
    while (!e && at < n) {
        if (n - at < 8) { e = -EINVAL; break; }
        uint32_t type = rd32(p + at), size = rd32(p + at + 4);
        const uint8_t *block = p + at; at += 8;
        if (size > n - at) { e = -EINVAL; break; }
        if (type == 5) {
            if (size != WANG_ATTRIBUTES) { e = -EINVAL; break; }
            if (active) {
                if (*count == room) { e = -EFBIG; break; }
                e = finish(&m, page, &notes[*count]); if (!e) (*count)++;
            }
            free(m.kept); memset(&m, 0, sizeof(m)); active = 1;
            memcpy(m.attributes, p + at, WANG_ATTRIBUTES); at += size;
        } else if (type == 2 || type == 6) {
            if (size != 12) { e = -EINVAL; break; }
            char name[9] = {0}; memcpy(name, p + at, 8);
            uint32_t data = rd32(p + at + 8); at += 12;
            if (data > n - at) { e = -EINVAL; break; }
            const uint8_t *d = p + at; at += data;
            if (type == 2) continue;            /* defaults for new marks */
            if (!active) { e = -EINVAL; break; }
            unsigned kind = rd32(m.attributes);
            int points = kind == WANG_LINE || kind == WANG_FREEHAND || kind == WANG_POLYGON || kind == WANG_FILLED_POLYGON;
            if (!strcmp(name, "OiIndex")) continue;   /* renumbered on save */
            if (!strcmp(name, "OiAnoDat") && points) {
                if (data < 8) { e = -EINVAL; break; }
                uint32_t max = rd32(d), used = rd32(d + 4);
                if (used > max || max > VIEWER_NOTE_POINTS || data != 8 + 8 * max) { e = -EINVAL; break; }
                m.points = d + 8; m.point_count = used;
            } else if (!strcmp(name, "OiAnText") && kind >= WANG_TEXT && kind <= WANG_NOTE) {
                if (data < 16) { e = -EINVAL; break; }
                uint32_t length = rd32(d + 12);
                if (length > data - 16 || length > VIEWER_NOTE_TEXT_MAX) { e = -EINVAL; break; }
                m.orientation = (int32_t)rd32(d); m.scale = rd32(d + 8);
                m.text = d + 16; m.text_size = length; m.has_text = 1;
            } else e = keep(&m, block, 20u + data);
        } else e = -EINVAL;
    }
    if (!e && active) {
        if (*count == room) e = -EFBIG;
        else { e = finish(&m, page, &notes[*count]); if (!e) (*count)++; }
    }
    free(m.kept);
    if (e) { for (unsigned i = 0; i < *count; i++) viewer_note_release(&notes[i]); *count = 0; }
    return e;
}

/* ---- writing ---------------------------------------------------------- */
struct wang_out { uint8_t *p; size_t n, cap; int error; };
static void put(struct wang_out *o, const void *data, size_t n)
{
    if (o->error) return;
    if (n > VIEWER_MAX_FILE - o->n) { o->error = -EFBIG; return; }
    if (o->n + n > o->cap) {
        size_t cap = o->cap ? o->cap : 512;
        while (cap < o->n + n) cap *= 2;
        uint8_t *q = realloc(o->p, cap);
        if (!q) { o->error = -ENOMEM; return; }
        o->p = q; o->cap = cap;
    }
    memcpy(o->p + o->n, data, n); o->n += n;
}
static void put32(struct wang_out *o, uint32_t v) { uint8_t b[4]; wr32(b, v); put(o, b, 4); }
static void named(struct wang_out *o, uint32_t type, const char *name, const void *data, uint32_t n)
{
    uint8_t h[20] = {0};
    wr32(h, type); wr32(h + 4, 12); memcpy(h + 8, name, strlen(name)); wr32(h + 16, n);
    put(o, h, 20); put(o, data, n);
}
static unsigned wang_type(const struct viewer_annotation *n)
{
    if (n->wang_type) return n->wang_type;
    switch (n->kind) {
    case VIEWER_NOTE_LINE: return WANG_LINE;
    case VIEWER_NOTE_FREEHAND: return WANG_FREEHAND;
    case VIEWER_NOTE_RECT: return WANG_HOLLOW;
    case VIEWER_NOTE_HIGHLIGHT: case VIEWER_NOTE_FILLED: return WANG_FILLED;
    case VIEWER_NOTE_TEXT: return WANG_TEXT;
    case VIEWER_NOTE_STAMP: return WANG_STAMP;
    case VIEWER_NOTE_NOTE: return WANG_NOTE;
    case VIEWER_NOTE_POLYGON: return WANG_POLYGON;
    case VIEWER_NOTE_FILLED_POLYGON: return WANG_FILLED_POLYGON;
    default: return 0;
    }
}
/* Text marks typed at a point get the box their text occupies. */
static void text_box(const struct viewer_annotation *n, int *l, int *t, int *r, int *b)
{
    viewer_note_bounds(n, l, t, r, b);
    if (n->x2 == n->x && n->y2 == n->y) {
        const char *text = viewer_note_text(n);
        int width = du_text_width(text) + 4;
        *r = *l + (width > 4 ? width : 16) - 1; *b = *t + DU_ROW - 1;
    }
}
static int write_mark(struct wang_out *o, const struct viewer_annotation *n, unsigned index)
{
    unsigned type = wang_type(n);
    uint8_t a[WANG_ATTRIBUTES];
    const uint8_t *kept = NULL; size_t kept_size = 0;
    if (n->wang_size >= WANG_ATTRIBUTES) {
        memcpy(a, n->wang, WANG_ATTRIBUTES); kept = n->wang + WANG_ATTRIBUTES; kept_size = n->wang_size - WANG_ATTRIBUTES;
    } else {
        /* A new mark: LOGFONT 12-point Arial, visible, saved now. */
        memset(a, 0, sizeof(a));
        wr32(a, type);
        if (type >= WANG_TEXT && type <= WANG_NOTE) {
            wr32(a + 48, 12); wr32(a + 64, 400); memcpy(a + 76, "Arial", 5);
        }
        wr32(a + 112, (uint32_t)time(NULL)); wr32(a + 116, 1); wr32(a + 120, 0x0FF83F);
    }
    if (!type) return -EINVAL;
    int l, t, r, b;
    if (n->kind == VIEWER_NOTE_TEXT || n->kind == VIEWER_NOTE_STAMP || n->kind == VIEWER_NOTE_NOTE) text_box(n, &l, &t, &r, &b);
    else viewer_note_bounds(n, &l, &t, &r, &b);
    if (n->kind != VIEWER_NOTE_FOREIGN) {
        wr32(a + 4, (uint32_t)l); wr32(a + 8, (uint32_t)t); wr32(a + 12, (uint32_t)(r + 1)); wr32(a + 16, (uint32_t)(b + 1));
        quad(a + 20, n->color); quad(a + 24, n->color2);
        wr32(a + 28, n->highlight || n->kind == VIEWER_NOTE_HIGHLIGHT);
        wr32(a + 36, n->width ? n->width : n->kind <= VIEWER_NOTE_RECT || n->kind == VIEWER_NOTE_FREEHAND ||
                     n->kind == VIEWER_NOTE_POLYGON || n->kind == VIEWER_NOTE_FILLED_POLYGON ? 1 : 0);
        wr32(a + 116, !n->hidden);
    } else {
        /* Kept marks move by their bounds only. */
        int32_t dx = l - (int32_t)rd32(a + 4), dy = t - (int32_t)rd32(a + 8);
        wr32(a + 12, rd32(a + 12) + (uint32_t)dx); wr32(a + 16, rd32(a + 16) + (uint32_t)dy);
        wr32(a + 4, (uint32_t)l); wr32(a + 8, (uint32_t)t);
    }
    put32(o, 5); put32(o, WANG_ATTRIBUTES); put(o, a, WANG_ATTRIBUTES);
    /* OiGroup comes first; a kept group name is reused. */
    int group = 0;
    for (size_t at = 0; at + 20 <= kept_size;) {
        uint32_t data = rd32(kept + at + 16);
        if (!memcmp(kept + at + 8, "OiGroup\0", 8)) { put(o, kept + at, 20u + data); group = 1; }
        at += 20u + data;
    }
    if (!group) named(o, 6, "OiGroup", "[Untitled]", 11);
    char number[16]; int digits = snprintf(number, sizeof(number), "%u", index);
    named(o, 6, "OiIndex", number, (uint32_t)digits + 1);
    if (n->kind == VIEWER_NOTE_LINE || uses_points(n->kind)) {
        int32_t line[4] = {n->x - l, n->y - t, n->x2 - l, n->y2 - t};
        unsigned count = n->kind == VIEWER_NOTE_LINE ? 2 : n->points;
        if (!count || count > VIEWER_NOTE_POINTS) return -EINVAL;
        uint8_t h[20] = {0};
        wr32(h, 6); wr32(h + 4, 12); memcpy(h + 8, "OiAnoDat", 8); wr32(h + 16, 8 + 8 * count);
        put(o, h, 20); put32(o, count); put32(o, count);
        for (unsigned i = 0; i < count; i++) {
            put32(o, (uint32_t)(n->kind == VIEWER_NOTE_LINE ? line[2 * i] : n->point[2 * i] - l));
            put32(o, (uint32_t)(n->kind == VIEWER_NOTE_LINE ? line[2 * i + 1] : n->point[2 * i + 1] - t));
        }
    } else if (n->kind == VIEWER_NOTE_TEXT || n->kind == VIEWER_NOTE_STAMP || n->kind == VIEWER_NOTE_NOTE) {
        const char *text = viewer_note_text(n);
        size_t length = strlen(text) + 1;
        if (length > VIEWER_NOTE_TEXT_MAX || (n->kind == VIEWER_NOTE_STAMP && length > 256)) return -EINVAL;
        uint8_t h[20] = {0}, head[16];
        wr32(h, 6); wr32(h + 4, 12); memcpy(h + 8, "OiAnText", 8); wr32(h + 16, 16 + (uint32_t)length);
        wr32(head, (uint32_t)n->orientation); wr32(head + 4, 1000); wr32(head + 8, n->scale ? n->scale : 1000); wr32(head + 12, (uint32_t)length);
        put(o, h, 20); put(o, head, 16); put(o, text, length);
    }
    for (size_t at = 0; at + 20 <= kept_size;) {
        uint32_t data = rd32(kept + at + 16);
        if (memcmp(kept + at + 8, "OiGroup\0", 8)) put(o, kept + at, 20u + data);
        at += 20u + data;
    }
    return o->error;
}
int viewer_wang_write(const struct viewer_annotation *notes, unsigned count, unsigned page, uint8_t **out, size_t *size)
{
    *out = NULL; *size = 0;
    unsigned marks = 0;
    for (unsigned i = 0; i < count; i++) {
        if (notes[i].page != page) continue;
        if (notes[i].raw_page) {
            /* A page block this Viewer cannot edit is written back unchanged. */
            *out = malloc(notes[i].wang_size);
            if (!*out) return -ENOMEM;
            memcpy(*out, notes[i].wang, notes[i].wang_size); *size = notes[i].wang_size; return 0;
        }
        marks++;
    }
    if (!marks) return 0;
    struct wang_out o = {0};
    put32(&o, 0); put32(&o, 1);
    named(&o, 2, "OiGroup", "[Untitled]", 11);
    char next[16]; int digits = snprintf(next, sizeof(next), "%u", marks);
    named(&o, 2, "OiIndex", next, (uint32_t)digits + 1);
    unsigned index = 0;
    for (unsigned i = 0; i < count && !o.error; i++)
        if (notes[i].page == page) { int e = write_mark(&o, &notes[i], index++); if (e && !o.error) o.error = e; }
    if (o.error) { free(o.p); return o.error; }
    *out = o.p; *size = o.n; return 0;
}
