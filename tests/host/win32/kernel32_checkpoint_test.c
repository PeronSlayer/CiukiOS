/* R19: invoke the production API bodies, not trace_checkpoint.h directly.
 * Removing any of their checkpoint call sites must fail this fixture. */
#include <w32/kernel32.h>
#include <w32/shims.h>
#include <assert.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "../../../sdk/win32/ntdll/module_trace.h"
_Thread_local struct w32_teb *w32_model_teb;
static struct w32_teb teb;
static struct ciuki_w32_compat compat;
static unsigned calls, operations;
static int resident_heap;
static const char *expected;
static DWORD scalar;
static void *heap_result;
static DWORD heap_error;
static const char *lookup_name;
static char *released_name;
static unsigned lookup_flags;
static ULONG lookup_status;
static jmp_buf exited;
struct startup_a {
  DWORD size; char *reserved,*desktop,*title;
  DWORD x,y,width,height,chars_x,chars_y,fill,flags;
  uint16_t show,reserved_bytes;uint8_t *reserved2;HANDLE input,output,error;
};
struct process_info { HANDLE process,thread;DWORD pid,tid; };
extern BOOL W32API CreateProcessA(const char *,char *,SECURITY_ATTRIBUTES *,SECURITY_ATTRIBUTES *,BOOL,DWORD,void *,const char *,struct startup_a *,void *);
extern BOOL W32API CreateProcessW(const WCHAR *,WCHAR *,SECURITY_ATTRIBUTES *,SECURITY_ATTRIBUTES *,BOOL,DWORD,void *,const WCHAR *,struct startup_a *,void *);
extern BOOL W32API FreeLibrary(HANDLE);
extern void W32API ExitProcess(DWORD);
const struct ciuki_w32_compat *w32_shim_current(void){return &compat;}
/* fx-gtamenu: HeapAlloc's boundary also needs ntdll's open window. */
int w32_trace_active(void){return 1;}
static void boundary(void) {
  assert(calls==!!(compat.mask&W32_SHIM_BIT(W32_SH_SECDRV)));
  assert(GetLastError()==123);operations++;
}
int32_t w32_ciuki_call(void *record,uint32_t bytes){
  struct ciuki_w32_header *header=record;
  if(header->operation==W32_PROCESS) {
    struct ciuki_w32_spawn_args *a=record;assert(bytes==sizeof(*a));boundary();
    a->pid=42;a->tid=43;a->process_handle=44;a->thread_handle=45;return 0;
  }
  struct ciuki_w32_diagnostic *a=record;struct ciuki_w32_trace r;
  assert(header->operation==W32_DIAGNOSTIC&&bytes==sizeof(*a)&&a->kind==CIUKI_W32_DIAG_TRACE);
  memcpy(&r,a->payload,sizeof(r));
  if(!strcmp(expected,"HeapAlloc")){
    assert(resident_heap);
    assert(r.event==CIUKI_W32_TRACE_LEAVE&&!r.id&&operations==1);
    assert(!strcmp(r.module,"kernel32.dll")&&!strcmp(r.symbol,expected));
    assert(r.value[0]==0x10000&&r.value[1]==0&&r.value[2]==scalar&&r.value[4]==7);
    assert(r.value[7]==(DWORD)(uintptr_t)heap_result&&!r.value[8]);
    assert(r.value[9]==heap_error&&r.value[12]==1&&!r.value[13]);
    calls++;SetLastError(999);return 0;
  }
  assert(r.event==CIUKI_W32_TRACE_ENTER&&!r.id);
  assert(!strcmp(r.module,"kernel32.dll")&&r.value[4]==1&&r.value[9]==123&&r.value[13]==1);
  assert(!strcmp(r.symbol,expected)&&r.value[0]==scalar&&!operations);
  calls++;SetLastError(999);return 0;
}
void w32_model_observe_resident(void *record,uint32_t bytes,uint32_t kind){
  assert(kind==CIUKI_W32_DIAG_TRACE&&!resident_heap);
  resident_heap=1;w32_ciuki_call(record,bytes);resident_heap=0;
}
void *W32API RtlAllocateHeap(void *heap,ULONG flags,uint32_t bytes){
  assert(heap==(void *)(uintptr_t)0x10000&&!flags&&bytes==scalar&&!calls&&!operations);
  operations++;SetLastError(heap_error);return heap_result;
}
NTSTATUS W32API LdrUnloadDll(void *module){assert(module==(void *)(uintptr_t)0x10000000);boundary();return 0;}
void W32API CiukiProcessExit(ULONG code){assert(code==scalar);boundary();}
W32_NORETURN void w32_terminate(uint32_t code){assert(code==scalar);longjmp(exited,1);}
ULONG W32API RtlNtStatusToDosError(NTSTATUS status){assert(!status||status==STATUS_DLL_NOT_FOUND);return status?126:0;}
extern HANDLE W32API GetModuleHandleA(const char *);
void W32API RtlInitUnicodeString(UNICODE_STRING *u,const WCHAR *s){
  unsigned n=0;while(s[n])n++;u->Buffer=(WCHAR *)s;u->Length=n*2;u->MaximumLength=(n+1)*2;
}
NTSTATUS W32API LdrGetDllHandle(const WCHAR *path,ULONG *flags,UNICODE_STRING *name,void **base){
  assert(!path&&!flags&&!calls&&GetLastError()==123);
  assert(!!name==!!lookup_name);operations++;
  if(released_name){free(released_name);released_name=0;}
  *base=lookup_status?0:(void *)(uintptr_t)0x70000000;
  return lookup_status;
}
void w32_diag(const char *event,const char *name,const char *detail){
  assert(!strcmp(expected,"GetModuleHandleA")&&!strcmp(event,"module-handle"));
  assert(!strcmp(name,lookup_flags&3?"-":lookup_flags&4?"xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx":
                       lookup_flags&8?"has_space.dll":"provider.dll"));
  char want[64];
  ULONG error=lookup_flags&2?122:lookup_status?126:0;
  snprintf(want,sizeof(want),"a:%08x:%08x:%08x:%08x:%08x",(ULONG)(uintptr_t)lookup_name,
           error?0:0x70000000,error,error?error:123,lookup_flags);
  assert(!strcmp(detail,want)&&operations==!(lookup_flags&2));calls++;SetLastError(999);
}
char *W32API GetEnvironmentStringsA(void){static char env[2];return env;}
BOOL W32API FreeEnvironmentStringsA(char *env){(void)env;return 1;}
int w32_copy_string(char *out,uint32_t cap,const char *in){if(strlen(in)>=cap)return 0;strcpy(out,in);return 1;}
static void *allocate(void *ctx,uint32_t n){(void)ctx;return calloc(1,n);}
static void release(void *ctx,void *p,uint32_t n){(void)ctx;(void)n;free(p);}
const struct w32_services *w32_get_services(void){static const struct w32_services s={.alloc=allocate,.free=release};return &s;}
static void run(const char *which,int shim) {
  compat.mask=shim?W32_SHIM_BIT(W32_SH_SECDRV):W32_SHIM_BIT(W32_SH_VERSION);
  calls=operations=0;SetLastError(123);
  if(!strncmp(which,"module-",7)){
    expected="GetModuleHandleA";lookup_name="C:\\private\\provider.dll";lookup_flags=0;lookup_status=0;
    char long_name[100];memset(long_name,'x',sizeof(long_name)-1);long_name[sizeof(long_name)-1]=0;
    char too_long[300];memset(too_long,'x',sizeof(too_long)-1);too_long[sizeof(too_long)-1]=0;
    if(!strcmp(which,"module-null")){lookup_name=0;lookup_flags=1;}
    else if(!strcmp(which,"module-miss"))lookup_status=STATUS_DLL_NOT_FOUND;
    else if(!strcmp(which,"module-long")){lookup_name=long_name;lookup_flags=4;}
    else if(!strcmp(which,"module-escaped")){lookup_name="has space.dll";lookup_flags=8;}
    else if(!strcmp(which,"module-invalid")){lookup_name=too_long;lookup_flags=2;}
    else if(!strcmp(which,"module-bounded")){
      char bounded[64];memset(bounded,'x',sizeof(bounded));lookup_name=bounded;lookup_flags=4;operations=1;
      w32_module_trace(1,bounded,sizeof(bounded),K32_PTR(bounded),(void *)(uintptr_t)0x70000000,0,0);
      assert(calls==(unsigned)shim&&GetLastError()==123);
      return;
    }else if(!strcmp(which,"module-released")){
      released_name=malloc(64);assert(released_name);strcpy(released_name,lookup_name);lookup_name=released_name;
    }else assert(!strcmp(which,"module-ok"));
    assert(GetModuleHandleA(lookup_name)==(lookup_status||(lookup_flags&2)?0:(void *)(uintptr_t)0x70000000));
    assert(operations==!(lookup_flags&2)&&calls==(unsigned)shim&&GetLastError()==(lookup_flags&2?122:lookup_status?126:123));
    return;
  } else if(!strcmp(which,"heap-ok")||!strcmp(which,"heap-fail")){
    expected="HeapAlloc";int failed=!strcmp(which,"heap-fail");
    scalar=failed?0x6f8756d0:32;heap_error=failed?8:123;
    heap_result=failed?0:(void *)(uintptr_t)0x20000;
    assert(HeapAlloc((void *)(uintptr_t)0x10000,0,scalar)==heap_result);
    assert(operations==1&&calls==(unsigned)shim&&GetLastError()==heap_error);
    return;
  } else if(!strcmp(which,"unload")){
    expected="FreeLibrary";scalar=0x10000000;assert(FreeLibrary((void *)(uintptr_t)scalar));
  } else if(!strcmp(which,"create-a")||!strcmp(which,"create-w")){
    expected="CreateProcessA";scalar=0x30;
    struct startup_a startup={.size=sizeof(startup)};struct process_info info={0};
    char env[2]={0};
    if(!strcmp(which,"create-a"))assert(CreateProcessA("fixture.exe",0,0,0,0,scalar,env,0,&startup,&info));
    else {WCHAR name[]={'f','i','x','t','u','r','e','.','e','x','e',0};
      assert(CreateProcessW(name,0,0,0,0,scalar,env,0,&startup,&info));}
    assert(info.pid==42&&info.process==(void *)(uintptr_t)44);
  } else {
    assert(!strcmp(which,"exit"));expected="ExitProcess";scalar=0xfeedface;
    if(!setjmp(exited))ExitProcess(scalar);
  }
  assert(operations==1&&calls==(unsigned)shim&&GetLastError()==123);
}
int main(int argc,char **argv){
  w32_model_teb=&teb;
  assert(argc==2);run(argv[1],0);run(argv[1],1);
  printf("PASS R19 production API checkpoint: %s\n",argv[1]);
}
