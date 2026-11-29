/* fx-gpuhist round 19: the ViRGE 3D line grammar (S3 databook DB019-B 15.4.5.1 and 19.4: registers 0xb144..0xb17c,
 * 3D COMMAND 1000; no separate point primitive: a point is a line of one scanline) and the window clip authority
 * (decision 1: the desktop's boxes bound every rectangle a windowed client programs on the screen plane).
 * Positive streams, targeted refusals and mutation sweeps whose oracle is an independent effects check: whatever
 * the verifier accepts keeps every pixel it can write inside the pinned surface and, on the screen plane of a
 * windowed client, inside one of the boxes. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "s3v_layout.h"
#include "s3v_verify.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; if (failures > 20) exit(1); } } while (0)

#define HDR_STATE ((0xb4d4u << 14) | 12u)
#define HDR_LINE_STATE ((0xb0d4u << 14) | 12u)
#define HDR_CMD ((0xb500u << 14) | 1u)
#define HDR_TRI ((0xb53cu << 14) | 17u)
#define HDR_LINE ((0xb144u << 14) | 15u)
#define CMD(op, zmode, extra) (0x80000007u | ((op) << 27) | ((zmode) << 24) | (extra))
#define LINE_CMD CMD(8u, 3u, 0)          /* 0xc3000007: the colour-only command with 3D COMMAND 1000 */
#define LINE_Z_CMD CMD(8u, 0u, 6u << 20)

static unsigned long rng = 88172645463325252ull;
static unsigned next(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (unsigned)(rng >> 11); }

static unsigned state(uint32_t *w, uint32_t head, const struct gpuhist_s3v_binding *b, uint32_t dest, uint32_t clip_lr,
                      uint32_t clip_tb, uint32_t cmd)
{
    w[0] = head;
    w[1] = b->depth_bytes ? b->depth_offset : 0;
    w[2] = dest;
    w[3] = clip_lr;
    w[4] = clip_tb;
    w[5] = b->pitch << 16;
    w[6] = b->pitch;
    w[7] = 0; w[8] = (b->depth_bytes || b->texture_bytes) ? 0x00112233u : 0; w[9] = 0; w[10] = 0; w[11] = 0;
    w[12] = cmd;
    return 13;
}
static unsigned state_full(uint32_t *w, const struct gpuhist_s3v_binding *b, uint32_t cmd)
{
    return state(w, HDR_LINE_STATE, b, b->offset, (b->x1 << 16) | (b->x2 - 1), (b->y1 << 16) | (b->y2 - 1), cmd);
}

/* A line the way Mesa's s3v_line sends it (s3v_tritmp.h SEND_LINE_COL/SEND_LINE_VERT): the ten values after the
 * four colour registers and the zero at 0xb154. y: Y START, rows: Y COUNT, ltr: DIR, x0: X START in pixels. */
static unsigned line(uint32_t *w, unsigned y, unsigned rows, int ltr, int x0, int dx_per_row_20, unsigned end0, unsigned end1)
{
    w[0] = HDR_LINE;
    w[1] = 0x00100020u; w[2] = 0x00300040u;                 /* deltgby, deltary */
    w[3] = (100u << 23) | (50u << 7); w[4] = (255u << 23) | (10u << 7);   /* gbstart, arstart */
    w[5] = 0;                                                /* 0xb154 */
    w[6] = 0x00001234u; w[7] = 0x00400000u;                  /* 3dZ delta, 3ZSTART */
    w[8] = w[9] = w[10] = 0;                                 /* 0xb160..0xb168 */
    w[11] = (end0 << 16) | end1;                             /* 3XEND0_END1 */
    w[12] = (uint32_t)dx_per_row_20;                          /* 3dX */
    w[13] = (uint32_t)((int64_t)x0 * 1048576);               /* 3XSTART */
    w[14] = y;                                               /* 3YSTART */
    w[15] = rows | (ltr ? 0x80000000u : 0);                  /* 3YCNT */
    return 16;
}
static unsigned tri(uint32_t *w)
{
    uint32_t r[17] = {0};
    r[9] = 0; r[10] = 100u << 20; r[11] = 0; r[12] = 100u << 20; r[13] = 0; r[14] = 140u << 20;
    r[15] = 50; r[16] = (3u << 16) | 2u;
    w[0] = HDR_TRI;
    memcpy(w + 1, r, sizeof r);
    return 18;
}

static struct gpuhist_s3v_binding plain_binding(void)
{
    return (struct gpuhist_s3v_binding){.owner = 9, .generation = 7, .surface_owner = 9, .surface_generation = 7,
        .device = 0x5631, .width = 640, .height = 480, .framebuffer_bytes = 0x400000u, .offset = 0x100000u,
        .bytes = 1280u * 480u, .pitch = 1280, .cpp = 2, .x1 = 0, .y1 = 0, .x2 = 640, .y2 = 480};
}

/* The independent oracle: a second reading of the same stream by the rules of the databook alone. */
static void effects(const struct gpuhist_s3v_binding *b, const uint32_t *w, unsigned n)
{
    uint32_t cmd = 0;
    unsigned gw = b->width, gh = b->height;
    for (unsigned at = 0; at < n;) {
        if (w[at] == HDR_STATE || w[at] == HDR_LINE_STATE) {
            cmd = w[at + 12];
            gw = b->width; gh = b->height;
            if (b->clip.active && !b->offset) {
                unsigned bx = (w[at + 2] % b->pitch) / 2, by = w[at + 2] / b->pitch;
                unsigned l = w[at + 3] >> 16, r = w[at + 3] & 0xffff, t = w[at + 4] >> 16, bt = w[at + 4] & 0xffff;
                int inside = 0;
                CHECK(!((w[at + 2] % b->pitch) & 1) && l <= r && t <= bt);
                for (unsigned i = 0; i < b->clip.count; ++i)
                    if ((int)(bx + l) >= b->clip.box[i].x1 && (int)(by + t) >= b->clip.box[i].y1 &&
                        (int)(bx + r + 1) <= b->clip.box[i].x2 && (int)(by + bt + 1) <= b->clip.box[i].y2) inside = 1;
                CHECK(inside);
                gw = b->width - bx; gh = b->height - by;
            } else {
                CHECK(w[at + 2] == b->offset && w[at + 3] == ((b->x1 << 16) | (b->x2 - 1)));
            }
            at += 13;
        } else if (w[at] == HDR_CMD) { cmd = w[at + 1]; at += 2; }
        else if (w[at] == HDR_LINE) {
            CHECK(((cmd >> 27) & 15) == 8);
            unsigned y = w[at + 14], rows = w[at + 15] & 0x7ff;
            CHECK(y < gh && rows >= 1 && rows <= y + 1 && !(w[at + 15] & 0x7ffff800u));
            CHECK(!w[at + 5] && !w[at + 8] && !w[at + 9] && !w[at + 10] && !(w[at + 7] & 0x80000000u));
            CHECK(!(w[at + 3] & 0x80008000u) && !(w[at + 4] & 0x80008000u));
            CHECK(((w[at + 11] >> 16) & 0x7ff) <= gw && (w[at + 11] & 0x7ff) <= gw && !(w[at + 11] & 0xf800f800u));
            for (unsigned row = 0; row < rows; ++row) {
                int64_t x = (int64_t)(int32_t)w[at + 13] + (int64_t)(int32_t)w[at + 12] * row;
                CHECK(x >= -2 * 1048576 && x < ((int64_t)gw + 2) * 1048576);
            }
            at += 16;
        } else { CHECK(((cmd >> 27) & 15) != 8); at += 18; }
        CHECK(cmd >> 31);
    }
}

int main(void)
{
    struct gpuhist_s3v_binding b = plain_binding();
    uint32_t w[256];
    unsigned n;

    /* colour-only grammar: a line is the base command with 3D COMMAND 1000 */
    n = state_full(w, &b, LINE_CMD); n += line(w + n, 100, 51, 1, 10, 1 << 20, 10, 60);
    CHECK(!gpuhist_s3v_verify_stream(&b, w, n)); effects(&b, w, n);
    /* the 12-register state may start at the triangle block too (the same registers, 3D triangle alias) */
    w[0] = HDR_STATE; CHECK(!gpuhist_s3v_verify_stream(&b, w, n));
    w[0] = HDR_LINE_STATE;
    /* a point: one scanline, no X step (DB019-B has no point command; Mesa's s3v_point is empty and a point is a line of one scanline) */
    n = state_full(w, &b, LINE_CMD); n += line(w + n, 200, 1, 0, 300, 0, 300, 300);
    CHECK(!gpuhist_s3v_verify_stream(&b, w, n)); effects(&b, w, n);
    /* an X-major line: its run is bounded by the end pixels, the start carries the half-pixel extension (SET_LINE_DIR) */
    n = state_full(w, &b, LINE_CMD); n += line(w + n, 10, 11, 1, 1, 60 << 20 | 0x8000, 0, 639);
    CHECK(!gpuhist_s3v_verify_stream(&b, w, n));
    /* a line packet under a triangle command, a triangle packet under a line command: refused */
    n = state_full(w, &b, 0x83000007u); n += line(w + n, 100, 51, 1, 10, 1 << 20, 10, 60);
    CHECK(gpuhist_s3v_verify_stream(&b, w, n) == -22);
    n = state_full(w, &b, LINE_CMD); n += tri(w + n);
    CHECK(gpuhist_s3v_verify_stream(&b, w, n) == -22);
    /* the command change of Mesa's CMDCHANGE (0xb500) moves between the two */
    n = state_full(w, &b, 0x83000007u); n += tri(w + n); w[n++] = HDR_CMD; w[n++] = LINE_CMD;
    n += line(w + n, 100, 51, 1, 10, 1 << 20, 10, 60); w[n++] = HDR_CMD; w[n++] = 0x83000007u; n += tri(w + n);
    CHECK(!gpuhist_s3v_verify_stream(&b, w, n)); effects(&b, w, n);
    w[13 + 18 + 1] = 0xc3000007u ^ 0x00000010u; CHECK(gpuhist_s3v_verify_stream(&b, w, n) == -22);   /* 8 bpp dest */
    /* round 28: a stream of state only (upstream's state block before a dropped primitive) is admitted and draws nothing;
     * its state block is still checked in full, and a truncated one is refused */
    n = state_full(w, &b, LINE_CMD); CHECK(gpuhist_s3v_verify_stream(&b, w, n) == 0);
    n = state_full(w, &b, 0x83000007u); CHECK(gpuhist_s3v_verify_stream(&b, w, n) == 0);
    w[n++] = HDR_CMD; w[n++] = LINE_CMD; CHECK(gpuhist_s3v_verify_stream(&b, w, n) == 0);
    CHECK(gpuhist_s3v_verify_stream(&b, w, 12) == -22);
    n = state_full(w, &b, LINE_CMD & ~1u); CHECK(gpuhist_s3v_verify_stream(&b, w, n) == -22);   /* AE off: would execute */
    n = state_full(w, &b, LINE_CMD); w[2] = b.offset + b.bytes; CHECK(gpuhist_s3v_verify_stream(&b, w, n) == -22);

    /* targeted refusals of the line registers */
    struct { const char *what; unsigned word; uint32_t value; } bad[] = {
        {"y start past the height", 14, 481}, {"y start beyond 11 bits", 14, 0x800}, {"zero scanlines", 15, 0},
        {"more scanlines than rows above y", 15, 102}, {"count reserved bit 11", 15, 51 | 0x800},
        {"count reserved bit 30", 15, 51 | 0x40000000u}, {"0xb154 used", 5, 1}, {"0xb160 used", 8, 1},
        {"0xb164 used", 9, 1}, {"0xb168 used", 10, 1}, {"end0 beyond the surface", 11, (641u << 16) | 60},
        {"end1 beyond the surface", 11, (10u << 16) | 641}, {"end reserved bit 11", 11, (10u << 16) | 60 | 0x800},
        {"end reserved bit 27", 11, (10u << 16) | 60 | 0x08000000u}, {"x start negative", 13, 0x80000000u},
        {"x start beyond the surface", 13, 643u << 20}, {"x start 3 pixels outside", 13, (uint32_t)(-3 * 1048576)},
        {"x step walks out of the surface", 12, 40u << 20}, {"green/blue start bit 15", 3, 0x8000u},
        {"alpha/red start sign", 4, 0x80000000u}, {"z start sign", 7, 0x80000000u},
    };
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
        n = state_full(w, &b, LINE_CMD); n += line(w + n, 100, 51, 1, 10, 1 << 20, 10, 60);
        w[13 + bad[i].word] = bad[i].value;
        CHECK(gpuhist_s3v_verify_stream(&b, w, n) == -22);
        if (gpuhist_s3v_verify_stream(&b, w, n) != -22) printf("  accepted: %s\n", bad[i].what);
    }
    /* round 26 (lead decision 1): one row and column past the surface, as Mesa's SET_LINE_VERT sends for a line touching the
     * bottom or right edge (y = h - win.y, end = (int)win.x), are admitted: the verified CLIP_T_B/CLIP_L_R cut them */
    n = state_full(w, &b, LINE_CMD); n += line(w + n, 100, 51, 1, 10, 1 << 20, 10, 60);
    w[13 + 14] = 480; CHECK(!gpuhist_s3v_verify_stream(&b, w, n));
    n = state_full(w, &b, LINE_CMD); n += line(w + n, 100, 51, 1, 10, 1 << 20, 10, 60);
    w[13 + 11] = (640u << 16) | 640u; w[13 + 13] = 640u << 20; w[13 + 12] = 0; CHECK(!gpuhist_s3v_verify_stream(&b, w, n));
    w[13 + 13] = (640u << 20) + 1; CHECK(gpuhist_s3v_verify_stream(&b, w, n) == -22);
    /* a truncated line packet, the colour-only command with another op, fog on a line */
    n = state_full(w, &b, LINE_CMD); n += line(w + n, 100, 51, 1, 10, 1 << 20, 10, 60);
    CHECK(gpuhist_s3v_verify_stream(&b, w, n - 1) == -22);
    n = state_full(w, &b, CMD(9u, 3u, 0)); n += line(w + n, 100, 51, 1, 10, 1 << 20, 10, 60);
    CHECK(gpuhist_s3v_verify_stream(&b, w, n) == -22);

    /* extended binding: Z-buffered line with the Z registers as data (the Z address is X/Y, never a register) */
    struct gpuhist_s3v_layout l;
    struct gpuhist_s3v_plan_request pr = {0x400000u, 640, 480, 1280, 2, 0};
    if (gpuhist_s3v_layout_plan(&pr, &l)) { puts("plan"); return 2; }
    unsigned buffer = gpuhist_s3v_layout_buffer_bytes(1280, 480);
    struct gpuhist_s3v_binding e = b;
    e.offset = l.back; e.bytes = buffer; e.depth_offset = l.depth; e.depth_bytes = buffer;
    e.texture_offset = l.texture; e.texture_bytes = l.texture_bytes;
    n = state_full(w, &e, LINE_Z_CMD); n += line(w + n, 100, 51, 1, 10, 1 << 20, 10, 60);
    CHECK(!gpuhist_s3v_verify_stream(&e, w, n)); effects(&e, w, n);
    n = state_full(w, &e, LINE_Z_CMD | (1u << 17)); n += line(w + n, 100, 51, 1, 10, 1 << 20, 10, 60);
    CHECK(gpuhist_s3v_verify_stream(&e, w, n) == -22);                  /* fog with a Gouraud line */
    n = state_full(w, &e, CMD(8u, 1u, 0)); n += line(w + n, 100, 51, 1, 10, 1 << 20, 10, 60);
    CHECK(gpuhist_s3v_verify_stream(&e, w, n) == -22);                  /* MUX buffering */
    n = state_full(w, &e, CMD(8u, 0u, 0)); w[1] = 0; n += line(w + n, 100, 51, 1, 10, 1 << 20, 10, 60);
    CHECK(gpuhist_s3v_verify_stream(&e, w, n) == -22);                  /* Z base must be the depth grant */

    /* mutation sweep (no window): every accepted flip keeps the oracle's effects */
    uint32_t base[256];
    unsigned bn = state_full(base, &e, LINE_Z_CMD); bn += line(base + bn, 100, 51, 1, 10, 1 << 20, 10, 60);
    bn += line(base + bn, 479, 480, 0, 300, 0, 300, 301);
    base[bn++] = HDR_CMD; base[bn++] = CMD(0u, 0u, 0u); bn += tri(base + bn);
    CHECK(!gpuhist_s3v_verify_stream(&e, base, bn));
    unsigned accepted = 0, refused = 0;
    for (unsigned i = 0; i < 200000; ++i) {
        memcpy(w, base, bn * 4);
        unsigned flips = 1 + next() % 3;
        for (unsigned k = 0; k < flips; ++k) w[next() % bn] ^= 1u << (next() % 32);
        if (!gpuhist_s3v_verify_stream(&e, w, bn)) { ++accepted; effects(&e, w, bn); } else ++refused;
    }
    CHECK(accepted > 100 && refused > 10000);
    printf("line sweep: %u accepted (effects held), %u refused\n", accepted, refused);

    /* ---- the window clip authority ---- */
    struct gpuhist_s3v_binding f = b;           /* the screen plane: offset 0, the whole surface */
    f.offset = 0;
    static const int32_t two[2][4] = {{100, 50, 300, 250}, {300, 50, 420, 150}};   /* touching boxes */
    CHECK(!gpuhist_clip_load(&f.clip, two, 2, 640, 480));
    /* DEST_BASE is the window corner, the clip is relative to it: the rectangle [110,190] x [60,140] is in box 0 */
    uint32_t corner = 60u * 1280u + 110u * 2u;
    n = state(w, HDR_LINE_STATE, &f, corner, (0u << 16) | 80, (0u << 16) | 80, LINE_CMD);
    n += line(w + n, 80, 81, 1, 0, 1 << 20, 0, 80);
    CHECK(!gpuhist_s3v_verify_stream(&f, w, n)); effects(&f, w, n);
    /* the same rectangle moved right by 140 straddles the two boxes: refused (DRI1 repeats per box) */
    n = state(w, HDR_LINE_STATE, &f, 60u * 1280u + 250u * 2u, 80, 80, LINE_CMD); n += line(w + n, 80, 81, 1, 0, 1 << 20, 0, 80);
    CHECK(gpuhist_s3v_verify_stream(&f, w, n) == -22);
    /* one box each: both accepted, in one stream (a second state block is checked in full) */
    n = state(w, HDR_LINE_STATE, &f, 60u * 1280u + 110u * 2u, 80, 80, LINE_CMD); n += line(w + n, 80, 81, 1, 0, 1 << 20, 0, 80);
    n += state(w + n, HDR_LINE_STATE, &f, 60u * 1280u + 310u * 2u, 100, 60, LINE_CMD); n += line(w + n, 60, 61, 1, 0, 1 << 20, 0, 100);
    CHECK(!gpuhist_s3v_verify_stream(&f, w, n)); effects(&f, w, n);
    /* a rectangle outside every box, partly outside the one it starts in, and the whole screen: refused */
    uint32_t cases[][3] = {{0, 639, 479}, {0, 80, 80}, {60u * 1280u + 110u * 2u, 200, 80}, {60u * 1280u + 110u * 2u, 80, 200}};
    for (unsigned i = 0; i < 4; ++i) {
        n = state(w, HDR_LINE_STATE, &f, cases[i][0], cases[i][1], cases[i][2], LINE_CMD);
        n += line(w + n, 10, 11, 1, 0, 1 << 20, 0, 10);
        CHECK(gpuhist_s3v_verify_stream(&f, w, n) == -22);
    }
    /* DEST_BASE not on a pixel, a clip registers inversion, a corner outside the surface */
    n = state(w, HDR_LINE_STATE, &f, corner + 1, 80, 80, LINE_CMD); n += line(w + n, 10, 11, 1, 0, 1 << 20, 0, 10);
    CHECK(gpuhist_s3v_verify_stream(&f, w, n) == -22);
    n = state(w, HDR_LINE_STATE, &f, corner, (80u << 16) | 10, 80, LINE_CMD); n += line(w + n, 10, 11, 1, 0, 1 << 20, 0, 10);
    CHECK(gpuhist_s3v_verify_stream(&f, w, n) == -22);
    n = state(w, HDR_LINE_STATE, &f, 480u * 1280u, 80, 80, LINE_CMD); n += line(w + n, 10, 11, 1, 0, 1 << 20, 0, 10);
    CHECK(gpuhist_s3v_verify_stream(&f, w, n) == -22);
    /* geometry is relative to the window corner and bounded by the surface: x beyond the right edge is refused */
    n = state(w, HDR_LINE_STATE, &f, corner, 80, 80, LINE_CMD); n += line(w + n, 80, 81, 1, 600, 0, 600, 600);
    CHECK(gpuhist_s3v_verify_stream(&f, w, n) == -22);
    /* a window with nothing visible, and an inactive set: the whole-surface grammar */
    struct gpuhist_s3v_binding none = f;
    CHECK(!gpuhist_clip_load(&none.clip, NULL, 0, 640, 480));
    n = state(w, HDR_LINE_STATE, &none, corner, 80, 80, LINE_CMD); n += line(w + n, 80, 81, 1, 0, 1 << 20, 0, 80);
    CHECK(gpuhist_s3v_verify_stream(&none, w, n) == -22);
    struct gpuhist_s3v_binding off = f;
    memset(&off.clip, 0, sizeof off.clip);
    n = state(w, HDR_LINE_STATE, &off, corner, 80, 80, LINE_CMD); n += line(w + n, 80, 81, 1, 0, 1 << 20, 0, 80);
    CHECK(gpuhist_s3v_verify_stream(&off, w, n) == -22);           /* exact whole-surface registers still required */
    n = state_full(w, &off, LINE_CMD); n += line(w + n, 80, 81, 1, 0, 1 << 20, 0, 80);
    CHECK(!gpuhist_s3v_verify_stream(&off, w, n));
    /* an active set on the BACK buffer changes nothing (the kernel's own copy into the boxes is the swap) */
    struct gpuhist_s3v_binding back = b;
    CHECK(!gpuhist_clip_load(&back.clip, two, 2, 640, 480));
    n = state_full(w, &back, LINE_CMD); n += line(w + n, 80, 81, 1, 0, 1 << 20, 0, 80);
    CHECK(!gpuhist_s3v_verify_stream(&back, w, n));
    n = state(w, HDR_LINE_STATE, &back, back.offset + 2, 639, 479, LINE_CMD); n += line(w + n, 80, 81, 1, 0, 1 << 20, 0, 80);
    CHECK(gpuhist_s3v_verify_stream(&back, w, n) == -22);

    /* clip loader */
    struct gpuhist_clip_set cs = {0};
    static const int32_t empty_box[1][4] = {{10, 10, 10, 20}}, outside[1][4] = {{0, 0, 641, 20}}, negative[1][4] = {{-1, 0, 20, 20}};
    CHECK(gpuhist_clip_load(&cs, empty_box, 1, 640, 480) == -22 && !cs.active);
    CHECK(gpuhist_clip_load(&cs, outside, 1, 640, 480) == -22);
    CHECK(gpuhist_clip_load(&cs, negative, 1, 640, 480) == -22);
    CHECK(gpuhist_clip_load(&cs, two, 33, 640, 480) == -22);
    CHECK(gpuhist_clip_load(&cs, NULL, 1, 640, 480) == -22);
    CHECK(!gpuhist_clip_load(&cs, two, 2, 640, 480) && cs.active && cs.count == 2);
    CHECK(gpuhist_clip_load(&cs, empty_box, 1, 640, 480) == -22 && cs.count == 2);   /* unchanged on error */
    CHECK(gpuhist_clip_contains(&cs, 100, 50, 300, 250) && !gpuhist_clip_contains(&cs, 100, 50, 301, 250));
    CHECK(gpuhist_clip_contains(&cs, 5, 5, 5, 9) && !gpuhist_clip_contains(NULL, 0, 0, 1, 1));

    /* mutation sweep on the windowed state block and its line */
    unsigned wn = state(base, HDR_LINE_STATE, &f, corner, 80, 80, LINE_CMD); wn += line(base + wn, 80, 81, 1, 0, 1 << 20, 0, 80);
    wn += state(base + wn, HDR_LINE_STATE, &f, 60u * 1280u + 310u * 2u, 100, 60, LINE_CMD); wn += line(base + wn, 60, 61, 1, 0, 1 << 20, 0, 100);
    CHECK(!gpuhist_s3v_verify_stream(&f, base, wn));
    accepted = refused = 0;
    for (unsigned i = 0; i < 200000; ++i) {
        memcpy(w, base, wn * 4);
        unsigned flips = 1 + next() % 3;
        for (unsigned k = 0; k < flips; ++k) w[next() % wn] ^= 1u << (next() % 32);
        if (!gpuhist_s3v_verify_stream(&f, w, wn)) { ++accepted; effects(&f, w, wn); } else ++refused;
    }
    CHECK(accepted > 100 && refused > 10000);
    printf("window sweep: %u accepted (effects held), %u refused\n", accepted, refused);
    puts(failures ? "FAIL" : "gpuhist_s3v_line_test PASS");
    return failures != 0;
}
