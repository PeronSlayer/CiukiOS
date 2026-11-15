/* SPDX-License-Identifier: MIT
 * Execute an authored PE32 entry against production USER help.c on Linux i386.
 * File/path/transport seams are host-only. The shared production PE parser
 * validates the image; only its single declared WinHelpA import is bound.
 * No PE interpreter, callback substitute, QEMU or image build is involved. */
#include "../../../sdk/win32/user32/unicode.h"
#include "../../../sdk/pe/pe.h"
#include "../../../apps/desktop/help_request.h"
extern BOOL W32API WinHelpA(HWND,const char *,UINT,uintptr_t);
void *memset(void *data,int value,size_t n)
{ uint8_t *p=data; for (size_t i=0;i<n;i++) p[i]=(uint8_t)value; return data; }
int w32_strcmp(const char *a,const char *b)
{ while (*a && *a==*b) { a++; b++; } return (unsigned char)*a-(unsigned char)*b; }
uint32_t desk_get32(const uint8_t *p) { return pe_u32(p); }
void desk_put32(uint8_t *p,uint32_t n) { pe_put32(p,n); }
static DWORD last_error;
static unsigned calls;
static LONG syscall3(ULONG n,ULONG a,ULONG b,ULONG c)
{
    LONG result;
    __asm__ volatile("int $0x80":"=a"(result):"a"(n),"b"(a),"c"(b),"d"(c):"memory","cc");
    return result;
}
static void finish(unsigned status) __attribute__((noreturn));
static void finish(unsigned status)
{ syscall3(1,status,0,0); __builtin_trap(); }
static void require(int ok) { if (!ok) finish(1); }
void u32_lock(void) {}
void u32_unlock(int *unused) { (void)unused; }
BOOL u32_fail(DWORD error) { last_error=error; return 0; }
DWORD W32API GetLastError(void) { return last_error; }
struct u32_window *u32_window(HWND h) { (void)h; return 0; }
struct u32_window *u32_root(struct u32_window *w) { return w; }
int W32API GetDlgCtrlID(HWND h) { (void)h; return 0; }
HWND W32API FindWindowA(const char *klass,const char *title) { (void)klass;(void)title;return 0; }
BOOL W32API IsWindow(HWND window) { (void)window;return 0; }
void *u32_alloc(UINT bytes) { (void)bytes;return 0; }
void u32_text_free(const void *memory) { (void)memory; }
LRESULT W32API SendMessageTimeoutA(HWND window,UINT message,WPARAM wp,LPARAM lp,UINT flags,UINT timeout,uintptr_t *result)
{ (void)window;(void)message;(void)wp;(void)lp;(void)flags;(void)timeout;(void)result;return 0; }
/* fx-bc-acc1: HELP_CONTEXTMENU's menu; the authored PE requests HELP_CONTEXT only. */
HMENU W32API CreatePopupMenu(void) { return 0; }
BOOL W32API AppendMenuA(HMENU m,UINT f,uintptr_t id,const char *t) { (void)m; (void)f; (void)id; (void)t; return 0; }
BOOL W32API GetCursorPos(POINT *p) { (void)p; return 0; }
BOOL W32API TrackPopupMenu(HMENU m,UINT f,int x,int y,int r,HWND h,const RECT *rc) { (void)m; (void)f; (void)x; (void)y; (void)r; (void)h; (void)rc; return 0; }
BOOL W32API DestroyMenu(HMENU m) { (void)m; return 0; }
UINT u32_utf8(char *out,UINT capacity,const char *in)
{
    UINT n=w32_strlen(in); if (n>=capacity) return 0;
    w32_copy(out,in,n+1); return n;
}
static DWORD W32API full_path(const char *in,DWORD capacity,char *out,char **part)
{
    (void)part; UINT n=w32_strlen(in); if (n+3>capacity || in[0]!='/') return 0;
    out[0]='C'; out[1]=':'; w32_copy(out+2,in,n+1); return n+2;
}
static DWORD W32API attributes(const char *path) { return path[0]=='C' ? 0 : UINT32_MAX; }
void *u32_kernel(const char *name)
{
    return !w32_strcmp(name,"GetFullPathNameA") ? (void *)full_path :
           !w32_strcmp(name,"GetFileAttributesA") ? (void *)attributes : 0;
}
BOOL u32_wire(struct u32_window *w,UINT op,const void *data,UINT n,int fd)
{
    const uint8_t *bytes=data; struct desk_help_request request;
    require(!w && op==DESK_LAUNCH && fd==-1 && n>=4);
    unsigned length=desk_get32(bytes); require(length==n-4 && length<=160);
    char argument[161]; w32_copy(argument,bytes+4,length); argument[length]=0;
    require(desk_help_decode(argument,&request) && request.format==1 && request.command==1 && request.context==42);
    require(syscall3(4,1,(ULONG)(uintptr_t)argument,length)==(LONG)length);
    require(syscall3(4,1,(ULONG)(uintptr_t)"\n",1)==1); calls++; return 1;
}
/* This helper accepts only the compiler-authored fixture, with one import. */
static void bind_help(struct pe_image *p)
{
    const uint8_t *descriptor=pe_span(p,p->dirs[1].rva,40); require(descriptor!=0);
    const char *dll=pe_string(p,pe_u32(descriptor+12)); require(dll && !w32_strcmp(dll,"user32.dll"));
    uint32_t lookup=pe_u32(descriptor),iat=pe_u32(descriptor+16);
    const uint8_t *table=pe_span(p,lookup,8); require(table && !pe_u32(table+4));
    const char *name=pe_string(p,pe_u32(table)+2); require(name && !w32_strcmp(name,"WinHelpA"));
    uint8_t *slot=pe_span(p,iat,8); require(slot!=0);
    pe_put32(slot,(uint32_t)(uintptr_t)WinHelpA);
    for (unsigned i=20;i<40;i++) require(!descriptor[i]);
}
void help_start(ULONG *stack)
{
    require(stack[0]==2); char **argv=(char **)(stack+1);
    LONG fd=syscall3(5,(ULONG)(uintptr_t)argv[1],0,0); require(fd>=0);
    static uint8_t file[65536]; ULONG n=0;
    for (;;) {
        require(n<sizeof(file)); LONG got=syscall3(3,(ULONG)fd,(ULONG)(uintptr_t)(file+n),sizeof(file)-n);
        require(got>=0); if (!got) break; n+=(ULONG)got;
    }
    syscall3(6,(ULONG)fd,0,0);
    static struct pe_image p; struct pe_error error={0}; require(pe_parse(&p,file,n,&error,0));
    require(p.preferred==0x400000 && p.size<=65536);
    /* old_mmap's six arguments live in memory; no libc or TLS is needed. */
    ULONG mapping[]={p.preferred,p.size,7,0x32,(ULONG)-1,0};
    LONG mapped=syscall3(90,(ULONG)(uintptr_t)mapping,0,0); require((ULONG)mapped==p.preferred);
    require(pe_copy_image(&p,(void *)(uintptr_t)mapped)); bind_help(&p);
    BOOL (W32API *entry)(void)=(void *)(uintptr_t)(p.base+p.entry);
    require(entry() && calls==1);
    syscall3(91,(ULONG)mapped,p.size,0); finish(0);
}
