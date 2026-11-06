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
        unsigned n=strchr("lzarqPMovp",e->arguments[i])?4:2;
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
static uintptr_t resolve(void *opaque,const char *dll,const char *name) {
    (void)opaque;
    if(!strcmp(dll,"gdi32.dll"))return (uintptr_t)host_gdi_proc(name);
    if(!strcmp(name,"GetWindowRect"))return (uintptr_t)GetWindowRect;
    if(!strcmp(name,"CreateWindowExA"))return (uintptr_t)CreateWindowExA;
    if(!strcmp(name,"GetWindowTextA"))return (uintptr_t)GetWindowTextA;
    if(!strcmp(name,"GetClassNameA"))return (uintptr_t)GetClassNameA;
    if(!strcmp(name,"DestroyWindow"))return (uintptr_t)DestroyWindow;
    return 0;
}
void test_w16ui(void) {
    assert(!allocations);
    const struct w16ui_ops ops={.read=read_guest,.write=write_guest,.allocate=allocate,.release=release,.resolve=resolve};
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
    puts("PASS Win16 bridge on production USER: child creation, saved control procedure, edit selection/RECT/text, pointer posting, Pascal export calls, teardown");
}
