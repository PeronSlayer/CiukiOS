/* SPDX-License-Identifier: MIT */
#include <ciuki/font.h>
#include "../sysroot-overlay/include/ciuki/registry.h"
/* libfont also serves small SDK programs without libreg. Toolkit applications
 * already use libreg; optional weak imports keep that dependency optional. */
#pragma weak reg_open_root
#pragma weak reg_get_binary
#pragma weak reg_close_root
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H
#include FT_DRIVER_H
#include FT_TRUETYPE_TABLES_H
#include FT_OUTLINE_H

#define FONT_FILE_MAX (8u * 1024u * 1024u)
#define CIUKI_FONT_CHAIN_MAX 16 /* fx-browser2: faces in one explicit chain */
#define CIUKI_FONT_RANGES_MAX 64 /* fx-browser2: unicode-range pairs of a face */
#define GLYPH_BYTES_MAX (64u * 1024u)
struct cache_entry {
    unsigned glyph, size, phase;
    uint64_t used;
    int valid;
    FT_Pos lsb_delta, rsb_delta;
    struct ciuki_font_bitmap bitmap;
    int next;                                     /* bucket chain, -1 ends */
};
/* fx-24: measuring (layout) needs only a glyph's hinted advance and its
 * lsb/rsb deltas, not its coverage. NetSurf's layout of one encyclopedia
 * article measured 13,000 strings; through the 128-glyph bitmap cache every
 * miss loaded, hinted and rendered a glyph, and every lookup scanned all 128
 * entries. Measures now use a direct-mapped metrics cache (hinted
 * FT_Load_Glyph with the same flags, no rendering: FT_Render_Glyph changes
 * neither the advance nor the deltas, so measure and paint still agree
 * exactly), Latin-1 code points skip the cmap search, and bitmap lookups use
 * bucket chains instead of a linear scan. */
#define METRIC_SLOTS 512u
#define BITMAP_BUCKETS 256u   /* fx-nsresponsive round 2: 64 for 128 entries; chains stay short at 512 */
struct metric_entry { unsigned glyph, size; int32_t advance; FT_Pos lsb_delta, rsb_delta; };
struct ciuki_font_face {
    pthread_mutex_t mutex;
    uint8_t *data;
    size_t length;
    FT_Library library;
    FT_Face ft;
    struct FT_MemoryRec_ memory;
    int allocation_failed;
    unsigned size;
    struct ciuki_font_metrics metrics;
    struct ciuki_font_classification classification;
    struct ciuki_font_cache_stats stats;
    uint64_t clock;
    struct cache_entry cache[CIUKI_FONT_CACHE_GLYPHS];
    int bucket[BITMAP_BUCKETS];                   /* first cache index, -1 empty */
    struct metric_entry metric[METRIC_SLOTS];     /* size 0: empty */
    uint32_t latin[256];                          /* glyph+1 for U+0000..U+00FF, 0 unknown */
    char fallback_path[512];
    struct ciuki_font_face *fallback;
    int fallback_tried;
    unsigned fallback_count, fallback_slot, fallback_absent;
    char fallback_files[16][128];
    int kerning;                                  /* FT_HAS_KERNING */
    int linear;                                   /* fx-browser2-js: advances are the unhinted linear ones (fractional 26.6) */
    struct ciuki_font_face *next;                 /* fx-browser2: explicit chain, not owned */
    uint32_t ranges[CIUKI_FONT_RANGES_MAX * 2];   /* fx-browser2: unicode-range pairs, none = all */
    unsigned n_ranges;
};
static unsigned bucket_of(unsigned glyph, unsigned size) { return (glyph * 31u + size) % BITMAP_BUCKETS; }
/* fx-browser2-js round 4: sub-pixel positioning in quarters of a pixel (as Skia and Gecko do): the glyph is rendered with
 * its outline shifted right by phase/4 px; only for faces in linear-advance (browser) mode. */
#define PHASES 4u
static void index_reset(struct ciuki_font_face *f)
{
    for (unsigned i = 0; i < BITMAP_BUCKETS; i++) f->bucket[i] = -1;
    for (unsigned i = 0; i < CIUKI_FONT_CACHE_GLYPHS; i++) f->cache[i].next = -1;
    memset(f->metric, 0, sizeof(f->metric));
}
static int fail(int e) { errno = e; return -1; }
static int ft_fail(FT_Error e) { return fail(e == FT_Err_Out_Of_Memory ? ENOMEM : EINVAL); }
static void *ft_alloc(FT_Memory memory, long size)
{
    void *p = malloc((size_t)size);
    if (!p) ((struct ciuki_font_face *)memory->user)->allocation_failed = 1;
    return p;
}
static void ft_free(FT_Memory memory, void *p) { (void)memory; free(p); }
static void *ft_realloc(FT_Memory memory, long old_size, long size, void *block)
{
    (void)old_size;
    void *p = realloc(block, (size_t)size);
    if (!p && size) ((struct ciuki_font_face *)memory->user)->allocation_failed = 1;
    return p;
}
static int face_error(struct ciuki_font_face *f, FT_Error error)
{ return f->allocation_failed ? fail(ENOMEM) : ft_fail(error); }
static unsigned be16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static uint32_t be32(const uint8_t *p) { return (uint32_t)be16(p) << 16 | be16(p + 2); }
static int signed16(const uint8_t *p) { unsigned v = be16(p); return v < 32768 ? (int)v : (int)v - 65536; }
static int range(size_t total, size_t off, size_t n) { return off <= total && n <= total - off; }
static const uint8_t *table(struct ciuki_font_face *f, const char *tag, size_t minimum, size_t *length)
{
    unsigned count = be16(f->data + 4);
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *r = f->data + 12 + i * 16;
        if (!memcmp(r, tag, 4)) {
            size_t off = be32(r + 8), n = be32(r + 12);
            if (n < minimum || !range(f->length, off, n)) return NULL;
            if (length) *length = n;
            return f->data + off;
        }
    }
    return NULL;
}
static unsigned utf8_encode(uint32_t cp, char *out)
{
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xc0 | cp >> 6); out[1] = (char)(0x80 | (cp & 63)); return 2; }
    if (cp < 0x10000) {
        out[0] = (char)(0xe0 | cp >> 12); out[1] = (char)(0x80 | (cp >> 6 & 63)); out[2] = (char)(0x80 | (cp & 63)); return 3;
    }
    out[0] = (char)(0xf0 | cp >> 18); out[1] = (char)(0x80 | (cp >> 12 & 63));
    out[2] = (char)(0x80 | (cp >> 6 & 63)); out[3] = (char)(0x80 | (cp & 63)); return 4;
}
static void font_name(struct ciuki_font_face *f, unsigned id, char *out)
{
    size_t length;
    const uint8_t *t = table(f, "name", 6, &length);
    int best = -1;
    if (!t || !range(length, 6, (size_t)be16(t + 2) * 12)) return;
    size_t strings = be16(t + 4);
    for (unsigned i = 0; i < be16(t + 2); i++) {
        const uint8_t *r = t + 6 + i * 12;
        unsigned platform = be16(r), encoding = be16(r + 2), language = be16(r + 4);
        if (be16(r + 6) != id || !(platform == 0 || (platform == 3 && (encoding == 0 || encoding == 1 || encoding == 10)))) continue;
        int score = platform == 3 ? (language == 0x409 ? 3 : 2) : 1;
        size_t off = strings + be16(r + 10), n = be16(r + 8), used = 0;
        if (score <= best || (n & 1) || !range(length, off, n)) continue;
        for (size_t j = 0; j < n; j += 2) {
            uint32_t cp = be16(t + off + j);
            if (cp >= 0xd800 && cp <= 0xdbff && j + 3 < n) {
                unsigned lo = be16(t + off + j + 2);
                if (lo >= 0xdc00 && lo <= 0xdfff) { cp = 0x10000 + ((cp - 0xd800) << 10) + lo - 0xdc00; j += 2; }
            }
            if (cp >= 0xd800 && cp <= 0xdfff) cp = 0xfffd;
            if (!cp) cp = 0xfffd;
            char encoded[4]; unsigned bytes = utf8_encode(cp, encoded);
            if (used + bytes >= CIUKI_FONT_NAME_MAX) break;
            memcpy(out + used, encoded, bytes); used += bytes;
        }
        out[used] = 0; best = score;
    }
}
/* This bounded sfnt envelope is corruption detection, not a hostile-font
 * validator. The native store remains trusted and immutable. */
static int initialise(struct ciuki_font_face *f)
{
    if (f->length < 12 || be32(f->data) != 0x10000 || !be16(f->data + 4) ||
        !range(f->length, 12, (size_t)be16(f->data + 4) * 16)) return fail(EINVAL);
    for (unsigned i = 0; i < be16(f->data + 4); i++) {
        const uint8_t *r = f->data + 12 + i * 16;
        if (!range(f->length, be32(r + 8), be32(r + 12))) return fail(EINVAL);
    }
    const uint8_t *head = table(f, "head", 54, NULL), *hhea = table(f, "hhea", 36, NULL), *maxp = table(f, "maxp", 6, NULL);
    if (!head || !hhea || !maxp || !table(f, "cmap", 4, NULL) || !table(f, "glyf", 0, NULL)) return fail(EINVAL);
    unsigned upem = be16(head + 18), glyphs = be16(maxp + 4), hm = be16(hhea + 34), fmt = be16(head + 50);
    if (upem < 16 || upem > 16384 || !glyphs || !hm || hm > glyphs || fmt > 1 ||
        !table(f, "hmtx", hm * 4u + (glyphs - hm) * 2u, NULL) ||
        !table(f, "loca", (glyphs + 1u) * (fmt ? 4u : 2u), NULL)) return fail(EINVAL);
    f->memory = (struct FT_MemoryRec_){f, ft_alloc, ft_free, ft_realloc};
    FT_Error error = FT_New_Library(&f->memory, &f->library);
    if (!error) FT_Add_Default_Modules(f->library);
    /* Default module registration has no error return. The allocator records
     * failure so an incomplete library can never look like a usable face. */
    if (f->allocation_failed) return fail(ENOMEM);
    unsigned interpreter = TT_INTERPRETER_VERSION_35;
    if (!error) error = FT_Property_Set(f->library, "truetype", "interpreter-version", &interpreter);
    if (!error) error = FT_New_Memory_Face(f->library, f->data, (FT_Long)f->length, 0, &f->ft);
    /* Optional setup allocations can fail while face creation still succeeds. */
    if (f->allocation_failed) return fail(ENOMEM);
    if (!error && FT_Select_Charmap(f->ft, FT_ENCODING_MS_SYMBOL))
        error = FT_Select_Charmap(f->ft, FT_ENCODING_UNICODE);
    if (error) return face_error(f, error);
    f->metrics.units_per_em = upem; f->metrics.glyph_count = glyphs;
    f->metrics.ascent = signed16(hhea + 4); f->metrics.descent = signed16(hhea + 6); f->metrics.line_gap = signed16(hhea + 8);
    struct ciuki_font_classification *classification = &f->classification;
    classification->weight = f->ft->style_flags & FT_STYLE_FLAG_BOLD ? 700 : 400;
    classification->selection = (f->ft->style_flags & FT_STYLE_FLAG_ITALIC ? 1 : 0) |
                                (f->ft->style_flags & FT_STYLE_FLAG_BOLD ? 32 : 0);
    const uint8_t *class_os2 = table(f, "OS/2", 42, NULL);
    if (class_os2) {
        classification->family_class = be16(class_os2 + 30);
        memcpy(classification->panose, class_os2 + 32, sizeof(classification->panose));
        unsigned weight = be16(class_os2 + 4);
        if (weight >= 1 && weight <= 1000) classification->weight = (uint16_t)weight;
    }
    class_os2 = table(f, "OS/2", 64, NULL);
    if (class_os2) classification->selection = be16(class_os2 + 62);
    const uint8_t *os2 = table(f, "OS/2", 78, NULL);
    if (os2) {
        f->metrics.has_os2 = 1;
        f->metrics.weight = be16(os2 + 4); f->metrics.selection = be16(os2 + 62);
        f->metrics.typo_ascent = signed16(os2 + 68); f->metrics.typo_descent = signed16(os2 + 70);
        f->metrics.typo_line_gap = signed16(os2 + 72); f->metrics.win_ascent = be16(os2 + 74); f->metrics.win_descent = be16(os2 + 76);
    }
    font_name(f, 1, f->metrics.family); font_name(f, 2, f->metrics.style);
    return 0;
}
/* fx-nsresponsive (browser area round 2): <ciuki/font.h>. NetSurf's UI
 * slice point. A glyph loaded into a cache (FT_Load_Glyph with hinting) is
 * 0.1-0.3 ms of the T23 model, so a measurement of a long run of new glyphs
 * (a paragraph's max-content width) was 5-8 ms in one call: the hook runs
 * after every glyph load and every 64 glyphs of a run. */
void (*ciuki_font_progress)(void);
static inline void loaded(void) { if (ciuki_font_progress) ciuki_font_progress(); }
/* fx-11: the face is read with one read(2) per FONT_READ_MAX bytes (the
 * kernel's CIUKI_IO_MAX), never through stdio. Ciuki's newlib is built with
 * HAVE_BLKSIZE, so a buffered fread refills st_blksize bytes per read(2), and
 * a FAT32 file reports its cluster (4 KiB on the system volume): a 410 KB
 * Liberation face took about 101 storage requests. On the T23 NetSurf's first
 * layout spent 2,117,000 of 2,175,000 us opening Sans Regular and Bold. One
 * large read lets FAT read contiguous clusters in 64 KiB runs. */
#define FONT_READ_MAX (1024u * 1024u)
int ciuki_font_open(const char *path, struct ciuki_font_face **out)
{
    if (!out) return fail(EINVAL);
    *out = NULL;
    if (!path) return fail(EINVAL);
    int flags = O_RDONLY;
#ifdef O_CLOEXEC /* the SDK defines it; strict-C host harnesses may not */
    flags |= O_CLOEXEC;
#endif
    int fd = open(path, flags);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st)) { int e = errno; close(fd); return fail(e); }
    if (!S_ISREG(st.st_mode) || st.st_size < 12 || (uint64_t)st.st_size > FONT_FILE_MAX) { close(fd); return fail(EINVAL); }
    size_t n = (size_t)st.st_size;
    struct ciuki_font_face *f = calloc(1, sizeof(*f));
    if (!f) { close(fd); return fail(ENOMEM); }
    f->data = malloc(n); f->length = n;
    if (!f->data) { close(fd); free(f); return fail(ENOMEM); }
    for (size_t done = 0; done < n;) {
        size_t want = n - done < FONT_READ_MAX ? n - done : FONT_READ_MAX;
        ssize_t r = read(fd, f->data + done, want);
        if (r < 0 && errno == EINTR) continue;
        /* As before: an I/O error is EIO, a file shorter than its size EINVAL. */
        if (r <= 0) { int e = r < 0 ? EIO : EINVAL; close(fd); free(f->data); free(f); return fail(e); }
        done += (size_t)r;
    }
    close(fd);
    if (initialise(f)) { int e = errno; if (f->ft) FT_Done_Face(f->ft); if (f->library) FT_Done_Library(f->library); free(f->data); free(f); return fail(e); }
    int e = pthread_mutex_init(&f->mutex, NULL);
    if (e) { FT_Done_Face(f->ft); FT_Done_Library(f->library); free(f->data); free(f); return fail(e); }
    const char *slash = strrchr(path, '/');
    size_t prefix = slash ? (size_t)(slash - path + 1) : 0;
    if (prefix + sizeof("DejaVuSans.ttf") <= sizeof(f->fallback_path)) {
        memcpy(f->fallback_path, path, prefix);
        memcpy(f->fallback_path + prefix, "DejaVuSans.ttf", sizeof("DejaVuSans.ttf"));
    }
    f->kerning = FT_HAS_KERNING(f->ft) ? 1 : 0;
    index_reset(f);
    *out = f; return 0;
}
static void clear_locked(struct ciuki_font_face *f)
{
    for (unsigned i = 0; i < CIUKI_FONT_CACHE_GLYPHS; i++) { free(f->cache[i].bitmap.coverage); memset(&f->cache[i], 0, sizeof(f->cache[i])); }
    f->stats.glyphs = 0; f->stats.bytes = 0;
    index_reset(f);
}
void ciuki_font_close(struct ciuki_font_face *f)
{
    if (!f) return;
    ciuki_font_close(f->fallback);
    clear_locked(f); pthread_mutex_destroy(&f->mutex); FT_Done_Face(f->ft); FT_Done_Library(f->library); free(f->data); free(f);
}
int ciuki_font_get_metrics(struct ciuki_font_face *f, struct ciuki_font_metrics *out)
{
    if (!f || !out) return fail(EINVAL);
    pthread_mutex_lock(&f->mutex); *out = f->metrics; pthread_mutex_unlock(&f->mutex); return 0;
}
int ciuki_font_codepages(struct ciuki_font_face *f,uint32_t out[2])
{
    if (!f || !out) return fail(EINVAL);
    pthread_mutex_lock(&f->mutex);
    const uint8_t *os2=table(f,"OS/2",86,NULL);
    int present=os2 && be16(os2)>=1;
    out[0]=present ? be32(os2+78) : 0;
    out[1]=present ? be32(os2+82) : 0;
    pthread_mutex_unlock(&f->mutex);
    return present ? 0 : fail(ENOENT);
}
int ciuki_font_get_classification(struct ciuki_font_face *f, struct ciuki_font_classification *out)
{
    if (!f || !out) return fail(EINVAL);
    pthread_mutex_lock(&f->mutex); *out = f->classification; pthread_mutex_unlock(&f->mutex); return 0;
}
static int scalar(uint32_t cp) { return cp <= 0x10ffff && !(cp >= 0xd800 && cp <= 0xdfff); }
static unsigned lookup(struct ciuki_font_face *f, uint32_t cp)
{
    if (f->ft->charmap && f->ft->charmap->encoding == FT_ENCODING_MS_SYMBOL) {
        if (cp < 256) cp += 0xf000;
        unsigned g = FT_Get_Char_Index(f->ft, cp);
        if (g || cp < 0xf000 || cp > 0xf0ff) return g;
        cp -= 0xf000;
    }
    return FT_Get_Char_Index(f->ft, cp);
}
int ciuki_font_lookup(struct ciuki_font_face *f, uint32_t cp, unsigned *out)
{
    if (!f || !out || !scalar(cp)) return fail(EINVAL);
    pthread_mutex_lock(&f->mutex); *out = lookup(f, cp); pthread_mutex_unlock(&f->mutex); return 0;
}
int ciuki_font_hmetrics(struct ciuki_font_face *f, unsigned glyph, int *advance, int *bearing)
{
    if (!f || !advance || !bearing || glyph >= f->metrics.glyph_count) return fail(EINVAL);
    pthread_mutex_lock(&f->mutex);
    const uint8_t *hhea = table(f, "hhea", 36, NULL), *hmtx = table(f, "hmtx", 4, NULL);
    unsigned count = be16(hhea + 34);
    *advance = (int)be16(hmtx + (glyph < count ? glyph : count - 1) * 4);
    *bearing = signed16(hmtx + (glyph < count ? glyph * 4 + 2 : count * 4 + (glyph - count) * 2));
    pthread_mutex_unlock(&f->mutex); return 0;
}
static int size_valid(unsigned size) { return size >= 64 && size <= 128 * 64; }
static int32_t scaled(struct ciuki_font_face *f, int units, unsigned size)
{
    int64_t v = (int64_t)units * size, half = f->metrics.units_per_em / 2;
    return (int32_t)((v < 0 ? v - half : v + half) / f->metrics.units_per_em);
}
int ciuki_font_get_size_metrics(struct ciuki_font_face *f, unsigned size, struct ciuki_font_size_metrics *out)
{
    if (!f || !out || !size_valid(size)) return fail(EINVAL);
    pthread_mutex_lock(&f->mutex);
    *out = (struct ciuki_font_size_metrics){scaled(f, f->metrics.ascent, size), scaled(f, f->metrics.descent, size),
        scaled(f, f->metrics.line_gap, size), scaled(f, (int)be16(table(f, "hhea", 36, NULL) + 10), size)};
    pthread_mutex_unlock(&f->mutex); return 0;
}
static int set_size(struct ciuki_font_face *f, unsigned size)
{
    if (f->size == size) return 0;
    f->allocation_failed = 0;
    FT_Error error = FT_Set_Char_Size(f->ft, 0, size, 72, 72);
    if (error || f->allocation_failed) return face_error(f, error);
    f->size = size; return 0;
}
static struct cache_entry *oldest(struct ciuki_font_face *f)
{
    struct cache_entry *result = NULL;
    for (unsigned i = 0; i < CIUKI_FONT_CACHE_GLYPHS; i++) if (f->cache[i].valid && (!result || f->cache[i].used < result->used)) result = &f->cache[i];
    return result;
}
static void evict(struct ciuki_font_face *f, struct cache_entry *e)
{
    int index = (int)(e - f->cache);
    for (int *link = &f->bucket[bucket_of(e->glyph, e->size)]; *link >= 0; link = &f->cache[*link].next)
        if (*link == index) { *link = e->next; break; }
    f->stats.bytes -= (size_t)e->bitmap.width * e->bitmap.height; f->stats.glyphs--; f->stats.evictions++;
    free(e->bitmap.coverage); memset(e, 0, sizeof(*e)); e->next = -1;
}
/* The advance of the loaded glyph in 26.6 pixels: the hinted one (rounded to whole pixels by the TrueType interpreter),
 * or with the linear option the unhinted linearHoriAdvance (16.16 pixels), which is what a layout engine with
 * fractional positions (Gecko, Blink) measures; a face without a linear advance keeps the hinted one. */
static FT_Pos glyph_advance(const struct ciuki_font_face *f, const FT_GlyphSlot slot)
{
    if (f->linear && slot->linearHoriAdvance > 0) return (FT_Pos)((slot->linearHoriAdvance + 512) >> 10);
    return slot->advance.x;
}
static struct cache_entry *cached(struct ciuki_font_face *f, unsigned glyph, unsigned size, unsigned phase)
{
    for (int i = f->bucket[bucket_of(glyph, size)]; i >= 0; i = f->cache[i].next) {
        struct cache_entry *e = &f->cache[i];
        if (e->valid && e->glyph == glyph && e->size == size && e->phase == phase) { e->used = ++f->clock; f->stats.hits++; return e; }
    }
    f->stats.misses++;
    if (set_size(f, size)) return NULL;
    f->allocation_failed = 0;
    FT_Error error = FT_Load_Glyph(f->ft, glyph, FT_LOAD_NO_BITMAP | (f->linear ? FT_LOAD_TARGET_LIGHT : FT_LOAD_TARGET_NORMAL));
    if (!error && phase && f->ft->glyph->format == FT_GLYPH_FORMAT_OUTLINE) FT_Outline_Translate(&f->ft->glyph->outline, (FT_Pos)(phase * 64 / PHASES), 0);
    if (!error) error = FT_Render_Glyph(f->ft->glyph, FT_RENDER_MODE_NORMAL);
    loaded();
    if (error || f->allocation_failed) { face_error(f, error); return NULL; }
    FT_GlyphSlot slot = f->ft->glyph;
    FT_Bitmap *b = &slot->bitmap;
    if (b->pixel_mode != FT_PIXEL_MODE_GRAY || b->width > 512 || b->rows > 512 ||
        (size_t)b->width * b->rows > GLYPH_BYTES_MAX || glyph_advance(f, slot) < INT32_MIN || glyph_advance(f, slot) > INT32_MAX) { fail(EOVERFLOW); return NULL; }
    size_t bytes = (size_t)b->width * b->rows;
    uint8_t *pixels = bytes ? malloc(bytes) : NULL;
    if (bytes && !pixels) { fail(ENOMEM); return NULL; }
    for (unsigned row = 0; row < b->rows && b->width; row++) {
        const uint8_t *src = b->buffer + (b->pitch >= 0 ? (size_t)row * b->pitch : (size_t)(b->rows - 1 - row) * (size_t)-(int64_t)b->pitch);
        memcpy(pixels + (size_t)row * b->width, src, b->width);
    }
    while (f->stats.glyphs == CIUKI_FONT_CACHE_GLYPHS || bytes > CIUKI_FONT_CACHE_BYTES - f->stats.bytes) evict(f, oldest(f));
    struct cache_entry *entry = NULL;
    for (unsigned i = 0; i < CIUKI_FONT_CACHE_GLYPHS; i++) if (!f->cache[i].valid) { entry = &f->cache[i]; break; }
    entry->glyph = glyph; entry->size = size; entry->phase = phase; entry->valid = 1; entry->used = ++f->clock;
    entry->lsb_delta = slot->lsb_delta; entry->rsb_delta = slot->rsb_delta;
    entry->bitmap = (struct ciuki_font_bitmap){b->width, b->rows, b->width, slot->bitmap_left, -slot->bitmap_top, (int32_t)glyph_advance(f, slot), pixels};
    unsigned bucket = bucket_of(glyph, size);
    entry->next = f->bucket[bucket]; f->bucket[bucket] = (int)(entry - f->cache);
    f->stats.bytes += bytes; f->stats.glyphs++;
    return entry;
}
/* The metrics of one glyph at one size, as cached() would record them. */
static int metrics(struct ciuki_font_face *f, unsigned glyph, unsigned size, int32_t *advance, FT_Pos *lsb, FT_Pos *rsb)
{
    struct metric_entry *m = &f->metric[(glyph * 2654435761u ^ size * 40503u) % METRIC_SLOTS];
    if (m->size != size || m->glyph != glyph) {
        if (set_size(f, size)) return -1;
        f->allocation_failed = 0;
        FT_Error error = FT_Load_Glyph(f->ft, glyph, FT_LOAD_NO_BITMAP | (f->linear ? FT_LOAD_TARGET_LIGHT : FT_LOAD_TARGET_NORMAL));
        loaded();
        if (error || f->allocation_failed) return face_error(f, error);
        FT_GlyphSlot slot = f->ft->glyph;
        if (glyph_advance(f, slot) < INT32_MIN || glyph_advance(f, slot) > INT32_MAX) return fail(EOVERFLOW);
        *m = (struct metric_entry){glyph, size, (int32_t)glyph_advance(f, slot), slot->lsb_delta, slot->rsb_delta};
    }
    *advance = m->advance; *lsb = m->lsb_delta; *rsb = m->rsb_delta;
    return 0;
}
static unsigned char_index(struct ciuki_font_face *f, uint32_t cp)
{
    if (cp >= 256) return lookup(f, cp);
    if (!f->latin[cp]) f->latin[cp] = lookup(f, cp) + 1u;
    return f->latin[cp] - 1u;
}
int ciuki_font_raster(struct ciuki_font_face *f, unsigned glyph, unsigned size, struct ciuki_font_bitmap *out)
{
    if (!f || !out || glyph >= f->metrics.glyph_count || !size_valid(size)) return fail(EINVAL);
    memset(out, 0, sizeof(*out)); pthread_mutex_lock(&f->mutex);
    struct cache_entry *entry = cached(f, glyph, size, 0);
    struct ciuki_font_bitmap *b = entry ? &entry->bitmap : NULL;
    int result = -1;
    if (b) {
        size_t n = (size_t)b->width * b->height;
        uint8_t *copy = n ? malloc(n) : NULL;
        if (!n || copy) { *out = *b; out->coverage = copy; if (n) memcpy(copy, b->coverage, n); result = 0; }
        else fail(ENOMEM);
    }
    pthread_mutex_unlock(&f->mutex); return result;
}
void ciuki_font_bitmap_free(struct ciuki_font_bitmap *b) { if (b) { free(b->coverage); memset(b, 0, sizeof(*b)); } }
static uint32_t decode(const unsigned char **p, size_t *left)
{
    const unsigned char *s = *p;
    unsigned c = s[0], n = c < 0x80 ? 1 : c >= 0xc2 && c <= 0xdf ? 2 : c >= 0xe0 && c <= 0xef ? 3 : c >= 0xf0 && c <= 0xf4 ? 4 : 0;
    uint32_t cp = n == 1 ? c : n == 2 ? c & 31 : n == 3 ? c & 15 : c & 7;
    int valid = n && n <= *left;
    for (unsigned i = 1; valid && i < n; i++) {
        if ((s[i] & 0xc0) != 0x80) valid = 0;
        else cp = cp << 6 | (s[i] & 63);
    }
    if (!valid || !scalar(cp) || (n == 2 && cp < 0x80) || (n == 3 && cp < 0x800) || (n == 4 && cp < 0x10000)) { n = 1; cp = 0xfffd; }
    *p += n; *left -= n; return cp;
}
/* Called under the base face lock. The native registry's binary value is an
 * ordered UTF-8 MULTI_SZ of filename,family entries, like GDI SystemLink.
 * Names must be plain files in the base face's store or /System/fonts.
 * Keep only one linked engine resident, independent of the list length. */
static void fallback_config(struct ciuki_font_face *f)
{
    if (f->fallback_tried) return;
    /* The SystemLink list is read once per face; the target's 4 KiB frame
     * limit keeps it off the stack. Without memory, retry on the next miss. */
    enum { LIST_BYTES = 4096 };
    char *list = malloc(LIST_BYTES); size_t bytes = LIST_BYTES - 2;
    if (!list) return;
    f->fallback_tried = 1;
    int configured = 0;
    if (reg_open_root && reg_get_binary && reg_close_root) {
        struct reg_root *root = reg_open_root("System");
        if (root) {
            configured = !reg_get_binary(root, "System\\Fonts\\SystemLink", f->metrics.family, list, &bytes) && bytes <= LIST_BYTES - 2;
            reg_close_root(root);
        }
    }
    if (!configured) {
        if (!strcmp(f->metrics.family, "DejaVu Sans")) { free(list); return; }
        memcpy(list, "DejaVuSans.ttf", 15); bytes = 15;
    }
    list[bytes] = list[bytes + 1] = 0;
    for (size_t at = 0; at < bytes && list[at] && f->fallback_count < 16;) {
        size_t end = at;
        while (end < bytes && list[end]) end++;
        if (end == bytes) break;
        size_t len = 0;
        while (at + len < end && list[at + len] != ',') len++;
        if (len && len < sizeof(f->fallback_files[0])) {
            int valid = list[at] != '.';
            for (size_t i = 0; i < len; i++) {
                unsigned c = (unsigned char)list[at + i];
                if (c < 32 || c == '/' || c == '\\' || c == ':') valid = 0;
            }
            if (valid) { memcpy(f->fallback_files[f->fallback_count], list + at, len); f->fallback_count++; }
        }
        at = end + 1;
    }
    free(list);
}
/* Cold path with a 512-byte path buffer: kept out of run()'s 4 KiB target frame. */
__attribute__((noinline)) static struct ciuki_font_face *fallback(struct ciuki_font_face *f, uint32_t cp, unsigned *glyph)
{
    fallback_config(f);
    int saved = errno;
    for (unsigned i = 0; i < f->fallback_count; i++) {
        if (f->fallback_absent & (1u << i)) continue;
        if (!f->fallback || f->fallback_slot != i) {
            ciuki_font_close(f->fallback); f->fallback = NULL;
            char path[512];
            const char *slash = strrchr(f->fallback_path, '/');
            size_t prefix = slash ? (size_t)(slash - f->fallback_path + 1) : 0;
            size_t len = strlen(f->fallback_files[i]);
            if (prefix + len >= sizeof(path)) continue;
            memcpy(path, f->fallback_path, prefix); memcpy(path + prefix, f->fallback_files[i], len + 1);
            if (ciuki_font_open(path, &f->fallback) && errno == ENOMEM) return NULL;
            if (!f->fallback) {
                snprintf(path, sizeof(path), "/System/fonts/%s", f->fallback_files[i]);
                if (ciuki_font_open(path, &f->fallback) && errno == ENOMEM) return NULL;
            }
            f->fallback_slot = i;
            if (f->fallback) f->fallback->fallback_tried = 1;
        }
        if (!f->fallback) { f->fallback_absent |= 1u << i; continue; }
        pthread_mutex_lock(&f->fallback->mutex);
        *glyph = char_index(f->fallback, cp);
        if (*glyph) { errno = saved; return f->fallback; }
        pthread_mutex_unlock(&f->fallback->mutex);
    }
    errno = saved; return NULL;
}
/* fx-browser2-webfonts: faces from memory (downloaded web fonts) and an
 * explicit face chain.
 *
 * WOFF (https://www.w3.org/TR/WOFF/) and WOFF2 (https://www.w3.org/TR/WOFF2/)
 * are decoded by FreeType itself (sfnt/sfwoff.c with its gzip module and
 * sfnt/sfwoff2.c with Google's Brotli decoder, FT_CONFIG_OPTION_USE_ZLIB and
 * FT_CONFIG_OPTION_USE_BROTLI in sdk/freetype).  libfont reads the OS/2 and
 * name tables from the sfnt bytes, so a compressed face is first expanded to
 * its sfnt with FT_Load_Sfnt_Table(tag 0), which returns the whole
 * (reconstructed) font, then opened like a file. */
__attribute__((noinline)) static int expand_compressed(const uint8_t *data, size_t length,
                             uint8_t **sfnt, size_t *sfnt_length)
{
    /* The scratch face only carries the allocator state; it is large, so it
     * lives on the heap (the target limits stack frames to 4 KiB). */
    struct ciuki_font_face *scratch = calloc(1, sizeof(*scratch));
    FT_Library library = NULL;
    FT_Face face = NULL;
    FT_ULong n = 0;
    FT_Error error;
    uint8_t *out = NULL;
    int oom;
    if (!scratch) return fail(ENOMEM);
    scratch->memory.user = scratch;
    scratch->memory.alloc = ft_alloc;
    scratch->memory.free = ft_free;
    scratch->memory.realloc = ft_realloc;
    error = FT_New_Library(&scratch->memory, &library);
    if (!error) { FT_Add_Default_Modules(library); }
    if (!error) error = FT_New_Memory_Face(library, data, (FT_Long)length, 0, &face);
    if (!error) error = FT_Load_Sfnt_Table(face, 0, 0, NULL, &n);
    if (!error && (n < 12 || n > FONT_FILE_MAX)) error = FT_Err_Invalid_File_Format;
    if (!error) { out = malloc(n); if (!out) { scratch->allocation_failed = 1; error = FT_Err_Out_Of_Memory; } }
    if (!error) error = FT_Load_Sfnt_Table(face, 0, 0, out, &n);
    if (face) FT_Done_Face(face);
    if (library) FT_Done_Library(library);
    oom = scratch->allocation_failed;
    free(scratch);
    if (error) { free(out); return oom ? fail(ENOMEM) : ft_fail(error); }
    *sfnt = out; *sfnt_length = n;
    return 0;
}

int ciuki_font_open_memory(const void *data, size_t length, struct ciuki_font_face **out)
{
    if (!out) return fail(EINVAL);
    *out = NULL;
    if (!data || length < 12 || length > FONT_FILE_MAX) return fail(EINVAL);
    const uint8_t *bytes = data;
    uint8_t *copy = NULL;
    size_t n = length;
    if (!memcmp(bytes, "wOFF", 4) || !memcmp(bytes, "wOF2", 4)) {
        if (expand_compressed(bytes, length, &copy, &n)) return -1;
    } else {
        copy = malloc(n);
        if (!copy) return fail(ENOMEM);
        memcpy(copy, bytes, n);
    }
    struct ciuki_font_face *f = calloc(1, sizeof(*f));
    if (!f) { free(copy); return fail(ENOMEM); }
    f->data = copy; f->length = n;
    if (initialise(f)) { int e = errno; if (f->ft) FT_Done_Face(f->ft); if (f->library) FT_Done_Library(f->library); free(f->data); free(f); return fail(e); }
    int e = pthread_mutex_init(&f->mutex, NULL);
    if (e) { FT_Done_Face(f->ft); FT_Done_Library(f->library); free(f->data); free(f); return fail(e); }
    /* System glyph fallback from the system font folder, after the chain. */
    snprintf(f->fallback_path, sizeof(f->fallback_path), "/System/fonts/DejaVuSans.ttf");
    f->kerning = FT_HAS_KERNING(f->ft) ? 1 : 0;
    index_reset(f);
    *out = f; return 0;
}

int ciuki_font_set_next(struct ciuki_font_face *f, struct ciuki_font_face *next)
{
    if (!f || next == f) return fail(EINVAL);
    /* Refuse a cycle: next's chain must not reach f. */
    for (struct ciuki_font_face *g = next; g; g = g->next)
        if (g == f) return fail(EINVAL);
    pthread_mutex_lock(&f->mutex);
    f->next = next;
    pthread_mutex_unlock(&f->mutex);
    return 0;
}

int ciuki_font_set_fallback_path(struct ciuki_font_face *f, const char *path)
{
    if (!f || !path || strlen(path) >= sizeof(f->fallback_path)) return fail(EINVAL);
    pthread_mutex_lock(&f->mutex);
    strcpy(f->fallback_path, path);
    pthread_mutex_unlock(&f->mutex);
    return 0;
}

int ciuki_font_set_ranges(struct ciuki_font_face *f, const uint32_t *pairs, unsigned count)
{
    if (!f || count > CIUKI_FONT_RANGES_MAX || (count && !pairs)) return fail(EINVAL);
    for (unsigned i = 0; i < count; i++)
        if (pairs[i * 2] > pairs[i * 2 + 1]) return fail(EINVAL);
    pthread_mutex_lock(&f->mutex);
    memcpy(f->ranges, pairs, count * 2 * sizeof(uint32_t));
    f->n_ranges = count;
    pthread_mutex_unlock(&f->mutex);
    return 0;
}

/* CSS Fonts 4 section 4.5: a face with a unicode-range serves only the code
 * points inside it; the rest go to the next face of the family. */
static unsigned ranged_char_index(struct ciuki_font_face *f, uint32_t cp)
{
    if (f->n_ranges) {
        unsigned i = 0;
        while (i < f->n_ranges && !(cp >= f->ranges[i * 2] && cp <= f->ranges[i * 2 + 1])) i++;
        if (i == f->n_ranges) return 0;
    }
    return char_index(f, cp);
}

/* The first face of the explicit chain that has the code point; returned
 * locked, like fallback(). */
static struct ciuki_font_face *chained(struct ciuki_font_face *f, uint32_t cp,
                                       unsigned *glyph, int *index)
{
    int i = 0;
    for (struct ciuki_font_face *g = f->next; g && i < CIUKI_FONT_CHAIN_MAX; g = g->next, i++) {
        pthread_mutex_lock(&g->mutex);
        *glyph = ranged_char_index(g, cp);
        if (*glyph) { *index = i; return g; }
        pthread_mutex_unlock(&g->mutex);
    }
    return NULL;
}

static int run(struct ciuki_font_face *f, unsigned size, const char *text, size_t length,
               int x, int baseline, ciuki_font_painter painter, void *ctx, int32_t *out, int32_t origin)
{
    if (!f || (!text && length) || !size_valid(size) || !out) return fail(EINVAL);
    pthread_mutex_lock(&f->mutex);
    if (set_size(f, size)) { pthread_mutex_unlock(&f->mutex); return -1; }
    const unsigned char *s = (const unsigned char *)text;
    if (!f->linear) origin = 0;
    int64_t pen = origin; FT_Pos previous_rsb = 0; int previous = -1, result = 0;
    int previous_source = -1;
    unsigned glyphs = 0;
    while (length) {
        uint32_t cp = decode(&s, &length);
        struct ciuki_font_face *face = f;
        unsigned glyph = ranged_char_index(f, cp);
        int chain_index = -1;
        if (!glyph && cp >= 32 && !(f->ft->charmap && f->ft->charmap->encoding == FT_ENCODING_MS_SYMBOL)) {
            /* fx-browser2-webfonts: the explicit chain (unicode-range
             * subsets of one family) before the system fallback list. */
            struct ciuki_font_face *linked = f->next ? chained(f, cp, &glyph, &chain_index) : NULL;
            if (!linked) {
                errno = 0;
                linked = fallback(f, cp, &glyph);
                if (!linked && errno == ENOMEM) { result = -1; break; }
            }
            if (linked) face = linked;
        }
        if (face != f && face->linear != f->linear) { face->linear = f->linear; clear_locked(face); }
        if (face != f && set_size(face, size)) { pthread_mutex_unlock(&face->mutex); result = -1; break; }
        int source = face == f ? 0 : chain_index >= 0 ? 1000 + chain_index : (int)f->fallback_slot + 1;
        if (source != previous_source) { previous = -1; previous_rsb = 0; }
        /* A face without a kern table returns a zero vector; skip the call. */
        if (previous >= 0 && face->kerning) {
            FT_Vector kern;
            FT_Error error = FT_Get_Kerning(face->ft, (unsigned)previous, glyph, FT_KERNING_UNFITTED, &kern);
            if (error) { result = ft_fail(error); goto glyph_done; }
            pen += kern.x;
        }
        struct ciuki_font_bitmap *b = NULL;
        int32_t advance; FT_Pos lsb_delta, rsb_delta;
        if (painter) {
            struct cache_entry *entry = cached(face, glyph, size, face->linear ? (unsigned)(((pen + 8) >> 4) & 3) : 0);
            if (!entry) { result = -1; goto glyph_done; }
            b = &entry->bitmap; advance = b->advance; lsb_delta = entry->lsb_delta; rsb_delta = entry->rsb_delta;
        } else if (metrics(face, glyph, size, &advance, &lsb_delta, &rsb_delta)) { result = -1; goto glyph_done; }
        /* the hinting deltas correct whole-pixel advances; the linear advances are not rounded */
        FT_Pos delta = face->linear ? 0 : previous_rsb - lsb_delta;
        if (delta > 32) pen -= 64;
        else if (delta < -31) pen += 64;
        previous_rsb = rsb_delta;
        if (pen < INT32_MIN || pen > INT32_MAX) { result = fail(EOVERFLOW); goto glyph_done; }
        if (painter) {
            int64_t gx = x + (face->linear ? ((pen + 8) >> 4) >> 2 : (pen < 0 ? pen - 32 : pen + 32) / 64) + b->left, gy = (int64_t)baseline + b->top;
            if (gx < INT_MIN || gx > INT_MAX || gy < INT_MIN || gy > INT_MAX) { result = fail(EOVERFLOW); goto glyph_done; }
            if (b->width && b->height) { result = painter(ctx, (int)gx, (int)gy, b); if (result) goto glyph_done; }
        }
        pen += advance; previous = (int)glyph; previous_source = source;
    glyph_done:
        if (face != f) pthread_mutex_unlock(&face->mutex);
        if (result) break;
        if (!(++glyphs & 63)) loaded();
    }
    if (!result && (pen < INT32_MIN || pen > INT32_MAX)) result = fail(EOVERFLOW);
    if (!result) *out = (int32_t)(pen - origin);
    pthread_mutex_unlock(&f->mutex); return result;
}
int ciuki_font_set_linear_advance(struct ciuki_font_face *f, int on)
{
    if (!f) return fail(EINVAL);
    pthread_mutex_lock(&f->mutex);
    if (f->linear != !!on) { f->linear = !!on; clear_locked(f); }
    pthread_mutex_unlock(&f->mutex);
    return 0;
}
int ciuki_font_measure(struct ciuki_font_face *f, unsigned size, const char *s, size_t n, int32_t *out)
{ return run(f, size, s, n, 0, 0, NULL, NULL, out, 0); }
int ciuki_font_paint(struct ciuki_font_face *f, unsigned size, const char *s, size_t n, int x, int baseline,
                     ciuki_font_painter painter, void *ctx, int32_t *out)
{ if (!painter) return fail(EINVAL); return run(f, size, s, n, x, baseline, painter, ctx, out, 0); }
int ciuki_font_paint_frac(struct ciuki_font_face *f, unsigned size, const char *s, size_t n, int x, int origin, int baseline,
                          ciuki_font_painter painter, void *ctx, int32_t *out)
{ if (!painter || origin < -4096 || origin > 4096) return fail(EINVAL); return run(f, size, s, n, x, baseline, painter, ctx, out, (int32_t)origin); }
int ciuki_font_cache_info(struct ciuki_font_face *f, struct ciuki_font_cache_stats *out)
{
    if (!f || !out) return fail(EINVAL);
    pthread_mutex_lock(&f->mutex); *out = f->stats; pthread_mutex_unlock(&f->mutex); return 0;
}
void ciuki_font_cache_clear(struct ciuki_font_face *f)
{ if (f) { pthread_mutex_lock(&f->mutex); clear_locked(f); pthread_mutex_unlock(&f->mutex); } }
