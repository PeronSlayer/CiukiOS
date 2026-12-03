/* SPDX-License-Identifier: MIT
 * Complete matching core/client link and screen ownership through the shared
 * libdrm personality. No sections are discarded, and no device is opened.
 * Allocation accounting tests failures independently of sandbox LSan. */
#include <unistd.h>
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dri_util.h"
#include "dri_platform.h"
#include "context.h"
#include "renderbuffer.h"
#include "texobj.h"
#ifdef GPUHIST_TRIDENT
#include "trident_dri.h"
#include "trident_context.h"
#include "../../sdk/mesa-historical/trident_render.h"
#include "../../src/kernel/drivers/video/historical/trident_verify.h"
#include "gpuhist_trident_model.h"
#include "gpuhist_trident_i1model.h"
#define RECORD TRIDENTDRIRec
#define API gpuhist_trident_api
#define INIT_VB tridentInitVB
#else
#include "s3v_dri.h"
#include "s3v_context.h"
#define RECORD S3VDRIRec
#define API gpuhist_s3v_api
#define INIT_VB s3vInitVB

#endif
/* Mesa's mtypes.h defines NDEBUG late. Re-enable the host oracle before
 * any test-only header re-includes assert.h; setup calls must execute. */
#undef NDEBUG
#include <assert.h>
#ifndef GPUHIST_TRIDENT
#include "gpuhist_s3v_model.h"
#endif
extern const struct __DriverAPIRec *API(void);
extern void *__real_malloc(size_t);
extern void *__real_calloc(size_t, size_t);
extern void __real_free(void *);
static unsigned live, attempts, fail_at;
static unsigned allocation_site, allocation_step, allocation_hits;
static unsigned core_attempts, shared_attempts, texture_attempts, core_start;
static unsigned failed_allocations;
static unsigned dma_next, resets;
static unsigned dma_calls, sends, controls, fault, fault_call;
static int send_error, control_error;
static unsigned control_fail_op;
static unsigned copied[16384], copied_words;
static drmBufMapPtr active_buffers;
static void *tracked[4096];
static void track(void *p)
{
    if (!p) return;
    for (unsigned i = 0; i < 4096; ++i) if (!tracked[i]) {
        tracked[i] = p;
        ++live;
        return;
    }
    abort();
}

void *__wrap_malloc(size_t bytes)
{
    if (++attempts == fail_at) { ++failed_allocations; return NULL; }
    void *p = __real_malloc(bytes);
    track(p);
    return p;
}
void *__wrap_calloc(size_t count, size_t bytes)
{
    if (++attempts == fail_at) { ++failed_allocations; return NULL; }
    void *p = __real_calloc(count, bytes);
    track(p);
    return p;
}
void __wrap_free(void *p)
{
    if (p) for (unsigned i = 0; i < 4096; ++i) if (tracked[i] == p) {
        tracked[i] = NULL; --live; break;
    }
    __real_free(p);
}

/* Expand the private namespace before forming linker wrapper names. These
 * invoke each real helper and fail its actual allocator, rather than
 * substituting a successful/empty core implementation. */
#define JOIN_INNER(a, b) a##b
#define JOIN(a, b) JOIN_INNER(a, b)
#define REAL(name) JOIN(__real_, name)
#define WRAP(name) JOIN(__wrap_, name)
static void allocation_begin(unsigned site)
{
    if (allocation_site == site) {
        ++allocation_hits;
        fail_at = attempts + allocation_step;
    }
}
#define HELPER(site, name) \
    extern GLboolean REAL(name)(GLcontext *); \
    GLboolean WRAP(name)(GLcontext *ctx) { \
        allocation_begin(site); \
        GLboolean result = REAL(name)(ctx); \
        if (allocation_site != 10) fail_at = 0; \
        return result; \
    }
HELPER(2, _swrast_CreateContext)
HELPER(3, _vbo_CreateContext)
HELPER(4, _tnl_CreateContext)
HELPER(5, _swsetup_CreateContext)
extern void REAL(_mesa_init_extensions)(GLcontext *);
void WRAP(_mesa_init_extensions)(GLcontext *ctx)
{
    /* The constants initializer preceding this callback allocates nothing.
     * Record the actual end of provisional shared-state construction. */
    shared_attempts = attempts - core_start;
    REAL(_mesa_init_extensions)(ctx);
}
extern GLboolean REAL(_mesa_init_texture)(GLcontext *);
GLboolean WRAP(_mesa_init_texture)(GLcontext *ctx)
{
    unsigned before = attempts;
    allocation_begin(8);
    GLboolean result = REAL(_mesa_init_texture)(ctx);
    if (result) texture_attempts = attempts - before;
    if (allocation_site == 8) fail_at = 0;
    return result;
}
extern GLcontext *REAL(_mesa_create_context)(const GLvisual *, GLcontext *,
                                            const struct dd_function_table *, void *);
GLcontext *WRAP(_mesa_create_context)(const GLvisual *visual, GLcontext *share,
                                     const struct dd_function_table *driver, void *private)
{
    unsigned before = attempts;
    core_start = before;
    allocation_begin(7);
    GLcontext *result = REAL(_mesa_create_context)(visual, share, driver, private);
    if (result) core_attempts = attempts - before;
    if (allocation_site != 10) fail_at = 0;
    return result;
}
extern struct mem_block *REAL(mmInit)(int, int);
struct mem_block *WRAP(mmInit)(int offset, int bytes)
{
    allocation_begin(1);
    struct mem_block *result = REAL(mmInit)(offset, bytes);
    if (allocation_site != 10) fail_at = 0;
    return result;
}
extern void REAL(INIT_VB)(GLcontext *);
void WRAP(INIT_VB)(GLcontext *ctx)
{
    allocation_begin(6);
    REAL(INIT_VB)(ctx);
    if (allocation_site != 10) fail_at = 0;
}
static int command(void *opaque, unsigned op, void *data, size_t size)
{
    (void)opaque;
    if (op == 0x10001 && size == sizeof(drmDMAReq)) {
        drmDMAReq *request = data;
        ++dma_calls;
        if (request->send_count) {
            ++sends;
            assert(request->send_count == 1 && !request->request_count);
            assert(request->send_list[0] >= 0 && request->send_list[0] < 2);
            int bytes = request->send_sizes[0];
            assert(bytes > 0 && bytes <= 65536 && !(bytes & 3));
            if (send_error) return send_error;
            copied_words = (unsigned)bytes / 4;
            memcpy(copied, active_buffers->list[request->send_list[0]].address, (size_t)bytes);
            return 0; /* Synchronous copy, never device DMA. */
        }
        assert(request->request_count == 1 && dma_next < 2);
        assert(!request->granted_count && request->request_size == 65536);
        request->request_list[0] = (int)dma_next++;
        request->request_sizes[0] = 65536;
        request->granted_count = 1;
        if (fault && dma_next == fault_call) switch (fault) {
        case 1: return -EIO;
        case 2: return -EBUSY;
        case 3: request->granted_count = 0; break;
        case 4: request->granted_count = 2; break;
        case 5: request->request_list[0] = -1; break;
        case 6: request->request_list[0] = 2; break;
        case 7: request->request_sizes[0] = -1; break;
        case 8: request->request_sizes[0] = 65532; break;
        case 9: request->request_sizes[0] = 65540; break;
        case 10: request->request_list[0] = 0; break;
        case 11: return 1; /* Invalid positive callback result becomes EIO. */
        case 12: request->granted_count = -1; break;
        }
        return 0;
    }
    if (op == 1 && !data && !size) { ++resets; return control_error; }
    if (op >= 10 && op <= 12 && !data && !size) {
        ++controls;
        return !control_fail_op || op == control_fail_op ? control_error : 0;
    }
    /* No command execution authority is attached to this recovery model. */
    return -EOPNOTSUPP;
}

int __wrap_ioctl(int fd, unsigned long op, ...)
{
    (void)fd; (void)op;
    abort(); /* Every raw host/guest ioctl is forbidden, including reset. */
}

#ifndef GPUHIST_TRIDENT
static void texture_allocation_test(s3vContextPtr ctx)
{
    unsigned baseline = live;
    struct gl_texture_object *object = ctx->glCtx->Driver.NewTextureObject(ctx->glCtx, 7, GL_TEXTURE_2D);
    assert(object && !object->DriverData);
    unsigned dirty = ctx->dirty, offset = ctx->TexOffset, cmd = ctx->CMD;
    fail_at = attempts + 1;
    ctx->glCtx->Driver.BindTexture(ctx->glCtx, GL_TEXTURE_2D, object);
    fail_at = 0;
    assert(!object->DriverData && ctx->glCtx->ErrorValue == GL_OUT_OF_MEMORY);
    assert(ctx->dirty == dirty && ctx->TexOffset == offset && ctx->CMD == cmd);
    ctx->glCtx->ErrorValue = GL_NO_ERROR;
    ctx->glCtx->Driver.BindTexture(ctx->glCtx, GL_TEXTURE_2D, object);
    assert(object->DriverData && !ctx->glCtx->ErrorValue);
    ctx->glCtx->Driver.DeleteTexture(ctx->glCtx, object);
    assert(live == baseline);
}

static void span_call(GLcontext *ctx, struct gl_renderbuffer *rb, unsigned op,
                      int depth, unsigned char output[8])
{
    const GLubyte rgba[2][4] = {{248, 0, 0, 255}, {0, 248, 0, 255}};
    const GLubyte rgb[2][3] = {{248, 0, 0}, {0, 248, 0}};
    const GLuint z[2] = {0x1234, 0x5678};
    const GLint x[2] = {0, 1}, y[2] = {0, 0};
    const GLubyte mask[2] = {1, 1};
    const void *values = depth ? (const void *)z : (const void *)rgba;
    switch (op) {
    case 0: rb->PutRow(ctx, rb, 2, 0, 0, values, NULL); break;
    case 1: rb->PutMonoRow(ctx, rb, 2, 0, 0, values, mask); break;
    case 2: rb->PutValues(ctx, rb, 2, x, y, values, mask); break;
    case 3: if (!depth) rb->PutMonoValues(ctx, rb, 2, x, y, values, mask); break;
    case 4: rb->GetRow(ctx, rb, 2, 0, 0, output); break;
    case 5: rb->GetValues(ctx, rb, 2, x, y, output); break;
    case 6: if (!depth) rb->PutRowRGB(ctx, rb, 2, 0, 0, rgb, NULL); break;
    default: abort();
    }
}

static void cpu_access_test(s3vContextPtr ctx, unsigned scenario, unsigned format,
                            int read_first, int texture)
{
    /* Real original span/texture functions, ordinary RAM and clip records.
     * On sticky refusal even the drawable/framebuffer are deliberately absent. */
    _Alignas(16) unsigned char pixels[32 * 32 * 4 + 1024];
    unsigned char snapshot[sizeof(pixels)], before_output[8];
    _Alignas(16) unsigned char output[8];
    memset(pixels, 0xa5, sizeof(pixels));
    memset(output, 0x5a, sizeof(output));
    drm_clip_rect_t clip = {0, 0, 32, 32};
    __DRIdrawablePrivate drawable = {.w = 32, .h = 32, .numClipRects = 1,
                                      .pClipRects = &clip};
    driRenderbuffer rb = {0};
    int depth = format == 2;
    rb.cpp = format == 1 ? 4 : 2;
    rb.pitch = 32 * rb.cpp;
    rb.Base.InternalFormat = depth ? GL_DEPTH_COMPONENT16 : GL_RGBA;
    GLvisual visual = {0};
    visual.redBits = visual.blueBits = format == 1 ? 8 : 5;
    visual.greenBits = format == 1 ? 8 : 6;
    s3vSetSpanFunctions(&rb, &visual);
    __DRIscreenPrivate *screen = ctx->driScreen;
    ctx->driDrawable = &drawable;
    screen->pFB = pixels;
    screen->fbSize = sizeof(pixels);
    int saved_offset = ctx->s3vScreen->texOffset;
    int saved_size = ctx->s3vScreen->textureSize;
    ctx->s3vScreen->texOffset = 0;
    ctx->s3vScreen->textureSize = sizeof(pixels) - 1024;
    struct mem_block block = {0};
    block.size = 4;
    struct gl_texture_image image = {0};
    GLubyte texels[8] = {248, 255, 16, 255, 128, 255, 32, 255};
    image.Width = 2; image.Height = 1; image.Data = texels;
    struct s3v_texture_object_t tex = {0};
    tex.MemBlock = &block;
    tex.texelBytes = 2;
    tex.totalSize = 4;
    tex.dirty_images = 1;
    tex.image[0].image = &image;
    const unsigned formats[] = {GL_RGB, GL_RGBA, GL_LUMINANCE, GL_INTENSITY, GL_LUMINANCE_ALPHA, GL_ALPHA};
    unsigned packed = 0;
    if (texture) {
        tex.image[0].internalFormat = formats[texture - 1];
        for (unsigned i = 0; i < 2; ++i) {
            const GLubyte *p = texels;
            unsigned r, g, b, a, pixel;
            if (texture == 1 || texture == 2) {
                p += i * (texture == 1 ? 3 : 4);
                r = p[0]; g = p[1]; b = p[2]; a = texture == 1 ? 255 : p[3];
            } else if (texture == 3 || texture == 4) {
                r = g = b = p[i]; a = p[i];
            } else if (texture == 5) {
                r = g = b = p[i * 2]; a = p[i * 2 + 1];
            } else {
                r = g = b = 255; a = p[i];
            }
            pixel = texture == 1 ? ((r & 248) << 7) | ((g & 248) << 2) | ((b & 248) >> 3) | 32768
                                : ((a & 240) << 8) | ((r & 240) << 4) | (g & 240) | (b >> 4);
            packed |= pixel << (i * 16);
        }
    }
    if (scenario == 1) {
        gpuhist_s3v_reserve(ctx, 0xb53c, 1);
        gpuhist_s3v_out(ctx, 0xfeed);
        send_error = -EIO;
    } else if (scenario == 2 || scenario == 3) {
        control_error = -EBUSY;
        control_fail_op = scenario == 2 ? 11 : 12;
    } else if (scenario == 4) {
        assert(gpuhist_s3v_control(ctx, 0xdead) == -EINVAL);
    }
    if (scenario == 4) {
        screen->pFB = NULL;
        ctx->driDrawable = NULL;
    }
    unsigned before_controls = controls, before_sends = sends;
    if (texture) s3vUploadTexImages(ctx, &tex);
    else span_call(ctx->glCtx, &rb.Base, read_first ? 4 : 0, depth, output);
    if (!scenario) {
        assert(!ctx->transport_error);
        assert(controls == before_controls + 2);
        if (texture) {
            assert(!tex.dirty_images);
            assert(((GLuint *)pixels)[0] == packed);
        } else if (!read_first) {
            unsigned row = 31 * 32;
            if (format == 1) {
                assert(((GLuint *)pixels)[row] == 0xfff80000);
                assert(((GLuint *)pixels)[row + 1] == 0xff00f800);
            } else {
                assert(((GLushort *)pixels)[row] == (depth ? 0x1234 : 0x7c00));
                assert(((GLushort *)pixels)[row + 1] == (depth ? 0x5678 : 0x03e0));
            }
        }
    } else {
        assert(ctx->transport_error == (scenario == 1 ? -EIO : scenario == 4 ? -EINVAL : -EBUSY));
        assert(ctx->glCtx->ErrorValue == GL_INVALID_OPERATION);
        if (texture) assert(tex.dirty_images == 1);
        assert(controls == before_controls + (scenario == 2 ? 1 : scenario == 3 ? 2 : 0));
        assert(sends == before_sends + (scenario == 1 ? 1 : 0));
        if (scenario != 3) {
            for (unsigned i = 0; i < sizeof(pixels); ++i) assert(pixels[i] == 0xa5);
            for (unsigned i = 0; i < sizeof(output); ++i) assert(output[i] == 0x5a);
        }
    }
    memcpy(snapshot, pixels, sizeof(pixels));
    memcpy(before_output, output, sizeof(output));
    before_controls = controls;
    before_sends = sends;
    for (unsigned op = 0; op < 7; ++op) {
        span_call(ctx->glCtx, &rb.Base, op, depth, output);
        if (scenario) {
            assert(!memcmp(snapshot, pixels, sizeof(pixels)));
            assert(!memcmp(before_output, output, sizeof(output)));
        }
    }
    if (scenario) {
        s3vUploadTexImages(ctx, &tex);
        assert(controls == before_controls && sends == before_sends);
        assert(!memcmp(snapshot, pixels, sizeof(pixels)) && tex.dirty_images == 1);
    }
    send_error = control_error = 0;
    control_fail_op = 0;
    screen->pFB = NULL;
    screen->fbSize = 0;
    ctx->s3vScreen->texOffset = saved_offset;
    ctx->s3vScreen->textureSize = saved_size;
    ctx->driDrawable = NULL;
}

static void texture_extent_test(s3vContextPtr ctx, unsigned scenario, int unallocated)
{
    _Alignas(16) unsigned char pixels[256 + 1024], snapshot[sizeof(pixels)];
    memset(pixels, 0xa5, sizeof(pixels));
    memcpy(snapshot, pixels, sizeof(pixels));
    __DRIscreenPrivate *screen = ctx->driScreen;
    s3vScreenPtr gpu = ctx->s3vScreen;
    int saved_offset = gpu->texOffset, saved_size = gpu->textureSize;
    screen->pFB = pixels;
    screen->fbSize = sizeof(pixels);
    gpu->texOffset = 32;
    gpu->textureSize = 128;
    struct mem_block block = {.ofs = 8, .size = 64};
    GLubyte texels[16] = {248, 255, 16, 255, 128, 255, 32, 255,
                          248, 255, 16, 255, 128, 255, 32, 255};
    struct gl_texture_image image = {0};
    image.Width = 2; image.Height = 1; image.Data = texels;
    struct gl_texture_image second = image;
    struct s3v_texture_object_t tex = {0};
    tex.MemBlock = unallocated ? NULL : &block;
    tex.BufAddr = 40;
    tex.texelBytes = 2;
    tex.totalSize = 64;
    tex.lastLevel = 1;
    tex.dirty_images = 3;
    tex.image[0].image = &image;
    tex.image[1].image = &second;
    tex.image[0].internalFormat = tex.image[1].internalFormat = GL_RGBA;
    tex.image[1].offset = 8;
    switch (scenario) {
    case 0: break;
    case 1: screen->pFB = NULL; break;
    case 2: screen->fbSize = 0; break;
    case 3: screen->fbSize = 159 + 1024; break;
    case 4: gpu->texOffset = -1; break;
    case 5: gpu->textureSize = 0; break;
    case 6: gpu->textureSize = -1; break;
    case 7: gpu->texOffset = INT_MAX; break;
    case 8: gpu->textureSize = INT_MAX; break;
    case 9: tex.totalSize = 0; break;
    case 10: tex.totalSize = -1; break;
    case 11: tex.totalSize = 129; break;
    case 12: tex.texelBytes = 4; break;
    case 13: tex.firstLevel = -1; break;
    case 14: tex.firstLevel = 2; break;
    case 15: tex.lastLevel = S3V_TEX_MAXLEVELS; break;
    case 16: block.ofs = -1; break;
    case 17: block.size = 0; break;
    case 18: block.size = 63; break;
    case 19: block.ofs = INT_MAX; break;
    case 20: block.size = INT_MAX; break;
    case 21: ++tex.BufAddr; break;
    case 22: tex.image[0].offset = -1; break;
    case 23: tex.image[1].offset = -1; break;
    case 24: tex.image[1].offset = 64; break;
    case 25: tex.image[1].offset = 62; break; /* Round-up crosses end. */
    case 26: second.Width = 0; break;
    case 27: second.Height = -1; break;
    case 28: second.Width = INT_MAX; second.Height = 2; break;
    case 29: second.Width = 3; break; /* Upstream drops odd tail texel. */
    case 30: tex.image[1].internalFormat = GL_COLOR_INDEX; break;
    case 31: tex.image[1].internalFormat = -1; break;
    case 32: second.Data = (void *)(UINTPTR_MAX - 1); break;
    case 33: screen->pFB = (void *)(UINTPTR_MAX - 15); break;
    case 34: screen->pFB = pixels + 1; break;
    case 35: tex.image[1].offset = INT_MAX; break;
    case 36: second.Width = -1; break;
    case 37: screen->fbSize = -1; break;
    case 38: tex.totalSize = 60; tex.image[1].offset = 56; break;
    case 39:
        block.ofs = 64; tex.BufAddr = 96;
        second.Width = 4; tex.image[1].offset = 56;
        break; /* Exact heap/block end: [152,160). */
    case 40: gpu->texOffset = 33; block.ofs = 7; break;
    case 41: screen->fbSize = 160 + 1024; break; /* Exact usable heap end. */
    case 42: screen->fbSize = 160 + 1023; break; /* Only cursor exclusion rejects. */
    case 43: screen->fbSize = 1024; break;
    case 44: screen->fbSize = 1023; break;
    case 45: screen->fbSize = 1; break;
    default: abort();
    }
    unsigned before_controls = controls, before_sends = sends, before_attempts = attempts;
    GLuint addresses[S3V_TEX_MAXLEVELS];
    memcpy(addresses, tex.TextureBaseAddr, sizeof(addresses));
    s3vUploadTexImages(ctx, &tex);
    assert(attempts == before_attempts);
    if (!scenario || (scenario >= 38 && scenario <= 41)) {
        assert(!unallocated && !ctx->transport_error && !ctx->glCtx->ErrorValue);
        assert(!tex.dirty_images && controls == before_controls + 2);
        unsigned first = scenario == 39 ? 96 : 40;
        unsigned last = scenario == 38 ? 96 : scenario == 39 ? 152 : 48;
        assert(tex.TextureBaseAddr[0] == first && tex.TextureBaseAddr[1] == last);
        /* Compare exact packed values and every untouched byte. */
        const GLuint packed = 0xf8f2fff1u;
        memcpy(snapshot + first, &packed, 4);
        memcpy(snapshot + last, &packed, 4);
        if (scenario == 39) memcpy(snapshot + last + 4, &packed, 4);
    } else {
        assert(ctx->transport_error == -EINVAL && ctx->glCtx->ErrorValue == GL_INVALID_OPERATION);
        assert(tex.dirty_images == 3 && controls == before_controls);
        assert(!memcmp(addresses, tex.TextureBaseAddr, sizeof(addresses)));
        assert(tex.MemBlock == (unallocated ? NULL : &block));
        /* Sticky refusal cannot retry a write, even with corrected metadata. */
        screen->pFB = pixels;
        s3vUploadTexImages(ctx, &tex);
        assert(controls == before_controls && attempts == before_attempts);
    }
    assert(sends == before_sends && !memcmp(snapshot, pixels, sizeof(pixels)));
    screen->pFB = NULL;
    screen->fbSize = 0;
    gpu->texOffset = saved_offset;
    gpu->textureSize = saved_size;
}

static void span_extent_test(s3vContextPtr ctx, unsigned scenario, unsigned format, int back)
{
    _Alignas(16) unsigned char pixels[4096 + 1024], snapshot[sizeof(pixels)], output[8];
    memset(pixels, 0xa5, sizeof(pixels));
    memcpy(snapshot, pixels, sizeof(pixels));
    memset(output, 0x5a, sizeof(output));
    __DRIscreenPrivate *screen = ctx->driScreen;
    int saved_width = screen->fbWidth, saved_height = screen->fbHeight;
    screen->pFB = pixels;
    screen->fbSize = sizeof(pixels);
    screen->fbWidth = screen->fbHeight = 32;
    drm_clip_rect_t clips[2] = {{0, 0, 32, 32}, {0, 0, 32, 32}};
    __DRIdrawablePrivate draw = {.w = 32, .h = 32, .numClipRects = 1, .pClipRects = clips};
    ctx->driDrawable = &draw;
    int depth = format == 2;
    driRenderbuffer rb = {0};
    rb.cpp = format == 1 ? 4 : 2;
    rb.pitch = 32 * rb.cpp;
    rb.backBuffer = back;
    rb.Base.InternalFormat = depth ? GL_DEPTH_COMPONENT16 : GL_RGBA;
    GLvisual visual = {0};
    visual.redBits = visual.blueBits = format == 1 ? 8 : 5;
    visual.greenBits = format == 1 ? 8 : 6;
    s3vSetSpanFunctions(&rb, &visual);
    switch (scenario) {
    case 0: break;
    case 1: screen->pFB = NULL; break;
    case 2: screen->fbSize = 0; break;
    case 3: screen->fbSize = 32 * 32 * rb.cpp + 1024 - 1; break;
    case 4: rb.offset = -1; break;
    case 5: rb.offset = 1; break;
    case 6: rb.offset = INT_MAX; break;
    case 7: screen->fbWidth = 0; break;
    case 8: screen->fbHeight = 0; break;
    case 9: draw.x = -1; break;
    case 10: draw.y = -1; break;
    case 11: draw.w = 0; break;
    case 12: draw.h = 0; break;
    case 13: draw.x = 1; break;
    case 14: draw.y = 1; break;
    case 15: draw.w = INT_MAX; break;
    case 16: draw.h = INT_MAX; break;
    case 17: draw.numClipRects = -1; break;
    case 18: draw.pClipRects = NULL; break;
    case 19: ++clips[0].x2; break;
    case 20: ++clips[0].y2; break;
    case 21: clips[0].x1 = 33; break;
    case 22: clips[0].y1 = 33; break;
    case 23: rb.Base.InternalFormat = GL_COLOR_INDEX; break;
    case 24: rb.cpp = 0; break;
    case 25: rb.cpp = 3; break;
    case 26: screen->pFB = (void *)(UINTPTR_MAX - 15); break;
    case 27: screen->pFB = pixels + 1; break;
    case 28: draw.pClipRects = (void *)(UINTPTR_MAX - 3); break;
    case 29: draw.x = 1; draw.w = 31; break;
    case 30: draw.y = 1; draw.h = 31; break;
    case 31: draw.numClipRects = 2; ++clips[1].x2; break;
    case 32: ctx->driScreen = NULL; break;
    case 33: ctx->driDrawable = NULL; break;
    case 34:
        draw.x = 2; draw.y = 3; draw.w = draw.h = 2;
        clips[0] = (drm_clip_rect_t){2, 3, 4, 5}; rb.offset = 64;
        break;
    case 35:
        draw.w = 33; draw.h = 2; screen->fbWidth = 64; screen->fbHeight = 2;
        clips[0] = (drm_clip_rect_t){0, 0, 33, 2};
        break;
    case 36: draw.numClipRects = 0; draw.pClipRects = NULL; break;
    case 37: screen->fbSize = 1024; break;
    case 38: screen->fbSize = 1023; break;
    case 39: screen->fbSize = 1; break;
    case 40: screen->fbSize = -1; break;
    case 41: /* Refuse a cursor crossing even with no visible pixels. */
        screen->fbSize = 32 * 32 * rb.cpp + 1024 - 1;
        draw.numClipRects = 0; draw.pClipRects = NULL;
        break;
    case 42: /* Nonzero base crosses by one byte, not an alignment failure. */
        rb.offset = 64;
        screen->fbSize = 64 + 32 * 32 * rb.cpp + 1024 - 1;
        break;
    default: abort();
    }
    unsigned before_controls = controls, before_sends = sends;
    if (!scenario || (scenario >= 34 && scenario <= 36)) {
        /* The three original formulas determine where y=0 lands after flip. Round 20: the back plane has the
         * screen's pitch (one geometry for the engine, the kernel's planes and these spans; the original
         * ((w + 31) & ~31) window pitch is patched out, PATCHES.md), so back and front rows share it. */
        (void)back;
        unsigned pitch = depth ? draw.w * 2u : (unsigned)screen->fbWidth * rb.cpp;
        /* round 20: the 16 bit depth spans index rows by the renderbuffer's own pitch (the original
         * `_y*dPriv->w*2` is patched to the plane pitch, `pitch` of LOCAL_DEPTH_VARS); the transport's bound
         * below stays the original conservative w*2 row */
        unsigned first = rb.offset + (draw.h - 1u) * (depth ? (unsigned)rb.pitch : pitch);
        if (!depth && !back) first += draw.x * rb.cpp + draw.y * pitch;
        screen->fbSize = rb.offset + (draw.h - 1u) * pitch + draw.w * rb.cpp + 1024;
        if (!depth && !back) screen->fbSize += draw.x * rb.cpp + draw.y * pitch;
        span_call(ctx->glCtx, &rb.Base, 0, depth, output);
        span_call(ctx->glCtx, &rb.Base, 4, depth, output);
        assert(!ctx->transport_error && !ctx->glCtx->ErrorValue);
        assert(controls == before_controls + 4);
        if (scenario != 36) {
            if (depth) {
                const GLushort z[2] = {0x1234, 0x5678};
                const GLuint expected[2] = {0x1234, 0x5678};
                memcpy(snapshot + first, z, sizeof(z));
                assert(!memcmp(output, expected, sizeof(expected)));
            } else if (format == 1) {
                const GLuint values[2] = {0xfff80000, 0xff00f800};
                memcpy(snapshot + first, values, sizeof(values));
            } else {
                const GLushort values[2] = {0x7c00, 0x03e0};
                memcpy(snapshot + first, values, sizeof(values));
            }
            if (!depth) {
                const GLubyte expected[8] = {248, 0, 0, 255, 0, 248, 0, 255};
                assert(!memcmp(output, expected, sizeof(expected)));
            }
        } else for (unsigned i = 0; i < sizeof(output); ++i) assert(output[i] == 0x5a);
    } else {
        for (unsigned op = 0; op < 7; ++op) {
            if (depth && (op == 3 || op == 6)) continue;
            /* Each callback independently reaches its own preflight. */
            ctx->transport_error = 0; ctx->glCtx->ErrorValue = GL_NO_ERROR;
            span_call(ctx->glCtx, &rb.Base, op, depth, output);
            assert(ctx->transport_error == -EINVAL && ctx->glCtx->ErrorValue == GL_INVALID_OPERATION);
            assert(controls == before_controls && sends == before_sends);
            assert(!memcmp(snapshot, pixels, sizeof(pixels)));
            for (unsigned i = 0; i < sizeof(output); ++i) assert(output[i] == 0x5a);
        }
        ctx->driScreen = NULL; ctx->driDrawable = NULL;
        span_call(ctx->glCtx, &rb.Base, 4, depth, output);
        assert(controls == before_controls); /* Sticky refusal precedes metadata access. */
    }
    assert(sends == before_sends && !memcmp(snapshot, pixels, sizeof(pixels)));
    ctx->driScreen = screen;
    ctx->driDrawable = NULL;
    screen->pFB = NULL; screen->fbSize = 0;
    screen->fbWidth = saved_width; screen->fbHeight = saved_height;
}

static void allocated_texture_extent_test(s3vContextPtr ctx, int outside_heap)
{
    unsigned baseline = live;
    _Alignas(16) unsigned char pixels[256 + 1024], snapshot[sizeof(pixels)];
    memset(pixels, 0xa5, sizeof(pixels));
    memcpy(snapshot, pixels, sizeof(pixels));
    __DRIscreenPrivate *screen = ctx->driScreen;
    s3vScreenPtr gpu = ctx->s3vScreen;
    int saved_offset = gpu->texOffset, saved_size = gpu->textureSize;
    screen->pFB = pixels; screen->fbSize = sizeof(pixels);
    gpu->texOffset = 32; gpu->textureSize = 128;
    /* Real original mmAllocMem, list movement and texture destructor. The
     * second case deliberately makes the allocator's existing arena differ
     * from the supplied heap extent, so post-selection preflight must refuse. */
    struct mem_block *reserved = outside_heap ? mmAllocMem(ctx->texHeap, 4096, 0, 0) : NULL;
    assert(!outside_heap || reserved);
    struct gl_texture_object *object = ctx->glCtx->Driver.NewTextureObject(ctx->glCtx, 27, GL_TEXTURE_2D);
    assert(object);
    ctx->glCtx->Driver.BindTexture(ctx->glCtx, GL_TEXTURE_2D, object);
    s3vTextureObjectPtr tex = object->DriverData;
    assert(tex && !tex->MemBlock);
    GLubyte texels[8] = {248, 255, 16, 255, 128, 255, 32, 255};
    struct gl_texture_image image = {0};
    image.Width = 2; image.Height = 1; image.Data = texels;
    tex->totalSize = 64; tex->texelBytes = 2;
    tex->lastLevel = 1; tex->dirty_images = 3;
    tex->image[0].image = tex->image[1].image = &image;
    tex->image[0].internalFormat = tex->image[1].internalFormat = GL_RGBA;
    tex->image[1].offset = 8;
    unsigned before_controls = controls, before_sends = sends;
    s3vUploadTexImages(ctx, tex);
    assert(tex->MemBlock && ctx->TexObjList.next == tex);
    assert(tex->MemBlock->ofs == (outside_heap ? 4096 : 0));
    if (outside_heap) {
        assert(ctx->transport_error == -EINVAL && ctx->glCtx->ErrorValue == GL_INVALID_OPERATION);
        assert(tex->dirty_images == 3 && controls == before_controls);
        assert(!tex->TextureBaseAddr[0] && !tex->TextureBaseAddr[1]);
    } else {
        assert(!ctx->transport_error && !ctx->glCtx->ErrorValue && !tex->dirty_images);
        assert(controls == before_controls + 2);
        const GLuint packed = 0xf8f2fff1u;
        memcpy(snapshot + 32, &packed, 4); memcpy(snapshot + 40, &packed, 4);
    }
    assert(sends == before_sends && !memcmp(snapshot, pixels, sizeof(pixels)));
    ctx->glCtx->Driver.DeleteTexture(ctx->glCtx, object);
    if (reserved) mmFreeMem(reserved);
    assert(ctx->TexObjList.next == &ctx->TexObjList && live == baseline);
    screen->pFB = NULL; screen->fbSize = 0;
    gpu->texOffset = saved_offset; gpu->textureSize = saved_size;
}

static void transport_test(s3vContextPtr ctx)
{
    assert(!ctx->transport_error && !ctx->packet_remaining && !ctx->bufCount);
    unsigned old_sends = sends;
    gpuhist_s3v_reserve(ctx, 0xb53c, 1);
    gpuhist_s3v_out(ctx, 0x12345678);
    assert(ctx->bufCount == 2 && !ctx->packet_remaining);
    gpuhist_s3v_flush(ctx);
    assert(sends == old_sends + 1 && copied_words == 2);
    assert(copied[0] == ((0xb53cu << 14) | 1u) && copied[1] == 0x12345678);
    assert(!ctx->bufCount && ctx->_bufNum == 1);
    ctx->_buf[0][1] = 0;
    assert(copied[1] == 0x12345678); /* Owner's completed copy is independent. */
    for (unsigned i = 0; i < 8192; ++i) {
        gpuhist_s3v_reserve(ctx, 0xb53c, 1);
        gpuhist_s3v_out(ctx, i);
    }
    assert(ctx->bufCount == ctx->bufSize && sends == old_sends + 1);
    gpuhist_s3v_reserve(ctx, 0xb53c, 1); /* Exact-full buffer flushes once. */
    gpuhist_s3v_out(ctx, 42);
    assert(!ctx->transport_error && ctx->bufCount == 2 && sends == old_sends + 2);
    gpuhist_s3v_flush(ctx);
    assert(!ctx->bufCount && copied[1] == 42);
    unsigned prior_controls = controls;
    assert(!gpuhist_s3v_control(ctx, 10) && !gpuhist_s3v_control(ctx, 11) &&
           !gpuhist_s3v_control(ctx, 12));
    assert(controls == prior_controls + 3);
}

static void transport_failure(s3vContextPtr ctx, unsigned scenario)
{
    if (scenario == 0) {
        send_error = -EIO;
        gpuhist_s3v_reserve(ctx, 0xb53c, 1);
        gpuhist_s3v_out(ctx, 0xfeed);
        unsigned old = sends;
        gpuhist_s3v_flush(ctx);
        assert(ctx->transport_error == -EIO && sends == old + 1 && ctx->bufCount == 2);
    } else if (scenario == 1) {
        gpuhist_s3v_reserve(ctx, 0xb53c, 1);
        gpuhist_s3v_flush(ctx); /* Incomplete packet is never sent. */
        assert(ctx->transport_error == -EINVAL);
    } else if (scenario == 2) {
        gpuhist_s3v_reserve(ctx, 0xb53c, 65536);
        assert(ctx->transport_error == -EINVAL);
    } else if (scenario == 3) {
        gpuhist_s3v_out(ctx, 1); /* No reservation. */
        assert(ctx->transport_error == -EINVAL);
    } else if (scenario == 4) {
        control_error = -EBUSY;
        assert(gpuhist_s3v_control(ctx, 11) == -EBUSY);
    } else if (scenario == 5) {
        assert(gpuhist_s3v_control(ctx, 0xdead) == -EINVAL);
    } else if (scenario == 6) {
        gpuhist_s3v_reserve(ctx, 0xb53c, 1);
        gpuhist_s3v_reserve(ctx, 0xb53c, 1); /* Nested packet. */
        assert(ctx->transport_error == -EINVAL);
    }
    assert(ctx->glCtx->ErrorValue == GL_INVALID_OPERATION);
    unsigned calls = dma_calls, old_controls = controls, old_resets = resets;
    unsigned count = ctx->bufCount, remain = ctx->packet_remaining;
    unsigned *pointer = ctx->buf;
    int error = ctx->transport_error;
    gpuhist_s3v_out(ctx, 0xbad);
    gpuhist_s3v_reserve(ctx, 0xb53c, 1);
    gpuhist_s3v_flush(ctx);
    assert(gpuhist_s3v_control(ctx, 1) == error);
    assert(gpuhist_s3v_dma_init(ctx) == error);
    assert(dma_calls == calls && controls == old_controls && resets == old_resets);
    assert(ctx->buf == pointer && ctx->bufCount == (int)count && ctx->packet_remaining == remain);
    send_error = control_error = 0;
}
#endif

static void hash_utilities(void)
{
    for (unsigned i = 1; i <= 2; ++i) {
        attempts = 0; fail_at = i;
        assert(!drmHashCreate());
        assert(!live);
    }
    fail_at = 0;
    void *table = drmHashCreate();
    assert(table && live == 1);
    for (unsigned long i = 0; i < 1024; ++i) {
        unsigned long key = i | (i << (sizeof(long) == 8 ? 32 : 16));
        assert(drmHashInsert(table, key, (void *)(uintptr_t)(i + 1)) == 0);
        assert(drmHashInsert(table, key, NULL) == 1);
        void *value = NULL;
        assert(drmHashLookup(table, key, &value) == 0 && (uintptr_t)value == i + 1);
    }
    attempts = 0; fail_at = 1;
    assert(drmHashInsert(table, ~0ul, NULL) == -1);
    fail_at = 0;
    void *value = NULL;
    assert(drmHashLookup(table, ~0ul, &value) == 1);
    unsigned char seen[1024] = {0};
    unsigned count = 0;
    unsigned long key;
    for (int more = drmHashFirst(table, &key, &value); more == 1;
         more = drmHashNext(table, &key, &value)) {
        unsigned long i = (uintptr_t)value - 1;
        assert(i < 1024 && !seen[i]);
        seen[i] = 1; ++count;
        assert(key == (i | (i << (sizeof(long) == 8 ? 32 : 16))));
    }
    assert(count == 1024);
    assert(drmHashDelete(table, 0) == 0 && drmHashDelete(table, 0) == 1);
    assert(drmHashDestroy(table) == 0 && !live);
    puts("Original libdrm hash/PRNG: allocation rollback, 1024 full-width keys, collisions, iteration and teardown PASS");
}

static void buffer_test(const struct __DriverAPIRec *api, __DRIscreenPrivate *screen,
                        const __GLcontextModes *visual, unsigned baseline)
{
    __DRIdrawablePrivate drawable = {.driScreenPriv = screen, .w = 32, .h = 32};
    for (unsigned depth = 16; depth <= 24; depth += 8) for (unsigned back = 0; back < 2; ++back)
    for (unsigned soft = 0; soft < 4; ++soft) {
        __GLcontextModes config = *visual;
        config.depthBits = depth;
        config.doubleBufferMode = back;
        config.stencilBits = (soft & 1) ? 8 : 0;
        config.accumRedBits = config.accumGreenBits = config.accumBlueBits =
            config.accumAlphaBits = (soft & 2) ? 16 : 0;
        assert(!api->CreateBuffer(screen, &drawable, &config, GL_TRUE));
        assert(!drawable.driverPrivate && live == baseline);
        attempts = 0;
        assert(api->CreateBuffer(screen, &drawable, &config, GL_FALSE));
        unsigned count = attempts;
        assert(count == 3 + back + !!(soft & 1) + !!(soft & 2) && live == baseline + count);
        GLframebuffer *fb = drawable.driverPrivate;
        assert(!!fb->Attachment[BUFFER_STENCIL].Renderbuffer == !!(soft & 1));
        assert(!!fb->Attachment[BUFFER_ACCUM].Renderbuffer == !!(soft & 2));
        api->DestroyBuffer(&drawable);
        assert(!drawable.driverPrivate && live == baseline);
        for (unsigned i = 1; i <= count; ++i) {
            attempts = 0; fail_at = i;
            assert(!api->CreateBuffer(screen, &drawable, &config, GL_FALSE));
            fail_at = 0;
            assert(!drawable.driverPrivate && live == baseline);
        }
    }
    puts("Original drawable factory: every framebuffer/front/back/depth/stencil/accum allocation fails cleanly; all 16 drawable configurations PASS");
}

#ifndef GPUHIST_TRIDENT
static void gl_triangle_test(s3vContextPtr driver)
{
    /* Real API -> matching VBO/TNL -> original ViRGE driver -> copied staging
     * -> independent register decoder. No primitive probe or software GL. */
    const GLfloat source[3][3] = {{-.75f, -.75f, -1},
                                  {.75f, -.75f, -1}, {-.75f, .75f, -1}};
    const unsigned permutations[6][3] = {{0,1,2}, {0,2,1}, {1,0,2},
                                         {1,2,0}, {2,0,1}, {2,1,0}};
    uint32_t reference[32][32];
    glColor3ub(255, 128, 64);
    glEnableClientState(GL_VERTEX_ARRAY);
    for (unsigned p = 0; p < 6; ++p) {
        GLfloat vertices[3][3];
        for (unsigned i = 0; i < 3; ++i)
            memcpy(vertices[i], source[permutations[p][i]], sizeof(vertices[i]));
        glVertexPointer(3, GL_FLOAT, 0, vertices);
        unsigned before = sends;
        copied_words = 0;
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glFlush();
        assert(glGetError() == GL_NO_ERROR);
        assert(!driver->Fallback && !driver->transport_error && sends == before + 1);
        memset(framebuffer, 0, sizeof(framebuffer));
        unsigned triangles = 0;
        for (unsigned pos = 0; pos < copied_words;) {
            unsigned header = copied[pos], words = (header & 65535) + 1;
            assert(words <= copied_words - pos);
            if (header == ((0xb53cu << 14) | 17u)) {
                assert(rasterize(copied + pos) == 300);
                ++triangles;
            } else {
                /* Capture grammar only: these state packets are not a
                 * production verifier or hardware execution permission. */
                assert(header == ((0xb500u << 14) | 1u) ||
                       header == ((0xb4d4u << 14) | 12u));
            }
            pos += words;
        }
        assert(triangles == 1 && framebuffer[16][8] == 0xffff8040u);
        assert(framebuffer[31][31] == 0 && framebuffer[2][2] == 0);
        if (!p) memcpy(reference, framebuffer, sizeof(reference));
        else assert(!memcmp(reference, framebuffer, sizeof(reference)));
    }
    glDisableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(3, GL_FLOAT, 0, NULL);
    puts("Actual ViRGE glDrawArrays: six permutations, copied original packets, no software fallback, 300 matching colour pixels PASS");
}
#else
static void verify_gl_capture(const struct gpuhist_trident_capture *sink, unsigned chip)
{
    /* Trusted fixture surfaces, separate from all client register values.
     * Host storage only: this test does not supply a display owner's lease. */
    struct gpuhist_trident_binding b = {.owner = 17, .generation = 7,
        .device = chip, .width = 32, .height = 32, .framebuffer_bytes = 12288,
        .x2 = 32, .y2 = 32,
        .colour = {.owner = 17, .generation = 7, .pitch = 128, .cpp = 4, .bytes = 4096},
        .depth = {.owner = 17, .generation = 7, .offset = 4096,
                  .pitch = 128, .cpp = 4, .bytes = 4096}};
    struct gpuhist_trident_pair copy[46];
    assert(sink->count <= 46);
    for (unsigned i = 0; i < sink->count; ++i)
        copy[i] = (struct gpuhist_trident_pair){sink->pairs[i].reg,
            sink->pairs[i].value, sink->pairs[i].width};
    assert(!gpuhist_trident_verify(&b, copy, sink->count));
}
static void gl_triangle_test_for_device(tridentContextPtr driver, unsigned chip)
{
    /* Real API and original transform/clip/TNL; only the missing hardware
     * triangle slot is a CiukiOS addition. No debug/probe emitter is called. */
    const GLfloat source[3][3] = {{-.75f, -.75f, -1},
                                  {.75f, -.75f, -1}, {-.75f, .75f, -1}};
    const unsigned permutations[6][3] = {{0,1,2}, {0,2,1}, {1,0,2},
                                         {1,2,0}, {2,0,1}, {2,1,0}};
    tridentScreenPtr s = driver->tridentScreen;
    tridentScreenRec saved = *s;
    TRIDENTDRIPtr record = driver->driScreen->pDevPriv;
    unsigned saved_device = record->deviceID;
    int saved_bytes = driver->driScreen->fbSize;
    struct gpuhist_pair pairs[46];
    struct gpuhist_trident_capture sink = {pairs, 0, 46, 0};
    s->mmio.map = (void *)&sink;
    s->cpp = 4; s->depthOffset = 4096; s->depthPitch = 32;
    s->frontOffset = s->backOffset = 0;
    s->frontPitch = s->backPitch = 32;
    record->deviceID = chip;
    driver->drawOffset = 0; driver->drawPitch = 32;
    driver->driScreen->fbSize = 12288;
    glColor3ub(255, 128, 64);
    glEnableClientState(GL_VERTEX_ARRAY);
    for (unsigned p = 0; p < 6; ++p) {
        GLfloat vertices[3][3];
        for (unsigned i = 0; i < 3; ++i)
            memcpy(vertices[i], source[permutations[p][i]], sizeof(vertices[i]));
        glVertexPointer(3, GL_FLOAT, 0, vertices);
        sink.count = 0;
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glFlush();
        GLenum error = glGetError();
        if (error || sink.error) {
            fprintf(stderr, "XP GL error=%x sink=%d format=%u size=%u stride=%u pitch=%d\n",
                error, sink.error, driver->vertex_format, driver->vertex_size,
                driver->vertex_stride_shift, driver->drawPitch);
            for (unsigned j = 0; j < 3; ++j) {
                const float *v = (void *)(driver->verts + (j << driver->vertex_stride_shift));
                fprintf(stderr, "TNL vertex %u: %g %g %g\n", j, v[0], v[1], v[2]);
            }
        }
        assert(error == GL_NO_ERROR);
        assert(driver->vertex_stride_shift == 4);
        assert(!driver->Fallback && !sink.error && sink.count == (chip == 0x8500 ? 15 : 23));
        verify_gl_capture(&sink, chip);
        /* Decode the FIFO independently: viewport scale/flip and application
         * colour must survive real Mesa vertex generation, in every order. */
        struct gpuhist_trident_model_vertex raster[3];
        for (unsigned i = 0; i < 3; ++i) {
            float x, y;
            unsigned at = chip == 0x8500 ? 6 + i * 3 : 11 + i * 4;
            if (chip == 0x8500) {
                assert(pairs[at].reg == 0x2140 + i * 12);
                memcpy(&x, &pairs[at+1].value, sizeof(x));
                memcpy(&y, &pairs[at+2].value, sizeof(y));
                assert(pairs[at].value == 0xffff8040u);
            } else {
                assert(pairs[at].reg == 0x2820 && pairs[at+1].reg == 0x2824);
                memcpy(&x, &pairs[at].value, sizeof(x));
                memcpy(&y, &pairs[at+1].value, sizeof(y));
                assert(pairs[at+3].value == 0xffff8040u);
            }
            assert(x == (source[permutations[p][i]][0] + 1) * 16);
            assert(y == (1 - source[permutations[p][i]][1]) * 16 + .125f);
            raster[i] = (struct gpuhist_trident_model_vertex){x, y, 0xffff8040};
        }
        uint32_t pixels[32][32] = {{0}};
        assert(gpuhist_trident_raster(raster, pixels) == 276);
        assert(pixels[16][8] == 0xffff8040u && !pixels[31][31]);
    }
    /* The viewport's original SUBPIXEL_Y offset puts a clipped vertex
     * at height + 0.125. Hardware clipping, rather than an invented client
     * position cap, must retain this valid full-frustum draw. */
    const GLfloat boundary[3][3] = {{-1, -1, -1}, {1, -1, -1}, {-1, 1, -1}};
    glVertexPointer(3, GL_FLOAT, 0, boundary);
    sink.count = 0;
    glDrawArrays(GL_TRIANGLES, 0, 3);
    assert(glGetError() == GL_NO_ERROR && !sink.error);
    assert(sink.count == (chip == 0x8500 ? 15 : 23));
    verify_gl_capture(&sink, chip);
    /* The loop-local permuted arrays have expired; these later fault draws
     * must point at the function-lifetime source instead. */
    glVertexPointer(3, GL_FLOAT, 0, source);
    /* Full Mesa dispatch must preserve the cursor reservation too. Keep
     * all packets/clips valid and move only the reported physical end. */
    for (unsigned tail = 0; tail < (chip == 0x9910 ? 2u : 1u); ++tail) {
        driver->driScreen->fbSize = tail ? 12287 : 8191;
        sink.count = 0;
        glDrawArrays(GL_TRIANGLES, 0, 3);
        assert(glGetError() == GL_INVALID_OPERATION && sink.error == -EINVAL && !sink.count);
        sink.error = 0;
    }
    driver->driScreen->fbSize = 12288;
    /* Ordinary application quads reach the checked splitter. The original
     * experimental quad never runs, and flat colour is the last quad vertex
     * for both triangles. Capacity refusal cannot leave half a quad. */
    glShadeModel(GL_FLAT);
    sink.count = 0;
    glBegin(GL_QUADS);
    glColor3ub(255, 0, 0); glVertex3f(-.75, -.75, -1);
    glColor3ub(0, 255, 0); glVertex3f(.75, -.75, -1);
    glColor3ub(0, 0, 255); glVertex3f(.75, .75, -1);
    glColor3ub(127, 63, 31); glVertex3f(-.75, .75, -1);
    glEnd(); glFlush();
    unsigned words = chip == 0x8500 ? 15 : 23;
    assert(glGetError() == GL_NO_ERROR && !sink.error && sink.count == 2 * words);
    verify_gl_capture(&sink, chip);
    for (unsigned tri = 0; tri < 2; ++tri) for (unsigned i = 0; i < 3; ++i) {
        unsigned colour = tri * words + (chip == 0x8500 ? 6 + i * 3 : 14 + i * 4);
        assert(pairs[colour].value == 0xff7f3f1fu);
    }
    sink.count = 0; sink.capacity = 2 * words - 1;
    glBegin(GL_QUADS);
    glVertex3f(-.75, -.75, -1); glVertex3f(.75, -.75, -1);
    glVertex3f(.75, .75, -1); glVertex3f(-.75, .75, -1);
    glEnd(); glFlush();
    assert(glGetError() == GL_INVALID_OPERATION && sink.error == -ENOSPC && !sink.count);
    sink.error = 0; sink.capacity = 46;
    glShadeModel(GL_SMOOTH);
    sink.count = 0; sink.capacity = chip == 0x8500 ? 14 : 22;
    glDrawArrays(GL_TRIANGLES, 0, 3);
    assert(glGetError() == GL_INVALID_OPERATION);
    assert(sink.error == -ENOSPC && !sink.count);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    assert(glGetError() == GL_INVALID_OPERATION); /* Sticky error, no lost draw. */
    assert(sink.error == -ENOSPC && !sink.count);
    sink.error = 0; sink.capacity = 46;
    glEnable(GL_DEPTH_TEST);
    if (chip == 0x8500) {
        /* i1 expresses Z in its documented scene record: one 20-pair record
         * with the Z block, verified against the 16-bit Z surface of this
         * fixture's visual. XP keeps Mesa's software path below. */
        sink.count = 0; sink.capacity = 46;
        glDrawArrays(GL_TRIANGLES, 0, 3);
        assert(glGetError() == GL_NO_ERROR && !sink.error && sink.count == 20);
        struct gpuhist_trident_binding zb = {.owner = 17, .generation = 7, .device = chip,
            .width = 32, .height = 32, .framebuffer_bytes = 12288, .x2 = 32, .y2 = 32,
            .colour = {.owner = 17, .generation = 7, .pitch = 128, .cpp = 4, .bytes = 4096},
            .depth = {.owner = 17, .generation = 7, .offset = 4096, .pitch = 64, .cpp = 2, .bytes = 2048}};
        struct gpuhist_trident_pair zcopy[46];
        for (unsigned i = 0; i < sink.count; ++i)
            zcopy[i] = (struct gpuhist_trident_pair){pairs[i].reg, pairs[i].value, pairs[i].width};
        assert(!gpuhist_trident_verify(&zb, zcopy, sink.count));
        /* fx-tridentxp round 4: the command follows the state it uses (VT8601A p.126, the vendor's order) */
        assert(pairs[3].reg == 0x21d8 && pairs[5].reg == 0x2144 && (pairs[5].value & (1u << 26)));
        /* fx-tridentxp round 3: fog is the vendor ICD's CPU fog of the vertex
         * colours (untextured), so a fogged Z triangle is still one record. */
        sink.count = 0;
        glEnable(GL_FOG);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glDisable(GL_FOG);
        assert(glGetError() == GL_NO_ERROR && !sink.error && sink.count == 20);
        /* A colour logic op is outside the documented grammar: Mesa's software
         * path, whose CPU access has no bound owner in this fixture. */
        glEnable(GL_COLOR_LOGIC_OP);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glDisable(GL_COLOR_LOGIC_OP);
    } else
        glDrawArrays(GL_TRIANGLES, 0, 3);
    assert(glGetError() == GL_INVALID_OPERATION);
    assert(driver->gpuhist_cpu.error == -ENODEV);
    if (chip != 0x8500) assert(!sink.count);
    driver->gpuhist_cpu.error = 0;
    glDisable(GL_DEPTH_TEST);
    glDisableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(3, GL_FLOAT, 0, NULL);
    *s = saved;
    record->deviceID = saved_device;
    driver->driScreen->fbSize = saved_bytes;
    printf("Actual Trident %04x GL: six triangle permutations, flat quads, atomic capacity, application colours/viewport and unbound CPU refusal PASS (host copied sink)\n", chip);
}
static void gl_triangle_test(tridentContextPtr driver)
{
    gl_triangle_test_for_device(driver, 0x9910);
    gl_triangle_test_for_device(driver, 0x8500);
}
#endif

static void current_test(const struct __DriverAPIRec *api, __DRIscreenPrivate *screen,
                         const __GLcontextModes *visual, unsigned baseline)
{
#ifdef GPUHIST_TRIDENT
    /* The renderer fixture uses real 8888 attachments and a matching visual,
     * rather than reinterpreting the earlier RGB565 lifetime-test buffer. */
    tridentScreenPtr trident_screen = screen->private;
    unsigned saved_cpp = trident_screen->cpp;
    trident_screen->cpp = 4;
    __GLcontextModes draw_visual = *visual;
    draw_visual.redBits = draw_visual.greenBits = draw_visual.blueBits = 8;
    draw_visual.alphaBits = 8;
    draw_visual.rgbBits = 32;
    visual = &draw_visual;
#endif
    __DRIcontextPrivate context = {.driScreenPriv = screen, .hHWContext = 1};
    drm_clip_rect_t clip = {0, 0, 32, 32};
    __DRIdrawablePrivate drawable = {.driScreenPriv = screen, .driContextPriv = &context,
                                     .w = 32, .h = 32, .numClipRects = 1, .pClipRects = &clip};
    dma_next = 0;
    assert(api->CreateContext(visual, &context, NULL));
    assert(api->CreateBuffer(screen, &drawable, visual, GL_FALSE));
#ifdef GPUHIST_TRIDENT
    GLcontext *ctx = ((tridentContextPtr)context.driverPrivate)->glCtx;
#else
    GLcontext *ctx = ((s3vContextPtr)context.driverPrivate)->glCtx;
#endif
    assert(api->MakeCurrent(&context, &drawable, &drawable));
    assert(_mesa_get_current_context() == ctx && ctx->Viewport.Width == 32);
    assert(ctx->DrawBuffer == drawable.driverPrivate && ctx->ReadBuffer == drawable.driverPrivate);
    assert(glGetString(GL_VERSION) && glGetString(GL_RENDERER));
    GLint viewport[4] = {-1, -1, -1, -1};
    glGetIntegerv(GL_VIEWPORT, viewport);
    assert(viewport[0] == 0 && viewport[1] == 0 && viewport[2] == 32 && viewport[3] == 32);
    assert(glGetError() == GL_NO_ERROR);
    gl_triangle_test(context.driverPrivate);
    unsigned bound_live = live;
    /* Four core framebuffer references retain the attachments after the
     * DRI drawable releases its own reference. Null-current must drop them. */
    api->DestroyBuffer(&drawable);
    assert(!drawable.driverPrivate && live == bound_live);
    assert(api->MakeCurrent(NULL, NULL, NULL));
    assert(!_mesa_get_current_context());
    assert(!ctx->DrawBuffer && !ctx->ReadBuffer && !ctx->WinSysDrawBuffer && !ctx->WinSysReadBuffer);
    api->DestroyContext(&context);
    assert(!context.driverPrivate && live == baseline);
    assert(api->MakeCurrent(NULL, NULL, NULL));
#ifdef GPUHIST_TRIDENT
    trident_screen->cpp = saved_cpp;
#endif
    puts("Actual MakeCurrent/null-current: viewport, four framebuffer references and drawable-before-context close PASS");
}

static GLcontext *module_context(__DRIcontextPrivate *context)
{
#ifdef GPUHIST_TRIDENT
    return ((tridentContextPtr)context->driverPrivate)->glCtx;
#else
    return ((s3vContextPtr)context->driverPrivate)->glCtx;
#endif
}

static void dispatch_oom_test(const struct __DriverAPIRec *api, __DRIscreenPrivate *screen,
                              const __GLcontextModes *visual, unsigned baseline)
{
    /* The pinned core allocates Exec and Save last, after all attributes.
     * Measure the real successful helper; fail those actual mallocs. */
    __DRIcontextPrivate first = {.driScreenPriv = screen, .hHWContext = 1};
    __DRIcontextPrivate second = {.driScreenPriv = screen, .hHWContext = 2};
    dma_next = 0;
    assert(api->CreateContext(visual, &first, NULL));
    unsigned unshared_steps = core_attempts;
    unsigned shared_steps = shared_attempts;
    unsigned texture_steps = texture_attempts;
    unsigned shared_core_steps = 0;
    assert(unshared_steps > 2);
    assert(shared_steps > 10 && shared_steps < unshared_steps);
    assert(texture_steps == 6); /* Actual cache plus all five proxy objects. */
    api->DestroyContext(&first);
    assert(!first.driverPrivate && live == baseline);
    for (unsigned step = 1; step <= shared_steps; ++step) {
        unsigned hits = allocation_hits, failures = failed_allocations;
        unsigned before_dma = dma_calls, before_resets = resets;
        allocation_site = 7;
        allocation_step = step;
        dma_next = 0;
        assert(!api->CreateContext(visual, &second, NULL));
        allocation_site = 0;
        assert(allocation_hits == hits + 1 && failed_allocations == failures + 1);
        assert(!second.driverPrivate && live == baseline);
        assert(dma_calls == before_dma && resets == before_resets);
    }
    for (unsigned shared = 0; shared < 2; ++shared) {
        unsigned before = baseline, steps = unshared_steps;
        GLcontext *survivor = NULL;
        GLint texture_refs[5] = {0};
        struct gl_texture_object *defaults[5] = {0};
        if (shared) {
            dma_next = 0;
            assert(api->CreateContext(visual, &first, NULL));
            survivor = module_context(&first);
            defaults[0] = survivor->Shared->Default1D;
            defaults[1] = survivor->Shared->Default2D;
            defaults[2] = survivor->Shared->Default3D;
            defaults[3] = survivor->Shared->DefaultCubeMap;
            defaults[4] = survivor->Shared->DefaultRect;
            for (unsigned i = 0; i < 5; ++i) texture_refs[i] = defaults[i]->RefCount;
            dma_next = 0;
            assert(api->CreateContext(visual, &second, first.driverPrivate));
            steps = core_attempts;
            shared_core_steps = steps;
            assert(steps > 2 && steps < unshared_steps);
            assert(module_context(&second)->Shared == survivor->Shared);
            api->DestroyContext(&second);
            assert(survivor->Shared->RefCount == 1);
            for (unsigned i = 0; i < 5; ++i) assert(defaults[i]->RefCount == texture_refs[i]);
            before = live;
        }
        /* Fail every real allocation in the matching core constructor,
         * including the earlier attributes, in both ownership modes. */
        for (unsigned end = 1; end <= steps + texture_steps; ++end) {
            unsigned hits = allocation_hits, failures = failed_allocations;
            unsigned before_dma = dma_calls, before_resets = resets;
            allocation_site = end <= steps ? 7 : 8;
            allocation_step = end <= steps ? end : end - steps;
            dma_next = 0;
            GLboolean created = api->CreateContext(visual, &second, shared ? first.driverPrivate : NULL);
            if (created) fprintf(stderr, "Core OOM unexpectedly succeeded: shared=%u site=%u step=%u\n",
                                 shared, allocation_site, allocation_step);
            assert(!created);
            allocation_site = 0;
            assert(allocation_hits == hits + 1 && failed_allocations == failures + 1);
            assert(!second.driverPrivate && live == before);
            assert(dma_calls == before_dma && resets == before_resets);
            if (shared) {
                assert(survivor->Shared->RefCount == 1);
                assert(survivor->Shared->Default2D && survivor->Shared->TexObjects);
                for (unsigned i = 0; i < 5; ++i) assert(defaults[i]->RefCount == texture_refs[i]);
            }
        }
        if (shared) api->DestroyContext(&first);
        assert(!first.driverPrivate && !second.driverPrivate && live == baseline);
    }
    puts("Both actual dispatch allocations fail cleanly, independently and in a shared group; survivor ownership and transport untouched PASS");
    printf("All %u unshared and %u shared core allocations, plus %u cache/proxy allocations in each mode unwind; all five surviving texture references balanced PASS\n",
           unshared_steps, shared_core_steps, texture_steps);
}

static void constructor_oom_test(const struct __DriverAPIRec *api,
                                 __DRIscreenPrivate *screen,
                                 const __GLcontextModes *visual, unsigned baseline)
{
    for (unsigned shared = 0; shared < 2; ++shared) {
        __DRIcontextPrivate parent = {.driScreenPriv = screen, .hHWContext = 1};
        __DRIcontextPrivate child = {.driScreenPriv = screen, .hHWContext = 2};
        GLcontext *survivor = NULL;
        struct gl_texture_object *defaults[5] = {0};
        GLint refs[5] = {0};
        GLint program_refs[3] = {0};
        if (shared) {
            dma_next = 0;
            assert(api->CreateContext(visual, &parent, NULL));
            survivor = module_context(&parent);
            defaults[0] = survivor->Shared->Default1D;
            defaults[1] = survivor->Shared->Default2D;
            defaults[2] = survivor->Shared->Default3D;
            defaults[3] = survivor->Shared->DefaultCubeMap;
            defaults[4] = survivor->Shared->DefaultRect;
            for (unsigned i = 0; i < 5; ++i) refs[i] = defaults[i]->RefCount;
            program_refs[0] = survivor->Shared->DefaultVertexProgram->RefCount;
            program_refs[1] = survivor->Shared->DefaultFragmentProgram->RefCount;
            program_refs[2] = survivor->Shared->DefaultFragmentShader->RefCount;
        }
        unsigned before = live, start = attempts;
        dma_next = 0;
        assert(api->CreateContext(visual, &child, parent.driverPrivate));
        unsigned steps = attempts - start;
        assert(steps > 473); /* Core plus original helpers and driver storage. */
        api->DestroyContext(&child);
        assert(!child.driverPrivate && live == before);
        for (unsigned step = 1; step <= steps; ++step) {
            unsigned failures = failed_allocations, before_sends = sends;
            /* Site 10 preserves the outer failure across nested helper
             * wrappers; it runs against ordinary complete modules too. */
            allocation_site = 10;
            fail_at = attempts + step;
            dma_next = 0;
            GLboolean created = api->CreateContext(visual, &child, parent.driverPrivate);
            allocation_site = fail_at = 0;
            if (created || child.driverPrivate || live != before)
                fprintf(stderr, "Complete constructor OOM: shared=%u step=%u/%u created=%u live=%u expected=%u\n",
                        shared, step, steps, created, live, before);
            assert(!created && !child.driverPrivate && live == before);
            assert(failed_allocations == failures + 1 && sends == before_sends);
            if (shared) {
                assert(survivor->Shared->RefCount == 1);
                for (unsigned i = 0; i < 5; ++i) assert(defaults[i]->RefCount == refs[i]);
                assert(survivor->Shared->DefaultVertexProgram->RefCount == program_refs[0]);
                assert(survivor->Shared->DefaultFragmentProgram->RefCount == program_refs[1]);
                assert(survivor->Shared->DefaultFragmentShader->RefCount == program_refs[2]);
            }
        }
        if (shared) api->DestroyContext(&parent);
        assert(!parent.driverPrivate && live == baseline);
        printf("Complete constructor: all %u actual allocations fail cleanly, shared=%u; survivor texture/program ownership and allocation balance PASS\n",
               steps, shared);
    }
}

static void shared_close_order_test(const struct __DriverAPIRec *api,
                                    __DRIscreenPrivate *screen,
                                    const __GLcontextModes *visual, unsigned baseline)
{
    for (unsigned parent_first = 0; parent_first < 2; ++parent_first) {
        __DRIcontextPrivate contexts[2] = {{.driScreenPriv = screen, .hHWContext = 1},
                                          {.driScreenPriv = screen, .hHWContext = 2}};
        dma_next = 0;
        assert(api->CreateContext(visual, &contexts[0], NULL));
        GLcontext *parent = module_context(&contexts[0]);
        GLint refs = parent->Shared->Default2D->RefCount;
        dma_next = 0;
        assert(api->CreateContext(visual, &contexts[1], contexts[0].driverPrivate));
        assert(module_context(&contexts[1])->Shared == parent->Shared);
        assert(parent->Shared->RefCount == 2);
        unsigned close = parent_first ? 0 : 1, keep = 1 - close;
        api->DestroyContext(&contexts[close]);
        GLcontext *survivor = module_context(&contexts[keep]);
        assert(!contexts[close].driverPrivate && survivor->Shared->RefCount == 1);
        assert(survivor->Shared->Default2D->RefCount == refs);
        api->DestroyContext(&contexts[keep]);
        assert(!contexts[keep].driverPrivate && live == baseline);
    }
    puts("Shared nonresident default group: parent-first and child-first close preserve survivor references, final close releases every allocation PASS");
}

#ifdef GPUHIST_TRIDENT
#include "gpuhist_trident_fallback_test.h"
#endif
int main(int argc, char **argv)
{
    assert(argc == 1 || (argc == 2 && !strcmp(argv[1], "--direct")));
    int inject_helpers = argc == 1;
    hash_utilities();
    const struct __DriverAPIRec *api = API();
    assert(api && api->InitDriver && api->DestroyScreen && api->CreateContext &&
           api->DestroyContext && api->MakeCurrent && api->UnbindContext &&
           api->CreateBuffer && api->DestroyBuffer && api->SwapBuffers);
    struct cm_display display = {0};
    unsigned lock = 0;
    drmBufMap buffers = {0};
    struct cm_dri_device device = {.display = &display, .command = command,
                                  .lock = &lock, .buffers = &buffers};
    RECORD record = {0};
    __DRIscreenPrivate screen = {0};
    screen.fd = cm_dri_open(&device);
    assert(screen.fd >= 0);
    screen.pDevPriv = &record;
    screen.devPrivSize = sizeof(record) - 1;
    assert(!api->InitDriver(&screen));
    assert(!screen.private && !live);
    screen.devPrivSize = sizeof(record);
    record.width = record.height = 32;
    record.cpp = 2;
    record.frontPitch = 64;
    record.backPitch = record.depthPitch = 64;
    screen.fbWidth = screen.fbHeight = 32;
#ifdef GPUHIST_TRIDENT
    /* drmMap refuses the old physical MMIO handle and maps only the
     * current owner's RAM aperture, never a PCI device mapping. */
    record.regs = 2;
    assert(!api->InitDriver(&screen));
    assert(!screen.private && !live);
    unsigned char ram[0x20000] = {0};
    display.aperture = ram;
    display.aperture_bytes = sizeof(ram);
    record.regs = 1;
    const unsigned allocations = 1;
#else
    device.buffers = NULL;
    assert(!api->InitDriver(&screen));
    assert(!screen.private && !live);
    device.buffers = &buffers;
    const unsigned allocations = 2;
#endif
    for (unsigned i = 1; i <= allocations; ++i) {
        attempts = 0; fail_at = i;
        assert(!api->InitDriver(&screen));
        assert(!screen.private && !live);
    }
    fail_at = 0;
    for (unsigned i = 0; i < 32; ++i) {
        assert(api->InitDriver(&screen));
        assert(screen.private && live == allocations);
        api->DestroyScreen(&screen);
        /* Upstream Trident leaves the nonowning pointer behind; its loader
         * destroys the enclosing screen after this callback. */
        screen.private = NULL;
        assert(!live);
    }
    /* Exercise the original constructor/destructor on trusted RAM records,
     * with the shared DMA personality returning two host-owned buffers.
     * This does not call MakeCurrent, draw, execute a reset or admit MMIO. */
    static unsigned char dma_ram[2][65536];
    drmBuf list[2] = {{0}};
    for (unsigned i = 0; i < 2; ++i) {
        list[i].idx = (int)i;
        list[i].total = sizeof(dma_ram[i]);
        list[i].address = dma_ram[i];
    }
    buffers.count = 2;
    buffers.list = list;
    active_buffers = &buffers;
#ifndef GPUHIST_TRIDENT
    record.texSize = 65536;
#endif
    _Alignas(16) unsigned char area[sizeof(drm_sarea_t) + 1024] = {0};
    screen.pSAREA = (void *)area;
    device.lock = (void *)&screen.pSAREA->lock;
    assert(api->InitDriver(&screen));
    __GLcontextModes visual = {0};
    visual.rgbMode = GL_TRUE;
    visual.redBits = visual.blueBits = 5;
    visual.greenBits = 6;
    visual.rgbBits = 16;
    visual.depthBits = 16;
    __DRIcontextPrivate context = {0};
    context.driScreenPriv = &screen;
    context.hHWContext = 1;
    const unsigned screen_live = live;
    buffer_test(api, &screen, &visual, screen_live);
    current_test(api, &screen, &visual, screen_live);
#ifdef GPUHIST_TRIDENT
    trident_fallback_tests(api, &screen, &visual);
    trident_i1_scene_gl_tests(api, &screen, &visual);
#endif
    if (inject_helpers) dispatch_oom_test(api, &screen, &visual, screen_live);
    shared_close_order_test(api, &screen, &visual, screen_live);
    constructor_oom_test(api, &screen, &visual, screen_live);
    for (unsigned i = 1; i <= 2; ++i) {
        attempts = 0; fail_at = i;
        assert(!api->CreateContext(&visual, &context, NULL));
        assert(!context.driverPrivate && live == screen_live);
    }
    fail_at = 0;
    for (allocation_site = 1; inject_helpers && allocation_site <= 6; ++allocation_site) {
#ifdef GPUHIST_TRIDENT
        if (allocation_site == 1) continue; /* Texture heap is disabled upstream. */
#endif
        unsigned steps = allocation_site == 2 || allocation_site == 3 ? 3 : 1;
        for (allocation_step = 1; allocation_step <= steps; ++allocation_step) {
            dma_next = 0;
            unsigned before_dma = dma_calls, before_resets = resets;
            unsigned before_hits = allocation_hits;
            GLboolean created = api->CreateContext(&visual, &context, NULL);
            if (created) fprintf(stderr, "Unexpected allocation success: site=%u step=%u hits=%u attempts=%u\n",
                                 allocation_site, allocation_step, allocation_hits, attempts);
            assert(!created);
            assert(!context.driverPrivate && live == screen_live);
            assert(allocation_hits == before_hits + 1);
            assert(dma_calls == before_dma && resets == before_resets);
        }
    }
    allocation_site = 0;
    if (inject_helpers)
        puts("Actual helper/vertex-store/heap allocation failures: partial constructors unwind before transport PASS");
#ifndef GPUHIST_TRIDENT
    /* Each acquisition is one call, including errors and successful zero
     * grants. The original constructor must fully unwind both failure sites. */
    for (fault = 1; fault <= 12; ++fault) for (fault_call = 1; fault_call <= 2; ++fault_call) {
        if (fault == 10 && fault_call == 1) continue;
        dma_next = 0;
        unsigned before = dma_calls;
        assert(!api->CreateContext(&visual, &context, NULL));
        assert(!context.driverPrivate && live == screen_live);
        assert(dma_calls == before + fault_call);
    }
    fault = 0;
    for (unsigned which = 0; which < 2; ++which) for (unsigned invalid = 0; invalid < 4; ++invalid) {
        drmBuf saved = list[which];
        if (invalid == 0) list[which].idx = -1;
        if (invalid == 1) list[which].total = 4;
        if (invalid == 2) list[which].address = NULL;
        if (invalid == 3) list[which].address = dma_ram[which] + 1;
        dma_next = 0;
        assert(!api->CreateContext(&visual, &context, NULL));
        assert(!context.driverPrivate && live == screen_live);
        list[which] = saved;
    }
    void *saved_address = list[1].address;
    list[1].address = list[0].address;
    dma_next = 0;
    assert(!api->CreateContext(&visual, &context, NULL));
    assert(!context.driverPrivate && live == screen_live);
    list[1].address = saved_address;
    list[1].address = dma_ram[0] + 4;
    dma_next = 0;
    assert(!api->CreateContext(&visual, &context, NULL));
    assert(!context.driverPrivate && live == screen_live);
    list[1].address = (void *)(UINTPTR_MAX & ~(uintptr_t)3);
    dma_next = 0;
    assert(!api->CreateContext(&visual, &context, NULL));
    assert(!context.driverPrivate && live == screen_live);
    list[1].address = saved_address;
    control_error = -EOPNOTSUPP;
    dma_next = 0;
    unsigned reset_before = resets;
    assert(!api->CreateContext(&visual, &context, NULL));
    assert(!context.driverPrivate && live == screen_live && resets == reset_before + 1);
    control_error = 0;
    puts("ViRGE constructor: bounded DMA errors/zero grants, malformed replies/maps, duplicate buffers and reset refusal unwind PASS");
#endif
    for (unsigned i = 0; i < 16; ++i) {
        dma_next = 0;
        assert(api->CreateContext(&visual, &context, NULL));
        assert(context.driverPrivate);
#ifdef GPUHIST_TRIDENT
        tridentContextPtr ctx = context.driverPrivate;
        assert(ctx->verts && ctx->glCtx);
#else
        s3vContextPtr ctx = context.driverPrivate;
        assert(ctx->verts && ctx->texHeap && ctx->vertex_stride_shift == 6);
        texture_allocation_test(ctx);
        transport_test(ctx);
        transport_failure(ctx, i % 7);
#endif
        api->DestroyContext(&context);
        assert(!context.driverPrivate);
        /* Each original driver must release every per-context allocation. */
        assert(live == screen_live);
    }
#ifndef GPUHIST_TRIDENT
    for (unsigned scenario = 0; scenario < 5; ++scenario) {
        for (unsigned format = 0; format < 3; ++format) for (unsigned read = 0; read < 2; ++read) {
            dma_next = 0;
            assert(api->CreateContext(&visual, &context, NULL));
            cpu_access_test(context.driverPrivate, scenario, format, (int)read, 0);
            api->DestroyContext(&context);
            assert(!context.driverPrivate && live == screen_live);
        }
        for (int texture = 1; texture <= 6; ++texture) {
            dma_next = 0;
            assert(api->CreateContext(&visual, &context, NULL));
            cpu_access_test(context.driverPrivate, scenario, 0, 0, texture);
            api->DestroyContext(&context);
            assert(!context.driverPrivate && live == screen_live);
        }
    }
    puts("Original 16/32-bit colour/depth callbacks and texture upload: RAM values, flush/lock/unlock/sticky failures, untouched refused readbacks PASS");
    for (unsigned scenario = 0; scenario < 46; ++scenario) {
        for (int unallocated = 0; unallocated < 2; ++unallocated) {
            if (unallocated && (!scenario || (scenario >= 38 && scenario <= 41) ||
                                (scenario >= 16 && scenario <= 21))) continue;
            dma_next = 0;
            assert(api->CreateContext(&visual, &context, NULL));
            texture_extent_test(context.driverPrivate, scenario, unallocated);
            api->DestroyContext(&context);
            assert(!context.driverPrivate && live == screen_live);
        }
    }
    puts("ViRGE all-level texture preflight: 41 resident-block and 35 before-allocation refusals, exact-end/rounded extents, unsafe formats, no partial texel/metadata writes or locks PASS");
    for (unsigned scenario = 0; scenario < 43; ++scenario) {
        for (unsigned format = 0; format < 3; ++format) for (int back = 0; back < 2; ++back) {
            dma_next = 0;
            assert(api->CreateContext(&visual, &context, NULL));
            span_extent_test(context.driverPrivate, scenario, format, back);
            api->DestroyContext(&context);
            assert(!context.driverPrivate && live == screen_live);
        }
    }
    puts("ViRGE span preflight: 1482 independently refused callbacks; front/back/depth extents, clips, origins, padded back pitch, exact usable ends, cursor tails and empty clips preserve pixels/readbacks PASS");
    for (int outside_heap = 0; outside_heap < 2; ++outside_heap) {
        dma_next = 0;
        assert(api->CreateContext(&visual, &context, NULL));
        allocated_texture_extent_test(context.driverPrivate, outside_heap);
        api->DestroyContext(&context);
        assert(!context.driverPrivate && live == screen_live);
    }
    puts("Original texture allocator/LRU/destructor: successful upload and out-of-heap selected-block refusal leave no tracked allocation or list owner behind PASS");
#endif
    api->DestroyScreen(&screen);
    screen.private = NULL;
    printf("16 repeated context lifecycles: zero tracked allocations retained; shared reset requests=%u\n", resets);
    assert(!live);
    cm_dri_close(screen.fd);
    assert(drmGetLock(screen.fd, 1, 0) == -ENODEV);
    assert(!live);
    puts("Complete core/client link; shared DRI RAM-only screen/context lifecycle, allocation failures and closed-fd refusal PASS");
    return 0;
}
