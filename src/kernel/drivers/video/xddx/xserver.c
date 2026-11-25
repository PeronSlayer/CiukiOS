/* xddx: X server services for unmodified X.Org DDX drivers, shared by every
 * DDX port. SPDX-License-Identifier: MIT
 *
 * A driver and the vgaHW module call these as they would call the X server
 * (xorg-server 1.7.7: hw/xfree86/common, os-support, ramdac, xaa, int10, ddc,
 * dixmods, mi, fb). Each service is either the CiukiOS platform (memory,
 * ports, delays, PCI identity, configuration) or a registration that the
 * server role in server.c calls back. None of them programs the chip.
 * Functions that follow an X server routine name it. */
#include "xddx.h"
#include "xf86i2c.h"
#include "xf86DDC.h"
#include "vbe.h"
#include "shadowfb.h"
#include "xf86fbman.h"
#include "extnsionst.h"
#include <sys/time.h>
#include <string.h>
#include <stdio.h>
#include "xddx_objects.h"

struct xddx *xddx_current;
static ScrnInfoPtr screens[MAXSCREENS];
ScrnInfoPtr *xf86Screens = screens;
ScreenInfo screenInfo;
unsigned long serverGeneration = 1;
xf86MonPtr ConfiguredMonitor;
/* os/utils.c:158,183,190: Render and Xv are on, the server's own Xinerama is
 * off unless +xinerama is given (fx-svga round 2: xf86-video-vmware
 * VMwareXinerama_ExtInit tests it). */
Bool noXvExtension, noPanoramiXExtension = TRUE, noRenderExtension;
int monitorResolution;

#define P xddx_current

struct xddx_screen *xddx_screen(ScrnInfoPtr scrn)
{
    return P && scrn && scrn->scrnIndex >= 0 && scrn->scrnIndex < (int)XDDX_MAX_SCREENS ?
        &P->screens[scrn->scrnIndex] : NULL;
}
void xddx_forget_screen(int index)
{
    if (index >= 0 && index < MAXSCREENS) { screens[index] = NULL; screenInfo.screens[index] = NULL; }
}
void xddx_reset_server(void)
{
    for (unsigned i = 0; i < MAXSCREENS; i++) screens[i] = NULL;
    screenInfo.numScreens = 0;
    ConfiguredMonitor = NULL;
}

/* ---- C library subset used here ---- */
static void bytes_zero(void *p, unsigned long n) { unsigned char *b = p; while (n--) *b++ = 0; }
static void bytes_copy(void *d, const void *s, unsigned long n)
{ unsigned char *a = d; const unsigned char *b = s; while (n--) *a++ = *b++; }

/* ---- memory (os/utils.c Xalloc family) ----
 * Every live block is listed so that closing the port returns what an
 * exiting X server process would have returned to the system. */
struct block { struct block *next, *prev; unsigned long bytes, owner; };
void *xddx_alloc(unsigned long bytes, int zero)
{
    if (!P || !bytes || bytes > 0x1000000ul) return NULL;
    struct block *b = P->sv->alloc(P->sv->ctx, bytes + sizeof(*b));
    if (!b) return NULL;
    b->bytes = bytes; b->owner = P->alloc_owner; b->prev = NULL;
    b->next = P->blocks;
    if (b->next) ((struct block *)b->next)->prev = b;
    P->blocks = b;
    if (zero) bytes_zero(b + 1, bytes);
    return b + 1;
}
void xddx_free(void *p)
{
    if (!p || !P) return;
    struct block *b = (struct block *)p - 1;
    if (b->prev) b->prev->next = b->next; else P->blocks = b->next;
    if (b->next) b->next->prev = b->prev;
    P->sv->free(P->sv->ctx, b, sizeof(*b) + b->bytes);
}
void xddx_free_all(void)
{
    while (P && P->blocks) xddx_free((struct block *)P->blocks + 1);
    if (P) P->pci_devices = NULL;
}
/* Everything one discarded screen configuration (ScrnInfoRec, its driver
 * and vgaHW records, its mode list) still holds. */
void xddx_free_owner(unsigned long owner)
{
    for (struct block *b = P ? P->blocks : NULL, *next; b; b = next) {
        next = b->next;
        if (b->owner == owner) xddx_free(b + 1);
    }
}
void *xddx_malloc(size_t bytes) { return xddx_alloc((unsigned long)bytes, 0); }
void *xddx_calloc(size_t count, size_t bytes)
{
    if (bytes && count > (size_t)-1 / bytes) return NULL;
    return xddx_alloc((unsigned long)(count * bytes), 1);
}
void *xddx_realloc_c(void *old, size_t bytes) { return xddx_realloc(old, (unsigned long)bytes); }
char *xddx_strdup(const char *s) /* os/utils.c Xstrdup */
{
    if (!s) return NULL;
    unsigned long n = 0;
    while (s[n]) n++;
    char *copy = xddx_alloc(n + 1, 0);
    if (copy) bytes_copy(copy, s, n + 1);
    return copy;
}
void *xddx_realloc(void *old, unsigned long bytes)
{
    void *fresh = xddx_alloc(bytes, 0);
    if (fresh && old) {
        unsigned long had = ((struct block *)old - 1)->bytes;
        bytes_copy(fresh, old, had < bytes ? had : bytes);
    }
    if (fresh || !bytes) xddx_free(old);
    return fresh;
}

/* ---- messages (os/log.c, common/xf86Helper.c) ----
 * Only errors and warnings leave the port. Floating-point conversions are
 * consumed, never formatted (the kernel has no floating-point printf). */
static void platform_log(const char *format, ...)
{
    va_list args; va_start(args, format); P->sv->log(P->sv->ctx, format, args); va_end(args);
}
/* Integer-only formatting (the kernel has no floating-point printf): flags
 * '-' and '0', width, precision of %s, l/ll; %f/%e/%g consume a double and
 * print '~'. Always terminated; returns the full length (C99 vsnprintf). */
static int format_text(char *out, size_t size, const char *f, va_list args)
{
    size_t n = 0;
#define PUT(c) do { if (n + 1 < size) out[n] = (char)(c); n++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        f++;
        bool left = false, zero = false;
        for (;; f++) { if (*f == '-') left = true; else if (*f == '0') zero = true; else if (*f == ' ' || *f == '#' || *f == '+') {} else break; }
        unsigned width = 0, precision = ~0u;
        if (*f == '*') { int w = va_arg(args, int); width = w < 0 ? 0 : (unsigned)w; f++; }
        while (*f >= '0' && *f <= '9') width = width * 10 + (unsigned)(*f++ - '0');
        if (*f == '.') {
            precision = 0; f++;
            if (*f == '*') { int pr = va_arg(args, int); precision = pr < 0 ? 0 : (unsigned)pr; f++; }
            while (*f >= '0' && *f <= '9') precision = precision * 10 + (unsigned)(*f++ - '0');
        }
        int longs = 0;
        while (*f == 'l') { longs++; f++; }
        while (*f == 'h' || *f == 'z') f++;
        char digits[24];
        unsigned count = 0;
        const char *text = digits;
        bool negative = false;
        if (*f == 's') {
            text = va_arg(args, const char *);
            if (!text) text = "(null)";
            while (count < precision && text[count]) count++;
            zero = false;
        } else if (*f == 'c') {
            digits[0] = (char)va_arg(args, int); count = 1; zero = false;
        } else if (*f == 'f' || *f == 'g' || *f == 'e') {
            (void)va_arg(args, double);
            digits[0] = '~'; count = 1; zero = false;
        } else if (*f == 'd' || *f == 'i' || *f == 'u' || *f == 'x' || *f == 'X' || *f == 'p') {
            unsigned long long v;
            if (*f == 'p') v = (uintptr_t)va_arg(args, void *);
            else if (*f == 'd' || *f == 'i') {
                long long sv = longs > 1 ? va_arg(args, long long) : longs ? va_arg(args, long) : va_arg(args, int);
                negative = sv < 0; v = negative ? 0ull - (unsigned long long)sv : (unsigned long long)sv;
            } else v = longs > 1 ? va_arg(args, unsigned long long) : longs ? va_arg(args, unsigned long) : va_arg(args, unsigned int);
            unsigned base = (*f == 'd' || *f == 'i' || *f == 'u') ? 10 : 16;
            const char *set = *f == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
            char reversed[24];
            unsigned r = 0;
            do { reversed[r++] = set[v % base]; v /= base; } while (v);
            while (r) digits[count++] = reversed[--r];
        } else if (*f == '%') {
            digits[0] = '%'; count = 1;
        } else if (!*f) break;
        else { digits[0] = *f; count = 1; }
        unsigned length = count + (negative ? 1u : 0u);
        unsigned pad = width > length ? width - length : 0;
        if (!left && !zero) while (pad) { PUT(' '); pad--; }
        if (negative) PUT('-');
        if (!left && zero) while (pad) { PUT('0'); pad--; }
        for (unsigned i = 0; i < count; i++) PUT(text[i]);
        while (pad) { PUT(' '); pad--; }
    }
    if (size) out[n < size ? n : size - 1] = 0;
#undef PUT
    return (int)n;
}
#if !__STDC_HOSTED__
/* The freestanding C library subset (include/libc). */
int vsnprintf(char *out, size_t size, const char *format, va_list args) { return format_text(out, size, format, args); }
int snprintf(char *out, size_t size, const char *format, ...)
{ va_list a; va_start(a, format); int n = format_text(out, size, format, a); va_end(a); return n; }
int sprintf(char *out, const char *format, ...)
{ va_list a; va_start(a, format); int n = format_text(out, 4096, format, a); va_end(a); return n; }
int strcasecmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x != y || !x) return x - y;
    }
}
int strncasecmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        int x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x != y || !x) return x - y;
    }
    return 0;
}
char *strerror(int error) { (void)error; return (char *)"platform error"; }
/* fx-svga round 2: xf86-video-vmware VMWAREAddDisplayMode (strcpy),
 * VMWAREParseTopologyElement (strncpy, atoi). */
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) {} return r; }
char *strncpy(char *d, const char *s, size_t n)
{
    size_t i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
    return d;
}
int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
int atoi(const char *s)
{
    int v = 0, negative = 0;
    while (*s == ' ' || (*s >= '\t' && *s <= '\r')) s++;
    if (*s == '-' || *s == '+') negative = *s++ == '-';
    for (; *s >= '0' && *s <= '9'; s++) v = v * 10 + (*s - '0');
    return negative ? -v : v;
}
/* <sys/time.h> gettimeofday over the platform's microsecond clock. */
int gettimeofday(struct timeval *tv, void *tz)
{
    (void)tz;
    uint64_t us = P ? P->sv->now_us(P->sv->ctx) : 0;
    if (tv) { tv->tv_sec = (long)(us / 1000000u); tv->tv_usec = (long)(us % 1000000u); }
    return 0;
}
#endif
static void emit(MessageType type, const char *format, va_list args)
{
    if (!P) return;
    P->messages++;
    if (!P->sv->log || (type != X_ERROR && type != X_WARNING)) return;
    char out[160];
    const char *tag = type == X_ERROR ? "(EE) " : "(WW) ";
    unsigned n = 0;
    while (*tag) out[n++] = *tag++;
    format_text(out + n, sizeof(out) - n, format, args);
    char *w = out;
    for (const char *c = out; *c; c++) if (*c != '\n') *w++ = *c; /* as before: newlines dropped */
    *w = 0;
    platform_log("%s", out);
}
void xf86DrvMsg(int scrnIndex, MessageType type, const char *format, ...)
{ va_list a; va_start(a, format); emit(type, format, a); va_end(a); }
void xf86DrvMsgVerb(int scrnIndex, MessageType type, int verb, const char *format, ...)
{ va_list a; va_start(a, format); emit(type, format, a); va_end(a); }
void xf86MsgVerb(MessageType type, int verb, const char *format, ...)
{ va_list a; va_start(a, format); emit(type, format, a); va_end(a); }
void xf86Msg(MessageType type, const char *format, ...)
{ va_list a; va_start(a, format); emit(type, format, a); va_end(a); }
void xf86ErrorFVerb(int verb, const char *format, ...)
{ va_list a; va_start(a, format); emit(X_NONE, format, a); va_end(a); }
void xf86ErrorF(const char *format, ...)
{ va_list a; va_start(a, format); emit(X_NONE, format, a); va_end(a); }
void ErrorF(const char *format, ...)
{ va_list a; va_start(a, format); emit(X_NONE, format, a); va_end(a); }
void FatalError(const char *format, ...)
{
    va_list a; va_start(a, format); emit(X_ERROR, format, a); va_end(a);
    if (P && !P->fault) P->fault = "x_fatal_error";
}
int xf86GetVerbosity(void) { return 0; }
void xf86PrintChipsets(const char *drvname, const char *drvmsg, SymTabPtr chips) {}
void xf86PrintDepthBpp(ScrnInfoPtr scrp) {}
void xf86PrintModes(ScrnInfoPtr scrp) {}
void xf86ShowUnusedOptions(int scrnIndex, pointer options) {}

/* ---- device access (compiler.h, os-support) ---- */
static void poll_reset(void) { P->poll = NULL; P->polls = 0; P->poll_expired = false; }
void xddx_wait_begin(void) { if (P) poll_reset(); }
/* Weak defaults of the port link-time hooks (xddx.h). */
__attribute__((weak)) uint32_t xddx_wait_answer(const struct xddx_wait *w) { return w->done; }
__attribute__((weak)) const char *const *xddx_driver_modules(void) { return NULL; }
__attribute__((weak)) const struct xddx_wait *xddx_wait_port(unsigned long port, unsigned width) { return NULL; }
__attribute__((weak)) bool xddx_wait_keep(unsigned long port, unsigned width, uint32_t value) { return false; }
__attribute__((weak)) char **xddx_display_modes(const struct xddx_layout *l, const struct xddx_mode *m) { return NULL; }
__attribute__((weak)) bool xddx_individual_modes(void) { return false; }
/* Drivers wait on status registers in loops; some are unbounded and retrace
 * waits may spin a million reads. A run of reads of one listed register with
 * no other access in between is one wait. Past its time budget the wait is
 * answered with the value that ends the loop: an engine wait latches a fault
 * (the caller quarantines the engine), a retrace wait continues as the
 * driver does after its own timeout. */
static int poll_supervise(const struct xddx_wait *w, CARD32 *value)
{
    if (P->poll != w && !(P->poll && w->group && P->poll->group == w->group)) {
        P->poll = w; P->polls = 0; P->poll_expired = false;
        P->poll_start = P->sv->now_us(P->sv->ctx);
    }
    if (!P->poll_expired && (++P->polls & 63u) == 0) {
        uint64_t budget = w->engine ? XDDX_ENGINE_BUDGET_US : XDDX_RETRACE_BUDGET_US;
        if (P->sv->now_us(P->sv->ctx) - P->poll_start > budget) {
            P->poll_expired = true;
            if (w->engine) { P->engine_timeouts++; if (!P->fault) P->fault = "engine_timeout"; }
            else P->retrace_timeouts++;
        }
    }
    P->poll = w;
    if (!P->poll_expired) return 0;
    P->toggle = !P->toggle;
    *value = xddx_wait_answer(w) ^ (P->toggle ? w->toggle : 0);
    return 1;
}
CARD32 xddx_mmio_read(const void *base, unsigned long offset, unsigned width)
{
    const unsigned char *b = base;
    if (!P || !P->reg_map || b < P->reg_map || (unsigned long)(b - P->reg_map) + offset + width / 8 > P->reg_bytes)
        return 0xffffffffu;
    unsigned long at = (unsigned long)(b - P->reg_map) + offset;
    const struct xddx_wait *w = NULL;
    for (unsigned i = 0; i < P->driver->wait_count; i++)
        if (P->driver->waits[i].offset == at && P->driver->waits[i].width == width) w = &P->driver->waits[i];
    CARD32 value;
    if (!w) poll_reset();
    else if (poll_supervise(w, &value)) return value;
    return P->sv->reg_read(P->sv->ctx, (uint32_t)at, width);
}
void xddx_mmio_write(void *base, unsigned long offset, unsigned width, CARD32 value)
{
    unsigned char *b = base;
    if (!P || !P->reg_map || b < P->reg_map || (unsigned long)(b - P->reg_map) + offset + width / 8 > P->reg_bytes)
        return;
    poll_reset();
    P->sv->reg_write(P->sv->ctx, (uint32_t)((unsigned long)(b - P->reg_map) + offset), width, value);
}
/* A listed port-decoded status register (XDDX_WAIT_PORT) is supervised like
 * an MMIO one; any other access ends the current wait. */
static const struct xddx_wait *port_wait(unsigned long port, unsigned width)
{
    for (unsigned i = 0; i < P->driver->wait_count; i++) {
        const struct xddx_wait *w = &P->driver->waits[i];
        if ((w->offset & XDDX_WAIT_PORT) && (w->offset & 0xffffu) == port && w->width == width) return w;
    }
    return xddx_wait_port(port, width); /* a port the driver computes (fx-svga round 2) */
}
unsigned xddx_inb(unsigned long port)
{
    if (!P) return 0xff;
    const struct xddx_wait *w = port_wait(port, 8);
    CARD32 value;
    if (!w) poll_reset();
    else if (poll_supervise(w, &value)) return value & 0xff;
    return P->sv->port_in(P->sv->ctx, (uint16_t)port);
}
void xddx_outb(unsigned long port, unsigned value)
{ if (P) { poll_reset(); P->sv->port_out(P->sv->ctx, (uint16_t)port, (uint8_t)value); } }
unsigned xddx_inl(unsigned long port)
{
    if (!P) return 0xffffffffu;
    const struct xddx_wait *w = port_wait(port, 32);
    CARD32 value;
    if (!w) poll_reset();
    else if (poll_supervise(w, &value)) return value;
    if (P->sv->port_in32) return P->sv->port_in32(P->sv->ctx, (uint16_t)port);
    unsigned v = 0;
    for (unsigned b = 0; b < 4; b++) v |= (unsigned)P->sv->port_in(P->sv->ctx, (uint16_t)(port + b)) << (8 * b);
    return v;
}
void xddx_outl(unsigned long port, unsigned value)
{
    if (!P) return;
    /* The index select of a wait in progress is part of that wait. */
    if (!xddx_wait_keep(port, 32, value)) poll_reset();
    if (P->sv->port_out32) { P->sv->port_out32(P->sv->ctx, (uint16_t)port, value); return; }
    for (unsigned b = 0; b < 4; b++) P->sv->port_out(P->sv->ctx, (uint16_t)(port + b), (uint8_t)(value >> (8 * b)));
}
unsigned xddx_inw(unsigned long port)
{ return xddx_inb(port) | xddx_inb(port + 1) << 8; }
void xddx_outw(unsigned long port, unsigned value)
{ xddx_outb(port, value & 255); xddx_outb(port + 1, value >> 8); }
void xddx_bus_copy(void *dst, const void *src, int count)
{
    volatile unsigned char *d = dst;
    const volatile unsigned char *s = src;
    while (count-- > 0) *d++ = *s++;
}
int xddx_usleep(unsigned int microseconds)
{ if (P) { poll_reset(); P->sv->delay_us(P->sv->ctx, microseconds); } return 0; }
CARD32 xddx_time(void) { return P ? (CARD32)(P->sv->now_us(P->sv->ctx) / 1000) : 0; }
TimeStamp xddx_timestamp(void) { TimeStamp t = {0, xddx_time()}; return t; }

static int map(enum xddx_map_kind kind, uint64_t phys, unsigned long bytes, unsigned char **slot, unsigned long *size)
{
    void *address = NULL;
    if (*slot) return -1;
    if (P->sv->map(P->sv->ctx, kind, phys, (uint32_t)bytes, &address) || !address) return -1;
    *slot = address; *size = bytes;
    return 0;
}
int pci_device_map_range(struct pci_device *dev, pciaddr_t base, pciaddr_t size, unsigned flags, void **addr)
{
    if (!P || dev != &P->dev || !addr) return 22;
    /* Video memory is what drivers map write-combined; otherwise the first
     * mapping is the register aperture and a further one video memory
     * (xf86-video-tdfx TDFXMapMem maps BAR0 then BAR1, both only
     * PCI_DEV_MAP_FLAG_WRITABLE; fx-gap61 tdfxddx). The platform validates
     * the physical range. */
    bool frame = (flags & PCI_DEV_MAP_FLAG_WRITE_COMBINE) || P->reg_map;
    if (frame ? map(XDDX_MAP_FRAMEBUFFER, base, (unsigned long)size, &P->fb_map, &P->fb_bytes)
              : map(XDDX_MAP_REGISTERS, base, (unsigned long)size, &P->reg_map, &P->reg_bytes)) return 12;
    *addr = frame ? P->fb_map : P->reg_map;
    return 0;
}
/* pciaccess 0.12 pci_device_map_legacy: only the 64 KiB VGA window (A0000h)
 * that drivers map for planar font and bank access. */
int pci_device_map_legacy(struct pci_device *dev, pciaddr_t base, pciaddr_t size, unsigned flags, void **addr)
{
    if (!P || dev != &P->dev || !addr) return 22;
    *addr = NULL;
    if (base != 0xA0000 || size != 0x10000 || map(XDDX_MAP_VGA, base, (unsigned long)size, &P->vga_map, &P->vga_bytes)) return 12;
    *addr = P->vga_map;
    return 0;
}
int pci_device_unmap_legacy(struct pci_device *dev, void *memory, pciaddr_t size)
{
    if (P && memory && memory == P->vga_map) {
        P->sv->unmap(P->sv->ctx, XDDX_MAP_VGA, memory, (uint32_t)P->vga_bytes);
        P->vga_map = NULL; P->vga_bytes = 0;
    }
    return 0;
}
int pci_device_unmap_range(struct pci_device *dev, void *memory, pciaddr_t size)
{
    if (!P || !memory) return 0; /* upstream unmaps a framebuffer PreInit never mapped */
    if (memory == P->reg_map) {
        P->sv->unmap(P->sv->ctx, XDDX_MAP_REGISTERS, memory, (uint32_t)P->reg_bytes);
        P->reg_map = NULL; P->reg_bytes = 0;
    } else if (memory == P->fb_map) {
        P->sv->unmap(P->sv->ctx, XDDX_MAP_FRAMEBUFFER, memory, (uint32_t)P->fb_bytes);
        P->fb_map = NULL; P->fb_bytes = 0;
    }
    return 0;
}
/* libpciaccess copies the whole ROM. The drivers ported so far search a
 * historical 1024-byte prefix unless rom_size declares a larger buffer. */
int pci_device_read_rom(struct pci_device *dev, void *buffer)
{
    if (!P || dev!=&P->dev || !P->sv->rom || !buffer) return 19;
    /* A driver that sets rom_size (SiS) supplies a buffer of that size.
     * Older ports leave it zero and keep their historical 1024-byte prefix. */
    pciaddr_t bytes=dev->rom_size ? dev->rom_size : 1024;
    if(bytes<3 || bytes>131072) return 22;
    int e=P->sv->rom(P->sv->ctx,buffer,(unsigned)bytes);
    if(!e) {
        const uint8_t *b=buffer;
        unsigned size=(unsigned)b[2]*512;
        P->bios_bytes=size<bytes ? size : (unsigned)bytes;
    }
    return e ? 5 : 0;
}
unsigned int xddx_video_bios(void *scrn, unsigned char *bios, unsigned int max)
{
    ScrnInfoPtr s = scrn;
    if (!P || !P->sv->rom || !bios || max < 3) return 0;
    for (unsigned int i = 0; i < max; i++) bios[i] = 0;
    if (P->sv->rom(P->sv->ctx, bios, max)) {
        for (unsigned int i = 0; i < max; i++) bios[i] = 0;
        return 0;
    }
    if (bios[0] != 0x55U || bios[1] != 0xAAU || !bios[2]) {
        /* The drivers' message for an int10 copy that fails the same test. */
        xf86DrvMsg(s ? s->scrnIndex : 0, X_WARNING, "Unable to correctly retrieve adapter BIOS.\n");
        for (unsigned int i = 0; i < max; i++) bios[i] = 0;
        return 0;
    }
    unsigned int size = (unsigned int)bios[2] << 9;
    if (size > max) size = max;
    for (unsigned int i = size; i < max; i++) bios[i] = 0;
    P->bios_bytes = size;
    return size;
}
/* pciaccess configuration space of the port's own function, through the
 * optional platform config_read service (fx-gap61 tdfxddx). The value is
 * zeroed first: drivers that ignore the result (xf86-video-tdfx
 * TDFXInitChips) then see 0, never stack contents. */
struct pci_catalogue { struct pci_device dev; struct pci_catalogue *next; };
int pci_device_cfg_read_u32(struct pci_device *dev, uint32_t *v, pciaddr_t o)
{
    if (v) *v = 0;
    if (!P || !v || (o & 3) || o > 252) return 22;
    if (dev == &P->dev && P->sv->config_read)
        return P->sv->config_read(P->sv->ctx, (unsigned)o, v) ? 5 : 0;
    for (struct pci_catalogue *c=P->pci_devices; c; c=c->next) if (dev == &c->dev) {
        int e=P->sv->pci_read ? P->sv->pci_read(P->sv->ctx, dev->bus, dev->dev, dev->func, (unsigned)o, v) : -19;
        if (e && !P->fault) P->fault="pci_read_failed";
        return e ? 5 : 0;
    }
    return 19;
}
int pci_device_cfg_read_u8(struct pci_device *dev, uint8_t *v, pciaddr_t o)
{
    uint32_t dword;
    if (v) *v = 0;
    if (!v || o > 255) return 22;
    int e = pci_device_cfg_read_u32(dev, &dword, o & ~(pciaddr_t)3);
    if (!e) *v = (uint8_t)(dword >> (8 * (o & 3)));
    return e;
}
/* Configuration writes are the platform's (BIOS assignment): refused and
 * counted. xf86-video-tdfx TDFXInitChips rewrites BAR0/BAR1 with the values
 * it read and the decode/snoop register; for one chip the refusal leaves the
 * BIOS assignment, which those writes would reproduce. */
int pci_device_cfg_write_u32(struct pci_device *dev, uint32_t v, pciaddr_t o)
{
    if (!P || o>252 || (o&3)) return 22;
    P->config_writes++;
    for (struct pci_catalogue *c=P->pci_devices;c;c=c->next) if (dev==&c->dev) {
        int e=P->sv->pci_write ? P->sv->pci_write(P->sv->ctx,dev->bus,dev->dev,dev->func,(unsigned)o,32,v) : -19;
        if(e && !P->fault) P->fault="pci_write_refused";
        return e ? 19 : 0;
    }
    return 19;
}
pointer xf86MapDomainMemory(int ScreenNum, int Flags, struct pci_device *dev, ADDRESS Base, unsigned long Size)
{
    if (!P || Base != 0xA0000 || map(XDDX_MAP_VGA, Base, Size, &P->vga_map, &P->vga_bytes)) return NULL;
    return P->vga_map;
}
void xf86UnMapVidMem(int screenNum, pointer base, unsigned long size)
{
    if (P && base && base == P->vga_map) {
        P->sv->unmap(P->sv->ctx, XDDX_MAP_VGA, base, (uint32_t)P->vga_bytes);
        P->vga_map = NULL; P->vga_bytes = 0;
    }
}

/* ---- configuration: one PCI entity, one device section, Option list ---- */
int xf86NameCmp(const char *s1, const char *s2) /* parser/scan.c: case, space, tab, underscore insensitive */
{
    if (!s1 || !*s1) return s2 && *s2 ? 1 : 0;
    if (!s2) return -1;
    for (;;) {
        while (*s1 == '_' || *s1 == ' ' || *s1 == '\t') s1++;
        while (*s2 == '_' || *s2 == ' ' || *s2 == '\t') s2++;
        char a = *s1, b = *s2;
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b) return a - b;
        if (!a) return 0;
        s1++; s2++;
    }
}
const char *xf86TokenToString(SymTabPtr table, int token)
{
    for (int i = 0; table[i].token >= 0; i++) if (table[i].token == token) return table[i].name;
    return NULL;
}
int xf86StringToToken(SymTabPtr table, const char *string)
{
    if (!string) return -1;
    int i;
    for (i = 0; table[i].token >= 0 && xf86NameCmp(string, table[i].name); i++) {}
    return table[i].token;
}
/* xf86Helper.c:1444-1445 and :1583 (xorg-server 1.7.7): both lists are NULL
 * unless something is found; drivers free them only when non-NULL
 * (xf86-video-sis SISProbe frees usedChipsXGI after a vendor mismatch;
 * fx-svga round 4 found it as a 32-bit SIGSEGV after the integration merge). */
int xf86MatchDevice(const char *drivername, GDevPtr **driversectlist)
{
    if (driversectlist) *driversectlist = NULL;
    if (!P || !driversectlist) return 0;
    GDevPtr *list = xnfcalloc(sizeof(GDevPtr), 2);
    if (!list) return 0;
    list[0] = &P->screens[0].device;
    *driversectlist = list;
    return 1;
}
int xf86MatchPciInstances(const char *driverName, int vendorID, SymTabPtr chipsets,
                          PciChipsets *PCIchipsets, GDevPtr *devList, int numDevs,
                          DriverPtr drvp, int **foundEntities)
{
    *foundEntities = NULL;
    if (!P || P->pci.vendor != vendorID) return 0;
    for (PciChipsets *c = PCIchipsets; c->PCIid != -1; c++) {
        if (c->PCIid != P->pci.device) continue;
        int *found = xnfcalloc(sizeof(int), 1);
        if (!found) return 0;
        found[0] = 0;
        *foundEntities = found;
        return 1;
    }
    return 0;
}
/* common/xf86Bus.c xf86EnableDisableFBAccess clips the root window away
 * while the framebuffer is not accessible; there are no X windows here. */
void xf86EnableDisableFBAccess(int scrnIndex, Bool enable) {}
ScrnInfoPtr xf86ConfigPciEntity(ScrnInfoPtr pScrn, int scrnFlag, int entityIndex, PciChipsets *p_chip,
                                void *dummy, EntityProc init, EntityProc enter, EntityProc leave, pointer private)
{
    /* One ScrnInfoRec per screen configuration the port prepared. */
    if (!P) return NULL;
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) {
        struct xddx_screen *s = &P->screens[i];
        if (!s->used || s->scrn) continue;
        ScrnInfoPtr scrn = xnfcalloc(sizeof(ScrnInfoRec), 1);
        if (!scrn) return NULL;
        scrn->privates = xnfcalloc(sizeof(DevUnion), 8);
        scrn->entityList = xnfcalloc(sizeof(int), 1);
        scrn->entityInstanceList = xnfcalloc(sizeof(int), 1);
        if (!scrn->privates || !scrn->entityList || !scrn->entityInstanceList) return NULL;
        scrn->scrnIndex = (int)i;
        scrn->origIndex = (int)i;
        scrn->numEntities = 1;
        scrn->entityList[0] = entityIndex;
        scrn->imageByteOrder = IMAGE_BYTE_ORDER;
        scrn->bitmapBitOrder = BITMAP_BIT_ORDER;
        scrn->bitmapScanlineUnit = 32;
        scrn->bitmapScanlinePad = 32;
        scrn->confScreen = &s->conf;
        scrn->display = &s->display;
        scrn->pScreen = &s->screen;
        scrn->drv = P->driver->driver;
        /* common/xf86Init.c:1034 (InitOutput) gives every screen the
         * server's default (fx-svga round 2: xf86-video-vmware
         * VMWAREModeInit calls it around a mode change). */
        scrn->EnableDisableFBAccess = xf86EnableDisableFBAccess;
        s->screen.myNum = (int)i;
        s->scrn = scrn;
        screens[i] = scrn;
        if (screenInfo.numScreens <= (int)i) screenInfo.numScreens = (int)i + 1;
        screenInfo.screens[i] = &s->screen;
        return scrn;
    }
    return NULL;
}
EntityInfoPtr xf86GetEntityInfo(int entityIndex)
{
    EntityInfoPtr e = xnfcalloc(sizeof(EntityInfoRec), 1);
    if (!e || !P) return e;
    e->index = entityIndex;
    e->location.type = BUS_PCI;
    e->location.id.pci = &P->dev;
    e->chipset = P->pci.device;
    e->active = TRUE;
    e->device = &P->screens[0].device;
    return e;
}
struct pci_device *xf86GetPciInfoForEntity(int entityIndex) { return P ? &P->dev : NULL; }
Bool xf86IsPrimaryPci(struct pci_device *pPci) { return P && P->pci.primary; }
int xf86AllocateScrnInfoPrivateIndex(void) { return P ? P->private_indexes++ : 0; }
pointer xf86LoadSubModule(ScrnInfoPtr pScrn, const char *name)
{
    /* Built into the port: vgahw, fb, xaa, ramdac, shadowfb, i2c. The video
     * BIOS (vbe, int10) and DDC probing belong to the CiukiOS firmware broker
     * and monitor service; like a server without those modules, the driver
     * then skips them. */
    static const char *const present[] = {"vgahw", "fb", "xaa", "ramdac", "shadowfb", "i2c"};
    for (unsigned i = 0; i < sizeof(present) / sizeof(*present); i++)
        if (!xf86NameCmp(name, present[i])) return (pointer)1;
    /* Further registration-only modules the driver descriptor names. */
    for (const char *const *m = xddx_driver_modules(); m && *m; m++)
        if (!xf86NameCmp(name, *m)) return (pointer)1;
    return NULL;
}
void xf86CollectOptions(ScrnInfoPtr pScrn, pointer extraOpts) { pScrn->options = P; }
pointer xf86FindOption(pointer options, const char *name) { return NULL; }
void xf86MarkOptionUsedByName(pointer options, const char *name) {}
/* ValueUnion's Bool member is named `bool`; all members share offset 0. */
static Bool *option_bool(OptionInfoPtr o) { return (Bool *)&o->value; }
static const char *option_value(const char *name)
{
    for (unsigned i = 0; P && i < P->option_count; i++)
        if (!xf86NameCmp(P->options[i].name, name)) return P->options[i].value ? P->options[i].value : "";
    return NULL;
}
static int number(const char *s, int *out)
{
    int v = 0, any = 0;
    for (; *s >= '0' && *s <= '9'; s++) { v = v * 10 + (*s - '0'); any = 1; }
    *out = v;
    return any && !*s;
}
void xf86ProcessOptions(int scrnIndex, pointer options, OptionInfoPtr optinfo) /* common/xf86Option.c ParseOptionValue */
{
    for (OptionInfoPtr o = optinfo; o->name; o++) {
        const char *v = option_value(o->name);
        o->found = FALSE;
        if (!v) continue;
        int n = 0;
        switch (o->type) {
        case OPTV_INTEGER:
            if (number(v, &n)) { o->value.num = n; o->found = TRUE; }
            break;
        /* String values: in the X server they are the screen's option list
         * strings on the server heap (xf86Option.c:515-528 of 1.7.7, the list
         * xf86CollectOptions built), and drivers may free what
         * xf86GetOptValString returned (xf86-video-vmware VMWAREScreenInit,
         * vmware.c:1356 and :1369; fx-svga round 2). Here each one is a heap
         * copy of the platform's value; one the driver keeps goes with the
         * configuration's other blocks. */
        case OPTV_STRING:
            if (*v && (o->value.str = xddx_strdup(v))) o->found = TRUE;
            break;
        case OPTV_ANYSTR:
            if ((o->value.str = xddx_strdup(v))) o->found = TRUE;
            break;
        case OPTV_BOOLEAN:
            if (!*v || !xf86NameCmp(v, "1") || !xf86NameCmp(v, "on") || !xf86NameCmp(v, "true") || !xf86NameCmp(v, "yes")) { *option_bool(o) = TRUE; o->found = TRUE; }
            else if (!xf86NameCmp(v, "0") || !xf86NameCmp(v, "off") || !xf86NameCmp(v, "false") || !xf86NameCmp(v, "no")) { *option_bool(o) = FALSE; o->found = TRUE; }
            break;
        case OPTV_FREQ: /* the port's option values are kHz */
            if (number(v, &n)) { o->value.freq.freq = (double)n; o->value.freq.units = OPTUNITS_KHZ; o->found = TRUE; }
            break;
        default:
            break;
        }
    }
}
static OptionInfoPtr option(const OptionInfoRec *table, int token)
{
    for (const OptionInfoRec *o = table; o && o->name; o++) if (o->token == token) return (OptionInfoPtr)o;
    return NULL;
}
Bool xf86IsOptionSet(const OptionInfoRec *table, int token)
{ OptionInfoPtr o = option(table, token); return o && o->found; }
char *xf86GetOptValString(const OptionInfoRec *table, int token)
{ OptionInfoPtr o = option(table, token); return o && o->found ? o->value.str : NULL; }
Bool xf86GetOptValInteger(const OptionInfoRec *table, int token, int *value)
{ OptionInfoPtr o = option(table, token); if (!o || !o->found) return FALSE; *value = o->value.num; return TRUE; }
Bool xf86GetOptValBool(const OptionInfoRec *table, int token, Bool *value)
{ OptionInfoPtr o = option(table, token); if (!o || !o->found) return FALSE; *value = *option_bool(o); return TRUE; }
Bool xf86ReturnOptValBool(const OptionInfoRec *table, int token, Bool def)
{ OptionInfoPtr o = option(table, token); return o && o->found ? *option_bool(o) : def; }
Bool xf86GetOptValFreq(const OptionInfoRec *table, int token, OptFreqUnits expectedUnits, double *value)
{
    OptionInfoPtr o = option(table, token);
    if (!o || !o->found) return FALSE;
    double khz = o->value.freq.freq;
    *value = expectedUnits == OPTUNITS_MHZ ? khz / 1000.0 : expectedUnits == OPTUNITS_HZ ? khz * 1000.0 : khz;
    return TRUE;
}

/* ---- depth, weight, visual (common/xf86Helper.c) ---- */
Bool xf86SetDepthBpp(ScrnInfoPtr scrp, int depth, int dummy, int fbbpp, int depth24flags)
{
    struct xddx_screen *s = xddx_screen(scrp);
    if (!s) return FALSE;
    scrp->depth = (int)s->layout.depth;
    scrp->bitsPerPixel = (int)s->layout.bpp;
    scrp->depthFrom = scrp->bitsPerPixelFrom = X_CONFIG;
    if (scrp->depth == 24) {
        if (scrp->bitsPerPixel != 24 && scrp->bitsPerPixel != 32) return FALSE;
        if (scrp->bitsPerPixel == 24 && !(depth24flags & Support24bppFb)) return FALSE;
        if (scrp->bitsPerPixel == 32 && !(depth24flags & Support32bppFb)) return FALSE;
        scrp->pixmap24 = scrp->bitsPerPixel == 24 ? Pix24Use24 : Pix24Use32;
    } else if ((scrp->depth == 8 && scrp->bitsPerPixel != 8) ||
               ((scrp->depth == 15 || scrp->depth == 16) && scrp->bitsPerPixel != 16)) return FALSE;
    scrp->fbFormat.depth = (CARD8)scrp->depth;
    scrp->fbFormat.bitsPerPixel = (CARD8)scrp->bitsPerPixel;
    scrp->fbFormat.scanlinePad = 32;
    return TRUE;
}
int xf86GetBppFromDepth(ScrnInfoPtr pScrn, int depth)
{ return depth == 24 ? pScrn->bitsPerPixel : depth > 8 ? 16 : 8; }
Bool xf86SetWeight(ScrnInfoPtr scrp, rgb weight, rgb mask)
{
    scrp->weight.red = scrp->weight.green = scrp->weight.blue = 0;
    if (weight.red > 0 && weight.green > 0 && weight.blue > 0) scrp->weight = weight;
    else switch (scrp->depth) {
    case 1: case 4: case 8:
        scrp->weight.red = scrp->weight.green = scrp->weight.blue = scrp->rgbBits; break;
    case 15:
        scrp->weight.red = scrp->weight.green = scrp->weight.blue = 5; break;
    case 16:
        scrp->weight.red = scrp->weight.blue = 5; scrp->weight.green = 6; break;
    case 24:
        scrp->weight.red = scrp->weight.green = scrp->weight.blue = 8; break;
    }
    if (scrp->depth > 8 && scrp->depth != (int)(scrp->weight.red + scrp->weight.green + scrp->weight.blue)) return FALSE;
    if (scrp->depth > 8 && scrp->weight.red) {
        scrp->rgbBits = (int)scrp->weight.red;
        if ((int)scrp->weight.green > scrp->rgbBits) scrp->rgbBits = (int)scrp->weight.green;
        if ((int)scrp->weight.blue > scrp->rgbBits) scrp->rgbBits = (int)scrp->weight.blue;
    }
    scrp->offset.red = scrp->weight.green + scrp->weight.blue;
    scrp->offset.green = scrp->weight.blue;
    scrp->offset.blue = 0;
    scrp->mask.red = ((1u << scrp->weight.red) - 1) << scrp->offset.red;
    scrp->mask.green = ((1u << scrp->weight.green) - 1) << scrp->offset.green;
    scrp->mask.blue = (1u << scrp->weight.blue) - 1;
    return TRUE;
}
Bool xf86SetDefaultVisual(ScrnInfoPtr scrp, int visual)
{
    scrp->defaultVisual = visual >= 0 ? visual : scrp->depth > 8 ? TrueColor : PseudoColor;
    return TRUE;
}
const char *xf86GetVisualName(int visual)
{
    static const char *const names[] = {"StaticGray", "GrayScale", "StaticColor", "PseudoColor", "TrueColor", "DirectColor"};
    return visual >= 0 && visual <= DirectColor ? names[visual] : NULL;
}
Bool xf86SetGamma(ScrnInfoPtr scrp, Gamma newGamma)
{
    /* No monitor or config gamma: xf86SetGamma selects 1.0 for each gun. */
    scrp->gamma.red = 1.0f; scrp->gamma.green = 1.0f; scrp->gamma.blue = 1.0f;
    return TRUE;
}
void xf86SetDpi(ScrnInfoPtr pScrn, int x, int y) { pScrn->xDpi = pScrn->yDpi = 75; }
Bool xf86GetFlipPixels(void) { return FALSE; }
Bool xf86IsUnblank(int mode)
{ return !(mode == SCREEN_SAVER_ON || mode == SCREEN_SAVER_CYCLE); }

/* ---- modes (common/xf86Mode.c, modes/xf86Modes.c) ---- */
void xf86SetModeCrtc(DisplayModePtr p, int adjustFlags)
{
    if ((p == NULL) || ((p->type & M_T_CRTC_C) == M_T_BUILTIN)) return;
    p->CrtcHDisplay = p->HDisplay;
    p->CrtcHSyncStart = p->HSyncStart;
    p->CrtcHSyncEnd = p->HSyncEnd;
    p->CrtcHTotal = p->HTotal;
    p->CrtcHSkew = p->HSkew;
    p->CrtcVDisplay = p->VDisplay;
    p->CrtcVSyncStart = p->VSyncStart;
    p->CrtcVSyncEnd = p->VSyncEnd;
    p->CrtcVTotal = p->VTotal;
    if (p->Flags & V_INTERLACE) {
        if (adjustFlags & INTERLACE_HALVE_V) {
            p->CrtcVDisplay /= 2;
            p->CrtcVSyncStart /= 2;
            p->CrtcVSyncEnd /= 2;
            p->CrtcVTotal /= 2;
        }
        p->CrtcVTotal |= 1;
    }
    if (p->Flags & V_DBLSCAN) {
        p->CrtcVDisplay *= 2;
        p->CrtcVSyncStart *= 2;
        p->CrtcVSyncEnd *= 2;
        p->CrtcVTotal *= 2;
    }
    if (p->VScan > 1) {
        p->CrtcVDisplay *= p->VScan;
        p->CrtcVSyncStart *= p->VScan;
        p->CrtcVSyncEnd *= p->VScan;
        p->CrtcVTotal *= p->VScan;
    }
    p->CrtcVBlankStart = min(p->CrtcVSyncStart, p->CrtcVDisplay);
    p->CrtcVBlankEnd = max(p->CrtcVSyncEnd, p->CrtcVTotal);
    p->CrtcHBlankStart = min(p->CrtcHSyncStart, p->CrtcHDisplay);
    p->CrtcHBlankEnd = max(p->CrtcHSyncEnd, p->CrtcHTotal);
    p->CrtcHAdjusted = FALSE;
    p->CrtcVAdjusted = FALSE;
}
void xf86SetCrtcForModes(ScrnInfoPtr scrp, int adjustFlags)
{
    scrp->adjustFlags = adjustFlags;
    DisplayModePtr p = scrp->modes;
    if (p == NULL) return;
    do {
        xf86SetModeCrtc(p, adjustFlags);
        p = p->next;
    } while (p != NULL && p != scrp->modes);
}
void xf86PruneDriverModes(ScrnInfoPtr scrp) {}
/* The checks xf86ValidateModes applies to a default mode for a programmable
 * clock, a forced virtual width and an automatic virtual height, in its
 * order; then the driver's own ValidMode. The result list is circular. */
/* xf86Mode.c xf86InitialCheckModeForDriver, the part a programmable-clock
 * driver sees: CRTC timings derived with INTERLACE_HALVE_V, SynthClock =
 * Clock, then the driver's ValidMode(MODECHECK_INITIAL). A driver may adapt
 * the Crtc* timings, SynthClock and Clock here (panel stretching). */
/* Monitor checks follow xorg-server 1.7.7 common/xf86Mode.c and
 * modes/xf86Modes.c. Preserve float rounding at the original boundaries. */
double xf86ModeHSync(const DisplayModeRec *m)
{
    return m->HSync > 0 ? m->HSync : m->HTotal > 0 ? (float)m->Clock/(float)m->HTotal : 0;
}
double xf86ModeVRefresh(const DisplayModeRec *m)
{
    if(m->VRefresh>0) return m->VRefresh;
    if(m->HTotal<=0 || m->VTotal<=0) return 0;
    double hz=m->Clock*1000.0/m->HTotal/m->VTotal;
    if(m->Flags & V_INTERLACE) hz*=2;
    if(m->Flags & V_DBLSCAN) hz/=2;
    if(m->VScan>1) hz/=(float)m->VScan;
    return hz;
}
ModeStatus xf86CheckModeForMonitor(DisplayModePtr m,MonPtr monitor)
{
    if(!m || !monitor) return MODE_ERROR;
    if(m->HDisplay<=0 || m->HDisplay>m->HSyncStart || m->HSyncStart>=m->HSyncEnd || m->HSyncEnd>=m->HTotal)
        return MODE_H_ILLEGAL;
    if(m->VDisplay<=0 || m->VDisplay>m->VSyncStart || m->VSyncStart>=m->VSyncEnd || m->VSyncEnd>=m->VTotal)
        return MODE_V_ILLEGAL;
    float hz=(float)xf86ModeHSync(m);
    int i;
    if(monitor->nHsync>MAX_HSYNC || monitor->nVrefresh>MAX_VREFRESH) return MODE_ERROR;
    for(i=0;i<monitor->nHsync;i++) if(hz>monitor->hsync[i].lo*(1-SYNC_TOLERANCE) &&
        hz<monitor->hsync[i].hi*(1+SYNC_TOLERANCE)) break;
    if(monitor->nHsync>0 && i==monitor->nHsync) return MODE_HSYNC;
    hz=(float)xf86ModeVRefresh(m);
    for(i=0;i<monitor->nVrefresh;i++) if(hz>monitor->vrefresh[i].lo*(1-SYNC_TOLERANCE) &&
        hz<monitor->vrefresh[i].hi*(1+SYNC_TOLERANCE)) break;
    if(monitor->nVrefresh>0 && i==monitor->nVrefresh) return MODE_VSYNC;
    if(m->Flags & V_INTERLACE) m->CrtcVTotal=m->VTotal|=1;
    bool reduced=(((m->HDisplay*5/4)&~7)>m->HTotal) && m->HTotal-m->HDisplay==160 &&
        m->HSyncEnd-m->HDisplay==80 && m->HSyncEnd-m->HSyncStart==32 && m->VSyncStart-m->VDisplay==3;
    if(reduced && !monitor->reducedblanking && !(m->type & M_T_DRIVER)) return MODE_NO_REDUCED;
    if(monitor->maxPixClock && m->Clock>monitor->maxPixClock) return MODE_CLOCK_HIGH;
    return MODE_OK;
}
static ModeStatus initial_check(ScrnInfoPtr scrp, DisplayModePtr m)
{
    if (m->HDisplay <= 0 || m->HDisplay > m->HSyncStart || m->HSyncStart >= m->HSyncEnd || m->HSyncEnd >= m->HTotal)
        return MODE_H_ILLEGAL;
    if (m->VDisplay <= 0 || m->VDisplay > m->VSyncStart || m->VSyncStart >= m->VSyncEnd || m->VSyncEnd >= m->VTotal)
        return MODE_V_ILLEGAL;
    xf86SetModeCrtc(m, INTERLACE_HALVE_V);
    m->SynthClock = m->Clock;
    return scrp->ValidMode(scrp->scrnIndex, m, FALSE, MODECHECK_INITIAL);
}
int xf86ValidateModes(ScrnInfoPtr scrp, DisplayModePtr availModes, char **modeNames,
                      ClockRangePtr clockRanges, int *linePitches, int minPitch, int maxPitch,
                      int pitchInc, int minHeight, int maxHeight, int virtualX, int virtualY,
                      int apertureSize, LookupModeFlags strategy)
{
    if (!scrp || !availModes || !clockRanges || pitchInc <= 0 || pitchInc % scrp->bitsPerPixel) return -1;
    int pitch = virtualX > minPitch ? virtualX : minPitch;
    if (virtualX <= 0 || pitch > maxPitch) return -1;
    int bytes = (scrp->bitsPerPixel + 7) / 8, count = 0, height = 0;
    DisplayModePtr first = NULL, last = NULL;
    for (DisplayModePtr m = availModes; m; m = m->next) {
        m->status = MODE_OK;
        if (m->HDisplay > virtualX) m->status = MODE_VIRTUAL_X;
        else if (virtualY > 0 && m->VDisplay > virtualY) m->status = MODE_VIRTUAL_Y;
        else if (m->VDisplay > maxHeight) m->status = MODE_VIRTUAL_Y;
        else if ((m->Flags & V_INTERLACE) && !clockRanges->interlaceAllowed) m->status = MODE_NO_INTERLACE;
        else if ((m->Flags & V_DBLSCAN) && !clockRanges->doubleScanAllowed) m->status = MODE_NO_DBLESCAN;
        else if (m->Clock < clockRanges->minClock) m->status = MODE_CLOCK_LOW;
        else if (m->Clock > clockRanges->maxClock) m->status = MODE_CLOCK_HIGH;
        else if (scrp->ValidMode && (m->status = initial_check(scrp, m)) != MODE_OK) {}
        else if (m->Clock < clockRanges->minClock) m->status = MODE_CLOCK_LOW;   /* the driver may set its */
        else if (m->Clock > clockRanges->maxClock) m->status = MODE_CLOCK_HIGH;  /* panel clock (Mach64) */
        else if (scrp->monitor && (m->status = xf86CheckModeForMonitor(m,scrp->monitor)) != MODE_OK) {}
        else if (P && P->sv->timing_allowed && !P->sv->timing_allowed(P->sv->ctx,(uint32_t)m->Clock*1000u,
                 (unsigned)m->HTotal,(unsigned)m->VTotal)) m->status=MODE_BAD;
        else if (scrp->maxHValue > 0 && m->HTotal > scrp->maxHValue) m->status = MODE_BAD_HVALUE;
        else if (scrp->maxVValue > 0 && m->VTotal > scrp->maxVValue) m->status = MODE_BAD_VVALUE;
        /* xf86InitialCheckModeForDriver's xf86CheckModeSize: the frame must fit
         * in videoRam. The aperture limit applies when the driver gives one;
         * xf86-video-tdfx passes a negative availableMem, which the real
         * server's miScanLineWidth ignores for linear (unbanked) formats. */
        else if (scrp->videoRam > 0 && (long)pitch * (m->VDisplay - 1) * bytes + (long)m->HDisplay * bytes >
                 (long)scrp->videoRam * 1024) m->status = MODE_MEM;
        else if (apertureSize > 0 && (long)pitch * m->VDisplay * bytes > (long)apertureSize) m->status = MODE_MEM;
        else if (scrp->ValidMode) m->status = scrp->ValidMode(scrp->scrnIndex, m, FALSE, MODECHECK_FINAL);
        if (m->status != MODE_OK) continue;
        if (m->VDisplay > height) height = m->VDisplay;
        m->prev = last;
        if (last) last->next = m; else first = m;
        last = m;
        count++;
    }
    if (!count) { scrp->modes = NULL; return 0; }
    /* hw/xfree86/common/xf86Mode.c:1463-1475 (fx-svga round 2): the modes the
     * Display subsection names head the list, in its order; the others
     * follow. Drivers take their initial mode and virtual size from the head
     * (xf86-video-vmware VMWAREPreInit: pScrn->modes->HDisplay/VDisplay).
     * Without names (every earlier port) the order is unchanged. */
    if (modeNames && *modeNames) {
        DisplayModePtr head = NULL, tail = NULL;
        last->next = NULL;
        for (int i = 0; modeNames[i]; i++) {
            for (DisplayModePtr m = first, next; m; m = next) {
                next = m->next;
                if (!m->name || strcmp(m->name, modeNames[i])) continue;
                if (m->prev) m->prev->next = m->next; else first = m->next;
                if (m->next) m->next->prev = m->prev; else last = m->prev;
                m->prev = tail; m->next = NULL;
                if (tail) tail->next = m; else head = m;
                tail = m;
            }
        }
        if (head) {
            tail->next = first;
            if (first) first->prev = tail; else last = tail;
            first = head;
        }
    }
    /* availModes was the pool's forward chain; relink only the valid ones. */
    last->next = first;
    first->prev = last;
    scrp->modes = first;
    scrp->virtualX = virtualX;
    scrp->virtualY = virtualY > 0 ? virtualY : height < minHeight ? minHeight : height;
    scrp->displayWidth = pitch;
    scrp->virtualFrom = X_CONFIG;
    return count;
}

/* ---- screen objects (dix, mi, fb): registrations only ---- */
void miClearVisualTypes(void) {}
Bool miSetVisualTypes(int depth, int visuals, int bitsPerRGB, int preferredVis) { return TRUE; }
Bool miSetPixmapDepths(void) { return TRUE; }
int miGetDefaultVisualMask(int depth) { return depth == 8 ? PseudoColorMask | StaticColorMask | TrueColorMask | DirectColorMask | StaticGrayMask | GrayScaleMask : TrueColorMask | DirectColorMask; }
Bool miCreateDefColormap(ScreenPtr pScreen) { return TRUE; }
void miInitializeBackingStore(ScreenPtr pScreen) {}
Bool miDCInitialize(ScreenPtr pScreen, miPointerScreenFuncPtr funcs) { return TRUE; }
static Bool close_screen(int index, ScreenPtr pScreen) { return TRUE; }
void NoopDDA(void) {}
/* mi/miline.h: the zero-width line bias is a GC-layer registration; no
 * CiukiOS client draws lines through XAA. */
void miSetZeroLineBias(ScreenPtr pScreen, unsigned int bias) {}
void SetTimeSinceLastInputEvent(void) {}
int xddx_pixmap_byte_pad(int width, int depth)
{
    int bpp = depth == 1 ? 1 : depth <= 8 ? 8 : depth <= 16 ? 16 : 32;
    return ((width * bpp + 31) >> 5) << 2;
}
/* common/xf86Init.c: CiukiOS never ends the server process under a driver. */
Bool xf86ServerIsExiting(void) { return FALSE; }
/* common/xf86Helper.c: the loader's driver list; the port calls the
 * DriverRec directly (server.c). */
void xf86AddDriver(DriverPtr driver, pointer module, int flags) {}
/* loader/loadmod.c: whether a symbol is resolvable. The port has no
 * loader; the built-in server modules' entry points a driver asks for are. */
Bool xf86LoaderCheckSymbol(const char *name)
{
    static const char *const built_in[] = {"vgaHWFreeHWRec", "vgaHWGetHWRec", "vgaHWSetStdFuncs"};
    for (unsigned i = 0; name && i < sizeof(built_in) / sizeof(*built_in); i++) {
        const char *a = name, *b = built_in[i];
        while (*a && *a == *b) { a++; b++; }
        if (*a == *b) return TRUE;
    }
    return FALSE;
}
/* dix/events.c UpdateCurrentTime: currentTime is read from the platform
 * clock whenever it is used (xddx_timestamp). */
void UpdateCurrentTime(void) {}
/* fb/fbscreen.c fbGetScreenPixmap and mi/miscrinit.c miModifyPixmapHeader:
 * the screen pixmap only records the frame the driver gives it. */
static PixmapPtr get_screen_pixmap(ScreenPtr pScreen) { return &pScreen->pixmap; }
static void block_handler(int index, pointer data, pointer timeout, pointer mask) {}
static void wakeup_handler(int index, pointer data, unsigned long result, pointer mask) {}
static Bool modify_pixmap_header(PixmapPtr pixmap, int width, int height, int depth, int bpp, int devKind, pointer bits)
{
    if (!pixmap) return FALSE;
    if (devKind > 0) pixmap->devKind = devKind;
    if (bits) pixmap->devPrivate.ptr = bits;
    return TRUE;
}
/* fbGetImage, fbCopyWindow: registrations a driver may wrap (fx-svga round
 * 2). fbScreenInit assigns them. */
static void get_image(DrawablePtr d, int sx, int sy, int w, int h, unsigned int format, unsigned long planes, char *out) {}
static void copy_window(WindowPtr w, DDXPointRec old, RegionPtr source) {}
Bool fbScreenInit(ScreenPtr pScreen, pointer bits, int xsize, int ysize, int dpix, int dpiy, int width, int bpp)
{
    /* fb's one effect the driver depends on: the screen's visual list. */
    ScrnInfoPtr scrn = xf86Screens[pScreen->myNum];
    struct xddx_screen *s = xddx_screen(scrn);
    if (!s) return FALSE;
    pScreen->width = (short)xsize;
    pScreen->height = (short)ysize;
    pScreen->rootDepth = (unsigned char)scrn->depth;
    pScreen->CloseScreen = close_screen;
    pScreen->BlockHandler = block_handler; /* miScreenInit: NoopDDA */
    pScreen->WakeupHandler = wakeup_handler;
    pScreen->GetScreenPixmap = get_screen_pixmap;
    pScreen->GetImage = get_image;
    pScreen->CopyWindow = copy_window;
    pScreen->ModifyPixmapHeader = modify_pixmap_header;
    pScreen->pixmap.devKind = width * bpp / 8;
    pScreen->pixmap.devPrivate.ptr = bits;
    s->visual.class = (short)scrn->defaultVisual;
    s->visual.bitsPerRGBValue = (short)scrn->rgbBits;
    s->visual.nplanes = (short)scrn->depth;
    s->visual.ColormapEntries = (short)(scrn->depth > 8 ? 1 << scrn->rgbBits : 1 << scrn->depth);
    pScreen->visuals = &s->visual;
    pScreen->numVisuals = 1;
    return TRUE;
}
Bool fbPictureInit(ScreenPtr pScreen, PictFormatPtr formats, int nformats) { return TRUE; }
/* fb/fbcmap_mi.c fbCreateDefColormap is miCreateDefColormap. */
Bool fbCreateDefColormap(ScreenPtr pScreen) { return miCreateDefColormap(pScreen); }
/* render/picturestr.h GetPictureScreenIfSet: fbPictureInit registers no
 * Render screen, so there is none to wrap. */
PictureScreenPtr xddx_picture_screen(ScreenPtr pScreen) { return NULL; }
/* os-support xf86BlockSIGIO/xf86UnblockSIGIO: no input arrives from a signal
 * handler here (xddx_dix.h). */
int xf86BlockSIGIO(void) { return 0; }
void xf86UnblockSIGIO(int wasset) {}

/* ---- modes/xf86Modes.c (fx-svga round 2), as xorg-server 1.7.7 ---- */
DisplayModePtr xf86DuplicateMode(const DisplayModeRec *pMode) /* :203-218 */
{
    DisplayModePtr pNew = xnfalloc(sizeof(DisplayModeRec));
    if (!pNew) return NULL;
    *pNew = *pMode;
    pNew->next = NULL;
    pNew->prev = NULL;
    if (pMode->name == NULL) { /* xf86SetModeDefaultName :137-143 */
        char name[24];
        snprintf(name, sizeof(name), "%dx%d", pNew->HDisplay, pNew->VDisplay);
        pNew->name = xnfstrdup(name);
    } else pNew->name = xnfstrdup(pMode->name);
    return pNew;
}
DisplayModePtr xf86ModesAdd(DisplayModePtr modes, DisplayModePtr new) /* :580-596 */
{
    if (modes == NULL) return new;
    if (new) {
        DisplayModePtr mode = modes;
        while (mode->next) mode = mode->next;
        mode->next = new;
        new->prev = mode;
    }
    return modes;
}

/* ---- protocol extensions (dix/extension.c): registrations only ----
 * A driver's AddExtension is recorded so that CheckExtension finds it and
 * CloseDownExtensions runs its reset; no CiukiOS client sends X requests, so
 * no dispatch entry is ever called (fx-svga round 2: xf86-video-vmware
 * VMWARE_CTRL and its Xinerama). */
struct extension { ExtensionEntry entry; struct extension *next; char name[32]; };
ExtensionEntry *AddExtension(char *name, int NumEvents, int NumErrors, int (*MainProc)(ClientPtr),
                             int (*SwappedMainProc)(ClientPtr), void (*CloseDownProc)(ExtensionEntry *),
                             unsigned short (*MinorOpcodeProc)(ClientPtr))
{
    if (!P || !name || !MainProc || !SwappedMainProc || !MinorOpcodeProc) return NULL; /* extension.c:83-84 */
    struct extension *e = xcalloc(1, sizeof(*e));
    if (!e) return NULL;
    unsigned n = 0;
    for (; name[n] && n + 1 < sizeof(e->name); n++) e->name[n] = name[n];
    e->entry.name = e->name;
    e->entry.index = (int)P->extension_count;
    e->entry.base = 128 + (int)P->extension_count; /* EXTENSION_BASE */
    e->entry.CloseDown = CloseDownProc;
    e->entry.MinorOpcode = MinorOpcodeProc;
    e->next = P->extensions;
    P->extensions = e;
    P->extension_count++;
    return &e->entry;
}
ExtensionEntry *CheckExtension(const char *extname)
{
    for (struct extension *e = P ? P->extensions : NULL; e; e = e->next)
        if (!strcmp(e->name, extname)) return &e->entry;
    return NULL;
}
void xddx_extensions_close(void)
{
    while (P && P->extensions) {
        struct extension *e = P->extensions;
        P->extensions = e->next;
        if (e->entry.CloseDown) e->entry.CloseDown(&e->entry);
        xfree(e);
    }
    if (P) P->extension_count = 0;
}
unsigned short StandardMinorOpcode(ClientPtr client) { return ((xReq *)client->requestBuffer)->data; }
int WriteToClient(ClientPtr who, int count, char *buf) { if (P) P->extension_replies++; return count; }
int dixLookupWindow(WindowPtr *result, XID id, ClientPtr client, Mask access_mode)
{ if (result) *result = NULL; if (client) client->errorValue = id; return BadWindow; }
void SwapShorts(short *list, unsigned long count) /* dix/swaprep.c */
{
    char n;
    while (count--) { swaps(list, n); list++; }
}
void RRSendConfigNotify(ScreenPtr pScreen) {}
void DamageDamageRegion(DrawablePtr pDrawable, RegionPtr pRegion) {}
int FreeCursor(pointer value, XID cid) /* dix/cursor.c: the record is the server role's */
{
    CursorPtr c = value;
    if (c && c->refcnt > 0) c->refcnt--;
    return Success;
}
void xf86SetBlackWhitePixels(ScreenPtr pScreen) {}
void xf86SetBackingStore(ScreenPtr pScreen) {}
void xf86SetSilkenMouse(ScreenPtr pScreen) {}
void *xf86GetPointerScreenFuncs(void) { return NULL; }
int xddx_region_equal(RegionPtr a, RegionPtr b)
{
    return a->extents.x1 == b->extents.x1 && a->extents.y1 == b->extents.y1 &&
           a->extents.x2 == b->extents.x2 && a->extents.y2 == b->extents.y2 && !a->data && !b->data;
}
Atom MakeAtom(const char *string, unsigned length, Bool makeit)
{
    Atom a = 5381;
    for (unsigned i = 0; i < length; i++) a = a * 33 + (unsigned char)string[i];
    return a | 0x10000u;
}

/* ---- acceleration (xaa/xaaInit.c, common/xf86fbman.c) ---- */
XAAInfoRecPtr XAACreateInfoRec(void)
{
    XAAInfoRecPtr info = xcalloc(1, sizeof(XAAInfoRec));
    if (info) info->CachePixelGranularity = -1;
    return info;
}
/* hw/xfree86/xaa/xaaBitOrder.c (xorg-server 1.7.7), verbatim. */
CARD32 XAAReverseBitOrder(CARD32 v)
{
    return (((0x01010101 & v) << 7) | ((0x02020202 & v) << 5) |
            ((0x04040404 & v) << 3) | ((0x08080808 & v) << 1) |
            ((0x10101010 & v) >> 1) | ((0x20202020 & v) >> 3) |
            ((0x40404040 & v) >> 5) | ((0x80808080 & v) >> 7));
}
void XAADestroyInfoRec(XAAInfoRecPtr info)
{
    for (unsigned i = 0; P && i < XDDX_MAX_SCREENS; i++) if (P->screens[i].xaa == info) P->screens[i].xaa = NULL;
    xfree(info);
}
Bool XAAInit(ScreenPtr pScreen, XAAInfoRecPtr info)
{
    ScrnInfoPtr scrn = xf86Screens[pScreen->myNum];
    struct xddx_screen *s = xddx_screen(scrn);
    if (!s || !info) return FALSE;
    info->pScrn = scrn;
    info->NeedToSync = FALSE;
    if (!info->FullPlanemask) { /* xaaInit.c XAAInit */
        info->FullPlanemask = (1u << scrn->depth) - 1;
        info->FullPlanemasks[scrn->depth - 1] = info->FullPlanemask;
    }
    s->xaa = info;
    return TRUE;
}
struct _XAAInfoRec *xddx_xaa_info(struct _ScrnInfoRec *scrn)
{ struct xddx_screen *s = xddx_screen(scrn); return s ? s->xaa : NULL; }
Bool xf86InitFBManager(ScreenPtr pScreen, BoxPtr FullBox)
{
    struct xddx_screen *s = xddx_screen(xf86Screens[pScreen->myNum]);
    if (!s) return FALSE;
    s->offscreen = *FullBox;
    return TRUE;
}
/* No offscreen pixmap manager: nothing in CiukiOS allocates X pixmaps. */
FBAreaPtr xf86AllocateOffscreenArea(ScreenPtr pScreen, int w, int h, int granularity,
                                    MoveAreaCallbackProcPtr moveCB, RemoveAreaCallbackProcPtr removeCB, pointer privData)
{ return NULL; }
void xf86FreeOffscreenArea(FBAreaPtr area) {}
Bool xf86ResizeOffscreenArea(FBAreaPtr resize, int w, int h) { return FALSE; }
Bool xf86QueryLargestOffscreenArea(ScreenPtr pScreen, int *width, int *height, int granularity, int preferences, int priority)
{ if (width) *width = 0; if (height) *height = 0; return FALSE; }
Bool xf86PurgeUnlockedOffscreenAreas(ScreenPtr pScreen) { return TRUE; }
/* xf86fbman.c xf86InitFBManagerArea: the same single region as
 * xf86InitFBManager, PixelArea pixels from the top-left at the screen pitch. */
Bool xf86InitFBManagerArea(ScreenPtr pScreen, int PixelArea, int Verbosity)
{
    ScrnInfoPtr scrn = xf86Screens[pScreen->myNum];
    struct xddx_screen *s = xddx_screen(scrn);
    if (!s || !scrn || scrn->displayWidth <= 0 || PixelArea < scrn->displayWidth) return FALSE;
    int rows = PixelArea / scrn->displayWidth;
    s->offscreen = (BoxRec){0, 0, (short)scrn->displayWidth, (short)(rows > 32767 ? 32767 : rows)};
    return TRUE;
}
FBLinearPtr xf86AllocateOffscreenLinear(ScreenPtr pScreen, int length, int granularity, MoveLinearCallbackProcPtr moveCB,
                                        RemoveLinearCallbackProcPtr removeCB, pointer privData)
{ return NULL; }
void xf86FreeOffscreenLinear(FBLinearPtr area) {}
Bool xf86ResizeOffscreenLinear(FBLinearPtr resize, int size) { return FALSE; }
Bool xf86QueryLargestOffscreenLinear(ScreenPtr pScreen, int *size, int granularity, int priority)
{ if (size) *size = 0; return FALSE; }

/* ---- cursor, DPMS, colormap, DGA, shadow, Xv registrations ---- */
xf86CursorInfoPtr xf86CreateCursorInfoRec(void) { return xcalloc(1, sizeof(xf86CursorInfoRec)); }
/* The core cursor the server role shows a driver's UseHWCursor (fx-svga
 * round 2): the driver's maximum size, the caller's hotspot, no ARGB image.
 * 0, or -1 when the driver declines or the record cannot be allocated. */
struct cursor_record { CursorRec cursor; CursorBits bits; };
static struct cursor_record *cursor_record(struct xddx_screen *s)
{
    struct cursor_record *r = s->cursor_record;
    if (!r) {
        r = xcalloc(1, sizeof(*r));
        if (!r) return NULL;
        r->cursor.bits = &r->bits;
        r->cursor.refcnt = 1; /* the server's own reference */
        r->bits.refcnt = 1;
        s->cursor_record = r;
    }
    return r;
}
int xddx_cursor_decide(struct xddx_screen *s, unsigned hot_x, unsigned hot_y)
{
    xf86CursorInfoPtr info = s->cursor;
    if (!info->UseHWCursor) return 0;
    struct cursor_record *r = cursor_record(s);
    if (!r) return -1;
    r->bits.width = (unsigned short)info->MaxWidth;
    r->bits.height = (unsigned short)info->MaxHeight;
    r->bits.xhot = (unsigned short)hot_x;
    r->bits.yhot = (unsigned short)hot_y;
    return info->UseHWCursor(&s->screen, &r->cursor) ? 0 : -1;
}
void xddx_cursor_record_free(struct xddx_screen *s) { xfree(s->cursor_record); s->cursor_record = NULL; }
/* An ARGB cursor (fx-svga round 2): ramdac/xf86Cursor.c:338-340
 * (xorg-server 1.7.7) shows it to UseHWCursorARGB, then xf86SetCursor
 * (xf86HWCurs.c:131-145) loads it with LoadCursorARGB instead of realizing a
 * two-colour image. The record is the core cursor's (cursor_record);
 * the image is the caller's for the duration of the call. 0, -1 when the
 * driver declines (software cursor) or the record cannot be allocated, -2
 * when the server has no ARGB cursors (built without RENDER, cursor.h) or
 * the driver registered no ARGB entry points. */
int xddx_cursor_load_argb(struct xddx_screen *s, unsigned width, unsigned height, unsigned hot_x, unsigned hot_y,
                          const CARD32 *argb)
{
#ifdef ARGB_CURSOR
    xf86CursorInfoPtr info = s->cursor;
    if (!info->UseHWCursorARGB || !info->LoadCursorARGB) return -2;
    struct cursor_record *r = cursor_record(s);
    if (!r) return -1;
    r->bits.width = (unsigned short)width;
    r->bits.height = (unsigned short)height;
    r->bits.xhot = (unsigned short)hot_x;
    r->bits.yhot = (unsigned short)hot_y;
    r->bits.argb = (CARD32 *)argb;
    int e = 0;
    if (!info->UseHWCursorARGB(&s->screen, &r->cursor)) e = -1;
    else {
        if (!(info->Flags & HARDWARE_CURSOR_UPDATE_UNHIDDEN)) info->HideCursor(s->scrn);
        info->LoadCursorARGB(s->scrn, &r->cursor);
    }
    r->bits.argb = NULL;
    return e;
#else
    return -2;
#endif
}
void xf86DestroyCursorInfoRec(xf86CursorInfoPtr info)
{
    /* A driver that destroys its record in its own CloseScreen
     * (xf86-video-vmware vmwareCursorCloseScreen, fx-svga round 2): the
     * server role, which destroys a record left to it at the end of the
     * generation, no longer holds it. */
    for (unsigned i = 0; P && info && i < XDDX_MAX_SCREENS; i++)
        if (P->screens[i].cursor == info) P->screens[i].cursor = NULL;
    xfree(info);
}
Bool xf86InitCursor(ScreenPtr pScreen, xf86CursorInfoPtr info) /* ramdac/xf86HWCurs.c xf86InitHardwareCursor */
{
    struct xddx_screen *s = xddx_screen(xf86Screens[pScreen->myNum]);
    if (!s || !info || info->MaxWidth <= 0 || info->MaxHeight <= 0 || !info->SetCursorPosition ||
        !info->LoadCursorImage || !info->HideCursor || !info->ShowCursor || !info->SetCursorColors) return FALSE;
    info->pScrn = xf86Screens[pScreen->myNum];
    s->cursor = info;
    return TRUE;
}
Bool xf86DPMSInit(ScreenPtr pScreen, DPMSSetProcPtr set, int flags)
{
    struct xddx_screen *s = xddx_screen(xf86Screens[pScreen->myNum]);
    if (!s) return FALSE;
    s->dpms = set;
    return TRUE;
}
Bool xf86HandleColormaps(ScreenPtr pScreen, int maxCol, int sigRGBbits, xf86LoadPaletteProc *loadPalette,
                         xf86SetOverscanProc *setOverscan, unsigned int flags)
{
    struct xddx_screen *s = xddx_screen(xf86Screens[pScreen->myNum]);
    if (!s || !loadPalette || maxCol <= 0 || sigRGBbits <= 0) return FALSE;
    s->load_palette = loadPalette;
    s->palette_bits = sigRGBbits;
    s->palette_colors = maxCol;
    return TRUE;
}
Bool DGAInit(ScreenPtr pScreen, DGAFunctionPtr funcs, DGAModePtr modes, int num)
{
    struct xddx_screen *s = xddx_screen(xf86Screens[pScreen->myNum]);
    if (!s || !funcs) return FALSE;
    s->dga = funcs; s->dga_modes = modes; s->dga_count = num;
    return TRUE;
}
Bool ShadowFBInit(ScreenPtr pScreen, RefreshAreaFuncPtr refreshArea) { return FALSE; }
/* shadowfb/shadow.c ShadowFBInit2 (fx-svga round 2): the layer that tells a
 * driver which rectangles drawing touched. The callbacks are recorded; the
 * server role calls them for the rectangles the platform reports
 * (xddx_damage_begin/_end). At least one callback, as upstream (:171). */
Bool ShadowFBInit2(ScreenPtr pScreen, RefreshAreaFuncPtr preRefreshArea, RefreshAreaFuncPtr postRefreshArea)
{
    struct xddx_screen *s = xddx_screen(xf86Screens[pScreen->myNum]);
    if (!s || (!preRefreshArea && !postRefreshArea)) return FALSE;
    s->shadow_pre = preRefreshArea;
    s->shadow_post = postRefreshArea;
    return TRUE;
}
int xf86XVListGenericAdaptors(ScrnInfoPtr pScrn, XF86VideoAdaptorPtr **Adaptors) { return 0; }
Bool xf86XVScreenInit(ScreenPtr pScreen, XF86VideoAdaptorPtr *Adaptors, int num)
{
    struct xddx_screen *s = xddx_screen(xf86Screens[pScreen->myNum]);
    if (!s) return FALSE;
    /* xf86XVScreenInit copies what the driver passes (here the address of a
     * local variable); only the count is kept. */
    s->adaptor_count = num;
    return TRUE;
}
/* xf86xv.c: generic adaptors and offscreen surfaces are registrations
 * only; nothing in CiukiOS dispatches them (as with xf86XVScreenInit). */
int xf86XVRegisterGenericAdaptorDriver(xf86XVInitGenericAdaptorPtr InitFunc) { return 1; }
Bool xf86XVRegisterOffscreenImages(ScreenPtr pScreen, XF86OffscreenImagePtr images, int num) { return TRUE; }
XF86VideoAdaptorPtr xf86XVAllocateVideoAdaptorRec(ScrnInfoPtr pScrn) { return xcalloc(1, sizeof(XF86VideoAdaptorRec)); }
void xf86XVFreeVideoAdaptorRec(XF86VideoAdaptorPtr ptr) { xfree(ptr); }
void xf86XVFillKeyHelperDrawable(DrawablePtr pDraw, CARD32 key, RegionPtr clipboxes) {}
/* The X video extension has no CiukiOS client: PutImage is never dispatched. */
Bool xf86XVClipVideoHelper(BoxPtr dst, INT32 *xa, INT32 *xb, INT32 *ya, INT32 *yb, RegionPtr reg, INT32 width, INT32 height)
{ return FALSE; }
void xf86XVFillKeyHelper(ScreenPtr pScreen, CARD32 key, RegionPtr clipboxes) {}
void xf86XVCopyPacked(const void *src, void *dst, int srcPitch, int dstPitch, int h, int w)
{
    const unsigned char *s = src; unsigned char *d = dst;
    for (; h > 0; h--, s += srcPitch, d += dstPitch) bytes_copy(d, s, (unsigned long)w * 2);
}
void xf86XVCopyYUV12ToPacked(const void *srcy, const void *srcv, const void *srcu, void *dst,
                             int srcPitchy, int srcPitchuv, int dstPitch, int h, int w) {}

/* ---- DDC, I2C, VBE: not loaded (see xf86LoadSubModule) ---- */
I2CBusPtr xf86CreateI2CBusRec(void) { return xcalloc(1, sizeof(I2CBusRec)); }
Bool xf86I2CBusInit(I2CBusPtr pI2CBus) { return FALSE; }
void xf86DestroyI2CBusRec(I2CBusPtr pI2CBus, Bool unalloc, Bool devs_too) { if (unalloc) xfree(pI2CBus); }
Bool xf86I2CDevInit(I2CDevPtr pI2CDev) { return FALSE; }
I2CDevPtr xf86I2CFindDev(I2CBusPtr bus, I2CSlaveAddr address) { return NULL; }
int xf86I2CGetScreenBuses(int scrnIndex, I2CBusPtr **pppI2CBus) { if (pppI2CBus) *pppI2CBus = NULL; return 0; }
xf86MonPtr xf86DoEDID_DDC1(int scrnIndex, DDC1SetSpeedProc DDC1SetSpeed, unsigned int (*DDC1Read)(ScrnInfoPtr)) { return NULL; }
xf86MonPtr xf86DoEDID_DDC2(int scrnIndex, I2CBusPtr pBus) { return NULL; }
xf86MonPtr xf86PrintEDID(xf86MonPtr monPtr) { return monPtr; }
Bool xf86SetDDCproperties(ScrnInfoPtr scrn, xf86MonPtr ddc)
{
    if (!scrn || !scrn->monitor || !ddc) return FALSE;
    scrn->monitor->DDC = ddc;
    return TRUE;
}
vbeInfoPtr VBEInit(xf86Int10InfoPtr pInt, int entityIndex) { return NULL; }
xf86MonPtr vbeDoEDID(vbeInfoPtr pVbe, pointer pDDCModule) { return NULL; }
void vbeFree(vbeInfoPtr pVbe) {}
/* The vbe and int10 modules are absent in the native profile (VBEInit
 * returns NULL), so no driver holds a vbeInfoRec or an xf86Int10InfoRec to
 * pass these. They latch a fault if reached anyway. */
static void unreachable_firmware(void) { if (P && !P->fault) P->fault = "firmware_module_absent"; }
Bool VBEGetVBEMode(vbeInfoPtr pVbe, int *mode) { unreachable_firmware(); return FALSE; }
Bool VBESetVBEMode(vbeInfoPtr pVbe, int mode, VbeCRTCInfoBlock *crtc) { unreachable_firmware(); return FALSE; }
void xf86ExecX86int10(xf86Int10InfoPtr pInt) { unreachable_firmware(); }
/* xf86InitInt10: the int10 module is absent in the native profile
 * (xf86LoadSubModule), so a driver that checks the load never calls it;
 * otherwise it answers as a failed soft boot does. */
xf86Int10InfoPtr xf86InitInt10(int entityIndex) { return NULL; }
void xf86FreeInt10(xf86Int10InfoPtr pInt) {}
pointer xf86int10Addr(xf86Int10InfoPtr pInt, CARD32 addr) { unreachable_firmware(); return NULL; }

/* Read-only libpciaccess catalogue; records survive iterator destruction,
 * as upstream callers retain the returned host bridge pointer. */
struct pci_device_iterator {
    unsigned index;
    bool slot;
    struct pci_slot_match by_slot;
    struct pci_id_match by_id;
};
struct pci_device_iterator *pci_slot_match_iterator_create(const struct pci_slot_match *m)
{
    if (!P || !m || !P->sv->pci_at) return NULL;
    struct pci_device_iterator *i=xcalloc(1,sizeof(*i));
    if (i) { i->slot=true; i->by_slot=*m; }
    return i;
}
struct pci_device_iterator *pci_id_match_iterator_create(const struct pci_id_match *m)
{
    if (!P || !m || !P->sv->pci_at) return NULL;
    struct pci_device_iterator *i=xcalloc(1,sizeof(*i));
    if (i) i->by_id=*m;
    return i;
}
struct pci_device *pci_device_next(struct pci_device_iterator *i)
{
    if (!P || !i) return NULL;
    struct xddx_pci_function f;
    while (i->index < 512) {
        int e=P->sv->pci_at(P->sv->ctx,i->index++,&f);
        if (e) { if (e != -2 && !P->fault) P->fault="pci_catalogue_failed"; return NULL; }
        if (i->slot) {
            struct pci_slot_match *m=&i->by_slot;
            if ((m->domain != PCI_MATCH_ANY && m->domain != 0) ||
                (m->bus != PCI_MATCH_ANY && m->bus != f.bus) ||
                (m->dev != PCI_MATCH_ANY && m->dev != f.device) ||
                (m->func != PCI_MATCH_ANY && m->func != f.function)) continue;
        } else {
            struct pci_id_match *m=&i->by_id;
            if ((m->vendor_id != PCI_MATCH_ANY && m->vendor_id != f.vendor_id) ||
                (m->device_id != PCI_MATCH_ANY && m->device_id != f.device_id) ||
                (m->subvendor_id != PCI_MATCH_ANY && m->subvendor_id != f.subvendor_id) ||
                (m->subdevice_id != PCI_MATCH_ANY && m->subdevice_id != f.subdevice_id) ||
                ((m->device_class ^ f.device_class) & m->device_class_mask)) continue;
        }
        for (struct pci_catalogue *c=P->pci_devices; c; c=c->next)
            if (c->dev.bus==f.bus && c->dev.dev==f.device && c->dev.func==f.function) return &c->dev;
        unsigned long owner=P->alloc_owner; P->alloc_owner=0;
        struct pci_catalogue *c=xcalloc(1,sizeof(*c));
        P->alloc_owner=owner;
        if (!c) return NULL;
        c->dev.bus=f.bus; c->dev.dev=f.device; c->dev.func=f.function;
        c->dev.vendor_id=f.vendor_id; c->dev.device_id=f.device_id; c->dev.revision=f.revision;
        c->dev.subvendor_id=f.subvendor_id; c->dev.subdevice_id=f.subdevice_id; c->dev.device_class=f.device_class;
        c->next=P->pci_devices; P->pci_devices=c;
        return &c->dev;
    }
    if (!P->fault) P->fault="pci_catalogue_limit";
    return NULL;
}
void pci_iterator_destroy(struct pci_device_iterator *i) { xfree(i); }
int pci_device_cfg_write_u8(struct pci_device *dev, uint8_t v, pciaddr_t o)
{
    if(!P || o>255) return 22;
    P->config_writes++;
    for(struct pci_catalogue *c=P->pci_devices;c;c=c->next) if(dev==&c->dev) {
        int e=P->sv->pci_write ? P->sv->pci_write(P->sv->ctx,dev->bus,dev->dev,dev->func,(unsigned)o,8,v) : -19;
        if(e && !P->fault) P->fault="pci_write_refused";
        return e ? 19 : 0;
    }
    if(!P->fault) P->fault="pci_write_refused";
    return 19;
}

/* Linux sisfb has no native counterpart. X protocol extensions: the
 * registry above (AddExtension records, no dispatch). */
int xddx_no_file_open(const char *path, int flags, ...) { return -1; }
int xddx_no_file_close(int fd) { return -1; }
int xddx_no_file_ioctl(int fd, unsigned long request, ...) { return -1; }

GDevPtr xf86GetDevFromEntity(int entityIndex, int instance)
{ return P && entityIndex==0 && instance==0 ? &P->screens[0].device : NULL; }
void xf86DisableRandR(void) { }
void xf86VDrvMsgVerb(int index, MessageType type, int verb, const char *fmt, va_list ap) { emit(type,fmt,ap); }
static void free_allocation(void *p)
{
    for (struct block *b=P ? P->blocks : NULL; b; b=b->next) if ((void *)(b+1)==p) { xfree(p); return; }
}
void xf86DeleteMode(DisplayModePtr *list, DisplayModePtr mode)
{
    if (!list || !mode) return;
    if (mode->prev && mode->prev != mode) mode->prev->next=mode->next;
    if (mode->next && mode->next != mode) mode->next->prev=mode->prev;
    if (*list == mode) *list = mode->next == mode ? NULL : mode->next;
    free_allocation(mode->name);
    free_allocation(mode);
}
int xf86GetGammaRampSize(ScreenPtr screen)
{ struct xddx_screen *s=xddx_screen(xf86Screens[screen->myNum]); return s ? 1 << s->palette_bits : 0; }
int xf86ChangeGammaRamp(ScreenPtr screen, int count, unsigned short *r, unsigned short *g, unsigned short *b)
{
    struct xddx_screen *s=xddx_screen(xf86Screens[screen->myNum]);
    if (!s || !s->load_palette || count<1 || count>256 || !r || !g || !b) return BadValue;
    for (int i=0;i<count;i++) {
        P->ramp[i].red=r[i]>>(16-s->palette_bits); P->ramp[i].green=g[i]>>(16-s->palette_bits);
        P->ramp[i].blue=b[i]>>(16-s->palette_bits); P->indices[i]=i;
    }
    s->load_palette(s->scrn,count,P->indices,P->ramp,&s->visual);
    return Success;
}

vbeInfoPtr VBEExtendedInit(xf86Int10InfoPtr i, int e, int flags) { return NULL; }
VbeInfoBlock *VBEGetVBEInfo(vbeInfoPtr i) { unreachable_firmware(); return NULL; }
void VBEFreeVBEInfo(VbeInfoBlock *i) { }
VbeModeInfoBlock *VBEGetModeInfo(vbeInfoPtr i, int mode) { unreachable_firmware(); return NULL; }
void VBEFreeModeInfo(VbeModeInfoBlock *i) { }
Bool VBESaveRestore(vbeInfoPtr i, vbeSaveRestoreFunction f, pointer *m, int *s, int *p)
{ unreachable_firmware(); return FALSE; }
Bool VBESetDisplayStart(vbeInfoPtr i,int x,int y,Bool wait) { unreachable_firmware(); return FALSE; }
Bool VBESetGetLogicalScanlineLength(vbeInfoPtr i, vbeScanwidthCommand c, int w, int *p, int *b, int *m)
{ unreachable_firmware(); return FALSE; }

/* The standard string subset remains private to each DDX combined object. */
int strncmp(const char *a,const char *b,size_t n) { while(n--) { int d=(unsigned char)*a-(unsigned char)*b; if(d || !*a) return d; a++; b++; } return 0; }
void bzero(void *out,size_t n) { bytes_zero(out,n); }
/* Options use decimal %d and %f only (sis_opt.c/sis_driver.c). Reject other
 * conversions without consuming an argument or writing partial results. */
int xddx_sscanf(const char *in,const char *fmt,...)
{
    if (!in || !fmt) return 0;
    va_list ap; va_start(ap,fmt); int count=0;
    while (*fmt) {
        if (*fmt==' ' || *fmt=='\t') { fmt++; continue; }
        if (*fmt++!='%' || (*fmt!='d' && *fmt!='f')) break;
        char conversion=*fmt++;
        while (*in==' ' || *in=='\t') in++;
        int sign=1; if (*in=='-' || *in=='+') { if (*in++=='-') sign=-1; }
        double v=0, scale=1; bool digits=false;
        while (*in>='0' && *in<='9') { digits=true; v=v*10+(*in++-'0'); if (v>2147483647.0) goto done; }
        if (conversion=='f' && *in=='.') {
            in++; while(*in>='0' && *in<='9') { digits=true; scale*=0.1; v+=(*in++-'0')*scale; }
        }
        if (!digits) break;
        if (conversion=='f') *va_arg(ap,float *)=(float)(v*sign);
        else *va_arg(ap,int *)=(int)v*sign;
        count++;
    }
 done:
    va_end(ap); return count;
}
