/* Production reconciler worker against a faulting COM/registry adapter.
 * This is not original-server or i386 execution evidence. SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stdlib.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>
#include <wchar.h>
typedef uint16_t WCHAR;
typedef uint8_t BYTE;
typedef int32_t HRESULT,LONG;
typedef uint32_t DWORD,ULONG,HKEY;
typedef void *HWND;
typedef struct {uint32_t Data1;uint16_t Data2,Data3;uint8_t Data4[8];} IID,CLSID;
typedef const IID *REFIID;
typedef struct {int references;} IUnknown,IPersistFile,IPersistStorage,IStorage,IMoniker;
#define WINAPI
#define S_OK 0
#define S_FALSE 1
#define E_POINTER ((HRESULT)0x80004003)
#define E_NOINTERFACE ((HRESULT)0x80004002)
#define E_FAIL ((HRESULT)0x80004005)
#define E_INVALIDARG ((HRESULT)0x80070057)
#define E_UNEXPECTED ((HRESULT)0x8000ffff)
#define REGDB_E_CLASSNOTREG ((HRESULT)0x80040154)
#define STG_E_FILEALREADYEXISTS ((HRESULT)0x80030050)
#define FAILED(e) ((e)<0)
#define SUCCEEDED(e) ((e)>=0)
#define HRESULT_FROM_WIN32(e) ((HRESULT)(0x80070000u|(e)))
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#define IsEqualIID(a,b) (!memcmp(a,b,sizeof(IID)))
#define HKEY_CLASSES_ROOT 0x80000000u
#define KEY_QUERY_VALUE 1
#define KEY_READ 0x20019
#define REG_SZ 1
#define ERROR_INVALID_DATA 13
#define INVALID_FILE_ATTRIBUTES UINT32_MAX
#define TRUE 1
#define FALSE 0
#define CLSCTX_INPROC_SERVER 1
#define STGM_READWRITE 2
#define STGM_SHARE_EXCLUSIVE 16
#define STGM_CREATE 4096
#define STGC_DEFAULT 0
static const IID IID_IUnknown={0},IID_IPersistFile={.Data1=1},IID_IPersistStorage={.Data1=2};
static unsigned mode,loads,saves,copies,commits,removed,created,released;
static IPersistFile file;
static IPersistStorage persist;
static IStorage input_storage,output_storage;
static IMoniker moniker;
static size_t wide_len(const WCHAR *s){size_t n=0;while(s[n])n++;return n;}
static WCHAR *wide_last(const WCHAR *s,int c){WCHAR *out=NULL;while(*s){if(*s==c)out=(WCHAR*)s;s++;}return out;}
static int wide_equal(const WCHAR *a,const WCHAR *b){size_t n=wide_len(a);return n==wide_len(b)&&!memcmp(a,b,(n+1)*2);}
static void wide_copy(WCHAR *out,const WCHAR *s){memcpy(out,s,(wide_len(s)+1)*2);}
static int wide_format(WCHAR *out,size_t cap,const WCHAR *format,const WCHAR *value)
{
    size_t n=0;for(size_t i=0;format[i];i++) {
        if(format[i]=='%'&&format[i+1]=='s'){i++;for(size_t j=0;value[j];j++){assert(n+1<cap);out[n++]=value[j];}}
        else {assert(n+1<cap);out[n++]=format[i];}
    }
    out[n]=0;return (int)n;
}
#define wcslen wide_len
#define wcsrchr wide_last
#define _snwprintf wide_format
static void IUnknown_AddRef(IUnknown *p){p->references++;}
static void IUnknown_Release(IUnknown *p){assert(p->references);p->references--;}
static LONG RegOpenKeyExW(HKEY root,const WCHAR *path,DWORD reserved,DWORD rights,HKEY *out)
{
    assert(root==HKEY_CLASSES_ROOT&&!reserved&&(rights==KEY_QUERY_VALUE||rights==KEY_READ));
    if(wide_equal(path,L".doc")){*out=1;return 0;}
    if(wide_equal(path,L"App.Doc\\CLSID")){*out=2;return 0;}
    assert(wide_equal(path,L"CLSID\\{00000001-0000-0000-0000-000000000000}\\Roles\\Reconciler"));
    if(mode==1)return 2;*out=3;return 0;
}
static LONG RegQueryValueExW(HKEY key,const WCHAR *name,void *reserved,DWORD *type,BYTE *out,DWORD *size)
{
    assert(!name&&!reserved&&(key==1||key==2));
    const WCHAR *text=key==1?L"App.Doc":L"{00000001-0000-0000-0000-000000000000}";
    unsigned n=(unsigned)(wide_len(text)+1)*2;assert(*size>=n);memcpy(out,text,n);*size=n;*type=REG_SZ;return 0;
}
static LONG RegCloseKey(HKEY key){assert(key>=1&&key<=3);return 0;}
static LONG RegEnumKeyExW(HKEY key,DWORD index,WCHAR *out,DWORD *size,void *reserved,void *cls,void *clen,void *time)
{assert(key==3&&!index&&!reserved&&!cls&&!clen&&!time&&*size>=39);wide_copy(out,L"{00000002-0000-0000-0000-000000000000}");*size=38;return 0;}
static HRESULT CLSIDFromString(const WCHAR *text,CLSID *cls)
{assert(wide_len(text)==38);memset(cls,0,sizeof(*cls));cls->Data1=text[8]-'0';return S_OK;}
static HRESULT CoCreateInstance(const CLSID *,void *,DWORD,REFIID,void **);
static DWORD GetFileAttributesW(const WCHAR *path){assert(wide_equal(path,L"result"));return mode==10?0:INVALID_FILE_ATTRIBUTES;}
static HRESULT IPersistFile_Load(IPersistFile *p,const WCHAR *path,DWORD flags)
{assert(p==&file&&wide_equal(path,L"source")&&flags==18);loads++;return mode==3?E_FAIL:S_OK;}
static HRESULT IPersistFile_Save(IPersistFile *p,const WCHAR *path,int remember)
{assert(p==&file&&wide_equal(path,L"result")&&!remember);saves++;return mode==6?E_FAIL:S_OK;}
static void IPersistFile_Release(IPersistFile *p){IUnknown_Release(p);}
static HRESULT StgOpenStorage(const WCHAR *path,void *priority,DWORD flags,void *exclude,DWORD reserved,IStorage **out)
{assert(wide_equal(path,L"source")&&!priority&&flags==18&&!exclude&&!reserved);input_storage.references++;*out=&input_storage;return S_OK;}
static HRESULT IPersistStorage_Load(IPersistStorage *p,IStorage *storage)
{assert(p==&persist&&storage==&input_storage);loads++;return S_OK;}
static HRESULT CreateFileMoniker(const WCHAR *path,IMoniker **out)
{assert(wide_equal(path,L"other"));moniker.references++;*out=&moniker;return S_OK;}
static HRESULT StgCreateDocfile(const WCHAR *path,DWORD flags,DWORD reserved,IStorage **out)
{assert(wide_equal(path,L"result")&&flags==4114&&!reserved);output_storage.references++;*out=&output_storage;return S_OK;}
static HRESULT IPersistStorage_Save(IPersistStorage *p,IStorage *out,int same)
{assert(p==&persist&&out==&output_storage&&!same);saves++;return S_OK;}
static HRESULT IStorage_Commit(IStorage *s,DWORD flags)
{assert(s==&output_storage&&!flags);commits++;return mode==9?E_FAIL:S_OK;}
static HRESULT IPersistStorage_SaveCompleted(IPersistStorage *p,IStorage *s)
{assert(p==&persist&&!s);return S_OK;}
static void IPersistStorage_HandsOffStorage(IPersistStorage *p){assert(p==&persist);}
static void IPersistStorage_Release(IPersistStorage *p){IUnknown_Release(p);}
static void IStorage_Release(IStorage *p){IUnknown_Release(p);}
static void IMoniker_Release(IMoniker *p){IUnknown_Release(p);}
static int CopyFileW(const WCHAR *from,const WCHAR *to,int exclusive)
{assert(wide_equal(from,L"other")&&wide_equal(to,L"result")&&exclusive);copies++;return 1;}
static unsigned GetLastError(void){return 5;}
static void DeleteFileW(const WCHAR *path){assert(wide_equal(path,L"result"));removed++;}
#define CIUKI_RECONCILE_HOST
#include "../../../sdk/win32/reconcile.c"
static HRESULT WINAPI query(bc_object *object,REFIID iid,void **out)
{
    (void)object;*out=NULL;
    if(IsEqualIID(iid,&IID_IPersistFile)){if(mode==8||mode==9)return E_NOINTERFACE;file.references++;*out=&file;}
    else {assert(IsEqualIID(iid,&IID_IPersistStorage));persist.references++;*out=&persist;}return S_OK;
}
static ULONG WINAPI addref(bc_object *object){(void)object;return 2;}
static ULONG WINAPI release(bc_object *object){(void)object;released++;return 0;}
static HRESULT WINAPI merge(bc_object *object,bc_initiator *initiator,DWORD flags,HWND owner,HWND progress,
    ULONG count,IMoniker **inputs,LONG *index,IStorage *residues,void *reserved)
{
    (void)object;assert(!flags&&!owner&&!progress&&count==1&&*inputs==&moniker&&!residues&&!reserved);
    assert(!initiator->lpVtbl->progress(initiator,1,2));
    IUnknown abort={1};assert(!initiator->lpVtbl->abort_callback(initiator,&abort)&&abort.references==2);
    assert(!initiator->lpVtbl->abort_callback(initiator,NULL)&&abort.references==1);
    *index=mode==5?2:mode==7?1:-1;return mode==4?S_FALSE:S_OK;
}
static HRESULT WINAPI estimate(bc_object *object,LONG *out){(void)object;*out=1;return S_OK;}
static const struct bc_object_vtable vtable={query,addref,release,merge,estimate};
static bc_object object={&vtable};
static HRESULT CoCreateInstance(const CLSID *cls,void *outer,DWORD context,REFIID iid,void **out)
{assert(cls->Data1==2&&!outer&&context==CLSCTX_INPROC_SERVER&&IsEqualIID(iid,&bc_iid_object));created++;*out=mode==2?NULL:&object;return mode==2?E_NOINTERFACE:S_OK;}
int main(void)
{
    for(mode=0;mode<=10;mode++) {
        loads=saves=copies=commits=removed=created=released=0;
        HRESULT result=reconcile(L"C:\\Documents\\file.doc",L"source",L"other",L"result");
        HRESULT expected=mode==1?REGDB_E_CLASSNOTREG:mode==2?E_NOINTERFACE:mode==5?E_UNEXPECTED:
            mode==10?STG_E_FILEALREADYEXISTS:(mode==3||mode==4||mode==6||mode==9)?E_FAIL:S_OK;
        assert(result==expected);assert(!file.references&&!persist.references&&!input_storage.references&&!output_storage.references&&!moniker.references);
        assert(released==(created&&mode!=2));
        assert(loads==(mode!=1&&mode!=2&&mode!=10));
        if(mode==7)assert(copies==1&&!saves);
        if(mode==8)assert(commits==1&&saves==1);
        if(mode==10)assert(!created&&!removed);
    }
    puts("PASS COM reconciler worker: registry role, activation, persistence, monikers, result indexes, abort ownership and failures");
}
