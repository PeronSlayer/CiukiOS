/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 4: the kernel half of the client-mapping end-to-end
 * host test (gallium_map_test.c; built -m32 by tests/host/test_linuxdrm.py,
 * so user addresses are 32-bit as on CiukiOS). docs/design/
 * gpu-platform-complete.md 13.1.
 *
 * The shared Linux DRM layer with the "ciukimap" TTM module bound
 * (tests/host/linuxdrm/round4_driver.c), the render3d DRM framework
 * (V/drm/drm.c) with linuxdrm_ciuki_driver, and the system call's
 * transport for CONTROL_REF (as gallium_libdrm_kernel.c). What a kernel
 * would do with page tables this half does with the host's own:
 *
 *  - physical RAM is a memfd arena at "physical" ARENA_PHYS; the layer's
 *    page runs (dma_alloc_run) come from it, its vmap maps the same pages
 *    again (a real alias), set_caching records the attribute per page;
 *  - the owner's map_client maps each frame the adapter reports
 *    (linuxdrm_ciuki_map_frame) into this process with mmap(MAP_FIXED) of
 *    the arena: the client's stores land in the object's own pages;
 *  - revoke_client replaces pages with PROT_NONE (absent: they fault);
 *  - the page fault of an absent page is SIGSEGV: the handler runs the
 *    owner's fault path (linuxdrm_ciuki_fault) and maps the object's
 *    current frame, or reports the refusal to the test (siglongjmp), as
 *    the kernel's ua_fault would deliver SIGSEGV;
 *  - the process's exit releases the owner's mappings
 *    (linuxdrm_ciuki_map_released), as ua_destroy's release callback. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/linuxdrm/adapter.h"
#include "tests/host/gallium_libdrm_test.h"
#include "tests/host/gallium_map_test.h"
#include "tests/host/gallium_map_host.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
_Static_assert(sizeof(void *) == 4, "the end-to-end tier runs with 32-bit user addresses (-m32)");

extern const struct linuxdrm_module ciuki_map_module;

/* ---- physical memory: the arena ------------------------------------------ */
#define ARENA_PHYS 0x02000000u
#define ARENA_PAGES 4096u                          /* 16 MiB */
static unsigned char *arena;
static unsigned char used[ARENA_PAGES];
static int caching_of[ARENA_PAGES];
static unsigned runs_live, set_caching_calls;
static unsigned vmaps_live;

static void *p_run_alloc(void *c, uint32_t pages, uint32_t limit, uint32_t *bus)
{
    (void)c;
    for (uint32_t i = 0; i + pages <= ARENA_PAGES; i++) {
        uint32_t k = 0;
        while (k < pages && !used[i + k]) k++;
        if (k < pages) { i += k; continue; }
        uint32_t phys = ARENA_PHYS + i * 4096u;
        if ((uint64_t)phys + (uint64_t)pages * 4096u - 1 > limit) return NULL;
        for (k = 0; k < pages; k++) { used[i + k] = 1; caching_of[i + k] = LINUXDRM_CACHING_CACHED; }
        memset(arena + (size_t)i * 4096u, 0, (size_t)pages * 4096u);
        *bus = phys;
        runs_live++;
        return arena + (size_t)i * 4096u;
    }
    return NULL;
}
static void p_run_free(void *c, void *virt, uint32_t bus, uint32_t pages)
{
    (void)c;
    uint32_t i = (bus - ARENA_PHYS) / 4096u;
    CHECK(virt == arena + (size_t)i * 4096u);
    for (uint32_t k = 0; k < pages; k++) { CHECK(used[i + k]); used[i + k] = 0; }
    runs_live--;
}
/* vmap: the same pages again at a new address (a real alias). */
static void *p_vmap(void *c, void *const *pages, const uint32_t *bus, uint32_t count, int caching)
{
    (void)c; (void)pages;
    unsigned char *va = hm_reserve(count);
    if (!va) return NULL;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t page = (bus[i] - ARENA_PHYS) / 4096u;
        /* No mixed alias: a view has the page's applied attribute. */
        CHECK(caching == caching_of[page] || caching_of[page] == LINUXDRM_CACHING_CACHED);
        CHECK(!hm_map(va + (size_t)i * 4096u, page, 1));
    }
    vmaps_live++;
    return va;
}
static void p_vunmap(void *c, void *m, uint32_t count) { (void)c; hm_release(m, count); vmaps_live--; }
static int p_set_caching(void *c, void *virt, uint32_t bus, uint32_t pages, int caching)
{
    (void)c; (void)virt;
    uint32_t i = (bus - ARENA_PHYS) / 4096u;
    for (uint32_t k = 0; k < pages; k++) caching_of[i + k] = caching;
    set_caching_calls++;
    return 0;
}
static linuxdrm_u64 p_ram(void *c) { (void)c; return 64ull << 20; }
static void p_unmap(void *c, const void *space, linuxdrm_u64 offset, linuxdrm_u64 bytes)
{ (void)c; linuxdrm_ciuki_revoke(space, offset, bytes); }

static uint64_t clock_ns = 1000000000ull;
static void *p_alloc(void *c, size_t n) { (void)c; return malloc(n); }
static void p_free(void *c, void *p) { (void)c; free(p); }
static linuxdrm_u64 p_now(void *c) { (void)c; return clock_ns; }
static void p_delay(void *c, unsigned us) { (void)c; clock_ns += us * 1000ull; }
static void p_step(void *c) { (void)c; clock_ns += 50000; }
static void p_log(void *c, const char *line)
{
    (void)c;
    if (getenv("LINUXDRM_TEST_VERBOSE") || strstr(line, "BUG") || strstr(line, "WARN")) printf("  [layer] %s\n", line);
}
static const struct linuxdrm_platform platform = {
    .alloc = p_alloc, .free = p_free, .now_ns = p_now, .delay_us = p_delay, .step = p_step, .log = p_log,
    .unmap = p_unmap, .dma_alloc_run = p_run_alloc, .dma_free_run = p_run_free, .vmap = p_vmap, .vunmap = p_vunmap,
    .set_caching = p_set_caching, .ram_bytes = p_ram,
};

/* ---- the calling process's memory --------------------------------------- */
static int u_read(void *ctx, void *dst, uint32_t a, uint32_t n)
{
    (void)ctx;
    if (a < 0x10000u || (uint64_t)a + n > 0x100000000ull) return -EFAULT;
    memcpy(dst, (const void *)(uintptr_t)a, n);
    return 0;
}
static int u_write(void *ctx, uint32_t a, const void *src, uint32_t n)
{
    (void)ctx;
    if (a < 0x10000u || (uint64_t)a + n > 0x100000000ull) return -EFAULT;
    memcpy((void *)(uintptr_t)a, src, n);
    return 0;
}
static const struct drm_user_copy user = { NULL, u_read, u_write };

/* ---- the owner's client mappings ----------------------------------------- */
#define SLOTS 16u
struct slot {
    struct linuxdrm_ciuki_map *map;
    unsigned char *va;
    uint32_t pages, prot;
    unsigned char present[64];
    int caching;                                  /* of page 0 when mapped */
};
static struct slot slots[SLOTS];
static unsigned refaults, refusals, revoked_pages, presents;

/* Round 6 (D2 amended): BAR0 is part of the arena after the RAM pages, so
 * a VRAM frame maps like a RAM one; the owner lends VRAM_FIRST ..
 * VRAM_FIRST + VRAM_BYTES of it for 3D. */
#define BAR0_PHYS 0xE0000000u
#define BAR0_PAGES 2048u                           /* 8 MiB */
#define VRAM_FIRST (1u << 20)
#define VRAM_BYTES (4u << 20)
static unsigned vram_maps;
static void map_page(struct slot *s, uint32_t i, uint32_t frame)
{
    CHECK(frame & LINUXDRM_CIUKI_FRAME_VALID);
    uint32_t phys = frame & ~0xFFFu;
    if (phys >= BAR0_PHYS && phys < BAR0_PHYS + BAR0_PAGES * 4096u) {
        /* A VRAM object's frame: only inside the lent 3D VRAM, write-combined. */
        CHECK(phys >= BAR0_PHYS + VRAM_FIRST && phys < BAR0_PHYS + VRAM_FIRST + VRAM_BYTES);
        CHECK((int)(frame & LINUXDRM_CIUKI_FRAME_CACHING) == LINUXDRM_CACHING_WC);
        CHECK(!hm_map(s->va + (size_t)i * 4096u, ARENA_PAGES + (phys - BAR0_PHYS) / 4096u, (s->prot & 2u) != 0));
        if (i < 64) s->present[i] = 1;
        if (!i) s->caching = LINUXDRM_CACHING_WC;
        vram_maps++;
        return;
    }
    CHECK(phys >= ARENA_PHYS && phys < ARENA_PHYS + ARENA_PAGES * 4096u);
    uint32_t page = (phys - ARENA_PHYS) / 4096u;
    CHECK(used[page]);                                     /* a live page of the layer */
    CHECK((int)(frame & LINUXDRM_CIUKI_FRAME_CACHING) == caching_of[page]);
    CHECK(!hm_map(s->va + (size_t)i * 4096u, page, (s->prot & 2u) != 0));
    if (i < 64) s->present[i] = 1;
    if (!i) s->caching = (int)(frame & LINUXDRM_CIUKI_FRAME_CACHING);
}

static int o_map(void *ctx, struct linuxdrm_ciuki_map *m, uint32_t pages, uint32_t prot, uint32_t *address, void **cookie)
{
    (void)ctx;
    struct slot *s = NULL;
    for (unsigned i = 0; i < SLOTS && !s; i++) if (!slots[i].map) s = &slots[i];
    if (!s || pages > 64) return -ENOMEM;
    unsigned char *va = hm_reserve(pages);
    if (!va) return -ENOMEM;
    *s = (struct slot){ .map = m, .va = va, .pages = pages, .prot = prot };
    for (uint32_t i = 0; i < pages; i++) map_page(s, i, linuxdrm_ciuki_map_frame(m, i));
    *address = (uint32_t)(uintptr_t)va;
    *cookie = s;
    return 0;
}
static void o_revoke(void *ctx, void *cookie, uint32_t first, uint32_t count)
{
    (void)ctx;
    struct slot *s = cookie;
    CHECK(s->map && first + count <= s->pages);
    CHECK(!hm_absent(s->va + (size_t)first * 4096u, count));
    for (uint32_t i = first; i < first + count && i < 64; i++) s->present[i] = 0;
    revoked_pages += count;
}
static void slot_release(struct slot *s)
{
    struct linuxdrm_ciuki_map *m = s->map;
    hm_release(s->va, s->pages);
    *s = (struct slot){0};
    linuxdrm_ciuki_map_released(m);
}
static int o_unmap(void *ctx, void *cookie) { (void)ctx; slot_release(cookie); return 0; }
static uint32_t fb_pixels[256 * 64];
/* Round 5: the one PRESENT hook (record + lease); this owner presents with
 * the CPU through the adapter's view of the object (linuxdrm_ciuki_present_view). */
static int o_present(void *ctx, struct linuxdrm_file *f, const struct ciuki_drm_present *r,
                     const struct ciuki_drm_info *lease)
{
    (void)ctx;
    if (r->width > 256 || r->height > 64 || r->cpp != 4 || r->width > lease->width || r->height > lease->height)
        return -EINVAL;
    struct linuxdrm_bo_view v;
    int e = linuxdrm_ciuki_present_view(f, r, &v);
    if (e) return e;
    if (v.iomem) { e = linuxdrm_ciuki_present_view_end(f, &v); return e ? e : -EINVAL; }
    for (uint32_t y = 0; y < r->height; y++)
        memcpy(&fb_pixels[y * 256], (const char *)v.pixels + r->offset + (size_t)y * r->pitch, (size_t)r->width * 4);
    e = linuxdrm_ciuki_present_view_end(f, &v);
    if (e) return e;
    presents++;
    return 0;
}

/* The #PF of a client access (SIGSEGV, gallium_map_host.c): an absent
 * page of an owner mapping faults in again through the adapter (0); any
 * other access is the test's (nonzero). */
static int on_fault(void *address)
{
    unsigned char *a = address;
    for (unsigned i = 0; i < SLOTS; i++) {
        struct slot *s = &slots[i];
        if (!s->map || a < s->va || a >= s->va + (size_t)s->pages * 4096u) continue;
        uint32_t index = (uint32_t)(a - s->va) / 4096u;
        if (s->present[index]) return -1;           /* a protection fault, not a revoke */
        uint32_t frame;
        int e = linuxdrm_ciuki_fault(s->map, index, &frame);
        if (!e) { map_page(s, index, frame); refaults++; return 0; }
        refusals++;
        return e;
    }
    return -1;
}

/* ---- the display owner: service, lease, layout ---------------------------- */
#define PID 10u
static struct render3d_service *service;
static struct linuxdrm_device *device;
/* fx-d3d89 round 4: the screen at the depth the client opens with (drm.c refuses another drawable depth at OPEN). */
static struct fb_device fb = { .width = 1024, .height = 768, .bpp = 32, .generation = 7 };
static uint32_t layout_driver, layout_heap;
static unsigned controls;
static unsigned char *bar0;

static void *allocate(void *x, size_t n) { (void)x; return calloc(1, n); }
static void deallocate(void *x, void *p) { (void)x; free(p); }
static bool qualified(void *x, uint32_t g) { (void)x; return g == service->generation; }
static const struct render3d_backend backend = { .drm = &linuxdrm_ciuki_driver, .qualified = qualified };
static int layout(void *ctx, const struct render3d_service *s, const struct ciuki_w32_render3d_args *a,
                  struct ciuki_drm_info *i)
{
    (void)ctx;
    *i = (struct ciuki_drm_info){ .version = CIUKI_DRM_VERSION, .driver = layout_driver, .generation = s->generation,
                                  .width = a->width, .height = a->height, .color_bits = 32, .depth_bits = 24,
                                  .heap_bytes = layout_heap };
    return 0;
}
static struct linuxdrm_ciuki_owner owner;

/* fx-gpuhist round 24: the window present of this owner (adapter.h
 * present_window_bo): the CPU through a view of the recorded object, one
 * copy per rectangle, onto the screen the kernel names. Round 25 (lead
 * decision 2): the view is of the object the adapter holds
 * (linuxdrm_bo_vmap_object), never of the record's handle. */
static uint32_t screen_pixels[1024 * 768];
static unsigned window_copies;
static int o_present_window(void *ctx, struct linuxdrm_file *f, struct drm_gem_object *frame,
                            const struct ciuki_drm_present *r, const struct ciuki_drm_info *lease,
                            const struct fb_device *screen, const uint32_t (*rect)[6], unsigned count)
{
    (void)ctx;
    if (!frame || r->cpp != 4 || r->width > lease->width || r->height > lease->height || screen->bpp != 32 ||
        screen->mapped != (uint8_t *)screen_pixels) return -EINVAL;
    if (!count) return 0;
    struct linuxdrm_bo_view v;
    int e = linuxdrm_bo_vmap_object(f, frame, &v);
    if (e) return e;
    if (v.iomem || r->offset + (uint64_t)(r->height - 1) * r->pitch + (uint64_t)r->width * 4u > v.bytes) {
        linuxdrm_bo_vunmap(f, &v);
        return -EINVAL;
    }
    for (unsigned i = 0; i < count; i++)
        for (uint32_t y = 0; y < rect[i][5]; y++)
            memcpy(screen->mapped + (size_t)(rect[i][3] + y) * screen->pitch + (size_t)rect[i][2] * 4u,
                   (const char *)v.pixels + r->offset + (size_t)(rect[i][1] + y) * r->pitch + (size_t)rect[i][0] * 4u,
                   (size_t)rect[i][4] * 4u);
    linuxdrm_bo_vunmap(f, &v);
    window_copies++;
    return 0;
}
static int window_mode;
static struct ciuki_w32_render3d_args window_args;
static const struct fb_device window_screen = { .width = 1024, .height = 768, .pitch = 4096, .bpp = 32,
                                                .mapped = (uint8_t *)screen_pixels, .generation = 7 };
static int window_present(struct ciuki_w32_render3d_args *a, unsigned flags)
{
    struct render3d_window w = { .x = 100, .y = 50, .count = 2, .flags = flags,
                                 .box = { { 100, 50, 180, 170 }, { 180, 50, 260, 110 } } };
    return drm_present_window(service, PID, a, &window_screen, &w);
}
void kernel_window(int on) { window_mode = on; }
const uint32_t *kernel_screen(void) { return screen_pixels; }
unsigned kernel_window_copies(void) { return window_copies; }
void kernel_screen_clear(void) { memset(screen_pixels, 0, sizeof(screen_pixels)); }
unsigned kernel_frame_holds(void)
{
    struct linuxdrm_stats st;
    linuxdrm_get_stats(device, &st);
    return st.bo_holds_ciuki;
}
int kernel_repaint(void)
{
    struct ciuki_w32_render3d_args a = window_args;
    a.resource = CIUKI_DRM_FRONT;
    return window_present(&a, R3D_WINDOW_RELEASE | R3D_WINDOW_REPAINT);
}

void kernel_up(void)
{
    arena = hm_arena(ARENA_PAGES + BAR0_PAGES);
    CHECK(arena);
    bar0 = arena + (size_t)ARENA_PAGES * 4096u;      /* round 6: BAR0 in the arena (VRAM client mappings) */
    CHECK(!hm_fault_handler(on_fault));
    CHECK(!linuxdrm_init(&platform));
    struct linuxdrm_owner o = { .size = sizeof(o), .name = "0000:01:00.0", .vendor = 0x1002, .device = 0x4e44,
                                .bar = { BAR0_PHYS }, .bar_bytes = { BAR0_PAGES * 4096u }, .bar_map = { bar0 },
                                .vram_first = VRAM_FIRST, .vram_bytes = VRAM_BYTES, .ram_budget = 8u << 20 };
    CHECK(!linuxdrm_bind(&ciuki_map_module, &o, &device));
    service = calloc(1, sizeof(*service));
    CHECK(service);
    service->backend = &backend; service->generation = 7; service->admission = true;
    service->host = (struct render3d_host){ .alloc = allocate, .free = deallocate };
    owner = (struct linuxdrm_ciuki_owner){ .service = service, .device = device, .layout = layout, .map_client = o_map,
                                           .revoke_client = o_revoke, .unmap_client = o_unmap, .present_bo = o_present,
                                           .present_window_bo = o_present_window };
    CHECK(!linuxdrm_ciuki_register(&owner));
}

void kernel_layout(uint32_t driver, uint32_t heap_bytes) { layout_driver = driver; layout_heap = heap_bytes; }
unsigned kernel_files_open(void)
{
    struct linuxdrm_stats st;
    linuxdrm_get_stats(device, &st);
    return st.files_open;
}
unsigned kernel_objects(void) { return 0; }
unsigned kernel_controls(void) { return controls; }
int kernel_client_open(void) { return service->drm != NULL; }
void kernel_revoke(void) { service->generation++; fb.generation = service->generation; }
static bool gone(uint32_t p, uint32_t t, uint32_t g) { (void)p; (void)t; (void)g; return false; }
void kernel_reap(void) { drm_reap(service, gone); }

int kernel_transport(void *opaque, struct ciuki_w32_render3d_args *a, void *data)
{
    (void)opaque;
    if (a->kind == CIUKI_DRM_CONTROL_REF) {
        struct drm_control_ref r = { .user = &user, .record_bytes = a->bytes };
        if (a->bytes != sizeof(r.ioctl) || !data) return -EINVAL;
        memcpy(&r.ioctl, data, sizeof(r.ioctl));
        uint32_t kbytes = r.ioctl.argument_bytes, at = r.ioctl.argument_address;
        if (kbytes > CIUKI_DRM_IOCTL_ARGUMENT_MAX) return -EINVAL;
        if (kbytes && (!at || (uint64_t)at + kbytes > UINT32_MAX)) return -EFAULT;
        unsigned char *k = NULL;
        if (kbytes) {
            k = malloc(kbytes);
            CHECK(k);
            if (u_read(NULL, k, at, kbytes)) { free(k); return -EFAULT; }
        }
        r.argument = k;
        r.argument_bytes = kbytes;
        controls++;
        int e = drm_dispatch(service, PID, a, &r, a->bytes, &fb, true);
        uint32_t out = drm_control_out(service, a->resource, k, kbytes);
        if (out && u_write(NULL, at, k, out)) e = -EFAULT;
        free(k);
        return e;
    }
    /* fx-gpuhist round 24: the client is a full-screen lease's (production: display_present_drm_control's
     * drm_dispatch_lease); drm_dispatch's OPEN is a window drawable's (drm.c window_open). */
    if (a->kind == CIUKI_DRM_OPEN && !window_mode) return drm_dispatch_lease(service, PID, a, data, a->bytes, &fb);
    if (a->kind == CIUKI_DRM_PRESENT_WINDOW && window_mode) {
        window_args = *a;
        return window_present(a, R3D_WINDOW_RELEASE);
    }
    return drm_dispatch(service, PID, a, data, a->bytes, &fb, a->kind != CIUKI_DRM_QUERY);
}

/* ---- round 4 accessors ------------------------------------------------------ */
void kernel_map_counters(struct kernel_map_counters *c)
{
    struct linuxdrm_ciuki_map_stats st;
    linuxdrm_ciuki_map_stats(&st);
    unsigned live_slots = 0;
    for (unsigned i = 0; i < SLOTS; i++) live_slots += slots[i].map != NULL;
    *c = (struct kernel_map_counters){ .refaults = refaults, .refusals = refusals, .revoked_pages = revoked_pages,
                                       .presents = presents, .records = st.live, .maps = st.maps, .unmaps = st.unmaps,
                                       .revokes = st.revokes, .slots = live_slots, .set_caching = set_caching_calls,
                                       .runs_live = runs_live, .vmaps_live = vmaps_live, .vram_maps = vram_maps };
}
int kernel_map_caching(const void *address)
{
    for (unsigned i = 0; i < SLOTS; i++)
        if (slots[i].map && (const unsigned char *)address == slots[i].va) return slots[i].caching;
    return -1;
}
/* The physical page behind a user address (for "the same page" checks). */
uint32_t kernel_map_phys(const void *address)
{
    for (unsigned i = 0; i < SLOTS; i++) {
        struct slot *s = &slots[i];
        const unsigned char *a = address;
        if (!s->map || a < s->va || a >= s->va + (size_t)s->pages * 4096u) continue;
        return linuxdrm_ciuki_map_frame(s->map, (uint32_t)(a - s->va) / 4096u) & ~0xFFFu;
    }
    return 0;
}
const uint32_t *kernel_fb(void) { return fb_pixels; }
/* The process exits: every owner mapping goes (ua_destroy's release). */
void kernel_process_exit(void)
{
    for (unsigned i = 0; i < SLOTS; i++) if (slots[i].map) slot_release(&slots[i]);
}

void kernel_down(void)
{
    CHECK(!service->drm && kernel_files_open() == 0);
    linuxdrm_ciuki_unregister(&owner);
    struct linuxdrm_stats st;
    linuxdrm_get_stats(device, &st);
    CHECK(st.bugs == 0 && st.hangs == 0 && st.quarantined == 0 && st.warns == 0);
    CHECK(!linuxdrm_unbind(device));
    device = NULL;
    free(service);
    service = NULL;
    CHECK(runs_live == 0 && vmaps_live == 0);
    hm_arena_close();
}
