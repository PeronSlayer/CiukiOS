/* fx-oopcom: out-of-process COM scenarios, one authored PE in every role.
 *
 * The client (no arguments, a single-threaded apartment like an installer's
 * Setup.exe) runs, in order:
 *   regserver   "<self> /RegServer": the server registers its LocalServer32
 *               classes and builds, saves and registers a type library
 *               (CreateTypeLib2, LoadTypeLibEx REGKIND_REGISTER) describing
 *               IOopTest, an [oleautomation] IUnknown interface: RegisterTypeLib
 *               maps it to the typelib marshaller (PSOAInterface), as
 *               InstallShield's IKernel /REGSERVER does for its ctor.dll library;
 *   sta         CoCreateInstance(CLSCTX_LOCAL_SERVER) of a class served by a
 *               single-threaded apartment with a message loop (REGCLS_MULTIPLEUSE,
 *               the IKernel model); IOopTest calls through the typelib
 *               marshaller (LONG, [out,retval], BSTR), IDispatch through OLEAUT32's
 *               PSDispatch proxy (GetIDsOfNames, Invoke, VARIANT), IServiceProvider
 *               through ACTXPRXY's MIDL proxy/stub DLL returning an interface,
 *               IUnknown QueryInterface (IRemUnknown);
 *   client2     a second client process (multithreaded apartment) activates the
 *               same class while the first still holds its object: one server
 *               (REGCLS_MULTIPLEUSE), the same server process id;
 *   single      two activations of a REGCLS_SINGLEUSE class: two servers;
 *   remote      CoCreateInstanceEx(CLSCTX_REMOTE_SERVER, COSERVERINFO "OTHERPC"):
 *               no DCOM network activation (Windows 98 default; Wine 10.0
 *               returns REGDB_E_CLASSNOTREG), no server started;
 *   crash       the server process ends inside a call: the call and the next
 *               one fail, the client does not wait forever;
 *   quit        the server exits without registering: E_NOINTERFACE at once;
 *   silent      the server never registers: E_NOINTERFACE after Wine's 30
 *               one-second tries (rpc_get_local_class_object), not a hang;
 *   orphan      fx-comclean: a client process that ends while it holds
 *               references (an object and its IDispatch) of a single-threaded
 *               apartment server with a message loop (the IKernel model):
 *               orphan-killed  the holder is ended by TerminateProcess;
 *               orphan-exit    the holder calls ExitProcess without Release
 *                              or CoUninitialize (a client that ends
 *                              without its own cleanup);
 *                              in both the server's last Release runs, it
 *                              revokes and leaves within the bound;
 *               orphan-stays   this client holds an object of the same
 *                              server while a second holder is killed: the
 *                              server stays and serves this client;
 *               orphan-shared  the server leaves after this client's own
 *                              release (the dead holder's references were
 *                              released);
 *               orphan-share-killed  this client marshals its own proxy
 *                              (CoMarshalInterface, MSHLFLAGS_NORMAL: the
 *                              proxy hands half its references over) to a
 *                              holder, which unmarshals a proxy of the same
 *                              interface and is killed: RPCSS releases only
 *                              the holder's references, the server stays and
 *                              serves this client;
 *               orphan-share-exit  the same with a holder that releases its
 *                              proxy and calls CoUninitialize before it
 *                              exits (RPCSS finds nothing left);
 *               orphan-share-gone  the server leaves after this client's
 *                              own release;
 *   unregserver "<self> /UnregServer": classes, type library and the
 *               interface's marshaller keys are gone.
 * Each server ("/mode:<role> -Embedding", as combase starts LocalServer32)
 * leaves when its last object and lock are gone: CoRevokeClassObject, exit 0.
 * Each step is one OutputDebugStringA line "OOPCOM <role> <step> hr=0x...
 * [value]"; the client exits 0 only when every step passed.
 * Sources: Microsoft Learn "LocalServer32", "CoRegisterClassObject" (REGCLS),
 * [MS-DCOM] 3.2.6.1 and 3.1.2.6 (a client's references are released when
 * its pings stop; here the client process's end is seen directly),
 * "Out-of-process server implementation", "CoCreateInstanceEx",
 * "CreateTypeLib2", "ICreateTypeInfo::AddFuncDesc", "RegisterTypeLib";
 * Wine 10.0 dlls/combase/rpc.c (create_server, rpc_get_local_class_object),
 * dlls/combase/combase.c (com_get_class_object), programs/rpcss/rpcss_main.c
 * (single_use), dlls/oleaut32/typelib.c (TLB_register_interface).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdint.h>
typedef int32_t HRESULT, LONG, BOOL, INT;
typedef uint32_t DWORD, ULONG, UINT, LCID, HREFTYPE;
typedef uint16_t WCHAR, WORD, VARTYPE;
typedef int16_t SHORT;
typedef WCHAR *BSTR;
typedef void *HANDLE, *HKEY, *HWND;
typedef struct { uint32_t d1; uint16_t d2, d3; uint8_t d4[8]; } GUID;
#define WINAPI __attribute__((stdcall))
#define S_OK 0
#define E_FAIL ((HRESULT)0x80004005)
#define E_NOTIMPL ((HRESULT)0x80004001)
#define E_NOINTERFACE ((HRESULT)0x80004002)
#define E_POINTER ((HRESULT)0x80004003)
#define CLASS_E_NOAGGREGATION ((HRESULT)0x80040110)
#define REGDB_E_CLASSNOTREG ((HRESULT)0x80040154)
#define DISP_E_UNKNOWNNAME ((HRESULT)0x80020006)
#define DISP_E_MEMBERNOTFOUND ((HRESULT)0x80020003)
#define CLSCTX_LOCAL_SERVER 4u
#define CLSCTX_REMOTE_SERVER 16u
#define REGCLS_SINGLEUSE 0u
#define REGCLS_MULTIPLEUSE 1u
#define COINIT_MULTITHREADED 0u
#define COINIT_APARTMENTTHREADED 2u
#define HKEY_CLASSES_ROOT ((HKEY)(uintptr_t)0x80000000u)
#define REG_SZ 1u
#define WM_TIMER 0x0113u
#define VT_I4 3
#define VT_BSTR 8
#define VT_HRESULT 25
#define VT_PTR 26
#define SYS_WIN32 1
#define TKIND_INTERFACE 3
#define FUNC_PUREVIRTUAL 1
#define INVOKE_FUNC 1
#define CC_STDCALL 4
#define TYPEFLAG_FOLEAUTOMATION 0x100u
#define PARAMFLAG_FIN 1
#define PARAMFLAG_FOUT 2
#define PARAMFLAG_FRETVAL 8
#define REGKIND_REGISTER 1
#define DISPATCH_METHOD 1

typedef struct { VARTYPE vt; WORD r1, r2, r3; union { LONG l; BSTR s; void *p; int64_t pad; } u; } VARIANT;
typedef struct { VARIANT *args; LONG *named; UINT count, named_count; } DISPPARAMS;
typedef struct { DWORD reserved1; WCHAR *name; void *auth; DWORD reserved2; } COSERVERINFO;
typedef struct { const GUID *iid; void *itf; HRESULT hr; } MULTI_QI;
typedef struct TYPEDESC { union { struct TYPEDESC *inner; HREFTYPE href; } u; VARTYPE vt; } TYPEDESC;
typedef struct { void *ex; uint16_t flags; } PARAMDESC;
typedef struct { TYPEDESC type; PARAMDESC param; } ELEMDESC;
typedef struct {
    LONG memid; void *scodes; ELEMDESC *params; INT funckind, invkind, callconv;
    SHORT count, optional, vft, scode_count; ELEMDESC result; WORD flags;
} FUNCDESC;
typedef struct { DWORD cb; char *reserved, *desktop, *title; DWORD x, y, w, h, cols, rows, fill, flags;
                 WORD show, reserved2; void *reserved3; HANDLE in, out, err; } STARTUPINFOA;
typedef struct { HANDLE process, thread; DWORD pid, tid; } PROCESS_INFORMATION;
typedef struct { HWND hwnd; UINT message; uintptr_t wparam; intptr_t lparam; DWORD time; LONG x, y; } MSG;

__declspec(dllimport) HRESULT WINAPI CoInitializeEx(void *, DWORD);
__declspec(dllimport) void WINAPI CoUninitialize(void);
__declspec(dllimport) HRESULT WINAPI CoCreateInstance(const GUID *, void *, DWORD, const GUID *, void **);
__declspec(dllimport) HRESULT WINAPI CoCreateInstanceEx(const GUID *, void *, DWORD, COSERVERINFO *, DWORD, MULTI_QI *);
__declspec(dllimport) HRESULT WINAPI CoRegisterClassObject(const GUID *, void *, DWORD, DWORD, DWORD *);
__declspec(dllimport) HRESULT WINAPI CoRevokeClassObject(DWORD);
__declspec(dllimport) HRESULT WINAPI CoMarshalInterface(void *, const GUID *, void *, DWORD, void *, DWORD);
__declspec(dllimport) HRESULT WINAPI CoUnmarshalInterface(void *, const GUID *, void **);
__declspec(dllimport) HRESULT WINAPI CreateStreamOnHGlobal(HANDLE, BOOL, void **);
__declspec(dllimport) HRESULT WINAPI CreateTypeLib2(INT, const WCHAR *, void **);
__declspec(dllimport) HRESULT WINAPI LoadRegTypeLib(const GUID *, WORD, WORD, LCID, void **);
__declspec(dllimport) HRESULT WINAPI LoadTypeLibEx(const WCHAR *, INT, void **);
__declspec(dllimport) HRESULT WINAPI UnRegisterTypeLib(const GUID *, WORD, WORD, LCID, INT);
__declspec(dllimport) BSTR WINAPI SysAllocString(const WCHAR *);
__declspec(dllimport) void WINAPI SysFreeString(BSTR);
__declspec(dllimport) UINT WINAPI SysStringLen(BSTR);
__declspec(dllimport) HRESULT WINAPI VariantClear(VARIANT *);
__declspec(dllimport) LONG WINAPI RegCreateKeyA(HKEY, const char *, HKEY *);
__declspec(dllimport) LONG WINAPI RegOpenKeyA(HKEY, const char *, HKEY *);
__declspec(dllimport) LONG WINAPI RegDeleteKeyA(HKEY, const char *);
__declspec(dllimport) LONG WINAPI RegSetValueExA(HKEY, const char *, DWORD, DWORD, const void *, DWORD);
__declspec(dllimport) LONG WINAPI RegCloseKey(HKEY);
__declspec(dllimport) void WINAPI OutputDebugStringA(const char *);
__declspec(dllimport) DWORD WINAPI GetModuleFileNameA(HANDLE, char *, DWORD);
__declspec(dllimport) DWORD WINAPI GetTempPathA(DWORD, char *);
__declspec(dllimport) char *WINAPI GetCommandLineA(void);
__declspec(dllimport) HANDLE WINAPI CreateEventA(void *, BOOL, BOOL, const char *);
__declspec(dllimport) BOOL WINAPI SetEvent(HANDLE);
__declspec(dllimport) DWORD WINAPI WaitForSingleObject(HANDLE, DWORD);
__declspec(dllimport) BOOL WINAPI CreateProcessA(const char *, char *, void *, void *, BOOL, DWORD, void *, const char *,
                                                 STARTUPINFOA *, PROCESS_INFORMATION *);
__declspec(dllimport) BOOL WINAPI GetExitCodeProcess(HANDLE, DWORD *);
__declspec(dllimport) BOOL WINAPI TerminateProcess(HANDLE, DWORD);
__declspec(dllimport) BOOL WINAPI CloseHandle(HANDLE);
__declspec(dllimport) DWORD WINAPI GetTickCount(void);
__declspec(dllimport) DWORD WINAPI GetCurrentProcessId(void);
__declspec(dllimport) void WINAPI Sleep(DWORD);
__declspec(dllimport) void WINAPI ExitProcess(DWORD);
__declspec(dllimport) BOOL WINAPI GetMessageA(MSG *, HWND, UINT, UINT);
__declspec(dllimport) intptr_t WINAPI DispatchMessageA(const MSG *);
__declspec(dllimport) void WINAPI PostQuitMessage(INT);
__declspec(dllimport) uintptr_t WINAPI SetTimer(HWND, uintptr_t, UINT, void *);

static const GUID IID_IUnknown = {0x00000000, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static const GUID IID_IClassFactory = {0x00000001, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static const GUID IID_IDispatch = {0x00020400, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static const GUID IID_NULL = {0, 0, 0, {0, 0, 0, 0, 0, 0, 0, 0}};
static const GUID IID_IServiceProvider = {0x6d5140c1, 0x7436, 0x11ce, {0x80, 0x34, 0x00, 0xaa, 0x00, 0x60, 0x09, 0xfa}};
static const GUID LIBID_stdole2 = {0x00020430, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
/* CiukiOS fixture identities {7C0F3A10-5B1E-4E2A-9D11-0A1B2C3D4Exx}. */
#define FIXTURE_GUID(last) {0x7c0f3a10, 0x5b1e, 0x4e2a, {0x9d, 0x11, 0x0a, 0x1b, 0x2c, 0x3d, 0x4e, last}}
static const GUID LIBID_Oopcom = FIXTURE_GUID(0x01);
static const GUID IID_IOopTest = FIXTURE_GUID(0x02);
enum { MODE_STA, MODE_SINGLE, MODE_CRASH, MODE_SILENT, MODE_QUIT, MODE_ORPHAN, MODES };
static const struct { const char *name; GUID clsid; const char *key; } classes[MODES] = {
    {"sta", FIXTURE_GUID(0x10), "CLSID\\{7C0F3A10-5B1E-4E2A-9D11-0A1B2C3D4E10}"},
    {"single", FIXTURE_GUID(0x11), "CLSID\\{7C0F3A10-5B1E-4E2A-9D11-0A1B2C3D4E11}"},
    {"crash", FIXTURE_GUID(0x12), "CLSID\\{7C0F3A10-5B1E-4E2A-9D11-0A1B2C3D4E12}"},
    {"silent", FIXTURE_GUID(0x13), "CLSID\\{7C0F3A10-5B1E-4E2A-9D11-0A1B2C3D4E13}"},
    {"quit", FIXTURE_GUID(0x14), "CLSID\\{7C0F3A10-5B1E-4E2A-9D11-0A1B2C3D4E14}"},
    {"orphan", FIXTURE_GUID(0x15), "CLSID\\{7C0F3A10-5B1E-4E2A-9D11-0A1B2C3D4E15}"}};
/* fx-comclean: named auto-reset events of the orphan scenarios. */
static const char ORPHAN_GONE[] = "OopcomOrphanGone";     /* the orphan server has left */
static const char HOLDER_READY[] = "OopcomHolderReady";   /* a holder holds its references */
static const char TYPELIB_KEY[] = "TypeLib\\{7C0F3A10-5B1E-4E2A-9D11-0A1B2C3D4E01}";
static const char INTERFACE_KEY[] = "Interface\\{7C0F3A10-5B1E-4E2A-9D11-0A1B2C3D4E02}";

/* Interface calls by vtable slot (stdcall, `this` first). */
#define SLOT(o, i) ((*(void ***)(o))[i])
#define RELEASE(o) (((ULONG(WINAPI *)(void *))SLOT(o, 2))(o))
/* IStream::Read, Write, Seek */
#define STREAM_READ(s, b, n, r) (((HRESULT(WINAPI *)(void *, void *, ULONG, ULONG *))SLOT(s, 3))(s, b, n, r))
#define STREAM_WRITE(s, b, n, r) (((HRESULT(WINAPI *)(void *, const void *, ULONG, ULONG *))SLOT(s, 4))(s, b, n, r))
#define STREAM_SEEK(s, o, w, p) (((HRESULT(WINAPI *)(void *, int64_t, DWORD, uint64_t *))SLOT(s, 5))(s, o, w, p))
#define STREAM_SEEK_SET 0u
#define STREAM_SEEK_CUR 1u
#define OBJREF_MAX 256u
#define QI(o, iid, out) (((HRESULT(WINAPI *)(void *, const GUID *, void **))SLOT(o, 0))(o, iid, out))

static int same(const GUID *a, const GUID *b) {
    const uint8_t *x = (const uint8_t *)a, *y = (const uint8_t *)b;
    for (unsigned i = 0; i < sizeof(GUID); i++)
        if (x[i] != y[i]) return 0;
    return 1;
}
static char *put(char *p, const char *s) {
    while (*s) *p++ = *s++;
    return p;
}
static char *put_hex(char *p, uint32_t v) {
    for (int shift = 28; shift >= 0; shift -= 4) *p++ = "0123456789abcdef"[(v >> shift) & 15];
    return p;
}
static char *put_dec(char *p, uint32_t v) {
    char r[10];
    unsigned n = 0;
    do r[n++] = (char)('0' + v % 10); while ((v /= 10) && n < 10);
    while (n) *p++ = r[--n];
    return p;
}
static void report(const char *role, const char *step, HRESULT hr, int with_value, uint32_t value) {
    char line[128], *p = line;
    p = put(p, "OOPCOM ");
    p = put(p, role);
    *p++ = ' ';
    p = put(p, step);
    p = put(p, " hr=0x");
    p = put_hex(p, (uint32_t)hr);
    if (with_value) { p = put(p, " value="); p = put_dec(p, value); }
    *p++ = '\n';
    *p = 0;
    OutputDebugStringA(line);
}
static const char *after(const char *text, const char *word) {
    for (const char *p = text; *p; p++) {
        unsigned i = 0;
        while (word[i] && (p[i] | 32) == (word[i] | 32)) i++;
        if (!word[i]) return p + i;
    }
    return 0;
}
static uint32_t number(const char *p) {
    uint32_t v = 0;
    while (p && *p == ' ') p++;
    while (p && *p >= '0' && *p <= '9') v = v * 10 + (uint32_t)(*p++ - '0');
    return v;
}
static unsigned widen(WCHAR *out, unsigned cap, const char *in) {
    unsigned n = 0;
    for (; in[n] && n + 1 < cap; n++) out[n] = (uint8_t)in[n];
    out[n] = 0;
    return n;
}

/* --- the server's objects -------------------------------------------------- */
static int mode = -1;
static volatile LONG live, locks;
static HANDLE done;
struct object {
    void *test_vtbl, *dispatch_vtbl, *provider_vtbl;
    volatile LONG refs;
};
static struct object objects[16];
static volatile LONG next_object;
static void maybe_done(void) {
    if (__atomic_load_n(&live, __ATOMIC_SEQ_CST) || __atomic_load_n(&locks, __ATOMIC_SEQ_CST)) return;
    /* The single-threaded apartment's calls arrive on its thread, through its
     * message loop: leave the loop there. The others wake their main thread. */
    if (mode == MODE_STA || mode == MODE_ORPHAN) PostQuitMessage(0);
    else SetEvent(done);
}
#define FROM(field, iface) ((struct object *)((char *)(iface) - __builtin_offsetof(struct object, field)))
static HRESULT object_query(struct object *o, const GUID *iid, void **out) {
    if (!out) return E_POINTER;
    if (same(iid, &IID_IUnknown) || same(iid, &IID_IOopTest)) *out = &o->test_vtbl;
    else if (same(iid, &IID_IDispatch)) *out = &o->dispatch_vtbl;
    else if (same(iid, &IID_IServiceProvider)) *out = &o->provider_vtbl;
    else { *out = 0; return E_NOINTERFACE; }
    if (__atomic_add_fetch(&o->refs, 1, __ATOMIC_SEQ_CST) == 1) __atomic_add_fetch(&live, 1, __ATOMIC_SEQ_CST);
    return S_OK;
}
static ULONG object_addref(struct object *o) { return (ULONG)__atomic_add_fetch(&o->refs, 1, __ATOMIC_SEQ_CST); }
static ULONG object_release(struct object *o) {
    LONG r = __atomic_sub_fetch(&o->refs, 1, __ATOMIC_SEQ_CST);
    if (!r && !__atomic_sub_fetch(&live, 1, __ATOMIC_SEQ_CST)) maybe_done();
    return (ULONG)r;
}
/* IOopTest: [oleautomation] IUnknown interface described by the type library. */
static HRESULT WINAPI t_query(void *self, const GUID *iid, void **out) { return object_query(FROM(test_vtbl, self), iid, out); }
static ULONG WINAPI t_addref(void *self) { return object_addref(FROM(test_vtbl, self)); }
static ULONG WINAPI t_release(void *self) { return object_release(FROM(test_vtbl, self)); }
static HRESULT WINAPI t_add(void *self, LONG a, LONG b, LONG *sum) {
    (void)self;
    if (!sum) return E_POINTER;
    *sum = a + b;
    return S_OK;
}
static HRESULT WINAPI t_pid(void *self, LONG *pid) {
    (void)self;
    if (!pid) return E_POINTER;
    *pid = (LONG)GetCurrentProcessId();
    return S_OK;
}
static HRESULT WINAPI t_echo(void *self, BSTR text, LONG *length) {
    (void)self;
    if (!length) return E_POINTER;
    *length = text ? (LONG)SysStringLen(text) : -1;
    return S_OK;
}
static HRESULT WINAPI t_crash(void *self) {
    (void)self;
    report(classes[mode].name, "crash", S_OK, 0, 0);
    ExitProcess(9);   /* the process ends inside the call */
    return E_FAIL;
}
static void *test_vtbl[] = {t_query, t_addref, t_release, t_add, t_pid, t_echo, t_crash};
/* IDispatch without type information: "Answer" is DISPID 7 and returns 42. */
static HRESULT WINAPI d_query(void *self, const GUID *iid, void **out) { return object_query(FROM(dispatch_vtbl, self), iid, out); }
static ULONG WINAPI d_addref(void *self) { return object_addref(FROM(dispatch_vtbl, self)); }
static ULONG WINAPI d_release(void *self) { return object_release(FROM(dispatch_vtbl, self)); }
static HRESULT WINAPI d_count(void *self, UINT *count) {
    (void)self;
    if (!count) return E_POINTER;
    *count = 0;
    return S_OK;
}
static HRESULT WINAPI d_info(void *self, UINT index, LCID lcid, void **info) {
    (void)self; (void)index; (void)lcid;
    if (info) *info = 0;
    return E_NOTIMPL;
}
static HRESULT WINAPI d_ids(void *self, const GUID *iid, WCHAR **names, UINT count, LCID lcid, LONG *ids) {
    (void)self; (void)iid; (void)lcid;
    static const WCHAR answer[] = {'a', 'n', 's', 'w', 'e', 'r', 0};
    if (!names || !ids || count != 1) return E_POINTER;
    unsigned i = 0;
    while (answer[i] && names[0][i] && (names[0][i] | 32) == answer[i]) i++;
    ids[0] = !answer[i] && !names[0][i] ? 7 : -1;
    return ids[0] == 7 ? S_OK : DISP_E_UNKNOWNNAME;
}
static HRESULT WINAPI d_invoke(void *self, LONG id, const GUID *iid, LCID lcid, WORD flags, DISPPARAMS *params,
                               VARIANT *result, void *exception, UINT *bad) {
    (void)self; (void)iid; (void)lcid; (void)exception; (void)bad;
    if (id != 7 || !(flags & DISPATCH_METHOD) || (params && params->count)) return DISP_E_MEMBERNOTFOUND;
    if (result) { result->vt = VT_I4; result->u.l = 42; }
    return S_OK;
}
static void *dispatch_vtbl[] = {d_query, d_addref, d_release, d_count, d_info, d_ids, d_invoke};
/* IServiceProvider (ACTXPRXY proxy/stub): the object's IOopTest as a service. */
static HRESULT WINAPI p_query(void *self, const GUID *iid, void **out) { return object_query(FROM(provider_vtbl, self), iid, out); }
static ULONG WINAPI p_addref(void *self) { return object_addref(FROM(provider_vtbl, self)); }
static ULONG WINAPI p_release(void *self) { return object_release(FROM(provider_vtbl, self)); }
static HRESULT WINAPI p_service(void *self, const GUID *service, const GUID *iid, void **out) {
    if (!out) return E_POINTER;
    *out = 0;
    if (!same(service, &classes[mode].clsid)) return E_NOINTERFACE;
    return object_query(FROM(provider_vtbl, self), iid, out);
}
static void *provider_vtbl[] = {p_query, p_addref, p_release, p_service};

/* The class object (not counted: COM holds it while registered). */
static HRESULT WINAPI f_query(void *self, const GUID *iid, void **out) {
    if (!out) return E_POINTER;
    if (same(iid, &IID_IUnknown) || same(iid, &IID_IClassFactory)) { *out = self; return S_OK; }
    *out = 0;
    return E_NOINTERFACE;
}
static ULONG WINAPI f_addref(void *self) { (void)self; return 2; }
static ULONG WINAPI f_release(void *self) { (void)self; return 1; }
static HRESULT WINAPI f_create(void *self, void *outer, const GUID *iid, void **out) {
    (void)self;
    if (!out) return E_POINTER;
    *out = 0;
    if (outer) return CLASS_E_NOAGGREGATION;
    LONG i = __atomic_fetch_add(&next_object, 1, __ATOMIC_SEQ_CST);
    if (i >= 16) return (HRESULT)0x8007000e;
    objects[i].test_vtbl = test_vtbl;
    objects[i].dispatch_vtbl = dispatch_vtbl;
    objects[i].provider_vtbl = provider_vtbl;
    HRESULT hr = object_query(&objects[i], iid, out);
    report(classes[mode].name, "create", hr, 0, 0);
    return hr;
}
static HRESULT WINAPI f_lock(void *self, BOOL lock) {
    (void)self;
    if (lock) __atomic_add_fetch(&locks, 1, __ATOMIC_SEQ_CST);
    else if (!__atomic_sub_fetch(&locks, 1, __ATOMIC_SEQ_CST)) maybe_done();
    return S_OK;
}
static void *factory_vtbl[] = {f_query, f_addref, f_release, f_create, f_lock};
static void *factory = factory_vtbl;

static DWORD server(void) {
    const char *role = classes[mode].name;
    if (mode == MODE_QUIT) { report(role, "quit", S_OK, 0, 0); return 7; }
    if (mode == MODE_SILENT) {
        /* Alive and silent for 40 s of real time (Sleep in short steps). */
        report(role, "silent", S_OK, 0, 0);
        for (DWORD start = GetTickCount(); GetTickCount() - start < 40000;) Sleep(100);
        return 0;
    }
    done = CreateEventA(0, 1, 0, 0);
    HRESULT hr = CoInitializeEx(0, mode == MODE_STA || mode == MODE_ORPHAN ? COINIT_APARTMENTTHREADED
                                                                         : COINIT_MULTITHREADED);
    report(role, "init", hr, 0, 0);
    if (hr < 0) return 1;
    DWORD cookie = 0;
    hr = CoRegisterClassObject(&classes[mode].clsid, &factory, CLSCTX_LOCAL_SERVER,
                               mode == MODE_SINGLE ? REGCLS_SINGLEUSE : REGCLS_MULTIPLEUSE, &cookie);
    report(role, "register", hr, 1, GetCurrentProcessId());
    if (hr < 0) { CoUninitialize(); return 2; }
    DWORD result = 0;
    if (mode == MODE_STA || mode == MODE_ORPHAN) {
        /* The IKernel model: an apartment thread serving calls from its
         * message loop until the last object goes (bounded at 90 s). */
        MSG msg;
        SetTimer(0, 0, 90000, 0);
        while (GetMessageA(&msg, 0, 0, 0) > 0) {
            if (msg.message == WM_TIMER && !msg.hwnd) { result = 4; break; }
            DispatchMessageA(&msg);
        }
    } else if (WaitForSingleObject(done, 90000))
        result = 4;
    if (result) report(role, "timeout", E_FAIL, 0, 0);
    hr = CoRevokeClassObject(cookie);
    report(role, "revoke", hr, 0, 0);
    CoUninitialize();
    if (mode == MODE_ORPHAN) {
        HANDLE gone = CreateEventA(0, 0, 0, ORPHAN_GONE);
        if (gone) { SetEvent(gone); CloseHandle(gone); }
    }
    return result ? result : hr < 0 ? 3 : 0;
}

/* --- registration ---------------------------------------------------------- */
static DWORD module_path(char *path, DWORD cap) {
    DWORD n = GetModuleFileNameA(0, path, cap);
    return n && n < cap ? n : 0;
}
static HRESULT typelib_path(WCHAR *out, unsigned cap) {
    char temp[260];
    DWORD n = GetTempPathA(sizeof(temp) - 16, temp);
    if (!n || n >= sizeof(temp) - 16) return E_FAIL;
    char *p = temp + n;
    if (p[-1] != '\\') *p++ = '\\';
    put(p, "oopcom.tlb")[0] = 0;
    widen(out, cap, temp);
    return S_OK;
}
static HRESULT build_typelib(const WCHAR *path) {
    void *library = 0, *info = 0, *stdole = 0, *unknown = 0;
    HRESULT hr = CreateTypeLib2(SYS_WIN32, path, &library);
    if (hr < 0) return hr;
    static const WCHAR libname[] = {'O', 'o', 'p', 'c', 'o', 'm', 'L', 'i', 'b', 0};
    static const WCHAR iname[] = {'I', 'O', 'o', 'p', 'T', 'e', 's', 't', 0};
    ((HRESULT(WINAPI *)(void *, const WCHAR *))SLOT(library, 4))(library, libname);
    ((HRESULT(WINAPI *)(void *, WORD, WORD))SLOT(library, 5))(library, 1, 0);
    ((HRESULT(WINAPI *)(void *, const GUID *))SLOT(library, 6))(library, &LIBID_Oopcom);
    ((HRESULT(WINAPI *)(void *, LCID))SLOT(library, 10))(library, 0);
    hr = ((HRESULT(WINAPI *)(void *, const WCHAR *, INT, void **))SLOT(library, 3))(library, iname, TKIND_INTERFACE, &info);
    if (hr >= 0) hr = ((HRESULT(WINAPI *)(void *, const GUID *))SLOT(info, 3))(info, &IID_IOopTest);
    if (hr >= 0) hr = ((HRESULT(WINAPI *)(void *, UINT))SLOT(info, 4))(info, TYPEFLAG_FOLEAUTOMATION);
    /* Derived from stdole2's IUnknown, as MIDL writes an [oleautomation] interface. */
    if (hr >= 0) hr = LoadRegTypeLib(&LIBID_stdole2, 2, 0, 0, &stdole);
    if (hr >= 0) hr = ((HRESULT(WINAPI *)(void *, const GUID *, void **))SLOT(stdole, 6))(stdole, &IID_IUnknown, &unknown);
    HREFTYPE base = 0;
    if (hr >= 0) hr = ((HRESULT(WINAPI *)(void *, void *, HREFTYPE *))SLOT(info, 8))(info, unknown, &base);
    if (hr >= 0) hr = ((HRESULT(WINAPI *)(void *, UINT, HREFTYPE))SLOT(info, 10))(info, 0, base);
    /* Add(LONG a, LONG b, [out,retval] LONG *sum), Pid([out,retval] LONG *pid),
     * Echo(BSTR text, [out,retval] LONG *n), Crash(void): 'i' LONG in,
     * 'b' BSTR in, 'r' [out,retval] LONG *. */
    static TYPEDESC long_type = {{0}, VT_I4};
    static ELEMDESC params[3];
    static const struct { const char *kinds; const WCHAR *names[4]; } methods[4] = {
        {"iir", {(const WCHAR *)L"Add", (const WCHAR *)L"a", (const WCHAR *)L"b", (const WCHAR *)L"sum"}},
        {"r", {(const WCHAR *)L"Pid", (const WCHAR *)L"pid"}},
        {"br", {(const WCHAR *)L"Echo", (const WCHAR *)L"text", (const WCHAR *)L"n"}},
        {"", {(const WCHAR *)L"Crash"}}};
    for (UINT m = 0; m < 4 && hr >= 0; m++) {
        SHORT count = 0;
        for (const char *k = methods[m].kinds; *k; k++, count++) {
            ELEMDESC *e = &params[count];
            e->type.u.inner = *k == 'r' ? &long_type : 0;
            e->type.vt = *k == 'r' ? VT_PTR : *k == 'b' ? VT_BSTR : VT_I4;
            e->param.ex = 0;
            e->param.flags = *k == 'r' ? PARAMFLAG_FOUT | PARAMFLAG_FRETVAL : PARAMFLAG_FIN;
        }
        FUNCDESC f = {0};
        f.memid = (LONG)(0x60020000 + m);
        f.params = count ? params : 0;
        f.funckind = FUNC_PUREVIRTUAL;
        f.invkind = INVOKE_FUNC;
        f.callconv = CC_STDCALL;
        f.count = count;
        f.result.type.vt = VT_HRESULT;
        hr = ((HRESULT(WINAPI *)(void *, UINT, FUNCDESC *))SLOT(info, 9))(info, m, &f);
        if (hr >= 0)
            hr = ((HRESULT(WINAPI *)(void *, UINT, const WCHAR *const *, UINT))SLOT(info, 15))(
                info, m, methods[m].names, (UINT)count + 1);
    }
    if (hr >= 0) hr = ((HRESULT(WINAPI *)(void *))SLOT(info, 25))(info);   /* LayOut */
    if (hr >= 0) hr = ((HRESULT(WINAPI *)(void *))SLOT(library, 12))(library);   /* SaveAllChanges */
    if (unknown) RELEASE(unknown);
    if (stdole) RELEASE(stdole);
    if (info) RELEASE(info);
    RELEASE(library);
    return hr;
}
static DWORD regserver(void) {
    char path[300], value[340];
    DWORD n = module_path(path, sizeof(path) - 1);
    if (!n) return 30;
    DWORD failed = 0;
    for (int m = 0; m < MODES; m++) {
        char key[96];
        HKEY h;
        put(put(key, classes[m].key), "\\LocalServer32")[0] = 0;
        char *p = put(value, path);
        p = put(p, " /mode:");
        put(p, classes[m].name)[0] = 0;
        LONG r = RegCreateKeyA(HKEY_CLASSES_ROOT, key, &h);
        if (!r) {
            DWORD bytes = 0;
            while (value[bytes]) bytes++;
            r = RegSetValueExA(h, 0, 0, REG_SZ, value, bytes + 1);
            RegCloseKey(h);
        }
        failed |= r != 0;
    }
    report("regserver", "classes", failed ? E_FAIL : S_OK, 0, 0);
    HRESULT hr = CoInitializeEx(0, COINIT_APARTMENTTHREADED);
    WCHAR tlb[280];
    void *library = 0;
    if (hr >= 0) hr = typelib_path(tlb, 280);
    if (hr >= 0) hr = build_typelib(tlb);
    report("regserver", "typelib", hr, 0, 0);
    if (hr >= 0) hr = LoadTypeLibEx(tlb, REGKIND_REGISTER, &library);
    report("regserver", "register", hr, 0, 0);
    if (library) RELEASE(library);
    CoUninitialize();
    return failed || hr < 0 ? 31 : 0;
}
static DWORD unregserver(void) {
    DWORD failed = 0;
    for (int m = 0; m < MODES; m++) {
        char key[96];
        put(put(key, classes[m].key), "\\LocalServer32")[0] = 0;
        failed |= RegDeleteKeyA(HKEY_CLASSES_ROOT, key) != 0;
        failed |= RegDeleteKeyA(HKEY_CLASSES_ROOT, classes[m].key) != 0;
    }
    HRESULT hr = UnRegisterTypeLib(&LIBID_Oopcom, 1, 0, 0, SYS_WIN32);
    report("unregserver", "remove", failed ? E_FAIL : hr, 0, 0);
    return failed || hr < 0 ? 32 : 0;
}

/* --- clients ----------------------------------------------------------------- */
static DWORD run_self(const char *arguments, DWORD *code) {
    char line[400];
    char *p = put(line, "\"");
    DWORD n = module_path(p, 300);
    if (!n) return 0;
    p = put(p + n, "\" ");
    put(p, arguments)[0] = 0;
    STARTUPINFOA si = {0};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {0};
    if (!CreateProcessA(0, line, 0, 0, 0, 0, 0, 0, &si, &pi)) return 0;
    DWORD waited = WaitForSingleObject(pi.process, 120000);
    *code = 259;
    GetExitCodeProcess(pi.process, code);
    CloseHandle(pi.thread);
    CloseHandle(pi.process);
    return waited == 0;
}
static HRESULT test_add(void *t, LONG a, LONG b, LONG *sum) {
    return ((HRESULT(WINAPI *)(void *, LONG, LONG, LONG *))SLOT(t, 3))(t, a, b, sum);
}
static HRESULT test_pid(void *t, LONG *pid) { return ((HRESULT(WINAPI *)(void *, LONG *))SLOT(t, 4))(t, pid); }
static HRESULT activate(int m, void **out) {
    *out = 0;
    return CoCreateInstance(&classes[m].clsid, 0, CLSCTX_LOCAL_SERVER, &IID_IOopTest, out);
}
static DWORD client2(uint32_t expected) {
    HRESULT hr = CoInitializeEx(0, COINIT_MULTITHREADED);
    void *t = 0;
    LONG pid = 0, sum = 0;
    if (hr >= 0) hr = activate(MODE_STA, &t);
    report("client2", "create", hr, 0, 0);
    if (hr >= 0) hr = test_pid(t, &pid);
    report("client2", "pid", hr, 1, (uint32_t)pid);
    if (hr >= 0) hr = test_add(t, 40, 2, &sum);
    report("client2", "add", hr, 1, (uint32_t)sum);
    if (t) RELEASE(t);
    CoUninitialize();
    return hr < 0 || sum != 42 || (uint32_t)pid != expected ? 40 : 0;
}
/* fx-comclean: a client that ends while it holds an orphan object and its
 * IDispatch (two interface proxies of one object). "/holder:kill" waits to
 * be terminated; "/holder:exit" calls ExitProcess without Release or
 * CoUninitialize (a crashed or abandoned client). */
static DWORD holder(int wait_for_kill) {
    HANDLE ready = CreateEventA(0, 0, 0, HOLDER_READY);
    HRESULT hr = CoInitializeEx(0, COINIT_APARTMENTTHREADED);
    void *t = 0, *d = 0;
    LONG pid = 0;
    if (hr >= 0) hr = activate(MODE_ORPHAN, &t);
    if (hr >= 0) hr = test_pid(t, &pid);
    if (hr >= 0) hr = QI(t, &IID_IDispatch, &d);
    report("holder", wait_for_kill ? "hold-kill" : "hold-exit", hr, 1, (uint32_t)pid);
    if (hr < 0 || !ready) return 70;
    SetEvent(ready);
    if (wait_for_kill)
        for (DWORD start = GetTickCount(); GetTickCount() - start < 60000;) Sleep(100);
    return wait_for_kill ? 71 : 0;   /* t and d are never released */
}
/* fx-comclean round 2: an interface pointer as hex text on a command line
 * (CoMarshalInterface into a memory stream, MSHCTX_LOCAL, MSHLFLAGS_NORMAL),
 * and back (CoUnmarshalInterface). Returns the bytes marshalled, 0 on error. */
static ULONG marshal_hex(void *object, char *hex) {
    void *stream = 0;
    uint8_t data[OBJREF_MAX];
    uint64_t size = 0;
    ULONG got = 0;
    HRESULT hr = CreateStreamOnHGlobal(0, 1, &stream);
    if (hr >= 0) hr = CoMarshalInterface(stream, &IID_IOopTest, object, 0, 0, 0);
    if (hr >= 0) hr = STREAM_SEEK(stream, 0, STREAM_SEEK_CUR, &size);
    if (hr >= 0 && (!size || size > OBJREF_MAX)) hr = E_FAIL;
    if (hr >= 0) hr = STREAM_SEEK(stream, 0, STREAM_SEEK_SET, 0);
    if (hr >= 0) hr = STREAM_READ(stream, data, (ULONG)size, &got);
    if (stream) RELEASE(stream);
    if (hr < 0 || got != size) return 0;
    for (ULONG i = 0; i < got; i++) {
        hex[2 * i] = "0123456789abcdef"[data[i] >> 4];
        hex[2 * i + 1] = "0123456789abcdef"[data[i] & 15];
    }
    hex[2 * got] = 0;
    return got;
}
static HRESULT unmarshal_hex(const char *hex, void **out) {
    uint8_t data[OBJREF_MAX];
    ULONG n = 0, put_bytes = 0;
    void *stream = 0;
    *out = 0;
    while (hex && *hex == ' ') hex++;
    for (; hex && n < OBJREF_MAX; n++) {
        int v[2] = {-1, -1};
        for (int k = 0; k < 2; k++) {
            char c = *hex;
            v[k] = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (v[k] < 0) break;
            hex++;
        }
        if (v[0] < 0 || v[1] < 0) break;
        data[n] = (uint8_t)(v[0] << 4 | v[1]);
    }
    if (!n) return E_FAIL;
    HRESULT hr = CreateStreamOnHGlobal(0, 1, &stream);
    if (hr >= 0) hr = STREAM_WRITE(stream, data, n, &put_bytes);
    if (hr >= 0) hr = STREAM_SEEK(stream, 0, STREAM_SEEK_SET, 0);
    if (hr >= 0) hr = CoUnmarshalInterface(stream, &IID_IOopTest, out);
    if (stream) RELEASE(stream);
    return hr;
}
/* fx-comclean round 2: a holder of a proxy to the client's own object
 * ("/holder:share-kill <hex>" waits to be terminated; "/holder:share-exit
 * <hex>" releases it and calls CoUninitialize before it exits). */
static DWORD share_holder(int wait_for_kill, const char *hex) {
    HANDLE ready = CreateEventA(0, 0, 0, HOLDER_READY);
    HRESULT hr = CoInitializeEx(0, COINIT_APARTMENTTHREADED);
    void *t = 0;
    LONG pid = 0;
    if (hr >= 0) hr = unmarshal_hex(hex, &t);
    if (hr >= 0) hr = test_pid(t, &pid);
    report("holder", wait_for_kill ? "share-kill" : "share-exit", hr, 1, (uint32_t)pid);
    if (hr < 0 || !ready) return 70;
    if (!wait_for_kill) {
        RELEASE(t);
        CoUninitialize();
    }
    SetEvent(ready);
    if (wait_for_kill)
        for (DWORD start = GetTickCount(); GetTickCount() - start < 60000;) Sleep(100);
    return wait_for_kill ? 71 : 0;
}
/* Runs a holder and ends it ("kill": TerminateProcess once it holds its
 * references; otherwise it exits by itself). With an OBJREF in hex, the
 * holder unmarshals it instead of activating its own object. Returns 1
 * when the holder held its references and is gone. */
static int run_holder(int kill, const char *hex) {
    char line[960];
    char *p = put(line, "\"");
    DWORD n = module_path(p, 300);
    if (!n) return 0;
    p += n;
    if (hex) p = put(put(p, kill ? "\" /holder:share-kill " : "\" /holder:share-exit "), hex);
    else p = put(p, kill ? "\" /holder:kill" : "\" /holder:exit");
    *p = 0;
    HANDLE ready = CreateEventA(0, 0, 0, HOLDER_READY);
    STARTUPINFOA si = {0};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {0};
    if (!ready || !CreateProcessA(0, line, 0, 0, 0, 0, 0, 0, &si, &pi)) return 0;
    int held = WaitForSingleObject(ready, 60000) == 0;
    if (kill) TerminateProcess(pi.process, 99);
    int gone = WaitForSingleObject(pi.process, 60000) == 0;
    DWORD code = 259;
    GetExitCodeProcess(pi.process, &code);
    CloseHandle(pi.thread);
    CloseHandle(pi.process);
    CloseHandle(ready);
    return held && gone && code == (kill ? 99u : 0u);
}
static DWORD failures;
static void step(const char *name, HRESULT hr, int ok, int with_value, uint32_t value) {
    report("client", name, ok ? hr : (hr < 0 ? hr : E_FAIL), with_value, value);
    failures += !ok;
}
static DWORD client(void) {
    DWORD code = 0;
    int ran = run_self("/RegServer", &code) != 0;
    step("regserver", S_OK, ran && code == 0, 1, code);
    HRESULT hr = CoInitializeEx(0, COINIT_APARTMENTTHREADED);
    step("init", hr, hr >= 0, 0, 0);
    if (hr < 0) return 50;

    /* sta: a single-threaded apartment server with a message loop. */
    void *t = 0, *d = 0, *sp = 0, *unk = 0, *service = 0;
    LONG sum = 0, pid = 0, length = 0;
    hr = activate(MODE_STA, &t);
    step("sta-create", hr, hr >= 0 && t, 0, 0);
    if (t) {
        hr = test_add(t, 2, 3, &sum);
        step("sta-add", hr, hr >= 0 && sum == 5, 1, (uint32_t)sum);
        hr = test_pid(t, &pid);
        step("sta-pid", hr, hr >= 0 && pid, 1, (uint32_t)pid);
        static const WCHAR ciuki[] = {'C', 'i', 'u', 'k', 'i', 0};
        BSTR text = SysAllocString(ciuki);
        hr = ((HRESULT(WINAPI *)(void *, BSTR, LONG *))SLOT(t, 5))(t, text, &length);
        SysFreeString(text);
        step("sta-echo", hr, hr >= 0 && length == 5, 1, (uint32_t)length);
        hr = QI(t, &IID_IDispatch, &d);
        step("sta-dispatch", hr, hr >= 0 && d, 0, 0);
        if (d) {
            static const WCHAR answer[] = {'A', 'n', 's', 'w', 'e', 'r', 0};
            WCHAR *names[1] = {(WCHAR *)answer};
            LONG id = 0;
            hr = ((HRESULT(WINAPI *)(void *, const GUID *, WCHAR **, UINT, LCID, LONG *))SLOT(d, 5))(d, &IID_NULL, names, 1, 0, &id);
            step("sta-getidsofnames", hr, hr >= 0 && id == 7, 1, (uint32_t)id);
            DISPPARAMS none = {0, 0, 0, 0};
            VARIANT result = {0};
            hr = ((HRESULT(WINAPI *)(void *, LONG, const GUID *, LCID, WORD, DISPPARAMS *, VARIANT *, void *, UINT *))SLOT(d, 6))(
                d, id, &IID_NULL, 0, DISPATCH_METHOD, &none, &result, 0, 0);
            step("sta-invoke", hr, hr >= 0 && result.vt == VT_I4 && result.u.l == 42, 1, (uint32_t)result.u.l);
            VariantClear(&result);
            RELEASE(d);
        }
        hr = QI(t, &IID_IServiceProvider, &sp);
        step("sta-serviceprovider", hr, hr >= 0 && sp, 0, 0);
        if (sp) {
            hr = ((HRESULT(WINAPI *)(void *, const GUID *, const GUID *, void **))SLOT(sp, 3))(sp, &classes[MODE_STA].clsid,
                                                                                            &IID_IOopTest, &service);
            sum = 0;
            if (hr >= 0 && service) hr = test_add(service, 20, 22, &sum);
            step("sta-queryservice", hr, hr >= 0 && sum == 42, 1, (uint32_t)sum);
            if (service) RELEASE(service);
            RELEASE(sp);
        }
        hr = QI(t, &IID_IUnknown, &unk);
        step("sta-unknown", hr, hr >= 0 && unk, 0, 0);
        if (unk) RELEASE(unk);

        /* client2: a second process while this one holds its object. */
        char arguments[32];
        put_dec(put(arguments, "/client2 "), (uint32_t)pid)[0] = 0;
        code = 0;
        ran = run_self(arguments, &code) != 0;
        step("client2", S_OK, ran && code == 0, 1, code);
        RELEASE(t);
    }

    /* single: REGCLS_SINGLEUSE, one server per activation. */
    void *s1 = 0, *s2 = 0;
    LONG pid1 = 0, pid2 = 0;
    hr = activate(MODE_SINGLE, &s1);
    if (hr >= 0) hr = test_pid(s1, &pid1);
    step("single-first", hr, hr >= 0 && pid1, 1, (uint32_t)pid1);
    hr = activate(MODE_SINGLE, &s2);
    if (hr >= 0) hr = test_pid(s2, &pid2);
    step("single-second", hr, hr >= 0 && pid2 && pid2 != pid1, 1, (uint32_t)pid2);
    if (s1) RELEASE(s1);
    if (s2) RELEASE(s2);

    /* remote: no DCOM network activation. */
    static const WCHAR other[] = {'O', 'T', 'H', 'E', 'R', 'P', 'C', 0};
    COSERVERINFO info = {0, (WCHAR *)other, 0, 0};
    MULTI_QI mqi = {&IID_IOopTest, 0, 0};
    hr = CoCreateInstanceEx(&classes[MODE_STA].clsid, 0, CLSCTX_REMOTE_SERVER, &info, 1, &mqi);
    step("remote", hr, hr == REGDB_E_CLASSNOTREG && !mqi.itf, 0, 0);
    if (mqi.itf) RELEASE(mqi.itf);

    /* crash: the server ends inside a call. */
    void *c = 0;
    hr = activate(MODE_CRASH, &c);
    sum = 0;
    if (hr >= 0) hr = test_add(c, 1, 1, &sum);
    step("crash-create", hr, hr >= 0 && sum == 2, 0, 0);
    if (c) {
        DWORD start = GetTickCount();
        hr = ((HRESULT(WINAPI *)(void *))SLOT(c, 6))(c);
        DWORD took = GetTickCount() - start;
        step("crash-call", hr, hr < 0 && took < 30000, 1, took);
        start = GetTickCount();
        hr = test_add(c, 1, 1, &sum);
        took = GetTickCount() - start;
        step("crash-after", hr, hr < 0 && took < 30000, 1, took);
        RELEASE(c);
    }

    /* quit: the server exits without registering. */
    void *q = 0;
    DWORD start = GetTickCount();
    hr = activate(MODE_QUIT, &q);
    DWORD took = GetTickCount() - start;
    step("quit", hr, hr < 0 && !q && took < 15000, 1, took);
    if (q) RELEASE(q);

    /* silent: the server never registers. */
    void *z = 0;
    start = GetTickCount();
    hr = activate(MODE_SILENT, &z);
    took = GetTickCount() - start;
    step("silent", hr, hr < 0 && !z && took >= 20000 && took < 60000, 1, took);
    if (z) RELEASE(z);

    /* orphan (fx-comclean): a holder ends without releasing; the server's
     * last Release runs and it leaves within 20 s. */
    HANDLE gone = CreateEventA(0, 0, 0, ORPHAN_GONE);
    int held = run_holder(1, 0);
    start = GetTickCount();
    DWORD waited = gone ? WaitForSingleObject(gone, 20000) : 1;
    took = GetTickCount() - start;
    step("orphan-killed", held ? S_OK : E_FAIL, held && waited == 0, 1, took);
    held = run_holder(0, 0);
    start = GetTickCount();
    waited = gone ? WaitForSingleObject(gone, 20000) : 1;
    took = GetTickCount() - start;
    step("orphan-exit", held ? S_OK : E_FAIL, held && waited == 0, 1, took);
    /* orphan-shared: this client keeps its own object of the same server
     * while a holder is killed; the server stays (4 s) and serves it. */
    void *o = 0;
    LONG opid = 0;
    hr = activate(MODE_ORPHAN, &o);
    if (hr >= 0) hr = test_pid(o, &opid);
    held = hr >= 0 && run_holder(1, 0);
    waited = gone ? WaitForSingleObject(gone, 4000) : 0;
    sum = 0;
    if (o && hr >= 0) hr = test_add(o, 20, 22, &sum);
    step("orphan-stays", hr, held && waited == 258 && sum == 42, 1, (uint32_t)opid);
    if (o) RELEASE(o);
    start = GetTickCount();
    waited = gone ? WaitForSingleObject(gone, 20000) : 1;
    took = GetTickCount() - start;
    step("orphan-shared", S_OK, o && waited == 0, 1, took);
    /* orphan-share (fx-comclean round 2): one object shared by this client
     * and a holder (a proxy of the same interface). The holder's end, killed
     * or after its own release, must leave this client's references; the
     * server leaves after this client's release. */
    char hex[2 * OBJREF_MAX + 1];
    o = 0;
    opid = 0;
    hr = activate(MODE_ORPHAN, &o);
    if (hr >= 0) hr = test_pid(o, &opid);
    held = hr >= 0 && marshal_hex(o, hex) && run_holder(1, hex);
    waited = gone ? WaitForSingleObject(gone, 4000) : 0;
    sum = 0;
    if (o && hr >= 0) hr = test_add(o, 30, 12, &sum);
    step("orphan-share-killed", hr, held && waited == 258 && sum == 42, 1, (uint32_t)opid);
    held = o && hr >= 0 && marshal_hex(o, hex) && run_holder(0, hex);
    waited = gone ? WaitForSingleObject(gone, 4000) : 0;
    sum = 0;
    if (o && hr >= 0) hr = test_add(o, 40, 2, &sum);
    step("orphan-share-exit", hr, held && waited == 258 && sum == 42, 1, (uint32_t)opid);
    if (o) RELEASE(o);
    start = GetTickCount();
    waited = gone ? WaitForSingleObject(gone, 20000) : 1;
    took = GetTickCount() - start;
    step("orphan-share-gone", S_OK, o && waited == 0, 1, took);
    if (gone) CloseHandle(gone);
    CoUninitialize();

    /* unregserver: nothing of the registration remains. */
    code = 0;
    ran = run_self("/UnregServer", &code) != 0;
    HKEY h;
    uint32_t left = 0;   /* 1 a class, 2 the type library, 4 the interface */
    for (int m = 0; m < MODES; m++)
        if (!RegOpenKeyA(HKEY_CLASSES_ROOT, classes[m].key, &h)) { RegCloseKey(h); left |= 1; }
    if (!RegOpenKeyA(HKEY_CLASSES_ROOT, TYPELIB_KEY, &h)) { RegCloseKey(h); left |= 2; }
    if (!RegOpenKeyA(HKEY_CLASSES_ROOT, INTERFACE_KEY, &h)) { RegCloseKey(h); left |= 4; }
    step("unregserver", S_OK, ran && code == 0 && !left, 1, code ? code : left);

    report("client", failures ? "FAIL" : "PASS", failures ? E_FAIL : S_OK, 1, failures);
    return failures ? 51 : 0;
}

void WINAPI entry(void) {
    const char *line = GetCommandLineA();
    const char *m = after(line, "/mode:");
    if (m && after(line, "-Embedding")) {
        for (int i = 0; i < MODES; i++) {
            const char *n = classes[i].name;
            unsigned k = 0;
            while (n[k] && (m[k] | 32) == n[k]) k++;
            if (!n[k] && (m[k] == ' ' || !m[k])) mode = i;
        }
        ExitProcess(mode < 0 ? 60 : server());
    }
    if (after(line, "/RegServer")) ExitProcess(regserver());
    if (after(line, "/UnregServer")) ExitProcess(unregserver());
    if (after(line, "/client2")) ExitProcess(client2(number(after(line, "/client2"))));
    if (after(line, "/holder:share-kill")) ExitProcess(share_holder(1, after(line, "/holder:share-kill")));
    if (after(line, "/holder:share-exit")) ExitProcess(share_holder(0, after(line, "/holder:share-exit")));
    if (after(line, "/holder:kill")) ExitProcess(holder(1));
    if (after(line, "/holder:exit")) ExitProcess(holder(0));
    ExitProcess(client());
}
