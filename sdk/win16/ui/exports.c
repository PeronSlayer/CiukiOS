/* Pascal NE stack decoding and typed flat calls. SPDX-License-Identifier: MIT */
#include "internal.h"

static const struct w16ui_export exports[] = {
#include "export_table.inc"
};
static const char *symbols[] = {
#define W16_SYMBOL(name) name,
#include "export_symbols.inc"
#undef W16_SYMBOL
};
static const uint8_t special[] = {
#include "export_special.inc"
};
static unsigned upper(unsigned c) { return c >= 'a' && c <= 'z' ? c-32 : c; }
static int equal(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b && upper((uint8_t)*a) == upper((uint8_t)*b)) { a++; b++; }
    return !*a && !*b;
}
const struct w16ui_export *w16ui_exports(uint32_t *count) {
    *count = sizeof(exports)/sizeof(*exports);
    return exports;
}
const struct w16ui_export *w16ui_find_export(const char *module, unsigned ordinal, const char *name) {
    if (equal(module,"KRNL386") || equal(module,"KRNL386.EXE")) module = "KERNEL";
    for (unsigned i = 0; i < sizeof(exports)/sizeof(*exports); i++)
        if (equal(module,exports[i].module) && (name ? equal(name,exports[i].name) : ordinal == exports[i].ordinal))
            return &exports[i];
    return 0;
}
static unsigned width(char type) {
    switch (type) {
    case 'l': case 'z': case 'a': case 'r': case 'q': case 'P': case 'M': case 'o': case 'O': case 'v': case 'p': return 4;
    default: return 2;
    }
}
static unsigned handle_kind(char type) {
    switch (type) {
    case 'W': return W16UI_WINDOW; case 'D': return W16UI_DC; case 'G': return W16UI_GDI;
    case 'I': return W16UI_INSTANCE; case 'N': return W16UI_MENU; case 'C': return W16UI_CURSOR;
    case 'H': return W16UI_ICON; case 'T': return W16UI_TASK;
    default: return 0;
    }
}
static unsigned record_kind(char type) {
    switch (type) {
    case 'r': return W16UI_RECT+1; case 'q': return W16UI_POINT+1;
    case 'P': return W16UI_PAINT+1; case 'M': return W16UI_MSG+1;
    default: return 0;
    }
}
static int read(struct w16ui *c, uint32_t farptr, void *out, uint32_t n) {
    if (!farptr || n > 65536u-(farptr&0xffffu) || !c->ops.read || !c->ops.read(c->opaque,farptr,out,n))
        return w16ui_fail(c,487,"win16-export-read");
    return 1;
}
static int write(struct w16ui *c, uint32_t farptr, const void *in, uint32_t n) {
    if (!farptr || n > 65536u-(farptr&0xffffu) || !c->ops.write || !c->ops.write(c->opaque,farptr,in,n))
        return w16ui_fail(c,487,"win16-export-write");
    return 1;
}
int w16ui_export_call(struct w16ui *c, const struct w16ui_export *entry, uint32_t stack, uint32_t *result) {
    unsigned index;
    /* Do not accept a forged metadata pointer or interpret guest descriptors
     * as native function signatures. */
    for (index = 0; index < sizeof(exports)/sizeof(*exports); index++) if (entry == &exports[index]) break;
    if (index == sizeof(exports)/sizeof(*exports)) return w16ui_fail(c,50,"win16-export-unresolved");
    if (!c->ops.resolve) return w16ui_fail(c,50,"win16-native-resolver-unbound");
    uintptr_t address = special[index] ? 0 : c->ops.resolve(c->opaque,entry->backend,symbols[index]);
    if (!special[index] && !address) return w16ui_fail(c,127,"win16-native-export-missing");
    uint32_t original[16] = {0};
    uintptr_t args[16] = {0};
    uint32_t sizes[16] = {0};
    int cdecl=equal(entry->module,"USER") && entry->ordinal==420;
    unsigned argc = 0, offset = cdecl?0:entry->stack_bytes;
    for (; entry->arguments[argc]; argc++) {
        if (argc == 16 || (!cdecl && width(entry->arguments[argc]) > offset)) return w16ui_fail(c,87,"win16-export-signature");
        unsigned n = width(entry->arguments[argc]);
        if(!cdecl)offset -= n; /* Pascal: last source argument nearest the return frame. */
        if (offset > 65535u-(stack&0xffffu) || !read(c,stack+offset,&original[argc],n)) return 0;
        if(cdecl)offset+=n;
    }
    original[15]=stack+entry->stack_bytes; /* checked varargs cursor for USER.wsprintf */
    struct w16ui_scope scope;
    const struct w16ui_message empty = {0};
    if (!w16ui_begin(c,&scope,&empty,0,0)) return 0;
    int ok = 1;
    for (unsigned i = 0; i < argc && ok; i++) {
        if (special[index]) break;
        char type = entry->arguments[i];
        args[i] = original[i];
        unsigned kind = handle_kind(type), record = record_kind(type);
        if (equal(entry->name,"SetWindowPos") && i==1 && (original[i]<=1 || original[i]>=0xfffe))
            args[i]=original[i]>=0xfffe?(uintptr_t)(intptr_t)(int16_t)original[i]:original[i];
        else if (kind) ok = kind == W16UI_WINDOW ? w16ui_window32(c,(uint16_t)original[i],&args[i]) :
                                                   w16ui_handle32(c,kind,(uint16_t)original[i],&args[i]);
        else if (type == 's') args[i] = (uintptr_t)(intptr_t)(int16_t)original[i];
        else if (type == 'z' || type == 'a') {
            args[i] = (uintptr_t)w16ui_scope_string(c,&scope,original[i],type == 'a');
            if (original[i] && !args[i]) ok = 0;
        } else if (record && original[i]) {
            uint8_t guest[64];
            sizes[i] = w16ui_record_size16(record-1);
            args[i] = (uintptr_t)w16ui_scope_block(c,&scope,w16ui_record_size32(record-1));
            ok = args[i] && (equal(entry->name,"BeginPaint") ||
                (read(c,original[i],guest,sizes[i]) && w16ui_record32(c,record-1,guest,(void *)args[i])));
        } else if (type == 'o' || type == 'O' || type == 'v') {
            /* 'o' is sized by the next argument, 'O' by the previous one (GDI.92 GetTextFace(hdc,count,name));
             * a negative signed count sizes nothing, as Wine 10.0 gdi32 GetTextFaceA copies nothing for it. */
            sizes[i] = type == 'v' ? 4 : type == 'o' ? (i+1 < argc ? original[i+1] : 0) :
                       i == 0 ? 0 : entry->arguments[i-1] == 's' && (int16_t)original[i-1] < 0 ? 0 : original[i-1];
            if (sizes[i] > 65535u || sizes[i] > 65536u-(original[i]&0xffffu))
                ok = w16ui_fail(c,487,"win16-export-buffer-size");
            else {
                args[i] = (uintptr_t)w16ui_scope_block(c,&scope,sizes[i]);
                ok = args[i] && (sizes[i] == 0 || read(c,original[i],(void *)args[i],sizes[i]));
            }
        }
    }
    uintptr_t value = 0;
    if (ok) {
        switch (index) {
#include "native_calls.inc"
        default: ok = w16ui_fail(c,50,"win16-export-unresolved"); break;
        }
    }
    if(ok && c->ops.escaping && c->ops.escaping(c->opaque))ok=w16ui_fail(c,50,"win16-callback-escaped");
    if (ok && c->dying) ok = w16ui_fail(c,6,"win16-group-dying");
    for (unsigned i = 0; i < argc && ok; i++) if (sizes[i]) {
        unsigned record = record_kind(entry->arguments[i]);
        if (record) {
            uint8_t guest[64];
            ok = w16ui_record16(c,record-1,(void *)args[i],guest) && write(c,original[i],guest,sizes[i]);
        } else ok = write(c,original[i],(void *)args[i],sizes[i]);
    }
    unsigned kind = handle_kind(entry->result);
    /* fx-inst-win16: ShellExecute16 returns HINSTANCE_16(ShellExecuteA(...)) (Wine 10.0 dlls/shell.dll16/shell.c):
     * the low 16 bits of the native value, which names the started program, not a Win16 module instance. A value
     * above 32 whose low word is 32 or less (a native handle ending in 0020h) is reported as 33, still a success. */
    if(equal(entry->name,"ShellExecute")) {
        kind=0;
        if(value>32)value=(uint16_t)value>32?(uint16_t)value:33;
    }
    if(equal(entry->name,"ExtractIcon") && (uint16_t)original[2]==0xffff)kind=0;
    uint16_t guest_handle = 0;
    if (ok && kind) ok = w16ui_handle16(c,kind,value,&guest_handle);
    if (ok && value && (equal(entry->name,"DestroyWindow") || equal(entry->name,"DestroyMenu") ||
        equal(entry->name,"DeleteDC") || equal(entry->name,"DeleteObject") || equal(entry->name,"DestroyIcon") || equal(entry->name,"DestroyCursor")))
        ok = w16ui_forget(c,handle_kind(entry->arguments[0]),(uint16_t)original[0]);
    /* fx-inst-win16: a device context from GetDC is invalid after ReleaseDC (Windows 3.1 SDK; Wine 10.0
     * user.exe16 ReleaseDC16 releases the 16-bit handle with the DC), so its guest index can be recycled (core.c). */
    if (ok && value && equal(entry->name,"ReleaseDC") && argc == 2)
        ok = w16ui_forget(c,handle_kind(entry->arguments[1]),(uint16_t)original[1]);
    if (ok && result) *result = kind ? guest_handle :
        entry->result == 's' || entry->result == 'w' || entry->result == 'b' ? (uint16_t)value : (uint32_t)value;
    w16ui_cancel(c,&scope);
    return ok;
}
