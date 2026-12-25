/* Production kernel32 heap boundaries: results, ordering and LastError.
 * fx-gtamenu: a SECDRV process whose protection-trace window is not open
 * (before BEGIN, after END or the graphics handover) makes no heap
 * boundary system call at all.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/kernel32.h>
#include <w32/shims.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
_Thread_local struct w32_teb *w32_model_teb;
static struct w32_teb teb;
static struct ciuki_w32_compat compat;
static unsigned seen, operated, fail, window;
static char api;
const struct ciuki_w32_compat *w32_shim_current(void) { return &compat; }
/* ntdll protect_trace.c: 1 only while the window is open. */
int w32_trace_active(void) { return (int)window; }
ULONG W32API RtlNtStatusToDosError(NTSTATUS s) { return s ? 87 : 0; }
int32_t w32_ciuki_call(void *p,uint32_t n) { (void)p;(void)n;assert(!"ordinary syscall used by heap observer");return -1; }
void w32_model_observe_resident(void *p,uint32_t bytes,uint32_t kind) {
    struct ciuki_w32_diagnostic *a=p;
    struct ciuki_w32_trace trace;
    assert(bytes==sizeof(*a)&&kind==CIUKI_W32_DIAG_TRACE&&a->kind==kind);
    assert(a->header.operation==W32_DIAGNOSTIC);
    memcpy(&trace,a->payload,sizeof(trace));
    uint32_t *v=trace.value;
    int before=!seen&&(api=='F'||api=='R');
    const char *name=api=='A'?"HeapAlloc":api=='F'?"HeapFree":api=='S'?"HeapSize":"HeapReAlloc";
    assert(!trace.id&&!strcmp(trace.module,"kernel32.dll")&&!strcmp(trace.symbol,name));
    assert(trace.event==(before?CIUKI_W32_TRACE_ENTER:CIUKI_W32_TRACE_LEAVE));
    assert(v[0]==0x10000&&!v[1]&&v[4]==(api=='R'?15u:7u)&&v[10]&&v[11]==0x30000);
    assert(v[12]==1&&v[13]==(unsigned)before);
    if(before)assert(!operated&&!v[7]&&v[9]==123);
    else assert(operated&&v[9]==(fail?8u:123u));
    if(api=='A')assert(v[2]==(fail?0x6f8756d0u:32u)&&!v[3]&&v[7]==(fail?0u:0x20000u));
    if(api=='F')assert(v[2]==(fail?0u:0x20000u)&&!v[3]&&v[7]==(!before&&!fail));
    if(api=='R')assert(v[3]==64&&v[2]==0x20000&&v[7]==(before||fail?0u:0x21000u));
    if(api=='S')assert(!v[3]&&v[2]==0x20000&&v[7]==(fail?~0u:32u));
    seen++;SetLastError(999);
}
static void operation(void) {
    assert(GetLastError()==123);
    assert(seen==((compat.mask&&window&&(api=='R'||api=='F'))?1u:0u));
    operated++;SetLastError(fail?8:123);
}
void *W32API RtlAllocateHeap(void *h,ULONG f,uint32_t n) {
    assert(h==(void *)0x10000&&!f&&n==(fail?0x6f8756d0u:32u));operation();return fail?0:(void *)0x20000;
}
BOOLEAN W32API RtlFreeHeap(void *h,ULONG f,void *p) {
    assert(h==(void *)0x10000&&!f&&p==(fail?0:(void *)0x20000));operation();return !fail;
}
void *W32API RtlReAllocateHeap(void *h,ULONG f,void *p,uint32_t n) {
    assert(h==(void *)0x10000&&!f&&p==(void *)0x20000&&n==64);operation();return fail?0:(void *)0x21000;
}
uint32_t W32API RtlSizeHeap(void *h,ULONG f,const void *p) {
    assert(h==(void *)0x10000&&!f&&p==(void *)0x20000);operation();return fail?~0u:32;
}
int main(void) {
    w32_model_teb=&teb;teb.ProcessEnvironmentBlock=(void *)0x30000;
    /* enabled: 0 no SECDRV, 1 SECDRV with the window open, 2 SECDRV after
     * the window closed (fx-gtamenu: GTA III ran its whole menu there). */
    for(unsigned enabled=0;enabled<3;enabled++)for(fail=0;fail<2;fail++) {
        compat.mask=enabled?W32_SHIM_BIT(W32_SH_SECDRV):0;
        window=enabled==1;
        const char apis[]="AFRS";
        for(unsigned i=0;i<4;i++) {
            api=apis[i];seen=operated=0;SetLastError(123);
            if(api=='A')assert(HeapAlloc((void *)0x10000,0,fail?0x6f8756d0:32)==(fail?0:(void *)0x20000));
            if(api=='F')assert(HeapFree((void *)0x10000,0,fail?0:(void *)0x20000)==!fail);
            if(api=='R')assert(HeapReAlloc((void *)0x10000,0,(void *)0x20000,64)==(fail?0:(void *)0x21000));
            if(api=='S')assert(HeapSize((void *)0x10000,0,(void *)0x20000)==(fail?~0u:32));
            assert(operated==1&&seen==(enabled==1?(api=='F'||api=='R'?2u:1u):0u));
            assert(GetLastError()==(fail?8u:123u));
        }
    }
    puts("PASS heap boundaries: results, caller, pre-free/realloc ordering, errors, null, disabled, closed window");
}
