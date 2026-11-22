/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#include <w32/ldr.h>
#include <w32/shims.h>
#include "../../../src/probes/win32_play/notify.h"
enum { M_MAPPING = 1, M_BOUND, M_ATTACHING, M_READY };
static int error(struct w32_loader *l, ULONG code, const char *reason, const char *module,
                 const char *symbol) {
    if (!l->error.reason) {
        l->error.code = code;
        l->error.reason = reason;
        w32_copy_string(l->error.module, sizeof(l->error.module), module ? module : "");
        w32_copy_string(l->error.symbol, sizeof(l->error.symbol), symbol ? symbol : "");
        char detail[512];
        ULONG n = w32_strlen(reason);
        w32_copy_string(detail, sizeof(detail), reason);
        if (symbol && *symbol && n + 2 + w32_strlen(symbol) < sizeof(detail)) {
            detail[n++] = ':';
            w32_copy_string(detail + n, sizeof(detail) - n, symbol);
        }
        w32_diag("load", module ? module : "", detail);
    }
    return 0;
}
/* fx-gamesquit round 4: one "[win32] module" record (kernel
 * diagnostics.c) for a module placed away from its preferred base: name,
 * preferred base, actual base and SizeOfImage, which the profile tools
 * (scripts/symbol_map.py) need to resolve addresses inside it. Built-ins
 * always load at their manifest bases, so the record is rare. */
static void module_record(const struct w32_module *m) {
    static const char digits[] = "0123456789abcdef";
    char detail[40] = "relocated";
    ULONG values[3] = {m->pe.preferred, (ULONG)(uintptr_t)m->pe.image, m->pe.size}, at = 9;
    for (unsigned k = 0; k < 3; k++) {
        detail[at++] = ':';
        for (int shift = 28; shift >= 0; shift -= 4)
            detail[at++] = digits[(values[k] >> shift) & 15];
    }
    detail[at] = 0;
    w32_diag("module", m->name, detail);
}
static void clear_error(struct w32_loader *l) {
    w32_fill(&l->error, 0, sizeof(l->error));
}
static const char *basename(const char *p) {
    const char *n = p;
    for (; *p; p++)
        if (*p == '\\' || *p == '/')
            n = p + 1;
    return n;
}
static int fullpath(const char *p) {
    for (; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            return 1;
    return 0;
}
static int dllname(char *out, const char *name) {
    if (!w32_copy_string(out, W32_PATH_MAX, basename(name)))
        return 0;
    ULONG characters=0;int extension=0;
    for (const char *p=out;*p;p++) {
        if (((uint8_t)*p&0xc0)!=0x80) characters++;
        if (*p=='.') extension=1;
    }
    if (characters>255) return 0;
    if (extension) return 1;
    ULONG n = w32_strlen(out);
    if (characters>251 || n>W32_PATH_MAX-5)
        return 0;
    w32_copy(out + n, ".dll", 5);
    return 1;
}
static void list_init(LIST_ENTRY *e) {
    e->Flink = e->Blink = e;
}
static void list_add(LIST_ENTRY *head, LIST_ENTRY *e) {
    e->Flink = head;
    e->Blink = head->Blink;
    head->Blink->Flink = e;
    head->Blink = e;
}
static void list_remove(LIST_ENTRY *e) {
    if (e->Flink) {
        e->Flink->Blink = e->Blink;
        e->Blink->Flink = e->Flink;
        e->Flink = e->Blink = 0;
    }
}
static void wide(UNICODE_STRING *s, WCHAR *buf, const char *name) {
    if (!w32_utf8_path(name,buf,W32_PATH_MAX)) buf[0]=0;
    ULONG n=0;while (buf[n]) n++;
    s->Buffer=buf;s->Length=n*2;s->MaximumLength=(n+1)*2;
}
int w32_builtin_validate(const struct w32_builtin *b, ULONG count, struct w32_error *e) {
    if (count && !b) {
        e->code = 193;
        e->reason = "builtin-manifest";
        return 0;
    }
    for (ULONG i = 0; i < count; i++) {
        int ok = b[i].name && b[i].path && b[i].sha256 && w32_strlen(b[i].sha256) == 64 &&
                 b[i].base >= 0x70000000 && !(b[i].base & 65535) && b[i].size &&
                 b[i].base < 0x7ffe0000 && b[i].size <= 0x7ffe0000 - b[i].base;
        if (ok)
            for (ULONG k = 0; k < 64; k++) {
                unsigned c = (uint8_t)b[i].sha256[k];
                if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
                    ok = 0;
            }
        for (ULONG j = 0; ok && j < i; j++)
            if (!w32_stricmp(b[i].name, b[j].name) ||
                (b[i].base < b[j].base + b[j].size && b[j].base < b[i].base + b[i].size))
                ok = 0;
        if (!ok) {
            e->code = 193;
            e->reason = "builtin-manifest";
            return 0;
        }
    }
    return 1;
}
void w32_ldr_init(struct w32_loader *l, const struct w32_services *s, struct w32_peb *peb) {
    w32_fill(l, 0, sizeof(*l));
    l->services = s;
    l->peb = peb;
    w32_set_services(s);
    RtlInitializeCriticalSection(&l->lock);
    w32_copy_string(l->exe_directory, sizeof(l->exe_directory), "C:\\");
    w32_copy_string(l->current_directory, sizeof(l->current_directory), "C:\\");
    w32_copy_string(l->system_directory, sizeof(l->system_directory), "C:\\WINDOWS\\SYSTEM");
    w32_copy_string(l->windows_directory, sizeof(l->windows_directory), "C:\\WINDOWS");
    l->lists.Length = sizeof(l->lists);
    l->lists.Initialized = 1;
    list_init(&l->lists.InLoadOrderModuleList);
    list_init(&l->lists.InMemoryOrderModuleList);
    list_init(&l->lists.InInitializationOrderModuleList);
    if (peb) {
        peb->Ldr = &l->lists;
        peb->FastPebLock = &l->lock;
    }
}
struct w32_module *w32_ldr_module(struct w32_loader *l, const char *name) {
    if (!name)
        return l->main;
    char base[W32_PATH_MAX];
    if (!dllname(base, name))
        return 0;
    for (struct w32_module *m = l->modules; m; m = m->next)
        if (!(m->load_flags & W32_LOAD_DATAFILE) && !w32_stricmp(m->name, base))
            return m;
    return 0;
}
/* fx-dllcache: DLLs go through the kernel image cache (headers only).
 * fx-dllcache2: so does the EXE. The kernel binds the spawn's retained
 * source to its first W32_LDR_HEADERS (a cached EXE: the entry whose digest
 * selected the shims) or answers NOT_IMPLEMENTED for a retained snapshot,
 * which open_image turns into W32_LDR_OPEN as before. */
static int open_module(struct w32_loader *l, const char *path, struct w32_file *file, int exe) {
    *file = (struct w32_file){0};
    (void)exe;
    if (l->services->open_image)
        return l->services->open_image(l->services->opaque, path, file);
    return l->services->open(l->services->opaque, path, file);
}
static int open_join(struct w32_loader *l, const char *dir, const char *name, char *path,
                     struct w32_file *file, int exe) {
    ULONG a = w32_strlen(dir), b = w32_strlen(name);
    if (a + b + 2 > W32_PATH_MAX)
        return 0;
    w32_copy(path, dir, a);
    if (a && path[a - 1] != '\\' && path[a - 1] != '/')
        path[a++] = '\\';
    w32_copy(path + a, name, b + 1);
    return open_module(l, path, file, exe);
}
/* fx-d3dinteg: the builtin store file that provides module BASE. The
 * ddraw-wined3d shim gives the process Wine 9's DirectDraw (Direct3D 1-7 over
 * WineD3D), stored as the builtin wineddraw.dll; the module keeps the name
 * ddraw.dll, so imports, GetModuleHandle and GetProcAddress see one
 * DirectDraw, as with Wine's per-application DllOverrides. Without the shim,
 * or without that builtin, the authored DirectDraw stays. With an importer
 * list (ddraw-wined3d@1(hw.dll)) only those modules' static ddraw.dll imports
 * bind to the separate module wineddraw.dll (w32_ldr_import_name), so the
 * executable's own DirectDraw (Half-Life's launcher and software renderer)
 * stays the authored one. */
const char *w32_ldr_store_name(const struct w32_loader *l, const char *base) {
    if (!l || !base || w32_stricmp(base, "ddraw.dll") ||
        !(w32_shim_current()->mask & W32_SHIM_BIT(W32_SH_DDRAW_WINED3D)) ||
        w32_shim_current()->ddraw_importers[0])
        return base;
    for (ULONG i = 0; i < l->builtin_count; i++)
        if (!w32_stricmp(l->builtins[i].name, "wineddraw.dll"))
            return "wineddraw.dll";
    return base;
}
static int locate(struct w32_loader *l, const char *name, char *path, struct w32_file *file,
                  const struct w32_builtin **builtin, int exe) {
    char base[W32_PATH_MAX];
    if (!dllname(base, name))
        return error(l, 193, "module-name-limit", name, 0);
    *builtin = 0;
    if(!w32_stricmp(base,"mscoree.dll")){
        w32_report_refusal(W32_REFUSE_RUNTIME,base,193);return error(l,193,"unsupported-runtime",base,0);
    }
    if(!fullpath(name)&&w32_shim_native(base)&&open_join(l,l->exe_directory,base,path,file,exe))return 1;
    const char *store = w32_ldr_store_name(l, base);
    /* fx-hlplay-gl: with an importer list the module named ddraw.dll is
     * the authored DirectDraw by design (Half-Life's own launcher and
     * software renderer); the importers' binding is recorded by
     * bind_descriptor. "wined3d-unavailable" means the builtin is missing. */
    if (store != base)
        w32_diag("load", "ddraw.dll", "wineddraw.dll");
    else if (!w32_stricmp(base, "ddraw.dll") &&
             (w32_shim_current()->mask & W32_SHIM_BIT(W32_SH_DDRAW_WINED3D)))
        w32_diag("load", "ddraw.dll", w32_shim_current()->ddraw_importers[0] ? "authored-ddraw-scoped"
                                                                            : "wined3d-unavailable");
    for (ULONG i = 0; i < l->builtin_count; i++)
        if (!w32_stricmp(l->builtins[i].name, store)) {
            *builtin = &l->builtins[i];
            w32_copy_string(path, W32_PATH_MAX, (*builtin)->path);
            if (open_module(l, path, file, exe))
                return 1;
            return error(l, 126, "missing-dll", name, 0);
        }
    if (fullpath(name)) {
        if (!w32_copy_string(path, W32_PATH_MAX, name))
            return error(l, 193, "module-name-limit", name, 0);
        if (open_module(l, path, file, exe))
            return 1;
    } else {
        const char *dirs[] = {l->altered_directory ? l->altered_directory : l->exe_directory,
                              l->current_directory, l->system_directory,
                              l->windows_directory};
        for (ULONG i = 0; i < 4; i++)
            if (open_join(l, dirs[i], base, path, file, exe))
                return 1;
        const char *p = l->path;
        while (p && *p) {
            char dir[W32_PATH_MAX];
            ULONG n = 0;
            while (*p && *p != ';') {
                if (n + 1 < sizeof(dir))
                    dir[n++] = *p;
                p++;
            }
            dir[n] = 0;
            if (*p)
                p++;
            if (n && open_join(l, dir, base, path, file, exe))
                return 1;
        }
    }
    return error(l, 126, "missing-dll", name, 0);
}
static int dependency(struct w32_loader *l, struct w32_module *m, struct w32_module *d) {
    if (m == d)
        return 1;
    for (ULONG i = 0; i < m->dependency_count; i++)
        if (m->dependencies[i] == d)
            return 1;
    if (m->dependency_count == W32_MAX_MODULES)
        return error(l, 8, "dependency-limit", m->name, 0);
    m->dependencies[m->dependency_count++] = d;
    return 1;
}
static struct w32_module *load_one(struct w32_loader *, const char *, ULONG, ULONG);
#include <w32/shell_exports.h>
static int shell_override(struct w32_loader *l,struct w32_module *m,const char *name) {
    if (!name || (m->load_flags & W32_LOAD_DATAFILE) || w32_stricmp(m->name,"shell32.dll"))return 0;
    int present=0;
    for(ULONG i=0;i<l->builtin_count;i++)if(!w32_stricmp(l->builtins[i].name,"ciukishell.dll"))present=1;
    if(!present)return 0;
#define SHELL_MATCH(n) if(!w32_strcmp(name,#n))return 1;
    W32_SHELL_EXPORTS(SHELL_MATCH)
#undef SHELL_MATCH
    return 0;
}
/* fx-inst-engines: Windows 9x export conventions the reused Wine PEs do not
 * follow. The real ADVPACK.DLL (IE 4/5) exports DoInfInstall as a BOOL
 * function: IExpress' wextract.exe, which runs every IExpress/advpack INF
 * package (the VB6 runtime, DirectX redistributables), tests "eax != 0" for
 * success (disassembly of vbrun60sp6.exe: test eax,eax / je -> exit
 * 0x8007042b). Wine 10.0 dlls/advpack/install.c documents and returns an
 * HRESULT (S_OK = 0), so every package ended with exit 43 after a complete
 * install. The loader hands out this adapter for the builtin's DoInfInstall
 * (both GetProcAddress and import binding resolve here): TRUE when the Wine
 * function succeeds, FALSE otherwise. A genuine ADVPACK.DLL a package
 * carries is not a builtin and keeps its own function. */
static LONG (W32API *advpack_real_do_inf_install)(void *);
static LONG W32API advpack_do_inf_install(void *setup) {
    return advpack_real_do_inf_install(setup) >= 0;
}
static void *win9x_convention(struct w32_module *m, const char *name, void *address) {
    if (address && name && m->builtin && !(m->load_flags & W32_LOAD_DATAFILE) &&
        !w32_stricmp(m->name, "advpack.dll") && !w32_strcmp(name, "DoInfInstall") &&
        address != (void *)advpack_do_inf_install) {
        advpack_real_do_inf_install = (LONG (W32API *)(void *))address;
        w32_diag("load", m->name, "win9x-convention:DoInfInstall");
        return (void *)advpack_do_inf_install;
    }
    return address;
}
static void *resolve(struct w32_loader *l, struct w32_module *m, const char *name, ULONG ordinal,
                     ULONG hint, ULONG depth) {
    int reused=0;
    static const char raw[]="__ciuki_reused_";
    if(name && !w32_stricmp(m->name,"shell32.dll")){
        unsigned i=0;while(raw[i] && name[i]==raw[i])i++;
        if(!raw[i]){name+=i;reused=1;hint=0xffffffffu;}
    }
    if(!reused && shell_override(l,m,name)) {
        if(depth>=16){error(l,127,"forwarder-depth",m->name,name);return 0;}
        struct w32_module *target=load_one(l,"ciukishell.dll",0,depth+1);
        if(!target || !dependency(l,m,target))return 0;
        return resolve(l,target,name,0,0xffffffffu,depth+1);
    }
    struct w32_pe *p = &m->pe;
    struct w32_directory d = p->dirs[0];
    if (!d.size || (m->load_flags & W32_LOAD_DATAFILE)) {
        error(l, 127, "missing-export", m->name, name);
        return 0;
    }
    uint8_t *head = w32_pe_span(p, d.rva, 40);
    if (!head)
        return 0;
    ULONG base = w32_u32(head + 16), nf = w32_u32(head + 20), nn = w32_u32(head + 24),
          index = 0xffffffffu;
    uint8_t *funcs = w32_pe_span(p, w32_u32(head + 28), nf * 4),
            *names = w32_pe_span(p, w32_u32(head + 32), nn * 4),
            *ords = w32_pe_span(p, w32_u32(head + 36), nn * 2);
    if (!funcs || !names || !ords)
        return 0;
    if (!name) {
        if (ordinal >= base && ordinal - base < nf)
            index = ordinal - base;
    } else {
        if (hint < nn) {
            const char *s = w32_pe_string(p, w32_u32(names + hint * 4));
            if (s && !w32_strcmp(s, name))
                index = w32_u16(ords + hint * 2);
        }
        if (index == 0xffffffffu) {
            ULONG lo = 0, hi = nn;
            while (lo < hi) {
                ULONG mid = lo + (hi - lo) / 2;
                const char *s = w32_pe_string(p, w32_u32(names + mid * 4));
                if (!s)
                    return 0;
                int cmp = w32_strcmp(name, s);
                if (!cmp) {
                    index = w32_u16(ords + mid * 2);
                    break;
                }
                if (cmp < 0)
                    hi = mid;
                else
                    lo = mid + 1;
            }
        }
    }
    if (index >= nf || !w32_u32(funcs + index * 4)) {
        char number[8] = "#";
        ULONG n = ordinal & 65535, digits = 1;
        for (ULONG v = n; v >= 10; v /= 10)
            digits++;
        for (ULONG i = digits; i; i--, n /= 10)
            number[i] = '0' + n % 10;
        number[digits + 1] = 0;
        error(l, 127, "missing-export", m->name, name ? name : number);
        return 0;
    }
    ULONG rva = w32_u32(funcs + index * 4);
    if (rva >= d.rva && rva - d.rva < d.size) {
        if (depth >= 16) {
            error(l, 127, "forwarder-depth", m->name, name);
            return 0;
        }
        const char *f = w32_pe_string(p, rva);
        if (!f)
            return 0;
        char dll[256];
        ULONG at = 0;
        while (f[at] && f[at] != '.' && at < 251) {
            dll[at] = f[at];
            at++;
        }
        if (!at || f[at] != '.' || !f[at + 1]) {
            error(l, 193, "export-forwarder-format", m->name, name);
            return 0;
        }
        w32_copy(dll + at, ".dll", 5);
        struct w32_module *target = load_one(l, dll, 0, depth + 1);
        if (!target || !dependency(l, m, target))
            return 0;
        const char *symbol = f + at + 1;
        ULONG ord = 0;
        if (*symbol == '#') {
            symbol++;
            if (!*symbol) {
                error(l, 193, "export-forwarder-format", m->name, name);
                return 0;
            }
            while (*symbol) {
                if (*symbol < '0' || *symbol > '9' ||
                    ord > (65535u - (ULONG)(*symbol - '0')) / 10) {
                    error(l, 193, "export-forwarder-format", m->name, name);
                    return 0;
                }
                ord = ord * 10 + (*symbol++ - '0');
            }
            return resolve(l, target, 0, ord, 0xffffffffu, depth + 1);
        }
        return resolve(l, target, symbol, 0, 0xffffffffu, depth + 1);
    }
    return win9x_convention(m, name, w32_pe_span(p, rva, 1));
}
struct import_binding {
    struct w32_loader *loader;
    struct w32_module *module, *dependency;
    ULONG depth;
    const char *delayed; /* fx-hlplay-gl: the redirected module, not loaded yet */
    int deferred;        /* fx-d3dsav round 2: a process start ddraw.dll descriptor */
};
/* fx-d3dinteg: the module a static import of IMPORTER binds to. */
const char *w32_ldr_import_name(const struct w32_loader *l, const char *importer, const char *module) {
    if (!module || w32_stricmp(module, "ddraw.dll") || !w32_shim_ddraw_importer(importer))
        return module;
    for (ULONG i = 0; l && i < l->builtin_count; i++)
        if (!w32_stricmp(l->builtins[i].name, "wineddraw.dll"))
            return "wineddraw.dll";
    return module;
}
/* fx-d3dsav: a Direct3D client, i.e. a module whose image holds one of the
 * interface identifiers a DirectDraw program passes to QueryInterface to
 * reach Direct3D (IID_IDirect3D, IID_IDirect3D2, IID_IDirect3D3 and
 * IID_IDirect3D7 of the DirectX 7 SDK d3d.h; Wine 9 include/d3d.h 32-35).
 * A program reaches Direct3D 3-7 only through these interfaces of its
 * DirectDraw object (dxguid.lib or DEFINE_GUID constants, linked into the
 * module that calls QueryInterface), so a DirectDraw-only program never
 * holds them. GUID constants are DWORD-aligned data: the scan reads the
 * mapped image (SizeOfImage) at 4-byte steps. */
static const uint8_t d3d_client_iids[4][16] = {
    {0x80,0x00,0xba,0x3b,0x21,0x24,0xcf,0x11,0xa3,0x1a,0x00,0xaa,0x00,0xb9,0x33,0x56}, /* IID_IDirect3D */
    {0xc1,0x1e,0xae,0x6a,0x2a,0x66,0xd0,0x11,0x88,0x9d,0x00,0xaa,0x00,0xbb,0xb7,0x6a}, /* IID_IDirect3D2 */
    {0x40,0x32,0x22,0xbb,0x2b,0xe7,0xd0,0x11,0xa9,0xb4,0x00,0xaa,0x00,0xc0,0x99,0x3e}, /* IID_IDirect3D3 */
    {0x77,0x9e,0x04,0xf5,0x61,0x48,0xd2,0x11,0xa4,0x07,0x00,0xa0,0xc9,0x06,0x29,0xa8}, /* IID_IDirect3D7 */
};
int w32_ldr_d3d_client(const void *image, ULONG size) {
    const uint8_t *p = image;
    if (!p || size < 16)
        return 0;
    for (ULONG at = 0; at <= size - 16; at += 4)
        for (ULONG k = 0; k < 4; k++)
            if (p[at] == d3d_client_iids[k][0] && p[at + 1] == d3d_client_iids[k][1]) {
                ULONG j = 2;
                while (j < 16 && p[at + j] == d3d_client_iids[k][j])
                    j++;
                if (j == 16)
                    return 1;
            }
    return 0;
}
/* fx-d3dsav: the automatic Direct3D selection (beta item 11, owner
 * 2026-11-05: Direct3D through WineD3D). Without a ddraw-wined3d shim entry,
 * the static ddraw.dll imports of a Direct3D client (above; executable or
 * DLL) bind to Wine 9's DirectDraw, the separate module wineddraw.dll, through
 * the delay-load thunks of the importer-scoped shim; every other module, and
 * LoadLibrary("ddraw.dll"), keeps the authored DirectDraw. Wine's DirectDraw
 * itself hands the process back to the authored one when the GL provider
 * refuses WineD3D (the Wine 9 platform patch, dlls/ddraw/main.c). An entry
 * in SHIMS.INI or the AppCompat override decides instead: ddraw-wined3d@1
 * (whole process), ddraw-wined3d@1(a.dll|b.dll) (those importers only), and
 * ddraw-wined3d@1(ddraw.dll) keeps the authored DirectDraw everywhere (no
 * module imports itself). Returns the builtin name or MODULE. */
static const char *auto_import(const struct w32_loader *l, const struct w32_module *importer,
                               const char *module) {
    if (!module || w32_stricmp(module, "ddraw.dll") || !importer || (importer->load_flags & W32_LOAD_DATAFILE) ||
        (w32_shim_current()->mask & W32_SHIM_BIT(W32_SH_DDRAW_WINED3D)))
        return module;
    for (ULONG i = 0; l && i < l->builtin_count; i++)
        if (!w32_stricmp(l->builtins[i].name, "wineddraw.dll")) {
            /* fx-d3dsav round 2: in a Direct3D process (lead decision 3,
             * below) every later static ddraw.dll import binds to it too. */
            if (!l->d3d_process && !w32_ldr_d3d_client(importer->pe.image, importer->pe.size))
                return module;
            w32_diag("load", importer->name, l->d3d_process ? "ddraw.dll:direct3d-process" : "ddraw.dll:direct3d-client");
            return l->builtins[i].name;
        }
    return module;
}
/* fx-d3dsav round 2 (lead decision 3, 2026-11-22): the process start
 * classifies the executable and its static DLL closure. A module that holds
 * an IID_IDirect3D[2,3,7] constant (above) or imports d3d8.dll!Direct3DCreate8
 * or d3d9.dll!Direct3DCreate9 (the only Direct3D 8/9 entry points, DirectX 8
 * and 9 SDK d3d8.h/d3d9.h; Wine 9 dlls/d3d8/d3d8.spec, d3d9.spec) makes the
 * whole process a Direct3D process: without a ddraw-wined3d entry, every
 * ddraw.dll the process reaches - the closure's static imports, later static
 * imports, LoadLibrary("ddraw.dll") and GetModuleHandle("ddraw.dll") - is
 * Wine 9's DirectDraw, the module wineddraw.dll, so programs that load
 * DirectDraw only at run time (LoadLibrary + GetProcAddress) get Direct3D
 * as well. The authored DirectDraw stays loadable for Wine's own GL-refused
 * fallback (w32_ldr_authored_ddraw, ntdll). Only application modules are
 * scanned: the builtin system DLLs (wineddraw.dll, d3d8.dll, d3d9.dll among
 * them) hold these constants for their own implementation. The closure's
 * ddraw.dll import slots are recorded while it loads and bound when the
 * whole closure is classified (bind_deferred), before any DllMain or entry
 * point runs, so the order of import descriptors does not matter. Records:
 * `[win32] load check=direct3d-process:iid|d3d8|d3d9 module=<module>` once,
 * `check=ddraw.dll:direct3d-process module=<importer>` per bound importer. */
static const struct w32_builtin *wine_ddraw(const struct w32_loader *l) {
    for (ULONG i = 0; l && i < l->builtin_count; i++)
        if (!w32_stricmp(l->builtins[i].name, "wineddraw.dll"))
            return &l->builtins[i];
    return 0;
}
static int explicit_ddraw_entry(void) {
    return !!(w32_shim_current()->mask & W32_SHIM_BIT(W32_SH_DDRAW_WINED3D));
}
struct d3d_import_scan { const char *dll; int api; };
static int d3d_scan_descriptor(void *o, const struct pe_import *i) {
    ((struct d3d_import_scan *)o)->dll = i->module;
    return 1;
}
static int d3d_scan_symbol(void *o, const struct pe_import *i) {
    struct d3d_import_scan *s = o;
    if (!s->api && i->name && s->dll) {
        if (!w32_stricmp(s->dll, "d3d8.dll") && !w32_strcmp(i->name, "Direct3DCreate8"))
            s->api = 8;
        else if (!w32_stricmp(s->dll, "d3d9.dll") && !w32_strcmp(i->name, "Direct3DCreate9"))
            s->api = 9;
    }
    return 1;
}
static const char *d3d_process_reason(struct w32_loader *l, struct w32_module *m) {
    if (w32_ldr_d3d_client(m->pe.image, m->pe.size))
        return "direct3d-process:iid";
    struct d3d_import_scan s = {0, 0};
    struct w32_error saved = l->error;
    /* A malformed table fails the binding walk right after with its own error. */
    (void)pe_walk_imports(&m->pe, &s, d3d_scan_descriptor, d3d_scan_symbol);
    l->error = saved;
    return s.api == 8 ? "direct3d-process:d3d8" : s.api == 9 ? "direct3d-process:d3d9" : 0;
}
/* The process start transaction itself; loads nested in its DllMain calls
 * (transaction depth 2) bind as later loads do. */
static int start_closure(const struct w32_loader *l) {
    return l->process_start && l->transaction_depth == 1;
}
static int d3d_process_selected(const struct w32_loader *l) {
    return l && l->d3d_process && !explicit_ddraw_entry() && wine_ddraw(l);
}
const char *w32_ldr_dynamic_name(const struct w32_loader *l, const char *name) {
    if (!name || !l || l->authored_ddraw || !d3d_process_selected(l) || w32_stricmp(basename(name), "ddraw.dll"))
        return name;
    return wine_ddraw(l)->name;
}
#define DDRAW_DEFERRED_MAX 512u
static int defer_import(struct w32_loader *l, struct w32_module *m, const struct pe_import *i) {
    if (!l->ddraw_deferred) {
        l->ddraw_deferred = l->services->alloc(l->services->opaque, DDRAW_DEFERRED_MAX * sizeof(*l->ddraw_deferred));
        if (!l->ddraw_deferred)
            return error(l, 8, "loader-memory", m->name, "ddraw.dll");
        l->ddraw_deferred_count = 0;
    }
    if (l->ddraw_deferred_count >= DDRAW_DEFERRED_MAX)
        return error(l, 8, "import-limit", m->name, "ddraw.dll");
    l->ddraw_deferred[l->ddraw_deferred_count++] =
        (struct w32_ddraw_import){m, i->name, i->iat, i->ordinal, i->name ? i->hint : 0xffffffffu};
    return 1;
}
static void deferred_free(struct w32_loader *l) {
    if (l->ddraw_deferred)
        l->services->free(l->services->opaque, l->ddraw_deferred, DDRAW_DEFERRED_MAX * sizeof(*l->ddraw_deferred));
    l->ddraw_deferred = 0;
    l->ddraw_deferred_count = 0;
}
/* fx-d3dsav round 3: the start closure's images already carry their final
 * protection when their deferred ddraw.dll slots are bound (load_one ends
 * with w32_pe_protect through l->services), and an import address table
 * usually sits in a read-only section (.rdata or .idata). w32_pe_write
 * checks the bounds but reopens pages only when the global services map
 * images themselves (their image hook; the i386 H1 adapter has none), so
 * the slot's pages are opened here through the services that protected
 * them, as writable() does (read/write/execute); bind_deferred restores the
 * final protection afterwards. Without this the H1 run of d3dsav.exe
 * faulted on its IAT in .rdata (c0000005 in w32_put32). */
static int open_slot(struct w32_loader *l, struct w32_module *m, ULONG rva) {
    if (!w32_pe_write(&m->pe, rva, 4))
        return 0;
    if (!l->services || !l->services->protect)
        return 1;
    ULONG start = rva & ~4095u, end = (rva + 4 + 4095) & ~4095u;
    return l->services->protect(l->services->opaque, m->pe.image + start, end - start,
                                W32_PROT_READ | W32_PROT_WRITE | W32_PROT_EXEC) ||
           error(l, 5, "image-protect-failed", m->name, "ddraw.dll");
}
static int bind_deferred(struct w32_loader *l) {
    int ok = 1, wine = d3d_process_selected(l);
    const char *target = wine ? wine_ddraw(l)->name : "ddraw.dll";
    struct w32_module *importer = 0, *provider = 0;
    for (ULONG k = 0; ok && k < l->ddraw_deferred_count; k++) {
        struct w32_ddraw_import *e = &l->ddraw_deferred[k];
        if (e->module != importer) {
            importer = e->module;
            if (wine)
                w32_diag("load", importer->name, "ddraw.dll:direct3d-process");
        }
        void *address = wine && l->delay_import && e->name ? l->delay_import(l, target, e->name) : 0;
        if (!address) {
            if (!provider && !(provider = load_one(l, target, 0, 1)))
                ok = 0;
            else if (!dependency(l, importer, provider))
                ok = 0;
            else
                address = resolve(l, provider, e->name, e->ordinal, e->hint, 0);
        }
        if (ok && (!address || !open_slot(l, importer, e->iat)))
            ok = 0;
        if (ok)
            w32_put32(importer->pe.image + e->iat, (ULONG)(uintptr_t)address);
    }
    /* open_slot opened the IAT pages; give the images their final protection. */
    for (ULONG k = 0; ok && k < l->ddraw_deferred_count; k++)
        if (!k || l->ddraw_deferred[k].module != l->ddraw_deferred[k - 1].module)
            ok = w32_pe_protect(&l->ddraw_deferred[k].module->pe, l->services);
    deferred_free(l);
    return ok;
}
/* fx-hlplay-gl: a shim-redirected static import (ddraw.dll -> wineddraw.dll
 * for a ddraw-wined3d importer such as Half-Life's hw.dll) is bound to
 * ntdll's delay-load thunks: wineddraw.dll, wined3d.dll and their imports
 * (opengl32.dll) are loaded and initialized only when the program first
 * calls one of these entry points, i.e. when it really creates a DirectDraw
 * object or enumerates DirectDraw devices. An OpenGL session of the same
 * module never maps or initializes the Direct3D stack. This is the
 * delay-load model of the Microsoft linker (/DELAYLOAD: the import is bound
 * at the first call by a helper that calls LoadLibrary and GetProcAddress);
 * an import with no thunk (by ordinal, unknown name) binds at load time. */
static int bind_redirected_now(struct import_binding *b) {
    const char *name=b->delayed;
    b->delayed=0;
    w32_diag("load",b->module->name,"ddraw.dll:wineddraw.dll");
    b->dependency=load_one(b->loader,name,0,b->depth+1);
    return b->dependency && dependency(b->loader,b->module,b->dependency);
}
static int bind_descriptor(void *opaque,const struct pe_import *i) {
    struct import_binding *b=opaque;
    /* fx-d3dsav round 2: the start closure's ddraw.dll slots wait for its
     * classification (bind_deferred); explicit entries decide as before. */
    b->deferred=start_closure(b->loader) && !w32_stricmp(i->module,"ddraw.dll") &&
        !explicit_ddraw_entry() && wine_ddraw(b->loader);
    if(b->deferred) { b->delayed=0; b->dependency=0; return 1; }
    const char *name=w32_ldr_import_name(b->loader,b->module->name,i->module);
    if(name==i->module)name=auto_import(b->loader,b->module,i->module); /* fx-d3dsav */
    b->delayed=0;
    if(name!=i->module && b->loader->delay_import) {
        /* ':' because the kernel's record filter refuses '='. */
        w32_diag("load",b->module->name,"ddraw.dll:wineddraw.dll-delayed");
        b->delayed=name;
        b->dependency=0;
        return 1;
    }
    /* fx-hlplay-gl: ':' because the kernel's record filter refuses '='. */
    if(name!=i->module)w32_diag("load",b->module->name,"ddraw.dll:wineddraw.dll");
    else if(!w32_stricmp(i->module,"ddraw.dll")&&w32_shim_ddraw_importer(b->module->name))
        w32_diag("load",b->module->name,"ddraw.dll:wined3d-unavailable");
    b->dependency=load_one(b->loader,name,0,b->depth+1);
    return b->dependency && dependency(b->loader,b->module,b->dependency);
}
static int bind_symbol(void *opaque,const struct pe_import *i) {
    struct import_binding *b=opaque;
    if(b->deferred) return defer_import(b->loader,b->module,i);
    if(b->delayed) {
        void *thunk=i->name ? b->loader->delay_import(b->loader,b->delayed,i->name) : 0;
        if(thunk) {
            if(!w32_pe_write(&b->module->pe,i->iat,4)) return 0;
            w32_put32(b->module->pe.image+i->iat,(ULONG)(uintptr_t)thunk);
            return 1;
        }
        if(!bind_redirected_now(b)) return 0;
    }
    void *address=resolve(b->loader,b->dependency,i->name,i->ordinal,
                         i->name?i->hint:0xffffffffu,0);
    if(!address || !w32_pe_write(&b->module->pe,i->iat,4)) return 0;
    w32_put32(b->module->pe.image+i->iat,(ULONG)(uintptr_t)address);
    return 1;
}
static int bind_imports(struct w32_loader *l,struct w32_module *m,ULONG depth) {
    struct import_binding b={l,m,0,depth,0,0};
    return pe_walk_imports(&m->pe,&b,bind_descriptor,bind_symbol);
}
static int prepare_tls(struct w32_loader *l, struct w32_module *m) {
    m->tls_index = 0xffffffffu;
    if (!m->pe.dirs[9].size)
        return 1;
    ULONG index = 0;
    while (index < W32_MAX_TLS && l->tls_used[index])
        index++;
    if (index == W32_MAX_TLS)
        return error(l, 8, "tls-index-limit", m->name, 0);
    uint8_t *d = m->pe.image + m->pe.dirs[9].rva;
    m->tls_template = w32_u32(d) ? w32_u32(d) - m->pe.base : 0;
    m->tls_size = w32_u32(d + 4) - w32_u32(d);
    m->tls_zero = w32_u32(d + 16);
    ULONG alignment = (w32_u32(d + 20) >> 20) & 15;
    if (alignment == 15 || m->tls_size > 0x20000000 || m->tls_zero > 0x20000000 - m->tls_size)
        return error(l, 193, "tls-size-alignment", m->name, 0);
    m->tls_alignment = alignment ? 1u << (alignment - 1) : 4;
    m->tls_index = index;
    l->tls_used[index] = 1;
    m->entry.TlsIndex = index;
    if(!w32_pe_write(&m->pe,w32_u32(d+8)-m->pe.base,4))return 0;
    w32_put32(m->pe.image + w32_u32(d + 8) - m->pe.base, index);
    return 1;
}
static int thread_tls(struct w32_loader *l, struct w32_module *m, struct w32_ldr_thread *t) {
    if (m->tls_index == 0xffffffffu || t->tls[m->tls_index])
        return 1;
    ULONG size = m->tls_size + m->tls_zero;
    if (!size)
        size = 1;
    void *data = l->services->alloc(l->services->opaque, size);
    if (!data)
        return error(l, 8, "tls-allocation", m->name, 0);
    if ((uintptr_t)data & (m->tls_alignment - 1)) {
        l->services->free(l->services->opaque, data, size);
        return error(l, 8, "tls-allocation-alignment", m->name, 0);
    }
    w32_fill(data, 0, size);
    w32_copy(data, m->pe.image + m->tls_template, m->tls_size);
    t->tls[m->tls_index] = data;
    t->sizes[m->tls_index] = size;
    return 1;
}
static int call(struct w32_loader *l, struct w32_module *m, void *proc, ULONG reason, int dll) {
    struct w32_error saved = l->error;
    int result = 1;
    /* lpReserved is non-NULL for static loads at process start and for the
     * detach at process exit, NULL for LoadLibrary/FreeLibrary (DllMain). */
    void *reserved =
        (reason == 1 && l->process_start) || (reason == 0 && l->terminating) ? (void *)1 : 0;
    if (l->services->invoke)
        result = l->services->invoke(l->services->opaque, proc, m->pe.image, reason, dll);
    else if (dll)
        result = ((int(W32API *)(void *, ULONG, void *))proc)(m->pe.image, reason, reserved);
    else
        ((void(W32API *)(void *, ULONG, void *))proc)(m->pe.image, reason, reserved);
    l->error = saved;
    return result;
}
static int notify(struct w32_loader *l, struct w32_module *m, ULONG reason) {
    if (m->load_flags & W32_LOAD_DATAFILE)
        return 1;
    if (reason >= 2 && m->disable_threads)
        return 1;
    if (m->pe.dirs[9].size) {
        ULONG va = w32_u32(m->pe.image + m->pe.dirs[9].rva + 12);
        if (va)
            for (ULONG i = 0; i < 4096; i++) {
                ULONG cb = w32_u32(m->pe.image + va - m->pe.base + i * 4);
                if (!cb)
                    break;
                call(l, m, (void *)(uintptr_t)cb, reason, 0);
            }
    }
    if ((m->pe.flags & 0x2000) && m->pe.entry)
        return call(l, m, m->pe.image + m->pe.entry, reason, 1);
    return 1;
}
static int initialize(struct w32_loader *l, struct w32_module *m) {
    if (m->state == M_READY || m->state == M_ATTACHING)
        return 1;
    if (m->state != M_BOUND)
        return error(l, 193, "module-not-bound", m->name, 0);
    /* fx-filedlg: no DLL_PROCESS_ATTACH once the process detach has begun
     * (Wine 10.0 dlls/ntdll/loader.c process_attach returns at once while
     * process_detaching). SHELL32's detach loads IMM32 again after IMM32
     * was detached; attaching it twice linked it twice into the
     * initialization-order list and the exit faulted in destroy_module. */
    if (l->terminating)
        return 1;
    m->state = M_ATTACHING;
    m->busy++;
    for (ULONG i = 0; i < m->dependency_count; i++)
        if (!initialize(l, m->dependencies[i])) {
            m->busy--;
            return 0;
        }
    if (!notify(l, m, 1)) {
        notify(l, m, 0);
        m->state = M_BOUND;
        m->busy--;
        return error(l, 1114, "dllmain-attach-failed", m->name, 0);
    }
    if (m==l->main) play_notify("loader","tls");
    m->state = M_READY;
    m->initialization_order = ++l->sequence;
    if (!(m->load_flags & W32_LOAD_DATAFILE))
        list_add(&l->lists.InInitializationOrderModuleList, &m->entry.InInitializationOrderLinks);
    m->busy--;
    return 1;
}
static struct w32_module *load_one(struct w32_loader *l, const char *name, ULONG flags,
                                   ULONG depth) {
    if (depth > W32_MAX_MODULES) {
        error(l, 193, "import-depth-limit", name, 0);
        return 0;
    }
    if (!(flags & W32_LOAD_DATAFILE)) {
        struct w32_module *m = w32_ldr_module(l, name);
        if (m)
            return m;
    }
    if (l->module_count >= W32_MAX_MODULES) {
        error(l, 8, "module-limit", name, 0);
        return 0;
    }
    struct w32_file f;
    char path[W32_PATH_MAX];
    const struct w32_builtin *builtin;
    if (!locate(l, name, path, &f, &builtin, !!(flags & W32_LOAD_EXECUTABLE)))
        return 0;
    struct w32_module *m = l->services->alloc(l->services->opaque, sizeof(*m));
    if (!m) {
        l->services->close(l->services->opaque, &f);
        error(l, 8, "module-allocation", name, 0);
        return 0;
    }
    w32_fill(m, 0, sizeof(*m));
    m->tls_index = 0xffffffffu;
    m->entry.TlsIndex = 65535;
    m->load_flags = flags;
    w32_copy_string(m->path, sizeof(m->path), path);
    dllname(m->name, name);
    /* fx-dllcache: a cached image's snapshot holds its headers; parse sees
     * the image's length, as with a whole snapshot. */
    int ok = w32_pe_parse(&m->pe, f.bytes, f.file_size ? f.file_size : f.size, &l->error);
    /* Contract "Accepted images": MajorSubsystemVersion above 5 is accepted
     * with a log record, here naming the image. Builtin store images are
     * pinned by the store manifest instead (the reused Wine providers are
     * linked 6.0): their record carried no information and its unattributed
     * form ("image") was read as the application's (f5-15C). */
    if (ok && !builtin && m->pe.subsystem_major > 5)
        w32_diag("load", m->name, "newer-subsystem-version");
    if (ok && (flags & W32_LOAD_EXECUTABLE) && (m->pe.flags & 0x2000))
        ok = error(l, 193, "expected-executable", name, 0);
    if (ok && builtin &&
        (m->pe.preferred != builtin->base || m->pe.size > builtin->size || !(m->pe.flags & 0x2000)))
        ok = error(l, 193, "builtin-image-manifest", name, 0);
    if (ok) {
        ULONG preferred = (flags & W32_LOAD_DATAFILE) ? 0 : m->pe.preferred;
        int exact =
            !(flags & W32_LOAD_DATAFILE) && (builtin || !m->pe.dirs[5].size || (m->pe.flags & 1));
        /* fx-inst-sysfacts: a relocatable application DLL whose preferred
         * base lies outside the region CiukiOS gives applications (at or
         * above the builtin region, 0x70000000) is placed elsewhere and
         * relocated, as Windows relocates a DLL whose preferred base is
         * unavailable (PE/COFF base relocations). Microsoft's system DLLs
         * shipped by setups (COMCAT.DLL with the VB6 runtime, SHFOLDER.DLL
         * as Inno Setup's _shfoldr.dll) prefer such bases and were refused
         * with image-address-range. Images without relocations still need
         * their exact base and are refused there. */
        if (!(flags & W32_LOAD_DATAFILE) && !builtin && !exact &&
            (preferred < 0x10000 || preferred >= 0x70000000 || m->pe.size > 0x70000000 - preferred)) {
            w32_diag("load", m->name, "relocated-from-reserved-base");
            preferred = 0;
        }
        /* Preferred bases outside the contract's user region are not mapped. */
        /* fx-wormsauto (merged with fx-inst-sysfacts): an image still preferring the builtin region here needs its
         * exact base (no relocations or exact load) and is refused below; others were relocated above. */
        int reserved = !builtin && (preferred >= 0x70000000 || m->pe.size > 0x70000000 - preferred);
        if (!(flags & W32_LOAD_DATAFILE) && preferred &&
            (preferred < 0x10000 || preferred >= 0x7ffe0000 ||
             m->pe.size > 0x7ffe0000 - preferred || (reserved && exact)))
            ok = error(l, 193, "image-address-range", name, 0);
        else {
            if (!(flags & W32_LOAD_DATAFILE) && reserved) {
                w32_diag("load", name, "relocated-from-system-range");
                preferred = 0;
            }
            void *image = l->services->image
                ? l->services->image(l->services->opaque, &f, preferred, exact, (builtin?1:0)|((flags&W32_LOAD_DATAFILE)?2:0))
                : l->services->map(l->services->opaque, preferred, m->pe.size, exact);
            if (!image)
                ok = error(l, 193, "relocation-base-collision", name, 0);
            else {
                m->pe.image = image;
                /* fx-dllcache: a kernel-mapped image relocated for its base
                 * says so in its mapped OptionalHeader.ImageBase (as Wine's
                 * map_image_into_view): its absolute addresses (TLS, then
                 * relocation) are checked against that base, no delta. The
                 * headers lie inside the image (w32_pe_parse checks). */
                if (l->services->image) {
                    ULONG lfanew = w32_u32(m->pe.image + 60);
                    if (lfanew <= m->pe.headers && m->pe.headers - lfanew >= 56)
                        m->pe.base = w32_u32(m->pe.image + lfanew + 52);
                }
                ok = (l->services->image || w32_pe_copy_image(&m->pe, image)) &&
                     w32_pe_validate(&m->pe);
            }
        }
    }
    l->services->close(l->services->opaque, &f);
    m->pe.file = 0;
    m->pe.file_size = 0;
    if (ok && !(flags & W32_LOAD_DATAFILE))
        ok = w32_pe_relocate(&m->pe, (ULONG)(uintptr_t)m->pe.image) && w32_pe_validate(&m->pe);
    if (!ok) {
        if (!l->error.module[0])
            w32_copy_string(l->error.module, sizeof(l->error.module), name);
        if (m->pe.image)
            l->services->unmap(l->services->opaque, m->pe.image, m->pe.size);
        l->services->free(l->services->opaque, m, sizeof(*m));
        return 0;
    }
    m->builtin = builtin != 0;
    if (!(flags & W32_LOAD_DATAFILE) && (ULONG)(uintptr_t)m->pe.image != m->pe.preferred)
        module_record(m);
    if (flags & W32_LOAD_EXECUTABLE) {
        play_notify("loader","map");
        w32_diag("startup",m->name,"mapped");
    }
    m->state = M_MAPPING;
    m->load_order = ++l->sequence;
    m->next = l->modules;
    l->modules = m;
    l->module_count++;
    m->entry.DllBase = m->pe.image;
    m->entry.EntryPoint = m->pe.image + m->pe.entry;
    m->entry.SizeOfImage = m->pe.size;
    wide(&m->entry.FullDllName, m->wide_path, m->path);
    wide(&m->entry.BaseDllName, m->wide_name, m->name);
    /* fx-d3dsav round 2: classify the start closure's application modules. */
    if (start_closure(l) && !builtin && !(flags & W32_LOAD_DATAFILE) && !l->d3d_process) {
        const char *why = d3d_process_reason(l, m);
        if (why) {
            l->d3d_process = 1;
            w32_diag("load", m->name, why);
        }
    }
    if (!(flags & W32_LOAD_DATAFILE)) {
        list_add(&l->lists.InLoadOrderModuleList, &m->entry.InLoadOrderLinks);
        list_add(&l->lists.InMemoryOrderModuleList, &m->entry.InMemoryOrderLinks);
        if (!bind_imports(l, m, depth)) return 0;
        if (flags & W32_LOAD_EXECUTABLE) play_notify("loader","imports");
        if (!prepare_tls(l,m)) return 0;
        for (struct w32_ldr_thread *t = l->threads; t; t = t->next)
            if (!thread_tls(l, m, t))
                return 0;
    }
    if (!w32_pe_protect(&m->pe, l->services))
        return 0;
    m->state = M_BOUND;
    return m;
}
static void destroy_module(struct w32_loader *l, struct w32_module *m) {
    if (m->tls_index != 0xffffffffu) {
        for (struct w32_ldr_thread *t = l->threads; t; t = t->next)
            if (t->tls[m->tls_index]) {
                l->services->free(l->services->opaque, t->tls[m->tls_index],
                                  t->sizes[m->tls_index]);
                t->tls[m->tls_index] = 0;
                t->sizes[m->tls_index] = 0;
            }
        l->tls_used[m->tls_index] = 0;
    }
    list_remove(&m->entry.InLoadOrderLinks);
    list_remove(&m->entry.InMemoryOrderLinks);
    list_remove(&m->entry.InInitializationOrderLinks);
    struct w32_module **link = &l->modules;
    while (*link && *link != m)
        link = &(*link)->next;
    if (*link)
        *link = m->next;
    if (l->main == m) {
        l->main = 0;
        if (l->peb)
            l->peb->ImageBaseAddress = 0;
    }
    l->module_count--;
    l->services->unmap(l->services->opaque, m->pe.image, m->pe.size);
    l->services->free(l->services->opaque, m, sizeof(*m));
}
static void mark(struct w32_module *m) {
    if (m->mark)
        return;
    m->mark = 1;
    for (ULONG i = 0; i < m->dependency_count; i++)
        mark(m->dependencies[i]);
}
static void mark_roots(struct w32_loader *l, int shutdown) {
    for (struct w32_module *m = l->modules; m; m = m->next)
        m->mark = 0;
    if (!shutdown)
        for (struct w32_module *m = l->modules; m; m = m->next)
            if (m->references || m->builtin || m->busy)
                mark(m);
}
static void collect(struct w32_loader *l, int shutdown) {
    if (l->collecting)
        return;
    l->collecting = 1;
    l->transaction_depth++;
    mark_roots(l, shutdown);
    /* Detach all selected modules before unmapping any dependency. */
    for (;;) {
        struct w32_module *latest = 0;
        for (struct w32_module *m = l->modules; m; m = m->next)
            if (!m->mark && m->state == M_READY &&
                (!latest || m->initialization_order > latest->initialization_order))
                latest = m;
        if (!latest)
            break;
        latest->state = M_BOUND;
        notify(l, latest, 0);
        mark_roots(l, shutdown);
    }
    struct w32_module *m = l->modules;
    while (m) {
        struct w32_module *next = m->next;
        if (!m->mark)
            destroy_module(l, m);
        m = next;
    }
    l->transaction_depth--;
    l->collecting = 0;
}
/* fx-exitq3: the process detach of ExitProcess (ntdll CiukiProcessDetach),
 * as Windows LdrShutdownProcess and Wine 10.0 dlls/ntdll/loader.c
 * LdrShutdownProcess/process_detach do it: every DllMain(DLL_PROCESS_DETACH,
 * lpReserved non-NULL) in reverse initialization order and nothing else.
 *  - No image is unmapped. The exit thread keeps running after the detach,
 *    and its SEH chain still points into the EXE (the CRT's
 *    _except_handler3 frame of mainCRTStartup), so a fault after an unmapped
 *    detach recursed through a handler that no longer existed (Quake III,
 *    acc-quake3 beta-img16). The kernel releases the views with the address
 *    space (w32_terminate), as NtTerminateProcess does.
 *  - No per-thread record is touched. ExitProcess terminated the other
 *    threads without DLL_THREAD_DETACH (Microsoft, ExitProcess remarks) and
 *    the kernel released their TEBs; the old teardown wrote
 *    ThreadLocalStoragePointer in a terminated worker's freed TEB.
 *  - terminating and collecting stay set: no DLL_PROCESS_ATTACH (Wine keeps
 *    process_detaching TRUE) and no FreeLibrary unmap until the process ends.
 * A nested ExitProcess from a DllMain continues with the modules not yet
 * detached; each module is detached once. */
void w32_ldr_process_detach(struct w32_loader *l) {
    if (RtlEnterCriticalSection(&l->lock))
        return;
    l->terminating = 1;
    l->collecting = 1;
    l->transaction_depth++;
    for (;;) {
        struct w32_module *latest = 0;
        for (struct w32_module *m = l->modules; m; m = m->next)
            if (m->state == M_READY &&
                (!latest || m->initialization_order > latest->initialization_order))
                latest = m;
        if (!latest)
            break;
        latest->state = M_BOUND;
        notify(l, latest, 0);
    }
    l->transaction_depth--;
    RtlLeaveCriticalSection(&l->lock);
}
int w32_ldr_load(struct w32_loader *l, const char *name, ULONG flags, struct w32_module **out) {
    if (out)
        *out = 0;
    if (!name || !out || flags & ~(W32_LOAD_DATAFILE | W32_LOAD_EXECUTABLE | W32_LOAD_ALTERED_SEARCH))
        return error(l, 87, "load-flags", name, 0);
    if (RtlEnterCriticalSection(&l->lock))
        return 0;
    clear_error(l);
    if (!w32_builtin_validate(l->builtins, l->builtin_count, &l->error)) {
        RtlLeaveCriticalSection(&l->lock);
        return 0;
    }
    char *altered=0;
    ULONG directory_bytes=(ULONG)(basename(name)-name);
    if((flags&W32_LOAD_ALTERED_SEARCH) && directory_bytes){
        if(directory_bytes>=W32_PATH_MAX){
            error(l,193,"module-name-limit",name,0);
            RtlLeaveCriticalSection(&l->lock);return 0;
        }
        altered=l->services->alloc(l->services->opaque,directory_bytes+1);
        if(!altered){
            error(l,8,"loader-memory",name,0);
            RtlLeaveCriticalSection(&l->lock);return 0;
        }
        w32_copy(altered,name,directory_bytes);altered[directory_bytes]=0;
    }
    /* Snapshot dependency lists too: GetProcAddress forwarders can add edges
     * to an existing module during a recursive initialization transaction. */
    struct {
        struct w32_module *m;
        ULONG deps;
    } old[W32_MAX_MODULES];
    ULONG count = 0, cutoff = l->sequence;
    for (struct w32_module *m = l->modules; m; m = m->next) {
        old[count].m = m;
        old[count++].deps = m->dependency_count;
    }
    l->transaction_depth++;
    /* Win9x alternate order substitutes the top DLL's folder for the EXE
     * folder while resolving imports. Loaded modules and protected builtins
     * keep their precedence. A basename (used by Wine COM) has no folder to
     * substitute; retain ordinary search for that unspecified path case. */
    const char *saved_directory=l->altered_directory;
    l->altered_directory=altered;
    if (flags & W32_LOAD_EXECUTABLE) w32_diag("startup",name,"begin");
    struct w32_module *m = load_one(l, name, flags & ~W32_LOAD_ALTERED_SEARCH, 0);
    l->altered_directory=saved_directory;
    if(altered)l->services->free(l->services->opaque,altered,directory_bytes+1);
    /* The main module is visible to GetModuleHandle(NULL) inside TLS and
     * DllMain callbacks, before its initialization transaction commits. */
    if(m && (flags&W32_LOAD_EXECUTABLE)){
        l->main=m;
        if(l->peb)l->peb->ImageBaseAddress=m->pe.image;
    }
    if (m && (flags & W32_LOAD_EXECUTABLE)) w32_diag("startup",m->name,"bound");
    /* fx-d3dsav round 2: the closure is mapped and classified. */
    int ok = m && (!l->ddraw_deferred_count || bind_deferred(l)) && initialize(l, m);
    deferred_free(l);
    if (ok && (flags & W32_LOAD_EXECUTABLE)) w32_diag("startup",m->name,"ready");
    if (ok) {
        m->references++;
        m->entry.LoadCount = m->references > 65535 ? 65535 : m->references;
        *out = m;
        if (flags & W32_LOAD_EXECUTABLE) {
            l->main = m;
            if (l->peb)
                l->peb->ImageBaseAddress = m->pe.image;
        }
        collect(l, 0);
    } else {
        struct w32_error saved = l->error;
        for (ULONG i = 0; i < count; i++)
            old[i].m->dependency_count = old[i].deps;
        /* Roll back just this transaction; retain successful recursive loads
         * with external refs. fx-inst-engines: a builtin first mapped during
         * it stays registered once bound. The services never release a
         * builtin view (services/ciuki.c unmap, f5-20C), so a forgotten one
         * left its image mapped and every later load of that DLL failed with
         * relocation-base-collision (Ghost Installer: FileMan.dll's missing
         * IMAGEHLP rolled back WINMM, MPR, WINSPOOL and COMDLG32, then every
         * tool DLL importing them was refused). A bound builtin is
         * initialized by the next load that needs it, as Windows 98 keeps its
         * shared-arena system DLLs loaded. */
        for (struct w32_module *n = l->modules; n; n = n->next) {
            n->mark = n->load_order <= cutoff || n->references;
            n->builtin = n->builtin && (n->mark || n->state >= M_BOUND);
        }
        collect(l, 0);
        l->error = saved;
    }
    l->transaction_depth--;
    RtlLeaveCriticalSection(&l->lock);
    return ok;
}
void *w32_ldr_proc(struct w32_loader *l, struct w32_module *m, const char *name, ULONG ordinal,
                   ULONG hint) {
    if (!m || RtlEnterCriticalSection(&l->lock))
        return 0;
    clear_error(l);
    /* Pin the source while a forwarded DLL is resolved and initialized. */
    m->references++;
    ULONG olddeps = m->dependency_count, cutoff = l->sequence;
    void *p = resolve(l, m, name, ordinal, hint, 0);
    if (p)
        for (ULONG i = 0; i < m->dependency_count; i++)
            if (!initialize(l, m->dependencies[i])) {
                p = 0;
                break;
            }
    if (!p) {
        m->dependency_count = olddeps;
        for (struct w32_module *n = l->modules; n; n = n->next)
            if (n->load_order > cutoff && !n->references && !n->busy && n->state < M_BOUND)
                n->builtin = 0;   /* a bound builtin stays (see w32_ldr_load's rollback) */
    }
    m->references--;
    if (!p && !l->transaction_depth) {
        struct w32_error saved = l->error;
        collect(l, 0);
        l->error = saved;
    }
    RtlLeaveCriticalSection(&l->lock);
    return p;
}
int w32_ldr_free(struct w32_loader *l, struct w32_module *m) {
    if (!m || RtlEnterCriticalSection(&l->lock))
        return 0;
    if (l->transaction_depth) {
        RtlLeaveCriticalSection(&l->lock);
        return error(l, 87, "unload-during-initialization", m->name, 0);
    }
    int found = 0;
    for (struct w32_module *n = l->modules; n; n = n->next)
        if (n == m)
            found = 1;
    if (!found || !m->references) {
        RtlLeaveCriticalSection(&l->lock);
        return 0;
    }
    if (!m->builtin)
        m->references--;
    m->entry.LoadCount = m->references > 65535 ? 65535 : m->references;
    collect(l, 0);
    RtlLeaveCriticalSection(&l->lock);
    return 1;
}
int w32_ldr_thread_attach(struct w32_loader *l, struct w32_teb *teb) {
    if (!teb || RtlEnterCriticalSection(&l->lock))
        return 0;
    /* fx-exitq3: a thread that ended without DLL_THREAD_DETACH
     * (TerminateThread, or ExitProcess's W32_S_EXIT_THREADS) leaves its
     * record behind, and the kernel may give its released TEB address to a
     * new thread. A fresh TEB has no TLS array yet, so a record whose TEB no
     * longer points at its array belongs to a dead thread: drop it (its TLS
     * blocks are the loader's, never used again) and attach the new thread
     * fully, with its TLS and DLL_THREAD_ATTACH. Before, the new thread was
     * taken for an attached one and ran with no TLS array at all. */
    for (struct w32_ldr_thread **link = &l->threads; *link; link = &(*link)->next)
        if ((*link)->teb == teb) {
            struct w32_ldr_thread *n = *link;
            if (teb->ThreadLocalStoragePointer == n->tls) {
                RtlLeaveCriticalSection(&l->lock);
                return 1;
            }
            *link = n->next;
            for (ULONG i = 0; i < W32_MAX_TLS; i++)
                if (n->tls[i])
                    l->services->free(l->services->opaque, n->tls[i], n->sizes[i]);
            l->services->free(l->services->opaque, n, sizeof(*n));
            break;
        }
    struct w32_ldr_thread *t = l->services->alloc(l->services->opaque, sizeof(*t));
    if (!t) {
        RtlLeaveCriticalSection(&l->lock);
        return 0;
    }
    w32_fill(t, 0, sizeof(*t));
    t->teb = teb;
    t->next = l->threads;
    l->threads = t;
    teb->ThreadLocalStoragePointer = t->tls;
    int ok = 1;
    for (struct w32_module *m = l->modules; m; m = m->next)
        if (!thread_tls(l, m, t)) {
            ok = 0;
            break;
        }
    if (ok) {
        l->transaction_depth++;
        for (ULONG seq = 1; seq <= l->sequence; seq++)
            for (struct w32_module *m = l->modules; m; m = m->next)
                if (m->state == M_READY && m->initialization_order == seq)
                    notify(l, m, 2);
        l->transaction_depth--;
    }
    if (!ok) {
        l->threads = t->next;
        for (ULONG i = 0; i < W32_MAX_TLS; i++)
            if (t->tls[i])
                l->services->free(l->services->opaque, t->tls[i], t->sizes[i]);
        l->services->free(l->services->opaque, t, sizeof(*t));
        teb->ThreadLocalStoragePointer = 0;
    }
    RtlLeaveCriticalSection(&l->lock);
    return ok;
}
extern void w32_heap_thread_detach(void) __attribute__((weak));
void w32_ldr_thread_detach(struct w32_loader *l, struct w32_teb *teb) {
    if (RtlEnterCriticalSection(&l->lock))
        return;
    struct w32_ldr_thread **link = &l->threads;
    while (*link && (*link)->teb != teb)
        link = &(*link)->next;
    if (*link) {
        struct w32_ldr_thread *t = *link;
        l->transaction_depth++;
        for (ULONG seq = l->sequence; seq; seq--)
            for (struct w32_module *m = l->modules; m; m = m->next)
                if (m->state == M_READY && m->initialization_order == seq)
                    notify(l, m, 3);
        l->transaction_depth--;
        *link = t->next;
        for (ULONG i = 0; i < W32_MAX_TLS; i++)
            if (t->tls[i])
                l->services->free(l->services->opaque, t->tls[i], t->sizes[i]);
        l->services->free(l->services->opaque, t, sizeof(*t));
        teb->ThreadLocalStoragePointer = 0;
    }
    RtlLeaveCriticalSection(&l->lock);
    /* fx-q3cpu: Wine 10.0 LdrShutdownThread ends with heap_thread_detach:
     * the exiting thread's Low Fragmentation Heap groups go back to their
     * bins. Weak for the loader fixtures that link no heap. */
    if (w32_heap_thread_detach && teb == NtCurrentTeb())
        w32_heap_thread_detach();
}
/* Full teardown of a loader (host fixtures): detach, unmap every module and
 * drop the thread records. A process exit uses w32_ldr_process_detach. Only
 * the caller's TEB is written: another record may belong to a thread that
 * ended without DLL_THREAD_DETACH and whose TEB is gone (fx-exitq3). */
void w32_ldr_shutdown(struct w32_loader *l) {
    if (RtlEnterCriticalSection(&l->lock))
        return;
    l->terminating = 1;
    collect(l, 1);
    l->terminating = 0;
    while (l->threads) {
        struct w32_ldr_thread *t = l->threads;
        l->threads = t->next;
        if (t->teb == NtCurrentTeb())
            t->teb->ThreadLocalStoragePointer = 0;
        l->services->free(l->services->opaque, t, sizeof(*t));
    }
    RtlLeaveCriticalSection(&l->lock);
}
/* Process start (contract "Imports, exports and binding"): the Windows 98
 * texts for a missing DLL or export, also recorded as a W21 diagnostic. */
static int append(char *out, ULONG n, ULONG *at, const char *text) {
    ULONG k = w32_strlen(text);
    if (*at >= n || k >= n - *at)
        return 0;
    w32_copy(out + *at, text, k + 1);
    *at += k;
    return 1;
}
int w32_ldr_start_message(const struct w32_loader *l, const char *exe, char *out, ULONG n) {
    ULONG at = 0;
    if (!out || !n)
        return 0;
    out[0] = 0;
    if (l->error.code == 126) {
        char directory[W32_PATH_MAX];
        w32_copy_string(directory, sizeof(directory), l->exe_directory);
        ULONG k = w32_strlen(directory);
        if (k > 3 && (directory[k - 1] == '\\' || directory[k - 1] == '/'))
            directory[k - 1] = 0;
        int ok = append(out, n, &at, "The dynamic link library ") &&
                 append(out, n, &at, l->error.module) &&
                 append(out, n, &at, " could not be found in the specified path ") &&
                 append(out, n, &at, directory) && append(out, n, &at, ";.;") &&
                 append(out, n, &at, l->system_directory) && append(out, n, &at, ";") &&
                 append(out, n, &at, l->windows_directory);
        if (ok && l->path && *l->path)
            ok = append(out, n, &at, ";") && append(out, n, &at, l->path);
        return ok && append(out, n, &at, ".");
    }
    if (l->error.code == 127)
        return append(out, n, &at, "The ") && append(out, n, &at, basename(exe)) &&
               append(out, n, &at, " file is linked to missing export ") &&
               append(out, n, &at, l->error.module) && append(out, n, &at, ":") &&
               append(out, n, &at, l->error.symbol) && append(out, n, &at, ".");
    return 0;
}
/* Map the EXE first (nothing else in the application region before it),
 * create the process heap, then bind and initialise. Returns the NTSTATUS
 * the process exits with on failure. */
NTSTATUS w32_ldr_start_process(struct w32_loader *l, const char *exe, struct w32_module **out) {
    if (out)
        *out = 0;
    if (!exe || !out)
        return STATUS_INVALID_PARAMETER;
    const char *name = basename(exe);
    if (name != exe && (ULONG)(name - exe) < sizeof(l->exe_directory)) {
        w32_copy(l->exe_directory, exe, name - exe);
        l->exe_directory[name - exe] = 0;
    }
    if (l->peb && !l->peb->ProcessHeap) {
        l->peb->ProcessHeap = RtlCreateHeap(HEAP_GROWABLE, 0, 0x100000, 0x10000, 0, 0);
        if (!l->peb->ProcessHeap)
            return STATUS_NO_MEMORY;
    }
    l->process_start = 1;
    int loaded = w32_ldr_load(l, exe, W32_LOAD_EXECUTABLE, out);
    l->process_start = 0;
    if (loaded)
        return STATUS_SUCCESS;
    char message[W32_PATH_MAX * 2];
    (void)message;
    uint32_t refusal=l->error.code==126?W32_REFUSE_MISSING_DLL:l->error.code==127?W32_REFUSE_EXPORT:W32_REFUSE_IMAGE;
    if(l->error.reason&&(!w32_strcmp(l->error.reason,"unsupported-runtime")||!w32_strcmp(l->error.reason,"machine-not-i386")||!w32_strcmp(l->error.reason,"optional-magic-not-pe32")||!w32_strcmp(l->error.reason,"unsupported-subsystem")))refusal=W32_REFUSE_RUNTIME;
    char failure_module[64]={0};const char *failed=basename(l->error.module);unsigned count=0;
    while(failed[count]&&count+1<sizeof(failure_module)){failure_module[count]=failed[count];count++;}
    if(refusal==W32_REFUSE_EXPORT){
        unsigned used=w32_strlen(failure_module);
        if(used+1<sizeof(failure_module)){failure_module[used++]=':';unsigned i=0;while(l->error.symbol[i]&&used+1<sizeof(failure_module))failure_module[used++]=l->error.symbol[i++];failure_module[used]=0;}
    }
    w32_report_refusal(refusal,failure_module,l->error.code);
    switch (l->error.code) {
    case 120:
        return STATUS_NOT_IMPLEMENTED;
    case 126:
        return STATUS_DLL_NOT_FOUND;
    case 127:
        return STATUS_ENTRYPOINT_NOT_FOUND;
    case 1114:
        return STATUS_DLL_INIT_FAILED;
    case 8:
        return STATUS_NO_MEMORY;
    default:
        return (NTSTATUS)0xc000007b; /* STATUS_INVALID_IMAGE_FORMAT */
    }
}
