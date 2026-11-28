/* SPDX-License-Identifier: MIT
 * Compile the complete original unit once. The checked build copy binds its
 * missing triangle and experimental quad slots to CiukiOS additions;
 * DrawTriangle stays separate. */
#include "probe.h"
#include <errno.h>
#include <math.h>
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
    struct gpuhist_pair packet[2 * 48];
    struct gpuhist_trident_vertex v[4];
    struct gpuhist_trident_scene_vertex sv[4];
    struct gpuhist_trident_i1_state scene;
    struct gl_texture_object *scene_texture = NULL;
    unsigned scene_depth_cpp = 0;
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
    /* The Blade engine (i1 1023:8500 and the chips sharing its grammar, round 2)
     * draws Z, alpha test, blending and texture unit 0 through its scene
     * records; everything else stays plain colour. */
    const int i1 = t->driScreen && t->driScreen->pDevPriv &&
        gpuhist_trident_blade_device(((TRIDENTDRIPtr)t->driScreen->pDevPriv)->deviceID);
    int scene_error = i1 && t->glCtx ?
        gpuhist_trident_scene_state(t, &scene, &scene_texture, &scene_depth_cpp) : 0;
    const int use_scene = i1 && !scene_error &&
        (scene.z_test || scene.blend || scene.alpha_test || scene.texture);
    if (!t->glCtx || !t->driScreen || !t->driScreen->pDevPriv || scene_error ||
        (!use_scene && (t->glCtx->Texture._EnabledUnits || t->glCtx->Depth.Test ||
        t->glCtx->Color.BlendEnabled || t->glCtx->Color.AlphaEnabled)) ||
        t->glCtx->Stencil.Enabled || t->glCtx->Fog.Enabled ||
        (!use_scene && t->vertex_size != 4) ||
        (use_scene && !(scene.texture ? t->vertex_format == 3 :
                        (t->vertex_format == 1 || t->vertex_format == 2))) ||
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
        const unsigned colour_word = t->vertex_format == 1 ? 3 : 4;
        /* The emitted Z is the window depth times whatever scale the driver's viewport matrix
         * carried when Mesa last computed it (upstream sets depth_scale after the first
         * viewport: the matrix and the field can disagree). Derive the real ratio from the
         * two matrices and normalise by the buffer's maximum so the engine sees [0,1]. */
        float zscale = 1.f;
        if (use_scene && scene.z_test && t->glCtx->DrawBuffer->_DepthMaxF > 0) {
            const float window = t->glCtx->Viewport._WindowMap.m[MAT_SZ];
            const float ratio = window != 0 && t->hw_viewport[MAT_SZ] != 0 ?
                t->hw_viewport[MAT_SZ] / window : 1.f;
            zscale = 1.f / (ratio * t->glCtx->DrawBuffer->_DepthMaxF);
        }
        for (unsigned i = 0; i < vertices; ++i) {
            const tridentVertex *src = input[i];
            v[i].x = src->tv.x;
            v[i].y = src->tv.y;
            v[i].z = src->tv.z;
            v[i].argb = input[t->glCtx->Light.ShadeModel == GL_FLAT ?
                                   vertices - 1 : i]->ui[colour_word];
            sv[i] = (struct gpuhist_trident_scene_vertex){v[i].x, v[i].y, v[i].z, v[i].argb};
            if (use_scene && scene.z_test) { /* a rounding overshoot of the viewport map is not a range error */
                float z = v[i].z * zscale;
                sv[i].z = z < 0 ? 0 : z > 1 ? 1 : z;
            } else if (i1) {
                /* The i1 colour/texture records carry no Z word: the window depth of a real GL scene
                 * (up to the buffer maximum) must not fail the encoders' [0,1] range check. */
                sv[i].z = v[i].z = 0;
            }
            if (use_scene && scene.texture) {
                /* TEX0 emitter: x,y,z,w (1/clip w), colour, specular, u0, v0. */
                const struct gl_texture_image *img = scene_texture->Image[0][0];
                sv[i].w = src->v.w;
                sv[i].u = src->v.u0 * (float)img->Width;
                sv[i].v = src->v.v0 * (float)img->Height;
            }
        }
        if (use_scene && scene.texture) {
            /* Perspective only when 1/w actually varies across the primitive. */
            scene.perspective = 0;
            for (unsigned i = 1; i < vertices; ++i)
                if (fabsf(sv[i].w - sv[0].w) > 1e-6f * fabsf(sv[0].w)) scene.perspective = 1;
        }
        if (use_scene) {
            target.depth_cpp = scene_depth_cpp;
            target.texture_offset = t->gpuhist_cpu.texture_offset;
            target.texture_bytes = t->gpuhist_cpu.texture_bytes;
            if (scene.texture && gpuhist_trident_scene_texture(t, scene_texture, &scene)) {
                trident_fallback_tri(t, input[0], input[1], input[vertices - 1]);
                if (vertices == 4) trident_fallback_tri(t, input[1], input[2], input[3]);
                return;
            }
        }
        int (*encode)(const struct gpuhist_trident_target *,
                      const struct gpuhist_trident_vertex *,
                      struct gpuhist_pair *, unsigned) = gpuhist_trident_blade_device(record->deviceID) ?
            gpuhist_trident_i1_packet : gpuhist_trident_xp_packet;
        /* Match Mesa's QUAD template (a,b,d), (b,c,d). Both packets are
         * validated/reserved together; a bad fourth vertex cannot submit
         * half a quad. Flat colour always comes from the quad's last vertex. */
        struct gpuhist_trident_vertex first[3] = {v[0], v[1], v[vertices - 1]};
        struct gpuhist_trident_scene_vertex sfirst[3] = {sv[0], sv[1], sv[vertices - 1]};
        int count = use_scene ?
            gpuhist_trident_i1_scene_packet(&target, &scene, sfirst, packet, 48) :
            encode(&target, first, packet, 46);
        if (count >= 0 && vertices == 4) {
            struct gpuhist_trident_vertex second[3] = {v[1], v[2], v[3]};
            struct gpuhist_trident_scene_vertex ssecond[3] = {sv[1], sv[2], sv[3]};
            int next = use_scene ?
                gpuhist_trident_i1_scene_packet(&target, &scene, ssecond, packet + count, 96 - count) :
                encode(&target, second, packet + count, 46 - count);
            count = next < 0 ? next : count + next;
        }
        if (count == -EOPNOTSUPP && gpuhist_trident_blade_device(record->deviceID)) {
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
