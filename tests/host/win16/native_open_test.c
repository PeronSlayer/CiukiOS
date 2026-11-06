/* Exercise the native opener and the production Windows 98 SearchPath. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <w32/shell.h>
#define entry ignored_host_entry
static void W32API ignored_host_entry(void) __attribute__((unused));
#include "../../../sdk/win16/host/main.c"
#undef entry
static const char *available="C:\\APPS\\FIXDLL.DLL";
static unsigned opens;
static unsigned releases;
static const char requested[]="FIXDLL";
uint32_t w32_strlen(const char *s){return (uint32_t)strlen(s);}
void *w32_copy(void *d,const void *s,uint32_t n){return memcpy(d,s,n);}
void *k32_alloc(uint32_t n){return calloc(1,n);}
void k32_free(void *p,uint32_t n){(void)n;free(p);}
DWORD W32API GetModuleFileNameA(HANDLE module,char *out,DWORD cap) {
    (void)module;assert(cap>40);strcpy(out,"C:\\WINDOWS\\SYSTEM\\WIN16HOST.EXE");return (DWORD)strlen(out);
}
DWORD W32API GetFullPathNameA(const char *name,DWORD cap,char *out,char **part) {
    char path[262];if(name[0] && name[1]==':')strcpy(path,name);else {strcpy(path,"C:\\CURRENT\\");strcat(path,name[0]=='.' && name[1]=='\\'?name+2:name);}
    assert(strlen(path)<cap);strcpy(out,path);*part=strrchr(out,'\\')+1;return (DWORD)strlen(out);
}
DWORD W32API GetFileAttributesA(const char *name){return same(name,available)?0:~0u;}
DWORD W32API GetSystemDirectoryA(char *out,DWORD cap){assert(cap>20);strcpy(out,"C:\\WINDOWS\\SYSTEM");return (DWORD)strlen(out);}
DWORD W32API GetWindowsDirectoryA(char *out,DWORD cap){assert(cap>20);strcpy(out,"C:\\WINDOWS");return (DWORD)strlen(out);}
DWORD W32API GetEnvironmentVariableA(const char *name,char *out,DWORD cap) {
    assert(!strcmp(name,"PATH"));const char *value="C:\\TOOLS;C:\\OTHER";unsigned n=(unsigned)strlen(value);
    if(cap<=n)return n+1;strcpy(out,value);return n;
}
void W32API SetLastError(DWORD error){(void)error;}
HANDLE W32API GetProcessHeap(void){return (HANDLE)1;}
void *W32API HeapAlloc(HANDLE heap,DWORD flags,DWORD n){(void)heap;(void)flags;return malloc(n);}
BOOL W32API HeapFree(HANDLE heap,DWORD flags,void *p){(void)heap;(void)flags;free(p);return 1;}
BOOL W32API VirtualFree(void *p,DWORD size,DWORD flags){(void)p;assert(!size && flags==0x8000);releases++;return 1;}
int32_t w32_ciuki_call(void *record,uint32_t bytes) {
    assert(bytes==sizeof(struct ciuki_w32_loader_args));struct ciuki_w32_loader_args *a=record;
    /* The wire address is 32-bit; the test's native stack is 64-bit. Both
     * the args and the opener's path are on this same stack mapping. */
    uintptr_t address=((uintptr_t)record&~(uintptr_t)UINT32_MAX)|a->path;
    if(!opens && a->path==(uint32_t)(uintptr_t)requested)return 126;
    assert(a->action==W32_LDR_OPEN);assert(same((const char *)address,available));
    a->address=0x400000+opens*0x10000;a->bytes=1234;opens++;return 0;
}
int main(void) {
    struct native_host *n=calloc(1,sizeof(*n));const uint8_t *bytes;uint32_t size;char path[W16_MODULE_PATH];
    strcpy(n->application,"C:\\APPS\\APP.EXE");
    assert(!open_image(n,requested,&bytes,&size,path,sizeof(path)));
    assert(!strcmp(path,available) && bytes==(const uint8_t *)0x400000 && size==1234 && opens==1);
    assert(!open_image(n,"fixdll.dll",&bytes,&size,path,sizeof(path)) && opens==1);
    available="C:\\WINDOWS\\SYSTEM\\SYSDLL.DLL";assert(!open_image(n,"SYSDLL",&bytes,&size,path,sizeof(path)));
    assert(!strcmp(path,available));
    available="C:\\TOOLS\\PATHDLL.DLL";assert(!open_image(n,"PATHDLL",&bytes,&size,path,sizeof(path)));
    assert(!strcmp(path,available));
    available="D:\\INSTALL\\CUSTOM.NE";assert(!open_image(n,available,&bytes,&size,path,sizeof(path)));
    assert(!strcmp(path,available));
    assert(open_image(n,"MISSING",&bytes,&size,path,sizeof(path))==126);
    assert(opens==4);
    /* Completed tasks must not exhaust the immutable-snapshot cache. Keep
     * a live loader reference to the first image while recycling the rest. */
    n->host.loader.modules[0].state=W16_MOD_READY;n->host.loader.modules[0].bytes=n->files[0].bytes;
    char more[64];
    for(unsigned i=0;i<W16_MODULES_MAX+8;i++) {
        snprintf(more,sizeof(more),"D:\\INSTALL\\D%u.DLL",i);available=more;
        assert(!open_image(n,more,&bytes,&size,path,sizeof(path)));
    }
    assert(releases==W16_MODULES_MAX-1 && n->file_count==13);
    assert(n->files[0].bytes==n->host.loader.modules[0].bytes);
    free(n);puts("PASS native DLL search, extension, resolved-path cache and explicit paths");return 0;
}
