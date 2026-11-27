/* Production WSH options with deterministic registry failures. MIT */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
typedef uint16_t WCHAR;typedef int32_t LONG,HRESULT;typedef uint32_t DWORD;typedef int BOOL;
typedef void *HKEY;typedef uint8_t BYTE;
#ifndef CIUKI_WSH_WATCHDOG_HOST
#define CIUKI_WSH_OPTIONS_HOST
#endif
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#define TRUE 1
#define FALSE 0
#define VARIANT_TRUE -1
#define VARIANT_FALSE 0
#define S_OK 0
#define E_INVALIDARG ((HRESULT)0x80070057)
#define HKEY_CURRENT_USER ((HKEY)1)
#define KEY_QUERY_VALUE 1
#define KEY_SET_VALUE 2
#define REG_DWORD 4
static int wshInteractive=VARIANT_TRUE;
static size_t wcslen(const WCHAR *s){size_t n=0;while(s[n])n++;return n;}
static int wcsicmp(const WCHAR *a,const WCHAR *b){for(;;a++,b++){unsigned x=*a,y=*b;if(x>='A'&&x<='Z')x+=32;if(y>='A'&&y<='Z')y+=32;if(x!=y||!x)return (int)x-(int)y;}}
static LONG InterlockedExchange(LONG *p,LONG v){LONG old=*p;*p=v;return old;}
static unsigned fail,closed;static DWORD values[]={5,0,1},types[]={4,4,4};
static LONG RegOpenKeyExW(HKEY root,const WCHAR *name,DWORD zero,DWORD access,HKEY *key)
{assert(root==HKEY_CURRENT_USER&&name&&zero==0&&access==1);*key=(HKEY)2;return fail?5:0;}
static unsigned which(const WCHAR *name){return name[0]=='T'?0:name[0]=='I'?1:2;}
static LONG RegQueryValueExW(HKEY key,const WCHAR *name,void *zero,DWORD *type,BYTE *data,DWORD *bytes)
{assert(key==(HKEY)2&&!zero&&*bytes==4);unsigned i=which(name);*type=types[i];memcpy(data,&values[i],4);return 0;}
static LONG RegCreateKeyExW(HKEY root,const WCHAR *name,DWORD z,WCHAR *cls,DWORD opt,DWORD access,void *security,HKEY *key,DWORD *disposition)
{assert(root==HKEY_CURRENT_USER&&name&&!z&&!cls&&!opt&&access==2&&!security);*key=(HKEY)2;*disposition=1;return fail==1?5:0;}
static LONG RegSetValueExW(HKEY key,const WCHAR *name,DWORD z,DWORD type,const BYTE *data,DWORD bytes)
{assert(key==(HKEY)2&&!z&&type==4&&bytes==4);if(fail==2)return 5;memcpy(&values[which(name)],data,4);return 0;}
static LONG RegCloseKey(HKEY key){assert(key==(HKEY)2);closed++;return 0;}
#include "../../../sdk/win32/wsh_options.inc"
int main(void)
{
    LONG n;assert(!ciuki_number(L"",&n)&&!ciuki_number(L"-1",&n)&&!ciuki_number(L"32768",&n)&&!ciuki_number(L"12x",&n));
    assert(ciuki_number(L"0",&n)&&n==0&&ciuki_number(L"32767",&n)&&n==32767);
    ciuki_options_load();assert(ciuki_timeout==5&&wshInteractive==0&&ciuki_logo&&closed==1);
    assert(ciuki_option(L"//T:25")&&ciuki_timeout==25&&ciuki_option(L"/i")&&wshInteractive);
    assert(ciuki_option(L"//nologo")&&!ciuki_logo&&ciuki_option(L"//S")&&ciuki_save_options);
    assert(ciuki_option(L"//E:JScript")&&!wcsicmp(ciuki_engine,L"JScript"));
    assert(!ciuki_option(L"//t:32768")&&ciuki_timeout==25&&!ciuki_option(L"//e:")&&!ciuki_option(L"//unsupported"));
    assert(ciuki_options_save()&&values[0]==25&&values[1]==1&&values[2]==0);
    fail=1;assert(!ciuki_options_save());fail=2;assert(!ciuki_options_save());fail=0;
    types[0]=1;values[0]=123;ciuki_options_load();assert(ciuki_timeout==25);
    assert(ciuki_timeout_set(-1)==E_INVALIDARG&&ciuki_timeout_set(32768)==E_INVALIDARG);
    assert(ciuki_timeout_set(0)==S_OK&&ciuki_timeout==0);
    puts("PASS WSH options: bounds, switches, engine, persisted user settings, malformed records and write failures");
    return 0;
}
