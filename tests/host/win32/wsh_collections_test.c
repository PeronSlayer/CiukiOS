/* Production snapshot/enumerator algorithms with an independent COM host.
 * SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>
typedef uint16_t WCHAR,*BSTR;
typedef int32_t HRESULT,LONG;
typedef uint32_t ULONG;
typedef int REFIID;
#define WINAPI
#define S_OK 0
#define S_FALSE 1
#define E_POINTER ((HRESULT)0x80004003)
#define E_NOINTERFACE ((HRESULT)0x80004002)
#define E_OUTOFMEMORY ((HRESULT)0x8007000e)
#define E_INVALIDARG ((HRESULT)0x80070057)
#define DISP_E_BADINDEX ((HRESULT)0x8002000b)
#define FAILED(h) ((h)<0)
#define SUCCEEDED(h) ((h)>=0)
#define HRESULT_FROM_WIN32(e) ((HRESULT)(0x80070000u|(e)))
#define VT_EMPTY 0
#define VT_I4 3
#define VT_BSTR 8
#define MAX_PATH 260
#define SHGFP_TYPE_CURRENT 0
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#define min(a,b) ((a)<(b)?(a):(b))
#define CONTAINING_RECORD(p,t,f) ((t*)((char*)(p)-offsetof(t,f)))
typedef struct { unsigned vt;union {BSTR str;LONG number;} u; } VARIANT;
#define V_VT(v) ((v)->vt)
#define V_BSTR(v) ((v)->u.str)
#define V_I4(v) ((v)->u.number)
enum {CSIDL_COMMON_DESKTOPDIRECTORY,CSIDL_COMMON_STARTMENU,CSIDL_COMMON_PROGRAMS,CSIDL_COMMON_STARTUP,
      CSIDL_DESKTOPDIRECTORY,CSIDL_FAVORITES,CSIDL_FONTS,CSIDL_PERSONAL,CSIDL_NETHOOD,CSIDL_PRINTHOOD,
      CSIDL_PROGRAMS,CSIDL_RECENT,CSIDL_SENDTO,CSIDL_STARTMENU,CSIDL_STARTUP,CSIDL_TEMPLATES};
typedef struct IEnumVARIANT IEnumVARIANT;
typedef struct {
    HRESULT (*QueryInterface)(IEnumVARIANT*,REFIID,void**);
    ULONG (*AddRef)(IEnumVARIANT*);
    ULONG (*Release)(IEnumVARIANT*);
    HRESULT (*Next)(IEnumVARIANT*,ULONG,VARIANT*,ULONG*);
    HRESULT (*Skip)(IEnumVARIANT*,ULONG);
    HRESULT (*Reset)(IEnumVARIANT*);
    HRESULT (*Clone)(IEnumVARIANT*,IEnumVARIANT**);
} IEnumVARIANTVtbl;
struct IEnumVARIANT {const IEnumVARIANTVtbl *lpVtbl;};
typedef IEnumVARIANT IUnknown;
static const int IID_IUnknown=1,IID_IEnumVARIANT=2;
#define IsEqualIID(a,b) ((a)==*(b))
#define IEnumVARIANT_AddRef(p) ((p)->lpVtbl->AddRef(p))
static LONG InterlockedIncrement(LONG *n){return ++*n;}
static LONG InterlockedDecrement(LONG *n){return --*n;}
static unsigned strings,calls,fail_at;
static unsigned lstrlenW(const WCHAR *p){unsigned n=0;while(p[n])n++;return n;}
static BSTR SysAllocString(const WCHAR *s)
{
    if(++calls==fail_at)return NULL;
    size_t n=lstrlenW(s)+1;BSTR p=malloc(n*2);assert(p);memcpy(p,s,n*2);strings++;return p;
}
static void SysFreeString(BSTR p){if(p){assert(strings);strings--;free(p);}}
static void VariantInit(VARIANT *v){memset(v,0,sizeof(*v));}
static void VariantClear(VARIANT *v){if(v->vt==VT_BSTR)SysFreeString(v->u.str);VariantInit(v);}
static HRESULT VariantChangeType(VARIANT *out,VARIANT *in,unsigned f,unsigned type)
{(void)f;assert(type==VT_I4);if(in->vt!=VT_I4)return E_INVALIDARG;*out=*in;return S_OK;}
static int wcsicmp(const WCHAR *a,const WCHAR *b)
{
    while(*a&&*b){unsigned x=*a++,y=*b++;if(x>='a'&&x<='z')x-=32;if(y>='a'&&y<='z')y-=32;if(x!=y)return (int)x-(int)y;}
    return (int)*a-(int)*b;
}
static WCHAR initial_environment[]={ 'A','=','1',0,'B','=','2',0,'C','=','3',0,0};
static WCHAR *environment=initial_environment;
static unsigned snapshot_calls,snapshot_frees,snapshot_fail,allocation_calls,allocation_fail;
static LONG reported_count=1;
static WCHAR *GetEnvironmentStringsW(void){snapshot_calls++;return snapshot_fail?NULL:environment;}
static void FreeEnvironmentStringsW(WCHAR *p){assert(p==environment);snapshot_frees++;}
static unsigned GetLastError(void){return 8;}
static HRESULT __attribute__((unused)) ciuki_wsh_environment_count(LONG *n){*n=reported_count;return S_OK;} /* old-code growth regression */
static HRESULT SHGetFolderPathW(void *w,int folder,void *t,unsigned flags,WCHAR *path)
{(void)w;(void)t;assert(!flags);const WCHAR text[]={ 'C',':','\\','F',0,0};memcpy(path,text,sizeof(text));path[4]=(WCHAR)('A'+folder);return S_OK;}
static void *test_calloc(size_t n,size_t bytes)
{if(++allocation_calls==allocation_fail)return NULL;return calloc(n,bytes);}
#define calloc test_calloc
#include "../../../sdk/win32/wsh_collections.inc"
#undef calloc
int main(void)
{
    IUnknown *unknown=NULL;assert(ciuki_environment_enum(NULL)==E_POINTER);
    assert(!ciuki_environment_enum(&unknown));IEnumVARIANT *e=unknown,*clone=NULL;
    environment[2]='9'; /* Enumeration retains the creation-time contents. */
    VARIANT v[3];ULONG n=99;
    assert(e->lpVtbl->Next(e,2,v,NULL)==E_POINTER);
    assert(!e->lpVtbl->Next(e,1,v,NULL)&&V_BSTR(v)[2]=='1');VariantClear(v);
    assert(!e->lpVtbl->Clone(e,&clone));
    assert(e->lpVtbl->Next(e,3,v,&n)==S_FALSE&&n==2&&V_BSTR(v)[0]=='B'&&V_BSTR(v+1)[0]=='C');
    VariantClear(v);VariantClear(v+1);
    assert(!clone->lpVtbl->Reset(clone));assert(!clone->lpVtbl->Skip(clone,1));
    assert(!clone->lpVtbl->Next(clone,1,v,&n)&&n==1&&V_BSTR(v)[0]=='B');VariantClear(v);
    assert(clone->lpVtbl->Skip(clone,UINT32_MAX)==S_FALSE);
    assert(!clone->lpVtbl->Release(clone));assert(!e->lpVtbl->Release(e));assert(!strings);
    assert(!ciuki_folders_enum(&unknown));e=unknown;
    assert(!e->lpVtbl->Next(e,1,v,NULL)&&!wcsicmp(V_BSTR(v),L"C:\\FA"));VariantClear(v);
    assert(!e->lpVtbl->Release(e));
    VARIANT index={.vt=VT_BSTR,.u.str=(BSTR)L"fOnTs"};
    assert(!ciuki_folder_item(&index,v)&&V_BSTR(v)[4]=='G');VariantClear(v);
    index.vt=VT_I4;index.u.number=15;assert(!ciuki_folder_item(&index,v));VariantClear(v);
    index.u.number=-1;assert(ciuki_folder_item(&index,v)==DISP_E_BADINDEX);
    index.u.number=16;assert(ciuki_folder_item(&index,v)==DISP_E_BADINDEX);
    index.vt=VT_BSTR;index.u.str=(BSTR)L"Unavailable";
    assert(!ciuki_folder_item(&index,v)&&V_VT(v)==VT_EMPTY);
    assert(ciuki_folder_item(NULL,v)==E_POINTER);
    /* Allocation failure leaves the enumerator position unchanged. */
    assert(!ciuki_environment_enum(&unknown));e=unknown;
    fail_at=calls+2;assert(e->lpVtbl->Next(e,2,v,&n)==E_OUTOFMEMORY&&n==0);
    fail_at=0;assert(!e->lpVtbl->Next(e,1,v,&n)&&V_BSTR(v)[0]=='A');VariantClear(v);
    assert(!e->lpVtbl->Release(e));assert(!strings);
    /* Growth from zero/one and shrinkage must use the retained snapshot. */
    for(reported_count=0;reported_count<=8;reported_count++) {
        unsigned before=snapshot_calls;
        assert(!ciuki_environment_enum(&unknown));e=unknown;
        assert(e->lpVtbl->Next(e,3,v,&n)==S_OK&&n==3);
        for(unsigned i=0;i<n;i++)VariantClear(v+i);
        assert(!e->lpVtbl->Release(e)&&!strings&&snapshot_calls==before+1);
    }
    WCHAR empty[]={0},drive_only[]={'=','C',':','=','C',':','\\',0,0};
    WCHAR hidden[]={'=','C',':','=','C',':','\\',0,'X','=','1',0,0};
    WCHAR *empty_blocks[]={empty,drive_only};
    for(unsigned i=0;i<ARRAY_SIZE(empty_blocks);i++) {
        environment=empty_blocks[i];assert(!ciuki_environment_enum(&unknown));e=unknown;
        assert(e->lpVtbl->Next(e,1,v,&n)==S_FALSE&&!n);assert(!e->lpVtbl->Release(e));
    }
    environment=hidden;assert(!ciuki_environment_enum(&unknown));e=unknown;
    assert(!e->lpVtbl->Next(e,1,v,&n)&&n==1&&V_BSTR(v)[0]=='X');VariantClear(v);
    assert(e->lpVtbl->Next(e,1,v,&n)==S_FALSE&&!n);assert(!e->lpVtbl->Release(e));
    environment=initial_environment;
    for(unsigned i=1;i<=3;i++) {
        allocation_fail=allocation_calls+i;
        assert(ciuki_environment_enum(&unknown)==E_OUTOFMEMORY&&!unknown&&!strings);
        allocation_fail=0;
    }
    for(unsigned i=1;i<=6;i++) {
        fail_at=calls+i;
        assert(ciuki_environment_enum(&unknown)==E_OUTOFMEMORY&&!unknown&&!strings);
        fail_at=0;
    }
    snapshot_fail=1;
    assert(ciuki_environment_enum(&unknown)==HRESULT_FROM_WIN32(8)&&!unknown&&!strings);
    snapshot_fail=0;assert(snapshot_calls==snapshot_frees+1);
    unsigned short hotkey;BSTR formatted;
    assert(!ciuki_hotkey_parse(L"alt+ctrl+F12",&hotkey)&&hotkey==(0x600|123));
    assert(!ciuki_hotkey_format(hotkey,&formatted)&&!wcsicmp(formatted,L"ALT+CTRL+F12"));SysFreeString(formatted);
    assert(!ciuki_hotkey_parse(L"",&hotkey)&&!hotkey);
    assert(ciuki_hotkey_parse(L"CTRL+",&hotkey)==E_INVALIDARG);
    assert(ciuki_hotkey_parse(L"F99",&hotkey)==E_INVALIDARG);
    assert(ciuki_hotkey_parse(L"A+B",&hotkey)==E_INVALIDARG);
    puts("PASS WSH collections: snapshot growth, COM ownership, Next/Skip/Reset/Clone, failure rollback, folders");
}
