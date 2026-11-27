/* Native loader binding, on the existing serialized display/X server.
 * The production DRM owner supplies the borrowed provider, not a client fd.
 * SPDX-License-Identifier: MIT */
#include "dri_loader.h"
#include "xddx_protocol.h"
#include <string.h>
Bool gpuhist_dri_loader_bind(const struct gpuhist_dri_loader *provider)
{
    struct xddx *p = xddx_current;
    if (!p || p->historical_dri_loader || !provider || !provider->live || !provider->resolve ||
        provider->live(provider->ctx)) return FALSE;
    p->historical_dri_loader = provider;
    p->historical_dri_generation = serverGeneration;
    p->historical_dri_loaded = false;
    return TRUE;
}
static const struct gpuhist_dri_loader *live(void)
{
    struct xddx *p = xddx_current;
    const struct gpuhist_dri_loader *l = p ? p->historical_dri_loader : NULL;
    return l && !p->fault && p->historical_dri_generation == serverGeneration && !l->live(l->ctx) ? l : NULL;
}
Bool gpuhist_dri_module_start(void)
{
    extern XF86ModuleData gpuhist_driModuleData;
    int major = 0, minor = 0;
    /* Keep the original mutable loader record in the shared server. Family
     * modules call a service, never import writable server data as authority. */
    return live() && gpuhist_driModuleData.setup &&
        gpuhist_driModuleData.setup(NULL, NULL, &major, &minor) != NULL;
}
Bool gpuhist_dri_loader_loaded(void)
{ return live() && xddx_current->historical_dri_loaded; }
Bool gpuhist_dri_loader_imports(const char *const *names)
{
    const struct gpuhist_dri_loader *l = live();
    if (!l || !names) return FALSE;
    for (unsigned i = 0; i < 64; i++) {
        if (!names[i]) return TRUE;
        if (!l->resolve(l->ctx, names[i])) return FALSE;
    }
    return FALSE;
}
pointer gpuhist_dri_loader_symbol(const char *name)
{
    const struct gpuhist_dri_loader *l = live();
    if (!l || !name) return NULL;
    if (!strcmp(name, "noPanoramiXExtension")) return &noPanoramiXExtension;
    return l->resolve(l->ctx, name);
}
pointer gpuhist_dri_load_submodule(pointer module, const char *name, const char **paths,
    const char **subdirs, pointer options, const XF86ModReqInfo *req, int *major, int *minor)
{
    (void)module; (void)paths; (void)subdirs; (void)options;
    const struct gpuhist_dri_loader *l = live();
    if (!l || !name || strcmp(name, "drm") || req) {
        if (major) *major = LDR_NOSUBENT;
        if (minor) *minor = 0;
        return NULL;
    }
    return (pointer)l;
}
Bool gpuhist_dri_extension_start(void)
{
    const struct gpuhist_dri_loader *l = live();
    ExtensionModule *module = xddx_current ? (ExtensionModule *)xddx_current->historical_dri_extension : NULL;
    if (!l || !module || !gpuhist_dri_screens_ready() || (module->disablePtr && *module->disablePtr)) return FALSE;
    if (!CheckExtension(module->name)) module->initFunc();
    return CheckExtension(module->name) && xddx_extension_enable(module->name);
}
Bool gpuhist_dri_load_extension(ExtensionModule *module)
{
    const struct gpuhist_dri_loader *l = live();
    if (!l || !module || !module->initFunc || !module->name ||
        (module->disablePtr && *module->disablePtr) || CheckExtension(module->name) ||
        xddx_current->historical_dri_extension) return FALSE;
    if (module->setupFunc) module->setupFunc();
    xddx_current->historical_dri_extension = module;
    if (l->defer_extension) return TRUE;
    if (gpuhist_dri_extension_start()) return TRUE;
    xddx_current->historical_dri_extension = NULL;
    return FALSE;
}
void gpuhist_dri_loader_mark(void)
{ if (live()) xddx_current->historical_dri_loaded = true; }

Bool gpuhist_dri_try_lock(volatile unsigned *lock, unsigned value, unsigned long timeout_ms)
{
    struct xddx *p = xddx_current;
    if (!p || p->fault || !p->sv || !p->sv->now_us || !lock || ((uintptr_t)lock & 3u) || !value) return FALSE;
    /* Both bounds apply, including a stopped/backwards platform clock.
     * A client may hold or corrupt its SAREA; neither permits takeover. */
    uint64_t start = p->sv->now_us(p->sv->ctx);
    uint64_t budget = timeout_ms > 500 ? 500000 : (uint64_t)timeout_ms * 1000;
    for (unsigned i = 0; i < 4096; i++) {
        unsigned expected = 0;
        if (__atomic_compare_exchange_n(lock, &expected, value, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return TRUE;
        if (p->sv->now_us(p->sv->ctx) - start >= budget) return FALSE;
        if (p->sv->checked_delay_us) {
            if (p->sv->checked_delay_us(p->sv->ctx, 10)) return FALSE;
        } else __asm__ volatile("pause" ::: "memory");
    }
    return FALSE;
}
Bool gpuhist_dri_unlock(volatile unsigned *lock, unsigned value)
{
    if (!lock || ((uintptr_t)lock & 3u) || !value) return FALSE;
    return __atomic_compare_exchange_n(lock, &value, 0, 0, __ATOMIC_RELEASE, __ATOMIC_RELAXED);
}
void gpuhist_dri_lock_fault(void)
{
    if (xddx_current && !xddx_current->fault) xddx_current->fault = "historical_dri_lock_failed";
}
