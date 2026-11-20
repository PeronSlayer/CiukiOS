/* PE replay boundary only. Production COM and DIB code run unchanged.
 * No display, window, thread or file emulation is claimed by these stubs.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/gdi32.h>
#include <w32/ntdll.h>
#include <w32/services.h>
#include <w32/ui_language.h>
static DWORD allocations,bytes;
static void *allocate(void *context,DWORD n) {
  (void)context;
  void *p=RtlAllocateHeap(NtCurrentTeb()->ProcessEnvironmentBlock->ProcessHeap,0,n);
  if (p) { allocations++; bytes+=n; }
  return p;
}
static void release(void *context,void *p,DWORD n) {
  (void)context;
  RtlFreeHeap(NtCurrentTeb()->ProcessEnvironmentBlock->ProcessHeap,0,p);
  allocations--; bytes-=n;
}
static DWORD tid(void *context) { (void)context; return 1; }
static void wait_word(void *context,volatile DWORD *p,DWORD n) { (void)context;(void)p;(void)n; }
static void wake_word(void *context,volatile DWORD *p) { (void)context;(void)p; }
static const struct w32_services services={.alloc=allocate,.free=release,.thread_id=tid,.wait_word=wait_word,.wake_word=wake_word};
const struct w32_services *w32_get_services(void) { return &services; }
DWORD dd8_pe_allocations(void) { return allocations; }
DWORD dd8_pe_bytes(void) { return bytes; }
int w32_stricmp(const char *a,const char *b) {
  while (*a && *b) {
    unsigned x=(uint8_t)*a++,y=(uint8_t)*b++;
    if (x>='a' && x<='z') x-=32;
    if (y>='a' && y<='z') y-=32;
    if (x!=y) return x<y?-1:1;
  }
  return (uint8_t)*a-(uint8_t)*b;
}
void *W32API MapViewOfFile(void *h,DWORD a,DWORD hi,DWORD offset,DWORD n) { (void)a;(void)hi;(void)n;return (uint8_t *)h+offset; }
BOOL W32API UnmapViewOfFile(const void *p) { (void)p;return 1; }
void *W32API CreateFileA(const char *n,DWORD a,DWORD s,void *sa,DWORD c,DWORD f,void *t) { (void)n;(void)a;(void)s;(void)sa;(void)c;(void)f;(void)t;return (void *)-1; }
BOOL W32API ReadFile(void *h,void *d,DWORD n,DWORD *got,void *o) { (void)h;(void)d;(void)n;(void)got;(void)o;return 0; }
BOOL W32API WriteFile(void *h,const void *d,DWORD n,DWORD *got,void *o) { (void)h;(void)d;(void)n;(void)got;(void)o;return 0; }
DWORD W32API GetFileSize(void *h,DWORD *hi) { (void)h;(void)hi;return 0xffffffff; }
DWORD W32API SetFilePointer(void *h,LONG at,LONG *hi,DWORD how) { (void)h;(void)at;(void)hi;(void)how;return 0xffffffff; }
BOOL W32API CloseHandle(void *h) { (void)h;return 1; }
BOOL W32API CopyFileA(const char *a,const char *b,BOOL f) { (void)a;(void)b;(void)f;return 0; }
BOOL W32API DeleteFileA(const char *a) { (void)a;return 0; }
void *W32API LoadLibraryA(const char *a) { (void)a;return 0; }
void *W32API GetModuleHandleA(const char *a) { (void)a;return 0; }
void *W32API GetProcAddress(void *m,const char *a) { (void)m;(void)a;return 0; }
/* fx-gap61 w32r4: gdi32 CreateDIBPatternBrush locks its packed-DIB global (KERNEL32). */
void *W32API GlobalLock(void *h) { return h; }
BOOL W32API GlobalUnlock(void *h) { (void)h;return 1; }
/* fx-bc-pr gdi32 printing (printing.c submission time, printprops.c driver
 * module release) imports these from KERNEL32; the replay prints nothing. */
void W32API GetSystemTime(void *t) { uint8_t *p=t;for(int i=0;i<16;i++)p[i]=0; }
BOOL W32API FreeLibrary(void *m) { (void)m;return 1; }
DWORD w32r_gate(DWORD n,DWORD a,DWORD b,DWORD c) { (void)n;(void)a;(void)b;(void)c;return (DWORD)-38; }
void W32API SetLastError(DWORD n) { (void)n; }
DWORD W32API GetLastError(void) { return 2; }
DWORD W32API GetCurrentProcessId(void) { return 1; }
DWORD W32API GetTickCount(void) { return 1; }
/* The standalone PE's boundary reports the same Win9x convention as the
 * default personality; production GetRandomRgn now queries it explicitly. */
/* fx-hlmenu: gdi32 imports the process heap functions since fx-hlplay
 * round 2 (its private object heap); this replay has no kernel32. No heap:
 * gdi32 keeps the services allocator, whose allocations the replay counts. */
void *W32API HeapCreate(DWORD f,DWORD i,DWORD m) { (void)f;(void)i;(void)m;return 0; }
BOOL W32API HeapDestroy(void *h) { (void)h;return 0; }
void *W32API HeapAlloc(void *h,DWORD f,DWORD n) { (void)h;(void)f;(void)n;return 0; }
BOOL W32API HeapFree(void *h,DWORD f,void *p) { (void)h;(void)f;(void)p;return 0; }
DWORD W32API GetVersion(void) { return 0xc0000000u | (2222u << 16) | 0x0a04u; }
BOOL W32API CreateDirectoryA(const char *p,void *s) { (void)p;(void)s;return 0; }
BOOL W32API RemoveDirectoryA(const char *p) { (void)p;return 0; }
BOOL W32API MoveFileA(const char *a,const char *b) { (void)a;(void)b;return 0; }
DWORD W32API GetFullPathNameA(const char *s,DWORD n,char *p,char **f) { (void)s;(void)n;(void)p;(void)f;return 0; }
BOOL W32API FlushFileBuffers(void *h) { (void)h;return 0; }
/* fx-l10n: gdi32's own texts (printer prompts) ask kernel32 for the UI
 * language (w32/ui_language.h); the replay EXE answers English (US). */
uint16_t W32API GetUserDefaultUILanguage(void) { return 0x0409; }
