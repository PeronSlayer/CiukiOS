/* SPDX-License-Identifier: MIT
 * fx-i740 round 7: a family whose GL is a separate module DLL (ciukigl-*.dll
 * behind the cm_* boundary: i740, SiS 315, Trident, ViRGE, Riva 128). The
 * production opengl32 selects the module from the family the kernel's DRM
 * QUERY names (sdk/win32/opengl32/module.c gl_module_dll, mesa.c preselect)
 * and loads it with LoadLibraryA/GetProcAddress; on the host those two are
 * the hooks below (module.c gl_test_module_load/symbol/free). The module
 * itself is the family's own host build packaged as one relocatable object
 * whose only global definitions are its cm_* boundary, each renamed
 * D3D_MODULE_SYMBOL(cm_name) (module_family.py), so it links beside the
 * classic Mesa 7.11.2 core that opengl32 always contains.
 *
 * The including boundary defines D3D_MODULE_DLL (the DLL name opengl32 asks
 * for) and D3D_MODULE_SYMBOL(name) (the renamed symbol). */
#ifndef D3D_MODULE_DLL
#error "D3D_MODULE_DLL: the module DLL name of the family"
#endif
#ifndef D3D_MODULE_SYMBOL
#error "D3D_MODULE_SYMBOL(name): the renamed cm_* boundary of the family's host module"
#endif
/* mesa.h renames the two calls opengl32's own units make directly
 * (cm_make_current, cm_get_proc); here they are the module's names. */
#undef cm_make_current
#undef cm_get_proc
/* The boundary, with the types sdk/mesa/ciuki_mesa.h and device.h declare
 * them with (device.h itself brings the kernel's errno names). */
typedef int (*module_exchange)(void *, struct ciuki_w32_render3d_args *, void *);
struct cm_device;
struct cm_device_status;
void D3D_MODULE_SYMBOL(cm_platform_initialize)(void);
void D3D_MODULE_SYMBOL(cm_platform_shutdown)(void);
struct cm_context *D3D_MODULE_SYMBOL(cm_create)(const struct cm_display *, struct cm_context *);
void D3D_MODULE_SYMBOL(cm_destroy)(struct cm_context *);
int D3D_MODULE_SYMBOL(cm_make_current)(struct cm_context *);
int D3D_MODULE_SYMBOL(cm_swap)(struct cm_context *);
int D3D_MODULE_SYMBOL(cm_finish)(struct cm_context *);
int D3D_MODULE_SYMBOL(cm_swap_control)(struct cm_context *);
int D3D_MODULE_SYMBOL(cm_set_swap_interval)(struct cm_context *, int);
int D3D_MODULE_SYMBOL(cm_wait_swap)(struct cm_context *);
void *D3D_MODULE_SYMBOL(cm_get_proc)(const char *);
int D3D_MODULE_SYMBOL(cm_share)(struct cm_context *, struct cm_context *);
void D3D_MODULE_SYMBOL(cm_error)(unsigned);
void D3D_MODULE_SYMBOL(cm_get_cost)(struct cm_context *, struct cm_cost *);
struct cm_device *D3D_MODULE_SYMBOL(cm_device_open)(module_exchange, void *, const struct ciuki_w32_render3d_args *);
struct cm_device *D3D_MODULE_SYMBOL(cm_device_probe)(module_exchange, void *, const struct ciuki_w32_render3d_args *);
void D3D_MODULE_SYMBOL(cm_device_close)(struct cm_device *);
struct cm_context *D3D_MODULE_SYMBOL(cm_device_context)(struct cm_device *, struct cm_context *, int, unsigned, unsigned);
int D3D_MODULE_SYMBOL(cm_device_present)(struct cm_device *);
int D3D_MODULE_SYMBOL(cm_device_present_plane)(struct cm_device *, unsigned);
int D3D_MODULE_SYMBOL(cm_device_present_window)(struct cm_device *, unsigned, unsigned[4]);
int D3D_MODULE_SYMBOL(cm_device_lease_gamma)(const struct cm_device *);
int D3D_MODULE_SYMBOL(cm_device_window_present)(const struct cm_device *);
int D3D_MODULE_SYMBOL(cm_device_follow)(struct cm_device *, const struct ciuki_w32_render3d_args *);
void D3D_MODULE_SYMBOL(cm_device_state)(const struct cm_device *, struct cm_device_status *);
int D3D_MODULE_SYMBOL(cm_device_can_follow)(const struct cm_device *);

static const struct { const char *name; void *function; } module_exports[] = {
#define M(name) {#name, (void *)D3D_MODULE_SYMBOL(name)}
    M(cm_platform_initialize), M(cm_platform_shutdown), M(cm_create), M(cm_destroy), M(cm_make_current),
    M(cm_swap), M(cm_finish), M(cm_swap_control), M(cm_set_swap_interval), M(cm_wait_swap), M(cm_get_proc),
    M(cm_share), M(cm_error), M(cm_get_cost), M(cm_device_open), M(cm_device_probe), M(cm_device_close),
    M(cm_device_context), M(cm_device_present), M(cm_device_present_plane), M(cm_device_present_window),
    M(cm_device_lease_gamma), M(cm_device_window_present), M(cm_device_follow), M(cm_device_state),
    M(cm_device_can_follow),
#undef M
};
/* What opengl32 asked for: one load of the family's DLL per process (module.c
 * select_dll keeps it), every name resolved, nothing else loaded. */
static struct { unsigned loads, refused, resolved, frees; } module_calls;
static char module_handle;
void *gl_test_module_load(const char *name)
{
    if (strcmp(name, D3D_MODULE_DLL)) { module_calls.refused++; return 0; }
    module_calls.loads++;
    return &module_handle;
}
void *gl_test_module_symbol(void *m, const char *name)
{
    assert(m == &module_handle);
    for (unsigned i = 0; i < sizeof(module_exports) / sizeof(*module_exports); i++)
        if (!strcmp(name, module_exports[i].name)) { module_calls.resolved++; return module_exports[i].function; }
    return 0;
}
void gl_test_module_free(void *m) { assert(m == &module_handle); module_calls.frees++; }
/* The module serves the GL: opengl32 loaded it (and nothing else) and resolved
 * the whole boundary, at most once per process. */
static void module_check_loaded(void)
{
    extern const char *gl_module_name(void);
    assert(module_calls.loads == 1 && !module_calls.refused && !module_calls.frees);
    assert(module_calls.resolved == sizeof(module_exports) / sizeof(*module_exports));
    assert(!strcmp(gl_module_name(), D3D_MODULE_DLL));
}
