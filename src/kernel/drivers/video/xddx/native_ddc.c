/* Shared opt-in native VBE DDC transport; no firmware mode programming.
 * The pinned server supplies VBE init/read/free and the EDID parser.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "vbe.h"
#include "xddx_modes.h"
#define P xddx_current

struct int10_state {
    xf86Int10InfoRec info;
    void *page;
    uint32_t linear;
    unsigned pages;
    bool failed;
};
bool xddx_ddc_available(void)
{
    return P && xddx_native_ddc() && P->sv->int10 && P->sv->real_alloc &&
        P->sv->real_free && P->sv->real_view;
}
ScrnInfoPtr xf86FindScreenForEntity(int entity)
{
    if (!P) return NULL;
    /* PreInit of another layout shares the PCI entity but has its own
     * ScrnInfoRec and monitor. Select the server's current allocation owner. */
    if (P->alloc_owner && P->alloc_owner <= XDDX_MAX_SCREENS) {
        ScrnInfoPtr s = P->screens[P->alloc_owner - 1].scrn;
        if (s && s->numEntities == 1 && s->entityList[0] == entity) return s;
    }
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) {
        ScrnInfoPtr s = P->screens[i].scrn;
        if (s && s->numEntities == 1 && s->entityList[0] == entity) return s;
    }
    return NULL;
}
void xf86UnloadSubModule(pointer module) { (void)module; }
xf86Int10InfoPtr xf86ExtendedInitInt10(int entity, int flags)
{
    ScrnInfoPtr scrn = xf86FindScreenForEntity(entity);
    if (!xddx_ddc_available() || !scrn || flags) return NULL;
    struct int10_state *s = xcalloc(1, sizeof(*s));
    if (!s) return NULL;
    s->info.entityIndex = entity; s->info.scrnIndex = scrn->scrnIndex;
    s->info.private = s; s->info.dev = &P->dev;
    return &s->info;
}
xf86Int10InfoPtr xf86InitInt10(int entity) { return xf86ExtendedInitInt10(entity, 0); }
void xf86Int10FreePages(xf86Int10InfoPtr info, void *base, int pages)
{
    struct int10_state *s = info ? info->private : NULL;
    if (!s || !P || s->page != base || pages != (int)s->pages) return;
    P->sv->real_free(P->sv->ctx, base, s->pages);
    s->page = NULL; s->pages = 0;
}
void xf86FreeInt10(xf86Int10InfoPtr info)
{
    struct int10_state *s = info ? info->private : NULL;
    if (!s || !P) return;
    if (s->page) xf86Int10FreePages(info, s->page, (int)s->pages);
    xfree(s);
}
void *xf86Int10AllocPages(xf86Int10InfoPtr info, int pages, int *offset)
{
    struct int10_state *s = info ? info->private : NULL;
    if (!s || !xddx_ddc_available() || !offset || pages != 1 || s->page || s->failed) return NULL;
    uint32_t linear = 0;
    void *page = P->sv->real_alloc(P->sv->ctx, (unsigned)pages, &linear);
    if (!page) return NULL;
    /* The original VBE service requires one zeroed page in a single segment. */
    if ((linear & 4095) || linear < 0x1000 || linear > 0x100000 - 4096) {
        P->sv->real_free(P->sv->ctx, page, (unsigned)pages);
        return NULL;
    }
    s->page = page; s->linear = linear; s->pages = (unsigned)pages;
    *offset = (int)linear;
    return page;
}
pointer xf86int10Addr(xf86Int10InfoPtr info, CARD32 addr)
{
    struct int10_state *s = info ? info->private : NULL;
    if (!s || !P || s->failed || addr >= 0x100000) return NULL;
    if (s->page && addr >= s->linear && addr - s->linear < s->pages * 4096)
        return (uint8_t *)s->page + (addr - s->linear);
    return (void *)P->sv->real_view(P->sv->ctx, addr);
}
void xf86ExecX86int10(xf86Int10InfoPtr info)
{
    struct int10_state *s = info ? info->private : NULL;
    if (!s || !xddx_ddc_available()) return;
    /* The native DDC profile exposes exactly the functions used by the
     * upstream VBE probe/read. It cannot change a mode or execute an option ROM. */
    bool query = info->num == 0x10 && (info->ax == 0x4f00 ||
        (info->ax == 0x4f15 && (info->bx == 0 || (info->bx == 1 && !info->dx)) && !info->cx));
    if (s->failed || !query) { info->ax = 0x014f; return; }
    if (info->ax == 0x4f00 || info->bx == 1) {
        uint32_t at = (uint32_t)info->es * 16 + (uint16_t)info->di;
        if (!s->page || at != s->linear) { info->ax = 0x014f; s->failed = true; return; }
    }
    struct xddx_regs r = {.num = 0x10, .ax = (uint32_t)info->ax, .bx = (uint32_t)info->bx,
        .cx = (uint32_t)info->cx, .dx = (uint32_t)info->dx, .si = (uint32_t)info->si,
        .di = (uint32_t)info->di, .es = (uint16_t)info->es};
    if (P->sv->int10(P->sv->ctx, &r)) { info->ax = 0x014f; s->failed = true; return; }
    info->ax = (int)r.ax; info->bx = (int)r.bx; info->cx = (int)r.cx;
    info->dx = (int)r.dx; info->si = (int)r.si; info->di = (int)r.di; info->es = r.es;
}
xf86MonPtr xddx_parse_edid(int, Uchar *);
xf86MonPtr xf86InterpretEDID(int index, Uchar *block)
{
    static const uint8_t header[8] = {0,255,255,255,255,255,255,0};
    unsigned sum = 0;
    bool valid = block != NULL;
    for (unsigned i = 0; valid && i < 128; i++) {
        sum += block[i];
        if (i < 8 && block[i] != header[i]) valid = false;
    }
    xf86MonPtr m = valid && !(sum & 255) ? xddx_parse_edid(index, block) : NULL;
    if (!m) xfree(block);
    return m;
}
Bool xf86SetDDCproperties(ScrnInfoPtr scrn, xf86MonPtr m)
{
    if (!P || !scrn || !scrn->monitor || !m || !m->rawData ||
        (P->sv->monitor_edid && P->sv->monitor_edid(P->sv->ctx, m->rawData))) return FALSE;
    /* Original ddcProperty.c sequence, without X root-window properties.
     * Full base-block timings/quirks/ranges belong to the shared X server. */
    xf86EdidMonitorSet(scrn->scrnIndex, scrn->monitor, m);
    return TRUE;
}

__attribute__((weak)) bool xddx_native_ddc(void) { return false; }
