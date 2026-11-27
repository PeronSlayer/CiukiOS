/* SPDX-License-Identifier: MIT
 * fx-anim3d: the desktop's GL compositor over the static Mesa DRI driver
 * (compositor.h). Everything the 3D engine does here is the complete Mesa
 * 7.11.2 savage driver's (savagetex.c texture tiling and upload,
 * savagestate.c/savagetris.c state and vertices) through the pinned Linux
 * v6.1 savage verifier; this file only makes ordinary GL calls, as a GL
 * compositor does (a textured quad per strip, glOrtho screen coordinates,
 * GL_MODULATE with the vertex alpha, GL_SRC_ALPHA/GL_ONE_MINUS_SRC_ALPHA
 * blending while the image fades).
 *
 * Mesa treats every refused DRM request as fatal (savageioctl.c
 * savageFlushCmdBufLocked, savageEmitEventLocked, savageWaitEvent: exit(1)),
 * which is right for a game and wrong for the desktop. The helper's
 * exchange therefore ends the client instead: the first refused request
 * after OPEN is remembered, nothing more reaches the kernel, Mesa is told
 * every later request succeeded (a DRI1 client whose work never reached
 * the chip, as sdk/mesa/device.c does while a lease is gone), and every
 * cm_comp call reports the error so the desktop leaves the 3D path. */
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include "compositor.h"
#include "driver.h"
#include <stdlib.h>
#include <string.h>
struct cm_comp {
    struct cm_device *device;
    struct cm_context *context;
    cm_exchange exchange;
    void *opaque;
    int error, open_error;
    uint32_t width, height, texture_bytes;
    const uint32_t *pixels;
    uint32_t stride, img_w, img_h, tex_w, cols, strips, loaded;
    GLuint names[CM_COMP_STRIPS];
    uint64_t frames, presents, boxes;
};
static uint32_t pow2(uint32_t n) { uint32_t p=8; while (p<n) p<<=1; return p; }
static uint32_t tile_w(uint32_t w) { uint32_t t=pow2(w); return t>CM_COMP_TILE_W ? CM_COMP_TILE_W : t; }
static uint32_t strip_bytes(uint32_t tex_w)
{
    /* Mesa's card heap allocates in 64 KiB regions (savage.c loader:
     * logTextureGranularity 16, as SAVAGEDRIScreenInit's minimum). */
    uint32_t b=tex_w*CM_COMP_STRIP_ROWS*4u;
    return (b+65535u)&~65535u;
}
uint32_t cm_comp_texture_need(uint32_t w, uint32_t h)
{
    if (!w || !h || w>CM_COMP_MAX_WIDTH) return 0;
    uint32_t t=tile_w(w), cols=(w+t-1u)/t, rows=(h+CM_COMP_STRIP_INNER-1u)/CM_COMP_STRIP_INNER;
    if (rows*cols>CM_COMP_STRIPS) return 0;
    return rows*cols*strip_bytes(t);
}
/* The first refused request ends the client (see the file comment). OPEN,
 * QUERY and CLOSE answer for themselves; PRESENT_BOXES is the caller's. */
static int guard(void *opaque, struct ciuki_w32_render3d_args *a, void *data)
{
    struct cm_comp *c=opaque;
    int own=a->kind==CIUKI_DRM_OPEN || a->kind==CIUKI_DRM_QUERY || a->kind==CIUKI_DRM_CLOSE;
    if (c->error && !own) return a->kind==CIUKI_DRM_PRESENT_BOXES ? c->error : 0;
    int e=c->exchange(c->opaque,a,data);
    if (a->kind==CIUKI_DRM_OPEN) c->open_error=e;
    if (!e || own) return e;
    c->error=e;
    return a->kind==CIUKI_DRM_PRESENT_BOXES ? e : 0;
}
static struct ciuki_w32_render3d_args layout(const struct cm_comp_config *cfg)
{
    /* XRGB8888 colour (the desktop's depth) and a 16-bit Z the motion never
     * uses: the smallest layout of the screen's size, which leaves the card
     * texture heap the most (Linux savage_do_init_bci and Mesa need a depth
     * plane). Owners requiring upstream zpp = cpp negotiate D24 below. */
    /* fx-anim3d round 5: resource names the off-screen rows the desktop's 2D
     * cache keeps (abi.h; other tokens ignore it). */
    return (struct ciuki_w32_render3d_args){.token=cfg->token,.generation=cfg->generation,
        .width=cfg->width,.height=cfg->height,.format=32,.levels=16,.resource=cfg->keep_rows};
}
int cm_comp_query(cm_exchange call, void *opaque, const struct cm_comp_config *cfg, uint32_t *texture_bytes)
{
    if (!call || !cfg || !texture_bytes) return -22;
    struct ciuki_drm_info info={0};
    struct ciuki_w32_render3d_args a=layout(cfg);
    a.header=(struct ciuki_w32_header){1,sizeof(a),W32_RENDER3D,0};
    /* The desktop's token: the kernel answers EBUSY while another client or
     * a hardware render3d context has the device (drm.c), before any OPEN. */
    a.action=CIUKI_R3D_DRM; a.kind=CIUKI_DRM_QUERY; a.bytes=sizeof(info);
    int e=call(opaque,&a,&info);
    if (e==-95) { a.levels=24; e=call(opaque,&a,&info); }
    if (e) return e;
    if (info.version!=CIUKI_DRM_VERSION || info.width!=cfg->width || info.height!=cfg->height ||
        info.color_bits!=32 || info.depth_bits!=a.levels) return -95;
    /* A family whose adapter this personality does not register (the
     * desktop links the Savage family alone) is not offered. */
    int known=0;
    for (unsigned n=0;cm_drivers[n];n++) known|=cm_drivers[n]->id==info.driver;
    if (!known) return -95;
    *texture_bytes=info.texture_bytes;
    return 0;
}
static void release_textures(struct cm_comp *c)
{
    if (c->strips) glDeleteTextures((GLsizei)c->strips,c->names);
    memset(c->names,0,sizeof(c->names)); c->strips=c->loaded=0;
}
void cm_comp_close(struct cm_comp *c)
{
    if (!c) return;
    if (c->context) {
        (void)cm_make_current(c->context);
        release_textures(c);
        cm_destroy(c->context);
    }
    cm_device_close(c->device);   /* CLOSE: the heap goes back to the 2D owner */
    free(c);
}
int cm_comp_open(struct cm_comp **out, cm_exchange call, void *opaque, const struct cm_comp_config *cfg)
{
    if (!out || !call || !cfg || !cfg->width || !cfg->height) return -22;
    *out=NULL;
    struct cm_comp *c=calloc(1,sizeof(*c));
    if (!c) return -12;
    c->exchange=call; c->opaque=opaque; c->width=cfg->width; c->height=cfg->height;
    struct ciuki_w32_render3d_args r=layout(cfg);
    c->device=cm_device_open_lazy(guard,c,&r);
    if (!c->device && c->open_error==-95) {
        r.levels=24; c->device=cm_device_open_lazy(guard,c,&r);
    }
    if (!c->device) { int e=c->open_error ? c->open_error : -5; free(c); return e; }
    c->texture_bytes=cm_device_info(c->device)->texture_bytes;
    /* Drawn into the front plane: the 3D engine renders tiled planes only,
     * and the kernel's box copy (the DRI1 swap) puts them on the linear
     * screen. No alpha or stencil bits. fx-anim3d round 5: a single-buffered
     * visual (Mesa 7.11.2 savageFillInModes offers GLX_NONE back-buffer modes;
     * savageCreateBuffer then creates the front renderbuffer only): the
     * kernel gives the desktop's client no back plane (its back offset names
     * the front plane), so its card texture heap is a colour plane larger. */
    c->context=cm_device_context(c->device,NULL,0,0,0);
    if (!c->context) { cm_comp_close(c); return -12; }
    /* The strips' width is within what this context allows (compositor.h). */
    GLint max=0; glGetIntegerv(GL_MAX_TEXTURE_SIZE,&max);
    if (max<(GLint)CM_COMP_TILE_W) { cm_comp_close(c); return -95; }
    glViewport(0,0,(GLsizei)cfg->width,(GLsizei)cfg->height);
    glMatrixMode(GL_PROJECTION); glLoadIdentity();
    glOrtho(0.0,(GLdouble)cfg->width,(GLdouble)cfg->height,0.0,-1.0,1.0);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_LIGHTING);
    glDisable(GL_DITHER); glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_FALSE);
    glDrawBuffer(GL_FRONT); glReadBuffer(GL_FRONT);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
    glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glPixelStorei(GL_UNPACK_ALIGNMENT,4);
    if (glGetError()!=GL_NO_ERROR && !c->error) c->error=-22;
    if (c->error) { int e=c->error; cm_comp_close(c); return e; }
    *out=c;
    return 0;
}
int cm_comp_image(struct cm_comp *c, const uint32_t *pixels, uint32_t stride, uint32_t w, uint32_t h)
{
    if (!c || !pixels || stride<w) return -22;
    if (c->error) return c->error;
    uint32_t need=cm_comp_texture_need(w,h);
    if (!need || need>c->texture_bytes) return -28;
    if (!cm_make_current(c->context)) return -5;
    release_textures(c);
    c->pixels=pixels; c->stride=stride; c->img_w=w; c->img_h=h; c->tex_w=tile_w(w);
    c->cols=(w+c->tex_w-1u)/c->tex_w;
    c->strips=c->cols*((h+CM_COMP_STRIP_INNER-1u)/CM_COMP_STRIP_INNER);
    glGenTextures((GLsizei)c->strips,c->names);
    return (int)c->strips;
}
static const uint32_t *row(const struct cm_comp *c, int32_t y)
{
    if (y<0) y=0;
    if ((uint32_t)y>=c->img_h) y=(int32_t)c->img_h-1;
    return c->pixels+(size_t)y*c->stride;
}
/* Strip k of the grid: row k / cols carries image rows [first, first+rows),
 * column k % cols image columns [x0, x0+cw). */
static uint32_t strip_rows(const struct cm_comp *c, unsigned k)
{
    uint32_t first=(k/c->cols)*CM_COMP_STRIP_INNER;
    return c->img_h-first<CM_COMP_STRIP_INNER ? c->img_h-first : CM_COMP_STRIP_INNER;
}
static uint32_t strip_cols(const struct cm_comp *c, unsigned k)
{
    uint32_t x0=(k%c->cols)*c->tex_w;
    return c->img_w-x0<c->tex_w ? c->img_w-x0 : c->tex_w;
}
/* One sub-image of `rows` image rows starting at image row y (clamped at
 * the edges by the caller), at texel row t, of the strip's columns, plus
 * the column right of them repeating the last one when the texture is
 * wider (bilinear filtering at the right edge never reads an undefined
 * texel). */
static void put_rows(struct cm_comp *c, unsigned k, GLint t, int32_t y, GLsizei rows)
{
    uint32_t x0=(k%c->cols)*c->tex_w, cw=strip_cols(c,k);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,(GLint)c->stride);
    glTexSubImage2D(GL_TEXTURE_2D,0,0,t,(GLsizei)cw,rows,GL_BGRA,GL_UNSIGNED_BYTE,row(c,y)+x0);
    if (cw<c->tex_w)
        glTexSubImage2D(GL_TEXTURE_2D,0,(GLint)cw,t,1,rows,GL_BGRA,GL_UNSIGNED_BYTE,row(c,y)+x0+cw-1u);
}
int cm_comp_load(struct cm_comp *c, unsigned k)
{
    if (!c || k>=c->strips) return -22;
    if (c->error) return c->error;
    if (!cm_make_current(c->context)) return -5;
    int32_t first=(int32_t)((k/c->cols)*CM_COMP_STRIP_INNER), rows=(int32_t)strip_rows(c,k);
    glBindTexture(GL_TEXTURE_2D,c->names[k]);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    /* GL_RGB: the texel's alpha is one (the desktop's pixels are XRGB). */
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGB,(GLsizei)c->tex_w,(GLsizei)CM_COMP_STRIP_ROWS,0,GL_BGRA,GL_UNSIGNED_BYTE,NULL);
    put_rows(c,k,0,first-1,1);
    put_rows(c,k,1,first,rows);
    put_rows(c,k,1+rows,first+rows,1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
    /* Mesa uploads a texture when a draw first uses it (savagetex.c
     * savageUploadTexImages from the state update): a one-pixel quad in the
     * corner of the private front plane, which no box shows before a whole
     * frame is drawn over it. */
    glDisable(GL_BLEND); glColor4ub(255,255,255,255);
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f,0.0f); glVertex2f(0.0f,0.0f);
    glTexCoord2f(0.0f,0.0f); glVertex2f(1.0f,0.0f);
    glTexCoord2f(0.0f,0.0f); glVertex2f(1.0f,1.0f);
    glTexCoord2f(0.0f,0.0f); glVertex2f(0.0f,1.0f);
    glEnd();
    glFlush();
    if (glGetError()!=GL_NO_ERROR && !c->error) c->error=-22;
    if (!c->error && k+1>c->loaded) c->loaded=k+1;
    return c->error;
}
unsigned cm_comp_loaded(const struct cm_comp *c) { return c ? c->loaded : 0; }
int cm_comp_draw(struct cm_comp *c, int32_t x, int32_t y, int32_t w, int32_t h, unsigned alpha)
{
    if (!c || w<=0 || h<=0 || alpha>256) return -22;
    if (c->error) return c->error;
    if (!c->strips || c->loaded<c->strips) return -11;
    if (!cm_make_current(c->context)) return -5;
    if (!alpha) return 0;
    if (alpha<256) { glEnable(GL_BLEND); glColor4ub(255,255,255,(GLubyte)alpha); }
    else { glDisable(GL_BLEND); glColor4ub(255,255,255,255); }
    unsigned last_row=(c->strips-1u)/c->cols;
    for (unsigned k=0;k<c->strips;k++) {
        uint32_t first=(k/c->cols)*CM_COMP_STRIP_INNER, rows=strip_rows(c,k);
        uint32_t left=(k%c->cols)*c->tex_w, cw=strip_cols(c,k);
        /* Strip k carries image rows [first, first+rows) and columns
         * [left, left+cw): the same scaled edge for both strips at a seam,
         * so the quads share it exactly. */
        GLfloat y0=(GLfloat)y+(GLfloat)h*(GLfloat)first/(GLfloat)c->img_h;
        GLfloat y1=k/c->cols==last_row ? (GLfloat)(y+h) : (GLfloat)y+(GLfloat)h*(GLfloat)(first+rows)/(GLfloat)c->img_h;
        GLfloat x0=(GLfloat)x+(GLfloat)w*(GLfloat)left/(GLfloat)c->img_w;
        GLfloat x1=k%c->cols==c->cols-1u ? (GLfloat)(x+w) : (GLfloat)x+(GLfloat)w*(GLfloat)(left+cw)/(GLfloat)c->img_w;
        GLfloat s1=(GLfloat)cw/(GLfloat)c->tex_w;
        GLfloat t0=1.0f/(GLfloat)CM_COMP_STRIP_ROWS, t1=(GLfloat)(1u+rows)/(GLfloat)CM_COMP_STRIP_ROWS;
        glBindTexture(GL_TEXTURE_2D,c->names[k]);
        glBegin(GL_QUADS);
        glTexCoord2f(0.0f,t0); glVertex2f(x0,y0);
        glTexCoord2f(s1,t0); glVertex2f(x1,y0);
        glTexCoord2f(s1,t1); glVertex2f(x1,y1);
        glTexCoord2f(0.0f,t1); glVertex2f(x0,y1);
        glEnd();
    }
    glFlush();
    if (glGetError()!=GL_NO_ERROR && !c->error) c->error=-22;
    if (!c->error) c->frames++;
    return c->error;
}
int cm_comp_draw_exact(struct cm_comp *c, int32_t x, int32_t y)
{
    if (!c) return -22;
    if (c->error) return c->error;
    if (!c->strips || c->loaded<c->strips) return -11;
    if (!cm_make_current(c->context)) return -5;
    /* Scale one: cm_comp_draw's quads then put each strip's image rows and
     * columns on whole pixels, and GL_NEAREST (Mesa savagetex.c TFM_Point)
     * samples at the pixel centre the one texel there. */
    for (unsigned k=0;k<c->strips;k++) {
        glBindTexture(GL_TEXTURE_2D,c->names[k]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    }
    if (glGetError()!=GL_NO_ERROR && !c->error) c->error=-22;
    if (c->error) return c->error;
    return cm_comp_draw(c,x,y,(int32_t)c->img_w,(int32_t)c->img_h,256);
}
int cm_comp_probe(struct cm_comp *c, int32_t x, int32_t y, int32_t w, int32_t h)
{
    if (!c || w<=0 || h<=0 || x<0 || y<0 || (uint32_t)(x+w)>c->width || (uint32_t)(y+h)>c->height) return -22;
    if (c->error) return c->error;
    if (!c->strips || !c->loaded) return -11;
    if (!cm_make_current(c->context)) return -5;
    glDisable(GL_BLEND); glColor4ub(255,255,255,255);
    glBindTexture(GL_TEXTURE_2D,c->names[0]);
    /* Scale one, as many texels read as pixels written (an animation frame
     * reads about one texel a pixel too: its image is at most full size). */
    int32_t cw=(int32_t)strip_cols(c,0), rows=(int32_t)strip_rows(c,0);
    GLfloat t0=1.0f/(GLfloat)CM_COMP_STRIP_ROWS;
    for (int32_t ty=y;ty<y+h;ty+=rows) {
        int32_t qh=y+h-ty<rows ? y+h-ty : rows;
        GLfloat t1=(GLfloat)(1+qh)/(GLfloat)CM_COMP_STRIP_ROWS;
        for (int32_t tx=x;tx<x+w;tx+=cw) {
            int32_t qw=x+w-tx<cw ? x+w-tx : cw;
            GLfloat s1=(GLfloat)qw/(GLfloat)c->tex_w;
            glBegin(GL_QUADS);
            glTexCoord2f(0.0f,t0); glVertex2f((GLfloat)tx,(GLfloat)ty);
            glTexCoord2f(s1,t0); glVertex2f((GLfloat)(tx+qw),(GLfloat)ty);
            glTexCoord2f(s1,t1); glVertex2f((GLfloat)(tx+qw),(GLfloat)(ty+qh));
            glTexCoord2f(0.0f,t1); glVertex2f((GLfloat)tx,(GLfloat)(ty+qh));
            glEnd();
        }
    }
    glFinish();
    if (glGetError()!=GL_NO_ERROR && !c->error) c->error=-22;
    return c->error;
}
int cm_comp_clear(struct cm_comp *c, int32_t x, int32_t y, int32_t w, int32_t h)
{
    if (!c || w<=0 || h<=0 || x<0 || y<0 || (uint32_t)(x+w)>c->width || (uint32_t)(y+h)>c->height) return -22;
    if (c->error) return c->error;
    if (!cm_make_current(c->context)) return -5;
    /* GL's scissor rows count from the bottom (savageFlushCmdBufLocked turns
     * them into the drawable's top-down cliprect: dPriv->h - y - h). The
     * scissor change flushes what is buffered with the old state first, and
     * disabling it again flushes the clear with the box (savageDDScissor). */
    glScissor((GLint)x,(GLint)(c->height-(uint32_t)(y+h)),(GLsizei)w,(GLsizei)h);
    glEnable(GL_SCISSOR_TEST);
    glClearColor(0.0f,0.0f,0.0f,0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    glFlush();
    if (glGetError()!=GL_NO_ERROR && !c->error) c->error=-22;
    return c->error;
}
int cm_comp_present(struct cm_comp *c, const int32_t (*boxes)[4], unsigned count)
{
    if (!c) return -22;
    if (c->error) return c->error;
    unsigned copied=0;
    int e=cm_device_present_boxes(c->device,CIUKI_DRM_FRONT,boxes,count,&copied);
    if (e) { if (!c->error) c->error=e; return e; }
    c->presents++; c->boxes+=copied;
    return 0;
}
int cm_comp_present_async(struct cm_comp *c, const int32_t (*boxes)[4], unsigned count)
{
    if (!c || !count) return -22;
    if (c->error) return c->error;
    unsigned copied=0; int queued=0;
    int e=cm_device_present_boxes_async(c->device,CIUKI_DRM_FRONT,boxes,count,&copied,&queued);
    if (e) { if (!c->error) c->error=e; return e; }
    c->presents++; c->boxes+=copied;
    return queued ? 1 : 0;
}
int cm_comp_finish(struct cm_comp *c)
{
    if (!c) return -22;
    if (c->error) return c->error;
    int e=cm_device_present_boxes(c->device,CIUKI_DRM_FRONT,NULL,0,NULL);
    if (e && !c->error) c->error=e;
    return e;
}
int cm_comp_retain(struct cm_comp *c, const uint32_t *pixels, uint32_t stride, uint32_t w, uint32_t h)
{
    if (!c || !pixels || stride<w) return -22;
    if (c->error) return c->error;
    if (!c->strips || w!=c->img_w || h!=c->img_h) return -22;
    c->pixels=pixels; c->stride=stride;
    return (int)c->strips;
}
void cm_comp_get_stats(const struct cm_comp *c, struct cm_comp_stats *out)
{
    memset(out,0,sizeof(*out));
    if (!c) return;
    struct cm_cost cost={0};
    if (c->context) cm_get_cost((struct cm_context *)c->context,&cost);
    out->upload_bytes=cost.upload_bytes; out->submissions=cost.submissions; out->command_bytes=cost.command_bytes;
    out->vertex_bytes=cost.vertex_bytes; out->draws=cost.draws; out->fallback_mask=cost.fallback_mask;
    out->software_spans=cost.software_spans; out->frames=c->frames; out->presents=c->presents; out->boxes=c->boxes;
    out->card_texture_bytes=c->texture_bytes; out->texture_need=c->strips ? c->strips*strip_bytes(c->tex_w) : 0;
    out->error=c->error ? c->error : cost.error;
}
