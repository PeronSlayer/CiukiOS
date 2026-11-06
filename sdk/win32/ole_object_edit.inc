/* OLE editing loop shared with the provider-boundary host fixture. MIT */
static HRESULT edit_object(struct object_site *site)
{
    DWORD connection=0;HRESULT hr=IOleObject_Advise(site->object,&site->sink,&connection);
    if(SUCCEEDED(hr))hr=OleRun((IUnknown*)site->object);
    RECT rect={0,0,640,480};
    if(SUCCEEDED(hr))hr=IOleObject_DoVerb(site->object,OLEIVERB_OPEN,NULL,&site->site,0,GetDesktopWindow(),&rect);
    /* This success-severity status means that no editor was opened. */
    if(hr==OLEOBJ_S_CANNOT_DOVERB_NOW)hr=E_FAIL;
    while(SUCCEEDED(hr) && !site->closed) {
        MSG message;
        while(PeekMessageW(&message,NULL,0,0,PM_REMOVE)) {
            if(message.message==WM_QUIT){hr=E_ABORT;break;}
            TranslateMessage(&message);DispatchMessageW(&message);
        }
        if(SUCCEEDED(hr) && !site->closed)Sleep(10);
    }
    if(connection)IOleObject_Unadvise(site->object,connection);
    return FAILED(hr)?hr:site->save_error;
}
