/* Shared X server service layer of the DDX ports: the server side that a
 * ported X.Org driver calls, on the platform services of include/xddx.h.
 * Included once by a driver's translation unit after the driver sources
 * (which see only the prototypes of include/xserver.h). It holds no VBE call
 * and no register programming: memory, messages, the int10 transport, port
 * and bus access, configuration and options, the monitor section, the mode
 * list, and the registrations a ScreenInit makes. The including unit defines
 * XDDX_ENTRIES (size of its entry-point trace) before this file.
 * SPDX-License-Identifier: MIT */
enum { XDDX_EIO = 5, XDDX_ENOMEM = 12, XDDX_ENODEV = 19, XDDX_EINVAL = 22, XDDX_EOPNOTSUPP = 95 };
#define XDDX_SCREENS 3u
#define XDDX_TRACE 64u
#define XDDX_STATE_PAGES 2
#define XDDX_REAL_BLOCKS 8u
#define XDDX_VERBOSITY 1 /* xf86DrvMsgVerb levels above this are dropped */

/* ------------------------------------------------------------------------
 * Server state. One adapter; up to XDDX_SCREENS cached X screen configurations
 * (PreInit results), at most one of them initialized (ScreenInit).
 * ------------------------------------------------------------------------ */
struct xddx_block { struct xddx_block *prev, *next; int owner; size_t bytes; };
struct xddx_screen {
    bool used, preinit, initialized, away;
    uint32_t stamp;
    /* configuration (the xorg.conf of this screen) */
    uint8_t bpp;
    bool linear, timed;
    uint16_t width, height; /* fixed size of a timed or windowed screen */
    uint8_t crtc[59];
    char name[12], *names[2];
    /* server objects */
    ScrnInfoRec scrn;
    ScreenRec screen;
    MonRec monitor;
    confScreenRec conf;
    DispRec disp;
    EntityInfoRec entity;
    int entities[1];
    DisplayModeRec ddc_mode;
    VisualRec visual;
    /* registrations made by VESAScreenInit */
    xf86LoadPaletteProc *load_palette;
    int palette_bits;
    void (*dpms)(ScrnInfoPtr, int, int);
    ShadowUpdateProc shadow_update;
    ShadowWindowProc shadow_window;
    uint8_t *fb_bits;
    uint32_t fb_bytes, fb_pitch;
    DGAFunctionPtr dga;
    int dga_modes;
};
static struct {
    bool open;
    struct xddx_services sv;
    struct pci_device pci;
    bool pci_present, pci_matched;
    struct xddx_screen screens[XDDX_SCREENS];
    ScrnInfoPtr table[XDDX_SCREENS];
    int current;  /* initialized screen or -1 */
    int creating; /* screen being configured by the probe */
    int owner;    /* allocation owner: screen index or -1 */
    struct xddx_block blocks;
    struct { void *base; unsigned pages; int owner; } real[XDDX_REAL_BLOCKS];
    int error;    /* first transport failure of the running operation */
    uint32_t stamp;
    uint16_t vbe_version, panel_width, panel_height, dpms_status;
    uint32_t vram_bytes;
    bool edid;
    uint8_t dac_bits;
    uint32_t calls[XDDX_ENTRIES], int10_calls, screen_count, preinits;
    uint8_t trace[XDDX_TRACE];
    unsigned trace_count;
    uint32_t damage_offset, damage_bytes;
    _Alignas(16) uint8_t emergency[2048];
    LOCO colors[256];
    int indices[256];
} xddx;
static const uint8_t xddx_dummy[1024] = {0xff, 0xff, 0, 0};

static void xddx_trace(unsigned entry)
{
    xddx.calls[entry]++;
    if (xddx.trace_count == XDDX_TRACE) {
        for (unsigned i = 1; i < XDDX_TRACE; i++) xddx.trace[i - 1] = xddx.trace[i];
        xddx.trace_count--;
    }
    xddx.trace[xddx.trace_count++] = (uint8_t)entry;
}

/* ---- memory ---- */
static void *xddx_alloc(size_t bytes, bool zero)
{
    struct xddx_block *b = 0;
    if (bytes <= (size_t)1 << 30) b = xddx.sv.alloc(xddx.sv.ctx, sizeof(*b) + bytes);
    if (!b) {
        /* Upstream "never fails" allocators are not checked. Fail the whole
         * operation and hand out scratch storage so that it unwinds. */
        if (!xddx.error) xddx.error = -XDDX_ENOMEM;
        if (bytes > sizeof(xddx.emergency)) return 0;
        if (zero) memset(xddx.emergency, 0, sizeof(xddx.emergency));
        return xddx.emergency;
    }
    b->owner = xddx.owner; b->bytes = bytes;
    b->next = xddx.blocks.next; b->prev = &xddx.blocks;
    if (b->next) b->next->prev = b;
    xddx.blocks.next = b;
    if (zero) memset(b + 1, 0, bytes);
    return b + 1;
}
static void xddx_free(void *p)
{
    if (!p || p == (void *)xddx.emergency) return;
    struct xddx_block *b = (struct xddx_block *)p - 1;
    b->prev->next = b->next;
    if (b->next) b->next->prev = b->prev;
    xddx.sv.free(xddx.sv.ctx, b, sizeof(*b) + b->bytes);
}
static void *xddx_realloc(void *p, size_t bytes)
{
    void *n = xddx_alloc(bytes, false);
    if (n && p && p != (void *)xddx.emergency && n != (void *)xddx.emergency) {
        size_t old = ((struct xddx_block *)p - 1)->bytes;
        memcpy(n, p, old < bytes ? old : bytes);
    }
    if (n) xddx_free(p);
    return n;
}
static void xddx_free_owner(int owner)
{
    for (struct xddx_block *b = xddx.blocks.next, *next; b; b = next) {
        next = b->next;
        if (b->owner == owner) xddx_free(b + 1);
    }
}
static char *xddx_strcpy(char *d, const char *s)
{
    char *r = d;
    while ((*d++ = *s++)) {}
    return r;
}
static char *xddx_strdup(const char *s)
{
    size_t n = 0;
    while (s && n < 255 && s[n]) n++; /* BIOS strings are untrusted */
    char *d = xddx_alloc(n + 1, false);
    if (!d) return 0;
    if (n) memcpy(d, s, n);
    d[n] = 0;
    return d;
}
static char *xddx_decimal(char *out, int value)
{
    char digits[12];
    unsigned n = 0, v = value < 0 ? 0u - (unsigned)value : (unsigned)value;
    if (value < 0) *out++ = '-';
    do { digits[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *out++ = digits[--n];
    return out;
}
/* The one upstream use is sprintf(name, "%dx%d", w, h) into ten bytes. */
static int xddx_sprintf(char *out, const char *format, ...)
{
    va_list ap;
    char *start = out;
    va_start(ap, format);
    for (; *format; format++) {
        if (format[0] == '%' && format[1] == 'd') { out = xddx_decimal(out, va_arg(ap, int)); format++; }
        else *out++ = *format;
    }
    va_end(ap);
    *out = 0;
    return (int)(out - start);
}
static bool xddx_same(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

/* ---- messages ---- */
static void xddx_message(const char *format, va_list ap)
{
    if (xddx.sv.log) xddx.sv.log(xddx.sv.ctx, format, ap);
}
static void xf86DrvMsg(int scrnIndex, MessageType type, const char *format, ...)
{
    va_list ap; va_start(ap, format); xddx_message(format, ap); va_end(ap);
}
static void xf86DrvMsgVerb(int scrnIndex, MessageType type, int verb, const char *format, ...)
{
    if (verb > XDDX_VERBOSITY) return;
    va_list ap; va_start(ap, format); xddx_message(format, ap); va_end(ap);
}
static void xf86ErrorF(const char *format, ...)
{
    va_list ap; va_start(ap, format); xddx_message(format, ap); va_end(ap);
}
static void xf86ErrorFVerb(int verb, const char *format, ...)
{
    if (verb > XDDX_VERBOSITY) return;
    va_list ap; va_start(ap, format); xddx_message(format, ap); va_end(ap);
}
static void ErrorF(const char *format, ...)
{
    va_list ap; va_start(ap, format); xddx_message(format, ap); va_end(ap);
}
static void xf86PrintChipsets(const char *name, const char *text, SymTabPtr chipsets) {}
static void xf86PrintDepthBpp(ScrnInfoPtr scrp) {}
static void xf86PrintEDID(xf86MonPtr monitor) {}
static void xf86PrintModes(ScrnInfoPtr scrp) {}
static void xf86ShowUnusedOptions(int scrnIndex, pointer options) {}
static const char *xf86ModeStatusToString(ModeStatus status) { return status == MODE_OK ? "ok" : "rejected"; }

/* ---- int10 (hw/xfree86/int10): transport only ---- */
static xf86Int10InfoPtr xf86ExtendedInitInt10(int entityIndex, int Flags)
{
    xf86Int10InfoPtr p = xddx_alloc(sizeof(*p), true);
    if (!p || xddx.error) return 0;
    p->entityIndex = entityIndex; p->scrnIndex = entityIndex; p->Flags = Flags;
    return p;
}
static void xf86FreeInt10(xf86Int10InfoPtr p) { xddx_free(p); }
static void *xf86Int10AllocPages(xf86Int10InfoPtr p, int num, int *off)
{
    uint32_t linear = 0;
    /* The platform lends four pages: the VBE buffer of the initialized
     * screen, the one of a PreInit in progress and at most two for a saved
     * state. A larger state is not saved; upstream then restores by mode. */
    if (xddx.error || num <= 0 || num > XDDX_STATE_PAGES) return 0;
    unsigned slot = 0;
    while (slot < XDDX_REAL_BLOCKS && xddx.real[slot].base) slot++;
    if (slot == XDDX_REAL_BLOCKS) return 0;
    void *base = xddx.sv.real_alloc(xddx.sv.ctx, (unsigned)num, &linear);
    if (!base) return 0;
    xddx.real[slot].base = base; xddx.real[slot].pages = (unsigned)num; xddx.real[slot].owner = xddx.owner;
    *off = (int)linear;
    return base;
}
static void xf86Int10FreePages(xf86Int10InfoPtr p, void *base, int num)
{
    for (unsigned i = 0; base && i < XDDX_REAL_BLOCKS; i++)
        if (xddx.real[i].base == base) {
            xddx.sv.real_free(xddx.sv.ctx, base, xddx.real[i].pages);
            xddx.real[i].base = 0;
        }
}
/* Upstream error paths of PreInit return without vbeFree: the server
 * reclaims what a destroyed screen still holds. */
static void xddx_real_free_owner(int owner)
{
    for (unsigned i = 0; i < XDDX_REAL_BLOCKS; i++)
        if (xddx.real[i].base && xddx.real[i].owner == owner) {
            xddx.sv.real_free(xddx.sv.ctx, xddx.real[i].base, xddx.real[i].pages);
            xddx.real[i].base = 0;
        }
}
static pointer xf86int10Addr(xf86Int10InfoPtr p, CARD32 addr)
{
    const void *view = xddx.sv.real_view(xddx.sv.ctx, addr);
    return (pointer)(uintptr_t)(view ? view : (const void *)xddx_dummy);
}
static void xf86ExecX86int10(xf86Int10InfoPtr p)
{
    if (xddx.error) { p->ax = 0xffff; return; }
    struct xddx_regs r = {(uint32_t)p->ax, (uint32_t)p->bx, (uint32_t)p->cx, (uint32_t)p->dx,
                              (uint32_t)p->si, (uint32_t)p->di, (uint16_t)p->es, (uint8_t)p->num};
    unsigned function = r.ax & 0xffff, subfunction = r.bx & 0xff;
    xddx.int10_calls++;
    int e = xddx.sv.int10(xddx.sv.ctx, &r);
    if (e < 0) { xddx.error = e; p->ax = 0xffff; return; }
    p->ax = (int)r.ax; p->bx = (int)r.bx; p->cx = (int)r.cx; p->dx = (int)r.dx;
    p->si = (int)r.si; p->di = (int)r.di; p->es = r.es;
    /* Observations for the status report; they change no request. */
    bool ok = (r.ax & 0xffff) == 0x004f;
    /* VESAWindowWindowed ignores VESABankSwitch's return value. A refused
     * bank must latch an error before any bus copy can hit the old bank. */
    if (function == 0x4f05 && !ok) xddx.error = -XDDX_EIO;
    if (function == 0x4f02 && ok) xddx.dac_bits = 6; /* VBE 3.0 4.11: a mode set selects 6 bits */
    if (function == 0x4f08 && ok && subfunction <= 1) xddx.dac_bits = (uint8_t)(r.bx >> 8);
    if (function == 0x4f10) xddx.dpms_status = (uint16_t)r.ax;
}

/* ---- port and bus access (compiler.h) ---- */
static unsigned char xddx_inb(unsigned long port)
{
    uint8_t value = 0xff;
    if (xddx.error) return value;
    int e = xddx.sv.port_read(xddx.sv.ctx, (uint16_t)port, &value);
    if (e < 0) { xddx.error = e; return 0xff; }
    return value;
}
static void xddx_outb(unsigned long port, unsigned char value)
{
    if (xddx.error) return;
    int e = xddx.sv.port_write(xddx.sv.ctx, (uint16_t)port, value);
    if (e < 0) xddx.error = e;
}
static void slowbcopy_frombus(unsigned char *src, unsigned char *dst, int count)
{
    volatile unsigned char *bus = src;
    if (xddx.error || !src) return;
    while (count-- > 0) *dst++ = *bus++;
}
static void slowbcopy_tobus(const unsigned char *src, unsigned char *dst, int count)
{
    volatile unsigned char *bus = dst;
    if (xddx.error || !dst) return;
    while (count-- > 0) *bus++ = *src++;
}
static int pci_device_map_range(struct pci_device *dev, unsigned long base, unsigned long size,
                                unsigned flags, void **addr)
{
    *addr = 0;
    if (!xddx.error) {
        int e = xddx.sv.map(xddx.sv.ctx, XDDX_MAP_FRAMEBUFFER, base, (uint32_t)size, addr);
        if (e && !xddx.error) xddx.error = e;
    }
    return *addr ? 0 : XDDX_ENOMEM;
}
static int pci_device_unmap_range(struct pci_device *dev, void *memory, unsigned long size)
{
    if (memory) xddx.sv.unmap(xddx.sv.ctx, XDDX_MAP_FRAMEBUFFER, memory, (uint32_t)size);
    return 0;
}
static pointer xf86MapDomainMemory(int scrnIndex, int flags, struct pci_device *dev, unsigned long base,
                                   unsigned long size)
{
    void *mapped = 0;
    if (!xddx.error) {
        int e = xddx.sv.map(xddx.sv.ctx, base == 0xa0000 ? XDDX_MAP_VGA : XDDX_MAP_FRAMEBUFFER,
                          base, (uint32_t)size, &mapped);
        if (e && !xddx.error) xddx.error = e;
    }
    return mapped;
}
static void xf86UnMapVidMem(int scrnIndex, pointer base, unsigned long size)
{
    if (base) xddx.sv.unmap(xddx.sv.ctx, XDDX_MAP_VGA, base, (uint32_t)size);
}

/* ---- configuration (hw/xfree86/common: xf86Config, xf86Helper, xf86Option) ---- */
static ScrnInfoPtr xf86ConfigPciEntity(ScrnInfoPtr scrp, int flags, int entity, void *a, void *b,
                                       void *c, void *d, void *e, void *f)
{
    return xddx.creating >= 0 ? &xddx.screens[xddx.creating].scrn : 0;
}
static int xf86MatchDevice(const char *name, GDevPtr **sections) { *sections = 0; return 0; }
static EntityInfoPtr xf86GetEntityInfo(int entity) { return &xddx.screens[entity].entity; }
static ScrnInfoPtr xf86FindScreenForEntity(int entity) { return &xddx.screens[entity].scrn; }
static pointer xf86LoadSubModule(ScrnInfoPtr scrp, const char *name) { return (pointer)(uintptr_t)1; }
static void xf86UnloadSubModule(pointer module) {}
/* The Screen section fixes depth and frame-buffer bpp (xf86SetDepthBpp gives
 * the configuration precedence over the driver's default). */
static Bool xf86SetDepthBpp(ScrnInfoPtr scrp, int depth, int unused, int fbbpp, int depth24flags)
{
    struct xddx_screen *s = &xddx.screens[scrp->scrnIndex];
    if (s->bpp == 24 && !(depth24flags & Support24bppFb)) return FALSE;
    if (s->bpp == 32 && !(depth24flags & Support32bppFb)) return FALSE;
    scrp->depth = s->bpp == 32 ? 24 : s->bpp;
    scrp->bitsPerPixel = s->bpp == 15 ? 16 : s->bpp;
    return TRUE;
}
static Bool xf86SetWeight(ScrnInfoPtr scrp, rgb weight, rgb mask)
{
    unsigned r = scrp->depth == 24 ? 8 : 5, g = scrp->depth == 16 ? 6 : r, b = r;
    scrp->weight = (rgb){r, g, b};
    scrp->offset = (rgb){g + b, b, 0};
    scrp->mask = (rgb){((1u << r) - 1) << (g + b), ((1u << g) - 1) << b, (1u << b) - 1};
    return TRUE;
}
static Bool xf86SetDefaultVisual(ScrnInfoPtr scrp, int visual)
{
    scrp->defaultVisual = scrp->depth > 8 ? TrueColor : PseudoColor;
    return TRUE;
}
static Bool xf86SetGamma(ScrnInfoPtr scrp, Gamma gamma) { return TRUE; }
static void xf86SetDpi(ScrnInfoPtr scrp, int x, int y) { scrp->xDpi = scrp->yDpi = 96; }
static void xf86CollectOptions(ScrnInfoPtr scrp, pointer extra) {}
/* Option values of this screen's Device section:
 *   ShadowFB        = windowed frame buffers only (the compositor is the
 *                     shadow of a linear one);
 *   DefaultRefresh, NoDDC = unless an explicit refresh was requested;
 *   ModeSetClearScreen, NoVBE = unset (upstream defaults). */
static void xf86ProcessOptions(int scrnIndex, pointer options, OptionInfoPtr table)
{
    const struct xddx_screen *s = &xddx.screens[scrnIndex];
    for (; table->name; table++) {
        bool known = true, value = false;
        if (xddx_same(table->name, "ShadowFB")) value = !s->linear;
        else if (xddx_same(table->name, "DefaultRefresh") || xddx_same(table->name, "NoDDC")) value = !s->timed;
        else known = false;
        table->found = known;
        table->value.bool_ = value;
    }
}
static Bool xf86GetOptValBool(const OptionInfoRec *table, int token, Bool *value)
{
    for (; table->name; table++)
        if (table->token == token) {
            if (table->found) *value = table->value.bool_;
            return table->found;
        }
    return FALSE;
}
static Bool xf86ReturnOptValBool(const OptionInfoRec *table, int token, Bool def)
{
    (void)xf86GetOptValBool(table, token, &def);
    return def;
}

/* ---- monitor (hw/xfree86/ddc, common/xf86Mode.c) ---- */
static xf86MonPtr xf86InterpretEDID(int scrnIndex, unsigned char *block)
{
    static const uint8_t header[8] = {0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0};
    xf86MonPtr monitor = 0;
    unsigned sum = 0;
    bool valid = block != 0;
    for (unsigned i = 0; valid && i < 128; i++) {
        sum += block[i];
        if (i < 8 && block[i] != header[i]) valid = false;
    }
    if (valid && !(sum & 0xff) && (monitor = xddx_alloc(sizeof(*monitor), false)) && !xddx.error) {
        memcpy(monitor->raw, block, 128);
        xddx.edid = true;
    } else monitor = 0;
    xfree(block);
    return monitor;
}
static Bool xf86SetDDCproperties(ScrnInfoPtr scrp, xf86MonPtr monitor) { return TRUE; }
/* The monitor section is the CiukiOS display catalogue: it decides by size
 * (EDID timings, panel bounds), and the display service has already checked
 * an explicit timing against the EDID range limits. */
static ModeStatus xf86CheckModeForMonitor(DisplayModePtr mode, MonPtr monitor)
{
    if (mode->HDisplay <= 0 || mode->VDisplay <= 0) return MODE_BAD;
    return xddx.sv.mode_allowed(xddx.sv.ctx, (unsigned)mode->HDisplay, (unsigned)mode->VDisplay) ? MODE_OK : MODE_HSYNC;
}
/* The catalogue answers xf86CheckModeForMonitor by size, so the ranges only
 * steer upstream's control flow: a non-empty range and a single probe
 * refresh for the GTF sweep of VESAValidMode. */
static void xddx_default_ranges(MonPtr monitor)
{
    if (monitor->nHsync <= 0) { monitor->nHsync = 1; monitor->hsync[0] = (range){150000, XDDX_HSYNC_31_5}; }
    if (monitor->nVrefresh <= 0) { monitor->nVrefresh = 1; monitor->vrefresh[0] = (range){60, 60}; }
}
/* VBEInterpretPanelID derives the ranges from the panel's 60 Hz CVT timing
 * (floating point). Here the panel size goes to the display catalogue, which
 * bounds the modes by it, and the ranges stay the defaults. */
static void xddx_panel_ranges(ScrnInfoPtr scrp, int width, int height)
{
    if (width > 0 && height > 0 && width < 10000 && height < 10000) {
        xddx.panel_width = (uint16_t)width; xddx.panel_height = (uint16_t)height;
        if (xddx.sv.panel) xddx.sv.panel(xddx.sv.ctx, (unsigned)width, (unsigned)height);
    }
    xddx_default_ranges(scrp->monitor);
}
/* Only xf86CheckModeForMonitor above consumes the result, and it decides by
 * size: no timing is computed here (upstream computes a GTF timing in
 * floating point, hw/xfree86/modes/xf86gtf.c). */
static DisplayModePtr xf86GTFMode(int h_pixels, int v_lines, int freq, int interlaced, int margins)
{
    DisplayModePtr mode = xddx_alloc(sizeof(*mode), true);
    if (mode) { mode->HDisplay = h_pixels; mode->VDisplay = v_lines; mode->VRefresh = freq; }
    return mode;
}
/* Reduced xf86ValidateModes (common/xf86Mode.c): the pool holds BIOS modes
 * without timings, so the clock, pitch and interlace stages do not apply.
 * Kept: name selection, the fixed virtual size, the aperture memory check
 * and the driver's ValidMode with the proposed geometry. The mode list is
 * the circular list upstream builds. */
static int xf86ValidateModes(ScrnInfoPtr scrp, DisplayModePtr avail, char **names, ClockRangePtr clocks,
    int *pitches, int minPitch, int maxPitch, int pitchInc, int minHeight, int maxHeight,
    int virtualX, int virtualY, int apertureSize, LookupModeFlags strategy)
{
    DisplayModePtr first = 0, last = 0;
    int count = 0, widest = 0, tallest = 0, bytes = (scrp->bitsPerPixel + 7) / 8;
    xddx_default_ranges(scrp->monitor); /* xf86ValidateModes: default sync ranges */
    for (DisplayModePtr p = scrp->modes, next; p; p = next) {
        next = p->next == scrp->modes ? 0 : p->next;
        xfree(p);
    }
    scrp->modes = 0;
    for (DisplayModePtr p = avail ? avail : scrp->modePool; p; p = p->next) {
        ModeStatus status = MODE_OK;
        if (names && *names) {
            bool wanted = false;
            for (char **n = names; *n; n++) if (p->name && xddx_same(p->name, *n)) wanted = true;
            if (!wanted) continue;
        }
        if (virtualX > 0 && p->HDisplay > virtualX) status = MODE_VIRTUAL_X;
        else if (virtualY > 0 && p->VDisplay > virtualY) status = MODE_VIRTUAL_Y;
        else if (p->VDisplay < minHeight || p->VDisplay > maxHeight) status = MODE_VIRTUAL_Y;
        else if (apertureSize > 0 && (long long)p->HDisplay * p->VDisplay * bytes > apertureSize) status = MODE_MEM;
        if (status == MODE_OK && scrp->ValidMode) {
            scrp->virtualX = p->HDisplay; scrp->virtualY = p->VDisplay; scrp->displayWidth = p->HDisplay;
            status = scrp->ValidMode(scrp->scrnIndex, p, FALSE, MODECHECK_FINAL);
        }
        p->status = status;
        DisplayModePtr copy = xddx_alloc(sizeof(*copy), false);
        if (!copy || xddx.error) break;
        *copy = *p;
        copy->prev = last; copy->next = 0;
        if (last) last->next = copy; else first = copy;
        last = copy;
        if (status == MODE_OK) {
            count++;
            if (p->HDisplay > widest) widest = p->HDisplay;
            if (p->VDisplay > tallest) tallest = p->VDisplay;
        }
    }
    if (first) { first->prev = last; last->next = first; }
    scrp->modes = first;
    scrp->virtualX = virtualX > 0 ? virtualX : widest;
    scrp->virtualY = virtualY > 0 ? virtualY : tallest;
    scrp->displayWidth = scrp->virtualX;
    return xddx.error ? -1 : count;
}
static void xf86PruneDriverModes(ScrnInfoPtr scrp)
{
    DisplayModePtr first = scrp->modes, p = first, keep = 0, tail = 0;
    if (!first) return;
    do {
        DisplayModePtr next = p->next;
        if (p->status == MODE_OK) {
            p->prev = tail;
            if (tail) tail->next = p; else keep = p;
            tail = p;
        } else xfree(p);
        p = next;
    } while (p != first);
    if (keep) { keep->prev = tail; tail->next = keep; }
    scrp->modes = keep;
}

/* ---- screen registrations (dix/mi/fb/shadow/DGA): recorded, not drawn ---- */
static void miClearVisualTypes(void) {}
static Bool miSetVisualTypes(int depth, int visuals, int bitsPerRGB, int preferred) { return TRUE; }
static int miGetDefaultVisualMask(int depth) { return 1 << PseudoColor; }
static Bool miSetPixmapDepths(void) { return TRUE; }
static Bool fbScreenInit(ScreenPtr screen, pointer bits, int xsize, int ysize, int dpix, int dpiy,
                         int width, int bpp)
{
    struct xddx_screen *s = &xddx.screens[screen->myNum];
    s->fb_bits = bits;
    s->fb_pitch = (uint32_t)width * (uint32_t)((bpp + 7) / 8);
    s->fb_bytes = s->fb_pitch * (uint32_t)ysize;
    s->visual.class = bpp > 8 ? TrueColor : PseudoColor;
    screen->visuals = &s->visual;
    screen->numVisuals = 1;
    return bits != 0;
}
static Bool fbPictureInit(ScreenPtr screen, void *formats, int count) { return TRUE; }
static void xf86SetBlackWhitePixels(ScreenPtr screen) {}
static void miInitializeBackingStore(ScreenPtr screen) {}
static void xf86SetBackingStore(ScreenPtr screen) {}
static pointer xf86GetPointerScreenFuncs(void) { return 0; }
static Bool miDCInitialize(ScreenPtr screen, pointer funcs) { return TRUE; }
static Bool miCreateDefColormap(ScreenPtr screen) { return TRUE; }
static Bool xf86HandleColormaps(ScreenPtr screen, int maxColors, int sigRGBbits, xf86LoadPaletteProc *load,
                                void *setOverscan, unsigned int flags)
{
    struct xddx_screen *s = &xddx.screens[screen->myNum];
    s->load_palette = load;
    s->palette_bits = sigRGBbits;
    return maxColors == 256 && load != 0;
}
static Bool xf86DPMSInit(ScreenPtr screen, void (*set)(ScrnInfoPtr, int, int), int flags)
{
    xddx.screens[screen->myNum].dpms = set;
    return TRUE;
}
static Bool xf86IsUnblank(int mode) { return mode == SCREEN_SAVER_OFF || mode == SCREEN_SAVER_FORCER; }
static void SetTimeSinceLastInputEvent(void) {}
static Bool DGAInit(ScreenPtr screen, DGAFunctionPtr funcs, DGAModePtr modes, int num)
{
    struct xddx_screen *s = &xddx.screens[screen->myNum];
    s->dga = funcs;
    s->dga_modes = num;
    return TRUE;
}
static Bool shadowSetup(ScreenPtr screen) { return TRUE; }
static Bool shadowAdd(ScreenPtr screen, void *pixmap, ShadowUpdateProc update, ShadowWindowProc window,
                      int randr, void *closure)
{
    struct xddx_screen *s = &xddx.screens[screen->myNum];
    s->shadow_update = update;
    s->shadow_window = window;
    return TRUE;
}
static void shadowRemove(ScreenPtr screen, void *pixmap)
{
    struct xddx_screen *s = &xddx.screens[screen->myNum];
    s->shadow_update = 0;
    s->shadow_window = 0;
}
/* miext/shadow/shpacked.c shadowUpdatePacked for the one damaged byte span
 * the display service presents: row by row, each piece through the
 * driver's window procedure (which switches banks). */
static void shadowUpdatePacked(ScreenPtr screen, shadowBufPtr buffer)
{
    struct xddx_screen *s = &xddx.screens[screen->myNum];
    uint32_t at = xddx.damage_offset, left = xddx.damage_bytes;
    while (left && !xddx.error) {
        CARD32 row = at / s->fb_pitch, column = at % s->fb_pitch, size = 0;
        uint8_t *window = s->shadow_window(screen, row, column, SHADOW_WINDOW_WRITE, &size, 0);
        uint32_t n = s->fb_pitch - column;
        if (n > left) n = left;
        if (n > size) n = size;
        if (!window || !n) { if (!xddx.error) xddx.error = -XDDX_EIO; break; }
        slowbcopy_tobus(s->fb_bits + at, window, (int)n);
        at += n; left -= n;
    }
}
static Bool xddx_base_close(int index, ScreenPtr screen) { return TRUE; }
static Bool xddx_base_resources(ScreenPtr screen) { return TRUE; }
static void *xddx_base_pixmap(ScreenPtr screen) { return screen; }
static void xddx_base_access(int index, Bool enable) {}
