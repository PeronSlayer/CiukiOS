/* fx-d3d89 round 2: host-only probe of the DirectX 8.1 runtime lane on the
 * H1 runtime (tests/host/win32/dx81/test_dx81.py). Never staged in an image.
 *
 * It loads every lane DLL by its base name (GTA III and Vice City look for
 * dpnhpast.dll), activates one class of each registering DLL through
 * CoCreateInstance (the registry the w32srv defaults seeded:
 * apps/w32srv/dx81_defaults.inc) and exercises a few entry points that need
 * no device, window or network: the X file template parser, the DirectPlay 8
 * address URL parser, Direct3D Retained Mode creation and the DirectPlay NAT
 * helper entry point. Results are printed as "DX81 <item> <result>" lines.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
typedef unsigned long DWORD;
typedef int BOOL;
typedef long HRESULT;
typedef void *HANDLE;
typedef void *HMODULE;
typedef struct { unsigned long d1; unsigned short d2, d3; unsigned char d4[8]; } GUID;
#define API __declspec(dllimport) __stdcall
API HMODULE LoadLibraryA(const char *);
API void *GetProcAddress(HMODULE, const char *);
API BOOL FreeLibrary(HMODULE);
API HANDLE GetStdHandle(DWORD);
API BOOL WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
API void ExitProcess(unsigned);

typedef struct com { void **vtbl; } com;
typedef DWORD (__stdcall *release_t)(com *);
typedef HRESULT (__stdcall *init_t)(void *);
typedef void (__stdcall *uninit_t)(void);
typedef HRESULT (__stdcall *create_t)(const GUID *, void *, DWORD, const GUID *, void **);

static HANDLE out;
static unsigned failures;

static void put(const char *s)
{
    DWORD n = 0, done;
    while (s[n]) n++;
    WriteFile(out, s, n, &done, 0);
}
static void hex(DWORD v)
{
    char b[11] = "0x";
    for (int i = 0; i < 8; i++) b[2 + i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
    b[10] = 0;
    put(b);
}
static void result(const char *item, const char *name, HRESULT hr, HRESULT expected)
{
    put("DX81 ");
    put(item);
    put(" ");
    put(name);
    put(" hr=");
    hex((DWORD)hr);
    if (hr != expected) {
        put(" UNEXPECTED");
        failures++;
    }
    put("\n");
}
static void release(com *o) { ((release_t)o->vtbl[2])(o); }
static int same(const GUID *a, const GUID *b)
{
    const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
    for (unsigned i = 0; i < sizeof(GUID); i++) if (x[i] != y[i]) return 0;
    return 1;
}

static const char *const dlls[] = {
    "dpnet.dll", "dpnaddr.dll", "dpnhpast.dll", "dpnhupnp.dll", "dpnlobby.dll", "dpvoice.dll",
    "dmusic.dll", "dmusic32.dll", "dmime.dll", "dmloader.dll", "dmstyle.dll", "dmsynth.dll", "dmband.dll",
    "dmcompos.dll", "dswave.dll", "dmscript.dll", "dsdmo.dll", "d3dxof.dll", "d3drm.dll", "ddrawex.dll",
    "dxdiagn.dll"};

static const GUID IID_IUnknown_ = {0x00000000, 0x0000, 0x0000, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};
static const GUID IID_IDirectMusicLoader8_ = {0x19e7c08c, 0x0a44, 0x4e6a, {0xa1, 0x16, 0x59, 0x5a, 0x7c, 0xd5, 0xde, 0x8c}};
static const GUID IID_IDirectMusicPerformance8_ = {0x679c4137, 0xc62e, 0x4147, {0xb2, 0xb4, 0x9d, 0x56, 0x9a, 0xcb, 0x25, 0x4c}};
static const GUID IID_IMediaObject_ = {0xd8ad0f58, 0x5494, 0x4102, {0x97, 0xc5, 0xec, 0x79, 0x8e, 0x59, 0xbc, 0xf4}};
static const GUID IID_IDxDiagProvider_ = {0x9c6b4cb0, 0x23f8, 0x49cc, {0xa3, 0xed, 0x45, 0xa5, 0x50, 0x00, 0xa6, 0xd2}};
static const GUID IID_IDirectXFile_ = {0x3d82ab40, 0x62da, 0x11cf, {0xab, 0x39, 0x00, 0x20, 0xaf, 0x71, 0xe4, 0x33}};
static const GUID IID_IDirectPlay8Address_ = {0x83783300, 0x4063, 0x4c8a, {0x9d, 0xb3, 0x82, 0x83, 0x0a, 0x7f, 0xeb, 0x31}};
static const GUID CLSID_DirectPlay8Address_ = {0x934a9523, 0xa3ca, 0x4bc5, {0xad, 0xa0, 0xd6, 0xd9, 0x5d, 0x97, 0x94, 0x21}};
static const GUID CLSID_CDirectXFile_ = {0x4516ec43, 0x8f20, 0x11d0, {0x9b, 0x6d, 0x00, 0x00, 0xc0, 0x78, 0x1b, 0xc3}};
static const GUID CLSID_DP8SP_TCPIP_ = {0xebfe7ba0, 0x628d, 0x11d2, {0xae, 0x0f, 0x00, 0x60, 0x97, 0xb0, 0x14, 0x11}};

/* One class of each DLL with a registration resource (the classes
 * registry_test.c checks), activated in process through the registry. */
static const struct { const char *dll; GUID clsid; const GUID *iid; } classes[] = {
    {"dpnet.dll", {0x743f1dc6, 0x5aba, 0x429f, {0x8b, 0xdf, 0xc5, 0x4d, 0x03, 0x25, 0x3d, 0xc2}}, &IID_IUnknown_},
    {"dpvoice.dll", {0xb9f3eb85, 0xb781, 0x4ac1, {0x8d, 0x90, 0x93, 0xa0, 0x5e, 0xe3, 0x7d, 0x7d}}, &IID_IUnknown_},
    {"dmusic.dll", {0x636b9f10, 0x0c7d, 0x11d1, {0x95, 0xb2, 0x00, 0x20, 0xaf, 0xdc, 0x74, 0x21}}, &IID_IUnknown_},
    {"dmime.dll", {0xd2ac2881, 0xb39b, 0x11d1, {0x87, 0x04, 0x00, 0x60, 0x08, 0x93, 0xb1, 0xbd}}, &IID_IDirectMusicPerformance8_},
    {"dmloader.dll", {0xd2ac2892, 0xb39b, 0x11d1, {0x87, 0x04, 0x00, 0x60, 0x08, 0x93, 0xb1, 0xbd}}, &IID_IDirectMusicLoader8_},
    {"dmstyle.dll", {0xd2ac288a, 0xb39b, 0x11d1, {0x87, 0x04, 0x00, 0x60, 0x08, 0x93, 0xb1, 0xbd}}, &IID_IUnknown_},
    {"dmsynth.dll", {0x58c2b4d0, 0x46e7, 0x11d1, {0x89, 0xac, 0x00, 0xa0, 0xc9, 0x05, 0x41, 0x29}}, &IID_IUnknown_},
    {"dmband.dll", {0x79ba9e00, 0xb6ee, 0x11d1, {0x86, 0xbe, 0x00, 0xc0, 0x4f, 0xbf, 0x8f, 0xef}}, &IID_IUnknown_},
    {"dmcompos.dll", {0xd2ac2890, 0xb39b, 0x11d1, {0x87, 0x04, 0x00, 0x60, 0x08, 0x93, 0xb1, 0xbd}}, &IID_IUnknown_},
    {"dswave.dll", {0x8a667154, 0xf9cb, 0x11d2, {0xad, 0x8a, 0x00, 0x60, 0xb0, 0x57, 0x5a, 0xbc}}, &IID_IUnknown_},
    {"dmscript.dll", {0x810b5013, 0xe88d, 0x11d2, {0x8b, 0xc1, 0x00, 0x60, 0x08, 0x93, 0xb1, 0xb6}}, &IID_IUnknown_},
    {"dsdmo.dll", {0xdafd8210, 0x5711, 0x4b91, {0x9f, 0xe3, 0xf7, 0x5b, 0x7a, 0xe2, 0x79, 0xbf}}, &IID_IMediaObject_},
    {"d3dxof.dll", {0x4516ec43, 0x8f20, 0x11d0, {0x9b, 0x6d, 0x00, 0x00, 0xc0, 0x78, 0x1b, 0xc3}}, &IID_IDirectXFile_},
    {"ddrawex.dll", {0x4fd2a832, 0x86c8, 0x11d0, {0x8f, 0xca, 0x00, 0xc0, 0x4f, 0xd9, 0x18, 0x9d}}, &IID_IUnknown_},
    {"dxdiagn.dll", {0xa65b8071, 0x3bfe, 0x4213, {0x9a, 0x5b, 0x49, 0x1d, 0xa4, 0x46, 0x1c, 0xa7}}, &IID_IDxDiagProvider_}};

/* The X file header template, as Microsoft's rmxftmpl.x declares it. */
static char templates[] =
    "xof 0302txt 0064\n"
    "template Header {\n <3D82AB43-62DA-11cf-AB39-0020AF71E433>\n WORD major;\n WORD minor;\n DWORD flags;\n}\n";
static char url[] = "x-directplay:/provider=%7BEBFE7BA0-628D-11D2-AE0F-006097B01411%7D;hostname=localhost;port=2302";

void __stdcall entry(void)
{
    out = GetStdHandle((DWORD)-11);
    /* Every lane DLL by its base name. */
    for (unsigned i = 0; i < sizeof(dlls) / sizeof(*dlls); i++) {
        HMODULE m = LoadLibraryA(dlls[i]);
        result("load", dlls[i], m ? 0 : -1, 0);
        if (m) FreeLibrary(m);
    }
    /* GTA III / Vice City: dpnhpast.dll is present; Wine 10.0's NAT helper
     * itself is an upstream stub (E_NOTIMPL). */
    HMODULE nat = LoadLibraryA("dpnhpast.dll");
    HRESULT (__stdcall *nat_create)(const GUID *, void **) =
        nat ? (HRESULT (__stdcall *)(const GUID *, void **))GetProcAddress(nat, "DirectPlayNATHelpCreate") : 0;
    void *helper = 0;
    result("export", "dpnhpast.dll!DirectPlayNATHelpCreate", nat_create ? nat_create(&IID_IUnknown_, &helper) : -1,
           (HRESULT)0x80004001);
    if (nat) FreeLibrary(nat);
    /* Direct3D Retained Mode without a device. */
    HMODULE rm = LoadLibraryA("d3drm.dll");
    HRESULT (__stdcall *rm_create)(com **) = rm ? (HRESULT (__stdcall *)(com **))GetProcAddress(rm, "Direct3DRMCreate") : 0;
    com *d3drm = 0;
    result("export", "d3drm.dll!Direct3DRMCreate", rm_create ? rm_create(&d3drm) : -1, 0);
    if (d3drm) release(d3drm);
    if (rm) FreeLibrary(rm);
    /* COM activation through the registry. */
    HMODULE ole = LoadLibraryA("ole32.dll");
    init_t co_init = ole ? (init_t)GetProcAddress(ole, "CoInitialize") : 0;
    create_t co_create = ole ? (create_t)GetProcAddress(ole, "CoCreateInstance") : 0;
    uninit_t co_uninit = ole ? (uninit_t)GetProcAddress(ole, "CoUninitialize") : 0;
    if (!co_init || !co_create || !co_uninit) {
        put("DX81 ole32 missing UNEXPECTED\n");
        ExitProcess(2);
    }
    result("com", "CoInitialize", co_init(0), 0);
    for (unsigned i = 0; i < sizeof(classes) / sizeof(*classes); i++) {
        com *object = 0;
        HRESULT hr = co_create(&classes[i].clsid, 0, 1 /* CLSCTX_INPROC_SERVER */, classes[i].iid, (void **)&object);
        result("class", classes[i].dll, hr, 0);
        if (!object) continue;
        if (same(&classes[i].clsid, &CLSID_CDirectXFile_)) {
            HRESULT (__stdcall *reg)(com *, void *, DWORD) = (HRESULT (__stdcall *)(com *, void *, DWORD))object->vtbl[5];
            result("call", "IDirectXFile::RegisterTemplates", reg(object, templates, sizeof(templates) - 1), 0);
        }
        release(object);
    }
    /* Negative control: activation consults the registry; an unregistered
     * class is REGDB_E_CLASSNOTREG. */
    static const GUID unregistered = {0x0d81c1a5, 0x1fd8, 0x4e2f, {0x9a, 0x51, 0xc1, 0x0c, 0x1d, 0x8b, 0x00, 0x81}};
    com *none = 0;
    result("class", "unregistered-control", co_create(&unregistered, 0, 1, &IID_IUnknown_, (void **)&none),
           (HRESULT)0x80040154);
    if (none) release(none);
    com *address = 0;
    result("class", "dpnet.dll!DirectPlay8Address",
           co_create(&CLSID_DirectPlay8Address_, 0, 1, &IID_IDirectPlay8Address_, (void **)&address), 0);
    if (address) {
        HRESULT (__stdcall *build)(com *, char *) = (HRESULT (__stdcall *)(com *, char *))address->vtbl[4];
        HRESULT (__stdcall *get_url)(com *, char *, DWORD *) = (HRESULT (__stdcall *)(com *, char *, DWORD *))address->vtbl[10];
        HRESULT (__stdcall *get_sp)(com *, GUID *) = (HRESULT (__stdcall *)(com *, GUID *))address->vtbl[11];
        HRESULT (__stdcall *set_sp)(com *, const GUID *) = (HRESULT (__stdcall *)(com *, const GUID *))address->vtbl[13];
        GUID sp = {0};
        char text[256];
        DWORD n = sizeof(text);
        /* Wine 10.0's BuildFromURLA/W are upstream stubs: S_OK, nothing
         * parsed, so the address still has no provider (DPNERR_DOESNOTEXIST). */
        result("call", "IDirectPlay8Address::BuildFromURLA(upstream-stub)", build(address, url), 0);
        result("call", "IDirectPlay8Address::GetSP(after-stub)", get_sp(address, &sp), (HRESULT)0x80158180);
        result("call", "IDirectPlay8Address::SetSP", set_sp(address, &CLSID_DP8SP_TCPIP_), 0);
        HRESULT hr = get_sp(address, &sp);
        result("call", "IDirectPlay8Address::GetSP", hr == 0 && !same(&sp, &CLSID_DP8SP_TCPIP_) ? -1 : hr, 0);
        hr = get_url(address, text, &n);
        const char *want = "x-directplay:/provider=%7BEBFE7BA0-628D-11D2-AE0F-006097B01411%7D";
        unsigned k = 0;
        while (hr == 0 && want[k] && text[k] == want[k]) k++;
        result("call", "IDirectPlay8Address::GetURLA", hr == 0 && (want[k] || text[k]) ? -1 : hr, 0);
        release(address);
    }
    co_uninit();
    put(failures ? "DX81 DONE UNEXPECTED=" : "DX81 DONE PASS ");
    hex(failures);
    put("\n");
    ExitProcess(failures ? 1 : 0);
}
