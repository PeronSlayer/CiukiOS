/* SPDX-License-Identifier: MIT
 * CiukiOS glue for the whole Utah-GLX NV03 driver; see riva_glue.h.
 *
 * Replaces, in the build copy only:
 *  - hwglx/common/glx_symbols.c (dlopen/dlsym loader of the X server's
 *    symbols) : glxsym, __glx_is_server, __glx_first_visual and
 *    glxHookSVGAServerSymbols;
 *  - hwglx/nv/riva_symbols.c (dlsym of riva, rivaBufferOffset, ...)
 *    : nvHookServerSymbols;
 *  - the XFree86 4.1.0 riva_hw.c hardware layer (nv3SetSurfaces2D/3D, nv3Busy)
 *    : the same FIFO sequences, written to the capture instead of MMIO.
 * Hardware stores recorded here are checked by the kernel verifier
 * (src/kernel/drivers/video/riva128/nv3_3d_verify.c) before they reach the
 * chip. This file never touches a device. */
#include <string.h>
#include "glx_symbols.h"
#include "riva_hw.h"
#include "riva_glue.h"

int __glx_is_server = 1;
int __glx_first_visual = 0;
GlxDriverSyms glxsym;

/* ---- capture ------------------------------------------------------------ */
static struct ciuki_riva_pair capture[CIUKI_RIVA_CAPTURE_PAIRS];
static unsigned int captured;
static int capture_error;
static unsigned int pending_vertices; /* loaded without a draw trigger yet */
static struct ciuki_riva_transport transport;
static int windowed;                  /* fx-gpuhist round 20: the kernel forgets the 3D state after every request */

/* fx-gpuhist round 17: the module's cost record (riva_module.c cm_get_cost). */
static struct ciuki_riva_glue_stats totals;
void ciuki_riva_glue_stats(struct ciuki_riva_glue_stats *out) { *out = totals; }

unsigned int ciuki_riva_capture_count(void) { return captured; }
int ciuki_riva_capture_error(void) { return capture_error; }
void ciuki_riva_reset(void) { captured = 0; capture_error = 0; pending_vertices = 0; }

int ciuki_riva_flush(void)
{
    int e = 0;
    if (capture_error) { e = capture_error; ciuki_riva_reset(); return e; }
    if (!captured) return 0;
    if (!transport.submit) e = -22;
    else e = transport.submit(transport.ctx, capture, captured);
    captured = 0;
    pending_vertices = 0;
    if (e) capture_error = e;
    return e;
}

/* Operation boundaries: where a self-contained verifier stream may end. */
static int boundary(unsigned int offset)
{
    return offset == CIUKI_RIVA_BASE_CLIP + 0x300u ||
           offset == CIUKI_RIVA_BASE_3D + 0x304u ||
           offset == CIUKI_RIVA_BASE_3D + 0x1000u ||
           offset == CIUKI_RIVA_BASE_3D + CIUKI_RIVA_SET_OBJECT ||
           offset == CIUKI_RIVA_BASE_ROP + 0x300u ||
           offset == CIUKI_RIVA_BASE_BLT + 0x300u;
}

/* fx-gpuhist round 20 (windowed sessions). The kernel hands the 2D objects back to the desktop after every request of a
 * windowed client and its verifier forgets the surfaces, the triangle object's state and the clip (src/kernel/drivers/
 * video/riva128/nv3_3d_owner.c nv3_3d_owner_handback2d): a stream has to establish them itself. The driver's own caches
 * (rivaContext.bufRender, rivaReload3D) would only re-emit them at its next primitive, and this glue may end a stream in
 * the middle of a primitive list (a capture that is nearly full), so the glue keeps the last surfaces, state block and
 * clip it saw and puts them at the head of every stream after the first. What a stream ends with is what the next one
 * starts from, exactly as in a lease session whose verifier remembers. Nothing else of the hardware is cached by the
 * driver across a request (vertex slots are reloaded per triangle; the quad's second triangle, which reuses two slots,
 * is never split from the first: ciuki_riva_put). */
#define STATE_FIRST CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaTexturedTriangle03, TextureOffset)
#define STATE_WORDS 6u
#define CLIP_TL CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_CLIP, RivaClip, TopLeft)
#define CLIP_WH CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_CLIP, RivaClip, WidthHeight)
#define FOG_AND_INDEX (CIUKI_RIVA_BASE_3D + 0x1000u)
static struct {
    int have_surf, have_state, have_clip;
    unsigned surf[2];
    unsigned state[STATE_WORDS], state_run;
    unsigned clip[2], clip_run;
} shadow;

static void shadow_track(unsigned int offset, unsigned int value)
{
    if (offset == STATE_FIRST) { shadow.state[0] = value; shadow.state_run = 1; }
    else if (shadow.state_run && shadow.state_run < STATE_WORDS && offset == STATE_FIRST + 4u * shadow.state_run) {
        shadow.state[shadow.state_run++] = value;
        if (shadow.state_run == STATE_WORDS) { shadow.have_state = 1; shadow.state_run = 0; }
    } else shadow.state_run = 0;
    if (offset == CLIP_TL) { shadow.clip[0] = value; shadow.clip_run = 1; }
    else if (shadow.clip_run == 1 && offset == CLIP_WH) { shadow.clip[1] = value; shadow.have_clip = 1; shadow.clip_run = 0; }
    else shadow.clip_run = 0;
}
static void raw_put(unsigned int offset, unsigned int value)
{
    capture[captured].offset = offset;
    capture[captured].value = value;
    ++captured;
    ++totals.replayed_pairs;
}
/* The head of a stream in a windowed session: set_surfaces' five pairs, the six state words, the clip. */
static void replay_head(void)
{
    const unsigned int offset = CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaSurface, Offset);
    unsigned int i;
    raw_put(CIUKI_RIVA_BASE_3D + CIUKI_RIVA_SET_OBJECT, 0x80000005u);
    raw_put(offset, shadow.surf[0]);
    raw_put(CIUKI_RIVA_BASE_3D + CIUKI_RIVA_SET_OBJECT, 0x80000006u);
    raw_put(offset, shadow.surf[1]);
    raw_put(CIUKI_RIVA_BASE_3D + CIUKI_RIVA_SET_OBJECT, 0x80000013u);
    for (i = 0; i < STATE_WORDS; ++i) raw_put(STATE_FIRST + 4u * i, shadow.state[i]);
    /* a clip the driver never set is the widest one, which is also what the hand-back leaves */
    if (shadow.have_clip) {
        raw_put(CLIP_TL, shadow.clip[0]);
        raw_put(CLIP_WH, shadow.clip[1]);
    }
}

void ciuki_riva_put(unsigned int offset, unsigned int value)
{
    /* the quad's second triangle (slot 3 with triangle 3,2,0) reuses the slots 0 and 2 the first one loaded */
    int continuation = offset == FOG_AND_INDEX && (value & 0xfffu) == 0x203u;
    if (captured + 64u >= CIUKI_RIVA_CAPTURE_PAIRS && boundary(offset) && !pending_vertices && !continuation)
        ciuki_riva_flush();
    if (captured >= CIUKI_RIVA_CAPTURE_PAIRS) { capture_error = -28; return; }
    if (windowed && !captured && shadow.have_surf && shadow.have_state) replay_head();
    shadow_track(offset, value);
    capture[captured].offset = offset;
    capture[captured].value = value;
    ++captured;
    ++totals.pairs;
    if (offset == CIUKI_RIVA_BASE_3D + 0x1000u && (value & 0xff0u)) ++totals.draws;
    /* FogAndIndex of the textured triangle: bits 4..11 select the triangle to
     * draw (riva_prim.c); nonzero means this vertex completes a triangle. */
    if (offset == CIUKI_RIVA_BASE_3D + 0x1000u)
        pending_vertices = (value & 0xff0u) ? 0u : 1u;
}

void ciuki_riva_putf(unsigned int offset, float value)
{
    union { float f; unsigned int u; } bits;
    bits.f = value;
    ciuki_riva_put(offset, bits.u);
}

/* ---- the virtualized chip (riva_hw.h RIVA_HW_INST) -------------------- */
static RIVA_HW_INST hw;
static RIVA_HW_STATE hwstate;
static RivaTexturedTriangle03 shadow_tri03;
static RivaClip shadow_clip;
static RivaScreenBlt shadow_blt;
static RivaRop shadow_rop;
static volatile unsigned shadow_pgraph[0x400];
static struct ciuki_riva_config cfg;
static unsigned int buffer_offset[5];
static int rendered2d;
static void *(*save_func)(void *);
static void (*restore_func)(void *);
static xf86AccelInfoRecType accel;
static ScrnInfoRec info_rec;
static char chipset_name[] = "RIVA128";
static int bytes_pp, bits_pp, linear_size, vt_sema = 1;
static pointer linear_base;
static unsigned char scratch_row[8192];

static int hw_busy(RIVA_HW_INST *chip)
{
    (void)chip;
    if (ciuki_riva_flush()) return 1;
    return transport.idle ? transport.idle(transport.ctx) != 0 : 0;
}

/* riva_hw.c (XFree86 4.1.0) nv3SetSurfaces2D / nv3SetSurfaces3D: SetObject of
 * the two context surfaces, their Offset method, then the triangle object. */
static void set_surfaces(unsigned int h0, unsigned int s0, unsigned int h1, unsigned int s1)
{
    const unsigned int offset = CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_3D, RivaSurface, Offset);
    ciuki_riva_put(CIUKI_RIVA_BASE_3D + CIUKI_RIVA_SET_OBJECT, h0);
    ciuki_riva_put(offset, s0);
    ciuki_riva_put(CIUKI_RIVA_BASE_3D + CIUKI_RIVA_SET_OBJECT, h1);
    ciuki_riva_put(offset, s1);
    ciuki_riva_put(CIUKI_RIVA_BASE_3D + CIUKI_RIVA_SET_OBJECT, 0x80000013u);
}
static void set_surfaces_2d(RIVA_HW_INST *chip, unsigned int s0, unsigned int s1)
{
    (void)chip;
    set_surfaces(0x80000003u, s0, 0x80000004u, s1);
}
static void set_surfaces_3d(RIVA_HW_INST *chip, unsigned int s0, unsigned int s1)
{
    (void)chip;
    set_surfaces(0x80000005u, s0, 0x80000006u, s1);
    shadow.surf[0] = s0;
    shadow.surf[1] = s1;
    shadow.have_surf = 1;
}

/* riva_xaa.c (xf86-video-nv): RivaSetRopSolid(GXcopy) and
 * RivaSubsequentScreenToScreenCopy, the calls riva_ctx.c makes for a swap. */
static void accel_setup_copy(int xdir, int ydir, int rop, unsigned int planemask, int trans)
{
    (void)xdir; (void)ydir; (void)planemask; (void)trans;
    if (rop != 3 /* GXcopy */) { capture_error = -22; return; }
    ciuki_riva_put(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_ROP, RivaRop, Rop3), 0xccu);
}
static void accel_copy(int x1, int y1, int x2, int y2, int w, int h)
{
    ciuki_riva_put(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_BLT, RivaScreenBlt, TopLeftSrc),
                   ((unsigned int)y1 << 16) | (unsigned int)(x1 & 0xffff));
    ciuki_riva_put(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_BLT, RivaScreenBlt, TopLeftDst),
                   ((unsigned int)y2 << 16) | (unsigned int)(x2 & 0xffff));
    ciuki_riva_put(CIUKI_RIVA_OFF(CIUKI_RIVA_BASE_BLT, RivaScreenBlt, WidthHeight),
                   ((unsigned int)h << 16) | (unsigned int)(w & 0xffff));
}

/* Checked CPU pixel for the original GetPixel/PutPixel/GetDepth/PutDepth.
 * The view is the client's shadow of the leased video memory (riva_client.c keeps it
 * coherent); a pixel outside it, outside the plane's rows, in a buffer the CPU routines
 * do not serve (texture, cache) or whose plane the client could not refresh reads zeros
 * and writes to scratch. A queued stream is submitted first: the plane refresh must
 * see everything the driver already recorded. */
void *ciuki_riva_pixel(unsigned int which, unsigned int pitch, int x, int y, unsigned int bytes)
{
    unsigned long long end;
    ++totals.cpu_pixels;
    if (x >= 0 && y >= 0 && which <= 2 && pitch && linear_base && (unsigned int)y < cfg.height) {
        end = (unsigned long long)buffer_offset[which] + (unsigned long long)pitch * (unsigned)y +
              ((unsigned long long)x + 1u) * bytes;
        if (end <= (unsigned long long)linear_size &&
            (unsigned long long)pitch * (unsigned)y + ((unsigned long long)x + 1u) * bytes <=
                (unsigned long long)cfg.pitch_colour * cfg.height) {
            int e = 0;
            if (captured) e = ciuki_riva_flush();
            if (!e && transport.cpu_plane) e = transport.cpu_plane(transport.ctx, which, (unsigned)y);
            if (!e)
                return (char *)linear_base + buffer_offset[which] +
                       (unsigned long long)pitch * (unsigned)y + (unsigned long long)x * bytes;
        }
    }
    memset(scratch_row, 0, sizeof(scratch_row));
    return scratch_row;
}

/* RIVA_TEX_BLOCK_ADDRESS (riva_glx.h, a counted build-copy edit): the texture heap base. */
void *ciuki_riva_texture_base(void)
{
    if (transport.texture_touch) transport.texture_touch(transport.ctx);
    return linear_base;
}

static int configure(const struct ciuki_riva_config *c)
{
    unsigned int i;
    if (!c || c->bpp != 15 || !c->width || !c->height ||
        c->width > 1600 || c->height > 1200 || !c->linear_base || !c->linear_size ||
        c->ram_kbytes * 1024u < c->linear_size || !c->pitch_colour || !c->pitch_depth)
        return 0;
    for (i = 0; i < 5; ++i)
        if (c->buffer_offset[i] >= c->linear_size) return 0;
    cfg = *c;
    windowed = c->windowed != 0;
    memset(&shadow, 0, sizeof(shadow));
    memcpy(buffer_offset, c->buffer_offset, sizeof(buffer_offset));
    transport = c->transport;
    bits_pp = (int)c->bpp;
    bytes_pp = 2;
    linear_size = (int)c->linear_size;
    linear_base = c->linear_base;
    ciuki_riva_reset();
    return 1;
}

static void populate_hardware(void)
{
    memset(&hw, 0, sizeof(hw));
    memset(&hwstate, 0, sizeof(hwstate));
    memset((void *)&shadow_tri03, 0, sizeof(shadow_tri03));
    memset((void *)&shadow_clip, 0, sizeof(shadow_clip));
    memset((void *)&shadow_blt, 0, sizeof(shadow_blt));
    memset((void *)&shadow_rop, 0, sizeof(shadow_rop));
    /* RIVA_FIFO_FREE polls FifoFree >> 2: the capture has its own bound. */
    shadow_tri03.FifoFree = shadow_clip.FifoFree = shadow_blt.FifoFree =
        shadow_rop.FifoFree = 0x7ffc;
    hwstate.bpp = cfg.bpp;
    hwstate.width = cfg.width;
    hwstate.height = cfg.height;
    hwstate.pitch0 = cfg.pitch_colour;
    hwstate.pitch1 = cfg.pitch_colour;
    hwstate.pitch2 = cfg.pitch_depth;
    hwstate.pitch3 = cfg.pitch_depth;
    hw.Architecture = NV_ARCH_03;
    hw.Version = RIVA_SW_VERSION;
    hw.RamAmountKBytes = cfg.ram_kbytes;
    hw.CurrentState = &hwstate;
    hw.PGRAPH = shadow_pgraph; /* touched only by the NV04 bug fix, never on NV03 */
    hw.Tri03 = &shadow_tri03;
    hw.Tri05 = 0;
    hw.Clip = &shadow_clip;
    hw.Blt = &shadow_blt;
    hw.Rop = &shadow_rop;
    hw.Busy = hw_busy;
    hw.SetSurfaces2D = set_surfaces_2d;
    hw.SetSurfaces3D = set_surfaces_3d;
}

static int attach(const struct ciuki_riva_attachment *a)
{
    const GlxDriverSyms *server;
    if (!a || !a->server || !configure(a->config)) return 0;
    server = (const GlxDriverSyms *)a->server;
    populate_hardware();
    memset(&accel, 0, sizeof(accel));
    accel.SetupForScreenToScreenCopy = accel_setup_copy;
    accel.SubsequentScreenToScreenCopy = accel_copy;
    memset(&info_rec, 0, sizeof(info_rec));
    info_rec.chipset = chipset_name;
    /* X-server services come from the embedding server; hardware symbols
     * are the glue's own objects, never dlsym results. */
    glxsym = *server;
    glxsym.riva = &hw;
    glxsym.rivaBufferOffset = &buffer_offset;
    glxsym.rivaRendered2D = &rendered2d;
    glxsym.vgaSaveFunc = &save_func;
    glxsym.vgaRestoreFunc = &restore_func;
    glxsym.xf86AccelInfoRec = &accel;
    glxsym.vga256InfoRec = &info_rec;
    glxsym.vgaBytesPerPixel = &bytes_pp;
    glxsym.vgaBitsPerPixel = &bits_pp;
    glxsym.vgaLinearSize = &linear_size;
    glxsym.vgaLinearBase = &linear_base;
    glxsym.xf86VTSema = &vt_sema;
    return 1;
}

/* Upstream passes the dlopen(0) handle of the running X server to both hooks
 * and resolves the server's symbols with dlsym. The port has no dynamic
 * loader: the embedding server registers its attachment first, and the same
 * two hooks (so GlxExtensionInit's own chipset selection runs unchanged)
 * install it. dlopen/dlclose/dlerror are the matching handle stubs. */
static const struct ciuki_riva_attachment *registered;
static int dl_token;
/* The server's common services are what upstream's glxHookXFree86Symbols loads
 * (init_glx) before GlxExtensionInit runs; registering plays that role. */
int ciuki_riva_register(const struct ciuki_riva_attachment *a)
{
    registered = a;
    if (!a || !a->server) return 0;
    glxsym = *(const GlxDriverSyms *)a->server;
    return 1;
}
void *dlopen(const char *name, int mode) { (void)name; (void)mode; return &dl_token; }
int dlclose(void *handle) { (void)handle; return 0; }
char *dlerror(void) { return "CiukiOS: no dynamic loader"; }
int glxHookSVGAServerSymbols(void *handle) { (void)handle; return attach(registered); }
int nvHookServerSymbols(void *handle) { (void)handle; return glxsym.riva == &hw; }
