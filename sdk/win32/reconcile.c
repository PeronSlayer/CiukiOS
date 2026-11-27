/* Native Briefcase's in-process COM worker. SPDX-License-Identifier: MIT.
 * Contracts: Microsoft IReconcilableObject::Reconcile, IReconcileInitiator,
 * INotifyReplica, IPersistFile/IPersistStorage. Interface IDs and the
 * RECONCILEF_/REC_S_ values are those of reconcil.h/recguids.h (checked
 * against the mingw-w64 public-domain headers). Replica and output paths
 * are private native snapshots; only a notify-only call names live files. */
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
/* IUnknown slots take the untyped self so one loader serves every role. */
struct bc_object_vtable {
    HRESULT (WINAPI *query)(void *,REFIID,void **);
    ULONG (WINAPI *addref)(void *);
    ULONG (WINAPI *release)(void *);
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
/* Bounded concatenation of registry key components. */
static int key_join(WCHAR *out,size_t cap,const WCHAR *const *parts,unsigned count)
{
    size_t at=0;
    for(unsigned i=0;i<count;i++) for(const WCHAR *p=parts[i];*p;p++) { if(at+1>=cap)return 0;out[at++]=*p; }
    out[at]=0;return 1;
}
/* GetClassFile's extension subset, then the class's role. Microsoft
 * "Creating Briefcase Reconcilers" and KB Q160892 / the Jet 3.5 replication
 * overview: CLSID\{file class}\Roles\Reconciler and \Roles\NotifyReplica
 * hold the handler CLSID as their default value. */
static HRESULT role_class(const WCHAR *document,const WCHAR *role,WCHAR *role_id,CLSID *out)
{
    const WCHAR *ext=wcsrchr(document,'.'),*slash=wcsrchr(document,'\\');
    if(!ext || (slash && ext<slash))return REGDB_E_CLASSNOTREG;
    WCHAR progid[256],key[512],id[64];LONG e=reg_string(HKEY_CLASSES_ROOT,ext,progid,256);
    if(e)return REGDB_E_CLASSNOTREG;
    if(wcslen(progid)>240)return E_INVALIDARG;
    const WCHAR *clsid_key[]={progid,L"\\CLSID"};
    if(!key_join(key,ARRAY_SIZE(key),clsid_key,2))return E_INVALIDARG;
    e=reg_string(HKEY_CLASSES_ROOT,key,id,64);if(e)return REGDB_E_CLASSNOTREG;
    CLSID document_class;HRESULT hr=CLSIDFromString(id,&document_class);if(FAILED(hr))return hr;
    const WCHAR *role_key[]={L"CLSID\\",id,L"\\Roles\\",role};
    if(!key_join(key,ARRAY_SIZE(key),role_key,4))return E_INVALIDARG;
    e=reg_string(HKEY_CLASSES_ROOT,key,role_id,64);
    return e?REGDB_E_CLASSNOTREG:CLSIDFromString(role_id,out);
}
/* HKCR\CLSID\{reconciler}\SingleChangeHook enables RECONCILEF_ONLYYOUWERECHANGED. */
static int single_change_hook(const WCHAR *reconciler_id)
{
    WCHAR key[128];HKEY opened;
    const WCHAR *parts[]={L"CLSID\\",reconciler_id,L"\\SingleChangeHook"};
    if(!key_join(key,ARRAY_SIZE(key),parts,3) || RegOpenKeyExW(HKEY_CLASSES_ROOT,key,0,KEY_QUERY_VALUE,&opened))return 0;
    RegCloseKey(opened);return 1;
}
/* An in-process object loaded from one file. The initiator prefers
 * IPersistFile, then IPersistStorage (Microsoft, Reconciling Embedded Objects). */
struct bc_unknown_vtable {
    HRESULT (WINAPI *query)(void *,REFIID,void **);
    ULONG (WINAPI *addref)(void *);
    ULONG (WINAPI *release)(void *);
};
struct bc_unknown { const struct bc_unknown_vtable *lpVtbl; };
struct bc_loaded { struct bc_unknown *object; IPersistFile *file; IPersistStorage *persist; IStorage *storage; };
static HRESULT load_object(const CLSID *cls,const IID *iid,const WCHAR *path,DWORD mode,struct bc_loaded *l)
{
    memset(l,0,sizeof(*l));
    HRESULT hr=CoCreateInstance(cls,NULL,CLSCTX_INPROC_SERVER,iid,(void**)&l->object);
    if(FAILED(hr)){l->object=NULL;return hr;}
    hr=l->object->lpVtbl->query(l->object,&IID_IPersistFile,(void**)&l->file);
    if(SUCCEEDED(hr))return IPersistFile_Load(l->file,path,mode);
    l->file=NULL;
    hr=l->object->lpVtbl->query(l->object,&IID_IPersistStorage,(void**)&l->persist);
    if(FAILED(hr)){l->persist=NULL;return hr;}
    hr=StgOpenStorage(path,NULL,mode,NULL,0,&l->storage);
    if(FAILED(hr)){l->storage=NULL;return hr;}
    return IPersistStorage_Load(l->persist,l->storage);
}
static void unload_object(struct bc_loaded *l)
{
    if(l->file)IPersistFile_Release(l->file);
    if(l->persist)IPersistStorage_Release(l->persist);
    if(l->storage)IStorage_Release(l->storage);
    if(l->object)l->object->lpVtbl->release(l->object);
    memset(l,0,sizeof(*l));
}
/* Saves the loaded object's state to a new file. */
static HRESULT save_object(struct bc_loaded *l,const WCHAR *output)
{
    if(l->file)return IPersistFile_Save(l->file,output,FALSE);
    IStorage *destination=NULL;
    HRESULT hr=StgCreateDocfile(output,STGM_CREATE|STGM_READWRITE|STGM_SHARE_EXCLUSIVE,0,&destination);
    if(SUCCEEDED(hr))hr=IPersistStorage_Save(l->persist,destination,FALSE);
    if(SUCCEEDED(hr))hr=IStorage_Commit(destination,STGC_DEFAULT);
    if(SUCCEEDED(hr))hr=IPersistStorage_SaveCompleted(l->persist,NULL);
    if(destination)IStorage_Release(destination);
    return hr;
}
static HRESULT reconcile(const WCHAR *document,const WCHAR *source,const WCHAR *other,const WCHAR *output)
{
    if(GetFileAttributesW(output)!=INVALID_FILE_ATTRIBUTES)return STG_E_FILEALREADYEXISTS;
    CLSID cls;WCHAR id[64];HRESULT hr=role_class(document,L"Reconciler",id,&cls);
    struct bc_loaded l={0};IMoniker *moniker=NULL;
    bc_initiator initiator={&initiator_vtable,1,NULL};
    if(SUCCEEDED(hr))hr=load_object(&cls,&bc_iid_object,source,STGM_READWRITE|STGM_SHARE_EXCLUSIVE,&l);
    bc_object *object=(bc_object *)l.object;
    if(SUCCEEDED(hr))hr=CreateFileMoniker(other,&moniker);
    LONG index=-1;
    if(SUCCEEDED(hr))hr=object->lpVtbl->reconcile(object,&initiator,0,NULL,NULL,1,&moniker,&index,NULL,NULL);
    /* No partial result or request to update originals is accepted. The
     * native model alone owns publication and content revalidation. */
    if(hr!=S_OK && SUCCEEDED(hr))hr=E_FAIL;
    if(SUCCEEDED(hr) && (index < -1 || index > 1))hr=E_UNEXPECTED;
    if(SUCCEEDED(hr) && index==1) {
        if(l.file){IPersistFile_Release(l.file);l.file=NULL;}
        if(l.persist){IPersistStorage_HandsOffStorage(l.persist);IPersistStorage_Release(l.persist);l.persist=NULL;}
        if(l.storage){IStorage_Release(l.storage);l.storage=NULL;}
        if(!CopyFileW(other,output,TRUE))hr=HRESULT_FROM_WIN32(GetLastError());
    } else if(SUCCEEDED(hr))hr=save_object(&l,output);
    if(initiator.abort)IUnknown_Release(initiator.abort);
    if(moniker)IMoniker_Release(moniker);
    unload_object(&l);
    if(FAILED(hr))DeleteFileW(output);
    return hr;
}
/* SingleChangeHook: Reconcile with RECONCILEF_ONLYYOUWERECHANGED and
 * RECONCILEF_YOUMAYDOTHEUPDATES on the changed replica; the moniker names
 * the unchanged one. REC_S_IDIDTHEUPDATES (index -1) means the reconciler
 * updated it; S_FALSE asks for the bit copy, and S_OK (which the contract
 * forbids here) gets the same documented default. No source save follows. */
#define BC_REC_S_IDIDTHEUPDATES ((HRESULT)0x00041000)
#define BC_RECONCILEF_YOUMAYDOTHEUPDATES 0x20u
#define BC_RECONCILEF_ONLYYOUWERECHANGED 0x40u
#define BC_FALLBACK ((HRESULT)0x00041100)   /* private: no hook, bit copy */
static HRESULT propagate(const WCHAR *document,const WCHAR *changed,const WCHAR *unchanged)
{
    CLSID cls;WCHAR id[64];HRESULT hr=role_class(document,L"Reconciler",id,&cls);
    if(hr==REGDB_E_CLASSNOTREG || (SUCCEEDED(hr) && !single_change_hook(id)))return BC_FALLBACK;
    struct bc_loaded l={0};IMoniker *moniker=NULL;
    bc_initiator initiator={&initiator_vtable,1,NULL};
    if(SUCCEEDED(hr))hr=load_object(&cls,&bc_iid_object,changed,STGM_READWRITE|STGM_SHARE_EXCLUSIVE,&l);
    bc_object *object=(bc_object *)l.object;
    if(SUCCEEDED(hr))hr=CreateFileMoniker(unchanged,&moniker);
    LONG index=-1;
    if(SUCCEEDED(hr))hr=object->lpVtbl->reconcile(object,&initiator,
        BC_RECONCILEF_ONLYYOUWERECHANGED|BC_RECONCILEF_YOUMAYDOTHEUPDATES,NULL,NULL,1,&moniker,&index,NULL,NULL);
    if(hr==S_FALSE || hr==S_OK)hr=BC_FALLBACK;
    else if(hr==BC_REC_S_IDIDTHEUPDATES)hr=index==-1?S_OK:E_UNEXPECTED;
    else if(SUCCEEDED(hr))hr=E_FAIL;   /* REC_S_NOTCOMPLETE*: nothing is propagated */
    if(initiator.abort)IUnknown_Release(initiator.abort);
    if(moniker)IMoniker_Release(moniker);
    unload_object(&l);
    return hr;
}
/* INotifyReplica::YouAreAReplica when a replica joins the Briefcase. A
 * dirty object saves its new state to output (when one is given). */
typedef struct bc_notify bc_notify;
struct bc_notify_vtable {
    HRESULT (WINAPI *query)(void *,REFIID,void **);
    ULONG (WINAPI *addref)(void *);
    ULONG (WINAPI *release)(void *);
    HRESULT (WINAPI *replica)(bc_notify *,ULONG,IMoniker **);
};
struct bc_notify { const struct bc_notify_vtable *lpVtbl; };
static const IID bc_iid_notify={0x99180163,0xda16,0x101a,{0x93,0x5c,0x44,0x45,0x53,0x54,0,0}};
#define BC_NOTHING_SAVED ((HRESULT)0x00041101)   /* private: notified, clean */
static HRESULT notify(const WCHAR *document,const WCHAR *replica,const WCHAR *other,const WCHAR *output)
{
    if(output && GetFileAttributesW(output)!=INVALID_FILE_ATTRIBUTES)return STG_E_FILEALREADYEXISTS;
    CLSID cls;WCHAR id[64];HRESULT hr=role_class(document,L"NotifyReplica",id,&cls);
    if(FAILED(hr))return hr;
    struct bc_loaded l={0};IMoniker *moniker=NULL;
    hr=load_object(&cls,&bc_iid_notify,replica,output?STGM_READWRITE|STGM_SHARE_EXCLUSIVE:STGM_READ|STGM_SHARE_DENY_WRITE,&l);
    bc_notify *object=(bc_notify *)l.object;
    if(SUCCEEDED(hr))hr=CreateFileMoniker(other,&moniker);
    if(SUCCEEDED(hr))hr=object->lpVtbl->replica(object,1,&moniker);
    if(hr!=S_OK && SUCCEEDED(hr))hr=E_UNEXPECTED;
    if(SUCCEEDED(hr)) {
        HRESULT dirty=!output?S_FALSE:l.file?IPersistFile_IsDirty(l.file):IPersistStorage_IsDirty(l.persist);
        if(dirty==S_OK)hr=save_object(&l,output);
        else if(dirty==S_FALSE)hr=BC_NOTHING_SAVED;
        else hr=FAILED(dirty)?dirty:E_UNEXPECTED;
    }
    if(moniker)IMoniker_Release(moniker);
    unload_object(&l);
    if(FAILED(hr) && output)DeleteFileW(output);
    return hr;
}
/* Exit status for the native bridge: 0 done, 2 no handler (bit copy or
 * nothing to notify), 5 notified without new state, 3 failure. */
static int exit_status(HRESULT hr)
{
    return hr==REGDB_E_CLASSNOTREG || hr==BC_FALLBACK ? 2 : hr==BC_NOTHING_SAVED ? 5 : FAILED(hr) ? 3 : 0;
}
#ifndef CIUKI_RECONCILE_HOST
static int reconcile_main(int argc,WCHAR **argv)
{
    int mode=argc==5 && argv[1][0]!='/' ? 0 : argc==5 && !wcscmp(argv[1],L"/propagate") ? 1 :
             argc==6 && !wcscmp(argv[1],L"/notify") ? 2 : -1;
    if(mode<0)return 3;
    HRESULT hr=CoInitializeEx(NULL,COINIT_APARTMENTTHREADED);
    if(FAILED(hr))return 3;
    hr=mode==0 ? reconcile(argv[1],argv[2],argv[3],argv[4]) : mode==1 ? propagate(argv[2],argv[3],argv[4]) :
       notify(argv[2],argv[3],argv[4],wcscmp(argv[5],L"-")?argv[5]:NULL);
    CoUninitialize();
    return exit_status(hr);
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE previous,WCHAR *command,int show)
{
    (void)instance;(void)previous;(void)command;(void)show;
    int argc;WCHAR **argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!argv)return 3;
    int result=reconcile_main(argc,argv);LocalFree(argv);return result;
}
#endif
