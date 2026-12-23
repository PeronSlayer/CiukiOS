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
 * command stream (decode, GART, fences), but rasterizes no triangle. A GL
 * draw is checked by what the client sent and the kernel accepted, and
 * (fx-chromeh6 part 6, review r1 finding 2) by the reference evaluator
 * chrome9_fragment_ref.h: every DRAW_FRAGMENT_PROGRAM the kernel accepts is
 * executed from its decoded record, vertices, program, constants and
 * texture state when the model reaches the job (before retirement hands
 * the objects back to the CPU), writing the destination through the GART
 * as the GPU does (plain pages behind the CPU cache, snooped pages the CPU
 * view), and every presented pixel is compared with the value GL defines
 * for the scenario (a texel, a formula or the clear colour). Checked
 * further: "clear" the constant of the clear's fragment program; "texture" a
 * screen-aligned nearest quad of a texture the window's size drawn with
 * glamor's copy program (xserver glamor_copy.c), which the driver
 * classifies TEXTURE_REPLACE and, with DRM_CHROME9_CAP_DRAW_FRAGMENT_PROGRAM,
 * submits as one fragment program with the texture (chrome9_draw.c
 * chrome9_use_generic_fragment_program; its textured batch and COPY_RECT
 * serve kernels without that capability), whose object must hold every
 * texel; "texture-ff" the same quad with fixed-function REPLACE (a projected
 * sample); "uniform-zw" (fx-chromeh6 part 5) a uniform vec4 read only as
 * .zw, whose load the ported 26.2.2 nir_opt_shrink_vectors trims to its
 * leading components, the constant the program reads checked by value;
 * "flow" the decoded program's shape (its flattened branch, the unrolled
 * loop, the varyings it reads); "point", "sprite", "line", "clip", "sincos"
 * and "proxy" (part 6, review r1 finding 4) the core patches 0002-0007 the
 * Chrome9 driver relies on, each by the stream or answer its patch changes
 * (test_gallium_chrome9_e2e.py --controls reverts each and must see the
 * check fail); (part 7, review r2 findings 1 and 5) "sincos-glsl" the GLSL
 * path that hands 0005's lower_sincos rule a constant argument, and "pack"
 * a texture coordinate built from lanes of two varyings, which the driver's
 * varying packer (chrome9_fs_pack_varyings) must regroup into one. Every
 * presented pixel also equals the client's colour object, read under the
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
/* The address space of the client's mappings (linuxdrm_map's answer). */
static const void *e2e_client_space;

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

/* ---- the reference evaluator (fx-chromeh6 part 6) ------------------------------ *
 * chrome9_fragment_ref.h does the 3D work of every DRAW_FRAGMENT_PROGRAM
 * the kernel submitted, when the model's reader reaches the target that
 * follows it (M.reached_target: the draw's commands have executed and the
 * job has not retired, so the kernel's hand-back of written objects to the
 * CPU, chrome9_fragment_job_finish_locked, comes after it, as on the
 * device). The bytes it reads and writes are the GPU's: each page of the
 * draw's objects is resolved before the call (linuxdrm_bo_vmap: the guest
 * pages, cpu_to_bus) and reached through the GART entry the kernel bound
 * for it (the model's translation, M.tlb as of the last flush); a plain
 * entry reaches memory behind the CPU cache (texel reads through c9m_dram,
 * which counts a line the CPU wrote without CLFLUSH as a stale read;
 * writes into the model's memory, which the CPU sees only after a CLFLUSH
 * of the line), a snooped one (bit 25) the CPU's view. */
#include "chrome9_fragment_ref.h"
#define E2E_PENDING 8
#define E2E_OBJECTS (1 + DRM_CHROME9_FRAGMENT_MAX_TEXTURES)
#define E2E_OBJECT_PAGES 64
struct e2e_object { uint32_t handle, pages; uint64_t bus[E2E_OBJECT_PAGES]; };
struct e2e_pending {
    bool live;
    struct drm_chrome9_draw_fragment_program f;
    struct drm_chrome9_fragment_vertex vertices[DRM_CHROME9_FRAGMENT_MAX_TRIANGLES * 3];
    struct drm_chrome9_fragment_instruction code[DRM_CHROME9_FRAGMENT_MAX_INSTRUCTIONS];
    uint32_t constants[DRM_CHROME9_FRAGMENT_MAX_CONSTANTS][4];
    struct drm_chrome9_fragment_texture_state textures[DRM_CHROME9_FRAGMENT_MAX_TEXTURES];
    struct e2e_object objects[E2E_OBJECTS];
    unsigned nobjects;
};
static struct e2e_pending e2e_pending[E2E_PENDING];
static struct e2e_pending *e2e_evaluating;
/* the evaluated draws in order: the last one whole, each one's counts */
#define E2E_DRAWS 16
static struct e2e_pending e2e_last;
static struct { unsigned triangles, pixels; bool ok; } e2e_drawn[E2E_DRAWS];
static unsigned e2e_eval_draws, e2e_eval_pixels, e2e_eval_killed, e2e_eval_refused, e2e_eval_plain, e2e_eval_snooped,
    e2e_eval_unresolved;
static const char *e2e_eval_reason;

/* The pages of `handle` as bus addresses (its client view: the guest pages). */
static bool e2e_resolve(struct e2e_pending *p, uint32_t handle)
{
    for (unsigned i = 0; i < p->nobjects; i++)
        if (p->objects[i].handle == handle) return true;
    if (p->nobjects == E2E_OBJECTS) return false;
    struct linuxdrm_bo_view view = {0};
    if (linuxdrm_bo_vmap(e2e_file, handle, &view) || !view.pixels) return false;
    struct e2e_object *o = &p->objects[p->nobjects];
    o->handle = handle;
    o->pages = (uint32_t)(view.bytes / 4096u);
    bool ok = o->pages && o->pages <= E2E_OBJECT_PAGES;
    for (uint32_t i = 0; ok && i < o->pages; i++) ok = (o->bus[i] = cpu_to_bus((const uint8_t *)view.pixels + (size_t)i * 4096u)) != 0;
    CHECK_EQ(linuxdrm_bo_vunmap(e2e_file, &view), 0);
    if (ok) p->nobjects++;
    return ok;
}

/* how: 0 a texel read, 1 a colour write, 2 the engine's masked-write read */
static uint8_t *e2e_gpu_bytes(uint32_t handle, uint64_t offset, unsigned bytes, int how)
{
    const struct e2e_pending *p = e2e_evaluating;
    const struct e2e_object *o = NULL;
    for (unsigned i = 0; p && i < p->nobjects && !o; i++)
        if (p->objects[i].handle == handle) o = &p->objects[i];
    if (!o || offset / 4096u >= o->pages || (offset & 4095u) + bytes > 4096u) return NULL;
    const uint64_t bus = o->bus[offset / 4096u] + (offset & 4095u);
    const uint32_t frame = (uint32_t)(bus >> 12);
    static uint32_t last = 0;
    uint32_t pte = UINT32_MAX;
    if (!(M.tlb[last] & 0x80000000u) && (M.tlb[last] & 0x01ffffffu) == frame) pte = last;
    for (uint32_t i = 0; i < C9M_GART_ENTRIES && pte == UINT32_MAX; i++)
        if (!(M.tlb[i] & 0x80000000u) && (M.tlb[i] & 0x01ffffffu) == frame) pte = i;
    if (pte == UINT32_MAX) return NULL;   /* not bound in the GART: the GPU cannot reach it */
    last = pte;
    if (M.tlb[pte] & (1u << 25)) {
        e2e_eval_snooped++;
        return c9m_bus_ptr(&M, bus, bytes);
    }
    e2e_eval_plain++;
    if (how == 0) return c9m_dram(&M, bus);
    struct c9m_shadow *sh = c9m_shadow_get(&M, bus, true);
    return sh ? sh->dram + (bus & 0xfffu) : NULL;
}
static bool e2e_ref_read(void *ctx, uint32_t handle, uint64_t offset, void *out, unsigned bytes)
{
    (void)ctx;
    const uint8_t *p = e2e_gpu_bytes(handle, offset, bytes, 0);
    if (p) memcpy(out, p, bytes);
    return p != NULL;
}
static bool e2e_ref_write(void *ctx, uint32_t handle, uint64_t offset, const void *in, unsigned bytes)
{
    (void)ctx;
    uint8_t *p = e2e_gpu_bytes(handle, offset, bytes, 1);
    if (p) memcpy(p, in, bytes);
    return p != NULL;
}
static bool e2e_ref_read_destination(void *ctx, uint32_t handle, uint64_t offset, void *out, unsigned bytes)
{
    (void)ctx;
    const uint8_t *p = e2e_gpu_bytes(handle, offset, bytes, 2);
    if (p) memcpy(out, p, bytes);
    return p != NULL;
}

/* The decoded program, one instruction per line (diagnosis). */
static void e2e_dump_program(const struct drm_chrome9_fragment_instruction *code, unsigned count,
                             const uint32_t (*constants)[4], unsigned constant_count)
{
    static const char *const op[] = { "MOV", "MUL", "ADD", "SUB", "MAD", "MIN", "MAX", "DP3", "DP4", "EXP2",
                                      "LOG2", "RCP", "RSQ", "ABS", "CMP", "FRC", "TEX", "KILL" };
    static const char file[] = "tvcpd", lane[] = "xyzw10";
    for (unsigned i = 0; i < count; i++) {
        const struct drm_chrome9_fragment_instruction *in = &code[i];
        fprintf(stderr, "  %2u %-4s %c%u.%x%s", i, in->op < 18 ? op[in->op] : "?",
                in->dst.file == DRM_CHROME9_FRAGMENT_DEST_TEMP ? 't' : in->dst.file == DRM_CHROME9_FRAGMENT_DEST_COLOR ? 'C' : 'D',
                in->dst.index, in->dst.writemask, in->dst.modifier & DRM_CHROME9_FRAGMENT_DEST_SAT ? "_sat" : "");
        for (unsigned k = 0; k < 3; k++) {
            const struct drm_chrome9_fragment_source *src = &in->src[k];
            fprintf(stderr, " %s%c%u.", src->modifier & DRM_CHROME9_FRAGMENT_MOD_NEG ? "-" : "",
                    src->file < 5 ? file[src->file] : '?', src->index);
            for (unsigned l = 0; l < 4; l++) fputc(src->swizzle[l] < 6 ? lane[src->swizzle[l]] : '?', stderr);
        }
        if (in->op == DRM_CHROME9_FRAGMENT_OP_TEX) fprintf(stderr, " sampler %u flags %#x", in->sampler, in->flags);
        fputc('\n', stderr);
    }
    for (unsigned c = 0; c < constant_count; c++) {
        float v[4];
        memcpy(v, constants[c], sizeof(v));
        fprintf(stderr, "  c%u = %g %g %g %g\n", c, v[0], v[1], v[2], v[3]);
    }
}

/* Copy a draw's arguments before the call (as the kernel copies them:
 * "immutable arrays copied before GEM reservation") and resolve its
 * objects. NULL: not modelled (counted as refused if the kernel takes it). */
static struct e2e_pending *e2e_draw_copy(const struct drm_chrome9_draw_fragment_program *f)
{
    struct e2e_pending *p = NULL;
    for (unsigned i = 0; i < E2E_PENDING && !p; i++) if (!e2e_pending[i].live) p = &e2e_pending[i];
    if (!p || f->triangle_count > DRM_CHROME9_FRAGMENT_MAX_TRIANGLES ||
        f->instruction_count > DRM_CHROME9_FRAGMENT_MAX_INSTRUCTIONS ||
        f->constant_count > DRM_CHROME9_FRAGMENT_MAX_CONSTANTS || f->texture_count > DRM_CHROME9_FRAGMENT_MAX_TEXTURES ||
        (f->triangle_count && !f->vertices_ptr) || (f->instruction_count && !f->instructions_ptr) ||
        (f->constant_count && !f->constants_ptr) || (f->texture_count && !f->textures_ptr))
        return NULL;
    memset(p, 0, sizeof(*p));
    p->f = *f;
    if (f->triangle_count)
        memcpy(p->vertices, (const void *)(uintptr_t)f->vertices_ptr, (size_t)f->triangle_count * 3 * sizeof(p->vertices[0]));
    if (f->instruction_count)
        memcpy(p->code, (const void *)(uintptr_t)f->instructions_ptr, f->instruction_count * sizeof(p->code[0]));
    if (f->constant_count)
        memcpy(p->constants, (const void *)(uintptr_t)f->constants_ptr, f->constant_count * sizeof(p->constants[0]));
    if (f->texture_count)
        memcpy(p->textures, (const void *)(uintptr_t)f->textures_ptr, f->texture_count * sizeof(p->textures[0]));
    if (!e2e_resolve(p, f->destination_handle)) return NULL;
    for (unsigned t = 0; t < f->texture_count; t++)
        if (!e2e_resolve(p, p->textures[t].handle)) return NULL;
    p->live = true;
    return p;
}

static void e2e_draw_evaluate(struct e2e_pending *p)
{
    const struct c9ref_memory mem = { e2e_ref_read, e2e_ref_write, e2e_ref_read_destination, NULL };
    struct c9ref_result res;
    e2e_eval_draws++;
    e2e_evaluating = p;
    bool ok = c9ref_draw(&p->f, p->vertices, p->code, (const uint32_t (*)[4])p->constants, p->textures, &mem, &res);
    e2e_evaluating = NULL;
    /* fx-h6land (review r3 hardening): a scenario that draws more than the
     * record holds fails here instead of leaving later draws unrecorded. */
    CHECK(e2e_eval_draws <= E2E_DRAWS);
    e2e_drawn[e2e_eval_draws - 1].triangles = p->f.triangle_count;
    e2e_drawn[e2e_eval_draws - 1].pixels = ok ? res.pixels : 0;
    e2e_drawn[e2e_eval_draws - 1].ok = ok;
    e2e_last = *p;
    if (ok) {
        e2e_eval_pixels += res.pixels;
        e2e_eval_killed += res.killed;
    } else {
        e2e_eval_refused++;
        if (!e2e_eval_reason) e2e_eval_reason = res.unsupported;
    }
    if (verbose || getenv("E2E_DUMP_DRAWS")) {
        fprintf(stderr, "e2e draw %u: flags %#x %ux%u format %u pitch %u offset %u, %u triangles, %u instructions, "
                "%u constants, %u textures, %u varyings, destination %u, blend %#x mask %#x: %s (%u pixels)\n",
                e2e_eval_draws, p->f.flags, p->f.width, p->f.height, p->f.destination_format,
                p->f.destination_pitch, p->f.destination_offset, p->f.triangle_count, p->f.instruction_count,
                p->f.constant_count, p->f.texture_count, p->f.varying_count, p->f.destination_handle,
                p->f.blend.flags, p->f.blend.color_mask, ok ? "evaluated" : res.unsupported, ok ? res.pixels : 0);
        e2e_dump_program(p->code, p->f.instruction_count, (const uint32_t (*)[4])p->constants, p->f.constant_count);
        for (unsigned v = 0; v < p->f.triangle_count * 3 && v < 6; v++) {
            float w, t[4];
            memcpy(&w, &p->vertices[v].rhw_float, 4);
            fprintf(stderr, "  vertex %u: %.4f %.4f rhw %g colour %08x", v, p->vertices[v].x_16_16 / 65536.0,
                    p->vertices[v].y_16_16 / 65536.0, w, p->vertices[v].color);
            for (unsigned n = 0; n < p->f.varying_count && n < DRM_CHROME9_FRAGMENT_MAX_VARYINGS; n++) {
                memcpy(t, p->vertices[v].varying[n], sizeof(t));
                fprintf(stderr, " v%u (%g %g %g %g)", n, t[0], t[1], t[2], t[3]);
            }
            fputc('\n', stderr);
        }
    }
    p->live = false;
}

/* M.reached_target: the draws submitted so far have executed. */
static void e2e_reached_target(struct c9_model *m)
{
    (void)m;
    for (unsigned i = 0; i < E2E_PENDING; i++)
        if (e2e_pending[i].live) e2e_draw_evaluate(&e2e_pending[i]);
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
        CHECK(space && (!e2e_client_space || space == e2e_client_space));
        e2e_client_space = space;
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
    struct e2e_pending *draw = request == DRM_IOCTL_CHROME9_DRAW_FRAGMENT_PROGRAM ? e2e_draw_copy(argument) : NULL;
    int r = linuxdrm_ioctl(e2e_file, request, bytes ? k : NULL, (uint32_t)bytes, (linuxdrm_u64)(uintptr_t)argument,
                           &USER);
    if (request == DRM_IOCTL_CHROME9_DRAW_FRAGMENT_PROGRAM) {
        if (r && draw && draw->live) draw->live = false;          /* refused: never executed */
        else if (!r && !draw) e2e_eval_unresolved++;               /* accepted but not modelled */
    }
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
static void (*glUniform1f_)(int, float);
static void (*glUniform4f_)(int, float, float, float, float);
static void (*glVertexAttribPointer_)(unsigned, int, GLenum_, unsigned char, int, const void *);
static void (*glEnableVertexAttribArray_)(unsigned);
static void (*glDrawArrays_)(GLenum_, int, int);
static void (*glDeleteShader_)(unsigned);
static void (*glDeleteProgram_)(unsigned);
/* fx-chromeh6 part 6: the core-patch scenarios */
static void (*glPointSize_)(float);
static void (*glLineWidth_)(float);
static void (*glMatrixMode_)(GLenum_);
static void (*glLoadIdentity_)(void);
static void (*glOrtho_)(double, double, double, double, double, double);
static void (*glClipPlane_)(GLenum_, const double *);
static void (*glDisable_)(GLenum_);
static void (*glGenProgramsARB_)(int, unsigned *);
static void (*glBindProgramARB_)(GLenum_, unsigned);
static void (*glProgramStringARB_)(GLenum_, GLenum_, int, const void *);
static void (*glDeleteProgramsARB_)(int, const unsigned *);
static void (*glGetIntegerv_)(GLenum_, int *);
static void (*glGetTexLevelParameteriv_)(GLenum_, int, GLenum_, int *);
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
    L(glUniform1f_, "glUniform1f"); L(glUniform4f_, "glUniform4f");
    L(glVertexAttribPointer_, "glVertexAttribPointer"); L(glEnableVertexAttribArray_, "glEnableVertexAttribArray");
    L(glDrawArrays_, "glDrawArrays"); L(glDeleteShader_, "glDeleteShader"); L(glDeleteProgram_, "glDeleteProgram");
    L(glPointSize_, "glPointSize"); L(glLineWidth_, "glLineWidth"); L(glMatrixMode_, "glMatrixMode");
    L(glLoadIdentity_, "glLoadIdentity"); L(glOrtho_, "glOrtho"); L(glClipPlane_, "glClipPlane");
    L(glDisable_, "glDisable"); L(glGenProgramsARB_, "glGenProgramsARB"); L(glBindProgramARB_, "glBindProgramARB");
    L(glProgramStringARB_, "glProgramStringARB"); L(glDeleteProgramsARB_, "glDeleteProgramsARB");
    L(glGetIntegerv_, "glGetIntegerv"); L(glGetTexLevelParameteriv_, "glGetTexLevelParameteriv");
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
#define GL_POINTS 0x0000u
#define GL_LINES 0x0001u
#define GL_MODELVIEW 0x1700u
#define GL_PROJECTION 0x1701u
#define GL_POINT_SPRITE 0x8861u
#define GL_COORD_REPLACE 0x8862u
#define GL_CLIP_PLANE0 0x3000u
#define GL_FRAGMENT_PROGRAM_ARB 0x8804u
#define GL_PROGRAM_FORMAT_ASCII_ARB 0x8875u
#define GL_PROGRAM_ERROR_POSITION_ARB 0x864Bu
#define GL_PROXY_TEXTURE_2D 0x8064u
#define GL_TEXTURE_WIDTH 0x1000u
#define GL_DEPTH_COMPONENT 0x1902u
#define GL_DEPTH_COMPONENT16 0x81A5u
#define GL_DEPTH_COMPONENT24 0x81A6u
#define GL_UNSIGNED_SHORT 0x1403u
#define GL_UNSIGNED_INT 0x1405u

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
 * whose header carries a phi with a constant loop-carried value, unrolled
 * by chrome9_fold_after_inline. Its inputs take the paths that only run on
 * 21.3.9's unlowered IO (chrome9_context.c chrome9_fs_assign_varyings and
 * chrome9_fs_pack_varyings): gl_TexCoord[0] and a user varying at the same
 * index n = 0 (TEX0 and VAR0), and a vec3 beside a vec2. fx-chromeh6 part
 * 6 (test_gallium_chrome9_e2e.py --controls): the decoded program fails its
 * check with the ported nir_opt_peephole_select or 21.3.9's
 * nir_opt_loop_unroll skipped, and is the same with the ported nir_opt_loop
 * (initial-break peel) skipped or varying packing off (a vec3 and a vec2
 * have nothing to share a varying with), so the PASS line claims neither;
 * tests/host/chrome9_nir26_test.c covers nir_opt_loop. */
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

static unsigned e2e_program(const char *vs_source, const char *fs_source)
{
    unsigned vs = e2e_shader(GL_VERTEX_SHADER, vs_source), fs = e2e_shader(GL_FRAGMENT_SHADER, fs_source);
    int ok = 0;
    char log[512] = "";
    unsigned program = glCreateProgram_();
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
    return program;
}

/* fx-chromeh6 part 7 (review r2 finding 1): core patch 0005 on the GLSL
 * path. GLSL IR keeps the non-constant ?: as an if around a conditional
 * temporary (21.3.9 ast_to_hir.cpp:1909-1943) inside the if on the same
 * condition; in st_nir_opts (st_glsl_to_nir.cpp:286-301) nir_opt_if's
 * condition-use evaluation rewrites the inner condition to true and
 * nir_opt_dead_cf removes the other branch, so fsin of the constant 0.5
 * reaches the first nir_opt_algebraic, where lower_sincos (Chrome9 sets
 * it, chrome9_screen.c:437) would replace it with its polynomial unless
 * 0005 restricts the rule to non-constant arguments. */
static const char e2e_sincos_vs[] =
    "void main() { gl_Position = gl_Vertex; }\n";
static const char e2e_sincos_fs[] =
    "uniform float u;\n"
    "void main() {\n"
    "  bool b = u > 0.0;\n"
    "  float a = 0.25;\n"
    "  if (b) a = sin(b ? 0.5 : 0.75);\n"
    "  gl_FragColor = vec4(a, 0.0, 0.0, 1.0);\n"
    "}\n";
/* fx-chromeh6 part 7 (review r2 finding 5): the varying packer. This
 * driver disables the linker's varying packing (1 texture indirection,
 * chrome9_screen.c:557, and no stream output, so no transform feedback:
 * 21.3.9 st_extensions.c:1534-1541), so a and b each take a varying; the sample
 * coordinate vec2(a.x, b.x) straddles both, and chrome9_fs_pack_varyings
 * (upstream chrome9_context.c:9038-9250) regroups its two lanes from lane X
 * of one empty varying, so the TEX reads that varying's .xy as is. */
static const char e2e_pack_vs[] =
    "varying vec2 a, b;\n"
    "void main() {\n"
    "  gl_Position = gl_Vertex;\n"
    "  a = gl_MultiTexCoord0.xy;\n"
    "  b = gl_MultiTexCoord0.yx;\n"
    "}\n";
static const char e2e_pack_fs[] =
    "uniform sampler2D s;\n"
    "varying vec2 a, b;\n"
    "void main() { gl_FragColor = texture2D(s, vec2(a.x, b.x)); }\n";

/* ---- scenarios ---------------------------------------------------------------------- */
enum { EW = 64, EH = 48, PLANE_PITCH = EW * 4 + 64, PLANE_FRONT = 4096 };
static uint32_t texel(unsigned x, unsigned y) { return 0xff000000u | (pattern(x, y, 7) & 0xffffffu); }

enum e2e_mode { E2E_CLEAR, E2E_TEXTURE, E2E_TEXTURE_FF, E2E_FLOW, E2E_UNIFORM,
                /* fx-chromeh6 part 6 (finding 4): the shared core patches 0002-0007 */
                E2E_POINT, E2E_SPRITE, E2E_LINE, E2E_CLIP, E2E_SINCOS, E2E_PROXY,
                /* fx-chromeh6 part 7 (review r2 findings 1 and 5) */
                E2E_SINCOS_GLSL, E2E_PACK };
#define E2E_GRAY 0x404040u   /* the core scenarios' clear colour 0.25 (63.75 rounds to 64) */

/* fx-chromeh6 part 6 (finding 2): the colour the GL rules give for the
 * presented pixel (x, y), row 0 the top row (the window framebuffer is
 * Y_0_TOP; GL row EH - 1 - y), computed from the scenario's own inputs, not
 * from the program the driver sent. The quad covers the window; its
 * texture is the window's size and NEAREST, so pixel centre ((x + 0.5) /
 * EW, (gy + 0.5) / EH) samples texel (x, gy). Channels as 0xRRGGBB;
 * *tolerance the per-channel difference allowed (float evaluation order
 * of computed colours; sampled texels are exact). */
static uint8_t e2e_byte(double v)
{
    return v <= 0 ? 0 : v >= 1 ? 255 : (uint8_t)(v * 255.0 + 0.5);
}
static uint32_t e2e_rgb(double r, double g, double b)
{
    return (uint32_t)e2e_byte(r) << 16 | (uint32_t)e2e_byte(g) << 8 | e2e_byte(b);
}
static bool e2e_expected(enum e2e_mode mode, unsigned x, unsigned y, uint32_t *want, unsigned *tolerance)
{
    const unsigned gy = EH - 1 - y;
    const double ndc_x = (x + 0.5) / (EW / 2.0) - 1.0, ndc_y = (gy + 0.5) / (EH / 2.0) - 1.0;
    const double s = (x + 0.5) / EW, t = (gy + 0.5) / EH;
    *tolerance = 0;
    switch (mode) {
    case E2E_TEXTURE:
    case E2E_TEXTURE_FF:
        *want = texel(x, gy) & 0xffffffu;
        return true;
    case E2E_FLOW:
    case E2E_UNIFORM: {
        /* e2e_flow_vs: tint = (texcoord, position.x * 0.5 + 0.5), nudge =
         * position.xy * 0.001; the sample at gl_TexCoord[0].xy + nudge */
        const double tint[3] = { s, t, ndc_x * 0.5 + 0.5 };
        const unsigned sx = (unsigned)floor((s + ndc_x * 0.001) * EW), sy = (unsigned)floor((t + ndc_y * 0.001) * EH);
        const uint32_t tx = texel(sx < EW ? sx : EW - 1, sy < EH ? sy : EH - 1);
        const double c[4] = { (tx >> 16 & 0xffu) / 255.0, (tx >> 8 & 0xffu) / 255.0, (tx & 0xffu) / 255.0, 1.0 };
        *tolerance = 1;
        if (mode == E2E_UNIFORM) {   /* vec4(u.zw, c.x, tint.x) * count, u = (.25, .5, .75, 1), count 3 */
            *want = e2e_rgb(0.75 * 3, 1.0 * 3, c[0] * 3);
            return true;
        }
        /* e2e_flow_fs: c = tint.z > 0.25 ? the sample : vec4(tint, 1);
         * acc = c * 1.0 + c * 0.5 + c * 0.5 (count 3) */
        if (tint[2] > 0.25) *want = e2e_rgb(2 * c[0], 2 * c[1], 2 * c[2]);
        else *want = e2e_rgb(2 * tint[0], 2 * tint[1], 2 * tint[2]);
        return true;
    }
    case E2E_CLEAR: {
        /* the clear (1.0, 0.25, 0.0) and the green triangle (-0.5, -0.5),
         * (0.5, -0.5), (0, 0.5): window (16, 12), (48, 12), (32, 36); no
         * pixel centre lies on an edge */
        const double px = x + 0.5, py = gy + 0.5;
        const bool in = py > 12 && px > 16 + (py - 12) * (16.0 / 24) && px < 48 - (py - 12) * (16.0 / 24);
        *want = in ? 0x00ff00u : e2e_rgb(1.0, 0.25, 0.0);
        *tolerance = 1;
        return true;
    }
    case E2E_POINT:
        /* GL 2.0 3.3 (aliased points): size 2.6 rounds to 3, an odd size,
         * so the square centres on the pixel holding the vertex (20.9,
         * 15.9): columns 19..21, GL rows 14..16 */
        *want = x >= 19 && x <= 21 && gy >= 14 && gy <= 16 ? 0x00ff00u : E2E_GRAY;
        *tolerance = 1;
        return true;
    case E2E_SPRITE:
        /* GL 2.0 3.3.1 point sprite, size 4 at (20, 16), origin
         * UPPER_LEFT: the exact square columns 18..21, GL rows 14..17
         * (display rows 30..33), s = (x_f + 1/2 - 18) / 4, t from its top
         * edge; the 8x8 NEAREST texture gives texel (2i + 1, 2j + 1) */
        if (x >= 18 && x <= 21 && y >= 30 && y <= 33) *want = texel((x - 18) * 2 + 1, (y - 30) * 2 + 1) & 0xffffffu;
        else { *want = E2E_GRAY; *tolerance = 1; }
        return true;
    case E2E_LINE:
        /* GL 2.0 3.4 (diamond exit): width 1 from (10.5, 20.5) to (50.5,
         * 20.5) produces fragments x = 10..49 on GL row 20 */
        *want = gy == 20 && x >= 10 && x <= 49 ? 0x00ff00u : E2E_GRAY;
        *tolerance = 1;
        return true;
    case E2E_CLIP:
        /* red over the window, then green with plane (1, 0, 0, 0) (x >= 0
         * kept), then blue with plane (0, 1, 0, 0) (y >= 0 kept) */
        *want = gy >= EH / 2 ? 0x0000ffu : x >= EW / 2 ? 0x00ff00u : 0xff0000u;
        return true;
    case E2E_SINCOS:
        *want = e2e_rgb(sinf(0.5f), cosf(1.25f), 0.0);
        *tolerance = 1;
        return true;
    case E2E_PROXY:
        *want = E2E_GRAY;
        *tolerance = 1;
        return true;
    case E2E_SINCOS_GLSL:
        /* e2e_sincos_fs with u = 1.0: a = sin(0.5) over the window */
        *want = e2e_rgb(sinf(0.5f), 0.0, 0.0);
        *tolerance = 1;
        return true;
    case E2E_PACK:
        /* e2e_pack_fs samples at vec2(a.x, b.x) = the texture coordinate:
         * the quad's (s, t) at the pixel centre into the 8x8 NEAREST
         * texture, texel (floor(8 s), floor(8 t)) = (x / 8, gy / 6) */
        *want = texel(x / 8, gy / 6) & 0xffffffu;
        return true;
    default:
        return false;
    }
}

/* fx-chromeh6 part 6 (finding 4): one frame per shared core patch the
 * Chrome9 driver reaches (sdk/gallium/patches, third_party/mesa-21.3.9/
 * PATCHES.md), each drawn so the patched and the unpatched core give
 * different pixels or answers. */
struct e2e_core {
    unsigned tex, program, glsl;   /* program: the ARB program; glsl: a GLSL program object */
    /* E2E_PROXY: GL_TEXTURE_WIDTH of the proxy queries and the errors */
    int proxy_2d, proxy_2d24, proxy_big, proxy_color;
    unsigned real_error;
};
static void e2e_quad(float r, float g, float b)
{
    glBegin_(GL_QUADS);
    glColor3f_(r, g, b);
    glVertex2f_(-1, -1); glVertex2f_(1, -1); glVertex2f_(1, 1); glVertex2f_(-1, 1);
    glEnd_();
}
static void e2e_core_draw(enum e2e_mode mode, struct e2e_core *core)
{
    memset(core, 0, sizeof(*core));
    glClearColor_(0.25f, 0.25f, 0.25f, 1.0f);
    glClear_(GL_COLOR_BUFFER_BIT);
    /* window pixels (GL rows upwards) */
    glMatrixMode_(GL_PROJECTION);
    glLoadIdentity_();
    glOrtho_(0, EW, 0, EH, -1, 1);
    glMatrixMode_(GL_MODELVIEW);
    glLoadIdentity_();
    switch (mode) {
    case E2E_POINT:
        /* 0002: an aliased wide point, size 2.6, off the pixel centre */
        glPointSize_(2.6f);
        glBegin_(GL_POINTS);
        glColor3f_(0, 1, 0);
        glVertex2f_(20.9f, 15.9f);
        glEnd_();
        break;
    case E2E_SPRITE: {
        /* 0002 and 0004: a point sprite, size 4 at a pixel corner, its
         * coordinates replaced (GL_COORD_REPLACE), an 8x8 NEAREST texture */
        uint32_t texels[64];
        for (unsigned y = 0; y < 8; y++)
            for (unsigned x = 0; x < 8; x++) texels[y * 8 + x] = texel(x, y);
        glGenTextures_(1, &core->tex);
        glBindTexture_(GL_TEXTURE_2D, core->tex);
        glTexImage2D_(GL_TEXTURE_2D, 0, (int)GL_RGBA8, 8, 8, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, texels);
        glTexParameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (int)GL_NEAREST);
        glTexParameteri_(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (int)GL_NEAREST);
        glTexEnvi_(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, (int)GL_REPLACE);
        glEnable_(GL_TEXTURE_2D);
        glEnable_(GL_POINT_SPRITE);
        glTexEnvi_(GL_POINT_SPRITE, GL_COORD_REPLACE, 1);
        glPointSize_(4.0f);
        glBegin_(GL_POINTS);
        glTexCoord2f_(0, 0);
        glVertex2f_(20.0f, 16.0f);
        glEnd_();
        glDisable_(GL_POINT_SPRITE);
        glDisable_(GL_TEXTURE_2D);
        break;
    }
    case E2E_LINE:
        /* 0003: a line of width 1 */
        glLineWidth_(1.0f);
        glBegin_(GL_LINES);
        glColor3f_(0, 1, 0);
        glVertex2f_(10.5f, 20.5f);
        glVertex2f_(50.5f, 20.5f);
        glEnd_();
        break;
    case E2E_CLIP: {
        /* 0006: a user clip plane enabled between two draws, then its
         * equation changed between two draws (eye coordinates = object
         * coordinates: identity matrices) */
        static const double keep_right[4] = { 1, 0, 0, 0 }, keep_top[4] = { 0, 1, 0, 0 };
        glMatrixMode_(GL_PROJECTION);
        glLoadIdentity_();
        glMatrixMode_(GL_MODELVIEW);
        e2e_quad(1, 0, 0);
        glClipPlane_(GL_CLIP_PLANE0, keep_right);
        glEnable_(GL_CLIP_PLANE0);
        e2e_quad(0, 1, 0);
        glClipPlane_(GL_CLIP_PLANE0, keep_top);
        e2e_quad(0, 0, 1);
        glDisable_(GL_CLIP_PLANE0);
        break;
    }
    case E2E_SINCOS: {
        /* 0005: SIN and COS of literal constants (prog_to_nir emits a
         * PROGRAM_CONSTANT without indirect access as an immediate) */
        static const char fp[] = "!!ARBfp1.0\n"
                                 "PARAM k = { 0.5, 1.25, 0.0, 1.0 };\n"
                                 "TEMP r;\n"
                                 "SIN r.x, k.x;\n"
                                 "COS r.y, k.y;\n"
                                 "MOV r.z, k.z;\n"
                                 "MOV r.w, k.w;\n"
                                 "MOV result.color, r;\n"
                                 "END\n";
        int error = -2;
        glGenProgramsARB_(1, &core->program);
        glBindProgramARB_(GL_FRAGMENT_PROGRAM_ARB, core->program);
        glProgramStringARB_(GL_FRAGMENT_PROGRAM_ARB, GL_PROGRAM_FORMAT_ASCII_ARB, (int)strlen(fp), fp);
        glGetIntegerv_(GL_PROGRAM_ERROR_POSITION_ARB, &error);
        CHECK_EQ(error, -1);
        glEnable_(GL_FRAGMENT_PROGRAM_ARB);
        glMatrixMode_(GL_PROJECTION);
        glLoadIdentity_();
        glMatrixMode_(GL_MODELVIEW);
        e2e_quad(1, 1, 1);
        glDisable_(GL_FRAGMENT_PROGRAM_ARB);
        break;
    }
    case E2E_PROXY: {
        /* 0007: proxy depth TexImage at level 0 with the proxy's default
         * min filter (NEAREST_MIPMAP_LINEAR), and a colour proxy beside
         * them; then the real depth TexImage (a depth cube map is not
         * legal in this GL 2.0 context) */
        glTexImage2D_(GL_PROXY_TEXTURE_2D, 0, (int)GL_DEPTH_COMPONENT16, 64, 64, 0, GL_DEPTH_COMPONENT,
                      GL_UNSIGNED_SHORT, NULL);
        glGetTexLevelParameteriv_(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &core->proxy_2d);
        glTexImage2D_(GL_PROXY_TEXTURE_2D, 0, (int)GL_DEPTH_COMPONENT24, 64, 64, 0, GL_DEPTH_COMPONENT,
                      GL_UNSIGNED_INT, NULL);
        glGetTexLevelParameteriv_(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &core->proxy_2d24);
        glTexImage2D_(GL_PROXY_TEXTURE_2D, 0, (int)GL_DEPTH_COMPONENT16, 2048, 2048, 0, GL_DEPTH_COMPONENT,
                      GL_UNSIGNED_SHORT, NULL);
        glGetTexLevelParameteriv_(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &core->proxy_big);
        glTexImage2D_(GL_PROXY_TEXTURE_2D, 0, (int)GL_RGBA8, 64, 64, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, NULL);
        glGetTexLevelParameteriv_(GL_PROXY_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &core->proxy_color);
        CHECK_EQ(glGetError_(), 0);
        glGenTextures_(1, &core->tex);
        glBindTexture_(GL_TEXTURE_2D, core->tex);
        glTexImage2D_(GL_TEXTURE_2D, 0, (int)GL_DEPTH_COMPONENT16, 64, 64, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT,
                      NULL);
        core->real_error = glGetError_();
        fprintf(stderr, "proxy: 2D Z16 64 %d, 2D Z24 64 %d, 2D Z16 2048 %d, colour %d; real 2D Z16 error %#x\n",
                core->proxy_2d, core->proxy_2d24, core->proxy_big, core->proxy_color, core->real_error);
        break;
    }
    case E2E_SINCOS_GLSL: {
        int u;
        glMatrixMode_(GL_PROJECTION);
        glLoadIdentity_();
        glMatrixMode_(GL_MODELVIEW);
        core->glsl = e2e_program(e2e_sincos_vs, e2e_sincos_fs);
        glUseProgram_(core->glsl);
        u = glGetUniformLocation_(core->glsl, "u");
        CHECK(u >= 0);
        glUniform1f_(u, 1.0f);
        e2e_quad(1, 1, 1);
        glUseProgram_(0);
        break;
    }
    case E2E_PACK: {
        /* the sprite scenario's 8x8 NEAREST texture over the window */
        uint32_t texels[64];
        int sampler;
        for (unsigned y = 0; y < 8; y++)
            for (unsigned x = 0; x < 8; x++) texels[y * 8 + x] = texel(x, y);
        glGenTextures_(1, &core->tex);
        glBindTexture_(GL_TEXTURE_2D, core->tex);
        glTexImage2D_(GL_TEXTURE_2D, 0, (int)GL_RGBA8, 8, 8, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, texels);
        glTexParameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (int)GL_NEAREST);
        glTexParameteri_(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (int)GL_NEAREST);
        glMatrixMode_(GL_PROJECTION);
        glLoadIdentity_();
        glMatrixMode_(GL_MODELVIEW);
        core->glsl = e2e_program(e2e_pack_vs, e2e_pack_fs);
        glUseProgram_(core->glsl);
        sampler = glGetUniformLocation_(core->glsl, "s");
        CHECK(sampler >= 0);
        glUniform1i_(sampler, 0);
        glBegin_(GL_QUADS);
        glTexCoord2f_(0, 0); glVertex2f_(-1, -1);
        glTexCoord2f_(1, 0); glVertex2f_(1, -1);
        glTexCoord2f_(1, 1); glVertex2f_(1, 1);
        glTexCoord2f_(0, 1); glVertex2f_(-1, 1);
        glEnd_();
        glUseProgram_(0);
        break;
    }
    default:
        CHECK(0);
    }
}

/* fx-chromeh6 part 6 (review r1 finding 3): the decoded flow program, as
 * the four ported 26.2.2 NIR units and the inliner leave it. The ABI is
 * straight-line ("Version one is straight-line and SSA-only"), so a
 * branch the driver could not flatten or a loop it could not unroll never
 * reaches DRAW_FRAGMENT_PROGRAM. Expected, with the TEMP numbers free:
 *   ADD  a.xy  <- VARYING 0 .xy + VARYING n .xy   gl_TexCoord[0] + nudge
 *   TEX  b     <- sampler 0 at a.xy
 *   SUB  p.x   <- CONSTANT (0.25) - VARYING m .z   0.25 - tint.z
 *   CMP  c     <- p.x >= 0 ? VARYING m .xyz1 : b   the if, flattened
 *   MAD  q     <- c * CONSTANT (0.5) + c           iterations 1 and 2
 *   MAD  COLOR <- c * CONSTANT (0.5) + q           iteration 3
 * with n, m and 0 distinct and no KILL: the bound 3 inlined, the loop
 * fully unrolled, its first iteration (k = 1.0) folded into the first MAD's
 * addend and the other two (k = 0.5) the MADs. NULL when the shape holds,
 * else what differs. */
static float e2e_constant_lane(const struct drm_chrome9_fragment_source *src, unsigned lane, bool *ok)
{
    float v = 0;
    *ok = src->file == DRM_CHROME9_FRAGMENT_FILE_CONSTANT && src->index < e2e_fp_constant_count &&
          src->swizzle[lane] <= DRM_CHROME9_FRAGMENT_SWIZZLE_W && !src->modifier;
    if (*ok) memcpy(&v, &e2e_fp_constants[src->index][src->swizzle[lane]], 4);
    return v;
}
static bool e2e_is_temp(const struct drm_chrome9_fragment_source *src, unsigned index, bool identity)
{
    return src->file == DRM_CHROME9_FRAGMENT_FILE_TEMP && src->index == index && !src->modifier &&
           (!identity || (src->swizzle[0] == 0 && src->swizzle[1] == 1 && src->swizzle[2] == 2 && src->swizzle[3] == 3));
}
static bool e2e_is_half(const struct drm_chrome9_fragment_source *src)
{
    bool ok = true;
    for (unsigned l = 0; l < 4 && ok; l++) ok = e2e_constant_lane(src, l, &ok) == 0.5f && ok;
    return ok;
}
static unsigned e2e_flow_varyings[3];
static unsigned e2e_flow_mutants_refused;
static const char *e2e_flow_shape(void)
{
    const struct drm_chrome9_fragment_instruction *c = e2e_fp_code;
    const unsigned count = e2e_fp_code_count;
    int add = -1, tex = -1, sub = -1, cmp = -1, mad[2] = { -1, -1 };
    unsigned mads = 0;
    if (count != 6) return "not six instructions";
    for (unsigned i = 0; i < count; i++)
        switch (c[i].op) {
        case DRM_CHROME9_FRAGMENT_OP_ADD: add = add < 0 ? (int)i : -2; break;
        case DRM_CHROME9_FRAGMENT_OP_TEX: tex = tex < 0 ? (int)i : -2; break;
        case DRM_CHROME9_FRAGMENT_OP_SUB: sub = sub < 0 ? (int)i : -2; break;
        case DRM_CHROME9_FRAGMENT_OP_CMP: cmp = cmp < 0 ? (int)i : -2; break;
        case DRM_CHROME9_FRAGMENT_OP_MAD: if (mads < 2) mad[mads] = (int)i; mads++; break;
        default: return "an instruction other than ADD, TEX, SUB, CMP and MAD (a KILL, a MOV or the loop's ops)";
        }
    if (add < 0 || tex < 0 || sub < 0 || cmp < 0 || mads != 2) return "not one ADD, TEX, SUB and CMP and two MADs";
    /* the coordinate */
    const struct drm_chrome9_fragment_instruction *a = &c[add], *t = &c[tex], *p = &c[sub], *k = &c[cmp];
    if (a->dst.file != DRM_CHROME9_FRAGMENT_DEST_TEMP || (a->dst.writemask & 3) != 3 ||
        a->src[0].file != DRM_CHROME9_FRAGMENT_FILE_VARYING || a->src[1].file != DRM_CHROME9_FRAGMENT_FILE_VARYING ||
        a->src[0].swizzle[0] != 0 || a->src[0].swizzle[1] != 1 || a->src[1].swizzle[0] != 0 ||
        a->src[1].swizzle[1] != 1 || a->src[0].modifier || a->src[1].modifier ||
        (a->src[0].index != 0 && a->src[1].index != 0) || a->src[0].index == a->src[1].index)
        return "the TEX coordinate is not VARYING 0 .xy + another VARYING .xy";
    const unsigned n = a->src[0].index ? a->src[0].index : a->src[1].index;
    if (t->sampler || t->flags || tex < add || !e2e_is_temp(&t->src[0], a->dst.index, false) ||
        t->src[0].swizzle[0] != 0 || t->src[0].swizzle[1] != 1 || t->dst.file != DRM_CHROME9_FRAGMENT_DEST_TEMP)
        return "the TEX does not sample sampler 0 at the ADD's .xy";
    /* the flattened branch */
    bool ok;
    const float threshold = e2e_constant_lane(&p->src[0], 0, &ok);
    const unsigned m = p->src[1].index;
    if (!ok || threshold != 0.25f || p->src[1].file != DRM_CHROME9_FRAGMENT_FILE_VARYING || p->src[1].modifier ||
        p->src[1].swizzle[0] != DRM_CHROME9_FRAGMENT_SWIZZLE_Z || m == 0 || m == n ||
        p->dst.file != DRM_CHROME9_FRAGMENT_DEST_TEMP || !(p->dst.writemask & 1))
        return "no SUB of 0.25 - tint.z (VARYING m .z, m distinct)";
    if (cmp < sub || cmp < tex || k->src[0].file != DRM_CHROME9_FRAGMENT_FILE_TEMP || k->src[0].index != p->dst.index ||
        k->src[0].modifier || k->src[0].swizzle[0] != 0 || k->src[0].swizzle[1] != 0 || k->src[0].swizzle[2] != 0 ||
        k->src[0].swizzle[3] != 0 || k->src[1].file != DRM_CHROME9_FRAGMENT_FILE_VARYING || k->src[1].index != m ||
        k->src[1].swizzle[0] != 0 || k->src[1].swizzle[1] != 1 || k->src[1].swizzle[2] != 2 ||
        k->src[1].swizzle[3] != DRM_CHROME9_FRAGMENT_SWIZZLE_ONE || !e2e_is_temp(&k->src[2], t->dst.index, true) ||
        k->dst.file != DRM_CHROME9_FRAGMENT_DEST_TEMP || k->dst.writemask != 0xf)
        return "no CMP selecting vec4(tint, 1) or the sample on 0.25 - tint.z";
    /* the loop */
    const struct drm_chrome9_fragment_instruction *m0 = &c[mad[0]], *m1 = &c[mad[1]];
    const unsigned sel = k->dst.index;
    for (unsigned i = 0; i < 2; i++) {
        const struct drm_chrome9_fragment_instruction *q = i ? m1 : m0;
        const bool factor = (e2e_is_temp(&q->src[0], sel, true) && e2e_is_half(&q->src[1])) ||
                            (e2e_is_temp(&q->src[1], sel, true) && e2e_is_half(&q->src[0]));
        if (!factor) return "a MAD is not the selected colour times 0.5";
    }
    if (!e2e_is_temp(&m0->src[2], sel, true) || m0->dst.file != DRM_CHROME9_FRAGMENT_DEST_TEMP ||
        m0->dst.writemask != 0xf)
        return "the first MAD does not add the first iteration's c * 1.0 (the selected colour)";
    if (!e2e_is_temp(&m1->src[2], m0->dst.index, true) || m1->dst.file != DRM_CHROME9_FRAGMENT_DEST_COLOR ||
        m1->dst.index || m1->dst.writemask != 0xf)
        return "the second MAD does not accumulate the first into the colour";
    e2e_flow_varyings[0] = 0;
    e2e_flow_varyings[1] = n;
    e2e_flow_varyings[2] = m;
    return NULL;
}

/* The shape check refuses every program one step from the decoded one.
 * Skipping nir_opt_peephole_select or nir_opt_loop_unroll (the flow-select
 * and flow-unroll controls) stops the scenario earlier, at "0 draws": the
 * backend compiles only a straight-line program (upstream chrome9_context.c
 * 6563-6569, the single-block body at 791), so no draw reaches the kernel.
 * These mutants show the shape assertions themselves are not vacuous: a
 * missing MAD (a loop iteration short), a MAD not scaled by 0.5, a branch
 * left as a MOV instead of the CMP, the CMP's operands swapped, the SUB on
 * another lane, the TEX on another sampler, a KILL in place of the last
 * MAD, a tint read through the coordinate's varying. Returns how many were
 * refused (all of them on success); the decoded program is restored. */
static unsigned e2e_flow_mutants(unsigned *tried)
{
    static struct drm_chrome9_fragment_instruction saved[DRM_CHROME9_FRAGMENT_MAX_INSTRUCTIONS];
    const unsigned count = e2e_fp_code_count;
    const unsigned saved_varyings[3] = { e2e_flow_varyings[0], e2e_flow_varyings[1], e2e_flow_varyings[2] };
    memcpy(saved, e2e_fp_code, count * sizeof(saved[0]));
    unsigned refused = 0;
    *tried = 0;
    for (unsigned k = 0; k < 8; k++) {
        memcpy(e2e_fp_code, saved, count * sizeof(saved[0]));
        e2e_fp_code_count = count;
        int mad[2] = { -1, -1 }, cmp = -1, sub = -1, tex = -1, add = -1;
        for (unsigned i = 0, n = 0; i < count; i++)
            switch (e2e_fp_code[i].op) {
            case DRM_CHROME9_FRAGMENT_OP_MAD: if (n < 2) mad[n++] = (int)i; break;
            case DRM_CHROME9_FRAGMENT_OP_CMP: cmp = (int)i; break;
            case DRM_CHROME9_FRAGMENT_OP_SUB: sub = (int)i; break;
            case DRM_CHROME9_FRAGMENT_OP_TEX: tex = (int)i; break;
            case DRM_CHROME9_FRAGMENT_OP_ADD: add = (int)i; break;
            default: break;
            }
        CHECK(mad[1] >= 0 && cmp >= 0 && sub >= 0 && tex >= 0 && add >= 0);
        struct drm_chrome9_fragment_instruction *c = e2e_fp_code;
        switch (k) {
        case 0:   /* one MAD (a loop iteration) fewer */
            memmove(&c[mad[0]], &c[mad[0] + 1], (count - (unsigned)mad[0] - 1) * sizeof(c[0]));
            e2e_fp_code_count = count - 1;
            break;
        case 1: { /* the first MAD's factor is its own addend instead of 0.5 */
            unsigned f = e2e_is_half(&c[mad[0]].src[1]) ? 1 : 0;
            c[mad[0]].src[f] = c[mad[0]].src[2];
            break;
        }
        case 2: c[cmp].op = DRM_CHROME9_FRAGMENT_OP_MOV; break;
        case 3: { /* the CMP chooses the other way round */
            struct drm_chrome9_fragment_source s = c[cmp].src[1];
            c[cmp].src[1] = c[cmp].src[2];
            c[cmp].src[2] = s;
            break;
        }
        case 4: c[sub].src[1].swizzle[0] = DRM_CHROME9_FRAGMENT_SWIZZLE_X; break;
        case 5: c[tex].sampler = 1; break;
        case 6: c[mad[1]].op = DRM_CHROME9_FRAGMENT_OP_KILL; break;
        case 7: /* tint read through the coordinate's varying */
            c[sub].src[1].index = c[add].src[0].index ? c[add].src[0].index : c[add].src[1].index;
            break;
        }
        (*tried)++;
        refused += e2e_flow_shape() != NULL;
    }
    memcpy(e2e_fp_code, saved, count * sizeof(saved[0]));
    e2e_fp_code_count = count;
    CHECK(e2e_flow_shape() == NULL);
    memcpy(e2e_flow_varyings, saved_varyings, sizeof(saved_varyings));
    return refused;
}

static unsigned e2e_pack_varying;   /* E2E_PACK: the varying the packed coordinate lies in */

/* The fractional 16.16 part of a vertex coordinate. */
static unsigned e2e_frac(int32_t v) { return (unsigned)v & 0xffffu; }

/* What each core patch changes in the stream the driver sent (beside the
 * pixels e2e_expected checks). */
static void e2e_core_check(enum e2e_mode mode, const struct e2e_core *core)
{
    const struct e2e_pending *d = &e2e_last;
    switch (mode) {
    case E2E_POINT:
        /* 0002: the point's square went as two triangles whose corners lie
         * on pixel edges (x.5 after the driver's half-pixel shift), 3x3
         * pixels; unpatched, the quad keeps 2.6 and the 1/8 bias */
        CHECK_EQ(d->f.triangle_count, 2);
        for (unsigned v = 0; v < 6; v++) {
            CHECK_EQ(e2e_frac(d->vertices[v].x_16_16), 0x8000u);
            CHECK_EQ(e2e_frac(d->vertices[v].y_16_16), 0x8000u);
        }
        CHECK_EQ(e2e_drawn[e2e_eval_draws - 1].pixels, 9);
        break;
    case E2E_SPRITE: {
        /* 0002: the exact square (no bias) at columns 18..21, rows 30..33;
         * 0004: its coordinate replaced, 0 and 1 at the corners of the
         * varying the program's TEX reads */
        CHECK_EQ(d->f.triangle_count, 2);
        CHECK_EQ(d->f.texture_count, 1);
        unsigned n = DRM_CHROME9_FRAGMENT_MAX_VARYINGS;
        for (unsigned i = 0; i < d->f.instruction_count; i++)
            if (d->code[i].op == DRM_CHROME9_FRAGMENT_OP_TEX && d->code[i].src[0].file == DRM_CHROME9_FRAGMENT_FILE_VARYING)
                n = d->code[i].src[0].index;
        CHECK(n < DRM_CHROME9_FRAGMENT_MAX_VARYINGS);
        bool s0 = false, s1 = false, t0 = false, t1 = false;
        for (unsigned v = 0; v < 6; v++) {
            const int32_t x = d->vertices[v].x_16_16, y = d->vertices[v].y_16_16;
            CHECK(x == (int32_t)(17.5 * 65536) || x == (int32_t)(21.5 * 65536));
            CHECK(y == (int32_t)(29.5 * 65536) || y == (int32_t)(33.5 * 65536));
            float s, t;
            memcpy(&s, &d->vertices[v].varying[n][0], 4);
            memcpy(&t, &d->vertices[v].varying[n][1], 4);
            CHECK((s == 0.0f || s == 1.0f) && (t == 0.0f || t == 1.0f));
            CHECK_EQ(s == 1.0f, x == (int32_t)(21.5 * 65536));
            CHECK_EQ(t == 1.0f, y == (int32_t)(33.5 * 65536));
            s0 |= s == 0.0f; s1 |= s == 1.0f; t0 |= t == 0.0f; t1 |= t == 1.0f;
        }
        CHECK(s0 && s1 && t0 && t1);
        CHECK_EQ(e2e_drawn[e2e_eval_draws - 1].pixels, 16);
        break;
    }
    case E2E_LINE:
        /* 0003: the width-1 line went as triangles (a 40x1 rectangle) */
        CHECK_EQ(d->f.triangle_count, 2);
        CHECK_EQ(e2e_drawn[e2e_eval_draws - 1].pixels, 40);
        break;
    case E2E_CLIP:
        /* 0006: the clear and three quads; the green one (the first draw
         * after the plane was enabled) clipped to the right half, the blue
         * one (after the equation changed) to the top half */
        CHECK_EQ(e2e_eval_draws, 4);
        CHECK_EQ(e2e_drawn[1].pixels, EW * EH);
        CHECK_EQ(e2e_drawn[2].pixels, EW * EH / 2);
        CHECK_EQ(e2e_drawn[3].pixels, EW * EH / 2);
        break;
    case E2E_SINCOS: {
        /* 0005: SIN and COS of constants folded exactly: the program only
         * moves constants, two of whose lanes are sinf(0.5) and
         * cosf(1.25) bit for bit (unpatched, lower_sincos approximates
         * them with a polynomial first) */
        const float sv = sinf(0.5f), cv = cosf(1.25f);
        bool sin_seen = false, cos_seen = false;
        for (unsigned i = 0; i < d->f.instruction_count; i++)
            CHECK_EQ(d->code[i].op, DRM_CHROME9_FRAGMENT_OP_MOV);
        for (unsigned c = 0; c < d->f.constant_count; c++)
            for (unsigned l = 0; l < 4; l++) {
                sin_seen |= !memcmp(&d->constants[c][l], &sv, 4);
                cos_seen |= !memcmp(&d->constants[c][l], &cv, 4);
            }
        CHECK(sin_seen && cos_seen);
        break;
    }
    case E2E_SINCOS_GLSL: {
        /* 0005 on the GLSL path: fsin of the constant 0.5 folded exactly,
         * a constant lane bit-equal to sinf(0.5) (unpatched, lower_sincos
         * replaces it with its polynomial, whose folded value differs) */
        const float sv = sinf(0.5f);
        bool sin_seen = false;
        for (unsigned c = 0; c < d->f.constant_count; c++)
            for (unsigned l = 0; l < 4; l++) sin_seen |= !memcmp(&d->constants[c][l], &sv, 4);
        if (!sin_seen) {
            fprintf(stderr, "sincos-glsl: no constant lane holds sinf(0.5) = %.9g bit for bit\n", sv);
            e2e_dump_program(d->code, d->f.instruction_count, (const uint32_t (*)[4])d->constants,
                             d->f.constant_count);
        }
        CHECK(sin_seen);
        break;
    }
    case E2E_PACK: {
        /* the packer: the coordinate's two lanes regrouped into one
         * varying, read by the TEX as is (the program's first
         * instruction: nothing builds the coordinate), its sample moved to
         * the colour; the vertices carry (s, t) in that varying's .xy */
        const struct drm_chrome9_fragment_instruction *c = d->code;
        const bool shape = d->f.instruction_count == 2 && c[0].op == DRM_CHROME9_FRAGMENT_OP_TEX && !c[0].sampler &&
                           !c[0].flags && c[0].src[0].file == DRM_CHROME9_FRAGMENT_FILE_VARYING &&
                           !c[0].src[0].modifier && c[0].src[0].index < DRM_CHROME9_FRAGMENT_MAX_VARYINGS &&
                           c[0].src[0].swizzle[0] == DRM_CHROME9_FRAGMENT_SWIZZLE_X &&
                           c[0].src[0].swizzle[1] == DRM_CHROME9_FRAGMENT_SWIZZLE_Y &&
                           c[0].dst.file == DRM_CHROME9_FRAGMENT_DEST_TEMP &&
                           c[1].op == DRM_CHROME9_FRAGMENT_OP_MOV && c[1].dst.file == DRM_CHROME9_FRAGMENT_DEST_COLOR &&
                           c[1].dst.writemask == 0xf && e2e_is_temp(&c[1].src[0], c[0].dst.index, true);
        if (!shape) {
            fprintf(stderr, "pack: the TEX coordinate is not one VARYING .xy read by the first instruction\n");
            e2e_dump_program(d->code, d->f.instruction_count, (const uint32_t (*)[4])d->constants,
                             d->f.constant_count);
        }
        CHECK(shape);
        CHECK_EQ(d->f.texture_count, 1);
        e2e_pack_varying = c[0].src[0].index;
        for (unsigned v = 0; v < d->f.triangle_count * 3; v++) {
            const double x = d->vertices[v].x_16_16 / 65536.0, y = d->vertices[v].y_16_16 / 65536.0;
            float s, t;
            memcpy(&s, &d->vertices[v].varying[e2e_pack_varying][0], 4);
            memcpy(&t, &d->vertices[v].varying[e2e_pack_varying][1], 4);
            /* corners at the window's edges (the driver's half-pixel
             * shift: -0.5), s from the left, t from the bottom row */
            CHECK((s == 0.0f || s == 1.0f) && (t == 0.0f || t == 1.0f));
            CHECK_EQ(s == 1.0f, x > EW / 2.0);
            CHECK_EQ(t == 1.0f, y < EH / 2.0);
        }
        CHECK_EQ(e2e_drawn[e2e_eval_draws - 1].pixels, EW * EH);
        break;
    }
    case E2E_PROXY:
        /* fx-chromeh6 part 6: the answers of this build. The driver
         * accepts Z16 with no depth binding (st's proxy template, the
         * texture of a TexImage) only with its llvmpipe fallback
         * (chrome9_resource.c chrome9_format_supported:
         * `(bindings & PIPE_BIND_DEPTH_STENCIL) || chrome9_sw_enabled()`),
         * which this build has not, and Z24 not at all without
         * CHROME9_EXPERIMENTAL_X8Z24: every depth proxy answers 0 before
         * 0007's level-0 branch can matter, and the real depth TexImage
         * fails the same driver test (GL_OUT_OF_MEMORY, 21.3.9 teximage.c
         * teximage(): TestProxyTexImage at :3096, the error at :3130). A
         * colour proxy is accepted. */
        CHECK_EQ(core->proxy_2d, 0);
        CHECK_EQ(core->proxy_2d24, 0);
        CHECK_EQ(core->proxy_big, 0);
        CHECK_EQ(core->proxy_color, 64);
        CHECK_EQ(core->real_error, 0x0505 /* GL_OUT_OF_MEMORY */);
        break;
    default:
        CHECK(0);
    }
}

static void e2e_scenario(const char *name, enum e2e_mode mode, bool kernel_present, bool window)
{
    const bool core_mode = mode >= E2E_POINT, texture = mode != E2E_CLEAR && !core_mode,
               glamor = mode == E2E_TEXTURE, flow = mode == E2E_FLOW, uniform = mode == E2E_UNIFORM;
    struct e2e_core core;
    memset(&core, 0, sizeof(core));
    e2e_kernel_present = kernel_present;
    setup();
    M.reached_target = e2e_reached_target;
    const struct accel_ops *ops = owner_start();
    CHECK(ops);
    check_presenting();
    attach_service();
    CHECK(hooked && hooked->layout && hooked->present_bo && hooked->present_window_bo);
    /* the client's lease: the registered owner's layout (adapter.c ld_open) */
    struct ciuki_w32_render3d_args la = { .kind = CIUKI_DRM_OPEN, .width = EW, .height = EH, .format = 32,
                                          .levels = mode == E2E_CLEAR ? 24 : 0, .generation = owner_fb.generation };
    CHECK_EQ(hooked->layout(hooked->ctx, &service, &la, &e2e_lease), 0);
    CHECK(e2e_lease.driver == CG_FAMILY_CHROME9 && e2e_lease.chipset == 0x7122u);
    /* a 24-bit depth request is granted the driver's Z16 (chrome9_owner.c layout) */
    CHECK_EQ(e2e_lease.depth_bits, mode == E2E_CLEAR ? 16u : 0u);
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
    if (core_mode) {
        e2e_core_draw(mode, &core);
    } else if (!texture) {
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
            program = e2e_program(flow || uniform ? e2e_flow_vs : e2e_vs,
                                  uniform ? e2e_uniform_fs : flow ? e2e_flow_fs : e2e_fs);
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
    /* fx-chromeh6 part 6 (finding 2): every draw of the frame was evaluated
     * (chrome9_fragment_ref.h) into the destination as the GPU writes it,
     * so the presented pixels are the GL result: the texels for the
     * texture scenarios, the scenario's formula for flow and uniform-zw. */
    unsigned checked = 0, pending = 0;
    for (unsigned i = 0; i < E2E_PENDING; i++) pending += e2e_pending[i].live;
    CHECK_EQ(pending, 0);   /* every accepted draw executed before the present */
    {
        if (e2e_eval_refused || e2e_eval_unresolved || !e2e_eval_draws || !e2e_eval_pixels) {
            fprintf(stderr, "evaluator: %u draws, %u refused (%s), %u not modelled, %u pixels\n", e2e_eval_draws,
                    e2e_eval_refused, e2e_eval_reason ? e2e_eval_reason : "-", e2e_eval_unresolved, e2e_eval_pixels);
            CHECK(0);
        }
        unsigned bad = 0;
        for (unsigned y = 0; y < EH; y++)
            for (unsigned x = 0; x < EW; x++) {
                uint32_t want, shown = kernel_present ? *kms_px(&front, x, y)
                    : ((const uint32_t *)(plane + PLANE_FRONT + (size_t)y * PLANE_PITCH))[x];
                unsigned tolerance;
                CHECK(e2e_expected(mode, x, y, &want, &tolerance));
                for (unsigned ch = 0; ch < 24; ch += 8) {
                    int d = (int)(shown >> ch & 0xffu) - (int)(want >> ch & 0xffu);
                    if ((unsigned)(d < 0 ? -d : d) > tolerance) {
                        if (bad++ < 8)
                            fprintf(stderr, "pixel %u,%u shown %06x, GL result %06x (tolerance %u)\n", x, y,
                                    shown & 0xffffffu, want, tolerance);
                        break;
                    }
                }
                checked++;
            }
        if (bad)
            fprintf(stderr, "presented handle %u offset %u pitch %u; shadow first touch %u, writebacks %u, "
                    "invalidates %u, stale %u\n", e2e_last_present.handle, e2e_last_present.offset,
                    e2e_last_present.pitch, M.shadow_first_touch, M.shadow_writebacks, M.shadow_invalidates,
                    M.shadow_stale_reads);
        CHECK_EQ(bad, 0);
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
         * verified by the model, which rasterizes no triangle; the
         * reference evaluator executes it (above). */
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
        /* glamor's copy and the fixed-function REPLACE: TEX of VARYING 0
         * .xy (texture-ff: projected, TEX_PROJECT, coordinate .xyww) moved
         * to the colour */
        if (glamor || mode == E2E_TEXTURE_FF) {
            const struct drm_chrome9_fragment_instruction *c = e2e_fp_code;
            const bool shape = e2e_fp_code_count == 2 && c[0].op == DRM_CHROME9_FRAGMENT_OP_TEX && !c[0].sampler &&
                               c[0].flags == (mode == E2E_TEXTURE_FF ? DRM_CHROME9_FRAGMENT_TEX_PROJECT : 0u) &&
                               c[0].dst.file == DRM_CHROME9_FRAGMENT_DEST_TEMP && c[1].op == DRM_CHROME9_FRAGMENT_OP_MOV &&
                               c[1].dst.file == DRM_CHROME9_FRAGMENT_DEST_COLOR && c[1].dst.writemask == 0xf &&
                               e2e_is_temp(&c[1].src[0], c[0].dst.index, true);
            if (!shape) {
                e2e_dump_program(e2e_fp_code, e2e_fp_code_count, (const uint32_t (*)[4])e2e_fp_constants,
                                 e2e_fp_constant_count);
                CHECK(0);
            }
        }
        if (flow) {
            const char *why = e2e_flow_shape();
            if (why) {
                fprintf(stderr, "flow program: %s\n", why);
                e2e_dump_program(e2e_fp_code, e2e_fp_code_count, (const uint32_t (*)[4])e2e_fp_constants,
                                 e2e_fp_constant_count);
                CHECK(0);
            }
            unsigned tried = 0;
            e2e_flow_mutants_refused = e2e_flow_mutants(&tried);
            CHECK_EQ(e2e_flow_mutants_refused, tried);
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
    } else if (mode == E2E_CLEAR) {
        /* the clear went to the 3D engine with the colour as its constant
         * (IEEE single: 1.0, 0.25, 0.0, 1.0) */
        CHECK(e2e_clear_seen && e2e_fragment_programs >= 1);
        float c[4];
        memcpy(c, e2e_clear_constant, sizeof(c));
        CHECK(c[0] == 1.0f && c[1] == 0.25f && c[2] == 0.0f && c[3] == 1.0f);
    } else {
        e2e_core_check(mode, &core);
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
    if (core.tex) glDeleteTextures_(1, &core.tex);
    if (core.program) glDeleteProgramsARB_(1, &core.program);
    if (core.glsl) glDeleteProgram_(core.glsl);
    free(texels);
    cm_destroy(ctx);
    cm_platform_shutdown();
    unsigned leftover = 0;
    for (unsigned i = 0; i < E2E_ALIASES; i++) leftover += e2e_aliases[i].live;
    CHECK_EQ(leftover, 0);
    CHECK_EQ(e2e_maps, e2e_unmaps);
    /* No live client mapping was revoked under the client. fx-h6land: the
     * shared shmem service (linuxdrm/shmem.c) revokes each GEM object's
     * backing file at its release, which names that file's own address
     * space, never the client's. */
    CHECK(revocations <= REVOKED_SPACES);
    unsigned client_revocations = 0;
    for (unsigned i = 0; i < revocations; i++) client_revocations += revoked_space[i] == e2e_client_space;
    CHECK_EQ(client_revocations, 0);
    CHECK_EQ(linuxdrm_close(e2e_file), 0);
    e2e_file = NULL;
    CHECK_EQ(M.violations, 0);
    CHECK_EQ(M.shadow_stale_reads, 0);
    owner_stats(&os);
    CHECK(!os.lost && !service.quarantined);
    stop_ok(ops);                 /* the owner's stop order; no heap block, DMA page or vmap left */
    free(plane);
    char claim[640];
    if (mode == E2E_CLEAR)
        snprintf(claim, sizeof(claim), "the clear's constant 1.0/0.25/0.0/1.0 in its fragment program");
    else if (glamor)
        snprintf(claim, sizeof(claim), "glamor's copy program sent as TEX of VARYING 0 .xy moved to the colour, "
                 "with the 64x48 BGRA8888 nearest texture, whose object holds every texel (tiled or linear)");
    else if (mode == E2E_TEXTURE_FF)
        snprintf(claim, sizeof(claim), "the fixed-function REPLACE program sent as a projected TEX "
                 "(TEX_PROJECT) of VARYING 0 moved to the colour, with the 64x48 BGRA8888 nearest texture, whose "
                 "object holds every texel");
    else if (flow)
        snprintf(claim, sizeof(claim), "the flow program decoded as six instructions: TEX at VARYING 0 .xy + "
                 "VARYING %u .xy (gl_TexCoord[0] + nudge), the varying branch flattened to one CMP choosing "
                 "vec4(tint, 1) (VARYING %u) or the sample on 0.25 - tint.z, the loop of inlined bound 3 fully "
                 "unrolled (its first iteration c * 1.0 the first MAD's addend, the other two MADs by 0.5), no "
                 "branch and no KILL (%u one-step mutants of the program refused by the same check); the "
                 "texture's object holds every texel", e2e_flow_varyings[1], e2e_flow_varyings[2],
                 e2e_flow_mutants_refused);
    else if (uniform)
        snprintf(claim, sizeof(claim), "a uniform vec4 read as .zw compiled to one fragment program reading "
                 "u.zw = 0.75/1.0 from its constants, with TEX of the 64x48 BGRA8888 nearest texture, whose object "
                 "holds every texel");
    else if (mode == E2E_POINT)
        snprintf(claim, sizeof(claim), "0002: the size-2.6 point as two triangles with every corner on a "
                 "pixel edge (no 1/8 bias), 9 pixels");
    else if (mode == E2E_SPRITE)
        snprintf(claim, sizeof(claim), "0002/0004: the size-4 sprite as the exact square (corners on pixel "
                 "edges, no bias) with its texture coordinate replaced (0 and 1 at the corners), 16 pixels");
    else if (mode == E2E_LINE)
        snprintf(claim, sizeof(claim), "0003: the width-1 line as two triangles, 40 pixels");
    else if (mode == E2E_CLIP)
        snprintf(claim, sizeof(claim), "0006: the first draw after enabling the plane clipped (1536 of 3072 "
                 "pixels), and the draw after its equation changed clipped by the new plane (1536)");
    else if (mode == E2E_SINCOS)
        snprintf(claim, sizeof(claim), "SIN/COS of literal constants folded exactly: the program only moves "
                 "constants holding sinf(0.5) and cosf(1.25) bit for bit (the 21.3.9 state tracker folds them "
                 "before its NIR lowering, with or without 0005)");
    else if (mode == E2E_SINCOS_GLSL)
        snprintf(claim, sizeof(claim), "0005 on the GLSL path: sin(b ? 0.5 : 0.75) under if (b), the inner "
                 "condition evaluated by nir_opt_if and the dead branch removed before the first "
                 "nir_opt_algebraic, folded exactly (a constant lane holds sinf(0.5) bit for bit)");
    else if (mode == E2E_PACK)
        snprintf(claim, sizeof(claim), "the varying packer: vec2(a.x, b.x) from two varyings regrouped into "
                 "VARYING %u .xy, read by the first instruction, a TEX moved to the colour, with (s, t) at the "
                 "quad's corners", e2e_pack_varying);
    else
        snprintf(claim, sizeof(claim), "proxy answers 2D Z16 64x64 %d, 2D Z24 64x64 %d, 2D Z16 2048x2048 %d, "
                 "colour 64x64 %d, and the real Z16 TexImage error %#x (GL_OUT_OF_MEMORY): without the llvmpipe "
                 "fallback the driver refuses a depth texture before 0007's level-0 branch can change an answer",
                 core.proxy_2d, core.proxy_2d24, core.proxy_big, core.proxy_color, core.real_error);
    char evaluated[400];
    snprintf(evaluated, sizeof(evaluated), "reference evaluator (chrome9_fragment_ref.h): %u draws evaluated, "
             "%u pixels written as the GPU writes them (%u plain and %u snooped GART accesses, %u killed); all "
             "%u presented pixels equal to the GL result (%s)", e2e_eval_draws, e2e_eval_pixels, e2e_eval_plain,
             e2e_eval_snooped, e2e_eval_killed, checked,
             mode == E2E_FLOW      ? "2 x the sample or vec4(tint, 1), within 1"
             : mode == E2E_UNIFORM ? "(u.zw, c.x, tint.x) x 3, within 1"
             : mode == E2E_CLEAR   ? "the clear colour and the green triangle's interior, within 1"
             : mode == E2E_POINT   ? "a 3x3 green square at columns 19..21, GL rows 14..16"
             : mode == E2E_SPRITE  ? "the sprite's 4x4 pixels the texels (2i+1, 2j+1) of its 8x8 texture"
             : mode == E2E_LINE    ? "the 40 fragments x = 10..49 of GL row 20"
             : mode == E2E_CLIP    ? "the red, green and blue quadrants the two planes leave"
             : mode == E2E_SINCOS  ? "(sin 0.5, cos 1.25, 0), within 1"
             : mode == E2E_PROXY   ? "the clear"
             : mode == E2E_SINCOS_GLSL ? "(sin 0.5, 0, 0), within 1"
             : mode == E2E_PACK    ? "the texels (x / 8, gy / 6) of the 8x8 texture, exactly"
                                   : "the texels, exactly");
    printf("PASS e2e-%s: Mesa 26.2.2 Chrome9 driver on the CiukiOS Gallium 21.3.9 core (%s) and the Chrome9 module "
           "bound by the display owner: %u kernel requests to create the screen and context, %u for the frame "
           "(%u fragment programs, %u COPY_RECT, %u model BitBLTs), %u client maps (largest %u pages, all "
           "unmapped); %u presents (%s): %u pixels equal to the client's colour object; %s; %s; %u window pixels "
           "from the held object; teardown: owner stopped, no mapping, heap block or DMA page left\n",
           name, renderer, create_reqs, frame_reqs, e2e_fragment_programs, e2e_copy_rects, M.blits - blits0,
           e2e_maps, e2e_map_pages_max, e2e_presents_asked,
           kernel_present ? "the owner's present_bo: GEM_CPU_ACCESS, then the rows into the DDX's front"
                          : "kernel -ENOTTY, the driver's transfer readback into the client plane",
           compared, evaluated,
           claim, window_boxes);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s clear|texture|texture-readback|texture-ff|window|flow|uniform-zw|point|sprite|"
                "line|clip|sincos|proxy|sincos-glsl|pack\n", argv[0]);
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
    else if (!strcmp(argv[1], "point")) e2e_scenario("point", E2E_POINT, true, false);
    else if (!strcmp(argv[1], "sprite")) e2e_scenario("sprite", E2E_SPRITE, true, false);
    else if (!strcmp(argv[1], "line")) e2e_scenario("line", E2E_LINE, true, false);
    else if (!strcmp(argv[1], "clip")) e2e_scenario("clip", E2E_CLIP, true, false);
    else if (!strcmp(argv[1], "sincos")) e2e_scenario("sincos", E2E_SINCOS, true, false);
    else if (!strcmp(argv[1], "proxy")) e2e_scenario("proxy", E2E_PROXY, true, false);
    else if (!strcmp(argv[1], "sincos-glsl")) e2e_scenario("sincos-glsl", E2E_SINCOS_GLSL, true, false);
    else if (!strcmp(argv[1], "pack")) e2e_scenario("pack", E2E_PACK, true, false);
    else { fprintf(stderr, "unknown scenario %s\n", argv[1]); return 2; }
    CHECK_EQ(M.shadow_live, 0);
    free(M.shadow);
    free(M.vram);
    return 0;
}
