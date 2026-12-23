/* SPDX-License-Identifier: GPL-2.0-only
 * fx-chromeh6 part 3: host qualification of the production kernel owner of
 * the VX900 Chrome9 HD (src/kernel/drivers/video/unichrome/chrome9_owner.c,
 * UNICHROM.CKM's provider for PCI 1106:7122) driving the whole Chrome9 DRM
 * module (chrome9_port.o) on the shared layer against the independent VX900
 * register model (chrome9_vx900_model.h). The port harness
 * (chrome9_port_test.c) supplies the layer's platform (the kernel's, in
 * production: linuxdrm_kernel_init), the model and the client helpers; this
 * file supplies only the kernel services the owner calls: a resource
 * registry with generations, the MMIO windows, the PCI inventory, fbdev's
 * scanout, the render3d service and the attempt marker. The owner's
 * hardware primitives (MMIO, VGA ports, CF8/CFC, CLFLUSH) reach the model
 * through CHROME9_OWNER_HOST_TEST hooks. The presentation (obligation 4c,
 * decision D2) is the whole X.Org modesetting DDX 0.9.0 composition
 * (msddx/, the shared xddx server) linked as in production, on a DVI sink
 * of the display model. One scenario per process; runner:
 * tests/host/test_chrome9_owner.py. */
#define main chrome9_port_main
#include "chrome9_port_test.c"
#undef main
/* The harness's host <fcntl.h>/<sys/mman.h> names; ciuki/abi.h defines the
 * CiukiOS values of the same names (only abi.h's are used below). */
#undef O_ACCMODE
#undef O_APPEND
#undef O_CLOEXEC
#undef O_CREAT
#undef O_DIRECTORY
#undef O_EXCL
#undef O_NONBLOCK
#undef O_RDONLY
#undef O_RDWR
#undef O_TRUNC
#undef O_WRONLY
#undef PROT_EXEC
#undef PROT_NONE
#undef PROT_READ
#undef PROT_WRITE
#undef S_IFCHR
#undef S_IFDIR
#undef S_IFMT
#undef S_IFREG
#undef MAP_SHARED
#undef MAP_PRIVATE
#undef MAP_FAILED
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include <ciuki/kernel.h>
#include <ciuki/registry.h>
#include <ciuki/fbdev.h>
#include <ciuki/vga_ports.h>
#include <ciuki/display_driver.h>
#include "../../src/kernel/drivers/video/render3d.h"
#include "../../src/kernel/drivers/video/linuxdrm/adapter.h"
#include "../../src/kernel/drivers/video/drm/drm.h"
#include "../../src/kernel/drivers/video/unichrome/chrome9_owner.h"
/* UNICHROM.CKM's descriptor and declarative records, as the family tests
 * read them (kmod_family_fixture.h); the UniChrome provider itself is
 * tests/host/unichrome_test.c's. */
#include "../../src/kernel/drivers/video/unichrome/module.c"
#include "kmod_family_fixture.h"

struct ciuki_boot_info g_boot;
const struct display_driver unichrome_driver = {0};
static unsigned unichrome_exits, windows_at_unichrome_exit;
static unsigned window_releases;
void unichrome_module_exit(void) { unichrome_exits++; windows_at_unichrome_exit = window_releases; }

/* ---- the resource registry (core/registry.c semantics the owner relies on) ---- */
#define R_MAX 32u
static struct resource res[R_MAX];
static unsigned res_count;
static gen_t next_gen = 100;
static unsigned quiesce_refusals;
int registry_claim(enum res_type type, uint32_t start, uint32_t end, const char *owner, bool share)
{
    if (start >= end) return -EINVAL;
    for (unsigned i = 0; i < res_count; i++) {
        const struct resource *r = &res[i];
        if (r->state == RS_RELEASED || r->type != type) continue;
        if (start < r->end && r->start < end && !(share && r->shareable)) return -EBUSY;
    }
    unsigned slot = res_count;
    for (unsigned i = 0; i < res_count; i++) if (res[i].state == RS_RELEASED) { slot = i; break; }
    CHECK(slot < R_MAX);
    if (slot == res_count) res_count++;
    res[slot] = (struct resource){ .type = type, .start = start, .end = end, .owner = owner,
                                   .generation = next_gen++, .state = RS_CLAIMED, .shareable = share };
    return (int)slot;
}
static struct resource *live_res(int h, gen_t g)
{
    return h >= 0 && (unsigned)h < res_count && res[h].generation == g ? &res[h] : NULL;
}
int registry_activate(int h, gen_t g)
{ struct resource *r = live_res(h, g); if (!r || r->state != RS_CLAIMED) return -EINVAL; r->state = RS_ACTIVE; return 0; }
bool registry_valid(int h, gen_t g)
{ struct resource *r = live_res(h, g); return r && r->state != RS_RELEASED && r->state != RS_QUARANTINED; }
const struct resource *registry_get(unsigned i) { return i < res_count ? &res[i] : NULL; }
int registry_quiesce(int h, gen_t g, registry_idle_proof_fn proof)
{
    struct resource *r = live_res(h, g);
    if (!r || r->state != RS_ACTIVE) return -EINVAL;
    r->state = RS_QUIESCING;
    if (!proof(h, g)) { r->state = RS_QUARANTINED; quiesce_refusals++; return -EIO; }
    return 0;
}
int registry_release(int h, gen_t g)
{
    struct resource *r = live_res(h, g);
    if (!r || (r->state != RS_CLAIMED && r->state != RS_QUIESCING)) return -EINVAL;
    r->state = RS_RELEASED;
    return 0;
}
int registry_quarantine(int h, gen_t g)
{ struct resource *r = live_res(h, g); if (!r) return -EINVAL; r->state = RS_QUARANTINED; return 0; }
static unsigned owned_claims(enum res_state state)
{
    unsigned n = 0;
    for (unsigned i = 0; i < res_count; i++)
        if (res[i].owner && !strncmp(res[i].owner, "chrome9", 7) && res[i].state == state) n++;
    return n;
}
static int claim_of(const char *owner)
{
    for (unsigned i = 0; i < res_count; i++)
        if (res[i].owner && !strcmp(res[i].owner, owner) && res[i].state != RS_RELEASED) return (int)i;
    return -1;
}

/* ---- MMIO windows (core/vmm.c: reserved once, replaced, revoked, released) ---- */
static unsigned reserves, replaces, revokes;
static uint32_t replaced_phys[4];
void *vmm_reserve_mmio(uint32_t capacity)
{ CHECK_EQ(capacity, CHROME9_OWNER_REG_WINDOW); reserves++; return (void *)(uintptr_t)(0xf8000000u + reserves * 0x20000u); }
void *vmm_replace_mmio(void *window, uint32_t capacity, uint32_t phys, uint32_t bytes)
{
    CHECK_EQ(capacity, CHROME9_OWNER_REG_WINDOW);
    CHECK_EQ(bytes, CHROME9_OWNER_REG_WINDOW);
    replaced_phys[replaces++ % 4] = phys;
    return window;
}
void vmm_revoke_mmio(void *mapped, uint32_t bytes) { (void)mapped; CHECK_EQ(bytes, CHROME9_OWNER_REG_WINDOW); revokes++; }
void vmm_release_mmio(void *window, uint32_t capacity) { (void)window; CHECK_EQ(capacity, CHROME9_OWNER_REG_WINDOW); window_releases++; }

/* ---- the PCI inventory: VX900 GPU 00:01.0 and the north-bridge functions ---- */
static struct pci_func pci[4];
static unsigned pci_n;
static uint32_t gpu_bar_bytes[3] = { C9M_REG_BYTES, C9M_REG_BYTES, VRAM_BYTES };
static void pci_setup(void)
{
    pci_n = 0;
    pci[pci_n++] = (struct pci_func){ .bus = 0, .dev = 1, .fn = 0, .vendor = 0x1106, .device = 0x7122,
        .sub_vendor = 0x1106, .sub_device = 0x7122, .class_code = 3, .irq_line = IRQ_LINE, .irq_pin = 1,
        .command = 7, .bar = {BAR0_BUS, BAR1_BUS, BAR2_BUS | 8u} };
    pci[pci_n++] = (struct pci_func){ .bus = 0, .dev = 0, .fn = 0, .vendor = 0x1106, .device = 0x0410, .class_code = 6 };
    pci[pci_n++] = (struct pci_func){ .bus = 0, .dev = 0, .fn = 2, .vendor = 0x1106, .device = 0x2410, .class_code = 6 };
    pci[pci_n++] = (struct pci_func){ .bus = 0, .dev = 0, .fn = 3, .vendor = 0x1106, .device = 0x3410, .class_code = 6 };
}
unsigned pci_count(void) { return pci_n; }
const struct pci_func *pci_get(unsigned i) { return i < pci_n ? &pci[i] : NULL; }
static bool is_gpu(const struct pci_func *f) { return f && f->vendor == 0x1106 && f->device == 0x7122; }
uint32_t pci_bar_bytes(const struct pci_func *f, unsigned bar) { return is_gpu(f) && bar < 3 ? gpu_bar_bytes[bar] : 0; }
uint32_t pci_bar_flags(const struct pci_func *f, unsigned bar)
{ return is_gpu(f) && bar < 3 ? PCI_RES_MEM | (bar == 2 ? PCI_RES_PREFETCH : 0) : 0; }

/* ---- display services ----------------------------------------------------------- */
static struct fb_device owner_fb;
const struct fb_device *fbdev_get(void) { return &owner_fb; }
static void fb_setup(void)
{
    owner_fb = (struct fb_device){ .width = 1024, .height = 768, .pitch = 4096, .size = 4096u * 768u,
        .phys = BAR2_BUS, .mapped = M.vram, .bpp = 32, .present = true,
        .red_size = 8, .red_pos = 16, .green_size = 8, .green_pos = 8, .blue_size = 8, .blue_pos = 0 };
    owner_fb.handle = registry_claim(RES_MMIO, owner_fb.phys, owner_fb.phys + owner_fb.size, "fbdev", false);
    CHECK(owner_fb.handle >= 0);
    owner_fb.generation = res[owner_fb.handle].generation;
    CHECK_EQ(registry_activate(owner_fb.handle, owner_fb.generation), 0);
}
const struct display_driver *display_driver_select(const struct fb_device *fb, const struct display_driver *const *t,
                                                   unsigned n, const struct pci_func **out)
{
    (void)fb;
    for (unsigned i = 0; i < n; i++)
        for (unsigned f = 0; f < pci_n; f++)
            if (t[i]->probe && t[i]->probe(&pci[f])) { *out = &pci[f]; return t[i]; }
    return NULL;
}
/* fbdev_accel_scanout (drivers/fbdev.c:755-779): the presenter's view lent
 * to the accelerator's front for this generation, then withdrawn. The
 * real checks: same size and depth, a mapped linear layout, phys + size
 * inside 32 bits. */
static struct fb_device lent;
static bool lent_live;
static unsigned lends, withdrawals;
static bool lend_refused;
int fbdev_accel_scanout(uint32_t generation, const struct fb_device *view)
{
    if (generation != owner_fb.generation) return -EBUSY;
    if (view && lend_refused) return -EINVAL;
    if (!view) {
        if (lent_live) { lent_live = false; withdrawals++; }
        return 0;
    }
    if (lent_live || !view->mapped || view->windowed || view->width != owner_fb.width ||
        view->height != owner_fb.height || view->bpp != owner_fb.bpp || view->pitch < view->width * 4u ||
        (uint64_t)view->pitch * view->height > view->size || (uint64_t)view->phys + view->size > UINT32_MAX)
        return -EINVAL;
    lent = *view;
    lent_live = true;
    lends++;
    return 0;
}
static struct kms_fb lent_fb(void)
{
    struct kms_fb b = { .pitch = lent.pitch, .width = lent.width, .height = lent.height, .size = lent.size };
    b.view.pixels = lent.mapped;
    b.view.bytes = lent.size;
    return b;
}
static bool accel_off;
bool display_accel_disabled(const char **reason) { if (accel_off && reason) *reason = "safe_mode"; return accel_off; }
static bool marker_live, marker_from_previous_boot;
static unsigned marker_writes, marker_clears;
int display_attempt_marker(struct vfs *vfs, const char *id, uint16_t vendor, uint16_t device, const char *legacy,
                           bool clear, bool *previous, const char *diagnostic)
{
    (void)vfs; (void)diagnostic;
    CHECK(!strcmp(id, "chrome9") && vendor == 0x1106 && device == 0x7122 && !legacy);
    if (clear) { marker_live = false; marker_clears++; return 0; }
    *previous = marker_from_previous_boot;
    if (!marker_from_previous_boot) { marker_live = true; marker_writes++; }
    return 0;
}
void klog(const char *fmt, ...)
{
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    t_log(NULL, line);
}
void crit_begin(void) {}
void crit_end(void) {}
/* fbdev_render3d_enter/leave (drivers/fbdev.c:3857): the presenter's 3D
 * section around the owner's PRESENT copy; refused for another generation
 * (a mode change) or while the test holds the presenter (render3d_refuse). */
static unsigned r3d_enters, r3d_leaves;
static bool r3d_refuse, r3d_inside;
int fbdev_render3d_enter(uint32_t generation)
{
    CHECK(!r3d_inside);
    if (generation != owner_fb.generation || r3d_refuse) return -EBUSY;
    r3d_inside = true;
    r3d_enters++;
    return 0;
}
void fbdev_render3d_leave(void) { CHECK(r3d_inside); r3d_inside = false; r3d_leaves++; }

/* ---- the layer's kernel side (kernel.c) --------------------------------------- */
static unsigned kernel_inits;
int linuxdrm_kernel_init(void)
{
    if (!kernel_inits++) layer_init();
    return 0;
}
static unsigned hook_installs;
/* fx-chromeh6 part 4: the registered owner record (its layout and present
 * hooks), for tests/host/gallium_chrome9_e2e_test.c. */
static struct linuxdrm_ciuki_owner *hooked;
void linuxdrm_kernel_owner_hooks(struct linuxdrm_ciuki_owner *o) { CHECK(o && o->device); hook_installs++; hooked = o; }

/* ---- render3d: the service the display class attaches to the bound family ---- */
static struct linuxdrm_file *service_clients[4];
static unsigned service_client_count, service_closes;
static bool render3d_busy;
void render3d_init(struct render3d_service *s, const struct render3d_host *h, uint32_t generation,
                   const struct render3d_backend *b, void *device, struct render3d_extent heap)
{
    (void)heap;
    memset(s, 0, sizeof(*s));
    if (h) s->host = *h;
    s->generation = generation; s->backend = b; s->device = device; s->admission = true;
}
/* render3d_close: the service's clients closed (drm.c: their layer files),
 * then the backend detached. A busy service refuses (-EBUSY). */
int render3d_close(struct render3d_service *s)
{
    if (render3d_busy) return -EBUSY;
    for (unsigned i = 0; i < service_client_count; i++) CHECK_EQ(linuxdrm_close(service_clients[i]), 0);
    service_client_count = 0;
    service_closes++;
    if (s->backend && s->backend->detach) s->backend->detach(s, s->device);
    s->backend = NULL;
    return 0;
}
bool render3d_close_retained(const struct render3d_service *s, int error) { (void)s; (void)error; return false; }
void render3d_device_lost(struct render3d_service *s) { s->quarantined = true; s->admission = false; }

/* ---- the owner's hardware primitives on the model ------------------------------ */
static uint32_t max_offset[2];
static unsigned cpu_line = 64;
static bool cpu_has_clflush = true;
static unsigned owner_wbinvds;
static void track(unsigned bar, uint32_t off, unsigned bytes)
{
    CHECK(bar <= 1 && off + bytes <= CHROME9_OWNER_REG_WINDOW);
    if (off + bytes > max_offset[bar]) max_offset[bar] = off + bytes;
}
uint32_t chrome9_owner_test_mmio_read(unsigned bar, uint32_t off, unsigned bytes)
{ track(bar, off, bytes); return c9m_mmio_read(&M, bar, off, bytes); }
void chrome9_owner_test_mmio_write(unsigned bar, uint32_t off, uint32_t value, unsigned bytes)
{ track(bar, off, bytes); c9m_mmio_write(&M, bar, off, value, bytes); }
uint32_t chrome9_owner_test_port_read(uint16_t p, unsigned bytes) { return c9m_port_read(&M, p, bytes); }
void chrome9_owner_test_port_write(uint16_t p, uint32_t v, unsigned bytes)
{ if (M.revoked) M.writes_after_revoke++; c9m_port_write(&M, p, v, bytes); }
int chrome9_owner_test_cfg_read(unsigned devfn, unsigned where, uint32_t *v, unsigned bytes)
{ return c9m_pci_read(&M, devfn, where, v, bytes) ? -EIO : 0; }
int chrome9_owner_test_cfg_write(unsigned devfn, unsigned where, uint32_t v, unsigned bytes)
{ return c9m_pci_write(&M, devfn, where, v, bytes) ? -EIO : 0; }
bool chrome9_owner_test_cpu_clflush(unsigned *line) { *line = cpu_line; return cpu_has_clflush; }
void chrome9_owner_test_delay(unsigned us) { t_delay(NULL, us); }
uint64_t chrome9_owner_test_now_us(void) { return M.clock_ns / 1000u; }
/* The kernel heap the owner's DDX services use (core/kheap.c; kpages.h's
 * hosted pages are calloc). */
void *(kmalloc)(size_t bytes) { return calloc(1, bytes ? bytes : 1); }
void kfree(void *p) { free(p); }
void chrome9_owner_test_clflush(const void *a, unsigned long n, bool clflush, unsigned line)
{
    if (clflush) {
        CHECK_EQ(line, cpu_line);
        o_clflush(NULL, a, n);          /* the harness's per-line write-back on the model */
        return;
    }
    /* WBINVD: every dirty line of every live run written back. */
    owner_wbinvds++;
    for (unsigned i = 0; i < M.ndma; i++)
        if (M.dma[i].live)
            for (uint64_t b = 0; b < M.dma[i].bytes; b += C9M_LINE) c9m_clflush_line(&M, M.dma[i].bus + b);
}

/* ---- owner steps --------------------------------------------------------------- */
static struct render3d_service service;
static void *host_alloc(void *ctx, size_t n) { (void)ctx; return calloc(1, n); }
static void host_free(void *ctx, void *p) { (void)ctx; free(p); }
static const struct render3d_host service_host = { .alloc = host_alloc, .free = host_free };
/* VESA DMT 1024x768@60 (the firmware mode's size, in the DVI sink's EDID
 * established timings): the mode the DDX sets for the owner's layout. */
static const struct drm_mode_modeinfo XGA = {
    .clock = 65000, .hdisplay = 1024, .hsync_start = 1048, .hsync_end = 1184, .htotal = 1344,
    .vdisplay = 768, .vsync_start = 771, .vsync_end = 777, .vtotal = 806, .vrefresh = 60,
    .flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC };
static void setup(void)
{
    pci_setup();
    fb_setup();
    ioremap_budget = 64u << 20;         /* the kernel's vmap region (core/vmm.c VMAP_REGION..VMAP_END) */
    ioremap_refuse_first = ioremap_refuse_end = 0;
    /* The board as the video BIOS leaves it: IGA1 scanning the firmware
     * picture at BAR2 offset 0, a DVI monitor on DVP1. */
    c9m_display_boot(&M);
    c9m_edid(M.disp.dvi_edid, &DVI_SINK, "CIUKI DVI");
    M.disp.dvi_sink = true;
    for (unsigned y = 0; y < owner_fb.height; y++)
        for (unsigned x = 0; x < owner_fb.width; x++)
            ((uint32_t *)(owner_fb.mapped + (size_t)y * owner_fb.pitch))[x] = pattern(x, y, 1);
}
/* The presentation of a started owner: the DDX's front lent to fbdev holds
 * the firmware picture and IGA1 scans it at the firmware mode's size. */
static void check_presenting(void)
{
    CHECK(lent_live);
    CHECK_EQ(lent.phys, 0);                     /* GART-scanned system memory: no linear alias */
    struct kms_fb b = lent_fb();
    for (unsigned y = 0; y < owner_fb.height; y += 37)
        for (unsigned x = 0; x < owner_fb.width; x += 29) CHECK_EQ(*kms_px(&b, x, y), pattern(x, y, 1));
    display_settle();
    check_timing(&XGA, lent.pitch);
    CHECK_EQ(c9m_dvi_signal(&M), NULL);
    struct c9m_timing tm;
    c9m_timing(&M, &tm);
    CHECK_EQ(tm.location, 1);                   /* the translated SF: the DDX's dumb front */
    check_frame(&b, &XGA);
    struct chrome9_owner_stats os;
    chrome9_owner_get_stats(&os);
    CHECK(os.presenting && !os.ddx_refused && !os.ddx_failures);
}
static const struct accel_ops *owner_start(void)
{
    CHECK(chrome9_driver.probe(&pci[0]));
    if (!chrome9_driver.eligible(&owner_fb)) return NULL;
    if (chrome9_driver.attempt_begin(NULL)) return NULL;
    const struct accel_ops *ops = chrome9_driver.start(&owner_fb, NULL);
    port = chrome9_owner_port();
    return ops;
}
static void attach_service(void)
{
    const struct render3d_backend *b = chrome9_driver.render3d->backend();
    CHECK(b && b->drm == &linuxdrm_ciuki_driver);
    CHECK(b->qualified(NULL, owner_fb.generation));
    CHECK(!b->qualified(NULL, owner_fb.generation + 1));
    CHECK_EQ(b->attach(&service, &service_host, owner_fb.generation), 0);
    CHECK_EQ(b->attach(&service, &service_host, owner_fb.generation), -EBUSY);   /* one service per device */
    struct chrome9_owner_stats os;
    chrome9_owner_get_stats(&os);
    CHECK(os.registered && os.attaches >= 1);
    CHECK_EQ(b->reserve(service.device), 0);
}
/* A CiukiOS client's QUERY through the real adapter (adapter.c ld_open):
 * the registered owner's layout answers (fx-chromeh6 part 4: the Chrome9
 * Gallium client's lease, family 24), -ENODEV once it is not registered. */
static int adapter_query_args(uint32_t width, uint32_t height, uint32_t format, uint32_t levels,
                              struct ciuki_drm_info *info)
{
    struct ciuki_w32_render3d_args a = { .kind = CIUKI_DRM_QUERY, .width = width, .height = height, .format = format,
                                         .levels = levels };
    void *client = NULL;
    memset(info, 0, sizeof(*info));
    int e = linuxdrm_ciuki_driver.open(&service, &a, info, &client);
    CHECK(!client);
    return e;
}
static int adapter_query(void)
{
    struct ciuki_drm_info info;
    int e = adapter_query_args(640, 480, 32, 0, &info);
    CHECK(e || (info.driver == 24u && info.chipset == 0x7122u && info.width == 640 && info.height == 480 &&
                info.color_bits == 32 && !info.depth_bits && info.generation == owner_fb.generation));
    return e;
}
static struct linuxdrm_file *service_client(uint32_t pid)
{
    struct linuxdrm_file *f = open_client(pid);
    CHECK(service_client_count < 4);
    service_clients[service_client_count++] = f;
    return f;
}
static void draw_load(struct linuxdrm_file *f, unsigned n)
{
    uint32_t h = bo_create(f, SURF_BYTES);
    for (unsigned i = 1; i <= n; i++) CHECK_EQ(draw_triangle(f, h, 0xff000000u | i), 0);
    CHECK_EQ(fence_wait(f, fence_last(f)), 0);
    bo_close(f, h);
}
static void check_claims_live(void)
{
    CHECK_EQ(owned_claims(RS_ACTIVE), 5);
    CHECK(claim_of("chrome9-bar0") >= 0 && res[claim_of("chrome9-bar0")].start == BAR0_BUS &&
          res[claim_of("chrome9-bar0")].end == BAR0_BUS + C9M_REG_BYTES);
    CHECK(res[claim_of("chrome9-bar1")].start == BAR1_BUS);
    int local = claim_of("chrome9-local");
    CHECK(local >= 0 && res[local].start == BAR2_BUS + CHROME9_OWNER_LOCAL_FIRST &&
          res[local].end == BAR2_BUS + VRAM_BYTES);
    CHECK(res[claim_of("chrome9-vga")].start == CIUKI_VGA_COLOR_FIRST && res[claim_of("chrome9-vga")].type == RES_PORT);
    CHECK(res[claim_of("chrome9-vga-mono")].start == CIUKI_VGA_MONO_FIRST);
    CHECK(replaced_phys[0] == BAR0_BUS && replaced_phys[1] == BAR1_BUS);
}
static void stop_ok(const struct accel_ops *ops)
{
    /* the desktop's last frame, in the lent front */
    struct kms_fb b = lent_fb();
    CHECK(lent_live);
    kms_fill(&b, 0, 0, owner_fb.width, owner_fb.height, 11);
    CHECK_EQ(ops->stop(ops->ctx), 0);
    struct chrome9_owner_stats os;
    chrome9_owner_get_stats(&os);
    CHECK(!os.registered && !os.active && !strcmp(os.decision, "stopped"));
    CHECK(!lent_live && withdrawals == lends && !os.presenting && os.ddx_destroys == os.ddx_starts);
    /* the firmware mode scans the firmware frame buffer again, holding the
     * desktop's last frame (copied back before the view was withdrawn) */
    display_settle();
    check_display_restored(false);
    for (unsigned y = 0; y < owner_fb.height; y += 41)
        for (unsigned x = 0; x < owner_fb.width; x += 31) {
            uint32_t rgb = 0;
            CHECK(c9m_scanout(&M, x, y, &rgb));
            /* through the firmware mode's palette (the boot LUT) */
            uint32_t v = pattern(x, y, 11);
            uint32_t want = (uint32_t)M.disp.lut_boot[0][v >> 16 & 255][0] << 16 |
                            (uint32_t)M.disp.lut_boot[0][v >> 8 & 255][1] << 8 | M.disp.lut_boot[0][v & 255][2];
            CHECK_EQ(rgb, want);
        }
    CHECK_EQ(adapter_query(), -ENODEV);         /* unregistered from the adapter */
    CHECK(!chrome9_owner_port());
    port = NULL;
    CHECK_EQ(owned_claims(RS_ACTIVE), 0);
    CHECK_EQ(owned_claims(RS_QUARANTINED), 0);
    CHECK_EQ(quiesce_refusals, 0);              /* every claim quiesced with the owner's idle proof */
    no_leaks();
    check_restored();
    CHECK_EQ(ioremap_live, 0);
}
static void owner_stats(struct chrome9_owner_stats *s) { chrome9_owner_get_stats(s); }

/* ---- scenarios ------------------------------------------------------------------- */
/* Bring-up, render3d registration, client work through the owner's
 * accessors, then the stop order and the firmware hand-back state. With
 * upstream's defaults (fe33_fence off: "Not silicon-tested", fe33-persistent-
 * ring-production.md) each job completes on its DST_POS cookie, polled, and
 * the module requests no interrupt; fe33 sets the 0400 parameter before the
 * bind, as a kernel command line would, and the jobs retire on the FE33
 * record's CR interrupt on the owner's line. */
/* The desktop's cursor through the owner (accel_ops cursor_set/move/show,
 * chrome9_owner.c): the DDX's core-cursor path, drmmode's ARGB load into the
 * module's IGA1 icon (cursor_sf=1), whose images the module mapped on
 * demand in its local pool; the icon fetched from SL as the model decodes
 * it (chrome9_vx900_model.h c9m_cursor_texel). Returns the texels checked. */
static unsigned owner_cursor(const struct accel_ops *ops)
{
    struct accel_cursor cur = { .exact_rgb = true, .foreground_rgb = 0x00ff8040u, .background_rgb = 0x00102030u };
    for (unsigned y = 0; y < 32; y++) {
        cur.mask[y] = y < 24 ? 0xffff0000u >> (y & 3) : 0;
        cur.image[y] = y < 24 ? 0xf0f0f000u >> (y & 3) : 0;
    }
    CHECK_EQ(ops->cursor_set(ops->ctx, &cur), 0);
    CHECK_EQ(ops->cursor_move(ops->ctx, 300, 200), 0);
    CHECK_EQ(ops->cursor_show(ops->ctx, true), 0);
    CHECK_EQ(M.disp.cursor[C9M_CUR_CONTROL], 0x36000005u);
    CHECK(!(M.disp.cursor[C9M_CUR_BASE] & (1u << 29)));               /* a plain SL offset, not SF */
    CHECK(M.disp.cursor[C9M_CUR_BASE] >= CHROME9_OWNER_LOCAL_FIRST);   /* in the local pool */
    unsigned texels = 0;
    for (unsigned y = 0; y < 32; y++)
        for (unsigned x = 0; x < 32; x++) {
            uint32_t argb = 0;
            CHECK(c9m_cursor_texel(&M, 300 + x, 200 + y, &argb));
            bool in = cur.mask[y] & (0x80000000u >> x), on = cur.image[y] & (0x80000000u >> x);
            uint32_t want = in ? 0xff000000u | (on ? cur.foreground_rgb : cur.background_rgb) : 0;
            if (argb != want) { fprintf(stderr, "texel %u,%u %08x want %08x\n", x, y, argb, want); CHECK(0); }
            texels++;
        }
    CHECK_EQ(ops->cursor_move(ops->ctx, 500, 400), 0);
    uint32_t argb = 0;
    CHECK(c9m_cursor_texel(&M, 500, 400, &argb));
    CHECK_EQ(argb, 0xff000000u | cur.foreground_rgb);                  /* mask and image bit 31 of row 0 */
    CHECK_EQ(ops->cursor_off(ops->ctx), 0);
    CHECK_EQ(M.disp.cursor[C9M_CUR_CONTROL] & 5u, 0);
    return texels;
}

static void owner_bind(bool fe33)
{
    setup();
    if (fe33) param("fe33_fence", "1");
    const struct accel_ops *ops = owner_start();
    /* capability bit 1: the hardware cursor (cursor_sf=1, the DDX's plane) */
    CHECK(ops && ops->stop && ops->sync && ops->capabilities(ops->ctx) == 2u && ops->cpu_ready(ops->ctx));
    CHECK(marker_live && marker_writes == 1);
    check_presenting();
    unsigned cursor_texels = owner_cursor(ops);
    check_claims_live();
    struct chrome9_owner_stats os;
    owner_stats(&os);
    CHECK(os.active && os.engine_ready && !os.lost && os.irq == IRQ_LINE && !os.mmio_refused);
    CHECK(os.cursor_sf && !os.cursor_rebinds);
    struct chrome9_port_stats ps;
    stats(&ps);
    CHECK(ps.probed && ps.engine_ready && !ps.quarantined);
    check_engine_live(1024);
    struct linuxdrm_stats l;
    lstats(&l);
    CHECK(fe33 ? l.irq_mode == LINUXDRM_IRQ_INTERRUPT : l.irq_mode != LINUXDRM_IRQ_INTERRUPT);
    CHECK(log_find(fe33 ? "fe33=on" : "fe33=off"));
    /* BAR2 through the platform's ioremap within the kernel's 64 MiB vmap
     * region: the module's low 16 MiB, its tail pages and, of the ~112 MiB
     * local pool, only the pages it touches (patches 0006-0008: the probe
     * page, the two 16 KiB cursor images). */
    CHECK(ioremaps >= 4 && !ioremap_refused && ioremap_live <= ioremap_budget);
    CHECK(!log_find("no local frame buffer pool") && log_find("IGA1 hardware cursor enabled at SL"));
    attach_service();
    CHECK_EQ(hook_installs, 1);
    CHECK_EQ(adapter_query(), 0);               /* part 4: the Chrome9 Gallium client's layout (family 24) */
    struct linuxdrm_file *f = service_client(100);
    CHECK_EQ(get_param(f, DRM_CHROME9_PARAM_DEVICE_ID), 0x7122);
    unsigned fe33_before = M.fe33, cookies_before = M.cookies;
    draw_load(f, 4);
    CHECK_EQ(M.fe33, fe33_before + (fe33 ? 4u : 0u));
    CHECK_EQ(M.fe33_irq, fe33 ? 4u : 0u);
    CHECK(M.cookies >= cookies_before + 4);
    CHECK(!fe33 || irq_deliveries >= 4);
    CHECK_EQ(ops->sync(ops->ctx), 0);
    owner_stats(&os);
    CHECK(os.mmio_reads && os.mmio_writes && os.cfg_reads && os.port_reads && os.port_writes && os.clflushes);
    CHECK(!os.mmio_refused && !os.port_refused && !os.cfg_refused && !os.lease_failures);
    CHECK(max_offset[1] <= CHROME9_OWNER_REG_WINDOW && !M.bar0_engine_writes);
    printf("%s: owner accessors mmio %u/%u (highest BAR0 %#x, BAR1 %#x of the %#x window), cfg %u/%u, VGA %u/%u, "
           "CLFLUSH %u, BAR2 ioremaps %u (peak %llu KiB, %u refused), hardware cursor %u texels\n",
           fe33 ? "fe33" : "bind", os.mmio_reads, os.mmio_writes,
           max_offset[0], max_offset[1], CHROME9_OWNER_REG_WINDOW, os.cfg_reads, os.cfg_writes, os.port_reads,
           os.port_writes, os.clflushes, ioremaps, (unsigned long long)(ioremap_peak >> 10), ioremap_refused,
           cursor_texels);
    stop_ok(ops);
    CHECK_EQ(service_closes, 1);
    CHECK_EQ(revokes, 2);
    CHECK_EQ(chrome9_driver.attempt_end(NULL), 0);
    CHECK(!marker_live && marker_clears == 1);
    chrome9_owner_module_release();
    CHECK_EQ(window_releases, 2);
    printf("%s: 1106:7122 owned (BAR0/BAR1/BAR2-local/VGA claims, 64 KiB register windows), module bound with "
           "enable=1 engine=1 kms=1 fixed_iga1=1 cursor_sf=1 on the layer's platform (pdev->irq %u, the GART's pages); the "
           "modesetting DDX set 1024x768@60 on IGA1/DVI with its dumb front holding the firmware picture, lent to "
           "fbdev (hardware cursor: cursor_sf=1, its images in the local pool mapped on demand); render3d registered on the "
           "bound device, adapter QUERY planned the Chrome9 Gallium client's layout (family 24), 4 client draws %s; stop: front copied "
           "back and withdrawn, DDX closed, service closed, module unbound, firmware mode and picture restored, "
           "GART/SR/bus master restored, windows revoked, claims released, marker cleared PASS\n",
           fe33 ? "fe33" : "bind", IRQ_LINE, fe33 ? "retired on 4 FE33 CR interrupts" : "completed on their cookies "
           "(upstream default fe33_fence=0, no interrupt requested)");
}

/* An unbounded platform: the module still maps the local pool on demand
 * (patches 0006-0008), so its peak stays the pages it touches; a local
 * object (GEM_CREATE_LOCAL) is cleared through 1 MiB windows, each unmapped
 * again. */
static void owner_pool(void)
{
    setup();
    ioremap_budget = 0;
    const struct accel_ops *ops = owner_start();
    CHECK(ops && ops->capabilities(ops->ctx) == 2u);
    CHECK(!ioremap_refused && !log_find("no local frame buffer pool"));
    const uint64_t pool = (uint64_t)VRAM_BYTES - CHROME9_OWNER_LOCAL_FIRST - CHROME9_OWNER_TAIL_RESERVED;
    uint64_t peak = ioremap_peak, live = ioremap_live;
    CHECK(peak < pool / 4);
    attach_service();
    struct linuxdrm_file *f = service_client(100);
    /* 3 MiB + one page in the pool, its bytes dirtied first: the module
     * hands it over zeroed */
    const uint64_t bytes = (3u << 20) + 4096u;
    memset(M.vram + CHROME9_OWNER_LOCAL_FIRST, 0x5a, (size_t)(pool / 2));
    unsigned maps = ioremaps;
    struct drm_chrome9_gem_create c = { .size = bytes, .flags = DRM_CHROME9_GEM_CREATE_LOCAL };
    CHECK_EQ(ioc(f, DRM_IOCTL_CHROME9_GEM_CREATE, &c), 0);
    CHECK(c.handle);
    CHECK_EQ(ioremaps, maps + 4);                 /* three 1 MiB windows and the last page */
    CHECK_EQ(ioremap_live, live);                 /* each unmapped again */
    CHECK(ioremap_peak - peak <= (1u << 20));
    /* the object: the first page of the dirtied half the clear reached */
    uint64_t at = 0;
    for (uint64_t o = CHROME9_OWNER_LOCAL_FIRST; o < CHROME9_OWNER_LOCAL_FIRST + pool / 2 && !at; o += 4096)
        if (!M.vram[o]) at = o;
    CHECK(at && at + bytes <= CHROME9_OWNER_LOCAL_FIRST + pool / 2);
    uint64_t dirty = 0;
    for (uint64_t i = 0; i < bytes; i++) dirty += M.vram[at + i] != 0;
    CHECK_EQ(dirty, 0);                           /* every byte of it zeroed */
    bo_close(f, c.handle);
    draw_load(f, 2);
    stop_ok(ops);
    CHECK_EQ(ioremap_live, 0);
    printf("pool: unbounded platform ioremap, the local pool still mapped on demand (peak %llu KiB of a %llu MiB "
           "pool); a 3 MiB local object cleared through 4 windows, each unmapped; same stop PASS\n",
           (unsigned long long)(ioremap_peak >> 10), (unsigned long long)(pool >> 20));
}

/* A platform that maps none of the pool's pages: the module keeps
 * upstream's no-pool path (chrome9_engine.c "no local frame buffer pool"),
 * so cursor_sf=1 fails its probe ("cannot initialize opt-in IGA1 cursor");
 * the owner binds again with upstream's default cursor_sf=0: the software
 * cursor, the rest as in bind. */
static void owner_nopool(void)
{
    setup();
    ioremap_refuse_first = CHROME9_OWNER_LOCAL_FIRST;
    ioremap_refuse_end = VRAM_BYTES - CHROME9_OWNER_TAIL_RESERVED;   /* the GART table and query pages still map */
    const struct accel_ops *ops = owner_start();
    CHECK(ops && !ops->capabilities(ops->ctx));
    check_presenting();
    CHECK(log_find("no local frame buffer pool") && log_find("cannot initialize opt-in IGA1 cursor"));
    struct chrome9_owner_stats os;
    owner_stats(&os);
    CHECK(os.active && os.engine_ready && !os.lost && os.cursor_rebinds == 1 && !os.cursor_sf && os.creates == 1);
    /* fx-chromeh6 part 6: the rebind followed the module's own report of
     * the cursor's refusal (kernel patch 0007): chrome9_cursor_init's
     * -EOPNOTSUPP without a pool, which was also the first create's answer */
    CHECK(os.cursor_refusal == -EOPNOTSUPP && os.first_create_error == -EOPNOTSUPP && !os.create_error);
    CHECK(ioremap_refused >= 2);
    struct accel_cursor cur = { .exact_rgb = true, .foreground_rgb = 0xffffff };
    CHECK_EQ(ops->cursor_set(ops->ctx, &cur), -EOPNOTSUPP);
    CHECK_EQ(M.disp.cursor[C9M_CUR_CONTROL] & 5u, 0);
    attach_service();
    struct linuxdrm_file *f = service_client(100);
    struct drm_chrome9_gem_create c = { .size = 4096, .flags = DRM_CHROME9_GEM_CREATE_LOCAL };
    CHECK_EQ(ioc(f, DRM_IOCTL_CHROME9_GEM_CREATE, &c), -EOPNOTSUPP);   /* no pool: no local object */
    draw_load(f, 2);
    stop_ok(ops);
    CHECK_EQ(ioremap_live, 0);
    printf("nopool: the platform maps no pool page; the module took upstream's no-pool path, the cursor_sf=1 probe "
           "failed and the owner bound again with cursor_sf=0 (software cursor, local objects refused); draws and "
           "stop as in bind PASS\n");
}

/* fx-chromeh6 part 6 (review r1 finding 6): a probe error that is not the
 * cursor's. The platform maps no page of the GART table and the query/PPC
 * pages at the top of BAR2, so the engine does not come up and upstream's
 * direct-SF probe stops before the cursor ("direct IGA1 requires a ready SF
 * engine", chrome9_kms.c chrome9_kms_init). The owner keeps that answer:
 * one probe, no cursor_sf=0 rebind, no cursor refusal recorded, the claims
 * released and the owner off for the boot. */
static const char *refusal(void);
static void owner_probeerr(void)
{
    setup();
    ioremap_refuse_first = VRAM_BYTES - CHROME9_OWNER_TAIL_RESERVED;
    ioremap_refuse_end = VRAM_BYTES;
    CHECK(!owner_start());
    struct chrome9_owner_stats os;
    owner_stats(&os);
    if (verbose) fprintf(stderr, "probeerr: first %d final %d cursor %d decision %s\n", os.first_create_error,
                         os.create_error, os.cursor_refusal, os.decision);
    CHECK(!strcmp(os.decision, "create_refused") && os.blocked && !os.active && !os.lost);
    CHECK(os.first_create_error && os.first_create_error != -EIO && os.create_error == os.first_create_error);
    CHECK(!os.cursor_refusal && !os.cursor_rebinds && os.cursor_sf);
    CHECK(os.create_failures == 1 && !os.creates);
    CHECK(!log_find("cannot initialize opt-in IGA1 cursor"));
    CHECK(ioremap_refused >= 1);
    CHECK(!chrome9_owner_port());
    port = NULL;
    CHECK_EQ(owned_claims(RS_ACTIVE) + owned_claims(RS_QUARANTINED), 0);
    no_leaks();
    CHECK_EQ(ioremap_live, 0);
    CHECK(!strcmp(refusal(), "session_quarantined"));
    printf("probeerr: the GART pages unmapped -> the probe's own error %d (not the cursor's): one probe, no "
           "cursor_sf=0 rebind, no cursor refusal, claims released, the owner off for the boot PASS\n",
           os.first_create_error);
}

/* The X server's log (fx-chromeh6 part 4 item 3): the bound DDX's log
 * service writes each line to klog, at most Linux's printk ratelimit burst
 * (10) per 5 s interval of the DDX's clock, and the suppressed count when
 * the next interval opens. The lines as the server hands them (xddx
 * xserver.c emit: "%s" and a finished "(EE) "/"(WW) " line). */
bool chrome9_owner_test_ddx_log(const char *line);
static unsigned klog_count(const char *needle)
{
    unsigned n = 0;
    unsigned first = log_count > LOG_LINES ? log_count - LOG_LINES : 0;
    for (unsigned i = first; i < log_count; i++) n += strstr(logbuf[i % LOG_LINES], needle) != NULL;
    return n;
}
static void owner_ddxlog(void)
{
    setup();
    const struct accel_ops *ops = owner_start();
    CHECK(ops);
    check_presenting();
    struct chrome9_owner_stats os;
    owner_stats(&os);
    CHECK_EQ(os.ddx_log_lines, 0);              /* a clean start: the server logged no error or warning */
    char text[64];
    for (unsigned i = 0; i < 12; i++) {
        snprintf(text, sizeof(text), "(EE) failed to set mode: Permission denied %u", i);
        CHECK(chrome9_owner_test_ddx_log(text));
    }
    CHECK(log_find("[display] chrome9 ddx (EE) failed to set mode: Permission denied 0"));
    CHECK(log_find("[display] chrome9 ddx (EE) failed to set mode: Permission denied 9"));
    CHECK(!log_find("Permission denied 10") && !log_find("Permission denied 11"));
    owner_stats(&os);
    CHECK(os.ddx_log_lines == 10 && os.ddx_log_suppressed == 2);
    t_delay(NULL, 5000000u);                    /* the next interval */
    CHECK(chrome9_owner_test_ddx_log("(WW) Unable to correctly retrieve adapter BIOS."));
    CHECK_EQ(klog_count("[display] chrome9 ddx: 2 server messages suppressed"), 1);
    CHECK(log_find("[display] chrome9 ddx (WW) Unable to correctly retrieve adapter BIOS."));
    owner_stats(&os);
    CHECK(os.ddx_log_lines == 11 && os.ddx_log_suppressed == 2);
    /* a line longer than the klog record is cut, never overrun */
    char longline[400];
    memset(longline, 'x', sizeof(longline) - 1);
    longline[sizeof(longline) - 1] = 0;
    CHECK(chrome9_owner_test_ddx_log(longline));
    const char *cut = log_find("[display] chrome9 ddx xxx");
    CHECK(cut && strlen(cut) == strlen("[display] chrome9 ddx ") + 159);   /* ddx_log's 160-byte line */
    stop_ok(ops);
    CHECK(!chrome9_owner_test_ddx_log("(EE) after the stop"));
    printf("ddxlog: the bound DDX's server log to klog ([display] chrome9 ddx (EE)/(WW) lines as the server "
           "formats them), at most 10 per 5 s (Linux's printk ratelimit defaults), 2 suppressed and counted when "
           "the next interval opened; a 399-byte line cut to the record; same stop PASS\n");
}

/* DOS full screen / mode change: stop with a client open (the service
 * closes it), the firmware owns the device, the next start binds again. */
static void owner_dos(void)
{
    setup();
    const struct accel_ops *ops = owner_start();
    CHECK(ops);
    attach_service();
    struct linuxdrm_file *f = service_client(100);
    draw_load(f, 2);
    struct linuxdrm_file *g = service_client(101);
    (void)g;
    render3d_busy = true;               /* a client transaction in flight: the stop is refused, nothing changed */
    CHECK_EQ(ops->stop(ops->ctx), -EBUSY);
    CHECK(chrome9_owner_port() && owned_claims(RS_ACTIVE) == 5 && adapter_query() == 0);   /* still bound: the layout answers */
    render3d_busy = false;
    stop_ok(ops);                       /* both clients closed by the service before the unbind */
    CHECK_EQ(chrome9_driver.attempt_end(NULL), 0);
    /* the firmware (DOS) owns the device; the restored state is the boot's */
    CHECK(M.reader == C9M_STOPPED && !(M.cfg[0][0x04] & 0x04));
    unsigned creates_before;
    struct chrome9_owner_stats os;
    owner_stats(&os);
    creates_before = os.creates;
    ops = owner_start();                /* the desktop returns: a fresh activation */
    CHECK(ops);
    owner_stats(&os);
    CHECK_EQ(os.creates, creates_before + 1);
    check_engine_live(1024);
    attach_service();
    f = service_client(102);
    draw_load(f, 1);
    stop_ok(ops);
    CHECK_EQ(reserves, 2);              /* windows reserved once per load, reused */
    printf("dos: stop refused while a client transaction runs (state unchanged); stop with two clients closes them, "
           "unbinds and releases everything for the firmware; the next start binds again (engine re-primed) PASS\n");
}

/* A claim revoked under the module (registry generation): no register
 * access reaches the device; the stop retains the module and quarantines
 * the claims; the owner stays off for the boot. */
static void owner_lease(void)
{
    setup();
    const struct accel_ops *ops = owner_start();
    CHECK(ops);
    attach_service();
    struct linuxdrm_file *f = service_client(100);
    uint32_t h = bo_create(f, SURF_BYTES);
    CHECK_EQ(draw_triangle(f, h, 1), 0);
    res[claim_of("chrome9-bar1")].generation += 1000;   /* revoked by the registry */
    M.revoked = true;
    unsigned writes = M.mmio_writes;
    CHECK(draw_triangle(f, h, 2) < 0);
    CHECK_EQ(M.mmio_writes, writes);
    CHECK_EQ(M.writes_after_revoke, 0);
    struct chrome9_port_stats ps;
    stats(&ps);
    CHECK(ps.lease_lost >= 1 && ps.quarantined);
    CHECK_EQ(ops->sync(ops->ctx), -EIO);
    CHECK(!ops->cpu_ready(ops->ctx));
    bo_close(f, h);
    CHECK_EQ(ops->stop(ops->ctx), -EIO);
    struct chrome9_owner_stats os;
    owner_stats(&os);
    CHECK(os.lost && os.retained == 1 && !os.active);
    CHECK(owned_claims(RS_QUARANTINED) >= 4);
    CHECK(service.quarantined);
    CHECK(!chrome9_driver.eligible(&owner_fb));
    CHECK_EQ(chrome9_driver.unbind_ready(), -EBUSY);
    chrome9_owner_module_release();
    CHECK_EQ(window_releases, 0);       /* a retained device keeps its windows */
    CHECK_EQ(M.writes_after_revoke, 0);
    printf("lease: BAR1 claim revoked -> next access refused before the device, layer quarantine, sync -EIO, stop "
           "retains the module, claims quarantined, owner off for the boot, windows kept PASS\n");
    reclaim_all();
}

/* A mode set by someone else (fbdev generation) ends the lease too. */
static void owner_fbgen(void)
{
    setup();
    const struct accel_ops *ops = owner_start();
    CHECK(ops);
    struct linuxdrm_file *f = open_client(100);
    uint32_t h = bo_create(f, SURF_BYTES);
    CHECK_EQ(draw_triangle(f, h, 1), 0);
    res[owner_fb.handle].generation += 7;
    M.revoked = true;
    unsigned writes = M.mmio_writes;
    CHECK(draw_triangle(f, h, 2) < 0);
    CHECK_EQ(M.mmio_writes, writes);
    struct chrome9_port_stats ps;
    stats(&ps);
    CHECK(ps.quarantined);
    bo_close(f, h);
    CHECK_EQ(linuxdrm_close(f), 0);
    CHECK_EQ(ops->stop(ops->ctx), -EIO);
    /* the quarantined device refuses CloseScreen's release of the DDX's
     * front view: the picture went back to the firmware frame buffer and
     * fbdev's view was withdrawn, the DDX and the module stay retained */
    struct chrome9_owner_stats os;
    owner_stats(&os);
    CHECK(os.lost && os.retained == 1 && !os.ddx_destroys && !strcmp(os.reason, "ddx_retained"));
    CHECK(!lent_live && withdrawals == 1);
    CHECK(owned_claims(RS_QUARANTINED) >= 4);
    CHECK_EQ(chrome9_driver.unbind_ready(), -EBUSY);
    printf("fbgen: a stale scanout generation revokes the lease before any further register access; the stop "
           "withdraws fbdev's view, the DDX that cannot close retains the module, claims quarantined PASS\n");
    reclaim_all();
}

/* No CLFLUSH (Pentium III class): drm_clflush's WBINVD path keeps the
 * engine's view of the non-snooped GART pages current. */
static void owner_wbinvd(void)
{
    setup();
    cpu_has_clflush = false;
    const struct accel_ops *ops = owner_start();
    CHECK(ops);
    struct linuxdrm_file *f = open_client(100);
    draw_load(f, 3);
    CHECK_EQ(linuxdrm_close(f), 0);
    struct chrome9_owner_stats os;
    owner_stats(&os);
    CHECK(os.wbinvds >= 1 && !os.clflushes && owner_wbinvds == os.wbinvds);
    CHECK_EQ(M.shadow_stale_reads, 0);
    CHECK_EQ(M.shadow_first_touch, 0);
    stop_ok(ops);
    printf("wbinvd: CPUID without CLFLUSH -> %u WBINVD write-backs, no stale engine read PASS\n", os.wbinvds);
}

/* No interrupt pin: request_irq runs polled through the layer. */
static void owner_polled(void)
{
    setup();
    param("fe33_fence", "1");
    pci[0].irq_pin = 0;
    const struct accel_ops *ops = owner_start();
    CHECK(ops);
    struct chrome9_owner_stats os;
    owner_stats(&os);
    CHECK_EQ(os.irq, 0);
    struct linuxdrm_file *f = open_client(100);
    draw_load(f, 2);
    CHECK_EQ(linuxdrm_close(f), 0);
    struct linuxdrm_stats l;
    lstats(&l);
    CHECK(l.irq_mode != LINUXDRM_IRQ_INTERRUPT);
    CHECK_EQ(M.fe33, 2);
    stop_ok(ops);
    printf("polled: fe33_fence=1 without an INTx pin -> pdev->irq 0, both FE33 fences retired without an "
           "interrupt PASS\n");
}

/* A hung job: upstream wedges the engine and holds itself; the stop keeps
 * the module and its pages, the claims quarantined. */
static void owner_hang(void)
{
    setup();
    const struct accel_ops *ops = owner_start();
    CHECK(ops);
    struct linuxdrm_file *f = open_client(100);
    uint32_t h = bo_create(f, SURF_BYTES);
    CHECK_EQ(draw_triangle(f, h, 1), 0);
    M.hang = true;                      /* the reader stops executing */
    CHECK_EQ(draw_triangle(f, h, 2), -ETIMEDOUT);
    struct chrome9_port_stats ps;
    stats(&ps);
    CHECK(ps.engine_wedged || ps.quarantined);
    bo_close(f, h);
    CHECK_EQ(linuxdrm_close(f), 0);
    CHECK_EQ(ops->stop(ops->ctx), -EIO);
    struct chrome9_owner_stats os;
    owner_stats(&os);
    CHECK(os.lost && os.retained == 1 && os.ddx_destroys == 1 && !lent_live);   /* the DDX closed first */
    CHECK(owned_claims(RS_QUARANTINED) == 5);
    printf("hang: wedged engine -> stop retains the module (-EIO), all 5 claims quarantined, owner lost PASS\n");
    reclaim_all();
}

/* Refusals before any claim or register access. */
static const char *refusal(void)
{
    struct chrome9_owner_stats os;
    CHECK(!chrome9_driver.eligible(&owner_fb));
    chrome9_owner_get_stats(&os);
    return os.decision;
}
static void owner_refusals(void)
{
    setup();
    unsigned writes = M.mmio_writes, reads = M.mmio_reads;
    struct pci_func saved = pci[0];
    pci[0].bus = 1;
    CHECK(!chrome9_driver.probe(&pci[0]));
    CHECK(!strcmp(refusal(), "ownership_unproved"));
    pci[0] = saved;
    pci[0].command = 5;                 /* memory decode off */
    CHECK(!chrome9_driver.probe(&pci[0]));
    pci[0] = saved;
    gpu_bar_bytes[1] = 1u << 20;
    CHECK(!strcmp(refusal(), "bar_size_unsupported"));
    gpu_bar_bytes[1] = C9M_REG_BYTES;
    gpu_bar_bytes[2] = 32u << 20;       /* no room for the local pool above the scanout */
    CHECK(!strcmp(refusal(), "bar_size_unsupported"));
    gpu_bar_bytes[2] = VRAM_BYTES;
    pci[0].bar[1] = BAR0_BUS;           /* BAR1 decoded over BAR0 */
    CHECK(!strcmp(refusal(), "bar_overlap"));
    pci[0] = saved;
    g_boot.e820_count = 1;              /* BAR2 inside firmware-reported RAM */
    g_boot.e820[0] = (struct ciuki_e820){ .base = BAR2_BUS, .length = 1u << 20, .type = CBI_E820_RAM };
    CHECK(!strcmp(refusal(), "bar_invalid"));
    g_boot.e820_count = 0;
    owner_fb.phys = BAR2_BUS + CHROME9_OWNER_LOCAL_FIRST;
    CHECK(!strcmp(refusal(), "scanout_outside_aperture"));
    owner_fb.phys = BAR2_BUS;
    owner_fb.bpp = 8;
    CHECK(!strcmp(refusal(), "mode_unsupported"));
    owner_fb.bpp = 32;
    pci[3].device = 0x3409;             /* no VX900 DRAM controller at D0F3 */
    CHECK(!strcmp(refusal(), "dram_controller_absent"));
    pci[3].device = 0x3410;
    accel_off = true;
    CHECK(!strcmp(refusal(), "safe_mode"));
    accel_off = false;
    CHECK(chrome9_driver.eligible(&owner_fb));
    marker_from_previous_boot = true;   /* Automatic Skip Driver: the last attempt never ended */
    CHECK(chrome9_driver.attempt_begin(NULL) < 0);
    CHECK(!chrome9_driver.start(&owner_fb, NULL));
    struct chrome9_owner_stats os;
    chrome9_owner_get_stats(&os);
    CHECK(os.marker_retained && os.blocked);
    CHECK(!strcmp(refusal(), "session_quarantined"));   /* off for the boot */
    CHECK_EQ(owned_claims(RS_ACTIVE) + owned_claims(RS_CLAIMED) + owned_claims(RS_QUARANTINED), 0);
    CHECK_EQ(M.mmio_writes, writes);
    CHECK_EQ(M.mmio_reads, reads);
    CHECK(!chrome9_owner_port() && !reserves);
    printf("refusals: bus != 0 / memory decode off (probe), BAR1 size, BAR2 without a local pool, overlapping BARs, "
           "BAR2 in E820 RAM, scanout above 16 MiB of BAR2, 8 bpp, D0F3 not 1106:3410, accelerator off, previous "
           "attempt (owner off for the boot) -> each with its decision, no claim, no window, no register access PASS\n");
}

/* No EDID (a monitor without DDC, or none): upstream's fixed_iga1
 * connector is always connected (chrome9_kms.c chrome9_connector_detect:
 * DVP1 has no hot-plug sense) and offers drm_add_modes_noedid's modes with
 * 1024x768@60 preferred, so the DDX presents the firmware mode's size. */
static void owner_noedid(void)
{
    setup();
    M.disp.dvi_sink = false;
    const struct accel_ops *ops = owner_start();
    CHECK(ops);
    check_presenting();
    stop_ok(ops);
    printf("noedid: no DDC answer -> the always-connected fixed_iga1 connector's no-EDID modes, the DDX set "
           "1024x768@60 with the firmware picture in its front; the same stop PASS\n");
}

/* fbdev refuses to lend its scanout (a mode request raced the start): the
 * owner closes the DDX, unbinds the module in the stop order, releases the
 * claims; the firmware keeps its mode and picture, the owner stays off for
 * the boot (the VBE path presents). */
static void owner_refused(void)
{
    setup();
    lend_refused = true;
    CHECK(!owner_start());
    struct chrome9_owner_stats os;
    owner_stats(&os);
    CHECK(!strcmp(os.decision, "presentation_refused") && os.blocked && !os.active && !os.lost);
    CHECK(os.ddx_starts == 1 && os.ddx_failures == 1 && os.ddx_error == -EINVAL && !os.presenting);
    CHECK(os.ddx_destroys == 1 && os.creates == 1 && os.destroys == 1 && !os.retained);
    CHECK(!chrome9_owner_port());
    port = NULL;
    CHECK(!lent_live && !lends);
    CHECK_EQ(owned_claims(RS_ACTIVE) + owned_claims(RS_QUARANTINED), 0);
    no_leaks();
    check_restored();
    display_settle();
    check_display_restored(false);
    for (unsigned y = 0; y < owner_fb.height; y += 53)
        for (unsigned x = 0; x < owner_fb.width; x += 47) {
            uint32_t rgb = 0, v = pattern(x, y, 1);
            CHECK(c9m_scanout(&M, x, y, &rgb));
            CHECK_EQ(rgb, (uint32_t)M.disp.lut_boot[0][v >> 16 & 255][0] << 16 |
                          (uint32_t)M.disp.lut_boot[0][v >> 8 & 255][1] << 8 | M.disp.lut_boot[0][v & 255][2]);
        }
    CHECK(!strcmp(refusal(), "session_quarantined"));
    printf("refused: fbdev refuses the lend -> the DDX closed, the module unbound in the stop order, claims "
           "released, the firmware mode and picture as before, the owner off for the boot PASS\n");
}

/* UNICHROM.CKM: the Chrome9 provider record and its PCI id equal the
 * driver's own declaration (the loader's KM9 step 11 / 15.1 comparison,
 * kmod_family_fixture.h); the module's exit returns the owner's register
 * windows before the UniChrome family's exit, and keeps them while the
 * device is held. */
static const struct kfam_meta metas[] = { KFAM_META(unichrome_driver), KFAM_META(chrome9_driver) };
static void owner_module(void)
{
    kfam_load(&ckm_module, metas, 2, NULL, 0);
    kfam_declarations(&ckm_module, 1, &metas[1]);
    CHECK(ckm_module.providers[1].ops == &chrome9_driver && ckm_module.exit);
    CHECK(!strcmp(ckm_meta_provider_chrome9_driver.id, "chrome9") && ckm_meta_pci_chrome9_driver[0].device == 0x7122);
    setup();
    const struct accel_ops *ops = owner_start();
    CHECK(ops);
    chrome9_owner_module_release();             /* bound: nothing given back */
    CHECK_EQ(window_releases, 0);
    stop_ok(ops);
    CHECK_EQ(chrome9_driver.attempt_end(NULL), 0);
    ckm_module.exit();
    CHECK_EQ(unichrome_exits, 1);
    CHECK_EQ(windows_at_unichrome_exit, 2);     /* the owner's windows went back first */
    CHECK_EQ(window_releases, 2);
    printf("module: UNICHROM.CKM provider 1 (chrome9, BAR2, 1106:7122 class 3) equals chrome9_driver; exit gives "
           "the owner's two register windows back (none while bound), then the UniChrome family's exit PASS\n");
}

/* ---- fx-chromeh6 part 4: the Chrome9 Gallium client's lease and PRESENT ---------
 * The client's requests through the real DRM framework (drm.c dispatch) and
 * adapter (adapter.c: QUERY/OPEN with the owner's layout, CONTROL_REF to the
 * module's file, PRESENT to the owner's present_bo, PRESENT_WINDOW to its
 * present_window_bo), as render3d_transport.c's CONTROL_REF hands them over:
 * the argument already copied into the kernel (no user pointer is read). */
#define C9_PID 77u
static int no_user_read(void *ctx, void *dst, uint32_t a, uint32_t n)
{ (void)ctx; (void)dst; (void)a; (void)n; CHECK(!"user read"); return -EFAULT; }
static int no_user_write(void *ctx, uint32_t a, const void *src, uint32_t n)
{ (void)ctx; (void)a; (void)src; (void)n; CHECK(!"user write"); return -EFAULT; }
static struct ciuki_w32_render3d_args drm_args(uint32_t kind, uint32_t width, uint32_t height)
{
    return (struct ciuki_w32_render3d_args){ .action = CIUKI_R3D_DRM, .kind = kind, .token = 4,
        .generation = owner_fb.generation, .width = width, .height = height, .format = 32, .levels = 24,
        .bytes = kind == CIUKI_DRM_OPEN ? sizeof(struct ciuki_drm_info) : 0 };
}
static int c9_request(uint32_t request, void *record, uint32_t bytes)
{
    static const struct drm_user_copy user = { NULL, no_user_read, no_user_write };
    unsigned char k[256];
    CHECK(bytes <= sizeof(k));
    memcpy(k, record, bytes);
    struct drm_control_ref r = { .user = &user, .record_bytes = sizeof(struct ciuki_drm_ioctl_ref), .argument = k,
                                 .argument_bytes = bytes };
    /* The caller's argument address (render3d_transport.c: a 32-bit user
     * address): drm_ioctl's window over the copied argument, never read. */
    r.ioctl.argument_address = 0x00400000u; r.ioctl.argument_bytes = bytes;
    struct ciuki_w32_render3d_args a = drm_args(CIUKI_DRM_CONTROL_REF, 0, 0);
    a.resource = request; a.format = 0; a.bytes = sizeof(r.ioctl); a.context = service.next_handle;
    int e = drm_dispatch(&service, C9_PID, &a, &r, sizeof(r.ioctl), &owner_fb, true);
    uint32_t out = drm_control_out(&service, request, k, bytes);
    if (out) memcpy(record, k, out);
    return e;
}
static int c9_close(void)
{
    struct ciuki_w32_render3d_args a = drm_args(CIUKI_DRM_CLOSE, 0, 0);
    a.context = service.next_handle;
    return drm_dispatch(&service, C9_PID, &a, NULL, 0, &owner_fb, true);
}
static int c9_present_window(const struct fb_device *screen, const struct render3d_window *w)
{
    struct ciuki_w32_render3d_args a = drm_args(CIUKI_DRM_PRESENT_WINDOW, 0, 0);
    a.resource = CIUKI_DRM_FRONT; a.context = service.next_handle;
    return drm_present_window(&service, C9_PID, &a, screen, w);
}
/* A 64x48 XRGB8888 object pair in the module's guarded layout (one guard
 * page before and after the rows, chrome9_copy_rect_ioctl), the destination
 * written by the device: COPY_RECT of the zero source with FORCE_ALPHA_ONE
 * (chrome9_build_copy_rect: the 2D BitBLT, then the masked PATCOPY of alpha
 * 0xff) over [8, 48) x [6, 36). Returns the destination handle. */
enum { CW = 64, CH = 48, CPITCH = 256, CGUARD = 4096, CBYTES = CGUARD + CPITCH * CH + CGUARD,
       RX = 8, RY = 6, RW = 40, RH = 30 };
static uint32_t c9_device_frame(uint32_t *source)
{
    struct drm_chrome9_gem_create src = { .size = CBYTES }, dst = { .size = CBYTES };
    CHECK_EQ(c9_request(DRM_IOCTL_CHROME9_GEM_CREATE, &src, sizeof(src)), 0);
    CHECK_EQ(c9_request(DRM_IOCTL_CHROME9_GEM_CREATE, &dst, sizeof(dst)), 0);
    CHECK(src.handle && dst.handle && src.handle != dst.handle);
    struct drm_chrome9_copy_rect c = {
        .destination_handle = dst.handle, .source_handle = src.handle, .flags = DRM_CHROME9_COPY_RECT_FORCE_ALPHA_ONE,
        .destination_x = RX, .destination_y = RY, .source_x = RX, .source_y = RY, .width = RW, .height = RH,
        .destination_width = CW, .destination_height = CH, .destination_pitch = CPITCH,
        .source_width = CW, .source_height = CH, .source_pitch = CPITCH,
        .format = DRM_CHROME9_TEXTURE_FORMAT_BGRX8888 };
    CHECK_EQ(c9_request(DRM_IOCTL_CHROME9_COPY_RECT, &c, sizeof(c)), 0);
    *source = src.handle;
    return dst.handle;
}
/* The device's value of the frame's pixel (x, y): alpha one inside the copy. */
static uint32_t c9_frame_pixel(unsigned x, unsigned y)
{
    return x >= RX && x < RX + RW && y >= RY && y < RY + RH ? 0xff000000u : 0u;
}
static void owner_client(void)
{
    setup();
    const struct accel_ops *ops = owner_start();
    CHECK(ops);
    check_presenting();
    attach_service();
    CHECK(hooked && hooked->layout && hooked->present_bo && hooked->present_window_bo && !hooked->present_window_convert);
    /* QUERY: the owner's layout, through the real adapter */
    struct ciuki_drm_info info;
    for (uint32_t depth = 0; depth <= 24; depth += 8) {
        int e = adapter_query_args(CW, CH, 32, depth, &info);
        if (depth == 8) { CHECK_EQ(e, -EOPNOTSUPP); continue; }
        CHECK_EQ(e, 0);
        /* a depth request is granted the driver's Z16 (chrome9_owner.c layout) */
        CHECK(info.driver == 24u && info.chipset == 0x7122u && info.width == CW && info.height == CH &&
              info.color_bits == 32 && info.depth_bits == (depth ? 16u : 0u) &&
              info.generation == owner_fb.generation);
    }
    CHECK_EQ(adapter_query_args(CW, CH, 16, 16, &info), -EOPNOTSUPP);      /* the desktop is XRGB8888 */
    CHECK_EQ(adapter_query_args(CW, CH, 32, 32, &info), -EOPNOTSUPP);      /* no 32-bit depth */
    CHECK_EQ(adapter_query_args(owner_fb.width + 1, CH, 32, 24, &info), -EINVAL);
    CHECK_EQ(adapter_query_args(CW, 0, 32, 24, &info), -EINVAL);
    struct chrome9_owner_stats os;
    owner_stats(&os);
    CHECK(os.layouts_granted == 3 && os.layouts >= 7);

    /* (1) a full-screen lease: OPEN (the owner's layout), the device writes
     * an object, PRESENT copies its rows into the DDX's front at (0,0) */
    struct ciuki_w32_render3d_args a = drm_args(CIUKI_DRM_OPEN, CW, CH);
    CHECK_EQ(drm_dispatch_lease(&service, C9_PID, &a, &info, sizeof(info), &owner_fb), 0);
    CHECK(service.drm && info.driver == 24u && info.width == CW && info.depth_bits == 16);
    struct chrome9_port_stats ps0;
    stats(&ps0);
    unsigned invalidates = M.shadow_invalidates, flushes = os.clflushes;
    uint32_t source = 0, frame = c9_device_frame(&source);
    struct ciuki_drm_present p = { .handle = frame, .offset = CGUARD, .pitch = CPITCH, .width = CW, .height = CH,
                                   .cpp = 4 };
    CHECK_EQ(c9_request(CIUKI_DRM_IOCTL_PRESENT, &p, sizeof(p)), 0);
    struct kms_fb b = lent_fb();
    for (unsigned y = 0; y < owner_fb.height; y += (y < CH + 2 ? 1 : 23))
        for (unsigned x = 0; x < owner_fb.width; x += (x < CW + 2 ? 1 : 19))
            CHECK_EQ(*kms_px(&b, x, y), x < CW && y < CH ? c9_frame_pixel(x, y) : pattern(x, y, 1));
    owner_stats(&os);
    CHECK(os.presents == 1 && !os.present_failures && !os.lost);
    /* The driver's own CPU access rule ran first: the wait, then the
     * invalidate of the lines the device's alpha fill made stale (the
     * front shows memory's bytes, not the CPU's old zeros). */
    CHECK(M.shadow_invalidates > invalidates && os.clflushes > flushes);
    /* A record outside its object, a shape the lease does not cover and a
     * missing handle are refused before any pixel moves. */
    struct ciuki_drm_present bad = p;
    bad.offset = CBYTES - 4096;
    CHECK_EQ(c9_request(CIUKI_DRM_IOCTL_PRESENT, &bad, sizeof(bad)), -EINVAL);
    bad = p; bad.width = CW + 1;
    CHECK(c9_request(CIUKI_DRM_IOCTL_PRESENT, &bad, sizeof(bad)) < 0);
    bad = p; bad.handle = 999;
    CHECK(c9_request(CIUKI_DRM_IOCTL_PRESENT, &bad, sizeof(bad)) < 0);
    owner_stats(&os);
    unsigned failures = os.present_failures;
    CHECK(os.presents == 1 && !os.lost && !service.quarantined);
    /* The presenter refuses its 3D section (the desktop draws, a mode
     * change): the copy fails without touching the front or losing the
     * device, and the next PRESENT copies. */
    kms_fill(&b, 0, 0, CW, CH, 2);
    r3d_refuse = true;
    CHECK_EQ(c9_request(CIUKI_DRM_IOCTL_PRESENT, &p, sizeof(p)), -EBUSY);
    r3d_refuse = false;
    for (unsigned y = 0; y < CH; y++) for (unsigned x = 0; x < CW; x++) CHECK_EQ(*kms_px(&b, x, y), pattern(x, y, 2));
    CHECK_EQ(c9_request(CIUKI_DRM_IOCTL_PRESENT, &p, sizeof(p)), 0);
    for (unsigned y = 0; y < CH; y++) for (unsigned x = 0; x < CW; x++) CHECK_EQ(*kms_px(&b, x, y), c9_frame_pixel(x, y));
    owner_stats(&os);
    CHECK(os.presents == 2 && os.present_failures == failures + 1 && !os.lost && !service.quarantined);
    CHECK(r3d_enters == 2 && r3d_leaves == 2 && !r3d_inside);    /* the refused section never entered */
    failures = os.present_failures;
    CHECK_EQ(c9_close(), 0);
    CHECK(!service.drm);

    /* (2) a window drawable: its PRESENT is recorded (the adapter holds the
     * object), PRESENT_WINDOW copies the object's rectangles into the
     * window's visible boxes from that held object */
    kms_fill(&b, 0, 0, owner_fb.width, owner_fb.height, 3);
    a = drm_args(CIUKI_DRM_OPEN, CW, CH);
    CHECK_EQ(drm_dispatch(&service, C9_PID, &a, &info, sizeof(info), &owner_fb, true), 0);
    CHECK(service.drm && info.driver == 24u);
    frame = c9_device_frame(&source);
    p.handle = frame;
    unsigned presents = os.presents;
    CHECK_EQ(c9_request(CIUKI_DRM_IOCTL_PRESENT, &p, sizeof(p)), 0);
    owner_stats(&os);
    CHECK_EQ(os.presents, presents);                       /* recorded, not copied */
    for (unsigned y = 0; y < CH; y++) for (unsigned x = 0; x < CW; x++) CHECK_EQ(*kms_px(&b, x, y), pattern(x, y, 3));
    /* the record holds the object: closing the handle changes nothing */
    struct drm_gem_close gc = { .handle = frame };
    CHECK_EQ(c9_request(DRM_IOCTL_GEM_CLOSE, &gc, sizeof(gc)), 0);
    struct render3d_window w = { .x = 100, .y = 50, .count = 2, .flags = R3D_WINDOW_RELEASE,
                                 .box = { { 100, 50, 132, 98 }, { 132, 60, 164, 70 } } };
    struct chrome9_port_stats ps1;
    stats(&ps1);
    CHECK_EQ(c9_present_window(&owner_fb, &w), 0);
    for (unsigned y = 40; y < 110; y++)
        for (unsigned x = 90; x < 180; x++) {
            bool in0 = x >= 100 && x < 132 && y >= 50 && y < 98, in1 = x >= 132 && x < 164 && y >= 60 && y < 70;
            CHECK_EQ(*kms_px(&b, x, y), in0 || in1 ? c9_frame_pixel(x - 100, y - 50) : pattern(x, y, 3));
        }
    struct chrome9_port_stats ps2;
    stats(&ps2);
    owner_stats(&os);
    CHECK(os.window_presents == 1 && ps2.cpu_reads == ps1.cpu_reads + 1 && ps1.cpu_reads == ps0.cpu_reads);
    /* another screen than the owner's: refused before the device */
    struct fb_device other = owner_fb;
    other.width = 800; other.height = 600;
    CHECK_EQ(c9_present_window(&other, &w), -EACCES);
    /* no box: nothing in flight */
    struct render3d_window none = { .x = 100, .y = 50 };
    CHECK_EQ(c9_present_window(&owner_fb, &none), 0);
    owner_stats(&os);
    CHECK(os.window_presents == 1 && os.present_failures == failures && !os.lost && !service.quarantined);
    CHECK(r3d_enters == r3d_leaves && !r3d_inside);
    CHECK_EQ(c9_close(), 0);
    CHECK_EQ(M.violations, 0);
    stop_ok(ops);
    printf("client: the Chrome9 Gallium client's lease through drm.c and the adapter: QUERY plans family 24 "
           "(1106:7122, XRGB8888, depth 0/16/24; 16-bit colour, depth 8/32, oversize refused); a full-screen OPEN, "
           "the device's COPY_RECT alpha fill into a guarded object, PRESENT: GEM_CPU_ACCESS PREPARE_READ (wait and "
           "%u line invalidates) then the rows into the DDX's front, every pixel the device's; bad records refused; "
           "a window drawable: PRESENT recorded, the handle closed, PRESENT_WINDOW of 2 boxes from the held object "
           "through chrome9_port_cpu_read_object, another screen refused, no box idle; stop PASS\n",
           M.shadow_invalidates - invalidates);
}

#ifndef CHROME9_OWNER_TEST_NO_MAIN   /* tests/host/gallium_chrome9_e2e_test.c includes this file */
int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: %s scenario\n", argv[0]); return 2; }
    verbose = getenv("CHROME9_VERBOSE") != NULL;
    model_boot();
    guest_init();
    const char *s = argv[1];
    if (!strcmp(s, "bind")) owner_bind(false);
    else if (!strcmp(s, "fe33")) owner_bind(true);
    else if (!strcmp(s, "pool")) owner_pool();
    else if (!strcmp(s, "nopool")) owner_nopool();
    else if (!strcmp(s, "ddxlog")) owner_ddxlog();
    else if (!strcmp(s, "dos")) owner_dos();
    else if (!strcmp(s, "lease")) owner_lease();
    else if (!strcmp(s, "fbgen")) owner_fbgen();
    else if (!strcmp(s, "wbinvd")) owner_wbinvd();
    else if (!strcmp(s, "polled")) owner_polled();
    else if (!strcmp(s, "hang")) owner_hang();
    else if (!strcmp(s, "refusals")) owner_refusals();
    else if (!strcmp(s, "module")) owner_module();
    else if (!strcmp(s, "noedid")) owner_noedid();
    else if (!strcmp(s, "refused")) owner_refused();
    else if (!strcmp(s, "client")) owner_client();
    else if (!strcmp(s, "probeerr")) owner_probeerr();
    else { fprintf(stderr, "unknown scenario %s\n", s); return 2; }
    CHECK_EQ(M.shadow_live, 0);
    free(M.shadow);
    free(M.vram);
    return 0;
}
#endif
