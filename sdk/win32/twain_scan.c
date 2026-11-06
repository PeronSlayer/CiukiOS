/* Native Imaging's Win32 TWAIN 1.x worker. Authored, MIT. */
#ifndef CIUKI_TWAIN_HOST
#include <windows.h>
#include <shellapi.h>
#include <twain.h>
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "twain_pixels.inc"
static TW_IDENTITY origin={.Version={1,0,TWLG_USA,TWCY_USA,"CiukiOS Imaging"},
    .ProtocolMajor=1,.ProtocolMinor=9,.SupportedGroups=DG_CONTROL|DG_IMAGE,
    .Manufacturer="CiukiOS",.ProductFamily="Imaging",.ProductName="CiukiOS Imaging"};
static int scan_main(int argc,WCHAR **argv)
{
    if(argc!=4|| (wcscmp(argv[1],L"select")&&wcscmp(argv[1],L"acquire")))return 3;
    int selecting=!wcscmp(argv[1],L"select"),result=3,state=2;unsigned pages=0;uint32_t previous=0;
    const WCHAR *output=selecting?argv[2]:argv[3];
    if(GetFileAttributesW(output)!=INVALID_FILE_ATTRIBUTES)return 3;
    HMODULE module=LoadLibraryW(L"twain_32.dll");if(!module)return 2;
    DSMENTRYPROC entry=(DSMENTRYPROC)GetProcAddress(module,"DSM_Entry");
    HWND parent=GetDesktopWindow();TW_IDENTITY source={0};FILE *file=NULL;
    if(!entry||entry(&origin,NULL,DG_CONTROL,DAT_PARENT,MSG_OPENDSM,&parent)!=TWRC_SUCCESS)goto done;state=3;
    if(selecting) {
        TW_UINT16 rc=entry(&origin,NULL,DG_CONTROL,DAT_IDENTITY,MSG_USERSELECT,&source);
        if(rc==TWRC_CANCEL){result=4;goto done;}if(rc!=TWRC_SUCCESS)goto done;
        file=_wfopen(output,L"wb");if(!file||fwrite(&source,1,sizeof(source),file)!=sizeof(source))goto done;
        result=0;goto done;
    }
    FILE *saved=_wfopen(argv[2],L"rb");TW_IDENTITY selected={0};
    if(!saved)goto done;
    int valid=fread(&selected,1,sizeof(selected),saved)==sizeof(selected)&&fgetc(saved)==EOF;
    if(fclose(saved))valid=0;
    if(!valid||!memchr(selected.ProductName,0,sizeof(selected.ProductName))||!memchr(selected.Manufacturer,0,sizeof(selected.Manufacturer)))goto done;
    TW_UINT16 rc=entry(&origin,NULL,DG_CONTROL,DAT_IDENTITY,MSG_GETFIRST,&source);
    while(rc==TWRC_SUCCESS) {
        if(memchr(source.ProductName,0,sizeof(source.ProductName))&&memchr(source.Manufacturer,0,sizeof(source.Manufacturer))&&
           !strcmp(selected.ProductName,source.ProductName)&&!strcmp(selected.Manufacturer,source.Manufacturer))break;
        rc=entry(&origin,NULL,DG_CONTROL,DAT_IDENTITY,MSG_GETNEXT,&source);
    }
    if(rc!=TWRC_SUCCESS||entry(&origin,NULL,DG_CONTROL,DAT_IDENTITY,MSG_OPENDS,&source)!=TWRC_SUCCESS)goto done;state=4;
    TW_USERINTERFACE ui={TRUE,FALSE,parent};
    if(entry(&origin,&source,DG_CONTROL,DAT_USERINTERFACE,MSG_ENABLEDS,&ui)!=TWRC_SUCCESS)goto done;state=5;
    BOOL ready=FALSE;
    while(!ready) {
        MSG msg;
        while(PeekMessageW(&msg,NULL,0,0,PM_REMOVE)) {
            TW_EVENT event={&msg,MSG_NULL};
            rc=entry(&origin,&source,DG_CONTROL,DAT_EVENT,MSG_PROCESSEVENT,&event);
            if(event.TWMessage==MSG_XFERREADY){ready=TRUE;break;}
            if(event.TWMessage==MSG_CLOSEDSREQ||event.TWMessage==MSG_CLOSEDSOK||msg.message==WM_QUIT){result=4;goto done;}
            if(rc!=TWRC_DSEVENT){TranslateMessage(&msg);DispatchMessageW(&msg);}
        }
        if(!ready)Sleep(10);
    }
    state=6;file=_wfopen(output,L"wb");if(!file)goto done;
    for(;;) {
        HGLOBAL native=NULL;rc=entry(&origin,&source,DG_IMAGE,DAT_IMAGENATIVEXFER,MSG_GET,&native);
        /* Cancelled native transfers also enter state 7 and require ENDXFER. */
        if(rc==TWRC_XFERDONE||rc==TWRC_CANCEL)state=7;
        if(rc!=TWRC_XFERDONE){if(native)GlobalFree(native);if(rc==TWRC_CANCEL)result=4;goto done;}
        void *dib=GlobalLock(native);SIZE_T bytes=GlobalSize(native);
        int converted=dib?tw_tiff_page(file,dib,bytes,&previous):-1;
        if(dib)GlobalUnlock(native);if(native)GlobalFree(native);
        TW_PENDINGXFERS pending={0};rc=entry(&origin,&source,DG_CONTROL,DAT_PENDINGXFERS,MSG_ENDXFER,&pending);
        if(rc==TWRC_SUCCESS)state=pending.Count?6:5;
        if(converted||rc!=TWRC_SUCCESS||++pages>256)goto done;
        if(!pending.Count){state=5;break;}
    }
    result=pages?0:3;
 done:
    if(file){if(fflush(file))result=3;if(fclose(file))result=3;}
    if(state==7) {
        TW_PENDINGXFERS pending={0};
        if(entry(&origin,&source,DG_CONTROL,DAT_PENDINGXFERS,MSG_ENDXFER,&pending)==TWRC_SUCCESS)state=pending.Count?6:5;
        else result=3;
    }
    if(state==6) {
        TW_PENDINGXFERS pending={0};
        if(entry(&origin,&source,DG_CONTROL,DAT_PENDINGXFERS,MSG_RESET,&pending)==TWRC_SUCCESS)state=5;
        else result=3;
    }
    if(state==5) {
        TW_USERINTERFACE ui={0};
        if(entry(&origin,&source,DG_CONTROL,DAT_USERINTERFACE,MSG_DISABLEDS,&ui)==TWRC_SUCCESS)state=4;
        else result=3;
    }
    if(state==4) {
        if(entry(&origin,NULL,DG_CONTROL,DAT_IDENTITY,MSG_CLOSEDS,&source)==TWRC_SUCCESS)state=3;
        else result=3;
    }
    if(state==3&&entry(&origin,NULL,DG_CONTROL,DAT_PARENT,MSG_CLOSEDSM,&parent)!=TWRC_SUCCESS)result=3;
    FreeLibrary(module);if(result)DeleteFileW(output);return result;
}
#ifndef CIUKI_TWAIN_HOST
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE previous,WCHAR *command,int show)
{
    (void)instance;(void)previous;(void)command;(void)show;int argc;
    WCHAR **argv=CommandLineToArgvW(GetCommandLineW(),&argc);if(!argv)return 3;
    int result=scan_main(argc,argv);LocalFree(argv);return result;
}

#endif
