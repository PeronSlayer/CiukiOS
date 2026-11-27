/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5) Mach64: the Linux DRM services of include/ciuki_mach64_linux.h
 * and the client instance of the unmodified drm.git mach64 module
 * (libdrm-2.4.14 shared-core: mach64_dma.c, mach64_state.c, mach64_irq.c,
 * compiled as their own units). The module runs as Linux runs it when the
 * X.Org DDX requests DMAMode "mmio" on a PCI board (xf86-video-mach64 6.9.6
 * atidri.c ATIDRIPciInit/ATIDRIKernelInit): is_pci, a 16 KiB descriptor ring
 * and 16 KiB DMA buffers in private RAM, and the pseudo-DMA dispatcher
 * (mach64_do_dispatch_pseudo_dma) feeding the queued buffers to the engine
 * through MMIO with the original FIFO/idle waits.
 *
 * Ciuki policy around the original code (docs/validation/fx-mesamach64.md):
 * the copied wire record is checked completely before the module runs
 * (the module itself verifies only the vertex register stream): colour,
 * depth and texture addresses must be the client's own private extents,
 * blits must land inside its texture extent, clip rectangles inside its
 * drawable; every submission re-emits the complete context because the 2D
 * owner restores its own registers after each one; register writes outside
 * the module's pseudo-DMA register set are refused (no CRTC, PLL, LCD,
 * clock, memory-controller or interrupt register is ever written by a
 * client instance). fx-legacydrm: the owner's separate device instance
 * (mach64_mesa_irq_*, end of file) runs the original mach64_irq.c on the
 * shared DRI1 core; CRTC_INT_CNTL is the one register it writes.
 * fx-legacydrm round 6 (docs/design/mesa-drm-port.md L.12.4): with the
 * host's pinned DMA memory the instance requests the DDX's default
 * MACH64_MODE_DMA_ASYNC (aticonfig.c 375): the descriptor ring and the
 * buffers carry real bus addresses, the module's own mach64_bm_dma_test
 * decides (its failure falls back to pseudo-DMA, upstream), requests then
 * return while the bus master runs and the owner's release ends the run
 * (mach64_mesa_release). Because the chip then executes the buffers itself,
 * preflight checks every register of every run of a VERTEX payload against
 * upstream's own setup-engine set (copy_from_user_vertex checks only the
 * first register of a run, which writes count consecutive registers). */
#include <stdarg.h>
#include <stddef.h>
#if __STDC_HOSTED__
#include <stdio.h> /* host tests only */
#define mach64_vformat vsnprintf
#else
int kvsnprintf(char *, size_t, const char *, va_list);
#define mach64_vformat kvsnprintf
#endif
/* Relative paths: the unit also preprocesses without the recipe's -I list
 * (tests/host/test_display_driver_model.py scans every video source). */
#include "include/drmP.h"
#include "include/drm.h"
#include "../../../../../../third_party/linux-dri1-drm/mach64/mach64_drm.h"
#include "../../../../../../third_party/linux-dri1-drm/mach64/mach64_drv.h"
#include "mach64_mesa.h"
#include "../../../../../../sdk/mesa/drivers/mach64/wire.h"

#define CIUKI_DRM_TEXTURE 1u /* ciuki/abi.h attachment planes */
#define CIUKI_DRM_FRONT 2u
#define CIUKI_DRM_BACK 3u
#define CIUKI_DRM_DEPTH 4u
/* Private map tokens (drm_mach64_init_t *_offset fields). */
enum { TOKEN_SAREA = 1, TOKEN_FB, TOKEN_MMIO, TOKEN_RING, MAPS = 4 };
/* Private tags standing in for the DMA buffers' bus addresses: in pseudo-DMA
 * mode they are only matched against the descriptors in the private ring
 * (mach64_do_dispatch_pseudo_dma) and never reach the chip. The ring's own
 * "bus address" is zero: the module writes it to BM_GUI_TABLE_CMD, which is
 * inert while BUS_CNTL.BUS_MASTER_DIS is set (MMIO mode sets it). A
 * bus-master instance (fx-legacydrm round 6) uses the host's real bus
 * addresses instead. */
#define BUFFER_TAG 0x00100000u
/* atidri.c 762-777: the ring is a 16 KiB DRM_CONSISTENT map, which the DRM
 * allocates aligned to its size (BM_GUI_TABLE_CMD takes it with
 * CIRCULAR_BUF_SIZE_16KB). */
#define RING_ALIGN MACH64_MESA_RING_BYTES

struct ciuki_mach64_port { struct mach64_mesa *instance; };
struct private_sarea { struct drm_hw_lock lock; drm_mach64_sarea_t mach64; };
struct mach64_mesa {
    struct mach64_mesa_host host;
    struct mach64_mesa_config config;
    struct mach64_mesa_stats stats;
    struct ciuki_mach64_port port;
    struct drm_device dev;
    struct drm_file file;
    struct drm_device_dma dma;
    struct drm_buf buffers[MACH64_MESA_BUFFERS];
    struct drm_buf *buflist[MACH64_MESA_BUFFERS];
    drm_local_map_t maps[MAPS];
    struct private_sarea *sarea;
    uint32_t *ring;
    unsigned char *buffer_ram;
    const unsigned char *window;
    unsigned long window_bytes;
    int value;
    int error, initialized;
    /* Cut-off: once a call has failed (refused write, all-ones status, the
     * delay budget spent) nothing more reaches the chip; reads come from
     * this benign shadow so the module's nested polling loops unwind at
     * once instead of multiplying their 1 s timeouts. */
    uint32_t budget_us, table;
    /* fx-legacydrm round 6 (L.12.4): DMA_ASYNC requested (the host's DMA
     * memory backs the ring and the buffers at these bus addresses), and
     * the DMA memory still owned (a create that may have left the bus
     * master running keeps it). */
    int bm_requested;
    uint32_t ring_bus, buffers_bus;
    /* fx-legacydrm: irq_device marks the owner's device instance (no ring,
     * no buffers, no ioctl: only drm_mach64_private_t's mmio and
     * vbl_received for the original mach64_irq.c); its one writable register
     * is CRTC_INT_CNTL, read and written from the IRQ callback too.
     * irq_line is the device's installed line a client reports in
     * MACH64_PARAM_IRQ_NR. */
    int irq_device;
    unsigned irq_line;
};
/* The module's waits are usec_timeout (1 s) each; one call may spend up to
 * three of them (an idle wait, the engine reset and the ring idle) before
 * the port ends it. */
#define CALL_BUDGET_US 3000000u

static struct mach64_mesa *current;
static void enter(struct mach64_mesa *m) { current = m; m->error = 0; m->window = NULL; m->window_bytes = 0; m->budget_us = CALL_BUDGET_US; }
static void leave(void) { if (current) { current->window = NULL; current->window_bytes = 0; } current = NULL; }

uint32_t mach64_mesa_resident_bytes(void)
{
    return (uint32_t)sizeof(struct mach64_mesa) + sizeof(struct private_sarea) + MACH64_MESA_RING_BYTES +
        MACH64_MESA_BUFFERS * MACH64_MESA_BUFFER_BYTES + MACH64_MESA_BUFFER_BYTES /* copy_from_user_vertex */ +
        MACH64_MESA_BUFFERS * 64u /* freelist entries */ + sizeof(drm_mach64_private_t) + 4096u;
}

/* ---- Linux services ------------------------------------------------------ */
void *ciuki_mach64_alloc(size_t n)
{
    struct mach64_mesa *m = current;
    return m && n ? m->host.alloc(m->host.ctx, n) : NULL;
}
void ciuki_mach64_free(void *p)
{
    struct mach64_mesa *m = current;
    if (m && p) m->host.free(m->host.ctx, p);
}
/* copy_from_user: only the current copied payload is "user memory". */
int ciuki_mach64_copy_from(void *to, const void *from, unsigned long n)
{
    struct mach64_mesa *m = current;
    const unsigned char *p = from;
    if (!m || !to || !p || !m->window || p < m->window || n > m->window_bytes ||
        (unsigned long)(p - m->window) > m->window_bytes - n) return 1;
    memcpy(to, p, n);
    return 0;
}
int ciuki_mach64_copy_to(void *to, const void *from, unsigned long n)
{
    struct mach64_mesa *m = current;
    if (!m || to != (void *)&m->value || n != sizeof(m->value)) return 1;
    memcpy(to, from, n);
    return 0;
}
/* mach64_bm_dma_test's 4 KiB data page (drm_pci_alloc): the host's pinned
 * DMA memory, freed by the test itself (drm_pci_free) after its idle wait or
 * the engine reset that kills the transfer. */
drm_dma_handle_t *ciuki_mach64_pci_alloc(struct drm_device *dev, size_t size, size_t align, unsigned long maxaddr)
{
    struct mach64_mesa *m = current;
    (void)dev; (void)maxaddr;
    if (!m || !m->bm_requested || !m->host.dma_alloc || !size || size > 4096u || align > 4096u) return NULL;
    drm_dma_handle_t *h = m->host.alloc(m->host.ctx, sizeof(*h));
    if (!h) return NULL;
    uint32_t bus = 0;
    h->vaddr = m->host.dma_alloc(m->host.ctx, 4096u, 4096u, &bus);
    if (!h->vaddr) { m->host.free(m->host.ctx, h); return NULL; }
    h->busaddr = bus; h->size = size;
    memset(h->vaddr, 0, 4096u);
    return h;
}
void ciuki_mach64_pci_free(struct drm_device *dev, drm_dma_handle_t *h)
{
    struct mach64_mesa *m = current;
    (void)dev;
    if (!m || !h) return;
    m->host.dma_free(m->host.ctx, h->vaddr, 4096u, h->busaddr);
    m->host.free(m->host.ctx, h);
}
void ciuki_mach64_udelay(unsigned us)
{
    struct mach64_mesa *m = current;
    if (!m || m->error) return;
    if (us >= m->budget_us) { m->budget_us = 0; m->error = -EBUSY; return; }
    m->budget_us -= us;
    if (m->host.delay) m->host.delay(m->host.ctx, us);
}
void ciuki_mach64_log(int error, const char *function, const char *fmt, ...)
{
    struct mach64_mesa *m = current;
    if (!m || !m->host.log) return;
    char line[160];
    int at = error ? (int)(sizeof("[mach64-drm:") - 1) : (int)(sizeof("[mach64-drm] ") - 1);
    memcpy(line, error ? "[mach64-drm:" : "[mach64-drm] ", (size_t)at);
    if (error) {
        for (const char *f = function; *f && at < 64; f++) line[at++] = *f;
        memcpy(line + at, "] *ERROR* ", 10); at += 10;
    }
    va_list ap;
    va_start(ap, fmt);
    mach64_vformat(line + at, sizeof(line) - (size_t)at, fmt, ap);
    va_end(ap);
    line[sizeof(line) - 1] = 0;
    for (char *c = line; *c; c++) if (*c == '\n') { *c = 0; break; }
    if (line[at]) m->host.log(m->host.ctx, line);
}
drm_local_map_t *ciuki_mach64_getsarea(struct drm_device *dev)
{
    return dev && dev->port ? &dev->port->instance->maps[0] : NULL;
}
drm_local_map_t *ciuki_mach64_findmap(struct drm_device *dev, unsigned long token)
{
    if (!dev || !dev->port) return NULL;
    for (unsigned i = 0; i < MAPS; i++)
        if (dev->port->instance->maps[i].token == token) return &dev->port->instance->maps[i];
    return NULL;
}

/* Every register the module writes in MMIO mode: the MACH64_WRITE targets of
 * mach64_dma.c/mach64_drv.h on that path, the DMAOUTREG targets of
 * mach64_state.c, the setup-engine range copy_from_user_vertex admits
 * (DMA indices 0x190-0x1c0 and 0x1ca-0x1cf), the TEX_n_OFF bank emit_state
 * selects, and HOST_DATA0-15 fed by the BM_HOSTDATA descriptors. */
static const uint16_t writable[] = {
    MACH64_BUS_CNTL, MACH64_GEN_TEST_CNTL, MACH64_GUI_CNTL, MACH64_SRC_CNTL, MACH64_BM_GUI_TABLE_CMD,
    MACH64_DP_MIX, MACH64_DP_SRC, MACH64_CLR_CMP_CNTL, MACH64_GUI_TRAJ_CNTL, MACH64_DST_OFF_PITCH,
    MACH64_Z_OFF_PITCH, MACH64_Z_CNTL, MACH64_ALPHA_TST_CNTL, MACH64_SCALE_3D_CNTL, MACH64_DP_FOG_CLR,
    MACH64_DP_WRITE_MASK, MACH64_DP_PIX_WIDTH, MACH64_SETUP_CNTL, MACH64_TEX_SIZE_PITCH, MACH64_TEX_CNTL,
    MACH64_SECONDARY_TEX_OFF, MACH64_SC_LEFT_RIGHT, MACH64_SC_TOP_BOTTOM, MACH64_DP_FRGD_CLR,
    MACH64_DST_X_Y, MACH64_DST_WIDTH_HEIGHT, MACH64_SRC_OFF_PITCH, MACH64_SRC_WIDTH1, MACH64_SRC_Y_X,
    MACH64_DST_Y_X,
};
int mach64_mesa_writable(unsigned reg)
{
    if (reg & 3u || reg >= MACH64_MESA_REGISTER_BYTES) return 0;
    unsigned dma = DMAREG(reg);
    if ((dma >= 0x0190 && dma < 0x01c1) || (dma >= 0x01ca && dma <= 0x01cf)) return 1;
    if (reg >= MACH64_TEX_0_OFF && reg <= MACH64_TEX_0_OFF + 40u) return 1;
    if (reg >= MACH64_HOST_DATA0 && reg < MACH64_HOST_DATA0 + 64u) return 1;
    for (unsigned i = 0; i < sizeof(writable) / sizeof(writable[0]); i++) if (writable[i] == reg) return 1;
    return 0;
}
int mach64_mesa_bm_register(unsigned reg)
{
    return reg == MACH64_DST_HEIGHT_WIDTH || reg == MACH64_PAT_REG0 || reg == MACH64_PAT_REG1;
}
/* A bus-master instance's MMIO set: the pseudo-DMA list plus the kick and
 * the DMA test's pattern registers, while the module runs a bus-master
 * mode (after its own fallback to MMIO it never writes them). */
static int instance_writable(const struct mach64_mesa *m, unsigned reg)
{
    if (mach64_mesa_writable(reg)) return 1;
    const drm_mach64_private_t *p = m->dev.dev_private;
    return m->bm_requested && p && p->driver_mode != MACH64_MODE_MMIO && mach64_mesa_bm_register(reg);
}
u32 ciuki_mach64_read32(drm_local_map_t *map, u32 reg)
{
    struct mach64_mesa *m = map && map->port ? map->port->instance : NULL;
    if (m && m->irq_device)   /* fx-legacydrm: IRQ context; no shared cut-off state */
        return map->type == _DRM_REGISTERS && !(reg & 3u) && reg < MACH64_MESA_REGISTER_BYTES ?
            m->host.read(m->host.ctx, reg) : 0xffffffffu;
    if (!m || map->type != _DRM_REGISTERS || (reg & 3u) || reg >= MACH64_MESA_REGISTER_BYTES) {
        if (m && !m->error) m->error = -EFAULT;
        return 0xffffffffu;
    }
    if (m->error) {
        if (reg == MACH64_BM_GUI_TABLE) return m->table;
        return reg == MACH64_FIFO_STAT || reg == MACH64_GUI_STAT ? 0u : m->host.read(m->host.ctx, reg);
    }
    u32 v = m->host.read(m->host.ctx, reg);
    /* A dead or unclaimed window reads all-ones (FIFO_STAT bit 31 is FIFO
     * error): the call ends; the owner quarantines. */
    if ((reg == MACH64_FIFO_STAT || reg == MACH64_GUI_STAT) && v == 0xffffffffu) {
        m->error = -EIO;
        return reg == MACH64_BM_GUI_TABLE ? m->table : 0u;
    }
    return v;
}
void ciuki_mach64_write32(drm_local_map_t *map, u32 reg, u32 value)
{
    struct mach64_mesa *m = map && map->port ? map->port->instance : NULL;
    if (m && m->irq_device) {
        if (map->type == _DRM_REGISTERS && reg == MACH64_CRTC_INT_CNTL) (void)m->host.write(m->host.ctx, reg, value);
        return;
    }
    if (m && reg == MACH64_BM_GUI_TABLE_CMD) m->table = value & 0xfffffff0u;
    if (!m || m->error) return;
    if (map->type != _DRM_REGISTERS || !instance_writable(m, reg)) { m->error = -EACCES; return; }
    int e = m->host.write(m->host.ctx, reg, value);
    if (e) m->error = e;
    else m->stats.register_writes++;
}

/* ---- configuration and wire checks ---------------------------------------- */
static unsigned log2_exact(uint32_t v) { unsigned l = 0; while (l < 32 && (1u << l) < v) l++; return l; }
static int contained(uint32_t first, uint32_t bytes, uint32_t at, uint64_t n)
{
    return n && at >= first && (uint64_t)at + n <= (uint64_t)first + bytes;
}
static uint32_t offset_pitch(uint32_t offset, uint32_t pitch) { return ((pitch / 8u) << 22) | (offset >> 3); }
int mach64_mesa_config_valid(const struct mach64_mesa_config *c)
{
    if (!c || !c->width || !c->height || c->width > 2048 || c->height > 2048 ||
        (c->color_bits != 16 && c->color_bits != 32) || c->pitch < c->width || (c->pitch & 7u) ||
        c->pitch > 4096 || (c->heap_first & 4095u) || (c->heap_bytes & 4095u) || !c->heap_bytes ||
        (uint64_t)c->heap_first + c->heap_bytes > 0x800000u /* Mach64 aperture */ ||
        c->texture_log2_granularity < MACH64_LOG_TEX_GRANULARITY || c->texture_log2_granularity > 22 ||
        (c->texture_bytes & ((1u << c->texture_log2_granularity) - 1u)) ||
        (c->texture_bytes >> c->texture_log2_granularity) > MACH64_NR_TEX_REGIONS ||
        c->texture_bytes < 256u * 256u * (c->color_bits / 8u) * 2u /* atimach64exa.c minimum */) return 0;
    uint64_t color = (uint64_t)c->pitch * (c->color_bits / 8u) * c->height, depth = (uint64_t)c->pitch * 2u * c->height;
    uint32_t at[4] = {c->front, c->back, c->depth, c->texture};
    uint64_t n[4] = {color, color, depth, c->texture_bytes};
    for (unsigned i = 0; i < 4; i++) {
        if ((at[i] & 4095u) || !contained(c->heap_first, c->heap_bytes, at[i], n[i])) return 0;
        for (unsigned j = 0; j < i; j++) if (!((uint64_t)at[i] + n[i] <= at[j] || (uint64_t)at[j] + n[j] <= at[i])) return 0;
    }
    return 1;
}
/* MACH64_DATATYPE_* texel bytes; 0 for formats the port refuses. */
static unsigned texel_bytes(unsigned format)
{
    switch (format) {
    case MACH64_DATATYPE_ARGB8888: return 4;
    case MACH64_DATATYPE_ARGB1555: case MACH64_DATATYPE_RGB565: case MACH64_DATATYPE_ARGB4444: return 2;
    case MACH64_DATATYPE_RGB332: case MACH64_DATATYPE_CI8: return 1;
    default: return 0;
    }
}
/* One bound texture: TEX_SIZE_PITCH log2 pitch/size/height nibbles at
 * shift (0 primary, 16 secondary) and the matching DP_PIX_WIDTH field
 * (SCALE_PIX_WIDTH bits 28-31, COMPOSITE_PIX_WIDTH bits 4-7): Mesa
 * 7.11.2 mach64_texstate.c mach64UpdateTextureUnit. One level only
 * (MACH64_TEX_MAXLEVELS), stored linearly at its pitch. */
static int texture_valid(const struct mach64_mesa_config *c, uint32_t offset, uint32_t size_pitch, unsigned shift, unsigned format)
{
    unsigned pitch = (size_pitch >> shift) & 15u, max = (size_pitch >> (shift + 4)) & 15u, height = (size_pitch >> (shift + 8)) & 15u;
    unsigned bpp = texel_bytes(format);
    if (!bpp || pitch > 10 || height > 10 || max != (pitch > height ? pitch : height) || (offset & 7u)) return 0;
    uint64_t bytes = ((uint64_t)1 << pitch) * ((uint64_t)1 << height) * bpp;
    return contained(c->texture, c->texture_bytes, offset, bytes);
}
/* SCALE_3D_CNTL.SCALE_3D_FCN (bits 6-7): Mesa uses SHADE (3, Gouraud only;
 * MACH64_TEXTURE_DISABLE is its low bit) or TEXTURE (2, texture fetch).
 * The scaler (1) would read the 2D scaler's unprogrammed source. */
#define SCALE_3D_FCN(v) (((v) >> 6) & 3u)
/* TEX_CNTL bits (Mesa 7.11.2 mach64_reg.h; not in the DRM's mach64_drv.h). */
#define MACH64_TEXTURE_COMPOSITE (1u << 8)
#define MACH64_TEX_SRC_AGP (1u << 20)
static int context_valid(const struct mach64_mesa_config *c, const drm_mach64_context_regs_t *r)
{
    uint32_t front = offset_pitch(c->front, c->pitch), back = offset_pitch(c->back, c->pitch);
    unsigned dst = c->color_bits == 16 ? MACH64_DATATYPE_RGB565 : MACH64_DATATYPE_ARGB8888;
    unsigned fcn = SCALE_3D_FCN(r->scale_3d_cntl);
    if ((r->dst_off_pitch != front && r->dst_off_pitch != back) ||
        r->z_off_pitch != offset_pitch(c->depth, c->pitch) || (r->dp_pix_width & 15u) != dst ||
        (fcn != 2u && fcn != 3u)) return 0;
    if (fcn == 2u) {
        /* The texture source is local memory: no AGP aperture exists here. */
        if ((r->tex_cntl & MACH64_TEX_SRC_AGP) ||
            !texture_valid(c, r->tex_offset, r->tex_size_pitch, 0, r->dp_pix_width >> 28)) return 0;
        if ((r->tex_cntl & MACH64_TEXTURE_COMPOSITE) &&
            !texture_valid(c, r->secondary_tex_off, r->tex_size_pitch, 16, (r->dp_pix_width >> 4) & 15u)) return 0;
    }
    return 1;
}
/* fx-legacydrm round 6 (L.12.4-S1): every register of every run, against
 * the set upstream's copy_from_user_vertex means (mach64_state.c 517-520:
 * "an exact match of Mach64's Setup Engine registers, excluding
 * SETUP_CNTL", DMA indices 0x190-0x1c0 and 0x1ca-0x1cf). Upstream tests
 * only a run's first register, while the run writes count consecutive
 * registers (mach64_do_dispatch_pseudo_dma 1344: reg += 4); in pseudo-DMA
 * mode the port's allow-list caught the rest at write time, with bus
 * mastering the chip would execute it. A malformed stream (a count past the
 * end, a trailing dword) is left to the module's own refusal. */
static int setup_engine(uint32_t index) { return (index >= 0x0190 && index < 0x01c1) || (index >= 0x01ca && index <= 0x01cf); }
static int vertex_runs_valid(const uint32_t *words, uint32_t n)
{
    uint32_t at = 0;
    while (n - at > 1) {
        uint32_t header = words[at++], count = (header >> 16) + 1u, index = header & 0xffffu;
        if (count > n - at) return 1;
        for (uint32_t k = 0; k < count; k++) if (!setup_engine(index + k)) return 0;
        at += count;
    }
    return 1;
}
static int preflight(const struct mach64_mesa *m, unsigned cmd, const struct cm_mach64_wire *w, uint32_t bytes)
{
    const struct mach64_mesa_config *c = &m->config;
    if (bytes < sizeof(*w) || w->version != CM_MACH64_WIRE_VERSION || w->payload_bytes > CM_MACH64_BUFFER_BYTES ||
        bytes - sizeof(*w) != w->payload_bytes || w->state.nbox > MACH64_NR_SAREA_CLIPRECTS ||
        (w->state.dirty & ~MACH64_UPLOAD_ALL)) return -EINVAL;
    for (unsigned i = 0; i < w->state.nbox; i++) {
        const struct drm_clip_rect *b = &w->state.boxes[i];
        if (b->x1 >= b->x2 || b->y1 >= b->y2 || b->x2 > c->width || b->y2 > c->height) return -EINVAL;
    }
    const uint32_t *a = w->argument;
    unsigned used = 0, payload = 0;
    switch (cmd) {
    case DRM_MACH64_IDLE: case DRM_MACH64_FLUSH: case DRM_MACH64_RESET: break;
    case DRM_MACH64_SWAP:
        if (!w->state.nbox) return -EINVAL;
        break;
    case DRM_MACH64_CLEAR:
        used = 7;
        /* dispatch_clear programs its own targets (the init offsets); of the
         * context it uses only the scissor and write mask. */
        if (!w->state.nbox || (a[0] & ~(uint32_t)(MACH64_FRONT | MACH64_BACK | MACH64_DEPTH))) return -EINVAL;
        break;
    case DRM_MACH64_VERTEX:
        used = 3; payload = a[1];
        if (a[0] > MACH64_PRIM_POLYGON || a[1] > CM_MACH64_BUFFER_BYTES || (a[1] & 3u) || a[2] > 1 ||
            !context_valid(c, &w->state.context_state)) return -EINVAL;
        if (bytes - sizeof(*w) == a[1] && !vertex_runs_valid((const uint32_t *)(w + 1), a[1] / 4u)) return -EACCES;
        break;
    case DRM_MACH64_BLIT: {
        used = 7;
        unsigned bpp = texel_bytes(a[2]);
        uint64_t texels = (uint64_t)a[5] * a[6], pitch = (uint64_t)a[0] * 8u;
        if (!bpp || !a[0] || a[0] > 128 || !a[5] || !a[6] || a[3] > 1024 || a[4] > 1024 || a[5] > 1024 ||
            a[6] > 1024 || (a[1] & 7u) || a[3] + a[5] > pitch || (texels * bpp) & 3u ||
            texels * bpp > CM_MACH64_BUFFER_BYTES - MACH64_HOSTDATA_BLIT_OFFSET) return -EINVAL;
        payload = (unsigned)(texels * bpp);
        if (!contained(c->texture, c->texture_bytes, a[1], ((uint64_t)(a[4] + a[6] - 1u) * pitch + a[3] + a[5]) * bpp))
            return -EINVAL;
        break;
    }
    case DRM_MACH64_GETPARAM:
        used = 1;
        if (a[0] != MACH64_PARAM_FRAMES_QUEUED && a[0] != MACH64_PARAM_IRQ_NR) return -EINVAL;
        break;
    default: return -EOPNOTSUPP; /* DRM_MACH64_INIT is the platform's alone. */
    }
    if (w->payload_bytes != payload) return -EINVAL;
    for (unsigned i = used; i < 8; i++) if (a[i]) return -EINVAL;
    return 0;
}

/* ---- instance -------------------------------------------------------------- */
static int ioctl(struct mach64_mesa *m, unsigned nr, void *data)
{
    /* drm_ioctl (drm.git linux-core/drm_drv.c): index the driver table and
     * refuse master/root-only entries for a client. */
    if (nr >= (unsigned)mach64_max_ioctl || !mach64_ioctls[nr].func) return -EINVAL;
    if (mach64_ioctls[nr].flags & (DRM_MASTER | DRM_ROOT_ONLY) && nr != DRM_MACH64_INIT) return -EACCES;
    return mach64_ioctls[nr].func(&m->dev, data, &m->file);
}
static void release(struct mach64_mesa *m)
{
    void (*free_fn)(void *, void *) = m->host.free;
    void *ctx = m->host.ctx;
    if (m->bm_requested) {
        /* fx-legacydrm round 6: the bus master no longer fetches them (the
         * caller proved the ring stopped or the engine reset). */
        if (m->buffer_ram) m->host.dma_free(ctx, m->buffer_ram, MACH64_MESA_BUFFERS * MACH64_MESA_BUFFER_BYTES, m->buffers_bus);
        if (m->ring) m->host.dma_free(ctx, m->ring, MACH64_MESA_RING_BYTES, m->ring_bus);
        m->buffer_ram = NULL; m->ring = NULL;
    }
    if (m->buffer_ram) free_fn(ctx, m->buffer_ram);
    if (m->ring) free_fn(ctx, m->ring);
    if (m->sarea) free_fn(ctx, m->sarea);
    free_fn(ctx, m);
}
struct mach64_mesa *mach64_mesa_create(const struct mach64_mesa_host *h, const struct mach64_mesa_config *c)
{
    if (!h || !h->alloc || !h->free || !h->read || !h->write || !mach64_mesa_config_valid(c)) return NULL;
    struct mach64_mesa *m = h->alloc(h->ctx, sizeof(*m));
    if (!m) return NULL;
    memset(m, 0, sizeof(*m));
    m->host = *h; m->config = *c; m->port.instance = m;
    m->sarea = h->alloc(h->ctx, sizeof(*m->sarea));
    /* fx-legacydrm round 6 (L.12.4): the DDX's default bus-master mode when
     * the host gives pinned DMA memory (both ops or neither). */
    m->bm_requested = h->dma_alloc && h->dma_free;
    if (!h->dma_alloc != !h->dma_free) { release(m); return NULL; }
    if (m->bm_requested) {
        m->ring = h->dma_alloc(h->ctx, MACH64_MESA_RING_BYTES, RING_ALIGN, &m->ring_bus);
        m->buffer_ram = h->dma_alloc(h->ctx, MACH64_MESA_BUFFERS * MACH64_MESA_BUFFER_BYTES, 4096u, &m->buffers_bus);
        if (m->ring && ((m->ring_bus & (RING_ALIGN - 1u)) || !m->ring_bus)) { release(m); return NULL; }
        if (m->buffer_ram && ((m->buffers_bus & 4095u) || !m->buffers_bus ||
                              m->buffers_bus > 0xffffffffu - MACH64_MESA_BUFFERS * MACH64_MESA_BUFFER_BYTES)) { release(m); return NULL; }
    } else {
        m->ring = h->alloc(h->ctx, MACH64_MESA_RING_BYTES);
        m->buffer_ram = h->alloc(h->ctx, MACH64_MESA_BUFFERS * MACH64_MESA_BUFFER_BYTES);
    }
    if (!m->sarea || !m->ring || !m->buffer_ram) { release(m); return NULL; }
    memset(m->sarea, 0, sizeof(*m->sarea));
    memset(m->ring, 0, MACH64_MESA_RING_BYTES);
    m->maps[0] = (drm_local_map_t){.size = sizeof(*m->sarea), .type = _DRM_SHM, .handle = m->sarea, .token = TOKEN_SAREA};
    m->maps[1] = (drm_local_map_t){.size = c->heap_first + c->heap_bytes, .type = _DRM_FRAME_BUFFER, .token = TOKEN_FB};
    m->maps[2] = (drm_local_map_t){.size = MACH64_MESA_REGISTER_BYTES, .type = _DRM_REGISTERS, .token = TOKEN_MMIO, .port = &m->port};
    m->maps[3] = (drm_local_map_t){.offset = m->ring_bus, .size = MACH64_MESA_RING_BYTES, .type = _DRM_CONSISTENT,
        .handle = m->ring, .token = TOKEN_RING};
    for (unsigned i = 0; i < MACH64_MESA_BUFFERS; i++) {
        m->buffers[i] = (struct drm_buf){.idx = (int)i, .total = MACH64_MESA_BUFFER_BYTES,
            .offset = i * MACH64_MESA_BUFFER_BYTES, .address = m->buffer_ram + i * MACH64_MESA_BUFFER_BYTES,
            .bus_address = (m->bm_requested ? m->buffers_bus : BUFFER_TAG) + i * MACH64_MESA_BUFFER_BYTES};
        m->buflist[i] = &m->buffers[i];
    }
    m->dma = (struct drm_device_dma){m->buflist, MACH64_MESA_BUFFERS};
    m->dev = (struct drm_device){.dma = &m->dma, .port = &m->port};
    /* atidri.c ATIDRIKernelInit, PCI board: DMAMode "async" (the DDX's
     * default) with the host's DMA memory, else "mmio". */
    drm_mach64_init_t init = {.func = DRM_MACH64_INIT_DMA,
        .sarea_priv_offset = offsetof(struct private_sarea, mach64), .is_pci = 1,
        .dma_mode = m->bm_requested ? MACH64_MODE_DMA_ASYNC : MACH64_MODE_MMIO,
        .fb_bpp = c->color_bits, .front_offset = c->front, .front_pitch = c->pitch,
        .back_offset = c->back, .back_pitch = c->pitch, .depth_bpp = 16,
        .depth_offset = c->depth, .depth_pitch = c->pitch, .fb_offset = TOKEN_FB, .mmio_offset = TOKEN_MMIO,
        .ring_offset = TOKEN_RING};
    enter(m);
    int e = ioctl(m, DRM_MACH64_INIT, &init);
    if (!e) e = m->error;
    if (!e) {
        drm_mach64_private_t *p = m->dev.dev_private;
        /* The module keeps the requested bus-master mode only when its DMA
         * test passed; otherwise it fell back to MMIO itself. */
        if (!p || !p->is_pci || (p->driver_mode != MACH64_MODE_MMIO &&
            (!m->bm_requested || p->driver_mode != MACH64_MODE_DMA_ASYNC))) e = -EIO;
    }
    if (!e) { e = mach64_do_dma_idle(m->dev.dev_private); if (!e) e = m->error; }
    if (e && m->bm_requested && m->dev.dev_private) {
        /* fx-legacydrm round 6: the DMA test or the first idle may have
         * left the bus master fetching; upstream's reset kills outstanding
         * transfers (BUS_MASTER_DIS) before the memory may return. If even
         * that cannot reach the chip the memory stays (retained, never
         * reused: the owner quarantines). */
        m->error = 0;
        (void)mach64_do_engine_reset(m->dev.dev_private);
        if (m->error) m->bm_requested = -1;
    }
    leave();
    if (!e && m->host.restore) e = m->host.restore(m->host.ctx);
    if (e) {
        /* No bus master ever saw the private ring or buffers in MMIO mode,
         * and a bus-master instance's engine was reset above: releasing them
         * is safe even after a hardware failure (unless the reset failed). */
        if (m->bm_requested < 0) {
            if (m->host.log) m->host.log(m->host.ctx, "[mach64-drm] bus master not proven stopped: DMA memory retained");
            m->bm_requested = 0; m->ring = NULL; m->buffer_ram = NULL;
        }
        if (m->dev.dev_private) {
            enter(m);
            drm_mach64_init_t done = {.func = DRM_MACH64_CLEANUP_DMA};
            (void)ioctl(m, DRM_MACH64_INIT, &done);
            leave();
        }
        release(m);
        return NULL;
    }
    m->initialized = 1;
    return m;
}
void mach64_mesa_destroy(struct mach64_mesa *m)
{
    if (!m) return;
    if (m->initialized) {
        enter(m);
        drm_mach64_init_t done = {.func = DRM_MACH64_CLEANUP_DMA};
        (void)ioctl(m, DRM_MACH64_INIT, &done);
        leave();
    }
    release(m);
}
int mach64_mesa_idle(struct mach64_mesa *m)
{
    if (!m || !m->initialized) return -EINVAL;
    enter(m);
    int e = mach64_do_dma_idle(m->dev.dev_private);
    if (!e) e = m->error;
    leave();
    return e;
}
int mach64_mesa_control(struct mach64_mesa *m, unsigned cmd, void *data, uint32_t bytes, uint32_t *result)
{
    if (!m || !m->initialized || !data || ((uintptr_t)data & 3u) || !result) return -EINVAL;
    const struct cm_mach64_wire *w = data;
    int e = preflight(m, cmd, w, bytes);
    if (e) { m->stats.rejected++; m->stats.last_error = (uint32_t)-e; return e; }
    const unsigned char *payload = (const unsigned char *)(w + 1);
    const uint32_t *a = w->argument;
    drm_mach64_private_t *p = m->dev.dev_private;
    drm_mach64_sarea_t *s = &m->sarea->mach64;
    /* The client's whole SAREA state, with the module's own counters. Each
     * submission re-emits the complete context: the 2D owner restored its
     * registers after the previous one (ATIMach64Sync). */
    unsigned frames = s->frames_queued;
    *s = w->state;
    s->frames_queued = frames;
    s->dirty = MACH64_UPLOAD_ALL & ~MACH64_UPLOAD_CLIPRECTS;
    s->ctx_owner = 0;
    /* Linux reuses the last scissor when nbox is zero; every copied vertex
     * submission carries this drawable's full clip instead. */
    if (cmd == DRM_MACH64_VERTEX && !s->nbox) {
        s->nbox = 1;
        s->boxes[0] = (struct drm_clip_rect){0, 0, (unsigned short)m->config.width, (unsigned short)m->config.height};
    }
    uint64_t writes = m->stats.register_writes;
    uint32_t tail = p->ring.tail;
    enter(m);
    m->window = payload; m->window_bytes = w->payload_bytes; m->value = 0;
    switch (cmd) {
    case DRM_MACH64_VERTEX: {
        drm_mach64_vertex_t v = {(int)a[0], (void *)payload, a[1], (int)a[2]};
        e = ioctl(m, cmd, &v);
        break;
    }
    case DRM_MACH64_BLIT: {
        drm_mach64_blit_t b = {(void *)payload, (int)a[0], (int)a[1], (int)a[2],
            (unsigned short)a[3], (unsigned short)a[4], (unsigned short)a[5], (unsigned short)a[6]};
        e = ioctl(m, cmd, &b);
        break;
    }
    case DRM_MACH64_CLEAR: {
        drm_mach64_clear_t c = {a[0], (int)a[1], (int)a[2], (int)a[3], (int)a[4], a[5], a[6]};
        e = ioctl(m, cmd, &c);
        break;
    }
    case DRM_MACH64_GETPARAM: {
        /* fx-legacydrm: MACH64_PARAM_IRQ_NR reads dev->irq: the device
         * instance's installed line, for this call only. */
        drm_mach64_getparam_t g = {.param = a[0], .value = &m->value};
        m->dev.irq = (int)m->irq_line;
        e = ioctl(m, cmd, &g);
        m->dev.irq = 0;
        break;
    }
    default:
        e = ioctl(m, cmd, NULL);
        break;
    }
    if (!e) e = m->error;
    /* atidri.c ATIDRIWaitForIdle (DRM_MACH64_IDLE) before the 2D context
     * is restored; GETPARAM touches no register state. fx-legacydrm round 6
     * (L.12.4): a bus-master instance returns while the ring runs (DMA_ASYNC);
     * the owner's release (mach64_mesa_release) ends the run. An explicit
     * DRM_MACH64_IDLE already ran the module's idle. */
    int synchronous = p->driver_mode == MACH64_MODE_MMIO;
    if (!e && cmd != DRM_MACH64_GETPARAM && synchronous) { e = mach64_do_dma_idle(p); if (!e) e = m->error; }
    leave();
    if (!e && cmd != DRM_MACH64_GETPARAM && synchronous && m->host.restore) e = m->host.restore(m->host.ctx);
    if (e) {
        int refused = (e == -EACCES || e == -EINVAL) && m->stats.register_writes == writes && p->ring.tail == tail;
        if (refused) m->stats.rejected++;
        else {
            /* The module's own recovery (DRM_MACH64_RESET, which Mesa issues
             * after a failed ioctl): GUI engine reset and ring reset, so the
             * module's ring view matches the chip again. Its own failure
             * leaves the instance faulted; the owner quarantines either way. */
            m->stats.faults++;
            enter(m);
            (void)mach64_do_engine_reset(p);
            leave();
        }
        m->stats.last_error = (uint32_t)-e;
        return e;
    }
    *result = (uint32_t)m->value;
    m->stats.submissions++;
    if (cmd == DRM_MACH64_VERTEX && a[1]) m->stats.draws++;
    if (cmd == DRM_MACH64_BLIT) m->stats.blits++;
    if (cmd == DRM_MACH64_CLEAR) m->stats.clears++;
    if (cmd == DRM_MACH64_SWAP) m->stats.swaps++;
    return 0;
}
void mach64_mesa_get_stats(const struct mach64_mesa *m, struct mach64_mesa_stats *out) { *out = m->stats; }
/* ---- fx-legacydrm round 6 (L.12.4): the bus-master run ------------------- */
int mach64_mesa_bus_master(const struct mach64_mesa *m)
{
    const drm_mach64_private_t *p = m && m->initialized ? m->dev.dev_private : NULL;
    return p && p->driver_mode != MACH64_MODE_MMIO;
}
int mach64_mesa_release(struct mach64_mesa *m)
{
    if (!m || !m->initialized) return -EINVAL;
    if (!mach64_mesa_bus_master(m)) return 0;
    drm_mach64_private_t *p = m->dev.dev_private;
    enter(m);
    int e = mach64_do_dma_idle(p);
    if (!e) e = m->error;
    if (e) {
        /* Upstream's recovery: kill the transfer, reset the engine and the
         * ring (the owner quarantines either way). */
        m->stats.faults++;
        m->error = 0;
        (void)mach64_do_engine_reset(p);
    }
    leave();
    if (!e && m->host.restore) e = m->host.restore(m->host.ctx);
    if (e) m->stats.last_error = (uint32_t)-e;
    return e;
}
int mach64_mesa_busy(struct mach64_mesa *m)
{
    if (!mach64_mesa_bus_master(m)) return 0;
    drm_mach64_private_t *dev_priv = m->dev.dev_private;
    if (!dev_priv->ring_running) return dev_priv->ring.head != dev_priv->ring.tail;
    enter(m);
    mach64_update_ring_snapshot(dev_priv);
    int busy = dev_priv->ring.head != dev_priv->ring.tail || (MACH64_READ(MACH64_GUI_STAT) & MACH64_GUI_ACTIVE);
    if (m->error) busy = 1;
    leave();
    return busy;
}
/* Mach64 colour and the 16-bit depth buffer are linear at their pitch. */
int mach64_mesa_transfer(struct mach64_mesa *m, uint32_t plane, uint32_t at, void *data, uint32_t bytes, int write)
{
    if (!m || !m->host.memory || (bytes && !data)) return -EINVAL;
    const struct mach64_mesa_config *c = &m->config;
    unsigned bpp = plane == CIUKI_DRM_DEPTH ? 2u : c->color_bits / 8u;
    uint32_t limit = plane == CIUKI_DRM_TEXTURE ? c->texture_bytes :
        plane >= CIUKI_DRM_FRONT && plane <= CIUKI_DRM_DEPTH ? c->width * c->height * bpp : 0;
    if (!limit || bytes > limit || at > limit - bytes) return -EINVAL;
    int e = mach64_mesa_idle(m);
    if (e) return e;
    if (plane == CIUKI_DRM_TEXTURE) return m->host.memory(m->host.ctx, c->texture + at, data, bytes, write);
    uint32_t base = plane == CIUKI_DRM_FRONT ? c->front : plane == CIUKI_DRM_BACK ? c->back : c->depth;
    unsigned row = c->width * bpp, stride = c->pitch * bpp;
    unsigned char *p = data;
    while (bytes) {
        unsigned y = at / row, x = at % row, n = row - x;
        if (n > bytes) n = bytes;
        e = m->host.memory(m->host.ctx, base + y * stride + x, p, n, write);
        if (e) return e;
        at += n; p += n; bytes -= n;
    }
    return 0;
}
unsigned mach64_mesa_granularity(uint32_t bytes)
{
    unsigned l = bytes > 1 ? log2_exact((bytes - 1u) / MACH64_NR_TEX_REGIONS + 1u) : 0;
    return l < MACH64_LOG_TEX_GRANULARITY ? MACH64_LOG_TEX_GRANULARITY : l;
}

/* ---- fx-legacydrm: the device instance and the original mach64_irq.c ------ */
struct mach64_mesa *mach64_mesa_irq_create(const struct mach64_mesa_host *h)
{
    if (!h || !h->alloc || !h->free || !h->read || !h->write) return NULL;
    struct mach64_mesa *m = h->alloc(h->ctx, sizeof(*m));
    if (!m) return NULL;
    memset(m, 0, sizeof(*m));
    drm_mach64_private_t *p = h->alloc(h->ctx, sizeof(*p));
    if (!p) { h->free(h->ctx, m); return NULL; }
    memset(p, 0, sizeof(*p));
    m->host = *h; m->port.instance = m; m->irq_device = 1;
    m->maps[2] = (drm_local_map_t){.size = MACH64_MESA_REGISTER_BYTES, .type = _DRM_REGISTERS, .token = TOKEN_MMIO, .port = &m->port};
    p->mmio = &m->maps[2];
    m->dev = (struct drm_device){.dev_private = p, .port = &m->port};
    return m;
}
void mach64_mesa_irq_destroy(struct mach64_mesa *m)
{
    if (!m || !m->irq_device) return;
    m->host.free(m->host.ctx, m->dev.dev_private);
    m->host.free(m->host.ctx, m);
}
void mach64_mesa_set_irq(struct mach64_mesa *client, unsigned line)
{
    if (client && !client->irq_device) client->irq_line = line;
}
/* The hooks of drm.git linux-core/mach64_drv.c's struct drm_driver; ctx is
 * the device instance's struct drm_device. */
static void hook_irq_enabled(void *ctx, bool on) { ((struct drm_device *)ctx)->irq_enabled = on; }
static void hook_preinstall(void *ctx) { mach64_driver_irq_preinstall(ctx); }
static int hook_postinstall(void *ctx) { return mach64_driver_irq_postinstall(ctx); }
static void hook_uninstall(void *ctx) { mach64_driver_irq_uninstall(ctx); }
/* Bounded failure (platform glue): an all-ones CRTC_INT_CNTL (the 2D owner
 * gone) is not this device's interrupt, so the chain can mask the line. */
static bool hook_handler(void *ctx)
{
    struct drm_device *dev = ctx;
    drm_mach64_private_t *dev_priv = dev->dev_private;
    if (!dev_priv || MACH64_READ(MACH64_CRTC_INT_CNTL) == 0xffffffffu) return false;
    return mach64_driver_irq_handler(0, ctx) == IRQ_HANDLED;
}
static int hook_enable(void *ctx, unsigned pipe) { return mach64_enable_vblank(ctx, (int)pipe); }
static void hook_disable(void *ctx, unsigned pipe) { mach64_disable_vblank(ctx, (int)pipe); }
static uint32_t hook_counter(void *ctx, unsigned pipe) { return mach64_get_vblank_counter(ctx, (int)pipe); }
int mach64_mesa_irq_init(struct mach64_mesa *m, struct dri1_device *vbl, const struct dri1_platform *platform, unsigned slot)
{
    if (!m || !m->irq_device || !vbl || !platform || m->dev.vbl) return -EINVAL;
    const struct dri1_driver hooks = {.ctx = &m->dev, .name = "mach64", .irq_enabled = hook_irq_enabled,
        .irq_preinstall = hook_preinstall, .irq_postinstall = hook_postinstall, .irq_uninstall = hook_uninstall,
        .irq_handler = hook_handler, .enable_vblank = hook_enable, .disable_vblank = hook_disable,
        .get_vblank_counter = hook_counter};
    /* drm.git linux-core/mach64_drv.c: one CRTC (drm_vblank_init(dev, 1) in
     * the DRM core's irq install for DRIVER_IRQ_VBL); vbl_received is a
     * software count: max_vblank_count stays 0. */
    int e = dri1_init(vbl, &hooks, platform, slot, 1);
    if (e) return e;
    m->dev.vbl = vbl;
    return 0;
}
int mach64_mesa_irq_install(struct mach64_mesa *m, unsigned irq)
{
    if (!m || !m->irq_device || !m->dev.vbl || m->dev.irq_enabled || !irq) return -EINVAL;
    int e = dri1_irq_install(m->dev.vbl, irq);
    if (!e) { m->dev.irq = (int)irq; return 0; }
    if (m->dev.vbl->irq) return -EBUSY;   /* a failed postinstall whose free_irq was refused: keep */
    m->dev.vbl = NULL;
    return e;
}
/* drm_irq_uninstall (drmCtlUninstHandler, atidri.c ATIDRICloseScreen). A
 * refused free_irq leaves only a gated member: the core no longer enters
 * this instance once mach64_driver_irq_uninstall masked VBLANK_INT_EN. */
int mach64_mesa_irq_uninstall(struct mach64_mesa *m)
{
    if (!m || !m->irq_device || !m->dev.vbl) return 0;
    int e = m->dev.irq_enabled ? dri1_irq_uninstall(m->dev.vbl) : 0;
    m->dev.vbl = NULL; m->dev.irq_enabled = 0; m->dev.irq = 0;
    return e;
}
unsigned mach64_mesa_irq_line(const struct mach64_mesa *m)
{
    return m && m->irq_device && m->dev.vbl && m->dev.irq_enabled ? m->dev.vbl->irq : 0u;
}
int mach64_mesa_irq_wait_vblank(struct mach64_mesa *m, struct dri1_wait_vblank *w)
{
    if (!m || !m->irq_device || !m->dev.vbl) return -EOPNOTSUPP;
    return dri1_wait_vblank(m->dev.vbl, w);
}
uint32_t mach64_mesa_irq_vblanks(const struct mach64_mesa *m)
{
    return m && m->irq_device ? (uint32_t)((const drm_mach64_private_t *)m->dev.dev_private)->vbl_received.counter : 0u;
}
