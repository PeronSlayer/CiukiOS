/* fx-win16beta: oracles for the builtin OLECLI/OLESVR (sdk/win16/ui/ole1.c). A guest of one selector (87h) with a
 * model KERNEL global heap, a 16-bit OLESTREAM whose Get/Put methods the recording invoke_words serves, a native
 * clipboard, GDI and registry. The stream bytes expected below are written out field by field from [MS-OLEDS]
 * v20240423 2.2.1-2.2.6 (ObjectHeader OLEVersion 0501h, FormatID, LengthPrefixedAnsiString counting its NUL,
 * EmbeddedObject, LinkedObject, the METAFILEPICT presentation with its 8 reserved bytes and negated height), not
 * from the implementation. SPDX-License-Identifier: MIT */
#include "../../../sdk/win16/ui/internal.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SEL 0x87u
#define FAR(o) ((SEL<<16)|(uint32_t)(o))
static struct w16ui ui;static uint8_t memory[65536];static unsigned live;
static int read_guest(void *o,uint32_t p,void *out,uint32_t n){(void)o;if(p>>16!=SEL || n>65536u-(p&65535))return 0;memcpy(out,memory+(p&65535),n);return 1;}
static int write_guest(void *o,uint32_t p,const void *in,uint32_t n){(void)o;if(p>>16!=SEL || n>65536u-(p&65535))return 0;memcpy(memory+(p&65535),in,n);return 1;}
static void *allocate(void *o,uint32_t n){(void)o;void *p=malloc(n?n:1);if(p)live++;return p;}
static void release(void *o,void *p){(void)o;assert(live);live--;free(p);}
static uint32_t temp_next=0xc000,temp_live;
static int temporary(void *o,uint32_t n,uint32_t *p){(void)o;assert(temp_next+n<0xff00);*p=FAR(temp_next);temp_next+=(n+15)&~15u;temp_live++;return 1;}
static void free_temporary(void *o,uint32_t p){(void)o;assert(p>>16==SEL && temp_live);if(!--temp_live)temp_next=0xc000;}

/* ----------------------------------------------------------------- the task's KERNEL global heap (15 GlobalAlloc, 17 GlobalFree) */
static struct {int used;uint32_t at,size;} blocks[64];static unsigned guest_live,heap_next=0x2000;
static int kernel(void *o,unsigned ordinal,const uint32_t *a,uint32_t *out){
    (void)o;*out=0;
    if(ordinal==15){
        for(unsigned h=1;h<64;h++)if(!blocks[h].used) {
            uint32_t size=a[1];assert(heap_next+size<0xbf00);
            blocks[h].used=1;blocks[h].at=heap_next;blocks[h].size=size;memset(memory+heap_next,0,size);
            heap_next+=(size+15)&~15u;guest_live++;*out=h*8+6;return 1;
        }
        return 1;
    }
    if(ordinal==17){unsigned h=a[0]/8;if(a[0]%8==6 && h && h<64 && blocks[h].used){blocks[h].used=0;guest_live--;}else *out=a[0];return 1;}
    assert(!"unexpected KERNEL ordinal");return 0;
}
static int global_lock(void *o,uint16_t handle,uint32_t *far,uint32_t *bytes){
    (void)o;unsigned h=handle/8;if(handle%8!=6 || !h || h>=64 || !blocks[h].used)return 0;
    *far=FAR(blocks[h].at);*bytes=blocks[h].size;return 1;
}
static void global_unlock(void *o,uint16_t handle){(void)o;(void)handle;}
static const uint8_t *block_data(uint16_t handle,uint32_t *size){uint32_t far;assert(global_lock(0,handle,&far,size));return memory+(far&65535);}
static int builtin_proc(void *o,const char *module,uint16_t ordinal,uint32_t *far){
    (void)o;if(strcmp(module,"OLECLI"))return 0;*far=0x00f00000u|ordinal;return 1;
}

/* ----------------------------------------------------------------- 16-bit callbacks: the OLESTREAM and Release methods */
#define GET_PROC 0x11110000u
#define PUT_PROC 0x22220000u
#define SERVER_RELEASE 0x33330000u
#define DOC_RELEASE 0x44440000u
static uint8_t stream_in[8192],stream_out[8192];static uint32_t in_size,in_at,out_size,short_after=0xffffffffu;
static uint32_t released[8];static unsigned release_count;
static int invoke_words(void *o,uint32_t proc,uint16_t instance,const uint16_t *w,unsigned count,unsigned returns,uint32_t *out){
    (void)o;assert(!instance);
    if(proc==GET_PROC || proc==PUT_PROC) {
        assert(count==6 && returns==2 && ((uint32_t)w[0]<<16|w[1])==FAR(0x600) && w[2]==SEL);
        uint32_t n=(uint32_t)w[4]<<16|w[5],at=w[3];assert(n<=4096);
        if(proc==GET_PROC) {
            uint32_t give=n;if(in_at+give>in_size)give=in_size-in_at;
            if(in_at+give>short_after)give=short_after>in_at?short_after-in_at:0;
            memcpy(memory+at,stream_in+in_at,give);in_at+=give;*out=give;return 1;
        }
        assert(out_size+n<=sizeof(stream_out));memcpy(stream_out+out_size,memory+at,n);out_size+=n;*out=n;return 1;
    }
    assert((proc==SERVER_RELEASE || proc==DOC_RELEASE) && count==2 && returns==1 && release_count<8);
    released[release_count++]=(uint32_t)w[0]<<16|w[1];*out=0;return 1;
}
static int identity32(void *o,unsigned kind,uint16_t h,uintptr_t *out){(void)o;(void)kind;(void)h;(void)out;return 0;}
static int identity16(void *o,unsigned kind,uintptr_t n,uint16_t *out){(void)o;(void)kind;(void)n;(void)out;return 0;}

/* ----------------------------------------------------------------- native KERNEL32 globals, clipboard, metafiles */
struct global {uint32_t size;uint8_t data[];};
static unsigned native_live;
static HANDLE W32API global_alloc(unsigned flags,uint32_t size){(void)flags;struct global *g=calloc(1,sizeof(*g)+size);g->size=size;native_live++;return g;}
static void *W32API global_lock32(HANDLE h){return h?((struct global *)h)->data:0;}
static int W32API global_unlock32(HANDLE h){(void)h;return 1;}
static uint32_t W32API global_size(HANDLE h){return h?((struct global *)h)->size:0;}
static HANDLE W32API global_free(HANDLE h){if(h){free(h);native_live--;}return 0;}
static HANDLE make_global(const void *data,uint32_t size){HANDLE h=global_alloc(0,size);memcpy(global_lock32(h),data,size);return h;}
static const char *const names[]={"Native","OwnerLink","ObjectLink","Ciuki Picture"};
static unsigned W32API register_format(const char *name){for(unsigned i=0;i<4;i++)if(!strcmp(name,names[i]))return 0xc001+i;assert(!"format");return 0;}
static int W32API format_name(unsigned f,char *out,int n){if(f<0xc001 || f>0xc004)return 0;int k=(int)strlen(names[f-0xc001]);if(k>=n)return 0;strcpy(out,names[f-0xc001]);return k;}
static struct {unsigned format;HANDLE data;} clip[8];static unsigned clip_count;
/* Metafiles are 32-bit handles 5000h+n, as GDI32's are, since METAFILEPICT keeps the handle in a DWORD. */
struct metafile {int used;uint32_t size;uint8_t bits[64];};
static struct metafile metafiles[8];static unsigned metafiles_live;
static struct metafile *metafile_of(uint32_t h){assert(h>=0x5000 && h<0x5008 && metafiles[h-0x5000].used);return &metafiles[h-0x5000];}
static int W32API delete_metafile(uint32_t h){metafile_of(h)->used=0;metafiles_live--;return 1;}
static void clip_empty(void){
    for(unsigned i=0;i<clip_count;i++) {
        if(clip[i].format==3){uint32_t h;memcpy(&h,(uint8_t *)global_lock32(clip[i].data)+12,4);delete_metafile(h);}
        global_free(clip[i].data);
    }
    clip_count=0;
}
static int W32API format_available(unsigned f){for(unsigned i=0;i<clip_count;i++)if(clip[i].format==f)return 1;return 0;}
static HANDLE W32API get_clip(unsigned f){for(unsigned i=0;i<clip_count;i++)if(clip[i].format==f)return clip[i].data;return 0;}
static HANDLE W32API set_clip(unsigned f,HANDLE h){assert(clip_count<8 && !format_available(f));clip[clip_count].format=f;clip[clip_count++].data=h;return h;}
static uint32_t W32API set_metafile(uint32_t size,const uint8_t *bits){
    assert(size<=64);
    for(unsigned i=0;i<8;i++)if(!metafiles[i].used){metafiles[i].used=1;metafiles[i].size=size;memcpy(metafiles[i].bits,bits,size);metafiles_live++;return 0x5000+i;}
    assert(!"metafiles");return 0;}
static uint32_t W32API get_metafile(uint32_t h,uint32_t n,void *out){struct metafile *m=metafile_of(h);if(!out)return m->size;assert(n>=m->size);memcpy(out,m->bits,m->size);return m->size;}
/* ----------------------------------------------------------------- GDI: one screen DC (96 dpi), a drawing record */
#define SCREEN 0x7001u
#define PAINT_DC 0x7002u
#define META_DC 0x7003u
static struct {int map,saved,restored,played;POINT window_org,window_ext,viewport_org,viewport_ext;uintptr_t metafile;uint8_t bits[64];uint32_t bits_size;
    int dib[9];uint32_t dib_offset;int blt[9];} drawn;
static uintptr_t W32API get_dc(uintptr_t w){assert(!w);return SCREEN;}
static int W32API release_dc(uintptr_t w,uintptr_t dc){assert(!w && dc==SCREEN);return 1;}
static int W32API device_caps(uintptr_t dc,int index){assert(dc==SCREEN && (index==88 || index==90));return 96;}
static uint32_t W32API object_type(uintptr_t h){return h==META_DC?4:h==PAINT_DC?3:0;}
static int W32API save_dc(uintptr_t dc){assert(dc==PAINT_DC || dc==META_DC);return ++drawn.saved;}
static int W32API restore_dc(uintptr_t dc,int n){(void)dc;assert(n==drawn.saved);drawn.restored++;return 1;}
static int W32API lp_to_dp(uintptr_t dc,POINT *p,int n){assert(dc==PAINT_DC);for(int i=0;i<n;i++){p[i].x+=1000;p[i].y+=2000;}return 1;}
static int W32API set_map(uintptr_t dc,int m){(void)dc;drawn.map=m;return 1;}
static int W32API window_org(uintptr_t dc,int x,int y,POINT *old){(void)dc;(void)old;drawn.window_org=(POINT){x,y};return 1;}
static int W32API window_ext(uintptr_t dc,int x,int y,void *old){(void)dc;(void)old;drawn.window_ext=(POINT){x,y};return 1;}
static int W32API viewport_org(uintptr_t dc,int x,int y,POINT *old){(void)dc;(void)old;drawn.viewport_org=(POINT){x,y};return 1;}
static int W32API viewport_ext(uintptr_t dc,int x,int y,void *old){(void)dc;(void)old;drawn.viewport_ext=(POINT){x,y};return 1;}
static int W32API play(uintptr_t dc,uint32_t h){(void)dc;struct metafile *m=metafile_of(h);drawn.played++;drawn.bits_size=m->size;memcpy(drawn.bits,m->bits,m->size);return 1;}
static int W32API stretch_dib(uintptr_t dc,int x,int y,int w,int h,int sx,int sy,int sw,int sh,const void *bits,const void *info,unsigned use,uint32_t rop){
    assert(dc==PAINT_DC && use==0 && rop==0x00cc0020u);int v[9]={x,y,w,h,sx,sy,sw,sh,1};memcpy(drawn.dib,v,sizeof(v));
    drawn.dib_offset=(uint32_t)((const uint8_t *)bits-(const uint8_t *)info);return sh;}
static int32_t W32API reg_query(uint32_t root,const char *key,char *out,int32_t *n);
static uintptr_t resolve(void *o,const char *module,const char *name){
    (void)o;(void)module;
    static const struct {const char *name;void *fn;} table[]={
        {"GlobalAlloc",(void *)global_alloc},{"GlobalLock",(void *)global_lock32},{"GlobalUnlock",(void *)global_unlock32},
        {"GlobalSize",(void *)global_size},{"GlobalFree",(void *)global_free},{"RegisterClipboardFormatA",(void *)register_format},
        {"GetClipboardFormatNameA",(void *)format_name},{"IsClipboardFormatAvailable",(void *)format_available},
        {"GetClipboardData",(void *)get_clip},{"SetClipboardData",(void *)set_clip},{"SetMetaFileBitsEx",(void *)set_metafile},
        {"GetMetaFileBitsEx",(void *)get_metafile},{"DeleteMetaFile",(void *)delete_metafile},{"GetDC",(void *)get_dc},
        {"ReleaseDC",(void *)release_dc},{"GetDeviceCaps",(void *)device_caps},{"GetObjectType",(void *)object_type},
        {"SaveDC",(void *)save_dc},{"RestoreDC",(void *)restore_dc},{"LPtoDP",(void *)lp_to_dp},{"SetMapMode",(void *)set_map},
        {"SetWindowOrgEx",(void *)window_org},{"SetWindowExtEx",(void *)window_ext},{"SetViewportOrgEx",(void *)viewport_org},
        {"SetViewportExtEx",(void *)viewport_ext},{"PlayMetaFile",(void *)play},{"StretchDIBits",(void *)stretch_dib},
        {"RegQueryValueA",(void *)reg_query},
    };
    for(unsigned i=0;i<sizeof(table)/sizeof(*table);i++)if(!strcmp(table[i].name,name))return (uintptr_t)table[i].fn;
    return 0;
}
/* HKEY_CLASSES_ROOT: .bmp names PBrush; PBrush's StdFileEditing server appears when `registered` is set. */
static int registered;
static int same_key(const char *a,const char *b){   /* registry names compare without case */
    while(*a && *b && (*a|((*a>='A' && *a<='Z')?32:0))==(*b|((*b>='A' && *b<='Z')?32:0))){a++;b++;}return !*a && !*b;}
static int32_t W32API reg_query(uint32_t root,const char *key,char *out,int32_t *n){
    assert(root==0x80000000u);const char *v=0;
    if(same_key(key,".bmp"))v="PBrush";
    if(registered && same_key(key,"PBrush\\protocol\\StdFileEditing\\server"))v="pbrush.exe";
    if(!v)return 2;
    assert((int32_t)strlen(v)<*n);strcpy(out,v);*n=(int32_t)strlen(v)+1;return 0;
}

/* The bridge's USER32 imports (native.c), unused here and counted. */
static unsigned stray;
DWORD W32API GetLastError(void){return 0;}
BOOL W32API GetClassInfoA(HINSTANCE i,const char *n,WNDCLASSA *w){(void)i;(void)n;(void)w;stray++;return 0;}
LONG W32API GetWindowLongA(HWND h,int i){(void)h;(void)i;stray++;return 0;}
LRESULT W32API CallWindowProcA(WNDPROC p,HWND h,UINT m,WPARAM w,LPARAM l){(void)p;(void)h;(void)m;(void)w;(void)l;stray++;return 0;}
BOOL W32API PostMessageA(HWND h,UINT m,WPARAM w,LPARAM l){(void)h;(void)m;(void)w;(void)l;stray++;return 0;}
LRESULT W32API SendMessageA(HWND h,UINT m,WPARAM w,LPARAM l){(void)h;(void)m;(void)w;(void)l;stray++;return 0;}
BOOL W32API PeekMessageA(MSG *m,HWND h,UINT a,UINT b,UINT f){(void)m;(void)h;(void)a;(void)b;(void)f;stray++;return 0;}
BOOL W32API GetMessageA(MSG *m,HWND h,UINT a,UINT b){(void)m;(void)h;(void)a;(void)b;stray++;return 0;}
LRESULT W32API DispatchMessageA(const MSG *m){(void)m;stray++;return 0;}
HANDLE W32API GetModuleHandleA(const char *n){(void)n;stray++;return 0;}
HANDLE W32API LoadLibraryA(const char *n){(void)n;stray++;return 0;}
void *W32API GetProcAddress(HANDLE h,const char *n){(void)h;(void)n;stray++;return 0;}

static uint32_t call(const char *module,unsigned ordinal,const uint32_t *a) {
    const struct w16ui_export *e=w16ui_find_export(module,ordinal,0);assert(e);
    struct w16ui_scope scope;const struct w16ui_message empty={0};uintptr_t out=0x5a5a5a5a;
    assert(w16ui_begin(&ui,&scope,&empty,0,0));
    int ok=w16ui_special(&ui,e,a,&scope,&out);
    if(!ok){fprintf(stderr,"%s.%u failed: %s %u\n",module,ordinal,ui.reason?ui.reason:"?",ui.error);assert(ok);}
    w16ui_cancel(&ui,&scope);assert(!temp_live);return (uint32_t)out;
}
static void put(unsigned at,const void *v,unsigned n){memcpy(memory+at,v,n);}
static void text(unsigned at,const char *s){put(at,s,(unsigned)strlen(s)+1);}
static uint32_t get32(unsigned at){uint32_t v;memcpy(&v,memory+at,4);return v;}
static int16_t get16(unsigned at){int16_t v;memcpy(&v,memory+at,2);return v;}
enum {ST_OK=0,ST_STREAM=5,ST_STATIC=6,ST_BLANK=7,ST_FORMAT=12,ST_OBJECT=13,ST_OPTION=14,ST_PROTOCOL=15,ST_NOT_EQUAL=17,ST_HANDLE=18,ST_CLASS=20,ST_NOT_LINK=24,
      ST_NOT_EMPTY=25,ST_NOT_OPEN=34,ST_LAUNCH=35};
/* An [MS-OLEDS] byte stream, field by field. */
static uint8_t expect[2048];static unsigned expect_size;
static void e32(uint32_t v){memcpy(expect+expect_size,&v,4);expect_size+=4;}
static void e16(uint16_t v){memcpy(expect+expect_size,&v,2);expect_size+=2;}
static void ebytes(const void *p,unsigned n){memcpy(expect+expect_size,p,n);expect_size+=n;}
static void estring(const char *s){unsigned n=*s?(unsigned)strlen(s)+1:0;e32(n);ebytes(s,n);}
static const uint8_t wmf[22]={1,0,9,0,0,3,11,0,0,0,0,0,0,0,0,0,0,0,3,0,0,0};
static const uint8_t native_bits[5]={'P','B','R','S','H'};

static uint32_t doc_register(const char *cls,const char *name){
    text(0x100,cls);text(0x140,name);uint32_t a[4]={FAR(0x100),FAR(0x140),0,FAR(0x180)};
    assert(call("OLECLI",41,a)==ST_OK);return get32(0x180);
}
/* The clipboard Paintbrush leaves: Native, OwnerLink, a METAFILEPICT (MM_ANISOTROPIC 2540 x 1270 HIMETRIC). */
static void clipboard_paintbrush(int with_link){
    clip_empty();
    set_clip(0xc001,make_global(native_bits,5));
    static const char owner[]="PBrush\0Untitled\0\0";set_clip(0xc002,make_global(owner,sizeof(owner)));
    if(with_link){static const char link[]="PBrush\0C:\\ART\\SUN.BMP\0 1 1 40 20\0";set_clip(0xc003,make_global(link,sizeof(link)));}
    uint32_t pict[4]={8,2540,1270,set_metafile(sizeof(wmf),wmf)};set_clip(3,make_global(pict,16));
}
static uint32_t create_from_clip(unsigned ordinal,uint32_t doc,const char *name,unsigned render,unsigned format,const char *protocol){
    text(0x200,protocol);text(0x220,name);memset(memory+0x260,0,4);
    uint32_t a[7]={FAR(0x200),FAR(0x300),doc,FAR(0x220),FAR(0x260),render,format};
    uint32_t status=call("OLECLI",ordinal,a);
    return status==ST_OK?get32(0x260):0x80000000u|status;
}
static void stream_object(void){memset(memory+0x600,0,16);uint32_t v=FAR(0x610),p[2]={GET_PROC,PUT_PROC};put(0x600,&v,4);put(0x610,p,8);}
static uint32_t save(uint32_t object){stream_object();out_size=0;uint32_t a[2]={object,FAR(0x600)};return call("OLECLI",3,a);}
static uint32_t load(uint32_t doc,const char *name,const char *protocol){
    stream_object();memcpy(stream_in,stream_out,out_size);in_size=out_size;in_at=0;
    text(0x200,protocol);text(0x220,name);memset(memory+0x260,0,4);
    uint32_t a[6]={FAR(0x600),FAR(0x200),FAR(0x300),doc,FAR(0x220),FAR(0x260)};
    uint32_t status=call("OLECLI",4,a);
    return status==ST_OK?get32(0x260):0x80000000u|status;
}
static void embedded(void){
    uint32_t doc=doc_register("Write","LETTER.WRI");
    assert((doc>>24)==0x4f);
    clipboard_paintbrush(0);
    /* OleQueryCreateFromClip: Native + OwnerLink + a picture; no ObjectLink so OleQueryLinkFromClip fails */
    text(0x200,"StdFileEditing");uint32_t q[3]={FAR(0x200),1,0};
    assert(call("OLECLI",10,q)==ST_OK && call("OLECLI",9,q)==ST_FORMAT);
    text(0x200,"Static");assert(call("OLECLI",10,q)==ST_OK && call("OLECLI",9,q)==ST_PROTOCOL);
    text(0x200,"StdExecute");assert(call("OLECLI",10,q)==ST_PROTOCOL);
    text(0x200,"StdFileEditing");q[1]=3;assert(call("OLECLI",10,q)==ST_OPTION);
    uint32_t o=create_from_clip(12,doc,"Picture 1",1,0,"StdFileEditing");assert(!(o&0x80000000u));
    /* the OLEOBJECT: lpvtbl, then the 38 OLEOBJECTVTBL entries in Wine 10.0 olecli.c order */
    static const uint16_t slots[38]={30,40,201,217,28,29,16,17,26,49,2,15,3,6,209,8,13,19,21,57,27,22,23,32,24,25,46,48,14,18,56,
        20,31,35,36,37,50,229};
    assert(get32(o&65535)==o+4);
    for(unsigned i=0;i<38;i++)assert(get32((o&65535)+4+i*4)==(0x00f00000u|slots[i]));
    uint32_t a[8]={o,FAR(0x400)};
    assert(call("OLECLI",14,a)==ST_OK && get32(0x400)==2);   /* OT_EMBEDDED */
    assert(call("OLECLI",18,a)==ST_OK && get16(0x400)==0 && get16(0x402)==0 && get16(0x404)==2540 && get16(0x406)==-1270);
    /* formats: Native, OwnerLink, then the picture */
    a[1]=0;assert(call("OLECLI",26,a)==0xc001);a[1]=0xc001;assert(call("OLECLI",26,a)==0xc002);
    a[1]=0xc002;assert(call("OLECLI",26,a)==3);a[1]=3;assert(call("OLECLI",26,a)==0);
    /* OleGetData: the object keeps the handles; METAFILEPICT16 points at the metafile bits */
    uint32_t size;a[1]=0xc001;a[2]=FAR(0x410);assert(call("OLECLI",28,a)==ST_OK);
    const uint8_t *d=block_data((uint16_t)get16(0x410),&size);assert(size==5 && !memcmp(d,native_bits,5));
    a[1]=0xc002;assert(call("OLECLI",28,a)==ST_OK);d=block_data((uint16_t)get16(0x410),&size);
    assert(size==18 && !memcmp(d,"PBrush\0Untitled\0\0",18));
    a[1]=3;assert(call("OLECLI",28,a)==ST_OK);d=block_data((uint16_t)get16(0x410),&size);
    assert(size==8 && get16((unsigned)(d-memory))==8 && get16((unsigned)(d-memory)+2)==2540 && get16((unsigned)(d-memory)+4)==1270);
    const uint8_t *bits=block_data((uint16_t)get16((unsigned)(d-memory)+6),&size);assert(size==sizeof(wmf) && !memcmp(bits,wmf,sizeof(wmf)));
    a[1]=0xc003;assert(call("OLECLI",28,a)==ST_FORMAT);   /* no ObjectLink on an embedded object */
    /* OleSaveToStream: the EmbeddedObject of [MS-OLEDS] 2.2.5 with a MetaFilePresentationObject */
    assert(save(o)==ST_OK);
    expect_size=0;e32(0x0501);e32(2);estring("PBrush");estring("Untitled");estring("");e32(5);ebytes(native_bits,5);
    e32(0x0501);e32(5);estring("METAFILEPICT");e32(2540);e32((uint32_t)-1270);e32(sizeof(wmf)+8);
    e16(8);e16(2540);e16(1270);e16(0);ebytes(wmf,sizeof(wmf));
    assert(out_size==expect_size && !memcmp(stream_out,expect,expect_size));
    a[1]=FAR(0x420);assert(call("OLECLI",56,a)==ST_OK && get32(0x420)==expect_size);   /* OleQuerySize */
    /* OleLoadFromStream gives an equal object; one changed native byte makes them differ */
    uint32_t back=load(doc,"Picture 2","StdFileEditing");assert(!(back&0x80000000u) && back!=o);
    a[1]=back;assert(call("OLECLI",8,a)==ST_OK);
    stream_out[40]^=1;   /* the first native byte: 8 header + 11 class + 13 topic + 4 item + 4 size */
    uint32_t other=load(doc,"Picture 3","StdFileEditing");a[1]=other;assert(call("OLECLI",8,a)==ST_NOT_EQUAL);
    /* a stream that ends early is OLE_ERROR_STREAM and leaves no object behind */
    unsigned before=live,blocks_before=guest_live;short_after=30;assert(load(doc,"Broken","StdFileEditing")==(0x80000000u|ST_STREAM));
    short_after=0xffffffffu;assert(live==before && guest_live==blocks_before);
    /* OleDraw: MM_ANISOTROPIC, the window the picture's extent, the viewport the bounds in device units */
    uint16_t dc;assert(w16ui_handle16(&ui,W16UI_DC,PAINT_DC,&dc));int16_t bounds[4]={10,20,110,70};put(0x430,bounds,8);
    a[1]=dc;a[2]=FAR(0x430);a[3]=0;a[4]=0;memset(&drawn,0,sizeof(drawn));
    assert(call("OLECLI",19,a)==ST_OK && drawn.map==8 && drawn.window_ext.x==2540 && drawn.window_ext.y==1270 &&
           drawn.viewport_org.x==1010 && drawn.viewport_org.y==2020 && drawn.viewport_ext.x==100 && drawn.viewport_ext.y==50 &&
           drawn.played==1 && drawn.bits_size==sizeof(wmf) && !memcmp(drawn.bits,wmf,sizeof(wmf)) && drawn.restored==1);
    uint16_t meta;assert(w16ui_handle16(&ui,W16UI_DC,META_DC,&meta));a[1]=meta;memset(&drawn,0,sizeof(drawn));
    assert(call("OLECLI",19,a)==ST_OK && drawn.played==1 && !drawn.map);   /* into a metafile DC: the records only */
    uint32_t is_meta[1]={meta};assert(call("OLECLI",60,is_meta)==1);is_meta[0]=dc;assert(call("OLECLI",60,is_meta)==0);
    /* a server is needed to open it: OLE_ERROR_CLASS without a registration, OLE_ERROR_LAUNCH with one */
    a[1]=0;a[2]=1;a[3]=1;a[4]=0;a[5]=0;assert(call("OLECLI",21,a)==ST_CLASS);registered=1;assert(call("OLECLI",21,a)==ST_LAUNCH);
    assert(call("OLECLI",22,a)==ST_LAUNCH && call("OLECLI",20,a)==ST_NOT_OPEN && call("OLECLI",23,a)==ST_NOT_LINK);registered=0;
    a[1]=3;assert(call("OLECLI",50,a)==ST_NOT_OPEN);
    a[1]=0;assert(call("OLECLI",37,a)==14);   /* OleQueryReleaseMethod: OLE_REQUESTDATA, the last operation */
    /* OleCopyToClipboard: Native, OwnerLink and the picture, as Paintbrush put them */
    clip_empty();assert(call("OLECLI",13,a)==ST_OK && clip_count==3 && clip[0].format==0xc001 && global_size(clip[0].data)==5 &&
           clip[1].format==0xc002 && !memcmp(global_lock32(clip[1].data),"PBrush\0Untitled\0\0",18) && clip[2].format==3);
    const uint32_t *pict=global_lock32(clip[2].data);assert(pict[0]==8 && pict[1]==2540 && pict[2]==1270);
    /* OleObjectConvert to Static: the picture alone, saved as FormatID 3 */
    text(0x200,"Static");text(0x220,"Still");a[1]=FAR(0x200);a[2]=FAR(0x300);a[3]=doc;a[4]=FAR(0x220);a[5]=FAR(0x260);
    assert(call("OLECLI",32,a)==ST_OK);uint32_t still=get32(0x260);
    uint32_t s[2]={still,FAR(0x400)};assert(call("OLECLI",14,s)==ST_OK && get32(0x400)==3);
    assert(save(still)==ST_OK);
    expect_size=0;e32(0x0501);e32(3);estring("METAFILEPICT");e32(2540);e32((uint32_t)-1270);e32(sizeof(wmf)+8);
    e16(8);e16(2540);e16(1270);e16(0);ebytes(wmf,sizeof(wmf));
    assert(out_size==expect_size && !memcmp(stream_out,expect,expect_size));
    uint32_t loaded=load(doc,"Still 2","Static");assert(!(loaded&0x80000000u));
    s[1]=loaded;assert(call("OLECLI",8,s)==ST_OK);
    s[1]=1;assert(call("OLECLI",21,s)==ST_STATIC);   /* OleActivate on a picture */
    text(0x200,"StdFileEditing");s[1]=FAR(0x200);assert(call("OLECLI",30,s)==0);text(0x200,"Static");assert(call("OLECLI",30,s)==still);
    /* OleEnumObjects walks the document's objects; OleRevokeClientDoc refuses while one remains */
    uint32_t list[8];unsigned n=0;uint32_t zero=0;put(0x440,&zero,4);
    for(;;){uint32_t e[2]={doc,FAR(0x440)};assert(call("OLECLI",47,e)==ST_OK);if(!get32(0x440))break;assert(n<8);list[n++]=get32(0x440);}
    assert(n==5 && list[0]==o && list[1]==back && list[2]==other && list[3]==still && list[4]==loaded);
    uint32_t r[1]={doc};assert(call("OLECLI",42,r)==ST_NOT_EMPTY);
    for(unsigned i=0;i<n;i++){uint32_t x[1]={list[i]};assert(call("OLECLI",i&1?2:40,x)==ST_OK);}
    assert(call("OLECLI",42,r)==ST_OK && call("OLECLI",42,r)==ST_HANDLE && !guest_live);
    clip_empty();
}
static void linked(void){
    uint32_t doc=doc_register("Cardfile","CARDS.CRD");
    clipboard_paintbrush(1);
    text(0x200,"StdFileEditing");uint32_t q[3]={FAR(0x200),1,0};assert(call("OLECLI",9,q)==ST_OK);
    uint32_t o=create_from_clip(11,doc,"Link 1",1,0,"StdFileEditing");assert(!(o&0x80000000u));
    uint32_t a[4]={o,FAR(0x400)};assert(call("OLECLI",14,a)==ST_OK && get32(0x400)==1);
    assert(call("OLECLI",24,a)==ST_OK && get16(0x400)==0);
    a[1]=2;assert(call("OLECLI",25,a)==ST_OK);a[1]=9;assert(call("OLECLI",25,a)==ST_OPTION);
    a[1]=0xc003;a[2]=FAR(0x410);assert(call("OLECLI",28,a)==ST_OK);
    uint32_t size;const uint8_t *d=block_data((uint16_t)get16(0x410),&size);assert(!memcmp(d,"PBrush\0C:\\ART\\SUN.BMP\0 1 1 40 20\0",34));
    assert(save(o)==ST_OK);   /* LinkedObject ([MS-OLEDS] 2.2.6): NetworkName, Reserved 0, LinkUpdateOption */
    expect_size=0;e32(0x0501);e32(1);estring("PBrush");estring("C:\\ART\\SUN.BMP");estring(" 1 1 40 20");estring("");e32(0);e32(2);
    e32(0x0501);e32(5);estring("METAFILEPICT");e32(2540);e32((uint32_t)-1270);e32(sizeof(wmf)+8);
    e16(8);e16(2540);e16(1270);e16(0);ebytes(wmf,sizeof(wmf));
    assert(out_size==expect_size && !memcmp(stream_out,expect,expect_size));
    uint32_t back=load(doc,"Link 2","StdFileEditing");a[1]=FAR(0x400);uint32_t b[2]={back,FAR(0x400)};
    assert(call("OLECLI",24,b)==ST_OK && get16(0x400)==2);
    /* a DIB rendered by format: StretchDIBits from the bits after 256 RGBQUADs, the extent in HIMETRIC at 96 dpi */
    clip_empty();uint8_t dib[1072]={0};uint32_t h40=40,w=4,h=2;memcpy(dib,&h40,4);memcpy(dib+4,&w,4);memcpy(dib+8,&h,4);dib[12]=1;dib[14]=8;
    set_clip(0xc001,make_global(native_bits,5));set_clip(0xc002,make_global("PBrush\0Untitled\0\0",18));set_clip(8,make_global(dib,sizeof(dib)));
    uint32_t p=create_from_clip(12,doc,"DIB",2,8,"StdFileEditing");assert(!(p&0x80000000u));
    uint32_t c4[2]={p,FAR(0x400)};assert(call("OLECLI",18,c4)==ST_OK && get16(0x404)==105 && get16(0x406)==-52);
    uint16_t dc;assert(w16ui_handle16(&ui,W16UI_DC,PAINT_DC,&dc));int16_t bounds[4]={0,0,40,20};put(0x430,bounds,8);
    uint32_t dr[5]={p,dc,FAR(0x430),0,0};memset(&drawn,0,sizeof(drawn));
    assert(call("OLECLI",19,dr)==ST_OK && drawn.dib[2]==40 && drawn.dib[3]==20 && drawn.dib[6]==4 && drawn.dib[7]==2 && drawn.dib_offset==1064);
    assert(create_from_clip(12,doc,"None",2,3,"StdFileEditing")==(0x80000000u|ST_FORMAT));   /* the format asked is absent */
    /* a registered presentation format is saved by name (RegisteredClipboardFormatPresentationObject, 2.2.3.3) */
    clip_empty();set_clip(0xc001,make_global(native_bits,5));set_clip(0xc002,make_global("PBrush\0Untitled\0\0",18));
    set_clip(0xc004,make_global("raw",3));
    uint32_t g=create_from_clip(12,doc,"Generic",2,0xc004,"StdFileEditing");assert(!(g&0x80000000u));
    assert(save(g)==ST_OK);
    expect_size=0;e32(0x0501);e32(2);estring("PBrush");estring("Untitled");estring("");e32(5);ebytes(native_bits,5);
    e32(0x0501);e32(5);estring("PBrush");e32(0);e32(14);ebytes("Ciuki Picture",14);e32(3);ebytes("raw",3);
    assert(out_size==expect_size && !memcmp(stream_out,expect,expect_size));
    uint32_t gl=load(doc,"Generic 2","StdFileEditing");uint32_t eq[2]={g,gl};assert(call("OLECLI",8,eq)==ST_OK);
    dr[0]=g;assert(call("OLECLI",19,dr)==19);   /* OLE_ERROR_GENERIC: a generic presentation is not drawn */
    /* the other OLECLI entries on a link: names, ObjectLong, release queries, creation needing a server */
    text(0x220,"Renamed");uint32_t rn[2]={o,FAR(0x220)};assert(call("OLECLI",46,rn)==ST_OK);
    uint16_t cap=4;put(0x450,&cap,2);uint32_t qn[3]={o,FAR(0x460),FAR(0x450)};
    assert(call("OLECLI",48,qn)==ST_OK && !strcmp((char *)memory+0x460,"Ren") && get16(0x450)==3);
    int32_t v=1234;put(0x470,&v,4);uint32_t ol[3]={o,1,FAR(0x470)};assert(call("OLECLI",229,ol)==ST_OK);
    v=0;put(0x470,&v,4);ol[1]=2;assert(call("OLECLI",229,ol)==ST_OK && (int32_t)get32(0x470)==1234);
    uint32_t one[1]={o};assert(call("OLECLI",35,one)==ST_OK && call("OLECLI",36,one)==ST_OK && call("OLECLI",31,one)==ST_OK);
    assert(call("OLECLI",23,one)==ST_CLASS && call("OLECLI",27,one)==ST_OK && call("OLECLI",37,one)==8);   /* OLE_CLOSE */
    text(0x200,"StdFileEditing");text(0x280,"C:\\ART\\SUN.BMP");text(0x220,"New");
    uint32_t cf[9]={FAR(0x200),FAR(0x300),0,FAR(0x280),doc,FAR(0x220),FAR(0x260),1,0};
    assert(call("OLECLI",38,cf)==ST_CLASS);registered=1;assert(call("OLECLI",38,cf)==ST_LAUNCH);registered=0;   /* class from .bmp */
    uint32_t cr[8]={FAR(0x200),FAR(0x300),FAR(0x290),doc,FAR(0x220),FAR(0x260),1,0};text(0x290,"Unknown");
    assert(call("OLECLI",34,cr)==ST_CLASS);cr[3]=0x12345678;assert(call("OLECLI",34,cr)==ST_HANDLE);
    uint32_t lock[2]={0x4f000000u,0};assert(call("OLECLI",55,lock)==ST_HANDLE);
    assert(call("OLECLI",59,lock)==0x00002001u);
    uint32_t bad[2]={FAR(0x9990),FAR(0x400)};assert(call("OLECLI",14,bad)==ST_OBJECT);
    clip_empty();
    /* the records outlive nothing: the bridge's shutdown takes the rest (checked at the end) */
}
static void server(void){
    /* OLESVR: register, a document, Block/Unblock, and revoking calls Release (vtable index 5) of each */
    uint32_t server_vtbl[7]={0,0,0,0,0,SERVER_RELEASE,0},doc_vtbl[8]={0,0,0,0,0,DOC_RELEASE,0,0},v;
    put(0x700,server_vtbl,28);put(0x740,doc_vtbl,32);v=FAR(0x700);put(0x780,&v,4);v=FAR(0x740);put(0x790,&v,4);
    text(0x100,"PBrush");uint32_t a[5]={FAR(0x100),FAR(0x780),FAR(0x7a0),0x1234,0};
    assert(call("OLESVR",2,a)==ST_OK);uint32_t server=get32(0x7a0);assert(server>>24==0x4f);
    a[4]=2;assert(call("OLESVR",2,a)==ST_OPTION);
    text(0x140,"(Untitled)");uint32_t d[4]={server,FAR(0x140),FAR(0x790),FAR(0x7a4)};assert(call("OLESVR",6,d)==ST_OK);
    uint32_t doc=get32(0x7a4);
    uint32_t b[2]={server,FAR(0x7a8)};memset(memory+0x7a8,0xff,2);
    assert(call("OLESVR",4,b)==ST_OK && call("OLESVR",5,b)==ST_OK && get16(0x7a8)==0);
    text(0x140,"C:\\ART\\SUN.BMP");uint32_t rn[2]={doc,FAR(0x140)};assert(call("OLESVR",8,rn)==ST_OK);
    assert(call("OLESVR",9,rn)==ST_OK && call("OLESVR",10,rn)==ST_OK);
    uint32_t x[1]={doc};release_count=0;assert(call("OLESVR",7,x)==ST_OK && release_count==1 && released[0]==FAR(0x790));
    assert(call("OLESVR",7,x)==ST_HANDLE);
    assert(call("OLESVR",6,d)==ST_OK);doc=get32(0x7a4);
    x[0]=server;release_count=0;assert(call("OLESVR",3,x)==ST_OK && release_count==2 && released[0]==FAR(0x790) && released[1]==FAR(0x780));
    assert(call("OLESVR",3,x)==ST_HANDLE && call("OLESVR",4,x)==ST_HANDLE);x[0]=doc;assert(call("OLESVR",10,x)==ST_HANDLE);
    x[0]=FAR(0x300);assert(call("OLESVR",11,x)==ST_OK);
    assert(call("OLESVR",12,x)==0x00001001u);
}
int main(void) {
    struct w16ui_ops ops={.read=read_guest,.write=write_guest,.allocate=allocate,.release=release,.resolve=resolve,
        .temporary=temporary,.free_temporary=free_temporary,.invoke_words=invoke_words,.identity32=identity32,
        .identity16=identity16,.kernel=kernel,.global_lock=global_lock,.global_unlock=global_unlock,.builtin_proc=builtin_proc};
    w16ui_init(&ui,&ops,0,1);ui.group_handles=1;
    embedded();linked();server();
    assert(!ui.depth && !ui.copies && !stray && !metafiles_live && !native_live);
    w16ui_shutdown(&ui);assert(!live);
    puts("PASS fx-win16beta OLECLI client documents, objects from the clipboard, OLEOBJECT vtable, OleGetData/OleEnumFormats");
    puts("PASS fx-win16beta OLECLI OLESTREAM save/load in the [MS-OLEDS] embedded, linked, static and generic layouts, OleQuerySize, OleEqual");
    puts("PASS fx-win16beta OLECLI OleDraw (metafile, DIB), OleCopyToClipboard, Static conversion, server-needing calls (CLASS/LAUNCH)");
    puts("PASS fx-win16beta OLESVR server and document registration, Block/Unblock, Release on revoke, versions");
    return 0;
}
