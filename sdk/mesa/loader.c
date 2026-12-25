/* SPDX-License-Identifier: MIT
 * Shared static Mesa context boundary. Family adaptation is registered in
 * drivers.c; WGL and the kernel control protocol do not name chips. */
#include "driver.h"
#include "glapi/glapi.h"
#include "main/context.h"
#include "drivers/common/meta.h"
#include "main/dispatch.h"
#include <stdlib.h>
#include <string.h>
/* sgis_checked: the context's GL_EXTENSIONS was examined for the SGIS name
 * (fx-hlfps3, cm_sgis_advertise below). */
struct cm_context { const struct cm_driver *driver; void *private; struct gl_context *gl; int meta_owned; int sgis_checked; };
static void cm_sgis_advertise(struct cm_context *c);
struct cm_context *cm_create(const struct cm_display *d,struct cm_context *share) {
    if(!d) return NULL;
    cm_platform_initialize();
    const struct cm_driver *driver=NULL;
    for(unsigned i=0;cm_drivers[i];i++) if(cm_drivers[i]->id==d->driver) driver=cm_drivers[i];
    if(!driver || (share && share->driver!=driver)) return NULL;
    struct cm_context *c=calloc(1,sizeof(*c)); if(!c) return NULL;
    c->driver=driver; c->private=driver->create(d,share?share->private:NULL);
    if(!c->private) { free(c); return NULL; }
    c->gl=_mesa_get_current_context();
    if(c->gl && !c->gl->Meta) { _mesa_meta_init(c->gl);c->meta_owned=1; }
    /* The driver's create made the context current: the name is appended
     * before anyone can have read (and kept) Mesa's string. */
    if(c->gl) cm_sgis_advertise(c);
    return c;
}
void cm_destroy(struct cm_context *c) { if(c) { if(c->meta_owned) _mesa_meta_free(c->gl); c->driver->destroy(c->private); free(c); } }
int cm_make_current(struct cm_context *c) {
    if(!c) return _mesa_make_current(NULL,NULL,NULL);
    int ok=c->driver->make_current(c->private);
    if(ok && !c->sgis_checked) cm_sgis_advertise(c);
    return ok;
}
int cm_resize(struct cm_context *c,unsigned w,unsigned h) {
    return c && c->driver->resize ? c->driver->resize(c->private,w,h) : -95;
}
int cm_finish(struct cm_context *c) { return c?c->driver->finish(c->private):-22; }
int cm_swap_control(struct cm_context *c) {
    return c && c->driver->wait_swap && c->driver->swap_interval && !c->driver->swap_interval(c->private,-1);
}
int cm_set_swap_interval(struct cm_context *c,int interval) {
    if(interval<0) return -22;
    return cm_swap_control(c)?c->driver->swap_interval(c->private,interval):-95;
}
int cm_wait_swap(struct cm_context *c) {
    return cm_swap_control(c)?c->driver->wait_swap(c->private):-95;
}
int cm_swap(struct cm_context *c) { return c?c->driver->swap(c->private):-22; }
int cm_flipped(struct cm_context *c) { return c && c->driver->flipped && c->driver->flipped(c->private); }
static void *cm_sgis_proc(const char *name);
void *cm_get_proc(const char *name) {
    /* Upstream's mangled glapi lookup expects the same prefix as its C
     * symbols, even though public WGL procedure names retain "gl". */
    if(!name || name[0]!='g' || name[1]!='l' || strlen(name)>250) return NULL;
    void *sgis=cm_sgis_proc(name);   /* fx-hlfps3: not in Mesa 7.11's glapi */
    if(sgis) return sgis;
    char mangled[256]; mangled[0]='m'; strcpy(mangled+1,name);
    return (void *)_glapi_get_proc_address(mangled);
}
void cm_get_cost(struct cm_context *c,struct cm_cost *out) { if(c) c->driver->cost(c->private,out); }
int cm_get_texture_stats(struct cm_context *c,struct cm_texture_stats *out) {
    if(!c || !c->driver->texture_stats) return 0;
    c->driver->texture_stats(c->private,out);
    return 1;
}

int cm_share(struct cm_context *d,struct cm_context *s) { return d && s && d->driver==s->driver && d->driver->share(d->private,s->private); }
void cm_error(unsigned error) { struct gl_context *c=_mesa_get_current_context(); if(c) _mesa_error(c,error,"CiukiOS device control"); }

#ifndef CIUKI_MESA_PE
void cm_platform_initialize(void) {} /* Native CRT already ran .init_array. */
void cm_platform_shutdown(void) {} /* Native CRT owns atexit. */
#endif

/* fx-hlfps3: GL_SGIS_multitexture on a context with two or more texture
 * units, as the period Windows ICDs advertised it next to
 * GL_ARB_multitexture (S3 Savage4 on Windows 98 SE: "GL_MAX_TEXTURE_UNITS 2
 * ... GL_ARB_multitexture ... GL_SGIS_multitexture", opengl.gpuinfo.org
 * report 10451; NVIDIA OpenGL Extension Specifications, 1999: SGIS_multitexture
 * on TNT and GeForce; Mesa 3.0 advertised it, Mesa 3.1 replaced it by
 * GL_ARB_multitexture and Mesa 7.11 has no entry point for it). The 1998
 * programs look for it alone: Half-Life 1.0's hw.dll (GLQuake gl_vidnt.c
 * CheckMultiTextureExtensions) strstr()s "GL_SGIS_multitexture " in the
 * pointer glGetString returned, takes glMTexCoord2fSGIS and
 * glSelectTextureSGIS, sets gl_texsort 0 (GLQuake gl_rmisc.c) and draws a
 * world face once with both textures (GL_MODULATE on units 0 and 1 in
 * hw.dll 0x10082d27) instead of twice (texture, then a GL_ZERO/GL_SRC_COLOR
 * lightmap pass).
 *
 * Tokens and errors are the ones CiukiOS measured on a Windows 9x ICD of
 * the same era (sisgl.dll, docs/design/sis315-3d-commands.md 9.1,
 * sdk/mesa-historical/sis315_render.c): TEXTURE0_SGIS is 0x835E (GLQuake
 * glquake.h, Quake II qgl.h; an earlier revision than the registry's
 * 0x83C7); glSelectTextureSGIS selects the server-side unit like
 * glActiveTextureARB, glTexCoord and the client arrays stay on unit 0
 * (glSelectTextureCoordSetSGIS is validated only), MultiTexCoord*SGIS
 * names a unit by its SGIS token. The calls go through the current dispatch,
 * so a display list being compiled records the ARB command.
 *
 * The name is appended after Mesa's last one: Mesa orders the string by year
 * so that programs copying it into a fixed buffer (the Quake III demo,
 * main/extensions.c) keep the names they look for; every existing name
 * keeps its offset. Each name is followed by a space, as Mesa writes them,
 * which GLQuake's strstr needs. */
#define CM_TEXTURE0_SGIS 0x835Eu
static int cm_sgis_listed(const char *list,const char *name) {
    size_t n=strlen(name);
    for(const char *at=list;at && (at=strstr(at,name));at+=n)
        if((at==list || at[-1]==' ') && (!at[n] || at[n]==' ')) return 1;
    return 0;
}
static void cm_sgis_advertise(struct cm_context *c) {
    struct gl_context *gl=c->gl;
    if(!gl || !gl->Extensions.String) return;   /* built at the first make-current */
    c->sgis_checked=1;
    const char *old=(const char *)gl->Extensions.String;
    static const char name[]="GL_SGIS_multitexture";
    if(!gl->Extensions.ARB_multitexture || gl->Const.MaxTextureUnits<2 || gl->Const.MaxTextureCoordUnits<2 ||
       !cm_sgis_listed(old,"GL_ARB_multitexture") || cm_sgis_listed(old,name)) return;
    size_t n=strlen(old),pad=n && old[n-1]!=' ';
    char *s=malloc(n+pad+sizeof(name)+1);
    if(!s) return;   /* Mesa's string stays as it is */
    memcpy(s,old,n);
    if(pad) s[n++]=' ';
    memcpy(s+n,name,sizeof(name)-1); n+=sizeof(name)-1;
    s[n++]=' '; s[n]=0;
    /* _mesa_free_context_data frees the string with free() (context.c). */
    gl->Extensions.String=(GLubyte *)s;
    free((void *)old);
}
/* Server unit for Select*SGIS: outside glBegin/glEnd, 0x835E + i with i a
 * unit of the context; a later SGIS token is GL_INVALID_OPERATION, any other
 * value GL_INVALID_ENUM (sisgl.dll, sis315_render.c sgis_unit). */
static int cm_sgis_unit(struct gl_context *ctx,GLenum target,GLuint units,const char *what) {
    if(ctx->Driver.CurrentExecPrimitive!=PRIM_OUTSIDE_BEGIN_END) { _mesa_error(ctx,GL_INVALID_OPERATION,"%s",what); return -1; }
    if(target>=CM_TEXTURE0_SGIS && target<CM_TEXTURE0_SGIS+32u) {
        if(target-CM_TEXTURE0_SGIS<units) return (int)(target-CM_TEXTURE0_SGIS);
        _mesa_error(ctx,GL_INVALID_OPERATION,"%s",what);
        return -1;
    }
    _mesa_error(ctx,GL_INVALID_ENUM,"%s",what);
    return -1;
}
static void GLAPIENTRY cm_sgis_select_texture(GLenum target) {
    GET_CURRENT_CONTEXT(ctx);
    int u=ctx ? cm_sgis_unit(ctx,target,ctx->Const.MaxTextureUnits,"glSelectTextureSGIS") : -1;
    if(u>=0) CALL_ActiveTextureARB(GET_DISPATCH(),((GLenum)(GL_TEXTURE0_ARB+u)));
}
static void GLAPIENTRY cm_sgis_select_coord_set(GLenum target) {
    GET_CURRENT_CONTEXT(ctx);
    if(ctx) (void)cm_sgis_unit(ctx,target,ctx->Const.MaxTextureCoordUnits,"glSelectTextureCoordSetSGIS");
}
static void GLAPIENTRY cm_sgis_coord_pointer(GLenum target,GLint size,GLenum type,GLsizei stride,const GLvoid *p) {
    GET_CURRENT_CONTEXT(ctx);
    (void)target; (void)type; (void)p;
    if(ctx && (size<1 || size>4 || stride<0)) _mesa_error(ctx,GL_INVALID_VALUE,"glMultiTexCoordPointerSGIS");
}
/* MultiTexCoord<n><T>[v]SGIS: the coordinate of unit 0x835E + i, as
 * glMultiTexCoord*ARB; any other target (the ARB tokens too) is
 * GL_INVALID_ENUM. Legal inside glBegin/glEnd. */
static int cm_sgis_coord_unit(GLenum target) {
    GET_CURRENT_CONTEXT(ctx);
    if(ctx && target-CM_TEXTURE0_SGIS<ctx->Const.MaxTextureCoordUnits) return (int)(target-CM_TEXTURE0_SGIS);
    if(ctx) _mesa_error(ctx,GL_INVALID_ENUM,"glMultiTexCoordSGIS");
    return -1;
}
#define CM_SGIS_COORDS(X)                                                                          \
    X(1d,(GLenum t,GLdouble s),(u,s)) X(1f,(GLenum t,GLfloat s),(u,s))                              \
    X(1i,(GLenum t,GLint s),(u,s)) X(1s,(GLenum t,GLshort s),(u,s))                                 \
    X(2d,(GLenum t,GLdouble s,GLdouble q),(u,s,q)) X(2f,(GLenum t,GLfloat s,GLfloat q),(u,s,q))     \
    X(2i,(GLenum t,GLint s,GLint q),(u,s,q)) X(2s,(GLenum t,GLshort s,GLshort q),(u,s,q))           \
    X(3d,(GLenum t,GLdouble s,GLdouble q,GLdouble r0),(u,s,q,r0))                                   \
    X(3f,(GLenum t,GLfloat s,GLfloat q,GLfloat r0),(u,s,q,r0))                                      \
    X(3i,(GLenum t,GLint s,GLint q,GLint r0),(u,s,q,r0))                                            \
    X(3s,(GLenum t,GLshort s,GLshort q,GLshort r0),(u,s,q,r0))                                      \
    X(4d,(GLenum t,GLdouble s,GLdouble q,GLdouble r0,GLdouble w),(u,s,q,r0,w))                      \
    X(4f,(GLenum t,GLfloat s,GLfloat q,GLfloat r0,GLfloat w),(u,s,q,r0,w))                          \
    X(4i,(GLenum t,GLint s,GLint q,GLint r0,GLint w),(u,s,q,r0,w))                                  \
    X(4s,(GLenum t,GLshort s,GLshort q,GLshort r0,GLshort w),(u,s,q,r0,w))                          \
    X(1dv,(GLenum t,const GLdouble *v),(u,v)) X(1fv,(GLenum t,const GLfloat *v),(u,v))              \
    X(1iv,(GLenum t,const GLint *v),(u,v)) X(1sv,(GLenum t,const GLshort *v),(u,v))                 \
    X(2dv,(GLenum t,const GLdouble *v),(u,v)) X(2fv,(GLenum t,const GLfloat *v),(u,v))              \
    X(2iv,(GLenum t,const GLint *v),(u,v)) X(2sv,(GLenum t,const GLshort *v),(u,v))                 \
    X(3dv,(GLenum t,const GLdouble *v),(u,v)) X(3fv,(GLenum t,const GLfloat *v),(u,v))              \
    X(3iv,(GLenum t,const GLint *v),(u,v)) X(3sv,(GLenum t,const GLshort *v),(u,v))                 \
    X(4dv,(GLenum t,const GLdouble *v),(u,v)) X(4fv,(GLenum t,const GLfloat *v),(u,v))              \
    X(4iv,(GLenum t,const GLint *v),(u,v)) X(4sv,(GLenum t,const GLshort *v),(u,v))
#define CM_SGIS_COORD(sfx,params,args)                                                             \
    static void GLAPIENTRY cm_sgis_coord_##sfx params {                                            \
        int i=cm_sgis_coord_unit(t);                                                               \
        GLenum u=(GLenum)(GL_TEXTURE0_ARB+i);                                                      \
        if(i>=0) CALL_MultiTexCoord##sfx##ARB(GET_DISPATCH(),args);                                \
    }
CM_SGIS_COORDS(CM_SGIS_COORD)
#undef CM_SGIS_COORD
/* The names the WGL front end resolves for GL_SGIS_multitexture
 * (sdk/win32/opengl32/mesa_extensions.c): the vendor's set, with
 * glMTexCoord2fSGIS, the short alias GLQuake, Quake II and Half-Life ask for
 * (Mesa 3.0 src/FX/fxwgl.c lists it as glMultiTexCoord2fSGIS). */
static const struct { const char *name; void *proc; } cm_sgis_procs[]={
#define CM_SGIS_ENTRY(sfx,params,args) {"glMultiTexCoord" #sfx "SGIS",(void *)cm_sgis_coord_##sfx},
    CM_SGIS_COORDS(CM_SGIS_ENTRY)
#undef CM_SGIS_ENTRY
    {"glMTexCoord2fSGIS",(void *)cm_sgis_coord_2f},
    {"glSelectTextureSGIS",(void *)cm_sgis_select_texture},
    {"glSelectTextureCoordSetSGIS",(void *)cm_sgis_select_coord_set},
    {"glMultiTexCoordPointerSGIS",(void *)cm_sgis_coord_pointer},
};
static void *cm_sgis_proc(const char *name) {
    size_t n=strlen(name);
    if(n<6 || strcmp(name+n-4,"SGIS")) return NULL;
    for(unsigned i=0;i<sizeof(cm_sgis_procs)/sizeof(cm_sgis_procs[0]);i++)
        if(!strcmp(name,cm_sgis_procs[i].name)) return cm_sgis_procs[i].proc;
    return NULL;
}
