/* fx-pointprint c28: an authored Windows 3.1 printer driver (TESTPRN.DRV) for the host tests of the Win16 printer-driver
 * host (sdk/win16/host/prndrv.c). It implements the DDI entries a GDI printer driver exports, by the ordinals of the
 * Windows 3.1 DDK (Control 3, Disable 4, Enable 5, Output 8, RealizeObject 10, ExtTextOut 14, StretchDIBits 28,
 * ColorInfo 2), and writes a small line-oriented "page language" through GDI's Print Manager functions (OpenJob 240,
 * WriteSpool 241, CloseJob 243, DeleteJob 244, StartSpoolPage 246, EndSpoolPage 247), so a test can compare the spooled
 * bytes exactly. Device names select test behaviour: "Refuse" (Enable fails), "Display" (GDIINFO of a display),
 * "Crash" (ExtTextOut faults on a null selector), "NoFont" (no device font: GDI's raster font reaches ExtTextOut, written as
 * a "G" line, fx-pointprint c29). Built with Open Watcom 1.9 (wcc -ms -zu -bd)
 * by tests/host/win16/test_prndrv.py. No C runtime functions are used.
 * SPDX-License-Identifier: MIT */
#define FAR __far
#define PASCAL __pascal
#define EXPORT __export
typedef unsigned short WORD;
typedef unsigned long DWORD;
typedef unsigned char BYTE;

extern int FAR PASCAL OpenJob(char FAR *output, char FAR *title, WORD dc);
extern int FAR PASCAL WriteSpool(int job, char FAR *data, int count);
extern int FAR PASCAL CloseJob(int job);
extern int FAR PASCAL DeleteJob(int job, int unused);
extern int FAR PASCAL StartSpoolPage(int job);
extern int FAR PASCAL EndSpoolPage(int job);

struct pdevice { WORD magic; int job; WORD in_page, pages, crash, nofont; char port[40]; };
struct pfont { WORD magic; short height; char face[32]; };
struct ppen { WORD magic, width; DWORD color; };

static int same(const char FAR *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
/* One output line, assembled here and written with WriteSpool. */
static char line[300];
static int used;
static void put(const char FAR *s) { while (*s && used < 290) line[used++] = *s++; }
static void putn(const char FAR *s, int n) { while (n-- > 0 && used < 290) line[used++] = *s++; }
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
static void page(struct pdevice FAR *d)
{
    if (!d->in_page) { StartSpoolPage(d->job); d->in_page = 1; }
}

int FAR PASCAL LibMain(WORD instance, WORD data, WORD heap, char FAR *command)
{
    (void)instance; (void)data; (void)heap; (void)command;
    return 1;
}
int FAR PASCAL EXPORT WEP(int exiting) { (void)exiting; return 1; }

/* GDIINFO (DDK): the words used by GDI; the rest stay zero. */
WORD FAR PASCAL EXPORT Enable(void FAR *info, WORD style, char FAR *device, char FAR *output, void FAR *data)
{
    (void)data;
    if (same(device, "Refuse")) return 0;
    if (style & 1) {
        WORD FAR *g = (WORD FAR *)info; int k;
        for (k = 0; k < 55; k++) g[k] = 0;
        g[0] = 0x030a;                               /* dpVersion */
        g[1] = same(device, "Display") ? 1 : 2;       /* dpTechnology: DT_RASDISPLAY / DT_RASPRINTER */
        g[2] = 203; g[3] = 266;                       /* dpHorzSize, dpVertSize (mm) */
        g[4] = 600; g[5] = 800;                       /* dpHorzRes, dpVertRes */
        g[6] = 1; g[7] = 1;                           /* dpBitsPixel, dpPlanes */
        g[13] = sizeof(struct pdevice);               /* dpDEVICEsize */
        g[18] = 1;                                    /* dpClip: CP_RECTANGLE */
        g[19] = 0x2000;                               /* dpRaster: RC_STRETCHDIB */
        g[44] = 75; g[45] = 75;                       /* dpLogPixelsX/Y */
        return 110;
    } else {
        struct pdevice FAR *d = (struct pdevice FAR *)info; int k = 0;
        d->magic = 0x5054; d->job = 0; d->in_page = 0; d->pages = 0;
        d->crash = same(device, "Crash"); d->nofont = same(device, "NoFont");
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
    if (physical) *physical = rgb ? 1 : 0;
    return rgb ? 0xffffffL : 0;
}
/* Escapes (Windows 3.1 SDK): NEWFRAME 1, ABORTDOC 2, QUERYESCSUPPORT 8, STARTDOC 10, ENDDOC 11. */
int FAR PASCAL EXPORT Control(struct pdevice FAR *d, WORD function, void FAR *in, void FAR *out)
{
    (void)out;
    switch (function) {
    case 8: { WORD e = *(WORD FAR *)in; return e == 1 || e == 2 || e == 8 || e == 10 || e == 11; }
    case 10: {
        int job = OpenJob(d->port, (char FAR *)in, 0);
        if (job < 0) return job;
        d->job = job; d->pages = 0;
        put("%TPCL "); put((char FAR *)in); flush(d);
        return 1;
    }
    case 1:
        if (d->job <= 0) return -1;
        page(d); d->pages++;
        put("PAGE "); num(d->pages); flush(d);
        EndSpoolPage(d->job); d->in_page = 0;
        return 1;
    case 11:
        if (d->job <= 0) return -1;
        if (d->in_page) { EndSpoolPage(d->job); d->in_page = 0; }
        put("END"); flush(d);
        CloseJob(d->job); d->job = 0;
        return 1;
    case 2:
        if (d->job > 0) DeleteJob(d->job, 0);
        d->job = 0; d->in_page = 0;
        return 1;
    }
    return 0;
}
/* RealizeObject: OBJ_PEN 1, OBJ_BRUSH 2, OBJ_FONT 3; NULL lpOutObj asks the size; a negative style deletes. */
DWORD FAR PASCAL EXPORT RealizeObject(struct pdevice FAR *d, short style, void FAR *in, void FAR *out, void FAR *xform)
{
    BYTE FAR *src = (BYTE FAR *)in;
    (void)xform;
    if (style < 0) return 1;
    if (style == 3) {
        struct pfont FAR *f = (struct pfont FAR *)out; int k;
        if (d->nofont) return 0;
        if (!out) return sizeof(struct pfont);
        f->magic = 0x4654; f->height = *(short FAR *)src;
        for (k = 0; k < 31 && src[18 + k]; k++) f->face[k] = src[18 + k];
        f->face[k] = 0;
        if (!k) { f->face[0] = 'D'; f->face[1] = 'e'; f->face[2] = 'v'; f->face[3] = 0; }
        return sizeof(struct pfont);
    }
    if (style == 1 || style == 2) {
        struct ppen FAR *p = (struct ppen FAR *)out;
        if (!out) return sizeof(struct ppen);
        p->magic = style; p->width = style == 1 ? *(WORD FAR *)(src + 2) : *(WORD FAR *)src;
        p->color = *(DWORD FAR *)(src + (style == 1 ? 6 : 2));
        return sizeof(struct ppen);
    }
    return 0;
}
DWORD FAR PASCAL EXPORT ExtTextOut(struct pdevice FAR *d, short x, short y, short FAR *clip, char FAR *text, short count,
                                   struct pfont FAR *font, BYTE FAR *drawmode, void FAR *xform, short FAR *widths,
                                   short FAR *opaque, WORD options)
{
    (void)clip; (void)xform; (void)widths; (void)opaque; (void)options;
    if (font->magic != 0x4654) {
        /* fx-pointprint c29: a raster font GDI realized (FONTINFO: dfType 0, dfPixHeight 22, dfFace 39): its cell height and face. */
        BYTE FAR *info = (BYTE FAR *)font;
        if (count < 0) return ((DWORD)*(short FAR *)(info + 22) << 16) | (WORD)(-count * 10);
        page(d);
        put("G "); num(x); sp(); num(y); sp(); num(*(short FAR *)info); sp(); num(*(short FAR *)(info + 22)); sp();
        put(*(char FAR * FAR *)(info + 39)); put(" \""); putn(text, count); put("\"");
        if (flush(d) < 0) return 0x80000000L;
        return ((DWORD)*(short FAR *)(info + 22) << 16) | (WORD)(count * 10);
    }
    if (count < 0) return ((DWORD)font->height << 16) | (WORD)(-count * 10);
    if (d->crash) { *(char FAR *)0L = 1; }
    page(d);
    put("T "); num(x); sp(); num(y); sp(); num(font->height); sp(); put(font->face); sp();
    num(*(DWORD FAR *)(drawmode + 8)); put(" \""); putn(text, count); put("\"");
    if (flush(d) < 0) return 0x80000000L;
    return ((DWORD)font->height << 16) | (WORD)(count * 10);
}
/* Output: OS_RECTANGLE 6 and OS_POLYLINE 18 are drawn; OS_ELLIPSE 7 asks GDI to simulate (-1). */
int FAR PASCAL EXPORT Output(struct pdevice FAR *d, WORD style, WORD count, short FAR *points, struct ppen FAR *pen,
                             struct ppen FAR *brush, BYTE FAR *drawmode, short FAR *clip)
{
    WORD k;
    (void)drawmode; (void)clip;
    if (style == 7) return -1;
    if (style != 6 && style != 18 && style != 22) return 0;
    page(d);
    put("O "); num(style); sp(); num(count);
    for (k = 0; k < count && k < 16; k++) { sp(); num(points[2 * k]); put(","); num(points[2 * k + 1]); }
    put(" pen "); num(pen ? pen->width : -1); sp(); num(pen ? (long)pen->color : -1L);
    if (style != 18) { put(" brush "); num(brush ? (long)brush->color : -1L); }
    return flush(d) < 0 ? 0 : 1;
}
/* StretchDIBits: writes the band's geometry and a checksum of its bits. */
int FAR PASCAL EXPORT StretchDIBits(struct pdevice FAR *d, WORD get, short dx, short dy, short dw, short dh, short sx,
                                    short sy, short sw, short sh, BYTE FAR *bits, BYTE FAR *info, short FAR *translate,
                                    DWORD rop, void FAR *brush, BYTE FAR *drawmode, short FAR *clip)
{
    WORD bpp = *(WORD FAR *)(info + 14), stride, k; long width = *(long FAR *)(info + 4), height = *(long FAR *)(info + 8);
    unsigned long sum = 0, n;
    (void)sx; (void)sy; (void)translate; (void)brush; (void)drawmode; (void)clip;
    if (get || rop != 0x00cc0020L || height <= 0) return 0;
    stride = (WORD)(((width * bpp + 31) / 32) * 4);
    n = (unsigned long)stride * (unsigned long)height;
    for (k = 0; k < n; k++) sum = (sum * 31 + bits[k]) & 0xffffL;
    page(d);
    put("D "); num(dx); sp(); num(dy); sp(); num(dw); sp(); num(dh); sp(); num(sw); sp(); num(sh); sp(); num((long)sum);
    return flush(d) < 0 ? 0 : sh;
}
