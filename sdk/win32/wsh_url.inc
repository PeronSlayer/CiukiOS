/* fx-bc-net7 (AX-14): WshUrlShortcut, returned by WshShell.CreateShortcut
 * for a path ending in ".url". Private inclusion into wshom.ocx shell.c.
 *
 * Microsoft: "The CreateShortcut method returns either a WshShortcut object
 * or a WshURLShortcut object ... stored in memory until you save it to disk
 * with the Save method" (https://learn.microsoft.com/en-us/previous-versions/xsy6k3ys(v=vs.80));
 * WshUrlShortcut has FullName (read-only) and TargetPath, and Save
 * (https://learn.microsoft.com/en-us/previous-versions/265a4017(v=vs.80)).
 * The URL stays the object's own target and is written as
 * [InternetShortcut] URL= (wsh_ini.h); it never becomes a ShellLink target.
 *
 * Wine's wshom.idl has no IWshURLShortcut and no published IID for it could
 * be verified, so no interface identifier is invented: the object is a
 * late-bound IDispatch (what VBScript and JScript use), with no type
 * information, and an existing .url is loaded as Windows does for .lnk.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "ciuki_wsh_ini.h"

#define CIUKI_URL_FULLNAME DISPID_VALUE
#define CIUKI_URL_TARGET 0x03e8
#define CIUKI_URL_LOAD 0x07d0
#define CIUKI_URL_SAVE 0x07d1
#define CIUKI_URL_FILE_MAX 65536u

typedef struct {
    IDispatch IDispatch_iface;
    LONG ref;
    BSTR path;     /* FullName */
    BSTR target;   /* TargetPath, "" until set or loaded */
} ciuki_url_shortcut;

static inline ciuki_url_shortcut *ciuki_url_impl(IDispatch *iface)
{ return CONTAINING_RECORD(iface, ciuki_url_shortcut, IDispatch_iface); }

static BOOL ciuki_url_path(const WCHAR *path)
{
    size_t n = path ? wcslen(path) : 0;
    return n > 4 && !wcsicmp(path + n - 4, L".url");
}

/* Whole file (bounded) or a Win32 error. *bytes is NULL for a missing file. */
static DWORD ciuki_url_read_file(const WCHAR *path, char **bytes, DWORD *length)
{
    *bytes = NULL; *length = 0;
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND ? 0 : error;
    }
    DWORD size = GetFileSize(file, NULL), got = 0, error = 0;
    if (size == INVALID_FILE_SIZE || size > CIUKI_URL_FILE_MAX) error = size == INVALID_FILE_SIZE ? GetLastError() : ERROR_FILE_TOO_LARGE;
    else if (!(*bytes = malloc(size + 1))) error = ERROR_NOT_ENOUGH_MEMORY;
    else if (!ReadFile(file, *bytes, size, &got, NULL)) error = GetLastError();
    else if (got != size) error = ERROR_READ_FAULT;
    CloseHandle(file);
    if (error) { free(*bytes); *bytes = NULL; return error; }
    *length = size;
    return 0;
}

static HRESULT ciuki_url_load(ciuki_url_shortcut *This, const WCHAR *path)
{
    char *bytes; DWORD length, error = ciuki_url_read_file(path, &bytes, &length);
    if (error) return HRESULT_FROM_WIN32(error);
    if (!bytes) return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    char *url = malloc(CIUKI_URL_FILE_MAX + 1);
    int found = url ? ciuki_ini_get(bytes, length, "InternetShortcut", "URL", url, CIUKI_URL_FILE_MAX + 1) : -2;
    free(bytes);
    if (found == -2) return E_OUTOFMEMORY;
    BSTR target = NULL;
    if (found == 1) {
        int n = MultiByteToWideChar(CP_ACP, 0, url, -1, NULL, 0);
        if (n > 0 && (target = SysAllocStringLen(NULL, n - 1))) MultiByteToWideChar(CP_ACP, 0, url, -1, target, n);
    } else if (!found) target = SysAllocString(L"");
    free(url);
    if (found < 0) return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
    if (!target) return E_OUTOFMEMORY;
    BSTR name = SysAllocString(path);
    if (!name) { SysFreeString(target); return E_OUTOFMEMORY; }
    SysFreeString(This->path); This->path = name;
    SysFreeString(This->target); This->target = target;
    return S_OK;
}

static HRESULT ciuki_url_save(ciuki_url_shortcut *This)
{
    char *old, *url = NULL, *out = NULL; DWORD length, error = ciuki_url_read_file(This->path, &old, &length);
    if (error) return HRESULT_FROM_WIN32(error);
    int n = WideCharToMultiByte(CP_ACP, 0, This->target ? This->target : L"", -1, NULL, 0, NULL, NULL);
    size_t cap = (size_t)length + (n > 0 ? (size_t)n : 0) + 64;
    HRESULT hr = S_OK; size_t used = 0;
    if (n <= 0) hr = HRESULT_FROM_WIN32(GetLastError());
    else if (!(url = malloc(n)) || !(out = malloc(cap))) hr = E_OUTOFMEMORY;
    else {
        WideCharToMultiByte(CP_ACP, 0, This->target ? This->target : L"", -1, url, n, NULL, NULL);
        used = ciuki_ini_set(old ? old : "", old ? length : 0, "InternetShortcut", "URL", url, out, cap);
        if (!used) hr = E_INVALIDARG;   /* a line break inside the URL */
    }
    if (SUCCEEDED(hr)) {
        HANDLE file = CreateFileW(This->path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        DWORD wrote = 0;
        if (file == INVALID_HANDLE_VALUE) hr = HRESULT_FROM_WIN32(GetLastError());
        else {
            if (!WriteFile(file, out, (DWORD)used, &wrote, NULL)) hr = HRESULT_FROM_WIN32(GetLastError());
            else if (wrote != used) hr = HRESULT_FROM_WIN32(ERROR_WRITE_FAULT);
            if (!CloseHandle(file) && SUCCEEDED(hr)) hr = HRESULT_FROM_WIN32(GetLastError());
        }
    }
    free(old); free(url); free(out);
    return hr;
}

static HRESULT WINAPI ciuki_url_QueryInterface(IDispatch *iface, REFIID riid, void **out)
{
    if (!out) return E_POINTER;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDispatch)) {
        *out = iface; IDispatch_AddRef(iface); return S_OK;
    }
    *out = NULL; return E_NOINTERFACE;
}
static ULONG WINAPI ciuki_url_AddRef(IDispatch *iface) { return InterlockedIncrement(&ciuki_url_impl(iface)->ref); }
static ULONG WINAPI ciuki_url_Release(IDispatch *iface)
{
    ciuki_url_shortcut *This = ciuki_url_impl(iface);
    LONG ref = InterlockedDecrement(&This->ref);
    if (!ref) { SysFreeString(This->path); SysFreeString(This->target); free(This); }
    return ref;
}
static HRESULT WINAPI ciuki_url_GetTypeInfoCount(IDispatch *iface, UINT *count)
{ (void)iface; if (!count) return E_POINTER; *count = 0; return S_OK; }
static HRESULT WINAPI ciuki_url_GetTypeInfo(IDispatch *iface, UINT index, LCID lcid, ITypeInfo **info)
{ (void)iface; (void)index; (void)lcid; if (info) *info = NULL; return DISP_E_BADINDEX; }
static HRESULT WINAPI ciuki_url_GetIDsOfNames(IDispatch *iface, REFIID riid, LPOLESTR *names, UINT count, LCID lcid, DISPID *ids)
{
    static const struct { const WCHAR *name; DISPID id; } members[] = {
        {L"FullName", CIUKI_URL_FULLNAME}, {L"TargetPath", CIUKI_URL_TARGET},
        {L"Load", CIUKI_URL_LOAD}, {L"Save", CIUKI_URL_SAVE}};
    (void)iface; (void)riid; (void)lcid;
    if (!names || !ids || !count) return E_INVALIDARG;
    for (UINT i = 0; i < count; i++) ids[i] = DISPID_UNKNOWN;
    for (unsigned i = 0; i < ARRAY_SIZE(members); i++)
        if (names[0] && !wcsicmp(names[0], members[i].name)) { ids[0] = members[i].id; break; }
    /* Named arguments: none of these members takes one. */
    return ids[0] == DISPID_UNKNOWN || count > 1 ? DISP_E_UNKNOWNNAME : S_OK;
}
static HRESULT ciuki_url_text(BSTR value, VARIANT *result)
{
    if (!result) return S_OK;
    V_VT(result) = VT_BSTR; V_BSTR(result) = SysAllocString(value ? value : L"");
    return V_BSTR(result) ? S_OK : E_OUTOFMEMORY;
}
static HRESULT WINAPI ciuki_url_Invoke(IDispatch *iface, DISPID id, REFIID riid, LCID lcid, WORD flags,
                                      DISPPARAMS *params, VARIANT *result, EXCEPINFO *exception, UINT *bad)
{
    ciuki_url_shortcut *This = ciuki_url_impl(iface);
    static DISPPARAMS none;
    (void)riid; (void)lcid; (void)exception; (void)bad;
    if (!params) params = &none;
    if (result) VariantInit(result);
    BOOL get = (flags & (DISPATCH_PROPERTYGET | DISPATCH_METHOD)) && !(flags & (DISPATCH_PROPERTYPUT | DISPATCH_PROPERTYPUTREF));
    switch (id) {
    case CIUKI_URL_FULLNAME:
        if (!get) return DISP_E_MEMBERNOTFOUND;
        if (params->cArgs) return DISP_E_BADPARAMCOUNT;
        return ciuki_url_text(This->path, result);
    case CIUKI_URL_TARGET:
        if (flags & DISPATCH_PROPERTYPUT) {
            if (params->cArgs != 1 || params->cNamedArgs != 1 || params->rgdispidNamedArgs[0] != DISPID_PROPERTYPUT)
                return DISP_E_BADPARAMCOUNT;
            VARIANT text; VariantInit(&text);
            HRESULT hr = VariantChangeType(&text, &params->rgvarg[0], 0, VT_BSTR);
            if (FAILED(hr)) return hr;
            SysFreeString(This->target); This->target = V_BSTR(&text);
            return S_OK;
        }
        if (!get) return DISP_E_MEMBERNOTFOUND;
        if (params->cArgs) return DISP_E_BADPARAMCOUNT;
        return ciuki_url_text(This->target, result);
    case CIUKI_URL_LOAD: {
        if (!(flags & DISPATCH_METHOD)) return DISP_E_MEMBERNOTFOUND;
        if (params->cArgs != 1) return DISP_E_BADPARAMCOUNT;
        VARIANT path; VariantInit(&path);
        HRESULT hr = VariantChangeType(&path, &params->rgvarg[0], 0, VT_BSTR);
        if (SUCCEEDED(hr)) hr = ciuki_url_load(This, V_BSTR(&path));
        VariantClear(&path);
        return hr;
    }
    case CIUKI_URL_SAVE:
        if (!(flags & DISPATCH_METHOD)) return DISP_E_MEMBERNOTFOUND;
        if (params->cArgs) return DISP_E_BADPARAMCOUNT;
        return ciuki_url_save(This);
    }
    return DISP_E_MEMBERNOTFOUND;
}
static const IDispatchVtbl ciuki_url_vtbl = {
    ciuki_url_QueryInterface, ciuki_url_AddRef, ciuki_url_Release, ciuki_url_GetTypeInfoCount,
    ciuki_url_GetTypeInfo, ciuki_url_GetIDsOfNames, ciuki_url_Invoke };

static HRESULT ciuki_url_shortcut_create(BSTR path, IDispatch **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    ciuki_url_shortcut *This = calloc(1, sizeof(*This));
    if (!This) return E_OUTOFMEMORY;
    This->IDispatch_iface.lpVtbl = &ciuki_url_vtbl; This->ref = 1;
    /* CreateShortcut opens an existing shortcut (as for .lnk, wsh.py). */
    HRESULT hr = GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES ? ciuki_url_load(This, path) : S_OK;
    if (SUCCEEDED(hr) && !This->path) {
        This->path = SysAllocString(path); This->target = SysAllocString(L"");
        if (!This->path || !This->target) hr = E_OUTOFMEMORY;
    }
    if (FAILED(hr)) { IDispatch_Release(&This->IDispatch_iface); return hr; }
    *out = &This->IDispatch_iface;
    return S_OK;
}
