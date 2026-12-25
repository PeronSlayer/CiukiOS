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

/* fx-tridentxp round 6 (lead decision 3): the XP texture blocks are sent as the ICD sends them (C:texture,
 * texquad:): once per texture state change in a submission, later textured records carrying none. The kernel
 * verifier admits a record without blocks only after a verified load in the same stream; a flush starts a new
 * stream, so the blocks are sent again there. Call after the sink has room for the whole record. */
static void xp_texture_mark(const tridentContextPtr t, const struct gpuhist_trident_capture *sink,
                            struct gpuhist_trident_xp_state *st)
{
    uint32_t block[GPUHIST_TRIDENT_XP_TEX_BLOCK_WORDS];
    /* round 8: the blocks of both units when unit 1 is on (one load sets up both, mtri:) */
    st->texture_resident = st->texture && t->gpuhist_xptex_valid && t->gpuhist_xptex_flushes == sink->flushes &&
        gpuhist_trident_xp_texture_blocks(&st->tex, st->texture1 ? &st->tex1 : NULL, block,
                                          GPUHIST_TRIDENT_XP_TEX_BLOCK_WORDS) == (int)GPUHIST_TRIDENT_XP_TEX_BLOCK_WORDS &&
        !memcmp(t->gpuhist_xptex_words, block, sizeof(block));
}
static void xp_texture_sent(tridentContextPtr t, const struct gpuhist_trident_capture *sink,
                            const struct gpuhist_trident_xp_state *st)
{
    if (st->texture_resident) return;
    t->gpuhist_xptex_valid = gpuhist_trident_xp_texture_blocks(&st->tex, st->texture1 ? &st->tex1 : NULL,
                                                               t->gpuhist_xptex_words, GPUHIST_TRIDENT_XP_TEX_BLOCK_WORDS) ==
                             (int)GPUHIST_TRIDENT_XP_TEX_BLOCK_WORDS;
    t->gpuhist_xptex_flushes = sink->flushes;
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
    struct gpuhist_trident_i1_state scene = {0};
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
    /* round 4: lines and points on the XP engine's vendor words and on the Blade engine's RE records
     * (untextured: textured RE lines are not admitted) */
    if ((xp_dma && t->glCtx && gpuhist_trident_xp_scene_state(t, &xp_st)) ||
        (xp_dma && xp_st.fog && !fog_vertices_ready(t)) ||
        /* round 5: XP texture from the TEX0 vertex (x, y, z, w, colour, specular, u0, v0); round 7: lines and
         * points too (tline:, tpoint:); round 8: two units from upstream's TEX1 vertex (format 4: .. u0, v0, u1, v1) */
        (xp_dma && xp_st.texture && t->vertex_format != (xp_st.texture1 ? 4 : 3)) ||
        /* round 6: the Blade RE draws textured lines and points (tline:, tpoint:) from the TEX0 vertex */
        (kind != PRIM_FILL && !xp_dma && !(i1 && !scene_error && (!scene.texture || t->vertex_format == 3)))) {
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
        /* round 4: polygon stipple only on the XP engine's triangles (table 3); it never applies to lines/points */
        (t->glCtx->Polygon.StippleFlag && kind == PRIM_FILL && !xp_dma) ||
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
                 * viewport (trident_state.c tridentCalcViewport) put x + SUBPIXEL_X, h - y + SUBPIXEL_Y here.
                 * Round 4 (point:10.75:10.25, line:4.25:4.75:60.5:40.5 on both ICDs): the window position is
                 * truncated first, so the vendor pixel is (floor x, h - 1 - floor y) = (floor x', ceil y'). */
                v[i].x = floorf(v[i].x - SUBPIXEL_X);
                v[i].y = ceilf(v[i].y - (SUBPIXEL_Y + 1.f));
                if (!(v[i].x >= 0) || !(v[i].y >= 0)) { fallback_kind(t, input, vertices, kind); return; }
            } else if (xp_dma) {
                /* round 6 (lead decision 4): the XP ICD sends a triangle's GL window position minus half a pixel,
                 * y also minus 2^-11 (C:triangle, texquad:: GL (8, 8) -> (7.5, 55.5 - 2^-11) in a 64-row window),
                 * i.e. upstream's (x + SUBPIXEL_X, h - y + SUBPIXEL_Y) less (SUBPIXEL_X + 0.5,
                 * SUBPIXEL_Y + 0.5 + 2^-11) */
                v[i].x -= SUBPIXEL_X + .5f;
                v[i].y -= SUBPIXEL_Y + .5f + GPUHIST_TRIDENT_XP_Y_BIAS;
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
                fallback_kind(t, input, vertices, kind);
                return;
            }
        }
        /* round 6: a Blade point's size (ps: captures, one record per column) */
        /* round 7: an XP point's size too (ps:N,point: on tridicdf.dll, the vendor's grid of one-pixel points) */
        const unsigned line_width = kind == PRIM_LINE ? (unsigned)(t->glCtx->Line._Width + .5f) :
                                    kind == PRIM_POINT && (i1 || xp_dma) ? (unsigned)(t->glCtx->Point._Size + .5f) : 1;
        const int stipple = kind == PRIM_LINE && t->glCtx->Line.StippleFlag;
        if (kind != PRIM_FILL && (!line_width || line_width > GPUHIST_TRIDENT_LINE_WIDTH_MAX ||
                                  (stipple && line_width > 1 && t->gpuhist_line_continue))) {
            /* a continuing pattern cannot be shared by the parallel records of a wide line */
            fallback_kind(t, input, vertices, kind);
            return;
        }
        if (i1 && kind != PRIM_FILL) {
            /* round 4: the Blade RE line/point (VT8601A pp.119-121, the vendor's C:lines/C:points records),
             * built straight into the sink's free space (the builder is all-or-nothing) */
            struct gpuhist_trident_blade_prim pr = {
                .primitive = kind == PRIM_POINT ? TRIDENT_BLADE_POINT : TRIDENT_BLADE_LINE, .width = line_width,
                .flat = kind == PRIM_LINE && t->glCtx->Light.ShadeModel == GL_FLAT, .stipple = (unsigned)stipple,
                .stipple_reset = stipple && !t->gpuhist_line_continue,
                .stipple_factor = stipple ? (unsigned)t->glCtx->Line.StippleFactor : 0,
                .stipple_pattern = stipple ? t->glCtx->Line.StipplePattern : 0};
            for (unsigned i = 0; i < vertices; ++i) {
                pr.x[i] = (int)v[i].x; pr.y[i] = (int)v[i].y; pr.argb[i] = v[i].argb; pr.z[i] = sv[i].z;
                if (scene.texture) { pr.q[i] = sv[i].w; pr.u[i] = sv[i].u; pr.v[i] = sv[i].v; }   /* round 6 */
            }
            if (kind == PRIM_POINT && line_width > 1)   /* round 6: the square of OpenGL 1.1 section 3.3 */
                gpuhist_trident_blade_point_origin(input[0]->tv.x - SUBPIXEL_X, input[0]->tv.y - SUBPIXEL_Y,
                                                   line_width, &pr.x[0], &pr.y[0]);
            int room = sink_room(sink, line_width * GPUHIST_TRIDENT_PRIM_PAIRS, 0);
            int count = room ? room : gpuhist_trident_i1_prim_packet(&target, &scene, &pr, sink->pairs + sink->count,
                                                                     sink->capacity - sink->count);
            if (count == -EOPNOTSUPP) { fallback_kind(t, input, vertices, kind); return; }
            if (count < 0) sink->error = count;
            else {
                sink->count += (unsigned)count;
                if (stipple && count) t->gpuhist_line_continue = 1;
            }
            if (sink->error) _mesa_error(t->glCtx, GL_INVALID_OPERATION, "Trident copied packet refused");
            return;
        }
        struct gpuhist_trident_xp_texcoord tc[4];
        if (xp_dma && xp_st.texture) {
            /* round 5: the levels in the owner's heap (the vendor's texel packing), W = 1 / clip w and s, t as GL
             * gives them (C:persp, tex:) */
            if (gpuhist_trident_xp_texture_resident(t, &xp_st)) { fallback_kind(t, input, vertices, kind); return; }
            for (unsigned i = 0; i < vertices; ++i)
                tc[i] = (struct gpuhist_trident_xp_texcoord){input[i]->v.w, input[i]->v.u0, input[i]->v.v0,
                                                             xp_st.texture1 ? input[i]->v.u1 : 0.f,
                                                             xp_st.texture1 ? input[i]->v.v1 : 0.f};
        }
        if (xp_dma && kind == PRIM_FILL && t->glCtx->Polygon.StippleFlag) {
            /* round 4: the vendor's table 3 (C:stipple, pstip:), loaded once per submission and pattern */
            xp_st.polygon_stipple = 1;
            const unsigned flushes = sink->flushes;
            if (!t->gpuhist_stipple_valid || t->gpuhist_stipple_flushes != flushes ||
                memcmp(t->gpuhist_stipple_rows, t->glCtx->PolygonStipple, sizeof(t->gpuhist_stipple_rows))) {
                uint8_t mask[128];
                for (unsigned r = 0; r < 32; ++r)
                    for (unsigned b = 0; b < 4; ++b) mask[4 * r + b] = (uint8_t)(t->glCtx->PolygonStipple[r] >> (24 - 8 * b));
                /* room for the table and the largest record (a quad, textured in round 5), so no flush separates them */
                int room = sink_room(sink, 0, GPUHIST_TRIDENT_XP_STIPPLE_WORDS + 2 * GPUHIST_TRIDENT_XP_TEX_RECORD_MAX);
                int n = room ? room : gpuhist_trident_xp_stipple_words(mask, sink->words + sink->word_count,
                                                                       sink->word_capacity - sink->word_count);
                if (n < 0) { sink->error = n; _mesa_error(t->glCtx, GL_INVALID_OPERATION, "Trident copied packet refused"); return; }
                sink->word_count += (unsigned)n;
                memcpy(t->gpuhist_stipple_rows, t->glCtx->PolygonStipple, sizeof(t->gpuhist_stipple_rows));
                t->gpuhist_stipple_flushes = sink->flushes;
                t->gpuhist_stipple_valid = 1;
            }
        }
        if (xp_dma && (xp_st.texture || (kind == PRIM_LINE && (stipple || line_width > 1)) ||
                       (kind == PRIM_POINT && line_width > 1))) {
            /* round 4: stippled and wide XP lines (line:..:3:a5c3, slines:, lw: captures): one record per minor
             * offset, the pattern restarted (draw bit 20) where GL restarts it. Round 7 (lw:1..6 x four directions on
             * tridicdf.dll): the XP ICD's offsets in its own coordinates run from -(w >> 1) on an x-major line (along
             * height - 1 - y: w = 2: -1, 0; w = 3: -1..+1) and from -((w + 1) >> 1) on a y-major line (along x: w = 2:
             * -1, 0; w = 3: -2..0), not the Blade ICD's -((w - 1) >> 1) on both.
             * Round 5: textured triangles (a quad as two); round 7 (tline:, tpoint:, ps:N,point:, ps:3,tpoint:):
             * textured lines and points, and points wider than one pixel as the vendor's grid of one-pixel points.
             * Built straight into the sink's free space, all or nothing. */
            const unsigned tex = xp_st.texture;
            if (kind == PRIM_LINE) {
                xp_st.line_stipple = (unsigned)stipple;
                xp_st.stipple_reset = stipple && !t->gpuhist_line_continue;
                xp_st.stipple_factor = stipple ? (unsigned)t->glCtx->Line.StippleFactor : 0;
                xp_st.stipple_pattern = stipple ? t->glCtx->Line.StipplePattern : 0;
            }
            target.depth_cpp = xp_st.z_test ? s->cpp : 0;
            const unsigned records = kind == PRIM_LINE ? line_width : kind == PRIM_FILL && vertices == 4 ? 2u : 1u;
            const float dx = kind == PRIM_LINE ? v[1].x - v[0].x : 0, dy = kind == PRIM_LINE ? v[1].y - v[0].y : 0;
            const int xmajor = fabsf(dx) > fabsf(dy);
            const int first = xmajor ? -(int)(line_width >> 1) : -(int)((line_width + 1) >> 1);
            if (kind == PRIM_LINE)
                for (unsigned k = 0; k < line_width; ++k) {
                    const float off = (float)(first + (int)k);
                    for (unsigned i = 0; i < 2; ++i) {
                        const float c = xmajor ? v[i].y + off : v[i].x + off;
                        if (c < 0 || c > (float)(xmajor ? target.height : target.width)) {
                            fallback_kind(t, input, vertices, kind);
                            return;
                        }
                    }
                }
            struct gpuhist_trident_vertex pv = v[0];
            if (kind == PRIM_POINT) {
                /* the square of OpenGL 1.1 section 3.3, as the vendor's grid places it (ps:N,point: at integer,
                 * half and near-half positions on tridicdf.dll) */
                int px = (int)v[0].x, py = (int)v[0].y;
                if (line_width > 1)
                    gpuhist_trident_blade_point_origin(input[0]->tv.x - SUBPIXEL_X, input[0]->tv.y - SUBPIXEL_Y,
                                                       line_width, &px, &py);
                if (px < 0 || py < 0) { fallback_kind(t, input, vertices, kind); return; }
                pv.x = (float)px; pv.y = (float)py;
            }
            const unsigned need = kind == PRIM_POINT ? GPUHIST_TRIDENT_XP_POINT_GRID_MAX :
                                  records * (tex ? GPUHIST_TRIDENT_XP_TEX_RECORD_MAX : GPUHIST_TRIDENT_XP_RECORD_MAX);
            int room = sink_room(sink, 0, need);
            if (room) { sink->error = room; _mesa_error(t->glCtx, GL_INVALID_OPERATION, "Trident copied packet refused"); return; }
            const unsigned start = sink->word_count;
            /* round 6: the blocks once per texture state and submission (the room above is for every record with blocks) */
            const unsigned was_valid = t->gpuhist_xptex_valid, was_flushes = t->gpuhist_xptex_flushes;
            uint32_t was_words[GPUHIST_TRIDENT_XP_TEX_BLOCK_WORDS];
            memcpy(was_words, t->gpuhist_xptex_words, sizeof(was_words));
            if (tex) xp_texture_mark(t, sink, &xp_st);
            const unsigned order[2][3] = {{0, 1, vertices - 1}, {1, 2, 3}};
            for (unsigned k = 0; k < records; ++k) {
                struct gpuhist_trident_vertex tv[3];
                struct gpuhist_trident_xp_texcoord tt[3];
                uint8_t tf[3];
                uint32_t *dst = sink->words + sink->word_count;
                const unsigned cap = sink->word_capacity - sink->word_count;
                int n;
                if (kind == PRIM_FILL) {
                    for (unsigned i = 0; i < 3; ++i) { tv[i] = v[order[k][i]]; tt[i] = tc[order[k][i]]; tf[i] = fog[order[k][i]]; }
                    n = gpuhist_trident_xp_tex_words(&target, &xp_st, tv, tt, xp_st.fog ? tf : NULL, dst, cap);
                } else if (kind == PRIM_POINT) {
                    n = gpuhist_trident_xp_point_grid_words(&target, &xp_st, &pv, tex ? tc : NULL,
                                                            xp_st.fog ? fog : NULL, line_width, dst, cap);
                } else {
                    const float off = (float)(first + (int)k);
                    for (unsigned i = 0; i < 2; ++i) {
                        tv[i] = v[i];
                        if (line_width > 1) { if (xmajor) tv[i].y += off; else tv[i].x += off; }
                    }
                    n = tex ? gpuhist_trident_xp_tex_prim_words(&target, &xp_st, TRIDENT_XP_LINE, tv, tc,
                                                                xp_st.fog ? fog : NULL, dst, cap)
                            : gpuhist_trident_xp_prim_words(&target, &xp_st, TRIDENT_XP_LINE, tv,
                                                            xp_st.fog ? fog : NULL, dst, cap);
                }
                if (n > 0 && tex) { xp_texture_sent(t, sink, &xp_st); xp_st.texture_resident = 1; }
                if (n < 0) {
                    sink->word_count = start;   /* all or nothing */
                    t->gpuhist_xptex_valid = was_valid;   /* nothing of this primitive stays in the sink */
                    t->gpuhist_xptex_flushes = was_flushes;
                    memcpy(t->gpuhist_xptex_words, was_words, sizeof(was_words));
                    if (n == -EOPNOTSUPP || n == -EINVAL) { fallback_kind(t, input, vertices, kind); return; }
                    sink->error = n;
                    _mesa_error(t->glCtx, GL_INVALID_OPERATION, "Trident copied packet refused");
                    return;
                }
                sink->word_count += (unsigned)n;
            }
            if (stipple) t->gpuhist_line_continue = 1;
            return;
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

/* ---- fx-tridentxp round 5: the render-stage hook for strips and fans -------------------------------------------
 * Mesa's render stage (tnl/t_vb_rendertmp.h, upstream's trident_render_tab_verts) breaks a GL_TRIANGLE_STRIP or
 * GL_TRIANGLE_FAN into independent triangles before the CiukiOS slots see them. The wrappers below, installed in
 * that table (build.py, PATCHES.md "Round 17e"), send each run of up to STRIP_CHUNK vertices as ONE engine strip
 * record (Blade: VT8601A p.117 working-vertex continuations; XP: the vendor's 0x7081/0x3881 words, stripn:/fann:)
 * when the state is one those records express: untextured Blade or XP (textured on the XP), smooth shading, no
 * polygon stipple, one window rectangle at the origin. A chunk they cannot take is drawn triangle by triangle
 * through upstream's slots exactly as before; correctness is unchanged, only the stream is shorter. */
#define STRIP_CHUNK 32u
static int application_strip(tridentContextPtr t, const tridentVertex *const in[], unsigned n, unsigned fan)
{
    GLcontext *ctx = t->glCtx;
    struct gpuhist_trident_capture *sink = (void *)t->tridentScreen->mmio.map;
    TRIDENTDRIPtr record = t->driScreen ? t->driScreen->pDevPriv : NULL;
    if (!ctx || !sink || sink->error || t->gpuhist_cpu.error || !record || n < 4 || n > STRIP_CHUNK) return -1;
    const int i1 = gpuhist_trident_blade_device(record->deviceID);
    const int xp = !i1 && sink->words && gpuhist_trident_xp_device(record->deviceID);
    struct gpuhist_trident_i1_state scene;
    struct gpuhist_trident_xp_state xs;
    struct gl_texture_object *scene_texture = NULL;
    unsigned depth_cpp = 0;
    if ((!i1 && !xp) || ctx->Light.ShadeModel != GL_SMOOTH || ctx->Polygon.StippleFlag || ctx->Stencil.Enabled ||
        ctx->Color.ColorLogicOpEnabled || ctx->Scissor.Enabled || !ctx->DrawBuffer ||
        ctx->DrawBuffer->_NumColorDrawBuffers[0] != 1 || ctx->Color.ColorMask[0] != 0xff ||
        ctx->Color.ColorMask[1] != 0xff || ctx->Color.ColorMask[2] != 0xff || ctx->Color.ColorMask[3] != 0xff)
        return -1;
    /* round 6: textured Blade strips too (the TEX0 vertex, the texture resident in the owner's heap); Blade fog stays
     * untextured (the vendor's CPU fog blends the vertex colour, which GL_MODULATE cannot express) */
    if (i1 && (gpuhist_trident_scene_state(t, &scene, &scene_texture, &depth_cpp) ||
               (ctx->Fog.Enabled && (!fog_vertices_ready(t) || scene.texture)) ||
               (scene.texture ? t->vertex_format != 3 || !scene_texture ||
                                gpuhist_trident_scene_texture(t, scene_texture, &scene)
                              : t->vertex_format != 1 && t->vertex_format != 2)))
        return -1;
    if (xp && (gpuhist_trident_xp_scene_state(t, &xs) || (xs.fog && !fog_vertices_ready(t)) ||
               (xs.texture && (t->vertex_format != (xs.texture1 ? 4 : 3) || gpuhist_trident_xp_texture_resident(t, &xs)))))
        return -1;
    const unsigned buffer = ctx->DrawBuffer->_ColorDrawBufferMask[0];
    tridentScreenPtr s = t->tridentScreen;
    __DRIdrawablePrivate *d = t->driDrawable;
    if ((buffer != BUFFER_BIT_FRONT_LEFT && buffer != BUFFER_BIT_BACK_LEFT) || !d || d->x || d->y || d->w <= 0 ||
        d->h <= 0 || d->w > (int)s->width || d->h > (int)s->height || d->numClipRects != 1 || !d->pClipRects ||
        d->pClipRects[0].x1 || d->pClipRects[0].y1 || d->pClipRects[0].x2 != d->w || d->pClipRects[0].y2 != d->h ||
        t->driScreen->fbSize <= 0 || !ctx->Visual.rgbMode)
        return -1;
    struct gpuhist_trident_target target = {
        .device = record->deviceID, .width = s->width, .height = s->height,
        .pitch_pixels = buffer == BUFFER_BIT_FRONT_LEFT ? s->frontPitch : s->backPitch, .cpp = s->cpp,
        .offset = buffer == BUFFER_BIT_FRONT_LEFT ? s->frontOffset : s->backOffset,
        .depth_offset = s->depthOffset, .depth_pitch_pixels = s->depthPitch,
        .framebuffer_bytes = t->driScreen->fbSize, .x2 = s->width, .y2 = s->height,
        .depth_cpp = i1 ? depth_cpp : (xs.z_test ? s->cpp : 0),
        .texture_offset = t->gpuhist_cpu.texture_offset, .texture_bytes = t->gpuhist_cpu.texture_bytes};
    const int ztest = i1 ? (int)scene.z_test : (int)xs.z_test;
    float zscale = 1.f;   /* as application_primitive_kind: the viewport's real depth scale, normalised to [0,1] */
    if (ztest && ctx->DrawBuffer->_DepthMaxF > 0) {
        const float window = ctx->Viewport._WindowMap.m[MAT_SZ];
        const float ratio = window != 0 && t->hw_viewport[MAT_SZ] != 0 ? t->hw_viewport[MAT_SZ] / window : 1.f;
        zscale = 1.f / (ratio * ctx->DrawBuffer->_DepthMaxF);
    }
    const unsigned colour_word = t->vertex_format == 1 ? 3 : 4;
    struct gpuhist_trident_vertex v[STRIP_CHUNK];
    struct gpuhist_trident_xp_texcoord tc[STRIP_CHUNK];
    uint8_t fog[STRIP_CHUNK];
    /* round 6 (lead decision 4): XP triangles at the vendor's positions, half a pixel below GL's */
    const float shift_x = xp ? SUBPIXEL_X + .5f : 0.f, shift_y = xp ? SUBPIXEL_Y + .5f + GPUHIST_TRIDENT_XP_Y_BIAS : 0.f;
    for (unsigned i = 0; i < n; ++i) {
        float z = ztest ? in[i]->tv.z * zscale : 0.f;
        v[i] = (struct gpuhist_trident_vertex){in[i]->tv.x - shift_x, in[i]->tv.y - shift_y,
                                               z < 0 ? 0 : z > 1 ? 1 : z, in[i]->ui[colour_word]};
        if (i1 && ctx->Fog.Enabled) v[i].argb = blade_fogged(ctx, v[i].argb, vertex_fog(t, in[i]));
        fog[i] = xp && xs.fog ? (uint8_t)vertex_fog(t, in[i]) : 0;
        if (xp && xs.texture)
            tc[i] = (struct gpuhist_trident_xp_texcoord){in[i]->v.w, in[i]->v.u0, in[i]->v.v0,
                                                         xs.texture1 ? in[i]->v.u1 : 0.f, xs.texture1 ? in[i]->v.v1 : 0.f};
    }
    int count;
    if (xp) {
        const unsigned need = GPUHIST_TRIDENT_XP_TEX_RECORD_MAX + (n - 3) * 11;   /* round 8: 10-word vertices */
        if (sink_room(sink, 0, need)) return -1;
        xp_texture_mark(t, sink, &xs);   /* round 6: the blocks once per texture state and submission */
        count = xs.texture ?
            gpuhist_trident_xp_tex_strip_words(&target, &xs, v, tc, xs.fog ? fog : NULL, n, fan,
                                               sink->words + sink->word_count, sink->word_capacity - sink->word_count) :
            gpuhist_trident_xp_strip_words(&target, &xs, v, xs.fog ? fog : NULL, n, fan,
                                           sink->words + sink->word_count, sink->word_capacity - sink->word_count);
        if (count > 0) { sink->word_count += (unsigned)count; if (xs.texture) xp_texture_sent(t, sink, &xs); }
    } else {
        struct gpuhist_trident_scene_vertex sv[STRIP_CHUNK];
        const struct gl_texture_image *img = scene.texture ? scene_texture->Image[0][0] : NULL;
        for (unsigned i = 0; i < n; ++i) {
            sv[i] = (struct gpuhist_trident_scene_vertex){v[i].x, v[i].y, v[i].z, v[i].argb, 1, 0, 0};
            if (img) {   /* TEX0 emitter: x, y, z, w (1/clip w), colour, specular, u0, v0 (as the triangle slots) */
                sv[i].w = in[i]->v.w;
                sv[i].u = in[i]->v.u0 * (float)img->Width;
                sv[i].v = in[i]->v.v0 * (float)img->Height;
            }
        }
        /* perspective only when 1/w varies across the run (as application_primitive_kind per triangle) */
        scene.perspective = 0;
        for (unsigned i = 1; img && i < n; ++i)
            if (fabsf(sv[i].w - sv[0].w) > 1e-6f * fabsf(sv[0].w)) scene.perspective = 1;
        if (sink_room(sink, 48 + (n - 3) * 8, 0)) return -1;
        count = gpuhist_trident_i1_strip_packet(&target, &scene, sv, n, fan, sink->pairs + sink->count,
                                                sink->capacity - sink->count);
        if (count > 0) sink->count += (unsigned)count;
    }
    return count > 0 ? 0 : -1;   /* refused (or a degenerate first triangle): upstream's per-triangle slots draw it */
}

/* One GL strip or fan: runs of at most STRIP_CHUNK vertices. A strip run covers vertices a..b-1 and the next starts
 * at b - 2 (an even offset, so the overlap repeats exactly GL's next triangle); a fan run is the fan's first vertex
 * with vertices a..b, the next run starting at b. */
static void gpuhist_trident_render_strip(GLcontext *ctx, GLuint start, GLuint count, unsigned fan, const GLuint *elt)
{
    tridentContextPtr tmesa = TRIDENT_CONTEXT(ctx);
    /* round 6: indexed strips and fans (upstream's trident_render_tab_elts, ELT(x) = elt[x]) */
#define STRIP_VERT(j) VERT((elt ? elt[j] : (j)))   /* upstream VERT(x) does not parenthesise x */
    const GLuint shift = tmesa->vertex_stride_shift;
    const char *tridentverts = (char *)tmesa->verts;
    const tridentVertex *in[STRIP_CHUNK];
    tridentRenderPrimitive(ctx, fan ? GL_TRIANGLE_FAN : GL_TRIANGLE_STRIP);
    for (GLuint a = fan ? start + 1 : start; fan ? a + 1 < count : a + 2 < count;) {
        GLuint b;
        unsigned n = 0;
        if (fan) {
            b = count - 1 - a + 2 > STRIP_CHUNK ? a + STRIP_CHUNK - 2 : count - 1;
            in[n++] = STRIP_VERT(start);
            for (GLuint j = a; j <= b; ++j) in[n++] = STRIP_VERT(j);
        } else {
            b = count - a > STRIP_CHUNK ? a + STRIP_CHUNK : count;
            for (GLuint j = a; j < b; ++j) in[n++] = STRIP_VERT(j);
        }
        if (n < 4 || application_strip(tmesa, in, n, fan)) {
            for (unsigned k = 2; k < n; ++k) {   /* upstream's order (tnl/t_vb_rendertmp.h render_tri_strip/fan) */
                const unsigned parity = fan ? 0 : (a - start + k) & 1;
                trident_draw_triangle(tmesa, (tridentVertex *)in[fan ? 0 : k - 2 + parity],
                                      (tridentVertex *)in[fan ? k - 1 : k - 1 - parity], (tridentVertex *)in[k]);
            }
        }
        if (fan) { if (b + 1 >= count) break; a = b; }
        else { if (b >= count) break; a = b - 2; }
    }
#undef STRIP_VERT
}
static void gpuhist_trident_render_tri_strip_verts(GLcontext *ctx, GLuint start, GLuint count, GLuint flags)
{
    (void)flags;
    gpuhist_trident_render_strip(ctx, start, count, 0, NULL);
}
static void gpuhist_trident_render_tri_fan_verts(GLcontext *ctx, GLuint start, GLuint count, GLuint flags)
{
    (void)flags;
    gpuhist_trident_render_strip(ctx, start, count, 1, NULL);
}
static void gpuhist_trident_render_tri_strip_elts(GLcontext *ctx, GLuint start, GLuint count, GLuint flags)
{
    (void)flags;
    gpuhist_trident_render_strip(ctx, start, count, 0, TNL_CONTEXT(ctx)->vb.Elts);
}
static void gpuhist_trident_render_tri_fan_elts(GLcontext *ctx, GLuint start, GLuint count, GLuint flags)
{
    (void)flags;
    gpuhist_trident_render_strip(ctx, start, count, 1, TNL_CONTEXT(ctx)->vb.Elts);
}
static void gpuhist_trident_hook_strips(tnl_render_func *verts, tnl_render_func *elts)
{
    verts[GL_TRIANGLE_STRIP] = gpuhist_trident_render_tri_strip_verts;
    verts[GL_TRIANGLE_FAN] = gpuhist_trident_render_tri_fan_verts;
    elts[GL_TRIANGLE_STRIP] = gpuhist_trident_render_tri_strip_elts;   /* round 6: glDrawElements */
    elts[GL_TRIANGLE_FAN] = gpuhist_trident_render_tri_fan_elts;
}

/* fx-tridentxp round 4: glClear as Trident's ICDs do it (Blade: the fill, C:clear/C:cleardepth/clearsc:; XP: the
 * 2D solid fill through the command DMA, the same sequence as upstream's tridentDDClear, trident_state.c), for
 * the front/back colour with every channel enabled and the 16-bit Z (both engines) or 32-bit Z (XP). The rest
 * (masked colour, stencil, a Z the engines do not fill, an unexpected drawable) is Mesa's _swrast_Clear. */
static uint32_t clear_colour(GLcontext *ctx, unsigned cpp)
{
    unsigned c[4];
    for (unsigned q = 0; q < 4; ++q) {
        GLfloat f = ctx->Color.ClearColor[q];
        f = f < 0 ? 0 : f > 1 ? 1 : f;
        c[q] = (unsigned)(f * (cpp == 4 ? 255.f : q == 1 ? 63.f : 31.f) + .5f);   /* clearsc: rounding */
    }
    return cpp == 4 ? (uint32_t)c[3] << 24 | c[0] << 16 | c[1] << 8 | c[2] : c[0] << 11 | c[1] << 5 | c[2];
}
void gpuhist_trident_clear(GLcontext *ctx, GLbitfield mask)
{
    tridentContextPtr t = TRIDENT_CONTEXT(ctx);
    struct gpuhist_trident_capture *sink = t && t->tridentScreen ? (void *)t->tridentScreen->mmio.map : NULL;
    TRIDENTDRIPtr record = t && t->driScreen ? t->driScreen->pDevPriv : NULL;
    const int blade = record && gpuhist_trident_blade_device(record->deviceID);
    const int xp = record && gpuhist_trident_xp_device(record->deviceID) && sink && sink->words;
    __DRIdrawablePrivate *d = t ? t->driDrawable : NULL;
    tridentScreenPtr s = t ? t->tridentScreen : NULL;
    GLbitfield hw = 0;
    if ((blade || xp) && sink && !sink->error && !t->gpuhist_cpu.error && d && !d->x && !d->y && d->w > 0 && d->h > 0 &&
        d->w <= (int)s->width && d->h <= (int)s->height && d->numClipRects == 1 && d->pClipRects &&
        !d->pClipRects[0].x1 && !d->pClipRects[0].y1 && d->pClipRects[0].x2 == d->w && d->pClipRects[0].y2 == d->h &&
        ctx->DrawBuffer && t->driScreen->fbSize > 0) {
        if (ctx->Color.ColorMask[0] && ctx->Color.ColorMask[1] && ctx->Color.ColorMask[2] && ctx->Color.ColorMask[3] &&
            (s->cpp == 2 || s->cpp == 4))
            hw |= mask & (BUFFER_BIT_FRONT_LEFT | BUFFER_BIT_BACK_LEFT);
        /* round 9: the engine fills R5G6B5; the 5:5:5 front plane is cleared by _swrast_Clear through the spans */
        if (gpuhist_trident_front_is_x1r5g5b5()) hw &= ~(GLbitfield)BUFFER_BIT_FRONT_LEFT;
        struct gl_renderbuffer *z = ctx->DrawBuffer->Attachment[BUFFER_DEPTH].Renderbuffer;
        /* round 5 (lead decision 1): the 16-bit Z and the 24-bit Z in a 32-bit word, in the vendors' encodings
         * (Blade: (1 - z) x 0xffffff | 0x80000000; XP: z x 0xffffffff), which trident_span.c also uses */
        if ((mask & BUFFER_BIT_DEPTH) && ctx->Depth.Mask && z &&
            (z->InternalFormat == GL_DEPTH_COMPONENT16 || z->InternalFormat == GL_DEPTH_COMPONENT24))
            hw |= BUFFER_BIT_DEPTH;
    }
    const int x1 = ctx->DrawBuffer ? ctx->DrawBuffer->_Xmin : 0, x2 = ctx->DrawBuffer ? ctx->DrawBuffer->_Xmax : 0;
    const int y1 = ctx->DrawBuffer ? ctx->DrawBuffer->_Ymin : 0, y2 = ctx->DrawBuffer ? ctx->DrawBuffer->_Ymax : 0;
    if (hw && (x2 <= x1 || y2 <= y1)) { mask &= ~hw; hw = 0; }   /* an empty scissor box clears nothing */
    if (hw) {
        const unsigned dh = (unsigned)d->h;
        /* GL rows y1..y2-1 (bottom up) are rows dh - y2 .. dh - 1 - y1 of the drawable (C:clearsc) */
        const unsigned top = dh - (unsigned)y2, bottom = dh - 1u - (unsigned)y1;
        struct gpuhist_trident_target target = {
            .device = record->deviceID, .width = s->width, .height = s->height, .cpp = s->cpp,
            .depth_offset = s->depthOffset, .depth_pitch_pixels = s->depthPitch,
            .depth_cpp = (mask & hw & BUFFER_BIT_DEPTH) ? (ctx->DrawBuffer->Attachment[BUFFER_DEPTH].Renderbuffer->
                                                           InternalFormat == GL_DEPTH_COMPONENT16 ? 2 : 4) : 0,
            .framebuffer_bytes = t->driScreen->fbSize, .x2 = s->width, .y2 = s->height};
        static const GLbitfield bits[3] = {BUFFER_BIT_FRONT_LEFT, BUFFER_BIT_BACK_LEFT, BUFFER_BIT_DEPTH};
        for (unsigned i = 0; i < 3 && !sink->error; ++i) {
            if (!(hw & bits[i])) continue;
            const unsigned depth = bits[i] == BUFFER_BIT_DEPTH;
            target.offset = bits[i] == BUFFER_BIT_BACK_LEFT ? s->backOffset : s->frontOffset;
            target.pitch_pixels = bits[i] == BUFFER_BIT_BACK_LEFT ? s->backPitch : s->frontPitch;
            GLfloat zc = (GLfloat)ctx->Depth.Clear;
            zc = zc < 0 ? 0 : zc > 1 ? 1 : zc;
            /* Z: the vendors truncate (clearsc: 0.5 -> 0x7fff7fff, 0x7fffffff); 16-bit Z replicated. Round 5, -z=24
             * clearsc: on tridicdp.dll (0.5 -> 0x807fffff) and -bpp=32 on tridicdf.dll (0.5 -> 0x7fffffff). */
            const uint32_t z16 = (uint32_t)(zc * 65535.f);
            const uint32_t z32 = blade ? (uint32_t)((1.0 - (double)zc) * 16777215.0) | 0x80000000u
                                       : (uint32_t)((double)zc * 4294967295.0);
            const uint32_t value = !depth ? clear_colour(ctx, s->cpp) : target.depth_cpp == 4 ? z32 : z16 << 16 | z16;
            int n;
            if (blade) {
                n = sink_room(sink, 6, 0);
                if (!n) n = gpuhist_trident_i1_fill_packet(&target, depth, depth && target.depth_cpp == 2 ? z16 :
                                                           value, (unsigned)x1, top, (unsigned)x2 - 1u, bottom,
                                                           sink->pairs + sink->count, sink->capacity - sink->count);
                if (n > 0) sink->count += (unsigned)n;
            } else {
                n = sink_room(sink, 0, GPUHIST_TRIDENT_XP_FILL_WORDS);
                if (!n) n = gpuhist_trident_xp_fill_words(&target, depth, value, (unsigned)x1, top,
                                                          (unsigned)(x2 - x1), bottom - top + 1u,
                                                          sink->words + sink->word_count,
                                                          sink->word_capacity - sink->word_count);
                if (n > 0) sink->word_count += (unsigned)n;
            }
            if (n < 0) {
                if (n == -EINVAL || n == -EOPNOTSUPP) continue;   /* left to the software clear below */
                sink->error = n;
                _mesa_error(ctx, GL_INVALID_OPERATION, "Trident copied packet refused");
                return;
            }
            mask &= ~bits[i];
        }
    }
    if (mask) _swrast_Clear(ctx, mask);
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
