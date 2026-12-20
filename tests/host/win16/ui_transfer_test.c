/* fx-bc-w16c round 4: DDE, WM_DROPFILES, clipboard and metafile ownership
 * between 16-bit and native, against models of the guest global heap and
 * of the native GlobalAlloc/PackDDElParam/clipboard/metafile services. The
 * expected bytes are written from the structure definitions (Microsoft
 * DROPFILES and METAFILEPICT; Wine 10.0 DROPFILESTRUCT16 and
 * METAFILEPICT16), not produced by the converter. Every guest and native
 * block is counted: each scenario ends with the owner the DDE rules name
 * (Microsoft WM_DDE_DATA, WM_DDE_POKE, WM_DDE_ADVISE, WM_DDE_EXECUTE,
 * WM_DDE_ACK remarks) holding exactly the blocks it must free.
 * SPDX-License-Identifier: MIT */
#include "../../../sdk/win16/ui/internal.h"
#include <assert.h>
#include <sanitizer/asan_interface.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct w16ui ui;
int w16ui_pack16(struct w16ui *c,const struct w16ui_call *a,struct w16ui_message *m){(void)c;(void)a;(void)m;abort();}
/* USER calls used only by native.c's queue-admission regression. */
BOOL W32API GetClassInfoA(HINSTANCE i,const char *n,WNDCLASSA *c){(void)i;(void)n;(void)c;abort();}
LONG W32API GetWindowLongA(HWND h,int i){(void)h;(void)i;abort();}
LRESULT W32API SendMessageA(HWND h,UINT m,WPARAM w,LPARAM l){(void)h;(void)m;(void)w;(void)l;abort();}
BOOL W32API PostMessageA(HWND h,UINT m,WPARAM w,LPARAM l){(void)h;(void)m;(void)w;(void)l;abort();}
LRESULT W32API CallWindowProcA(WNDPROC p,HWND h,UINT m,WPARAM w,LPARAM l){(void)p;(void)h;(void)m;(void)w;(void)l;abort();}
LRESULT W32API DispatchMessageA(const MSG *m){(void)m;abort();}
BOOL W32API PeekMessageA(MSG *m,HWND h,UINT f,UINT l,UINT r){(void)m;(void)h;(void)f;(void)l;(void)r;abort();}
BOOL W32API GetMessageA(MSG *m,HWND h,UINT f,UINT l){(void)m;(void)h;(void)f;(void)l;abort();}
DWORD W32API GetLastError(void){abort();}
HANDLE W32API GetModuleHandleA(const char *m){(void)m;abort();}
HANDLE W32API LoadLibraryA(const char *m){(void)m;abort();}
void *W32API GetProcAddress(HANDLE m,const char *n){(void)m;(void)n;abort();}
static int queue_full(void *o,uintptr_t hwnd){(void)o;(void)hwnd;return 0;}
/* Guest heap: handle h (a multiple of 8, ORed with 7) is block (h>>3)-1;
 * its far pointer is h:0000. */
static struct {uint8_t *data;uint32_t size;int live;unsigned owner;} guest[64];
static unsigned guest_live;
static int guest_index(uint16_t h){unsigned i=(h>>3)-1u;return (h&7)==7 && i<64 && guest[i].live?(int)i:-1;}
static uint16_t guest_new(const void *bytes,uint32_t size){
    for(unsigned i=0;i<64;i++)if(!guest[i].live){guest[i].data=calloc(1,size);memcpy(guest[i].data,bytes,size);guest[i].size=size;guest[i].live=1;guest[i].owner=1;guest_live++;return (uint16_t)(((i+1)<<3)|7);}
    assert(0);return 0;
}
static int read_guest(void *o,uint32_t p,void *out,uint32_t n){(void)o;int i=guest_index((uint16_t)(p>>16));
    if(i<0 || (p&65535)+n>guest[i].size)return 0;memcpy(out,guest[i].data+(p&65535),n);return 1;}
static int write_guest(void *o,uint32_t p,const void *in,uint32_t n){(void)o;int i=guest_index((uint16_t)(p>>16));
    if(i<0 || (p&65535)+n>guest[i].size)return 0;memcpy(guest[i].data+(p&65535),in,n);return 1;}
static unsigned scratch;
static void *allocate(void *o,uint32_t n){(void)o;scratch++;return malloc(n?n:1);}
static void release(void *o,void *p){(void)o;assert(scratch);scratch--;free(p);}
static int global_lock(void *o,uint16_t h,uint32_t *far,uint32_t *size){(void)o;int i=guest_index(h);if(i<0)return 0;*far=(uint32_t)h<<16;*size=guest[i].size;return 1;}
static void global_unlock(void *o,uint16_t h){(void)o;(void)h;}
static int kernel(void *o,unsigned ordinal,const uint32_t *a,uint32_t *out){
    (void)o;
    if(ordinal==15){uint8_t *zero=calloc(1,a[1]);*out=guest_new(zero,a[1]);free(zero);return 1;}
    if(ordinal==17){int i=guest_index((uint16_t)a[0]);
        if(i<0){*out=a[0];return 1;}free(guest[i].data);guest[i].live=0;guest_live--;w16ui_dde_guest_freed(&ui,(uint16_t)a[0]);*out=0;return 1;}
    if(ordinal==403){int i=guest_index((uint16_t)a[0]);if(i<0)return 0;guest[i].owner=a[1];*out=a[0];return 1;}
    return 0;
}
/* Native heap: a handle is the address of a block record. */
struct native {uint32_t size;uint8_t *data;int live;};
static unsigned native_live;
/* fx-hostfix round 2: with `recycle` set, a freed block record is kept,
 * poisoned (any later use is an ASan error) and handed back by the next
 * allocation, as the production fixture's mmap heap reuses the address of
 * the block it just unmapped. */
static int recycle;
static struct native *recycled;
static HANDLE W32API n_alloc(unsigned flags,uint32_t size){(void)flags;struct native *b;
    if(recycle && recycled){b=recycled;recycled=0;ASAN_UNPOISON_MEMORY_REGION(b,sizeof *b);memset(b,0,sizeof *b);}else b=calloc(1,sizeof *b);
    b->size=size;b->data=calloc(1,size);b->live=1;native_live++;return (HANDLE)b;}
static void *W32API n_lock(HANDLE h){struct native *b=(void *)h;assert(b->live);return b->data;}
static int W32API n_unlock(HANDLE h){(void)h;return 1;}
static uint32_t W32API n_size(HANDLE h){struct native *b=(void *)h;return b && b->live?b->size:0;}
static HANDLE W32API n_free(HANDLE h){struct native *b=(void *)h;assert(b->live);b->live=0;free(b->data);native_live--;
    if(recycle){if(recycled){ASAN_UNPOISON_MEMORY_REGION(recycled,sizeof *recycled);free(recycled);}recycled=b;ASAN_POISON_MEMORY_REGION(b,sizeof *b);}
    else free(b);
    return 0;}
static uintptr_t native_new(const void *bytes,uint32_t size){HANDLE h=n_alloc(0,size);memcpy(((struct native *)h)->data,bytes,size);return (uintptr_t)h;}
/* PackDDElParam as sdk/win32/user32/progman.c: ACK/ADVISE/DATA/POKE pairs. */
struct pair {uintptr_t lo,hi;};static unsigned pairs;static int pack_fail;
static intptr_t W32API pack(unsigned m,uintptr_t lo,uintptr_t hi){
    if(pack_fail)return 0;
    if(m==0x3e8)return (intptr_t)hi;
    if(m==0x3e0 || m==0x3e1 || m==0x3e6 || m==0x3e3)return (intptr_t)((lo&65535)|(hi&65535)<<16);
    struct pair *p=malloc(sizeof *p);p->lo=lo;p->hi=hi;pairs++;return (intptr_t)p;
}
static int W32API unpack(unsigned m,intptr_t lp,uintptr_t *lo,uintptr_t *hi){
    if(m==0x3e8){*lo=0;*hi=(uintptr_t)lp;return 1;}
    if((uintptr_t)lp<0x10000000u){*lo=(uintptr_t)lp&65535;*hi=((uintptr_t)lp>>16)&65535;return 1;}
    const struct pair *p=(void *)lp;*lo=p->lo;*hi=p->hi;return 1;
}
static int W32API free_param(unsigned m,intptr_t lp){if(m==0x3e8 || (uintptr_t)lp<0x10000000u)return 1;assert(pairs);pairs--;free((void *)lp);return 1;}
/* Windows 0x9000 and above belong to another process. */
static uint32_t W32API thread_process(HWND hwnd,uint32_t *pid){*pid=(uintptr_t)hwnd>=0x9000?2:1;return 1;}
static uint32_t W32API current_process(void){return 1;}
static unsigned W32API atom_name(uint16_t a,char *out,int cap){if(a<0xc000 || cap<2)return 0;out[0]='x';out[1]=0;return 1;}
/* Clipboard and metafile models. */
static unsigned metafiles;
/* GDI metafile handles are DWORDs: 0x100 + slot. */
struct metafile {uint32_t size;uint8_t bits[256];int live;};static struct metafile table_mf[16];
static struct metafile *mf(uint32_t h){assert(h>=0x100 && h<0x110 && table_mf[h-0x100].live);return &table_mf[h-0x100];}
static uint32_t W32API m_set(uint32_t size,const uint8_t *bits){assert(size<=256);for(unsigned i=0;i<16;i++)if(!table_mf[i].live){
    table_mf[i].live=1;table_mf[i].size=size;memcpy(table_mf[i].bits,bits,size);metafiles++;return 0x100+i;}assert(0);return 0;}
static uint32_t W32API m_get(uint32_t h,uint32_t cap,void *out){struct metafile *m=mf(h);if(out){assert(cap>=m->size);memcpy(out,m->bits,m->size);}return m->size;}
static int W32API m_delete(uint32_t h){mf(h)->live=0;assert(metafiles);metafiles--;return 1;}
static uintptr_t clip[1024];
static uint32_t clip_sequence;
static uint32_t W32API c_sequence(void){return clip_sequence;}
static int W32API c_empty(void){for(unsigned i=0;i<1024;i++)if(clip[i]){if(i!=2 && i!=9 && i!=0x82 && !(i>=0x200 && i<0x300)){if(i==3 || i==0x83){struct native *b=(void *)clip[i];uint32_t m;memcpy(&m,b->data+12,4);m_delete(m);}n_free((HANDLE)clip[i]);}clip[i]=0;}clip_sequence++;return 1;}
static HANDLE W32API c_set(unsigned f,HANDLE h){assert(f<1024);clip[f]=(uintptr_t)h;clip_sequence++;return h?h:(HANDLE)1;}
static HANDLE W32API c_get(unsigned f){return (HANDLE)(f<1024?clip[f]:0);}
static uint32_t played;
static int W32API m_play(uint32_t dc,uint32_t h){struct metafile *m=mf(h);assert(dc==0x5150);played=m->size;return 1;}
static uint32_t W32API m_close(uint32_t dc){assert(dc==0x5150);uint8_t bits[18]={1,0,9,0,0,3,9,0,0,0,0,0,0,0,0,0,0,0};return m_set(18,bits);}
static unsigned enum_calls;
static uint32_t W32API current_object(uint32_t dc,unsigned kind){(void)dc;return kind;}
static uint32_t W32API select_object(uint32_t dc,uint32_t object){(void)dc;return object;}
static int W32API delete_object(uint32_t object){(void)object;return 1;}
static int invoke_words(void *o,uint32_t proc,uint16_t instance,const uint16_t *args,unsigned count,unsigned pascal,uint32_t *out){
    (void)o;(void)proc;(void)instance;(void)args;assert(count==8 && pascal);
    /* Bound an old-code infinite loop by failing at its first callback. */
    assert(++enum_calls<=1);*out=1;return 1;
}
static uintptr_t resolve(void *o,const char *module,const char *name){
    (void)o;(void)module;
    static const struct {const char *name;void *f;} table[]={{"GlobalAlloc",n_alloc},{"GlobalLock",n_lock},{"GlobalUnlock",n_unlock},
        {"GlobalSize",n_size},{"GlobalFree",n_free},{"PackDDElParam",pack},{"UnpackDDElParam",unpack},{"FreeDDElParam",free_param},
        {"GetWindowThreadProcessId",thread_process},{"GetCurrentProcessId",current_process},{"GlobalGetAtomNameA",atom_name},
        {"EmptyClipboard",c_empty},{"SetClipboardData",c_set},{"GetClipboardData",c_get},{"SetMetaFileBitsEx",m_set},
        {"GetClipboardSequenceNumber",c_sequence},
        {"GetMetaFileBitsEx",m_get},{"DeleteMetaFile",m_delete},{"PlayMetaFile",m_play},{"CloseMetaFile",m_close},
        {"GetCurrentObject",current_object},{"SelectObject",select_object},{"DeleteObject",delete_object}};
    for(unsigned i=0;i<sizeof table/sizeof *table;i++)if(!strcmp(name,table[i].name))return (uintptr_t)table[i].f;
    return 0;
}
static uint16_t window(uintptr_t native){uint16_t g;assert(w16ui_handle16(&ui,W16UI_WINDOW,native,&g));if(native==0x1000 || native==0x1100)ui.handles[g].win16=1;return g;}
enum {LOCAL=0x1000,LOCAL2=0x1100,REMOTE=0x9000,ITEM=0xc123};
/* 16-bit window LOCAL posts msg with lParam to target; returns the native call. */
static struct w16ui_call post16(uintptr_t target,unsigned msg,uint32_t lparam,int ok){
    struct w16ui_message m={window(target),(uint16_t)msg,window(LOCAL),lparam};
    struct w16ui_call a={(HWND)target,msg,0,0};
    int converted=w16ui_dde32(&ui,&m,&a,1);
    if(!converted)fprintf(stderr,"post16 msg=%x target=%lx error=%u reason=%s\n",msg,(unsigned long)target,ui.error,ui.reason?ui.reason:"");
    assert(converted);
    w16ui_dde_posted(&ui,&a,ok);return a;
}
/* A native message for 16-bit window LOCAL from sender, consumed by GetMessage. */
/* The same from any 16-bit window of this host. */
static struct w16ui_call post16_from(uintptr_t sender,uintptr_t target,unsigned msg,uint32_t lparam){
    struct w16ui_message m={window(target),(uint16_t)msg,window(sender),lparam};
    struct w16ui_call a={(HWND)target,msg,0,0};
    assert(w16ui_dde32(&ui,&m,&a,1));w16ui_dde_posted(&ui,&a,1);return a;
}
static uint32_t get16(uintptr_t sender,unsigned msg,intptr_t lparam,uintptr_t receiver){
    struct w16ui_call a={(HWND)receiver,msg,sender,lparam};struct w16ui_message m;
    assert(w16ui_dde16(&ui,&a,&m));assert(m.message==msg);
    w16ui_dde_dequeue(&ui,&a);return m.lparam;
}
static uint16_t data_block(uint16_t flags,const char *text){uint8_t b[32]={0};b[0]=(uint8_t)flags;b[1]=(uint8_t)(flags>>8);b[2]=1;strcpy((char *)b+4,text);return guest_new(b,sizeof b);}
static uintptr_t native_data(uint16_t flags,const char *text){uint8_t b[32]={0};b[0]=(uint8_t)flags;b[1]=(uint8_t)(flags>>8);b[2]=1;strcpy((char *)b+4,text);return native_new(b,sizeof b);}
static void dde(void){
    unsigned g0=guest_live,n0=native_live;
    /* 1. DATA fAckReq|fRelease to a native receiver, positive ACK: the
     * receiver owns the copy, the bridge frees the 16-bit original. */
    uint16_t g=data_block(0xa000,"woof");
    struct w16ui_call a=post16(REMOTE,0x3e5,g|(uint32_t)ITEM<<16,1);
    uintptr_t lo,hi;unpack(0x3e5,a.lparam,&lo,&hi);assert(hi==ITEM && n_size((HANDLE)lo)==32 && !memcmp(n_lock((HANDLE)lo),guest[guest_index(g)].data,32));
    free_param(0x3e5,a.lparam);
    assert(guest_index(g)>=0);
    assert(get16(REMOTE,0x3e4,pack(0x3e4,0x8000,ITEM),LOCAL)==(0x8000u|(uint32_t)ITEM<<16));
    assert(guest_index(g)<0 && native_live==n0+1);n_free((HANDLE)lo);   /* the receiver's free */
    /* 2. The same DATA, negative ACK: the copy is freed, the sender keeps its block. */
    g=data_block(0xa000,"woof");a=post16(REMOTE,0x3e5,g|(uint32_t)ITEM<<16,1);free_param(0x3e5,a.lparam);
    (void)get16(REMOTE,0x3e4,pack(0x3e4,0,ITEM),LOCAL);
    assert(guest_index(g)>=0 && native_live==n0);uint32_t r[1]={g},o;kernel(0,17,r,&o);
    /* 3. DATA fRelease without fAckReq: owned by the receiver once posted. */
    g=data_block(0x2000,"bark");a=post16(REMOTE,0x3e5,g|(uint32_t)ITEM<<16,1);unpack(0x3e5,a.lparam,&lo,&hi);free_param(0x3e5,a.lparam);
    assert(guest_index(g)<0 && native_live==n0+1);n_free((HANDLE)lo);
    /* 4. A failed post frees the copy and the packed lParam. */
    g=data_block(0xa000,"lost");unsigned p0=pairs;a=post16(REMOTE,0x3e5,g|(uint32_t)ITEM<<16,0);
    assert(pairs==p0 && native_live==n0 && guest_index(g)>=0);r[0]=g;kernel(0,17,r,&o);
    /* 5. A native DATA to a 16-bit window, positive ACK from 16-bit: the
     * guest copy stays with the 16-bit receiver, the native original is freed. */
    uintptr_t n=native_data(0xa000,"hello");
    uint32_t lp=get16(REMOTE,0x3e5,pack(0x3e5,n,ITEM),LOCAL);uint16_t copy=(uint16_t)lp;
    assert((lp>>16)==ITEM && guest_index(copy)>=0 && !memcmp(guest[guest_index(copy)].data+4,"hello",6));
    struct w16ui_message m={window(REMOTE),0x3e4,window(LOCAL),0x8000|(uint32_t)ITEM<<16};
    a=(struct w16ui_call){(HWND)REMOTE,0x3e4,0,0};assert(w16ui_dde32(&ui,&m,&a,1));w16ui_dde_posted(&ui,&a,1);free_param(0x3e4,a.lparam);
    assert(native_live==n0 && guest_index(copy)>=0);r[0]=copy;kernel(0,17,r,&o);
    /* 6. A native ADVISE refused by 16-bit: the guest copy is freed, the native stays. */
    n=native_data(0x8000,"");lp=get16(REMOTE,0x3e2,pack(0x3e2,n,ITEM),LOCAL);copy=(uint16_t)lp;
    m=(struct w16ui_message){window(REMOTE),0x3e4,window(LOCAL),(uint32_t)ITEM<<16};
    a=(struct w16ui_call){(HWND)REMOTE,0x3e4,0,0};assert(w16ui_dde32(&ui,&m,&a,1));w16ui_dde_posted(&ui,&a,1);free_param(0x3e4,a.lparam);
    assert(guest_index(copy)<0 && native_live==n0+1);n_free((HANDLE)n);
    /* 7. EXECUTE from a native client: the server's ACK carries the command
     * block back to the native handle and the guest copy is freed. */
    const char command[]="[ShowGroup(Ciuki,1)]";n=native_new(command,sizeof command);
    lp=get16(REMOTE,0x3e8,(intptr_t)n,LOCAL);copy=(uint16_t)(lp>>16);assert(!(lp&65535) && !strcmp((char *)guest[guest_index(copy)].data,command));
    m=(struct w16ui_message){window(REMOTE),0x3e4,window(LOCAL),0x8000|(uint32_t)copy<<16};
    a=(struct w16ui_call){(HWND)REMOTE,0x3e4,0,0};assert(w16ui_dde32(&ui,&m,&a,1));unpack(0x3e4,a.lparam,&lo,&hi);
    assert(lo==0x8000 && hi==n);w16ui_dde_posted(&ui,&a,1);free_param(0x3e4,a.lparam);
    assert(guest_index(copy)<0);n_free((HANDLE)n);
    /* 8. EXECUTE from a 16-bit client to a native server and its ACK. */
    g=guest_new(command,sizeof command);a=post16(REMOTE,0x3e8,(uint32_t)g<<16,1);n=(uintptr_t)a.lparam;
    assert(n_size((HANDLE)n)==sizeof command && native_live==n0+1);
    assert(get16(REMOTE,0x3e4,pack(0x3e4,0x8000,n),LOCAL)==(0x8000u|(uint32_t)g<<16));
    assert(native_live==n0 && guest_index(g)>=0);r[0]=g;kernel(0,17,r,&o);
    /* 9. DATA between two 16-bit windows of this host: the receiver gets the
     * sender's own block, the native copy is freed when it is consumed. */
    g=data_block(0xa000,"same");a=post16(LOCAL2,0x3e5,g|(uint32_t)ITEM<<16,1);
    assert(get16(LOCAL,0x3e5,a.lparam,LOCAL2)==(g|(uint32_t)ITEM<<16));assert(native_live==n0 && pairs==p0);
    r[0]=g;kernel(0,17,r,&o);
    /* 10. POKE without fRelease, positive ACK: the copy is freed. */
    g=data_block(0,"poke");a=post16(REMOTE,0x3e7,g|(uint32_t)ITEM<<16,1);free_param(0x3e7,a.lparam);
    (void)get16(REMOTE,0x3e4,pack(0x3e4,0x8000,ITEM),LOCAL);assert(native_live==n0 && guest_index(g)>=0);r[0]=g;kernel(0,17,r,&o);
    /* 11. A native DATA without fAckReq or fRelease leaves a guest copy that
     * the partner's TERMINATE frees. */
    n=native_data(0,"keep");copy=(uint16_t)get16(REMOTE,0x3e5,pack(0x3e5,n,ITEM),LOCAL);
    assert(guest_index(copy)>=0);(void)get16(REMOTE,0x3e1,0,LOCAL);assert(guest_index(copy)<0);n_free((HANDLE)n);
    /* 12. A 16-bit original freed by its owner takes its native copy along. */
    g=data_block(0,"temp");a=post16(REMOTE,0x3e5,g|(uint32_t)ITEM<<16,1);free_param(0x3e5,a.lparam);
    assert(native_live==n0+1);r[0]=g;kernel(0,17,r,&o);assert(native_live==n0);
    /* 13. REQUEST and UNADVISE map the windows only; an INITIATE ACK is unpacked. */
    m=(struct w16ui_message){window(REMOTE),0x3e6,window(LOCAL),1|(uint32_t)ITEM<<16};a=(struct w16ui_call){(HWND)REMOTE,0x3e6,0,0};
    assert(w16ui_dde32(&ui,&m,&a,1) && a.lparam==(LPARAM)(1|(uint32_t)ITEM<<16) && a.wparam==LOCAL);
    m.message=0x3e4;m.lparam=0xc001|0xc002u<<16;assert(w16ui_dde32(&ui,&m,&a,0) && a.lparam==(LPARAM)m.lparam);
    assert(get16(REMOTE,0x3e3,1|(intptr_t)ITEM<<16,LOCAL)==(1|(uint32_t)ITEM<<16));
    /* 14. Shutdown leaves no native copy behind. */
    g=data_block(0x8000,"late");a=post16(REMOTE,0x3e5,g|(uint32_t)ITEM<<16,1);free_param(0x3e5,a.lparam);
    w16ui_dde_shutdown(&ui);assert(native_live==n0);r[0]=g;kernel(0,17,r,&o);
    assert(guest_live==g0 && pairs==p0);
}
/* fx-hostfix round 2, the xfer16 hot link (tests/host/win16/apps/xfer16.c):
 * the 16-bit server LOCAL2 removes the 16-bit client's ADVISE and dispatches
 * it; DispatchMessage converts it to native again (a second copy) and the
 * window procedure thunk back to 16-bit. The procedure posts a positive ACK,
 * frees hOptions (Microsoft WM_DDE_ADVISE: "If the WM_DDE_ACK message is
 * positive, the application should delete the global memory object"), which
 * frees that copy, and posts the first hot-link DATA, whose copy the native
 * heap places at the freed copy's address. The end of the callback must not
 * take the DATA's copy for the ADVISE's: the client still receives the DATA,
 * and every block ends with the owner the DDE rules name. */
static unsigned transfer_count(void);
static void recycled_copy(void){
    unsigned g0=guest_live,n0=native_live,p0=pairs;
    uint8_t options[4]={0,0x80,1,0};                        /* DDEADVISE: fAckReq, CF_TEXT */
    uint16_t ho=guest_new(options,sizeof options);
    recycle=1;
    struct w16ui_call a=post16_from(LOCAL,LOCAL2,0x3e2,ho|(uint32_t)ITEM<<16);
    assert(get16(LOCAL,0x3e2,a.lparam,LOCAL2)==(ho|(uint32_t)ITEM<<16) && native_live==n0);
    struct w16ui_message m={window(LOCAL2),0x3e2,window(LOCAL),ho|(uint32_t)ITEM<<16},in;
    struct w16ui_call d={(HWND)LOCAL2,0x3e2,0,0};
    ui.dde_dispatch=1;assert(w16ui_dde32(&ui,&m,&d,0));ui.dde_dispatch=0;
    assert(w16ui_dde16(&ui,&d,&in) && in.lparam==(ho|(uint32_t)ITEM<<16));
    uint32_t bound=ui.dde_serial;                           /* callback.c: after the conversion */
    uintptr_t copy,hi;unpack(0x3e2,d.lparam,&copy,&hi);assert(native_live==n0+1);
    struct w16ui_call ack=post16_from(LOCAL2,LOCAL,0x3e4,0x8000|(uint32_t)ITEM<<16);
    uint32_t r[1]={ho},o;kernel(0,17,r,&o);assert(native_live==n0);
    uint16_t hot=data_block(0xa000,"hot");                  /* fAckReq|fRelease */
    struct w16ui_call data=post16_from(LOCAL2,LOCAL,0x3e5,hot|(uint32_t)ITEM<<16);
    uintptr_t lo;unpack(0x3e5,data.lparam,&lo,&hi);assert(lo==copy && native_live==n0+1);   /* the address came back */
    /* Before fx-hostfix round 2 this retired the DATA's transfer and freed its
     * copy; the client's GetMessage below then read the freed block (ASan). */
    w16ui_dde_finish(&ui,&d,bound);
    assert(get16(LOCAL2,0x3e4,ack.lparam,LOCAL)==(0x8000|(uint32_t)ITEM<<16));
    assert(get16(LOCAL2,0x3e5,data.lparam,LOCAL)==(hot|(uint32_t)ITEM<<16) && native_live==n0);
    struct w16ui_call back=post16_from(LOCAL,LOCAL2,0x3e4,0x8000|(uint32_t)ITEM<<16);
    r[0]=hot;kernel(0,17,r,&o);                             /* the client's release */
    (void)get16(LOCAL,0x3e4,back.lparam,LOCAL2);
    recycle=0;if(recycled){ASAN_UNPOISON_MEMORY_REGION(recycled,sizeof *recycled);free(recycled);recycled=0;}
    assert(guest_live==g0 && native_live==n0 && pairs==p0 && transfer_count()==0);
}
static void drop(void){
    unsigned n0=native_live,g0=guest_live;
    /* DROPFILES: pFiles 20, pt (10,-20), fNC 0, fWide 0, two names. */
    uint8_t files[20+20]={20,0,0,0,10,0,0,0,0xec,0xff,0xff,0xff,0,0,0,0,0,0,0,0};
    memcpy(files+20,"C:\\A.TXT\0C:\\BB.TXT\0\0",20);
    uintptr_t n=native_new(files,sizeof files);
    struct w16ui_call a={(HWND)LOCAL,0x233,n,0};struct w16ui_message m;
    assert(w16ui_dde16(&ui,&a,&m) && m.message==0x233 && !m.lparam);
    int i=guest_index((uint16_t)m.wparam);assert(i>=0);
    /* DROPFILESTRUCT16: wSize 8, POINT16 (10,-20), fInNonClientArea 0. */
    static const uint8_t expect[8]={8,0,10,0,0xec,0xff,0,0};
    assert(guest[i].size==8+20 && !memcmp(guest[i].data,expect,8) && !memcmp(guest[i].data+8,"C:\\A.TXT\0C:\\BB.TXT\0\0",20));
    w16ui_dde_dequeue(&ui,&a);assert(native_live==n0);
    /* SHELL.11 DragQueryFile, 13 DragQueryPoint, 12 DragFinish. */
    uint16_t buffer=guest_new("\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0",16);
    struct w16ui_scope s;const struct w16ui_message empty={0};uintptr_t out;
    struct w16ui_export e={.module="SHELL",.ordinal=11};
    uint32_t args[4]={m.wparam,0xffff,0,0};
    assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==2);w16ui_cancel(&ui,&s);
    args[1]=1;assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==9);w16ui_cancel(&ui,&s);
    args[2]=(uint32_t)buffer<<16;args[3]=5;
    assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==4);w16ui_cancel(&ui,&s);
    assert(!memcmp(guest[guest_index(buffer)].data,"C:\\B\0",5));
    args[3]=0x8000;assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==9);w16ui_cancel(&ui,&s);
    assert(!strcmp((char *)guest[guest_index(buffer)].data,"C:\\BB.TXT"));
    args[1]=2;assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==0);w16ui_cancel(&ui,&s);
    e.ordinal=13;args[1]=(uint32_t)buffer<<16;
    assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==1);w16ui_cancel(&ui,&s);
    assert(!memcmp(guest[guest_index(buffer)].data,"\x0a\x00\xec\xff",4));
    /* WM_DROPFILES from 16-bit code converts back to DROPFILES. */
    struct w16ui_message m16={window(LOCAL),0x233,m.wparam,0};struct w16ui_call back={(HWND)LOCAL,0x233,0,0};
    assert(w16ui_dde32(&ui,&m16,&back,1));
    struct native *b=(void *)back.wparam;
    assert(b->size==40 && b->data[0]==20 && b->data[4]==10 && b->data[8]==0xec && b->data[11]==0xff && !b->data[12] && !b->data[16]);
    assert(!memcmp(b->data+20,"C:\\A.TXT\0C:\\BB.TXT\0\0",20));
    w16ui_dde_posted(&ui,&back,1);
    e.ordinal=12;args[0]=m.wparam;assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out));w16ui_cancel(&ui,&s);
    assert(native_live==n0);   /* the 16-bit original took its native copy along */
    /* A wide list (fWide 1) narrows to the ANSI 16-bit list. */
    uint8_t wide[20+12]={20,0,0,0,1,0,0,0,2,0,0,0,1,0,0,0,1,0,0,0,'D',0,':',0,'X',0,0,0,0,0,0,0};
    n=native_new(wide,sizeof wide);a=(struct w16ui_call){(HWND)LOCAL,0x233,n,0};
    assert(w16ui_dde16(&ui,&a,&m));i=guest_index((uint16_t)m.wparam);
    assert(guest[i].size==8+5 && guest[i].data[6]==1 && !memcmp(guest[i].data+8,"D:X\0",5));
    w16ui_dde_dequeue(&ui,&a);uint32_t r[1]={m.wparam},o;kernel(0,17,r,&o);r[0]=buffer;kernel(0,17,r,&o);
    wide[20]=0xac;wide[21]=0x20; /* #23: euro is representable as CP1252 80h. */
    n=native_new(wide,sizeof wide);a=(struct w16ui_call){(HWND)LOCAL,0x233,n,0};
    assert(w16ui_dde16(&ui,&a,&m));i=guest_index((uint16_t)m.wparam);
    assert(guest[i].data[8]==0x80);w16ui_dde_dequeue(&ui,&a);r[0]=m.wparam;kernel(0,17,r,&o);
    assert(native_live==n0 && guest_live==g0);
}
static void clipboard_metafile(void){
    unsigned n0=native_live,g0=guest_live;
    struct w16ui_scope s;const struct w16ui_message empty={0};uintptr_t out;
    struct w16ui_export e={.module="USER",.ordinal=141};
    uint16_t text=guest_new("Ciuki\0",6);uint32_t args[4]={1,text};
    assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==text);w16ui_cancel(&ui,&s);
    assert(n_size((HANDLE)clip[1])==6 && !memcmp(n_lock((HANDLE)clip[1]),"Ciuki",6));
    /* #9: exiting task 1 must not recycle clipboard-owned selectors. */
    assert(!guest[guest_index(text)].owner);
    e.ordinal=142;assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==text);w16ui_cancel(&ui,&s);
    /* A private format passes the value through; CF_BITMAP maps the handle. */
    e.ordinal=141;args[0]=0x201;args[1]=0x1234;
    assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==0x1234 && clip[0x201]==0x1234);w16ui_cancel(&ui,&s);
    uint16_t bitmap;assert(w16ui_handle16(&ui,W16UI_GDI,0x7777,&bitmap));args[0]=2;args[1]=bitmap;
    assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && clip[2]==0x7777);w16ui_cancel(&ui,&s);
    e.ordinal=142;assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==bitmap);w16ui_cancel(&ui,&s);
    e.ordinal=141;args[0]=0x82;
    assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && clip[0x82]==0x7777);w16ui_cancel(&ui,&s);
    uint16_t opaque=guest_new("opaque",7);args[0]=0x300;args[1]=opaque;
    assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out));w16ui_cancel(&ui,&s);
    assert(n_size((HANDLE)clip[0x300])==7 && !memcmp(n_lock((HANDLE)clip[0x300]),"opaque",7));
    /* CF_METAFILEPICT: METAFILEPICT16 {mm 8, xExt 100, yExt -50, hMF} ->
     * METAFILEPICT {LONG mm, xExt, yExt; HMETAFILE}. */
    static const uint8_t bits[18]={1,0,9,0,0,3,9,0,0,0,0,0,0,0,0,0,0,0};
    uint16_t hmf=guest_new(bits,18);uint8_t pict16[8]={8,0,100,0,0xce,0xff,(uint8_t)hmf,(uint8_t)(hmf>>8)};
    uint16_t pict=guest_new(pict16,8);e.ordinal=141;args[0]=3;args[1]=pict;
    assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==pict);w16ui_cancel(&ui,&s);
    struct native *p=(void *)clip[3];int32_t mm,x,y;memcpy(&mm,p->data,4);memcpy(&x,p->data+4,4);memcpy(&y,p->data+8,4);
    assert(p->size==16 && mm==8 && x==100 && y==-50);uint32_t native_mf;memcpy(&native_mf,p->data+12,4);
    assert(!guest[guest_index(pict)].owner && !guest[guest_index(hmf)].owner);
    assert(m_get(native_mf,18,0)==18 && metafiles==1);
    /* The same data comes back as the same 16-bit block. */
    e.ordinal=142;assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==pict);w16ui_cancel(&ui,&s);
    /* Native METAFILEPICT data becomes METAFILEPICT16 with a bits block. */
    uint8_t native_pict[16]={1,0,0,0,30,0,0,0,40,0,0,0};uint32_t other=m_set(18,bits);memcpy(native_pict+12,&other,4);
    clip[0x83]=native_new(native_pict,16);args[0]=0x83;
    assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out);w16ui_cancel(&ui,&s);
    int i=guest_index((uint16_t)out);assert(i>=0 && guest[i].size==8 && guest[i].data[0]==1 && guest[i].data[2]==30 && guest[i].data[4]==40);
    uint16_t inner=(uint16_t)(guest[i].data[6]|guest[i].data[7]<<8);assert(guest_index(inner)>=0 && !memcmp(guest[guest_index(inner)].data,bits,18));
    /* EmptyClipboard frees the 16-bit blocks the clipboard owns. */
    e.ordinal=139;assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==1);w16ui_cancel(&ui,&s);
    assert(guest_index(text)<0 && guest_index(pict)<0 && guest_index(hmf)<0 && guest_index(inner)<0);
    assert(native_live==n0 && guest_live==g0 && metafiles==0);
    /* GDI metafiles: PlayMetaFile plays the 16-bit block; CloseMetaFile
     * returns the bits in a new 16-bit block; validity and bit trades. */
    uint16_t dc;assert(w16ui_handle16(&ui,W16UI_DC,0x5150,&dc));hmf=guest_new(bits,18);
    e=(struct w16ui_export){.module="GDI",.ordinal=123};args[0]=dc;args[1]=hmf;played=0;
    assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==1 && played==18 && !metafiles);w16ui_cancel(&ui,&s);
    e.ordinal=410;args[0]=hmf;assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==1);w16ui_cancel(&ui,&s);
    e.ordinal=159;assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==hmf);w16ui_cancel(&ui,&s);
    guest[guest_index(hmf)].data[5]=1;e.ordinal=196;
    assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==0);w16ui_cancel(&ui,&s);
    e.ordinal=127;assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out==1);w16ui_cancel(&ui,&s);
    e.ordinal=126;args[0]=dc;assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,args,&s,&out) && out);w16ui_cancel(&ui,&s);
    i=guest_index((uint16_t)out);assert(i>=0 && guest[i].size==18 && !metafiles);
    uintptr_t gone;assert(!w16ui_handle32(&ui,W16UI_DC,dc,&gone));   /* the metafile DC is closed */
    uint32_t r[1]={(uint16_t)out},o;kernel(0,17,r,&o);
    assert(native_live==n0 && guest_live==g0);
}
static unsigned transfer_count(void){unsigned n=0;for(unsigned i=0;i<W16UI_TRANSFERS;i++)n+=ui.transfers[i].live!=0;return n;}
static void ownership_review(void){
    unsigned n0=native_live,g0=guest_live;uintptr_t first,second,item;uint32_t r[1],out;
    /* #7: the first receiver's ACK cannot free the second receiver's copy. */
    uint16_t g=data_block(0x8000,"shared");
    struct w16ui_call a=post16(REMOTE,0x3e5,g|(uint32_t)ITEM<<16,1);
    unpack(a.message,a.lparam,&first,&item);free_param(a.message,a.lparam);
    a=post16(REMOTE+1,0x3e5,g|(uint32_t)ITEM<<16,1);
    unpack(a.message,a.lparam,&second,&item);free_param(a.message,a.lparam);
    assert(first!=second && native_live==n0+2 && transfer_count()==2);
    get16(REMOTE,0x3e4,pack(0x3e4,0x8000,ITEM),LOCAL);
    assert(native_live==n0+1 && !strcmp((char *)n_lock((HANDLE)second)+4,"shared"));
    get16(REMOTE+1,0x3e4,pack(0x3e4,0x8000,ITEM),LOCAL);
    r[0]=g;kernel(0,17,r,&out);assert(native_live==n0 && !transfer_count());
    uintptr_t shared=native_data(0x8000,"native shared");
    uint16_t one=(uint16_t)get16(REMOTE,0x3e5,pack(0x3e5,shared,ITEM),LOCAL);
    uint16_t two=(uint16_t)get16(REMOTE,0x3e5,pack(0x3e5,shared,ITEM),LOCAL2);
    assert(one!=two);
    a=post16(REMOTE,0x3e4,0x8000|(uint32_t)ITEM<<16,1);free_param(a.message,a.lparam);
    assert(guest_index(one)<0 && guest_index(two)>=0);
    struct w16ui_message other_ack={window(REMOTE),0x3e4,window(LOCAL2),0x8000|(uint32_t)ITEM<<16};
    a=(struct w16ui_call){(HWND)REMOTE,0x3e4,0,0};assert(w16ui_dde32(&ui,&other_ack,&a,1));
    w16ui_dde_posted(&ui,&a,1);free_param(a.message,a.lparam);
    assert(guest_index(two)<0 && !transfer_count());n_free((HANDLE)shared);
    /* #8: same-process native receivers get ownership immediately too.
     * Repeated handle reuse must neither fill the ledger nor double free. */
    for(unsigned i=0;i<W16UI_TRANSFERS+2;i++) {
        g=data_block(0x2000,"local native");a=post16(0x1200,0x3e5,g|(uint32_t)ITEM<<16,1);
        unpack(a.message,a.lparam,&first,&item);free_param(a.message,a.lparam);
        assert(guest_index(g)<0 && !transfer_count());n_free((HANDLE)first);
    }
    /* #11: receiving code may free ADVISE options before posting its ACK. */
    uintptr_t original=native_data(0,"options");g=(uint16_t)get16(REMOTE,0x3e2,pack(0x3e2,original,ITEM),LOCAL);
    r[0]=g;kernel(0,17,r,&out);assert(transfer_count()==1 && native_live==n0+1);
    a=post16(REMOTE,0x3e4,0x8000|(uint32_t)ITEM<<16,1);free_param(a.message,a.lparam);
    assert(!transfer_count() && native_live==n0);
    /* #12: a failed PackDDElParam rolls back the newly allocated copy. */
    g=data_block(0xa000,"pack failure");pack_fail=1;
    struct w16ui_message m={window(REMOTE),0x3e5,window(LOCAL),g|(uint32_t)ITEM<<16};
    a=(struct w16ui_call){(HWND)REMOTE,0x3e5,0,0};assert(!w16ui_dde32(&ui,&m,&a,1));pack_fail=0;
    assert(!transfer_count() && native_live==n0 && guest_index(g)>=0);r[0]=g;kernel(0,17,r,&out);
    /* Queue admission can fail after conversion; every rejection rolls back. */
    g=data_block(0xa000,"queue failure");m=(struct w16ui_message){window(REMOTE),0x3e5,window(LOCAL),g|(uint32_t)ITEM<<16};
    ui.ops.post_allowed=queue_full;
    for(unsigned i=0;i<W16UI_TRANSFERS+2;i++) {
        assert(w16ui_send(&ui,&m,0,1,&out) && !out && ui.error==1816);
        assert(!transfer_count() && native_live==n0 && !pairs);
    }
    ui.ops.post_allowed=0;r[0]=g;kernel(0,17,r,&out);
    /* #13: both failed and successful outbound drops retire their ledger. */
    const uint8_t drop[11]={8,0,0,0,0,0,0,0,'x',0,0};
    for(int success=0;success<=1;success++) {
        g=guest_new(drop,sizeof drop);m=(struct w16ui_message){window(REMOTE),0x233,g,0};
        a=(struct w16ui_call){(HWND)REMOTE,0x233,0,0};assert(w16ui_dde32(&ui,&m,&a,1));
        w16ui_dde_posted(&ui,&a,success);assert(!transfer_count());
        if(success){assert(guest_index(g)<0);n_free((HANDLE)a.wparam);}
        else {assert(guest_index(g)>=0);r[0]=g;kernel(0,17,r,&out);}
    }
    assert(native_live==n0 && guest_live==g0);
}
static void clipboard_generation(void){
    unsigned n0=native_live,g0=guest_live;const struct w16ui_message empty={0};struct w16ui_scope s;uintptr_t out;
    struct w16ui_export e={.module="USER",.ordinal=142};uint32_t a[2]={1,0};
    clip[1]=native_new("old",4);clip_sequence++;
    assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,a,&s,&out));w16ui_cancel(&ui,&s);
    assert(!strcmp((char *)guest[guest_index((uint16_t)out)].data,"old"));
    /* Reuse precisely the same native handle in a new external generation. */
    memcpy(n_lock((HANDLE)clip[1]),"new",4);clip_sequence++;
    assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,a,&s,&out));w16ui_cancel(&ui,&s);
    assert(!strcmp((char *)guest[guest_index((uint16_t)out)].data,"new"));
    for(unsigned i=0;i<34;i++) {
        c_empty();a[0]=0x300+i;clip[a[0]]=native_new("generation",11);clip_sequence++;
        assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,a,&s,&out));w16ui_cancel(&ui,&s);
        assert(guest_live==g0+1);
    }
    e.ordinal=139;assert(w16ui_begin(&ui,&s,&empty,0,0) && w16ui_transfer_export(&ui,&e,a,&s,&out));w16ui_cancel(&ui,&s);
    assert(native_live==n0 && guest_live==g0);
}
static void dde_graphics(void){
    unsigned n0=native_live,g0=guest_live;uintptr_t out,item;uint32_t r[1],ignored;
    uint16_t bitmap;assert(w16ui_handle16(&ui,W16UI_GDI,0x7777,&bitmap));
    for(unsigned format=2;format<=9;format+=7) {
        uint8_t b[8]={0,0x80,(uint8_t)format,0,(uint8_t)bitmap,(uint8_t)(bitmap>>8),'x','y'};
        uint16_t g=guest_new(b,sizeof b);
        struct w16ui_call a=post16(REMOTE,0x3e5,g|(uint32_t)ITEM<<16,1);
        unpack(a.message,a.lparam,&out,&item);free_param(a.message,a.lparam);
        struct native *block=(void *)out;uintptr_t mapped=0;memcpy(&mapped,block->data+4,sizeof mapped);
        assert(mapped==0x7777 && block->size==6+sizeof mapped && !memcmp(block->data+4+sizeof mapped,"xy",2));
        get16(REMOTE,0x3e4,pack(0x3e4,0x8000,ITEM),LOCAL);r[0]=g;kernel(0,17,r,&ignored);
        uint8_t native[4+sizeof(uintptr_t)+2]={0,0x80,(uint8_t)format,0};mapped=0x7777;
        memcpy(native+4,&mapped,sizeof mapped);memcpy(native+4+sizeof mapped,"ab",2);out=native_new(native,sizeof native);
        g=(uint16_t)get16(REMOTE,0x3e7,pack(0x3e7,out,ITEM),LOCAL);
        int i=guest_index(g);assert(guest[i].size==8 && guest[i].data[4]==(uint8_t)bitmap && guest[i].data[5]==(uint8_t)(bitmap>>8) && !memcmp(guest[i].data+6,"ab",2));
        a=post16(REMOTE,0x3e4,0x8000|(uint32_t)ITEM<<16,1);free_param(a.message,a.lparam);n_free((HANDLE)out);
    }
    static const uint8_t bits[18]={1,0,9,0,0,3,9,0};
    for(unsigned accept=0;accept<=1;accept++) {
        uint16_t mf16=guest_new(bits,sizeof bits);uint8_t pict[8]={8,0,100,0,0xce,0xff,(uint8_t)mf16,(uint8_t)(mf16>>8)};
        uint16_t hpict=guest_new(pict,sizeof pict);uint8_t b[6]={0,0xa0,3,0,(uint8_t)hpict,(uint8_t)(hpict>>8)};
        uint16_t g=guest_new(b,sizeof b);
        post16(REMOTE,0x3e5,g|(uint32_t)ITEM<<16,0);
        assert(!metafiles && native_live==n0 && guest_index(g)>=0 && guest_index(hpict)>=0 && guest_index(mf16)>=0);
        struct w16ui_call a=post16(REMOTE,0x3e5,g|(uint32_t)ITEM<<16,1);
        unpack(a.message,a.lparam,&out,&item);free_param(a.message,a.lparam);
        uintptr_t native_pict=0;memcpy(&native_pict,((struct native *)out)->data+4,sizeof native_pict);
        struct native *p=(void *)native_pict;uint32_t native_mf;memcpy(&native_mf,p->data+12,4);
        int32_t extent;memcpy(&extent,p->data+8,4);assert(p->size==16 && extent==-50 && mf(native_mf)->size==18 && metafiles==1);
        get16(REMOTE,0x3e4,pack(0x3e4,accept?0x8000:0,ITEM),LOCAL);
        if(accept) { /* The native receiver owns all three converted resources. */
            assert(guest_index(g)<0 && guest_index(hpict)<0 && guest_index(mf16)<0 && metafiles==1);
            m_delete(native_mf);n_free((HANDLE)native_pict);n_free((HANDLE)out);
        } else {
            assert(!metafiles && native_live==n0 && guest_index(g)>=0);
            r[0]=mf16;kernel(0,17,r,&ignored);r[0]=hpict;kernel(0,17,r,&ignored);r[0]=g;kernel(0,17,r,&ignored);
        }
        /* Native METAFILEPICT -> guest, including the free-before-ACK order. */
        uint32_t m=m_set(18,bits);uint8_t np[16]={8,0,0,0,100,0,0,0,0xce,0xff,0xff,0xff};memcpy(np+12,&m,4);
        native_pict=native_new(np,sizeof np);uint8_t nb[4+sizeof(uintptr_t)]={0,0xa0,3,0};memcpy(nb+4,&native_pict,sizeof native_pict);
        out=native_new(nb,sizeof nb);g=(uint16_t)get16(REMOTE,0x3e5,pack(0x3e5,out,ITEM),LOCAL);
        int i=guest_index(g);hpict=(uint16_t)(guest[i].data[4]|guest[i].data[5]<<8);i=guest_index(hpict);
        assert(guest[i].size==8 && guest[i].data[4]==0xce && guest[i].data[5]==0xff);
        mf16=(uint16_t)(guest[i].data[6]|guest[i].data[7]<<8);assert(guest_index(mf16)>=0);
        if(accept){r[0]=mf16;kernel(0,17,r,&ignored);r[0]=hpict;kernel(0,17,r,&ignored);r[0]=g;kernel(0,17,r,&ignored);}
        a=post16(REMOTE,0x3e4,(accept?0x8000:0)|(uint32_t)ITEM<<16,1);free_param(a.message,a.lparam);
        if(!accept){assert(guest_index(g)<0 && guest_index(hpict)<0 && guest_index(mf16)<0);m_delete(m);n_free((HANDLE)native_pict);n_free((HANDLE)out);}
        assert(native_live==n0 && guest_live==g0 && !metafiles && !transfer_count());
    }
}
static void malformed_metafile(void){
    uint16_t dc;assert(w16ui_handle16(&ui,W16UI_DC,0x5150,&dc));
    struct w16ui_export e={.module="GDI",.ordinal=175};
    const uint32_t sizes[]={0x80000000u,4,2,3};
    for(unsigned i=0;i<4;i++) {
        uint8_t bits[24]={1,0,9,0,0,3,12,0,0,0};memcpy(bits+18,&sizes[i],4);
        uint16_t h=guest_new(bits,sizeof bits);uint32_t a[4]={dc,h,0x1234,0};
        struct w16ui_scope s;const struct w16ui_message empty={0};uintptr_t out;enum_calls=0;
        assert(w16ui_begin(&ui,&s,&empty,0,0));
        int ok=w16ui_transfer_export(&ui,&e,a,&s,&out);
        if(i<3)assert(!ok && ui.error==13 && !enum_calls);
        else assert(ok && out==1 && enum_calls==1);
        w16ui_cancel(&ui,&s);uint32_t r[1]={h},o;kernel(0,17,r,&o);
    }
}
int main(void){
    struct w16ui_ops ops={.read=read_guest,.write=write_guest,.allocate=allocate,.release=release,.resolve=resolve,
        .global_lock=global_lock,.global_unlock=global_unlock,.kernel=kernel,.invoke_words=invoke_words};
    w16ui_init(&ui,&ops,0,1);
    dde();recycled_copy();drop();clipboard_metafile();ownership_review();clipboard_generation();dde_graphics();malformed_metafile();
    assert(!scratch && !ui.depth);
    w16ui_shutdown(&ui);
    for(unsigned i=0;i<64;i++)if(guest[i].live)free(guest[i].data);
    puts("PASS Win16 transfers: DDE DATA/POKE/ADVISE/EXECUTE/ACK ownership, WM_DROPFILES, SHELL drag-drop, clipboard formats, metafiles");
    return 0;
}
