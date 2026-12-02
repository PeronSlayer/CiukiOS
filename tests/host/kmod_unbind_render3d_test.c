/* fx-kmod K2, lane unbind: the production render3d service at a display
 * module's unbind (docs/design/kernel-modules.md KM10.4 steps 1 and 4,
 * KM10.7 rule 2, KM10.7.1 rows "render3d service" and "DRM client"), through
 * the real core/render3d_transport.c and drivers/video/drm/drm.c on the
 * render3d_worker_test.c harness. The fake module is one static image: the
 * backend operations, the owner's device state, the DRM driver table and
 * the client's private state all lie in it, as they lie in a loaded
 * module's runs; the allocation checkpoint is a function whose address is
 * scanned as a one-byte code range.
 * Build: scripts/test/host_kmod_tests.sh (lane k2-unbind). SPDX-License-Identifier: GPL-2.0-only */
#define main render3d_worker_main
#define RENDER3D_WORKER_OWN_KLOG   /* klog below records the last line */
#include "render3d_worker_test.c"
#undef main
#include "../../src/kernel/drivers/video/drm/drm.c"

#include <stdarg.h>
static char last_log[256];
void klog(const char *fmt, ...)
{ va_list ap; va_start(ap, fmt); vsnprintf(last_log, sizeof(last_log), fmt, ap); va_end(ap); }
static unsigned failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static struct {
    struct render3d_backend backend;
    unsigned char device[64];
    struct drm_driver drm;
    unsigned char client_private[32];
} module;
static uint32_t data_lo, data_hi, code_lo, code_hi;
static unsigned detaches, drm_closes;
static int drm_close_result;
static bool maps_live;
uint32_t linuxdrm_ciuki_maps_live(void) { return maps_live; }
static void module_detach(struct render3d_service *s, void *device)
{ (void)s; CHECK(device == module.device); detaches++; }
static int module_drm_close(void *p) { CHECK(p == module.client_private); drm_closes++; return drm_close_result; }
static int module_checkpoint(void *ctx) { (void)ctx; return 0; }

static unsigned refs(void) { return render3d_references(data_lo, data_hi) + render3d_references(code_lo, code_hi); }
/* The production service of this mode generation, attached to the module's
 * backend as a family owner's attach does (render3d_init). */
static void attach_module(void)
{
    struct ciuki_w32_render3d_args a = query();
    CHECK(!w32_render3d_call(&thread, &a) && !a.error && service);
    struct render3d_host host = service->host;
    render3d_init(service, &host, service->generation, &module.backend, module.device, (struct render3d_extent){0});
    service->allocation_checkpoint = module_checkpoint;
}
static struct drm_client *open_client(bool desktop)
{
    struct drm_client *c = service->host.alloc(service->host.ctx, sizeof(*c));
    CHECK(c);
    *c = (struct drm_client){.driver = &module.drm, .private = module.client_private, .pid = 7, .desktop = desktop};
    service->drm = c;
    return c;
}

int main(void)
{
    module.backend = qualified_backend;
    module.backend.detach = module_detach;
    module.drm = (struct drm_driver){.id = 9, .close = module_drm_close};
    data_lo = (uint32_t)(uintptr_t)&module; data_hi = data_lo + (uint32_t)sizeof(module);
    code_lo = (uint32_t)(uintptr_t)module_checkpoint; code_hi = code_lo + 1u;
    unsigned base_allocations = allocations;

    /* No service yet: nothing to refuse, nothing to close, nothing retained. */
    CHECK(!service && !w32_render3d_unbind_busy() && !w32_render3d_unbind() && !refs());
    /* A software-only service (no backend) names nothing of a module: never
     * busy, not closed, kept for its clients. */
    struct ciuki_w32_render3d_args a = query();
    CHECK(!w32_render3d_call(&thread, &a) && !a.error && service && !service->backend);
    struct render3d_service *software = service;
    CHECK(!w32_render3d_unbind_busy() && !w32_render3d_unbind() && service == software && !refs());
    puts("PASS kmod render3d unbind: no service or a software-only service: not busy, nothing closed, no reference");

    /* The module's backend attached: backend, device and checkpoint are its. */
    attach_module();
    CHECK(render3d_references(data_lo, data_hi) == 2 && render3d_references(code_lo, code_hi) == 1);
    CHECK(!w32_render3d_unbind_busy());
    /* An application's context (software policy: no hardware needed to be
     * live) refuses the unbind with busy_3d; the query has no side effect. */
    uint32_t id = 0;
    CHECK(!render3d_create_context(service, 7, R3D_SOFTWARE, &id) && id);
    CHECK(w32_render3d_unbind_busy() && w32_render3d_unbind_busy() && service->contexts[0].live && !detaches);
    CHECK(!render3d_destroy_context(service, 7, id) && !w32_render3d_unbind_busy());
    /* A job at work or queued refuses too. */
    service->busy = true; CHECK(w32_render3d_unbind_busy()); service->busy = false;
    /* A buffer object a process still maps (linuxdrm adapter) is the module's 3D in use. */
    maps_live = true; CHECK(w32_render3d_unbind_busy()); maps_live = false;
    puts("PASS kmod render3d unbind: a live context, a job at work and a mapped buffer object each refuse busy_3d "
         "(no side effect); the service names the module's backend, device and checkpoint");

    /* A DRM client: an application's refuses busy_3d; the desktop's own
     * animation client does not (it yields to anything); a client
     * transaction holding the lifetime exclusion refuses (retry). */
    open_client(false);
    CHECK(w32_render3d_unbind_busy() && drm_client_foreign(service));
    CHECK(render3d_references(data_lo, data_hi) == 2 + 2);   /* the client's driver table and private state */
    ((struct drm_client *)service->drm)->desktop = true;
    CHECK(!w32_render3d_unbind_busy() && !drm_client_foreign(service));
    CHECK(render3d_drm_exclude(service));
    CHECK(drm_client_foreign(service) && w32_render3d_unbind_busy());
    render3d_drm_unexclude(service);
    puts("PASS kmod render3d unbind: an application's DRM client and a client transaction refuse busy_3d; the "
         "desktop's animation client does not; the client's driver and private state are counted");

    /* A failed DRM close keeps the client and the service: the stop fails and
     * the binding stays QUARANTINED; nothing was freed. */
    drm_close_result = -EIO;
    struct render3d_service *kept = service;
    CHECK(w32_render3d_unbind() == -EIO && service == kept && service->drm && drm_closes == 1 && !detaches);
    CHECK(render3d_references(data_lo, data_hi) == 4);
    drm_close_result = 0;
    /* The unbind proper: the client closes, the backend detaches, the service
     * is unpublished and freed; nothing references the module any more. */
    CHECK(!w32_render3d_unbind() && drm_closes == 2 && detaches == 1 && !service && !refs());
    CHECK(!caps_snapshot.version);
    puts("PASS kmod render3d unbind: a failed DRM close retains client and service (-EIO); then the client closes, "
         "the backend detaches, the service is freed and no slot points into the module");

    /* A service quarantined for the boot is never freed ("an unproven writer
     * is never freed", render3d.c): -EIO, retained and still counted, so the
     * display class keeps the binding QUARANTINED and the module loaded. */
    attach_module();
    service->quarantined = true;
    kept = service;
    CHECK(w32_render3d_unbind() == -EIO && service == kept && refs() == 3 && detaches == 1);
    CHECK(!strcmp(last_log, "[3d] unbind service result=-5 retained=1"));
    service->quarantined = false;
    CHECK(!w32_render3d_unbind() && !service && !refs() && detaches == 2);
    CHECK(allocations == base_allocations);   /* every service and client allocation returned */
    puts("PASS kmod render3d unbind: a quarantined service is retained (-EIO) and stays counted; every allocation "
         "is returned once it closes");
    /* Owner-proven physical retirement may have cleared backend/device but
     * still carry a module checkpoint and a queued replacement retry. */
    attach_module();
    service->quarantined=service->faulted=service->hardware_retired=true;
    service->admission=false;service->backend=NULL;service->device=NULL;
    service_replacing=true;
    CHECK(!w32_render3d_unbind() && !service && !refs() && !service_replacing);
    w32_render3d_poll();CHECK(!service && allocations==base_allocations);
    puts("PASS kmod retired service: checkpoint freed, explicit unbind cancels background replacement");
    printf("kmod render3d unbind: %u failures\n", failures);
    return failures ? 1 : 0;
}
