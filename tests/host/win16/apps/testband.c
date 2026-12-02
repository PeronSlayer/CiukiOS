/* fx-pointprint c29: an authored Windows 3.1 banding raster printer driver (TESTBAND.DRV) for the host tests of GDI's
 * services to printer drivers (sdk/win16/host/brute.c, prndrv.c). Like the universal driver's minidrivers it keeps the
 * current band as a monochrome memory BITMAP (DDK, PBITMAP) and draws into it only through GDI's brute functions
 * (dmRealizeObject, dmColorInfo, dmOutput, dmBitBlt, dmExtTextOut/dmStrBlt, dmGetCharWidth, dmPixel, dmScanLR, dmEnumObj),
 * asks GDI for the bands (dpRaster RC_BANDING: NEXTBAND, BANDINFO), polls QueryAbort with the hDC of SETABORTPROC, does
 * not export StretchDIBits (GDI simulates it with BitBlt, RC_BITBLT), realizes no font (GDI's raster fonts), and
 * implements ExtDeviceMode / DeviceCapabilities with a private DEVMODE part. Each band's rows go to GDI's Print Manager
 * functions as "R <y> <hex>" lines. Device names select variants: "Big" (RC_BIGFONT), "Probe" (a brute self-test at
 * STARTDOC), "StrBlt" (text through dmStrBlt), "TextBand" (a whole-page text band first, then graphics-only bands, the
 * dot-matrix scheme of BANDINFO), "PS Printer" (GETTECHNOLOGY "PostScript"). Open Watcom 1.9 (wcc -ms -zu -bd); no C
 * runtime functions are used.
 * SPDX-License-Identifier: MIT */
#define FAR __far
#define PASCAL __pascal
#define EXPORT __export
typedef unsigned short WORD;
typedef unsigned long DWORD;
typedef unsigned char BYTE;
typedef BYTE FAR *LP;

extern int FAR PASCAL OpenJob(char FAR *output, char FAR *title, WORD dc);
extern int FAR PASCAL WriteSpool(int job, char FAR *data, int count);
extern int FAR PASCAL CloseJob(int job);
extern int FAR PASCAL DeleteJob(int job, int unused);
extern int FAR PASCAL StartSpoolPage(int job);
extern int FAR PASCAL EndSpoolPage(int job);
extern int FAR PASCAL QueryAbort(WORD dc, int reserved);
extern WORD FAR PASCAL dmBitBlt(LP dest, short dx, short dy, LP src, short sx, short sy, short w, short h, DWORD rop, LP brush, LP mode);
extern DWORD FAR PASCAL dmColorInfo(LP dest, DWORD rgb, DWORD FAR *physical);
extern WORD FAR PASCAL dmEnumObj(LP dest, WORD style, LP callback, LP data);
extern WORD FAR PASCAL dmOutput(LP dest, WORD style, WORD count, short FAR *points, LP pen, LP brush, LP mode, short FAR *clip);
extern DWORD FAR PASCAL dmPixel(LP dest, short x, short y, DWORD color, LP mode);
extern DWORD FAR PASCAL dmRealizeObject(LP dest, short style, LP in, LP out, LP xform);
extern DWORD FAR PASCAL dmStrBlt(LP dest, short x, short y, short FAR *clip, char FAR *text, short count, LP font, LP mode, LP xform);
extern WORD FAR PASCAL dmScanLR(LP dest, short x, short y, DWORD color, WORD style);
extern DWORD FAR PASCAL dmExtTextOut(LP dest, short x, short y, short FAR *clip, char FAR *text, short count, LP font, LP mode,
                                     LP xform, short FAR *widths, short FAR *opaque, WORD options);
extern WORD FAR PASCAL dmGetCharWidth(LP dest, short FAR *buffer, WORD first, WORD last, LP font, LP mode, LP xform);
/* fx-pointprint c30: GDI's TrueType engine (Windows 3.1 DDK prototypes; GDI.300-305). */
extern WORD FAR PASCAL EngineEnumerateFont(char FAR *face, LP callback, DWORD data);
extern WORD FAR PASCAL EngineDeleteFont(LP font);
extern DWORD FAR PASCAL EngineRealizeFont(LP logfont, LP xform, LP font);
extern WORD FAR PASCAL EngineGetCharWidth(LP font, WORD first, WORD last, short FAR *widths);
extern WORD FAR PASCAL EngineSetFontContext(LP font, WORD rotation);
extern WORD FAR PASCAL EngineGetGlyphBmp(WORD hdc, LP font, WORD ch, WORD query, LP bits, DWORD size, LP metrics);   /* c31: the Windows 9x form */
extern DWORD FAR PASCAL GetFontData(WORD hdc, DWORD table, DWORD offset, LP buffer, DWORD count);                    /* c31: GDI.311 */
extern WORD FAR PASCAL EngineGetCharWidthStr(LP font, LP string, WORD count, LP widths);                             /* c31: GDI.316 */

#define WIDTH 256
#define HEIGHT 96
#define BAND 32
#define ROWBYTES (WIDTH / 8)
struct pdevice {
    WORD magic; int job; WORD dc, band, pages, flags, text_band, width_logged;
    short orientation, copies, paper, density;
    char port[40];
};
#define F_BIG 1
#define F_PROBE 2
#define F_STRBLT 4
#define F_TEXTBAND 8
#define F_PS 16
#define F_ENGINE 32   /* c30: fonts realized through GDI's TrueType engine, as a driver that downloads TrueType as soft fonts */
/* The band: a BITMAP (bmType 0, bmWidth, bmHeight, bmWidthBytes, bmPlanes, bmBitsPixel, bmBits, bmWidthPlanes,
 * bmlpPDevice, bmSegmentIndex, bmScanSegment, bmFillBytes, 2 reserved) and its bits. */
static BYTE bitmap[32];
static BYTE bits[ROWBYTES * BAND];
static short band_top;

static int same(const char FAR *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static char line[300];
static int used;
static void put(const char FAR *s) { while (*s && used < 290) line[used++] = *s++; }
static void num(long v)
{
    char digits[12]; int n = 0; unsigned long u;
    if (v < 0) { line[used++] = '-'; u = (unsigned long)-v; } else u = (unsigned long)v;
    do { digits[n++] = (char)('0' + u % 10); u /= 10; } while (u);
    while (n && used < 290) line[used++] = digits[--n];
}
static void sp(void) { if (used < 290) line[used++] = ' '; }
static int flush(struct pdevice FAR *d)
{
    int r;
    if (used < 290) line[used++] = '\n';
    r = WriteSpool(d->job, line, used);
    used = 0;
    return r;
}
static void setup(void)
{
    WORD FAR *w = (WORD FAR *)bitmap; BYTE FAR *b = bits; int k;
    for (k = 0; k < 16; k++) w[k] = 0;
    w[1] = WIDTH; w[2] = BAND; w[3] = ROWBYTES; bitmap[8] = 1; bitmap[9] = 1;
    *(BYTE FAR * FAR *)(bitmap + 10) = b;
    *(DWORD FAR *)(bitmap + 14) = (DWORD)ROWBYTES * BAND;
}
static void clear(void) { int k; for (k = 0; k < ROWBYTES * BAND; k++) bits[k] = 0xff; }

int FAR PASCAL LibMain(WORD instance, WORD data, WORD heap, char FAR *command)
{
    (void)instance; (void)data; (void)heap; (void)command;
    setup();
    return 1;
}
int FAR PASCAL EXPORT WEP(int exiting) { (void)exiting; return 1; }

/* DEVMODE (Windows 3.1): dmDeviceName[32], dmSpecVersion 32, dmDriverVersion 34, dmSize 36, dmDriverExtra 38, dmFields 40,
 * dmOrientation 44, dmPaperSize 46, ..., dmCopies 54, ...; the private part (4 bytes): magic "BN", density. */
#define DM_BYTES 72
static void devmode_default(BYTE FAR *dm, const char FAR *device)
{
    int k;
    for (k = 0; k < DM_BYTES; k++) dm[k] = 0;
    for (k = 0; k < 31 && device[k]; k++) dm[k] = device[k];
    *(WORD FAR *)(dm + 32) = 0x30a; *(WORD FAR *)(dm + 34) = 0x100; *(WORD FAR *)(dm + 36) = 68; *(WORD FAR *)(dm + 38) = 4;
    *(DWORD FAR *)(dm + 40) = 0x103;                    /* DM_ORIENTATION | DM_PAPERSIZE | DM_COPIES */
    *(short FAR *)(dm + 44) = 1; *(short FAR *)(dm + 46) = 1; *(short FAR *)(dm + 54) = 1;
    *(WORD FAR *)(dm + 68) = 0x4e42; *(short FAR *)(dm + 70) = 1;
}
static void devmode_modify(BYTE FAR *dm, BYTE FAR *in)
{
    DWORD fields = *(DWORD FAR *)(in + 40);
    if (fields & 1) *(short FAR *)(dm + 44) = *(short FAR *)(in + 44);
    if (fields & 2) *(short FAR *)(dm + 46) = *(short FAR *)(in + 46);
    if (fields & 0x100) *(short FAR *)(dm + 54) = *(short FAR *)(in + 54);
    if (*(WORD FAR *)(in + 38) == 4 && *(WORD FAR *)(in + 68) == 0x4e42) *(short FAR *)(dm + 70) = *(short FAR *)(in + 70);
}
/* ExtDeviceMode(hWnd, hDriver, lpdmOutput, lpDeviceName, lpPort, lpdmInput, lpProfile, wMode). DM_PROMPT stands for the
 * user's choice in the driver's dialog: density 2 ("Cancel" device: IDCANCEL). */
int FAR PASCAL EXPORT ExtDeviceMode(WORD wnd, WORD driver, BYTE FAR *out, char FAR *device, char FAR *port, BYTE FAR *in,
                                    char FAR *profile, WORD mode)
{
    static BYTE dm[DM_BYTES]; int k;   /* static: with -zu (SS != DS) no stack address becomes a far pointer */
    (void)wnd; (void)driver; (void)port; (void)profile;
    if (!mode) return DM_BYTES;
    devmode_default(dm, device);
    if ((mode & 8) && in) devmode_modify(dm, in);
    if (mode & 4) { if (same(device, "Cancel")) return 2; *(short FAR *)(dm + 70) = 2; }
    if ((mode & 2) && out) for (k = 0; k < DM_BYTES; k++) out[k] = dm[k];
    return 1;
}
/* DeviceCapabilities: DC_PAPERS 2 (letter 1, A4 9), DC_COPIES 18 (99); -1 otherwise. */
DWORD FAR PASCAL EXPORT DeviceCapabilities(char FAR *device, char FAR *port, WORD index, BYTE FAR *out, BYTE FAR *devmode)
{
    (void)device; (void)port; (void)devmode;
    if (index == 2) { if (out) { ((WORD FAR *)out)[0] = 1; ((WORD FAR *)out)[1] = 9; } return 2; }
    if (index == 18) return 99;
    return (DWORD)-1L;
}

WORD FAR PASCAL EXPORT Enable(void FAR *info, WORD style, char FAR *device, char FAR *output, BYTE FAR *data)
{
    if (style & 1) {
        WORD FAR *g = (WORD FAR *)info; int k;
        for (k = 0; k < 55; k++) g[k] = 0;
        g[0] = 0x030a; g[1] = 2;                       /* DT_RASPRINTER */
        g[2] = 68; g[3] = 25; g[4] = WIDTH; g[5] = HEIGHT; g[6] = 1; g[7] = 1;
        g[13] = sizeof(struct pdevice);
        g[18] = 1;                                     /* CP_RECTANGLE */
        g[19] = 0x0003 | (same(device, "Big") || same(device, "Engine") ? 0x0400 : 0);   /* RC_BITBLT | RC_BANDING (| RC_BIGFONT) */
        g[44] = 96; g[45] = 96;
        return 110;
    } else {
        struct pdevice FAR *d = (struct pdevice FAR *)info; int k = 0;
        d->magic = 0x4e42; d->job = 0; d->dc = 0; d->band = 0; d->pages = 0; d->width_logged = 0;
        d->flags = (same(device, "Big") ? F_BIG : 0) | (same(device, "Probe") ? F_PROBE : 0) | (same(device, "StrBlt") ? F_STRBLT : 0) |
                   (same(device, "TextBand") ? F_TEXTBAND : 0) | (same(device, "PS Printer") ? F_PS : 0) |
                   (same(device, "Engine") ? F_ENGINE | F_BIG : 0);
        d->orientation = 1; d->copies = 1; d->paper = 1; d->density = 1;
        if (data && *(WORD FAR *)(data + 36) >= 68) {
            d->orientation = *(short FAR *)(data + 44); d->paper = *(short FAR *)(data + 46); d->copies = *(short FAR *)(data + 54);
            if (*(WORD FAR *)(data + 38) == 4 && *(WORD FAR *)(data + 68) == 0x4e42) d->density = *(short FAR *)(data + 70);
        }
        while (output && output[k] && k < 39) { d->port[k] = output[k]; k++; }
        d->port[k] = 0;
        return 1;
    }
}
void FAR PASCAL EXPORT Disable(struct pdevice FAR *d)
{
    if (d->job > 0) { DeleteJob(d->job, 0); d->job = 0; }
    d->magic = 0;
}
DWORD FAR PASCAL EXPORT ColorInfo(struct pdevice FAR *d, DWORD rgb, DWORD FAR *physical)
{
    (void)d;
    return dmColorInfo(bitmap, rgb, physical);
}
static int callbacks;
int FAR PASCAL EXPORT EnumCallback(LP object, LP data)
{
    (void)object; (void)data;
    callbacks++;
    return 1;
}
/* The brute self-test of the "Probe" device: one line with every answer. */
static void probe(struct pdevice FAR *d)
{
    static BYTE mode[48]; static DWORD black; DWORD white; int k;
    for (k = 0; k < 48; k++) mode[k] = 0;
    mode[0] = 13;                                      /* R2_COPYPEN */
    clear();
    white = dmColorInfo(bitmap, 0x808080L, &black);    /* black receives the physical colour of mid grey */
    put("P ci "); num((long)white); sp(); num((long)black); sp(); num((long)dmColorInfo(bitmap, 0x7f7f7fL, &black)); sp(); num((long)black);
    dmColorInfo(bitmap, 0L, &black);
    dmPixel(bitmap, 5, 3, black, mode);
    put(" px "); num((long)dmPixel(bitmap, 5, 3, 0L, 0)); sp(); num((long)dmPixel(bitmap, 6, 3, 0L, 0)); sp(); num((long)dmPixel(bitmap, 300, 3, 0L, 0));
    put(" scan "); num((long)(short)dmScanLR(bitmap, 0, 3, black, 1)); sp(); num((long)(short)dmScanLR(bitmap, 10, 3, black, 3)); sp();
    num((long)(short)dmScanLR(bitmap, 5, 3, black, 0)); sp(); num((long)(short)dmScanLR(bitmap, 0, 4, black, 1)); sp();
    num((long)dmScanLR(bitmap, 0, 40, black, 1));
    callbacks = 0; put(" enum "); num((long)dmEnumObj(bitmap, 1, (LP)EnumCallback, 0)); sp(); num((long)callbacks);
    callbacks = 0; sp(); num((long)dmEnumObj(bitmap, 2, (LP)EnumCallback, 0)); sp(); num((long)callbacks);
    put(" rz "); num((long)dmRealizeObject(bitmap, 1, mode, 0, 0)); sp(); num((long)dmRealizeObject(bitmap, 2, mode, 0, 0)); sp();
    num((long)dmRealizeObject(bitmap, 3, mode, 0, 0));
    flush(d);
}
static void emit_band(struct pdevice FAR *d)
{
    static const char hex[] = "0123456789abcdef";
    int y, k;
    for (y = 0; y < BAND; y++) {
        put("R "); num((long)(band_top + y)); sp();
        for (k = 0; k < ROWBYTES; k++) { line[used++] = hex[bits[y * ROWBYTES + k] >> 4]; line[used++] = hex[bits[y * ROWBYTES + k] & 15]; }
        flush(d);
    }
}
/* Escapes: NEWFRAME 1, ABORTDOC 2, NEXTBAND 3, QUERYESCSUPPORT 8, SETABORTPROC 9, STARTDOC 10, ENDDOC 11, GETTECHNOLOGY
 * 20, BANDINFO 24. */
int FAR PASCAL EXPORT Control(struct pdevice FAR *d, WORD function, void FAR *in, void FAR *out)
{
    switch (function) {
    case 8: { WORD e = *(WORD FAR *)in; return e == 1 || e == 2 || e == 3 || e == 8 || e == 9 || e == 10 || e == 11 || e == 24 || (e == 20 && (d->flags & F_PS)); }
    case 9: d->dc = *(WORD FAR *)in; return 1;
    case 20: { const char *t = "PostScript"; char FAR *o = (char FAR *)out; if (!(d->flags & F_PS)) return 0; while ((*o++ = *t++) != 0); return 1; }
    case 10: {
        int job = OpenJob(d->port, (char FAR *)in, d->dc);
        if (job < 0) return job;
        d->job = job; d->pages = 0; d->band = 0;
        put("%TBND "); put((char FAR *)in); put(" o="); num(d->orientation); put(" c="); num(d->copies); put(" p="); num(d->paper);
        put(" d="); num(d->density); put(" dc="); num(d->dc ? 1 : 0); flush(d);
        if (d->flags & F_PROBE) probe(d);
        return 1;
    }
    case 3: {
        short FAR *r = (short FAR *)out; unsigned bands = HEIGHT / BAND + ((d->flags & F_TEXTBAND) ? 1 : 0);
        if (d->band > 0 && !(d->text_band)) emit_band(d);
        if (!QueryAbort(d->dc, 0)) return -2;           /* SP_APPABORT */
        if (in) { ((short FAR *)in)[0] = 0; ((short FAR *)in)[1] = 0; }
        if (d->band == bands) {
            d->pages++; put("PAGE "); num(d->pages); flush(d);
            EndSpoolPage(d->job); d->band = 0;
            r[0] = r[1] = r[2] = r[3] = 0;
            return 1;
        }
        if (!d->band) StartSpoolPage(d->job);
        d->text_band = (d->flags & F_TEXTBAND) && d->band == 0;
        if (d->text_band) { r[0] = 0; r[1] = 0; r[2] = WIDTH; r[3] = HEIGHT; band_top = 0; }
        else {
            unsigned index = d->band - ((d->flags & F_TEXTBAND) ? 1 : 0);
            band_top = (short)(index * BAND); r[0] = 0; r[1] = band_top; r[2] = WIDTH; r[3] = band_top + BAND;
        }
        clear(); d->band++;
        return 1;
    }
    case 24: {
        short FAR *i = (short FAR *)in, FAR *o = (short FAR *)out;
        put("I "); num(i[0]); sp(); num(i[1]); sp(); num(i[2]); put(","); num(i[3]); put(","); num(i[4]); put(","); num(i[5]); flush(d);
        o[0] = d->text_band ? 0 : i[0]; o[1] = (d->flags & F_TEXTBAND) ? d->text_band : i[1];
        return 1;
    }
    case 11:
        if (d->job <= 0) return -1;
        put("END"); flush(d);
        CloseJob(d->job); d->job = 0;
        return 1;
    case 2:
        if (d->job > 0) DeleteJob(d->job, 0);
        d->job = 0;
        return 1;
    }
    return 0;
}
/* c30: EngineEnumerateFont's callback: the faces seen and the first one's first letter and height. */
static int faces_seen; static char first_face; static short first_height;
int FAR PASCAL EXPORT EnumFace(LP logfont, LP metrics, WORD type, LP data)
{
    (void)metrics; (void)data;
    if (!faces_seen++) { first_face = (char)logfont[18]; first_height = *(short FAR *)logfont; }
    return type == 1;
}
/* c30: the engine report: EngineRealizeFont's size, EngineGetCharWidth, EngineSetFontContext, EngineGetGlyphBmp (image and
 * BITMAPMETRICS), EngineEnumerateFont. */
static BYTE glyph[512]; static BYTE metrics[24]; static short widths[2];
static void engine_report(struct pdevice FAR *d, LP font, DWORD size)
{
    static const char hex[] = "0123456789abcdef";
    WORD got, k;
    put("E size "); num((long)size);
    widths[0] = widths[1] = 0;
    put(" cw "); num((long)EngineGetCharWidth(font, 'A', 'B', widths)); sp(); num(widths[0]); sp(); num(widths[1]);
    EngineSetFontContext(font, 0);
    got = EngineGetGlyphBmp(0, font, 'A', 5, glyph, sizeof(glyph), metrics);
    put(" gb "); num((long)got); put(" m "); num(*(long FAR *)metrics); sp(); num(*(long FAR *)(metrics + 4)); sp();
    num((long)*(short FAR *)(metrics + 10)); sp(); num((long)*(short FAR *)(metrics + 14)); sp(); num((long)*(short FAR *)(metrics + 18));
    put(" b ");
    for (k = 0; k < 8 && k < got; k++) { line[used++] = hex[glyph[k] >> 4]; line[used++] = hex[glyph[k] & 15]; }
    put(" small "); num((long)EngineGetGlyphBmp(0, font, 'A', 1, glyph, 2, 0));
    faces_seen = 0;
    put(" en "); num((long)EngineEnumerateFont(0, (LP)EnumFace, 0)); sp(); num(faces_seen); sp(); line[used++] = first_face; sp(); num(first_height);
    faces_seen = 0; put(" one "); num((long)EngineEnumerateFont("courier new", (LP)EnumFace, 0)); sp(); num(faces_seen); sp(); line[used++] = first_face;
    /* c31: the outline data GDI gives drivers that download TrueType (GetFontData of the DC's font) */
    put(" fd "); num((long)GetFontData(d->dc, 0, 0, glyph, 12)); sp();
    for (k = 0; k < 6; k++) { line[used++] = hex[glyph[k] >> 4]; line[used++] = hex[glyph[k] & 15]; }
    put(" hd "); num((long)GetFontData(d->dc, 0x64616568L, 0, glyph, 4)); sp();     /* 'head', first character in the low byte */
    for (k = 0; k < 4; k++) { line[used++] = hex[glyph[k] >> 4]; line[used++] = hex[glyph[k] & 15]; }
    put(" sz "); num((long)GetFontData(d->dc, 0x64616568L, 0, 0, 0));
    put(" no "); num((long)GetFontData(d->dc, 0x66796c67L, 0, glyph, 4));            /* 'glyf': absent here, GDI_ERROR */
    widths[0] = widths[1] = 0;
    put(" cs "); num((long)EngineGetCharWidthStr(font, (LP)"AB", 2, (LP)widths)); sp(); num(widths[0]); sp(); num(widths[1]);
    flush(d);
}
DWORD FAR PASCAL EXPORT RealizeObject(struct pdevice FAR *d, short style, LP in, LP out, LP xform)
{
    if ((style == 3 || style == -3) && (d->flags & F_ENGINE)) {
        static DWORD size;
        if (style < 0) return EngineDeleteFont(out);
        if (!out) return size = EngineRealizeFont(in, xform, 0);       /* 0: the engine cannot, nor can this driver */
        if (!EngineRealizeFont(in, xform, out)) return 0;
        out[1] = 0x80;                                     /* dfType's high byte is the driver's: "an engine font" */
        engine_report(d, out, size);
        return size;
    }
    if (style == 3 || style == -3) return style < 0 ? 1 : 0;   /* no device fonts: GDI realizes its raster font */
    return dmRealizeObject(bitmap, style, in, out, xform);
}
/* Page coordinates to band coordinates. */
static short local_points[64]; static short local_clip[4];
static short FAR *band_clip(short FAR *clip)
{
    if (!clip) return 0;
    local_clip[0] = clip[0]; local_clip[1] = clip[1] - band_top; local_clip[2] = clip[2]; local_clip[3] = clip[3] - band_top;
    return local_clip;
}
WORD FAR PASCAL EXPORT Output(struct pdevice FAR *d, WORD style, WORD count, short FAR *points, LP pen, LP brush, LP mode, short FAR *clip)
{
    WORD k;
    (void)d;
    if (count > 32) return 0;
    for (k = 0; k < count; k++) {
        local_points[2 * k] = points[2 * k];
        local_points[2 * k + 1] = (style == 4 && k) ? points[2 * k + 1] : points[2 * k + 1] - band_top;   /* OS_SCANLINES: x pairs */
    }
    return dmOutput(bitmap, style, count, local_points, pen, brush, mode, band_clip(clip));
}
WORD FAR PASCAL EXPORT BitBlt(struct pdevice FAR *d, short dx, short dy, LP src, short sx, short sy, short w, short h, DWORD rop, LP brush, LP mode)
{
    (void)d;
    return dmBitBlt(bitmap, dx, dy - band_top, src, sx, sy, w, h, rop, brush, mode);
}
DWORD FAR PASCAL EXPORT ExtTextOut(struct pdevice FAR *d, short x, short y, short FAR *clip, char FAR *text, short count, LP font,
                                   LP mode, LP xform, short FAR *widths, short FAR *opaque, WORD options)
{
    static short width[1];
    if (count > 0 && !d->width_logged) {
        d->width_logged = 1;
        width[0] = 0; dmGetCharWidth(bitmap, width, 'H', 'H', font, mode, xform);
        put("W "); num(width[0]); put(" type "); num(*(short FAR *)font); put(" asc "); num(*(short FAR *)(font + 8)); put(" pix ");
        num(*(short FAR *)(font + 22)); put(" first "); num(font[29]); put(" last "); num(font[30]);
        put(" flags "); num((d->flags & F_BIG) ? (long)*(DWORD FAR *)(font + 52) : -1L); flush(d);
    }
    if (d->text_band) {                                   /* the whole-page text band: device text, no bitmap */
        if (count < 0) return dmExtTextOut(bitmap, x, y, clip, text, count, font, mode, xform, widths, opaque, options);
        put("T "); num(x); sp(); num(y); put(" \""); while (count-- > 0 && used < 280) line[used++] = *text++; put("\""); flush(d);
        return 1;
    }
    if (d->flags & F_STRBLT) return dmStrBlt(bitmap, x, y - band_top, band_clip(clip), text, count, font, mode, xform);
    return dmExtTextOut(bitmap, x, y - band_top, band_clip(clip), text, count, font, mode, xform, widths, opaque, options);
}
