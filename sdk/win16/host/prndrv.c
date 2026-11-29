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
    if (p->bands && p->mode == 2) for (unsigned k = 0; k < 4; k++) put16(r + 2 * k, (uint16_t)p->band[k]);   /* the band */
    return scratch_put(p, r, sizeof(r), far);
}
/* fx-pointprint c29: GDI's records in the host: the printer DC QueryAbort answers for, the raster fonts it realized. */
static void dc_register(struct w16prn *p)
{
    struct w16_host *h = p->host; int free_slot = -1;
    for (unsigned k = 0; k < W16_PRINT_DCS; k++) {
        if (h->print_dcs[k].used && h->print_dcs[k].dc == p->dc) { h->print_dcs[k].cancel = p->cancel; h->print_dcs[k].printer = p; return; }
        if (!h->print_dcs[k].used && free_slot < 0) free_slot = (int)k;
    }
    if (free_slot >= 0) { h->print_dcs[free_slot].used = 1; h->print_dcs[free_slot].dc = p->dc; h->print_dcs[free_slot].cancel = p->cancel; h->print_dcs[free_slot].printer = p; }
}
static void dc_unregister(struct w16prn *p)
{
    for (unsigned k = 0; k < W16_PRINT_DCS; k++) if (p->host->print_dcs[k].used && p->host->print_dcs[k].dc == p->dc) p->host->print_dcs[k].used = 0;
}
static void gdi_font_free(struct w16prn *p)
{
    struct w16_host *h = p->host;
    if (!p->font_gdi) return;
    w16_tt_release(h, (uint16_t)(p->font.far >> 16));                         /* c30: a TrueType engine font */
    for (unsigned k = 0; k < W16_PRINT_FONTS; k++)
        if (h->print_fonts[k].used && h->print_fonts[k].selector == (uint16_t)(p->font.far >> 16)) h->print_fonts[k].used = 0;
    object_free(p, &p->font); p->font_gdi = 0; p->font_valid = 0;
}
static void unload(struct w16prn *p)
{
    struct w16_host *h = p->host;
    if (p->dc) dc_unregister(p);
    gdi_font_free(p);
    object_free(p, &p->font); object_free(p, &p->pen); object_free(p, &p->brush); object_free(p, &p->xform); object_free(p, &p->devmode);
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
{ return w16prn_open_ex(p, h, task, driver_path, device, port, 0, 0); }
/* dmDeviceName (32 bytes, NUL-terminated within them) names `device` (DDK, LPDEVMODE). */
static int same_device(const uint8_t *dm, const char *device)
{
    unsigned k = 0;
    for (; k < 32 && dm[k]; k++) if (dm[k] != (uint8_t)device[k]) return 0;
    return k < 32 && device[k] == 0;
}
static uint32_t extdevicemode(struct w16prn *p, uint16_t hwnd, uint16_t mode, const uint8_t *in, uint32_t in_bytes, uint32_t out,
                              int16_t *answer)
{
    uint32_t type, output, input = 0, r, e;
    if ((e = string_put(p, p->device, &type)) || (e = string_put(p, p->port, &output))) return e;
    if (in && in_bytes && (e = scratch_put(p, in, in_bytes, &input))) return e;
    struct pascal a = {0};
    word(&a, hwnd); word(&a, p->instance); dword(&a, out); dword(&a, type); dword(&a, output); dword(&a, input); dword(&a, 0); word(&a, mode);
    if ((e = ddi(p, W16PRN_ORD_EXTDEVICEMODE, &a, &r))) return e;
    *answer = (int16_t)(r & 0xffffu); return 0;
}
/* The DEVMODE Enable receives (w16prn_open_ex): the driver's own through ExtDeviceMode(DM_COPY | DM_MODIFY), else the
 * caller's. A refused merge leaves the driver's defaults (lpData NULL), as a DC created without a DEVMODE. */
static uint32_t devmode_ready(struct w16prn *p, const uint8_t *in, uint32_t in_bytes, uint32_t *data)
{
    *data = 0;
    if (in && (in_bytes < W16PRN_DEVMODE_BYTES || in_bytes > 0x2000u)) return 87;
    if (p->entry[W16PRN_ORD_EXTDEVICEMODE]) {
        int16_t size = 0, answer = 0; uint32_t e;
        scratch_reset(p);
        if ((e = extdevicemode(p, 0, 0, 0, 0, 0, &size))) return e;
        if (size < (int16_t)W16PRN_DEVMODE_BYTES || size > 0x2000) return 0;
        if ((e = object_alloc(p, (uint32_t)size, &p->devmode))) return e;
        scratch_reset(p);
        if ((e = extdevicemode(p, 0, (uint16_t)(W16PRN_DM_COPY | (in ? W16PRN_DM_MODIFY : 0)), in, in_bytes, p->devmode.far, &answer))) return e;
        if (answer != 1) { object_free(p, &p->devmode); return 0; }   /* IDOK */
        *data = p->devmode.far; return 0;
    }
    if (!in) return 0;
    uint32_t e = object_alloc(p, in_bytes, &p->devmode);
    if (e) return e;
    w16_copy(block_bytes(p, p->devmode.handle, 0), in, in_bytes); *data = p->devmode.far; return 0;
}
/* The driver module loaded on the task with its DDI entries and GDI's scratch block, before any Enable (the part of CreateDC
 * that ExtDeviceMode/DeviceCapabilities also need: Windows calls them on the loaded driver without a DC). */
static uint32_t load_driver(struct w16prn *p, struct w16_host *h, unsigned task, const char *driver_path, const char *device,
                            const char *port)
{
    if (!p || !h || !driver_path || !device) return 87;
    w16_zero((void *)p, sizeof(*p)); p->host = h; p->task = task; p->slot = W16_MODULES_MAX;
    p->text_color = 0; p->back_color = 0xffffffu; p->back_mode = 1; p->pen_color = 0; p->brush_color = 0xffffffu;
    uint32_t e = w16_host_load_library(h, task, driver_path, &p->slot);
    if (e) { p->slot = W16_MODULES_MAX; return e; }
    static const uint8_t ordinals[] = {W16PRN_ORD_BITBLT, W16PRN_ORD_COLORINFO, W16PRN_ORD_CONTROL, W16PRN_ORD_DISABLE, W16PRN_ORD_ENABLE,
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
    { unsigned k = 0; for (; device[k] && k + 1 < sizeof(p->device); k++) p->device[k] = device[k]; p->device[k] = 0;
      k = 0; for (; port && port[k] && k + 1 < sizeof(p->port); k++) p->port[k] = port[k]; p->port[k] = 0; }
    { const struct w16_module *m = &h->loader.modules[p->slot]; p->instance = m->dgroup ? m->instance[0] : m->handle; }
    return 0;
}
uint32_t w16prn_open_ex(struct w16prn *p, struct w16_host *h, unsigned task, const char *driver_path, const char *device,
                        const char *port, const uint8_t *devmode, uint32_t devmode_bytes)
{
    uint32_t e = load_driver(p, h, task, driver_path, device, port);
    if (e) return e;
    uint32_t info, type, output, result, data;
    if ((e = devmode_ready(p, devmode, devmode_bytes, &data))) { unload(p); return e; }
    scratch_reset(p);
    if ((e = scratch_put(p, 0, 128, &info)) || (e = string_put(p, device, &type)) || (e = string_put(p, port, &output))) {
        unload(p); return e;
    }
    struct pascal a = {0};
    dword(&a, info); word(&a, 1); dword(&a, type); dword(&a, output); dword(&a, data);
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
    a.count = 0; dword(&a, p->pdevice); word(&a, 0); dword(&a, type); dword(&a, output); dword(&a, data);
    if ((e = ddi(p, W16PRN_ORD_ENABLE, &a, &result))) { unload(p); return e; }
    pdevice = block_bytes(p, p->pdevice_handle, 0);
    if (!(result & 0xffffu) || !(pdevice[0] | pdevice[1])) {
        /* Enabled without a valid PDEVICE: Disable it before it goes. */
        if (result & 0xffffu) { a.count = 0; dword(&a, p->pdevice); (void)ddi(p, W16PRN_ORD_DISABLE, &a, &result); }
        unload(p); return W16PRN_E_ENABLE;
    }
    if ((e = object_alloc(p, 32, &p->xform))) { a.count = 0; dword(&a, p->pdevice); (void)ddi(p, W16PRN_ORD_DISABLE, &a, &result); unload(p); return e; }
    p->dc = p->pdevice_handle;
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
        gdi_font_free(p);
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
    /* SETABORTPROC (DDK): lpInData points to the device-context handle the driver passes to OpenJob and QueryAbort; GDI
     * answers QueryAbort from the job's cancellation (dc_register). A driver without the escape answers 0. */
    dc_register(p);
    { uint8_t hdc[2]; put16(hdc, p->dc); uint32_t in; scratch_reset(p);
      if ((e = scratch_put(p, hdc, 2, &in)) || (e = control(p, W16PRN_SETABORTPROC, in, 0, &answer))) return e; }
    if ((e = w16prn_query_escape(p, W16PRN_BANDINFO, &answer))) return e;
    p->bandinfo = answer > 0; p->bands = 0;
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
    /* fx-pointprint c32: for OBJ_BRUSH lpTextXForm "is a POINT structure containing the x- and y-coordinates ... on which to
     * align the start of the brush's pattern" (Windows 95 DDK, DIB_RealizeObjectExt; Windows 3.1 DDK, RealizeObject): the
     * brush origin by value, (0, 0) for the device origin as GDI's default. It was the TEXTXFORM's far pointer (UNIDRV read
     * its selector as the origin's y and moved its HP-GL/2 fill anchor). */
    uint32_t xform = style == 2 ? 0u : p->xform.far;
    struct pascal a = {0}; dword(&a, p->pdevice); word(&a, style); dword(&a, in); dword(&a, 0); dword(&a, xform);
    if ((e = ddi(p, W16PRN_ORD_REALIZEOBJECT, &a, &size))) return e;
    /* fx-pointprint c31: the answer is AX. Windows 98 SE's PSCRIPT.DRV leaves DX undefined (its font size query answered
     * 0x026E00DA for a 218-byte font): a physical object is one segment, and GDI reads the size from AX. */
    size &= 0xffffu;
    if (!size) return W16PRN_E_UNSUPPORTED;
    if ((e = object_alloc(p, size, o))) return e;
    a.count = 0; dword(&a, p->pdevice); word(&a, style); dword(&a, in); dword(&a, o->far); dword(&a, xform);
    uint32_t done;
    if ((e = ddi(p, W16PRN_ORD_REALIZEOBJECT, &a, &done))) { object_free(p, o); return e; }
    if (!(done & 0xffffu)) { object_free(p, o); return W16PRN_E_UNSUPPORTED; }   /* AX, as above */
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
    p->brush_style = style; p->brush_color = color; p->brush_hatch = 0; p->brush_valid = 0; return 0;
}
void w16prn_set_faces(struct w16prn *p, const struct w16prn_face faces[W16PRN_FACES])
{
    if (!p) return;
    for (unsigned k = 0; k < W16PRN_FACES; k++) p->faces[k] = faces ? faces[k] : (struct w16prn_face){0, 0};
}
static int contains(const char *s, const char *word)
{
    for (; *s; s++) {
        unsigned k = 0;
        while (word[k] && s[k] && (s[k] | 32) == (word[k] | 32)) k++;
        if (!word[k]) return 1;
    }
    return 0;
}
/* GDI's raster font for a logical font the driver does not realize (its RealizeObject answered 0: DDK, "RealizeObject",
 * "FONTINFO"): the CiukiOS face nearest the logical font (fixed pitch or a typewriter face: the fixed face; FF_ROMAN or a
 * serif face: the serif face; otherwise the sans face), scaled by the integer factor nearest the requested size (a negative
 * height is the character height, a positive one the cell height, 0 ten points at dpLogPixelsY), in the FONTINFO layout the
 * driver's RC_BIGFONT asks for; a Windows 2.x layout must fit 64 KiB, a Windows 3.x one is kept under 1 MiB, the scale
 * shrinking until it does. The block is registered for the brute functions (brute.c font_of). */
/* fx-pointprint c30: GDI's TEXTXFORM for a font it realized (DDK, TEXTXFORM, packed: txfHeight 0, txfWidth 2, txfEscapement 4,
 * txfOrientation 6, txfWeight 8, txfItalic 10, txfUnderline 11, txfStrikeOut 12, txfOutPrecision 13, txfClipPrecision 14,
 * txfAccelerator 15, txfOverhang 17). The driver "should check the bitwise difference between the txfAccelerator member and
 * the dpText member to determine what abilities it should simulate. If the driver can not carry out the modifications, GDI
 * is responsible" (DDAG TEXTXFORM): a CiukiOS raster face has no italic style, so an italic logical font asks for TC_IA_ABLE
 * (0x0400) and GDI's text functions shear the glyphs (brute.c text). The overhang of GDI's simulated italic is "the amount
 * the top of the font is sheared past the bottom" (Microsoft, TEXTMETRIC tmOverhang): one pixel per two rows from the
 * bottom of the cell ("Drawing Text from Different Fonts on the Same Line"), (height - 1) / 2. */
static void gdi_xform(struct w16prn *p, const uint8_t *head, int simulate_italic)
{
    uint8_t *x = block_bytes(p, p->xform.handle, 0);
    if (!x) return;
    const struct w16prn_font *f = &p->current_font;
    uint32_t height = (uint32_t)(head[22] | head[23] << 8);
    w16_zero(x, 19);
    put16(x, height); put16(x + 2, (uint32_t)(head[25] | head[26] << 8)); put16(x + 8, (uint32_t)(head[17] | head[18] << 8));
    x[10] = f->italic ? 1 : 0; x[11] = f->underline ? 1 : 0; x[12] = f->strikeout ? 1 : 0; x[13] = 2; x[14] = 2;   /* OUT/CLIP_CHARACTER_PRECIS */
    put16(x + 15, (simulate_italic ? 0x0400u : 0) | (f->underline ? 0x0800u : 0) | (f->strikeout ? 0x1000u : 0));
    put16(x + 17, simulate_italic && height ? (height - 1u) / 2u : 0);
}
/* fx-pointprint c30: "print TrueType as graphics" (DDAG "printfonts": for a DT_RASPRINTER driver that supports raster fonts
 * GDI generates "a raster font from the TrueType outlines"): the logical font is realized by GDI's TrueType engine
 * (ttengine.c, the CiukiOS TrueType faces behind Arial, Times New Roman and Courier New) in the FONTINFO layout the driver
 * reads; 0 done, W16PRN_E_UNSUPPORTED when the engine cannot (no rasterizer, a font too large for a Windows 2.x FONTINFO),
 * after which the CiukiOS raster faces serve as before. */
static uint32_t tt_font(struct w16prn *p, int big)
{
    const struct w16prn_font *f = &p->current_font;
    uint8_t lf[50] = {0};
    uint32_t logy = w16prn_gdiinfo(p, W16PRN_GI_LOGPIXELSY);
    int16_t height = f->height ? f->height : (int16_t)-(int32_t)((logy ? logy : 300u) * 10u / 72u);
    put16(lf, (uint16_t)height); put16(lf + 2, (uint16_t)f->width); put16(lf + 8, (uint16_t)f->weight);
    lf[10] = f->italic; lf[11] = f->underline; lf[12] = f->strikeout; lf[13] = f->charset; lf[17] = f->pitch;
    lf[14] = f->out_precision; lf[15] = f->clip_precision; lf[16] = f->quality;     /* c33 */
    for (unsigned k = 0; k < 31 && f->face[k]; k++) lf[18 + k] = (uint8_t)f->face[k];
    struct w16_host *h = p->host; uint32_t size = 0, ok = 0, e;
    if ((e = w16_tt_realize(h, lf, 0, 0, big, &size)) || !size) return e ? e : W16PRN_E_UNSUPPORTED;
    if ((e = w16_global_alloc(&h->globals, 0, size, h->tasks[p->task].handle, &p->font.handle))) { p->font.handle = 0; return e; }
    p->font.far = far_of(p->font.handle); p->font.bytes = size;
    if ((e = w16_tt_realize(h, lf, p->xform.far, p->font.far, big, &ok)) || !ok) { object_free(p, &p->font); return e ? e : W16PRN_E_UNSUPPORTED; }
    p->font_gdi = 1; return 0;
}
static uint32_t gdi_font(struct w16prn *p)
{
    const struct w16prn_font *f = &p->current_font;
    {
        int big = (w16prn_gdiinfo(p, W16PRN_GI_RASTER) & W16PRN_RC_BIGFONT) != 0;
        uint32_t e = tt_font(p, big);
        if (e != W16PRN_E_UNSUPPORTED) return e;
    }
    unsigned face = (f->pitch & 3u) == 1u || contains(f->face, "courier") || contains(f->face, "mono") || contains(f->face, "consol") ||
                    contains(f->face, "typewriter") || (f->pitch & 0xf0u) == 0x30u ? W16PRN_FACE_FIXED :
                    (f->pitch & 0xf0u) == 0x10u || contains(f->face, "times") || contains(f->face, "serif") || contains(f->face, "roman")
                    ? W16PRN_FACE_SERIF : W16PRN_FACE_SANS;
    if (!p->faces[face].bytes) face = W16PRN_FACE_SANS;
    const struct w16prn_face *source = &p->faces[face];
    if (!source->bytes) return W16PRN_E_UNSUPPORTED;
    uint32_t logy = w16prn_gdiinfo(p, W16PRN_GI_LOGPIXELSY), em = f->height < 0 ? (uint32_t)-f->height : (uint32_t)f->height * 13u / 16u;
    if (!em) em = (logy ? logy : 300u) * 10u / 72u;
    unsigned scale = (unsigned)((em + 6u) / 13u); if (!scale) scale = 1; if (scale > 64) scale = 64;
    int big = (w16prn_gdiinfo(p, W16PRN_GI_RASTER) & W16PRN_RC_BIGFONT) != 0, bold = f->weight >= 600;
    uint32_t bytes = 0, limit = big ? 0x100000u : 0xfff0u, e;
    for (;; scale--) {
        if ((e = w16_gdi_font_build(source->bytes, source->size, bold, scale, big, w16prn_gdiinfo(p, W16PRN_GI_LOGPIXELSY),
                                    w16prn_gdiinfo(p, W16PRN_GI_LOGPIXELSX), (uint8_t)(f->pitch & 0xf0u), 0, 0, 0, &bytes))) return e;
        if (bytes <= limit || scale == 1) break;
    }
    if (bytes > limit) return W16PRN_E_UNSUPPORTED;
    struct w16_host *h = p->host; int slot = -1;
    for (unsigned k = 0; k < W16_PRINT_FONTS; k++) if (!h->print_fonts[k].used) { slot = (int)k; break; }
    if (slot < 0) return 8;
    if ((e = w16_global_alloc(&h->globals, 0, bytes, h->tasks[p->task].handle, &p->font.handle))) { p->font.handle = 0; return e; }
    uint32_t n; uint8_t *at = block_bytes(p, p->font.handle, &n);
    p->font.far = far_of(p->font.handle); p->font.bytes = bytes;
    if (!at || n < bytes) { object_free(p, &p->font); return 8; }
    if ((e = w16_gdi_font_build(source->bytes, source->size, bold, scale, big, w16prn_gdiinfo(p, W16PRN_GI_LOGPIXELSY),
                                w16prn_gdiinfo(p, W16PRN_GI_LOGPIXELSX), (uint8_t)(f->pitch & 0xf0u), at, n, p->font.far, &bytes))) {
        object_free(p, &p->font); return e;
    }
    at[14] = 0; at[15] = f->underline ? 1 : 0; at[16] = f->strikeout ? 1 : 0;   /* dfItalic 0: the face has no italic */
    gdi_xform(p, at, f->italic != 0);                                         /* c30: italic simulated through TEXTXFORM */
    h->print_fonts[slot].used = 1; h->print_fonts[slot].selector = (uint16_t)(p->font.far >> 16); h->print_fonts[slot].big = (uint8_t)big;
    p->font_gdi = 1; return 0;
}
/* LOGFONT16 (50 bytes): height, width, escapement, orientation, weight, italic, underline, strikeout, charset,
 * out/clip precision, quality, pitch and family, face name[32]. The driver realizes it as a device font, or answers 0 and
 * GDI provides its raster font (gdi_font), which the driver's ExtTextOut then receives ("whether realized by the device
 * or provided by GDI", DDK GDIINFO dpText). */
void w16prn_logfont16(const struct w16prn *p, uint8_t lf[50])
{
    const struct w16prn_font *f = &p->current_font;
    w16_zero(lf, 50);
    put16(lf, (uint16_t)f->height); put16(lf + 2, (uint16_t)f->width); put16(lf + 8, (uint16_t)f->weight);
    lf[10] = f->italic; lf[11] = f->underline; lf[12] = f->strikeout; lf[13] = f->charset; lf[17] = f->pitch;
    lf[14] = f->out_precision; lf[15] = f->clip_precision; lf[16] = f->quality;     /* c33 */
    for (unsigned k = 0; k < 31 && f->face[k]; k++) lf[18 + k] = (uint8_t)f->face[k];
}
static uint32_t font_ready(struct w16prn *p)
{
    if (p->font_valid) return 0;
    gdi_font_free(p);
    uint8_t lf[50]; w16prn_logfont16(p, lf);
    uint32_t e = realize(p, 3, lf, sizeof(lf), &p->font);
    if (e == W16PRN_E_UNSUPPORTED) e = gdi_font(p);
    if (!e) p->font_valid = 1;
    return e;
}
/* The realized font's cell: FONTINFO dfAscent (8) and dfPixHeight (22), which a device font realizes too (DDK, FONTINFO:
 * "the physical object must contain dfType through dfFace"). */
static void font_cell(struct w16prn *p, int16_t *ascent, int16_t *height)
{
    uint32_t n; const uint8_t *f = p->font.handle ? block_bytes(p, p->font.handle, &n) : 0;
    *ascent = f && n >= 24 ? (int16_t)(f[8] | f[9] << 8) : 0; *height = f && n >= 24 ? (int16_t)(f[22] | f[23] << 8) : 0;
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
/* fx-pointprint c32: the DDK's LBRUSH {lbStyle, lbColor, lbHatch, lbBkColor}: the hatch of the brush and the DC's background
 * colour, which a hatched brush is realized with (Windows 95 DDK, DIB_Brush dpxBgColor; a hatched brush is realized again
 * when the background colour changes). */
static uint32_t brush_ready(struct w16prn *p)
{
    if (p->brush_valid) return 0;
    uint8_t lb[12] = {0}; put16(lb, p->brush_style); put32(lb + 2, p->brush_color); put16(lb + 6, p->brush_hatch); put32(lb + 8, p->back_color);
    uint32_t e = realize(p, 2, lb, sizeof(lb), &p->brush);
    if (!e) p->brush_valid = 1;
    return e;
}

/* ------------------------------------------------------------------ output */
/* ExtTextOut(lpDestDev, wDestXOrg, wDestYOrg, lpClipRect, lpString, wCount, lpFontInfo, lpDrawMode, lpTextXForm,
 * lpCharWidths, lpOpaqueRect, wOptions) (DDK; Wine PRTDRV_ExtTextOut pushes the same twelve). A positive count draws;
 * the answer is the extent, 0x80000000 an error. */
/* One ExtTextOut; measure: a negative count (the extent only). *extent is the answer's width. */
/* fx-pointprint c34: the driver's realized font is an engine font in the glyph form: its FONTINFO's dfType low byte has 3 and
 * 20h and byte 33h bit 2 (Windows 98 SE GDI.EXE segment 5 1C6Bh-1C7Ah; ttengine.c engine_font). */
static int glyph_form(struct w16prn *p)
{
    uint32_t n; const uint8_t *f = p->font.handle ? block_bytes(p, p->font.handle, &n) : 0;
    return f && n > 0x33 && (f[0] & 0x23u) == 0x23u && (f[0x33] & 4u);
}
static uint8_t glyph_words[2048];
static uint32_t text_out(struct w16prn *p, int16_t x, int16_t y, const char *text, uint16_t count, int measure, uint16_t *extent)
{
    uint32_t e = font_ready(p);
    if (e) return e;
    uint32_t clip, string, mode, r;
    /* c34: GDI's text output to a C1_GLYPH_INDEX driver whose font is in the glyph form: the characters become the font's
     * glyph indices and the options ETO_GLYPH_INDEX (10h), as Windows 98 SE's GDI.EXE converts the string (segment 5 1C0Dh:
     * the engine's character-to-glyph table, DX = 10h back to the caller); the count is unchanged. */
    const void *chars = text; uint32_t bytes = count; uint16_t options = 0;
    if ((w16prn_gdiinfo(p, W16PRN_GI_CAPS1) & W16PRN_C1_GLYPH_INDEX) && count <= sizeof(glyph_words) / 2u && glyph_form(p)) {
        uint8_t lf[50]; w16prn_logfont16(p, lf);
        if (!w16_tt_text_glyphs(p->host, lf, (const uint8_t *)text, count, glyph_words)) { chars = glyph_words; bytes = 2u * count; options = 0x10; }
    }
    scratch_reset(p);
    if ((e = clip_put(p, &clip)) || (e = scratch_put(p, chars, bytes, &string)) || (e = drawmode_put(p, &mode))) return e;
    struct pascal a = {0};
    dword(&a, p->pdevice); word(&a, (uint16_t)x); word(&a, (uint16_t)y); dword(&a, clip); dword(&a, string);
    word(&a, measure ? (uint16_t)-(int16_t)count : count);
    dword(&a, p->font.far); dword(&a, mode); dword(&a, p->xform.far); dword(&a, 0); dword(&a, 0); word(&a, options);
    if ((e = ddi(p, W16PRN_ORD_EXTTEXTOUT, &a, &r))) return e;
    if (r == 0x80000000u) return W16PRN_E_OUTPUT;
    if (extent) *extent = (uint16_t)r;
    if (!measure) p->page_dirty = 1;
    return 0;
}
/* fx-pointprint c29: a banding playback scans each page first (mode 1: what it holds, for BANDINFO) and then plays it once
 * per band (mode 2), each record only into the bands the driver asked for it (BANDINFO fText/fGraphics). */
static void scan_graphics(struct w16prn *p, int16_t l, int16_t t, int16_t r, int16_t b)
{
    if (!p->scan_graphics) { p->bounds[0] = l; p->bounds[1] = t; p->bounds[2] = r; p->bounds[3] = b; }
    else { if (l < p->bounds[0]) p->bounds[0] = l; if (t < p->bounds[1]) p->bounds[1] = t; if (r > p->bounds[2]) p->bounds[2] = r; if (b > p->bounds[3]) p->bounds[3] = b; }
    p->scan_graphics = 1;
}
uint32_t w16prn_text(struct w16prn *p, int16_t x, int16_t y, const char *text, uint16_t count)
{
    if (!p || !p->host || !p->document || (!text && count)) return W16PRN_E_STATE;
    if (!count) return 0;
    if (!p->entry[W16PRN_ORD_EXTTEXTOUT]) return W16PRN_E_UNSUPPORTED;
    if (count > 0x7fffu) return 87;
    if (p->mode == 1) { p->scan_text = 1; return 0; }
    if (p->mode == 2 && !p->band_text) return 0;
    return text_out(p, x, y, text, count, 0, 0);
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
    if (p->mode == 1) {
        int16_t l = 32767, t = 32767, r = -32768, b = -32768;
        for (unsigned k = 0; k < count; k++) {
            if (points[2 * k] < l) l = points[2 * k];
            if (points[2 * k] > r) r = points[2 * k];
            if (points[2 * k + 1] < t) t = points[2 * k + 1];
            if (points[2 * k + 1] > b) b = points[2 * k + 1];
        }
        scan_graphics(p, l, t, (int16_t)(r < 32767 ? r + 1 : r), (int16_t)(b < 32767 ? b + 1 : b)); return 0;
    }
    if (p->mode == 2 && !p->band_graphics) return 0;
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
/* GDI's simulation of StretchDIBits for a driver that does not do it (no export, or -1 on the first band) but has
 * RC_BITBLT: the DIB is stretched to the destination and converted to monochrome (white when the colour's weighted
 * average is 128 or more: DDK, "Brute Functions"), in strips that fit the scratch segment, each strip a memory BITMAP
 * (DDK, PBITMAP: bmType 0, rows 16-bit aligned, bmlpPDevice the PDEVICE) given to the driver's BitBlt(lpDestDev, DestX,
 * DestY, lpSrcDev, SrcX, SrcY, XExt, YExt, Rop3 SRCCOPY, lpPBrush, lpDrawMode); 0 is an error. */
static uint32_t source_white(const uint8_t *info, uint32_t info_bytes, const uint8_t *row, uint32_t x, unsigned bpp)
{
    uint32_t rgb;
    if (bpp == 24) rgb = (uint32_t)row[3 * x + 2] | (uint32_t)row[3 * x + 1] << 8 | (uint32_t)row[3 * x] << 16;
    else {
        unsigned index = bpp == 8 ? row[x] : bpp == 4 ? (row[x / 2] >> (x & 1 ? 0 : 4)) & 15u : (row[x / 8] >> (7 - x % 8)) & 1u;
        if (40u + 4u * index + 3u >= info_bytes) return index != 0;
        const uint8_t *q = info + 40 + 4 * index; rgb = (uint32_t)q[2] | (uint32_t)q[1] << 8 | (uint32_t)q[0] << 16;
    }
    return ((rgb & 255u) * 299u + (rgb >> 8 & 255u) * 587u + (rgb >> 16 & 255u) * 114u) / 1000u >= 128u;
}
static uint32_t dib_bitblt(struct w16prn *p, int16_t x, int16_t y, int16_t width, int16_t height, const uint8_t *info,
                           uint32_t info_bytes, const uint8_t *bits, uint32_t w, uint32_t rows, int top_down, unsigned bpp,
                           uint32_t stride)
{
    if (!(w16prn_gdiinfo(p, W16PRN_GI_RASTER) & W16PRN_RC_BITBLT) || !p->entry[W16PRN_ORD_BITBLT]) return W16PRN_E_UNSUPPORTED;
    if (width <= 0 || height <= 0) return W16PRN_E_FORMAT;
    uint32_t dw = (uint32_t)width, dh = (uint32_t)height, rowbytes = (dw + 15u) / 16u * 2u, room = W16PRN_SCRATCH - 1024u;
    if (rowbytes > room) return W16PRN_E_FORMAT;
    uint32_t e = brush_ready(p), first = 0, last = dh;
    if (e) return e;
    if (p->mode == 2) {                                   /* BitBlt has no clip rectangle: only the band's rows are sent */
        int32_t t = p->band[1] - y, b = p->band[3] - y;
        first = t > 0 ? (uint32_t)t : 0; last = b < 0 ? 0 : (uint32_t)b < dh ? (uint32_t)b : dh;
    }
    for (uint32_t top = first; top < last;) {
        uint32_t n = last - top < room / rowbytes ? last - top : room / rowbytes, bitmap, data, mode, r;
        scratch_reset(p);
        if ((e = scratch_put(p, 0, 32, &bitmap)) || (e = scratch_put(p, 0, n * rowbytes, &data)) || (e = drawmode_put(p, &mode))) return e;
        uint8_t *bm = scratch_at(p, bitmap), *out = scratch_at(p, data);
        put16(bm + 2, dw); put16(bm + 4, n); put16(bm + 6, rowbytes); bm[8] = 1; bm[9] = 1; put32(bm + 10, data);
        put32(bm + 14, n * rowbytes); put32(bm + 18, p->pdevice);
        for (uint32_t k = 0; k < n; k++) {
            uint32_t sy = (top + k) * rows / dh, source = top_down ? sy : rows - 1u - sy;
            const uint8_t *row = bits + source * stride; uint8_t *o = out + k * rowbytes;
            for (uint32_t dx = 0; dx < dw; dx++) if (source_white(info, info_bytes, row, dx * w / dw, bpp)) o[dx / 8] |= (uint8_t)(0x80u >> (dx % 8));
        }
        struct pascal a = {0};
        dword(&a, p->pdevice); word(&a, (uint16_t)x); word(&a, (uint16_t)(y + (int32_t)top)); dword(&a, bitmap); word(&a, 0); word(&a, 0);
        word(&a, dw); word(&a, n); dword(&a, 0x00cc0020u); dword(&a, p->brush.far); dword(&a, mode);
        if ((e = ddi(p, W16PRN_ORD_BITBLT, &a, &r))) return e;
        if (!(uint16_t)r) return W16PRN_E_OUTPUT;
        top += n;
    }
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
    int32_t h = (int32_t)get32(info + 8); uint32_t w = get32(info + 4); unsigned bpp = (unsigned)(info[14] | info[15] << 8);
    uint32_t rows = (uint32_t)(h < 0 ? -h : h);
    if (!w || !rows || w > 32767u || rows > 32767u || (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24) || get32(info + 16))
        return W16PRN_E_FORMAT;
    if (source_width != w || source_height != rows) return W16PRN_E_FORMAT;
    uint32_t stride = ((w * bpp + 31u) / 32u) * 4u;
    if (stride > 0x8000u || rows > bits_bytes / stride) return W16PRN_E_FORMAT;
    if (p->mode == 1) { scan_graphics(p, x, y, (int16_t)(x + width), (int16_t)(y + height)); return 0; }
    if (p->mode == 2 && !p->band_graphics) return 0;
    if (!p->entry[W16PRN_ORD_STRETCHDIBITS]) return dib_bitblt(p, x, y, width, height, info, info_bytes, bits, w, rows, h < 0, bpp, stride);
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
        if ((uint16_t)r == 0xffffu && !top) return dib_bitblt(p, x, y, width, height, info, info_bytes, bits, w, rows, h < 0, bpp, stride);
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
 * 81, EMR_EXTCREATEFONTINDIRECTW 82, EMR_EXTTEXTOUTA 83, EMR_EXTTEXTOUTW 84, EMR_POLYGON16 86, EMR_POLYLINE16 87; fx-pointprint
 * c29: EMR_SETTEXTALIGN 22 with TA_TOP/TA_BOTTOM/TA_BASELINE and TA_LEFT/TA_RIGHT/TA_CENTER, GDI placing the cell from
 * the realized font's dfAscent/dfPixHeight and the measured extent; TA_UPDATECP is refused).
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
/* fx-pointprint c33: the stock fonts' LOGFONTs as Windows 98 SE's GDI.EXE creates them at boot for the display (96 dpi),
 * read from the owner's media (GDI.EXE, decoded with objdump -m i8086; GetStockObject(i) answers GDI's slot 42Ch + 2i,
 * segment 1, 025Ah-026Fh):
 *   10 OEM_FIXED_FONT, 11 ANSI_FIXED_FONT, 12 ANSI_VAR_FONT: the three LOGFONTs of segment 11 at 26AAh, 26C5h, 26DFh
 *      (copied at 2B91h-2BEEh): 12x8 "Terminal" OEM_CHARSET, 12x9 "Courier", 12x9 "MS Sans Serif", weight 0, clip
 *      precision 2, quality 2, FIXED_PITCH / FIXED_PITCH / VARIABLE_PITCH; 11 and 12 take the system's default charset
 *      (ANSI_CHARSET on the Western builds) in place of their 0;
 *   13 SYSTEM_FONT, 16 SYSTEM_FIXED_FONT: built from the system font files' headers (segment 11, 1DB8h: dfPixHeight,
 *      dfAvgWidth, dfWeight, dfItalic/Underline/StrikeOut, dfCharSet, out precision 1 (3 for a vector font), clip 2,
 *      quality 2, pitch VARIABLE_PITCH when dfPitchAndFamily bit 0 is set, else FIXED_PITCH, with its family bits, and the
 *      face). At 96 dpi the files are VGASYS.FON and VGAFIX.FON (FONTS.INF, [...]\96\System: fonts.fon, fixedfon.fon):
 *      "System" 16x7 weight 700 pitch 21h, "Fixedsys" 15x8 weight 400 pitch 30h;
 *   14 DEVICE_DEFAULT_FONT: the LOGFONT at 268Ch (2C17h-2C3Bh): only FIXED_PITCH and "Courier New", the default charset;
 *   17 DEFAULT_GUI_FONT: GDI.EXE's strings 200-204 ("8", "400", "0", "0", "MS Sans Serif"; segment 11, 2DD3h-2EA9h): height
 *      -(8 * 96 + 36) / 72 = -11, weight 400, italic 0, the default charset.
 * Heights are in the page's units like every other coordinate (scaled to the driver's resolution by the caller). */
static const struct { uint8_t index, charset, out, clip, quality, pitch; int16_t height, width, weight; const char *face; } stock_fonts[] = {
    {10, 255, 0, 2, 2, 0x01, 12, 8, 0, "Terminal"}, {11, 0, 0, 2, 2, 0x01, 12, 9, 0, "Courier"},
    {12, 0, 0, 2, 2, 0x02, 12, 9, 0, "MS Sans Serif"}, {13, 0, 1, 2, 2, 0x22, 16, 7, 700, "System"},
    {14, 0, 0, 0, 0, 0x01, 0, 0, 0, "Courier New"}, {16, 0, 1, 2, 2, 0x31, 15, 8, 400, "Fixedsys"},
    {17, 0, 0, 0, 0, 0x00, -11, 0, 400, "MS Sans Serif"},
};
int w16prn_stock_font(unsigned index, struct w16prn_font *f)
{
    for (unsigned k = 0; k < sizeof(stock_fonts) / sizeof(stock_fonts[0]); k++) {
        if (stock_fonts[k].index != index) continue;
        w16_zero(f, sizeof(*f));
        f->height = stock_fonts[k].height; f->width = stock_fonts[k].width; f->weight = stock_fonts[k].weight;
        f->charset = stock_fonts[k].charset; f->out_precision = stock_fonts[k].out; f->clip_precision = stock_fonts[k].clip;
        f->quality = stock_fonts[k].quality; f->pitch = stock_fonts[k].pitch;
        for (unsigned c = 0; c < 31 && stock_fonts[k].face[c]; c++) f->face[c] = stock_fonts[k].face[c];
        return 1;
    }
    return 0;
}
static void stock_font_scaled(struct w16prn *p, const struct emf_state *s, unsigned index, struct w16prn_font *f)
{
    (void)w16prn_stock_font(index, f);
    f->height = sy(p, s, f->height); f->width = sx(p, s, f->width);
}
static uint32_t select_object(struct w16prn *p, struct emf_state *s, uint32_t index)
{
    if (index & 0x80000000u) {                     /* stock objects ([MS-EMF] StockObject) */
        switch (index & 0x7fffffffu) {
        /* fx-pointprint c35: every stock object the recorder references (sdk/win32/gdi32/metafile.c gdi_record_select, as
         * Windows and Wine 10.0 emfdc.c): the grey brushes with their Windows colours (LTGRAY C0C0C0h, GRAY 808080h,
         * DKGRAY 404040h), and DC_BRUSH/DC_PEN with the colours a fresh playback DC has (Microsoft, SetDCBrushColor /
         * SetDCPenColor: white and black by default); c36: a changed DC colour arrives as a created solid brush/pen and its
         * selection (EMR_CREATEBRUSHINDIRECT/EMR_CREATEPEN + EMR_SELECTOBJECT), which the creation cases below play. */
        case 0: case 18: return w16prn_set_brush(p, 0, 0xffffffu);   /* WHITE_BRUSH, DC_BRUSH */
        case 1: return w16prn_set_brush(p, 0, 0xc0c0c0u);   /* LTGRAY_BRUSH */
        case 2: return w16prn_set_brush(p, 0, 0x808080u);   /* GRAY_BRUSH */
        case 3: return w16prn_set_brush(p, 0, 0x404040u);   /* DKGRAY_BRUSH */
        case 4: return w16prn_set_brush(p, 0, 0);           /* BLACK_BRUSH */
        case 5: return w16prn_set_brush(p, 1, 0);           /* NULL_BRUSH (BS_NULL) */
        case 6: return w16prn_set_pen(p, 0, 1, 0xffffffu);  /* WHITE_PEN */
        case 7: case 19: return w16prn_set_pen(p, 0, 1, 0); /* BLACK_PEN, DC_PEN */
        case 8: return w16prn_set_pen(p, 5, 1, 0);          /* NULL_PEN (PS_NULL) */
        case 10: case 11: case 12: case 13: case 14: case 16: case 17: {   /* c33: Windows 98's stock LOGFONTs (above) */
            struct w16prn_font f; stock_font_scaled(p, s, index & 0x7fffffffu, &f);
            return w16prn_set_font(p, &f);
        }
        default: return W16PRN_E_FORMAT;
        }
    }
    if (!index || index >= EMF_OBJECTS || !s->objects[index].kind) return W16PRN_E_FORMAT;
    const struct emf_object *o = &s->objects[index];
    if (o->kind == 1) return w16prn_set_pen(p, o->style, o->width, o->color);
    if (o->kind == 2) { uint32_t e = w16prn_set_brush(p, o->style, o->color); p->brush_hatch = o->width; return e; }   /* c32: lbHatch */
    return w16prn_set_font(p, &o->font);
}
/* UTF-16 to the ANSI code page a Windows 98 driver receives (Windows-1252: Latin-1, the 0x80-0x9F extensions). */
static char ansi_of(uint32_t c)
{
    static const uint16_t high[32] = {0x20ac, 0, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021, 0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017d, 0,
                                      0, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0, 0x017e, 0x0178};
    if (c < 0x80 || (c >= 0xa0 && c <= 0xff)) return (char)c;
    for (unsigned k = 0; k < 32; k++) if (high[k] && high[k] == c) return (char)(0x80 + k);
    return '?';
}
/* A text record: the string in pieces of at most 1024 characters, each starting where the last one ended (the extent
 * ExtTextOut returns), at the cell the text alignment gives. */
static char text_buffer[8192];
static uint32_t play_text(struct w16prn *p, int16_t x, int16_t y, uint32_t n)
{
    if (p->mode == 1) { p->scan_text = 1; return 0; }
    if (p->mode == 2 && !p->band_text) return 0;
    if (!p->entry[W16PRN_ORD_EXTTEXTOUT]) return W16PRN_E_UNSUPPORTED;
    uint32_t e = font_ready(p);
    if (e) return e;
    int16_t ascent, height; font_cell(p, &ascent, &height);
    if ((p->align & 24u) == 24u) y = (int16_t)(y - ascent);                 /* TA_BASELINE */
    else if (p->align & 8u) y = (int16_t)(y - height);                      /* TA_BOTTOM */
    if (p->align & 6u) {                                                    /* TA_RIGHT 2, TA_CENTER 6 */
        uint32_t total = 0;
        for (uint32_t at = 0; at < n;) {
            uint16_t piece = (uint16_t)(n - at < 1024u ? n - at : 1024u), extent = 0;
            if ((e = text_out(p, x, y, text_buffer + at, piece, 1, &extent))) return e;
            total += extent; at += piece;
        }
        x = (int16_t)(x - ((p->align & 6u) == 6u ? (int32_t)total / 2 : (int32_t)total));
    }
    for (uint32_t at = 0; at < n;) {
        uint16_t piece = (uint16_t)(n - at < 1024u ? n - at : 1024u), extent = 0;
        if ((e = text_out(p, x, y, text_buffer + at, piece, 0, &extent))) return e;
        x = (int16_t)(x + extent); at += piece;
    }
    return 0;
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
    p->back_mode = 2; p->back_color = 0xffffffu; p->text_color = 0; p->align = 0;
    (void)w16prn_set_pen(p, 0, 1, 0); (void)w16prn_set_brush(p, 0, 0xffffffu);
    { struct w16prn_font system; stock_font_scaled(p, s, 13, &system); (void)w16prn_set_font(p, &system); }   /* c33: SYSTEM_FONT */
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
        case 22: NEED(12); p->align = (uint16_t)get32(r + 8); if (p->align & 1u) return W16PRN_E_FORMAT; break;   /* TA_UPDATECP */
        case 24: NEED(12); p->text_color = get32(r + 8) & 0xffffffu; break;
        case 25: NEED(12); p->back_color = get32(r + 8) & 0xffffffu; if (p->brush_style == 2) p->brush_valid = 0; break;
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
            else { o->color = get32(r + 16) & 0xffffffu; o->width = (uint16_t)get32(r + 20); }   /* c32: LOGBRUSH32 lbHatch ([MS-EMF] 2.2.12) */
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
            o->font.out_precision = lf[24]; o->font.clip_precision = lf[25]; o->font.quality = lf[26];   /* c33 */
            for (unsigned k = 0; k < 31; k++) { uint16_t c = (uint16_t)(lf[28 + 2 * k] | lf[29 + 2 * k] << 8); if (!c) break; o->font.face[k] = (char)(c < 256 ? c : '?'); }
            break;
        }
        case 83: case 84: {
            NEED(76);
            uint32_t n = get32(r + 44), offset = get32(r + 48), unit = type == 84 ? 2u : 1u;
            if (offset < 76 || offset > size || n > (size - offset) / unit || n > sizeof(text_buffer)) return W16PRN_E_FORMAT;
            for (uint32_t k = 0; k < n; k++)
                text_buffer[k] = unit == 2 ? ansi_of((uint32_t)(r[offset + 2 * k] | r[offset + 2 * k + 1] << 8)) : (char)r[offset + k];
            if (n) e = play_text(p, sx(p, s, (int32_t)get32(r + 36)), sy(p, s, (int32_t)get32(r + 40)), n);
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
/* A page for a banding driver (dpRaster RC_BANDING; DDK NEXTBAND, BANDINFO): GDI asks NEXTBAND for each band rectangle
 * (lpInData receives the driver's scaling point) and plays the page into it, clipped to the band; an empty rectangle ends
 * the page (the driver ejects it: no NEWFRAME). When the driver has BANDINFO, GDI tells it after each NEXTBAND whether
 * the page has graphics and text (and the graphics' bounds) and plays into the band only what the driver's answer asks
 * for. A negative NEXTBAND answer ends the job: SP_APPABORT/SP_USERABORT, or any answer after the job was cancelled
 * (QueryAbort answered FALSE), is a cancellation. At most 32768 bands per page. */
static uint32_t play_banded(struct w16prn *p, const uint8_t *page, uint32_t n)
{
    p->mode = 1; p->scan_text = p->scan_graphics = 0; w16_zero(p->bounds, sizeof(p->bounds));
    uint32_t e = play_page(p, page, n);
    p->mode = 0;
    if (e) return e;
    for (unsigned count = 0;; count++) {
        if (count >= 32768u) return W16PRN_E_OUTPUT;
        if (p->cancel && *p->cancel) return W16PRN_E_CANCELLED;
        uint32_t point, rect; int16_t answer;
        scratch_reset(p);
        if ((e = scratch_put(p, 0, 4, &point)) || (e = scratch_put(p, 0, 8, &rect)) || (e = control(p, W16PRN_NEXTBAND, point, rect, &answer))) return e;
        if (answer <= 0)
            return answer == W16_SP_APPABORT || answer == W16_SP_USERABORT || (p->cancel && *p->cancel) ? W16PRN_E_CANCELLED : W16PRN_E_ESCAPE;
        const uint8_t *q = scratch_at(p, rect);
        int16_t band[4] = {(int16_t)(q[0] | q[1] << 8), (int16_t)(q[2] | q[3] << 8), (int16_t)(q[4] | q[5] << 8), (int16_t)(q[6] | q[7] << 8)};
        if (band[2] <= band[0] || band[3] <= band[1]) return 0;
        p->band_text = p->band_graphics = 1;
        if (p->bandinfo) {
            uint8_t info[12]; put16(info, p->scan_graphics); put16(info + 2, p->scan_text);
            for (unsigned k = 0; k < 4; k++) put16(info + 4 + 2 * k, (uint16_t)p->bounds[k]);
            uint32_t in, out; scratch_reset(p);
            if ((e = scratch_put(p, info, 12, &in)) || (e = scratch_put(p, info, 12, &out)) || (e = control(p, W16PRN_BANDINFO, in, out, &answer))) return e;
            if (answer > 0) { const uint8_t *o = scratch_at(p, out); p->band_graphics = (o[0] | o[1]) != 0; p->band_text = (o[2] | o[3]) != 0; }
        }
        for (unsigned k = 0; k < 4; k++) p->band[k] = band[k];
        p->bands++; p->mode = 2;
        e = play_page(p, page, n);
        p->mode = 0;
        if (e) return e;
    }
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
    int banding = (w16prn_gdiinfo(p, W16PRN_GI_RASTER) & W16PRN_RC_BANDING) != 0;
    for (uint32_t at = 0; !e && at < bytes;) {
        uint32_t n = get32(emf + at + 48);
        if (banding) e = play_banded(p, emf + at, n);
        else {
            e = play_page(p, emf + at, n);
            if (!e) e = w16prn_new_frame(p);
        }
        at += n;
    }
    p->mode = 0;
    if (e) { if (p->document && !p->host->dying) (void)w16prn_abort_doc(p); return e; }
    return w16prn_end_doc(p);
}

/* ------------------------------------------------------------------ escapes and device modes (fx-pointprint c29) */
uint32_t w16prn_technology(struct w16prn *p, char *out, unsigned capacity)
{
    if (!p || !p->host || !out || !capacity) return 87;
    out[0] = 0;
    int16_t answer; uint32_t e = w16prn_query_escape(p, W16PRN_GETTECHNOLOGY, &answer), buffer;
    if (e || answer <= 0) return e;
    scratch_reset(p);
    if ((e = scratch_put(p, 0, 256, &buffer)) || (e = control(p, W16PRN_GETTECHNOLOGY, 0, buffer, &answer))) return e;
    if (answer <= 0) return 0;
    const uint8_t *text = scratch_at(p, buffer); unsigned k = 0;
    while (k + 1 < capacity && k < 255 && text[k]) { out[k] = (char)text[k]; k++; }
    out[k] = 0; return 0;
}
int w16prn_is_postscript(struct w16prn *p)
{
    char technology[64]; static const char ps[] = "PostScript";
    if (w16prn_technology(p, technology, sizeof(technology))) return 0;
    for (unsigned k = 0; ps[k]; k++) if (technology[k] != ps[k]) return 0;
    return 1;
}
uint32_t w16prn_device_mode(struct w16prn *p, uint16_t hwnd, uint16_t mode, const uint8_t *in, uint32_t in_bytes,
                            uint8_t *out, uint32_t out_capacity, uint32_t *out_bytes, int16_t *answer)
{
    if (!p || !p->host || !answer || (in && (in_bytes < W16PRN_DEVMODE_BYTES || in_bytes > 0x2000u)) || out_capacity > 0x2000u ||
        (out && !out_capacity)) return 87;
    if (!p->entry[W16PRN_ORD_EXTDEVICEMODE]) return W16PRN_E_UNSUPPORTED;
    uint32_t target = 0, e;
    if (out_bytes) *out_bytes = 0;
    scratch_reset(p);
    if (out && (e = scratch_put(p, 0, out_capacity, &target))) return e;
    if ((e = extdevicemode(p, hwnd, mode, in, in_bytes, target, answer))) return e;
    if (out) { w16_copy(out, scratch_at(p, target), out_capacity); if (out_bytes) *out_bytes = out_capacity; }
    return 0;
}
uint32_t w16prn_device_caps(struct w16prn *p, uint16_t index, uint8_t *out, uint32_t capacity, int32_t *answer)
{
    if (!p || !p->host || !answer || capacity > 0x4000u || (out && !capacity)) return 87;
    if (!p->entry[W16PRN_ORD_DEVICECAPABILITIES]) return W16PRN_E_UNSUPPORTED;
    uint32_t type, output, buffer = 0, r, e;
    scratch_reset(p);
    if ((e = string_put(p, p->device, &type)) || (e = string_put(p, p->port, &output)) || (out && (e = scratch_put(p, 0, capacity, &buffer)))) return e;
    struct pascal a = {0};
    dword(&a, type); dword(&a, output); word(&a, index); dword(&a, buffer); dword(&a, p->devmode.far);
    if ((e = ddi(p, W16PRN_ORD_DEVICECAPABILITIES, &a, &r))) return e;
    *answer = (int32_t)r;
    if (out) w16_copy(out, scratch_at(p, buffer), capacity);
    return 0;
}

/* ------------------------------------------------------------------ fx-pointprint c30: printer setup (the driver's dialog) */
/* Windows 3.1/9x "Setup..." of a printer with a Windows 3.x driver: the Printers folder (Control Panel in 3.1) loads the
 * driver and calls ExtDeviceMode(hWnd, hDriver, lpdmOutput, lpDeviceName, lpPort, lpdmInput, lpProfile, wMode) with
 * DM_PROMPT, which shows the driver's own dialog; IDOK (1) or IDCANCEL (2) comes back, a negative value is an error (DDK,
 * ExtDeviceMode). Here the input is the printer's stored default DEVMODE (DM_MODIFY over the driver's current settings) and
 * the result is copied out (DM_COPY) so the caller stores it as the printer's new default, as the Windows spooler keeps the
 * "Default DevMode" of each printer (Wine 10.0 dlls/winspool.drv/info.c, set_reg_devmode(..., L"Default DevMode", ...) in
 * AddPrinterW and SetPrinterW level 2) instead of letting the driver write WIN.INI (DM_UPDATE is not passed). A Windows 3.0
 * driver without ExtDeviceMode has only DeviceMode(hWnd, hInstance, lpDestDevType, lpOutputFile) (ordinal 13), which shows
 * the dialog and keeps its settings itself: *out_bytes is then 0. */
uint32_t w16prn_load(struct w16prn *p, struct w16_host *h, unsigned task, const char *driver_path, const char *device,
                     const char *port)
{ return load_driver(p, h, task, driver_path, device, port); }
uint32_t w16prn_setup(struct w16prn *p, uint16_t hwnd, const uint8_t *in, uint32_t in_bytes, uint8_t *out, uint32_t capacity,
                      uint32_t *out_bytes, int *accepted)
{
    if (!p || !p->host || !out_bytes || !accepted || (in && (in_bytes < W16PRN_DEVMODE_BYTES || in_bytes > 0x2000u)) ||
        (out && !capacity) || capacity > 0x2000u) return 87;
    *out_bytes = 0; *accepted = 0;
    uint32_t e, r;
    if (p->entry[W16PRN_ORD_EXTDEVICEMODE]) {
        int16_t size = 0, answer = 0;
        scratch_reset(p);
        if ((e = extdevicemode(p, hwnd, 0, 0, 0, 0, &size))) return e;
        if (size < (int16_t)W16PRN_DEVMODE_BYTES || size > 0x2000) return W16PRN_E_UNSUPPORTED;
        if (!out || capacity < (uint32_t)size) return 122;                     /* ERROR_INSUFFICIENT_BUFFER */
        /* A stored DEVMODE of another device or size is not the driver's: the driver's current settings are shown instead. */
        if (in && (in_bytes != (uint32_t)size || !same_device(in, p->device))) in = 0;
        uint32_t target;
        scratch_reset(p);
        if ((e = scratch_put(p, 0, (uint32_t)size, &target))) return e;
        if ((e = extdevicemode(p, hwnd, (uint16_t)(W16PRN_DM_COPY | W16PRN_DM_PROMPT | (in ? W16PRN_DM_MODIFY : 0)), in, in ? in_bytes : 0,
                               target, &answer))) return e;
        if (answer == 2) return 0;                                              /* IDCANCEL: nothing changes */
        if (answer != 1) return W16PRN_E_ESCAPE;
        const uint8_t *dm = scratch_at(p, target);
        if (!same_device(dm, p->device) || (uint32_t)(dm[36] | dm[37] << 8) + (uint32_t)(dm[38] | dm[39] << 8) != (uint32_t)size)
            return W16PRN_E_FORMAT;                                             /* not a DEVMODE for this device */
        w16_copy(out, dm, (uint32_t)size); *out_bytes = (uint32_t)size; *accepted = 1; return 0;
    }
    if (!p->entry[W16PRN_ORD_DEVICEMODE]) return W16PRN_E_UNSUPPORTED;
    uint32_t type, output;
    scratch_reset(p);
    if ((e = string_put(p, p->device, &type)) || (e = string_put(p, p->port, &output))) return e;
    struct pascal a = {0};
    word(&a, hwnd); word(&a, p->instance); dword(&a, type); dword(&a, output);
    if ((e = ddi(p, W16PRN_ORD_DEVICEMODE, &a, &r))) return e;
    *accepted = (r & 0xffffu) != 0;                                             /* DeviceMode: TRUE when the user chose OK */
    return 0;
}
void w16prn_unload(struct w16prn *p)
{
    if (!p || !p->host) return;
    unload(p); p->host = 0;
}
