/* SPDX-License-Identifier: GPL-2.0-only
 * fx-chromeh6 part 4: the Chrome9 Gallium client end to end on the host.
 *
 * The CiukiOS Gallium module (libciuki-gallium.so: Mesa 21.3.9 st/mesa and
 * the VIA Chrome9 Gallium driver of third_party/via-chrome9-f27a5925
 * back-ported onto it, family CG_FAMILY_CHROME9 24, sdk/gallium/chrome9.c,
 * the module's libdrm personality) talks through cm_display.ioctl to the
 * Chrome9 kernel module on the shared linuxdrm layer, bound by the CiukiOS
 * display owner (src/kernel/drivers/video/unichrome/chrome9_owner.c) on the
 * VX900 model (chrome9_vx900_model.h), exactly as tests/host/
 * chrome9_owner_test.c brings them up (that file is included: its fixture,
 * model and owner scenarios' helpers).
 *
 * The channel is the kernel's transport for one client (as
 * gallium_svga_e2e_test.c): DRM requests go 1:1 to linuxdrm_ioctl on the
 * client's render file, the argument copied in and the bytes upstream
 * drm_ioctl wrote back (linuxdrm_ioctl_out) copied back, embedded user
 * pointers read from this process (the 64-bit host has no 32-bit user
 * window, so the adapter wire of drm.c, whose user addresses are 32 bits, is
 * covered by chrome9_owner_test.c's "client" scenario instead);
 * CG_DRM_IOCTL_MAP is linuxdrm_map + linuxdrm_map_pages (the module's own
 * mmap and fault handler) with every frame aliased from the guest memfd, so
 * the client, the module and the model see the same bytes (the harness
 * memory is the CPU's view; the model keeps memory behind non-snooped GART
 * pages, c9m_dram); CG_DRM_IOCTL_UNMAP is linuxdrm_unmap. The lease is the
 * registered owner's layout (adapter.h layout hook) and CG_DRM_IOCTL_PRESENT
 * its present_bo, as adapter.c routes them; "-readback" answers PRESENT
 * -ENOTTY (a kernel without the request), so the family's CPU readback
 * runs; "window" presents the held object through present_window_bo.
 *
 * The model executes the 2D engine (BitBLT copy/fill) and verifies every 3D
 * command stream (decode, GART, fences), but rasterizes no triangle, so a
 * GL draw is checked by what the client sent and the kernel accepted:
 * "clear" the constant of the clear's fragment program; "texture" a
 * screen-aligned nearest quad of a texture the window's size drawn with
 * glamor's copy program (xserver glamor_copy.c), which the driver
 * classifies TEXTURE_REPLACE and, with DRM_CHROME9_CAP_DRAW_FRAGMENT_PROGRAM,
 * submits as one fragment program with the texture (chrome9_draw.c
 * chrome9_use_generic_fragment_program; its textured batch and COPY_RECT
 * serve kernels without that capability), whose object must hold every
 * texel; "texture-ff" the same quad with fixed-function REPLACE (a projected
 * sample); "uniform-zw" (fx-chromeh6 part 5) a uniform vec4 read only as
 * .zw, whose load the ported 26.2.2 nir_opt_shrink_vectors trims to its
 * leading components, the constant the program reads checked by value.
 * Every presented pixel equals the client's colour object, read under the
 * driver's CPU access rule. */
#define CHROME9_OWNER_TEST_NO_MAIN
#include "chrome9_owner_test.c"
#include "ciuki_gallium.h"
#include "cg_drm.h"

/* chrome9_owner_test.c replaced the host's <sys/mman.h> names with
 * ciuki/abi.h's; the harness's own mmap(2) calls and the Gallium module's
 * (host) protection bits use Linux's x86 values (asm-generic/mman-common.h). */
enum { L_PROT_NONE = 0, L_PROT_READ = 1, L_PROT_WRITE = 2, L_MAP_SHARED = 0x01, L_MAP_PRIVATE = 0x02,
       L_MAP_FIXED = 0x10, L_MAP_ANONYMOUS = 0x20 };
#define L_MAP_FAILED ((void *)-1)

/* ---- the client's render file and mappings ------------------------------------ */
static struct linuxdrm_file *e2e_file;
static struct ciuki_drm_info e2e_lease;
#define E2E_ALIASES 256
struct e2e_alias { bool live; struct linuxdrm_mapping *mapping; uint8_t *addr; uint64_t bytes; };
static struct e2e_alias e2e_aliases[E2E_ALIASES];
static unsigned e2e_maps, e2e_unmaps, e2e_map_pages_max;

/* The guest page behind a frame the module's fault handler reported. */
static int e2e_alias_pages(struct e2e_alias *a, int prot)
{
    uint32_t pages = linuxdrm_map_size(a->mapping);
    if (pages < (a->bytes + 4095) / 4096) return -EINVAL;
    pages = (uint32_t)((a->bytes + 4095) / 4096);
    struct linuxdrm_map_page *frames = calloc(pages, sizeof(*frames));
    if (!frames) return -ENOMEM;
    int e = linuxdrm_map_pages(a->mapping, 0, pages, frames);
    for (uint32_t i = 0; !e && i < pages; i++) {
        /* shmem pages of the layer's page service (no VRAM frame: the
         * owner's pool is not mapped, and lead decision D2 refuses one) */
        if (!frames[i].valid || !frames[i].ram || frames[i].frame < BUS_BASE ||
            frames[i].frame + 4096 > BUS_BASE + (uint64_t)DMA_PAGES * 4096 || (frames[i].frame & 4095)) {
            e = -EFAULT;
            break;
        }
        if (mmap(a->addr + (size_t)i * 4096, 4096, prot, L_MAP_SHARED | L_MAP_FIXED, dma_fd,
                 (off_t)(frames[i].frame - BUS_BASE)) == L_MAP_FAILED)
            e = -ENOMEM;
    }
    free(frames);
    if (!e && pages > e2e_map_pages_max) e2e_map_pages_max = pages;
    return e;
}

/* ---- the kernel channel (cm_display.ioctl) ------------------------------------- */
#define E2E_LOG 8192
static uint32_t e2e_req[E2E_LOG];
static int e2e_ret[E2E_LOG];
static unsigned e2e_nreq, e2e_failed;
static bool e2e_kernel_present = true;
static unsigned e2e_presents_asked, e2e_presents_done;
static struct cg_drm_present e2e_last_present;
/* What the driver asked the device for: the clear's fragment program
 * constant (chrome9_context.c chrome9_clear_gpu) and the COPY_RECTs. */
static unsigned e2e_fragment_programs, e2e_copy_rects;
/* the largest texture_count / triangle_count of a DRAW_FRAGMENT_PROGRAM,
 * the last textured one's first texture and its instructions */
static unsigned e2e_fp_textures, e2e_fp_triangles;
static struct drm_chrome9_fragment_texture_state e2e_fp_texture;
static struct drm_chrome9_fragment_instruction e2e_fp_code[DRM_CHROME9_FRAGMENT_MAX_INSTRUCTIONS];
static unsigned e2e_fp_code_count;
/* the last textured program's constants (IEEE single, four lanes each) */
static uint32_t e2e_fp_constants[DRM_CHROME9_FRAGMENT_MAX_CONSTANTS][4];
static unsigned e2e_fp_constant_count;
static uint32_t e2e_clear_constant[4];
static bool e2e_clear_seen;
static unsigned e2e_nr_count[256];

static int e2e_channel(void *opaque, unsigned request, void *argument, size_t bytes)
{
    (void)opaque;
    if (request == CG_DRM_IOCTL_PRESENT) {
        const struct cg_drm_present *pr = argument;
        CHECK_EQ(bytes, sizeof(*pr));
        e2e_presents_asked++;
        e2e_last_present = *pr;
        if (!e2e_kernel_present) return -ENOTTY;   /* drm_ioctl: a foreign request type */
        struct ciuki_drm_present r = { pr->handle, pr->offset, pr->pitch, pr->width, pr->height, pr->cpp };
        int e = hooked->present_bo(hooked->ctx, e2e_file, &r, &e2e_lease);
        if (!e) e2e_presents_done++;
        return e;
    }
    if (request == CG_DRM_IOCTL_UNMAP) {
        const struct cg_drm_unmap *u = argument;
        CHECK_EQ(bytes, sizeof(*u));
        for (unsigned i = 0; i < E2E_ALIASES; i++) {
            struct e2e_alias *a = &e2e_aliases[i];
            if (!a->live || a->addr != (uint8_t *)(uintptr_t)u->address || a->bytes != u->bytes) continue;
            CHECK_EQ(munmap(a->addr, (a->bytes + 4095) & ~4095ull), 0);
            int e = linuxdrm_unmap(a->mapping);
            a->live = false;
            e2e_unmaps++;
            return e;
        }
        return -EINVAL;
    }
    if (request == CG_DRM_IOCTL_MAP) {
        struct cg_drm_map *m = argument;
        CHECK_EQ(bytes, sizeof(*m));
        CHECK(m->prot == L_PROT_READ || m->prot == (L_PROT_READ | L_PROT_WRITE));
        struct e2e_alias *a = NULL;
        for (unsigned i = 0; i < E2E_ALIASES && !a; i++) if (!e2e_aliases[i].live) a = &e2e_aliases[i];
        if (!a || !m->bytes) return -ENOMEM;
        const void *space = NULL;
        struct linuxdrm_mapping *mapping = NULL;
        int e = linuxdrm_map(e2e_file, m->offset, m->bytes, (m->prot & L_PROT_WRITE) != 0, &mapping, &space);
        if (e) return e;
        size_t len = (m->bytes + 4095) & ~4095ull;
        uint8_t *addr = mmap(NULL, len, L_PROT_NONE, L_MAP_PRIVATE | L_MAP_ANONYMOUS, -1, 0);
        CHECK(addr != L_MAP_FAILED);
        *a = (struct e2e_alias){ true, mapping, addr, m->bytes };
        e = e2e_alias_pages(a, (int)m->prot);
        if (e) {
            munmap(addr, len);
            CHECK_EQ(linuxdrm_unmap(mapping), 0);
            a->live = false;
            return e;
        }
        m->address = (uintptr_t)addr;
        e2e_maps++;
        return 0;
    }
    uint8_t k[4096];
    if (bytes != _IOC_SIZE(request) || bytes > sizeof(k)) return -EINVAL;
    if (bytes) memcpy(k, argument, bytes);
    if (request == DRM_IOCTL_CHROME9_DRAW_FRAGMENT_PROGRAM) {
        const struct drm_chrome9_draw_fragment_program *f = argument;
        e2e_fragment_programs++;
        if (f->texture_count > e2e_fp_textures) e2e_fp_textures = f->texture_count;
        if (f->triangle_count > e2e_fp_triangles) e2e_fp_triangles = f->triangle_count;
        if (f->texture_count && f->textures_ptr && f->instructions_ptr &&
            f->instruction_count <= DRM_CHROME9_FRAGMENT_MAX_INSTRUCTIONS) {
            memcpy(&e2e_fp_texture, (const void *)(uintptr_t)f->textures_ptr, sizeof(e2e_fp_texture));
            memcpy(e2e_fp_code, (const void *)(uintptr_t)f->instructions_ptr,
                   f->instruction_count * sizeof(e2e_fp_code[0]));
            e2e_fp_code_count = f->instruction_count;
            e2e_fp_constant_count = 0;
            if (f->constants_ptr && f->constant_count <= DRM_CHROME9_FRAGMENT_MAX_CONSTANTS) {
                memcpy(e2e_fp_constants, (const void *)(uintptr_t)f->constants_ptr,
                       f->constant_count * sizeof(e2e_fp_constants[0]));
                e2e_fp_constant_count = f->constant_count;
            }
        }
        if (f->constant_count >= 1 && f->constants_ptr && !e2e_clear_seen) {
            memcpy(e2e_clear_constant, (const void *)(uintptr_t)f->constants_ptr, sizeof(e2e_clear_constant));
            e2e_clear_seen = true;
        }
    }
    if (request == DRM_IOCTL_CHROME9_COPY_RECT) e2e_copy_rects++;
    int r = linuxdrm_ioctl(e2e_file, request, bytes ? k : NULL, (uint32_t)bytes, (linuxdrm_u64)(uintptr_t)argument,
                           &USER);
    uint32_t out = linuxdrm_ioctl_out(chrome9_port_device(port), request, (uint32_t)bytes);
    if (out) memcpy(argument, k, out);
    if (e2e_nreq < E2E_LOG) { e2e_req[e2e_nreq] = request; e2e_ret[e2e_nreq] = r; }
    e2e_nreq++;
    e2e_nr_count[_IOC_NR(request) & 255]++;
    /* EINVAL/EOPNOTSUPP from COPY_RECT are the driver's probe of the
     * shortcut (it then draws the triangles); anything else is a failure. */
    if (r && !(request == DRM_IOCTL_CHROME9_COPY_RECT && (r == -EINVAL || r == -EOPNOTSUPP))) {
        e2e_failed++;
        fprintf(stderr, "e2e: request %#010x (nr %#x) -> %d\n", request, _IOC_NR(request), r);
    }
    return r;
}

/* The requests by number (DRM_COMMAND_BASE 0x40 + DRM_CHROME9_*), for a
 * failure's diagnosis. */
static void e2e_dump_requests(void)
{
    fprintf(stderr, "requests by nr:");
    for (unsigned nr = 0; nr < 256; nr++)
        if (e2e_nr_count[nr]) fprintf(stderr, " %#x:%u", nr, e2e_nr_count[nr]);
    fprintf(stderr, "; presents %u/%u, fragment programs %u, COPY_RECT %u, model blits %u\n", e2e_presents_done,
            e2e_presents_asked, e2e_fragment_programs, e2e_copy_rects, M.blits);
}

/* ---- GL --------------------------------------------------------------------------- */
typedef unsigned int GLenum_;
static void (*glClearColor_)(float, float, float, float);
static void (*glClear_)(unsigned);
static void (*glFinish_)(void);
static const unsigned char *(*glGetString_)(GLenum_);
static GLenum_ (*glGetError_)(void);
static void (*glBegin_)(GLenum_);
static void (*glEnd_)(void);
static void (*glColor3f_)(float, float, float);
static void (*glVertex2f_)(float, float);
static void (*glTexCoord2f_)(float, float);
static void (*glGenTextures_)(int, unsigned *);
static void (*glDeleteTextures_)(int, const unsigned *);
static void (*glBindTexture_)(GLenum_, unsigned);
static void (*glTexImage2D_)(GLenum_, int, int, int, int, int, GLenum_, GLenum_, const void *);
static void (*glTexParameteri_)(GLenum_, GLenum_, int);
static void (*glTexEnvi_)(GLenum_, GLenum_, int);
static void (*glEnable_)(GLenum_);
/* OpenGL 2.0 */
static unsigned (*glCreateShader_)(GLenum_);
static void (*glShaderSource_)(unsigned, int, const char *const *, const int *);
static void (*glCompileShader_)(unsigned);
static void (*glGetShaderiv_)(unsigned, GLenum_, int *);
static void (*glGetShaderInfoLog_)(unsigned, int, int *, char *);
static unsigned (*glCreateProgram_)(void);
static void (*glAttachShader_)(unsigned, unsigned);
static void (*glBindAttribLocation_)(unsigned, unsigned, const char *);
static void (*glLinkProgram_)(unsigned);
static void (*glGetProgramiv_)(unsigned, GLenum_, int *);
static void (*glGetProgramInfoLog_)(unsigned, int, int *, char *);
static void (*glUseProgram_)(unsigned);
static int (*glGetUniformLocation_)(unsigned, const char *);
static void (*glUniform1i_)(int, int);
static void (*glUniform4f_)(int, float, float, float, float);
static void (*glVertexAttribPointer_)(unsigned, int, GLenum_, unsigned char, int, const void *);
static void (*glEnableVertexAttribArray_)(unsigned);
static void (*glDrawArrays_)(GLenum_, int, int);
static void (*glDeleteShader_)(unsigned);
static void (*glDeleteProgram_)(unsigned);
static void load_gl(void)
{
#define L(v, n) do { *(void **)&v = cm_get_proc(n); CHECK(v); } while (0)
    L(glClearColor_, "glClearColor"); L(glClear_, "glClear"); L(glFinish_, "glFinish");
    L(glGetString_, "glGetString"); L(glGetError_, "glGetError"); L(glBegin_, "glBegin"); L(glEnd_, "glEnd");
    L(glColor3f_, "glColor3f"); L(glVertex2f_, "glVertex2f"); L(glTexCoord2f_, "glTexCoord2f");
    L(glGenTextures_, "glGenTextures"); L(glDeleteTextures_, "glDeleteTextures"); L(glBindTexture_, "glBindTexture");
    L(glTexImage2D_, "glTexImage2D"); L(glTexParameteri_, "glTexParameteri"); L(glTexEnvi_, "glTexEnvi");
    L(glEnable_, "glEnable");
    L(glCreateShader_, "glCreateShader"); L(glShaderSource_, "glShaderSource"); L(glCompileShader_, "glCompileShader");
    L(glGetShaderiv_, "glGetShaderiv"); L(glGetShaderInfoLog_, "glGetShaderInfoLog");
    L(glCreateProgram_, "glCreateProgram"); L(glAttachShader_, "glAttachShader");
    L(glBindAttribLocation_, "glBindAttribLocation"); L(glLinkProgram_, "glLinkProgram");
    L(glGetProgramiv_, "glGetProgramiv"); L(glGetProgramInfoLog_, "glGetProgramInfoLog");
    L(glUseProgram_, "glUseProgram"); L(glGetUniformLocation_, "glGetUniformLocation"); L(glUniform1i_, "glUniform1i");
    L(glUniform4f_, "glUniform4f");
    L(glVertexAttribPointer_, "glVertexAttribPointer"); L(glEnableVertexAttribArray_, "glEnableVertexAttribArray");
    L(glDrawArrays_, "glDrawArrays"); L(glDeleteShader_, "glDeleteShader"); L(glDeleteProgram_, "glDeleteProgram");
#undef L
}
/* Khronos gl.h / glext.h values */
#define GL_COLOR_BUFFER_BIT 0x00004000u
#define GL_DEPTH_BUFFER_BIT 0x00000100u
#define GL_TRIANGLES 0x0004u
#define GL_QUADS 0x0007u
#define GL_VENDOR 0x1F00u
#define GL_RENDERER 0x1F01u
#define GL_VERSION 0x1F02u
#define GL_TEXTURE_2D 0x0DE1u
#define GL_RGBA8 0x8058u
#define GL_BGRA 0x80E1u
#define GL_UNSIGNED_INT_8_8_8_8_REV 0x8367u
#define GL_TEXTURE_MAG_FILTER 0x2800u
#define GL_TEXTURE_MIN_FILTER 0x2801u
#define GL_NEAREST 0x2600u
#define GL_TEXTURE_ENV 0x2300u
#define GL_TEXTURE_ENV_MODE 0x2200u
#define GL_REPLACE 0x1E01u
#define GL_FLOAT 0x1406u
#define GL_FRAGMENT_SHADER 0x8B30u
#define GL_VERTEX_SHADER 0x8B31u
#define GL_COMPILE_STATUS 0x8B81u
#define GL_LINK_STATUS 0x8B82u

/* glamor's texture copy (xserver glamor/glamor_copy.c glamor_copy_program,
 * glamor_core.c glamor_init_finish_access_shaders: a vec2 varying sampled
 * unprojected, gl_FragColor = texture2D(sampler, source_texture)), the
 * shape the driver classifies as CHROME9_FS_TEXTURE_REPLACE
 * (chrome9_context.c chrome9_fs_is_texture: one coordinate source,
 * VARYING_SLOT_VAR0) and submits as a textured triangle batch. */
static const char e2e_vs[] =
    "attribute vec4 position;\n"
    "attribute vec2 texcoord;\n"
    "varying vec2 source_texture;\n"
    "void main() { gl_Position = position; source_texture = texcoord; }\n";
static const char e2e_fs[] =
    "uniform sampler2D sampler;\n"
    "varying vec2 source_texture;\n"
    "void main() { gl_FragColor = texture2D(sampler, source_texture); }\n";

/* Control flow, as applications write it (fx-chromeh6 part 4, the
 * 21.3.9/26.2.2 class audit): a branch on a varying around a texture fetch,
 * which the driver flattens (chrome9_specialise.c chrome9_nir_flatten_ifs:
 * nir_opt_peephole_select with expensive ALU and texture allowed, a bcsel
 * the back-port creates); a loop whose bound is a uniform, which becomes
 * constant when the driver inlines it (chrome9_nir_inline_uniforms) and
 * whose header carries a phi with a constant loop-carried value, the
 * initial-break peel of nir_opt_loop (chrome9_fold_after_inline). Its
 * inputs take the paths that only run on 21.3.9's unlowered IO
 * (chrome9_context.c chrome9_fs_assign_varyings and
 * chrome9_fs_pack_varyings): gl_TexCoord[0] and a user varying at the same
 * index n = 0 (TEX0 and VAR0), and a vec3 beside a vec2. */
static const char e2e_flow_vs[] =
    "attribute vec4 position;\n"
    "attribute vec2 texcoord;\n"
    "varying vec3 tint;\n"
    "varying vec2 nudge;\n"
    "void main() {\n"
    "  gl_Position = position;\n"
    "  gl_TexCoord[0] = vec4(texcoord, 0.0, 1.0);\n"
    "  tint = vec3(texcoord, position.x * 0.5 + 0.5);\n"
    "  nudge = position.xy * 0.001;\n"
    "}\n";
static const char e2e_flow_fs[] =
    "uniform sampler2D sampler;\n"
    "uniform int count;\n"
    "varying vec3 tint;\n"
    "varying vec2 nudge;\n"
    "void main() {\n"
    "  vec4 c;\n"
    "  if (tint.z > 0.25) c = texture2D(sampler, gl_TexCoord[0].xy + nudge); else c = vec4(tint, 1.0);\n"
    "  float k = 1.0;\n"
    "  vec4 acc = vec4(0.0);\n"
    "  for (int i = 0; i < count; i++) { acc += c * k; k = 0.5; }\n"
    "  gl_FragColor = acc;\n"
    "}\n";

/* fx-chromeh6 part 5 (lead decision F3): a uniform vec4 of which only .zw
 * is read. With lower_uniforms_to_ubo and no native integers the state
 * tracker loads it with load_ubo_vec4 (component 0, four lanes); the
 * driver's fixpoint (chrome9_context.c chrome9_fs_prepare_semantic_nir,
 * nir_opt_shrink_vectors(nir, true)) runs the ported 26.2.2 pass, which
 * trims the load to two lanes from component 2 and reswizzles its uses
 * (26.2.2 nir_opt_shrink_vectors.c:81-155; 21.3.9's pass of the same name
 * leaves it whole). The driver reads the component index
 * (chrome9_ps_ubo_load), so the program must read u's .z and .w. */
static const char e2e_uniform_fs[] =
    "uniform sampler2D sampler;\n"
    "uniform int count;\n"
    "uniform vec4 u;\n"
    "varying vec3 tint;\n"
    "varying vec2 nudge;\n"
    "void main() {\n"
    "  vec4 c = texture2D(sampler, gl_TexCoord[0].xy + nudge);\n"
    "  gl_FragColor = vec4(u.zw, c.x, tint.x) * float(count);\n"
    "}\n";

static unsigned e2e_shader(GLenum_ kind, const char *source)
{
    unsigned sh = glCreateShader_(kind);
    int ok = 0;
    char log[512] = "";
    CHECK(sh);
    glShaderSource_(sh, 1, &source, NULL);
    glCompileShader_(sh);
    glGetShaderiv_(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        glGetShaderInfoLog_(sh, (int)sizeof(log), NULL, log);
        fprintf(stderr, "shader: %s\n", log);
    }
    CHECK(ok);
    return sh;
}

/* ---- scenarios ---------------------------------------------------------------------- */
enum { EW = 64, EH = 48, PLANE_PITCH = EW * 4 + 64, PLANE_FRONT = 4096 };
static uint32_t texel(unsigned x, unsigned y) { return 0xff000000u | (pattern(x, y, 7) & 0xffffffu); }

enum e2e_mode { E2E_CLEAR, E2E_TEXTURE, E2E_TEXTURE_FF, E2E_FLOW, E2E_UNIFORM };

static void e2e_scenario(const char *name, enum e2e_mode mode, bool kernel_present, bool window)
{
    const bool texture = mode != E2E_CLEAR, glamor = mode == E2E_TEXTURE, flow = mode == E2E_FLOW,
               uniform = mode == E2E_UNIFORM;
    e2e_kernel_present = kernel_present;
    setup();
    const struct accel_ops *ops = owner_start();
    CHECK(ops);
    check_presenting();
    attach_service();
    CHECK(hooked && hooked->layout && hooked->present_bo && hooked->present_window_bo);
    /* the client's lease: the registered owner's layout (adapter.c ld_open) */
    struct ciuki_w32_render3d_args la = { .kind = CIUKI_DRM_OPEN, .width = EW, .height = EH, .format = 32,
                                          .levels = texture ? 0 : 24, .generation = owner_fb.generation };
    CHECK_EQ(hooked->layout(hooked->ctx, &service, &la, &e2e_lease), 0);
    CHECK(e2e_lease.driver == CG_FAMILY_CHROME9 && e2e_lease.chipset == 0x7122u);
    /* a 24-bit depth request is granted the driver's Z16 (chrome9_owner.c layout) */
    CHECK_EQ(e2e_lease.depth_bits, texture ? 0u : 16u);
    /* its render file, as adapter.c opens the lease holder's (pid 0, render) */
    CHECK_EQ(linuxdrm_open(chrome9_port_device(port), 0, 1, &e2e_file), 0);
    struct kms_fb front = lent_fb();
    kms_fill(&front, 0, 0, owner_fb.width, owner_fb.height, 3);

    /* The display: the lease's size, XRGB/ARGB8888, a CPU plane with guard
     * bytes for the readback present. */
    size_t plane_bytes = PLANE_FRONT + (size_t)PLANE_PITCH * EH + 4096;
    uint8_t *plane = malloc(plane_bytes);
    CHECK(plane);
    memset(plane, 0xA5, plane_bytes);
    struct cm_display d;
    memset(&d, 0, sizeof(d));
    d.driver = CG_FAMILY_CHROME9;
    d.chipset = e2e_lease.chipset;
    d.width = EW; d.height = EH;
    d.color_bits = 32; d.alpha_bits = 8;
    d.depth_bits = e2e_lease.depth_bits; d.stencil_bits = d.depth_bits == 24 ? 8 : 0;
    d.double_buffer = 1;
    d.framebuffer = plane; d.framebuffer_bytes = (uint32_t)plane_bytes;
    d.front = PLANE_FRONT; d.color_pitch = PLANE_PITCH;
    d.ioctl = e2e_channel;

    struct cm_context *ctx = cm_create(&d, NULL);
    if (!ctx)
        for (unsigned i = 0; i < e2e_nreq && i < E2E_LOG; i++)
            fprintf(stderr, "   req %u: %#010x nr %#x -> %d\n", i, e2e_req[i], _IOC_NR(e2e_req[i]), e2e_ret[i]);
    CHECK(ctx);
    load_gl();
    const char *renderer = (const char *)glGetString_(GL_RENDERER);
    const char *vendor = (const char *)glGetString_(GL_VENDOR);
    const char *version = (const char *)glGetString_(GL_VERSION);
    CHECK(renderer && vendor && version);
    unsigned create_reqs = e2e_nreq;
    printf("  screen: vendor \"%s\", renderer \"%s\", GL \"%s\": %u kernel requests, %u client maps\n", vendor,
           renderer, version, create_reqs, e2e_maps);
    struct chrome9_port_stats ps0;
    stats(&ps0);
    unsigned blits0 = M.blits;
    unsigned tex = 0, program = 0;
    uint32_t *texels = NULL;
    if (!texture) {
        /* (1) a clear and a triangle */
        glClearColor_(1.0f, 0.25f, 0.0f, 1.0f);
        glClear_(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glBegin_(GL_TRIANGLES);
        glColor3f_(0, 1, 0); glVertex2f_(-0.5f, -0.5f);
        glColor3f_(0, 1, 0); glVertex2f_(0.5f, -0.5f);
        glColor3f_(0, 1, 0); glVertex2f_(0.0f, 0.5f);
        glEnd_();
    } else {
        /* (1) a texture the window's size, drawn 1:1 with nearest
         * filtering, unblended */
        texels = malloc((size_t)EW * EH * 4);
        CHECK(texels);
        for (unsigned y = 0; y < EH; y++)
            for (unsigned x = 0; x < EW; x++) texels[(size_t)y * EW + x] = texel(x, y);
        glGenTextures_(1, &tex);
        glBindTexture_(GL_TEXTURE_2D, tex);
        glTexImage2D_(GL_TEXTURE_2D, 0, (int)GL_RGBA8, EW, EH, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, texels);
        glTexParameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (int)GL_NEAREST);
        glTexParameteri_(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (int)GL_NEAREST);
        if (glamor || flow || uniform) {
            /* glamor's copy program (or the control-flow or uniform
             * program), two triangles */
            static const float quad[6][4] = { { -1, -1, 0, 0 }, { 1, -1, 1, 0 }, { 1, 1, 1, 1 },
                                              { -1, -1, 0, 0 }, { 1, 1, 1, 1 }, { -1, 1, 0, 1 } };
            unsigned vs = e2e_shader(GL_VERTEX_SHADER, flow || uniform ? e2e_flow_vs : e2e_vs),
                     fs = e2e_shader(GL_FRAGMENT_SHADER, uniform ? e2e_uniform_fs : flow ? e2e_flow_fs : e2e_fs);
            int ok = 0;
            char log[512] = "";
            program = glCreateProgram_();
            CHECK(program);
            glAttachShader_(program, vs);
            glAttachShader_(program, fs);
            glBindAttribLocation_(program, 0, "position");
            glBindAttribLocation_(program, 1, "texcoord");
            glLinkProgram_(program);
            glGetProgramiv_(program, GL_LINK_STATUS, &ok);
            if (!ok) {
                glGetProgramInfoLog_(program, (int)sizeof(log), NULL, log);
                fprintf(stderr, "program: %s\n", log);
            }
            CHECK(ok);
            glDeleteShader_(vs);
            glDeleteShader_(fs);
            glUseProgram_(program);
            glUniform1i_(glGetUniformLocation_(program, "sampler"), 0);
            if (flow || uniform) {
                int count = glGetUniformLocation_(program, "count");
                CHECK(count >= 0);
                glUniform1i_(count, 3);
            }
            if (uniform) {
                int u = glGetUniformLocation_(program, "u");
                CHECK(u >= 0);
                glUniform4f_(u, 0.25f, 0.5f, 0.75f, 1.0f);
            }
            glVertexAttribPointer_(0, 2, GL_FLOAT, 0, sizeof(quad[0]), &quad[0][0]);
            glVertexAttribPointer_(1, 2, GL_FLOAT, 0, sizeof(quad[0]), &quad[0][2]);
            glEnableVertexAttribArray_(0);
            glEnableVertexAttribArray_(1);
            glDrawArrays_(GL_TRIANGLES, 0, 6);
        } else {
            /* the fixed-function REPLACE quad: Mesa's ff fragment shader
             * samples with a projector (21.3.9 ff_fragment_shader.cpp,
             * 26.2.2 ff_fragment_shader.c load_texture), a shape the driver
             * classifies to no app-shaped key; it runs the compiled program
             * through DRAW_FRAGMENT_PROGRAM with the texture bound */
            glTexEnvi_(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (int)GL_REPLACE);
            glEnable_(GL_TEXTURE_2D);
            glBegin_(GL_QUADS);
            glTexCoord2f_(0, 0); glVertex2f_(-1, -1);
            glTexCoord2f_(1, 0); glVertex2f_(1, -1);
            glTexCoord2f_(1, 1); glVertex2f_(1, 1);
            glTexCoord2f_(0, 1); glVertex2f_(-1, 1);
            glEnd_();
        }
    }
    CHECK_EQ(glGetError_(), 0);
    unsigned before_swap = e2e_presents_asked;
    CHECK_EQ(cm_swap(ctx), 0);
    glFinish_();
    CHECK_EQ(cm_finish(ctx), 0);
    CHECK_EQ(e2e_failed, 0);
    CHECK(e2e_presents_asked > before_swap);
    CHECK_EQ(e2e_last_present.width, EW);
    CHECK_EQ(e2e_last_present.height, EH);
    CHECK_EQ(e2e_last_present.cpp, 4);
    struct chrome9_owner_stats os;
    owner_stats(&os);
    struct chrome9_port_stats ps1;
    stats(&ps1);
    /* The frame the client presented: the bytes of its colour object
     * (linuxdrm_bo_vmap, the module's shmem view: the CPU's), after the
     * owner's PRESENT read them under the driver's CPU access rule. */
    struct linuxdrm_bo_view view = {0};
    CHECK_EQ(linuxdrm_bo_vmap(e2e_file, e2e_last_present.handle, &view), 0);
    CHECK(view.pixels && view.bytes >= (uint64_t)e2e_last_present.offset +
          (uint64_t)(EH - 1) * e2e_last_present.pitch + EW * 4u);
    const uint8_t *colour = (const uint8_t *)view.pixels + e2e_last_present.offset;
    unsigned compared = 0;
    for (unsigned y = 0; y < EH; y++)
        for (unsigned x = 0; x < EW; x++) {
            uint32_t c = ((const uint32_t *)(colour + (size_t)y * e2e_last_present.pitch))[x];
            const uint32_t *shown = kernel_present ? kms_px(&front, x, y)
                : (const uint32_t *)(plane + PLANE_FRONT + (size_t)y * PLANE_PITCH) + x;
            if ((*shown & 0xffffffu) != (c & 0xffffffu)) {
                fprintf(stderr, "pixel %u,%u shown %08x, colour object %08x\n", x, y, *shown, c);
                CHECK(0);
            }
            compared++;
        }
    if (kernel_present) {
        CHECK(e2e_presents_done == e2e_presents_asked && os.presents >= 1 && !os.present_failures && !os.lost);
        for (unsigned y = 0; y < EH + 8; y++)                  /* nothing outside the lease's rectangle */
            for (unsigned x = (y < EH ? EW : 0); x < EW + 8; x++) CHECK_EQ(*kms_px(&front, x, y), pattern(x, y, 3));
        for (size_t i = 0; i < plane_bytes; i++) CHECK(plane[i] == 0xA5);   /* the CPU plane untouched */
    } else {
        CHECK(!e2e_presents_done && !os.presents);
        for (size_t i = 0; i < PLANE_FRONT; i++) CHECK(plane[i] == 0xA5);
        for (unsigned y = 0; y < EH; y++)
            for (unsigned x = EW * 4; x < PLANE_PITCH; x++) CHECK(plane[PLANE_FRONT + (size_t)y * PLANE_PITCH + x] == 0xA5);
        for (unsigned y = 0; y < owner_fb.height; y += 7)
            for (unsigned x = 0; x < owner_fb.width; x += 5) CHECK_EQ(*kms_px(&front, x, y), pattern(x, y, 3));
    }
    if (texture) {
        /* The quad's two triangles went to the 3D engine as one fragment
         * program with the texture: DRAW_FRAGMENT_PROGRAM (the kernel
         * advertises DRM_CHROME9_CAP_DRAW_FRAGMENT_PROGRAM, so the driver
         * takes it before the fixed textured batch and its COPY_RECT,
         * chrome9_draw.c chrome9_use_generic_fragment_program), decoded and
         * verified by the model (which rasterizes no triangle). */
        bool tex_op = false;
        for (unsigned i = 0; i < e2e_fp_code_count; i++) {
            const struct drm_chrome9_fragment_instruction *in = &e2e_fp_code[i];
            if (in->op != DRM_CHROME9_FRAGMENT_OP_TEX || in->sampler) continue;
            /* glamor's sample: coordinate set 0 (VARYING 0) .xy, as is */
            tex_op |= !glamor || (in->src[0].file == DRM_CHROME9_FRAGMENT_FILE_VARYING && !in->src[0].index &&
                                  in->src[0].swizzle[0] == DRM_CHROME9_FRAGMENT_SWIZZLE_X &&
                                  in->src[0].swizzle[1] == DRM_CHROME9_FRAGMENT_SWIZZLE_Y);
        }
        /* uniform-zw: a constant source whose first two lanes are u.z and
         * u.w (0.75 and 1.0; u.x and u.y are 0.25 and 0.5) */
        bool zw = !uniform;
        for (unsigned i = 0; i < e2e_fp_code_count && !zw; i++)
            for (unsigned s = 0; s < 3 && !zw; s++) {
                const struct drm_chrome9_fragment_source *src = &e2e_fp_code[i].src[s];
                if (src->file != DRM_CHROME9_FRAGMENT_FILE_CONSTANT || src->index >= e2e_fp_constant_count ||
                    src->swizzle[0] > DRM_CHROME9_FRAGMENT_SWIZZLE_W ||
                    src->swizzle[1] > DRM_CHROME9_FRAGMENT_SWIZZLE_W)
                    continue;
                float lane[2];
                memcpy(&lane[0], &e2e_fp_constants[src->index][src->swizzle[0]], 4);
                memcpy(&lane[1], &e2e_fp_constants[src->index][src->swizzle[1]], 4);
                zw = lane[0] == 0.75f && lane[1] == 1.0f;
            }
        if (!zw) {
            fprintf(stderr, "uniform-zw: no constant source reads u.zw (%u instructions, %u constants)\n",
                    e2e_fp_code_count, e2e_fp_constant_count);
            for (unsigned i = 0; i < e2e_fp_code_count; i++)
                for (unsigned s = 0; s < 3; s++)
                    if (e2e_fp_code[i].src[s].file == DRM_CHROME9_FRAGMENT_FILE_CONSTANT)
                        fprintf(stderr, "  %u.%u op %u constant %u swizzle %u%u%u%u\n", i, s, e2e_fp_code[i].op,
                                e2e_fp_code[i].src[s].index, e2e_fp_code[i].src[s].swizzle[0],
                                e2e_fp_code[i].src[s].swizzle[1], e2e_fp_code[i].src[s].swizzle[2],
                                e2e_fp_code[i].src[s].swizzle[3]);
            CHECK(0);
        }
        const struct drm_chrome9_fragment_texture_state *t = &e2e_fp_texture;
        if (!(e2e_fragment_programs >= 1 && e2e_fp_textures >= 1 && e2e_fp_triangles >= 2 && !e2e_copy_rects &&
              tex_op && t->handle && t->width == EW && t->height == EH &&
              t->format == DRM_CHROME9_TEXTURE_FORMAT_BGRA8888 &&
              t->min_filter == DRM_CHROME9_TEXTURE_FILTER_NEAREST &&
              t->mag_filter == DRM_CHROME9_TEXTURE_FILTER_NEAREST && t->level_pitch[0] >= EW * 4u)) {
            fprintf(stderr, "program: %u instructions, tex op %d; texture handle %u %ux%u format %u filters %u/%u "
                    "pitch %u\n", e2e_fp_code_count, tex_op, t->handle, t->width, t->height, t->format,
                    t->min_filter, t->mag_filter, t->level_pitch[0]);
            e2e_dump_requests();
            CHECK(0);
        }
        /* The texture object the program names holds the texels: the
         * upload went through the module's mmap and fault handler
         * (CG_DRM_IOCTL_MAP); its bytes as the module sees them, linear or
         * (FRAGMENT_TEXTURE_FLAG_TILED, chrome9_drm.h) in 32-byte x 8-row
         * tiles of 256 bytes left to right across the pitch
         * (chrome9_resource.h chrome9_tiled_copy). */
        const bool tiled = t->flags & DRM_CHROME9_FRAGMENT_TEXTURE_FLAG_TILED;
        struct linuxdrm_bo_view tv = {0};
        CHECK_EQ(linuxdrm_bo_vmap(e2e_file, t->handle, &tv), 0);
        CHECK(tv.pixels && tv.bytes >= (uint64_t)t->level_offset[0] + (uint64_t)((EH + 7) & ~7) * t->level_pitch[0]);
        CHECK(!tiled || t->level_pitch[0] % 32 == 0);
        for (unsigned y = 0; y < EH; y++)
            for (unsigned x = 0; x < EW; x++) {
                const size_t at = t->level_offset[0] +
                                  (tiled ? (size_t)(y >> 3) * t->level_pitch[0] * 8 + (x * 4 >> 5) * 256 +
                                               (y & 7) * 32 + (x * 4 & 31)
                                         : (size_t)y * t->level_pitch[0] + x * 4);
                uint32_t v;
                memcpy(&v, (const uint8_t *)tv.pixels + at, 4);
                if (v != texel(x, y)) {
                    fprintf(stderr, "texture %u,%u = %08x, texel %08x (offset %u, pitch %u, %s, %llu bytes)\n", x,
                            y, v, texel(x, y), t->level_offset[0], t->level_pitch[0], tiled ? "tiled" : "linear",
                            (unsigned long long)tv.bytes);
                    CHECK(0);
                }
            }
        CHECK_EQ(linuxdrm_bo_vunmap(e2e_file, &tv), 0);
    } else {
        /* the clear went to the 3D engine with the colour as its constant
         * (IEEE single: 1.0, 0.25, 0.0, 1.0) */
        CHECK(e2e_clear_seen && e2e_fragment_programs >= 1);
        float c[4];
        memcpy(c, e2e_clear_constant, sizeof(c));
        CHECK(c[0] == 1.0f && c[1] == 0.25f && c[2] == 0.0f && c[3] == 1.0f);
    }
    unsigned window_boxes = 0;
    if (window) {
        /* The window present of the object the adapter holds (adapter.c
         * records it at PRESENT): two boxes at (100, 50) of the screen. */
        struct drm_gem_object *obj = NULL;
        CHECK_EQ(linuxdrm_bo_hold(e2e_file, e2e_last_present.handle, &obj), 0);
        struct ciuki_drm_present r = { e2e_last_present.handle, e2e_last_present.offset, e2e_last_present.pitch,
                                       EW, EH, 4 };
        const uint32_t rect[2][6] = { { 0, 0, 100, 50, 32, 48 }, { 32, 10, 132, 60, 32, 10 } };
        kms_fill(&front, 0, 0, owner_fb.width, owner_fb.height, 5);
        unsigned reads = ps1.cpu_reads;
        CHECK_EQ(hooked->present_window_bo(hooked->ctx, e2e_file, obj, &r, &e2e_lease, &owner_fb, rect, 2), 0);
        for (unsigned y = 40; y < 110; y++)
            for (unsigned x = 90; x < 180; x++) {
                bool in0 = x >= 100 && x < 132 && y >= 50 && y < 98, in1 = x >= 132 && x < 164 && y >= 60 && y < 70;
                uint32_t want = in0 || in1 ? ((const uint32_t *)(colour + (size_t)(y - 50) *
                                                                  e2e_last_present.pitch))[x - 100]
                                           : pattern(x, y, 5);
                CHECK_EQ(*kms_px(&front, x, y) & 0xffffffu, want & 0xffffffu);
                window_boxes += in0 || in1;
            }
        struct chrome9_port_stats ps2;
        stats(&ps2);
        CHECK_EQ(ps2.cpu_reads, reads + 1);
        linuxdrm_bo_put(e2e_file, obj);
        owner_stats(&os);
        CHECK(os.window_presents == 1 && !os.present_failures);
    }
    CHECK_EQ(linuxdrm_bo_vunmap(e2e_file, &view), 0);
    unsigned frame_reqs = e2e_nreq - create_reqs;

    /* (2) teardown: the context, the module's objects, every mapping */
    if (program) glDeleteProgram_(program);
    if (tex) glDeleteTextures_(1, &tex);
    free(texels);
    cm_destroy(ctx);
    cm_platform_shutdown();
    unsigned leftover = 0;
    for (unsigned i = 0; i < E2E_ALIASES; i++) leftover += e2e_aliases[i].live;
    CHECK_EQ(leftover, 0);
    CHECK_EQ(e2e_maps, e2e_unmaps);
    CHECK_EQ(revocations, 0);   /* no live client mapping was revoked under the client */
    CHECK_EQ(linuxdrm_close(e2e_file), 0);
    e2e_file = NULL;
    CHECK_EQ(M.violations, 0);
    CHECK_EQ(M.shadow_stale_reads, 0);
    owner_stats(&os);
    CHECK(!os.lost && !service.quarantined);
    stop_ok(ops);                 /* the owner's stop order; no heap block, DMA page or vmap left */
    free(plane);
    printf("PASS e2e-%s: Mesa 26.2.2 Chrome9 driver on the CiukiOS Gallium 21.3.9 core (%s) and the Chrome9 module "
           "bound by the display owner: %u kernel requests to create the screen and context, %u for the frame "
           "(%u fragment programs, %u COPY_RECT, %u model BitBLTs), %u client maps (largest %u pages, all "
           "unmapped); %u presents (%s): %u pixels equal to the client's colour object; %s; %u window pixels "
           "from the held object; teardown: owner stopped, no mapping, heap block or DMA page left\n",
           name, renderer, create_reqs, frame_reqs, e2e_fragment_programs, e2e_copy_rects, M.blits - blits0,
           e2e_maps, e2e_map_pages_max, e2e_presents_asked,
           kernel_present ? "the owner's present_bo: GEM_CPU_ACCESS, then the rows into the DDX's front"
                          : "kernel -ENOTTY, the driver's transfer readback into the client plane",
           compared,
           !texture ? "the clear's constant 1.0/0.25/0.0/1.0 in its fragment program"
           : glamor ? "glamor's copy program classified TEXTURE_REPLACE: TEX of coordinate set 0 with the 64x48 "
                      "BGRA8888 nearest texture, whose object holds every texel (tiled or linear)"
           : flow   ? "a program with a varying branch around a texture fetch (flattened to a bcsel), a "
                      "uniform-bounded loop (inlined bound 3, initial-break peel), TEX0 and VAR0 read together and "
                      "a vec3 beside a vec2, compiled to one fragment program with TEX of the 64x48 BGRA8888 "
                      "nearest texture, whose object holds every texel"
           : uniform ? "a uniform vec4 read as .zw (its load_ubo_vec4 trimmed to component 2 by the ported 26.2.2 "
                       "nir_opt_shrink_vectors) compiled to one fragment program reading u.zw = 0.75/1.0 from its "
                       "constants, with TEX of the 64x48 BGRA8888 nearest texture, whose object holds every texel"
                    : "the fixed-function REPLACE program (projected sample) with the 64x48 BGRA8888 nearest "
                      "texture, whose object holds every texel",
           window_boxes);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s clear|texture|texture-readback|texture-ff|window|flow|uniform-zw\n", argv[0]);
        return 2;
    }
    verbose = getenv("E2E_VERBOSE") != NULL;
    model_boot();
    guest_init();
    if (!strcmp(argv[1], "clear")) e2e_scenario("clear", E2E_CLEAR, true, false);
    else if (!strcmp(argv[1], "texture")) e2e_scenario("texture", E2E_TEXTURE, true, false);
    else if (!strcmp(argv[1], "texture-readback")) e2e_scenario("texture-readback", E2E_TEXTURE, false, false);
    else if (!strcmp(argv[1], "texture-ff")) e2e_scenario("texture-ff", E2E_TEXTURE_FF, true, false);
    else if (!strcmp(argv[1], "window")) e2e_scenario("window", E2E_TEXTURE, true, true);
    else if (!strcmp(argv[1], "flow")) e2e_scenario("flow", E2E_FLOW, true, false);
    else if (!strcmp(argv[1], "uniform-zw")) e2e_scenario("uniform-zw", E2E_UNIFORM, true, false);
    else { fprintf(stderr, "unknown scenario %s\n", argv[1]); return 2; }
    CHECK_EQ(M.shadow_live, 0);
    free(M.shadow);
    free(M.vram);
    return 0;
}
