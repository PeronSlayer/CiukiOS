/* SPDX-License-Identifier: MIT
 * Compile the complete original unit once. The checked build copy binds its
 * missing triangle and experimental quad slots to CiukiOS additions;
 * DrawTriangle stays separate. */
#include "probe.h"
#include <errno.h>
#include <string.h>
#include "trident_render.h"
#include "trident_dri.h"
#include "trident_tris.c"

/* CiukiOS addition: Mesa's existing transform/clip/lighting/TNL framework
 * calls this from the triangle/quad slots. Output is copied into a
 * private host sink, never an MMIO aperture or a second DRM/display owner. */
static void application_primitive(tridentContextPtr t,
    const tridentVertex *const input[], unsigned vertices)
{
    struct gpuhist_trident_capture *sink = (void *)t->tridentScreen->mmio.map;
    struct gpuhist_pair packet[46];
    struct gpuhist_trident_vertex v[4];
    if (!sink || sink->error) {
        if (t->glCtx) _mesa_error(t->glCtx, GL_INVALID_OPERATION,
                                   "Trident copied sink unavailable");
        return;
    }
    if (t->gpuhist_cpu.error) {
        if (t->glCtx) _mesa_error(t->glCtx, GL_INVALID_OPERATION,
                                   "Trident owner access remains failed");
        return;
    }
    if (!t->glCtx || !t->driScreen || !t->driScreen->pDevPriv ||
        t->glCtx->Texture._EnabledUnits || t->glCtx->Depth.Test ||
        t->glCtx->Stencil.Enabled || t->glCtx->Color.BlendEnabled ||
        t->glCtx->Color.AlphaEnabled || t->glCtx->Fog.Enabled ||
        t->vertex_size != 4 ||
        t->glCtx->Color.ColorMask[0] != 0xff ||
        t->glCtx->Color.ColorMask[1] != 0xff ||
        t->glCtx->Color.ColorMask[2] != 0xff ||
        t->glCtx->Color.ColorMask[3] != 0xff ||
        t->glCtx->Color.ColorLogicOpEnabled ||
        t->glCtx->Polygon.StippleFlag ||
        !t->glCtx->DrawBuffer || t->glCtx->DrawBuffer->_NumColorDrawBuffers[0] != 1) {
        sink->error = -EOPNOTSUPP;
        if (t->glCtx) _mesa_error(t->glCtx, GL_INVALID_OPERATION,
                                  "Trident unsupported render state");
        return;
    }
    tridentScreenPtr s = t->tridentScreen;
    TRIDENTDRIPtr record = t->driScreen->pDevPriv;
    if (!t->glCtx->Visual.rgbMode ||
        (s->cpp == 4 && (t->glCtx->Visual.redBits != 8 ||
            t->glCtx->Visual.greenBits != 8 || t->glCtx->Visual.blueBits != 8)) ||
        (s->cpp == 2 && (t->glCtx->Visual.redBits != 5 ||
            t->glCtx->Visual.greenBits != 6 || t->glCtx->Visual.blueBits != 5))) {
        sink->error = -EINVAL;
        _mesa_error(t->glCtx, GL_INVALID_OPERATION, "Trident visual/target format");
        return;
    }
    unsigned buffer = t->glCtx->DrawBuffer->_ColorDrawBufferMask[0];
    if (buffer != BUFFER_BIT_FRONT_LEFT && buffer != BUFFER_BIT_BACK_LEFT) {
        sink->error = -EOPNOTSUPP;
        _mesa_error(t->glCtx, GL_INVALID_OPERATION, "Trident draw buffer");
        return;
    }
    struct gpuhist_trident_target target = {
        .device = record->deviceID, .width = s->width, .height = s->height,
        .pitch_pixels = buffer == BUFFER_BIT_FRONT_LEFT ? s->frontPitch : s->backPitch,
        .cpp = s->cpp,
        .offset = buffer == BUFFER_BIT_FRONT_LEFT ? s->frontOffset : s->backOffset,
        .depth_offset = s->depthOffset, .depth_pitch_pixels = s->depthPitch,
        .framebuffer_bytes = t->driScreen->fbSize,
        .x2 = s->width, .y2 = s->height
    };
    /* Full-screen clips only until the distinct XP scissor field definition
     * is recovered. This also refuses stale/no drawable clip ownership. */
    if (!t->driDrawable || t->driDrawable->numClipRects != 1 ||
        !t->driDrawable->pClipRects ||
        t->driDrawable->pClipRects[0].x1 || t->driDrawable->pClipRects[0].y1 ||
        t->driDrawable->pClipRects[0].x2 != s->width ||
        t->driDrawable->pClipRects[0].y2 != s->height ||
        t->glCtx->Scissor.Enabled || t->driScreen->fbSize <= 0) {
        sink->error = -EINVAL;
    } else {
        for (unsigned i = 0; i < vertices; ++i) {
            v[i].x = input[i]->tv.x;
            v[i].y = input[i]->tv.y;
            v[i].z = input[i]->tv.z;
            v[i].argb = input[t->glCtx->Light.ShadeModel == GL_FLAT ?
                                   vertices - 1 : i]->ui[3];
        }
        int (*encode)(const struct gpuhist_trident_target *,
                      const struct gpuhist_trident_vertex *,
                      struct gpuhist_pair *, unsigned) = record->deviceID == 0x8500 ?
            gpuhist_trident_i1_packet : gpuhist_trident_xp_packet;
        /* Match Mesa's QUAD template (a,b,d), (b,c,d). Both packets are
         * validated/reserved together; a bad fourth vertex cannot submit
         * half a quad. Flat colour always comes from the quad's last vertex. */
        struct gpuhist_trident_vertex first[3] = {v[0], v[1], v[vertices - 1]};
        int count = encode(&target, first, packet, 46);
        if (count >= 0 && vertices == 4) {
            struct gpuhist_trident_vertex second[3] = {v[1], v[2], v[3]};
            int next = encode(&target, second, packet + count, 46 - count);
            count = next < 0 ? next : count + next;
        }
        if (count == -EOPNOTSUPP && record->deviceID == 0x8500) {
            trident_fallback_tri(t, input[0], input[1], input[vertices - 1]);
            if (vertices == 4) trident_fallback_tri(t, input[1], input[2], input[3]);
            return;
        }
        if (count < 0) sink->error = count;
        else if (!sink->pairs || sink->count > sink->capacity ||
                 (unsigned)count > sink->capacity - sink->count)
            sink->error = -ENOSPC;
        else if (count) {
            memcpy(sink->pairs + sink->count, packet, count * sizeof(*packet));
            sink->count += count;
        }
    }
    if (sink->error) _mesa_error(t->glCtx, GL_INVALID_OPERATION,
                                 "Trident copied packet refused");
}

static void gpuhist_trident_application_triangle(tridentContextPtr t,
    const tridentVertex *a, const tridentVertex *b, const tridentVertex *c)
{
    const tridentVertex *input[3] = {a, b, c};
    application_primitive(t, input, 3);
}

static void gpuhist_trident_application_quad(tridentContextPtr t,
    const tridentVertex *a, const tridentVertex *b, const tridentVertex *c,
    const tridentVertex *d)
{
    const tridentVertex *input[4] = {a, b, c, d};
    application_primitive(t, input, 4);
}

void gpuhist_trident_write(unsigned char *opaque, unsigned reg, unsigned value)
{
    struct gpuhist_trident_capture *capture = (void *)opaque;
    if (capture->error)
        return;
    if (!capture->pairs || capture->count >= capture->capacity) {
        capture->error = -ENOSPC;
        return;
    }
    capture->pairs[capture->count++] = (struct gpuhist_pair){reg, value, 32};
}

unsigned gpuhist_trident_read(unsigned char *opaque, unsigned reg)
{
    struct gpuhist_trident_capture *capture = (void *)opaque;
    if (reg != 0x2800)
        capture->error = -EOPNOTSUPP;
    return 0; /* Debug experiment reads only engine status. No real device. */
}

void gpuhist_trident_write8(unsigned char *opaque, unsigned reg, unsigned value)
{
    struct gpuhist_trident_capture *capture = (void *)opaque;
    gpuhist_trident_write(opaque, reg, value & 0xffu);
    if (!capture->error)
        capture->pairs[capture->count - 1].width = 8;
}

unsigned gpuhist_trident_read8(unsigned char *opaque, unsigned reg)
{
    struct gpuhist_trident_capture *capture = (void *)opaque;
    if (reg != 0x2120)
        capture->error = -EOPNOTSUPP;
    return 0; /* Captured 2D blitter status; never dereference an aperture. */
}

int gpuhist_trident_byte_transport(struct gpuhist_pair *pairs, unsigned capacity)
{
    if (!pairs || !capacity)
        return -EINVAL;
    struct gpuhist_trident_capture capture = {pairs, 0, capacity, 0};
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
    struct gpuhist_trident_capture capture = {pairs, 0, capacity, 0};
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
    struct gpuhist_trident_capture capture = {pairs, 0, capacity, 0};
    screen.mmio.map = (void *)&capture;
    context.tridentScreen = &screen;
    int result = DrawTriangle(&context);
    if (result)
        return -EIO;
    return capture.error ? capture.error : (int)capture.count;
}
