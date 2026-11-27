/* SPDX-License-Identifier: MIT
 * fx-mesanv stage 2: the Linux v3.3 nouveau DRM port on the host model of
 * an NV04-NV2x adapter (nouveau_gpu_model.h), for the ten chipsets of the
 * family. Per chipset: the original module load (nouveau_load and
 * nouveau_card_init without display, VBIOS or power management), the owner
 * reservation outside the heap, the display server's DRI2 buffers and 2D
 * channel, a client driving the original ioctl handlers through the copied
 * wire records (getparam, channel, objects, GEM, relocated push buffers,
 * CPU prep/fini, flink/open/close), interrupts (PFIFO software methods,
 * fences, NV04/NV1x PGRAPH context switches, NV04 trapped methods), TTM
 * moves through M2MF, SWAP and PRESENT through the 2D engine (checked
 * pixel for pixel in the model's VRAM), refusals, and an unload that
 * returns every page and allocation. */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <signal.h>
#include <unistd.h>
#include <sanitizer/common_interface_defs.h>
#include "nouveau_gpu_model.h"
#include "nv_mesa.h"
#include "drm.h"
#include "nouveau_drm.h"
#include "sdk/mesa/drivers/nouveau/wire.h"

static struct nvgm gpu;
static long live_allocs;
static unsigned bus_master;
static int verbose, failed;
#define STAGE(s) do { if (verbose) fprintf(stderr, "== %s\n", s); } while (0)

/* Live allocations with their call sites, printed if any survives an unload
 * (frame pointers are kept, so the outer return addresses are valid). */
#pragma clang diagnostic ignored "-Wframe-address"
#define TRACKED 65536
static struct { void *p; void *site[3]; size_t n; } tracked[TRACKED];
static void *t_alloc(void *c, size_t n)
{
    (void)c;
    void *p = malloc(n);
    if (!p) return NULL;
    live_allocs++;
    for (unsigned i = 0; i < TRACKED; i++) if (!tracked[i].p) {
        tracked[i].p = p; tracked[i].n = n;
        tracked[i].site[0] = __builtin_return_address(0);
        tracked[i].site[1] = __builtin_extract_return_addr(__builtin_return_address(1));
        tracked[i].site[2] = __builtin_extract_return_addr(__builtin_return_address(2));
        break;
    }
    return p;
}
static void t_free(void *c, void *p)
{
    (void)c;
    if (!p) return;
    live_allocs--;
    for (unsigned i = 0; i < TRACKED; i++) if (tracked[i].p == p) { tracked[i].p = NULL; break; }
    free(p);
}
static void report_live(void)
{
    for (unsigned i = 0; i < TRACKED; i++) if (tracked[i].p) {
        fprintf(stderr, "live %zu bytes from", tracked[i].n);
        for (unsigned k = 0; k < 3; k++) {
            char where[256];
            __sanitizer_symbolize_pc(tracked[i].site[k], "%f %S", where, sizeof(where));
            fprintf(stderr, " <- %s", where);
        }
        fputc('\n', stderr);
        tracked[i].p = NULL;
    }
}
static uint32_t t_read(void *c, uint32_t o) { (void)c; return nvgm_read(&gpu, o); }
static void t_write(void *c, uint32_t o, uint32_t v) { (void)c; nvgm_write(&gpu, o, v); }
static uint8_t t_read8(void *c, uint32_t o) { (void)c; return nvgm_read8(&gpu, o); }
static void t_write8(void *c, uint32_t o, uint8_t v) { (void)c; nvgm_write8(&gpu, o, v); }
static uint64_t t_now(void *c) { (void)c; return gpu.now_ns; }
static void t_delay(void *c, unsigned us) { (void)c; gpu.now_ns += (uint64_t)us * 1000u; }
static void *t_dma_alloc(void *c, uint32_t *bus) { (void)c; return nvgm_page_alloc(&gpu, bus); }
static void t_dma_free(void *c, void *p, uint32_t bus) { (void)c; nvgm_page_free(&gpu, p, bus); }
static int t_bus_master(void *c, int on) { (void)c; bus_master = (unsigned)on; return 0; }
static void t_step(void *c) { (void)c; gpu.now_ns += 1000; nvgm_pump(&gpu); }
static void t_log(void *c, const char *line) { (void)c; if (verbose) fprintf(stderr, "%s", line); }
static const struct nv_mesa_io io = {
    .alloc = t_alloc, .free = t_free, .read = t_read, .write = t_write, .read8 = t_read8, .write8 = t_write8,
    .now_ns = t_now, .delay_us = t_delay, .dma_alloc = t_dma_alloc, .dma_free = t_dma_free,
    .bus_master = t_bus_master, .step = t_step, .log = t_log,
};

/* One wire request: header + record, as cm_nouveau_wire_control sends it. */
static int control(struct nv_mesa *nv, uint32_t command, void *record, uint32_t bytes)
{
    return nv_mesa_control(nv, command, record, bytes);
}

struct chip { uint32_t chipset, device; const char *name; uint32_t tri_class; };
static const struct chip chips[] = {
    {0x04, 0x0020, "RIVA TNT (NV04)", 0x55}, {0x05, 0x0028, "RIVA TNT2 (NV05)", 0x55},
    {0x10, 0x0100, "GeForce 256 (NV10)", 0x56}, {0x11, 0x0110, "GeForce2 MX (NV11)", 0x96},
    {0x15, 0x0150, "GeForce2 GTS (NV15)", 0x96}, {0x17, 0x0170, "GeForce4 MX (NV17)", 0x99},
    {0x18, 0x0181, "GeForce4 MX AGP8x (NV18)", 0x99}, {0x20, 0x0200, "GeForce3 (NV20)", 0x97},
    {0x25, 0x0250, "GeForce4 Ti (NV25)", 0x597}, {0x28, 0x0280, "GeForce4 Ti AGP8x (NV28)", 0x597}};

static uint32_t new_bo(struct nv_mesa *nv, uint32_t size, uint32_t domain, struct drm_nouveau_gem_info *info)
{
    struct drm_nouveau_gem_new req = {.info = {.size = size, .domain = domain}, .align = 0};
    int e = control(nv, DRM_NOUVEAU_GEM_NEW, &req, sizeof(req));
    if (e) { fprintf(stderr, "GEM_NEW %u domain %u: %d\n", size, domain, e); abort(); }
    if (info) *info = req.info;
    return req.info.handle;
}

static void bo_io(struct nv_mesa *nv, uint32_t handle, uint32_t offset, void *data, uint32_t bytes, int write)
{
    struct { struct cm_nouveau_bo_range r; uint8_t data[4096]; } m;
    assert(bytes <= sizeof(m.data));
    m.r = (struct cm_nouveau_bo_range){handle, offset, bytes, 0};
    if (write) memcpy(m.data, data, bytes);
    int e = control(nv, write ? CM_NOUVEAU_BO_WRITE : CM_NOUVEAU_BO_READ, &m, (uint32_t)(sizeof(m.r) + bytes));
    if (e) { fprintf(stderr, "BO %s handle %u: %d\n", write ? "write" : "read", handle, e); abort(); }
    if (!write) memcpy(data, m.data, bytes);
}

/* A client push buffer: words followed by the current suffix, one range,
 * LOW relocations, as libdrm 2.4.33 nouveau_pushbuf_flush submits it. */
struct pb {
    struct nv_mesa *nv;
    int channel;
    uint32_t handle, words[256], n, suffix0, suffix1;
    struct drm_nouveau_gem_pushbuf_bo bo[8];
    unsigned nbo;
    struct drm_nouveau_gem_pushbuf_reloc rel[16];
    unsigned nrel;
};

static unsigned pb_bo(struct pb *p, uint32_t handle, uint32_t rd, uint32_t wr)
{
    for (unsigned i = 0; i < p->nbo; i++) if (p->bo[i].handle == handle) {
        p->bo[i].read_domains |= rd; p->bo[i].write_domains |= wr; return i;
    }
    p->bo[p->nbo] = (struct drm_nouveau_gem_pushbuf_bo){.handle = handle, .read_domains = rd, .write_domains = wr,
        .valid_domains = NOUVEAU_GEM_DOMAIN_VRAM | NOUVEAU_GEM_DOMAIN_GART};
    return p->nbo++;
}

static void pb_begin(struct pb *p, unsigned subc, uint32_t mthd, unsigned count)
{
    p->words[p->n++] = (count << 18) | (subc << 13) | mthd;
}

static void pb_reloc(struct pb *p, uint32_t handle, uint32_t data, uint32_t domain)
{
    unsigned b = pb_bo(p, handle, domain, 0);
    p->rel[p->nrel++] = (struct drm_nouveau_gem_pushbuf_reloc){.reloc_bo_index = 0, .reloc_bo_offset = p->n * 4,
        .bo_index = b, .flags = NOUVEAU_GEM_RELOC_LOW, .data = data};
    p->words[p->n++] = 0;
}

static int pb_fire(struct pb *p)
{
    struct { struct drm_nouveau_gem_pushbuf req; uint8_t rest[2048]; } m;
    p->words[p->n++] = p->suffix0;
    p->words[p->n++] = p->suffix1;
    bo_io(p->nv, p->handle, 0, p->words, p->n * 4, 1);
    memset(&m, 0, sizeof(m));
    m.req.channel = (uint32_t)p->channel;
    m.req.nr_buffers = p->nbo;
    m.req.nr_push = 1;
    m.req.nr_relocs = p->nrel;
    uint8_t *at = m.rest;
    memcpy(at, p->bo, p->nbo * sizeof(p->bo[0])); at += p->nbo * sizeof(p->bo[0]);
    struct drm_nouveau_gem_pushbuf_push push = {.bo_index = 0, .offset = 0, .length = p->n * 4};
    memcpy(at, &push, sizeof(push)); at += sizeof(push);
    memcpy(at, p->rel, p->nrel * sizeof(p->rel[0])); at += p->nrel * sizeof(p->rel[0]);
    int e = control(p->nv, DRM_NOUVEAU_GEM_PUSHBUF, &m, (uint32_t)(at - (uint8_t *)&m));
    if (!e) { p->suffix0 = m.req.suffix0; p->suffix1 = m.req.suffix1; }
    p->n = 0; p->nrel = 0; p->nbo = 1;
    return e;
}

/* fx-q3cpu round 5: the same push buffer as a CONTROL_REF. The caller's
 * memory is ref_space (a user address is an offset into it): the request
 * keeps its three pointers, the original nouveau_gem_ioctl_pushbuf copies
 * the lists from there (u_memcpya) and writes the presumed offsets back
 * (validate_list DRM_COPY_TO_USER); bad_reloc makes the first relocation
 * name bo_index == nr_buffers, which Linux v3.3 accepts ("> nr_buffers")
 * and the port refuses on the copy u_memcpya takes. */
static unsigned char ref_space[16384];
static unsigned ref_reads, ref_writes;
static int ref_read(void *ctx, void *dst, uint32_t at, uint32_t n)
{
    (void)ctx;
    if (at > sizeof(ref_space) || n > sizeof(ref_space) - at) return -EFAULT;
    memcpy(dst, ref_space + at, n); ref_reads++;
    return 0;
}
static int ref_write(void *ctx, uint32_t at, const void *src, uint32_t n)
{
    (void)ctx;
    if (at > sizeof(ref_space) || n > sizeof(ref_space) - at) return -EFAULT;
    memcpy(ref_space + at, src, n); ref_writes++;
    return 0;
}
static int pb_fire_ref(struct pb *p, int bad_reloc)
{
    enum { BUFFERS = 16, PUSH = 1024, RELOCS = 2048 };
    p->words[p->n++] = p->suffix0;
    p->words[p->n++] = p->suffix1;
    bo_io(p->nv, p->handle, 0, p->words, p->n * 4, 1);
    memset(ref_space, 0, sizeof(ref_space));
    memcpy(ref_space + BUFFERS, p->bo, p->nbo * sizeof(p->bo[0]));
    struct drm_nouveau_gem_pushbuf_push push = {.bo_index = 0, .offset = 0, .length = p->n * 4};
    memcpy(ref_space + PUSH, &push, sizeof(push));
    if (bad_reloc && p->nrel) p->rel[0].bo_index = p->nbo;
    memcpy(ref_space + RELOCS, p->rel, p->nrel * sizeof(p->rel[0]));
    struct { struct cm_nouveau_wire w; struct drm_nouveau_gem_pushbuf req; } a = {
        {CM_NOUVEAU_WIRE_VERSION, DRM_NOUVEAU_GEM_PUSHBUF, sizeof(a.req), 0},
        {.channel = (uint32_t)p->channel, .nr_buffers = p->nbo, .nr_push = 1, .nr_relocs = p->nrel,
         .buffers = BUFFERS, .push = PUSH, .relocs = RELOCS}};
    struct nv_mesa_user user = {NULL, ref_read, ref_write};
    int e = nv_mesa_control_ref(p->nv, DRM_NOUVEAU_GEM_PUSHBUF, &a, sizeof(a), 0, 0, &user);
    if (!e) { p->suffix0 = a.req.suffix0; p->suffix1 = a.req.suffix1; }
    p->n = 0; p->nrel = 0; p->nbo = 1;
    return e;
}

static void run(const struct chip *chip)
{
    if (getenv("NV_WATCHDOG")) alarm((unsigned)atoi(getenv("NV_WATCHDOG")));
    const uint32_t vram = chip->chipset < 0x10 ? 16u << 20 : 32u << 20;
    const uint32_t w = 160, h = 120, cpp = 4, pitch = 1024; /* scanout pitch of a 256-pixel-wide test mode */
    nvgm_init(&gpu, chip->chipset, chip->device, vram);
    void *cookie = mmap(NULL, 16u << 20, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(cookie != MAP_FAILED);
    struct nv_mesa_config cfg = {.pci_device = (uint16_t)chip->device, .bar0 = 0xd0000000u, .bar1 = NVGM_BAR1,
        .bar1_bytes = vram, .vram_bytes = vram, .irq = 11, .mmio_cookie = (uintptr_t)cookie, .heap = gpu.vram + (2u << 20),
        .heap_first = 2u << 20, .heap_bytes = vram - (3u << 20), .ram_budget = 32u << 20,
        .width = w, .height = h, .cpp = cpp, .zcpp = 4, .scanout_offset = 0, .scanout_pitch = pitch};
    /* The scanout holds the desktop: the port must never write it except
     * through PRESENT. */
    for (uint32_t i = 0; i < (2u << 20); i++) gpu.vram[i] = (uint8_t)(i * 7 + 3);
    struct nv_mesa *nv = NULL;
    int e = nv_mesa_create(&io, &cfg, &nv);
    if (e) { fprintf(stderr, "%s: create %d\n", chip->name, e); abort(); }
    struct nv_mesa_stats st;
    nv_mesa_get_stats(nv, &st);
    assert(st.chipset == chip->chipset && st.vram_bytes == vram && st.fb_available == vram - (512u << 10));
    assert(bus_master == 1 && st.channels == 2); /* the kernel's and the server's */
    for (uint32_t i = 0; i < (2u << 20); i++) if (gpu.vram[i] != (uint8_t)(i * 7 + 3)) { fprintf(stderr, "scanout byte %u touched\n", i); abort(); }

    STAGE("getparam");
    /* GETPARAM through the original handler. */
    struct drm_nouveau_getparam gp = {.param = NOUVEAU_GETPARAM_CHIPSET_ID};
    assert(!control(nv, DRM_NOUVEAU_GETPARAM, &gp, sizeof(gp)) && gp.value == chip->chipset);
    gp.param = NOUVEAU_GETPARAM_FB_SIZE;
    assert(!control(nv, DRM_NOUVEAU_GETPARAM, &gp, sizeof(gp)) && gp.value == vram - (512u << 10));
    gp.param = NOUVEAU_GETPARAM_BUS_TYPE;
    assert(!control(nv, DRM_NOUVEAU_GETPARAM, &gp, sizeof(gp)) && gp.value == 1 /* NV_PCI */);
    /* Refusals of the original checks. */
    struct drm_nouveau_setparam sp = {.param = 1, .value = 0};
    assert(control(nv, DRM_NOUVEAU_SETPARAM, &sp, sizeof(sp)) == -EACCES);           /* DRM_MASTER */
    assert(control(nv, DRM_NOUVEAU_GETPARAM, &gp, sizeof(gp) - 4) == -EINVAL);         /* record size */
    assert(control(nv, 0x7f, &gp, sizeof(gp)) == -EINVAL);

    /* A client channel as libdrm's nouveau_channel_alloc. */
    struct drm_nouveau_channel_alloc ca = {.fb_ctxdma_handle = 0xbeef0201u, .tt_ctxdma_handle = 0xbeef0202u};
    assert(!control(nv, DRM_NOUVEAU_CHANNEL_ALLOC, &ca, sizeof(ca)));
    assert(ca.pushbuf_domains == NOUVEAU_GEM_DOMAIN_VRAM && ca.nr_subchan == 2 && ca.subchan[0].grclass == 0x39);
    struct drm_nouveau_grobj_alloc go = {.channel = ca.channel, .handle = 0xd0000001u, .class = (int)chip->tri_class};
    assert(!control(nv, DRM_NOUVEAU_GROBJ_ALLOC, &go, sizeof(go)));
    go.handle = 0xd0000002u; go.class = 0x0097 ^ 0x0100;                                /* not in the class list */
    assert(control(nv, DRM_NOUVEAU_GROBJ_ALLOC, &go, sizeof(go)) == -EINVAL);
    go.handle = 0xd0000003u; go.class = chip->chipset >= 0x10 ? 0x0062 : 0x0042;        /* surf2d */
    assert(!control(nv, DRM_NOUVEAU_GROBJ_ALLOC, &go, sizeof(go)));
    go.handle = 0xd0000004u; go.class = chip->chipset >= 0x11 ? 0x009f : 0x005f;        /* blit */
    assert(!control(nv, DRM_NOUVEAU_GROBJ_ALLOC, &go, sizeof(go)));
    struct drm_nouveau_notifierobj_alloc na = {.channel = (uint32_t)ca.channel, .handle = 0xd0000005u, .size = 32};
    assert(!control(nv, DRM_NOUVEAU_NOTIFIEROBJ_ALLOC, &na, sizeof(na)));

    STAGE("gem");
    /* GEM objects in both domains; the push buffer in VRAM (vram_pushbuf). */
    struct drm_nouveau_gem_info push_info, tex, gart;
    struct pb p = {.nv = nv, .channel = ca.channel, .nbo = 1};
    p.handle = new_bo(nv, 4096, NOUVEAU_GEM_DOMAIN_VRAM, &push_info);
    p.bo[0] = (struct drm_nouveau_gem_pushbuf_bo){.handle = p.handle, .read_domains = NOUVEAU_GEM_DOMAIN_VRAM,
                                                 .valid_domains = NOUVEAU_GEM_DOMAIN_VRAM};
    uint32_t src = new_bo(nv, 64 * 1024, NOUVEAU_GEM_DOMAIN_VRAM, &tex);
    uint32_t dst = new_bo(nv, 64 * 1024, NOUVEAU_GEM_DOMAIN_GART, &gart);
    assert(tex.domain == NOUVEAU_GEM_DOMAIN_VRAM && tex.offset >= cfg.heap_first &&
           tex.offset + tex.size <= cfg.heap_first + cfg.heap_bytes);
    assert(gart.domain == NOUVEAU_GEM_DOMAIN_GART);
    /* First GEM_PUSHBUF without ranges: the suffix (libdrm pushbuf init). */
    struct drm_nouveau_gem_pushbuf first = {.channel = (uint32_t)ca.channel};
    assert(!control(nv, DRM_NOUVEAU_GEM_PUSHBUF, &first, sizeof(first)));
    p.suffix0 = first.suffix0; p.suffix1 = first.suffix1;
    /* Fill the VRAM source through the CPU path, copy it to the GART object
     * with the client's M2MF (subchannel 0, NvDmaFB -> NvDmaTT), fence by
     * CPU_PREP, read it back. */
    uint8_t pattern[4096], back[4096];
    for (unsigned i = 0; i < sizeof(pattern); i++) pattern[i] = (uint8_t)(i * 13 + chip->chipset);
    bo_io(nv, src, 0, pattern, sizeof(pattern), 1);
    pb_begin(&p, 0, 0x184, 2); p.words[p.n++] = 0xbeef0201u; p.words[p.n++] = 0xbeef0202u; /* DMA_BUFFER_IN/OUT */
    pb_begin(&p, 0, 0x30c, 8);
    pb_reloc(&p, src, 0, NOUVEAU_GEM_DOMAIN_VRAM);
    p.words[p.n] = 0; pb_bo(&p, dst, 0, NOUVEAU_GEM_DOMAIN_GART);
    p.rel[p.nrel++] = (struct drm_nouveau_gem_pushbuf_reloc){.reloc_bo_index = 0, .reloc_bo_offset = p.n * 4,
        .bo_index = 2, .flags = NOUVEAU_GEM_RELOC_LOW, .data = 0};
    p.n++;
    p.words[p.n++] = 1024; p.words[p.n++] = 1024; p.words[p.n++] = 1024; p.words[p.n++] = 4;
    p.words[p.n++] = 0x101; p.words[p.n++] = 0;
    unsigned copies = gpu.m2mf_copies;
    e = pb_fire(&p);
    if (e) { fprintf(stderr, "%s: pushbuf %d\n", chip->name, e); abort(); }
    struct drm_nouveau_gem_cpu_prep prep = {.handle = dst};
    assert(!control(nv, DRM_NOUVEAU_GEM_CPU_PREP, &prep, sizeof(prep)));
    assert(gpu.m2mf_copies == copies + 1);
    bo_io(nv, dst, 0, back, sizeof(back), 0);
    assert(!memcmp(back, pattern, sizeof(back)));
    struct drm_nouveau_gem_cpu_fini fini = {.handle = dst};
    assert(!control(nv, DRM_NOUVEAU_GEM_CPU_FINI, &fini, sizeof(fini)));
    /* fx-q3cpu round 5: the same relocated copy as a CONTROL_REF, then with
     * a relocation index equal to nr_buffers. */
    for (int bad = 0; bad < 2; bad++) {
        memset(back, 0, sizeof(back)); bo_io(nv, dst, 0, back, sizeof(back), 1);
        pb_begin(&p, 0, 0x184, 2); p.words[p.n++] = 0xbeef0201u; p.words[p.n++] = 0xbeef0202u;
        pb_begin(&p, 0, 0x30c, 8);
        pb_reloc(&p, src, 0, NOUVEAU_GEM_DOMAIN_VRAM);
        p.words[p.n] = 0; pb_bo(&p, dst, 0, NOUVEAU_GEM_DOMAIN_GART);
        p.rel[p.nrel++] = (struct drm_nouveau_gem_pushbuf_reloc){.reloc_bo_index = 0, .reloc_bo_offset = p.n * 4,
            .bo_index = 2, .flags = NOUVEAU_GEM_RELOC_LOW, .data = 0};
        p.n++;
        p.words[p.n++] = 1024; p.words[p.n++] = 1024; p.words[p.n++] = 1024; p.words[p.n++] = 4;
        p.words[p.n++] = 0x101; p.words[p.n++] = 0;
        unsigned before = gpu.m2mf_copies, reads = ref_reads, writes = ref_writes;
        e = nv_mesa_control_ref(nv, DRM_NOUVEAU_GEM_PUSHBUF, NULL, 0, 0, 0, NULL);
        assert(e == -EINVAL);
        e = pb_fire_ref(&p, bad);
        if (bad) {
            assert(e == -EINVAL && gpu.m2mf_copies == before);
            continue;
        }
        if (e) { fprintf(stderr, "%s: CONTROL_REF pushbuf %d\n", chip->name, e); abort(); }
        assert(ref_reads >= reads + 3 && ref_writes > writes); /* push, buffers, relocs; presumed back */
        assert(!control(nv, DRM_NOUVEAU_GEM_CPU_PREP, &prep, sizeof(prep)));
        assert(gpu.m2mf_copies == before + 1);
        bo_io(nv, dst, 0, back, sizeof(back), 0);
        assert(!memcmp(back, pattern, sizeof(back)));
        assert(!control(nv, DRM_NOUVEAU_GEM_CPU_FINI, &fini, sizeof(fini)));
    }

    STAGE("2d");
    /* 2D on the client's channel (NV04: bind and operation methods are left
     * to software by the PGRAPH and run in nv04_graph.c). */
    unsigned traps = gpu.sw_traps, switches = gpu.ctx_switches;
    pb_begin(&p, 3, 0, 1); p.words[p.n++] = 0xd0000003u;
    pb_begin(&p, 3, 0x184, 2); p.words[p.n++] = 0xbeef0201u; p.words[p.n++] = 0xbeef0201u;
    pb_begin(&p, 4, 0, 1); p.words[p.n++] = 0xd0000004u;
    pb_begin(&p, 4, 0x19c, 1); p.words[p.n++] = 0xd0000003u;                          /* SURFACES */
    pb_begin(&p, 4, 0x2fc, 1); p.words[p.n++] = 3;                                    /* OPERATION SRCCOPY */
    assert(!pb_fire(&p));
    assert(!control(nv, DRM_NOUVEAU_GEM_CPU_PREP, &prep, sizeof(prep)));
    if (chip->chipset < 0x10) assert(gpu.sw_traps >= traps + 2);
    (void)switches;

    STAGE("names");
    /* GEM names: flink, open by name, close; DRI2 buffers 1..3 exist. */
    struct drm_gem_flink fl = {.handle = src};
    assert(!control(nv, CM_NOUVEAU_GEM_FLINK, &fl, sizeof(fl)) && fl.name > 3);
    struct drm_gem_open op = {.name = CM_NOUVEAU_NAME_BACK};
    assert(!control(nv, CM_NOUVEAU_GEM_OPEN, &op, sizeof(op)) && op.size >= w * cpp * h);
    uint32_t backbuf = op.handle;
    op = (struct drm_gem_open){.name = CM_NOUVEAU_NAME_FRONT};
    assert(!control(nv, CM_NOUVEAU_GEM_OPEN, &op, sizeof(op)));
    uint32_t frontbuf = op.handle;
    struct drm_nouveau_gem_info gi = {.handle = backbuf};
    assert(!control(nv, DRM_NOUVEAU_GEM_INFO, &gi, sizeof(gi)) && gi.domain == NOUVEAU_GEM_DOMAIN_VRAM);
    gi.handle = 0x7777;
    assert(control(nv, DRM_NOUVEAU_GEM_INFO, &gi, sizeof(gi)) == -ENOENT);

    STAGE("swap");
    /* SWAP: the server's blit copies back -> front; PRESENT: front -> the
     * scanout at the leased pitch. Checked in the model's VRAM. */
    uint32_t bpitch = (w * cpp + 63) & ~63u;
    static uint8_t rows[120][640];
    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w * cpp; x++) rows[y][x] = (uint8_t)(x ^ (y * 3) ^ chip->chipset);
        bo_io(nv, backbuf, y * bpitch, rows[y], w * cpp, 1);
    }
    struct cm_nouveau_bo_range swap = {0};
    unsigned blits = gpu.blits;
    e = control(nv, CM_NOUVEAU_SWAP, &swap, sizeof(swap));
    if (e) { fprintf(stderr, "%s: SWAP %d\n", chip->name, e); abort(); }
    e = nv_mesa_present(nv);
    if (e) { fprintf(stderr, "%s: PRESENT %d\n", chip->name, e); abort(); }
    assert(!control(nv, DRM_NOUVEAU_GEM_CPU_PREP, &(struct drm_nouveau_gem_cpu_prep){.handle = frontbuf},
                    sizeof(struct drm_nouveau_gem_cpu_prep)));
    assert(gpu.blits == blits + 2);
    for (uint32_t y = 0; y < h; y++) {
        uint8_t line[640];
        bo_io(nv, frontbuf, y * bpitch, line, w * cpp, 0);
        assert(!memcmp(line, rows[y], w * cpp));
        assert(!memcmp(gpu.vram + cfg.scanout_offset + y * pitch, rows[y], w * cpp));
        assert(gpu.vram[cfg.scanout_offset + y * pitch + w * cpp] == (uint8_t)((y * pitch + w * cpp) * 7 + 3));
    }
    STAGE("ttm");
    /* TTM moves: shrink-to-fit evictions copy through the kernel's M2MF. */
    uint32_t big[40];
    const unsigned nbig = (cfg.heap_bytes >> 20) + 3;
    unsigned m2mf = gpu.m2mf_copies;
    /* More VRAM-only objects than the heap holds: validating them evicts
     * the least recently used ones (VRAM -> GART through M2MF). The first
     * ones get content to check after their moves. */
    for (unsigned i = 0; i < nbig; i++) big[i] = new_bo(nv, 1u << 20, NOUVEAU_GEM_DOMAIN_VRAM, NULL);
    for (unsigned i = 0; i < 4; i++) bo_io(nv, big[i], 4096 * i, pattern, sizeof(pattern), 1);
    for (unsigned i = 0; i < nbig; i++) {
        pb_bo(&p, big[i], NOUVEAU_GEM_DOMAIN_VRAM, 0);
        p.bo[p.nbo - 1].valid_domains = NOUVEAU_GEM_DOMAIN_VRAM;
        if (p.nbo == 8) { pb_begin(&p, 0, 0x100, 1); p.words[p.n++] = 0; assert(!pb_fire(&p)); }
    }
    pb_begin(&p, 0, 0x100, 1); p.words[p.n++] = 0;
    assert(!pb_fire(&p));
    for (unsigned i = 0; i < 4; i++) {
        bo_io(nv, big[i], 4096 * i, back, sizeof(back), 0);
        assert(!memcmp(back, pattern, sizeof(back)));
    }
    assert(gpu.m2mf_copies > m2mf);
    for (unsigned i = 0; i < nbig; i++) {
        struct drm_gem_close cl = {.handle = big[i]};
        assert(!control(nv, CM_NOUVEAU_GEM_CLOSE, &cl, sizeof(cl)));
    }
    struct drm_gem_close cl = {.handle = src};
    assert(!control(nv, CM_NOUVEAU_GEM_CLOSE, &cl, sizeof(cl)));
    assert(control(nv, CM_NOUVEAU_GEM_CLOSE, &cl, sizeof(cl)) == -EINVAL);
    struct drm_nouveau_channel_free cf = {.channel = ca.channel};
    assert(!control(nv, DRM_NOUVEAU_CHANNEL_FREE, &cf, sizeof(cf)));
    assert(control(nv, DRM_NOUVEAU_CHANNEL_FREE, &cf, sizeof(cf)) == -EINVAL); /* nouveau_channel_get */
    assert(!nv_mesa_poll(nv));
    nv_mesa_get_stats(nv, &st);
    printf("%s: load ok, VRAM %u MiB (%u KiB for TTM), GART %u MiB; %llu ioctls (%llu refused), %llu pushbufs, "
           "%llu interrupts, %u PGRAPH context switches, %u PGRAPH software methods, %u PFIFO software methods, "
           "%u M2MF copies (%u by TTM), %u blits, %u methods, scanout untouched outside PRESENT PASS\n",
           chip->name, st.vram_bytes >> 20, st.fb_available >> 10, st.gart_bytes >> 20,
           (unsigned long long)st.ioctls, (unsigned long long)st.refused, (unsigned long long)st.pushbufs,
           (unsigned long long)st.interrupts, gpu.ctx_switches, gpu.sw_traps, gpu.cache_errors, gpu.m2mf_copies,
           gpu.m2mf_copies - m2mf, gpu.blits, gpu.methods);
    assert(!gpu.pusher_errors && !gpu.dma_faults);
    /* kernel, server and client channels alternate on PGRAPH: the NV04/NV1x
     * software context switches (nv04/nv10_graph_context_switch) ran. */
    if (chip->chipset < 0x20) assert(gpu.ctx_switches >= 2);
    STAGE("destroy");
    assert(!nv_mesa_destroy(nv));
    assert(bus_master == 0);
    /* LeakSanitizer names any leftover at exit; the count fails the run. */
    if (live_allocs || gpu.pages_live) { fprintf(stderr, "%s: %ld allocations, %u pages left\n", chip->name, live_allocs, gpu.pages_live); failed = 1; live_allocs = 0; report_live(); }
    munmap(cookie, 16u << 20);
    nvgm_free(&gpu);
}

static void refusals(void)
{
    nvgm_init(&gpu, 0x11, 0x0110, 32u << 20);
    void *cookie = mmap(NULL, 16u << 20, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    struct nv_mesa_config cfg = {.pci_device = 0x0110, .bar0 = 0xd0000000u, .bar1 = NVGM_BAR1, .bar1_bytes = 32u << 20,
        .vram_bytes = 32u << 20, .irq = 11, .mmio_cookie = (uintptr_t)cookie, .heap = gpu.vram + (2u << 20), .heap_first = 2u << 20,
        .heap_bytes = 31u << 20, .ram_budget = 64u << 20, .width = 64, .height = 64, .cpp = 4, .zcpp = 4,
        .scanout_pitch = 256};
    struct nv_mesa *nv = NULL;
    assert(nv_mesa_create(&io, &cfg, &nv) == -ENOSPC && !nv);        /* heap reaches instance memory */
    cfg.heap_bytes = 16u << 20; cfg.scanout_pitch = 200;
    assert(nv_mesa_create(&io, &cfg, &nv) == -EINVAL && !nv);        /* unaligned scanout pitch */
    cfg.scanout_pitch = 256; cfg.vram_bytes = 64u << 20;
    assert(nv_mesa_create(&io, &cfg, &nv) == -ENODEV && !nv);        /* the owner's sizing disagrees with Linux */
    if (live_allocs) { report_live(); failed = 1; live_allocs = 0; }
    assert(!gpu.pages_live && !bus_master);
    munmap(cookie, 16u << 20);
    nvgm_free(&gpu);
    puts("refusals: heap over instance memory, unaligned scanout pitch, VRAM sizing mismatch (loaded and unloaded); nothing left allocated PASS");
}

/* Watchdog: a wait that never ends prints where it spins, then fails. */
static void watchdog(int sig)
{
    (void)sig;
    fprintf(stderr, "watchdog: no progress\n");
    __sanitizer_print_stack_trace();
    _exit(3);
}

int main(int argc, char **argv)
{
    (void)argv;
    signal(SIGALRM, watchdog);
    alarm(240);
    verbose = argc > 1;
    setvbuf(stdout, NULL, _IOLBF, 0);
    for (unsigned i = 0; i < sizeof(chips) / sizeof(chips[0]); i++) run(&chips[i]);
    refusals();
    if (failed) return 1;
    puts("nouveau port: Linux v3.3 nouveau DRM (NV04-NV2x 3D path, TTM, GEM) on the host model PASS");
    return 0;
}
