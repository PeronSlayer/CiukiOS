/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gap61 (G5): the client side of the Linux v4.4 DRI1 radeon module. The
 * original radeon_driver_load / firstopen / master_create / driver_open,
 * SETPARAM NEW_MEMMAP and radeon_cp_init run on a private register file
 * (nothing reaches hardware); every client ioctl then runs through the
 * original handler of radeon_state.c, radeon_mem.c or radeon_irq.c into a
 * staging ring that the transport replays only after the whole request
 * was accepted (an invalid tail submits no prefix).
 *
 * Ciuki policy added around the original checks (docs/validation/
 * fx-gap61-gpufam.md): the original offset checks see only the client's
 * exclusive VRAM heap and client GART heap; colour and depth targets must be
 * the client's own buffers with their own pitches; client 2D blit packets,
 * DMA discards and the X-server parameters are refused; texture uploads
 * must stay inside the texture extent. */
#include "port.h"
#include "radeon_state.c"
#include "../../../../../../sdk/mesa/drivers/radeon/wire.h"

_Static_assert(sizeof(struct drm_sarea) + sizeof(drm_radeon_sarea_t) <= SAREA_MAX, "SAREA layout");
_Static_assert(RADEON_NR_SAREA_CLIPRECTS == CM_RADEON_BOXES, "clip rectangle count");

/* Pitch fields of RB3D_COLORPITCH/RB3D_DEPTHPITCH (pixels): Mesa 7.11.2
 * radeon/server/radeon_reg.h RADEON_COLORPITCH_MASK, RADEON_DEPTHPITCH_MASK. */
#define RADEON_COLORPITCH_MASK 0x00001ff8u
#define RADEON_DEPTHPITCH_MASK 0x00001ff8u
#define VERIFIER_WINDOW_BYTES (RADEON_MESA_BUFFERS_OFFSET + RADEON_MESA_BUFFERS * RADEON_MESA_BUFFER_BYTES - \
                               RADEON_MESA_RPTR_OFFSET)

struct radeon_mesa {
    struct radeon_mesa_host host;
    struct radeon_mesa_config config;
    struct radeon_mesa_stats stats;
    struct ciuki_radeon_port port;
    struct drm_device dev;
    struct drm_master master;
    struct drm_file file;
    struct pci_dev pci;
    struct drm_device_dma dma;
    struct drm_buf buffers[RADEON_MESA_BUFFERS];
    struct drm_buf *buflist[RADEON_MESA_BUFFERS];
    drm_radeon_buf_priv_t buf_priv[RADEON_MESA_BUFFERS];
    struct drm_sg_mem sg;
    struct page pages[CIUKI_RADEON_GART_PAGES];
    struct page *pagelist[CIUKI_RADEON_GART_PAGES];
    dma_addr_t busaddr[CIUKI_RADEON_GART_PAGES];
    uint32_t regs[CIUKI_RADEON_REGFILE_BYTES / 4];
    struct firmware no_microcode;
    uint32_t *staging;          /* RADEON_MESA_STAGING_BYTES ring */
    unsigned char *window;      /* ring read pointer page and DMA buffers */
    uint32_t fb_base;           /* GPU address of VRAM offset 0 */
    uint32_t gart_base;         /* GPU address of the GART start */
    struct { int value; drm_radeon_tex_image_t image; } out;
    int loaded, opened, mastered, initialized;
    struct radeon_mesa_async_stats async_stats; /* fx-legacydrm round 5 */
    int scanout_owed; /* fx-legacydrm round 5 (L.10): a FLIP reached the module */
};

uint32_t radeon_mesa_resident_bytes(void)
{
    return (uint32_t)sizeof(struct radeon_mesa) + RADEON_MESA_STAGING_BYTES + VERIFIER_WINDOW_BYTES +
        CIUKI_RADEON_ARENA_BYTES + RADEON_PCIGART_TABLE_SIZE + SAREA_MAX + 4096u;
}

int ciuki_radeon_setparam(struct drm_device *dev, void *data, struct drm_file *file)
{
    return radeon_cp_setparam(dev, data, file);
}

static uint32_t family_flags(const struct radeon_mesa_chip *chip)
{
    return (chip->family & RADEON_FAMILY_MASK) | (chip->flags & RADEON_FLAGS_MASK);
}

static int config_valid(const struct radeon_mesa_config *c)
{
    if (!c || !c->width || !c->height || c->width > 2048 || c->height > 2048 ||
        (c->color_bits != 16 && c->color_bits != 32) || (c->depth_bits != 16 && c->depth_bits != 24) ||
        c->chip.family > CHIP_RV280 || (c->chip.flags & RADEON_FAMILY_MASK) ||
        (c->chip.flags & (RADEON_IS_IGPGART | RADEON_IS_PCIE | RADEON_IS_AGP)) ||
        (c->heap_first & 4095u) || (c->heap_bytes & 4095u) || !c->heap_bytes ||
        (uint64_t)c->heap_first + c->heap_bytes > 256u * 1024u * 1024u ||
        c->color_pitch < c->width * (c->color_bits / 8) || (c->color_pitch & 63u) || c->color_pitch > 16384 ||
        c->depth_pitch < c->width * (c->depth_bits == 16 ? 2u : 4u) || (c->depth_pitch & 63u) ||
        c->depth_pitch > 16384 || c->texture_bytes < 65536 || c->irq > 15 || c->flip > 1) return 0;
    uint32_t rows = (c->height + 15u) & ~15u;
    uint32_t at[4] = {c->front, c->back, c->depth, c->texture};
    uint64_t n[4] = {(uint64_t)c->color_pitch * rows, (uint64_t)c->color_pitch * rows,
                     (uint64_t)c->depth_pitch * rows, c->texture_bytes};
    for (unsigned i = 0; i < 4; i++) {
        if ((at[i] & 4095u) || at[i] < c->heap_first ||
            at[i] + n[i] > (uint64_t)c->heap_first + c->heap_bytes) return 0;
        for (unsigned j = 0; j < i; j++)
            if (!(at[i] + n[i] <= at[j] || at[j] + n[j] <= at[i])) return 0;
    }
    return 1;
}

static void lifecycle_release(struct radeon_mesa *m)
{
    struct drm_device *dev = &m->dev;
    ciuki_radeon_enter(&m->port);
    if (m->opened) {
        radeon_driver_preclose(dev, &m->file);
        radeon_driver_postclose(dev, &m->file);
    }
    if (m->initialized || m->loaded) {
        drm_radeon_private_t *p = dev->dev_private;
        if (p && m->initialized) radeon_driver_lastclose(dev);
    }
    if (m->mastered) radeon_master_destroy(dev, &m->master);
    if (m->loaded) radeon_driver_unload(dev);
    for (unsigned i = 0; i < m->port.nmaps; i++)
        if (m->port.maps[i].type == _DRM_SHM && m->port.maps[i].handle) {
            ciuki_radeon_kfree(m->port.maps[i].handle);
            m->port.maps[i].handle = NULL;
        }
    ciuki_radeon_leave();
    m->opened = m->mastered = m->loaded = m->initialized = 0;
}

void radeon_mesa_destroy(struct radeon_mesa *m)
{
    if (!m) return;
    struct radeon_mesa_host h = m->host;
    lifecycle_release(m);
    if (m->port.arena) h.free(h.ctx, m->port.arena);
    if (m->window) h.free(h.ctx, m->window);
    if (m->staging) h.free(h.ctx, m->staging);
    h.free(h.ctx, m);
}

struct radeon_mesa *radeon_mesa_create(const struct radeon_mesa_host *h, const struct radeon_mesa_config *c)
{
    if (!h || !h->alloc || !h->free || !h->submit || !h->idle || !h->gart_write || !config_valid(c) ||
        !h->queue != !h->ages) return NULL;
    struct radeon_mesa *m = h->alloc(h->ctx, sizeof(*m));
    if (!m) return NULL;
    memset(m, 0, sizeof(*m));
    m->host = *h;
    m->config = *c;
    m->staging = h->alloc(h->ctx, RADEON_MESA_STAGING_BYTES);
    m->window = h->alloc(h->ctx, VERIFIER_WINDOW_BYTES);
    m->port.arena = h->alloc(h->ctx, CIUKI_RADEON_ARENA_BYTES);
    if (!m->staging || !m->window || !m->port.arena) { radeon_mesa_destroy(m); return NULL; }
    memset(m->window, 0, VERIFIER_WINDOW_BYTES);
    m->port.ctx = h->ctx;
    m->port.alloc = h->alloc;
    m->port.free = h->free;
    m->port.regs = m->regs;
    /* Register file: the owner's memory-controller window and an idle,
     * empty engine (64 free FIFO slots); everything else reads as written. */
    m->regs[RADEON_MC_FB_LOCATION / 4] = c->chip.mc_fb_location;
    m->regs[RADEON_CONFIG_APER_SIZE / 4] = c->chip.config_aper_size;
    m->regs[RADEON_RBBM_STATUS / 4] = 64u;
    /* fx-legacydrm round 5 (L.10): what radeon_do_init_pageflip reads. */
    m->regs[RADEON_CRTC_OFFSET_CNTL / 4] = c->crtc_offset_cntl;
    m->regs[RADEON_CRTC2_OFFSET_CNTL / 4] = c->crtc2_offset_cntl;

    struct drm_device *dev = &m->dev;
    dev->port = &m->port;
    dev->pdev = &m->pci;
    m->pci.vendor = 0x1002;
    m->pci.device = (unsigned short)c->chip.pci_id;
    /* fx-legacydrm: GETPARAM RADEON_PARAM_IRQ_NR answers pdev->irq; it is
     * the transport's installed line (0: none, Mesa's no-IRQ path). */
    m->pci.irq = (int)c->irq;
    dev->master = &m->master;
    m->file.master = &m->master;
    /* Private scatter/gather image of the transport's GART: same offsets,
     * never fetched (the verifier's table addresses are not programmed). */
    unsigned char *virtual_base = m->window - RADEON_MESA_RPTR_OFFSET;
    m->sg = (struct drm_sg_mem){.virtual = virtual_base, .pages = (int)CIUKI_RADEON_GART_PAGES,
        .pagelist = m->pagelist, .busaddr = m->busaddr};
    for (unsigned i = 0; i < CIUKI_RADEON_GART_PAGES; i++) {
        m->pages[i].phys = 0x00100000u + i * PAGE_SIZE;
        m->pagelist[i] = &m->pages[i];
    }
    dev->sg = &m->sg;
    for (unsigned i = 0; i < RADEON_MESA_BUFFERS; i++) {
        m->buffers[i] = (struct drm_buf){.idx = (int)i, .total = RADEON_MESA_BUFFER_BYTES,
            .offset = (unsigned long)(i * RADEON_MESA_BUFFER_BYTES), .dev_private = &m->buf_priv[i]};
        m->buflist[i] = &m->buffers[i];
    }
    m->dma = (struct drm_device_dma){m->buflist, (int)RADEON_MESA_BUFFERS};
    dev->dma = &m->dma;
    uintptr_t ring = (uintptr_t)m->staging;
    uintptr_t rptr = (uintptr_t)m->window;
    uintptr_t buffers = (uintptr_t)(m->window + (RADEON_MESA_BUFFERS_OFFSET - RADEON_MESA_RPTR_OFFSET));
    int e = 0;
    ciuki_radeon_enter(&m->port);
    if (!ciuki_radeon_map(&m->port, ring, RADEON_MESA_STAGING_BYTES, _DRM_SCATTER_GATHER, NULL) ||
        !ciuki_radeon_map(&m->port, rptr, PAGE_SIZE, _DRM_SCATTER_GATHER, NULL) ||
        !ciuki_radeon_map(&m->port, buffers, RADEON_MESA_BUFFERS * RADEON_MESA_BUFFER_BYTES,
                          _DRM_SCATTER_GATHER, NULL)) e = -ENOMEM;
    if (!e) { e = radeon_driver_load(dev, family_flags(&c->chip)); m->loaded = !e || dev->dev_private; }
    if (!e) e = radeon_driver_firstopen(dev);
    if (!e) { e = radeon_master_create(dev, &m->master); m->mastered = !e; }
    if (!e) { e = radeon_driver_open(dev, &m->file); m->opened = !e; }
    drm_radeon_private_t *p = dev->dev_private;
    if (!e) {
        drm_radeon_setparam_t memmap = {.param = RADEON_SETPARAM_NEW_MEMMAP, .value = 1};
        e = radeon_cp_setparam(dev, &memmap, &m->file);
    }
    if (!e) {
        /* The verifier never loads microcode: an empty image keeps the
         * original load loop from running on the register file. */
        p->me_fw = &m->no_microcode;
        drm_radeon_init_t init = {.func = c->chip.r200 ? RADEON_INIT_R200_CP : RADEON_INIT_CP,
            .sarea_priv_offset = sizeof(struct drm_sarea), .is_pci = 1,
            .cp_mode = RADEON_CSQ_PRIBM_INDBM, .gart_size = RADEON_MESA_GART_BYTES,
            .ring_size = RADEON_MESA_STAGING_BYTES, .usec_timeout = 1,
            .fb_bpp = c->color_bits, .front_offset = c->front, .front_pitch = c->color_pitch,
            .back_offset = c->back, .back_pitch = c->color_pitch,
            .depth_bpp = c->depth_bits == 16 ? 16 : 32, .depth_offset = c->depth, .depth_pitch = c->depth_pitch,
            .ring_offset = ring, .ring_rptr_offset = rptr, .buffers_offset = buffers, .gart_textures_offset = 0};
        e = radeon_cp_init(dev, &init, &m->file);
        m->initialized = !e;
    }
    if (!e) {
        /* radeon_mem.c GART region over the client GART heap, as the DDX
         * (RADEONDRIGartHeapInit: start 0, size gartTexMapSize). */
        drm_radeon_mem_init_heap_t heap = {.region = RADEON_MEM_REGION_GART, .size = RADEON_MESA_HEAP_BYTES,
                                           .start = 0};
        e = radeon_mem_init_heap(dev, &heap, &m->file);
    }
    if (!e) {
        m->fb_base = p->fb_location;
        m->gart_base = p->gart_vm_start;
        /* The original offset checks admit the private extents only: the
         * exclusive VRAM heap and the client GART heap. The pitch/offset
         * words were derived above from the real memory map. */
        p->fb_location = m->fb_base + c->heap_first;
        p->fb_size = c->heap_bytes;
        p->gart_vm_start = m->gart_base + RADEON_MESA_HEAP_OFFSET;
        p->gart_size = RADEON_MESA_HEAP_BYTES;
        p->cp_running = 0;
        /* The original writeback test left 0xdeadbeef in SCRATCH_REG1;
         * nothing has been dispatched yet, so every age reads 0. */
        for (unsigned i = 0; i < 4; i++) m->regs[RADEON_SCRATCH_REG0 / 4 + i] = 0;
    }
    ciuki_radeon_leave();
    if (e) { radeon_mesa_destroy(m); return NULL; }
    return m;
}

static int box_valid(const struct radeon_mesa *m, const struct cm_radeon_box *b)
{
    return b->x1 < b->x2 && b->y1 < b->y2 && b->x2 <= m->config.width && b->y2 <= m->config.height;
}

/* Colour/depth binding of one state register written by a client packet. */
static int register_policy(const struct radeon_mesa *m, uint32_t reg, uint32_t value)
{
    const struct radeon_mesa_config *c = &m->config;
    switch (reg) {
    case RADEON_RB3D_COLOROFFSET:
        return value == m->fb_base + c->front || value == m->fb_base + c->back ? 0 : -EPERM;
    case RADEON_RB3D_COLORPITCH:
        return (value & RADEON_COLORPITCH_MASK) == c->color_pitch / (c->color_bits / 8) ? 0 : -EPERM;
    case RADEON_RB3D_DEPTHOFFSET:
        return value == m->fb_base + c->depth ? 0 : -EPERM;
    case RADEON_RB3D_DEPTHPITCH:
        return (value & RADEON_DEPTHPITCH_MASK) == c->depth_pitch / (c->depth_bits == 16 ? 2u : 4u) ? 0 : -EPERM;
    case R200_RB3D_DEPTHXY_OFFSET:
        return value ? -EPERM : 0;
    default:
        return 0;
    }
}

/* Walk the command stream exactly as radeon_cp_cmdbuf does (headers and the
 * original packet[] table) and apply the policy; the original checks then
 * run unchanged on the same bytes. */
static int cmdbuf_policy(const struct radeon_mesa *m, const uint32_t *w, unsigned words)
{
    unsigned i = 0;
    while (i < words) {
        drm_radeon_cmd_header_t h;
        h.i = (int)w[i++];
        unsigned n;
        switch (h.header.cmd_type) {
        case RADEON_CMD_PACKET: {
            unsigned id = h.packet.packet_id;
            if (id >= RADEON_MAX_STATE_PACKETS) return -EINVAL;
            n = (unsigned)packet[id].len;
            if (n > words - i) return -EINVAL;
            for (unsigned k = 0; k < n; k++) {
                int e = register_policy(m, (uint32_t)packet[id].start + 4u * k, w[i + k]);
                if (e) return e;
            }
            break;
        }
        case RADEON_CMD_SCALARS:
        case RADEON_CMD_SCALARS2:
            n = h.scalars.count;
            if (!n) return -EINVAL;
            break;
        case RADEON_CMD_VECTORS:
            n = h.vectors.count;
            if (!n) return -EINVAL;
            break;
        case RADEON_CMD_VECLINEAR:
            n = 4u * h.veclinear.count;
            break;
        case RADEON_CMD_PACKET3:
        case RADEON_CMD_PACKET3_CLIP: {
            if (i >= words) return -EINVAL;
            uint32_t op = w[i] & 0xff00u;
            n = 2u + ((w[i] & RADEON_CP_PACKET_COUNT_MASK) >> 16);
            if (op == RADEON_CNTL_HOSTDATA_BLT || op == RADEON_CNTL_PAINT_MULTI || op == RADEON_CNTL_BITBLT_MULTI)
                return -EPERM;
            break;
        }
        case RADEON_CMD_WAIT:
            n = 0;
            break;
        default: /* DMA_DISCARD: no client DMA buffers exist */
            return -EPERM;
        }
        if (n > words - i) return -EINVAL;
        i += n;
    }
    return 0;
}

/* Linux radeon_cp_dispatch_texture blits rows [y, y + height) of the
 * destination pitch (64-byte units) at tex->offset, each (x + width) pixels
 * wide: keep that rectangle inside the texture extent. Pitches above 256
 * would carry the micro-tile flag (bit 9), which uploads never use. */
static int texture_policy(const struct radeon_mesa *m, const uint32_t *a, uint32_t payload)
{
    const struct radeon_mesa_config *c = &m->config;
    unsigned bpp;
    switch (a[2]) {
    case RADEON_TXFORMAT_ARGB8888: case RADEON_TXFORMAT_RGBA8888: bpp = 4; break;
    case RADEON_TXFORMAT_AI88: case RADEON_TXFORMAT_ARGB1555: case RADEON_TXFORMAT_RGB565:
    case RADEON_TXFORMAT_ARGB4444: case RADEON_TXFORMAT_VYUY422: case RADEON_TXFORMAT_YVYU422: bpp = 2; break;
    case RADEON_TXFORMAT_I8: case RADEON_TXFORMAT_RGB332: bpp = 1; break;
    default: return -EINVAL;
    }
    if (!a[1] || a[1] > 256 || !a[3] || !a[4] || a[3] > 2048 || a[4] > 2048 || !a[7] || a[7] > 2048 ||
        !a[8] || a[8] > 2048 || a[5] > 2048 || a[6] > 2048 || !payload) return -EINVAL;
    uint64_t row = (uint64_t)a[1] * 64u;
    if ((uint64_t)(a[5] + a[7]) * bpp > row) return -EPERM;
    uint64_t base = (uint64_t)m->fb_base + c->texture, bytes = row * ((uint64_t)a[6] + a[8]);
    return a[0] >= base && a[0] - base <= c->texture_bytes && bytes <= c->texture_bytes - (a[0] - base) ? 0 : -EPERM;
}

/* words: the command buffer in kernel memory (CMDBUF only; the inline
 * record's payload, or CONTROL_REF's staged copy). */
static int preflight(const struct radeon_mesa *m, unsigned cmd, const struct cm_radeon_wire *w, const void *words)
{
    if (w->version != CM_RADEON_WIRE_VERSION || w->payload_bytes > CM_RADEON_PAYLOAD_MAX ||
        w->nbox > CM_RADEON_BOXES) return -EINVAL;
    for (unsigned i = 0; i < w->nbox; i++) if (!box_valid(m, &w->boxes[i])) return -EINVAL;
    const uint32_t *a = w->argument;
    unsigned used = 0, payload = w->payload_bytes;
    switch (cmd) {
    case DRM_RADEON_CMDBUF:
        if (w->nbox > 1 || (payload & 3u)) return -EINVAL;
        if (payload && !words) return -EINVAL;
        if (cmdbuf_policy(m, words, payload / 4)) return -EPERM;
        break;
    case DRM_RADEON_CLEAR:
        used = 5;
        if (!w->nbox || payload != w->nbox * sizeof(drm_radeon_clear_rect_t)) return -EINVAL;
        break;
    case DRM_RADEON_SWAP:
        if (!w->nbox || payload) return -EINVAL;
        break;
    case DRM_RADEON_TEXTURE:
        used = 9;
        if (w->nbox) return -EINVAL;
        if (texture_policy(m, a, payload)) return -EPERM;
        break;
    case DRM_RADEON_STIPPLE:
        if (w->nbox || payload != 32 * sizeof(u32)) return -EINVAL;
        break;
    case DRM_RADEON_GETPARAM:
        used = 1;
        if (w->nbox || payload) return -EINVAL;
        break;
    case DRM_RADEON_SETPARAM:
        used = 3;
        /* Only the client parameter; the others reconfigure the device. */
        if (w->nbox || payload || a[0] != RADEON_SETPARAM_FB_LOCATION) return -EPERM;
        break;
    case DRM_RADEON_ALLOC:
        used = 3;
        if (w->nbox || payload || a[0] != RADEON_MEM_REGION_GART) return -EPERM;
        break;
    case DRM_RADEON_FREE:
        used = 2;
        if (w->nbox || payload || a[0] != RADEON_MEM_REGION_GART) return -EPERM;
        break;
    case DRM_RADEON_IRQ_WAIT:
        used = 1;
        if (w->nbox || payload) return -EINVAL;
        break;
    case DRM_RADEON_IRQ_EMIT:
    case DRM_RADEON_CP_IDLE:
        if (w->nbox || payload) return -EINVAL;
        break;
    case CM_RADEON_GART_WRITE:
        used = 1;
        if (w->nbox || !payload || a[0] > RADEON_MESA_HEAP_BYTES || payload > RADEON_MESA_HEAP_BYTES - a[0])
            return -EINVAL;
        break;
    case DRM_RADEON_FLIP:
        /* fx-legacydrm round 5 (L.10): only a client laid out for it;
         * radeonPageFlip names its drawable's box, which the flip ignores. */
        if (!m->config.flip) return -EOPNOTSUPP;
        if (w->nbox > 1 || payload) return -EINVAL;
        break;
    default:
        return -EOPNOTSUPP; /* INDIRECT, VERTEX(2), INDICES, CP_* lifecycle, surfaces */
    }
    for (unsigned i = used; i < 10; i++) if (a[i]) return -EINVAL;
    return 0;
}

/* fx-legacydrm round 5 (design L.9): the asynchronous transport (host
 * queue/ages). Its scratch registers are the hardware's: the verifier's
 * register file holds a snapshot of SCRATCH_REG0-3 (GET_SCRATCH reads it:
 * the writeback test fails on the private file), refreshed outside the port
 * section before a command, while a command waits, and for the reply. */
static int async_transport(const struct radeon_mesa *m) { return m->host.queue && m->host.ages; }

static int snapshot(struct radeon_mesa *m, unsigned reg, uint32_t target)
{
    uint32_t s[4];
    int e = m->host.ages(m->host.ctx, s, reg, target);
    if (e) return e;
    for (unsigned i = 0; i < 4; i++) m->regs[RADEON_SCRATCH_REG0 / 4 + i] = s[i];
    return 0;
}

/* radeon_freelist_get (radeon_cp.c) takes a buffer never handed out, or a
 * pending one whose age the hardware's LAST_DISPATCH passed, in one pass
 * here (the verifier's usec_timeout is 1, and it runs inside the port
 * section, where nothing may wait). Its loop of usec_timeout passes is this
 * wait, before the section: for the oldest pending age, bounded by the
 * host. The original pass then picks the buffer. */
static int buffer_wait(struct radeon_mesa *m)
{
    for (;;) {
        uint32_t done = m->regs[RADEON_LAST_DISPATCH_REG / 4], oldest = 0;
        int pending = 0;
        for (unsigned i = 0; i < RADEON_MESA_BUFFERS; i++) {
            struct drm_buf *b = &m->buffers[i];
            if (!b->file_priv || (b->pending && m->buf_priv[i].age <= done)) return 0;
            if (b->pending && (!pending || m->buf_priv[i].age < oldest)) { oldest = m->buf_priv[i].age; pending = 1; }
        }
        if (!pending) return 0;   /* the original pass answers (-EAGAIN) */
        m->async_stats.buffer_waits++;
        int e = snapshot(m, 1, oldest);
        if (e) return e;
    }
}

static void scratch_after(struct radeon_mesa *m, struct radeon_mesa_result *r)
{
    drm_radeon_private_t *p = m->dev.dev_private;
    struct drm_radeon_master_private *mp = m->master.driver_priv;
    if (!async_transport(m)) {
        /* Synchronous transport: everything staged has completed, so the
         * scratch registers hold what the original ages wrote. */
        m->regs[RADEON_LAST_FRAME_REG / 4] = mp->sarea_priv->last_frame;
        m->regs[RADEON_LAST_DISPATCH_REG / 4] = mp->sarea_priv->last_dispatch;
        m->regs[RADEON_LAST_CLEAR_REG / 4] = mp->sarea_priv->last_clear;
        m->regs[RADEON_LAST_SWI_REG / 4] = (uint32_t)atomic_read(&p->swi_emitted);
    } else (void)snapshot(m, RADEON_MESA_NO_WAIT, 0);   /* a failed read keeps the last snapshot */
    for (unsigned i = 0; i < 4; i++) r->scratch[i] = m->regs[RADEON_SCRATCH_REG0 / 4 + i];
    r->sarea[0] = mp->sarea_priv->last_frame;
    r->sarea[1] = mp->sarea_priv->last_dispatch;
    r->sarea[2] = mp->sarea_priv->last_clear;
}

static void ages_before(const struct radeon_mesa *m, uint32_t *ages)
{
    for (unsigned i = 0; i < RADEON_MESA_BUFFERS; i++) ages[i] = m->buf_priv[i].age;
}

static int submit_staged(struct radeon_mesa *m, const uint32_t *ages)
{
    drm_radeon_private_t *p = m->dev.dev_private;
    struct radeon_mesa_dma dma[RADEON_MESA_BUFFERS];
    unsigned ndma = 0;
    for (unsigned i = 0; i < RADEON_MESA_BUFFERS; i++) {
        struct drm_buf *b = &m->buffers[i];
        /* radeon_cp_discard_buffer ages a buffer and clears buf->used: one
         * aged by this request is copied whole (its blit reads up to 64 KiB). */
        if (b->pending && m->buf_priv[i].age != ages[i]) {
            dma[ndma++] = (struct radeon_mesa_dma){RADEON_MESA_BUFFERS_OFFSET + i * RADEON_MESA_BUFFER_BYTES,
                m->window + (RADEON_MESA_BUFFERS_OFFSET - RADEON_MESA_RPTR_OFFSET) + i * RADEON_MESA_BUFFER_BYTES,
                RADEON_MESA_BUFFER_BYTES};
        }
    }
    unsigned words = p->ring.tail;
    if (!words && !ndma) return 0;
    m->stats.submissions++;
    m->stats.words += words;
    if (async_transport(m)) {
        m->async_stats.queued++;
        return m->host.queue(m->host.ctx, m->staging, words, dma, ndma);
    }
    return m->host.submit(m->host.ctx, m->staging, words, dma, ndma);
}

static void reset_staging(struct radeon_mesa *m)
{
    drm_radeon_private_t *p = m->dev.dev_private;
    p->ring.tail = 0;
    p->ring.space = p->ring.size;
    m->regs[RADEON_CP_RB_RPTR / 4] = 0;
    m->regs[RADEON_CP_RB_WPTR / 4] = 0;
    m->port.wptr_last = 0;
    m->port.wrapped = 0;
}

/* fx-q3cpu round 5: CONTROL_REF's command buffer, read once from the
 * caller to the pages radeon_cp_cmdbuf's drm_buffer_alloc takes next from
 * the arena: its zeroed header (struct drm_buffer and the page table) at
 * offset 0, then one PAGE_SIZE allocation per page, each a multiple of 16
 * bytes, so contiguous (drm_buffer.c 44-79, port.c ciuki_radeon_kmalloc).
 * The CiukiOS policy then checks that copy and drm_buffer_copy_from_user
 * (radeon_state.c 2897) finds source = destination (port.c); Linux takes the
 * same single copy there. Should the slots ever differ, the copy is from
 * this kernel copy, never the caller's memory again. */
static const unsigned char *stage_cmdbuf(struct radeon_mesa *m, uint32_t address, uint32_t bytes,
                                         const struct radeon_mesa_user *user, int *e)
{
    uint32_t pages = bytes / PAGE_SIZE + 1;
    uint32_t at = ((uint32_t)(sizeof(struct drm_buffer) + pages * sizeof(char *)) + 15u) & ~15u;
    *e = at + bytes > CIUKI_RADEON_ARENA_BYTES ? -EINVAL :
         user->read(user->ctx, m->port.arena + at, address, bytes) ? -EFAULT : 0;
    return *e ? NULL : m->port.arena + at;
}

/* payload: the payload in kernel memory (inline CONTROL, or CONTROL_REF's
 * staged command buffer or GART bytes); upayload: CONTROL_REF's caller
 * address of the payload for the commands whose payload upstream copies
 * itself (CLEAR, TEXTURE, STIPPLE). */
static int control_run(struct radeon_mesa *m, unsigned cmd, const struct cm_radeon_wire *w,
                       const unsigned char *payload, uint32_t upayload, const struct radeon_mesa_user *user,
                       struct radeon_mesa_result *r)
{
    memset(r, 0, sizeof(*r));
    int e = preflight(m, cmd, w, cmd == DRM_RADEON_CMDBUF ? payload : NULL);
    if (e) { m->stats.rejected++; return e; }
    if (user && cmd != DRM_RADEON_CMDBUF && cmd != CM_RADEON_GART_WRITE)
        payload = (const unsigned char *)(uintptr_t)upayload;
    const uint32_t *a = w->argument;
    struct drm_device *dev = &m->dev;
    drm_radeon_private_t *p = dev->dev_private;
    struct drm_radeon_master_private *mp = m->master.driver_priv;
    drm_radeon_sarea_t *sarea = mp->sarea_priv;
    uint32_t ages[RADEON_MESA_BUFFERS];
    ages_before(m, ages);
    if (async_transport(m)) {
        /* fx-legacydrm round 5: the hardware's ages for this command
         * (GETPARAM LAST_*), a free DMA buffer for TEXTURE, and IRQ_WAIT's
         * sleep on the transport (the original radeon_irq_wait then runs on
         * the snapshot, condition met, or -EBUSY as upstream after 3 s). */
        e = snapshot(m, RADEON_MESA_NO_WAIT, 0);
        if (!e && cmd == DRM_RADEON_TEXTURE) e = buffer_wait(m);
        if (!e && cmd == DRM_RADEON_IRQ_WAIT) { m->async_stats.irq_waits++; e = snapshot(m, 3, a[0]); }
        if (e) { m->stats.rejected++; return e; }
    }
    if (cmd == CM_RADEON_GART_WRITE) {
        /* fx-q3cpu round 6: CONTROL_REF without a staged copy reads the
         * caller's range straight into the heap (the one copy). */
        e = user && !payload ? m->host.gart_write_user(m->host.ctx, a[0], user, upayload, w->payload_bytes) :
            m->host.gart_write(m->host.ctx, a[0], payload, w->payload_bytes);
        if (e) { m->stats.rejected++; return e; }
        m->stats.gart_bytes += w->payload_bytes;
        scratch_after(m, r);
        return 0;
    }
    if (cmd == DRM_RADEON_CP_IDLE) {
        e = m->host.idle(m->host.ctx);
        if (!e) scratch_after(m, r);
        return e;
    }
    reset_staging(m);
    ciuki_radeon_enter(&m->port);
    if (user && payload == (const unsigned char *)(uintptr_t)upayload) {
        m->port.user = user;
        m->port.user_window = (struct ciuki_radeon_window){payload, w->payload_bytes, 0};
    } else ciuki_radeon_window(payload, w->payload_bytes, 0);
    ciuki_radeon_window(&m->out, sizeof(m->out), 1);
    m->out.value = 0;
    /* The shared SAREA of Linux: the client's boxes for CLEAR and SWAP. */
    sarea->nbox = w->nbox;
    for (unsigned i = 0; i < w->nbox; i++)
        sarea->boxes[i] = (struct drm_clip_rect){w->boxes[i].x1, w->boxes[i].y1, w->boxes[i].x2, w->boxes[i].y2};
    /* fx-legacydrm round 5 (L.10): a flip client's page is the module's own
     * (radeon_cp_dispatch_flip toggles it; clear and swap read it). */
    if (!m->config.flip) sarea->pfCurrentPage = 0;
    switch (cmd) {
    case DRM_RADEON_CMDBUF: {
        struct drm_clip_rect drawable = {0, 0, (unsigned short)m->config.width, (unsigned short)m->config.height};
        struct drm_clip_rect boxes[1];
        ciuki_radeon_window(boxes, sizeof(boxes), 0);
        if (w->nbox) boxes[0] = sarea->boxes[0];
        /* Bound unclipped PACKET3 draws by the drawable: the original
         * clip emitter, once, ahead of the client stream. */
        radeon_emit_clip_rect(p, &drawable);
        drm_radeon_kcmd_buffer_t k = {.bufsz = (int)w->payload_bytes, .buffer = (struct drm_buffer *)(uintptr_t)payload,
                                      .nbox = (int)w->nbox, .boxes = boxes};
        m->port.arena_on = 1;
        e = radeon_cp_cmdbuf(dev, &k, &m->file);
        m->port.arena_on = 0;
        if (!e) m->stats.draws++;
        break;
    }
    case DRM_RADEON_CLEAR: {
        drm_radeon_clear_t clear = {.flags = a[0], .clear_color = a[1], .clear_depth = a[2], .color_mask = a[3],
                                    .depth_mask = a[4], .depth_boxes = (drm_radeon_clear_rect_t *)(uintptr_t)payload};
        e = radeon_cp_clear(dev, &clear, &m->file);
        break;
    }
    case DRM_RADEON_SWAP:
        e = radeon_cp_swap(dev, NULL, &m->file);
        break;
    case DRM_RADEON_FLIP:
        /* The original radeon_cp_flip: radeon_do_init_pageflip at the first
         * (the flip latch added to CRTC_OFFSET_CNTL in the ring), then
         * radeon_cp_dispatch_flip (CRTC_OFFSET of the other plane after
         * WAIT_UNTIL_3D_IDLE, the frame age). */
        m->scanout_owed = 1;
        e = radeon_cp_flip(dev, NULL, &m->file);
        break;
    case DRM_RADEON_TEXTURE: {
        m->out.image = (drm_radeon_tex_image_t){.x = a[5], .y = a[6], .width = a[7], .height = a[8], .data = payload};
        drm_radeon_texture_t tex = {.offset = a[0], .pitch = (int)a[1], .format = (int)a[2], .width = (int)a[3],
                                    .height = (int)a[4], .image = &m->out.image};
        e = radeon_cp_texture(dev, &tex, &m->file);
        if (!e) m->stats.texture_bytes += w->payload_bytes;
        break;
    }
    case DRM_RADEON_STIPPLE: {
        drm_radeon_stipple_t stipple = {.mask = (unsigned int *)(uintptr_t)payload};
        e = radeon_cp_stipple(dev, &stipple, &m->file);
        break;
    }
    case DRM_RADEON_GETPARAM: {
        drm_radeon_getparam_t g = {.param = (int)a[0], .value = &m->out.value};
        e = radeon_cp_getparam(dev, &g, &m->file);
        break;
    }
    case DRM_RADEON_SETPARAM: {
        drm_radeon_setparam_t s = {.param = a[0], .value = (int64_t)((uint64_t)a[1] | (uint64_t)a[2] << 32)};
        e = radeon_cp_setparam(dev, &s, &m->file);
        break;
    }
    case DRM_RADEON_ALLOC: {
        drm_radeon_mem_alloc_t al = {.region = (int)a[0], .alignment = (int)a[1], .size = (int)a[2],
                                     .region_offset = &m->out.value};
        e = radeon_mem_alloc(dev, &al, &m->file);
        break;
    }
    case DRM_RADEON_FREE: {
        drm_radeon_mem_free_t fr = {.region = (int)a[0], .region_offset = (int)a[1]};
        e = radeon_mem_free(dev, &fr, &m->file);
        break;
    }
    case DRM_RADEON_IRQ_EMIT: {
        drm_radeon_irq_emit_t emit = {.irq_seq = &m->out.value};
        e = radeon_irq_emit(dev, &emit, &m->file);
        break;
    }
    case DRM_RADEON_IRQ_WAIT: {
        drm_radeon_irq_wait_t wait = {.irq_seq = (int)a[0]};
        e = radeon_irq_wait(dev, &wait, &m->file);
        break;
    }
    }
    if (!e && (m->port.fault || m->port.wrapped)) e = m->port.wrapped ? -ENOSPC : -EFAULT;
    ciuki_radeon_leave();
    if (!e) e = submit_staged(m, ages);
    if (e) {
        m->stats.rejected++;
        /* Nothing staged was submitted: forget the staged ages too. */
        return e;
    }
    r->value = (uint32_t)m->out.value;
    scratch_after(m, r);
    return 0;
}

int radeon_mesa_control(struct radeon_mesa *m, unsigned cmd, const void *data, uint32_t bytes,
                        struct radeon_mesa_result *r)
{
    if (!m || !data || ((uintptr_t)data & 3u) || !r) return -EINVAL;
    const struct cm_radeon_wire *w = data;
    if (bytes < sizeof(*w) || w->payload_bytes != bytes - sizeof(*w)) {
        memset(r, 0, sizeof(*r)); m->stats.rejected++; return -EINVAL;
    }
    return control_run(m, cmd, w, (const unsigned char *)(w + 1), 0, NULL, r);
}

/* fx-q3cpu round 5 (lead decision 2026-11-21 23:40 item 1): CONTROL_REF.
 * Linux v4.4 radeon_state.c copies a command buffer once (radeon_cp_cmdbuf
 * 2894-2899, drm_buffer), the texture rows once into the DMA buffer
 * (radeon_cp_dispatch_texture, copy_from_user), the stipple mask and the
 * depth boxes once (radeon_cp_stipple, radeon_cp_clear); here those are the
 * only copies of the caller's bytes, instead of the transport's copy of the
 * whole record followed by the same upstream copies. */
int radeon_mesa_control_ref(struct radeon_mesa *m, unsigned cmd, const void *argument, uint32_t argument_bytes,
                            uint32_t data_address, uint32_t data_bytes, const struct radeon_mesa_user *user,
                            struct radeon_mesa_result *r)
{
    if (!m || !argument || ((uintptr_t)argument & 3u) || argument_bytes != sizeof(struct cm_radeon_wire) ||
        !user || !user->read || !r) return -EINVAL;
    const struct cm_radeon_wire *w = argument;
    memset(r, 0, sizeof(*r));
    if (w->payload_bytes != data_bytes || data_bytes > CM_RADEON_PAYLOAD_MAX || (data_bytes && !data_address)) {
        m->stats.rejected++; return -EINVAL;
    }
    const unsigned char *payload = NULL;
    int e = 0;
    if (data_bytes && cmd == DRM_RADEON_CMDBUF) payload = stage_cmdbuf(m, data_address, data_bytes, user, &e);
    else if (data_bytes && cmd == CM_RADEON_GART_WRITE && !m->host.gart_write_user)
        e = user->read(user->ctx, m->port.arena, data_address, data_bytes) ? -EFAULT : 0, payload = m->port.arena;
    if (e) { m->stats.rejected++; return e; }
    return control_run(m, cmd, w, payload, data_address, user, r);
}

int radeon_mesa_present(struct radeon_mesa *m, uint32_t scanout, uint32_t pitch)
{
    /* fx-legacydrm round 5: a flipping client presents by flipping. */
    if (!m || m->scanout_owed || (pitch & 63u) || !pitch || pitch > 16384 || (scanout & 1023u)) return -EINVAL;
    drm_radeon_private_t *p = m->dev.dev_private;
    struct drm_radeon_master_private *mp = m->master.driver_priv;
    drm_radeon_sarea_t *sarea = mp->sarea_priv;
    uint32_t front = p->front_pitch_offset, back = p->back_pitch_offset;
    uint32_t ages[RADEON_MESA_BUFFERS];
    ages_before(m, ages);
    reset_staging(m);
    ciuki_radeon_enter(&m->port);
    sarea->nbox = 1;
    sarea->boxes[0] = (struct drm_clip_rect){0, 0, (unsigned short)m->config.width, (unsigned short)m->config.height};
    sarea->pfCurrentPage = 0;
    /* The original swap: its "back" is the private front buffer and its
     * "front" the leased scanout, the only place a client frame becomes
     * visible. */
    p->back_pitch_offset = front;
    p->front_pitch_offset = ((pitch / 64u) << 22) | ((m->fb_base + scanout) >> 10);
    radeon_cp_dispatch_swap(&m->dev, &m->master);
    {
        drm_radeon_private_t *dev_priv = p;
        COMMIT_RING();
    }
    p->front_pitch_offset = front;
    p->back_pitch_offset = back;
    int e = m->port.wrapped ? -ENOSPC : 0;
    ciuki_radeon_leave();
    if (!e) e = submit_staged(m, ages);
    /* fx-legacydrm round 5 (L.8.1): PRESENT waits for its own swap (the
     * hardware's LAST_FRAME reaches the frame it dispatched), so nothing a
     * parked claim queued writes the scanout. */
    if (!e && async_transport(m)) {
        m->async_stats.frame_waits++;
        e = snapshot(m, 0, sarea->last_frame);
    }
    return e;
}

/* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW, the windowed swap.
 * Linux v4.4 radeon_state.c radeon_cp_dispatch_swap (the vendored
 * third_party/linux-dri1-drm/radeon/radeon_state.c 1373-1449) waits for the
 * 3D stream, then per SAREA cliprect programs DP_GUI_MASTER_CNTL,
 * SRC_PITCH_OFFSET/DST_PITCH_OFFSET and SRC_X_Y/DST_X_Y/DST_WIDTH_HEIGHT
 * (one PACKET0 run each), then the frame age and the 2D idle wait. Upstream's
 * back and front share coordinates; here the source is the client's private
 * plane at card offset `plane` (its front or back pitch/offset word, as the
 * original init derived them) and the destination the leased scanout (card
 * offset, pitch in bytes, as radeon_mesa_present), so each rectangle rect[i]
 * = {sx, sy, dx, dy, w, h} gives SRC_X_Y and DST_X_Y their own corner. The
 * same words otherwise, the frame counted as present counts it, and on the
 * asynchronous transport PRESENT_WINDOW waits for its own frame as PRESENT
 * does (nothing queued writes the scanout after it returns). count 0 submits
 * nothing. -EINVAL before any staging for a plane, scanout or rectangle the
 * packets cannot address or that leaves the plane. */
int radeon_mesa_present_rects(struct radeon_mesa *m, uint32_t scanout, uint32_t pitch, uint32_t plane,
                              const uint32_t (*rect)[6], unsigned count)
{
    if (!m || m->scanout_owed || (!rect && count) || count > RADEON_MESA_WINDOW_RECTS || (pitch & 63u) || !pitch ||
        pitch > 16384 || (scanout & 1023u) || (plane != m->config.front && plane != m->config.back)) return -EINVAL;
    const struct radeon_mesa_config *c = &m->config;
    uint32_t cpp = c->color_bits / 8;
    for (unsigned i = 0; i < count; i++) {
        const uint32_t *r = rect[i];
        if (!r[4] || !r[5] || r[0] > c->width || r[4] > c->width - r[0] || r[1] > c->height || r[5] > c->height - r[1] ||
            r[2] > pitch / cpp || r[4] > pitch / cpp - r[2] || r[3] > 0x3fffu || r[5] > 0x3fffu - r[3]) return -EINVAL;
    }
    if (!count) return 0;
    drm_radeon_private_t *dev_priv = m->dev.dev_private;
    struct drm_radeon_master_private *mp = m->master.driver_priv;
    drm_radeon_sarea_t *sarea = mp->sarea_priv;
    uint32_t source = plane == c->back ? dev_priv->back_pitch_offset : dev_priv->front_pitch_offset;
    uint32_t dest = ((pitch / 64u) << 22) | ((m->fb_base + scanout) >> 10);
    uint32_t ages[RADEON_MESA_BUFFERS];
    ages_before(m, ages);
    reset_staging(m);
    ciuki_radeon_enter(&m->port);
    {
        RING_LOCALS;
        BEGIN_RING(2);
        RADEON_WAIT_UNTIL_3D_IDLE();
        ADVANCE_RING();
        for (unsigned i = 0; i < count; i++) {
            const uint32_t *r = rect[i];
            BEGIN_RING(9);
            OUT_RING(CP_PACKET0(RADEON_DP_GUI_MASTER_CNTL, 0));
            OUT_RING(RADEON_GMC_SRC_PITCH_OFFSET_CNTL |
                     RADEON_GMC_DST_PITCH_OFFSET_CNTL |
                     RADEON_GMC_BRUSH_NONE |
                     (dev_priv->color_fmt << 8) |
                     RADEON_GMC_SRC_DATATYPE_COLOR |
                     RADEON_ROP3_S |
                     RADEON_DP_SRC_SOURCE_MEMORY |
                     RADEON_GMC_CLR_CMP_CNTL_DIS | RADEON_GMC_WR_MSK_DIS);
            OUT_RING(CP_PACKET0(RADEON_SRC_PITCH_OFFSET, 1));
            OUT_RING(source);
            OUT_RING(dest);
            OUT_RING(CP_PACKET0(RADEON_SRC_X_Y, 2));
            OUT_RING((r[0] << 16) | r[1]);
            OUT_RING((r[2] << 16) | r[3]);
            OUT_RING((r[4] << 16) | r[5]);
            ADVANCE_RING();
        }
        sarea->last_frame++;
        BEGIN_RING(4);
        RADEON_FRAME_AGE(sarea->last_frame);
        RADEON_WAIT_UNTIL_2D_IDLE();
        ADVANCE_RING();
        COMMIT_RING();
    }
    int e = m->port.wrapped ? -ENOSPC : 0;
    ciuki_radeon_leave();
    if (!e) e = submit_staged(m, ages);
    if (!e && async_transport(m)) {
        m->async_stats.frame_waits++;
        e = snapshot(m, 0, sarea->last_frame);
    }
    return e;
}

int radeon_mesa_flipping(const struct radeon_mesa *m) { return m && m->scanout_owed; }

int radeon_mesa_shown(const struct radeon_mesa *m, uint32_t *offset, uint32_t *frame)
{
    if (!m || !offset || !frame || !m->scanout_owed) return 0;
    const drm_radeon_private_t *p = m->dev.dev_private;
    const struct drm_radeon_master_private *mp = m->master.driver_priv;
    if (!p || !p->page_flipping || !mp || !mp->sarea_priv) return 0;
    *offset = mp->sarea_priv->pfCurrentPage ? p->back_offset : p->front_offset;
    *frame = mp->sarea_priv->last_frame;
    return 1;
}

/* fx-legacydrm round 5 (L.10; round 3 decision 2: the revoke restores the
 * console offset before the heap returns). Linux v4.4 flips back to page 0
 * in radeon_master_destroy (radeon_cp.c 2159-2161: radeon_cp_dispatch_flip
 * when pfCurrentPage != 0) and clears page_flipping in
 * radeon_driver_preclose (radeon_state.c 3185-3189); X's front buffer, which
 * page 0 shows, is the console there. Here page 0 is the client's private
 * front plane: after the flip-back ran and the engine is idle, the owner
 * writes the console's scanout back (host.scanout_home), also when an
 * earlier step failed (best effort; the error stands, the caller keeps the
 * heap). A later call retries what remains. */
int radeon_mesa_flip_cleanup(struct radeon_mesa *m)
{
    if (!m) return -EINVAL;
    if (!m->scanout_owed) return 0;
    drm_radeon_private_t *p = m->dev.dev_private;
    struct drm_radeon_master_private *mp = m->master.driver_priv;
    int e = 0;
    if (mp->sarea_priv->pfCurrentPage != 0) {
        uint32_t ages[RADEON_MESA_BUFFERS];
        ages_before(m, ages);
        reset_staging(m);
        ciuki_radeon_enter(&m->port);
        radeon_cp_dispatch_flip(&m->dev, &m->master);
        {
            drm_radeon_private_t *dev_priv = p;
            COMMIT_RING();
        }
        e = m->port.wrapped ? -ENOSPC : 0;
        ciuki_radeon_leave();
        if (!e) e = submit_staged(m, ages);
    }
    if (!e) e = m->host.idle(m->host.ctx);
    int home = m->host.scanout_home ? m->host.scanout_home(m->host.ctx) : -EOPNOTSUPP;
    if (!e) e = home;
    if (e) { m->stats.rejected++; return e; }
    p->page_flipping = 0;
    m->scanout_owed = 0;
    return 0;
}

int radeon_mesa_transfer(struct radeon_mesa *m, uint32_t plane, uint32_t at, void *data, uint32_t bytes, int write)
{
    if (!m || !m->host.memory || (bytes && !data)) return -EINVAL;
    const struct radeon_mesa_config *c = &m->config;
    uint32_t rows = (c->height + 15u) & ~15u, base, limit;
    switch (plane) {
    case 1: base = c->texture; limit = c->texture_bytes; break;              /* CIUKI_DRM_TEXTURE */
    case 2: base = c->front; limit = c->color_pitch * rows; break;           /* CIUKI_DRM_FRONT */
    case 3: base = c->back; limit = c->color_pitch * rows; break;            /* CIUKI_DRM_BACK */
    case 4: base = c->depth; limit = c->depth_pitch * rows; break;           /* CIUKI_DRM_DEPTH */
    default: return -EINVAL;
    }
    if (bytes > limit || at > limit - bytes) return -EINVAL;
    int e = m->host.idle(m->host.ctx);
    return e ? e : m->host.memory(m->host.ctx, base + at, data, bytes, write);
}

void radeon_mesa_get_async_stats(const struct radeon_mesa *m, struct radeon_mesa_async_stats *s)
{
    *s = m->async_stats;
}

void radeon_mesa_get_stats(const struct radeon_mesa *m, struct radeon_mesa_stats *s)
{
    *s = m->stats;
    s->staged_bytes = m->port.staged_bytes;
}
