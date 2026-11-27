/* SPDX-License-Identifier: MIT
 * Compile the complete original unit once, and observe the normal upstream
 * triangle callback without replacing it with the hardcoded DrawTriangle. */
#include "probe.h"
#include <errno.h>
#include "trident_tris.c"

struct capture {
    struct gpuhist_pair *pairs;
    unsigned count;
    unsigned capacity;
    int error;
};

void gpuhist_trident_write(unsigned char *opaque, unsigned reg, unsigned value)
{
    struct capture *capture = (void *)opaque;
    if (capture->error)
        return;
    if (capture->count == capture->capacity) {
        capture->error = -ENOSPC;
        return;
    }
    capture->pairs[capture->count++] = (struct gpuhist_pair){reg, value, 32};
}

unsigned gpuhist_trident_read(unsigned char *opaque, unsigned reg)
{
    struct capture *capture = (void *)opaque;
    if (reg != 0x2800)
        capture->error = -EOPNOTSUPP;
    return 0; /* Debug experiment reads only engine status. No real device. */
}

void gpuhist_trident_write8(unsigned char *opaque, unsigned reg, unsigned value)
{
    struct capture *capture = (void *)opaque;
    gpuhist_trident_write(opaque, reg, value & 0xffu);
    if (!capture->error)
        capture->pairs[capture->count - 1].width = 8;
}

unsigned gpuhist_trident_read8(unsigned char *opaque, unsigned reg)
{
    struct capture *capture = (void *)opaque;
    if (reg != 0x2120)
        capture->error = -EOPNOTSUPP;
    return 0; /* Captured 2D blitter status; never dereference an aperture. */
}

int gpuhist_trident_byte_transport(struct gpuhist_pair *pairs, unsigned capacity)
{
    if (!pairs || !capacity)
        return -EINVAL;
    struct capture capture = {pairs, 0, capacity, 0};
    unsigned char *opaque = (void *)&capture;
    MMIO_OUT8(opaque, 0x2127, 0x1cc);
    MMIO_OUT8(opaque, 0x2124, 0x01);
    (void)MMIO_IN8(opaque, 0x2120);
    return capture.error ? capture.error : (int)capture.count;
}

int gpuhist_trident_triangle(struct gpuhist_pair *pairs, unsigned capacity)
{
    if (!pairs || !capacity)
        return -EINVAL;
    tridentContextRec context = {0};
    tridentScreenRec screen = {0};
    tridentVertex vertices[3] = {{0}};
    struct capture capture = {pairs, 0, capacity, 0};
    screen.mmio.map = (void *)&capture;
    context.tridentScreen = &screen;
    trident_draw_triangle(&context, &vertices[0], &vertices[1], &vertices[2]);
    return capture.error ? capture.error : (int)capture.count;
}

int gpuhist_trident_debug_triangle(struct gpuhist_pair *pairs, unsigned capacity)
{
    if (!pairs || !capacity)
        return -EINVAL;
    tridentContextRec context = {0};
    tridentScreenRec screen = {0};
    struct capture capture = {pairs, 0, capacity, 0};
    screen.mmio.map = (void *)&capture;
    context.tridentScreen = &screen;
    int result = DrawTriangle(&context);
    if (result)
        return -EIO;
    return capture.error ? capture.error : (int)capture.count;
}
