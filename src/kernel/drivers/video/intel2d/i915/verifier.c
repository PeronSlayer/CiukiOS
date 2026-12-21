/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 2: the CiukiOS gen2 batch verifier (platform glue; lead
 * decision D5 of docs/design/gpu-platform-complete.md: families whose
 * upstream kernel has no command parser get a CiukiOS verifier built from
 * the upstream command definitions, as the classic tdfx and SiS ports).
 *
 * Linux v6.1.100 runs gen2/gen3 batches unparsed (i915_cmd_parser.c only
 * has gen7/gen9 tables; intel_engine_requires_cmd_parser is false), with
 * MI_BATCH_NON_SECURE as the only fence, and every address in the GGTT is
 * reachable from a batch. CiukiOS admits a client's batch only after this
 * check, on a copy no client can reach:
 *  - Hook: the engine's emit_bb_start (set by the upstream
 *    intel_ring_submission_setup, wrapped after intel_gt_init). execbuffer
 *    calls it once per batch after the relocations are written; the
 *    verifier copies the batch through the GTT into a kernel-owned shadow
 *    pool, verifies the copy and hands the original emit_bb_start the
 *    shadow's address (the i830 CS-TLB copy then runs on the shadow). A
 *    refusal returns -EACCES, which execbuffer turns into an error request
 *    whose payload is skipped (i915_request_set_error_once), and the ioctl
 *    fails.
 *  - Lengths: libdrm 2.4.33 intel/intel_decode.c (decode_mi, decode_2d,
 *    decode_3d_i830, decode_3d_1c, decode_3d_1d, decode_3d_primitive);
 *    encodings: Mesa 7.11.2 intel_reg.h and i830_reg.h, Linux v6.1.100
 *    gt/intel_gpu_commands.h. Every command must be in the admitted set,
 *    lie wholly inside the batch, and the batch must end with
 *    MI_BATCH_BUFFER_END.
 *  - Admitted: MI_NOOP, MI_FLUSH, MI_USER_INTERRUPT, MI_BATCH_BUFFER_END;
 *    COLOR_BLT, SRC_COPY_BLT, XY_COLOR_BLT, XY_SRC_COPY_BLT, XY_SETUP_BLT,
 *    XY_TEXT_IMMEDIATE_BLT; the gen2 3D state of decode_3d_i830/1c/1d and
 *    inline 3DPRIMITIVE. Refused: everything else, notably
 *    MI_BATCH_BUFFER_START (chaining), MI_STORE_DATA_IMM/INDEX,
 *    MI_LOAD_REGISTER_IMM, MI_WAIT_FOR_EVENT, display commands, indirect
 *    3DPRIMITIVE and LOAD_INDIRECT (Mesa 7.11.2 forces inline vertices on
 *    gen2: intel_screen.c no_vbo).
 *  - Addresses: every address a command names (blit source and
 *    destination, 3D colour and depth buffers, texture maps) must lie, with
 *    the extent the command can touch, inside one GGTT binding of an object
 *    of the submitting DRM file that this execbuffer lists (active on the
 *    request until it retires; client_ranges). A primitive requires the
 *    colour buffer and the drawing rectangle to be set in the same batch
 *    (gen2 has no context image: state left by another client is never
 *    used), which Mesa's i830 path does (i830_new_batch marks all state
 *    dirty); round 7: the depth buffer too when the batch enabled a depth
 *    or stencil test or write (the prologue turns all four off), as gen3,
 *    because Mesa emits no depth BUF_INFO for a framebuffer object without
 *    depth (i830_vtbl.c 507-512).
 *  - Texture state (round 2 review): gen2 keeps the texture map, cube and
 *    coordinate-set state of the previous batch, possibly another
 *    client's. Every shadow therefore starts with a kernel prologue that
 *    loads all four map units with a 1x1 map in a kernel-owned scratch page,
 *    disables their cube faces and sets cartesian coordinates; a unit the
 *    batch loads is checked at each primitive with the extent the hardware
 *    can read: the whole mip chain of i915_tex_layout.c
 *    i915_miptree_layout_2d (the layout Mesa 7.11.2 uses on gen2,
 *    intel_mipmap_tree.c 91-94), or for a unit with cube faces enabled or
 *    vector coordinates the cube layout of i915_miptree_layout_cube (4 x dim
 *    rows of a double pitch, 127-128). Round 7: tiled maps and tiled 3D
 *    buffers are admitted with the tile rows they can touch (tiled_extent,
 *    below); maps and buffers addressed through the fence registers
 *    (TM0S0_USE_FENCE, BUF_3D_USE_FENCE, MS3_USE_FENCE_REGS) stay refused:
 *    no upstream driver sets them, and their extent would be the fence
 *    registers' rather than the command's.
 *  - Blit pitches and coordinates (round 3, lead decision 9): BR13/BR11
 *    pitches are signed 16-bit and read as the Intel BLT documentation
 *    defines them. Address-register blits (COLOR_BLT, SRC_COPY_BLT): the
 *    pitch is "the signed memory address offset value by which the
 *    [destination/source] address originally specified ... is incremented
 *    or decremented as each scan line's worth of ... data is written/read"
 *    (Intel 815 Chipset Graphics Controller PRM, 298237-001, July 2000,
 *    12.3.12 BR11 and 12.3.14 BR13; 12.2.7/12.2.10: "pitches can be either
 *    sign"), so row j lies at address + j * pitch. XY blits: "pixel address
 *    = Base Address + (Y coordinate * pitch) + (X coordinate * bytes per
 *    pixel)" with a negative pitch allowed "to do mirroring" (Intel
 *    Broadwell PRM Vol 10 Blitter, IHD-OS-BDW-Vol 10-11.15, "2D (XY) BLT
 *    Instructions" p. 33 and "BLT Programming Restrictions" p. 31; no gen2
 *    PRM is public, the BLT engine is the same lineage). The rectangle
 *    [Y1, Y2) of the operand is accessed at |pitch| and the sign reverses
 *    its scan-line order: the upstream driver relies on exactly this ("the
 *    rectangle within that miptree will be inverted (including scanline
 *    order)", Mesa 21.3.9 src/mesa/drivers/dri/i915/intel_blit.c 212-216,
 *    276-284: src_y is the rectangle's top row and the base the miptree's
 *    start; Mesa 7.11.2 intel_tex_copy.c 129-133 the same), so Mesa's
 *    flipped copies are inside the client's object. XY_SETUP_BLT for the
 *    text blits refuses a negative pitch ("Negative Stride (=Pitch) Not
 *    Allowed" for XY_TEXT_BLT/XY_TEXT_IMMEDIATE_BLT, BDW Vol 10 p. 30). XY
 *    coordinates with bit 15 set are refused. The address arithmetic is
 *    64-bit: nothing wraps. */
#include "port.h"
#include "gt/intel_engine.h"
#include "gt/intel_context.h"
#include "gt/intel_gt.h"
#include "gem/i915_gem_context_types.h"
#include "gem/i915_gem_internal.h"
#include "gem/i915_gem_object.h"
#include "i915_file_private.h"
#include "i915_request.h"
#include "i915_vma.h"

#define POOL_BYTES (256u * 1024u)       /* the "batch pool" of the window budget (f7-family-intel-gen2-gen3.md 6) */
#define SCRATCH_BYTES 4096u              /* the pool's first page: the prologue's texture map, never handed out */
#define DATA_BYTES (POOL_BYTES - SCRATCH_BYTES)
#define BATCH_MAX (64u * 1024u)
#define RECORDS 64u
#define UNITS 4u                         /* gen2 texture map units (i830_reg.h LOAD_TEXTURE_MAP0 << unit) */
/* Per unit: LOAD_STATE_IMMEDIATE_2 (6), MAP_CUBE (1), MAP_COORD_SET (1);
 * round 7: ENABLES_1 and ENABLES_2 (depth and stencil test and write off),
 * MI_NOOP to a multiple of 16 dwords (the batch's 64-byte alignment). */
#define PROLOGUE_DWORDS 48u
#define PROLOGUE_BYTES (PROLOGUE_DWORDS * 4u)
#define MAPS3 16u                        /* gen3 texture maps and samplers (i915_reg.h 3DSTATE_MAP_STATE mask, 16 bits) */
/* gen3 prologue (round 4): MAP_STATE (2 + 3 x 16), SAMPLER_STATE (2 + 3 x 16),
 * PIXEL_SHADER_PROGRAM (1 + 3), LOAD_STATE_IMMEDIATE_1 S5/S6 (3), padded
 * with MI_NOOP to a multiple of 16 dwords (the client's batch keeps its
 * 64-byte alignment in the shadow, as after the gen2 prologue). */
#define PROLOGUE3_DWORDS 112u
#define PROLOGUE_MAX PROLOGUE3_DWORDS
struct record { struct i915_request *rq; u32 start, bytes; };
struct verifier {
    int (*emit_bb_start)(struct i915_request *, u64, u32, unsigned int);
    struct i915_vma *pool;
    u8 *map;
    u32 head, tail;                       /* bytes of the data area: [tail, head) in use, circular */
    struct record rec[RECORDS];
    unsigned first, count;
    bool gen3, i945;                      /* round 4: the gen3 tables; 945G/945GM texture layouts */
    bool gen2_quarter_lod;                /* 855GM/865G: TM0S3 maximum LOD in quarter levels (map_top_level) */
    u32 prologue_bytes;
    u32 prologue[PROLOGUE_MAX];
    u32 words[BATCH_MAX / 4];
    struct range { u32 start, end; } ranges[512];
    unsigned nranges;
    bool present;                         /* round 9: the batch is the present client's (present.c) */
    bool server;                          /* fx-intelops round 4: the owner's X server's (fbdev.c scanout) */
    u32 scan_pipe;                        /* the pipe of the scan-line loads before a wait */
};
static struct verifier *V;

static int refuse(const char *why, u32 at, u32 dw0)
{
    struct i915_port *p = ciuki_i915_current;
    ciuki_i915_log("[i915] batch refused at dword %u (%08x): %s\n", at, dw0, why);
    if (p) p->stats.refused_batches++;
    return -EACCES;
}
/* The GGTT ranges of the submitting file's objects that this execbuffer
 * lists. eb_move_to_gpu has already made each listed object active on the
 * request (_i915_vma_move_to_active adds &rq->fence to the object's
 * reservation: gem/i915_gem_execbuffer.c 2081-2142, i915_vma.c 1866-1925);
 * while execbuffer runs it holds their locks (its eb_pin_vma pins with
 * PIN_VALIDATE, no pin count: i915_gem_gtt.h 47) and afterwards the
 * request keeps them bound until it retires, so no unbind can move another
 * object under an address the batch names. An object of the file the list
 * leaves out has no such guarantee: a GEM_CLOSE or an eviction could unbind
 * it and reuse its range before the queued batch runs, so its binding is
 * not admitted (fx-i915 round 2 review; libdrm lists every object Mesa
 * relocates against, intel_bufmgr_gem.c drm_intel_gem_bo_process_reloc2). */
static bool used_by(struct drm_i915_gem_object *obj, struct i915_request *rq)
{
    struct dma_resv_iter cursor;
    struct dma_fence *fence;
    dma_resv_for_each_fence(&cursor, obj->base.resv, DMA_RESV_USAGE_BOOKKEEP, fence)
        if (fence == &rq->fence) return true;
    return false;
}
static int client_ranges(struct i915_request *rq)
{
    struct i915_gem_context *ctx = rcu_access_pointer(rq->context->gem_context);
    V->nranges = 0;
    if (!ctx || !ctx->file_priv || !ctx->file_priv->file) return -EACCES;
    struct drm_file *file = ctx->file_priv->file;
    V->present = ciuki_i915_present_client(file);
    V->server = !V->present && ciuki_i915_server_client(file);
    struct drm_gem_object *base;
    int id;
    idr_for_each_entry(&file->object_idr, base, id) {
        struct drm_i915_gem_object *obj = to_intel_bo(base);
        struct i915_vma *vma;
        if (!used_by(obj, rq)) continue;
        list_for_each_entry(vma, &obj->vma.list, obj_link) {
            if (!i915_vma_is_ggtt(vma) || !drm_mm_node_allocated(&vma->node)) continue;
            if (V->nranges == ARRAY_SIZE(V->ranges)) return -E2BIG;
            V->ranges[V->nranges++] = (struct range){ (u32)vma->node.start, (u32)(vma->node.start + obj->base.size) };
        }
    }
    return 0;
}
/* The end of the client binding containing address, or 0. */
static u32 owned_end(u32 address)
{
    for (unsigned i = 0; i < V->nranges; i++)
        if (address >= V->ranges[i].start && address < V->ranges[i].end) return V->ranges[i].end;
    return 0;
}
/* [address, address + bytes) inside one binding of the client. */
static bool owned(u32 address, u64 bytes)
{
    for (unsigned i = 0; i < V->nranges; i++)
        if (address >= V->ranges[i].start && (u64)address + bytes <= V->ranges[i].end) return true;
    return false;
}
/* The batch through the GTT: each entry must map a page of the leased
 * backing (every page the port binds is one). */
static int gtt_copy(void *dst, u32 gpu, u32 bytes)
{
    struct i915_port *p = ciuki_i915_current;
    u8 *out = dst;
    while (bytes) {
        u32 pte = p->io.pte_read(p->io.ctx, gpu >> PAGE_SHIFT), off = gpu & ~PAGE_MASK, n = min_t(u32, bytes, PAGE_SIZE - off);
        struct page *pg = (pte & 1u) ? ciuki_i915_pfn_to_page(pte >> PAGE_SHIFT) : NULL;
        if (!pg) return -EFAULT;
        drm_clflush_virt_range((u8 *)page_address(pg) + off, n);
        memcpy(out, (u8 *)page_address(pg) + off, n);
        out += n; gpu += n; bytes -= n;
    }
    return 0;
}

static u32 len_2d(u32 op)
{
    switch (op) {
    case 0x40: return 5;   /* COLOR_BLT */
    case 0x43: return 6;   /* SRC_COPY_BLT */
    case 0x50: return 6;   /* XY_COLOR_BLT */
    case 0x53: return 8;   /* XY_SRC_COPY_BLT */
    case 0x01: return 8;   /* XY_SETUP_BLT */
    default: return 0;
    }
}
static u32 bpp_bytes(u32 br13) { u32 d = (br13 >> 24) & 3; return d == 3 ? 4 : d ? 2 : 1; }
/* A BR13/BR11 pitch field: signed 16-bit bytes. */
static s32 blt_pitch(u32 v) { return (s16)(v & 0xffff); }
/* Rows y1..y2-1, bytes [xb1, xb2) of each, of a surface at base with row
 * stride `stride` (signed): row y lies at base + y * stride. The touched
 * bytes lie between the first and the last row (the row address is linear
 * in y). Address-register blits pass the signed pitch (rows from the start
 * address, header); XY blits pass |pitch| (the rectangle, header). */
static bool rows_owned(u32 base, s64 stride, u32 y1, u32 y2, u64 xb1, u64 xb2)
{
    if (y2 <= y1 || xb2 <= xb1) return true;             /* nothing touched */
    s64 a = (s64)y1 * stride, b = (s64)(y2 - 1) * stride;
    s64 lo = (s64)base + (a < b ? a : b) + (s64)xb1, hi = (s64)base + (a < b ? b : a) + (s64)xb2;
    return lo >= 0 && hi <= (s64)U32_MAX + 1 && owned((u32)lo, (u64)(hi - lo));
}
static s64 xy_stride(s32 pitch) { return pitch < 0 ? -(s64)pitch : (s64)pitch; }
/* An XY rectangle (x1, y1)-(x2, y2) exclusive of a surface at base/pitch;
 * coordinates with bit 15 set (negative if the hardware reads them signed)
 * are refused. */
static bool rect_owned(u32 base, s32 pitch, u32 cpp, u32 tl, u32 br)
{
    if ((tl | br) & 0x80008000u) return false;
    u32 x1 = tl & 0xffff, y1 = tl >> 16, x2 = br & 0xffff, y2 = br >> 16;
    return rows_owned(base, xy_stride(pitch), y1, y2, (u64)x1 * cpp, (u64)x2 * cpp);
}
/* fx-i915 round 6: the dw0 bits an admitted blit may set besides its
 * type, opcode and length (7:0): BLT_WRITE_ALPHA/RGB (21:20), and
 * XY_TEXT_BYTE_PACKED (16) on the text blit (Mesa 7.11.2 intel_reg.h
 * 241-254). Everything else is refused, notably XY_SRC_TILED (15) and
 * XY_DST_TILED (11): the gen2/gen3 BLT reads tiled surfaces through the
 * fence registers, and a tiled flag would make the hardware read the
 * pitch in dwords (the gen4 rule xf86-video-intel 2.21.15 applies only
 * from gen 040: sna/sna_blt.c 129, 278-285), four times the extent checked
 * here; neither upstream driver sets them on gen2/gen3 (Mesa 7.11.2
 * intel_blit.c 174-181, 311-314, 436-441, 568-571 under #ifndef I915; the
 * SDK never creates a tiled object). */
static bool blt_flags_ok(u32 dw0, u32 op)
{
    u32 allowed = (3u << 20) | 0xffu | (op == 0x31 ? (1u << 16) : 0u);
    return !(dw0 & 0x000fff00u & ~allowed);
}
static int check_2d(const u32 *w, u32 at, u32 len, u32 *setup)
{
    u32 dw0 = w[at], op = (dw0 >> 22) & 0x7f;
    if (!blt_flags_ok(dw0, op)) return refuse("2D command flags (tiling or reserved bits)", at, dw0);
    if (op == 0x31) {                                    /* XY_TEXT_IMMEDIATE_BLT after XY_SETUP_BLT */
        if (len < 3 || !setup[0]) return refuse("text blit without a setup", at, dw0);
        return rect_owned(setup[1], blt_pitch(setup[2]), setup[3], w[at + 1], w[at + 2]) ? 0 : refuse("text blit outside the client", at, dw0);
    }
    u32 fixed = len_2d(op);
    if (!fixed || fixed != len) return refuse("2D command not admitted", at, dw0);
    switch (op) {
    case 0x40: {                                         /* COLOR_BLT: dw2 = height<<16 | width in bytes */
        u32 h = w[at + 2] >> 16, wb = w[at + 2] & 0xffff;
        return rows_owned(w[at + 3], blt_pitch(w[at + 1]), 0, h, 0, wb) ? 0 : refuse("COLOR_BLT outside the client", at, dw0);
    }
    case 0x43: {                                         /* SRC_COPY_BLT: dw4 = source pitch */
        u32 h = w[at + 2] >> 16, wb = w[at + 2] & 0xffff;
        bool ok = rows_owned(w[at + 3], blt_pitch(w[at + 1]), 0, h, 0, wb) && rows_owned(w[at + 5], blt_pitch(w[at + 4]), 0, h, 0, wb);
        return ok ? 0 : refuse("SRC_COPY_BLT outside the client", at, dw0);
    }
    case 0x50:
        return rect_owned(w[at + 4], blt_pitch(w[at + 1]), bpp_bytes(w[at + 1]), w[at + 2], w[at + 3]) ? 0 : refuse("XY_COLOR_BLT outside the client", at, dw0);
    case 0x53: {
        u32 cpp = bpp_bytes(w[at + 1]), tl = w[at + 2], br = w[at + 3], stl = w[at + 5];
        if ((tl | br | stl) & 0x80008000u) return refuse("XY_SRC_COPY_BLT negative coordinate", at, dw0);
        u32 x1 = tl & 0xffff, y1 = tl >> 16, x2 = br & 0xffff, y2 = br >> 16, sx = stl & 0xffff, sy = stl >> 16;
        if (x2 <= x1 || y2 <= y1) return 0;              /* nothing copied */
        bool ok = rect_owned(w[at + 4], blt_pitch(w[at + 1]), cpp, tl, br) &&
                  rows_owned(w[at + 7], xy_stride(blt_pitch(w[at + 6])), sy, sy + (y2 - y1), (u64)sx * cpp, (u64)(sx + x2 - x1) * cpp);
        return ok ? 0 : refuse("XY_SRC_COPY_BLT outside the client", at, dw0);
    }
    case 0x01:                                           /* XY_SETUP_BLT: the text blits' surface */
        /* An 8x8 pattern of up to 4 bytes per pixel (256 bytes). */
        if (blt_pitch(w[at + 1]) < 0) return refuse("XY_SETUP_BLT negative pitch for text blits", at, dw0);
        if (w[at + 7] && !owned(w[at + 7], 256)) return refuse("XY_SETUP_BLT pattern outside the client", at, dw0);
        setup[0] = 1; setup[1] = w[at + 4]; setup[2] = w[at + 1] & 0xffff; setup[3] = bpp_bytes(w[at + 1]);
        return 0;
    }
    return refuse("2D command not admitted", at, dw0);
}

/* ---- round 7: tiled surfaces (lead directive: texture_tiling as upstream's
 * default) ---------------------------------------------------------------
 * Mesa 7.11.2 tiles every texture at least 64 texels wide and every
 * framebuffer-object renderbuffer X (intel_mipmap_tree.c 124-130, intel_fbo.c
 * 162-172) and programs the surface's own tiled bits (i830_texstate.c
 * 168-172 TM0S1_TILED_SURFACE/TILE_WALK, i915_texstate.c 175-179
 * MS3_TILED_SURFACE/TILE_WALK, i915_vtbl.c 528-534 and i830_vtbl.c
 * BUF_3D_TILED_SURFACE/TILE_WALK_Y); Mesa 21.3.9's Gallium i915 does the same
 * (i915_texture_tiling, i915_state_static.c). The 3D engine then addresses
 * the surface in tiles: a tile is tile_width bytes by tile_height rows, the
 * tiles of one tile row side by side across the pitch, so rows [0, R) of a
 * surface at base B with pitch P lie in the tile rows [0, ceil(R / th)):
 * P * ALIGN(R, th) bytes from B. The geometry is the module's own (Linux
 * v6.1.100 gem/i915_gem_tiling.c i915_tiling_ok 148-153: tile width 128 on
 * gen2, 128 for Y on the 945 class (HAS_128_BYTE_Y_TILING), else 512) with
 * the tile size of the generation (2 KiB on gen2, 4 KiB on gen3: libdrm
 * 2.4.33 drm_intel_gem_bo_alloc_tiled height alignments 16 and 8/32,
 * xf86-video-intel 2.21.15 sna/kgem.c kgem_get_tile_size). A pitch that is
 * not a whole number of tiles is refused (Linux never tiles one:
 * i915_tiling_ok; libdrm rounds it up). A base that is not tile-aligned
 * (Mesa 7.11.2 i830_texstate.c 153-157: "probably broken for tiled images
 * with a non-page-aligned offset", the texture's base level) is bounded
 * whichever way the hardware reads it: from the tile boundary below the base
 * (low bits ignored) to the base plus the tile rows (an added offset). */
struct tiling { u32 tw, th, bytes; };   /* tw 0: linear */
static struct tiling tile_geometry(bool tiled, bool walk_y)
{
    if (!tiled) return (struct tiling){ 0, 1, 1 };
    if (!V->gen3) return (struct tiling){ 128, 16, 2048 };
    if (walk_y && V->i945) return (struct tiling){ 128, 32, 4096 };
    return (struct tiling){ 512, 8, 4096 };
}
/* [align_down(base, tile), base + bytes) inside one client binding. */
static bool tiled_owned(u32 base, u64 bytes, const struct tiling *g)
{
    u32 lo = g->tw ? base & ~(g->bytes - 1) : base;
    return (u64)base + bytes <= (u64)U32_MAX + 1 && owned(lo, (u64)base - lo + bytes);
}

/* The 3D state a primitive depends on, set in this batch. */
struct state3d {
    u32 cbuf, cpitch, dbuf, dpitch, dst_vars, rect_at;
    struct tiling ctile, dtile;              /* round 7: the buffers' tiling (BUF_INFO) */
    bool have_cbuf, have_dbuf, have_rect;
    /* Round 7: the depth/stencil tests and writes this batch enabled
     * (_3DSTATE_ENABLES_1/2; the prologue turned all four off). */
    bool depth_test, depth_write, stencil_test, stencil_write;
    u32 xmax, ymax, ox, oy;
    /* Per map unit, set in this batch (the prologue reset the rest). */
    struct { u32 s0, s1, s2, s3; bool loaded; } map[UNITS];
    u8 cube_faces[UNITS];
    bool vector[UNITS];
};
/* The bytes a map unit can read from its base address (header): the
 * widest row of the format, and the rows of the mip chain
 * (i915_miptree_layout_2d: ALIGN(height, 2) rows per level) down to the
 * deepest level the map addresses, or of the cube layout
 * (i915_miptree_layout_cube: 4 x dim rows, faces two rows of dim texels
 * wide, all levels inside).
 * The deepest level (round 4, the parent's WGL repro: a single-level 32x32
 * map in a 4 KiB object was refused for its whole chain): TM0S3's
 * "MIN_MIP" field carries the maximum addressable (smallest resolution)
 * LOD, as Mesa 7.11.2 i830_texstate.c 259-276 programs it ("We get one
 * field with fraction bits for the maximum addressable (smallest
 * resolution) LOD. Use it to cover both MAX_LEVEL and MAX_LOD"): on the
 * 855GM and 865G in quarter levels at TM0S3_MIN_MIP_SHIFT 3 (4.2 fixed
 * point, mask 0x3f << 3), on the 830M and 845G in whole levels at
 * TM0S3_MIN_MIP_SHIFT_830 5 (i830_reg.h 606-611); a fraction rounds up.
 * TM0S2_BASE_MIP_LEVEL (shift 1, i830_reg.h 588; Mesa programs 0) is
 * added (whether the hardware counts the maximum from the base level or
 * from level 0 is not documented publicly: the sum covers both).
 * Without mip filtering (TM0S3 MIP_FILTER = MIPFILTER_NONE, i830_reg.h
 * 591-595) the sampler reads the base level only: Mesa programs that for
 * the GL_NEAREST and GL_LINEAR minification filters (i830_texstate.c
 * 195-202) while the maximum LOD field still carries the texture object's
 * whole chain (texobj.c 491-493: _MaxLevel = baseLevel + maxLog2 whatever
 * the filter) and its miptree holds level 0 only (the WGL full-stack
 * repro: a level-0-only 32x32 RGBA map in a 4 KiB object, S3 0x140000a0). */
static u32 map_top_level(u32 s2, u32 s3)
{
    u32 base = (s2 >> 1) & 0xf;
    if (!((s3 >> 30) & 3)) return base;                  /* MIPFILTER_NONE */
    u32 top = V->gen2_quarter_lod ? (((s3 >> 3) & 0x3f) + 3) / 4 : (s3 >> 5) & 0x3f;
    return top + base;
}
static u64 map_extent(u32 s1, u32 s2, u32 s3, bool cube, const struct tiling *g)
{
    u32 h = ((s1 >> 21) & 0x7ff) + 1, w = ((s1 >> 10) & 0x7ff) + 1, pitch = (((s2 >> 21) & 0x7ff) + 1) * 4;
    u32 fmt = (s1 >> 6) & 7, mt = (s1 >> 3) & 7;
    u64 row;
    switch (fmt) {                                       /* i830_reg.h MAPSURF_* */
    case 2: case 4: case 5: row = 2ull * w; break;       /* 16BIT, 411, 422 */
    case 3: row = 4ull * w; break;                       /* 32BIT */
    case 6:                                              /* COMPRESSED: a row of 4x4 (FXT1 8x4) blocks */
        row = mt == 0 ? DIV_ROUND_UP(w, 4) * 8ull : mt == 3 ? DIV_ROUND_UP(w, 8) * 16ull : DIV_ROUND_UP(w, 4) * 16ull;
        break;
    default: row = w; break;                             /* 8BIT, 8/4BIT_INDEXED */
    }
    u64 rows = 0;
    if (cube) rows = 4ull * h;
    else {
        u32 top = map_top_level(s2, s3);
        for (u32 l = 0, d = max(w, h); ; l++, d >>= 1) {
            u32 lh = max(h >> l, 1u);
            rows += ALIGN(lh, 2);
            if (d <= 1 || l >= top) break;
        }
    }
    if (g->tw) return ALIGN(rows, (u64)g->th) * pitch;       /* round 7: whole tile rows */
    return (rows - 1) * pitch + (cube ? 2 : 1) * row;
}
static int check_maps(const struct state3d *s, u32 at, u32 dw0)
{
    for (unsigned u = 0; u < UNITS; u++) {
        if (!s->map[u].loaded) continue;
        bool cube = s->cube_faces[u] || s->vector[u];
        /* Round 7: TM0S1_TILED_SURFACE (1) and TM0S1_TILE_WALK (0),
         * i830_reg.h 577-578; the pitch a whole number of tiles. */
        struct tiling g = tile_geometry(s->map[u].s1 & 2u, s->map[u].s1 & 1u);
        u32 pitch = (((s->map[u].s2 >> 21) & 0x7ff) + 1) * 4;
        if (g.tw && pitch % g.tw) return refuse("tiled texture map pitch not a whole number of tiles", at, dw0);
        u64 bytes = map_extent(s->map[u].s1, s->map[u].s2, s->map[u].s3, cube, &g);
        u32 base = s->map[u].s0 & 0xfffffffcu;
        if (!tiled_owned(base, bytes, &g)) {
            /* The record a tester log needs to tell a client's layout from
             * the verifier's reading of it. */
            ciuki_i915_log("[i915] map unit %u: base %08x S1 %08x S2 %08x S3 %08x cube %d extent %llu, client binding end %08x\n",
                           u, base, s->map[u].s1, s->map[u].s2, s->map[u].s3, cube, (unsigned long long)bytes,
                           owned_end(base));
            return refuse(cube ? "cube map outside the client" : "texture map outside the client", at, dw0);
        }
    }
    return 0;
}
/* The largest drawing rectangle a buffer covers (inclusive maxima, as the
 * hardware reads them: Intel's i830 DDX programs width-1/height-1,
 * xf86-video-intel 2.9.1 i830_render.c 556-557).
 * fx-i915 round 6: the maxima are buffer coordinates, not offsets from the
 * drawing-rectangle origin. Every upstream driver programs min = origin =
 * the drawing offset and max = offset + size - 1: Mesa 7.11.2 i915_vtbl.c
 * 664-669 (DRAWRECT3 = DRAWRECT5 = draw_offset, DRAWRECT4 = Width + draw_x
 * - 1), i830_vtbl.c (the same with Width + draw_x), Mesa 21.3.9
 * i915_state_static.c 123-125 (draw_size = width - 1 + x); a maximum read
 * relative to the origin would put every rendering into a mip level or cube
 * face of a texture (draw offset != 0) at twice its offset. So the bound is
 * max <= the buffer's last column/row, whatever the origin; an origin
 * outside the buffer is still refused (no upstream driver programs one).
 * The round-2..5 reading (max + origin) narrowed such renderings to
 * nothing. */
/* Round 7: a tiled buffer's rows are whole tile rows inside the binding,
 * from its base (tiled_owned: the tile boundary below the base too). */
static bool buffer_limits(u32 base, u32 pitch, u32 cpp, const struct tiling *g, const struct state3d *s, u32 *xmax,
                          u32 *ymax)
{
    u32 end = owned_end(base);
    if (!end || !pitch || pitch / cpp <= s->ox) return false;
    if (g->tw && (pitch % g->tw || !tiled_owned(base, 1, g))) return false;
    u32 rows = g->tw ? (u32)(div_u64(end - base, (u64)pitch * g->th) * g->th) : (end - base) / pitch;
    if (rows <= s->oy) return false;
    *xmax = min(*xmax, pitch / cpp - 1);
    *ymax = min(*ymax, rows - 1);
    return true;
}
/* A primitive draws inside the drawing rectangle into the colour and
 * depth buffers: the rectangle is narrowed (in the verified copy) to what
 * both buffers cover. Mesa 7.11.2's i830 path programs one past the
 * drawable (i830_vtbl.c 694-696); pixels there are outside the drawable,
 * so the narrowing never changes its output. Nothing is ever widened. */
static int check_buffers(struct state3d *s, u32 at, u32 dw0)
{
    u32 ccpp = ((s->dst_vars >> 8) & 0xf) == 3 ? 4 : 2, dcpp = ((s->dst_vars >> 2) & 3) >= 2 ? 4 : 2;
    u32 xmax = s->xmax, ymax = s->ymax;
    bool depth = s->depth_test || s->depth_write || s->stencil_test || s->stencil_write;
    if (!buffer_limits(s->cbuf, s->cpitch, ccpp, &s->ctile, s, &xmax, &ymax) ||
        (depth && !buffer_limits(s->dbuf, s->dpitch, dcpp, &s->dtile, s, &xmax, &ymax)))
        return refuse("3D buffer outside the client", at, dw0);
    if (xmax != s->xmax || ymax != s->ymax) {
        V->words[s->rect_at] = (ymax << 16) | xmax;
        s->xmax = xmax; s->ymax = ymax;
        if (ciuki_i915_current) ciuki_i915_current->stats.clamped_rects++;
    }
    return 0;
}
/* fx-i915 round 6: exact lengths. Linux runs gen2/gen3 batches unparsed,
 * so the verifier's reading of a command's length must be the hardware's:
 * where the hardware's length field could be narrower or wider than the
 * bits a command needs, a length the upstream driver never emits could
 * make the two parsers disagree, and what the verifier took for data would
 * run as commands. Every variable-length 3D command is therefore admitted
 * only with the lengths of the upstream decoder's table (libdrm 2.4.33 and
 * 2.4.110 intel/intel_decode.c decode_3d_1d opcodes_3d_1d: min/max length,
 * from the 16-bit field, i830_only entries on gen2 only), and with the
 * dw0 bits above its length field clear where no upstream driver sets
 * them (len_bits_ok). */
static bool len_1d(u32 sub, u32 len, bool gen3)
{
    static const struct { u8 sub, gen2_only, min, max; } table[] = {
        { 0x86, 0, 4, 4 }, { 0x88, 0, 2, 2 }, { 0x99, 0, 2, 2 }, { 0x9a, 0, 2, 2 }, { 0x98, 0, 2, 2 },
        { 0x97, 0, 2, 2 }, { 0x9d, 0, 65, 65 }, { 0x9e, 0, 4, 4 }, { 0x89, 0, 4, 4 }, { 0x8f, 0, 2, 16 },
        { 0x83, 0, 2, 2 }, { 0x8c, 1, 2, 2 }, { 0x8b, 1, 2, 2 }, { 0x8d, 1, 3, 3 }, { 0x01, 1, 2, 2 },
        { 0x02, 1, 2, 2 },
    };
    for (unsigned i = 0; i < ARRAY_SIZE(table); i++)
        if (table[i].sub == sub && !(gen3 && table[i].gen2_only)) return len >= table[i].min && len <= table[i].max;
    return false;
}
/* The fixed-length commands with a 4-bit length field (BUF_INFO, DST_BUF_VARS,
 * DRAW_RECT, SCISSOR_RECT, CLEAR_PARAMETERS): bits 15:4 clear (Mesa 7.11.2
 * intel_reg.h, i830_reg.h, i915_reg.h and Mesa 21.3.9 i915_reg.h set none). */
static bool len_bits_ok(u32 dw0) { return !(dw0 & 0xfff0u); }
static int check_3d(const u32 *w, u32 at, u32 len, struct state3d *s)
{
    u32 dw0 = w[at], op = (dw0 >> 24) & 0x1f, sub = (dw0 >> 16) & 0xff;
    if (op == 0x1d && (sub == 0x8e || sub == 0x85 || sub == 0x80 || sub == 0x81 || sub == 0x9c) && !len_bits_ok(dw0))
        return refuse("3DSTATE reserved length bits", at, dw0);
    if (op == 0x1f) {                                    /* 3DPRIMITIVE */
        if (dw0 & (1u << 23)) return refuse("indirect 3DPRIMITIVE (gen2 classic Mesa is inline only)", at, dw0);
        if (((dw0 >> 18) & 0x1f) > 0x8) return refuse("3DPRIMITIVE type not admitted", at, dw0);
        /* Round 7: the depth buffer only when a depth or stencil test or
         * write is on (Mesa 7.11.2 i830_vtbl.c 507-512 emits no depth
         * BUF_INFO for a framebuffer without depth, as gen3's rule). */
        bool depth = s->depth_test || s->depth_write || s->stencil_test || s->stencil_write;
        if (!s->have_cbuf || (depth && !s->have_dbuf) || !s->have_rect)
            return refuse("primitive before the buffers of this batch", at, dw0);
        int e = check_maps(s, at, dw0);
        return e ? e : check_buffers(s, at, dw0);
    }
    if (op == 0x1c) {                                    /* decode_3d_1c */
        u32 unit = (dw0 >> 16) & 7;                      /* i830_reg.h MAP_UNIT */
        switch ((dw0 >> 19) & 0x1f) {
        case 0x11: case 0x10: case 0x05: return 0;
        case 0x0a:                                       /* _3DSTATE_MAP_CUBE: face enables 5:0 */
            if (unit >= UNITS) return refuse("MAP_CUBE unit", at, dw0);
            s->cube_faces[unit] = dw0 & 0x3f;
            return 0;
        case 0x01:                                       /* _3DSTATE_MAP_COORD_SET */
            if (unit >= UNITS) return refuse("MAP_COORD_SET unit", at, dw0);
            if (dw0 & (1u << 15)) s->vector[unit] = ((dw0 >> 11) & 7) >= 2;   /* ENABLE_TEXCOORD_PARAMS; VECTOR or reserved */
            return 0;
        }
        return refuse("3DSTATE 0x1c not admitted", at, dw0);
    }
    /* Round 7: _3DSTATE_ENABLES_1 (0x03) and _ENABLES_2 (0x04), single
     * dwords with a modify bit above each value bit (i830_reg.h 106-152):
     * stencil test 21/20 and depth test 1/0; stencil write 21/20 and depth
     * write 1/0. */
    if (op == 0x03 || op == 0x04) {
        bool *stencil = op == 0x03 ? &s->stencil_test : &s->stencil_write, *depth = op == 0x03 ? &s->depth_test : &s->depth_write;
        if (dw0 & (1u << 21)) *stencil = dw0 & (1u << 20);
        if (dw0 & (1u << 1)) *depth = dw0 & 1u;
        return 0;
    }
    if (op != 0x1d) {                                    /* decode_3d_i830 single-dword states */
        static const u8 single[] = { 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x15, 0x16 };
        for (unsigned i = 0; i < ARRAY_SIZE(single); i++) if (single[i] == op) return 0;
        return refuse("3D command not admitted", at, dw0);
    }
    switch (sub) {
    case 0x8e: {                                         /* 3DSTATE_BUF_INFO */
        if (len != 3) break;
        u32 id = (w[at + 1] >> 24) & 0xf, pitch = w[at + 1] & 0x3ffc;
        /* Round 7: BUF_3D_TILED_SURFACE (22) and TILE_WALK_Y (21) admitted
         * (buffer_limits bounds the tile rows); BUF_3D_USE_FENCE (23)
         * refused (intel_reg.h 214-217). */
        if (w[at + 1] & (1u << 23)) return refuse("fenced 3D buffer (BUF_3D_USE_FENCE)", at, dw0);
        struct tiling g = tile_geometry(w[at + 1] & (1u << 22), w[at + 1] & (1u << 21));
        if (id == 3) { s->cbuf = w[at + 2]; s->cpitch = pitch; s->ctile = g; s->have_cbuf = true; }
        else if (id == 7) { s->dbuf = w[at + 2]; s->dpitch = pitch; s->dtile = g; s->have_dbuf = true; }
        else return refuse("BUF_INFO buffer id not admitted", at, dw0);
        return owned(w[at + 2], 1) ? 0 : refuse("BUF_INFO outside the client", at, dw0);
    }
    case 0x85: if (len != 2) break; s->dst_vars = w[at + 1]; return 0;   /* DST_BUF_VARS */
    case 0x80: if (len != 5) break;                                     /* DRAW_RECT */
        s->xmax = w[at + 3] & 0xffff; s->ymax = w[at + 3] >> 16; s->ox = w[at + 4] & 0xffff; s->oy = w[at + 4] >> 16;
        s->rect_at = at + 3;
        if (s->ox > 2048 || s->oy > 2048) return refuse("DRAW_RECT origin", at, dw0);
        s->have_rect = true; return 0;
    case 0x81: if (len != 3) break; return 0;                           /* SCISSOR_RECT */
    case 0x04: {                                                        /* LOAD_STATE_IMMEDIATE_1 */
        if (dw0 & 0xe000u) return refuse("LOAD_STATE_IMMEDIATE_1 reserved bits", at, dw0);   /* S0..S8: bits 4-12 */
        if (dw0 & (1u << 4)) return refuse("vertex buffer S0 (gen2 classic Mesa is inline only)", at, dw0);
        u32 n = 0;
        for (u32 b = 4; b <= 12; b++) n += !!(dw0 & (1u << b));
        return n + 1 == len ? 0 : refuse("LOAD_STATE_IMMEDIATE_1 length", at, dw0);
    }
    case 0x03: {                                                        /* LOAD_STATE_IMMEDIATE_2 (i830_reg.h 521-) */
        u32 i = 1;
        if (dw0 & 0x8030u) return refuse("LOAD_STATE_IMMEDIATE_2 reserved bits", at, dw0);    /* flags 6-14, length 3:0 */
        if (dw0 & (1u << 6)) i++;                                       /* LOAD_GLOBAL_COLOR_FACTOR */
        for (u32 unit = 0; unit < UNITS; unit++) {
            if (!(dw0 & (1u << (11 + unit)))) continue;
            if (i + 5 > len) return refuse("LOAD_STATE_IMMEDIATE_2 length", at, dw0);
            u32 s0 = w[at + i], s1 = w[at + i + 1], s2 = w[at + i + 2], s3 = w[at + i + 3];
            /* TM0S0_USE_FENCE (i830_reg.h 526) refused; round 7: a tiled map
             * (TM0S1_TILED_SURFACE, 577) is checked with its tile rows at
             * each primitive (check_maps). */
            if (s0 & 2u) return refuse("fenced texture map (TM0S0_USE_FENCE)", at, dw0);
            /* The extent depends on cube state that may follow in the
             * batch: checked at each primitive (check_maps). */
            s->map[unit].s0 = s0; s->map[unit].s1 = s1; s->map[unit].s2 = s2; s->map[unit].s3 = s3;
            s->map[unit].loaded = true;
            i += 5;
        }
        return i == len ? 0 : refuse("LOAD_STATE_IMMEDIATE_2 length", at, dw0);
    }
    /* decode_3d_1d's table entries valid on gen2: data only, with the
     * table's lengths (round 6: exact, len_1d). */
    case 0x86: case 0x88: case 0x99: case 0x9a: case 0x98: case 0x97: case 0x89: case 0x8f: case 0x83:
    case 0x8c: case 0x8b: case 0x8d: case 0x01: case 0x02:
        return len_1d(sub, len, false) ? 0 : refuse("3DSTATE length outside the upstream table", at, dw0);
    case 0x9c: return len == 7 ? 0 : refuse("CLEAR_PARAMETERS length", at, dw0);   /* decode_3d_1d 0x9c: 7 */
    /* _3DSTATE_COLOR_FACTOR_N_CMD(stage), one colour per texture blend
     * stage (Mesa 7.11.2 i830_reg.h 53-54, emitted by i830_texblend.c
     * 90-91; absent from libdrm 2.4.33's decoder table). Data only. */
    case 0x90: case 0x91: case 0x92: case 0x93:
        if (len != 2) break;
        return 0;
    default: break;
    }
    return refuse("3DSTATE 0x1d not admitted", at, dw0);
}
static u32 command_len(u32 dw0)
{
    u32 type = dw0 >> 29;
    if (type == 0) return 1;                             /* every admitted MI command is one dword */
    if (type == 2) return (dw0 & 0xff) + 2;
    if (type != 3) return 0;
    u32 op = (dw0 >> 24) & 0x1f, sub = (dw0 >> 16) & 0xff;
    if (op == 0x1f) return (dw0 & (1u << 23)) ? 2u : (dw0 & 0x3ffffu) + 2u;
    if (op != 0x1d) return 1;
    switch (sub) {
    case 0x04: case 0x03: case 0x85: case 0x8e: case 0x80: case 0x81: case 0x9c: return (dw0 & 0xf) + 2;
    case 0x00: case 0x01: return (dw0 & 0x3f) + 2;
    default: return (dw0 & 0xffff) + 2;
    }
}
/* ==== gen3 (915G, 915GM, 945G, 945GM): round 4, port plan P6 ===============
 * The same principles as gen2 (header), built from the upstream command
 * definitions of the gen3 3D pipeline: libdrm 2.4.110 intel/intel_decode.c
 * (decode_mi 224-300, decode_3d 2540-2600: the single-dword states of
 * opcodes_3d; decode_3d_1c 588-616: DEPTH_SUBRECTANGLE_DISABLE and
 * SCISSOR_ENABLE; decode_3d_1d 1266-2240 with its table opcodes_3d_1d minus
 * the i830_only entries; decode_3d_primitive 2281-) and Mesa 21.3.9
 * src/gallium/drivers/i915/i915_reg.h (the field encodings, cited per use
 * below). No gen3 PRM is public; the encodings are the ones the upstream
 * driver programs and the upstream decoder reads.
 *
 * State without a context image. Linux v6.1.100 gives the gen2 and gen3
 * render engines no hardware context (gt/intel_engine_cs.c 314-318:
 * intel_engine_context_size returns 0 for GRAPHICS_VER 2 and 3), so every
 * 3D state register keeps the previous batch's value, possibly another
 * client's. The address-bearing and address-interpreting state is handled
 * as on gen2:
 *  - colour and depth buffers (3DSTATE_BUFFER_INFO) and the drawing
 *    rectangle: a primitive needs the colour buffer and the rectangle set
 *    in the same batch, and the depth buffer too when the depth or stencil
 *    test or write is enabled (S5/S6 of LOAD_STATE_IMMEDIATE_1, i915_reg.h
 *    391-392, 401, 411) or a CLEAR_RECT clears depth or stencil
 *    (CLEARPARAM_WRITE_DEPTH/STENCIL, 111-113); the rectangle is narrowed to
 *    what the buffers cover (check_buffers, as gen2);
 *  - texture maps (3DSTATE_MAP_STATE), the sampler-to-map binding
 *    (3DSTATE_SAMPLER_STATE SS3 TEXTUREMAP_INDEX, 819-820) and the sampler
 *    types the pixel shader declares (DCL S n 2D/CUBE/VOLUME, 640-652),
 *    which together decide which bytes a texture fetch reads: every shadow
 *    starts with a kernel prologue (build_prologue3) that loads all 16 maps
 *    with a 1x1 32-bit map in the kernel's scratch page, binds sampler n to
 *    map n, loads a pixel shader that samples nothing (MOV oC, C0) and
 *    clears S5/S6 (no depth or stencil test or write, no colour write).
 *    At each primitive every sampler the active program declares is checked
 *    against the map it is bound to, with the extent the declared type reads
 *    under the layout Mesa 21.3.9 gives the chip (map_extent3);
 *  - the vertex buffer of S0 is read only by indirect primitives. Mesa
 *    21.3.9's Gallium i915 draws inline (the draw module's render stage,
 *    i915_context.c 218-222; the vbuf stage only with the DBG_VBUF debug
 *    flag); round 6: Mesa 7.11.2's classic i915 context (E7221, lead
 *    decision of round 6) draws from a vertex buffer, intel_tris.c
 *    intel_flush_prim 243-276: LOAD_STATE_IMMEDIATE_1 S0 (the buffer's
 *    relocation) and S1 (vertex width and pitch) then 3DPRIMITIVE
 *    PRIM_INDIRECT | PRIM_INDIRECT_SEQUENTIAL with the vertex count and a
 *    start-vertex dword. Sequential indirect primitives are admitted when
 *    S0, S1 and the vertex format (S2, S4) were set in the same batch
 *    (i915_vtbl.c i915_new_batch 826-840 resets current_vb_bo and
 *    current_vertex_size, so Mesa emits S0/S1 before the first primitive of
 *    every batch, after the context state that carries S2/S4) and the
 *    vertices they read lie in one binding of the client (check_vertices3);
 *    PRIM_INDIRECT_ELTS (indices) is refused (Mesa 7.11.2 never emits it);
 *  - 3DSTATE_LOAD_INDIRECT is admitted only when it loads nothing (Mesa's
 *    invariant state, i915_state_emit.c 90-93: "disable indirect state for
 *    now"); with any state bit it would read state blocks from memory.
 * Mesa re-emits all of its state at the start of every batch
 * (i915_flush.c 82-85; Mesa 7.11.2 i915_vtbl.c i915_new_batch marks all
 * state dirty), so the prologue never hides state Mesa relies on.
 * Round 6 (the classic driver's batches, E7221):
 *  - samplers: the sampler's SS2 mip filter is kept per sampler (the
 *    prologue's is MIPFILTER_NONE); without mip filtering the sampler reads
 *    the base level only, whatever MS4 MAX_LOD says: Mesa 7.11.2
 *    i915_texstate.c 185-190 programs MAX_LOD from the texture object's
 *    whole chain (texobj.c _MaxLevel) while intel_tex_validate.c keeps a
 *    GL_NEAREST/GL_LINEAR texture's miptree at its base level (the gen2
 *    rule of map_top_level);
 *  - the 915-class 2D layout is the one Mesa's classic driver gives the
 *    chip for its whole life (Mesa 7.11.2 and 21.3.9 i915_tex_layout.c
 *    i915_miptree_layout_2d: each level ALIGN(height, 2) rows below the
 *    previous, compressed levels ALIGN(height, 4) / 4 block rows; the
 *    sampler reads the map's own width/height of MS3, an NPOT rectangle map
 *    its actual rows), see map_extent3;
 *  - exact lengths and reserved bits (len_1d, len_bits_ok, command_len3);
 *    the pixel-shader program length is the 9-bit field both Mesa drivers
 *    program (Mesa 7.11.2 i915_vtbl.c asserts Program[0] & 0x1ff; up to 123
 *    instructions, 370 dwords: libdrm 2.4.110 decode_3d_1d 2007-2013 accepts
 *    up to 370 although it masks 8 bits), bits 15:9 refused. */
#define LSI_S5 5u
#define LSI_S6 6u
struct state915 {
    u32 cbuf, cpitch, dbuf, dpitch, dst_vars, rect_at;
    struct tiling ctile, dtile;          /* round 7: the buffers' tiling (BUFFER_INFO) */
    bool have_cbuf, have_dbuf, have_rect, have_clear;
    u32 xmax, ymax, ox, oy;
    u32 s5, s6, clear_flags;
    u32 s[8];                            /* round 6: LOAD_STATE_IMMEDIATE_1 S0..S7 of this batch */
    u8 s_set;                            /* the S registers this batch loaded */
    u32 ss2[MAPS3];                      /* round 6: SS2 per sampler (mip filter); prologue: 0 */
    struct { u32 ms2, ms3, ms4; bool loaded; } map[MAPS3];
    u8 sampler_map[MAPS3];
    u8 sampler_type[MAPS3];              /* D0_SAMPLE_TYPE of the active program */
    u16 declared;                        /* samplers the active program declares */
};
static void state915_init(struct state915 *s)
{
    memset(s, 0, sizeof(*s));            /* the prologue's S5/S6 are 0, its program declares no sampler */
    for (u32 i = 0; i < MAPS3; i++) s->sampler_map[i] = (u8)i;
}
/* decode_3d_1d lengths (intel_decode.c 1303-2240) and the opcodes_3d_1d
 * table's (dw0 & 0xffff) + 2; decode_3d and decode_3d_1c entries are one
 * dword; 3DPRIMITIVE inline (dw0 & 0x3ffff) + 2 (decode_3d_primitive). */
static u32 command_len3(u32 dw0)
{
    u32 type = dw0 >> 29;
    if (type == 0) return 1;
    if (type == 2) return (dw0 & 0xff) + 2;
    if (type != 3) return 0;
    u32 op = (dw0 >> 24) & 0x1f, sub = (dw0 >> 16) & 0xff;
    if (op == 0x1f) return (dw0 & (1u << 23)) ? 2u : (dw0 & 0x3ffffu) + 2u;
    if (op != 0x1d) return 1;
    switch (sub) {
    case 0x07: return (dw0 & 0xff) + 1;                  /* LOAD_INDIRECT: 0 means one dword */
    case 0x04: case 0x85: case 0x8e: case 0x81: case 0x80: case 0x9c: return (dw0 & 0xf) + 2;
    case 0x00: case 0x01: return (dw0 & 0x3f) + 2;       /* MAP_STATE, SAMPLER_STATE */
    case 0x05: return (dw0 & 0x1ff) + 2;                 /* PIXEL_SHADER_PROGRAM (round 6: 9 bits, gen3 block) */
    case 0x06: return (dw0 & 0xff) + 2;                  /* PIXEL_SHADER_CONSTANTS */
    default: return (dw0 & 0xffff) + 2;
    }
}
/* Round 6: the dwords one vertex of the S2/S4 format holds (libdrm 2.4.110
 * decode_3d_primitive 2380-2460: position by S4 VFMT_XYZ/XYZW/XY/XYW,
 * diffuse, specular/fog, point width, then per texture coordinate set the
 * S2 TEXCOORDFMT 2D 2, 3D 3, 4D 4, 1D 1, 2D_16 1, 4D_16 2, NOT_PRESENT 0;
 * Mesa 7.11.2 intel_reg.h 108-159). What the upstream decoder does not
 * know (another position code, a reserved texture-coordinate code, the
 * DEPTH_OFFSET and FOG_PARAM dwords) is counted at its widest, so the bound
 * holds whichever way the hardware reads it. */
static u32 vertex_dwords3(u32 s2, u32 s4)
{
    static const u8 pos[8] = { 4, 3, 4, 2, 3, 4, 4, 4 };
    u32 n = pos[(s4 >> 6) & 7];
    n += !!(s4 & (1u << 12)) + !!(s4 & (1u << 11)) + !!(s4 & (1u << 10)) + !!(s4 & (1u << 9)) + !!(s4 & (1u << 2));
    for (u32 t = 0; t < 8; t++) {
        u32 f = (s2 >> (4 * t)) & 0xf;
        n += f == 0 ? 2 : f == 1 ? 3 : f == 2 ? 4 : f == 3 || f == 4 ? 1 : f == 5 ? 2 : f == 0xf ? 0 : 4;
    }
    return n;
}
/* Bytes per block and the block size of a map format (MS3 MAPSURF and MT
 * fields, i915_reg.h 688-738; 4BIT_INDEXED counted as one byte per texel). */
static void map_format(u32 ms3, u32 *bpb, u32 *bw, u32 *bh, bool *compressed)
{
    u32 surf = (ms3 >> 7) & 7, mt = (ms3 >> 3) & 0xf;
    *bw = *bh = 1; *compressed = false;
    switch (surf) {
    case 2: case 5: *bpb = 2; break;                     /* 16BIT, 422 */
    case 3: *bpb = 4; break;                             /* 32BIT */
    case 6:                                              /* COMPRESSED: DXT1 8 bytes / 4x4, DXT2-5 16, FXT1 16 / 8x4 */
        *compressed = true; *bh = 4;
        *bw = mt == 3 ? 8 : 4;
        *bpb = mt == 0 || mt == 4 ? 8 : 16;
        break;
    default: *bpb = 1; break;                            /* 8BIT, 4BIT_INDEXED */
    }
}
static u32 nblocks(u32 v, u32 b) { return (v + b - 1) / b; }
static u32 pot(u32 v) { u32 r = 1; while (r < v) r <<= 1; return r; }
/* The bytes a map can read from its MS2 address when sampled as `type`
 * (D0_SAMPLE_TYPE: 0 2D, 1 CUBE, 2 VOLUME), with the MS3/MS4 it was loaded
 * with: the layout Mesa 21.3.9 gives the chip (i915_resource_texture.c:
 * 915 i915_texture_layout_2d 361-387 and _3d 389-431, 945
 * i945_texture_layout_2d 462-523 and _3d 525-580, cube i9x5 325-353 and
 * i945 compressed 642-700), computed from the map's own fields as the
 * hardware reads them (sizes rounded to powers of two as Mesa lays them
 * out; i915_state_sampler.c update_map 281-338). The levels read: an NPOT
 * map has one (Mesa: "i915 doesn't support NPOT with mipmaps", 294-303);
 * otherwise up to MS4 MAX_LOD in quarter levels, rounded up (Mesa programs
 * num_levels * 4, 291). 0: not admitted. */
static u64 map_extent3(u32 ms3, u32 ms4, u32 type, bool i945, const struct tiling *g)
{
    u32 w = ((ms3 >> 10) & 0x7ff) + 1, h = ((ms3 >> 21) & 0x7ff) + 1, pitch = (((ms4 >> 21) & 0x7ff) + 1) * 4;
    u32 max_lod = (ms4 >> 9) & 0x3f, d = (ms4 & 0xff) + 1, bpb, bw, bh;
    bool compressed;
    map_format(ms3, &bpb, &bw, &bh, &compressed);
    bool npot = (w & (w - 1)) || (h & (h - 1));
    u32 wp = pot(w), hp = pot(h), dp = pot(d), chain = 0;
    for (u32 m = max(wp, max(hp, type == 2 ? dp : 1)); m > 1; m >>= 1) chain++;
    u32 top = npot ? 0 : min((max_lod + 3) / 4, chain);
    u64 rows = 0, cols = 0;                              /* in blocks */
    if (type == 1) {                                     /* CUBE: square faces, double pitch */
        u32 n = nblocks(wp, bw);
        rows = 4ull * n + (compressed && i945 ? 1 : 0);
        cols = max(2u * n, compressed && i945 ? 28u : 0u);
    } else if (type == 2) {                              /* VOLUME */
        if (i945) {
            u32 pack_x = pitch / bpb, pack_nr = 1, pack_y = max(nblocks(hp, bh), 2u), dl = dp;
            for (u32 l = 0; l <= top; l++) {
                rows += (u64)nblocks(dl, pack_nr) * pack_y;
                if (pack_x > 4) { pack_x >>= 1; pack_nr <<= 1; }
                if (pack_y > 2) pack_y >>= 1;
                dl = max(dl >> 1, 1u);
            }
            cols = pitch / bpb;
        } else {
            u64 stack = 0;
            for (u32 l = 0; l <= max(8u, top); l++) stack += max(2u, nblocks(max(hp >> l, 1u), bh));
            rows = stack * dp;
            cols = nblocks(wp, bw);
        }
    } else {                                             /* 2D */
        u32 ay = compressed ? 1 : 2, ax = compressed ? 1 : 4;
        if (i945) {
            u32 x = 0, y = 0, nx = nblocks(wp, bw), ny = nblocks(hp, bh);
            for (u32 l = 0; l <= top; l++) {
                rows = max(rows, (u64)y + ny);
                cols = max(cols, (u64)x + nx);
                if (l == 1) x += nx; else y += ny;       /* level 2 on the right of level 1 */
                u32 lw = max(wp >> (l + 1), 1u), lh = max(hp >> (l + 1), 1u);
                nx = ALIGN(nblocks(lw, bw), ax); ny = ALIGN(nblocks(lh, bh), ay);
            }
        } else {
            /* Round 6: the 915-class layout the hardware reads, Mesa's
             * classic i915_miptree_layout_2d (header): level l at the sum of
             * the rows of the levels above it, ALIGN(height_l, 2) each
             * (ALIGN(height_l, 4) / 4 block rows compressed); the deepest
             * level read takes its own rows. The map's own MS3 width and
             * height (an NPOT rectangle map has one level). The round-4
             * reading (level 1 below max(width, height) rows, from the Gallium
             * layout's nblocksy(width) at i915_resource_texture.c 367) refused
             * every wide map of the classic driver; the Gallium layout stays
             * inside this bound wherever it is at least as large (square and
             * wide maps: it allocates max(width, height) rows for level 0). */
            u32 hl = npot ? h : hp;
            for (u32 l = 0; l < top; l++) rows += ALIGN(nblocks(max(hl >> l, 1u), bh), ay);
            rows += nblocks(max(hl >> top, 1u), bh);
            cols = nblocks(npot ? w : wp, bw);
        }
    }
    if (!rows) return 0;
    u64 last = cols * bpb;
    if (g->tw) return last > pitch ? 0 : ALIGN(rows, (u64)g->th) * pitch;    /* round 7: whole tile rows */
    return (rows - 1) * pitch + max((u64)pitch, last);
}
static int check_maps3(const struct state915 *s, u32 at, u32 dw0)
{
    for (u32 n = 0; n < MAPS3; n++) {
        if (!(s->declared & (1u << n))) continue;
        u32 m = s->sampler_map[n];
        if (m >= MAPS3) return refuse("sampler bound to a map index beyond 15", at, dw0);
        if (!s->map[m].loaded) continue;                 /* the prologue's 1x1 map in the scratch page */
        /* Round 6: SS2 MIP_FILTER NONE (i915_reg.h 666-670) reads the base
         * level only: the map is checked with MAX_LOD 0. */
        u32 ms4 = (s->ss2[n] >> 20) & 3 ? s->map[m].ms4 : s->map[m].ms4 & ~(0x3fu << 9);
        /* Round 7: MS3_TILED_SURFACE (1) and MS3_TILE_WALK (0), i915_reg.h
         * 635-636; the pitch a whole number of tiles. */
        struct tiling g = tile_geometry(s->map[m].ms3 & 2u, s->map[m].ms3 & 1u);
        if (g.tw && ((((s->map[m].ms4 >> 21) & 0x7ff) + 1) * 4) % g.tw)
            return refuse("tiled texture map pitch not a whole number of tiles", at, dw0);
        u64 bytes = map_extent3(s->map[m].ms3, ms4, s->sampler_type[n], V->i945, &g);
        if (!bytes || !tiled_owned(s->map[m].ms2 & 0xfffffffcu, bytes, &g)) {
            /* Round 6: the record a tester log needs (as gen2's check_maps). */
            ciuki_i915_log("[i915] sampler %u map %u: MS2 %08x MS3 %08x MS4 %08x SS2 %08x type %u extent %llu, "
                           "client binding end %08x\n", n, m, s->map[m].ms2, s->map[m].ms3, s->map[m].ms4, s->ss2[n],
                           s->sampler_type[n], (unsigned long long)bytes, owned_end(s->map[m].ms2 & 0xfffffffcu));
            return refuse("texture map outside the client", at, dw0);
        }
    }
    return 0;
}
/* The colour and (when used) depth buffers and the drawing rectangle, as
 * gen2's check_buffers: the rectangle is narrowed to what both cover.
 * Formats: DST_BUF_VARS COLOR_BUF (bits 11:8) and DEPTH_FRMT (3:2),
 * i915_reg.h 160-173. */
static int check_buffers3(struct state915 *s, bool depth, u32 at, u32 dw0)
{
    u32 cfmt = (s->dst_vars >> 8) & 0xf;
    u32 ccpp = cfmt == 0 ? 1 : (cfmt == 3 || cfmt == 10) ? 4 : 2, dcpp = ((s->dst_vars >> 2) & 3) == 2 ? 4 : 2;
    u32 xmax = s->xmax, ymax = s->ymax;
    struct state3d g = { .ox = s->ox, .oy = s->oy };
    if (!buffer_limits(s->cbuf, s->cpitch, ccpp, &s->ctile, &g, &xmax, &ymax) ||
        (depth && !buffer_limits(s->dbuf, s->dpitch, dcpp, &s->dtile, &g, &xmax, &ymax)))
        return refuse("3D buffer outside the client", at, dw0);
    if (xmax != s->xmax || ymax != s->ymax) {
        V->words[s->rect_at] = (ymax << 16) | xmax;
        s->xmax = xmax; s->ymax = ymax;
        if (ciuki_i915_current) ciuki_i915_current->stats.clamped_rects++;
    }
    return 0;
}
/* PIXEL_SHADER_PROGRAM: 3-dword instructions (i915_reg.h 455-466, at most
 * 123); the sampler declarations (D0_DCL with REG_TYPE_S, 640-652) become
 * the active program's; a texture instruction (T0_TEXLD/TEXLDP/TEXLDB,
 * 599-616) must name a declared sampler. */
static int load_program3(struct state915 *s, const u32 *w, u32 at, u32 len)
{
    u32 n = len - 1, dw0 = w[at];
    if (n % 3 || n / 3 > 123) return refuse("pixel shader program length", at, dw0);
    u16 declared = 0;
    u8 types[MAPS3] = { 0 };
    for (u32 i = 0; i < n; i += 3) {
        u32 a0 = w[at + 1 + i], op = (a0 >> 24) & 0x1f;
        if (op == 0x19) {                                /* D0_DCL */
            u32 type = (a0 >> 19) & 7, nr = (a0 >> 14) & 0xf, st = (a0 >> 22) & 3;
            if (type == 3) {                             /* REG_TYPE_S */
                if (st == 3) return refuse("sampler declaration type", at, dw0);
                declared |= (u16)(1u << nr);
                types[nr] = (u8)st;
            }
        } else if (op >= 0x15 && op <= 0x17) {           /* TEXLD, TEXLDP, TEXLDB */
            if (!(declared & (1u << (a0 & 0xf)))) return refuse("texture instruction on an undeclared sampler", at, dw0);
        }
    }
    s->declared = declared;
    memcpy(s->sampler_type, types, sizeof(types));
    return 0;
}
/* Round 6: a sequential indirect primitive (gen3 block): vertices start ..
 * start + count - 1 of the S0 buffer, S1 pitch dwords apart, each
 * max(S1 width, the S2/S4 format) dwords. S0: the address bits of
 * S0_VB_OFFSET_MASK 0x0ffffffc (Mesa 7.11.2 intel_reg.h 91-92; 21.3.9
 * i915_reg.h 316) and S0_AUTO_CACHE_INV_DISABLE (bit 0); bits 31:28 and 1
 * are refused. S1: only VERTEX_WIDTH (29:24) and VERTEX_PITCH (21:16).
 * The start vertex: what Mesa writes (offset / vertex bytes, below 2^16;
 * intel_tris.c 275); a larger value is refused rather than guessed at. */
static int check_vertices3(const struct state915 *s, const u32 *w, u32 at, u32 dw0)
{
    const u8 need = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 4);
    if ((s->s_set & need) != need) return refuse("indirect 3DPRIMITIVE before its vertex buffer and format of this batch", at, dw0);
    u32 s0 = s->s[0], s1 = s->s[1], count = dw0 & 0xffffu, start = w[at + 1];
    if (s0 & 0xf0000002u) return refuse("S0 vertex buffer address bits", at, dw0);
    if (s1 & ~0x3f3f0000u) return refuse("S1 bits outside the vertex width and pitch", at, dw0);
    if (start > 0xffffu) return refuse("indirect 3DPRIMITIVE start vertex", at, dw0);
    if (!count) return 0;
    u64 pitch = ((s1 >> 16) & 0x3f) * 4ull, size = max((s1 >> 24) & 0x3f, vertex_dwords3(s->s[2], s->s[4])) * 4ull;
    u64 base = s0 & 0x0ffffffcu, lo = base + start * pitch, hi = base + (start + count - 1ull) * pitch + size;
    if (hi > (u64)U32_MAX + 1 || !owned((u32)lo, hi - lo)) {
        ciuki_i915_log("[i915] vertex buffer %08x: S1 %08x S2 %08x S4 %08x start %u count %u, client binding end %08x\n",
                       (u32)base, s1, s->s[2], s->s[4], start, count, owned_end((u32)lo));
        return refuse("vertex buffer outside the client", at, dw0);
    }
    if (ciuki_i915_current) ciuki_i915_current->stats.indirect_prims++;
    return 0;
}
static int check_3d_gen3(const u32 *w, u32 at, u32 len, struct state915 *s)
{
    u32 dw0 = w[at], op = (dw0 >> 24) & 0x1f, sub = (dw0 >> 16) & 0xff;
    if (op == 0x1d && (sub == 0x8e || sub == 0x85 || sub == 0x80 || sub == 0x81 || sub == 0x9c) && !len_bits_ok(dw0))
        return refuse("3DSTATE reserved length bits", at, dw0);
    if (op == 0x1f) {                                    /* 3DPRIMITIVE */
        u32 prim = (dw0 >> 18) & 0x1f;
        bool indirect = dw0 & (1u << 23);
        if (indirect && (dw0 & (3u << 16))) return refuse("indirect 3DPRIMITIVE with vertex indices (Mesa draws sequential vertices)", at, dw0);
        if (indirect ? prim > 0x8 : prim > 0x8 && prim != 0xa) return refuse("3DPRIMITIVE type not admitted", at, dw0);
        bool clear = prim == 0xa;                        /* PRIM3D_CLEAR_RECT with 3DSTATE_CLEAR_PARAMETERS */
        if (clear && !s->have_clear) return refuse("CLEAR_RECT without the clear parameters of this batch", at, dw0);
        bool depth = (s->s6 & ((1u << 19) | (1u << 3))) || (s->s5 & ((1u << 2) | (1u << 3))) ||
                     (clear && (s->clear_flags & 3u));
        if (!s->have_cbuf || !s->have_rect || (depth && !s->have_dbuf))
            return refuse("primitive before the buffers of this batch", at, dw0);
        int e = clear ? 0 : check_maps3(s, at, dw0);
        if (!e && indirect) e = check_vertices3(s, w, at, dw0);
        return e ? e : check_buffers3(s, depth, at, dw0);
    }
    if (op == 0x1c) {                                    /* decode_3d_1c: the gen3 entries */
        u32 sub1c = (dw0 >> 19) & 0x1f;
        return sub1c == 0x11 || sub1c == 0x10 ? 0 : refuse("3DSTATE 0x1c not admitted", at, dw0);
    }
    if (op != 0x1d) {                                    /* decode_3d opcodes_3d: one dword, data only */
        static const u8 single[] = { 0x06, 0x07, 0x08, 0x09, 0x0b, 0x0c, 0x0d, 0x15, 0x16 };
        for (unsigned i = 0; i < ARRAY_SIZE(single); i++) if (single[i] == op) return 0;
        return refuse("3D command not admitted", at, dw0);
    }
    switch (sub) {
    case 0x8e: {                                         /* 3DSTATE_BUFFER_INFO (i915_reg.h 92-102) */
        if (len != 3) break;
        u32 id = (w[at + 1] >> 24) & 0xf, pitch = w[at + 1] & 0x3ffc;
        /* Round 7: tiled buffers admitted (BUF_3D_TILED_SURFACE 22,
         * TILE_WALK_Y 21), fenced ones refused (BUF_3D_USE_FENCE 23). */
        if (w[at + 1] & (1u << 23)) return refuse("fenced 3D buffer (BUF_3D_USE_FENCE)", at, dw0);
        struct tiling g = tile_geometry(w[at + 1] & (1u << 22), w[at + 1] & (1u << 21));
        if (id == 3) { s->cbuf = w[at + 2]; s->cpitch = pitch; s->ctile = g; s->have_cbuf = true; }
        else if (id == 7) { s->dbuf = w[at + 2]; s->dpitch = pitch; s->dtile = g; s->have_dbuf = true; }
        else return refuse("BUFFER_INFO buffer id not admitted", at, dw0);
        return owned(w[at + 2], 1) ? 0 : refuse("BUFFER_INFO outside the client", at, dw0);
    }
    case 0x85: if (len != 2) break; s->dst_vars = w[at + 1]; return 0;   /* DEST_BUFFER_VARIABLES */
    case 0x80: if (len != 5) break;                                     /* DRAWING_RECTANGLE */
        s->xmax = w[at + 3] & 0xffff; s->ymax = w[at + 3] >> 16; s->ox = w[at + 4] & 0xffff; s->oy = w[at + 4] >> 16;
        s->rect_at = at + 3;
        if (s->ox > 2048 || s->oy > 2048) return refuse("DRAWING_RECTANGLE origin", at, dw0);
        s->have_rect = true; return 0;
    case 0x81: if (len != 3) break; return 0;                           /* SCISSOR_RECTANGLE */
    case 0x9c:                                                          /* CLEAR_PARAMETERS (107-113) */
        if (len != 7) break;                                            /* decode_3d_1d: 7 */
        s->clear_flags = w[at + 1]; s->have_clear = true; return 0;
    case 0x04: {                                                        /* LOAD_STATE_IMMEDIATE_1 (312-313) */
        u32 n = 0, i = 1;
        if (dw0 & 0xf000u) return refuse("LOAD_STATE_IMMEDIATE_1 reserved bits", at, dw0);   /* S0..S7: bits 4-11 */
        for (u32 b = 4; b <= 11; b++) n += !!(dw0 & (1u << b));
        if (n + 1 != len) return refuse("LOAD_STATE_IMMEDIATE_1 length", at, dw0);
        for (u32 sn = 0; sn < 8; sn++) {
            if (!(dw0 & (1u << (4 + sn)))) continue;
            if (sn == LSI_S5) s->s5 = w[at + i];
            if (sn == LSI_S6) s->s6 = w[at + i];
            s->s[sn] = w[at + i]; s->s_set |= (u8)(1u << sn);
            i++;
        }
        return 0;
    }
    case 0x07:                                                          /* LOAD_INDIRECT (248-254) */
        return (dw0 & 0xffffu) || len != 1 ? refuse("LOAD_INDIRECT of state", at, dw0) : 0;
    case 0x00: {                                                        /* MAP_STATE (675-757) */
        u32 mask = w[at + 1], i = 2;
        if (dw0 & 0xffc0u) return refuse("MAP_STATE reserved bits", at, dw0);
        if (mask >> MAPS3) return refuse("MAP_STATE mask", at, dw0);
        for (u32 m = 0; m < MAPS3; m++) {
            if (!(mask & (1u << m))) continue;
            if (i + 3 > len) return refuse("MAP_STATE length", at, dw0);
            u32 ms2 = w[at + i], ms3 = w[at + i + 1], ms4 = w[at + i + 2];
            if (ms3 & 4u) return refuse("fenced texture map (MS3_USE_FENCE_REGS)", at, dw0);   /* round 7: tiled admitted */
            if (ms4 & (1u << 8)) return refuse("MS4 mip layout bit (Mesa programs none)", at, dw0);
            if (!owned(ms2 & 0xfffffffcu, 1)) return refuse("MAP_STATE outside the client", at, dw0);
            s->map[m].ms2 = ms2; s->map[m].ms3 = ms3; s->map[m].ms4 = ms4; s->map[m].loaded = true;
            i += 3;
        }
        return i == len ? 0 : refuse("MAP_STATE length", at, dw0);
    }
    case 0x01: {                                                        /* SAMPLER_STATE (760-823) */
        u32 mask = w[at + 1], i = 2;
        if (dw0 & 0xffc0u) return refuse("SAMPLER_STATE reserved bits", at, dw0);
        if (mask >> MAPS3) return refuse("SAMPLER_STATE mask", at, dw0);
        for (u32 n = 0; n < MAPS3; n++) {
            if (!(mask & (1u << n))) continue;
            if (i + 3 > len) return refuse("SAMPLER_STATE length", at, dw0);
            s->ss2[n] = w[at + i];                                        /* round 6: SS2, the mip filter */
            s->sampler_map[n] = (u8)((w[at + i + 1] >> 1) & 0xf);         /* SS3_TEXTUREMAP_INDEX */
            i += 3;
        }
        return i == len ? 0 : refuse("SAMPLER_STATE length", at, dw0);
    }
    case 0x05:                                                          /* PIXEL_SHADER_PROGRAM */
        if (dw0 & 0xfe00u) return refuse("PIXEL_SHADER_PROGRAM reserved bits", at, dw0);
        return load_program3(s, w, at, len);
    case 0x06: {                                                        /* PIXEL_SHADER_CONSTANTS: data only */
        if (dw0 & 0xff00u || len < 2) return refuse("PIXEL_SHADER_CONSTANTS reserved bits", at, dw0);
        u32 mask = w[at + 1], n = 0;
        for (u32 c = 0; c < 32; c++) n += !!(mask & (1u << c));
        return len == 2 + 4 * n ? 0 : refuse("PIXEL_SHADER_CONSTANTS length", at, dw0);   /* decode_3d_1d 1980-2006 */
    }
    /* opcodes_3d_1d entries valid on gen3 (i830_only 0): data only, with
     * the table's lengths (round 6: exact, len_1d). */
    case 0x86: case 0x88: case 0x99: case 0x9a: case 0x98: case 0x97: case 0x9d: case 0x9e: case 0x89: case 0x8f:
    case 0x83:
        return len_1d(sub, len, true) ? 0 : refuse("3DSTATE length outside the upstream table", at, dw0);
    default: break;
    }
    return refuse("3DSTATE 0x1d not admitted", at, dw0);
}
static int verify(u32 words)
{
    struct state3d s = { 0 };
    struct state915 s3;
    u32 setup[4] = { 0 };
    if (V->gen3) state915_init(&s3);
    unsigned scanlines = 0;
    u32 scan_pipe = 0, scan_lines = 0;
    for (u32 at = 0; at < words;) {
        u32 dw0 = V->words[at], type = dw0 >> 29, len = V->gen3 ? command_len3(dw0) : command_len(dw0);
        /* Round 9: MI_LOAD_SCAN_LINES_INCL is two dwords (libdrm 2.4.33
         * intel_decode.c decode_mi 163: length mask 0x3f, 2..2). */
        if (type == 0 && ((dw0 >> 23) & 0x3f) == 0x12) len = (dw0 & 0x3f) + 2;
        if (!len) return refuse("command type not admitted", at, dw0);
        if (len > words - at) return refuse("command beyond the batch", at, dw0);
        int e = 0;
        if (type == 0) {
            switch ((dw0 >> 23) & 0x3f) {
            case 0x00: case 0x02: case 0x04: break;      /* MI_NOOP, MI_USER_INTERRUPT, MI_FLUSH */
            case 0x0a: return 0;                         /* MI_BATCH_BUFFER_END */
            /* Round 9 (contract 20.3): the present client's scan-line wait,
             * as xf86-video-intel 2.21.15 I830DRI2CopyRegion emits it
             * (intel_dri.c; i830_reg.h 54-66): two MI_LOAD_SCAN_LINES_INCL
             * of the scanout's pipe with a window inside its visible lines,
             * then MI_WAIT_FOR_EVENT on that pipe's scan-line window. Only
             * for the module's own present client and, fx-intelops round 4,
             * the owner's X server, that driver itself, on a pipe whose
             * active CRTC scans its published front out (its covering CRTC,
             * intel_covering_crtc): a client's batch keeps the refusal (a
             * wait on an idle pipe never ends). Each wait follows its own
             * pair of loads, of the pipe it waits for. */
            case 0x12: {
                u32 y1 = V->words[at + 1] >> 16, y2 = V->words[at + 1] & 0xffff, pipe = (dw0 >> 20) & 1u;
                if (!V->present && !V->server) return refuse("MI command not admitted", at, dw0);
                if (V->server) {
                    const struct i915_port *p = ciuki_i915_current;
                    scan_lines = p->server_pipes & (1u << pipe) ? p->server_lines[pipe] : 0;
                    scan_pipe = pipe;
                } else ciuki_i915_present_scanout(ciuki_i915_current, &scan_pipe, &scan_lines);
                if (len != 2 || (dw0 & ~((0x3fu << 23) | (1u << 20))) || pipe != scan_pipe ||
                    (scanlines && pipe != V->scan_pipe) || y1 > y2 || y2 >= scan_lines)
                    return refuse("MI_LOAD_SCAN_LINES_INCL outside the scanout's pipe", at, dw0);
                V->scan_pipe = pipe;
                scanlines++;
                break;
            }
            case 0x03: {
                if (!V->present && !V->server) return refuse("MI command not admitted", at, dw0);
                u32 event = V->scan_pipe ? (1u << 5) : (1u << 1);
                if (scanlines < 2 || (dw0 & ~(0x3fu << 23)) != event)
                    return refuse("MI_WAIT_FOR_EVENT other than the scanout's scan-line window", at, dw0);
                scanlines = 0;
                break;
            }
            default: return refuse("MI command not admitted", at, dw0);
            }
        } else if (type == 2) e = check_2d(V->words, at, len, setup);
        else if (V->gen3) e = check_3d_gen3(V->words, at, len, &s3);
        else e = check_3d(V->words, at, len, &s);
        if (e) return e;
        at += len;
    }
    return refuse("no MI_BATCH_BUFFER_END", words, 0);
}

/* The shadow pool: circular, each range kept until its request retires. */
static void retire_records(bool wait)
{
    while (V->count) {
        struct record *r = &V->rec[V->first];
        if (!i915_request_completed(r->rq)) {
            if (!wait || i915_request_wait(r->rq, 0, (long)msecs_to_jiffies(100)) < 0) return;
        }
        V->tail = (r->start + r->bytes) % DATA_BYTES;
        i915_request_put(r->rq);
        V->first = (V->first + 1) % RECORDS;
        if (!--V->count) V->head = V->tail = 0;
    }
}
static long pool_alloc(u32 bytes)
{
    for (int pass = 0; pass < 2; pass++) {
        retire_records(pass == 1);
        if (V->count == RECORDS) continue;
        u32 head = V->head, tail = V->tail;
        if (!V->count) return 0;
        if (head >= tail) {
            if (DATA_BYTES - head >= bytes) return head;
            if (tail > bytes) return 0;                  /* wrap; keep one byte free so head != tail when full */
        } else if (tail - head > bytes) return head;
    }
    return -1;
}
static int verified_emit_bb_start(struct i915_request *rq, u64 offset, u32 length, unsigned int flags)
{
    struct i915_port *p = ciuki_i915_current;
    if (!V || !length || length > BATCH_MAX || (length & 3) || (offset & 3) || offset + length > U32_MAX)
        return refuse("batch length", 0, length);
    int e = client_ranges(rq);
    if (e) return refuse("no client file", 0, 0);
    u32 bytes = ALIGN(length, 64);
    memset(V->words, 0, bytes);
    if (gtt_copy(V->words, (u32)offset, length)) return refuse("batch outside the leased pages", 0, 0);
    e = verify(length / 4);
    if (e) return e;
    /* The shadow: the texture-state prologue, then the verified copy. */
    u32 total = V->prologue_bytes + bytes;
    long slot = pool_alloc(total);
    if (slot < 0) { ciuki_i915_log("[i915] batch pool busy\n"); return -EBUSY; }
    u8 *shadow = V->map + SCRATCH_BYTES + slot;
    memcpy(shadow, V->prologue, V->prologue_bytes);
    memcpy(shadow + V->prologue_bytes, V->words, bytes);
    drm_clflush_virt_range(shadow, total);
    struct record *r = &V->rec[(V->first + V->count) % RECORDS];
    *r = (struct record){ i915_request_get(rq), (u32)slot, total };
    V->count++;
    V->head = ((u32)slot + total) % DATA_BYTES;
    if (p) p->stats.verified_batches++;
    return V->emit_bb_start(rq, i915_ggtt_offset(V->pool) + SCRATCH_BYTES + (u32)slot, V->prologue_bytes + length, flags);
}

/* The prologue (header, "Texture state"): every map unit loaded with a
 * 1x1 32-bit map at the scratch page (pitch 64 bytes: the chain reads at
 * most 4 rows, inside the page), cube faces off, cartesian coordinates.
 * Encodings: Mesa 7.11.2 i830_reg.h 266-320 and 521-589. */
static void build_prologue3(struct verifier *v, u32 scratch);
static void build_prologue(struct verifier *v, u32 scratch)
{
    if (v->gen3) { build_prologue3(v, scratch); return; }
    v->prologue_bytes = PROLOGUE_BYTES;
    unsigned k = 0;
    for (u32 u = 0; u < UNITS; u++) {
        v->prologue[k++] = (3u << 29) | (0x1du << 24) | (0x03u << 16) | (1u << (11 + u)) | 4u; /* LOAD_STATE_IMMEDIATE_2, one map */
        v->prologue[k++] = scratch;                      /* TM0S0: address, no fence */
        v->prologue[k++] = 3u << 6;                      /* TM0S1: 1x1, MAPSURF_32BIT, MT_32BIT_ARGB8888 */
        v->prologue[k++] = 15u << 21;                    /* TM0S2: pitch 64 bytes */
        v->prologue[k++] = 0;                            /* TM0S3: nearest, base level only */
        v->prologue[k++] = 0;                            /* TM0S4: border colour */
        v->prologue[k++] = (3u << 29) | (0x1cu << 24) | (0x0au << 19) | (u << 16);             /* MAP_CUBE: no face */
        v->prologue[k++] = (3u << 29) | (0x1cu << 24) | (0x01u << 19) | (u << 16) | (1u << 15) | (1u << 14) |
                           (1u << 7) | (1u << 3);        /* MAP_COORD_SET: normalised cartesian, wrap */
    }
    /* Round 7: _3DSTATE_ENABLES_1 DISABLE_STENCIL_TEST | DISABLE_DEPTH_TEST
     * and _3DSTATE_ENABLES_2 DISABLE_STENCIL_WRITE | DISABLE_DEPTH_WRITE
     * (Mesa 7.11.2 i830_reg.h 106-152): the depth buffer is untouched until
     * the batch enables one of them (state3d depth_use). */
    v->prologue[k++] = (3u << 29) | (0x03u << 24) | (1u << 21) | (1u << 1);
    v->prologue[k++] = (3u << 29) | (0x04u << 24) | (1u << 21) | (1u << 1);
    while (k < PROLOGUE_DWORDS) v->prologue[k++] = 0;    /* MI_NOOP */
}

/* The gen3 prologue (gen3 block above): all 16 maps 1x1 32-bit ARGB8888
 * at the scratch page (MS3 MAPSURF_32BIT, MS4 pitch 64 bytes, LOD 0, no
 * cube face; i915_reg.h 680-757), sampler n bound to map n with nearest
 * filtering and normalised coordinates (760-823), a program that samples
 * nothing (MOV oC, C0: A0_MOV, REG_TYPE_OC, REG_TYPE_CONST 0, swizzle xyzw,
 * 519-581), S5 and S6 zero (no stencil, no depth test or write, no colour
 * write: 372-414). */
static void build_prologue3(struct verifier *v, u32 scratch)
{
    unsigned k = 0;
    v->prologue[k++] = (3u << 29) | (0x1du << 24) | (0x00u << 16) | (2u + 3u * MAPS3 - 2u);   /* MAP_STATE */
    v->prologue[k++] = 0xffffu;
    for (u32 m = 0; m < MAPS3; m++) {
        v->prologue[k++] = scratch;                      /* MS2 */
        v->prologue[k++] = 3u << 7;                      /* MS3: 1x1, MAPSURF_32BIT, MT_32BIT_ARGB8888, untiled */
        v->prologue[k++] = 15u << 21;                    /* MS4: pitch 64 bytes */
    }
    v->prologue[k++] = (3u << 29) | (0x1du << 24) | (0x01u << 16) | (2u + 3u * MAPS3 - 2u);   /* SAMPLER_STATE */
    v->prologue[k++] = 0xffffu;
    for (u32 n = 0; n < MAPS3; n++) {
        v->prologue[k++] = 0;                            /* SS2: nearest, no mip filter */
        v->prologue[k++] = (1u << 5) | (n << 1);         /* SS3: normalised coordinates, map n */
        v->prologue[k++] = 0;                            /* SS4: border colour */
    }
    v->prologue[k++] = (3u << 29) | (0x1du << 24) | (0x05u << 16) | 2u;                       /* PIXEL_SHADER_PROGRAM */
    v->prologue[k++] = (0x2u << 24) | (4u << 19) | (0xfu << 10) | (2u << 7);                   /* MOV oC, C0 */
    v->prologue[k++] = 0x01230000u;
    v->prologue[k++] = 0;
    v->prologue[k++] = (3u << 29) | (0x1du << 24) | (0x04u << 16) | (1u << (4 + LSI_S5)) | (1u << (4 + LSI_S6)) | 1u;
    v->prologue[k++] = 0;                                /* S5 */
    v->prologue[k++] = 0;                                /* S6 */
    while (k < PROLOGUE3_DWORDS) v->prologue[k++] = 0;   /* MI_NOOP */
    v->prologue_bytes = PROLOGUE3_DWORDS * 4u;
}

int ciuki_i915_verifier_install(struct intel_engine_cs *engine)
{
    struct drm_i915_private *i915 = engine->i915;
    struct verifier *v = kzalloc(sizeof(*v), GFP_KERNEL);
    if (!v) return -ENOMEM;
    struct drm_i915_gem_object *obj = i915_gem_object_create_internal(i915, POOL_BYTES);
    if (IS_ERR(obj)) { kfree(v); return PTR_ERR(obj); }
    struct i915_vma *vma = i915_vma_instance(obj, &to_gt(i915)->ggtt->vm, NULL);
    int err = IS_ERR(vma) ? PTR_ERR(vma) : i915_ggtt_pin(vma, NULL, 0, PIN_HIGH);
    if (err) { i915_gem_object_put(obj); kfree(v); return err; }
    void *map = i915_gem_object_pin_map_unlocked(obj, I915_MAP_WB);
    if (IS_ERR(map)) { i915_vma_unpin(vma); i915_gem_object_put(obj); kfree(v); return PTR_ERR(map); }
    v->pool = vma; v->map = map;
    v->gen3 = GRAPHICS_VER(i915) == 3;
    v->i945 = IS_I945G(i915) || IS_I945GM(i915);
    v->gen2_quarter_lod = IS_I85X(i915) || IS_I865G(i915);
    memset(map, 0, SCRATCH_BYTES);
    drm_clflush_virt_range(map, SCRATCH_BYTES);
    build_prologue(v, i915_ggtt_offset(vma));
    v->emit_bb_start = engine->emit_bb_start;
    engine->emit_bb_start = verified_emit_bb_start;
    V = v;
    return 0;
}
void ciuki_i915_verifier_fini(struct intel_engine_cs *engine)
{
    struct verifier *v = V;
    if (!v) return;
    retire_records(true);
    while (v->count) {                                   /* not retired: drop the references only */
        i915_request_put(v->rec[v->first].rq);
        v->first = (v->first + 1) % RECORDS; v->count--;
    }
    if (engine) engine->emit_bb_start = v->emit_bb_start;
    struct drm_i915_gem_object *obj = v->pool->obj;
    i915_gem_object_unpin_map(obj);
    i915_vma_unpin(v->pool);
    i915_gem_object_put(obj);
    kfree(v);
    V = NULL;
}
