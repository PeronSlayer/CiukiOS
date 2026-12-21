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

/* ---- the layer's kernel side (kernel.c) --------------------------------------- */
static unsigned kernel_inits;
int linuxdrm_kernel_init(void)
{
    if (!kernel_inits++) layer_init();
    return 0;
}
static unsigned hook_installs;
void linuxdrm_kernel_owner_hooks(struct linuxdrm_ciuki_owner *o) { CHECK(o && o->device); hook_installs++; }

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
 * the registered owner's layout answers; no Gallium client exists to plan
 * a layout for (obligation 3, decision D1), so the answer is -EOPNOTSUPP
 * while the owner is registered and -ENODEV once it is not. */
static int adapter_query(void)
{
    struct ciuki_w32_render3d_args a = { .kind = CIUKI_DRM_QUERY, .width = 640, .height = 480, .format = 32 };
    struct ciuki_drm_info info;
    void *client = NULL;
    int e = linuxdrm_ciuki_driver.open(&service, &a, &info, &client);
    CHECK(!client);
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
static void owner_bind(bool fe33)
{
    setup();
    if (fe33) param("fe33_fence", "1");
    const struct accel_ops *ops = owner_start();
    CHECK(ops && ops->stop && ops->sync && !ops->capabilities(ops->ctx) && ops->cpu_ready(ops->ctx));
    CHECK(marker_live && marker_writes == 1);
    check_presenting();
    /* no cursor plane (cursor_sf needs the local pool): the release's
     * software cursor, the hardware cursor operations refused */
    struct accel_cursor cur = { .exact_rgb = true, .foreground_rgb = 0xffffff };
    CHECK_EQ(ops->cursor_set(ops->ctx, &cur), -EOPNOTSUPP);
    CHECK_EQ(M.disp.cursor[C9M_CUR_CONTROL] & 5u, 0);
    check_claims_live();
    struct chrome9_owner_stats os;
    owner_stats(&os);
    CHECK(os.active && os.engine_ready && !os.lost && os.irq == IRQ_LINE && !os.mmio_refused);
    struct chrome9_port_stats ps;
    stats(&ps);
    CHECK(ps.probed && ps.engine_ready && !ps.quarantined);
    check_engine_live(1024);
    struct linuxdrm_stats l;
    lstats(&l);
    CHECK(fe33 ? l.irq_mode == LINUXDRM_IRQ_INTERRUPT : l.irq_mode != LINUXDRM_IRQ_INTERRUPT);
    CHECK(log_find(fe33 ? "fe33=on" : "fe33=off"));
    /* BAR2 through the platform's ioremap within the kernel's 64 MiB vmap
     * region: the module's low 16 MiB and its tail pages; the ~112 MiB local
     * pool exceeds the region and upstream continues without it. */
    CHECK(ioremaps >= 2 && ioremap_refused >= 1 && ioremap_live <= ioremap_budget);
    CHECK(log_find("no local frame buffer pool"));
    attach_service();
    CHECK_EQ(hook_installs, 1);
    CHECK_EQ(adapter_query(), -EOPNOTSUPP);     /* obligation 3 (D1): no Gallium client layout */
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
           "CLFLUSH %u, BAR2 ioremaps %u (peak %llu KiB, %u refused)\n", fe33 ? "fe33" : "bind", os.mmio_reads, os.mmio_writes,
           max_offset[0], max_offset[1], CHROME9_OWNER_REG_WINDOW, os.cfg_reads, os.cfg_writes, os.port_reads,
           os.port_writes, os.clflushes, ioremaps, (unsigned long long)(ioremap_peak >> 10), ioremap_refused);
    stop_ok(ops);
    CHECK_EQ(service_closes, 1);
    CHECK_EQ(revokes, 2);
    CHECK_EQ(chrome9_driver.attempt_end(NULL), 0);
    CHECK(!marker_live && marker_clears == 1);
    chrome9_owner_module_release();
    CHECK_EQ(window_releases, 2);
    printf("%s: 1106:7122 owned (BAR0/BAR1/BAR2-local/VGA claims, 64 KiB register windows), module bound with "
           "enable=1 engine=1 kms=1 fixed_iga1=1 on the layer's platform (pdev->irq %u, the GART's pages); the "
           "modesetting DDX set 1024x768@60 on IGA1/DVI with its dumb front holding the firmware picture, lent to "
           "fbdev (software cursor: no cursor plane without the local pool); render3d registered on the "
           "bound device, adapter QUERY -EOPNOTSUPP (no client layout: D1), 4 client draws %s; stop: front copied "
           "back and withdrawn, DDX closed, service closed, module unbound, firmware mode and picture restored, "
           "GART/SR/bus master restored, windows revoked, claims released, marker cleared PASS\n",
           fe33 ? "fe33" : "bind", IRQ_LINE, fe33 ? "retired on 4 FE33 CR interrupts" : "completed on their cookies "
           "(upstream default fe33_fence=0, no interrupt requested)");
}

/* The whole local pool mapped when the platform has the room (the module's
 * own path; the kernel's region is the bind scenario). */
static void owner_pool(void)
{
    setup();
    ioremap_budget = 0;
    const struct accel_ops *ops = owner_start();
    CHECK(ops);
    CHECK(!ioremap_refused && !log_find("no local frame buffer pool"));
    CHECK(ioremap_peak >= (uint64_t)VRAM_BYTES - CHROME9_OWNER_LOCAL_FIRST - CHROME9_OWNER_TAIL_RESERVED);
    attach_service();
    struct linuxdrm_file *f = service_client(100);
    draw_load(f, 2);
    stop_ok(ops);
    printf("pool: unbounded platform ioremap maps the module's local pool (%llu MiB peak); same stop PASS\n",
           (unsigned long long)(ioremap_peak >> 20));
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
    CHECK(chrome9_owner_port() && owned_claims(RS_ACTIVE) == 5 && adapter_query() == -EOPNOTSUPP);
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
    else { fprintf(stderr, "unknown scenario %s\n", s); return 2; }
    CHECK_EQ(M.shadow_live, 0);
    free(M.shadow);
    free(M.vram);
    return 0;
}
