/* Independent pixel-coordinate oracle for the pinned rotated shadow copy.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xddx_objects.h"
#include "shadow.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct xddx port;
static unsigned live, calls, banks, fail_at, failure, begins, ends, begin_failure, end_failure;
static unsigned rows, pitch, bank, checks, cases;
static unsigned char *destination;
static void *allocate(void *ctx, unsigned long bytes)
{ (void)ctx; void *p = calloc(1, bytes); if (p) live++; return p; }
static void release(void *ctx, void *ptr, unsigned long bytes)
{ (void)ctx; (void)bytes; assert(ptr && live); live--; free(ptr); }
static const struct xddx_services services = {.alloc = allocate, .free = release};
static void block(int i, pointer a, pointer b, pointer c) { (void)i; (void)a; (void)b; (void)c; calls++; }
static Bool close_screen(int i, ScreenPtr screen) { assert(!i && !screen->shadow_private); return TRUE; }
static Bool begin(ScreenPtr screen) { assert(screen); begins++; return !begin_failure; }
static void end(ScreenPtr screen) { assert(screen); ends++; if (end_failure) port.fault = "test_end_failure"; }
static void *window(ScreenPtr screen, CARD32 row, CARD32 offset, int mode, CARD32 *size, void *closure)
{
    assert(row < rows && offset < pitch && !(offset & 3) && mode == SHADOW_WINDOW_WRITE && closure == destination);
    assert(port.alloc_owner == 7);
    banks++;
    void *result = destination + (size_t)row * pitch + offset;
    if (banks == fail_at && failure == 8) return result; /* omitted output size */
    *size = bank < pitch - offset ? bank : pitch - offset;
    if (banks == fail_at) {
        switch (failure) {
        case 0: return NULL;
        case 1: *size = 0; break;
        case 2: *size = 3; break;
        case 3: return (char *)result + 1;
        case 4: port.fault = "test_window_failure"; break;
        case 5: shadowRemove(screen, shadowGetBuf(screen)->pPixmap); break;
        case 6: xddx_free_all(); break;
        case 7: shadowUpdateRotatePacked(screen, shadowGetBuf(screen)); break;
        }
    }
    return result;
}
static void damage(PixmapPtr pixmap, BoxRec *boxes, unsigned count)
{
    for (unsigned i = 0; i < count; i++) {
        RegionRec r; REGION_INIT(NULL, &r, &boxes[i], 1);
        DamageDamageRegion(&pixmap->drawable, &r);
        REGION_UNINIT(NULL, &r);
        assert(!port.fault);
    }
}
static unsigned pixel(const unsigned char *bytes, unsigned stride, unsigned x, unsigned y, unsigned bpp)
{
    unsigned result = 0;
    for (unsigned i = 0; i < bpp; i++) {
        unsigned bit = x * bpp + i;
        result |= ((bytes[y * stride + bit / 8] >> (bit % 8)) & 1u) << i;
    }
    return result;
}
static void put(unsigned char *bytes, unsigned stride, unsigned x, unsigned y, unsigned bpp, unsigned value)
{
    for (unsigned i = 0; i < bpp; i++) {
        unsigned bit = x * bpp + i;
        unsigned char *p = bytes + y * stride + bit / 8;
        *p = (*p & ~(1u << (bit % 8))) | (((value >> i) & 1u) << (bit % 8));
    }
}
/* Reflect source coordinates, then rotate counterclockwise. No production
 * direction/stride/word algorithm or generated function is used here. */
static void position(int rotation, unsigned w, unsigned h, unsigned x, unsigned y, unsigned *dx, unsigned *dy)
{
    if (rotation & SHADOW_REFLECT_X) x = w - 1 - x;
    if (rotation & SHADOW_REFLECT_Y) y = h - 1 - y;
    switch (rotation & SHADOW_ROTATE_ALL) {
    case SHADOW_ROTATE_0: *dx = x; *dy = y; break;
    case SHADOW_ROTATE_90: *dx = y; *dy = w - 1 - x; break;
    case SHADOW_ROTATE_180: *dx = w - 1 - x; *dy = h - 1 - y; break;
    case SHADOW_ROTATE_270: *dx = h - 1 - y; *dy = x; break;
    default: abort();
    }
}
static void scenario(ScreenPtr screen, unsigned w, unsigned h, unsigned bpp, int rotation, unsigned chunk,
                     Bool partial, Bool extra_pitch)
{
    unsigned stride = ((w * bpp + 31) / 32) * 4 + (extra_pitch ? 8 : 0);
    Bool quarter = rotation & (SHADOW_ROTATE_90 | SHADOW_ROTATE_270);
    unsigned width = quarter ? h : w;
    rows = quarter ? w : h;
    pitch = ((width * bpp + 31) / 32) * 4 + 8;
    bank = chunk;
    unsigned char *source = malloc(stride * h); assert(source);
    memset(source, 0x97, stride * h);
    for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++) {
        /* Mix high bits into the low bit too: a linear low-bit pattern
         * would be a checkerboard invariant under several reflections. */
        unsigned value = 0x39ac5701u ^ (x * 0x57135u) ^ (y * 0x412397u);
        value ^= value >> 13; value *= 0x85ebca6bu; value ^= value >> 16;
        put(source, stride, x, y, bpp, value);
    }
    unsigned char *guarded = malloc(pitch * rows + 32); assert(guarded);
    memset(guarded, 0xa6, pitch * rows + 32); destination = guarded + 16;
    unsigned char *expected = malloc(pitch * rows); assert(expected); memset(expected, 0xa6, pitch * rows);
    unsigned char *rotated = calloc(1, pitch * rows); assert(rotated);
    for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++) {
        unsigned dx, dy; position(rotation, w, h, x, y, &dx, &dy);
        put(rotated, pitch, dx, dy, bpp, pixel(source, stride, x, y, bpp));
    }
    BoxRec boxes[2] = {{0, 0, w, h}, {0, 0, w, h}};
    unsigned count = 1;
    if (partial && w > 3 && h > 3) {
        boxes[0] = (BoxRec){1, 1, w / 2 + 1, h / 2 + 1};
        boxes[1] = (BoxRec){w - 2, h - 2, w, h}; count = 2;
    }
    for (unsigned i = 0; i < count; i++) {
        unsigned left = width, right = 0, top = rows, bottom = 0;
        for (unsigned y = boxes[i].y1; y < (unsigned)boxes[i].y2; y++)
            for (unsigned x = boxes[i].x1; x < (unsigned)boxes[i].x2; x++) {
                unsigned dx, dy; position(rotation, w, h, x, y, &dx, &dy);
                if (dx < left) left = dx;
                if (dx + 1 > right) right = dx + 1;
                if (dy < top) top = dy;
                if (dy + 1 > bottom) bottom = dy + 1;
            }
        unsigned first = left * bpp / 32 * 4, last = (right * bpp + 31) / 32 * 4;
        for (unsigned y = top; y < bottom; y++)
            memcpy(expected + y * pitch + first, rotated + y * pitch + first, last - first);
    }
    PixmapRec pixmap = {.drawable = {.type = DRAWABLE_PIXMAP, .pScreen = screen,
        .width = w, .height = h, .depth = bpp == 32 ? 24 : bpp, .bitsPerPixel = bpp},
        .devKind = stride, .devPrivate.ptr = source};
    assert(shadowAdd(screen, &pixmap, shadowUpdateRotatePackedWeak(), window, rotation, destination));
    assert(shadowGetBuf(screen)->randr == rotation);
    assert(xddx_shadow_set_access(screen, begin, end));
    unsigned before = begins, after = ends, oldbanks = banks, parents = calls;
    damage(&pixmap, boxes, count);
    xf86Screens[0]->vtSema = FALSE;
    assert(!xddx_shadow_flush(screen) && begins == before && banks == oldbanks);
    xf86Screens[0]->vtSema = TRUE;
    port.alloc_owner = 3;
    screen->BlockHandler(0, NULL, NULL, NULL);
    assert(!port.fault && calls == parents + 1 && begins == before + 1 && ends == after + 1 && port.alloc_owner == 3);
    assert(!REGION_NOTEMPTY(screen, DamageRegion(shadowGetBuf(screen)->pDamage)));
    for (unsigned i = 0; i < pitch * rows; i++) { assert(destination[i] == expected[i]); checks++; }
    for (unsigned i = 0; i < 16; i++) { assert(guarded[i] == 0xa6 && guarded[pitch * rows + 16 + i] == 0xa6); checks += 2; }
    assert(xddx_shadow_flush(screen) && begins == before + 1 && ends == after + 1);
    port.alloc_owner = 7;
    shadowRemove(screen, &pixmap);
    free(source); free(guarded); free(expected); free(rotated); cases++;
}
int main(void)
{
    port.sv = &services; port.alloc_owner = 7; xddx_current = &port;
    ScreenPtr screen = &port.screens[0].screen;
    *screen = (ScreenRec){.BlockHandler = block, .CloseScreen = close_screen};
    ScrnInfoRec scrn = {.pScreen = screen, .vtSema = TRUE}; xf86Screens[0] = &scrn;
    assert(shadowSetup(screen)); unsigned held = live;
    const unsigned sizes[][2] = {{1, 1}, {1, 7}, {7, 1}, {19, 7}, {16, 32}, {33, 9}};
    const unsigned bpps[] = {1, 4, 8, 16, 32}, chunks[] = {4, 12, 68};
    for (unsigned s = 0; s < sizeof(sizes) / sizeof(*sizes); s++)
        for (unsigned b = 0; b < sizeof(bpps) / sizeof(*bpps); b++)
            for (int turn = SHADOW_ROTATE_0; turn <= SHADOW_ROTATE_270; turn <<= 1)
                for (int reflection = 0; reflection <= SHADOW_REFLECT_ALL; reflection += SHADOW_REFLECT_X)
                    for (unsigned chunk = 0; chunk < sizeof(chunks) / sizeof(*chunks); chunk++)
                        for (unsigned partial = 0; partial < 2; partial++)
                            for (unsigned padding = 0; padding < 2; padding++) {
                                scenario(screen, sizes[s][0], sizes[s][1], bpps[b], turn | reflection,
                                    chunks[chunk], partial, padding);
                                assert(live == held);
                            }
    CARD32 src[19 * 7], dst[19 * 7]; destination = (void *)dst; rows = 7; pitch = 76; bank = 4;
    memset(src, 0x51, sizeof(src)); memset(dst, 0xc8, sizeof(dst));
    PixmapRec pixmap = {.drawable = {.type = DRAWABLE_PIXMAP, .pScreen = screen, .width = 19, .height = 7,
        .depth = 24, .bitsPerPixel = 32}, .devKind = 76, .devPrivate.ptr = src};
    for (unsigned i = 0; i < 4; i++) {
        const int degrees[] = {0, 90, 180, 270};
        assert(shadowAdd(screen, &pixmap, shadowUpdateRotatePackedWeak(), window, degrees[i], destination));
        assert(shadowGetBuf(screen)->randr == (1 << i)); shadowRemove(screen, &pixmap);
    }
    const int invalid[] = {-1, 3, 5, 9, 15, 16, 32, 64, 128};
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(*invalid); i++)
        assert(!shadowAdd(screen, &pixmap, shadowUpdateRotatePackedWeak(), window, invalid[i], destination));
    assert(!shadowAdd(screen, &pixmap, shadowUpdatePackedWeak(), window, SHADOW_ROTATE_90, destination));
    pixmap.drawable.bitsPerPixel = 24;
    assert(!shadowAdd(screen, &pixmap, shadowUpdateRotatePackedWeak(), window, SHADOW_ROTATE_90, destination));
    pixmap.drawable.bitsPerPixel = 32;
    assert(shadowAdd(screen, &pixmap, shadowUpdateRotatePackedWeak(), window, SHADOW_ROTATE_180, destination));
    assert(xddx_shadow_set_access(screen, begin, end));
    BoxRec full = {0, 0, 19, 7}; damage(&pixmap, &full, 1);
    unsigned before = ends, oldbanks = banks;
    begin_failure = 1;
    assert(!xddx_shadow_flush(screen) && port.fault && ends == before && banks == oldbanks);
    port.fault = NULL; begin_failure = 0; end_failure = 1;
    assert(!xddx_shadow_flush(screen) && port.fault && ends == before + 1);
    port.fault = NULL; end_failure = 0; assert(xddx_shadow_flush(screen));
    for (failure = 0; failure < 9; failure++) {
        damage(&pixmap, &full, 1); oldbanks = banks; fail_at = banks + 2; before = ends;
        assert(!xddx_shadow_flush(screen) && port.fault && banks == oldbanks + 2 && ends == before + 1);
        assert(REGION_NOTEMPTY(screen, DamageRegion(shadowGetBuf(screen)->pDamage)) && live == held);
        oldbanks = banks; assert(!xddx_shadow_flush(screen) && banks == oldbanks);
        port.fault = NULL; fail_at = 0; assert(xddx_shadow_flush(screen));
        for (unsigned i = 0; i < sizeof(dst) / sizeof(*dst); i++) assert(dst[i] == src[i]);
    }
    shadowRemove(screen, &pixmap);
    /* Only the first word is logically addressed in this one-row image.
     * Very large, legal padded stride metadata stresses arithmetic without
     * allocating gigabytes or forming a pointer into the unused padding.
     * The original 32-bit temporary overflows while skipping output padding. */
    CARD32 tiny_source = 0xd3826175u, tiny_target[3];
    for (unsigned bpp = 1; bpp <= 4; bpp *= 4) for (int turn = SHADOW_ROTATE_90; turn <= SHADOW_ROTATE_270; turn *= 4) {
        pixmap.drawable.width = 3; pixmap.drawable.height = 1; pixmap.drawable.bitsPerPixel = bpp;
        pixmap.devKind = INT_MAX & ~3; pixmap.devPrivate.ptr = &tiny_source;
        destination = (void *)tiny_target; rows = 3; pitch = bank = 4;
        memset(tiny_target, 0xca, sizeof(tiny_target));
        assert(shadowAdd(screen, &pixmap, shadowUpdateRotatePackedWeak(), window, turn, destination));
        BoxRec tiny = {0, 0, 3, 1}; damage(&pixmap, &tiny, 1); assert(xddx_shadow_flush(screen));
        for (unsigned x = 0; x < 3; x++) {
            unsigned dx, dy; position(turn, 3, 1, x, 0, &dx, &dy);
            assert(!dx && tiny_target[dy] == pixel((void *)&tiny_source, 4, x, 0, bpp));
        }
        shadowRemove(screen, &pixmap);
    }
    assert(screen->CloseScreen(0, screen) && !live && !port.shadows && !port.damages);
    assert(shadowSetup(screen));
    assert(shadowAdd(screen, &pixmap, shadowUpdateRotatePackedWeak(), window, SHADOW_ROTATE_180, destination));
    xddx_free_owner(7); assert(!live && !screen->shadow_private);
    printf("PASS rotated shadow: %u cases, %u byte/guard checks, 5 formats/16 transforms, odd/tiny geometry/extreme stride, banks, access/VT/fault/teardown\n", cases, checks);
}
