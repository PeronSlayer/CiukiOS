/* Generated WGL capability lookup with independently controlled contexts.
 * The real Mesa/DRM fixture separately exercises these names through WGL.
 * SPDX-License-Identifier: MIT */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#include "sdk/mesa/ciuki_mesa.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct gl_context context;
static struct gl_context *current;
static const char *extensions, *version;
static int available=1, bindable=1;
struct gl_context *gl_current(void) { return current; }
void *gl_mesa_context(struct gl_context *c) { return c->mesa_private; }
int cm_make_current(struct cm_context *c) { assert(c==context.mesa_private); return bindable; }
static const GLubyte *get_string(unsigned name) {
    return (const GLubyte *)(name==GL_EXTENSIONS ? extensions : name==GL_VERSION ? version : NULL);
}
int w32_strcmp(const char *a,const char *b) { return strcmp(a,b); }
static void entry(void) {}
void *cm_get_proc(const char *name) {
    return !strcmp(name,"glGetString") ? (void *)get_string : available ? (void *)entry : NULL;
}
int main(void) {
    extensions="GL_ATI_envmap_bumpmap GL_EXT_texture_object GL_EXT_vertex_array"; version="1.2 Mesa";
    assert(!gl_mesa_extension("glTexBumpParameterfvATI"));
    current=&context;
    assert(!gl_mesa_extension("glTexBumpParameterfvATI"));
    context.mesa_private=&context;
    assert(gl_mesa_extension("glTexBumpParameterfvATI"));
    assert(gl_mesa_extension("glBindTextureEXT")); /* alias of a GL 1.1 export */
    assert(gl_mesa_extension("glVertexPointerEXT"));
    extensions="GL_ATI_envmap_bumpmap_extra XGL_ATI_envmap_bumpmap";
    assert(!gl_mesa_extension("glTexBumpParameterfvATI")); /* token boundaries */
    assert(!gl_mesa_extension("glBindTextureEXT"));
    assert(!gl_mesa_extension("glVertexPointerEXT"));
    extensions="";
    assert(gl_mesa_extension("glDrawRangeElements")); /* core 1.2 */
    assert(!gl_mesa_extension("glCreateShader"));       /* core 2.0 */
    version="2.0 Mesa"; assert(gl_mesa_extension("glCreateShader"));
    version="1.1 Mesa"; assert(!gl_mesa_extension("glDrawRangeElements"));
    version=NULL; assert(!gl_mesa_extension("glCreateShader"));
    extensions=NULL; assert(!gl_mesa_extension("glBindTextureEXT"));
    extensions="GL_EXT_texture_object";
    assert(gl_mesa_extension("glBindTextureEXT")); /* final token */
    available=0; assert(!gl_mesa_extension("glBindTextureEXT"));
    available=1; bindable=0; assert(!gl_mesa_extension("glBindTextureEXT"));
    bindable=1;
    assert(!gl_mesa_extension("glBegin") && !gl_mesa_extension("glBogus") && !gl_mesa_extension(NULL));
    /* fx-sis315 round 12: a family module's entry points outside Mesa's glapi, by their extension. */
    extensions="GL_KTX_buffer_region GL_SGIS_multitexture GL_WIN_swap_hint";
    assert(gl_mesa_extension("glSelectTextureSGIS") && gl_mesa_extension("glMultiTexCoord4svSGIS"));
    assert(gl_mesa_extension("glMTexCoord2fSGIS") && gl_mesa_extension("glNewBufferRegion"));
    assert(gl_mesa_extension("glAddSwapHintRectWIN") && gl_mesa_extension("glDrawBufferRegion"));
    assert(!gl_mesa_extension("glSelectTextureTransformSGIS"));   /* not exported by the vendor */
    extensions="GL_SGIS_multitexture_x";
    assert(!gl_mesa_extension("glSelectTextureSGIS") && !gl_mesa_extension("glNewBufferRegion"));
    available=0; extensions="GL_SGIS_multitexture";
    assert(!gl_mesa_extension("glSelectTextureSGIS"));             /* the module does not answer it */
    available=1;
    /* fx-d3dtests: API-description category spellings must map to the
     * advertised extension, without relying on a newer core version. */
    version="2.1 Mesa";
    extensions="GL_NV_conditional_render";
    assert(gl_mesa_extension("glBeginConditionalRenderNV"));
    assert(gl_mesa_extension("glEndConditionalRenderNV"));
    assert(!gl_mesa_extension("glPolygonOffsetClamp"));
    extensions="GL_ARB_polygon_offset_clamp";
    assert(gl_mesa_extension("glPolygonOffsetClamp"));
    assert(!gl_mesa_extension("glBeginConditionalRenderNV"));
    assert(!gl_mesa_extension("glEndConditionalRenderNV"));
    extensions="GL_NV_conditional_render_extra GL_ARB_polygon_offset_clamp_extra";
    assert(!gl_mesa_extension("glBeginConditionalRenderNV"));
    assert(!gl_mesa_extension("glEndConditionalRenderNV"));
    assert(!gl_mesa_extension("glPolygonOffsetClamp"));
    extensions="GL_EXT_memory_object";
    assert(gl_mesa_extension("glGetUnsignedBytevEXT"));
    extensions="GL_EXT_semaphore";
    assert(gl_mesa_extension("glGetUnsignedBytevEXT"));
    extensions="GL_EXT_memory_object_extra GL_EXT_semaphore_extra";
    assert(!gl_mesa_extension("glGetUnsignedBytevEXT"));
    extensions="";
    assert(!gl_mesa_extension("glGetUnsignedBytevEXT"));
    puts("PASS fx-d3dtests lookup: EXT external objects accepts either advertised extension, exact tokens");
    puts("PASS fx-d3dtests lookup: NV conditional render and ARB polygon offset clamp, exact extension tokens");
    puts("PASS fx-cxrevcd WGL lookup: current context, exact extension tokens, versions, aliases, missing symbols and GL 1.1 exclusion");
    return 0;
}
