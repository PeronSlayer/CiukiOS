/* fx-gpuhist round 18: the ViRGE 3D owner's partition, pins and providers (s3v_3d_owner.c) driven the way the
 * DRI1 owner drives them: pin, verify the copied stream on exactly that pin, unpin; revoke on every path. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/abi.h>
#include "s3v_3d_owner.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; if (failures > 20) exit(1); } } while (0)
#define HDR_STATE ((0xb4d4u << 14) | 12u)
#define HDR_TRI ((0xb53cu << 14) | 17u)
#define HDR_TEXTRI ((0xb504u << 14) | 31u)
#define CMD(op, zmode, extra) (0x80000007u | ((op) << 27) | ((zmode) << 24) | (extra))

static struct gpuhist_dri_physical physical(void)
{
    return (struct gpuhist_dri_physical){.generation = 7, .registers = 0xe1000000u, .register_bytes = 0x10000,
        .framebuffer = 0xe0000000u, .framebuffer_bytes = 0x400000u, .visible_bytes = 640 * 480 * 2,
        .width = 640, .height = 480, .pitch = 1280, .bpp = 16, .device = 0x5631};
}

static unsigned stream(uint32_t *w, const struct gpuhist_s3v_3d *s, uint32_t dest, uint32_t cmd, uint32_t tex_base, unsigned textured)
{
    unsigned n = 0;
    w[n++] = HDR_STATE;
    w[n++] = s->layout.depth; w[n++] = dest; w[n++] = 639; w[n++] = 479;
    w[n++] = (1280u << 16) | (textured ? 128u : 0u); w[n++] = 1280; w[n++] = tex_base; w[n++] = 0; w[n++] = 0; w[n++] = 0; w[n++] = 0;
    w[n++] = cmd;
    if (textured) { w[n++] = HDR_TEXTRI; for (unsigned i = 0; i < 14; ++i) w[n++] = i; }
    else w[n++] = HDR_TRI;
    uint32_t r[17] = {0};
    r[9] = 0; r[10] = 100u << 20; r[11] = 0; r[12] = 100u << 20; r[13] = 0; r[14] = 140u << 20; r[15] = 50; r[16] = (3u << 16) | 2u;
    memcpy(w + n, r, sizeof r);
    return n + 17;
}

/* round 21: the 16-word 2D Rectangle Fill packet of the client's hardware clear (s3v_verify.c; DB019-B 15.4.4.2) */
static unsigned fillpkt(uint32_t *w, uint32_t dest, unsigned width, unsigned height, uint32_t colour)
{
    uint32_t p[16] = {(0xa4d4u << 14) | 15u, 0, dest, (0u << 16) | (width - 1), (0u << 16) | (height - 1), (1280u << 16) | 1280u,
        ~0u, ~0u, 0, colour, 0, 0, 0x16000122u | 5u | (0xF0u << 17), ((width - 1) << 16) | height, 0, 0};
    memcpy(w, p, sizeof p);
    return 16;
}

static int unmapped, unmap_error, unmap_removes;
static struct gpuhist_s3v_3d *current_session;
static int unmap(void *ctx, unsigned owner)
{
    ++unmapped;
    if (unmap_error) return unmap_error;
    if (unmap_removes) while (!gpuhist_s3v_3d_alias_remove(current_session, owner)) {}
    return 0;
}

int main(void)
{
    struct gpuhist_s3v_3d s;
    struct gpuhist_dri_physical p = physical();
    memset(&s, 0, sizeof s);
    current_session = &s;
    /* planning */
    CHECK(!gpuhist_s3v_3d_plan(&s, &p, 0));
    CHECK(s.planned && s.layout.texture_bytes == 640u * 1024 && s.buffer_bytes == 614400u && s.generation == 7);
    CHECK(gpuhist_s3v_3d_plan(&s, &p, 0) == -EINVAL);                        /* a live session is not replanned */
    CHECK(!gpuhist_s3v_3d_release(&s) && !s.planned);
    struct gpuhist_dri_physical bad = p;
    bad.device = 0x8a01; CHECK(gpuhist_s3v_3d_plan(&s, &bad, 0) == -ENODEV);
    bad = p; bad.bpp = 32; CHECK(gpuhist_s3v_3d_plan(&s, &bad, 0) == -EINVAL);
    bad = p; bad.width = 1024; bad.height = 768; bad.pitch = 2048; bad.visible_bytes = 1572864;
    CHECK(gpuhist_s3v_3d_plan(&s, &bad, 0) == -28);                          /* three 1.5 MiB buffers do not fit 4 MiB */
    bad = p; bad.generation = 0; CHECK(gpuhist_s3v_3d_plan(&s, &bad, 0) == -EINVAL);
    bad = p; bad.visible_bytes = 1000; CHECK(gpuhist_s3v_3d_plan(&s, &bad, 0) == -EINVAL);
    CHECK(!s.planned);
    CHECK(!gpuhist_s3v_3d_plan(&s, &p, 0));
    struct dri1_dma_platform hw;
    memset(&hw, 0, sizeof hw);
    gpuhist_s3v_3d_providers(&s, &hw);
    CHECK(hw.ctx == &s && hw.verify && hw.revoke && hw.pin_resources && hw.unpin_resources && !hw.live && !hw.idle);

    uint32_t w[128];
    void *pin = NULL;
    unsigned n = stream(w, &s, s.layout.back, CMD(0, 0, 0), 0, 0);
    /* pin the back buffer, verify, unpin */
    CHECK(!hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &pin) && pin);
    CHECK(!hw.verify(&s, 9, 7, w, n, NULL, 0));
    void *other = NULL;
    CHECK(hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &other) == -EBUSY && !other);   /* one transaction at a time */
    CHECK(hw.verify(&s, 8, 7, w, n, NULL, 0) == -EACCES);                           /* another owner */
    CHECK(hw.verify(&s, 9, 6, w, n, NULL, 0) == -EACCES);                           /* another generation */
    CHECK(!hw.unpin_resources(&s, pin) && hw.unpin_resources(&s, pin) == -EINVAL);   /* once */
    CHECK(hw.verify(&s, 9, 7, w, n, NULL, 0) == -EACCES);                           /* nothing pinned */
    /* front buffer */
    n = stream(w, &s, 0, CMD(0, 0, 0), 0, 0);
    CHECK(!hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &pin) && !hw.verify(&s, 9, 7, w, n, NULL, 0) && !hw.unpin_resources(&s, pin));
    /* the destination can only be one of the two surfaces the owner pins */
    for (uint32_t dest = 8; dest < 0x400000u; dest += 0x10008u) {
        if (dest == s.layout.back) continue;
        n = stream(w, &s, dest, CMD(0, 0, 0), 0, 0);
        pin = NULL;
        CHECK(hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &pin) == -EINVAL && pin);   /* pin retained on failure */
        CHECK(!hw.unpin_resources(&s, pin));
    }
    /* depth and texturing on the pinned partition */
    uint32_t cmd = CMD(2, 0, (6u << 8) | (2u << 5) | (4u << 12) | (6u << 20));
    n = stream(w, &s, s.layout.back, cmd, s.layout.texture + 0x1000, 1);
    CHECK(!hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &pin) && !hw.verify(&s, 9, 7, w, n, NULL, 0) && !hw.unpin_resources(&s, pin));
    w[7] = s.layout.texture + s.layout.texture_bytes;                               /* beyond the heap */
    CHECK(!hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &pin) && hw.verify(&s, 9, 7, w, n, NULL, 0) == -EINVAL && !hw.unpin_resources(&s, pin));
    n = stream(w, &s, s.layout.back, CMD(0, 0, 0), 0, 0);
    w[1] = s.layout.back;                                                           /* z_base inside the colour surface */
    CHECK(!hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &pin) && hw.verify(&s, 9, 7, w, n, NULL, 0) == -EINVAL && !hw.unpin_resources(&s, pin));
    CHECK(s.rejected == 2 && s.verified == 3);
    /* refusals of the pin itself */
    n = stream(w, &s, s.layout.back, CMD(0, 0, 0), 0, 0);
    CHECK(hw.pin_resources(&s, 0, 7, w, n, NULL, 0, &pin) == -EACCES && pin && !hw.unpin_resources(&s, pin));       /* no owner */
    CHECK(hw.pin_resources(&s, 9, 6, w, n, NULL, 0, &pin) == -EACCES && pin && !hw.unpin_resources(&s, pin));       /* stale generation */
    CHECK(hw.pin_resources(&s, 9, 7, w, 12, NULL, 0, &pin) == -EINVAL && pin && !hw.unpin_resources(&s, pin));      /* short */
    w[0] ^= 1;
    CHECK(hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &pin) == -EINVAL && pin && !hw.unpin_resources(&s, pin));       /* not a state block */
    CHECK(hw.pin_resources(&s, 9, 7, NULL, 0, NULL, 0, &pin) == -EINVAL && pin && !hw.unpin_resources(&s, pin));
    CHECK(hw.pin_resources(&s, 9, 7, w, n, NULL, 0, NULL) == -EINVAL);
    CHECK(hw.unpin_resources(&s, (void *)&hw) == -EINVAL);                           /* a foreign token */
    CHECK(s.pinned == s.unpinned && !s.current);
    /* a session with a pin outstanding cannot be released */
    n = stream(w, &s, s.layout.back, CMD(0, 0, 0), 0, 0);
    CHECK(!hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &pin) && gpuhist_s3v_3d_release(&s) == -EBUSY);
    CHECK(!hw.unpin_resources(&s, pin));

    /* round 19 (decision 1): a windowed client. The boxes are the desktop's; the pin carries them into the verifier */
    {
        static const int32_t boxes[2][4] = {{100, 50, 300, 250}, {300, 50, 420, 150}};
        uint32_t corner = 60u * 1280u + 110u * 2u;
        uint32_t line[16 + 13];
        n = stream(w, &s, corner, CMD(0, 3, 0), 0, 0);
        w[1] = s.layout.depth; w[3] = 80; w[4] = 80;                     /* window-relative clip 0..80 */
        pin = NULL;
        CHECK(hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &pin) == -EINVAL && pin &&
              !hw.unpin_resources(&s, pin));                              /* fullscreen: DEST_BASE is no surface */
        CHECK(gpuhist_s3v_3d_set_window(&s, boxes, 2) == 0 && s.clip.active && s.clip.count == 2);
        CHECK(!hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &pin) && !hw.verify(&s, 9, 7, w, n, NULL, 0));
        CHECK(gpuhist_s3v_3d_set_window(&s, boxes, 1) == -EBUSY && s.clip.count == 2);   /* the verifier reads them */
        gpuhist_s3v_3d_set_fullscreen(&s); CHECK(s.clip.active);                          /* nor changed under a pin */
        CHECK(!hw.unpin_resources(&s, pin));
        w[3] = 200;                                                                       /* [110,311) leaves box 0 */
        CHECK(!hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &pin) && hw.verify(&s, 9, 7, w, n, NULL, 0) == -EINVAL &&
              !hw.unpin_resources(&s, pin));
        /* the 3D-line state header (0xb0d4, Mesa's s3vStartPrimitive for a line) pins and verifies the same way */
        memset(line, 0, sizeof line);
        line[0] = (0xb0d4u << 14) | 12u;
        line[1] = s.layout.depth; line[2] = corner; line[3] = 80; line[4] = 80; line[5] = 1280u << 16; line[6] = 1280;
        line[12] = 0xc3000007u | (1u << 24) * 0;                                          /* Z off: the colour-only line command */
        line[13] = (0xb144u << 14) | 15u;
        line[13 + 11] = 80; line[13 + 13] = 80; line[13 + 14] = 80; line[13 + 15] = 81;
        line[7] = 0; line[8] = 0;
        CHECK(!hw.pin_resources(&s, 9, 7, line, 29, NULL, 0, &pin) && !hw.verify(&s, 9, 7, line, 29, NULL, 0) &&
              !hw.unpin_resources(&s, pin));
        /* the back buffer of a windowed client: its own clip, not the screen's */
        n = stream(w, &s, s.layout.back, CMD(0, 0, 0), 0, 0);
        w[3] = 99; w[4] = 49;
        CHECK(!hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &pin) && !hw.verify(&s, 9, 7, w, n, NULL, 0) && !hw.unpin_resources(&s, pin));
        w[3] = 700;                                                                       /* outside the plane */
        CHECK(!hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &pin) && hw.verify(&s, 9, 7, w, n, NULL, 0) == -EINVAL && !hw.unpin_resources(&s, pin));
        /* a destination past the visible rows and not the back buffer is no surface */
        n = stream(w, &s, 480u * 1280u + 16, CMD(0, 0, 0), 0, 0);
        pin = NULL;
        CHECK(hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &pin) == -EINVAL && pin && !hw.unpin_resources(&s, pin));
        /* a box off the screen leaves the previous ones; nothing visible refuses every screen write */
        static const int32_t off[1][4] = {{600, 400, 700, 500}};
        CHECK(gpuhist_s3v_3d_set_window(&s, off, 1) == -EINVAL && s.clip.count == 2);
        CHECK(!gpuhist_s3v_3d_set_window(&s, NULL, 0) && s.clip.active && !s.clip.count);
        n = stream(w, &s, corner, CMD(0, 0, 0), 0, 0); w[3] = 80; w[4] = 80;
        CHECK(!hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &pin) && hw.verify(&s, 9, 7, w, n, NULL, 0) == -EINVAL && !hw.unpin_resources(&s, pin));
        gpuhist_s3v_3d_set_fullscreen(&s);
        CHECK(!s.clip.active && gpuhist_s3v_3d_set_window(NULL, boxes, 2) == -EINVAL);
        n = stream(w, &s, 0, CMD(0, 0, 0), 0, 0);
        CHECK(!hw.pin_resources(&s, 9, 7, w, n, NULL, 0, &pin) && !hw.verify(&s, 9, 7, w, n, NULL, 0) && !hw.unpin_resources(&s, pin));
        /* round 21 (lead decision 4): the client's hardware clears. A stream of fills alone names its surface by the first colour
         * fill's DEST_BASE (the depth plane's fill names none); fills ahead of a state block leave the surface to that block */
        {
            uint32_t f[96];
            unsigned m = fillpkt(f, s.layout.back, 640, 480, 0x7c00u);
            m += fillpkt(f + m, s.layout.depth, 640, 480, 0xffffu);
            CHECK(!hw.pin_resources(&s, 9, 7, f, m, NULL, 0, &pin) && !hw.verify(&s, 9, 7, f, m, NULL, 0) && !hw.unpin_resources(&s, pin));
            m = fillpkt(f, s.layout.depth, 640, 480, 0xffffu);                    /* a depth clear alone: the leased screen is the surface */
            CHECK(!hw.pin_resources(&s, 9, 7, f, m, NULL, 0, &pin) && !hw.verify(&s, 9, 7, f, m, NULL, 0) && !hw.unpin_resources(&s, pin));
            m = fillpkt(f, 0, 640, 480, 0x03e0u);                                 /* a single-buffered clear of the screen plane */
            CHECK(!hw.pin_resources(&s, 9, 7, f, m, NULL, 0, &pin) && !hw.verify(&s, 9, 7, f, m, NULL, 0) && !hw.unpin_resources(&s, pin));
            m = fillpkt(f, s.layout.back, 640, 480, 0x7c00u);                      /* the clear, then a primitive on the same plane */
            n = stream(w, &s, s.layout.back, CMD(0, 0, 0), 0, 0);
            memcpy(f + m, w, n * sizeof(uint32_t)); m += n;
            CHECK(!hw.pin_resources(&s, 9, 7, f, m, NULL, 0, &pin) && !hw.verify(&s, 9, 7, f, m, NULL, 0) && !hw.unpin_resources(&s, pin));
            m = fillpkt(f, s.layout.texture, 640, 480, 0);                         /* the texture heap is nobody's surface */
            pin = NULL;
            CHECK(hw.pin_resources(&s, 9, 7, f, m, NULL, 0, &pin) == -EINVAL && pin && !hw.unpin_resources(&s, pin));
            (void)fillpkt(f, s.layout.back, 640, 480, 0x7c00u);                    /* a packet cut short */
            pin = NULL;
            CHECK(hw.pin_resources(&s, 9, 7, f, 15, NULL, 0, &pin) == -EINVAL && pin && !hw.unpin_resources(&s, pin));
        }
    }

    /* aliases: the ledger, revoke with and without a teardown, after generation loss (the ledger is all it reads) */
    CHECK(!hw.revoke(&s, 9) && !hw.revoke(&s, 0));                                   /* nothing to remove */
    CHECK(!gpuhist_s3v_3d_alias_add(&s, 9) && !gpuhist_s3v_3d_alias_add(&s, 9) && !gpuhist_s3v_3d_alias_add(&s, 11));
    CHECK(gpuhist_s3v_3d_alias_add(&s, 0) == -EINVAL);
    CHECK(hw.revoke(&s, 9) == -EBUSY && gpuhist_s3v_3d_release(&s) == -EBUSY);       /* aliases and no way to remove them */
    s.aliases.unmap = unmap;
    unmap_error = -5; CHECK(hw.revoke(&s, 9) == -5);
    unmap_error = 3; CHECK(hw.revoke(&s, 9) == -EIO);
    unmap_error = 0; unmap_removes = 0; CHECK(hw.revoke(&s, 9) == -EBUSY);           /* teardown that removed nothing */
    unmap_removes = 1; unmapped = 0;
    CHECK(!hw.revoke(&s, 9) && unmapped == 1);                                       /* only owner 9 */
    CHECK(!gpuhist_s3v_3d_alias_remove(&s, 11) && gpuhist_s3v_3d_alias_remove(&s, 11) == -EINVAL);
    CHECK(!gpuhist_s3v_3d_alias_add(&s, 12) && !gpuhist_s3v_3d_alias_add(&s, 13));
    unmapped = 0; CHECK(!hw.revoke(&s, 0) && unmapped == 2);                          /* zero: every owner */
    for (unsigned i = 0; i < GPUHIST_DRI_ALIAS_OWNERS; ++i) CHECK(!gpuhist_s3v_3d_alias_add(&s, 20 + i));
    CHECK(gpuhist_s3v_3d_alias_add(&s, 40) == -EBUSY);
    CHECK(!hw.revoke(&s, 0));
    CHECK(!gpuhist_s3v_3d_release(&s) && !s.planned);
    CHECK(hw.verify(&s, 9, 7, w, n, NULL, 0) == -EACCES && gpuhist_s3v_3d_release(NULL) == -EINVAL);

    /* budget */
    size_t a = gpuhist_s3v_3d_budget(16, 65536, 616, 1024);
    CHECK(a > 16 * 65536u && a < 4u * 1024 * 1024);
    CHECK(!gpuhist_s3v_3d_budget(0, 65536, 616, 1024) && !gpuhist_s3v_3d_budget(257, 65536, 616, 1024) &&
          !gpuhist_s3v_3d_budget(16, 8192, 616, 1024) && !gpuhist_s3v_3d_budget(16, 65536, 0, 1024) &&
          !gpuhist_s3v_3d_budget(16, 65536, 616, 0));
    CHECK(gpuhist_s3v_3d_budget(32, 65536, 616, 1024) > a && gpuhist_s3v_3d_budget(16, 4096, 616, 1024) < a);
    puts(failures ? "FAIL" : "gpuhist_s3v_3d_owner_test PASS");
    return failures != 0;
}
