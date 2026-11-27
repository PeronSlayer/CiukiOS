/* Migrated Ciuki model; retained legacy copy is not a runtime dependency.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "vga_presenter.h"

static void zero(void *p, uint32_t n)
{
    uint8_t *b = (uint8_t *)p;
    while (n--) *b++ = 0;
}

static int same_rect(const cvp_rect *a, const cvp_rect *b)
{
    return a->left == b->left && a->top == b->top && a->right == b->right && a->bottom == b->bottom;
}

static int same_format(const cvp_format *a, const cvp_format *b)
{
    return a->pitch == b->pitch && a->width == b->width && a->height == b->height &&
           a->bytes == b->bytes && a->red_size == b->red_size && a->red_pos == b->red_pos &&
           a->green_size == b->green_size && a->green_pos == b->green_pos &&
           a->blue_size == b->blue_size && a->blue_pos == b->blue_pos;
}

static int valid_channel(unsigned size, unsigned pos, unsigned bytes)
{
    return size >= 1 && size <= 8 && pos + size <= bytes * 8u;
}

static uint32_t pack(const cvp_format *f, unsigned r6, unsigned g6, unsigned b6, unsigned bits)
{
    unsigned r = bits==8 ? r6 : (r6 << 2) | (r6 >> 4);
    unsigned g = bits==8 ? g6 : (g6 << 2) | (g6 >> 4);
    unsigned b = bits==8 ? b6 : (b6 << 2) | (b6 >> 4);
    return ((uint32_t)(r >> (8 - f->red_size)) << f->red_pos) |
           ((uint32_t)(g >> (8 - f->green_size)) << f->green_pos) |
           ((uint32_t)(b >> (8 - f->blue_size)) << f->blue_pos);
}

void cvp_init(cvp_state *s)
{
    zero(s, sizeof(*s));
}

static void indexed_row32(const cvga_state *v, unsigned step, unsigned base, unsigned pan,
                     unsigned width, unsigned scale, const uint32_t lut[256], uint32_t *dest)
{
    unsigned x = 0;
    /* The usual 320 -> 640 path: one address calculation per four dots,
     * no per-pixel scale loop. Edges retain the general pan/wrap path. */
    if (scale == 2) {
        while (x < width && ((x + pan) & 3)) {
            unsigned dot = x + pan, at = (base + (dot / 4) * step) & 0xffffu;
            uint32_t c = lut[v->plane[dot & 3][at] & v->dac_mask];
            *dest++ = c; *dest++ = c; x++;
        }
        while (width - x >= 4) {
            unsigned at = (base + ((x + pan) / 4) * step) & 0xffffu;
            uint32_t a = lut[v->plane[0][at] & v->dac_mask];
            uint32_t b = lut[v->plane[1][at] & v->dac_mask];
            uint32_t c = lut[v->plane[2][at] & v->dac_mask];
            uint32_t d = lut[v->plane[3][at] & v->dac_mask];
            dest[0] = dest[1] = a; dest[2] = dest[3] = b;
            dest[4] = dest[5] = c; dest[6] = dest[7] = d;
            dest += 8; x += 4;
        }
    }
    while (x < width) {
        unsigned dot = x + pan, at = (base + (dot / 4) * step) & 0xffffu;
        unsigned plane = dot & 3, count = 4 - plane;
        if (count > width - x) count = width - x;
        for (unsigned p = plane; p < plane + count; p++) {
            uint32_t c = lut[v->plane[p][at] & v->dac_mask];
            if (scale == 2) { *dest++ = c; *dest++ = c; }
            else for (unsigned n = 0; n < scale; n++) *dest++ = c;
        }
        x += count;
    }
}

void cvp_modex_row32(const cvga_state *v, unsigned base, unsigned pan,
                     unsigned width, unsigned scale, const uint32_t lut[256], uint32_t *dest)
{ indexed_row32(v, 1, base, pan, width, scale, lut, dest); }

void cvp_chain4_row32(const cvga_state *v, unsigned base, unsigned pan,
                      unsigned width, unsigned scale, const uint32_t lut[256], uint32_t *dest)
{ indexed_row32(v, 4, base, pan, width, scale, lut, dest); }

static void set_pending(cvp_state *s, unsigned row)
{
    s->pending[row >> 3] |= (uint8_t)(1u << (row & 7));
}

static int is_pending(const cvp_state *s, unsigned row)
{
    return (s->pending[row >> 3] >> (row & 7)) & 1;
}

static void clear_pending(cvp_state *s, unsigned row)
{
    s->pending[row >> 3] &= (uint8_t)~(1u << (row & 7));
}

/* Framebuffer mappings are uncached: every store is a bus transaction, so
 * store aligned dwords. Loads come from the cached native row buffer. */
static void copy_to_surface(uint8_t *dst, const uint8_t *src, unsigned n)
{
    volatile uint32_t *words;
    while (n && ((uintptr_t)dst & 3)) {
        *(volatile uint8_t *)dst++ = *src++;
        --n;
    }
    words = (volatile uint32_t *)dst;
    while (n >= 4) {
        *words++ = (uint32_t)src[0] | ((uint32_t)src[1] << 8) |
                   ((uint32_t)src[2] << 16) | ((uint32_t)src[3] << 24);
        src += 4;
        n -= 4;
    }
    dst = (uint8_t *)words;
    while (n--) *(volatile uint8_t *)dst++ = *src++;
}

static uint32_t blit_row(const cvp_state *s, const cvp_format *f, const cvp_request *q,
                         uint8_t *target, unsigned y)
{
    int ty = q->window.top + (int)y, left, right;
    unsigned i, count = q->clip_count ? q->clip_count : 1, n;
    uint32_t written = 0;
    const uint8_t *src;
    uint8_t *dst;
    if (ty < 0 || ty >= (int)f->height) return 0;
    for (i = 0; i < count; ++i) {
        const cvp_rect *c = q->clip_count ? &q->clip[i] : &q->window;
        if (ty < c->top || ty >= c->bottom) continue;
        left = q->window.left;
        if (c->left > left) left = c->left;
        if (left < 0) left = 0;
        right = q->window.right;
        if (c->right < right) right = c->right;
        if (right > (int)f->width) right = (int)f->width;
        if (right <= left) continue;
        src = s->native + (uint32_t)(left - q->window.left) * f->bytes;
        dst = target + (uint32_t)ty * f->pitch + (uint32_t)left * f->bytes;
        n = (unsigned)(right - left) * f->bytes;
        copy_to_surface(dst, src, n);
        written += (uint32_t)(right - left);
    }
    return written;
}

static void convert_row(cvp_state *s, const cvp_format *f, int blank)
{
    unsigned x;
    uint8_t *d = s->native;
    uint32_t c;
    for (x = 0; x < s->width; ++x) {
        c = blank ? 0 : s->lut[s->line8[s->x_map[x]]];
        d[0] = (uint8_t)c;
        if (f->bytes>=2) d[1] = (uint8_t)(c >> 8);
        if (f->bytes >= 3) d[2] = (uint8_t)(c >> 16);
        if (f->bytes == 4) d[3] = (uint8_t)(c >> 24);
        d += f->bytes;
    }
}

int cvp_present(cvp_state *s, cvga_state *v, const cvp_format *f, const cvp_request *q,
                uint8_t *target, cvp_stats *st)
{
    cvga_geometry g;
    unsigned w, h, x, y, row, i, j, full, last = 0xffffu, phases, rows_drawn = 0, visited;
    uint32_t written = 0;
    int geometry_changed, window_changed;
    zero(st, sizeof(*st));
    if ((f->bytes < 1 || f->bytes > 4) || !f->width || !f->height ||
        f->pitch < (uint32_t)f->width * f->bytes ||
        !valid_channel(f->red_size, f->red_pos, f->bytes) ||
        !valid_channel(f->green_size, f->green_pos, f->bytes) ||
        !valid_channel(f->blue_size, f->blue_pos, f->bytes))
        return st->status = CVP_BAD_FORMAT;
    if (q->window.right <= q->window.left || q->window.bottom <= q->window.top ||
        q->clip_count > CVP_MAX_CLIPS)
        return st->status = CVP_BAD_RECT;
    w = (unsigned)(q->window.right - q->window.left);
    h = (unsigned)(q->window.bottom - q->window.top);
    if (w > CVP_MAX_WIDTH || h > CVP_MAX_HEIGHT) return st->status = CVP_BAD_RECT;
    if (!cvga_get_geometry(v, &g) || g.height > CVP_MAX_ROWS || g.width > CVP_MAX_WIDTH)
        return st->status = CVP_UNSUPPORTED;
    phases = (q->flags & CVP_BLINK_VISIBLE ? CVGA_BLINK_VISIBLE : 0) |
             (q->flags & CVP_CURSOR_VISIBLE ? CVGA_CURSOR_VISIBLE : 0);
    geometry_changed = !s->initialised || g.width != s->geometry.width ||
                       g.height != s->geometry.height || g.scan_repeat != s->geometry.scan_repeat ||
                       g.text != s->geometry.text || g.blank != s->geometry.blank;
    window_changed = !s->initialised || !same_rect(&q->window, &s->window) ||
                     !same_format(f, &s->format);
    if (!s->initialised || v->display_changes != s->lut_changes || window_changed) {
        for (i = 0; i < 256; ++i) s->lut[i] = pack(f, v->dac[i][0], v->dac[i][1], v->dac[i][2], v->dac_bits);
        s->lut_changes = v->display_changes;
    }
    if (geometry_changed || window_changed) {
        s->width = (uint16_t)w;
        s->height = (uint16_t)h;
        s->src_width = (uint16_t)g.width;
        s->src_height = (uint16_t)(g.height * g.scan_repeat);
        s->repeat = (uint16_t)g.scan_repeat;
        for (x = 0; x < w; ++x) s->x_map[x] = (uint16_t)((uint32_t)x * g.width / w);
        for (y = 0; y < h; ++y)
            s->y_map[y] = (uint16_t)(((uint32_t)y * s->src_height / h) / g.scan_repeat);
        s->geometry = g;
        s->window = q->window;
        s->format = *f;
        s->cursor = 0;
    }
    st->source_width = s->src_width;
    st->source_height = s->src_height;
    if (q->flags & CVP_NO_DAMAGE) {
        /* Compositor-driven exposure: render the clipped window now without
         * consuming damage, so the next damage-limited frame stays exact. */
        for (y = 0; y < h; ++y) {
            int ty = q->window.top + (int)y;
            if (ty < 0 || ty >= (int)f->height) continue;      /* outside the band */
            row = s->y_map[y];
            if (row != last) {
                cvga_render_row8(v, row, s->line8, CVP_MAX_WIDTH, phases);
                last = row;
            }
            convert_row(s, f, (int)g.blank);
            written += blit_row(s, f, q, target, y);
            ++rows_drawn;
        }
        st->complete = 1;
        st->rows_drawn = rows_drawn;
        st->pixels_written = written;
        st->frames_completed = s->frames_completed;
        st->full_redraws = s->full_redraws;
        return st->status = CVP_OK;
    }
    /* Newly exposed parts of the window need pixels even without damage. */
    if (q->clip_count != s->clip_count) window_changed = 1;
    for (i = 0; i < q->clip_count && !window_changed; ++i)
        window_changed = !same_rect(&q->clip[i], &s->clip[i]);
    if (window_changed) {
        s->clip_count = q->clip_count;
        for (i = 0; i < q->clip_count; ++i) s->clip[i] = q->clip[i];
    }
    full = !s->initialised || (q->flags & CVP_FORCE_FULL) || geometry_changed || window_changed ||
           v->display_changes != s->display_changes;
    for (i = 0; i < 4; ++i)
        for (j = 0; j < CVGA_DIRTY_BYTES; ++j) {
            s->taken[i][j] = v->dirty[i][j];
            v->dirty[i][j] = 0;
        }
    if (!full && g.text)
        for (j = 0; j < CVGA_DIRTY_BYTES && !full; ++j) full = s->taken[2][j] != 0;
    if (full) {
        for (row = 0; row < g.height; ++row) set_pending(s, row);
        ++s->full_redraws;
    } else {
        int phase_change = g.text && ((q->flags ^ s->flags_seen) & (CVP_BLINK_VISIBLE | CVP_CURSOR_VISIBLE));
        for (row = 0; row < g.height; ++row)
            if (!is_pending(s, row) &&
                (cvga_row_reads_dirty(v, row, (const uint8_t (*)[CVGA_DIRTY_BYTES])s->taken) ||
                 (phase_change && cvga_row_phase_sensitive(v, row))))
                set_pending(s, row);
    }
    s->display_changes = v->display_changes;
    s->flags_seen = q->flags;
    s->initialised = 1;
    st->complete = 1;
    for (visited = 0, y = s->cursor; visited < h; ++visited, y = y + 1 == h ? 0 : y + 1) {
        if (visited && !y && s->drawn_since_wrap) {
            ++s->passes;                      /* the sweep wrapped after drawing */
            s->drawn_since_wrap = 0;
        }
        row = s->y_map[y];
        if (!is_pending(s, row)) continue;
        if (q->budget_pixels && written && written + w > q->budget_pixels) {
            /* Resume at this source row's first destination line: lines of
             * a scaled row drawn before a later change must not stay stale. */
            while (y && s->y_map[y - 1] == row) --y;
            s->cursor = (uint16_t)y;
            st->complete = 0;
            break;
        }
        if (row != last) {
            cvga_render_row8(v, row, s->line8, CVP_MAX_WIDTH, phases);
            last = row;
        }
        convert_row(s, f, (int)g.blank);
        written += blit_row(s, f, q, target, y);
        ++rows_drawn;
        s->drawn_since_wrap = 1;
        if (y + 1 == h || s->y_map[y + 1] != row) clear_pending(s, row);
    }
    if (st->complete && s->drawn_since_wrap) {
        ++s->passes;                          /* completed frames end a pass */
        s->drawn_since_wrap = 0;
    }
    if (st->complete) {
        s->cursor = 0;
        if (rows_drawn) ++s->frames_completed;
    }
    st->passes = s->passes;
    st->rows_drawn = rows_drawn;
    st->pixels_written = written;
    st->frames_completed = s->frames_completed;
    st->full_redraws = s->full_redraws;
    return st->status = CVP_OK;
}

#define CVP_RETAINED_MAGIC 0x52505643UL /* CVPR */

static int same_geometry(const cvga_geometry *a, const cvga_geometry *b)
{
    return a->width == b->width && a->height == b->height &&
           a->scan_repeat == b->scan_repeat && a->text == b->text &&
           a->blank == b->blank;
}

static int same_pixel_format(const cvp_format *a, const cvp_format *b)
{
    return a->bytes == b->bytes && a->red_size == b->red_size &&
           a->red_pos == b->red_pos && a->green_size == b->green_size &&
           a->green_pos == b->green_pos && a->blue_size == b->blue_size &&
           a->blue_pos == b->blue_pos;
}

static int valid_format(const cvp_format *f)
{
    uint32_t red, green, blue;
    if (f->bytes < 1 || f->bytes > 4 || !f->width || !f->height ||
        f->pitch < (uint32_t)f->width * f->bytes ||
        f->pitch > 0xffffffffUL / f->height)
        return 0;
    if (!valid_channel(f->red_size, f->red_pos, f->bytes) ||
        !valid_channel(f->green_size, f->green_pos, f->bytes) ||
        !valid_channel(f->blue_size, f->blue_pos, f->bytes))
        return 0;
    red = ((1u << f->red_size) - 1u) << f->red_pos;
    green = ((1u << f->green_size) - 1u) << f->green_pos;
    blue = ((1u << f->blue_size) - 1u) << f->blue_pos;
    return !(red & green) && !(red & blue) && !(green & blue);
}

size_t CVGA_CALL cvp_retained_bytes(const cvga_state *live, unsigned window_width,
                                    unsigned bytes)
{
    cvga_geometry g;
    size_t row_bytes;
    if (!live || !window_width || window_width > CVP_MAX_WIDTH ||
        bytes < 1 || bytes > 4 || !cvga_get_geometry(live, &g) ||
        !g.width || g.width > CVP_MAX_WIDTH || !g.height ||
        g.height > CVP_MAX_ROWS || !g.scan_repeat ||
        g.scan_repeat > CVP_MAX_HEIGHT / g.height)
        return 0;
    row_bytes = (size_t)window_width * bytes;
    return sizeof(cvga_state) + (size_t)g.height * row_bytes;
}

static void copy_bytes(void *to, const void *from, size_t bytes)
{
    uint8_t *d = (uint8_t *)to;
    const uint8_t *s = (const uint8_t *)from;
    while (bytes--) *d++ = *s++;
}

int CVGA_CALL cvp_retained_capture(cvp_retained_state *s, const cvga_state *live,
                                   const cvp_format *f,
                                   unsigned window_width, unsigned window_height,
                                   unsigned phases, void *storage, size_t capacity,
                                   const uint8_t taken_dirty[4][CVGA_DIRTY_BYTES],
                                   int force)
{
    cvga_geometry g;
    size_t required;
    unsigned x, y, row;
    uint32_t old_magic, old_initialised, old_storage_bytes, old_width, old_height;
    uint32_t old_display_changes, old_phases;
    const cvga_state *old_snapshot;
    int old_valid, geometry_changed, format_changed, display_changed;
    int invalidate_all, mappings_changed;

    if (!s || !live || !f || !storage || !capacity ||
        ((uintptr_t)storage & 3u))
        return CVP_BAD_STORAGE;
    if (!window_width || window_width > CVP_MAX_WIDTH || !window_height ||
        window_height > CVP_MAX_HEIGHT)
        return CVP_BAD_RECT;
    if (!valid_format(f) || f->width != window_width || f->height != window_height)
        return CVP_BAD_FORMAT;
    if (!cvga_get_geometry(live, &g) || !g.width || g.width > CVP_MAX_WIDTH ||
        !g.height || g.height > CVP_MAX_ROWS || !g.scan_repeat ||
        g.scan_repeat > CVP_MAX_HEIGHT / g.height)
        return CVP_UNSUPPORTED;
    required = cvp_retained_bytes(live, window_width, f->bytes);
    /* Width/rows/bytes above bound this to less than 9 MiB on both hosts. */
    if (!required || required > capacity)
        return CVP_BAD_STORAGE;

    old_magic = s->magic;
    old_initialised = s->initialised;
    old_storage_bytes = s->storage_bytes;
    old_width = s->window_width;
    old_height = s->window_height;
    old_display_changes = s->display_changes;
    old_phases = s->phases;
    old_snapshot = s->snapshot;
    old_valid = old_magic == CVP_RETAINED_MAGIC && old_initialised &&
                old_snapshot == (const cvga_state *)storage &&
                old_storage_bytes == (uint32_t)required;
    geometry_changed = !old_valid || !same_geometry(&s->geometry, &g);
    format_changed = !old_valid || old_width != window_width ||
                     old_height != window_height || !same_format(&s->format, f);
    display_changed = !old_valid || old_display_changes != live->display_changes;
    mappings_changed = geometry_changed || old_width != window_width ||
                       old_height != window_height;
    invalidate_all = force || !old_valid || geometry_changed || format_changed ||
                     display_changed;

    /* Snapshot before inspecting row dirties: every band for this image must
     * see exactly the same palette, registers and plane contents. */
    copy_bytes(storage, live, sizeof(cvga_state));
    s->snapshot = (const cvga_state *)storage;
    s->converted = (uint8_t *)storage + sizeof(cvga_state);
    s->storage_bytes = (uint32_t)required;
    s->window_width = window_width;
    s->window_height = window_height;
    s->source_width = g.width;
    s->source_height = g.height * g.scan_repeat;
    s->row_bytes = window_width * f->bytes;
    s->geometry = g;
    s->format = *f;
    s->display_changes = live->display_changes;
    s->phases = phases & (CVP_BLINK_VISIBLE | CVP_CURSOR_VISIBLE);
    s->source_rows_converted = 0;

    if (mappings_changed) {
        for (x = 0; x < window_width; ++x)
            s->x_map[x] = (uint16_t)((uint32_t)x * g.width / window_width);
        for (y = 0; y < window_height; ++y)
            s->y_map[y] = (uint16_t)(((uint32_t)y * s->source_height / window_height) /
                                     g.scan_repeat);
    }
    if (invalidate_all) {
        for (row = 0; row < g.height; ++row) s->valid[row] = 0;
    } else {
        int phase_changed = old_phases != s->phases;
        for (row = 0; row < g.height; ++row) {
            if (taken_dirty && cvga_row_reads_dirty(s->snapshot, row, taken_dirty))
                s->valid[row] = 0;
            else if (phase_changed && g.text &&
                     cvga_row_phase_sensitive(s->snapshot, row))
                s->valid[row] = 0;
        }
    }
    if (!old_valid) {
        for (row = 0; row < g.height; ++row) s->valid[row] = 0;
        s->captured_images = 0;
    }
    if (!old_valid || display_changed || format_changed) {
        for (x = 0; x < 256; ++x)
            s->lut[x] = pack(f, s->snapshot->dac[x][0],
                             s->snapshot->dac[x][1], s->snapshot->dac[x][2], s->snapshot->dac_bits);
    }
    ++s->captured_images;
    s->magic = CVP_RETAINED_MAGIC;
    s->initialised = 1;
    return CVP_OK;
}

static int row_intersects(const cvp_request *q, int32_t y)
{
    unsigned i, count = q->clip_count ? q->clip_count : 1;
    for (i = 0; i < count; ++i) {
        const cvp_rect *c = q->clip_count ? &q->clip[i] : &q->window;
        if (y >= c->top && y < c->bottom && y >= q->window.top && y < q->window.bottom)
            return 1;
    }
    return 0;
}

static int retained_convert_row(cvp_retained_state *s, unsigned row)
{
    unsigned x, render_phases = 0;
    uint8_t *d;
    uint32_t color;
    if (row >= s->geometry.height) return 0;
    if (s->valid[row]) return 1;
    if (s->phases & CVP_BLINK_VISIBLE) render_phases |= CVGA_BLINK_VISIBLE;
    if (s->phases & CVP_CURSOR_VISIBLE) render_phases |= CVGA_CURSOR_VISIBLE;
    if (s->geometry.blank) {
        d = s->converted + (size_t)row * s->row_bytes;
        for (x = 0; x < s->row_bytes; ++x) d[x] = 0;
    } else {
        if (!cvga_render_row8(s->snapshot, row, s->line8, CVP_MAX_WIDTH, render_phases))
            return 0;
        d = s->converted + (size_t)row * s->row_bytes;
        for (x = 0; x < s->window_width; ++x) {
            color = s->lut[s->line8[s->x_map[x]]];
            *d++ = (uint8_t)color;
            if (s->format.bytes>=2) *d++ = (uint8_t)(color >> 8);
            if (s->format.bytes >= 3) *d++ = (uint8_t)(color >> 16);
            if (s->format.bytes == 4) *d++ = (uint8_t)(color >> 24);
        }
    }
    s->valid[row] = 1;
    ++s->source_rows_converted;
    return 1;
}

int CVGA_CALL cvp_retained_blit(cvp_retained_state *s, const cvp_format *f,
                                const cvp_request *q, int32_t band_left,
                                int32_t band_top, uint8_t *target, cvp_stats *st)
{
    int32_t window_right, window_bottom, band_right;
    int32_t screen_y, left, right, clip_left;
    int32_t target_y, target_x, image_x;
    unsigned by, i, count, row, pixels_row;
    uint32_t written = 0, rows = 0;
    const cvp_rect *clip;
    uint8_t *converted;

    if (!st) return CVP_BAD_STORAGE;
    zero(st, sizeof(*st));
    if (!s || s->magic != CVP_RETAINED_MAGIC || !s->initialised ||
        !s->snapshot || !s->converted || !q || !f || !target)
        return st->status = CVP_BAD_STORAGE;
    if (!valid_format(f) || !same_pixel_format(&s->format, f) ||
        f->width > CVP_MAX_WIDTH || f->height > CVP_MAX_HEIGHT)
        return st->status = CVP_BAD_FORMAT;
    if (q->clip_count > CVP_MAX_CLIPS ||
        q->window.right <= q->window.left || q->window.bottom <= q->window.top ||
        band_left < 0 || band_top < 0 ||
        (uint32_t)((int32_t)q->window.right - q->window.left) != s->window_width ||
        (uint32_t)((int32_t)q->window.bottom - q->window.top) != s->window_height ||
        band_left > 2147483647L - f->width || band_top > 2147483647L - f->height)
        return st->status = CVP_BAD_RECT;
    for (i = 0; i < q->clip_count; ++i)
        if (q->clip[i].right <= q->clip[i].left ||
            q->clip[i].bottom <= q->clip[i].top)
            return st->status = CVP_BAD_RECT;

    window_right = q->window.right;
    window_bottom = q->window.bottom;
    band_right = band_left + f->width;
    count = q->clip_count ? q->clip_count : 1;
    for (by = 0; by < f->height; ++by) {
        screen_y = band_top + (int32_t)by;
        if (screen_y < q->window.top || screen_y >= window_bottom ||
            !row_intersects(q, screen_y))
            continue;
        row = s->y_map[(unsigned)(screen_y - q->window.top)];
        if (!retained_convert_row(s, row)) return st->status = CVP_UNSUPPORTED;
        converted = s->converted + (size_t)row * s->row_bytes;
        pixels_row = 0;
        target_y = screen_y - band_top;
        for (i = 0; i < count; ++i) {
            clip = q->clip_count ? &q->clip[i] : &q->window;
            if (screen_y < clip->top || screen_y >= clip->bottom) continue;
            left = q->window.left;
            if (clip->left > left) left = clip->left;
            if (band_left > left) left = band_left;
            if (left < 0) left = 0;
            clip_left = left;
            right = window_right;
            if (clip->right < right) right = clip->right;
            if (band_right < right) right = band_right;
            if (right <= clip_left) continue;
            image_x = clip_left - q->window.left;
            target_x = clip_left - band_left;
            copy_to_surface(target + (size_t)target_y * f->pitch +
                            (size_t)target_x * f->bytes,
                            converted + (size_t)image_x * f->bytes,
                            (unsigned)(right - clip_left) * f->bytes);
            pixels_row += (uint32_t)(right - clip_left);
        }
        if (pixels_row) {
            ++rows;
            written += pixels_row;
        }
    }
    st->complete = 1;
    st->rows_drawn = rows;
    st->pixels_written = written;
    st->source_width = (uint16_t)s->source_width;
    st->source_height = (uint16_t)s->source_height;
    st->frames_completed = s->captured_images;
    return st->status = CVP_OK;
}

unsigned cvp_surface_bytes(unsigned format)
{
    switch (format) {
    case CIUKI_PRESENT_XRGB8888: return 4;
    case CIUKI_PRESENT_RGB565: case CIUKI_PRESENT_XRGB1555: return 2;
    case CIUKI_PRESENT_INDEX8: return 1;
    default: return 0;
    }
}
int cvp_surface_valid(const struct ciuki_present_surface *s)
{
    unsigned b = s ? cvp_surface_bytes(s->format) : 0;
    return b && s->width && s->height && s->width <= CVP_MAX_WIDTH &&
        s->height <= CVP_MAX_HEIGHT && s->pitch >= s->width * b &&
        (uint64_t)(s->height - 1) * s->pitch + s->width * b <= s->size;
}
int cvp_surface_scale(const struct ciuki_present_surface *s, unsigned w, unsigned h, unsigned wanted)
{
    if (!cvp_surface_valid(s) || wanted > 3) return 0;
    unsigned n = w / s->width, m = h / s->height;
    if (n > m) n = m;
    if (n > 3) n = 3;
    return wanted ? (wanted <= n ? (int)wanted : 0) : (int)n;
}
static int surface_target_valid(const cvp_format *f)
{
    if (!f || !f->width || !f->height || f->width > CVP_MAX_WIDTH ||
        f->height > CVP_MAX_HEIGHT || (f->bytes != 1 && f->bytes != 2 && f->bytes != 4) ||
        f->pitch < (uint32_t)f->width * f->bytes ||
        !valid_channel(f->red_size,f->red_pos,f->bytes) ||
        !valid_channel(f->green_size,f->green_pos,f->bytes) ||
        !valid_channel(f->blue_size,f->blue_pos,f->bytes)) return 0;
    uint32_t r = ((1u << f->red_size)-1) << f->red_pos;
    uint32_t g = ((1u << f->green_size)-1) << f->green_pos;
    uint32_t b = ((1u << f->blue_size)-1) << f->blue_pos;
    return !(r & g) && !(r & b) && !(g & b);
}
static uint32_t surface_pixel(const struct ciuki_present_surface *s, const uint8_t *p,
                              const uint32_t *palette, const struct ciuki_present_gamma *gamma,
                              const cvp_format *f)
{
    unsigned r,g,b;
    if (s->format == CIUKI_PRESENT_RGB565 || s->format == CIUKI_PRESENT_XRGB1555) {
        unsigned v = p[0] | (unsigned)p[1] << 8;
        b = v & 31; r = (v >> (s->format == CIUKI_PRESENT_RGB565 ? 11 : 10)) & 31;
        r = (r << 3) | (r >> 2); b = (b << 3) | (b >> 2);
        if (s->format == CIUKI_PRESENT_RGB565) { g = (v >> 5) & 63; g = (g << 2) | (g >> 4); }
        else { g = (v >> 5) & 31; g = (g << 3) | (g >> 2); }
    } else if (s->format == CIUKI_PRESENT_INDEX8) {
        uint32_t v = palette[*p]; r = (v >> 16) & 255; g = (v >> 8) & 255; b = v & 255;
    } else { b = p[0]; g = p[1]; r = p[2]; }
    if (gamma) { r = gamma->red[r] >> 8; g = gamma->green[g] >> 8; b = gamma->blue[b] >> 8; }
    return ((uint32_t)(r >> (8-f->red_size)) << f->red_pos) |
           ((uint32_t)(g >> (8-f->green_size)) << f->green_pos) |
           ((uint32_t)(b >> (8-f->blue_size)) << f->blue_pos);
}
int cvp_surface_row(const struct ciuki_present_surface *s, const uint8_t *src,
                    const uint32_t *palette, const struct ciuki_present_gamma *gamma,
                    const cvp_format *f, unsigned scale, unsigned first, unsigned count,
                    uint8_t *dest, size_t cap)
{
    if (!cvp_surface_valid(s) || !surface_target_valid(f) || !scale || scale > 3 ||
        first > s->width * scale || count > s->width * scale - first || !src || !dest ||
        (s->format == CIUKI_PRESENT_INDEX8 && !palette)) return CVP_BAD_FORMAT;
    if ((size_t)count * f->bytes > cap) return CVP_BAD_STORAGE;
    unsigned bytes = cvp_surface_bytes(s->format);
    for (unsigned x = 0; x < count;) {
        unsigned sx = (first+x)/scale, n = scale - (first+x)%scale;
        if (n > count-x) n = count-x;
        uint32_t c = surface_pixel(s,src+sx*bytes,palette,gamma,f);
        for (unsigned j = 0; j < n; ++j, ++x)
            for (unsigned i = 0; i < f->bytes; ++i) *dest++ = (uint8_t)(c >> (i*8));
    }
    return CVP_OK;
}
int cvp_surface_blit(const struct ciuki_present_surface *s, const void *src,
                     const uint32_t *palette, const struct ciuki_present_gamma *gamma,
                     const cvp_format *f, unsigned scale, const cvp_rect *clip,
                     void *target, size_t cap)
{
    if (!surface_target_valid(f) || !cvp_surface_scale(s,f->width,f->height,scale) || !scale ||
        !src || !target || (s->format == CIUKI_PRESENT_INDEX8 && !palette)) return CVP_BAD_FORMAT;
    if ((uint64_t)f->pitch * f->height > cap) return CVP_BAD_STORAGE;
    if (clip && (clip->right < clip->left || clip->bottom < clip->top)) return CVP_BAD_RECT;
    int left = clip ? clip->left : 0, top = clip ? clip->top : 0;
    int right = clip ? clip->right : f->width, bottom = clip ? clip->bottom : f->height;
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > f->width) right = f->width;
    if (bottom > f->height) bottom = f->height;
    unsigned w = s->width * scale, h = s->height * scale;
    int ox = (f->width-w)/2, oy = (f->height-h)/2;
    for (int y = top; y < bottom; ++y) {
        uint8_t *d = (uint8_t *)target+(uint32_t)y*f->pitch;
        int a = left > ox ? left : ox, b = right < ox+(int)w ? right : ox+(int)w;
        if (y < oy || y >= oy+(int)h || b <= a) {
            for (int x = left; x < right; ++x) zero(d+x*f->bytes,f->bytes);
        } else {
            for (int x = left; x < a; ++x) zero(d+x*f->bytes,f->bytes);
            for (int x = b; x < right; ++x) zero(d+x*f->bytes,f->bytes);
            const uint8_t *row = (const uint8_t *)src+(uint32_t)(y-oy)/scale*s->pitch;
            cvp_surface_row(s,row,palette,gamma,f,scale,(unsigned)(a-ox),(unsigned)(b-a),
                            d+a*f->bytes,(size_t)(b-a)*f->bytes);
        }
    }
    return CVP_OK;
}
/* fx-swpresent: table-driven equivalent of surface_pixel. Unaligned 16/32-bit
 * loads and stores are valid on i686 (Intel SDM Vol. 1, 4.1.1); the types
 * carry the alignment and alias permission for C. */
typedef uint32_t cvp_word __attribute__((aligned(1), may_alias));
typedef uint16_t cvp_half __attribute__((aligned(1), may_alias));
int cvp_surface_lut_init(struct cvp_surface_lut *l, const struct ciuki_present_surface *s,
                         const uint32_t *palette, const struct ciuki_present_gamma *gamma,
                         const cvp_format *f)
{
    if (!l || !cvp_surface_valid(s) || !surface_target_valid(f) ||
        (s->format == CIUKI_PRESENT_INDEX8 && !palette)) return CVP_BAD_FORMAT;
    int identity = s->format == CIUKI_PRESENT_XRGB8888 && f->bytes == 4 &&
        f->red_size == 8 && f->red_pos == 16 && f->green_size == 8 && f->green_pos == 8 &&
        f->blue_size == 8 && !f->blue_pos;
    /* fx-hlplay round 3: the source layout is the target layout (RGB565 on
     * r5:11 g6:5 b5:0, XRGB1555 on r5:10 g5:5 b5:0, XRGB8888 on x8r8g8b8).
     * The XRGB8888 spare byte then lands in the target's reserved byte,
     * which the scanout ignores (VBE 3.0 mode info: RsvdMaskSize/
     * RsvdFieldPosition describe a reserved field), as Wine 10.0's
     * copy_rect_32 copies whole 32-bit words for matching formats. */
    int exact = identity ||
        (s->format == CIUKI_PRESENT_RGB565 && f->bytes == 2 &&
         f->red_size == 5 && f->red_pos == 11 && f->green_size == 6 && f->green_pos == 5 &&
         f->blue_size == 5 && !f->blue_pos) ||
        (s->format == CIUKI_PRESENT_XRGB1555 && f->bytes == 2 &&
         f->red_size == 5 && f->red_pos == 10 && f->green_size == 5 && f->green_pos == 5 &&
         f->blue_size == 5 && !f->blue_pos);
    for (unsigned i = 0; i < 256; ++i) {
        unsigned r = gamma ? gamma->red[i] >> 8 : i, g = gamma ? gamma->green[i] >> 8 : i;
        unsigned b = gamma ? gamma->blue[i] >> 8 : i;
        if (r != i || g != i || b != i) identity = exact = 0;
        l->red[i] = (uint32_t)(r >> (8 - f->red_size)) << f->red_pos;
        l->green[i] = (uint32_t)(g >> (8 - f->green_size)) << f->green_pos;
        l->blue[i] = (uint32_t)(b >> (8 - f->blue_size)) << f->blue_pos;
    }
    /* fx-scperf: an INDEX8 source on a one-byte target is exact when the
     * table gives every index back unchanged. That is the 8-bpp present
     * lease (display_present.c lease_indexed: the program's indices are the
     * scanout's, its palette is in the DAC), whose identity table the
     * fbdev index encoding describes: the frame is then the bytes as they
     * are, as for a Windows 98 8-bit primary in video memory (DirectX 6
     * SDK, IDirectDrawSurface::Lock returns the frame buffer itself) and as
     * Wine 10.0 copies a DIB whose format matches the destination
     * (dlls/win32u/dibdrv/bitblt.c, copy_rect). The T23's StarCraft lease
     * (trial upd12q) converted every 640x480 frame pixel by pixel through
     * this table, lut_pixel, about 20 % of the CPU at 60 frames a second. */
    int index_exact = s->format == CIUKI_PRESENT_INDEX8 && f->bytes == 1;
    for (unsigned i = 0; i < 256; ++i) {
        uint32_t v = s->format == CIUKI_PRESENT_INDEX8 ? palette[i] : 0;
        l->index[i] = l->red[(v >> 16) & 255] | l->green[(v >> 8) & 255] | l->blue[v & 255];
        if (l->index[i] != i) index_exact = 0;
    }
    if (index_exact) exact = 1;
    for (unsigned i = 0; i < 64; ++i) {
        if (i < 32) {
            l->r5[i] = l->red[(i << 3) | (i >> 2)];
            l->g5[i] = l->green[(i << 3) | (i >> 2)];
            l->b5[i] = l->blue[(i << 3) | (i >> 2)];
        }
        l->g6[i] = l->green[(i << 2) | (i >> 4)];
    }
    l->width = s->width; l->format = (uint8_t)s->format;
    l->source_bytes = (uint8_t)cvp_surface_bytes(s->format); l->bytes = f->bytes;
    l->identity = (uint8_t)identity;
    l->exact = (uint8_t)exact;
    return CVP_OK;
}
static inline uint32_t lut_pixel(const struct cvp_surface_lut *l, const uint8_t *p)
{
    unsigned v, r, g, b;
    switch (l->format) {
    case CIUKI_PRESENT_XRGB8888: return l->red[p[2]] | l->green[p[1]] | l->blue[p[0]];
    case CIUKI_PRESENT_INDEX8: return l->index[*p];
    case CIUKI_PRESENT_RGB565:
        v = *(const cvp_half *)p;
        r = (v >> 11) & 31; g = (v >> 5) & 63; b = v & 31;
        return l->red[(r << 3) | (r >> 2)] | l->green[(g << 2) | (g >> 4)] | l->blue[(b << 3) | (b >> 2)];
    default:
        v = *(const cvp_half *)p;
        r = (v >> 10) & 31; g = (v >> 5) & 31; b = v & 31;
        return l->red[(r << 3) | (r >> 2)] | l->green[(g << 3) | (g >> 2)] | l->blue[(b << 3) | (b >> 2)];
    }
}
int cvp_surface_convert(const struct cvp_surface_lut *l, const uint8_t *src, unsigned scale,
                        unsigned first, unsigned count, uint8_t *dest, size_t cap)
{
    if (!l || !src || !dest || !scale || scale > 3 || first > l->width * scale ||
        count > l->width * scale - first) return CVP_BAD_FORMAT;
    if ((size_t)count * l->bytes > cap) return CVP_BAD_STORAGE;
    unsigned sb = l->source_bytes;
    if (scale == 1) {
        src += (size_t)first * sb;
        if (sb == 2 && l->bytes != 1) {
            /* fx-hlplay round 3: RGB565/XRGB1555 sources (an RGB555 mode, a
             * gamma ramp, a 32 bpp mode): one lookup per field, the values
             * lut_pixel gives. */
            const cvp_half *in = (const cvp_half *)src;
            int rgb565 = l->format == CIUKI_PRESENT_RGB565;
            if (l->bytes == 2 && rgb565)
                for (unsigned x = 0; x < count; ++x) {
                    unsigned v = in[x];
                    ((cvp_half *)dest)[x] = (uint16_t)(l->r5[v >> 11] | l->g6[(v >> 5) & 63] | l->b5[v & 31]);
                }
            else if (l->bytes == 2)
                for (unsigned x = 0; x < count; ++x) {
                    unsigned v = in[x];
                    ((cvp_half *)dest)[x] = (uint16_t)(l->r5[(v >> 10) & 31] | l->g5[(v >> 5) & 31] | l->b5[v & 31]);
                }
            else if (rgb565)
                for (unsigned x = 0; x < count; ++x) {
                    unsigned v = in[x];
                    ((cvp_word *)dest)[x] = l->r5[v >> 11] | l->g6[(v >> 5) & 63] | l->b5[v & 31];
                }
            else
                for (unsigned x = 0; x < count; ++x) {
                    unsigned v = in[x];
                    ((cvp_word *)dest)[x] = l->r5[(v >> 10) & 31] | l->g5[(v >> 5) & 31] | l->b5[v & 31];
                }
            return CVP_OK;
        }
        if (l->identity) {
            for (unsigned x = 0; x < count; ++x)
                ((cvp_word *)dest)[x] = ((const cvp_word *)src)[x] & 0xffffffu;
        } else if (l->bytes == 4) {
            if (l->format == CIUKI_PRESENT_XRGB8888)
                for (unsigned x = 0; x < count; ++x, src += 4)
                    ((cvp_word *)dest)[x] = l->red[src[2]] | l->green[src[1]] | l->blue[src[0]];
            else for (unsigned x = 0; x < count; ++x, src += sb) ((cvp_word *)dest)[x] = lut_pixel(l, src);
        } else if (l->bytes==1) {
            for (unsigned x=0;x<count;x++,src+=sb) ((uint8_t *)dest)[x]=(uint8_t)lut_pixel(l,src);
        } else {
            if (l->format == CIUKI_PRESENT_XRGB8888)
                for (unsigned x = 0; x < count; ++x, src += 4)
                    ((cvp_half *)dest)[x] = (uint16_t)(l->red[src[2]] | l->green[src[1]] | l->blue[src[0]]);
            else for (unsigned x = 0; x < count; ++x, src += sb) ((cvp_half *)dest)[x] = (uint16_t)lut_pixel(l, src);
        }
        return CVP_OK;
    }
    for (unsigned x = 0; x < count;) {
        unsigned sx = (first + x) / scale, n = scale - (first + x) % scale;
        if (n > count - x) n = count - x;
        uint32_t c = l->identity ? *(const cvp_word *)(src + (size_t)sx * 4) & 0xffffffu
                                 : lut_pixel(l, src + (size_t)sx * sb);
        if (l->bytes == 4) for (unsigned j = 0; j < n; ++j, ++x) ((cvp_word *)dest)[x] = c;
        else if (l->bytes==1) for (unsigned j=0;j<n;j++,x++) ((uint8_t *)dest)[x]=(uint8_t)c;
        else for (unsigned j = 0; j < n; ++j, ++x) ((cvp_half *)dest)[x] = (uint16_t)c;
    }
    return CVP_OK;
}
int cvp_palette_update(uint32_t *palette, unsigned first, unsigned count, const uint32_t *entries)
{
    if (!palette || !entries || first >= 256 || !count || count > 256-first) return CVP_BAD_RECT;
    for (unsigned i = 0; i < count; ++i) palette[first+i] = entries[i] & 0xffffff;
    return CVP_OK;
}
uint64_t cvp_present_deadline(uint64_t now)
{
    /* Split seconds to avoid multiplying a long-running nanosecond clock. */
    uint64_t sec = now / 1000000000u;
    uint32_t ns = (uint32_t)(now % 1000000000u);
    unsigned slot = (unsigned)((uint64_t)ns * 60 / 1000000000u) + 1;
    return sec * 1000000000u + ((uint64_t)slot * 1000000000u + 59) / 60;
}
