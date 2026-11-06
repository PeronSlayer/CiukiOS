/* Production shell Save and kernel32 CloseHandle joined to the real kernel
 * through a copied-record transport. Open/write and unused load endpoints
 * adapt host pointers without truncating them to the 32-bit wire format.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/shell.h>
#include <assert.h>
#include <stdlib.h>
#include <string.h>
void w32_diag(const char *a,const char *b,const char *c) { (void)a;(void)b;(void)c;assert(0); }
static struct w32_peb peb={.ProcessHeap=(void *)1};
static struct w32_teb teb={.ProcessEnvironmentBlock=&peb};
_Thread_local struct w32_teb *w32_model_teb=&teb;
extern uint32_t close_save_open(void);
extern uint32_t close_save_write(uint32_t,const void *,uint32_t);
extern int32_t close_save_dispatch(void *,uint32_t);
int32_t w32_ciuki_call(void *p,uint32_t n) { return close_save_dispatch(p,n); }
ULONG W32API RtlNtStatusToDosError(NTSTATUS s) { assert(!s); return 0; }
NTSTATUS W32API RtlEnterCriticalSection(RTL_CRITICAL_SECTION *s) { (void)s;return 0; }
NTSTATUS W32API RtlLeaveCriticalSection(RTL_CRITICAL_SECTION *s) { (void)s;return 0; }
void *W32API RtlCreateHeap(ULONG f,void *p,uint32_t a,uint32_t b,void *c,void *d)
{ (void)f;(void)p;(void)a;(void)b;(void)c;(void)d;assert(0);return 0; }
void *W32API RtlAllocateHeap(void *h,ULONG flags,uint32_t n) { (void)h;assert(flags==8);return calloc(1,n); }
BOOLEAN W32API RtlFreeHeap(void *h,ULONG flags,void *p) { (void)h;assert(!flags);free(p);return 1; }
HANDLE W32API CreateFileA(const char *path,DWORD access,DWORD share,SECURITY_ATTRIBUTES *sa,DWORD disposition,DWORD flags,HANDLE template)
{ assert(!strcmp(path,"C:\\shortcut.lnk") && access==0x40000000u && !share && !sa && disposition==2 && flags==128 && !template);return (HANDLE)(uintptr_t)close_save_open(); }
BOOL W32API WriteFile(HANDLE h,const void *p,DWORD n,DWORD *done,OVERLAPPED *overlapped)
{ assert(!overlapped);*done=close_save_write((uint32_t)(uintptr_t)h,p,n);return 1; }
BOOL W32API DeleteFileA(const char *path) { assert(!strcmp(path,"C:\\shortcut.lnk"));SetLastError(5);return 0; }
/* Unused load/resolve and fallback class endpoints, retained by COM vtables. */
BOOL W32API ReadFile(HANDLE h,void *p,DWORD n,DWORD *done,OVERLAPPED *overlapped)
{ (void)h;(void)p;(void)n;(void)done;(void)overlapped;assert(0);return 0; }
DWORD W32API GetFileSize(HANDLE h,DWORD *high) { (void)h;(void)high;assert(0);return 0; }
DWORD W32API GetFileAttributesA(const char *p) { (void)p;assert(0);return 0; }
HANDLE W32API GetModuleHandleA(const char *p) { (void)p;assert(0);return 0; }
void *W32API GetProcAddress(HANDLE h,const char *p) { (void)h;(void)p;assert(0);return 0; }
/* fx-bc-w32b: Save records the target identity when the target opens; the
 * fixture target is absent (a CIUKLNK3 record). The link repair search and
 * Browse dialog below are never reached by Save. */
HANDLE W32API CreateFileW(const WCHAR *p,DWORD a,DWORD s,SECURITY_ATTRIBUTES *sa,DWORD d,DWORD f,HANDLE t)
{
    static const WCHAR target[]={'C',':','\\','f','i','x','t','u','r','e','.','e','x','e',0};
    (void)a;(void)s;(void)sa;(void)d;(void)f;(void)t;
    assert(!memcmp(p,target,sizeof(target)));SetLastError(2);return K32_INVALID;
}
DWORD W32API GetFileAttributesW(const WCHAR *p) { (void)p;assert(0);return 0; }
HANDLE W32API FindFirstFileW(const WCHAR *p,WIN32_FIND_DATAW *f) { (void)p;(void)f;assert(0);return 0; }
BOOL W32API FindNextFileW(HANDLE h,WIN32_FIND_DATAW *f) { (void)h;(void)f;assert(0);return 0; }
BOOL W32API FindClose(HANDLE h) { (void)h;assert(0);return 0; }
DWORD W32API GetDriveTypeA(const char *p) { (void)p;assert(0);return 0; }
DWORD W32API GetTickCount(void) { assert(0);return 0; }
BOOL W32API GetFileInformationByHandle(HANDLE h,BY_HANDLE_FILE_INFORMATION *f) { (void)h;(void)f;assert(0);return 0; }
HANDLE W32API LoadLibraryExA(const char *p,HANDLE f,DWORD x) { (void)p;(void)f;(void)x;assert(0);return 0; }
BOOL W32API FreeLibrary(HANDLE h) { (void)h;assert(0);return 0; }
struct link;
struct interface { const void *const *vt;struct link *owner; };
struct factory { const void *const *vt;ULONG refs; };
#define METHOD(p,n,type) ((type)((p)->vt[n]))
static SHELL_GUID guid(DWORD a) { return (SHELL_GUID){.a=a,.d={0xc0,0,0,0,0,0,0,0x46}}; }
void close_save_shell(uint32_t expected)
{
    SHELL_GUID cls=guid(0x21401),factory_id=guid(1),link_id=guid(0x214ee),persist_id=guid(0x10b);
    struct factory *factory=0;struct interface *link=0,*persist=0;
    assert(!DllGetClassObject(&cls,&factory_id,(void **)&factory));
    assert(!METHOD(factory,3,HRESULT(*)(struct factory *,void *,const SHELL_GUID *,void **))(factory,0,&link_id,(void **)&link));
    assert(!METHOD(link,20,HRESULT(*)(struct interface *,const char *))(link,"C:\\fixture.exe"));
    assert(!METHOD(link,0,HRESULT(*)(struct interface *,const SHELL_GUID *,void **))(link,&persist_id,(void **)&persist));
    WCHAR name[]={'C',':','\\','s','h','o','r','t','c','u','t','.','l','n','k',0};
    HRESULT result=METHOD(persist,6,HRESULT(*)(struct interface *,const WCHAR *,BOOL))(persist,name,1);
    assert((uint32_t)result==(expected ? 0x80070000u|expected : 0));
    assert(METHOD(persist,4,HRESULT(*)(struct interface *))(persist)==(expected?0:1)); /* IsDirty */
    if (expected) assert(GetLastError()==expected); /* cleanup must preserve I/O error */
    METHOD(persist,2,ULONG(*)(struct interface *))(persist);METHOD(link,2,ULONG(*)(struct interface *))(link);METHOD(factory,2,ULONG(*)(struct factory *))(factory);
}
