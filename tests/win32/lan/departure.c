/* IDirectPlay4 peer departure probe, TCP/IP or IPX: a peer (or the session
 * host) leaves by Close, DestroyPlayer or a killed process, and the remaining
 * peers keep chatting and see the system messages.
 * Session (host only): "--keepalive" sets DPSESSION_KEEPALIVE, "--migrate"
 * DPSESSION_MIGRATEHOST; "--group" puts the host's player and the player
 * named "leaver" in the group "team".
 * Leaving: "--leave=close|destroy|kill" leaves once the session has
 * --players=N application players (default 3), --hold=MS later; any role.
 * Names: host "host", a leaving joiner "leaver", "--silent" "intruder" (joins
 * another fixture's session, sends nothing, leaves or waits to be killed),
 * "--late" "late", otherwise "stayer".
 * Expectations of the others: "--gone=NAME" (default leaver; "none") is the
 * player whose departure is awaited: one DPSYS_DESTROYPLAYERORGROUP for it
 * (after DPSYS_DELETEPLAYERFROMGROUP with "--expect-group"), then chat from
 * the remaining peers; "--expect-kept": it ends abnormally and stays in the
 * session (no DPSESSION_KEEPALIVE); "--expect-lost": DPSYS_SESSIONLOST, and
 * sends to the session fail with DPERR_CONNECTIONLOST from the moment it is
 * queued (also before this peer reads it); "--wait-for=NAME":
 * also three chats from that player. DPSYS_HOST is logged as "sys host".
 * "--timeout=S" (default 60). Same session GUID as directplay.c.
 * SPDX-License-Identifier: MIT */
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
static const char *text(const char *word,char *out,unsigned size,const char *fallback)
{
    const char *p=GetCommandLineA();unsigned n=0;
    for(;*p;p++){unsigned i=0;while(word[i]&&word[i]==p[i])i++;if(word[i])continue;
        for(p+=i;*p&&*p!=' '&&n+1<size;p++)out[n++]=*p;out[n]=0;return out;}
    return fallback;
}
static int same(const char *a,const char *b){if(!a)return 0;while(*a&&*a==*b){a++;b++;}return *a==*b;}
struct census {unsigned count;const char *name;DPID id;};
static BOOL CALLBACK count_player(DPID id,DWORD type,const DPNAME *name,DWORD flags,void *context)
{
    struct census *c=context;(void)type;(void)flags;c->count++;
    if(c->name&&name&&same(name->lpszShortNameA,c->name))c->id=id;
    return TRUE;
}
int WINAPI entry(void)
{
    IDirectPlay *base=NULL;IDirectPlay4 *play=NULL;IDirectPlayLobbyA *lobby_base=NULL;IDirectPlayLobby3A *lobby=NULL;
    GUID provider=option(" ipx") ? DPSPGUID_IPX : DPSPGUID_TCPIP;
    BYTE address[512];DWORD bytes=sizeof(address);DPCOMPOUNDADDRESSELEMENT parts[2];char inet[]="";
    char goneText[16],waitText[16];
    int host=option(" host"),silent=option(" --silent"),late=option(" --late");
    int leave=option(" --leave=close") ? 1 : option(" --leave=destroy") ? 2 : option(" --leave=kill") ? 3 : 0;
    int make_group=option(" --group"),expect_group=option(" --expect-group");
    int kept=option(" --expect-kept"),lost=option(" --expect-lost");
    unsigned players=number(" --players=",3),hold=number(" --hold=",2000);
    DWORD limit=number(" --timeout=",60)*1000u;
    const char *gone=text(" --gone=",goneText,sizeof(goneText),"leaver");
    const char *wait_for=text(" --wait-for=",waitText,sizeof(waitText),NULL);
    const char *name=host ? "host" : silent ? "intruder" : leave ? "leaver" : late ? "late" : "stayer";
    if(same(gone,"none"))gone=NULL;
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
    if(option(" --keepalive"))session.dwFlags|=DPSESSION_KEEPALIVE;
    if(option(" --migrate"))session.dwFlags|=DPSESSION_MIGRATEHOST;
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
    DWORD start=GetTickCount(),last=0,counted=0,trigger=silent ? start : 0,left=0,done=0,lostAt=0,refusedAt=0;
    DPID group=0,departedId=0,ungrouped=0,waitId=0;unsigned chats=0,waitChats=0;int departed=0,hosted=0,othersLeft=0;
    for(;;){
        DWORD now=GetTickCount();
        require(now-start<limit,"FAIL departure timeout\r\n");
        if(!trigger&&now-counted>=200){
            struct census c={0,NULL,0};counted=now;
            IDirectPlayX_EnumPlayers(play,NULL,count_player,&c,0);
            if(c.count>=players){trigger=now;emit(put(hex(put(0,"session players="),c.count)," reached"));}
        }
        if(leave&&trigger&&!left&&now-trigger>=hold){
            if(leave==1){
                emit(put(put(0,name)," leaves: Close"));
                require(SUCCEEDED(IDirectPlayX_Close(play)),"FAIL session close\r\n");IDirectPlayX_Release(play);
                log_line("PASS LAN2 DirectPlay departure: left the session\r\n");ExitProcess(0);
            }
            if(leave==3){emit(put(put(0,name)," leaves: killed"));TerminateProcess(GetCurrentProcess(),9);}
            require(SUCCEEDED(IDirectPlayX_DestroyPlayer(play,player)),"FAIL player destroy\r\n");
            emit(put(put(0,name)," leaves: DestroyPlayer"));left=now;
        }
        if(left&&now-left>=12000){
            require(SUCCEEDED(IDirectPlayX_Close(play)),"FAIL session close\r\n");IDirectPlayX_Release(play);
            log_line("PASS LAN2 DirectPlay departure: left the session\r\n");ExitProcess(0);
        }
        if(!leave&&!silent&&!done){
            int ready=wait_for ? waitChats>=3 : 1;
            if(lost)ready=ready&&lostAt;
            else if(kept)ready=ready&&trigger&&now-trigger>=hold+10000&&chats>=3;
            else if(gone)ready=ready&&departed&&chats>=3;
            else ready=ready&&chats>=3;
            if(ready)done=now;
        }
        /* The host is the session: it leaves last, as lan2-directplay.exe's
         * 8 s linger, so that the others finish before DPSYS_SESSIONLOST. */
        if(done&&now-done>=(host?8000u:2000u))break;
        if(!silent&&!left&&!lostAt&&now-last>=500){
            /* A group send fails only when no member is reachable: once this
             * peer is done, or every other live peer left and only a kept
             * (abnormally ended) one remains, that is no fault. */
            HRESULT sent=IDirectPlayX_Send(play,player,DPID_ALLPLAYERS,DPSEND_GUARANTEED,chat,sizeof(chat));
            /* "--expect-lost" (the host closed or was killed): the patched
             * dplayx (third_party/wine/patches/0053, DP_LoseSession) queues
             * DPSYS_SESSIONLOST and marks the session lost under one lock;
             * from then on Send answers DPERR_CONNECTIONLOST, also before this
             * peer has read the message. Such a send is no fault if the
             * message is then found in the queue (checked when it is empty). */
            if(FAILED(sent)&&!done&&!othersLeft){
                if(lost&&trigger&&sent==DPERR_CONNECTIONLOST){
                    if(!refusedAt){refusedAt=now;emit(hex(put(0,"send refused before DPSYS_SESSIONLOST hr="),(DWORD)sent));}
                } else {emit(hex(put(0,"FAIL guaranteed send hr="),(DWORD)sent));ExitProcess(1);}
            }
            last=now;
        }
        DPID from,to;DWORD n=sizeof(buffer);HRESULT hr=IDirectPlayX_Receive(play,&from,&to,DPRECEIVE_ALL,buffer,&n);
        if(hr==DPERR_NOMESSAGES){
            require(!refusedAt||lostAt||now-refusedAt<10000,"FAIL sends refused without DPSYS_SESSIONLOST\r\n");
            Sleep(10);continue;
        }
        require(SUCCEEDED(hr),"FAIL receive\r\n");
        if(from==DPID_SYSMSG){
            DWORD type=((DPMSG_GENERIC *)buffer)->dwType;
            if(type==DPSYS_CREATEPLAYERORGROUP){
                DPMSG_CREATEPLAYERORGROUP *m=(void *)buffer;
                if(m->dwPlayerType!=DPPLAYERTYPE_PLAYER)continue;
                emit(put(put(hex(put(hex(put(0,"sys create id="),m->dpId)," flags="),m->dwFlags)," name="),m->dpnName.lpszShortNameA));
                if(wait_for&&same(m->dpnName.lpszShortNameA,wait_for))waitId=m->dpId;
                if(host&&make_group&&!group&&same(m->dpnName.lpszShortNameA,"leaver")){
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
                if(m->dwPlayerType==DPPLAYERTYPE_PLAYER&&!same(m->dpnName.lpszShortNameA,gone))othersLeft=1;
                if(m->dwPlayerType!=DPPLAYERTYPE_PLAYER||!same(m->dpnName.lpszShortNameA,gone))continue;
                require(!kept,"FAIL abnormally ended player removed without KEEPALIVE\r\n");
                require(!departed,"FAIL departed player destroyed twice\r\n");
                require(!(m->dwFlags&DPPLAYER_LOCAL)&&!m->dpIdParent&&n>=sizeof(*m),"FAIL destroy message fields\r\n");
                require(!expect_group||ungrouped==m->dpId,"FAIL no DPSYS_DELETEPLAYERFROMGROUP before destroy\r\n");
                departed=1;departedId=m->dpId;
            } else if(type==DPSYS_HOST){
                emit(put(0,"sys host"));
                require(!hosted&&!lost,"FAIL unexpected DPSYS_HOST\r\n");hosted=1;
            } else if(type==DPSYS_SESSIONLOST){
                emit(put(0,"sys sessionlost"));
                require(lost&&!lostAt,"FAIL unexpected DPSYS_SESSIONLOST\r\n");
                lostAt=GetTickCount();
                require(IDirectPlayX_Send(play,player,DPID_ALLPLAYERS,DPSEND_GUARANTEED,chat,sizeof(chat))==DPERR_CONNECTIONLOST,
                        "FAIL send after DPSYS_SESSIONLOST\r\n");
            }
            continue;
        }
        if(from==player||silent)continue;
        if(n==sizeof(chat)&&!memcmp(buffer,chat,n)){
            if(waitId&&from==waitId)waitChats++;
            if(!kept&&gone&&!departed)continue;
            if(kept&&!(trigger&&now-trigger>=hold+10000))continue;
            if(from!=departedId)chats++;
        }
    }
    if(kept){
        struct census c={0,gone,0};IDirectPlayX_EnumPlayers(play,NULL,count_player,&c,0);
        require(c.id!=0,"FAIL abnormally ended player not kept\r\n");
    }
    if(!lost)require(SUCCEEDED(IDirectPlayX_DestroyPlayer(play,player)),"FAIL player destroy\r\n");
    require(SUCCEEDED(IDirectPlayX_Close(play)),"FAIL session close\r\n");IDirectPlayX_Release(play);
    if(lost)log_line("PASS LAN2 DirectPlay departure: session lost, sends refused\r\n");
    else if(kept)log_line("PASS LAN2 DirectPlay departure: abnormally ended peer kept without KEEPALIVE\r\n");
    else log_line("PASS LAN2 DirectPlay departure: peer removed, system messages, chat continues\r\n");
    ExitProcess(0);return 0;
}
