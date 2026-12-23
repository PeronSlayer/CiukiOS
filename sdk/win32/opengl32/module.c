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
    /* fx-gpuhist round 17: optional (cm_flipped), after the required boundary */
    int (*flipped)(struct cm_context *);
    int (*resize)(struct cm_context *, unsigned, unsigned);
};

/* The boundary every module exports, in struct gl_module order after name. */
static const char *const exports[] = {
    "cm_platform_initialize", "cm_platform_shutdown", "cm_create", "cm_destroy", "cm_make_current", "cm_swap",
    "cm_finish", "cm_swap_control", "cm_set_swap_interval", "cm_wait_swap", "cm_get_proc", "cm_share", "cm_error",
    "cm_get_cost", "cm_device_open", "cm_device_probe", "cm_device_close", "cm_device_context", "cm_device_present",
    "cm_device_present_plane", "cm_device_present_window", "cm_device_lease_gamma", "cm_device_window_present",
    "cm_device_follow", "cm_device_state", "cm_device_can_follow",
};
/* The optional export (not part of the all-or-nothing resolution). */
static const char optional_flipped[] = "cm_flipped";
_Static_assert(sizeof(struct gl_module) == sizeof(void *) * (3 + sizeof(exports) / sizeof(exports[0])),
               "one pointer per export, then optional flipped and resize");

static const struct gl_module classic = {
    "classic", cm_platform_initialize, cm_platform_shutdown, cm_create, cm_destroy, cm_make_current, cm_swap,
    cm_finish, cm_swap_control, cm_set_swap_interval, cm_wait_swap, cm_get_proc, cm_share, cm_error, cm_get_cost,
    cm_device_open, cm_device_probe, cm_device_close, cm_device_context, cm_device_present, cm_device_present_plane,
    cm_device_present_window, cm_device_lease_gamma, cm_device_window_present, cm_device_follow, cm_device_state,
    cm_device_can_follow, cm_flipped, cm_resize,
};

static const struct gl_module *selected;   /* NULL: nothing selected yet (classic answers) */
static uint32_t selected_family;
static struct gl_module loaded;             /* the Gallium DLL's table */
static uint32_t refused_logged;
/* fx-voodoo12 round 3: one module per adapter. The primary adapter's module
 * (selected: classic or a Gallium DLL, one per process as before) and the
 * 3D add-in board's module (board) live side by side; the boundary calls go
 * to the active slot, which mesa.c sets for the context it serves
 * (gl_module_use_board). The board's DLL stays loaded once a context of it
 * was created: the dispatch caches its entry points (mesa_dispatch.inc). */
static struct gl_module board;
static void *board_handle;
static uint32_t board_device;
static unsigned board_active, board_created;

const char *gl_module_dll(uint32_t family) {
    switch (family) {
    case GL_MODULE_FAMILY_R300: return "ciukigl-r300.dll";
    case GL_MODULE_FAMILY_NV30: return "ciukigl-nv30.dll";
    case GL_MODULE_FAMILY_SVGA: return "ciukigl-svga.dll";
    case GL_MODULE_FAMILY_I915: return "ciukigl-i915.dll";
    case GL_MODULE_FAMILY_SOFTPIPE: return "ciukigl-softpipe.dll";
    case GL_MODULE_FAMILY_RIVA128: return "ciukigl-riva128.dll";
    case GL_MODULE_FAMILY_S3V: return "ciukigl-s3v.dll";
    case GL_MODULE_FAMILY_TRIDENT: return "ciukigl-trident.dll";
    case GL_MODULE_FAMILY_I740: return "ciukigl-i740.dll";
    case GL_MODULE_FAMILY_SIS315: return "ciukigl-sis315.dll";
    case GL_MODULE_FAMILY_CHROME9: return "ciukigl-chrome9.dll";   /* fx-chromeh6 part 4 */
    default: return 0;
    }
}

int gl_module_family_555(uint32_t family) { return family == GL_MODULE_FAMILY_RIVA128 || family == GL_MODULE_FAMILY_S3V; }
int gl_module_presents_planes(uint32_t family) { return family == GL_MODULE_FAMILY_RIVA128; } /* fx-d3d89 round 3 */
int gl_module_window16(uint32_t family) {
    return gl_module_family_555(family) || family == GL_MODULE_FAMILY_SAVAGE ||
           /* round 24: the classic DRI1 owners; round 25: SiS 300 and Unichrome included (their 3D owners qualify
            * on 16 bpp R5G6B5 desktops, as upstream Mesa 7.11.2 builds their 16-bit visuals) */
           (family >= GL_MODULE_FAMILY_MGA && family <= GL_MODULE_FAMILY_NOUVEAU) ||
           (family >= GL_MODULE_FAMILY_R300 && family <= GL_MODULE_FAMILY_I915) ||       /* round 24: linuxdrm adapter */
           family == GL_MODULE_FAMILY_I915_CLASSIC ||                                     /* round 25: gen2, same adapter */
           family == GL_MODULE_FAMILY_RADEON_KMS ||
           /* fx-tridentxp round 8: the Trident owner presents windows (trident_3d_drm.c tri_present_window) and its
            * 16-bit buffers are R5G6B5; round 9: on a 5:5:5 desktop too, the kernel converts the presented boxes
            * (drm.c drm_present_convert, fx-gpuhist round 25) */
           family == GL_MODULE_FAMILY_TRIDENT ||
           /* fx-i740win: the Intel740 owner presents windows (i740_3d_drm.c window_present: private planes of the
            * window's size copied into its boxes by the 2D blitter); its planes are R5G6B5, the only 16-bit format
            * its 3D session takes (owner.c gl3d_scanout: an R5G6B5 desktop) */
           family == GL_MODULE_FAMILY_I740 ||
           /* fx-sis315win: the SiS 315/330 session presents windows (sis315_3d_gl.c present_window, the 2D engine's
            * copy of the window's private plane) and renders 16-bit colour as R5G6B5 (sisgl.dll's 16 bpp colour
            * control, docs/design/sis315-3d-commands.md 6.2), the only 16 bpp mode the SiS provider sets
            * (engine.c sis_mode_supported) */
           family == GL_MODULE_FAMILY_SIS315;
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
extern unsigned gl_test_module_env(const char *name, char *value, unsigned bytes) __attribute__((weak));
extern unsigned gl_test_module_registry(const char *path, const char *name, char *value, unsigned bytes)
    __attribute__((weak));
static void *load(const char *name) { return gl_test_module_load ? gl_test_module_load(name) : 0; }
static void *symbol(void *m, const char *name) { return gl_test_module_symbol ? gl_test_module_symbol(m, name) : 0; }
static void unload(void *m) { if (gl_test_module_free) gl_test_module_free(m); }
static unsigned option(char *value, unsigned bytes) { return gl_test_module_option ? gl_test_module_option(value, bytes) : 0; }
static unsigned environment(const char *name, char *value, unsigned bytes) {
    return gl_test_module_env ? gl_test_module_env(name, value, bytes) : 0;
}
static unsigned registry(const char *path, const char *name, char *value, unsigned bytes) {
    return gl_test_module_registry ? gl_test_module_registry(path, name, value, bytes) : 0;
}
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
static unsigned environment(const char *name, char *value, unsigned bytes) {
    DWORD (W32API *get)(const char *, char *, DWORD) =
        (DWORD (W32API *)(const char *, char *, DWORD))kernel32("GetEnvironmentVariableA");
    DWORD n = get ? get(name, value, bytes) : 0;
    return n && n < bytes ? (unsigned)n : 0;
}
static unsigned option(char *value, unsigned bytes) { return environment("CIUKI_GL_SOFTWARE", value, bytes); }
/* A REG_SZ value (or a REG_DWORD, as its decimal string) of a key under
 * HKEY_LOCAL_MACHINE, as Glide's sst1InitGetenv reads the 3dfx control
 * panel's entries (Glide3x cvg/init/parse.c GetRegistryKey: RegOpenKey,
 * RegQueryValueEx, REG_DWORD printed with "%lu"). advapi32.dll is reached
 * through LoadLibraryA/GetProcAddress, as the module DLLs are. fx-voodoo12
 * round 4: the board's module reads every Glide setting through this
 * reader (gl_module_registry; Glide3x cvg's _GlideInitEnvironment alone
 * asks for some thirty names, each in two keys), so advapi32 and its three
 * entry points are resolved once and kept for the process, as the static
 * advapi32 import of 3dfx's own Glide DLLs keeps it. */
static unsigned registry(const char *path, const char *name, char *value, unsigned bytes) {
    typedef int32_t (W32API *open_fn)(uint32_t, const char *, uint32_t, uint32_t, uint32_t *);
    typedef int32_t (W32API *query_fn)(uint32_t, const char *, void *, uint32_t *, uint8_t *, uint32_t *);
    typedef int32_t (W32API *close_fn)(uint32_t);
    static open_fn reg_open;
    static query_fn reg_query;
    static close_fn reg_close;
    static int resolved;
    if (!resolved) {
        void *advapi = load("advapi32.dll");
        open_fn o = advapi ? (open_fn)symbol(advapi, "RegOpenKeyExA") : 0;
        query_fn q = advapi ? (query_fn)symbol(advapi, "RegQueryValueExA") : 0;
        close_fn c = advapi ? (close_fn)symbol(advapi, "RegCloseKey") : 0;
        if (o && q && c) {
            reg_open = o; reg_query = q; reg_close = c;
        } else if (advapi) {
            unload(advapi);
        }
        resolved = 1;              /* a missing advapi32 is not asked for again */
    }
    if (!reg_open || !path || !name || !value || bytes < 12)
        return 0;
    uint32_t key = 0, type = 0, size = bytes - 1;
    unsigned n = 0;
    if (!reg_open(0x80000002u /* HKEY_LOCAL_MACHINE */, path, 0, 0x20019u /* KEY_READ */, &key)) {
        if (!reg_query(key, name, 0, &type, (uint8_t *)value, &size)) {
            if (type == 1u /* REG_SZ */ && size) {
                n = size < bytes ? (unsigned)size : bytes - 1;
                value[n] = 0;
                while (n && !value[n - 1]) n--;
            } else if (type == 4u /* REG_DWORD */ && size == 4) {
                uint32_t v; char digits[11]; unsigned count = 0;
                __builtin_memcpy(&v, value, 4);
                do { digits[count++] = (char)('0' + v % 10u); v /= 10u; } while (v);
                while (count) value[n++] = digits[--count];
                value[n] = 0;
            }
        }
        reg_close(key);
    }
    return n;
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

static int select_dll(uint32_t family, const char *dll) {
    if (selected)
        return (dll ? selected == &loaded && selected_family == family && !__builtin_strcmp(loaded.name, dll)
                    : selected == &classic) ? 1 : -1;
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
    table.flipped = (int (*)(struct cm_context *))symbol(m, optional_flipped);
    table.resize = (int (*)(struct cm_context *, unsigned, unsigned))symbol(m, "cm_resize");
    loaded = table;
    selected = &loaded;
    selected_family = family;
    loaded.platform_initialize();
    return 1;
}
/* The board's DLL into its own slot: the same all-or-nothing resolution. */
static int load_board(const char *dll) {
    void *m = load(dll);
    if (!m) {
        refusal(GL_MODULE_FAMILY_VOODOO, dll, "load", 0);
        return 0;
    }
    struct gl_module table = {.name = dll};
    void **slot = (void **)&table.platform_initialize;
    for (unsigned i = 0; i < sizeof(exports) / sizeof(exports[0]); i++) {
        slot[i] = symbol(m, exports[i]);
        if (!slot[i]) {
            refusal(GL_MODULE_FAMILY_VOODOO, dll, "export", exports[i]);
            unload(m);
            return 0;
        }
    }
    table.flipped = (int (*)(struct cm_context *))symbol(m, optional_flipped);
    table.resize = (int (*)(struct cm_context *, unsigned, unsigned))symbol(m, "cm_resize");
    board = table;
    board_handle = m;
    board.platform_initialize();
    return 1;
}

int gl_module_select(uint32_t family) { return select_dll(family, gl_module_dll(family)); }

/* fx-voodoo12 round 2 (docs/design/f7-family-3dfx-voodoo.md, fx-voodoo12
 * sections 4-5): the 3D add-in board's modules, one per Glide build. Glide3x
 * sst1 and cvg export the same names and fxMesa takes one Glide per process,
 * so the PCI device of the board names the DLL. */
const char *gl_module_voodoo_dll(uint32_t device) {
    switch (device) {
    case 0x0001u: return "ciukigl-voodoo1.dll";   /* Voodoo Graphics, Glide3x sst1 */
    case 0x0002u: return "ciukigl-voodoo2.dll";   /* Voodoo2, Glide3x cvg */
    default: return 0;
    }
}

/* fx-voodoo12 round 3: the board's module has its own slot (one module per
 * adapter), so it no longer takes the primary adapter's place: 1 loaded (or
 * already), 0 refused (load/export, recorded once; or an unknown device). */
int gl_module_select_voodoo(uint32_t device) {
    const char *dll = gl_module_voodoo_dll(device);
    if (!dll)
        return 0;
    if (board_handle)
        return board_device == device ? 1 : 0;
    if (!load_board(dll))
        return 0;
    board_device = device;
    return 1;
}

/* A context of the board's module now exists: the DLL stays for the
 * process (its entry points may be cached by the dispatch). */
void gl_module_voodoo_created(void) { board_created = 1; }

void gl_module_release_voodoo(void) {
    if (!board_handle || board_created)
        return;
    board_active = 0;
    board.platform_shutdown();
    unload(board_handle);
    board_handle = 0;
    board_device = 0;
}

int gl_module_voodoo_loaded(void) { return board_handle != 0; }
const char *gl_module_voodoo_name(void) { return board_handle ? board.name : 0; }
void gl_module_use_board(int on) { board_active = on && board_handle; }
int gl_module_board_active(void) { return board_active != 0; }
void *gl_module_voodoo_query_proc(void) {
    return board_handle ? board.get_proc("glCiukiVoodooQuery") : 0;
}

/* The 3D add-in board setting (module.h gl_module_voodoo_mode): the
 * environment first, then the 3dfx control panel's registry keys in Glide's
 * order (Glide3x cvg/init/parse.c:35-36 REGSTR_PATH_GLIDE, then
 * REGSTR_PATH_3DFXSW; sst1InitGetenv:1100-1125), then the default. Only the
 * first character counts, as in Mesa 6.2.1 drivers/x11/xm_api.c:1808-1877
 * ('d' disable, 'w'/'W' window) and drivers/glide/fxwgl.c:350. */
int gl_module_voodoo_mode(void) {
    static int answer;
    if (!answer) {
        char value[64] = {0};
        unsigned n = environment("MESA_GLX_FX", value, sizeof(value));
        if (!n) n = registry("Software\\3Dfx Interactive\\Voodoo2\\Glide", "MESA_GLX_FX", value, sizeof(value));
        if (!n) n = registry("Software\\3Dfx Interactive\\Voodoo2", "MESA_GLX_FX", value, sizeof(value));
        answer = !n ? GL_MODULE_VOODOO_FULLSCREEN :
                 value[0] == 'd' ? GL_MODULE_VOODOO_DISABLE :
                 value[0] == 'w' || value[0] == 'W' ? GL_MODULE_VOODOO_WINDOW : GL_MODULE_VOODOO_FULLSCREEN;
    }
    return answer;
}

/* fx-voodoo12 round 4 (module.h): the reader cm_display.registry carries
 * to the board's module; the same reader gl_module_voodoo_mode uses. */
unsigned gl_module_registry(const char *path, const char *name, char *value, unsigned bytes) {
    if (!path || !name || !value || !bytes)
        return 0;
    value[0] = 0;
    unsigned n = registry(path, name, value, bytes);
    if (n >= bytes) {              /* a host hook that ignored the bound */
        value[0] = 0;
        return 0;
    }
    return n;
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
        /* Owner decision 2026-11-25 14:35 (gpu-platform-complete.md 16.4):
         * no RAM floor, softpipe is always available, as upstream (the
         * round-5/6 physical-RAM refusal is gone). */
    }
    return answer;
}

#define M (board_active ? &board : selected ? selected : &classic)
void gl_module_platform_initialize(void) { M->platform_initialize(); }
/* Process shutdown (gl_mesa_shutdown): both adapters' modules. */
void gl_module_platform_shutdown(void) {
    if (board_handle) board.platform_shutdown();
    (selected ? selected : &classic)->platform_shutdown();
}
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
int gl_module_get_texture_stats(struct cm_context *c, struct cm_texture_stats *out) {
    return M == &classic && cm_get_texture_stats(c, out);
}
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
int gl_module_flipped(struct cm_context *c) { return M->flipped ? M->flipped(c) : 0; }
int gl_module_resize(struct cm_context *c, unsigned w, unsigned h) { return M->resize ? M->resize(c, w, h) : -95; }
#undef M
#endif
