/* fx-bc: production HDROP queries, including malformed allocations.
 * SPDX-License-Identifier: MIT */
#include <w32/user32.h>
#include <w32/shell.h>
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
extern UINT W32API DragQueryFileA(HANDLE,UINT,char *,UINT);
extern UINT W32API DragQueryFileW(HANDLE,UINT,WCHAR *,UINT);
extern BOOL W32API DragQueryPoint(HANDLE,POINT *);
extern void W32API DragFinish(HANDLE);
static uint8_t *memory;static DWORD bytes;static unsigned locks,frees;
void *W32API GlobalLock(HANDLE h){if(h!=(HANDLE)1 || !memory)return NULL;locks++;return memory;}
BOOL W32API GlobalUnlock(HANDLE h){assert(h==(HANDLE)1 && locks);locks--;return 1;}
DWORD W32API GlobalSize(HANDLE h){return h==(HANDLE)1?bytes:0;}
HANDLE W32API GlobalFree(HANDLE h){assert(h==(HANDLE)1 && !locks);free(memory);memory=NULL;frees++;return 0;}
void *shell_alloc(DWORD n){return calloc(1,n?n:1);}
void shell_free(void *p){free(p);}
int shell_guid(const SHELL_GUID *g,DWORD a){(void)g;(void)a;return 0;}
HANDLE W32API GetProcessHeap(void){return (HANDLE)1;}
void *W32API HeapReAlloc(HANDLE h,DWORD flags,void *p,DWORD n){(void)h;(void)flags;return realloc(p,n);}
DWORD W32API HeapSize(HANDLE h,DWORD flags,const void *p){(void)h;(void)flags;(void)p;return ~0u;}
void W32API SetLastError(DWORD e){(void)e;}
void w32_diag(const char *a,const char *b,const char *c){(void)a;(void)b;(void)c;}
static void allocation(DWORD size,int wide)
{
    free(memory);bytes=size;memory=calloc(1,bytes);assert(memory);
    w32_put32(memory,20);w32_put32(memory+4,(DWORD)-12);w32_put32(memory+8,34);w32_put32(memory+16,(DWORD)wide);
}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);
    WCHAR input[]={'C',':','\\',0x4e2d,0xd83d,0xdc36,0,'D',':','\\','x',0,0};
    allocation(20+sizeof(input),1);memcpy(memory+20,input,sizeof(input));
    assert(DragQueryFileW((HANDLE)1,~0u,NULL,0)==2);
    assert(DragQueryFileA((HANDLE)1,~0u,NULL,0)==2);
    WCHAR out[32];char ansi[32];
    assert(DragQueryFileW((HANDLE)1,0,NULL,0)==6);
    assert(DragQueryFileW((HANDLE)1,0,out,32)==6 && !memcmp(out,input,14));
    assert(DragQueryFileW((HANDLE)1,0,out,4)==3 && !out[3]);
    assert(DragQueryFileW((HANDLE)1,0,out,1)==0 && !out[0]);
    out[0]=123;assert(!DragQueryFileW((HANDLE)1,0,out,0) && out[0]==123);
    assert(DragQueryFileW((HANDLE)1,1,out,32)==4 && out[0]=='D');
    assert(!DragQueryFileW((HANDLE)1,2,out,32));
    POINT pt={0};assert(DragQueryPoint((HANDLE)1,&pt) && pt.x==-12 && pt.y==34);
    w32_put32(memory+12,1);assert(!DragQueryPoint((HANDLE)1,&pt) && pt.x==-12);
    assert(!DragQueryPoint((HANDLE)1,NULL));
    /* Truncated list, odd wide offset and an unterminated second path. */
    bytes--;assert(!DragQueryFileW((HANDLE)1,0,out,32));bytes++;
    w32_put32(memory,21);assert(!DragQueryFileW((HANDLE)1,~0u,NULL,0));w32_put32(memory,20);
    memory[bytes-2]='!';assert(!DragQueryFileW((HANDLE)1,0,out,32));
    static const char narrow[]="C:\\caf\xe9.txt\0D:\\b\0";
    allocation(20+sizeof(narrow),0);memcpy(memory+20,narrow,sizeof(narrow));
    assert(DragQueryFileA((HANDLE)1,0,ansi,32)==11 && !strcmp(ansi,narrow));
    assert(DragQueryFileA((HANDLE)1,0,ansi,5)==4 && !strcmp(ansi,"C:\\c"));
    assert(DragQueryFileW((HANDLE)1,0,out,32)==11 && out[6]==0xe9 && !out[11]);
    assert(DragQueryFileA((HANDLE)1,1,NULL,0)==4);
    assert(!locks);DragFinish((HANDLE)1);assert(!memory && frees==1);
    allocation(24,1);assert(!DragQueryFileW((HANDLE)1,~0u,NULL,0));
    bytes=19;assert(!DragQueryFileA((HANDLE)1,0,NULL,0) && !DragQueryPoint((HANDLE)1,&pt));
    assert(!locks);DragFinish((HANDLE)1);
    puts("PASS fx-bc HDROP A/W: Unicode, count, truncation, point, malformed tails, bounds and lifetime");
    return 0;
}
