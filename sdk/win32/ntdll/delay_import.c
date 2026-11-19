/* fx-hlplay-gl: delay-load thunks for shim-redirected static imports.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Under the importer-scoped ddraw-wined3d shim (SHIMS.INI
 * `ddraw-wined3d@1(hw.dll)`) a module's static ddraw.dll imports bind to
 * Wine's DirectDraw, stored as the builtin wineddraw.dll. Binding it at load
 * time maps and initializes wineddraw.dll, wined3d.dll and their own static
 * imports (opengl32.dll among them) in every session of that module, also
 * when the program renders with OpenGL and never creates a DirectDraw object
 * (Half-Life's hw.dll calls DirectDrawCreate only from its Direct3D
 * initialization). The loader instead stores these thunks in the importer's
 * IAT; the first call loads the module through the ordinary loader
 * transaction (LoadLibrary semantics: imports, TLS, DllMain under the loader
 * lock), resolves the export (GetProcAddress semantics) and forwards the
 * call. Later calls go straight to the cached target.
 *
 * Sources: Microsoft, "Linker support for delay-loaded DLLs" and
 * "Understand the delay load helper function" (Microsoft Learn, C++ build
 * reference): the import is resolved by a helper on its first call through
 * LoadLibrary and GetProcAddress, the DLL stays loaded afterwards. Exports
 * and signatures: Wine 9.0 dlls/ddraw/ddraw.spec and dlls/ddraw/main.c
 * (DirectDrawCreate(ptr ptr ptr), DirectDrawCreateEx(ptr ptr ptr ptr),
 * DirectDrawCreateClipper(long ptr ptr), DirectDrawEnumerateA/W(ptr ptr),
 * DirectDrawEnumerateExA/W(ptr ptr long), GetSurfaceFromDC(ptr ptr ptr),
 * DllGetClassObject(ptr ptr ptr), DllCanUnloadNow()). Any other import of
 * the module (by ordinal or another name) gets no thunk, and the loader binds
 * the whole descriptor at load time as before.
 *
 * Failure: the module or the export cannot be loaded. Windows 98 has no such
 * case (ddraw.dll is a system file); the thunk returns DDERR_GENERIC
 * (E_FAIL, a documented DirectDrawCreate/Enumerate result) so the program's
 * Direct3D initialization fails and refuses the renderer, instead of a
 * process-start failure for every renderer. Records: `[win32] load
 * check=delay-load:<export> module=wineddraw.dll` on the first resolution,
 * `delay-load-failed:<export>` when it fails (each export once). */
#include <w32/ldr.h>

#define DELAY_EXPORTS(X)                                                                 \
    X(0, DirectDrawCreate, 3, (void *a, void *b, void *c), (a, b, c))                     \
    X(1, DirectDrawCreateEx, 4, (void *a, void *b, void *c, void *d), (a, b, c, d))       \
    X(2, DirectDrawCreateClipper, 3, (ULONG a, void *b, void *c), (a, b, c))              \
    X(3, DirectDrawEnumerateA, 2, (void *a, void *b), (a, b))                             \
    X(4, DirectDrawEnumerateW, 2, (void *a, void *b), (a, b))                             \
    X(5, DirectDrawEnumerateExA, 3, (void *a, void *b, ULONG c), (a, b, c))               \
    X(6, DirectDrawEnumerateExW, 3, (void *a, void *b, ULONG c), (a, b, c))               \
    X(7, GetSurfaceFromDC, 3, (void *a, void *b, void *c), (a, b, c))                     \
    X(8, DllGetClassObject, 3, (void *a, void *b, void *c), (a, b, c))
#define DELAY_COUNT 10u /* the nine above and DllCanUnloadNow */
#define DELAY_CAN_UNLOAD 9u
#define DELAY_FAILED ((LONG)0x80004005) /* DDERR_GENERIC (E_FAIL) */
#define DELAY_MODULE "wineddraw.dll"

static const char *const delay_names[DELAY_COUNT] = {
#define NAME(i, n, args, params, pass) [i] = #n,
    DELAY_EXPORTS(NAME)
#undef NAME
    [DELAY_CAN_UNLOAD] = "DllCanUnloadNow"};
static struct w32_loader *delay_loader;
static void *delay_targets[DELAY_COUNT];
static uint8_t delay_failed[DELAY_COUNT];

/* The thunk index of MODULE!SYMBOL, or DELAY_COUNT when there is none. */
unsigned w32_delay_index(const char *module, const char *symbol) {
    if (!module || !symbol || w32_stricmp(module, DELAY_MODULE))
        return DELAY_COUNT;
    for (unsigned i = 0; i < DELAY_COUNT; i++)
        if (!w32_strcmp(delay_names[i], symbol))
            return i;
    return DELAY_COUNT;
}
/* The real export behind thunk INDEX: loads the module on first use. */
void *w32_delay_target(struct w32_loader *l, unsigned index) {
    if (index >= DELAY_COUNT)
        return 0;
    void *target = __atomic_load_n(&delay_targets[index], __ATOMIC_ACQUIRE);
    if (target || !l || RtlEnterCriticalSection(&l->lock))
        return target;
    target = delay_targets[index];
    if (!target) {
        struct w32_error saved = l->error;
        struct w32_module *m = w32_ldr_module(l, DELAY_MODULE);
        /* One reference for all thunks; like a delay-loaded DLL it stays
         * loaded for the life of the process. */
        if (!m && !w32_ldr_load(l, DELAY_MODULE, 0, &m))
            m = 0;
        if (m)
            target = w32_ldr_proc(l, m, delay_names[index], 0, 0xffffffffu);
        char detail[48] = "delay-load:";
        ULONG n = w32_strlen(detail);
        if (!target) {
            w32_copy_string(detail, sizeof(detail), "delay-load-failed:");
            n = w32_strlen(detail);
        }
        w32_copy_string(detail + n, sizeof(detail) - n, delay_names[index]);
        if (target || !delay_failed[index])
            w32_diag("load", DELAY_MODULE, detail);
        if (!target)
            delay_failed[index] = 1;
        else
            __atomic_store_n(&delay_targets[index], target, __ATOMIC_RELEASE);
        l->error = saved;
    }
    RtlLeaveCriticalSection(&l->lock);
    return target;
}

#define THUNK(i, n, args, params, pass)                                       \
    static LONG W32API delay_##n params {                                     \
        LONG(W32API *f) params = w32_delay_target(delay_loader, i);           \
        return f ? f pass : DELAY_FAILED;                                     \
    }
DELAY_EXPORTS(THUNK)
#undef THUNK
static LONG W32API delay_DllCanUnloadNow(void) {
    LONG(W32API *f)(void) = w32_delay_target(delay_loader, DELAY_CAN_UNLOAD);
    return f ? f() : 1; /* S_FALSE: keep it */
}
static void *const delay_thunks[DELAY_COUNT] = {
#define ENTRY(i, n, args, params, pass) [i] = (void *)delay_##n,
    DELAY_EXPORTS(ENTRY)
#undef ENTRY
    [DELAY_CAN_UNLOAD] = (void *)delay_DllCanUnloadNow};

/* Loader hook (struct w32_loader.delay_import), under the loader lock. */
void *w32_delay_import(struct w32_loader *l, const char *module, const char *symbol) {
    unsigned index = w32_delay_index(module, symbol);
    if (index >= DELAY_COUNT)
        return 0;
    delay_loader = l;
    return delay_thunks[index];
}
