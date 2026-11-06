/* Native Briefcase's in-process COM worker. SPDX-License-Identifier: MIT.
 * Contracts: Microsoft IReconcilableObject::Reconcile, IReconcileInitiator,
 * IPersistFile/IPersistStorage. All paths are private native snapshots. */
#define COBJMACROS
#ifndef CIUKI_RECONCILE_HOST
#include <windows.h>
#include <ole2.h>
#include <shellapi.h>
#endif
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <wchar.h>

/* Private Windows COM declarations; these are not CiukiOS syscall records. */
typedef struct bc_initiator bc_initiator;
typedef struct bc_object bc_object;
struct bc_initiator_vtable {
    HRESULT (WINAPI *query)(bc_initiator *,REFIID,void **);
    ULONG (WINAPI *addref)(bc_initiator *);
    ULONG (WINAPI *release)(bc_initiator *);
    HRESULT (WINAPI *abort_callback)(bc_initiator *,IUnknown *);
    HRESULT (WINAPI *progress)(bc_initiator *,ULONG,ULONG);
};
struct bc_initiator { const struct bc_initiator_vtable *lpVtbl; ULONG refs; IUnknown *abort; };
struct bc_object_vtable {
    HRESULT (WINAPI *query)(bc_object *,REFIID,void **);
    ULONG (WINAPI *addref)(bc_object *);
    ULONG (WINAPI *release)(bc_object *);
    HRESULT (WINAPI *reconcile)(bc_object *,bc_initiator *,DWORD,HWND,HWND,ULONG,IMoniker **,LONG *,IStorage *,void *);
    HRESULT (WINAPI *estimate)(bc_object *,LONG *);
};
struct bc_object { const struct bc_object_vtable *lpVtbl; };
static const IID bc_iid_initiator={0x99180161,0xda16,0x101a,{0x93,0x5c,0x44,0x45,0x53,0x54,0,0}};
static const IID bc_iid_object={0x99180162,0xda16,0x101a,{0x93,0x5c,0x44,0x45,0x53,0x54,0,0}};
static HRESULT WINAPI initiator_query(bc_initiator *self,REFIID iid,void **out)
{
    if(!out)return E_POINTER;*out=NULL;
    if(!IsEqualIID(iid,&IID_IUnknown)&&!IsEqualIID(iid,&bc_iid_initiator))return E_NOINTERFACE;
    self->refs++;*out=self;return S_OK;
}
static ULONG WINAPI initiator_addref(bc_initiator *self){return ++self->refs;}
static ULONG WINAPI initiator_release(bc_initiator *self){return --self->refs;}
static HRESULT WINAPI initiator_abort(bc_initiator *self,IUnknown *value)
{
    if(value)IUnknown_AddRef(value);
    if(self->abort)IUnknown_Release(self->abort);
    self->abort=value;return S_OK;
}
static HRESULT WINAPI initiator_progress(bc_initiator *self,ULONG done,ULONG total)
{(void)self;(void)done;(void)total;return S_OK;}
static const struct bc_initiator_vtable initiator_vtable={
    initiator_query,initiator_addref,initiator_release,initiator_abort,initiator_progress};

static LONG reg_string(HKEY root,const WCHAR *key,WCHAR *out,DWORD cap)
{
    HKEY opened;LONG e=RegOpenKeyExW(root,key,0,KEY_QUERY_VALUE,&opened);if(e)return e;
    DWORD type,n=cap*sizeof(*out);e=RegQueryValueExW(opened,NULL,NULL,&type,(BYTE*)out,&n);RegCloseKey(opened);
    if(!e && (type!=REG_SZ || n<2 || n>cap*sizeof(*out) || (n&1) || out[n/2-1]))e=ERROR_INVALID_DATA;
    return e;
}
static HRESULT reconciler_class(const WCHAR *document,CLSID *out)
{
    const WCHAR *ext=wcsrchr(document,'.'),*slash=wcsrchr(document,'\\');
    if(!ext || (slash && ext<slash))return REGDB_E_CLASSNOTREG;
    WCHAR progid[256],key[512],id[64];LONG e=reg_string(HKEY_CLASSES_ROOT,ext,progid,256);
    if(e)return REGDB_E_CLASSNOTREG;
    if(wcslen(progid)>240)return E_INVALIDARG;
    _snwprintf(key,ARRAY_SIZE(key),L"%s\\CLSID",progid);
    e=reg_string(HKEY_CLASSES_ROOT,key,id,64);if(e)return REGDB_E_CLASSNOTREG;
    CLSID document_class;HRESULT hr=CLSIDFromString(id,&document_class);if(FAILED(hr))return hr;
    _snwprintf(key,ARRAY_SIZE(key),L"CLSID\\%s\\Roles\\Reconciler",id);
    HKEY role;e=RegOpenKeyExW(HKEY_CLASSES_ROOT,key,0,KEY_READ,&role);if(e)return REGDB_E_CLASSNOTREG;
    DWORD n=ARRAY_SIZE(id);e=RegEnumKeyExW(role,0,id,&n,NULL,NULL,NULL,NULL);RegCloseKey(role);
    return e?REGDB_E_CLASSNOTREG:CLSIDFromString(id,out);
}
static HRESULT reconcile(const WCHAR *document,const WCHAR *source,const WCHAR *other,const WCHAR *output)
{
    if(GetFileAttributesW(output)!=INVALID_FILE_ATTRIBUTES)return STG_E_FILEALREADYEXISTS;
    CLSID cls;HRESULT hr=reconciler_class(document,&cls);
    bc_object *object=NULL;IPersistFile *file=NULL;IPersistStorage *persist=NULL;
    IStorage *storage=NULL,*destination=NULL;IMoniker *moniker=NULL;
    bc_initiator initiator={&initiator_vtable,1,NULL};
    if(SUCCEEDED(hr))hr=CoCreateInstance(&cls,NULL,CLSCTX_INPROC_SERVER,&bc_iid_object,(void**)&object);
    if(SUCCEEDED(hr)) {
        hr=object->lpVtbl->query(object,&IID_IPersistFile,(void**)&file);
        if(SUCCEEDED(hr))hr=IPersistFile_Load(file,source,STGM_READWRITE|STGM_SHARE_EXCLUSIVE);
        else {
            hr=object->lpVtbl->query(object,&IID_IPersistStorage,(void**)&persist);
            if(SUCCEEDED(hr))hr=StgOpenStorage(source,NULL,STGM_READWRITE|STGM_SHARE_EXCLUSIVE,NULL,0,&storage);
            if(SUCCEEDED(hr))hr=IPersistStorage_Load(persist,storage);
        }
    }
    if(SUCCEEDED(hr))hr=CreateFileMoniker(other,&moniker);
    LONG index=-1;
    if(SUCCEEDED(hr))hr=object->lpVtbl->reconcile(object,&initiator,0,NULL,NULL,1,&moniker,&index,NULL,NULL);
    /* No partial result or request to update originals is accepted. The
     * native model alone owns publication and content revalidation. */
    if(hr!=S_OK && SUCCEEDED(hr))hr=E_FAIL;
    if(SUCCEEDED(hr) && (index < -1 || index > 1))hr=E_UNEXPECTED;
    if(SUCCEEDED(hr) && index==1) {
        if(file){IPersistFile_Release(file);file=NULL;}
        if(persist){IPersistStorage_HandsOffStorage(persist);IPersistStorage_Release(persist);persist=NULL;}
        if(storage){IStorage_Release(storage);storage=NULL;}
        if(!CopyFileW(other,output,TRUE))hr=HRESULT_FROM_WIN32(GetLastError());
    } else if(SUCCEEDED(hr) && file)hr=IPersistFile_Save(file,output,FALSE);
    else if(SUCCEEDED(hr)) {
        hr=StgCreateDocfile(output,STGM_CREATE|STGM_READWRITE|STGM_SHARE_EXCLUSIVE,0,&destination);
        if(SUCCEEDED(hr))hr=IPersistStorage_Save(persist,destination,FALSE);
        if(SUCCEEDED(hr))hr=IStorage_Commit(destination,STGC_DEFAULT);
        if(SUCCEEDED(hr))hr=IPersistStorage_SaveCompleted(persist,NULL);
    }
    if(initiator.abort)IUnknown_Release(initiator.abort);
    if(moniker)IMoniker_Release(moniker);
    if(file)IPersistFile_Release(file);
    if(persist)IPersistStorage_Release(persist);
    if(destination)IStorage_Release(destination);
    if(storage)IStorage_Release(storage);
    if(object)object->lpVtbl->release(object);
    if(FAILED(hr))DeleteFileW(output);
    return hr;
}
#ifndef CIUKI_RECONCILE_HOST
static int reconcile_main(int argc,WCHAR **argv)
{
    if(argc!=5)return 3;
    HRESULT hr=CoInitializeEx(NULL,COINIT_APARTMENTTHREADED);
    if(FAILED(hr))return 3;
    hr=reconcile(argv[1],argv[2],argv[3],argv[4]);CoUninitialize();
    return hr==REGDB_E_CLASSNOTREG?2:FAILED(hr)?3:0;
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE previous,WCHAR *command,int show)
{
    (void)instance;(void)previous;(void)command;(void)show;
    int argc;WCHAR **argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!argv)return 3;
    int result=reconcile_main(argc,argv);LocalFree(argv);return result;
}
#endif
