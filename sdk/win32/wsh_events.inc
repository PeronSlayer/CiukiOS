/* WSH connection-point events forwarded to the real ActiveScript dispatch.
 * Authored, LGPL-2.1-or-later. Private to the pinned host. */
#include "activscp.h"
#include "ocidl.h"
extern IActiveScript *ciuki_active_script;
struct ciuki_sink {
    IDispatch iface;LONG refs;IID iid;BSTR prefix;
    IUnknown *identity;IDispatch *script;ITypeInfo *events;
    IConnectionPoint *point;DWORD cookie;struct ciuki_sink *next;
};
static struct ciuki_sink *ciuki_sinks;
static struct ciuki_sink *ciuki_sink_from(IDispatch *iface)
{return CONTAINING_RECORD(iface,struct ciuki_sink,iface);}
static HRESULT WINAPI ciuki_sink_query(IDispatch *iface,REFIID iid,void **out)
{
    if(!out)return E_POINTER;*out=NULL;
    if(!IsEqualIID(iid,&IID_IUnknown)&&!IsEqualIID(iid,&IID_IDispatch)&&!IsEqualIID(iid,&ciuki_sink_from(iface)->iid))return E_NOINTERFACE;
    *out=iface;IDispatch_AddRef(iface);return S_OK;
}
static ULONG WINAPI ciuki_sink_addref(IDispatch *iface)
{return InterlockedIncrement(&ciuki_sink_from(iface)->refs);}
static ULONG WINAPI ciuki_sink_release(IDispatch *iface)
{
    struct ciuki_sink *s=ciuki_sink_from(iface);LONG refs=InterlockedDecrement(&s->refs);
    if(!refs){if(s->point)IConnectionPoint_Release(s->point);if(s->identity)IUnknown_Release(s->identity);
        if(s->script)IDispatch_Release(s->script);if(s->events)ITypeInfo_Release(s->events);SysFreeString(s->prefix);free(s);}
    return refs;
}
static HRESULT WINAPI ciuki_sink_count(IDispatch *iface,UINT *out)
{(void)iface;if(!out)return E_POINTER;*out=1;return S_OK;}
static HRESULT WINAPI ciuki_sink_type(IDispatch *iface,UINT index,LCID locale,ITypeInfo **out)
{(void)locale;if(!out)return E_POINTER;*out=NULL;if(index)return DISP_E_BADINDEX;*out=ciuki_sink_from(iface)->events;ITypeInfo_AddRef(*out);return S_OK;}
static HRESULT WINAPI ciuki_sink_names(IDispatch *iface,REFIID iid,LPOLESTR *names,UINT count,LCID locale,DISPID *ids)
{(void)iid;(void)locale;return ITypeInfo_GetIDsOfNames(ciuki_sink_from(iface)->events,names,count,ids);}
static HRESULT WINAPI ciuki_sink_invoke(IDispatch *iface,DISPID id,REFIID iid,LCID locale,WORD flags,
                                      DISPPARAMS *parameters,VARIANT *result,EXCEPINFO *exception,UINT *arg_error)
{
    (void)iid;struct ciuki_sink *s=ciuki_sink_from(iface);BSTR event=NULL;UINT found=0;
    HRESULT hr=ITypeInfo_GetNames(s->events,id,&event,1,&found);
    if(FAILED(hr)||!found)return FAILED(hr)?hr:DISP_E_MEMBERNOTFOUND;
    UINT p=SysStringLen(s->prefix),n=SysStringLen(event);
    BSTR name=SysAllocStringLen(NULL,p+n);
    if(!name){SysFreeString(event);return E_OUTOFMEMORY;}
    memcpy(name,s->prefix,p*sizeof(WCHAR));memcpy(name+p,event,(n+1)*sizeof(WCHAR));SysFreeString(event);
    DISPID handler;hr=IDispatch_GetIDsOfNames(s->script,&IID_NULL,&name,1,locale,&handler);SysFreeString(name);
    /* Unhandled source events are permitted. */
    if(hr==DISP_E_UNKNOWNNAME)return S_OK;
    if(SUCCEEDED(hr))hr=IDispatch_Invoke(s->script,handler,&IID_NULL,locale,flags,parameters,result,exception,arg_error);
    return hr;
}
static const IDispatchVtbl ciuki_sink_vtable={ciuki_sink_query,ciuki_sink_addref,ciuki_sink_release,
    ciuki_sink_count,ciuki_sink_type,ciuki_sink_names,ciuki_sink_invoke};
static HRESULT ciuki_connect(IDispatch *object,BSTR prefix)
{
    if(!object||!prefix||!ciuki_active_script)return E_INVALIDARG;
    struct ciuki_sink *s=calloc(1,sizeof(*s));if(!s)return E_OUTOFMEMORY;
    s->iface.lpVtbl=&ciuki_sink_vtable;s->refs=1;s->prefix=SysAllocString(prefix);
    HRESULT hr=s->prefix?IDispatch_QueryInterface(object,&IID_IUnknown,(void**)&s->identity):E_OUTOFMEMORY;
    IProvideClassInfo2 *info=NULL;ITypeInfo *class_info=NULL;IConnectionPointContainer *container=NULL;
    if(SUCCEEDED(hr))hr=IDispatch_QueryInterface(object,&IID_IProvideClassInfo2,(void**)&info);
    if(SUCCEEDED(hr))hr=IProvideClassInfo2_GetGUID(info,GUIDKIND_DEFAULT_SOURCE_DISP_IID,&s->iid);
    if(SUCCEEDED(hr))hr=IProvideClassInfo2_GetClassInfo(info,&class_info);
    if(SUCCEEDED(hr)) {
        TYPEATTR *attr;hr=ITypeInfo_GetTypeAttr(class_info,&attr);
        if(SUCCEEDED(hr)) {
            UINT count=attr->cImplTypes;ITypeInfo_ReleaseTypeAttr(class_info,attr);hr=E_NOINTERFACE;
            for(UINT i=0;i<count && !s->events;i++) {
                HREFTYPE ref;ITypeInfo *type=NULL;TYPEATTR *candidate;
                if(FAILED(ITypeInfo_GetRefTypeOfImplType(class_info,i,&ref))||FAILED(ITypeInfo_GetRefTypeInfo(class_info,ref,&type)))continue;
                if(SUCCEEDED(ITypeInfo_GetTypeAttr(type,&candidate))) {
                    BOOL match=IsEqualIID(&candidate->guid,&s->iid);ITypeInfo_ReleaseTypeAttr(type,candidate);
                    if(match){s->events=type;hr=S_OK;continue;}
                }
                ITypeInfo_Release(type);
            }
        }
    }
    if(SUCCEEDED(hr))hr=IActiveScript_GetScriptDispatch(ciuki_active_script,NULL,&s->script);
    if(SUCCEEDED(hr))hr=IDispatch_QueryInterface(object,&IID_IConnectionPointContainer,(void**)&container);
    if(SUCCEEDED(hr))hr=IConnectionPointContainer_FindConnectionPoint(container,&s->iid,&s->point);
    if(SUCCEEDED(hr))hr=IConnectionPoint_Advise(s->point,(IUnknown*)&s->iface,&s->cookie);
    if(container)IConnectionPointContainer_Release(container);if(class_info)ITypeInfo_Release(class_info);if(info)IProvideClassInfo2_Release(info);
    if(FAILED(hr))ciuki_sink_release(&s->iface);
    else{s->next=ciuki_sinks;ciuki_sinks=s;}
    return hr;
}
static HRESULT ciuki_disconnect(IDispatch *object)
{
    IUnknown *identity=NULL;HRESULT hr=object?IDispatch_QueryInterface(object,&IID_IUnknown,(void**)&identity):E_POINTER;
    if(FAILED(hr))return hr;
    for(struct ciuki_sink **p=&ciuki_sinks;*p;) {
        struct ciuki_sink *s=*p;if(s->identity!=identity){p=&s->next;continue;}
        *p=s->next;IConnectionPoint_Unadvise(s->point,s->cookie);ciuki_sink_release(&s->iface);
    }
    IUnknown_Release(identity);return S_OK;
}
void ciuki_disconnect_all(void)
{
    while(ciuki_sinks){struct ciuki_sink *s=ciuki_sinks;ciuki_sinks=s->next;
        IConnectionPoint_Unadvise(s->point,s->cookie);ciuki_sink_release(&s->iface);}
}
