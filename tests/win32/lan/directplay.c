/* Actual IDirectPlay4 COM session, TCP/IP or IPX. SPDX-License-Identifier: MIT */
#define COBJMACROS
#define INITGUID
#include "objbase.h"
#include "dplay.h"
#include "dplobby.h"
#include "common.h"
static const GUID unbound={0}; /* GUID_NULL; the fixture links no uuid library */
static const GUID application={0x63270210,0x7b23,0x4e12,{0x81,0x10,0x43,0x69,0x75,0x6b,0x69,0x32}};
static DPSESSIONDESC2 found;
static BOOL CALLBACK sessions(const DPSESSIONDESC2 *session,DWORD *timeout,DWORD flags,void *context)
{(void)timeout;(void)context;if(flags&DPESC_TIMEDOUT)return FALSE;found=*session;return FALSE;}
static char *decimal(char *p,DWORD v){char d[10];unsigned n=0;do{d[n++]=(char)('0'+v%10);v/=10;}while(v);while(n)*p++=d[--n];return p;}
static char *text(char *p,const char *s){while(*s)*p++=*s++;return p;}
/* fx-dplaylan round 4: how long each phase took on this machine (QEMU TCG
 * guests are much slower than a host): enumeration until the session was
 * found, Open (create or join), CreatePlayer until every peer was complete. */
static void timing(DWORD enumerate,DWORD open,DWORD chat)
{
    char line[128],*p=text(line,"LAN2 DirectPlay timing enumerate_ms=");
    p=text(decimal(p,enumerate)," open_ms=");p=text(decimal(p,open)," chat_ms=");p=text(decimal(p,chat),"\r\n");*p=0;
    log_line(line);
}
int WINAPI entry(void)
{
    IDirectPlay *base=NULL;IDirectPlay4 *play=NULL;IDirectPlayLobbyA *lobby_base=NULL;IDirectPlayLobby3A *lobby=NULL;
    GUID provider=option(" ipx") ? DPSPGUID_IPX : DPSPGUID_TCPIP;
    BYTE address[512];DWORD bytes=sizeof(address);DPCOMPOUNDADDRESSELEMENT parts[2];char inet[]="";
    /* DirectPlayCreate rejects a NULL provider GUID with DPERR_INVALIDPARAMS
     * (Wine dplayx test_DirectPlayCreate, run on Windows too); GUID_NULL
     * creates the object unbound, for InitializeConnection below. */
    require(SUCCEEDED(DirectPlayCreate((GUID *)&unbound,&base,NULL)),"FAIL DirectPlayCreate\r\n");
    require(SUCCEEDED(IDirectPlay_QueryInterface(base,&IID_IDirectPlay4A,(void **)&play)),"FAIL IDirectPlay4A\r\n");IDirectPlay_Release(base);
    require(SUCCEEDED(DirectPlayLobbyCreateA(NULL,&lobby_base,NULL,NULL,0)),"FAIL lobby create\r\n");
    require(SUCCEEDED(IDirectPlayLobby_QueryInterface(lobby_base,&IID_IDirectPlayLobby3A,(void **)&lobby)),"FAIL Lobby3A\r\n");IDirectPlayLobby_Release(lobby_base);
    parts[0]=(DPCOMPOUNDADDRESSELEMENT){DPAID_ServiceProvider,sizeof(provider),&provider};
    parts[1]=(DPCOMPOUNDADDRESSELEMENT){DPAID_INet,sizeof(inet),inet};
    require(SUCCEEDED(IDirectPlayLobby_CreateCompoundAddress(lobby,parts,option(" ipx") ? 1 : 2,address,&bytes)),"FAIL compound address\r\n");IDirectPlayLobby_Release(lobby);
    require(SUCCEEDED(IDirectPlayX_InitializeConnection(play,address,0)),"FAIL connection initialization\r\n");
    DPSESSIONDESC2 session={0};session.dwSize=sizeof(session);session.guidApplication=application;session.dwMaxPlayers=5;
    session.lpszSessionNameA="CiukiOS LAN2 fixture";int host=option(" host");
    DWORD began=GetTickCount(),enumerated=0,opened;
    if(host)require(SUCCEEDED(IDirectPlayX_Open(play,&session,DPOPEN_CREATE)),"FAIL session create\r\n");
    else {
        DWORD start=GetTickCount();while(!found.dwSize&&GetTickCount()-start<60000){
            require(SUCCEEDED(IDirectPlayX_EnumSessions(play,&session,1000,sessions,NULL,DPENUMSESSIONS_AVAILABLE)),"FAIL session enumeration\r\n");Sleep(250);
        }
        enumerated=GetTickCount()-began;
        if(!found.dwSize)timing(enumerated,0,0);
        require(found.dwSize!=0,"FAIL session timeout\r\n");session.guidInstance=found.guidInstance;
        require(SUCCEEDED(IDirectPlayX_Open(play,&session,DPOPEN_JOIN)),"FAIL session join\r\n");
    }
    opened=GetTickCount()-began-enumerated;
    DPID player;DPNAME name={0};name.dwSize=sizeof(name);name.lpszShortNameA=host ? "host" : "joining peer";
    require(SUCCEEDED(IDirectPlayX_CreatePlayer(play,&player,&name,NULL,NULL,0,0)),"FAIL player create\r\n");
    /* Each peer is complete once it has a peer's chat (that peer reaches
     * it) and that peer's ack of its own chat (it reaches that peer). A
     * finished peer stays in the session for LINGER ms, acknowledging late
     * chats, so that a slower peer's guaranteed send never targets a peer
     * that already left: Wine 10.0 DestroyPlayer/Close send no
     * DPSP_MSG_DELETEPLAYER, so a departed player stays in the others'
     * system group.
     * fx-dplaylan round 4: on QEMU TCG guests a volume wait reached 8.8 s
     * (lan-t23 runs 7740f157, e589f192: [storage] vfs_wait ms=8824/8693),
     * longer than the 8 s linger, and the host's chat window starts at its
     * "host ready" while the runner only then types the joiner's command:
     * linger 20 s, window 150 s. */
    enum { LINGER=20000, WINDOW=150000 };
    char chat[]="CiukiOS LAN2 chat",ack[]="CiukiOS LAN2 ack",buffer[2048];DWORD start=GetTickCount(),last=0,chatting=start,completed=0;
    DPID peer[4]={0};unsigned char state[4]={0};unsigned peers=0,done=0,needed=option(" --peers=3") ? 2 : 1,lingering=0;
    log_line(host ? "LAN2 DirectPlay host ready\r\n" : "LAN2 DirectPlay joined\r\n");
    for(;;){
        DWORD now=GetTickCount();
        if(!lingering&&done==needed){lingering=1;start=now;completed=now-chatting;}
        if(GetTickCount()-start>=(lingering ? (DWORD)LINGER : (DWORD)WINDOW))break;
        if(!lingering&&now-last>=1000){
            require(SUCCEEDED(IDirectPlayX_Send(play,player,DPID_ALLPLAYERS,DPSEND_GUARANTEED,chat,sizeof(chat))),"FAIL guaranteed send\r\n");last=now;
        }
        DPID from,to;DWORD n=sizeof(buffer);HRESULT hr=IDirectPlayX_Receive(play,&from,&to,DPRECEIVE_ALL,buffer,&n);
        if(hr==DPERR_NOMESSAGES){Sleep(10);continue;}
        require(SUCCEEDED(hr),"FAIL receive\r\n");
        if(from==DPID_SYSMSG||from==player)continue;
        unsigned kind=n==sizeof(chat)&&!memcmp(buffer,chat,n) ? 1 : n==sizeof(ack)&&!memcmp(buffer,ack,n) ? 2 : 0;
        if(!kind)continue;
        if(kind==1)require(SUCCEEDED(IDirectPlayX_Send(play,player,from,DPSEND_GUARANTEED,ack,sizeof(ack))),"FAIL guaranteed reply\r\n");
        unsigned i=0;while(i<peers&&peer[i]!=from)i++;
        if(i==peers){if(peers==4)continue;peer[peers++]=from;}
        if(state[i]!=3&&(state[i]|=kind)==3)done++;
    }
    timing(enumerated,opened,completed ? completed : GetTickCount()-chatting);
    require(done==needed,"FAIL DirectPlay chat timeout\r\n");
    require(SUCCEEDED(IDirectPlayX_DestroyPlayer(play,player)),"FAIL player destroy\r\n");
    require(SUCCEEDED(IDirectPlayX_Close(play)),"FAIL session close\r\n");IDirectPlayX_Release(play);
    log_line("PASS LAN2 DirectPlay COM enumerate/open/player/guaranteed chat/close\r\n");ExitProcess(0);return 0;
}
