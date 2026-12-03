/* SPDX-License-Identifier: MIT
 * OpenChrome 0.6.0's complete DRI1 unit, with libdrm bound to the same
 * display owner's VIA module. X protocol/GLX screen registration is not
 * called here: the copied DRM service owns client admission and lifetimes.
 * The complete generated release view adds checked offscreen lifetime;
 * pristine upstream bytes stay unchanged. */
#include "xddx_dri.h"
#include "config.h"
#include "via_driver.h"
#include "via_drm.h"
#undef free
#undef malloc
#undef calloc
#undef realloc
#undef log
#include "master.h"
#include <stdarg.h>

struct uc_via_master {
    struct uc_via_master_config c;
    struct uc_via_device *device;
    struct uc_via_file *file;
    ScrnInfoRec scrn;
    VIARec via;
    DRIInfoRec dri;
    VIADRIRec client;
    struct pci_device pci;
    bool acquired, allocated, bound;
    int error;
};
/* Only master bring-up/teardown uses libdrm. No client call uses this slot.
 * The display owner serializes master transactions; callbacks may sleep. */
static struct uc_via_master *current;
#define M current
#define A M->c.agp
static void master_log(int screen, MessageType type, const char *fmt, ...)
{
    (void)screen; (void)type;
    if (!M->c.platform.log || !M->c.platform.vformat) return;
    char line[256]; va_list ap; va_start(ap, fmt);
    M->c.platform.vformat(line, sizeof(line), fmt, ap); va_end(ap);
    M->c.platform.log(M->c.platform.ctx, line);
}
static int result(int e) { M->error = e < 0 ? -e : e; return e; }
static int master_command(int fd, unsigned long cmd, void *data, unsigned long bytes)
{ (void)fd; (void)bytes; return result(uc_via_ioctl(M->file, cmd, data)); }
static int master_irq(int fd, int bus, int dev, int fn)
{ (void)fd; (void)bus; (void)dev; (void)fn; return M->c.irq ? M->c.irq : 1; }
static int master_install(int fd, int irq)
{ (void)fd; return result(uc_via_irq_install(M->file, irq)); }
static int master_uninstall(int fd)
{ (void)fd; return result(uc_via_irq_uninstall(M->file)); }
static int master_acquire(int fd)
{
    (void)fd;
    int e = A.acquire ? A.acquire(A.ctx) : -19;
    if (!e) M->acquired = true;
    return result(e);
}
static int master_release(int fd)
{
    (void)fd; int e = M->acquired && A.release ? A.release(A.ctx) : 0;
    if (!e) M->acquired = false;
    return result(e);
}
static unsigned long master_mode(int fd)
{
    (void)fd; uint32_t mode = 0, base; uint16_t vendor, device;
    if (A.info) result(A.info(A.ctx, &mode, &base, &vendor, &device));
    return mode;
}
static unsigned int master_vendor(int fd)
{
    (void)fd; uint32_t mode, base; uint16_t vendor = 0, device;
    if (A.info) result(A.info(A.ctx, &mode, &base, &vendor, &device));
    return vendor;
}
static unsigned int master_device(int fd)
{
    (void)fd; uint32_t mode, base; uint16_t vendor, device = 0;
    if (A.info) result(A.info(A.ctx, &mode, &base, &vendor, &device));
    return device;
}
static unsigned long master_base(int fd)
{
    (void)fd; uint32_t mode, base = 0; uint16_t vendor, device;
    if (A.info) result(A.info(A.ctx, &mode, &base, &vendor, &device));
    uc_via_set_agp(M->device, base);
    return base;
}
static int master_enable(int fd, unsigned long mode)
{ (void)fd; return result(A.enable ? A.enable(A.ctx, mode) : -19); }
static int master_alloc(int fd, unsigned long bytes, unsigned long type, unsigned long *physical, drm_handle_t *handle)
{
    (void)fd; (void)type; uint32_t h = 0;
    int e = A.alloc ? A.alloc(A.ctx, bytes, &h) : -19;
    if (!e) { *handle = h; *physical = 0; M->allocated = true; }
    return result(e);
}
static int master_bind(int fd, drm_handle_t handle, unsigned long offset)
{
    (void)fd; int e = A.bind ? A.bind(A.ctx, handle, offset) : -19;
    if (!e) M->bound = true;
    return result(e);
}
static int master_unbind(int fd, drm_handle_t handle)
{
    (void)fd; int e = A.unbind ? A.unbind(A.ctx, handle) : -19;
    if (!e) M->bound = false;
    return result(e);
}
static int master_free(int fd, drm_handle_t handle)
{
    (void)fd; int e = A.free ? A.free(A.ctx, handle) : -19;
    if (!e) M->allocated = false;
    return result(e);
}
static int master_map(int fd, unsigned long offset, unsigned long bytes, drmMapType type, drmMapFlags flags, drm_handle_t *token)
{
    (void)fd; (void)flags;
    /* Only OpenChrome's public AGP map is made by VIADRIAgpInit. The ring
     * is mapped separately by via_initialize, never exposed to a client. */
    if (type != DRM_AGP || offset || !bytes) return result(-22);
    uint32_t t = 0;
    int e = uc_via_add_map(M->device, UC_VIA_MAP_AGP, offset, bytes, NULL, &t);
    if (!e) *token = t;
    return result(e);
}
static int master_cpu_map(int fd, drm_handle_t token, drmSize bytes, drmAddressPtr address)
{
    (void)fd; (void)token;
    uint32_t base=(uint32_t)master_base(0);
    *address=M->c.platform.ioremap ? M->c.platform.ioremap(M->c.platform.ctx,base,bytes) : NULL;
    return result(*address ? 0 : -12);
}
#define xf86DrvMsg master_log
#define drmCommandWrite master_command
#define drmGetInterruptFromBusID master_irq
#define drmCtlInstHandler master_install
#define drmCtlUninstHandler master_uninstall
#define drmAgpAcquire master_acquire
#define drmAgpRelease master_release
#define drmAgpGetMode master_mode
#define drmAgpVendorId master_vendor
#define drmAgpDeviceId master_device
#define drmAgpEnable master_enable
#define drmAgpAlloc master_alloc
#define drmAgpBind master_bind
#define drmAgpUnbind master_unbind
#define drmAgpFree master_free
#define drmAgpBase master_base
#define drmAddMap master_map
#define drmMap master_cpu_map
#undef errno
#define errno (M->error)
#define malloc xddx_malloc
#define calloc xddx_calloc
#define free xddx_free
#define CIUKI_VIA_DRI_MASTER 1
#include "../../../../../../third_party/xf86-video-openchrome-0.6.0/ciuki/gen/via_dri.c"
#undef malloc
#undef calloc
#undef free

struct uc_via_device *uc_via_master_device(struct uc_via_master *m) { return m ? m->device : NULL; }
uint32_t uc_via_master_sarea_offset(void) { return sizeof(XF86DRISAREARec); }
struct uc_via_master *uc_via_master_start(const struct uc_via_master_config *c)
{
    if (!c || !c->platform.alloc || !c->platform.free || !c->heap_bytes) return NULL;
    struct uc_via_master *m = c->platform.alloc(c->platform.ctx, sizeof(*m));
    if (!m) return NULL;
    memset(m, 0, sizeof(*m)); m->c = *c;
    m->device = uc_via_create(&c->platform, c->device);
    if (!m->device) { c->platform.free(c->platform.ctx, m); return NULL; }
    m->file = uc_via_open_master(m->device);
    if (!m->file) { (void)uc_via_destroy(m->device); c->platform.free(c->platform.ctx, m); return NULL; }
    m->scrn.driverPrivate = &m->via;
    m->via.pDRIInfo = &m->dri; m->dri.devPrivate = &m->client;
    m->via.PciInfo = &m->pci; m->via.ChipId = c->device;
    m->via.drmVerMajor = 2; m->via.drmVerMinor = 11;
    m->via.agpEnable = TRUE; m->via.agpMem = AGP_SIZE / 1024;
    m->via.FBFreeStart = c->heap_first; m->via.FBFreeEnd = c->heap_bytes;
    uint32_t sarea, fb, mmio;
    int e = uc_via_add_sarea(m->device, SAREA_MAX, &sarea);
    if (!e) e = uc_via_add_map(m->device, UC_VIA_MAP_FB, c->platform.fb_bus, c->platform.fb_bytes, NULL, &fb);
    if (!e) e = uc_via_add_map(m->device, UC_VIA_MAP_REGISTERS, c->platform.mmio_bus,
                              c->platform.mmio_bytes, (void *)c->platform.mmio, &mmio);
    if (!e) {
        m->via.frameBufferHandle = fb; m->via.registerHandle = mmio;
        current = m;
        if (!VIADRIKernelInit(&m->scrn)) e = -5;
        if (!e) {
            VIADRIIrqInit(&m->scrn, &m->client);
            (void)VIADRIRingBufferInit(&m->scrn);
        }
        current = NULL;
    }
    if (e) {
        /* Keep the master reachable if hardware/IRQ teardown is refused. */
        if (!uc_via_master_stop(m)) return NULL;
    }
    return m;
}
int uc_via_master_stop(struct uc_via_master *m)
{
    if (!m) return 0;
    struct uc_via_stats s; uc_via_stats_get(m->device, &s);
    /* Unknown hardware completion keeps every page, binding and callback. */
    if (s.open_files > 1 || s.lost || s.pinned_pages || s.staging_buffers) return -16;
    int e = uc_via_engine_claim(m->device);
    if (e) return e;
    uc_via_engine_release(m->device);
    current = m;
    m->error = 0; VIADRIRingBufferCleanup(&m->scrn);
    e = m->error ? -m->error : 0;
    if (!e && m->file && s.irq_installed) e = uc_via_irq_uninstall(m->file);
    if (!e && m->file) e = uc_via_close(m->file);
    if (!e) m->file = NULL;
    if (!e && m->via.agpMappedAddr) {
        m->c.platform.iounmap(m->c.platform.ctx,m->via.agpMappedAddr,m->via.agpSize);
        m->via.agpMappedAddr=NULL;
    }
    if (!e && m->bound) e = master_unbind(0, m->via.agpHandle);
    if (!e && m->allocated) e = master_free(0, m->via.agpHandle);
    if (!e && m->acquired) e = master_release(0);
    current = NULL;
    if (!e) e = uc_via_destroy(m->device);
    if (!e) m->c.platform.free(m->c.platform.ctx, m);
    return e;
}
