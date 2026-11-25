/* SPDX-License-Identifier: MIT
 * fx-r300 round 2: the Mesa 21.3.9 Gallium r300 driver and radeon DRM winsys
 * inside the CiukiOS Gallium module, driven only through the private cm_*
 * boundary with display.driver = CG_FAMILY_R300. The display's ioctl
 * callback is a scripted radeon KMS device: its answers follow Linux
 * v6.1.100 drivers/gpu/drm/radeon for an R300/R4xx board (radeon_kms.c
 * radeon_info_ioctl 238-640, radeon_gem.c GEM_INFO/CREATE/SET_TILING/
 * WAIT_IDLE/BUSY/USERPTR, drm_ioctl.c drm_version/drm_copy_field, KMS driver
 * version 2.50.0 of radeon_drv.c). GEM_MMAP is refused (no CPU mapping
 * service in this round, gpu-platform-complete.md 4.3), so nothing here
 * needs a buffer object's memory. The CS ioctl's chunks are checked for
 * structure (chunk ids, PM4 packet headers per AMD "R5xx Acceleration" v1.5
 * section 5 / Linux r100.c r100_cs_packet_parse, relocation handles alive).
 *
 * What it proves (host): the shared-tree r300 + winsys build creates a
 * screen and an OpenGL context for every admitted family with the family's
 * own name and limits, refuses what it must without aborting, keeps the
 * device's ioctl contract, never leaks a GEM handle or a descriptor, and
 * reports presentation as unsupported. It does not prove rendering. */
#define GL_GLEXT_PROTOTYPES 1
#include "GL/gl.h"
#include "GL/glext.h"
#include "ciuki_gallium.h"
#include "drm.h"
#include "radeon_drm.h"
#undef NDEBUG
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HANDLES 4096

struct fake {
    pthread_mutex_t lock;
    uint32_t pci_id, minor, accel, gb_pipes, z_pipes;
    uint64_t vram, gart;
    unsigned version, info, info_einval, gem_info, gem_create, gem_close, set_tiling, get_tiling, mmap,
        wait_idle, busy, cs, cs_dw, cs_relocs, userptr, other, size_mismatch, bad_close, bad_reloc, bad_packet;
    unsigned live, max_live;
    uint32_t next;
    unsigned char handle[HANDLES];
    uint32_t hyperz_owner;
    /* Optional record of every CS (R300_CS_DUMP): the objects each one
     * references, its relocations, flags and IB, for the kernel-side replay
     * through the real radeon_cs_ioctl/r300_cs_parse (radeon_kms_cp_test.c). */
    FILE *dump;
    uint64_t bo_size[HANDLES];
    uint32_t bo_domain[HANDLES], bo_tiling[HANDLES], bo_pitch[HANDLES];
    unsigned char bo_dumped[HANDLES];
};

static void fake_init(struct fake *f, uint32_t pci_id) {
    memset(f, 0, sizeof(*f));
    pthread_mutex_init(&f->lock, NULL);
    f->pci_id = pci_id;
    f->minor = 50; /* radeon_drv.c KMS_DRIVER_MINOR in v6.1.100 */
    f->accel = 1;
    f->gb_pipes = 2;
    f->z_pipes = 1;
    f->vram = 128u << 20;
    f->gart = 64u << 20; /* fx-r300 decision D6: 64 MiB GART by default */
    f->next = 1;
}

static uint32_t *u32_at(uint64_t p) { return (uint32_t *)(uintptr_t)p; }

/* drm_ioctl.c drm_copy_field: copy at most the caller's length, report the full one. */
static void copy_field(char *to, __kernel_size_t *len, const char *value) {
    size_t n = strlen(value);
    if (*len > n)
        *len = n;
    if (*len && to)
        memcpy(to, value, *len);
    *len = n;
}

/* One PM4 stream: type-0 register writes, type-2 fillers and type-3
 * packets, each header's count covering its payload exactly; a relocation
 * is the type-3 NOP (opcode 0x10) whose payload is the byte offset of the
 * relocation in the reloc chunk (r100.c r100_cs_packet_next_reloc,
 * radeon_drm_cs.c radeon_drm_cs_add_buffer: index * RELOC_DWORDS). */
static int pm4_check(const uint32_t *ib, uint32_t dw, uint32_t nrelocs) {
    uint32_t i = 0;
    while (i < dw) {
        uint32_t h = ib[i], type = h >> 30, count = (h >> 16) & 0x3fff;
        if (type == 2) {
            i++;
            continue;
        }
        if (type == 1)
            return -1;
        if (i + 1 + count + 1 > dw)
            return -1;
        if (type == 3 && ((h >> 8) & 0xff) == 0x10 && count == 0) {
            uint32_t offset = ib[i + 1];
            if (offset % 4 || offset / 4 >= nrelocs)
                return -1;
        }
        i += count + 2;
    }
    return 0;
}

static int cs(struct fake *f, struct drm_radeon_cs *a) {
    if (!a->num_chunks || a->num_chunks > 8)
        return -EINVAL;
    const uint64_t *chunks = (const uint64_t *)(uintptr_t)a->chunks;
    const struct drm_radeon_cs_chunk *ib = NULL, *relocs = NULL;
    for (uint32_t i = 0; i < a->num_chunks; i++) {
        const struct drm_radeon_cs_chunk *c = (const struct drm_radeon_cs_chunk *)(uintptr_t)chunks[i];
        if (c->chunk_id == RADEON_CHUNK_ID_IB)
            ib = c;
        else if (c->chunk_id == RADEON_CHUNK_ID_RELOCS)
            relocs = c;
        else if (c->chunk_id != RADEON_CHUNK_ID_FLAGS)
            return -EINVAL;
    }
    if (!ib || !ib->length_dw || ib->length_dw > 16 * 1024) /* radeon_cs.c: IB chunk bounded by the IB size */
        return -EINVAL;
    uint32_t nrelocs = relocs ? relocs->length_dw / 4 : 0;
    if (relocs) {
        const struct drm_radeon_cs_reloc *r = (const struct drm_radeon_cs_reloc *)(uintptr_t)relocs->chunk_data;
        for (uint32_t i = 0; i < nrelocs; i++)
            if (r[i].handle >= HANDLES || !f->handle[r[i].handle]) {
                f->bad_reloc++;
                return -ENOENT;
            }
    }
    if (pm4_check(u32_at(ib->chunk_data), ib->length_dw, nrelocs)) {
        f->bad_packet++;
        return -EINVAL;
    }
    if (f->dump) {
        const struct drm_radeon_cs_reloc *r =
            relocs ? (const struct drm_radeon_cs_reloc *)(uintptr_t)relocs->chunk_data : NULL;
        uint32_t flags[2] = {0, 0};
        for (uint32_t i = 0; i < a->num_chunks; i++) {
            const struct drm_radeon_cs_chunk *c = (const struct drm_radeon_cs_chunk *)(uintptr_t)chunks[i];
            if (c->chunk_id == RADEON_CHUNK_ID_FLAGS)
                for (uint32_t k = 0; k < c->length_dw && k < 2; k++)
                    flags[k] = u32_at(c->chunk_data)[k];
        }
        for (uint32_t i = 0; i < nrelocs; i++)
            if (!f->bo_dumped[r[i].handle]) {
                f->bo_dumped[r[i].handle] = 1;
                fprintf(f->dump, "bo %u %llu %u %u %u\n", r[i].handle, (unsigned long long)f->bo_size[r[i].handle],
                        f->bo_domain[r[i].handle], f->bo_tiling[r[i].handle], f->bo_pitch[r[i].handle]);
            }
        fprintf(f->dump, "cs %u %u %u %u\n", flags[0], flags[1], ib->length_dw, nrelocs);
        for (uint32_t i = 0; i < nrelocs; i++)
            fprintf(f->dump, "reloc %u %u %u %u\n", r[i].handle, r[i].read_domains, r[i].write_domain, r[i].flags);
        for (uint32_t i = 0; i < ib->length_dw; i++)
            fprintf(f->dump, "%s%08x%s", i % 8 ? " " : "ib ", u32_at(ib->chunk_data)[i], i % 8 == 7 ? "\n" : "");
        fprintf(f->dump, "%send\n", ib->length_dw % 8 ? "\n" : "");
    }
    f->cs++;
    f->cs_dw += ib->length_dw;
    f->cs_relocs += nrelocs;
    return 0;
}

static int info(struct fake *f, struct drm_radeon_info *a) {
    uint32_t *out = u32_at(a->value);
    f->info++;
    switch (a->request) {
    case RADEON_INFO_DEVICE_ID: *out = f->pci_id; return 0;
    case RADEON_INFO_NUM_GB_PIPES: *out = f->gb_pipes; return 0;
    case RADEON_INFO_NUM_Z_PIPES: *out = f->z_pipes; return 0;
    case RADEON_INFO_ACCEL_WORKING:
    case RADEON_INFO_ACCEL_WORKING2: *out = f->accel; return 0;
    case RADEON_INFO_MAX_SE: *out = 1; return 0;           /* pre-Evergreen answer */
    case RADEON_INFO_ACTIVE_CU_COUNT: *out = 1; return 0;  /* pre-R600 answer */
    case RADEON_INFO_FASTFB_WORKING: *out = 0; return 0;
    case RADEON_INFO_MAX_SCLK: *out = 27500 * 10; return 0; /* pm.default_sclk * 10 (kHz) */
    case RADEON_INFO_VCE_FW_VERSION: *out = 0; return 0;
    case RADEON_INFO_RING_WORKING: {
        uint32_t ring = *out;
        if (ring == RADEON_CS_RING_GFX || ring == RADEON_CS_RING_COMPUTE)
            *out = f->accel;
        else if (ring == RADEON_CS_RING_DMA || ring == RADEON_CS_RING_UVD || ring == RADEON_CS_RING_VCE)
            *out = 0;
        else
            return -EINVAL;
        return 0;
    }
    case RADEON_INFO_WANT_HYPERZ:
    case RADEON_INFO_WANT_CMASK:
        if (*out >= 2)
            return -EINVAL;
        f->hyperz_owner = *out; /* one client: radeon_set_filp_rights grants it */
        return 0;
    case RADEON_INFO_GPU_RESET_COUNTER: *out = 0; return 0;
    case RADEON_INFO_VRAM_USAGE:
    case RADEON_INFO_GTT_USAGE:
    case RADEON_INFO_NUM_BYTES_MOVED: *(uint64_t *)out = 0; return 0;
    default:
        /* TILING_CONFIG, NUM_BACKENDS, MAX_PIPES, TIMESTAMP, VA_START,
         * MAX_SH_PER_SE, ...: r6xx+/Cayman+/SI+ only upstream. */
        f->info_einval++;
        return -EINVAL;
    }
}

static int dispatch(struct fake *f, unsigned request, void *arg, size_t size) {
    if (size != _IOC_SIZE(request))
        f->size_mismatch++;
    switch (request) {
    case DRM_IOCTL_VERSION: {
        struct drm_version *v = arg;
        f->version++;
        v->version_major = 2;
        v->version_minor = (int)f->minor;
        v->version_patchlevel = 0;
        copy_field(v->name, &v->name_len, "radeon");
        copy_field(v->date, &v->date_len, "20080528");
        copy_field(v->desc, &v->desc_len, "ATI Radeon");
        return 0;
    }
    case DRM_IOCTL_GEM_CLOSE: {
        struct drm_gem_close *c = arg;
        f->gem_close++;
        if (c->handle >= HANDLES || !f->handle[c->handle]) {
            f->bad_close++;
            return -EINVAL;
        }
        f->handle[c->handle] = 0;
        f->live--;
        return 0;
    }
    case DRM_IOCTL_RADEON_INFO: return info(f, arg);
    case DRM_IOCTL_RADEON_GEM_INFO: {
        struct drm_radeon_gem_info *g = arg;
        f->gem_info++;
        g->gart_size = f->gart;
        g->vram_size = f->vram;
        g->vram_visible = f->vram;
        return 0;
    }
    case DRM_IOCTL_RADEON_GEM_CREATE: {
        struct drm_radeon_gem_create *c = arg;
        f->gem_create++;
        if (!c->size || !(c->initial_domain & (RADEON_GEM_DOMAIN_VRAM | RADEON_GEM_DOMAIN_GTT | RADEON_GEM_DOMAIN_CPU)))
            return -EINVAL;
        if (f->next >= HANDLES)
            return -ENOMEM;
        c->handle = f->next++;
        f->handle[c->handle] = 1;
        f->bo_size[c->handle] = c->size;
        f->bo_domain[c->handle] = c->initial_domain;
        if (++f->live > f->max_live)
            f->max_live = f->live;
        return 0;
    }
    case DRM_IOCTL_RADEON_GEM_SET_TILING:
    case DRM_IOCTL_RADEON_GEM_GET_TILING: {
        struct drm_radeon_gem_set_tiling *t = arg;
        if (request == DRM_IOCTL_RADEON_GEM_SET_TILING) {
            f->set_tiling++;
            if (t->handle < HANDLES && f->handle[t->handle]) {
                f->bo_tiling[t->handle] = t->tiling_flags;
                f->bo_pitch[t->handle] = t->pitch;
            }
        } else {
            f->get_tiling++;
        }
        return t->handle < HANDLES && f->handle[t->handle] ? 0 : -ENOENT;
    }
    case DRM_IOCTL_RADEON_GEM_MMAP: f->mmap++; return -EOPNOTSUPP;
    case DRM_IOCTL_RADEON_GEM_WAIT_IDLE: f->wait_idle++; return 0;
    case DRM_IOCTL_RADEON_GEM_BUSY: {
        struct drm_radeon_gem_busy *b = arg;
        f->busy++;
        b->domain = RADEON_GEM_DOMAIN_VRAM;
        return 0;
    }
    case DRM_IOCTL_RADEON_GEM_USERPTR: {
        /* radeon_gem.c radeon_gem_userptr_ioctl: writable without
         * ANONONLY|REGISTER needs an MMU notifier -> -EACCES */
        struct drm_radeon_gem_userptr *u = arg;
        f->userptr++;
        return u->flags & RADEON_GEM_USERPTR_READONLY ? -EINVAL : -EACCES;
    }
    case DRM_IOCTL_RADEON_CS: return cs(f, arg);
    default: f->other++; return -EINVAL;
    }
}

static int fake_ioctl(void *opaque, unsigned request, void *arg, size_t size) {
    struct fake *f = opaque;
    pthread_mutex_lock(&f->lock);
    int r = dispatch(f, request, arg, size);
    pthread_mutex_unlock(&f->lock);
    return r;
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
TYPE(glGetString); TYPE(glGetIntegerv); TYPE(glGetProgramivARB); TYPE(glGetError); TYPE(glClearColor);
TYPE(glClear); TYPE(glFinish); TYPE(glFlush);

static void *proc(const char *name) {
    void *p = cm_get_proc(name);
    if (!p) {
        fprintf(stderr, "cm_get_proc(%s) failed\n", name);
        abort();
    }
    return p;
}

static struct cm_display display(struct fake *f, int read_only, unsigned char *memory, uint32_t bytes) {
    struct cm_display d;
    memset(&d, 0, sizeof(d));
    d.driver = CG_FAMILY_R300;
    d.width = 64;
    d.height = 32;
    d.color_bits = 32;
    d.depth_bits = 24;
    d.stencil_bits = 8;
    d.double_buffer = 1;
    d.read_only = read_only;
    d.color_pitch = 64 * 4;
    d.framebuffer = memory;
    d.framebuffer_bytes = bytes;
    d.opaque = f;
    d.ioctl = fake_ioctl;
    return d;
}

struct family {
    uint32_t pci_id;
    const char *renderer; /* r300_screen.c chip_families[] */
    int r400;             /* r300_chipset.c caps.is_r400 */
};

/* One board of every Linux family of the frozen list (design section 2);
 * Mesa names some of them differently (RV370 for Linux RV380 X300/X550). */
static const struct family families[] = {
    {0x4E44, "ATI R300", 0},  /* Radeon 9700 Pro, Linux CHIP_R300 */
    {0x4E48, "ATI R350", 0},  /* Radeon 9800 Pro, CHIP_R350 */
    {0x4150, "ATI RV350", 0}, /* Radeon 9600, CHIP_RV350 */
    {0x5B60, "ATI RV370", 0}, /* Radeon X300, Linux CHIP_RV380 */
    {0x3E50, "ATI RV380", 0}, /* Radeon X600, CHIP_RV380 */
    {0x4A49, "ATI R420", 1},  /* Radeon X800 PRO (AGP), CHIP_R420 */
    {0x5548, "ATI R423", 1},  /* Radeon X800 (PCIe), CHIP_R423 */
    {0x5E4B, "ATI RV410", 1}, /* Radeon X700 PRO, CHIP_RV410 */
    {0x554D, "ATI R430", 1},  /* Radeon X800 XL (AGP), Linux CHIP_R420 (decision D1) */
    {0x5D4D, "ATI R480", 1},  /* Radeon X850 XT PE (PCIe), Linux CHIP_R423 (decision D1) */
};

static void family_case(const struct family *fam) {
    struct fake f;
    fake_init(&f, fam->pci_id);
    struct cm_display d = display(&f, 1, NULL, 0);
    struct cm_context *c = cm_create(&d, NULL);
    if (!c) {
        fprintf(stderr, "cm_create failed for %04x: version %u info %u (EINVAL %u) gem_info %u create %u live %u "
                "mmap %u other %u size_mismatch %u\n", fam->pci_id, f.version, f.info, f.info_einval, f.gem_info,
                f.gem_create, f.live, f.mmap, f.other, f.size_mismatch);
        abort();
    }
    glGetString_t *GetString = proc("glGetString");
    glGetIntegerv_t *GetIntegerv = proc("glGetIntegerv");
    glGetProgramivARB_t *GetProgramivARB = proc("glGetProgramivARB");
    glGetError_t *GetError = proc("glGetError");
    const char *renderer = (const char *)GetString(GL_RENDERER);
    const char *vendor = (const char *)GetString(GL_VENDOR);
    const char *version = (const char *)GetString(GL_VERSION);
    GLint max_texture = 0, alu = 0, tex = 0;
    GetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture);
    GetProgramivARB(GL_FRAGMENT_PROGRAM_ARB, GL_MAX_PROGRAM_NATIVE_ALU_INSTRUCTIONS_ARB, &alu);
    GetProgramivARB(GL_FRAGMENT_PROGRAM_ARB, GL_MAX_PROGRAM_NATIVE_TEX_INSTRUCTIONS_ARB, &tex);
    assert(GetError() == GL_NO_ERROR);
    printf("  %04x: %s / %s / GL %s, max texture %d, fragment ALU %d TEX %d; ioctls: version %u info %u "
           "(EINVAL %u) gem_info %u create %u set_tiling %u live %u\n",
           fam->pci_id, renderer, vendor, version, max_texture, alu, tex, f.version, f.info, f.info_einval,
           f.gem_info, f.gem_create, f.set_tiling, f.live);
    assert(!strcmp(renderer, fam->renderer));
    assert(!strcmp(vendor, "X.Org R300 Project"));
    assert(!strncmp(version, "2.1 ", 4));
    assert(max_texture == 2048);                 /* r300_screen.c:200-201, not R5xx */
    assert(alu == (fam->r400 ? 512 : 64));       /* r300_screen.c:259-260, is_r400 */
    assert(tex == (fam->r400 ? 512 : 32));       /* r300_screen.c:261-262 */
    assert(f.version >= 2 && f.gem_info == 1);   /* glue probe + winsys do_winsys_init */
    assert(f.size_mismatch == 0 && f.other == 0);
    assert(f.gem_create >= 1 && f.live >= 1);    /* the drawable's attachments */
    cm_destroy(c);
    assert(f.live == 0 && f.bad_close == 0);     /* every GEM handle closed with the screen */
    pthread_mutex_destroy(&f.lock);
}

static void refused(uint32_t pci_id, uint32_t minor, uint32_t accel, const char *what) {
    struct fake f;
    fake_init(&f, pci_id);
    f.minor = minor;
    f.accel = accel;
    struct cm_display d = display(&f, 1, NULL, 0);
    struct cm_context *c = cm_create(&d, NULL);
    printf("  refused %s (%04x, DRM 2.%u, accel %u): version %u info %u gem_info %u create %u\n", what, pci_id,
           minor, accel, f.version, f.info, f.gem_info, f.gem_create);
    assert(!c);
    assert(f.gem_create == 0 && f.live == 0);
    pthread_mutex_destroy(&f.lock);
}

int main(void) {
    unsigned fds = open_fds();
    printf("families:\n");
    for (unsigned i = 0; i < sizeof(families) / sizeof(families[0]); i++)
        family_case(&families[i]);
    printf("PASS families: screen and context for %zu boards (names, GL 2.1, R3xx/R4xx shader limits)\n",
           sizeof(families) / sizeof(families[0]));

    refused(0x4E44, 11, 1, "DRM 2.11 (radeon_drm_winsys.c needs 2.12)");
    refused(0x4E44, 50, 0, "acceleration withdrawn (ACCEL_WORKING2 0)");
    refused(0x7100, 50, 1, "R520 (R5xx, outside the lane)");
    refused(0x9400, 50, 1, "R600 (winsys DRV_R600; r300_parse_chipset would abort)");
    refused(0x5954, 50, 1, "RS480 IGP (outside the lane)");
    refused(0x5A61, 50, 1, "RC410 IGP (outside the lane)");
    refused(0x1234, 50, 1, "unknown ID");
    {
        struct cm_display d = display(NULL, 1, NULL, 0);
        d.ioctl = NULL;
        assert(!cm_create(&d, NULL));
    }
    printf("PASS refusals: old DRM, acceleration off, R5xx/R6xx/IGP/unknown IDs and a display without a "
           "device are refused before any buffer object, without abort\n");

    /* A visible display: the family's present refuses, the display memory
     * stays untouched and the error reaches the caller. */
    {
        static unsigned char memory[64 * 4 * 32 + 64];
        memset(memory, 0x5a, sizeof(memory));
        struct fake f;
        fake_init(&f, 0x4150);
        f.gb_pipes = 1; /* RV350 (r300_gpu_init: one GB pipe), so the dump matches the kernel's answer */
        const char *dump = getenv("R300_CS_DUMP");
        if (dump) {
            f.dump = fopen(dump, "w");
            assert(f.dump);
            fprintf(f.dump, "# fx-r300 round 2: the command streams Mesa 21.3.9 r300 submits for glClearColor + glClear\n"
                            "# (colour and depth) + glFlush on a 64x32 double-buffered drawable, RV350 0x4150, DRM 2.50,\n"
                            "# recorded by tests/host/gallium_r300_test.c (R300_CS_DUMP). Replayed through the real\n"
                            "# radeon_cs_ioctl/r300_cs_parse by tests/host/radeon_kms_cp_test.c test_replay.\n"
                            "device 0x4150\n");
        }
        struct cm_display d = display(&f, 0, memory, sizeof(memory) - 64);
        struct cm_context *c = cm_create(&d, NULL);
        assert(c);
        glClearColor_t *ClearColor = proc("glClearColor");
        glClear_t *Clear = proc("glClear");
        glFlush_t *Flush = proc("glFlush");
        ClearColor(1.0f, 0.0f, 0.0f, 1.0f);
        Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        Flush();
        int e = cm_swap(c);
        struct cm_cost cost;
        cm_get_cost(c, &cost);
        printf("  present: cm_swap %d, cost.error %d; ioctls: create %u mmap %u cs %u (%u dwords, %u relocs) "
               "wait_idle %u busy %u bad_packet %u bad_reloc %u\n",
               e, cost.error, f.gem_create, f.mmap, f.cs, f.cs_dw, f.cs_relocs, f.wait_idle, f.busy, f.bad_packet,
               f.bad_reloc);
        assert(e == -EOPNOTSUPP && cost.error == -EOPNOTSUPP && cost.submissions == 0);
        for (unsigned i = 0; i < sizeof(memory); i++)
            assert(memory[i] == 0x5a);
        assert(f.bad_packet == 0 && f.bad_reloc == 0 && f.size_mismatch == 0 && f.other == 0);
        cm_destroy(c); /* waits for the winsys CS queue (radeon_drm_cs_destroy -> sync flush) */
        if (f.dump)
            fclose(f.dump);
        assert(f.live == 0 && f.bad_close == 0);
        /* glClear reached the device as one checked submission with relocations
         * (r300_clear: colour/depth clear through the CB/ZB, no CPU map). */
        assert(f.cs >= 1 && f.cs_relocs >= 1 && f.mmap == 0);
        assert(f.bad_packet == 0 && f.bad_reloc == 0);
        pthread_mutex_destroy(&f.lock);
    }
    printf("PASS present: refused with -EOPNOTSUPP (kernel present path not in this round), display memory "
           "untouched, command streams well formed, no handle leaked\n");

    cm_platform_shutdown();
    assert(open_fds() == fds);
    printf("PASS descriptors: no device descriptor or duplicate left open\n");
    return 0;
}
