/* IDirectPlay4 peer departure probe, TCP/IP or IPX: a peer leaves by Close,
 * DestroyPlayer or a killed process, and the remaining peers keep chatting
 * and see DPSYS_DELETEPLAYERFROMGROUP / DPSYS_DESTROYPLAYERORGROUP.
 * Roles: "host [--group] [--expect-group]" creates the session (with --group,
 * the first remote player and its own share the group "team");
 * "join --leave=close|destroy|kill [--after-players=N] [--hold=MS]" is the
 * leaver, named "leaver"; "join [--expect-group]" stays, named "stayer";
 * "join --silent [--leave=close|kill] [--hold=MS]" joins another fixture's
 * session as "intruder", sends nothing and leaves (with no --leave it waits
 * to be killed). Same session GUID as directplay.c. SPDX-License-Identifier: MIT */
#define COBJMACROS
#define INITGUID
#include "objbase.h"
#include "dplay.h"
#include "dplobby.h"
#include "common.h"
static const GUID unbound={0};
static const GUID application={0x63270210,0x7b23,0x4e12,{0x81,0x10,0x43,0x69,0x75,0x6b,0x69,0x32}};
static DPSESSIONDESC2 found;
static char line[256];
static BOOL CALLBACK sessions(const DPSESSIONDESC2 *session,DWORD *timeout,DWORD flags,void *context)
{(void)timeout;(void)context;if(flags&DPESC_TIMEDOUT)return FALSE;found=*session;return FALSE;}
static unsigned put(unsigned n,const char *s){while(s&&*s&&n<sizeof(line)-3)line[n++]=*s++;return n;}
static unsigned hex(unsigned n,DWORD v){char h[9];int i;for(i=7;i>=0;i--){h[i]="0123456789abcdef"[v&15];v>>=4;}h[8]=0;return put(n,h);}
static void emit(unsigned n){line[n++]='\r';line[n++]='\n';line[n]=0;log_line(line);}
static unsigned number(const char *word,unsigned fallback)
{
    const char *p=GetCommandLineA();
    for(;*p;p++){unsigned i=0,v=0;while(word[i]&&word[i]==p[i])i++;if(word[i])continue;
        for(p+=i;*p>='0'&&*p<='9';p++)v=v*10+(unsigned)(*p-'0');return v;}
    return fallback;
}
static int same(const char *a,const char *b){if(!a)return 0;while(*a&&*a==*b){a++;b++;}return *a==*b;}
int WINAPI entry(void)
{
    IDirectPlay *base=NULL;IDirectPlay4 *play=NULL;IDirectPlayLobbyA *lobby_base=NULL;IDirectPlayLobby3A *lobby=NULL;
    GUID provider=option(" ipx") ? DPSPGUID_IPX : DPSPGUID_TCPIP;
    BYTE address[512];DWORD bytes=sizeof(address);DPCOMPOUNDADDRESSELEMENT parts[2];char inet[]="";
    int host=option(" host"),silent=option(" --silent");
    int leave=option(" --leave=close") ? 1 : option(" --leave=destroy") ? 2 : option(" --leave=kill") ? 3 : 0;
    int make_group=option(" --group"),expect_group=option(" --expect-group");
    unsigned after=number(" --after-players=",1),hold=number(" --hold=",2000);
    const char *name=host ? "host" : silent ? "intruder" : leave ? "leaver" : "stayer";
    require(SUCCEEDED(DirectPlayCreate((GUID *)&unbound,&base,NULL)),"FAIL DirectPlayCreate\r\n");
    require(SUCCEEDED(IDirectPlay_QueryInterface(base,&IID_IDirectPlay4A,(void **)&play)),"FAIL IDirectPlay4A\r\n");IDirectPlay_Release(base);
    require(SUCCEEDED(DirectPlayLobbyCreateA(NULL,&lobby_base,NULL,NULL,0)),"FAIL lobby create\r\n");
    require(SUCCEEDED(IDirectPlayLobby_QueryInterface(lobby_base,&IID_IDirectPlayLobby3A,(void **)&lobby)),"FAIL Lobby3A\r\n");IDirectPlayLobby_Release(lobby_base);
    parts[0]=(DPCOMPOUNDADDRESSELEMENT){DPAID_ServiceProvider,sizeof(provider),&provider};
    parts[1]=(DPCOMPOUNDADDRESSELEMENT){DPAID_INet,sizeof(inet),inet};
    require(SUCCEEDED(IDirectPlayLobby_CreateCompoundAddress(lobby,parts,option(" ipx") ? 1 : 2,address,&bytes)),"FAIL compound address\r\n");IDirectPlayLobby_Release(lobby);
    require(SUCCEEDED(IDirectPlayX_InitializeConnection(play,address,0)),"FAIL connection initialization\r\n");
    DPSESSIONDESC2 session={0};session.dwSize=sizeof(session);session.guidApplication=application;session.dwMaxPlayers=8;
    session.lpszSessionNameA="CiukiOS LAN2 departure";
    if(host)require(SUCCEEDED(IDirectPlayX_Open(play,&session,DPOPEN_CREATE)),"FAIL session create\r\n");
    else {
        DWORD start=GetTickCount();while(!found.dwSize&&GetTickCount()-start<60000){
            require(SUCCEEDED(IDirectPlayX_EnumSessions(play,&session,1000,sessions,NULL,DPENUMSESSIONS_AVAILABLE)),"FAIL session enumeration\r\n");Sleep(250);
        }
        require(found.dwSize!=0,"FAIL session timeout\r\n");session.guidInstance=found.guidInstance;
        require(SUCCEEDED(IDirectPlayX_Open(play,&session,DPOPEN_JOIN)),"FAIL session join\r\n");
    }
    DPID player;DPNAME dpname={0};dpname.dwSize=sizeof(dpname);dpname.lpszShortNameA=(char *)name;
    require(SUCCEEDED(IDirectPlayX_CreatePlayer(play,&player,&dpname,NULL,NULL,0,0)),"FAIL player create\r\n");
    emit(put(put(put(0,"LAN2 departure "),name)," ready"));
    char chat[]="CiukiOS LAN2 departure chat",buffer[2048];
    DWORD start=GetTickCount(),last=0,trigger=silent ? start : 0,left=0,done=0;
    DPID group=0,leaver=0,ungrouped=0;unsigned creates=0,chats=0;int departed=0;
    for(;;){
        DWORD now=GetTickCount();
        require(now-start<60000,"FAIL departure timeout\r\n");
        if(leave&&trigger&&!left&&now-trigger>=hold){
            if(leave==1){
                emit(put(put(0,name)," leaves: Close"));
                require(SUCCEEDED(IDirectPlayX_Close(play)),"FAIL session close\r\n");IDirectPlayX_Release(play);ExitProcess(0);
            }
            if(leave==3){emit(put(put(0,name)," leaves: killed"));TerminateProcess(GetCurrentProcess(),9);}
            require(SUCCEEDED(IDirectPlayX_DestroyPlayer(play,player)),"FAIL player destroy\r\n");
            emit(put(put(0,name)," leaves: DestroyPlayer"));left=now;
        }
        if(left&&now-left>=12000){
            require(SUCCEEDED(IDirectPlayX_Close(play)),"FAIL session close\r\n");IDirectPlayX_Release(play);ExitProcess(0);
        }
        if(!leave&&!silent){
            if(!done&&departed&&chats>=3)done=now;
            if(done&&now-done>=2000)break;
        }
        if(!silent&&!left&&now-last>=500){
            require(SUCCEEDED(IDirectPlayX_Send(play,player,DPID_ALLPLAYERS,DPSEND_GUARANTEED,chat,sizeof(chat))),"FAIL guaranteed send\r\n");last=now;
        }
        DPID from,to;DWORD n=sizeof(buffer);HRESULT hr=IDirectPlayX_Receive(play,&from,&to,DPRECEIVE_ALL,buffer,&n);
        if(hr==DPERR_NOMESSAGES){Sleep(10);continue;}
        require(SUCCEEDED(hr),"FAIL receive\r\n");
        if(from==DPID_SYSMSG){
            DWORD type=((DPMSG_GENERIC *)buffer)->dwType;
            if(type==DPSYS_CREATEPLAYERORGROUP){
                DPMSG_CREATEPLAYERORGROUP *m=(void *)buffer;
                if(m->dwPlayerType!=DPPLAYERTYPE_PLAYER)continue;
                emit(put(put(hex(put(hex(put(0,"sys create id="),m->dpId)," flags="),m->dwFlags)," name="),m->dpnName.lpszShortNameA));
                if(++creates>=after&&!trigger)trigger=now;
                if(host&&make_group&&!group){
                    /* Only the application that created a player destroys it. */
                    require(IDirectPlayX_DestroyPlayer(play,m->dpId)==DPERR_ACCESSDENIED,"FAIL remote player destroy not denied\r\n");
                    DPNAME team={0};team.dwSize=sizeof(team);team.lpszShortNameA=(char *)"team";
                    require(SUCCEEDED(IDirectPlayX_CreateGroup(play,&group,&team,NULL,0,0)),"FAIL group create\r\n");
                    require(SUCCEEDED(IDirectPlayX_AddPlayerToGroup(play,group,player)),"FAIL group add\r\n");
                    require(SUCCEEDED(IDirectPlayX_AddPlayerToGroup(play,group,m->dpId)),"FAIL group add\r\n");
                    emit(hex(put(hex(put(0,"group team ready id="),group)," peer="),m->dpId));
                }
            } else if(type==DPSYS_DELETEPLAYERFROMGROUP){
                DPMSG_DELETEPLAYERFROMGROUP *m=(void *)buffer;
                emit(hex(put(hex(put(0,"sys deletefromgroup group="),m->dpIdGroup)," player="),m->dpIdPlayer));
                ungrouped=m->dpIdPlayer;
            } else if(type==DPSYS_DESTROYPLAYERORGROUP){
                DPMSG_DESTROYPLAYERORGROUP *m=(void *)buffer;
                emit(put(put(hex(put(hex(put(0,"sys destroy id="),m->dpId)," flags="),m->dwFlags)," name="),m->dpnName.lpszShortNameA));
                if(m->dwPlayerType!=DPPLAYERTYPE_PLAYER||!same(m->dpnName.lpszShortNameA,"leaver"))continue;
                require(!departed,"FAIL departed player destroyed twice\r\n");
                require(!(m->dwFlags&DPPLAYER_LOCAL)&&!m->dpIdParent&&n>=sizeof(*m),"FAIL destroy message fields\r\n");
                require(!expect_group||ungrouped==m->dpId,"FAIL no DPSYS_DELETEPLAYERFROMGROUP before destroy\r\n");
                departed=1;leaver=m->dpId;
            }
            continue;
        }
        if(from==player||silent)continue;
        if(n==sizeof(chat)&&!memcmp(buffer,chat,n)&&departed&&from!=leaver)chats++;
    }
    require(SUCCEEDED(IDirectPlayX_DestroyPlayer(play,player)),"FAIL player destroy\r\n");
    require(SUCCEEDED(IDirectPlayX_Close(play)),"FAIL session close\r\n");IDirectPlayX_Release(play);
    log_line("PASS LAN2 DirectPlay departure: peer removed, system messages, chat continues\r\n");ExitProcess(0);return 0;
}
