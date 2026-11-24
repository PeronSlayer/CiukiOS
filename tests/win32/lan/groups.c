/* IDirectPlay4 group traffic after the join, TCP/IP: groups, subgroups,
 * members and shortcuts created, changed and destroyed on one machine reach
 * the others with the system messages ([MC-DPL4CS] 3.1.4.6-3.1.4.15,
 * 3.1.5.11-3.1.5.24), and a machine that joins later gets them in the name
 * table. Roles: "host" (player "host"), "join --role=a" (player "a", joins
 * first), "join --role=b" (player "b", joins later and checks the name table).
 *   a: CreateGroup alpha, CreateGroupInGroup(alpha) beta, a in alpha, host in
 *      beta; once gamma exists: shortcut alpha in gamma.
 *   host: once a exists: CreateGroup gamma, a in gamma.
 *   b: the name table must show all of it, then it says "phase2".
 *   On phase2: host removes a from gamma, a removes the shortcut; then the
 *   host destroys alpha (created by a): beta goes first. All three must see
 *   every change. Host tests only. SPDX-License-Identifier: MIT */
#define COBJMACROS
#define INITGUID
#include "objbase.h"
#include "dplay.h"
#include "dplobby.h"
#include "common.h"
static const GUID unbound={0};
static const GUID application={0x63270210,0x7b23,0x4e12,{0x81,0x10,0x43,0x69,0x75,0x6b,0x69,0x33}};
static DPSESSIONDESC2 found;
static IDirectPlay4 *play;
static char line[256],events[8192];
static unsigned eventsUsed;
static struct {DPID id;char name[16];} names[64];
static unsigned nameCount;
static BOOL CALLBACK sessions(const DPSESSIONDESC2 *session,DWORD *timeout,DWORD flags,void *context)
{(void)timeout;(void)context;if(flags&DPESC_TIMEDOUT)return FALSE;found=*session;return FALSE;}
static unsigned put(unsigned n,const char *s){while(s&&*s&&n<sizeof(line)-3)line[n++]=*s++;return n;}
static void emit(unsigned n){line[n++]='\r';line[n++]='\n';line[n]=0;log_line(line);}
static int same(const char *a,const char *b){if(!a||!b)return 0;while(*a&&*a==*b){a++;b++;}return *a==*b;}
static void remember(DPID id,const char *name)
{
    unsigned i,k;
    if(!name)return;
    for(i=0;i<nameCount&&names[i].id!=id;i++);
    if(i==nameCount){if(nameCount==64)return;nameCount++;}
    names[i].id=id;for(k=0;name[k]&&k<15;k++)names[i].name[k]=name[k];names[i].name[k]=0;
}
static const char *name_of(DPID id)
{
    unsigned i;if(!id)return "0";
    for(i=0;i<nameCount;i++)if(names[i].id==id)return names[i].name;
    return "?";
}
static DPID id_of(const char *name)
{unsigned i;for(i=0;i<nameCount;i++)if(same(names[i].name,name))return names[i].id;return 0;}
static int contains(const char *haystack,const char *needle)
{
    const char *h;
    for(h=haystack;*h;h++){const char *a=h,*b=needle;while(*b&&*a==*b){a++;b++;}if(!*b)return 1;}
    return 0;
}
/* Each system message becomes "|kind:x:y" in the event log. */
static void event(const char *kind,const char *x,const char *y,const char *z)
{
    unsigned n=put(put(put(put(put(put(put(0,"|"),kind),":"),x),y?":":""),y),z?":":"");n=put(n,z);
    char token[96];
    if(n>=sizeof(token))n=sizeof(token)-1;
    memcpy(token,line,n);token[n]=0;
    if(eventsUsed+n+1<sizeof(events)){memcpy(events+eventsUsed,token,n);eventsUsed+=n;events[eventsUsed]=0;}
    emit(put(put(0,"event "),token+1));
}
static int seen(const char *token){return contains(events,token);}
static void chat(const char *text,DPID me)
{
    DWORD n=0;while(text[n])n++;
    require(SUCCEEDED(IDirectPlayX_Send(play,me,DPID_ALLPLAYERS,DPSEND_GUARANTEED,(void *)text,n+1)),"FAIL guaranteed send\r\n");
}
static BOOL CALLBACK learn(DPID id,DWORD type,const DPNAME *name,DWORD flags,void *context)
{(void)type;(void)flags;(void)context;if(name)remember(id,name->lpszShortNameA);return TRUE;}
/* The name table as a string: groups with their parent, members, shortcuts. */
struct table {char text[512];unsigned used;DPID parent;};
static void add(struct table *t,const char *s){while(*s&&t->used<sizeof(t->text)-1)t->text[t->used++]=*s++;t->text[t->used]=0;}
static BOOL CALLBACK member(DPID id,DWORD type,const DPNAME *name,DWORD flags,void *context)
{(void)type;(void)name;(void)flags;struct table *t=context;add(t," ");add(t,name_of(id));return TRUE;}
static BOOL CALLBACK shortcut(DPID id,DWORD type,const DPNAME *name,DWORD flags,void *context);
static BOOL CALLBACK group(DPID id,DWORD type,const DPNAME *name,DWORD flags,void *context)
{
    struct table *t=context;DPID parent=t->parent;(void)type;(void)flags;
    if(name)remember(id,name->lpszShortNameA);
    add(t,"[");add(t,name_of(id));add(t,"<");add(t,name_of(parent));add(t,":");
    IDirectPlayX_EnumGroupPlayers(play,id,NULL,member,t,0);
    add(t," /");t->parent=id;
    IDirectPlayX_EnumGroupsInGroup(play,id,NULL,shortcut,t,0);
    t->parent=parent;add(t,"]");
    return TRUE;
}
static BOOL CALLBACK shortcut(DPID id,DWORD type,const DPNAME *name,DWORD flags,void *context)
{
    struct table *t=context;
    if(flags&DPENUMGROUPS_SHORTCUT){(void)type;(void)name;add(t," ~");add(t,name_of(id));return TRUE;}
    return group(id,type,name,flags,context);
}
static void table(struct table *t)
{t->used=0;t->text[0]=0;t->parent=0;IDirectPlayX_EnumGroups(play,NULL,group,t,0);}
int WINAPI entry(void)
{
    IDirectPlay *base=NULL;IDirectPlayLobbyA *lobby_base=NULL;IDirectPlayLobby3A *lobby=NULL;
    GUID provider=DPSPGUID_TCPIP;BYTE address[512];DWORD bytes=sizeof(address);DPCOMPOUNDADDRESSELEMENT parts[2];char inet[]="";
    int host=option(" host"),a=option(" --role=a"),b=option(" --role=b");
    const char *me_name=host ? "host" : a ? "a" : "b";
    require(host||a||b,"FAIL role\r\n");
    require(SUCCEEDED(DirectPlayCreate((GUID *)&unbound,&base,NULL)),"FAIL DirectPlayCreate\r\n");
    require(SUCCEEDED(IDirectPlay_QueryInterface(base,&IID_IDirectPlay4A,(void **)&play)),"FAIL IDirectPlay4A\r\n");IDirectPlay_Release(base);
    require(SUCCEEDED(DirectPlayLobbyCreateA(NULL,&lobby_base,NULL,NULL,0)),"FAIL lobby create\r\n");
    require(SUCCEEDED(IDirectPlayLobby_QueryInterface(lobby_base,&IID_IDirectPlayLobby3A,(void **)&lobby)),"FAIL Lobby3A\r\n");IDirectPlayLobby_Release(lobby_base);
    parts[0]=(DPCOMPOUNDADDRESSELEMENT){DPAID_ServiceProvider,sizeof(provider),&provider};
    parts[1]=(DPCOMPOUNDADDRESSELEMENT){DPAID_INet,sizeof(inet),inet};
    require(SUCCEEDED(IDirectPlayLobby_CreateCompoundAddress(lobby,parts,2,address,&bytes)),"FAIL compound address\r\n");IDirectPlayLobby_Release(lobby);
    require(SUCCEEDED(IDirectPlayX_InitializeConnection(play,address,0)),"FAIL connection initialization\r\n");
    DPSESSIONDESC2 session={0};session.dwSize=sizeof(session);session.guidApplication=application;session.dwMaxPlayers=8;
    session.lpszSessionNameA="CiukiOS LAN2 groups";
    if(host)require(SUCCEEDED(IDirectPlayX_Open(play,&session,DPOPEN_CREATE)),"FAIL session create\r\n");
    else {
        DWORD start=GetTickCount();while(!found.dwSize&&GetTickCount()-start<60000){
            require(SUCCEEDED(IDirectPlayX_EnumSessions(play,&session,1000,sessions,NULL,DPENUMSESSIONS_AVAILABLE)),"FAIL session enumeration\r\n");Sleep(250);
        }
        require(found.dwSize!=0,"FAIL session timeout\r\n");session.guidInstance=found.guidInstance;
        require(SUCCEEDED(IDirectPlayX_Open(play,&session,DPOPEN_JOIN)),"FAIL session join\r\n");
    }
    DPID me;DPNAME dpname={0};dpname.dwSize=sizeof(dpname);dpname.lpszShortNameA=(char *)me_name;
    require(SUCCEEDED(IDirectPlayX_CreatePlayer(play,&me,&dpname,NULL,NULL,0,0)),"FAIL player create\r\n");
    remember(me,me_name);
    IDirectPlayX_EnumPlayers(play,NULL,learn,NULL,0);
    emit(put(put(0,"LAN2 groups "),me_name));
    if(a){
        DPID alpha,beta,hostPlayer=id_of("host");DPNAME n={0};n.dwSize=sizeof(n);
        require(hostPlayer!=0,"FAIL host player unknown\r\n");
        n.lpszShortNameA=(char *)"alpha";require(SUCCEEDED(IDirectPlayX_CreateGroup(play,&alpha,&n,NULL,0,0)),"FAIL CreateGroup alpha\r\n");remember(alpha,"alpha");
        n.lpszShortNameA=(char *)"beta";require(SUCCEEDED(IDirectPlayX_CreateGroupInGroup(play,alpha,&beta,&n,NULL,0,0)),"FAIL CreateGroupInGroup beta\r\n");remember(beta,"beta");
        require(SUCCEEDED(IDirectPlayX_AddPlayerToGroup(play,alpha,me)),"FAIL AddPlayerToGroup alpha a\r\n");
        require(SUCCEEDED(IDirectPlayX_AddPlayerToGroup(play,beta,hostPlayer)),"FAIL AddPlayerToGroup beta host\r\n");
    }
    char buffer[2048];struct table t;
    DWORD start=GetTickCount(),finished=0,lastPoll=0;
    int phase1=0,phase2=0,shortcutAdded=0,removed=0,unlinked=0,destroyed=0,gammaMade=0,verified=0;
    for(;;){
        DWORD now=GetTickCount();
        require(now-start<90000,"FAIL groups timeout\r\n");
        if(finished&&now-finished>=4000)break;
        DPID from,to;DWORD n=sizeof(buffer);HRESULT hr=IDirectPlayX_Receive(play,&from,&to,DPRECEIVE_ALL,buffer,&n);
        if(hr==DPERR_NOMESSAGES){
            Sleep(20);
            if(b&&!phase2&&now-lastPoll>=300){
                lastPoll=now;table(&t);
                if(contains(t.text,"[alpha<0: a /[beta<alpha: host /]]")&&contains(t.text,"[gamma<0: a / ~alpha]")){
                    emit(put(put(0,"name table "),t.text));chat("phase2",me);phase2=1;
                }
            }
        } else {
            require(SUCCEEDED(hr),"FAIL receive\r\n");
            if(from==DPID_SYSMSG){
                DWORD type=((DPMSG_GENERIC *)buffer)->dwType;
                if(type==DPSYS_CREATEPLAYERORGROUP){
                    DPMSG_CREATEPLAYERORGROUP *m=(void *)buffer;
                    remember(m->dpId,m->dpnName.lpszShortNameA);
                    if(m->dwPlayerType==DPPLAYERTYPE_PLAYER)event("cp",name_of(m->dpId),NULL,NULL);
                    else event("cg",name_of(m->dpId),name_of(m->dpIdParent),(m->dwFlags&DPGROUP_LOCAL) ? "L" : "");
                } else if(type==DPSYS_DESTROYPLAYERORGROUP){
                    DPMSG_DESTROYPLAYERORGROUP *m=(void *)buffer;
                    if(m->dwPlayerType==DPPLAYERTYPE_PLAYER)event("xp",name_of(m->dpId),NULL,NULL);
                    else event("xg",name_of(m->dpId),name_of(m->dpIdParent),NULL);
                } else if(type==DPSYS_ADDPLAYERTOGROUP){
                    DPMSG_ADDPLAYERTOGROUP *m=(void *)buffer;event("ap",name_of(m->dpIdGroup),name_of(m->dpIdPlayer),NULL);
                } else if(type==DPSYS_DELETEPLAYERFROMGROUP){
                    DPMSG_DELETEPLAYERFROMGROUP *m=(void *)buffer;event("dp",name_of(m->dpIdGroup),name_of(m->dpIdPlayer),NULL);
                } else if(type==DPSYS_ADDGROUPTOGROUP){
                    DPMSG_ADDGROUPTOGROUP *m=(void *)buffer;event("ag",name_of(m->dpIdParentGroup),name_of(m->dpIdGroup),NULL);
                } else if(type==DPSYS_DELETEGROUPFROMGROUP){
                    DPMSG_DELETEGROUPFROMGROUP *m=(void *)buffer;event("dg",name_of(m->dpIdParentGroup),name_of(m->dpIdGroup),NULL);
                }
            } else if(from!=me&&same(buffer,"phase1"))phase1=1;
            else if(from!=me&&same(buffer,"phase2"))phase2=1;
        }
        if(host&&!gammaMade&&seen("|cp:a")){
            DPID gamma;DPNAME g={0};g.dwSize=sizeof(g);g.lpszShortNameA=(char *)"gamma";
            require(SUCCEEDED(IDirectPlayX_CreateGroup(play,&gamma,&g,NULL,0,0)),"FAIL CreateGroup gamma\r\n");remember(gamma,"gamma");
            require(SUCCEEDED(IDirectPlayX_AddPlayerToGroup(play,gamma,id_of("a"))),"FAIL AddPlayerToGroup gamma a\r\n");
            gammaMade=1;
        }
        if(a&&!shortcutAdded&&seen("|cg:gamma:0:")&&id_of("gamma")){
            require(SUCCEEDED(IDirectPlayX_AddGroupToGroup(play,id_of("gamma"),id_of("alpha"))),"FAIL AddGroupToGroup gamma alpha\r\n");
            shortcutAdded=1;
        }
        if(host&&!phase1&&seen("|cg:alpha:0:")&&seen("|cg:beta:alpha:")&&seen("|ap:alpha:a")&&seen("|ap:beta:host")&&
           seen("|ag:gamma:alpha")&&seen("|cg:gamma:0:L")&&seen("|ap:gamma:a")){
            require(!seen("|cg:alpha:0:L")&&!seen("|cg:beta:alpha:L"),"FAIL remote group marked local\r\n");
            chat("phase1",me);phase1=1;
        }
        if(phase2&&host&&!removed){
            require(SUCCEEDED(IDirectPlayX_DeletePlayerFromGroup(play,id_of("gamma"),id_of("a"))),"FAIL DeletePlayerFromGroup gamma a\r\n");removed=1;
        }
        if(phase2&&a&&!unlinked){
            require(seen("|cg:alpha:0:L")&&seen("|cg:beta:alpha:L")&&seen("|ap:alpha:a")&&seen("|ap:beta:host")&&
                    seen("|cg:gamma:0:")&&!seen("|cg:gamma:0:L")&&seen("|ap:gamma:a")&&seen("|ag:gamma:alpha"),"FAIL a: group events before phase2\r\n");
            require(SUCCEEDED(IDirectPlayX_DeleteGroupFromGroup(play,id_of("gamma"),id_of("alpha"))),"FAIL DeleteGroupFromGroup gamma alpha\r\n");unlinked=1;
        }
        if(host&&removed&&!destroyed&&seen("|dg:gamma:alpha")){
            require(SUCCEEDED(IDirectPlayX_DestroyGroup(play,id_of("alpha"))),"FAIL DestroyGroup alpha\r\n");destroyed=1;
        }
        if(!verified&&seen("|dp:gamma:a")&&seen("|dg:gamma:alpha")&&seen("|dp:beta:host|xg:beta:alpha|dp:alpha:a|xg:alpha:0")){
            table(&t);emit(put(put(0,"final name table "),t.text));
            require(same(t.text,"[gamma<0: /]"),"FAIL final name table\r\n");
            require(IDirectPlayX_DestroyGroup(play,id_of("alpha"))==DPERR_INVALIDPLAYER,"FAIL destroyed group still known\r\n");
            verified=1;finished=now;
        }
    }
    require(SUCCEEDED(IDirectPlayX_Close(play)),"FAIL session close\r\n");IDirectPlayX_Release(play);
    log_line("PASS LAN2 DirectPlay groups: create, members, shortcuts, destroy reach every machine\r\n");ExitProcess(0);return 0;
}
