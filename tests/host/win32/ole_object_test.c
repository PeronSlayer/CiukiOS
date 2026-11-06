/* Production OLE operation dispatch; fake COM only at the provider boundary. MIT */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <assert.h>
typedef uint16_t WCHAR;typedef int HRESULT;typedef unsigned CLSID;
typedef struct {int x;} IOleClientSite,IStorage,IOleObject,IOleLink;
static CLSID CLSID_NULL,IID_IOleObject,IID_IOleLink;
#define S_OK 0
#define E_INVALIDARG -1
#define FAILED(h) ((h)<0)
#define SUCCEEDED(h) ((h)>=0)
#define OLERENDER_DRAW 1
static int wcscmp(const WCHAR *a,const WCHAR *b){while(*a&&*a==*b){a++;b++;}return *a-*b;}
static unsigned created,linked,loaded,read_storage,updated,released,queried,new_objects;static int fail;
static IOleObject object;static IOleLink link;
static HRESULT OleCreateFromFile(const CLSID *cls,const WCHAR *file,const CLSID *iid,unsigned render,void *format,IOleClientSite *site,IStorage *storage,void **out)
{assert(cls==&CLSID_NULL&&file&&iid==&IID_IOleObject&&render==1&&!format&&site&&storage);created++;*out=&object;return fail;}
static HRESULT OleCreateLinkToFile(const WCHAR *file,const CLSID *iid,unsigned render,void *format,IOleClientSite *site,IStorage *storage,void **out)
{assert(file&&iid==&IID_IOleObject&&render==1&&!format&&site&&storage);linked++;*out=&object;return fail;}
static HRESULT CLSIDFromString(const WCHAR *text,CLSID *cls){assert(text);*cls=42;return fail;}
static HRESULT OleCreate(const CLSID *cls,const CLSID *iid,unsigned render,void *format,IOleClientSite *site,IStorage *storage,void **out)
{assert(*cls==42&&iid==&IID_IOleObject&&render==1&&!format&&site&&storage);new_objects++;*out=&object;return fail;}
static HRESULT ole_read_storage(const WCHAR *file,IStorage *storage){assert(file&&storage);read_storage++;return fail;}
static HRESULT OleLoad(IStorage *storage,const CLSID *iid,IOleClientSite *site,void **out)
{assert(storage&&iid==&IID_IOleObject&&site);loaded++;*out=&object;return fail;}
static HRESULT IOleObject_QueryInterface(IOleObject *obj,const CLSID *iid,void **out)
{assert(obj==&object&&iid==&IID_IOleLink);queried++;*out=&link;return fail;}
static HRESULT IOleLink_Update(IOleLink *obj,void *ctx){assert(obj==&link&&!ctx);updated++;return fail;}
static unsigned IOleLink_Release(IOleLink *obj){assert(obj==&link);released++;return 0;}
#include "../../../sdk/win32/ole_object_ops.inc"
int main(void)
{
    IOleClientSite site;IStorage storage;IOleObject *out=NULL;
    assert(!ole_prepare(L"embed",L"document.doc",&site,&storage,&out)&&created==1&&out==&object);
    assert(!ole_prepare(L"link",L"document.doc",&site,&storage,&out)&&linked==1);
    assert(!ole_prepare(L"new",L"clsid",&site,&storage,&out)&&new_objects==1);
    assert(!ole_prepare(L"edit",L"retained.ole",&site,&storage,&out)&&loaded==1&&read_storage==1&&!updated);
    assert(!ole_prepare(L"update",L"retained.ole",&site,&storage,&out)&&loaded==2&&updated==1&&queried==1&&released==1);
    fail=-5;assert(ole_prepare(L"new",L"clsid",&site,&storage,&out)==-5&&new_objects==1);
    assert(ole_prepare(L"update",L"retained.ole",&site,&storage,&out)==-5&&loaded==2&&updated==1);
    assert(ole_prepare(L"unknown",L"retained.ole",&site,&storage,&out)==E_INVALIDARG);
    puts("PASS OLE worker: registered creation, embed/link, retained storage load, link update and provider failures");
}
