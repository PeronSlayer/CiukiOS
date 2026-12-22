/* SPDX-License-Identifier: MIT
 * fx-i915 round 4 (gen3, client half): the Mesa 21.3.9 Gallium i915 driver,
 * its DRM winsys and libdrm 2.4.110 libdrm_intel inside the CiukiOS Gallium
 * module, driven only through the private cm_* boundary with
 * display.driver = CG_FAMILY_I915 (sdk/gallium/i915.c).
 *
 * Every request the module sends to the kernel arrives at the recorder
 * below (cm_display.ioctl), which checks it and forwards it through the
 * one-function seam of gallium_i915_kernel.h; the kernel behind the seam is
 * the recording stub of gallium_i915_stub.c in this round and the real i915
 * port with a gen3 GPU model in the end-to-end test.
 *
 * What it proves (host, any kernel behind the seam):
 *  - cm_create gives an OpenGL context on 915G, 915GM, 945G, 945GM and
 *    (round 5) 945GME whose renderer is the i915 driver's (no softpipe), and
 *    refuses the chips outside the driver's table or the lane (E7221, G33, a
 *    gen2 chip) before any object exists;
 *  - a scene (clear, one flat triangle, one textured quad, glReadPixels,
 *    swap) raises no GL error;
 *  - the kernel sees only the requests of the list in gallium_i915_kernel.h,
 *    each with the number and argument size of Linux v6.1.100
 *    include/uapi/drm/i915_drm.h; no name ever leaves the client; round 8:
 *    buffer objects are mapped as on Linux (the winsys'
 *    drm_intel_gem_bo_map_gtt: GEM_MMAP_GTT, CG_DRM_IOCTL_MAP of its
 *    offset, SET_DOMAIN; CG_DRM_IOCTL_UNMAP at the last unmap), batches
 *    still go with GEM_PWRITE (drm_intel_bo_subdata); round 7's
 *    CG_DRM_IOCTL_GTT_COPY and the client's shadows are gone;
 *  - round 7: the driver tiles as upstream does by default (X tiles from
 *    the kernel's SET_TILING, tiled surfaces in the batches);
 *  - every EXECBUFFER2 batch, read back from the kernel object, decodes
 *    with libdrm 2.4.110's own drm_intel_decode (the test links the
 *    recipe's objects of intel_decode.c and intel_chipset.c) without an
 *    unknown opcode or a bad length, and the scene contains the gen3 3D
 *    commands 3DSTATE_LOAD_STATE_IMMEDIATE_1, 3DSTATE_PIXEL_SHADER_PROGRAM
 *    and 3DPRIMITIVE;
 *  - a swap is one CG_DRM_IOCTL_PRESENT naming the colour object of the
 *    frame (a GTT map of it shows the frame), or, on a kernel without that
 *    request, a copy of the frame into the display plane;
 *  - no GEM handle, descriptor or allocation is left after cm_destroy;
 *  - fx-chromeh6 part 7 (review r2 finding 2): a point sprite with
 *    GL_COORD_REPLACE gets its generated texture coordinates from draw's
 *    scan of the NIR fragment shader (sdk/gallium/patches/0009): the
 *    vertices the batch names carry 0 and 1 at the corners (both tiers)
 *    and, with a rendering kernel, the 4x4 pixels show 16 texels.
 * With a rendering kernel (seam renders = 1) it also checks the pixels.
 * With the stub nothing is rendered: pixel values are not evidence.
 *
 * fx-drmrender: a capability (read_only) screen is created on a render
 * client (Linux v6.1.100 render nodes); the recorder then refuses, before
 * the seam, every request drm_ioctl_permit refuses a render-node file
 * (tests/host/drm_render_allow.h: drm_ioctl.c drm_ioctls[] and the i915
 * table of linux-6.1 i915_driver.c) and counts it. */
#define GL_GLEXT_PROTOTYPES 1
#include "GL/gl.h"
#include "GL/glext.h"
#include "i915_drm.h" /* Linux v6.1.100 UAPI (the python test sets the include path) */
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include "gallium_i915_kernel.h"
#include "drm_render_allow.h"
#undef NDEBUG
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* libdrm 2.4.110 intel/intel_bufmgr.h:269-279. */
struct drm_intel_decode;
struct drm_intel_decode *drm_intel_decode_context_alloc(uint32_t devid);
void drm_intel_decode_context_free(struct drm_intel_decode *ctx);
void drm_intel_decode_set_batch_pointer(struct drm_intel_decode *ctx, void *data, uint32_t hw_offset, int count);
void drm_intel_decode_set_output_file(struct drm_intel_decode *ctx, FILE *out);
void drm_intel_decode(struct drm_intel_decode *ctx);

#define IOC_SIZE(request) (((request) >> 16) & 0x3fffu)
#define WIDTH 256u /* >= 240: window colour buffers take i9x5_display_target_layout (i915_resource_texture.c:226-253) */
#define HEIGHT 128u

struct recorder {
    struct gallium_i915_kernel kernel;
    uint32_t pci;
    unsigned version, getparam, aperture, create, close, pwrite, pread, set_domain, sw_finish, busy, wait, madvise,
        throttle, set_tiling, get_tiling, exec, present, mmap_gtt, map, unmap;
    unsigned forbidden, unknown, bad_size, tiled_request, failed;
    uint64_t pwrite_bytes, pread_bytes, exec_bytes, map_bytes;
    /* What the decoded batches contained. */
    unsigned bad_decode, load_state_immediate_1, pixel_shader_program, primitive, map_state, sampler_state, blit,
        tiled_state, buffer_info;
    struct cg_drm_present last_present;
    int present_result;
    FILE *text, *raw; /* optional dumps (GALLIUM_I915_DUMP, GALLIUM_I915_RAW) */
    /* fx-drmrender: a render client's file; the permission's refusals. */
    int render;
    unsigned render_refused;
    unsigned last_refused;
    /* fx-chromeh6 part 7 (review r2 finding 2), the sprite scene: with
     * vertex_watch set, the inline primitives' vertices as the batch
     * carries them (watch_vertices: X, Y, Z, W, T0.XYZW) and the S2/S4
     * last loaded. */
    int vertex_watch;
    unsigned watched_prims, watched_indirect, watched_overflow, watched_vertices;
    uint32_t watched_s2, watched_s4;
    float vertex[16][8];
    unsigned vertex_mask[16];
};

static unsigned count_of(const char *text, const char *needle) {
    unsigned n = 0;
    for (const char *p = strstr(text, needle); p; p = strstr(p + 1, needle))
        n++;
    return n;
}

/* fx-chromeh6 part 7 (the sprite scene): the vertices of each inline
 * 3DPRIMITIVE of a batch, as libdrm 2.4.110's decoder lays them out from the
 * S2/S4 in force (intel_decode.c decode_3d_primitive, VERTEX_OUT: "Vn.X",
 * "Vn.Y", "Vn.Z", "Vn.W", "Vn.T0.X" ...), each value the dword itself
 * (instr_out prints "0x%08x: %s 0x%08x: ", the batch offset, HEAD/TAIL or
 * blank, the dword). The i915 driver emits draw's primitives inline
 * (i915_context.c:218-222: the render stage unless I915_DEBUG=vbuf); an
 * indirect primitive while watching is counted and fails the scene. */
static void watch_vertices(struct recorder *r, const char *text) {
    static const char *const names[8] = {"X", "Y", "Z", "W", "T0.X", "T0.Y", "T0.Z", "T0.W"};
    int base = -1; /* the slot of vertex 0 of the current inline primitive */
    for (const char *line = text; line && *line;) {
        const char *end = strchr(line, '\n');
        const size_t len = end ? (size_t)(end - line) : strlen(line);
        if (len > 29 && line[0] == '0' && line[1] == 'x') {
            const uint32_t data = (uint32_t)strtoul(line + 17, NULL, 16);
            char body[160], attr[16];
            unsigned n;
            snprintf(body, sizeof(body), "%.*s", (int)(len - 29), line + 29);
            /* LOAD_STATE_IMMEDIATE_1's "   S2: " and "   S4: " (not the
             * samplers' "SS4: " or the maps' "TM0S2: ") */
            if (!strncmp(body, "   S2: texcoord formats:", 24))
                r->watched_s2 = data;
            else if (!strncmp(body, "   S4: ", 7))
                r->watched_s4 = data;
            else if (strstr(body, "3DPRIMITIVE inline")) {
                r->watched_prims++;
                base = (int)r->watched_vertices;
            } else if (strstr(body, "3DPRIMITIVE")) {
                r->watched_indirect++;
                base = -1;
            } else if (base >= 0 && sscanf(body, " V%u.%15[^ =] =", &n, attr) == 2) {
                const unsigned slot = (unsigned)base + n;
                if (slot >= 16) {
                    r->watched_overflow++;
                } else {
                    for (unsigned k = 0; k < 8; k++)
                        if (!strcmp(attr, names[k])) {
                            memcpy(&r->vertex[slot][k], &data, 4);
                            r->vertex_mask[slot] |= 1u << k;
                        }
                    if (slot + 1 > r->watched_vertices)
                        r->watched_vertices = slot + 1;
                }
            } else {
                base = -1;
            }
        }
        line = end ? end + 1 : NULL;
    }
}

/* The batch object's contents as the kernel holds them, decoded. */
static void decode_batch(struct recorder *r, const struct drm_i915_gem_execbuffer2 *eb) {
    const struct drm_i915_gem_exec_object2 *objects = (void *)(uintptr_t)eb->buffers_ptr;
    assert(eb->buffer_count && objects && eb->batch_len && !(eb->batch_len & 3));
    uint32_t *words = calloc(1, eb->batch_len);
    assert(words);
    /* libdrm 2.4.110 lists the batch last (intel_bufmgr_gem.c do_exec2:
     * drm_intel_add_validate_buffer2 of the batch after its relocation tree). */
    struct drm_i915_gem_pread pr = {.handle = objects[eb->buffer_count - 1].handle,
                                    .offset = eb->batch_start_offset,
                                    .size = eb->batch_len,
                                    .data_ptr = (uint64_t)(uintptr_t)words};
    int e = r->kernel.ioctl(r->kernel.ctx, DRM_IOCTL_I915_GEM_PREAD, &pr);
    assert(!e);
    char *text = NULL;
    size_t bytes = 0;
    FILE *out = open_memstream(&text, &bytes);
    assert(out);
    struct drm_intel_decode *ctx = drm_intel_decode_context_alloc(r->pci);
    assert(ctx);
    drm_intel_decode_set_batch_pointer(ctx, words, 0, (int)(eb->batch_len / 4));
    drm_intel_decode_set_output_file(ctx, out);
    drm_intel_decode(ctx);
    drm_intel_decode_context_free(ctx);
    fclose(out);
    assert(text && bytes);
    /* intel_decode.c: "MI UNKNOWN", "2D UNKNOWN", "3D UNKNOWN: ...",
     * "Bad count in ...", "Bad length (...)". */
    unsigned bad = count_of(text, "UNKNOWN") + count_of(text, "Bad count") + count_of(text, "Bad length");
    if (bad)
        fprintf(stderr, "batch %u does not decode:\n%s\n", r->exec, text);
    r->bad_decode += bad;
    r->load_state_immediate_1 += count_of(text, "3DSTATE_LOAD_STATE_IMMEDIATE_1");
    r->pixel_shader_program += count_of(text, "3DSTATE_PIXEL_SHADER_PROGRAM");
    r->primitive += count_of(text, "3DPRIMITIVE");
    r->map_state += count_of(text, "3DSTATE_MAP_STATE");
    r->sampler_state += count_of(text, "3DSTATE_SAMPLER_STATE");
    r->blit += count_of(text, "XY_SRC_COPY_BLT") + count_of(text, "XY_COLOR_BLT");
    r->buffer_info += count_of(text, "3DSTATE_BUFFER_INFO");
    /* decode_3d_1d 0x8e: "%s, tiling = %s, pitch=%d"; MAP_STATE MS3:
     * ", tiled" / ", tile walk" (intel_decode.c). */
    r->tiled_state += count_of(text, "tiling = X") + count_of(text, "tiling = Y") +
                      count_of(text, "tiling = fenced") + count_of(text, "tiled");
    if (r->vertex_watch)
        watch_vertices(r, text);
    if (r->text)
        fprintf(r->text, "==== batch %u: %u bytes, %u objects\n%s", r->exec, eb->batch_len, eb->buffer_count, text);
    if (r->raw) {
        uint32_t header[2] = {0x33393169u /* "i193" */, eb->batch_len};
        fwrite(header, sizeof(header), 1, r->raw);
        fwrite(words, eb->batch_len, 1, r->raw);
    }
    free(text);
    free(words);
}

static int channel(void *opaque, unsigned request, void *arg, size_t bytes) {
    struct recorder *r = opaque;
    if (bytes != IOC_SIZE(request) || (bytes && !arg))
        r->bad_size++;
    if (r->render) {   /* fx-drmrender: drm_ioctl + drm_ioctl_permit for a render-node file */
        int permit = dra_render_permit(&dra_i915_table, request);
        if (permit) {
            fprintf(stderr, "request 0x%08x refused to the render client (%d)\n", request, permit);
            r->render_refused++;
            r->last_refused = request;
            return permit;
        }
    }
    /* Each case names the request as Linux v6.1.100 defines it: the number
     * the client sent carries libdrm 2.4.110's (or Mesa's drm-uapi) argument
     * size, so a match is a match of the record's size too. */
    switch (request) {
    case DRM_IOCTL_VERSION:
        r->version++;
        break;
    case DRM_IOCTL_I915_GETPARAM:
        r->getparam++;
        break;
    case DRM_IOCTL_I915_GEM_GET_APERTURE:
        r->aperture++;
        break;
    case DRM_IOCTL_I915_GEM_CREATE:
        r->create++;
        break;
    case DRM_IOCTL_GEM_CLOSE:
        r->close++;
        break;
    case DRM_IOCTL_I915_GEM_PWRITE:
        r->pwrite++;
        r->pwrite_bytes += ((struct drm_i915_gem_pwrite *)arg)->size;
        break;
    case DRM_IOCTL_I915_GEM_PREAD:
        r->pread++;
        r->pread_bytes += ((struct drm_i915_gem_pread *)arg)->size;
        break;
    case DRM_IOCTL_I915_GEM_SET_DOMAIN:
        r->set_domain++;
        break;
    case DRM_IOCTL_I915_GEM_SW_FINISH:
        r->sw_finish++;
        break;
    case DRM_IOCTL_I915_GEM_BUSY:
        r->busy++;
        break;
    case DRM_IOCTL_I915_GEM_WAIT:
        r->wait++;
        break;
    case DRM_IOCTL_I915_GEM_MADVISE:
        r->madvise++;
        break;
    case DRM_IOCTL_I915_GEM_THROTTLE:
        r->throttle++;
        break;
    case DRM_IOCTL_I915_GEM_SET_TILING:
        r->set_tiling++;
        if (((struct drm_i915_gem_set_tiling *)arg)->tiling_mode != I915_TILING_NONE)
            r->tiled_request++;
        break;
    case DRM_IOCTL_I915_GEM_GET_TILING:
        r->get_tiling++;
        break;
    case DRM_IOCTL_I915_GEM_EXECBUFFER2:
    case DRM_IOCTL_I915_GEM_EXECBUFFER2_WR: /* libdrm 2.4.110 intel_bufmgr_gem.c:2369 always sends _WR */
        decode_batch(r, arg);
        r->exec++;
        r->exec_bytes += ((struct drm_i915_gem_execbuffer2 *)arg)->batch_len;
        break;
    case CG_DRM_IOCTL_PRESENT:
        r->present++;
        r->last_present = *(struct cg_drm_present *)arg;
        break;
    case DRM_IOCTL_I915_GEM_MMAP_GTT:                /* round 8: the GTT mmap path, as on Linux */
        r->mmap_gtt++;
        break;
    case CG_DRM_IOCTL_MAP:
        r->map++;
        r->map_bytes += ((struct cg_drm_map *)arg)->bytes;
        break;
    case CG_DRM_IOCTL_UNMAP:
        r->unmap++;
        break;
    case DRM_IOCTL_I915_GEM_MMAP:
    case DRM_IOCTL_I915_GEM_MMAP_OFFSET:
    case DRM_IOCTL_GEM_FLINK:
    case DRM_IOCTL_GEM_OPEN:
    case DRM_IOCTL_PRIME_HANDLE_TO_FD:
    case DRM_IOCTL_PRIME_FD_TO_HANDLE:
    case DRM_IOCTL_I915_GEM_USERPTR:
        fprintf(stderr, "request 0x%08x must not reach the kernel\n", request);
        r->forbidden++;
        break;
    default:
        fprintf(stderr, "unexpected request 0x%08x (%zu bytes)\n", request, bytes);
        r->unknown++;
        break;
    }
    int e = r->kernel.ioctl(r->kernel.ctx, request, arg);
    if (request == CG_DRM_IOCTL_PRESENT)
        r->present_result = e;
    /* Round 7: a refused submission is a failure of the run; the winsys
     * only dumps the batch and asserts in debug builds (Mesa 21.3.9
     * i915_drm_batchbuffer.c 186-189), so GL reports nothing. Round 8: a
     * refused map too (libdrm's map_gtt returns the error, which the winsys
     * turns into a NULL map). */
    if ((request == DRM_IOCTL_I915_GEM_EXECBUFFER2 || request == DRM_IOCTL_I915_GEM_EXECBUFFER2_WR ||
         request == DRM_IOCTL_I915_GEM_MMAP_GTT || request == CG_DRM_IOCTL_MAP || request == CG_DRM_IOCTL_UNMAP) && e) {
        fprintf(stderr, "request 0x%08x answered %d\n", request, e);
        r->failed++;
    }
    return e;
}

static void recorder_open(struct recorder *r, uint32_t pci, unsigned flags) {
    memset(r, 0, sizeof(*r));
    r->pci = pci;
    int e = gallium_i915_kernel_open(&r->kernel, pci, flags);
    assert(!e && r->kernel.ioctl);
    const char *text = getenv("GALLIUM_I915_DUMP"), *raw = getenv("GALLIUM_I915_RAW");
    if (text)
        r->text = fopen(text, "a");
    if (raw)
        r->raw = fopen(raw, "ab");
}

static void recorder_close(struct recorder *r) {
    if (r->text)
        fclose(r->text);
    if (r->raw)
        fclose(r->raw);
    if (r->kernel.close)
        r->kernel.close(r->kernel.ctx);
}

static unsigned open_fds(void) {
    DIR *d = opendir("/proc/self/fd");
    unsigned n = 0;
    assert(d);
    while (readdir(d))
        n++;
    closedir(d);
    return n;
}

#define TYPE(name) typedef __typeof__(name) name##_t
TYPE(glGetString); TYPE(glGetError); TYPE(glClearColor); TYPE(glClear); TYPE(glFinish); TYPE(glBegin); TYPE(glEnd);
TYPE(glColor3f); TYPE(glVertex2f); TYPE(glTexCoord2f); TYPE(glGenTextures); TYPE(glBindTexture);
TYPE(glTexImage2D); TYPE(glTexParameteri); TYPE(glEnable); TYPE(glDisable); TYPE(glReadPixels);
TYPE(glDeleteTextures); TYPE(glGetIntegerv);
TYPE(glDepthFunc); TYPE(glBlendFunc); TYPE(glColor4f); TYPE(glVertex3f); TYPE(glTexCoord3f); TYPE(glTexImage3D);
TYPE(glClearDepth); TYPE(glPointSize); TYPE(glTexEnvi);

static void *proc(const char *name) {
    void *p = cm_get_proc(name);
    if (!p) {
        fprintf(stderr, "cm_get_proc(%s) failed\n", name);
        abort();
    }
    return p;
}

static struct cm_display display(struct recorder *r, unsigned char *plane) {
    struct cm_display d;
    memset(&d, 0, sizeof(d));
    d.driver = CG_FAMILY_I915;
    d.chipset = r->pci;
    d.width = WIDTH;
    d.height = HEIGHT;
    d.color_bits = 32;
    d.depth_bits = 24;
    d.stencil_bits = 8;
    d.double_buffer = 1;
    d.color_pitch = WIDTH * 4;
    d.framebuffer = plane;
    d.framebuffer_bytes = WIDTH * HEIGHT * 4;
    d.opaque = r;
    d.ioctl = channel;
    return d;
}

static void client_rules(const struct recorder *r) {
    assert(r->bad_size == 0 && r->unknown == 0 && r->forbidden == 0 && r->failed == 0);
    assert(r->bad_decode == 0);
    /* Round 8: every map ended (the winsys' VMA cache is 0, the screen's
     * destroy frees every buffer). */
    assert(r->map == r->unmap && r->map <= r->mmap_gtt);
}
/* Round 8: the bytes of an object as a GTT map of it shows them
 * (GEM_MMAP_GTT, MAP, UNMAP through the seam, as libdrm does). */
static void read_through_map(struct recorder *r, uint32_t handle, uint64_t size, uint64_t offset, unsigned char *out,
                             uint32_t rows, uint32_t row, uint32_t pitch) {
    struct drm_i915_gem_mmap_gtt mg = {.handle = handle};
    int e = r->kernel.ioctl(r->kernel.ctx, DRM_IOCTL_I915_GEM_MMAP_GTT, &mg);
    assert(!e && mg.offset);
    struct cg_drm_map m = {.offset = mg.offset, .bytes = size, .prot = 1};
    e = r->kernel.ioctl(r->kernel.ctx, CG_DRM_IOCTL_MAP, &m);
    assert(!e && m.address);
    const unsigned char *view = (const unsigned char *)(uintptr_t)m.address;
    for (uint32_t y = 0; y < rows; y++)
        memcpy(out + (size_t)y * row, view + offset + (uint64_t)y * pitch, row);
    struct cg_drm_unmap u = {.address = m.address, .bytes = size};
    e = r->kernel.ioctl(r->kernel.ctx, CG_DRM_IOCTL_UNMAP, &u);
    assert(!e);
}
/* Round 7: upstream's default tiling reached the kernel and the batches
 * (sdk/gallium/i915.c; i915_texture_tiling). */
static void tiling_rules(const struct recorder *r) {
    assert(r->set_tiling && r->tiled_request && r->tiled_state);
}

struct chip {
    uint32_t pci;
    const char *renderer; /* i915_screen.c:63-103 i915_get_name */
};
static const struct chip chips[] = {
    {0x2582, "i915 (chipset: 915G)"},
    {0x2592, "i915 (chipset: 915GM)"},
    {0x2772, "i915 (chipset: 945G)"},
    {0x27A2, "i915 (chipset: 945GM)"},
    {0x27AE, "i915 (chipset: 945GME)"}, /* fx-i915 round 5: admission follows upstream */
};

static void chip_case(const struct chip *chip) {
    struct recorder r;
    recorder_open(&r, chip->pci, 0);
    unsigned char *plane = calloc(WIDTH * HEIGHT, 4);
    assert(plane);
    struct cm_display d = display(&r, plane);
    unsigned fds = open_fds();
    struct cm_context *c = cm_create(&d, NULL);
    if (!c) {
        fprintf(stderr, "cm_create failed for %04x: version %u getparam %u create %u unknown %u forbidden %u\n",
                chip->pci, r.version, r.getparam, r.create, r.unknown, r.forbidden);
        abort();
    }
    glGetString_t *GetString = proc("glGetString");
    glGetIntegerv_t *GetIntegerv = proc("glGetIntegerv");
    glGetError_t *GetError = proc("glGetError");
    const char *renderer = (const char *)GetString(GL_RENDERER);
    const char *vendor = (const char *)GetString(GL_VENDOR);
    const char *version = (const char *)GetString(GL_VERSION);
    GLint max_texture = 0, units = 0;
    GetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture);
    GetIntegerv(GL_MAX_TEXTURE_UNITS, &units);
    assert(GetError() == GL_NO_ERROR);
    printf("  %04x: %s / %s / GL %s, max texture %d, %d texture units; requests: version %u getparam %u aperture %u "
           "create %u\n", chip->pci, renderer, vendor, version, max_texture, units, r.version, r.getparam,
           r.aperture, r.create);
    assert(!strcmp(renderer, chip->renderer)); /* the i915 driver, not softpipe */
    assert(!strcmp(vendor, "Mesa Project"));   /* i915_screen.c:51-54 */
    assert(max_texture == 2048 && units == 8); /* i915_screen.c I915_MAX_TEXTURE_2D_LEVELS 12, I915_TEX_UNITS 8 */
    assert(r.version >= 2 && r.getparam >= 4 && r.aperture >= 1);
    cm_destroy(c);
    client_rules(&r);
    assert(!r.kernel.live_objects || r.kernel.live_objects(r.kernel.ctx) == 0);
    assert(open_fds() == fds);
    free(plane);
    recorder_close(&r);
}

/* fx-drmrender: WineD3D's capability screen (opengl32's cm_device_probe):
 * read_only, no plane, on a render client; the same driver, strings and
 * limits as chip_case, every request one a render node admits. */
static void probe_case(const struct chip *chip) {
    struct recorder r;
    recorder_open(&r, chip->pci, 0);
    r.render = 1;
    struct cm_display d = display(&r, NULL);
    d.framebuffer_bytes = 0;
    d.color_pitch = 0;
    d.read_only = 1;
    d.render = 1;
    unsigned fds = open_fds();
    struct cm_context *c = cm_create(&d, NULL);
    if (!c) {
        fprintf(stderr, "capability cm_create failed for %04x: %u refused (last 0x%08x), unknown %u forbidden %u\n",
                chip->pci, r.render_refused, r.last_refused, r.unknown, r.forbidden);
        abort();
    }
    glGetString_t *GetString = proc("glGetString");
    glGetIntegerv_t *GetIntegerv = proc("glGetIntegerv");
    glGetError_t *GetError = proc("glGetError");
    const char *renderer = (const char *)GetString(GL_RENDERER);
    const char *vendor = (const char *)GetString(GL_VENDOR);
    const char *version = (const char *)GetString(GL_VERSION);
    GLint max_texture = 0, units = 0;
    GetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture);
    GetIntegerv(GL_MAX_TEXTURE_UNITS, &units);
    assert(GetError() == GL_NO_ERROR);
    printf("  %04x capability screen on a render client: %s / %s / GL %s, max texture %d, %d texture units; "
           "requests: version %u getparam %u aperture %u create %u, refused %u\n", chip->pci, renderer, vendor,
           version, max_texture, units, r.version, r.getparam, r.aperture, r.create, r.render_refused);
    assert(!strcmp(renderer, chip->renderer));
    assert(!strcmp(vendor, "Mesa Project"));
    assert(max_texture == 2048 && units == 8);
    assert(r.version >= 2 && r.getparam >= 4 && r.aperture >= 1);
    assert(r.render_refused == 0 && r.present == 0);
    cm_destroy(c);
    client_rules(&r);
    assert(!r.kernel.live_objects || r.kernel.live_objects(r.kernel.ctx) == 0);
    assert(open_fds() == fds);
    recorder_close(&r);
}

static void refused(uint32_t pci, const char *what) {
    struct recorder r;
    recorder_open(&r, pci, 0);
    unsigned char *plane = calloc(WIDTH * HEIGHT, 4);
    assert(plane);
    struct cm_display d = display(&r, plane);
    unsigned fds = open_fds();
    struct cm_context *c = cm_create(&d, NULL);
    printf("  refused %s (%04x): version %u getparam %u create %u\n", what, pci, r.version, r.getparam, r.create);
    assert(!c);
    assert(r.create == 0 && r.exec == 0 && r.unknown == 0 && r.forbidden == 0);
    assert(open_fds() == fds);
    free(plane);
    recorder_close(&r);
}

/* BGRA pixel of a glReadPixels(GL_BGRA, GL_UNSIGNED_BYTE) image at window
 * coordinates (x, y), y up. */
static uint32_t pixel(const unsigned char *image, unsigned x, unsigned y) {
    const unsigned char *p = image + ((size_t)y * WIDTH + x) * 4;
    return (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}
static unsigned ndc_x(float x) { return (unsigned)((x * 0.5f + 0.5f) * (float)WIDTH); }
static unsigned ndc_y(float y) { return (unsigned)((y * 0.5f + 0.5f) * (float)HEIGHT); }

/* Clear to blue, one flat red triangle, one quad with a 8x8 texture of four
 * colour quadrants, glReadPixels, swap. */
static void scene(uint32_t pci, unsigned flags) {
    struct recorder r;
    recorder_open(&r, pci, flags);
    unsigned char *plane = malloc(WIDTH * HEIGHT * 4);
    unsigned char *image = malloc(WIDTH * HEIGHT * 4);
    unsigned char *object = malloc(WIDTH * HEIGHT * 4);
    assert(plane && image && object);
    memset(plane, 0x5a, WIDTH * HEIGHT * 4);
    memset(image, 0xa5, WIDTH * HEIGHT * 4);
    struct cm_display d = display(&r, plane);
    unsigned fds = open_fds();
    struct cm_context *c = cm_create(&d, NULL);
    assert(c);
    glGetError_t *GetError = proc("glGetError");
    glClearColor_t *ClearColor = proc("glClearColor");
    glClear_t *Clear = proc("glClear");
    glBegin_t *Begin = proc("glBegin");
    glEnd_t *End = proc("glEnd");
    glColor3f_t *Color3f = proc("glColor3f");
    glVertex2f_t *Vertex2f = proc("glVertex2f");
    glTexCoord2f_t *TexCoord2f = proc("glTexCoord2f");
    glGenTextures_t *GenTextures = proc("glGenTextures");
    glBindTexture_t *BindTexture = proc("glBindTexture");
    glTexImage2D_t *TexImage2D = proc("glTexImage2D");
    glTexParameteri_t *TexParameteri = proc("glTexParameteri");
    glEnable_t *Enable = proc("glEnable");
    glDisable_t *Disable = proc("glDisable");
    glReadPixels_t *ReadPixels = proc("glReadPixels");
    glDeleteTextures_t *DeleteTextures = proc("glDeleteTextures");
    glFinish_t *Finish = proc("glFinish");

    ClearColor(0.0f, 0.0f, 1.0f, 1.0f);
    Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    Color3f(1.0f, 0.0f, 0.0f);
    Begin(GL_TRIANGLES);
    Vertex2f(-0.9f, -0.9f);
    Vertex2f(-0.1f, -0.9f);
    Vertex2f(-0.5f, -0.1f);
    End();

    /* Texels: rows bottom-up; left-bottom green, right-bottom white,
     * left-top yellow, right-top magenta. */
    static unsigned char texels[8 * 8 * 4];
    for (unsigned y = 0; y < 8; y++)
        for (unsigned x = 0; x < 8; x++) {
            static const unsigned char quadrant[4][4] = {
                {0, 255, 0, 255}, {255, 255, 255, 255}, {255, 255, 0, 255}, {255, 0, 255, 255}};
            memcpy(texels + (y * 8 + x) * 4, quadrant[(y / 4) * 2 + x / 4], 4);
        }
    GLuint texture = 0;
    GenTextures(1, &texture);
    BindTexture(GL_TEXTURE_2D, texture);
    TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
    Enable(GL_TEXTURE_2D);
    Color3f(1.0f, 1.0f, 1.0f);
    Begin(GL_QUADS);
    TexCoord2f(0.0f, 0.0f);
    Vertex2f(0.1f, -0.9f);
    TexCoord2f(1.0f, 0.0f);
    Vertex2f(0.9f, -0.9f);
    TexCoord2f(1.0f, 1.0f);
    Vertex2f(0.9f, -0.1f);
    TexCoord2f(0.0f, 1.0f);
    Vertex2f(0.1f, -0.1f);
    End();
    Disable(GL_TEXTURE_2D);

    unsigned exec_before = r.exec, map_before = r.map, domain_before = r.set_domain;
    ReadPixels(0, 0, WIDTH, HEIGHT, GL_BGRA, GL_UNSIGNED_BYTE, image);
    assert(GetError() == GL_NO_ERROR);
    /* The scene was submitted before the read, and the read came through a
     * GTT map of the X-tiled window colour buffer (round 8: MAP, then the
     * winsys' SET_DOMAIN(GTT), the kernel's wait). */
    assert(r.exec > exec_before && r.map > map_before && r.set_domain > domain_before);
    assert(r.load_state_immediate_1 >= 1 && r.pixel_shader_program >= 1 && r.primitive >= 2);
    assert(r.map_state >= 1 && r.sampler_state >= 1 && r.buffer_info >= 2);
    /* Batches (with their inline vertices) reached the kernel as
     * GEM_PWRITE, texels (an X-tiled texture) through a GTT map of it. */
    assert(r.pwrite >= r.exec && r.pwrite_bytes >= r.exec_bytes && r.map_bytes >= sizeof(texels));
    if (r.kernel.renders) {
        assert(pixel(image, ndc_x(-0.5f), ndc_y(0.5f)) == 0x0000ff);    /* cleared */
        assert(pixel(image, ndc_x(-0.5f), ndc_y(-0.6f)) == 0xff0000);   /* triangle */
        assert(pixel(image, ndc_x(0.3f), ndc_y(-0.7f)) == 0x00ff00);    /* quad, left-bottom */
        assert(pixel(image, ndc_x(0.7f), ndc_y(-0.7f)) == 0xffffff);    /* right-bottom */
        assert(pixel(image, ndc_x(0.3f), ndc_y(-0.3f)) == 0xffff00);    /* left-top */
        assert(pixel(image, ndc_x(0.7f), ndc_y(-0.3f)) == 0xff00ff);    /* right-top */
    }

    int e = cm_swap(c);
    assert(e == 0 && GetError() == GL_NO_ERROR);
    assert(r.present == 1);
    const struct cg_drm_present *p = &r.last_present;
    assert(p->handle && p->offset == 0 && p->width == WIDTH && p->height == HEIGHT && p->cpp == 4 &&
           p->pitch >= WIDTH * 4);
    /* The object the present named holds the frame glReadPixels returned:
     * row 0 of a window colour buffer is the top row. Round 8: read through
     * a GTT map of it (an X-tiled window colour buffer: the fence detiles). */
    read_through_map(&r, p->handle, (uint64_t)p->pitch * HEIGHT, p->offset, object, HEIGHT, WIDTH * 4, p->pitch);
    for (unsigned y = 0; y < HEIGHT; y++)
        for (unsigned x = 0; x < WIDTH; x++) {
            const unsigned char *shown = object + ((size_t)y * WIDTH + x) * 4;
            const unsigned char *read = image + ((size_t)(HEIGHT - 1 - y) * WIDTH + x) * 4;
            assert(!memcmp(shown, read, 3));
        }
    if (flags & GALLIUM_I915_KERNEL_NO_PRESENT) {
        /* The kernel has no present: the client copied the frame itself. */
        assert(r.present_result == -ENOTTY);
        assert(!memcmp(plane, object, WIDTH * HEIGHT * 4));
    } else {
        assert(r.present_result == 0);
        for (size_t i = 0; i < WIDTH * HEIGHT * 4; i++)
            assert(plane[i] == 0x5a); /* the kernel shows it; the client touches no plane */
    }
    DeleteTextures(1, &texture);
    Finish();
    assert(GetError() == GL_NO_ERROR);
    cm_destroy(c);
    client_rules(&r);
    tiling_rules(&r);
    assert(r.create == r.close);
    assert(!r.kernel.live_objects || r.kernel.live_objects(r.kernel.ctx) == 0);
    assert(open_fds() == fds);
    printf("  scene %04x%s: %u batches (%llu bytes), all decoded; LOAD_STATE_IMMEDIATE_1 %u, PIXEL_SHADER_PROGRAM %u, "
           "3DPRIMITIVE %u, MAP_STATE %u, SAMPLER_STATE %u, BUFFER_INFO %u, tiled states %u (X tiles: %u SET_TILING), "
           "blits %u; PWRITE %u (%llu bytes), PREAD %u (%llu bytes), GEM_MMAP_GTT %u, MAP %u (%llu bytes) / UNMAP %u, "
           "SET_DOMAIN %u, BUSY %u, MADVISE %u, THROTTLE %u, create/close %u/%u, present %u (%d)%s\n",
           pci, flags & GALLIUM_I915_KERNEL_NO_PRESENT ? " without kernel present" : "", r.exec,
           (unsigned long long)r.exec_bytes, r.load_state_immediate_1, r.pixel_shader_program, r.primitive,
           r.map_state, r.sampler_state, r.buffer_info, r.tiled_state, r.tiled_request, r.blit, r.pwrite,
           (unsigned long long)r.pwrite_bytes, r.pread, (unsigned long long)r.pread_bytes, r.mmap_gtt, r.map,
           (unsigned long long)r.map_bytes, r.unmap, r.set_domain, r.busy, r.madvise,
           r.throttle, r.create, r.close, r.present, r.present_result,
           r.kernel.renders ? ", pixels checked" : ", pixels not evidence");
    free(plane);
    free(image);
    free(object);
    recorder_close(&r);
}

/* fx-i915 round 5 (gen3 model coverage): one frame that needs the depth
 * test and write, blending, a cube map and a volume map, drawn by the
 * upstream driver through the kernel; with a rendering kernel its pixels
 * are checked (the model's depth, blend and cube/volume sampling paths and
 * the verifier's cube and 3D map extents in the chip's layout). Window
 * z = (ndc z + 1) / 2 (default depth range). */
static unsigned near_byte(unsigned have, unsigned want) { return have + 1 >= want && have <= want + 1; }
static int near_pixel(uint32_t have, uint32_t want) {
    return near_byte(have >> 16 & 255, want >> 16 & 255) && near_byte(have >> 8 & 255, want >> 8 & 255) &&
           near_byte(have & 255, want & 255);
}
static void scene_3d(uint32_t pci, unsigned flags) {
    struct recorder r;
    recorder_open(&r, pci, flags);
    unsigned char *plane = calloc(WIDTH * HEIGHT, 4);
    unsigned char *image = malloc(WIDTH * HEIGHT * 4);
    assert(plane && image);
    struct cm_display d = display(&r, plane);
    unsigned fds = open_fds();
    struct cm_context *c = cm_create(&d, NULL);
    assert(c);
    glGetError_t *GetError = proc("glGetError");
    glClearColor_t *ClearColor = proc("glClearColor");
    glClearDepth_t *ClearDepth = proc("glClearDepth");
    glClear_t *Clear = proc("glClear");
    glBegin_t *Begin = proc("glBegin");
    glEnd_t *End = proc("glEnd");
    glColor3f_t *Color3f = proc("glColor3f");
    glColor4f_t *Color4f = proc("glColor4f");
    glVertex2f_t *Vertex2f = proc("glVertex2f");
    glVertex3f_t *Vertex3f = proc("glVertex3f");
    glTexCoord3f_t *TexCoord3f = proc("glTexCoord3f");
    glGenTextures_t *GenTextures = proc("glGenTextures");
    glBindTexture_t *BindTexture = proc("glBindTexture");
    glTexImage2D_t *TexImage2D = proc("glTexImage2D");
    glTexImage3D_t *TexImage3D = proc("glTexImage3D");
    glTexParameteri_t *TexParameteri = proc("glTexParameteri");
    glEnable_t *Enable = proc("glEnable");
    glDisable_t *Disable = proc("glDisable");
    glDepthFunc_t *DepthFunc = proc("glDepthFunc");
    glBlendFunc_t *BlendFunc = proc("glBlendFunc");
    glReadPixels_t *ReadPixels = proc("glReadPixels");
    glDeleteTextures_t *DeleteTextures = proc("glDeleteTextures");

#define QUAD3(x0, y0, x1, y1, z) do { Vertex3f(x0, y0, z); Vertex3f(x1, y0, z); Vertex3f(x1, y1, z); Vertex3f(x0, y1, z); } while (0)
    ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    ClearDepth(1.0);
    Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    /* Depth: A red at window z 0.75, B green at 0.25, C blue at 0.5 (drawn
     * after A and B), D white at 0.95 behind all of them. */
    Enable(GL_DEPTH_TEST);
    DepthFunc(GL_LESS);
    Begin(GL_QUADS);
    Color3f(1, 0, 0); QUAD3(-0.95f, 0.1f, -0.35f, 0.9f, 0.5f);
    Color3f(0, 1, 0); QUAD3(-0.65f, 0.1f, -0.05f, 0.9f, -0.5f);
    Color3f(0, 0, 1); QUAD3(-0.95f, 0.1f, -0.05f, 0.5f, 0.0f);
    Color3f(1, 1, 1); QUAD3(-0.95f, 0.6f, -0.05f, 0.8f, 0.9f);
    End();
    Disable(GL_DEPTH_TEST);
    /* Blending: white at alpha 0.5 over black; blue at alpha 0.25 over an
     * opaque red quad. */
    Begin(GL_QUADS);
    Color3f(1, 0, 0); QUAD3(0.55f, 0.55f, 0.95f, 0.95f, 0.0f);
    End();
    Enable(GL_BLEND);
    BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    Begin(GL_QUADS);
    Color4f(1, 1, 1, 0.5f); QUAD3(0.05f, 0.55f, 0.45f, 0.95f, 0.0f);
    Color4f(0, 0, 1, 0.25f); QUAD3(0.55f, 0.55f, 0.95f, 0.95f, 0.0f);
    End();
    Disable(GL_BLEND);
    /* A 4x4 cube map, one colour per face (+X red, -X green, +Y blue,
     * -Y yellow, +Z magenta, -Z cyan), sampled along each axis. */
    static const unsigned char face_rgba[6][4] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255},
                                                  {255, 255, 0, 255}, {255, 0, 255, 255}, {0, 255, 255, 255}};
    static const float axis[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    static unsigned char texels[4 * 4 * 4 * 4];
    GLuint tex[2] = {0, 0};
    GenTextures(2, tex);
    BindTexture(GL_TEXTURE_CUBE_MAP, tex[0]);
    for (unsigned f = 0; f < 6; f++) {
        for (unsigned i = 0; i < 16; i++)
            memcpy(texels + i * 4, face_rgba[f], 4);
        TexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
    }
    TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    Enable(GL_TEXTURE_CUBE_MAP);
    Color3f(1, 1, 1);
    Begin(GL_QUADS);
    for (unsigned f = 0; f < 6; f++) {
        float x0 = -0.95f + 0.3f * (float)f;
        TexCoord3f(axis[f][0], axis[f][1], axis[f][2]);
        Vertex2f(x0, -0.95f); Vertex2f(x0 + 0.2f, -0.95f); Vertex2f(x0 + 0.2f, -0.6f); Vertex2f(x0, -0.6f);
    }
    End();
    Disable(GL_TEXTURE_CUBE_MAP);
    /* A 4x4x4 volume map, one colour per slice (red, green, blue, white),
     * sampled at each slice's centre. */
    static const unsigned char slice_rgba[4][4] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255},
                                                   {255, 255, 255, 255}};
    for (unsigned q = 0; q < 4; q++)
        for (unsigned i = 0; i < 16; i++)
            memcpy(texels + (q * 16 + i) * 4, slice_rgba[q], 4);
    BindTexture(GL_TEXTURE_3D, tex[1]);
    TexImage3D(GL_TEXTURE_3D, 0, GL_RGBA, 4, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
    TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    TexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    Enable(GL_TEXTURE_3D);
    Begin(GL_QUADS);
    for (unsigned q = 0; q < 4; q++) {
        float x0 = -0.95f + 0.3f * (float)q;
        TexCoord3f(0.5f, 0.5f, ((float)q + 0.5f) / 4.0f);
        Vertex2f(x0, -0.45f); Vertex2f(x0 + 0.2f, -0.45f); Vertex2f(x0 + 0.2f, -0.1f); Vertex2f(x0, -0.1f);
    }
    End();
    Disable(GL_TEXTURE_3D);
#undef QUAD3
    ReadPixels(0, 0, WIDTH, HEIGHT, GL_BGRA, GL_UNSIGNED_BYTE, image);
    assert(GetError() == GL_NO_ERROR);
    assert(r.map_state >= 2 && r.sampler_state >= 2 && r.primitive >= 4);
    unsigned checked = 0;
    if (r.kernel.renders) {
        static const struct { float x, y; uint32_t rgb; const char *what; } want[] = {
            {-0.8f, 0.7f, 0xff0000, "A only (D behind it)"}, {-0.5f, 0.7f, 0x00ff00, "A and B: B nearer"},
            {-0.2f, 0.7f, 0x00ff00, "B only"},              {-0.8f, 0.3f, 0x0000ff, "A and C: C nearer"},
            {-0.5f, 0.3f, 0x00ff00, "A, B, C: B nearest"},  {-0.2f, 0.3f, 0x00ff00, "B and C: B nearer"},
            {0.25f, 0.75f, 0x808080, "white at 0.5 over black"}, {0.75f, 0.75f, 0xbf0040, "blue at 0.25 over red"},
            {0.5f, 0.0f, 0x000000, "untouched"},
        };
        for (unsigned i = 0; i < sizeof(want) / sizeof(want[0]); i++, checked++) {
            uint32_t have = pixel(image, ndc_x(want[i].x), ndc_y(want[i].y));
            if (!near_pixel(have, want[i].rgb)) {
                fprintf(stderr, "scene_3d %04x: %s at (%.2f, %.2f): %06x, want %06x\n", pci, want[i].what, want[i].x,
                        want[i].y, have, want[i].rgb);
                abort();
            }
        }
        for (unsigned f = 0; f < 6; f++, checked++) {
            uint32_t want_rgb = (uint32_t)face_rgba[f][0] << 16 | (uint32_t)face_rgba[f][1] << 8 | face_rgba[f][2];
            uint32_t have = pixel(image, ndc_x(-0.85f + 0.3f * (float)f), ndc_y(-0.775f));
            if (have != want_rgb) {
                fprintf(stderr, "scene_3d %04x: cube face %u: %06x, want %06x\n", pci, f, have, want_rgb);
                abort();
            }
        }
        for (unsigned q = 0; q < 4; q++, checked++) {
            uint32_t want_rgb = (uint32_t)slice_rgba[q][0] << 16 | (uint32_t)slice_rgba[q][1] << 8 | slice_rgba[q][2];
            uint32_t have = pixel(image, ndc_x(-0.85f + 0.3f * (float)q), ndc_y(-0.275f));
            if (have != want_rgb) {
                fprintf(stderr, "scene_3d %04x: volume slice %u: %06x, want %06x\n", pci, q, have, want_rgb);
                abort();
            }
        }
    }
    DeleteTextures(2, tex);
    int e = cm_swap(c);
    assert(e == 0 && GetError() == GL_NO_ERROR);
    cm_destroy(c);
    client_rules(&r);
    tiling_rules(&r);
    assert(r.create == r.close);
    assert(!r.kernel.live_objects || r.kernel.live_objects(r.kernel.ctx) == 0);
    assert(open_fds() == fds);
    printf("  scene_3d %04x: depth test/write, blending, cube map, volume map: %u batches, MAP_STATE %u, "
           "SAMPLER_STATE %u, 3DPRIMITIVE %u; %u pixels checked%s\n", pci, r.exec, r.map_state, r.sampler_state,
           r.primitive, checked, r.kernel.renders ? "" : " (none: the stub renders nothing)");
    free(plane);
    free(image);
    recorder_close(&r);
}

/* fx-chromeh6 part 7 (review r2 finding 2): a point sprite on i915, which
 * hands the draw module its NIR fragment shader (i915_state.c:546) and lets
 * draw make the sprite (i915_context.c:241 draw_enable_point_sprites):
 * size 4 at window (20, 16), GL_COORD_REPLACE on unit 0, an 8x8 NEAREST
 * texture of distinct texels, REPLACE. Draw's wide point stage generates
 * the coordinate only for a fragment input its scan of the shader lists
 * (draw_pipe_wide_point.c:252-262, draw_fs.c nir_tgsi_scan_shader); Mesa
 * 21.3.9 compiles that scan only with draw LLVM (auxiliary/meson.build:422)
 * and declares an empty inline otherwise, which sdk/gallium/patches/0009
 * replaces. Both tiers: the sprite's vertices, inline in the batch, carry
 * s and t of 0 and 1 at its corners (s = 1 on its right edge, t constant
 * along each horizontal edge). With a
 * rendering kernel: its 4x4 pixels show 16 distinct texels, column
 * 2(x-18) or 2(x-18)+1 and row 2(17-y) or 2(17-y)+1 (GL 2.0 3.3.1, origin
 * UPPER_LEFT; the pair allows draw's 1/8 pixel bias, draw_pipe_wide_point.c
 * xbias/ybias, outside its GL mode), and the ring around them the clear.
 * Without the scan no coordinate is generated: the corners carry whatever
 * the vertex slot held (zeroes and uninitialised bytes on the host). */
static uint32_t sprite_texel(unsigned i, unsigned j) {
    return (uint32_t)(16 + 32 * i) << 16 | (uint32_t)(16 + 32 * j) << 8 | (4 * (8 * i + j));
}
static void sprite(uint32_t pci, unsigned flags) {
    struct recorder r;
    recorder_open(&r, pci, flags);
    unsigned char *plane = calloc(WIDTH * HEIGHT, 4);
    unsigned char *image = malloc(WIDTH * HEIGHT * 4);
    assert(plane && image);
    struct cm_display d = display(&r, plane);
    unsigned fds = open_fds();
    struct cm_context *c = cm_create(&d, NULL);
    assert(c);
    glGetError_t *GetError = proc("glGetError");
    glClearColor_t *ClearColor = proc("glClearColor");
    glClear_t *Clear = proc("glClear");
    glBegin_t *Begin = proc("glBegin");
    glEnd_t *End = proc("glEnd");
    glVertex2f_t *Vertex2f = proc("glVertex2f");
    glTexCoord2f_t *TexCoord2f = proc("glTexCoord2f");
    glGenTextures_t *GenTextures = proc("glGenTextures");
    glBindTexture_t *BindTexture = proc("glBindTexture");
    glTexImage2D_t *TexImage2D = proc("glTexImage2D");
    glTexParameteri_t *TexParameteri = proc("glTexParameteri");
    glTexEnvi_t *TexEnvi = proc("glTexEnvi");
    glPointSize_t *PointSize = proc("glPointSize");
    glEnable_t *Enable = proc("glEnable");
    glDisable_t *Disable = proc("glDisable");
    glReadPixels_t *ReadPixels = proc("glReadPixels");
    glDeleteTextures_t *DeleteTextures = proc("glDeleteTextures");

    ClearColor(0.0f, 0.0f, 1.0f, 1.0f);
    Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    static unsigned char texels[8 * 8 * 4];
    for (unsigned j = 0; j < 8; j++)
        for (unsigned i = 0; i < 8; i++) {
            const uint32_t t = sprite_texel(i, j);
            unsigned char *p = texels + (j * 8 + i) * 4;
            p[0] = (unsigned char)(t >> 16);
            p[1] = (unsigned char)(t >> 8);
            p[2] = (unsigned char)t;
            p[3] = 255;
        }
    GLuint texture = 0;
    GenTextures(1, &texture);
    BindTexture(GL_TEXTURE_2D, texture);
    TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
    TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    Enable(GL_TEXTURE_2D);
    Enable(GL_POINT_SPRITE);
    TexEnvi(GL_POINT_SPRITE, GL_COORD_REPLACE, GL_TRUE);
    PointSize(4.0f);
    r.vertex_watch = 1;
    Begin(GL_POINTS);
    TexCoord2f(0.0f, 0.0f);
    Vertex2f(20.0f / (WIDTH / 2) - 1.0f, 16.0f / (HEIGHT / 2) - 1.0f); /* window (20, 16): a pixel corner */
    End();
    Disable(GL_POINT_SPRITE);
    Disable(GL_TEXTURE_2D);
    ReadPixels(0, 0, WIDTH, HEIGHT, GL_BGRA, GL_UNSIGNED_BYTE, image);
    assert(GetError() == GL_NO_ERROR);
    r.vertex_watch = 0;

    /* The vertices: XYZW (a texture coordinate is read, i915_state_derived.c
     * needW) and coordinate set 0 as 4D, no other set (S2, i915_reg.h:
     * 326-333); draw's two triangles of the square, inline, every vertex
     * with its X, Y and T0 dwords. */
    if (r.watched_indirect || r.watched_overflow || !r.watched_prims || r.watched_vertices != 6) {
        fprintf(stderr, "sprite %04x: %u inline and %u indirect primitives, %u vertices (%u beyond 16)\n", pci,
                r.watched_prims, r.watched_indirect, r.watched_vertices, r.watched_overflow);
        abort();
    }
    const uint32_t s4 = r.watched_s4, s2 = r.watched_s2;
    assert((s4 & (7u << 6)) == (2u << 6));                    /* S4_VFMT_XYZW */
    assert((s2 & 0xfu) == 0x2u && (s2 >> 4) == 0x0fffffffu);  /* TEXCOORDFMT_4D, the rest NOT_PRESENT */
    for (unsigned v = 0; v < 6; v++)
        assert(r.vertex_mask[v] == 0xffu);
    float xmin = r.vertex[0][0], xmax = xmin, ymin = r.vertex[0][1], ymax = ymin;
    for (unsigned v = 1; v < 6; v++) {
        xmin = r.vertex[v][0] < xmin ? r.vertex[v][0] : xmin;
        xmax = r.vertex[v][0] > xmax ? r.vertex[v][0] : xmax;
        ymin = r.vertex[v][1] < ymin ? r.vertex[v][1] : ymin;
        ymax = r.vertex[v][1] > ymax ? r.vertex[v][1] : ymax;
    }
    assert(xmax - xmin == 4.0f && ymax - ymin == 4.0f);       /* the size-4 square */
    unsigned corners = 0;
    int t_at_ymin = -1;
    for (unsigned v = 0; v < 6; v++) {
        const float *q = r.vertex[v], s = q[4], t = q[5];
        assert(q[0] == xmin || q[0] == xmax);
        assert(q[1] == ymin || q[1] == ymax);
        if (!((s == 0.0f || s == 1.0f) && (t == 0.0f || t == 1.0f) && (s == 1.0f) == (q[0] == xmax))) {
            fprintf(stderr, "sprite %04x: vertex %u at (%g, %g) has texture coordinate (%g, %g): no generated "
                    "sprite coordinate\n", pci, v, q[0], q[1], s, t);
            abort();
        }
        if (q[1] == ymin) {
            assert(t_at_ymin < 0 || t_at_ymin == (int)t);
            t_at_ymin = (int)t;
        } else {
            assert(t_at_ymin < 0 || t_at_ymin != (int)t);
        }
        corners |= 1u << ((unsigned)s * 2 + (unsigned)t);
    }
    assert(corners == 0xf);
    unsigned checked = 0;
    if (r.kernel.renders) {
        unsigned seen[64] = {0};
        for (unsigned y = 12; y < 20; y++)
            for (unsigned x = 16; x < 24; x++, checked++) {
                const uint32_t have = pixel(image, x, y);
                const bool in = x >= 18 && x <= 21 && y >= 14 && y <= 17;
                bool ok = !in && have == 0x0000ff;
                for (unsigned di = 0; in && di < 2 && !ok; di++)
                    for (unsigned dj = 0; dj < 2 && !ok; dj++) {
                        const unsigned i = 2 * (x - 18) + di, j = 2 * (17 - y) + dj;
                        if (have == sprite_texel(i, j)) {
                            ok = true;
                            seen[j * 8 + i]++;
                        }
                    }
                if (!ok) {
                    fprintf(stderr, "sprite %04x: pixel (%u, %u) %06x: not %s\n", pci, x, y, have,
                            in ? "its texel" : "the clear colour");
                    abort();
                }
            }
        unsigned distinct = 0;
        for (unsigned k = 0; k < 64; k++)
            distinct += seen[k] == 1;
        assert(distinct == 16);
    }
    DeleteTextures(1, &texture);
    int e = cm_swap(c);
    assert(e == 0 && GetError() == GL_NO_ERROR);
    cm_destroy(c);
    client_rules(&r);
    tiling_rules(&r);
    assert(r.create == r.close);
    assert(!r.kernel.live_objects || r.kernel.live_objects(r.kernel.ctx) == 0);
    assert(open_fds() == fds);
    printf("  sprite %04x: %u inline primitives of %u vertices in the batch (XYZW, T0 4D): s and t 0/1 at the "
           "four corners of the size-4 square, s = 1 on its right edge; %u pixels checked%s\n", pci,
           r.watched_prims, r.watched_vertices, checked,
           r.kernel.renders ? " (16 distinct texels in the square, the clear around it)" : " (none: the stub "
           "renders nothing)");
    free(plane);
    free(image);
    recorder_close(&r);
}

int main(int argc, char **argv) {
    if (argc > 1) {   /* fx-chromeh6 part 7: one scene (test_gallium_i915.py --control-0009) */
        if (strcmp(argv[1], "sprite")) {
            fprintf(stderr, "usage: %s [sprite]\n", argv[0]);
            return 2;
        }
        sprite(0x2582, 0);
        cm_platform_shutdown();
        printf("PASS gallium_i915_test sprite\n");
        return 0;
    }
    printf("gallium i915 (Mesa 21.3.9 i915 + i915/drm winsys + libdrm_intel 2.4.110 through cm_*):\n");
    for (unsigned i = 0; i < sizeof(chips) / sizeof(chips[0]); i++)
        chip_case(&chips[i]);
    for (unsigned i = 0; i < sizeof(chips) / sizeof(chips[0]); i++)   /* fx-drmrender */
        probe_case(&chips[i]);
    refused(0x29C2, "G33, outside the lane's chips");
    refused(0x3582, "855GM, a gen2 chip of the classic driver");
    refused(0x258A, "E7221, not in the Gallium i915 driver's table (i915_screen.c:661-682)");
    scene(0x2582, 0);                              /* 915G */
    scene(0x2772, 0);                              /* 945G: the i945 texture layout */
    scene(0x2582, GALLIUM_I915_KERNEL_NO_PRESENT); /* CPU read-back present */
    scene_3d(0x2582, 0);                           /* round 5: the i915 cube/volume layouts */
    sprite(0x2582, 0);                             /* fx-chromeh6 part 7: draw's NIR fragment scan */
    /* Round 5: the production gen3 platform (intel2d/i915_platform.c) on
     * the end-to-end kernel: the 945GME with the i945 layouts, the 945G
     * with the frame present into the scanout. */
    scene_3d(0x27AE, GALLIUM_I915_KERNEL_PLATFORM);
    scene(0x2772, GALLIUM_I915_KERNEL_PLATFORM);
    cm_platform_shutdown();
    printf("PASS gallium_i915_test\n");
    return 0;
}
