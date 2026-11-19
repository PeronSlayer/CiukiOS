/* WScript.Arguments.Named, .Unnamed and .ShowUsage (WSH 5.6). Private host inclusion
 * for programs/wscript/arguments.c. SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * fx-gap61 G3 (AX-14). Behaviour from the Windows Script Host 5.6 documentation (Microsoft, "WshArguments Object",
 * "Named Property", "Unnamed Property", "WshNamed Object" with Item/Count/length/Exists, "WshUnnamed Object",
 * "ShowUsage Method" and the "<runtime>" element family): a command-line argument of the form /name:value is a named
 * argument (the slash and colon are discarded, the key is the name); /name+, /name- and /name are the boolean and
 * simple named arguments of the <named> element; every other argument is unnamed. WshArguments.Count/length count all
 * arguments, WshNamed and WshUnnamed only their own. WshNamed.Item of a missing key is an error, Exists tells; a switch
 * without a value has the empty string as its value. Names are matched without regard to case. A native absolute path
 * (/Documents/x.txt, an existing file) is an unnamed argument: CiukiOS paths begin with a slash.
 *
 * Not documented by Microsoft and chosen here: the value of /name+ and /name- is "+" and "-" ; For Each over WshNamed
 * yields the names; ShowUsage of a script without <runtime> shows only "Usage: <script>". The dispatch identifiers
 * (3, 4 and 5 on the Arguments object) are not observable by scripts, which bind by name. */
enum { CIUKI_ARG_UNNAMED = 0, CIUKI_ARG_NAMED = 1 };
/* Splits one argument. exists: the argument names an existing file or folder (a native path). Returns the kind; for a
 * named argument the name is name[0..*name_length) and the value value[0..*value_length). */
static int ciuki_arg_split(const WCHAR *arg, BOOL exists, const WCHAR **name, size_t *name_length, const WCHAR **value, size_t *value_length)
{
    *name = arg; *name_length = *value_length = 0; *value = arg + wcslen(arg);
    if (exists || arg[0] != L'/' || !arg[1]) return CIUKI_ARG_UNNAMED;
    *name = arg + 1;
    size_t n = 0;
    while ((*name)[n] && (*name)[n] != L':') n++;
    if ((*name)[n] == L':') {                                  /* /name:value */
        *name_length = n; *value = *name + n + 1; *value_length = wcslen(*value);
        return n ? CIUKI_ARG_NAMED : CIUKI_ARG_UNNAMED;
    }
    if (n > 1 && ((*name)[n - 1] == L'+' || (*name)[n - 1] == L'-')) {   /* /name+ /name- */
        *name_length = n - 1; *value = *name + n - 1; *value_length = 1;
        return CIUKI_ARG_NAMED;
    }
    *name_length = n; *value = *name + n;                      /* /name */
    return n ? CIUKI_ARG_NAMED : CIUKI_ARG_UNNAMED;
}
static BOOL ciuki_arg_name_is(const WCHAR *name, size_t length, const WCHAR *key)
{
    for (size_t i = 0; i < length; i++) {
        WCHAR a = name[i], b = key[i];
        if (!b) return FALSE;
        if (a >= L'A' && a <= L'Z') a = (WCHAR)(a + 32);
        if (b >= L'A' && b <= L'Z') b = (WCHAR)(b + 32);
        if (a != b) return FALSE;
    }
    return !key[length];
}
/* Counts the arguments of one kind. */
static unsigned ciuki_arg_count(WCHAR **args, int count, int kind, BOOL (*exists)(const WCHAR *))
{
    unsigned n = 0;
    for (int i = 0; i < count; i++) {
        const WCHAR *name, *value; size_t nl, vl;
        if (ciuki_arg_split(args[i], exists ? exists(args[i]) : FALSE, &name, &nl, &value, &vl) == kind) n++;
    }
    return n;
}
/* The index-th argument of a kind (zero-based within the kind), or -1. */
static int ciuki_arg_nth(WCHAR **args, int count, int kind, unsigned index, BOOL (*exists)(const WCHAR *))
{
    unsigned n = 0;
    for (int i = 0; i < count; i++) {
        const WCHAR *name, *value; size_t nl, vl;
        if (ciuki_arg_split(args[i], exists ? exists(args[i]) : FALSE, &name, &nl, &value, &vl) != kind) continue;
        if (n++ == index) return i;
    }
    return -1;
}
/* The named argument called key (the last one when it is given twice), or -1. */
static int ciuki_arg_find(WCHAR **args, int count, const WCHAR *key, BOOL (*exists)(const WCHAR *))
{
    int found = -1;
    for (int i = 0; i < count; i++) {
        const WCHAR *name, *value; size_t nl, vl;
        if (ciuki_arg_split(args[i], exists ? exists(args[i]) : FALSE, &name, &nl, &value, &vl) == CIUKI_ARG_NAMED && ciuki_arg_name_is(name, nl, key)) found = i;
    }
    return found;
}

#ifndef CIUKI_WSH_ARGS_HOST
extern WCHAR *ciuki_job_usage;
static BOOL ciuki_arg_is_path(const WCHAR *arg)
{
    return arg[0] == L'/' && GetFileAttributesW(arg) != INVALID_FILE_ATTRIBUTES;
}
/* ---- WshNamed and WshUnnamed: static late-bound collections over the argument vector ---- */
enum { CIUKI_ARGS_ITEM = DISPID_VALUE, CIUKI_ARGS_COUNT = 1, CIUKI_ARGS_LENGTH = 2, CIUKI_ARGS_EXISTS = 3, CIUKI_ARGS_NEWENUM = DISPID_NEWENUM };
struct ciuki_args_object { IDispatch iface; int kind; };
struct ciuki_args_enum { IEnumVARIANT iface; LONG refs; int kind; unsigned position; };
static struct ciuki_args_object ciuki_args_named, ciuki_args_unnamed;
static BOOL ciuki_args_member_is(const WCHAR *name, const WCHAR *member)
{
    return ciuki_arg_name_is(name, wcslen(name), member);
}
static HRESULT ciuki_args_text(int kind, int index, BSTR *out, BOOL name_only)
{
    const WCHAR *name, *value; size_t nl, vl;
    ciuki_arg_split(argums[index], ciuki_arg_is_path(argums[index]), &name, &nl, &value, &vl);
    *out = kind == CIUKI_ARG_NAMED ? (name_only ? SysAllocStringLen(name, (UINT)nl) : SysAllocStringLen(value, (UINT)vl)) : SysAllocString(argums[index]);
    return *out ? S_OK : E_OUTOFMEMORY;
}
static struct ciuki_args_enum *ciuki_args_enum_from(IEnumVARIANT *iface) { return CONTAINING_RECORD(iface, struct ciuki_args_enum, iface); }
static HRESULT WINAPI ciuki_args_enum_query(IEnumVARIANT *iface, REFIID riid, void **out)
{
    if (!out) return E_POINTER;
    if (!IsEqualGUID(riid, &IID_IUnknown) && !IsEqualGUID(riid, &IID_IEnumVARIANT)) { *out = NULL; return E_NOINTERFACE; }
    *out = iface; IEnumVARIANT_AddRef(iface); return S_OK;
}
static ULONG WINAPI ciuki_args_enum_addref(IEnumVARIANT *iface) { return InterlockedIncrement(&ciuki_args_enum_from(iface)->refs); }
static ULONG WINAPI ciuki_args_enum_release(IEnumVARIANT *iface)
{
    struct ciuki_args_enum *e = ciuki_args_enum_from(iface);
    LONG refs = InterlockedDecrement(&e->refs);
    if (!refs) free(e);
    return refs;
}
static HRESULT WINAPI ciuki_args_enum_next(IEnumVARIANT *iface, ULONG count, VARIANT *out, ULONG *fetched)
{
    struct ciuki_args_enum *e = ciuki_args_enum_from(iface);
    ULONG done = 0;
    if (fetched) *fetched = 0;
    if ((!fetched && count != 1) || (!out && count)) return E_POINTER;
    while (done < count) {
        int at = ciuki_arg_nth(argums, numOfArgs, e->kind, e->position, ciuki_arg_is_path);
        if (at < 0) break;
        VariantInit(out + done);
        if (FAILED(ciuki_args_text(e->kind, at, &V_BSTR(out + done), TRUE))) { while (done) VariantClear(out + --done); return E_OUTOFMEMORY; }
        V_VT(out + done) = VT_BSTR; done++; e->position++;
    }
    if (fetched) *fetched = done;
    return done == count ? S_OK : S_FALSE;
}
static HRESULT WINAPI ciuki_args_enum_skip(IEnumVARIANT *iface, ULONG count)
{
    struct ciuki_args_enum *e = ciuki_args_enum_from(iface);
    unsigned total = ciuki_arg_count(argums, numOfArgs, e->kind, ciuki_arg_is_path), left = total > e->position ? total - e->position : 0;
    unsigned n = count < left ? count : left;
    e->position += n; return n == count ? S_OK : S_FALSE;
}
static HRESULT WINAPI ciuki_args_enum_reset(IEnumVARIANT *iface) { ciuki_args_enum_from(iface)->position = 0; return S_OK; }
static HRESULT WINAPI ciuki_args_enum_clone(IEnumVARIANT *iface, IEnumVARIANT **out)
{
    struct ciuki_args_enum *e = ciuki_args_enum_from(iface), *copy;
    if (!out) return E_POINTER;
    if (!(copy = calloc(1, sizeof(*copy)))) return E_OUTOFMEMORY;
    *copy = *e; copy->refs = 1; *out = &copy->iface; return S_OK;
}
static const IEnumVARIANTVtbl ciuki_args_enum_vtbl = {ciuki_args_enum_query, ciuki_args_enum_addref, ciuki_args_enum_release,
    ciuki_args_enum_next, ciuki_args_enum_skip, ciuki_args_enum_reset, ciuki_args_enum_clone};
static HRESULT WINAPI ciuki_args_query(IDispatch *iface, REFIID riid, void **out)
{
    if (!out) return E_POINTER;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDispatch)) { *out = iface; return S_OK; }
    *out = NULL; return E_NOINTERFACE;
}
static ULONG WINAPI ciuki_args_addref(IDispatch *iface) { (void)iface; return 2; }
static ULONG WINAPI ciuki_args_release(IDispatch *iface) { (void)iface; return 1; }
static HRESULT WINAPI ciuki_args_typecount(IDispatch *iface, UINT *n) { (void)iface; *n = 0; return S_OK; }
static HRESULT WINAPI ciuki_args_typeinfo(IDispatch *iface, UINT i, LCID lcid, ITypeInfo **ti) { (void)iface; (void)i; (void)lcid; *ti = NULL; return E_NOTIMPL; }
static HRESULT WINAPI ciuki_args_ids(IDispatch *iface, REFIID riid, LPOLESTR *names, UINT count, LCID lcid, DISPID *ids)
{
    struct ciuki_args_object *o = (struct ciuki_args_object *)iface;
    (void)riid; (void)lcid;
    for (UINT i = 0; i < count; i++) ids[i] = DISPID_UNKNOWN;
    if (count != 1) return DISP_E_UNKNOWNNAME;
    if (ciuki_args_member_is(names[0], L"Item")) ids[0] = CIUKI_ARGS_ITEM;
    else if (ciuki_args_member_is(names[0], L"Count")) ids[0] = CIUKI_ARGS_COUNT;
    else if (ciuki_args_member_is(names[0], L"length")) ids[0] = CIUKI_ARGS_LENGTH;
    else if (o->kind == CIUKI_ARG_NAMED && ciuki_args_member_is(names[0], L"Exists")) ids[0] = CIUKI_ARGS_EXISTS;
    else if (ciuki_args_member_is(names[0], L"_NewEnum")) ids[0] = CIUKI_ARGS_NEWENUM;
    return ids[0] == DISPID_UNKNOWN ? DISP_E_UNKNOWNNAME : S_OK;
}
static HRESULT WINAPI ciuki_args_invoke(IDispatch *iface, DISPID id, REFIID riid, LCID lcid, WORD flags, DISPPARAMS *params, VARIANT *result, EXCEPINFO *info, UINT *bad)
{
    struct ciuki_args_object *o = (struct ciuki_args_object *)iface;
    (void)riid; (void)lcid; (void)info; (void)bad;
    if (!(flags & (DISPATCH_METHOD | DISPATCH_PROPERTYGET))) return DISP_E_MEMBERNOTFOUND;
    if (result) VariantInit(result);
    if (id == CIUKI_ARGS_COUNT || id == CIUKI_ARGS_LENGTH) {
        if (params && params->cArgs) return DISP_E_BADPARAMCOUNT;
        if (result) { V_VT(result) = VT_I4; V_I4(result) = (LONG)ciuki_arg_count(argums, numOfArgs, o->kind, ciuki_arg_is_path); }
        return S_OK;
    }
    if (id == CIUKI_ARGS_NEWENUM) {
        struct ciuki_args_enum *e = calloc(1, sizeof(*e));
        if (!e) return E_OUTOFMEMORY;
        e->iface.lpVtbl = &ciuki_args_enum_vtbl; e->refs = 1; e->kind = o->kind;
        if (!result) { free(e); return S_OK; }
        V_VT(result) = VT_UNKNOWN; V_UNKNOWN(result) = (IUnknown *)&e->iface; return S_OK;
    }
    if (id != CIUKI_ARGS_ITEM && id != CIUKI_ARGS_EXISTS) return DISP_E_MEMBERNOTFOUND;
    if (!params || params->cArgs != 1) return DISP_E_BADPARAMCOUNT;
    VARIANT key; VariantInit(&key);
    HRESULT hr;
    if (o->kind == CIUKI_ARG_NAMED) {
        hr = VariantChangeType(&key, &params->rgvarg[0], 0, VT_BSTR);
        if (FAILED(hr)) return hr;
        int at = ciuki_arg_find(argums, numOfArgs, V_BSTR(&key), ciuki_arg_is_path);
        VariantClear(&key);
        if (id == CIUKI_ARGS_EXISTS) { if (result) { V_VT(result) = VT_BOOL; V_BOOL(result) = at >= 0 ? VARIANT_TRUE : VARIANT_FALSE; } return S_OK; }
        if (at < 0) return E_INVALIDARG;                       /* Item of a missing key is an error: use Exists */
        if (!result) return S_OK;
        hr = ciuki_args_text(CIUKI_ARG_NAMED, at, &V_BSTR(result), FALSE);
        if (SUCCEEDED(hr)) V_VT(result) = VT_BSTR;
        return hr;
    }
    if (id == CIUKI_ARGS_EXISTS) return DISP_E_MEMBERNOTFOUND;
    hr = VariantChangeType(&key, &params->rgvarg[0], 0, VT_I4);
    if (FAILED(hr)) return hr;
    LONG index = V_I4(&key);
    int at = index >= 0 ? ciuki_arg_nth(argums, numOfArgs, CIUKI_ARG_UNNAMED, (unsigned)index, ciuki_arg_is_path) : -1;
    if (at < 0) return E_INVALIDARG;
    if (!result) return S_OK;
    hr = ciuki_args_text(CIUKI_ARG_UNNAMED, at, &V_BSTR(result), FALSE);
    if (SUCCEEDED(hr)) V_VT(result) = VT_BSTR;
    return hr;
}
static const IDispatchVtbl ciuki_args_vtbl = {ciuki_args_query, ciuki_args_addref, ciuki_args_release, ciuki_args_typecount,
    ciuki_args_typeinfo, ciuki_args_ids, ciuki_args_invoke};
/* ShowUsage echoes the usage text through the host's own Echo (a console line or a message box). */
static HRESULT ciuki_args_show_usage(void)
{
    WCHAR fallback[MAX_PATH + 16];
    const WCHAR *text = ciuki_job_usage, *base;
    if (!text) {
        base = wcsrchr(scriptFullName, L'\\');
        const WCHAR *slash = wcsrchr(scriptFullName, L'/');
        if (slash && (!base || slash > base)) base = slash;
        swprintf(fallback, ARRAY_SIZE(fallback), L"Usage: %ls", base ? base + 1 : scriptFullName);
        text = fallback;
    }
    SAFEARRAY *array = SafeArrayCreateVector(VT_VARIANT, 0, 1);
    if (!array) return E_OUTOFMEMORY;
    VARIANT item; VariantInit(&item);
    V_VT(&item) = VT_BSTR; V_BSTR(&item) = SysAllocString(text);
    if (!V_BSTR(&item)) { SafeArrayDestroy(array); return E_OUTOFMEMORY; }
    LONG zero = 0;
    HRESULT hr = SafeArrayPutElement(array, &zero, &item);
    VariantClear(&item);
    if (SUCCEEDED(hr)) hr = IHost_Echo(&host_obj, array);
    SafeArrayDestroy(array);
    return hr;
}
/* The Arguments object's extra members; DISP_E_UNKNOWNNAME / MEMBERNOTFOUND leave the pinned type information to answer. */
static HRESULT ciuki_arguments_ids(LPOLESTR name, DISPID *id)
{
    if (ciuki_args_member_is(name, L"Named")) *id = 3;
    else if (ciuki_args_member_is(name, L"Unnamed")) *id = 4;
    else if (ciuki_args_member_is(name, L"ShowUsage")) *id = 5;
    else return DISP_E_UNKNOWNNAME;
    return S_OK;
}
static HRESULT ciuki_arguments_invoke(DISPID id, WORD flags, DISPPARAMS *params, VARIANT *result)
{
    if (id < 3 || id > 5) return DISP_E_MEMBERNOTFOUND;
    if (id == 5) {
        if (params && params->cArgs) return DISP_E_BADPARAMCOUNT;
        if (!(flags & DISPATCH_METHOD)) return DISP_E_MEMBERNOTFOUND;
        if (result) VariantInit(result);
        return ciuki_args_show_usage();
    }
    if (!(flags & (DISPATCH_PROPERTYGET | DISPATCH_METHOD))) return DISP_E_MEMBERNOTFOUND;
    struct ciuki_args_object *object = id == 3 ? &ciuki_args_named : &ciuki_args_unnamed;
    object->iface.lpVtbl = (IDispatchVtbl *)&ciuki_args_vtbl; object->kind = id == 3 ? CIUKI_ARG_NAMED : CIUKI_ARG_UNNAMED;
    /* WScript.Arguments.Named("server") is the Item call (the idiom of the WSH 5.6 samples). */
    if (params && params->cArgs == 1) return ciuki_args_invoke(&object->iface, CIUKI_ARGS_ITEM, &IID_NULL, 0, DISPATCH_METHOD, params, result, NULL, NULL);
    if (params && params->cArgs) return DISP_E_BADPARAMCOUNT;
    if (result) { VariantInit(result); V_VT(result) = VT_DISPATCH; V_DISPATCH(result) = &object->iface; }
    return S_OK;
}
#endif
