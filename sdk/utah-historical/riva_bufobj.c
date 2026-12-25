/* SPDX-License-Identifier: MIT
 * CiukiOS (fx-gpuhist round 27, lead decision 2, option A): GL_ARB_vertex_buffer_object for the Mesa 3.2.1 core of the
 * Riva 128 module (Utah-GLX NV03), in client memory. Wine 9's WineD3D creates and binds buffer objects whatever the
 * driver (context_gl.c wined3d_context_gl_create_bo: glGenBuffers; texture.c wined3d_texture_gl_allocate_mutable_storage:
 * glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0)), and Mesa 3.2 predates the extension (2003). Later Mesa's core implements it for
 * every driver without hardware buffer objects exactly this way, and this unit follows it:
 *   - Mesa 6.5.3 src/mesa/main/bufferobj.c: names from the share group's hash (_mesa_GenBuffersARB creates the objects,
 *     _mesa_BindBufferARB creates an object for an unused name), the store a malloc'd copy (_mesa_buffer_data,
 *     _mesa_buffer_subdata, _mesa_buffer_get_subdata), MapBuffer returns the store (_mesa_buffer_map), the argument and
 *     state checks and errors of each entry (get_buffer, buffer_object_subdata_range_good), deletion resets the current
 *     context's bindings of the object, its array bindings included (_mesa_DeleteBuffersARB, unbind_array_object), and
 *     storage lives while anything refers to it (RefCount);
 *   - Mesa 6.5.3 src/mesa/main/varray.c update_array: a gl*Pointer call made while an ARRAY_BUFFER is bound records the
 *     object and takes the pointer as an offset into it; src/mesa/main/api_validate.c _mesa_validate_DrawElements: the
 *     indices are an offset into the ELEMENT_ARRAY_BUFFER, and a draw whose indices run past its end is dropped without an
 *     error; GL_*_ARRAY_BUFFER_BINDING and glGetPointerv answer the object's name and the offset (get.c, getstring.c);
 *   - Mesa 7.11.2 src/mesa/main/api_validate.c (ctx->Const.CheckArrayBounds, check_index_bounds): a draw that would read
 *     an enabled array past the end of its buffer object is dropped. The store is this process's own memory, so this is
 *     not a security boundary (the kernel's D5 verifier is), but a draw must never read freed or foreign heap memory.
 * Mesa 3.2's own array code reads ctx->Array.*.Ptr when it draws, so the offset is resolved into a pointer to the store
 * by calling the core's own gl*Pointer entry with it; the resolution is repeated before a draw whenever the store moved
 * (glBufferData reallocates it), and the current context's arrays are re-resolved at once by glBufferData.
 * Pixel buffer objects as well, as Mesa 6.5.3's core implements them for every driver beside the vertex buffer objects
 * (bufferobj.c get_buffer and _mesa_BindBufferARB accept the pixel targets whatever the extension flags): PIXEL_PACK/
 * UNPACK_BUFFER bindings (WineD3D unbinds GL_PIXEL_UNPACK_BUFFER unconditionally), and the pixel pointer of the core's pixel
 * entries (glTexImage*, glTexSubImage*, glDrawPixels, glReadPixels, glBitmap, glPolygonStipple, glGetPolygonStipple,
 * glGetTexImage and the EXT colour tables; Mesa 3.2's imaging-subset entries are stubs that raise GL_INVALID_OPERATION)
 * is an offset into the bound buffer. The access is checked first as bufferobj.c _mesa_validate_pbo_access does
 * (GL_INVALID_OPERATION, "invalid PBO access", for a read or write past the store or into a mapped buffer: teximage.c,
 * drawpix.c), with the extent computed as Mesa 3.2's own unpack and pack code walks the image (image.c
 * gl_pixel_addr_in_image, unpack_bitmap), in 64 bits. Round 28 (lead decision b): the pixel buffer objects are advertised
 * too, under both names Mesa 7.11.2's _mesa_enable_sw_extensions turns on for every driver (extensions.c:
 * GL_ARB_pixel_buffer_object and GL_EXT_pixel_buffer_object, both o(EXT_pixel_buffer_object)), now that the core's
 * glGetTexImage returns the GL 1.2 packed pixel types (sdk/utah-historical/build.py patch_get_tex_image: Mesa 3.2's
 * gl_GetTexImage checked its type with gl_sizeof_type and refused GL_UNSIGNED_INT_8_8_8_8_REV, so WineD3D's round trip
 * in GL_BGRA/GL_UNSIGNED_INT_8_8_8_8_REV, adapter_gl.c test_pbo_functionality, raised GL_INVALID_ENUM in round 27).
 * CiukiOS addition: this unit changes no upstream line of Utah-GLX or Mesa 3.2 (third_party/utah-glx-historical/
 * PATCHES.md, rounds 27 and 28). */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "GL/gl.h"
#include "types.h"
#include "context.h"
#include "extensions.h"
#include "image.h"
#include "riva_bufobj.h"

/* GL_ARB_vertex_buffer_object (the ARB names; GL 1.5 has the same values) */
#define BO_ARRAY_BUFFER 0x8892u
#define BO_ELEMENT_ARRAY_BUFFER 0x8893u
#define BO_PIXEL_PACK_BUFFER 0x88EBu
#define BO_PIXEL_UNPACK_BUFFER 0x88ECu
#define BO_ARRAY_BUFFER_BINDING 0x8894u
#define BO_ELEMENT_ARRAY_BUFFER_BINDING 0x8895u
#define BO_VERTEX_ARRAY_BUFFER_BINDING 0x8896u
#define BO_NORMAL_ARRAY_BUFFER_BINDING 0x8897u
#define BO_COLOR_ARRAY_BUFFER_BINDING 0x8898u
#define BO_INDEX_ARRAY_BUFFER_BINDING 0x8899u
#define BO_TEXTURE_COORD_ARRAY_BUFFER_BINDING 0x889Au
#define BO_EDGE_FLAG_ARRAY_BUFFER_BINDING 0x889Bu
#define BO_PIXEL_PACK_BUFFER_BINDING 0x88EDu
#define BO_PIXEL_UNPACK_BUFFER_BINDING 0x88EFu
#define BO_STREAM_DRAW 0x88E0u
#define BO_DYNAMIC_COPY 0x88EAu
#define BO_STATIC_DRAW 0x88E4u
#define BO_READ_ONLY 0x88B8u
#define BO_WRITE_ONLY 0x88B9u
#define BO_READ_WRITE 0x88BAu
#define BO_BUFFER_SIZE 0x8764u
#define BO_BUFFER_USAGE 0x8765u
#define BO_BUFFER_ACCESS 0x88BBu
#define BO_BUFFER_MAPPED 0x88BCu
#define BO_BUFFER_MAP_POINTER 0x88BDu
/* GL 1.1 */
#define BO_CLIENT_VERTEX_ARRAY_BIT 0x00000002u
#define BO_VERTEX_ARRAY_POINTER 0x808Eu
#define BO_NORMAL_ARRAY_POINTER 0x808Fu
#define BO_COLOR_ARRAY_POINTER 0x8090u
#define BO_INDEX_ARRAY_POINTER 0x8091u
#define BO_TEXTURE_COORD_ARRAY_POINTER 0x8092u
#define BO_EDGE_FLAG_ARRAY_POINTER 0x8093u
#define BO_CLIENT_PIXEL_STORE_BIT 0x00000001u
#define BO_TEXTURE_WIDTH 0x1000u
#define BO_TEXTURE_HEIGHT 0x1001u
#define BO_TEXTURE_DEPTH 0x8071u
#define BO_TEXTURE_1D 0x0DE0u
#define BO_COLOR_TABLE_WIDTH 0x80D9u

typedef ptrdiff_t bo_sizeiptr;          /* GLsizeiptrARB / GLintptrARB (the extension's types) */
#define BO_HASH 64u

struct bo {
    struct bo *next;                    /* the name space's hash chain */
    GLuint name;
    unsigned refs;                      /* the name (while not deleted), every binding, array and saved entry */
    int named;
    unsigned char *data;                /* NULL until the first glBufferData of a non-empty store */
    size_t size;
    unsigned usage, access;
    int mapped;
};
struct space {                          /* one per Mesa share group (ctx->Shared) */
    struct space *next;
    void *shared;
    unsigned contexts;
    GLuint next_name;
    struct bo *hash[BO_HASH];
};
enum { A_VERTEX, A_NORMAL, A_COLOR, A_INDEX, A_EDGE, A_TEX0, A_COUNT = A_TEX0 + MAX_TEXTURE_UNITS };
struct array_ref {                      /* an array of ctx->Array sourced from a buffer object */
    struct bo *obj;
    size_t offset;
    unsigned char *base;                /* obj->data when the core's pointer was set */
};
struct saved {                          /* the buffer-object part of a glPushClientAttrib */
    int arrays, pixels;
    struct array_ref a[A_COUNT];
    struct bo *array_buffer, *element_buffer;
    struct bo *pack_buffer, *unpack_buffer;
};
struct cstate {
    struct cstate *next;
    GLcontext *ctx;
    struct space *space;
    struct bo *array_buffer, *element_buffer;
    struct bo *pack_buffer, *unpack_buffer;
    struct array_ref a[A_COUNT];
    struct saved stack[MAX_CLIENT_ATTRIB_STACK_DEPTH];
};

static struct space *spaces;
static struct cstate *states;
static struct ciuki_bufobj_stats stats;

/* ---- objects, names, references ----------------------------------------------------------------------------- */
static struct bo *lookup(const struct space *s, GLuint name)
{
    struct bo *o;
    if (!s || !name) return NULL;
    for (o = s->hash[name % BO_HASH]; o; o = o->next)
        if (o->name == name) return o;
    return NULL;
}
static struct bo *ref(struct bo *o) { if (o) ++o->refs; return o; }
static void unref(struct bo *o)
{
    if (!o || --o->refs) return;
    if (o->data) stats.bytes -= (unsigned long)o->size;
    free(o->data);
    free(o);
    --stats.objects;
}
static struct bo *create(struct space *s, GLuint name)
{
    struct bo *o = calloc(1, sizeof(*o));
    if (!o) return NULL;
    o->name = name;
    o->refs = 1;                        /* the name */
    o->named = 1;
    o->usage = BO_STATIC_DRAW;          /* the initial state (ARB_vertex_buffer_object table 2.6) */
    o->access = BO_READ_WRITE;
    o->next = s->hash[name % BO_HASH];
    s->hash[name % BO_HASH] = o;
    ++stats.objects;
    return o;
}
static void unname(struct space *s, struct bo *o)
{
    struct bo **link;
    for (link = &s->hash[o->name % BO_HASH]; *link; link = &(*link)->next)
        if (*link == o) { *link = o->next; break; }
    o->next = NULL;
    o->named = 0;
    unref(o);
}
static void set_ref(struct bo **slot, struct bo *o)
{
    struct bo *old = *slot;
    *slot = ref(o);
    unref(old);
}

static struct cstate *state_of(GLcontext *ctx)
{
    struct cstate *c;
    for (c = states; c; c = c->next)
        if (c->ctx == ctx) return c;
    return NULL;
}
static struct cstate *current(GLcontext **out)
{
    GLcontext *ctx = gl_get_current_context();
    *out = ctx;
    return ctx ? state_of(ctx) : NULL;
}

/* ---- the core's arrays -------------------------------------------------------------------------------------- */
static struct gl_client_array *mesa_array(GLcontext *ctx, unsigned which)
{
    switch (which) {
    case A_VERTEX: return &ctx->Array.Vertex;
    case A_NORMAL: return &ctx->Array.Normal;
    case A_COLOR: return &ctx->Array.Color;
    case A_INDEX: return &ctx->Array.Index;
    case A_EDGE: return &ctx->Array.EdgeFlag;
    default: return &ctx->Array.TexCoord[which - A_TEX0];
    }
}
static size_t type_size(unsigned type)
{
    switch (type) {
    case GL_BYTE: case GL_UNSIGNED_BYTE: return 1;
    case GL_SHORT: case GL_UNSIGNED_SHORT: return 2;
    case GL_INT: case GL_UNSIGNED_INT: case GL_FLOAT: return 4;
    case GL_DOUBLE: return 8;
    default: return 0;
    }
}
/* The bytes one element of the array reads (the core's translate functions read Size components of Type; the edge
 * flag is one GLboolean). */
static size_t element_bytes(GLcontext *ctx, unsigned which)
{
    const struct gl_client_array *a = mesa_array(ctx, which);
    if (which == A_EDGE) return sizeof(GLboolean);
    if (which == A_NORMAL) return 3u * type_size((unsigned)a->Type);
    if (which == A_INDEX) return type_size((unsigned)a->Type);
    return (size_t)a->Size * type_size((unsigned)a->Type);
}
static const GLvoid *address(const struct bo *o, size_t offset)
{
    return (const GLvoid *)((uintptr_t)o->data + offset);
}
/* The core's own gl*Pointer with the array's current size, type and user stride, at `p`. */
static void core_pointer(GLcontext *ctx, unsigned which, const GLvoid *p)
{
    const struct gl_client_array *a = mesa_array(ctx, which);
    switch (which) {
    case A_VERTEX: glVertexPointer(a->Size, a->Type, a->Stride, p); break;
    case A_NORMAL: glNormalPointer(a->Type, a->Stride, p); break;
    case A_COLOR: glColorPointer(a->Size, a->Type, a->Stride, p); break;
    case A_INDEX: glIndexPointer(a->Type, a->Stride, p); break;
    case A_EDGE: glEdgeFlagPointer(a->Stride, p); break;
    default: {
        GLint unit = ctx->Array.ActiveTexture;
        ctx->Array.ActiveTexture = (GLint)(which - A_TEX0);   /* gl_ClientActiveTexture sets only this field */
        glTexCoordPointer(a->Size, a->Type, a->Stride, p);
        ctx->Array.ActiveTexture = unit;
        break;
    }
    }
}
/* Every array of the context sourced from a moved store gets its pointer again. */
static void resolve(GLcontext *ctx, struct cstate *c)
{
    unsigned i;
    for (i = 0; i < A_COUNT; ++i) {
        struct array_ref *r = &c->a[i];
        if (r->obj && r->base != r->obj->data) {
            r->base = r->obj->data;
            core_pointer(ctx, i, address(r->obj, r->offset));
        }
    }
}
static int enabled(GLcontext *ctx, unsigned which)
{
    if (which >= A_TEX0 && which - A_TEX0 >= ctx->Const.MaxTextureUnits) return 0;
    return mesa_array(ctx, which)->Enabled != 0;
}
/* The arrays are resolved; 1 when element `max` of every enabled buffer-object array is inside its store
 * (CheckArrayBounds), else 0: the draw is dropped. */
static int prepare(GLcontext *ctx, struct cstate *c, unsigned long long max)
{
    unsigned i;
    resolve(ctx, c);
    for (i = 0; i < A_COUNT; ++i) {
        const struct array_ref *r = &c->a[i];
        unsigned long long need;
        if (!r->obj || !enabled(ctx, i)) continue;
        need = (unsigned long long)r->offset + max * (unsigned long long)mesa_array(ctx, i)->StrideB +
               element_bytes(ctx, i);
        if (!r->obj->data || need > r->obj->size) {
            ++stats.skipped_draws;
            return 0;
        }
    }
    return 1;
}
static int any_buffer_array(GLcontext *ctx, const struct cstate *c)
{
    unsigned i;
    for (i = 0; i < A_COUNT; ++i)
        if (c->a[i].obj && enabled(ctx, i)) return 1;
    return 0;
}
/* After a core gl*Pointer call with `p`: the array is the bound ARRAY_BUFFER's at `offset`, or client memory. The
 * core rejected the call (a GL error, nothing changed) when its pointer is not `p`. */
static void record(GLcontext *ctx, struct cstate *c, unsigned which, const GLvoid *p, struct bo *o, size_t offset)
{
    struct array_ref *r = &c->a[which];
    if (mesa_array(ctx, which)->Ptr != (void *)p) return;
    set_ref(&r->obj, o);
    r->offset = o ? offset : 0;
    r->base = o ? o->data : NULL;
}
static const GLvoid *source(const struct cstate *c, const GLvoid *ptr)
{
    return c && c->array_buffer ? address(c->array_buffer, (size_t)(uintptr_t)ptr) : ptr;
}

/* ---- buffer-object entry points ----------------------------------------------------------------------------- */
#define ENTER(where, fail)                                                                                         \
    GLcontext *ctx;                                                                                                \
    struct cstate *c = current(&ctx);                                                                              \
    if (!ctx) return fail;                                                                                         \
    if (!c) { gl_error(ctx, GL_INVALID_OPERATION, where); return fail; }                                           \
    do {                                                                                                           \
        struct immediate *IM = ctx->input;                                                                         \
        if ((IM->Flag[IM->Count] & (VERT_BEGIN | VERT_END)) != VERT_END) {                                         \
            FLUSH_VB(ctx, where);                                                                                  \
            if (ctx->Current.Primitive != GL_POLYGON + 1) { gl_error(ctx, GL_INVALID_OPERATION, where); return fail; } \
        }                                                                                                          \
    } while (0)

/* The binding of `target`; NULL for an unknown target (the caller raises GL_INVALID_ENUM, get_buffer). */
static struct bo **binding(struct cstate *c, unsigned target)
{
    if (target == BO_ARRAY_BUFFER) return &c->array_buffer;
    if (target == BO_ELEMENT_ARRAY_BUFFER) return &c->element_buffer;
    if (target == BO_PIXEL_PACK_BUFFER) return &c->pack_buffer;
    if (target == BO_PIXEL_UNPACK_BUFFER) return &c->unpack_buffer;
    return NULL;
}
static void GLAPIENTRY bo_GenBuffers(GLsizei n, GLuint *names)
{
    GLsizei i;
    ENTER("glGenBuffersARB", );
    if (n < 0) { gl_error(ctx, GL_INVALID_VALUE, "glGenBuffersARB"); return; }
    if (!names) return;
    for (i = 0; i < n; ++i) {
        GLuint name = c->space->next_name;
        while (!name || lookup(c->space, name)) ++name;
        if (!create(c->space, name)) {
            /* the names already made stay valid; the caller sees the error */
            gl_error(ctx, GL_OUT_OF_MEMORY, "glGenBuffersARB");
            return;
        }
        names[i] = name;
        c->space->next_name = name + 1;
    }
}
static void reset_current_bindings(GLcontext *ctx, struct cstate *c, struct bo *o)
{
    unsigned i;
    if (c->array_buffer == o) set_ref(&c->array_buffer, NULL);
    if (c->element_buffer == o) set_ref(&c->element_buffer, NULL);
    if (c->pack_buffer == o) set_ref(&c->pack_buffer, NULL);
    if (c->unpack_buffer == o) set_ref(&c->unpack_buffer, NULL);
    for (i = 0; i < A_COUNT; ++i)
        if (c->a[i].obj == o) {
            /* the array's binding reverts to zero and its pointer is again the plain value it was given
             * (unbind_array_object leaves Ptr, the offset, as a client address) */
            size_t offset = c->a[i].offset;
            set_ref(&c->a[i].obj, NULL);
            c->a[i].offset = 0;
            c->a[i].base = NULL;
            core_pointer(ctx, i, (const GLvoid *)(uintptr_t)offset);
        }
}
static void GLAPIENTRY bo_DeleteBuffers(GLsizei n, const GLuint *names)
{
    GLsizei i;
    ENTER("glDeleteBuffersARB", );
    if (n < 0) { gl_error(ctx, GL_INVALID_VALUE, "glDeleteBuffersARB"); return; }
    if (!names) return;
    FLUSH_VB(ctx, "glDeleteBuffersARB");
    for (i = 0; i < n; ++i) {
        struct bo *o = lookup(c->space, names[i]);
        if (!o) continue;               /* zero and unused names are ignored */
        o->mapped = 0;                  /* a mapped object is unmapped first */
        reset_current_bindings(ctx, c, o);
        unname(c->space, o);
    }
}
static GLboolean GLAPIENTRY bo_IsBuffer(GLuint name)
{
    ENTER("glIsBufferARB", GL_FALSE);
    return lookup(c->space, name) ? GL_TRUE : GL_FALSE;
}
static void GLAPIENTRY bo_BindBuffer(GLenum target, GLuint name)
{
    struct bo **slot, *o = NULL;
    unsigned t = (unsigned)target;
    ENTER("glBindBufferARB", );
    slot = binding(c, t);
    if (!slot) { gl_error(ctx, GL_INVALID_ENUM, "glBindBufferARB(target)"); return; }
    if (name) {
        o = lookup(c->space, name);
        if (!o && !(o = create(c->space, name))) { gl_error(ctx, GL_OUT_OF_MEMORY, "glBindBufferARB"); return; }
    }
    set_ref(slot, o);
}
static struct bo *bound(GLcontext *ctx, struct cstate *c, GLenum target, const char *where)
{
    struct bo **slot = binding(c, (unsigned)target);
    if (!slot) { gl_error(ctx, GL_INVALID_ENUM, where); return NULL; }
    if (!*slot) { gl_error(ctx, GL_INVALID_OPERATION, where); return NULL; }
    return *slot;
}
static void GLAPIENTRY bo_BufferData(GLenum target, bo_sizeiptr size, const GLvoid *data, GLenum usage)
{
    struct bo *o;
    unsigned char *store;
    unsigned u = (unsigned)usage;
    ENTER("glBufferDataARB", );
    if (size < 0) { gl_error(ctx, GL_INVALID_VALUE, "glBufferDataARB(size < 0)"); return; }
    if (u < BO_STREAM_DRAW || u > BO_DYNAMIC_COPY || (u & 3u) == 3u) {
        gl_error(ctx, GL_INVALID_ENUM, "glBufferDataARB(usage)");
        return;
    }
    if (!(o = bound(ctx, c, target, "glBufferDataARB"))) return;
    if (o->mapped) { gl_error(ctx, GL_INVALID_OPERATION, "glBufferDataARB(buffer is mapped)"); return; }
    store = NULL;
    if (size) {
        store = malloc((size_t)size);
        if (!store) { gl_error(ctx, GL_OUT_OF_MEMORY, "glBufferDataARB"); return; }
        if (data) memcpy(store, data, (size_t)size);
        else memset(store, 0, (size_t)size);
    }
    FLUSH_VB(ctx, "glBufferDataARB");   /* pending vertices still read the old store */
    if (o->data) stats.bytes -= (unsigned long)o->size;
    free(o->data);
    o->data = store;
    o->size = (size_t)size;
    o->usage = u;
    if (store) stats.bytes += (unsigned long)o->size;
    resolve(ctx, c);                    /* the current context's arrays follow the store now */
}
static int range_good(GLcontext *ctx, struct bo *o, bo_sizeiptr offset, bo_sizeiptr size, const char *where)
{
    if (offset < 0 || size < 0 || (size_t)offset > o->size || (size_t)size > o->size - (size_t)offset) {
        gl_error(ctx, GL_INVALID_VALUE, where);
        return 0;
    }
    if (o->mapped) { gl_error(ctx, GL_INVALID_OPERATION, where); return 0; }
    return 1;
}
static void GLAPIENTRY bo_BufferSubData(GLenum target, bo_sizeiptr offset, bo_sizeiptr size, const GLvoid *data)
{
    struct bo *o;
    ENTER("glBufferSubDataARB", );
    if (!(o = bound(ctx, c, target, "glBufferSubDataARB")) ||
        !range_good(ctx, o, offset, size, "glBufferSubDataARB"))
        return;
    FLUSH_VB(ctx, "glBufferSubDataARB");
    if (size && data) memcpy(o->data + offset, data, (size_t)size);
}
static void GLAPIENTRY bo_GetBufferSubData(GLenum target, bo_sizeiptr offset, bo_sizeiptr size, GLvoid *data)
{
    struct bo *o;
    ENTER("glGetBufferSubDataARB", );
    if (!(o = bound(ctx, c, target, "glGetBufferSubDataARB")) ||
        !range_good(ctx, o, offset, size, "glGetBufferSubDataARB"))
        return;
    if (size && data) memcpy(data, o->data + offset, (size_t)size);
}
static GLvoid *GLAPIENTRY bo_MapBuffer(GLenum target, GLenum access)
{
    struct bo *o;
    unsigned a = (unsigned)access;
    ENTER("glMapBufferARB", NULL);
    if (a != BO_READ_ONLY && a != BO_WRITE_ONLY && a != BO_READ_WRITE) {
        gl_error(ctx, GL_INVALID_ENUM, "glMapBufferARB(access)");
        return NULL;
    }
    if (!(o = bound(ctx, c, target, "glMapBufferARB"))) return NULL;
    if (o->mapped) { gl_error(ctx, GL_INVALID_OPERATION, "glMapBufferARB(already mapped)"); return NULL; }
    FLUSH_VB(ctx, "glMapBufferARB");
    o->mapped = 1;
    o->access = a;
    return o->data;
}
static GLboolean GLAPIENTRY bo_UnmapBuffer(GLenum target)
{
    struct bo *o;
    ENTER("glUnmapBufferARB", GL_FALSE);
    if (!(o = bound(ctx, c, target, "glUnmapBufferARB"))) return GL_FALSE;
    if (!o->mapped) { gl_error(ctx, GL_INVALID_OPERATION, "glUnmapBufferARB"); return GL_FALSE; }
    o->mapped = 0;
    o->access = BO_READ_WRITE;
    return GL_TRUE;
}
static void GLAPIENTRY bo_GetBufferParameteriv(GLenum target, GLenum pname, GLint *params)
{
    struct bo *o;
    ENTER("glGetBufferParameterivARB", );
    if (!(o = bound(ctx, c, target, "glGetBufferParameterivARB")) || !params) return;
    switch ((unsigned)pname) {
    case BO_BUFFER_SIZE: *params = (GLint)o->size; break;
    case BO_BUFFER_USAGE: *params = (GLint)o->usage; break;
    case BO_BUFFER_ACCESS: *params = (GLint)o->access; break;
    case BO_BUFFER_MAPPED: *params = o->mapped ? GL_TRUE : GL_FALSE; break;
    default: gl_error(ctx, GL_INVALID_ENUM, "glGetBufferParameterivARB(pname)");
    }
}
static void GLAPIENTRY bo_GetBufferPointerv(GLenum target, GLenum pname, GLvoid **params)
{
    struct bo *o;
    ENTER("glGetBufferPointervARB", );
    if ((unsigned)pname != BO_BUFFER_MAP_POINTER) {
        gl_error(ctx, GL_INVALID_ENUM, "glGetBufferPointervARB(pname)");
        return;
    }
    if (!(o = bound(ctx, c, target, "glGetBufferPointervARB")) || !params) return;
    *params = o->mapped ? o->data : NULL;
}

/* ---- the core's array entries: offsets into the bound ARRAY_BUFFER ------------------------------------------ */
#define POINTER_ENTRY(fn, which, params, call)                                                                     \
    static void GLAPIENTRY bo_##fn params                                                                          \
    {                                                                                                              \
        GLcontext *ctx;                                                                                            \
        struct cstate *c = current(&ctx);                                                                          \
        const GLvoid *p = source(c, ptr);                                                                          \
        call;                                                                                                      \
        if (c) record(ctx, c, which, p, c->array_buffer, (size_t)(uintptr_t)ptr);                                  \
    }
POINTER_ENTRY(VertexPointer, A_VERTEX, (GLint size, GLenum type, GLsizei stride, const GLvoid *ptr),
              glVertexPointer(size, type, stride, p))
POINTER_ENTRY(NormalPointer, A_NORMAL, (GLenum type, GLsizei stride, const GLvoid *ptr),
              glNormalPointer(type, stride, p))
POINTER_ENTRY(ColorPointer, A_COLOR, (GLint size, GLenum type, GLsizei stride, const GLvoid *ptr),
              glColorPointer(size, type, stride, p))
POINTER_ENTRY(IndexPointer, A_INDEX, (GLenum type, GLsizei stride, const GLvoid *ptr),
              glIndexPointer(type, stride, p))
POINTER_ENTRY(EdgeFlagPointer, A_EDGE, (GLsizei stride, const GLvoid *ptr), glEdgeFlagPointer(stride, p))
POINTER_ENTRY(TexCoordPointer, (unsigned)(A_TEX0 + (ctx ? ctx->Array.ActiveTexture : 0)),
              (GLint size, GLenum type, GLsizei stride, const GLvoid *ptr), glTexCoordPointer(size, type, stride, p))
/* the EXT_vertex_array forms ignore their count (apiext.c forwards to the 1.1 entries) */
static void GLAPIENTRY bo_VertexPointerEXT(GLint size, GLenum type, GLsizei stride, GLsizei count, const GLvoid *ptr)
{ (void)count; bo_VertexPointer(size, type, stride, ptr); }
static void GLAPIENTRY bo_NormalPointerEXT(GLenum type, GLsizei stride, GLsizei count, const GLvoid *ptr)
{ (void)count; bo_NormalPointer(type, stride, ptr); }
static void GLAPIENTRY bo_ColorPointerEXT(GLint size, GLenum type, GLsizei stride, GLsizei count, const GLvoid *ptr)
{ (void)count; bo_ColorPointer(size, type, stride, ptr); }
static void GLAPIENTRY bo_IndexPointerEXT(GLenum type, GLsizei stride, GLsizei count, const GLvoid *ptr)
{ (void)count; bo_IndexPointer(type, stride, ptr); }
static void GLAPIENTRY bo_TexCoordPointerEXT(GLint size, GLenum type, GLsizei stride, GLsizei count, const GLvoid *ptr)
{ (void)count; bo_TexCoordPointer(size, type, stride, ptr); }
static void GLAPIENTRY bo_EdgeFlagPointerEXT(GLsizei stride, GLsizei count, const GLboolean *ptr)
{ (void)count; bo_EdgeFlagPointer(stride, ptr); }

/* glInterleavedArrays sets several arrays through the core's own gl*Pointer calls (varray.c): each array whose pointer
 * it changed is the bound buffer's, at the offset the core computed. */
static void GLAPIENTRY bo_InterleavedArrays(GLenum format, GLsizei stride, const GLvoid *ptr)
{
    GLcontext *ctx;
    struct cstate *c = current(&ctx);
    void *before[A_COUNT];
    unsigned i;
    const GLvoid *p = source(c, ptr);
    if (!c) { glInterleavedArrays(format, stride, ptr); return; }
    for (i = 0; i < A_COUNT; ++i) before[i] = mesa_array(ctx, i)->Ptr;
    glInterleavedArrays(format, stride, p);
    for (i = 0; i < A_COUNT; ++i) {
        void *now = mesa_array(ctx, i)->Ptr;
        if (now == before[i]) continue;
        record(ctx, c, i, now, c->array_buffer,
               c->array_buffer ? (size_t)((uintptr_t)now - (uintptr_t)c->array_buffer->data) : 0);
    }
}

/* ---- draws -------------------------------------------------------------------------------------------------- */
static void GLAPIENTRY bo_DrawArrays(GLenum mode, GLint first, GLsizei count)
{
    GLcontext *ctx;
    struct cstate *c = current(&ctx);
    if (c && first >= 0 && count > 0 && !prepare(ctx, c, (unsigned long long)first + (unsigned long long)count - 1u))
        return;
    glDrawArrays(mode, first, count);
}
static unsigned long long max_index(const GLvoid *indices, GLsizei count, unsigned type)
{
    unsigned long long m = 0;
    GLsizei i;
    for (i = 0; i < count; ++i) {
        unsigned long long v = type == GL_UNSIGNED_BYTE ? ((const GLubyte *)indices)[i] :
                               type == GL_UNSIGNED_SHORT ? ((const GLushort *)indices)[i] : ((const GLuint *)indices)[i];
        if (v > m) m = v;
    }
    return m;
}
/* The element indices: an offset into the bound ELEMENT_ARRAY_BUFFER (NULL: the draw is dropped, as
 * _mesa_validate_DrawElements does for indices past its end), or client memory; then the arrays. */
static int elements(GLcontext *ctx, struct cstate *c, GLsizei count, GLenum type, const GLvoid **indices)
{
    unsigned t = (unsigned)type;
    size_t bytes = type_size(t);
    if (count <= 0 || (t != GL_UNSIGNED_BYTE && t != GL_UNSIGNED_SHORT && t != GL_UNSIGNED_INT)) return 1;  /* the core's errors */
    if (c->element_buffer) {
        size_t offset = (size_t)(uintptr_t)*indices;
        struct bo *o = c->element_buffer;
        if (!o->data || offset > o->size || (size_t)count > (o->size - offset) / bytes) {
            ++stats.skipped_draws;
            return 0;
        }
        *indices = address(o, offset);
    }
    if (!any_buffer_array(ctx, c)) { resolve(ctx, c); return 1; }
    if (!*indices) return 1;            /* client indices at NULL: the application's own fault, as on any GL */
    return prepare(ctx, c, max_index(*indices, count, t));
}
static void GLAPIENTRY bo_DrawElements(GLenum mode, GLsizei count, GLenum type, const GLvoid *indices)
{
    GLcontext *ctx;
    struct cstate *c = current(&ctx);
    if (c && !elements(ctx, c, count, type, &indices)) return;
    glDrawElements(mode, count, type, indices);
}
static void GLAPIENTRY bo_DrawRangeElements(GLenum mode, GLuint start, GLuint end, GLsizei count, GLenum type,
                                            const GLvoid *indices)
{
    GLcontext *ctx;
    struct cstate *c = current(&ctx);
    /* the range is a promise the indices are not checked against (glDrawRangeElements calls glDrawElements): the
     * bounds check reads the indices themselves */
    if (c && end >= start && !elements(ctx, c, count, type, &indices)) return;
    glDrawRangeElements(mode, start, end, count, type, indices);
}
static void GLAPIENTRY bo_ArrayElement(GLint i)
{
    GLcontext *ctx;
    struct cstate *c = current(&ctx);
    if (c && i >= 0 && !prepare(ctx, c, (unsigned long long)i)) return;
    glArrayElement(i);
}
static void GLAPIENTRY bo_LockArraysEXT(GLint first, GLsizei count)
{
    GLcontext *ctx;
    struct cstate *c = current(&ctx);
    /* the lock reads the arrays it precomputes: a range past a store is not locked (the lock is only a hint) */
    if (c && first >= 0 && count > 0 && !prepare(ctx, c, (unsigned long long)first + (unsigned long long)count - 1u))
        return;
    glLockArraysEXT(first, count);
}

/* ---- the core's pixel entries: offsets into the bound PIXEL_UNPACK / PIXEL_PACK buffer ---------------------- */
/* The byte just past what the core's unpack or pack code touches for a width x height x depth image at offset 0, as
 * image.c gl_pixel_addr_in_image places rows and images (alignment, row length, image height, skips) and as the walkers
 * read them: each row from its first pixel, `width` pixels (unpack_bitmap: CEILING(width, 8) bytes of a bitmap row);
 * the first byte is *first. -1 for a format/type pair the core refuses itself (its error, nothing read); -2 for an
 * image larger than any store (4 GiB rows). Products are 64 bit; every division is 32 bit (the module links no
 * compiler 64-bit division helper). */
static long long image_end(const struct gl_pixelstore_attrib *p, GLsizei width, GLsizei height, GLsizei depth,
                           GLenum format, GLenum type, long long *first)
{
    long long ppr = p->RowLength > 0 ? p->RowLength : width, rpi = p->ImageHeight > 0 ? p->ImageHeight : height;
    unsigned align = p->Alignment > 0 && p->Alignment <= 8 ? (unsigned)p->Alignment : 1u;
    long long row_bytes, image_bytes, start, last;
    if (type == GL_BITMAP) {
        long long comps = gl_components_in_format(format), bits;
        if (comps < 0 || (format != GL_COLOR_INDEX && format != GL_STENCIL_INDEX)) return -1;
        bits = comps * ppr;
        if (bits < 0 || bits > 0x7fffffffLL) return -2;
        row_bytes = (long long)align * (((unsigned)bits + 8u * align - 1u) / (8u * align));
        image_bytes = row_bytes * rpi;
        start = (long long)p->SkipImages * image_bytes + (long long)p->SkipRows * row_bytes + p->SkipPixels / 8;
        last = start + (long long)(depth - 1) * image_bytes + (long long)(height - 1) * row_bytes + (width + 7) / 8;
    } else {
        long long bpp = gl_is_legal_format_and_type(format, type) ? gl_bytes_per_pixel(format, type) : -1;
        if (bpp <= 0) return -1;
        row_bytes = ppr * bpp;
        if (row_bytes < 0 || row_bytes > 0x7fffffffLL) return -2;
        if ((unsigned)row_bytes % align) row_bytes += align - (unsigned)row_bytes % align;
        image_bytes = row_bytes * rpi;
        start = (long long)p->SkipImages * image_bytes + (long long)p->SkipRows * row_bytes + (long long)p->SkipPixels * bpp;
        last = start + (long long)(depth - 1) * image_bytes + (long long)(height - 1) * row_bytes + (long long)width * bpp;
    }
    *first = start;
    return last;
}
/* *ptr becomes the address in the bound buffer (no buffer: unchanged); 0 with GL_INVALID_OPERATION raised when the
 * access leaves the store or the buffer is mapped (_mesa_validate_pbo_access and its callers). */
static int pixel_buffer(GLcontext *ctx, struct bo *o, const struct gl_pixelstore_attrib *p, GLsizei width,
                        GLsizei height, GLsizei depth, GLenum format, GLenum type, const GLvoid **ptr, const char *where)
{
    size_t offset;
    long long first = 0, end;
    if (!o) return 1;
    offset = (size_t)(uintptr_t)*ptr;
    if (o->mapped || offset > o->size) { gl_error(ctx, GL_INVALID_OPERATION, where); return 0; }
    if (width > 0 && height > 0 && depth > 0) {
        end = image_end(p, width, height, depth, format, type, &first);
        if (end == -2 || (end >= 0 && (!o->data || first < 0 || (unsigned long long)end > o->size - offset))) {
            gl_error(ctx, GL_INVALID_OPERATION, where);
            return 0;
        }
    }
    *ptr = address(o, offset);
    return 1;
}
#define UNPACK(where, w, h, d, format, type, ptr)                                                                  \
    GLcontext *ctx;                                                                                                \
    struct cstate *c = current(&ctx);                                                                              \
    const GLvoid *p = ptr;                                                                                         \
    if (c && !pixel_buffer(ctx, c->unpack_buffer, &ctx->Unpack, w, h, d, format, type, &p, where)) return
#define PACK(where, w, h, d, format, type, ptr)                                                                    \
    GLcontext *ctx;                                                                                                \
    struct cstate *c = current(&ctx);                                                                              \
    const GLvoid *p = ptr;                                                                                         \
    if (c && !pixel_buffer(ctx, c->pack_buffer, &ctx->Pack, w, h, d, format, type, &p, where)) return
static void GLAPIENTRY bo_TexImage1D(GLenum target, GLint level, GLint internal, GLsizei width, GLint border,
                                     GLenum format, GLenum type, const GLvoid *pixels)
{
    UNPACK("glTexImage1D(invalid PBO access)", width, 1, 1, format, type, pixels);
    glTexImage1D(target, level, internal, width, border, format, type, p);
}
static void GLAPIENTRY bo_TexImage2D(GLenum target, GLint level, GLint internal, GLsizei width, GLsizei height,
                                     GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
    UNPACK("glTexImage2D(invalid PBO access)", width, height, 1, format, type, pixels);
    glTexImage2D(target, level, internal, width, height, border, format, type, p);
}
static void GLAPIENTRY bo_TexImage3D(GLenum target, GLint level, GLint internal, GLsizei width, GLsizei height,
                                     GLsizei depth, GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
    UNPACK("glTexImage3D(invalid PBO access)", width, height, depth, format, type, pixels);
    glTexImage3D(target, level, internal, width, height, depth, border, format, type, p);
}
static void GLAPIENTRY bo_TexImage3DEXT(GLenum target, GLint level, GLenum internal, GLsizei width, GLsizei height,
                                        GLsizei depth, GLint border, GLenum format, GLenum type, const GLvoid *pixels)
{
    UNPACK("glTexImage3DEXT(invalid PBO access)", width, height, depth, format, type, pixels);
    glTexImage3DEXT(target, level, internal, width, height, depth, border, format, type, p);
}
static void GLAPIENTRY bo_TexSubImage1D(GLenum target, GLint level, GLint x, GLsizei width, GLenum format, GLenum type,
                                        const GLvoid *pixels)
{
    UNPACK("glTexSubImage1D(invalid PBO access)", width, 1, 1, format, type, pixels);
    glTexSubImage1D(target, level, x, width, format, type, p);
}
static void GLAPIENTRY bo_TexSubImage2D(GLenum target, GLint level, GLint x, GLint y, GLsizei width, GLsizei height,
                                        GLenum format, GLenum type, const GLvoid *pixels)
{
    UNPACK("glTexSubImage2D(invalid PBO access)", width, height, 1, format, type, pixels);
    glTexSubImage2D(target, level, x, y, width, height, format, type, p);
}
static void GLAPIENTRY bo_TexSubImage3D(GLenum target, GLint level, GLint x, GLint y, GLint z, GLsizei width,
                                        GLsizei height, GLsizei depth, GLenum format, GLenum type, const GLvoid *pixels)
{
    UNPACK("glTexSubImage3D(invalid PBO access)", width, height, depth, format, type, pixels);
    glTexSubImage3D(target, level, x, y, z, width, height, depth, format, type, p);
}
static void GLAPIENTRY bo_TexSubImage3DEXT(GLenum target, GLint level, GLint x, GLint y, GLint z, GLsizei width,
                                           GLsizei height, GLsizei depth, GLenum format, GLenum type, const GLvoid *pixels)
{
    UNPACK("glTexSubImage3DEXT(invalid PBO access)", width, height, depth, format, type, pixels);
    glTexSubImage3DEXT(target, level, x, y, z, width, height, depth, format, type, p);
}
static void GLAPIENTRY bo_DrawPixels(GLsizei width, GLsizei height, GLenum format, GLenum type, const GLvoid *pixels)
{
    UNPACK("glDrawPixels(invalid PBO access)", width, height, 1, format, type, pixels);
    glDrawPixels(width, height, format, type, p);
}
static void GLAPIENTRY bo_Bitmap(GLsizei width, GLsizei height, GLfloat xorig, GLfloat yorig, GLfloat xmove,
                                 GLfloat ymove, const GLubyte *bitmap)
{
    UNPACK("glBitmap(invalid PBO access)", width, height, 1, GL_COLOR_INDEX, GL_BITMAP, bitmap);
    glBitmap(width, height, xorig, yorig, xmove, ymove, (const GLubyte *)p);
}
static void GLAPIENTRY bo_PolygonStipple(const GLubyte *mask)
{
    UNPACK("glPolygonStipple(invalid PBO access)", 32, 32, 1, GL_COLOR_INDEX, GL_BITMAP, mask);
    glPolygonStipple((const GLubyte *)p);
}
static void GLAPIENTRY bo_ColorTableEXT(GLenum target, GLenum internal, GLsizei width, GLenum format, GLenum type,
                                        const GLvoid *table)
{
    UNPACK("glColorTableEXT(invalid PBO access)", width, 1, 1, format, type, table);
    glColorTableEXT(target, internal, width, format, type, p);
}
static void GLAPIENTRY bo_ColorSubTableEXT(GLenum target, GLsizei start, GLsizei count, GLenum format, GLenum type,
                                           const GLvoid *data)
{
    UNPACK("glColorSubTableEXT(invalid PBO access)", count, 1, 1, format, type, data);
    glColorSubTableEXT(target, start, count, format, type, p);
}
static void GLAPIENTRY bo_ReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type,
                                     GLvoid *pixels)
{
    PACK("glReadPixels(invalid PBO access)", width, height, 1, format, type, pixels);
    glReadPixels(x, y, width, height, format, type, (GLvoid *)p);
}
static void GLAPIENTRY bo_GetPolygonStipple(GLubyte *mask)
{
    PACK("glGetPolygonStipple(invalid PBO access)", 32, 32, 1, GL_COLOR_INDEX, GL_BITMAP, mask);
    glGetPolygonStipple((GLubyte *)p);
}
/* The image glGetTexImage writes is the level's (glGetTexLevelParameteriv); glGetColorTableEXT writes the table's width. */
static void GLAPIENTRY bo_GetTexImage(GLenum target, GLint level, GLenum format, GLenum type, GLvoid *pixels)
{
    GLint w = 0, h = 1, d = 1;
    GLcontext *ctx;
    struct cstate *c = current(&ctx);
    const GLvoid *p = pixels;
    if (c && c->pack_buffer) {
        glGetTexLevelParameteriv(target, level, (GLenum)BO_TEXTURE_WIDTH, &w);
        if ((unsigned)target != BO_TEXTURE_1D) glGetTexLevelParameteriv(target, level, (GLenum)BO_TEXTURE_HEIGHT, &h);
        if ((unsigned)target == GL_TEXTURE_3D) glGetTexLevelParameteriv(target, level, (GLenum)BO_TEXTURE_DEPTH, &d);
        if (!pixel_buffer(ctx, c->pack_buffer, &ctx->Pack, w, h, d, format, type, &p, "glGetTexImage(invalid PBO access)"))
            return;
    }
    glGetTexImage(target, level, format, type, (GLvoid *)p);
}
static void GLAPIENTRY bo_GetColorTableEXT(GLenum target, GLenum format, GLenum type, GLvoid *table)
{
    GLint w = 0;
    GLcontext *ctx;
    struct cstate *c = current(&ctx);
    const GLvoid *p = table;
    if (c && c->pack_buffer) {
        glGetColorTableParameterivEXT(target, (GLenum)BO_COLOR_TABLE_WIDTH, &w);
        if (!pixel_buffer(ctx, c->pack_buffer, &ctx->Pack, w, 1, 1, format, type, &p,
                          "glGetColorTableEXT(invalid PBO access)"))
            return;
    }
    glGetColorTableEXT(target, format, type, (GLvoid *)p);
}

/* ---- queries and the client attribute stack ----------------------------------------------------------------- */
static int pointer_array(GLcontext *ctx, unsigned pname, unsigned *which)
{
    switch (pname) {
    case BO_VERTEX_ARRAY_POINTER: *which = A_VERTEX; return 1;
    case BO_NORMAL_ARRAY_POINTER: *which = A_NORMAL; return 1;
    case BO_COLOR_ARRAY_POINTER: *which = A_COLOR; return 1;
    case BO_INDEX_ARRAY_POINTER: *which = A_INDEX; return 1;
    case BO_EDGE_FLAG_ARRAY_POINTER: *which = A_EDGE; return 1;
    case BO_TEXTURE_COORD_ARRAY_POINTER: *which = (unsigned)(A_TEX0 + ctx->Array.ActiveTexture); return 1;
    default: return 0;
    }
}
static void GLAPIENTRY bo_GetPointerv(GLenum pname, GLvoid **params)
{
    GLcontext *ctx;
    struct cstate *c = current(&ctx);
    unsigned which;
    if (c && params && pointer_array(ctx, (unsigned)pname, &which) && c->a[which].obj) {
        *params = (GLvoid *)(uintptr_t)c->a[which].offset;   /* the offset the application gave */
        return;
    }
    glGetPointerv(pname, params);
}
static GLuint name_of(const struct bo *o) { return o ? o->name : 0; }
/* 1 and the value when `pname` is one of this extension's bindings. */
static int binding_value(GLcontext *ctx, const struct cstate *c, unsigned pname, GLint *value)
{
    switch (pname) {
    case BO_ARRAY_BUFFER_BINDING: *value = (GLint)name_of(c->array_buffer); return 1;
    case BO_ELEMENT_ARRAY_BUFFER_BINDING: *value = (GLint)name_of(c->element_buffer); return 1;
    case BO_VERTEX_ARRAY_BUFFER_BINDING: *value = (GLint)name_of(c->a[A_VERTEX].obj); return 1;
    case BO_NORMAL_ARRAY_BUFFER_BINDING: *value = (GLint)name_of(c->a[A_NORMAL].obj); return 1;
    case BO_COLOR_ARRAY_BUFFER_BINDING: *value = (GLint)name_of(c->a[A_COLOR].obj); return 1;
    case BO_INDEX_ARRAY_BUFFER_BINDING: *value = (GLint)name_of(c->a[A_INDEX].obj); return 1;
    case BO_EDGE_FLAG_ARRAY_BUFFER_BINDING: *value = (GLint)name_of(c->a[A_EDGE].obj); return 1;
    case BO_PIXEL_PACK_BUFFER_BINDING: *value = (GLint)name_of(c->pack_buffer); return 1;
    case BO_PIXEL_UNPACK_BUFFER_BINDING: *value = (GLint)name_of(c->unpack_buffer); return 1;
    case BO_TEXTURE_COORD_ARRAY_BUFFER_BINDING:
        *value = (GLint)name_of(c->a[A_TEX0 + ctx->Array.ActiveTexture].obj);
        return 1;
    default: return 0;
    }
}
static void GLAPIENTRY bo_GetIntegerv(GLenum pname, GLint *params)
{
    GLcontext *ctx;
    struct cstate *c = current(&ctx);
    GLint v;
    if (c && params && binding_value(ctx, c, (unsigned)pname, &v)) { *params = v; return; }
    glGetIntegerv(pname, params);
}
static void GLAPIENTRY bo_GetBooleanv(GLenum pname, GLboolean *params)
{
    GLcontext *ctx;
    struct cstate *c = current(&ctx);
    GLint v;
    if (c && params && binding_value(ctx, c, (unsigned)pname, &v)) { *params = v ? GL_TRUE : GL_FALSE; return; }
    glGetBooleanv(pname, params);
}
static void GLAPIENTRY bo_GetFloatv(GLenum pname, GLfloat *params)
{
    GLcontext *ctx;
    struct cstate *c = current(&ctx);
    GLint v;
    if (c && params && binding_value(ctx, c, (unsigned)pname, &v)) { *params = (GLfloat)v; return; }
    glGetFloatv(pname, params);
}
static void GLAPIENTRY bo_GetDoublev(GLenum pname, GLdouble *params)
{
    GLcontext *ctx;
    struct cstate *c = current(&ctx);
    GLint v;
    if (c && params && binding_value(ctx, c, (unsigned)pname, &v)) { *params = (GLdouble)v; return; }
    glGetDoublev(pname, params);
}
/* GL 1.5 table 6.8: the buffer bindings of the vertex arrays and ARRAY_BUFFER/ELEMENT_ARRAY_BUFFER_BINDING belong to
 * the client vertex-array attribute group. The core saves ctx->Array itself; the references are saved here, in the
 * slot of the core's stack entry (no entry is pushed or popped when the core refuses the call). */
static void drop_saved(struct saved *s)
{
    unsigned i;
    for (i = 0; i < A_COUNT; ++i) set_ref(&s->a[i].obj, NULL);
    set_ref(&s->array_buffer, NULL);
    set_ref(&s->element_buffer, NULL);
    set_ref(&s->pack_buffer, NULL);
    set_ref(&s->unpack_buffer, NULL);
    s->arrays = s->pixels = 0;
}
static void GLAPIENTRY bo_PushClientAttrib(GLbitfield mask)
{
    GLcontext *ctx;
    struct cstate *c = current(&ctx);
    GLuint depth = ctx ? ctx->ClientAttribStackDepth : 0;
    unsigned i;
    glPushClientAttrib(mask);
    if (!c || ctx->ClientAttribStackDepth != depth + 1u || depth >= MAX_CLIENT_ATTRIB_STACK_DEPTH) return;
    drop_saved(&c->stack[depth]);
    if (mask & BO_CLIENT_PIXEL_STORE_BIT) {   /* GL 2.1 table 6.37: the pixel buffer bindings are pixel-store state */
        c->stack[depth].pixels = 1;
        c->stack[depth].pack_buffer = ref(c->pack_buffer);
        c->stack[depth].unpack_buffer = ref(c->unpack_buffer);
    }
    if (!(mask & BO_CLIENT_VERTEX_ARRAY_BIT)) return;
    c->stack[depth].arrays = 1;
    for (i = 0; i < A_COUNT; ++i) {
        c->stack[depth].a[i] = c->a[i];
        c->stack[depth].a[i].obj = ref(c->a[i].obj);
    }
    c->stack[depth].array_buffer = ref(c->array_buffer);
    c->stack[depth].element_buffer = ref(c->element_buffer);
}
static void GLAPIENTRY bo_PopClientAttrib(void)
{
    GLcontext *ctx;
    struct cstate *c = current(&ctx);
    GLuint depth = ctx ? ctx->ClientAttribStackDepth : 0;
    struct saved *s;
    unsigned i;
    glPopClientAttrib();
    if (!c || !depth || ctx->ClientAttribStackDepth != depth - 1u || depth > MAX_CLIENT_ATTRIB_STACK_DEPTH) return;
    s = &c->stack[depth - 1u];
    if (s->pixels) {
        unref(c->pack_buffer);
        c->pack_buffer = s->pack_buffer;
        unref(c->unpack_buffer);
        c->unpack_buffer = s->unpack_buffer;
        s->pack_buffer = s->unpack_buffer = NULL;
        s->pixels = 0;
    }
    if (!s->arrays) return;
    /* the core restored the pointers it saved (resolved against the store of that time): the references move back,
     * and a store that moved since is resolved again before the next draw */
    for (i = 0; i < A_COUNT; ++i) {
        unref(c->a[i].obj);
        c->a[i] = s->a[i];
        s->a[i].obj = NULL;
    }
    unref(c->array_buffer);
    c->array_buffer = s->array_buffer;
    unref(c->element_buffer);
    c->element_buffer = s->element_buffer;
    s->array_buffer = s->element_buffer = NULL;
    s->arrays = 0;
}

/* ---- contexts ----------------------------------------------------------------------------------------------- */
int ciuki_bufobj_context_create(void *gl)
{
    GLcontext *ctx = gl;
    struct space *s;
    struct cstate *c;
    if (!ctx || state_of(ctx)) return -22;
    for (s = spaces; s; s = s->next)
        if (s->shared == (void *)ctx->Shared) break;
    c = calloc(1, sizeof(*c));
    if (!c) return -12;
    if (!s) {
        s = calloc(1, sizeof(*s));
        if (!s) { free(c); return -12; }
        s->shared = ctx->Shared;
        s->next_name = 1;
        s->next = spaces;
        spaces = s;
        ++stats.spaces;
    }
    ++s->contexts;
    c->ctx = ctx;
    c->space = s;
    c->next = states;
    states = c;
    ++stats.contexts;
    /* the names in Mesa 7.11.2's extension table (extensions.c), all on for a driver without hardware buffer objects
     * (_mesa_enable_sw_extensions); the pixel buffer objects since round 28 (see the header) */
    (void)gl_extensions_add(ctx, DEFAULT_ON, "GL_ARB_vertex_buffer_object", 0);
    (void)gl_extensions_add(ctx, DEFAULT_ON, "GL_ARB_pixel_buffer_object", 0);
    (void)gl_extensions_add(ctx, DEFAULT_ON, "GL_EXT_pixel_buffer_object", 0);
    return 0;
}
void ciuki_bufobj_context_destroy(void *gl)
{
    struct cstate **link, *c;
    unsigned i;
    for (link = &states; *link && (*link)->ctx != (GLcontext *)gl; link = &(*link)->next) {}
    if (!(c = *link)) return;
    *link = c->next;
    for (i = 0; i < MAX_CLIENT_ATTRIB_STACK_DEPTH; ++i) drop_saved(&c->stack[i]);
    for (i = 0; i < A_COUNT; ++i) set_ref(&c->a[i].obj, NULL);
    set_ref(&c->array_buffer, NULL);
    set_ref(&c->element_buffer, NULL);
    set_ref(&c->pack_buffer, NULL);
    set_ref(&c->unpack_buffer, NULL);
    if (!--c->space->contexts) {
        struct space **sl;
        for (i = 0; i < BO_HASH; ++i)
            while (c->space->hash[i]) unname(c->space, c->space->hash[i]);
        for (sl = &spaces; *sl != c->space; sl = &(*sl)->next) {}
        *sl = c->space->next;
        free(c->space);
        --stats.spaces;
    }
    free(c);
    --stats.contexts;
}

/* Sorted by name (strcmp): looked up by bisection on every cm_get_proc. */
static const struct { const char *name; void *entry; } procs[] = {
    {"glArrayElement", (void *)bo_ArrayElement},
    {"glArrayElementEXT", (void *)bo_ArrayElement},
    {"glBindBuffer", (void *)bo_BindBuffer},
    {"glBindBufferARB", (void *)bo_BindBuffer},
    {"glBitmap", (void *)bo_Bitmap},
    {"glBufferData", (void *)bo_BufferData},
    {"glBufferDataARB", (void *)bo_BufferData},
    {"glBufferSubData", (void *)bo_BufferSubData},
    {"glBufferSubDataARB", (void *)bo_BufferSubData},
    {"glColorPointer", (void *)bo_ColorPointer},
    {"glColorPointerEXT", (void *)bo_ColorPointerEXT},
    {"glColorSubTableEXT", (void *)bo_ColorSubTableEXT},
    {"glColorTable", (void *)bo_ColorTableEXT},
    {"glColorTableEXT", (void *)bo_ColorTableEXT},
    {"glDeleteBuffers", (void *)bo_DeleteBuffers},
    {"glDeleteBuffersARB", (void *)bo_DeleteBuffers},
    {"glDrawArrays", (void *)bo_DrawArrays},
    {"glDrawArraysEXT", (void *)bo_DrawArrays},
    {"glDrawElements", (void *)bo_DrawElements},
    {"glDrawPixels", (void *)bo_DrawPixels},
    {"glDrawRangeElements", (void *)bo_DrawRangeElements},
    {"glEdgeFlagPointer", (void *)bo_EdgeFlagPointer},
    {"glEdgeFlagPointerEXT", (void *)bo_EdgeFlagPointerEXT},
    {"glGenBuffers", (void *)bo_GenBuffers},
    {"glGenBuffersARB", (void *)bo_GenBuffers},
    {"glGetBooleanv", (void *)bo_GetBooleanv},
    {"glGetBufferParameteriv", (void *)bo_GetBufferParameteriv},
    {"glGetBufferParameterivARB", (void *)bo_GetBufferParameteriv},
    {"glGetBufferPointerv", (void *)bo_GetBufferPointerv},
    {"glGetBufferPointervARB", (void *)bo_GetBufferPointerv},
    {"glGetBufferSubData", (void *)bo_GetBufferSubData},
    {"glGetBufferSubDataARB", (void *)bo_GetBufferSubData},
    {"glGetColorTable", (void *)bo_GetColorTableEXT},
    {"glGetColorTableEXT", (void *)bo_GetColorTableEXT},
    {"glGetDoublev", (void *)bo_GetDoublev},
    {"glGetFloatv", (void *)bo_GetFloatv},
    {"glGetIntegerv", (void *)bo_GetIntegerv},
    {"glGetPointerv", (void *)bo_GetPointerv},
    {"glGetPointervEXT", (void *)bo_GetPointerv},
    {"glGetPolygonStipple", (void *)bo_GetPolygonStipple},
    {"glGetTexImage", (void *)bo_GetTexImage},
    {"glIndexPointer", (void *)bo_IndexPointer},
    {"glIndexPointerEXT", (void *)bo_IndexPointerEXT},
    {"glInterleavedArrays", (void *)bo_InterleavedArrays},
    {"glIsBuffer", (void *)bo_IsBuffer},
    {"glIsBufferARB", (void *)bo_IsBuffer},
    {"glLockArraysEXT", (void *)bo_LockArraysEXT},
    {"glMapBuffer", (void *)bo_MapBuffer},
    {"glMapBufferARB", (void *)bo_MapBuffer},
    {"glNormalPointer", (void *)bo_NormalPointer},
    {"glNormalPointerEXT", (void *)bo_NormalPointerEXT},
    {"glPolygonStipple", (void *)bo_PolygonStipple},
    {"glPopClientAttrib", (void *)bo_PopClientAttrib},
    {"glPushClientAttrib", (void *)bo_PushClientAttrib},
    {"glReadPixels", (void *)bo_ReadPixels},
    {"glTexCoordPointer", (void *)bo_TexCoordPointer},
    {"glTexCoordPointerEXT", (void *)bo_TexCoordPointerEXT},
    {"glTexImage1D", (void *)bo_TexImage1D},
    {"glTexImage2D", (void *)bo_TexImage2D},
    {"glTexImage3D", (void *)bo_TexImage3D},
    {"glTexImage3DEXT", (void *)bo_TexImage3DEXT},
    {"glTexSubImage1D", (void *)bo_TexSubImage1D},
    {"glTexSubImage2D", (void *)bo_TexSubImage2D},
    {"glTexSubImage3D", (void *)bo_TexSubImage3D},
    {"glTexSubImage3DEXT", (void *)bo_TexSubImage3DEXT},
    {"glUnmapBuffer", (void *)bo_UnmapBuffer},
    {"glUnmapBufferARB", (void *)bo_UnmapBuffer},
    {"glVertexPointer", (void *)bo_VertexPointer},
    {"glVertexPointerEXT", (void *)bo_VertexPointerEXT},
};
void *ciuki_bufobj_proc(const char *name)
{
    unsigned low = 0, high = sizeof(procs) / sizeof(procs[0]);
    if (!name) return NULL;
    while (low < high) {
        unsigned mid = low + (high - low) / 2u;
        int order = strcmp(name, procs[mid].name);
        if (!order) return procs[mid].entry;
        if (order < 0) high = mid; else low = mid + 1u;
    }
    return NULL;
}
void ciuki_bufobj_stats(struct ciuki_bufobj_stats *out)
{
    if (out) *out = stats;
}
