/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12 round 4: the Display page's settings reach an OpenGL program
 * on the 3D add-in board. The real module stack runs on the host model, as
 * in voodoo_mesa_test.c: Mesa 6.2.1 with fxMesa and the CiukiOS frontend
 * (sdk/voodoo/mesa), the Glide3x client build of the chip with its glue,
 * the kernel owner (src/kernel/drivers/video/voodoo, reached with a copied
 * record) and the chip model (tests/host/voodoo_model.h). opengl32's HKLM
 * reader is the cm_display.registry member (sdk/mesa/ciuki_mesa.h), here a
 * table answering as RegQueryValueEx does for the values
 * apps/control/voodoo_settings.inc writes. One process per scenario (Glide
 * reads its environment once per process), chosen by argv[1]:
 *   page        Voodoo2: the Glide key holds the page's values: refresh
 *               SSTV2_REFRESH_640x480 "75", gamma SSTV2_RGAMMA/GGAMMA/BGAMMA
 *               "1.00"/"2.00"/"1.30", VSync off FX_GLIDE_SWAPINTERVAL
 *               (REG_DWORD 0, read as "0"): the OPEN runs at 75 Hz
 *               (cvg init/video.c:1082-1190 through init_cvg.c find_timing),
 *               the CLUT is gamma.c's table for each channel's value scaled
 *               over the 1.3 grSstWinOpen asks for (gsst.c:1476, init_cvg.c
 *               sst1InitGammaRGB), and a swap with interval 1 (the WGL
 *               default opengl32 applies, swap_control.c) is sent without
 *               vertical sync (gpci.c:753, gglide.c:988-1018)
 *   default     Voodoo2, the page's defaults (values removed): 60 Hz,
 *               gamma 1.3 on every channel, the swap waits for the retrace
 *   keys        Voodoo2: the Glide key before the Voodoo2 key (cvg
 *               init/parse.c:1107-1110): refresh "120" from the Glide key
 *               over "85" in the Voodoo2 key, gamma SSTV2_GAMMA "1.70" from
 *               the Voodoo2 key alone
 *   environment Voodoo2: the environment before both keys (parse.c:1100):
 *               SSTV2_REFRESH_640x480=85 and FX_GLIDE_SWAPINTERVAL=2 win over
 *               the keys' "75" and 0
 *   none        Voodoo2 without a reader (cm_display.registry NULL, a module
 *               boundary of round 3): the defaults, nothing asked
 *   sst1        Voodoo Graphics with the page's values: Glide3x sst1's init
 *               path has no registry reader (only cvg/init/parse.c calls
 *               RegQueryValueEx), so the reader is never called; 60 Hz and
 *               the equal-channel gamma of grSstWinOpen (sst1 gsst.c:953) */
#include "voodoo_transport.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <GL/gl.h>
#include "ciuki_mesa.h"
#include "glue.h"
#include "voodoo_model.h"
#include "../../src/kernel/drivers/video/voodoo/voodoo_owner.h"
#include "user_trap_host.h"

#if CIUKI_VOODOO_CHIP_DEVICE == 2
#define CHIP_CVG 1
#define CHIP_NAME "cvg"
#else
#define CHIP_CVG 0
#define CHIP_NAME "sst1"
#endif
#define PID 92u
#define W 640u
#define H 480u
#define GLIDE_KEY "Software\\3Dfx Interactive\\Voodoo2\\Glide"
#define VOODOO2_KEY "Software\\3Dfx Interactive\\Voodoo2"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static struct vm m;
static struct voodoo_owner owner;
static int desk;
static int last_error;
static int desk_acquire(void *c) { (void)c; desk++; return 0; }
static void desk_release(void *c) { (void)c; }

static int transport(void *opaque, unsigned command, void *record, size_t bytes)
{
    (void)opaque;
    void *k = NULL;
    if (bytes) {
        k = malloc(bytes);
        memcpy(k, record, bytes);
    }
    if ((command == CM_VOODOO_OPEN || command == CM_VOODOO_OPEN_VIDEO || command == CM_VOODOO_OPEN_INI)) m.check = 0;      /* the kernel's own bring-up renders anywhere */
    int e = voodoo_host_control(&owner, PID, command, k, (uint32_t)bytes);
    if ((command == CM_VOODOO_OPEN || command == CM_VOODOO_OPEN_VIDEO || command == CM_VOODOO_OPEN_INI) && !e) m.check = 1;
    if (bytes) {
        memcpy(record, k, bytes);
        free(k);
    }
    if (e && !last_error) {
        last_error = e;
        fprintf(stderr, "  refused command 0x%x bytes %zu error %d why=%s\n", command, bytes, e,
                owner.verifier.why ? owner.verifier.why : "-");
    }
    return e;
}

/* ---- the reader (opengl32's gl_module_registry in production) ----------- */
static struct { const char *path, *name, *text; } table[8];
static unsigned table_count, reader_calls;
static void put(const char *path, const char *name, const char *text)
{
    table[table_count].path = path; table[table_count].name = name; table[table_count].text = text;
    table_count++;
}
static unsigned reader(const char *path, const char *name, char *value, unsigned bytes)
{
    reader_calls++;
    for (unsigned i = 0; i < table_count; i++) {
        if (strcmp(path, table[i].path) || strcmp(name, table[i].name)) continue;
        size_t n = strlen(table[i].text);
        if (n + 1u > bytes) return 0;                 /* ERROR_MORE_DATA */
        memcpy(value, table[i].text, n + 1u);
        return (unsigned)n;
    }
    return 0;
}

/* gamma.c's entry as the glue computes it (glue.c gamma_entry), for the
 * request grSstWinOpen makes (a float 1.3) scaled by the user's value. */
static uint32_t entry(uint32_t x, double gamma)
{
    uint32_t v = (uint32_t)(pow((x << 3) / 255.0F, 1.0F / gamma) * 255.0F + 0.5F);
    return v > 255u ? 255u : v;
}
static double scaled(double user) { return (double)1.3f * (user / 1.3); }
static void expect_clut(double r, double g, double b)
{
    unsigned bad = 0;
    for (uint32_t x = 0; x < 32; x++)
        if (m.clut[x] != (entry(x, r) << 16 | entry(x, g) << 8 | entry(x, b))) bad++;
    CHECK(!bad && m.clut[32] == 0xffffffu);
    if (bad) fprintf(stderr, "  clut[16]=%06x want %06x\n", m.clut[16], entry(16, r) << 16 | entry(16, g) << 8 | entry(16, b));
}
static int equal_channels(void)
{
    for (uint32_t x = 0; x < 32; x++) {
        uint32_t v = m.clut[x];
        if ((v >> 16) != ((v >> 8) & 0xffu) || (v >> 16) != (v & 0xffu)) return 0;
    }
    return 1;
}

static uint32_t ram[W * H];
static struct cm_context *open_context(int with_reader)
{
    static struct cm_display d;
    d = (struct cm_display){.driver = 22, .chipset = CHIP_CVG ? 0x0002u : 0x0001u, .width = W, .height = H,
                            .color_bits = 32, .depth_bits = 16, .double_buffer = 1, .color_pitch = W * 4u,
                            .framebuffer = (unsigned char *)ram, .framebuffer_bytes = W * H * 4u,
                            .ioctl = transport, .page_flip = 1, .registry = with_reader ? reader : NULL};
    struct cm_context *c = cm_create(&d, NULL);
    if (c) {
        /* Adapter enumeration during a live fxMesa session must not rebind
         * its original Glide client or shut down its board/parser. */
        int (*query)(const struct cm_display *, struct cm_voodoo_info *, size_t) = cm_get_proc("glCiukiVoodooQuery");
        uint64_t reads = m.reads, writes = m.writes;
        struct cm_voodoo_info info = {0};
        CHECK(query);
        if (query) CHECK(!query(&d, &info, sizeof(info)) && info.device == CIUKI_VOODOO_CHIP_DEVICE);
        CHECK(m.reads == reads && m.writes == writes && owner.state == VOODOO_SESSION);
    }
    return c;
}

/* One frame and its swap with the interval opengl32 applies before each
 * swap (the drawable's WGL_EXT_swap_control interval, 1 by default:
 * swap_control.c gl_swap_wait -> mesa.c gl_mesa_swap_interval ->
 * cm_set_swap_interval). Returns the swapbufferCMD value the board got. */
static uint32_t frame(struct cm_context *c, int interval)
{
    void (*clear_color)(GLclampf, GLclampf, GLclampf, GLclampf) =
        (void (*)(GLclampf, GLclampf, GLclampf, GLclampf))cm_get_proc("glClearColor");
    void (*clear)(GLbitfield) = (void (*)(GLbitfield))cm_get_proc("glClear");
    CHECK(clear_color && clear);
    if (!clear_color || !clear) return 0xffffffffu;
    clear_color(0.0f, 0.0f, 1.0f, 1.0f);
    clear(GL_COLOR_BUFFER_BIT);
    CHECK(cm_set_swap_interval(c, interval) == 0);
    uint64_t swaps = m.swaps;
    CHECK(cm_swap(c) == 1);                       /* full screen: the board shows the frame */
    CHECK(m.swaps == swaps + 1u);
    return owner.verifier.cur[0][VR_SWAPBUFFERCMD];
}

int main(int argc, char **argv)
{
    const char *which = argc > 1 ? argv[1] : "";
    setenv("FX_GLIDE_NO_SPLASH", "1", 1);
    if (CHIP_CVG) vm_init(&m, 1, DAC_ICS, 4, 2, 4, 4);       /* Voodoo2 12 MiB */
    else vm_init(&m, 0, DAC_ATT, 2, 1, 2, 0);                 /* Voodoo Graphics 4 MiB */
    struct voodoo_io io = {&m, vm_cfg_read, vm_cfg_write, vm_read, vm_write, vm_write16, vm_now, vm_delay, vm_lfb};
    struct voodoo_display disp = {&desk, desk_acquire, desk_release};
    CHECK(voodoo_owner_claim(&owner, &io, CHIP_CVG ? 0x0002 : 0x0001, 2, &disp) == 0);
    user_trap_host_voodoo(&owner, PID);
    int with_reader = 1;
    uint32_t want_hz = 60u, want_swap = 1u;          /* interval 1: vSync, (1 - 1) << 1 */
    double gr = scaled(1.3), gg = gr, gb = gr;
    if (!strcmp(which, "page") || !strcmp(which, "sst1")) {
        put(GLIDE_KEY, "SSTV2_REFRESH_640x480", "75");
        put(GLIDE_KEY, "SSTV2_RGAMMA", "1.00");
        put(GLIDE_KEY, "SSTV2_GGAMMA", "2.00");
        put(GLIDE_KEY, "SSTV2_BGAMMA", "1.30");
        put(GLIDE_KEY, "FX_GLIDE_SWAPINTERVAL", "0");
        if (CHIP_CVG) { want_hz = 75u; want_swap = 0u; gr = scaled(1.0); gg = scaled(2.0); gb = scaled(1.3); }
    } else if (!strcmp(which, "default")) {
        /* nothing in either key */
    } else if (!strcmp(which, "keys")) {
        put(GLIDE_KEY, "SSTV2_REFRESH_640x480", "120");
        put(VOODOO2_KEY, "SSTV2_REFRESH_640x480", "85");
        put(VOODOO2_KEY, "SSTV2_GAMMA", "1.70");
        want_hz = 120u; gr = gg = gb = scaled(1.7);
    } else if (!strcmp(which, "environment")) {
        put(GLIDE_KEY, "SSTV2_REFRESH_640x480", "75");
        put(GLIDE_KEY, "FX_GLIDE_SWAPINTERVAL", "0");
        setenv("SSTV2_REFRESH_640x480", "85", 1);
        setenv("FX_GLIDE_SWAPINTERVAL", "2", 1);
        want_hz = 85u; want_swap = (1u << 1) | 1u;    /* interval 2: vSync, (2 - 1) << 1 */
    } else if (!strcmp(which, "none")) {
        put(GLIDE_KEY, "SSTV2_REFRESH_640x480", "75");
        with_reader = 0;
    } else {
        fprintf(stderr, "unknown scenario %s\n", which);
        return 2;
    }
    int sst1_scenario = !strcmp(which, "sst1");
    if (sst1_scenario != !CHIP_CVG) {
        fprintf(stderr, "scenario %s is for the other chip\n", which);
        return 2;
    }
    struct cm_context *c = open_context(with_reader);
    CHECK(c != NULL);
    if (c) {
        const struct cm_voodoo_info *info = cm_voodoo_glide_info();
        CHECK(info->fullscreen && !info->lost && info->width == W && info->height == H);
        CHECK(info->refresh == want_hz);
        CHECK(owner.board.mode && owner.board.mode->refresh == want_hz);
        if (CHIP_CVG) expect_clut(gr, gg, gb);
        else CHECK(equal_channels());
        uint32_t swap = frame(c, 1);
        /* sst1 (gglide.c grBufferSwap, SST1 branch): vSync with the
         * caller's interval, the interval field depending on the FBI
         * revision (.6 micron parts); no registry override either way. */
        if (CHIP_CVG) CHECK(swap == want_swap);
        else CHECK((swap & 1u) == 1u);
        fprintf(stderr, "  %s %s: refresh=%u clut[16]=%06x swapbufferCMD=%x reader_calls=%u\n", CHIP_NAME, which,
                info->refresh, m.clut[16], swap, reader_calls);
        cm_destroy(c);
    }
    if (!CHIP_CVG || !with_reader) CHECK(reader_calls == 0);
    else CHECK(reader_calls > 0);
    CHECK(last_error == 0 && cm_voodoo_glide_error() == 0 && owner.stats.refused == 0);
    CHECK(owner.state == VOODOO_IDLE);                 /* the CLOSE gave the board back */
    fprintf(stderr, "voodoo-mesa-registry %s %s: %s\n", CHIP_NAME, which, failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
