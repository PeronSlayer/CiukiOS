/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4: opengl32's GL module selection (module.h). The
 * classic module is the static Mesa 7.11.2 core linked into this DLL; a
 * Gallium family is served by its own PE DLL (sdk/gallium/build.py
 * --profile pe), loaded by name with LoadLibraryA and resolved with
 * GetProcAddress all-or-nothing, once per process. The design follows the
 * Windows OpenGL runtime's installable client driver model: opengl32 reads
 * the name of the ICD DLL that the display driver registers and loads it
 * (Microsoft, "Loading an OpenGL Installable Client Driver",
 * https://learn.microsoft.com/en-us/windows-hardware/drivers/display/
 * loading-an-opengl-installable-client-driver), then calls it through a
 * table of its entry points; CiukiOS adapts it: the kernel's DRM QUERY
 * names the family (ciuki_drm_info.driver) instead of a registry value,
 * and the DLL name follows from the family (gl_module_dll). */
#define GL_MODULE_IMPLEMENTATION 1
#include "internal.h"
#if !defined(W32_HOST_MODEL) || defined(CIUKI_MESA_HOST)
#include "module.h"

struct gl_module {
    const char *name;
    void (*platform_initialize)(void);
    void (*platform_shutdown)(void);
    struct cm_context *(*create)(const struct cm_display *, struct cm_context *);
    void (*destroy)(struct cm_context *);
    int (*make_current)(struct cm_context *);
    int (*swap)(struct cm_context *);
    int (*finish)(struct cm_context *);
    int (*swap_control)(struct cm_context *);
    int (*set_swap_interval)(struct cm_context *, int);
    int (*wait_swap)(struct cm_context *);
    void *(*get_proc)(const char *);
    int (*share)(struct cm_context *, struct cm_context *);
    void (*error)(unsigned);
    void (*get_cost)(struct cm_context *, struct cm_cost *);
    struct cm_device *(*device_open)(cm_exchange, void *, const struct ciuki_w32_render3d_args *);
    struct cm_device *(*device_probe)(cm_exchange, void *, const struct ciuki_w32_render3d_args *);
    void (*device_close)(struct cm_device *);
    struct cm_context *(*device_context)(struct cm_device *, struct cm_context *, int, unsigned, unsigned);
    int (*device_present)(struct cm_device *);
    int (*device_present_plane)(struct cm_device *, unsigned);
    int (*device_present_window)(struct cm_device *, unsigned, unsigned[4]);
    int (*device_lease_gamma)(const struct cm_device *);
    int (*device_window_present)(const struct cm_device *);
    int (*device_follow)(struct cm_device *, const struct ciuki_w32_render3d_args *);
    void (*device_state)(const struct cm_device *, struct cm_device_status *);
    int (*device_can_follow)(const struct cm_device *);
};

/* The boundary every module exports, in struct gl_module order after name. */
static const char *const exports[] = {
    "cm_platform_initialize", "cm_platform_shutdown", "cm_create", "cm_destroy", "cm_make_current", "cm_swap",
    "cm_finish", "cm_swap_control", "cm_set_swap_interval", "cm_wait_swap", "cm_get_proc", "cm_share", "cm_error",
    "cm_get_cost", "cm_device_open", "cm_device_probe", "cm_device_close", "cm_device_context", "cm_device_present",
    "cm_device_present_plane", "cm_device_present_window", "cm_device_lease_gamma", "cm_device_window_present",
    "cm_device_follow", "cm_device_state", "cm_device_can_follow",
};
_Static_assert(sizeof(struct gl_module) == sizeof(void *) * (1 + sizeof(exports) / sizeof(exports[0])),
               "one function pointer per exported name");

static const struct gl_module classic = {
    "classic", cm_platform_initialize, cm_platform_shutdown, cm_create, cm_destroy, cm_make_current, cm_swap,
    cm_finish, cm_swap_control, cm_set_swap_interval, cm_wait_swap, cm_get_proc, cm_share, cm_error, cm_get_cost,
    cm_device_open, cm_device_probe, cm_device_close, cm_device_context, cm_device_present, cm_device_present_plane,
    cm_device_present_window, cm_device_lease_gamma, cm_device_window_present, cm_device_follow, cm_device_state,
    cm_device_can_follow,
};

static const struct gl_module *selected;   /* NULL: nothing selected yet (classic answers) */
static uint32_t selected_family;
static struct gl_module loaded;             /* the Gallium DLL's table */
static uint32_t refused_logged;

const char *gl_module_dll(uint32_t family) {
    switch (family) {
    case GL_MODULE_FAMILY_R300: return "ciukigl-r300.dll";
    case GL_MODULE_FAMILY_NV30: return "ciukigl-nv30.dll";
    case GL_MODULE_FAMILY_SVGA: return "ciukigl-svga.dll";
    case GL_MODULE_FAMILY_I915: return "ciukigl-i915.dll";
    case GL_MODULE_FAMILY_SOFTPIPE: return "ciukigl-softpipe.dll";
    default: return 0;
    }
}

/* LoadLibraryA/GetProcAddress/FreeLibrary (host model: the test's hooks).
 * opengl32.dll imports only GetModuleHandleA and GetProcAddress from
 * kernel32 (scripts/win32/opengl32.py); the others are looked up through
 * them, as census.c looks up GetEnvironmentVariableA. */
#ifdef W32_HOST_MODEL
extern void *gl_test_module_load(const char *name) __attribute__((weak));
extern void *gl_test_module_symbol(void *module, const char *name) __attribute__((weak));
extern void gl_test_module_free(void *module) __attribute__((weak));
extern unsigned gl_test_module_option(char *value, unsigned bytes) __attribute__((weak));
extern uint64_t gl_test_total_phys(void) __attribute__((weak));
static void *load(const char *name) { return gl_test_module_load ? gl_test_module_load(name) : 0; }
static void *symbol(void *m, const char *name) { return gl_test_module_symbol ? gl_test_module_symbol(m, name) : 0; }
static void unload(void *m) { if (gl_test_module_free) gl_test_module_free(m); }
static unsigned option(char *value, unsigned bytes) { return gl_test_module_option ? gl_test_module_option(value, bytes) : 0; }
static uint64_t total_phys(void) { return gl_test_total_phys ? gl_test_total_phys() : 0; }
#else
extern void *W32API GetModuleHandleA(const char *);
extern void *W32API GetProcAddress(void *, const char *);
static void *kernel32(const char *name) {
    void *k = GetModuleHandleA("kernel32.dll");
    return k ? GetProcAddress(k, name) : 0;
}
static void *load(const char *name) {
    void *(W32API *f)(const char *) = (void *(W32API *)(const char *))kernel32("LoadLibraryA");
    return f ? f(name) : 0;
}
static void *symbol(void *m, const char *name) { return GetProcAddress(m, name); }
static void unload(void *m) {
    BOOL (W32API *f)(void *) = (BOOL (W32API *)(void *))kernel32("FreeLibrary");
    if (f) f(m);
}
static unsigned option(char *value, unsigned bytes) {
    DWORD (W32API *get)(const char *, char *, DWORD) =
        (DWORD (W32API *)(const char *, char *, DWORD))kernel32("GetEnvironmentVariableA");
    DWORD n = get ? get("CIUKI_GL_SOFTWARE", value, bytes) : 0;
    return n && n < bytes ? (unsigned)n : 0;
}
/* GlobalMemoryStatus dwTotalPhys (MEMORYSTATUS: dwLength, dwMemoryLoad,
 * dwTotalPhys, ... ; the Windows 98 record kernel32 fills). 0: unknown. */
static uint64_t total_phys(void) {
    struct { DWORD length, load, total_phys, avail_phys, total_page, avail_page, total_virt, avail_virt; } m = {0};
    void (W32API *f)(void *) = (void (W32API *)(void *))kernel32("GlobalMemoryStatus");
    if (!f) return 0;
    m.length = sizeof(m);
    f(&m);
    return m.total_phys;
}
#endif

static void refusal(uint32_t family, const char *dll, const char *why, const char *name) {
    if (refused_logged & (1u << (family & 31u)))
        return;
    refused_logged |= 1u << (family & 31u);
    char line[192];
    unsigned at = 0;
    const char *parts[] = {"[gl] module refused dll=", dll, " reason=", why, name ? " name=" : "", name ? name : "", "\n"};
    for (unsigned p = 0; p < sizeof(parts) / sizeof(parts[0]); p++)
        for (const char *s = parts[p]; *s && at < sizeof(line) - 2; s++)
            line[at++] = *s;
    line[at] = 0;
    gl_debug_write(line, at);
}

int gl_module_select(uint32_t family) {
    const char *dll = gl_module_dll(family);
    if (selected)
        return (dll ? selected == &loaded && selected_family == family : selected == &classic) ? 1 : -1;
    if (!dll) {
        selected = &classic;
        selected_family = family;
        return 1;
    }
    void *m = load(dll);
    if (!m) {
        refusal(family, dll, "load", 0);
        return 0;
    }
    struct gl_module table = {.name = dll};
    void **slot = (void **)&table.platform_initialize;
    for (unsigned i = 0; i < sizeof(exports) / sizeof(exports[0]); i++) {
        slot[i] = symbol(m, exports[i]);
        if (!slot[i]) {
            refusal(family, dll, "export", exports[i]);
            unload(m);
            return 0;
        }
    }
    loaded = table;
    selected = &loaded;
    selected_family = family;
    loaded.platform_initialize();
    return 1;
}

int gl_module_selected(void) { return selected != 0; }

const char *gl_module_name(void) { return (selected ? selected : &classic)->name; }

int gl_module_software_softpipe(void) {
    static int answer = -1;
    if (answer < 0) {
        char value[16] = {0};
        unsigned n = option(value, sizeof(value));
        static const char want[] = "softpipe";
        answer = n == sizeof(want) - 1;
        for (unsigned i = 0; answer && i < n; i++)
            answer = value[i] == want[i];
        /* Lead decision (fx-gpuplat round 5, gpu-platform-complete.md
         * 14.7): softpipe only on machines with 256 MB of physical RAM or
         * more; upstream softpipe commits its texture tile caches per
         * context (measured: about 57 MiB resident at the first context on
         * the host twin, 204 MB of heap committed in the i686 PE DLL). A
         * known total below GL_SOFTPIPE_MIN_PHYS keeps the fixed-function
         * provider, recorded once. */
        uint64_t phys = answer ? total_phys() : 0;
        if (phys && phys < GL_SOFTPIPE_MIN_PHYS) {
            answer = 0;
            refusal(GL_MODULE_FAMILY_SOFTPIPE, gl_module_dll(GL_MODULE_FAMILY_SOFTPIPE), "physical-ram", 0);
        }
    }
    return answer;
}

#define M (selected ? selected : &classic)
void gl_module_platform_initialize(void) { M->platform_initialize(); }
void gl_module_platform_shutdown(void) { M->platform_shutdown(); }
struct cm_context *gl_module_create(const struct cm_display *d, struct cm_context *s) { return M->create(d, s); }
void gl_module_destroy(struct cm_context *c) { M->destroy(c); }
int gl_module_make_current(struct cm_context *c) { return M->make_current(c); }
int gl_module_swap(struct cm_context *c) { return M->swap(c); }
int gl_module_finish(struct cm_context *c) { return M->finish(c); }
int gl_module_swap_control(struct cm_context *c) { return M->swap_control(c); }
int gl_module_set_swap_interval(struct cm_context *c, int i) { return M->set_swap_interval(c, i); }
int gl_module_wait_swap(struct cm_context *c) { return M->wait_swap(c); }
void *gl_module_get_proc(const char *n) { return M->get_proc(n); }
int gl_module_share(struct cm_context *a, struct cm_context *b) { return M->share(a, b); }
void gl_module_error(unsigned e) { M->error(e); }
void gl_module_get_cost(struct cm_context *c, struct cm_cost *out) { M->get_cost(c, out); }
struct cm_device *gl_module_device_open(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a) {
    return M->device_open(x, o, a);
}
struct cm_device *gl_module_device_probe(cm_exchange x, void *o, const struct ciuki_w32_render3d_args *a) {
    return M->device_probe(x, o, a);
}
void gl_module_device_close(struct cm_device *d) { M->device_close(d); }
struct cm_context *gl_module_device_context(struct cm_device *d, struct cm_context *s, int db, unsigned a, unsigned st) {
    return M->device_context(d, s, db, a, st);
}
int gl_module_device_present(struct cm_device *d) { return M->device_present(d); }
int gl_module_device_present_plane(struct cm_device *d, unsigned p) { return M->device_present_plane(d, p); }
int gl_module_device_present_window(struct cm_device *d, unsigned p, unsigned out[4]) {
    return M->device_present_window(d, p, out);
}
int gl_module_device_lease_gamma(const struct cm_device *d) { return M->device_lease_gamma(d); }
int gl_module_device_window_present(const struct cm_device *d) { return M->device_window_present(d); }
int gl_module_device_follow(struct cm_device *d, const struct ciuki_w32_render3d_args *a) { return M->device_follow(d, a); }
void gl_module_device_state(const struct cm_device *d, struct cm_device_status *s) { M->device_state(d, s); }
int gl_module_device_can_follow(const struct cm_device *d) { return M->device_can_follow(d); }
#undef M
#endif
