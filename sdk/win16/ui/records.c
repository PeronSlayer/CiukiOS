/* SPDX-License-Identifier: MIT */
#include "internal.h"

/* Native records absent from the current USER SDK, with Win32 field widths. */
struct native_delete { UINT type, control, item; HWND hwnd; uintptr_t data; };
struct native_compare { UINT type, control; HWND hwnd; UINT item1; uintptr_t data1; UINT item2; uintptr_t data2; DWORD locale; };
struct field { uint16_t guest, native; uint8_t gsize, nsize, kind; };
struct layout { const struct field *fields; uint32_t count, guest, native; };
#define FIELD(g, gf, n, nf, k) {offsetof(struct g, gf), offsetof(n, nf), sizeof(((struct g *)0)->gf), sizeof(((n *)0)->nf), k}
#define F(g, gf, n, nf) FIELD(g, gf, n, nf, 0)
#define S(g, gf, n, nf) FIELD(g, gf, n, nf, 100)
static const struct field point[] = {
    S(w16_point,x,POINT,x), S(w16_point,y,POINT,y)
};
static const struct field rect[] = {
    S(w16_rect,left,RECT,left), S(w16_rect,top,RECT,top),
    S(w16_rect,right,RECT,right), S(w16_rect,bottom,RECT,bottom)
};
static const struct field msg[] = {
    FIELD(w16_msg,hwnd,MSG,hwnd,W16UI_WINDOW), F(w16_msg,message,MSG,message),
    F(w16_msg,wparam,MSG,wParam), F(w16_msg,lparam,MSG,lParam), F(w16_msg,time,MSG,time),
    S(w16_msg,point.x,MSG,pt.x), S(w16_msg,point.y,MSG,pt.y)
};
static const struct field wndclass[] = {
    F(w16_wndclass,style,WNDCLASSA,style), FIELD(w16_wndclass,procedure,WNDCLASSA,lpfnWndProc,101),
    S(w16_wndclass,class_extra,WNDCLASSA,cbClsExtra), S(w16_wndclass,window_extra,WNDCLASSA,cbWndExtra),
    FIELD(w16_wndclass,instance,WNDCLASSA,hInstance,W16UI_INSTANCE),
    FIELD(w16_wndclass,icon,WNDCLASSA,hIcon,W16UI_ICON), FIELD(w16_wndclass,cursor,WNDCLASSA,hCursor,W16UI_CURSOR),
    FIELD(w16_wndclass,background,WNDCLASSA,hbrBackground,103),
    F(w16_wndclass,menu_name,WNDCLASSA,lpszMenuName), F(w16_wndclass,class_name,WNDCLASSA,lpszClassName)
};
static const struct field create[] = {
    F(w16_create,parameter,CREATESTRUCTA,lpCreateParams),
    FIELD(w16_create,instance,CREATESTRUCTA,hInstance,W16UI_INSTANCE),
    FIELD(w16_create,menu,CREATESTRUCTA,hMenu,W16UI_MENU), FIELD(w16_create,parent,CREATESTRUCTA,hwndParent,W16UI_WINDOW),
    S(w16_create,cy,CREATESTRUCTA,cy), S(w16_create,cx,CREATESTRUCTA,cx),
    S(w16_create,y,CREATESTRUCTA,y), S(w16_create,x,CREATESTRUCTA,x),
    F(w16_create,style,CREATESTRUCTA,style), F(w16_create,name,CREATESTRUCTA,lpszName),
    F(w16_create,class_name,CREATESTRUCTA,lpszClass), F(w16_create,extended_style,CREATESTRUCTA,dwExStyle)
};
static const struct field paint[] = {
    FIELD(w16_paint,dc,PAINTSTRUCT,hdc,W16UI_DC), F(w16_paint,erase,PAINTSTRUCT,fErase),
    S(w16_paint,rect.left,PAINTSTRUCT,rcPaint.left), S(w16_paint,rect.top,PAINTSTRUCT,rcPaint.top),
    S(w16_paint,rect.right,PAINTSTRUCT,rcPaint.right), S(w16_paint,rect.bottom,PAINTSTRUCT,rcPaint.bottom),
    F(w16_paint,restore,PAINTSTRUCT,fRestore), F(w16_paint,incremental,PAINTSTRUCT,fIncUpdate)
};
static const struct field position[] = {
    FIELD(w16_windowpos,hwnd,WINDOWPOS,hwnd,W16UI_WINDOW),
    FIELD(w16_windowpos,after,WINDOWPOS,hwndInsertAfter,102),
    S(w16_windowpos,x,WINDOWPOS,x), S(w16_windowpos,y,WINDOWPOS,y),
    S(w16_windowpos,cx,WINDOWPOS,cx), S(w16_windowpos,cy,WINDOWPOS,cy), F(w16_windowpos,flags,WINDOWPOS,flags)
};
static const struct field drawitem[] = {
    F(w16_drawitem,type,DRAWITEMSTRUCT,CtlType), F(w16_drawitem,control,DRAWITEMSTRUCT,CtlID),
    F(w16_drawitem,item,DRAWITEMSTRUCT,itemID), F(w16_drawitem,action,DRAWITEMSTRUCT,itemAction),
    F(w16_drawitem,state,DRAWITEMSTRUCT,itemState), FIELD(w16_drawitem,hwnd,DRAWITEMSTRUCT,hwndItem,W16UI_WINDOW),
    FIELD(w16_drawitem,dc,DRAWITEMSTRUCT,hDC,W16UI_DC),
    S(w16_drawitem,rect.left,DRAWITEMSTRUCT,rcItem.left), S(w16_drawitem,rect.top,DRAWITEMSTRUCT,rcItem.top),
    S(w16_drawitem,rect.right,DRAWITEMSTRUCT,rcItem.right), S(w16_drawitem,rect.bottom,DRAWITEMSTRUCT,rcItem.bottom),
    F(w16_drawitem,data,DRAWITEMSTRUCT,itemData)
};
static const struct field measureitem[] = {
    F(w16_measureitem,type,MEASUREITEMSTRUCT,CtlType), F(w16_measureitem,control,MEASUREITEMSTRUCT,CtlID),
    F(w16_measureitem,item,MEASUREITEMSTRUCT,itemID), F(w16_measureitem,width,MEASUREITEMSTRUCT,itemWidth),
    F(w16_measureitem,height,MEASUREITEMSTRUCT,itemHeight), F(w16_measureitem,data,MEASUREITEMSTRUCT,itemData)
};
static const struct field deleteitem[] = {
    F(w16_deleteitem,type,struct native_delete,type), F(w16_deleteitem,control,struct native_delete,control),
    F(w16_deleteitem,item,struct native_delete,item), FIELD(w16_deleteitem,hwnd,struct native_delete,hwnd,W16UI_WINDOW),
    F(w16_deleteitem,data,struct native_delete,data)
};
static const struct field compareitem[] = {
    F(w16_compareitem,type,struct native_compare,type), F(w16_compareitem,control,struct native_compare,control),
    FIELD(w16_compareitem,hwnd,struct native_compare,hwnd,W16UI_WINDOW),
    F(w16_compareitem,item1,struct native_compare,item1), F(w16_compareitem,data1,struct native_compare,data1),
    F(w16_compareitem,item2,struct native_compare,item2), F(w16_compareitem,data2,struct native_compare,data2)
};
static const struct field mdi[] = {
    F(w16_mdicreate,class_name,MDICREATESTRUCTA,szClass), F(w16_mdicreate,title,MDICREATESTRUCTA,szTitle),
    FIELD(w16_mdicreate,owner,MDICREATESTRUCTA,hOwner,W16UI_INSTANCE),
    S(w16_mdicreate,x,MDICREATESTRUCTA,x), S(w16_mdicreate,y,MDICREATESTRUCTA,y),
    S(w16_mdicreate,cx,MDICREATESTRUCTA,cx), S(w16_mdicreate,cy,MDICREATESTRUCTA,cy),
    F(w16_mdicreate,style,MDICREATESTRUCTA,style), F(w16_mdicreate,parameter,MDICREATESTRUCTA,lParam)
};
#define L(a,g,n) {a, sizeof(a)/sizeof(*a), sizeof(struct g), sizeof(n)}
static const struct layout layouts[] = {
    L(point,w16_point,POINT), L(rect,w16_rect,RECT), L(msg,w16_msg,MSG),
    L(wndclass,w16_wndclass,WNDCLASSA), L(create,w16_create,CREATESTRUCTA),
    L(paint,w16_paint,PAINTSTRUCT), L(position,w16_windowpos,WINDOWPOS),
    L(drawitem,w16_drawitem,DRAWITEMSTRUCT), L(measureitem,w16_measureitem,MEASUREITEMSTRUCT),
    L(deleteitem,w16_deleteitem,struct native_delete), L(compareitem,w16_compareitem,struct native_compare),
    {0,0,20,40}, L(mdi,w16_mdicreate,MDICREATESTRUCTA)
};
static uintptr_t get(const uint8_t *p, unsigned n) {
    uintptr_t r = 0;
    for (unsigned i = 0; i < n; i++) r |= (uintptr_t)p[i] << (8*i);
    return r;
}
static void put(uint8_t *p, unsigned n, uintptr_t v) {
    for (unsigned i = 0; i < n; i++) p[i] = (uint8_t)(v >> (8*i));
}
uint32_t w16ui_record_size16(unsigned r) { return r < sizeof(layouts)/sizeof(*layouts) ? layouts[r].guest : 0; }
uint32_t w16ui_record_size32(unsigned r) { return r < sizeof(layouts)/sizeof(*layouts) ? layouts[r].native : 0; }
static int convert(struct w16ui *c, unsigned record, const void *in, void *out, int to32) {
    if (!w16ui_record_size16(record) || !in || !out)
        return w16ui_fail(c, 87, "win16-record-argument");
    const struct layout *l = &layouts[record];
    uint8_t *dst = out;
    const uint8_t *src = in;
    for (unsigned i = 0; i < (to32 ? l->native : l->guest); i++) dst[i] = 0;
    if (record == W16UI_MINMAX) {
        for (unsigned i = 0; i < 10; i++) {
            uintptr_t v = get(src+i*(to32?2:4),to32?2:4);
            if (to32) v = (uintptr_t)(intptr_t)(int16_t)v;
            put(dst+i*(to32?4:2),to32?4:2,v);
        }
        return 1;
    }
    for (unsigned i = 0; i < l->count; i++) {
        const struct field *f = &l->fields[i];
        uintptr_t v = get(src+(to32?f->guest:f->native),to32?f->gsize:f->nsize);
        if (f->kind == 100 && to32) v = (uintptr_t)(intptr_t)(int16_t)v;
        else if (f->kind == 101) {
            if (to32) {
                uint16_t instance = record == W16UI_WNDCLASS ? (uint16_t)get(src+10,2) : 0;
                if (!w16ui_callback32(c,(uint32_t)v,instance,&v)) return 0;
            } else {
                uint32_t fp;
                if (!w16ui_callback16(c,v,&fp)) return 0;
                v = fp;
            }
        } else if (f->kind && f->kind != 100) {
            unsigned kind = f->kind == 102 ? W16UI_WINDOW : f->kind == 103 ? W16UI_GDI : f->kind;
            if(f->kind==103 && v<=31) { /* system-color brush pseudo handle */ }
            else if(f->kind==102 && v<=1) { /* HWND_TOP / HWND_BOTTOM */ }
            else if (f->kind == 102 && ((to32 && (uint16_t)v >= 0xfffe) ||
                (!to32 && (v == (uintptr_t)-1 || v == (uintptr_t)-2)))) {
                if (to32) v = (uintptr_t)(intptr_t)(int16_t)v;
            } else if (to32) {
                if (!w16ui_handle32(c,kind,(uint16_t)v,&v)) return 0;
            } else {
                uint16_t h;
                if (!w16ui_handle16(c,kind,v,&h)) return 0;
                v = h;
            }
        }
        put(dst+(to32?f->native:f->guest),to32?f->nsize:f->gsize,v);
    }
    if (record == W16UI_PAINT) {
        unsigned g = offsetof(struct w16_paint,reserved), n = offsetof(PAINTSTRUCT,rgbReserved);
        for (unsigned i = 0; i < 16; i++) dst[(to32?n:g)+i] = src[(to32?g:n)+i];
    }
    return 1;
}
int w16ui_record32(struct w16ui *c, unsigned r, const void *in, void *out) { return convert(c,r,in,out,1); }
int w16ui_record16(struct w16ui *c, unsigned r, const void *in, void *out) { return convert(c,r,in,out,0); }
/* fx-pointprint c35: the Win16 HELPINFO (Windows 95 SDK 16-bit WINUSER.H, WINVER 0x0400: DWORD cbSize; int iContextType;
 * int iCtrlId; HANDLE hItemHandle; DWORD dwContextId; POINT MousePos; with the 16-bit int, HANDLE and POINT: 18 bytes,
 * every field at its natural 2-byte alignment), as Windows 95/98 give it to a Win16 program in WM_HELP's lParam and to
 * its MSGBOXCALLBACK. The item is a window (HELPINFO_WINDOW) or a menu (HELPINFO_MENUITEM) handle.
 * To 16 bits: cbSize 18, the context type and control id truncated to 16 bits, the item's 16-bit handle (0 when it has
 * none: the item is left out, as a NULL one), the context id and the pointer position as 16-bit coordinates.
 * To 32 bits (a Win16 program's SendMessage/DefWindowProc of WM_HELP): cbSize sizeof(HELPINFO), the signed 16-bit
 * fields sign-extended, the item's native handle: a window as the window of every message call (core.c w16ui_window32:
 * a destroyed window gives a handle no window has, USER fails it), a menu that names nothing fails the call. Wine 10.0 user.exe16 message.c has no WM_HELP conversion (its default case passes
 * lParam unchanged); Microsoft, WM_HELP and HELPINFO. */
int w16ui_helpinfo16(struct w16ui *c, const HELPINFO *hi, uint8_t g[W16UI_HELPINFO16]) {
    if (!hi || !g) return w16ui_fail(c,87,"win16-helpinfo-argument");
    uint16_t item = 0;
    if (hi->hItemHandle &&
        !w16ui_handle16(c,hi->iContextType == HELPINFO_MENUITEM ? W16UI_MENU : W16UI_WINDOW,(uintptr_t)hi->hItemHandle,&item))
        item = 0;
    put(g,4,W16UI_HELPINFO16);
    put(g+4,2,(uintptr_t)(unsigned)hi->iContextType);
    put(g+6,2,(uintptr_t)(unsigned)hi->iCtrlId);
    put(g+8,2,item);
    put(g+10,4,(uint32_t)hi->dwContextId);
    put(g+14,2,(uintptr_t)(unsigned)hi->MousePos.x);
    put(g+16,2,(uintptr_t)(unsigned)hi->MousePos.y);
    return 1;
}
int w16ui_helpinfo32(struct w16ui *c, const uint8_t g[W16UI_HELPINFO16], HELPINFO *hi) {
    if (!hi || !g) return w16ui_fail(c,87,"win16-helpinfo-argument");
    uint8_t *raw = (uint8_t *)hi;
    for (unsigned i = 0; i < sizeof(*hi); i++) raw[i] = 0;
    hi->cbSize = sizeof(*hi);
    hi->iContextType = (int16_t)get(g+4,2);
    hi->iCtrlId = (int16_t)get(g+6,2);
    uint16_t item = (uint16_t)get(g+8,2);
    if (item) {
        uintptr_t native = 0;
        if (hi->iContextType == HELPINFO_MENUITEM ? !w16ui_handle32(c,W16UI_MENU,item,&native) : !w16ui_window32(c,item,&native))
            return 0;
        hi->hItemHandle = (HANDLE)native;
    }
    hi->dwContextId = (DWORD)get(g+10,4);
    hi->MousePos.x = (int16_t)get(g+14,2);
    hi->MousePos.y = (int16_t)get(g+16,2);
    return 1;
}
