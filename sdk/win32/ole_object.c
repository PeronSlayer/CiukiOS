/* WordPad Create-from-File worker over the installed OLE implementation.
 * Authored, SPDX-License-Identifier: MIT. Outputs stay private until native
 * validation completes. OLE1 object data is the RTF \objdata interchange. */
#define COBJMACROS
#include <windows.h>
#include <ole2.h>
#include <shellapi.h>
#include <stdlib.h>
#include <stdio.h>
#include <wchar.h>
struct output_stream {OLESTREAM stream;HANDLE file;DWORD bytes,error;};
static DWORD CALLBACK stream_get(OLESTREAM *stream,char *bytes,DWORD count)
{
    struct output_stream *in=(struct output_stream*)stream;DWORD got=0;
    if(count>(16u<<20)-in->bytes){in->error=ERROR_FILE_TOO_LARGE;return 0;}
    if(!ReadFile(in->file,bytes,count,&got,NULL)){in->error=GetLastError();return 0;}
    in->bytes+=got;return got;
}
static DWORD CALLBACK stream_put(OLESTREAM *stream,char *bytes,DWORD count)
{
    struct output_stream *out=(struct output_stream*)stream;DWORD wrote=0;
    if(count>(16u<<20)-out->bytes){out->error=ERROR_FILE_TOO_LARGE;return 0;}
    if(!WriteFile(out->file,bytes,count,&wrote,NULL)||wrote!=count){out->error=GetLastError();if(!out->error)out->error=ERROR_WRITE_FAULT;return 0;}
    out->bytes+=wrote;return wrote;
}
static OLESTREAMVTBL stream_vtable={stream_get,stream_put};
/* Out-of-place editing uses the standard client site and close notification.
 * The native owner pumps its own window while this worker pumps COM messages. */
struct object_site {
    IOleClientSite site;IAdviseSink sink;LONG refs;int closed;
    IOleObject *object;IStorage *storage;HRESULT save_error;
};
static HRESULT WINAPI site_query(IOleClientSite *iface,REFIID iid,void **out)
{
    struct object_site *s=(struct object_site*)iface;
    if(!out)return E_POINTER;*out=NULL;
    if(IsEqualIID(iid,&IID_IUnknown)||IsEqualIID(iid,&IID_IOleClientSite))*out=&s->site;
    else if(IsEqualIID(iid,&IID_IAdviseSink))*out=&s->sink;
    else return E_NOINTERFACE;
    s->refs++;return S_OK;
}
static ULONG WINAPI site_ref(IOleClientSite *iface){return ++((struct object_site*)iface)->refs;}
static ULONG WINAPI site_release(IOleClientSite *iface){return --((struct object_site*)iface)->refs;}
static HRESULT site_save(struct object_site *s)
{
    if(!s->object||!s->storage)return E_PENDING;
    IPersistStorage *p=NULL;HRESULT hr=IOleObject_QueryInterface(s->object,&IID_IPersistStorage,(void**)&p);
    if(SUCCEEDED(hr))hr=OleSave(p,s->storage,TRUE);
    if(SUCCEEDED(hr))hr=IPersistStorage_SaveCompleted(p,NULL);
    if(p)IPersistStorage_Release(p);
    if(SUCCEEDED(hr))hr=IStorage_Commit(s->storage,STGC_DEFAULT);
    if(FAILED(hr))s->save_error=hr;return hr;
}
static HRESULT WINAPI site_save_object(IOleClientSite *iface){return site_save((struct object_site*)iface);}
static HRESULT WINAPI site_moniker(IOleClientSite *iface,DWORD assign,DWORD which,IMoniker **out)
{(void)iface;(void)assign;(void)which;if(!out)return E_POINTER;*out=NULL;return E_NOTIMPL;}
static HRESULT WINAPI site_container(IOleClientSite *iface,IOleContainer **out)
{(void)iface;if(!out)return E_POINTER;*out=NULL;return E_NOINTERFACE;}
static HRESULT WINAPI site_show(IOleClientSite *iface){(void)iface;return S_OK;}
static HRESULT WINAPI site_visible(IOleClientSite *iface,BOOL visible)
{if(!visible)((struct object_site*)iface)->closed=1;return S_OK;}
static HRESULT WINAPI site_layout(IOleClientSite *iface){(void)iface;return E_NOTIMPL;}
static const IOleClientSiteVtbl site_vtable={site_query,site_ref,site_release,site_save_object,site_moniker,site_container,site_show,site_visible,site_layout};
static struct object_site *from_sink(IAdviseSink *sink){return CONTAINING_RECORD(sink,struct object_site,sink);}
static HRESULT WINAPI sink_query(IAdviseSink *sink,REFIID iid,void **out){return site_query(&from_sink(sink)->site,iid,out);}
static ULONG WINAPI sink_ref(IAdviseSink *sink){return site_ref(&from_sink(sink)->site);}
static ULONG WINAPI sink_release(IAdviseSink *sink){return site_release(&from_sink(sink)->site);}
static void WINAPI sink_data(IAdviseSink *sink,FORMATETC *format,STGMEDIUM *medium){(void)sink;(void)format;(void)medium;}
static void WINAPI sink_view(IAdviseSink *sink,DWORD aspect,LONG index){(void)sink;(void)aspect;(void)index;}
static void WINAPI sink_rename(IAdviseSink *sink,IMoniker *moniker){(void)sink;(void)moniker;}
static void WINAPI sink_save(IAdviseSink *sink){(void)sink;}
static void WINAPI sink_close(IAdviseSink *sink){from_sink(sink)->closed=1;}
static const IAdviseSinkVtbl sink_vtable={sink_query,sink_ref,sink_release,sink_data,sink_view,sink_rename,sink_save,sink_close};
static HRESULT ole_read_storage(const WCHAR *path,IStorage *storage)
{
    struct output_stream input={{&stream_vtable},INVALID_HANDLE_VALUE,0,0};
    input.file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if(input.file==INVALID_HANDLE_VALUE)return HRESULT_FROM_WIN32(GetLastError());
    DWORD n=GetFileSize(input.file,NULL);HRESULT hr=n>0 && n<=(16u<<20)?S_OK:E_INVALIDARG;
    if(SUCCEEDED(hr))hr=OleConvertOLESTREAMToIStorage(&input.stream,storage,NULL);
    if(input.error && SUCCEEDED(hr))hr=E_FAIL;
    CloseHandle(input.file);return hr;
}
#include "ciuki_ole_ops.inc"
#include "ole_object_edit.inc"
static int list_classes(const WCHAR *path)
{
    HKEY classes;LONG error=RegOpenKeyExW(HKEY_CLASSES_ROOT,L"CLSID",0,KEY_READ,&classes);
    if(error)return 3;
    HANDLE file=CreateFileW(path,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file==INVALID_HANDLE_VALUE){RegCloseKey(classes);return 3;}
    unsigned count=0;
    for(DWORD index=0;count<31;index++) {
        WCHAR id[40],key[96],name[160];DWORD n=ARRAY_SIZE(id),type,bytes=sizeof(name);HKEY item;
        error=RegEnumKeyExW(classes,index,id,&n,NULL,NULL,NULL,NULL);
        if(error==ERROR_NO_MORE_ITEMS){error=0;break;}if(error)break;
        CLSID cls;if(FAILED(CLSIDFromString(id,&cls)))continue;
        _snwprintf(key,ARRAY_SIZE(key),L"%s\\NotInsertable",id);
        if(!RegOpenKeyExW(classes,key,0,KEY_READ,&item)){RegCloseKey(item);continue;}
        _snwprintf(key,ARRAY_SIZE(key),L"%s\\Insertable",id);
        if(RegOpenKeyExW(classes,key,0,KEY_READ,&item))continue;RegCloseKey(item);
        if(RegOpenKeyExW(classes,id,0,KEY_QUERY_VALUE,&item))continue;
        LONG e=RegQueryValueExW(item,NULL,NULL,&type,(BYTE*)name,&bytes);RegCloseKey(item);
        if(e||type!=REG_SZ||bytes<2||bytes>sizeof(name)||(bytes&1)||name[bytes/2-1]||!name[0])continue;
        if(wcspbrk(name,L"\t\r\n"))continue;
        char row[640];int a=WideCharToMultiByte(CP_UTF8,0,id,-1,row,sizeof(row),NULL,NULL);
        if(a<=0)continue;row[a-1]='\t';
        int b=WideCharToMultiByte(CP_UTF8,0,name,-1,row+a,sizeof(row)-a,NULL,NULL);
        if(b<=0)continue;row[a+b-1]='\n';DWORD wrote;
        if(!WriteFile(file,row,a+b,&wrote,NULL)||wrote!=(DWORD)(a+b)){error=ERROR_WRITE_FAULT;break;}count++;
    }
    if(!FlushFileBuffers(file))error=ERROR_WRITE_FAULT;
    if(!CloseHandle(file))error=ERROR_WRITE_FAULT;RegCloseKey(classes);
    if(error)DeleteFileW(path);return error?3:0;
}

static int object_main(int argc,WCHAR **argv)
{
    const WCHAR *mode=L"embed";
    if(argc==5){mode=argv[1];argv++;argc--;}
    if(argc!=4)return 3;
    if(!wcscmp(mode,L"list"))return list_classes(argv[2]);
    if(GetFileAttributesW(argv[2])!=INVALID_FILE_ATTRIBUTES||GetFileAttributesW(argv[3])!=INVALID_FILE_ATTRIBUTES)return 3;
    HRESULT hr=OleInitialize(NULL);if(FAILED(hr))return 3;
    ILockBytes *memory=NULL;IStorage *storage=NULL;IOleObject *object=NULL;IPersistStorage *persist=NULL;IViewObject *view=NULL;
    HDC dc=NULL;HENHMETAFILE emf=NULL;HANDLE picture=INVALID_HANDLE_VALUE;
    struct output_stream data={{&stream_vtable},INVALID_HANDLE_VALUE,0,0};
    hr=CreateILockBytesOnHGlobal(NULL,TRUE,&memory);
    if(SUCCEEDED(hr))hr=StgCreateDocfileOnILockBytes(memory,STGM_CREATE|STGM_READWRITE|STGM_SHARE_EXCLUSIVE,0,&storage);
    struct object_site site={{&site_vtable},{&sink_vtable},1,0,NULL,storage,S_OK};
    if(SUCCEEDED(hr))hr=ole_prepare(mode,argv[1],&site.site,storage,&object);
    site.object=object;
    if(SUCCEEDED(hr))hr=IOleObject_SetHostNames(object,L"CiukiOS WordPad",L"Document");
    if(SUCCEEDED(hr) && (!wcscmp(mode,L"new")||!wcscmp(mode,L"edit")))hr=edit_object(&site);
    if(SUCCEEDED(hr))hr=IOleObject_QueryInterface(object,&IID_IPersistStorage,(void**)&persist);
    if(SUCCEEDED(hr))hr=OleSave(persist,storage,TRUE);
    if(SUCCEEDED(hr))hr=IPersistStorage_SaveCompleted(persist,NULL);
    if(SUCCEEDED(hr))hr=IStorage_Commit(storage,STGC_DEFAULT);
    SIZEL extent={0};if(SUCCEEDED(hr))hr=IOleObject_GetExtent(object,DVASPECT_CONTENT,&extent);
    if(SUCCEEDED(hr) && (extent.cx<=0||extent.cy<=0||extent.cx>54186||extent.cy>54186))hr=E_INVALIDARG;
    RECT frame={0,0,extent.cx,extent.cy},rect={0,0,(extent.cx*96+2539)/2540,(extent.cy*96+2539)/2540};
    if(SUCCEEDED(hr)) {
        dc=CreateEnhMetaFileW(NULL,NULL,&frame,L"CiukiOS WordPad\0OLE presentation\0");
        if(!dc)hr=E_FAIL;
    }
    if(SUCCEEDED(hr))hr=IOleObject_QueryInterface(object,&IID_IViewObject,(void**)&view);
    if(SUCCEEDED(hr)) {
        RECTL bounds={rect.left,rect.top,rect.right,rect.bottom};
        hr=IViewObject_Draw(view,DVASPECT_CONTENT,-1,NULL,NULL,NULL,dc,&bounds,&bounds,NULL,0);
    }
    if(dc){emf=CloseEnhMetaFile(dc);dc=NULL;if(!emf && SUCCEEDED(hr))hr=E_FAIL;}
    if(SUCCEEDED(hr)) {
        UINT n=GetEnhMetaFileBits(emf,0,NULL);BYTE *bytes=n && n<=(16u<<20)?malloc(n):NULL;
        if(!bytes)hr=n?E_OUTOFMEMORY:E_FAIL;
        else {
            if(GetEnhMetaFileBits(emf,n,bytes)!=n)hr=E_FAIL;
            if(SUCCEEDED(hr)) {
                picture=CreateFileW(argv[3],GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
                DWORD wrote=0;
                if(picture==INVALID_HANDLE_VALUE||!WriteFile(picture,bytes,n,&wrote,NULL)||wrote!=n||!FlushFileBuffers(picture))hr=E_FAIL;
            }
            free(bytes);
        }
    }
    if(SUCCEEDED(hr)) {
        data.file=CreateFileW(argv[2],GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
        if(data.file==INVALID_HANDLE_VALUE)hr=HRESULT_FROM_WIN32(GetLastError());
        else hr=OleConvertIStorageToOLESTREAM(storage,&data.stream);
        if(SUCCEEDED(hr) && (data.error||!data.bytes||!FlushFileBuffers(data.file)))hr=E_FAIL;
    }
    if(picture!=INVALID_HANDLE_VALUE && !CloseHandle(picture) && SUCCEEDED(hr))hr=E_FAIL;
    if(data.file!=INVALID_HANDLE_VALUE && !CloseHandle(data.file) && SUCCEEDED(hr))hr=E_FAIL;
    if(emf)DeleteEnhMetaFile(emf);
    if(persist)IPersistStorage_Release(persist);
    if(view)IViewObject_Release(view);
    if(object){IOleObject_Close(object,OLECLOSE_NOSAVE);IOleObject_SetClientSite(object,NULL);IOleObject_Release(object);}
    if(storage)IStorage_Release(storage);if(memory)ILockBytes_Release(memory);
    if(FAILED(hr)){DeleteFileW(argv[2]);DeleteFileW(argv[3]);}
    OleUninitialize();return FAILED(hr)?3:0;
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE previous,WCHAR *command,int show)
{
    (void)instance;(void)previous;(void)command;(void)show;
    int argc;WCHAR **argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!argv)return 3;
    int result=object_main(argc,argv);LocalFree(argv);return result;
}
