/* SPDX-License-Identifier: MIT
 * fx-logonui: the look of the CiukiOS session screens (LOGON_UI): palette
 * roles and the anti-aliased primitives the view paints with. Included by
 * apps/logon/ui.c only. Every primitive honours the canvas clip, so a
 * repaint of one control's rectangle produces exactly the pixels of a full
 * repaint inside it (docs/design/ciukios-design-language.md section 15).
 *
 * Coverage is computed per pixel from the shape's geometry (4x4 samples for
 * rounded corners and the arrow head, distance for circles and strokes): no
 * stored artwork. No libm: LOGON_UI and its host tests link without it, so
 * square roots are integer (1/256 px) and angles are compared as vectors. The power and restart glyphs are the IEC 60417-5009 standby
 * symbol and a circular arrow, drawn from their geometry.
 */
#ifndef CIUKI_LOGON_LOOK_H
#define CIUKI_LOGON_LOOK_H
#include "../libdeskui/deskui.h"
#include <stdint.h>

struct lui_palette {
    const char *name;
    uint32_t bg, bar, bar_line, bar_text, bar_soft, bar_hot;
    uint32_t card, card_line, card_top;
    uint32_t title, text, soft, label;
    uint32_t field, field_line, field_text;
    uint32_t accent, accent_hot, accent_text, focus;
    uint32_t button, button_hot, button_line, button_text;
    uint32_t tile_hot, tile_sel;
    uint32_t link, link_hot, warn;
    uint32_t avatar, avatar_text;
    unsigned shadow;   /* darkest card shadow alpha, 0-255 */
    /* Vertical gradients: the screen background from bg (below the top bar)
     * to bg_bottom (the footer band), the top bar from bar to bar_bottom.
     * Equal values give a plain colour. */
    uint32_t bg_bottom, bar_bottom;
};
/* The portrait's flattening colour (apps/desktop/convert_portrait.py
 * BACKGROUND): the medallion disc behind the approved Ciuki portrait. */
#define LOOK_MEDALLION 0x375564u

static inline uint32_t look_mix(uint32_t fg, uint32_t bg, unsigned a)
{
    if (a >= 255) return fg & 0xffffffu;
    if (!a) return bg & 0xffffffu;
    unsigned inv = 255 - a;
    unsigned r = (((fg >> 16) & 255) * a + ((bg >> 16) & 255) * inv + 127) / 255;
    unsigned g = (((fg >> 8) & 255) * a + ((bg >> 8) & 255) * inv + 127) / 255;
    unsigned b = ((fg & 255) * a + (bg & 255) * inv + 127) / 255;
    return r << 16 | g << 8 | b;
}
static inline int look_in(const struct du_canvas *c, int x, int y)
{ return x >= c->clip.x && y >= c->clip.y && x < c->clip.x + c->clip.w && y < c->clip.y + c->clip.h &&
         x >= 0 && y >= 0 && x < c->width && y < c->height; }
static inline void look_blend(struct du_canvas *c, int x, int y, uint32_t colour, unsigned a)
{
    if (!a || !look_in(c, x, y)) return;
    uint32_t *p = c->pixels + (size_t)y * c->width + x;
    *p = look_mix(colour, *p, a);
}
static inline int look_meets(const struct du_canvas *c, struct du_rect r)
{ return r.w > 0 && r.h > 0 && r.x < c->clip.x + c->clip.w && c->clip.x < r.x + r.w && r.y < c->clip.y + c->clip.h && c->clip.y < r.y + r.h; }
/* Coverage (0-255) of pixel (px,py) of a corner quarter circle of radius r
 * whose centre is at (cx,cy) in pixel-edge coordinates: 4x4 samples. */
static inline unsigned look_corner(int px, int py, int cx, int cy, int r)
{
    unsigned in = 0;
    for (int sy = 0; sy < 4; sy++) for (int sx = 0; sx < 4; sx++) {
        int dx = (px - cx) * 8 + sx * 2 + 1, dy = (py - cy) * 8 + sy * 2 + 1;
        if (dx * dx + dy * dy <= r * r * 64) in++;
    }
    return in * 255 / 16;
}
/* Rounded rectangle, anti-aliased corners, blended over the canvas. */
static inline void look_rrect(struct du_canvas *c, struct du_rect b, int r, uint32_t colour)
{
    if (b.w <= 0 || b.h <= 0 || !look_meets(c, b)) return;
    if (r > b.w / 2) r = b.w / 2;
    if (r > b.h / 2) r = b.h / 2;
    if (r < 1) { du_fill(c, b, colour); return; }
    du_fill(c, (struct du_rect){b.x + r, b.y, b.w - 2 * r, b.h}, colour);
    du_fill(c, (struct du_rect){b.x, b.y + r, r, b.h - 2 * r}, colour);
    du_fill(c, (struct du_rect){b.x + b.w - r, b.y + r, r, b.h - 2 * r}, colour);
    for (int y = 0; y < r; y++) for (int x = 0; x < r; x++) {
        unsigned a = look_corner(x, y, r, r, r);
        look_blend(c, b.x + x, b.y + y, colour, a);
        look_blend(c, b.x + b.w - 1 - x, b.y + y, colour, a);
        look_blend(c, b.x + x, b.y + b.h - 1 - y, colour, a);
        look_blend(c, b.x + b.w - 1 - x, b.y + b.h - 1 - y, colour, a);
    }
}
/* A rounded box with a border of `line` pixels. */
static inline void look_box(struct du_canvas *c, struct du_rect b, int r, int line, uint32_t edge, uint32_t fill)
{
    look_rrect(c, b, r, edge);
    look_rrect(c, (struct du_rect){b.x + line, b.y + line, b.w - 2 * line, b.h - 2 * line}, r > line ? r - line : 0, fill);
}
static inline double look_abs(double v) { return v < 0 ? -v : v; }
static inline int look_floor(double v) { int i = (int)v; return i > v ? i - 1 : i; }
static inline double look_sqrt(double v)
{
    if (v <= 0) return 0;
    uint64_t n = (uint64_t)(v * 65536.0 + 0.5), r = 0, bit = 1ull << 62;
    while (bit > n) bit >>= 2;
    while (bit) {
        if (n >= r + bit) { n -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return (double)r / 256.0;
}
static inline unsigned look_cover(double d)   /* d: signed distance inside (>0) in pixels */
{
    if (d >= 0.5) return 255;
    if (d <= -0.5) return 0;
    return (unsigned)((d + 0.5) * 255.0 + 0.5);
}
/* Filled disc of radius r centred at (cx,cy) (pixel-edge coordinates). */
static inline void look_disc(struct du_canvas *c, double cx, double cy, double r, uint32_t colour)
{
    int x0 = look_floor(cx - r - 1), x1 = look_floor(cx + r + 2), y0 = look_floor(cy - r - 1), y1 = look_floor(cy + r + 2);
    if (!look_meets(c, (struct du_rect){x0, y0, x1 - x0, y1 - y0})) return;
    double in = r > 0.5 ? (r - 0.5) * (r - 0.5) : 0, out = (r + 0.5) * (r + 0.5);
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
        double dx = x + 0.5 - cx, dy = y + 0.5 - cy, d2 = dx * dx + dy * dy;
        if (d2 >= out) continue;
        look_blend(c, x, y, colour, d2 <= in ? 255 : look_cover(r - look_sqrt(d2)));
    }
}
/* Rows [y0,y1) filled with a vertical gradient from top to bottom colour
 * (each row one colour: the compositor still fills or copies whole rows). */
static inline void look_vgradient(struct du_canvas *c, int y0, int y1, uint32_t top, uint32_t bottom)
{
    for (int y = y0; y < y1; y++) {
        unsigned a = y1 - y0 > 1 ? (unsigned)((y - y0) * 255 / (y1 - y0 - 1)) : 0;
        du_fill(c, (struct du_rect){0, y, c->width, 1}, look_mix(bottom, top, a));
    }
}
/* Distance from p to the segment ab. */
static inline double look_segment(double px, double py, double ax, double ay, double bx, double by)
{
    double vx = bx - ax, vy = by - ay, wx = px - ax, wy = py - ay, l = vx * vx + vy * vy;
    double t = l > 0 ? (wx * vx + wy * vy) / l : 0;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    double dx = px - (ax + t * vx), dy = py - (ay + t * vy);
    return look_sqrt(dx * dx + dy * dy);
}
/* The standby symbol (IEC 60417-5009) or a clockwise circular arrow
 * (restart), in a size x size box at (x,y), stroke proportional. */
enum { LOOK_GLYPH_POWER, LOOK_GLYPH_RESTART };
static inline void look_glyph(struct du_canvas *c, int glyph, int x, int y, int size, uint32_t colour)
{
    if (!look_meets(c, (struct du_rect){x, y, size, size})) return;
    /* cos/sin of the fixed angles: 38 (standby gap); 20 and 40 (the restart
     * gap is the 80-degree sector centred on 20; the head sits at -20). */
    const double c38 = 0.788011, s38 = 0.615661, c20 = 0.939693, s20 = 0.342020, c40 = 0.766044;
    double s = size, cx = x + s / 2, cy = y + s / 2 + s * 0.03, r = s * 0.34, w = s * 0.11 > 1.3 ? s * 0.11 : 1.3;
    for (int py = y; py < y + size; py++) for (int px = x; px < x + size; px++) {
        double dx = px + 0.5 - cx, dy = py + 0.5 - cy, d = look_sqrt(dx * dx + dy * dy);
        /* Direction clockwise from the top: sin = dx/d, cos = -dy/d. */
        double sn = d > 0 ? dx / d : 0, cs = d > 0 ? -dy / d : 1;
        double best = -10, v;
        if (glyph == LOOK_GLYPH_POWER) {
            if (cs < c38) { v = w / 2 - look_abs(d - r); if (v > best) best = v; }
            for (int k = -1; k <= 1; k += 2) {   /* round ends of the open ring */
                double ex = cx + r * k * s38, ey = cy - r * c38;
                v = w / 2 - look_sqrt((px + 0.5 - ex) * (px + 0.5 - ex) + (py + 0.5 - ey) * (py + 0.5 - ey));
                if (v > best) best = v;
            }
            v = w / 2 - look_segment(px + 0.5, py + 0.5, cx, cy - r * 1.18, cx, cy - r * 0.25);
            if (v > best) best = v;
        } else {
            /* The ring without the sector from -20 to 60 degrees. */
            if (cs * c20 + sn * s20 < c40) { v = w / 2 - look_abs(d - r); if (v > best) best = v; }
            /* The arc runs clockwise from 60 to 340 degrees; its head sits at
             * 340 and points clockwise into the gap (a clockwise arrow). */
            double ex = cx - r * s20, ey = cy - r * c20;
            double tx = c20, ty = -s20, nx = -s20, ny = -c20;
            double hl = s * 0.26, hw = s * 0.22;
            double ax = ex + tx * hl * 0.55, ay = ey + ty * hl * 0.55;
            double bx = ex - tx * hl * 0.45 + nx * hw, by = ey - ty * hl * 0.45 + ny * hw;
            double qx = ex - tx * hl * 0.45 - nx * hw, qy = ey - ty * hl * 0.45 - ny * hw;
            unsigned in = 0;
            for (int sy = 0; sy < 4; sy++) for (int sx = 0; sx < 4; sx++) {
                double fx = px + (sx * 2 + 1) / 8.0, fy = py + (sy * 2 + 1) / 8.0;
                double e1 = (bx - ax) * (fy - ay) - (by - ay) * (fx - ax);
                double e2 = (qx - bx) * (fy - by) - (qy - by) * (fx - bx);
                double e3 = (ax - qx) * (fy - qy) - (ay - qy) * (fx - qx);
                if ((e1 >= 0 && e2 >= 0 && e3 >= 0) || (e1 <= 0 && e2 <= 0 && e3 <= 0)) in++;
            }
            if (in) { v = (double)in / 16.0 - 0.5; if (v > best) best = v; }
        }
        look_blend(c, px, py, colour, look_cover(best));
    }
}
/* Box-filtered size conversion of the 256x256 approved portrait (never
 * redrawn: each output pixel is the mean of the source pixels it covers). */
static inline void look_scale_portrait(const uint32_t *src, uint32_t *dst, int size)
{
    for (int y = 0; y < size; y++) for (int x = 0; x < size; x++) {
        int sx0 = x * 256 / size, sx1 = (x + 1) * 256 / size, sy0 = y * 256 / size, sy1 = (y + 1) * 256 / size;
        if (sx1 <= sx0) sx1 = sx0 + 1;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        unsigned r = 0, g = 0, b = 0, n = 0;
        for (int j = sy0; j < sy1; j++) for (int i = sx0; i < sx1; i++) {
            uint32_t p = src[j * 256 + i]; r += (p >> 16) & 255; g += (p >> 8) & 255; b += p & 255; n++;
        }
        dst[y * size + x] = (r + n / 2) / n << 16 | (g + n / 2) / n << 8 | (b + n / 2) / n;
    }
}
/* The Ciuki medallion: a disc in the portrait's flattening colour holding
 * the scaled portrait (side 0.8 x diameter keeps the ears inside the disc).
 * scaled: the portrait already converted to `side` pixels, or NULL. */
static inline void look_medallion(struct du_canvas *c, int x, int y, int diameter, const uint32_t *scaled, int side)
{
    double r = diameter / 2.0, cx = x + r, cy = y + r;
    look_disc(c, cx, cy, r, LOOK_MEDALLION);
    if (!scaled) return;
    int ox = x + (diameter - side) / 2, oy = y + (diameter - side) / 2;
    for (int j = 0; j < side; j++) for (int i = 0; i < side; i++) {
        double dx = ox + i + 0.5 - cx, dy = oy + j + 0.5 - cy;
        look_blend(c, ox + i, oy + j, scaled[j * side + i], look_cover(r - 0.5 - look_sqrt(dx * dx + dy * dy)));
    }
}
/* Soft drop shadow of a rounded box: alpha falls off over `spread` pixels
 * outside the box (offset down by `drop`). Painted once per static layer. */
static inline void look_shadow(struct du_canvas *c, struct du_rect b, int r, int spread, int drop, unsigned alpha)
{
    for (int y = b.y - spread + drop; y < b.y + b.h + spread + drop; y++)
        for (int x = b.x - spread; x < b.x + b.w + spread; x++) {
            int qy = y - drop;
            /* Distance outside the rounded box. */
            double dx = x + 0.5 < b.x + r ? b.x + r - (x + 0.5) : x + 0.5 > b.x + b.w - r ? x + 0.5 - (b.x + b.w - r) : 0;
            double dy = qy + 0.5 < b.y + r ? b.y + r - (qy + 0.5) : qy + 0.5 > b.y + b.h - r ? qy + 0.5 - (b.y + b.h - r) : 0;
            /* Under the box (d <= 0) the shadow is solid: the part the drop
             * moves below the box shows; the box itself is painted over it. */
            double d = dx == 0 && dy == 0 ? -1 : look_sqrt(dx * dx + dy * dy) - r;
            if (d >= spread) continue;
            double t = d <= 0 ? 1.0 : 1.0 - d / spread;
            look_blend(c, x, y, 0, (unsigned)(alpha * t * t + 0.5));
        }
}
#endif
