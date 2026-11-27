/* Authored DirectPlay Lobby parent/child qualification probe. SPDX-License-Identifier: MIT */
#define COBJMACROS
#define INITGUID
#include <stdarg.h>
#include "common.h"
#include "dplobby.h"
static const GUID application = {0x7a1432b1,0x1965,0x4132,{0xa7,0x53,0x43,0x69,0x75,0x6b,0x69,0x31}};
static IDirectPlayLobby3A *ansi;
static IDirectPlayLobby3 *wide;
static HANDLE notification;

static HRESULT receive(DWORD id, DWORD *flags, void *buffer, DWORD *size)
{
    return IDirectPlayLobby_ReceiveLobbyMessage(ansi,0,id,flags,buffer,size);
}
static DWORD next_message(DWORD id, void *buffer, DWORD capacity, DWORD *flags)
{
    DWORD start=GetTickCount();
    while(GetTickCount()-start<20000)
    {
        DWORD size=0;
        HRESULT hr=receive(id,flags,NULL,&size);
        if(hr==DPERR_NOMESSAGES) {WaitForSingleObject(notification,20);continue;}
        require(hr==DPERR_BUFFERTOOSMALL && size && size<=capacity,"FAIL lobby size query\r\n");
        DWORD short_size=size-1;
        require(IDirectPlayLobby_ReceiveLobbyMessage(wide,0,id,flags,buffer,&short_size)==DPERR_BUFFERTOOSMALL && short_size==size,
                "FAIL lobby short receive\r\n");
        DWORD actual=capacity;
        require(receive(id,flags,buffer,&actual)==DP_OK && actual==size,"FAIL lobby receive\r\n");
        return size;
    }
    require(0,"FAIL lobby receive timeout\r\n");return 0;
}
static void child(void)
{
    DWORD bytes=0;
    require(IDirectPlayLobby_GetConnectionSettings(ansi,0,NULL,&bytes)==DPERR_BUFFERTOOSMALL && bytes<=512,"FAIL lobby child settings query\r\n");
    union {DPLCONNECTION alignment;BYTE bytes[512];} settings;
    bytes=sizeof(settings);
    require(IDirectPlayLobby_GetConnectionSettings(ansi,0,&settings,&bytes)==DP_OK,"FAIL lobby child settings\r\n");
    DPLCONNECTION *connection=(DPLCONNECTION *)&settings;
    require(connection->lpSessionDesc && IsEqualGUID(&connection->lpSessionDesc->guidApplication,&application),"FAIL lobby child handoff\r\n");
    require(IDirectPlayLobby_SetLobbyMessageEvent(wide,0,0,notification)==DP_OK,"FAIL lobby child event\r\n");
    require(IDirectPlayLobby_SendLobbyMessage(wide,0,0,(void *)"ready",6)==DP_OK,"FAIL lobby child ready\r\n");
    for(unsigned round=0;round<2;round++)
    {
        BYTE buffer[4096];DWORD flags;
        require(next_message(0,buffer,sizeof(buffer),&flags)==sizeof(buffer) && flags==(round?DPLMSG_STANDARD:0),"FAIL lobby child flags\r\n");
        for(unsigned i=0;i<sizeof(buffer);i++)require(buffer[i]==(BYTE)(i+round),"FAIL lobby copied payload\r\n");
        require(WaitForSingleObject(notification,0)==WAIT_TIMEOUT,"FAIL lobby event reset\r\n");
        require(IDirectPlayLobby_SendLobbyMessage(ansi,DPLMSG_STANDARD,0,(void *)"ack",4)==DP_OK,"FAIL lobby child ack\r\n");
    }
    log_line("PASS Lobby channel child A/W payload and notification\r\n");
}
static void parent(void)
{
    char path[MAX_PATH];DWORD length=GetModuleFileNameA(NULL,path,sizeof(path));
    require(length && length<sizeof(path),"FAIL lobby module path\r\n");
    char *file=path;for(char *p=path;*p;p++)if(*p=='\\'||*p=='/')file=p+1;
    require(file!=path,"FAIL lobby module directory\r\n");
    char filename[MAX_PATH];unsigned i=0;do{filename[i]=file[i];}while(file[i++]);file[-1]=0;
    DPAPPLICATIONDESC app={0};app.dwSize=sizeof(app);app.guidApplication=application;
    app.lpszApplicationNameA="CiukiOS Lobby channel fixture";app.lpszFilenameA=filename;
    app.lpszPathA=path;app.lpszCurrentDirectoryA=path;
    app.lpszCommandLineA=option(" --ciuki-serial")?"--child --ciuki-serial":"--child";
    require(IDirectPlayLobby_RegisterApplication(ansi,0,&app)==DP_OK,"FAIL lobby registration\r\n");
    DPSESSIONDESC2 session={0};session.dwSize=sizeof(session);session.guidApplication=application;
    DPLCONNECTION connection={0};connection.dwSize=sizeof(connection);connection.lpSessionDesc=&session;
    DWORD id=0;
    require(IDirectPlayLobby_RunApplication(ansi,0,&id,&connection,notification)==DP_OK && id,"FAIL lobby RunApplication\r\n");
    HANDLE process=OpenProcess(SYNCHRONIZE,FALSE,id);
    require(process!=NULL,"FAIL lobby child process handle\r\n");
    BYTE buffer[4096];DWORD flags;BOOL settings=FALSE;
    for(;;)
    {
        DWORD n=next_message(id,buffer,sizeof(buffer),&flags);
        if(flags==DPLMSG_SYSTEM)
        {
            require(n==sizeof(DPLMSG_SYSTEMMESSAGE),"FAIL lobby system message size\r\n");
            require(((DPLMSG_SYSTEMMESSAGE *)buffer)->dwType==DPLSYS_CONNECTIONSETTINGSREAD,"FAIL lobby settings notification\r\n");
            settings=TRUE;continue;
        }
        require(flags==0 && n==6 && !memcmp(buffer,"ready",6),"FAIL lobby ready route\r\n");break;
    }
    for(unsigned round=0;round<2;round++)
    {
        for(unsigned j=0;j<sizeof(buffer);j++)buffer[j]=(BYTE)(j+round);
        HRESULT hr=round?IDirectPlayLobby_SendLobbyMessage(wide,DPLMSG_STANDARD,id,buffer,sizeof(buffer)):
                         IDirectPlayLobby_SendLobbyMessage(ansi,0,id,buffer,sizeof(buffer));
        require(hr==DP_OK,"FAIL lobby parent send\r\n");
        memset(buffer,0xcc,sizeof(buffer));
        for(;;)
        {
            DWORD n=next_message(id,buffer,sizeof(buffer),&flags);
            if(flags==DPLMSG_SYSTEM)
            {
                require(n==sizeof(DPLMSG_SYSTEMMESSAGE) && ((DPLMSG_SYSTEMMESSAGE *)buffer)->dwType==DPLSYS_CONNECTIONSETTINGSREAD,"FAIL lobby system order\r\n");
                settings=TRUE;continue;
            }
            require(n==4 && flags==DPLMSG_STANDARD && !memcmp(buffer,"ack",4),"FAIL lobby parent ack\r\n");break;
        }
    }
    require(WaitForSingleObject(process,20000)==WAIT_OBJECT_0,"FAIL lobby child death\r\n");
    DWORD code=1;require(GetExitCodeProcess(process,&code) && !code,"FAIL lobby child exit\r\n");CloseHandle(process);
    require(next_message(id,buffer,sizeof(buffer),&flags)==sizeof(DPLMSG_SYSTEMMESSAGE) && flags==DPLMSG_SYSTEM &&
            ((DPLMSG_SYSTEMMESSAGE *)buffer)->dwType==DPLSYS_APPTERMINATED,"FAIL lobby termination notification\r\n");
    require(settings,"FAIL lobby missing settings notification\r\n");
    require(IDirectPlayLobby_UnregisterApplication(ansi,0,&application)==DP_OK,"FAIL lobby unregister\r\n");
    log_line("PASS Lobby channel parent child A/W copied FIFO events and death\r\n");
}
void WINAPI entry(void)
{
    /* Initialize the deployed legacy forwarder and service provider as well
     * as the imported dplayx.dll. Store readback independently verifies hashes. */
    HMODULE legacy=LoadLibraryA("dplay.dll"),provider=LoadLibraryA("dpwsockx.dll");
    require(legacy && provider && GetProcAddress(legacy,"DirectPlayCreate") && GetProcAddress(provider,"SPInit"),
            "FAIL lobby DirectPlay DLL deployment/exports\r\n");
    IDirectPlayLobbyA *base=NULL;
    require(DirectPlayLobbyCreateA(NULL,&base,NULL,NULL,0)==DP_OK,"FAIL lobby create\r\n");
    require(IDirectPlayLobby_QueryInterface(base,&IID_IDirectPlayLobby3A,(void **)&ansi)==DP_OK,"FAIL lobby A interface\r\n");
    require(IDirectPlayLobby_QueryInterface(base,&IID_IDirectPlayLobby3,(void **)&wide)==DP_OK,"FAIL lobby W interface\r\n");
    IDirectPlayLobby_Release(base);
    notification=CreateEventW(NULL,TRUE,FALSE,NULL);require(notification!=NULL,"FAIL lobby event\r\n");
    if(option("--child"))child();else parent();
    IDirectPlayLobby_Release(wide);IDirectPlayLobby_Release(ansi);CloseHandle(notification);
    FreeLibrary(provider);FreeLibrary(legacy);ExitProcess(0);
}
