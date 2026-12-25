/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4: opengl32's GL module selection (sdk/win32/opengl32/
 * module.c, lead decisions D1 and D4) in the host model. module.c is
 * compiled unchanged with W32_HOST_MODEL and CIUKI_MESA_HOST; this file is
 * the classic module (fake cm_* functions that record their calls) and the
 * loader hooks. One scenario per process (selection is per process), chosen
 * by argv[1]:
 *   classic   families 0-10 select the classic module; then every Gallium
 *             family is refused (-1: one module per process)
 *   gallium   family 11 loads "ciukigl-r300.dll" through the hooks, resolves
 *             the whole boundary, calls its platform_initialize once and routes
 *             every renamed call to it; other modules are then refused
 *   riva128   fx-gpuhist round 17: family 16 loads "ciukigl-riva128.dll" (the
 *             Utah-GLX NV03 module) and cm_flipped is routed to it
 *   s3v       fx-gpuhist round 20: family 20 loads "ciukigl-s3v.dll" (the ViRGE's Mesa 6.5.3 client module) and cm_flipped is routed to it
 *   no-flipped  the optional cm_flipped export may be absent: selected, 0
 *   missing   a DLL without one boundary function is refused (0), unloaded,
 *             recorded once; nothing is selected, the classic module answers
 *   absent    a DLL that does not load is refused (0) and recorded once
 *   option    CIUKI_GL_SOFTWARE parsing: only "softpipe" selects softpipe
 *   real PATH the host twin of the PE module (the host profile's
 *             libciuki-gallium.so, the same cm_* boundary) through dlopen:
 *             softpipe selected, a context created over a RAM buffer, a
 *             clear presented into it, the pixels checked
 *   measure PATH  the same through a plain (unsanitized) build: C heap in
 *             use (glibc mallinfo2: arena + mmap'd blocks) and resident set
 *             (/proc/self/statm) after load, context creation, one 640x480
 *             frame and destruction, printed as MEASURE lines for
 *             tests/host/test_gallium_profiles.py. */
#define _GNU_SOURCE
#undef NDEBUG /* the scenarios call through assert() */
#include <assert.h>
#include <dlfcn.h>
#include <malloc.h>
#include <sys/auxv.h>  /* getauxval(AT_PAGESZ): <unistd.h> collides with ciuki/abi.h */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* The classic module below defines the real cm_* names (module.c links
 * them into its classic table): no renames in this unit. */
#define GL_MODULE_IMPLEMENTATION 1
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/module.h"

static unsigned classic_calls, gallium_calls, gallium_initialized, loads, unloads, records;
static const char *option_value;
static const char *real_path;
static const char *missing_export;

void gl_debug_write(const char *line, unsigned bytes) {
    (void)bytes;
    records++;
    fputs(line, stdout);
}

/* ---- the classic module (the names module.c's classic table links) ---- */
#define CLASSIC_VOID(name, params) void name params { classic_calls++; }
#define CLASSIC_INT(name, params) int name params { classic_calls++; return 7; }
CLASSIC_VOID(cm_platform_initialize, (void))
CLASSIC_VOID(cm_platform_shutdown, (void))
struct cm_context *cm_create(const struct cm_display *d, struct cm_context *s) { (void)d; (void)s; classic_calls++; return 0; }
void cm_destroy(struct cm_context *c) { (void)c; classic_calls++; }
int cm_make_current(struct cm_context *c) { (void)c; classic_calls++; return 7; }
int cm_resize(struct cm_context *c, unsigned w, unsigned h) { (void)c; (void)w; (void)h; classic_calls++; return 7; }
int cm_swap(struct cm_context *c) { (void)c; classic_calls++; return 7; }
int cm_finish(struct cm_context *c) { (void)c; classic_calls++; return 7; }
int cm_swap_control(struct cm_context *c) { (void)c; classic_calls++; return 7; }
int cm_set_swap_interval(struct cm_context *c, int i) { (void)c; (void)i; classic_calls++; return 7; }
int cm_wait_swap(struct cm_context *c) { (void)c; classic_calls++; return 7; }
static char classic_entry;
void *cm_get_proc(const char *n) { (void)n; classic_calls++; return &classic_entry; }
int cm_share(struct cm_context *a, struct cm_context *b) { (void)a; (void)b; classic_calls++; return 7; }
void cm_error(unsigned e) { (void)e; classic_calls++; }
void cm_get_cost(struct cm_context *c, struct cm_cost *o) { (void)c; (void)o; classic_calls++; }
struct cm_device *cm_device_open(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a) { (void)x; (void)o; (void)a; classic_calls++; return 0; }
struct cm_device *cm_device_probe(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a) { (void)x; (void)o; (void)a; classic_calls++; return 0; }
void cm_device_close(struct cm_device *d) { (void)d; classic_calls++; }
struct cm_context *cm_device_context(struct cm_device *d, struct cm_context *s, int b, unsigned a, unsigned t) { (void)d; (void)s; (void)b; (void)a; (void)t; classic_calls++; return 0; }
int cm_device_present(struct cm_device *d) { (void)d; classic_calls++; return 7; }
int cm_device_present_plane(struct cm_device *d, unsigned p) { (void)d; (void)p; classic_calls++; return 7; }
int cm_device_present_window(struct cm_device *d, unsigned p, unsigned o[4]) { (void)d; (void)p; (void)o; classic_calls++; return 7; }
int cm_device_lease_gamma(const struct cm_device *d) { (void)d; classic_calls++; return 7; }
int cm_device_window_present(const struct cm_device *d) { (void)d; classic_calls++; return 7; }
int cm_device_follow(struct cm_device *d, const struct ciuki_w32_render3d_args *a) { (void)d; (void)a; classic_calls++; return 7; }
void cm_device_state(const struct cm_device *d, struct cm_device_status *s) { (void)d; (void)s; classic_calls++; }
int cm_device_can_follow(const struct cm_device *d) { (void)d; classic_calls++; return 7; }
int cm_flipped(struct cm_context *c) { (void)c; classic_calls++; return 7; }
int cm_get_texture_stats(struct cm_context *c, struct cm_texture_stats *o) { (void)c; (void)o; classic_calls++; return 0; }

/* ---- a fake Gallium DLL: every boundary function, typed as the boundary
 * declares it (module.c calls them through its table), answers 11 ------- */
static struct cm_context *const G_CONTEXT = (struct cm_context *)(uintptr_t)0x1100;
static struct cm_device *const G_DEVICE = (struct cm_device *)(uintptr_t)0x1200;
static char gallium_entry;
#define G_VOID(name, params) static void g_##name params { gallium_calls++; }
static void g_platform_initialize(void) { gallium_initialized++; gallium_calls++; }
G_VOID(platform_shutdown, (void))
static struct cm_context *g_create(const struct cm_display *d, struct cm_context *s) { (void)d; (void)s; gallium_calls++; return G_CONTEXT; }
static void g_destroy(struct cm_context *c) { (void)c; gallium_calls++; }
static int g_make_current(struct cm_context *c) { (void)c; gallium_calls++; return 11; }
static int g_swap(struct cm_context *c) { (void)c; gallium_calls++; return 11; }
static int g_finish(struct cm_context *c) { (void)c; gallium_calls++; return 11; }
static int g_swap_control(struct cm_context *c) { (void)c; gallium_calls++; return 11; }
static int g_set_swap_interval(struct cm_context *c, int i) { (void)c; (void)i; gallium_calls++; return 11; }
static int g_wait_swap(struct cm_context *c) { (void)c; gallium_calls++; return 11; }
static void *g_get_proc(const char *n) { (void)n; gallium_calls++; return &gallium_entry; }
static int g_share(struct cm_context *a, struct cm_context *b) { (void)a; (void)b; gallium_calls++; return 11; }
static void g_error(unsigned e) { (void)e; gallium_calls++; }
static void g_get_cost(struct cm_context *c, struct cm_cost *o) { (void)c; (void)o; gallium_calls++; }
static struct cm_device *g_device_open(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a) { (void)x; (void)o; (void)a; gallium_calls++; return G_DEVICE; }
static struct cm_device *g_device_probe(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a) { (void)x; (void)o; (void)a; gallium_calls++; return G_DEVICE; }
static void g_device_close(struct cm_device *d) { (void)d; gallium_calls++; }
static struct cm_context *g_device_context(struct cm_device *d, struct cm_context *s, int b, unsigned a, unsigned t) { (void)d; (void)s; (void)b; (void)a; (void)t; gallium_calls++; return G_CONTEXT; }
static int g_device_present(struct cm_device *d) { (void)d; gallium_calls++; return 11; }
static int g_device_present_plane(struct cm_device *d, unsigned p) { (void)d; (void)p; gallium_calls++; return 11; }
static int g_device_present_window(struct cm_device *d, unsigned p, unsigned o[4]) { (void)d; (void)p; (void)o; gallium_calls++; return 11; }
static int g_device_lease_gamma(const struct cm_device *d) { (void)d; gallium_calls++; return 11; }
static int g_device_window_present(const struct cm_device *d) { (void)d; gallium_calls++; return 11; }
static int g_device_follow(struct cm_device *d, const struct ciuki_w32_render3d_args *a) { (void)d; (void)a; gallium_calls++; return 11; }
static void g_device_state(const struct cm_device *d, struct cm_device_status *s) { (void)d; (void)s; gallium_calls++; }
static int g_device_can_follow(const struct cm_device *d) { (void)d; gallium_calls++; return 11; }
static int g_flipped(struct cm_context *c) { (void)c; gallium_calls++; return 11; }
static int g_resize(struct cm_context *c, unsigned w, unsigned h) {
    assert(c == G_CONTEXT && w == 130 && h == 70); gallium_calls++; return 11;
}
#undef G_VOID
static const struct { const char *name; void *function; } fake_exports[] = {
#define G(name) {"cm_" #name, (void *)g_##name}
    G(platform_initialize), G(platform_shutdown), G(create), G(destroy), G(make_current), G(swap), G(finish),
    G(swap_control), G(set_swap_interval), G(wait_swap), G(get_proc), G(share), G(error), G(get_cost),
    G(device_open), G(device_probe), G(device_close), G(device_context), G(device_present),
    G(device_present_plane), G(device_present_window), G(device_lease_gamma), G(device_window_present),
    G(device_follow), G(device_state), G(device_can_follow),
    G(flipped),    /* fx-gpuhist round 17: the one optional export */
    G(resize),
#undef G
};
static void *fake_symbol(const char *name) {
    if (missing_export && !strcmp(name, missing_export)) return 0;
    for (unsigned i = 0; i < sizeof(fake_exports) / sizeof(fake_exports[0]); i++)
        if (!strcmp(name, fake_exports[i].name)) return fake_exports[i].function;
    return 0;
}

/* ---- loader hooks (module.c, W32_HOST_MODEL) ---------------------------- */
static char fake_handle;
void *gl_test_module_load(const char *name) {
    loads++;
    if (real_path) {
        assert(!strcmp(name, "ciukigl-softpipe.dll"));
        return dlopen(real_path, RTLD_NOW | RTLD_LOCAL);
    }
    if ((!strcmp(name, "ciukigl-r300.dll") || !strcmp(name, "ciukigl-riva128.dll") || !strcmp(name, "ciukigl-s3v.dll")) && !getenv("FAKE_ABSENT"))
        return &fake_handle;
    return 0;
}
void *gl_test_module_symbol(void *m, const char *name) {
    if (real_path) return dlsym(m, name);
    assert(m == &fake_handle);
    return fake_symbol(name);
}
void gl_test_module_free(void *m) {
    unloads++;
    if (real_path) dlclose(m);
}
unsigned gl_test_module_option(char *value, unsigned bytes) {
    if (!option_value) return 0;
    unsigned n = (unsigned)strlen(option_value);
    if (n >= bytes) return 0;
    memcpy(value, option_value, n + 1);
    return n;
}

static void scenario_classic(void) {
    assert(!gl_module_selected());
    assert(!strcmp(gl_module_name(), "classic"));
    assert(gl_module_get_proc("glClear") == &classic_entry && classic_calls == 1); /* default before selection */
    assert(!gl_module_selected());
    for (uint32_t f = 0; f <= 10; f++) assert(gl_module_select(f) == 1);
    assert(gl_module_selected() && !strcmp(gl_module_name(), "classic"));
    for (uint32_t f = 11; f <= 14; f++) assert(gl_module_select(f) == -1);
    assert(gl_module_select(GL_MODULE_FAMILY_SOFTPIPE) == -1);
    assert(loads == 0);
    assert(gl_module_swap(0) == 7 && gl_module_device_present(0) == 7 && gl_module_flipped(0) == 7);
    assert(gl_module_resize(0, 130, 70) == 7);
    puts("PASS classic: families 0-10 select the static core; Gallium families refused afterwards (-1)");
}

static void scenario_gallium(void) {
    assert(!strcmp(gl_module_dll(11), "ciukigl-r300.dll") && !strcmp(gl_module_dll(12), "ciukigl-nv30.dll") &&
           !strcmp(gl_module_dll(13), "ciukigl-svga.dll") && !strcmp(gl_module_dll(14), "ciukigl-i915.dll") &&
           !strcmp(gl_module_dll(GL_MODULE_FAMILY_SOFTPIPE), "ciukigl-softpipe.dll") && !gl_module_dll(10) &&
           !gl_module_dll(15) && !strcmp(gl_module_dll(16), "ciukigl-riva128.dll") &&
           !gl_module_dll(18) && !strcmp(gl_module_dll(20), "ciukigl-s3v.dll") &&
           !strcmp(gl_module_dll(21), "ciukigl-trident.dll") && !gl_module_dll(22));   /* fx-tridentxp round 3: 21 Trident */
    /* fx-i740 round 3: the Intel740's Mesa 6.5.3 module (DRM family 19) */
    assert(!strcmp(gl_module_dll(GL_MODULE_FAMILY_I740), "ciukigl-i740.dll") && GL_MODULE_FAMILY_I740 == 19u);
    /* fx-sis315 round 3 (fx-gpumerge round 5): the SiS 315/330 Mesa 6.5.3 module (DRM family 17); 18 has none */
    assert(!strcmp(gl_module_dll(GL_MODULE_FAMILY_SIS315), "ciukigl-sis315.dll") && GL_MODULE_FAMILY_SIS315 == 17u &&
           !gl_module_dll(18));
    /* fx-chromeh6 part 4: family 24, the VIA Chrome9 Gallium module; 23 (Radeon KMS) stays the classic core's */
    assert(GL_MODULE_FAMILY_CHROME9 == 24u && !strcmp(gl_module_dll(GL_MODULE_FAMILY_CHROME9), "ciukigl-chrome9.dll") &&
           !gl_module_dll(GL_MODULE_FAMILY_RADEON_KMS) && !gl_module_dll(25));
    assert(gl_module_select(11) == 1);
    assert(loads == 1 && gallium_initialized == 1 && !strcmp(gl_module_name(), "ciukigl-r300.dll"));
    unsigned before = classic_calls;
    assert(gl_module_get_proc("glClear") == &gallium_entry);
    assert(gl_module_make_current(0) == 11 && gl_module_swap(0) == 11 && gl_module_finish(0) == 11);
    assert(gl_module_create(0, 0) == G_CONTEXT && gl_module_device_open(0, 0, 0) == G_DEVICE &&
           gl_module_device_probe(0, 0, 0) == G_DEVICE && gl_module_device_context(0, 0, 1, 0, 0) == G_CONTEXT);
    assert(gl_module_device_lease_gamma(0) == 11 && gl_module_device_present_plane(0, 2) == 11 &&
           gl_module_device_window_present(0) == 11 && gl_module_device_can_follow(0) == 11 &&
           gl_module_wait_swap(0) == 11 && gl_module_set_swap_interval(0, 1) == 11);
    gl_module_error(1);
    gl_module_device_close(0);
    gl_module_platform_shutdown();
    assert(classic_calls == before && gallium_calls == 1 + 1 + 3 + 4 + 6 + 3);
    assert(gl_module_resize(G_CONTEXT, 130, 70) == 11 && classic_calls == before);
    assert(gl_module_select(11) == 1 && loads == 1 && gallium_initialized == 1);
    assert(gl_module_select(12) == -1 && gl_module_select(3) == -1 && gl_module_select(0) == -1);
    puts("PASS gallium: family 11 loads ciukigl-r300.dll once, initializes it once, routes every call to it; "
         "other modules refused");
}

static void scenario_missing(void) {
    missing_export = "cm_device_state";
    assert(gl_module_select(11) == 0 && gl_module_select(11) == 0);
    assert(loads == 2 && unloads == 2 && records == 1 && !gl_module_selected() && gallium_initialized == 0);
    assert(gl_module_get_proc("glClear") == &classic_entry);
    puts("PASS missing export: refused (0), unloaded, recorded once, nothing selected");
}

static void scenario_absent(void) {
    setenv("FAKE_ABSENT", "1", 1);
    assert(gl_module_select(11) == 0 && gl_module_select(11) == 0);
    assert(loads == 2 && unloads == 0 && records == 1 && !gl_module_selected());
    puts("PASS absent DLL: refused (0), recorded once, nothing selected");
}

/* fx-gpuhist round 17: family 16, the Riva 128's Utah-GLX module: selected by the kernel's family
 * number like a Gallium family, the optional cm_flipped routed to it. */
static void scenario_riva128(void) {
    assert(!strcmp(GL_MODULE_FAMILY_RIVA128 == 16u ? gl_module_dll(GL_MODULE_FAMILY_RIVA128) : "", "ciukigl-riva128.dll"));
    /* only the Riva 128's buffers are X1R5G5B5 (present.c lets its 15-bit lease through) */
    for (uint32_t f = 0; f < 24; f++) assert(gl_module_family_555(f) == (f == 16 || f == 20));
    assert(!gl_module_family_555(GL_MODULE_FAMILY_SOFTPIPE));
    /* fx-d3d89 round 3: only the Riva 128's module presents a selected plane itself (riva_module.c
     * cm_device_present_plane); every other family needs the kernel's CIUKI_DRM_INFO_PRESENT_PLANE. */
    for (uint32_t f = 0; f < 24; f++) assert(gl_module_presents_planes(f) == (f == 16));
    assert(!gl_module_presents_planes(GL_MODULE_FAMILY_SOFTPIPE));
    assert(gl_module_select(16) == 1 && loads == 1 && gallium_initialized == 1);
    assert(!strcmp(gl_module_name(), "ciukigl-riva128.dll"));
    unsigned before = classic_calls;
    assert(gl_module_flipped(0) == 11 && gl_module_swap(0) == 11 && gl_module_device_open(0, 0, 0) == G_DEVICE);
    assert(classic_calls == before && gallium_calls == 4);   /* initialize, flipped, swap, device_open */
    assert(gl_module_select(16) == 1 && loads == 1);
    assert(gl_module_select(11) == -1 && gl_module_select(0) == -1);   /* one module per process */
    puts("PASS riva128: family 16 loads ciukigl-riva128.dll once, routes every call and cm_flipped to it");
}

/* fx-gpuhist round 20: family 20, the ViRGE's Mesa 6.5.3 client module: selected by the kernel's family number like
 * the Riva 128 (private DRM id 20), the optional cm_flipped routed to it. */
static void scenario_s3v(void) {
    assert(GL_MODULE_FAMILY_S3V == 20u && !strcmp(gl_module_dll(GL_MODULE_FAMILY_S3V), "ciukigl-s3v.dll"));
    assert(gl_module_family_555(GL_MODULE_FAMILY_S3V) && !gl_module_family_555(17) && !gl_module_family_555(18));
    /* fx-tridentxp round 3: the Trident family, DRM driver 21, RGB565/XRGB8888 */
    assert(GL_MODULE_FAMILY_TRIDENT == 21u && !strcmp(gl_module_dll(GL_MODULE_FAMILY_TRIDENT), "ciukigl-trident.dll"));
    assert(!gl_module_family_555(GL_MODULE_FAMILY_TRIDENT));
    assert(gl_module_select(20) == 1 && loads == 1 && gallium_initialized == 1);
    assert(!strcmp(gl_module_name(), "ciukigl-s3v.dll"));
    unsigned before = classic_calls;
    assert(gl_module_flipped(0) == 11 && gl_module_swap(0) == 11 && gl_module_device_open(0, 0, 0) == G_DEVICE);
    assert(classic_calls == before && gallium_calls == 4);
    assert(gl_module_select(20) == 1 && loads == 1);
    assert(gl_module_select(16) == -1 && gl_module_select(11) == -1 && gl_module_select(0) == -1);
    puts("PASS s3v: family 20 loads ciukigl-s3v.dll once, routes every call and cm_flipped to it");
}

/* The optional export may be absent: the module is selected and cm_flipped answers 0 (not the classic
 * module's answer for a context of another module). */
static void scenario_no_flipped(void) {
    missing_export = "cm_flipped";
    assert(gl_module_select(16) == 1 && loads == 1 && unloads == 0 && records == 0);
    assert(gl_module_flipped(0) == 0 && classic_calls == 0 && gallium_calls == 1);   /* only platform_initialize */
    puts("PASS optional cm_flipped absent: module selected, nothing refused, the answer is 0");
}
static void scenario_resize(void) {
    missing_export = "cm_resize";
    assert(gl_module_select(11) == 1 && gl_module_resize(G_CONTEXT, 130, 70) == -95);
    assert(classic_calls == 0 && gallium_calls == 1 && !records);
    puts("PASS optional resize absent: EOPNOTSUPP, no foreign context call");
}

static void scenario_option(const char *value, int expected) {
    option_value = value;
    assert(gl_module_software_softpipe() == expected);
    printf("PASS option CIUKI_GL_SOFTWARE=%s -> %d\n", value ? value : "(unset)", expected);
}

static void scenario_real(const char *path) {
    real_path = path;
    assert(gl_module_select(GL_MODULE_FAMILY_SOFTPIPE) == 1 && loads == 1);
    enum { REAL_W = 32, REAL_H = 24 };
    static uint32_t pixels[REAL_W * REAL_H];
    struct cm_display d = {0};
    d.driver = GL_MODULE_FAMILY_SOFTPIPE;
    d.width = REAL_W;
    d.height = REAL_H;
    d.color_bits = 32;
    d.depth_bits = 24;
    d.double_buffer = 1;
    d.color_pitch = REAL_W * 4;
    d.framebuffer = (unsigned char *)pixels;
    d.framebuffer_bytes = sizeof(pixels);
    struct cm_context *c = gl_module_create(&d, 0);
    assert(c && gl_module_make_current(c));
    void (*clear_color)(float, float, float, float) = (void (*)(float, float, float, float))gl_module_get_proc("glClearColor");
    void (*clear)(unsigned) = (void (*)(unsigned))gl_module_get_proc("glClear");
    assert(clear_color && clear && clear_color != (void *)&classic_entry);
    clear_color(1.0f, 0.0f, 1.0f, 1.0f);
    clear(0x4000u);
    assert(gl_module_swap(c) == 0);
    assert((pixels[0] & 0xffffffu) == 0xff00ffu && (pixels[REAL_W * REAL_H - 1] & 0xffffffu) == 0xff00ffu);
    gl_module_make_current(0);
    gl_module_destroy(c);
    assert(classic_calls == 0);
    printf("PASS real module: %s selected for softpipe, frame presented into RAM (pixel %08x)\n", path, pixels[0]);
}

static void measure_line(const char *stage) {
    struct mallinfo2 mi = mallinfo2();
    unsigned long size = 0, resident = 0;
    FILE *f = fopen("/proc/self/statm", "r");
    if (!f || fscanf(f, "%lu %lu", &size, &resident) != 2) abort();
    fclose(f);
    printf("MEASURE stage=%s heap_bytes=%zu resident_bytes=%lu\n", stage, mi.uordblks + mi.hblkhd,
           resident * getauxval(AT_PAGESZ));
}

static void scenario_measure(const char *path) {
    real_path = path;
    measure_line("start");
    assert(gl_module_select(GL_MODULE_FAMILY_SOFTPIPE) == 1);
    measure_line("loaded");
    enum { MEASURE_W = 640, MEASURE_H = 480 };
    uint32_t *pixels = calloc((size_t)MEASURE_W * MEASURE_H, 4);
    assert(pixels);
    struct cm_display d = {0};
    d.driver = GL_MODULE_FAMILY_SOFTPIPE;
    d.width = MEASURE_W;
    d.height = MEASURE_H;
    d.color_bits = 32;
    d.depth_bits = 24;
    d.double_buffer = 1;
    d.color_pitch = MEASURE_W * 4;
    d.framebuffer = (unsigned char *)pixels;
    d.framebuffer_bytes = (size_t)MEASURE_W * MEASURE_H * 4;
    measure_line("framebuffer");
    struct cm_context *c = gl_module_create(&d, 0);
    assert(c && gl_module_make_current(c));
    measure_line("context");
    void (*clear_color)(float, float, float, float) = (void (*)(float, float, float, float))gl_module_get_proc("glClearColor");
    void (*clear)(unsigned) = (void (*)(unsigned))gl_module_get_proc("glClear");
    void (*begin)(unsigned) = (void (*)(unsigned))gl_module_get_proc("glBegin");
    void (*vertex)(float, float) = (void (*)(float, float))gl_module_get_proc("glVertex2f");
    void (*end)(void) = (void (*)(void))gl_module_get_proc("glEnd");
    assert(clear_color && clear && begin && vertex && end);
    clear_color(0.0f, 0.0f, 1.0f, 1.0f);
    clear(0x4000u | 0x100u);
    begin(4);
    vertex(-1.0f, -1.0f);
    vertex(1.0f, -1.0f);
    vertex(-1.0f, 1.0f);
    end();
    assert(gl_module_swap(c) == 0);
    measure_line("frame");
    gl_module_make_current(0);
    gl_module_destroy(c);
    measure_line("destroyed");
    free(pixels);
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    if (!strcmp(argv[1], "classic")) scenario_classic();
    else if (!strcmp(argv[1], "gallium")) scenario_gallium();
    else if (!strcmp(argv[1], "riva128")) scenario_riva128();
    else if (!strcmp(argv[1], "s3v")) scenario_s3v();
    else if (!strcmp(argv[1], "no-flipped")) scenario_no_flipped();
    else if (!strcmp(argv[1], "no-resize")) scenario_resize();
    else if (!strcmp(argv[1], "missing")) scenario_missing();
    else if (!strcmp(argv[1], "absent")) scenario_absent();
    else if (!strcmp(argv[1], "option-softpipe")) scenario_option("softpipe", 1);
    else if (!strcmp(argv[1], "option-other")) scenario_option("softpipe2", 0);
    else if (!strcmp(argv[1], "option-short")) scenario_option("soft", 0);
    else if (!strcmp(argv[1], "option-unset")) scenario_option(0, 0);
    else if (!strcmp(argv[1], "real") && argc > 2) scenario_real(argv[2]);
    else if (!strcmp(argv[1], "measure") && argc > 2) scenario_measure(argv[2]);
    else return 2;
    return 0;
}
