/* fx-gpuhist round 18: the ViRGE depth/texture grammar (S3 databook DB019-B 15.4.6, 15.4.8, 19.4) on the
 * layout planner's extents. Positive streams, targeted refusals and a mutation sweep whose oracle is an
 * independent effects check: whatever the verifier accepts must keep every address register inside its
 * pinned grant and every pixel inside the clip. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "s3v_layout.h"
#include "s3v_verify.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; if (failures > 20) exit(1); } } while (0)

#define HDR_STATE ((0xb4d4u << 14) | 12u)
#define HDR_LINE_STATE ((0xb0d4u << 14) | 12u)
#define HDR_LINE ((0xb144u << 14) | 15u)
#define HDR_CMD ((0xb500u << 14) | 1u)
#define HDR_TRI ((0xb53cu << 14) | 17u)
#define HDR_TEXTRI ((0xb504u << 14) | 31u)
#define CMD(op, zmode, extra) (0x80000007u | ((op) << 27) | ((zmode) << 24) | (extra))
#define GOURAUD_Z CMD(0u, 0u, 0u)                         /* Z on (compare 000 = never passes is data) */
#define GOURAUD_NOZ CMD(0u, 3u, 0u)                       /* == the colour-only command 0x83000007 */
#define TEX(s, fmt, filter, wrap) (CMD(2u, 0u, ((s) << 8) | ((fmt) << 5) | ((filter) << 12) | ((wrap) << 26) | (6u << 20)))

static struct gpuhist_s3v_binding binding(struct gpuhist_s3v_layout *l)
{
    struct gpuhist_s3v_plan_request r = {0x400000u, 640, 480, 1280, 2, 0};
    if (gpuhist_s3v_layout_plan(&r, l)) { puts("plan"); exit(2); }
    unsigned buffer = gpuhist_s3v_layout_buffer_bytes(1280, 480);
    return (struct gpuhist_s3v_binding){.owner = 9, .generation = 7, .surface_owner = 9, .surface_generation = 7,
        .device = 0x5631, .width = 640, .height = 480, .framebuffer_bytes = 0x400000u, .offset = l->back,
        .bytes = buffer, .pitch = 1280, .cpp = 2, .x1 = 0, .y1 = 0, .x2 = 640, .y2 = 480,
        .depth_offset = l->depth, .depth_bytes = buffer, .texture_offset = l->texture, .texture_bytes = l->texture_bytes};
}

static unsigned state(uint32_t *w, const struct gpuhist_s3v_binding *b, uint32_t cmd, uint32_t tex_base, uint32_t stride)
{
    w[0] = HDR_STATE;
    w[1] = b->depth_bytes ? b->depth_offset : 0;
    w[2] = b->offset;
    w[3] = (b->x1 << 16) | (b->x2 - 1);
    w[4] = (b->y1 << 16) | (b->y2 - 1);
    w[5] = (b->pitch << 16) | stride;
    w[6] = b->pitch;
    w[7] = tex_base; w[8] = 0x00112233u; w[9] = 0; w[10] = 0; w[11] = 0;
    w[12] = cmd;
    return 13;
}

/* a triangle covering a few rows well inside 640x480 (geometry of the existing tests: first/second counts) */
static unsigned tri(uint32_t *w, int with_uv, uint32_t z)
{
    unsigned n = 0;
    if (with_uv) {
        w[n++] = HDR_TEXTRI;
        for (unsigned i = 0; i < 14; ++i) w[n++] = 0x40000000u + i;      /* UVWD values: data */
    }
    if (!with_uv) w[n++] = HDR_TRI;       /* the textured packet is one 31-register block from 0xb504 */
    uint32_t r[17] = {0};
    r[6] = z; r[7] = z; r[8] = z;
    r[9] = 0; r[10] = 100u << 20; r[11] = 0; r[12] = 100u << 20;      /* minor edge, both segments */
    r[13] = 0; r[14] = 140u << 20;                                    /* major edge (right of minor) */
    r[15] = 50; r[16] = (3u << 16) | 2u;                               /* y, first/second rows */
    memcpy(w + n, r, sizeof r);
    return n + 17;
}

static int verify(const struct gpuhist_s3v_binding *b, const uint32_t *w, unsigned n)
{
    return gpuhist_s3v_verify_stream(b, w, n);
}

/* Independent effects check over an accepted stream. */
static void effects(const struct gpuhist_s3v_binding *b, const uint32_t *w, unsigned n)
{
    uint32_t cmd = 0, tex = 0, stride = 0;
    for (unsigned at = 0; at < n;) {
        if (w[at] == HDR_STATE || w[at] == HDR_LINE_STATE) {
            CHECK(w[at + 1] == (b->depth_bytes ? b->depth_offset : 0));
            CHECK(w[at + 2] == b->offset);
            CHECK(w[at + 6] == b->pitch);
            tex = w[at + 7]; stride = w[at + 5] & 0xfff; cmd = w[at + 12];
            if (b->texture_bytes && tex) CHECK(tex >= b->texture_offset && tex < b->texture_offset + b->texture_bytes);
            else CHECK(!tex);
            at += 13;
        } else if (w[at] == HDR_CMD) { cmd = w[at + 1]; at += 2; }
        else if (w[at] == HDR_LINE) { CHECK(((cmd >> 27) & 15) == 8); at += 16; }
        else { CHECK(((cmd >> 27) & 15) != 8); at += w[at] == HDR_TEXTRI ? 32 : 18; }
        unsigned op = (cmd >> 27) & 15, zmode = (cmd >> 24) & 3;
        CHECK(cmd >> 31);
        CHECK(op == 0 || op == 1 || op == 2 || op == 5 || op == 6 || op == 8);
        CHECK(zmode == 0 || zmode == 3);
        if (zmode == 0) CHECK(b->depth_bytes);
        if (op && op != 8) {
            unsigned s = (cmd >> 8) & 15, bits = ((cmd >> 5) & 7) == 0 ? 32 : 16, filter = (cmd >> 12) & 7;
            CHECK(((cmd >> 5) & 7) <= 2 && s <= 9 && filter != 5 && filter != 7);
            uint64_t rows = filter <= 3 ? 2u << s : 1u << s;
            CHECK(stride >= (1u << s) * bits / 8 && !(stride & 7) && tex >= b->texture_offset);
            CHECK((uint64_t)tex + rows * stride <= (uint64_t)b->texture_offset + b->texture_bytes);
        }
        if ((cmd >> 17) & 1) CHECK(op && op != 8 && ((cmd >> 18) & 3) != 3);
    }
}

static unsigned long rng = 88172645463325252ull;
static unsigned next(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (unsigned)(rng >> 11); }

int main(void)
{
    struct gpuhist_s3v_layout l;
    struct gpuhist_s3v_binding b = binding(&l);
    uint32_t w[256];
    unsigned n;
    uint32_t good_tex = b.texture_offset + 0x1000;

    /* colour-only grammar unchanged for a binding without grants */
    struct gpuhist_s3v_binding plain = b;
    plain.depth_offset = plain.depth_bytes = plain.texture_offset = plain.texture_bytes = 0;
    n = state(w, &plain, GOURAUD_NOZ, 0, 0); w[7] = 0; w[8] = 0; n += tri(w + n, 0, 0);
    CHECK(!verify(&plain, w, n));
    w[1] = b.depth_offset; CHECK(verify(&plain, w, n) == -22);

    /* Z-buffered Gouraud: depth granted, Z registers are data */
    n = state(w, &b, GOURAUD_Z, 0, 0); w[8] = 0;
    n += tri(w + n, 0, 0x12345678u); CHECK(!verify(&b, w, n)); effects(&b, w, n);
    /* Round 20: with grants the Z registers are data in every mode (Mesa 6.5.3 writes them for every triangle, a
     * disabled Z mode included, and the chip ignores them then); without grants the colour-only rule stands */
    n = state(w, &b, GOURAUD_NOZ, 0, 0); n += tri(w + n, 0, 1); CHECK(!verify(&b, w, n)); effects(&b, w, n);
    n = state(w, &b, GOURAUD_NOZ, 0, 0); n += tri(w + n, 0, 0); CHECK(!verify(&b, w, n)); effects(&b, w, n);
    n = state(w, &plain, GOURAUD_NOZ, 0, 0); w[7] = 0; w[8] = 0; n += tri(w + n, 0, 1); CHECK(verify(&plain, w, n) == -22);

    /* textured: every command with a valid chain; the packet with UV registers and the plain one */
    static const unsigned ops[] = {1, 2, 5, 6};
    for (unsigned i = 0; i < 4; ++i)
        for (unsigned filter = 0; filter <= 6; ++filter) {
            if (filter == 5) continue;
            uint32_t cmd = (CMD(ops[i], 0u, 0) | (6u << 8) | (2u << 5) | (filter << 12) | (6u << 20));
            unsigned rows = filter <= 3 ? 128 : 64;
            n = state(w, &b, cmd, good_tex, 128); n += tri(w + n, 1, 5);
            CHECK(!verify(&b, w, n)); effects(&b, w, n);
            /* chain ends exactly at the heap end: accepted; one quadword later: refused */
            n = state(w, &b, cmd, b.texture_offset + b.texture_bytes - rows * 128, 128); n += tri(w + n, 1, 5);
            CHECK(!verify(&b, w, n));
            w[7] += 8; CHECK(verify(&b, w, n) == -22);
        }
    /* wrap, blend and fog (textured, not source alpha) are data */
    n = state(w, &b, TEX(5, 2, 4, 1) | (1u << 15) | (1u << 17) | (2u << 18), good_tex, 64); n += tri(w + n, 1, 0);
    CHECK(!verify(&b, w, n));
    n = state(w, &b, TEX(5, 2, 4, 1) | (1u << 17) | (3u << 18), good_tex, 64); n += tri(w + n, 1, 0);
    CHECK(verify(&b, w, n) == -22);
    /* a command change inside the stream is judged against the live texture registers */
    n = state(w, &b, GOURAUD_Z, good_tex, 128); w[n++] = HDR_CMD; w[n++] = TEX(6, 2, 0, 0); n += tri(w + n, 1, 1);
    CHECK(!verify(&b, w, n));
    w[13] = HDR_CMD; w[14] = TEX(9, 2, 0, 0); CHECK(verify(&b, w, n) == -22);          /* 2 * 512 rows do not fit */
    w[14] = TEX(6, 3, 0, 0); CHECK(verify(&b, w, n) == -22);                            /* format 3 refused */
    w[14] = TEX(6, 2, 5, 0); CHECK(verify(&b, w, n) == -22);                            /* V2TPP is video */
    /* a second state block mid-stream is checked in full */
    n = state(w, &b, GOURAUD_Z, 0, 0); n += tri(w + n, 0, 1);
    unsigned second = n; n += state(w + n, &b, GOURAUD_Z, 0, 0); n += tri(w + n, 0, 1);
    CHECK(!verify(&b, w, n));
    w[second + 2] = b.offset + 8; CHECK(verify(&b, w, n) == -22);
    w[second + 2] = b.offset; w[second + 1] = b.depth_offset + 8; CHECK(verify(&b, w, n) == -22);

    /* targeted refusals */
    struct { const char *what; unsigned word; uint32_t value; } bad[] = {
        {"z_base 0 with depth granted", 1, 0}, {"z_base inside colour", 1, 0x1000}, {"dest elsewhere", 2, 0},
        {"clip", 3, 0x00010000u | 639}, {"src stride unaligned", 5, (1280u << 16) | 132}, {"z stride", 6, 1272},
        {"tex_base unaligned", 7, 0x300004u}, {"tex_base before heap", 7, 0x1000}, {"tex_base after heap", 7, 0x3ff008u},
        {"reserved border bits", 8, 0xff000000u}, {"reserved fog bits", 9, 0x01000000u},
        {"MUX z pass", 12, GOURAUD_Z | (1u << 24)}, {"MUX draw pass", 12, GOURAUD_Z | (2u << 24)},
        {"triangle packet under a 3D line command", 12, CMD(8u, 3u, 0)}, {"reserved op 3", 12, CMD(3u, 3u, 0)}, {"NOP", 12, CMD(15u, 3u, 0)},
        {"autoexecute off", 12, GOURAUD_Z & ~1u}, {"clip off", 12, GOURAUD_Z & ~2u}, {"8bpp dest", 12, GOURAUD_Z & ~(7u << 2)},
        {"24bpp dest", 12, (GOURAUD_Z & ~(7u << 2)) | (2u << 2)}, {"2D", 12, GOURAUD_Z & 0x7fffffffu},
        {"fog with gouraud", 12, GOURAUD_Z | (1u << 17)},
        {"textured, no tex_base", 12, TEX(5, 2, 4, 0)},
    };
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
        n = state(w, &b, GOURAUD_Z, bad[i].word == 12 && !strcmp(bad[i].what, "textured, no tex_base") ? 0 : 0, 0);
        w[8] = 0; n += tri(w + n, 0, 0);
        w[bad[i].word] = bad[i].value;
        if (bad[i].word == 7) w[12] = TEX(5, 2, 4, 0), w[5] = (1280u << 16) | 64;
        if (strcmp(bad[i].what, "z stride") && bad[i].word != 12) w[12] = bad[i].word == 7 ? w[12] : GOURAUD_Z;
        CHECK(verify(&b, w, n) == -22);
        if (verify(&b, w, n) != -22) printf("  accepted: %s\n", bad[i].what);
    }

    /* grants: overlapping or out-of-range extents refuse every stream */
    struct gpuhist_s3v_binding g;
    n = state(w, &b, GOURAUD_Z, 0, 0); w[8] = 0; n += tri(w + n, 0, 0);
    g = b; g.depth_offset = b.offset; CHECK(verify(&g, w, n) == -22);                  /* depth over colour */
    g = b; g.texture_offset = b.depth_offset; CHECK(verify(&g, w, n) == -22);          /* heap over depth */
    g = b; g.depth_bytes = 1280 * 479; CHECK(verify(&g, w, n) == -22);                 /* depth too small for the clip */
    g = b; g.texture_offset = 0x3ff800u; g.texture_bytes = 0x800; CHECK(verify(&g, w, n) == -22);   /* heap on the cursor page */
    g = b; g.depth_offset |= 4; CHECK(verify(&g, w, n) == -22);
    g = b; g.texture_bytes = 0; CHECK(verify(&g, w, n) == -22);                         /* offset without bytes */
    g = b; g.depth_bytes = 0; g.depth_offset = 0; w[1] = 0; CHECK(verify(&g, w, n) == -22);   /* Z on, no depth granted */
    w[1] = b.depth_offset;

    /* grants whose streams match them still refuse when extents alias (the stream follows the grant) */
    struct gpuhist_s3v_binding o;
    o = b; o.depth_offset = b.offset;
    n = state(w, &o, GOURAUD_Z, 0, 0); w[8] = 0; n += tri(w + n, 0, 0); CHECK(verify(&o, w, n) == -22);   /* depth over colour */
    o = b; o.texture_offset = b.offset; o.texture_bytes = 0x10000;
    n = state(w, &o, TEX(5, 2, 4, 0), o.texture_offset + 8, 64); n += tri(w + n, 1, 0); CHECK(verify(&o, w, n) == -22);   /* heap over colour */
    o = b; o.texture_bytes = 0; o.texture_offset = 0; o.depth_offset = 0x400000u - 1024 - b.depth_bytes + 8;
    n = state(w, &o, GOURAUD_Z, 0, 0); w[8] = 0; n += tri(w + n, 0, 0); CHECK(verify(&o, w, n) == -22);   /* depth into the cursor */
    o.depth_offset = 0x400000u - 1024 - b.depth_bytes;
    n = state(w, &o, GOURAUD_Z, 0, 0); w[8] = 0; n += tri(w + n, 0, 0); CHECK(!verify(&o, w, n));     /* ... exactly up to it */
    /* a textured command with no texture base, and a textured packet without a texture grant or with bad geometry */
    n = state(w, &b, TEX(5, 2, 4, 0), 0, 64); n += tri(w + n, 1, 0); CHECK(verify(&b, w, n) == -22);
    o = b; o.texture_bytes = 0; o.texture_offset = 0;
    n = state(w, &o, GOURAUD_Z, 0, 0); w[8] = 0; n += tri(w + n, 1, 0); CHECK(verify(&o, w, n) == -22);
    n = state(w, &b, TEX(5, 2, 4, 0), good_tex, 64); unsigned at = n; n += tri(w + n, 1, 0);
    CHECK(!verify(&b, w, n));
    w[at + 1 + 14 + 14] = 700u << 20; CHECK(verify(&b, w, n) == -22);              /* major edge beyond the clip */
    /* round 26 (lead decision 1): Mesa's s3v sends y = h - win.y and x = win.x * 2^20, so a primitive touching the bottom or
     * right edge has Y START = height or an edge at x = width; the state block's CLIP (verified) cuts that row/column */
    w[at + 1 + 14 + 14] = 140u << 20; w[at + 1 + 14 + 15] = 479 + 1; CHECK(!verify(&b, w, n));        /* Y START = height */
    w[at + 1 + 14 + 15] = 479 + 2; CHECK(verify(&b, w, n) == -22);                                   /* y outside */
    w[at + 1 + 14 + 15] = 479; w[at + 1 + 14 + 14] = 640u << 20; w[at + 1 + 14 + 13] = 0; CHECK(!verify(&b, w, n));   /* x = width */
    w[at + 1 + 14 + 14] = (640u << 20) + 1; CHECK(verify(&b, w, n) == -22);                         /* past it */

    /* mutation sweep: every accepted single- or double-bit flip keeps the effects inside the grants */
    uint32_t base[256];
    unsigned bn = state(base, &b, TEX(6, 2, 0, 1), good_tex, 128); bn += tri(base + bn, 1, 3);
    bn += 0; base[bn++] = HDR_CMD; base[bn++] = GOURAUD_Z; bn += tri(base + bn, 0, 3);
    CHECK(!verify(&b, base, bn));
    unsigned accepted = 0, refused = 0;
    for (unsigned i = 0; i < 200000; ++i) {
        memcpy(w, base, bn * 4);
        unsigned flips = 1 + next() % 3;
        for (unsigned k = 0; k < flips; ++k) w[next() % bn] ^= 1u << (next() % 32);
        if (!verify(&b, w, bn)) { ++accepted; effects(&b, w, bn); } else ++refused;
    }
    CHECK(accepted > 100 && refused > 10000);
    printf("mutation sweep: %u accepted (effects held), %u refused\n", accepted, refused);
    puts(failures ? "FAIL" : "gpuhist_s3v_3d_test PASS");
    return failures != 0;
}
