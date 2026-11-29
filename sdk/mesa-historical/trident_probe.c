/* SPDX-License-Identifier: MIT
 * Compile the complete original unit once. The checked build copy binds its
 * missing triangle and experimental quad slots to CiukiOS additions;
 * DrawTriangle stays separate. */
#include "probe.h"
#include <errno.h>
#include <math.h>
#include <string.h>
#include "trident_render.h"
#include "trident_xp.h"
#include "trident_dri.h"
#include "trident_tris.c"

/* Room for `pairs` pairs or `words` dwords in the sink: a production sink sends what it holds first. */
static int sink_room(struct gpuhist_trident_capture *sink, unsigned pairs, unsigned words)
{
    const int fits = words ? sink->words && sink->word_count <= sink->word_capacity &&
                             words <= sink->word_capacity - sink->word_count
                           : sink->pairs && sink->count <= sink->capacity && pairs <= sink->capacity - sink->count;
    if (fits) return 0;
    if (!sink->flush || sink->flush(sink) || sink->error) return sink->error ? sink->error : -ENOSPC;
    return words ? (words <= sink->word_capacity - sink->word_count ? 0 : -ENOSPC)
                 : (pairs <= sink->capacity - sink->count ? 0 : -ENOSPC);
}

/* CiukiOS addition: Mesa's existing transform/clip/lighting/TNL framework
 * calls this from the triangle/quad slots. Output is copied into a
 * private host sink, never an MMIO aperture or a second DRM/display owner. */
/* fx-tridentxp round 3: the fog blend factor Mesa's tnl vertex fog left in the vertex (upstream's FOG emit puts
 * it in the specular colour's alpha, the dword after the colour), and the Blade ICD's CPU fog (C:fog, C:fog2,
 * C:fogexp2 on tridicdp.dll: every vertex colour blended toward the fog colour, alpha kept). */
static unsigned vertex_fog(const tridentContextPtr t, const tridentVertex *v)
{
    const unsigned colour_word = t->vertex_format == 1 ? 3 : 4;
    return v->ui[colour_word + 1] >> 24;
}
static uint32_t blade_fogged(GLcontext *ctx, uint32_t argb, unsigned factor)
{
    const float f = (float)factor / 255.f;
    uint32_t out = argb & 0xff000000u;
    for (unsigned q = 0; q < 3; ++q) {
        const float c = (float)(argb >> (16 - 8 * q) & 255) / 255.f;
        float fc = ctx->Fog.Color[q];
        fc = fc < 0 ? 0 : fc > 1 ? 1 : fc;
        const float r = (f * c + (1.f - f) * fc) * 255.f + .5f;
        out |= (uint32_t)(r > 255.f ? 255.f : r) << (16 - 8 * q);
    }
    return out;
}
static int fog_vertices_ready(const tridentContextPtr t)
{
    /* the factor is there only when tnl computed blend factors and the emit format carries a specular word */
    return t->glCtx && TNL_CONTEXT(t->glCtx)->_DoVertexFog && t->vertex_format != 1 && t->vertex_size > 4;
}

enum { PRIM_FILL = 0, PRIM_LINE = 1, PRIM_POINT = 2 };
static void application_primitive_kind(tridentContextPtr t,
    const tridentVertex *const input[], unsigned vertices, unsigned kind);
static void application_primitive(tridentContextPtr t,
    const tridentVertex *const input[], unsigned vertices)
{
    application_primitive_kind(t, input, vertices, PRIM_FILL);
}
static void fallback_kind(tridentContextPtr t, const tridentVertex *const input[], unsigned vertices, unsigned kind)
{
    if (kind == PRIM_POINT) trident_fallback_point(t, input[0]);
    else if (kind == PRIM_LINE) trident_fallback_line(t, input[0], input[1]);
    else {
        trident_fallback_tri(t, input[0], input[1], input[vertices - 1]);
        if (vertices == 4) trident_fallback_tri(t, input[1], input[2], input[3]);
    }
}
static void application_primitive_kind(tridentContextPtr t,
    const tridentVertex *const input[], unsigned vertices, unsigned kind)
{
    struct gpuhist_trident_capture *sink = (void *)t->tridentScreen->mmio.map;
    struct gpuhist_pair packet[2 * 48];
    struct gpuhist_trident_vertex v[4];
    uint8_t fog[4] = {0, 0, 0, 0};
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
    /* fx-tridentxp round 3: the XP engine's records come from the vendor-derived builder (trident_xp.c) when
     * the sink carries command-DMA words (the production client); the host probes keep the MMIO record. */
    const int xp_dma = !i1 && sink->words && t->driScreen && t->driScreen->pDevPriv &&
        gpuhist_trident_xp_device(((TRIDENTDRIPtr)t->driScreen->pDevPriv)->deviceID);
    struct gpuhist_trident_xp_state xp_st;
    if ((xp_dma && t->glCtx && gpuhist_trident_xp_scene_state(t, &xp_st)) ||
        (xp_dma && xp_st.fog && !fog_vertices_ready(t)) || (kind != PRIM_FILL && !xp_dma)) {
        /* lines and points only on the XP engine's vendor words (round 3) */
        fallback_kind(t, input, vertices, kind);
        return;
    }
    /* round 3: Blade fog as the vendor ICD does it (vertex colours blended on the CPU), untextured only: GL fogs
     * after texturing, which a pre-blended vertex colour cannot express under GL_MODULATE */
    const int blade_fog = i1 && t->glCtx && t->glCtx->Fog.Enabled;
    if (blade_fog && (!fog_vertices_ready(t) || (use_scene && scene.texture))) {
        fallback_kind(t, input, vertices, kind);
        return;
    }
    if (!t->glCtx || !t->driScreen || !t->driScreen->pDevPriv || scene_error ||
        (!use_scene && !xp_dma && (t->glCtx->Texture._EnabledUnits || t->glCtx->Depth.Test ||
        t->glCtx->Color.BlendEnabled || t->glCtx->Color.AlphaEnabled)) ||
        t->glCtx->Stencil.Enabled || (t->glCtx->Fog.Enabled && !xp_dma && !blade_fog) ||
        (!use_scene && !xp_dma && !blade_fog && t->vertex_size != 4) ||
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
    /* fx-tridentxp round 3: a window drawable of the production loader is one rectangle at the origin of its
     * planes (trident_gl.c). Its records draw into the client's own back plane and keep the plane's whole clip
     * (the kernel binding's); the kernel copies the drawable's rectangle into the window's boxes. */
    const unsigned dw = t->driDrawable && t->driDrawable->w > 0 ? (unsigned)t->driDrawable->w : s->width;
    const unsigned dh = t->driDrawable && t->driDrawable->h > 0 ? (unsigned)t->driDrawable->h : s->height;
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
        t->driDrawable->pClipRects[0].x2 != dw || t->driDrawable->pClipRects[0].y2 != dh ||
        dw > s->width || dh > s->height || t->driDrawable->x || t->driDrawable->y ||
        t->glCtx->Scissor.Enabled || t->driScreen->fbSize <= 0) {
        sink->error = -EINVAL;
    } else {
        const unsigned colour_word = t->vertex_format == 1 ? 3 : 4;
        /* The emitted Z is the window depth times whatever scale the driver's viewport matrix
         * carried when Mesa last computed it (upstream sets depth_scale after the first
         * viewport: the matrix and the field can disagree). Derive the real ratio from the
         * two matrices and normalise by the buffer's maximum so the engine sees [0,1]. */
        float zscale = 1.f;
        if (((use_scene && scene.z_test) || (xp_dma && xp_st.z_test)) && t->glCtx->DrawBuffer->_DepthMaxF > 0) {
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
            if (blade_fog) v[i].argb = blade_fogged(t->glCtx, v[i].argb, vertex_fog(t, src));
            fog[i] = xp_dma && xp_st.fog ? (uint8_t)vertex_fog(t, src) : 0;
            if (kind != PRIM_FILL) {
                /* C:lines, C:points: the vendor sends x and height - 1 - y of the GL window position; upstream's
                 * viewport (trident_state.c tridentCalcViewport) put x + SUBPIXEL_X, h - y + SUBPIXEL_Y here */
                v[i].x -= SUBPIXEL_X;
                v[i].y -= SUBPIXEL_Y + 1.f;
                if (!(v[i].x >= 0) || !(v[i].y >= 0)) { fallback_kind(t, input, vertices, kind); return; }
            }
            sv[i] = (struct gpuhist_trident_scene_vertex){v[i].x, v[i].y, v[i].z, v[i].argb};
            if ((use_scene && scene.z_test) || (xp_dma && xp_st.z_test)) {
                /* a rounding overshoot of the viewport map is not a range error */
                float z = v[i].z * zscale;
                sv[i].z = v[i].z = z < 0 ? 0 : z > 1 ? 1 : z;
            } else if (i1 || xp_dma) {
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
        if (xp_dma) {
            uint32_t words[2 * GPUHIST_TRIDENT_XP_RECORD_MAX];
            target.depth_cpp = xp_st.z_test ? s->cpp : 0;
            int count;
            if (kind != PRIM_FILL)
                count = gpuhist_trident_xp_prim_words(&target, &xp_st,
                                                      kind == PRIM_LINE ? TRIDENT_XP_LINE : TRIDENT_XP_POINT, v,
                                                      xp_st.fog ? fog : NULL, words, GPUHIST_TRIDENT_XP_RECORD_MAX);
            else {
                struct gpuhist_trident_vertex first[3] = {v[0], v[1], v[vertices - 1]};
                const uint8_t ffirst[3] = {fog[0], fog[1], fog[vertices - 1]};
                count = gpuhist_trident_xp_prim_words(&target, &xp_st, TRIDENT_XP_TRIANGLE, first,
                                                      xp_st.fog ? ffirst : NULL, words, GPUHIST_TRIDENT_XP_RECORD_MAX);
                if (count >= 0 && vertices == 4) {
                    struct gpuhist_trident_vertex second[3] = {v[1], v[2], v[3]};
                    const uint8_t fsecond[3] = {fog[1], fog[2], fog[3]};
                    int next = gpuhist_trident_xp_prim_words(&target, &xp_st, TRIDENT_XP_TRIANGLE, second,
                                                             xp_st.fog ? fsecond : NULL, words + count,
                                                             2 * GPUHIST_TRIDENT_XP_RECORD_MAX - (unsigned)count);
                    count = next < 0 ? next : count + next;
                }
            }
            if (count == -EOPNOTSUPP) {
                fallback_kind(t, input, vertices, kind);
                return;
            }
            if (count < 0) sink->error = count;
            else if (count) {
                int room = sink_room(sink, 0, (unsigned)count);
                if (room) sink->error = room;
                else {
                    memcpy(sink->words + sink->word_count, words, (size_t)count * sizeof(*words));
                    sink->word_count += (unsigned)count;
                }
            }
            if (sink->error) _mesa_error(t->glCtx, GL_INVALID_OPERATION, "Trident copied packet refused");
            return;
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
        else if (count && sink_room(sink, (unsigned)count, 0))
            sink->error = sink->error ? sink->error : -ENOSPC;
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

/* round 3: upstream's empty trident_draw_point/trident_draw_line slots (bound by build.py) */
static void gpuhist_trident_application_point(tridentContextPtr t, const tridentVertex *a)
{
    const tridentVertex *input[1] = {a};
    application_primitive_kind(t, input, 1, PRIM_POINT);
}

static void gpuhist_trident_application_line(tridentContextPtr t, const tridentVertex *a, const tridentVertex *b)
{
    const tridentVertex *input[2] = {a, b};
    application_primitive_kind(t, input, 2, PRIM_LINE);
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
    /* fx-tridentxp round 3: the production sink (trident_gl.c) carries only the CiukiOS records of
     * application_primitive. The upstream driver's own register writes (its 2D clear/copy blits and the
     * tridentUploadHwStateLocked state of the experimental XP path) are not the verified grammar and would make
     * the kernel refuse the whole stream: they are dropped. Clear is Mesa's software path (trident_span.c). */
    if (capture->flush) {
        ++capture->dropped;
        return;
    }
    if (!capture->pairs || capture->count >= capture->capacity) {
        capture->error = -ENOSPC;
        return;
    }
    capture->pairs[capture->count++] = (struct gpuhist_pair){reg, value, 32};
}

unsigned gpuhist_trident_read(unsigned char *opaque, unsigned reg)
{
    struct gpuhist_trident_capture *capture = (void *)opaque;
    if (capture->flush) return 0;   /* production: no register is ever read (the kernel proves idle) */
    if (reg != 0x2800)
        capture->error = -EOPNOTSUPP;
    return 0; /* Debug experiment reads only engine status. No real device. */
}

void gpuhist_trident_write8(unsigned char *opaque, unsigned reg, unsigned value)
{
    struct gpuhist_trident_capture *capture = (void *)opaque;
    gpuhist_trident_write(opaque, reg, value & 0xffu);
    if (!capture->error && !capture->flush)
        capture->pairs[capture->count - 1].width = 8;
}

unsigned gpuhist_trident_read8(unsigned char *opaque, unsigned reg)
{
    struct gpuhist_trident_capture *capture = (void *)opaque;
    if (capture->flush) return 0;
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
