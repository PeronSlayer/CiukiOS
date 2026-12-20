/* SPDX-License-Identifier: MIT
 * fx-nv30 rounds 1-4: the Linux v6.1.100 nouveau module of the NV30/NV40
 * port (src/kernel/drivers/video/nv2d/nouveau61) on the host, built -m32 by
 * tests/host/test_nv30_port.py (32-bit user addresses and the kernel's
 * ILP32 layout, as gpuplat's personality tier), driven on the NV40 and NV34
 * chips of tests/host/nv40_gpu_model.h.
 *
 * Round 4: the whole module — nvkm, nvif and the nouveau DRM units
 * (nouveau_drm.c, nouveau_abi16.c, nouveau_gem.c, nouveau_bo.c,
 * nouveau_chan.c, nouveau_dma.c, the fences, TTM glue, ...), every unit
 * unmodified — is bound to the shared Linux DRM layer
 * (src/kernel/drivers/video/linuxdrm) with nv61_bind, which runs nouveau's
 * own module init and PCI probe (nouveau_drm_init, nouveau_drm_probe,
 * nouveau_drm_device_init). The test is the layer's platform (pages from a
 * memfd arena with bus addresses, the polled interrupt mode, the clock),
 * the display owner (the model's registers, VRAM aperture and ROM, the 3D
 * heap) and the client process: it opens a DRM file and speaks the nouveau
 * DRM 1.3.1 ABI (libdrm 2.4.110 include/drm/nouveau_drm.h) through
 * linuxdrm_ioctl exactly as the CiukiOS transport delivers it (the kernel's
 * copy of the argument, user pointers through copy_from_user). Buffer
 * objects are mapped through the upstream mmap/fault path
 * (tests/host/nv30_port_linux.c: the stand-in for the layer's
 * unpublished client-mapping service).
 *
 * Expected values are computed from the cited upstream lines, not read back
 * from nouveau's own structures. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "nv61.h"
#include "linuxdrm.h"
#include "nv30_port_linux.h"
#include "nv30_libdrm_client.h"
#include "nv30_ddx_client.h"
extern int nouveau_ddx_model_run(struct nv61 *, uint16_t, void (*)(void *), void *, uint32_t (*)(void *,uint32_t)) __attribute__((weak));
extern int nouveau_ddx_model_power(struct nv61 *, uint16_t, int (*)(void *, struct nv61 *, unsigned, int), void *,
                                   uint32_t (*)(void *, uint32_t), void *) __attribute__((weak));
#include "nv40_gpu_model.h"
#include "nouveau_drm.h"    /* libdrm 2.4.110: the abi16 records (and drm.h) */

#ifndef NV30_DDX_LP64_MODEL
_Static_assert(sizeof(void *) == 4, "the module test runs with 32-bit user addresses (-m32)");
#endif

static int failures;
extern int nv61_test_encoders(void *);
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define DRM_CMD(nr, type, dir) ((uint32_t)_IOC((dir), DRM_IOCTL_BASE, DRM_COMMAND_BASE + (nr), sizeof(type)))
#define RW (_IOC_READ | _IOC_WRITE)
#define IOC_GETPARAM DRM_CMD(DRM_NOUVEAU_GETPARAM, struct drm_nouveau_getparam, RW)
#define IOC_CHANNEL_ALLOC DRM_CMD(DRM_NOUVEAU_CHANNEL_ALLOC, struct drm_nouveau_channel_alloc, RW)
#define IOC_CHANNEL_FREE DRM_CMD(DRM_NOUVEAU_CHANNEL_FREE, struct drm_nouveau_channel_free, _IOC_WRITE)
#define IOC_GROBJ_ALLOC DRM_CMD(DRM_NOUVEAU_GROBJ_ALLOC, struct drm_nouveau_grobj_alloc, _IOC_WRITE)
#define IOC_NOTIFIEROBJ_ALLOC DRM_CMD(DRM_NOUVEAU_NOTIFIEROBJ_ALLOC, struct drm_nouveau_notifierobj_alloc, RW)
#define IOC_GPUOBJ_FREE DRM_CMD(DRM_NOUVEAU_GPUOBJ_FREE, struct drm_nouveau_gpuobj_free, _IOC_WRITE)
#define IOC_GEM_NEW DRM_CMD(DRM_NOUVEAU_GEM_NEW, struct drm_nouveau_gem_new, RW)
#define IOC_GEM_PUSHBUF DRM_CMD(DRM_NOUVEAU_GEM_PUSHBUF, struct drm_nouveau_gem_pushbuf, RW)
#define IOC_GEM_CPU_PREP DRM_CMD(DRM_NOUVEAU_GEM_CPU_PREP, struct drm_nouveau_gem_cpu_prep, _IOC_WRITE)
#define IOC_GEM_INFO DRM_CMD(DRM_NOUVEAU_GEM_INFO, struct drm_nouveau_gem_info, RW)

/* ---- memory: the platform's page arena and the board's VRAM ---------------
 * One memfd each, so a client mapping of any frame (a system page or a VRAM
 * aperture page) is a shared mapping of the same bytes the model reads. */
#define ARENA_PAGES 12288u                 /* 48 MiB of DMA pages */
#define BUS_BASE 0x10000000u
#define VRAM (64u << 20)
#define BAR0_BUS 0xd0000000u
#define BAR1_BUS 0xc0000000u
#define BAR2_BUS 0xd1000000u
#define HEAP_FIRST (8u << 20)              /* the owner's scanout/2D below, D3 */
#define HEAP_BYTES (32u << 20)
static int ramfd = -1, vramfd = -1;
static unsigned char *arena, *vram;
static unsigned char used[ARENA_PAGES];
static unsigned runs_live, vmaps_live;

static void memory_init(void)
{
    ramfd = memfd_create("nv30-ram", 0);
    vramfd = memfd_create("nv30-vram", 0);
    if (ramfd < 0 || vramfd < 0 || ftruncate(ramfd, (off_t)ARENA_PAGES * 4096) || ftruncate(vramfd, VRAM)) {
        printf("FAIL: memfd\n");
        exit(1);
    }
    arena = mmap(NULL, (size_t)ARENA_PAGES * 4096, PROT_READ | PROT_WRITE, MAP_SHARED, ramfd, 0);
    vram = mmap(NULL, VRAM, PROT_READ | PROT_WRITE, MAP_SHARED, vramfd, 0);
    if (arena == MAP_FAILED || vram == MAP_FAILED) {
        printf("FAIL: arena\n");
        exit(1);
    }
}

/* ---- the board ---------------------------------------------------------- */
struct host {
    struct nv40gm g;
    int live, verbose;
    uint32_t config_reads;
    uint16_t config_command;
    uint16_t pci_device;
    int pcie;                  /* round 6: a PCI Express capability instead of the AGP one */
    const uint8_t *pci_rom, *platform_rom;
    size_t rom_bytes;
    unsigned rom_calls;
    /* fx-nvops round A6: a PCI Power Management capability (PCI Bus Power
     * Management Interface 1.2: capability id 01, PMC version 2, PMCSR at
     * +4) chained after the AGP/PCIe one, as on the NV3x/NV4x boards and
     * the C51/C61 IGPs. In D3hot the function decodes no memory: a BAR
     * access is a model error. D3hot -> D0 is the internal reset
     * (No_Soft_Reset clear): the command register returns to 0 and, with
     * pm_loss, the context is lost as after Stand by (VRAM, instance
     * memory, the engines' registers). pm_stuck: the function never leaves
     * D3hot (a failed resume). */
    int pm_cap, pm_loss, pm_stuck;
    int32_t temperature;
    uint16_t pmcsr;
    unsigned pm_d3_entries, pm_d0_entries, d3_accesses;
};
static struct host H;
static struct linuxdrm_device *DEV;
static struct nv61 *NV;

/* GART pages the model reaches by bus address: only live pages of the arena. */
static uint8_t *bus_ptr(void *ctx, uint64_t bus, uint32_t bytes)
{
    (void)ctx;
    if (bus < BUS_BASE || bus + bytes > BUS_BASE + (uint64_t)ARENA_PAGES * 4096)
        return NULL;
    for (uint64_t p = (bus - BUS_BASE) / 4096; p <= (bus + bytes - 1 - BUS_BASE) / 4096; p++)
        if (!used[p])
            return NULL;
    return arena + (bus - BUS_BASE);
}

/* Round 10 (design 22.2): BAR1's size; a board with more VRAM than BAR1
 * (the 512 MiB GeForce 7 behind a 256 MiB BAR1, scaled: 64 MiB behind 32)
 * reaches only [0, bar1_bytes) through the CPU. */
static uint32_t bar1_bytes = VRAM;
/* Round A6: no memory decode in D3hot (PCI PM 1.2, the D3hot state). */
static int in_d3(struct host *h, int bar, uint32_t off)
{
    if ((h->pmcsr & 3) != 3) return 0;
    if (!h->d3_accesses++) nv40gm_fail(&h->g, "BAR access in D3hot", (uint32_t)bar, off);
    return 1;
}
static uint32_t h_read(void *c, int bar, uint32_t off)
{
    struct host *h = c;
    uint32_t v = 0;
    if (in_d3(h, bar, off)) return ~0u;
    if (bar == 0) return nv40gm_read(&h->g, off);
    if (bar == 1 && off <= bar1_bytes - 4) { memcpy(&v, h->g.vram + off, 4); return v; }
    if (bar == 2) return nv40gm_ri32(&h->g, off);
    nv40gm_fail(&h->g, "read on an unexpected BAR", (uint32_t)bar, off);
    return 0;
}
static void h_write(void *c, int bar, uint32_t off, uint32_t v)
{
    struct host *h = c;
    if (in_d3(h, bar, off)) return;
    if (bar == 0) { nv40gm_write(&h->g, off, v); return; }
    if (bar == 1 && off <= bar1_bytes - 4) { memcpy(h->g.vram + off, &v, 4); return; }
    if (bar == 2) { nv40gm_wi32(&h->g, off, v); return; }
    nv40gm_fail(&h->g, "write on an unexpected BAR", (uint32_t)bar, off);
}
static uint16_t h_read16(void *c, int bar, uint32_t off) { return (uint16_t)(h_read(c, bar, off & ~3u) >> ((off & 2) * 8)); }
static uint8_t h_read8(void *c, int bar, uint32_t off)
{
    struct host *h = c;
    uint8_t v;
    if (in_d3(h, bar, off)) return 0xff;
    if (bar == 0 && nv40gm_read8(&h->g, off, &v))
        return v;
    return (uint8_t)(h_read(c, bar, off & ~3u) >> ((off & 3) * 8));
}
static void h_write16(void *c, int bar, uint32_t off, uint16_t v)
{
    uint32_t w = h_read(c, bar, off & ~3u), s = (off & 2) * 8;
    h_write(c, bar, off & ~3u, (w & ~(0xffffu << s)) | (uint32_t)v << s);
}
static void h_write8(void *c, int bar, uint32_t off, uint8_t v)
{
    struct host *h = c;
    if (in_d3(h, bar, off)) return;
    if (bar == 0 && nv40gm_write8(&h->g, off, v))
        return;
    uint32_t w = h_read(c, bar, off & ~3u), s = (off & 3) * 8;
    h_write(c, bar, off & ~3u, (w & ~(0xffu << s)) | (uint32_t)v << s);
}
/* PCI configuration: status bit 4 (capability list), capability pointer
 * 0x44, an AGP capability (id 2) the board advertises; no AGP bridge is
 * offered by the platform, so nvkm's agp.c finds none and the GART is the
 * NV04 MMU's PCI page table (mmu/nv04.c on NV34 and NV40). */
static int h_config_read(void *c, int where, uint32_t *val, int bytes)
{
    struct host *h = c;
    uint32_t dw = 0;
    h->config_reads++;
    switch (where & ~3) {
    case 0x00: dw = (uint32_t)h->pci_device << 16 | 0x10de; break;
    case 0x04: dw = 0x02b00000u | h->config_command; break;
    case 0x08: dw = 0x030000a1; break;
    case 0x34: dw = 0x00000044; break;
    /* AGP 3.0 (PCI 3.0 H: id 02, revision 3.0) or, round 6, PCI Express
     * (id 10, version 1, endpoint): nvkm_device_pci_new types the device
     * by them (engine/device/pci.c:1669-1671), and nv41_mmu_new/
     * nv44_mmu_new fall back to the NV04 MMU on an AGP device
     * (mmu/nv41.c:53-55, mmu/nv44.c:68-70). */
    case 0x44: dw = (h->pcie ? 0x00010010 : 0x00300002) | (h->pm_cap ? 0x6000u : 0); break;
    /* Round A6: PM capability at 0x60 (PMC: version 2, no D1/D2, no PME),
     * PMCSR at 0x64. */
    case 0x60: dw = h->pm_cap ? 0x00020001u : 0; break;
    case 0x64: dw = h->pm_cap ? h->pmcsr : 0; break;
    default: dw = 0; break;
    }
    *val = bytes == 4 ? dw : bytes == 2 ? (dw >> ((where & 2) * 8)) & 0xffff : (dw >> ((where & 3) * 8)) & 0xff;
    return 0;
}
static void power_loss(void);
static int h_config_write(void *c, int where, uint32_t val, int bytes)
{
    struct host *h = c;
    if (h->pm_cap && where == 0x64 && bytes == 2) {
        unsigned from = h->pmcsr & 3, to = val & 3;
        if (to == 1 || to == 2) return -EINVAL;          /* no D1/D2 in PMC */
        if (h->pm_stuck && to == 0) return 0;            /* the function stays in D3hot */
        h->pmcsr = (uint16_t)to;                         /* PME bits: none (no PME support) */
        if (from == 0 && to == 3) {
            h->pm_d3_entries++;
            if (h->config_command & 4)
                nv40gm_fail(&h->g, "D3hot entered with bus mastering on", h->config_command, 0);
        } else if (from == 3 && to == 0) {
            h->pm_d0_entries++;
            h->config_command = 0;                       /* the internal reset */
            if (h->pm_loss) power_loss();
        }
        return 0;
    }
    if (where != 4 || bytes != 2) return -EINVAL;
    h->config_command = (uint16_t)val;
    return 0;
}
static int h_bus_master(void *c, int on)
{
    struct host *h = c;
    h->config_command = on ? h->config_command | 4u : h->config_command & ~4u;
    return 0;
}
static const void *h_rom(void *c, int platform, size_t *bytes)
{
    struct host *h = c;
    const uint8_t *rom = platform ? h->platform_rom : h->pci_rom;
    h->rom_calls++;
    *bytes = rom ? h->rom_bytes : 0;
    return rom;
}

/* ---- the layer's platform ------------------------------------------------- */
static uint64_t clock_ns = 1000000000ull;
static long mallocs;
static char logbuf[1 << 16];
static size_t log_bytes;
static unsigned log_errors;

static void clock_sync(uint64_t add)
{
    if (H.live && H.g.now_ns > clock_ns)
        clock_ns = H.g.now_ns;
    clock_ns += add;
    if (H.live)
        H.g.now_ns = clock_ns;
}
/* Live allocations with a sequence number: NV30_LEAKS=1 has ASan describe
 * (allocation stack) every one made after a mark and still live. */
#define TRACKED 65536
static struct { void *p; unsigned long seq; } live[TRACKED];
static unsigned long alloc_seq;
static unsigned encoder_fail_after;
static bool encoder_injected;
static void encoder_inject(unsigned point)
{ encoder_fail_after=point; if (point) encoder_injected=false; }
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
void __asan_describe_address(void *);
#define DESCRIBE(p) __asan_describe_address(p)
#endif
#endif
#ifndef DESCRIBE
#define DESCRIBE(p) printf("  live allocation %p\n", (p))
#endif
static void *p_alloc(void *c, size_t n)
{
    (void)c;
    if (encoder_fail_after && !--encoder_fail_after) {encoder_injected=true;return NULL;}
    void *p = malloc(n);
    if (!p)
        return NULL;
    mallocs++;
    for (unsigned i = 0; i < TRACKED; i++)
        if (!live[i].p) { live[i].p = p; live[i].seq = ++alloc_seq; break; }
    return p;
}
static void p_free(void *c, void *p)
{
    (void)c;
    if (!p)
        return;
    mallocs--;
    for (unsigned i = 0; i < TRACKED; i++)
        if (live[i].p == p) { live[i].p = NULL; break; }
    free(p);
}
static void describe_since(unsigned long mark)
{
    if (!getenv("NV30_LEAKS"))
        return;
    for (unsigned i = 0; i < TRACKED; i++)
        if (live[i].p && live[i].seq > mark)
            DESCRIBE(live[i].p);
}
static linuxdrm_u64 p_now(void *c) { (void)c; clock_sync(1000); return clock_ns; }
static void p_delay(void *c, unsigned us) { (void)c; clock_sync((uint64_t)us * 1000); }
static void p_step(void *c) { (void)c; clock_sync(50000); }
static void p_log(void *c, const char *line)
{
    (void)c;
    size_t n = strlen(line);
    if (strstr(line, "BUG") || strstr(line, "WARN") || strstr(line, "error") || strstr(line, "fail"))
        log_errors++;
    if (H.verbose || strstr(line, "BUG") || strstr(line, "WARN"))
        printf("    log: %s\n", line);
    if (log_bytes + n + 2 < sizeof(logbuf)) {
        memcpy(logbuf + log_bytes, line, n);
        log_bytes += n;
        logbuf[log_bytes++] = '\n';
        logbuf[log_bytes] = 0;
    }
}
static void *p_dma_alloc_run(void *c, uint32_t pages, uint32_t limit, uint32_t *bus)
{
    (void)c;
    uint32_t top = limit >= BUS_BASE + ARENA_PAGES * 4096u - 1 ? ARENA_PAGES : (limit < BUS_BASE ? 0 : (limit - BUS_BASE + 1) / 4096);
    if (!pages || top < pages)
        return NULL;
    for (uint32_t i = 0; i + pages <= top; i++) {
        uint32_t j;
        for (j = 0; j < pages && !used[i + j]; j++)
            ;
        if (j < pages) {
            i += j;
            continue;
        }
        memset(used + i, 1, pages);
        memset(arena + (size_t)i * 4096, 0, (size_t)pages * 4096);
        *bus = BUS_BASE + i * 4096u;
        runs_live++;
        return arena + (size_t)i * 4096;
    }
    return NULL;
}
static void p_dma_free_run(void *c, void *virt, uint32_t bus, uint32_t pages)
{
    (void)c;
    uint32_t i = (uint32_t)(((unsigned char *)virt - arena) / 4096);
    CHECK(bus == BUS_BASE + i * 4096u && i + pages <= ARENA_PAGES, "dma_free_run of a foreign run");
    for (uint32_t j = 0; j < pages; j++) {
        CHECK(used[i + j], "dma_free_run of a free page");
        used[i + j] = 0;
    }
    runs_live--;
}
static void *p_dma_alloc(void *c, uint32_t *bus) { return p_dma_alloc_run(c, 1, 0xffffffffu, bus); }
static void p_dma_free(void *c, void *p, uint32_t bus) { p_dma_free_run(c, p, bus, 1); }
static void *p_vmap(void *c, void *const *pages, const uint32_t *bus, uint32_t count, int caching)
{
    (void)c; (void)caching;
    unsigned char *va = mmap(NULL, (size_t)count * 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (va == MAP_FAILED)
        return NULL;
    for (uint32_t i = 0; i < count; i++) {
        CHECK((unsigned char *)pages[i] == arena + (bus[i] - BUS_BASE), "vmap of a page outside the arena");
        if (mmap(va + (size_t)i * 4096, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, ramfd,
                 (off_t)(bus[i] - BUS_BASE)) == MAP_FAILED)
            return NULL;
    }
    vmaps_live++;
    return va;
}
static void p_vunmap(void *c, void *map, uint32_t count) { (void)c; munmap(map, (size_t)count * 4096); vmaps_live--; }
static int p_set_caching(void *c, void *v, uint32_t bus, uint32_t pages, int mode) { (void)c; (void)v; (void)bus; (void)pages; (void)mode; return 0; }
static linuxdrm_u64 p_ram(void *c) { (void)c; return 256ull << 20; }

/* Client mappings the test made (round 7: through the layer's MAP,
 * map_offset below): the layer revokes them through `unmap`
 * (drm_vma_node_unmap, TTM moves). */
#define MAPPINGS 64
static struct mapping {
    unsigned char *va;
    uint64_t offset, bytes;
    int revoked;
    struct linuxdrm_file *file;
    struct linuxdrm_mapping *m;        /* the layer's vma (holds the object and the file) */
} maps[MAPPINGS];
/* Round 7: what the layer's MAP returned (the D2 amendment). */
static unsigned vram_frames, vram_frames_wc, ram_frames;
static unsigned revocations;
static void p_unmap(void *c, const void *space, linuxdrm_u64 offset, linuxdrm_u64 bytes)
{
    (void)c; (void)space;
    for (int i = 0; i < MAPPINGS; i++)
        if (maps[i].va && !maps[i].revoked && offset < maps[i].offset + maps[i].bytes && maps[i].offset < offset + bytes) {
            mprotect(maps[i].va, maps[i].bytes, PROT_NONE);
            maps[i].revoked = 1;
            revocations++;
        }
}

static const struct linuxdrm_platform platform = {
    .alloc = p_alloc, .free = p_free, .now_ns = p_now, .delay_us = p_delay, .step = p_step, .log = p_log,
    .dma_alloc = p_dma_alloc, .dma_free = p_dma_free, .unmap = p_unmap,
    .dma_alloc_run = p_dma_alloc_run, .dma_free_run = p_dma_free_run, .vmap = p_vmap, .vunmap = p_vunmap,
    .set_caching = p_set_caching, .ram_bytes = p_ram,
};

/* ---- the client process ----------------------------------------------------- */
/* Round 7: the layer names user addresses as linuxdrm_u64 (fx-svga round 4,
 * lead decision N-S1); this -m32 process keeps them below 4 GiB. */
static int u_read(void *ctx, void *dst, linuxdrm_u64 a, uint32_t n)
{
    (void)ctx;
    if (a < 0x10000u || a + n > 0x100000000ull) return -EFAULT;
    memcpy(dst, (const void *)(uintptr_t)a, n);
    return 0;
}
static int u_write(void *ctx, linuxdrm_u64 a, const void *src, uint32_t n)
{
    (void)ctx;
    if (a < 0x10000u || a + n > 0x100000000ull) return -EFAULT;
    memcpy((void *)(uintptr_t)a, src, n);
    return 0;
}
static const struct linuxdrm_user user = { NULL, u_read, u_write };

/* One ioctl as the transport runs it: the argument copied once into kernel
 * memory, the reply bytes drm_ioctl wrote copied back. */
static int kioctl(struct linuxdrm_file *f, uint32_t cmd, void *arg)
{
    uint32_t n = (cmd >> 16) & 0x3fffu;
    unsigned char k[512];
    if (n > sizeof(k))
        return -EINVAL;
    if (n)
        memcpy(k, arg, n);
    int r = linuxdrm_ioctl(f, cmd, n ? k : NULL, n, n ? (uintptr_t)arg : 0, &user);
    uint32_t out = linuxdrm_ioctl_out(DEV, cmd, n);
    if (out)
        memcpy(arg, k, out);
    return r;
}

/* Round 7: client mappings through the layer's own MAP (fx-gpuplat round 4,
 * linuxdrm/map.c), as the adapter's CIUKI_DRM_IOCTL_MAP runs it: linuxdrm_map
 * is mmap(2) of the DRM file (nouveau_driver_fops.mmap = drm_gem_mmap,
 * nouveau_drm.c:1233), linuxdrm_map_pages faults every page through
 * nouveau's handler (nouveau_ttm_fault -> ttm_bo_vm_fault_reserved). Under
 * the D2 amendment a VRAM object's frames are BAR1 frames of the owner's
 * client window, write-combined (nouveau_ttm_io_mem_reserve). The frames
 * are mapped into this process from the memfds, as the kernel's
 * map_client maps them into a CiukiOS process (linuxdrm/kernel.c
 * k_map_client): arena pages through ramfd, BAR1 through vramfd. The
 * round-4/5 stand-in (nv30_port_linux.c nv30t_map_op/nv30t_mmap_op) is gone. */
static struct linuxdrm_map_page map_out[NV30T_MAP_PAGES];
static void *map_offset(struct linuxdrm_file *f, uint64_t offset, uint64_t bytes)
{
    struct linuxdrm_mapping *m = NULL;
    int slot = -1;
    for (int i = 0; i < MAPPINGS; i++)
        if (!maps[i].va) { slot = i; break; }
    if (slot < 0 || !bytes || bytes > (uint64_t)NV30T_MAP_PAGES * 4096 || linuxdrm_map(f, offset, bytes, 1, &m, NULL))
        return NULL;
    uint32_t pages = linuxdrm_map_size(m);
    if (linuxdrm_map_pages(m, 0, pages, map_out)) {
        linuxdrm_unmap(m);
        return NULL;
    }
    unsigned char *va = mmap(NULL, (size_t)pages * 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (va == MAP_FAILED) {
        linuxdrm_unmap(m);
        return NULL;
    }
    for (uint32_t i = 0; i < pages; i++) {
        uint64_t bus = map_out[i].frame;
        int fd = -1;
        off_t off = 0;
        if (map_out[i].ram && bus >= BUS_BASE && bus < BUS_BASE + (uint64_t)ARENA_PAGES * 4096) {
            fd = ramfd; off = (off_t)(bus - BUS_BASE);
            ram_frames++;
        } else if (!map_out[i].ram && bus >= BAR1_BUS && bus < BAR1_BUS + (uint64_t)bar1_bytes) {
            fd = vramfd; off = (off_t)(bus - BAR1_BUS);
            vram_frames++;
            vram_frames_wc += map_out[i].caching == LINUXDRM_CACHING_WC;
        }
        if (fd < 0 || mmap(va + (size_t)i * 4096, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, off) == MAP_FAILED) {
            munmap(va, (size_t)pages * 4096);
            linuxdrm_unmap(m);
            return NULL;
        }
    }
    maps[slot] = (struct mapping){va, offset, (uint64_t)pages * 4096, 0, f, m};
    return va;
}

/* A GEM object's mapping by handle: its mmap offset (GEM_INFO map_handle,
 * nouveau_gem.c nouveau_gem_info), then MAP. */
static void *map_bo(struct linuxdrm_file *f, uint32_t handle, uint32_t bytes)
{
    struct drm_nouveau_gem_info info = { .handle = handle };
    if (kioctl(f, IOC_GEM_INFO, &info))
        return NULL;
    return map_offset(f, info.map_handle, bytes);
}

static void unmap_slot(int i)
{
    munmap(maps[i].va, maps[i].bytes);
    if (maps[i].m)
        linuxdrm_unmap(maps[i].m);   /* the vma's close: the object reference of the mapping */
    maps[i] = (struct mapping){0};
}

static int unmap_address(void *va, uint64_t bytes)
{
    for (int i = 0; i < MAPPINGS; i++)
        if (maps[i].va && maps[i].va == va) {
            if ((bytes + 4095) / 4096 * 4096 != maps[i].bytes)
                return -EINVAL;
            unmap_slot(i);
            return 0;
        }
    return -EINVAL;
}

/* A file's mappings end before its close (linuxdrm_close refuses a file
 * with live mappings: each vma holds it, as in Linux). */
static unsigned unmap_file(struct linuxdrm_file *f)
{
    unsigned n = 0;
    for (int i = 0; i < MAPPINGS; i++)
        if (maps[i].va && maps[i].file == f) {
            unmap_slot(i);
            n++;
        }
    return n;
}

static void unmap_all(void)
{
    for (int i = 0; i < MAPPINGS; i++)
        if (maps[i].va)
            unmap_slot(i);
}

/* ---- VBIOS (round 2) -------------------------------------------------------
 * A VBIOS image in the layout the nvkm parsers read: PCI expansion ROM
 * header 0x55aa (bios/image.c), PCIR structure (bios/pcir.c), a BIT table
 * with one 'i' entry holding the version bytes (bios/bit.c, bios/base.c),
 * byte sum zero (bios/shadow.c).
 * Round 9 (the display units linked): what every BIT VBIOS of these boards
 * carries and nouveau_bios.c requires (nouveau_bios_init fails without it):
 * an 'I' (init) entry of 14 bytes (parse_bit_structure: 'i' and 'I' are
 * mandatory, parse_bit_init_tbl_entry: length >= 14; the POSTed board runs no
 * script, so its pointers are 0), and a DCB 3.0 at the pointer of image
 * offset 0x36 (olddcb_table, nvkm bios/dcb.c dcb_table: version 0x30, header
 * 0x16 with the I2C table pointer at +4, the 0x4edcbdcb signature at +6,
 * the GPIO and connector table pointers at +0x0a and +0x14 absent) listing one
 * on-chip CRT (DCB_OUTPUT_ANALOG, i2c index 0, heads A and B, connector 0,
 * output resource A, 400 MHz: parse_dcb20_entry) and the end-of-list entry
 * (type 0xe), and an I2C table 3.0 (bios/i2c.c dcb_i2c_table: version,
 * header 5, one entry of 4 bytes) whose entry 0 is the NV04 bit-banged DDC
 * bus, drive CR3F and sense CR3E (type 0, DCB_I2C_NV04_BIT). */
#define VBIOS_BYTES 4096u
/* fx-nvops final round: `temperature` >= 0 adds a BIT 'P' (version 1) whose
 * thermal table (+12, bios/therm.c therm_table) calibrates the core sensor
 * (nvbios_therm_sensor_parse: 0x01 sensor section with offset_constant 8,
 * 0x10/0x11 offset 1/1, 0x12/0x13 slope 1/1), so nv40_temp_get reads
 * 0x15b4 + 1 + 8 - 8 (therm/nv40.c:73-104); every other BIT 'P' pointer
 * stays 0 (no perf, volt, fan, cstep, timing or rammap table). */
static void vbios_build(uint8_t *rom, uint16_t device, const uint8_t version[5], int temperature)
{
    memset(rom, 0, VBIOS_BYTES);
    rom[0] = 0x55; rom[1] = 0xaa; rom[2] = VBIOS_BYTES / 512;
    rom[0x18] = 0x40; rom[0x19] = 0x00;
    uint8_t *pcir = rom + 0x40;
    memcpy(pcir, "PCIR", 4);
    pcir[4] = 0xde; pcir[5] = 0x10;
    pcir[6] = (uint8_t)device; pcir[7] = (uint8_t)(device >> 8);
    pcir[0x0a] = 0x18; pcir[0x0f] = 0x03;
    pcir[0x10] = VBIOS_BYTES / 512; pcir[0x14] = 0x00; pcir[0x15] = 0x80;
    uint8_t *bit = rom + 0x100;
    memcpy(bit, "\xff\xb8" "BIT", 5);
    bit[6] = 0x01; bit[7] = 0x0c; bit[8] = 0x06; bit[9] = 6; bit[10] = 1;
    bit[12] = 'i'; bit[13] = 0; bit[14] = 0x10; bit[15] = 0; bit[16] = 0x00; bit[17] = 0x02;
    rom[0x200] = version[3]; rom[0x201] = version[2]; rom[0x202] = version[1]; rom[0x203] = version[0];
    rom[0x204] = version[4];
    bit[10] = 2;                                              /* round 9: 'i' and 'I' */
    bit[18] = 'I'; bit[19] = 0; bit[20] = 14; bit[21] = 0; bit[22] = 0x20; bit[23] = 0x02;   /* 14 zero bytes at 0x220 */
    if (temperature >= 0) {
        bit[10] = 3;
        bit[24] = 'P'; bit[25] = 1; bit[26] = 0x20; bit[27] = 0; bit[28] = 0x40; bit[29] = 0x02;   /* 32 bytes at 0x240 */
        rom[0x240 + 12] = 0x80; rom[0x240 + 13] = 0x02;                                          /* therm at 0x280 */
        static const uint8_t therm[] = {
            0x10, 4, 3, 5,                                    /* version, header, entry size, entries */
            0x01, 0x00, 0x10,                                 /* sensor section 0: offset_constant 0x10 / 2 */
            0x10, 0x01, 0x00, 0x11, 0x01, 0x00,               /* offset_num 1, offset_den 1 */
            0x12, 0x01, 0x00, 0x13, 0x01, 0x00,               /* slope_mult 1, slope_div 1 */
        };
        memcpy(rom + 0x280, therm, sizeof(therm));
    }
    rom[0x36] = 0x00; rom[0x37] = 0x03;                       /* the DCB at 0x300 */
    static const uint8_t dcb[] = {
        0x30, 0x16, 2, 8, 0x80, 0x03, 0xcb, 0xbd, 0xdc, 0x4e,  /* version, header, entries, size, I2C 0x380, signature */
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,                    /* GPIO table (+0x0a), ..., connector table (+0x14) */
        0x00, 0x03, 0x00, 0x01, 0x28, 0x00, 0x00, 0x00,        /* CRT: 0x01000300 (OR A, heads 3, i2c 0), 400 MHz */
        0x0e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,        /* end of list */
    };
    memcpy(rom + 0x300, dcb, sizeof(dcb));
    static const uint8_t i2c[] = { 0x30, 5, 1, 4, 0, 0x3f, 0x3e, 0x00, 0x00 };   /* NV04_BIT: drive CR3F, sense CR3E */
    memcpy(rom + 0x380, i2c, sizeof(i2c));
    uint8_t sum = 0;
    for (unsigned i = 0; i < VBIOS_BYTES - 1; i++)
        sum = (uint8_t)(sum + rom[i]);
    rom[VBIOS_BYTES - 1] = (uint8_t)-sum;
}

static void *cookies;
#define COOKIE_BYTES (96u << 20)

struct chip {
    const char *name;
    uint32_t boot0;
    uint16_t pci_device;
    uint32_t chipset, card_type, family;   /* engine/device/base.c, engine/device/user.c */
    uint32_t reserved;                     /* instmem's RAMIN reservation (ram_user = VRAM - reserved) */
    uint32_t chan_class, cls3d, foreign3d;
    uint8_t bios_version[5];
    int32_t clk_core, clk_shader, clk_mem, temperature;
    int pcie;                              /* round 6: PCI Express board (else AGP) */
};

enum rom_source { ROM_PROM, ROM_PCI, ROM_PLATFORM };
static const char *const rom_source_name[] = { "PROM", "PCIROM", "PLATFORM" };

/* Round A6: the owner's proof of its retained boundary (nv61.h
 * power_ready), as nouveau61_platform.c power_ready gives it: D3hot only
 * while the owner holds the layer device (linuxdrm_device_hold_views), then
 * the device's interrupt dispatch suspended (the PM core's
 * suspend_device_irqs); D0 asked back only from nv61_resume. `refuse`
 * answers D3hot with -EBUSY (the owner's boundary not proven). */
static struct {
    unsigned d3, d0, refuse;
    int held, irq_suspended;
    uint16_t command, pmcsr;
} pmt;
static int h_power_ready(void *ctx, int state)
{
    struct host *h = ctx;
    if (state == 3) {
        pmt.d3++;
        pmt.held = DEV && linuxdrm_device_held(DEV);
        pmt.command = h->config_command;
        pmt.pmcsr = h->pmcsr;
        if (pmt.refuse || !pmt.held) return -EBUSY;
        int e = linuxdrm_irq_suspend(DEV);
        pmt.irq_suspended = linuxdrm_irq_suspended(DEV);
        return e;
    }
    pmt.d0++;
    pmt.pmcsr = h->pmcsr;
    return state ? -EINVAL : 0;
}

static struct nv61_io make_io(void)
{
    struct nv61_io io = {0};
    io.ctx = &H;
    io.read = h_read; io.write = h_write; io.read16 = h_read16; io.write16 = h_write16;
    io.read8 = h_read8; io.write8 = h_write8;
    io.config_read = h_config_read; io.config_write = h_config_write;
    io.bus_master = h_bus_master;
    io.rom = h_rom;
    io.power_ready = h_power_ready;
    return io;
}

static struct nv61_config make_config(const struct chip *c)
{
    struct nv61_config cfg = {0};
    cfg.vendor = 0x10de; cfg.device = c->pci_device; cfg.subsystem_vendor = 0x10de;
    cfg.revision = (uint8_t)c->boot0; cfg.bus = 1; cfg.devfn = 0; cfg.agp = !c->pcie; cfg.pcie = c->pcie;
    cfg.bar_bus[0] = BAR0_BUS; cfg.bar_bytes[0] = NV40GM_BAR0_BYTES;
    cfg.bar_bus[1] = BAR1_BUS; cfg.bar_bytes[1] = bar1_bytes;
    if (c->chipset >= 0x40) { cfg.bar_bus[2] = BAR2_BUS; cfg.bar_bytes[2] = NV40GM_BAR2_BYTES; }
    cfg.irq = 11;
    cfg.cookie_base = (uintptr_t)cookies;
    cfg.cookie_bytes = COOKIE_BYTES;
    cfg.dbg = "bios=debug";
    return cfg;
}

/* Round 8 (directive "Round 8"; design 20.2): BAR1 is lent whole with no
 * whole mapping, as nouveau61_platform.c owner_of lends it; the module's
 * ioremaps of it (TTM's kmap of the NV17 fence page and of every VRAM
 * object the kernel touches, the PRESENT views) come here: inside the owner's
 * heap they map the board's VRAM, anything else is refused and counted. */
static struct { uint32_t first, bytes; unsigned live, total, refused, uc; } iom;
static void *owner_io_map(void *ctx, uint32_t bar, uint32_t offset, uint32_t bytes, int caching)
{
    (void)ctx;
    if (bar != 1 || !bytes || offset < iom.first || offset - iom.first >= iom.bytes ||
        bytes > iom.bytes - (offset - iom.first)) {
        iom.refused++;
        return NULL;
    }
    iom.live++;
    iom.total++;
    if (caching == LINUXDRM_CACHING_UC) iom.uc++;
    return vram + offset;
}
static void owner_io_unmap(void *ctx, void *address, uint32_t bytes)
{
    (void)ctx;
    if (!address || (unsigned char *)address < vram || (unsigned char *)address + bytes > vram + VRAM || !iom.live)
        iom.refused++;
    else
        iom.live--;
}

static struct linuxdrm_owner make_owner(const struct chip *c, uint32_t heap_first, uint32_t heap_bytes)
{
    struct linuxdrm_owner o = {0};
    o.size = sizeof(o);
    o.name = "0000:01:00.0";
    o.vendor = 0x10de; o.device = c->pci_device; o.subsystem_vendor = 0x10de;
    o.revision = (uint8_t)c->boot0; o.bus = 1;
    o.pci_class = 0x030000;
    o.bar[0] = BAR0_BUS; o.bar_bytes[0] = NV40GM_BAR0_BYTES;
    o.bar[1] = BAR1_BUS; o.bar_bytes[1] = bar1_bytes;   /* round 8: no bar_map[1]; io_map below */
    if (c->chipset >= 0x40) { o.bar[2] = BAR2_BUS; o.bar_bytes[2] = NV40GM_BAR2_BYTES; }
    o.irq = 11;
    o.vram_first = heap_first;
    o.vram_bytes = heap_bytes;
    o.ram_budget = 32u << 20;
    o.client_bars = 1u << 1;   /* round 7: the D2 amendment, as nouveau61_platform.c owner_of */
    o.io_map = owner_io_map;
    o.io_unmap = owner_io_unmap;
    iom.first = heap_first;
    iom.bytes = heap_bytes;
    iom.refused = iom.total = 0;   /* round 9: per bind (the text-mode run's refusals stay its own) */
    return o;
}

/* The registers the system BIOS leaves (board_up), and again after a power
 * loss: the sensor's ADC (nv40_temp_get NEW_STYLE: 0x15b4 & 0x3fff), so the
 * calibrated reading is the chip's temperature (the VBIOS's +1, +8 -8), and
 * the POSTed PLLs (clk/nv40.c). */
static void board_regs(void)
{
    if (H.temperature >= 0) H.g.regs[0x15b4 / 4] = (uint32_t)H.temperature - 1;
    H.g.regs[0x00c040 / 4] = 0x00000033;
    H.g.regs[0x004000 / 4] = 0x80000000; H.g.regs[0x004004 / 4] = 0x0000940a;
    H.g.regs[0x004020 / 4] = 0x80000000; H.g.regs[0x004024 / 4] = 0x0000cb0a;
}

/* Round A6: what Stand by takes from the board (S3 removes its power; the
 * system BIOS re-POSTs the VGA on resume): VRAM and instance memory hold
 * garbage, every engine register is back at its reset value with the
 * POSTed PLLs, the CRTCs' extended and timing registers are cleared (the
 * BIOS's text state: vertical total only), no channel is loaded. Upstream
 * nouveau restores all of it itself: nvkm's devinit re-POST
 * (devinit/base.c nvkm_devinit_fini sets post on suspend), instmem's saved
 * copies (instmem/base.c nvkm_instobj_save/load), TTM's evicted copies,
 * nv17_fence_resume, nv04_display_init(resume) with
 * drm_helper_resume_force_mode. */
static unsigned power_losses;
static void power_loss(void)
{
    power_losses++;
    memset(vram, 0xa5, VRAM);
    memset(H.g.ramin, 0x5a, NV40GM_BAR2_BYTES);
    memset(H.g.regs, 0, NV40GM_BAR0_BYTES);
    H.g.regs[0x3204 / 4] = NV40GM_CHANNELS - 1;      /* engine/fifo/regsnv04.h: CACHE1_PUSH1 at reset */
    board_regs();
    for (unsigned head = 0; head < 2; head++) {
        memset(H.g.vga[head][0], 0, sizeof(H.g.vga[head][0]));
        H.g.vga[head][0][0x06] = 0x5f;
    }
    /* No channel in CACHE1 (nvkm's channel stop at suspend saved it to
     * RAMFC, fifo/nv04.c nv04_chan_stop). The model keeps each channel's
     * subchannel bindings, M2MF/3D/DDX object state and DMA-call state in
     * its own arrays, where the hardware keeps them in RAMFC and the
     * graphics context image in instance memory, which nouveau's
     * instance-memory restore brings back: they are not cleared. */
    H.g.current = -1;
}

/* The board as the system BIOS left it (round 2): VBIOS through one source,
 * the VGA CRTC in 80x25 text (CR06 non-zero: devinit/nv04.c reads it as
 * POSTed), head 0 owns VGA, NV40 PLLs on source 3 (clk/nv40.c). */
static uint8_t rom[VBIOS_BYTES];
static int board_up(const struct chip *c, enum rom_source source)
{
    memset(&H, 0, sizeof(H));
    H.config_command = 7;
    H.verbose = getenv("NV30_VERBOSE") != NULL;
    H.pci_device = c->pci_device;
    H.pcie = c->pcie;
    if (nv40gm_init(&H.g, c->boot0, VRAM))
        return -1;
    /* nv41_mmu_new/nv44_mmu_new select nv04 MMU on an AGP function,
     * including a native PCIe GPU behind the reverse HSI bridge. */
    if (!c->pcie) H.g.gart = 0;
    free(H.g.vram);
    memset(vram, 0, VRAM);
    H.g.vram = vram;
    H.g.bus = bus_ptr;
    H.g.now_ns = clock_ns;
    vbios_build(rom, c->pci_device, c->bios_version, c->temperature);
    /* the sensor's ADC (nv40_temp_get NEW_STYLE: 0x15b4 & 0x3fff), so the
     * calibrated reading is c->temperature (the VBIOS's +1, +8 -8) */
    H.temperature = c->temperature;
    board_regs();
    H.rom_bytes = VBIOS_BYTES;
    if (source == ROM_PROM) { H.g.prom = rom; H.g.prom_bytes = VBIOS_BYTES; }
    else if (source == ROM_PCI) H.pci_rom = rom;
    else H.platform_rom = rom;
    H.g.vga[0][0][0x06] = 0x5f;
    /* Round 9: both heads in a graphics mode (AR10 bit 0), the desktop's VBE
     * mode in which CiukiOS binds the module (a GL client's OPEN). */
    H.g.ar[0][0x10] = H.g.ar[1][0x10] = 0x01;
    H.live = 1;
    log_bytes = 0;
    logbuf[0] = 0;
    log_errors = 0;
    return 0;
}

static void board_down(void)
{
    H.live = 0;
    H.g.vram = NULL;
    nv40gm_free(&H.g);
}

static uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

static void test_refusals(void)
{
    static const uint32_t foreign[] = { 0x025000a1, 0x20004000, 0x20104000, 0x050000a2, 0xffffffffu };
    const struct chip c = { "foreign", 0, 0x0040, 0, 0, 0, 0, 0, 0, 0, {0}, 0, 0, 0, 0, 0 };
    int section = failures;
    for (unsigned i = 0; i < sizeof(foreign) / sizeof(foreign[0]); i++) {
        struct nv61_io io = make_io();
        struct nv61_config cfg = make_config(&c);
        struct linuxdrm_owner o = make_owner(&c, HEAP_FIRST, HEAP_BYTES);
        struct nv61 *nv = (struct nv61 *)1;
        long before = mallocs;
        CHECK(board_up(&c, ROM_PROM) == 0, "model");
        H.g.boot0 = foreign[i];
        int ret = nv61_bind(&io, &cfg, &o, &nv);
        CHECK(ret == -ENODEV && nv == NULL, "boot0 %08x: nv61_bind = %d, want -ENODEV", foreign[i], ret);
        CHECK(H.g.reads == 1 && H.g.writes == 0 && H.config_reads == 0,
              "boot0 %08x: %u reads, %u writes, %u config reads before refusal (want 1/0/0)", foreign[i],
              H.g.reads, H.g.writes, H.config_reads);
        CHECK(mallocs == before, "boot0 %08x: %ld allocations left", foreign[i], mallocs - before);
        board_down();
    }
    printf("refusal: NV25, NV04, NV05, NV50 and a lost device are left to their owners before any write or "
           "Linux code %s\n", failures == section ? "PASS" : "FAIL");
}

struct client {
    struct linuxdrm_file *f;
    int chan;
    uint32_t suffix0, suffix1;
    uint32_t push_handle, push_domain;
    uint32_t *push;
};

static int gem_new(struct client *cl, uint32_t bytes, uint32_t domain, uint32_t *handle, uint64_t *offset)
{
    struct drm_nouveau_gem_new n = {0};
    n.info.size = bytes;
    n.info.domain = domain;
    n.align = 4096;
    int r = kioctl(cl->f, IOC_GEM_NEW, &n);
    if (!r) {
        *handle = n.info.handle;
        if (offset)
            *offset = n.info.offset;
    }
    return r;
}

/* GEM_PUSHBUF of one range [0, words) of the client's push object (the
 * suffix appended as libdrm's pushbuf.c does), with buffers and relocs. */
static int pushbuf(struct client *cl, uint32_t words, struct drm_nouveau_gem_pushbuf_bo *bos, uint32_t nbo,
                   struct drm_nouveau_gem_pushbuf_reloc *relocs, uint32_t nreloc)
{
    struct drm_nouveau_gem_pushbuf_push push = {0};
    struct drm_nouveau_gem_pushbuf req = {0};
    cl->push[words++] = cl->suffix0;
    cl->push[words++] = cl->suffix1;
    push.bo_index = 0;
    push.offset = 0;
    push.length = words * 4;
    req.channel = (uint32_t)cl->chan;
    req.nr_buffers = nbo;
    req.buffers = (uint64_t)(uintptr_t)bos;
    req.nr_relocs = nreloc;
    req.relocs = (uint64_t)(uintptr_t)relocs;
    req.nr_push = 1;
    req.push = (uint64_t)(uintptr_t)&push;
    req.suffix0 = cl->suffix0;
    req.suffix1 = cl->suffix1;
    int r = kioctl(cl->f, IOC_GEM_PUSHBUF, &req);
    cl->suffix0 = req.suffix0;
    cl->suffix1 = req.suffix1;
    return r ? r : (int)req.vram_available * 0;
}

static int cpu_prep(struct client *cl, uint32_t handle)
{
    struct drm_nouveau_gem_cpu_prep p = { handle, NOUVEAU_GEM_CPU_PREP_WRITE };
    return kioctl(cl->f, IOC_GEM_CPU_PREP, &p);
}

static int client_open(struct client *cl, const struct chip *c)
{
    struct drm_nouveau_channel_alloc ca = {0};
    struct drm_nouveau_gem_pushbuf req = {0};
    memset(cl, 0, sizeof(*cl));
    if (linuxdrm_open(DEV, 100, 1, &cl->f))
        return -1;
    ca.fb_ctxdma_handle = 0xbeef0201;
    ca.tt_ctxdma_handle = 0xbeef0202;
    int r = kioctl(cl->f, IOC_CHANNEL_ALLOC, &ca);
    CHECK(r == 0, "%s: CHANNEL_ALLOC = %d", c->name, r);
    if (r)
        return r;
    cl->chan = ca.channel;
    /* nouveau_abi16.c: pre-NV50 push buffers live where the kernel's
     * channel push buffer lives (GART unless nouveau_vram_pushbuf). */
    cl->push_domain = ca.pushbuf_domains;
    CHECK(ca.pushbuf_domains == NOUVEAU_GEM_DOMAIN_GART, "%s: pushbuf_domains %x", c->name, ca.pushbuf_domains);
    /* libdrm pushbuf.c:560-572: an empty submission learns the suffix. */
    req.channel = (uint32_t)cl->chan;
    r = kioctl(cl->f, IOC_GEM_PUSHBUF, &req);
    CHECK(r == 0 && req.suffix0 == 0x00020000u && req.suffix1 == 0, "%s: empty PUSHBUF %d suffix %08x %08x", c->name,
          r, req.suffix0, req.suffix1);
    cl->suffix0 = req.suffix0;
    cl->suffix1 = req.suffix1;
    r = gem_new(cl, 65536, cl->push_domain, &cl->push_handle, NULL);
    CHECK(r == 0, "%s: push object %d", c->name, r);
    cl->push = r ? NULL : map_bo(cl->f, cl->push_handle, 65536);
    CHECK(cl->push != NULL, "%s: push object mapping", c->name);
    return cl->push ? 0 : -1;
}

static void client_close(struct client *cl, const struct chip *c)
{
    struct drm_nouveau_channel_free cf = { cl->chan };
    CHECK(kioctl(cl->f, IOC_CHANNEL_FREE, &cf) == 0, "%s: CHANNEL_FREE", c->name);
    (void)unmap_file(cl->f);
    CHECK(linuxdrm_close(cl->f) == 0, "%s: close", c->name);
}

/* Round 7: the D2 amendment (fx-gpuplat round 6 decision 5; the layer's
 * bar_frame, amendment request 19): a VRAM object mapped by its client
 * through the layer's MAP is BAR1 of the owner's client window,
 * write-combined, as upstream nouveau maps it (nouveau_ttm_io_mem_reserve:
 * BAR1 + the object's VRAM offset, ttm_write_combined). The client's stores
 * land in the board's VRAM at the object's offset, the GPU's writes reach
 * the client; `refused`: round 8: the owner named another BAR in
 * client_bars, so the same MAP is refused (the layer's vram_frame narrowed
 * to the named BARs) while a GART object still maps. */
static void vram_map(struct client *cl, const struct chip *c, int refused)
{
    uint32_t h = 0, g = 0;
    uint64_t off = 0;
    unsigned frames = vram_frames, wc = vram_frames_wc;
    CHECK(gem_new(cl, 3 * 4096, NOUVEAU_GEM_DOMAIN_VRAM, &h, &off) == 0, "%s: VRAM object", c->name);
    uint32_t *p = map_bo(cl->f, h, 3 * 4096);
    if (refused) {
        CHECK(!p && vram_frames == frames, "%s: VRAM MAP admitted without a client window", c->name);
        CHECK(gem_new(cl, 4096, NOUVEAU_GEM_DOMAIN_GART, &g, NULL) == 0, "%s: GART object", c->name);
        uint32_t *q = map_bo(cl->f, g, 4096);
        CHECK(q != NULL, "%s: GART MAP refused", c->name);
        if (q) {
            q[0] = 0x600df00du;
            unmap_address(q, 4096);
        }
        struct drm_gem_close cg = { .handle = g };
        CHECK(kioctl(cl->f, DRM_IOCTL_GEM_CLOSE, &cg) == 0, "%s: GEM_CLOSE", c->name);
    } else {
        CHECK(p != NULL && vram_frames == frames + 3 && vram_frames_wc == wc + 3,
              "%s: VRAM MAP: %u BAR1 frames, %u write-combined", c->name, vram_frames - frames, vram_frames_wc - wc);
        CHECK(off >= HEAP_FIRST && off + 3 * 4096 <= HEAP_FIRST + HEAP_BYTES, "%s: VRAM object at %llx outside the heap",
              c->name, (unsigned long long)off);
        for (unsigned i = 0; p && i < 3; i++)
            CHECK(map_out[i].frame == BAR1_BUS + off + i * 4096u && !map_out[i].ram &&
                      map_out[i].caching == LINUXDRM_CACHING_WC,
                  "%s: VRAM frame %u = %llx (want BAR1 + %llx), ram %d caching %d", c->name, i,
                  (unsigned long long)map_out[i].frame, (unsigned long long)(off + i * 4096u), map_out[i].ram,
                  map_out[i].caching);
        if (p) {
            for (unsigned i = 0; i < 3 * 1024; i += 211)
                p[i] = 0xd2a00000u + i;
            for (unsigned i = 0; i < 3 * 1024; i += 211) {
                uint32_t v;
                memcpy(&v, vram + off + i * 4u, 4);
                CHECK(v == 0xd2a00000u + i, "%s: client store %u not in VRAM (%08x)", c->name, i, v);
            }
            uint32_t gpu = 0x0b1e55edu;
            memcpy(vram + off + 4096 + 64, &gpu, 4);       /* as the GPU writes the object */
            CHECK(p[1024 + 16] == gpu, "%s: VRAM write not seen by the client", c->name);
            unmap_address(p, 3 * 4096);
        }
    }
    struct drm_gem_close cl0 = { .handle = h };
    CHECK(kioctl(cl->f, DRM_IOCTL_GEM_CLOSE, &cl0) == 0, "%s: GEM_CLOSE", c->name);
}

/* The round-3 triangle frame, now from a client buffer object through
 * GEM_PUSHBUF: a 64x64 A8R8G8B8 colour target in VRAM (COLOR0_OFFSET
 * relocated), the fragment program "MOV H0, f[COL0]; END" in a GART
 * object behind DMA_TEXTURE1 (FP_ACTIVE_PROGRAM relocated with the
 * VRAM/GART selector OR'd in, NOUVEAU_GEM_RELOC_OR as nv30_fragprog.c
 * emits it), the vertex program "MOV o[HPOS], v0; MOV o[COL0], v1", a
 * clear and three inline vertices. */
static void triangle(struct client *cl, const struct chip *c)
{
    int curie = c->cls3d >= 0x4097;
    struct gr3d *gr = calloc(1, sizeof(*gr));
    struct nv40gm_gr3d_ctx gx = {&H.g, cl->chan};
    uint32_t color = 0, fpbo = 0;
    uint64_t color_off = 0;
    int section = failures;
    CHECK(gr != NULL, "%s: gr3d", c->name);
    gr3d_init(gr, curie, &gx, nv40gm_gr3d_dma);
    H.g.gr3d = gr;
    H.g.gr3d_chid = cl->chan;
    CHECK(gem_new(cl, 64 * 256, NOUVEAU_GEM_DOMAIN_VRAM, &color, &color_off) == 0, "%s: colour object", c->name);
    CHECK(gem_new(cl, 4096, NOUVEAU_GEM_DOMAIN_GART, &fpbo, NULL) == 0, "%s: program object", c->name);
    uint32_t *fp = map_bo(cl->f, fpbo, 4096);
    CHECK(fp != NULL, "%s: program mapping", c->name);
    if (!fp) { H.g.gr3d = NULL; free(gr); return; }
    static const uint32_t fpw[4] = {0x01003e81, 0x1c9dc801, 0x0001c800, 0x0001c800};
    memcpy(fp, fpw, sizeof(fpw));
    const uint32_t vp30[2][4] = {{0x001f38d8, 0x0080001b, 0x0836106c, 0x2000f800},
                                 {0x001f38d8, 0x0080021b, 0x0836106c, 0x2000f80d}};
    const uint32_t vp40[2][4] = {{0x401f9c6c, 0x0040000d, 0x8106c083, 0x6041ff80},
                                 {0x401f9c6c, 0x0040010d, 0x8106c083, 0x6041ef85}};
    const float pos[3][2] = {{-0.75f, -0.75f}, {0.75f, -0.75f}, {0.0f, 0.75f}};
    struct drm_nouveau_gem_pushbuf_bo bos[3] = {0};
    struct drm_nouveau_gem_pushbuf_reloc rel[2] = {0};
    uint32_t *w = cl->push, n = 0;
#define M(mthd, cnt) (w[n++] = (uint32_t)(cnt) << 18 | 7u << 13 | (mthd))
    M(0x0000, 1); w[n++] = 0xbeef3097;
    M(0x0188, 1); w[n++] = 0xbeef0202;            /* DMA_TEXTURE1: the GART ctxdma (fragment program) */
    M(0x0194, 1); w[n++] = 0xbeef0201;            /* DMA_COLOR0: the VRAM ctxdma */
    M(0x0200, 3); w[n++] = 64u << 16; w[n++] = 64u << 16; w[n++] = 0x148;
    M(0x020c, 1); w[n++] = curie ? 256u : 256u << 16 | 256u;
    M(0x0210, 1); rel[0] = (struct drm_nouveau_gem_pushbuf_reloc){ .reloc_bo_index = 0, .reloc_bo_offset = n * 4,
                  .bo_index = 1, .data = 0, .flags = NOUVEAU_GEM_RELOC_LOW }; w[n++] = 0;
    M(0x0220, 1); w[n++] = 1;
    M(0x0a20, 8); w[n++] = fbits(32); w[n++] = fbits(32); w[n++] = fbits(0.5f); w[n++] = 0;
    w[n++] = fbits(32); w[n++] = fbits(-32); w[n++] = fbits(0.5f); w[n++] = 0;
    M(0x0a00, 2); w[n++] = 64u << 16; w[n++] = 64u << 16;
    M(0x08c0, 2); w[n++] = 4096u << 16; w[n++] = 4096u << 16;
    M(0x0324, 1); w[n++] = 0x01010101;
    M(0x1d90, 1); w[n++] = 0xff0080ffu;
    M(0x1d94, 1); w[n++] = 0xf0;
    M(0x1e9c, 1); w[n++] = 0;
    for (int i = 0; i < 2; i++) {
        M(0x0b80, 4);
        for (int k = 0; k < 4; k++)
            w[n++] = curie ? vp40[i][k] : vp30[i][k];
    }
    M(0x1ea0, 1); w[n++] = 0;
    if (curie) {
        M(0x1ff0, 2); w[n++] = 3; w[n++] = 1;
    }
    M(0x08e4, 1); rel[1] = (struct drm_nouveau_gem_pushbuf_reloc){ .reloc_bo_index = 0, .reloc_bo_offset = n * 4,
                  .bo_index = 2, .data = 0, .flags = NOUVEAU_GEM_RELOC_LOW | NOUVEAU_GEM_RELOC_OR, .vor = 1, .tor = 2 };
    w[n++] = 0;
    M(0x1740, 16);
    for (int i = 0; i < 16; i++)
        w[n++] = i < 2 ? 0x42u : 0x02u;
    M(0x1808, 1); w[n++] = 5;
    w[n++] = 0x40000000u | 24u << 18 | 7u << 13 | 0x1818;
    for (int v = 0; v < 3; v++) {
        w[n++] = fbits(pos[v][0]); w[n++] = fbits(pos[v][1]); w[n++] = 0; w[n++] = fbits(1);
        for (int k = 0; k < 4; k++)
            w[n++] = fbits(k == v || k == 3 ? 1.0f : 0.0f);
    }
    M(0x1808, 1); w[n++] = 0;
#undef M
    bos[0] = (struct drm_nouveau_gem_pushbuf_bo){ .handle = cl->push_handle, .read_domains = cl->push_domain,
                                                  .valid_domains = cl->push_domain };
    bos[1] = (struct drm_nouveau_gem_pushbuf_bo){ .handle = color, .write_domains = NOUVEAU_GEM_DOMAIN_VRAM,
                                                  .valid_domains = NOUVEAU_GEM_DOMAIN_VRAM };
    bos[2] = (struct drm_nouveau_gem_pushbuf_bo){ .handle = fpbo, .read_domains = NOUVEAU_GEM_DOMAIN_GART,
                                                  .valid_domains = NOUVEAU_GEM_DOMAIN_GART };
    struct nv61_stats st0, st1;
    nv61_get_stats(NV, &st0);
    int r = pushbuf(cl, n, bos, 3, rel, 2);
    CHECK(r == 0, "%s: triangle GEM_PUSHBUF = %d (%s)", c->name, r, H.g.error);
    nv61_get_stats(NV, &st1);
    /* Listed change 1: the GPU CALLed the kernel's verified copy, not the
     * client's push object (its GART address came back in presumed). */
    uint64_t client_push = bos[0].presumed.offset;
    CHECK(st1.verified_pushes == st0.verified_pushes + 1 && st1.refused_pushes == st0.refused_pushes &&
          st1.verifier_syncs > st0.verifier_syncs, "%s: verifier %u/%u ranges, %u syncs", c->name,
          st1.verified_pushes - st0.verified_pushes, st1.refused_pushes - st0.refused_pushes,
          st1.verifier_syncs - st0.verifier_syncs);
    CHECK(H.g.calls > 0 && (H.g.last_call < client_push || H.g.last_call >= client_push + 65536),
          "%s: the GPU CALLed 0x%08x inside the client's push object at 0x%llx", c->name, H.g.last_call,
          (unsigned long long)client_push);
    /* Lead decision 3: the draw fetched a kernel copy of the program: the
     * 3D engine's FP_ACTIVE_PROGRAM names GART memory outside the client's
     * program object (DMA1 = DMA_TEXTURE1, the channel's GART object). */
    uint32_t fpreg = gr->r[0x08e4 / 4];
    uint64_t client_fp = bos[2].presumed.offset;
    CHECK(st1.owned_programs == st0.owned_programs + 1 && (fpreg & 3) == 2 &&
          ((fpreg & ~3u) < client_fp || (fpreg & ~3u) >= client_fp + 4096),
          "%s: FP_ACTIVE_PROGRAM %08x (client program at 0x%llx), %u owned programs", c->name, fpreg,
          (unsigned long long)client_fp, st1.owned_programs - st0.owned_programs);
    CHECK(cpu_prep(cl, color) == 0, "%s: CPU_PREP of the colour target", c->name);
    /* nouveau_gem.c validate_list: the kernel corrects a wrong presumed
     * offset (valid = 0) and copies the placement back. */
    CHECK(bos[1].presumed.domain == NOUVEAU_GEM_DOMAIN_VRAM, "%s: colour placement %x", c->name,
          bos[1].presumed.domain);
    uint64_t at = bos[1].presumed.offset;
    CHECK(at >= HEAP_FIRST && at + 64 * 256 <= HEAP_FIRST + HEAP_BYTES, "%s: colour target at 0x%llx outside the "
          "owner's 3D heap", c->name, (unsigned long long)at);
    CHECK(!gr->error[0] && gr->clears == 1 && gr->triangles == 1 && gr->vertices == 3,
          "%s: model %s (%u clears, %u triangles) %s", c->name, gr->error, gr->clears, gr->triangles, H.g.error);
    static const double vx[3] = {8, 56, 32}, vy[3] = {56, 56, 8};
    static uint8_t H_snapshot[64 * 256];
    unsigned covered = 0, bad = 0;
    if (at + sizeof(H_snapshot) <= VRAM)
        memcpy(H_snapshot, vram + at, sizeof(H_snapshot));
    for (uint32_t y = 0; y < 64 && at + 64 * 256 <= VRAM; y++)
        for (uint32_t x = 0; x < 64; x++) {
            double px = x + 0.5, py = y + 0.5, b[3];
            double area = (vx[1] - vx[0]) * (vy[2] - vy[0]) - (vx[2] - vx[0]) * (vy[1] - vy[0]);
            b[0] = ((vx[1] - px) * (vy[2] - py) - (vx[2] - px) * (vy[1] - py)) / area;
            b[1] = ((vx[2] - px) * (vy[0] - py) - (vx[0] - px) * (vy[2] - py)) / area;
            b[2] = 1.0 - b[0] - b[1];
            double mn = b[0] < b[1] ? (b[0] < b[2] ? b[0] : b[2]) : (b[1] < b[2] ? b[1] : b[2]);
            uint32_t v;
            memcpy(&v, vram + at + y * 256 + x * 4, 4);
            if (mn < 0) {
                bad += (v & 0xffffff) != 0x0080ff;
                continue;
            }
            covered++;
            for (int ch = 0; ch < 3; ch++) {
                int got = (int)((v >> (16 - 8 * ch)) & 0xff), want = (int)(b[ch] * 255.0 + 0.5);
                bad += got - want > 1 || want - got > 1;
            }
        }
    CHECK(covered == 1152 && gr->pixels == 1152 && !bad, "%s: %u pixels covered, model wrote %u, %u wrong",
          c->name, covered, gr->pixels, bad);
    /* Round 4 review: one primitive across two submissions, as libdrm makes
     * it when the push buffer fills between VERTEX_BEGIN_END and its STOP
     * (nv30_push.c BEGIN_NI04 -> PUSH_SPACE). The first submission is
     * larger than the channel's spare copy object (1000 COLOR_MASK writes
     * before the clear), so it gets a new copy object, which goes back to
     * TTM at its fence because a spare exists; it ends after BEGIN and one
     * vertex. The second sends the other two vertices and the STOP: the GPU
     * still fetches the fragment program the first one named, so that copy
     * must outlive the first submission's copy object. */
    {
        uint32_t px = gr->pixels, again = 0, wrong = 0;
        n = 0;
        for (int i = 0; i < 1000; i++) {
            w[n++] = 1u << 18 | 7u << 13 | 0x0324;
            w[n++] = 0x01010101;
        }
        w[n++] = 1u << 18 | 7u << 13 | 0x1d94; w[n++] = 0xf0;
        w[n++] = 1u << 18 | 7u << 13 | 0x1808; w[n++] = 5;
        for (int pass = 0; pass < 2; pass++) {
            w[n++] = 0x40000000u | (pass ? 16u : 8u) << 18 | 7u << 13 | 0x1818;
            for (int v = pass ? 1 : 0; v < (pass ? 3 : 1); v++) {
                w[n++] = fbits(pos[v][0]); w[n++] = fbits(pos[v][1]); w[n++] = 0; w[n++] = fbits(1);
                for (int k = 0; k < 4; k++)
                    w[n++] = fbits(k == v || k == 3 ? 1.0f : 0.0f);
            }
            if (pass) {
                w[n++] = 1u << 18 | 7u << 13 | 0x1808; w[n++] = 0;
            }
            r = pushbuf(cl, n, bos, 3, NULL, 0);
            CHECK(r == 0, "%s: split primitive, submission %d = %d (%s)", c->name, pass + 1, r, H.g.error);
            n = 0;
            /* Between the halves the client fills new GART objects with
             * 0xff: GART memory released at the first half's fence (TTM's
             * range manager gives the lowest hole that fits) now holds
             * client bytes, never a program the GPU fetches. */
            for (int k = 0; !pass && k < 40; k++) {
                uint32_t h = 0;
                void *fill;
                if (gem_new(cl, 4096 * (k < 8 ? 8 : 1), NOUVEAU_GEM_DOMAIN_GART, &h, NULL))
                    break;
                fill = map_bo(cl->f, h, 4096 * (k < 8 ? 8 : 1));
                if (!fill)
                    break;
                memset(fill, 0xff, 4096 * (k < 8 ? 8 : 1));
            }
        }
        CHECK(cpu_prep(cl, color) == 0, "%s: CPU_PREP after the split primitive", c->name);
        for (uint32_t y = 0; y < 64 && at + 64 * 256 <= VRAM; y++)
            for (uint32_t x = 0; x < 64; x++) {
                uint32_t v, want;
                memcpy(&v, vram + at + y * 256 + x * 4, 4);
                memcpy(&want, H_snapshot + y * 256 + x * 4, 4);
                again += v != 0x0080ffu && (v & 0xffffff) != 0x0080ffu;
                wrong += (v & 0xffffff) != (want & 0xffffff);
            }
        CHECK(!gr->error[0] && gr->pixels == px + 1152 && again == 1152 && !wrong && gr->r[0x08e4 / 4] == fpreg,
              "%s: split primitive: model %s, %u pixels (+%u), %u covered, %u differ from the first frame, "
              "FP_ACTIVE_PROGRAM %08x (first %08x)", c->name, gr->error, gr->pixels, gr->pixels - px, again, wrong,
              gr->r[0x08e4 / 4], fpreg);
    }
    printf("%s triangle through GEM_PUSHBUF: relocations applied in the client's push object, its range copied "
           "into kernel memory, verified (fragment program read after a sync of the verified prefix) and the copy "
           "CALLed by the kernel; the fragment program fetched from the kernel's copy of what the scan read "
           "(FP_ACTIVE_PROGRAM %08x through the GART page table); VRAM colour target at 0x%llx inside the owner's "
           "3D heap; 1152 interpolated pixels; the same primitive split across two submissions drawn again from the "
           "channel's program copy %s\n", c->name, gr->r[0x08e4 / 4], (unsigned long long)at,
           failures == section ? "PASS" : "FAIL");
    H.g.gr3d = NULL;
    free(gr);
}

/* Round 5: the pixels of the 64x64 triangle frame of triangle() at VRAM
 * offset `at` (clear colour outside, interpolated colours inside): the
 * number of wrong channels, the covered pixels in *covered. */
static unsigned frame_bad(uint64_t at, unsigned *covered)
{
    static const double vx[3] = {8, 56, 32}, vy[3] = {56, 56, 8};
    unsigned bad = 0;
    *covered = 0;
    for (uint32_t y = 0; y < 64 && at + 64 * 256 <= VRAM; y++)
        for (uint32_t x = 0; x < 64; x++) {
            double px = x + 0.5, py = y + 0.5, b[3];
            double area = (vx[1] - vx[0]) * (vy[2] - vy[0]) - (vx[2] - vx[0]) * (vy[1] - vy[0]);
            b[0] = ((vx[1] - px) * (vy[2] - py) - (vx[2] - px) * (vy[1] - py)) / area;
            b[1] = ((vx[2] - px) * (vy[0] - py) - (vx[0] - px) * (vy[2] - py)) / area;
            b[2] = 1.0 - b[0] - b[1];
            double mn = b[0] < b[1] ? (b[0] < b[2] ? b[0] : b[2]) : (b[1] < b[2] ? b[1] : b[2]);
            uint32_t v;
            memcpy(&v, vram + at + y * 256 + x * 4, 4);
            if (mn < 0) {
                bad += (v & 0xffffff) != 0x0080ff;
                continue;
            }
            (*covered)++;
            for (int ch = 0; ch < 3; ch++) {
                int got = (int)((v >> (16 - 8 * ch)) & 0xff), want = (int)(b[ch] * 255.0 + 0.5);
                bad += got - want > 1 || want - got > 1;
            }
        }
    return bad;
}

/* Round 5 (round-4 lead decision 3, second half; design section 17.1): the
 * client's index buffer as the CPU or another of its channels can rewrite it
 * after the kernel's scan and before the GPU's fetch. The model calls this
 * when VB_INDEX_BATCH reaches PGRAPH, before it fetches the indices. */
struct index_race {
    uint16_t *client;          /* the client's mapping of its index buffer */
    unsigned first, count, runs;
};
static void index_race(void *arg)
{
    struct index_race *r = arg;
    for (unsigned i = 0; i < r->count; i++)
        r->client[r->first + i] = (uint16_t)(0x7000u + i);   /* far past the 3-vertex buffer */
    r->runs++;
}

/* The triangle of triangle() drawn from vertex arrays through an index
 * buffer, as Mesa's nv30 driver draws an indexed primitive from a buffer
 * object (nv30_vbo.c:477-511: IDXBUF_OFFSET and IDXBUF_FORMAT relocated
 * before VERTEX_BEGIN_END, then VB_INDEX_BATCH; nv30_vbo.c:212-251:
 * VTXFMT and VTXBUF with the DMA1 bit for GART). The indices sit at
 * elements 4-6 of a GART object (START 4). The kernel copies them into the
 * channel's index area and the GPU fetches the copy, so the client's
 * rewrite between the scan and the fetch (index_race) changes nothing.
 * Then the same primitive split across two submissions (the first batch of
 * one index, the second of two and the STOP): the GPU's IDXBUF_OFFSET still
 * names the area in the second submission. */
static void indexed_triangle(struct client *cl, const struct chip *c)
{
    int curie = c->cls3d >= 0x4097;
    struct gr3d *gr = calloc(1, sizeof(*gr));
    struct nv40gm_gr3d_ctx gx = {&H.g, cl->chan};
    uint32_t color = 0, fpbo = 0, vbo = 0, ibo = 0;
    uint64_t color_off = 0;
    int section = failures;
    CHECK(gr != NULL, "%s: gr3d", c->name);
    if (!gr)
        return;
    gr3d_init(gr, curie, &gx, nv40gm_gr3d_dma);
    H.g.gr3d = gr;
    H.g.gr3d_chid = cl->chan;
    CHECK(gem_new(cl, 64 * 256, NOUVEAU_GEM_DOMAIN_VRAM, &color, &color_off) == 0, "%s: colour object", c->name);
    CHECK(gem_new(cl, 4096, NOUVEAU_GEM_DOMAIN_GART, &fpbo, NULL) == 0, "%s: program object", c->name);
    CHECK(gem_new(cl, 4096, NOUVEAU_GEM_DOMAIN_GART, &vbo, NULL) == 0, "%s: vertex object", c->name);
    CHECK(gem_new(cl, 4096, NOUVEAU_GEM_DOMAIN_GART, &ibo, NULL) == 0, "%s: index object", c->name);
    uint32_t *fp = map_bo(cl->f, fpbo, 4096);
    float *vb = map_bo(cl->f, vbo, 4096);
    uint16_t *ib = map_bo(cl->f, ibo, 4096);
    CHECK(fp && vb && ib, "%s: mappings", c->name);
    if (!fp || !vb || !ib) {
        H.g.gr3d = NULL;
        free(gr);
        return;
    }
    static const uint32_t fpw[4] = {0x01003e81, 0x1c9dc801, 0x0001c800, 0x0001c800};
    memcpy(fp, fpw, sizeof(fpw));
    const float pos[3][2] = {{-0.75f, -0.75f}, {0.75f, -0.75f}, {0.0f, 0.75f}};
    for (int v = 0; v < 3; v++)
        for (int k = 0; k < 8; k++)
            vb[v * 8 + k] = k < 2 ? pos[v][k] : k == 2 ? 0.0f : k == 3 ? 1.0f : (k - 4 == v || k == 7) ? 1.0f : 0.0f;
    memset(ib, 0, 4096);
    ib[4] = 0;
    ib[5] = 1;
    ib[6] = 2;
    const uint32_t vp30[2][4] = {{0x001f38d8, 0x0080001b, 0x0836106c, 0x2000f800},
                                 {0x001f38d8, 0x0080021b, 0x0836106c, 0x2000f80d}};
    const uint32_t vp40[2][4] = {{0x401f9c6c, 0x0040000d, 0x8106c083, 0x6041ff80},
                                 {0x401f9c6c, 0x0040010d, 0x8106c083, 0x6041ef85}};
    struct drm_nouveau_gem_pushbuf_bo bos[5] = {0};
    struct drm_nouveau_gem_pushbuf_reloc rel[6] = {0};
    uint32_t *w = cl->push, n = 0, nrel = 0;
#define M(mthd, cnt) (w[n++] = (uint32_t)(cnt) << 18 | 7u << 13 | (mthd))
#define RELOC(bo, d, fl, v, t) (rel[nrel++] = (struct drm_nouveau_gem_pushbuf_reloc){ .reloc_bo_index = 0, \
        .reloc_bo_offset = n * 4, .bo_index = (bo), .data = (d), .flags = (fl), .vor = (v), .tor = (t) })
    M(0x0000, 1); w[n++] = 0xbeef3097;
    M(0x0188, 1); w[n++] = 0xbeef0202;            /* DMA_TEXTURE1: GART (fragment program) */
    M(0x0194, 1); w[n++] = 0xbeef0201;            /* DMA_COLOR0: VRAM */
    M(0x019c, 2); w[n++] = 0xbeef0201; w[n++] = 0xbeef0202;   /* DMA_VTXBUF0 VRAM, DMA_VTXBUF1 GART (nv30_screen.c) */
    M(0x0200, 3); w[n++] = 64u << 16; w[n++] = 64u << 16; w[n++] = 0x148;
    M(0x020c, 1); w[n++] = curie ? 256u : 256u << 16 | 256u;
    M(0x0210, 1); RELOC(1, 0, NOUVEAU_GEM_RELOC_LOW, 0, 0); w[n++] = 0;
    M(0x0220, 1); w[n++] = 1;
    M(0x0a20, 8); w[n++] = fbits(32); w[n++] = fbits(32); w[n++] = fbits(0.5f); w[n++] = 0;
    w[n++] = fbits(32); w[n++] = fbits(-32); w[n++] = fbits(0.5f); w[n++] = 0;
    M(0x0a00, 2); w[n++] = 64u << 16; w[n++] = 64u << 16;
    M(0x08c0, 2); w[n++] = 4096u << 16; w[n++] = 4096u << 16;
    M(0x0324, 1); w[n++] = 0x01010101;
    M(0x1d90, 1); w[n++] = 0xff0080ffu;
    M(0x1d94, 1); w[n++] = 0xf0;
    M(0x1e9c, 1); w[n++] = 0;
    for (int i = 0; i < 2; i++) {
        M(0x0b80, 4);
        for (int k = 0; k < 4; k++)
            w[n++] = curie ? vp40[i][k] : vp30[i][k];
    }
    M(0x1ea0, 1); w[n++] = 0;
    if (curie) {
        M(0x1ff0, 2); w[n++] = 3; w[n++] = 1;
        M(0x173c, 1); w[n++] = 0;                 /* VB_ELEMENT_BASE */
    }
    M(0x08e4, 1); RELOC(2, 0, NOUVEAU_GEM_RELOC_LOW | NOUVEAU_GEM_RELOC_OR, 1, 2); w[n++] = 0;
    /* VTXFMT(0..1): V32_FLOAT, size 4, stride 32; VTXBUF(0..1) relocated with DMA1 for GART */
    M(0x1740, 16);
    for (int i = 0; i < 16; i++)
        w[n++] = i < 2 ? 32u << 8 | 4u << 4 | 2u : 0x02u;
    M(0x1680, 2);
    RELOC(3, 0, NOUVEAU_GEM_RELOC_LOW | NOUVEAU_GEM_RELOC_OR, 0, 0x80000000u); w[n++] = 0;
    RELOC(3, 16, NOUVEAU_GEM_RELOC_LOW | NOUVEAU_GEM_RELOC_OR, 0, 0x80000000u); w[n++] = 0;
    /* IDXBUF_OFFSET, IDXBUF_FORMAT U16 (nv30_vbo.c:483-489) */
    M(0x181c, 2);
    RELOC(4, 0, NOUVEAU_GEM_RELOC_LOW, 0, 0); w[n++] = 0;
    RELOC(4, 0x10, NOUVEAU_GEM_RELOC_OR, 0, 1); w[n++] = 0x10;
    M(0x1808, 1); w[n++] = 5;
    w[n++] = 0x40000000u | 1u << 18 | 7u << 13 | 0x1824; w[n++] = 2u << 24 | 4u;   /* BEGIN_NI04: 3 indices from 4 */
    M(0x1808, 1); w[n++] = 0;
#undef RELOC
    bos[0] = (struct drm_nouveau_gem_pushbuf_bo){ .handle = cl->push_handle, .read_domains = cl->push_domain,
                                                  .valid_domains = cl->push_domain };
    bos[1] = (struct drm_nouveau_gem_pushbuf_bo){ .handle = color, .write_domains = NOUVEAU_GEM_DOMAIN_VRAM,
                                                  .valid_domains = NOUVEAU_GEM_DOMAIN_VRAM };
    for (int k = 2; k < 5; k++)
        bos[k] = (struct drm_nouveau_gem_pushbuf_bo){ .handle = k == 2 ? fpbo : k == 3 ? vbo : ibo,
                                                      .read_domains = NOUVEAU_GEM_DOMAIN_GART,
                                                      .valid_domains = NOUVEAU_GEM_DOMAIN_GART };
    struct index_race race = {ib, 4, 3, 0};
    gr->before_index_fetch = index_race;
    gr->before_index_arg = &race;
    struct nv61_stats st0, st1;
    nv61_get_stats(NV, &st0);
    int r = pushbuf(cl, n, bos, 5, rel, nrel);
    CHECK(r == 0, "%s: indexed triangle GEM_PUSHBUF = %d (%s)", c->name, r, H.g.error);
    nv61_get_stats(NV, &st1);
    CHECK(cpu_prep(cl, color) == 0, "%s: CPU_PREP of the colour target", c->name);
    uint64_t at = bos[1].presumed.offset, client_ib = bos[4].presumed.offset;
    uint32_t idxreg = gr->r[0x181c / 4], fmtreg = gr->r[0x1820 / 4];
    CHECK(st1.owned_indices == st0.owned_indices + 1 && st1.refused_pushes == st0.refused_pushes,
          "%s: %u index batches from the kernel's area, %u refused", c->name, st1.owned_indices - st0.owned_indices,
          st1.refused_pushes - st0.refused_pushes);
    CHECK(gr->index_batches == 1 && race.runs == 1 && ib[4] == 0x7000,
          "%s: %u index batches executed, client rewrite ran %u times", c->name, gr->index_batches, race.runs);
    /* The GPU's IDXBUF_OFFSET names GART memory outside the client's index
     * object, through DMA_VTXBUF1 (the channel's whole GART object). */
    CHECK((idxreg < client_ib || idxreg >= client_ib + 4096) && (fmtreg & 0xf1) == 0x11,
          "%s: IDXBUF_OFFSET %08x (client index buffer at 0x%llx), IDXBUF_FORMAT %08x", c->name, idxreg,
          (unsigned long long)client_ib, fmtreg);
    unsigned covered, bad = frame_bad(at, &covered);
    CHECK(!gr->error[0] && gr->triangles == 1 && gr->vertices == 3 && covered == 1152 && gr->pixels == 1152 && !bad,
          "%s: indexed frame: model %s, %u triangles, %u vertices, %u pixels covered, model wrote %u, %u wrong", c->name, gr->error,
          gr->triangles, gr->vertices, covered, gr->pixels, bad);
    /* The same primitive across two submissions, the client rewriting its
     * buffer before each fetch: the second submission sends no IDXBUF
     * method, the GPU's IDXBUF_OFFSET still names the channel's area. */
    {
        uint32_t px = gr->pixels;
        ib[4] = 0;
        ib[5] = 1;
        ib[6] = 2;
        race = (struct index_race){ib, 4, 1, 0};
        n = 0;
        M(0x1d94, 1); w[n++] = 0xf0;
        M(0x1808, 1); w[n++] = 5;
        w[n++] = 0x40000000u | 1u << 18 | 7u << 13 | 0x1824; w[n++] = 0u << 24 | 4u;
        r = pushbuf(cl, n, bos, 5, NULL, 0);
        CHECK(r == 0, "%s: split indexed primitive, submission 1 = %d (%s)", c->name, r, H.g.error);
        ib[4] = 0;
        race = (struct index_race){ib, 5, 2, 0};
        n = 0;
        w[n++] = 0x40000000u | 1u << 18 | 7u << 13 | 0x1824; w[n++] = 1u << 24 | 5u;
        M(0x1808, 1); w[n++] = 0;
        r = pushbuf(cl, n, bos, 5, NULL, 0);
        CHECK(r == 0, "%s: split indexed primitive, submission 2 = %d (%s)", c->name, r, H.g.error);
        CHECK(cpu_prep(cl, color) == 0, "%s: CPU_PREP after the split primitive", c->name);
        nv61_get_stats(NV, &st1);
        bad = frame_bad(at, &covered);
        CHECK(!gr->error[0] && gr->pixels == px + 1152 && covered == 1152 && !bad && gr->index_batches == 3 &&
              race.runs == 1 && gr->r[0x181c / 4] == idxreg && st1.owned_indices == st0.owned_indices + 3,
              "%s: split indexed primitive: model %s, %u pixels (+%u), %u wrong, %u batches, IDXBUF_OFFSET %08x "
              "(first %08x), %u owned", c->name, gr->error, gr->pixels, gr->pixels - px, bad, gr->index_batches,
              gr->r[0x181c / 4], idxreg, st1.owned_indices - st0.owned_indices);
    }
#undef M
    printf("%s indexed triangle through GEM_PUSHBUF: IDXBUF_OFFSET/FORMAT rewritten in the kernel's copy to the "
           "channel's index area (%08x/%08x), the batch's indices copied as the scan read them and its START rebased; "
           "the client's rewrite of its index buffer before the GPU's fetch changed nothing (1152 pixels); the same "
           "primitive split across two submissions fetched from the area %s\n", c->name, idxreg, fmtreg,
           failures == section ? "PASS" : "FAIL");
    H.g.gr3d = NULL;
    free(gr);
}

/* ---- round 5: libdrm_nouveau 2.4.110 on the real units ----------------------
 * Directive item 2: the client of tests/host/nv30_libdrm_client.c (libdrm's
 * libdrm_nouveau over gpuplat's personality) on a DRM file of the bound
 * module. Its display ioctl reaches this file as the CiukiOS transport does
 * (kioctl: one copy of the argument, the reply bytes back), its MAP/UNMAP
 * requests are the layer's MAP/UNMAP (round 7: map_offset, linuxdrm_map, the D2
 * amendment for VRAM objects). */
struct lhost {
    struct linuxdrm_file *f;
    struct gr3d *gr;
    struct nv40gm_gr3d_ctx gx;
    struct index_race race;
};
static int l_ioctl(void *ctx, uint32_t request, void *arg) { return kioctl(((struct lhost *)ctx)->f, request, arg); }
static void *l_map(void *ctx, uint64_t offset, uint64_t bytes) { return map_offset(((struct lhost *)ctx)->f, offset, bytes); }
static int l_unmap(void *ctx, void *address, uint64_t bytes) { (void)ctx; return unmap_address(address, bytes); }
static void l_channel(void *ctx, int chid, uint16_t *index_map)
{
    struct lhost *h = ctx;
    h->gx = (struct nv40gm_gr3d_ctx){&H.g, chid};
    gr3d_init(h->gr, h->gr->curie, &h->gx, nv40gm_gr3d_dma);
    h->race = (struct index_race){index_map, 4, 3, 0};
    h->gr->before_index_fetch = index_race;
    h->gr->before_index_arg = &h->race;
    H.g.gr3d = h->gr;
    H.g.gr3d_chid = chid;
}
static unsigned l_frame(void *ctx, uint64_t at, unsigned *covered) { (void)ctx; return frame_bad(at, covered); }

static void libdrm_client(const struct chip *c, uint64_t vram_available)
{
    struct lhost h = {0};
    struct nv30l_host host = {&h, l_ioctl, l_map, l_unmap, l_channel, l_frame};
    struct nv30l_result r;
    struct nv61_stats st0, st1;
    int section = failures;
    h.gr = calloc(1, sizeof(*h.gr));
    CHECK(h.gr && linuxdrm_open(DEV, 101, 1, &h.f) == 0, "%s: libdrm file", c->name);
    if (!h.gr || !h.f) {
        free(h.gr);
        return;
    }
    h.gr->curie = c->cls3d >= 0x4097;
    nv61_get_stats(NV, &st0);
    int ret = nv30l_run(&host, c->chipset, c->cls3d, &r);
    nv61_get_stats(NV, &st1);
    CHECK(ret == 0, "%s: libdrm client failed at line %d (%s) = %d", c->name, r.failed_line, r.failed ? r.failed : "",
          r.error);
    /* nouveau_drm_new: DRM 1.3.1 (nouveau_drm.c DRIVER_MAJOR/MINOR/PATCHLEVEL)
     * selects NVIF; nouveau_device_new's NV_DEVICE_V0_INFO and GETPARAMs. */
    CHECK(r.drm_version == 0x01000301 && r.nvif && r.chipset == c->chipset && r.vram_size == vram_available &&
          r.gart_size > 0, "%s: libdrm device: version %08x nvif %d chipset %02x vram %llx gart %llx", c->name,
          r.drm_version, r.nvif, r.chipset, (unsigned long long)r.vram_size, (unsigned long long)r.gart_size);
    CHECK(r.draw == 0 && r.wait == 0 && r.covered == 1152 && r.bad == 0 && h.gr->pixels >= 1152 &&
          !h.gr->error[0] && h.race.runs == 1 && h.gr->index_batches == 1 &&
          r.color_offset >= HEAP_FIRST && r.color_offset + 64 * 256 <= HEAP_FIRST + HEAP_BYTES,
          "%s: libdrm indexed triangle: kick %d wait %d, %u pixels covered, %u wrong, model %s, race %u, colour at "
          "0x%llx", c->name, r.draw, r.wait, r.covered, r.bad, h.gr->error, h.race.runs,
          (unsigned long long)r.color_offset);
    CHECK(st1.owned_indices == st0.owned_indices + 1 && st1.owned_programs == st0.owned_programs + 1,
          "%s: libdrm: %u index batches and %u programs from kernel copies", c->name,
          st1.owned_indices - st0.owned_indices, st1.owned_programs - st0.owned_programs);
    /* libdrm's nouveau_pushbuf_kick returns pushbuf_validate's result for an
     * immediate pushbuf and only prints a refused submission ("kernel
     * rejected pushbuf", pushbuf.c:340-345 and 787-788): the kernel's counter
     * shows the three refusals (scanout clear, the freed 3D object's
     * subchannel, its group's second bind), and the submission between them
     * was admitted. */
    CHECK(st1.refused_pushes == st0.refused_pushes + 3 && r.after == 0 && st1.verified_pushes > st0.verified_pushes,
          "%s: libdrm refusals: %u counted (want 3: scanout clear %d, freed object %d, rebind %d), next kick %d",
          c->name, st1.refused_pushes - st0.refused_pushes, r.hostile, r.freed, r.rebind, r.after);
    CHECK(r.maps >= 5 && r.maps == r.unmaps, "%s: libdrm MAP %u UNMAP %u", c->name, r.maps, r.unmaps);
    CHECK(linuxdrm_close(h.f) == 0, "%s: libdrm file close", c->name);
    H.g.gr3d = NULL;
    printf("%s libdrm_nouveau 2.4.110 (-m32, gpuplat personality) on the real units: DRM %u.%u.%u with NVIF, "
           "NV_DEVICE chipset %02x, channel %d, pushbuf, bufctx, 3D object and notifier, buffer objects mapped through "
           "the file's mmap, the 3D object created through NVIF (listed change 4), the indexed triangle with relocations kicked, verified and drawn (1152 pixels, index "
           "data and program from kernel copies), a scanout clear refused with the channel still usable, the 3D "
           "object deleted and created again through NVIF (subchannel unbound, group retired), teardown through "
           "libdrm %s\n", c->name, r.drm_version >> 24, (r.drm_version >> 8) & 0xffff,
           r.drm_version & 0xff, r.chipset, r.channel, failures == section ? "PASS" : "FAIL");
    free(h.gr);
}

#ifdef NV30_MESA
/* ---- round 7: Mesa 21.3.9 nv30 on the real units -----------------------------
 * Directive (round 7): the unmodified Mesa nv30 driver, the nouveau DRM
 * winsys and libdrm_nouveau inside the -m32 Gallium module
 * (test_nv30_port.py --mesa), driven through cm_* by
 * tests/host/nv30_mesa_client.c, on a DRM file of the bound module. The
 * display's requests: the Linux DRM ones to the file as the transport sends
 * them (kioctl); the personality's MAP/UNMAP through the layer's MAP with the
 * D2 amendment (map_offset); PRESENT as the adapter's CPU present runs it
 * (gpu-platform-complete.md 14.1, linuxdrm_ciuki_present_view): the
 * writers' wait (GEM_CPU_PREP), the object's kernel view (linuxdrm_bo_vmap),
 * every row inside it copied into the host's image. The channel Mesa's
 * winsys allocates (CHANNEL_ALLOC) drives the board model's 3D engine. */
#include "nv30_mesa_client.h"
#include "cg_drm.h"
struct mhost {
    struct linuxdrm_file *f;
    struct gr3d *gr;
    struct nv40gm_gr3d_ctx gx;
    int chid;
    uint32_t image[64 * 64];
    unsigned presents, width, height, present_errors;
};
static int m_ioctl(void *ctx, unsigned request, void *arg, size_t size)
{
    struct mhost *h = ctx;
    if (request == CG_DRM_IOCTL_MAP) {
        struct cg_drm_map *m = arg;
        if (size != sizeof(*m) || m->pad || !m->prot)
            return -EINVAL;
        void *va = map_offset(h->f, m->offset, m->bytes);
        if (!va)
            return -EFAULT;
        m->address = (uint32_t)(uintptr_t)va;
        return 0;
    }
    if (request == CG_DRM_IOCTL_UNMAP) {
        const struct cg_drm_unmap *u = arg;
        return size == sizeof(*u) ? unmap_address((void *)(uintptr_t)u->address, u->bytes) : -EINVAL;
    }
    if (request == CG_DRM_IOCTL_PRESENT) {
        const struct cg_drm_present *q = arg;
        struct linuxdrm_bo_view view;
        if (size != sizeof(*q) || q->cpp != 4 || !q->width || !q->height || q->width > 64 || q->height > 64 ||
            q->pitch < q->width * 4) {
            h->present_errors++;
            return -EINVAL;
        }
        struct drm_nouveau_gem_cpu_prep prep = { q->handle, 0 };   /* the writers' wait */
        int e = kioctl(h->f, IOC_GEM_CPU_PREP, &prep);
        if (!e)
            e = linuxdrm_bo_vmap(h->f, q->handle, &view);
        if (e) {
            h->present_errors++;
            return e;
        }
        if ((uint64_t)q->offset + (uint64_t)(q->height - 1) * q->pitch + q->width * 4u > view.bytes) {
            e = linuxdrm_bo_vunmap(h->f, &view);
            h->present_errors++;
            return e ? e : -EINVAL;
        }
        for (uint32_t y = 0; y < q->height; y++)
            memcpy(&h->image[y * 64], (const uint8_t *)view.pixels + q->offset + y * q->pitch, q->width * 4u);
        e = linuxdrm_bo_vunmap(h->f, &view);
        if (e) { h->present_errors++; return e; }
        h->presents++;
        h->width = q->width;
        h->height = q->height;
        return 0;
    }
    int e = kioctl(h->f, request, arg);
    if (!e && request == IOC_CHANNEL_ALLOC) {
        /* the winsys' channel (libdrm abi16.c abi16_chan_nv04): the 3D engine model follows it */
        h->chid = ((struct drm_nouveau_channel_alloc *)arg)->channel;
        h->gx = (struct nv40gm_gr3d_ctx){&H.g, h->chid};
        gr3d_init(h->gr, h->gr->curie, &h->gx, nv40gm_gr3d_dma);
        H.g.gr3d = h->gr;
        H.g.gr3d_chid = h->chid;
    }
    return e;
}
static const uint32_t *m_presented(void *ctx, unsigned *w, unsigned *hh, unsigned *pitch)
{
    struct mhost *h = ctx;
    *w = h->width; *hh = h->height; *pitch = 64;
    return h->presents ? h->image : NULL;
}

static void mesa_frame(const struct chip *c)
{
    struct mhost h = {0};
    struct nv30m_host host = {&h, m_ioctl, m_presented};
    struct nv30m_result r;
    struct nv61_stats st0, st1;
    int section = failures;
    unsigned frames = vram_frames;
    uint32_t fences = H.g.fences;
    h.gr = calloc(1, sizeof(*h.gr));
    h.chid = -1;
    CHECK(h.gr && linuxdrm_open(DEV, 102, 1, &h.f) == 0, "%s: Mesa file", c->name);
    if (!h.gr || !h.f) {
        free(h.gr);
        return;
    }
    h.gr->curie = c->cls3d >= 0x4097;
    nv61_get_stats(NV, &st0);
    int ret = nv30m_frame(&host, c->chipset, &r);
    nv61_get_stats(NV, &st1);
    char want[8];
    snprintf(want, sizeof(want), "NV%02X", c->chipset);
    CHECK(ret == 0, "%s: Mesa client failed at line %d (%s); model %s; gr3d %s", c->name, r.failed_line,
          r.failed ? r.failed : "", H.g.error, h.gr->error);
    CHECK(!strcmp(r.renderer, want) && !strcmp(r.vendor, "nouveau") && r.texture_units == 16,
          "%s: GL_RENDERER %s GL_VENDOR %s GL_MAX_TEXTURE_IMAGE_UNITS %u (upstream 16)", c->name, r.renderer, r.vendor,
          r.texture_units);
    CHECK(r.gl_error == 0 && r.swap == 0 && h.presents >= 1 && !h.present_errors && h.width == 64 && h.height == 64,
          "%s: GL error %x, swap %d, %u presents (%u refused) %ux%u", c->name, r.gl_error, r.swap, h.presents,
          h.present_errors, h.width, h.height);
    /* 64x64 = 4096 pixels: the 1152 the triangle covers (the frame of the
     * module test, tests/host/nv30_port_test.c frame_bad), the rest the clear
     * colour; the centroid mixes all three vertex colours. */
    CHECK(r.covered == 1152 && r.clear_pixels == 4096 - 1152, "%s: presented frame: %u covered, %u clear", c->name,
          r.covered, r.clear_pixels);
    CHECK(((r.centroid >> 16) & 0xff) > 0x30 && ((r.centroid >> 8) & 0xff) > 0x30 && (r.centroid & 0xff) > 0x30,
          "%s: centroid colour %08x", c->name, r.centroid);
    CHECK(h.chid >= 0 && h.gr->triangles >= 1 && !h.gr->error[0] && !H.g.error[0], "%s: model: channel %d, %u "
          "triangles, gr3d %s, board %s", c->name, h.chid, h.gr->triangles, h.gr->error, H.g.error);
    CHECK(H.g.fences > fences, "%s: no FENCE_VALUE reached the notifier", c->name);
    CHECK(st1.verified_pushes > st0.verified_pushes && st1.refused_pushes == st0.refused_pushes,
          "%s: Mesa's submissions: %u verified, %u refused", c->name, st1.verified_pushes - st0.verified_pushes,
          st1.refused_pushes - st0.refused_pushes);
    CHECK(r.maps >= 1 && r.maps == r.unmaps, "%s: Mesa MAP %u UNMAP %u", c->name, r.maps, r.unmaps);
    CHECK(!unmap_file(h.f) && linuxdrm_close(h.f) == 0, "%s: Mesa file close", c->name);
    H.g.gr3d = NULL;
    printf("%s Mesa 21.3.9 nv30 (-m32 Gallium module) on the real units: GL_RENDERER %s, %u texture image units, the "
           "frame (clear, Gouraud "
           "triangle, depth test) drawn by the board model through nouveau_gem_ioctl_pushbuf with the verifier "
           "(%u verified submissions, %u fences), %u MAP/%u UNMAP through the layer's MAP (%u VRAM frames through "
           "BAR1), cm_swap presented through the object's kernel view: %u pixels covered, centroid %06x %s\n", c->name,
           r.renderer, r.texture_units, st1.verified_pushes - st0.verified_pushes, H.g.fences - fences, r.maps, r.unmaps,
           vram_frames - frames, r.covered, r.centroid & 0xffffffu, failures == section ? "PASS" : "FAIL");
    free(h.gr);
}
#endif

static unsigned log_count(const char *needle)
{
    unsigned n = 0;
    for (const char *p = logbuf; (p = strstr(p, needle)); p++)
        n++;
    return n;
}

/* A submission of the client's push object alone. */
static int push_only(struct client *cl, uint32_t words)
{
    struct drm_nouveau_gem_pushbuf_bo b = { .handle = cl->push_handle, .read_domains = cl->push_domain,
                                            .valid_domains = cl->push_domain };
    return pushbuf(cl, words, &b, 1, NULL, 0);
}

/* Hostile submissions on the live channel (after the triangle bound the 3D
 * object): each is refused with the verifier's rule or the range check,
 * recorded, nothing reaches the GPU, the owner's VRAM below the heap stays
 * as it was; an ordinary submission afterwards still runs. */
static void hostile(struct client *cl, const struct chip *c)
{
    int section = failures;
    uint32_t *w = cl->push, n;
    struct nv61_stats st0, st1;
    static const uint8_t canary = 0x5a;
    memset(vram, canary, HEAP_FIRST);
    nv61_get_stats(NV, &st0);
    unsigned records = log_count("pushbuf refused"), nlog = H.g.nlog;
#define M(subc, mthd, cnt) (w[n++] = (uint32_t)(cnt) << 18 | (uint32_t)(subc) << 13 | (mthd))
    /* a) a clear into the owner's scanout at VRAM 0 (no buffer of the submission there) */
    n = 0;
    M(7, 0x0194, 1); w[n++] = 0xbeef0201;
    M(7, 0x0210, 1); w[n++] = 0;
    M(7, 0x1d94, 1); w[n++] = 0xf0;
    int ra = push_only(cl, n);
    /* b) the reference counter the kernel's fences read (nv10_fence.c) */
    n = 0;
    M(0, 0x0050, 1); w[n++] = 0x7fffffff;
    int rb = push_only(cl, n);
    /* c) a jump inside the range */
    n = 0;
    w[n++] = 0x20000000u;
    int rc = push_only(cl, n);
    /* d) binding an object this channel did not create through GROBJ_ALLOC */
    n = 0;
    M(5, 0x0000, 1); w[n++] = 0xdead0001;
    int rd = push_only(cl, n);
    /* e) a range outside its object (refused before any copy) */
    struct drm_nouveau_gem_pushbuf_bo b = { .handle = cl->push_handle, .read_domains = cl->push_domain,
                                            .valid_domains = cl->push_domain };
    struct drm_nouveau_gem_pushbuf_push pr = { 0, 0, 65536 - 4, 16 };
    struct drm_nouveau_gem_pushbuf req = { .channel = (uint32_t)cl->chan, .nr_buffers = 1,
                                           .buffers = (uint64_t)(uintptr_t)&b, .nr_push = 1,
                                           .push = (uint64_t)(uintptr_t)&pr };
    int re = kioctl(cl->f, IOC_GEM_PUSHBUF, &req);
    nv61_get_stats(NV, &st1);
    CHECK(ra == -EACCES && rb == -EACCES && rc == -EACCES && rd == -EACCES && re == -EINVAL,
          "%s: hostile submissions returned %d %d %d %d %d", c->name, ra, rb, rc, rd, re);
    CHECK(st1.refused_pushes == st0.refused_pushes + 5 && log_count("pushbuf refused") == records + 5,
          "%s: %u refusals, %u records", c->name, st1.refused_pushes - st0.refused_pushes,
          log_count("pushbuf refused") - records);
    CHECK(H.g.nlog == nlog, "%s: %u methods of a refused submission reached PGRAPH", c->name, H.g.nlog - nlog);
    unsigned changed = 0;
    for (uint32_t i = 0; i < HEAP_FIRST; i++)
        changed += vram[i] != canary;
    CHECK(!changed, "%s: %u bytes of the owner's VRAM changed", c->name, changed);
    n = 0;
    M(7, 0x0324, 1); w[n++] = 0x01010101;
    CHECK(push_only(cl, n) == 0 && H.g.nlog == nlog + 1, "%s: ordinary submission after the refusals", c->name);
#undef M
    printf("%s hostile submissions: scanout clear, reference counter, jump, foreign object bind, range outside its "
           "object: refused and recorded, nothing reached the GPU, owner VRAM unchanged, the channel still works "
           "%s\n", c->name, failures == section ? "PASS" : "FAIL");
}

/* Round 4 review: placement and object lifetimes as the kernel records
 * them, not as the client describes them.
 * f) validate_list keeps the client's presumed domain when the offset is
 *    right and one of its bits matches (nouveau_gem.c:561-566): a VRAM
 *    object given as VRAM|GART stays a VRAM object for the verifier, so a
 *    clear through the GART DMA object at its offset is refused.
 * g) DMA_FENCE named the client's notifier; PFIFO resolved the handle to the
 *    instance, which the channel's context keeps after GPUOBJ_FREE: with a
 *    new notifier under the same handle a fence through the old slot is
 *    refused (listed change 2 told the verifier) until DMA_FENCE is sent
 *    again.
 * h) GPUOBJ_FREE of the 3D object retires the group: the same handle and
 *    class created again cannot be bound on the channel. */
static void objects_freed(struct client *cl, const struct chip *c)
{
    int section = failures;
    uint32_t *w = cl->push, n, vb = 0;
    uint64_t voff = 0;
    unsigned nlog;
    struct nv61_stats st0, st1;
    unsigned lies = log_count("COLOR0 outside its buffer"), fences = log_count("fence outside its notifier"),
             seconds = log_count("a second 3D object on the channel");
    nv61_get_stats(NV, &st0);
#define M(subc, mthd, cnt) (w[n++] = (uint32_t)(cnt) << 18 | (uint32_t)(subc) << 13 | (mthd))
    CHECK(gem_new(cl, 64 * 256, NOUVEAU_GEM_DOMAIN_VRAM, &vb, &voff) == 0, "%s: VRAM object", c->name);
    struct drm_nouveau_gem_pushbuf_bo bos[2] = {
        { .handle = cl->push_handle, .read_domains = cl->push_domain, .valid_domains = cl->push_domain },
        { .handle = vb, .write_domains = NOUVEAU_GEM_DOMAIN_VRAM, .valid_domains = NOUVEAU_GEM_DOMAIN_VRAM,
          .presumed = { .valid = 1, .domain = NOUVEAU_GEM_DOMAIN_VRAM | NOUVEAU_GEM_DOMAIN_GART, .offset = voff } },
    };
    nlog = H.g.nlog;
    n = 0;
    M(7, 0x0194, 1); w[n++] = 0xbeef0202;         /* DMA_COLOR0: the channel's GART object */
    M(7, 0x0210, 1); w[n++] = (uint32_t)voff;     /* COLOR0_OFFSET: the VRAM object's offset */
    M(7, 0x1d94, 1); w[n++] = 0xf0;
    int rf = pushbuf(cl, n, bos, 2, NULL, 0);
    CHECK(rf == -EACCES && H.g.nlog == nlog && log_count("COLOR0 outside its buffer") == lies + 1,
          "%s: VRAM object presented as VRAM|GART: %d, %u methods reached PGRAPH", c->name, rf, H.g.nlog - nlog);
    n = 0;
    M(7, 0x0194, 1); w[n++] = 0xbeef0201;         /* back to the VRAM object for the channel */
    CHECK(push_only(cl, n) == 0, "%s: DMA_COLOR0 restored", c->name);

    n = 0;
    M(7, 0x01a4, 1); w[n++] = 0xbeef0301;         /* DMA_FENCE: the client's notifier */
    M(7, 0x1d6c, 2); w[n++] = 0; w[n++] = 1;      /* FENCE_OFFSET, FENCE_VALUE */
    CHECK(push_only(cl, n) == 0, "%s: fence into the notifier", c->name);
    struct drm_nouveau_gpuobj_free fr = { cl->chan, 0xbeef0301 };
    CHECK(kioctl(cl->f, IOC_GPUOBJ_FREE, &fr) == 0, "%s: GPUOBJ_FREE notifier", c->name);
    struct drm_nouveau_notifierobj_alloc na = { (uint32_t)cl->chan, 0xbeef0301, 32, 0 };
    CHECK(kioctl(cl->f, IOC_NOTIFIEROBJ_ALLOC, &na) == 0, "%s: notifier again", c->name);
    nlog = H.g.nlog;
    n = 0;
    M(7, 0x1d70, 1); w[n++] = 2;                  /* FENCE_VALUE through the old slot */
    int rg = push_only(cl, n);
    CHECK(rg == -EACCES && H.g.nlog == nlog && log_count("fence outside its notifier") == fences + 1,
          "%s: fence through a freed notifier's slot: %d", c->name, rg);
    n = 0;
    M(7, 0x01a4, 1); w[n++] = 0xbeef0301;
    M(7, 0x1d70, 1); w[n++] = 3;
    CHECK(push_only(cl, n) == 0, "%s: fence after DMA_FENCE again", c->name);

    struct drm_nouveau_gpuobj_free f3 = { cl->chan, 0xbeef3097 };
    CHECK(kioctl(cl->f, IOC_GPUOBJ_FREE, &f3) == 0, "%s: GPUOBJ_FREE 3D", c->name);
    struct drm_nouveau_grobj_alloc go = { cl->chan, 0xbeef3097, (int)c->cls3d };
    CHECK(kioctl(cl->f, IOC_GROBJ_ALLOC, &go) == 0, "%s: 3D object again", c->name);
    nlog = H.g.nlog;
    n = 0;
    M(7, 0x0000, 1); w[n++] = 0xbeef3097;
    int rh = push_only(cl, n);
    CHECK(rh == -EACCES && H.g.nlog == nlog && log_count("a second 3D object on the channel") == seconds + 1,
          "%s: 3D object bound again after GPUOBJ_FREE: %d", c->name, rh);
#undef M
    nv61_get_stats(NV, &st1);
    CHECK(st1.refused_pushes == st0.refused_pushes + 3, "%s: %u refusals", c->name,
          st1.refused_pushes - st0.refused_pushes);
    printf("%s object lifetimes: placement from TTM (a VRAM object given as VRAM|GART refused through GART), a "
           "freed notifier's DMA slot refused until named again, a freed 3D object's group retired %s\n", c->name,
           failures == section ? "PASS" : "FAIL");
}

/* The kernel's ring wraps (nouveau_dma.c nouveau_dma_wait: JMP to the
 * start) under a stream of small verified submissions, and two channels of
 * the same client interleave with RAMFC save/restore. */
static void ring_and_channels(struct client *cl, const struct chip *c)
{
    int section = failures;
    uint32_t jumps = H.g.jumps, nlog = H.g.nlog, bad = 0, i;
    for (i = 0; i < 4600 && !bad; i++) {
        cl->push[0] = 1u << 18 | 7u << 13 | 0x0324;
        cl->push[1] = i;
        bad += push_only(cl, 2) != 0;
    }
    CHECK(!bad && H.g.jumps > jumps, "%s: %u failed submissions, %u ring JMPs", c->name, bad, H.g.jumps - jumps);
    for (i = 0; i < 4600 && nlog + i < NV40GM_LOG && !bad; i++)
        bad += H.g.log[nlog + i].mthd != 0x0324 || H.g.log[nlog + i].data != i || (int)H.g.log[nlog + i].chid != cl->chan;
    CHECK(!bad && H.g.nlog == nlog + 4600, "%s: ring order (%u methods)", c->name, H.g.nlog - nlog);
    printf("%s ring: 4600 verified submissions, kernel ring wrapped %u times, every method once and in order %s\n",
           c->name, H.g.jumps - jumps, failures == section ? "PASS" : "FAIL");
    section = failures;

    struct client c2 = *cl;
    struct drm_nouveau_channel_alloc ca = { .fb_ctxdma_handle = 0xbeef0201, .tt_ctxdma_handle = 0xbeef0202 };
    CHECK(kioctl(cl->f, IOC_CHANNEL_ALLOC, &ca) == 0 && ca.channel != cl->chan, "%s: second channel", c->name);
    c2.chan = ca.channel;
    struct drm_nouveau_grobj_alloc go = { c2.chan, 0xbeef3097, (int)c->cls3d };
    CHECK(kioctl(cl->f, IOC_GROBJ_ALLOC, &go) == 0, "%s: 3D object on the second channel", c->name);
    nlog = H.g.nlog;
    for (unsigned round = 0; round < 4; round++)
        for (unsigned which = 0; which < 2; which++) {
            struct client *x = which ? &c2 : cl;
            uint32_t n = 0;
            if (round == 0 && which == 1) {
                x->push[n++] = 1u << 18 | 7u << 13 | 0x0000;
                x->push[n++] = 0xbeef3097;
            }
            x->push[n++] = 1u << 18 | 7u << 13 | 0x0324;
            x->push[n++] = (which ? 0xb0000000u : 0xa0000000u) | round;
            bad += push_only(x, n) != 0;
        }
    unsigned seen = 0;
    for (i = nlog; i < H.g.nlog; i++) {
        unsigned k = seen;
        uint32_t want = ((k % 2) ? 0xb0000000u : 0xa0000000u) | (k / 2);
        if (H.g.log[i].mthd != 0x0324)
            continue;
        bad += H.g.log[i].data != want || (int)H.g.log[i].chid != ((k % 2) ? c2.chan : cl->chan);
        seen++;
    }
    CHECK(!bad && seen == 8 && H.g.errors == 0, "%s: interleaved channels (%u seen, %u bad, %s)", c->name, seen, bad,
          H.g.error);
    struct drm_nouveau_channel_free cf = { c2.chan };
    CHECK(kioctl(cl->f, IOC_CHANNEL_FREE, &cf) == 0, "%s: second channel free", c->name);
    printf("%s channels: two channels of one client, 8 interleaved verified submissions with RAMFC save/restore, "
           "the second freed with its verifier state %s\n", c->name, failures == section ? "PASS" : "FAIL");
}

/* ---- round 5: the DOS hand-off (directive item 4; design section 17.3) -----
 * The module's half of the owner-stop/restore contract that nv2d's stop runs
 * through nouveau61_platform.c nv2d_nv61_owner_stop (port_down): while a
 * client is open the module cannot be unbound (nv61_unbind -EBUSY, nothing
 * changed, the module keeps working); once the render3d service has closed
 * the client's DRM file (nouveau_drm_postclose idles and frees its channel)
 * nouveau_drm_remove releases everything; the "DOS session" then overwrites
 * all of VRAM and the instance memory (a VBE mode set or a DOS program may
 * write any VRAM below its frame size, the VBIOS may reprogram the board);
 * the restore is a fresh bind in the new generation, which must draw
 * correctly with nothing of the old generation reused. */
static int quick_clear_bo(struct client *cl, const struct chip *c, uint32_t value, uint32_t *object);
static int quick_clear(struct client *cl, const struct chip *c, uint32_t value)
{ return quick_clear_bo(cl, c, value, NULL); }
/* `object`: the cleared VRAM object stays the caller's (round A6). */
static int quick_clear_bo(struct client *cl, const struct chip *c, uint32_t value, uint32_t *object)
{
    struct gr3d *gr = calloc(1, sizeof(*gr));
    struct nv40gm_gr3d_ctx gx = {&H.g, cl->chan};
    uint32_t color = 0, *w = cl->push, n = 0, bad = 0;
    uint64_t at = 0;
    int r;
    if (!gr)
        return -1;
    gr3d_init(gr, c->cls3d >= 0x4097, &gx, nv40gm_gr3d_dma);
    H.g.gr3d = gr;
    H.g.gr3d_chid = cl->chan;
    r = gem_new(cl, 64 * 256, NOUVEAU_GEM_DOMAIN_VRAM, &color, NULL);
    struct drm_nouveau_gem_pushbuf_bo bos[2] = {
        { .handle = cl->push_handle, .read_domains = cl->push_domain, .valid_domains = cl->push_domain },
        { .handle = color, .write_domains = NOUVEAU_GEM_DOMAIN_VRAM, .valid_domains = NOUVEAU_GEM_DOMAIN_VRAM } };
    struct drm_nouveau_gem_pushbuf_reloc rel = {0};
    w[n++] = 1u << 18 | 7u << 13 | 0x0000; w[n++] = 0xbeef3097;
    w[n++] = 1u << 18 | 7u << 13 | 0x0194; w[n++] = 0xbeef0201;
    w[n++] = 3u << 18 | 7u << 13 | 0x0200; w[n++] = 64u << 16; w[n++] = 64u << 16; w[n++] = 0x148;
    w[n++] = 1u << 18 | 7u << 13 | 0x020c; w[n++] = c->cls3d >= 0x4097 ? 256u : 256u << 16 | 256u;
    w[n++] = 1u << 18 | 7u << 13 | 0x0210;
    rel = (struct drm_nouveau_gem_pushbuf_reloc){ .reloc_bo_index = 0, .reloc_bo_offset = n * 4, .bo_index = 1,
                                                  .flags = NOUVEAU_GEM_RELOC_LOW };
    w[n++] = 0;
    w[n++] = 1u << 18 | 7u << 13 | 0x0220; w[n++] = 1;
    w[n++] = 1u << 18 | 7u << 13 | 0x0324; w[n++] = 0x01010101;
    w[n++] = 1u << 18 | 7u << 13 | 0x1d90; w[n++] = value;
    w[n++] = 1u << 18 | 7u << 13 | 0x1d94; w[n++] = 0xf0;
    if (!r)
        r = pushbuf(cl, n, bos, 2, &rel, 1);
    if (!r)
        r = cpu_prep(cl, color);
    at = bos[1].presumed.offset;
    for (uint32_t i = 0; !r && i < 64 * 64 && at + 64 * 256 <= VRAM; i++) {
        uint32_t v;
        memcpy(&v, vram + at + i * 4, 4);
        bad += v != value;
    }
    if (!r && (gr->clears != 1 || bad || gr->error[0]))
        r = -1;
    H.g.gr3d = NULL;
    free(gr);
    if (object) *object = color;
    return r;
}

static void test_dos_handoff(const struct chip *c)
{
    struct nv61_io io = make_io();
    struct nv61_config cfg = make_config(c);
    struct linuxdrm_owner o = make_owner(c, HEAP_FIRST, HEAP_BYTES);
    struct nv61 *nv = NULL;
    struct client cl;
    long before = mallocs;
    int section = failures, ret;

    CHECK(board_up(c, ROM_PROM) == 0, "model");
    for (int generation = 0; generation < 2; generation++) {
        /* round 8: the new generation's owner names only BAR0 for clients
         * (the layer's vram_frame narrowed by client_bars): BAR1 frames of
         * the heap are refused while GART still maps */
        o.client_bars = generation ? 1u << 0 : 1u << 1;
        ret = nv61_bind(&io, &cfg, &o, &nv);
        CHECK(ret == 0 && nv, "%s: DOS hand-off: bind of generation %d = %d", c->name, generation, ret);
        if (!nv)
            break;
        DEV = nv61_device(nv);
        NV = nv;
        CHECK(!H.g.error[0], "%s: DOS hand-off: generation %d: bind left the model in error: %s", c->name, generation,
              H.g.error);
        if (client_open(&cl, c)) {
            nv61_unbind(nv);
            break;
        }
        struct drm_nouveau_grobj_alloc go = { cl.chan, 0xbeef3097, (int)c->cls3d };
        CHECK(kioctl(cl.f, IOC_GROBJ_ALLOC, &go) == 0, "%s: GROBJ 3D", c->name);
        CHECK(quick_clear(&cl, c, generation ? 0xff445566u : 0xff112233u) == 0,
              "%s: DOS hand-off: clear in generation %d (%s)", c->name, generation, H.g.error);
        vram_map(&cl, c, generation);
        if (!generation) {
            /* the owner stop with a client still open: refused, nothing changed */
            CHECK(nv61_unbind(nv) == -EBUSY && nv61_smoke(nv) == 0 && quick_clear(&cl, c, 0xff778899u) == 0,
                  "%s: DOS hand-off: unbind with an open client not refused, or the module changed", c->name);
        }
        /* the render3d service closes its clients, then nouveau_drm_remove */
        client_close(&cl, c);
        unmap_all();
        ret = nv61_unbind(nv);
        CHECK(ret == 0, "%s: DOS hand-off: unbind after the clients closed = %d", c->name, ret);
        CHECK(iom.live == 0 && iom.refused == 0, "%s: DOS hand-off: %u BAR1 io maps left (%u refused)", c->name,
              iom.live, iom.refused);
        nv = NULL;
        DEV = NULL;
        NV = NULL;
        /* every channel the module ran has executed what was queued: the 2D
         * owner's stop (engine.c pfifo_off) then finds nothing in flight */
        CHECK(!H.g.error[0] && H.g.errors == 0 && H.g.regs[0x3240 / 4] == H.g.regs[0x3244 / 4],
              "%s: DOS hand-off: generation %d: model %s, PUT %08x GET %08x", c->name, generation, H.g.error,
              H.g.regs[0x3240 / 4], H.g.regs[0x3244 / 4]);
        if (!generation) {
            /* the DOS session: VBE modes, DOS programs and the VBIOS write
             * VRAM and the instance memory at will */
            memset(vram, 0xa5, VRAM);
            memset(H.g.ramin, 0x5a, NV40GM_BAR2_BYTES);
        }
    }
    CHECK(mallocs - before == 0 && runs_live == 0 && vmaps_live == 0, "%s: DOS hand-off: %ld allocations, %u runs, "
          "%u vmaps left", c->name, mallocs - before, runs_live, vmaps_live);
    printf("%s DOS hand-off: unbind refused while a client is open (module unchanged), released after the "
           "client's close, VRAM and instance memory overwritten by the session, a fresh bind in the new "
           "generation draws correctly %s\n", c->name, failures == section ? "PASS" : "FAIL");
    board_down();
}

/* fx-nvops round A6 (directive "Round A6"; design section 33): Stand by of
 * the bound module with nouveau's own dev_pm_ops (nv61_suspend/nv61_resume,
 * nouveau_drm.c:960-1005 nouveau_pmops_suspend/_resume around
 * nouveau_do_suspend/_resume), on a board with a PCI PM capability: the
 * owner holds the layer device, nouveau suspends (display, VRAM evicted by
 * TTM, channels idle, fences, the nvkm tree, instance memory saved), the
 * function is saved, its bus mastering off, and enters D3hot through the
 * owner's power_ready; Stand by then takes the board's whole context
 * (power_loss). Resume: D0 (the internal reset clears the command
 * register), the configuration restored, the dispatch resumed, nouveau
 * resumed (devinit re-POST, instance memory reloaded, fences, VBIOS init,
 * display). A client's VRAM object comes back with its contents (TTM's
 * evicted copy), the kernel channel fences and the 3D engine clears again.
 * Then: a suspend whose boundary is refused (nouveau running again in D0,
 * nothing lost), and a function without a PM capability, which sleeps in
 * D0 as on Linux (power_ready asked without a PMCSR write). */
static void power_cycle_checks(const struct chip *c, struct nv61 *nv, struct linuxdrm_file *f, const char *what)
{
    CHECK(nv61_smoke(nv) == -EBUSY && nv61_poll(nv) == -EBUSY && nv61_suspend(nv) == -EBUSY &&
          nv61_unbind(nv) == -EBUSY, "%s: %s: the module answered in system sleep", c->name, what);
    void *pin = NULL;
    CHECK(nv61_cpu_reach(nv, f, 1, &pin) == -EBUSY && !pin, "%s: %s: CPU reach in system sleep", c->name, what);
    /* the refusal comes before the lookup: NV3x registers no hwmon file */
    struct nv61_attribute a = {.id = 1};
    char value[48];
    (void)nv61_attribute_next(nv, 0, &a);
    CHECK(nv61_attribute_read(nv, a.id, value, sizeof(value)) == -EBUSY, "%s: %s: a sensor read in system sleep",
          c->name, what);
    CHECK(linuxdrm_irq_suspended(DEV) == pmt.irq_suspended && linuxdrm_device_held(DEV),
          "%s: %s: dispatch suspended %d (at D3hot %d), held %d", c->name, what, linuxdrm_irq_suspended(DEV),
          pmt.irq_suspended, linuxdrm_device_held(DEV));
}

/* The owner's hold revokes every client mapping (linuxdrm map.c
 * ldrm_revoke_mappings); the client's next access faults it in again, here
 * a new MAP of the push object. */
static int remap_push(struct client *cl)
{
    unmap_address(cl->push, 65536);
    cl->push = map_bo(cl->f, cl->push_handle, 65536);
    return cl->push ? 0 : -1;
}

static void test_power(const struct chip *c)
{
    struct nv61_io io = make_io();
    struct nv61_config cfg = make_config(c);
    struct linuxdrm_owner o = make_owner(c, HEAP_FIRST, HEAP_BYTES);
    struct nv61 *nv = NULL;
    struct nv61_stats st;
    struct client cl;
    long before = mallocs;
    int section = failures, ret;
    uint32_t object = 0;

    /* shadowrom.c:51: no PROM on the NV4x IGPs (chipset >= 0x4c); their
     * VBIOS is the system BIOS's shadow, the platform's io->rom. */
    CHECK(board_up(c, c->chipset >= 0x4c ? ROM_PLATFORM : ROM_PROM) == 0, "model");
    H.pm_cap = 1;
    memset(&pmt, 0, sizeof(pmt));
    ret = nv61_bind(&io, &cfg, &o, &nv);
    CHECK(ret == 0 && nv, "%s: power: bind = %d", c->name, ret);
    if (!nv) { board_down(); return; }
    DEV = nv61_device(nv);
    NV = nv;
    CHECK(nv61_resume(nv) == -EINVAL, "%s: power: resume outside a sleep", c->name);
    if (client_open(&cl, c)) {
        nv61_unbind(nv);
        board_down();
        return;
    }
    struct drm_nouveau_grobj_alloc go = { cl.chan, 0xbeef3097, (int)c->cls3d };
    CHECK(kioctl(cl.f, IOC_GROBJ_ALLOC, &go) == 0, "%s: GROBJ 3D", c->name);
    CHECK(quick_clear_bo(&cl, c, 0xff2468acu, &object) == 0 && object, "%s: power: clear before (%s)", c->name,
          H.g.error);

    /* 1. Stand by and resume with the board's context lost */
    unsigned revoked = revocations, losses = power_losses, d3 = H.pm_d3_entries, d0 = H.pm_d0_entries;
    ret = linuxdrm_device_hold_views(DEV, 1);
    CHECK(ret == -EBUSY, "%s: power: hold with a wrong view count = %d", c->name, ret);
    ret = linuxdrm_device_hold_views(DEV, 0);
    CHECK(ret == 0 && revocations > revoked, "%s: power: hold = %d (%u client mappings revoked)", c->name, ret,
          revocations - revoked);
    H.pm_loss = 1;
    ret = nv61_suspend(nv);
    CHECK(ret == 0 && pmt.d3 == 1 && pmt.held && !(pmt.command & 4) && (pmt.pmcsr & 3) == 0,
          "%s: power: suspend = %d, power_ready D3hot %u times (held %d, command %04x, PMCSR %04x)", c->name, ret,
          pmt.d3, pmt.held, pmt.command, pmt.pmcsr);
    CHECK((H.pmcsr & 3) == 3 && H.pm_d3_entries == d3 + 1 && !(H.config_command & 4),
          "%s: power: the function is not in D3hot (PMCSR %04x, command %04x)", c->name, H.pmcsr, H.config_command);
    power_cycle_checks(c, nv, cl.f, "D3hot");
    ret = nv61_resume(nv);
    CHECK(ret == 0 && pmt.d0 == 1 && (pmt.pmcsr & 3) == 3 && H.pm_d0_entries == d0 + 1 && power_losses == losses + 1,
          "%s: power: resume = %d, power_ready D0 %u times (PMCSR at the proof %04x), %u D0 entries, %u losses",
          c->name, ret, pmt.d0, pmt.pmcsr, H.pm_d0_entries - d0, power_losses - losses);
    H.pm_loss = 0;
    CHECK((H.pmcsr & 3) == 0 && (H.config_command & 6) == 6 && !linuxdrm_irq_suspended(DEV),
          "%s: power: after resume PMCSR %04x command %04x (memory and bus master), dispatch suspended %d",
          c->name, H.pmcsr, H.config_command, linuxdrm_irq_suspended(DEV));
    CHECK(linuxdrm_device_release(DEV) == 0, "%s: power: release", c->name);
    CHECK(H.d3_accesses == 0 && !H.g.error[0], "%s: power: %u BAR accesses in D3hot, model: %s", c->name,
          H.d3_accesses, H.g.error);
    CHECK(nv61_smoke(nv) == 0, "%s: power: fence round trip after resume (%s)", c->name, H.g.error);
    /* The object's contents come back from TTM's evicted copy when a push
     * names it again (validated into VRAM: nouveau_gem.c validate_list). */
    CHECK(remap_push(&cl) == 0, "%s: power: the push object maps again after resume", c->name);
    if (cl.push) {
        struct drm_nouveau_gem_pushbuf_bo bos[2] = {
            { .handle = cl.push_handle, .read_domains = cl.push_domain, .valid_domains = cl.push_domain },
            { .handle = object, .read_domains = NOUVEAU_GEM_DOMAIN_VRAM, .valid_domains = NOUVEAU_GEM_DOMAIN_VRAM } };
        bos[1].presumed.offset = ~0ull;
        ret = pushbuf(&cl, 0, bos, 2, NULL, 0);
        if (!ret) ret = cpu_prep(&cl, object);
        uint64_t at = bos[1].presumed.offset;
        unsigned bad = 0;
        for (uint32_t i = 0; !ret && at + 64 * 256 <= VRAM && i < 64 * 64; i++) {
            uint32_t v;
            memcpy(&v, vram + at + i * 4, 4);
            bad += v != 0xff2468acu;
        }
        CHECK(ret == 0 && at + 64 * 256 <= VRAM && !bad, "%s: power: the evicted object came back with %u wrong "
              "pixels at %llx (%d)", c->name, bad, (unsigned long long)at, ret);
        CHECK(quick_clear(&cl, c, 0xff13579bu) == 0, "%s: power: 3D clear after resume (%s)", c->name, H.g.error);
    }
    nv61_get_stats(nv, &st);
    CHECK(st.pm_suspends == 1 && st.pm_resumes == 1 && !st.pm_refusals && !st.pm_resume_failures,
          "%s: power: stats %u/%u/%u/%u", c->name, st.pm_suspends, st.pm_resumes, st.pm_refusals,
          st.pm_resume_failures);

    /* 2. The owner's boundary refused: nouveau resumed in D0, nothing lost */
    memset(&pmt, 0, sizeof(pmt));
    pmt.refuse = 1;
    d3 = H.pm_d3_entries;
    CHECK(linuxdrm_device_hold_views(DEV, 0) == 0, "%s: power: hold (refusal)", c->name);
    ret = nv61_suspend(nv);
    CHECK(ret == -EBUSY && pmt.d3 == 1 && H.pm_d3_entries == d3 && (H.pmcsr & 3) == 0,
          "%s: power: refused boundary: suspend = %d, power_ready %u, PMCSR %04x", c->name, ret, pmt.d3, H.pmcsr);
    CHECK(!linuxdrm_irq_suspended(DEV) && linuxdrm_device_release(DEV) == 0, "%s: power: refusal left the dispatch "
          "suspended or the hold unreleasable", c->name);
    pmt.refuse = 0;
    CHECK(remap_push(&cl) == 0 && nv61_smoke(nv) == 0 && quick_clear(&cl, c, 0xff998877u) == 0,
          "%s: power: the module does not run after the refused suspend (%s)", c->name, H.g.error);
    nv61_get_stats(nv, &st);
    CHECK(st.pm_refusals == 1 && st.pm_suspends == 1, "%s: power: refusal not counted", c->name);

    /* 3. No PM capability: the function sleeps in D0, as on Linux */
    memset(&pmt, 0, sizeof(pmt));
    H.pm_cap = 0;
    d3 = H.pm_d3_entries;
    d0 = H.pm_d0_entries;
    CHECK(linuxdrm_device_hold_views(DEV, 0) == 0, "%s: power: hold (no PM capability)", c->name);
    ret = nv61_suspend(nv);
    CHECK(ret == 0 && pmt.d3 == 1 && pmt.held && H.pm_d3_entries == d3,
          "%s: power: no PM capability: suspend = %d, power_ready %u", c->name, ret, pmt.d3);
    power_cycle_checks(c, nv, cl.f, "D0 sleep");
    power_loss();                     /* S3 takes the board's power all the same */
    H.config_command = 0;             /* and the platform resets the function */
    ret = nv61_resume(nv);
    CHECK(ret == 0 && pmt.d0 == 1 && H.pm_d0_entries == d0 && (H.config_command & 6) == 6 &&
          !linuxdrm_irq_suspended(DEV), "%s: power: no PM capability: resume = %d, power_ready D0 %u, command %04x",
          c->name, ret, pmt.d0, H.config_command);
    CHECK(linuxdrm_device_release(DEV) == 0 && remap_push(&cl) == 0 && nv61_smoke(nv) == 0 &&
          quick_clear(&cl, c, 0xff112244u) == 0,
          "%s: power: no PM capability: the module does not run after resume (%s)", c->name, H.g.error);
    H.pm_cap = 1;

    struct drm_gem_close gc = { .handle = object };
    CHECK(kioctl(cl.f, DRM_IOCTL_GEM_CLOSE, &gc) == 0, "%s: power: GEM_CLOSE", c->name);
    client_close(&cl, c);
    unmap_all();
    ret = nv61_unbind(nv);
    CHECK(ret == 0 && iom.live == 0, "%s: power: unbind = %d, %u io maps", c->name, ret, iom.live);
    nv = NULL;
    DEV = NULL;
    NV = NULL;
    CHECK(H.d3_accesses == 0 && !H.g.error[0] && H.g.errors == 0, "%s: power: model %s (%u D3hot accesses)",
          c->name, H.g.error, H.d3_accesses);
    CHECK(mallocs - before == 0 && runs_live == 0 && vmaps_live == 0, "%s: power: %ld allocations, %u runs, "
          "%u vmaps left", c->name, mallocs - before, runs_live, vmaps_live);
    printf("%s Stand by: hold, nouveau_pmops_suspend to D3hot through the owner's proof, context lost, "
           "nouveau_pmops_resume (re-POST, instance memory, fences), evicted object back intact, fence and 3D after "
           "resume; refused boundary resumed in D0; no PM capability sleeps in D0 %s\n", c->name,
           failures == section ? "PASS" : "FAIL");
    board_down();
}

/* Round A6: a resume that fails (the function never leaves D3hot: the
 * PMCSR read back after the D0 write still says D3hot, a PCI fault).
 * nouveau_pmops_resume has no unwind: the device is out of service for the
 * boot (nv61_resume -EIO, then every entry -EIO, the removal refused), the
 * owner takes it out of service (linuxdrm_quarantine_by_owner, as
 * nouveau61_platform.c pm_resume_locked), and its backing is retained:
 * the process ends with it, as the hang tests. */
static int test_power_fault(const struct chip *c)
{
    struct nv61_io io = make_io();
    struct nv61_config cfg = make_config(c);
    struct linuxdrm_owner o = make_owner(c, HEAP_FIRST, HEAP_BYTES);
    struct nv61 *nv = NULL;
    struct nv61_stats st;
    int section = failures, ret;

    CHECK(board_up(c, ROM_PROM) == 0, "model");
    H.pm_cap = 1;
    memset(&pmt, 0, sizeof(pmt));
    ret = nv61_bind(&io, &cfg, &o, &nv);
    CHECK(ret == 0 && nv, "%s: power fault: bind = %d", c->name, ret);
    if (!nv) return -1;
    DEV = nv61_device(nv);
    NV = nv;
    CHECK(linuxdrm_device_hold_views(DEV, 0) == 0 && nv61_suspend(nv) == 0 && (H.pmcsr & 3) == 3,
          "%s: power fault: suspend", c->name);
    H.pm_stuck = 1;
    ret = nv61_resume(nv);
    CHECK(ret == -EIO, "%s: power fault: resume = %d (want -EIO)", c->name, ret);
    nv61_get_stats(nv, &st);
    CHECK(st.pm_resume_failures == 1 && !st.pm_resumes, "%s: power fault: stats %u failures %u resumes", c->name,
          st.pm_resume_failures, st.pm_resumes);
    char value[48];
    CHECK(nv61_resume(nv) == -EIO && nv61_suspend(nv) == -EIO && nv61_smoke(nv) == -EIO && nv61_unbind(nv) == -EIO &&
          nv61_poll(nv) == -EIO && nv61_attribute_read(nv, 1, value, sizeof(value)) == -EIO,
          "%s: power fault: the module did not stay out of service", c->name);
    CHECK(linuxdrm_quarantine_by_owner(DEV, "power-resume") == 0 && linuxdrm_owner_lost(DEV) &&
          nv61_unbind(nv) == -EIO && nv61_poll(nv) != 0, "%s: power fault: owner's quarantine", c->name);
    CHECK(H.d3_accesses == 0 && (H.pmcsr & 3) == 3, "%s: power fault: %u BAR accesses in D3hot", c->name,
          H.d3_accesses);
    printf("%s failed resume: the function stuck in D3hot is a PCI fault, nv61_resume -EIO, every entry refused "
           "with -EIO, removal refused, the owner's quarantine, nothing touched in D3hot, backing retained %s\n",
           c->name, failures == section ? "PASS" : "FAIL");
    return failures == section ? 0 : -1;   /* the device and its backing stay until exit */
}

/* Round 9 (directive "Round 9": KMS, dispnv04 on fx-gpuplat's KMS core;
 * design 21.5): the display units' mode objects through the layer's KMS core
 * on a primary DRM file (the first one opened is the DRM master, drm_auth.c
 * drm_master_open, so GETCONNECTOR probes: drm_mode_getconnector ->
 * drm_helper_probe_single_connector_modes with force). The model's VBIOS
 * lists one CRT on DAC A with its DDC bus (vbios_build): two CRTCs (both
 * heads, dispnv04/disp.c:247-249), one DAC encoder for heads A and B, one
 * VGA connector (nouveau_connector.c: no connector table, an ANALOG entry
 * only). A monitor without EDID (DDC NACKed) is found by the DAC's load
 * (nv17_dac_detect, dispnv04/dac.c) and gets the no-EDID modes up to
 * 1024x768 (drm_probe_helper.c drm_add_modes_noedid); without the load it
 * is disconnected with no mode. The probe puts back every register it
 * borrowed (dac.c nv17_dac_sample_load). The module is the layer's OBJECTS
 * policy (gpu-platform-complete.md 13.2): SETCRTC is refused before the
 * driver runs and nothing reaches the board. */
/* drm_mode.h struct drm_mode_get_connector @connection: enum
 * drm_connector_status (1 connected, 2 disconnected, 3 unknown). */
#define NV30T_CONNECTED 1u
#define NV30T_DISCONNECTED 2u
static void display_objects(const struct chip *c)
{
    struct linuxdrm_file *f = NULL;
    int section = failures, r;
    CHECK(linuxdrm_open(DEV, 101, 0, &f) == 0 && f, "%s: primary DRM file", c->name);
    if (!f)
        return;
    struct drm_mode_card_res res = {0};
    r = kioctl(f, DRM_IOCTL_MODE_GETRESOURCES, &res);
    CHECK(r == 0 && res.count_crtcs == 2 && res.count_encoders == 1 && res.count_connectors == 1 && res.count_fbs == 0,
          "%s: GETRESOURCES %d: %u CRTCs %u encoders %u connectors %u framebuffers", c->name, r, res.count_crtcs,
          res.count_encoders, res.count_connectors, res.count_fbs);
    uint32_t crtcs[4] = {0}, encoders[4] = {0}, connectors[4] = {0};
    res.crtc_id_ptr = (uintptr_t)crtcs;
    res.encoder_id_ptr = (uintptr_t)encoders;
    res.connector_id_ptr = (uintptr_t)connectors;
    r = kioctl(f, DRM_IOCTL_MODE_GETRESOURCES, &res);
    CHECK(r == 0 && crtcs[0] && crtcs[1] && encoders[0] && connectors[0] && res.max_width == 4096 &&
          res.max_height == 4096, "%s: GETRESOURCES ids %d (%u %u %u %u, max %ux%u)", c->name, r, crtcs[0], crtcs[1],
          encoders[0], connectors[0], res.max_width, res.max_height);
    static const uint32_t borrowed[] = { 0x680608, 0x68052c, 0x680610, 0x682608, 0x682610, 0x001588 };
    uint32_t before[sizeof(borrowed) / sizeof(borrowed[0])];
    for (unsigned i = 0; i < sizeof(borrowed) / sizeof(borrowed[0]); i++)
        before[i] = H.g.regs[borrowed[i] / 4];
    uint8_t cr44 = H.g.vga[0][0][0x44];
    /* a monitor on the DAC, no EDID */
    H.g.dac_load = 1;
    H.g.dac_samples = 0;
    struct drm_mode_get_connector gc = {0};
    gc.connector_id = connectors[0];
    r = kioctl(f, DRM_IOCTL_MODE_GETCONNECTOR, &gc);
    CHECK(r == 0 && gc.connection == NV30T_CONNECTED && gc.connector_type == DRM_MODE_CONNECTOR_VGA &&
          gc.count_modes > 0 && gc.count_modes <= 32 && gc.count_encoders == 1 && H.g.dac_samples > 0,
          "%s: GETCONNECTOR (load) %d: connection %u type %u, %u modes, %u encoders, %u DAC samples", c->name, r,
          gc.connection, gc.connector_type, gc.count_modes, gc.count_encoders, H.g.dac_samples);
    struct drm_mode_modeinfo modes[32];
    uint32_t enc[4] = {0};
    if (gc.count_modes > 32)
        gc.count_modes = 32;
    gc.modes_ptr = (uintptr_t)modes;
    gc.encoders_ptr = (uintptr_t)enc;
    gc.count_props = 0;
    r = kioctl(f, DRM_IOCTL_MODE_GETCONNECTOR, &gc);
    unsigned largest = 0, xga = 0;
    for (unsigned i = 0; r == 0 && i < gc.count_modes; i++) {
        if ((unsigned)modes[i].hdisplay * modes[i].vdisplay > largest)
            largest = (unsigned)modes[i].hdisplay * modes[i].vdisplay;
        if (modes[i].hdisplay == 1024 && modes[i].vdisplay == 768)
            xga++;
    }
    CHECK(r == 0 && enc[0] == encoders[0] && xga && largest == 1024u * 768u,
          "%s: GETCONNECTOR modes %d: encoder %u, largest %u pixels, 1024x768 %u", c->name, r, enc[0], largest, xga);
    for (unsigned i = 0; i < sizeof(borrowed) / sizeof(borrowed[0]); i++)
        CHECK(H.g.regs[borrowed[i] / 4] == before[i], "%s: load detection left %06x at %08x (was %08x)", c->name,
              borrowed[i], H.g.regs[borrowed[i] / 4], before[i]);
    CHECK(H.g.vga[0][0][0x44] == cr44, "%s: the probe moved CR44 %02x -> %02x", c->name, cr44, H.g.vga[0][0][0x44]);
    struct drm_mode_get_encoder ge = {0};
    ge.encoder_id = encoders[0];
    r = kioctl(f, DRM_IOCTL_MODE_GETENCODER, &ge);
    CHECK(r == 0 && ge.encoder_type == DRM_MODE_ENCODER_DAC && ge.possible_crtcs == 3 && ge.crtc_id == 0,
          "%s: GETENCODER %d: type %u possible CRTCs %x CRTC %u", c->name, r, ge.encoder_type, ge.possible_crtcs,
          ge.crtc_id);
    struct drm_mode_crtc gcrtc = {0};
    gcrtc.crtc_id = crtcs[0];
    r = kioctl(f, DRM_IOCTL_MODE_GETCRTC, &gcrtc);
    CHECK(r == 0 && gcrtc.fb_id == 0 && gcrtc.mode_valid == 0 && gcrtc.gamma_size == 256,
          "%s: GETCRTC %d: fb %u mode_valid %u gamma %u", c->name, r, gcrtc.fb_id, gcrtc.mode_valid, gcrtc.gamma_size);
    /* OBJECTS: never committed */
    struct drm_mode_crtc set = {0};
    uint32_t conn = connectors[0], writes = H.g.writes;
    set.crtc_id = crtcs[0];
    set.set_connectors_ptr = (uintptr_t)&conn;
    set.count_connectors = 1;
    set.mode = modes[0];
    set.mode_valid = 1;
    r = kioctl(f, DRM_IOCTL_MODE_SETCRTC, &set);
    CHECK(r == -EACCES && H.g.writes == writes, "%s: SETCRTC under OBJECTS = %d, %u register writes", c->name, r,
          H.g.writes - writes);
    /* the monitor unplugged: disconnected, no mode */
    H.g.dac_load = 0;
    memset(&gc, 0, sizeof(gc));
    gc.connector_id = connectors[0];
    r = kioctl(f, DRM_IOCTL_MODE_GETCONNECTOR, &gc);
    CHECK(r == 0 && gc.connection == NV30T_DISCONNECTED && gc.count_modes == 0,
          "%s: GETCONNECTOR (no load) %d: connection %u, %u modes", c->name, r, gc.connection, gc.count_modes);
    CHECK(linuxdrm_close(f) == 0, "%s: primary file close", c->name);
    printf("%s display: dispnv04 on the layer's KMS core (OBJECTS): 2 CRTCs, a DAC encoder, a VGA connector from the "
           "DCB; a monitor without EDID found by DAC load (%u samples, the DAC registers put back), its no-EDID modes "
           "up to 1024x768; unplugged: disconnected; SETCRTC refused before the driver %s\n", c->name,
           H.g.dac_samples, failures == section ? "PASS" : "FAIL");
}

/* Round 10 (directive "Round 10": VRAM above BAR1 as xf86-video-nv/nouveau
 * handle it; design 22.2), on the real units: a board whose VRAM (64 MiB)
 * is larger than BAR1 (32 MiB), the owner's 3D heap [2, 30) MiB inside the
 * window and its tail [30, 32) MiB. nouveau's TTM manager covers
 * [0, ram_user) as upstream (nouveau_ttm.c:317), the VRAM above BAR1 for the
 * GPU only. The GPU-only hole (25.5 MiB on NV40, 27 MiB on NV49) is smaller
 * than the heap (28 MiB), so drm_mm's best fit would put nouveau's own first objects
 * there; the bind holds it until nouveau_drm_device_init is done, so the
 * NV17 fence page and the cursor objects, which the kernel maps, land in
 * the window (every io_map inside the heap, none refused). Then, as
 * upstream's CPU access rule (nouveau_bo.c:1217-1260):
 *  - a client's MAP of an object above BAR1 faults it below BAR1 first (a
 *    GPU copy: M2MF on the kernel channel), the contents kept;
 *  - the owner's PRESENT view (nv61_cpu_reach) moves and pins it;
 *  - a submission whose pushed range lies above BAR1 moves it and answers
 *    -EAGAIN, and libdrm's restart (drmIoctl) runs it from the window. */
static uint32_t gem_offset(struct client *cl, uint32_t handle)
{
    struct drm_nouveau_gem_info info = { .handle = handle };
    return kioctl(cl->f, IOC_GEM_INFO, &info) ? UINT32_MAX : (uint32_t)info.offset;
}
static void gem_close(struct client *cl, uint32_t handle)
{
    struct drm_gem_close gc = { .handle = handle };
    CHECK(kioctl(cl->f, DRM_IOCTL_GEM_CLOSE, &gc) == 0, "GEM_CLOSE %u", handle);
}
/* A VRAM object of `bytes` placed at or above BAR1: objects of the same size
 * are allocated until one lands there (drm_mm's best fit decides), and the
 * fillers below are closed again. */
static int alloc_above(struct client *cl, uint32_t bytes, uint32_t *handle, uint64_t *offset)
{
    static uint32_t fill[512];
    unsigned n = 0;
    int r = -1;
    while (n < 512) {
        uint32_t h;
        uint64_t off;
        if (gem_new(cl, bytes, NOUVEAU_GEM_DOMAIN_VRAM, &h, &off))
            break;
        if (off >= bar1_bytes) { *handle = h; *offset = off; r = 0; break; }
        fill[n++] = h;
    }
    while (n)
        gem_close(cl, fill[--n]);
    return r;
}
static void test_above_bar1(const struct chip *c)
{
    const uint32_t first = 2u << 20, heap = 28u << 20;
    bar1_bytes = VRAM / 2;
    struct nv61_io io = make_io();
    struct nv61_config cfg = make_config(c);
    struct linuxdrm_owner o = make_owner(c, first, heap);
    struct nv61 *nv = NULL;
    struct nv61_stats st;
    struct nv30t_info info = {0};
    struct client cl;
    long before = mallocs;
    int section = failures, ret;

    CHECK(board_up(c, ROM_PROM) == 0, "model");
    ret = nv61_bind(&io, &cfg, &o, &nv);
    CHECK(ret == 0 && nv, "%s above BAR1: nv61_bind = %d (%s)", c->name, ret, H.g.error);
    if (!nv) {
        printf("%s", logbuf);
        board_down();
        bar1_bytes = VRAM;
        return;
    }
    DEV = nv61_device(nv);
    NV = nv;
    nv61_get_stats(nv, &st);
    info.device = DEV;
    CHECK(linuxdrm_call(nv30t_info_op, &info) == 0, "%s above BAR1: info", c->name);
    CHECK(st.vram_first == first && st.vram_bytes == heap && st.vram_gpu_bytes == st.ram_user - bar1_bytes,
          "%s above BAR1: heap %llx+%llx, GPU-only %llx (want %llx)", c->name, (unsigned long long)st.vram_first,
          (unsigned long long)st.vram_bytes, (unsigned long long)st.vram_gpu_bytes,
          (unsigned long long)(st.ram_user - bar1_bytes));
    /* FB_SIZE: the heap and the GPU-only VRAM, minus the fence page and the
     * two cursor objects (nouveau_bo_pin subtracts what it pins) */
    CHECK(info.vram_available == heap + st.vram_gpu_bytes - 4096 - 2 * 64 * 64 * 4,
          "%s above BAR1: vram_available %llx", c->name, info.vram_available);
    CHECK(iom.total > 0 && iom.refused == 0 && strstr(logbuf, "VRAM above BAR1: 0x2000000+"),
          "%s above BAR1: the kernel's own objects outside the window (%u io maps, %u refused)", c->name, iom.total,
          iom.refused);
    printf("%s above BAR1 bind: TTM covers [0, ram_user), %llu KiB above the 32 MiB BAR1 for the GPU only, held "
           "while the bind ran (fence page and cursors in the window, no io_map refused) %s\n", c->name,
           (unsigned long long)st.vram_gpu_bytes >> 10, failures == section ? "PASS" : "FAIL");
    section = failures;
    if (client_open(&cl, c)) {
        nv61_unbind(nv);
        board_down();
        bar1_bytes = VRAM;
        return;
    }
    /* a client's MAP: upstream's fault rule moves the object first */
    uint32_t b = 0, copies = H.g.m2mf_copies;
    uint64_t boff = 0;
    CHECK(alloc_above(&cl, 4u << 20, &b, &boff) == 0, "%s above BAR1: no object placed above BAR1", c->name);
    for (uint32_t i = 0; b && i < (4u << 20); i += 4096) {
        uint32_t v = 0xab100000u + i / 4096;
        memcpy(vram + boff + i, &v, 4);          /* as the GPU wrote it */
    }
    uint32_t *p = b ? map_bo(cl.f, b, 4u << 20) : NULL;
    uint32_t moved = b ? gem_offset(&cl, b) : UINT32_MAX;
    CHECK(p && moved >= first && moved + (4u << 20) <= first + heap && H.g.m2mf_copies > copies,
          "%s above BAR1: MAP of the object at %llx: mapped %d, now at %x, %u M2MF copies", c->name,
          (unsigned long long)boff, p != NULL, moved, H.g.m2mf_copies - copies);
    for (uint32_t i = 0; p && i < (4u << 20); i += 4096)
        CHECK(p[i / 4] == 0xab100000u + i / 4096, "%s above BAR1: page %u lost in the move (%08x)", c->name,
              i / 4096, p[i / 4]);
    if (p)
        unmap_address(p, 4u << 20);
    /* the owner's PRESENT view: nv61_cpu_reach moves and pins, the kernel
     * view reads the window */
    uint32_t d = 0;
    uint64_t doff = 0;
    CHECK(alloc_above(&cl, 4u << 20, &d, &doff) == 0, "%s above BAR1: no second object above BAR1", c->name);
    for (uint32_t i = 0; d && i < (4u << 20); i += 4096) {
        uint32_t v = 0xcd200000u + i / 4096;
        memcpy(vram + doff + i, &v, 4);
    }
    void *pin = NULL;
    struct linuxdrm_bo_view view;
    unsigned live = iom.live;
    ret = d ? nv61_cpu_reach(nv, cl.f, d, &pin) : -1;
    nv61_get_stats(nv, &st);
    CHECK(ret == 0 && pin && st.cpu_pins == 1 && st.cpu_moves >= 1 && gem_offset(&cl, d) < bar1_bytes,
          "%s above BAR1: nv61_cpu_reach = %d (pins %u moves %u, offset %x)", c->name, ret, st.cpu_pins,
          st.cpu_moves, d ? gem_offset(&cl, d) : 0);
    if (!ret) {
        ret = linuxdrm_bo_vmap(cl.f, d, &view);
        CHECK(ret == 0 && view.iomem && view.bytes == (4u << 20) && iom.live == live + 1,
              "%s above BAR1: kernel view %d (iomem %d, %u io maps)", c->name, ret, view.iomem, iom.live - live);
        for (uint32_t i = 0; !ret && i < (4u << 20); i += 4096) {
            uint32_t v;
            memcpy(&v, (const uint8_t *)view.pixels + i, 4);
            CHECK(v == 0xcd200000u + i / 4096, "%s above BAR1: view page %u %08x", c->name, i / 4096, v);
        }
        if (!ret) {
            ret = linuxdrm_bo_vunmap(cl.f, &view);
            CHECK(!ret, "%s above BAR1: release view %d", c->name, ret);
        }
        if (!ret) nv61_cpu_release(nv, pin);
        nv61_get_stats(nv, &st);
        CHECK(st.cpu_pins == 0 && !st.cpu_pin_leaks && iom.live == live, "%s above BAR1: pins %u leaks %u io maps %u",
              c->name, st.cpu_pins, st.cpu_pin_leaks, iom.live - live);
        /* fx-gpuhist round 25 (lead decision 2): the window present's path,
         * the object the adapter holds (linuxdrm_bo_hold): the writers' wait
         * and the pin on the object itself (nv61_cpu_reach_object), its view
         * (linuxdrm_bo_vmap_object) reads the same pages. */
        struct drm_gem_object *frame = NULL;
        ret = linuxdrm_bo_hold(cl.f, d, &frame);
        CHECK(ret == 0 && frame && linuxdrm_bo_size(frame) == (4u << 20), "%s above BAR1: hold %d", c->name, ret);
        CHECK(nv61_cpu_reach_object(nv, NULL, &pin) == -EINVAL && !pin, "%s above BAR1: reach of no object", c->name);
        ret = frame ? nv61_cpu_reach_object(nv, frame, &pin) : -1;
        nv61_get_stats(nv, &st);
        CHECK(ret == 0 && pin && st.cpu_pins == 1, "%s above BAR1: nv61_cpu_reach_object = %d (pins %u)", c->name, ret,
              st.cpu_pins);
        if (!ret) {
            ret = linuxdrm_bo_vmap_object(cl.f, frame, &view);
            CHECK(ret == 0 && view.iomem && view.bytes == (4u << 20), "%s above BAR1: held view %d", c->name, ret);
            for (uint32_t i = 0; !ret && i < (4u << 20); i += 4096) {
                uint32_t v;
                memcpy(&v, (const uint8_t *)view.pixels + i, 4);
                CHECK(v == 0xcd200000u + i / 4096, "%s above BAR1: held view page %u %08x", c->name, i / 4096, v);
            }
            if (!ret)
                linuxdrm_bo_vunmap(cl.f, &view);
            nv61_cpu_release(nv, pin);
        }
        if (frame)
            linuxdrm_bo_put(cl.f, frame);
        nv61_get_stats(nv, &st);
        CHECK(st.cpu_pins == 0 && !st.cpu_pin_leaks && iom.live == live, "%s above BAR1: held pins %u leaks %u io maps %u",
              c->name, st.cpu_pins, st.cpu_pin_leaks, iom.live - live);
    }
    /* a pushed range above BAR1: the verifier's copy of it is a kernel read;
     * the object moves and the submission answers -EAGAIN, the restart runs */
    struct drm_nouveau_grobj_alloc go = { cl.chan, 0xbeef3901, 0x0039 };
    CHECK(kioctl(cl.f, IOC_GROBJ_ALLOC, &go) == 0, "%s above BAR1: GROBJ M2MF", c->name);
    uint32_t pb = 0;
    uint64_t pboff = 0;
    CHECK(alloc_above(&cl, 65536, &pb, &pboff) == 0, "%s above BAR1: no push object above BAR1", c->name);
    if (pb) {
        const uint32_t words[4] = { 0x00040000u, 0xbeef3901u, cl.suffix0, cl.suffix1 };   /* bind M2MF on subc 0 */
        memcpy(vram + pboff, words, sizeof(words));
        struct drm_nouveau_gem_pushbuf_bo bo = { .handle = pb, .valid_domains = NOUVEAU_GEM_DOMAIN_VRAM,
                                                 .read_domains = NOUVEAU_GEM_DOMAIN_VRAM };
        bo.presumed.valid = 1;
        bo.presumed.domain = NOUVEAU_GEM_DOMAIN_VRAM;
        bo.presumed.offset = pboff;
        struct drm_nouveau_gem_pushbuf_push push = { .bo_index = 0, .offset = 0, .length = sizeof(words) };
        struct drm_nouveau_gem_pushbuf req = { .channel = (uint32_t)cl.chan, .nr_buffers = 1,
                                               .buffers = (uint64_t)(uintptr_t)&bo, .nr_push = 1,
                                               .push = (uint64_t)(uintptr_t)&push,
                                               .suffix0 = cl.suffix0, .suffix1 = cl.suffix1 };
        nv61_get_stats(nv, &st);
        uint32_t verified = st.verified_pushes, refused = st.refused_pushes, moves = st.cpu_moves;
        int first_try = kioctl(cl.f, IOC_GEM_PUSHBUF, &req);
        uint32_t now_at = gem_offset(&cl, pb);
        int second_try = kioctl(cl.f, IOC_GEM_PUSHBUF, &req);   /* libdrm drmIoctl's EAGAIN restart */
        nv61_get_stats(nv, &st);
        CHECK(first_try == -EAGAIN && now_at < bar1_bytes && second_try == 0 && st.cpu_moves == moves + 1 &&
              st.verified_pushes == verified + 1 && st.refused_pushes == refused &&
              strstr(logbuf, "for a kernel read; the submission restarts"),
              "%s above BAR1: pushed range: first %d (object now at %x), restart %d, verified %u refused %u moves %u",
              c->name, first_try, now_at, second_try, st.verified_pushes - verified, st.refused_pushes - refused,
              st.cpu_moves - moves);
        CHECK(cpu_prep(&cl, pb) == 0, "%s above BAR1: the restarted submission's fence", c->name);
        gem_close(&cl, pb);
    }
    if (b) gem_close(&cl, b);
    if (d) gem_close(&cl, d);
    printf("%s above BAR1 objects: a client's MAP moved it below BAR1 by M2MF with its contents, the owner's "
           "PRESENT view moved and pinned it (released), a pushed range above BAR1 moved and restarted (-EAGAIN, "
           "then verified and executed) %s\n", c->name, failures == section ? "PASS" : "FAIL");
    section = failures;
    client_close(&cl, c);
    unmap_all();
    ret = nv61_unbind(nv);
    CHECK(ret == 0 && iom.live == 0 && iom.refused == 0, "%s above BAR1: unbind %d, %u io maps left, %u refused",
          c->name, ret, iom.live, iom.refused);
    CHECK(mallocs - before == 0 && runs_live == 0 && vmaps_live == 0 && H.g.errors == 0,
          "%s above BAR1: %ld allocations, %u runs, %u vmaps left, model errors %u (%s)", c->name, mallocs - before,
          runs_live, vmaps_live, H.g.errors, H.g.error);
    if (failures && !H.verbose)
        printf("---- log ----\n%s-------------\n", logbuf);
    printf("%s above BAR1 teardown %s\n", c->name, failures == section ? "PASS" : "FAIL");
    DEV = NULL;
    NV = NULL;
    board_down();
    bar1_bytes = VRAM;
}

/* fx-nvops final round: nouveau_hwmon.c (Linux v6.1.100, CONFIG_HWMON) is
 * linked. nouveau_drm_device_init registered its hwmon device at the bind
 * (nouveau_drm.c:617) through the module's hwmon class core
 * (nouveau61/hwmon.c, drivers/hwmon/hwmon.c's registration); the owner's
 * view (nv61_attribute_next/read) shows the files Linux shows under
 * /sys/class/hwmon/hwmonN, and every allocation of the registration and of
 * a read fails cleanly. */
static void hwmon_attributes(const struct chip *c, struct nv61 *nv, const struct nv61_stats *st,
                             struct nv61_hwmon_stats *bound)
{
    struct nv61_attribute a;
    struct nv61_hwmon_stats hs;
    uint32_t after = 0, name_id = 0, interval_id = 0, temp_id = 0, crit_id = 0, boost_id = 0;
    unsigned files = 0, injected = 0;
    char value[64];
    int ret, section = failures;

    nv61_hwmon_get_stats(nv, bound);
    /* NV3x chip tables have no therm, volt or iccsense (engine/device/base.c
     * nv30-nv36_chipset; nv40_therm_new/nv40_volt_new from nv40_chipset on):
     * nouveau_hwmon_init skips the registration (nouveau_hwmon.c:676-679). */
    if (c->chipset < 0x40) {
        struct nv30t_hwmon_cycle cy = {DEV, 0, encoder_inject, 0};
        long before = mallocs;
        CHECK(bound->devices == 0 && bound->files == 0 && nv61_attribute_next(nv, 0, &a) == -ENOENT &&
              nv61_attribute_read(nv, 1, value, sizeof(value)) == -ENOENT, "%s: hwmon without sensors: %u devices "
              "%u files", c->name, bound->devices, bound->files);
        ret = linuxdrm_call(nv30t_hwmon_cycle_op, &cy);
        CHECK(ret == 0 && !cy.registered && mallocs == before, "%s: hwmon init without sensors = %d (registered %d, "
              "%ld allocations)", c->name, ret, cy.registered, mallocs - before);
        printf("%s hwmon: no therm/volt/iccsense on NV3x, nouveau_hwmon_init skips the registration %s\n", c->name,
               failures == section ? "PASS" : "FAIL");
        nv61_hwmon_get_stats(nv, bound);
        return;
    }
    while (!(ret = nv61_attribute_next(nv, after, &a))) {
        CHECK(a.id > after && !strncmp(a.device, "hwmon", 5) && a.mode, "%s: hwmon file %u %s/%s mode %o", c->name,
              a.id, a.device, a.name, a.mode);
        after = a.id;
        files++;
        if (!strcmp(a.name, "name")) name_id = a.id;
        else if (!strcmp(a.name, "update_interval")) interval_id = a.id;
        else if (!strcmp(a.name, "temp1_input")) temp_id = a.id;
        else if (!strcmp(a.name, "temp1_crit")) crit_id = a.id;
        else if (!strcmp(a.name, "temp1_auto_point1_temp")) boost_id = a.id;
        /* no current sensors before GF100 (nouveau_power_is_visible) */
        CHECK(strncmp(a.name, "power", 5), "%s: %s visible without iccsense", c->name, a.name);
        if (H.verbose) {
            int r = nv61_attribute_read(nv, a.id, value, sizeof(value));
            printf("  %s/%s (%o) = %d %s", a.device, a.name, a.mode, r, r >= 0 ? value : "\n");
        }
    }
    CHECK(ret == -ENOENT, "%s: hwmon enumeration ended with %d", c->name, ret);
    CHECK(bound->devices == 1 && bound->files == files && name_id && interval_id,
          "%s: hwmon %u device(s) %u files (%u enumerated) name %u update_interval %u", c->name,
          bound->devices, bound->files, files, name_id, interval_id);
    ret = nv61_attribute_read(nv, name_id, value, sizeof(value));
    CHECK(ret == 8 && !strcmp(value, "nouveau\n"), "%s: hwmon name = %d '%s'", c->name, ret, value);
    ret = nv61_attribute_read(nv, interval_id, value, sizeof(value));
    CHECK(ret == 5 && !strcmp(value, "1000\n"), "%s: update_interval = %d '%s'", c->name, ret, value);
    /* temp1_input exactly when nvkm therm reads a temperature
     * (nouveau_temp_is_visible), in millidegrees (nouveau_temp_read) */
    if (st->temperature >= 0) {
        char want[32];
        snprintf(want, sizeof(want), "%d\n", st->temperature * 1000);
        ret = temp_id ? nv61_attribute_read(nv, temp_id, value, sizeof(value)) : -ENOENT;
        CHECK(ret > 0 && !strcmp(value, want), "%s: temp1_input = %d '%s', want '%s'", c->name, ret, value, want);
        /* a generated attribute with its threshold (therm/temp.c defaults:
         * critical 105) and an extra group's (temp1_auto_point_sensor_group,
         * nouveau_hwmon.c:49-58, 208: its show takes the drm_device from the
         * hwmon device's driver data; fan boost 90) */
        ret = crit_id ? nv61_attribute_read(nv, crit_id, value, sizeof(value)) : -ENOENT;
        CHECK(ret == 7 && !strcmp(value, "105000\n"), "%s: temp1_crit = %d '%s'", c->name, ret, value);
        ret = boost_id ? nv61_attribute_read(nv, boost_id, value, sizeof(value)) : -ENOENT;
        CHECK(ret == 6 && !strcmp(value, "90000\n"), "%s: temp1_auto_point1_temp = %d '%s'", c->name, ret, value);
    } else
        CHECK(!temp_id && !boost_id, "%s: temp1_input visible without a temperature (%d)", c->name, st->temperature);
    /* a short buffer holds the start, NUL-terminated (bytes-1) */
    ret = nv61_attribute_read(nv, name_id, value, 4);
    CHECK(ret == 3 && !strcmp(value, "nou"), "%s: short hwmon read = %d '%s'", c->name, ret, value);
    CHECK(nv61_attribute_read(nv, after + 1, value, sizeof(value)) == -ENOENT &&
          nv61_attribute_read(nv, name_id, value, 0) == -EINVAL &&
          nv61_attribute_read(nv, name_id, NULL, 8) == -EINVAL &&
          nv61_attribute_next(nv, 0, NULL) == -EINVAL &&
          nv61_attribute_next(NULL, 0, &a) == -EINVAL, "%s: hwmon refusals", c->name);
    /* the page of the read (sysfs's buffer) not allocated */
    encoder_inject(1);
    ret = nv61_attribute_read(nv, name_id, value, sizeof(value));
    encoder_inject(0);
    CHECK(ret == -ENOMEM && encoder_injected, "%s: hwmon read without its page = %d", c->name, ret);
    nv61_hwmon_get_stats(nv, &hs);
    CHECK(hs.read_errors == bound->read_errors, "%s: a refused read counted as a callback error", c->name);
    /* nouveau_hwmon_fini + nouveau_hwmon_init with each allocation failed in
     * turn: upstream's -ENOMEM (nouveau_hwmon.c:681-683, :696-700), no
     * device and no file left; then registered again as at the bind */
    long before = mallocs;
    uint32_t refused = bound->refused, unregistered = bound->unregistered;
    for (unsigned point = 1; point < 256; point++) {
        struct nv30t_hwmon_cycle cy = {DEV, point, encoder_inject, 0};
        ret = linuxdrm_call(nv30t_hwmon_cycle_op, &cy);
        nv61_hwmon_get_stats(nv, &hs);
        if (!encoder_injected) {
            CHECK(ret == 0 && cy.registered && hs.devices == 1 && hs.files == files,
                  "%s: hwmon registration after %u failures = %d (%u devices %u files)", c->name, injected, ret,
                  hs.devices, hs.files);
            break;
        }
        injected++;
        CHECK(ret == -ENOMEM && !cy.registered && hs.devices == 0 && hs.files == 0,
              "%s: hwmon allocation %u failed: init %d, registered %d, %u devices %u files", c->name, point, ret,
              cy.registered, hs.devices, hs.files);
    }
    CHECK(injected > files, "%s: hwmon registration covered only %u allocations (%u files)", c->name, injected, files);
    CHECK(mallocs == before, "%s: hwmon cycles left %ld allocations", c->name, mallocs - before);
    nv61_hwmon_get_stats(nv, bound);
    /* every cycle's fini unregistered what was registered: the bind's
     * device once, the failed registrations nothing; the hwmon record's own
     * allocation (the first) fails before the class is called */
    CHECK(bound->leftovers == 0 && bound->bad_unregisters == 0 && bound->refused - refused == injected - 1u &&
          bound->unregistered - unregistered == 1u,
          "%s: hwmon leftovers %u bad unregisters %u refused %u (want %u) unregistered %u (want 1)", c->name,
          bound->leftovers, bound->bad_unregisters, bound->refused - refused, injected - 1u,
          bound->unregistered - unregistered);
    printf("%s hwmon: nouveau_hwmon_init registered %u files (name, update_interval%s), reads through the show "
           "callbacks, short/unknown/no-page refusals, %u registration allocation failures unwound %s\n", c->name,
           files, temp_id ? ", temp1_input/_crit, temp1_auto_point1_temp" : "", injected,
           failures == section ? "PASS" : "FAIL");
}

static void test_chip(const struct chip *c, enum rom_source source)
{
    struct nv61_io io = make_io();
    struct nv61_config cfg = make_config(c);
    struct linuxdrm_owner o = make_owner(c, HEAP_FIRST, HEAP_BYTES);
    struct nv61 *nv = NULL;
    struct nv61_stats st;
    struct nv30t_info info = {0};
    struct linuxdrm_stats ls;
    long before = mallocs;
    unsigned long mark = alloc_seq;
    int ret, section = failures;

    CHECK(board_up(c, source) == 0, "model");
    /* Round 9 (design 21.5, the CR44 precondition of the display bring-up):
     * the firmware's VGA owner, head A (CR44 0) or head B (CR44 3, the PCI
     * ROM and platform runs). nvkm saves it at the first devinit preinit and
     * unslaves the CRTCs (devinit/nv04.c:410-412), unlocks the extended CRTC
     * registers (devinit/base.c:93), and at the device's destruction, after
     * nouveau_drm_device_fini (and with the display units the display's
     * destroy, whose NVSetOwner calls move CR44) writes the saved owner
     * back and locks them again (nv04.c:428-433, base.c:116;
     * nouveau_drm.c:844-846): nv2d's take-back (engine.c: owner 0 with
     * head A, 3 with head B) finds the firmware routing. */
    const uint8_t fw_owner = source == ROM_PROM ? 0x00 : 0x03;
    H.g.vga[0][0][0x44] = fw_owner;
    /* Round 9: the NV3x runs are a board in VGA text mode (AR10 bit 0 clear;
     * the NV34 PROM run is also the mutant runs' text-mode case): dispnv04's
     * font save (hw.c:308-370) asks for BAR1 0-64 KiB, which the owner's
     * io_map refuses outside the 3D heap (one io_map seam, port.c
     * ciuki_nv61_ioremap); upstream logs it and skips the save and the
     * restore (hw.c:332-337): one refusal at the bind, one at the unbind, the
     * port not lost. */
    const int text_mode = c->chipset < 0x40;
    if (text_mode)
        H.g.ar[0][0x10] = H.g.ar[1][0x10] = 0x00;
    ret = nv61_bind(&io, &cfg, &o, &nv);
    CHECK(ret == 0 && nv, "%s (%s): nv61_bind = %d (model: %s; %u GART fetches, PUT %08x GET %08x)", c->name,
          rom_source_name[source], ret, H.g.error, H.g.gart_fetches, H.g.regs[0x3240 / 4], H.g.regs[0x3244 / 4]);
    /* while bound: unlocked, CR44 where dispnv04 left it (NVSetOwner of the
     * CRTC saves, crtc.c:674-675, last head B on these two-head chips) */
    CHECK(!nv || ((H.g.vga[0][0][0x44] == 0x00 || H.g.vga[0][0][0x44] == 0x03) && H.g.vga[0][0][0x1f] == 0x57),
          "%s: bound with CR44 %02x CR1F %02x (want 00 or 03, 57: unlocked)", c->name, H.g.vga[0][0][0x44],
          H.g.vga[0][0][0x1f]);
    if (!nv) {
        printf("%s", logbuf);
        board_down();
        return;
    }
    DEV = nv61_device(nv);
    NV = nv;
    nv61_get_stats(nv, &st);
    CHECK(st.chipset == c->chipset && st.chiprev == (c->boot0 & 0xff) && st.card_type == c->card_type,
          "%s: chipset %02x rev %02x type %02x", c->name, st.chipset, st.chiprev, st.card_type);
    CHECK(st.family == c->family, "%s: family %u, want %u", c->name, st.family, c->family);
    CHECK(st.ram_size == VRAM && st.ram_user == VRAM - c->reserved, "%s: ram %llu user %llx (want %x)", c->name,
          (unsigned long long)st.ram_size, (unsigned long long)st.ram_user, VRAM - c->reserved);
    /* Round 9 (design 21.2): the owner computes the same ram_user before the
     * bind (nv61.h nv61_ram_user, nouveau61_platform.c layout) from the
     * registers nvkm reads, so its 3D heap never reaches nvkm's instance
     * memory (ciuki_nv61_reserve_vram refuses a heap past ram_user). */
    {
        uint64_t owner_view = nv61_ram_user(c->boot0, nv40gm_read(&H.g, 0x10020c), nv40gm_read(&H.g, 0x1540));
        CHECK(owner_view == st.ram_user, "%s: nv61_ram_user %llx, the bound module's ram_user %llx", c->name,
              (unsigned long long)owner_view, (unsigned long long)st.ram_user);
    }
    {
        char want[64];
        snprintf(want, sizeof(want), "using image from %s", rom_source_name[source]);
        CHECK(strstr(logbuf, want) != NULL, "%s: nvkm did not take the VBIOS from %s", c->name, rom_source_name[source]);
        snprintf(want, sizeof(want), "bios: version %02x.%02x.%02x.%02x.%02x", c->bios_version[0], c->bios_version[1],
                 c->bios_version[2], c->bios_version[3], c->bios_version[4]);
        CHECK(strstr(logbuf, want) != NULL, "%s: no '%s' in nvkm's log", c->name, want);
        CHECK(!memcmp(st.bios_version, c->bios_version, 5), "%s: VBIOS version", c->name);
        CHECK(st.clk_core_khz == c->clk_core && st.clk_shader_khz == c->clk_shader && st.clk_mem_khz == c->clk_mem,
              "%s: clocks core %d shader %d memory %d kHz", c->name, st.clk_core_khz, st.clk_shader_khz, st.clk_mem_khz);
        CHECK(st.temperature == c->temperature, "%s: temperature %d", c->name, st.temperature);
    }
    /* nouveau_ttm.c:317 sets vram_available to ram_user and nouveau_bo_pin
     * subtracts every pinned VRAM object (nouveau_bo.c nouveau_bo_pin): the
     * owner's reservations (D3) leave the heap, minus the NV17 fence page
     * (nv17_fence.c nv17_fence_create, nouveau_drm.c:330-360). GART: the
     * NV04 MMU's VMM limit (nouveau_ttm.c:333). */
    info.device = DEV;
    CHECK(linuxdrm_call(nv30t_info_op, &info) == 0, "%s: info", c->name);
    /* Round 9: and the two CRTCs' 64x64x32 cursor objects dispnv04 pins in
     * VRAM (crtc.c:1327-1333). */
    CHECK(info.ram_user == st.ram_user && info.vram_available == HEAP_BYTES - 4096 - 2 * 64 * 64 * 4 &&
          info.gart_available > 0 &&
          info.kernel_chid >= 0 &&
          !info.kernel_push_vram && info.fence_class, "%s: VRAM %llx GART %llx kernel channel %d push in %s, fence %d",
          c->name, info.vram_available, info.gart_available, info.kernel_chid,
          info.kernel_push_vram ? "VRAM" : "GART", info.fence_class);
    CHECK(st.vram_first == HEAP_FIRST && st.vram_bytes == HEAP_BYTES, "%s: owner heap %llx+%llx", c->name,
          (unsigned long long)st.vram_first, (unsigned long long)st.vram_bytes);
    /* round 8: the module's ioremaps of BAR1 went to the owner (the NV17
     * fence page's kmap at least), all inside the heap; the cookie range
     * nvkm used fits nouveau61_platform.c cookie_need (BAR0 twice: the
     * detect-only device and the real one, nouveau_drm.c:773-791; the RAMIN
     * BAR; 4 MiB of VBIOS images) */
    CHECK(iom.total > 0 && iom.refused == (unsigned)text_mode, "%s: BAR1 io maps %u (refused %u, want %d)", c->name,
          iom.total, iom.refused, text_mode);
    CHECK(st.cookie_used && st.cookie_used <= 2 * NV40GM_BAR0_BYTES + (c->chipset >= 0x40 ? NV40GM_BAR2_BYTES : 0) +
          (4u << 20), "%s: cookie bytes used %u", c->name, st.cookie_used);
    {
        unsigned k;
        const char *name;
        /* Round 9: the display units linked, no excluded entry point is
         * reached by the bind (before: nv04_disp_new, the headless
         * nouveau_display_create and nouveau_bios_init). */
        for (k = 0; (name = nv61_excluded_name(nv, k)); k++)
            CHECK(0, "%s: unexpected excluded entry point reached: %s", c->name, name);
    }
    printf("%s bind: nouveau_drm_init + nouveau_drm_probe on the layer, VBIOS from %s (version %02x.%02x.%02x.%02x.%02x), "
           "clocks %d/%d/%d kHz, ram_user %llu KiB, owner heap reserved, kernel channel %d in GART, NV17 fences %s\n",
           c->name, rom_source_name[source], st.bios_version[0], st.bios_version[1], st.bios_version[2],
           st.bios_version[3], st.bios_version[4], st.clk_core_khz, st.clk_shader_khz, st.clk_mem_khz,
           (unsigned long long)st.ram_user / 1024, info.kernel_chid, failures == section ? "PASS" : "FAIL");
    section = failures;
    struct nv61_hwmon_stats hwmon_bound;
    hwmon_attributes(c, nv, &st, &hwmon_bound);
    section = failures;
    display_objects(c);
    section = failures;

    uint32_t fetches = H.g.gart_fetches, walks = H.g.gart_walks, sg = H.g.sg_fetches;
    ret = nv61_smoke(nv);
    CHECK(ret == 0 && H.g.gart_fetches > fetches, "%s: fence round trip %d (%u GART fetches, %s)", c->name, ret,
          H.g.gart_fetches - fetches, H.g.error);
    /* Round 6: the kernel's push buffer reached through the chipset's own
     * MMU (engine/device/base.c): the NV41/NV44 PCI(E) GART on
     * NV41-43/47/49/4B and NV44/46, the NV04 MMU's scatter-gather ctxdma on
     * NV3x, NV40/45 and the AGP NV44A (NV4A), never the other one. */
    if (H.g.gart)
        CHECK(H.g.gart_walks > walks && H.g.sg_fetches == sg && (H.g.regs[0x10008c / 4] & (H.g.gart == 41 ? 0x100u : 0x200u)),
              "%s: NV%d GART: %u walks, %u scatter-gather fetches", c->name, H.g.gart, H.g.gart_walks - walks,
              H.g.sg_fetches - sg);
    else
        CHECK(H.g.sg_fetches > sg && H.g.gart_walks == walks && !(H.g.regs[0x10008c / 4] & 0x300u),
              "%s: NV04 MMU: %u scatter-gather fetches, %u GART walks, 0x10008c %08x", c->name, H.g.sg_fetches - sg,
              H.g.gart_walks - walks, H.g.regs[0x10008c / 4]);
    printf("%s smoke: fence round trip through the GART push buffer (%s) and the reference counter %s\n", c->name,
           H.g.gart == 41 ? "NV41 PCIE GART" : H.g.gart == 44 ? "NV44 PCIE GART" : "NV04 scatter-gather ctxdma",
           failures == section ? "PASS" : "FAIL");
    section = failures;

    if (source == ROM_PROM) {
        struct client cl;
        if (!client_open(&cl, c)) {
            struct drm_nouveau_getparam gp = { NOUVEAU_GETPARAM_CHIPSET_ID, 0 };
            CHECK(kioctl(cl.f, IOC_GETPARAM, &gp) == 0 && gp.value == c->chipset, "%s: GETPARAM chipset %llx",
                  c->name, (unsigned long long)gp.value);
            gp = (struct drm_nouveau_getparam){ NOUVEAU_GETPARAM_FB_SIZE, 0 };
            CHECK(kioctl(cl.f, IOC_GETPARAM, &gp) == 0 && gp.value == info.vram_available, "%s: GETPARAM FB_SIZE %llx",
                  c->name, (unsigned long long)gp.value);
            gp = (struct drm_nouveau_getparam){ NOUVEAU_GETPARAM_PCI_DEVICE, 0 };
            CHECK(kioctl(cl.f, IOC_GETPARAM, &gp) == 0 && gp.value == c->pci_device, "%s: GETPARAM device", c->name);
            struct drm_nouveau_grobj_alloc go = { cl.chan, 0xbeef3901, 0x0039 };
            CHECK(kioctl(cl.f, IOC_GROBJ_ALLOC, &go) == 0, "%s: GROBJ M2MF", c->name);
            go = (struct drm_nouveau_grobj_alloc){ cl.chan, 0xbeef3097, (int)c->cls3d };
            CHECK(kioctl(cl.f, IOC_GROBJ_ALLOC, &go) == 0, "%s: GROBJ 3D %04x", c->name, c->cls3d);
            go = (struct drm_nouveau_grobj_alloc){ cl.chan, 0xbeef9997, (int)c->foreign3d };
            CHECK(kioctl(cl.f, IOC_GROBJ_ALLOC, &go) != 0, "%s: foreign 3D class %04x accepted", c->name, c->foreign3d);
            struct drm_nouveau_notifierobj_alloc na = { (uint32_t)cl.chan, 0xbeef0301, 32, 0 };
            CHECK(kioctl(cl.f, IOC_NOTIFIEROBJ_ALLOC, &na) == 0, "%s: NOTIFIEROBJ", c->name);
            printf("%s client: DRM file, GETPARAM, CHANNEL_ALLOC (pushbuf in GART, suffix RET), GROBJ M2MF/3D, foreign "
                   "class refused, NOTIFIEROBJ %s\n", c->name, failures == section ? "PASS" : "FAIL");
            section = failures;
            vram_map(&cl, c, 0);
            printf("%s VRAM MAP (D2 amendment): a VRAM object mapped through the layer's MAP is BAR1 of the owner's "
                   "client window, write-combined; the client's stores land in VRAM at the object's offset, the GPU's "
                   "writes reach the client (so far %u layer pages and %u BAR1 frames mapped) %s\n", c->name,
                   ram_frames, vram_frames, failures == section ? "PASS" : "FAIL");
            section = failures;
            triangle(&cl, c);
            indexed_triangle(&cl, c);
            hostile(&cl, c);
            ring_and_channels(&cl, c);
            objects_freed(&cl, c);
            section = failures;
            client_close(&cl, c);
        }
        libdrm_client(c, info.vram_available);
#ifdef NV30_MESA
        mesa_frame(c);
#endif
        unmap_all();
    }

    nv61_get_stats(nv, &st);
    linuxdrm_get_stats(DEV, &ls);
    CHECK(ls.bugs == 0 && ls.hangs == 0 && ls.quarantined == 0, "%s: layer bugs %u hangs %u quarantined %u (%s)",
          c->name, ls.bugs, ls.hangs, ls.quarantined, ls.last_bug);
    ret = nv61_unbind(nv);
    CHECK(ret == 0, "%s: nv61_unbind = %d", c->name, ret);
    {
        /* nouveau_hwmon_fini unregistered the device: nothing left over */
        struct nv61_hwmon_stats hs;
        nv61_hwmon_get_stats(NULL, &hs);
        unsigned registered = c->chipset >= 0x40;   /* hwmon_attributes: none on NV3x */
        CHECK(hs.devices == 0 && hs.files == 0 && hs.leftovers == hwmon_bound.leftovers &&
              hs.unregistered == hwmon_bound.unregistered + registered && hs.bad_unregisters == 0,
              "%s: hwmon after the unbind: %u devices %u files, %u leftovers, %u unregistered (bound %u), %u bad",
              c->name, hs.devices, hs.files, hs.leftovers, hs.unregistered, hwmon_bound.unregistered,
              hs.bad_unregisters);
        CHECK(nv61_attribute_next(nv, 0, &(struct nv61_attribute){0}) == -ENODEV, "%s: attributes after the unbind",
              c->name);
    }
    CHECK(H.g.vga[0][0][0x44] == fw_owner && H.g.vga[0][0][0x1f] == 0x99,
          "%s: unbound with CR44 %02x CR1F %02x (want the firmware owner %02x, locked 99)", c->name,
          H.g.vga[0][0][0x44], H.g.vga[0][0][0x1f], fw_owner);
    /* round 8: every io mapping of BAR1 the module made was ended by it */
    CHECK(iom.live == 0 && iom.refused == 2u * (unsigned)text_mode, "%s: %u BAR1 io maps left after the unbind "
          "(%u refused, want %d)", c->name, iom.live, iom.refused, 2 * text_mode);
    CHECK(!text_mode || strstr(logbuf, "Failed to map VRAM, cannot save/restore VGA fonts"),
          "%s: text mode without upstream's font-save refusal record", c->name);
    linuxdrm_get_stats(NULL, &ls);
    /* The first bind leaves exactly the caches Linux keeps for reuse: the
     * per-CPU radix-tree preload pool idr_preload fills in drm_minor_alloc
     * (RADIX_TREE_PRELOAD_SIZE = RADIX_TREE_MAX_PATH * 2 - 1 = 11 nodes for
     * 32-bit indices with RADIX_TREE_MAP_SHIFT 6, lib/radix-tree.c:45-46)
     * and the layer task's struct pid of the first open (port.c
     * ldrm_set_pid, reused while the pid stays the same). Later binds
     * leave nothing. */
    static int warm;
    long allowed = warm ? 0 : 12;
    CHECK(mallocs - before == allowed && runs_live == 0 && vmaps_live == 0,
          "%s: %ld allocations (allowed %ld), %u page runs, %u vmaps left", c->name, mallocs - before, allowed,
          runs_live, vmaps_live);
    if (mallocs - before != allowed)
        describe_since(mark);
    warm = 1;
    CHECK(H.g.errors == 0, "%s: model errors %u (%s)", c->name, H.g.errors, H.g.error);
    printf("%s teardown: nouveau_drm_remove through the layer, every allocation, page and mapping released "
           "(%u client mappings revoked by TTM, %u log lines with error words) %s\n", c->name, revocations, log_errors,
           failures == section ? "PASS" : "FAIL");
    if (failures && !H.verbose)
        printf("---- log ----\n%s-------------\n", logbuf);
    DEV = NULL;
    board_down();
}

static void ddx_stall(void *arg) { ((struct nv40gm *)arg)->stalled=1; }
static uint32_t ddx_register(void *arg,uint32_t offset) { return nv40gm_read(arg,offset); }
static void ddx_chip(const struct chip *c)
{
    if(failures)return;
    struct nv61_io io=make_io();
    struct nv61_config cfg=make_config(c);
    struct linuxdrm_owner owner=make_owner(c,HEAP_FIRST,HEAP_BYTES);
    struct nv61 *nv=NULL;
    CHECK(board_up(c,ROM_PROM)==0,"%s DDX model",c->name);
    H.g.dac_load=1;
    int e=nv61_bind_display(&io,&cfg,&owner,&nv);
    CHECK(!e && nv,"%s DDX provider bind %d",c->name,e);
    if(nv) {
        DEV=nv61_device(nv);NV=nv;
        struct gr3d *gr=calloc(1,sizeof(*gr));
        struct nv40gm_gr3d_ctx *gx=calloc(1,sizeof(*gx));
        CHECK(gx,"%s DDX 3D DMA context allocation",c->name);
        if(!gx)return;
        *gx=(struct nv40gm_gr3d_ctx){.g=&H.g,.chid=-1};
        CHECK(gr,"%s DDX 3D model allocation",c->name);
        if(!gr)return;
        gr3d_init(gr,c->cls3d>=0x4097,gx,nv40gm_gr3d_dma);
        H.g.gr3d=gr;H.g.gr3d_chid=-1;H.g.ddx_auto3d=1;
        int fault=getenv("NV30_DDX_FAULT")!=NULL;
        e=nouveau_ddx_model_run?nouveau_ddx_model_run(nv,c->pci_device,fault?ddx_stall:NULL,&H.g,ddx_register):-ENOSYS;
        CHECK(!e,"%s whole DDX (%d): %s",c->name,e,H.g.error);
        CHECK(!H.g.errors,"%s DDX model effects: %s",c->name,H.g.error);
        if(e) {
            printf("---- DDX provider log ----\n%s--------------------------\n",logbuf);
            return; /* Retain the failed board and its live backing until exit. */
        }
        if(fault) {
            CHECK(nv61_unbind(nv)<0,"%s stalled DDX must retain its device",c->name);
            return; /* Live quarantined resources remain reachable until process exit. */
        }
        struct nv61_stats stats;
        nv61_get_stats(nv,&stats);
        CHECK(stats.verified_pushes && !stats.refused_pushes,"%s DDX verified submissions, no refusal",c->name);
        CHECK(H.g.ddx_solids && H.g.ddx_copies && gr->triangles && gr->tex_fetches,
              "%s DDX must execute 2D and textured 3D effects",c->name);
        printf("%s DDX: %u verified pushes, %u refused, %u solids, %u copies, %u textured triangles, %u texture fetches PASS\n",
               c->name,stats.verified_pushes,stats.refused_pushes,H.g.ddx_solids,H.g.ddx_copies,gr->triangles,gr->tex_fetches);
        /* A failed DDX retains its live channel/mapping evidence. The
         * failing test process ends instead of freeing hardware backing. */
        e=nv61_unbind(nv);
        CHECK(!e,"%s DDX provider unbind",c->name);
        if(e)return;
        H.g.gr3d=NULL;free(gr);free(gx);
        DEV=NULL;NV=NULL;
    }
    board_down();
}

/* fx-nvops round A6: the owner's part of the DDX's Stand by
 * (nouveau61_platform.c pm_suspend_locked/pm_resume_locked) between its
 * LeaveVT and EnterVT, with the board's context lost; after the resume
 * nouveau forced every CRTC's mode again (nv04_display_init(resume) ->
 * drm_helper_resume_force_mode): the cleared timing and pixel-depth
 * registers hold the current mode's (dispnv04/crtc.c nv_crtc_mode_set_vga
 * CR01 = hdisplay / 8 - 1; nv_crtc_mode_set_regs CR28 pixel depth 3 for
 * 32 bpp, 2 for 16 bpp). */
static int ddx_pm_cycle(void *ctx, struct nv61 *nv, unsigned views, int phase)
{
    const struct chip *c = ctx;
    int section = failures, ret;
    unsigned losses = power_losses;
    memset(&pmt, 0, sizeof(pmt));
    CHECK(linuxdrm_device_hold_views(DEV, views + 1) == -EBUSY, "%s: DDX power: hold with %u views admitted",
          c->name, views + 1);
    ret = linuxdrm_device_hold_views(DEV, views);
    CHECK(ret == 0, "%s: DDX power: hold with the DDX's %u views = %d", c->name, views, ret);
    H.pm_loss = 1;
    ret = nv61_suspend(nv);
    CHECK(ret == 0 && pmt.d3 == 1 && (H.pmcsr & 3) == 3, "%s: DDX power %d: suspend = %d (power_ready %u, PMCSR %04x)",
          c->name, phase, ret, pmt.d3, H.pmcsr);
    ret = nv61_resume(nv);
    H.pm_loss = 0;
    CHECK(ret == 0 && pmt.d0 == 1 && power_losses == losses + 1 && (H.pmcsr & 3) == 0,
          "%s: DDX power %d: resume = %d", c->name, phase, ret);
    CHECK(linuxdrm_device_release(DEV) == 0, "%s: DDX power: release", c->name);
    uint8_t hde = phase ? 800 / 8 - 1 : 640 / 8 - 1, depth = phase ? 2 : 3;
    int head = H.g.vga[0][0][0x01] == hde ? 0 : H.g.vga[1][0][0x01] == hde ? 1 : -1;
    CHECK(head >= 0 && (H.g.vga[head][0][0x28] & 3) == depth, "%s: DDX power %d: the mode was not forced again "
          "(CR01 %02x/%02x, want %02x; CR28 %02x/%02x)", c->name, phase, H.g.vga[0][0][0x01], H.g.vga[1][0][0x01],
          hde, H.g.vga[0][0][0x28], H.g.vga[1][0][0x28]);
    CHECK(H.d3_accesses == 0 && !H.g.error[0], "%s: DDX power: model %s (%u D3hot accesses)", c->name, H.g.error,
          H.d3_accesses);
    return failures == section ? 0 : -1;
}

static void ddx_power_chip(const struct chip *c)
{
    if (failures || !nouveau_ddx_model_power) return;
    struct nv61_io io = make_io();
    struct nv61_config cfg = make_config(c);
    struct linuxdrm_owner owner = make_owner(c, HEAP_FIRST, HEAP_BYTES);
    struct nv61 *nv = NULL;
    CHECK(board_up(c, ROM_PROM) == 0, "%s DDX power model", c->name);
    H.g.dac_load = 1;
    H.pm_cap = 1;
    int e = nv61_bind_display(&io, &cfg, &owner, &nv);
    CHECK(!e && nv, "%s DDX power: provider bind %d", c->name, e);
    if (!nv) return;
    DEV = nv61_device(nv);
    NV = nv;
    struct gr3d *gr = calloc(1, sizeof(*gr));
    struct nv40gm_gr3d_ctx *gx = calloc(1, sizeof(*gx));
    CHECK(gr && gx, "%s DDX power: 3D model allocation", c->name);
    if (!gr || !gx) return;
    *gx = (struct nv40gm_gr3d_ctx){.g = &H.g, .chid = -1};
    gr3d_init(gr, c->cls3d >= 0x4097, gx, nv40gm_gr3d_dma);
    H.g.gr3d = gr; H.g.gr3d_chid = -1; H.g.ddx_auto3d = 1;
    e = nouveau_ddx_model_power(nv, c->pci_device, ddx_pm_cycle, (void *)c, ddx_register, &H.g);
    CHECK(!e, "%s whole DDX Stand by (%d): %s", c->name, e, H.g.error);
    if (e) {
        printf("---- DDX power log ----\n%s-----------------------\n", logbuf);
        return;   /* the failed board and its backing stay until exit */
    }
    struct nv61_stats st;
    nv61_get_stats(nv, &st);
    CHECK(st.pm_suspends == 2 && st.pm_resumes == 2 && !st.pm_refusals && !st.pm_resume_failures,
          "%s DDX power: stats %u/%u/%u/%u", c->name, st.pm_suspends, st.pm_resumes, st.pm_refusals,
          st.pm_resume_failures);
    e = nv61_unbind(nv);
    CHECK(!e, "%s DDX power: provider unbind %d", c->name, e);
    if (e) return;
    H.g.gr3d = NULL; free(gr); free(gx);
    DEV = NULL; NV = NULL;
    board_down();
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    memory_init();
    cookies = mmap(NULL, COOKIE_BYTES, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (cookies == MAP_FAILED) {
        printf("FAIL: cannot reserve the cookie range\n");
        return 1;
    }
    if (linuxdrm_init(&platform)) {
        printf("FAIL: linuxdrm_init\n");
        return 1;
    }
    /* NV40: instmem/nv40.c:127-140 with 6 vertex units; NV34: instmem/nv04.c
     * 512 KiB. Clocks and temperatures as round 2 established them. */
    const struct chip nv40 = {
        "NV40", 0x040000a1, 0x0040, 0x40, 0x40, 0x05,
        ((0x6aa0u * 6 + 16 * 1024) * 32 + 1024 * 1024 + 4095) & ~4095u,
        0x406e, 0x4097, 0x4497, {0x05, 0x40, 0x02, 0x13, 0x01}, 399600, 399600, 548100, -19, 0,
    };
    const struct chip nv34 = {
        "NV34", 0x034000a1, 0x0322, 0x34, 0x30, 0x04, 512 * 1024,
        0x176e, 0x0697, 0x4097, {0x04, 0x34, 0x20, 0x56, 0x00}, -19, -19, -19, -19, 0,
    };
    /* PCX identities from nvkm/engine/device/pci.c:843-846; the GPU is
     * identified by PMC_BOOT_0 (base.c), with NV04 instance memory and
     * MMU, NV17 FIFO, and the original NV34/NV35 graphics class. PCIe
     * capabilities do not turn an NV3x into an NV40 or require BAR2. */
    const struct chip pcx34 = {
        "PCX-NV34", 0x034000a1, 0x00fc, 0x34, 0x30, 0x04, 512 * 1024,
        0x176e, 0x0697, 0x4097, {0x04, 0x34, 0x20, 0x56, 0x00}, -19, -19, -19, -19, 1,
    };
    const struct chip pcx35 = {
        "PCX-NV35", 0x035000a1, 0x00fb, 0x35, 0x30, 0x04, 512 * 1024,
        0x176e, 0x0497, 0x4097, {0x04, 0x35, 0x20, 0x56, 0x00}, -19, -19, -19, -19, 1,
    };
    const struct chip pcx36 = {
        "PCX-NV36", 0x036000a1, 0x00fa, 0x36, 0x30, 0x04, 512 * 1024,
        0x176e, 0x0497, 0x4097, {0x04, 0x36, 0x20, 0x56, 0x00}, -19, -19, -19, -19, 1,
    };
    const struct chip pcx40 = {
        "PCX-NV40", 0x040000a1, 0x00f9, 0x40, 0x40, 0x05,
        ((0x6aa0u * 6 + 16 * 1024) * 32 + 1024 * 1024 + 4095) & ~4095u,
        0x406e, 0x4097, 0x4497, {0x05, 0x40, 0x02, 0x13, 0x01}, 399600, 399600, 548100, -19, 1,
    };
    /* 00f1 is a native NV43 behind AGP HSI (the reverse bridge). Its
     * nv41_mmu_new follows PCI capabilities and uses the NV04 MMU. */
    const struct chip hsi43 = {
        "HSI-NV43", 0x043000a1, 0x00f1, 0x43, 0x40, 0x05,
        ((0x4a40u * 6 + 16 * 1024) * 32 + 1024 * 1024 + 4095) & ~4095u,
        0x406e, 0x4097, 0x4497, {0x05, 0x43, 0x02, 0x13, 0x01}, 399600, 399600, 548100, -19, 0,
    };
    /* Round 5: a mutant run of test_nv30_port.py (one safeguard taken out
     * of a scratch copy of vpush.c) needs only the client sections. */
    /* Round 5 (GeForce 7): G73 (NV4B, 7600 GT: CURIE 0x4097, the NV41 PCIE
     * GART, nv49 fb) and G72 (NV46, 7300 LE: CURIE 0x4497, the NV44 GART, nv46
     * fb); RAMIN reservations of instmem/nv40.c:168-176 with the model's 6
     * vertex units (0x4a40 for NV4B, 0x4980 for nv44-class NV46). */
    const struct chip nv4b = {
        "NV4B", 0x04b000a1, 0x0391, 0x4b, 0x40, 0x05,
        ((0x4a40u * 6 + 16 * 1024) * 32 + 1024 * 1024 + 4095) & ~4095u,
        0x406e, 0x4097, 0x4497, {0x05, 0x4b, 0x02, 0x13, 0x01}, 399600, 399600, 548100, 42, 1,   /* fx-nvops: a calibrated sensor (vbios_build) */
    };
    const struct chip nv46 = {
        "NV46", 0x046000a1, 0x01d1, 0x46, 0x40, 0x05,
        ((0x4980u * 6 + 16 * 1024) * 32 + 1024 * 1024 + 4095) & ~4095u,
        0x406e, 0x4497, 0x4097, {0x05, 0x46, 0x02, 0x13, 0x01}, 399600, 399600, 548100, 42, 1,   /* fx-nvops: a calibrated sensor (vbios_build) */
    };
    /* Round 6: G70 (NV47, 7800 GTX: nv47_chipset, nv41 MMU, nv47 fb with
     * nv41 RAM), G71 (NV49, 7900 GT/GTO: nv49_chipset, nv41 MMU, nv49 fb)
     * and the AGP NV44A (NV4A, GeForce 6200 AGP: nv4a_chipset, the NV04 MMU
     * and its PCI scatter-gather ctxdmas instead of a PCIE GART, nv44 fb/mc,
     * nv44-class PGRAPH and RAMFC) (engine/device/base.c:654-729); RAMIN
     * reservations of instmem/nv40.c:168-176 (nv44_gr_class, gr/nv40.h:39-45:
     * 0x4a40 for NV47/NV49, 0x4980 for NV4A); Mesa's class per chipset
     * (nv30_screen.c:43-48: CURIE_4097_CHIPSET 0x0baf, CURIE_4497_CHIPSET
     * 0x5450). */
    const struct chip nv47 = {
        "NV47", 0x047000a1, 0x0091, 0x47, 0x40, 0x05,
        ((0x4a40u * 6 + 16 * 1024) * 32 + 1024 * 1024 + 4095) & ~4095u,
        0x406e, 0x4097, 0x4497, {0x05, 0x47, 0x02, 0x13, 0x01}, 399600, 399600, 548100, -19, 1,
    };
    const struct chip nv49 = {
        "NV49", 0x049000a1, 0x0291, 0x49, 0x40, 0x05,
        ((0x4a40u * 6 + 16 * 1024) * 32 + 1024 * 1024 + 4095) & ~4095u,
        0x406e, 0x4097, 0x4497, {0x05, 0x49, 0x02, 0x13, 0x01}, 399600, 399600, 548100, -19, 1,
    };
    const struct chip nv4a = {
        "NV4A", 0x04a000a1, 0x0221, 0x4a, 0x40, 0x05,
        ((0x4980u * 6 + 16 * 1024) * 32 + 1024 * 1024 + 4095) & ~4095u,
        0x406e, 0x4497, 0x4097, {0x05, 0x4a, 0x02, 0x13, 0x01}, 399600, 399600, 548100, -19, 0,
    };
    /* fx-nvops round A6: the C61 IGP (GeForce 6150SE nForce 430, 03d0;
     * engine/device/base.c:758-781 nv4c_chipset: nv46 fb with nv44 RAM on
     * the UMA size register, nv44 MMU, nv40 instmem, CURIE 0x4497,
     * nv44_gr_class reservation). The real IGP has no AGP or PCI Express
     * capability (nvkm then types it PCI); the model gives it the PCI
     * Express one, which selects the same nv44 MMU (mmu/nv44.c:68-70). */
    const struct chip c61 = {
        "C61", 0x04c000a1, 0x03d0, 0x4c, 0x40, 0x05,
        ((0x4980u * 6 + 16 * 1024) * 32 + 1024 * 1024 + 4095) & ~4095u,
        0x406e, 0x4497, 0x4097, {0x05, 0x4c, 0x02, 0x13, 0x01}, 399600, 399600, 548100, -19, 1,
    };
    int mutant_run = getenv("NV30_MUTANT_RUN") != NULL;
    /* Round 6: test_nv30_port.py runs the G7x/NV44A set in a second
     * process (a second boot for the layer's per-boot record budget). */
    const char *set = getenv("NV30_CHIP_SET");
    if (getenv("NV30_PM_ONLY")) {
        /* round A6: the power mutants' run (test_nv30_port.py PM_MUTANTS) */
        test_power(&nv40);
        if (failures) {
            printf("%d check(s) FAILED\n", failures);
            return 1;
        }
        printf("nv30 port: power PASS\n");
        return 0;
    }
    if (getenv("NV30_PM_FAULT")) {
        /* round A6: the failed resume retains its device: its own boot */
        int r = test_power_fault(&nv40);
        if (r || failures) {
            printf("%d check(s) FAILED\n", failures);
            return 1;
        }
        printf("nv30 port: failed resume PASS\n");
        return 0;
    }
    if (getenv("NV30_DDX_MODEL")) {
        /* round A6: ddx_power_chip, the DDX's Stand by, once per set */
        if (getenv("NV30_DDX_FAULT")) ddx_chip(&nv40);
        else if (set && !strcmp(set,"pcx")) { ddx_chip(&pcx34);ddx_chip(&pcx35);ddx_chip(&pcx36);ddx_power_chip(&pcx36); }
        else if (set && !strcmp(set,"hsi")) { ddx_chip(&pcx40);ddx_chip(&hsi43);ddx_power_chip(&hsi43); }
        else if (set && !strcmp(set,"g7x")) { ddx_chip(&nv47);ddx_chip(&nv49);ddx_chip(&nv4a);ddx_power_chip(&nv4a); }
        else { ddx_chip(&nv40);ddx_chip(&nv34);ddx_chip(&nv4b);ddx_chip(&nv46);ddx_power_chip(&nv40);ddx_power_chip(&nv34); }
    } else if (set && !strcmp(set, "hsi")) {
        test_chip(&pcx40, ROM_PROM);
        test_chip(&hsi43, ROM_PROM);
        test_dos_handoff(&hsi43);
        test_power(&hsi43);        /* round A6: a native NV43 behind the AGP HSI bridge */
    } else if (set && !strcmp(set, "pcx")) {
        test_chip(&pcx34, ROM_PROM);
        test_chip(&pcx35, ROM_PROM);
        test_chip(&pcx36, ROM_PROM);
        test_dos_handoff(&pcx34);
        test_dos_handoff(&pcx36);
        test_power(&pcx36);        /* round A6: an NV3x on PCI Express */
    } else if (set && !strcmp(set, "g7x")) {
        test_chip(&nv47, ROM_PROM);
        test_chip(&nv49, ROM_PROM);
        test_chip(&nv4a, ROM_PROM);
        test_dos_handoff(&nv4a);   /* the AGP NV44A: NV04 MMU, nv44-class RAMFC */
        test_dos_handoff(&nv49);   /* a PCIe G71: the NV41 PCIE GART */
        test_above_bar1(&nv49);    /* round 10: a G71 with more VRAM than BAR1 */
        test_power(&nv49);         /* round A6: the NV41 PCIE GART */
        test_power(&nv4a);         /* round A6: NV44A, the NV04 MMU's scatter-gather ctxdmas */
    } else {
        if (!mutant_run)
            test_refusals();
        test_chip(&nv40, ROM_PROM);
        test_chip(&nv34, ROM_PROM);
        if (!mutant_run) {
            test_chip(&nv40, ROM_PCI);
            test_chip(&nv34, ROM_PLATFORM);
            test_chip(&nv4b, ROM_PROM);
            test_chip(&nv46, ROM_PROM);
        }
        test_dos_handoff(&nv40);
        test_dos_handoff(&nv34);
        test_above_bar1(&nv40);    /* round 10: an AGP NV40 with more VRAM than BAR1 (the mutants' run) */
        if (!mutant_run) {
            test_power(&nv40);     /* round A6: Stand by of the module */
            test_power(&nv34);
            test_power(&nv46);     /* the NV44 PCIE GART the IGPs use */
            test_power(&c61);      /* an IGP identity (nv4c_chipset) */
        }
    }
    /* Run after the first real device has filled the original radix preload
     * and PID caches. The encoder fixture must leave no additional storage
     * on either of two complete cycles. A fault boot retains its device. */
    if (!getenv("NV30_DDX_FAULT") && !failures) for (unsigned cycle=0;cycle<2;cycle++) {
        long before_encoders=mallocs;
        int encoders=linuxdrm_call(nv61_test_encoders,NULL);
        CHECK(!encoders && mallocs==before_encoders,
              "original CH7006/SiI164 encoder test=%d allocation delta=%ld",encoders,mallocs-before_encoders);
        if (encoders || mallocs!=before_encoders) return 1;
        puts("original v6.1.100 CH7006/SiI164: probe, mode, DPMS, save/restore, dual link, ID refusal/rebind and cleanup PASS");
    }
    if (!getenv("NV30_DDX_FAULT") && !failures) for (unsigned phase=0;phase<2;phase++) {
        unsigned injected=0;
        for (unsigned point=1;point<200;point++) {
            struct nv30t_encoder_failure test={phase,point,encoder_inject};
            long before=mallocs;
            int ret=linuxdrm_call(nv61_test_encoders_failure,&test);
            CHECK(!ret && mallocs==before,"encoder failure phase=%u point=%u ret=%d allocations=%ld",
                  phase,point,ret,mallocs-before);
            if (ret || mallocs!=before) return 1;
            if (!encoder_injected) break;
            injected++;
        }
        CHECK(injected>=(phase?20u:2u),"encoder phase %u covered only %u allocations",phase,injected);
        printf("original encoder allocation failures phase=%u: %u injections, balanced teardown PASS\n",phase,injected);
    }
    if (!getenv("NV30_DDX_FAULT") && (!getenv("NV30_DDX_MODEL") || !failures)) munmap(cookies, COOKIE_BYTES);
    if (failures) {
        printf("%d check(s) FAILED\n", failures);
        return 1;
    }
    printf("nv30 port: all checks PASS\n");
    return 0;
}
