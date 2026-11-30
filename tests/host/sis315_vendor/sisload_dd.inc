/* Minimal DirectDraw 7 stand-in: surfaces are carved from the fake VRAM so that their offsets are
 * meaningful to the ICD (offset = lpSurface - VRAM base). */
static uint32_t vram_top = 16u << 20; /* first 16 MiB: primary + queue */
struct surf { void **vt; DWORD refs; DWORD w, h, pitch, bpp, caps, flags; uint8_t *mem; DWORD pf[8]; DWORD caps2; struct surf *back; DWORD levels; };
struct ddobj { void **vt; DWORD refs; };
static struct surf *last_surf;
static struct ddobj the_dd = { dd_vtbl, 1 };
static struct { void **vt; DWORD refs; } the_clipper = { ddc_vtbl, 1 };
static DWORD WINAPI com_QI(void *self, void *iid, void **out) { lg("DD QI\n"); (void)iid; *out = self; return 0; }
static DWORD WINAPI com_AddRef(DWORD *self) { return ++self[1]; }
static DWORD WINAPI com_Release(DWORD *self) { return self[1] ? --self[1] : 0; }
static void surf_desc(struct surf *s, uint8_t *d)
{
    DWORD sz = *(DWORD *)d; memset(d + 4, 0, sz - 4);
    *(DWORD *)(d + 4) = 0x1 | 0x2 | 0x4 | 0x8 | 0x1000 | 0x800; /* caps|h|w|pitch|pixelformat|lpSurface */
    *(DWORD *)(d + 8) = s->h; *(DWORD *)(d + 12) = s->w; *(DWORD *)(d + 16) = s->pitch;
    *(void **)(d + 36) = s->mem;
    memcpy(d + 72, s->pf, 32);
    *(DWORD *)(d + 104) = s->caps; *(DWORD *)(d + 108) = s->caps2;
}
static struct surf *new_surf(DWORD w, DWORD h, DWORD bpp, DWORD caps)
{
    struct surf *s = calloc(1, sizeof *s);
    s->vt = dds_vtbl; s->refs = 1; s->w = w; s->h = h; s->bpp = bpp; s->caps = caps;
    { unsigned al = getenv("SIS_PITCHALIGN") ? strtoul(getenv("SIS_PITCHALIGN"), 0, 0) : 64; s->pitch = ((w * bpp / 8) + al - 1) / al * al; }
    vram_top = (vram_top + 4095) & ~4095u;
    if (caps & 0x200) { s->mem = vram; } /* primary at offset 0 */
    else { s->mem = vram + vram_top; vram_top += s->pitch * h; }
    if (vram_top > VRAM_SIZE) { fprintf(stderr, "fake VRAM exhausted\n"); _exit(7); }
    s->pf[0] = 32; s->pf[1] = 0x40; s->pf[3] = bpp;
    if (bpp == 32) { s->pf[4] = 0xff0000; s->pf[5] = 0xff00; s->pf[6] = 0xff; s->pf[7] = 0xff000000; s->pf[1] |= 1; }
    else if (bpp == 16) { s->pf[4] = 0xf800; s->pf[5] = 0x7e0; s->pf[6] = 0x1f; }
    return s;
}
static DWORD WINAPI dd_CreateSurface(void *self, uint8_t *d, struct surf **out, void *outer)
{
    (void)self; (void)outer;
    DWORD fl = *(DWORD *)(d + 4), caps = *(DWORD *)(d + 104), caps2 = *(DWORD *)(d + 108);
    DWORD w = (fl & 4) ? *(DWORD *)(d + 12) : 1024, h = (fl & 2) ? *(DWORD *)(d + 8) : 768;
    DWORD bpp = (fl & 0x1000) ? *(DWORD *)(d + 72 + 12) : 32;
    DWORD pff = (fl & 0x1000) ? *(DWORD *)(d + 72 + 4) : 0;
    if ((fl & 0x1000) && (pff & 0x400)) bpp = *(DWORD *)(d + 72 + 12); /* ZBUFFER: dwZBufferBitDepth */
    if (!bpp) bpp = 32;
    if (!(caps & 0x20000000)) caps |= 0x4000 | 0x10000000; /* DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM, as DirectDraw reports */
    struct surf *s = new_surf(w, h, bpp, caps); s->caps2 = caps2; s->flags = fl; last_surf = s;
    s->levels = (fl & 0x20000) ? *(DWORD *)(d + 24) : 1; /* DDSD_MIPMAPCOUNT: dwMipMapCount */
    if (fl & 0x1000) memcpy(s->pf, d + 72, 32);
    if (!(fl & 0x1000) && !(caps & 0x20000)) { /* default format */ }
    lg("DD CreateSurface fl=%x caps=%x caps2=%x %ux%u bpp=%u pff=%x -> off=%x pitch=%u\n", fl, caps, caps2, w, h, bpp, pff,
       (DWORD)(s->mem - vram), s->pitch);
    *out = s; return 0;
}
static DWORD WINAPI dd_CreateClipper(void *self, DWORD f, void **out, void *outer) { (void)self; (void)f; (void)outer; lg("DD CreateClipper\n"); *out = &the_clipper; return 0; }
static DWORD WINAPI dd_GetCaps(void *self, uint8_t *drv, uint8_t *hel)
{
    (void)self; lg("DD GetCaps\n");
    if (drv) { DWORD sz = *(DWORD *)drv; memset(drv + 4, 0, sz - 4); *(DWORD *)(drv + 0x3c) = 32u << 20; *(DWORD *)(drv + 0x40) = 32u << 20; }
    if (hel) { DWORD sz = *(DWORD *)hel; memset(hel + 4, 0, sz - 4); }
    return 0;
}
static DWORD WINAPI dd_GetDisplayMode(void *self, uint8_t *d)
{
    (void)self; lg("DD GetDisplayMode\n");
    struct surf p = { 0 }; p.w = 1024; p.h = 768; p.bpp = 32; p.pitch = 4096; p.mem = vram;
    p.pf[0] = 32; p.pf[1] = 0x40; p.pf[3] = 32; p.pf[4] = 0xff0000; p.pf[5] = 0xff00; p.pf[6] = 0xff;
    surf_desc(&p, d); return 0;
}
static DWORD WINAPI dd_SetCooperativeLevel(void *self, DWORD w, DWORD f) { (void)self; lg("DD SetCooperativeLevel %x\n", f); (void)w; return 0; }
static DWORD WINAPI dd_GetAvailableVidMem(void *self, void *caps, DWORD *tot, DWORD *fr)
{ (void)self; (void)caps; lg("DD GetAvailableVidMem\n"); if (tot) *tot = 48u << 20; if (fr) *fr = 48u << 20; return 0; }
static DWORD WINAPI dd_TestCooperativeLevel(void *self) { (void)self; return 0; }
static DWORD WINAPI dd_GetDeviceIdentifier(void *self, uint8_t *id, DWORD f)
{
    (void)self; (void)f; lg("DD GetDeviceIdentifier\n");
    memset(id, 0, 0x438);
    strcpy((char *)id, "sisgrv.dll"); strcpy((char *)id + 512, "SiS 315");
    *(DWORD *)(id + 0x418) = 0x1039; *(DWORD *)(id + 0x41c) = 0x0325;
    return 0;
}
static DWORD WINAPI dd_GetGDISurface(void *self, struct surf **out) { (void)self; *out = new_surf(1024, 768, 32, 0x200); return 0; }
static DWORD WINAPI dd_RestoreAllSurfaces(void *self) { (void)self; return 0; }
static DWORD WINAPI dd_WaitForVerticalBlank(void *self, DWORD f, DWORD e) { (void)self; (void)f; (void)e; return 0; }

static DWORD WINAPI s_Lock(struct surf *s, void *r, uint8_t *d, DWORD f, DWORD e) { (void)r; (void)f; (void)e; lg("DDS Lock off=%x\n", (DWORD)(s->mem - vram)); surf_desc(s, d); return 0; }
static DWORD WINAPI s_Unlock(struct surf *s, void *r) { (void)s; (void)r; return 0; }
static DWORD WINAPI s_GetSurfaceDesc(struct surf *s, uint8_t *d) { surf_desc(s, d); return 0; }
static DWORD WINAPI s_GetCaps(struct surf *s, DWORD *c) { c[0] = s->caps; c[1] = s->caps2; c[2] = c[3] = 0; return 0; }
static DWORD WINAPI s_GetPixelFormat(struct surf *s, DWORD *pf) { memcpy(pf, s->pf, 32); return 0; }
static DWORD WINAPI s_IsLost(struct surf *s) { (void)s; return 0; }
static DWORD WINAPI s_Restore(struct surf *s) { (void)s; return 0; }
static DWORD WINAPI s_SetClipper(struct surf *s, void *c) { (void)s; (void)c; return 0; }
static DWORD WINAPI s_GetAttachedSurface(struct surf *s, DWORD *caps, struct surf **out)
{
    lg("DDS GetAttachedSurface caps=%x levels=%u\n", caps[0], s->levels);
    if (s->caps & 0x400000) { /* DDSCAPS_MIPMAP: the next smaller level of the chain */
        if (s->levels <= 1) return 0x887600ffu; /* DDERR_NOTFOUND */
        if (!s->back) {
            s->back = new_surf(s->w > 1 ? s->w / 2 : 1, s->h > 1 ? s->h / 2 : 1, s->bpp, s->caps);
            memcpy(s->back->pf, s->pf, 32); s->back->levels = s->levels - 1;
            lg("  mip level %ux%u off=%x pitch=%u\n", s->back->w, s->back->h, (DWORD)(s->back->mem - vram), s->back->pitch);
        }
        s->back->refs++; *out = s->back; return 0;
    }
    if (!s->back) s->back = new_surf(s->w, s->h, s->bpp, caps[0]);
    *out = s->back; return 0;
}
static DWORD WINAPI s_AddAttachedSurface(struct surf *s, struct surf *a) { lg("DDS AddAttachedSurface\n"); (void)s; (void)a; return 0; }
static DWORD WINAPI s_DeleteAttachedSurface(struct surf *s, DWORD f, struct surf *a) { (void)s; (void)f; (void)a; return 0; }
static DWORD WINAPI s_Blt(struct surf *s, void *r, struct surf *src, void *sr, DWORD f, void *fx) { lg("DDS Blt f=%x\n", f); (void)s; (void)r; (void)src; (void)sr; (void)fx; return 0; }
static DWORD WINAPI s_BltFast(struct surf *s, DWORD x, DWORD y, struct surf *src, void *sr, DWORD f) { lg("DDS BltFast\n"); (void)s; (void)x; (void)y; (void)src; (void)sr; (void)f; return 0; }
static DWORD WINAPI s_Flip(struct surf *s, struct surf *o, DWORD f) { lg("DDS Flip\n"); (void)s; (void)o; (void)f; return 0; }
static DWORD WINAPI s_GetBltStatus(struct surf *s, DWORD f) { (void)s; (void)f; return 0; }
static DWORD WINAPI s_GetFlipStatus(struct surf *s, DWORD f) { (void)s; (void)f; return 0; }
static DWORD WINAPI s_GetDDInterface(struct surf *s, void **o) { (void)s; *o = &the_dd; return 0; }
static DWORD WINAPI s_SetColorKey(struct surf *s, DWORD f, void *k) { (void)s; (void)f; (void)k; return 0; }
static DWORD WINAPI s_GetDC(struct surf *s, DWORD *dc) { (void)s; *dc = 0x2200; return 0; }
static DWORD WINAPI s_ReleaseDC(struct surf *s, DWORD dc) { (void)s; (void)dc; return 0; }
static DWORD WINAPI s_PageLock(struct surf *s, DWORD f) { (void)s; (void)f; return 0; }
static DWORD WINAPI s_SetPalette(struct surf *s, void *p) { (void)s; (void)p; return 0; }
static DWORD WINAPI s_GetUniq(struct surf *s, DWORD *v) { (void)s; *v = 1; return 0; }
static DWORD WINAPI s_SetPriv(struct surf *s, void *a, void *b, DWORD c, DWORD d) { (void)s; (void)a; (void)b; (void)c; (void)d; return 0; }
static DWORD WINAPI s_SetLOD(struct surf *s, DWORD l) { (void)s; (void)l; return 0; }
static DWORD WINAPI c_GetClipList(void *c, void *r, uint8_t *rd, DWORD *sz)
{
    (void)c; (void)r;
    DWORD need = 32 + 16;
    if (!rd) { *sz = need; return 0; }
    memset(rd, 0, need);
    DWORD *h = (DWORD *)rd; h[0] = 32; h[1] = 1; h[2] = 1; h[3] = 16;
    int32_t *b = (int32_t *)(rd + 16); b[0] = 0; b[1] = 0; b[2] = win_w; b[3] = win_h;
    int32_t *q = (int32_t *)(rd + 32); q[0] = 0; q[1] = 0; q[2] = win_w; q[3] = win_h;
    return 0;
}
static DWORD WINAPI c_SetHWnd(void *c, DWORD f, DWORD w) { (void)c; (void)f; (void)w; return 0; }
static DWORD WINAPI c_GetHWnd(void *c, DWORD *w) { (void)c; *w = FAKE_HWND; return 0; }
static DWORD WINAPI c_IsClipListChanged(void *c, DWORD *b) { (void)c; *b = 0; return 0; }

static void dd_init(void)
{
    FILL8(dd_vtbl, dd, 0) FILL8(dd_vtbl, dd, 1) FILL8(dd_vtbl, dd, 2) FILL8(dd_vtbl, dd, 3)
    FILL8(dds_vtbl, dds, 0) FILL8(dds_vtbl, dds, 1) FILL8(dds_vtbl, dds, 2) FILL8(dds_vtbl, dds, 3)
    FILL8(dds_vtbl, dds, 4) FILL8(dds_vtbl, dds, 5)
    FILL8(ddc_vtbl, ddc, 0)
    void **v = dd_vtbl;
    v[0] = com_QI; v[1] = com_AddRef; v[2] = com_Release; v[4] = dd_CreateClipper; v[6] = dd_CreateSurface;
    v[11] = dd_GetCaps; v[12] = dd_GetDisplayMode; v[14] = dd_GetGDISurface; v[20] = dd_SetCooperativeLevel;
    v[22] = dd_WaitForVerticalBlank; v[23] = dd_GetAvailableVidMem; v[25] = dd_RestoreAllSurfaces;
    v[26] = dd_TestCooperativeLevel; v[27] = dd_GetDeviceIdentifier;
    v = dds_vtbl;
    v[0] = com_QI; v[1] = com_AddRef; v[2] = com_Release; v[3] = s_AddAttachedSurface; v[5] = s_Blt; v[7] = s_BltFast;
    v[8] = s_DeleteAttachedSurface; v[11] = s_Flip; v[12] = s_GetAttachedSurface; v[13] = s_GetBltStatus; v[14] = s_GetCaps;
    v[17] = s_GetDC; v[18] = s_GetFlipStatus; v[21] = s_GetPixelFormat; v[22] = s_GetSurfaceDesc; v[24] = s_IsLost;
    v[25] = s_Lock; v[26] = s_ReleaseDC; v[27] = s_Restore; v[28] = s_SetClipper; v[29] = s_SetColorKey; v[31] = s_SetPalette;
    v[32] = s_Unlock; v[36] = s_GetDDInterface; v[37] = s_PageLock; v[38] = s_PageLock; v[40] = s_SetPriv;
    v[43] = s_GetUniq; v[47] = s_SetLOD;
    v = ddc_vtbl;
    v[0] = com_QI; v[1] = com_AddRef; v[2] = com_Release; v[3] = c_GetClipList; v[4] = c_GetHWnd; v[6] = c_IsClipListChanged;
    v[8] = c_SetHWnd;
}
static DWORD WINAPI dd_DirectDrawCreate(void *guid, void **out, void *outer)
{ lg("DirectDrawCreate\n"); (void)guid; (void)outer; *out = &the_dd; return 0; }
static DWORD WINAPI dd_DirectDrawCreateEx(void *guid, void **out, void *iid, void *outer)
{ lg("DirectDrawCreateEx\n"); (void)guid; (void)outer; (void)iid; *out = &the_dd; return 0; }
void *ddraw_proc(const char *n)
{
    if (!strcmp(n, "DirectDrawCreate")) return (void *)dd_DirectDrawCreate;
    if (!strcmp(n, "DirectDrawCreateEx")) return (void *)dd_DirectDrawCreateEx;
    return 0;
}
