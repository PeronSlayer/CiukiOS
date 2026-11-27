/* Independent ABI-boundary oracles for successful font metrics and modal
 * common-dialog hooks; real drawing is tested in ui_production_test.c.
 * SPDX-License-Identifier: MIT */
#include "../../../sdk/win16/ui/internal.h"
#include "../../../sdk/win16/ui/gdi_types.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct w16ui ui;
static uint8_t memory[65536];
static uint8_t resource_image[256];
static unsigned live,enters,native_globals;
static unsigned printing,guest_blocks;
static unsigned bad_names,size_queries,freed_guests,deleted_dc;
static int find_alive;
static int read_guest(void *o,uint32_t p,void *out,uint32_t n) {
    (void)o;if(p>>16!=0x87 || n>65536u-(p&65535))return 0;
    memcpy(out,memory+(p&65535),n);return 1;
}
static int write_guest(void *o,uint32_t p,const void *in,uint32_t n) {
    (void)o;if(p>>16!=0x87 || n>65536u-(p&65535))return 0;
    memcpy(memory+(p&65535),in,n);return 1;
}
static void *allocate(void *o,uint32_t n){(void)o;void *p=malloc(n);if(p)live++;return p;}
static void release(void *o,void *p){(void)o;assert(live);live--;free(p);}
static int temporary(void *o,uint32_t n,uint32_t *p){(void)o;assert(n<=4096);*p=0x875000;return 1;}
static void free_temporary(void *o,uint32_t p){(void)o;assert(p==0x875000);}
static int invoke_words(void *o,uint32_t proc,uint16_t instance,const uint16_t *words,unsigned count,unsigned returns,uint32_t *out){
    (void)o;assert(proc==0x8700a0 && !instance && count==7 && returns==1);
    assert(words[0]==0x87 && words[1]==0x5000 && words[2]==0x87 && words[3]==0x5032 && words[4]==1 && words[5]==0x1122 && words[6]==0x3344);
    struct w16_logfont font;struct w16_textmetric metric;
    memcpy(&font,memory+0x5000,50);memcpy(&metric,memory+0x5032,31);
    assert(font.height==-12 && font.weight==400 && metric.height==17 && metric.overhang==-2);
    *out=1;return 1;
}
static int W32API native_enum(uint32_t dc,const char *name,int(W32API *fn)(const struct ui_logfont *,const struct ui_textmetric *,unsigned,intptr_t),intptr_t data){
    assert(dc==0x1234 && !name);
    struct ui_logfont font={.height=-12,.weight=400};struct ui_textmetric metric={.height=17,.overhang=-2};
    assert(fn(&font,&metric,1,data)==1);return 1;
}
/* Native OPENFILENAMEA, independently declared in the Microsoft field order. */
struct ofn {
    uint32_t size;void *owner,*instance;const char *filter;char *custom_filter;
    uint32_t max_custom,index;char *file;uint32_t max_file;char *file_title;uint32_t max_title;
    const char *directory,*title;uint32_t flags;uint16_t offset,extension;const char *default_extension;
    intptr_t data;uintptr_t hook;const char *template_name;void *reserved;uint32_t reserved_word,flags_ex;
};
static int enter16(void *o,uint32_t proc,uint16_t instance,const struct w16ui_message *m,uint32_t *out) {
    if(proc==0x870090) {
        assert(!instance && m->message==0xc123 && m->lparam==0x870d00);
        struct w16_findreplace g;memcpy(&g,memory+3328,sizeof(g));
        assert(g.flags&8);assert(!strcmp((char *)memory+3400,"native search"));
        g.flags|=4;memcpy(memory+3328,&g,sizeof(g));*out=1;return 1;
    }
    (void)o;assert(proc==0x870080 && instance==((memory[304]&0x40)?2:0) && m->message==0x110 && m->lparam==0x870100);
    assert(!strcmp((char *)memory+1024,"before.txt"));
    strcpy((char *)memory+1024,"from-hook.txt");
    memory[256+20]=3; /* nFilterIndex in the independent 72-byte layout. */
    enters++;*out=1;return 1;
}
static uintptr_t W32API native_hook(HWND h,UINT m,WPARAM wp,LPARAM lp) {
    struct w16ui_call call={h,m,wp,lp};intptr_t value;
    assert(w16ui_call16_as(&ui,0x870080,(memory[304]&0x40)?2:0,W16UI_PROC_DIALOG,&call,&value));return value;
}
static int callback(void *o,uint32_t p,uint16_t instance,uintptr_t *out){
    (void)o;assert(p==0x870080 && (instance==0 || instance==2));*out=(uintptr_t)native_hook;return 1;
}
static void revoke(void *o,uintptr_t p){(void)o;assert(p==(uintptr_t)native_hook);}
static int callback_typed(void *o,uint32_t p,uint16_t instance,unsigned kind,uintptr_t *out) {
    assert(kind==W16UI_PROC_DIALOG);return callback(o,p,instance,out);
}
static int enter16_typed(void *o,uint32_t p,uint16_t instance,unsigned kind,const struct w16ui_message *m,uint32_t *out) {
    assert(kind==(p==0x870090?W16UI_PROC_WINDOW:W16UI_PROC_DIALOG));return enter16(o,p,instance,m,out);
}
static int W32API native_open(void *argument) {
    struct ofn *n=argument;
    assert(n->size==sizeof(*n) && n->max_file==64 && !strcmp(n->filter,"Text"));
    if(n->flags&0x80) {
        const uint8_t *bytes=n->instance;assert(bytes && native_globals==1);
        assert(!bytes[0] && !bytes[8] && !bytes[18] && !bytes[22]);
    }
    assert(!strcmp(n->filter+5,"*.txt") && n->filter[11]==0);
    assert(!strcmp(n->file,"before.txt") && n->hook==(uintptr_t)native_hook);
    assert(native_hook(0,0x110,0,(LPARAM)n));
    assert(!strcmp(n->file,"from-hook.txt") && n->index==3);
    strcpy(n->file,"C:\\chosen.txt");n->offset=3;n->extension=10;n->index=2;
    return 1;
}
static HANDLE W32API native_alloc(unsigned flags,uint32_t size) {
    assert(flags==0x42 && size==(printing?32u:24u));native_globals++;return calloc(1,size);
}
static void *W32API native_lock(HANDLE h){assert(native_globals && h);return h;}
static int W32API native_unlock(HANDLE h){assert(native_globals && h);return 1;}
static HANDLE W32API native_free(HANDLE h){assert(native_globals && h);native_globals--;free(h);return 0;}
static uint32_t W32API native_size(HANDLE h){assert(h && native_globals);if(bad_names && ++size_queries==2)return 0;return printing?32:24;}
struct fr {uint32_t size;HWND owner;HINSTANCE instance;uint32_t flags;char *find,*replace;
    uint16_t find_capacity,replace_capacity;LPARAM data;uintptr_t hook;const char *name;};
static struct fr *retained_find;
static HWND W32API native_find(void *p){
    retained_find=p;assert(retained_find->size==sizeof(struct fr) && retained_find->owner==(HWND)0x222);
    assert(!strcmp(retained_find->find,"initial") && retained_find->find_capacity==32);
    find_alive=1;return (HWND)0x333;
}
static int W32API native_is_window(HWND h){assert(h==(HWND)0x333);return find_alive;}
static int W32API native_destroy(HWND h){assert(h==(HWND)0x333);find_alive=0;return 1;}
struct pd {uint32_t size;HWND owner;HANDLE mode,names;HDC dc;uint32_t flags;
    uint16_t from,to,min,max,copies;HINSTANCE instance;LPARAM data;uintptr_t print_hook,setup_hook;
    const char *print_name,*setup_name;HANDLE print_template,setup_template;};
static int W32API native_print(void *p){
    struct pd *n=p;assert(n->size==sizeof(*n) && n->flags==0x400 && !n->mode && !n->names);
    n->mode=native_alloc(0x42,32);n->names=native_alloc(0x42,32);n->dc=(HDC)0x444;
    memset(n->mode,0x5a,32);memset(n->names,0x6b,32);n->from=2;n->to=5;n->copies=3;return 1;
}
static int kernel(void *o,unsigned ordinal,const uint32_t *args,uint32_t *out){
    if(ordinal==17){assert(args[0]==0x10 || args[0]==0x11);freed_guests++;*out=0;return 1;}
    (void)o;assert(ordinal==15 && args[0]==0x42 && args[1]==32 && guest_blocks<2);
    *out=0x10+guest_blocks++;return 1;
}
static int global_lock(void *o,uint16_t h,uint32_t *p,uint32_t *n){
    (void)o;assert(h==0x10 || h==0x11);*p=0x872000+(h-0x10)*256;*n=32;return 1;
}
static int W32API native_delete_dc(uint32_t dc){assert(dc==0x444);deleted_dc++;return 1;}
static void global_unlock(void *o,uint16_t h){(void)o;assert(h==0x10 || h==0x11);}
static int identity(void *o,unsigned kind,uint16_t h,uintptr_t *native) {
    (void)o;if(kind!=W16UI_INSTANCE || h!=2)return 0;*native=0x1000;return 1;
}
static int resource(void *o,uint16_t instance,uint16_t type,uint32_t name,const uint8_t **bytes,uint32_t *size) {
    (void)o;static const uint8_t dialog[16]={0};
    assert(instance==2 && type==5 && name==7);*bytes=dialog;*size=sizeof(dialog);return 1;
}
static int W32API native_metrics(uint32_t dc,struct ui_textmetric *p) {
    assert(dc==0x1234);int32_t values[11]={17,13,4,2,0,8,12,400,-2,96,96};
    memcpy(p,values,sizeof(values));uint8_t *b=(uint8_t *)p;
    b[44]=32;b[45]=255;b[46]='?';b[47]=' ';b[48]=1;b[49]=0;b[50]=1;b[51]=0x21;b[52]=0;
    return 1;
}
static uint32_t W32API native_version_size(const char *path,uint32_t *ignored) {
    assert(!strcmp(path,"C:\\PE.DLL"));*ignored=0;return 192;
}
static int file_image(void *o,const char *path,const uint8_t **out,uint32_t *size){
    (void)o;assert(!strcmp(path,"C:\\RESOURCE.DLL"));*out=resource_image;*size=sizeof(resource_image);return 1;
}
static uintptr_t resolve(void *o,const char *module,const char *symbol) {
    (void)o;
    if(!strcmp(module,"comdlg32.dll") && !strcmp(symbol,"GetOpenFileNameA"))return (uintptr_t)native_open;
    if(!strcmp(module,"comdlg32.dll") && !strcmp(symbol,"FindTextA"))return (uintptr_t)native_find;
    if(!strcmp(module,"comdlg32.dll") && !strcmp(symbol,"PrintDlgA"))return (uintptr_t)native_print;
    if(!strcmp(module,"user32.dll") && !strcmp(symbol,"IsWindow"))return (uintptr_t)native_is_window;
    if(!strcmp(module,"user32.dll") && !strcmp(symbol,"DestroyWindow"))return (uintptr_t)native_destroy;
    if(!strcmp(module,"gdi32.dll") && !strcmp(symbol,"GetTextMetricsA"))return (uintptr_t)native_metrics;
    if(!strcmp(module,"gdi32.dll") && !strcmp(symbol,"EnumFontsA"))return (uintptr_t)native_enum;
    if(!strcmp(module,"gdi32.dll") && !strcmp(symbol,"DeleteDC"))return (uintptr_t)native_delete_dc;
    if(!strcmp(module,"version.dll") && !strcmp(symbol,"GetFileVersionInfoSizeA"))return (uintptr_t)native_version_size;
    if(!strcmp(module,"kernel32.dll")) {
        if(!strcmp(symbol,"GlobalAlloc"))return (uintptr_t)native_alloc;
        if(!strcmp(symbol,"GlobalLock"))return (uintptr_t)native_lock;
        if(!strcmp(symbol,"GlobalUnlock"))return (uintptr_t)native_unlock;
        if(!strcmp(symbol,"GlobalFree"))return (uintptr_t)native_free;
        if(!strcmp(symbol,"GlobalSize"))return (uintptr_t)native_size;
    }
    return 0;
}
static void put16(unsigned p,unsigned v){memory[p]=v;memory[p+1]=v>>8;}
static void put32(unsigned p,uint32_t v){put16(p,v);put16(p+2,v>>16);}
int main(void) {
    struct w16ui_ops ops={.read=read_guest,.write=write_guest,.allocate=allocate,.release=release,.resolve=resolve,
        .callback=callback,.revoke=revoke,.enter16=enter16,.temporary=temporary,.free_temporary=free_temporary,
        .callback_typed=callback_typed,.enter16_typed=enter16_typed,.identity32=identity,.resource=resource,
        .kernel=kernel,.global_lock=global_lock,.global_unlock=global_unlock,.invoke_words=invoke_words,.file_image=file_image};
    w16ui_init(&ui,&ops,0,1);
    assert(w16ui_read(&ui,0,0,0) && w16ui_write(&ui,0,0,0));
    uint16_t dc;assert(w16ui_handle16(&ui,W16UI_DC,0x1234,&dc));
    /* fx-inst-win16: a released device context or GDI object gives its guest index to the next one (an InstallShield 3 progress
     * bar takes a DC and four objects per update); windows keep the no-reuse rule (a stale window handle never aliases). */
    {uint16_t first,second,gdi1,gdi2,w1,w2;
     assert(w16ui_handle16(&ui,W16UI_DC,0x2001,&first) && w16ui_forget(&ui,W16UI_DC,first));
     assert(w16ui_handle16(&ui,W16UI_DC,0x2002,&second) && second==first && first!=dc);
     assert(w16ui_handle16(&ui,W16UI_GDI,0x2101,&gdi1) && w16ui_forget(&ui,W16UI_GDI,gdi1));
     assert(w16ui_handle16(&ui,W16UI_GDI,0x2102,&gdi2) && gdi2==gdi1);
     assert(w16ui_handle16(&ui,W16UI_WINDOW,0x2201,&w1) && w16ui_forget(&ui,W16UI_WINDOW,w1));
     assert(w16ui_handle16(&ui,W16UI_WINDOW,0x2202,&w2) && w2!=w1);
     assert(w16ui_forget(&ui,W16UI_DC,second) && w16ui_forget(&ui,W16UI_GDI,gdi2) && w16ui_forget(&ui,W16UI_WINDOW,w2));}
    /* fx-inst-win16: a message call (SendMessage, DefWindowProc, DispatchMessage) on a window the program has just destroyed
     * expands the handle as Wine 10.0 user.exe16 does (WIN_Handle32) and lets USER32 fail it: the call is made with a
     * native handle no window has, it does not fail the bridge. The InstallShield 3 self-extractor destroys its progress
     * window from WM_TIMER and then passes the same handle to DefWindowProc. */
    {uint16_t stale;struct w16ui_scope sc;const struct w16ui_message timer={0,0x113,1,0};struct w16ui_message m=timer;
     assert(w16ui_handle16(&ui,W16UI_WINDOW,0x2301,&stale) && w16ui_forget(&ui,W16UI_WINDOW,stale));
     m.hwnd=stale;
     assert(w16ui_begin(&ui,&sc,&m,0,0));
     assert((uintptr_t)sc.call.hwnd==(0x80000000u|stale) && sc.call.message==0x113 && sc.call.wparam==1);   /* never NULL, never a live id */
     w16ui_cancel(&ui,&sc);
     m.hwnd=0x7fff;                                        /* a handle that never named a window */
     assert(w16ui_begin(&ui,&sc,&m,0,0) && ((uintptr_t)sc.call.hwnd&0x80000000u));
     w16ui_cancel(&ui,&sc);}
    struct w16ui_scope scope;const struct w16ui_message empty={0};uintptr_t result;
    assert(w16ui_begin(&ui,&scope,&empty,0,0));
    struct w16ui_export e={.module="GDI",.ordinal=93};uint32_t a[]={dc,0x870800};
    assert(w16ui_gdi_export(&ui,&e,a,&scope,&result) && result);
    assert(memory[2048]==17 && memory[2050]==13 && memory[2062]==0x90 && memory[2063]==1);
    assert(memory[2064]==1 && memory[2066]==1 && memory[2067]==32 && memory[2068]==255);
    assert(memory[2073]==0xfe && memory[2074]==0xff && memory[2075]==96 && memory[2077]==96);
    w16ui_cancel(&ui,&scope);assert(!live);
    strcpy((char *)memory+3000,"C:\\PE.DLL");
    assert(w16ui_begin(&ui,&scope,&empty,0,0));
    e=(struct w16ui_export){.module="VER",.ordinal=6};a[0]=0x870bb8;a[1]=0x870c00;
    assert(w16ui_version_export(&ui,&e,a,&scope,&result) && result==192 && !memory[3072]);
    w16ui_cancel(&ui,&scope);assert(!live);
    put32(256,72);put32(256+8,0x870200);put32(256+20,1);put32(256+24,0x870400);put32(256+28,64);
    put32(256+48,0x20);put32(256+64,0x870080);
    memcpy(memory+512,"Text\0*.txt\0\0",12);strcpy((char *)memory+1024,"before.txt");
    assert(w16ui_begin(&ui,&scope,&empty,0,0));
    e=(struct w16ui_export){.module="COMMDLG",.ordinal=1};a[0]=0x870100;
    assert(w16ui_dialog_export(&ui,&e,a,&scope,&result) && result==1 && enters==1);
    assert(!strcmp((char *)memory+1024,"C:\\chosen.txt") && memory[276]==2 && memory[308]==3 && memory[310]==10);
    assert(!ui.dialog);w16ui_cancel(&ui,&scope);assert(!live && !ui.depth && !ui.copies);
    /* A named NE template becomes a leased native global template, and
     * the caller keeps its Win16 flag representation after a hook. */
    put16(262,2);put32(304,0x60);put32(324,7);put32(276,1);
    strcpy((char *)memory+1024,"before.txt");
    assert(w16ui_begin(&ui,&scope,&empty,0,0));
    assert(w16ui_dialog_export(&ui,&e,a,&scope,&result) && result && native_globals==1);
    assert(memory[304]==0x60 && !ui.resource_scope);
    w16ui_cancel(&ui,&scope);assert(!native_globals && !live && !ui.depth);
    /* Invalid records and unterminated filters fail before any native UI. */
    assert(w16ui_begin(&ui,&scope,&empty,0,0));put32(256,71);
    assert(!w16ui_dialog_export(&ui,&e,a,&scope,&result) && ui.error==87);
    w16ui_cancel(&ui,&scope);assert(!live);
    /* A modeless FINDREPLACE retains its own native buffers across API return,
     * and notifications contain the caller's original far structure. */
    uint16_t owner;assert(w16ui_handle16(&ui,W16UI_WINDOW,0x222,&owner));
    struct w16_findreplace fr={.size=36,.owner=owner,.find=0x870d48,.find_capacity=32};
    memcpy(memory+3328,&fr,sizeof(fr));strcpy((char *)memory+3400,"initial");
    assert(w16ui_begin(&ui,&scope,&empty,0,0));
    e=(struct w16ui_export){.module="COMMDLG",.ordinal=11};a[0]=0x870d00;
    assert(w16ui_dialog_export(&ui,&e,a,&scope,&result) && result);
    w16ui_cancel(&ui,&scope);assert(live && !ui.depth && ui.copies);
    strcpy(retained_find->find,"native search");retained_find->flags=8;
    struct w16ui_call notification={(HWND)0x222,0xc123,0,(LPARAM)retained_find};intptr_t ignored;
    assert(w16ui_call16(&ui,0x870090,0,&notification,&ignored) && (retained_find->flags&4));
    assert(w16ui_modeless_collect(&ui) && ui.retained_dialogs);
    assert(w16ui_modeless_stop(&ui) && !ui.retained_dialogs && !live && !ui.copies && !ui.depth);
    /* PRINTDLG output blocks are allocated in the actual guest-global
     * service, with WORD handles and DC conversion, never native truncation. */
    printing=1;struct w16_printdlg pd={.size=52,.flags=0x400,.copies=1};memcpy(memory+3584,&pd,sizeof(pd));
    assert(w16ui_begin(&ui,&scope,&empty,0,0));
    e=(struct w16ui_export){.module="COMMDLG",.ordinal=20};a[0]=0x870e00;
    assert(w16ui_dialog_export(&ui,&e,a,&scope,&result) && result && !native_globals);
    memcpy(&pd,memory+3584,sizeof(pd));assert(pd.devmode==0x10 && pd.devnames==0x11 && pd.from_page==2 && pd.to_page==5 && pd.copies==3);
    for(unsigned i=0;i<32;i++)assert(memory[8192+i]==0x5a && memory[8448+i]==0x6b);
    uintptr_t native_dc;assert(w16ui_handle32(&ui,W16UI_DC,pd.dc,&native_dc) && native_dc==0x444);
    w16ui_cancel(&ui,&scope);printing=0;assert(!live && !ui.copies);
    printing=1;bad_names=1;guest_blocks=0;size_queries=0;
    pd=(struct w16_printdlg){.size=52,.flags=0x400,.copies=1};memcpy(memory+3584,&pd,sizeof(pd));
    assert(w16ui_begin(&ui,&scope,&empty,0,0));a[0]=0x870e00;
    assert(!w16ui_dialog_export(&ui,&e,a,&scope,&result) && freed_guests==1 && deleted_dc==1 && !native_globals);
    memcpy(&pd,memory+3584,sizeof(pd));assert(!pd.devmode && !pd.devnames);
    w16ui_cancel(&ui,&scope);printing=bad_names=0;
    assert(w16ui_begin(&ui,&scope,&empty,0,0));
    e=(struct w16ui_export){.module="GDI",.ordinal=70};uint32_t enumeration[]={dc,0,0x8700a0,0x11223344};
    assert(w16ui_gdi_export(&ui,&e,enumeration,&scope,&result) && result==1);
    w16ui_cancel(&ui,&scope);assert(!live && !ui.copies && !ui.depth);
    uint8_t pe[92]={0},ansi[92]={0};uint32_t converted,offset;uint16_t length;
    pe[0]=92;pe[2]=52;const char *key="VS_VERSION_INFO";
    for(unsigned i=0;key[i];i++)pe[6+i*2]=(uint8_t)key[i];pe[40]=0xbd;pe[41]=4;pe[42]=0xef;pe[43]=0xfe;
    assert(w16ui_version_ansi(pe,92,ansi,92,&converted) && converted==72);
    assert(w16ui_version_query(ansi,converted,"\\",&offset,&length) && offset==20 && length==52 && ansi[offset]==0xbd);
    pe[2]=255;assert(!w16ui_version_ansi(pe,92,ansi,92,&converted));
    const uint8_t string_version[]={16,0,2,0,1,0,'A',0,0,0,0,0,0xac,0x20,0,0};
    assert(w16ui_version_ansi(string_version,16,ansi,92,&converted));
    assert(w16ui_version_query(ansi,converted,"\\",&offset,&length) && length==2 && ansi[offset]==0x80 && !ansi[offset+1]);
    /* NE numeric/named resource identifiers and literal file offsets. */
    resource_image[0]='M';resource_image[1]='Z';resource_image[60]=64;
    resource_image[64]='N';resource_image[65]='E';resource_image[100]=64;resource_image[102]=128;
    resource_image[130]=16;resource_image[131]=0x80;resource_image[132]=1;
    resource_image[138]=200;resource_image[140]=4;resource_image[144]=1;resource_image[145]=0x80;
    memcpy(resource_image+200,"DATA",4);strcpy((char *)memory+3000,"C:\\RESOURCE.DLL");
    uint32_t resource_args[]={0x870bb8,16,1,0x871200,4,0x871300};
    assert(w16ui_begin(&ui,&scope,&empty,0,0));e=(struct w16ui_export){.module="VER",.ordinal=2};
    assert(w16ui_version_export(&ui,&e,resource_args,&scope,&result) && result==4 && memory[4608]==200);
    w16ui_cancel(&ui,&scope);
    resource_image[130]=32;resource_image[131]=0;resource_image[144]=40;resource_image[145]=0;
    resource_image[160]=4;memcpy(resource_image+161,"WAVE",4);resource_image[168]=4;memcpy(resource_image+169,"TEST",4);
    strcpy((char *)memory+4096,"wave");strcpy((char *)memory+4128,"test");
    resource_args[1]=0x871000;resource_args[2]=0x871020;resource_args[3]=0;
    assert(w16ui_begin(&ui,&scope,&empty,0,0));e.ordinal=3;
    assert(w16ui_version_export(&ui,&e,resource_args,&scope,&result) && result==4 && !memcmp(memory+4864,"DATA",4));
    w16ui_cancel(&ui,&scope);
    w16ui_shutdown(&ui);
    puts("PASS Win16 extended API: literal metrics, modal hook structure identity, filter bounds, output copies");return 0;
}
