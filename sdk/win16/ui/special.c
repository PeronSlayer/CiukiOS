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

int w16ui_special(struct w16ui *c, const struct w16ui_export *e, const uint32_t *a,
                  struct w16ui_scope *scope, uintptr_t *result) {
    uintptr_t hwnd, instance;
    if(w16ui_inst16_owned(e))return w16ui_inst16_export(c,e,a,scope,result);   /* fx-inst-win16 */
    if(w16ui_inst16b_owned(e))return w16ui_inst16b_export(c,e,a,scope,result);   /* fx-inst-win16 (ACME) */
    if(w16ui_transfer_owned(e))return w16ui_transfer_export(c,e,a,scope,result);
    if(w16ui_compat_owned(e))return w16ui_compat_export(c,e,a,scope,result);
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
    if (e->ordinal == 827 && e->module[0] == 'U' && e->module[1] == 'S') {
        /* int MessageBoxIndirect(const MSGBOXPARAMS FAR *) (Windows 95 SDK, 16-bit: cbSize DWORD, hwndOwner, hInstance,
         * lpszText, lpszCaption, dwStyle, lpszIcon, dwContextHelpId, lpfnMsgBoxCallback, dwLanguageId; 36 bytes). The text
         * and caption are strings; a resource-id text, a user icon or a help callback are not offered: the box shows the
         * text with the standard icon of dwStyle (MB_USERICON 80h cleared). */
        uint8_t p[36]; uintptr_t owner = 0;
        if (!read(c,a[0],p,sizeof(p))) return 0;
        uint32_t size = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
        uint16_t window = (uint16_t)(p[4] | p[5] << 8);
        uint32_t text = (uint32_t)p[8] | (uint32_t)p[9] << 8 | (uint32_t)p[10] << 16 | (uint32_t)p[11] << 24;
        uint32_t caption = (uint32_t)p[12] | (uint32_t)p[13] << 8 | (uint32_t)p[14] << 16 | (uint32_t)p[15] << 24;
        uint32_t style = (uint32_t)p[16] | (uint32_t)p[17] << 8 | (uint32_t)p[18] << 16 | (uint32_t)p[19] << 24;
        if (size < sizeof(p) || (text && !(text >> 16)) || (caption && !(caption >> 16))) { *result = 0; return 1; }
        if (window && !get_handle(c,W16UI_WINDOW,window,&owner)) return 0;
        const char *t = text ? w16ui_scope_string(c,scope,text,1) : "", *k = caption ? w16ui_scope_string(c,scope,caption,1) : 0;
        if (!t || (caption && !k)) return 0;
        RESOLVE("MessageBoxA",int,(HWND,const char *,const char *,UINT));
        *result = (uint16_t)call((HWND)owner,t,k,style & ~0x80u); return 1;
    }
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
            c->class_menus[slot].instance=guest.instance;native.lpszMenuName=0;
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
        RESOLVE("CreateWindowExA",HWND,(DWORD,const char *,const char *,DWORD,int,int,int,int,HWND,HANDLE,HINSTANCE,void *));
        HWND window = call(shift?a[0]:0,cls,text,a[shift+2],x,y,cx,cy,(HWND)hwnd,(HANDLE)menu,
                           (HINSTANCE)instance,(void *)(uintptr_t)a[shift+10]);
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
