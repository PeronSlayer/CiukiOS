/* fx-pointprint c28: GDI's side of the Win16 printer-driver interface (prndrv.h has the sources). Every DDI call is a far
 * call on the driver task's stack with the Pascal argument order the DDK prototypes give (the first argument pushed first,
 * so it lies at the highest address); data the driver reads (strings, rectangles, points, logical objects, DIB bands)
 * is copied into a 64 KiB scratch segment owned by the task, physical objects the driver realizes live in their own
 * blocks for as long as they are selected. Freestanding (no libc).
 * SPDX-License-Identifier: MIT */
#include "prndrv.h"

/* ------------------------------------------------------------------ argument blocks */
struct pascal { uint32_t value[20]; uint8_t width[20]; unsigned count; };
static void word(struct pascal *a, uint32_t v) { a->value[a->count] = v & 0xffffu; a->width[a->count++] = 2; }
static void dword(struct pascal *a, uint32_t v) { a->value[a->count] = v; a->width[a->count++] = 4; }
static uint32_t ddi(struct w16prn *p, unsigned ordinal, const struct pascal *a, uint32_t *dx_ax)
{
    uint8_t block[96]; unsigned at = 0;
    if (ordinal >= sizeof(p->entry) / sizeof(p->entry[0]) || !p->entry[ordinal]) return W16PRN_E_NOT_DRIVER;
    for (unsigned k = a->count; k-- > 0;) {          /* the last argument at the lowest address */
        for (unsigned b = 0; b < a->width[k]; b++) block[at + b] = (uint8_t)(a->value[k] >> (8 * b));
        at += a->width[k];
    }
    *dx_ax = 0;
    return w16_host_far_call(p->host, p->task, p->entry[ordinal], block, at, dx_ax);
}
static uint32_t far_of(uint16_t handle) { return (uint32_t)W16_GLOBAL_SELECTOR_OF(handle) << 16; }

/* ------------------------------------------------------------------ guest memory */
static uint8_t *block_bytes(struct w16prn *p, uint16_t handle, uint32_t *bytes)
{
    uint32_t n = 0; uint8_t *at = w16_global_pointer(&p->host->globals, handle, &n);
    if (bytes) *bytes = n;
    return at;
}
static uint32_t object_alloc(struct w16prn *p, uint32_t bytes, struct w16prn_object *o)
{
    if (!bytes || bytes > 0xfff0u) return W16PRN_E_OUTPUT;
    uint32_t e = w16_global_alloc(&p->host->globals, 0, bytes, p->host->tasks[p->task].handle, &o->handle);
    if (e) return e;
    uint32_t n; uint8_t *at = block_bytes(p, o->handle, &n);
    if (!at) { w16_global_free(&p->host->globals, o->handle); o->handle = 0; return 8; }
    w16_zero(at, n); o->far = far_of(o->handle); o->bytes = bytes; return 0;
}
static void object_free(struct w16prn *p, struct w16prn_object *o)
{
    if (o->handle) w16_global_free(&p->host->globals, o->handle);
    o->handle = 0; o->far = 0; o->bytes = 0;
}
static void scratch_reset(struct w16prn *p) { p->used = 0; }
/* Copies n bytes (or zeros when data is null) into the scratch segment and gives their far address. */
static uint32_t scratch_put(struct w16prn *p, const void *data, uint32_t n, uint32_t *far)
{
    uint32_t size; uint8_t *base = block_bytes(p, p->scratch_handle, &size);
    uint32_t at = (p->used + 1u) & ~1u;
    if (!base || n > W16PRN_SCRATCH || at > W16PRN_SCRATCH - n || at + n > size) return 8;
    if (data) w16_copy(base + at, data, n); else w16_zero(base + at, n);
    *far = p->scratch | at; p->used = at + n; return 0;
}
static uint8_t *scratch_at(struct w16prn *p, uint32_t far)
{
    uint8_t *base = block_bytes(p, p->scratch_handle, 0);
    return base ? base + (far & 0xffffu) : 0;
}
static uint32_t string_put(struct w16prn *p, const char *s, uint32_t *far)
{
    uint32_t n = 0; if (!s) { *far = 0; return 0; }
    while (s[n] && n < 255) n++;
    uint32_t e = scratch_put(p, 0, n + 1, far);
    if (!e) w16_copy(scratch_at(p, *far), s, n);
    return e;
}
static void put16(uint8_t *at, uint32_t v) { at[0] = (uint8_t)v; at[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *at, uint32_t v) { put16(at, v); put16(at + 2, v >> 16); }
static uint32_t get32(const uint8_t *at) { return (uint32_t)at[0] | (uint32_t)at[1] << 8 | (uint32_t)at[2] << 16 | (uint32_t)at[3] << 24; }

/* ------------------------------------------------------------------ open and close */
/* The driver's device rectangle, the clip rectangle GDI passes when it has no other clipping (DDK, Output: lpClipRect is
 * honoured by drivers that set CP_RECTANGLE in GDIINFO.dpClip). */
static uint32_t clip_put(struct w16prn *p, uint32_t *far)
{
    uint8_t r[8] = {0}; put16(r + 4, w16prn_gdiinfo(p, W16PRN_GI_HORZRES)); put16(r + 6, w16prn_gdiinfo(p, W16PRN_GI_VERTRES));
    return scratch_put(p, r, sizeof(r), far);
}
static void unload(struct w16prn *p)
{
    struct w16_host *h = p->host;
    object_free(p, &p->font); object_free(p, &p->pen); object_free(p, &p->brush); object_free(p, &p->xform);
    if (p->pdevice_handle) w16_global_free(&h->globals, p->pdevice_handle);
    if (p->scratch_handle) w16_global_free(&h->globals, p->scratch_handle);
    p->pdevice_handle = p->scratch_handle = 0;
    if (p->slot < W16_MODULES_MAX && !h->dying) (void)w16_host_free_library(h, p->task, p->slot);
    p->slot = W16_MODULES_MAX;
}
/* GDI's CreateDC for a printer (DDK, "Enabling and Disabling Physical Devices"): Enable is called twice, first with the
 * GDIINFO buffer and style 1 (Wine win16drv.h GETGDIINFO) to learn the device and dpDEVICEsize, then with a PDEVICE of
 * that size and style 0 (INITPDEVICE). Arguments, Wine prtdrv.c PRTDRV_Enable / DDK: lpDevInfo, wStyle, lpDestDevType
 * (the device name), lpOutputFile (the port), lpData (the DEVMODE; NULL: the driver's defaults). The first word of the
 * PDEVICE must be nonzero after it ("GDI reserves zero to mean a BITMAP"). A driver whose GDIINFO is not a printer's
 * (dpTechnology other than DT_PLOTTER, DT_RASPRINTER, DT_CHARSTREAM) or which lacks Enable, Disable or Control is not a
 * printer driver. */
uint32_t w16prn_open(struct w16prn *p, struct w16_host *h, unsigned task, const char *driver_path, const char *device,
                     const char *port)
{
    if (!p || !h || !driver_path || !device) return 87;
    w16_zero((void *)p, sizeof(*p)); p->host = h; p->task = task; p->slot = W16_MODULES_MAX;
    p->text_color = 0; p->back_color = 0xffffffu; p->back_mode = 1; p->pen_color = 0; p->brush_color = 0xffffffu;
    uint32_t e = w16_host_load_library(h, task, driver_path, &p->slot);
    if (e) { p->slot = W16_MODULES_MAX; return e; }
    static const uint8_t ordinals[] = {W16PRN_ORD_COLORINFO, W16PRN_ORD_CONTROL, W16PRN_ORD_DISABLE, W16PRN_ORD_ENABLE,
        W16PRN_ORD_OUTPUT, W16PRN_ORD_REALIZEOBJECT, W16PRN_ORD_DEVICEMODE, W16PRN_ORD_EXTTEXTOUT, W16PRN_ORD_STRETCHDIBITS,
        W16PRN_ORD_EXTDEVICEMODE, W16PRN_ORD_DEVICECAPABILITIES};
    for (unsigned k = 0; k < sizeof(ordinals); k++) {
        uint32_t far = 0;
        if (!w16_ldr_entry(&h->loader, p->slot, ordinals[k], &far)) p->entry[ordinals[k]] = far;
    }
    if (!p->entry[W16PRN_ORD_ENABLE] || !p->entry[W16PRN_ORD_DISABLE] || !p->entry[W16PRN_ORD_CONTROL]) {
        unload(p); return W16PRN_E_NOT_DRIVER;
    }
    if ((e = w16_global_alloc(&h->globals, 0, W16PRN_SCRATCH, h->tasks[task].handle, &p->scratch_handle))) {
        p->scratch_handle = 0; unload(p); return e;
    }
    p->scratch = far_of(p->scratch_handle);
    uint32_t info, type, output, result;
    scratch_reset(p);
    if ((e = scratch_put(p, 0, 128, &info)) || (e = string_put(p, device, &type)) || (e = string_put(p, port, &output))) {
        unload(p); return e;
    }
    struct pascal a = {0};
    dword(&a, info); word(&a, 1); dword(&a, type); dword(&a, output); dword(&a, 0);
    if ((e = ddi(p, W16PRN_ORD_ENABLE, &a, &result))) { unload(p); return e; }
    if (!(result & 0xffffu)) { unload(p); return W16PRN_E_ENABLE; }
    w16_copy(p->gdiinfo, scratch_at(p, info), W16PRN_GDIINFO_BYTES);
    uint16_t technology = w16prn_gdiinfo(p, W16PRN_GI_TECHNOLOGY), size = w16prn_gdiinfo(p, W16PRN_GI_DEVICESIZE);
    if ((technology != W16PRN_DT_PLOTTER && technology != W16PRN_DT_RASPRINTER && technology != W16PRN_DT_CHARSTREAM) ||
        size < 2 || size > 0xfff0u || !w16prn_gdiinfo(p, W16PRN_GI_HORZRES) || !w16prn_gdiinfo(p, W16PRN_GI_VERTRES)) {
        unload(p); return W16PRN_E_NOT_DRIVER;
    }
    if ((e = w16_global_alloc(&h->globals, 0, size, h->tasks[task].handle, &p->pdevice_handle))) {
        p->pdevice_handle = 0; unload(p); return e;
    }
    uint32_t n; uint8_t *pdevice = block_bytes(p, p->pdevice_handle, &n); w16_zero(pdevice, n);
    p->pdevice = far_of(p->pdevice_handle);
    a.count = 0; dword(&a, p->pdevice); word(&a, 0); dword(&a, type); dword(&a, output); dword(&a, 0);
    if ((e = ddi(p, W16PRN_ORD_ENABLE, &a, &result))) { unload(p); return e; }
    pdevice = block_bytes(p, p->pdevice_handle, 0);
    if (!(result & 0xffffu) || !(pdevice[0] | pdevice[1])) {
        /* Enabled without a valid PDEVICE: Disable it before it goes. */
        if (result & 0xffffu) { a.count = 0; dword(&a, p->pdevice); (void)ddi(p, W16PRN_ORD_DISABLE, &a, &result); }
        unload(p); return W16PRN_E_ENABLE;
    }
    if ((e = object_alloc(p, 32, &p->xform))) { a.count = 0; dword(&a, p->pdevice); (void)ddi(p, W16PRN_ORD_DISABLE, &a, &result); unload(p); return e; }
    return 0;
}
/* Physical objects are deleted with a negative style (DDK, RealizeObject: lpInObj and lpOutObj point to the physical
 * object to free). */
static void object_delete(struct w16prn *p, int16_t style, struct w16prn_object *o)
{
    if (!o->handle) return;
    if (p->entry[W16PRN_ORD_REALIZEOBJECT] && !p->host->dying) {
        struct pascal a = {0}; uint32_t r;
        dword(&a, p->pdevice); word(&a, (uint16_t)-style); dword(&a, o->far); dword(&a, o->far); dword(&a, p->xform.far);
        (void)ddi(p, W16PRN_ORD_REALIZEOBJECT, &a, &r);
    }
    object_free(p, o);
}
/* DeleteDC: an open document is aborted first, the physical objects are deleted, Disable(lpDestDev) lets the driver
 * finish and free its resources, GDI frees the PDEVICE and the driver is released when no DC uses it (DDK). */
uint32_t w16prn_close(struct w16prn *p)
{
    if (!p || !p->host) return 87;
    uint32_t e = 0;
    if (!p->host->dying && p->pdevice_handle) {
        if (p->document) (void)w16prn_abort_doc(p);
        object_delete(p, 3, &p->font); object_delete(p, 1, &p->pen); object_delete(p, 2, &p->brush);
        struct pascal a = {0}; uint32_t r;
        dword(&a, p->pdevice); e = ddi(p, W16PRN_ORD_DISABLE, &a, &r);
    }
    unload(p); p->host = 0; return e;
}

/* ------------------------------------------------------------------ escapes (DDK, Control; "Print Jobs") */
static uint32_t control(struct w16prn *p, uint16_t function, uint32_t in, uint32_t out, int16_t *answer)
{
    struct pascal a = {0}; uint32_t r;
    dword(&a, p->pdevice); word(&a, function); dword(&a, in); dword(&a, out);
    uint32_t e = ddi(p, W16PRN_ORD_CONTROL, &a, &r);
    *answer = (int16_t)(r & 0xffffu); p->last_escape = *answer; return e;
}
/* STARTDOC: lpInData is the job title for the Print Manager (OpenJob); in Windows 3.1 lpOutData is a DOCINFO
 * {short cbSize; LPSTR lpszDocName; LPSTR lpszOutput}, lpszOutput NULL meaning the port given to CreateDC. A positive
 * answer starts the document; otherwise the driver's SP_ code is kept in last_escape. */
uint32_t w16prn_start_doc(struct w16prn *p, const char *title)
{
    if (!p || !p->host || p->document) return W16PRN_E_STATE;
    uint32_t name, info, e; int16_t answer;
    scratch_reset(p);
    if ((e = string_put(p, title ? title : "", &name)) || (e = scratch_put(p, 0, 10, &info))) return e;
    uint8_t *docinfo = scratch_at(p, info); put16(docinfo, 10); put32(docinfo + 2, name); put32(docinfo + 6, 0);
    if ((e = control(p, W16PRN_STARTDOC, name, info, &answer))) return e;
    if (answer <= 0) return W16PRN_E_ESCAPE;
    p->document = 1; p->page_dirty = 0; return 0;
}
uint32_t w16prn_new_frame(struct w16prn *p)
{
    if (!p || !p->host || !p->document) return W16PRN_E_STATE;
    int16_t answer; uint32_t e = control(p, W16PRN_NEWFRAME, 0, 0, &answer);
    if (e) return e;
    p->page_dirty = 0;
    if (answer <= 0) { (void)w16prn_abort_doc(p); return W16PRN_E_ESCAPE; }
    return 0;
}
uint32_t w16prn_end_doc(struct w16prn *p)
{
    if (!p || !p->host || !p->document) return W16PRN_E_STATE;
    int16_t answer; uint32_t e = control(p, W16PRN_ENDDOC, 0, 0, &answer);
    p->document = 0;
    if (e) return e;
    return answer <= 0 ? W16PRN_E_ESCAPE : 0;
}
/* ABORTDOC "cancels the job. Normally the driver cleans up and calls DeleteJob." */
uint32_t w16prn_abort_doc(struct w16prn *p)
{
    if (!p || !p->host || !p->document) return W16PRN_E_STATE;
    int16_t answer; uint32_t e = control(p, W16PRN_ABORTDOC, 0, 0, &answer);
    p->document = 0; return e;
}
/* QUERYESCSUPPORT: lpInData points to the escape number; the answer is positive when the escape is implemented. */
uint32_t w16prn_query_escape(struct w16prn *p, uint16_t escape, int16_t *answer)
{
    if (!p || !p->host || !answer) return 87;
    uint32_t in, e; uint8_t value[2]; put16(value, escape);
    scratch_reset(p);
    if ((e = scratch_put(p, value, 2, &in))) return e;
    return control(p, W16PRN_QUERYESCSUPPORT, in, 0, answer);
}

/* ------------------------------------------------------------------ physical objects and colours */
/* ColorInfo(lpDestDev, dwColorin, lpPColor) gives the physical colour of a logical RGB (DDK); a driver without it gets
 * the RGB value. */
static uint32_t physical(struct w16prn *p, uint32_t rgb, uint32_t *out)
{
    *out = rgb;
    if (!p->entry[W16PRN_ORD_COLORINFO]) return 0;
    uint32_t at, r, e; uint32_t mark = p->used;
    if ((e = scratch_put(p, 0, 4, &at))) return e;
    struct pascal a = {0}; dword(&a, p->pdevice); dword(&a, rgb); dword(&a, at);
    if ((e = ddi(p, W16PRN_ORD_COLORINFO, &a, &r))) return e;
    *out = get32(scratch_at(p, at)); p->used = mark; return 0;
}
/* DRAWMODE (DDK): Rop2, bkMode, bkColor, TextColor (physical), TBreakExtra, BreakExtra, BreakErr, BreakRem, BreakCount,
 * CharExtra, LbkColor, LTextColor (logical); Windows 95 appends ICMCXform, StretchBltMode, eMiterLimit (Wine
 * win16drv.h). BreakErr starts at BreakCount/2+1. R2_COPYPEN is 13. */
static uint32_t drawmode_put(struct w16prn *p, uint32_t *far)
{
    uint32_t back, text, e;
    if ((e = physical(p, p->back_color, &back)) || (e = physical(p, p->text_color, &text))) return e;
    uint8_t d[48] = {0};
    put16(d, 13); put16(d + 2, p->back_mode); put32(d + 4, back); put32(d + 8, text); put16(d + 16, 1);
    put32(d + 24, p->back_color); put32(d + 28, p->text_color); put16(d + 36, 3); /* COLORONCOLOR */
    return scratch_put(p, d, sizeof(d), far);
}
/* RealizeObject(lpDestDev, wStyle, lpInObj, lpOutObj, lpTextXForm): GDI calls it twice, first with lpOutObj NULL for the
 * size of the physical object, then to realize it (DDK, "Physical Objects"). 0 means the device cannot realize it. */
static uint32_t realize(struct w16prn *p, uint16_t style, const void *logical, uint32_t bytes, struct w16prn_object *o)
{
    if (!p->entry[W16PRN_ORD_REALIZEOBJECT]) return W16PRN_E_UNSUPPORTED;
    object_delete(p, (int16_t)style, o);
    uint32_t in, size, e;
    scratch_reset(p);
    if ((e = scratch_put(p, logical, bytes, &in))) return e;
    struct pascal a = {0}; dword(&a, p->pdevice); word(&a, style); dword(&a, in); dword(&a, 0); dword(&a, p->xform.far);
    if ((e = ddi(p, W16PRN_ORD_REALIZEOBJECT, &a, &size))) return e;
    if (!size || size == 0x80000000u) return W16PRN_E_UNSUPPORTED;
    if ((e = object_alloc(p, size, o))) return e;
    a.count = 0; dword(&a, p->pdevice); word(&a, style); dword(&a, in); dword(&a, o->far); dword(&a, p->xform.far);
    uint32_t done;
    if ((e = ddi(p, W16PRN_ORD_REALIZEOBJECT, &a, &done))) { object_free(p, o); return e; }
    if (!done || done == 0x80000000u) { object_free(p, o); return W16PRN_E_UNSUPPORTED; }
    return 0;
}
uint32_t w16prn_set_font(struct w16prn *p, const struct w16prn_font *f)
{
    if (!p || !f) return 87;
    p->current_font = *f; p->font_valid = 0; return 0;
}
uint32_t w16prn_set_pen(struct w16prn *p, uint16_t style, uint16_t width, uint32_t color)
{
    if (!p) return 87;
    p->pen_style = style; p->pen_width = width; p->pen_color = color; p->pen_valid = 0; return 0;
}
uint32_t w16prn_set_brush(struct w16prn *p, uint16_t style, uint32_t color)
{
    if (!p) return 87;
    p->brush_style = style; p->brush_color = color; p->brush_valid = 0; return 0;
}
/* LOGFONT16 (50 bytes): height, width, escapement, orientation, weight, italic, underline, strikeout, charset,
 * out/clip precision, quality, pitch and family, face name[32]. A font the driver cannot realize (no device font) needs
 * GDI's own raster fonts drawn through the driver's brute functions, which this host does not provide. */
static uint32_t font_ready(struct w16prn *p)
{
    if (p->font_valid) return 0;
    uint8_t lf[50] = {0}; const struct w16prn_font *f = &p->current_font;
    put16(lf, (uint16_t)f->height); put16(lf + 2, (uint16_t)f->width); put16(lf + 8, (uint16_t)f->weight);
    lf[10] = f->italic; lf[11] = f->underline; lf[12] = f->strikeout; lf[13] = f->charset; lf[17] = f->pitch;
    for (unsigned k = 0; k < 31 && f->face[k]; k++) lf[18 + k] = (uint8_t)f->face[k];
    uint32_t e = realize(p, 3, lf, sizeof(lf), &p->font);
    if (!e) p->font_valid = 1;
    return e;
}
/* LOGPEN16 {style; POINT16 width; COLORREF} and LOGBRUSH16 {style; COLORREF; hatch} (Windows 3.1 SDK). */
static uint32_t pen_ready(struct w16prn *p)
{
    if (p->pen_valid) return 0;
    uint8_t lp[10] = {0}; put16(lp, p->pen_style); put16(lp + 2, p->pen_width); put32(lp + 6, p->pen_color);
    uint32_t e = realize(p, 1, lp, sizeof(lp), &p->pen);
    if (!e) p->pen_valid = 1;
    return e;
}
static uint32_t brush_ready(struct w16prn *p)
{
    if (p->brush_valid) return 0;
    uint8_t lb[8] = {0}; put16(lb, p->brush_style); put32(lb + 2, p->brush_color);
    uint32_t e = realize(p, 2, lb, sizeof(lb), &p->brush);
    if (!e) p->brush_valid = 1;
    return e;
}

/* ------------------------------------------------------------------ output */
/* ExtTextOut(lpDestDev, wDestXOrg, wDestYOrg, lpClipRect, lpString, wCount, lpFontInfo, lpDrawMode, lpTextXForm,
 * lpCharWidths, lpOpaqueRect, wOptions) (DDK; Wine PRTDRV_ExtTextOut pushes the same twelve). A positive count draws;
 * the answer is the extent, 0x80000000 an error. */
uint32_t w16prn_text(struct w16prn *p, int16_t x, int16_t y, const char *text, uint16_t count)
{
    if (!p || !p->host || !p->document || (!text && count)) return W16PRN_E_STATE;
    if (!count) return 0;
    if (!p->entry[W16PRN_ORD_EXTTEXTOUT]) return W16PRN_E_UNSUPPORTED;
    if (count > 0x7fffu) return 87;
    uint32_t e = font_ready(p);
    if (e) return e;
    uint32_t clip, string, mode, r;
    scratch_reset(p);
    if ((e = clip_put(p, &clip)) || (e = scratch_put(p, text, count, &string)) || (e = drawmode_put(p, &mode))) return e;
    struct pascal a = {0};
    dword(&a, p->pdevice); word(&a, (uint16_t)x); word(&a, (uint16_t)y); dword(&a, clip); dword(&a, string); word(&a, count);
    dword(&a, p->font.far); dword(&a, mode); dword(&a, p->xform.far); dword(&a, 0); dword(&a, 0); word(&a, 0);
    if ((e = ddi(p, W16PRN_ORD_EXTTEXTOUT, &a, &r))) return e;
    if (r == 0x80000000u) return W16PRN_E_OUTPUT;
    p->page_dirty = 1; return 0;
}
/* Output(lpDestDev, wStyle, wCount, lpPoints, lpPPen, lpPBrush, lpDrawMode, lpClipRect): 1 done, 0 error, -1 "GDI
 * should simulate" (DDK). GDI simulates a rectangle or ellipse the driver declines with its outline as a polyline (the
 * fill would need scanlines, OS_SCANLINES, which such a driver may decline too). */
static uint32_t output(struct w16prn *p, uint16_t style, const int16_t *points, uint16_t count, uint16_t *answer)
{
    uint32_t pts, clip, mode, r, e;
    scratch_reset(p);
    if ((e = scratch_put(p, points, (uint32_t)count * 4u, &pts)) || (e = clip_put(p, &clip)) || (e = drawmode_put(p, &mode)))
        return e;
    struct pascal a = {0};
    dword(&a, p->pdevice); word(&a, style); word(&a, count); dword(&a, pts); dword(&a, p->pen.far); dword(&a, p->brush.far);
    dword(&a, mode); dword(&a, clip);
    if ((e = ddi(p, W16PRN_ORD_OUTPUT, &a, &r))) return e;
    *answer = (uint16_t)r; return 0;
}
/* Integer cos/sin * 1024 for the 24-point ellipse outline. */
static const int16_t trig[7] = {1024, 989, 887, 724, 512, 265, 0};
uint32_t w16prn_shape(struct w16prn *p, uint16_t style, const int16_t *points, uint16_t count)
{
    if (!p || !p->host || !p->document || !points || !count) return W16PRN_E_STATE;
    if (!p->entry[W16PRN_ORD_OUTPUT]) return W16PRN_E_UNSUPPORTED;
    if (count > 8000u) return 87;
    uint32_t e = pen_ready(p);
    if (!e && style != W16PRN_OS_POLYLINE) e = brush_ready(p);
    if (e) return e;
    uint16_t answer;
    if ((e = output(p, style, points, count, &answer))) return e;
    if (answer == 0xffffu && (style == W16PRN_OS_RECTANGLE || style == W16PRN_OS_ELLIPSE) && count == 2) {
        int16_t outline[50]; unsigned n = 0;
        int16_t l = points[0], t = points[1], r = points[2], b = points[3];
        if (style == W16PRN_OS_RECTANGLE) {
            int16_t q[10] = {l, t, r, t, r, b, l, b, l, t}; for (unsigned k = 0; k < 10; k++) outline[k] = q[k]; n = 5;
        } else {
            int32_t cx = (l + r) / 2, cy = (t + b) / 2, rx = (r - l) / 2, ry = (b - t) / 2;
            for (unsigned k = 0; k <= 24; k++) {
                unsigned quadrant = (k / 6) % 4, step = k % 6;
                int32_t c = trig[step], s = trig[6 - step];
                int32_t x = quadrant == 0 ? c : quadrant == 1 ? -s : quadrant == 2 ? -c : s;
                int32_t y = quadrant == 0 ? s : quadrant == 1 ? c : quadrant == 2 ? -s : -c;
                outline[2 * n] = (int16_t)(cx + rx * x / 1024); outline[2 * n + 1] = (int16_t)(cy - ry * y / 1024); n++;
            }
        }
        if ((e = output(p, W16PRN_OS_POLYLINE, outline, (uint16_t)n, &answer))) return e;
    }
    if (answer == 0xffffu) return W16PRN_E_UNSUPPORTED;
    if (!answer) return W16PRN_E_OUTPUT;
    p->page_dirty = 1; return 0;
}
/* StretchDIBits(lpPDevice, fGet, DestX, DestY, DestXE, DestYE, SrcX, SrcY, SrcXE, SrcYE, lpBits, lpBitmapInfo,
 * lpTranslate, dwROP, lpPBrush, lpDrawMode, lpClipRect) (DDK): the answer is the number of scan lines copied, 0 an
 * error, -1 "GDI must simulate". The bitmap goes in bottom-up bands that fit the scratch segment (Windows 3.1 DIBs are
 * bottom-up; a top-down source, negative biHeight, is reordered row by row). Each band is a whole DIB of its own rows
 * stretched to its share of the destination. */
uint32_t w16prn_dib(struct w16prn *p, int16_t x, int16_t y, int16_t width, int16_t height, const uint8_t *info,
                    uint32_t info_bytes, const uint8_t *bits, uint32_t bits_bytes, uint16_t source_width,
                    uint16_t source_height)
{
    if (!p || !p->host || !p->document || !info || !bits) return W16PRN_E_STATE;
    if (info_bytes < 40 || info_bytes > 1064 || get32(info) != 40) return W16PRN_E_FORMAT;
    if (!p->entry[W16PRN_ORD_STRETCHDIBITS]) return W16PRN_E_UNSUPPORTED;
    int32_t h = (int32_t)get32(info + 8); uint32_t w = get32(info + 4); unsigned bpp = (unsigned)(info[14] | info[15] << 8);
    uint32_t rows = (uint32_t)(h < 0 ? -h : h);
    if (!w || !rows || w > 32767u || rows > 32767u || (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24) || get32(info + 16))
        return W16PRN_E_FORMAT;
    if (source_width != w || source_height != rows) return W16PRN_E_FORMAT;
    uint32_t stride = ((w * bpp + 31u) / 32u) * 4u;
    if (stride > 0x8000u || rows > bits_bytes / stride) return W16PRN_E_FORMAT;
    uint32_t room = W16PRN_SCRATCH - 512u - info_bytes, band = room / stride;
    if (!band) return W16PRN_E_FORMAT;
    for (uint32_t top = 0; top < rows;) {                 /* top: first row of the band, counted from the top */
        uint32_t n = rows - top < band ? rows - top : band, header, data, clip, mode, r, e;
        scratch_reset(p);
        if ((e = scratch_put(p, info, info_bytes, &header)) || (e = scratch_put(p, 0, n * stride, &data)) ||
            (e = clip_put(p, &clip)) || (e = drawmode_put(p, &mode))) return e;
        uint8_t *bi = scratch_at(p, header); put32(bi + 8, n); put32(bi + 20, n * stride);
        uint8_t *out = scratch_at(p, data);
        for (uint32_t k = 0; k < n; k++) {                /* out row 0 is the band's bottom row */
            uint32_t from_top = top + n - 1u - k, source = h < 0 ? from_top : rows - 1u - from_top;
            w16_copy(out + k * stride, bits + source * stride, stride);
        }
        int32_t y0 = y + (int32_t)((int32_t)top * height / (int32_t)rows), y1 = y + (int32_t)((int32_t)(top + n) * height / (int32_t)rows);
        struct pascal a = {0};
        dword(&a, p->pdevice); word(&a, 0); word(&a, (uint16_t)x); word(&a, (uint16_t)y0); word(&a, (uint16_t)width);
        word(&a, (uint16_t)(y1 - y0)); word(&a, 0); word(&a, 0); word(&a, w); word(&a, n); dword(&a, data); dword(&a, header);
        dword(&a, 0); dword(&a, 0x00cc0020u); dword(&a, p->brush.far); dword(&a, mode); dword(&a, clip);
        if ((e = ddi(p, W16PRN_ORD_STRETCHDIBITS, &a, &r))) return e;
        if ((uint16_t)r == 0xffffu) return W16PRN_E_UNSUPPORTED;
        if (!(uint16_t)r) return W16PRN_E_OUTPUT;
        top += n;
    }
    p->page_dirty = 1; return 0;
}

/* ------------------------------------------------------------------ enhanced-metafile playback */
/* Records of the EMF the CiukiOS spool holds (sdk/win32/gdi32/printing.c print_emf_page/print_text_emf and the
 * metafile recorder sdk/win32/gdi32/metafile.c), with the layouts of [MS-EMF] (EMR_HEADER 1, EMR_EOF 14, EMR_SETBKMODE
 * 18, EMR_SETTEXTCOLOR 24, EMR_SETBKCOLOR 25, EMR_MOVETOEX 27, EMR_SELECTOBJECT 37, EMR_CREATEPEN 38,
 * EMR_CREATEBRUSHINDIRECT 39, EMR_DELETEOBJECT 40, EMR_ELLIPSE 42, EMR_RECTANGLE 43, EMR_LINETO 54, EMR_STRETCHDIBITS
 * 81, EMR_EXTCREATEFONTINDIRECTW 82, EMR_EXTTEXTOUTA 83, EMR_EXTTEXTOUTW 84, EMR_POLYGON16 86, EMR_POLYLINE16 87).
 * Mapping-mode, clipping and the other state records the spool never contains are refused (W16PRN_E_FORMAT), as the
 * text-printer replay in apps/libprint/emf.c refuses them: a page is never printed partially. Logical coordinates are
 * the spool's device pixels (szlDevice), scaled to the driver's resolution (GDIINFO dpHorzRes/dpVertRes). */
#define EMF_OBJECTS 64u
struct emf_object { uint8_t kind; uint16_t style, width; uint32_t color; struct w16prn_font font; };
struct emf_state {
    int32_t device_w, device_h, last_x, last_y;
    struct emf_object objects[EMF_OBJECTS];
};
static int16_t scale(int32_t v, int32_t device, uint16_t res)
{
    if (v < -16384) v = -16384;
    if (v > 16384) v = 16384;
    int32_t r = v * (int32_t)res / device;
    return (int16_t)(r < -32767 ? -32767 : r > 32767 ? 32767 : r);
}
static int16_t sx(struct w16prn *p, const struct emf_state *s, int32_t v) { return scale(v, s->device_w, w16prn_gdiinfo(p, W16PRN_GI_HORZRES)); }
static int16_t sy(struct w16prn *p, const struct emf_state *s, int32_t v) { return scale(v, s->device_h, w16prn_gdiinfo(p, W16PRN_GI_VERTRES)); }
static uint32_t select_object(struct w16prn *p, struct emf_state *s, uint32_t index)
{
    if (index & 0x80000000u) {                     /* stock objects ([MS-EMF] StockObject) */
        switch (index & 0x7fffffffu) {
        case 0: return w16prn_set_brush(p, 0, 0xffffffu);   /* WHITE_BRUSH */
        case 4: return w16prn_set_brush(p, 0, 0);           /* BLACK_BRUSH */
        case 5: return w16prn_set_brush(p, 1, 0);           /* NULL_BRUSH (BS_NULL) */
        case 6: return w16prn_set_pen(p, 0, 1, 0xffffffu);  /* WHITE_PEN */
        case 7: return w16prn_set_pen(p, 0, 1, 0);          /* BLACK_PEN */
        case 8: return w16prn_set_pen(p, 5, 1, 0);          /* NULL_PEN (PS_NULL) */
        case 10: case 11: case 12: case 13: case 14: case 16: case 17: {
            struct w16prn_font f = {0}; f.weight = 400; f.pitch = (index & 0xff) == 10 || (index & 0xff) == 11 ? 1 : 0;
            return w16prn_set_font(p, &f);
        }
        default: return W16PRN_E_FORMAT;
        }
    }
    if (!index || index >= EMF_OBJECTS || !s->objects[index].kind) return W16PRN_E_FORMAT;
    const struct emf_object *o = &s->objects[index];
    if (o->kind == 1) return w16prn_set_pen(p, o->style, o->width, o->color);
    if (o->kind == 2) return w16prn_set_brush(p, o->style, o->color);
    return w16prn_set_font(p, &o->font);
}
static uint32_t play_page(struct w16prn *p, const uint8_t *page, uint32_t bytes)
{
    if (bytes < 88 || get32(page) != 1 || get32(page + 40) != 0x464d4520u || get32(page + 48) != bytes) return W16PRN_E_FORMAT;
    uint32_t at = get32(page + 4), records = 1, expected = get32(page + 52), e = 0;
    struct emf_state *s = 0; static struct emf_state state;   /* one playback at a time: the driver task's thread */
    s = &state; w16_zero(s, sizeof(*s));
    s->device_w = (int32_t)get32(page + 72); s->device_h = (int32_t)get32(page + 76);
    if (at < 88 || at > bytes || s->device_w <= 0 || s->device_h <= 0 || s->device_w > 65535 || s->device_h > 65535)
        return W16PRN_E_FORMAT;
    /* Every page starts from a new DC's defaults, as each page of a spooled EMF is played on a fresh DC: OPAQUE background,
     * white background, black text, BLACK_PEN, WHITE_BRUSH, the system font (Windows 3.1 SDK, CreateDC/GetStockObject). */
    p->back_mode = 2; p->back_color = 0xffffffu; p->text_color = 0;
    (void)w16prn_set_pen(p, 0, 1, 0); (void)w16prn_set_brush(p, 0, 0xffffffu);
    { struct w16prn_font system = {0}; system.weight = 700; system.pitch = 2; (void)w16prn_set_font(p, &system); }
    int ended = 0;
    while (!e && at < bytes) {
        if (p->cancel && *p->cancel) return W16PRN_E_CANCELLED;
        if (bytes - at < 8) return W16PRN_E_FORMAT;
        const uint8_t *r = page + at; uint32_t type = get32(r), size = get32(r + 4);
        if (size < 8 || (size & 3u) || size > bytes - at) return W16PRN_E_FORMAT;
        records++;
#define NEED(n) do { if (size < (n)) return W16PRN_E_FORMAT; } while (0)
        switch (type) {
        case 14: NEED(20); ended = 1; if (at + size != bytes) return W16PRN_E_FORMAT; break;
        case 18: NEED(12); p->back_mode = (uint16_t)get32(r + 8); break;
        case 24: NEED(12); p->text_color = get32(r + 8) & 0xffffffu; break;
        case 25: NEED(12); p->back_color = get32(r + 8) & 0xffffffu; break;
        case 27: NEED(16); s->last_x = (int32_t)get32(r + 8); s->last_y = (int32_t)get32(r + 12); break;
        case 54: {
            NEED(16);
            int32_t x = (int32_t)get32(r + 8), y = (int32_t)get32(r + 12);
            int16_t pts[4] = {sx(p, s, s->last_x), sy(p, s, s->last_y), sx(p, s, x), sy(p, s, y)};
            e = w16prn_shape(p, W16PRN_OS_POLYLINE, pts, 2); s->last_x = x; s->last_y = y; break;
        }
        case 37: NEED(12); e = select_object(p, s, get32(r + 8)); break;
        case 38: case 39: {
            NEED(type == 38 ? 28u : 24u);
            uint32_t index = get32(r + 8);
            if (!index || index >= EMF_OBJECTS) return W16PRN_E_FORMAT;
            struct emf_object *o = &s->objects[index]; w16_zero(o, sizeof(*o));
            o->kind = type == 38 ? 1 : 2; o->style = (uint16_t)get32(r + 12);
            if (type == 38) { o->width = (uint16_t)sx(p, s, (int32_t)get32(r + 16)); o->color = get32(r + 24) & 0xffffffu; }
            else o->color = get32(r + 16) & 0xffffffu;
            break;
        }
        case 40: { NEED(12); uint32_t index = get32(r + 8); if (index < EMF_OBJECTS) w16_zero(&s->objects[index], sizeof(s->objects[0])); break; }
        case 82: {
            NEED(12 + 92);
            uint32_t index = get32(r + 8);
            if (!index || index >= EMF_OBJECTS) return W16PRN_E_FORMAT;
            struct emf_object *o = &s->objects[index]; w16_zero(o, sizeof(*o)); o->kind = 3;
            const uint8_t *lf = r + 12; int32_t height = (int32_t)get32(lf);
            o->font.height = sy(p, s, height); o->font.width = sx(p, s, (int32_t)get32(lf + 4));
            o->font.weight = (int16_t)get32(lf + 16); o->font.italic = lf[20]; o->font.underline = lf[21];
            o->font.strikeout = lf[22]; o->font.charset = lf[23]; o->font.pitch = lf[27];
            for (unsigned k = 0; k < 31; k++) { uint16_t c = (uint16_t)(lf[28 + 2 * k] | lf[29 + 2 * k] << 8); if (!c) break; o->font.face[k] = (char)(c < 256 ? c : '?'); }
            break;
        }
        case 83: case 84: {
            NEED(76);
            uint32_t n = get32(r + 44), offset = get32(r + 48), unit = type == 84 ? 2u : 1u;
            if (offset < 76 || offset > size || n > (size - offset) / unit || n > 1024u) return W16PRN_E_FORMAT;
            char text[1024];
            for (uint32_t k = 0; k < n; k++) {
                uint32_t c = unit == 2 ? (uint32_t)(r[offset + 2 * k] | r[offset + 2 * k + 1] << 8) : r[offset + k];
                text[k] = (char)(c < 256 ? c : '?');
            }
            e = w16prn_text(p, sx(p, s, (int32_t)get32(r + 36)), sy(p, s, (int32_t)get32(r + 40)), text, (uint16_t)n);
            break;
        }
        case 42: case 43: {
            NEED(24);
            int16_t box[4] = {sx(p, s, (int32_t)get32(r + 8)), sy(p, s, (int32_t)get32(r + 12)),
                              sx(p, s, (int32_t)get32(r + 16)), sy(p, s, (int32_t)get32(r + 20))};
            e = w16prn_shape(p, type == 43 ? W16PRN_OS_RECTANGLE : W16PRN_OS_ELLIPSE, box, 2); break;
        }
        case 86: case 87: {
            NEED(28);
            uint32_t n = get32(r + 24);
            if (!n || n > 2000u || n > (size - 28u) / 4u) return W16PRN_E_FORMAT;
            static int16_t pts[4000];
            for (uint32_t k = 0; k < n; k++) {
                pts[2 * k] = sx(p, s, (int16_t)(r[28 + 4 * k] | r[29 + 4 * k] << 8));
                pts[2 * k + 1] = sy(p, s, (int16_t)(r[30 + 4 * k] | r[31 + 4 * k] << 8));
            }
            e = w16prn_shape(p, type == 87 ? W16PRN_OS_POLYLINE : W16PRN_OS_ALTPOLYGON, pts, (uint16_t)n); break;
        }
        case 81: {
            NEED(80);
            uint32_t bmi = get32(r + 48), bmi_bytes = get32(r + 52), bits = get32(r + 56), bits_bytes = get32(r + 60);
            if (get32(r + 64) || get32(r + 68) != 0x00cc0020u || bmi > size || bmi_bytes > size - bmi ||
                bits > size || bits_bytes > size - bits || get32(r + 32) || get32(r + 36)) return W16PRN_E_FORMAT;
            int32_t x = (int32_t)get32(r + 24), y = (int32_t)get32(r + 28), w = (int32_t)get32(r + 72), h = (int32_t)get32(r + 76);
            int16_t dx = sx(p, s, x), dy = sy(p, s, y), dw = (int16_t)(sx(p, s, x + w) - dx), dh = (int16_t)(sy(p, s, y + h) - dy);
            e = w16prn_dib(p, dx, dy, dw, dh, r + bmi, bmi_bytes, r + bits, bits_bytes, (uint16_t)get32(r + 40),
                           (uint16_t)get32(r + 44));
            break;
        }
        default: return W16PRN_E_FORMAT;
        }
#undef NEED
        at += size;
        if (ended) break;
    }
    if (e) return e;
    return ended && records == expected ? 0 : W16PRN_E_FORMAT;
}
uint32_t w16prn_print_emf(struct w16prn *p, const char *title, const uint8_t *emf, uint32_t bytes)
{
    if (!p || !p->host || !emf || bytes < 88) return 87;
    /* The whole spool file is checked before the job opens: a damaged file prints nothing. */
    for (uint32_t at = 0; at < bytes;) {
        if (bytes - at < 88 || get32(emf + at) != 1 || get32(emf + at + 40) != 0x464d4520u) return W16PRN_E_FORMAT;
        uint32_t n = get32(emf + at + 48);
        if (n < 88 || n > bytes - at) return W16PRN_E_FORMAT;
        at += n;
    }
    uint32_t e = w16prn_start_doc(p, title);
    if (e) return e;
    for (uint32_t at = 0; !e && at < bytes;) {
        uint32_t n = get32(emf + at + 48);
        e = play_page(p, emf + at, n);
        if (!e) e = w16prn_new_frame(p);
        at += n;
    }
    if (e) { if (p->document && !p->host->dying) (void)w16prn_abort_doc(p); return e; }
    return w16prn_end_doc(p);
}
