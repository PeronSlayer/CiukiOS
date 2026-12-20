/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5) tdfx port: the complete Mesa 7.11.2 tdfx driver over the
 * complete Glide3x h5 DRI library, through the shared device adapter
 * (sdk/mesa/device.c), the shared DRM dispatcher (drm.c), the tdfx DRM
 * module (mesa_owner.c, mesa_drm.c, the Linux v6.2 tdfx module) and the
 * command-FIFO transport (mesa_transport.c), into an independent model of
 * the chip (mesa_tdfx_mock.h). */
#define USE_MGL_NAMESPACE 1
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#include "ciuki_mesa.h"
#include "device.h"
#include "mesa_tdfx_mock.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
/* <unistd.h>/<sys/wait.h> clash with abi.h's signal and sysconf names. */
extern int fork(void);
extern int waitpid(int, int *, int);

static struct chip *chip;
static struct tdfx_mesa_owner owner;
static struct tdfx_fifo_stats fifo_stats;
static struct render3d_service *service;
static uint32_t heap_first = 0x200000u, heap_end = 0x1000000u;
static unsigned submits;
/* Kernel transfers of pixel planes, by plane (set per session: front, back, depth). */
static uint32_t plane_front, plane_front_end, plane_back, plane_depth;
static uint64_t moved_front, moved_back, moved_depth;
static int owner_submit(void *ctx, const struct tdfx_mesa_config *c, const uint32_t *w, uint32_t n)
{
    (void)ctx;
    submits++;
    int e = tdfx_fifo_submit(&chip_io, c, w, n, &fifo_stats);
    if (!e) chip_assert_restored(chip);
    return e;
}
static int owner_memory(void *ctx, uint32_t at, void *data, uint32_t bytes, int write)
{
    (void)ctx;
    assert(at >= heap_first && bytes <= heap_end - at && !chip->enabled);
    if (write) memcpy(chip->vram + at, data, bytes);
    else memcpy(data, chip->vram + at, bytes);
    if (plane_depth && at >= plane_depth) moved_depth += bytes;
    else if (plane_depth && at >= plane_back) moved_back += bytes;
    else if (at >= plane_front && at < plane_front_end) moved_front += bytes;
    return 0;
}
static void owner_lost(void *ctx) { (void)ctx; assert(!"owner lost"); }
struct tdfx_mesa_owner *tdfx3d_mesa_owner(void *device) { return device == &owner ? &owner : NULL; }
#ifdef TDFX_MESA_SLI
#include "tdfx_sli_fixture.h"
#endif

static void linux_module(void)
{
    static const uint16_t yes[] = {3, 4, 5, 7, 9, 0xb}, no[] = {1, 2, 6, 8, 0xc};
    for (unsigned i = 0; i < sizeof(yes) / sizeof(*yes); i++) assert(tdfx_linux_device(0x121a, yes[i]));
    for (unsigned i = 0; i < sizeof(no) / sizeof(*no); i++) assert(!tdfx_linux_device(0x121a, no[i]));
    assert(!tdfx_linux_device(0x1002, 5));
    int major, minor, patch;
    const char *name;
    tdfx_linux_version(&major, &minor, &patch, &name);
    assert(major == 1 && minor == 0 && patch == 0 && !strcmp(name, "tdfx"));
    puts("Linux v6.2 tdfx module: tdfx_PCI_IDS (Banshee, Velocity, Voodoo3, Voodoo4/5) and version 1.0.0 PASS");
}
static void layouts(void)
{
    static const struct { uint16_t device; uint32_t w, h, bits, depth, end; } cases[] = {
        {5, 640, 480, 16, 16, 0x1000000}, {5, 1024, 768, 16, 16, 0x1000000}, {3, 800, 600, 16, 16, 0x1000000},
        {9, 1024, 768, 32, 24, 0x2000000}, {9, 640, 480, 16, 16, 0x2000000}, {7, 1600, 1200, 32, 24, 0x2000000}};
    for (unsigned i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
        struct tdfx_mesa_config c;
        assert(!tdfx_mesa_layout(cases[i].device, cases[i].w, cases[i].h, cases[i].bits, cases[i].depth, 0x200000,
                                 cases[i].end, &c));
        uint32_t cpp = cases[i].bits / 8, stride = (cases[i].w * cpp + 127) / 128, rows = (cases[i].h + 31) / 32;
        uint32_t lfb = 1024;
        while (lfb < 16384 && lfb < stride * 128) lfb <<= 1;
        assert(c.fifo == 0x200000 && c.front == c.fifo + CM_TDFX_FIFO_BYTES + 4096);
        assert(c.color_pitch >= cases[i].w * cpp && !(c.color_pitch & 31));
        assert(c.texture >= c.front + c.color_pitch * cases[i].h + 4096 && !(c.texture & 4095));
        assert(c.texture_bytes >= 1024 * 1024 && c.texture + c.texture_bytes + 4096 <= c.back);
        assert(!(c.back & 4095) && c.tile_stride == stride && c.buffer_bytes == stride * rows * 4096);
        assert(c.depth == c.back + c.buffer_bytes && c.depth + c.buffer_bytes <= cases[i].end);
        assert((uint64_t)c.back + 2ull * rows * 32 * lfb <= cases[i].end); /* Glide's LFB view */
    }
    struct tdfx_mesa_config c;
    assert(tdfx_mesa_layout(5, 640, 480, 32, 24, 0x200000, 0x1000000, &c) == -95);  /* Voodoo3 renders 16-bit */
    assert(tdfx_mesa_layout(3, 640, 480, 16, 24, 0x200000, 0x1000000, &c) == -95);
    assert(tdfx_mesa_layout(5, 1600, 1200, 16, 16, 0x200000, 0x600000, &c) == -12);
    puts("Layout: ring, linear front, texture extent, tiled back/aux and Glide LFB view inside the heap PASS");
}
static void transport(void)
{
    chip = chip_new();
    struct tdfx_mesa_config c;
    assert(!tdfx_mesa_layout(5, 640, 480, 16, 16, heap_first, heap_end, &c));
    for (unsigned i = 0; i < 1000; i++) {
        uint32_t x = (i * 2654435761u) % 1280u, y = (i * 40503u) % 480u;
        assert(tdfx_tile_address(c.back, c.tile_stride, x, y) == chip_tile(c.back, c.tile_stride, x, y));
    }
    enum { PACKETS = 25000 };
    uint32_t *w = malloc(PACKETS * 8);
    assert(w);
    for (unsigned i = 0; i < PACKETS; i++) { w[2 * i] = 1u | (0x4bu << 3) | (1u << 16); w[2 * i + 1] = i; }
    assert(!tdfx_fifo_submit(&chip_io, &c, w, PACKETS * 2, &fifo_stats));
    assert(chip->chunks == 2 && chip->register_writes[0][0x4b] == PACKETS && chip->fbi[0x4b] == PACKETS - 1);
    assert(chip->nops == 2 && chip->wax_writes[0x1c] == 2);   /* the DDX NOPs after each chunk */
    chip_assert_restored(chip);
    chip->busy_fifo = 1;
    uint64_t before = chip->register_writes[0][0x4b];
    assert(tdfx_fifo_submit(&chip_io, &c, w, 2, &fifo_stats) == -16 && chip->register_writes[0][0x4b] == before);
    chip->busy_fifo = 0;
    chip->stall = 1;
    assert(tdfx_fifo_submit(&chip_io, &c, w, 2, &fifo_stats) == -110);
    chip_free(chip);
    free(w);
    puts("Transport: InstallFifo/hole counting, two ring chunks, DDX NOP sync, 2D/miscInit0 restoration, busy FIFO and stall PASS");
}

/* Verifier: hostile streams submit nothing and keep the admitted state. */
static unsigned verifier_submits;
static uint32_t captured[CM_TDFX_MAX_WORDS + 1024];
static uint32_t captured_words;
static int capture(void *ctx, const uint32_t *w, uint32_t n)
{
    (void)ctx;
    verifier_submits++;
    memcpy(captured, w, n * 4);
    captured_words = n;
    return 0;
}
static int nop_idle(void *ctx) { (void)ctx; return 0; }
static int run(struct tdfx_mesa *m, const uint32_t *w, uint32_t n)
{
    static struct { uint32_t words, flags, data[4096]; } s;
    assert(n <= 4096);
    s.words = n; s.flags = 0;
    memcpy(s.data, w, n * 4);
    return tdfx_mesa_control(m, CM_TDFX_SUBMIT, &s, 8 + n * 4);
}
#define PK4(chipmask, reg, mask) (4u | ((uint32_t)(reg) << 3) | ((uint32_t)(chipmask) << 11) | ((uint32_t)(mask) << 15))
#define WAX4(reg, mask) (4u | ((uint32_t)(reg) << 3) | (1u << 14) | ((uint32_t)(mask) << 15))
static void verifier(void)
{
    struct tdfx_mesa_config c;
    assert(!tdfx_mesa_layout(5, 640, 480, 16, 16, heap_first, heap_end, &c));
    struct tdfx_mesa_host h = {.alloc = allocate, .free = deallocate, .submit = capture, .idle = nop_idle};
    struct tdfx_mesa *m = tdfx_mesa_create(&h, &c);
    assert(m);
    const uint32_t tri[] = {(3u) | (3u << 6) | (4u << 10), 0, 0, 0, 0x41200000u, 0, 0, 0x41200000u, 0x41200000u, 0};
    assert(cm_tdfx_packet_words(tri, 10) == 10);   /* packet 3: 3 vertices of X, Y, Z */
    assert(!run(m, tri, 10) && verifier_submits == 1);
    /* the kernel prologue: 2D destination is the client's front buffer */
    assert(captured[0] == (1u | (2u << 3) | (1u << 14) | (1u << 15) | (4u << 16)) && captured[3] == c.front);
    uint32_t texbase = (c.texture & 0x01fffff0u) | ((c.texture >> 24) & 2u);
    struct { uint32_t w[16]; unsigned n; } bad[] = {
        {{PK4(0, 0x7b, 1), c.front + 4096}, 2},                       /* colour buffer outside */
        {{PK4(0, 0x7c, 1), c.tile_stride}, 2},                        /* stride without tiling */
        {{PK4(0, 0x7d, 1), c.texture}, 2},                            /* aux buffer elsewhere */
        {{PK4(0, 0x46, 1), 641u}, 2},                                 /* clip right beyond width */
        {{PK4(0, 0x47, 1), 481u}, 2},                                 /* clip top beyond height */
        {{PK4(0, 0x80, 1), (2u << 16) | 1u}, 2},                      /* clip left > right */
        {{PK4(0, 0x78, 1), 2u}, 2},                                   /* 32bpp writes on a 16-bit buffer */
        {{PK4(0, 0x78, 1), 4u | (100u << 3)}, 2},                     /* Y origin above the drawable */
        {{PK4(2, 0xc3, 1), texbase - 0x10000u}, 2},                   /* texture below the extent */
        {{PK4(2, 0xc3, 1), (c.texture + c.texture_bytes) & 0x01fffff0u}, 2}, /* texture past the end */
        {{PK4(4, 0xc1, 1), (1u << 24) | (1u << 2) | (1u << 8)}, 2},  /* unowned multibase-128 */
        {{PK4(2, 0xc0, 1), 1u << 31}, 2},                             /* compressed */
        {{PK4(2, 0xc3, 1), texbase | 1u}, 2},                         /* tiled texture */
        {{PK4(2, 0xc0, 1), 15u << 8}, 2},                             /* ARGB8888 on Voodoo3 */
        {{PK4(0, 0x83, 1), 1u}, 2},                                   /* sliCtrl */
        {{PK4(0, 0x84, 1), 1u}, 2},                                   /* aaCtrl */
        {{PK4(0, 0x44, 1), 0x200u}, 2},                               /* fbzMode without SST_ENRECTCLIP */
    };
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
        uint32_t s[32];
        memcpy(s, bad[i].w, bad[i].n * 4);
        memcpy(s + bad[i].n, tri, sizeof(tri));
        assert(run(m, s, bad[i].n + 10) == -22 && verifier_submits == 1);
    }
    const uint32_t fill_bad[] = {PK4(0, 0x7b, 1), c.texture, PK4(0, 0x49, 1), 0};
    assert(run(m, fill_bad, 4) == -22);
    struct { uint32_t w[16]; unsigned n; } refused[] = {
        {{PK4(0, 0x00, 1), 0}, 2}, {{PK4(0, 0x01, 1), 0}, 2}, {{PK4(0, 0x4f, 1), 0}, 2},        /* status, intrCtrl, userIntr */
        {{PK4(2, 0xc7, 1), 0}, 2}, {{PK4(0, 0x53, 1), 0}, 2}, {{PK4(0, 0x87, 1), 0}, 2},        /* trexInit0, stats, reserved */
        {{WAX4(0x04, 1), 0}, 2}, {{WAX4(0x05, 1), 0}, 2}, {{WAX4(0x02, 1), 0}, 2},              /* 2D dst base/format, clip */
        {{WAX4(0x20, 1), 0}, 2},                                                                 /* 2D launch area */
        {{WAX4(0x1c, 1), (0x55u << 24) | (1u << 8) | 1u}, 2},                                    /* blit with another ROP */
        {{WAX4(0x0d, 1), c.depth | (1u << 31), WAX4(0x1c, 1), (0xccu << 24) | (1u << 8) | 1u}, 4}, /* blit from aux */
        {{WAX4(0x1a, 1), 641u | (1u << 16), WAX4(0x1c, 1), (0xccu << 24) | (1u << 8) | 1u}, 4},    /* blit too wide */
        {{5u | (2u << 3), c.back, 0, 0}, 4},                                                     /* linear write into back */
        {{5u | (1u << 3) | (2u << 30), c.texture, 0}, 3},                                         /* 3D LFB space */
        {{5u | (1u << 3) | (3u << 30), c.texture, 0}, 3},                                         /* texture port */
        {{6u, 0, 0, 0}, 4}, {{7u}, 1}, {{2u | (1u << 3), 0}, 2},                                  /* packets 6, 7, 2 */
        {{(3u << 3) | ((c.fifo >> 2) << 6), PK4(0, 0x48, 1), 0}, 3},                              /* jump not last */
        {{(3u << 3) | (((c.fifo + 4096) >> 2) << 6)}, 1},                                       /* jump elsewhere */
        {{(1u << 3)}, 1},                                                                        /* JSR */
        {{1u | (0x48u << 3) | (5u << 16), 0}, 2},                                               /* truncated */
        {{3u | (3u << 6) | (4u << 10) | (1u << 29), 0, 0, 0, 0, 0, 0, 0, 0, 0}, 10},              /* bogus words */
        {{3u | (3u << 6) | (0x104u << 10), 0, 0, 0, 0, 0, 0, 0, 0, 0}, 10},                      /* reserved pmask */
        {{3u | (3u << 3) | (1u << 6), 0, 0}, 3},                                                 /* command 3 */
    };
    for (unsigned i = 0; i < sizeof(refused) / sizeof(*refused); i++)
        assert(run(m, refused[i].w, refused[i].n) == -22 && verifier_submits == 1);
    static struct { uint32_t words, flags, data[4]; } odd = {2, 1, {PK4(0, 0x48, 1), 0}};
    assert(tdfx_mesa_control(m, CM_TDFX_SUBMIT, &odd, 16) == -22);
    odd.flags = 0;
    assert(tdfx_mesa_control(m, CM_TDFX_SUBMIT, &odd, 20) == -22 && tdfx_mesa_control(m, 0x41, &odd, 16) == -22);
    /* Dropped registers: the swap command and overlay/desktop addresses
     * never reach the chip; the rest of the packet does. */
    const uint32_t swap[] = {PK4(0, 0x48, 1), 0, PK4(0, 0x4a, 1), 0, PK4(0, 0x94, 1), c.front, PK4(0, 0x86, 1), 0,
                             1u | (0x4au << 3) | (1u << 16), 1, (3u << 3) | ((c.fifo >> 2) << 6)};
    assert(!run(m, swap, 11) && verifier_submits == 2);
    unsigned seen_swap = 0;
    for (uint32_t at = 0; at < captured_words;) {
        uint32_t n = chip_packet(captured + at, captured_words - at), hd = captured[at];
        assert(n);
        if ((hd & 7u) == 4u && !((hd >> 14) & 1u)) {
            uint32_t index = (hd >> 3) & 0xffu, mask = (hd >> 15) & 0x3fffu;
            for (unsigned b = 0; b < 14; b++)
                if (mask & (1u << b)) assert(index + b != 0x4a && index + b != 0x94 && index + b != 0x86);
            if (index == 0x48 && mask == 1u && ((hd >> 11) & 7u) == 0) seen_swap++;   /* the NOP survives */
        }
        if ((hd & 7u) == 1u && !((hd >> 14) & 1u)) assert(((hd >> 3) & 0xffu) != 0x4a);
        assert((hd & 7u) != 0u);   /* the wrap jump is stripped */
        at += n;
    }
    assert(seen_swap == 1);
    /* state survives a refused stream: a draw after the refusals still uses
     * the client's back buffer */
    assert(!run(m, tri, 10) && verifier_submits == 3);
    /* a texture inside the extent (64x64 16-bit at the extent's start) */
    uint32_t lod = (2u << 2) | (2u << 8);  /* LOD 2 (64x64) only */
    uint32_t base = c.texture - (256u * 256u + 128u * 128u) * 2u;
    const uint32_t textured[] = {PK4(2, 0xc0, 0xb), 10u << 8, lod, (base & 0x01fffff0u) | ((base >> 24) & 2u)};
    uint32_t s[32];
    memcpy(s, textured, sizeof(textured));
    memcpy(s + 4, tri, sizeof(tri));
    assert(!run(m, s, 14) && verifier_submits == 4);
    /* one texel past the extent's end is refused (+32-byte fetch slack) */
    base = c.texture + c.texture_bytes - 64u * 64u * 2u + 64u - (256u * 256u + 128u * 128u) * 2u;
    s[3] = (base & 0x01fffff0u) | ((base >> 24) & 2u);
    assert(run(m, s, 14) == -22);
    /* Glide's texture-download brackets: a 2D NOP (gsst.c pre/postPacket)
     * is admitted and never counted as a blit; the Napalm state restore's
     * renderMode group (gglide.c grGlideSetState, mask 0x787) keeps every
     * register but the fbiStencilFail counter. */
    const uint32_t nop2d[] = {1u | (0x1cu << 3) | (1u << 14) | (1u << 16), 1u << 8};
    assert(!run(m, nop2d, 2) && verifier_submits == 5);
    const uint32_t restore[] = {PK4(0, 0x78, 0x787), 0, 0, 0, 7, c.width, c.height, 0};
    assert(!run(m, restore, 8) && verifier_submits == 6);
    for (uint32_t at = 0; at < captured_words;) {
        uint32_t n = chip_packet(captured + at, captured_words - at), hd = captured[at];
        if ((hd & 7u) == 4u && ((hd >> 3) & 0xffu) == 0x78u) assert(((hd >> 15) & 0x3fffu) == 0x707u);
        at += n;
    }
    struct tdfx_mesa_stats st;
    tdfx_mesa_stats(m, &st);
    assert(st.submissions == 6 && st.refused >= 40 && st.dropped == 5 && st.blits == 0);
    tdfx_mesa_destroy(m);
    puts("Verifier: buffers, clips, render format, Y origin, texture footprints, SLI/AA, refused registers and packets, "
         "2D blits, linear writes, jumps, truncation, dropped scanout registers, transactional state PASS");
}
/* fx-tdfxold: Banshee has one TMU (Glide3x h5 gpci.c SST_DEVICE_ID_H3
 * num_tmu=1), yet Glide h5 still names TMU1 in some writes on it (the
 * session below records them). The verifier admits TMU1-addressed and
 * broadcast writes on Banshee as on 0004/0005, as Linux DRI1 sent them to the
 * chip; on Banshee only TMU0 is a texture unit for the footprint check. */
static void banshee_verifier(void)
{
    const uint32_t tri[] = {(3u) | (3u << 6) | (4u << 10), 0, 0, 0, 0x41200000u, 0, 0, 0x41200000u, 0x41200000u, 0};
    static const uint16_t chips[] = {3, 4, 5};
    for (unsigned k = 0; k < sizeof(chips) / sizeof(*chips); k++) {
        struct tdfx_mesa_config c;
        assert(!tdfx_mesa_layout(chips[k], 640, 480, 16, 16, heap_first, heap_end, &c));
        struct tdfx_mesa_host h = {.alloc = allocate, .free = deallocate, .submit = capture, .idle = nop_idle};
        struct tdfx_mesa *m = tdfx_mesa_create(&h, &c);
        assert(m);
        uint32_t s[16];
        static const uint32_t masks[] = {4u, 2u, 0u, 6u};
        for (unsigned i = 0; i < sizeof(masks) / sizeof(*masks); i++) {
            unsigned before = verifier_submits;
            s[0] = PK4(masks[i], 0x48, 1); s[1] = 0;          /* nopCMD (distate.c TMU0|TMU1 NOP) */
            s[2] = PK4(masks[i], 0xc0, 1); s[3] = 0;          /* textureMode 0: unit disabled */
            memcpy(s + 4, tri, sizeof(tri));
            assert(!run(m, s, 14) && verifier_submits == before + 1);
        }
        /* 32-bit colour stays refused on every H3 chip (layout: VSA-100 only). */
        assert(tdfx_mesa_layout(chips[k], 640, 480, 32, 24, heap_first, heap_end, &c) == -95);
        tdfx_mesa_destroy(m);
    }
    puts("Verifier fx-tdfxold: Banshee 0003, Velocity 0004 and Voodoo3 0005 admit TMU1-addressed and broadcast state "
         "writes as Glide emits them, 16-bit only PASS");
}

/* Full chain. */
static uint32_t token = 11, generation = 12;
static unsigned bits_now;
static int reject_jitter;
static bool qualified(void *ctx, uint32_t g) { (void)ctx; return g == generation; }
static int exchange(void *opaque, struct ciuki_w32_render3d_args *a, void *data)
{
    (void)opaque;
    struct fb_device fb = {.width = 640, .height = 480, .bpp = bits_now, .pitch = 640 * (bits_now / 8),
                           .generation = generation};
#ifdef TDFX_MESA_SLI
    fb.mapped = chip->vram; fb.size = fb.pitch*fb.height; fb.green_size = 6;
#endif
    int lease = a->token == token && a->generation == generation;
    int e = drm_dispatch(service, 10, a, data, a->bytes, &fb, lease);
    if (e) fprintf(stderr, "DRM kind=%u command=%#x bytes=%u error=%d\n", a->kind, a->resource, a->bytes, e);
    return e;
}
static void triangle(int units)
{
    glBegin(GL_TRIANGLES);
    glColor4f(1, .5f, .25f, .5f);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 0); if (units > 1) glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 0);
    glVertex3f(-.5f, -.5f, 0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 1, 0); if (units > 1) glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 1, 0);
    glVertex3f(.5f, -.5f, 0);
    glMultiTexCoord2fARB(GL_TEXTURE0_ARB, 0, 1); if (units > 1) glMultiTexCoord2fARB(GL_TEXTURE1_ARB, 0, 1);
    glVertex3f(-.5f, .5f, 0);
    glEnd();
}
static void session(uint16_t device, unsigned bits, const char *name)
{
    bits_now = bits;
    submits = 0;
    chip = chip_new();
    unsigned depth = bits == 16 ? 16 : 24, cpp = bits / 8, units = device == 3 ? 1 : 2;
    heap_end = tdfx_mesa_napalm(device) ? 0x2000000u : 0x1000000u;
    owner = (struct tdfx_mesa_owner){.ready = 1, .generation = generation, .device = device, .scanout = 0,
        .scanout_pitch = 640 * cpp, .submit = owner_submit, .memory = owner_memory, .lost = owner_lost};
#ifdef TDFX_MESA_SLI
    sli_start_fixture();
#endif
    const struct render3d_backend backend = {.drm = &tdfx_mesa_drm_driver, .qualified = qualified};
    service = calloc(1, sizeof(*service));
    assert(service);
    *service = (struct render3d_service){.host = {.alloc = allocate, .free = deallocate}, .backend = &backend,
        .device = &owner, .generation = generation, .heap_first = heap_first, .heap_end = heap_end, .admission = true};
    struct ciuki_w32_render3d_args request = {.width = 640, .height = 480, .format = bits, .levels = depth,
                                              .token = token, .generation = generation};
    struct cm_device *dev = cm_device_open(exchange, NULL, &request);
    assert(dev);
    struct tdfx_mesa_config c;
    assert(!tdfx_mesa_layout(device, 640, 480, bits, depth, heap_first, heap_end, &c));
    plane_front = c.front; plane_front_end = c.front + c.color_pitch * 480u; plane_back = c.back; plane_depth = c.depth;
    moved_front = moved_back = moved_depth = 0;
    struct cm_context *ctx = cm_device_context(dev, NULL, 1, bits == 32 ? 8 : 0, bits == 32 ? 8 : 0);
    if (reject_jitter) {
        assert(!ctx && !submits && !service->quarantined);
        cm_device_close(dev);
        assert(!service->drm);
        free(service);
#ifdef TDFX_MESA_SLI
        for (unsigned die = 1; die < owner.chips; die++) chip_free(sli_dies[die]);
#endif
        chip_free(chip);
        return;
    }
    assert(ctx);
    const char *renderer = (const char *)glGetString(GL_RENDERER);
    printf("%s: vendor=%s renderer=%s\n", name, glGetString(GL_VENDOR), renderer);
    /* diget.c GR_HARDWARE: one VSA-100 is "Voodoo4"; tdfx_dd.c keeps 7 characters. */
    /* fx-tdfxold: 0004 is SST_DEVICE_ID_H4, "Voodoo3 (tm)" (diget.c GR_HARDWARE). */
    assert(strstr(renderer, device == 3 ? "Banshee" : device == 4 || device == 5 ? "Voodoo3" : owner.chips > 1 ? "Voodoo5" : "Voodoo4"));
    glViewport(0, 0, 640, 480);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
#ifdef TDFX_MESA_SLI
    glClearColor(.25f, .5f, .75f, 1);
#endif
    GLuint textures[2];
    glGenTextures(2, textures);
    for (unsigned unit = 0; unit < units; unit++) {
        unsigned side = unit ? 8 : 256;
        uint32_t *data = malloc(side * side * 4);
        assert(data);
        for (unsigned i = 0; i < side * side; i++) data[i] = 0xff000000u | (i * 2654435761u >> 8);
        glActiveTextureARB(GL_TEXTURE0_ARB + unit);
        glBindTexture(GL_TEXTURE_2D, textures[unit]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, side, side, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        glEnable(GL_TEXTURE_2D);
        free(data);
    }
    uint64_t triangles = chip->triangles, blits = chip->blits;
    for (unsigned frame = 0; frame < 10; frame++) {
        if (frame == 5) glBlendFunc(GL_ONE, GL_ONE);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        triangle(units);
        assert(glGetError() == GL_NO_ERROR);
        assert(!cm_swap(ctx));
        assert(!cm_device_present(dev));
        struct cm_cost cost;
        cm_get_cost(ctx, &cost);
        assert(!cost.error && !cost.fallback_mask && !cost.software_spans);
        assert(chip->triangles == triangles + frame + 1);
#ifdef TDFX_MESA_SLI
        for (unsigned die = 0; die < owner.chips; die++) assert(sli_dies[die]->filled_pixels > 0);
        if (getenv("FX_GLIDE_AA_SAMPLE")) for (unsigned die = 0; die < owner.chips; die++)
            assert((sli_dies[die]->fbi[0x84] & 0x0fffffffu) == 0x00204081u);
#endif
        if (!owner.chips) assert(chip->blits >= blits + 2 * (frame + 1)); /* single-die GPU copies */
        assert(chip->fbi[0x7b] == c.back && chip->fbi[0x7c] == ((1u << 15) | c.tile_stride));
        assert(chip->fbi[0x7d] == c.depth && (chip->fbi[0x78] & 3u) == (bits == 32 ? 2u : 0u));
        for (unsigned t = 0; t < units; t++) {
            uint32_t b = chip->tmu[t][0xc3];
            uint32_t address = (b & 0x01fffff0u) | ((b & 2u) << 24);
            /* texBaseAddr names level 0 of the full 256-texel chain
             * (ditex.c _grTexCalcBaseAddress): up to 349525 texels of
             * absent larger levels, 4 bytes each in ARGB8888, lie below. */
            assert(chip->tmu[t][0xc0] && address + 349525u * 4u > c.texture && address < c.texture + c.texture_bytes);
        }
    }
    assert(chip->texture_words >= (256u * 256u * 2u + (units > 1 ? 8u * 8u * 2u : 0u)) / 4u);
    assert(!chip->dropped_seen && fifo_stats.chunks >= 10 && submits >= 20); /* frames and presents */
    /* fx-tdfxold: Glide h5 on a one-TMU Banshee still names TMU1 in some
     * register writes (recorded for the family contract); the verifier
     * admits them as Linux DRI1 sent them to the chip. */
    if (units == 1) {
        fprintf(stderr, "%s: TMU1-addressed writes %llu masks %#x:", name, (unsigned long long)chip->tmu1_addressed,
                chip->tmu1_masks);
        for (unsigned i = 0; i < 256; i++)
            if (chip->tmu1_index[i]) fprintf(stderr, " 0x%02x=%llu", i, (unsigned long long)chip->tmu1_index[i]);
        fprintf(stderr, "\n");
    }
    /* Pixels: a block drawn by DrawPixels reaches the back buffer through
     * Glide's LFB view and the tiled transfer, Glide's swap blit copies it
     * to the front buffer, PRESENT to the desktop. */
    glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_DITHER);
    for (unsigned unit = 0; unit < units; unit++) { glActiveTextureARB(GL_TEXTURE0_ARB + unit); glDisable(GL_TEXTURE_2D); }
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, 640, 0, 480, -1, 1);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    enum { S = 16 };
    uint8_t block[S * S * 4];
    for (unsigned i = 0; i < S * S; i++) {
        block[4 * i] = (uint8_t)((i * 8) & 0xf8); block[4 * i + 1] = (uint8_t)((i * 4) & 0xfc);
        block[4 * i + 2] = (uint8_t)((255 - i) & 0xf8); block[4 * i + 3] = 255;
    }
    uint64_t front_before = moved_front, back_before = moved_back, depth_before = moved_depth;
    glDrawBuffer(GL_BACK);
    glRasterPos2i(8, 8);
    glDrawPixels(S, S, GL_RGBA, GL_UNSIGNED_BYTE, block);
    assert(glGetError() == GL_NO_ERROR);
    assert(!cm_swap(ctx) && !cm_device_present(dev));
    for (unsigned y = 0; y < S; y++) for (unsigned x = 0; x < S; x++) {
        const uint8_t *p = block + 4 * (y * S + x);
        uint32_t at = (479u - (8u + y)) * 640u * cpp + (8u + x) * cpp, v = 0;
        memcpy(&v, chip->vram + at, cpp);
        uint32_t want = bits == 16 ? (uint32_t)(((p[0] & 0xf8) << 8) | ((p[1] & 0xfc) << 3) | (p[2] >> 3))
                                   : (uint32_t)(0xff000000u | ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2]);
        if (bits == 32) v |= 0xff000000u;
        if (v != want) fprintf(stderr, "%s: DrawPixels x=%u y=%u scanout %08x want %08x\n", name, x, y, v, want);
        assert(v == want);
    }
    uint8_t back[S * S * 4];
    /* Read the tiled back attachment through its own Glide lock/pitch. */
    glReadBuffer(GL_BACK);
    glReadPixels(8, 8, S, S, GL_RGBA, GL_UNSIGNED_BYTE, back);
    /* tdfx_span.c READ_RGBA expands RGB565 as v * 255 / 31 (63 for green). */
    for (unsigned i = 0; i < S * S; i++)
        for (unsigned k = 0; k < 3; k++) {
            unsigned max = k == 1 ? 63u : 31u, shift = k == 1 ? 2u : 3u;
            unsigned want = bits == 16 ? (block[4 * i + k] >> shift) * 255u / max : block[4 * i + k];
            if (back[4 * i + k] != want) fprintf(stderr, "pixel %u channel %u: read %u want %u\n", i, k, back[4 * i + k], want);
            assert(back[4 * i + k] == want);
        }
    struct cm_cost cost;
    cm_get_cost(ctx, &cost);
    assert(cost.software_spans >= 1);
    /* fx-mesatdfx decision 5: a locked pixel access moves only the locked
     * buffer. DrawPixels and ReadPixels name the back buffer, so the front
     * and depth planes must not cross the kernel boundary (the whole-device
     * copy moved all three on every lock). */
    fprintf(stderr, "%s: pixel access moved back %llu, front %llu, depth %llu bytes\n", name,
            (unsigned long long)(moved_back - back_before), (unsigned long long)(moved_front - front_before),
            (unsigned long long)(moved_depth - depth_before));
    assert(moved_back > back_before);
    assert(moved_front == front_before && moved_depth == depth_before);
    /* The read and draw selections are independent. Distinct attachments
     * also detect using the linear-front pitch for a tiled-back pointer. */
    uint8_t red[4*3*4], green[sizeof(red)], pixels[sizeof(red)];
    for (unsigned i = 0; i < sizeof(red); i += 4) {
        memcpy(red+i, (uint8_t[]){255,0,0,255}, 4);
        memcpy(green+i, (uint8_t[]){0,255,0,255}, 4);
    }
    glDrawBuffer(GL_FRONT); glRasterPos2i(9,11);
    glDrawPixels(4,3,GL_RGBA,GL_UNSIGNED_BYTE,green);
    glDrawBuffer(GL_BACK); glRasterPos2i(9,11);
    glDrawPixels(4,3,GL_RGBA,GL_UNSIGNED_BYTE,red);
    glReadBuffer(GL_FRONT); glReadPixels(9,11,4,3,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    assert(!memcmp(pixels,green,sizeof(pixels)));
    glDrawBuffer(GL_FRONT); /* must not change the read attachment */
    glReadBuffer(GL_BACK); glReadPixels(9,11,4,3,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    assert(!memcmp(pixels,red,sizeof(pixels)));
    glDrawBuffer(GL_BACK); glReadPixels(9,11,4,3,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    assert(!memcmp(pixels,red,sizeof(pixels)) && glGetError()==GL_NO_ERROR);
    glReadBuffer(GL_FRONT); glDrawBuffer(GL_FRONT); glDrawBuffer(GL_BACK);
    glReadPixels(9,11,4,3,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    assert(!memcmp(pixels,green,sizeof(pixels)) && glGetError()==GL_NO_ERROR);
    struct tdfx_mesa_stats st;
    glDeleteTextures(2, textures);
    cm_destroy(ctx);
    cm_device_close(dev);
    assert(!service->drm);
    free(service);
    (void)st;
    printf("%s: complete Mesa tdfx + Glide3x h5: Q3 blend/depth/%u-unit MODULATE textures, 10 GPU frames, swap and "
           "PRESENT blits, DrawPixels/ReadPixels through the LFB view and tiled buffers PASS\n", name, units);
#ifdef TDFX_MESA_SLI
    sli_check_fixture(&c);
#endif
    chip_free(chip);
}
static uint32_t texture_base(uint32_t address)
{
    return (address & 0x01fffff0u) | ((address >> 24) & 2u);
}
static void upstream_texture_verifier(void)
{
    struct tdfx_mesa_config c;
    assert(!tdfx_mesa_layout(9, 640, 480, 32, 24, heap_first, 0x2000000u, &c));
    struct tdfx_mesa_host h = {.alloc = allocate, .free = deallocate, .submit = capture, .idle = nop_idle};
    const uint32_t tri[] = {3u | (3u << 6) | (4u << 10), 0, 0, 0, 0x41200000u, 0, 0, 0x41200000u, 0x41200000u, 0};
    for (unsigned format = 0; format < 4; format++) {
        struct tdfx_mesa *m = tdfx_mesa_create(&h, &c); assert(m);
        uint32_t prefix = (256u * 256u + 128u * 128u) / (format < 2 ? 2u : 1u);
        uint32_t s[14] = {PK4(2, 0xc0, 0xb), (1u << 31) | (format << 8), (2u << 2) | (2u << 8),
                          texture_base(c.texture - prefix)};
        memcpy(s + 4, tri, sizeof(tri));
        assert(!run(m, s, 14));
        unsigned before = verifier_submits;
        uint32_t payload = 64u * 64u / (format < 2 ? 2u : 1u);
        s[3] = texture_base(c.texture + c.texture_bytes + 64u - prefix - payload);
        assert(run(m, s, 14) == -22 && verifier_submits == before);
        assert(!run(m, tri, 10)); /* failed update preserved the admitted texture */
        tdfx_mesa_destroy(m);
    }
    /* A split 64/16/... chain uses the original parity offset tables. */
    struct tdfx_mesa *m = tdfx_mesa_create(&h, &c); assert(m);
    uint32_t s[18] = {PK4(2, 0xc0, 0xb), 10u << 8, (2u << 2) | (2u << 8) | (1u << 19),
                      texture_base(c.texture - 256u * 256u * 2u)};
    memcpy(s + 4, tri, sizeof(tri));
    assert(!run(m, s, 14));
    tdfx_mesa_destroy(m);
    /* Multibase chooses texBaseAddr2 for the 64 LOD, with the same 256
     * anchor Glide grTexMultibaseAddress uses for each independent base. */
    m = tdfx_mesa_create(&h, &c); assert(m);
    s[0] = PK4(2, 0xc0, 3); s[1] = 10u << 8;
    s[2] = (2u << 2) | (2u << 8) | (1u << 24);
    s[3] = PK4(2, 0xc5, 1); s[4] = texture_base(c.texture - (256u*256u + 128u*128u)*2u);
    memcpy(s + 5, tri, sizeof(tri));
    assert(!run(m, s, 15));
    unsigned before = verifier_submits;
    s[4] = 0;
    assert(run(m, s, 15) == -22 && verifier_submits == before);
    tdfx_mesa_destroy(m);
    /* TBIG still anchors texBaseAddr at 256: larger levels have negative
     * upstream offsets, rather than a newly invented 2048 base. */
    m = tdfx_mesa_create(&h, &c); assert(m);
    s[0] = PK4(2, 0xc0, 0xb); s[1] = 15u << 8; s[2] = 1u << 30;
    s[3] = texture_base(c.texture + (512u*512u + 1024u*1024u + 2048u*2048u)*4u);
    memcpy(s + 4, tri, sizeof(tri));
    assert(!run(m, s, 14));
    s[3] = texture_base(c.texture);
    assert(run(m, s, 14) == -22);
    tdfx_mesa_destroy(m);
    /* A tiled 64x64 RGB565 level: Glide places it at X=256 pixels,
     * Y=128 relative to the 256 anchor. At eight tiles per row its
     * first tile is 36 pages after texBaseAddr; its second row is eight
     * pages later. The same bytes must remain inside the texture extent. */
    m = tdfx_mesa_create(&h, &c); assert(m);
    s[0] = PK4(2, 0xc0, 0xb); s[1] = 10u << 8; s[2] = (2u << 2) | (2u << 8);
    s[3] = texture_base(c.texture - 36u * 4096u) | 1u | (8u << 25);
    memcpy(s + 4, tri, sizeof(tri));
    assert(!run(m, s, 14));
    before = verifier_submits;
    s[3] = texture_base(c.texture + c.texture_bytes - 36u * 4096u) | 1u | (8u << 25);
    assert(run(m, s, 14) == -22 && verifier_submits == before);
    tdfx_mesa_destroy(m);
    puts("Verifier: original Glide FXT1/DXT1/3/5, split, multibase and TBIG layouts with atomic hostile refusal PASS");
}
#ifdef TDFX_MESA_SLI
#include "tdfx_sli_owner.inc"
#include "tdfx_fsaa_owner.inc"
#endif
int main(void)
{
    setbuf(stdout, NULL);
    linux_module();
    layouts();
    transport();
    verifier();
    banshee_verifier();
    upstream_texture_verifier();
#ifdef TDFX_MESA_SLI
    fsaa_tests();
    const char *bad_jitter[] = {"8", "-8.0625", "nan", "inf", "-inf", "1e100"};
    for (unsigned i = 0; i < sizeof bad_jitter/sizeof bad_jitter[0]; i++) {
        int child = fork(); assert(child >= 0);
        if (!child) {
            sli_test_chips = 1; reject_jitter = 1;
            assert(!setenv("FX_GLIDE_AA_SAMPLE", "2", 1));
            assert(!setenv("FX_GLIDE_AA2_OFFSET_X0", bad_jitter[i], 1));
            session(9, 32, "invalid jitter"); exit(0);
        }
        int status = 0; assert(waitpid(child, &status, 0) == child && !status);
    }
    sli_raw_tests();
    for (unsigned chips = 2; chips <= 4; chips += 2) for (unsigned bits = 16; bits <= 32; bits += 16) {
        int child = fork(); assert(child >= 0);
        if (!child) { sli_test_chips = chips; session(9, bits, "VSA-100 SLI"); exit(0); }
        int status = 0; assert(waitpid(child, &status, 0) == child && status == 0);
    }
    for (unsigned chips = 1; chips <= 4; chips *= 2) for (unsigned samples = 2; samples <= 2*chips; samples *= 2)
        for (unsigned bits = 16; bits <= 32; bits += 16)
        for (unsigned old = 0; old < (chips > 1 && samples == 2 ? 2u : 1u); old++) {
            int child = fork(); assert(child >= 0);
            if (!child) {
                char text[16]; snprintf(text,sizeof text,"%u",samples); assert(!setenv("FX_GLIDE_AA_SAMPLE",text,1));
                sli_jitter_environment();
                assert(!setenv("FX_GLIDE_FORCE_OLD_AA", old ? "1" : "0", 1));
                sli_test_chips = chips; session(9,bits,"VSA-100 FSAA"); exit(0);
            }
            int status = 0; assert(waitpid(child,&status,0) == child && status == 0);
        }
    return 0;
#endif
    /* Glide keeps one board per process (_GlideRoot, hwcInit's hInfo), as
     * a DRI1 client had one screen: each chip runs in its own process. */
    static const struct { uint16_t device; unsigned bits; const char *name; } chips[] = {
        {5, 16, "Voodoo3"}, {9, 32, "VSA-100"}, {9, 16, "VSA-100 16-bit"}, {3, 16, "Banshee"},
        /* fx-tdfxall: the DDX's Voodoo4 identity 0007, through Glide's
         * Napalm path (gpci.c detection and Mesa's PCI_CHIP_VOODOO4 hunks) */
        {7, 32, "VSA-100 0007"}, {7, 16, "VSA-100 0007 16-bit"},
        /* fx-tdfxold: the DDX's PCI_CHIP_VELOCITY 0004, Glide's two-TMU
         * SST_DEVICE_ID_H4 (gpci.c detection and Mesa PCI_CHIP_VELOCITY hunks) */
        {4, 16, "Velocity 0004"}};
    for (unsigned i = 0; i < sizeof(chips) / sizeof(*chips); i++) {
        int child = fork();
        assert(child >= 0);
        if (!child) { session(chips[i].device, chips[i].bits, chips[i].name); exit(0); }
        int status = 0;
        assert(waitpid(child, &status, 0) == child && status == 0); /* exited with 0 */
    }
    return 0;
}
