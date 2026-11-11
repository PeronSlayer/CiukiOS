/* Authored WSH to installed Windows network/print providers. LGPL-2.1-or-later.
 * Win98 permits these components to be absent. Preserve the provider's error;
 * never report a successful mapping or an empty list for a missing provider. */
#include "winnetwk.h"
#include "winspool.h"
extern HRESULT ciuki_wsh_collection(BSTR *,ULONG,IWshCollection **);
static int ciuki_optional(VARIANT *v)
{ return !v || V_VT(v)==VT_EMPTY || (V_VT(v)==VT_ERROR && V_ERROR(v)==DISP_E_PARAMNOTFOUND); }
static HRESULT ciuki_bool(VARIANT *v,BOOL *out)
{
    *out=FALSE;if(ciuki_optional(v))return S_OK;
    VARIANT b;VariantInit(&b);HRESULT hr=VariantChangeType(&b,v,0,VT_BOOL);
    if(SUCCEEDED(hr))*out=V_BOOL(&b)!=VARIANT_FALSE;VariantClear(&b);return hr;
}
static HRESULT ciuki_text(VARIANT *v,BSTR *out)
{
    *out=NULL;if(ciuki_optional(v))return S_OK;
    VARIANT b;VariantInit(&b);HRESULT hr=VariantChangeType(&b,v,0,VT_BSTR);
    if(SUCCEEDED(hr))*out=V_BSTR(&b);return hr;
}
static HRESULT ciuki_map(DWORD type,BSTR local,BSTR remote,VARIANT *profile,VARIANT *user,VARIANT *password)
{
    if(!remote||!*remote)return E_INVALIDARG;
    BOOL update;BSTR u=NULL,p=NULL;
    HRESULT hr=ciuki_bool(profile,&update);
    if(SUCCEEDED(hr))hr=ciuki_text(user,&u);
    if(SUCCEEDED(hr))hr=ciuki_text(password,&p);
    if(SUCCEEDED(hr)) {
        HMODULE m=LoadLibraryW(L"mpr.dll");
        DWORD (WINAPI *add)(NETRESOURCEW *,LPCWSTR,LPCWSTR,DWORD)=m?(void*)GetProcAddress(m,"WNetAddConnection2W"):NULL;
        NETRESOURCEW r={0};r.dwType=type;r.lpLocalName=local&&*local?local:NULL;r.lpRemoteName=remote;
        hr=HRESULT_FROM_WIN32(add?add(&r,p,u,update?CONNECT_UPDATE_PROFILE:0):ERROR_NOT_SUPPORTED);
        if(m)FreeLibrary(m);
    }
    SysFreeString(u);SysFreeString(p);return hr;
}
static HRESULT ciuki_unmap(BSTR name,VARIANT *force,VARIANT *profile)
{
    if(!name||!*name)return E_INVALIDARG;
    BOOL f,u;HRESULT hr=ciuki_bool(force,&f);
    if(SUCCEEDED(hr))hr=ciuki_bool(profile,&u);
    if(FAILED(hr))return hr;
    HMODULE m=LoadLibraryW(L"mpr.dll");
    DWORD (WINAPI *cancel)(LPCWSTR,DWORD,BOOL)=m?(void*)GetProcAddress(m,"WNetCancelConnection2W"):NULL;
    hr=HRESULT_FROM_WIN32(cancel?cancel(name,u?CONNECT_UPDATE_PROFILE:0,f):ERROR_NOT_SUPPORTED);
    if(m)FreeLibrary(m);return hr;
}
static HRESULT ciuki_connections(DWORD type,IWshCollection **out)
{
    if(!out)return E_POINTER;*out=NULL;
    HMODULE m=LoadLibraryW(L"mpr.dll");
    DWORD (WINAPI *open_enum)(DWORD,DWORD,DWORD,NETRESOURCEW *,HANDLE *)=m?(void*)GetProcAddress(m,"WNetOpenEnumW"):NULL;
    DWORD (WINAPI *next)(HANDLE,DWORD *,void *,DWORD *)=m?(void*)GetProcAddress(m,"WNetEnumResourceW"):NULL;
    DWORD (WINAPI *close_enum)(HANDLE)=m?(void*)GetProcAddress(m,"WNetCloseEnum"):NULL;
    DWORD error=ERROR_NOT_SUPPORTED;HANDLE h=NULL;BSTR *items=NULL;ULONG count=0;
    if(open_enum&&next&&close_enum)error=open_enum(RESOURCE_CONNECTED,type,0,NULL,&h);
    while(!error) {
        DWORD n=1,bytes=65536;NETRESOURCEW *r=malloc(bytes);
        if(!r){error=ERROR_NOT_ENOUGH_MEMORY;break;}
        error=next(h,&n,r,&bytes);
        if(error==ERROR_NO_MORE_ITEMS){free(r);error=0;break;}
        if(!error) {
            if(n!=1||count>=4096){free(r);error=ERROR_INVALID_DATA;break;}
            BSTR *v=realloc(items,(count+2)*sizeof(*v));
            if(!v){free(r);error=ERROR_NOT_ENOUGH_MEMORY;break;}items=v;
            BSTR local=SysAllocString(r->lpLocalName?r->lpLocalName:L""),remote=SysAllocString(r->lpRemoteName?r->lpRemoteName:L"");
            if(!local||!remote){SysFreeString(local);SysFreeString(remote);error=ERROR_NOT_ENOUGH_MEMORY;}
            else {items[count++]=local;items[count++]=remote;}
        }
        free(r);
    }
    if(h&&close_enum)close_enum(h);if(m)FreeLibrary(m);
    HRESULT hr=error?HRESULT_FROM_WIN32(error):ciuki_wsh_collection(items,count,out);
    for(ULONG i=0;i<count;i++)SysFreeString(items[i]);free(items);return hr;
}
static HRESULT ciuki_printer(BSTR name,const char *method)
{
    if(!name||!*name)return E_INVALIDARG;
    HMODULE m=LoadLibraryW(L"winspool.drv");
    BOOL (WINAPI *call)(LPCWSTR)=m?(void*)GetProcAddress(m,method):NULL;
    HRESULT hr=call?(call(name)?S_OK:HRESULT_FROM_WIN32(GetLastError())):HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    if(m)FreeLibrary(m);return hr;
}
/* fx-bc-net7: AddWindowsPrinterConnection in its Windows 9x/Me form
 * (printer path, driver name[, port]): "the printer driver must already be
 * installed" and the method "uses the printer driver name for the printer
 * name" (https://learn.microsoft.com/en-us/previous-versions/zsdh7hkb(v=vs.85),
 * KB 297454: errors 0x80070705 unknown driver, 0x8007070A printer exists).
 * The printer is added with the network path as its port, as a Windows 98
 * network printer; AddPrinterConnection is the NT-only API this replaces.
 * A spooler without AddPrinterW/EnumPrinterDriversW reports ERROR_NOT_SUPPORTED.
 * Round 4: the spooler provides both (sdk/win32/gdi32/printing.c, driver
 * "CiukiOS native"), and a given port (LPT1..LPT3) is captured. */
static HRESULT ciuki_windows_printer(BSTR path,BSTR driver,BSTR port)
{
    if(!path||!*path)return E_INVALIDARG;
    if(!driver||!*driver)return HRESULT_FROM_WIN32(ERROR_UNKNOWN_PRINTER_DRIVER);
    HRESULT hr=S_OK;
    HMODULE m=LoadLibraryW(L"winspool.drv");
    BOOL (WINAPI *drivers)(LPWSTR,LPWSTR,DWORD,BYTE *,DWORD,DWORD *,DWORD *)=m?(void*)GetProcAddress(m,"EnumPrinterDriversW"):NULL;
    HANDLE (WINAPI *add)(LPWSTR,DWORD,BYTE *)=m?(void*)GetProcAddress(m,"AddPrinterW"):NULL;
    BOOL (WINAPI *close)(HANDLE)=m?(void*)GetProcAddress(m,"ClosePrinter"):NULL;
    if(!drivers||!add||!close)hr=HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    DWORD bytes=0,count=0;BYTE *list=NULL;
    if(SUCCEEDED(hr)&&!drivers(NULL,NULL,1,NULL,0,&bytes,&count)&&GetLastError()!=ERROR_INSUFFICIENT_BUFFER)hr=HRESULT_FROM_WIN32(GetLastError());
    if(SUCCEEDED(hr)&&bytes&&!(list=malloc(bytes)))hr=E_OUTOFMEMORY;
    if(SUCCEEDED(hr)&&bytes&&!drivers(NULL,NULL,1,list,bytes,&bytes,&count))hr=HRESULT_FROM_WIN32(GetLastError());
    if(SUCCEEDED(hr)) {
        BOOL known=FALSE;const DRIVER_INFO_1W *info=(const DRIVER_INFO_1W *)list;
        for(DWORD i=0;list&&i<count&&!known;i++)known=info[i].pName&&!wcsicmp(info[i].pName,driver);
        if(!known)hr=HRESULT_FROM_WIN32(ERROR_UNKNOWN_PRINTER_DRIVER);
    }
    if(SUCCEEDED(hr)) {
        PRINTER_INFO_2W p={0};p.pPrinterName=driver;p.pDriverName=driver;p.pPortName=path;
        p.pPrintProcessor=(LPWSTR)L"WinPrint";p.pDatatype=(LPWSTR)L"RAW";
        HANDLE h=add(NULL,2,(BYTE *)&p);
        if(!h)hr=HRESULT_FROM_WIN32(GetLastError());else close(h);
    }
    free(list);if(m)FreeLibrary(m);
    /* round 4: the optional port of the 9x form is captured to the printer
     * (Capture Printer Port: an LPT device redirected through MPR). */
    if(SUCCEEDED(hr)&&port&&*port) {
        VARIANT none;V_VT(&none)=VT_ERROR;V_ERROR(&none)=DISP_E_PARAMNOTFOUND;
        hr=ciuki_map(RESOURCETYPE_PRINT,port,path,&none,&none,&none);
    }
    return hr;
}
