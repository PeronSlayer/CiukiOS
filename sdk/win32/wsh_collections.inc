/* Authored Automation snapshots for the pinned Wine WSH. LGPL-2.1-or-later.
 * Included by shell.c after its Windows declarations. No exported symbols. */
struct ciuki_enum {
    IEnumVARIANT iface;
    LONG refs;
    ULONG count, position;
    BSTR *items;
};
static HRESULT ciuki_enum_create(BSTR *, ULONG, ULONG, IUnknown **);
static struct ciuki_enum *ciuki_enum_from(IEnumVARIANT *iface)
{ return CONTAINING_RECORD(iface, struct ciuki_enum, iface); }
static HRESULT WINAPI ciuki_enum_query(IEnumVARIANT *iface, REFIID id, void **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    if (!IsEqualIID(id, &IID_IUnknown) && !IsEqualIID(id, &IID_IEnumVARIANT)) return E_NOINTERFACE;
    *out = iface; IEnumVARIANT_AddRef(iface); return S_OK;
}
static ULONG WINAPI ciuki_enum_addref(IEnumVARIANT *iface)
{ return InterlockedIncrement(&ciuki_enum_from(iface)->refs); }
static ULONG WINAPI ciuki_enum_release(IEnumVARIANT *iface)
{
    struct ciuki_enum *e = ciuki_enum_from(iface);
    LONG refs = InterlockedDecrement(&e->refs);
    if (!refs) {
        for (ULONG i = 0; i < e->count; i++) SysFreeString(e->items[i]);
        free(e->items); free(e);
    }
    return refs;
}
static HRESULT WINAPI ciuki_enum_next(IEnumVARIANT *iface, ULONG count, VARIANT *out, ULONG *fetched)
{
    struct ciuki_enum *e = ciuki_enum_from(iface);
    if (fetched) *fetched = 0;
    if ((!fetched && count != 1) || (!out && count)) return E_POINTER;
    ULONG n = min(count, e->count - e->position), i;
    for (i = 0; i < n; i++) {
        VariantInit(out + i);
        V_BSTR(out + i) = SysAllocString(e->items[e->position + i]);
        if (!V_BSTR(out + i)) {
            while (i) VariantClear(out + --i);
            return E_OUTOFMEMORY;
        }
        V_VT(out + i) = VT_BSTR;
    }
    e->position += n;
    if (fetched) *fetched = n;
    return n == count ? S_OK : S_FALSE;
}
static HRESULT WINAPI ciuki_enum_skip(IEnumVARIANT *iface, ULONG count)
{
    struct ciuki_enum *e = ciuki_enum_from(iface);
    ULONG n = min(count, e->count - e->position);
    e->position += n; return n == count ? S_OK : S_FALSE;
}
static HRESULT WINAPI ciuki_enum_reset(IEnumVARIANT *iface)
{ ciuki_enum_from(iface)->position = 0; return S_OK; }
static HRESULT WINAPI ciuki_enum_clone(IEnumVARIANT *iface, IEnumVARIANT **out)
{
    struct ciuki_enum *e = ciuki_enum_from(iface);
    return ciuki_enum_create(e->items, e->count, e->position, (IUnknown **)out);
}
static const IEnumVARIANTVtbl ciuki_enum_vtable = {
    ciuki_enum_query, ciuki_enum_addref, ciuki_enum_release, ciuki_enum_next,
    ciuki_enum_skip, ciuki_enum_reset, ciuki_enum_clone
};
static HRESULT ciuki_enum_create(BSTR *items, ULONG count, ULONG position, IUnknown **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    struct ciuki_enum *e = calloc(1, sizeof(*e));
    if (!e) return E_OUTOFMEMORY;
    e->iface.lpVtbl = &ciuki_enum_vtable; e->refs = 1;
    if (count && !(e->items = calloc(count, sizeof(*items)))) { free(e); return E_OUTOFMEMORY; }
    for (; e->count < count; e->count++) {
        e->items[e->count] = SysAllocString(items[e->count]);
        if (!e->items[e->count]) { ciuki_enum_release(&e->iface); return E_OUTOFMEMORY; }
    }
    e->position = min(position, count); *out = (IUnknown *)&e->iface; return S_OK;
}
static HRESULT ciuki_environment_enum(IUnknown **out)
{
    if (!out) return E_POINTER;
    *out = NULL;
    WCHAR *block = GetEnvironmentStringsW();
    if (!block) return HRESULT_FROM_WIN32(GetLastError());
    /* Count and copy the same retained snapshot: the live environment may
     * grow or shrink arbitrarily between independent calls. */
    ULONG count = 0;
    for (WCHAR *p = block; *p; p += lstrlenW(p) + 1) if (*p != '=') count++;
    BSTR *items = count ? calloc(count, sizeof(*items)) : NULL;
    if (count && !items) { FreeEnvironmentStringsW(block); return E_OUTOFMEMORY; }
    HRESULT hr = S_OK;
    ULONG n = 0;
    for (WCHAR *p = block; *p; p += lstrlenW(p) + 1) if (*p != '=') {
        items[n] = SysAllocString(p);
        if (!items[n]) { hr = E_OUTOFMEMORY; break; } n++;
    }
    FreeEnvironmentStringsW(block);
    if (SUCCEEDED(hr)) hr = ciuki_enum_create(items, n, 0, out);
    for (ULONG i = 0; i < n; i++) SysFreeString(items[i]);
    free(items); return hr;
}
static const struct { const WCHAR *name; int csidl; } ciuki_folders[] = {
    {L"AllUsersDesktop", CSIDL_COMMON_DESKTOPDIRECTORY}, {L"AllUsersStartMenu", CSIDL_COMMON_STARTMENU},
    {L"AllUsersPrograms", CSIDL_COMMON_PROGRAMS}, {L"AllUsersStartup", CSIDL_COMMON_STARTUP},
    {L"Desktop", CSIDL_DESKTOPDIRECTORY}, {L"Favorites", CSIDL_FAVORITES},
    {L"Fonts", CSIDL_FONTS}, {L"MyDocuments", CSIDL_PERSONAL}, {L"NetHood", CSIDL_NETHOOD},
    {L"PrintHood", CSIDL_PRINTHOOD}, {L"Programs", CSIDL_PROGRAMS}, {L"Recent", CSIDL_RECENT},
    {L"SendTo", CSIDL_SENDTO}, {L"StartMenu", CSIDL_STARTMENU}, {L"Startup", CSIDL_STARTUP},
    {L"Templates", CSIDL_TEMPLATES}
};
static HRESULT ciuki_folder_item(VARIANT *index, VARIANT *out)
{
    if (!index || !out) return E_POINTER;
    unsigned i = ARRAY_SIZE(ciuki_folders);
    if (V_VT(index) == VT_BSTR) {
        if (!V_BSTR(index)) return E_INVALIDARG;
        for (i = 0; i < ARRAY_SIZE(ciuki_folders); i++) if (!wcsicmp(V_BSTR(index), ciuki_folders[i].name)) break;
        if(i==ARRAY_SIZE(ciuki_folders)){VariantInit(out);return S_OK;}
    } else {
        VARIANT v; VariantInit(&v);
        HRESULT hr = VariantChangeType(&v, index, 0, VT_I4);
        if (FAILED(hr)) return hr;
        if (V_I4(&v) >= 0) i = V_I4(&v);
        VariantClear(&v);
    }
    if (i >= ARRAY_SIZE(ciuki_folders)) return DISP_E_BADINDEX;
    WCHAR path[MAX_PATH] = {0};
    HRESULT hr = SHGetFolderPathW(NULL, ciuki_folders[i].csidl, NULL, SHGFP_TYPE_CURRENT, path);
    if (FAILED(hr)) {VariantInit(out);return hr==E_OUTOFMEMORY?hr:S_OK;} /* unavailable optional folder */
    VariantInit(out); V_BSTR(out) = SysAllocString(path);
    if (!V_BSTR(out)) return E_OUTOFMEMORY;
    V_VT(out) = VT_BSTR; return S_OK;
}
static HRESULT ciuki_folders_enum(IUnknown **out)
{
    if(!out)return E_POINTER;*out=NULL;
    BSTR items[ARRAY_SIZE(ciuki_folders)]={0};HRESULT hr=S_OK;unsigned count=0;
    for (; count < ARRAY_SIZE(items); count++) {
        VARIANT index,value;VariantInit(&index);VariantInit(&value);
        V_VT(&index)=VT_I4;V_I4(&index)=count;hr=ciuki_folder_item(&index,&value);
        if(FAILED(hr))break;
        items[count]=V_VT(&value)==VT_BSTR?V_BSTR(&value):SysAllocString(L"");
        if(!items[count]){hr=E_OUTOFMEMORY;break;}
    }
    if(SUCCEEDED(hr))hr=ciuki_enum_create(items,count,0,out);
    for(unsigned i=0;i<count;i++)SysFreeString(items[i]);return hr;
}
static const struct { const WCHAR *name; unsigned code; } ciuki_keys[]={
    {L"BACKSPACE",8},{L"TAB",9},{L"ENTER",13},{L"ESC",27},{L"SPACE",32},
    {L"PAGEUP",33},{L"PAGEDOWN",34},{L"END",35},{L"HOME",36},
    {L"LEFT",37},{L"UP",38},{L"RIGHT",39},{L"DOWN",40},{L"INSERT",45},{L"DELETE",46}
};
static HRESULT ciuki_hotkey_parse(const WCHAR *text,unsigned short *out)
{
    if(!text||!out)return E_POINTER;
    unsigned modifiers=0,key=0;
    while(*text) {
        WCHAR token[32];unsigned n=0;
        while(*text && *text!='+') {
            if(n==ARRAY_SIZE(token)-1)return E_INVALIDARG;
            WCHAR c=*text++;token[n++]=c>='a'&&c<='z'?c-32:c;
        }
        token[n]=0;
        if(!n)return E_INVALIDARG;
        if(!wcsicmp(token,L"ALT"))modifiers|=4;
        else if(!wcsicmp(token,L"CTRL"))modifiers|=2;
        else if(!wcsicmp(token,L"SHIFT"))modifiers|=1;
        else {
            if(key)return E_INVALIDARG;
            if(n==1 && ((token[0]>='A'&&token[0]<='Z')||(token[0]>='0'&&token[0]<='9')))key=token[0];
            else if(token[0]=='F') {
                unsigned f=0;
                for(unsigned i=1;i<n;i++){if(token[i]<'0'||token[i]>'9')return E_INVALIDARG;f=f*10+token[i]-'0';}
                if(f<1||f>24)return E_INVALIDARG;key=111+f;
            } else for(unsigned i=0;i<ARRAY_SIZE(ciuki_keys);i++)if(!wcsicmp(token,ciuki_keys[i].name))key=ciuki_keys[i].code;
            if(!key)return E_INVALIDARG;
        }
        if(*text && !*++text)return E_INVALIDARG;
    }
    if(modifiers&&!key)return E_INVALIDARG;
    *out=(unsigned short)(key|(modifiers<<8));return S_OK;
}
static HRESULT ciuki_hotkey_format(unsigned short code,BSTR *out)
{
    if(!out)return E_POINTER;*out=NULL;
    WCHAR text[80];unsigned at=0,key=code&255;
    if(!key){*out=SysAllocString(L"");return *out?S_OK:E_OUTOFMEMORY;}
    static const WCHAR *const prefixes[]={L"SHIFT+",L"CTRL+",L"ALT+"};
    for(int i=2;i>=0;i--)if(code&(256u<<i))for(const WCHAR *p=prefixes[i];*p;p++)text[at++]=*p;
    if((key>='A'&&key<='Z')||(key>='0'&&key<='9'))text[at++]=(WCHAR)key;
    else if(key>=112 && key<=135) {
        unsigned f=key-111;text[at++]='F';if(f>=10)text[at++]=(WCHAR)('0'+f/10);text[at++]=(WCHAR)('0'+f%10);
    } else {
        const WCHAR *name=NULL;
        for(unsigned i=0;i<ARRAY_SIZE(ciuki_keys);i++)if(ciuki_keys[i].code==key)name=ciuki_keys[i].name;
        if(!name)return E_INVALIDARG;
        while(*name)text[at++]=*name++;
    }
    text[at]=0;*out=SysAllocString(text);return *out?S_OK:E_OUTOFMEMORY;
}
