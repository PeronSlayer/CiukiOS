/* Windows Script Files (.wsf) for wscript/cscript. Private host inclusion.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * fx-bc-net7 round 4 (AX-14). Behaviour from the Windows Script Host 5.6
 * documentation (Microsoft, "Using Windows Script Files (.wsf)", "<job>",
 * "<package>", "<script>", "<object>", "<reference>", "<resource>",
 * "getResource", "Running Your Scripts" for //Job:xxxx): a file holds one
 * <job>, or a <package> of jobs; //Job:id selects one, otherwise the first
 * runs. A job's <script> blocks (inline text, CDATA or src= files) run in
 * document order, each in the engine of its language; blocks of different
 * languages share their global functions and variables, <object> elements
 * are named objects of every block, <resource> texts are returned by
 * getResource(id), and <reference> brings a type library's constants into
 * the job. Errors are reported with the .wsf line numbers. */
#define CIUKI_WSF_ITEMS 96
#define CIUKI_WSF_JOBS 16
enum { CIUKI_WSF_SCRIPT = 1, CIUKI_WSF_OBJECT, CIUKI_WSF_RESOURCE, CIUKI_WSF_REFERENCE };
struct ciuki_wsf_item {
    int kind;
    unsigned job, line;               /* 1-based line of the first character of text */
    WCHAR language[32], src[MAX_PATH], id[64], progid[128], classid[64], guid[64], version[16];
    const WCHAR *text;                /* into the parsed buffer */
    size_t length;
};
struct ciuki_wsf_job { WCHAR id[64]; };
struct ciuki_wsf {
    struct ciuki_wsf_item item[CIUKI_WSF_ITEMS];
    struct ciuki_wsf_job job[CIUKI_WSF_JOBS];
    unsigned items, jobs;
};
static WCHAR ciuki_wsf_lower(WCHAR c) { return c >= L'A' && c <= L'Z' ? (WCHAR)(c + 32) : c; }
static BOOL ciuki_wsf_at(const WCHAR *p, const WCHAR *word)   /* case-insensitive prefix */
{
    for (; *word; p++, word++) if (ciuki_wsf_lower(*p) != ciuki_wsf_lower(*word)) return FALSE;
    return TRUE;
}
static BOOL ciuki_wsf_same(const WCHAR *a, const WCHAR *b)
{
    for (; *a && ciuki_wsf_lower(*a) == ciuki_wsf_lower(*b); a++, b++) {}
    return ciuki_wsf_lower(*a) == ciuki_wsf_lower(*b);
}
static BOOL ciuki_wsf_space(WCHAR c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n'; }
static BOOL ciuki_wsf_name_char(WCHAR c) { return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'_' || c == L'-' || c == L':' || c == L'.'; }
static unsigned ciuki_wsf_lines(const WCHAR *from, const WCHAR *to) { unsigned n = 0; for (; from < to; from++) n += *from == L'\n'; return n; }
/* name="value" pairs of a tag up to > or />; returns the character after the tag or NULL. */
static const WCHAR *ciuki_wsf_attr(const WCHAR *p, const WCHAR *name, WCHAR *out, size_t capacity, BOOL *found)
{
    *found = FALSE;
    if (capacity) out[0] = 0;
    while (*p) {
        while (ciuki_wsf_space(*p)) p++;
        if (*p == L'>' ) return p + 1;
        if (*p == L'/' && p[1] == L'>') return p + 2;
        if (*p == L'?' && p[1] == L'>') return p + 2;
        const WCHAR *start = p;
        while (ciuki_wsf_name_char(*p)) p++;
        if (p == start) return NULL;
        size_t length = (size_t)(p - start);
        while (ciuki_wsf_space(*p)) p++;
        if (*p != L'=') return NULL;
        p++;
        while (ciuki_wsf_space(*p)) p++;
        WCHAR quote = *p;
        if (quote != L'"' && quote != L'\'') return NULL;
        const WCHAR *value = ++p;
        while (*p && *p != quote) p++;
        if (!*p) return NULL;
        size_t n = (size_t)(p - value);
        p++;
        BOOL match = wcslen(name) == length;
        for (size_t i = 0; match && i < length; i++) match = ciuki_wsf_lower(start[i]) == ciuki_wsf_lower(name[i]);
        if (match) {
            if (n >= capacity) return NULL;
            memcpy(out, value, n * sizeof(WCHAR)); out[n] = 0; *found = TRUE;
        }
    }
    return NULL;
}
static BOOL ciuki_wsf_self_closing(const WCHAR *tag_end) { return tag_end[-2] == L'/'; }
/* The body of <script> or <resource>: CDATA or the text up to the closing tag. */
static const WCHAR *ciuki_wsf_body(const WCHAR *p, const WCHAR *closing, const WCHAR **text, size_t *length)
{
    const WCHAR *q = p;
    while (ciuki_wsf_space(*q)) q++;
    if (ciuki_wsf_at(q, L"<![CDATA[")) {
        const WCHAR *start = q + 9, *end = start;
        while (*end && !(end[0] == L']' && end[1] == L']' && end[2] == L'>')) end++;
        if (!*end) return NULL;
        *text = start; *length = (size_t)(end - start);
        q = end + 3;
        while (ciuki_wsf_space(*q)) q++;
        return ciuki_wsf_at(q, closing) ? q + wcslen(closing) : NULL;
    }
    const WCHAR *end = p;
    while (*end && !ciuki_wsf_at(end, closing)) end++;
    if (!*end) return NULL;
    *text = p; *length = (size_t)(end - p);
    return end + wcslen(closing);
}
/* 0, or the 1-based line of the first malformed element. */
static unsigned ciuki_wsf_parse(const WCHAR *text, struct ciuki_wsf *w)
{
    memset(w, 0, sizeof(*w));
    BOOL in_job = FALSE;
    const WCHAR *p = text;
    while (*p) {
        if (*p != L'<') { p++; continue; }
        unsigned line = 1 + ciuki_wsf_lines(text, p);
        if (ciuki_wsf_at(p, L"<!--")) {
            const WCHAR *end = p + 4;
            while (*end && !(end[0] == L'-' && end[1] == L'-' && end[2] == L'>')) end++;
            if (!*end) return line;
            p = end + 3; continue;
        }
        if (ciuki_wsf_at(p, L"<?") || ciuki_wsf_at(p, L"<!")) {      /* <?xml?>, <?job?>, <!DOCTYPE> */
            const WCHAR *end = p + 2;
            while (*end && *end != L'>') end++;
            if (!*end) return line;
            p = end + 1; continue;
        }
        if (ciuki_wsf_at(p, L"</job")) { in_job = FALSE; while (*p && *p != L'>') p++; if (*p) p++; continue; }
        if (p[1] == L'/') { while (*p && *p != L'>') p++; if (*p) p++; continue; }
        const WCHAR *name = p + 1, *after = name;
        while (ciuki_wsf_name_char(*after)) after++;
        size_t length = (size_t)(after - name);
        BOOL found;
        WCHAR scratch[MAX_PATH];
        const WCHAR *end = ciuki_wsf_attr(after, L"", scratch, ARRAY_SIZE(scratch), &found);
        if (!end) return line;
#define CIUKI_WSF_IS(word) (length == wcslen(word) && ciuki_wsf_at(name, word))
        if (CIUKI_WSF_IS(L"job")) {
            if (w->jobs >= CIUKI_WSF_JOBS) return line;
            ciuki_wsf_attr(after, L"id", w->job[w->jobs].id, ARRAY_SIZE(w->job[0].id), &found);
            w->jobs++; in_job = TRUE;
        } else if (CIUKI_WSF_IS(L"script") || CIUKI_WSF_IS(L"object") || CIUKI_WSF_IS(L"resource") || CIUKI_WSF_IS(L"reference")) {
            if (!in_job || w->items >= CIUKI_WSF_ITEMS) return line;
            struct ciuki_wsf_item *item = &w->item[w->items];
            item->job = w->jobs - 1;
            if (CIUKI_WSF_IS(L"script")) {
                item->kind = CIUKI_WSF_SCRIPT;
                if (!ciuki_wsf_attr(after, L"language", item->language, ARRAY_SIZE(item->language), &found)) return line;
                if (!found) wcscpy(item->language, L"JScript");
                if (!ciuki_wsf_attr(after, L"src", item->src, ARRAY_SIZE(item->src), &found)) return line;
                if (!ciuki_wsf_self_closing(end)) {
                    const WCHAR *body;
                    if (!(end = ciuki_wsf_body(end, L"</script>", &body, &item->length))) return line;
                    item->text = body; item->line = 1 + ciuki_wsf_lines(text, body);
                }
            } else if (CIUKI_WSF_IS(L"object")) {
                item->kind = CIUKI_WSF_OBJECT;
                if (!ciuki_wsf_attr(after, L"id", item->id, ARRAY_SIZE(item->id), &found) || !found) return line;
                if (!ciuki_wsf_attr(after, L"progid", item->progid, ARRAY_SIZE(item->progid), &found)) return line;
                if (!ciuki_wsf_attr(after, L"classid", item->classid, ARRAY_SIZE(item->classid), &found)) return line;
                if (!item->progid[0] && !item->classid[0]) return line;
            } else if (CIUKI_WSF_IS(L"resource")) {
                item->kind = CIUKI_WSF_RESOURCE;
                if (!ciuki_wsf_attr(after, L"id", item->id, ARRAY_SIZE(item->id), &found) || !found) return line;
                if (ciuki_wsf_self_closing(end)) item->text = L"", item->length = 0;
                else {
                    const WCHAR *body;
                    if (!(end = ciuki_wsf_body(end, L"</resource>", &body, &item->length))) return line;
                    item->text = body; item->line = 1 + ciuki_wsf_lines(text, body);
                }
            } else {
                item->kind = CIUKI_WSF_REFERENCE;
                if (!ciuki_wsf_attr(after, L"object", item->progid, ARRAY_SIZE(item->progid), &found)) return line;
                if (!ciuki_wsf_attr(after, L"guid", item->guid, ARRAY_SIZE(item->guid), &found)) return line;
                if (!ciuki_wsf_attr(after, L"version", item->version, ARRAY_SIZE(item->version), &found)) return line;
                if (!item->progid[0] && !item->guid[0]) return line;
            }
            w->items++;
        }
#undef CIUKI_WSF_IS
        p = end;
    }
    return w->jobs ? 0 : 1;
}
/* //Job:id (case-insensitive), else the first job; -1 when there is no such job. */
static int ciuki_wsf_job_find(const struct ciuki_wsf *w, const WCHAR *id)
{
    if (!w->jobs) return -1;
    if (!id || !id[0]) return 0;
    for (unsigned i = 0; i < w->jobs; i++) if (ciuki_wsf_same(w->job[i].id, id)) return (int)i;
    return -1;
}
/* The script engine ProgID of a language attribute. */
static const WCHAR *ciuki_wsf_engine_progid(const WCHAR *language)
{
    if (ciuki_wsf_same(language, L"JavaScript") || ciuki_wsf_same(language, L"JScript")) return L"JScript";
    if (ciuki_wsf_same(language, L"VBS") || ciuki_wsf_same(language, L"VBScript")) return L"VBScript";
    return language;
}
/* One type library constant as a declaration in the language of an engine
 * ("var name = value;" or "Const name = value"); FALSE when it does not fit. */
static BOOL ciuki_wsf_constant_text(BOOL vbscript, const WCHAR *name, const WCHAR *value, BOOL quoted, WCHAR *out, size_t capacity)
{
    size_t o = 0;
#define CIUKI_PUT(c) do { if (o + 1 >= capacity) return FALSE; out[o++] = (c); } while (0)
    for (const WCHAR *s = vbscript ? L"Const " : L"var "; *s; s++) CIUKI_PUT(*s);
    for (const WCHAR *s = name; *s; s++) CIUKI_PUT(*s);
    for (const WCHAR *s = L" = "; *s; s++) CIUKI_PUT(*s);
    if (quoted) CIUKI_PUT(L'"');
    for (const WCHAR *s = value; *s; s++) {
        if (quoted && *s == L'"') { CIUKI_PUT(vbscript ? L'"' : L'\\'); CIUKI_PUT(L'"'); }
        else if (quoted && !vbscript && *s == L'\\') { CIUKI_PUT(L'\\'); CIUKI_PUT(L'\\'); }
        else if (quoted && (*s == L'\r' || *s == L'\n')) CIUKI_PUT(L' ');
        else CIUKI_PUT(*s);
    }
    if (quoted) CIUKI_PUT(L'"');
    if (!vbscript) CIUKI_PUT(L';');
    CIUKI_PUT(L'\r'); CIUKI_PUT(L'\n');
    out[o] = 0;
#undef CIUKI_PUT
    return TRUE;
}

#ifndef CIUKI_WSH_WSF_HOST
/* ---- running a job (the wscript/cscript build) ---- */
#define CIUKI_WSF_ENGINES 8
#define CIUKI_WSF_OBJECTS 32
static struct ciuki_wsf *ciuki_wsf_doc;
static unsigned ciuki_wsf_current;
static struct { const struct ciuki_wsf_item *item; IDispatch *object; } ciuki_wsf_objects[CIUKI_WSF_OBJECTS];
static unsigned ciuki_wsf_object_count;
static struct { const WCHAR *progid; IActiveScript *script; IActiveScriptParse *parser; IDispatch *global; } ciuki_wsf_engines[CIUKI_WSF_ENGINES];
static unsigned ciuki_wsf_engine_count;

/* getResource(id), a global function of every block of the job. */
static HRESULT WINAPI ciuki_res_query(IDispatch *iface, REFIID riid, void **out)
{
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDispatch)) { *out = iface; return S_OK; }
    *out = NULL; return E_NOINTERFACE;
}
static ULONG WINAPI ciuki_res_addref(IDispatch *iface) { (void)iface; return 2; }
static ULONG WINAPI ciuki_res_release(IDispatch *iface) { (void)iface; return 1; }
static HRESULT WINAPI ciuki_res_count(IDispatch *iface, UINT *n) { (void)iface; *n = 0; return S_OK; }
static HRESULT WINAPI ciuki_res_typeinfo(IDispatch *iface, UINT i, LCID lcid, ITypeInfo **ti) { (void)iface; (void)i; (void)lcid; *ti = NULL; return E_NOTIMPL; }
static HRESULT WINAPI ciuki_res_ids(IDispatch *iface, REFIID riid, LPOLESTR *names, UINT count, LCID lcid, DISPID *ids)
{
    (void)iface; (void)riid; (void)lcid;
    if (count != 1 || !ciuki_wsf_same(names[0], L"getResource")) { for (UINT i = 0; i < count; i++) ids[i] = DISPID_UNKNOWN; return DISP_E_UNKNOWNNAME; }
    ids[0] = 1; return S_OK;
}
static HRESULT WINAPI ciuki_res_invoke(IDispatch *iface, DISPID id, REFIID riid, LCID lcid, WORD flags, DISPPARAMS *params, VARIANT *result, EXCEPINFO *info, UINT *bad)
{
    (void)iface; (void)riid; (void)lcid; (void)info; (void)bad;
    if (id != 1) return DISP_E_MEMBERNOTFOUND;
    if (!(flags & DISPATCH_METHOD)) return DISP_E_MEMBERNOTFOUND;
    if (!params || params->cArgs != 1) return DISP_E_BADPARAMCOUNT;
    VARIANT name; VariantInit(&name);
    HRESULT hr = VariantChangeType(&name, &params->rgvarg[0], 0, VT_BSTR);
    if (FAILED(hr)) return hr;
    const struct ciuki_wsf_item *found = NULL;
    for (unsigned i = 0; i < ciuki_wsf_doc->items && !found; i++) {
        const struct ciuki_wsf_item *item = &ciuki_wsf_doc->item[i];
        if (item->kind == CIUKI_WSF_RESOURCE && item->job == ciuki_wsf_current && !wcscmp(item->id, V_BSTR(&name))) found = item;
    }
    VariantClear(&name);
    if (!found) return E_INVALIDARG;
    if (result) { V_VT(result) = VT_BSTR; V_BSTR(result) = SysAllocStringLen(found->text, (UINT)found->length); if (!V_BSTR(result)) return E_OUTOFMEMORY; }
    return S_OK;
}
static const IDispatchVtbl ciuki_res_vtbl = {ciuki_res_query, ciuki_res_addref, ciuki_res_release, ciuki_res_count, ciuki_res_typeinfo, ciuki_res_ids, ciuki_res_invoke};
static IDispatch ciuki_wsf_resources = {(IDispatchVtbl *)&ciuki_res_vtbl};

/* Named items of a .wsf job for the script site (ActiveScriptSite_GetItemInfo). */
static HRESULT ciuki_wsf_item_info(LPCOLESTR name, DWORD mask, IUnknown **unk, ITypeInfo **ti)
{
    IDispatch *found = NULL;
    if (!ciuki_wsf_doc) return TYPE_E_ELEMENTNOTFOUND;
    if (!wcscmp(name, L"ciuki_wsf_resources")) found = &ciuki_wsf_resources;
    for (unsigned i = 0; !found && i < ciuki_wsf_object_count; i++) if (!wcscmp(ciuki_wsf_objects[i].item->id, name)) found = ciuki_wsf_objects[i].object;
    for (unsigned i = 0; !found && i < ciuki_wsf_engine_count; i++) {
        WCHAR item[32]; swprintf(item, ARRAY_SIZE(item), L"ciuki_wsf_engine%u", i);
        if (!wcscmp(item, name)) found = ciuki_wsf_engines[i].global;
    }
    if (!found) return TYPE_E_ELEMENTNOTFOUND;
    if (mask & SCRIPTINFO_ITYPEINFO) { *ti = NULL; if (found != &ciuki_wsf_resources && FAILED(IDispatch_GetTypeInfo(found, 0, 0, ti))) *ti = NULL; }
    if (mask & SCRIPTINFO_IUNKNOWN) { IDispatch_AddRef(found); *unk = (IUnknown *)found; }
    return S_OK;
}
static void ciuki_wsf_report(const WCHAR *text)
{
    ciuki_script_failed = 1;
    if (wshInteractive) { MessageBoxW(NULL, text, L"Windows Script Host", MB_OK | MB_ICONERROR); return; }
    int n = WideCharToMultiByte(CP_ACP, 0, text, -1, NULL, 0, NULL, NULL);
    char *bytes = n > 0 ? malloc(n + 2) : NULL; DWORD wrote;
    if (!bytes) return;
    WideCharToMultiByte(CP_ACP, 0, text, -1, bytes, n, NULL, NULL);
    bytes[n - 1] = '\r'; bytes[n] = '\n';
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), bytes, n + 1, &wrote, NULL);
    free(bytes);
}
/* A file's text: UTF-16LE or UTF-8 with their byte order marks, else the ANSI code page. */
static WCHAR *ciuki_wsf_read(const WCHAR *path)
{
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return NULL;
    DWORD size = GetFileSize(file, NULL), got = 0;
    BYTE *bytes = size < 0x1000000 ? malloc(size + 2) : NULL;
    BOOL ok = bytes && ReadFile(file, bytes, size, &got, NULL) && got == size;
    CloseHandle(file);
    if (!ok) { free(bytes); return NULL; }
    WCHAR *text = NULL;
    if (size >= 2 && bytes[0] == 0xff && bytes[1] == 0xfe) {
        DWORD chars = (size - 2) / 2;
        if ((text = malloc((chars + 1) * sizeof(WCHAR)))) { memcpy(text, bytes + 2, chars * sizeof(WCHAR)); text[chars] = 0; }
    } else {
        UINT cp = CP_ACP; DWORD skip = 0;
        if (size >= 3 && bytes[0] == 0xef && bytes[1] == 0xbb && bytes[2] == 0xbf) cp = CP_UTF8, skip = 3;
        int chars = MultiByteToWideChar(cp, 0, (const char *)bytes + skip, (int)(size - skip), NULL, 0);
        if (chars >= 0 && (text = malloc((chars + 1) * sizeof(WCHAR)))) { MultiByteToWideChar(cp, 0, (const char *)bytes + skip, (int)(size - skip), text, chars); text[chars] = 0; }
    }
    free(bytes);
    return text;
}
/* A <reference>'s type library constants in one engine. */
static void ciuki_wsf_reference(const struct ciuki_wsf_item *item, unsigned engine, BOOL vbscript)
{
    GUID library; WORD major = 1, minor = 0;
    if (item->guid[0]) { if (FAILED(CLSIDFromString(item->guid, &library))) return; }
    else {
        CLSID cls; WCHAR key[96], value[64]; LONG size = sizeof(value);
        if (FAILED(CLSIDFromProgID(item->progid, &cls))) return;
        WCHAR text[40]; StringFromGUID2(&cls, text, ARRAY_SIZE(text));
        swprintf(key, ARRAY_SIZE(key), L"CLSID\\%ls\\TypeLib", text);
        if (RegQueryValueW(HKEY_CLASSES_ROOT, key, value, &size) || FAILED(CLSIDFromString(value, &library))) return;
    }
    if (item->version[0]) { major = (WORD)wcstoul(item->version, NULL, 10); const WCHAR *dot = wcschr(item->version, L'.'); if (dot) minor = (WORD)wcstoul(dot + 1, NULL, 10); }
    ITypeLib *lib;
    if (FAILED(LoadRegTypeLib(&library, major, minor, LOCALE_NEUTRAL, &lib))) return;
    for (UINT t = 0, types = ITypeLib_GetTypeInfoCount(lib); t < types; t++) {
        ITypeInfo *info; TYPEATTR *attr;
        if (FAILED(ITypeLib_GetTypeInfo(lib, t, &info))) continue;
        if (SUCCEEDED(ITypeInfo_GetTypeAttr(info, &attr))) {
            for (UINT v = 0; (attr->typekind == TKIND_ENUM || attr->typekind == TKIND_MODULE) && v < attr->cVars; v++) {
                VARDESC *desc; BSTR name = NULL;
                if (FAILED(ITypeInfo_GetVarDesc(info, v, &desc))) continue;
                VARIANT value; VariantInit(&value);
                if (desc->varkind == VAR_CONST && SUCCEEDED(ITypeInfo_GetDocumentation(info, desc->memid, &name, NULL, NULL, NULL))
                    && SUCCEEDED(VariantChangeType(&value, desc->lpvarValue, 0, VT_BSTR))) {
                    WCHAR line[512];
                    BOOL quoted = V_VT(desc->lpvarValue) == VT_BSTR;
                    if (ciuki_wsf_constant_text(vbscript, name, V_BSTR(&value), quoted, line, ARRAY_SIZE(line)))
                        IActiveScriptParse_ParseScriptText(ciuki_wsf_engines[engine].parser, line, NULL, NULL, NULL, 0, 0, 0, NULL, NULL);
                }
                VariantClear(&value); SysFreeString(name);
                ITypeInfo_ReleaseVarDesc(info, desc);
            }
            ITypeInfo_ReleaseTypeAttr(info, attr);
        }
        ITypeInfo_Release(info);
    }
    ITypeLib_Release(lib);
}
/* The engine of a language, created and started on first use. */
static int ciuki_wsf_engine(const WCHAR *language)
{
    const WCHAR *progid = ciuki_wsf_engine_progid(language);
    for (unsigned i = 0; i < ciuki_wsf_engine_count; i++) if (ciuki_wsf_same(ciuki_wsf_engines[i].progid, progid)) return (int)i;
    if (ciuki_wsf_engine_count >= CIUKI_WSF_ENGINES) return -1;
    CLSID cls; IActiveScript *script; IActiveScriptParse *parser;
    if (FAILED(CLSIDFromProgID(progid, &cls)) || !create_engine(&cls, &script, &parser)) return -1;
    unsigned at = ciuki_wsf_engine_count;
    HRESULT hr = IActiveScript_SetScriptSite(script, &script_site);
    if (SUCCEEDED(hr)) hr = IActiveScriptParse_InitNew(parser);
    if (SUCCEEDED(hr)) hr = IActiveScript_AddNamedItem(script, L"WScript", SCRIPTITEM_ISVISIBLE);
    if (SUCCEEDED(hr)) hr = IActiveScript_AddNamedItem(script, L"WSH", SCRIPTITEM_ISVISIBLE);
    for (unsigned i = 0; SUCCEEDED(hr) && i < ciuki_wsf_object_count; i++) hr = IActiveScript_AddNamedItem(script, ciuki_wsf_objects[i].item->id, SCRIPTITEM_ISVISIBLE);
    if (SUCCEEDED(hr)) hr = IActiveScript_AddNamedItem(script, L"ciuki_wsf_resources", SCRIPTITEM_ISVISIBLE | SCRIPTITEM_GLOBALMEMBERS);
    for (unsigned i = 0; SUCCEEDED(hr) && i < at; i++) {                 /* the other languages' globals */
        WCHAR item[32]; swprintf(item, ARRAY_SIZE(item), L"ciuki_wsf_engine%u", i);
        if (ciuki_wsf_engines[i].global) hr = IActiveScript_AddNamedItem(script, item, SCRIPTITEM_ISVISIBLE | SCRIPTITEM_GLOBALMEMBERS);
    }
    if (SUCCEEDED(hr)) hr = IActiveScript_SetScriptState(script, SCRIPTSTATE_STARTED);
    if (FAILED(hr)) { IActiveScriptParse_Release(parser); IActiveScript_Close(script); IActiveScript_Release(script); return -1; }
    ciuki_wsf_engines[at].progid = progid; ciuki_wsf_engines[at].script = script; ciuki_wsf_engines[at].parser = parser;
    if (FAILED(IActiveScript_GetScriptDispatch(script, NULL, &ciuki_wsf_engines[at].global))) ciuki_wsf_engines[at].global = NULL;
    ciuki_wsf_engine_count++;
    if (!at) ciuki_active_script = script;
    if (ciuki_wsf_engines[at].global) {
        WCHAR item[32]; swprintf(item, ARRAY_SIZE(item), L"ciuki_wsf_engine%u", at);
        for (unsigned i = 0; i < at; i++) IActiveScript_AddNamedItem(ciuki_wsf_engines[i].script, item, SCRIPTITEM_ISVISIBLE | SCRIPTITEM_GLOBALMEMBERS);
    }
    BOOL vbscript = ciuki_wsf_same(progid, L"VBScript");
    for (unsigned i = 0; i < ciuki_wsf_doc->items; i++)
        if (ciuki_wsf_doc->item[i].kind == CIUKI_WSF_REFERENCE && ciuki_wsf_doc->item[i].job == ciuki_wsf_current) ciuki_wsf_reference(&ciuki_wsf_doc->item[i], at, vbscript);
    return (int)at;
}
static int ciuki_wsf_main(const WCHAR *filename)
{
    WCHAR message[MAX_PATH + 160];
    WCHAR *text = ciuki_wsf_read(filename);
    struct ciuki_wsf *doc = calloc(1, sizeof(*doc));
    if (!text || !doc) {
        swprintf(message, ARRAY_SIZE(message), L"Windows Script Host: cannot read %ls", filename);
        ciuki_wsf_report(message); free(text); free(doc); return 1;
    }
    unsigned bad = ciuki_wsf_parse(text, doc);
    int job = bad ? -1 : ciuki_wsf_job_find(doc, ciuki_job);
    if (bad) swprintf(message, ARRAY_SIZE(message), L"%ls(%u, 1) Windows Script Host: the Windows Script File is not well formed", filename, bad);
    else if (job < 0) swprintf(message, ARRAY_SIZE(message), L"Windows Script Host: Unable to find job \"%ls\" in %ls", ciuki_job, filename);
    if (bad || job < 0) { ciuki_wsf_report(message); free(text); free(doc); return 1; }
    ciuki_wsf_doc = doc; ciuki_wsf_current = (unsigned)job;
    if (!load_typelib()) { free(text); free(doc); ciuki_wsf_doc = NULL; return 1; }
    for (unsigned i = 0; i < doc->items && !ciuki_script_failed; i++) {
        const struct ciuki_wsf_item *item = &doc->item[i];
        if (item->kind != CIUKI_WSF_OBJECT || item->job != (unsigned)job || ciuki_wsf_object_count >= CIUKI_WSF_OBJECTS) continue;
        CLSID cls; IDispatch *object = NULL;
        const WCHAR *classid = item->classid;
        if (ciuki_wsf_at(classid, L"clsid:")) classid += 6;
        WCHAR braced[48];
        if (classid[0] && classid[0] != L'{') { swprintf(braced, ARRAY_SIZE(braced), L"{%ls}", classid); classid = braced; }
        HRESULT hr = classid[0] ? CLSIDFromString(classid, &cls) : CLSIDFromProgID(item->progid, &cls);
        if (SUCCEEDED(hr)) hr = CoCreateInstance(&cls, NULL, CLSCTX_INPROC_SERVER | CLSCTX_LOCAL_SERVER, &IID_IDispatch, (void **)&object);
        if (FAILED(hr)) {
            swprintf(message, ARRAY_SIZE(message), L"Windows Script Host: cannot create object \"%ls\" (0x%08lX)", item->id, (unsigned long)hr);
            ciuki_wsf_report(message); break;
        }
        ciuki_wsf_objects[ciuki_wsf_object_count].item = item; ciuki_wsf_objects[ciuki_wsf_object_count++].object = object;
    }
    if (ciuki_logo && !ciuki_script_failed) { static const char banner[] = "CiukiOS Windows Script Host\r\n"; DWORD wrote; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), banner, sizeof(banner) - 1, &wrote, NULL); }
    HANDLE watch = ciuki_script_failed ? NULL : ciuki_watch_begin();
    if (!watch && !ciuki_script_failed) ciuki_script_failed = 1;
    WCHAR folder[MAX_PATH]; wcscpy(folder, scriptFullName);
    WCHAR *slash = wcsrchr(folder, L'\\'); if (slash) slash[1] = 0;
    for (unsigned i = 0; i < doc->items && !ciuki_script_failed; i++) {
        const struct ciuki_wsf_item *item = &doc->item[i];
        if (item->kind != CIUKI_WSF_SCRIPT || item->job != (unsigned)job) continue;
        int engine = ciuki_wsf_engine(item->language);
        if (engine < 0) {
            swprintf(message, ARRAY_SIZE(message), L"%ls(%u, 1) Windows Script Host: cannot find the script engine \"%ls\"", scriptFullName, item->line, item->language);
            ciuki_wsf_report(message); break;
        }
        BSTR code = NULL; ULONG line = item->line ? item->line : 1;
        if (item->src[0]) {
            WCHAR path[MAX_PATH * 2];
            if (item->src[1] == L':' || item->src[0] == L'\\') wcscpy(path, item->src);
            else swprintf(path, ARRAY_SIZE(path), L"%ls%ls", folder, item->src);
            WCHAR *file = ciuki_wsf_read(path);
            if (!file) { swprintf(message, ARRAY_SIZE(message), L"Windows Script Host: cannot read the script file %ls", path); ciuki_wsf_report(message); break; }
            code = SysAllocString(file); free(file); line = 1;
        } else code = SysAllocStringLen(item->text ? item->text : L"", (UINT)item->length);
        if (!code) { ciuki_script_failed = 1; break; }
        HRESULT hr = IActiveScriptParse_ParseScriptText(ciuki_wsf_engines[engine].parser, code, NULL, NULL, NULL, 0, line,
                                                        SCRIPTTEXT_HOSTMANAGESSOURCE | SCRIPTTEXT_ISVISIBLE, NULL, NULL);
        SysFreeString(code);
        if (FAILED(hr)) ciuki_script_failed = 1;
    }
    if (watch) ciuki_watch_end(watch);
    ciuki_disconnect_all();
    for (unsigned i = 0; i < ciuki_wsf_engine_count; i++) {
        IActiveScript_Close(ciuki_wsf_engines[i].script);
        if (ciuki_wsf_engines[i].global) IDispatch_Release(ciuki_wsf_engines[i].global);
        IActiveScriptParse_Release(ciuki_wsf_engines[i].parser); IActiveScript_Release(ciuki_wsf_engines[i].script);
    }
    ciuki_active_script = NULL; ciuki_wsf_engine_count = 0;
    for (unsigned i = 0; i < ciuki_wsf_object_count; i++) IDispatch_Release(ciuki_wsf_objects[i].object);
    ciuki_wsf_object_count = 0;
    ITypeInfo_Release(host_ti);
    ciuki_wsf_doc = NULL;
    free(doc); free(text);
    return ciuki_script_failed ? 1 : 0;
}
#endif
