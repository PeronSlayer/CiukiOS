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
#define STGM_READ 0
#define STGM_READWRITE 2
#define STGM_SHARE_DENY_WRITE 32
#define STGM_SHARE_EXCLUSIVE 16
#define STGM_CREATE 4096
#define STGC_DEFAULT 0
static const IID IID_IUnknown={0},IID_IPersistFile={.Data1=1},IID_IPersistStorage={.Data1=2};
static unsigned mode,loads,saves,copies,commits,removed,created,released,load_flags,dirty_calls;
static IPersistFile file;
static IPersistStorage persist;
static IStorage input_storage,output_storage;
static IMoniker moniker;
static size_t wide_len(const WCHAR *s){size_t n=0;while(s[n])n++;return n;}
static WCHAR *wide_last(const WCHAR *s,int c){WCHAR *out=NULL;while(*s){if(*s==c)out=(WCHAR*)s;s++;}return out;}
static int wide_equal(const WCHAR *a,const WCHAR *b){size_t n=wide_len(a);return n==wide_len(b)&&!memcmp(a,b,(n+1)*2);}
#define wcslen wide_len
#define wcsrchr wide_last
static void IUnknown_AddRef(IUnknown *p){p->references++;}
static void IUnknown_Release(IUnknown *p){assert(p->references);p->references--;}
/* HKEY_CLASSES_ROOT as Windows setup programs register Briefcase handlers
 * (KB Q160892; Microsoft Jet 3.5 replication overview): default values. */
struct reg_row { const WCHAR *key,*value; };
static const struct reg_row documented[]={
    {L".doc",L"App.Doc"},
    {L"App.Doc\\CLSID",L"{00000001-0000-0000-0000-000000000000}"},
    {L"CLSID\\{00000001-0000-0000-0000-000000000000}\\Roles\\Reconciler",L"{00000002-0000-0000-0000-000000000000}"},
    {L"CLSID\\{00000001-0000-0000-0000-000000000000}\\Roles\\NotifyReplica",L"{00000003-0000-0000-0000-000000000000}"},
    {L"CLSID\\{00000002-0000-0000-0000-000000000000}\\SingleChangeHook",L"x"},
};
static unsigned registry_rows; /* how many documented rows exist */
static int registry_valueless; /* role keys exist with a subkey only (no default value) */
static LONG RegOpenKeyExW(HKEY root,const WCHAR *path,DWORD reserved,DWORD rights,HKEY *out)
{
    assert(root==HKEY_CLASSES_ROOT&&!reserved&&(rights==KEY_QUERY_VALUE||rights==KEY_READ));
    for(unsigned i=0;i<registry_rows;i++) if(wide_equal(path,documented[i].key)){*out=i+1;return 0;}
    return 2;
}
static LONG RegQueryValueExW(HKEY key,const WCHAR *name,void *reserved,DWORD *type,BYTE *out,DWORD *size)
{
    assert(!name&&!reserved&&key>=1&&key<=registry_rows);
    if(registry_valueless&&(key==3||key==4))return 2;
    const WCHAR *text=documented[key-1].value;
    unsigned n=(unsigned)(wide_len(text)+1)*2;assert(*size>=n);memcpy(out,text,n);*size=n;*type=REG_SZ;return 0;
}
static LONG RegCloseKey(HKEY key){assert(key>=1&&key<=registry_rows);return 0;}
static HRESULT CLSIDFromString(const WCHAR *text,CLSID *cls)
{assert(wide_len(text)==38);memset(cls,0,sizeof(*cls));cls->Data1=text[8]-'0';return S_OK;}
static HRESULT CoCreateInstance(const CLSID *,void *,DWORD,REFIID,void **);
static DWORD GetFileAttributesW(const WCHAR *path){assert(wide_equal(path,L"result"));return mode==10?0:INVALID_FILE_ATTRIBUTES;}
static HRESULT IPersistFile_Load(IPersistFile *p,const WCHAR *path,DWORD flags)
{assert(p==&file&&wide_equal(path,L"source"));load_flags=flags;loads++;return mode==3?E_FAIL:S_OK;}
static HRESULT IPersistFile_Save(IPersistFile *p,const WCHAR *path,int remember)
{assert(p==&file&&wide_equal(path,L"result")&&!remember);saves++;return mode==6?E_FAIL:S_OK;}
static HRESULT IPersistFile_IsDirty(IPersistFile *p){assert(p==&file);dirty_calls++;return mode==21?S_FALSE:mode==26?E_FAIL:S_OK;}
static void IPersistFile_Release(IPersistFile *p){IUnknown_Release(p);}
static HRESULT StgOpenStorage(const WCHAR *path,void *priority,DWORD flags,void *exclude,DWORD reserved,IStorage **out)
{assert(wide_equal(path,L"source")&&!priority&&!exclude&&!reserved);load_flags=flags;input_storage.references++;*out=&input_storage;return S_OK;}
static HRESULT IPersistStorage_Load(IPersistStorage *p,IStorage *storage)
{assert(p==&persist&&storage==&input_storage);loads++;return S_OK;}
static HRESULT IPersistStorage_IsDirty(IPersistStorage *p){assert(p==&persist);dirty_calls++;return S_OK;}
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
static unsigned expected_flags,replica_calls;
static HRESULT WINAPI query(void *object,REFIID iid,void **out)
{
    (void)object;*out=NULL;
    if(IsEqualIID(iid,&IID_IPersistFile)){if(mode==8||mode==9||mode==24)return E_NOINTERFACE;file.references++;*out=&file;}
    else {assert(IsEqualIID(iid,&IID_IPersistStorage));persist.references++;*out=&persist;}return S_OK;
}
static ULONG WINAPI addref(void *object){(void)object;return 2;}
static ULONG WINAPI release(void *object){(void)object;released++;return 0;}
static HRESULT WINAPI merge(bc_object *object,bc_initiator *initiator,DWORD flags,HWND owner,HWND progress,
    ULONG count,IMoniker **inputs,LONG *index,IStorage *residues,void *reserved)
{
    (void)object;assert(flags==expected_flags&&!owner&&!progress&&count==1&&*inputs==&moniker&&!residues&&!reserved);
    assert(!initiator->lpVtbl->progress(initiator,1,2));
    IUnknown abort={1};assert(!initiator->lpVtbl->abort_callback(initiator,&abort)&&abort.references==2);
    assert(!initiator->lpVtbl->abort_callback(initiator,NULL)&&abort.references==1);
    *index=mode==5||mode==15?2:mode==7||mode==16?1:mode==14?0:-1;
    /* 11..17: RECONCILEF_ONLYYOUWERECHANGED answers. */
    return mode==4||mode==12?S_FALSE:mode==11||mode==14||mode==16?0x00041000:mode==13?0x00041001:mode==17?E_FAIL:S_OK;
}
static HRESULT WINAPI estimate(bc_object *object,LONG *out){(void)object;*out=1;return S_OK;}
static const struct bc_object_vtable vtable={query,addref,release,merge,estimate};
static bc_object object={&vtable};
static HRESULT WINAPI you_are_a_replica(bc_notify *self,ULONG count,IMoniker **others)
{(void)self;assert(count==1&&*others==&moniker);replica_calls++;return mode==25?E_UNEXPECTED:S_OK;}
static const struct bc_notify_vtable notify_vtable={query,addref,release,you_are_a_replica};
static bc_notify notify_object={&notify_vtable};
static HRESULT CoCreateInstance(const CLSID *cls,void *outer,DWORD context,REFIID iid,void **out)
{
    assert(!outer&&context==CLSCTX_INPROC_SERVER);created++;
    if(IsEqualIID(iid,&bc_iid_notify)){assert(cls->Data1==3);*out=&notify_object;return S_OK;}
    assert(cls->Data1==2&&IsEqualIID(iid,&bc_iid_object));*out=mode==2?NULL:&object;return mode==2?E_NOINTERFACE:S_OK;
}
static void reset(void)
{
    loads=saves=copies=commits=removed=created=released=load_flags=dirty_calls=replica_calls=0;
    registry_rows=ARRAY_SIZE(documented);registry_valueless=0;
}
static void balanced(void)
{assert(!file.references&&!persist.references&&!input_storage.references&&!output_storage.references&&!moniker.references);}
int main(void)
{
    expected_flags=0;
    for(mode=0;mode<=10;mode++) {
        reset();if(mode==1)registry_rows=2;
        HRESULT result=reconcile(L"C:\\Documents\\file.doc",L"source",L"other",L"result");
        HRESULT expected=mode==1?REGDB_E_CLASSNOTREG:mode==2?E_NOINTERFACE:mode==5?E_UNEXPECTED:
            mode==10?STG_E_FILEALREADYEXISTS:(mode==3||mode==4||mode==6||mode==9)?E_FAIL:S_OK;
        assert(result==expected);balanced();
        assert(released==(created&&mode!=2));
        assert(loads==(mode!=1&&mode!=2&&mode!=10));
        if(loads)assert(load_flags==(STGM_READWRITE|STGM_SHARE_EXCLUSIVE));
        if(mode==7)assert(copies==1&&!saves);
        if(mode==8)assert(commits==1&&saves==1);
        if(mode==10)assert(!created&&!removed);
    }
    /* The documented registration names the handler in the role key's
     * default value; a role key without one is not a registration. */
    reset();registry_valueless=1;
    assert(reconcile(L"C:\\Documents\\file.doc",L"source",L"other",L"result")==REGDB_E_CLASSNOTREG&&!created);
    /* SingleChangeHook: flags, fallback and REC_S_IDIDTHEUPDATES handling. */
    expected_flags=0x60;
    for(mode=11;mode<=17;mode++) {
        reset();
        HRESULT result=propagate(L"C:\\Documents\\file.doc",L"source",L"other");
        HRESULT expected=mode==11?S_OK:mode==12?BC_FALLBACK:mode==13||mode==17?E_FAIL:
            mode==14||mode==16?E_UNEXPECTED:mode==15?BC_FALLBACK:E_FAIL;
        if(mode==15)expected=BC_FALLBACK; /* S_OK is forbidden here: the documented bit-copy default */
        assert(result==expected);balanced();assert(loads==1&&!saves&&!copies&&released==1);
        assert(load_flags==(STGM_READWRITE|STGM_SHARE_EXCLUSIVE));
        assert(exit_status(result)==(result==S_OK?0:result==BC_FALLBACK?2:3));
    }
    mode=11;reset();registry_rows=4; /* no SingleChangeHook key: bit copy, no activation */
    assert(propagate(L"C:\\Documents\\file.doc",L"source",L"other")==BC_FALLBACK&&!created);
    reset();registry_rows=2; /* no reconciler at all */
    assert(propagate(L"C:\\Documents\\file.doc",L"source",L"other")==BC_FALLBACK&&!created&&exit_status(BC_FALLBACK)==2);
    /* INotifyReplica on Add: dirty state is saved, clean objects are not. */
    for(mode=20;mode<=26;mode++) {
        reset();if(mode==22)registry_rows=3;
        const WCHAR *output=mode==23?NULL:L"result";
        HRESULT result=notify(L"C:\\Documents\\file.doc",L"source",L"other",output);
        HRESULT expected=mode==20||mode==24?S_OK:mode==21||mode==23?BC_NOTHING_SAVED:
            mode==22?REGDB_E_CLASSNOTREG:mode==25?E_UNEXPECTED:E_FAIL;
        assert(result==expected);balanced();
        if(mode==22){assert(!created&&!replica_calls);continue;}
        assert(replica_calls==1&&released==1);
        assert(load_flags==(output?STGM_READWRITE|STGM_SHARE_EXCLUSIVE:STGM_READ|STGM_SHARE_DENY_WRITE));
        assert(saves==(mode==20||mode==24));assert(commits==(mode==24));
        assert(dirty_calls==(mode!=23&&mode!=25));
        assert(removed==(mode==25||mode==26));
        assert(exit_status(result)==(mode==20||mode==24?0:mode==21||mode==23?5:3));
    }
    puts("PASS COM reconciler worker: documented registry roles, activation, persistence, monikers, result indexes, "
         "SingleChangeHook propagation, INotifyReplica on Add, abort ownership and failures");
}
