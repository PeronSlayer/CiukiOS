/* SPDX-License-Identifier: MIT: real Find Computer/connection controls with
 * scripted UDP name service, canonical serial profiles and storage races. */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include "../../../apps/control/profile_lock.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include "../../../apps/libdeskui/deskui.h"
#pragma clang diagnostic pop
#include <assert.h>
#include "../../../apps/desktop/network_launch.h"
static char cache_path[512],lmhosts_path[512];
static uint64_t milliseconds=10000;
static unsigned char sent[50];
static int sockets,sends,receives,socket_closed,invalid_reply;
static int fake_clock(clockid_t id,struct timespec *t)
{ assert(id==CLOCK_MONOTONIC);milliseconds+=10;t->tv_sec=(time_t)(milliseconds/1000);t->tv_nsec=(long)(milliseconds%1000)*1000000;return 0; }
static int fake_socket(int family,int type,int protocol)
{ assert(family==AF_INET && type==(SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC) && !protocol);sockets++;return 89; }
static int fake_setsockopt(int fd,int level,int name,const void *data,socklen_t n)
{ assert(fd==89 && level==SOL_SOCKET && name==SO_BROADCAST && n==sizeof(int) && *(const int *)data==1);return 0; }
static ssize_t fake_sendto(int fd,const void *data,size_t n,int flags,const struct sockaddr *to,socklen_t bytes)
{
    const struct sockaddr_in *a=(const void *)to;
    assert(fd==89 && n==50 && !flags && bytes==sizeof(*a) && a->sin_family==AF_INET && a->sin_port==htons(137) && (a->sin_addr.s_addr==INADDR_BROADCAST || a->sin_addr.s_addr==htonl(0xc0a801ffu) || a->sin_addr.s_addr==htonl(0x0a0000ffu)));
    memcpy(sent,data,50);sends++;return 50;
}
static int fake_poll(struct pollfd *fds,nfds_t count,int timeout)
{ assert(count==1 && fds[0].fd==89 && timeout>0 && timeout<=50);milliseconds+=(unsigned)timeout;fds[0].revents=POLLIN;return 1; }
static ssize_t fake_recvfrom(int fd,void *data,size_t cap,int flags,struct sockaddr *from,socklen_t *bytes)
{
    assert(fd==89 && cap>=68 && !flags && *bytes==sizeof(struct sockaddr_in));receives++;
    unsigned char *p=data;memcpy(p,sent,50);p[2]=0x85;p[3]=0;p[6]=0;p[7]=1;
    const unsigned char answer[]={0xc0,0x0c,0,0x20,0,1,0,0,0,30,0,6,0,0,192,168,1,77};memcpy(p+50,answer,sizeof(answer));
    if (invalid_reply==1) p[0]^=1;
    struct sockaddr_in *a=(void *)from;memset(a,0,sizeof(*a));a->sin_family=AF_INET;a->sin_port=htons(137);a->sin_addr.s_addr=htonl(0xc0a8014du);
    if (invalid_reply==2) { memset(p+68,0,cap-68);return (ssize_t)cap; }
    if (invalid_reply==3) *bytes=sizeof(*a)-1;
    if (invalid_reply==4) a->sin_port=htons(138);
    if (invalid_reply==5) a->sin_addr.s_addr=htonl(0xe0000001u);
    if (invalid_reply==6) a->sin_addr.s_addr=htonl(0xc0a8024du);
    return 68;
}
static int fake_close(int fd) { if (fd==89) { socket_closed++;return 0; }return close(fd); }
#define FILES_NETWORK_TEST
#define FN_CACHE_PATH cache_path
#define FN_LMHOSTS_PATH lmhosts_path
#define clock_gettime fake_clock
#define socket fake_socket
#define setsockopt fake_setsockopt
#define sendto fake_sendto
#define recvfrom fake_recvfrom
#define poll fake_poll
#define close fake_close
#include "../../../apps/files/network_objects.inc"
#undef close
#undef socket
#undef setsockopt
#undef sendto
#undef recvfrom
#undef poll
#undef clock_gettime
static int interfaces(unsigned index,struct fn_interface *out,unsigned *count)
{
    assert(index<2);*count=2;*out=(struct fn_interface){htonl(index?0x0a000001u:0xc0a80101u),htonl(0xffffff00u)};return 0;
}
static struct du_ui ui;
static struct fn_objects app;
static uint32_t pixels[600*430];
static char launched_program[32],launched_path[384];
static int launch(void *ctx,const char *program,const char *path)
{ (void)ctx;snprintf(launched_program,sizeof(launched_program),"%s",program);snprintf(launched_path,sizeof(launched_path),"%s",path);return 0; }
static void click(int id)
{
    struct du_widget *w=du_get(&ui,id);assert(w && !w->disabled);
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.value=w->box.x+w->box.w/2,.value2=w->box.y+w->box.h/2};du_input(&ui,&e);
    e=(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=CIUKI_BUTTON_LEFT,.value=1};du_input(&ui,&e);e.value=0;du_input(&ui,&e);
}
static void wait_job(void)
{
    for (unsigned i=0;app.job.started && i<5000;i++) { fn_idle(&app);struct timespec delay={.tv_nsec=1000000};nanosleep(&delay,NULL); }
    assert(!app.job.started);
}
static void frame(const char *folder,const char *name)
{
    du_render(&ui);char path[512];snprintf(path,sizeof(path),"%s/%s.xrgb",folder,name);
    FILE *f=fopen(path,"wb");assert(f && fwrite(pixels,1,sizeof(pixels),f)==sizeof(pixels) && !fclose(f));
    snprintf(path,sizeof(path),"%s/%s.size",folder,name);f=fopen(path,"w");assert(f && fprintf(f,"600 430\n")>0 && !fclose(f));
    for (unsigned i=0;i<ui.count;i++) assert(ui.widgets[i].box.x>=0 && ui.widgets[i].box.y>=0 && ui.widgets[i].box.x+ui.widgets[i].box.w<=600 && ui.widgets[i].box.y+ui.widgets[i].box.h<=430);
}
static void packet_tests(void)
{
    assert(desk_files_network_launch("files","dialup:") && desk_files_network_launch("files","\\\\PEER"));
    assert(!desk_files_network_launch("files","\\\\PEER\\share") && !desk_files_network_launch("files","computer:"));
    assert(desk_files_network_launch("netshare","folder:/") && desk_files_network_launch("netshare","folder:/Documents"));
    assert(!desk_files_network_launch("netshare","folder:/Documents/../system") && !desk_files_network_launch("serial","--command=oops"));
    assert(desk_files_network_launch("serial","/Documents/Modem.cserial"));
    assert(!desk_files_network_launch("serial","/Documents\\..\\system/Modem.cserial") && !desk_files_network_launch("serial","//server/share.cserial"));
    unsigned char packet[68];fn_nb_query("PEER",0x7432,packet);assert(packet[12]==32 && packet[45]==0 && fn_be16(packet+46)==0x20);
    packet[2]=0x85;packet[3]=0;packet[7]=1;
    const unsigned char rr[]={0xc0,0x0c,0,0x20,0,1,0,0,0,30,0,6,0,0,192,168,1,77};memcpy(packet+50,rr,sizeof(rr));char ip[16];
    assert(fn_nb_answer(packet,sizeof(packet),0x7432,"peer",ip) && !strcmp(ip,"192.168.1.77"));
    unsigned char omitted[62];memcpy(omitted,packet,12);omitted[5]=0;memcpy(omitted+12,packet+12,34);memcpy(omitted+46,packet+52,16);
    assert(fn_nb_answer(omitted,sizeof(omitted),0x7432,"peer",ip));
    unsigned char padded[69];memcpy(padded,packet,68);padded[68]=0;assert(!fn_nb_answer(padded,sizeof(padded),0x7432,"peer",ip));
    unsigned char hi=packet[21],lo=packet[22];packet[21]='A';packet[22]='A';assert(!fn_nb_answer(packet,sizeof(packet),0x7432,"peer",ip));packet[21]=hi;packet[22]=lo;
    for (size_t n=0;n<sizeof(packet);n++) assert(!fn_nb_answer(packet,n,0x7432,"peer",ip));
    assert(!fn_nb_answer(packet,sizeof(packet),0x7433,"peer",ip));assert(!fn_nb_answer(packet,sizeof(packet),0x7432,"other",ip));
    packet[51]=51;assert(!fn_nb_answer(packet,sizeof(packet),0x7432,"peer",ip));packet[51]=12;
    packet[63]=6;packet[62]=0x80;assert(!fn_nb_answer(packet,sizeof(packet),0x7432,"peer",ip));packet[62]=0;packet[63]=0;
    packet[61]=5;assert(!fn_nb_answer(packet,sizeof(packet),0x7432,"peer",ip));
    assert(fn_match("p*?r","PEER") && !fn_match("p*?x","PEER") && fn_match("*","PEER"));
}
/* fx-netnbhd: the daemon's published view (apps/netshare/browse_view.h):
 * held entries are shown until the daemon republishes without them. */
static void cache_write(const struct ns_browser *b)
{ FILE *f=fopen(cache_path,"wb");assert(f && fwrite(b,1,sizeof(*b),f)==sizeof(*b) && !fclose(f)); }
static void cache_tests(void)
{
    static struct ns_browser view;memset(&view,0,sizeof(view));strcpy(view.selected,"WORKGROUP");
    strcpy(view.peers[3].name,"BROWSED");strcpy(view.peers[3].comment,"Workgroup announcement");strcpy(view.peers[3].group,"WORKGROUP");
    const unsigned char ip[4]={10,0,0,2};memcpy(&view.peers[3].address,ip,4);view.peers[3].types=3;view.peers[3].expires=NS_HELD;
    strcpy(view.groups[0].name,"WORKGROUP");view.groups[0].expires=NS_HELD;
    cache_write(&view);
    struct fn_objects found={0};strcpy(found.query,"brow*");fn_lookup(&found);assert(found.count==1 && !strcmp(found.peers[0].name,"BROWSED") && !strcmp(found.peers[0].address,"10.0.0.2"));
    strcpy(found.query,"WORK*");fn_lookup(&found);assert(!found.count);   /* workgroups are not computers */
    view.peers[3].expires=milliseconds;cache_write(&view);strcpy(found.query,"*");fn_lookup(&found);assert(!found.count); /* a timed entry expires */
    memset(&view.peers[3],0,sizeof(view.peers[3]));cache_write(&view);fn_lookup(&found);assert(!found.count);
    /* The pre-fx-netshare-io 64 x 80-byte layout is not this view. */
    unsigned char old[64*80];memset(old,0,sizeof(old));strcpy((char *)old,"BROWSED");
    FILE *f=fopen(cache_path,"wb");assert(f && fwrite(old,1,sizeof(old),f)==sizeof(old) && !fclose(f));fn_lookup(&found);assert(!found.count);
    assert(!unlink(cache_path));
}
static void lmhosts_tests(void)
{
    FILE *f=fopen(lmhosts_path,"w");assert(f && fputs("192.168.1.99 STATIC #PRE\n10.0.0.7 \"SERVICE        \\0x20\"\n",f)>=0 && !fclose(f));
    struct fn_objects found={0};strcpy(found.query,"static");int before=sockets;fn_lookup(&found);
    assert(found.count==1 && !strcmp(found.peers[0].address,"192.168.1.99") && sockets==before);
    strcpy(found.query,"service");fn_lookup(&found);assert(found.count==1 && !strcmp(found.peers[0].address,"10.0.0.7") && sockets==before);
    assert(!unlink(lmhosts_path));
}
static void find_tests(const char *frames)
{
    memset(&app,0,sizeof(app));du_init(&ui,pixels,600,430);app.launch=launch;app.interface=interfaces;fn_attach(&app,&ui,0,NULL);
    du_set_text(du_get(&ui,FN_QUERY),"PEER");click(FN_SEARCH);assert(app.job.started);wait_job();assert(app.count==1 && sockets==1 && sends==2 && receives==1 && socket_closed==1);
    assert(!strcmp(app.peers[0].name,"PEER") && !strcmp(app.peers[0].address,"192.168.1.77"));frame(frames,"find-computer");
    char status[sizeof(app.status)];memcpy(status,app.status,sizeof(status));
    assert(!ciuki_intl_set_language("it"));app.status[0]=0;fn_build(&app);
    assert(!strcmp(du_get(&ui,FN_OPEN)->text,"&Apri computer"));frame(frames,"find-computer-it");
    click(FN_OPEN);assert(!strcmp(launched_program,"files") && !strcmp(launched_path,"\\\\PEER"));
    assert(!ciuki_intl_set_language("en"));memcpy(app.status,status,sizeof(status));fn_build(&app);
    invalid_reply=1;du_set_text(du_get(&ui,FN_QUERY),"MISSING");click(FN_SEARCH);wait_job();assert(!app.count && sockets==2 && sends==6 && socket_closed==2);invalid_reply=0;
    du_set_text(du_get(&ui,FN_QUERY),"too-long-computer-name");click(FN_SEARCH);assert(!app.job.started && strstr(du_get(&ui,FN_STATUS)->text,"NetBIOS"));
    du_set_text(du_get(&ui,FN_QUERY),"CANCELLED");click(FN_SEARCH);click(FN_STOP);wait_job();assert(strstr(app.status,"stopped"));
    fn_destroy(&app);
}
static void transport_rejection_tests(void)
{
    for (int bad=2;bad<=6;bad++) { struct fn_objects found={0};found.interface=interfaces;strcpy(found.query,"FORGED");invalid_reply=bad;fn_lookup(&found);assert(!found.count); }
    invalid_reply=0;
}
struct modem_fixture {
    uint64_t time;
    char command[128],reply[256];size_t command_bytes,reply_bytes,reply_at;
    unsigned opened,closed,controls,dials,ppp,input,output,status,stop,partial,hangup;
    int failure;struct dp_call *call;
};
static int modem_open(void *v,unsigned port)
{ struct modem_fixture *m=v;assert(port==3);m->opened++;return 93; }
static unsigned modem_ppp_flags=7;   /* fx-gap61 NW-11: 15 adds CIUKI_PPP_COMPRESS */
static int modem_control(void *v,int fd,uint32_t op,void *record,size_t bytes)
{
    struct modem_fixture *m=v;assert(fd==93);m->controls++;
    if(op==COM_SET_LINE) { const struct ciuki_com_line *q=record;assert(bytes==sizeof(*q) && q->baud==57600 && q->data_bits==8 && q->stop_bits==1);return 0; }
    if(op==COM_SET_MODEM) { const struct ciuki_com_modem *q=record;assert(bytes==sizeof(*q));if(!q->outputs)m->hangup++;return 0; }
    if(op==COM_PPP_START) { struct ciuki_ppp_config *q=record;assert(bytes==sizeof(*q) && !q->token && q->flags==modem_ppp_flags && q->authentication==15 && !strcmp(q->username,"OFFICE\\tester") && !strcmp(q->password,"secret"));m->ppp++;q->token=99;return 0; }
    if(op==COM_PPP_INPUT) { struct ciuki_ppp_data *q=record;assert(bytes==sizeof(*q) && q->token==99 && ((q->length==4 && q->data[0]==0x7e) || (q->length==1 && q->data[0]==10)));if(q->length==4)m->input++;return 0; }
    if(op==COM_PPP_OUTPUT) { struct ciuki_ppp_data *q=record;assert(bytes==sizeof(*q) && q->token==99 && q->length==CIUKI_PPP_CHUNK);q->length=m->output++?0:5;if(q->length)memcpy(q->data,"PPP!!",5);return 0; }
    struct ciuki_ppp_status *q=record;assert(bytes==sizeof(*q) && q->token==99);
    if(op==COM_PPP_STOP) { m->stop++;q->state=CIUKI_PPP_CLOSING;return 0; }
    assert(op==COM_PPP_STATUS);m->status++;q->phase=10;q->address=htonl(0xac100102);q->state=m->stop?CIUKI_PPP_IDLE:CIUKI_PPP_CONNECTED;
    if(m->failure==2) { q->state=CIUKI_PPP_FAILED;q->error=-EACCES; }
    else if(m->status==5 && m->call)__atomic_store_n(&m->call->stop,1,__ATOMIC_RELEASE);
    return 0;
}
static ssize_t modem_write(void *v,int fd,const void *data,size_t bytes)
{
    struct modem_fixture *m=v;assert(fd==93);size_t n=bytes<3?bytes:3;if(n<bytes)m->partial++;
    if(m->ppp)return m->failure==4?(ssize_t)bytes+1:(ssize_t)n;
    for(size_t i=0;i<n;i++) {
        char ch=((const char *)data)[i];assert(m->command_bytes+1<sizeof(m->command));m->command[m->command_bytes++]=ch;
        if(ch=='\r') {
            m->command[m->command_bytes]=0;
            if(!strcmp(m->command,"ATZ\r") || !strcmp(m->command,"ATE0V1&C1&D2\r"))snprintf(m->reply,sizeof(m->reply),"\r\nOK\r\n");
            else { assert(!strcmp(m->command,"ATDT5551234\r"));m->dials++;snprintf(m->reply,sizeof(m->reply),"\r\n%s\r\n",m->failure==1?"BUSY":"CONNECT 57600"); }
            m->reply_bytes=strlen(m->reply);m->reply_at=0;m->command_bytes=0;
        }
    }return (ssize_t)n;
}
static ssize_t modem_read(void *v,int fd,void *data,size_t bytes)
{
    struct modem_fixture *m=v;assert(fd==93 && bytes);
    if(m->reply_at<m->reply_bytes) { ((unsigned char *)data)[0]=(unsigned char)m->reply[m->reply_at++];return 1; }
    if(m->ppp && m->failure==3)return (ssize_t)bytes+1;
    if(m->ppp && !m->input) { assert(bytes>=4);memcpy(data,"\x7e\xff\xc0\x21",4);return 4; }
    errno=EAGAIN;return -1;
}
static void modem_close(void *v,int fd) { struct modem_fixture *m=v;assert(fd==93);m->closed++; }
static uint64_t modem_now(void *v) { return ((struct modem_fixture *)v)->time; }
static void modem_sleep(void *v,unsigned ms) { ((struct modem_fixture *)v)->time+=ms; }
static struct dp_ops modem_ops(struct modem_fixture *m)
{ return (struct dp_ops){modem_open,modem_control,modem_read,modem_write,modem_close,modem_now,modem_sleep,m,NULL}; }
static struct fn_connection modem_connection(void)
{ return (struct fn_connection){.name="Modem",.phone="5551234",.port=3,.baud=57600,.data=8,.stop=1,.outputs=11,.authentication=15,.ppp_flags=7,.username="tester",.domain="OFFICE",.password="secret"}; }
static void modem_wake(void *v) { (*(unsigned *)v)++; }
/* fx-net-scope: model of the kernel tunnel slot (syscall 90 with CIUKI_DUN_VPN). */
struct tunnel_fixture { struct ciuki_dialup slot,connect;unsigned gets,connects,disconnects,refuse,connected;uint64_t time;struct dp_call *call; };
static int tunnel_call(void *v,unsigned op,struct ciuki_dialup *r)
{
    struct tunnel_fixture *t=v;assert(r->flags&CIUKI_DUN_VPN);
    if(op==CIUKI_DUN_CONNECT) {
        assert(r->generation==t->slot.generation && !strcmp(r->password,"vpnpass"));t->connect=*r;t->connects++;t->slot.generation++;
        if(t->refuse) { t->slot.state=CIUKI_DUN_FAILED;t->slot.error=-EACCES; } else t->slot.state=CIUKI_DUN_DIALING;
    } else if(op==CIUKI_DUN_DISCONNECT) { assert(r->generation==t->slot.generation);t->disconnects++;t->slot.state=CIUKI_DUN_OFFLINE;t->slot.address=0; }
    else {
        assert(op==CIUKI_DUN_GET);t->gets++;
        if(t->slot.state==CIUKI_DUN_DIALING)t->slot.state=CIUKI_DUN_NEGOTIATING;
        else if(t->slot.state==CIUKI_DUN_NEGOTIATING) { t->slot.state=CIUKI_DUN_CONNECTED;t->slot.address=htonl(0x0a080002);t->slot.peer=htonl(0x0a080001); }
        else if(t->slot.state==CIUKI_DUN_CONNECTED && !t->connected++)__atomic_store_n(&t->call->stop,1,__ATOMIC_RELEASE);   /* the folder's Disconnect */
    }
    *r=t->slot;memset(r->password,0,sizeof(r->password));return 0;
}
static uint64_t tunnel_now(void *v) { return ((struct tunnel_fixture *)v)->time; }
static void tunnel_sleep(void *v,unsigned ms) { ((struct tunnel_fixture *)v)->time+=ms; }
static void tunnel_tests(void)
{
    for(unsigned refuse=0;refuse<2;refuse++) {
        struct tunnel_fixture t={.slot={.version=1,.size=sizeof(struct ciuki_dialup),.generation=21,.flags=CIUKI_DUN_VPN},.refuse=refuse};
        struct fn_connection vpn={.name="Office VPN",.phone="vpn.example.test",.port=FN_VPN_PORT,.baud=57600,.data=8,.stop=1,.outputs=3,.authentication=8,
            .ppp_flags=CIUKI_PPP_DEFAULT_ROUTE|CIUKI_PPP_PEER_DNS|FN_PPP_ENCRYPT,.username="alice",.domain="OFFICE",.password="vpnpass"};
        assert(fn_connection_valid(&vpn));
        struct dp_call call={.connection=vpn};call.ops=(struct dp_ops){.now=tunnel_now,.sleep=tunnel_sleep,.context=&t,.tunnel=tunnel_call};t.call=&call;assert(!pthread_mutex_init(&call.lock,NULL));
        dp_worker(&call);
        assert(t.connects==1 && !strcmp(t.connect.phone,"vpn.example.test") && !strcmp(t.connect.user,"OFFICE\\alice"));
        assert(t.connect.flags==(CIUKI_DUN_VPN|CIUKI_DUN_DEFAULT_ROUTE|CIUKI_DUN_ENCRYPTED_PASSWORD|CIUKI_DUN_ENCRYPT_DATA) && !call.connection.password[0]);
        if(refuse) assert(call.error==-EACCES && strstr(call.progress,"failed") && !t.disconnects);
        else assert(!call.error && t.connected && t.disconnects==1 && !strcmp(call.progress,"Disconnected"));
        pthread_mutex_destroy(&call.lock);
    }
    {   /* fx-gap61 NW-11: the tunnel carries "Enable software compression" as CIUKI_DUN_COMPRESS. */
        struct tunnel_fixture t={.slot={.version=1,.size=sizeof(struct ciuki_dialup),.generation=21,.flags=CIUKI_DUN_VPN}};
        struct fn_connection vpn={.name="Office VPN",.phone="vpn.example.test",.port=FN_VPN_PORT,.baud=57600,.data=8,.stop=1,.outputs=3,.authentication=8,
            .ppp_flags=FN_PPP_ENCRYPT|FN_PPP_COMPRESS,.username="alice",.password="vpnpass"};
        struct dp_call call={.connection=vpn};call.ops=(struct dp_ops){.now=tunnel_now,.sleep=tunnel_sleep,.context=&t,.tunnel=tunnel_call};t.call=&call;assert(!pthread_mutex_init(&call.lock,NULL));
        dp_worker(&call);assert(t.connects==1 && t.connect.flags==(CIUKI_DUN_VPN|CIUKI_DUN_ENCRYPTED_PASSWORD|CIUKI_DUN_ENCRYPT_DATA|CIUKI_DUN_COMPRESS));pthread_mutex_destroy(&call.lock);
    }
    struct fn_connection bad={.name="Bad",.phone="vpn example",.port=FN_VPN_PORT,.baud=57600,.data=8,.stop=1,.outputs=3,.authentication=15,.ppp_flags=7};
    assert(!fn_connection_valid(&bad));strcpy(bad.phone,"vpn.example.test");bad.legacy=1;assert(!fn_connection_valid(&bad));
    bad.legacy=0;assert(fn_connection_valid(&bad));strcpy(bad.phone,"5551234");bad.port=9;assert(!fn_connection_valid(&bad));
}
static void modem_tests(void)
{
    unsigned publications=0;struct du_ui notifier={.wake=modem_wake,.wake_ctx=&publications};struct dp_call idle={.ui=&notifier};assert(!pthread_mutex_init(&idle.lock,NULL));
    struct ciuki_ppp_status status={.version=CIUKI_PPP_VERSION,.size=sizeof(status),.state=CIUKI_PPP_CONNECTED};
    dp_progress(&idle,"Connected",0,&status);assert(publications==1);
    for(unsigned i=0;i<100;i++)dp_progress(&idle,"Connected",0,&status);
    assert(publications==1);status.received++;dp_progress(&idle,"Connected",0,&status);assert(publications==2);
    dp_progress(&idle,"Disconnecting...",0,&status);assert(publications==3);pthread_mutex_destroy(&idle.lock);
    for(int failure=0;failure<5;failure++) {
        struct modem_fixture fixture={.failure=failure};struct dp_call call={.connection=modem_connection()};fixture.call=&call;call.ops=modem_ops(&fixture);assert(!pthread_mutex_init(&call.lock,NULL));dp_worker(&call);
        assert(fixture.opened==1 && fixture.closed==1 && fixture.hangup==2 && fixture.dials==1 && fixture.partial);
        if(failure==1)assert(!fixture.ppp && call.error==-EBUSY && strstr(call.progress,"failed"));
        else if(failure==2)assert(fixture.ppp==1 && call.error==-EACCES);
        else if(failure==3 || failure==4)assert(fixture.ppp==1 && call.error==-EIO);
        else assert(fixture.ppp==1 && fixture.input==1 && fixture.stop==1 && !call.error && !strcmp(call.progress,"Disconnected"));
        assert(!call.connection.password[0]);pthread_mutex_destroy(&call.lock);
    }
    /* fx-gap61 NW-11: "Enable software compression" reaches the kernel PPP start (CIUKI_PPP_COMPRESS); off sends nothing. */
    {   modem_ppp_flags=7|CIUKI_PPP_COMPRESS;
        struct modem_fixture fixture={.failure=0};struct dp_call call={.connection=modem_connection()};call.connection.ppp_flags=7|FN_PPP_COMPRESS;fixture.call=&call;call.ops=modem_ops(&fixture);
        assert(!pthread_mutex_init(&call.lock,NULL));dp_worker(&call);assert(fixture.ppp==1 && !call.error);pthread_mutex_destroy(&call.lock);modem_ppp_flags=7;
        assert(fn_connection_valid(&call.connection) && !fn_connection_valid(&(struct fn_connection){.name="Bad",.phone="5551234",.port=3,.baud=57600,.data=8,.stop=1,.outputs=11,.authentication=15,.ppp_flags=32}));   }
    /* Exercise the actual owned pthread wrapper and its destructor as well
     * as the deterministic worker state machine above. */
    struct modem_fixture background={.failure=2};struct dp_ops operations=modem_ops(&background);struct fn_connection connection=modem_connection();
    struct dp_call *running=dp_start(&connection,NULL,&operations);assert(running);
    for(unsigned i=0;i<5000 && !du_job_ready(&running->job);i++) { struct timespec pause={.tv_nsec=1000000};nanosleep(&pause,NULL); }
    assert(du_job_ready(&running->job));du_job_finish(&running->job);assert(running->error==-EACCES && background.opened==1 && background.closed==1);dp_free(running);
}

static void connection_tests(const char *frames,const char *directory)
{
    struct fn_connection c={.name="Office",.phone="+12345",.port=2,.baud=57600,.data=8,.stop=1,.outputs=3,.ansi=1},readback;
    assert(!fn_connection_change(directory,NULL,&c));assert(fn_connection_change(directory,NULL,&c)==-EEXIST);
    assert(!fn_connection_read(directory,c.name,&readback) && fn_connection_equal(&c,&readback));
    struct fn_connection changed=c;strcpy(changed.phone,"5551212");assert(!fn_connection_change(directory,&c,&changed));assert(fn_connection_change(directory,&c,NULL)==-EAGAIN);
    assert(!fn_connection_change(directory,&changed,NULL));assert(fn_connection_change(directory,&changed,NULL)==-EAGAIN);
    struct fn_connection maximum=modem_connection();memset(maximum.name,'N',64);maximum.name[64]=0;memset(maximum.phone,'1',32);maximum.phone[32]=0;memset(maximum.username,'U',63);maximum.username[63]=0;maximum.domain[0]=0;memset(maximum.password,'P',63);maximum.password[63]=0;maximum.remember=1;
    char maxtext[1024];int maximum_length=fn_connection_format(&maximum,maxtext,sizeof(maxtext));assert(maximum_length>0 && (size_t)maximum_length<sizeof(maxtext));assert(!fn_connection_change(directory,NULL,&maximum));assert(!fn_connection_read(directory,maximum.name,&readback) && fn_connection_equal(&maximum,&readback));assert(!fn_connection_change(directory,&maximum,NULL));
    struct fn_connection remembered=modem_connection();remembered.remember=1;
    assert(!fn_connection_change(directory,NULL,&remembered));assert(!fn_connection_read(directory,"Modem",&readback) && fn_connection_equal(&remembered,&readback));
    char stored[384],text[1024];assert(!fn_path(directory,"Modem",stored));struct stat st;assert(!stat(stored,&st) && !(st.st_mode&077));FILE *secret=fopen(stored,"r");assert(secret);size_t secret_bytes=fread(text,1,sizeof(text)-1,secret);text[secret_bytes]=0;assert(!fclose(secret) && !strstr(text,"secret") && strstr(text,"736563726574"));assert(!fn_connection_change(directory,&remembered,NULL));
    struct fn_connection legacy=modem_connection();legacy.legacy=1;assert(!fn_path_kind(directory,legacy.name,1,stored));secret=fopen(stored,"w");assert(secret);int length=fn_serial_format(&legacy,text,sizeof(text));assert(fwrite(text,1,(size_t)length,secret)==(size_t)length && !fclose(secret));
    assert(!fn_connection_read(directory,"Modem",&readback) && readback.legacy && readback.authentication==15 && !readback.username[0]);
    struct fn_connection migrated=readback;migrated.legacy=0;assert(!fn_connection_change(directory,&readback,&migrated));assert(access(stored,F_OK) && errno==ENOENT);assert(!fn_connection_change(directory,&migrated,NULL));
    assert(!fn_name_valid("../oops") && !fn_name_valid("NUL.") && !fn_phone_valid("555\rATH") && !fn_baud_valid(99999));
    memset(&app,0,sizeof(app));du_init(&ui,pixels,600,430);app.launch=launch;fn_attach(&app,&ui,1,directory);wait_job();assert(!app.count);
    click(FN_NEW);du_set_text(du_get(&ui,FN_NAME),"Modem");du_set_text(du_get(&ui,FN_PHONE),"5551234");du_set_text(du_get(&ui,FN_PORT),"3");frame(frames,"dialup-properties");click(FN_SAVE);wait_job();assert(app.count==1 && !app.editing && app.connections[0].ppp_flags==FN_PPP_DEFAULT);   /* software compression is on by default, as in Windows 98 */
    frame(frames,"dialup-folder");
    /* fx-bc-nw5: Connections > Dial-Up Server opens the server window. */
    click(FN_SERVER);assert(!strcmp(launched_program,"dcc") && !strcmp(launched_path,"--dial-up-server") && desk_files_network_launch(launched_program,launched_path));
    assert(!desk_files_network_launch("dcc","--other") && !desk_files_network_launch("dcc",""));
    click(FN_OPEN);assert(app.editing && app.config_page==1);
    du_set_text(du_get(&ui,FN_USER),"tester");du_set_text(du_get(&ui,FN_DOMAIN),"OFFICE");
    struct du_event key={.type=DU_EV_KEY,.id=FN_PASSWORD};for(const char *ch="secret";*ch;ch++) { key.ch=(unsigned char)*ch;fn_event(&ui,&key,&app); }
    assert(!strcmp(app.desired.password,"secret") && !du_get(&ui,FN_PASSWORD)->text[0]);frame(frames,"dialup-server-types");
    assert(du_get(&ui,FN_COMPRESS)->value);click(FN_COMPRESS);assert(!du_get(&ui,FN_COMPRESS)->value && fn_capture(&app) && !(app.desired.ppp_flags&FN_PPP_COMPRESS));
    app.config_page=1;fn_build(&app);click(FN_COMPRESS);assert(du_get(&ui,FN_COMPRESS)->value && fn_capture(&app) && (app.desired.ppp_flags&FN_PPP_COMPRESS));app.config_page=1;fn_build(&app);
    assert(fn_capture(&app));app.config_page=2;fn_build(&app);du_set_text(du_get(&ui,FN_IP),"172.16.1.2");assert(fn_capture(&app) && app.desired.address==htonl(0xac100102));frame(frames,"dialup-tcpip");
    app.config_page=1;fn_build(&app);click(FN_SAVE);wait_job();assert(!app.editing && app.count==1 && !app.connections[0].password[0]);
    struct dp_call live={.connection=modem_connection(),.job={.started=1},.status={.state=CIUKI_PPP_CONNECTED,.address=htonl(0xac100102)}};assert(!pthread_mutex_init(&live.lock,NULL));strcpy(live.progress,"Connected");app.call=&live;fn_build(&app);fn_idle(&app);assert(du_get(&ui,FN_OPEN)->disabled && !du_get(&ui,FN_DISCONNECT)->disabled);frame(frames,"dialup-connected");click(FN_DISCONNECT);assert(dp_stopping(&live));fn_idle(&app);live.job.started=0;live.stop=0;live.error=-EIO;strcpy(live.progress,"Connection failed: I/O error");fn_idle(&app);assert(strstr(app.status,"failed") && !strstr(app.status,"Connected:"));app.call=NULL;pthread_mutex_destroy(&live.lock);fn_build(&app);
    /* fx-areafix-life2: closing the window during a call asks first (Disconnect Now /
     * Stay Connected) instead of refusing silently; Disconnect Now ends the call and
     * the window closes when it has ended. Idle: closes at once. */
    {
        assert(fn_close_query(&app)==1 && !app.close_pending);
        struct dp_call call={.connection=modem_connection(),.job={.started=1},.status={.state=CIUKI_PPP_CONNECTED}};assert(!pthread_mutex_init(&call.lock,NULL));
        strcpy(call.progress,"Connected");app.call=&call;fn_build(&app);fn_idle(&app);
        assert(!strcmp(du_get(&ui,2197)->text,"The connection stays active while this window is open."));
        assert(fn_close_query(&app)==0 && ui.dialog.kind && ui.dialog.id==FN_CLOSE_CONFIRM && strstr(ui.dialog.text,call.connection.name) &&
               strstr(ui.dialog.text,"You are connected to") && !strcmp(ui.dialog.items[0].text,"&Disconnect Now") && !strcmp(ui.dialog.items[1].text,"&Stay Connected"));
        frame(frames,"dialup-close-question");
        du_dialog_close(&ui);fn_event(&ui,&(struct du_event){.type=DU_EV_DIALOG,.id=FN_CLOSE_CONFIRM,.index=1},&app);   /* Stay Connected */
        fn_idle(&app);assert(!dp_stopping(&call) && !app.close_pending && !app.close_ready);
        pthread_mutex_lock(&call.lock);call.status.state=CIUKI_PPP_CONNECTING;pthread_mutex_unlock(&call.lock);
        assert(fn_close_query(&app)==0 && strstr(ui.dialog.text,"is connecting to"));
        du_dialog_close(&ui);fn_event(&ui,&(struct du_event){.type=DU_EV_DIALOG,.id=FN_CLOSE_CONFIRM,.index=0},&app);   /* Disconnect Now */
        assert(dp_stopping(&call) && app.close_pending && !app.close_ready && strstr(app.status,"Disconnecting"));
        assert(fn_close_query(&app)==0 && !ui.dialog.kind);   /* already disconnecting: no second question */
        fn_idle(&app);assert(!app.close_ready);
        call.job.started=0;strcpy(call.progress,"Disconnected");fn_idle(&app);assert(app.close_ready);   /* the call ended: the window closes */
        app.call=NULL;app.close_pending=app.close_ready=0;pthread_mutex_destroy(&call.lock);fn_build(&app);
        puts("PASS fx-areafix-life2 Dial-Up Networking: closing during a call asks Disconnect Now / Stay Connected and closes when the call has ended");
    }
    click(FN_EDIT);du_set_text(du_get(&ui,FN_NAME),"Home Modem");click(FN_SAVE);wait_job();assert(app.count==1 && !strcmp(app.connections[0].name,"Home Modem"));
    /* Make New Connection on the Microsoft VPN Adapter: the device switch
     * keeps the typed name, relabels the number, disables the serial fields. */
    click(FN_NEW);du_set_text(du_get(&ui,FN_NAME),"Office VPN");click(FN_VPN);
    assert(app.desired.port==FN_VPN_PORT && !strcmp(du_get(&ui,FN_NAME)->text,"Office VPN") && du_get(&ui,FN_PORT)->disabled && du_get(&ui,FN_BAUD)->disabled && !strcmp(du_get(&ui,2192)->text,"&Host name or IP address:"));
    du_set_text(du_get(&ui,FN_PHONE),"vpn example");click(FN_SAVE);assert(app.editing && strstr(du_get(&ui,FN_STATUS)->text,"VPN server"));
    du_set_text(du_get(&ui,FN_PHONE),"vpn.example.test");frame(frames,"dialup-vpn");click(FN_SAVE);wait_job();
    assert(app.count==2 && !app.editing);unsigned vpn_at=strcmp(app.connections[0].name,"Office VPN") ? 1 : 0;
    assert(app.connections[vpn_at].port==FN_VPN_PORT && !strcmp(app.connections[vpn_at].phone,"vpn.example.test"));
    struct fn_connection stored_vpn;assert(!fn_connection_read(directory,"Office VPN",&stored_vpn) && stored_vpn.port==FN_VPN_PORT);
    assert(!fn_connection_change(directory,&app.connections[vpn_at],NULL));
    assert(fn_connection_read(directory,"Modem",&readback)==-ENOENT);assert(!fn_connection_change(directory,&app.connections[0],NULL));fn_destroy(&app);
}
int main(int argc,char **argv)
{
    assert(argc==3);snprintf(cache_path,sizeof(cache_path),"%s/browse.cache",argv[2]);snprintf(lmhosts_path,sizeof(lmhosts_path),"%s/LMHOSTS",argv[2]);packet_tests();cache_tests();lmhosts_tests();find_tests(argv[1]);transport_rejection_tests();modem_tests();tunnel_tests();connection_tests(argv[1],argv[2]);
    puts("PASS Files network objects: NBNS discovery, cache, UNC open, modem and Microsoft VPN Adapter connection CRUD, masked credentials, async modem/PPP relay, tunnel worker and real controls");return 0;
}
