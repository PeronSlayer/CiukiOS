/* SPDX-License-Identifier: MIT
 * fx-mesanv stage 2: the Linux v3.3 nouveau DRM port on the host model of
 * an NV04-NV2x adapter (nouveau_gpu_model.h), for the ten chipsets of the
 * family. Per chipset: the original module load (nouveau_load and
 * nouveau_card_init including VBIOS and PM, without KMS display), the owner
 * reservation outside the heap, the display server's DRI2 buffers and 2D
 * channel, a client driving the original ioctl handlers through the copied
 * wire records (getparam, channel, objects, GEM, relocated push buffers,
 * CPU prep/fini, flink/open/close), interrupts (PFIFO software methods,
 * fences, NV04/NV1x PGRAPH context switches, NV04 trapped methods), TTM
 * moves through M2MF, SWAP and PRESENT through the 2D engine (checked
 * pixel for pixel in the model's VRAM), refusals, and an unload that
 * returns every page and allocation. Additional modes force PCI-ROM fallback,
 * execute the original INIT_COMPUTE_MEM scripts over an exclusive BAR1 lease,
 * and refuse that lease. These are port-service model tests; the production
 * nv2d owner does not supply the KMS whole-aperture lease. */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <signal.h>
#include <unistd.h>
#include <sanitizer/common_interface_defs.h>
#include "nouveau_gpu_model.h"
#include "nv_mesa.h"
#include "src/kernel/drivers/video/linuxdrm/linuxdrm.h"
#include "drm.h"
#include "nouveau_drm.h"
#include "sdk/mesa/drivers/nouveau/wire.h"
#include "src/kernel/drivers/video/nv2d/ddx_vieux.h"

static struct nvgm gpu;
static long live_allocs;
static unsigned bus_master;
static int verbose, failed, unposted, pci_rom, compute_mem, refuse_mem;
static int deferred_heap, deferred_refuse;
static int display_test;
static int bridge_test;
#ifdef NVGM_DDX
int nouveau_ddx_vieux_model_run(struct nv_mesa *, uint16_t, uint32_t (*)(void *,uint32_t),void *);
#endif
static unsigned heap_acquisitions;
static int pm_test, pm_no_cap;
static const char *pm_fault;
static struct nv_mesa_io pm_run_io;
static unsigned heap_live, heap_releases;
static uint32_t pm_config[64];
static bool pm_suspending, pm_resuming, irq_quiet_probe;
static int t_suspend(struct nv_mesa *nv)
{
    pm_suspending = true;
    int e = nv_mesa_suspend(nv);
    pm_suspending = false;
    return e;
}
static int t_resume(struct nv_mesa *nv, struct nv_mesa_scanout *out)
{
    pm_resuming = true;
    int e = nv_mesa_resume(nv, out);
    pm_resuming = false;
    return e;
}
static int (*irq_callback)(void *);
static int t_pci_read(void *ctx, uint16_t bdf, unsigned offset, unsigned width, uint32_t *out)
{
    (void)ctx; assert(pm_test && !bdf && offset < 256 && width && !(offset & (width - 1)));
    if (pm_fault && !strcmp(pm_fault,"pci-power") && heap_releases && offset==0x44) return -EIO;
    *out = pm_config[offset / 4] >> ((offset & 3) * 8);
    if (width < 4) *out &= (1u << (width * 8)) - 1;
    return 0;
}
static int t_pci_write(void *ctx, uint16_t bdf, unsigned offset, unsigned width, uint32_t value)
{
    (void)ctx; assert(pm_test && !bdf && offset < 256 && width && !(offset & (width - 1)));
    if (pm_fault && !strcmp(pm_fault,"pci-restore") && heap_releases && offset==0x14) return -EIO;
    uint32_t mask = width == 4 ? UINT32_MAX : (1u << (width * 8)) - 1;
    pm_config[offset / 4] = (pm_config[offset / 4] & ~(mask << ((offset & 3) * 8))) | (value & mask) << ((offset & 3) * 8);
    if (offset == 4) bus_master = !!(value & 4);
    if (offset == 0x44 && (value & 3) == 3) {
        assert(!heap_live && !(pm_config[1] & 7) && !irq_callback);
        memset(gpu.vram, 0xa5, gpu.vram_bytes); memset(gpu.ramin, 0, sizeof(gpu.ramin));
        pm_config[4] = pm_config[5] = 0; /* BARs lose state in D3 */
    }
    return 0;
}
static int t_heap_release(void *ctx)
{ (void)ctx; assert(pm_test && heap_live && !bus_master && !irq_callback); if (pm_fault && !strcmp(pm_fault,"release")) return -EIO; heap_live = 0; heap_releases++; return 0; }
static int scanout_test, scanout_dcb;
static unsigned hsync_samples;
static int scanout_bad_start;
static int scanout_oom, scanout_active, scanout_injected;
static unsigned scanout_fail_point, scanout_allocations;
static unsigned flip_oom_point;
static unsigned kms_fail_point, kms_allocations;
static unsigned kms_refused, kms_recovered;
static bool kms_active, kms_injected;
/* Original nouveau_mxm_init on a VBIOS without a BIT 'x' MXM table. */
static unsigned mxm_absent;
static uint8_t rom_image[65536];
static uint32_t rom_bytes;
static unsigned rom_copies, bios_maps, bios_unmaps;
static int mismatch_hang;
static int rom_owner_fault;
static int aperture_fault, aperture_error;
static int routed, detach_refused, route_error;
static uint32_t extra_pmc;
static int (*irq_callback)(void *);
static void *irq_context;
static unsigned irq_dispatches;
static unsigned platform_ac;
static void probe_pm_irq(int (*service)(void *), void *context)
{
    irq_quiet_probe = true;
    assert(service(context) == -EBUSY);
    irq_quiet_probe = false;
}
static int t_environment(void *ctx, struct nv_mesa_environment *out)
{
    (void)ctx;
    *out = (struct nv_mesa_environment){.power_provider = 1, .ac = platform_ac,
        .backlight_current = UINT32_MAX, .backlight_percent = UINT32_MAX, .lid = UINT32_MAX};
    return 0;
}
static int t_irq_attach(void *ctx, int (*service)(void *), void *private_context)
{
    (void)ctx;
    if (!routed) return -ENODEV;
    if (pm_fault && !strcmp(pm_fault,"irq") && heap_acquisitions>1) return -EIO;
    assert(!irq_callback && service && private_context && !gpu.regs[NV03_PMC_INTR_EN_0 / 4]);
    if (pm_resuming) probe_pm_irq(service, private_context);
    irq_callback = service; irq_context = private_context;
    return 0;
}
static int t_irq_detach(void *ctx)
{
    (void)ctx;
    assert(irq_callback && !gpu.regs[NV03_PMC_INTR_EN_0 / 4]);
    if (pm_suspending) probe_pm_irq(irq_callback, irq_context);
    if (detach_refused) return -EBUSY;
    irq_callback = NULL; irq_context = NULL;
    return 0;
}
static int t_irq_status(void *ctx) { (void)ctx; return route_error; }
static int t_rom_copy(void *c, void *out, uint32_t capacity)
{
    (void)c;
    rom_copies++;
    if (rom_owner_fault) return -EIO;
    if (!rom_bytes) return -ENODEV;
    assert(rom_bytes <= capacity);
    memcpy(out, rom_image, rom_bytes);
    return (int)rom_bytes;
}
static void *t_bios_fb_map(void *c, uint32_t bytes)
{
    (void)c;
    assert(bytes == gpu.vram_bytes && (!gpu.pages_live || pm_test));
    if (pm_test) assert(!heap_live);
    if (pm_fault && !strcmp(pm_fault,"post") && heap_releases) return NULL;
    bios_maps++;
    if (aperture_fault == 1) { aperture_error = -EIO; return NULL; }
    return refuse_mem ? NULL : gpu.vram;
}
static void t_bios_fb_unmap(void *c, void *mapping, uint32_t bytes)
{
    (void)c;
    assert(mapping == gpu.vram && bytes == gpu.vram_bytes);
    bios_unmaps++;
    if (aperture_fault == 2) aperture_error = -EIO;
}
static int t_bios_fb_status(void *c) { (void)c; return aperture_error; }
static int t_heap_acquire(void *c, uint32_t first, uint32_t bytes, volatile uint8_t **out)
{
    (void)c;
    assert(deferred_heap && (!gpu.pages_live || pm_test) && bios_maps==bios_unmaps && bios_maps>=1);
    if (pm_test) assert(!heap_live);
    assert(gpu.regs[0x1100/4]==0x1badb002u && first==(2u<<20) && bytes==gpu.vram_bytes-(3u<<20));
    heap_acquisitions++;
    *out=NULL;
    if (deferred_refuse || (pm_fault && !strcmp(pm_fault,"heap") && heap_releases)) return -ENOMEM;
    *out=gpu.vram+first;
    if (pm_test) heap_live=1;
    return 0;
}
static char fault_record[256];
#define STAGE(s) do { if (verbose) fprintf(stderr, "== %s\n", s); } while (0)

/* Live allocations with their call sites, printed if any survives an unload
 * (frame pointers are kept, so the outer return addresses are valid). */
#pragma clang diagnostic ignored "-Wframe-address"
#define TRACKED 65536
static struct { void *p; void *site[3]; size_t n; } tracked[TRACKED];
static void *t_alloc(void *c, size_t n)
{
    (void)c;
    if (scanout_active && ++scanout_allocations == scanout_fail_point) { scanout_injected = 1; return NULL; }
    if (kms_active && ++kms_allocations == kms_fail_point) { kms_injected = true; return NULL; }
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
static uint32_t t_read(void *c, uint32_t o)
{
    (void)c;
    assert(!irq_quiet_probe);
    if (scanout_test && o == 0x6013dau) return ++hsync_samples & 1u;
    if (scanout_test && (o == 0x680608u || o == 0x682608u || o == 0x680670u))
        return nvgm_read(&gpu, o) | (1u << 28);
    return nvgm_read(&gpu, o) | (o==NV03_PMC_INTR_0 ? extra_pmc : 0);
}
static void t_write(void *c, uint32_t o, uint32_t v)
{
    (void)c;
    assert(!irq_quiet_probe);
    if (scanout_bad_start && (o == 0x600800u || o == 0x602800u)) return;
    nvgm_write(&gpu, o, v);
}
static uint8_t t_read8(void *c, uint32_t o)
{
    (void)c;
    assert(!irq_quiet_probe);
    /* Original analog load detection samples HBLANK transitions and the
     * DAC comparator. Model a connected analog monitor, without overriding
     * connector functions or inserting synthetic modes in the driver. */
    if (scanout_test && (o == 0x6013dau || o == 0x6013bau)) return ++hsync_samples & 1u;
    if (scanout_test && o == 0x6013c2u) return 0x10u;
    return nvgm_read8(&gpu, o);
}
static void t_write8(void *c, uint32_t o, uint8_t v) { (void)c; assert(!irq_quiet_probe); nvgm_write8(&gpu, o, v); }
static uint64_t t_now(void *c) { (void)c; return gpu.now_ns; }
static void t_delay(void *c, unsigned us) { (void)c; gpu.now_ns += (uint64_t)us * 1000u; }
static void *t_dma_alloc(void *c, uint32_t *bus) { (void)c; return nvgm_page_alloc(&gpu, bus); }
static void t_dma_free(void *c, void *p, uint32_t bus) { (void)c; nvgm_page_free(&gpu, p, bus); }
static int t_bus_master(void *c, int on) { (void)c; bus_master = (unsigned)on; if (pm_test) pm_config[1] = (pm_config[1] & ~4u) | (on ? 4u : 0); return 0; }
static void t_step(void *c) { (void)c; gpu.now_ns += 1000; nvgm_pump(&gpu); }
static void t_log(void *c, const char *line) {
    (void)c;
    if (strstr(line, "nouveau port: KMS initialization complete")) kms_active = false;
    else if (strstr(line, "nouveau port: KMS initialization")) { kms_allocations = 0; kms_active = true; }
    if (mismatch_hang && strstr(line, "detected, owner says")) gpu.hung = 1;
    if (strstr(line, "quarantine reason=")) snprintf(fault_record, sizeof(fault_record), "%s", line);
    if (strstr(line, "MXM: no VBIOS data, nothing to do")) mxm_absent++;
    if (verbose) fprintf(stderr, "%s", line);
}
static unsigned cpu_reserve_refuse, cpu_bind_refuse;
static void *t_cpu_reserve(void *ctx, uint32_t bytes)
{ (void)ctx; if(cpu_reserve_refuse){cpu_reserve_refuse--;return NULL;}return nvgm_cpu_reserve(&gpu, bytes); }
static int t_cpu_bind(void *ctx, void *view, const uint32_t *frames, uint32_t count, int iomem)
{ (void)ctx; if(frames && cpu_bind_refuse){cpu_bind_refuse--;return -ENOMEM;}return nvgm_cpu_bind(&gpu, view, frames, count, iomem); }
static void t_cpu_release(void *ctx, void *view, uint32_t bytes)
{ (void)ctx; nvgm_cpu_release(&gpu, view, bytes); }
static const struct nv_mesa_io io = {
    .cpu_reserve = t_cpu_reserve, .cpu_bind = t_cpu_bind, .cpu_release = t_cpu_release,
    .alloc = t_alloc, .free = t_free, .read = t_read, .write = t_write, .read8 = t_read8, .write8 = t_write8,
    .now_ns = t_now, .delay_us = t_delay, .dma_alloc = t_dma_alloc, .dma_free = t_dma_free,
    .bus_master = t_bus_master, .step = t_step, .log = t_log,
    .rom_copy = t_rom_copy, .bios_fb_map = t_bios_fb_map, .bios_fb_unmap = t_bios_fb_unmap,
    .bios_fb_status = t_bios_fb_status,
    .irq_attach = t_irq_attach, .irq_detach = t_irq_detach, .irq_status = t_irq_status,
    .heap_acquire = t_heap_acquire, .environment = t_environment,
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

static int display_ioctl(struct nv_mesa_display_file *f, uint32_t cmd, void *arg)
{ return nv_mesa_display_ioctl(f, cmd, arg, (cmd >> 16) & 0x3fff); }
static void display_relocate(struct nv_mesa_display_file *file, uint32_t handle, void *pixels, uint32_t bytes)
{
    struct drm_nouveau_channel_alloc channel = {.fb_ctxdma_handle=0xabcdef01,.tt_ctxdma_handle=0xabcdef02};
    assert(!display_ioctl(file,DRM_IOCTL_NOUVEAU_CHANNEL_ALLOC,&channel));
    struct drm_nouveau_gem_new pushbo={.info={.size=4096,.domain=NOUVEAU_GEM_DOMAIN_VRAM}};
    assert(!display_ioctl(file,DRM_IOCTL_NOUVEAU_GEM_NEW,&pushbo));
    struct nv_mesa_display_map *view=NULL;
    void *commands=NULL;
    assert(!nv_mesa_display_map(file,pushbo.info.map_handle,4096,&commands,&view));
    memset(commands,0,4096);
    struct drm_nouveau_gem_pushbuf suffix={.channel=(uint32_t)channel.channel};
    assert(!display_ioctl(file,DRM_IOCTL_NOUVEAU_GEM_PUSHBUF,&suffix));
    for (unsigned cycle=0;cycle<4;cycle++) {
        memcpy((char *)commands+8,&suffix.suffix0,4);
        memcpy((char *)commands+12,&suffix.suffix1,4);
        uint32_t domain=cycle&1 ? NOUVEAU_GEM_DOMAIN_VRAM : NOUVEAU_GEM_DOMAIN_GART;
        struct drm_nouveau_gem_pushbuf_bo buffers[2]={
            {.handle=pushbo.info.handle,.read_domains=NOUVEAU_GEM_DOMAIN_VRAM,.valid_domains=NOUVEAU_GEM_DOMAIN_VRAM},
            {.handle=handle,.read_domains=domain,.valid_domains=domain}};
        struct drm_nouveau_gem_pushbuf_push push={.bo_index=0,.length=16};
        struct drm_nouveau_gem_pushbuf submit={.channel=(uint32_t)channel.channel,.nr_buffers=2,
            .buffers=(uintptr_t)buffers,.nr_push=1,.push=(uintptr_t)&push,
            .suffix0=suffix.suffix0,.suffix1=suffix.suffix1};
        assert(!display_ioctl(file,DRM_IOCTL_NOUVEAU_GEM_PUSHBUF,&submit));
        suffix.suffix0=submit.suffix0;suffix.suffix1=submit.suffix1;
        struct drm_nouveau_gem_cpu_prep prep={.handle=handle};
        assert(!display_ioctl(file,DRM_IOCTL_NOUVEAU_GEM_CPU_PREP,&prep));
        struct drm_nouveau_gem_info info={.handle=handle};
        assert(!display_ioctl(file,DRM_IOCTL_NOUVEAU_GEM_INFO,&info) && info.domain==domain);
        for (unsigned i=0;i<bytes;i++) assert(((uint8_t *)pixels)[i]==(uint8_t)(0x73+cycle));
        memset(pixels,0x74+cycle,bytes);
        struct drm_nouveau_gem_cpu_fini fini={.handle=handle};
        assert(!display_ioctl(file,DRM_IOCTL_NOUVEAU_GEM_CPU_FINI,&fini));
    }
    memset(pixels,0x73,bytes);
    assert(!nv_mesa_display_unmap(view));
    struct drm_gem_close close={.handle=pushbo.info.handle};
    assert(!display_ioctl(file,DRM_IOCTL_GEM_CLOSE,&close));
    struct drm_nouveau_channel_free free_channel={.channel=channel.channel};
    assert(!display_ioctl(file,DRM_IOCTL_NOUVEAU_CHANNEL_FREE,&free_channel));
    puts("native display view: four original VRAM/GART placement moves, noncontiguous pages, stable VA, coherent CPU stores and GPU copies PASS");
}
static void display_files(struct nv_mesa *nv, uint16_t identity)
{
    struct nv_mesa_display_file *master = NULL, *client = NULL, *extra = NULL;
    long baseline = live_allocs;
    unsigned refused = 0;
    for (unsigned point = 1; point < 12; point++) {
        scanout_active = 1; scanout_allocations = 0; scanout_fail_point = point;
        int ret = nv_mesa_display_open(nv, 1, &master);
        scanout_active = 0; scanout_fail_point = 0;
        if (!ret) { assert(!nv_mesa_display_close(master)); master = NULL; break; }
        assert(ret == -ENOMEM && !master && live_allocs == baseline);
        refused++;
    }
    assert(refused >= 5);
    assert(nv_mesa_display_open(nv, 0, &client) == -EACCES && !client);
    assert(!nv_mesa_display_open(nv, 1, &master) && master);
    assert(nv_mesa_display_open(nv, 1, &extra) == -EBUSY && !extra);
    assert(nv_mesa_destroy(nv) == -EBUSY);
    assert(nv_mesa_suspend(nv) == -EBUSY);
    struct nv_mesa_scanout frame;
    assert(nv_mesa_kms_set(nv, 0, 640, 480, 4, &frame) == -EBUSY);
    assert(nv_mesa_kms_flip(nv, 1, &frame) == -EBUSY);
    assert(nv_mesa_kms_restore(nv) == -EBUSY);
    assert(nv_mesa_kms_cpu(nv, 0, &frame) == -EBUSY);
    char name[16] = {0};
    struct drm_version version = {.name_len = sizeof(name), .name = name};
    assert(!display_ioctl(master, DRM_IOCTL_VERSION, &version));
    assert(!strcmp(name, "nouveau") && version.version_major == 0 && version.version_patchlevel == 16);
    struct drm_nouveau_getparam pci_param = {.param = NOUVEAU_GETPARAM_PCI_DEVICE};
    assert(!display_ioctl(master, DRM_IOCTL_NOUVEAU_GETPARAM, &pci_param) && pci_param.value == identity);
    struct drm_mode_card_res res = {0};
    assert(!display_ioctl(master, DRM_IOCTL_MODE_GETRESOURCES, &res));
    assert(res.count_crtcs && res.count_connectors && res.count_encoders);
    uint32_t crtcs[4] = {0}, connectors[8] = {0}, encoders[8] = {0};
    res.crtc_id_ptr = (uintptr_t)crtcs; res.connector_id_ptr = (uintptr_t)connectors; res.encoder_id_ptr = (uintptr_t)encoders;
    assert(!display_ioctl(master, DRM_IOCTL_MODE_GETRESOURCES, &res));
    assert(crtcs[0] && connectors[0] && encoders[0]);
    struct drm_mode_get_connector connector = {.connector_id = connectors[0]};
    assert(!display_ioctl(master, DRM_IOCTL_MODE_GETCONNECTOR, &connector));
    assert(connector.count_modes && connector.count_props);
    assert(!nv_mesa_display_open(nv, 0, &client));
    assert(display_ioctl(client, DRM_IOCTL_MODE_GETRESOURCES, &res) == -EACCES);
    assert(display_ioctl(client, DRM_IOCTL_SET_MASTER, NULL) == -EACCES);
    struct drm_auth auth = {0};
    baseline = live_allocs;
    scanout_active = 1; scanout_allocations = 0; scanout_fail_point = 1;
    assert(display_ioctl(client, DRM_IOCTL_GET_MAGIC, &auth) == -ENOMEM && !auth.magic);
    scanout_active = 0; scanout_fail_point = 0;
    assert(live_allocs == baseline);
    assert(!display_ioctl(client, DRM_IOCTL_GET_MAGIC, &auth) && auth.magic);
    assert(!display_ioctl(master, DRM_IOCTL_AUTH_MAGIC, &auth));
    assert(display_ioctl(master, DRM_IOCTL_AUTH_MAGIC, &auth) == -EINVAL);
    struct drm_nouveau_gem_new bo = {.info = {.size = 12288, .domain = NOUVEAU_GEM_DOMAIN_VRAM}};
    assert(!display_ioctl(master, DRM_IOCTL_NOUVEAU_GEM_NEW, &bo));
    struct drm_gem_flink name_req = {.handle = bo.info.handle};
    assert(!display_ioctl(master, DRM_IOCTL_GEM_FLINK, &name_req) && name_req.name);
    struct drm_gem_open imported = {.name = name_req.name};
    assert(!display_ioctl(client, DRM_IOCTL_GEM_OPEN, &imported) && imported.handle);
    struct drm_gem_flink forbidden = {.handle = imported.handle};
    assert(display_ioctl(client, DRM_IOCTL_GEM_FLINK, &forbidden) == -EACCES);
    struct nv_mesa_display_map *map = NULL, *bad = NULL;
    void *pixels = NULL, *no_pixels = NULL;
    assert(nv_mesa_display_map(master, bo.info.map_handle, bo.info.size + 1, &no_pixels, &bad) == -EINVAL && !bad && !no_pixels);
    assert(nv_mesa_display_map(master, bo.info.map_handle + 4096, 4096, &no_pixels, &bad) == -EINVAL && !bad);
    baseline=live_allocs;
    unsigned views=gpu.cpu_views;
    cpu_reserve_refuse=1;
    assert(nv_mesa_display_map(master,bo.info.map_handle,bo.info.size,&no_pixels,&bad)==-ENOMEM && !bad && !no_pixels);
    assert(live_allocs==baseline && gpu.cpu_views==views);
    cpu_bind_refuse=1;
    assert(nv_mesa_display_map(master,bo.info.map_handle,bo.info.size,&no_pixels,&bad)==-ENOMEM && !bad && !no_pixels);
    assert(live_allocs==baseline && gpu.cpu_views==views);
    assert(!nv_mesa_display_map(master, bo.info.map_handle, bo.info.size, &pixels, &map) && pixels && map);
    memset(pixels, 0x73, bo.info.size);
    display_relocate(master,bo.info.handle,pixels,bo.info.size);
    assert(nv_mesa_display_cpu(nv, 0) == -EBUSY); /* primary client must retire first */
    struct drm_gem_close close_bo = {.handle = bo.info.handle};
    assert(!display_ioctl(master, DRM_IOCTL_GEM_CLOSE, &close_bo));
    assert(((uint8_t *)pixels)[4095] == 0x73); /* map's GEM reference survives handle close */
    assert(nv_mesa_display_close(master) == -EBUSY);
    assert(!display_ioctl(master, DRM_IOCTL_DROP_MASTER, NULL));
    assert(display_ioctl(client, DRM_IOCTL_GEM_OPEN, &imported) == -EACCES);
    assert(display_ioctl(master, DRM_IOCTL_MODE_GETRESOURCES, &res) == -EACCES);
    assert(!display_ioctl(master, DRM_IOCTL_SET_MASTER, NULL));
    assert(display_ioctl(client, DRM_IOCTL_GEM_OPEN, &imported) == -EACCES); /* fresh authentication required */
    uint32_t old_magic = auth.magic;
    assert(!display_ioctl(client, DRM_IOCTL_GET_MAGIC, &auth) && auth.magic && auth.magic != old_magic);
    assert(!display_ioctl(master, DRM_IOCTL_AUTH_MAGIC, &auth));
    assert(!nv_mesa_display_close(client));
    assert(!nv_mesa_display_cpu(nv, 0));
    assert(nv_mesa_display_cpu(nv, 0) == -EBUSY);
    assert(display_ioctl(master, DRM_IOCTL_VERSION, &version) == -EBUSY);
    assert(nv_mesa_display_unmap(map) == -EBUSY);
    assert(nv_mesa_display_close(master) == -EBUSY);
    assert(!nv_mesa_display_cpu(nv, 1));
    assert(nv_mesa_display_cpu(nv, 1) == -EBUSY && ((uint8_t *)pixels)[4095] == 0x73);
    assert(!nv_mesa_display_unmap(map));
    assert(!nv_mesa_display_close(master));
    /* Actual native descriptor aliases use the very same transport. */
    struct nv2d_vieux_drm d = {.device = nv, .busid = "pci:0000:01:00.0"};
    const struct xddx_drm_ops *ops = &nv2d_vieux_drm_ops;
    void *fd = NULL, *alias = NULL;
    assert(ops->open(&d, "other", d.busid, &fd) == -ENODEV && !fd);
    assert(ops->open(&d, "nouveau", "pci:0000:02:00.0", &fd) == -ENODEV && !fd);
    assert(!ops->open(&d, "nouveau", d.busid, &fd));
    assert(!ops->open(&d, "nouveau", d.busid, &alias) && alias == fd && d.references == 2);
    assert(!ops->ioctl(&d, fd, DRM_IOCTL_VERSION, &version, sizeof(version)));
    assert(ops->ioctl(&d, fd, DRM_IOCTL_VERSION, &version, sizeof(version)-1) == -EINVAL);
    char event[64];
    assert(ops->read(&d, fd, event, sizeof(event)) == -EAGAIN);
    assert(!ops->close(&d, alias) && d.references == 1);
    assert(!ops->close(&d, fd) && !d.references && !d.file && !d.mappings && !d.failed);
}

static void run(const struct chip *chip)
{
    if (getenv("NV_WATCHDOG")) alarm((unsigned)atoi(getenv("NV_WATCHDOG")));
    const uint32_t vram = chip->chipset < 0x10 ? 16u << 20 : 32u << 20;
    const uint32_t w = 160, h = 120, cpp = 4, pitch = 1024; /* scanout pitch of a 256-pixel-wide test mode */
    nvgm_init(&gpu, chip->chipset, chip->device, vram);
    uint16_t pci_identity = bridge_test ? 0x00f1 : (uint16_t)chip->device;
    if (bridge_test) {
        gpu.device = pci_identity;
        gpu.regs[0x1800 / 4] = chip->device << 16 | 0x10de;
    }
    if (unposted) memset(gpu.crtc, 0, sizeof(gpu.crtc));
    rom_bytes = rom_copies = bios_maps = bios_unmaps = 0;
    mxm_absent = 0;
    uint8_t *rom = (uint8_t *)gpu.regs + 0x300000;
    unsigned scanout_output = 0, scanout_head = 0;
    if (scanout_dcb && chip->chipset >= 0x10) {
        /* A synthetic BMP5.01/DCB3.0 ROM with explicit analog outputs,
         * connector table and disjoint encoder possible_crtcs masks. The
         * original VBIOS parser and nouveau routing consume these bytes. */
        unsigned heads = chip->chipset == 0x11 || chip->chipset == 0x17 || chip->chipset == 0x18 ||
                         chip->chipset == 0x25 || chip->chipset == 0x28 ? 2u : 1u;
        rom[0x85] = 5; rom[0x86] = 1;
        rom[0x8e] = rom[0x8f] = 0; rom[0x92] = 0; rom[0x93] = 1;
        rom[0x36] = 0x80; rom[0x37] = 1;
        rom[0x180] = 0x30; rom[0x181] = 0x16; rom[0x182] = heads; rom[0x183] = 8;
        uint32_t signature = 0x4edcbdcb; memcpy(rom + 0x186, &signature, 4);
        rom[0x194] = 0xd0; rom[0x195] = 1;
        for (unsigned j = 0; j < heads; j++) {
            uint32_t entry = ((1u << j) << 24) | (j << 12) | ((1u << j) << 8) | 0xf0u;
            memcpy(rom + 0x196 + j * 8, &entry, 4);
        }
        rom[0x1d0] = 0x30; rom[0x1d1] = 4; rom[0x1d2] = heads; rom[0x1d3] = 4;
        unsigned sum = 0; for (unsigned j = 0x80; j < 0x87; j++) sum += rom[j]; rom[0x87] = (uint8_t)-sum;
        sum = 0; for (unsigned j = 0; j < 511; j++) sum += rom[j]; rom[511] = (uint8_t)-sum;
        scanout_output = scanout_head = heads - 1;
    }
    if (compute_mem) {
        /* INIT_COMPUTE_MEM before the scratch write: original BIOS code
         * destructively measures BAR1 before any channel/TTM page exists. */
        memmove(rom + 0x101, rom + 0x100, 10);
        rom[0x100] = 0x63;
        unsigned sum = 0;
        for (unsigned j = 0; j < 511; j++) sum += rom[j];
        rom[511] = (uint8_t)-sum;
    }
    if (pci_rom) {
        memcpy(rom_image, rom, sizeof(rom_image));
        rom_bytes = 512;
        memset(rom, 0, sizeof(rom_image)); /* force original PCI-ROM fallback */
    }
    void *cookie = mmap(NULL, 16u << 20, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(cookie != MAP_FAILED);
    struct nv_mesa_config cfg = {.pci_device = pci_identity, .bar0 = 0xd0000000u, .bar1 = NVGM_BAR1,
        .bar1_bytes = vram, .vram_bytes = vram, .irq = 11, .mmio_cookie = (uintptr_t)cookie, .heap = gpu.vram + (2u << 20),
        .heap_first = 2u << 20, .heap_bytes = vram - (3u << 20), .ram_budget = 32u << 20,
        .width = w, .height = h, .cpp = cpp, .zcpp = 4, .scanout_offset = 0, .scanout_pitch = pitch,
        .debug = kms_fail_point != 0,.display_only=scanout_test || display_test, .engine_device=(uint16_t)chip->device};
    /* The scanout holds the desktop: the port must never write it except
     * through PRESENT. */
    for (uint32_t i = 0; i < (2u << 20); i++) gpu.vram[i] = (uint8_t)(i * 7 + 3);
    struct nv_mesa *nv = NULL;
    heap_acquisitions=0; platform_ac=1;
    heap_live=heap_releases=0;
    memset(pm_config,0,sizeof(pm_config));
    pm_config[0]=0x10deu | (uint32_t)pci_identity<<16; pm_config[1]=0x00100002u;
    pm_config[4]=cfg.bar0; pm_config[5]=cfg.bar1; pm_config[0x34/4]=pm_no_cap ? 0 : 0x40; pm_config[0x40/4]=1;
    if (deferred_heap) cfg.heap=NULL;
    if (bridge_test) {
        struct nv_mesa_config bad = cfg;
        bad.engine_device = 0;
        assert(nv_mesa_create(&io, &bad, &nv) == -ENODEV && !nv);
        bad.engine_device = cfg.engine_device ^ 1;
        assert(nv_mesa_create(&io, &bad, &nv) == -ENODEV && !nv);
        uint32_t alias = gpu.regs[0x1800 / 4];
        gpu.regs[0x1800 / 4] = UINT32_MAX;
        assert(nv_mesa_create(&io, &cfg, &nv) == -ENODEV && !nv);
        gpu.regs[0x1800 / 4] = alias;
        assert(!live_allocs && !gpu.pages_live && !bus_master);
    }
    assert(!nv_mesa_unload_ready());
    struct nv_mesa_io run_io = io;
    if (pm_test) { run_io.pci_read=t_pci_read;run_io.pci_write=t_pci_write;run_io.heap_release=t_heap_release; }
    pm_run_io=run_io;
    int e = nv_mesa_create(pm_test ? &pm_run_io : &run_io, &cfg, &nv);
    if (deferred_heap) assert(heap_acquisitions==1);
    if (deferred_refuse) {
        assert(e==-ENOMEM && !nv && !live_allocs && !gpu.pages_live && !bus_master && !nv_mesa_unload_ready());
        munmap(cookie,16u<<20);nvgm_free(&gpu);
        printf("%s: POST completed and aperture returned before refused heap acquisition, clean unwind PASS\n",chip->name);
        return;
    }
    kms_active = false;
    if (kms_fail_point) {
        if (e) { assert(kms_injected && e < 0 && !nv); kms_refused++; }
        else {
            assert(nv);
            struct nv_mesa_stats stats;
            nv_mesa_get_stats(nv, &stats);
            unsigned heads = chip->chipset == 0x11 || chip->chipset == 0x17 || chip->chipset == 0x18 ||
                             chip->chipset == 0x25 || chip->chipset == 0x28 ? 2u : 1u;
            assert(stats.kms_crtcs == heads);
            assert(!nv_mesa_destroy(nv));
            if (kms_injected) kms_recovered++;
        }
        if (live_allocs || gpu.pages_live || bus_master || nv_mesa_unload_ready()) {
            fprintf(stderr, "KMS OOM point %u: error %d, %ld allocations, %u pages, master %u\n",
                    kms_fail_point, e, live_allocs, gpu.pages_live, bus_master);
            report_live();
        }
        assert(!live_allocs && !gpu.pages_live && !bus_master && !nv_mesa_unload_ready());
        munmap(cookie, 16u << 20); nvgm_free(&gpu);
        return;
    }
    if (refuse_mem) {
        assert(e && !nv && bios_maps == 1 && !bios_unmaps);
        assert(!live_allocs && !gpu.pages_live && !bus_master && !nv_mesa_unload_ready());
        munmap(cookie, 16u << 20); nvgm_free(&gpu);
        printf("%s: destructive VBIOS mapping refused, no client/allocation/page/DMA remains PASS\n", chip->name);
        return;
    }
    if (e) { fprintf(stderr, "%s: create %d\n", chip->name, e); abort(); }
    /* nouveau_bios_init ran the original MXM unit once; the BMP ROM has no
     * BIT 'x' table, so it keeps the DCB unchanged (nouveau_mxm.c:647-653). */
    assert(mxm_absent == 1);
    /* Original nouveau_pm.c registers its real notifier; the private
     * polling bridge copies platform facts and calls it under the owner. */
    struct nv_mesa_attribute attribute;
    uint32_t after = 0, ac_attribute = 0;
    while (!nv_mesa_attribute_next(nv, after, &attribute)) {
        after = attribute.id;
        if (!strcmp(attribute.name, "platform_ac")) ac_attribute = attribute.id;
    }
    char platform_value[16];
    assert(ac_attribute && nv_mesa_attribute_read(nv, ac_attribute, platform_value, sizeof(platform_value)) == 2 &&
        !strcmp(platform_value, "1\n"));
    platform_ac = 0;
    assert(!nv_mesa_poll(nv));
    struct nv_mesa_stats platform_stats;
    nv_mesa_get_stats(nv, &platform_stats);
    assert(platform_stats.platform_notifications == 1);
    assert(nv_mesa_attribute_read(nv, ac_attribute, platform_value, sizeof(platform_value)) == 2 &&
        !strcmp(platform_value, "0\n"));
    if (routed) {
        assert(irq_callback && gpu.regs[NV03_PMC_INTR_EN_0 / 4] == 1);
        /* A pending FIFO status reaches the original handler from the
         * deferred IRQ entry, outside all port operations. */
        gpu.pfifo_intr |= 0x80000000u;
        gpu.regs[NV03_PFIFO_INTR_EN_0 / 4] |= 0x80000000u;
        nvgm_write(&gpu, NV03_PMC_INTR_EN_0, 0);
        assert(irq_callback(irq_context) > 0 && !gpu.pfifo_intr);
        nvgm_write(&gpu, NV03_PMC_INTR_EN_0, 1);
        irq_dispatches++;
    }
    assert(nv_mesa_unload_ready() == -EBUSY);
    long before_allocs = live_allocs;
    unsigned before_pages = gpu.pages_live;
    struct nv_mesa *second = (struct nv_mesa *)(uintptr_t)1;
    assert(nv_mesa_create(&io, &cfg, &second) == -EBUSY && !second);
    assert(live_allocs == before_allocs && gpu.pages_live == before_pages && bus_master);
    assert(rom_copies == (pci_rom ? 1u : 0u));
    assert(bios_maps == (compute_mem ? 1u : 0u) && bios_unmaps == bios_maps);
    assert(gpu.regs[0x1100 / 4] == (unposted ? 0x1badb002u : 0));
    struct nv_mesa_stats st;
    nv_mesa_get_stats(nv, &st);
    assert(st.bios_restore_required==(unsigned)unposted);
    const unsigned heads = chip->chipset == 0x11 || chip->chipset == 0x17 || chip->chipset == 0x18 ||
                           chip->chipset == 0x25 || chip->chipset == 0x28 ? 2u : 1u;
    assert(st.kms_crtcs == heads);
    assert(st.boot_core_khz > 0 && st.boot_memory_khz > 0); /* original PM boot profile */
    assert(st.chipset == chip->chipset && st.vram_bytes == vram && st.fb_available == vram - (512u << 10));
    assert(bus_master == 1 && st.channels == 2); /* the kernel's and the server's */
    if (display_test) {
        display_files(nv, pci_identity);
#ifdef NVGM_DDX
        if (display_test == 2) {
            unsigned solids = gpu.solids, blits = gpu.blits;
            assert(!nouveau_ddx_vieux_model_run(nv, pci_identity,t_read,NULL));
            assert(gpu.solids > solids && gpu.blits > blits && !gpu.dma_faults && !gpu.pusher_errors);
        }
#endif
        assert(!nv_mesa_destroy(nv));
        if (live_allocs || gpu.pages_live || bus_master || nv_mesa_unload_ready()) report_live();
        assert(!live_allocs && !gpu.pages_live && !bus_master && !nv_mesa_unload_ready());
        munmap(cookie, 16u << 20); nvgm_free(&gpu);
        printf("%s: trusted v3.3 DRM/KMS nested copies, native aliases, master/auth/name/map lifetimes and unload exclusion PASS\n", chip->name);
        return;
    }
    if (scanout_test) {
        struct nv_mesa_scanout frame = {0}, guard;
        struct linuxdrm_kms_output output;
        struct linuxdrm_kms_mode modes[16];
        assert(st.kms_connectors && st.kms_encoders);
        assert(!nv_mesa_kms_output(nv, scanout_output, &output, modes, 16));
        int result = nv_mesa_kms_set(nv, scanout_output, 640, 480, 4, &frame);
        if (result) { fprintf(stderr, "%s: native scanout set=%d\n", chip->name, result); abort(); }
        assert(frame.width == 640 && frame.height == 480 && frame.cpp == 4 && !frame.front);
        assert(gpu.regs[(0x600800 + scanout_head * 0x2000) / 4] == frame.offset[0]);
        if (pm_test) for (unsigned cycle=0;cycle<3;cycle++) {
            for (unsigned i=0;i<256;i++) frame.pixels[frame.front][i]=(uint8_t)(i*13+7);
            unsigned pages_before=gpu.pages_live;
            if (pm_fault && !strcmp(pm_fault,"hang")) gpu.hung=1;
            if (pm_fault && !strcmp(pm_fault,"bus")) gpu.bus_fault=1;
            if (!pm_fault && !cycle) {
                scanout_active=1;scanout_fail_point=1;scanout_allocations=0;
                assert(t_suspend(nv)==-ENOMEM && heap_live && !heap_releases && bus_master);
                scanout_active=0;scanout_fail_point=0;
            }
            result=t_suspend(nv);
            if (pm_fault && (!strcmp(pm_fault,"hang") || !strcmp(pm_fault,"bus") ||
                !strcmp(pm_fault,"release") || !strcmp(pm_fault,"pci-power"))) {
                assert(result==-EIO && !bus_master && live_allocs>0 && gpu.pages_live && nv_mesa_destroy(nv)==-EIO &&
                    nv_mesa_unload_ready()==-EBUSY);
                printf("%s: retained suspend %s fault quarantined, DMA off and device/backing retained PASS\n",chip->name,pm_fault);
                return;
            }
            if (result) { fprintf(stderr,"PM suspend %s result=%d %s\n",chip->name,result,fault_record);abort(); }
            assert(!heap_live && heap_releases==cycle+1 && !bus_master && !irq_callback && gpu.pages_live>=pages_before);
            assert(nv_mesa_poll(nv)==-EBUSY && nv_mesa_destroy(nv)==-EBUSY && nv_mesa_unload_ready()==-EBUSY);
            if (pm_no_cap) { memset(gpu.vram,0xa5,gpu.vram_bytes);memset(gpu.ramin,0,sizeof(gpu.ramin));pm_config[4]=pm_config[5]=0; }
            result=t_resume(nv,&frame);
            if (pm_fault) {
                assert(result==-EIO && !bus_master && live_allocs>0 && gpu.pages_live && nv_mesa_destroy(nv)==-EIO &&
                    nv_mesa_unload_ready()==-EBUSY);
                printf("%s: retained resume %s fault quarantined, DMA off and device/backing retained PASS\n",chip->name,pm_fault);
                return;
            }
            if (result) { fprintf(stderr,"PM resume %s result=%d %s\n",chip->name,result,fault_record);abort(); }
            assert(heap_live && heap_acquisitions==cycle+2 && bus_master && bios_maps==cycle+2 && bios_unmaps==cycle+2);
            for(unsigned i=0;i<256;i++) assert(frame.pixels[frame.front][i]==(uint8_t)(i*13+7));
            assert(!nv_mesa_idle(nv));
            for(unsigned i=0;i<256;i++) frame.pixels[frame.front][i]=0;
            printf("%s: original retained PCI PM, D3 VRAM/PRAMIN/BAR loss, exclusive POST, pinned-front restore and fresh IRQ/fence PASS\n",chip->name);
        }
        assert(nv_mesa_swap(nv) == -EBUSY && nv_mesa_present(nv) == -EBUSY);
        struct drm_nouveau_getparam busy = {.param = NOUVEAU_GETPARAM_CHIPSET_ID};
        assert(control(nv, DRM_NOUVEAU_GETPARAM, &busy, sizeof(busy)) == -EBUSY);
        assert(frame.pixels[0] && frame.pixels[1] && frame.offset[0] != frame.offset[1]);
        for (unsigned i = 0; i < 2; i++) {
            assert(frame.offset[i] >= cfg.heap_first && frame.offset[i] + frame.bytes <= cfg.heap_first + cfg.heap_bytes);
            assert(frame.pixels[i] == gpu.vram + frame.offset[i]);
            for (uint32_t j = 0; j < frame.bytes; j++) assert(!frame.pixels[i][j]);
        }
        guard = frame;
        assert(nv_mesa_kms_set(nv, scanout_output, 123, 456, 4, &frame) == -ENOENT && !memcmp(&guard, &frame, sizeof(frame)));
        assert(nv_mesa_kms_flip(nv, 2, &frame) == -EINVAL && !memcmp(&guard, &frame, sizeof(frame)));
        memset((void *)frame.pixels[1], 0x65, frame.bytes);
        assert(!nv_mesa_kms_flip(nv, 1, &frame) && frame.front == 1);
        assert(gpu.regs[(0x600800 + scanout_head * 0x2000) / 4] == frame.offset[1]);
        assert(!nv_mesa_kms_flip(nv, 0, &frame) && !frame.front);
        assert(gpu.regs[(0x600800 + scanout_head * 0x2000) / 4] == frame.offset[0]);
        assert(!nv_mesa_kms_set(nv, scanout_output, 640, 480, 2, &frame) && frame.cpp == 2);
        guard=frame;
        assert(!nv_mesa_kms_cpu(nv,0,&frame) && !frame.pixels[0] && !frame.pixels[1]);
        assert(frame.offset[0]==guard.offset[0] && frame.offset[1]==guard.offset[1]);
        assert(nv_mesa_kms_set(nv,scanout_output,640,480,4,&frame)==-EBUSY);
        assert(nv_mesa_kms_flip(nv,1,&frame)==-EBUSY && nv_mesa_kms_restore(nv)==-EBUSY);
        assert(nv_mesa_destroy(nv)==-EBUSY && nv_mesa_unload_ready()==-EBUSY);
        /* Reuse the actual KMS device, including its published CPU-map
         * detachment, for two independent drawable lifetimes. */
        for (unsigned borrow = 0; borrow < 2; borrow++) {
            struct nv_mesa_config draw = {.width = 64 + borrow * 32, .height = 48, .cpp = 4, .zcpp = 4};
            assert(nv_mesa_drawable_acquire(nv, &draw) == -EOPNOTSUPP);
            draw.cpp = 2;
            assert(!nv_mesa_drawable_acquire(nv, &draw));
            assert(draw.scanout_offset == 0 && draw.scanout_pitch == guard.pitch && draw.heap == (cfg.heap ? cfg.heap : gpu.vram + cfg.heap_first));
            assert(nv_mesa_drawable_acquire(nv, &draw) == -EBUSY);
            assert(nv_mesa_kms_cpu(nv, 1, &frame) == -EBUSY);
            assert(nv_mesa_kms_set(nv, scanout_output, 640, 480, 2, &frame) == -EBUSY);
            assert(nv_mesa_kms_flip(nv, 1, &frame) == -EBUSY && nv_mesa_kms_restore(nv) == -EBUSY);
            assert(nv_mesa_destroy(nv) == -EBUSY);
            int32_t result = 0;
            assert(control(nv, CM_NOUVEAU_ADMISSION, &result, sizeof(result)) == -EINVAL);
            struct drm_gem_open op = {.name = CM_NOUVEAU_NAME_BACK};
            assert(!control(nv, CM_NOUVEAU_GEM_OPEN, &op, sizeof(op)));
            uint8_t row[192], readback[192];
            memset(row, 0x31 + borrow, sizeof(row));
            for (unsigned y = 0; y < draw.height; y++)
                bo_io(nv, op.handle, y * draw.width * 2, row, draw.width * 2, 1);
            assert(!nv_mesa_swap(nv) && !nv_mesa_present(nv));
            for (unsigned y = 0; y < draw.height; y++) {
                assert(!memcmp(gpu.vram + guard.offset[guard.front] + y * guard.pitch, row, draw.width * 2));
                bo_io(nv, op.handle, y * draw.width * 2, readback, draw.width * 2, 0);
                assert(!memcmp(row, readback, draw.width * 2));
            }
            assert(!control(nv, CM_NOUVEAU_ADMISSION, &result, sizeof(result)));
            /* Leave the imported BO handle open: release owns its cleanup. */
            if (!borrow) {
                scanout_fail_point=1;scanout_allocations=0;scanout_injected=0;scanout_active=1;
                int release=nv_mesa_drawable_release(nv);
                scanout_active=0;
                assert(scanout_injected && release==-ENOMEM && bus_master);
                assert(nv_mesa_kms_cpu(nv,1,&frame)==-EBUSY && nv_mesa_destroy(nv)==-EBUSY);
                scanout_fail_point=0;
            }
            assert(!nv_mesa_drawable_release(nv));
            assert(nv_mesa_drawable_release(nv) == -EINVAL);
            assert(nv_mesa_present(nv) == -EBUSY && nv_mesa_swap(nv) == -EBUSY);
            nv_mesa_get_stats(nv, &st);
            assert(st.channels == 2 && bus_master && nv_mesa_unload_ready() == -EBUSY);
        }
        assert(!nv_mesa_kms_cpu(nv,1,&frame));
        assert(frame.pixels[0] == guard.pixels[0] && frame.pixels[1] == guard.pixels[1] &&
               frame.offset[0] == guard.offset[0] && frame.offset[1] == guard.offset[1] &&
               frame.pitch == guard.pitch && frame.width == guard.width && frame.height == guard.height &&
               frame.cpp == guard.cpp && frame.front == guard.front && frame.connector_id == guard.connector_id &&
               frame.hotplug_generation >= guard.hotplug_generation);
        assert(!nv_mesa_kms_restore(nv) && !nv_mesa_kms_restore(nv));
        assert(nv_mesa_kms_flip(nv, 0, &frame) == -ENODEV);
        if (scanout_oom) {
            unsigned refused = 0, recovered = 0;
            for (unsigned replacing = 0; replacing < 2; replacing++) {
                for (scanout_fail_point = 1; scanout_fail_point < 512; scanout_fail_point++) {
                    if (replacing) assert(!nv_mesa_kms_set(nv, 0, 640, 480, 4, &frame));
                    guard = frame;
                    scanout_allocations = 0; scanout_injected = 0; scanout_active = 1;
                    result = nv_mesa_kms_set(nv, 0, 640, 480, 2, &frame);
                    scanout_active = 0;
                    if (result) {
                        if (result == -EIO) {
                            fprintf(stderr, "%s: scanout OOM phase=%u point=%u quarantine: %s\n",
                                    chip->name, replacing, scanout_fail_point, fault_record);
                        }
                        assert(scanout_injected && result < 0 && result != -EIO && !memcmp(&guard, &frame, sizeof(frame)));
                        refused++;
                        if (replacing) assert(!nv_mesa_kms_flip(nv, 1, &frame));
                        else assert(nv_mesa_kms_flip(nv, 1, &frame) == -ENODEV);
                    } else if (scanout_injected) recovered++;
                    assert(!nv_mesa_kms_restore(nv));
                    if (!scanout_injected) break;
                }
                assert(scanout_fail_point < 512);
            }
            printf("%s: native initial/replacement scanout %u allocation refusals, %u optional recoveries, restore/retry PASS\n",
                   chip->name, refused, recovered);
            assert(!nv_mesa_kms_set(nv, 0, 640, 480, 2, &frame));
            assert(!nv_mesa_kms_cpu(nv, 0, &frame));
            unsigned drawable_refusals=0;
            for (scanout_fail_point=1; scanout_fail_point<512; scanout_fail_point++) {
                struct nv_mesa_config draw={.width=96,.height=48,.cpp=2,.zcpp=4};
                scanout_allocations=0;scanout_injected=0;scanout_active=1;
                int acquired=nv_mesa_drawable_acquire(nv,&draw);
                scanout_active=0;
                if (acquired) {
                    if (acquired==-EIO) fprintf(stderr,"drawable OOM %s at %u: %s\n",chip->name,scanout_fail_point,fault_record);
                    assert(scanout_injected && acquired<0 && acquired!=-EIO);
                    drawable_refusals++;
                    assert(!nv_mesa_drawable_acquire(nv,&draw));
                }
                bool injected=scanout_injected;
                assert(!nv_mesa_drawable_release(nv));
                assert(!nv_mesa_poll(nv) && bus_master);
                if (!injected) break;
            }
            assert(scanout_fail_point<512 && drawable_refusals);
            assert(!nv_mesa_kms_cpu(nv,1,&frame) && !nv_mesa_kms_restore(nv));
            printf("%s: native drawable %u allocation refusals, retained display/server, retry/release PASS\n",chip->name,drawable_refusals);
        }
        assert(!nv_mesa_destroy(nv));
        assert(!live_allocs && !gpu.pages_live && !bus_master && !nv_mesa_unload_ready());
        munmap(cookie, 16u << 20); nvgm_free(&gpu);
        printf("%s: %s head %u original connector/encoder/CRTC mode commit, 32/16-bit BOs, real queued flips and saved-display restore PASS\n",
               chip->name, scanout_dcb && chip->chipset >= 0x10 ? "explicit DCB" : "legacy DCB", scanout_head);
        return;
    }
    int32_t premature_admission = 0;
    assert(control(nv, CM_NOUVEAU_ADMISSION, &premature_admission, sizeof(premature_admission)) == -EINVAL);
    /* A reported success before any read-back cannot admit the device. */
    for (uint32_t i = 0; !compute_mem && i < (2u << 20); i++) if (gpu.vram[i] != (uint8_t)(i * 7 + 3)) { fprintf(stderr, "scanout byte %u touched\n", i); abort(); }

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
    struct nv_mesa_scanout blocked_scanout = {0}, before_scanout = blocked_scanout;
    assert(nv_mesa_kms_set(nv, 0, 640, 480, 4, &blocked_scanout) == -EBUSY);
    assert(!memcmp(&blocked_scanout, &before_scanout, sizeof(blocked_scanout)));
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
           "%u M2MF copies (%u by TTM), %u blits, %u methods, lease/present checks PASS\n",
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
    assert(!irq_callback && !irq_context);
    assert(!nv_mesa_unload_ready());
    assert(bus_master == 0);
    /* LeakSanitizer names any leftover at exit; the count fails the run. */
    if (live_allocs || gpu.pages_live) { fprintf(stderr, "%s: %ld allocations, %u pages left\n", chip->name, live_allocs, gpu.pages_live); failed = 1; live_allocs = 0; report_live(); }
    munmap(cookie, 16u << 20);
    nvgm_free(&gpu);
}

static void refusals(void)
{
    rom_bytes = 0;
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
    cfg.vram_bytes = 32u << 20;
    ((uint8_t *)gpu.regs)[0x300000] = 0; /* no PROM/PRAMIN signature */
    assert(nv_mesa_create(&io, &cfg, &nv) == -ENODEV && !nv);
    if (live_allocs) { report_live(); failed = 1; live_allocs = 0; }
    assert(!gpu.pages_live && !bus_master && !nv_mesa_unload_ready());
    munmap(cookie, 16u << 20);
    nvgm_free(&gpu);
    puts("refusals: heap over instance memory, unaligned scanout pitch, VRAM sizing mismatch (loaded and unloaded); nothing left allocated PASS");
}

/* Each invocation models one boot. A failed adapter deliberately retains
 * its DMA backing, rooted by the port, and refuses all future use. */
static void fault_case(const struct chip *chip, const char *kind)
{
    bool borrow_fault = !strncmp(kind, "borrow-", 7);
    bool scanout_fault = borrow_fault || !strncmp(kind, "scanout-", 8);
    if (scanout_fault) scanout_test = 1;
    bool irq_fault = !strncmp(kind, "irq-", 4);
    if (irq_fault) routed = 1;
    nvgm_init(&gpu, chip->chipset, chip->device, 32u << 20);
    void *cookie = mmap(NULL, 16u << 20, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(cookie != MAP_FAILED);
    struct nv_mesa_config cfg = {.pci_device = chip->device, .bar0 = 0xd0000000u, .bar1 = NVGM_BAR1,
        .bar1_bytes = 32u << 20, .vram_bytes = 32u << 20, .irq = 11, .mmio_cookie = (uintptr_t)cookie,
        .heap = gpu.vram + (2u << 20), .heap_first = 2u << 20, .heap_bytes = 16u << 20,
        .ram_budget = 64u << 20, .width = 64, .height = 64, .cpp = 4, .zcpp = 4, .scanout_pitch = 256};
    struct nv_mesa *nv = NULL, *next = NULL;
    if (!strncmp(kind, "display-", 8)) {
        cfg.display_only = 1;
        assert(!nv_mesa_create(&io, &cfg, &nv));
        struct nv2d_vieux_drm d = {.device = nv};
        const struct xddx_drm_ops *ops = &nv2d_vieux_drm_ops;
        void *fd = NULL, *pixels = NULL, *mapping = NULL;
        assert(!ops->open(&d, "nouveau", NULL, &fd));
        struct drm_nouveau_gem_new bo = {.info = {.size = 4096, .domain = NOUVEAU_GEM_DOMAIN_VRAM}};
        assert(!ops->ioctl(&d, fd, DRM_IOCTL_NOUVEAU_GEM_NEW, &bo, sizeof(bo)));
        assert(!ops->map(&d, fd, bo.info.map_handle, bo.info.size, &pixels, &mapping));
        assert(pixels && mapping && d.mappings == 1 && d.references == 1);
        bool reclaim = strstr(kind,"reclaim") != NULL, pause = strstr(kind,"pause") != NULL;
        if (reclaim) assert(!nv_mesa_display_cpu(nv,0));
        if (strstr(kind,"bus")) gpu.bus_fault = 1;
        else { assert(strstr(kind,"hang")); gpu.hung = 1; }
        if (reclaim || pause) assert(nv_mesa_display_cpu(nv,reclaim ? 1 : 0)==-EIO);
        assert(ops->unmap(&d, mapping) == -EIO && d.failed);
        long allocations = live_allocs;
        unsigned pages = gpu.pages_live;
        assert(d.mappings == 1 && d.references == 1 && d.file && !bus_master);
        assert(ops->close(&d, fd) < 0 && nv_mesa_destroy(nv) == -EIO);
        assert(ops->unmap(&d, mapping) == -EIO);
        assert(nv_mesa_create(&io, &cfg, &next) == -EIO && !next);
        assert(live_allocs == allocations && gpu.pages_live == pages && allocations && pages);
        assert(nv_mesa_unload_ready() == -EBUSY);
        printf("%s %s: bounded mapping-release fault, DMA off, file/view/pin/GEM backing retained, reuse/unload refused PASS\n", chip->name, kind);
        return;
    }
    int mismatch = !strcmp(kind, "mismatch");
    if (!strncmp(kind, "aperture-", 9)) {
        aperture_fault = !strcmp(kind, "aperture-map") ? 1 : 2;
        memset(gpu.crtc,0,sizeof(gpu.crtc));
        uint8_t *rom = (uint8_t *)gpu.regs + 0x300000;
        memmove(rom+0x101,rom+0x100,10);rom[0x100]=0x63;
        unsigned sum=0;for(unsigned i=0;i<511;i++)sum+=rom[i];rom[511]=(uint8_t)-sum;
        assert(nv_mesa_create(&io,&cfg,&nv)==-EIO && !nv);
        assert(strstr(fault_record,"bios_aperture") && !bus_master && live_allocs>0 && bios_maps==1);
        assert(bios_unmaps==(aperture_fault==2 ? 1u : 0u) && nv_mesa_unload_ready()==-EBUSY);
        long allocations=live_allocs;
        assert(nv_mesa_create(&io,&cfg,&next)==-EIO && !next && live_allocs==allocations);
        printf("%s %s: uncertain whole-aperture ownership stops BIOS/load, DMA off, backing/unload retained PASS\n",chip->name,kind);
        return;
    }
    if (!strcmp(kind, "rom")) {
        /* Force original PCIROM fallback, with an uncertain owner cleanup.
         * The original BIOS caller must not continue into usable 3D. */
        memset((uint8_t *)gpu.regs + 0x300000, 0, 65536);
        rom_owner_fault = 1;
        assert(nv_mesa_create(&io, &cfg, &nv) == -EIO && !nv);
        assert(strstr(fault_record, "rom_owner") && rom_copies && !bus_master);
        assert(live_allocs > 0 && nv_mesa_unload_ready() == -EBUSY);
        long allocations = live_allocs;
        assert(nv_mesa_create(&io, &cfg, &nv) == -EIO && !nv && live_allocs == allocations);
        printf("%s ROM: owner cleanup fault, DMA off, retained backing, unload/reload refused PASS\n", chip->name);
        return;
    }
    if (mismatch) { cfg.vram_bytes *= 2; mismatch_hang = 1; }
    if (!strcmp(kind, "init") || mismatch) {
        gpu.hung = !mismatch;
        assert(nv_mesa_create(&io, &cfg, &nv) == -EIO && !nv);
        assert(strstr(fault_record, "fence_timeout") || strstr(fault_record, "bringup_fence"));
        assert(!bus_master && live_allocs > 0 && gpu.pages_live > 0);
        assert(nv_mesa_unload_ready() == -EBUSY);
        long allocations = live_allocs; unsigned pages = gpu.pages_live;
        assert(nv_mesa_create(&io, &cfg, &nv) == -EIO && !nv);
        assert(live_allocs == allocations && gpu.pages_live == pages);
        printf("%s %s: failed create/teardown contained, DMA off, backing retained, unload/reload refused PASS\n", chip->name, kind);
        return;
    }
    assert(!nv_mesa_create(&io, &cfg, &nv));
    if (scanout_fault) {
        struct nv_mesa_scanout frame, saved;
        assert(!nv_mesa_kms_set(nv, 0, 640, 480, 4, &frame));
        if (borrow_fault) {
            assert(!nv_mesa_kms_cpu(nv,0,&frame));
            struct nv_mesa_config draw={.width=64,.height=64,.cpp=4,.zcpp=4};
            assert(!nv_mesa_drawable_acquire(nv,&draw));
            if (!strcmp(kind,"borrow-bus")) gpu.bus_fault=1;
            else gpu.hung=1;
            assert(nv_mesa_drawable_release(nv)==-EIO && !bus_master && fault_record[0]);
            long allocations=live_allocs;
            assert(nv_mesa_drawable_release(nv)==-EIO && nv_mesa_destroy(nv)==-EIO);
            assert(nv_mesa_create(&io,&cfg,&next)==-EIO && !next && live_allocs==allocations);
            assert(nv_mesa_unload_ready()==-EBUSY && gpu.pages_live);
            printf("%s %s: borrowed release fault, DMA off, native/client/BO backing retained, retry/unload refused PASS\n",chip->name,kind);
            return;
        }
        saved = frame;
        if (flip_oom_point) {
            scanout_fail_point = flip_oom_point; scanout_allocations = 0;
            scanout_active = 1; scanout_injected = 0;
            int e = nv_mesa_kms_flip(nv, 1, &frame);
            scanout_active = 0;
            if (e == -EIO) {
                assert(scanout_injected && !bus_master && live_allocs > 0 && !memcmp(&frame, &saved, sizeof(frame)));
                assert(nv_mesa_kms_restore(nv) == -EIO && nv_mesa_destroy(nv) == -EIO);
                assert(nv_mesa_unload_ready() == -EBUSY);
            } else {
                if (e) {
                    assert(e == -ENOMEM && scanout_injected && !memcmp(&frame, &saved, sizeof(frame)));
                    assert(!nv_mesa_kms_flip(nv, 1, &frame));
                }
                assert(frame.front == 1 && gpu.regs[0x600800 / 4] == frame.offset[1]);
                assert(!nv_mesa_kms_flip(nv, 0, &frame));
                assert(!nv_mesa_destroy(nv)); /* implicit managed restore */
                assert(!live_allocs && !gpu.pages_live && !bus_master && !nv_mesa_unload_ready());
                munmap(cookie, 16u << 20); nvgm_free(&gpu);
            }
            printf("%s native flip allocation point %u: injected=%u result=%d, clean retry/restore or retained quarantine PASS\n",
                   chip->name, flip_oom_point, scanout_injected, e);
            return;
        }
        if (!strcmp(kind, "scanout-bus")) gpu.bus_fault = 1;
        else if (!strcmp(kind, "scanout-start") || !strcmp(kind, "scanout-restore")) scanout_bad_start = 1;
        else gpu.hung = 1;
        if (!strcmp(kind, "scanout-restore")) assert(nv_mesa_kms_restore(nv) == -EIO);
        else assert(nv_mesa_kms_flip(nv, 1, &frame) == -EIO);
        assert(!memcmp(&saved, &frame, sizeof(frame)) && !bus_master && fault_record[0]);
        long allocations = live_allocs;
        assert(nv_mesa_kms_restore(nv) == -EIO && nv_mesa_destroy(nv) == -EIO);
        assert(nv_mesa_create(&io, &cfg, &next) == -EIO && !next && live_allocs == allocations);
        assert(nv_mesa_unload_ready() == -EBUSY && gpu.pages_live);
        printf("%s %s: native scanout flip fault, DMA off, both framebuffer backings retained, reuse/unload refused PASS\n",
               chip->name, kind);
        return;
    }
    if (irq_fault) {
        if (!strcmp(kind, "irq-detach")) {
            detach_refused = 1;
            assert(nv_mesa_destroy(nv) == -EIO && strstr(fault_record,"irq_detach"));
        } else if (!strcmp(kind, "irq-queue")) {
            route_error = -ENOMEM;
            assert(nv_mesa_poll(nv) == -EIO && strstr(fault_record,"irq_route"));
        } else if (!strcmp(kind, "irq-unhandled")) {
            extra_pmc = 0x80000000u;
            nvgm_write(&gpu, NV03_PMC_INTR_EN_0, 0);
            assert(irq_callback(irq_context) == -EIO && strstr(fault_record,"irq_unhandled"));
        } else {
            assert(!strcmp(kind, "irq-bus"));
            gpu.bus_fault = 1;
            nvgm_write(&gpu, NV03_PMC_INTR_EN_0, 0);
            assert(irq_callback(irq_context) == -EIO && strstr(fault_record,"bus_fault"));
        }
        long allocations = live_allocs; unsigned pages = gpu.pages_live;
        assert(irq_callback && allocations > 0 && pages > 0 && !bus_master && nv_mesa_unload_ready() == -EBUSY);
        assert(nv_mesa_destroy(nv) == -EIO && nv_mesa_create(&io,&cfg,&next) == -EIO && !next);
        assert(live_allocs == allocations && gpu.pages_live == pages);
        printf("%s %s: routed IRQ failure, DMA off, callback/backing retained, unload/reload refused PASS\n",chip->name,kind);
        return;
    }
    uint64_t started = gpu.now_ns;
    int closing = !strcmp(kind, "close");
    if (!strcmp(kind, "hang") || closing) {
        gpu.hung = 1;
        /* First submission leaves a pending fence. Reusing its push buffer
         * synchronously waits for that fence and must time out. */
        assert(!nv_mesa_swap(nv));
        assert((closing ? nv_mesa_destroy(nv) : nv_mesa_swap(nv)) == -EIO);
        assert(gpu.now_ns - started >= 2998000000ull); /* jiffies rounds to ms */
        assert(gpu.now_ns - started < 4000000000ull);
    } else {
        if (!strcmp(kind, "bus")) gpu.bus_fault = 1;
        else { assert(!strcmp(kind, "dma")); gpu.pfifo_intr |= NV_PFIFO_INTR_DMA_PUSHER; }
        assert(nv_mesa_poll(nv) == -EIO);
    }
    assert(strstr(fault_record, (!strcmp(kind, "hang") || closing) ? "fence_timeout" :
                               !strcmp(kind, "bus") ? "bus_fault" : "dma_pusher"));
    assert(!bus_master);
    long allocations = live_allocs;
    unsigned pages = gpu.pages_live;
    assert(allocations > 0 && pages > 0);
    assert(nv_mesa_unload_ready() == -EBUSY);
    assert(nv_mesa_swap(nv) == -EIO && nv_mesa_present(nv) == -EIO);
    assert(nv_mesa_control(nv, DRM_NOUVEAU_GETPARAM, NULL, 0) == -EIO);
    assert(nv_mesa_destroy(nv) == -EIO);
    assert(live_allocs == allocations && gpu.pages_live == pages);
    assert(nv_mesa_create(&io, &cfg, &next) == -EIO && !next);
    printf("%s %s: fault detected, DMA off, requests/reload refused, %ld allocations/%u pages retained for boot PASS\n",
           chip->name, kind, allocations, pages);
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
    if (argc == 4 && !strcmp(argv[1], "--flip-oom")) {
        unsigned index = (unsigned)strtoul(argv[2], NULL, 10);
        flip_oom_point = (unsigned)strtoul(argv[3], NULL, 10);
        assert(index < sizeof(chips) / sizeof(chips[0]) && flip_oom_point > 0);
        fault_case(&chips[index], "scanout-flip-oom");
        return 0;
    }
    if (argc == 4 && !strcmp(argv[1], "--fault")) {
        unsigned index = (unsigned)strtoul(argv[2], NULL, 10);
        assert(index < sizeof(chips) / sizeof(chips[0]));
        fault_case(&chips[index], argv[3]);
        return 0;
    }
    if (argc==4 && !strcmp(argv[1],"--pm-fault")) {
        unsigned index=(unsigned)strtoul(argv[2],NULL,10);assert(index<10);
        pm_fault=argv[3];pm_test=scanout_test=deferred_heap=compute_mem=unposted=routed=1;
        verbose=getenv("NV_VERBOSE")!=NULL;setvbuf(stdout,NULL,_IOLBF,0);alarm(20);
        run(&chips[index]);return 0;
    }
    pci_rom = argc == 2 && !strcmp(argv[1], "--pci-rom");
    display_test = argc == 2 && !strcmp(argv[1], "--display");
    if (argc == 2 && !strcmp(argv[1], "--ddx-vieux")) display_test = 2;
    if (argc == 2 && !strcmp(argv[1], "--ddx-vieux-bridge")) { display_test = 2; bridge_test = 1; }
    routed = argc == 2 && (!strcmp(argv[1], "--routed") || (!strcmp(argv[1], "--pm") || !strcmp(argv[1], "--pm-no-cap")));
    scanout_oom = argc == 2 && !strcmp(argv[1], "--scanout-oom");
    scanout_dcb = argc == 2 && !strcmp(argv[1], "--scanout-dcb");
    pm_no_cap = argc==2 && !strcmp(argv[1],"--pm-no-cap");
    pm_test = pm_no_cap || (argc == 2 && !strcmp(argv[1], "--pm"));
    if (display_test == 2) pm_test = 1;
    scanout_test = display_test || pm_test || scanout_oom || scanout_dcb || (argc == 2 && !strcmp(argv[1], "--scanout"));
    refuse_mem = argc == 2 && !strcmp(argv[1], "--refuse-mem");
    deferred_refuse = argc==2 && !strcmp(argv[1],"--deferred-refuse");
    deferred_heap = pm_test || deferred_refuse || (argc==2 && !strcmp(argv[1],"--deferred-heap"));
    compute_mem = deferred_heap || refuse_mem || (argc == 2 && !strcmp(argv[1], "--compute-mem"));
    unposted = compute_mem || (argc == 2 && !strcmp(argv[1], "--unposted"));
    verbose = getenv("NV_VERBOSE") != NULL;
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc == 2 && !strcmp(argv[1], "--kms-oom")) {
        for (unsigned i = 0; i < sizeof(chips) / sizeof(chips[0]); i++) {
            unsigned injections = 0;
            kms_refused = kms_recovered = 0;
            for (kms_fail_point = 1; kms_fail_point < 512; kms_fail_point++) {
                alarm(20);
                kms_injected = false; run(&chips[i]);
                if (!kms_injected) break;
                injections++;
            }
            assert(kms_refused > 20 && injections == kms_refused + kms_recovered && kms_fail_point < 512);
            printf("%s: %u original KMS allocation injections, %u refused / %u recovered, retry/idle/unload PASS\n",
                   chips[i].name, injections, kms_refused, kms_recovered);
        }
        return 0;
    }
    for (unsigned i = 0; i < sizeof(chips) / sizeof(chips[0]); i++) run(&chips[i]);
    refusals();
    if (routed) assert(irq_dispatches == sizeof(chips) / sizeof(chips[0]));
    if (failed) return 1;
    puts("nouveau port: Linux v3.3 nouveau DRM (NV04-NV2x 3D path, TTM, GEM) on the host model PASS");
    return 0;
}
