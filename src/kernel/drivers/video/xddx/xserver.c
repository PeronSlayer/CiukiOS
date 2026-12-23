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
#include "xddx_drm.h"
#include <string.h>
#include <limits.h>  /* strtol */
#include "xddx_objects.h"
#include "xddx_fb.h"
#include "miline.h" /* DEFAULTZEROLINEBIAS, miSetZeroLineBias */
#include "xf86i2c.h"
#include "xf86DDC.h"
#include "vbe.h"
#include "shadowfb.h"
#include "xf86fbman.h"
#include "extnsionst.h"
#include "xddx_modes.h"
#include <sys/time.h>
#include <stdio.h>
/* Firmware-profile fixtures do not link the optional native stream unit.
 * The native server inventory always includes it. */
extern void xddx_io_release(unsigned long) __attribute__((weak));
/* Firmware-only compositions keep their earlier integer formatter. Every
 * native server links the pinned Newlib conversion engine once. */
extern int xddx_format_fixed(char *, size_t, double, unsigned) __attribute__((weak));
extern void xddx_timer_release(unsigned long) __attribute__((weak));
extern void xddx_events_release(unsigned long) __attribute__((weak));
extern unsigned xddx_events_references(uint32_t, uint32_t) __attribute__((weak));
extern void xddx_cursors_release(unsigned long) __attribute__((weak));
extern void xddx_randr_release(unsigned long) __attribute__((weak));
extern void xddx_shadow_release(unsigned long) __attribute__((weak));
extern void xddx_damage_release(unsigned long) __attribute__((weak));
extern void xddx_resources_release(unsigned long) __attribute__((weak));
extern void xddx_resources_reset(void) __attribute__((weak));
extern Bool xddx_resources_busy(void) __attribute__((weak));
extern Bool xddx_resources_pending(unsigned long) __attribute__((weak));
extern void xddx_xvmc_reset(void) __attribute__((weak));
extern void xddx_legacy_release(unsigned long) __attribute__((weak));
extern void xddx_legacy_reset(void) __attribute__((weak));
extern void xddx_dri1_reset(void) __attribute__((weak));
extern int xddx_dri1_available(void) __attribute__((weak));
/* The DRM provider (drm.c), weak as in dri.c: units that compile the DRI
 * module without drm.c (xddx_dri_composition_test.c) link no provider. */
extern int xddx_drm_available(void) __attribute__((weak));
static int xserver_drm_provider(void) { return xddx_drm_available && xddx_drm_available(); }
extern int xddx_dri1_busy(void) __attribute__((weak));
extern Bool xddx_legacy_busy(void) __attribute__((weak));
extern Bool xddx_client_active(ClientPtr) __attribute__((weak));
extern WindowPtr xddx_legacy_lookup(XID, ClientPtr) __attribute__((weak));
extern void xddx_glx_release(unsigned long) __attribute__((weak));
extern unsigned xddx_glx_references(uint32_t, uint32_t) __attribute__((weak));
/* The protocol/extension/cursor-record vocabulary of fx-svga round 2
 * (xf86-video-vmware); reached by ports through the extnsionst.h,
 * cursorstr.h, randrstr.h, damage.h and panoramiXproto.h wrappers. */
#include "xddx_protocol.h"

struct xddx *xddx_current;
/* common/xf86Globals.c: the private key of the ScrnInfoRec behind each
 * ScreenRec (XF86SCRNINFO); server.c sets it before ScreenInit. */
static int xf86ScreenKeyIndex;
DevPrivateKey xf86ScreenKey = &xf86ScreenKeyIndex;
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
static int entity_private_count; /* xf86AllocateEntityPrivateIndex */

struct xddx_screen *xddx_screen(ScrnInfoPtr scrn)
{
    return P && scrn && scrn->scrnIndex >= 0 && scrn->scrnIndex < (int)XDDX_MAX_SCREENS ?
        &P->screens[scrn->scrnIndex] : NULL;
}
void xddx_forget_screen(int index)
{
    if (P && (P->framebuffer_owner || P->mapping_callbacks)) return;
    xddx_properties_forget_screen(index);
    if (index >= 0 && index < MAXSCREENS) { screens[index] = NULL; screenInfo.screens[index] = NULL; }
}
void xddx_reset_server(void)
{
    if (xddx_dri1_busy && xddx_dri1_busy()) return;
    if (P && (P->framebuffer_owner || P->mapping_callbacks)) return;
    /* The next server generation never walks an old I2C bus list. */
    xddx_i2c_forget(-1);
    entity_private_count = 0;
    if (xddx_dri1_reset) xddx_dri1_reset();
    /* fx-kmod K2: the screen table of the ended run goes too (it named
     * records of the port's arena), so nothing of a destroyed run survives
     * in the kernel-resident server (xddx_references below). */
    for (unsigned i = 0; i < MAXSCREENS; i++) { screens[i] = NULL; screenInfo.screens[i] = NULL; }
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
    if (!P || !bytes) return NULL;
    if (bytes > 0x1000000ul) { P->alloc_failures++; return NULL; }
    ++P->allocator_callbacks;
    struct block *b = P->sv->alloc(P->sv->ctx, bytes + sizeof(*b));
    --P->allocator_callbacks;
    if (!b) { P->alloc_failures++; return NULL; }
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
    ++P->allocator_callbacks;
    P->sv->free(P->sv->ctx, b, sizeof(*b) + b->bytes);
    --P->allocator_callbacks;
}
void xddx_free_all(void)
{
    if (xddx_dri1_busy && xddx_dri1_busy()) { P->fault="cleanup_during_dri1"; return; }
    if (P && P->event_dispatch) { P->fault = "cleanup_during_event"; return; }
    if (P && (P->historical_dri_backend || P->framebuffer_owner || P->mapping_callbacks)) return; /* original CloseScreen + detach first */
    if (xddx_extensions_busy()) { if (P) P->fault = "cleanup_during_extension"; return; }
    if (xddx_legacy_busy && xddx_legacy_busy()) { if (P) P->fault = "cleanup_during_legacy"; return; }
    if (xddx_resources_busy && xddx_resources_busy()) { if (P) P->fault = "cleanup_during_resource"; return; }
    if (P && P->damage_dispatch) { P->fault = "cleanup_during_damage"; return; }
    if (xddx_xvmc_reset) xddx_xvmc_reset();
    if (P && P->xvmc) return; /* borrowed XvMC owner must close/unbind first */
    if (xddx_resources_reset) xddx_resources_reset();
    if (P && P->resource_db) return; /* a native GPU guard retained resources */
    xddx_extensions_close();
    if (xddx_glx_release) xddx_glx_release(~0ul);
    if (xddx_legacy_reset) xddx_legacy_reset();
    if (xddx_shadow_release) xddx_shadow_release(~0ul);
    if (xddx_damage_release) xddx_damage_release(~0ul);
    if (xddx_io_release) xddx_io_release(~0ul);
    if (xddx_timer_release) xddx_timer_release(~0ul);
    if (xddx_events_release) xddx_events_release(~0ul);
    if (xddx_cursors_release) xddx_cursors_release(~0ul);
    if (xddx_randr_release) xddx_randr_release(~0ul);
    xddx_i2c_forget(-1);
    if (xddx_render_release) xddx_render_release();
    if (P) {
        P->atoms = NULL;
        P->atom_count = 0;
        for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) P->properties[i] = NULL;
    }
    while (P && P->blocks) xddx_free((struct block *)P->blocks + 1);
    if (P) P->pci_devices = NULL;
}
/* Everything one discarded screen configuration (ScrnInfoRec, its driver
 * and vgaHW records, its mode list) still holds. */
bool xddx_allocation_owned_by(const void *p, unsigned long owner)
{
    /* Records may be static: never inspect a presumed allocation header. */
    for (struct block *b = P ? P->blocks : NULL; b; b = b->next)
        if (b + 1 == p) return b->owner == owner;
    return false;
}
unsigned long xddx_allocation_bytes(const void *p)
{
    for (struct block *b = P ? P->blocks : NULL; b; b = b->next)
        if (b + 1 == p) return b->bytes;
    return 0;
}
bool xddx_allocation_set_owner(const void *p, unsigned long owner)
{
    for (struct block *b = P ? P->blocks : NULL; b; b = b->next)
        if (b + 1 == p) { b->owner = owner; return true; }
    return false;
}
void xddx_free_owner(unsigned long owner)
{
    if (P && P->event_dispatch) { P->fault = "cleanup_during_event"; return; }
    if (P && (P->historical_dri_backend || P->framebuffer_owner || P->mapping_callbacks)) return;
    if (xddx_extensions_busy()) { if (P) P->fault = "cleanup_during_extension"; return; }
    if (xddx_legacy_busy && xddx_legacy_busy()) { if (P) P->fault = "cleanup_during_legacy"; return; }
    if (xddx_resources_busy && xddx_resources_busy()) { if (P) P->fault = "cleanup_during_resource"; return; }
    if (P && P->damage_dispatch) { P->fault = "cleanup_during_damage"; return; }
    if (P && owner && owner <= XDDX_MAX_SCREENS && P->screens[owner - 1].xvmc) return;
    if (xddx_resources_release) xddx_resources_release(owner);
    if (xddx_resources_pending && xddx_resources_pending(owner)) return;
    if (xddx_glx_release) xddx_glx_release(owner);
    if (xddx_legacy_release) xddx_legacy_release(owner);
    if (xddx_shadow_release) xddx_shadow_release(owner);
    if (xddx_damage_release) xddx_damage_release(owner);
    if (xddx_io_release) xddx_io_release(owner);
    if (xddx_timer_release) xddx_timer_release(owner);
    if (xddx_events_release) xddx_events_release(owner);
    if (xddx_cursors_release) xddx_cursors_release(owner);
    if (xddx_randr_release) xddx_randr_release(owner);
    if (P && owner && owner <= XDDX_MAX_SCREENS) {
        xddx_i2c_forget((int)owner - 1);
        xddx_properties_forget_screen((int)owner - 1);
    }
    for (struct block *b = P ? P->blocks : NULL, *next; b; b = next) {
        next = b->next;
        if (b->owner == owner) xddx_free(b + 1);
    }
}
void *xddx_malloc(size_t bytes) { return xddx_alloc((unsigned long)bytes, 0); }
void *xddx_calloc(size_t count, size_t bytes)
{
    if (bytes && count > (size_t)-1 / bytes) { if (P) P->alloc_failures++; return NULL; }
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
/* Native C formatting without FPU: integer fields, %s and Newlib %f.
 * Firmware-only compositions keep '~' for floating fields; %e/%g retain
 * that earlier behavior. Always terminated; returns the full length. */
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
        char digits[400];
        char *allocated_text = NULL;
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
        } else if (*f == 'f' && xddx_format_fixed) {
            double value = va_arg(args, double);
            int length = xddx_format_fixed(digits, sizeof(digits), value, precision == ~0u ? 6 : precision);
            if (length < 0) { if (size) out[n < size ? n : size - 1] = 0; return -1; }
            count = (unsigned)length;
            if (count >= sizeof(digits)) {
                allocated_text = xddx_malloc((size_t)count + 1);
                if (!allocated_text || xddx_format_fixed(allocated_text, (size_t)count + 1, value, precision) < 0) {
                    xfree(allocated_text); if (size) out[n < size ? n : size - 1] = 0; return -1;
                }
                text = allocated_text;
            }
            if (*text == '-') { negative = true; text++; count--; }
        } else if (*f == 'f' || *f == 'g' || *f == 'e') {
            (void)va_arg(args, double); digits[0] = '~'; count = 1; zero = false;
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
        xfree(allocated_text);
    }
    if (size) out[n < size ? n : size - 1] = 0;
#undef PUT
    return (int)n;
}
int xddx_vsnprintf(char *out, size_t size, const char *format, va_list args)
{ return format_text(out, size, format, args); }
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
int strcmp(const char *a, const char *b)
{
    for (; *a && *a == *b; a++, b++) {}
    return (unsigned char)*a - (unsigned char)*b;
}
int strncasecmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        int x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x != y || !x) return x - y;
    }
    return 0;
}
char *strstr(const char *haystack, const char *needle)
{
    if (!*needle) return (char *)haystack;
    for (; *haystack; haystack++) {
        const char *h = haystack, *n = needle;
        while (*h && *h == *n) { h++; n++; }
        if (!*n) return (char *)haystack;
    }
    return NULL;
}
char *strerror(int error) { (void)error; return (char *)"platform error"; }
/* fx-svga round 2: xf86-video-vmware VMWAREAddDisplayMode (strcpy),
 * VMWAREParseTopologyElement (strncpy, atoi); strcmp is defined above. */
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) {} return r; }
char *strncpy(char *d, const char *s, size_t n)
{
    size_t i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
    return d;
}
int atoi(const char *s)
{
    int v = 0, negative = 0;
    while (*s == ' ' || (*s >= '\t' && *s <= '\r')) s++;
    if (*s == '-' || *s == '+') negative = *s++ == '-';
    for (; *s >= '0' && *s <= '9'; s++) v = v * 10 + (*s - '0');
    return negative ? -v : v;
}
/* <stdlib.h> strtol, ISO C 7.20.1.4 in the "C" locale: optional white space
 * and sign; base 0 takes 0x/0X as 16 and a leading 0 as 8; the value is
 * clamped to LONG_MIN/LONG_MAX on overflow (errno is not this subset's);
 * *end names the first unparsed character, or s when no digit was read.
 * fx-intelops round 5: dri.c drmSIGIOHandler. */
long strtol(const char *s, char **end, int base)
{
    const char *p = s;
    unsigned long v = 0, limit;
    int negative = 0, any = 0, overflow = 0;
    while (*p == ' ' || (*p >= '\t' && *p <= '\r')) p++;
    if (*p == '-' || *p == '+') negative = *p++ == '-';
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') &&
        ((p[2] >= '0' && p[2] <= '9') || ((p[2] | 0x20) >= 'a' && (p[2] | 0x20) <= 'f'))) {
        p += 2; base = 16;
    } else if (base == 0) base = *p == '0' ? 8 : 10;
    if (base < 2 || base > 36) { if (end) *end = (char *)s; return 0; }
    limit = negative ? (unsigned long)LONG_MAX + 1ul : (unsigned long)LONG_MAX;
    for (;; p++) {
        int d = *p >= '0' && *p <= '9' ? *p - '0' : (*p | 0x20) >= 'a' && (*p | 0x20) <= 'z' ? (*p | 0x20) - 'a' + 10 : 99;
        if (d >= base) break;
        any = 1;
        if (overflow || v > (limit - (unsigned long)d) / (unsigned long)base) { overflow = 1; continue; }
        v = v * (unsigned long)base + (unsigned long)d;
    }
    if (end) *end = (char *)(any ? p : s);
    if (overflow) return negative ? LONG_MIN : LONG_MAX;
    return negative ? (long)(0ul - v) : (long)v;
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
/* os/log.c 1.7.7 LogVMessageVerb/LogMessage (fx-intelops round 3: the
 * xf86-video-intel 2.21.15 UXA debug log, intel.h intel_debug_flush): the
 * server's one message sink, as the xf86*Msg family above. */
void LogVMessageVerb(MessageType type, int verb, const char *format, va_list args)
{ (void)verb; emit(type, format, args); }
void LogMessage(MessageType type, const char *format, ...)
{ va_list a; va_start(a, format); emit(type, format, a); va_end(a); }
/* hw/xfree86/common/xf86Option.c 1.7.7 457-482 GetBoolValue, which later
 * servers export as xf86getBoolValue(Bool *, const char *), the form
 * xf86-video-intel 2.21.15 calls (uxa/intel_driver.c 228, intel_dri.c
 * 1536): an empty value is TRUE; 1/on/true/yes and 0/off/false/no by
 * xf86NameCmp; anything else is not a boolean (FALSE, *val unchanged).
 * The option parser's OPTV_BOOLEAN below uses it, as ParseOptionValue
 * 548-549 uses GetBoolValue. */
Bool xf86getBoolValue(Bool *val, const char *str)
{
    if (!val || !str) return FALSE;
    if (!*str || !xf86NameCmp(str, "1") || !xf86NameCmp(str, "on") || !xf86NameCmp(str, "true") ||
        !xf86NameCmp(str, "yes")) *val = TRUE;
    else if (!xf86NameCmp(str, "0") || !xf86NameCmp(str, "off") || !xf86NameCmp(str, "false") ||
             !xf86NameCmp(str, "no")) *val = FALSE;
    else return FALSE;
    return TRUE;
}
/* dix/window.c 1.7.7 3125-3250 (dixSaveScreens, SaveScreens) on the native
 * server: XACE admits the server client, no external screen saver
 * registers (ExternalScreenSaver NULL), ScreenSaverBlanking is the default
 * PreferBlanking, and the native server has no window tree for a saver
 * window, so TileScreenSaver fails and a screen whose DDX refuses to blank
 * is SCREEN_ISNT_SAVED, as upstream after a failed tile. The saver timer is
 * the session's blanking policy (no SetScreenSaverTimer). */
int SaveScreens(int on, int mode)
{
    enum { IS_BLANKED = 0, ISNT_SAVED = 1 };   /* windowstr.h 217-218 */
    if (!P) return BadImplementation;
    int what, type, saved = P->screen_saved ? P->screen_saved - 1 : SCREEN_SAVER_OFF;
    if (on == SCREEN_SAVER_FORCER) { what = mode == ScreenSaverReset ? SCREEN_SAVER_OFF : SCREEN_SAVER_ON; type = what; }
    else { what = on; type = what == saved ? SCREEN_SAVER_CYCLE : what; }
    for (int i = 0; i < screenInfo.numScreens && i < (int)XDDX_MAX_SCREENS; i++) {
        ScreenPtr s = screenInfo.screens[i];
        if (!s || !s->SaveScreen) continue;
        if (on == SCREEN_SAVER_FORCER) (*s->SaveScreen)(s, on);
        if (type == saved) continue;
        switch (type) {
        case SCREEN_SAVER_OFF:
            if (P->saver_blanked[i] == IS_BLANKED) (*s->SaveScreen)(s, what);
            break;
        case SCREEN_SAVER_CYCLE:
            if (P->saver_blanked[i] == IS_BLANKED) (*s->SaveScreen)(s, type);
            break;
        case SCREEN_SAVER_ON:
            P->saver_blanked[i] = (*s->SaveScreen)(s, what) ? IS_BLANKED : ISNT_SAVED;
            break;
        }
    }
    P->screen_saved = what + 1;
    return Success;
}
/* dix/window.c's screenIsSaved for the fb/mi GC layer (fbmi/native_fbmi_glue.h,
 * window.c NotClippedByChildren): the state SaveScreens above keeps. */
int xddx_screen_is_saved(void) { return P && P->screen_saved ? P->screen_saved - 1 : SCREEN_SAVER_OFF; }
/* dix/dispatch.c 184 clientErrorValue and include/globals.h 22 WindowTable
 * (no window tree: every root is NULL), read by the fb/mi GC layer. */
XID clientErrorValue;
WindowPtr WindowTable[MAXSCREENS];
/* hw/xfree86/os-support/linux/lnx_kmod.c 1.7.7 xf86LoadKernelModule runs
 * modprobe and answers 0 when the module cannot be loaded. CiukiOS loads a
 * display family's module by PCI ID before its DDX runs (KM7); there is no
 * on-demand loading by name, so a DDX's request is the failed modprobe and
 * the caller keeps its own answer (intel_device.c re-checks KMS). */
int xf86LoadKernelModule(const char *name) { (void)name; return 0; }
/* ISO C 7.22.2.2's portable rand() (RAND_MAX 32767), the server's libc
 * rand for driver caches (uxa-glyphs.c/uxa-render.c eviction slots), per
 * server run. */
static unsigned long xddx_rand_next = 1;
int xddx_rand(void)
{
    xddx_rand_next = xddx_rand_next * 1103515245ul + 12345ul;
    return (int)((xddx_rand_next / 65536ul) % 32768ul);
}
/* ISO C 7.22.5.2 qsort for driver code over the server's libdrm (libdrm
 * 2.4.110 xf86drmMode.c drmModeAtomicCommit sorts its items): a bounded
 * in-place insertion sort, as the nouveau port's private libdrm runtime;
 * the inputs are a handful of atomic property items. */
void xddx_qsort(void *data, size_t n, size_t size, int (*compare)(const void *, const void *))
{
    if (!data || !size || !compare || n > (size_t)-1 / size) return;
    unsigned char *base = data;
    for (size_t i = 1; i < n; i++)
        for (size_t j = i; j && compare(base + (j - 1) * size, base + j * size) > 0; j--)
            for (size_t k = 0; k < size; k++) {
                unsigned char v = base[(j - 1) * size + k];
                base[(j - 1) * size + k] = base[j * size + k]; base[j * size + k] = v;
            }
}
/* hw/xfree86/loader/dlloader.c:136-142 (xorg-server 1.7.7) opens driver
 * modules RTLD_LAZY: a function reference that no loaded object defines
 * stays unbound until its first call, where the dynamic linker ends the
 * server ("symbol lookup error"). A statically composed port binds such a
 * reference (its upstream configuration compiles the definition out) to a
 * definition calling this, so the server's use of the device ends the
 * bounded way: logged, the fault latched, nothing it was passed touched
 * (f7-family-radeon-r300.md 21.22). */
void xddx_unbound_symbol(const char *name)
{
    xf86Msg(X_ERROR, "symbol lookup error: undefined symbol: %s\n", name ? name : "?");
    if (P && !P->fault) P->fault = "unbound_symbol";
}
int xf86GetVerbosity(void) { return 0; }
void xf86PrintChipsets(const char *drvname, const char *drvmsg, SymTabPtr chips) {}
/* X protocol GC dispatch is absent in the native server: no X client creates
 * a GC, so these registrations (XAA ValidatePolyArc/PolyPoint of fx-ddxriva
 * and fx-ddxmga) cannot be reached through xddx_port. Latch a fault instead
 * of fabricating pixels if an integration error ever calls them. */
static void absent_gc(void) { if (P && !P->fault) P->fault = "x_gc_dispatch_absent"; }
void miPolyArc(DrawablePtr d, GCPtr gc, int n, xArc *a) { (void)d; (void)gc; (void)n; (void)a; absent_gc(); }
void miZeroPolyArc(DrawablePtr d, GCPtr gc, int n, xArc *a) { miPolyArc(d, gc, n, a); }
void miPolyPoint(DrawablePtr d, GCPtr gc, int mode, int n, DDXPointPtr a)
{ (void)d; (void)gc; (void)mode; (void)n; (void)a; absent_gc(); }
GCOps *XAAGetFallbackOps(void) { static GCOps ops = {.PolyArc = miPolyArc, .PolyPoint = miPolyPoint}; return &ops; }
void xf86PrintDepthBpp(ScrnInfoPtr scrp) {}
void xf86PrintModes(ScrnInfoPtr scrp) {}
char *XNFprintf(const char *format, ...)
{
    va_list args; va_start(args, format);
    va_list copy; va_copy(copy, args);
    int n = vsnprintf(NULL, 0, format, copy);
    va_end(copy);
    char *text = n >= 0 ? xalloc((unsigned long)n + 1) : NULL;
    if (text) vsnprintf(text, (size_t)n + 1, format, args);
    va_end(args);
    return text;
}
/* xnfstrdup (fx-ddxintel) is os.h's macro over xddx_strdup (xddx_dix.h,
 * fx-svga round 2): one copy routine, the same semantics. */
void xf86ShowUnusedOptions(int scrnIndex, pointer options) {}

/* xf86Option.c: option token lookup, including options not present in the
 * user configuration (their table default still has a value). */
OptionInfoPtr xf86TokenToOptinfo(const OptionInfoRec *table, int token)
{
    if (table) for (; table->name; table++) if (table->token == token) return (OptionInfoPtr)table;
    return NULL;
}

/* ---- device access (compiler.h, os-support) ---- */
static void poll_reset(void) { P->poll = NULL; P->polls = 0; P->poll_expired = false; }
void xddx_wait_begin(void) { if (P) poll_reset(); }
/* The port hooks (xddx.h struct xddx_hooks): the running port's hook, else
 * the default. Weak only for host harnesses without a port descriptor. */
__attribute__((weak)) int xddx_mapping_kind(uint64_t base, unsigned flags)
{ int (*h)(uint64_t, unsigned) = XDDX_HOOK(mapping_kind); return h ? h(base, flags) : -1; }
__attribute__((weak)) unsigned xddx_driver_vram_kb(void)
{ unsigned (*h)(void) = XDDX_HOOK(driver_vram_kb); return h ? h() : 0; }
__attribute__((weak)) void xddx_screen_dispose(ScrnInfoPtr s)
{ if (P && (P->framebuffer_owner || P->mapping_callbacks)) return;
  if (P) for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++)
      if (P->screens[i].scrn == s && P->screens[i].xvmc) return;
  void (*h)(ScrnInfoPtr) = XDDX_HOOK(screen_dispose); if (h) h(s); }
__attribute__((weak)) uint32_t xddx_wait_answer(const struct xddx_wait *w)
{ uint32_t (*h)(const struct xddx_wait *) = XDDX_HOOK(wait_answer); return h ? h(w) : w->done; }
__attribute__((weak)) const char *const *xddx_driver_modules(void)
{ const char *const *(*h)(void) = XDDX_HOOK(driver_modules); return h ? h() : NULL; }
__attribute__((weak)) const struct xddx_wait *xddx_wait_port(unsigned long port, unsigned width)
{ const struct xddx_wait *(*h)(unsigned long, unsigned) = XDDX_HOOK(wait_port); return h ? h(port, width) : NULL; }
__attribute__((weak)) bool xddx_wait_keep(unsigned long port, unsigned width, uint32_t value)
{ bool (*h)(unsigned long, unsigned, uint32_t) = XDDX_HOOK(wait_keep); return h ? h(port, width, value) : false; }
__attribute__((weak)) char **xddx_display_modes(const struct xddx_layout *l, const struct xddx_mode *m)
{ char **(*h)(const struct xddx_layout *, const struct xddx_mode *) = XDDX_HOOK(display_modes); return h ? h(l, m) : NULL; }
__attribute__((weak)) bool xddx_virtual_from_mode(void)
{ bool (*h)(void) = XDDX_HOOK(virtual_from_mode); return h ? h() : false; }
__attribute__((weak)) bool xddx_individual_modes(void)
{ bool (*h)(void) = XDDX_HOOK(individual_modes); return h ? h() : false; }
__attribute__((weak)) bool xddx_single_configuration(void)
{ bool (*h)(void) = XDDX_HOOK(single_configuration); return h ? h() : false; }
__attribute__((weak)) const struct xddx_wait *xddx_indexed_wait(unsigned long port, unsigned width)
{ const struct xddx_wait *(*h)(unsigned long, unsigned) = XDDX_HOOK(indexed_wait); return h ? h(port, width) : NULL; }
__attribute__((weak)) bool xddx_writes_allowed(void)
{ bool (*h)(void) = XDDX_HOOK(writes_allowed); return h ? h() : true; }
struct xddx_input_info inputInfo;
void miPointerGetPosition(void *device, int *x, int *y)
{ if (x) *x = P ? P->cursor_x : 0; if (y) *y = P ? P->cursor_y : 0; }
/* Historical DRI's miPointerPosition on the same native cursor state. */
void miPointerPosition(int *x, int *y) { miPointerGetPosition(inputInfo.pointer, x, y); }
/* The original DRI fullscreen path disables VT switching until its guarded
 * CloseFullScreen. Native leave/mode entry consult this same server bit. */
Bool xf86EnableVTSwitch(Bool enable)
{
    if (!P) return FALSE;
    Bool previous = !P->vt_switch_disabled;
    P->vt_switch_disabled = !enable;
    return previous;
}
__attribute__((weak)) int xddx_driver_abort_start(ScrnInfoPtr scrn)
{ int (*h)(ScrnInfoPtr) = XDDX_HOOK(driver_abort_start); return h ? h(scrn) : -95; }
__attribute__((weak)) bool xddx_3d_supported(void)
{ bool (*h)(void) = XDDX_HOOK(supported_3d); return h ? h() : false; }
__attribute__((weak)) int xddx_resume_2d(ScrnInfoPtr scrn)
{ int (*h)(ScrnInfoPtr) = XDDX_HOOK(resume_2d); return h ? h(scrn) : -95; }
__attribute__((weak)) int xddx_idle_2d(ScrnInfoPtr scrn)
{ int (*h)(ScrnInfoPtr) = XDDX_HOOK(idle_2d); return h ? h(scrn) : -95; }
__attribute__((weak)) bool xddx_driver_offscreen(void)
{ bool (*h)(void) = XDDX_HOOK(driver_offscreen); return h ? h() : false; }
/* Drivers wait on status registers in loops; some are unbounded and retrace
 * waits may spin a million reads. A run of reads of one listed register with
 * no other access in between is one wait. Past its time budget the wait is
 * answered with the value that ends the loop: an engine wait latches a fault
 * (the caller quarantines the engine), a retrace wait continues as the
 * driver does after its own timeout. */
static int poll_supervise(const struct xddx_wait *w, CARD32 *value)
{
    /* A request already failed; unwind further upstream sync loops without
     * spending another budget. result() still returns the latched failure,
     * so this answer never grants an idle proof to the platform. */
    if (w->engine && (P->fault || P->fault_hold)) { *value = xddx_wait_answer(w); return 1; }
    if (P->poll != w && !(P->poll && w->group && P->poll->group == w->group)) {
        P->poll = w; P->polls = 0; P->poll_expired = false;
        P->poll_start = P->sv->now_us(P->sv->ctx);
    }
    if (!P->poll_expired && (++P->polls & 63u) == 0) {
        uint64_t budget = w->engine ? XDDX_ENGINE_BUDGET_US : XDDX_RETRACE_BUDGET_US;
        if (P->sv->now_us(P->sv->ctx) - P->poll_start > budget || P->polls >= 1000000u) {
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
__attribute__((weak)) bool xddx_driver_halt_on_fault(void)
{ bool (*h)(void) = XDDX_HOOK(driver_halt_on_fault); return h ? h() : false; }
__attribute__((weak)) bool xddx_wait_preserve_write(unsigned long at,unsigned width)
{ bool (*h)(unsigned long, unsigned) = XDDX_HOOK(wait_preserve_write); return h ? h(at, width) : false; }
CARD32 xddx_mmio_read(const void *base, unsigned long offset, unsigned width)
{
    if (P && P->sv->physical_read) {
        uintptr_t address = (uintptr_t)base;
        if ((width != 8 && width != 16 && width != 32) || offset > UINTPTR_MAX - address) goto bad_read;
        address += offset;
        for (unsigned i = 0; i < 32; i++) {
            uintptr_t start = (uintptr_t)P->maps[i].address;
            uint32_t bytes = P->maps[i].bytes;
            if (!start || address < start || width / 8 > bytes || address - start > bytes - width / 8) continue;
            uint64_t physical = P->maps[i].physical + address - start;
            const struct xddx_wait *(*resolve)(uint64_t, unsigned) = XDDX_HOOK(physical_wait);
            const struct xddx_wait *w = resolve ? resolve(physical, width) : NULL;
            for (unsigned j = 0; !w && j < P->driver->wait_count; j++)
                if (physical >= P->pci.bar0 && physical - P->pci.bar0 == P->driver->waits[j].offset &&
                    width == P->driver->waits[j].width) w = &P->driver->waits[j];
            CARD32 value = 0xffffffffu;
            if (P->fault || P->fault_hold) return w ? xddx_wait_answer(w) : value;
            if (!w) poll_reset();
            else if (poll_supervise(w, &value)) return value;
            if (!P->sv->physical_read(P->sv->ctx, physical, width, &value)) return value;
            if (!P->fault) P->fault = "mmio_read_failed";
            return w ? xddx_wait_answer(w) : 0xffffffffu;
        }
bad_read:
        if (!P->fault) P->fault = "mmio_read_bounds";
        return 0xffffffffu;
    }
    const unsigned char *b = base;
    if (!P || !P->reg_map || b < P->reg_map || (unsigned long)(b - P->reg_map) + offset + width / 8 > P->reg_bytes)
        return 0xffffffffu;
    unsigned long at = (unsigned long)(b - P->reg_map) + offset;
    const struct xddx_wait *w = NULL;
    for (unsigned i = 0; i < P->driver->wait_count; i++)
        if (P->driver->waits[i].offset == at && P->driver->waits[i].width == width) w = &P->driver->waits[i];
    CARD32 value;
    if ((P->fault || P->fault_hold) && xddx_driver_halt_on_fault()) return w ? xddx_wait_answer(w) : 0;
    if (!w) poll_reset();
    else if (poll_supervise(w, &value)) return value;
    return P->sv->reg_read(P->sv->ctx, (uint32_t)at, width);
}
void xddx_mmio_write(void *base, unsigned long offset, unsigned width, CARD32 value)
{
    if (!xddx_writes_allowed()) return;
    if (P && P->sv->physical_write) {
        uintptr_t address = (uintptr_t)base;
        if (P->fault || P->fault_hold) return;
        if ((width != 8 && width != 16 && width != 32) || offset > UINTPTR_MAX - address) goto bad_write;
        address += offset;
        for (unsigned i = 0; i < 32; i++) {
            uintptr_t start = (uintptr_t)P->maps[i].address;
            uint32_t bytes = P->maps[i].bytes;
            if (!start || address < start || width / 8 > bytes || address - start > bytes - width / 8) continue;
            poll_reset();
            if (P->sv->physical_write(P->sv->ctx, P->maps[i].physical + address - start, width, value) && !P->fault)
                P->fault = "mmio_write_failed";
            return;
        }
bad_write:
        if (!P->fault) P->fault = "mmio_write_bounds";
        return;
    }
    unsigned char *b = base;
    if (!P || !P->reg_map || b < P->reg_map || (unsigned long)(b - P->reg_map) + offset + width / 8 > P->reg_bytes)
        return;
    if ((P->fault || P->fault_hold) && xddx_driver_halt_on_fault()) return;
    if (!xddx_wait_preserve_write((unsigned long)(b-P->reg_map)+offset,width)) poll_reset();
    /* fx-ddxmga: a failed checked configuration update stops register writes. */
    if (P->fault && !strcmp(P->fault, "config_write_failed")) return;
    P->sv->reg_write(P->sv->ctx, (uint32_t)((unsigned long)(b - P->reg_map) + offset), width, value);
}
/* A listed port-decoded status register (XDDX_WAIT_PORT) is supervised like
 * an MMIO one; any other access ends the current wait. */
static const struct xddx_wait *port_wait(unsigned long port, unsigned width)
{
    const struct xddx_wait *indexed = xddx_indexed_wait(port, width);
    if (indexed) return indexed;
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
    if ((P->fault || P->fault_hold) && xddx_driver_halt_on_fault()) return w ? xddx_wait_answer(w) : 0;
    if (!w) poll_reset();
    else if (poll_supervise(w, &value)) return value & 0xff;
    return P->sv->port_in(P->sv->ctx, (uint16_t)port);
}
void xddx_outb(unsigned long port, unsigned value)
{ if (P && !((P->fault || P->fault_hold) && xddx_driver_halt_on_fault()) && xddx_writes_allowed()) { poll_reset(); P->sv->port_out(P->sv->ctx, (uint16_t)port, (uint8_t)value); } }
unsigned xddx_inl(unsigned long port)
{
    if (!P) return 0xffffffffu;
    const struct xddx_wait *w = port_wait(port, 32);
    CARD32 value;
    if ((P->fault || P->fault_hold) && xddx_driver_halt_on_fault()) return w ? xddx_wait_answer(w) : 0;
    if (!w) poll_reset();
    else if (poll_supervise(w, &value)) return value;
    if (P->sv->port_in32) return P->sv->port_in32(P->sv->ctx, (uint16_t)port);
    unsigned v = 0;
    for (unsigned b = 0; b < 4; b++) v |= (unsigned)P->sv->port_in(P->sv->ctx, (uint16_t)(port + b)) << (8 * b);
    return v;
}
void xddx_outl(unsigned long port, unsigned value)
{
    if (!P || ((P->fault || P->fault_hold) && xddx_driver_halt_on_fault()) || !xddx_writes_allowed()) return;
    /* The index select of a wait in progress is part of that wait
     * (fx-svga round 2, xddx_wait_keep). */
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
    struct xddx *p = P;
    void *address = NULL;
    if (!p || p->framebuffer_owner || p->mapping_callbacks || *slot) return -1;
    /* The native owner cannot retain an unpublished mapping, and a
     * provider cannot tear down this server while the record is pending. */
    ++p->mapping_callbacks;
    int e = p->sv->map(p->sv->ctx, kind, phys, (uint32_t)bytes, &address);
    if (!e && address) { *slot = address; *size = bytes; }
    --p->mapping_callbacks;
    return e || !address ? -1 : 0;
}
int pci_device_map_range(struct pci_device *dev, pciaddr_t base, pciaddr_t size, unsigned flags, void **addr)
{
    if (!P || dev != &P->dev || !addr) return 22;
    *addr = NULL;
    if (P->framebuffer_owner || P->mapping_callbacks) return 16;
    if (P->sv->physical_read && P->sv->physical_write) {
        if (!size || size > UINT32_MAX || base > UINT64_MAX - size) return 22;
        bool inside = false;
        for (unsigned i = 0; i < 6; i++) {
            const struct pci_mem_region *r = &dev->regions[i];
            if (!r->is_IO && r->size >= size && base >= r->base_addr && base - r->base_addr <= r->size - size)
                inside = true;
        }
        if (!inside || P->fault || P->fault_hold) return 22;
        for (unsigned i = 0; i < 32; i++) if (!P->maps[i].address) {
            enum xddx_map_kind kind = flags & PCI_DEV_MAP_FLAG_WRITE_COMBINE ? XDDX_MAP_FRAMEBUFFER : XDDX_MAP_REGISTERS;
            void *mapping = NULL;
            ++P->mapping_callbacks;
            if (P->sv->map(P->sv->ctx, kind, base, (uint32_t)size, &mapping) || !mapping) {
                P->fault = "mmio_map_failed";
                --P->mapping_callbacks;
                return 12;
            }
            P->maps[i].address = *addr = mapping;
            P->maps[i].physical = base;
            P->maps[i].bytes = (uint32_t)size;
            P->maps[i].kind = kind;
            --P->mapping_callbacks;
            return 0;
        }
        P->fault = "mmio_map_limit";
        return 12;
    }
    /* Video memory is what drivers map write-combined; otherwise the first
     * mapping is the register aperture and a further one video memory
     * (xf86-video-tdfx TDFXMapMem maps BAR0 then BAR1, both only
     * PCI_DEV_MAP_FLAG_WRITABLE; fx-gap61 tdfxddx). The platform validates
     * the physical range. */
    int kind = xddx_mapping_kind(base, flags);
    bool frame = kind < 0 ? (bool)((flags & PCI_DEV_MAP_FLAG_WRITE_COMBINE) || P->reg_map) :
                           kind == XDDX_MAP_FRAMEBUFFER;
    if (frame ? map(XDDX_MAP_FRAMEBUFFER, base, (unsigned long)size, &P->fb_map, &P->fb_bytes)
              : map(XDDX_MAP_REGISTERS, base, (unsigned long)size, &P->reg_map, &P->reg_bytes)) return 12;
    *addr = frame ? P->fb_map : P->reg_map;
    return 0;
}
/* The platform leases this function before the native DDX is opened. */
int pci_device_has_kernel_driver(struct pci_device *dev) { return !P || dev != &P->dev; }
/* pciaccess 0.12 pci_device_map_legacy: only the 64 KiB VGA window (A0000h)
 * that drivers map for planar font and bank access. */
int pci_device_map_legacy(struct pci_device *dev, pciaddr_t base, pciaddr_t size, unsigned flags, void **addr)
{
    if (!P || dev != &P->dev || !addr) return 22;
    *addr = NULL;
    if (P->framebuffer_owner || P->mapping_callbacks) return 16;
    if (base != 0xA0000 || size != 0x10000 || map(XDDX_MAP_VGA, base, (unsigned long)size, &P->vga_map, &P->vga_bytes)) return 12;
    *addr = P->vga_map;
    return 0;
}
int pci_device_unmap_legacy(struct pci_device *dev, void *memory, pciaddr_t size)
{
    if (P && (P->framebuffer_owner || P->mapping_callbacks)) return 16;
    if (P && memory && memory == P->vga_map) {
        ++P->mapping_callbacks;
        P->sv->unmap(P->sv->ctx, XDDX_MAP_VGA, memory, (uint32_t)P->vga_bytes);
        P->vga_map = NULL; P->vga_bytes = 0;
        --P->mapping_callbacks;
    }
    return 0;
}
int pci_device_unmap_range(struct pci_device *dev, void *memory, pciaddr_t size)
{
    if (!P || !memory) return 0; /* upstream unmaps a framebuffer PreInit never mapped */
    /* The SAME retained owner pins registers and VGA as well as VRAM.
     * Only its named close releases the hold, after completion/detach. */
    if (P->framebuffer_owner || P->mapping_callbacks) return 16;
    if (P->sv->physical_read) {
        for (unsigned i = 0; i < 32; i++) if (P->maps[i].address == memory && P->maps[i].bytes == size) {
            ++P->mapping_callbacks;
            P->sv->unmap(P->sv->ctx, P->maps[i].kind, memory, (uint32_t)size);
            P->maps[i].address = NULL;
            --P->mapping_callbacks;
            return 0;
        }
        return 22;
    }
    if (memory == P->reg_map) {
        ++P->mapping_callbacks;
        P->sv->unmap(P->sv->ctx, XDDX_MAP_REGISTERS, memory, (uint32_t)P->reg_bytes);
        P->reg_map = NULL; P->reg_bytes = 0;
        --P->mapping_callbacks;
    } else if (memory == P->fb_map) {
        ++P->mapping_callbacks;
        P->sv->unmap(P->sv->ctx, XDDX_MAP_FRAMEBUFFER, memory, (uint32_t)P->fb_bytes);
        P->fb_map = NULL; P->fb_bytes = 0;
        --P->mapping_callbacks;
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
    uint32_t value = 0;
    /* fx-ddxintel: the host bridge (bus 0, device 0) through host_config_read. */
    if (dev == &P->host_bridge && P->sv->host_config_read) {
        if (P->sv->host_config_read(P->sv->ctx, (unsigned)o, &value)) return 5;
        *v = value; return 0;
    }
    if (dev == &P->dev && P->sv->config_read) {
        if (P->sv->config_read(P->sv->ctx, (unsigned)o, &value)) return 5;
        *v = value; return 0;
    }
    for (struct pci_catalogue *c=P->pci_devices; c; c=c->next) if (dev == &c->dev) {
        int e=P->sv->pci_read ? P->sv->pci_read(P->sv->ctx, dev->bus, dev->dev, dev->func, (unsigned)o, &value) : -19;
        if (e && !P->fault) P->fault="pci_read_failed";
        if (!e) *v = value;
        return e ? 5 : 0;
    }
    return 19;
}
struct pci_device *xddx_host_bridge(void)
{
    uint32_t id = 0, cls = 0;
    if (!P || !P->sv->host_config_read || P->sv->host_config_read(P->sv->ctx, 0, &id) ||
        P->sv->host_config_read(P->sv->ctx, 8, &cls) || (id & 0xffff) == 0xffff ||
        (cls >> 16) != 0x0600) return NULL;
    P->host_bridge.vendor_id = (uint16_t)id;
    P->host_bridge.device_id = (uint16_t)(id >> 16);
    P->host_bridge.device_class = cls >> 8;
    return &P->host_bridge;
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
/* Configuration writes belong to the platform: counted, and refused when
 * it supplies no checked masked-update callback. xf86-video-tdfx TDFXInitChips rewrites BAR0/BAR1 with the values
 * it read and the decode/snoop register; for one chip the refusal leaves the
 * BIOS assignment, which those writes would reproduce. */
int pci_device_cfg_write_bits(struct pci_device *dev, uint32_t mask, uint32_t value, pciaddr_t offset)
{
    if (!P) return 19;
    if (dev == &P->dev) {
        /* fx-ddxmga: the bound function, through the provider's optional
         * checked masked update (offsets/masks restricted, serialized). */
        P->config_writes++;
        if ((offset & 3) || offset > 252 || !P->sv->config_write) return 19;
        if (P->sv->config_write(P->sv->ctx, (unsigned)offset, mask, value)) {
            if (!P->fault) P->fault = "config_write_failed";
            return 5;
        }
        return 0;
    }
    /* fx-ddxsis: a discovered catalogue function (host-bridge quirks),
     * whole dwords through the platform's checked pci_write. */
    if (offset > 252 || (offset & 3)) return 22;
    P->config_writes++;
    if (mask != 0xffffffffu) return 19;
    for (struct pci_catalogue *c=P->pci_devices;c;c=c->next) if (dev==&c->dev) {
        int e=P->sv->pci_write ? P->sv->pci_write(P->sv->ctx,dev->bus,dev->dev,dev->func,(unsigned)offset,32,value) : -19;
        if(e && !P->fault) P->fault="pci_write_refused";
        return e ? 19 : 0;
    }
    return 19;
}
int pci_device_cfg_write_u32(struct pci_device *dev, uint32_t value, pciaddr_t offset)
{ return pci_device_cfg_write_bits(dev, 0xffffffffu, value, offset); }

pointer xf86MapDomainMemory(int ScreenNum, int Flags, struct pci_device *dev, ADDRESS Base, unsigned long Size)
{
    if (!P || Base != 0xA0000 || map(XDDX_MAP_VGA, Base, Size, &P->vga_map, &P->vga_bytes)) return NULL;
    return P->vga_map;
}
void xf86UnMapVidMem(int screenNum, pointer base, unsigned long size)
{
    if (P && (P->framebuffer_owner || P->mapping_callbacks)) return;
    if (P && base && base == P->vga_map) {
        ++P->mapping_callbacks;
        P->sv->unmap(P->sv->ctx, XDDX_MAP_VGA, base, (uint32_t)P->vga_bytes);
        P->vga_map = NULL; P->vga_bytes = 0;
        --P->mapping_callbacks;
    }
}

/* ---- configuration: one PCI entity, one device section, Option list ---- */
#include "xf86Parser.h" /* XF86ConfigRec, XF86OptionRec (xf86Optrec.h) */
/* parser/scan.c 952-983 xf86nameCompare (the parser's own comparison,
 * which common/xf86Helper.c xf86NameCmp forwards to), ASCII case folding:
 * the server's C locale. */
int xf86nameCompare(const char *s1, const char *s2)
{
    if (!s1 || *s1 == 0) return !s2 || *s2 == 0 ? 0 : 1;
    while (*s1 == '_' || *s1 == ' ' || *s1 == '\t') s1++;
    while (*s2 == '_' || *s2 == ' ' || *s2 == '\t') s2++;
    char c1 = *s1 >= 'A' && *s1 <= 'Z' ? (char)(*s1 + 32) : *s1;
    char c2 = *s2 >= 'A' && *s2 <= 'Z' ? (char)(*s2 + 32) : *s2;
    while (c1 == c2) {
        if (c1 == '\0') return 0;
        s1++; s2++;
        while (*s1 == '_' || *s1 == ' ' || *s1 == '\t') s1++;
        while (*s2 == '_' || *s2 == ' ' || *s2 == '\t') s2++;
        c1 = *s1 >= 'A' && *s1 <= 'Z' ? (char)(*s1 + 32) : *s1;
        c2 = *s2 >= 'A' && *s2 <= 'Z' ? (char)(*s2 + 32) : *s2;
    }
    return c1 - c2;
}
/* common/xf86Option.c 395-399 (xorg-server 1.7.7) xf86FindOptionValue,
 * which forwards to parser/Flags.c 315-347 xf86findOption/
 * xf86findOptionValue: the value of the named option of a parsed list, ""
 * for an option without a value (fx-intelops round 4: xf86-video-intel
 * 2.21.15 intel_module.c get_accel_method passes a Device section's
 * dev_option_lst). The native server's own holders stand for its
 * configuration (fx-chromeh6 part 3; one implementation since fx-h6land):
 * a GDevRec's options (NULL: the native device section has no parsed list,
 * its options are the port's, xddx_open) and a screen's options
 * (xf86CollectOptions sets them to the server) answer from the port's
 * options and the screen's extras, as xf86ProcessOptions reads them
 * (xf86-video-modesetting 0.9.0 driver.c reads "kmsdev" from
 * devSection->options and pEnt->device->options). */
static const char *option_value(const char *name);
char *xf86FindOptionValue(pointer options, const char *name)
{
    if (!name) return NULL;
    if (!options || (P && options == (pointer)P)) return (char *)option_value(name);
    for (XF86OptionPtr list = options; list; list = list->list.next)
        if (xf86nameCompare(list->opt_name, name) == 0) return list->opt_val ? list->opt_val : (char *)"";
    return NULL;
}
/* common/xf86Globals.c:153 defines xf86configptr (xf86Config.c assigns
 * the parsed configuration). The native server reads
 * no xorg.conf; like Xorg without one (xf86AutoConfig) it has a
 * configuration with no Device section list, so a driver that looks its
 * own section up (xf86-video-intel 2.21.15 intel_module.c
 * get_accel_method) finds none and keeps its configure default. The
 * port's options reach the screen's GDevRec (xddx_option), as before. */
static XF86ConfigRec native_config;
XF86ConfigPtr xf86configptr = &native_config;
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
/* common/xf86Helper.c 173-199 xf86AllocateScreen: one ScrnInfoRec in the
 * next screen configuration the port prepared (the server's screen slots
 * stand for xf86Screens), its driver and DriverFunc. Entities are added by
 * xf86AddEntityToScreen. fx-intelops round 4: xf86-video-intel 2.21.15
 * (intel_module.c intel_scrn_create) calls the pair directly;
 * xf86ConfigPciEntity is the same pair (xf86Bus.c), as upstream. */
ScrnInfoPtr xf86AllocateScreen(DriverPtr drv, int flags)
{
    (void)flags;
    if (!P) return NULL;
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; i++) {
        struct xddx_screen *s = &P->screens[i];
        if (!s->used || s->scrn) continue;
        ScrnInfoPtr scrn = xnfcalloc(sizeof(ScrnInfoRec), 1);
        if (!scrn) return NULL;
        scrn->privates = xnfcalloc(sizeof(DevUnion), 8);
        /* One entity per screen in this server: the list's one slot. */
        scrn->entityList = xnfcalloc(sizeof(int), 1);
        scrn->entityInstanceList = xnfcalloc(sizeof(int), 1);
        if (!scrn->privates || !scrn->entityList || !scrn->entityInstanceList) return NULL;
        scrn->scrnIndex = (int)i;
        scrn->origIndex = (int)i;
        scrn->imageByteOrder = IMAGE_BYTE_ORDER;
        scrn->bitmapBitOrder = BITMAP_BIT_ORDER;
        scrn->bitmapScanlineUnit = 32;
        scrn->bitmapScanlinePad = 32;
        scrn->confScreen = &s->conf;
        scrn->display = &s->display;
        scrn->pScreen = &s->screen;
        scrn->drv = drv ? drv : P->driver->driver;
        scrn->DriverFunc = scrn->drv ? scrn->drv->driverFunc : NULL;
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
/* common/xf86Bus.c 206-225 xf86AddEntityToScreen: the one PCI entity of
 * this server joins the screen's entity list; an entity already in a
 * screen's list is refused ("Requested Entity already in use!"), as no
 * entity of this server is ever shared (xf86IsEntitySharable). */
void xf86AddEntityToScreen(ScrnInfoPtr pScrn, int entityIndex)
{
    if (!pScrn || entityIndex == -1) return;
    if (pScrn->numEntities) { ErrorF("Requested Entity already in use!\n"); return; }
    pScrn->entityList[0] = entityIndex;
    pScrn->entityInstanceList[0] = 0;
    pScrn->numEntities = 1;
}
/* common/xf86Bus.c 598-614: ACCEL_IS_SHARABLE is set only by
 * xf86SetEntitySharable, which this server's ports never call (one screen
 * per entity); IS_SHARED_ACCEL therefore never matters either. */
Bool xf86IsEntitySharable(int entityIndex) { (void)entityIndex; return FALSE; }
void xf86SetEntityShared(int entityIndex) { (void)entityIndex; }
ScrnInfoPtr xf86ConfigPciEntity(ScrnInfoPtr pScrn, int scrnFlag, int entityIndex, PciChipsets *p_chip,
                                void *dummy, EntityProc init, EntityProc enter, EntityProc leave, pointer private)
{
    if (P && p_chip) for (PciChipsets *m = p_chip; m->numChipset >= 0; m++)
        if ((unsigned)m->PCIid == P->pci.device) { P->entity_chipset = m->numChipset; break; }

    /* One ScrnInfoRec per screen configuration the port prepared. */
    if (!P) return NULL;
    ScrnInfoPtr scrn = xf86AllocateScreen(P->driver->driver, scrnFlag);
    if (scrn) xf86AddEntityToScreen(scrn, entityIndex);
    return scrn;
}
EntityInfoPtr xf86GetEntityInfo(int entityIndex)
{
    EntityInfoPtr e = xnfcalloc(sizeof(EntityInfoRec), 1);
    if (!e || !P) return e;
    e->index = entityIndex;
    e->location.type = BUS_PCI;
    e->location.id.pci = &P->dev;
    e->chipset = P->entity_chipset;
    e->active = TRUE;
    e->device = &P->screens[P->alloc_owner ? P->alloc_owner - 1 : 0].device;
    return e;
}
struct pci_device *xf86GetPciInfoForEntity(int entityIndex) { return P ? &P->dev : NULL; }
Bool xf86CheckPciMemBase(struct pci_device *dev, memType base)
{
    if (!P || dev != &P->dev || !base) return FALSE;
    for (unsigned i = 0; i < 6; i++) if (dev->regions[i].base_addr == base) return TRUE;
    return FALSE;
}
void xf86UnclaimPciSlot(struct pci_device *dev) {}
/* common/xf86fbBus.c 51-75 (1.7.7): no frame buffer slot once a PCI slot is
 * claimed (pciSlotClaimed). The native profile's one entity is the PCI
 * function the platform bound (xddx_open), claimed before any probe, so a
 * driver's legacy BUS_NONE probe finds no slot (fx-chromeh6 part 3:
 * xf86-video-modesetting 0.9.0 Probe, reached only when its PciProbe found
 * no screen, as xf86CallDriverProbe orders them). */
int xf86ClaimFbSlot(DriverPtr drvp, int chipset, GDevPtr dev, Bool active)
{
    (void)drvp; (void)chipset; (void)dev; (void)active;
    return -1;
}
/* common/xf86Helper.c 2422-2440 (1.7.7): only a BUS_NONE entity is
 * configured. xf86GetEntityInfo(-1) is NULL and the native profile's one
 * entity (0) is BUS_PCI, so every call returns pScrn unchanged. */
ScrnInfoPtr xf86ConfigFbEntity(ScrnInfoPtr pScrn, int scrnFlag, int entityIndex, EntityProc init,
                               EntityProc enter, EntityProc leave, pointer private)
{
    (void)scrnFlag; (void)entityIndex; (void)init; (void)enter; (void)leave; (void)private;
    return pScrn;
}
pointer xf86LoadDrvSubModule(DriverPtr driver, const char *name)
{ return xf86LoadSubModule(NULL, name); }
Bool xf86IsPrimaryPci(struct pci_device *pPci) { return P && P->pci.primary; }
/* common/xf86Helper.c: xf86ScrnInfoPrivateCount lives as long as the X
 * server process, like the static indexes drivers and vgaHW cache from it
 * (vgaHWPrivateIndex, xf86CrtcConfigPrivateIndex). Here that is the life of
 * the combined port object: a destroyed and re-probed port keeps those
 * statics, so a slot is never reset while its allocator is loaded. Eight
 * slots (xf86AllocateScreen). */
/* fx-kmod K2 (docs/design/kernel-modules.md KM10.7 rule 3, KM10.9): the
 * server is now kernel resident and shared, and a port in a display module
 * is unloaded and loaded again with fresh statics. A reloaded driver that
 * allocates its own index (xf86-video-mga, -nv, -s3virge, -sis call
 * xf86AllocateScrnInfoPrivateIndex in their PreInit) would take a new slot
 * at every load and exhaust the eight after a few reloads, while the
 * server's own modules (vgaHW's vgaHWPrivateIndex, crtc.c's
 * xf86CrtcConfigPrivateIndex) keep theirs for the life of the kernel. Each
 * slot therefore records who allocated it (the caller's return address:
 * kernel text for the server's modules, module text for a port), and the
 * module release gives back the slots allocated from the module's text
 * (xddx_forget). A number only: it is never dereferenced. Xorg's count
 * lives and dies with the server process (common/xf86Helper.c
 * xf86ScrnInfoPrivateCount, xorg-server 1.7.7); a module's load is that
 * process for its port. */
#define XDDX_SCRN_PRIVATES 8
static unsigned long scrn_private_site[XDDX_SCRN_PRIVATES];
__attribute__((noinline)) int xf86AllocateScrnInfoPrivateIndex(void)
{
    unsigned long site = (unsigned long)__builtin_return_address(0);
    for (int i = 0; i < XDDX_SCRN_PRIVATES; i++)
        if (!scrn_private_site[i]) { scrn_private_site[i] = site ? site : 1; return i; }
    return -1;
}
/* The module release (KM10.5 step 11): the ScrnInfo private slots a port in
 * [lo, hi) allocated are free again. Only with no server run open. */
void xddx_forget(uint32_t lo, uint32_t hi)
{
    if (xddx_current) return;
    for (int i = 0; i < XDDX_SCRN_PRIVATES; i++)
        if ((uint32_t)scrn_private_site[i] >= lo && (uint32_t)scrn_private_site[i] < hi) scrn_private_site[i] = 0;
}
/* fx-kmod K2 (KM10.7 rule 2, section 12 last bullet; directive K2: one X
 * server in the kernel, exported to the modules' ports). What the server
 * keeps of the port that runs it, audited over every file-scope object of
 * the server sources:
 *   xddx_current        the run: its record (the port's allocator gave it),
 *                       the port's descriptor and hooks, its services table,
 *                       its option list, the wait in progress and a latched
 *                       fault label (a literal of the port or the server);
 *   framebuffer_owner  the retained kernel identity, including before DRI
 *                       backend attach and after detach during physical close;
 *   xf86Screens[],      ScrnInfoRec/ScreenRec of the run, holding the
 *   screenInfo.screens  driver's entry points and private records;
 *   ConfiguredMonitor   the run's DDC record;
 *   the I2C bus list, the DIX privates registry (key addresses are driver
 *   statics), the callback manager, atoms, properties, pixmaps, extensions:
 *                       all inside the run and released by xddx_destroy
 *                       (xddx_i2c_forget, xddx_objects_reset ->
 *                       dixResetPrivates and InitCallbackManager,
 *                       xddx_free_all, xddx_reset_server).
 * After a successful xddx_destroy none of these is set, so the scanner's
 * rule is simple: a server run that is still open and belongs to the module
 * (any of its pointers in [lo, hi)) is retained, once per pointer, and so is
 * a table entry left non-NULL. A port's stop that only leaves the VT
 * (xddx_leave) keeps its run for the next start: the module's exit must
 * destroy it (<family>_port_destroy) before the scan can pass, as an X
 * server unloads a driver module only after its screens are closed
 * (hw/xfree86/loader/loadmod.c UnloadModule, xorg-server 1.7.7). Only
 * addresses are compared: no record of the module is read. */
static unsigned xddx_in(const void *p, uint32_t lo, uint32_t hi)
{
    uint32_t a = (uint32_t)(unsigned long)p;   /* kernel addresses are 32 bit (sync.h ksync_addr_in) */
    return p && a >= lo && a < hi;
}
unsigned xddx_references(uint32_t lo, uint32_t hi)
{
    unsigned n = 0;
    const struct xddx *p = xddx_current;
    if (p) {
        n += xddx_in(p, lo, hi) + xddx_in(p->driver, lo, hi) + xddx_in(p->sv, lo, hi) + xddx_in(p->options, lo, hi);
        n += xddx_in(p->poll, lo, hi) + xddx_in(p->fault, lo, hi) + xddx_in(p->blocks, lo, hi);
        /* Services may be kernel-owned while their DRM provider/context is
         * in a family module. Inspect the independent retained roots too. */
        if (p->sv && !xddx_in(p->sv, lo, hi))
            n += xddx_in(p->sv->drm, lo, hi) + xddx_in(p->sv->drm_ctx, lo, hi);
        n += xddx_in(p->framebuffer_owner, lo, hi) + xddx_in(p->scanout_owner, lo, hi);
    }
    for (unsigned i = 0; i < MAXSCREENS; i++)
        n += xddx_in(screens[i], lo, hi) + xddx_in(screenInfo.screens[i], lo, hi);
    /* Exported mutable data a driver may store into (kmod_exports.py
     * LIBRARY_REVIEWED_DATA "xserver"): the monitor record and the input
     * pointer handle. */
    n += xddx_in(ConfiguredMonitor, lo, hi) + xddx_in(inputInfo.pointer, lo, hi);
    if (xddx_events_references) n += xddx_events_references(lo, hi);
    if (xddx_glx_references) n += xddx_glx_references(lo, hi);
    return n;
}
/* fx-kmod K2 (KM10.4 step 4, KM10.5 step 6): the display binding's end,
 * with the module still loaded. Several ports keep their run open across
 * stops (their stop is LeaveVT, xddx_leave, and the next start EnterVT), so
 * after the hand-back the run of a port in the unbinding module would still
 * name the module and the unload's dry-run scan would refuse it for ever:
 * the module's exit runs only after that scan. The display class therefore
 * destroys a run whose port descriptor lies in the module's read-only run
 * [lo, hi), as an X server closes every screen before it unloads a driver
 * module (hw/xfree86/loader/loadmod.c UnloadModule, xorg-server 1.7.7). The
 * port has left the VT and the display is on its firmware mode, so the
 * driver's CloseScreen finds vtSema clear and restores nothing (the X.Org
 * CloseScreen convention). 0 (also with no run, or another port's run), or
 * xddx_destroy's error with the run kept (the binding then stays
 * QUARANTINED). The module's own pointer to the run is never used again: no
 * start follows the binding's end, and a reload has fresh statics. */
int xddx_unbind(uint32_t lo, uint32_t hi)
{
    struct xddx *p = xddx_current;
    if (!p || !xddx_in(p->driver, lo, hi)) return 0;
    return xddx_destroy(p);
}
/* Entity privates (common/xf86Bus.c): indexes are handed out in order and
 * kept across server generations of one server lifetime, as
 * xf86EntityPrivateCount is; a destroyed port is a new X server process
 * (xddx_reset_server). The slots live with each screen configuration
 * (fx-ddxmga, 16 slots). */
int xf86AllocateEntityPrivateIndex(void) { return entity_private_count < 16 ? entity_private_count++ : -1; }
DevUnion *xf86GetEntityPrivate(int entity, int index)
{
    (void)entity;
    return P && P->alloc_owner && index >= 0 && index < 16 ? &P->screens[P->alloc_owner-1].entity_private[index] : NULL;
}
Bool xf86IsEntityShared(int entity) { return FALSE; }
int xf86GetNumEntityInstances(int entity) { return 1; }
void xf86SetEntitySharable(int entity) {}
void xf86SetEntityInstanceForScreen(ScrnInfoPtr s, int entity, int instance)
{
    (void)entity; if (!s) return;
    if (!s->entityInstanceList) s->entityInstanceList = xddx_calloc(1, sizeof(int));
    if (s->entityInstanceList) s->entityInstanceList[0] = instance;
}
pointer xf86LoadSubModule(ScrnInfoPtr pScrn, const char *name)
{
    /* Built into the port: vgahw, fb, xaa, ramdac, shadowfb, i2c (native I2C
     * registration is an explicit capability, xddx_driver_i2c). Native DDC
     * is present only after the port qualifies pin resources and bounded
     * retrace (xddx_driver_ddc), or as a registration-only name of
     * xddx_driver_modules. The vbe/int10 modules are offered only to a port
     * opted into the DDC-only VBE broker with its complete transport
     * (xddx_driver_vbe_ddc, fx-ddxintel); the firmware profile owns every
     * other VBE operation. */
    if (!xf86NameCmp(name, "ddc") && xddx_driver_ddc()) return (pointer)1;
    /* The DRI1 module (xorg-server 1.7.7 hw/xfree86/dri, built in): its
     * setup runs at every load, as LoadSubModule's (dri_ext.c). */
    if (!xf86NameCmp(name, "dri")) return xddx_dri_module_load(NULL, NULL);
    static const char *const present[] = {"vgahw", "fb", "xaa", "exa", "ramdac", "shadowfb", "i2c"};
    for (unsigned i = 0; i < sizeof(present) / sizeof(*present); i++)
        if (!xf86NameCmp(name, present[i])) return (pointer)1;
    if (xddx_vbe_ddc_available() && (!xf86NameCmp(name, "vbe") || !xf86NameCmp(name, "int10") || !xf86NameCmp(name, "ddc")))
        return (pointer)1;
    /* Further registration-only modules the driver descriptor names. */
    for (const char *const *m = xddx_driver_modules(); m && *m; m++)
        if (!xf86NameCmp(name, *m)) return (pointer)1;
    return NULL;
}
#include "xf86Optrec.h"
pointer xf86NewOption(char *name, char *value)
{
    if(!name || strlen(name)>255 || (value && strlen(value)>4095))return NULL;
    size_t names=strlen(name)+1, values=value?strlen(value)+1:0;
    XF86OptionPtr o=xcalloc(1,sizeof(*o)+names+values);
    if(!o)return NULL;
    o->opt_name=(char *)(o+1);memcpy(o->opt_name,name,names);
    if(value){o->opt_val=o->opt_name+names;memcpy(o->opt_val,value,values);}
    return o;
}
void xf86CollectOptions(ScrnInfoPtr pScrn, pointer extraOpts)
{
    struct xddx_screen *s=xddx_screen(pScrn);
    if(!s)return;
    s->extra_options=extraOpts;
    pScrn->options=P;
}
pointer xf86FindOption(pointer options, const char *name) { return NULL; }
void xf86MarkOptionUsedByName(pointer options, const char *name) {}
/* ValueUnion's Bool member is named `bool`; all members share offset 0. */
static Bool *option_bool(OptionInfoPtr o) { return (Bool *)&o->value; }
Bool xf86GetOptValULong(const OptionInfoRec *table, int token, unsigned long *value)
{
    for (const OptionInfoRec *o = table; o && o->name; o++)
        if (o->token == token && o->found) { *value = o->value.num; return TRUE; }
    return FALSE;
}
static const char *option_value(const char *name)
{
    for (unsigned i = 0; P && i < P->option_count; i++)
        if (!xf86NameCmp(P->options[i].name, name)) return P->options[i].value ? P->options[i].value : "";
    if(P && P->alloc_owner && P->alloc_owner<=XDDX_MAX_SCREENS)
        for(XF86OptionPtr o=P->screens[P->alloc_owner-1].extra_options;o;o=o->list.next)
            if(!xf86NameCmp(o->opt_name,name))return o->opt_val?o->opt_val:"";
    return NULL;
}
static int number(const char *s, int *out)
{
    int v = 0, any = 0;
    for (; *s >= '0' && *s <= '9'; s++) { v = v * 10 + (*s - '0'); any = 1; }
    *out = v;
    return any && !*s;
}
/* xf86Option.c's OPTV_INTEGER uses strtoul(..., 0), including hexadecimal
 * MemCFG options. Do not overflow the signed decimal frequency parser. */
static bool option_ulong(const char *s, unsigned long *out)
{
    while (*s==' ' || *s=='\t') s++;
    bool minus=*s=='-';
    if (*s=='+' || *s=='-') s++;
    unsigned base=10;
    if (s[0]=='0' && (s[1]=='x' || s[1]=='X')) { base=16;s+=2; }
    else if (s[0]=='0') base=8;
    unsigned long value=0;bool any=false;
    for (;*s;s++) {
        unsigned digit=*s>='0' && *s<='9' ? (unsigned)(*s-'0') :
            *s>='a' && *s<='f' ? (unsigned)(*s-'a')+10 :
            *s>='A' && *s<='F' ? (unsigned)(*s-'A')+10 : 255;
        if (digit>=base || value>(~0ul-digit)/base) return false;
        value=value*base+digit;any=true;
    }
    if(any)*out=minus?0ul-value:value;
    return any;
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
            if (option_ulong(v, &o->value.num)) o->found = TRUE;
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
            if (xf86getBoolValue(option_bool(o), v)) o->found = TRUE;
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
/* xf86ModeHSync, xf86ModeVRefresh, xf86DeleteMode: monitor.c upstream selections.
 * Monitor checks follow xorg-server 1.7.7 common/xf86Mode.c and
 * modes/xf86Modes.c. Preserve float rounding at the original boundaries. */
/* xf86ModeVRefresh: crtc.c, statement for statement modes/xf86Modes.c. */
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
/* mi/mibank.c miLCM and miScanLineWidth, selected whole (generate.py
 * SELECT['mibank.c']): xf86ValidateModes' line pitch rule below. */
#include "gen/mibank.c.inc"
/* xf86Mode.c 1366-1372 and 1610-1620 (fx-intelops round 6, lead decision
 * R5-3): the first member of the driver's pitch list, in the list's order,
 * that is at least the virtual width and at least the pitch already chosen,
 * and that miScanLineWidth keeps unchanged for the virtual size. -1: none. */
static int list_pitch(const int *linePitches, int virtX, int virtY, int atLeast, int apertureSize,
                      PixmapFormatRec *bank, int pitchInc)
{
    for (int i = 0; linePitches[i] != 0; i++)
        if (linePitches[i] >= virtX && linePitches[i] >= atLeast &&
            linePitches[i] == miScanLineWidth(virtX, virtY, linePitches[i], apertureSize, bank, pitchInc))
            return linePitches[i];
    return -1;
}
int xf86ValidateModes(ScrnInfoPtr scrp, DisplayModePtr availModes, char **modeNames,
                      ClockRangePtr clockRanges, int *linePitches, int minPitch, int maxPitch,
                      int pitchInc, int minHeight, int maxHeight, int virtualX, int virtualY,
                      int apertureSize, LookupModeFlags strategy)
{
    /* xf86Mode.c: pitchInc is in bits, not a count of whole pixels. The
     * i740 passes 8 at every framebuffer depth. Validate the resulting
     * pitch below rather than rejecting a subpixel increment. */
    if (!scrp || !availModes || !clockRanges || pitchInc <= 0 || scrp->bitsPerPixel <= 0) return -1;
    /* xf86Mode.c 1216-1219: an empty list is a driver error. */
    if (linePitches && linePitches[0] <= 0) return -1;
    /* xf86Mode.c 1319-1326: the pixmap format miScanLineWidth pads by, and
     * the virtual width increment (8 unless the driver set one). The server
     * runs depths 8, 15, 16 and 24 only (xf86SetDepthBpp), so the depth-1
     * format of a depth <= 4 screen is never needed. */
    PixmapFormatRec *bank = scrp->depth > 4 ? &scrp->fbFormat : NULL;
    if (scrp->xInc <= 0) scrp->xInc = 8;
    int pitch;
    if (linePitches) {
        /* xf86Mode.c 1335-1343: the list's extremes replace minPitch and
         * maxPitch. 1366-1372: the virtual width (the Display subsection's
         * Virtual line, the layout's pitch) is rounded up to xInc and the
         * pitch is the first list member that holds it (R5-3: the screen's
         * displayWidth may then exceed the layout's pitch; the port reports
         * the DDX's pitch, which is the frame's). The virtual height grows
         * with the modes below (1592-1640), so the pitch is chosen per mode. */
        minPitch = maxPitch = linePitches[0];
        for (int i = 1; linePitches[i] > 0; i++) {
            if (linePitches[i] > maxPitch) maxPitch = linePitches[i];
            if (linePitches[i] < minPitch) minPitch = linePitches[i];
        }
        if (virtualX <= 0) return -1;
        virtualX = ((virtualX + scrp->xInc - 1) / scrp->xInc) * scrp->xInc;
        pitch = -1;
        if (virtualY > 0) {
            pitch = list_pitch(linePitches, virtualX, virtualY, -1, apertureSize, bank, pitchInc);
            if (pitch < minPitch || pitch > maxPitch) return -1;
        }
    } else {
        /* Without a list the frame keeps the layout's pitch: a pitch that
         * pitchInc does not divide is refused, not rounded (deviation from
         * 1.7.7's miScanLineWidth rounding, recorded in xddx.md). */
        pitch = virtualX > minPitch ? virtualX : minPitch;
        if (virtualX <= 0 || (maxPitch > 0 && pitch > maxPitch)) return -1;
        if (((long)pitch * scrp->bitsPerPixel) % pitchInc) return -1;
    }
    int bytes = (scrp->bitsPerPixel + 7) / 8, count = 0, height = 0;
    DisplayModePtr first = NULL, last = NULL;
    for (DisplayModePtr m = availModes; m; m = m->next) {
        m->status = MODE_OK;
        /* xf86Mode.c 1597-1640: with a list and no fixed virtual height, a
         * mode taller than the accepted ones revalidates the pitch for the
         * new virtual height (never below the pitch already chosen). */
        int mode_pitch = pitch, mode_height = height;
        if (linePitches && virtualY <= 0 && (m->VDisplay > height || pitch < 0)) {
            mode_height = m->VDisplay > height ? m->VDisplay : height;
            mode_pitch = mode_height > 0 ? list_pitch(linePitches, virtualX, mode_height, pitch, apertureSize,
                                                      bank, pitchInc) : -1;
        }
        if (m->HDisplay > virtualX) m->status = MODE_VIRTUAL_X;
        else if (linePitches && (mode_pitch < minPitch || mode_pitch > maxPitch)) m->status = MODE_BAD_WIDTH;
        else if (virtualY > 0 && m->VDisplay > virtualY) m->status = MODE_VIRTUAL_Y;
        else if (maxHeight > 0 && m->VDisplay > maxHeight) m->status = MODE_VIRTUAL_Y;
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
        /* EDID sync/clock limits reach the monitor through xf86EdidMonitorSet and
         * are checked by xf86CheckModeForMonitor above, as 1.7.7 xf86Mode.c's
         * xf86ValidateModes does (fx-xddxinteg: the fx-ddxcirrus extra
         * xf86ValidateModesSync pass rejected every mode of a range-less EDID). */
        /* xf86InitialCheckModeForDriver's xf86CheckModeSize: the frame must fit
         * in videoRam. The aperture limit applies when the driver gives one;
         * xf86-video-tdfx passes a negative availableMem, which the real
         * server's miScanLineWidth ignores for linear (unbanked) formats. */
        else if (scrp->videoRam > 0 && (long)mode_pitch * (m->VDisplay - 1) * bytes + (long)m->HDisplay * bytes >
                 (long)scrp->videoRam * 1024) m->status = MODE_MEM;
        else if (apertureSize > 0 && (long)mode_pitch * m->VDisplay * bytes > (long)apertureSize) m->status = MODE_MEM;
        else if (P->sv->mode_allowed && !P->sv->mode_allowed(P->sv->ctx, (unsigned)m->HDisplay, (unsigned)m->VDisplay)) m->status = MODE_BAD;
        else if (P->sv->timing_allowed && !P->sv->timing_allowed(P->sv->ctx, (uint32_t)m->Clock * 1000, (unsigned)m->HTotal, (unsigned)m->VTotal)) m->status = MODE_BAD;
        else if (scrp->ValidMode) {
            /* xf86Mode.c 1641-1654: the driver's final say sees the
             * proposed virtual geometry. */
            if (linePitches) {
                scrp->virtualX = virtualX;
                scrp->virtualY = virtualY > 0 ? virtualY : mode_height;
                scrp->displayWidth = mode_pitch;
            }
            m->status = scrp->ValidMode(scrp->scrnIndex, m, FALSE, MODECHECK_FINAL);
        }
        if (m->status != MODE_OK) continue;
        if (scrp->monitor && scrp->monitor->DDC &&
            scrp->monitor->nHsync && scrp->monitor->nVrefresh) {
            DisplayModePtr next = m->next;
            m->next = NULL;
            xf86ValidateModesSync(scrp, m, scrp->monitor);
            m->next = next;
            if (m->status != MODE_OK) continue;
        }
        if (scrp->monitor && scrp->monitor->DDC && scrp->monitor->maxPixClock > 0 &&
            m->Clock > scrp->monitor->maxPixClock) { m->status = MODE_CLOCK_HIGH; continue; }
        if (m->VDisplay > height) height = m->VDisplay;
        pitch = mode_pitch;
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

/* ---- screen services: visual registrations and real CPU pixmap lifetime ---- */
void miClearVisualTypes(void) {}
Bool miSetVisualTypes(int depth, int visuals, int bitsPerRGB, int preferredVis) { return TRUE; }
Bool miSetPixmapDepths(void) { return TRUE; }
int miGetDefaultVisualMask(int depth) { return depth == 8 ? PseudoColorMask | StaticColorMask | TrueColorMask | DirectColorMask | StaticGrayMask | GrayScaleMask : TrueColorMask | DirectColorMask; }
Bool miCreateDefColormap(ScreenPtr pScreen) { return TRUE; }
void miInitializeBackingStore(ScreenPtr pScreen) {}
Bool miDCInitialize(ScreenPtr pScreen, miPointerScreenFuncPtr funcs) { return TRUE; }
/* fb/fbscreen.c fbSetupScreen's registrations from the fb GC layer
 * (xddx/build.py FBMI): the running port's xddx_hooks fb_layer when its
 * composition links that layer (the Intel UXA composition), NULL otherwise.
 * fx-intelops round 4: a hook, not weak references: in the kernel the layer
 * lives in INTEL.CKM with its names private (link_ports), where a weak
 * reference of the kernel's server could never resolve (KM14). */
static const struct xddx_fb_layer *fb_layer(void)
{
    const struct xddx_fb_layer *l = XDDX_HOOK(fb_layer);
    return l && l->create_gc && l->get_spans && l->get_image && l->change_window_attributes ? l : NULL;
}
DevPrivateKey fbGetScreenPrivateKey(void); /* fb/fballpriv.c (FB_SCREEN_PRIVATE) */
static Bool close_screen(int index, ScreenPtr pScreen)
{
    /* fb/fbscreen.c fbCloseScreen 40-42: the fb screen private that
     * fbAllocatePrivates allocated (fbScreenInit, with the fb GC layer). The
     * native screen owns no depths, visuals or devPrivate to free. */
    (void)index;
    if (fb_layer() && pScreen) {
        xfree(dixLookupPrivate(&pScreen->devPrivates, fbGetScreenPrivateKey()));
        dixSetPrivate(&pScreen->devPrivates, fbGetScreenPrivateKey(), NULL);
    }
    return TRUE;
}
void NoopDDA(void) {}
/* miSetZeroLineBias: the pinned mi/miscrinit.c (ciuki/fbmi/miscrinit.c),
 * since fx-intelops round 3 the screen private the fb/mi zero-width lines
 * read (miGetZeroLineBias). */
void SetTimeSinceLastInputEvent(void) {}
int xddx_pixmap_byte_pad(int width, int depth)
{
    int bpp = xddx_bits_per_pixel(depth);
    if (!bpp || width < 0 || width > (0x7fffffff - 31) / bpp) return 0;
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
    /* fx-vialand: a lent DRI1 screen (services->dri1_authorize, the VIA
     * platform's existing master) has the DRI module by the platform's
     * authority, as DRIScreenInit admits it (dri.c), whether or not this
     * server's start loaded the dri module: its record utilities
     * (DRIQueryVersion, DRICreatePCIBusID) resolve with it, as in
     * fx-chromefin, where they were always built in. */
    if (name && xddx_dri1_available && xddx_dri1_available() &&
        (!xf86NameCmp(name,"GlxSetVisualConfigs") || !xf86NameCmp(name,"drmAvailable") ||
         !xf86NameCmp(name,"DRIQueryVersion") || !xf86NameCmp(name,"DRICreatePCIBusID"))) return TRUE;
    if (name && !xf86NameCmp(name, "drmGetLibVersion") && xserver_drm_provider()) return TRUE;
    /* fx-intelops round 6: drmAvailable is libdrm's, which the dri module
     * brings into the server's namespace (hw/xfree86/dri links libdrm;
     * loader.c LoaderSymbol 250-253 finds it once the module is loaded):
     * resolvable exactly when this server loaded the dri module, as at
     * start with a DRM provider (server.c xddx_open, ModuleDefaults). The
     * GLX module's GlxSetVisualConfigs stays unresolvable: the server has
     * no GLX extension module (decision R5-4 keeps Radeon UMS DRI1 gated). */
    if (name && xddx_current && xddx_current->dri_module_loaded &&
        ((!xf86NameCmp(name, "drmAvailable") && xserver_drm_provider()) ||
         !xf86NameCmp(name, "DRIQueryVersion") || !xf86NameCmp(name, "DRICreatePCIBusID"))) return TRUE;
    /* fx-intelops round 4: DRI2Version, the entry of the dri2 module that
     * 1.7.7 loads by default (xf86Config.c 116-118 ModuleDefaults) and that
     * this server has built in (dri2.c); xf86-video-intel 2.21.15
     * I830DRI2ScreenInit (intel_dri.c 1563-1570) asks for it. */
    static const char *const built_in[] = {"vgaHWFreeHWRec", "vgaHWGetHWRec", "vgaHWSetStdFuncs",
        "DRI2Version"}; /* dri symbols above, never GLX */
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
/* fb/fbscreen.c fbGetScreenPixmap: the screen header borrows the frame
 * the driver gives it. CPU pixmaps use the pinned DIX/FB routines. */
static PixmapPtr get_screen_pixmap(ScreenPtr pScreen) { return &pScreen->pixmap; }
/* fb/fbwindow.c 1.7.7 _fbGetWindowPixmap answers the window's private,
 * which fbCreateWindow (fbwindow.c 36-46) sets to the screen pixmap; this
 * server has no Composite (no window has a pixmap of its own), so every
 * window's pixmap is the screen pixmap. */
static PixmapPtr get_window_pixmap(WindowPtr w)
{
    ScreenPtr screen = w ? w->drawable.pScreen : NULL;
    return screen && screen->GetScreenPixmap ? screen->GetScreenPixmap(screen) : NULL;
}
static void block_handler(int index, pointer data, pointer timeout, pointer mask) {}
static void wakeup_handler(int index, pointer data, unsigned long result, pointer mask) {}
/* miScreenInit: CreateScreenResources; the screen pixmap header exists. */
static Bool create_screen_resources(ScreenPtr pScreen) { return TRUE; }
/* fbGetImage, fbCopyWindow: registrations a driver may wrap (fx-svga round
 * 2). fbScreenInit assigns them. */
static void get_image(DrawablePtr d, int sx, int sy, int w, int h, unsigned int format, unsigned long planes, char *out) {}
static void copy_window(WindowPtr w, DDXPointRec old, RegionPtr source) {}
Bool fbScreenInit(ScreenPtr pScreen, pointer bits, int xsize, int ysize, int dpix, int dpiy, int width, int bpp)
{
    /* Native visual setup, borrowed screen header and CPU pixmap hooks. */
    ScrnInfoPtr scrn = xf86Screens[pScreen->myNum];
    struct xddx_screen *s = xddx_screen(scrn);
    if (!s) return FALSE;
    pScreen->width = (short)xsize;
    pScreen->height = (short)ysize;
    pScreen->rootDepth = (unsigned char)scrn->depth;
    pScreen->CloseScreen = close_screen;
    pScreen->BlockHandler = block_handler; /* miScreenInit: NoopDDA */
    pScreen->WakeupHandler = wakeup_handler;
    pScreen->CreateScreenResources = create_screen_resources;
    pScreen->GetScreenPixmap = get_screen_pixmap;
    /* Pinned mi/miscrinit.c and fb/fbpixmap.c routines (fx-ddxintel). */
    pScreen->ModifyPixmapHeader = miModifyPixmapHeader;
    pScreen->CreatePixmap = fbCreatePixmap;
    pScreen->BitmapToRegion = fbPixmapToRegion;
    pScreen->DestroyPixmap = fbDestroyPixmap;
    pScreen->totalPixmapSize = sizeof(PixmapRec);
    pScreen->pixmap.drawable = (DrawableRec){.type = DRAWABLE_PIXMAP,
        .depth = (unsigned char)scrn->depth, .bitsPerPixel = (unsigned char)bpp,
        .width = (unsigned short)xsize, .height = (unsigned short)ysize,
        .pScreen = pScreen, .serialNumber = NEXT_SERIAL_NUMBER};
    pScreen->pixmap.refcnt = 1;
    pScreen->GetImage = get_image;
    pScreen->CopyWindow = copy_window;
    /* fb/fbscreen.c fbSetupScreen 111 and 125: QueryBestSize (dix/gc.c
     * CreateDefaultTile asks it) and UnrealizeFont (dixfonts.c CloseFont). */
    pScreen->QueryBestSize = fbQueryBestSize;
    pScreen->UnrealizeFont = fbUnrealizeFont;
    /* With the port's fb GC layer (xddx_hooks fb_layer: the Intel UXA
     * composition): the rest of
     * fbSetupScreen 106-134 that layer serves (the fb GC and screen
     * privates, CreateGC, GetSpans, GetImage, ChangeWindowAttributes) and
     * miScreenInit's zero-line bias (mi/miscrinit.c 291), which its
     * zero-width lines read. Without it no GC of the server has fb's
     * private and nothing reads the bias, so the other ports' screens
     * allocate nothing more. */
    const struct xddx_fb_layer *fb = fb_layer();
    if (fb) {
        if (!fbAllocatePrivates(pScreen, NULL)) return FALSE;
        pScreen->CreateGC = fb->create_gc;
        pScreen->GetSpans = fb->get_spans;
        pScreen->GetImage = fb->get_image;
        pScreen->ChangeWindowAttributes = fb->change_window_attributes;
        /* fbSetupScreen's GetWindowPixmap (fx-intelops round 4, item 1b):
         * the pixmap a window is drawn into, read by fb (the native
         * view's fbGetWindowPixmap, native_fbmi.h) and by UXA
         * (uxa_get_drawable_pixmap) for the DRI2 windows (dri2.c). */
        pScreen->GetWindowPixmap = get_window_pixmap;
        miSetZeroLineBias(pScreen, DEFAULTZEROLINEBIAS);
        /* mi/miscrinit.c miCreateScreenResources 170: devPrivate is the screen
         * pixmap, which the driver's close path destroys before chaining
         * down (xf86-video-intel 2.21.15 uxa.c uxa_close_screen 385-392:
         * DestroyPixmap drops UXA's reference of the front BO). Here it is
         * the screen's own record: fbDestroyPixmap frees its privates and
         * never the record (xddx_pixmap_untrack). */
        pScreen->devPrivate = &pScreen->pixmap;
    }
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
/* fbPictureInit and GetPictureScreen: render.c (fx-r300 continuation 20). */
/* fb/fbcmap_mi.c fbCreateDefColormap is miCreateDefColormap. */
Bool fbCreateDefColormap(ScreenPtr pScreen) { return miCreateDefColormap(pScreen); }
/* os-support xf86BlockSIGIO/xf86UnblockSIGIO: no input arrives from a signal
 * handler here (xddx_dix.h). */
int xf86BlockSIGIO(void) { return 0; }
void xf86UnblockSIGIO(int wasset) {}

/* xf86DuplicateMode and xf86ModesAdd, which fx-svga round 2 added here,
 * are the pinned xf86Modes.c of monitor.c (gen/mode_helpers.c.inc). */

/* ---- protocol extensions (dix/extension.c), on the ONE native server ----
 * Bounded kernel frontend dispatch below retains the original MainProc and
 * SwappedMainProc. Registration does not authenticate a display lease. */
struct extension {
    ExtensionEntry entry;
    struct extension *next;
    int (*main)(ClientPtr), (*swapped)(ClientPtr);
    Bool dispatchable;
    char name[64];
};
struct extension_request { ClientPtr client; unsigned char *reply; unsigned capacity, used; int error; };
ClientPtr xddx_extension_client(void)
{
    struct extension_request *r = P ? P->extension_dispatch : NULL;
    return r && xddx_client_active && xddx_client_active(r->client) ? r->client : NULL;
}
Bool xddx_extensions_busy(void) { return P && (P->extension_dispatch || P->extensions_closing); }
ExtensionEntry *AddExtension(char *name, int NumEvents, int NumErrors, int (*MainProc)(ClientPtr),
                             int (*SwappedMainProc)(ClientPtr), void (*CloseDownProc)(ExtensionEntry *),
                             unsigned short (*MinorOpcodeProc)(ClientPtr))
{
    if (!P || xddx_extensions_busy() || !name || !*name || strlen(name) >= 64 ||
        !MainProc || !SwappedMainProc || !MinorOpcodeProc || NumEvents < 0 || NumErrors < 0 ||
        NumEvents > 64 || NumErrors > 128 || P->extension_count >= 128 || CheckExtension(name)) return NULL;
    int event = 64, error = 128;
    for (struct extension *r = P->extensions; r; r = r->next) {
        if (r->entry.eventLast > event) event = r->entry.eventLast;
        if (r->entry.errorLast > error) error = r->entry.errorLast;
    }
    if (event + NumEvents > 128 || error + NumErrors > 256) return NULL;
    struct extension *e = xcalloc(1, sizeof(*e));
    if (!e) return NULL;
    unsigned n = 0;
    for (; name[n] && n + 1 < sizeof(e->name); n++) e->name[n] = name[n];
    e->entry.name = e->name;
    e->entry.index = (int)P->extension_count;
    e->entry.base = 128 + (int)P->extension_count; /* EXTENSION_BASE */
    e->entry.CloseDown = CloseDownProc;
    e->entry.MinorOpcode = MinorOpcodeProc;
    e->entry.eventBase = NumEvents ? event : 0;
    e->entry.eventLast = NumEvents ? event + NumEvents : 0;
    e->entry.errorBase = NumErrors ? error : 0;
    e->entry.errorLast = NumErrors ? error + NumErrors : 0;
    e->main = MainProc; e->swapped = SwappedMainProc;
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
    if (!P || xddx_extensions_busy()) return;
    if (P->historical_dri_backend && (!P->historical_dri_drain ||
        P->historical_dri_drain(P->historical_dri_backend))) return;
    P->extensions_closing = true;
    while (P && P->extensions) {
        struct extension *e = P->extensions;
        P->extensions = e->next;
        if (e->entry.CloseDown) e->entry.CloseDown(&e->entry);
        xfree(e);
    }
    P->extension_count = 0;
    P->historical_dri_extension = NULL;
    P->historical_dri_loader = NULL;
    P->historical_dri_loaded = false;
    P->historical_dri_generation = 0;
    P->extensions_closing = false;
}
unsigned short StandardMinorOpcode(ClientPtr client) { return ((xReq *)client->requestBuffer)->data; }
/* hw/xfree86/loader/loadext.c 1.7.7 NewExtensionModule and LoadExtension
 * (47-94): a module's ExtensionModule is copied into the server's list
 * and its setupFunc runs at once; mi/miinitext.c InitExtensions 560-567
 * calls each listed initFunc whose disable flag is clear, once per server
 * generation, after InitOutput has initialised the screens (dix/main.c
 * 204-208; xddx_init_extensions, server.c after ScreenInit). The list
 * lives as long as the loaded modules, beyond any generation, so it is
 * static storage, not the generation's allocator (whose blocks a
 * generation end frees); a full list is NewExtensionModule's failed
 * xrealloc, after which LoadExtension returns without the entry. The
 * built-in modules that call it: dri (drimodule.c driSetup). */
#define XDDX_EXTENSION_MODULES 8
static ExtensionModule extension_modules[XDDX_EXTENSION_MODULES + 1];
static unsigned extension_module_count;
void LoadExtension(ExtensionModule *e, Bool builtin)
{
    (void)builtin;
    if (!e || !e->name || extension_module_count >= XDDX_EXTENSION_MODULES) return;
    ExtensionModule *n = &extension_modules[extension_module_count++];
    n->name = e->name;
    n->initFunc = e->initFunc;
    n->disablePtr = e->disablePtr;
    n->setupFunc = e->setupFunc;
    n->initDependencies = e->initDependencies;
    if (e->setupFunc) e->setupFunc();
}
void xddx_init_extensions(void)
{
    for (unsigned i = 0; i < extension_module_count; i++) {
        ExtensionModule *ext = &extension_modules[i];
        if (ext->initFunc && (!ext->disablePtr || !*ext->disablePtr)) ext->initFunc();
        /* The native frontend dispatches what an audited provider enables
         * (xddx_extension_enable): the listed modules are the server's
         * built-in ones, whose protocol units are compiled whole (dri:
         * xf86dri.c, dri_ext.c). An initFunc that registered nothing (DRI
         * without a DRI screen in this generation) enables nothing. */
        if (CheckExtension(ext->name)) xddx_extension_enable(ext->name);
    }
}
Bool xddx_extension_enable(const char *name)
{
    if (!P || !name || xddx_extensions_busy()) return FALSE;
    for (struct extension *e = P->extensions; e; e = e->next) if (!strcmp(e->name, name)) {
        e->dispatchable = TRUE; return TRUE;
    }
    return FALSE;
}
int WriteToClient(ClientPtr who, int count, char *buf)
{
    struct extension_request *r = P ? P->extension_dispatch : NULL;
    if (P) P->extension_replies++;
    if (!r) return count; /* registration-only legacy fixtures */
    if (r->error) return -1;
    unsigned padded = count >= 0 && count <= 65536 ? ((unsigned)count + 3u) & ~3u : 65537u;
    if (r->client != who || (count && !buf) || padded > r->capacity - r->used) {
        r->error = BadAlloc; who->noClientException = BadAlloc; return -1;
    }
    if (count) memcpy(r->reply + r->used, buf, (unsigned)count);
    if (padded > (unsigned)count) memset(r->reply + r->used + count, 0, padded - (unsigned)count);
    r->used += padded;
    return count;
}
int xddx_extension_dispatch(ClientPtr client, const void *request, unsigned bytes,
                            void *reply, unsigned capacity, unsigned *written)
{
    if (written) *written = 0;
    if (!P || P->fault || !written || !request || (!reply && capacity) || capacity > 65536 ||
        !xddx_client_active || !xddx_client_active(client)) return BadAccess;
    if (xddx_extensions_busy() || (xddx_resources_busy && xddx_resources_busy())) return BadAccess;
    if (bytes < sizeof(xReq) || bytes > 65536 || (bytes & 3)) return BadLength;
    xReq header; memcpy(&header, request, sizeof(header));
    unsigned length = header.length;
    if (client->swapped) length = (length >> 8) | ((length & 255) << 8);
    if (length != bytes / 4) return BadLength;
    struct extension *e = P->extensions;
    while (e && e->entry.base != header.reqType) e = e->next;
    if (!e || !e->dispatchable) return BadRequest;
    /* fx-intelops round 6: a request runs between the DRI wakeup and block
     * (dri.c xddx_request_begin); a DRM lock a client keeps past the bounded
     * wait refuses it. */
    if (xddx_request_begin(P)) return BadAccess;
    void *copy = xalloc(bytes);
    if (!copy) { xddx_request_end(P); return BadAlloc; }
    memcpy(copy, request, bytes);
    pointer saved_buffer = client->requestBuffer;
    unsigned saved_length = client->req_len;
    int saved_exception = client->noClientException;
    unsigned long saved_owner = P->alloc_owner;
    struct extension_request r = {client, reply, capacity, 0, 0};
    P->extension_dispatch = &r;
    client->requestBuffer = copy; client->req_len = length; client->noClientException = Success;
    int result = (client->swapped ? e->swapped : e->main)(client);
    client->requestBuffer = saved_buffer; client->req_len = saved_length;
    client->noClientException = saved_exception;
    P->extension_dispatch = NULL;
    P->alloc_owner = saved_owner;
    xfree(copy);
    xddx_request_end(P);
    if (r.error) result = r.error;
    if (result == Success) *written = r.used;
    else if (r.used) memset(reply, 0, r.used); /* no partial reply on refusal */
    return result;
}
int dixLookupWindow(WindowPtr *result, XID id, ClientPtr client, Mask access_mode)
{
    if (result) *result = NULL;
    if (!result || !client || access_mode != DixGetAttrAccess) return BadAccess;
    WindowPtr window = xddx_legacy_lookup ? xddx_legacy_lookup(id, client) : NULL;
    if (!window) { client->errorValue = id; return BadWindow; }
    *result = window;
    return Success;
}
void SwapShorts(short *list, unsigned long count) /* dix/swaprep.c */
{
    char n;
    while (count--) { swaps(list, n); list++; }
}
void RRSendConfigNotify(ScreenPtr pScreen) {}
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
/* MakeAtom: properties.c interns names (dix/atom.c); regions: native_regions.c. */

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
    if (!s || P->framebuffer_owner) return FALSE;
    s->offscreen = *FullBox;
    return TRUE;
}
/* Qualified pinned offscreen areas: fbman.c. Existing ports keep their
 * previous refusal until their descriptor opts in. */
Bool xf86PurgeUnlockedOffscreenAreas(ScreenPtr pScreen) { return !P || !P->framebuffer_owner; }
/* xf86fbman.c xf86InitFBManagerArea: the same single region as
 * xf86InitFBManager, PixelArea pixels from the top-left at the screen pitch. */
Bool xf86InitFBManagerArea(ScreenPtr pScreen, int PixelArea, int Verbosity)
{
    ScrnInfoPtr scrn = xf86Screens[pScreen->myNum];
    struct xddx_screen *s = xddx_screen(scrn);
    if (!s || P->framebuffer_owner || !scrn || scrn->displayWidth <= 0 || PixelArea < scrn->displayWidth) return FALSE;
    int rows = PixelArea / scrn->displayWidth;
    s->offscreen = (BoxRec){0, 0, (short)scrn->displayWidth, (short)(rows > 32767 ? 32767 : rows)};
    return TRUE;
}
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
                          const CARD32 *argb, bool forced)
{
#ifdef ARGB_CURSOR
    xf86CursorInfoPtr info = s->cursor;
    if (!info->LoadCursorARGB) return -2;
    struct cursor_record *r = cursor_record(s);
    if (!r) return -1;
    r->bits.width = (unsigned short)width;
    r->bits.height = (unsigned short)height;
    r->bits.xhot = (unsigned short)hot_x;
    r->bits.yhot = (unsigned short)hot_y;
    r->bits.argb = (CARD32 *)argb;
    int e = 0;
    if (!forced && info->UseHWCursorARGB && !info->UseHWCursorARGB(&s->screen, &r->cursor)) e = -1;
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
int xddx_ramdac_decide(struct xddx_screen *s, const struct xddx_ramdac *d)
{
    xf86CursorInfoPtr info = s->cursor;
    if (!s->scrn->vtSema) return 0;
    if (d->force_count) return 1;
    struct cursor_record *r = cursor_record(s);
    if (!r) return -1;
    r->bits.width = (unsigned short)d->width; r->bits.height = (unsigned short)d->height;
    r->bits.xhot = (unsigned short)d->hot_x; r->bits.yhot = (unsigned short)d->hot_y;
#ifdef ARGB_CURSOR
    if (d->has_argb) {
        r->bits.argb = (CARD32 *)d->argb;
        int hw = info->UseHWCursorARGB && info->UseHWCursorARGB(&s->screen, &r->cursor);
        r->bits.argb = NULL;
        return hw;
    }
#endif
    /* Without ARGB cursors the server only has the mono bitmap pair. */
    return d->has_mono && d->height <= (unsigned)info->MaxHeight && d->width <= (unsigned)info->MaxWidth &&
        (!info->UseHWCursor || info->UseHWCursor(&s->screen, &r->cursor));
}
int xddx_ramdac_argb(struct xddx_screen *s, const struct xddx_ramdac *d, bool load)
{
#ifdef ARGB_CURSOR
    xf86CursorInfoPtr info = s->cursor;
    if (!d->has_argb || !info->LoadCursorARGB) return 0;
    if (!load) return 1;
    struct cursor_record *r = cursor_record(s);
    if (!r) return -1;
    r->bits.width = (unsigned short)d->width; r->bits.height = (unsigned short)d->height;
    r->bits.xhot = (unsigned short)d->hot_x; r->bits.yhot = (unsigned short)d->hot_y;
    r->bits.argb = (CARD32 *)d->argb;
    if (!(info->Flags & HARDWARE_CURSOR_UPDATE_UNHIDDEN)) info->HideCursor(s->scrn);
    info->LoadCursorARGB(s->scrn, &r->cursor);
    r->bits.argb = NULL;
    return 1;
#else
    (void)s; (void)d; (void)load;
    return 0;
#endif
}
void xf86DestroyCursorInfoRec(xf86CursorInfoPtr info)
{
    /* A DDX may free its cursor record in its own CloseScreen before the
     * server's generation cleanup (Cirrus; xf86-video-vmware
     * vmwareCursorCloseScreen, fx-svga round 2): remove the registration
     * first, so the server role no longer holds it. */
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
int xf86XVListGenericAdaptors(ScrnInfoPtr pScrn, XF86VideoAdaptorPtr **Adaptors)
{
    /* Original xf86xv.c initializes the result even for an empty list. */
    if (Adaptors) *Adaptors = NULL;
    return 0;
}
Bool xf86XVScreenInit(ScreenPtr pScreen, XF86VideoAdaptorPtr *Adaptors, int num)
{
    struct xddx_screen *s = xddx_screen(xf86Screens[pScreen->myNum]);
    if (!s || num < 0 || num > 64 || (num && !Adaptors)) return FALSE;
    XF86VideoAdaptorPtr *copy = num ? xcalloc(num, sizeof(*copy)) : NULL;
    if (num && !copy) return FALSE;
    for (int i = 0; i < num; i++) {
        if (!Adaptors[i]) { xfree(copy); return FALSE; }
        copy[i] = Adaptors[i];
    }
    xfree(s->adaptors); s->adaptors = copy;
    s->adaptor_count = num;
    return TRUE;
}
/* xf86xv.c: generic adaptors and offscreen surfaces are registrations
 * only; nothing in CiukiOS dispatches them (as with xf86XVScreenInit). */
int xf86XVRegisterGenericAdaptorDriver(xf86XVInitGenericAdaptorPtr InitFunc) { return 1; }
Bool xf86XVRegisterOffscreenImages(ScreenPtr pScreen, XF86OffscreenImagePtr images, int num) { return TRUE; }
XF86VideoAdaptorPtr xf86XVAllocateVideoAdaptorRec(ScrnInfoPtr pScrn) { return xcalloc(1, sizeof(XF86VideoAdaptorRec)); }
/* Color-key painting on native pixmaps: shared fb.c. XVideo clients and
 * window GC dispatch remain outside this native interface. */
void xf86XVCopyPacked(const void *src, void *dst, int srcPitch, int dstPitch, int h, int w)
{
    const unsigned char *s = src; unsigned char *d = dst;
    for (; h > 0; h--, s += srcPitch, d += dstPitch) bytes_copy(d, s, (unsigned long)w * 2);
}
void xf86XVCopyYUV12ToPacked(const void *srcy, const void *srcv, const void *srcu, void *dst,
                             int srcPitchy, int srcPitchuv, int dstPitch, int h, int w)
{
    /* xf86xv.c 1.7.7: little-endian Y0 U Y1 V, chroma shared by two
     * consecutive rows. Byte stores also admit unaligned native buffers. */
    const uint8_t *y = srcy, *u = srcu, *v = srcv; uint8_t *out = dst;
    if (!y || !u || !v || !out || w < 0 || h < 0 || (w & 1) ||
        srcPitchy < w || srcPitchuv < w / 2 || (int64_t)dstPitch < (int64_t)w * 2) return;
    for (int row = 0; row < h; row++) {
        for (int x = 0; x < w; x += 2) {
            out[x * 2] = y[x]; out[x * 2 + 1] = u[x / 2];
            out[x * 2 + 2] = y[x + 1]; out[x * 2 + 3] = v[x / 2];
        }
        y += srcPitchy; out += dstPitch;
        if (row & 1) { u += srcPitchuv; v += srcPitchuv; }
    }
}

/* ---- Native VBE: DDC only. VBEInit/VBEExtendedInit/vbeDoEDID/vbeFree are
 * the pinned vbe.c view (native_vbe.c) over the int10 broker in
 * native_ddc.c, offered only to a port opted into xddx_driver_vbe_ddc
 * (fx-ddxintel). Mode queries/changes stay with the firmware profile and
 * latch a fault if reached. Opt-in I2C DDC and monitor policy live in
 * ddc.c/monitor.c. ---- */
static void unreachable_firmware(void) { if (P && !P->fault) P->fault = "firmware_module_absent"; }
Bool VBEGetVBEMode(vbeInfoPtr pVbe, int *mode) { unreachable_firmware(); return FALSE; }
Bool VBESetVBEMode(vbeInfoPtr pVbe, int mode, VbeCRTCInfoBlock *crtc) { unreachable_firmware(); return FALSE; }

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
        if (f.device > 31 || f.function > 7 || f.vendor_id == 0xffff) {
            if (!P->fault) P->fault="pci_catalogue_invalid";
            return NULL;
        }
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
/* libpciaccess common_iterator.c: exact-slot lookup is a slot iterator;
 * returned devices outlive it. The shared catalogue owns their allocation. */
struct pci_device *pci_device_find_by_slot(uint32_t domain, uint32_t bus, uint32_t dev, uint32_t func)
{
    if (!P || !P->sv->pci_at || domain || bus > 255 || dev > 31 || func > 7) return NULL;
    struct pci_device_iterator i = {.slot = true, .by_slot = {.domain=domain, .bus=bus, .dev=dev, .func=func}};
    return pci_device_next(&i);
}
struct pci_device *pci_device_get_parent_bridge(struct pci_device *dev)
{
    if (!P || !dev || dev->domain || !dev->bus || !P->sv->pci_at || !P->sv->pci_read) return NULL;
    bool known = dev == &P->dev;
    for (struct pci_catalogue *c=P->pci_devices; c; c=c->next) if (dev == &c->dev) known = true;
    if (!known) return NULL;
    struct pci_device_iterator i = {.by_id = {.vendor_id=PCI_MATCH_ANY, .device_id=PCI_MATCH_ANY,
        .subvendor_id=PCI_MATCH_ANY, .subdevice_id=PCI_MATCH_ANY, .device_class=0x060400, .device_class_mask=0xffff00}};
    struct pci_device *bridge, *parent = NULL;
    while ((bridge = pci_device_next(&i))) {
        uint32_t buses = 0;
        if (pci_device_cfg_read_u32(bridge, &buses, 0x18)) return NULL;
        unsigned primary = buses & 255, secondary = buses >> 8 & 255, subordinate = buses >> 16 & 255;
        if (primary != bridge->bus || secondary <= primary || subordinate < secondary) {
            if (!P->fault) P->fault = "pci_bridge_invalid";
            return NULL;
        }
        if (secondary != dev->bus) continue;
        if (parent) { if (!P->fault) P->fault = "pci_parent_ambiguous"; return NULL; }
        parent = bridge;
    }
    return P->fault ? NULL : parent;
}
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
/* fx-intelops round 3: the rest of the file namespace xf86-video-intel
 * 2.21.15 UXA names (sysfs backlight write, stat of a backlight interface,
 * access(2) of a DRI driver path). Nothing exists to find: ENOENT, as on a
 * system without sysfs, and a write to a descriptor open never returned is
 * EBADF. */
int *xddx_errno_location(void);
long xddx_no_file_write(int fd, const void *buffer, size_t bytes)
{ (void)fd; (void)buffer; (void)bytes; *xddx_errno_location() = 9; return -1; }
int xddx_no_file_stat(const char *path, void *buffer)
{ (void)path; (void)buffer; *xddx_errno_location() = 2; return -1; }
int xddx_no_file_access(const char *path, int mode)
{ (void)path; (void)mode; *xddx_errno_location() = 2; return -1; }

/* The device section of the configuration being probed (fx-ddxmga: it carries
 * the measured videoRam); one native head serves every instance. */
GDevPtr xf86GetDevFromEntity(int entityIndex, int instance)
{ (void)instance; return P && entityIndex==0 ? &P->screens[P->alloc_owner ? P->alloc_owner-1 : 0].device : NULL; }
void xf86DisableRandR(void) { }
void xf86VDrvMsgVerb(int index, MessageType type, int verb, const char *fmt, va_list ap) { emit(type,fmt,ap); }
/* Free p only if it is a live tracked block: default modes may live in one
 * compact pool and carry static names (gen/mode_helpers.c.inc E6). */
void xddx_free_tracked(void *p)
{
    for (struct block *b=P ? P->blocks : NULL; b; b=b->next) if ((void *)(b+1)==p) { xfree(p); return; }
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
void xf86XVFreeVideoAdaptorRec(XF86VideoAdaptorPtr a) { xfree(a); }
/* EXA screen-pixmap services; unsupported optional modules are refused. */
#include "exa.h"
#include "shadow.h" /* the pristine 1.7.7 header (fx-xddxinteg) */
#include "damagestr.h"
pointer LoadSubModule(pointer mod, const char *name, const char **paths, const char **subdirs,
    pointer options, const XF86ModReqInfo *req, int *major, int *minor)
{
    if (!xf86NameCmp(name, "exa") && (!req || req->majorversion == 2)) return (pointer)1;
    if (!xf86NameCmp(name, "dri")) return xddx_dri_module_load(major, minor);
    if (major) *major = 1; if (minor) *minor = 0; return NULL;
}
void LoaderErrorMsg(const char *name, const char *sub, int major, int minor) {}
/* EXA registration, sync markers and pixmap offsets: exa.c; the linear
 * offscreen manager: fbman.c (fx-ddxchrome, shared since fx-xddxinteg). */
int *xddx_errno_location(void);
/* Native DRM mappings: drm.c. Hosted libc mappings are never interposed. */
Bool xf86IsPc98(void) { return FALSE; }
void xf86ShowClocks(ScrnInfoPtr scrn, MessageType from) {}
void xf86GetClocks(ScrnInfoPtr scrn, int num, Bool (*clock)(ScrnInfoPtr,int),
    void (*protect)(ScrnInfoPtr,Bool), void (*blank)(ScrnInfoPtr,Bool), IOADDRESS reg,
    int mask, int known_index, int known_value)
{ /* Only fixed-clock, pre-Blade chips call this unavailable probe. */
    if (P && !P->fault) P->fault = "fixed_clock_probe_absent";
}
/* The only scanf format used by the native DDX inventory: GammaBrightness.
 * Decimal gamma and a decimal signed integer; strict bounded input. */
int xddx_scan_gamma(const char *text, double *real, int *integer)
{
    if (!text || !real || !integer) return 0;
    unsigned pos = 0, digits = 0; double value = 0, place = 1; int sign = 1;
    while (text[pos] == ' ' || text[pos] == '\t') pos++;
    if (text[pos] == '-' || text[pos] == '+') { if (text[pos] == '-') sign = -1; pos++; }
    while (pos < 40 && text[pos] >= '0' && text[pos] <= '9') { value = value * 10 + text[pos++] - '0'; digits++; }
    if (text[pos] == '.') { pos++; while (pos < 40 && text[pos] >= '0' && text[pos] <= '9') {
        place *= 10; value += (text[pos++] - '0') / place; digits++; } }
    if (!digits || pos >= 40) return 0;
    *real = value * sign;
    while (text[pos] == ' ' || text[pos] == '\t') pos++;
    sign = 1; if (text[pos] == '-' || text[pos] == '+') { if (text[pos] == '-') sign = -1; pos++; }
    unsigned v = 0; digits = 0;
    while (pos < 60 && text[pos] >= '0' && text[pos] <= '9') {
        if (v > 214748363u) return 1;
        v = v * 10 + (unsigned)(text[pos++] - '0'); digits++;
    }
    if (!digits || v > 2147483647u) return 1;
    *integer = (int)v * sign; return 2;
}

/* fabs: the exact sign-bit builtin of libc/math.h and xddx_dix.h. */
int xddx_gettimeofday(struct timeval *tv)
{
    uint64_t us=P ? P->sv->now_us(P->sv->ctx) : 0;
    tv->tv_sec=(long)(us/1000000); tv->tv_usec=(long)(us%1000000); return 0;
}

/* fx-ddxintel: release after an engine timeout or a 3D borrow needs the
 * port's owner proof; every other port releases at once. */
__attribute__((weak)) bool xddx_release_ready(ScrnInfoPtr scrn)
{ bool (*h)(ScrnInfoPtr) = XDDX_HOOK(release_ready); return h ? h(scrn) : true; }
