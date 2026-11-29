/* fx-pointprint c28: GDI's side of the Windows 3.1/9x printer-driver interface (DDI) for Win16 .DRV printer drivers.
 *
 * Sources (cited per function in prndrv.c):
 *  - Microsoft Windows 3.1 DDK, Device Driver Adaptation Guide (ddag31qh.hlp; mirror https://dos-help.soulsphere.org/
 *    ddag31qh.hlp/): Enable, Disable, Control, Output, RealizeObject, ExtTextOut, StretchDIBits, ColorInfo, GDIINFO, DRAWMODE,
 *    "Enabling and Disabling Physical Devices", "Physical Objects", "Print Jobs".
 *  - Wine's 16-bit printer-driver host, removed from Wine in 2003 (graphics/win16drv: include/win16drv.h at tag
 *    wine-20011004, graphics/win16drv/prtdrv.c and init.c at tag wine-20020228; Copyright 1996 John Harvey, 1998 Huw
 *    Davies; LGPL-2.1-or-later): the export ordinals (ORD_CONTROL 3 ... ORD_DEVICECAPABILITIES 91), the argument order and
 *    widths of PRTDRV_Enable/Control/RealizeObject/ExtTextOut, Enable called twice (GETGDIINFO 1, INITPDEVICE 0) with the
 *    PDEVICE sized by GDIINFO.dpDEVICEsize.
 *  - fx-pointprint c29, the same DDK: "Brute Functions", "PBITMAP", "FONTINFO", "GDIINFO" (dpRaster RC_BITBLT 0x0001,
 *    RC_BANDING 0x0002, RC_BIGFONT 0x0400; dpText), NEXTBAND (3), BANDINFO (24) and BANDINFOSTRUCT, SETABORTPROC (9),
 *    GETTECHNOLOGY (20), ExtDeviceMode (90; DM_UPDATE 1, DM_COPY 2, DM_PROMPT 4, DM_MODIFY 8, wMode 0 the size),
 *    DeviceCapabilities (91), LPDEVMODE (Windows 3.1 DEVMODE, dmSpecVersion 0x30A); the DC_ indexes, DMORIENT_ and
 *    DMPAPER_ values from Wine 10.0 include/wingdi.h. Windows 98 Resource Kit ch. 11: "output to PostScript printers spools
 *    as PostScript-language raw printer data".
 *  - Windows 98 Resource Kit, ch. 11 "Enhanced Metafile Spooling": "all output to non-PostScript printers spools as
 *    enhanced metafiles (EMFs)... The 32-bit printing subsystem spooler interprets the EMF in a background thread and sends
 *    the information to the printer driver." w16prn_print_emf is that interpretation for a Win16 driver.
 *
 * The driver runs on a host task (normally w16_host_service_task) that holds the Win16 token; every call here must come
 * from that task's thread. Freestanding: no libc.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_WIN16_PRNDRV_H
#define CIUKI_WIN16_PRNDRV_H
#include "host.h"
/* Export ordinals of a Windows 3.x printer driver (Wine win16drv.h, DDK). */
#define W16PRN_ORD_BITBLT 1u
#define W16PRN_ORD_COLORINFO 2u
#define W16PRN_ORD_CONTROL 3u
#define W16PRN_ORD_DISABLE 4u
#define W16PRN_ORD_ENABLE 5u
#define W16PRN_ORD_OUTPUT 8u
#define W16PRN_ORD_REALIZEOBJECT 10u
#define W16PRN_ORD_DEVICEMODE 13u
#define W16PRN_ORD_EXTTEXTOUT 14u
#define W16PRN_ORD_STRETCHDIBITS 28u
#define W16PRN_ORD_EXTDEVICEMODE 90u
#define W16PRN_ORD_DEVICECAPABILITIES 91u
/* Escapes (Windows 3.1 SDK / Wine 10.0 include/wingdi.h). */
#define W16PRN_NEWFRAME 1u
#define W16PRN_ABORTDOC 2u
#define W16PRN_QUERYESCSUPPORT 8u
#define W16PRN_STARTDOC 10u
#define W16PRN_ENDDOC 11u
#define W16PRN_NEXTBAND 3u
#define W16PRN_SETABORTPROC 9u
#define W16PRN_GETTECHNOLOGY 20u
#define W16PRN_BANDINFO 24u
/* ExtDeviceMode modes and DeviceCapabilities indexes. */
#define W16PRN_DM_UPDATE 1u
#define W16PRN_DM_COPY 2u
#define W16PRN_DM_PROMPT 4u
#define W16PRN_DM_MODIFY 8u
#define W16PRN_DEVMODE_BYTES 68u      /* the Windows 3.1 DEVMODE without dmDriverExtra */
#define W16PRN_DC_PAPERS 2u
#define W16PRN_DC_COPIES 18u
/* Output styles (DDK, Output). */
#define W16PRN_OS_RECTANGLE 6u
#define W16PRN_OS_ELLIPSE 7u
#define W16PRN_OS_POLYLINE 18u
#define W16PRN_OS_ALTPOLYGON 22u
/* GDIINFO (DDK): 110 bytes in Windows 3.1; offsets used here. */
#define W16PRN_GDIINFO_BYTES 110u
#define W16PRN_GI_TECHNOLOGY 2u
#define W16PRN_GI_HORZRES 8u
#define W16PRN_GI_VERTRES 10u
#define W16PRN_GI_DEVICESIZE 26u
#define W16PRN_GI_TEXT 34u
#define W16PRN_GI_CLIP 36u
#define W16PRN_GI_RASTER 38u
#define W16PRN_GI_LOGPIXELSX 88u
#define W16PRN_GI_LOGPIXELSY 90u
#define W16PRN_GI_CAPS1 94u                /* fx-pointprint c34: dpCaps1 (C1_GLYPH_INDEX 0100h: Wine 10.0 include/wingdi.h) */
#define W16PRN_C1_GLYPH_INDEX 0x0100u
#define W16PRN_DT_PLOTTER 0u
#define W16PRN_DT_RASPRINTER 2u
#define W16PRN_DT_CHARSTREAM 4u
#define W16PRN_RC_STRETCHDIB 0x2000u
#define W16PRN_RC_BITBLT 0x0001u
#define W16PRN_RC_BANDING 0x0002u
#define W16PRN_RC_BIGFONT 0x0400u
/* Errors (returned by every function; 0 is success). Host errors (5, 6, 87, 487, 1460...) pass through. */
#define W16PRN_E_NOT_DRIVER 0x2000u    /* a required DDI entry is missing, or GDIINFO is not a printer's */
#define W16PRN_E_ENABLE 0x2001u        /* Enable refused (GETGDIINFO or INITPDEVICE answered 0) */
#define W16PRN_E_ESCAPE 0x2002u        /* a job escape failed (the driver's SP_ code is in last_escape) */
#define W16PRN_E_OUTPUT 0x2003u        /* Output/ExtTextOut/StretchDIBits answered an error */
#define W16PRN_E_UNSUPPORTED 0x2004u   /* the driver cannot render this (no device font, no StretchDIBits) */
#define W16PRN_E_FORMAT 0x2005u        /* a malformed or unsupported enhanced-metafile record */
#define W16PRN_E_CANCELLED 0x2006u     /* the caller's cancel flag was set: the job was aborted */
#define W16PRN_E_STATE 0x2007u         /* call out of order (no document open...) */
#define W16PRN_E_NOT_POSTSCRIPT 0x2008u /* a PostScript-only render (/POSTSCRIPT) for a driver that is not PostScript */
#define W16PRN_SCRATCH 0xfff0u
/* The logical objects GDI realizes for the driver (DDK, "Physical Objects"). */
/* fx-pointprint c33: out_precision, clip_precision and quality complete the LOGFONT16 (the stock fonts of Windows 98 SE's
 * GDI.EXE set them; EMR_EXTCREATEFONTINDIRECTW carries them). */
struct w16prn_font { int16_t height, width; int16_t weight; uint8_t italic, underline, strikeout, charset, pitch; char face[32];
                     uint8_t out_precision, clip_precision, quality; };
struct w16prn_object { uint16_t handle; uint32_t far; uint32_t bytes; };
/* A CiukiOS bitmap face (.CFN) GDI realizes raster fonts from: sans, serif, fixed pitch. */
enum { W16PRN_FACE_SANS, W16PRN_FACE_SERIF, W16PRN_FACE_FIXED, W16PRN_FACES };
struct w16prn_face { const uint8_t *bytes; uint32_t size; };
struct w16prn {
    struct w16_host *host;
    unsigned task;
    uint32_t slot;
    uint32_t entry[92];               /* far address by ordinal, 0 when not exported */
    uint8_t gdiinfo[W16PRN_GDIINFO_BYTES];
    uint16_t pdevice_handle, scratch_handle;
    uint32_t pdevice, scratch;        /* far pointers */
    uint8_t *scratch_bytes;           /* host view of the scratch block */
    uint32_t used;                    /* scratch bytes handed out for the current call */
    struct w16prn_object font, pen, brush, xform;
    struct w16prn_font current_font; uint8_t font_valid;
    uint32_t text_color, back_color, pen_color, brush_color;
    uint16_t back_mode, pen_style, pen_width, brush_style, brush_hatch;   /* c32: brush_hatch, LBRUSH lbHatch */
    uint8_t pen_valid, brush_valid, document, page_dirty;
    int16_t last_escape;              /* the driver's answer to the last job escape */
    volatile const int *cancel;       /* nonzero: abort the job at the next record */
    /* fx-pointprint c29 */
    char device[64], port[64];
    uint16_t dc, instance;            /* the hDC GDI gives the driver (SETABORTPROC, OpenJob, QueryAbort); its hInstance */
    struct w16prn_object devmode;     /* the DEVMODE Enable received (ExtDeviceMode's merge), while the DC lives */
    struct w16prn_face faces[W16PRN_FACES];
    uint8_t font_gdi;                 /* the selected font is GDI's raster font, not the driver's */
    uint8_t bandinfo, mode, band_text, band_graphics, scan_text, scan_graphics, align_cp;
    uint16_t align;                   /* EMR_SETTEXTALIGN: TA_ flags */
    int16_t band[4];                  /* the band being played (banding drivers), else the device */
    int16_t bounds[4];                /* the scanned page's graphics bounds (BANDINFO rcGraphics) */
    uint32_t bands;                   /* bands played in this document */
};
uint32_t w16prn_open(struct w16prn *, struct w16_host *, unsigned task, const char *driver_path, const char *device,
                     const char *port);
/* CreateDC with an initialization DEVMODE (the job's public fields): when the driver exports ExtDeviceMode, its full DEVMODE
 * is fetched with DM_COPY|DM_MODIFY over `devmode` (the merge DocumentProperties gives a Win32 application) and Enable
 * receives that; without ExtDeviceMode Enable receives `devmode` itself (NULL: the driver's defaults). */
uint32_t w16prn_open_ex(struct w16prn *, struct w16_host *, unsigned task, const char *driver_path, const char *device,
                        const char *port, const uint8_t *devmode, uint32_t devmode_bytes);
/* ExtDeviceMode(hWnd, hInstance, out, device, port, in, NULL profile, mode) of the open driver: with out NULL and mode 0
 * *answer is the size; DM_PROMPT shows the driver's own dialog. *out_bytes is what came back (at most out_capacity). */
uint32_t w16prn_device_mode(struct w16prn *, uint16_t hwnd, uint16_t mode, const uint8_t *in, uint32_t in_bytes,
                            uint8_t *out, uint32_t out_capacity, uint32_t *out_bytes, int16_t *answer);
/* DeviceCapabilities(device, port, index, output, devmode): *answer is the driver's DWORD; up to capacity bytes of the
 * output (NULL: none asked) come back in out. */
uint32_t w16prn_device_caps(struct w16prn *, uint16_t index, uint8_t *out, uint32_t capacity, int32_t *answer);
/* GETTECHNOLOGY (when QUERYESCSUPPORT says the driver has it): the driver's technology string, "" otherwise.
 * w16prn_is_postscript: the string starts with "PostScript" (Windows 3.1 DDK, GETTECHNOLOGY). */
uint32_t w16prn_technology(struct w16prn *, char *out, unsigned capacity);
int w16prn_is_postscript(struct w16prn *);
/* The faces GDI realizes raster fonts from (an open DC copies the pointers; the bytes must outlive it). */
void w16prn_set_faces(struct w16prn *, const struct w16prn_face faces[W16PRN_FACES]);
/* brute.c: a GDI raster FONTINFO from a .CFN face (see there). */
uint32_t w16_gdi_font_build(const uint8_t *cfn, uint32_t cfn_bytes, int bold, unsigned scale, int big, uint16_t vres,
                            uint16_t hres, uint8_t family, uint8_t *out, uint32_t capacity, uint32_t far, uint32_t *bytes);
/* fx-pointprint c30 (ttengine.c): GDI's TrueType engine. w16_tt_realize: EngineRealizeFont of a LOGFONT16 (device units) into
 * the block at `font` (0: *answer is the size; 0 when the engine cannot realize it), in the Windows 3.x FONTINFO layout when
 * `big`, else the Windows 2.x one within 64 KiB; the TEXTXFORM at xform (0: none) is filled; the font is registered for
 * GDI's text functions. w16_tt_release forgets it; w16_tt_engine serves GDI.300-305. */
/* Win32 GLYPHMETRICS and MAT2 (FIXED {WORD fract; short value}) of gdi32's GetGlyphOutlineA. */
struct w16_tt_glyphmetrics { uint32_t black_x, black_y; int32_t origin_x, origin_y; int16_t inc_x, inc_y; };
struct w16_tt_fixed { uint16_t fract; int16_t value; };
struct w16_tt_mat2 { struct w16_tt_fixed m11, m12, m21, m22; };
uint32_t w16_tt_realize(struct w16_host *, const uint8_t *lf16, uint32_t xform, uint32_t font, int big, uint32_t *answer);
void w16_tt_release(struct w16_host *, uint16_t selector);
int w16_tt_is_engine(struct w16_host *, uint16_t selector);
/* fx-pointprint c32: an engine font a driver realized (GDI.302/315) is Windows 98's 211-byte FONTINFO without table or
 * glyphs: w16_tt_width gives a character's advance and w16_tt_columns its glyph in the raster column layout (ttengine.c);
 * both answer 0 for a font that keeps its own table and glyphs. */
int w16_tt_width(struct w16_host *, uint16_t selector, unsigned c, uint16_t *width);
int w16_tt_columns(struct w16_host *, uint16_t selector, unsigned c, uint16_t width, uint16_t height, uint16_t ascent,
                   const uint8_t **columns);
uint32_t w16_tt_engine(struct w16_host *, unsigned task, unsigned ordinal, const uint8_t *raw, unsigned bytes, uint32_t *value);
/* fx-pointprint c34: Windows 98's glyph-index engine fonts (ttengine.c engine_font). w16_tt_glyph_mode: the font is in the
 * glyph form (FONTINFO byte 33h bit 2); w16_tt_glyph_width / w16_tt_glyph_columns: glyph g's advance and glyph (GDI's text
 * functions given ETO_GLYPH_INDEX strings); w16_tt_text_glyphs: the glyph WORDs of n character codes of a LOGFONT16, as GDI
 * gives a glyph-form driver its text. */
int w16_tt_glyph_mode(struct w16_host *, uint16_t selector);
int w16_tt_glyph_width(struct w16_host *, uint16_t selector, unsigned g, uint16_t *width);
int w16_tt_glyph_columns(struct w16_host *, uint16_t selector, unsigned g, uint16_t width, uint16_t height, uint16_t ascent,
                         const uint8_t **columns);
uint32_t w16_tt_text_glyphs(struct w16_host *, const uint8_t lf16[50], const uint8_t *chars, unsigned n, uint8_t *words);
/* fx-pointprint c31: the LOGFONT16 of the DC's current logical font (what GDI.311 GetFontData reads for that DC). */
void w16prn_logfont16(const struct w16prn *, uint8_t lf[50]);
uint32_t w16prn_close(struct w16prn *);
/* fx-pointprint c31 (prndata.c): the printer data of GDI.281 DrvSetPrinterData / GDI.282 DrvGetPrinterData for the printer
 * this host serves: "Default DevMode", "Printer Driver" (the model) and the driver's PrinterDriverData values (the names
 * Windows 98 SE's GDI.EXE uses). The embedder owns the store and sets w16_host.printer_data; bounded as below. */
#define W16_PD_DEFAULT_DEVMODE 1u       /* INT_PD_DEFAULT_DEVMODE (Wine include/wine/wingdi16.h) */
#define W16_PD_DEFAULT_MODEL 2u         /* INT_PD_DEFAULT_MODEL */
#define W16_PD_VALUES 64u
#define W16_PD_NAME 64u
#define W16_PD_DATA_MAX 16384u
#define W16_PD_POOL 131072u
#define W16_PD_DEVMODE_MAX 8192u
#define W16_PD_FILE_MAX (12u + W16_PD_VALUES * (2u + W16_PD_NAME + 8u) + W16_PD_POOL)
struct w16_printer_data {
    char printer[128], model[32];
    uint8_t devmode[W16_PD_DEVMODE_MAX];
    uint32_t devmode_bytes;
    struct { char name[W16_PD_NAME]; uint32_t type, offset, bytes; uint8_t used; } values[W16_PD_VALUES];
    uint8_t pool[W16_PD_POOL];
    uint32_t pool_used;
    uint8_t changed, devmode_changed;   /* a driver set a named value / the default DEVMODE during this run */
    /* optional: told of every GDI.281/282 call (set, the integer profile or the name, the Win32 result); host tests */
    void (*observe)(void *, int set, uint16_t id, const char *profile, uint32_t result);
    void *observe_cookie;
};
void w16_pd_init(struct w16_printer_data *, const char *printer, const char *model);
uint32_t w16_pd_set_devmode(struct w16_printer_data *, const uint8_t *, uint32_t);
uint32_t w16_pd_put(struct w16_printer_data *, const char *name, uint32_t type, const uint8_t *data, uint32_t n);
uint32_t w16_pd_get(const struct w16_printer_data *, const char *printer, uint16_t profile_id, const char *profile,
                    uint32_t *type, uint8_t *data, uint32_t capacity, uint32_t *needed);
uint32_t w16_pd_set(struct w16_printer_data *, const char *printer, uint16_t profile_id, const char *profile, uint32_t type,
                    const uint8_t *data, uint32_t n);
uint32_t w16_pd_load(struct w16_printer_data *, const uint8_t *, uint32_t);
uint32_t w16_pd_save(const struct w16_printer_data *, uint8_t *, uint32_t, uint32_t *);
/* fx-pointprint c30: the printer's Setup (prndrv.c): w16prn_load loads the driver without Enable; w16prn_setup shows the
 * driver's dialog through ExtDeviceMode(DM_COPY | DM_PROMPT [| DM_MODIFY with `in`, the stored default DEVMODE]) or, for a
 * Windows 3.0 driver, DeviceMode; *accepted 1 on OK with the new DEVMODE in out (*out_bytes; 0 from DeviceMode), 0 on
 * Cancel; w16prn_unload releases the driver. */
uint32_t w16prn_load(struct w16prn *, struct w16_host *, unsigned task, const char *driver_path, const char *device, const char *port);
uint32_t w16prn_setup(struct w16prn *, uint16_t hwnd, const uint8_t *in, uint32_t in_bytes, uint8_t *out, uint32_t capacity,
                      uint32_t *out_bytes, int *accepted);
void w16prn_unload(struct w16prn *);
uint32_t w16prn_start_doc(struct w16prn *, const char *title);
uint32_t w16prn_new_frame(struct w16prn *);
uint32_t w16prn_end_doc(struct w16prn *);
uint32_t w16prn_abort_doc(struct w16prn *);
uint32_t w16prn_query_escape(struct w16prn *, uint16_t escape, int16_t *answer);
uint32_t w16prn_set_font(struct w16prn *, const struct w16prn_font *);
/* fx-pointprint c33: the LOGFONT of stock font `index` (10-14, 16, 17) as Windows 98 SE's GDI.EXE creates it; 0 for another. */
int w16prn_stock_font(unsigned index, struct w16prn_font *);
uint32_t w16prn_set_pen(struct w16prn *, uint16_t style, uint16_t width, uint32_t color);
uint32_t w16prn_set_brush(struct w16prn *, uint16_t style, uint32_t color);
uint32_t w16prn_text(struct w16prn *, int16_t x, int16_t y, const char *text, uint16_t count);
uint32_t w16prn_shape(struct w16prn *, uint16_t style, const int16_t *points, uint16_t count);
uint32_t w16prn_dib(struct w16prn *, int16_t x, int16_t y, int16_t width, int16_t height, const uint8_t *info,
                    uint32_t info_bytes, const uint8_t *bits, uint32_t bits_bytes, uint16_t source_width,
                    uint16_t source_height);
/* The spooler's playback of one document: consecutive standard enhanced metafiles, one per page (the CiukiOS spool
 * framing, apps/libprint/emf.c). STARTDOC, the pages with NEWFRAME, ENDDOC; ABORTDOC on any failure. */
uint32_t w16prn_print_emf(struct w16prn *, const char *title, const uint8_t *emf, uint32_t bytes);
static inline uint16_t w16prn_gdiinfo(const struct w16prn *p, unsigned offset)
{ return (uint16_t)(p->gdiinfo[offset] | (p->gdiinfo[offset + 1] << 8)); }
#endif
