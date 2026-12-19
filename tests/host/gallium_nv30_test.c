/* SPDX-License-Identifier: MIT
 * fx-nv30 round 2: the nv30 Gallium family end to end on the host.
 *
 * Mesa 21.3.9's nv30 driver, the nouveau DRM winsys and libdrm 2.4.110
 * libdrm_nouveau (all unchanged, inside libciuki-gallium.so) are driven
 * through the private cm_* boundary like any GL client (cm_get_proc,
 * cm_create, cm_swap). Their device is a host fixture of the nouveau DRM
 * 1.3.1 kernel interface of Linux 6.1.100 (third_party/linux-nouveau-6.1.100,
 * drivers/gpu/drm/nouveau): DRM_IOCTL_VERSION (drm_ioctl.c drm_version and
 * drm_copy_field), GETPARAM, CHANNEL_ALLOC/FREE, NOTIFIEROBJ_ALLOC
 * (nouveau_abi16.c:180-245, 247-360, 545-610), the NVIF ioctl as usif and
 * nouveau_abi16_usif route it (NV_DEVICE, its INFO method, engine objects on
 * a channel, DEL), GEM_NEW/INFO/CPU_PREP/CPU_FINI/CLOSE and GEM_PUSHBUF with
 * presumed offsets and relocations (nouveau_gem.c:222-300, 643-945), plus
 * the CiukiOS MAP/UNMAP/PRESENT requests of sdk/gallium/cg_drm.h (round 4:
 * the shared personality of fx-gpuplat; the records are unchanged)
 * under lead decision D2 (GART objects mapped directly, VRAM objects as a
 * RAM shadow made coherent at GEM_PUSHBUF and GEM_CPU_PREP).
 *
 * The fixture executes pushed ranges with the NV04 DMA method format (the
 * one tests/host/nv40_gpu_model.h decodes after nvkm), keeps a method log
 * per subchannel and class, and models the engine effects the client
 * depends on: the 3D object's FENCE_OFFSET/FENCE_VALUE write into its
 * DMA_FENCE notifier (what nv30_screen_fence_emit/update use,
 * nv30_screen.c:481-501) and M2MF linear copies (NV03_M2MF methods,
 * nv_m2mf.xml.h).
 *
 * Round 3: GEM_PUSHBUF copies every pushed range into kernel memory, runs
 * the CiukiOS verifier of the kernel port on the copies
 * (src/kernel/drivers/video/nv2d/nouveau61/verify.c, gpuplat decision D5)
 * and executes only the verified copies; the 3D methods drive the NV30/NV40
 * 3D engine model (tests/host/nv30_gr3d_model.h), which runs the uploaded
 * vertex and fragment programs and rasterizes into the fixture's VRAM. The
 * test checks the rendered triangle pixel by pixel, its depth values, and
 * the image the swap presents (NV34: upstream's CPU de-swizzle; NV40:
 * upstream's 3D blit, executed by the model), and that the verifier refuses
 * a hostile submission on the live channel without touching memory. The
 * kernel side of the real path (upstream nouveau DRM units on the shared
 * linuxdrm/TTM services, executing through nvkm) still waits for those
 * services; tests/host/nv30_port_test.c covers nvkm submission.
 *
 * Round 4: the real kernel side runs in tests/host/nv30_port_test.c (the
 * unmodified nouveau DRM units on the shared layer, -m32, with the verifier
 * in GEM_PUSHBUF through listed change 1). This fixture stays the kernel of
 * the Mesa tier until the Gallium module has a 32-bit profile (the layer's
 * transport names user memory by 32-bit address; fx-gpuplat round 4, doc
 * 7.6): it keeps Mesa's own streams under the same verifier.
 *
 * fx-drmrender: the capability (read_only) screen is created on a render
 * client (Linux v6.1.100 render nodes): the fixture then answers only what
 * drm_ioctl_permit admits for a render-node file (tests/host/
 * drm_render_allow.h, generated from drm_ioctl.c drm_ioctls[] and
 * nouveau_drm.c nouveau_ioctls[] with nouveau_drm_ioctl's NVIF route) and
 * counts every refusal (-EACCES). */
#define GL_GLEXT_PROTOTYPES 1
#include "GL/gl.h"
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include <drm.h>
#include "nouveau_drm.h"
#include "nvif/class.h"
#include "nvif/cl0080.h"
#include "nvif/ioctl.h"
#include "drm_render_allow.h"
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "verify.h"
#include "nv30_gr3d_model.h"

/* ---------------------------------------------------------------- GL --- */
#define TYPE(name) typedef __typeof__(name) name##_t
TYPE(glClearColor); TYPE(glClear); TYPE(glClearDepth); TYPE(glEnable); TYPE(glMatrixMode); TYPE(glLoadIdentity);
TYPE(glOrtho); TYPE(glBegin); TYPE(glEnd); TYPE(glVertex3f); TYPE(glColor3f); TYPE(glGetString); TYPE(glGetError);
TYPE(glViewport); TYPE(glFinish); TYPE(glDepthFunc); TYPE(glGetIntegerv);
static struct {
    glClearColor_t *ClearColor; glClear_t *Clear; glClearDepth_t *ClearDepth; glEnable_t *Enable;
    glMatrixMode_t *MatrixMode; glLoadIdentity_t *LoadIdentity; glOrtho_t *Ortho; glBegin_t *Begin; glEnd_t *End;
    glVertex3f_t *Vertex3f; glColor3f_t *Color3f; glGetString_t *GetString; glGetError_t *GetError;
    glViewport_t *Viewport; glFinish_t *Finish; glDepthFunc_t *DepthFunc; glGetIntegerv_t *GetIntegerv;
} gl;

static void *proc(const char *name) {
    void *p = cm_get_proc(name);
    if (!p) {
        fprintf(stderr, "cm_get_proc(%s) failed\n", name);
        abort();
    }
    return p;
}

static void load(void) {
#define L(field, name) gl.field = (name##_t *)proc(#name)
    L(ClearColor, glClearColor); L(Clear, glClear); L(ClearDepth, glClearDepth); L(Enable, glEnable);
    L(MatrixMode, glMatrixMode); L(LoadIdentity, glLoadIdentity); L(Ortho, glOrtho); L(Begin, glBegin);
    L(End, glEnd); L(Vertex3f, glVertex3f); L(Color3f, glColor3f); L(GetString, glGetString);
    L(GetError, glGetError); L(Viewport, glViewport); L(Finish, glFinish); L(DepthFunc, glDepthFunc);
    L(GetIntegerv, glGetIntegerv);
#undef L
}

/* ----------------------------------------------------------- fixture --- */
#define VRAM_BYTES (32u << 20)
#define GART_BYTES (16u << 20)
#define MAX_BOS 1024
#define MAX_OBJS 64
#define MAX_CHANS 4
#define LOG_MAX (1u << 20)
#define BLOCK 4096u

struct kbo {
    int live;               /* a GEM handle names it */
    int kernel_ref;         /* the abi16 channel pins its notifier object */
    uint32_t handle, domain, valid_domains, tile_mode, tile_flags;
    uint64_t size, offset, map_handle;
    unsigned char *shadow, *image; /* VRAM objects mapped by the client (D2) */
    void *mapped;           /* the address MAP returned, NULL when unmapped */
};
struct kobj {
    int live, kind;         /* OBJ_* */
    int chan;               /* owning channel, -1 for the device */
    uint64_t object;        /* the NVIF object id the client named it with */
    uint32_t handle;
    int32_t oclass;
    uint32_t target;        /* ctxdma: NOUVEAU_GEM_DOMAIN_VRAM or _GART */
    uint64_t start, limit;
};
enum { OBJ_DEVICE = 1, OBJ_ENGINE, OBJ_CTXDMA };
struct kdev;
struct gmem {
    struct kdev *k;
    int chan;
};
struct kchan {
    int live;
    uint32_t ntfy;          /* GEM handle of the notifier block */
    uint32_t heap;          /* nvkm_mm_head bump within PAGE_SIZE */
    struct gr3d *gr;        /* round 3: the channel's PGRAPH 3D state (model) */
    struct nv61_vfy *vfy;   /* round 3: the channel's verifier shadow */
    struct gmem mem;
};
struct kmethod { uint32_t subc, grclass, mthd, data; };

struct kdev {
    const char *label;
    uint32_t chipset, pci_device, family, platform;
    const char *chip, *name;
    const int32_t *sclass;  /* PGRAPH classes nvkm offers on a channel */
    unsigned char *vram, *gart;
    uint64_t ram_user, vram_next, gart_next;
    struct kbo bos[MAX_BOS];
    uint32_t next_handle;
    struct kobj objs[MAX_OBJS];
    struct kchan chans[MAX_CHANS];
    /* execution state of the channel being run */
    uint32_t subc_class[8], subc_obj[8], fence_dma[8], fence_offset[8];
    uint32_t m2mf[16];      /* NV03_M2MF 0x300-0x328 registers and DMA objects */
    uint32_t ref_cnt;
    struct kmethod *log;
    uint32_t nlog;
    /* accounting */
    uint32_t ioctls, pushbufs, push_words, relocs_applied, fences, last_fence, m2mf_copies;
    uint32_t maps, unmaps, presents, present_handle, shadow_flushes, shadow_refreshes, refused_classes;
    struct cg_drm_present last_present;
    uint64_t present_offset;
    const struct cm_display *display;
    unsigned char *framebuffer;
    /* round 3: verifier and 3D model accounting */
    uint32_t verified_ranges, verified_words, refusals;
    int expect_refusal;
    struct nv61_vfy_fault last_fault;
    char error[256];
    /* fx-drmrender: the file is a render client's (capability screen);
     * render_refused counts drm_ioctl_permit's refusals, last_refused the
     * latest refused request. */
    int render;
    uint32_t render_refused, last_refused;
};

static void fail(struct kdev *k, const char *fmt, ...) {
    if (k->error[0])
        return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(k->error, sizeof(k->error), fmt, ap);
    va_end(ap);
    fprintf(stderr, "[%s] fixture: %s\n", k->label, k->error);
}

static struct kbo *bo_of(struct kdev *k, uint32_t handle) {
    for (unsigned i = 0; i < MAX_BOS; i++)
        if ((k->bos[i].live || k->bos[i].kernel_ref) && k->bos[i].handle == handle)
            return &k->bos[i];
    return NULL;
}
static unsigned char *store(struct kdev *k, const struct kbo *b) {
    return (b->domain == NOUVEAU_GEM_DOMAIN_VRAM ? k->vram : k->gart) + b->offset;
}
static void bo_release(struct kdev *k, struct kbo *b) {
    if (b->live || b->kernel_ref || b->mapped)
        return;
    free(b->shadow);
    free(b->image);
    memset(b, 0, sizeof(*b));
    (void)k;
}

/* D2: the CPU's writes to a VRAM shadow reach VRAM block by block (the
 * blocks that differ from the last synchronised image). */
static void shadow_flush(struct kdev *k, struct kbo *b) {
    if (!b->shadow)
        return;
    for (uint64_t at = 0; at < b->size; at += BLOCK) {
        uint64_t n = b->size - at < BLOCK ? b->size - at : BLOCK;
        if (memcmp(b->shadow + at, b->image + at, n)) {
            memcpy(store(k, b) + at, b->shadow + at, n);
            memcpy(b->image + at, b->shadow + at, n);
            k->shadow_flushes++;
        }
    }
}
static void shadow_refresh(struct kdev *k, struct kbo *b) {
    if (!b->shadow)
        return;
    shadow_flush(k, b);
    memcpy(b->shadow, store(k, b), b->size);
    memcpy(b->image, b->shadow, b->size);
    k->shadow_refreshes++;
}

static struct kbo *bo_new(struct kdev *k, uint64_t size, uint32_t domain) {
    size = (size + 4095u) & ~(uint64_t)4095u;
    struct kbo *b = NULL;
    for (unsigned i = 0; i < MAX_BOS && !b; i++)
        if (!k->bos[i].live && !k->bos[i].kernel_ref && !k->bos[i].mapped)
            b = &k->bos[i];
    if (!b || !size)
        return NULL;
    /* nouveau_gem_new: no VRAM/GART asked means CPU-visible (GART here);
     * placement prefers VRAM when allowed (nouveau_bo_placement_set). */
    uint32_t place = domain & NOUVEAU_GEM_DOMAIN_VRAM ? NOUVEAU_GEM_DOMAIN_VRAM : NOUVEAU_GEM_DOMAIN_GART;
    if (place == NOUVEAU_GEM_DOMAIN_VRAM && k->vram_next + size > k->ram_user)
        place = (domain & NOUVEAU_GEM_DOMAIN_GART) ? NOUVEAU_GEM_DOMAIN_GART : 0;
    if (place == NOUVEAU_GEM_DOMAIN_GART && k->gart_next + size > GART_BYTES)
        place = 0;
    if (!place)
        return NULL;
    memset(b, 0, sizeof(*b));
    b->live = 1;
    b->handle = ++k->next_handle;
    b->domain = place;
    b->valid_domains = domain & (NOUVEAU_GEM_DOMAIN_VRAM | NOUVEAU_GEM_DOMAIN_GART);
    if (!b->valid_domains)
        b->valid_domains = NOUVEAU_GEM_DOMAIN_GART;
    b->size = size;
    if (place == NOUVEAU_GEM_DOMAIN_VRAM) {
        b->offset = k->vram_next;
        k->vram_next += size;
    } else {
        b->offset = k->gart_next;
        k->gart_next += size;
    }
    memset(store(k, b), 0, size); /* TTM hands out cleared pages */
    b->map_handle = (uint64_t)b->handle << 32;
    return b;
}

/* nouveau_gem.c:267-300 nouveau_gem_info (pre-NV50: offset is the BO's). */
static void bo_info(const struct kbo *b, struct drm_nouveau_gem_info *rep) {
    rep->handle = b->handle;
    rep->domain = (b->valid_domains & (b->valid_domains - 1)) ? b->domain : b->valid_domains;
    rep->offset = b->offset;
    rep->size = b->size;
    rep->map_handle = b->map_handle;
    rep->tile_mode = b->tile_mode;
    rep->tile_flags = b->tile_flags;
}

static struct kobj *obj_new(struct kdev *k) {
    for (unsigned i = 0; i < MAX_OBJS; i++)
        if (!k->objs[i].live) {
            memset(&k->objs[i], 0, sizeof(k->objs[i]));
            k->objs[i].live = 1;
            return &k->objs[i];
        }
    return NULL;
}
static struct kobj *obj_by_handle(struct kdev *k, int chan, uint32_t handle) {
    for (unsigned i = 0; i < MAX_OBJS; i++)
        if (k->objs[i].live && k->objs[i].chan == chan && k->objs[i].handle == handle &&
            k->objs[i].kind != OBJ_DEVICE)
            return &k->objs[i];
    return NULL;
}
static struct kobj *obj_by_id(struct kdev *k, uint64_t object) {
    for (unsigned i = 0; i < MAX_OBJS; i++)
        if (k->objs[i].live && k->objs[i].object == object)
            return &k->objs[i];
    return NULL;
}

/* A GPU address through a context DMA object (bounds-checked). */
static unsigned char *dma_at(struct kdev *k, int chan, uint32_t handle, uint64_t offset, uint64_t bytes) {
    struct kobj *o = obj_by_handle(k, chan, handle);
    if (!o || o->kind != OBJ_CTXDMA || o->start + offset + bytes - 1 > o->limit) {
        fail(k, "DMA object %08x offset %llx bytes %llx outside its range", handle, (unsigned long long)offset,
             (unsigned long long)bytes);
        return NULL;
    }
    uint64_t at = o->start + offset;
    if (o->target == NOUVEAU_GEM_DOMAIN_VRAM)
        return at + bytes <= VRAM_BYTES ? k->vram + at : NULL;
    return at + bytes <= GART_BYTES ? k->gart + at : NULL;
}

static int is_3d(uint32_t c) { return c == 0x0397 || c == 0x0497 || c == 0x0697 || c == 0x4097 || c == 0x4497; }

static uint8_t *gr3d_mem_cb(void *ctx, uint32_t handle, uint64_t offset, uint64_t bytes) {
    struct gmem *m = ctx;
    return dma_at(m->k, m->chan, handle, offset, bytes);
}

/* The verifier's view of GPU memory: the kernel reads VRAM and the GART
 * pages it bound (after the D2 shadow flush of this submission), and before
 * a draw it executes the verified prefix (verify.h nv61_vfy_reader.sync). */
struct psync {
    struct kdev *k;
    int chan;
    const struct nv61_vfy_range *vr;
    uint32_t nranges, done_range, done_word, syncs;
};
static void run(struct kdev *k, int chan, const uint32_t *w, uint32_t words);
static int fixture_sync(void *ctx, uint32_t range, uint32_t word) {
    struct psync *p = ctx;
    for (; p->done_range < range && p->done_range < p->nranges; p->done_range++, p->done_word = 0)
        run(p->k, p->chan, p->vr[p->done_range].words + p->done_word, p->vr[p->done_range].count - p->done_word);
    if (p->done_range == range && word > p->done_word) {
        run(p->k, p->chan, p->vr[range].words + p->done_word, word - p->done_word);
        p->done_word = word;
    }
    p->syncs++;
    return p->k->error[0] ? -EIO : 0;
}
static int fixture_read(void *ctx, uint32_t domain, uint64_t address, void *out, uint32_t bytes) {
    struct kdev *k = ((struct psync *)ctx)->k;
    uint64_t limit = domain == NV61_VFY_VRAM ? VRAM_BYTES : GART_BYTES;
    if (address > limit || bytes > limit - address)
        return -EFAULT;
    memcpy(out, (domain == NV61_VFY_VRAM ? k->vram : k->gart) + address, bytes);
    return 0;
}

static void method(struct kdev *k, int chan, uint32_t subc, uint32_t mthd, uint32_t data) {
    if (mthd == 0) {
        struct kobj *o = obj_by_handle(k, chan, data);
        if (!o || o->kind != OBJ_ENGINE) {
            fail(k, "bind of unknown object %08x on subchannel %u", data, subc);
            return;
        }
        k->subc_class[subc] = (uint32_t)o->oclass;
        k->subc_obj[subc] = data;
    } else if (mthd < 0x100) {
        if (mthd == 0x0050) /* NV10 reference counter (nv10_fence.c) */
            k->ref_cnt = data;
    } else if (!k->subc_class[subc]) {
        fail(k, "method %04x on unbound subchannel %u", mthd, subc);
        return;
    }
    uint32_t c = mthd ? k->subc_class[subc] : 0;
    if (k->nlog < LOG_MAX)
        k->log[k->nlog++] = (struct kmethod){subc, mthd ? c : (uint32_t)-1, mthd, data};
    if (!mthd || mthd < 0x100)
        return;
    if (is_3d(c)) {
        struct gr3d *g = k->chans[chan].gr;
        gr3d_method(g, mthd, data);
        if (g->error[0])
            fail(k, "3D model: %s", g->error);
        if (mthd == 0x01a4)       /* NV30_3D_DMA_FENCE */
            k->fence_dma[subc] = data;
        else if (mthd == 0x1d6c)  /* NV30_3D_FENCE_OFFSET */
            k->fence_offset[subc] = data;
        else if (mthd == 0x1d70) { /* NV30_3D_FENCE_VALUE: written to DMA_FENCE + FENCE_OFFSET */
            unsigned char *p = dma_at(k, chan, k->fence_dma[subc], k->fence_offset[subc], 4);
            if (p) {
                memcpy(p, &data, 4);
                k->fences++;
                k->last_fence = data;
            }
        }
    } else if (c == 0x0039 && mthd >= 0x180 && mthd <= 0x188) {
        k->m2mf[(mthd - 0x180) / 4] = data;       /* DMA_NOTIFY, DMA_BUFFER_IN, DMA_BUFFER_OUT */
    } else if (c == 0x0039 && mthd >= 0x30c && mthd <= 0x328) {
        k->m2mf[3 + (mthd - 0x30c) / 4] = data;   /* OFFSET_IN .. BUFFER_NOTIFY */
        if (mthd == 0x328) {                      /* NV03_M2MF_BUFFER_NOTIFY starts the copy */
            uint32_t in = k->m2mf[3], out = k->m2mf[4], pin = k->m2mf[5], pout = k->m2mf[6];
            uint32_t len = k->m2mf[7], lines = k->m2mf[8], fmt = k->m2mf[9];
            if (fmt != 0x101) {
                fail(k, "M2MF format %08x not modelled", fmt);
                return;
            }
            for (uint32_t y = 0; y < lines; y++) {
                unsigned char *s = dma_at(k, chan, k->m2mf[1], in + (uint64_t)y * pin, len);
                unsigned char *d = dma_at(k, chan, k->m2mf[2], out + (uint64_t)y * pout, len);
                if (!s || !d)
                    return;
                memmove(d, s, len);
            }
            k->m2mf_copies++;
        }
    }
}

/* NV04 DMA method headers (incrementing and NI). The kernel CALLs each
 * pushed range (chipset >= 0x25, nouveau_gem.c:840-853) and libdrm ends it
 * with the suffix the kernel gave (RET 0x00020000, nouveau_gem.c:936-938;
 * pushbuf.c appends suffix0/suffix1): RET returns to the ring, the word
 * after it is never fetched. A range has no jump or call of its own. */
static void run(struct kdev *k, int chan, const uint32_t *w, uint32_t words) {
    for (uint32_t i = 0; i < words && !k->error[0];) {
        uint32_t h = w[i++];
        if (h == 0x00020000u && k->chipset >= 0x25)
            return;
        if ((h & 0xe0000003u) == 0x20000000u || (h & 3u) == 2u || h == 0x00020000u || (h & 0x80000003u)) {
            fail(k, "header %08x is not a method header", h);
            return;
        }
        uint32_t count = (h >> 18) & 0x7ff, subc = (h >> 13) & 7, mthd = h & 0x1ffc, ni = (h >> 30) & 1;
        if (i + count > words) {
            fail(k, "method %04x count %u runs past the pushed range", mthd, count);
            return;
        }
        for (uint32_t n = 0; n < count; n++) {
            method(k, chan, subc, mthd, w[i++]);
            if (!ni)
                mthd += 4;
        }
    }
}

static int pushbuf(struct kdev *k, struct drm_nouveau_gem_pushbuf *req) {
    k->pushbufs++;
    if (req->channel >= MAX_CHANS || !k->chans[req->channel].live)
        return -ENOENT;
    if (req->nr_push > NOUVEAU_GEM_MAX_PUSH || req->nr_buffers > NOUVEAU_GEM_MAX_BUFFERS ||
        req->nr_relocs > NOUVEAU_GEM_MAX_RELOCS)
        return -EINVAL;
    int ret = 0;
    if (!req->nr_push)
        goto out_next;
    struct drm_nouveau_gem_pushbuf_bo *bo = (void *)(uintptr_t)req->buffers;
    struct drm_nouveau_gem_pushbuf_push *push = (void *)(uintptr_t)req->push;
    struct drm_nouveau_gem_pushbuf_reloc *reloc = (void *)(uintptr_t)req->relocs;
    int do_reloc = 0;
    /* validate_init/validate_list (nouveau_gem.c:417-580): every object of
     * the list exists, sits in one of its valid domains, and its presumed
     * placement is checked. */
    for (uint32_t i = 0; i < req->nr_buffers; i++) {
        struct kbo *b = bo_of(k, bo[i].handle);
        if (!b)
            return -ENOENT;
        uint32_t valid = bo[i].valid_domains & (NOUVEAU_GEM_DOMAIN_VRAM | NOUVEAU_GEM_DOMAIN_GART);
        if (!(valid & b->domain)) {
            fail(k, "buffer %u valid domains %x exclude its placement %x (move not modelled)", b->handle,
                 bo[i].valid_domains, b->domain);
            return -EINVAL;
        }
        shadow_flush(k, b); /* D2: CPU writes reach VRAM before the GPU reads */
        if (b->offset != bo[i].presumed.offset ||
            !((b->domain == NOUVEAU_GEM_DOMAIN_VRAM && (bo[i].presumed.domain & NOUVEAU_GEM_DOMAIN_VRAM)) ||
              (b->domain == NOUVEAU_GEM_DOMAIN_GART && (bo[i].presumed.domain & NOUVEAU_GEM_DOMAIN_GART)))) {
            bo[i].presumed.domain = b->domain;
            bo[i].presumed.offset = b->offset;
            bo[i].presumed.valid = 0;
            do_reloc = 1;
        } else {
            bo[i].presumed.valid = 1;
        }
    }
    /* nouveau_gem_pushbuf_reloc_apply (643-717). */
    if (do_reloc)
        for (uint32_t i = 0; i < req->nr_relocs; i++) {
            struct drm_nouveau_gem_pushbuf_reloc *r = &reloc[i];
            if (r->bo_index >= req->nr_buffers || r->reloc_bo_index >= req->nr_buffers)
                return -EINVAL;
            struct drm_nouveau_gem_pushbuf_bo *b = &bo[r->bo_index];
            if (b->presumed.valid)
                continue;
            struct kbo *c = bo_of(k, bo[r->reloc_bo_index].handle);
            if ((uint64_t)r->reloc_bo_offset + 4 > c->size)
                return -EINVAL;
            uint32_t data;
            if (r->flags & NOUVEAU_GEM_RELOC_LOW)
                data = (uint32_t)(b->presumed.offset + r->data);
            else if (r->flags & NOUVEAU_GEM_RELOC_HIGH)
                data = (uint32_t)((b->presumed.offset + r->data) >> 32);
            else
                data = r->data;
            if (r->flags & NOUVEAU_GEM_RELOC_OR)
                data |= b->presumed.domain == NOUVEAU_GEM_DOMAIN_GART ? r->tor : r->vor;
            memcpy(store(k, c) + r->reloc_bo_offset, &data, 4);
            if (c->shadow) { /* the client's view follows, as with a direct mapping */
                memcpy(c->shadow + r->reloc_bo_offset, &data, 4);
                memcpy(c->image + r->reloc_bo_offset, &data, 4);
            }
            k->relocs_applied++;
        }
    /* Round 3 (design section 15): every range is copied into kernel memory
     * and verified there; only the verified copies are executed (the GPU
     * never fetches from memory the client can still write). */
    struct nv61_vfy_buffer *vb = calloc(req->nr_buffers ? req->nr_buffers : 1, sizeof(*vb));
    struct nv61_vfy_range *vr = calloc(req->nr_push, sizeof(*vr));
    uint32_t **copies = calloc(req->nr_push, sizeof(*copies));
    assert(vb && vr && copies);
    for (uint32_t i = 0; i < req->nr_buffers; i++) {
        struct kbo *b = bo_of(k, bo[i].handle);
        vb[i] = (struct nv61_vfy_buffer){b->domain == NOUVEAU_GEM_DOMAIN_VRAM ? NV61_VFY_VRAM : NV61_VFY_GART,
                                         b->offset, b->size};
    }
    for (uint32_t i = 0; i < req->nr_push && !ret; i++) {
        struct kbo *b = push[i].bo_index < req->nr_buffers ? bo_of(k, bo[push[i].bo_index].handle) : NULL;
        uint64_t len = push[i].length & 0x7fffffu;
        if (!b || push[i].offset + len > b->size || (push[i].offset | len) & 3) {
            ret = -EINVAL;
            break;
        }
        copies[i] = malloc(len ? len : 4);
        assert(copies[i]);
        memcpy(copies[i], store(k, b) + push[i].offset, len);
        vr[i] = (struct nv61_vfy_range){copies[i], (uint32_t)(len / 4)};
    }
    struct psync ps = {k, (int)req->channel, vr, req->nr_push, 0, 0, 0};
    if (!ret) {
        struct nv61_vfy_reader rd = {.ctx = &ps, .read = fixture_read, .sync = fixture_sync};
        struct nv61_vfy_fault f;
        ret = nv61_vfy_submit(k->chans[req->channel].vfy, vb, req->nr_buffers, vr, req->nr_push, &rd, &f);
        if (ret) {
            k->refusals++;
            k->last_fault = f;
            if (!k->expect_refusal)
                fail(k, "verifier refused range %u word %u (subc %u class %04x method %04x data %08x): %s", f.range,
                     f.word, f.subc, f.oclass, f.mthd, f.data, f.rule);
        }
    }
    if (!ret) {
        k->verified_ranges += req->nr_push;
        for (uint32_t i = 0; i < req->nr_push; i++) {
            k->verified_words += vr[i].count;
            k->push_words += vr[i].count;
        }
        fixture_sync(&ps, req->nr_push, 0); /* the rest of the verified copies */
    }
    for (uint32_t i = 0; i < req->nr_push; i++)
        free(copies[i]);
    free(copies);
    free(vr);
    free(vb);
    if (ret)
        goto out_next;
    if (k->error[0])
        ret = -EIO;
out_next:
    /* nouveau_gem.c:932-943: chipset >= 0x25 ends a client range with RET. */
    req->suffix0 = k->chipset >= 0x25 ? 0x00020000u : 0;
    req->suffix1 = 0;
    req->vram_available = k->ram_user;
    req->gart_available = GART_BYTES;
    return ret;
}

static int nvif(struct kdev *k, void *data, size_t bytes) {
    struct nvif_ioctl_v0 *v0 = data;
    if (bytes < sizeof(*v0) || v0->version != 0)
        return -ENOSYS;
    void *body = v0->data;
    size_t size = bytes - sizeof(*v0);
    int chan = -1;
    if (v0->route == 0xff) {
        /* nouveau_abi16_usif: token names an abi16 channel; only NEW, MTHD
         * and SCLASS may be routed to it. */
        if (v0->type != NVIF_IOCTL_V0_NEW && v0->type != NVIF_IOCTL_V0_MTHD && v0->type != NVIF_IOCTL_V0_SCLASS)
            return -EACCES;
        if (v0->token >= MAX_CHANS || !k->chans[v0->token].live)
            return -EINVAL;
        chan = (int)v0->token;
    }
    switch (v0->type) {
    case NVIF_IOCTL_V0_NEW: {
        struct nvif_ioctl_new_v0 *n = body;
        if (size < sizeof(*n) || n->version != 0)
            return -ENOSYS;
        if (chan >= 0) {
            int ok = 0;
            for (const int32_t *c = k->sclass; *c; c++)
                ok |= *c == n->oclass;
            if (!ok) {
                k->refused_classes++;
                return -EINVAL;
            }
            struct kobj *o = obj_new(k);
            if (!o)
                return -ENOMEM;
            *o = (struct kobj){1, OBJ_ENGINE, chan, n->object, n->handle, n->oclass, 0, 0, 0};
            if (nv61_vfy_add_object(k->chans[chan].vfy, n->handle, (uint32_t)n->oclass))
                fail(k, "verifier: object %08x not recorded", n->handle);
            return 0;
        }
        if (v0->object != 0 || n->oclass != NV_DEVICE)
            return -EINVAL;
        struct nv_device_v0 *a = (void *)n->data;
        if (size < sizeof(*n) + sizeof(*a) || a->device != ~0ULL)
            return -EINVAL;
        struct kobj *o = obj_new(k);
        if (!o)
            return -ENOMEM;
        *o = (struct kobj){1, OBJ_DEVICE, -1, n->object, n->handle, n->oclass, 0, 0, 0};
        return 0;
    }
    case NVIF_IOCTL_V0_MTHD: {
        struct nvif_ioctl_mthd_v0 *m = body;
        struct kobj *o = obj_by_id(k, v0->object);
        if (size < sizeof(*m) || !o || o->kind != OBJ_DEVICE || m->method != NV_DEVICE_V0_INFO)
            return -EINVAL;
        struct nv_device_info_v0 *info = (void *)m->data;
        if (size < sizeof(*m) + sizeof(*info) || info->version != 0)
            return -ENOSYS;
        /* nvkm/engine/device/user.c nvkm_udevice_info */
        info->platform = (uint8_t)k->platform;
        info->chipset = (uint16_t)k->chipset;
        info->revision = 0xa1;
        info->family = (uint8_t)k->family;
        info->ram_size = VRAM_BYTES;
        info->ram_user = k->ram_user;
        snprintf(info->chip, sizeof(info->chip), "%s", k->chip);
        snprintf(info->name, sizeof(info->name), "%s", k->name);
        return 0;
    }
    case NVIF_IOCTL_V0_DEL: {
        struct kobj *o = obj_by_id(k, v0->object);
        if (!o)
            return -ENOENT;
        if (o->kind == OBJ_ENGINE && o->chan >= 0 && k->chans[o->chan].vfy)
            nv61_vfy_remove(k->chans[o->chan].vfy, o->handle);
        o->live = 0;
        return 0;
    }
    default:
        return -EINVAL;
    }
}

static void chan_free(struct kdev *k, int c) {
    for (unsigned i = 0; i < MAX_OBJS; i++)
        if (k->objs[i].live && k->objs[i].chan == c)
            k->objs[i].live = 0;
    struct kbo *n = bo_of(k, k->chans[c].ntfy);
    if (n) {
        n->kernel_ref = 0;
        bo_release(k, n);
    }
    free(k->chans[c].gr);
    free(k->chans[c].vfy);
    k->chans[c] = (struct kchan){0};
}

static int ctxdma(struct kdev *k, int chan, uint32_t handle, uint32_t target, uint64_t start, uint64_t limit) {
    if (obj_by_handle(k, chan, handle))
        return -EEXIST;
    struct kobj *o = obj_new(k);
    if (!o)
        return -ENOMEM;
    *o = (struct kobj){1, OBJ_CTXDMA, chan, 0, handle, 0x3d, target, start, limit};
    return 0;
}

static int drm_command(struct kdev *k, unsigned nr, void *arg, size_t bytes) {
    switch (nr) {
    case DRM_NOUVEAU_GETPARAM: {
        struct drm_nouveau_getparam *p = arg;
        switch (p->param) {
        case NOUVEAU_GETPARAM_CHIPSET_ID: p->value = k->chipset; break;
        case NOUVEAU_GETPARAM_PCI_VENDOR: p->value = 0x10de; break;
        case NOUVEAU_GETPARAM_PCI_DEVICE: p->value = k->pci_device; break;
        case NOUVEAU_GETPARAM_BUS_TYPE: p->value = k->platform == NV_DEVICE_INFO_V0_AGP ? 0 : 1; break;
        case NOUVEAU_GETPARAM_FB_SIZE: p->value = k->ram_user; break;
        case NOUVEAU_GETPARAM_AGP_SIZE: p->value = GART_BYTES; break;
        case NOUVEAU_GETPARAM_PTIMER_TIME: p->value = 1000000; break;
        case NOUVEAU_GETPARAM_HAS_BO_USAGE: p->value = 1; break;
        case NOUVEAU_GETPARAM_HAS_PAGEFLIP: p->value = 1; break;
        default: return -EINVAL;
        }
        return 0;
    }
    case DRM_NOUVEAU_SETPARAM:
        return -EINVAL;
    case DRM_NOUVEAU_CHANNEL_ALLOC: {
        struct drm_nouveau_channel_alloc *init = arg;
        if (init->fb_ctxdma_handle == ~0u || init->tt_ctxdma_handle == ~0u)
            return -EINVAL;
        int c = -1;
        for (int i = 0; i < MAX_CHANS && c < 0; i++)
            if (!k->chans[i].live)
                c = i;
        if (c < 0)
            return -ENOSPC;
        /* nouveau_channel_init (pre-NV50): the client's VRAM and GART ctxdmas. */
        int e = ctxdma(k, c, init->fb_ctxdma_handle, NOUVEAU_GEM_DOMAIN_VRAM, 0, k->ram_user - 1);
        if (!e)
            e = ctxdma(k, c, init->tt_ctxdma_handle, NOUVEAU_GEM_DOMAIN_GART, 0, GART_BYTES - 1);
        struct kbo *ntfy = e ? NULL : bo_new(k, 4096, NOUVEAU_GEM_DOMAIN_GART);
        if (!ntfy) {
            chan_free(k, c);
            return e ? e : -ENOMEM;
        }
        ntfy->kernel_ref = 1;
        k->chans[c] = (struct kchan){1, ntfy->handle, 0, calloc(1, sizeof(struct gr3d)),
                                     calloc(1, sizeof(struct nv61_vfy)), {k, c}};
        struct kchan *kc = &k->chans[c];
        assert(kc->gr && kc->vfy);
        gr3d_init(kc->gr, k->chipset >= 0x40, &kc->mem, gr3d_mem_cb);
        nv61_vfy_init(kc->vfy, k->chipset);
        /* the channel's whole VRAM and GART DMA objects (nouveau_chan.c:405-445) */
        if (nv61_vfy_add_dma(kc->vfy, init->fb_ctxdma_handle, NV61_VFY_VRAM, 1, 0, k->ram_user - 1) ||
            nv61_vfy_add_dma(kc->vfy, init->tt_ctxdma_handle, NV61_VFY_GART, 1, 0, GART_BYTES - 1))
            fail(k, "verifier: channel DMA objects not recorded");
        init->channel = c;
        /* Linux 6.1.100 default nouveau_vram_pushbuf=0: the kernel's push
         * buffer, hence the client's, lives in GART (nouveau_chan.c). */
        init->pushbuf_domains = NOUVEAU_GEM_DOMAIN_GART;
        init->notifier_handle = ntfy->handle;
        init->nr_subchan = 0; /* set only below CELSIUS (nouveau_abi16.c:318-324) */
        return 0;
    }
    case DRM_NOUVEAU_CHANNEL_FREE: {
        struct drm_nouveau_channel_free *f = arg;
        if (f->channel < 0 || f->channel >= MAX_CHANS || !k->chans[f->channel].live)
            return -ENOENT;
        chan_free(k, f->channel);
        return 0;
    }
    case DRM_NOUVEAU_NOTIFIEROBJ_ALLOC: {
        struct drm_nouveau_notifierobj_alloc *info = arg;
        if (info->channel >= MAX_CHANS || !k->chans[info->channel].live)
            return -ENOENT;
        struct kchan *c = &k->chans[info->channel];
        if (!info->size || c->heap + info->size > 4096)
            return -ENOMEM;
        struct kbo *n = bo_of(k, c->ntfy);
        /* not AGP: NV_DMA_V0_TARGET_VM over the notifier block (545-600) */
        int e = ctxdma(k, (int)info->channel, info->handle, NOUVEAU_GEM_DOMAIN_GART, n->offset + c->heap,
                       n->offset + c->heap + info->size - 1);
        if (e)
            return e;
        if (nv61_vfy_add_dma(c->vfy, info->handle, NV61_VFY_GART, 0, n->offset + c->heap,
                             n->offset + c->heap + info->size - 1))
            fail(k, "verifier: notifier %08x not recorded", info->handle);
        info->offset = c->heap;
        c->heap += info->size;
        return 0;
    }
    case DRM_NOUVEAU_GPUOBJ_FREE: {
        struct drm_nouveau_gpuobj_free *f = arg;
        struct kobj *o = f->channel >= 0 && f->channel < MAX_CHANS ? obj_by_handle(k, f->channel, f->handle) : NULL;
        if (!o)
            return -ENOENT;
        nv61_vfy_remove(k->chans[f->channel].vfy, f->handle);
        o->live = 0;
        return 0;
    }
    case DRM_NOUVEAU_NVIF:
        return nvif(k, arg, bytes);
    case DRM_NOUVEAU_GEM_NEW: {
        struct drm_nouveau_gem_new *req = arg;
        struct kbo *b = bo_new(k, req->info.size, req->info.domain);
        if (!b)
            return -ENOMEM;
        /* nouveau_bo.c:235-255 (pre-Tesla): zeta = tile_flags & 7, mode =
         * tile_mode, contig unless NONCONTIG; a tiled VRAM object gets an
         * NV10+ tiling region, which this fixture does not model (the
         * addresses it decodes stay linear). */
        b->tile_mode = req->info.tile_mode;
        b->tile_flags = (req->info.tile_flags & NOUVEAU_GEM_TILE_NONCONTIG) | (req->info.tile_flags & 7u);
        bo_info(b, &req->info);
        return 0;
    }
    case DRM_NOUVEAU_GEM_INFO: {
        struct drm_nouveau_gem_info *req = arg;
        struct kbo *b = bo_of(k, req->handle);
        if (!b || !b->live)
            return -ENOENT;
        bo_info(b, req);
        return 0;
    }
    case DRM_NOUVEAU_GEM_PUSHBUF:
        return pushbuf(k, arg);
    case DRM_NOUVEAU_GEM_CPU_PREP: {
        struct drm_nouveau_gem_cpu_prep *req = arg;
        struct kbo *b = bo_of(k, req->handle);
        if (!b || !b->live)
            return -ENOENT;
        shadow_refresh(k, b); /* the fixture's GPU is idle once GEM_PUSHBUF returns */
        return 0;
    }
    case DRM_NOUVEAU_GEM_CPU_FINI:
        return 0;
    default:
        fail(k, "nouveau ioctl %#x not modelled", nr);
        return -EINVAL;
    }
}

/* drm_ioctl.c drm_copy_field */
static void copy_field(char *buf, __kernel_size_t *len, const char *value) {
    size_t n = strlen(value);
    if (n > *len)
        n = *len;
    *len = strlen(value);
    if (n && buf)
        memcpy(buf, value, n);
}

static int fixture_ioctl(void *opaque, unsigned request, void *arg, size_t bytes) {
    struct kdev *k = opaque;
    k->ioctls++;
    unsigned type = (request >> 8) & 0xff, nr = request & 0xff, size = (request >> 16) & 0x3fff;
    if (size != bytes) {
        fail(k, "request %08x with %zu argument bytes", request, bytes);
        return -EINVAL;
    }
    if (k->render) {   /* fx-drmrender: drm_ioctl + drm_ioctl_permit for a render-node file */
        int permit = dra_render_permit(&dra_nouveau_table, request);
        if (permit) {
            k->render_refused++;
            k->last_refused = request;
            return permit;
        }
    }
    if (type == 'C') {
        if (request == CG_DRM_IOCTL_MAP) {
            struct cg_drm_map *m = arg;
            struct kbo *b = NULL;
            for (unsigned i = 0; i < MAX_BOS && !b; i++)
                if (k->bos[i].live && k->bos[i].map_handle == m->offset)
                    b = &k->bos[i];
            if (!b || m->bytes != b->size || b->mapped)
                return -EINVAL;
            if (b->domain == NOUVEAU_GEM_DOMAIN_GART) {
                b->mapped = store(k, b); /* D2: system pages mapped directly */
            } else {
                b->shadow = malloc(b->size);
                b->image = malloc(b->size);
                if (!b->shadow || !b->image)
                    return -ENOMEM;
                memcpy(b->shadow, store(k, b), b->size);
                memcpy(b->image, b->shadow, b->size);
                b->mapped = b->shadow; /* D2: VRAM as a RAM shadow */
            }
            m->address = (uint64_t)(uintptr_t)b->mapped;
            k->maps++;
            return 0;
        }
        if (request == CG_DRM_IOCTL_UNMAP) {
            struct cg_drm_unmap *u = arg;
            for (unsigned i = 0; i < MAX_BOS; i++) {
                struct kbo *b = &k->bos[i];
                if (b->mapped && (uint64_t)(uintptr_t)b->mapped == u->address) {
                    if (u->bytes != b->size)
                        return -EINVAL;
                    shadow_flush(k, b);
                    free(b->shadow);
                    free(b->image);
                    b->shadow = b->image = NULL;
                    b->mapped = NULL;
                    k->unmaps++;
                    bo_release(k, b);
                    return 0;
                }
            }
            return -EINVAL;
        }
        if (request == CG_DRM_IOCTL_PRESENT) {
            struct cg_drm_present *p = arg;
            struct kbo *b = bo_of(k, p->handle);
            const struct cm_display *d = k->display;
            if (!b || !b->live || b->tile_mode || p->width != d->width || p->height != d->height ||
                p->cpp * 8 != d->color_bits ||
                (uint64_t)p->offset + (uint64_t)(p->height - 1) * p->pitch + (uint64_t)p->width * p->cpp > b->size)
                return -EINVAL;
            shadow_flush(k, b);
            for (uint32_t y = 0; y < p->height; y++)
                memcpy(d->framebuffer + d->front + (uint64_t)y * d->color_pitch,
                       store(k, b) + p->offset + (uint64_t)y * p->pitch, (size_t)p->width * p->cpp);
            k->presents++;
            k->last_present = *p;
            k->present_offset = b->offset;
            return 0;
        }
        return -EINVAL;
    }
    if (type != DRM_IOCTL_BASE) {
        fail(k, "request %08x of type %#x", request, type);
        return -EINVAL;
    }
    if (nr >= DRM_COMMAND_BASE && nr < DRM_COMMAND_END)
        return drm_command(k, nr - DRM_COMMAND_BASE, arg, bytes);
    switch (nr) {
    case 0x00: { /* DRM_IOCTL_VERSION, drm_ioctl.c drm_version */
        struct drm_version *v = arg;
        v->version_major = 1;
        v->version_minor = 3;
        v->version_patchlevel = 1;
        copy_field(v->name, &v->name_len, "nouveau");
        copy_field(v->date, &v->date_len, "20120801");
        copy_field(v->desc, &v->desc_len, "nVidia Riva/TNT/GeForce/Quadro/Tesla/Tegra K1+");
        return 0;
    }
    case 0x09: { /* DRM_IOCTL_GEM_CLOSE */
        struct drm_gem_close *c = arg;
        struct kbo *b = bo_of(k, c->handle);
        if (!b || !b->live)
            return -EINVAL;
        b->live = 0;
        bo_release(k, b);
        return 0;
    }
    case 0x2d: /* DRM_IOCTL_PRIME_HANDLE_TO_FD */
    case 0x2e: /* DRM_IOCTL_PRIME_FD_TO_HANDLE: no cross-process sharing (gpuplat 4.2) */
        return -EOPNOTSUPP;
    default:
        fail(k, "DRM core ioctl %#x not modelled", nr);
        return -EINVAL;
    }
}

/* nvkm/engine/gr/nv34.c:110-129 and nv40.c:451-468 (the classes a channel
 * may create), plus the NV10 software class of sw/nv10.c. */
static const int32_t sclass_nv34[] = {0x0012, 0x0019, 0x0030, 0x0039, 0x0043, 0x0044, 0x004a, 0x0062, 0x0072,
                                      0x0089, 0x008a, 0x009f, 0x0362, 0x0389, 0x038a, 0x039e, 0x0597, 0x0697,
                                      0x016e, 0};
/* nvkm/engine/gr/nv35.c:110-130 (also selected by NV36). */
static const int32_t sclass_nv35[] = {0x0012, 0x0019, 0x0030, 0x0039, 0x0043, 0x0044, 0x004a, 0x0062, 0x0072,
                                      0x0089, 0x008a, 0x009f, 0x0362, 0x0389, 0x038a, 0x039e, 0x0497, 0x0597,
                                      0x016e, 0};
static const int32_t sclass_nv40[] = {0x0012, 0x0019, 0x0030, 0x0039, 0x0043, 0x0044, 0x004a, 0x0062, 0x0072,
                                      0x0089, 0x008a, 0x009f, 0x3062, 0x3089, 0x309e, 0x4097, 0x016e, 0};
/* fx-nv30 round 5: the nv44-class graphics engine (nvkm gr/nv44.c:84-99) */
static const int32_t sclass_nv44[] = {0x0012, 0x0019, 0x0030, 0x0039, 0x0043, 0x0044, 0x004a, 0x0062, 0x0072,
                                      0x0089, 0x008a, 0x009f, 0x3062, 0x3089, 0x309e, 0x4497, 0x016e, 0};

static struct kdev *kdev_new(const char *label, uint32_t chipset, uint32_t pci, uint32_t family, const char *chip,
                             const char *name, const int32_t *sclass, uint64_t reserved) {
    struct kdev *k = calloc(1, sizeof(*k));
    assert(k);
    k->label = label;
    k->chipset = chipset;
    k->pci_device = pci;
    k->family = family;
    k->platform = NV_DEVICE_INFO_V0_AGP;
    k->chip = chip;
    k->name = name;
    k->sclass = sclass;
    k->vram = calloc(1, VRAM_BYTES);
    k->gart = calloc(1, GART_BYTES);
    k->log = calloc(LOG_MAX, sizeof(*k->log));
    assert(k->vram && k->gart && k->log);
    k->ram_user = VRAM_BYTES - reserved; /* instmem reservation (design D3) */
    k->vram_next = 0;
    return k;
}

static void kdev_free(struct kdev *k) {
    for (unsigned i = 0; i < MAX_BOS; i++) {
        free(k->bos[i].shadow);
        free(k->bos[i].image);
    }
    free(k->vram);
    free(k->gart);
    free(k->log);
    free(k);
}

static unsigned live_bos(const struct kdev *k) {
    unsigned n = 0;
    for (unsigned i = 0; i < MAX_BOS; i++)
        n += k->bos[i].live || k->bos[i].kernel_ref || k->bos[i].mapped;
    return n;
}
static unsigned live_objs(const struct kdev *k) {
    unsigned n = 0;
    for (unsigned i = 0; i < MAX_OBJS; i++)
        n += k->objs[i].live;
    return n;
}
static unsigned live_chans(const struct kdev *k) {
    unsigned n = 0;
    for (unsigned i = 0; i < MAX_CHANS; i++)
        n += k->chans[i].live;
    return n;
}

/* --------------------------------------------------------- the tests --- */
#define FRONT 4096u
#define TAIL 4096u
#define GUARD 0xA5u
#define PAD 32u

static int checks;
#define CHECK(cond, ...)                                                                                       \
    do {                                                                                                       \
        if (!(cond)) {                                                                                         \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                                               \
            fprintf(stderr, __VA_ARGS__);                                                                      \
            fputc('\n', stderr);                                                                               \
            exit(1);                                                                                           \
        }                                                                                                      \
        checks++;                                                                                              \
    } while (0)

static struct cm_display display_for(struct kdev *k, unsigned w, unsigned h) {
    struct cm_display d;
    memset(&d, 0, sizeof(d));
    unsigned pitch = w * 4 + PAD;
    uint32_t bytes = FRONT + pitch * h + TAIL;
    k->framebuffer = malloc(bytes);
    assert(k->framebuffer);
    memset(k->framebuffer, GUARD, bytes);
    d.driver = CG_FAMILY_NV30;
    d.chipset = k->chipset;
    d.width = w;
    d.height = h;
    d.color_bits = 32;
    d.depth_bits = 24;
    d.stencil_bits = 8;
    d.double_buffer = 1;
    d.framebuffer = k->framebuffer;
    d.framebuffer_bytes = bytes;
    d.front = FRONT;
    d.color_pitch = pitch;
    d.opaque = k;
    d.ioctl = fixture_ioctl;
    return d;
}

static uint32_t fbits(float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

/* Index of the first logged method (class, mthd) at or after `from`, or -1. */
static long find(const struct kdev *k, uint32_t from, uint32_t grclass, uint32_t mthd) {
    for (uint32_t i = from; i < k->nlog; i++)
        if (k->log[i].grclass == grclass && k->log[i].mthd == mthd)
            return i;
    return -1;
}

static void object_created(struct kdev *k, uint32_t handle, int32_t oclass) {
    for (unsigned i = 0; i < MAX_OBJS; i++)
        if (k->objs[i].live && k->objs[i].handle == handle && k->objs[i].chan == 0 &&
            k->objs[i].kind == OBJ_ENGINE) {
            CHECK(k->objs[i].oclass == oclass, "[%s] object %08x has class %04x, expected %04x", k->label, handle,
                  k->objs[i].oclass, oclass);
            return;
        }
    CHECK(0, "[%s] object %08x (class %04x) was not created on the channel", k->label, handle, oclass);
}

static void notifier_created(struct kdev *k, uint32_t handle, uint64_t bytes) {
    struct kobj *o = obj_by_handle(k, 0, handle);
    CHECK(o && o->kind == OBJ_CTXDMA && o->target == NOUVEAU_GEM_DOMAIN_GART && o->limit - o->start + 1 == bytes,
          "[%s] notifier %08x of %llu bytes", k->label, handle, (unsigned long long)bytes);
}

/* Round 3: the expected image of the test triangle. GL (8,8) (56,8) (32,56)
 * in a 64x64 window with glOrtho(0, 64, 0, 64): the viewport flips y
 * (nv30_validate_viewport: SCALE_Y -32, TRANSLATE_Y 32), so the window
 * vertices are (8,56) (56,56) (32,8). A pixel is covered when its centre is
 * strictly inside (no centre lies on an edge here; any that did would be
 * skipped as ambiguous). Covered pixels carry the barycentric interpolation
 * of the vertex colours (8 bits per channel, +-1 for rounding), the others
 * the clear colour. Returns the number of covered pixels. */
static uint32_t morton(uint32_t x, uint32_t y) {
    uint32_t m = 0;
    for (unsigned b = 0; b < 6; b++)
        m |= ((x >> b) & 1u) << (2 * b) | ((y >> b) & 1u) << (2 * b + 1);
    return m;
}
static int barycentric(double px, double py, double b[3]) {
    static const double vx[3] = {8, 56, 32}, vy[3] = {56, 56, 8};
    double area = (vx[1] - vx[0]) * (vy[2] - vy[0]) - (vx[2] - vx[0]) * (vy[1] - vy[0]);
    b[0] = ((vx[1] - px) * (vy[2] - py) - (vx[2] - px) * (vy[1] - py)) / area;
    b[1] = ((vx[2] - px) * (vy[0] - py) - (vx[0] - px) * (vy[2] - py)) / area;
    b[2] = 1.0 - b[0] - b[1];
    double m = fmin(b[0], fmin(b[1], b[2]));
    return fabs(m) < 1e-9 ? -1 : m > 0;
}
static unsigned check_triangle(struct kdev *k, const char *what, const unsigned char *img, uint32_t pitch,
                               const uint32_t vcol[3], uint32_t clear) {
    unsigned covered = 0;
    for (uint32_t y = 0; y < 64; y++)
        for (uint32_t x = 0; x < 64; x++) {
            double b[3];
            int in = barycentric(x + 0.5, y + 0.5, b);
            if (in < 0)
                continue;
            uint32_t v;
            memcpy(&v, img + (pitch ? (uint64_t)y * pitch + x * 4u : (uint64_t)morton(x, y) * 4u), 4);
            v &= 0x00ffffffu;
            if (!in) {
                CHECK(v == clear, "[%s] %s: pixel (%u,%u) outside the triangle = %06x, clear colour %06x", k->label,
                      what, x, y, v, clear);
                continue;
            }
            covered++;
            for (unsigned sh = 0; sh < 24; sh += 8) {
                double e = 0;
                for (unsigned i = 0; i < 3; i++)
                    e += b[i] * (double)((vcol[i] >> sh) & 0xff);
                int got = (int)((v >> sh) & 0xff), want = (int)lround(e);
                CHECK(abs(got - want) <= 1, "[%s] %s: pixel (%u,%u) = %06x, channel %u expected %d", k->label, what, x,
                      y, v, sh / 8, want);
            }
        }
    return covered;
}

/* Round 3: a hostile submission on the live channel the client opened: the
 * 3D object and VRAM DMA object it created, a clear of a render target
 * placed over a buffer the submission does not name (another client's
 * memory, or the owner's scanout). The verifier must refuse it before
 * anything runs and leave memory as it was; the same stream aimed at a
 * buffer it names is admitted and the model clears exactly that buffer. */
static void hostile(struct kdev *k, uint32_t class3d) {
    struct drm_nouveau_gem_new pb = {.info = {.size = 4096, .domain = NOUVEAU_GEM_DOMAIN_GART}};
    struct drm_nouveau_gem_new victim = {.info = {.size = 65536, .domain = NOUVEAU_GEM_DOMAIN_VRAM}};
    struct drm_nouveau_gem_new target = {.info = {.size = 16384, .domain = NOUVEAU_GEM_DOMAIN_VRAM}};
    CHECK(!drm_command(k, DRM_NOUVEAU_GEM_NEW, &pb, sizeof(pb)) &&
              !drm_command(k, DRM_NOUVEAU_GEM_NEW, &victim, sizeof(victim)) &&
              !drm_command(k, DRM_NOUVEAU_GEM_NEW, &target, sizeof(target)),
          "[%s] hostile: GEM_NEW", k->label);
    memset(k->vram + victim.info.offset, 0x5a, 65536);
    memset(k->vram + target.info.offset, 0, 16384);
    uint32_t pitch = class3d >= 0x4097 ? 256 : 256u << 16 | 256;
#define HDR(m, n) ((uint32_t)(n) << 18 | 7u << 13 | (m))
    for (int attempt = 0; attempt < 2; attempt++) {
        uint64_t rt = attempt ? target.info.offset : victim.info.offset;
        const uint32_t w[] = {HDR(0x0000, 1), 0xbeef3097, HDR(0x0194, 1), 0xbeef0201,
                              HDR(0x0200, 3), 64u << 16, 64u << 16, 0x148, HDR(0x020c, 2), pitch, (uint32_t)rt,
                              HDR(0x0220, 1), 1, HDR(0x1d90, 1), 0xffff00ffu, HDR(0x1d94, 1), 0xf0,
                              0x00020000u, 0};
        memcpy(k->gart + pb.info.offset, w, sizeof(w));
        struct drm_nouveau_gem_pushbuf_bo bos[2] = {
            {.handle = pb.info.handle, .valid_domains = NOUVEAU_GEM_DOMAIN_GART, .read_domains = NOUVEAU_GEM_DOMAIN_GART,
             .presumed = {.valid = 1, .domain = NOUVEAU_GEM_DOMAIN_GART, .offset = pb.info.offset}},
            {.handle = target.info.handle, .valid_domains = NOUVEAU_GEM_DOMAIN_VRAM,
             .write_domains = NOUVEAU_GEM_DOMAIN_VRAM,
             .presumed = {.valid = 1, .domain = NOUVEAU_GEM_DOMAIN_VRAM, .offset = target.info.offset}}};
        struct drm_nouveau_gem_pushbuf_push push = {.bo_index = 0, .offset = 0, .length = sizeof(w)};
        struct drm_nouveau_gem_pushbuf req = {.channel = 0, .nr_buffers = 2, .buffers = (uintptr_t)bos,
                                              .nr_push = 1, .push = (uintptr_t)&push};
        uint32_t refusals = k->refusals, clears = k->chans[0].gr->clears;
        k->expect_refusal = 1;
        int e = pushbuf(k, &req);
        k->expect_refusal = 0;
        if (!attempt) {
            CHECK(e == -EACCES && k->refusals == refusals + 1 && k->chans[0].gr->clears == clears,
                  "[%s] hostile clear over an unnamed buffer: GEM_PUSHBUF %d", k->label, e);
            CHECK(k->last_fault.mthd == 0x1d94 && strstr(k->last_fault.rule, "COLOR0"),
                  "[%s] refusal at method %04x: %s", k->label, k->last_fault.mthd, k->last_fault.rule);
            for (uint32_t i = 0; i < 65536; i++)
                CHECK(k->vram[victim.info.offset + i] == 0x5a, "[%s] the refused clear changed byte %u", k->label, i);
        } else {
            CHECK(!e && k->chans[0].gr->clears == clears + 1, "[%s] admitted clear: GEM_PUSHBUF %d (%s)", k->label, e,
                  k->error);
            for (uint32_t i = 0; i < 16384; i += 4) {
                uint32_t v;
                memcpy(&v, k->vram + target.info.offset + i, 4);
                CHECK(v == 0xffff00ffu, "[%s] admitted clear: word %u = %08x", k->label, i / 4, v);
            }
        }
    }
#undef HDR
    printf("PASS [%s] verifier: hostile clear over an unnamed VRAM buffer refused at CLEAR_BUFFERS (\"%s\"), "
           "memory unchanged; the same clear of a named buffer admitted and rendered\n",
           k->label, k->last_fault.rule);
    struct drm_gem_close cl[3] = {{.handle = pb.info.handle}, {.handle = victim.info.handle},
                                  {.handle = target.info.handle}};
    for (int i = 0; i < 3; i++)
        CHECK(!fixture_ioctl(k, DRM_IOCTL_GEM_CLOSE, &cl[i], sizeof(cl[i])), "[%s] GEM_CLOSE", k->label);
}

static void frame(struct kdev *k, uint32_t class3d, uint32_t sswz, uint32_t sifm) {
    const unsigned W = 64, H = 64;
    struct cm_display d = display_for(k, W, H);
    k->display = &d;
    struct cm_context *c = cm_create(&d, NULL);
    CHECK(c, "[%s] cm_create failed (fixture: %s)", k->label, k->error[0] ? k->error : "no error");
    CHECK(!k->error[0], "[%s] fixture error during screen creation: %s", k->label, k->error);
    char expect[8];
    snprintf(expect, sizeof(expect), "NV%02X", k->chipset);
    CHECK(!strcmp((const char *)gl.GetString(GL_RENDERER), expect), "[%s] GL_RENDERER %s", k->label,
          (const char *)gl.GetString(GL_RENDERER));
    CHECK(!strcmp((const char *)gl.GetString(GL_VENDOR), "nouveau"), "[%s] GL_VENDOR %s", k->label,
          (const char *)gl.GetString(GL_VENDOR));

    /* Screen creation (nv30_screen.c:632-815): the objects and notifiers. */
    object_created(k, 0x00000000, 0x0030);
    object_created(k, 0xbeef3097, (int32_t)class3d);
    object_created(k, 0xbeef3901, 0x0039);
    object_created(k, 0xbeef6201, 0x0062);
    object_created(k, 0xbeef5201, (int32_t)sswz);
    object_created(k, 0xbeef7701, (int32_t)sifm);
    notifier_created(k, 0xbeef1e00, 32);
    notifier_created(k, 0xbeef0301, 32);
    notifier_created(k, 0xbeef0351, 4096 - 128);
    long bind = find(k, 0, (uint32_t)-1, 0);
    CHECK(bind >= 0 && k->log[bind].data == 0xbeef3097, "[%s] first bind is the 3D object", k->label);
    long fence_dma = find(k, 0, class3d, 0x01a4);
    CHECK(fence_dma >= 0 && k->log[fence_dma].data == 0xbeef1e00, "[%s] DMA_FENCE names the fence notifier",
          k->label);
    long notify = find(k, 0, class3d, 0x0180);
    CHECK(notify >= 0 && k->log[notify].data == 0xbeef0301 && k->log[notify + 1].data == 0xbeef0201 &&
              k->log[notify + 2].data == 0xbeef0202,
          "[%s] DMA_NOTIFY, TEXTURE0 (VRAM), TEXTURE1 (GART) ctxdmas", k->label);

    /* A frame: clear, one triangle, swap. */
    uint32_t before = k->nlog, fences_before = k->fences;
    gl.Viewport(0, 0, (GLsizei)W, (GLsizei)H);
    gl.MatrixMode(GL_PROJECTION);
    gl.LoadIdentity();
    gl.Ortho(0, W, 0, H, -1, 1);
    gl.MatrixMode(GL_MODELVIEW);
    gl.LoadIdentity();
    gl.Enable(GL_DEPTH_TEST);
    gl.DepthFunc(GL_LESS);
    gl.ClearColor(0.0f, 0.5f, 1.0f, 1.0f);
    gl.ClearDepth(1.0);
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    gl.Begin(GL_TRIANGLES);
    gl.Color3f(1.0f, 0.0f, 0.0f);
    gl.Vertex3f(8.0f, 8.0f, 0.25f);
    gl.Color3f(0.0f, 1.0f, 0.0f);
    gl.Vertex3f(56.0f, 8.0f, 0.25f);
    gl.Color3f(0.0f, 0.0f, 1.0f);
    gl.Vertex3f(32.0f, 56.0f, 0.25f);
    gl.End();
    CHECK(gl.GetError() == GL_NO_ERROR, "[%s] GL error", k->label);
    gl.Finish(); /* submits the frame and waits for its fence */
    CHECK(!k->error[0], "[%s] fixture error: %s", k->label, k->error);

    /* Clear (nv30_clear.c:55-99): CLEAR_DEPTH_VALUE, CLEAR_COLOR_VALUE,
     * CLEAR_BUFFERS. B8G8R8X8 packs (0, 0.5, 1) as 0x00RRGGBB with alpha 1. */
    long clear = find(k, before, class3d, 0x1d94);
    CHECK(clear > 0, "[%s] no CLEAR_BUFFERS", k->label);
    CHECK(k->log[clear].data == (0x10 | 0x20 | 0x40 | 0x80 | 0x01 | 0x02), "[%s] CLEAR_BUFFERS %08x", k->label,
          k->log[clear].data);
    CHECK(k->log[clear - 1].mthd == 0x1d90 && (k->log[clear - 1].data & 0x00ffffffu) == 0x000080ffu,
          "[%s] CLEAR_COLOR_VALUE %08x", k->label, k->log[clear - 1].data);
    CHECK(k->log[clear - 2].mthd == 0x1d8c && k->log[clear - 2].data == 0xffffff00u,
          "[%s] CLEAR_DEPTH_VALUE %08x (Z24S8 depth 1.0, stencil 0)", k->label, k->log[clear - 2].data);
    long rt = find(k, before, class3d, 0x0210);
    CHECK(rt > 0 && rt < clear, "[%s] COLOR0_OFFSET before the clear", k->label);

    /* The triangle: BEGIN_END(TRIANGLES) ... BEGIN_END(STOP), and the three
     * positions reach the GPU (inline VERTEX_DATA or a vertex buffer). */
    long begin = -1;
    for (long i = clear; (i = find(k, (uint32_t)i + 1, class3d, 0x1808)) >= 0;)
        if (k->log[i].data == 5) {
            begin = i;
            break;
        }
    CHECK(begin > clear, "[%s] no VERTEX_BEGIN_END(TRIANGLES) after the clear", k->label);
    long end = find(k, (uint32_t)begin + 1, class3d, 0x1808);
    CHECK(end > begin && k->log[end].data == 0, "[%s] VERTEX_BEGIN_END(STOP)", k->label);
    const float xs[3] = {8.0f, 56.0f, 32.0f}, ys[3] = {8.0f, 8.0f, 56.0f};
    unsigned found = 0;
    for (unsigned v = 0; v < 3; v++) {
        int hit = 0;
        for (long i = begin; i < end && !hit; i++)
            if (k->log[i].mthd == 0x1818 && k->log[i].data == fbits(xs[v]) && i + 1 < end &&
                k->log[i + 1].data == fbits(ys[v]))
                hit = 1;
        /* or in vertex buffer memory named by VTXBUF(n) before the draw */
        for (long i = clear; i < begin && !hit; i++)
            if (k->log[i].grclass == class3d && k->log[i].mthd >= 0x1680 && k->log[i].mthd < 0x16c0) {
                uint32_t a = k->log[i].data;
                unsigned char *base = (a & 0x80000000u) ? k->gart : k->vram;
                uint64_t off = a & 0x7fffffffu;
                for (uint64_t o = off; o + 8 <= off + 4096 && o + 8 <= (base == k->gart ? GART_BYTES : VRAM_BYTES);
                     o += 4) {
                    uint32_t x, y;
                    memcpy(&x, base + o, 4);
                    memcpy(&y, base + o + 4, 4);
                    if (x == fbits(xs[v]) && y == fbits(ys[v]))
                        hit = 1;
                }
            }
        found += (unsigned)hit;
    }
    CHECK(found == 3, "[%s] %u of 3 triangle positions reached the GPU", k->label, found);

    /* The back buffer the triangle went to: the last COLOR0_OFFSET before
     * the draw (nv30 keeps power-of-two render targets swizzled,
     * nv30_miptree.c:443-449; Morton order of nv30_transfer.c:558-582). */
    long color0 = -1;
    for (long i = 0; (i = find(k, (uint32_t)i + (color0 >= 0), class3d, 0x0210)) >= 0 && i < begin;)
        color0 = i++;
    CHECK(color0 >= 0, "[%s] no COLOR0_OFFSET before the draw", k->label);
    uint32_t back = k->log[color0].data;
    CHECK((uint64_t)back + W * H * 4 <= k->ram_user, "[%s] COLOR0_OFFSET %08x outside VRAM", k->label, back);

    /* Round 3: the 3D model ran the uploaded vertex and fragment programs:
     * the Gouraud triangle over the clear colour (0, 0.5, 1) -> 0x0080ff,
     * and its depth 0.375 (z 0.25 -> -0.25 in NDC -> 0.5 * -0.25 + 0.5) in
     * the Z24S8 zeta buffer cleared to 1.0. */
    static const uint32_t gouraud[3] = {0xff0000, 0x00ff00, 0x0000ff};
    unsigned covered = check_triangle(k, "first frame", k->vram + back, 0, gouraud, 0x0080ff);
    CHECK(covered >= 1100 && covered <= 1200, "[%s] %u pixels covered", k->label, covered);
    long zeta = -1;
    for (long i = 0; (i = find(k, (uint32_t)i + (zeta >= 0), class3d, 0x0214)) >= 0 && i < begin;)
        zeta = i++;
    CHECK(zeta >= 0, "[%s] no ZETA_OFFSET before the draw", k->label);
    uint32_t zinside = 0;
    for (uint32_t y = 0; y < H; y++)
        for (uint32_t x = 0; x < W; x++) {
            double b[3];
            int in = barycentric(x + 0.5, y + 0.5, b);
            if (in < 0)
                continue;
            uint32_t z;
            memcpy(&z, k->vram + k->log[zeta].data + (uint64_t)morton(x, y) * 4, 4);
            uint32_t want = in ? (uint32_t)lround(0.375 * 0xffffff) : 0xffffffu;
            CHECK((z & 0xff) == 0 && abs((int)(z >> 8) - (int)want) <= 1, "[%s] depth (%u,%u) = %08x, expected %06x",
                  k->label, x, y, z, want);
            zinside += in;
        }
    CHECK(zinside == covered, "[%s] depth written for %u of %u covered pixels", k->label, zinside, covered);
    printf("PASS [%s] first frame rendered by the 3D model: %u pixels covered with the interpolated vertex colours, "
           "depth 0.375 written, %u pixels at the clear colour (%u VP runs, %u FP runs)\n",
           k->label, covered, W * H - covered, k->chans[0].gr->vp_runs, k->chans[0].gr->fp_runs);

    /* TTM may move an object between submissions (eviction). The fixture
     * moves the back buffer to another VRAM range; the next submission's
     * presumed offset is then stale, the kernel rewrites the relocated words
     * (nouveau_gem_pushbuf_reloc_apply) and returns the new placement, and
     * every later COLOR0_OFFSET names the new range. */
    struct kbo *moved = NULL;
    for (unsigned i = 0; i < MAX_BOS && !moved; i++)
        if (k->bos[i].live && k->bos[i].domain == NOUVEAU_GEM_DOMAIN_VRAM && k->bos[i].offset == back)
            moved = &k->bos[i];
    CHECK(moved && !moved->mapped && k->vram_next + moved->size <= k->ram_user, "[%s] back buffer to move",
          k->label);
    memcpy(k->vram + k->vram_next, k->vram + moved->offset, moved->size);
    moved->offset = k->vram_next;
    k->vram_next += moved->size;
    back = (uint32_t)moved->offset;
    uint32_t relocs_before = k->relocs_applied, second = k->nlog;
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    gl.Begin(GL_TRIANGLES);
    gl.Vertex3f(8.0f, 8.0f, 0.5f);
    gl.Vertex3f(56.0f, 8.0f, 0.5f);
    gl.Vertex3f(32.0f, 56.0f, 0.5f);
    gl.End();
    gl.Finish();
    CHECK(!k->error[0], "[%s] fixture error: %s", k->label, k->error);
    CHECK(k->relocs_applied > relocs_before, "[%s] no relocation applied after the move", k->label);
    unsigned named = 0;
    for (uint32_t i = second; i < k->nlog; i++)
        if (k->log[i].grclass == class3d && k->log[i].mthd == 0x0210) {
            CHECK(k->log[i].data == back, "[%s] COLOR0_OFFSET %08x after the move to %08x", k->label,
                  k->log[i].data, back);
            named++;
        }
    CHECK(named >= 1, "[%s] the second frame never named its colour buffer", k->label);
    /* The second frame: the current colour stays blue (glColor3f(0, 0, 1)). */
    static const uint32_t blue[3] = {0x0000ff, 0x0000ff, 0x0000ff};
    CHECK(check_triangle(k, "second frame", k->vram + back, 0, blue, 0x0080ff) == covered,
          "[%s] second frame coverage", k->label);
    uint32_t maps_before = k->maps, flushes_before = k->shadow_flushes;
    uint32_t present_from = k->nlog;
    CHECK(cm_swap(c) == 0, "[%s] cm_swap", k->label);
    gl.Finish();
    CHECK(!k->error[0], "[%s] fixture error: %s", k->label, k->error);
    struct cm_cost cost;
    cm_get_cost(c, &cost);
    CHECK(cost.error == 0, "[%s] context error %d", k->label, cost.error);

    /* Present (gpuplat 7.3): one PRESENT of a linear object; the display got
     * its bytes and no byte outside the plane changed. */
    CHECK(k->presents == 1, "[%s] %u PRESENT requests for one swap", k->label, k->presents);
    CHECK(k->last_present.width == W && k->last_present.height == H && k->last_present.cpp == 4 &&
              k->last_present.pitch >= W * 4,
          "[%s] PRESENT %ux%u cpp %u pitch %u", k->label, k->last_present.width, k->last_present.height,
          k->last_present.cpp, k->last_present.pitch);
    if (class3d < 0x4097) {
        /* RANKINE has no 3D blit for this copy (nv30_transfer.c:55-58), so
         * upstream copies swizzled -> linear with the CPU through two maps
         * (nv30_transfer_rect_cpu, 631-650): under D2 both are VRAM shadows,
         * refreshed at CPU_PREP and flushed before PRESENT. The display must
         * hold the linear image. */
        CHECK(k->maps >= maps_before + 2 && k->shadow_flushes > flushes_before,
              "[%s] the CPU copy did not go through two mapped objects", k->label);
    } else {
        /* CURIE copies with the 3D engine (nv30_transfer_rect_blit): the
         * scanout object is the colour target of the copy. */
        int target = 0;
        for (uint32_t i = present_from; i < k->nlog && !target; i++)
            target = k->log[i].grclass == class3d && k->log[i].mthd == 0x0210 &&
                     k->log[i].data == (uint32_t)k->present_offset;
        CHECK(target, "[%s] no 3D copy into the scanout object (offset %#llx)", k->label,
              (unsigned long long)k->present_offset);
    }
    /* Either way the display holds the rendered second frame, linear. */
    CHECK(check_triangle(k, "presented image", k->framebuffer + FRONT, d.color_pitch, blue, 0x0080ff) == covered,
          "[%s] presented coverage", k->label);
    for (uint32_t i = 0; i < FRONT; i++)
        CHECK(k->framebuffer[i] == GUARD, "[%s] guard before the plane", k->label);
    for (uint32_t y = 0; y < H; y++)
        for (uint32_t i = W * 4; i < d.color_pitch; i++)
            CHECK(k->framebuffer[FRONT + y * d.color_pitch + i] == GUARD, "[%s] row padding", k->label);

    /* Fences: every FENCE_VALUE reached the notifier the client polls. */
    CHECK(k->fences > fences_before, "[%s] no fence written in the frame", k->label);
    struct kbo *n = bo_of(k, k->chans[0].ntfy);
    uint32_t polled;
    memcpy(&polled, k->gart + n->offset, 4);
    CHECK(polled == k->last_fence, "[%s] fence notifier holds %u, last FENCE_VALUE %u", k->label, polled,
          k->last_fence);
    CHECK(k->pushbufs > 1 && k->push_words > 64, "[%s] %u submissions, %u words", k->label, k->pushbufs,
          k->push_words);

    printf("PASS [%s] class %04x: %u ioctls, %u GEM_PUSHBUF, %u words, %u methods, %u relocations applied, "
           "%u fences, %u M2MF copies, %u maps (%u VRAM shadow flushes, %u refreshes), %u presents\n",
           k->label, class3d, k->ioctls, k->pushbufs, k->push_words, k->nlog, k->relocs_applied, k->fences,
           k->m2mf_copies, k->maps, k->shadow_flushes, k->shadow_refreshes, k->presents);
    struct nv61_vfy *vf = k->chans[0].vfy;
    CHECK(k->refusals == 0 && k->verified_ranges == vf->stats.ranges && vf->stats.launches > 0,
          "[%s] verifier: %u refusals, %u ranges", k->label, k->refusals, k->verified_ranges);
    printf("PASS [%s] verifier admitted every upstream submission: %u ranges, %u words, %llu methods, %llu binds, "
           "%llu launches checked; 3D model: %u clears, %u triangles, %u pixels, %u texel fetches\n",
           k->label, k->verified_ranges, k->verified_words, (unsigned long long)vf->stats.methods,
           (unsigned long long)vf->stats.binds, (unsigned long long)vf->stats.launches, k->chans[0].gr->clears,
           k->chans[0].gr->triangles, k->chans[0].gr->pixels, k->chans[0].gr->tex_fetches);
    hostile(k, class3d);

    cm_destroy(c);
    CHECK(!k->error[0], "[%s] fixture error at teardown: %s", k->label, k->error);
    CHECK(live_chans(k) == 0, "[%s] %u channels left", k->label, live_chans(k));
    /* libdrm's nouveau_device_del frees its NV_DEVICE object without an
     * NVIF DEL (nouveau.c:512-528); the kernel destroys it with the client
     * when the DRM file closes (nouveau_drm_postclose -> nouveau_cli_fini).
     * On CiukiOS that is the render device's close; here the test closes
     * it: exactly that one object may still be alive. */
    unsigned devices_left = 0;
    for (unsigned i = 0; i < MAX_OBJS; i++)
        if (k->objs[i].live && k->objs[i].kind == OBJ_DEVICE) {
            devices_left++;
            k->objs[i].live = 0;
        }
    CHECK(devices_left == 1, "[%s] %u NV_DEVICE objects at close", k->label, devices_left);
    CHECK(live_objs(k) == 0, "[%s] %u objects left", k->label, live_objs(k));
    CHECK(live_bos(k) == 0, "[%s] %u buffer objects left", k->label, live_bos(k));
    CHECK(k->maps == k->unmaps, "[%s] %u maps, %u unmaps", k->label, k->maps, k->unmaps);
    free(k->framebuffer);
}

/* fx-drmrender: a capability screen (WineD3D's probe through opengl32's
 * cm_device_probe) on a render client: no plane, no lease; every request
 * the winsys and nv30_screen_create make is one a Linux v6.1.100 render
 * node admits. GL strings and limits as the screen reports them. */
static void probe(struct kdev *k, unsigned render_targets) {
    struct cm_display d = display_for(k, 64, 64);
    free(k->framebuffer);
    k->framebuffer = NULL;
    d.framebuffer = NULL;
    d.framebuffer_bytes = 0;
    d.front = 0;
    d.color_pitch = 0;
    d.read_only = 1;
    d.render = 1;
    k->display = &d;
    k->render = 1;
    struct cm_context *c = cm_create(&d, NULL);
    CHECK(c, "[%s] capability screen on a render client refused (%u refused, last %08x; fixture: %s)", k->label,
          k->render_refused, k->last_refused, k->error[0] ? k->error : "no error");
    CHECK(!k->error[0], "[%s] fixture error during the capability screen: %s", k->label, k->error);
    char expect[8];
    snprintf(expect, sizeof(expect), "NV%02X", k->chipset);
    const char *renderer = (const char *)gl.GetString(GL_RENDERER);
    const char *vendor = (const char *)gl.GetString(GL_VENDOR);
    const char *version = (const char *)gl.GetString(GL_VERSION);
    GLint max_texture = 0, draw_buffers = 0;
    gl.GetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture);
    gl.GetIntegerv(GL_MAX_DRAW_BUFFERS, &draw_buffers);
    CHECK(gl.GetError() == GL_NO_ERROR, "[%s] GL error on the capability screen", k->label);
    CHECK(renderer && !strcmp(renderer, expect), "[%s] GL_RENDERER %s", k->label, renderer ? renderer : "(null)");
    CHECK(vendor && !strcmp(vendor, "nouveau"), "[%s] GL_VENDOR %s", k->label, vendor ? vendor : "(null)");
    CHECK(version && version[0] >= '1' && version[1] == '.', "[%s] GL_VERSION %s", k->label,
          version ? version : "(null)");
    CHECK(max_texture == 4096, "[%s] max texture %d", k->label, max_texture);          /* nv30_screen.c:61-62 */
    CHECK(draw_buffers == (GLint)render_targets, "[%s] draw buffers %d", k->label,     /* nv30_screen.c:59-60 */
          draw_buffers);
    CHECK(k->render_refused == 0, "[%s] %u requests refused to the render client", k->label, k->render_refused);
    printf("PASS [%s] capability screen on a render client: %s / %s / GL %s, max texture %d, %d draw buffers; "
           "%u ioctls, every one DRM_RENDER_ALLOW (none refused)\n", k->label, renderer, vendor, version,
           max_texture, draw_buffers, k->ioctls);
    cm_destroy(c);
    CHECK(!k->error[0], "[%s] fixture error at the capability teardown: %s", k->label, k->error);
    CHECK(live_chans(k) == 0, "[%s] %u channels left", k->label, live_chans(k));
    for (unsigned i = 0; i < MAX_OBJS; i++) /* the render file's close (see frame) */
        if (k->objs[i].live && k->objs[i].kind == OBJ_DEVICE)
            k->objs[i].live = 0;
    CHECK(live_objs(k) == 0 && live_bos(k) == 0, "[%s] %u objects, %u buffer objects left", k->label, live_objs(k),
          live_bos(k));
    CHECK(k->maps == k->unmaps, "[%s] %u maps, %u unmaps", k->label, k->maps, k->unmaps);
}

/* fx-gpunv A9: WGL_EXT_swap_control of the frontend (frontend.c swap_wait)
 * on a kernel vblank wait modelled on Linux v6.1.100 drm_wait_vblank_ioctl:
 * RELATIVE adds the current count, a target ahead sleeps until the count
 * reaches it (the model's vblanks pass), the reply is the count. */
static struct {
    uint32_t count;
    unsigned calls, waits, relative, absolute;
    int fail_absolute;
    uint32_t last_target;
} vbl;
/* abi.h ciuki_drm_wait_vblank (four 32-bit words); abi.h itself collides
 * with this unit's host C library headers (cg_drm.h), drm_wire.c passes
 * the real record. */
struct vbl_record { uint32_t type, sequence, tval_sec, tval_usec; };
static int fixture_vblank(void *opaque, struct ciuki_drm_wait_vblank *record) {
    (void)opaque;
    struct vbl_record *w = (struct vbl_record *)(void *)record;
    vbl.calls++;
    uint32_t target = (w->type & 1u) ? vbl.count + w->sequence : w->sequence;
    if (w->type & 1u)
        vbl.relative++;
    else {
        vbl.absolute++;
        vbl.last_target = target;
        if (vbl.fail_absolute) {
            w->sequence = vbl.count;
            return vbl.fail_absolute;
        }
    }
    if ((int32_t)(target - vbl.count) > 0) {
        vbl.waits++;
        vbl.count = target;
    }
    *w = (struct vbl_record){w->type & ~1u, vbl.count, vbl.count / 60u, (vbl.count % 60u) * 16666u};
    return 0;
}

static void swap_control(struct kdev *k) {
    const unsigned W = 32, H = 32;
    struct cm_display d = display_for(k, W, H);
    k->display = &d;
    struct cm_context *c = cm_create(&d, NULL);
    CHECK(c, "[%s] swap control context (fixture: %s)", k->label, k->error[0] ? k->error : "no error");
    /* No kernel wait on this display: the classic loader's answers. */
    CHECK(!cm_swap_control(c) && cm_set_swap_interval(c, 1) == -95 && cm_set_swap_interval(c, -2) == -22 &&
              cm_wait_swap(c) == -95, "[%s] swap control without a kernel wait", k->label);
    cm_destroy(c);
    memset(&vbl, 0, sizeof(vbl));
    vbl.count = 1000;
    d.wait_vblank = fixture_vblank;
    c = cm_create(&d, NULL);
    CHECK(c, "[%s] swap control context with the kernel wait", k->label);
    CHECK(cm_swap_control(c) && vbl.calls == 1 && vbl.relative == 1, "[%s] the RELATIVE 0 query", k->label);
    CHECK(cm_swap_control(c) && vbl.calls == 1, "[%s] the answer is kept", k->label);
    CHECK(!cm_set_swap_interval(c, -1) && cm_set_swap_interval(c, -2) == -22 && vbl.calls == 1,
          "[%s] query and negative interval", k->label);
    unsigned presents = k->presents;
    /* Interval 0: no wait at all. */
    CHECK(!cm_set_swap_interval(c, 0) && vbl.calls == 1, "[%s] interval 0", k->label);
    gl.ClearColor(0, 0, 1, 1); gl.Clear(GL_COLOR_BUFFER_BIT);
    CHECK(!cm_swap(c) && vbl.calls == 1 && k->presents == presents + 1, "[%s] swap at interval 0", k->label);
    /* Interval 1 re-bases on the count; each swap shows one vblank after the last. */
    CHECK(!cm_set_swap_interval(c, 1) && vbl.calls == 2, "[%s] interval 1 re-base", k->label);
    for (unsigned i = 0; i < 3; i++) {
        uint32_t before = vbl.count;
        gl.Clear(GL_COLOR_BUFFER_BIT);
        CHECK(!cm_swap(c) && vbl.last_target == before + 1 && vbl.count == before + 1,
              "[%s] interval 1 swap %u: target %u after %u", k->label, i, vbl.last_target, before);
    }
    /* Interval 2: last target + 2. */
    CHECK(!cm_set_swap_interval(c, 2), "[%s] interval 2", k->label);
    uint32_t last = vbl.count;
    gl.Clear(GL_COLOR_BUFFER_BIT);
    CHECK(!cm_swap(c) && vbl.last_target == last + 2 && vbl.count == last + 2, "[%s] interval 2 swap", k->label);
    /* A late frame (the count passed the target): the next vblank
     * (nouveau_dri2.c max(current, target - 1) + 1); a lower count
     * (another CRTC) re-bases the last target (dri2.c 849-861). */
    vbl.count += 7;
    last = vbl.count;
    gl.Clear(GL_COLOR_BUFFER_BIT);
    CHECK(!cm_swap(c) && vbl.last_target == last + 1, "[%s] late frame target %u", k->label, vbl.last_target);
    vbl.count -= 50;
    last = vbl.count;
    gl.Clear(GL_COLOR_BUFFER_BIT);
    CHECK(!cm_swap(c) && vbl.last_target == last + 2, "[%s] re-based target %u", k->label, vbl.last_target);
    /* The selected-plane present's wait. */
    last = vbl.count;
    CHECK(!cm_wait_swap(c) && vbl.last_target == last + 2, "[%s] cm_wait_swap", k->label);
    /* Another kernel error: the frame still presents, the swap reports it. */
    vbl.fail_absolute = -5;
    presents = k->presents;
    gl.Clear(GL_COLOR_BUFFER_BIT);
    CHECK(cm_swap(c) == -5 && k->presents == presents + 1 && cm_swap_control(c), "[%s] EIO wait", k->label);
    /* The kernel's 3 s bound (-EBUSY): the frame presents, control is withdrawn. */
    vbl.fail_absolute = -16;
    gl.Clear(GL_COLOR_BUFFER_BIT);
    CHECK(!cm_swap(c) && k->presents == presents + 2, "[%s] EBUSY wait presents", k->label);
    unsigned calls = vbl.calls;
    CHECK(!cm_swap_control(c) && cm_set_swap_interval(c, 1) == -95 && cm_wait_swap(c) == -95,
          "[%s] control withdrawn", k->label);
    gl.Clear(GL_COLOR_BUFFER_BIT);
    CHECK(!cm_swap(c) && vbl.calls == calls && k->presents == presents + 3, "[%s] swap without control", k->label);
    struct cm_cost cost;
    cm_get_cost(c, &cost);
    CHECK(!cost.error && gl.GetError() == GL_NO_ERROR, "[%s] context error %d", k->label, cost.error);
    printf("PASS [%s] swap control (frontend.c swap_wait): RELATIVE 0 query, interval 0/1/2, late frame, "
           "re-base, selected-plane wait, EIO reported, EBUSY withdraws; %u kernel waits, %u slept\n", k->label,
           vbl.calls, vbl.waits);
    cm_destroy(c);
    CHECK(!k->error[0], "[%s] fixture error at the swap control teardown: %s", k->label, k->error);
    for (unsigned i = 0; i < MAX_OBJS; i++) /* the file close, as in probe */
        if (k->objs[i].live && k->objs[i].kind == OBJ_DEVICE)
            k->objs[i].live = 0;
    CHECK(live_chans(k) == 0 && live_objs(k) == 0 && live_bos(k) == 0, "[%s] state left after swap control",
          k->label);
    free(k->framebuffer);
}

/* A board the winsys does not route to nv30 (nouveau_drm_winsys.c:88-117):
 * NV25 is not in the 0x30/0x40/0x60 groups, so no screen and nothing left. */
static void refused(void) {
    struct kdev *k = kdev_new("NV25", 0x25, 0x0253, NV_DEVICE_INFO_V0_KELVIN, "NV25", "GeForce4 Ti 4200",
                              sclass_nv34, 512u << 10);
    struct cm_display d = display_for(k, 32, 32);
    k->display = &d;
    struct cm_context *c = cm_create(&d, NULL);
    CHECK(!c, "[NV25] the nv30 family accepted an NV25");
    for (unsigned i = 0; i < MAX_OBJS; i++) /* file close, as above */
        if (k->objs[i].live && k->objs[i].kind == OBJ_DEVICE)
            k->objs[i].live = 0;
    CHECK(live_chans(k) == 0 && live_objs(k) == 0 && live_bos(k) == 0, "[NV25] state left after the refusal");
    CHECK(k->ioctls >= 3, "[NV25] the refusal came from the device's own chipset (%u ioctls)", k->ioctls);
    printf("PASS [NV25] refused by the winsys after %u ioctls, nothing left\n", k->ioctls);
    free(k->framebuffer);
    kdev_free(k);
}

int main(void) {
    cm_platform_initialize();
    load();
    /* NV34: GeForce FX 5200 (10de:0322), RANKINE 0x0697, NV17-class FIFO;
     * instmem nv04 reserves 512 KiB (round 1). */
    struct kdev *nv34 = kdev_new("NV34", 0x34, 0x0322, NV_DEVICE_INFO_V0_RANKINE, "NV34", "GeForce FX 5200",
                                 sclass_nv34, 512u << 10);
    frame(nv34, 0x0697, 0x039e, 0x0389);
    kdev_free(nv34);
    /* PCI bridge IDs must not select the shader class. Mesa asks nouveau
     * for the underlying chipset and chooses 0697 or 0497 accordingly. */
    struct kdev *pcx34 = kdev_new("PCX-NV34", 0x34, 0x00fc, NV_DEVICE_INFO_V0_RANKINE, "NV34", "GeForce PCX 5300",
                                  sclass_nv34, 512u << 10);
    frame(pcx34, 0x0697, 0x039e, 0x0389);
    kdev_free(pcx34);
    struct kdev *pcx35 = kdev_new("PCX-NV35", 0x35, 0x00fb, NV_DEVICE_INFO_V0_RANKINE, "NV35", "GeForce PCX 5900",
                                  sclass_nv35, 512u << 10);
    frame(pcx35, 0x0497, 0x039e, 0x0389);
    kdev_free(pcx35);
    struct kdev *pcx36 = kdev_new("PCX-NV36", 0x36, 0x00fa, NV_DEVICE_INFO_V0_RANKINE, "NV36", "GeForce PCX 5750",
                                  sclass_nv35, 512u << 10);
    frame(pcx36, 0x0497, 0x039e, 0x0389);
    kdev_free(pcx36);
    /* NV40: GeForce 6800 Ultra (10de:0040), CURIE 0x4097; instmem nv40
     * reserves 6.5 MiB on a 6-vertex-unit part (round 1). */
    struct kdev *nv40 = kdev_new("NV40", 0x40, 0x0040, NV_DEVICE_INFO_V0_CURIE, "NV40", "GeForce 6800 Ultra",
                                 sclass_nv40, 6656u << 10);
    frame(nv40, 0x4097, 0x309e, 0x3089);
    kdev_free(nv40);
    /* fx-nv30 round 5 (GeForce 7): G73 GeForce 7600 GT (10de:0391, NV4B,
     * CURIE 0x4097) and G72 GeForce 7300 LE (10de:01d1, NV46, the nv44-class
     * CURIE 0x4497 Mesa picks for it, nv30_screen.c:43-48 and 563-571);
     * instmem nv40 reservations with 6 vertex units (instmem/nv40.c:168-176). */
    struct kdev *nv4b = kdev_new("NV4B", 0x4b, 0x0391, NV_DEVICE_INFO_V0_CURIE, "G73", "GeForce 7600 GT",
                                 sclass_nv40, 5100u << 10);
    frame(nv4b, 0x4097, 0x309e, 0x3089);
    kdev_free(nv4b);
    struct kdev *nv46 = kdev_new("NV46", 0x46, 0x01d1, NV_DEVICE_INFO_V0_CURIE, "G72", "GeForce 7300 LE",
                                 sclass_nv44, 5064u << 10);
    frame(nv46, 0x4497, 0x309e, 0x3089);
    kdev_free(nv46);
    /* fx-nv30 round 6: G70 GeForce 7800 GTX (10de:0091, NV47) and G71
     * GeForce 7900 GT/GTO (10de:0291, NV49), CURIE 0x4097; the AGP NV44A
     * GeForce 6200 (10de:0221, NV4A), the nv44-class CURIE 0x4497
     * (nv30_screen.c:43-48 and 563-571; instmem/nv40.c:168-176). */
    struct kdev *nv47 = kdev_new("NV47", 0x47, 0x0091, NV_DEVICE_INFO_V0_CURIE, "G70", "GeForce 7800 GTX",
                                 sclass_nv40, 5100u << 10);
    frame(nv47, 0x4097, 0x309e, 0x3089);
    kdev_free(nv47);
    struct kdev *nv49 = kdev_new("NV49", 0x49, 0x0291, NV_DEVICE_INFO_V0_CURIE, "G71", "GeForce 7900 GT/GTO",
                                 sclass_nv40, 5100u << 10);
    frame(nv49, 0x4097, 0x309e, 0x3089);
    kdev_free(nv49);
    struct kdev *nv4a = kdev_new("NV4A", 0x4a, 0x0221, NV_DEVICE_INFO_V0_CURIE, "NV44A", "GeForce 6200",
                                 sclass_nv44, 5064u << 10);
    frame(nv4a, 0x4497, 0x309e, 0x3089);
    kdev_free(nv4a);
    refused();
    struct kdev *sc = kdev_new("NV34 swap control", 0x34, 0x0322, NV_DEVICE_INFO_V0_RANKINE, "NV34",
                               "GeForce FX 5200", sclass_nv34, 512u << 10);
    swap_control(sc);
    kdev_free(sc);
    /* fx-drmrender: the capability screens of NV34 (RANKINE, one render
     * target) and NV40 (CURIE, four) on render clients. */
    struct kdev *p34 = kdev_new("NV34 probe", 0x34, 0x0322, NV_DEVICE_INFO_V0_RANKINE, "NV34", "GeForce FX 5200",
                                sclass_nv34, 512u << 10);
    probe(p34, 1);
    kdev_free(p34);
    struct kdev *p40 = kdev_new("NV40 probe", 0x40, 0x0040, NV_DEVICE_INFO_V0_CURIE, "NV40", "GeForce 6800 Ultra",
                                sclass_nv40, 6656u << 10);
    probe(p40, 4);
    kdev_free(p40);
    cm_platform_shutdown();
    printf("gallium nv30: %d checks PASS\n", checks);
    return 0;
}
