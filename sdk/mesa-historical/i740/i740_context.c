/* SPDX-License-Identifier: MIT
 * CiukiOS addition: the Intel740 renderer in Mesa 6.5.3. See i740_context.h
 * and PATCHES.md. */
#include "glheader.h"
#include "context.h"
#include "macros.h"
#include "colormac.h"
#include "imports.h"
#include "texformat.h"
#include "texstore.h"
#include "teximage.h"
#include "texobj.h"
#include "extensions.h"
#include "framebuffer.h"
#include "swrast/swrast.h"
#include "swrast_setup/swrast_setup.h"
#include "vbo/vbo.h"
#include "tnl/tnl.h"
#include "tnl/t_context.h"
#include "tnl/t_pipeline.h"
#include "tnl/t_vertex.h"
#include "drivers/common/driverfuncs.h"
#include "i740_context.h"
#include "i740_hw.h"

#define I740_STREAM_DWORDS 8192u
#define I740_STREAM_SLACK 512u          /* the largest single instruction we emit */
#define I740_TEX_PAGE 4096u            /* Intel's AGP texture allocations are page-rounded (0x1000A3B7) */
#define I740_MAX_LEVELS 11u
#define I740_KERNEL_ENOMEM (-12)        /* the kernel's ENOMEM, as every device error (sdk/mesa/device.c) */

struct i740_context;
struct i740_texheap;
/* fx-i740 round 5: a texture's place in the device's texture memory, managed
 * as Intel's raster layer manages it (gfxgldev.dll PV4.0; addresses in
 * docs/design/i740-3d-commands.md "Texture memory management"). */
struct i740_texture {
    GLboolean dirty;
    struct gl_texture_object *obj;      /* its GL object: Priority */
    struct i740_texheap *heap;          /* resident there, NULL when not resident */
    struct i740_texture *prev, *next;   /* the heap's resident textures in address order */
    GLuint order;                       /* Intel's list position among equal priorities (creation, reprioritisation) */
    struct i740_context *stream_ctx;    /* the context whose stream last referenced it */
    GLuint stream;                      /* that context's stream serial then */
    unsigned format, layout, levels, log2_long, log2_short;
    uint32_t offset[I740_MAX_LEVELS];
    uint32_t bytes, block;              /* texel bytes; the page-rounded allocation */
};
/* The AGP texture range of one device (shared by its contexts, as Intel's
 * texture list is process-wide: gfxgldev 0x1001C2A0). */
struct i740_texheap {
    struct i740_texheap *next_heap;
    void *key;
    unsigned refs;
    uint32_t bytes;
    struct i740_texture *resident;      /* address order */
    uint8_t *written;                   /* pages an upload has reached (backed by the kernel and the device) */
    unsigned evictions, refusals;
};
static struct i740_texheap *heaps;
static GLuint texture_order;

struct i740_context {
    GLcontext *gl;
    struct i740_target target;
    struct i740_transport transport;
    uint32_t stream[I740_STREAM_DWORDS];
    struct i740_emit emit;
    uint16_t hw[I740_NREGS];            /* registers as the stream last left them */
    GLboolean hw_known, buffers_sent;
    uint32_t colour_offset;
    struct i740_texheap *heap;          /* fx-i740 round 5: the device's texture memory */
    GLuint serial;                      /* streams flushed so far */
    GLfloat hw_viewport[16];
    struct tnl_attr_map attrs[8];
    GLuint attr_count, vertex_dwords;
    GLboolean fallback;
    GLuint fallback_reasons;
    GLenum render_prim;
    struct i740_texture *bound;
    struct i740_stats stats;
    /* fx-i740 round 6: the bound texture's palette (GL_EXT_paletted_texture),
     * converted for the bulk load sent before its texture record */
    uint16_t palette[256];
    unsigned palette_entries, palette_format;
};

#define I740_CONTEXT(ctx) ((struct i740_context *)(ctx)->DriverCtx)

/* ------------------------------------------------------------------ */
/* stream                                                             */
/* ------------------------------------------------------------------ */
static void flush_stream(struct i740_context *c)
{
    int e;
    if (!c->emit.n) return;
    if (c->emit.overflow) {
        c->stats.error = -1;
        _mesa_error(c->gl, GL_OUT_OF_MEMORY, "i740 stream overflow");
    } else {
        e = c->transport.submit(c->transport.ctx, c->stream, c->emit.n);
        if (e) {
            c->stats.error = e;
            _mesa_error(c->gl, GL_INVALID_OPERATION, "i740 stream refused (%d)", e);
        } else {
            c->stats.streams++;
            c->stats.dwords += c->emit.n;
        }
    }
    i740_emit_init(&c->emit, c->stream, I740_STREAM_DWORDS);
    c->serial++;
}

/* Room for `dwords` more; a new stream inherits the kernel's verified state. */
static void make_room(struct i740_context *c, unsigned dwords)
{
    if (c->emit.n + dwords + I740_STREAM_SLACK > I740_STREAM_DWORDS) flush_stream(c);
}

/* ------------------------------------------------------------------ */
/* state                                                              */
/* ------------------------------------------------------------------ */
static unsigned cmp_func(GLenum f)
{
    switch (f) {
    case GL_NEVER: return I740_CMP_NEVER; case GL_LESS: return I740_CMP_LESS;
    case GL_EQUAL: return I740_CMP_EQUAL; case GL_LEQUAL: return I740_CMP_LEQUAL;
    case GL_GREATER: return I740_CMP_GREATER; case GL_NOTEQUAL: return I740_CMP_NOTEQUAL;
    case GL_GEQUAL: return I740_CMP_GEQUAL; default: return I740_CMP_ALWAYS;
    }
}
/* With no destination alpha the vendor driver substitutes DST_ALPHA by ONE and
 * ONE_MINUS_DST_ALPHA / SRC_ALPHA_SATURATE by ZERO (docs: State registers). */
static unsigned blend_factor(GLenum f)
{
    switch (f) {
    case GL_ZERO: return I740_BF_ZERO; case GL_ONE: return I740_BF_ONE;
    case GL_SRC_COLOR: return I740_BF_SRCCOLOR; case GL_ONE_MINUS_SRC_COLOR: return I740_BF_INVSRCCOLOR;
    case GL_SRC_ALPHA: return I740_BF_SRCALPHA; case GL_ONE_MINUS_SRC_ALPHA: return I740_BF_INVSRCALPHA;
    case GL_DST_ALPHA: return I740_BF_ONE; case GL_ONE_MINUS_DST_ALPHA: return I740_BF_ZERO;
    case GL_DST_COLOR: return I740_BF_DSTCOLOR; case GL_ONE_MINUS_DST_COLOR: return I740_BF_INVDSTCOLOR;
    case GL_SRC_ALPHA_SATURATE: return I740_BF_ZERO;
    default: return 0;
    }
}

enum {
    FB_TEXTURE = 1, FB_BLEND = 2, FB_STATE = 4, FB_DRAWBUFFER = 8, FB_TEXFORMAT = 16
};

static void set_fallback(struct i740_context *c, GLuint reasons);

/* Computes every register from the GL state; returns the fallback reasons. */
static GLuint compute_registers(struct i740_context *c, uint16_t *r)
{
    GLcontext *ctx = c->gl;
    GLuint fb = 0;
    memcpy(r, i740_default_regs, sizeof(i740_default_regs));
    r[I740_R_DITHER] = ctx->Color.DitherFlag ? 0x000f : 0;
    if (ctx->Depth.Test) {
        r[I740_R_ZTEST] = 1;
        r[I740_R_ZMODE] = ctx->Depth.Mask ? 3 : 2;
        r[I740_R_ZFUNC] = (uint16_t)cmp_func(ctx->Depth.Func);
    }
    if (ctx->Color.AlphaEnabled) {
        GLubyte ref;
        r[I740_R_ATEST] = 1;
        r[I740_R_AFUNC] = (uint16_t)cmp_func(ctx->Color.AlphaFunc);
        CLAMPED_FLOAT_TO_UBYTE(ref, ctx->Color.AlphaRef);
        r[I740_R_AREF] = ref;
    }
    if (ctx->Color.BlendEnabled) {
        unsigned s = blend_factor(ctx->Color.BlendSrcRGB), d = blend_factor(ctx->Color.BlendDstRGB);
        if (!s || !d || ctx->Color.BlendEquationRGB != GL_FUNC_ADD ||
            ctx->Color.BlendSrcRGB != ctx->Color.BlendSrcA || ctx->Color.BlendDstRGB != ctx->Color.BlendDstA)
            fb |= FB_BLEND;
        r[I740_R_BLEND] = 1;
        r[I740_R_SRCBLEND] = (uint16_t)(s ? s : I740_BF_ONE);
        r[I740_R_DSTBLEND] = (uint16_t)(d ? d : I740_BF_ZERO);
    }
    if (ctx->Fog.Enabled) r[I740_R_FOG] = 1;
    /* fx-i740 round 5: OpenGL's colour sum (separate specular, EXT_secondary_color)
     * is Direct3D's specular add: Intel's HAL maps D3DRENDERSTATE_SPECULARENABLE to
     * register 08 (gfxdd32 0xB00BF434) and the chip adds the vertex specular RGB
     * (dword 5) after the texture blend (D3DPSHADECAPS_SPECULARGOURAUDRGB) */
    if (NEED_SECONDARY_COLOR(ctx)) r[I740_R_SPECULAR] = 1;
    if (ctx->Polygon.StippleFlag) r[I740_R_STIPPLE] = 1;
    if (ctx->Texture._EnabledUnits) {
        const struct gl_texture_unit *u = &ctx->Texture.Unit[0];
        const struct gl_texture_object *t = u->_Current;
        if ((ctx->Texture._EnabledUnits & ~1u) || u->_ReallyEnabled != TEXTURE_2D_BIT || !t)
            fb |= FB_TEXTURE;
        else {
            GLenum mn = t->MinFilter;
            r[I740_R_TEXTURE] = 1;
            r[I740_R_ADDRU] = t->WrapS == GL_REPEAT ? I740_ADDR_WRAP : I740_ADDR_CLAMP;
            r[I740_R_ADDRV] = t->WrapT == GL_REPEAT ? I740_ADDR_WRAP : I740_ADDR_CLAMP;
            r[I740_R_MAGF] = t->MagFilter == GL_LINEAR ? I740_FILT_LINEAR : I740_FILT_NEAREST;
            r[I740_R_MINF] = mn == GL_NEAREST ? I740_FILT_NEAREST : mn == GL_LINEAR ? I740_FILT_LINEAR :
                             (mn == GL_NEAREST_MIPMAP_NEAREST || mn == GL_NEAREST_MIPMAP_LINEAR) ? I740_FILT_MIP_NEAREST :
                             I740_FILT_MIP_LINEAR;
            if (mn == GL_NEAREST_MIPMAP_LINEAR || mn == GL_LINEAR_MIPMAP_LINEAR) {
                r[I740_R_MIPMODE] = 0; r[I740_R_MIPAUX] = 0x70;
            }
            /* fx-i740 round 6: GL_EXT_texture_lod_bias (and OpenGL 1.4's
             * per-object bias) on register 13, as Intel's HAL wires
             * D3DRENDERSTATE_MIPMAPLODBIAS (gfxdd32 0xB00BFA6A: ftol(16 x),
             * clamped to -64..63): 1/16 level on top of the GL layer's base,
             * -16 for linear mip filters and -8 otherwise */
            r[I740_R_MIPAUX] = i740_lod_bias(r[I740_R_MIPAUX] == 0x70 ? -16 : -8, u->LodBias + t->LodBias);
            if ((t->WrapS != GL_REPEAT && t->WrapS != GL_CLAMP && t->WrapS != GL_CLAMP_TO_EDGE) ||
                (t->WrapT != GL_REPEAT && t->WrapT != GL_CLAMP && t->WrapT != GL_CLAMP_TO_EDGE))
                fb |= FB_TEXTURE;
            switch (u->EnvMode) {
            case GL_MODULATE: r[I740_R_TEXBLEND] = I740_TB_MODULATE; break;
            case GL_DECAL: r[I740_R_TEXBLEND] = I740_TB_DECAL; break;
            case GL_REPLACE: r[I740_R_TEXBLEND] = I740_TB_REPLACE; break;
            default: fb |= FB_TEXTURE; /* GL_BLEND/ADD: no observed hardware mode */
            }
        }
    }
    /* features the observed grammar has no register for */
    if (ctx->Color.ColorLogicOpEnabled || ctx->Stencil.Enabled || ctx->Line.StippleFlag ||
        ctx->Polygon.FrontMode != GL_FILL || ctx->Polygon.BackMode != GL_FILL ||
        ctx->Light.Model.TwoSide || ctx->Polygon.OffsetFill || ctx->Line.SmoothFlag ||
        ctx->Point.SmoothFlag || ctx->Polygon.SmoothFlag || ctx->Line.Width != 1.0F ||
        ctx->Point._Size != 1.0F ||
        !ctx->Color.ColorMask[RCOMP] || !ctx->Color.ColorMask[GCOMP] || !ctx->Color.ColorMask[BCOMP])
        fb |= FB_STATE;
    if (!ctx->DrawBuffer || ctx->DrawBuffer->_NumColorDrawBuffers[0] != 1 ||
        (ctx->DrawBuffer->_ColorDrawBufferMask[0] != BUFFER_BIT_FRONT_LEFT &&
         ctx->DrawBuffer->_ColorDrawBufferMask[0] != BUFFER_BIT_BACK_LEFT))
        fb |= FB_DRAWBUFFER;
    return fb;
}

static void emit_buffers(struct i740_context *c)
{
    GLcontext *ctx = c->gl;
    uint32_t colour = ctx->DrawBuffer && ctx->DrawBuffer->_ColorDrawBufferMask[0] == BUFFER_BIT_FRONT_LEFT ?
                      c->target.front : c->target.back;
    if (c->buffers_sent && colour == c->colour_offset) return;
    make_room(c, 8);
    i740_emit_colour(&c->emit, colour, c->target.pitch, c->target.height);
    i740_emit_depth(&c->emit, c->target.depth, c->target.pitch);
    c->colour_offset = colour;
    c->buffers_sent = GL_TRUE;
}

static void emit_registers(struct i740_context *c, const uint16_t *r)
{
    make_room(c, I740_NREGS + 4);
    for (unsigned i = 0; i < I740_NREGS; ++i)
        if (!c->hw_known || c->hw[i] != r[i]) i740_emit_reg(&c->emit, i, r[i]);
    memcpy(c->hw, r, sizeof c->hw);
    c->hw_known = GL_TRUE;
}

/* ------------------------------------------------------------------ */
/* textures                                                           */
/* ------------------------------------------------------------------ */
static const struct gl_texture_format *choose_format(GLcontext *ctx, GLint internal, GLenum format, GLenum type)
{
    (void)ctx; (void)format; (void)type;
    switch (internal) {
    /* fx-i740 round 6: GL_EXT_paletted_texture. Intel's ICD stores every
     * colour-index texture, COLOR_INDEX4 included, as 8-bit indices
     * (captured AGP texels; docs: "Paletted textures") */
    case GL_COLOR_INDEX: case GL_COLOR_INDEX1_EXT: case GL_COLOR_INDEX2_EXT: case GL_COLOR_INDEX4_EXT:
    case GL_COLOR_INDEX8_EXT: case GL_COLOR_INDEX12_EXT: case GL_COLOR_INDEX16_EXT:
        return &_mesa_texformat_ci8;
    case 3: case GL_RGB: case GL_R3_G3_B2: case GL_RGB4: case GL_RGB5: case GL_RGB8: case GL_RGB10:
    case GL_RGB12: case GL_RGB16: case 1: case GL_LUMINANCE: case GL_LUMINANCE4: case GL_LUMINANCE8:
    case GL_LUMINANCE12: case GL_LUMINANCE16:
        return &_mesa_texformat_rgb565;
    default:
        return &_mesa_texformat_argb4444;
    }
}

/* ---- fx-i740 round 5: texture memory as Intel's raster layer manages it ----
 * gfxgldev.dll (PV4.0, docs/design/i740-3d-commands.md "Texture memory
 * management"): every texture record sits in one list ordered by its GL
 * priority, equal priorities in the order the records were created or last
 * reprioritised (0x10009EF0 insert, 0x1000AA60 reposition). Making a texture
 * resident before a primitive (0x1000A8C0 -> 0x1000A300 mode 0) allocates
 * page-rounded AGP memory; when that fails it evicts, from the head of that
 * list, one texture at a time that is not the one being loaded and has a
 * resident level (0x1000A447..A494), waiting for the hardware first when the
 * victim may still be read by queued commands (0x1000A840..A873), and
 * retries; with nothing left it flushes and waits (0x10007C70) and retries
 * once (0x1000A4E6..A50C); if that fails too the texture is not resident and
 * the primitive is drawn in software (0x10008CC4..CCE: fallback bit 0x100,
 * which the triangle-function choice at 0x10006820 refuses).
 * CiukiOS: the texture range is the session's (the kernel commits 1 MiB
 * pieces on the first write and keeps them until the session closes), so a
 * failed allocation is either no free range (evict, as Intel) or an upload
 * the kernel or the device could not back (-ENOMEM: agpgart or the process
 * out of memory). After -ENOMEM the retries of that validation reuse only
 * pages an earlier upload reached, which the kernel and the device already
 * back; the next validation tries a fresh allocation again, as Intel's
 * allocator asks the GART for each one. Mesa keeps every texel image in its
 * own memory, so an evicted texture needs no copy back (Intel copies AGP
 * texels to system memory at 0x1000A6C0). The heap is the device's (one per
 * cm_display.opaque), shared by its contexts. */
static struct i740_texheap *heap_get(void *key, uint32_t bytes)
{
    struct i740_texheap *h;
    if (key)
        for (h = heaps; h; h = h->next_heap)
            if (h->key == key && h->bytes == bytes) { h->refs++; return h; }
    h = CALLOC_STRUCT(i740_texheap);
    if (!h) return NULL;
    h->written = _mesa_calloc(bytes / I740_TEX_PAGE / 8u + 1u);
    if (!h->written) { FREE(h); return NULL; }
    h->key = key; h->bytes = bytes; h->refs = 1;
    h->next_heap = heaps; heaps = h;
    return h;
}
static void heap_unlink(struct i740_texture *d)
{
    struct i740_texheap *h = d->heap;
    if (!h) return;
    if (d->prev) d->prev->next = d->next; else h->resident = d->next;
    if (d->next) d->next->prev = d->prev;
    d->prev = d->next = NULL; d->heap = NULL;
}
static void heap_put(struct i740_texheap *h)
{
    if (!h || --h->refs) return;
    while (h->resident) heap_unlink(h->resident);
    for (struct i740_texheap **p = &heaps; *p; p = &(*p)->next_heap)
        if (*p == h) { *p = h->next_heap; break; }
    _mesa_free(h->written);
    FREE(h);
}
static GLboolean page_written(const struct i740_texheap *h, uint32_t page)
{ return (h->written[page / 8u] >> (page % 8u)) & 1u; }
static void mark_written(struct i740_texheap *h, uint32_t offset, uint32_t bytes)
{
    for (uint32_t p = offset / I740_TEX_PAGE; bytes && p <= (offset + bytes - 1u) / I740_TEX_PAGE; ++p)
        h->written[p / 8u] |= (uint8_t)(1u << (p % 8u));
}
/* First fit in the gap [lo, hi); with `reuse`, inside pages already written. */
static GLboolean gap_fit(const struct i740_texheap *h, uint32_t lo, uint32_t hi, uint32_t size, GLboolean reuse,
                         uint32_t *out)
{
    uint32_t at = (lo + I740_TEX_PAGE - 1u) & ~(I740_TEX_PAGE - 1u);
    while (at < hi && size <= hi - at) {
        uint32_t p, end = (at + size - 1u) / I740_TEX_PAGE;
        if (!reuse) { *out = at; return GL_TRUE; }
        for (p = at / I740_TEX_PAGE; p <= end && page_written(h, p); ++p) {}
        if (p > end) { *out = at; return GL_TRUE; }
        at = (p + 1u) * I740_TEX_PAGE;
    }
    return GL_FALSE;
}
/* The lowest free block of `size` bytes; d is linked there on success. */
static GLboolean heap_alloc(struct i740_texheap *h, struct i740_texture *d, uint32_t size, GLboolean reuse)
{
    struct i740_texture *prev = NULL, *t;
    uint32_t lo = 0, at;
    for (t = h->resident; ; prev = t, t = t->next) {
        uint32_t hi = t ? t->offset[0] : h->bytes;
        if (gap_fit(h, lo, hi, size, reuse, &at)) break;
        if (!t) return GL_FALSE;
        lo = t->offset[0] + t->block;
    }
    d->offset[0] = at; d->block = size; d->heap = h;
    d->prev = prev; d->next = t;
    if (prev) prev->next = d; else h->resident = d;
    if (t) t->prev = d;
    return GL_TRUE;
}
/* Queued commands of a context may still read d: its stream goes first
 * (the kernel executes and idles each stream before it returns). */
static void texture_quiesce(struct i740_texture *d)
{
    struct i740_context *q = d->stream_ctx;
    if (q && q->serial == d->stream && q->emit.n) flush_stream(q);
    d->stream_ctx = NULL;
}
/* Intel's victim: the head of the priority list, skipping the texture being loaded. */
static struct i740_texture *choose_victim(struct i740_texheap *h, const struct i740_texture *loading)
{
    struct i740_texture *best = NULL;
    for (struct i740_texture *t = h->resident; t; t = t->next) {
        if (t == loading) continue;
        if (!best || t->obj->Priority < best->obj->Priority ||
            (t->obj->Priority == best->obj->Priority && t->order < best->order)) best = t;
    }
    return best;
}
static void evict(struct i740_context *c, struct i740_texture *d)
{
    texture_quiesce(d);
    heap_unlink(d);
    if (c->bound == d) c->bound = NULL;
    c->heap->evictions++;
}

static struct i740_texture *tex_data(struct gl_texture_object *t)
{
    if (!t->DriverData) {
        struct i740_texture *d = CALLOC_STRUCT(i740_texture);
        if (d) { d->obj = t; d->order = ++texture_order; }   /* Intel inserts the record at creation (0x10009EF0) */
        t->DriverData = d;
    }
    if (t->DriverData) ((struct i740_texture *)t->DriverData)->dirty = GL_TRUE;
    return t->DriverData;
}
/* glPrioritizeTextures / glTexParameter(GL_TEXTURE_PRIORITY): Intel's
 * reposition (0x1000AA60) puts the record after every record of a lower or
 * equal priority, so it is the newest of its priority. */
static void reprioritise(struct gl_texture_object *t)
{
    if (t->DriverData) ((struct i740_texture *)t->DriverData)->order = ++texture_order;
}
static void prioritize_texture(GLcontext *ctx, struct gl_texture_object *t, GLclampf priority)
{
    (void)ctx; (void)priority;
    reprioritise(t);
}
static void tex_parameter(GLcontext *ctx, GLenum target, struct gl_texture_object *t, GLenum pname,
                          const GLfloat *params)
{
    (void)ctx; (void)target; (void)params;
    if (pname == GL_TEXTURE_PRIORITY) reprioritise(t);
}

/* glAreTexturesResident: in this device's texture memory with its current image. */
static GLboolean is_texture_resident(GLcontext *ctx, struct gl_texture_object *t)
{
    const struct i740_texture *d = t->DriverData;
    return d && d->heap && d->heap == I740_CONTEXT(ctx)->heap && !d->dirty;
}

static void tex_image_2d(GLcontext *ctx, GLenum target, GLint level, GLint internal, GLint w, GLint h,
                         GLint border, GLenum format, GLenum type, const GLvoid *pixels,
                         const struct gl_pixelstore_attrib *packing, struct gl_texture_object *t,
                         struct gl_texture_image *img)
{
    _mesa_store_teximage2d(ctx, target, level, internal, w, h, border, format, type, pixels, packing, t, img);
    tex_data(t);
}
static void tex_sub_image_2d(GLcontext *ctx, GLenum target, GLint level, GLint x, GLint y, GLsizei w,
                             GLsizei h, GLenum format, GLenum type, const GLvoid *pixels,
                             const struct gl_pixelstore_attrib *packing, struct gl_texture_object *t,
                             struct gl_texture_image *img)
{
    _mesa_store_texsubimage2d(ctx, target, level, x, y, w, h, format, type, pixels, packing, t, img);
    tex_data(t);
}
static void delete_texture(GLcontext *ctx, struct gl_texture_object *t)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    struct i740_texture *d = t->DriverData;
    if (d) {
        if (c && c->bound == d) c->bound = NULL;
        texture_quiesce(d);       /* its memory may be reused at once */
        heap_unlink(d);
        FREE(d); t->DriverData = NULL;
    }
    _mesa_delete_texture_object(ctx, t);
}

static int log2u(unsigned v) { int l = 0; while ((1u << l) < v) ++l; return (1u << l) == v ? l : -1; }

static GLboolean make_resident(struct i740_context *c, struct gl_texture_object *t, struct i740_texture *d,
                               unsigned first, unsigned bits);

/* fx-i740 round 6: GL_EXT_paletted_texture as Intel's ICD sends it (PV4.0
 * captures, docs/design/i740-3d-commands.md "Paletted textures"): a palette
 * without alpha (base RGB or LUMINANCE) as RGB 5-6-5 entries with format
 * 028B, one with alpha as ARGB 4-4-4-4 entries with format 0293, each
 * component truncated to its width, as many entries as the table has (one
 * bulk load, at most 256); the bulk load goes before every texture record.
 * Intel's driver writes raw floats for an ALPHA table and wrong grey levels
 * for a LUMINANCE one; here every base format expands as OpenGL 1.1 table
 * 3.15 defines its texture components (L to R=G=B, I to all four; an ALPHA
 * table's colour is white, so MODULATE keeps the fragment colour). */
static GLboolean load_palette(struct i740_context *c, const struct gl_color_table *table)
{
    GLuint n = table->Size, comps;
    GLboolean alpha;
    if (!n || n > 256 || !table->TableUB) return GL_FALSE;
    switch (table->_BaseFormat) {
    case GL_RGB: comps = 3; alpha = GL_FALSE; break;
    case GL_LUMINANCE: comps = 1; alpha = GL_FALSE; break;
    case GL_RGBA: comps = 4; alpha = GL_TRUE; break;
    case GL_ALPHA: case GL_INTENSITY: comps = 1; alpha = GL_TRUE; break;
    case GL_LUMINANCE_ALPHA: comps = 2; alpha = GL_TRUE; break;
    default: return GL_FALSE;
    }
    for (GLuint i = 0; i < n; ++i) {
        const GLubyte *e = table->TableUB + i * comps;
        GLubyte r, g, b, a = 255;
        switch (table->_BaseFormat) {
        case GL_RGB: r = e[0]; g = e[1]; b = e[2]; break;
        case GL_RGBA: r = e[0]; g = e[1]; b = e[2]; a = e[3]; break;
        case GL_LUMINANCE: r = g = b = e[0]; break;
        case GL_ALPHA: r = g = b = 255; a = e[0]; break;
        case GL_INTENSITY: r = g = b = a = e[0]; break;
        default: r = g = b = e[0]; a = e[1]; break;         /* LUMINANCE_ALPHA */
        }
        c->palette[i] = alpha ? (uint16_t)((a >> 4) << 12 | (r >> 4) << 8 | (g >> 4) << 4 | (b >> 4))
                              : (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
    }
    c->palette_entries = n;
    c->palette_format = alpha ? I740_TF_CI8_4444 : I740_TF_CI8_565;
    return GL_TRUE;
}

/* Uploads the bound texture in the strip layout; GL_FALSE means fallback. */
static GLboolean validate_texture(struct i740_context *c)
{
    GLcontext *ctx = c->gl;
    struct gl_texture_object *t = ctx->Texture.Unit[0]._Current;
    struct gl_texture_image *base;
    struct i740_texture *d;
    unsigned first, last, bits;
    int lw, lh;
    if (!t || !t->Complete) return GL_FALSE;
    first = t->BaseLevel;
    base = t->Image[0][first];
    if (!base || base->Border) return GL_FALSE;
    lw = log2u(base->Width); lh = log2u(base->Height);
    if (lw < 0 || lh < 0 || lw > 10 || lh > 10) return GL_FALSE;
    if (base->TexFormat != &_mesa_texformat_rgb565 && base->TexFormat != &_mesa_texformat_argb4444 &&
        (base->TexFormat != &_mesa_texformat_ci8 || !load_palette(c, &t->Palette))) return GL_FALSE;
    d = t->DriverData ? t->DriverData : tex_data(t);
    if (!d) return GL_FALSE;
    /* a palette of another base format changes only the record's format word */
    if (base->TexFormat == &_mesa_texformat_ci8) d->format = c->palette_format;
    if (!d->dirty && d->heap && d->heap == c->heap) { c->bound = d; return GL_TRUE; }
    last = first;
    if (t->MinFilter != GL_NEAREST && t->MinFilter != GL_LINEAR)
        last = t->_MaxLevel;
    if (last - first + 1 > I740_MAX_LEVELS) last = first + I740_MAX_LEVELS - 1;
    d->format = base->TexFormat == &_mesa_texformat_rgb565 ? I740_TF_RGB565 :
                base->TexFormat == &_mesa_texformat_argb4444 ? I740_TF_ARGB4444 : c->palette_format;
    d->layout = base->Height > base->Width ? I740_TL_TALL : I740_TL_WIDE;
    d->log2_long = (unsigned)(lw > lh ? lw : lh);
    d->log2_short = (unsigned)(lw > lh ? lh : lw);
    d->levels = last - first + 1;
    bits = i740_format_bits(d->format);
    d->bytes = 0;
    for (unsigned l = 0; l < d->levels; ++l) d->bytes += i740_tex_level_bytes(bits, d->log2_long, d->log2_short, l);
    if (!c->heap || d->bytes > c->target.texture_bytes) return GL_FALSE;
    return make_resident(c, t, d, first, bits) ? (c->bound = d, GL_TRUE) : GL_FALSE;
}

/* Writes every level of t at d's block; 0 or the transport's error. */
static int upload_levels(struct i740_context *c, struct gl_texture_object *t, struct i740_texture *d,
                         unsigned first, unsigned bits)
{
    for (unsigned l = 0, at = d->offset[0]; l < d->levels; ++l) {
        struct gl_texture_image *img = t->Image[0][first + l];
        uint32_t size = i740_tex_level_bytes(bits, d->log2_long, d->log2_short, l);
        uint8_t *tmp;
        int e;
        if (!img || !img->Data) return -22;
        d->offset[l] = at;
        tmp = _mesa_calloc(size);
        if (!tmp) return I740_KERNEL_ENOMEM;
        if (img->RowStride == img->Width) i740_tex_store(d->format, img->Width, img->Height, img->Data, tmp);
        else {
            /* 2 bytes per RGB565/ARGB4444 texel, 1 per index (Mesa's ci8) */
            GLuint texel = bits == 16 ? 2u : 1u;
            GLubyte *packed = _mesa_malloc(img->Width * img->Height * texel);
            if (!packed) { _mesa_free(tmp); return I740_KERNEL_ENOMEM; }
            for (GLuint y = 0; y < img->Height; ++y)
                memcpy(packed + y * img->Width * texel, (const GLubyte *)img->Data + y * img->RowStride * texel,
                       img->Width * texel);
            i740_tex_store(d->format, img->Width, img->Height, packed, tmp);
            _mesa_free(packed);
        }
        e = c->transport.upload(c->transport.ctx, at, tmp, size);
        _mesa_free(tmp);
        if (e) return e;
        mark_written(c->heap, at, size);
        c->stats.uploads++;
        at += size;
    }
    return 0;
}

/* Intel's 0x1000A8C0/0x1000A300 (mode 0), see the block comment above. */
static GLboolean make_resident(struct i740_context *c, struct gl_texture_object *t, struct i740_texture *d,
                               unsigned first, unsigned bits)
{
    struct i740_texheap *h = c->heap;
    uint32_t size = (d->bytes + I740_TEX_PAGE - 1u) & ~(I740_TEX_PAGE - 1u);
    GLboolean reuse = GL_FALSE, waited = GL_FALSE;
    if (d->heap == h && d->block >= size) {             /* resident, its image changed: rewritten in place */
        texture_quiesce(d);
    } else {
        if (d->heap) { texture_quiesce(d); heap_unlink(d); }
        d->dirty = GL_TRUE;
        for (;;) {
            struct i740_texture *victim;
            if (heap_alloc(h, d, size, reuse)) break;
            if ((victim = choose_victim(h, d))) { evict(c, victim); continue; }
            if (waited) { h->refusals++; return GL_FALSE; }   /* Intel's fallback bit 0x100: software */
            flush_stream(c);                                  /* 0x10007C70, then one more try */
            if (c->transport.idle) (void)c->transport.idle(c->transport.ctx);
            waited = GL_TRUE;
        }
    }
    for (;;) {
        int e = upload_levels(c, t, d, first, bits);
        struct i740_texture *victim;
        if (!e) break;
        heap_unlink(d);
        if (e != I740_KERNEL_ENOMEM || reuse) {
            /* another error, or no memory even for written pages: nothing to evict for */
            if (e == I740_KERNEL_ENOMEM) h->refusals++;
            return GL_FALSE;
        }
        reuse = GL_TRUE;                                      /* only pages already backed */
        for (;;) {
            if (heap_alloc(h, d, size, reuse)) break;
            if ((victim = choose_victim(h, d))) { evict(c, victim); continue; }
            if (waited) { h->refusals++; return GL_FALSE; }
            flush_stream(c);
            if (c->transport.idle) (void)c->transport.idle(c->transport.ctx);
            waited = GL_TRUE;
        }
    }
    d->dirty = GL_FALSE;
    return GL_TRUE;
}

static void emit_texture(struct i740_context *c)
{
    uint32_t bus[I740_MAX_LEVELS];
    struct i740_texture *d = c->bound;
    for (unsigned l = 0; l < d->levels; ++l) bus[l] = c->target.texture_bus + d->offset[l];
    if (i740_format_bits(d->format) < 16u) {             /* fx-i740 round 6: Intel's order, palette first */
        make_room(c, 2 + c->palette_entries);
        i740_emit_palette(&c->emit, c->palette, c->palette_entries);
    }
    make_room(c, 4 + d->levels);
    d->stream_ctx = c; d->stream = c->serial;            /* read by this stream until it is flushed */
    i740_emit_texture(&c->emit, d->levels, d->format, d->layout, d->log2_long, d->log2_short, bus);
}

/* ------------------------------------------------------------------ */
/* vertices and primitives                                            */
/* ------------------------------------------------------------------ */
static void calc_viewport(struct i740_context *c)
{
    GLcontext *ctx = c->gl;
    const GLfloat *v = ctx->Viewport._WindowMap.m;
    GLfloat *m = c->hw_viewport;
    GLfloat depth = ctx->DrawBuffer && ctx->DrawBuffer->_DepthMaxF ? 1.0F / ctx->DrawBuffer->_DepthMaxF : 1.0F / 65535.0F;
    /* window origin bottom-left -> i740 top-left; the vendor raster layer
     * subtracts 1/256 from y (docs: Primitives) */
    m[MAT_SX] = v[MAT_SX];
    m[MAT_TX] = v[MAT_TX];
    m[MAT_SY] = -v[MAT_SY];
    m[MAT_TY] = (GLfloat)c->target.height - v[MAT_TY] - 1.0F / 256.0F;
    m[MAT_SZ] = v[MAT_SZ] * depth;
    m[MAT_TZ] = v[MAT_TZ] * depth;
}

#define ATTR(A, F, O) do { c->attrs[c->attr_count].attrib = (A); c->attrs[c->attr_count].format = (F); \
                           c->attrs[c->attr_count].offset = (O); c->attr_count++; } while (0)
static void choose_vertex_format(struct i740_context *c)
{
    GLcontext *ctx = c->gl;
    TNLcontext *tnl = TNL_CONTEXT(ctx);
    c->attr_count = 0;
    tnl->vb.AttribPtr[VERT_ATTRIB_POS] = tnl->vb.NdcPtr;
    ATTR(_TNL_ATTRIB_POS, EMIT_4F_VIEWPORT, 0);          /* x y z rhw */
    ATTR(_TNL_ATTRIB_COLOR0, EMIT_4UB_4F_BGRA, 0);       /* A R G B */
    if (NEED_SECONDARY_COLOR(ctx)) ATTR(_TNL_ATTRIB_COLOR1, EMIT_3UB_3F_BGR, 0); /* specular R G B */
    else ATTR(0, EMIT_PAD, 3);                           /* specular RGB: 0 */
    if (ctx->Fog.Enabled) ATTR(_TNL_ATTRIB_FOG, EMIT_1UB_1F, 0); /* fog factor in specular alpha */
    else ATTR(0, EMIT_PAD, 1);
    if (ctx->Texture._EnabledUnits & 1u) ATTR(_TNL_ATTRIB_TEX0, EMIT_2F, 0);
    else ATTR(0, EMIT_PAD, 8);
    c->vertex_dwords = _tnl_install_attrs(ctx, c->attrs, c->attr_count, c->hw_viewport, 0) / 4u;
}

static uint32_t *vertex_at(struct i740_context *c, GLuint e)
{
    return (uint32_t *)_tnl_get_vertex(c->gl, e);
}
static void copy_vertex(struct i740_context *c, uint32_t *dst, GLuint e)
{
    memcpy(dst, vertex_at(c, e), 32);
    /* EMIT_PAD leaves holes untouched: specular RGB is 0 without the colour
     * sum, fog factor 1 when fog is off, u/v 0 when texturing is off */
    dst[5] = (c->gl->Fog.Enabled ? (dst[5] & 0xff000000u) : 0xff000000u) |
             (NEED_SECONDARY_COLOR(c->gl) ? (dst[5] & 0x00ffffffu) : 0u);
    if (!(c->gl->Texture._EnabledUnits & 1u)) dst[6] = dst[7] = 0;
}

static GLboolean culled(struct i740_context *c, GLuint e0, GLuint e1, GLuint e2)
{
    GLcontext *ctx = c->gl;
    const GLfloat *a = (const GLfloat *)vertex_at(c, e0), *b = (const GLfloat *)vertex_at(c, e1),
                  *d = (const GLfloat *)vertex_at(c, e2);
    GLfloat area = (b[0] - a[0]) * (d[1] - a[1]) - (b[1] - a[1]) * (d[0] - a[0]);
    GLboolean front;
    if (!ctx->Polygon.CullFlag) return GL_FALSE;
    if (ctx->Polygon.CullFaceMode == GL_FRONT_AND_BACK) return GL_TRUE;
    /* y points down on the device: a GL counter-clockwise triangle has area < 0 */
    front = (area < 0.0F) == (ctx->Polygon.FrontFace == GL_CCW);
    return ctx->Polygon.CullFaceMode == GL_FRONT ? front : !front;
}

static void flat_colour(struct i740_context *c, uint32_t *v, unsigned count)
{
    if (c->gl->Light.ShadeModel != GL_FLAT) return;
    for (unsigned i = 0; i + 1 < count; ++i) {
        v[i * 8 + 4] = v[(count - 1) * 8 + 4];
        v[i * 8 + 5] = (v[i * 8 + 5] & 0xff000000u) | (v[(count - 1) * 8 + 5] & 0x00ffffffu); /* specular too */
    }
}

static void triangle(GLcontext *ctx, GLuint e0, GLuint e1, GLuint e2)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    uint32_t *v;
    if (culled(c, e0, e1, e2)) return;
    make_room(c, 2 + 24);
    v = i740_emit_prim(&c->emit, I740_KIND_TRIANGLES, 1);
    if (!v) return;
    copy_vertex(c, v, e0); copy_vertex(c, v + 8, e1); copy_vertex(c, v + 16, e2);
    flat_colour(c, v, 3);
}
static void quad(GLcontext *ctx, GLuint e0, GLuint e1, GLuint e2, GLuint e3)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    uint32_t *v, provoking;
    if (culled(c, e0, e1, e3)) return;
    make_room(c, 2 + 48);
    v = i740_emit_prim(&c->emit, I740_KIND_TRIANGLES, 2);
    if (!v) return;
    copy_vertex(c, v, e0); copy_vertex(c, v + 8, e1); copy_vertex(c, v + 16, e3);
    copy_vertex(c, v + 24, e1); copy_vertex(c, v + 32, e2); copy_vertex(c, v + 40, e3);
    if (ctx->Light.ShadeModel == GL_FLAT) {
        uint32_t spec = v[16 + 5] & 0x00ffffffu;          /* e3's specular, copied by copy_vertex */
        provoking = vertex_at(c, e3)[4];
        for (unsigned i = 0; i < 6; ++i) { v[i * 8 + 4] = provoking; v[i * 8 + 5] = (v[i * 8 + 5] & 0xff000000u) | spec; }
    }
}
static void line(GLcontext *ctx, GLuint e0, GLuint e1)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    uint32_t *v;
    make_room(c, 2 + 16);
    v = i740_emit_prim(&c->emit, I740_KIND_LINES, 1);
    if (!v) return;
    copy_vertex(c, v, e0); copy_vertex(c, v + 8, e1);
    flat_colour(c, v, 2);
}
/* A point is the vendor's 0.5-pixel diagonal line (docs: Primitives). */
static void points(GLcontext *ctx, GLuint first, GLuint last)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    struct vertex_buffer *VB = &TNL_CONTEXT(ctx)->vb;
    for (GLuint i = first; i < last; ++i) {
        GLuint e = VB->Elts ? VB->Elts[i] : i;
        uint32_t *v;
        float x, y;
        if (VB->ClipMask && VB->ClipMask[e]) continue;
        make_room(c, 2 + 16);
        v = i740_emit_prim(&c->emit, I740_KIND_LINES, 1);
        if (!v) return;
        copy_vertex(c, v, e); copy_vertex(c, v + 8, e);
        memcpy(&x, &v[0], 4); memcpy(&y, &v[1], 4);
        x = (float)(int)x + 0.25F; y = (float)(int)y + 0.25F;
        v[0] = i740_f2u(x); v[1] = i740_f2u(y);
        v[8] = i740_f2u(x + 0.5F); v[9] = i740_f2u(y + 0.5F);
    }
}

static void render_start(GLcontext *ctx)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    uint16_t regs[I740_NREGS];
    GLuint fb = compute_registers(c, regs);
    if (!fb && regs[I740_R_TEXTURE] && !validate_texture(c)) fb |= FB_TEXFORMAT;
    set_fallback(c, fb);
    if (c->fallback) return;
    calc_viewport(c);
    choose_vertex_format(c);
    emit_buffers(c);
    if (regs[I740_R_TEXTURE]) emit_texture(c);
    if (ctx->Fog.Enabled) {
        GLubyte rgb[3];
        CLAMPED_FLOAT_TO_UBYTE(rgb[0], ctx->Fog.Color[0]);
        CLAMPED_FLOAT_TO_UBYTE(rgb[1], ctx->Fog.Color[1]);
        CLAMPED_FLOAT_TO_UBYTE(rgb[2], ctx->Fog.Color[2]);
        make_room(c, 2);
        i740_emit_fog_colour(&c->emit, (uint32_t)rgb[0] << 16 | (uint32_t)rgb[1] << 8 | rgb[2]);
    }
    if (ctx->Polygon.StippleFlag) {
        uint32_t rows[32];
        /* rows in GL order, as the vendor stream sends them (docs: Bulk loads;
         * the device's row origin is an exact-chip item) */
        for (unsigned y = 0; y < 32; ++y) rows[y] = ctx->PolygonStipple[y];
        make_room(c, 34);
        i740_emit_stipple(&c->emit, rows);
    }
    emit_registers(c, regs);
}
static void render_finish(GLcontext *ctx) { (void)ctx; }
static void render_primitive(GLcontext *ctx, GLenum prim) { I740_CONTEXT(ctx)->render_prim = prim; }

static void install_render(struct i740_context *c)
{
    TNLcontext *tnl = TNL_CONTEXT(c->gl);
    tnl->Driver.Render.Start = render_start;
    tnl->Driver.Render.Finish = render_finish;
    tnl->Driver.Render.PrimitiveNotify = render_primitive;
    tnl->Driver.Render.ResetLineStipple = _swrast_ResetLineStipple;
    tnl->Driver.Render.BuildVertices = _tnl_build_vertices;
    tnl->Driver.Render.CopyPV = _tnl_copy_pv;
    tnl->Driver.Render.Interp = _tnl_interp;
    tnl->Driver.Render.Points = points;
    tnl->Driver.Render.Line = line;
    tnl->Driver.Render.Triangle = triangle;
    tnl->Driver.Render.Quad = quad;
    tnl->Driver.Render.PrimTabVerts = _tnl_render_tab_verts;
    tnl->Driver.Render.PrimTabElts = _tnl_render_tab_elts;
    tnl->Driver.Render.ClippedLine = _tnl_RenderClippedLine;
    tnl->Driver.Render.ClippedPolygon = _tnl_RenderClippedPolygon;
}

/* Software rasterisation for state the chip has no register for. */
static void set_fallback(struct i740_context *c, GLuint reasons)
{
    TNLcontext *tnl = TNL_CONTEXT(c->gl);
    if (reasons && !c->fallback) {
        flush_stream(c);
        _swsetup_Wakeup(c->gl);
        c->fallback = GL_TRUE;
        c->stats.fallbacks++;
        /* swsetup's Start has already run for this pipeline pass */
        tnl->Driver.Render.Start(c->gl);
    } else if (!reasons && c->fallback) {
        /* only from update_state: while in fallback swsetup owns Render.Start */
        c->fallback = GL_FALSE;
        _swrast_flush(c->gl);
        install_render(c);
        c->vertex_dwords = 0;
    }
    c->fallback_reasons = reasons;
}

/* ------------------------------------------------------------------ */
/* clear, flush, swap                                                 */
/* ------------------------------------------------------------------ */
static void clear(GLcontext *ctx, GLbitfield mask)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    struct gl_framebuffer *fb = ctx->DrawBuffer;
    GLbitfield hw = 0;
    GLint x0 = fb->_Xmin, x1 = fb->_Xmax, y0 = fb->_Ymin, y1 = fb->_Ymax;
    unsigned w, h;
    uint32_t top;
    if (x1 > (GLint)c->target.width) x1 = (GLint)c->target.width;
    if (y1 > (GLint)c->target.height) y1 = (GLint)c->target.height;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 <= x0 || y1 <= y0) return;
    w = (unsigned)(x1 - x0); h = (unsigned)(y1 - y0);
    top = (uint32_t)(c->target.height - (unsigned)y1) * c->target.pitch + (uint32_t)x0 * 2u;
    if (ctx->Color.ColorMask[0] && ctx->Color.ColorMask[1] && ctx->Color.ColorMask[2] && !ctx->Color.ColorLogicOpEnabled) {
        GLubyte rgb[3];
        uint16_t v;
        CLAMPED_FLOAT_TO_UBYTE(rgb[0], ctx->Color.ClearColor[0]);
        CLAMPED_FLOAT_TO_UBYTE(rgb[1], ctx->Color.ClearColor[1]);
        CLAMPED_FLOAT_TO_UBYTE(rgb[2], ctx->Color.ClearColor[2]);
        v = (uint16_t)((rgb[0] >> 3) << 11 | (rgb[1] >> 2) << 5 | (rgb[2] >> 3));
        if (mask & BUFFER_BIT_FRONT_LEFT) { make_room(c, 12); i740_emit_fill(&c->emit, c->target.pitch, c->target.front + top, v, w, h); hw |= BUFFER_BIT_FRONT_LEFT; }
        if (mask & BUFFER_BIT_BACK_LEFT) { make_room(c, 12); i740_emit_fill(&c->emit, c->target.pitch, c->target.back + top, v, w, h); hw |= BUFFER_BIT_BACK_LEFT; }
    }
    if ((mask & BUFFER_BIT_DEPTH) && ctx->Depth.Mask) {
        uint16_t z = (uint16_t)(ctx->Depth.Clear * 65535.0 + 0.5);
        make_room(c, 12);
        i740_emit_fill(&c->emit, c->target.pitch, c->target.depth + top, z, w, h);
        hw |= BUFFER_BIT_DEPTH;
    }
    mask &= ~hw;
    if (mask) {
        flush_stream(c);
        _swrast_Clear(ctx, mask);
    }
}

static void flush(GLcontext *ctx) { flush_stream(I740_CONTEXT(ctx)); }
static void finish(GLcontext *ctx)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    flush_stream(c);
    if (c->transport.idle && c->transport.idle(c->transport.ctx)) _mesa_error(ctx, GL_INVALID_OPERATION, "i740 idle");
}

int i740_swap_buffers(GLcontext *ctx)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    _mesa_notifySwapBuffers(ctx);
    make_room(c, 13);
    i740_emit_flush(&c->emit);
    i740_emit_copy(&c->emit, c->target.pitch, c->target.back, c->target.front, c->target.width, c->target.height);
    flush_stream(c);
    return c->stats.error;
}

static void update_state(GLcontext *ctx, GLbitfield new_state)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    if (c && c->fallback) {
        uint16_t regs[I740_NREGS];
        if (!compute_registers(c, regs)) set_fallback(c, 0); /* texture formats are rechecked at render start */
    }
    _swrast_InvalidateState(ctx, new_state);
    _swsetup_InvalidateState(ctx, new_state);
    _vbo_InvalidateState(ctx, new_state);
    _tnl_InvalidateState(ctx, new_state);
}

static const GLubyte *get_string(GLcontext *ctx, GLenum name)
{
    (void)ctx;
    switch (name) {
    case GL_VENDOR: return (const GLubyte *)"CiukiOS";
    case GL_RENDERER: return (const GLubyte *)"Mesa DRI Intel740 (CiukiOS)";
    default: return NULL;
    }
}

/* fx-i740 round 6: Mesa 6.5.3's default TNL pipeline (tnl/t_pipeline.c
 * _tnl_default_pipeline) with the vertex cull stage after the transform, as
 * the release's i915 driver orders it (intel_context.c intel_pipeline). */
static const struct tnl_pipeline_stage *i740_pipeline[] = {
    &_tnl_vertex_transform_stage, &_tnl_vertex_cull_stage, &_tnl_normal_transform_stage, &_tnl_lighting_stage,
    &_tnl_fog_coordinate_stage, &_tnl_texgen_stage, &_tnl_texture_transform_stage, &_tnl_point_attenuation_stage,
    &_tnl_vertex_program_stage, &_tnl_render_stage, NULL,
};
GLcontext *i740_create_context(const GLvisual *visual, GLcontext *share,
                               const struct i740_target *target, const struct i740_transport *transport)
{
    struct dd_function_table functions;
    struct i740_context *c;
    GLcontext *ctx;
    if (!visual || !target || !transport || !transport->submit || !transport->upload) return NULL;
    if (visual->redBits != 5 || visual->greenBits != 6 || visual->blueBits != 5 ||
        (visual->depthBits && visual->depthBits != 16)) return NULL;
    c = CALLOC_STRUCT(i740_context);
    if (!c) return NULL;
    c->target = *target;
    c->transport = *transport;
    i740_emit_init(&c->emit, c->stream, I740_STREAM_DWORDS);
    c->heap = target->texture_bytes ? heap_get(target->heap_key, target->texture_bytes) : NULL;
    if (target->texture_bytes && !c->heap) { FREE(c); return NULL; }
    _mesa_init_driver_functions(&functions);
    functions.GetString = get_string;
    functions.UpdateState = update_state;
    functions.Clear = clear;
    functions.Flush = flush;
    functions.Finish = finish;
    functions.ChooseTextureFormat = choose_format;
    functions.TexImage2D = tex_image_2d;
    functions.TexSubImage2D = tex_sub_image_2d;
    functions.DeleteTexture = delete_texture;
    functions.PrioritizeTexture = prioritize_texture;
    functions.TexParameter = tex_parameter;
    functions.IsTextureResident = is_texture_resident;
    ctx = _mesa_create_context(visual, share, &functions, c);
    if (!ctx) { heap_put(c->heap); FREE(c); return NULL; }
    c->gl = ctx;
    ctx->Const.MaxTextureUnits = 1;
    ctx->Const.MaxTextureImageUnits = 1;
    ctx->Const.MaxTextureCoordUnits = 1;
    ctx->Const.MaxTextureLevels = I740_MAX_LEVELS;
    ctx->Const.MaxLineWidth = ctx->Const.MaxLineWidthAA = 1.0F;
    ctx->Const.MaxPointSize = ctx->Const.MaxPointSizeAA = 1.0F;
    /* fx-i740 round 6: GL_EXT_paletted_texture, which Intel's ICD exports
     * (gfxglicd.dll PV4.0 extension string), and the extensions this
     * renderer implements on the chip, as Mesa's classic drivers export
     * what they implement: GL_EXT_secondary_color (the colour sum on
     * register 08), GL_EXT_fog_coord (tnl's vertex fog into the specular
     * alpha) and GL_EXT_texture_lod_bias (register 13; WineD3D's
     * D3DPRASTERCAPS_MIPMAPLODBIAS, which Intel's HAL reports). The largest
     * bias is Direct3D's usual 4 levels; register 13 clamps as the HAL does. */
    _mesa_enable_extension(ctx, "GL_EXT_paletted_texture");
    _mesa_enable_extension(ctx, "GL_EXT_secondary_color");
    _mesa_enable_extension(ctx, "GL_EXT_fog_coord");
    _mesa_enable_extension(ctx, "GL_EXT_texture_lod_bias");
    /* GL_EXT_cull_vertex, also in Intel's ICD string: Mesa 6.5.3's own
     * implementation (main/clip.c, tnl/t_vb_cull.c), whose stage its Intel
     * i915 driver installs after the vertex transform (intel_context.c
     * intel_pipeline); i740_pipeline below does the same */
    _mesa_enable_extension(ctx, "GL_EXT_cull_vertex");
    /* fx-d3d89: GL_NV_blend_square. blend_factor() programs GL_SRC_COLOR /
     * GL_ONE_MINUS_SRC_COLOR and GL_DST_COLOR / GL_ONE_MINUS_DST_COLOR into
     * either factor field of the blend register, and Intel's HAL reports them
     * on both sides (gfxdd32 D3DPRIMCAPS SrcBlendCaps = DestBlendCaps =
     * 0x1B3F); Mesa 6.5.3 main/blend.c refuses the same-colour source and
     * destination factors with GL_INVALID_ENUM unless the extension is on,
     * so without it WineD3D could not reach them. */
    _mesa_enable_extension(ctx, "GL_NV_blend_square");
    /* fx-i740 round 7: GL_ARB_vertex_buffer_object, Mesa 6.5.3's core buffer
     * objects in client memory (main/bufferobj.c, the vbo module), which the
     * release's own savage, mga and i915 drivers export (their
     * card_extensions). WineD3D 9 binds buffer objects unconditionally
     * (dlls/wined3d/texture.c wined3d_texture_gl_allocate_mutable_storage:
     * glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0); 75 glBindBuffer sites); Mesa
     * 6.5.3 accepts the pixel targets without GL_EXT_pixel_buffer_object
     * (bufferobj.c _mesa_BindBufferARB), which stays unexported. */
    _mesa_enable_extension(ctx, "GL_ARB_vertex_buffer_object");
    ctx->Const.MaxTextureLodBias = 4.0F;
    _swrast_CreateContext(ctx);
    _vbo_CreateContext(ctx);
    _tnl_CreateContext(ctx);
    _swsetup_CreateContext(ctx);
    _tnl_destroy_pipeline(ctx);                       /* fx-i740 round 6: GL_EXT_cull_vertex */
    _tnl_install_pipeline(ctx, i740_pipeline);
    _swrast_allow_pixel_fog(ctx, GL_FALSE);
    _swrast_allow_vertex_fog(ctx, GL_TRUE);
    _tnl_allow_pixel_fog(ctx, GL_FALSE);
    _tnl_allow_vertex_fog(ctx, GL_TRUE);
    _tnl_init_vertices(ctx, ctx->Const.MaxArrayLockSize + 12, 32);
    TNL_CONTEXT(ctx)->Driver.RunPipeline = _tnl_run_pipeline;
    install_render(c);
    return ctx;
}

void i740_destroy_context(GLcontext *ctx)
{
    struct i740_context *c;
    if (!ctx) return;
    c = I740_CONTEXT(ctx);
    if (c) {
        flush_stream(c);
        if (c->heap)
            for (struct i740_texture *t = c->heap->resident; t; t = t->next)
                if (t->stream_ctx == c) t->stream_ctx = NULL;
    }
    _swsetup_DestroyContext(ctx);
    _tnl_DestroyContext(ctx);
    _vbo_DestroyContext(ctx);
    _swrast_DestroyContext(ctx);
    _mesa_destroy_context(ctx);
    if (c) heap_put(c->heap);
    FREE(c);
}

void i740_context_lost(GLcontext *ctx)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    c->hw_known = GL_FALSE;
    c->buffers_sent = GL_FALSE;
    c->stats.error = 0;
}

/* fx-chromefin part 16 (review r7 finding 1): split from i740_context_lost,
 * which a resume of the same session also runs. */
void i740_session_lost(GLcontext *ctx)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    c->emit.n = 0;              /* nothing of the old session is resubmitted */
    c->emit.overflow = 0;
}

unsigned i740_fallback_reasons(GLcontext *ctx) { return I740_CONTEXT(ctx)->fallback_reasons; }

void i740_get_stats(GLcontext *ctx, struct i740_stats *out)
{
    struct i740_context *c = I740_CONTEXT(ctx);
    *out = c->stats;
    if (c->heap) {
        out->evictions = c->heap->evictions; out->refusals = c->heap->refusals;
        for (const struct i740_texture *t = c->heap->resident; t; t = t->next) { out->resident++; out->resident_bytes += t->block; }
    }
}
