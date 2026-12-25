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
#include "xddx_drm.h"
#include "xddx_services.h"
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
    unsigned borrowers;
    uint32_t sarea_token;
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
    if (!e) m->sarea_token = sarea;
    if (!e) e = uc_via_add_map(m->device, UC_VIA_MAP_FB, c->platform.fb_bus, c->platform.fb_bytes, NULL, &fb);
    if (!e) e = uc_via_add_map(m->device, UC_VIA_MAP_REGISTERS, c->platform.mmio_bus,
                              c->platform.mmio_bytes, (void *)c->platform.mmio, &mmio);
    if (!e) {
        m->via.frameBufferHandle = fb; m->via.registerHandle = mmio;
        current = m;
        if (!VIADRIKernelInit(&m->scrn)) e = -5;
        if (!e && !c->defer_engine) {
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
    if (m->borrowers || s.open_files > 1 || s.pinned_pages || s.staging_buffers) return -16;
    int e = s.lost ? uc_via_abandon(m->file) : uc_via_engine_claim(m->device);
    if (e) return e;
    uc_via_engine_release(m->device);
    current = m;
    m->client.ringBufActive=s.ring_up;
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

/* This is a kernel display-owner transport, not a client mapper. The
 * actual shared libdrm core owns the descriptor/view records above it. */
struct uc_via_master_transport {
    struct uc_via_master *master;
    void *ctx;
    uint64_t generation;
    bool (*valid)(void *, uint64_t);
    unsigned files, maps;
    void *context_owner;
    struct master_fd *filelist;   /* drm_device.filelist */
    struct master_fd *drm_master; /* the file of drm_device.master */
    struct master_ctx *contexts;  /* drm_legacy_addctx after the owner's */
    unsigned vt_state;
    bool vt_ring;
    void *vt_sarea;
    void *recovery_sarea;
    VIAPtr driver_private;
    char busid[64];
};
struct master_fd {
    struct uc_via_master_transport *transport;
    struct master_fd *next;
    unsigned maps;
    unsigned context_flags;
    uint32_t magic;               /* drm_file.magic */
    bool magic_named;             /* magic_map still names the file */
    bool authenticated;           /* drm_file.authenticated */
};
struct master_ctx { struct master_ctx *next; struct master_fd *tag; uint32_t handle; };
/* drm_ioctl_permit (Linux v6.1.100 drm_ioctl.c 531-552) with the flags of
 * drm_ioctls[] (drm_ioctl.c 571-644) for the core ioctls served here.
 * CAP_SYS_ADMIN is the display owner's alone: its master file (module.c
 * permit applies the same rule to module files). */
enum { T_AUTH = 1, T_MASTER = 2, T_ROOT_ONLY = 4 };
static unsigned transport_flags(uint32_t command)
{
    switch (command) {
    case DRM_IOCTL_IRQ_BUSID: return T_MASTER | T_ROOT_ONLY;
    case DRM_IOCTL_SET_VERSION: case DRM_IOCTL_AUTH_MAGIC: return T_MASTER;
    case DRM_IOCTL_ADD_MAP: case DRM_IOCTL_RM_CTX: case DRM_IOCTL_MOD_CTX:
    case DRM_IOCTL_CONTROL: return T_AUTH | T_MASTER | T_ROOT_ONLY;
    case DRM_IOCTL_ADD_CTX: return T_AUTH | T_ROOT_ONLY;
    case DRM_IOCTL_RM_MAP: case DRM_IOCTL_GET_CTX: case DRM_IOCTL_RES_CTX:
    case DRM_IOCTL_LOCK: case DRM_IOCTL_UNLOCK: return T_AUTH;
    default: return 0; /* VERSION, GET_UNIQUE, GET_MAGIC, WAIT_VBLANK */
    }
}
static int transport_permit(struct uc_via_master_transport *t, struct master_fd *f, unsigned flags)
{
    bool master = t->drm_master == f;
    if ((flags & T_ROOT_ONLY) && !master) return -13;
    if ((flags & T_AUTH) && !f->authenticated) return -13;
    if ((flags & T_MASTER) && !master) return -13;
    return 0;
}
struct master_view {
    struct master_fd *file;
};
static int transport_live(struct uc_via_master_transport *t)
{
    if (!t || !t->master || !t->valid(t->ctx, t->generation)) return -116;
    struct uc_via_stats s;
    uc_via_stats_get(t->master->device, &s);
    return s.lost && !s.recovering ? -5 : 0;
}
int uc_via_master_ddx_attach(void *transport, void *record, size_t bytes)
{
    struct uc_via_master_transport *t=transport;
    int e=transport_live(t);
    if (e) return e;
    if (!record || bytes!=sizeof(VIARec) || !t->context_owner) return -22;
    struct uc_via_master *m=t->master;
    struct uc_via_stats s; uc_via_stats_get(m->device,&s);
    if (s.open_files!=1 || !s.maps_ready) return -16;
    VIAPtr via=record;
    if (!via->pDRIInfo || !via->pDRIInfo->devPrivate || via->native_dri_borrowed ||
        via->ChipId!=m->c.device || via->FrameBufferBase!=m->c.platform.fb_bus ||
        via->MmioBase!=m->c.platform.mmio_bus || via->videoRambytes!=m->c.platform.fb_bytes) return -22;
    via->agpEnable=m->via.agpEnable; via->agpSize=m->via.agpSize;
    via->agpAddr=m->via.agpAddr; via->agpHandle=m->via.agpHandle;
    via->agpMappedAddr=m->via.agpMappedAddr; via->IsPCI=m->via.IsPCI;
    via->FBFreeStart=m->c.heap_first; via->FBFreeEnd=m->c.heap_first+m->c.heap_bytes;
    via->frameBufferHandle=m->via.frameBufferHandle; via->registerHandle=m->via.registerHandle;
    via->drmVerMajor=m->via.drmVerMajor; via->drmVerMinor=m->via.drmVerMinor;
    *(VIADRIPtr)via->pDRIInfo->devPrivate=m->client;
    via->native_dri_borrowed=TRUE;
    t->driver_private=via;
    return 0;
}
int uc_via_master_transport_bind(struct uc_via_master *m, void *ctx, uint64_t generation,
    bool (*valid)(void *, uint64_t), const char *busid, struct uc_via_master_transport **out)
{
    if (out) *out = NULL;
    if (!m || !out || !generation || !valid || !busid || !busid[0] ||
        !m->file || m->borrowers) return -22;
    unsigned length = 0;
    while (length < sizeof(((struct uc_via_master_transport *)0)->busid) && busid[length]) length++;
    if (length == sizeof(((struct uc_via_master_transport *)0)->busid)) return -22;
    if (!valid(ctx, generation)) return -116;
    struct uc_via_stats s;
    uc_via_stats_get(m->device, &s);
    if (s.lost || !s.maps_ready) return -5;
    struct uc_via_master_transport *t = m->c.platform.alloc(m->c.platform.ctx, sizeof(*t));
    if (!t) return -12;
    *t = (struct uc_via_master_transport){.master=m, .ctx=ctx,
        .generation=generation, .valid=valid};
    memcpy(t->busid, busid, length + 1);
    m->borrowers++;
    *out = t;
    return 0;
}
int uc_via_master_ddx_retire(void *transport)
{
    struct uc_via_master_transport *t=transport;
    int e=transport_live(t);
    if (e==-5 && t && t->master && t->valid(t->ctx,t->generation)) {
        e=uc_via_abandon(t->master->file);
        if (e) return e;
        if (t->vt_sarea) t->master->c.platform.free(t->master->c.platform.ctx,t->vt_sarea);
        if (t->recovery_sarea) t->master->c.platform.free(t->master->c.platform.ctx,t->recovery_sarea);
        t->vt_sarea=t->recovery_sarea=NULL;t->vt_state=0;
        if (t->driver_private && t->driver_private->pDRIInfo && t->driver_private->pDRIInfo->devPrivate)
            ((VIADRIPtr)t->driver_private->pDRIInfo->devPrivate)->ringBufActive=0;
    }
    if (e) return e;
    if (t->vt_state) return -16;
    /* BLIT_SYNC observes hardware completion; the upstream work item may
     * still own completed descriptor/user-page pins. Run the existing
     * bounded module poll/work service before deciding retirement. It
     * releases only completion/abort states proved by the real module. */
    uc_via_poll(t->master->device);
    struct uc_via_stats s; uc_via_stats_get(t->master->device,&s);
    return s.open_files==1 && !s.pinned_pages && !s.staging_buffers ? 0 : -16;
}
enum { VT_RUNNING, VT_PREPARED, VT_AWAY, VT_RETURNING, VT_FAILED };
int uc_via_master_transport_rebind(struct uc_via_master_transport *t,uint64_t old,uint64_t next)
{
    if (!t || !next || t->generation!=old || t->vt_state!=VT_AWAY || !t->vt_sarea ||
        !t->valid(t->ctx,next)) return -116;
    struct uc_via_stats s;uc_via_stats_get(t->master->device,&s);
    if (s.lost || !s.parked || !s.clients_paused || s.ring_up || s.irq_installed ||
        s.pinned_pages || s.staging_buffers) return -16;
    t->generation=next;
    return 0;
}
int uc_via_master_ddx_vt(void *transport, unsigned event)
{
    struct uc_via_master_transport *t=transport;
    if (event>=XDDX_DRI1_RECOVER_PREPARE && event<=XDDX_DRI1_RECOVER_ABORT) {
        if (!t || !t->master || !t->valid(t->ctx,t->generation)) return -116;
        struct uc_via_master *m=t->master;
        int error=0;
        switch (event) {
        case XDDX_DRI1_RECOVER_PREPARE: {
            bool fresh=!t->recovery_sarea;
            if (fresh) {
                t->recovery_sarea=m->c.platform.alloc(m->c.platform.ctx,SAREA_MAX);
                if (!t->recovery_sarea) return -12;
            }
            error=uc_via_recovery(m->file,UC_VIA_RECOVERY_BEGIN);
            if (!error && fresh) {
                memcpy(t->recovery_sarea,t->vt_sarea && t->vt_state!=VT_PREPARED ?
                    t->vt_sarea : uc_via_sarea(m->device),SAREA_MAX);
            }
            if (error && fresh) {
                m->c.platform.free(m->c.platform.ctx,t->recovery_sarea);t->recovery_sarea=NULL;
            }
            break;
        }
        case XDDX_DRI1_RECOVER_STOP:
            error=uc_via_recovery(m->file,UC_VIA_RECOVERY_STOP);
            break;
        case XDDX_DRI1_RECOVER_START:
            error=uc_via_recovery(m->file,UC_VIA_RECOVERY_START);
            if (!error) {
                /* Only the server's video publication is kernel owned.
                 * Never overwrite the user lock, drawable table, texture
                 * LRU, decoder locks or client page-flip state. */
                drm_via_sarea_t *live=(void *)((char *)uc_via_sarea(m->device)+uc_via_master_sarea_offset());
                drm_via_sarea_t *saved=(void *)((char *)t->recovery_sarea+uc_via_master_sarea_offset());
                memcpy(live->XvMCDisplaying,saved->XvMCDisplaying,sizeof(live->XvMCDisplaying));
                memcpy(live->XvMCSubPicOn,saved->XvMCSubPicOn,sizeof(live->XvMCSubPicOn));
                live->ctxOwner=~0u;
                __sync_synchronize();
                struct uc_via_stats stats;uc_via_stats_get(m->device,&stats);
                if (t->driver_private && t->driver_private->pDRIInfo && t->driver_private->pDRIInfo->devPrivate)
                    ((VIADRIPtr)t->driver_private->pDRIInfo->devPrivate)->ringBufActive=stats.ring_up;
            }
            break;
        case XDDX_DRI1_RECOVER_VERIFY:
            error=uc_via_recovery(m->file,UC_VIA_RECOVERY_VERIFY);
            break;
        case XDDX_DRI1_RECOVER_COMMIT:
            error=uc_via_recovery(m->file,UC_VIA_RECOVERY_COMMIT);
            if (!error) {
                m->c.platform.free(m->c.platform.ctx,t->recovery_sarea);t->recovery_sarea=NULL;
                if (t->vt_sarea) m->c.platform.free(m->c.platform.ctx,t->vt_sarea);
                t->vt_sarea=NULL;t->vt_state=VT_RUNNING;
            }
            break;
        case XDDX_DRI1_RECOVER_ABORT:
            error=uc_via_recovery(m->file,UC_VIA_RECOVERY_ABORT);
            break;
        }
        return error;
    }
    int e=transport_live(t);
    if (e) return e;
    struct uc_via_master *m=t->master;
    struct uc_via_stats s;
    switch (event) {
    case XDDX_DRI1_LEAVE_PREPARE:
        if (t->vt_state!=VT_RUNNING) return -16;
        /* Reserve the full private copy before admission or hardware changes.
         * The userspace-writable SAREA is never the retained snapshot. */
        t->vt_sarea=m->c.platform.alloc(m->c.platform.ctx,SAREA_MAX);
        if (!t->vt_sarea) return -12;
        e=uc_via_session_begin(m->file);
        if (e) {
            m->c.platform.free(m->c.platform.ctx,t->vt_sarea); t->vt_sarea=NULL;
            return e;
        }
        uc_via_stats_get(m->device,&s); t->vt_ring=s.ring_up;
        t->vt_state=VT_PREPARED;
        return 0;
    case XDDX_DRI1_LEAVE_ABORT:
        if (t->vt_state!=VT_PREPARED) return -16;
        e=uc_via_session_abort(m->file);
        if (e) return e;
        m->c.platform.free(m->c.platform.ctx,t->vt_sarea); t->vt_sarea=NULL;
        t->vt_state=VT_RUNNING;
        return 0;
    case XDDX_DRI1_LEAVE_COMMIT:
        if (t->vt_state==VT_AWAY) return 0;
        if (t->vt_state!=VT_PREPARED) return -16;
        e=uc_via_session_park(m->file);
        if (e) return e;
        memcpy(t->vt_sarea,uc_via_sarea(m->device),SAREA_MAX);
        t->vt_state=VT_AWAY;
        return 0;
    case XDDX_DRI1_ENTER_PREPARE:
        if (t->vt_state!=VT_AWAY) return -16;
        memcpy(uc_via_sarea(m->device),t->vt_sarea,SAREA_MAX);
        __sync_synchronize();
        e=uc_via_session_return(m->file);
        if (e) return e;
        t->vt_state=VT_RETURNING;
        return 0;
    case XDDX_DRI1_ENTER_VERIFY:
    case XDDX_DRI1_ENTER_COMMIT:
        if (t->vt_state!=VT_RETURNING) return -16;
        uc_via_poll(m->device);
        uc_via_stats_get(m->device,&s);
        /* Original EnterVT retries ring initialization. It may legitimately
         * enable a ring that was absent before the VT; a previously live
         * ring must be restored before its clients are readmitted. */
        if (s.lost || (t->vt_ring && !s.ring_up) || s.pinned_pages || s.staging_buffers) return -5;
        /* Verify EnterVT now, but keep the native return's clients paused
         * until its scanout/lease postconditions authorize COMMIT. */
        if (event==XDDX_DRI1_ENTER_VERIFY) return 0;
        e=uc_via_session_commit(m->file);
        if (e) return e;
        m->c.platform.free(m->c.platform.ctx,t->vt_sarea); t->vt_sarea=NULL;
        t->vt_state=VT_RUNNING;
        return 0;
    case XDDX_DRI1_ENTER_ABORT:
        /* The original callback may have partially restarted DMA. No generic
         * fault clear, retry, close or snapshot free may re-admit it. */
        if (t->vt_state!=VT_RETURNING) return -16;
        t->vt_state=VT_FAILED;
        return -5;
    default:
        return -22;
    }
}
int uc_via_master_transport_unbind(struct uc_via_master_transport *t)
{
    int e = transport_live(t);
    if (e==-5) e=uc_via_master_ddx_retire(t);
    if (e) return e;
    if (t->files || t->maps || t->vt_state || t->vt_sarea || t->recovery_sarea) return -16;
    struct uc_via_master *m = t->master;
    m->borrowers--;
    m->c.platform.free(m->c.platform.ctx, t);
    return 0;
}
static int transport_open(void *ctx, const char *name, const char *bus, void **out)
{
    struct uc_via_master_transport *t = ctx;
    if (out) *out = NULL;
    if (!out || !t || (!name && !bus)) return -19;
    int e = transport_live(t);
    if (e) return e;
    struct uc_via_version version;
    uc_via_version_get(&version);
    if ((name && strcmp(name, version.name)) || (bus && strcmp(bus, t->busid))) return -19;
    struct uc_via_master *m = t->master;
    struct master_fd *f = m->c.platform.alloc(m->c.platform.ctx, sizeof(*f));
    if (!f) return -12;
    /* drm_file_alloc + drm_master_open (Linux v6.1.100 drm_file.c 162-163,
     * drm_auth.c 165-185, 333-352): the first opener while no master exists
     * becomes the master and drm_new_set_master authenticates it. Any other
     * file starts unauthenticated: it acts for an unprivileged client. */
    *f = (struct master_fd){.transport=t, .next=t->filelist};
    if (!t->drm_master) { t->drm_master = f; f->authenticated = true; }
    t->filelist = f;
    t->files++;
    *out = f;
    return 0;
}
static int transport_file(struct uc_via_master_transport *t, struct master_fd *f)
{
    if (!f || f->transport != t) return -9;
    return transport_live(t);
}
static int transport_close(void *ctx, void *file)
{
    struct uc_via_master_transport *t = ctx;
    struct master_fd *f = file;
    int e = transport_file(t, f);
    if (e==-5 && f && f->transport==t && t->valid(t->ctx,t->generation) && uc_via_cpu_idle(t->master->device)) e=0;
    if (e) return e;
    if (f->maps || t->context_owner == f) return -16;
    /* drm_file_free (drm_file.c 278-281): drm_legacy_ctxbitmap_flush of the
     * file's further contexts, then drm_master_release (the magic_map name
     * is removed; a closing master drops drm_device.master). A context the
     * module cannot remove keeps the file. */
    struct uc_via_master *m = t->master;
    for (struct master_ctx **link = &t->contexts; *link;) {
        struct master_ctx *c = *link;
        if (c->tag != f) { link = &c->next; continue; }
        e = uc_via_context_remove(m->file, c->handle);
        if (e) return e;
        *link = c->next;
        m->c.platform.free(m->c.platform.ctx, c);
    }
    struct master_fd **link = &t->filelist;
    while (*link != f) link = &(*link)->next;
    *link = f->next;
    if (t->drm_master == f) t->drm_master = NULL;
    t->files--;
    if (!t->files) t->driver_private=NULL; /* the original DDX frees VIARec after CloseScreen */
    m->c.platform.free(m->c.platform.ctx, f);
    return 0;
}
static int transport_pci_identity(const char *busid, unsigned *domain, unsigned *bus, unsigned *dev, unsigned *fn)
{
    /* drm_pci_set_busid's exact PCI identity, lent by the bound display
     * owner. This parses metadata only; it performs no PCI discovery. */
    if (strlen(busid)!=16 || memcmp(busid,"pci:",4) || busid[8]!=':' ||
        busid[11]!=':' || busid[14]!='.') return -22;
    unsigned values[4]={0},starts[4]={4,9,12,15},lengths[4]={4,2,2,1};
    for(unsigned i=0;i<4;i++)for(unsigned j=0;j<lengths[i];j++) {
        unsigned char c=(unsigned char)busid[starts[i]+j];
        unsigned digit=c>='0' && c<='9'?c-'0':c>='a' && c<='f'?c-'a'+10:
            c>='A' && c<='F'?c-'A'+10:16;
        if(digit==16)return -22;
        values[i]=(values[i]<<4)|digit;
    }
    if(values[2]>31 || values[3]>7)return -22;
    *domain=values[0];*bus=values[1];*dev=values[2];*fn=values[3];return 0;
}
static int transport_ioctl(void *ctx, void *file, uint32_t command, void *argument, uint32_t bytes)
{
    struct uc_via_master_transport *t = ctx;
    int e = transport_file(t, file);
    /* fx-chromerec Part 7 (review r4 finding 1): Linux v6.1.100 registers
     * DRM_IOCTL_DEF(DRM_IOCTL_UNLOCK, drm_legacy_unlock, DRM_AUTH). The
     * holder's release is admitted by this file's identity alone, ahead of
     * the transport generation (-ESTALE) and lost-device (-EIO) gates; the
     * context check below and uc_via_native_unlock name the holder. */
    if (e && command==DRM_IOCTL_UNLOCK) {
        struct master_fd *native=file;
        if (native && t && native->transport==t && t->master && t->master->file) e=0;
    }
    if (e==-5 && (command==DRM_IOCTL_LOCK || command==DRM_IOCTL_UNLOCK || command==DRM_IOCTL_RM_CTX)) {
        struct master_fd *native=file;
        if (native && native->transport==t && t->valid(t->ctx,t->generation)) e=0;
    }
    if (e==-5 && (command==DRM_IOCTL_VIA_FREEMEM || command==DRM_IOCTL_RM_MAP || command==DRM_IOCTL_RES_CTX ||
        (command==DRM_IOCTL_CONTROL && argument && bytes==sizeof(drm_control_t) &&
         ((drm_control_t *)argument)->func==DRM_UNINST_HANDLER))) {
        struct master_fd *native=file;
        if (native && native->transport==t && t->valid(t->ctx,t->generation) && uc_via_cpu_idle(t->master->device)) e=0;
    }
    if (e) return e;
    if (bytes != ((command >> 16) & 0x3fffu) || (bytes && !argument)) return -22;
    struct uc_via_master *m = t->master;
    struct master_fd *f = file;
    e = transport_permit(t, f, transport_flags(command));
    if (e) return e;
    if (command == DRM_IOCTL_GET_MAGIC) {
        /* drm_getmagic (drm_auth.c 94-112): idr_alloc(magic_map, file, 1, 0)
         * names the file once, with the lowest free magic; the name stays
         * reserved until the file closes, even after authentication. */
        drm_auth_t *a = argument;
        if (!f->magic) {
            uint32_t magic = 1;
            for (struct master_fd *o = t->filelist; o;)
                if (o->magic == magic) { magic++; o = t->filelist; } else o = o->next;
            f->magic = magic; f->magic_named = true;
        }
        a->magic = f->magic;
        return 0;
    }
    if (command == DRM_IOCTL_AUTH_MAGIC) {
        /* drm_authmagic (drm_auth.c 114-131): idr_find, authenticate, then
         * idr_replace(NULL) so the magic cannot authenticate again. */
        drm_auth_t *a = argument;
        for (struct master_fd *o = t->filelist; o; o = o->next)
            if (a->magic && o->magic_named && o->magic == a->magic) {
                o->authenticated = true; o->magic_named = false;
                return 0;
            }
        return -22;
    }
    if (command == DRM_IOCTL_IRQ_BUSID) {
        /* Linux v6.1.100 drm_legacy_pci_irq_by_busid: only this primary
         * device's exact domain/BDF may name its interrupt service. */
        drm_irq_busid_t *r=argument;
        unsigned domain,bus,dev,fn;
        if(transport_pci_identity(t->busid,&domain,&bus,&dev,&fn) ||
           ((unsigned)r->busnum>>8)!=domain || ((unsigned)r->busnum&255)!=bus ||
           r->devnum!=(int)dev || r->funcnum!=(int)fn) return -22;
        /* The existing master uses token 1 for the polled service when
         * there is no routed physical line (master_irq above). */
        r->irq=m->c.irq?m->c.irq:1;
        return 0;
    }
    if (command == DRM_IOCTL_SET_VERSION) {
        drm_set_version_t *v=argument;
        /* drm_setversion ignores the minor paired with an unspecified
         * major. X.Org 1.7.7 leaves dd_minor unspecified in that request. */
        if ((v->drm_di_major != -1 && (v->drm_di_major != 1 || v->drm_di_minor < 0 || v->drm_di_minor > 4)) ||
            (v->drm_dd_major != -1 && (v->drm_dd_major != 2 || v->drm_dd_minor < 0 || v->drm_dd_minor > 11))) return -22;
        v->drm_di_major=1; v->drm_di_minor=4; v->drm_dd_major=2; v->drm_dd_minor=11;
        return 0;
    }
    if (command == DRM_IOCTL_RES_CTX) {
        drm_ctx_res_t *r=argument;
        if (r->count<0 || (r->count && !r->contexts)) return -22;
        if (r->count) r->contexts[0]=(drm_ctx_t){.handle=0};
        r->count=1; return 0; /* DRM_KERNEL_CONTEXT, never handed to a client */
    }
    if (command == DRM_IOCTL_ADD_CTX) {
        drm_ctx_t *c=argument;
        if (t->context_owner) {
            /* drm_legacy_addctx for every further context: the X server's
             * DRICreateContext for an XF86DRI client, tagged to this file. */
            struct master_ctx *x=m->c.platform.alloc(m->c.platform.ctx,sizeof(*x));
            if (!x) return -12;
            uint32_t handle=0;
            e=uc_via_context_add(m->file,&handle);
            if (e) { m->c.platform.free(m->c.platform.ctx,x); return e; }
            *x=(struct master_ctx){t->contexts,f,handle}; t->contexts=x;
            c->handle=handle; c->flags=0; return 0;
        }
        struct uc_via_stats s; uc_via_stats_get(m->device,&s);
        if (s.open_files!=1) return -16;
        c->handle=uc_via_native_context(m->file);
        if (!c->handle) return -5;
        c->flags=0; t->context_owner=f; return 0;
    }
    if (command == DRM_IOCTL_RM_CTX) {
        /* drm_legacy_rmctx (drm_context.c 493-519) of a further context. */
        drm_ctx_t *c=argument;
        for (struct master_ctx **link=&t->contexts; *link; link=&(*link)->next) {
            struct master_ctx *x=*link;
            if (x->handle!=c->handle) continue;
            e=uc_via_context_remove(m->file,x->handle);
            if (e) return e;
            *link=x->next; m->c.platform.free(m->c.platform.ctx,x);
            return 0;
        }
    }
    if (command == DRM_IOCTL_RM_CTX || command == DRM_IOCTL_MOD_CTX || command == DRM_IOCTL_GET_CTX) {
        drm_ctx_t *c=argument;
        if (t->context_owner!=f || c->handle!=uc_via_native_context(m->file)) return -22;
        if (command==DRM_IOCTL_MOD_CTX) {
            if (c->flags & ~(DRM_CONTEXT_PRESERVED|DRM_CONTEXT_2DONLY)) return -22;
            f->context_flags=c->flags;
        } else if (command==DRM_IOCTL_GET_CTX) c->flags=f->context_flags;
        else {
            struct uc_via_stats stats;uc_via_stats_get(m->device,&stats);
            e=stats.lost && uc_via_cpu_idle(m->device) ? 0 : uc_via_engine_claim(m->device);
            if (e) return e;
            uc_via_engine_release(m->device);
            t->context_owner=NULL; /* underlying master context remains live */
        }
        return 0;
    }
    if (command == DRM_IOCTL_LOCK || command == DRM_IOCTL_UNLOCK) {
        drm_lock_t *l=argument;
        if ((command==DRM_IOCTL_LOCK && t->context_owner!=f) ||
            l->context!=(int)uc_via_native_context(m->file)) return -13;
        return command==DRM_IOCTL_LOCK ? uc_via_native_lock(m->file,l->context,l->flags) :
            uc_via_native_unlock(m->file,l->context);
    }
    if (command == DRM_IOCTL_VERSION) {
        drm_version_t *v = argument;
        struct uc_via_version source;
        uc_via_version_get(&source);
        v->version_major=source.major; v->version_minor=source.minor; v->version_patchlevel=source.patchlevel;
        /* drm_version: lengths report the complete strings; copy at most
         * each caller's capacity, without appending an ABI-external NUL. */
#define COPY_VERSION(member, text) do { \
        size_t n = strlen(text), capacity = v->member##_len; \
        if (capacity && v->member) memcpy(v->member, text, capacity < n ? capacity : n); \
        v->member##_len = n; \
    } while (0)
        COPY_VERSION(name, source.name);
        COPY_VERSION(date, source.date);
        COPY_VERSION(desc, source.description);
#undef COPY_VERSION
        return 0;
    }
    if (command == DRM_IOCTL_GET_UNIQUE) {
        drm_unique_t *unique = argument;
        size_t n = strlen(t->busid);
        if (unique->unique_len && !unique->unique) return -22;
        if (unique->unique_len >= n) memcpy(unique->unique, t->busid, n);
        unique->unique_len = n;
        return 0;
    }
    if ((command & 0xffu) >= DRM_COMMAND_BASE) {
        /* via_ioctls[] flags for this transport file's own state. */
        e = uc_via_ioctl_permit(command, f->authenticated, t->drm_master == f);
        return e ? e : uc_via_native_ioctl(m->file, command, argument, bytes);
    }
    if (command == DRM_IOCTL_CONTROL) {
        drm_control_t *control = argument;
        if (control->func == DRM_INST_HANDLER) return uc_via_irq_install(m->file, control->irq);
        if (control->func == DRM_UNINST_HANDLER) return uc_via_irq_uninstall(m->file);
        return -22;
    }
    if (command == DRM_IOCTL_ADD_MAP) {
        drm_map_t *map = argument;
        /* Borrow the existing lock SAREA. Never add a second SAREA, zero
         * its live lock/client data or disclose a hardware map. */
        if (map->type == DRM_SHM && !map->offset && map->size == SAREA_MAX &&
            (map->flags == 0 || map->flags == DRM_CONTAINS_LOCK))
            map->handle=(void *)(uintptr_t)m->sarea_token;
        else if (map->type == DRM_FRAME_BUFFER && map->offset == m->c.platform.fb_bus &&
                 map->size == m->c.platform.fb_bytes && !map->flags)
            map->handle=(void *)(uintptr_t)m->via.frameBufferHandle;
        else if (map->type == DRM_REGISTERS && map->offset == m->c.platform.mmio_bus &&
                 map->size == VIA_MMIO_REGSIZE && map->size <= m->c.platform.mmio_bytes && map->flags == DRM_READ_ONLY)
            map->handle=(void *)(uintptr_t)m->via.registerHandle;
        else return -13;
        return 0;
    }
    if (command == DRM_IOCTL_RM_MAP) {
        drm_map_t *map=argument;
        uintptr_t h=(uintptr_t)map->handle;
        /* These map names borrow owner registrations, never remove them. */
        return h==m->sarea_token || h==m->via.frameBufferHandle || h==m->via.registerHandle ? 0 : -22;
    }
    if (command == DRM_IOCTL_WAIT_VBLANK) {
        drmVBlankPtr wait = argument;
        uint32_t wire[4] = {wait->request.type, wait->request.sequence, 0, 0};
        if (wait->request.signal) return -22;
        e = uc_via_wait_vblank(m->file, wire);
        if (!e) {
            wait->reply.type = wire[0]; wait->reply.sequence = wire[1];
            wait->reply.tval_sec = wire[2]; wait->reply.tval_usec = wire[3];
        }
        return e;
    }
    return -25;
}
static int transport_map(void *ctx, void *file, uint64_t offset, size_t bytes, void **address, void **lease)
{
    struct uc_via_master_transport *t = ctx;
    struct master_fd *f = file;
    if (address) *address = NULL;
    if (lease) *lease = NULL;
    if (!address || !lease) return -22;
    int e = transport_file(t, f);
    if (e) return e;
    struct uc_via_master *m = t->master;
    /* drm_mmap_locked (Linux v6.1.100 drm_vm.c 534): authenticated only. */
    if (!f->authenticated) return -13;
    if (offset != m->sarea_token || bytes != SAREA_MAX) return -13;
    struct master_view *v = m->c.platform.alloc(m->c.platform.ctx, sizeof(*v));
    if (!v) return -12;
    v->file = f;
    f->maps++; t->maps++;
    *address = uc_via_sarea(m->device);
    *lease = v;
    return 0;
}
static int transport_unmap(void *ctx, void *lease)
{
    struct uc_via_master_transport *t = ctx;
    struct master_view *v = lease;
    if (!v) return -22;
    int e = transport_file(t, v->file);
    if (e==-5 && t->valid(t->ctx,t->generation) && uc_via_cpu_idle(t->master->device)) e=0;
    if (e) return e;
    v->file->maps--; t->maps--;
    t->master->c.platform.free(t->master->c.platform.ctx, v);
    return 0;
}
static long transport_read(void *ctx, void *file, void *buffer, size_t bytes)
{
    (void)buffer; (void)bytes;
    int e = transport_file(ctx, file);
    return e ? e : -25; /* no native VIA event-read implementation */
}
const struct xddx_drm_ops uc_via_master_drm_ops = {
    .open=transport_open, .close=transport_close, .ioctl=transport_ioctl,
    .map=transport_map, .unmap=transport_unmap, .read=transport_read
};
