/* X server 1.7.7 os-support AGP API over the display owner's provider.
 * lnx_agp.c supplies the API semantics; no chipset programming lives here.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#define P xddx_current
static Bool supported(void)
{
    const struct xddx_services *s = P ? P->sv : NULL;
    return s && s->agp_info && s->agp_acquire && s->agp_release && s->agp_alloc &&
        s->agp_free && s->agp_bind && s->agp_unbind;
}
static Bool screen_ok(int n)
{ return P && n >= 0 && n < (int)XDDX_MAX_SCREENS && P->screens[n].used; }
static void fault(void) { if (P && !P->fault) P->fault = "agp_cleanup"; }
Bool xf86AgpGARTSupported(void)
{
    struct xddx_agp_info info;
    return supported() && !P->sv->agp_info(P->sv->ctx, &info);
}
AgpInfoPtr xf86GetAGPInfo(int n)
{
    struct xddx_agp_info info;
    if (!screen_ok(n) || !supported() || P->sv->agp_info(P->sv->ctx, &info) ||
        info.used_pages > info.total_pages || info.total_pages > 0x7fffffffU / 4) return NULL;
    AgpInfoPtr a = &P->screens[n].agp_info;
    a->bridgeId = info.bridge_id; a->agpMode = info.mode;
    a->base = info.base; a->size = info.size;
    a->totalPages = info.total_pages; a->systemPages = info.system_pages; a->usedPages = info.used_pages;
    return a;
}
Bool xf86AcquireGART(int n)
{
    if (!screen_ok(n) || !supported()) return FALSE;
    if (P->agp_owner) return P->agp_owner == (unsigned)n + 1;
    if (P->sv->agp_acquire(P->sv->ctx)) return FALSE;
    P->agp_owner = (unsigned)n + 1;
    return TRUE;
}
Bool xf86ReleaseGART(int n)
{
    if (!screen_ok(n) || !supported()) return FALSE;
    if (!P->agp_owner) return TRUE;
    if (P->agp_owner != (unsigned)n + 1) return FALSE;
    for (unsigned i = 0; i < XDDX_AGP_ALLOCATIONS; i++)
        if (P->screens[n].agp[i].bound) return FALSE;
    if (P->sv->agp_release(P->sv->ctx)) return FALSE;
    P->agp_owner = 0;
    return TRUE;
}
static struct xddx_agp_allocation *lookup(int n, int key)
{
    if (!screen_ok(n)) return NULL;
    for (unsigned i = 0; i < XDDX_AGP_ALLOCATIONS; i++) {
        struct xddx_agp_allocation *a = &P->screens[n].agp[i];
        if (a->live && a->key == key) return a;
    }
    return NULL;
}
int xf86AllocateGARTMemory(int n, unsigned long bytes, int type, unsigned long *physical)
{
    if (physical) *physical = 0;
    if (!screen_ok(n) || !supported() || P->agp_owner != (unsigned)n + 1 ||
        !bytes || bytes > UINT32_MAX || (bytes & 4095) || type < 0) return -1;
    struct xddx_agp_allocation *a = NULL;
    for (unsigned i = 0; i < XDDX_AGP_ALLOCATIONS; i++)
        if (!P->screens[n].agp[i].live) { a = &P->screens[n].agp[i]; break; }
    if (!a) return -1;
    uint32_t phys = 0;
    int key = P->sv->agp_alloc(P->sv->ctx, (uint32_t)bytes, (unsigned)type, &phys);
    if (key < 0) return -1;
    /* A provider must never return a live key twice. Retain its previous
     * ledger entry rather than freeing a possibly bound object. */
    if (lookup(n, key)) { fault(); return -1; }
    *a = (struct xddx_agp_allocation){ .live = true, .key = key, .bytes = (uint32_t)bytes };
    if (physical) *physical = phys;
    return key;
}
Bool xf86BindGARTMemory(int n, int key, unsigned long offset)
{
    struct xddx_agp_allocation *a = lookup(n, key);
    AgpInfoPtr info;
    if (!a || P->agp_owner != (unsigned)n + 1 || a->bound || (offset & 4095) || offset > UINT32_MAX ||
        !(info = xf86GetAGPInfo(n)) || offset > info->size || a->bytes > info->size - offset) return FALSE;
    for (unsigned i = 0; i < XDDX_AGP_ALLOCATIONS; i++) {
        const struct xddx_agp_allocation *b = &P->screens[n].agp[i];
        if (b->bound && offset < (uint64_t)b->offset + b->bytes &&
            b->offset < offset + a->bytes) return FALSE;
    }
    if (P->sv->agp_bind(P->sv->ctx, key, (uint32_t)offset)) return FALSE;
    a->offset = (uint32_t)offset;
    a->bound = true;
    return TRUE;
}
Bool xf86UnbindGARTMemory(int n, int key)
{
    struct xddx_agp_allocation *a = lookup(n, key);
    if (!a || P->agp_owner != (unsigned)n + 1) return FALSE;
    if (!a->bound) return TRUE;
    if (P->sv->agp_unbind(P->sv->ctx, key)) return FALSE;
    a->bound = false;
    return TRUE;
}
Bool xf86DeallocateGARTMemory(int n, int key)
{
    struct xddx_agp_allocation *a = lookup(n, key);
    if (!a || P->agp_owner != (unsigned)n + 1 || a->bound || P->sv->agp_free(P->sv->ctx, key)) return FALSE;
    a->live = false;
    return TRUE;
}
Bool xf86GARTCloseScreen(int n)
{
    if (!screen_ok(n)) return FALSE;
    Bool live = FALSE;
    for (unsigned i = 0; i < XDDX_AGP_ALLOCATIONS; i++) live |= P->screens[n].agp[i].live;
    if (!live && P->agp_owner != (unsigned)n + 1) return TRUE;
    if (!xf86AcquireGART(n)) { fault(); return FALSE; }
    Bool ok = TRUE;
    for (unsigned i = 0; i < XDDX_AGP_ALLOCATIONS; i++) {
        struct xddx_agp_allocation *a = &P->screens[n].agp[i];
        if (!a->live) continue;
        if (!xf86UnbindGARTMemory(n, a->key) || !xf86DeallocateGARTMemory(n, a->key)) ok = FALSE;
    }
    if (ok) ok = xf86ReleaseGART(n);
    if (!ok) fault();
    return ok;
}
