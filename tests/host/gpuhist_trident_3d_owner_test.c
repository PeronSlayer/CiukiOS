/* fx-gpuhist round 18: the Trident 3D owner (trident_3d_owner.c): partition, kernel binding, providers, budget. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/abi.h>
#include "trident_3d_owner.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; if (failures > 20) exit(1); } } while (0)

static struct gpuhist_dri_physical physical(unsigned bpp)
{
    unsigned cpp = bpp / 8;
    return (struct gpuhist_dri_physical){.generation = 7, .registers = 0xe1000000u, .register_bytes = 0x20000,
        .framebuffer = 0xe0000000u, .framebuffer_bytes = 0x800000u, .visible_bytes = 640 * cpp * 480,
        .width = 640, .height = 480, .pitch = 640 * cpp, .bpp = bpp, .device = 0x8500};
}
static unsigned unmapped; static struct gpuhist_trident_3d *cur;
static int unmap(void *ctx, unsigned owner) { ++unmapped; while (!gpuhist_trident_3d_alias_remove(cur, owner)) {} return 0; }

int main(void)
{
    struct gpuhist_trident_3d s;
    struct gpuhist_dri_physical p = physical(16);
    memset(&s, 0, sizeof s);
    cur = &s;
    CHECK(!gpuhist_trident_3d_plan(&s, &p) && s.planned && s.generation == 7);
    CHECK(s.layout.buffer_bytes == 614400u && s.layout.depth == 0x800000u - 4096 - 614400u &&
          s.layout.back == s.layout.depth - 614400u && s.layout.pitch == 1280 && s.layout.cpp == 2);
    CHECK(gpuhist_trident_3d_plan(&s, &p) == -EINVAL);
    CHECK(!gpuhist_trident_3d_release(&s));
    struct gpuhist_dri_physical bad = p;
    /* fx-tridentxp round 3: one owner for every Trident 3D chip; the XP engine is admitted, XP4/XP5 are not */
    /* round 5: the XP texture unit is admitted, so the XP gets the texture heap too */
    bad.device = 0x9910; CHECK(!gpuhist_trident_3d_plan(&s, &bad) && s.xp && s.xp_shift == 13 && s.layout.texture_bytes);
    CHECK(!gpuhist_trident_3d_release(&s));
    bad.device = 0x2100; CHECK(gpuhist_trident_3d_plan(&s, &bad) == -EOPNOTSUPP);
    bad = p; bad.bpp = 24; CHECK(gpuhist_trident_3d_plan(&s, &bad) == -EINVAL);
    bad = p; bad.generation = 0; CHECK(gpuhist_trident_3d_plan(&s, &bad) == -EINVAL);
    bad = p; bad.pitch = 1281; CHECK(gpuhist_trident_3d_plan(&s, &bad) == -EINVAL);
    bad = p; bad.framebuffer_bytes = 0x100000u; CHECK(gpuhist_trident_3d_plan(&s, &bad) == -28);   /* 3 x 600 KiB > 1 MiB */
    CHECK(!s.planned);
    memset(&s, 0, sizeof s);
    struct gpuhist_dri_physical p32 = physical(32);
    CHECK(!gpuhist_trident_3d_plan(&s, &p32));
    CHECK(s.layout.cpp == 4 && s.layout.pitch == 2560 && s.layout.buffer_bytes == 1228800u);
    CHECK(!gpuhist_trident_3d_release(&s));
    bad = p; bad.width = 1024; bad.height = 768; bad.pitch = 2048; bad.visible_bytes = 1572864; bad.framebuffer_bytes = 0x400000u;
    CHECK(gpuhist_trident_3d_plan(&s, &bad) == -28);                                       /* 3 x 1.5 MiB + page > 4 MiB */
    CHECK(!gpuhist_trident_3d_plan(&s, &p));

    /* the kernel binding of a submission */
    struct gpuhist_trident_binding b;
    CHECK(!gpuhist_trident_3d_binding(&s, 9, 7, true, &b));
    CHECK(b.owner == 9 && b.generation == 7 && b.device == 0x8500 && b.width == 640 && b.height == 480 &&
          b.framebuffer_bytes == 0x800000u && b.x1 == 0 && b.y1 == 0 && b.x2 == 640 && b.y2 == 480);
    CHECK(b.colour.owner == 9 && b.colour.generation == 7 && b.colour.offset == s.layout.back &&
          b.colour.bytes == 614400u && b.colour.pitch == 1280 && b.colour.cpp == 2);
    CHECK(b.depth.owner == 9 && b.depth.offset == s.layout.depth && b.depth.bytes == 614400u && b.depth.pitch == 1280);
    CHECK(!gpuhist_trident_3d_binding(&s, 9, 7, false, &b) && b.colour.offset == 0 && b.colour.bytes == 1280u * 480);
    CHECK(gpuhist_trident_3d_binding(&s, 9, 6, true, &b) == -EACCES && gpuhist_trident_3d_binding(&s, 0, 7, true, &b) == -EINVAL &&
          gpuhist_trident_3d_binding(&s, 9, 0, true, &b) == -EINVAL && gpuhist_trident_3d_binding(&s, 9, 7, true, NULL) == -EINVAL &&
          gpuhist_trident_3d_binding(NULL, 9, 7, true, &b) == -EINVAL);

    /* round 19 (decision 1): the window's boxes ride into every binding built afterwards */
    {
        static const int32_t boxes[2][4] = {{100, 50, 300, 250}, {300, 50, 420, 150}}, off[1][4] = {{600, 400, 700, 500}};
        CHECK(!b.clip.active);
        CHECK(!gpuhist_trident_3d_set_window(&s, boxes, 2));
        CHECK(!gpuhist_trident_3d_binding(&s, 9, 7, false, &b) && b.clip.active && b.clip.count == 2 &&
              b.clip.box[1].x2 == 420 && b.colour.offset == 0);
        CHECK(!gpuhist_trident_3d_binding(&s, 9, 7, true, &b) && b.clip.active && b.colour.offset == s.layout.back);
        CHECK(gpuhist_trident_3d_set_window(&s, off, 1) == -EINVAL && s.clip.count == 2);      /* the previous boxes stay */
        CHECK(!gpuhist_trident_3d_set_window(&s, NULL, 0) && s.clip.active && !s.clip.count);
        gpuhist_trident_3d_set_fullscreen(&s);
        CHECK(!s.clip.active && !gpuhist_trident_3d_binding(&s, 9, 7, false, &b) && !b.clip.active);
        CHECK(gpuhist_trident_3d_set_window(NULL, boxes, 2) == -EINVAL);
        void *pinned = NULL;
        struct dri1_dma_platform pin_hw;
        memset(&pin_hw, 0, sizeof pin_hw);
        gpuhist_trident_3d_providers(&s, &pin_hw);
        CHECK(!pin_hw.pin_resources(&s, 9, 7, NULL, 0, NULL, 0, &pinned));
        CHECK(gpuhist_trident_3d_set_window(&s, boxes, 2) == -EBUSY);                          /* a pin reads them */
        CHECK(!pin_hw.unpin_resources(&s, pinned) && !gpuhist_trident_3d_set_window(&s, boxes, 2));
        gpuhist_trident_3d_set_fullscreen(&s);
    }

    struct dri1_dma_platform hw;
    memset(&hw, 0, sizeof hw);
    gpuhist_trident_3d_providers(&s, &hw);
    CHECK(hw.ctx == &s && hw.verify && hw.revoke && hw.pin_resources && hw.unpin_resources && !hw.live && !hw.idle);
    void *pin = NULL, *p2 = NULL, *p3 = NULL;
    CHECK(!hw.pin_resources(&s, 9, 7, NULL, 0, NULL, 0, &pin) && pin && !hw.pin_resources(&s, 9, 7, NULL, 0, NULL, 0, &p2));
    CHECK(hw.pin_resources(&s, 9, 7, NULL, 0, NULL, 0, &p3) == -EBUSY && !p3);
    CHECK(gpuhist_trident_3d_release(&s) == -EBUSY);
    CHECK(!hw.unpin_resources(&s, pin) && hw.unpin_resources(&s, pin) == -EINVAL && !hw.unpin_resources(&s, p2));
    CHECK(hw.pin_resources(&s, 0, 7, NULL, 0, NULL, 0, &pin) == -EACCES && pin && !hw.unpin_resources(&s, pin));
    CHECK(hw.pin_resources(&s, 9, 6, NULL, 0, NULL, 0, &pin) == -EACCES && pin && !hw.unpin_resources(&s, pin));
    CHECK(hw.pin_resources(&s, 9, 7, NULL, 0, NULL, 0, NULL) == -EINVAL && hw.unpin_resources(&s, (void *)&hw) == -EINVAL);
    /* round 3: the provider is the full grammar over the core's copy (a null or empty copy is refused) */
    CHECK(hw.verify(&s, 9, 7, NULL, 0, NULL, 0) == -EINVAL);
    {
        const uint32_t two[2] = {0x21b8, 0};
        CHECK(hw.verify(&s, 9, 7, two, 2, NULL, 0) == -EINVAL && s.refused == 1);   /* not whole pairs */
        const uint32_t pair3[3] = {0x21b8, 0, 32};
        CHECK(hw.verify(&s, 9, 7, pair3, 3, NULL, 0) == -EINVAL && s.refused == 2);  /* an incomplete record */
        CHECK(hw.verify(&s, 9, 6, pair3, 3, NULL, 0) == -EACCES);                    /* another generation */
    }
    /* aliases */
    CHECK(!hw.revoke(&s, 9) && !gpuhist_trident_3d_alias_add(&s, 9) && hw.revoke(&s, 9) == -EBUSY &&
          gpuhist_trident_3d_release(&s) == -EBUSY);
    s.aliases.unmap = unmap;
    CHECK(!hw.revoke(&s, 0) && unmapped == 1 && s.revoked == 2);
    CHECK(!gpuhist_trident_3d_release(&s) && !s.planned);
    CHECK(gpuhist_trident_3d_binding(&s, 9, 7, true, &b) == -EINVAL);

    /* budget: the core's SAREA map, buffers + 1 DMA allocations, one staging copy per buffer */
    size_t a = gpuhist_trident_3d_budget(4, 4096);
    CHECK(a == 4096 + 56 + 0 || a > 4 * 4096);
    CHECK(!gpuhist_trident_3d_budget(0, 4096) && !gpuhist_trident_3d_budget(257, 4096) && !gpuhist_trident_3d_budget(4, 8192));
    CHECK(gpuhist_trident_3d_budget(8, 4096) > a && gpuhist_trident_3d_budget(4, 65536) > a);
    puts(failures ? "FAIL" : "gpuhist_trident_3d_owner_test PASS");
    return failures != 0;
}
