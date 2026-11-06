/* OLE operations shared with the host COM contract fixture.
 * All functions have private linkage. SPDX-License-Identifier: MIT */
static HRESULT ole_prepare(const WCHAR *mode,const WCHAR *input,IOleClientSite *site,
                           IStorage *storage,IOleObject **object)
{
    if(!wcscmp(mode,L"embed"))
        return OleCreateFromFile(&CLSID_NULL,input,&IID_IOleObject,OLERENDER_DRAW,NULL,site,storage,(void**)object);
    if(!wcscmp(mode,L"link"))
        return OleCreateLinkToFile(input,&IID_IOleObject,OLERENDER_DRAW,NULL,site,storage,(void**)object);
    if(!wcscmp(mode,L"new")) {
        CLSID cls;HRESULT hr=CLSIDFromString(input,&cls);
        return FAILED(hr)?hr:OleCreate(&cls,&IID_IOleObject,OLERENDER_DRAW,NULL,site,storage,(void**)object);
    }
    if(wcscmp(mode,L"edit") && wcscmp(mode,L"update"))return E_INVALIDARG;
    HRESULT hr=ole_read_storage(input,storage);
    if(SUCCEEDED(hr))hr=OleLoad(storage,&IID_IOleObject,site,(void**)object);
    if(SUCCEEDED(hr) && !wcscmp(mode,L"update")) {
        IOleLink *link=NULL;hr=IOleObject_QueryInterface(*object,&IID_IOleLink,(void**)&link);
        if(SUCCEEDED(hr)){hr=IOleLink_Update(link,NULL);IOleLink_Release(link);}
    }
    return hr;
}
