/* API-specific conversion; no raw segmented pointer reaches USER32.
 * SPDX-License-Identifier: MIT */
#include "internal.h"

static int read(struct w16ui *c, uint32_t p, void *out, unsigned n) {
    if (!p || n > 65536u-(p&0xffffu) || !c->ops.read || !c->ops.read(c->opaque,p,out,n))
        return w16ui_fail(c,487,"win16-special-read");
    return 1;
}
static int write(struct w16ui *c, uint32_t p, const void *in, unsigned n) {
    if (!p || n > 65536u-(p&0xffffu) || !c->ops.write || !c->ops.write(c->opaque,p,in,n))
        return w16ui_fail(c,487,"win16-special-write");
    return 1;
}
static int get_handle(struct w16ui *c, unsigned kind, uint32_t value, uintptr_t *native) {
    if (kind == W16UI_WINDOW) return w16ui_window32(c,(uint16_t)value,native);   /* fx-is5win16 */
    return w16ui_handle32(c,kind,(uint16_t)value,native);
}
static int result_handle(struct w16ui *c, unsigned kind, uintptr_t native, uintptr_t *result) {
    uint16_t guest;
    if (!w16ui_handle16(c,kind,native,&guest)) return 0;
    *result = guest;
    return 1;
}
#define RESOLVE(symbol, result, parameters) \
    typedef result (W32API *function) parameters; \
    uintptr_t address = c->ops.resolve(c->opaque,"user32.dll",symbol); \
    if (!address) return w16ui_fail(c,127,"win16-native-export-missing"); \
    function call = (function)address

/* fx-pointprint c33: USER.827 MessageBoxIndirect completely, as Windows 95/98 does for a Win16 caller (Windows 95 SDK,
 * MSGBOXPARAMS, 16-bit: DWORD cbSize, HWND hwndOwner, HINSTANCE hInstance, LPCSTR lpszText, LPCSTR lpszCaption, DWORD
 * dwStyle, LPCSTR lpszIcon, DWORD dwContextHelpId, MSGBOXCALLBACK lpfnMsgBoxCallback, DWORD dwLanguageId: 36 bytes;
 * Microsoft, MessageBoxIndirect; Wine 10.0 dlls/user.exe16/window.c MessageBoxIndirect16, read only):
 *  - lpszText and lpszCaption are strings or MAKEINTRESOURCE ids of hInstance's string table (LoadString16 into
 *    256-byte buffers, as Wine's MessageBoxIndirect16; a text id that does not load is the empty text, a caption id
 *    the default caption, as USER32's MessageBoxIndirect);
 *  - MB_USERICON (80h): the icon lpszIcon (a name or an id) of the Win16 module hInstance, LoadIcon16(hInstance,
 *    lpszIcon), shown in the box's icon place (Wine 10.0 drops it: "user icon not supported"); one the module does not
 *    have leaves the box without an icon. USER32 loads a user icon from a Win32 module, which a Win16 module is not:
 *    the box is asked with the application icon in that place and the module's icon replaces it when the box takes the
 *    focus (a WH_CBT hook of the calling thread for the call, HCBT_SETFOCUS/HCBT_ACTIVATE, STM_SETICON);
 *  - dwContextHelpId and dwLanguageId reach USER32's box (the help id in the HELPINFO of WM_HELP to the owner);
 *    lpfnMsgBoxCallback (c34), a Win16 MSGBOXCALLBACK, gets the box's help events: USER32 calls a W16UI_PROC_HELP
 *    entry, which gives the 16-bit procedure a Win16 HELPINFO (w16ui_help16). Wine 10.0 passes the 16-bit pointer to
 *    USER32 unconverted (MessageBoxIndirect16: "msgbox32.lpfnMsgBoxCallback = msgbox->lpfnMsgBoxCallback"), which a
 *    help event would call as a 32-bit address; CiukiOS calls it as Windows 98 does, a 16-bit far call.
 * A short cbSize answers 0. */
typedef struct {
    UINT cbSize; HWND hwndOwner; HINSTANCE hInstance; const char *lpszText, *lpszCaption; DWORD dwStyle; const char *lpszIcon;
    uintptr_t dwContextHelpId; void (W32API *lpfnMsgBoxCallback)(void *); DWORD dwLanguageId;
} box_params;   /* USER32's MSGBOXPARAMSA */
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
/* LoadString16 into a host buffer (resources.c's string-table walk): 1 with the string (at most cap - 1 bytes), 0 when
 * the module has no such string. Shared with USER.606 FormatMessage (win98api.c). */
int w16ui_module_string(struct w16ui *c, uint16_t module, unsigned id, char *out, unsigned cap) {
    const uint8_t *bytes = 0; uint32_t size = 0, at = 0;
    out[0] = 0;
    if (!c->ops.resource || !module || !c->ops.resource(c->opaque,module,6,(id >> 4) + 1u,&bytes,&size) || !bytes) return 0;
    for (unsigned i = 0; i <= (id & 15u); i++) {
        if (at >= size) return 0;
        unsigned n = bytes[at++];
        if (n > size - at) return 0;
        if (i == (id & 15u)) {
            if (n >= cap) n = cap - 1u;
            for (unsigned k = 0; k < n; k++) out[k] = (char)bytes[at + k];
            out[n] = 0; return n != 0;
        }
        at += n;
    }
    return 0;
}
/* The calling thread's pending user icons (nested boxes push), applied by the hook to the box taking the focus. */
#define BOX_ICONS 8
typedef intptr_t (W32API *box_hook_fn)(int, WPARAM, LPARAM);
static struct { uint32_t thread; uintptr_t icon; HANDLE hook; int done; } box_icons[BOX_ICONS];
static struct {
    uint32_t (W32API *thread)(void); HWND (W32API *parent)(HWND); HWND (W32API *item)(HWND,int);
    intptr_t (W32API *send)(HWND,UINT,WPARAM,LPARAM); intptr_t (W32API *next)(HANDLE,int,WPARAM,LPARAM);
} box_api;
static intptr_t W32API box_icon_hook(int code, WPARAM wp, LPARAM lp) {
    uint32_t thread = box_api.thread();
    int k = -1;
    for (int i = BOX_ICONS - 1; i >= 0; i--) if (box_icons[i].hook && box_icons[i].thread == thread) { k = i; break; }
    if (k >= 0 && !box_icons[k].done && wp && (code == 9 /* HCBT_SETFOCUS */ || code == 5 /* HCBT_ACTIVATE */)) {
        HWND box = code == 5 ? (HWND)wp : box_api.parent((HWND)wp);
        HWND icon = box ? box_api.item(box,0x14) : 0;
        if (icon && box_api.item(box,0xffff)) {             /* MessageBox's icon place and text label */
            box_api.send(icon,0x170 /* STM_SETICON */,(WPARAM)box_icons[k].icon,0);
            box_icons[k].done = 1;
        }
    }
    return box_api.next(k >= 0 ? box_icons[k].hook : 0,code,wp,lp);
}
static int message_box_indirect(struct w16ui *c, const uint32_t *a, struct w16ui_scope *scope, uintptr_t *result) {
    uint8_t p[36]; uintptr_t owner = 0;
    if (!read(c,a[0],p,sizeof(p))) return 0;
    uint16_t window = (uint16_t)(p[4] | p[5] << 8), module = (uint16_t)(p[6] | p[7] << 8);
    uint32_t text = le32(p + 8), caption = le32(p + 12), style = le32(p + 16), icon_name = le32(p + 20);
    if (le32(p) < sizeof(p)) { *result = 0; return 1; }
    if (window && !get_handle(c,W16UI_WINDOW,window,&owner)) return 0;
    char *buffers = w16ui_scope_block(c,scope,512);
    if (!buffers) return w16ui_fail(c,8,"win16-messagebox-memory");
    const char *t = 0, *k = 0;
    if (text >> 16) { if (!(t = w16ui_scope_string(c,scope,text,1))) return 0; }
    else if (text) { w16ui_module_string(c,module,text & 0xffffu,buffers,256); t = buffers; }
    if (caption >> 16) { if (!(k = w16ui_scope_string(c,scope,caption,1))) return 0; }
    else if (caption && w16ui_module_string(c,module,caption & 0xffffu,buffers + 256,256)) k = buffers + 256;
    typedef int (W32API *box_fn)(const box_params *);
    uintptr_t address = c->ops.resolve(c->opaque,"user32.dll","MessageBoxIndirectA");
    if (!address) return w16ui_fail(c,127,"win16-native-export-missing");
    /* c34: the Win16 MSGBOXCALLBACK through its native entry (instance 0, as an abort procedure: a MakeProcInstance
     * thunk or an exported procedure loads its own data segment) */
    uintptr_t callback = 0;
    if (!w16ui_callback32_as(c,le32(p + 28),0,W16UI_PROC_HELP,&callback)) return 0;
    uintptr_t icon = 0;
    if ((style & 0xf0u) == 0x80u) {                          /* MB_USERICON */
        if (!w16ui_module_image32(c,module,icon_name,14,&icon)) return 0;
        if (!icon) style &= ~0x80u;                          /* the module has no such icon: no icon */
    }
    box_params n = {sizeof(n),(HWND)owner,0,t,k,style,0,(uintptr_t)le32(p + 24),
                    (void (W32API *)(void *))callback,le32(p + 32)};
    int slot = -1; HANDLE hook = 0;
    typedef HANDLE (W32API *set_fn)(int,box_hook_fn,HINSTANCE,uint32_t);
    typedef BOOL (W32API *unhook_fn)(HANDLE);
    typedef BOOL (W32API *destroy_fn)(uintptr_t);
    set_fn set_hook = 0; unhook_fn unhook = 0; destroy_fn destroy = 0;
    if (icon) {
        box_api.thread = (uint32_t (W32API *)(void))c->ops.resolve(c->opaque,"kernel32.dll","GetCurrentThreadId");
        box_api.parent = (HWND (W32API *)(HWND))c->ops.resolve(c->opaque,"user32.dll","GetParent");
        box_api.item = (HWND (W32API *)(HWND,int))c->ops.resolve(c->opaque,"user32.dll","GetDlgItem");
        box_api.send = (intptr_t (W32API *)(HWND,UINT,WPARAM,LPARAM))c->ops.resolve(c->opaque,"user32.dll","SendMessageA");
        box_api.next = (intptr_t (W32API *)(HANDLE,int,WPARAM,LPARAM))c->ops.resolve(c->opaque,"user32.dll","CallNextHookEx");
        set_hook = (set_fn)c->ops.resolve(c->opaque,"user32.dll","SetWindowsHookExA");
        unhook = (unhook_fn)c->ops.resolve(c->opaque,"user32.dll","UnhookWindowsHookEx");
        destroy = (destroy_fn)c->ops.resolve(c->opaque,"user32.dll","DestroyIcon");
        if (!box_api.thread || !box_api.parent || !box_api.item || !box_api.send || !box_api.next || !set_hook || !unhook || !destroy) {
            if (destroy) destroy(icon);
            return w16ui_fail(c,127,"win16-native-export-missing");
        }
        for (int i = 0; i < BOX_ICONS; i++) if (!box_icons[i].hook) { slot = i; break; }
        uint32_t thread = box_api.thread();
        if (slot >= 0 && (hook = set_hook(5 /* WH_CBT */,box_icon_hook,0,thread))) {
            box_icons[slot].thread = thread; box_icons[slot].icon = icon; box_icons[slot].done = 0; box_icons[slot].hook = hook;
            n.lpszIcon = (const char *)(uintptr_t)32512;     /* IDI_APPLICATION holds the place until the hook */
        } else n.dwStyle &= ~0x80u;                          /* no hook: no icon rather than another one */
    }
    *result = (uint16_t)((box_fn)address)(&n);
    if (hook) { unhook(hook); box_icons[slot].hook = 0; }
    if (icon) destroy(icon);
    return 1;
}
int w16ui_special(struct w16ui *c, const struct w16ui_export *e, const uint32_t *a,
                  struct w16ui_scope *scope, uintptr_t *result) {
    uintptr_t hwnd, instance;
    if(w16ui_comm_owned(e))return w16ui_comm_export(c,e,a,scope,result);     /* fx-win16beta: comm16.c */
    if(w16ui_inst16_owned(e))return w16ui_inst16_export(c,e,a,scope,result);   /* fx-inst-win16 */
    if(w16ui_inst16b_owned(e))return w16ui_inst16b_export(c,e,a,scope,result);   /* fx-inst-win16 (ACME) */
    if(w16ui_transfer_owned(e))return w16ui_transfer_export(c,e,a,scope,result);
    if(w16ui_compat_owned(e))return w16ui_compat_export(c,e,a,scope,result);
    if(w16ui_win98_owned(e))return w16ui_win98_export(c,e,a,scope,result);   /* fx-win16beta */
    if(w16ui_win31_owned(e))return w16ui_win31_export(c,e,a,scope,result);   /* fx-win16beta: win31api.c */
    if(e->module[0]=='O')return w16ui_ole1_export(c,e,a,scope,result);       /* fx-win16beta: OLECLI, OLESVR */
    if(e->module[0]=='K')return w16ui_kernel_export(c,e,a,scope,result);
    if(e->module[0]=='S')return w16ui_shell_export(c,e,a,scope,result);
    if(e->module[0]=='M')return w16ui_multimedia_export(c,e,a,scope,result);
    if(e->module[0]=='G')return w16ui_gdi_export(c,e,a,scope,result);
    if(e->module[0]=='C')return w16ui_dialog_export(c,e,a,scope,result);
    if(e->module[0]=='V')return w16ui_version_export(c,e,a,scope,result);
    if (e->module[0] == 'T') {
        if(e->ordinal!=80) {
            uint32_t value;
            if(!c->ops.toolhelp)return w16ui_fail(c,50,"win16-toolhelp-runtime-unbound");
            if(!c->ops.toolhelp(c->opaque,e->ordinal,a,&value))return 0;
            *result=value;return 1;
        }
        /* TOOLHELP.TimerCount: both clocks are milliseconds since boot in
         * our one system VM. Reject an invalid caller size before writing. */
        uint32_t fields[3];
        if (!read(c,a[0],fields,sizeof(fields)) || fields[0] != 12)
            return w16ui_fail(c,87,"win16-timerinfo-size");
        typedef uint32_t (W32API *clock_fn)(void);
        uintptr_t address = c->ops.resolve(c->opaque,"kernel32.dll","GetTickCount");
        if (!address) return w16ui_fail(c,127,"win16-native-export-missing");
        fields[1] = fields[2] = ((clock_fn)address)();
        *result = 1;
        return write(c,a[0],fields,sizeof(fields));
    }
    /* fx-pointprint c32: USER exports the original Windows 98 SE printer drivers import for their setup dialogs and
     * messages (PSCRIPT.DRV and UNIDRV.DLL: GetDlgItemInt; HPPCL5MS.DRV: MessageBoxIndirect; Wine 10.0
     * dlls/user.exe16/user.exe16.spec 95 "GetDlgItemInt(word s_word ptr word)", 827 "MessageBoxIndirect(ptr)"). */
    if (e->ordinal == 95 && e->module[0] == 'U' && e->module[1] == 'S') {
        /* UINT GetDlgItemInt(HWND, int, BOOL FAR *lpTranslated, BOOL bSigned) (Windows 3.1 SDK): 0 and *lpTranslated FALSE
         * when the text is not a number or does not fit a 16-bit int (bSigned) or UINT; lpTranslated may be NULL. */
        uintptr_t dialog; BOOL ok = 0; uint16_t translated = 0;
        if (!get_handle(c,W16UI_WINDOW,a[0],&dialog)) return 0;
        RESOLVE("GetDlgItemInt",UINT,(HWND,int,BOOL *,BOOL));
        UINT value = call((HWND)dialog,(int)(int16_t)a[1],&ok,a[3] != 0);
        if (ok && (a[3] ? (int)value < -32768 || (int)value > 32767 : value > 65535u)) ok = 0;
        translated = ok ? 1 : 0;
        if (a[2] && !write(c,a[2],&translated,2)) return 0;
        *result = ok ? (uint16_t)value : 0; return 1;
    }
    if (e->ordinal == 827 && e->module[0] == 'U' && e->module[1] == 'S') return message_box_indirect(c,a,scope,result);
    switch (e->ordinal) {
    case 420:return w16ui_wsprintf(c,a,scope,result);
    case 181: {
        /* fx-syscolor: SetSysColors (USER.181), VOID SetSysColors16(INT16 count, const INT16 *indices,
         * const COLORREF *values) (Windows 3.1 SDK; Wine 10.0 dlls/user.exe16/user.c SetSysColors16 widens
         * the INT16 index list and calls SetSysColors). USER32 applies the colours, notifies every
         * top-level window (WM_SYSCOLORCHANGE) and the desktop's session overlay, as for a Win32 caller. */
        int count=(int16_t)a[0];
        *result=0;
        if(count<=0)return 1;
        int *indices=w16ui_scope_block(c,scope,(uint32_t)count*sizeof(int));
        uint32_t *values=w16ui_scope_block(c,scope,(uint32_t)count*4u);
        int16_t *list=w16ui_scope_block(c,scope,(uint32_t)count*2u);
        if(!indices || !values || !list)return w16ui_fail(c,8,"win16-setsyscolors-memory");
        if(!read(c,a[1],list,(unsigned)count*2u) || !read(c,a[2],values,(unsigned)count*4u))return 0;
        for(int i=0;i<count;i++)indices[i]=list[i];
        RESOLVE("SetSysColors",int,(int,const int *,const uint32_t *));
        call(count,indices,values);
        return 1;
    }
    case 178: {
        uintptr_t accel;struct w16_msg g;MSG m;
        if(!get_handle(c,W16UI_WINDOW,a[0],&hwnd) || !get_handle(c,W16UI_GLOBAL,a[1],&accel) ||
           !read(c,a[2],&g,sizeof(g)) || !w16ui_record32(c,W16UI_MSG,&g,&m))return 0;
        RESOLVE("TranslateAcceleratorA",int,(HWND,HACCEL,MSG *));
        *result=call((HWND)hwnd,(HACCEL)accel,&m);return 1;
    }
    case 173: case 174: case 175:return w16ui_image_export(c,e,a,scope,result);
    case 87: case 89: case 150: case 176: case 177: case 239: case 241:
    case 218: case 219: case 220: case 240: case 242:
        return w16ui_resource_export(c,e,a,scope,result);
    case 57: {
        struct w16_wndclass guest;
        WNDCLASSA native;
        if (!read(c,a[0],&guest,sizeof(guest)) || !w16ui_record32(c,W16UI_WNDCLASS,&guest,&native)) return 0;
        /* CS_GLOBALCLASS (4000h, Windows 3.1 SDK): any module finds the class by name; the
         * native lookup treats a class of instance 0 so. A class registered by a library
         * is global too: the Microsoft Setup Toolkit's MSUILSTF.DLL registers its "PRO" and
         * "stext" dialog controls without CS_GLOBALCLASS and MSINSSTF.DLL creates dialogs
         * of them with its own instance, which Windows 3.1 and 95 accept (Wine 10.0
         * server/class.c find_class would not; the installers need the wider rule). */
        if ((guest.style & 0x4000u) || (c->ops.library_instance && c->ops.library_instance(c->opaque,guest.instance))) native.hInstance = 0;
        native.lpszMenuName = w16ui_scope_string(c,scope,guest.menu_name,1);
        native.lpszClassName = w16ui_scope_string(c,scope,guest.class_name,1);
        if ((guest.menu_name && !native.lpszMenuName) || !native.lpszClassName) return 0;
        RESOLVE("RegisterClassA",ATOM,(const WNDCLASSA *));
        const char *menu=native.lpszMenuName;unsigned slot=64;
        if(menu) {
            for(slot=0;slot<64;slot++)if(!c->class_menus[slot].atom)break;
            if(slot==64)return w16ui_fail(c,8,"win16-class-menu-table");
            c->class_menus[slot].menu_id=0;c->class_menus[slot].menu[0]=0;c->class_menus[slot].name[0]=0;
            if((uintptr_t)native.lpszClassName>65535) {unsigned n=0;while(native.lpszClassName[n] && n<255){c->class_menus[slot].name[n]=native.lpszClassName[n];n++;}c->class_menus[slot].name[n]=0;}
            if((uintptr_t)menu>65535){unsigned n=0;while(menu[n] && n<255){c->class_menus[slot].menu[n]=menu[n];n++;}c->class_menus[slot].menu[n]=0;}
            else c->class_menus[slot].menu_id=(uint16_t)(uintptr_t)menu;
            c->class_menus[slot].instance=guest.instance;c->class_menus[slot].menu_far=guest.menu_name;native.lpszMenuName=0;
        }
        *result = call(&native);
        if(*result && slot<64)c->class_menus[slot].atom=(uint16_t)*result;
        if(*result && (uintptr_t)native.lpszClassName>65535)for(unsigned k=0;k<64;k++) if(!c->owned_classes[k].used) {
            unsigned n=0;while(native.lpszClassName[n] && n<63){c->owned_classes[k].name[n]=native.lpszClassName[n];n++;}
            if(native.lpszClassName[n])break;           /* too long to track: it stays registered */
            c->owned_classes[k].name[n]=0;c->owned_classes[k].instance=guest.instance;
            c->owned_classes[k].native=(uintptr_t)native.hInstance;c->owned_classes[k].used=1;break;
        }
        return 1;
    }
    case 41: case 452: {
        unsigned shift = e->ordinal == 452;
        const char *cls = w16ui_scope_string(c,scope,a[shift],1);
        const char *text = w16ui_scope_string(c,scope,a[shift+1],0);
        if ((a[shift] && !cls) || (a[shift+1] && !text) ||
            !get_handle(c,W16UI_WINDOW,a[shift+7],&hwnd) ||
            !get_handle(c,W16UI_INSTANCE,a[shift+9],&instance)) return 0;
        uintptr_t menu;
        /* For WS_CHILD, hMenu is a control ID, not an HMENU. */
        if (a[shift+2] & 0x40000000u) menu = (uint16_t)a[shift+8];
        else if (!get_handle(c,W16UI_MENU,a[shift+8],&menu)) return 0;
        uint16_t automatic_menu=0;
        if(!menu && !(a[shift+2]&0x40000000u))for(unsigned slot=0;slot<64;slot++) {
            if(!c->class_menus[slot].atom)continue;
            int match=(uintptr_t)cls<=65535?(uintptr_t)cls==c->class_menus[slot].atom:0;
            if((uintptr_t)cls>65535){unsigned n=0;while(cls[n] && ((cls[n]>='a' && cls[n]<='z')?cls[n]-32:cls[n])==((c->class_menus[slot].name[n]>='a' && c->class_menus[slot].name[n]<='z')?c->class_menus[slot].name[n]-32:c->class_menus[slot].name[n]))n++;match=!cls[n] && !c->class_menus[slot].name[n];}
            if(!match)continue;
            uint32_t name=c->class_menus[slot].menu_id,temp=0;
            if(!name) {
                unsigned n=0;while(c->class_menus[slot].menu[n])n++;
                if(!c->ops.temporary || !c->ops.temporary(c->opaque,n+1,&temp))return 0;
                if(!w16ui_write(c,temp,c->class_menus[slot].menu,n+1)){c->ops.free_temporary(c->opaque,temp);return 0;}name=temp;
            }
            uint32_t args[2]={c->class_menus[slot].instance,name};uintptr_t result=0;
            const struct w16ui_export *entry=w16ui_find_export("USER",150,0);
            int ok=entry && w16ui_resource_export(c,entry,args,scope,&result);
            if(temp)c->ops.free_temporary(c->opaque,temp);
            if(!ok || !get_handle(c,W16UI_MENU,(uint16_t)result,&menu))return 0;
            automatic_menu=(uint16_t)result;break;
        }
        int x = (int16_t)a[shift+3], y = (int16_t)a[shift+4];
        int cx = (int16_t)a[shift+5], cy = (int16_t)a[shift+6];
        if (y == -32768) y = (int)0x80000000u;
        if (cy == -32768) cy = (int)0x80000000u;
        if (x == -32768) x = (int)0x80000000u;
        if (cx == -32768) cx = (int)0x80000000u;
        /* fx-win16beta: an MDI client's creation parameter is a CLIENTCREATESTRUCT16 {HMENU16 hWindowMenu; UINT16
         * idFirstChild}, widened for USER32's MDICLIENT class (Wine 10.0 user.exe16/message.c mdiclient_proc16
         * converts it at WM_CREATE for a 16-bit instance). Any other class gets the 16-bit value unchanged. */
        void *parameter=(void *)(uintptr_t)a[shift+10];
        struct {uintptr_t window_menu;unsigned first_child;} client;
        if(a[shift+10] && (uintptr_t)cls>65535) {
            static const char mdi[]="MDICLIENT";unsigned n=0;
            while(mdi[n] && cls[n] && ((cls[n]>='a' && cls[n]<='z')?cls[n]-32:cls[n])==mdi[n])n++;
            if(!mdi[n] && !cls[n]) {
                uint16_t guest[2];
                if(!read(c,a[shift+10],guest,sizeof(guest)) || !get_handle(c,W16UI_MENU,guest[0],&client.window_menu))return 0;
                client.first_child=guest[1];parameter=&client;
            }
        }
        RESOLVE("CreateWindowExA",HWND,(DWORD,const char *,const char *,DWORD,int,int,int,int,HWND,HANDLE,HINSTANCE,void *));
        HWND window = call(shift?a[0]:0,cls,text,a[shift+2],x,y,cx,cy,(HWND)hwnd,(HANDLE)menu,
                           (HINSTANCE)instance,parameter);
        if(!window && automatic_menu) {
            uintptr_t destroy=c->ops.resolve(c->opaque,"user32.dll","DestroyMenu");
            if(destroy){typedef BOOL(W32API *fn)(HMENU);((fn)destroy)((HMENU)menu);}w16ui_forget(c,W16UI_MENU,automatic_menu);
        }
        int ok=result_handle(c,W16UI_WINDOW,(uintptr_t)window,result);
        if(ok && window)c->handles[(uint16_t)*result].win16=1;
        return ok;
    }
    case 108: case 109: {
        int value;
        if (!w16ui_get_message(c,a[0],(uint16_t)a[1],(uint16_t)a[2],(uint16_t)a[3],
                              e->ordinal == 109?a[4]:0,e->ordinal == 109,c->ops.yield,&value)) return 0;
        *result = (uint16_t)value;
        return 1;
    }
    case 107: case 110: case 111: case 122: {
        unsigned shift = e->ordinal == 122;
        struct w16ui_message m = {(uint16_t)a[shift],(uint16_t)a[shift+1],(uint16_t)a[shift+2],a[shift+3]};
        /* fx-win16beta: DefWindowProc16's WM_DROPOBJECT/WM_QUERYDROPOBJECT answers (win31api.c), which the 16->32
         * conversion would decline to 0: a window with WS_EX_ACCEPTFILES accepts a DragObject drop, as on Windows. */
        if (e->ordinal == 107 && (m.message == 0x22a || m.message == 0x22b)) {
            uint32_t value;
            if (!w16ui_window32(c,m.hwnd,&hwnd) || !w16ui_drag_default(c,hwnd,m.message,&value)) return 0;
            *result = value;
            return 1;
        }
        uintptr_t procedure = 0;
        if(e->ordinal==107) {procedure=c->ops.resolve(c->opaque,"user32.dll","DefWindowProcA");
            if(!procedure)return w16ui_fail(c,127,"win16-native-export-missing");}
        if (shift && !w16ui_callback32(c,a[0],0,&procedure)) return 0;
        uint32_t value;
        if (!w16ui_send(c,&m,(WNDPROC)procedure,e->ordinal == 110,&value)) return 0;
        *result = value;
        return 1;
    }
    case 113: case 114: { /* TranslateMessage / DispatchMessage */
        struct w16_msg guest;
        MSG native;
        if (!read(c,a[0],&guest,sizeof(guest)) || !w16ui_record32(c,W16UI_MSG,&guest,&native)) return 0;
        if (e->ordinal == 113) {
            RESOLVE("TranslateMessage",BOOL,(const MSG *));
            *result = call(&native);
        } else {
            uint32_t value;
            if (!w16ui_dispatch(c,&guest,&value)) return 0;
            *result = value;
        }
        return 1;
    }
    case 135: case 136: {
        if (!get_handle(c,W16UI_WINDOW,a[0],&hwnd)) return 0;
        int index = (int16_t)a[1];
        if (e->ordinal == 135) {
            RESOLVE("GetWindowLongA",LONG,(HWND,int));
            uintptr_t value = (uint32_t)call((HWND)hwnd,index);
            if (index == -4) { uint32_t farproc; if (!w16ui_callback16(c,value,&farproc)) return 0; *result = farproc; }
            else if (index == -6 || index == -8) return result_handle(c,index == -6?W16UI_INSTANCE:W16UI_WINDOW,value,result);
            else *result = value;
        } else {
            uintptr_t value = a[2];
            if (index == -4 && !w16ui_callback32(c,a[2],0,&value)) return 0;
            if ((index == -6 || index == -8) && !get_handle(c,index == -6?W16UI_INSTANCE:W16UI_WINDOW,a[2],&value)) return 0;
            RESOLVE("SetWindowLongA",LONG,(HWND,int,LONG));
            /* PE32 procedure storage is 32-bit even on a 64-bit host model. */
            if (value > UINT32_MAX) return w16ui_fail(c,50,"win16-procedure-outside-pe32");
            uintptr_t previous = (uint32_t)call((HWND)hwnd,index,(LONG)value);
            if (index == -4) { uint32_t farproc; if (!w16ui_callback16(c,previous,&farproc)) return 0; *result = farproc; }
            else if (index == -6 || index == -8) return result_handle(c,index == -6?W16UI_INSTANCE:W16UI_WINDOW,previous,result);
            else *result = previous;
        }
        return 1;
    }
    case 10: {
        if (!get_handle(c,W16UI_WINDOW,a[0],&hwnd)) return 0;
        uintptr_t procedure;
        if (!w16ui_callback32_as(c,a[3],0,W16UI_PROC_TIMER,&procedure)) return 0;
        RESOLVE("SetTimer",uintptr_t,(HWND,uintptr_t,UINT,TIMERPROC));
        *result = (uint16_t)call((HWND)hwnd,a[1],a[2],(TIMERPROC)procedure);
        return 1;
    }
    case 266:
        if (!c->ops.queue_size) return w16ui_fail(c,50,"win16-task-queue-adapter-unbound");
        *result = c->ops.queue_size(c->opaque,a[0]);
        return 1;
    case 404: {
        if(!get_handle(c,W16UI_INSTANCE,a[0],&instance))return 0;
        const char *name=w16ui_scope_string(c,scope,a[1],1);
        if(a[1] && !name)return 0;
        RESOLVE("GetClassInfoA",BOOL,(HINSTANCE,const char *,WNDCLASSA *));
        WNDCLASSA native;
        if(!call((HINSTANCE)instance,name,&native)){*result=0;return 1;}
        if((uintptr_t)native.lpszMenuName>65535)return w16ui_fail(c,50,"win16-class-menu-pointer");
        struct w16_wndclass guest;
        if(!w16ui_record16(c,W16UI_WNDCLASS,&native,&guest))return 0;
        guest.class_name=a[1];guest.menu_name=(uint32_t)(uintptr_t)native.lpszMenuName;
        if(!write(c,a[2],&guest,sizeof(guest)))return 0;
        *result=1;return 1;
    }
    default: return w16ui_fail(c,50,"win16-special-export-unimplemented");
    }
}

/* A freed module takes its window classes with it (Windows frees the classes an application or library
 * registered when its module goes; the string-named ones are tracked at RegisterClass). */
void w16ui_classes_release(struct w16ui *c,uint16_t instance) {
    if(!instance || c->dying || !c->ops.resolve)return;
    uintptr_t address=0;
    for(unsigned k=0;k<64;k++) {
        if(!c->owned_classes[k].used || c->owned_classes[k].instance!=instance)continue;
        if(!address)address=c->ops.resolve(c->opaque,"user32.dll","UnregisterClassA");
        if(address)((BOOL (W32API *)(const char *,void *))address)(c->owned_classes[k].name,(void *)c->owned_classes[k].native);
        c->owned_classes[k].used=0;
    }
}
