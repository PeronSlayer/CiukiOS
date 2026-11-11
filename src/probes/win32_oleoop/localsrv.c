/* fx-bc-oleoop: out-of-process OLE (CLSCTX_LOCAL_SERVER) round trip, one
 * authored PE in two roles.
 *
 * Client (no arguments): registers HKCR\CLSID\{clsid}\LocalServer32 as its
 * own path, joins the multithreaded apartment and calls
 *   1. CoGetClassObject(CLSCTX_LOCAL_SERVER, IID_IClassFactory): combase
 *      asks RPCSS (started from C:\WINDOWS\SYSTEM\RPCSS.EXE on demand),
 *      starts "<path> -Embedding", waits for the class registration and
 *      unmarshals the IServiceProvider of the server (ACTXPRXY proxy);
 *   2. IClassFactory::LockServer(TRUE/FALSE) through the ole32 proxy;
 *   3. IClassFactory::CreateInstance(IID_IUnknown), then QueryInterface for
 *      IClassFactory on the new object (IRemUnknown::RemQueryInterface);
 *   4. the releases, after which the server leaves.
 * Server ("-Embedding", as COM starts LocalServer32 servers):
 *   CoRegisterClassObject(CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE), serves
 *   calls on RPC threads (MTA) until its objects and locks are gone, then
 *   CoRevokeClassObject and exit 0.
 * Each step is one OutputDebugStringA line, "OLEOOP <role> <step> hr=0x...",
 * and the client exits with 0 only when every step passed.
 * Sources: Microsoft "LocalServer32", "CoRegisterClassObject",
 * "CoGetClassObject", "Out-of-process server" documentation; Wine 10.0
 * dlls/combase/rpc.c (create_server: " -Embedding").
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdint.h>
typedef int32_t HRESULT;
typedef uint32_t DWORD, ULONG;
typedef int32_t BOOL, LONG;
typedef uint16_t WCHAR;
typedef void *HANDLE, *HKEY;
typedef struct { uint32_t d1; uint16_t d2, d3; uint8_t d4[8]; } GUID;
#define WINAPI __attribute__((stdcall))
#define S_OK 0
#define E_NOINTERFACE ((HRESULT)0x80004002)
#define CLASS_E_NOAGGREGATION ((HRESULT)0x80040110)
#define CLSCTX_LOCAL_SERVER 4u
#define REGCLS_MULTIPLEUSE 1u
#define COINIT_MULTITHREADED 0u
#define HKEY_CLASSES_ROOT ((HKEY)(uintptr_t)0x80000000u)
#define REG_SZ 1u

__declspec(dllimport) HRESULT WINAPI CoInitializeEx(void *, DWORD);
__declspec(dllimport) void WINAPI CoUninitialize(void);
__declspec(dllimport) HRESULT WINAPI CoGetClassObject(const GUID *, DWORD, void *, const GUID *, void **);
__declspec(dllimport) HRESULT WINAPI CoRegisterClassObject(const GUID *, void *, DWORD, DWORD, DWORD *);
__declspec(dllimport) HRESULT WINAPI CoRevokeClassObject(DWORD);
__declspec(dllimport) LONG WINAPI RegCreateKeyA(HKEY, const char *, HKEY *);
__declspec(dllimport) LONG WINAPI RegSetValueExA(HKEY, const char *, DWORD, DWORD, const void *, DWORD);
__declspec(dllimport) LONG WINAPI RegCloseKey(HKEY);
__declspec(dllimport) void WINAPI OutputDebugStringA(const char *);
__declspec(dllimport) DWORD WINAPI GetModuleFileNameA(HANDLE, char *, DWORD);
__declspec(dllimport) char *WINAPI GetCommandLineA(void);
__declspec(dllimport) HANDLE WINAPI CreateEventA(void *, BOOL, BOOL, const char *);
__declspec(dllimport) BOOL WINAPI SetEvent(HANDLE);
__declspec(dllimport) DWORD WINAPI WaitForSingleObject(HANDLE, DWORD);
__declspec(dllimport) void WINAPI ExitProcess(DWORD);

/* {6A1F4E52-0C7B-4C3D-9E8A-C1D0E5F00B1E}: CiukiOS fixture class. */
static const GUID CLSID_OleoopFixture = {0x6a1f4e52, 0x0c7b, 0x4c3d, {0x9e, 0x8a, 0xc1, 0xd0, 0xe5, 0xf0, 0x0b, 0x1e}};
static const char CLSID_KEY[] = "CLSID\\{6A1F4E52-0C7B-4C3D-9E8A-C1D0E5F00B1E}\\LocalServer32";
static const GUID IID_IUnknown = {0x00000000, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static const GUID IID_IClassFactory = {0x00000001, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};

typedef struct IClassFactory IClassFactory;
struct factory_vtbl {
    HRESULT(WINAPI *QueryInterface)(IClassFactory *, const GUID *, void **);
    ULONG(WINAPI *AddRef)(IClassFactory *);
    ULONG(WINAPI *Release)(IClassFactory *);
    HRESULT(WINAPI *CreateInstance)(IClassFactory *, void *, const GUID *, void **);
    HRESULT(WINAPI *LockServer)(IClassFactory *, BOOL);
};
struct IClassFactory { const struct factory_vtbl *vtbl; };

static int same(const GUID *a, const GUID *b) {
    const uint8_t *x = (const uint8_t *)a, *y = (const uint8_t *)b;
    for (unsigned i = 0; i < sizeof(GUID); i++)
        if (x[i] != y[i]) return 0;
    return 1;
}
static void report(const char *role, const char *step, HRESULT hr) {
    char line[96], *p = line;
    for (const char *s = "OLEOOP "; *s;) *p++ = *s++;
    for (const char *s = role; *s;) *p++ = *s++;
    *p++ = ' ';
    for (const char *s = step; *s;) *p++ = *s++;
    for (const char *s = " hr=0x"; *s;) *p++ = *s++;
    for (int shift = 28; shift >= 0; shift -= 4) *p++ = "0123456789abcdef"[((uint32_t)hr >> shift) & 15];
    *p++ = '\n';
    *p = 0;
    OutputDebugStringA(line);
}

/* --- server: the class object and the objects it creates ---------------- */
static volatile LONG live, locks;
static HANDLE done;
struct object { IClassFactory iface; volatile LONG refs; };
static struct object objects[8];
static volatile LONG next_object;
static void maybe_done(void) {
    if (!__atomic_load_n(&live, __ATOMIC_SEQ_CST) && !__atomic_load_n(&locks, __ATOMIC_SEQ_CST)) SetEvent(done);
}
static HRESULT WINAPI f_query(IClassFactory *self, const GUID *iid, void **out) {
    if (same(iid, &IID_IUnknown) || same(iid, &IID_IClassFactory)) {
        *out = self;
        self->vtbl->AddRef(self);
        return S_OK;
    }
    *out = 0;
    return E_NOINTERFACE;
}
static ULONG WINAPI f_addref(IClassFactory *self) {
    struct object *o = (struct object *)self;
    if (__atomic_add_fetch(&o->refs, 1, __ATOMIC_SEQ_CST) == 1 && o != objects) __atomic_add_fetch(&live, 1, __ATOMIC_SEQ_CST);
    return (ULONG)o->refs;
}
static ULONG WINAPI f_release(IClassFactory *self) {
    struct object *o = (struct object *)self;
    LONG r = __atomic_sub_fetch(&o->refs, 1, __ATOMIC_SEQ_CST);
    if (!r && o != objects) {
        __atomic_sub_fetch(&live, 1, __ATOMIC_SEQ_CST);
        maybe_done();
    }
    return (ULONG)r;
}
static HRESULT WINAPI f_create(IClassFactory *self, void *outer, const GUID *iid, void **out);
static HRESULT WINAPI f_lock(IClassFactory *self, BOOL lock) {
    (void)self;
    if (lock) __atomic_add_fetch(&locks, 1, __ATOMIC_SEQ_CST);
    else if (__atomic_sub_fetch(&locks, 1, __ATOMIC_SEQ_CST) == 0) maybe_done();
    report("server", lock ? "lock" : "unlock", S_OK);
    return S_OK;
}
static const struct factory_vtbl factory_vtbl = {f_query, f_addref, f_release, f_create, f_lock};
static HRESULT WINAPI f_create(IClassFactory *self, void *outer, const GUID *iid, void **out) {
    (void)self;
    *out = 0;
    if (outer) return CLASS_E_NOAGGREGATION;
    LONG i = __atomic_add_fetch(&next_object, 1, __ATOMIC_SEQ_CST);
    if (i >= 8) return (HRESULT)0x8007000e;   /* E_OUTOFMEMORY */
    objects[i].iface.vtbl = &factory_vtbl;
    HRESULT hr = f_query(&objects[i].iface, iid, out);
    report("server", "create", hr);
    return hr;
}
static DWORD server(void) {
    DWORD cookie = 0;
    done = CreateEventA(0, 1, 0, 0);
    objects[0].iface.vtbl = &factory_vtbl;
    objects[0].refs = 1;
    HRESULT hr = CoInitializeEx(0, COINIT_MULTITHREADED);
    report("server", "init", hr);
    if (hr < 0) return 1;
    hr = CoRegisterClassObject(&CLSID_OleoopFixture, &objects[0].iface, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &cookie);
    report("server", "register", hr);
    if (hr < 0) return 2;
    /* The client's objects come and go; leave when none remain (60 s bound). */
    WaitForSingleObject(done, 60000);
    hr = CoRevokeClassObject(cookie);
    report("server", "revoke", hr);
    CoUninitialize();
    return hr < 0 ? 3 : 0;
}

/* --- client --------------------------------------------------------------- */
static DWORD client(void) {
    char path[300];
    DWORD n = GetModuleFileNameA(0, path, sizeof(path));
    HKEY key;
    if (!n || n >= sizeof(path) || RegCreateKeyA(HKEY_CLASSES_ROOT, CLSID_KEY, &key)) return 10;
    LONG r = RegSetValueExA(key, 0, 0, REG_SZ, path, n + 1);
    RegCloseKey(key);
    report("client", "registered", r);
    if (r) return 11;
    HRESULT hr = CoInitializeEx(0, COINIT_MULTITHREADED);
    report("client", "init", hr);
    if (hr < 0) return 12;
    IClassFactory *factory = 0, *made = 0, *again = 0;
    DWORD failed = 0;
    hr = CoGetClassObject(&CLSID_OleoopFixture, CLSCTX_LOCAL_SERVER, 0, &IID_IClassFactory, (void **)&factory);
    report("client", "getclassobject", hr);
    if (hr < 0 || !factory) { CoUninitialize(); return 13; }
    hr = factory->vtbl->LockServer(factory, 1);
    report("client", "lock", hr);
    failed |= hr < 0;
    hr = factory->vtbl->CreateInstance(factory, 0, &IID_IUnknown, (void **)&made);
    report("client", "createinstance", hr);
    failed |= hr < 0 || !made;
    if (made) {
        hr = made->vtbl->QueryInterface(made, &IID_IClassFactory, (void **)&again);
        report("client", "queryinterface", hr);
        failed |= hr < 0 || !again;
        if (again) again->vtbl->Release(again);
        made->vtbl->Release(made);
    }
    hr = factory->vtbl->LockServer(factory, 0);
    report("client", "unlock", hr);
    failed |= hr < 0;
    factory->vtbl->Release(factory);
    CoUninitialize();
    report("client", failed ? "FAIL" : "PASS", failed ? (HRESULT)0x80004005 : S_OK);
    return failed ? 14 : 0;
}

static int embedding(const char *line) {
    for (const char *p = line; *p; p++)
        if ((p[0] == '-' || p[0] == '/') && (p[1] | 32) == 'e' && (p[2] | 32) == 'm' && (p[3] | 32) == 'b' &&
            (p[4] | 32) == 'e' && (p[5] | 32) == 'd' && (p[6] | 32) == 'd' && (p[7] | 32) == 'i' &&
            (p[8] | 32) == 'n' && (p[9] | 32) == 'g')
            return 1;
    return 0;
}
void WINAPI entry(void) {
    ExitProcess(embedding(GetCommandLineA()) ? server() : client());
}
