/* Production TWAIN worker with a scripted DSM, and actual exported TIFF files.
 * Hardware/driver execution is a separate gate. SPDX-License-Identifier: MIT */
#define CIUKI_TWAIN_HOST
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <assert.h>
#include <unistd.h>
typedef wchar_t WCHAR;typedef void *HMODULE,*HGLOBAL,*HWND;typedef unsigned DWORD;typedef int BOOL;typedef size_t SIZE_T;
typedef uint16_t TW_UINT16;typedef uint32_t TW_UINT32;
typedef struct {uint16_t MajorNum,MinorNum,Language,Country;char Info[34];} TW_VERSION;
typedef struct {uint32_t Id;TW_VERSION Version;uint16_t ProtocolMajor,ProtocolMinor;uint32_t SupportedGroups;char Manufacturer[34],ProductFamily[34],ProductName[34];} TW_IDENTITY;
typedef struct {BOOL ShowUI,ModalUI;HWND hParent;} TW_USERINTERFACE;
typedef struct {void *pEvent;uint16_t TWMessage;} TW_EVENT;
typedef struct {uint16_t Count;} TW_PENDINGXFERS;
typedef struct {unsigned message;} MSG;
typedef TW_UINT16 (*DSMENTRYPROC)(TW_IDENTITY*,TW_IDENTITY*,TW_UINT32,TW_UINT16,TW_UINT16,void*);
enum {TWLG_USA=13,TWCY_USA=1,DG_CONTROL=1,DG_IMAGE=2,DAT_NULL=0,DAT_EVENT=2,DAT_IDENTITY=3,DAT_PARENT=4,DAT_PENDINGXFERS=5,DAT_USERINTERFACE=9,DAT_IMAGENATIVEXFER=0x104,
 MSG_NULL=0,MSG_GET=1,MSG_GETFIRST=4,MSG_GETNEXT=5,MSG_RESET=7,MSG_XFERREADY=0x101,MSG_CLOSEDSREQ=0x102,MSG_CLOSEDSOK=0x103,
 MSG_OPENDSM=0x301,MSG_CLOSEDSM=0x302,MSG_OPENDS=0x401,MSG_CLOSEDS=0x402,MSG_USERSELECT=0x403,MSG_DISABLEDS=0x501,MSG_ENABLEDS=0x502,MSG_PROCESSEVENT=0x601,MSG_ENDXFER=0x701,
 TWRC_SUCCESS=0,TWRC_FAILURE=1,TWRC_CANCEL=3,TWRC_DSEVENT=4,TWRC_XFERDONE=6,TRUE=1,FALSE=0,PM_REMOVE=1,WM_QUIT=18};
#define INVALID_FILE_ATTRIBUTES (~0u)
static unsigned state,transfers,ended,freed,fail,end_calls;static uint8_t dib[56];
static char *path(const WCHAR *name){static char out[256];size_t n=wcstombs(out,name,sizeof(out));assert(n<sizeof(out));return out;}
static DWORD GetFileAttributesW(const WCHAR *name){return access(path(name),F_OK)?INVALID_FILE_ATTRIBUTES:0;}
static FILE *_wfopen(const WCHAR *name,const WCHAR *mode){char file[256],m[8];strcpy(file,path(name));assert(wcstombs(m,mode,sizeof(m))<sizeof(m));return fopen(file,m);}
static int DeleteFileW(const WCHAR *name){return !remove(path(name));}
static TW_UINT16 dsm(TW_IDENTITY *origin,TW_IDENTITY *source,TW_UINT32 group,TW_UINT16 type,TW_UINT16 msg,void *data)
{
    assert(origin&&origin->ProtocolMajor==1);(void)group;(void)type;
    if(msg==MSG_OPENDSM){assert(state==2);if(fail==1)return TWRC_FAILURE;state=3;}
    else if(msg==MSG_CLOSEDSM){assert(state==3);if(fail==14)return TWRC_FAILURE;state=2;}
    else if(msg==MSG_USERSELECT||msg==MSG_GETFIRST) {
        assert(state==3&&!source);TW_IDENTITY *id=data;memset(id,0,sizeof(*id));
        strcpy(id->Manufacturer,"Fixture");strcpy(id->ProductName,"Two page source");
        if(fail==2)return TWRC_CANCEL;
    } else if(msg==MSG_GETNEXT)return TWRC_FAILURE;
    else if(msg==MSG_OPENDS){assert(state==3);state=4;}
    else if(msg==MSG_CLOSEDS){assert(state==4);if(fail==13)return TWRC_FAILURE;state=3;}
    else if(msg==MSG_ENABLEDS){assert(state==4&&source);state=5;}
    else if(msg==MSG_DISABLEDS){assert(state==5);if(fail==12)return TWRC_FAILURE;state=4;}
    else if(msg==MSG_PROCESSEVENT){assert(state==5);TW_EVENT *event=data;event->TWMessage=fail==3?MSG_CLOSEDSREQ:MSG_XFERREADY;if(fail!=3)state=6;return TWRC_DSEVENT;}
    else if(msg==MSG_GET&&type==DAT_IMAGENATIVEXFER){assert(state==6);if(fail==4)return TWRC_FAILURE;state=7;transfers++;*(HGLOBAL*)data=fail>=15?NULL:dib;return fail==7||fail==8||fail==15?TWRC_CANCEL:TWRC_XFERDONE;}
    else if(msg==MSG_ENDXFER){assert(state==7);end_calls++;if(fail==9&&end_calls==1)return TWRC_FAILURE;if(fail==10)return TWRC_FAILURE;state=6;ended++;TW_PENDINGXFERS *pending=data;pending->Count=fail==8?0:transfers<2;if(!pending->Count)state=5;}
    else if(msg==MSG_RESET){assert(state==6);if(fail==11)return TWRC_FAILURE;state=5;}
    else assert(0);
    return TWRC_SUCCESS;
}
static HMODULE LoadLibraryW(const WCHAR *name){assert(!wcscmp(name,L"twain_32.dll"));return fail==6?NULL:(void*)1;}
static void *GetProcAddress(HMODULE module,const char *name){assert(module&&!strcmp(name,"DSM_Entry"));return (void*)dsm;}
static void FreeLibrary(HMODULE module){assert(module);}
static HWND GetDesktopWindow(void){return (void*)3;}
static BOOL PeekMessageW(MSG *msg,void *window,DWORD low,DWORD high,DWORD remove_flag)
{assert(!window&&!low&&!high&&remove_flag==PM_REMOVE);msg->message=0;return TRUE;}
static void TranslateMessage(MSG *msg){(void)msg;assert(0);}
static void DispatchMessageW(MSG *msg){(void)msg;assert(0);}
static void Sleep(unsigned ms){(void)ms;}
static void *GlobalLock(HGLOBAL memory){assert(memory==dib||!memory);return fail==5?NULL:memory;}
static SIZE_T GlobalSize(HGLOBAL memory){assert(memory==dib||!memory);return memory?sizeof(dib):0;}
static void GlobalUnlock(HGLOBAL memory){assert(memory==dib);}
static void GlobalFree(HGLOBAL memory){assert(memory==dib);freed++;}
#include "../../../sdk/win32/twain_scan.c"
int main(int argc,char **argv)
{
    assert(argc==2&&!chdir(argv[1]));tw_put32(dib,40);tw_put32(dib+4,2);tw_put32(dib+8,2);tw_put16(dib+12,1);tw_put16(dib+14,24);
    const uint8_t pixels[16]={0,0,255,0,255,0,0,0,255,0,0,255,255,255,0,0};memcpy(dib+40,pixels,16);
    WCHAR *select[]={L"scan.exe",L"select",L"source.dat",L"unused"};state=2;
    assert(!scan_main(4,select)&&state==2);
    fail=2;WCHAR *cancel[]={L"scan.exe",L"select",L"cancel.dat",L"unused"};
    assert(scan_main(4,cancel)==4&&state==2&&access("cancel.dat",F_OK));fail=0;
    WCHAR *acquire[]={L"scan.exe",L"acquire",L"source.dat",L"pages.tif"};
    assert(!scan_main(4,acquire)&&state==2&&transfers==2&&ended==2&&freed==2);
    for(fail=1;fail<=6;fail++) {
        WCHAR *failed[]={L"scan.exe",L"acquire",L"source.dat",L"failed.tif"};transfers=ended=freed=0;state=2;
        assert(scan_main(4,failed)==(fail==3?4:fail==6?2:3)&&state==2&&access("failed.tif",F_OK));
    }
    for(fail=7;fail<=16;fail++) {
        WCHAR *failed[]={L"scan.exe",L"acquire",L"source.dat",L"failed.tif"};
        transfers=ended=freed=end_calls=0;state=2;
        /* Failure 11 reaches RESET through a failed DIB conversion. */
        if(fail==11)tw_put32(dib+8,0);
        assert(scan_main(4,failed)==(fail<=8||fail==15?4:3));
        assert(state==(fail==10?7:fail==11?6:fail==12?5:fail==13?4:fail==14?3:2)&&access("failed.tif",F_OK));
        assert(freed==(fail>=15?0:fail>=12?2:1));
        assert(end_calls==(fail==9||fail==10||(fail>=12&&fail<=14)?2:1));
        if(fail==11)tw_put32(dib+8,2);
    }
    uint32_t link=0;FILE *bad=fopen("bad.tif","w+b");assert(bad);
    tw_put32(dib+8,0x80000000u);assert(tw_tiff_page(bad,dib,sizeof(dib),&link)<0);fclose(bad);remove("bad.tif");
    puts("PASS TWAIN worker: DSM states, source selection, two pages, transfer acknowledgments, cancel/failure cleanup and DIB bounds");
}
