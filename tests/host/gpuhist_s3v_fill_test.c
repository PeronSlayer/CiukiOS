/* fx-gpuhist round 21 (lead decision 4): the ViRGE client's hardware clear, the 2D Rectangle Fill of S3 databook DB019-B
 * 15.4.4.2 ("This command draws a filled rectangle ... the pattern value is forced to a 1, selecting the pattern foreground
 * color": ES:[MMA4F4] colour, [MMA504] W-1 (26-16) and H (10-0), [MMA50C] destination X (26-16) and Y (10-0), [MMA500] the
 * command set with the ROP, bit 8 (mono pattern) and the clip enable) and 19.4 (CMD_SET: AE 0, HC 1, DEST FORMAT 4-2, DE 5, MP 8,
 * ROP 24-17, XP 25, YP 26, 2D COMMAND 30-27). The verifier admits exactly the 16-word packet 0xa4d4..0xa50c Mesa 6.5.3's
 * s3vDDClear emits, for the client's own colour or depth plane only; the pin names the surface of a fill-only stream.
 * Positive streams (alone, before a state block, between primitives, on a windowed back plane), targeted refusals, and a
 * mutation sweep whose oracle is an independent model of the engine: whatever the verifier accepts writes only pixels
 * whose bytes lie inside the plane the packet's DEST_BASE names, which is the client's own colour or depth plane. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "s3v_layout.h"
#include "s3v_verify.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; if (failures > 20) exit(1); } } while (0)

#define HDR_FILL ((0xa4d4u << 14) | 15u)
#define HDR_STATE ((0xb4d4u << 14) | 12u)
#define HDR_CMD ((0xb500u << 14) | 1u)
#define HDR_TRI ((0xb53cu << 14) | 17u)
/* the command word Mesa emits: 0x16000122 | 5 | (0xF0 << 17) */
#define FILL_CMD (0x16000122u | 5u | (0xF0u << 17))
#define PITCH 1280u
#define SIZE_W 640u
#define SIZE_H 480u
#define BACK 0x100000u
#define DEPTH 0x200000u
#define TEXTURE 0x300000u

static unsigned long rng = 88172645463325252ull;
static unsigned next(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (unsigned)(rng >> 11); }

static struct gpuhist_s3v_binding binding(unsigned offset, int window)
{
    struct gpuhist_s3v_binding b = {.owner = 9, .generation = 7, .surface_owner = 9, .surface_generation = 7,
        .device = 0x5631, .width = SIZE_W, .height = SIZE_H, .framebuffer_bytes = 0x400000u, .offset = offset,
        .bytes = PITCH * SIZE_H, .pitch = PITCH, .cpp = 2, .x1 = 0, .y1 = 0, .x2 = SIZE_W, .y2 = SIZE_H,
        .depth_offset = DEPTH, .depth_bytes = PITCH * SIZE_H, .texture_offset = TEXTURE, .texture_bytes = 0x80000u};
    if (window) {
        static const int32_t boxes[1][4] = {{100, 50, 260, 290}};
        CHECK(!gpuhist_clip_load(&b.clip, boxes, 1, SIZE_W, SIZE_H));
    }
    return b;
}
/* the packet s3vDDClear sends: a colour clear of the window's back plane (or the depth plane) */
static unsigned fill(uint32_t *w, uint32_t dest, unsigned width, unsigned height, uint32_t colour)
{
    w[0] = HDR_FILL;
    w[1] = 0;                            /* SRC_BASE */
    w[2] = dest;                         /* DEST_BASE */
    w[3] = (0u << 16) | (width - 1);     /* CLIP_L_R */
    w[4] = (0u << 16) | (height - 1);    /* CLIP_T_B */
    w[5] = (PITCH << 16) | PITCH;        /* DEST_SRC_STR */
    w[6] = w[7] = ~0u;                   /* MONO_PAT_0/1: forced to 1 by the hardware, data */
    w[8] = 0;                            /* PAT_BG_CLR */
    w[9] = colour;                       /* PAT_FG_CLR: the fill */
    w[10] = w[11] = 0;                   /* SRC_BG_CLR, SRC_FG_CLR */
    w[12] = FILL_CMD;
    w[13] = ((width - 1) << 16) | height;/* RWIDTH_HEIGHT: W-1, H */
    w[14] = 0;                           /* RSRC_XY */
    w[15] = 0;                           /* RDEST_XY */
    return 16;
}
static unsigned state(uint32_t *w, const struct gpuhist_s3v_binding *b, uint32_t head)
{
    w[0] = head; w[1] = b->depth_offset; w[2] = b->offset; w[3] = (b->x1 << 16) | (b->x2 - 1);
    w[4] = (b->y1 << 16) | (b->y2 - 1); w[5] = b->pitch << 16; w[6] = b->pitch;
    w[7] = 0; w[8] = 0x00112233u; w[9] = w[10] = w[11] = 0; w[12] = 0x83000007u;
    return 13;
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

/* The effects model: the pixels the engine writes for a fill packet (DB019-B 15.4.4.2: the rectangle at the destination XY,
 * W by H, cut by the hardware clip when HC is set), as byte addresses. Returns the number of pixels; the first and last byte written. */
static unsigned long long fill_effect(const uint32_t *p, unsigned *lo, unsigned *hi)
{
    unsigned l = p[3] >> 16, r = p[3] & 0xffffu, t = p[4] >> 16, bt = p[4] & 0xffffu;
    unsigned w = ((p[13] >> 16) & 0x7ffu) + 1u, h = p[13] & 0x7ffu, dx = (p[15] >> 16) & 0x7ffu, dy = p[15] & 0x7ffu;
    unsigned stride = p[5] & 0xffffu;
    /* the rectangle [dx, dx+w) x [dy, dy+h) cut to the clip [l, r] x [t, bt]: its first and last pixel and their count */
    unsigned x0 = dx > l ? dx : l, x1 = dx + w - 1 < r ? dx + w - 1 : r;
    unsigned y0 = dy > t ? dy : t, y1 = dy + h - 1 < bt ? dy + h - 1 : bt;
    *lo = ~0u; *hi = 0;
    if (!h || x0 > x1 || y0 > y1) return 0;
    *lo = p[2] + y0 * stride + x0 * 2u;
    *hi = p[2] + y1 * stride + x1 * 2u + 2u;
    return (unsigned long long)(x1 - x0 + 1u) * (y1 - y0 + 1u);
}

int main(void)
{
    struct gpuhist_s3v_binding back = binding(BACK, 0), front = binding(0, 0), window = binding(BACK, 1), screen = binding(0, 1);
    uint32_t w[64];
    unsigned n;
    /* a colour clear alone (the stream a glClear flush sends) */
    n = fill(w, BACK, SIZE_W, SIZE_H, 0x7c00u);
    CHECK(gpuhist_s3v_verify_stream(&back, w, n) == 0);
    CHECK(gpuhist_s3v_verify_stream(&window, w, n) == 0);              /* a windowed client's own back plane */
    CHECK(gpuhist_s3v_verify_stream(&front, w, n) != 0);               /* not the plane this surface binding draws to */
    /* a single-buffered lease draws on the screen plane (offset 0, no window): its clear is DEST_BASE 0 */
    n = fill(w, 0, SIZE_W, SIZE_H, 0x03e0u);
    CHECK(gpuhist_s3v_verify_stream(&front, w, n) == 0);
    CHECK(gpuhist_s3v_verify_stream(&screen, w, n) != 0);              /* a windowed client's screen plane is the desktop's */
    CHECK(gpuhist_s3v_verify_stream(&back, w, n) != 0);
    /* the depth plane, clear value 0xffff; Mesa's hardware branch fills colour then depth */
    n = fill(w, BACK, SIZE_W, SIZE_H, 0x7c00u);
    n += fill(w + n, DEPTH, SIZE_W, SIZE_H, 0xffffu);
    CHECK(n == 32 && gpuhist_s3v_verify_stream(&back, w, n) == 0 && gpuhist_s3v_verify_stream(&window, w, n) == 0);
    CHECK(gpuhist_s3v_verify_stream(&screen, w, n) != 0);              /* the colour half is the screen plane's */
    {
        uint32_t d[64];
        unsigned m = fill(d, DEPTH, SIZE_W, SIZE_H, 0xffffu);
        CHECK(gpuhist_s3v_verify_stream(&screen, d, m) == 0);           /* the depth plane is the client's even then */
        CHECK(gpuhist_s3v_verify_stream(&front, d, m) == 0);
    }
    /* a smaller window, a clear in front of a state block and a primitive, and one between two primitives */
    {
        uint32_t s[128];
        unsigned m = 0;
        m += fill(s + m, BACK, 200, 150, 0x1111u);
        m += fill(s + m, DEPTH, 200, 150, 0xffffu);
        m += state(s + m, &back, HDR_STATE);
        m += tri(s + m);
        CHECK(gpuhist_s3v_verify_stream(&back, s, m) == 0);
        m = 0;
        m += state(s + m, &back, HDR_STATE);
        m += tri(s + m);
        m += fill(s + m, BACK, SIZE_W, SIZE_H, 0x2222u);
        m += tri(s + m);
        CHECK(gpuhist_s3v_verify_stream(&back, s, m) == 0);
        /* a command record before the clear (CMDCHANGE), and the clear alone after one */
        m = 0;
        s[m++] = HDR_CMD; s[m++] = 0x83000007u;
        m += fill(s + m, BACK, SIZE_W, SIZE_H, 0x3333u);
        CHECK(gpuhist_s3v_verify_stream(&back, s, m) == 0);
    }
    /* targeted refusals: each field of the packet, one at a time */
    {
        uint32_t base[16];
        fill(base, BACK, SIZE_W, SIZE_H, 0x7c00u);
#define REFUSE(index, value) do { uint32_t x[16]; memcpy(x, base, sizeof x); x[index] = (value); \
    CHECK(gpuhist_s3v_verify_stream(&back, x, 16) != 0 && gpuhist_s3v_verify_stream(&window, x, 16) != 0); } while (0)
        REFUSE(1, BACK);                                  /* a source address: the ROP reads none, none is accepted */
        REFUSE(2, BACK + 2);                              /* another address of the plane */
        REFUSE(2, 0);                                     /* the screen plane while the client draws to its back plane */
        REFUSE(2, TEXTURE);                               /* the texture heap */
        REFUSE(2, DEPTH + PITCH * SIZE_H);                /* past the depth plane */
        REFUSE(2, 0x3fffffu);                             /* the last pixels of VRAM (the cursor's kilobyte) */
        REFUSE(3, ((0u << 16) | SIZE_W));                 /* clip right = width: one past the plane's row */
        REFUSE(3, (5u << 16) | 3u);                       /* left > right */
        REFUSE(4, (0u << 16) | SIZE_H);                   /* clip bottom = height: one row past the plane */
        REFUSE(4, (9u << 16) | 4u);
        REFUSE(5, (PITCH << 16) | (PITCH + 8));           /* the destination stride is another plane's rows */
        REFUSE(5, ((PITCH + 8) << 16) | PITCH);           /* the source stride: unread, but the packet is exactly the driver's */
        REFUSE(5, (PITCH << 16));
        REFUSE(12, FILL_CMD & ~2u);                       /* HC off: the clip would not bound the fill */
        REFUSE(12, FILL_CMD & ~(0xFFu << 17));            /* ROP 0 */
        REFUSE(12, (FILL_CMD & ~(0xFFu << 17)) | (0xCCu << 17));   /* a ROP with a source */
        REFUSE(12, FILL_CMD & ~(0xFu << 27));             /* BitBLT (2D COMMAND 0000) */
        REFUSE(12, FILL_CMD | 0x80000000u);               /* the 3D bit */
        REFUSE(12, FILL_CMD | 0x80u);                     /* IDS: the source from the image transfer port */
        REFUSE(12, FILL_CMD & ~1u);                       /* autoexecute off */
        REFUSE(12, (FILL_CMD & ~0x1cu) | 0x8u);           /* 24 bits per pixel */
        REFUSE(13, base[13] | 0x08000000u);               /* reserved bits of RWIDTH_HEIGHT */
        REFUSE(13, base[13] | 0x00000800u);
        REFUSE(14, 0x00010001u);                          /* the source XY */
        REFUSE(15, base[15] | 0x00000800u);               /* reserved bits of RDEST_XY */
#undef REFUSE
        uint32_t x[17];
        memcpy(x, base, sizeof base);
        CHECK(gpuhist_s3v_verify_stream(&back, x, 15) != 0);   /* a packet cut short */
        x[0] = (0xa4d4u << 14) | 14u;
        CHECK(gpuhist_s3v_verify_stream(&back, x, 16) != 0);   /* another length */
        x[0] = (0xa4d0u << 14) | 15u;
        CHECK(gpuhist_s3v_verify_stream(&back, x, 16) != 0);   /* another first register */
        /* the colour-only grammar of round 13 grants no depth plane: its depth fill is refused, its own plane's is not */
        struct gpuhist_s3v_binding plain = back;
        plain.depth_bytes = plain.depth_offset = plain.texture_bytes = plain.texture_offset = 0;
        CHECK(gpuhist_s3v_verify_stream(&plain, base, 16) == 0);
        fill(x, DEPTH, SIZE_W, SIZE_H, 0xffffu);
        CHECK(gpuhist_s3v_verify_stream(&plain, x, 16) != 0);
    }
    /* the swap stays the kernel's: a client stream with the SWAP packet's command (BitBLT, ROP 0xCC) is refused */
    {
        uint32_t x[16];
        fill(x, BACK, SIZE_W, SIZE_H, 0);
        x[12] = 0x01u | 0x02u | 0x04u | 0x20u | (0xCCu << 17) | (0x3u << 25);
        x[1] = BACK;
        CHECK(gpuhist_s3v_verify_stream(&back, x, 16) != 0 && gpuhist_s3v_verify_stream(&window, x, 16) != 0);
    }
    /* the sweep: every accepted mutation of a valid clear stream writes only inside the plane its DEST_BASE names */
    {
        unsigned long long accepted = 0, refused = 0, pixels = 0;
        struct gpuhist_s3v_binding bindings[4] = {back, window, front, screen};
        for (unsigned i = 0; i < 400000u; ++i) {
            uint32_t s[48];
            unsigned m = fill(s, (next() & 1) ? BACK : DEPTH, SIZE_W, SIZE_H, 0x7c00u);
            if (next() & 1) m += fill(s + m, (next() & 1) ? 0 : DEPTH, SIZE_W, SIZE_H, 0xffffu);
            const unsigned flips = 1 + next() % 3;
            for (unsigned k = 0; k < flips; ++k) {
                unsigned at = next() % m, kind = next() % 5;
                if (kind == 0) s[at] ^= 1u << (next() % 32);
                else if (kind == 1) s[at] = next();
                else if (kind == 2) s[at] += (int)(next() % 9) - 4;
                else if (kind == 3) s[at] = (next() & 1) ? 0xffffffffu : 0;
                else s[at] = (s[at] & 0xffffu) | (next() << 16);
            }
            const struct gpuhist_s3v_binding *b = &bindings[next() % 4];
            if (gpuhist_s3v_verify_stream(b, s, m)) { ++refused; continue; }
            ++accepted;
            for (unsigned at = 0; at < m && s[at] == HDR_FILL; at += 16) {
                unsigned lo, hi;
                unsigned long long px = fill_effect(s + at, &lo, &hi);
                pixels += px;
                if (!px) continue;
                const unsigned own = s[at + 2] == b->depth_offset ? b->depth_offset : b->offset;
                CHECK(s[at + 2] == b->offset || (b->depth_bytes && s[at + 2] == b->depth_offset));
                CHECK(lo >= own && hi <= own + b->bytes);        /* every written byte inside the named plane */
                CHECK(!(s[at + 2] == b->offset && !b->offset && b->clip.active));   /* never a windowed client's screen plane */
            }
            if (failures) { printf("sweep stopped at mutation %u\n", i); break; }
        }
        printf("gpuhist_s3v_fill_test: %llu accepted, %llu refused, %llu pixels written inside the named planes\n", accepted, refused, pixels);
        CHECK(accepted > 1000 && refused > 1000);
    }
    if (failures) { printf("gpuhist_s3v_fill_test FAIL (%d)\n", failures); return 1; }
    printf("gpuhist_s3v_fill_test PASS\n");
    return 0;
}
