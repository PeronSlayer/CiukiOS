/* Exact adapters included by the pinned Wine WSH build. SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>
typedef uint16_t WCHAR;
typedef int32_t HRESULT;
typedef int32_t LONG;
typedef uintptr_t HKEY;
#define HKEY_CURRENT_USER 0x80000001u
#define HKEY_LOCAL_MACHINE 0x80000002u
#define HKEY_CLASSES_ROOT 0x80000000u
#define HKEY_USERS 0x80000003u
#define HKEY_CURRENT_CONFIG 0x80000005u
#define S_OK 0
#define E_POINTER ((HRESULT)0x80004003u)
#define E_INVALIDARG ((HRESULT)0x80070057u)
#define E_OUTOFMEMORY ((HRESULT)0x8007000eu)
#define ERROR_SUCCESS 0
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_ACCESS_DENIED 5
#define KEY_SET_VALUE 2
#define HRESULT_FROM_WIN32(e) ((HRESULT)((e)?0x80070000u|((unsigned)(e)&65535u):0))
static WCHAR name[128],value[128];static unsigned deleted,closed,opened,freed;
static unsigned fail,unset;static HKEY root;
static size_t len(const WCHAR *s){size_t n=0;while(s[n])n++;return n;}
static void copy(WCHAR *out,const WCHAR *s){assert(len(s)<128);memcpy(out,s,(len(s)+1)*2);}
static int equal(const WCHAR *a,const WCHAR *b){return len(a)==len(b)&&!memcmp(a,b,len(a)*2);}
static int SetEnvironmentVariableW(const WCHAR *n,const WCHAR *v)
{copy(name,n);if(v)copy(value,v);unset=!v;return !fail;}
static unsigned GetLastError(void){return fail;}
static WCHAR block[]={'=','C',':','=','c',':','\\',0,'A','=','1',0,'B','=','2',0,0};
static WCHAR *GetEnvironmentStringsW(void){return fail?NULL:block;}
static int FreeEnvironmentStringsW(WCHAR *p){assert(p==block);freed++;return 1;}
static LONG RegOpenKeyExW(HKEY k,const WCHAR *p,unsigned reserved,unsigned rights,HKEY *out)
{assert(!reserved&&rights==KEY_SET_VALUE);root=k;copy(name,p);opened++;*out=42;return (LONG)fail;}
static LONG RegDeleteValueW(HKEY k,const WCHAR *n)
{assert(k==42||k==HKEY_CURRENT_USER);copy(value,n);deleted++;return (LONG)fail;}
static LONG RegDeleteKeyW(HKEY k,const WCHAR *p)
{root=k;copy(name,p);deleted++;return (LONG)fail;}
static LONG RegCloseKey(HKEY key){assert(key==42);closed++;return 0;}
#include "../../../sdk/win32/wsh_automation.inc"
int main(void)
{
    LONG count=-1;
    assert(ciuki_wsh_environment_count(NULL)==E_POINTER);
    assert(!ciuki_wsh_environment_count(&count)&&count==2&&freed==1);
    fail=8;count=-1;assert(ciuki_wsh_environment_count(&count)==(HRESULT)0x80070008u&&count==-1&&freed==1);fail=0;
    assert(!ciuki_wsh_environment_set(L"Key",L"woof")&&equal(name,L"Key")&&equal(value,L"woof")&&!unset);
    assert(!ciuki_wsh_environment_set(L"Key",NULL)&&unset);
    assert(ciuki_wsh_environment_set(NULL,L"x")==E_POINTER);
    assert(ciuki_wsh_environment_set(L"",L"x")==E_INVALIDARG);
    assert(ciuki_wsh_environment_set(L"A=B",L"x")==E_INVALIDARG);
    fail=87;assert(ciuki_wsh_environment_set(L"Key",L"x")==E_INVALIDARG);fail=0;
    assert(!ciuki_wsh_registry_remove(L"hkcu\\Software\\Fixture\\Value"));
    assert(root==HKEY_CURRENT_USER&&equal(name,L"Software\\Fixture")&&equal(value,L"Value")&&opened==1&&closed==1);
    assert(!ciuki_wsh_registry_remove(L"HKEY_LOCAL_MACHINE\\Software\\Fixture\\"));
    assert(root==HKEY_LOCAL_MACHINE&&equal(name,L"Software\\Fixture"));
    assert(!ciuki_wsh_registry_remove(L"HKCR\\Fixture\\"));assert(root==HKEY_CLASSES_ROOT);
    assert(!ciuki_wsh_registry_remove(L"HKU\\Fixture\\"));assert(root==HKEY_USERS);
    assert(!ciuki_wsh_registry_remove(L"HKCC\\Fixture\\"));assert(root==HKEY_CURRENT_CONFIG);
    assert(!ciuki_wsh_registry_remove(L"HKCU\\Value")&&equal(value,L"Value"));
    unsigned calls=deleted;
    assert(ciuki_wsh_registry_remove(NULL)==E_POINTER);
    assert(ciuki_wsh_registry_remove(L"HKCUevil\\Value")==(HRESULT)0x80070003u);
    assert(ciuki_wsh_registry_remove(L"HKCU\\")== (HRESULT)0x80070003u);
    assert(deleted==calls);
    fail=5;assert(ciuki_wsh_registry_remove(L"HKCU\\Software\\Value")== (HRESULT)0x80070005u);
    assert(closed==1&&deleted==calls);
    puts("PASS WSH Automation: process environment set/remove/count, registry roots/value/key/error semantics");
}
