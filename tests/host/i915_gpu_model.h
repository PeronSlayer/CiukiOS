/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915: the host model of the Intel gen2/gen3 hardware behind the
 * display owner's lease, shared by tests/host/i915_port_test.c (the port
 * alone) and tests/host/mesa_i915_kernel_test.c (Mesa 7.11.2 i915 through
 * libdrm_intel 2.4.33 into the port). MMIO registers, the GTT, the
 * physically addressed status page (HWS_PGA), the chipset write-buffer
 * flush (I830_HIC), the ring (START/HEAD/TAIL/CTL), the MI commands the
 * port and Mesa emit, the 2D blits, and (i915_gen2_3d.h) the gen2 3D
 * pipeline subset a classic-Mesa frame uses. Command encodings: Linux
 * v6.1.100 gt/intel_gpu_commands.h; ring registers: gt/intel_engine_regs.h;
 * GTT and HIC: drivers/char/agp/intel-agp.h. The model is the evidence
 * boundary: it proves command sequences, ordering, publication and
 * hand-back, not silicon behaviour. */
#ifndef CIUKI_I915_GPU_MODEL_H
#define CIUKI_I915_GPU_MODEL_H
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
/* Keep host mmap constants before the kernel ABI defines its own names. */
enum { MODEL_PROT_READ = PROT_READ, MODEL_PROT_WRITE = PROT_WRITE,
       MODEL_PROT_NONE = PROT_NONE, MODEL_MAP_SHARED = MAP_SHARED,
       MODEL_MAP_PRIVATE = MAP_PRIVATE, MODEL_MAP_FIXED = MAP_FIXED,
       MODEL_MAP_ANONYMOUS = MAP_ANONYMOUS };
#undef PROT_NONE
#undef PROT_READ
#undef PROT_WRITE
#undef PROT_EXEC
#undef MAP_SHARED
#undef MAP_PRIVATE
#undef MAP_FIXED
#undef MAP_ANONYMOUS
#undef MAP_FAILED
extern int ftruncate(int, off_t);
extern int close(int);
/* Some harnesses include libc before this header, without _GNU_SOURCE. */
extern int memfd_create(const char *, unsigned int);
#include "../../src/kernel/drivers/video/intel2d/i915/i915_port.h"
#include "../../src/kernel/drivers/video/intel2d/intel2d.h"   /* the owner that hands over */

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define MMIO_BYTES 0x80000u
#define APERTURE (128u << 20)
#define ENTRIES (APERTURE / 4096u)
#define WINDOW_FIRST 0x6000u          /* GTT entry of the leased window (96 MiB) */
#define WINDOW_PAGES 512u             /* 2 MiB: ring, HWS, 256 KiB scratch, GGTT scratch, objects */
/* Round 7: the model's RAM for the layer's page runs, apart from the GTT
 * window of the port-only configurations: tiled objects are a power of two
 * of at least 512 KiB (gen2) or 1 MiB (gen3) (libdrm 2.4.33
 * drm_intel_gem_bo_tile_size; Linux i915_gem_fence_size), so Mesa's tiled
 * textures and renderbuffers need more than the 2 MiB of rounds 2-6. Bus
 * addresses from 64 MiB: bit 17 alternates every 32 pages (the bit-17
 * swizzle cases). */
#define RAM_PAGES 8192u
#define WINDOW_BUS 0x04000000u
#define OWNER_PAGES INTEL_DMA_PAGES       /* the 2D owner's ring, HWS and scratch follow the window */
#define SCAN_BUS 0x00100000u              /* the firmware scanout behind GTT entries 0..SCAN_PAGES-1 */
/* fx-gpuhist round 24: a test whose desktop is larger than 2 MiB (the
 * window acceptance case's 1024x768 XRGB8888 screen) defines SCAN_PAGES
 * before including this model. */
#ifndef SCAN_PAGES
#define SCAN_PAGES 0x200u
#endif
#define SCAN_BYTES (SCAN_PAGES * 4096u)
#define MMIO_BUS 0xfeb80000u
#define GMADR_BUS 0xd8000000u
#define GTT_BUS 0xfeb00000u           /* gen3 GTTADR */
#define IFP_BUS 0xfea00000u           /* gen3: the page the platform reserved for the chipset flush */
#define RING_BASE 0x2000u
#define R_TAIL (RING_BASE + 0x30)
#define R_HEAD (RING_BASE + 0x34)
#define R_START (RING_BASE + 0x38)
#define R_CTL (RING_BASE + 0x3c)
#define R_HWS_PGA 0x2080u
#define R_HWSTAM (RING_BASE + 0x98)
#define R_MI_MODE (RING_BASE + 0x9c)
#define R_HIC 0x70u
#define R_PGETBL 0x2020u
#define OWNER_HWS 0x07fff000u         /* the owner's own HWS_PGA value */
#define OWNER_HWSTAM 0xfffeu

struct blit { uint32_t op, dst, src, width, height, dpitch, spitch, color, cpp, mask; bool upward; };
/* gen2 3D state the model keeps (i915_gen2_3d below). */
struct gen2_3d { uint32_t color_base, color_pitch, depth_base, depth_pitch, dst_vars, vft0, vft1;
                 int32_t dr_xmin, dr_ymin, dr_xmax, dr_ymax, dr_ox, dr_oy; unsigned prims, tris, rects, pixels, states, unknown;
                 uint32_t color_tiled; unsigned tiled_pixels; };   /* round 7: BUF_INFO tiled colour buffer */
/* gen3 3D state the model keeps (gen3_3d_command below). */
struct gen3_3d {
    uint32_t color_base, color_pitch, depth_base, depth_pitch, dst_vars;
    int32_t dr_xmin, dr_ymin, dr_xmax, dr_ymax, dr_ox, dr_oy;
    uint32_t s[8];                                   /* LOAD_STATE_IMMEDIATE_1 S0..S7 */
    uint32_t ms[16][3];                              /* MAP_STATE MS2..MS4 per map */
    uint32_t ss[16][3];                              /* SAMPLER_STATE SS2..SS4 per sampler */
    uint32_t ps[123 * 3], ps_len;                    /* PIXEL_SHADER_PROGRAM dwords */
    float c[32][4];                                  /* PIXEL_SHADER_CONSTANTS */
    unsigned prims, tris, rects, pixels, texels, states, programs;
    /* fx-i915 round 5: INDEPENDENT_ALPHA_BLEND (IAB enable, func, factors),
     * CONST_BLEND_COLOR, the sampler types the program's DCLs declare
     * (D0_SAMPLE_TYPE 2D/CUBE/VOLUME), and what the depth, blend and
     * cube/volume paths did. */
    bool iab_enable;
    uint32_t iab_func, iab_src, iab_dst, blend_color;
    uint8_t stype[16];
    unsigned depth_pass, depth_fail, depth_writes, blended, alpha_killed, cube_texels, volume_texels;
    unsigned indirect;                               /* round 6: sequential indirect primitives drawn */
    uint32_t color_tiled, depth_tiled;               /* round 7: BUFFER_INFO tiled (1 X) */
    unsigned tiled_texels, tiled_pixels;
};
struct model {
    uint16_t device, bridge;
    bool gen3;
    uint32_t regs[MMIO_BYTES / 4];
    uint32_t gtt[ENTRIES];
    uint8_t *window;                  /* RAM_PAGES of RAM, then the 2D owner's 25 (4 KiB aligned) */
    uint8_t *scan;                    /* the scanout */
    uint64_t clock;
    bool hic_stuck, hang, lost;
    int hic_reads_left;
    unsigned wbinvd, clflush, hic_flushes;
    unsigned flushes_at_tail_check, wbinvd_at_tail_check;
    unsigned tail_writes, unpublished_tails, pte_writes, gtt_outside;
    unsigned batches, mi_flush, user_irq, stores;
    uint32_t batch_start[16];
    struct gen2_3d g3d;
    struct blit blits[32];
    unsigned nblits;
    unsigned mirrored;      /* XY_SRC_COPY_BLTs with exactly one negative pitch */
    unsigned upward_copies; /* same-surface XY_SRC_COPY_BLTs run from the last row (round 4) */
    unsigned allocs, frees;
    /* Decision 2 (round 3): the port's page runs come from the first
     * RAM_PAGES pages of `window` (round 7: apart from the GTT window). */
    unsigned char run_used[RAM_PAGES];
    unsigned runs_live, run_pages, run_refusals;
    bool run_fail;
    bool aperture_fail_once;
    unsigned atomic_alloc_failures;
    unsigned run_limit;                  /* round 11: 0, or the most pages the owner lends at once */
    /* Round 11: pages that vanish after a first allocation was given back
     * (the console's growth preflight passed, the framebuffer's own
     * allocation then fails). 1: armed; 2: a run was allocated since; 3:
     * one was freed since, every allocation fails from here. With
     * run_fail_until_log the failing ends when the port logs a line that
     * contains it (the rollback's notice: the pages are there again). */
    unsigned run_fail_after_free;
    const char *run_fail_until_log;
    /* Round 11: the host bridge's I830_GMCH_CTRL word (bit 2:
     * I830_GMCH_ENABLED) and how often it was written; PGETBL_CTL refuses
     * its enable bit (a firmware that left the GTT un-enableable). */
    uint32_t gmch_ctrl;
    unsigned gmch_writes;
    bool pgtbl_stuck;
    uint32_t win_first, win_pages;
    unsigned long relaxes;
    unsigned ifp_writes, resets;   /* gen3: chipset flush page writes, GDRST resets */
    unsigned ifp_at_tail_check;
    struct gen3_3d g3;             /* gen3 3D pipeline state (gen3_3d_command) */
    uint32_t ifpaddr, gdrst;       /* gen3: the host bridge's I915_IFPADDR, the GPU's GDRST */
    bool reset_clobber, reset_stuck;
    unsigned reset_with_display_on, gpu_event_count;
    char gpu_events[8][24];
    uint32_t overlay_registers[42];
    unsigned overlay_on, overlay_updates, overlay_off, overlay_waits;
    uint8_t bridge_clock_gate;
    /* fx-intelops final round: the GPU's ACPI OpRegion address (ASLS, FCh),
     * its legacy backlight byte (LBPC, F4h: written by the module in
     * combination mode) and the SWSCI word (E8h; fx-intelops round 2,
     * lead decision 4b: written as the owner admits it, with the display
     * lent and only SCISEL (bit 15) and GSSCIE (bit 0) changing; any other
     * write is an error). GSSCIE rising with SCISEL set is the software
     * SCI: swsci_sci, when set, is the firmware's handler. */
    uint32_t asls;
    uint8_t lbpc;
    unsigned lbpc_writes;
    uint16_t swsci;
    unsigned swsci_writes, swsci_scis;
    void (*swsci_sci)(void);
    bool irq_attached;
    unsigned irq_attaches, irq_detaches, irq_delivered;
    unsigned outside_lease;        /* round 5: register accesses outside the owner's lease */
    uint32_t outside_last;         /* the last one (bit 31: a write) */
    unsigned fenced_spans, swizzled_spans;   /* round 7: blit bytes through a fence; tiled accesses the bit-6 swizzle moved */
    /* round 8: CPU accesses through the aperture (the GTT mmap path): all,
     * those inside a fence region, those through a Y-tiled fence */
    unsigned cpu_spans, cpu_fenced_spans, cpu_y_spans;
    /* round 8: the memory controller's configuration where the MCHBAR read
     * of DCC fails (Linux detect_bit_6_swizzle 700-735 "Couldn't read from
     * MCHBAR": GEM_QUIRK_PIN_SWIZZLED_PAGES, swizzle reported NONE): the
     * register reads 0xffffffff, the hardware still swizzles by hw_dcc. */
    bool dcc_unreadable;
    uint32_t hw_dcc;
    /* round 8: the process memory of the USERPTR scenarios (the top
     * user_pages pages of the model's RAM, the platform's user_pin) */
    uint32_t user_first, user_pages;
    unsigned user_pins, user_unpins, user_pinned;
    /* round 9: the CPU's PAT (the platform's pat_enabled; no_pat: a CPU
     * without it) and the linear map's memory type of each RAM page (the
     * platform's set_caching, x86 set_pages_array_*: 0 WB, 1 WC, 2 UC) */
    bool no_pat;
    uint8_t caching[RAM_PAGES + OWNER_PAGES];
    unsigned caching_calls;
    /* round 9: the X server's scan-line wait (MI_LOAD_SCAN_LINES_INCL,
     * MI_WAIT_FOR_EVENT): the last window and pipe, the counts; the model's
     * display is always inside its window, so the wait ends at once */
    unsigned scanline_loads, scanline_waits;
    uint32_t scanline_window, scanline_pipe, wait_event;
    /* round 10: the scanout entries the owner leases to the module (GTT 0
     * .. lease_pages - 1, their firmware values): writes there with the
     * same value (the initial plane object's bind) are counted apart from
     * writes outside the window; the owner's aperture views that aliased
     * the memory (linear, unfenced: the CPU path to a stolen ring) */
    uint32_t lease_pages;
    unsigned lease_writes, alias_views, alias_live;
    char lastlog[256];
    unsigned logs, leftover_logs, warns;
    const char *error;
};
static struct model M;
/* fx-i915 round 11 (i915_display_model.h): MI_USER_INTERRUPT reaches IIR. */
static void dm_user_interrupt(void);

static uint8_t *bus_ptr(uint32_t bus, uint32_t bytes)
{
    if (bus >= SCAN_BUS && bus + (uint64_t)bytes <= SCAN_BUS + (uint64_t)SCAN_BYTES) return M.scan + (bus - SCAN_BUS);
    if (bus < WINDOW_BUS || bus + (uint64_t)bytes > WINDOW_BUS + (uint64_t)(RAM_PAGES + OWNER_PAGES) * 4096u) return NULL;
    return M.window + (bus - WINDOW_BUS);
}

/* Real shared aliases for unfenced GGTT maps, including scattered shmem
 * pages. A copied snapshot cannot model a persistent console CPU view. */
static int model_ram_fd = -1, model_scan_fd = -1;
static struct model_iomap { void *base; size_t bytes; struct model_iomap *next; } *model_iomaps;
static void model_memory_alloc(void)
{
    CHECK(model_ram_fd == -1 && model_scan_fd == -1);
    model_ram_fd = memfd_create("i915-model-ram", 0);
    model_scan_fd = memfd_create("i915-model-stolen", 0);
    CHECK(model_ram_fd >= 0 && model_scan_fd >= 0);
    size_t bytes = (size_t)(RAM_PAGES + OWNER_PAGES) * 4096u;
    CHECK(!ftruncate(model_ram_fd, (off_t)bytes) && !ftruncate(model_scan_fd, SCAN_BYTES));
    M.window = mmap(NULL, bytes, MODEL_PROT_READ | MODEL_PROT_WRITE, MODEL_MAP_SHARED, model_ram_fd, 0);
    M.scan = mmap(NULL, SCAN_BYTES, MODEL_PROT_READ | MODEL_PROT_WRITE, MODEL_MAP_SHARED, model_scan_fd, 0);
    CHECK(M.window != (void *)(intptr_t)-1 && M.scan != (void *)(intptr_t)-1);
}
static void __attribute__((unused)) model_memory_free(void)
{
    /* Containment/failed-reset scenarios deliberately retain the bound
     * module and all DMA backing for this process's modeled boot. */
    if (linuxdrm_bound()) return;
    CHECK(!model_iomaps);
    CHECK(!munmap(M.window, (size_t)(RAM_PAGES + OWNER_PAGES) * 4096u) && !munmap(M.scan, SCAN_BYTES));
    CHECK(!close(model_ram_fd) && !close(model_scan_fd));
    model_ram_fd = model_scan_fd = -1;
    M.window = M.scan = NULL;
}
static uint8_t *gpu_ptr(uint32_t gpu, uint32_t bytes)
{
    uint32_t e = gpu >> 12;
    if (e >= ENTRIES || !(M.gtt[e] & 1u)) return NULL;
    if (((gpu & 4095u) + bytes) > 4096u) {           /* contiguous pages only (identity window) */
        uint32_t last = (gpu + bytes - 1) >> 12;
        for (uint32_t i = e; i <= last; i++)
            if (!(M.gtt[i] & 1u) || (M.gtt[i] & ~4095u) != (M.gtt[e] & ~4095u) + (i - e) * 4096u) return NULL;
    }
    return bus_ptr((M.gtt[e] & ~4095u) + (gpu & 4095u), bytes);
}
static uint32_t rd32(uint32_t gpu) { uint8_t *p = gpu_ptr(gpu, 4); if (!p) { M.error = "gpu read fault"; return 0; } uint32_t v; memcpy(&v, p, 4); return v; }
static void hws_store(uint32_t offset, uint32_t v)
{
    uint8_t *p = bus_ptr((M.regs[R_HWS_PGA / 4] & ~4095u) + offset, 4);
    if (!p) { M.error = "HWS outside the window"; return; }
    memcpy(p, &v, 4);
    M.stores++;
}
/* ---- round 7: tiling, fences and the bit-6 swizzle ------------------------
 * X tiles: tile_width bytes by tile_height rows, row-major inside the tile,
 * the tiles of a tile row side by side across the pitch (gen2 128 x 16,
 * gen3 512 x 8: Linux v6.1.100 gem/i915_gem_tiling.c i915_tiling_ok;
 * xf86-video-intel 2.21.15 sna/kgem.c kgem_get_tile_size). The 3D engine
 * reads a surface's own tiled bits; the BLT reaches tiled surfaces through
 * the fence registers (i915_reg.h 899-920 FENCE_REG, I830/I915_FENCE_*;
 * gt/intel_ggtt_fencing.c i830_write_fence_reg, i915_write_fence_reg).
 * The swizzle (gen3, DCC at MCHBAR 0x10200, intel_mchbar_regs.h 36-42;
 * detect_bit_6_swizzle 570-738, the 9xx branch 666-735): single or asymmetric channels none;
 * interleaved with XOR disabled bit 6 ^= bit 9 ^ bit 10; else with bit 11 or
 * bit 17 of the address as well. The model applies it to the bus address
 * of every tiled access, as the memory controller places the GPU's tiled
 * data relative to the CPU's view (Linux's do_bit_17_swizzle). Round 8: Y
 * tiles through the fence registers (the CPU's GTT mappings and the BLT,
 * below); the 3D engine's Y-tiled surfaces stay unmodelled (no upstream
 * default of these chips asks Y: a frame that uses one is a model error). */
static uint32_t x_tile_offset(uint32_t xb, uint32_t y, uint32_t pitch, uint32_t tw, uint32_t th)
{
    return (y / th) * pitch * th + (xb / tw) * tw * th + (y % th) * tw + xb % tw;
}
static uint32_t model_dcc(void) { return M.dcc_unreadable ? M.hw_dcc : M.regs[0x10200u / 4]; }
static uint32_t model_swizzle(uint32_t bus)
{
    if (!M.gen3) return bus;
    uint32_t dcc = model_dcc();
    if ((dcc & 3u) != 2u) return bus;
    uint32_t b = ((bus >> 9) ^ (bus >> 10)) & 1u;
    if (!(dcc & (1u << 10))) b ^= (dcc & (1u << 9)) ? (bus >> 17) & 1u : (bus >> 11) & 1u;
    if (b) M.swizzled_spans++;
    return bus ^ (b << 6);
}
/* A tiled access of `bytes` (inside one 64-byte half of a tile row) at
 * GTT address `gpu`. */
static uint8_t *tiled_ptr(uint32_t gpu, uint32_t bytes)
{
    uint32_t e = gpu >> 12;
    if (e >= ENTRIES || !(M.gtt[e] & 1u) || ((gpu & 63u) + bytes) > 64u) return NULL;
    return bus_ptr(model_swizzle((M.gtt[e] & ~4095u) + (gpu & 4095u)), bytes);
}
static uint32_t gen3_tw(void) { return M.gen3 ? 512u : 128u; }
static uint32_t gen3_th(void) { return M.gen3 ? 8u : 16u; }
/* A surface byte (xb, y) of an X-tiled surface at base/pitch. */
static uint8_t *surface_ptr(uint32_t base, uint32_t pitch, bool tiled, uint32_t xb, uint32_t y, uint32_t bytes)
{
    if (!tiled) return gpu_ptr(base + y * pitch + xb, bytes);
    return tiled_ptr(base + x_tile_offset(xb, y, pitch, gen3_tw(), gen3_th()), bytes);
}
/* Round 8: the 945 class (945G/945GM/945GME) has 16 fence registers and
 * 128-byte Y tiles (Linux v6.1.100 HAS_128_BYTE_Y_TILING: not 2, not
 * 915G/915GM, so E7221 too uses 512-byte Y tiles: IS_I915G covers it). */
static bool model_945(void) { return M.gen3 && (M.device == 0x2772 || M.device == 0x27a2 || M.device == 0x27ae); }
/* A fence register (i915_reg.h 909-920; intel_ggtt_fencing.c
 * i830_write_fence_reg 146-169, i915_write_fence_reg 112-144): start, size,
 * pitch in units of the tile width (gen2 128; gen3 512, but 128 for a Y
 * fence of the 945 class), Y bit 12, valid bit 0. Tile geometry as Linux's
 * own model of the fenced GTT view (gem/selftests/i915_gem_mman.c
 * setup_tile_size 288-310): gen2 128 x 16; a 945-class Y tile 128 x 32;
 * otherwise 512 x 8. */
struct model_fence_reg { uint32_t start, pitch, tw, th; bool y; };
static bool model_fence_at(uint32_t gpu, struct model_fence_reg *f)
{
    unsigned n = model_945() ? 16u : 8u;
    for (unsigned i = 0; i < n; i++) {
        uint32_t v = M.regs[(0x2000u + ((i & 8u) << 9) + (i & 7u) * 4u) / 4];
        if (!(v & 1u)) continue;
        bool y = (v >> 12) & 1u;
        uint32_t s = v & (M.gen3 ? 0x0ff00000u : 0x07f80000u), size = (M.gen3 ? 1u << 20 : 1u << 19) << ((v >> 8) & 0xfu);
        if (gpu < s || gpu - s >= size) continue;
        f->start = s;
        f->y = y;
        f->tw = !M.gen3 || (y && model_945()) ? 128u : 512u;
        f->th = !M.gen3 ? 16u : y && model_945() ? 32u : 8u;
        f->pitch = (!M.gen3 ? 128u : y && model_945() ? 128u : 512u) << ((v >> 4) & 0xfu);
        return true;
    }
    return false;
}
/* A Y tile walks columns of `span` bytes (16 for 128-byte tiles, 32 for
 * 512-byte tiles) top to bottom, the columns side by side: Linux's
 * tiled_offset (gem/selftests/i915_gem_mman.c 42-87), whose column sizes
 * 512 and 256 are span x tile height for the 945 and 915 tiles. Gen2's Y
 * tile (128 x 16, setup_tile_size 290-293) takes the same rule, a column of
 * 16 x 16 = 256 bytes (the selftest's 512 would leave its 2 KiB tile; no
 * public gen2 PRM states the walk: silicon evidence). */
static uint32_t y_tile_offset(uint32_t xb, uint32_t y, uint32_t pitch, uint32_t tw, uint32_t th)
{
    uint32_t span = tw == 128u ? 16u : 32u;
    return (y / th) * pitch * th + (y % th) * span + (xb / span) * span * th + xb % span;
}
/* The bit-6 swizzle of a Y-tiled access (detect_bit_6_swizzle 666-735:
 * swizzle_y 9, 9_11 or 9_17 where swizzle_x is 9_10, 9_10_11, 9_10_17). */
static uint32_t model_swizzle_y(uint32_t bus)
{
    if (!M.gen3) return bus;
    uint32_t dcc = model_dcc();
    if ((dcc & 3u) != 2u) return bus;
    uint32_t b = (bus >> 9) & 1u;
    if (!(dcc & (1u << 10))) b ^= (dcc & (1u << 9)) ? (bus >> 17) & 1u : (bus >> 11) & 1u;
    if (b) M.swizzled_spans++;
    return bus ^ (b << 6);
}
/* A fenced access of `want` bytes at GTT address `gpu`: through the fence
 * covering it (at most to the end of the 64-byte half of an X tile row, or
 * of a Y column), else linear (to the end of the 64-byte block). *n: the
 * bytes the pointer covers. *fenced, *y: what took it. */
static uint8_t *fenced_ptr(uint32_t gpu, uint32_t want, uint32_t *n, bool *fenced, bool *y)
{
    struct model_fence_reg f;
    *fenced = *y = false;
    if (model_fence_at(gpu, &f)) {
        uint32_t l = gpu - f.start, row = l / f.pitch, xb = l % f.pitch;
        *fenced = true;
        *y = f.y;
        if (f.y) {
            uint32_t span = f.tw == 128u ? 16u : 32u;
            *n = want < span - xb % span ? want : span - xb % span;
            uint32_t t = f.start + y_tile_offset(xb, row, f.pitch, f.tw, f.th), e = t >> 12;
            if (e >= ENTRIES || !(M.gtt[e] & 1u)) return NULL;
            return bus_ptr(model_swizzle_y((M.gtt[e] & ~4095u) + (t & 4095u)), *n);
        }
        *n = want < 64u - (xb & 63u) ? want : 64u - (xb & 63u);
        return tiled_ptr(f.start + x_tile_offset(xb, row, f.pitch, f.tw, f.th), *n);
    }
    *n = want < 64u - (gpu & 63u) ? want : 64u - (gpu & 63u);
    return gpu_ptr(gpu, *n);
}
/* A BLT access: the fence covering the address, as for the CPU. */
static uint8_t *blt_ptr(uint32_t gpu, uint32_t want, uint32_t *n)
{
    bool fenced, y;
    uint8_t *p = fenced_ptr(gpu, want, n, &fenced, &y);
    if (fenced) M.fenced_spans++;
    return p;
}
/* Round 8: a CPU read or write through the aperture (GMADR + gpu): the
 * GTT entry of each page and, inside a fence region, the fence register's
 * tiling and the bit-6 swizzle, as the hardware serves a client's GTT
 * mapping (Linux gem/i915_gem_mman.c vm_fault_gtt) and the kernel's
 * present. -1 when a page has no valid entry. */
static int aperture_rw(uint32_t gpu, uint8_t *buf, uint32_t bytes, bool write)
{
    for (uint32_t k = 0, n; k < bytes; k += n) {
        bool fenced, y;
        uint8_t *p = fenced_ptr(gpu + k, bytes - k, &n, &fenced, &y);
        if (!p) return -1;
        M.cpu_spans++;
        if (fenced) M.cpu_fenced_spans++;
        if (y) M.cpu_y_spans++;
        if (write) memcpy(p, buf + k, n);
        else memcpy(buf + k, p, n);
    }
    return 0;
}
static int blt_read(uint8_t *dst, uint32_t gpu, uint32_t bytes)
{
    for (uint32_t k = 0, n; k < bytes; k += n) {
        uint8_t *p = blt_ptr(gpu + k, bytes - k, &n);
        if (!p) return -1;
        memcpy(dst + k, p, n);
    }
    return 0;
}
static int blt_write(uint32_t gpu, const uint8_t *src, uint32_t bytes)
{
    for (uint32_t k = 0, n; k < bytes; k += n) {
        uint8_t *p = blt_ptr(gpu + k, bytes - k, &n);
        if (!p) return -1;
        memcpy(p, src + k, n);
    }
    return 0;
}
static void blit_exec(const struct blit *b)
{
    static uint8_t row[65536];
    if (M.nblits < 32) M.blits[M.nblits++] = *b;
    if (b->width > sizeof(row)) { M.error = "blit row wider than modelled"; return; }
    for (uint32_t i = 0; i < b->height; i++) {
        uint32_t y = b->upward ? b->height - 1 - i : i;
        uint32_t d = b->dst + y * b->dpitch;
        uint32_t cpp = b->cpp ? b->cpp : 4, mask = b->cpp ? b->mask : ~0u;
        if (b->op == 0x40) {
            if (blt_read(row, d, b->width)) { M.error = "blit destination fault"; return; }
            for (uint32_t x = 0; x + cpp <= b->width; x += cpp) {
                uint32_t v = 0; memcpy(&v, row + x, cpp);
                v = (v & ~mask) | (b->color & mask);
                memcpy(row + x, &v, cpp);
            }
        } else if (blt_read(row, b->src + y * b->spitch, b->width)) { M.error = "blit source fault"; return; }
        if (blt_write(d, row, b->width)) { M.error = "blit destination fault"; return; }
    }
}
/* ---- gen2 3D (i830 class): the subset a classic Mesa 7.11.2 frame uses.
 * Lengths follow libdrm 2.4.33 intel_decode.c decode_3d_i830, decode_3d_1d,
 * decode_3d_1c and decode_3d_primitive; encodings Mesa 7.11.2 intel_reg.h
 * and i830_reg.h. State the model does not interpret is counted. */
static uint32_t gen2_3d_len(uint32_t dw0)
{
    uint32_t op = (dw0 >> 24) & 0x1f, sub = (dw0 >> 16) & 0xff;
    if (op == 0x1f) return (dw0 & (1u << 23)) ? 2u : (dw0 & 0x3ffffu) + 2u;   /* 3DPRIMITIVE: indirect sequential / inline */
    if (op == 0x1c) return 1;
    if (op != 0x1d) return 1;
    switch (sub) {
    case 0x07: return (dw0 & 0xff) + 1;                                         /* LOAD_INDIRECT */
    case 0x04: case 0x03: case 0x85: case 0x8e: case 0x80: case 0x81: case 0x9c: return (dw0 & 0xf) + 2;
    case 0x00: case 0x01: return (dw0 & 0x3f) + 2;                              /* MAP_STATE, SAMPLER / COLOR_FACTOR */
    case 0x05: case 0x06: return (dw0 & 0xff) + 2;
    default: return (dw0 & 0xffff) + 2;
    }
}
struct gen2_vertex { float x, y; uint32_t color; };
/* fx-i915 round 6: the drawing rectangle's minimum and maximum are buffer
 * coordinates; the origin offsets the vertices (every upstream driver
 * programs min = origin = the drawing offset, max = offset + size - 1:
 * verifier.c buffer_limits). */
static void gen2_pixel(int32_t x, int32_t y, uint32_t color)
{
    struct gen2_3d *g = &M.g3d;
    x += g->dr_ox; y += g->dr_oy;
    if (x < g->dr_xmin || x > g->dr_xmax || y < g->dr_ymin || y > g->dr_ymax) return;
    uint32_t fmt = (g->dst_vars >> 8) & 0xf, cpp = fmt == 3 ? 4 : 2;
    uint8_t *p = surface_ptr(g->color_base, g->color_pitch, g->color_tiled, (uint32_t)x * cpp, (uint32_t)y, cpp);
    if (!p) { M.error = "3D color write fault"; return; }
    g->tiled_pixels += g->color_tiled != 0;
    if (cpp == 4) memcpy(p, &color, 4);
    else { uint16_t v = (uint16_t)(((color >> 8) & 0xf800) | ((color >> 5) & 0x07e0) | ((color >> 3) & 0x1f)); memcpy(p, &v, 2); }
    g->pixels++;
}
static float edge(const struct gen2_vertex *a, const struct gen2_vertex *b, float x, float y)
{ return (b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x); }
/* Flat triangle fill at pixel centres (the colour of the last vertex, the
 * provoking vertex of i830 flat shading); smooth shading is not modelled. */
static void gen2_triangle(const struct gen2_vertex *v0, const struct gen2_vertex *v1, const struct gen2_vertex *v2)
{
    float area = edge(v0, v1, v2->x, v2->y);
    if (area == 0) return;
    float minx = v0->x, maxx = v0->x, miny = v0->y, maxy = v0->y;
    const struct gen2_vertex *vs[2] = { v1, v2 };
    for (int i = 0; i < 2; i++) { if (vs[i]->x < minx) minx = vs[i]->x; if (vs[i]->x > maxx) maxx = vs[i]->x; if (vs[i]->y < miny) miny = vs[i]->y; if (vs[i]->y > maxy) maxy = vs[i]->y; }
    for (int32_t y = (int32_t)miny; y <= (int32_t)maxy; y++)
        for (int32_t x = (int32_t)minx; x <= (int32_t)maxx; x++) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float w0 = edge(v1, v2, px, py), w1 = edge(v2, v0, px, py), w2 = edge(v0, v1, px, py);
            if ((area > 0 && w0 >= 0 && w1 >= 0 && w2 >= 0) || (area < 0 && w0 <= 0 && w1 <= 0 && w2 <= 0)) gen2_pixel(x, y, v2->color);
        }
    M.g3d.tris++;
}
static int gen2_primitive(uint32_t at, uint32_t dw0, uint32_t len)
{
    struct gen2_3d *g = &M.g3d;
    if (dw0 & (1u << 23)) { M.error = "3DPRIMITIVE indirect not modelled"; return -1; }
    uint32_t pos = (g->vft0 >> 1) & 7, posw = pos == 1 || pos == 4 || pos == 3 ? (pos == 3 ? 2 : 3) : pos == 2 ? 4 : 0;
    if (!posw) { M.error = "3DPRIMITIVE without a position format"; return -1; }
    uint32_t size = posw + !!(g->vft0 & (1u << 12)), diffuse = size;
    if (g->vft0 & (1u << 6)) size++;
    if (g->vft0 & (1u << 7)) size++;
    uint32_t ntex = (g->vft0 >> 8) & 7;
    for (uint32_t t = 0; t < ntex; t++) { uint32_t f = (g->vft1 >> (2 * t)) & 3; size += f == 0 ? 2 : f == 1 ? 3 : f == 2 ? 4 : 1; }
    uint32_t words = len - 1, count = words / size, prim = (dw0 >> 18) & 0x1f;
    if (words % size) { M.error = "3DPRIMITIVE length is not whole vertices"; return -1; }
    struct gen2_vertex v[64];
    if (count > 64) { M.error = "3DPRIMITIVE with more vertices than modelled"; return -1; }
    for (uint32_t i = 0; i < count; i++) {
        uint32_t base = at + 4 + i * size * 4, x = rd32(base), y = rd32(base + 4);
        memcpy(&v[i].x, &x, 4); memcpy(&v[i].y, &y, 4);
        v[i].color = (g->vft0 & (1u << 6)) ? rd32(base + diffuse * 4) : 0xffffffffu;
    }
    g->prims++;
    switch (prim) {
    case 0x0: for (uint32_t i = 0; i + 2 < count; i += 3) gen2_triangle(&v[i], &v[i + 1], &v[i + 2]); break;        /* TRILIST */
    case 0x1: for (uint32_t i = 0; i + 2 < count; i++) gen2_triangle(&v[i], &v[i + 1], &v[i + 2]); break;          /* TRISTRIP */
    case 0x3: case 0x4: for (uint32_t i = 1; i + 1 < count; i++) gen2_triangle(&v[0], &v[i], &v[i + 1]); break;     /* TRIFAN, POLY */
    case 0x7:                                                                                                       /* RECTLIST: v0 = max corner, v2 = min */
        for (uint32_t i = 0; i + 2 < count; i += 3) {
            struct gen2_vertex a = v[i], c = v[i + 2], b = { a.x, c.y, a.color }, d = { c.x, a.y, a.color };
            a.color = c.color = v[i].color;
            gen2_triangle(&c, &b, &a); gen2_triangle(&c, &a, &d);
            g->rects++;
        }
        break;
    default: M.error = "3DPRIMITIVE type not modelled"; return -1;
    }
    return (int)len;
}
static int gen2_3d_command(uint32_t at)
{
    struct gen2_3d *g = &M.g3d;
    uint32_t dw0 = rd32(at), op = (dw0 >> 24) & 0x1f, sub = (dw0 >> 16) & 0xff, len = gen2_3d_len(dw0);
    if (op == 0x1f) return gen2_primitive(at, dw0, len);
    if (op == 0x05) g->vft0 = dw0;                                       /* 3DSTATE_VFT0 (the command is the state) */
    else if (op == 0x0a) g->vft1 = dw0;                                  /* 3DSTATE_VFT1 */
    else if (op == 0x1d && sub == 0x8e) {                                /* 3DSTATE_BUF_INFO */
        uint32_t dw1 = rd32(at + 4), addr = rd32(at + 8), id = (dw1 >> 24) & 0xf;
        if ((dw1 & (1u << 22)) && (dw1 & (1u << 21))) { M.error = "Y-tiled 3D buffer not modelled"; return -1; }
        if (id == 3) { g->color_base = addr; g->color_pitch = dw1 & 0x3ffc; g->color_tiled = (dw1 >> 22) & 1u; }
        else if (id == 7) { g->depth_base = addr; g->depth_pitch = dw1 & 0x3ffc; }
    } else if (op == 0x1d && sub == 0x85) g->dst_vars = rd32(at + 4); /* 3DSTATE_DST_BUF_VARS */
    else if (op == 0x1d && sub == 0x80) {                                /* 3DSTATE_DRAW_RECT */
        uint32_t a = rd32(at + 8), b = rd32(at + 12), o = rd32(at + 16);
        g->dr_xmin = a & 0xffff; g->dr_ymin = a >> 16; g->dr_xmax = b & 0xffff; g->dr_ymax = b >> 16;
        g->dr_ox = (int16_t)(o & 0xffff); g->dr_oy = (int16_t)(o >> 16);
    } else g->states++;
    return (int)len;
}

/* ---- gen3 3D (915G/945G class): the subset a Mesa 21.3.9 Gallium i915
 * frame uses. Lengths follow libdrm 2.4.110 intel_decode.c (decode_3d,
 * decode_3d_1c, decode_3d_1d, decode_3d_primitive); encodings Mesa 21.3.9
 * src/gallium/drivers/i915/i915_reg.h. Interpreted: BUFFER_INFO,
 * DEST_BUFFER_VARIABLES, DRAWING_RECTANGLE, LOAD_STATE_IMMEDIATE_1 (S1, S2,
 * S4, S5, S6), MAP_STATE and SAMPLER_STATE (32-bit maps, nearest: 2D with
 * wrap, round 5 also cube and volume maps in Mesa's layouts),
 * PIXEL_SHADER_CONSTANTS and _PROGRAM (DCL, MOV, ADD, MUL, MAD, TEXLD,
 * TEXLDP), inline TRILIST/TRISTRIP/TRIFAN/POLY/RECTLIST with affine
 * attribute interpolation at pixel centres into an 8888 or 565 colour
 * buffer. Round 5: window z interpolated, the depth test and write (S6,
 * 16-bit and 24/8 depth buffers, DEST_BUFFER_VARIABLES DEPTH_FRMT), the
 * alpha test, blending (S6 colour blend, INDEPENDENT_ALPHA_BLEND for alpha,
 * CONST_BLEND_COLOR) and the S5 channel write masks. Stencil, logic ops,
 * depth offsets and fog are not modelled (a frame that needs them is a
 * model error, never silently wrong). */
static uint32_t gen3_3d_len(uint32_t dw0)
{
    uint32_t op = (dw0 >> 24) & 0x1f, sub = (dw0 >> 16) & 0xff;
    if (op == 0x1f) return (dw0 & (1u << 23)) ? 2u : (dw0 & 0x3ffffu) + 2u;
    if (op != 0x1d) return 1;
    switch (sub) {
    case 0x07: return (dw0 & 0xff) + 1;
    case 0x04: case 0x85: case 0x8e: case 0x81: case 0x80: case 0x9c: return (dw0 & 0xf) + 2;
    case 0x00: case 0x01: return (dw0 & 0x3f) + 2;
    case 0x05: return (dw0 & 0x1ff) + 2;               /* round 6: the 9-bit program length (verifier.c) */
    case 0x06: return (dw0 & 0xff) + 2;
    default: return (dw0 & 0xffff) + 2;
    }
}
struct gen3_vertex { float x, y, z; float t[10][4]; };
/* libm-free helpers (the harness links no libm). */
static float g3_floor(float x) { float i = (float)(int32_t)x; return x < i ? i - 1.0f : i; }
static float g3_min(float a, float b) { return a < b ? a : b; }
static float g3_max(float a, float b) { return a > b ? a : b; }
static float g3_src_channel(const float v[4], uint32_t sel, bool neg)
{
    float r = sel < 4 ? v[sel] : sel == 4 ? 0.0f : sel == 5 ? 1.0f : 0.0f;
    if (sel > 5) M.error = "pixel shader swizzle not modelled";
    return neg ? -r : r;
}
struct g3_regs { float r[16][4], t[11][4], oc[4], u[3][4]; };
static const float *g3_reg(struct g3_regs *R, uint32_t type, uint32_t nr)
{
    static const float zero[4];
    switch (type) {
    case 0: return R->r[nr & 15];
    case 1: return nr < 11 ? R->t[nr] : zero;
    case 2: return M.g3.c[nr & 31];
    case 4: return R->oc;
    case 6: return R->u[nr % 3];
    default: M.error = "pixel shader register type not modelled"; return zero;
    }
}
static float *g3_dst(struct g3_regs *R, uint32_t type, uint32_t nr)
{
    switch (type) {
    case 0: return R->r[nr & 15];
    case 4: return R->oc;
    case 6: return R->u[nr % 3];
    default: M.error = "pixel shader destination not modelled"; return R->u[0];
    }
}
/* Mesa 21.3.9 i915_resource_texture.c: the map layouts the sampler reads
 * (the hardware's; Mesa's layout functions follow them). Cube maps of
 * uncompressed formats: i9x5_texture_layout_cube (324-354) on both chips,
 * face f of level 0 at initial_offsets[f] * nblocks (57-61: +X (0,0), +Y
 * (1,0), +Z (1,1), -X (0,2), -Y (1,2), -Z (1,3)). Volume maps, slice q of
 * level 0: 915 i915_texture_layout_3d (388-431) at q * the stack of nine
 * levels' MAX2(2, rows); 945 i945_texture_layout_3d (524-580) at
 * q * MAX2(rows, 2). */
static uint32_t g3_pow2(uint32_t v) { uint32_t p = 1; while (p < v) p <<= 1; return p; }
static bool g3_is_945(void) { return M.device == 0x2772 || M.device == 0x27a2 || M.device == 0x27ae; }
static float g3_clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static uint32_t g3_texel_index(float c, uint32_t size, uint32_t mode)
{
    if (mode == 0) { c -= g3_floor(c); }                               /* TEXCOORDMODE_WRAP */
    else c = g3_clamp01(c);                                          /* CLAMP_EDGE, CUBE: in range */
    uint32_t i = (uint32_t)(c * (float)size);
    return i >= size ? size - 1 : i;
}
/* One texel of a 32-bit map, nearest, normalised coordinates (MS3/MS4
 * i915_reg.h 680-757, SS3 802-821); the sampler's type is the program's
 * DCL of it (D0_SAMPLE_TYPE). */
static void g3_sample(uint32_t sampler, const float coord[4], float out[4])
{
    struct gen3_3d *g = &M.g3;
    uint32_t ss3 = g->ss[sampler & 15][1], map = (ss3 >> 1) & 0xf, type = g->stype[sampler & 15];
    uint32_t ms2 = g->ms[map][0], ms3 = g->ms[map][1], ms4 = g->ms[map][2];
    uint32_t w = ((ms3 >> 10) & 0x7ff) + 1, h = ((ms3 >> 21) & 0x7ff) + 1, pitch = (((ms4 >> 21) & 0x7ff) + 1) * 4;
    uint32_t surf = (ms3 >> 7) & 7, mt = (ms3 >> 3) & 0xf;
    if (surf != 3 || mt > 3) { M.error = "texture format not modelled"; return; }
    uint32_t base = ms2 & ~3u, x, y;
    if (type == 0) {                                                 /* 2D: wrap (as before) */
        float u = coord[0] - g3_floor(coord[0]), v = coord[1] - g3_floor(coord[1]);
        x = (uint32_t)(u * (float)w) % w; y = (uint32_t)(v * (float)h) % h;
    } else if (type == 1) {                                          /* CUBE: OpenGL 1.3 table 3.19 */
        float rx = coord[0], ry = coord[1], rz = coord[2], ax = rx < 0 ? -rx : rx, ay = ry < 0 ? -ry : ry,
              az = rz < 0 ? -rz : rz, sc, tc, ma;
        unsigned face;
        if (ax >= ay && ax >= az) { face = rx >= 0 ? 0 : 3; sc = rx >= 0 ? -rz : rz; tc = -ry; ma = ax; }
        else if (ay >= az) { face = ry >= 0 ? 1 : 4; sc = rx; tc = ry >= 0 ? rz : -rz; ma = ay; }
        else { face = rz >= 0 ? 2 : 5; sc = rz >= 0 ? rx : -rx; tc = -ry; ma = az; }
        if (ma == 0) { M.error = "cube map coordinate (0,0,0)"; return; }
        static const uint32_t off[6][2] = { {0, 0}, {1, 0}, {1, 1}, {0, 2}, {1, 2}, {1, 3} };  /* +X +Y +Z -X -Y -Z */
        uint32_t n = g3_pow2(w);
        x = off[face][0] * n + g3_texel_index((sc / ma + 1) * 0.5f, w, 2);
        y = off[face][1] * n + g3_texel_index((tc / ma + 1) * 0.5f, h, 2);
        g->cube_texels++;
    } else if (type == 2) {                                          /* VOLUME */
        uint32_t d = (ms4 & 0xff) + 1, q = g3_texel_index(coord[2], d, (ss3 >> 6) & 7), rows = g3_pow2(h), slice;
        if (g3_is_945()) slice = rows < 2 ? 2 : rows;
        else {
            slice = 0;
            for (uint32_t l = 0, r = rows; l <= 8; l++, r = r > 1 ? r >> 1 : 1) slice += r < 2 ? 2 : r;
        }
        x = g3_texel_index(coord[0], w, (ss3 >> 12) & 7);
        y = q * slice + g3_texel_index(coord[1], h, (ss3 >> 9) & 7);
        g->volume_texels++;
    } else { M.error = "sampler type not modelled"; return; }
    if ((ms3 & 3u) == 3u) { M.error = "Y-tiled texture map not modelled"; return; }
    uint8_t *tp = surface_ptr(base, pitch, ms3 & 2u, x * 4u, y, 4);   /* round 7: MS3_TILED_SURFACE */
    if (!tp) { M.error = "texture read fault"; return; }
    uint32_t t; memcpy(&t, tp, 4);
    g->tiled_texels += (ms3 & 2u) != 0;
    uint32_t a = t >> 24, b2 = (t >> 16) & 0xff, b1 = (t >> 8) & 0xff, b0 = t & 0xff;
    float r, gg, bb;
    if (mt == 0 || mt == 2) { r = b2; gg = b1; bb = b0; } else { r = b0; gg = b1; bb = b2; }   /* ARGB / ABGR */
    out[0] = r / 255.0f; out[1] = gg / 255.0f; out[2] = bb / 255.0f; out[3] = (mt >= 2 ? 255u : a) / 255.0f;
    g->texels++;
}
static void g3_run(struct g3_regs *R)
{
    const struct gen3_3d *g = &M.g3;
    for (uint32_t i = 0; i + 3 <= g->ps_len; i += 3) {
        uint32_t a0 = g->ps[i], a1 = g->ps[i + 1], a2 = g->ps[i + 2], op = (a0 >> 24) & 0x1f;
        if (op == 0x19 || op == 0x00) continue;                       /* DCL, NOP */
        if (op >= 0x15 && op <= 0x17) {                               /* TEXLD, TEXLDP, TEXLDB */
            const float *c = g3_reg(R, (a1 >> 24) & 7, (a1 >> 17) & 0xf);
            float co[4] = { c[0], c[1], c[2], c[3] }, out[4] = { 0 };
            if (op == 0x16 && c[3] != 0.0f) { co[0] /= c[3]; co[1] /= c[3]; co[2] /= c[3]; }
            g3_sample(a0 & 0xf, co, out);
            memcpy(g3_dst(R, (a0 >> 19) & 7, (a0 >> 14) & 0xf), out, sizeof(out));
            continue;
        }
        const float *s0 = g3_reg(R, (a0 >> 7) & 7, (a0 >> 2) & 0xf);
        const float *s1 = g3_reg(R, (a1 >> 13) & 7, (a1 >> 8) & 0xf);
        const float *s2 = g3_reg(R, (a2 >> 21) & 7, (a2 >> 16) & 0xf);
        float x0[4], x1[4], x2[4], res[4];
        for (int c = 0; c < 4; c++) {
            static const int sh0[4] = { 28, 24, 20, 16 };
            x0[c] = g3_src_channel(s0, (a1 >> sh0[c]) & 7, (a1 >> (sh0[c] + 3)) & 1);
        }
        x1[0] = g3_src_channel(s1, (a1 >> 4) & 7, (a1 >> 7) & 1);
        x1[1] = g3_src_channel(s1, a1 & 7, (a1 >> 3) & 1);
        x1[2] = g3_src_channel(s1, (a2 >> 28) & 7, (a2 >> 31) & 1);
        x1[3] = g3_src_channel(s1, (a2 >> 24) & 7, (a2 >> 27) & 1);
        x2[0] = g3_src_channel(s2, (a2 >> 12) & 7, (a2 >> 15) & 1);
        x2[1] = g3_src_channel(s2, (a2 >> 8) & 7, (a2 >> 11) & 1);
        x2[2] = g3_src_channel(s2, (a2 >> 4) & 7, (a2 >> 7) & 1);
        x2[3] = g3_src_channel(s2, a2 & 7, (a2 >> 3) & 1);
        for (int c = 0; c < 4; c++) {
            switch (op) {
            case 0x1: res[c] = x0[c] + x1[c]; break;                    /* ADD */
            case 0x2: res[c] = x0[c]; break;                            /* MOV */
            case 0x3: res[c] = x0[c] * x1[c]; break;                    /* MUL */
            case 0x4: res[c] = x0[c] * x1[c] + x2[c]; break;            /* MAD */
            default: M.error = "pixel shader instruction not modelled"; return;
            }
            if (a0 & (1u << 22)) res[c] = res[c] < 0 ? 0 : res[c] > 1 ? 1 : res[c];   /* A0_DEST_SATURATE */
        }
        float *d = g3_dst(R, (a0 >> 19) & 7, (a0 >> 14) & 0xf);
        for (int c = 0; c < 4; c++) if (a0 & (1u << (10 + c))) d[c] = res[c];
    }
}
static uint32_t g3_unorm(float v) { return v <= 0 ? 0 : v >= 1 ? 255 : (uint32_t)(v * 255.0f + 0.5f); }
/* COMPAREFUNC_* (i915_reg.h 893-900): ALWAYS, NEVER, LESS, EQUAL, LEQUAL,
 * GREATER, NOTEQUAL, GEQUAL. */
static bool g3_compare(uint32_t func, uint32_t a, uint32_t b)
{
    switch (func & 7) {
    case 0: return true;
    case 1: return false;
    case 2: return a < b;
    case 3: return a == b;
    case 4: return a <= b;
    case 5: return a > b;
    case 6: return a != b;
    default: return a >= b;
    }
}
/* BLENDFACT_* (i915_reg.h 928-942) for channel c of the source/destination. */
static float g3_factor(uint32_t f, const float src[4], const float dst[4], const float k[4], int c)
{
    switch (f) {
    case 0x1: return 0;
    case 0x2: return 1;
    case 0x3: return src[c];
    case 0x4: return 1 - src[c];
    case 0x5: return src[3];
    case 0x6: return 1 - src[3];
    case 0x7: return dst[3];
    case 0x8: return 1 - dst[3];
    case 0x9: return dst[c];
    case 0xa: return 1 - dst[c];
    case 0xb: return c == 3 ? 1 : g3_min(src[3], 1 - dst[3]);
    case 0xc: return k[c];
    case 0xd: return 1 - k[c];
    case 0xe: return k[3];
    case 0xf: return 1 - k[3];
    default: M.error = "blend factor not modelled"; return 0;
    }
}
/* BLENDFUNC_* (i915_reg.h 239-244): ADD, SUBTRACT, REVERSE_SUBTRACT, MIN, MAX. */
static float g3_blend(uint32_t func, float s, float sf, float d, float df)
{
    switch (func & 7) {
    case 0: return s * sf + d * df;
    case 1: return s * sf - d * df;
    case 2: return d * df - s * sf;
    case 3: return g3_min(s, d);
    case 4: return g3_max(s, d);
    default: M.error = "blend function not modelled"; return 0;
    }
}
static void g3_pixel(int32_t x, int32_t y, float z, const float t[10][4])
{
    struct gen3_3d *g = &M.g3;
    x += g->dr_ox; y += g->dr_oy;                                    /* round 6: buffer coordinates (gen2_pixel) */
    if (x < g->dr_xmin || x > g->dr_xmax || y < g->dr_ymin || y > g->dr_ymax) return;
    uint32_t s5 = g->s[5], s6 = g->s[6];
    if (s5 & ((1u << 3) | (1u << 2) | (1u << 0) | (1u << 25) | (1u << 24))) {
        M.error = "stencil, logic op, global depth offset or fog not modelled"; return;
    }
    struct g3_regs R;
    memset(&R, 0, sizeof(R));
    for (int i = 0; i < 10; i++) memcpy(R.t[i], t[i], sizeof(R.t[i]));
    g3_run(&R);
    if (s6 & (1u << 31)) {                                           /* S6_ALPHA_TEST_ENABLE */
        if (!g3_compare(s6 >> 28, g3_unorm(R.oc[3]), (s6 >> 20) & 0xff)) { g->alpha_killed++; return; }
    }
    /* The depth test and write (S6 bits 19, 18-16, 3; DEST_BUFFER_VARIABLES
     * DEPTH_FRMT 16 fixed or 24 fixed with 8 other: i915_reg.h 171-173). */
    if (s6 & ((1u << 19) | (1u << 3))) {
        uint32_t fmt = (g->dst_vars >> 2) & 3, cpp = fmt == 2 ? 4 : 2, max = fmt == 2 ? 0xffffffu : 0xffffu;
        if (fmt == 1) { M.error = "16-bit float depth not modelled"; return; }
        uint8_t *dp = surface_ptr(g->depth_base, g->depth_pitch, g->depth_tiled, (uint32_t)x * cpp, (uint32_t)y, cpp);
        if (!dp) { M.error = "3D depth access fault"; return; }
        uint32_t stored = 0;
        memcpy(&stored, dp, cpp);
        uint32_t zi = (uint32_t)(g3_clamp01(z) * (float)max + 0.5f);
        if ((s6 & (1u << 19)) && !g3_compare(s6 >> 16, zi, stored & max)) { g->depth_fail++; return; }
        g->depth_pass++;
        if (s6 & (1u << 3)) {
            uint32_t v = (stored & ~max) | zi;
            memcpy(dp, &v, cpp);
            g->depth_writes++;
        }
    }
    if (!(s6 & (1u << 2))) return;                                   /* S6_COLOR_WRITE_ENABLE */
    uint32_t fmt = (g->dst_vars >> 8) & 0xf, cpp = fmt == 3 ? 4 : 2;
    uint8_t *p = surface_ptr(g->color_base, g->color_pitch, g->color_tiled, (uint32_t)x * cpp, (uint32_t)y, cpp);
    if (!p) { M.error = "3D color write fault"; return; }
    g->tiled_pixels += g->color_tiled != 0;
    uint32_t old = 0;
    memcpy(&old, p, cpp);
    float dst[4];
    if (cpp == 4) { dst[0] = ((old >> 16) & 0xff) / 255.0f; dst[1] = ((old >> 8) & 0xff) / 255.0f; dst[2] = (old & 0xff) / 255.0f; dst[3] = (old >> 24) / 255.0f; }
    else { dst[0] = ((old >> 11) & 31) / 31.0f; dst[1] = ((old >> 5) & 63) / 63.0f; dst[2] = (old & 31) / 31.0f; dst[3] = 1; }
    float src[4] = { g3_clamp01(R.oc[0]), g3_clamp01(R.oc[1]), g3_clamp01(R.oc[2]), g3_clamp01(R.oc[3]) }, out[4];
    if (s6 & (1u << 15)) {                                           /* S6_CBUF_BLEND_ENABLE */
        float k[4] = { ((g->blend_color >> 16) & 0xff) / 255.0f, ((g->blend_color >> 8) & 0xff) / 255.0f,
                       (g->blend_color & 0xff) / 255.0f, (g->blend_color >> 24) / 255.0f };
        uint32_t func = (s6 >> 12) & 7, sf = (s6 >> 8) & 0xf, df = (s6 >> 4) & 0xf;
        for (int c = 0; c < 4; c++) {
            bool alpha = c == 3 && g->iab_enable;
            uint32_t fu = alpha ? g->iab_func : func, s_ = alpha ? g->iab_src : sf, d_ = alpha ? g->iab_dst : df;
            out[c] = g3_clamp01(g3_blend(fu, src[c], g3_factor(s_, src, dst, k, c), dst[c], g3_factor(d_, src, dst, k, c)));
        }
        g->blended++;
    } else memcpy(out, src, sizeof(out));
    /* S5_WRITEDISABLE_ALPHA/RED/GREEN/BLUE (bits 31-28) keep the channel. */
    for (int c = 0; c < 4; c++) if (s5 & (1u << (c == 3 ? 31 : 30 - c))) out[c] = dst[c];
    uint32_t r = g3_unorm(out[0]), gg = g3_unorm(out[1]), b = g3_unorm(out[2]), a = g3_unorm(out[3]);
    if (cpp == 4) { uint32_t v = (a << 24) | (r << 16) | (gg << 8) | b; memcpy(p, &v, 4); }
    else { uint16_t v = (uint16_t)(((r >> 3) << 11) | ((gg >> 2) << 5) | (b >> 3)); memcpy(p, &v, 2); }
    g->pixels++;
}
static float g3_edge(const struct gen3_vertex *a, const struct gen3_vertex *b, float x, float y)
{ return (b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x); }
static void g3_triangle(const struct gen3_vertex *v0, const struct gen3_vertex *v1, const struct gen3_vertex *v2)
{
    float area = g3_edge(v0, v1, v2->x, v2->y);
    if (area == 0) return;
    float minx = g3_min(v0->x, g3_min(v1->x, v2->x)), maxx = g3_max(v0->x, g3_max(v1->x, v2->x));
    float miny = g3_min(v0->y, g3_min(v1->y, v2->y)), maxy = g3_max(v0->y, g3_max(v1->y, v2->y));
    for (int32_t y = (int32_t)miny; y <= (int32_t)maxy; y++)
        for (int32_t x = (int32_t)minx; x <= (int32_t)maxx; x++) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float w0 = g3_edge(v1, v2, px, py), w1 = g3_edge(v2, v0, px, py), w2 = g3_edge(v0, v1, px, py);
            if (!((area > 0 && w0 >= 0 && w1 >= 0 && w2 >= 0) || (area < 0 && w0 <= 0 && w1 <= 0 && w2 <= 0))) continue;
            float t[10][4];
            for (int i = 0; i < 10; i++)
                for (int c = 0; c < 4; c++) t[i][c] = (w0 * v0->t[i][c] + w1 * v1->t[i][c] + w2 * v2->t[i][c]) / area;
            g3_pixel(x, y, (w0 * v0->z + w1 * v1->z + w2 * v2->z) / area, t);
        }
    M.g3.tris++;
}
/* The inline vertex (Mesa 21.3.9 i915_state_derived.c calculate_vertex_layout:
 * position per S4 VFMT_XYZ/XYZW/XY/XYW, diffuse and specular 4UB BGRA when
 * S4_VFMT_COLOR/SPEC_FOG, then the texture coordinates of S2 TEXCOORDFMT). */
static int g3_vertex(uint32_t at, struct gen3_vertex *v)
{
    struct gen3_3d *g = &M.g3;
    uint32_t s4 = g->s[4], s2 = g->s[2], pos = (s4 >> 6) & 7, n = 0;
    memset(v, 0, sizeof(*v));
    for (int i = 0; i < 10; i++) v->t[i][3] = 1.0f;
    if (s4 & ((1u << 12) | (1u << 9) | (1u << 2))) { M.error = "vertex format (point width, depth offset, fog) not modelled"; return -1; }
    uint32_t pw = pos == 1 ? 3 : pos == 2 ? 4 : pos == 3 ? 2 : pos == 4 ? 3 : 0;
    if (!pw) { M.error = "3DPRIMITIVE without a position format"; return -1; }
    uint32_t x = rd32(at), y = rd32(at + 4);
    memcpy(&v->x, &x, 4); memcpy(&v->y, &y, 4);
    if (pos == 1 || pos == 2) { uint32_t z = rd32(at + 8); memcpy(&v->z, &z, 4); }   /* VFMT_XYZ, XYZW: window z */
    n = pw;
    for (int c = 8; c <= 9; c++) {
        if (!(s4 & (c == 8 ? (1u << 10) : (1u << 11)))) continue;
        uint32_t d = rd32(at + n * 4u);
        v->t[c][0] = ((d >> 16) & 0xff) / 255.0f; v->t[c][1] = ((d >> 8) & 0xff) / 255.0f;
        v->t[c][2] = (d & 0xff) / 255.0f; v->t[c][3] = (d >> 24) / 255.0f;
        n++;
    }
    for (int u = 0; u < 8; u++) {
        uint32_t f = (s2 >> (4 * u)) & 0xf, k = f == 0 ? 2 : f == 1 ? 3 : f == 2 ? 4 : f == 3 ? 1 : 0;
        if (f == 0xf) continue;
        if (!k) { M.error = "16-bit texture coordinates not modelled"; return -1; }
        for (uint32_t c = 0; c < k; c++) { uint32_t d = rd32(at + (n + c) * 4u); memcpy(&v->t[u][c], &d, 4); }
        n += k;
    }
    return (int)n;
}
/* Round 6: PRIM_INDIRECT_SEQUENTIAL (Mesa 7.11.2's classic i915 context,
 * intel_tris.c intel_flush_prim 243-276): count = dw0 bits 15:0 vertices
 * from the S0 buffer (S0_VB_OFFSET_MASK 0x0ffffffc), starting at the
 * vertex the second dword names, S1 VERTEX_PITCH dwords apart. Indexed
 * (PRIM_INDIRECT_ELTS) draws are not modelled. */
static int gen3_primitive(uint32_t at, uint32_t dw0, uint32_t len)
{
    struct gen3_3d *g = &M.g3;
    bool indirect = dw0 & (1u << 23);
    if (indirect && (dw0 & (1u << 17))) { M.error = "3DPRIMITIVE indexed indirect not modelled"; return -1; }
    uint32_t pitch = (g->s[1] >> 16) & 0x3f, prim = (dw0 >> 18) & 0x1f, words = len - 1;
    if (!pitch || (!indirect && words % pitch)) { M.error = "3DPRIMITIVE length is not whole vertices"; return -1; }
    uint32_t count = indirect ? dw0 & 0xffffu : words / pitch;
    uint32_t first = indirect ? (g->s[0] & 0x0ffffffcu) + rd32(at + 4) * pitch * 4u : at + 4;
    static struct gen3_vertex v[256];
    if (count > 256) { M.error = "3DPRIMITIVE with more vertices than modelled"; return -1; }
    for (uint32_t i = 0; i < count; i++) {
        int n = g3_vertex(first + i * pitch * 4, &v[i]);
        if (n < 0) return -1;
        if ((uint32_t)n != pitch) { M.error = "vertex size differs from S1 vertex pitch"; return -1; }
    }
    if (indirect) g->indirect++;
    g->prims++;
    switch (prim) {
    case 0x0: for (uint32_t i = 0; i + 2 < count; i += 3) g3_triangle(&v[i], &v[i + 1], &v[i + 2]); break;
    case 0x1: for (uint32_t i = 0; i + 2 < count; i++) g3_triangle(&v[i], &v[i + 1], &v[i + 2]); break;
    case 0x3: case 0x4: for (uint32_t i = 1; i + 1 < count; i++) g3_triangle(&v[0], &v[i], &v[i + 1]); break;
    case 0x7:                                                   /* RECTLIST: v0 max corner, v1, v2 min corner */
        for (uint32_t i = 0; i + 2 < count; i += 3) {
            struct gen3_vertex d = v[i];
            d.x = v[i].x + v[i + 2].x - v[i + 1].x; d.y = v[i].y + v[i + 2].y - v[i + 1].y;
            d.z = v[i].z + v[i + 2].z - v[i + 1].z;
            for (int k = 0; k < 10; k++) for (int c = 0; c < 4; c++) d.t[k][c] = v[i].t[k][c] + v[i + 2].t[k][c] - v[i + 1].t[k][c];
            g3_triangle(&v[i], &v[i + 1], &v[i + 2]); g3_triangle(&v[i], &v[i + 2], &d);
            g->rects++;
        }
        break;
    default: M.error = "3DPRIMITIVE type not modelled"; return -1;
    }
    return (int)len;
}
static int gen3_3d_command(uint32_t at)
{
    struct gen3_3d *g = &M.g3;
    uint32_t dw0 = rd32(at), op = (dw0 >> 24) & 0x1f, sub = (dw0 >> 16) & 0xff, len = gen3_3d_len(dw0);
    if (op == 0x1f) return gen3_primitive(at, dw0, len);
    if (op == 0x0b) {                                           /* INDEPENDENT_ALPHA_BLEND (i915_reg.h 226-237) */
        if (dw0 & (1u << 23)) g->iab_enable = (dw0 >> 22) & 1;
        if (dw0 & (1u << 21)) g->iab_func = (dw0 >> 16) & 7;
        if (dw0 & (1u << 11)) g->iab_src = (dw0 >> 6) & 0xf;
        if (dw0 & (1u << 5)) g->iab_dst = dw0 & 0xf;
        g->states++;
        return (int)len;
    }
    if (op != 0x1d) { g->states++; return (int)len; }
    switch (sub) {
    case 0x8e: {                                                /* BUFFER_INFO */
        uint32_t dw1 = rd32(at + 4), addr = rd32(at + 8), id = (dw1 >> 24) & 0xf;
        if ((dw1 & (1u << 22)) && (dw1 & (1u << 21))) { M.error = "Y-tiled 3D buffer not modelled"; return -1; }
        if (id == 3) { g->color_base = addr; g->color_pitch = dw1 & 0x3ffc; g->color_tiled = (dw1 >> 22) & 1u; }
        else if (id == 7) { g->depth_base = addr; g->depth_pitch = dw1 & 0x3ffc; g->depth_tiled = (dw1 >> 22) & 1u; }
        break;
    }
    case 0x85: g->dst_vars = rd32(at + 4); break;
    case 0x80: {
        uint32_t a = rd32(at + 8), b = rd32(at + 12), o = rd32(at + 16);
        g->dr_xmin = a & 0xffff; g->dr_ymin = a >> 16; g->dr_xmax = b & 0xffff; g->dr_ymax = b >> 16;
        g->dr_ox = (int16_t)(o & 0xffff); g->dr_oy = (int16_t)(o >> 16);
        break;
    }
    case 0x04: {                                                /* LOAD_STATE_IMMEDIATE_1 */
        uint32_t i = 1;
        for (uint32_t n = 0; n < 8; n++) if (dw0 & (1u << (4 + n))) g->s[n] = rd32(at + 4 * i++);
        break;
    }
    case 0x00: case 0x01: {                                     /* MAP_STATE, SAMPLER_STATE */
        uint32_t mask = rd32(at + 4), i = 2;
        for (uint32_t n = 0; n < 16; n++) {
            if (!(mask & (1u << n))) continue;
            for (uint32_t k = 0; k < 3; k++) (sub ? g->ss : g->ms)[n][k] = rd32(at + 4 * (i + k));
            i += 3;
        }
        break;
    }
    case 0x05:                                                  /* PIXEL_SHADER_PROGRAM */
        g->ps_len = len - 1 > 123 * 3 ? 123 * 3 : len - 1;
        for (uint32_t i = 0; i < g->ps_len; i++) g->ps[i] = rd32(at + 4 + 4 * i);
        /* DCL of a sampler (REG_TYPE_S 3 at D0 bits 21-19, its number at
         * 17-14): D0_SAMPLE_TYPE (bits 23-22) 2D, CUBE, VOLUME. */
        memset(g->stype, 0, sizeof(g->stype));
        for (uint32_t i = 0; i + 3 <= g->ps_len; i += 3)
            if (((g->ps[i] >> 24) & 0x1f) == 0x19 && ((g->ps[i] >> 19) & 7) == 3)
                g->stype[(g->ps[i] >> 14) & 0xf] = (uint8_t)((g->ps[i] >> 22) & 3);
        g->programs++;
        break;
    case 0x88: g->blend_color = rd32(at + 4); g->states++; break;   /* CONST_BLEND_COLOR */
    case 0x06: {                                                /* PIXEL_SHADER_CONSTANTS */
        uint32_t mask = rd32(at + 4), i = 2;
        for (uint32_t n = 0; n < 32; n++) {
            if (!(mask & (1u << n))) continue;
            for (uint32_t c = 0; c < 4; c++) { uint32_t d = rd32(at + 4 * (i + c)); memcpy(&g->c[n][c], &d, 4); }
            i += 4;
        }
        break;
    }
    default: g->states++; break;
    }
    return (int)len;
}

/* Executes one command at *at (a GGTT address); returns its length in
 * dwords, 0 at MI_BATCH_BUFFER_END, -1 on an unknown command. */
static int exec_batch(uint32_t start);
static int command(uint32_t at, bool in_batch)
{
    uint32_t dw0 = rd32(at), type = dw0 >> 29;
    if (type == 0) {
        switch ((dw0 >> 23) & 0x3f) {
        case 0x00: return 1;                                           /* MI_NOOP */
        case 0x02: M.user_irq++; dm_user_interrupt(); return 1;        /* MI_USER_INTERRUPT */
        case 0x04: M.mi_flush++; return 1;                             /* MI_FLUSH */
        case 0x0a: return in_batch ? 0 : -1;                           /* MI_BATCH_BUFFER_END */
        case 0x12:                                                     /* MI_LOAD_SCAN_LINES_INCL (round 9) */
            if (!in_batch || (dw0 & 0x3f)) return -1;
            M.scanline_loads++; M.scanline_window = rd32(at + 4); M.scanline_pipe = (dw0 >> 20) & 1u;
            return 2;
        case 0x03:                                                     /* MI_WAIT_FOR_EVENT (round 9) */
            if (!in_batch && dw0 == ((0x03u << 23) | (1u << 16))) { M.overlay_waits++; return 1; }
            if (!in_batch) return -1;
            M.scanline_waits++; M.wait_event = dw0 & 0x7fffffu;
            return 1;
        case 0x11: {                                                   /* MI_OVERLAY_FLIP: kernel ring only */
            if (in_batch) return -1;
            uint32_t address = rd32(at + 4) & ~1u;
            const uint8_t *regs = bus_ptr(address, sizeof(M.overlay_registers));
            if (!regs) return -1;
            memcpy(M.overlay_registers, regs, sizeof(M.overlay_registers));
            switch ((dw0 >> 21) & 3u) {
            case 0: M.overlay_updates++; break;
            case 1: M.overlay_on++; break;
            case 2: M.overlay_off++; break;
            default: return -1;
            }
            return 2;
        }
        case 0x21: hws_store(rd32(at + 4), rd32(at + 8)); return 3;    /* MI_STORE_DWORD_INDEX */
        case 0x31: {                                                   /* MI_BATCH_BUFFER_START */
            if (in_batch || !(dw0 & (2u << 6))) return -1;
            uint32_t a = rd32(at + 4);
            if (!(a & 1u)) { M.error = "secure batch"; return -1; }    /* non-secure expected */
            M.batch_start[M.batches % 16] = a & ~3u;      /* the last 16 */
            M.batches++;
            return exec_batch(a & ~3u) ? -1 : 2;
        }
        }
        return -1;
    }
    if (type == 2) {
        uint32_t op = (dw0 >> 22) & 0x7f;
        struct blit b = { .op = op };
        /* Pitches are signed 16-bit (sign-extended: the u32 row arithmetic
         * of blit_exec is then start + y * pitch modulo 2^32; address-register
         * blits start at the address the command names, i815 PRM 12.3.14). */
        if (op == 0x40) { b.dpitch = (uint32_t)(int32_t)(int16_t)(rd32(at + 4) & 0xffff); uint32_t hw = rd32(at + 8); b.height = hw >> 16; b.width = hw & 0xffff; b.dst = rd32(at + 12); b.color = rd32(at + 16); blit_exec(&b); return 5; }
        if (op == 0x43) { b.dpitch = (uint32_t)(int32_t)(int16_t)(rd32(at + 4) & 0xffff); uint32_t hw = rd32(at + 8); b.height = hw >> 16; b.width = hw & 0xffff; b.dst = rd32(at + 12); b.spitch = (uint32_t)(int32_t)(int16_t)(rd32(at + 16) & 0xffff); b.src = rd32(at + 20); blit_exec(&b); return 6; }
        /* The 2D owner's XY_COLOR_BLT (0x50) and XY_SRC_COPY_BLT (0x53),
         * 32 bpp: intel2d/engine.c fill/copy_packet. */
        if (op == 0x50 || op == 0x53) {
            /* BR13 bits 25:24: 8, 565, 1555, 8888 bpp; dw0 bits 21/20: write
             * alpha / RGB (Linux intel_gpu_commands.h BLT_WRITE_A/RGB). */
            uint32_t br13 = rd32(at + 4), pitch = (uint32_t)(int32_t)(int16_t)(br13 & 0xffff), tl = rd32(at + 8), br = rd32(at + 12), base = rd32(at + 16);
            uint32_t depth = (br13 >> 24) & 3, cpp = depth == 3 ? 4 : depth ? 2 : 1;
            uint32_t mask = cpp == 4 ? ((dw0 & (1u << 21)) ? 0xff000000u : 0) | ((dw0 & (1u << 20)) ? 0x00ffffffu : 0) : cpp == 2 ? 0xffffu : 0xffu;
            uint32_t x1 = tl & 0xffff, y1 = tl >> 16, x2 = br & 0xffff, y2 = br >> 16;
            /* XY operands (verifier.c header, lead decision 9): the
             * rectangle's rows at |pitch|; a negative pitch walks them from
             * the last row up (mirroring when only one operand is negative,
             * a backward copy when both are), so the scan starts at row
             * y1 + h - 1 and steps by the signed pitch. */
            uint32_t h = y2 - y1, apitch = (int32_t)pitch < 0 ? 0u - pitch : pitch;
            b.op = op; b.dst = base + (y1 + ((int32_t)pitch < 0 ? h - 1 : 0)) * apitch + x1 * cpp; b.dpitch = pitch;
            b.width = (x2 - x1) * cpp; b.height = h;
            b.cpp = cpp; b.mask = mask;
            if (op == 0x50) { b.op = 0x40; b.color = rd32(at + 20); blit_exec(&b); return 6; }
            uint32_t stl = rd32(at + 20); b.spitch = (uint32_t)(int32_t)(int16_t)(rd32(at + 24) & 0xffff);
            uint32_t aspitch = (int32_t)b.spitch < 0 ? 0u - b.spitch : b.spitch;
            b.src = rd32(at + 28) + ((stl >> 16) + ((int32_t)b.spitch < 0 ? h - 1 : 0)) * aspitch + (stl & 0xffff) * cpp; b.op = 0x43;
            if (((int32_t)b.spitch < 0) != ((int32_t)pitch < 0)) M.mirrored++;
            /* fx-intelops round 4: a forward XY_SRC_COPY_BLT within one
             * surface whose destination starts below its source reads each
             * source row before the copy overwrites it (the rows from the
             * last up; one row is read whole before it is written, so a
             * horizontal overlap is safe either way). The Intel drivers rely
             * on the blitter for overlapping self-copies: xf86-video-intel
             * 2.21.15 uxa/intel_uxa.c intel_uxa_prepare_copy/intel_uxa_copy
             * ignore UXA's xdir/ydir and emit one blit, and SNA routes gen2
             * and gen3 self-copies to the BLT because the 3D path cannot
             * (sna/gen2_render.c 3205, sna/gen3_render.c 5628). */
            if (rd32(at + 28) == base && b.spitch == pitch && (int32_t)pitch > 0 && (stl >> 16) < y1) {
                b.upward = true; M.upward_copies++;
            }
            blit_exec(&b); return 8;
        }
    }
    if (type == 3) return M.gen3 ? gen3_3d_command(at) : gen2_3d_command(at);
    return -1;
}
static int exec_batch(uint32_t start)
{
    for (uint32_t at = start, n = 0; n < 4096; n++) {
        int len = command(at, true);
        if (len == 0) return 0;
        if (len < 0) { M.error = "unknown batch command"; return -1; }
        at += (uint32_t)len * 4u;
    }
    M.error = "runaway batch"; return -1;
}
/* One step of the command streamer: everything between HEAD and TAIL. */
static void cs_step(void)
{
    uint32_t ctl = M.regs[R_CTL / 4];
    if (M.hang || !(ctl & 1u)) return;
    uint32_t size = (ctl & 0x1ff000u) + 4096u, start = M.regs[R_START / 4];
    uint32_t head = M.regs[R_HEAD / 4] & 0x1ffffcu, tail = M.regs[R_TAIL / 4] & 0x1ffff8u;
    while (head != tail && !M.error) {
        int len = command(start + head, false);
        if (len < 0) { if (!M.error) M.error = "unknown ring command"; break; }
        head = (head + (uint32_t)len * 4u) % size;
    }
    M.regs[R_HEAD / 4] = head;
}

/* fx-i915 round 11: the display half (pipes, PIPESTAT and the interrupt
 * registers, GMBUS, the panel sequencer, VGA ports, the ROM); inert until a
 * scenario lends the display (DM.on). */
#include "i915_display_model.h"

/* ---- the lease ------------------------------------------------------------ */
/* fx-i915 round 5: accesses outside the intel2d owner's register lease
 * (driver.c intel2d_i915_mmio_ok: [0, 0x10000), reads also [0x70000,
 * 0x72000), and on gen3 the read of DCC at 0x10200); the gen2 GTT at
 * 0x10000 is the GTT map's. */
static bool lease_ok(uint32_t off, unsigned bytes, bool write)
{
    if (DM.on) return true;                 /* round 11: the display lease is the whole BAR */
    if (off + bytes <= 0x10000u) return true;
    if (M.gen3 && !write && off >= 0x10200u && off + bytes <= 0x10204u) return true;
    return !write && off >= 0x70000u && off + bytes <= 0x72000u;
}
static uint32_t mmio_read(void *ctx, uint32_t off, unsigned bytes)
{
    if (off >= MMIO_BYTES) { M.error = "mmio read beyond the BAR"; return 0; }
    if (!lease_ok(off, bytes, false)) { M.outside_lease++; M.outside_last = off; }
    { uint32_t dv; if (dm_read(off, bytes, &dv)) return dv; }
    if (off == R_HIC && (M.regs[R_HIC / 4] & (1u << 31)) && !M.hic_stuck && M.hic_reads_left-- <= 0) {
        M.regs[R_HIC / 4] &= ~(1u << 31);               /* the chipset completes the flush */
        M.hic_flushes++;
    }
    if (off == R_MI_MODE) {
        /* gen3 MODE_IDLE: the ring is empty (HEAD == TAIL), stopped or not
         * (Linux v6.1.100 gt/intel_engine_cs.c ring_is_idle reads it for
         * GRAPHICS_VER > 2 while the ring runs; the 2D owner's gen3 idle
         * proof, intel2d/engine.c chip_idle, reads the same bit). */
        uint32_t v = M.regs[off / 4] & 0xffff;
        if ((M.regs[R_HEAD / 4] & 0x1ffffcu) == (M.regs[R_TAIL / 4] & 0x1ffff8u)) v |= 1u << 9;
        return v;
    }
    uint32_t v = M.regs[(off & ~3u) / 4] >> ((off & 3u) * 8);
    if (M.dcc_unreadable && (off & ~3u) == 0x10200u) v = 0xffffffffu;   /* round 8: MCHBAR unreadable */
    return bytes == 4 ? v : bytes == 2 ? (v & 0xffff) : (v & 0xff);
}
static void mmio_write(void *ctx, uint32_t off, uint32_t value, unsigned bytes)
{
    if (off >= MMIO_BYTES) { M.error = "mmio write beyond the BAR"; return; }
    if (!lease_ok(off, bytes, true)) { M.outside_lease++; M.outside_last = off | 0x80000000u; }
    if (dm_write(off, value, bytes)) return;
    if (off == R_PGETBL && M.pgtbl_stuck) value &= ~1u;  /* round 11: the enable bit does not take */
    if (off == R_TAIL && (value & 0x1ffff8u) != (M.regs[R_HEAD / 4] & 0x1ffffcu)) {
        M.tail_writes++;
        /* Publication rule: a completed chipset flush and a cache write-back
         * since the previous TAIL that started work (gen2 HIC). */
        if (!M.gen3 && (M.hic_flushes == M.flushes_at_tail_check || M.wbinvd == M.wbinvd_at_tail_check)) M.unpublished_tails++;
        /* gen3: the chipset flush is a write to the flush page
         * (intel-gtt.c i9xx_chipset_flush) since the previous such TAIL. */
        if (M.gen3 && M.ifp_writes == M.ifp_at_tail_check) M.unpublished_tails++;
        M.flushes_at_tail_check = M.hic_flushes; M.wbinvd_at_tail_check = M.wbinvd; M.ifp_at_tail_check = M.ifp_writes;
    }
    if (off == R_HIC && (value & (1u << 31))) M.hic_reads_left = 2;
    if (off == R_MI_MODE) {                              /* masked register */
        uint32_t mask = value >> 16, v = M.regs[off / 4];
        M.regs[off / 4] = (v & ~mask) | (value & mask & 0xffff);
        return;
    }
    if (bytes == 2) M.regs[(off & ~3u) / 4] = (M.regs[(off & ~3u) / 4] & ~(0xffffu << ((off & 2u) * 8))) | ((value & 0xffff) << ((off & 2u) * 8));
    else M.regs[off / 4] = value;
}
static int pci_read(void *ctx, unsigned function, unsigned where, uint32_t *value, unsigned bytes)
{
    uint32_t v = 0;
    if (function == 1 && where == 0x52) v = M.gmch_ctrl; /* GMCH_CTRL: 128 MiB aperture (bit 0 clear), GTT enabled */
    if (function == 0 && where == 0x00) v = 0x8086u | ((uint32_t)M.device << 16);
    if (function == 1 && where == 0x00) v = 0x8086u | ((uint32_t)M.bridge << 16);
    if (function == 1 && where == 0x60) v = M.ifpaddr;   /* gen3 I915_IFPADDR (0: the firmware left it disabled) */
    if (function == 0 && where == 0xc0) v = M.reset_stuck ? 0 : (M.gdrst & 1u) << 1; /* GRDOM_RESET_STATUS */
    if (function == 1 && where == 0xc8) v = M.bridge_clock_gate;
    if (function == 0 && where == 0xfc) v = M.asls;      /* ASLS (intel_pci_config.h 92) */
    if (function == 0 && where == 0xf4) v = M.lbpc;      /* LBPC (89) */
    if (function == 0 && where == 0xe8) v = M.swsci;     /* SWSCI (94) */
    *value = bytes == 4 ? v : bytes == 2 ? (v & 0xffff) : (v & 0xff);
    return 0;
}
static uint32_t pte_read(void *ctx, unsigned index) { return index < ENTRIES ? M.gtt[index] : 0; }
static void pte_write(void *ctx, unsigned index, uint32_t pte)
{
    if (index >= ENTRIES) { M.error = "pte beyond the table"; return; }
    if (index < M.lease_pages && pte == SCAN_BUS + index * 4096u + 1u) M.lease_writes++;
    else if (index < M.win_first || index >= M.win_first + M.win_pages) M.gtt_outside++;
    M.gtt[index] = pte; M.pte_writes++;
}
static void wbinvd(void *ctx) { M.wbinvd++; }
static void clflush(void *ctx, void *address, unsigned long bytes) { M.clflush++; }
/* Every clock read costs 100 ns of model time (a clock polled without a
 * wait step still advances, as real time does). */
static uint64_t now_ns(void *ctx) { M.clock += 100; return M.clock; }
static linuxdrm_u64 ldrm_now(void *ctx) { return now_ns(ctx); }
/* One wait step: 10 us of model time and the command streamer runs. A
 * wait that never ends is a test failure with a stack (ASan/UBSan report
 * the trap), never a hang. */
static void relax(void *ctx)
{
    M.clock += 10000; cs_step(); dm_tick();
    if (M.irq_attached && M.regs[0x20a0u / 4] && linuxdrm_active()) {
        if (linuxdrm_irq(linuxdrm_active()) > 0) M.irq_delivered++;
    }
    if (++M.relaxes > 20000000u) { fprintf(stderr, "model: runaway wait\n"); __builtin_trap(); }
}
static void delay_us(void *ctx, unsigned us) { M.clock += (uint64_t)us * 1000u; cs_step(); }
/* The layer's allocations (linuxdrm_platform alloc/free). Blocks of the
 * layer's process-wide state that outlives a bind are not the module's and
 * are not counted (as tests/host/vmwgfx_port_test.c module_blocks):
 * upstream lib/radix-tree.c's per-CPU pool of preloaded nodes
 * (radix_tree_preloads, filled by idr_preload up to RADIX_TREE_PRELOAD_SIZE
 * and kept for the CPU's lifetime) and the layer's current task's struct
 * pid (ldrm_set_pid keeps the last client's). A block is one when the
 * frame-pointer walk of its allocation passes through those functions. */
extern void linuxdrm__idr_preload(unsigned int gfp);
extern void linuxdrm__ldrm_set_pid(uint32_t pid);
extern void *linuxdrm__drm_atomic_state_alloc(void *);
extern int linuxdrm__drm_client_modeset_commit(void *);
extern int linuxdrm__drm_client_modeset_commit_locked(void *);
struct mblock { struct mblock *next; void *pc[6]; bool persistent; unsigned serial; };
static unsigned mserial;
static struct mblock *mblocks;
static bool allocated_in(const struct mblock *b, const void *fn)
{
    uintptr_t start = (uintptr_t)fn;
    for (unsigned i = 0; i < 6; i++)
        if ((uintptr_t)b->pc[i] >= start && (uintptr_t)b->pc[i] - start < 512) return true;
    return false;
}
static void *xalloc(void *ctx, size_t bytes)
{
    struct mblock *b = calloc(1, sizeof(*b) + 16 + bytes);
    if (!b) return NULL;
    void **fp = __builtin_frame_address(0);
    for (unsigned i = 0; i < 6 && fp && !((uintptr_t)fp & 7); i++) {
        b->pc[i] = fp[1];
        void **next = (void **)fp[0];
        if (next <= fp) break;
        fp = next;
    }
    b->persistent = allocated_in(b, (const void *)&linuxdrm__idr_preload) ||
                    allocated_in(b, (const void *)&linuxdrm__ldrm_set_pid);
    if (M.atomic_alloc_failures && (allocated_in(b,(const void *)&linuxdrm__drm_atomic_state_alloc) ||
        allocated_in(b,(const void *)&linuxdrm__drm_client_modeset_commit) ||
        allocated_in(b,(const void *)&linuxdrm__drm_client_modeset_commit_locked))) {
        M.atomic_alloc_failures--;
        free(b);
        return NULL;
    }
    if (!b->persistent) M.allocs++;
    b->serial = ++mserial;
    b->next = mblocks; mblocks = b;
    return (char *)(b + 1) + 16;
}
/* Diagnosis (I915_PORT_VERBOSE): the return addresses of every counted
 * block still live, for llvm-symbolizer. */
static void model_dump_live(void)
{
    extern char __executable_start;
    for (struct mblock *b = mblocks; b; b = b->next) {
        if (b->persistent) continue;
        fprintf(stderr, "live block %u:", b->serial);
        for (unsigned i = 0; i < 6; i++) if (b->pc[i]) fprintf(stderr, " 0x%lx", (unsigned long)((char *)b->pc[i] - &__executable_start));
        fprintf(stderr, "\n");
    }
}
static void xfree(void *ctx, void *p)
{
    if (!p) return;
    struct mblock *b = (struct mblock *)((char *)p - 16) - 1;
    for (struct mblock **at = &mblocks; *at; at = &(*at)->next)
        if (*at == b) {
            *at = b->next;
            if (!b->persistent) M.frees++;
            free(b);
            return;
        }
    fprintf(stderr, "model: free of an unknown block\n");
    __builtin_trap();
}
static unsigned model_error_logs;
static void xlog(void *ctx, const char *line)
{
    snprintf(M.lastlog, sizeof(M.lastlog), "%s", line); M.logs++;
    if (strstr(line, "allocations left") || strstr(line, "pages in")) M.leftover_logs++;
    if (strstr(line, "WARN")) M.warns++;                 /* an upstream WARN_ON/drm_WARN_ON fired */
    /* Diagnosis: I915_PORT_TRAP_WARN=1 with ASAN_OPTIONS=handle_abort=1 prints the stack of a WARN. */
    if ((strstr(line, "WARN") || strstr(line, "refcount_t")) && getenv("I915_PORT_TRAP_WARN")) abort();
    if (strstr(line, "*ERROR*")) model_error_logs++;     /* round 11: drm_err (a timed-out wait, an underrun) */
    if (M.run_fail_until_log && strstr(line, M.run_fail_until_log)) { M.run_fail_after_free = 0; M.run_fail_until_log = NULL; }
    if (getenv("I915_PORT_VERBOSE")) fprintf(stderr, "%s%s", line, line[0] && line[strlen(line) - 1] == '\n' ? "" : "\n");
}
static bool valid(void *ctx) { return !M.lost; }
/* The layer's page service (linuxdrm.h dma_alloc_run, round 4): first fit
 * over the model's RAM, zeroed, physically contiguous, below `limit`. */
static void *run_alloc(void *ctx, uint32_t pages, uint32_t limit, uint32_t *bus)
{
    if (M.run_fail || M.run_fail_after_free == 3 || (M.run_limit && M.run_pages + pages > M.run_limit)) {
        M.run_refusals++;
        return NULL;
    }
    if (M.run_fail_after_free == 1) M.run_fail_after_free = 2;
    for (uint32_t first = 0; pages && first + pages <= RAM_PAGES; first++) {
        if (((WINDOW_BUS / 4096u + first) & (pages - 1)) != 0) continue;
        uint32_t n = 0;
        while (n < pages && !M.run_used[first + n]) n++;
        if (n == pages) {
            if ((uint64_t)WINDOW_BUS + (uint64_t)(first + pages) * 4096u - 1u > limit) break;
            memset(M.run_used + first, 1, pages);
            memset(M.window + (size_t)first * 4096u, 0, (size_t)pages * 4096u);
            *bus = WINDOW_BUS + first * 4096u;
            M.runs_live++; M.run_pages += pages;
            return M.window + (size_t)first * 4096u;
        }
        first += n;
    }
    M.run_refusals++;
    return NULL;
}
static void run_free(void *ctx, void *cpu, uint32_t bus, uint32_t pages)
{
    uint32_t first = (bus - WINDOW_BUS) / 4096u;
    if (bus < WINDOW_BUS || (bus & 4095u) || first + pages > RAM_PAGES || cpu != M.window + (size_t)first * 4096u) {
        M.error = "run_free of a foreign run"; return;
    }
    for (uint32_t i = 0; i < pages; i++) {
        if (!M.run_used[first + i]) { M.error = "run_free of a free page"; return; }
        /* round 9: Linux frees pages write-back (the layer's run_free). */
        if (M.caching[first + i]) { M.error = "run freed while not write-back"; return; }
        M.run_used[first + i] = 0;
    }
    memset(M.window + (size_t)first * 4096u, 0xa5, (size_t)pages * 4096u);   /* freed memory is garbage */
    M.runs_live--; M.run_pages -= pages;
    if (M.run_fail_after_free == 2) M.run_fail_after_free = 3;
}
static linuxdrm_u64 ram_bytes(void *ctx) { return 256ull << 20; }
static unsigned long irq_save(void *ctx) { return 0; }
static void irq_restore(void *ctx, unsigned long flags) { (void)flags; }
/* Gen3 (decisions 5 and 8): the chipset flush page and the admitted
 * configuration writes. */
static void ifp_write(void *ctx, uint32_t offset, uint32_t value) { M.ifp_writes++; (void)offset; (void)value; }
static int pci_write(void *ctx, unsigned function, unsigned where, uint32_t value, unsigned bytes)
{
    if (function == 1 && where == 0x60 && bytes == 4) { M.ifpaddr = value; return 0; }
    if (M.device == 0x3577 && function == 1 && where == 0xc8 && bytes == 1 &&
        !((value ^ M.bridge_clock_gate) & ~4u)) { M.bridge_clock_gate = (uint8_t)value; return 0; }
    /* Round 11: intel_gmch_enable_gtt's I830_GMCH_ENABLED (gen2, the display lease). */
    if (function == 1 && where == 0x52 && bytes == 2 && !M.gen3 && DM.on && value == (M.gmch_ctrl | 4u)) {
        M.gmch_ctrl = value; M.gmch_writes++;
        return 0;
    }
    if (function == 0 && where == 0xf4 && bytes == 1 && DM.on) { M.lbpc = (uint8_t)value; M.lbpc_writes++; return 0; }
    if (function == 0 && where == 0xe8 && bytes == 2 && DM.on && value <= 0xffffu && !((value ^ M.swsci) & ~0x8001u)) {
        bool sci = (value & 0x8001u) == 0x8001u && !(M.swsci & 1u);
        M.swsci = (uint16_t)value; M.swsci_writes++;
        if (sci) { M.swsci_scis++; if (M.swsci_sci) M.swsci_sci(); }
        return 0;
    }
    if (function == 0 && where == 0xc0 && bytes == 1) {
        M.gdrst = value;
        if (value & 1u) {
            M.resets++;
            if (M.reset_clobber && !M.reset_stuck) {
                /* i915_pci.c GEN3_FEATURES: gpu_reset_clobbers_display.
                 * Observe the upstream bracket before destroying the
                 * display registers. Preserve framebuffer/GTT contents. */
                for (unsigned pipe = 0; pipe < 2; pipe++) {
                    if (M.regs[D_DSPCNTR(pipe) / 4] & (1u << 31)) M.reset_with_display_on++;
                    M.regs[D_DPLL(pipe) / 4] = 0;
                    M.regs[D_PIPECONF(pipe) / 4] = 0;
                    M.regs[D_DSPCNTR(pipe) / 4] = 0;
                    M.regs[D_DSPSTRIDE(pipe) / 4] = 0;
                }
                M.hang = false;
                M.regs[R_HEAD / 4] = M.regs[R_TAIL / 4] = M.regs[R_CTL / 4] = 0;
            }
        }
        return 0;
    }
    M.error = "unexpected configuration write";
    return -EPERM;
}
/* Round 8: the owner's write-combined view of the window for the present
 * (i915_port_io aperture_map): what the CPU reads through the GTT and the
 * fences at the time of the call, copied (the model has no aperture to map). */
static unsigned aperture_views;
/* Round 10: a range whose entries map consecutive pages and that no fence
 * covers is, through the aperture, just those pages: the view aliases them
 * (the CPU's write-combined path to a stolen ring, read and written while
 * the GPU runs it). Otherwise (a fenced or scattered range: the present's
 * read) a copy, as before. */
static uint8_t *aperture_alias(uint32_t offset, uint32_t bytes)
{
    struct model_fence_reg f;
    uint32_t first = offset >> 12, last = (offset + bytes - 1) >> 12;
    for (uint32_t i = first; i <= last; i++) {
        if (i >= ENTRIES || !(M.gtt[i] & 1u)) return NULL;
        if (i > first && (M.gtt[i] & ~4095u) != (M.gtt[first] & ~4095u) + (i - first) * 4096u) return NULL;
        if (model_fence_at(i << 12, &f)) return NULL;
    }
    return bus_ptr((M.gtt[first] & ~4095u) + (offset & 4095u), bytes);
}
static bool model_aliased(const void *view)
{
    const uint8_t *v = view;
    return (v >= M.scan && v < M.scan + SCAN_BYTES) ||
        (v >= M.window && v < M.window + (size_t)(RAM_PAGES + OWNER_PAGES) * 4096u);
}
static const void *model_aperture_map(void *ctx, uint32_t offset, uint32_t bytes)
{
    (void)ctx;
    if (M.aperture_fail_once) { M.aperture_fail_once=false;return NULL; }
    if (!bytes || (uint64_t)offset + bytes > APERTURE) { M.error = "aperture view outside the aperture"; return NULL; }
    uint8_t *a = aperture_alias(offset, bytes);
    if (a) { aperture_views++; M.alias_views++; M.alias_live++; return a; }
    bool fenced = false;
    struct model_fence_reg fence;
    for (uint32_t at = offset & ~4095u; at < (uint64_t)offset + bytes; at += 4096)
        if (model_fence_at(at, &fence)) { fenced = true; break; }
    if (!fenced && !(offset & 4095u) && !(bytes & 4095u)) {
        void *view = mmap(NULL, bytes, MODEL_PROT_NONE, MODEL_MAP_PRIVATE | MODEL_MAP_ANONYMOUS, -1, 0);
        if (view == (void *)(intptr_t)-1) return NULL;
        for (uint32_t i = 0; i < bytes / 4096u; i++) {
            uint32_t pte = M.gtt[offset / 4096u + i], bus = pte & ~4095u;
            int fd = -1;
            off_t pos = 0;
            if (bus >= WINDOW_BUS && bus - WINDOW_BUS < (RAM_PAGES + OWNER_PAGES) * 4096u) {
                fd = model_ram_fd; pos = bus - WINDOW_BUS;
            } else if (bus >= SCAN_BUS && bus - SCAN_BUS < SCAN_BYTES) {
                fd = model_scan_fd; pos = bus - SCAN_BUS;
            }
            if (!(pte & 1u) || fd < 0 || mmap((char *)view + i * 4096u, 4096,
                MODEL_PROT_READ | MODEL_PROT_WRITE, MODEL_MAP_FIXED | MODEL_MAP_SHARED, fd, pos) == (void *)(intptr_t)-1) {
                munmap(view, bytes); return NULL;
            }
        }
        struct model_iomap *map = malloc(sizeof(*map));
        if (!map) { munmap(view, bytes); return NULL; }
        *map = (struct model_iomap){view, bytes, model_iomaps}; model_iomaps = map;
        aperture_views++; M.alias_views++; M.alias_live++;
        return view;
    }
    /* io_mapping_map_wc/vmm_ioremap returns a page-aligned view. i915
     * reserves its low PAGE_SHIFT bits for map tags, even on the host. */
    uint8_t *v = aligned_alloc(4096, ((size_t)bytes + 4095u) & ~(size_t)4095u);
    if (!v) return NULL;
    if (aperture_rw(offset, v, bytes, false)) { free(v); M.error = "aperture view of an unmapped page"; return NULL; }
    aperture_views++;
    return v;
}
static void model_aperture_unmap(void *ctx, const void *view, uint32_t bytes)
{
    (void)ctx; (void)bytes;
    for (struct model_iomap **at = &model_iomaps; *at; at = &(*at)->next) {
        struct model_iomap *map = *at;
        if (map->base != view) continue;
        CHECK(bytes == map->bytes && M.alias_live);
        CHECK(!munmap(map->base, map->bytes));
        *at = map->next; free(map); M.alias_live--;
        return;
    }
    if (model_aliased(view)) { if (M.alias_live) M.alias_live--; else M.error = "alias view unmapped twice"; return; }
    free((void *)view);
}
static void gpu_event(void *ctx, const char *event)
{
    (void)ctx;
    if (M.gpu_event_count < 8) snprintf(M.gpu_events[M.gpu_event_count], 24, "%s", event);
    M.gpu_event_count++;
}
static const struct i915_port_io IO = {
    .mmio_read = mmio_read, .mmio_write = mmio_write, .pci_read = pci_read, .pte_read = pte_read, .pte_write = pte_write,
    .wbinvd = wbinvd, .clflush = clflush, .valid = valid, .ifp_write = ifp_write, .pci_write = pci_write,
    .aperture_map = model_aperture_map, .aperture_unmap = model_aperture_unmap,
    .gpu_event = gpu_event,
};
/* Round 11: the same lease with the display's hooks (VGA ports, ROM). */
static const struct i915_port_io IO_DISPLAY = {
    .mmio_read = mmio_read, .mmio_write = mmio_write, .pci_read = pci_read, .pte_read = pte_read, .pte_write = pte_write,
    .wbinvd = wbinvd, .clflush = clflush, .valid = valid, .ifp_write = ifp_write, .pci_write = pci_write,
    .aperture_map = model_aperture_map, .aperture_unmap = model_aperture_unmap,
    .port_read = dm_port_read, .port_write = dm_port_write, .rom = dm_rom,
    .gpu_event = gpu_event,
};
/* Round 8: the platform's user memory (linuxdrm.h user_pin/user_unpin/
 * user_plain, mm/gup.c pin_user_pages_fast): a process's pages are the
 * region model_user_memory reserved at the top of the model's RAM (the
 * GPU reaches them, as it reaches any RAM page through the GTT). */
static uint8_t *model_user_memory(uint32_t pages)
{
    CHECK(pages && pages < RAM_PAGES / 2 && !M.user_pages);
    M.user_first = RAM_PAGES - pages;
    M.user_pages = pages;
    memset(M.run_used + M.user_first, 1, pages);          /* never a run of the page service */
    return M.window + (size_t)M.user_first * 4096u;
}
static bool model_user_range(linuxdrm_u64 address, linuxdrm_u64 bytes)
{
    uintptr_t lo = (uintptr_t)(M.window + (size_t)M.user_first * 4096u), hi = lo + (size_t)M.user_pages * 4096u;
    return M.user_pages && address >= lo && bytes <= hi - lo && address - lo <= hi - lo - bytes;
}
static int user_pin(void *ctx, uint32_t pid, linuxdrm_u64 address, uint32_t pages, int write, uint32_t *bus,
                    void **virt, void **token)
{
    (void)ctx; (void)pid; (void)write;
    if ((address & 4095u) || !model_user_range(address, (linuxdrm_u64)pages * 4096u)) return -EFAULT;
    uint8_t *a = (uint8_t *)(uintptr_t)address;
    for (uint32_t i = 0; i < pages; i++) {
        bus[i] = WINDOW_BUS + (uint32_t)(a - M.window) + i * 4096u;
        virt[i] = a + (size_t)i * 4096u;
    }
    M.user_pins++;
    M.user_pinned += pages;
    CHECK(pages < 0x1000u);
    *token = (void *)(uintptr_t)(0x1000u | pages);        /* nonzero, carries the page count for the unpin */
    return 0;
}
static void user_unpin(void *ctx, void *token)
{
    (void)ctx;
    M.user_unpins++;
    M.user_pinned -= (uint32_t)((uintptr_t)token & 0xfffu);
}
static int user_plain(void *ctx, uint32_t pid, linuxdrm_u64 address, linuxdrm_u64 bytes)
{
    (void)ctx; (void)pid;
    return model_user_range(address, bytes);
}
/* Round 9: x86 pat_enabled() and set_pages_array_wc/uc/wb (the layer's
 * pat_enabled and set_caching): PAT present unless a scenario clears it;
 * the linear map's type per page, as the kernel's vmm_direct_caching. */
static int model_pat_enabled(void *ctx) { (void)ctx; return !M.no_pat; }
static int model_set_caching(void *ctx, void *virt, uint32_t bus, uint32_t pages, int caching)
{
    (void)ctx; (void)virt;
    if (bus < WINDOW_BUS || (bus & 4095u) || (bus - WINDOW_BUS) / 4096u + pages > RAM_PAGES + OWNER_PAGES) {
        M.error = "set_caching of a foreign page"; return -EINVAL;
    }
    if (caching == 1 && M.no_pat) return 1;                /* LINUXDRM_CACHING_KEPT_WB (N7) */
    for (uint32_t i = 0; i < pages; i++) M.caching[(bus - WINDOW_BUS) / 4096u + i] = (uint8_t)caching;
    M.caching_calls++;
    return 0;
}
/* Round 8: unmap_mapping_range of the module (i915_vma_revoke_mmap, the
 * fence steals and evictions of the GTT mmap path; TTM's moves elsewhere):
 * counted, and handed to the harness's client mappings when it has them
 * (i915_aperture_host.h: the adapter's linuxdrm_ciuki_revoke). */
static unsigned model_revokes;
static uint64_t model_revoked_bytes;
static void (*model_revoke_hook)(const void *space, uint64_t offset, uint64_t bytes);
static void model_unmap(void *ctx, const void *space, linuxdrm_u64 offset, linuxdrm_u64 bytes)
{
    (void)ctx;
    model_revokes++;
    model_revoked_bytes += bytes;
    if (model_revoke_hook) model_revoke_hook(space, offset, bytes);
}
/* The layer's platform (linuxdrm_init once per process, before the first
 * port: tests/host/i915_port_test.c main). */
static const struct linuxdrm_platform PLATFORM = {
    .ctx = NULL, .alloc = xalloc, .free = xfree, .now_ns = ldrm_now, .delay_us = delay_us, .step = relax, .log = xlog,
    .dma_alloc_run = run_alloc, .dma_free_run = run_free, .ram_bytes = ram_bytes, .irq_save = irq_save,
    .irq_restore = irq_restore, .unmap = model_unmap,
    .user_pin = user_pin, .user_unpin = user_unpin, .user_plain = user_plain,
    .set_caching = model_set_caching, .pat_enabled = model_pat_enabled,
};
static void model_platform_init(void)
{
    static bool done;
    if (done) return;
    CHECK(!linuxdrm_init(&PLATFORM));
    done = true;
}

static void model_reset(uint16_t device, uint16_t bridge, bool gen3)
{
    uint8_t *w = M.window, *scan = M.scan;
    uint64_t clock = M.clock;                            /* time never runs backwards */
    memset(&M, 0, sizeof(M));
    dm_reset();
    M.window = w; M.scan = scan; M.clock = clock; memset(M.window, 0xa5, (size_t)(RAM_PAGES + OWNER_PAGES) * 4096u);
    M.regs[0x2090 / 4] = 0x01ffffc0u;                    /* INSTDONE: idle */
    M.device = device; M.bridge = bridge; M.gen3 = gen3;
    M.win_first = WINDOW_FIRST; M.win_pages = WINDOW_PAGES;
    M.regs[R_PGETBL / 4] = 0x1ff00001u;                  /* firmware-enabled GTT */
    M.gmch_ctrl = 0x0034u;                               /* I830_GMCH_ENABLED, as the 2D owner requires at its start */
    M.regs[R_HWS_PGA / 4] = OWNER_HWS;
    M.regs[R_HWSTAM / 4] = OWNER_HWSTAM;
    for (unsigned i = 0; i < SCAN_PAGES; i++) M.gtt[i] = SCAN_BUS + i * 4096u + 1u;   /* the firmware's scanout */
}
static struct i915_port_config config(uint16_t device, uint16_t bridge, bool gen3)
{
    return (struct i915_port_config){
        .pci_device = device, .bridge_device = bridge, .revision = 2,
        .mmio_bus = MMIO_BUS, .aperture_bus = GMADR_BUS, .aperture_bytes = APERTURE, .gtt_bus = gen3 ? GTT_BUS : 0,
        .gtt_first = WINDOW_FIRST, .gtt_count = WINDOW_PAGES, .ram_pages = WINDOW_PAGES,
        .hws_pga = OWNER_HWS, .hwstam = OWNER_HWSTAM, .ifp_bus = gen3 ? IFP_BUS : 0,
    };
}
/* gen3 GTT reads/writes go through the GTTADR map; the model keeps one
 * table for both generations. */

/* The 2D owner's services (intel2d/engine.c intel_io) on the same model. */
static struct intel_io owner_io;
static uint32_t o_read(void *c, uint32_t reg) { return mmio_read(c, reg, 4); }
static void o_write(void *c, uint32_t reg, uint32_t v) { mmio_write(c, reg, v, 4); }
static uint32_t o_pte(void *c, unsigned i) { return pte_read(c, i); }
static void o_set_pte(void *c, unsigned i, uint32_t v) { pte_write(c, i, v); }
static uint64_t o_now(void *c) { return M.clock / 1000u; }        /* microseconds */
static int o_publish(void *c, const void *p, unsigned bytes, struct intel_wait *w)
{ M.wbinvd++; return intel_hic_flush(&owner_io, w, NULL, NULL); }
static uint32_t o_status(void *c, volatile uint32_t *p) { return *p; }
static void o_relax(void *c) { relax(c); }
static bool o_valid(void *c) { return !M.lost; }

static void check_handback(void)
{
    /* K2's unload scanner must not retain the port's initialized devices,
     * backlights or deferred callbacks after a clean removal. */
    CHECK(!linuxdrm_layer_references(0, UINT32_MAX));
    for (unsigned i = 0; i < WINDOW_PAGES; i++) CHECK(M.gtt[WINDOW_FIRST + i] == 0);
    for (unsigned i = 0; i < SCAN_PAGES; i++) CHECK(M.gtt[i] == SCAN_BUS + i * 4096u + 1u);
    CHECK(!(M.regs[R_CTL / 4] & 1u));
    CHECK(!(M.regs[R_HEAD / 4] & 0x1ffffcu) && !M.regs[R_TAIL / 4]);
    CHECK(M.regs[R_HWS_PGA / 4] == OWNER_HWS);
    CHECK((M.regs[R_HWSTAM / 4] & 0xffff) == OWNER_HWSTAM);
    CHECK(!M.gtt_outside);
    CHECK(!M.alias_live);                               /* round 10: every owner view given back */
    if (M.outside_lease) fprintf(stderr, "register accesses outside the lease: %u, last %08x\n", M.outside_lease, M.outside_last);
    CHECK(!M.outside_lease);                            /* round 5: the production register lease sufficed */
    CHECK(!M.runs_live && !M.run_pages);                /* every run given back */
    if (M.allocs != M.frees || M.leftover_logs) {
        struct linuxdrm_stats ls;
        linuxdrm_get_stats(NULL, &ls);
        fprintf(stderr, "allocs %u frees %u leftover_logs %u layer live %llu bytes %llu last %s\n", M.allocs, M.frees,
                M.leftover_logs, (unsigned long long)ls.allocations_live, (unsigned long long)ls.bytes_live, M.lastlog);
    }
    CHECK(M.allocs == M.frees && !M.leftover_logs);
    if (M.warns) { fprintf(stderr, "upstream WARN during the run: %s\n", M.lastlog); exit(1); }
}

#endif
