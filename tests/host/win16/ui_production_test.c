/* Replay the adapter against real USER32 controls and queues.
 * SPDX-License-Identifier: MIT */
#include "../../../sdk/win16/ui/internal.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct w16ui context;
static unsigned allocations;
static unsigned polls;
static int poll_events(void *opaque){(void)opaque;polls++;return 1;}
static int deny_post(void *opaque,uintptr_t hwnd){(void)opaque;assert(hwnd);return 0;}
static uint8_t memory[65536];
static int read_guest(void *opaque,uint32_t p,void *out,uint32_t n) {
    (void)opaque;
    if ((p>>16)!=0x87 || n>65536u-(p&65535u)) return 0;
    memcpy(out,memory+(p&65535u),n);return 1;
}
static int write_guest(void *opaque,uint32_t p,const void *in,uint32_t n) {
    (void)opaque;
    if ((p>>16)!=0x87 || n>65536u-(p&65535u)) return 0;
    memcpy(memory+(p&65535u),in,n);return 1;
}
static void *allocate(void *opaque,uint32_t n) { (void)opaque;void *p=malloc(n);if(p)allocations++;return p; }
static void release(void *opaque,void *p) { (void)opaque;assert(allocations);allocations--;free(p); }
static uint32_t invoke_module(const char *module,unsigned ordinal,const char *name,const uint32_t *arguments,unsigned count) {
    const struct w16ui_export *e=w16ui_find_export(module,ordinal,name);
    assert(e);
    unsigned offset=e->stack_bytes;
    for (unsigned i=0;i<count;i++) {
        unsigned n=strchr("lzarqPMoOvp",e->arguments[i])?4:2;
        assert(offset>=n);offset-=n;
        memcpy(memory+50000+offset,&arguments[i],n);
    }
    assert(!offset);
    uint32_t result;
    if(!w16ui_export_call(&context,e,0x870000u+50000,&result)) {
        fprintf(stderr,"Win16 export %s failed: %u %s\n",e->name,context.error,context.reason);
        assert(0);
    }
    return result;
}
static uint32_t invoke(unsigned ordinal,const uint32_t *arguments,unsigned count) {
    return invoke_module("USER",ordinal,0,arguments,count);
}
extern void *host_gdi_proc(const char *);
/* fx-pointprint c32/c33: MessageBoxIndirect reaches USER32's MessageBoxIndirectA; recorded here instead of a modal box,
 * or (box_real) the production box itself. */
typedef struct {
    UINT cbSize; HWND hwndOwner; HINSTANCE hInstance; const char *lpszText, *lpszCaption; DWORD dwStyle; const char *lpszIcon;
    uintptr_t dwContextHelpId; void (W32API *lpfnMsgBoxCallback)(void *); DWORD dwLanguageId;
} box_params;   /* sdk/win32/user32/unicode.h MSGBOXPARAMSA */
extern int W32API MessageBoxIndirectA(const box_params *);
extern HICON W32API CreateIconFromResourceEx(const uint8_t *,DWORD,BOOL,DWORD,int,int,UINT);
extern DWORD W32API GetCurrentThreadId(void);
static uintptr_t box_owner; static char box_text[64], box_caption[64]; static unsigned box_style, boxes, box_language;
static uintptr_t box_help_id, box_icon_name; static int box_real;
static int W32API record_box(const box_params *p) {
    assert(p->cbSize==sizeof(*p) && !p->hInstance && !p->lpfnMsgBoxCallback);
    box_owner=(uintptr_t)p->hwndOwner;snprintf(box_text,sizeof box_text,"%s",p->lpszText?p->lpszText:"(null)");
    snprintf(box_caption,sizeof box_caption,"%s",p->lpszCaption?p->lpszCaption:"(null)");box_style=p->dwStyle;boxes++;
    box_help_id=p->dwContextHelpId;box_language=p->dwLanguageId;box_icon_name=(uintptr_t)p->lpszIcon;
    return box_real?MessageBoxIndirectA(p):6;
}
/* c33: the Win16 module 0x2e7 of the fixture: a string table (block 2: ids 17 "Paper out", 18 "HP LaserJet 4") and an
 * icon group 7 over icon image 1 (32x32, 1 bpp), as an NE module's resources are found (Windows 3.1 formats). */
static uint8_t ne_strings[64], ne_group[6+14], ne_image[40+8+128+128];
static int fake_resource(void *opaque,uint16_t module,uint16_t type,uint32_t name,const uint8_t **bytes,uint32_t *size) {
    (void)opaque;
    if(module!=0x2e7)return 0;
    if(type==6 && name==2){*bytes=ne_strings;*size=sizeof ne_strings;return 1;}
    if(type==14 && name==7){*bytes=ne_group;*size=sizeof ne_group;return 1;}
    if(type==3 && name==1){*bytes=ne_image;*size=sizeof ne_image;return 1;}
    return 0;
}
static void ne_resources(void) {
    unsigned at=0;const char *strings[16]={0,"Paper out","HP LaserJet 4"};
    for(unsigned i=0;i<16;i++){unsigned n=strings[i]?(unsigned)strlen(strings[i]):0;ne_strings[at++]=(uint8_t)n;memcpy(ne_strings+at,strings[i]?strings[i]:"",n);at+=n;}
    static const uint8_t group[6+14]={0,0,1,0,1,0,32,32,2,0,1,0,1,0,0x30,0x01,0,0,1,0};
    memcpy(ne_group,group,sizeof group);
    ne_image[0]=40;ne_image[4]=32;ne_image[8]=64;ne_image[12]=1;ne_image[14]=1;ne_image[44]=ne_image[45]=ne_image[46]=0xff;
    for(unsigned y=0;y<32;y++)for(unsigned b=0;b<4;b++)ne_image[48+y*4+b]=((y/8+b)&1)?0xff:0;
}
/* c33: the production box under the adapter's hook: when WM_INITDIALOG focuses the default button, the icon in the box's
 * icon place (the adapter's hook, installed later, runs first); then IDOK ends it. */
static HWND real_box; static uintptr_t real_icon; static char real_text[64];
static intptr_t W32API real_cbt(int code,WPARAM wp,LPARAM lp) {
    (void)lp;
    if(code==9 && wp && !real_box) {
        HWND box=GetParent((HWND)wp);char klass[16]="";
        if(box)GetClassNameA(box,klass,sizeof klass);
        if(!strcmp(klass,"#32770") && GetDlgItem(box,0xffff)) {
            real_box=box;HWND icon=GetDlgItem(box,0x14);
            real_icon=icon?(uintptr_t)SendMessageA(icon,0x171 /* STM_GETICON */,0,0):0;
            GetWindowTextA(GetDlgItem(box,0xffff),real_text,sizeof real_text);
            PostMessageA(box,WM_COMMAND,IDOK,0);
        }
    }
    return 0;
}
static uintptr_t resolve(void *opaque,const char *dll,const char *name) {
    (void)opaque;
    if(!strcmp(name,"GetDlgItemInt"))return (uintptr_t)GetDlgItemInt;              /* c32 */
    if(!strcmp(name,"SetForegroundWindow"))return (uintptr_t)SetForegroundWindow;
    if(!strcmp(name,"MessageBoxIndirectA"))return (uintptr_t)record_box;                    /* c33 */
    if(!strcmp(name,"CreateIconFromResourceEx"))return (uintptr_t)CreateIconFromResourceEx;
    if(!strcmp(name,"DestroyIcon"))return (uintptr_t)DestroyIcon;
    if(!strcmp(name,"GetCurrentThreadId"))return (uintptr_t)GetCurrentThreadId;
    if(!strcmp(name,"GetParent"))return (uintptr_t)GetParent;
    if(!strcmp(name,"GetDlgItem"))return (uintptr_t)GetDlgItem;
    if(!strcmp(name,"SendMessageA"))return (uintptr_t)SendMessageA;
    if(!strcmp(name,"CallNextHookEx"))return (uintptr_t)CallNextHookEx;
    if(!strcmp(name,"SetWindowsHookExA"))return (uintptr_t)SetWindowsHookExA;
    if(!strcmp(name,"UnhookWindowsHookEx"))return (uintptr_t)UnhookWindowsHookEx;
    if(!strcmp(dll,"gdi32.dll"))return (uintptr_t)host_gdi_proc(name);
    if(!strcmp(name,"GetWindowRect"))return (uintptr_t)GetWindowRect;
    if(!strcmp(name,"CreateWindowExA"))return (uintptr_t)CreateWindowExA;
    if(!strcmp(name,"GetWindowTextA"))return (uintptr_t)GetWindowTextA;
    if(!strcmp(name,"GetClassNameA"))return (uintptr_t)GetClassNameA;
    if(!strcmp(name,"DestroyWindow"))return (uintptr_t)DestroyWindow;
    if(!strcmp(name,"GetSysColor"))return (uintptr_t)GetSysColor;            /* fx-syscolor */
    if(!strcmp(name,"SetSysColors"))return (uintptr_t)SetSysColors;
    if(!strcmp(name,"GetSysColorBrush"))return (uintptr_t)GetSysColorBrush;
    return 0;
}
void test_w16ui(void) {
    assert(!allocations);
    const struct w16ui_ops ops={.read=read_guest,.write=write_guest,.allocate=allocate,.release=release,.resolve=resolve,
                                .resource=fake_resource};   /* c33 */
    w16ui_init(&context,&ops,0,123);
    assert(w16ui_bind_controls(&context));
    for(unsigned i=0;i<W16UI_CONTROLS;i++)
        for(unsigned j=0;j<i;j++)assert(context.controls[i]!=context.controls[j]);
    /* A normal Win32 parent, followed by a Win16-facing child creation. */
    HWND parent=CreateWindowExA(0,"USER fixture","Win16 parent",0x10c00000u,20,20,220,140,0,0,0,0);
    assert(parent);
    DWORD thread=GetWindowThreadProcessId(parent,0);assert(thread);
    uint16_t hp;
    assert(w16ui_handle16(&context,W16UI_WINDOW,(uintptr_t)parent,&hp));
    strcpy((char *)memory+100,"EDIT");strcpy((char *)memory+120,"a Win16 string");
    uint32_t args[]={0x870064,0x870078,0x50000000u,10,10,120,30,hp,77,0,0};
    uint16_t edit=(uint16_t)invoke(41,args,11);
    assert(edit);
    uintptr_t he;
    assert(w16ui_handle32(&context,W16UI_WINDOW,edit,&he));
    assert(GetParent((HWND)he)==parent && GetDlgCtrlID((HWND)he)==77);
    context.ops.post_allowed=deny_post;
    struct w16ui_message full_queue={edit,0,0,0};uint32_t posted=1;
    assert(w16ui_send(&context,&full_queue,0,1,&posted) && !posted && context.error==1816);
    context.ops.post_allowed=0;
    struct w16ui_message m={edit,0x401,0,0x00050002};
    uint32_t result;
    assert(w16ui_send(&context,&m,0,0,&result));
    uint32_t selection=(uint32_t)SendMessageA((HWND)he,0xb0,0,0);
    if(selection!=0x00050002)fprintf(stderr,"selection=%08x proc=%08x control=%lx\n",selection,
        (uint32_t)GetWindowLongA((HWND)he,-4),(unsigned long)context.controls[W16UI_EDIT]);
    assert(selection==0x00050002);
    /* Calling a saved EDIT procedure must still renumber after subclassing. */
    m.message=0x402;m.lparam=0x870100;
    assert(w16ui_send(&context,&m,(WNDPROC)context.controls[W16UI_EDIT],0,&result));
    struct w16_rect rect;
    memcpy(&rect,memory+256,sizeof(rect));
    assert(rect.right>rect.left && rect.bottom>rect.top);
    strcpy((char *)memory+300,"changed through the bridge");
    m.message=0xc;m.lparam=0x87012c;
    assert(w16ui_send(&context,&m,0,0,&result));
    m.message=0xd;m.wparam=64;m.lparam=0x870190;
    assert(w16ui_send(&context,&m,0,0,&result));
    assert(!strcmp((char *)memory+400,"changed through the bridge"));
    assert(!w16ui_send(&context,&m,0,1,&result) && context.error==1159);
    m.message=0x401;m.wparam=0;m.lparam=0xffff0000;
    assert(w16ui_send(&context,&m,(WNDPROC)context.controls[W16UI_EDIT],0,&result));
    uint32_t query[]={edit,0x870200};
    assert(invoke(32,query,2)); /* GetWindowRect's native signed fields. */
    memcpy(&rect,memory+512,sizeof(rect));
    RECT native;assert(GetWindowRect((HWND)he,&native));
    assert(rect.left==native.left && rect.top==native.top && rect.right==native.right && rect.bottom==native.bottom);
    /* fx-pointprint c32: USER.95 GetDlgItemInt (BOOL16 out, 16-bit ranges), USER.609 SetForegroundWindow, USER.827
     * MessageBoxIndirect (MSGBOXPARAMS16: strings, owner, dwStyle; c33: string-table ids, MB_USERICON, help id, language). */
    {
        uint32_t item[]={hp,77,0x870a00,0};
        assert(SetWindowTextA((HWND)he,"1234"));memory[0xa00]=memory[0xa01]=0xee;
        assert(invoke(95,item,4)==1234 && memory[0xa00]==1 && memory[0xa01]==0);
        assert(SetWindowTextA((HWND)he,"-5"));item[3]=1;
        assert(invoke(95,item,4)==0xfffbu && memory[0xa00]==1);
        assert(SetWindowTextA((HWND)he,"70000"));item[3]=0;
        assert(invoke(95,item,4)==0 && memory[0xa00]==0);
        item[3]=1;assert(invoke(95,item,4)==0 && memory[0xa00]==0);
        assert(SetWindowTextA((HWND)he,"not a number"));item[2]=0;
        assert(invoke(95,item,4)==0);                                       /* lpTranslated NULL */
        uint32_t foreground[]={hp};assert(invoke(609,foreground,1)==(uint32_t)SetForegroundWindow(parent));
        uint8_t params[36]={36};params[4]=(uint8_t)hp;params[5]=(uint8_t)(hp>>8);
        strcpy((char *)memory+0xb00,"Printer is offline");strcpy((char *)memory+0xb40,"HP LaserJet 4");
        uint32_t text=0x870b00,caption=0x870b40,style=0x34;   /* c33: 0x34|0x80 is no MB_USERICON (MB_ICONMASK B0h): style 0x34 */
        memcpy(params+8,&text,4);memcpy(params+12,&caption,4);memcpy(params+16,&style,4);
        memcpy(memory+0xc00,params,36);
        uint32_t box[]={0x870c00};
        /* c33: strings; MB_USERICON 80h with a module that has no icon: no icon (style without 80h); the help id and the
         * language reach USER32 */
        uint32_t help_id=0x4321,language=0x0410;memcpy(memory+0xc18,&help_id,4);memcpy(memory+0xc20,&language,4);
        assert(invoke(827,box,1)==6 && boxes==1 && box_owner==(uintptr_t)parent && box_style==0x34);
        assert(!strcmp(box_text,"Printer is offline") && !strcmp(box_caption,"HP LaserJet 4"));
        assert(box_help_id==0x4321 && box_language==0x0410 && !box_icon_name);
        /* c33: ids of the module's string table (hInstance 2E7h): the text and the caption; an id the table lacks: the
         * empty text and the default caption (NULL) */
        ne_resources();
        uint32_t instance=0x2e7;memcpy(memory+0xc06,&instance,2);
        text=17;caption=18;memcpy(memory+0xc08,&text,4);memcpy(memory+0xc0c,&caption,4);
        assert(invoke(827,box,1)==6 && boxes==2 && !strcmp(box_text,"Paper out") && !strcmp(box_caption,"HP LaserJet 4"));
        text=19;caption=20;memcpy(memory+0xc08,&text,4);memcpy(memory+0xc0c,&caption,4);
        assert(invoke(827,box,1)==6 && boxes==3 && !strcmp(box_text,"") && !strcmp(box_caption,"(null)"));
        /* c33: MB_USERICON with the module's icon 7: USER32's box gets the place (IDI_APPLICATION) and the adapter's hook
         * puts the module's icon in it; the production box runs, the icon is the module's, IDOK */
        text=17;memcpy(memory+0xc08,&text,4);
        uint32_t icon_id=7;style=0x80;memcpy(memory+0xc14,&icon_id,4);memcpy(memory+0xc10,&style,4);
        box_real=1;real_box=0;real_icon=0;
        HANDLE hook=SetWindowsHookExA(5,real_cbt,0,GetCurrentThreadId());assert(hook);
        assert(invoke(827,box,1)==IDOK && boxes==4 && box_style==0x80 && box_icon_name==32512);
        assert(UnhookWindowsHookEx(hook));
        assert(real_box && !IsWindow(real_box) && !strcmp(real_text,"Paper out"));
        assert(real_icon && real_icon!=(uintptr_t)LoadIconA(0,(const char *)(uintptr_t)32512));
        box_real=0;
        /* an icon the module lacks: no icon */
        icon_id=8;memcpy(memory+0xc14,&icon_id,4);
        assert(invoke(827,box,1)==6 && boxes==5 && box_style==0 && !box_icon_name);
        memory[0xc00]=20;
        assert(invoke(827,box,1)==0 && boxes==5);                           /* cbSize too small */
        puts("PASS c32 USER.95 GetDlgItemInt, USER.609 SetForegroundWindow, USER.827 MessageBoxIndirect");
        puts("PASS c33 USER.827 MessageBoxIndirect: string-table text and caption of the Win16 module, its MB_USERICON icon in USER32's box, help id and language");
    }
    uint32_t close[]={edit};assert(invoke(53,close,1));
    assert(!w16ui_handle32(&context,W16UI_WINDOW,edit,&he));
    assert(DestroyWindow(parent));
    WNDCLASSA superclass;
    assert(GetClassInfoA(0,"EDIT",&superclass));
    superclass.lpszClassName="Win16 UI superclass";
    assert(RegisterClassA(&superclass));
    HWND super=CreateWindowExA(0,superclass.lpszClassName,"superclass text",0,1,1,100,30,0,0,0,0);
    assert(super);
    uint16_t hs;assert(w16ui_handle16(&context,W16UI_WINDOW,(uintptr_t)super,&hs));
    m=(struct w16ui_message){hs,0x401,0,0x00070003};
    assert(w16ui_send(&context,&m,superclass.lpfnWndProc,0,&result));
    assert((uint32_t)SendMessageA(super,0xb0,0,0)==0x00070003);
    assert(DestroyWindow(super) && UnregisterClassA(superclass.lpszClassName,0));
    uint32_t dc_arg[]={0};
    uint32_t dc=invoke_module("GDI",0,"CreateCompatibleDC",dc_arg,1);assert(dc);
    uint32_t color_arg[]={0xffffff};
    uint32_t brush=invoke_module("GDI",0,"CreateSolidBrush",color_arg,1);assert(brush>=32);
    uint32_t select_args[]={dc,brush};
    uint32_t old=invoke_module("GDI",0,"SelectObject",select_args,2);assert(old);
    uint32_t draw_args[]={dc,0,0,1,1};
    assert(invoke_module("GDI",0,"Rectangle",draw_args,5));
    select_args[1]=old;assert(invoke_module("GDI",0,"SelectObject",select_args,2)==brush);
    uint32_t delete_brush[]={brush};assert(invoke_module("GDI",0,"DeleteObject",delete_brush,1));
    /* LOGFONT16 and GetObject16 differ from their native counterparts in
     * every LONG coordinate and the face-name offset. Literal guest bytes. */
    memset(memory+1024,0,50);memory[1024]=0xef;memory[1025]=0xff; /* -17 */
    memory[1032]=0x90;memory[1033]=1;memcpy(memory+1042,"System",7);
    uint32_t font_args[]={0x870400};
    uint16_t font=(uint16_t)invoke_module("GDI",57,0,font_args,1);assert(font);
    uint32_t object_args[]={font,50,0x870500};
    assert(invoke_module("GDI",82,0,object_args,3)==50);
    assert(memory[1280]==0xef && memory[1281]==0xff && memory[1288]==0x90 && memory[1289]==1);
    assert(!strcmp((char *)memory+1298,"System"));
    select_args[1]=font;uint32_t old_font=invoke_module("GDI",0,"SelectObject",select_args,2);assert(old_font);
    uint32_t metrics_args[]={dc,0x870600};
    /* This fixture has no font-store files. Preserve the real GDI failure
     * without copying an uninitialized TEXTMETRIC to the guest. The byte
     * conversion on success has its independent API-boundary oracle. */
    memory[1536]=0x5a;
    assert(!invoke_module("GDI",93,0,metrics_args,2) && memory[1536]==0x5a);
    memcpy(memory+1800,"A\0B",3);
    uint32_t extent_args[]={dc,0x870708,3,0x870780};
    assert(!invoke_module("GDI",471,0,extent_args,4));
    select_args[1]=old_font;assert(invoke_module("GDI",0,"SelectObject",select_args,2)==font);
    uint32_t delete_font[]={font};assert(invoke_module("GDI",0,"DeleteObject",delete_font,1));
    memset(memory+2048,0xaa,8);
    uint32_t bitmap_args[]={16,4,1,1,0x870800};
    uint16_t bitmap=(uint16_t)invoke_module("GDI",48,0,bitmap_args,5);assert(bitmap);
    object_args[0]=bitmap;object_args[1]=14;
    assert(invoke_module("GDI",82,0,object_args,3)==14);
    assert(memory[1282]==16 && memory[1284]==4 && memory[1288]==1 && memory[1289]==1);
    uint32_t bits_args[]={bitmap,8,0x870900};
    assert(invoke_module("GDI",74,0,bits_args,3)==8);
    for(unsigned i=0;i<8;i++)assert(memory[2304+i]==0xaa);
    uint32_t delete_bitmap[]={bitmap};assert(invoke_module("GDI",0,"DeleteObject",delete_bitmap,1));
    const uint8_t logical_palette[]={0,3,2,0,255,0,0,0,0,0,255,0};
    memcpy(memory+3000,logical_palette,sizeof(logical_palette));
    uint32_t palette_args[]={0x870bb8};uint16_t palette=(uint16_t)invoke_module("GDI",360,0,palette_args,1);assert(palette);
    uint32_t palette_read[]={palette,0,2,0x870c80};assert(invoke_module("GDI",363,0,palette_read,4)==2);
    assert(!memcmp(memory+3200,logical_palette+4,8));
    delete_bitmap[0]=palette;assert(invoke_module("GDI",0,"DeleteObject",delete_bitmap,1));
    uint32_t delete_dc[]={dc};assert(invoke_module("GDI",0,"DeleteDC",delete_dc,1));
    /* fx-syscolor round 2: SetSysColors (USER.181) and GetSysColorBrush (USER.281) of Windows 3.1/95/98's
     * 16-bit USER (Wine 10.0 user.exe16.spec) reach the same USER32 state Win32 programs read: an INT16
     * index list and COLORREF values from guest memory, then GetSysColor (USER.180) and the system brush,
     * one guest handle for the one native handle, which follows the change. */
    uint32_t face_arg[]={15},window_arg[]={5};
    uint32_t face=invoke(180,face_arg,1),window=invoke(180,window_arg,1);
    assert(face==GetSysColor(15) && window==GetSysColor(5));
    uint32_t brush_arg[]={15};
    uint16_t face_brush=(uint16_t)invoke(281,brush_arg,1);assert(face_brush>=32);
    assert(invoke(281,brush_arg,1)==face_brush);
    uintptr_t native_brush=0;assert(w16ui_handle32(&context,W16UI_GDI,face_brush,&native_brush));
    assert(native_brush==(uintptr_t)GetSysColorBrush(15));
    const int16_t list16[]={15,5};const uint32_t values[]={0x00123456,0x00654321};
    memcpy(memory+3600,list16,sizeof(list16));memcpy(memory+3700,values,sizeof(values));
    uint32_t set_args[]={2,0x870e10,0x870e74};
    invoke(181,set_args,3);
    assert(invoke(180,face_arg,1)==0x123456 && invoke(180,window_arg,1)==0x654321 && GetSysColor(15)==0x123456);
    assert(invoke(281,brush_arg,1)==face_brush);   /* the kept brush followed, same handle */
    struct { uint32_t style, colour; uintptr_t hatch; } logbrush={9,0,0};
    int(W32API *get_object)(void *,int,void *)=host_gdi_proc("GetObjectA");
    assert(get_object && get_object((void *)native_brush,(int)sizeof(logbrush),&logbrush) && !logbrush.style && logbrush.colour==0x123456);
    memcpy(memory+3700,&face,4);memcpy(memory+3704,&window,4);invoke(181,set_args,3);
    assert(GetSysColor(15)==face && GetSysColor(5)==window);
    uint32_t zero[]={0,0,0};invoke(181,zero,3);   /* count 0: nothing read, nothing changed */
    assert(GetSysColor(15)==face);
    /* Internal callback wakes never reach the guest, including PM_REMOVE.
     * An application message with the same number and another payload does. */
    context.ops.poll=poll_events;
    assert(PostThreadMessageA(thread,W16UI_WAKE_MESSAGE,W16UI_WAKE_PARAM,0));
    assert(PostThreadMessageA(thread,W16UI_WAKE_MESSAGE,55,0));int got=0;
    assert(w16ui_get_message(&context,0x870e00,0,W16UI_WAKE_MESSAGE,W16UI_WAKE_MESSAGE,1,1,0,&got) && got && polls==1);
    struct w16_msg message;memcpy(&message,memory+0xe00,sizeof(message));assert(message.message==W16UI_WAKE_MESSAGE && message.wparam==55);
    w16ui_shutdown(&context);
    assert(!allocations && !context.depth && !context.copies);
    extern void test_w16ui_retained(void) __attribute__((weak));
    if(test_w16ui_retained)test_w16ui_retained();
    puts("PASS Win16 bridge on production USER: child creation, saved control procedure, edit selection/RECT/text, pointer posting, Pascal export calls, teardown, SetSysColors/GetSysColorBrush");
}
