/* SPDX-License-Identifier: MIT
 * fx-r300 round 2: the Mesa 21.3.9 Gallium r300 driver and radeon DRM winsys
 * inside the CiukiOS Gallium module, driven only through the private cm_*
 * boundary with display.driver = CG_FAMILY_R300. The display's ioctl
 * callback is a scripted radeon KMS device: its answers follow Linux
 * v6.1.100 drivers/gpu/drm/radeon for an R300/R4xx board (radeon_kms.c
 * radeon_info_ioctl 238-640, radeon_gem.c GEM_INFO/CREATE/SET_TILING/
 * WAIT_IDLE/BUSY/USERPTR, drm_ioctl.c drm_version/drm_copy_field, KMS driver
 * version 2.50.0 of radeon_drv.c). The CS ioctl's chunks are checked for
 * structure (chunk ids, PM4 packet headers per AMD "R5xx Acceleration" v1.5
 * section 5 / Linux r100.c r100_cs_packet_parse, relocation handles alive).
 *
 * Round 3: CPU mappings of buffer objects. GEM_MMAP answers the object's
 * fake offset as Linux radeon_gem_mmap_ioctl -> radeon_mode_dumb_mmap ->
 * radeon_bo_mmap_offset (drm_vma_node_offset_addr: the node's first page,
 * assigned when the object is created, in the ILP32 kernel's offset space
 * that starts at DRM_FILE_PAGE_OFFSET_START, include/drm/drm_vma_manager.h
 * 39-41), -ENOENT for an unknown handle. The mapping itself is fx-gpuplat's
 * private CG_DRM_IOCTL_MAP/UNMAP (sdk/gallium/cg_drm.h), which the winsys
 * reaches through os_mmap/os_munmap (radeon_drm_bo.c:473, 373, 605) bound to
 * the personality by drm_platform.h: as drm_gem_mmap (drm_gem.c:1078-1120)
 * the offset must be exactly a node's first page and the length must fit
 * the node (-EINVAL otherwise); the memory is the object's own, persistent
 * across maps, never executable (gpu-platform-complete.md 4.3).
 *
 * What it proves (host): the shared-tree r300 + winsys build creates a
 * screen and an OpenGL context for every admitted family with the family's
 * own name and limits, refuses what it must without aborting, keeps the
 * device's ioctl contract, maps buffer objects only through the
 * personality, never leaks a GEM handle, a mapping or a descriptor,
 * presents a frame as one blit stream into a linear GTT object followed by
 * one CG_DRM_IOCTL_PRESENT (round 4; kernel refusals reach the caller),
 * reaches the r300 family through the module's device seam
 * (sdk/mesa/device.c, drm_wire.c), and records the command streams of
 * glClear, of a first triangle and of the triangle presented for the
 * kernel-side replay. It does not prove rendering (the kernel replay's
 * model does).
 *
 * Round 7 (D18 replaced: PRESENT by the GPU blit as Mesa r300 does it):
 * the fake also owns a scanout object known by a GEM flink name (the
 * owner's, ciuki_drm_info.front/color_pitch) and answers DRM_IOCTL_GEM_OPEN
 * as drm_gem_open_ioctl (drm_gem.c 857-889: a new handle per open, the
 * object's size, -ENOENT for an unknown name) and DRM_IOCTL_RADEON_GEM_OP
 * as radeon_gem_op_ioctl (radeon_gem.c 782-821: the initial domain); a
 * display that names the object presents by one blit stream that writes it
 * and no CG_DRM_IOCTL_PRESENT, and every refusal falls back to the CPU path
 * above.
 *
 * fx-drmrender: a capability (read_only) display is a render client
 * (Linux v6.1.100 render nodes): its requests pass drm_ioctl_permit's
 * render rule first (tests/host/drm_render_allow.h, generated from
 * drm_ioctl.c drm_ioctls[] and radeon_drv.c radeon_ioctls_kms[]), so a
 * request a render-node file may not issue is refused -EACCES and counted
 * instead of answered. */
#define GL_GLEXT_PROTOTYPES 1
#include "GL/gl.h"
#include "GL/glext.h"
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include "drm.h"
#include "radeon_drm.h"
#include "drm_render_allow.h"
#undef NDEBUG
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define HANDLES 4096

struct fake {
    pthread_mutex_t lock;
    uint32_t pci_id, minor, accel, gb_pipes, z_pipes;
    uint64_t vram, gart;
    unsigned version, info, info_einval, gem_info, gem_create, gem_close, set_tiling, get_tiling, mmap,
        wait_idle, busy, cs, cs_dw, cs_relocs, userptr, other, size_mismatch, bad_close, bad_reloc, bad_packet;
    int busy_forever;   /* round 5: GEM_BUSY always answers -EBUSY */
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
    /* Round 3: mmap offsets (bytes; the node's first page << 12), the
     * objects' memory (allocated at the first map, kept until the handle is
     * closed and the last mapping is gone) and, for the dump, the contents
     * at the last record. */
    uint64_t bo_offset[HANDLES], next_page;
    unsigned char *bo_mem[HANDLES], *bo_snap[HANDLES];
    unsigned bo_maps[HANDLES];
    unsigned char bo_closed[HANDLES];
    unsigned maps, unmaps, bad_map, bad_unmap, mem_live;
    /* What the command streams contained (pm4_check). */
    unsigned draw_immd, draw_vbuf, draw_indx, load_vbpntr;
    uint32_t colorpitch0, colorpitch_writes;
    unsigned r400_code_bank, r400_code_ext; /* round 6: R400_US_CODE_BANK/EXT writes (Mesa r300_reg.h 2160-2164) */
    /* Round 4: the dump keeps only the first dump_cs_limit streams (0: all)
     * and stops after the first present record; CG_DRM_IOCTL_PRESENT as
     * the radeon_kms glue checks it (handle, linear object, cpp, bounds),
     * answering present_answer when the request is valid. bo_written: a
     * submitted stream relocated the object with a write domain. */
    unsigned dump_cs_limit, dump_cs, dump_stopped;
    unsigned char bo_written[HANDLES];
    int present_answer;
    unsigned presents, bad_present, present_unwritten;
    struct cg_drm_present last_present;
    /* Round 7: the owner's scanout object (front_name 0: none), the
     * handles GEM_OPEN gave for it (bo_opened; written as "open" records,
     * and the dump stops after the first stream that writes one), the
     * GEM_OPEN and GEM_OP counts. */
    uint32_t front_name, front_pitch, front_height;
    unsigned gem_open, open_refused, gem_op;
    unsigned char bo_opened[HANDLES];
    uint32_t scanout_handle, scanout_read, scanout_write;
    /* fx-drmrender: a render client's file (the capability display);
     * refused counts what drm_ioctl_permit refused it, last_refused the
     * latest such request. */
    int render;
    unsigned refused, last_refused;
};

/* include/drm/drm_vma_manager.h:40 (BITS_PER_LONG 32, the i686 kernel). */
#define FILE_PAGE_OFFSET_START ((0xFFFFFFFul >> 12) + 1)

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
    f->next_page = FILE_PAGE_OFFSET_START;
}

static void bo_free(struct fake *f, uint32_t h) {
    if (f->bo_mem[h])
        f->mem_live--;
    free(f->bo_mem[h]);
    free(f->bo_snap[h]);
    f->bo_mem[h] = f->bo_snap[h] = NULL;
}

/* Everything a fake still holds; the device must have released it all. */
static void fake_fini(struct fake *f) {
    for (uint32_t h = 0; h < HANDLES; h++)
        bo_free(f, h);
    pthread_mutex_destroy(&f->lock);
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
static int pm4_check(struct fake *f, const uint32_t *ib, uint32_t dw, uint32_t nrelocs) {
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
        if (type == 3) { /* r300_reg.h R300_PACKET3_3D_* opcodes */
            uint32_t op = (h >> 8) & 0xff;
            f->draw_immd += op == 0x35;
            f->load_vbpntr += op == 0x2f;
            f->draw_vbuf += op == 0x34;
            f->draw_indx += op == 0x36;
        }
        if (type == 0) { /* RB3D_COLORPITCH0 (0x4E38), one register or consecutive ones */
            uint32_t reg = (h & 0x1fff) << 2, one = (h >> 15) & 1;
            for (uint32_t k = 0; k <= count; k++)
                if ((one ? reg : reg + 4 * k) == 0x4E38) {
                    f->colorpitch0 = ib[i + 1 + k];
                    f->colorpitch_writes++;
                } else if ((one ? reg : reg + 4 * k) == 0x46B8) {
                    f->r400_code_bank++;
                } else if ((one ? reg : reg + 4 * k) == 0x46BC) {
                    f->r400_code_ext++;
                }
        }
        i += count + 2;
    }
    return 0;
}

/* Round 3 fixture records: every dword of a relocated object that the CPU
 * changed through a mapping since the object's last record, in runs of at
 * most 8, as "data <handle> <byte offset> <dwords>". */
static void dump_data(struct fake *f, uint32_t h) {
    if (!f->bo_mem[h])
        return;
    const uint32_t *now = (const uint32_t *)f->bo_mem[h], *was = (const uint32_t *)f->bo_snap[h];
    size_t n = (size_t)(f->bo_size[h] / 4);
    for (size_t i = 0; i < n;) {
        if (now[i] == was[i]) {
            i++;
            continue;
        }
        size_t j = i;
        while (j < n && j - i < 8 && now[j] != was[j])
            j++;
        fprintf(f->dump, "data %u %zu", h, i * 4);
        for (size_t k = i; k < j; k++)
            fprintf(f->dump, " %08x", now[k]);
        fprintf(f->dump, "\n");
        i = j;
    }
    memcpy(f->bo_snap[h], f->bo_mem[h], (size_t)f->bo_size[h]);
}

/* cg_drm.h CG_DRM_IOCTL_MAP: drm_gem_mmap's exact lookup of the node at
 * the offset (drm_vma_offset_exact_lookup_locked), the length within the
 * node, read/write only. */
static int map(struct fake *f, struct cg_drm_map *m) {
    f->maps++;
    uint32_t h = 0;
    for (uint32_t i = 1; i < f->next && !h; i++)
        if (f->handle[i] && f->bo_offset[i] == m->offset)
            h = i;
    uint64_t node = h ? (f->bo_size[h] + 4095) / 4096 : 0;
    if (!h || m->offset % 4096 || !m->bytes || (m->bytes + 4095) / 4096 > node ||
        (m->prot & ~(uint32_t)(PROT_READ | PROT_WRITE))) {
        f->bad_map++;
        return -EINVAL;
    }
    if (!f->bo_mem[h]) {
        f->bo_mem[h] = calloc(1, (size_t)node * 4096);
        f->bo_snap[h] = calloc(1, (size_t)node * 4096);
        if (!f->bo_mem[h] || !f->bo_snap[h]) {
            free(f->bo_mem[h]);
            free(f->bo_snap[h]);
            f->bo_mem[h] = f->bo_snap[h] = NULL;
            return -ENOMEM;
        }
        f->mem_live++;
    }
    f->bo_maps[h]++;
    m->address = (uint64_t)(uintptr_t)f->bo_mem[h];
    return 0;
}

static int unmap(struct fake *f, const struct cg_drm_unmap *u) {
    f->unmaps++;
    for (uint32_t h = 1; h < f->next; h++)
        if (f->bo_mem[h] && (uint64_t)(uintptr_t)f->bo_mem[h] == u->address && f->bo_maps[h] && u->bytes &&
            (u->bytes + 4095) / 4096 <= (f->bo_size[h] + 4095) / 4096) {
            if (!--f->bo_maps[h] && f->bo_closed[h])
                bo_free(f, h); /* the mapping held the closed object's pages */
            return 0;
        }
    f->bad_unmap++;
    return -EINVAL;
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
    if (pm4_check(f, u32_at(ib->chunk_data), ib->length_dw, nrelocs)) {
        f->bad_packet++;
        return -EINVAL;
    }
    if (relocs) {
        const struct drm_radeon_cs_reloc *r = (const struct drm_radeon_cs_reloc *)(uintptr_t)relocs->chunk_data;
        for (uint32_t i = 0; i < nrelocs; i++)
            if (r[i].write_domain)
                f->bo_written[r[i].handle] = 1;
    }
    if (f->dump && !f->dump_stopped && (!f->dump_cs_limit || f->dump_cs < f->dump_cs_limit)) {
        f->dump_cs++;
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
                if (f->bo_opened[r[i].handle]) /* round 7: the owner's scanout object, by name */
                    fprintf(f->dump, "open %u %llu\n", r[i].handle, (unsigned long long)f->bo_size[r[i].handle]);
                else
                    fprintf(f->dump, "bo %u %llu %u %u %u\n", r[i].handle,
                            (unsigned long long)f->bo_size[r[i].handle], f->bo_domain[r[i].handle],
                            f->bo_tiling[r[i].handle], f->bo_pitch[r[i].handle]);
            }
        for (uint32_t i = 0; i < nrelocs; i++)
            dump_data(f, r[i].handle);
        fprintf(f->dump, "cs %u %u %u %u\n", flags[0], flags[1], ib->length_dw, nrelocs);
        for (uint32_t i = 0; i < nrelocs; i++)
            fprintf(f->dump, "reloc %u %u %u %u\n", r[i].handle, r[i].read_domains, r[i].write_domain, r[i].flags);
        for (uint32_t i = 0; i < ib->length_dw; i++)
            fprintf(f->dump, "%s%08x%s", i % 8 ? " " : "ib ", u32_at(ib->chunk_data)[i], i % 8 == 7 ? "\n" : "");
        fprintf(f->dump, "%send\n", ib->length_dw % 8 ? "\n" : "");
        /* Round 7: the stream that writes the scanout object is the GPU
         * present; it ends the file as the present record does. */
        for (uint32_t i = 0; i < nrelocs; i++)
            if (f->bo_opened[r[i].handle] && r[i].write_domain)
                f->dump_stopped = 1;
    }
    if (relocs) {
        const struct drm_radeon_cs_reloc *r = (const struct drm_radeon_cs_reloc *)(uintptr_t)relocs->chunk_data;
        for (uint32_t i = 0; i < nrelocs; i++)
            if (f->bo_opened[r[i].handle]) {
                f->scanout_handle = r[i].handle;
                f->scanout_read = r[i].read_domains;
                f->scanout_write = r[i].write_domain;
            }
    }
    f->cs++;
    f->cs_dw += ib->length_dw;
    f->cs_relocs += nrelocs;
    return 0;
}

/* cg_drm.h CG_DRM_IOCTL_PRESENT as the kernel's radeon glue checks it
 * (fx-r300 round 4): a live handle of the caller, a linear object (no
 * RADEON_TILING_MACRO/MICRO/MICRO_SQUARE), XRGB8888 or RGB565, 1..4096
 * pixels per side, pitch >= width * cpp, the rows inside the object.
 * The display owner's copy is the kernel's; the fake records the request
 * (and, dumping, the replay line "present <handle> <offset> <pitch>
 * <width> <height> <cpp>", after which the dump stops). */
static int present(struct fake *f, const struct cg_drm_present *p) {
    f->presents++;
    uint32_t h = p->handle;
    if (h >= HANDLES || !f->handle[h]) {
        f->bad_present++;
        return -ENOENT;
    }
    uint64_t last = (uint64_t)p->offset + (uint64_t)p->pitch * (p->height ? p->height - 1 : 0) +
                    (uint64_t)p->width * p->cpp;
    if ((f->bo_tiling[h] & (RADEON_TILING_MACRO | RADEON_TILING_MICRO | RADEON_TILING_MICRO_SQUARE)) ||
        (p->cpp != 4 && p->cpp != 2) || !p->width || !p->height || p->width > 4096 || p->height > 4096 ||
        p->pitch < p->width * p->cpp || last > f->bo_size[h]) {
        f->bad_present++;
        return -EINVAL;
    }
    if (!f->bo_written[h])
        f->present_unwritten++; /* the blit did not reach the kernel before the present */
    f->last_present = *p;
    if (f->dump && !f->dump_stopped && (!f->dump_cs_limit || f->dump_cs < f->dump_cs_limit)) {
        fprintf(f->dump, "present %u %u %u %u %u %u\n", h, p->offset, p->pitch, p->width, p->height, p->cpp);
        f->dump_stopped = 1;
    }
    return f->present_answer;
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
        if (f->bo_maps[c->handle])
            f->bo_closed[c->handle] = 1; /* Linux: the mapping keeps the object until munmap */
        else
            bo_free(f, c->handle);
        return 0;
    }
    case DRM_IOCTL_GEM_OPEN: {
        /* drm_gem_open_ioctl (drm_gem.c 857-889): the global name's object,
         * a new handle in this file each time, its size; -ENOENT else. The
         * object is the owner's pinned VRAM scanout (round 7). */
        struct drm_gem_open *o = arg;
        f->gem_open++;
        if (!f->front_name || o->name != f->front_name) {
            f->open_refused++;
            return -ENOENT;
        }
        if (f->next >= HANDLES)
            return -ENOMEM;
        uint32_t h = f->next++;
        f->handle[h] = 1;
        f->bo_opened[h] = 1;
        f->bo_size[h] = ((uint64_t)f->front_pitch * f->front_height + 4095) & ~(uint64_t)4095;
        f->bo_domain[h] = RADEON_GEM_DOMAIN_VRAM;
        f->bo_offset[h] = f->next_page * 4096;
        f->next_page += f->bo_size[h] / 4096;
        if (++f->live > f->max_live)
            f->max_live = f->live;
        o->handle = h;
        o->size = f->bo_size[h];
        return 0;
    }
    case DRM_IOCTL_RADEON_GEM_OP: {
        /* radeon_gem_op_ioctl (radeon_gem.c 782-821). */
        struct drm_radeon_gem_op *o = arg;
        f->gem_op++;
        if (o->handle >= HANDLES || !f->handle[o->handle])
            return -ENOENT;
        if (o->op == RADEON_GEM_OP_GET_INITIAL_DOMAIN)
            o->value = f->bo_domain[o->handle];
        else if (o->op == RADEON_GEM_OP_SET_INITIAL_DOMAIN)
            f->bo_domain[o->handle] = (uint32_t)o->value &
                (RADEON_GEM_DOMAIN_VRAM | RADEON_GEM_DOMAIN_GTT | RADEON_GEM_DOMAIN_CPU);
        else
            return -EINVAL;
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
        /* ttm_bo_init_reserved -> drm_vma_offset_add: the node is the
         * object's page count, from the start of the offset space up. */
        f->bo_offset[c->handle] = f->next_page * 4096;
        f->next_page += (c->size + 4095) / 4096;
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
    case DRM_IOCTL_RADEON_GEM_MMAP: {
        /* radeon_gem_mmap_ioctl -> radeon_mode_dumb_mmap (radeon_gem.c:483-510) */
        struct drm_radeon_gem_mmap *m = arg;
        f->mmap++;
        if (m->handle >= HANDLES || !f->handle[m->handle])
            return -ENOENT;
        m->addr_ptr = f->bo_offset[m->handle];
        return 0;
    }
    case CG_DRM_IOCTL_MAP: return map(f, arg);
    case CG_DRM_IOCTL_UNMAP: return unmap(f, arg);
    case CG_DRM_IOCTL_PRESENT: return present(f, arg);
    case DRM_IOCTL_RADEON_GEM_WAIT_IDLE: f->wait_idle++; return 0;
    case DRM_IOCTL_RADEON_GEM_BUSY: {
        struct drm_radeon_gem_busy *b = arg;
        f->busy++;
        b->domain = RADEON_GEM_DOMAIN_VRAM;
        /* Round 5: an object that stays busy (radeon_gem_busy_ioctl answers
         * -EBUSY while a fence is pending, radeon_gem.c:525-540). */
        return f->busy_forever ? -EBUSY : 0;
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
    int r = f->render ? dra_render_permit(&dra_radeon_table, request) : 0;   /* fx-drmrender */
    if (r) {
        f->refused++;
        f->last_refused = request;
        pthread_mutex_unlock(&f->lock);
        return r;
    }
    r = dispatch(f, request, arg, size);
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
TYPE(glClear); TYPE(glFinish); TYPE(glFlush); TYPE(glViewport); TYPE(glShadeModel); TYPE(glBegin); TYPE(glEnd);
TYPE(glColor3f); TYPE(glVertex2f);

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
    d.render = read_only ? 1u : 0u;   /* fx-drmrender: a capability display is a render client */
    if (f)
        f->render = read_only;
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
    {0x554D, "ATI R430", 1},  /* Radeon X800 XL, Linux CHIP_R423 (decision D1; drm_pciids.h 112) */
    {0x5D4D, "ATI R480", 1},  /* Radeon X850 XT PE (PCIe), Linux CHIP_R423 (decision D1) */
};

static void family_case(const struct family *fam) {
    struct fake f;
    fake_init(&f, fam->pci_id);
    struct cm_display d = display(&f, 1, NULL, 0);
    struct cm_context *c = cm_create(&d, NULL);
    if (!c) {
        fprintf(stderr, "cm_create failed for %04x: version %u info %u (EINVAL %u) gem_info %u create %u live %u "
                "mmap %u other %u size_mismatch %u render-refused %u (last %#x)\n", fam->pci_id, f.version, f.info,
                f.info_einval, f.gem_info, f.gem_create, f.live, f.mmap, f.other, f.size_mismatch, f.refused,
                f.last_refused);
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
    assert(d.render && f.render && f.refused == 0); /* fx-drmrender: every request DRM_RENDER_ALLOW */
    cm_destroy(c);
    assert(f.live == 0 && f.bad_close == 0);     /* every GEM handle closed with the screen */
    fake_fini(&f);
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
    assert(f.refused == 0);   /* fx-drmrender: refused by the family's own checks, not the render permission */
    fake_fini(&f);
}

/* The first triangle (fx-r300 round 3): glClear to black, then one flat red
 * triangle with clip-space vertices (-0.5,-0.5), (0.5,-0.5), (0,0.5) on the
 * 64x32 drawable of the RV350 board, linear colour surface
 * (RADEON_DEBUG=notiling, r300_debug.c:47, read by r300_init_debug when the
 * screen is created; r300_setup_tiling still micro-tiles the depth buffer,
 * r300_texture_desc.c:494-497). Two recordings:
 *  - default draw path: three vertices are few enough for
 *    r300_draw_arrays_immediate (r300_render.c:316-330, 336-401), which
 *    copies them out of the mapped vertex buffer into a 3D_DRAW_IMMD_2
 *    packet: tests/host/radeon_kms_r300_triangle.cs (R300_TRIANGLE_DUMP);
 *  - RADEON_DEBUG=notiling,noimmd (r300_debug.c:48): the vertex buffer
 *    object itself is relocated by 3D_LOAD_VBPNTR and drawn with
 *    3D_DRAW_VBUF_2 (r300_draw_arrays, r300_emit_vertex_arrays), so its
 *    CPU-written contents are recorded as data lines:
 *    tests/host/radeon_kms_r300_triangle_vbuf.cs (R300_TRIANGLE_VBUF_DUMP).
 * The kernel half replays them through the real radeon_cs_ioctl/
 * r300_cs_parse onto its CP and 3D model. */
/* Round 6 (directive item 3, R4xx): the board a scene is recorded on and
 * what the kernel answers for it (RADEON_INFO_NUM_GB_PIPES): RV350 0x4150
 * one GB pipe (r300_gpu_init); R420 0x4A49 (Radeon X800 PRO, AGP) the
 * pipes r420_pipes_init reads from R400_GB_PIPE_SELECT (r420.c 103-111),
 * which the kernel model reports as four. */
struct chip {
    uint32_t id;
    unsigned gb_pipes;
    const char *name, *round;
    int r400;
};
static const struct chip rv350 = {0x4150, 1, "RV350", NULL, 0};
static const struct chip r420 = {0x4A49, 4, "R420", "6", 1};

/* Round 7: the scanout object the GPU present variant's display names (the
 * kernel's ciuki_drm_info.front and color_pitch for a whole-mode client). */
#define SCANOUT_NAME 7u
#define SCANOUT_PITCH 256u

static void triangle_on(const struct chip *chip, const char *debug, const char *dump_env, const char *path_text,
                        int vbuf, int show, int gpu) {
    static unsigned char memory[64 * 4 * 32 + 64];
    struct fake f;
    fake_init(&f, chip->id);
    f.gb_pipes = chip->gb_pipes;
    const char *dump = getenv(dump_env);
    if (gpu) {
        f.front_name = SCANOUT_NAME;
        f.front_pitch = SCANOUT_PITCH;
        f.front_height = 32;
    }
    if (dump && gpu) {
        f.dump = fopen(dump, "w");
        assert(f.dump);
        fprintf(f.dump,
                "# fx-r300 round 7: the command streams Mesa 21.3.9 r300 submits for a first triangle on a 64x32\n"
                "# double-buffered drawable, %s 0x%04x, DRM 2.50, RADEON_DEBUG=%s (linear colour buffer;\n"
                "# Mesa micro-tiles the depth buffer regardless), %s.\n"
                "# glViewport(0,0,64,32), glClearColor(0,0,0,1), glClear(GL_COLOR_BUFFER_BIT), glShadeModel(GL_FLAT),\n"
                "# glColor3f(1,0,0), glBegin(GL_TRIANGLES) (-0.5,-0.5) (0.5,-0.5) (0,0.5) glEnd, glFlush,\n"
                "# then SwapBuffers (cm_swap -> the family's present, sdk/gallium/r300.c) on a display whose kernel\n"
                "# layout names the owner's scanout object (ciuki_drm_info.front = GEM flink name %u,\n"
                "# color_pitch = %u): the GPU present of round 7, no CG_DRM_IOCTL_PRESENT.\n"
                "# Recorded by tests/host/gallium_r300_test.c (%s) and compared byte for byte by\n"
                "# tests/host/test_gallium_r300.py; replayed by the kernel half (tests/host/radeon_kms_cp_test.c).\n"
                "# Records: device <pci id>; bo <handle> <bytes> <domain> <tiling flags> <pitch> (first relocation);\n"
                "# open <handle> <bytes>: the client's <handle> came from DRM_IOCTL_GEM_OPEN of the display's front\n"
                "# name (the owner's scanout object, pinned VRAM, linear, <bytes> = its GEM size), written before\n"
                "# the first cs that relocates it, with no bo record;\n"
                "# data <handle> <byte offset> <up to 8 hex dwords>: dwords of a relocated object the CPU changed\n"
                "# through its mapping (GEM_MMAP + CG_DRM_IOCTL_MAP) since the object's previous record, written\n"
                "# before the cs that relocates it (objects start zeroed); cs <flags0> <flags1> <ib dwords>\n"
                "# <relocs>; reloc <handle> <read domains> <write domain> <flags>; ib <8 hex dwords>; end.\n"
                "# The last cs is the present: the back buffer drawn as a textured point sprite into the scanout\n"
                "# object (its reloc has a write domain); the file ends after it.\n"
                "device 0x%04x\n",
                chip->name, chip->id, debug, path_text, SCANOUT_NAME, SCANOUT_PITCH, dump_env, chip->id);
    } else if (dump) {
        f.dump = fopen(dump, "w");
        assert(f.dump);
        fprintf(f.dump,
                "# fx-r300 round %s: the command streams Mesa 21.3.9 r300 submits for a first triangle on a 64x32\n"
                "# double-buffered drawable, %s 0x%04x, DRM 2.50, RADEON_DEBUG=%s (linear colour buffer;\n"
                "# Mesa micro-tiles the depth buffer regardless), %s.\n"
                "# glViewport(0,0,64,32), glClearColor(0,0,0,1), glClear(GL_COLOR_BUFFER_BIT), glShadeModel(GL_FLAT),\n"
                "# glColor3f(1,0,0), glBegin(GL_TRIANGLES) (-0.5,-0.5) (0.5,-0.5) (0,0.5) glEnd, glFlush%s.\n"
                "# Recorded by tests/host/gallium_r300_test.c (%s) and compared byte for byte by\n"
                "# tests/host/test_gallium_r300.py; replayed by the kernel half (tests/host/radeon_kms_cp_test.c).\n"
                "# Records: device <pci id>; bo <handle> <bytes> <domain> <tiling flags> <pitch> (first relocation);\n"
                "# data <handle> <byte offset> <up to 8 hex dwords>: dwords of a relocated object the CPU changed\n"
                "# through its mapping (GEM_MMAP + CG_DRM_IOCTL_MAP) since the object's previous record, written\n"
                "# before the cs that relocates it (objects start zeroed); cs <flags0> <flags1> <ib dwords>\n"
                "# <relocs>; reloc <handle> <read domains> <write domain> <flags>; ib <8 hex dwords>; end.\n"
                "%s"
                "device 0x%04x\n",
                chip->round ? chip->round : show ? "4" : "3", chip->name, chip->id, debug, path_text,
                show ? ",\n# then SwapBuffers (cm_swap -> the family's present, sdk/gallium/r300.c)" : "", dump_env,
                show ? "# present <handle> <offset> <pitch> <width> <height> <cpp>: the CG_DRM_IOCTL_PRESENT the family\n"
                       "# sent after its blit stream (the back buffer drawn as a textured point sprite into the linear\n"
                       "# GTT object <handle>, source writers awaited by kernel): rows of <width> pixels of <cpp>\n"
                       "# bytes, <pitch> bytes apart from byte <offset>, row 0 at the top; the record ends the file.\n"
                     : "",
                chip->id);
    }
    const char *saved = getenv("RADEON_DEBUG");
    char *restore = saved ? strdup(saved) : NULL;
    assert(!saved || restore);
    setenv("RADEON_DEBUG", debug, 1);
    struct cm_display d = display(&f, 0, memory, sizeof(memory) - 64);
    if (gpu) {
        /* As sdk/mesa/device.c bo_device_open builds it: no process display
         * memory, front/color_pitch the kernel's scanout name and pitch. */
        d.framebuffer = NULL;
        d.framebuffer_bytes = 0;
        d.front = SCANOUT_NAME;
        d.color_pitch = SCANOUT_PITCH;
    }
    struct cm_context *c = cm_create(&d, NULL);
    if (restore)
        setenv("RADEON_DEBUG", restore, 1);
    else
        unsetenv("RADEON_DEBUG");
    free(restore);
    assert(c);
    glViewport_t *Viewport = proc("glViewport");
    glClearColor_t *ClearColor = proc("glClearColor");
    glClear_t *Clear = proc("glClear");
    glShadeModel_t *ShadeModel = proc("glShadeModel");
    glColor3f_t *Color3f = proc("glColor3f");
    glBegin_t *Begin = proc("glBegin");
    glVertex2f_t *Vertex2f = proc("glVertex2f");
    glEnd_t *End = proc("glEnd");
    glFlush_t *Flush = proc("glFlush");
    glGetError_t *GetError = proc("glGetError");
    Viewport(0, 0, 64, 32);
    ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    Clear(GL_COLOR_BUFFER_BIT);
    ShadeModel(GL_FLAT);
    Color3f(1.0f, 0.0f, 0.0f);
    Begin(GL_TRIANGLES);
    Vertex2f(-0.5f, -0.5f);
    Vertex2f(0.5f, -0.5f);
    Vertex2f(0.0f, 0.5f);
    End();
    Flush();
    assert(GetError() == GL_NO_ERROR);
    if (show) {
        int e = cm_swap(c);
        struct cm_cost cost;
        cm_get_cost(c, &cost);
        assert(e == 0 && cost.error == 0 && cost.submissions == 1);
        if (gpu) {
            /* Round 7: one GEM_OPEN of the name, the blit stream writes the
             * scanout object, no PRESENT request. */
            uint32_t h = f.scanout_handle;
            assert(f.presents == 0 && f.gem_open == 1 && f.open_refused == 0 && h && f.bo_opened[h]);
            assert(f.bo_written[h] && (f.scanout_write & RADEON_GEM_DOMAIN_VRAM));
        } else {
            assert(f.presents == 1 && f.bad_present == 0 && f.present_unwritten == 0);
            uint32_t h = f.last_present.handle;
            assert(f.bo_domain[h] == RADEON_GEM_DOMAIN_GTT && f.bo_tiling[h] == 0 && f.bo_written[h]);
            assert(f.last_present.width == 64 && f.last_present.height == 32 && f.last_present.cpp == 4 &&
                   f.last_present.offset == 0 && f.last_present.pitch >= 64 * 4);
        }
        assert(!f.dump || f.dump_stopped);
    }
    cm_destroy(c); /* waits for the winsys CS queue */
    if (f.dump)
        fclose(f.dump);
    printf("  triangle (%s, %s 0x%04x%s): cs %u (%u dwords, %u relocs), gem_mmap %u, maps %u unmaps %u, draws: IMMD_2 %u, "
           "LOAD_VBPNTR %u + VBUF_2 %u, INDX_2 %u, RB3D_COLORPITCH0 0x%08x (%u writes), R400_US_CODE_BANK %u "
           "R400_US_CODE_EXT %u\n",
           debug, chip->name, chip->id, gpu ? ", GPU present" : "", f.cs, f.cs_dw, f.cs_relocs, f.mmap, f.maps,
           f.unmaps, f.draw_immd, f.load_vbpntr, f.draw_vbuf, f.draw_indx, f.colorpitch0, f.colorpitch_writes,
           f.r400_code_bank, f.r400_code_ext);
    if (gpu)
        printf("    scanout object: GEM_OPEN %u -> handle %u (%llu bytes), GEM_OP %u, its reloc read %u write %u\n",
               f.gem_open, f.scanout_handle, (unsigned long long)f.bo_size[f.scanout_handle], f.gem_op,
               f.scanout_read, f.scanout_write);
    /* Round 6: the R400 fragment shader path (r300_fs.c 331-336, 347-349,
     * 388-391: US_CODE_EXT once, US_CODE_BANK per bank and the reset) only
     * on is_r400 chips; the R300 register file has neither register. */
    if (chip->r400)
        assert(f.r400_code_bank >= 2 && f.r400_code_ext >= 1);
    else
        assert(f.r400_code_bank == 0 && f.r400_code_ext == 0);
    assert(f.cs >= 1 && f.bad_packet == 0 && f.bad_reloc == 0 && f.size_mismatch == 0 && f.other == 0);
    if (vbuf) /* the triangle from its vertex buffer object (the clear stays a blitter point, IMMD_2) */
        assert(f.load_vbpntr >= 1 && f.draw_vbuf >= 1);
    else
        assert(f.draw_immd >= 2 && f.load_vbpntr == 0 && f.draw_vbuf == 0); /* clear point + triangle inline */
    assert(f.colorpitch_writes && !(f.colorpitch0 & (7u << 16))); /* COLORTILE, COLORMICROTILE off */
    assert(f.mmap >= 1 && f.maps >= 1 && f.bad_map == 0 && f.bad_unmap == 0);
    assert(f.maps == f.unmaps);                                  /* every mapping released */
    assert(f.live == 0 && f.bad_close == 0 && f.mem_live == 0);  /* every object and its memory released */
    fake_fini(&f);
}

static void triangle_case(const char *debug, const char *dump_env, const char *path_text, int vbuf, int show) {
    triangle_on(&rv350, debug, dump_env, path_text, vbuf, show, 0);
}

/* The mapping protocol of the fake itself (what the kernel's
 * CG_DRM_IOCTL_MAP must refuse, gpu-platform-complete.md 4.3). */
static void map_refusals(void) {
    struct fake f;
    fake_init(&f, 0x4150);
    struct drm_radeon_gem_create cr = {.size = 8192, .initial_domain = RADEON_GEM_DOMAIN_GTT};
    assert(fake_ioctl(&f, DRM_IOCTL_RADEON_GEM_CREATE, &cr, sizeof(cr)) == 0);
    struct drm_radeon_gem_mmap mm = {.handle = cr.handle};
    assert(fake_ioctl(&f, DRM_IOCTL_RADEON_GEM_MMAP, &mm, sizeof(mm)) == 0);
    assert(mm.addr_ptr == FILE_PAGE_OFFSET_START * 4096);
    struct drm_radeon_gem_mmap bad = {.handle = 999};
    assert(fake_ioctl(&f, DRM_IOCTL_RADEON_GEM_MMAP, &bad, sizeof(bad)) == -ENOENT);
    struct cg_drm_map m = {.offset = mm.addr_ptr + 4096, .bytes = 4096, .prot = PROT_READ};
    assert(fake_ioctl(&f, CG_DRM_IOCTL_MAP, &m, sizeof(m)) == -EINVAL);           /* not a node start */
    m = (struct cg_drm_map){.offset = mm.addr_ptr, .bytes = 3 * 4096, .prot = PROT_READ};
    assert(fake_ioctl(&f, CG_DRM_IOCTL_MAP, &m, sizeof(m)) == -EINVAL);           /* longer than the node */
    m = (struct cg_drm_map){.offset = mm.addr_ptr, .bytes = 8192, .prot = PROT_READ | PROT_EXEC};
    assert(fake_ioctl(&f, CG_DRM_IOCTL_MAP, &m, sizeof(m)) == -EINVAL);           /* never executable */
    m = (struct cg_drm_map){.offset = mm.addr_ptr, .bytes = 8192, .prot = PROT_READ | PROT_WRITE};
    assert(fake_ioctl(&f, CG_DRM_IOCTL_MAP, &m, sizeof(m)) == 0 && m.address);
    ((uint32_t *)(uintptr_t)m.address)[1] = 0xabcd;
    struct cg_drm_map again = {.offset = mm.addr_ptr, .bytes = 4096, .prot = PROT_READ};
    assert(fake_ioctl(&f, CG_DRM_IOCTL_MAP, &again, sizeof(again)) == 0 && again.address == m.address);
    assert(((uint32_t *)(uintptr_t)again.address)[1] == 0xabcd);                   /* the object's own memory */
    struct drm_gem_close cl = {.handle = cr.handle};
    assert(fake_ioctl(&f, DRM_IOCTL_GEM_CLOSE, &cl, sizeof(cl)) == 0 && f.mem_live == 1); /* mapped: kept */
    struct cg_drm_unmap u = {m.address, 8192};
    assert(fake_ioctl(&f, CG_DRM_IOCTL_UNMAP, &u, sizeof(u)) == 0 && f.mem_live == 1);
    u = (struct cg_drm_unmap){again.address, 4096};
    assert(fake_ioctl(&f, CG_DRM_IOCTL_UNMAP, &u, sizeof(u)) == 0 && f.mem_live == 0); /* last mapping */
    assert(fake_ioctl(&f, CG_DRM_IOCTL_UNMAP, &u, sizeof(u)) == -EINVAL);
    fake_fini(&f);
}

/* Round 4: an RGB565 drawable (cpp 2) and a single-buffered XRGB8888 one
 * (glFinish -> st_manager_flush_frontbuffer -> the frontend's flush_front
 * -> present of the front buffer). */
static void present_formats(void) {
    static unsigned char memory[64 * 4 * 32 + 64];
    glClearColor_t *ClearColor = proc("glClearColor");
    glClear_t *Clear = proc("glClear");
    for (int single = 0; single < 2; single++) {
        struct fake f;
        fake_init(&f, 0x4150);
        f.gb_pipes = 1;
        struct cm_display d = display(&f, 0, memory, sizeof(memory) - 64);
        if (!single) {
            d.color_bits = 16;
            d.depth_bits = 16;
            d.stencil_bits = 0;
            d.color_pitch = 64 * 2;
        } else {
            d.double_buffer = 0;
        }
        struct cm_context *c = cm_create(&d, NULL);
        assert(c);
        ClearColor(0.0f, 0.0f, 1.0f, 1.0f);
        Clear(GL_COLOR_BUFFER_BIT);
        int e = single ? cm_finish(c) : cm_swap(c);
        struct cm_cost cost;
        cm_get_cost(c, &cost);
        printf("  present %s: %d, present %u (pitch %u %ux%u cpp %u)\n", single ? "single-buffered XRGB8888 (glFinish)"
               : "RGB565", e, f.presents, f.last_present.pitch, f.last_present.width, f.last_present.height,
               f.last_present.cpp);
        unsigned cpp = single ? 4 : 2;
        assert(e == 0 && cost.error == 0 && cost.submissions >= 1);
        assert(f.presents >= 1 && f.bad_present == 0 && f.present_unwritten == 0);
        uint32_t h = f.last_present.handle;
        assert(f.bo_domain[h] == RADEON_GEM_DOMAIN_GTT && f.bo_tiling[h] == 0 && f.bo_written[h]);
        assert(f.last_present.width == 64 && f.last_present.height == 32 && f.last_present.cpp == cpp);
        assert(f.last_present.pitch >= 64 * cpp && (uint64_t)f.last_present.pitch * 32 <= f.bo_size[h]);
        cm_destroy(c);
        assert(f.live == 0 && f.bad_close == 0 && f.size_mismatch == 0 && f.other == 0);
        fake_fini(&f);
    }
}

/* Round 4: the kernel's answers reach the caller unchanged and a refused
 * frame is never counted as shown. */
static void present_refusals(void) {
    static unsigned char memory[64 * 4 * 32 + 64];
    static const int answers[] = {-EOPNOTSUPP, -ENODEV, -ETIMEDOUT, -EINVAL};
    glClear_t *Clear = proc("glClear");
    struct fake f;
    fake_init(&f, 0x4150);
    f.gb_pipes = 1;
    struct cm_display d = display(&f, 0, memory, sizeof(memory) - 64);
    struct cm_context *c = cm_create(&d, NULL);
    assert(c);
    for (unsigned i = 0; i < sizeof(answers) / sizeof(answers[0]); i++) {
        f.present_answer = answers[i];
        Clear(GL_COLOR_BUFFER_BIT);
        int e = cm_swap(c);
        struct cm_cost cost;
        cm_get_cost(c, &cost);
        assert(e == answers[i] && cost.error == answers[i] && cost.submissions == 0);
        assert(f.presents == i + 1 && f.bad_present == 0);
    }
    printf("  present refusals: kernel -EOPNOTSUPP/-ENODEV/-ETIMEDOUT/-EINVAL returned by cm_swap, no frame counted\n");
    cm_destroy(c);
    assert(f.live == 0 && f.bad_close == 0);
    fake_fini(&f);
}

/* Round 11: the CPU fallback submits the blit and hands its handle to
 * PRESENT without a duplicate client fence wait. The real kernel model
 * separately proves reservation waiting and reset on a source lockup. */
static void present_wait(void) {
    static unsigned char memory[64 * 4 * 32 + 64];
    glClear_t *Clear = proc("glClear");
    struct fake f;
    fake_init(&f, 0x4150);
    f.gb_pipes = 1;
    struct cm_display d = display(&f, 0, memory, sizeof(memory) - 64);
    struct cm_context *c = cm_create(&d, NULL);
    assert(c);
    Clear(GL_COLOR_BUFFER_BIT);
    f.busy_forever = 1;
    unsigned waits = f.wait_idle;
    int e = cm_swap(c);
    f.busy_forever = 0;
    printf("  present synchronization delegated to kernel: %d, GEM_WAIT_IDLE %u, presents %u\n",
           e, f.wait_idle - waits, f.presents);
    assert(e == 0 && f.presents == 1 && f.wait_idle == waits && !f.present_unwritten);
    cm_destroy(c);
    assert(f.live == 0 && f.bad_close == 0);
    fake_fini(&f);
}

/* Round 7: the GPU present beside the triangle fixture: XRGB8888 frames
 * twice (one import, reused), RGB565, glFinish of a single-buffered
 * drawable, and the fallbacks: a name the kernel does not know (GEM_OPEN
 * -ENOENT: the CPU path, the name not tried again), no name (front 0) and a
 * pitch that cannot hold a row. The scanout object's handle is closed with
 * the screen. */
static void gpu_present_cases(void) {
    glClearColor_t *ClearColor = proc("glClearColor");
    glClear_t *Clear = proc("glClear");
    static const struct {
        const char *what;
        unsigned bits, pitch, name, known, single, gpu;
    } cases[] = {
        {"XRGB8888, two frames", 32, 256, SCANOUT_NAME, SCANOUT_NAME, 0, 1},
        {"RGB565", 16, 128, SCANOUT_NAME, SCANOUT_NAME, 0, 1},
        {"single-buffered XRGB8888 (glFinish)", 32, 256, SCANOUT_NAME, SCANOUT_NAME, 1, 1},
        {"unknown name (GEM_OPEN -ENOENT): CPU fallback", 32, 256, 9, SCANOUT_NAME, 0, 0},
        {"no scanout object offered (front 0): CPU path", 32, 256, 0, SCANOUT_NAME, 0, 0},
        {"pitch below a row: CPU fallback", 32, 128, SCANOUT_NAME, SCANOUT_NAME, 0, 0},
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        struct fake f;
        fake_init(&f, 0x4150);
        f.gb_pipes = 1;
        f.front_name = cases[i].known;
        f.front_pitch = cases[i].pitch;
        f.front_height = 32;
        struct cm_display d = display(&f, 0, NULL, 0);
        d.framebuffer_bytes = 0;
        d.front = cases[i].name;
        d.color_bits = cases[i].bits;
        d.color_pitch = cases[i].pitch;
        if (cases[i].bits == 16) {
            d.depth_bits = 16;
            d.stencil_bits = 0;
        }
        d.double_buffer = !cases[i].single;
        struct cm_context *c = cm_create(&d, NULL);
        assert(c);
        unsigned frames = cases[i].single ? 1 : 2;
        for (unsigned n = 0; n < frames; n++) {
            ClearColor(0.0f, 1.0f, 0.0f, 1.0f);
            Clear(GL_COLOR_BUFFER_BIT);
            int e = cases[i].single ? cm_finish(c) : cm_swap(c);
            struct cm_cost cost;
            cm_get_cost(c, &cost);
            assert(e == 0 && cost.error == 0 && cost.submissions >= n + 1);
        }
        printf("  GPU present %s: GEM_OPEN %u (refused %u), GEM_OP %u, scanout handle %u reloc read %u write %u, "
               "CG_DRM_IOCTL_PRESENT %u\n", cases[i].what, f.gem_open, f.open_refused, f.gem_op, f.scanout_handle,
               f.scanout_read, f.scanout_write, f.presents);
        if (cases[i].gpu) {
            uint32_t h = f.scanout_handle;
            assert(f.gem_open == 1 && f.open_refused == 0 && f.presents == 0);   /* one import, reused */
            assert(h && f.bo_opened[h] && f.bo_written[h] && (f.scanout_write & RADEON_GEM_DOMAIN_VRAM));
            assert(f.bo_size[h] == (uint64_t)cases[i].pitch * 32);
        } else {
            unsigned cpp = cases[i].bits / 8;
            assert(f.scanout_handle == 0 && f.presents == frames && f.bad_present == 0 && f.present_unwritten == 0);
            assert(f.gem_open == (cases[i].name && cases[i].pitch >= 64 * cpp ? 1u : 0u)); /* not retried */
            assert(f.open_refused == f.gem_open);
            assert(f.last_present.width == 64 && f.last_present.height == 32 && f.last_present.cpp == cpp);
        }
        cm_destroy(c);
        assert(f.live == 0 && f.bad_close == 0 && f.size_mismatch == 0 && f.other == 0 && f.bad_packet == 0 &&
               f.bad_reloc == 0);
        fake_fini(&f);
    }
}

int r300_seam_case(void); /* gallium_r300_seam.c */

int main(void) {
    unsigned fds = open_fds();
    printf("families:\n");
    for (unsigned i = 0; i < sizeof(families) / sizeof(families[0]); i++)
        family_case(&families[i]);
    printf("PASS families: screen and context for %zu boards (names, GL 2.1, R3xx/R4xx shader limits) on a "
           "render client (fx-drmrender: every request DRM_RENDER_ALLOW, none refused)\n",
           sizeof(families) / sizeof(families[0]));

    refused(0x4E44, 11, 1, "DRM 2.11 (radeon_drm_winsys.c needs 2.12)");
    /* D-G3: upstream Mesa never gates R300 on ACCEL_WORKING2. The DDX
     * owns that check; the client must also work when the query is zero. */
    {
        struct fake f;
        fake_init(&f, 0x4E44);
        f.accel = 0;
        struct cm_display d = display(&f, 1, NULL, 0);
        struct cm_context *c = cm_create(&d, NULL);
        assert(c);
        cm_destroy(c);
        assert(f.live == 0);
        fake_fini(&f);
    }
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
    printf("PASS refusals: old DRM, R5xx/R6xx/IGP/unknown IDs and a display without a "
           "device are refused before any buffer object, without abort\n");

    /* A visible display (round 4): glClear, then SwapBuffers. The family
     * blits the back buffer into its linear GTT object, waits for the
     * fence and sends one CG_DRM_IOCTL_PRESENT; the copy into the display
     * is the kernel owner's, so the process's display memory stays
     * untouched. The dump (R300_CS_DUMP) keeps only the first stream: the
     * glClear fixture of round 2 the kernel half replays. */
    {
        static unsigned char memory[64 * 4 * 32 + 64];
        memset(memory, 0x5a, sizeof(memory));
        struct fake f;
        fake_init(&f, 0x4150);
        f.gb_pipes = 1; /* RV350 (r300_gpu_init: one GB pipe), so the dump matches the kernel's answer */
        f.dump_cs_limit = 1;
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
        unsigned cs_before = f.cs;
        int e = cm_swap(c);
        struct cm_cost cost;
        cm_get_cost(c, &cost);
        printf("  present: cm_swap %d, cost.error %d submissions %llu; ioctls: create %u mmap %u cs %u (%u dwords, "
               "%u relocs) wait_idle %u busy %u present %u (handle %u pitch %u %ux%u cpp %u)\n",
               e, cost.error, (unsigned long long)cost.submissions, f.gem_create, f.mmap, f.cs, f.cs_dw, f.cs_relocs,
               f.wait_idle, f.busy, f.presents, f.last_present.handle, f.last_present.pitch, f.last_present.width,
               f.last_present.height, f.last_present.cpp);
        assert(e == 0 && cost.error == 0 && cost.submissions == 1);
        assert(f.presents == 1 && f.bad_present == 0 && f.present_unwritten == 0);
        assert(f.cs > cs_before);                                 /* the blit stream, submitted before the present */
        uint32_t target = f.last_present.handle;
        assert(f.bo_domain[target] == RADEON_GEM_DOMAIN_GTT);     /* PIPE_USAGE_STAGING: GTT */
        assert(f.bo_tiling[target] == 0 && f.bo_written[target]); /* linear, written by the blit */
        assert(f.last_present.width == 64 && f.last_present.height == 32 && f.last_present.cpp == 4);
        assert(f.last_present.offset == 0 && f.last_present.pitch >= 64 * 4 && f.last_present.pitch % 4 == 0);
        assert((uint64_t)f.last_present.pitch * 32 <= f.bo_size[target]);
        /* A second frame reuses the target object. */
        unsigned creates = f.gem_create;
        e = cm_swap(c);
        assert(e == 0 && f.presents == 2 && f.last_present.handle == target && f.gem_create == creates);
        for (unsigned i = 0; i < sizeof(memory); i++)
            assert(memory[i] == 0x5a);
        assert(f.bad_packet == 0 && f.bad_reloc == 0 && f.size_mismatch == 0 && f.other == 0);
        cm_destroy(c); /* waits for the winsys CS queue (radeon_drm_cs_destroy -> sync flush) */
        if (f.dump)
            fclose(f.dump);
        assert(f.live == 0 && f.bad_close == 0);                  /* the target closed with the screen */
        /* glClear reached the device as one checked submission with relocations
         * (r300_clear: colour/depth clear through the CB/ZB, no CPU map). */
        assert(f.cs >= 1 && f.cs_relocs >= 1 && f.mmap == 0);
        assert(f.bad_packet == 0 && f.bad_reloc == 0);
        fake_fini(&f);
    }
    present_formats();
    present_refusals();
    present_wait();
    printf("PASS present: SwapBuffers/glFinish blit into a linear GTT object and one CG_DRM_IOCTL_PRESENT per "
           "frame (XRGB8888 and RGB565, after the blit stream was submitted, target reused, closed with the "
           "screen); kernel refusals reach cm_swap and cm_cost.error; display memory untouched\n");
    gpu_present_cases();
    printf("PASS GPU present (round 7): a display naming the owner's scanout object is shown by one blit stream "
           "writing it (imported once by DRM_IOCTL_GEM_OPEN, VRAM write domain, no CG_DRM_IOCTL_PRESENT; "
           "XRGB8888, RGB565, glFinish); an unknown name, no name or a short pitch take the CPU path; the "
           "scanout handle closed with the screen\n");

    map_refusals();
    printf("PASS mappings: GEM_MMAP offsets as radeon_mode_dumb_mmap (ILP32 offset space), CG_DRM_IOCTL_MAP "
           "refuses non-node offsets, overlong and executable maps, keeps the object's memory across maps and "
           "until the last unmap\n");
    triangle_case("notiling", "R300_TRIANGLE_DUMP", "default draw path (3D_DRAW_IMMD_2, inline vertices)", 0, 0);
    triangle_case("notiling,noimmd", "R300_TRIANGLE_VBUF_DUMP",
                  "immediate mode off (3D_LOAD_VBPNTR + 3D_DRAW_VBUF_2 from the vertex buffer object)", 1, 0);
    triangle_case("notiling", "R300_PRESENT_DUMP", "default draw path (3D_DRAW_IMMD_2, inline vertices)", 0, 1);
    /* Round 6 (directive item 3): the same scene on an R4xx board, the
     * fragment shader through the R400 path (tests/host/radeon_kms_r420_triangle.cs,
     * replayed by the kernel half on its R420 board with R420_cp.bin and
     * the r420 register table, and refused on an R300-family one). */
    triangle_on(&r420, "notiling", "R300_TRIANGLE_R420_DUMP", "default draw path (3D_DRAW_IMMD_2, inline vertices)",
                0, 0, 0);
    /* Round 7: the same scene swapped on a display naming the owner's
     * scanout object: the GPU present (tests/host/radeon_kms_r300_present_gpu.cs,
     * replayed by the kernel half into its scanout object). */
    triangle_on(&rv350, "notiling", "R300_PRESENT_GPU_DUMP", "default draw path (3D_DRAW_IMMD_2, inline vertices)", 0,
                1, 1);
    printf("PASS triangle: glClear + one flat triangle on a linear colour buffer, inline and from a vertex buffer "
           "object, buffer objects mapped only through the personality, every mapping, object and descriptor "
           "released; the same scene swapped: one CG_DRM_IOCTL_PRESENT of the linear GTT blit target, and "
           "(round 7) one blit stream into the owner's scanout object\n");
    r300_seam_case();

    cm_platform_shutdown();
    assert(open_fds() == fds);
    printf("PASS descriptors: no device descriptor or duplicate left open\n");
    return 0;
}
