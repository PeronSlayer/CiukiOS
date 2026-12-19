/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 2: end to end on the host. The CiukiOS Gallium module
 * (libciuki-gallium.so: Mesa 21.3.9 st/mesa + the unmodified svga pipe
 * driver and svga/drm winsys, family CG_FAMILY_SVGA, libdrm personality)
 * talks through cm_display.ioctl to the Linux 6.1.100 vmwgfx module on the
 * shared linuxdrm layer (round 4: linuxdrm_open/ioctl, vmw_port_map,
 * vmw_port_present), which drives the
 * independent SVGA II model of vmwgfx_svga_model.h. The channel is the
 * transport the CiukiOS kernel provides (docs/design/f7-family-vmware-svga3d.md
 * S8; the libdrm personality of the module is fx-gpuplat's libdrm.c): DRM
 * requests go 1:1 to linuxdrm_ioctl with the argument copied in and the
 * bytes upstream drm_ioctl wrote back (linuxdrm_ioctl_out) copied back;
 * CG_DRM_IOCTL_MAP (cg_drm.h) returns a
 * contiguous CPU alias of the buffer object's own pages, CG_DRM_IOCTL_UNMAP
 * drops it.
 *
 * Guest memory is one memfd: the "kernel" view is a mapping of the whole
 * file, a bus address is BUS_BASE + file offset, and a client mapping maps
 * each page of the object (MAP_SHARED|MAP_FIXED) into one reserved range,
 * so the client, the port and the device model all see the same bytes.
 * When the port revokes a mapping (io->unmap: TTM move or release) the
 * alias becomes PROT_NONE; the next client access faults and the SIGSEGV
 * handler maps the object again through vmw_port_map, as Linux's fault
 * handler (ttm_bo_vm_fault) would. VRAM (BAR1) is a second memfd: an
 * object resident in VRAM is mapped from its aperture range (the host
 * harness allows that; on CiukiOS it is the owner's D2 policy).
 *
 * The model does not rasterize: rendering is checked as the verified
 * command streams the device received (ids, payloads, MOB/page checks),
 * never as pixels it did not compute. A host-to-guest SURFACE_DMA writes a
 * pattern derived from the surface id (model_surface_pattern), so the
 * presented bytes are device-written bytes. Round 3: CG_DRM_IOCTL_PRESENT
 * goes to vmw_port_present with the owner's placement (PRESENT_X,
 * PRESENT_Y) on screen 0 (the GPU present, decision S11.2); the
 * "-readback" scenarios answer it -ENOTTY as a kernel without the request's
 * side does, so the family's CPU readback runs. One scenario per
 * invocation.
 *
 * fx-drmrender: the "-probe" scenarios create WineD3D's capability screen
 * (read_only, no plane, opengl32's cm_device_probe) on a render client: the
 * Linux file is opened LINUXDRM_OPEN_RENDER_ONLY, so upstream drm_ioctl's
 * drm_ioctl_permit (Linux v6.1.100) answers every request as for a
 * /dev/dri/renderD file, and the private PRESENT is refused -EACCES as
 * adapter.c ld_private refuses it to a render client. */
#define _GNU_SOURCE
#include "vmwgfx_svga_model.h"
#include "vmw_port.h"
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include <errno.h>
#include <signal.h>
#include <linux/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); \
    if (_a != _b) { fprintf(stderr, "%s:%d: %s == %lld, expected %s == %lld\n", __FILE__, __LINE__, #a, _a, #b, _b); exit(1); } } while (0)

static struct svga_model M;
static struct vmw_port *port;
static struct linuxdrm_file *file;
static bool verbose;
static char last_log[256];

/* ---- tracking heap (the layer's platform alloc) ----------------------------- */
struct block { struct block *next; size_t bytes; void *pc[6]; };
static struct block *blocks;
static unsigned live_blocks, baseline_blocks;
static void *t_alloc(void *ctx, size_t n)
{
    (void)ctx;
    struct block *b = malloc(sizeof(*b) + n + 16);
    if (!b) return NULL;
    b->bytes = n; b->next = blocks; blocks = b; live_blocks++;
    memset(b->pc, 0, sizeof(b->pc));
    void **fp = __builtin_frame_address(0);
    for (unsigned i = 0; i < 6 && fp && !((uintptr_t)fp & 7); i++) {
        b->pc[i] = fp[1];
        void **next = (void **)fp[0];
        if (next <= fp) break;
        fp = next;
    }
    return (char *)(b + 1) + 16;
}
/* The layer's process-wide state that outlives a bind (as
 * vmwgfx_port_test.c): upstream radix-tree's per-CPU preload pool
 * (idr_preload) and the current task's struct pid (ldrm_set_pid). */
extern void linuxdrm__idr_preload(unsigned int gfp);
extern void linuxdrm__ldrm_set_pid(uint32_t pid);
static bool allocated_in(const struct block *b, const void *fn)
{
    uintptr_t start = (uintptr_t)fn;
    for (unsigned i = 0; i < 6; i++)
        if ((uintptr_t)b->pc[i] >= start && (uintptr_t)b->pc[i] - start < 512) return true;
    return false;
}
static unsigned module_blocks(void)
{
    unsigned n = 0, pids = 0;
    for (struct block *b = blocks; b; b = b->next) {
        bool pid = allocated_in(b, (const void *)&linuxdrm__ldrm_set_pid);
        n += !pid && !allocated_in(b, (const void *)&linuxdrm__idr_preload);
        pids += pid;
    }
    CHECK(pids <= 1);
    CHECK(n <= live_blocks);
    return n;
}
static void t_free(void *ctx, void *p)
{
    (void)ctx;
    struct block *b = (struct block *)((char *)p - 16) - 1;
    for (struct block **at = &blocks; *at; at = &(*at)->next)
        if (*at == b) { *at = b->next; live_blocks--; free(b); return; }
    fprintf(stderr, "free of an unknown block\n");
    exit(1);
}

/* ---- guest memory: one memfd ------------------------------------------------ */
#define DMA_PAGES 65536u                 /* 256 MiB of sparse guest memory */
#define BUS_BASE 0x10000000ull           /* below 4 GiB, as the port's contract requires */
static int dma_fd = -1, vram_fd = -1;
static uint8_t *kbase;
static uint8_t used[DMA_PAGES];
static uint32_t alloc_bytes[DMA_PAGES];   /* size of the allocation starting at a page */
static uint64_t dma_live_pages;

static void *t_dma_alloc_run(void *ctx, uint32_t n, uint32_t limit, uint32_t *bus)
{
    (void)ctx;
    size_t bytes = (size_t)n * 4096u;
    if (!n || BUS_BASE + (uint64_t)DMA_PAGES * 4096 - 1 > limit) return NULL;
    for (uint32_t first = 0, run = 0, i = 0; i < DMA_PAGES; i++) {
        if (used[i]) { run = 0; first = i + 1; continue; }
        if (++run < n) continue;
        /* The model sees guest memory through its window (M.window over
         * kbase, page liveness in used[]). */
        model_lock(&M);
        memset(used + first, 1, n);
        uint8_t *v = kbase + (uint64_t)first * 4096;
        memset(v, 0, bytes);             /* the layer's contract: zeroed pages */
        *bus = (uint32_t)(BUS_BASE + (uint64_t)first * 4096);
        alloc_bytes[first] = (uint32_t)bytes;
        model_unlock(&M);
        dma_live_pages += n;
        return v;
    }
    return NULL;
}
static void t_dma_free_run(void *ctx, void *v, uint32_t bus, uint32_t n)
{
    (void)ctx;
    size_t bytes = (size_t)n * 4096u;
    uint32_t first = (uint32_t)((bus - BUS_BASE) / 4096);
    CHECK(bus >= BUS_BASE && first < DMA_PAGES && v == kbase + (uint64_t)first * 4096);
    CHECK(used[first] && alloc_bytes[first] == bytes);
    model_lock(&M);
    memset(used + first, 0, n);
    alloc_bytes[first] = 0;
    model_unlock(&M);
    dma_live_pages -= n;
}
static void *t_dma_alloc(void *ctx, uint32_t *bus) { return t_dma_alloc_run(ctx, 1, 0xffffffffu, bus); }
static void t_dma_free(void *ctx, void *v, uint32_t bus) { t_dma_free_run(ctx, v, bus, 1); }

/* Multi-page kernel maps (vmap): the same aliasing as a client map. */
static unsigned vmaps_live;
static void *t_vmap(void *ctx, void *const *virt, const uint32_t *bus, uint32_t pages, int caching)
{
    (void)ctx; (void)virt; (void)caching;
    uint8_t *a = mmap(NULL, (size_t)pages * 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (a == MAP_FAILED) return NULL;
    for (unsigned i = 0; i < pages; i++)
        if (mmap(a + (size_t)i * 4096, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, dma_fd,
                 (off_t)(bus[i] - BUS_BASE)) == MAP_FAILED) { munmap(a, (size_t)pages * 4096); return NULL; }
    vmaps_live++;
    return a;
}
static void t_vunmap(void *ctx, void *a, uint32_t pages) { (void)ctx; munmap(a, (size_t)pages * 4096); vmaps_live--; }

/* ---- client mappings -------------------------------------------------------- */
#define ALIASES 512
struct alias { bool live, revoked; uint64_t handle, bytes; uint8_t *addr; };
static struct alias aliases[ALIASES];
static unsigned maps, unmaps, revocations, refaults, iomem_maps, max_pages_mapped;
static linuxdrm_u64 map_bus[1u << 16];

/* vmw_port_map, then each page of the object at its place in the range. */
static int map_pages(struct alias *a)
{
    uint32_t pages = 0;
    bool iomem = false;
    uint32_t want = (uint32_t)((a->bytes + 4095) / 4096);
    if (want > (1u << 16)) return -E2BIG;
    int e = vmw_port_map(file, a->handle, map_bus, 1u << 16, &pages, &iomem);
    if (e) return e;
    if (pages < want) return -EINVAL;
    if (iomem) iomem_maps++;
    if (want > max_pages_mapped) max_pages_mapped = want;
    for (uint32_t i = 0; i < want; i++) {
        int fd = iomem ? vram_fd : dma_fd;
        uint64_t off = iomem ? map_bus[i] - 0xe0000000u : map_bus[i] - BUS_BASE;
        if (mmap(a->addr + (size_t)i * 4096, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, (off_t)off) ==
            MAP_FAILED)
            return -ENOMEM;
    }
    return 0;
}

static struct alias *alias_at(const void *p)
{
    for (unsigned i = 0; i < ALIASES; i++) {
        struct alias *a = &aliases[i];
        if (a->live && (const uint8_t *)p >= a->addr && (const uint8_t *)p < a->addr + ((a->bytes + 4095) & ~4095ull))
            return a;
    }
    return NULL;
}

/* The port revokes [offset, offset + bytes) of the device's mmap space
 * (unmap_mapping_range of TTM's ttm_bo_unmap_virtual). */
static void t_unmap(void *ctx, const void *mapping, linuxdrm_u64 offset, linuxdrm_u64 bytes)
{
    (void)ctx; (void)mapping;
    for (unsigned i = 0; i < ALIASES; i++) {
        struct alias *a = &aliases[i];
        if (!a->live || a->revoked || a->handle >= offset + bytes || offset >= a->handle + a->bytes) continue;
        size_t len = (a->bytes + 4095) & ~4095ull;
        CHECK(mmap(a->addr, len, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == a->addr);
        a->revoked = true;
        revocations++;
    }
}

/* A client access to a revoked mapping: map the object again. */
static void on_segv(int sig, siginfo_t *si, void *uc)
{
    (void)uc;
    struct alias *a = alias_at(si->si_addr);
    if (a && a->revoked && map_pages(a) == 0) {
        a->revoked = false;
        refaults++;
        return;
    }
    static const char msg[] = "e2e: SIGSEGV outside a revoked client mapping\n";
    (void)!write(2, msg, sizeof(msg) - 1);
    signal(sig, SIG_DFL);
}

/* ---- the kernel channel (cm_display.ioctl) --------------------------------- */
static int u_read(void *ctx, void *dst, linuxdrm_u64 a, uint32_t n) { (void)ctx; memcpy(dst, (const void *)(uintptr_t)a, n); return 0; }
static int u_write(void *ctx, linuxdrm_u64 a, const void *src, uint32_t n) { (void)ctx; memcpy((void *)(uintptr_t)a, src, n); return 0; }
static const struct linuxdrm_user USER = {NULL, u_read, u_write};

#define LOGN 4096
static uint32_t req_log[LOGN];
static int req_ret[LOGN];
static unsigned nreq, execbufs, execbuf_fail;
#define DRM_COMMAND_BASE_ 0x40u   /* include/uapi/drm/drm.h:1127 DRM_COMMAND_BASE */
#define DRM_VMW_EXECBUF_ 12u      /* include/uapi/drm/vmwgfx_drm.h:57 DRM_VMW_EXECBUF */

/* Round 3: the kernel side of CG_DRM_IOCTL_PRESENT, or -ENOTTY. */
static bool kernel_present;
enum { PRESENT_X = 32, PRESENT_Y = 16 };
static unsigned presents_asked, presents_done;
static struct cg_drm_present last_present;
/* fx-drmrender: the client is a render client (-probe scenarios). */
static bool render_only;
static unsigned render_refused;

static int channel(void *opaque, unsigned request, void *argument, size_t bytes)
{
    (void)opaque;
    if (request == CG_DRM_IOCTL_PRESENT) {
        const struct cg_drm_present *pr = argument;
        CHECK_EQ(bytes, sizeof(*pr));
        presents_asked++;
        last_present = *pr;
        if (render_only) return -EACCES;   /* adapter.c ld_private: the lease holder's request */
        if (!kernel_present || !file) return -ENOTTY;   /* drm_ioctl: a foreign ioctl type */
        struct vmw_port_present vp = {pr->handle, pr->offset, pr->pitch, pr->width, pr->height, pr->cpp,
                                      PRESENT_X, PRESENT_Y};
        int r = vmw_port_present(file, &vp);
        if (r) fprintf(stderr, "e2e: PRESENT -> %d (port log: %s)\n", r, last_log);
        else presents_done++;
        return r;
    }
    if (request == CG_DRM_IOCTL_UNMAP) {
        struct cg_drm_unmap *u = argument;
        CHECK_EQ(bytes, sizeof(*u));
        struct alias *a = alias_at((const void *)(uintptr_t)u->address);
        if (!a || a->addr != (uint8_t *)(uintptr_t)u->address || u->bytes != a->bytes) return -EINVAL;
        munmap(a->addr, (a->bytes + 4095) & ~4095ull);
        a->live = false;
        unmaps++;
        return 0;
    }
    if (request == CG_DRM_IOCTL_MAP) {
        struct cg_drm_map *m = argument;
        CHECK_EQ(bytes, sizeof(*m));
        /* The winsys maps read/write (vmw_screen_ioctl.c:691). */
        CHECK_EQ(m->prot, PROT_READ | PROT_WRITE);
        struct alias *a = NULL;
        for (unsigned i = 0; i < ALIASES && !a; i++) if (!aliases[i].live) a = &aliases[i];
        if (!a || !m->bytes) return -ENOMEM;
        size_t len = (m->bytes + 4095) & ~4095ull;
        uint8_t *addr = mmap(NULL, len, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (addr == MAP_FAILED) return -ENOMEM;
        *a = (struct alias){true, false, m->offset, m->bytes, addr};
        int e = map_pages(a);
        if (e) {
            fprintf(stderr, "e2e: MAP of handle %#llx, %llu bytes -> %d (port log: %s)\n",
                    (unsigned long long)m->offset, (unsigned long long)m->bytes, e, last_log);
            munmap(addr, len); a->live = false; return e;
        }
        m->address = (uintptr_t)addr;
        maps++;
        return 0;
    }
    if (!file) {
        int e = linuxdrm_open(vmw_port_device(port), (uint32_t)getpid(), render_only ? LINUXDRM_OPEN_RENDER_ONLY : 1,
                              &file);
        if (e) return e;
    }
    uint8_t k[4096];
    if (bytes != _IOC_SIZE(request) || bytes > sizeof(k)) return -EINVAL;
    if (bytes) memcpy(k, argument, bytes);
    int r = linuxdrm_ioctl(file, request, bytes ? k : NULL, (uint32_t)bytes, (linuxdrm_u64)(uintptr_t)argument, &USER);
    uint32_t out = linuxdrm_ioctl_out(vmw_port_device(port), request, (uint32_t)bytes);
    if (out) memcpy(argument, k, out);
    if (nreq < LOGN) { req_log[nreq] = request; req_ret[nreq] = r; }
    if (r == -EACCES) render_refused++;   /* fx-drmrender: drm_ioctl_permit's refusal */
    if (r && verbose)
        fprintf(stderr, "e2e: request %u %#010x (nr %#x) -> %d (port log: %s)\n", nreq, request, _IOC_NR(request), r,
                last_log);
    nreq++;
    if (_IOC_TYPE(request) == 'd' && _IOC_NR(request) == DRM_COMMAND_BASE_ + DRM_VMW_EXECBUF_) {
        execbufs++;
        if (r) {
            execbuf_fail++;
            fprintf(stderr, "e2e: EXECBUF -> %d (last port log: %s)\n", r, last_log);
        }
    }
    return r;
}

/* ---- owner services ------------------------------------------------------------ */
static uint32_t t_port_read(void *ctx, uint32_t p) { (void)ctx; return model_port_read_locked(&M, p); }
static void t_port_write(void *ctx, uint32_t p, uint32_t v) { (void)ctx; model_port_write_locked(&M, p, v); }
static linuxdrm_u64 t_now(void *ctx) { (void)ctx; return M.clock_ns; }
static void t_delay(void *ctx, unsigned us) { (void)ctx; M.clock_ns += (uint64_t)us * 1000; }
static void t_step(void *ctx) { (void)ctx; model_step_locked(&M); }
static unsigned log_lines;
static void t_log(void *ctx, const char *s)
{
    (void)ctx;
    log_lines++;
    snprintf(last_log, sizeof(last_log), "%s", s);
    if (verbose) fprintf(stderr, "  [port %u] %s\n", log_lines, s);
}

/* The model's default device capabilities are placeholders (0x1000 + index)
 * for the transport tests; a pipe driver reads them as format and limit
 * capabilities, so this fixture describes a VGPU10 host explicitly (Linux
 * 6.1.100 device_include/svga3d_devcaps.h): every DX format index
 * (SVGA3D_DEVCAP_DXFMT_X8R8G8B8 = 100 .. SVGA3D_DEVCAP_DXFMT_BC7_UNORM_SRGB =
 * 256, minus the non-format indices 244-250) supports SUPPORTED |
 * SHADER_SAMPLE | COLOR_RENDERTARGET | DEPTH_RENDERTARGET | BLENDABLE |
 * MIPS | ARRAY | VOLUME | DX_VERTEX_BUFFER (:356-364, no MULTISAMPLE);
 * SM 4.1 and 5 without GL 4.3; no multisampling or logic ops; limits of
 * the size VMware/VirtualBox report. Not a pixel model: no rendering result
 * depends on it, only which formats and shader model Mesa may use. */
static void fixture_vgpu10_caps(void)
{
    for (unsigned i = 100; i <= 256; i++) M.devcaps[i] = 0x1ffu;
    for (unsigned i = 244; i <= 250; i++) M.devcaps[i] = 0;
    M.devcaps[244] = 1;                    /* SVGA3D_DEVCAP_SM41 */
    M.devcaps[258] = 1;                    /* SVGA3D_DEVCAP_SM5 */
    M.devcaps[259] = 0;                    /* SVGA3D_DEVCAP_MULTISAMPLE_8X */
    M.devcaps[260] = 0;                    /* SVGA3D_DEVCAP_MAX_FORCED_SAMPLE_COUNT */
    M.devcaps[261] = 0;                    /* SVGA3D_DEVCAP_GL43 */
    M.devcaps[21] = 2048;                  /* SVGA3D_DEVCAP_MAX_VOLUME_EXTENT */
    M.devcaps[24] = 16;                    /* SVGA3D_DEVCAP_MAX_TEXTURE_ANISOTROPY */
    M.devcaps[64] = 8;                     /* SVGA3D_DEVCAP_MAX_SIMULTANEOUS_RENDER_TARGETS */
    M.devcaps[97] = 32;                    /* SVGA3D_DEVCAP_DX_MAX_VERTEXBUFFERS */
    M.devcaps[98] = 14;                    /* SVGA3D_DEVCAP_DX_MAX_CONSTANT_BUFFERS */
    float f = 63.0f;                       /* SVGA3D_DEVCAP_MAX_POINT_SIZE, a float cap */
    memcpy(&M.devcaps[17], &f, 4);
    f = 1.0f;                              /* SVGA3D_DEVCAP_MAX_LINE_WIDTH, MAX_AA_LINE_WIDTH */
    memcpy(&M.devcaps[89], &f, 4);
    memcpy(&M.devcaps[90], &f, 4);
}

/* A legacy (VGPU9, host-backed) VirtualBox host: the FIFO 3D caps block
 * holds one SVGA3D_FIFO_CAPS_RECORD_DEVCAPS record (linux:svga_reg.h:502-513)
 * with a pair for every legacy index 0-94 of svga3d_devcaps.h. Mesa's VGPU9
 * path requires shader model 3.0 (svga_screen.c:1058-1066:
 * SVGA3DVSVERSION_30 = 7, SVGA3DPSVERSION_30 = 13, svga3d_shaderdefs.h);
 * every SURFACEFMT index gets upstream's SVGA3D_FORMAT_POSITIVE operation
 * mask (svga3d_types.h:566-578); limits as above. Not a pixel model. */
static void fixture_legacy_caps(void)
{
    static const uint8_t surfacefmt[] = {32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51,
                                         52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 65, 66, 67, 68, 69, 75, 79, 80, 81, 82,
                                         83, 91};
    const uint32_t positive = 0x1u | 0x2u | 0x4u | 0x8u | 0x10u | 0x40u | 0x80u | 0x100u | 0x400u | 0x800u | 0x1000u |
                              0x2000u | 0x4000u | 0x8000u | 0x10000u | 0x20000u | 0x80000u | 0x100000u | 0x400000u |
                              0x800000u;          /* SVGA3D_FORMAT_POSITIVE */
    uint32_t v[95];
    memset(v, 0, sizeof(v));
    float pt = 63.0f, lw = 1.0f;
    v[0] = 1; v[1] = 8; v[2] = 8; v[3] = 6; v[4] = 7; v[5] = 1; v[6] = 13; v[7] = 1; v[8] = 4; v[9] = 1; v[10] = 1;
    v[11] = 4; v[12] = 1; v[13] = 1; v[14] = 1; v[15] = 1; v[16] = 1; memcpy(&v[17], &pt, 4); v[18] = 16;
    v[19] = 8192; v[20] = 8192; v[21] = 2048; v[22] = 8192; v[23] = 8192; v[24] = 16; v[25] = 0x1fffff;
    v[26] = 0xfffff; v[27] = 0xffff; v[28] = 0xffff; v[29] = 32; v[30] = 32; v[31] = 1;
    for (unsigned i = 0; i < sizeof(surfacefmt); i++) v[surfacefmt[i]] = positive;
    v[63] = 4; v[64] = 4; v[74] = 1; v[77] = 256; v[78] = 32768; v[87] = 1; v[88] = 1;
    memcpy(&v[89], &lw, 4); memcpy(&v[90], &lw, 4);
    uint32_t *rec = &M.fifo[SVGA_FIFO_3D_CAPS];
    rec[0] = 2 + 95 * 2;                 /* SVGA3dCapsRecordHeader.length, in words */
    rec[1] = SVGA3D_FIFO_CAPS_RECORD_DEVCAPS;
    for (unsigned i = 0; i < 95; i++) { rec[2 + 2 * i] = i; rec[3 + 2 * i] = v[i]; }
    rec[2 + 2 * 95] = 0;                 /* no further record */
}

static void port_up(enum model_profile p)
{
    model_init(&M, p);
    M.cb_sync = false;
    M.window = kbase;
    M.window_live = used;
    M.window_bus = BUS_BASE;
    M.window_bytes = (uint64_t)DMA_PAGES * 4096;
    if (p == PROFILE_VBOX_VGPU10) fixture_vgpu10_caps();
    else fixture_legacy_caps();
    /* BAR1 as a memfd so VRAM objects can be aliased like the hardware aperture. */
    free(M.vram);
    vram_fd = memfd_create("svga-vram", MFD_CLOEXEC);
    CHECK(vram_fd >= 0 && ftruncate(vram_fd, M.vram_bytes) == 0);
    M.vram = mmap(NULL, M.vram_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, vram_fd, 0);
    CHECK(M.vram != MAP_FAILED);
    /* The shared layer's platform (once per process), then the owner's
     * port accessors (round 4: the module binds through linuxdrm). */
    static const struct linuxdrm_platform platform = {
        .ctx = &M, .alloc = t_alloc, .free = t_free, .now_ns = t_now, .delay_us = t_delay, .step = t_step,
        .log = t_log, .dma_alloc = t_dma_alloc, .dma_free = t_dma_free, .unmap = t_unmap,
        .dma_alloc_run = t_dma_alloc_run, .dma_free_run = t_dma_free_run, .vmap = t_vmap, .vunmap = t_vunmap,
    };
    CHECK_EQ(linuxdrm_init(&platform), 0);
    baseline_blocks = module_blocks();
    struct vmw_port_io io = { .ctx = &M, .port_read = t_port_read, .port_write = t_port_write };
    struct vmw_port_config cfg = {
        .pci_device = 0x0405, .subsystem_vendor = 0x15ad, .subsystem_device = 0x0405,
        .io_base = M.io_base, .vram_base = 0xe0000000u, .vram_bytes = M.vram_bytes,
        .fifo_base = 0xfe000000u, .fifo_bytes = M.fifo_bytes, .fifo = M.fifo,
        .irq = 11, .ram_budget = 96u << 20, .scanout_in_vram = true,
        .vram = M.vram, .scanout_bytes = 1024u * 768u * 4u,
    };
    int e = vmw_port_create(&io, &cfg, &port);
    if (e) fprintf(stderr, "vmw_port_create: %d (%s)\n", e, last_log);
    CHECK_EQ(e, 0);
    CHECK(vmw_port_supports_3d(port));
}

/* ---- GL through cm_get_proc ------------------------------------------------------ */
typedef unsigned GLenum;
typedef unsigned GLbitfield;
typedef float GLfloat;
typedef int GLint;
static void (*glClearColor_)(GLfloat, GLfloat, GLfloat, GLfloat);
static void (*glClear_)(GLbitfield);
static void (*glFinish_)(void);
static const unsigned char *(*glGetString_)(GLenum);
static GLenum (*glGetError_)(void);
static void (*glBegin_)(GLenum);
static void (*glEnd_)(void);
static void (*glColor3f_)(GLfloat, GLfloat, GLfloat);
static void (*glVertex2f_)(GLfloat, GLfloat);
static void (*glGetIntegerv_)(GLenum, GLint *);   /* fx-drmrender */
static void load_gl(void)
{
#define L(v, n) do { *(void **)&v = cm_get_proc(n); CHECK(v); } while (0)
    L(glClearColor_, "glClearColor"); L(glClear_, "glClear"); L(glFinish_, "glFinish");
    L(glGetString_, "glGetString"); L(glGetError_, "glGetError"); L(glBegin_, "glBegin"); L(glEnd_, "glEnd");
    L(glColor3f_, "glColor3f"); L(glVertex2f_, "glVertex2f"); L(glGetIntegerv_, "glGetIntegerv");
#undef L
}
#define GL_COLOR_BUFFER_BIT 0x00004000u
#define GL_TRIANGLES 0x0004u
#define GL_VENDOR 0x1F00u
#define GL_RENDERER 0x1F01u
#define GL_MAX_TEXTURE_SIZE 0x0D33u          /* fx-drmrender: Khronos gl.h */
#define GL_MAX_TEXTURE_IMAGE_UNITS 0x8872u   /* glext.h (GL 2.0) */
#define GL_VERSION 0x1F02u

static void counts(const char *when)
{
    fprintf(stdout, "  device commands %s:", when);
    for (unsigned id = SVGA_3D_CMD_BASE; id < SVGA_3D_CMD_MAX; id++)
        if (M.cmd_count[id]) fprintf(stdout, " %u:%u", id, M.cmd_count[id]);
    fprintf(stdout, "\n");
}

static float f32(uint32_t w) { float f; memcpy(&f, &w, 4); return f; }

static void scenario(enum model_profile profile, const char *name, bool gpu_present, bool probe)
{
    kernel_present = gpu_present;
    render_only = probe;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_segv;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    CHECK(sigaction(SIGSEGV, &sa, NULL) == 0);
    dma_fd = memfd_create("svga-guest", MFD_CLOEXEC);
    CHECK(dma_fd >= 0 && ftruncate(dma_fd, (off_t)DMA_PAGES * 4096) == 0);
    kbase = mmap(NULL, (size_t)DMA_PAGES * 4096, PROT_READ | PROT_WRITE, MAP_SHARED, dma_fd, 0);
    CHECK(kbase != MAP_FAILED);
    port_up(profile);
    CHECK_EQ(vmw_port_idle(port, 2000), 0);
    unsigned boot_log = M.nlog;

    /* The display: a 64x64 XRGB8888 plane with guard bytes around it. */
    enum { W = 64, H = 64, PITCH = W * 4 + 64, FRONT = 4096 };
    size_t plane_bytes = FRONT + (size_t)PITCH * H + 4096;
    uint8_t *plane = malloc(plane_bytes);
    CHECK(plane);
    memset(plane, 0xA5, plane_bytes);
    struct cm_display d;
    memset(&d, 0, sizeof(d));
    d.driver = CG_FAMILY_SVGA;
    d.width = W; d.height = H;
    d.color_bits = 32; d.depth_bits = 24; d.stencil_bits = 8;
    if (profile == PROFILE_VBOX_LEGACY) {
        /* The frontend asks only for Z24_UNORM_S8_UINT (frontend.c
         * visual_of); Mesa's VGPU9 path offers the S8_UINT_Z24_UNORM and
         * X8Z24 orderings and Z16 (svga_format.c svga_translate_format), so
         * a 24/8 visual is refused there. Z16 is the visual both accept. */
        d.depth_bits = 16; d.stencil_bits = 0;
    }
    d.double_buffer = 1;
    d.framebuffer = plane; d.framebuffer_bytes = (uint32_t)plane_bytes;
    d.front = FRONT; d.color_pitch = PITCH;
    d.opaque = &M;
    d.ioctl = channel;
    if (probe) {   /* fx-drmrender: sdk/mesa/device.c bo_device_open's capability display */
        d.framebuffer = NULL; d.framebuffer_bytes = 0;
        d.front = 0; d.color_pitch = 0;
        d.read_only = 1; d.render = 1;
    }

    /* (1) screen and context */
    struct cm_context *ctx = cm_create(&d, NULL);
    if (!ctx) {
        fprintf(stderr, "cm_create refused after %u requests; last: %#x -> %d; port log: %s\n", nreq,
                nreq ? req_log[(nreq - 1) % LOGN] : 0, nreq ? req_ret[(nreq - 1) % LOGN] : 0, last_log);
        for (unsigned i = 0; i < nreq && i < LOGN; i++)
            fprintf(stderr, "   req %u: %#010x nr %#x -> %d\n", i, req_log[i], _IOC_NR(req_log[i]), req_ret[i]);
    }
    CHECK(ctx);
    load_gl();
    const char *renderer = (const char *)glGetString_(GL_RENDERER);
    const char *vendor = (const char *)glGetString_(GL_VENDOR);
    const char *version = (const char *)glGetString_(GL_VERSION);
    CHECK(renderer && vendor && version);
    CHECK(strstr(renderer, "SVGA3D") != NULL);
    unsigned create_reqs = nreq;
    bool dx = (M.caps & SVGA_CAP_DX) != 0;
    printf("  screen: vendor \"%s\", renderer \"%s\", version \"%s\", %u kernel requests, %u client maps\n",
           vendor, renderer, version, create_reqs, maps);
    counts("after cm_create");
    unsigned compared = 0, frame_reqs = 0;
    GLint max_texture = 0, texture_units = 0;
    char probe_strings[3][128] = {{0}};   /* the GL strings live with the context */
    if (probe) {
        snprintf(probe_strings[0], sizeof(probe_strings[0]), "%s", vendor);
        snprintf(probe_strings[1], sizeof(probe_strings[1]), "%s", renderer);
        snprintf(probe_strings[2], sizeof(probe_strings[2]), "%s", version);
        /* fx-drmrender: the capability screen's strings and limits, every
         * request one a render node admits, the file a render file. */
        glGetIntegerv_(GL_MAX_TEXTURE_SIZE, &max_texture);
        glGetIntegerv_(GL_MAX_TEXTURE_IMAGE_UNITS, &texture_units);
        CHECK_EQ(glGetError_(), 0);
        CHECK(max_texture >= 2048 && texture_units >= 8);
        CHECK_EQ(render_refused, 0);
        CHECK_EQ(presents_asked, 0);
        CHECK(file && !strcmp(vendor, "VMware, Inc."));
        for (size_t i = 0; i < plane_bytes; i++) CHECK(plane[i] == 0xA5);
    } else {

    /* (2) a clear and a triangle, presented */
    unsigned before = M.nlog;
    glClearColor_(1.0f, 0.25f, 0.0f, 1.0f);
    glClear_(GL_COLOR_BUFFER_BIT);
    glBegin_(GL_TRIANGLES);
    glColor3f_(0, 1, 0); glVertex2f_(-0.5f, -0.5f);
    glColor3f_(0, 1, 0); glVertex2f_(0.5f, -0.5f);
    glColor3f_(0, 1, 0); glVertex2f_(0.0f, 0.5f);
    glEnd_();
    CHECK_EQ(glGetError_(), 0);
    CHECK_EQ(cm_swap(ctx), 0);
    glFinish_();
    CHECK_EQ(cm_finish(ctx), 0);
    CHECK_EQ(vmw_port_idle(port, 2000), 0);
    counts("after clear+triangle+swap");
    CHECK(execbufs > 0);
    CHECK_EQ(execbuf_fail, 0);
    CHECK(M.nlog > before);
    if (dx) {
        CHECK(M.cmd_count[SVGA_3D_CMD_DX_DEFINE_CONTEXT] >= 1);
        CHECK(M.cmd_count[SVGA_3D_CMD_DX_BIND_CONTEXT] >= 1);
        CHECK(M.cmd_count[SVGA_3D_CMD_DX_CLEAR_RENDERTARGET_VIEW] >= 1);
        const uint32_t *c = M.last_payload[SVGA_3D_CMD_DX_CLEAR_RENDERTARGET_VIEW];   /* view id, rgba */
        CHECK(f32(c[1]) == 1.0f && f32(c[2]) == 0.25f && f32(c[3]) == 0.0f && f32(c[4]) == 1.0f);
        CHECK(M.cmd_count[SVGA_3D_CMD_DX_DEFINE_SHADER] >= 2);
        CHECK(M.cmd_count[SVGA_3D_CMD_DX_DRAW] + M.cmd_count[SVGA_3D_CMD_DX_DRAW_INDEXED] >= 1);
        /* The present's readback (svga_texture_transfer_map with the
         * winsys' have_gb_dma: SURFACE_DMA from the host surface into a
         * guest buffer, svga_resource_texture.c) is the last SURFACE_DMA,
         * direction SVGA3D_READ_HOST_VRAM, into a defined GMR/MOB guest pointer. */
        CHECK(M.cmd_count[SVGA_3D_CMD_SURFACE_DMA] >= 1);
        CHECK_EQ(M.last_payload[SVGA_3D_CMD_SURFACE_DMA][6], SVGA3D_READ_HOST_VRAM);
        CHECK(M.dma_to_gmr + M.dma_to_vram >= 1);
    } else {
        CHECK(M.cmd_count[SVGA_3D_CMD_CLEAR] >= 1);
        /* SVGA3dCmdClear {cid, clearFlag, color (A8R8G8B8), depth, stencil}:
         * (1, 0.25, 0, 1) packed by the driver. */
        CHECK(M.last_payload[SVGA_3D_CMD_CLEAR][1] & SVGA3D_CLEAR_COLOR);
        CHECK_EQ(M.last_payload[SVGA_3D_CMD_CLEAR][2], 0xffff4000u);
        CHECK(M.cmd_count[SVGA_3D_CMD_DRAW_PRIMITIVES] >= 1);
        CHECK(M.cmd_count[SVGA_3D_CMD_SURFACE_DMA] >= 1);
    }
    /* Every presented byte is a byte the device wrote: the last
     * SURFACE_DMA (SVGA3D_READ_HOST_VRAM) names the guest buffer (SVGAGuestPtr
     * gmrId, offset; pitch) the model filled with the surface's pattern. */
    const uint32_t *dmap = M.last_payload[SVGA_3D_CMD_SURFACE_DMA];
    CHECK_EQ(dmap[6], SVGA3D_READ_HOST_VRAM);
    uint32_t dgmr = dmap[0], doff = dmap[1], dpitch = dmap[2], dsid = dmap[3];
    CHECK(dpitch >= W * 4);
    CHECK(M.dma_readbacks >= 1);
    for (unsigned y = 0; y < H; y++) {
        for (unsigned x = 0; x < W * 4; x += 4) {
            uint64_t at = (uint64_t)doff + (uint64_t)y * dpitch + x;
            const uint8_t *g;
            if (dgmr == SVGA_GMR_FRAMEBUFFER) g = M.vram + at;
            else {
                CHECK(dgmr < MODEL_GMRS && M.gmr[dgmr].live && at / 4096 < M.gmr[dgmr].pages);
                g = model_dma_ptr(&M, (M.gmr[dgmr].ppn[at / 4096] << 12) + at % 4096, 4);
                CHECK(g);
            }
            for (unsigned b = 0; b < 4; b++) CHECK_EQ(g[b], model_surface_pattern(dsid, x + b, y));
            const uint8_t *shown = gpu_present ? M.vram + (uint64_t)(PRESENT_Y + y) * 4096u + (uint64_t)PRESENT_X * 4u + x
                                               : plane + FRONT + (size_t)y * PITCH + x;
            CHECK(!memcmp(g, shown, 4));
            compared++;
        }
    }
    CHECK(presents_asked >= 1);
    CHECK_EQ(last_present.width, W);
    CHECK_EQ(last_present.height, H);
    CHECK_EQ(last_present.cpp, 4);
    CHECK_EQ(last_present.pitch, dpitch);
    if (gpu_present) {
        /* The device copied the frame (DEFINE_GMRFB + BLIT_GMRFB_TO_SCREEN
         * into screen 0 at the owner's place); the CPU wrote nothing into
         * the client's plane. */
        CHECK_EQ(presents_done, presents_asked);
        CHECK(M.blits >= presents_done);
        CHECK_EQ(M.blit_rejects, 0);
        CHECK_EQ(M.gmrfb.pitch, dpitch);
        for (size_t i = 0; i < plane_bytes; i++) CHECK(plane[i] == 0xA5);
        CHECK_EQ(M.vram[(uint64_t)PRESENT_Y * 4096u + (uint64_t)(PRESENT_X - 1) * 4u], 0);   /* left of the rect */
    } else {
        /* -ENOTTY: the CPU copied the mapped buffer into the plane; the
         * guards around the plane are intact; the device blitted nothing. */
        CHECK_EQ(presents_done, 0);
        CHECK_EQ(M.blits, 0);
        for (size_t i = 0; i < FRONT; i++) CHECK(plane[i] == 0xA5);
        for (unsigned y = 0; y < H; y++)
            for (unsigned x = W * 4; x < PITCH; x++) CHECK(plane[FRONT + (size_t)y * PITCH + x] == 0xA5);
    }
    frame_reqs = nreq - create_reqs;
    if (getenv("E2E_REQUESTS")) {
        /* DRM_VMW_* indices, include/uapi/drm/vmwgfx_drm.h:44-77 */
        static const char *const vmw[] = {
            "GET_PARAM", "ALLOC_DMABUF", "UNREF_DMABUF", "HANDLE_CLOSE", "CURSOR_BYPASS", "CONTROL_STREAM",
            "CLAIM_STREAM", "UNREF_STREAM", "CREATE_CONTEXT", "UNREF_CONTEXT", "CREATE_SURFACE", "UNREF_SURFACE",
            "REF_SURFACE", "EXECBUF", "GET_3D_CAP", "FENCE_WAIT", "FENCE_SIGNALED", "FENCE_UNREF", "FENCE_EVENT",
            "PRESENT", "PRESENT_READBACK", "UPDATE_LAYOUT", "CREATE_SHADER", "UNREF_SHADER", "GB_SURFACE_CREATE",
            "GB_SURFACE_REF", "SYNCCPU", "CREATE_EXTENDED_CONTEXT", "GB_SURFACE_CREATE_EXT", "GB_SURFACE_REF_EXT",
            "MSG", "MKSSTAT_RESET", "MKSSTAT_ADD", "MKSSTAT_REMOVE"};
        for (unsigned i = 0; i < nreq && i < LOGN; i++) {
            unsigned nr = _IOC_NR(req_log[i]);
            const char *name = nr == 0 ? "VERSION" : nr >= 0x40 && nr - 0x40 < sizeof(vmw) / sizeof(vmw[0]) ?
                               vmw[nr - 0x40] : "?";
            printf("    %s%s%s", i == create_reqs ? "| " : "", name, req_ret[i] ? "(!)" : "");
            if (i % 8 == 7) printf("\n");
        }
        printf("\n");
    }
    }   /* fx-drmrender: !probe */
    unsigned mobs_peak = M.mob_live;
    (void)boot_log;

    /* (3) teardown */
    cm_destroy(ctx);
    cm_platform_shutdown();
    /* Every client mapping the winsys made was unmapped again (the module
     * exports only cm_*, so the personality's own counters are not visible
     * here: the channel's MAP/UNMAP balance is the evidence). */
    unsigned leftover = 0;
    for (unsigned i = 0; i < ALIASES; i++) leftover += aliases[i].live;
    CHECK_EQ(leftover, 0);
    CHECK_EQ(maps, unmaps);
    struct linuxdrm_stats ls;
    linuxdrm_get_stats(vmw_port_device(port), &ls);
    unsigned ioctls = (unsigned)ls.ioctls;
    CHECK_EQ(linuxdrm_close(file), 0);
    file = NULL;
    CHECK_EQ(vmw_port_idle(port, 2000), 0);
    struct vmw_port_stats s;
    vmw_port_get_stats(port, &s);
    CHECK(!s.lost);
    CHECK_EQ(M.bad_access, 0);
    CHECK_EQ(M.fifo_errors, 0);
    unsigned pending = s.pending_calls;
    unsigned checked = M.pages_checked, mob_defines = M.mob_defines;
    int e = vmw_port_destroy(port);
    if (e) {
        vmw_port_get_stats(port, &s);
        linuxdrm_get_stats(NULL, &ls);
        fprintf(stderr, "destroy %d: heap %llu pages %u lost %d (%s)\n", e, (unsigned long long)ls.bytes_live,
                ls.pages_live, s.lost, last_log);
    }
    CHECK_EQ(e, 0);
    port = NULL;
    CHECK_EQ(module_blocks(), baseline_blocks);
    CHECK_EQ(dma_live_pages, 0);
    CHECK_EQ(vmaps_live, 0);
    CHECK_EQ(M.mob_live, 0);
    unsigned live_gmrs = 0;
    for (unsigned i = 0; i < MODEL_GMRS; i++) live_gmrs += M.gmr[i].live;
    CHECK_EQ(live_gmrs, 0);
    if (probe)
        printf("PASS e2e-%s: fx-drmrender capability screen on a render client (Linux 6.1.100 vmwgfx render "
               "minor, drm_ioctl_permit): %s / %s / GL %s, max texture %d, %d texture image units; %u kernel "
               "requests, none refused, %u client maps (%u unmapped), no present; teardown: no mapping, MOB, GMR, "
               "heap block or DMA page left\n", name, probe_strings[0], probe_strings[1], probe_strings[2],
               max_texture, texture_units,
               create_reqs, maps, unmaps);
    else
    printf("PASS e2e-%s: Mesa 21.3.9 svga (%s) on Linux 6.1.100 vmwgfx: %u kernel requests to create the screen "
           "and context, %u for clear+triangle+swap (%u EXECBUF, all verified), %u client maps (largest %u pages, "
           "%u from VRAM, %u unmapped by the winsys), %u revocations and %u re-faults, %u MOBs live at the frame "
           "(%u MOB defines, %u guest "
           "pages checked by the device), %u port refusals, %u port ioctls; %u presents (%s): %u pixels on %s equal "
           "to the device-written readback buffer; teardown: no mapping, MOB, GMR, heap block or DMA page left\n",
           name, renderer, create_reqs, frame_reqs, execbufs, maps, max_pages_mapped, iomem_maps, unmaps, revocations,
           refaults, mobs_peak, mob_defines, checked, pending, ioctls, presents_asked,
           gpu_present ? "GPU: BLIT_GMRFB_TO_SCREEN" : "kernel -ENOTTY, CPU readback", compared,
           gpu_present ? "screen 0" : "the client plane");
    munmap(M.vram, M.vram_bytes);
    M.vram = NULL;
    close(vram_fd);
    munmap(kbase, (size_t)DMA_PAGES * 4096);
    close(dma_fd);
    free(plane);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s vgpu10|legacy|vgpu10-readback|legacy-readback|vgpu10-probe|legacy-probe\n", argv[0]);
        return 2;
    }
    verbose = getenv("E2E_VERBOSE") != NULL;
    if (!strcmp(argv[1], "vgpu10")) scenario(PROFILE_VBOX_VGPU10, "vgpu10", true, false);
    else if (!strcmp(argv[1], "legacy")) scenario(PROFILE_VBOX_LEGACY, "legacy", true, false);
    else if (!strcmp(argv[1], "vgpu10-readback")) scenario(PROFILE_VBOX_VGPU10, "vgpu10-readback", false, false);
    else if (!strcmp(argv[1], "legacy-readback")) scenario(PROFILE_VBOX_LEGACY, "legacy-readback", false, false);
    /* fx-drmrender: the capability screen on a render client */
    else if (!strcmp(argv[1], "vgpu10-probe")) scenario(PROFILE_VBOX_VGPU10, "vgpu10-probe", false, true);
    else if (!strcmp(argv[1], "legacy-probe")) scenario(PROFILE_VBOX_LEGACY, "legacy-probe", false, true);
    else { fprintf(stderr, "unknown scenario %s\n", argv[1]); return 2; }
    model_free(&M);
    return 0;
}
