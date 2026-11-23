/* SPDX-License-Identifier: MIT
 * Private Files objects: Find Computer and the Dial-Up connection folder.
 * All filesystem/network operations run on one owned completion worker.
 * NetBIOS: RFC 1002 sections 4.2.12/4.2.13. Wildcard searches read the
 * netshare daemon's published browse view (apps/netshare/browse_view.h):
 * the same location and record layout as its writer, never a public ABI.
 */
#include "../libdeskui/job.h"
#include "../libdeskui/internal.h"
#include "../desktop/network_launch.h"
#include "../../sdk/libciuki/name_wire.h"
#include "../netshare/browse_view.h"
#include "../../sdk/private/machine_folders.h" /* fx-folderids */
#include "l10n.h"   /* self-contained: network_objects_test includes this file directly */
#define FN_LIMIT 64
#define FN_CONNECTION_DATA "CiukiOS/Dial-Up Networking"  /* l10n-ignore */
#ifndef FN_LMHOSTS_PATH
#define FN_LMHOSTS_PATH "/system/settings/LMHOSTS"
#endif
#define FN_INTERFACES 8
struct fn_interface { uint32_t address,mask; };
enum { FN_QUERY=2100,FN_SEARCH,FN_STOP,FN_LIST,FN_OPEN,FN_NEW,FN_EDIT,FN_DELETE,
       FN_NAME,FN_PHONE,FN_PORT,FN_BAUD,FN_SAVE,FN_BACK,FN_STATUS,FN_CONFIRM,
       FN_CONFIG_TABS,FN_USER,FN_DOMAIN,FN_PASSWORD,FN_REMEMBER,FN_AUTH,FN_FLOW,FN_IP,FN_DNS1,FN_DNS2,FN_PEER_DNS,FN_GATEWAY,FN_VJ,FN_DISCONNECT,FN_CONNECT_SAVE,
       /* fx-net-scope: Microsoft VPN Adapter device and data encryption. */
       FN_VPN,FN_ENCRYPT,
       /* fx-gap61 NW-11: Server Types > Enable software compression (MPPC). */
       FN_COMPRESS,
       /* fx-bc-nw5: Connections > Dial-Up Server. */
       FN_SERVER,
       /* fx-areafix-life2: the question asked when the window closes during a call. */
       FN_CLOSE_CONFIRM };
/* COM port 0 selects the Microsoft VPN Adapter (PPTP, the kernel tunnel
 * slot): the telephone number is the server's host name or IP address. */
#define FN_VPN_PORT 0u
#define FN_PPP_ENCRYPT 8u   /* private: Require data encryption (MPPE) */
#define FN_PPP_COMPRESS 16u /* private: Enable software compression (MPPC, RFC 2118); on by default, as in Windows 98 */
#define FN_PPP_DEFAULT 23u  /* IP header compression, server DNS, default gateway + software compression */
enum { FN_LOAD, FN_FIND, FN_STORE, FN_REMOVE };
struct fn_peer { char name[16],comment[43],address[16]; };
struct fn_connection {
    char name[65],phone[33];
    unsigned port,baud,data,parity,stop,outputs,echo,send_lf,receive_lf,ansi;
    char username[64],domain[64],password[64];
    unsigned authentication,ppp_flags,address,dns[2],remember,legacy;
};
struct dp_call;
struct dp_ops;
struct fn_objects {
    struct du_ui *ui;
    struct du_job job;
    struct fn_objects *work;
    int *stop;
    int dialup,operation,error,editing,selected,ignored;
    unsigned count;
    int cancelled,config_page,connect_after_save;
    /* fx-areafix-life2: Disconnect Now from the close question (close_pending);
     * the call has ended and the window may close (close_ready). */
    int close_pending,close_ready;
    struct dp_call *call;
    const struct dp_ops *dial_ops;
    struct du_item config_tabs[3],auth_items[5];
    char directory[256],query[64],status[160];
    struct fn_peer peers[FN_LIMIT];
    struct fn_connection connections[FN_LIMIT],original,desired;
    struct du_item items[FN_LIMIT];
    int (*launch)(void *,const char *,const char *);
    int (*interface)(unsigned,struct fn_interface *,unsigned *);
    void *host;
};
static int fn_cancelled(const struct fn_objects *a)
{ return __atomic_load_n(a->stop?a->stop:&a->cancelled,__ATOMIC_ACQUIRE); }
static unsigned fn_fold(unsigned ch) { return ch>='a' && ch<='z' ? ch-'a'+'A' : ch; }
static int fn_equal(const char *a,const char *b)
{ while (*a && fn_fold((unsigned char)*a)==fn_fold((unsigned char)*b)) { a++;b++; }return !*a && !*b; }
static int fn_match(const char *pattern,const char *s)
{
    const char *star=NULL,*retry=NULL;
    while (*s) {
        if (*pattern=='*') { star=pattern++;retry=s; }
        else if (*pattern=='?' || fn_fold((unsigned char)*pattern)==fn_fold((unsigned char)*s)) { pattern++;s++; }
        else if (star) { pattern=star+1;s=++retry; }
        else return 0;
    }
    while (*pattern=='*') pattern++;
    return !*pattern;
}
static int fn_computer_valid(const char *s)
{
    size_t n=strlen(s);if (!n || n>15) return 0;
    for (const unsigned char *p=(const void *)s;*p;p++)
        if (!((*p>='A' && *p<='Z') || (*p>='a' && *p<='z') || (*p>='0' && *p<='9') || *p=='-' || *p=='_')) return 0;
    return 1;
}
static uint64_t fn_now(void)
{ struct timespec t={0};if (clock_gettime(CLOCK_MONOTONIC,&t)) return UINT64_MAX;return (uint64_t)t.tv_sec*1000+(unsigned long)t.tv_nsec/1000000; }
static unsigned fn_be16(const unsigned char *p) { return (unsigned)p[0]*256+p[1]; }
static void fn_put16(unsigned char *p,unsigned v) { p[0]=(unsigned char)(v>>8);p[1]=(unsigned char)v; }
static void fn_nb_query(const char *name,unsigned id,unsigned char out[50])
{
    memset(out,0,50);fn_put16(out,id);fn_put16(out+2,0x0110);fn_put16(out+4,1);out[12]=32;
    for (unsigned i=0;i<16;i++) {
        unsigned ch=i==15 ? 0x20 : i<strlen(name) ? fn_fold((unsigned char)name[i]) : ' ';
        out[13+i*2]=(unsigned char)('A'+(ch>>4));out[14+i*2]=(unsigned char)('A'+(ch&15));
    }
    fn_put16(out+46,0x20);fn_put16(out+48,1);
}
/* Match the whole 16-byte queried name, including padding and suffix. The
 * query has no scope. Compression may refer only to an earlier full name. */
static int fn_nb_name(const unsigned char *data,size_t n,size_t *position,const char *expected)
{
    size_t at=*position,end=0,wanted=strlen(expected);unsigned hops=0;int first=1;
    for (;;) {
        if (at>=n || ++hops>32) return -1;
        unsigned length=data[at++];
        if ((length&0xc0)==0xc0) {
            if (at>=n) return -1;
            size_t target=((length&63u)<<8)|data[at++];if (target>=at-2) return -1;
            if (!end) end=at;at=target;continue;
        }
        if (length&0xc0 || length>n-at) return -1;
        if (!length) { if (!end) end=at;break; }
        if (!first || length!=32 || wanted>15) return -1;
        for (unsigned i=0;i<16;i++) {
            unsigned hi=data[at+i*2],lo=data[at+i*2+1];if (hi<'A' || hi>'P' || lo<'A' || lo>'P') return -1;
            unsigned ch=((hi-'A')<<4)|(lo-'A');
            unsigned match=i==15?0x20:i<wanted?fn_fold((unsigned char)expected[i]):' ';
            if (ch!=match) return -1;
        }
        first=0;at+=length;
    }
    if (first) return -1;*position=end;return 0;
}
static int fn_nb_answer(const unsigned char *data,size_t n,unsigned id,const char *name,char address[16])
{
    if (n<12 || fn_be16(data)!=id || (fn_be16(data+2)&0xfe0f)!=0x8400) return 0;
    unsigned questions=fn_be16(data+4),answers=fn_be16(data+6);
    /* RFC 1002 positive responses contain one NB RR with all addresses. */
    if (questions>1 || answers!=1 || fn_be16(data+8) || fn_be16(data+10)) return 0;
    size_t at=12;
    if (questions) { if (fn_nb_name(data,n,&at,name) || n-at<4 || fn_be16(data+at)!=0x20 || fn_be16(data+at+2)!=1) return 0;at+=4; }
    for (unsigned i=0;i<answers;i++) {
        if (fn_nb_name(data,n,&at,name) || n-at<10) return 0;
        unsigned type=fn_be16(data+at),klass=fn_be16(data+at+2),bytes=fn_be16(data+at+8);at+=10;
        if (bytes!=n-at) return 0;
        if (type==0x20 && klass==1 && bytes>=6 && !(bytes%6)) {
            for (unsigned p=0;p<bytes;p+=6) if (!(fn_be16(data+at+p)&0x9fff) && data[at+p+2] && data[at+p+2]!=127 && data[at+p+2]<224) {
                snprintf(address,16,"%u.%u.%u.%u",data[at+p+2],data[at+p+3],data[at+p+4],data[at+p+5]);return 1;
            }
        }
        at+=bytes;
    }
    return 0;
}
static void fn_add_peer(struct fn_objects *a,const char *name,const char *comment,const unsigned char *ip)
{
    if (!fn_computer_valid(name) || !fn_match(a->query,name)) return;
    unsigned at=0;while (at<a->count && !fn_equal(a->peers[at].name,name)) at++;
    if (at==FN_LIMIT) return;
    if (at==a->count) a->count++;
    snprintf(a->peers[at].name,sizeof(a->peers[at].name),"%s",name);
    snprintf(a->peers[at].comment,sizeof(a->peers[at].comment),"%s",comment);
    if (ip) snprintf(a->peers[at].address,16,"%u.%u.%u.%u",ip[0],ip[1],ip[2],ip[3]);
}
/* fx-netnbhd: the computers of the browse list the netshare daemon keeps in
 * memory and publishes for the session (<USERPROFILE>/Settings/browse.cache
 * or the machine file), as Windows 98 lists the browse server's servers.
 * Held entries stay until the daemon republishes without them. */
static const char *fn_view_path(char path[NS_PATH])
{
#ifdef FN_CACHE_PATH
    snprintf(path,NS_PATH,"%s",FN_CACHE_PATH);return path;
#else
    return ns_view_path(getenv("USERPROFILE"),path);
#endif
}
static void fn_cache(struct fn_objects *a)
{
    char path[NS_PATH];fn_view_path(path);
    struct ns_browser *view=malloc(sizeof(*view));if (!view) { a->error=ENOMEM;return; }
    if (!ns_view_load(path,view,fn_now()))
        for (unsigned i=0;i<NS_PEERS;i++) {
            const struct ns_peer *p=&view->peers[i];
            if (p->name[0]) fn_add_peer(a,p->name,p->comment,p->address ? (const unsigned char *)&p->address : NULL);
        }
    free(view);
}
static int fn_unicast(uint32_t address)
{
    unsigned first=ntohl(address)>>24;
    return first && first!=127 && first<224 && address!=INADDR_BROADCAST;
}
static int fn_lmhosts_byte(void *file) { return fgetc(file); }
static int fn_lmhosts(struct fn_objects *a)
{
    char spelled[96]; /* fx-folderids: the machine LMHOSTS in this session's SETTINGS folder */
    FILE *file=fopen(ciuki_settings_path(FN_LMHOSTS_PATH,spelled,sizeof(spelled)),"r");if (!file) return 0;
    uint32_t address=0;int found=cu_lmhosts_lookup(fn_lmhosts_byte,file,a->query,0x20,&address);fclose(file);
    if (!found || !fn_unicast(address)) return 0;
    fn_add_peer(a,a->query,"LMHOSTS",(const unsigned char *)&address);return 1;
}
static int fn_source_allowed(const struct fn_interface *net,unsigned count,uint32_t source)
{
    if (!fn_unicast(source)) return 0;
    if (!count) return 1; /* private host seam without native interface enumeration */
    for (unsigned i=0;i<count;i++) if ((source&net[i].mask)==(net[i].address&net[i].mask)) return 1;
    return 0;
}
static __attribute__((noinline)) void fn_lookup(struct fn_objects *a)
{
    a->count=0;fn_cache(a);
    if (!fn_computer_valid(a->query)) return; /* wildcard lookup uses the browser provider */
    if (fn_lmhosts(a)) return;
    struct fn_interface networks[FN_INTERFACES];unsigned count=0;
    if (a->interface) {
        unsigned total=1;
        for (unsigned i=0;i<total && i<FN_INTERFACES;i++) {
            struct fn_interface net={0};int r=a->interface(i,&net,&total);
            if (r) { a->error=-r;return; }
            if (net.address && net.mask) networks[count++]=net;
        }
        if (total>FN_INTERFACES) { a->error=EOVERFLOW;return; }
        if (!count) { a->error=ENETDOWN;return; }
    }
    int fd=socket(AF_INET,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    if (fd<0) { a->error=errno;return; }
    int one=1;
    if (setsockopt(fd,SOL_SOCKET,SO_BROADCAST,&one,sizeof(one))) { a->error=errno;close(fd);return; }
    unsigned id=((unsigned)getpid()^(unsigned)fn_now())&65535u;unsigned char query[50];fn_nb_query(a->query,id,query);
    struct sockaddr_in target;memset(&target,0,sizeof(target));target.sin_family=AF_INET;target.sin_port=htons(137);target.sin_addr.s_addr=INADDR_BROADCAST;
    uint64_t start=fn_now();
    if (start==UINT64_MAX) { a->error=EIO;close(fd);return; }
    unsigned char *reply=malloc(1500);
    if (!reply) { a->error=ENOMEM;close(fd);return; }
    for (unsigned attempt=0;attempt<2 && !fn_cancelled(a);attempt++) {
        for (unsigned i=0;i<(count?count:1);i++) {
            target.sin_addr.s_addr=count?networks[i].address|~networks[i].mask:INADDR_BROADCAST;
            if (sendto(fd,query,sizeof(query),0,(struct sockaddr *)&target,sizeof(target))!=(ssize_t)sizeof(query)) { a->error=errno?errno:EIO;break; }
        }
        if (a->error) break;
        uint64_t until=start+600*(attempt+1);
        while (!fn_cancelled(a)) {
            uint64_t now=fn_now();if (now==UINT64_MAX) { a->error=EIO;break; }
            if (now>=until) break;
            int timeout=until-now<50?(int)(until-now):50;
            struct pollfd wait={.fd=fd,.events=POLLIN};int ready=poll(&wait,1,timeout);
            if (ready<0) { if (errno==EINTR) continue;a->error=errno;break; }
            if (!ready) continue;
            if (wait.revents&(POLLERR|POLLHUP|POLLNVAL)) { a->error=EIO;break; }
            if (!(wait.revents&POLLIN)) continue;
            struct sockaddr_in from;memset(&from,0,sizeof(from));socklen_t bytes=sizeof(from);
            ssize_t n=recvfrom(fd,reply,1500,0,(struct sockaddr *)&from,&bytes);char address[16];
            if (n<0) { if (errno==EAGAIN || errno==EINTR) continue;a->error=errno;break; }
            /* CiukiOS recvfrom v1 returns the copied length. A full buffer
             * may have discarded a datagram tail; reject that boundary too. */
            if (n>=1500 || bytes!=sizeof(from) || from.sin_family!=AF_INET ||
                from.sin_port!=htons(137) || !fn_source_allowed(networks,count,from.sin_addr.s_addr) ||
                !fn_nb_answer(reply,(size_t)n,id,a->query,address)) continue;
            fn_add_peer(a,a->query,_("NetBIOS name service"),NULL);
            for (unsigned i=0;i<a->count;i++) if (fn_equal(a->peers[i].name,a->query)) snprintf(a->peers[i].address,16,"%s",address);
            free(reply);close(fd);return;
        }
        if (a->error) break;
    }
    free(reply);close(fd);
}
static int fn_name_valid(const char *s)
{
    size_t n=strlen(s);if (!n || n>64 || s[0]=='.' || s[n-1]=='.' || s[n-1]==' ') return 0;
    for (const unsigned char *p=(const void *)s;*p;p++) if (*p<32 || *p==127 || strchr("/\\:*?\"<>|",*p)) return 0;
    return 1;
}
static int fn_phone_valid(const char *s)
{
    size_t n=strlen(s);if (!n || n>32) return 0;
    for (const char *p=s;*p;p++) if (!strchr("0123456789+*#,Ww",*p)) return 0;
    return 1;
}
static int fn_host_valid(const char *s)
{
    size_t n=strlen(s);if (!n || n>32 || *s=='.' || *s=='-') return 0;
    for (const char *p=s;*p;p++) if (!strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-",*p)) return 0;
    return 1;
}
static int fn_baud_valid(unsigned value)
{
    static const unsigned speeds[]={110,300,600,1200,2400,4800,9600,19200,38400,57600,115200};
    for (unsigned i=0;i<sizeof(speeds)/sizeof(*speeds);i++) if (value==speeds[i]) return 1;
    return 0;
}
static int fn_number(const char *,unsigned *);
static int fn_credential_valid(const char *s,size_t limit)
{
    if (!memchr(s,0,limit)) return 0;
    for (const unsigned char *p=(const void *)s;*p;p++) if (*p<32 || *p==127) return 0;
    return 1;
}
static int fn_connection_valid(const struct fn_connection *c)
{
    int tunnel=c->port==FN_VPN_PORT && !c->legacy;
    return fn_name_valid(c->name) && (tunnel ? fn_host_valid(c->phone) : fn_phone_valid(c->phone) && c->port>=1 && c->port<=8) && fn_baud_valid(c->baud) &&
        c->data>=5 && c->data<=8 && c->parity<=4 && c->stop>=1 && c->stop<=2 && !(c->outputs&~11u) &&
        c->echo<=1 && c->send_lf<=1 && c->receive_lf<=1 && c->ansi<=1 &&
        fn_credential_valid(c->username,sizeof(c->username)) && fn_credential_valid(c->domain,sizeof(c->domain)) &&
        fn_credential_valid(c->password,sizeof(c->password)) &&
        (!c->domain[0] || strlen(c->domain)+strlen(c->username)+1<64) &&
        !(c->authentication&~15u) && !(c->ppp_flags&~31u) && c->remember<=1 && c->legacy<=1;
}
static int fn_serial_format(const struct fn_connection *c,char *out,size_t cap)
{
    return snprintf(out,cap,"CiukiOS Serial 2\nport=%u\nbaud=%u\ndata=%u\nparity=%u\nstop=%u\noutputs=%u\necho=%u\nsend_lf=%u\nreceive_lf=%u\nansi=%u\nphone=%s\n",  /* l10n-ignore */
        c->port,c->baud,c->data,c->parity,c->stop,c->outputs,c->echo,c->send_lf,c->receive_lf,c->ansi,c->phone);
}
static int fn_connection_format(const struct fn_connection *c,char *out,size_t cap)
{
    if (c->legacy) return fn_serial_format(c,out,cap);
    char password[127];size_t length=c->remember?strlen(c->password):0;
    static const char hex[]="0123456789ABCDEF";
    for (size_t i=0;i<length;i++) { password[i*2]=hex[(unsigned char)c->password[i]>>4];password[i*2+1]=hex[(unsigned char)c->password[i]&15]; }password[length*2]=0;
    return snprintf(out,cap,"CiukiOS Dial-Up 1\nport=%u\nbaud=%u\ndata=%u\nparity=%u\nstop=%u\noutputs=%u\necho=%u\nsend_lf=%u\nreceive_lf=%u\nansi=%u\nphone=%s\nusername=%s\ndomain=%s\npassword=%s\nauth=%u\nflags=%u\naddress=%u\ndns1=%u\ndns2=%u\nremember=%u\n",  /* l10n-ignore */
        c->port,c->baud,c->data,c->parity,c->stop,c->outputs,c->echo,c->send_lf,c->receive_lf,c->ansi,c->phone,
        c->username,c->domain,password,c->authentication,c->ppp_flags,c->address,c->dns[0],c->dns[1],c->remember);
}
static int fn_path_kind(const char *directory,const char *name,int legacy,char out[384])
{ int n=snprintf(out,384,"%s/%s.%s",directory,name,legacy?"cserial":"cdial");return n<0 || n>=384 ? -ENAMETOOLONG : 0; }
static int fn_path(const char *directory,const char *name,char out[384])
{ return fn_path_kind(directory,name,0,out); }
static int fn_line(char **cursor,const char *key,char *out,size_t capacity)
{
    char *p=*cursor;size_t prefix=strlen(key);if (strncmp(p,key,prefix)) return 0;p+=prefix;
    char *end=strchr(p,'\n');if (!end || (size_t)(end-p)>=capacity) return 0;
    memcpy(out,p,(size_t)(end-p));out[end-p]=0;*cursor=end+1;return 1;
}
/* Keep bounded read/parse buffers out of the caller's worker frame. */
static __attribute__((noinline)) int fn_connection_read(const char *directory,const char *name,struct fn_connection *c)
{
    char path[384],data[1024],canonical[1024];if (!fn_name_valid(name)) return -EINVAL;
    if (fn_path(directory,name,path)) return -ENAMETOOLONG;
    FILE *f=fopen(path,"rb");int legacy=0;
    if (!f && errno==ENOENT) { if (fn_path_kind(directory,name,1,path)) return -ENAMETOOLONG;f=fopen(path,"rb");legacy=1; }
    if (!f) return -errno;
    size_t n=fread(data,1,sizeof(data),f);int error=ferror(f)?EIO:0;if (fclose(f) && !error) error=errno;
    if (error) return -error;if (n>=sizeof(data) || memchr(data,0,n)) return -EINVAL;
    data[n]=0;memset(c,0,sizeof(*c));snprintf(c->name,sizeof(c->name),"%s",name);c->legacy=(unsigned)legacy;
    const char *header=legacy?"CiukiOS Serial 2\n":"CiukiOS Dial-Up 1\n";size_t h=strlen(header);if (strncmp(data,header,h)) return -EINVAL;  /* l10n-ignore */
    int used=0;
    int fields=sscanf(data+h,"port=%3u\nbaud=%6u\ndata=%2u\nparity=%2u\nstop=%2u\noutputs=%3u\necho=%2u\nsend_lf=%2u\nreceive_lf=%2u\nansi=%2u\nphone=%32[0-9+*#,WwA-Za-z.-]\n%n",
        &c->port,&c->baud,&c->data,&c->parity,&c->stop,&c->outputs,&c->echo,&c->send_lf,&c->receive_lf,&c->ansi,c->phone,&used);
    if (fields!=11 || used<=0) return -EINVAL;
    char *tail=data+h+used;
    if (!legacy) {
        char secret[127],number[32];
        if (!fn_line(&tail,"username=",c->username,sizeof(c->username)) || !fn_line(&tail,"domain=",c->domain,sizeof(c->domain)) || !fn_line(&tail,"password=",secret,sizeof(secret))) return -EINVAL;
        size_t bytes=strlen(secret);if (bytes%2) return -EINVAL;
        for (size_t i=0;i<bytes/2;i++) { int a=cu_name_hex((unsigned char)secret[i*2]),b=cu_name_hex((unsigned char)secret[i*2+1]);if (a<0 || b<0 || !(a*16+b)) return -EINVAL;c->password[i]=(char)(a*16+b); }
        static const char *const names[]={"auth=","flags=","address=","dns1=","dns2=","remember="};unsigned *values[]={&c->authentication,&c->ppp_flags,&c->address,&c->dns[0],&c->dns[1],&c->remember};
        for (unsigned i=0;i<6;i++) if (!fn_line(&tail,names[i],number,sizeof(number)) || !fn_number(number,values[i])) return -EINVAL;
    }
    if (*tail || !fn_connection_valid(c) || fn_connection_format(c,canonical,sizeof(canonical))!=(int)n || memcmp(data,canonical,n)) return -EINVAL;
    if (legacy) { c->authentication=15;c->ppp_flags=FN_PPP_DEFAULT; }
    return 0;
}
static int fn_connection_equal(const struct fn_connection *a,const struct fn_connection *b)
{
    return !strcmp(a->name,b->name) && !strcmp(a->phone,b->phone) && a->port==b->port && a->baud==b->baud &&
        a->data==b->data && a->parity==b->parity && a->stop==b->stop && a->outputs==b->outputs &&
        a->echo==b->echo && a->send_lf==b->send_lf && a->receive_lf==b->receive_lf && a->ansi==b->ansi &&
        !strcmp(a->username,b->username) && !strcmp(a->domain,b->domain) && !strcmp(a->password,b->password) &&
        a->authentication==b->authentication && a->ppp_flags==b->ppp_flags && a->address==b->address &&
        a->dns[0]==b->dns[0] && a->dns[1]==b->dns[1] && a->remember==b->remember && a->legacy==b->legacy;
}
static __attribute__((noinline)) int fn_connection_change(const char *directory,const struct fn_connection *before,const struct fn_connection *after)
{
    if (!directory || !*directory || (!before && !after) || (before && !fn_connection_valid(before)) || (after && (!fn_connection_valid(after) || after->legacy))) return -EINVAL;
    struct internet_profile_lock lock;if (internet_profile_lock(directory,&lock)) return -errno;
    char source[384]={0},target[384]={0},temporary[384]={0};int error=0;
    if (before) {
        struct fn_connection current;
        int r=fn_connection_read(directory,before->name,&current);
        if (r || !fn_connection_equal(before,&current)) error=r==-ENOENT?EAGAIN:r<0?-r:EAGAIN;
        if (!error) error=-fn_path_kind(directory,before->name,before->legacy,source);
    }
    if (!error && after) {
        error=-fn_path(directory,after->name,target);
        if (!error && (!before || !fn_equal(before->name,after->name))) {
            DIR *d=opendir(directory);if (!d) error=errno;
            else { struct dirent *e;char leaf[80],oldleaf[80];snprintf(leaf,sizeof(leaf),"%s.cdial",after->name);snprintf(oldleaf,sizeof(oldleaf),"%s.cserial",after->name);while ((e=readdir(d))) if (fn_equal(e->d_name,leaf) || fn_equal(e->d_name,oldleaf)) { error=EEXIST;break; }closedir(d); }
        }
        if (!error) {
            int n=snprintf(temporary,sizeof(temporary),"%s/.connection-XXXXXX",directory);
            if (n<0 || (size_t)n>=sizeof(temporary)) error=ENAMETOOLONG;
            else {
                int fd=mkstemp(temporary);if (fd<0) error=errno;
                else {
                    /* The profile lock/path buffers already occupy this
                     * bounded worker frame; keep serialization on the heap. */
                    char *text=malloc(1024);int length=text?fn_connection_format(after,text,1024):0;size_t done=0;
                    if(!text)error=ENOMEM;
                    else if(length<0 || length>=1024)error=EOVERFLOW;
                    while (!error && done<(size_t)length) { ssize_t wrote=write(fd,text+done,(size_t)length-done);if (wrote<0 && errno==EINTR) continue;if (wrote<=0) error=errno?errno:EIO;else done+=(size_t)wrote; }
                    if(text) { volatile char *secret=text;for(unsigned i=0;i<1024;i++)secret[i]=0;free(text); }
                    if (!error && fsync(fd)) error=errno;if (close(fd) && !error) error=errno;
                    if (!error && rename(temporary,target)) error=errno;
                    if (error) unlink(temporary);
                }
            }
        }
    }
    if (!error && before && (!after || before->legacy || strcmp(before->name,after->name))) {
        int same=0;
        if (after) { struct stat old_file,new_file;if (!stat(source,&old_file) && !stat(target,&new_file)) same=old_file.st_dev==new_file.st_dev && old_file.st_ino==new_file.st_ino; }
        if (!same && unlink(source)) error=errno;
    }
    internet_profile_unlock(&lock);return -error;
}
static void fn_connection_list(struct fn_objects *a)
{
    a->count=0;a->ignored=0;DIR *d=opendir(a->directory);if (!d) { a->error=errno;return; }
    struct dirent *e;
    while ((e=readdir(d))) {
        size_t n=strlen(e->d_name),suffix=n>8 && !strcmp(e->d_name+n-8,".cserial")?8:n>6 && !strcmp(e->d_name+n-6,".cdial")?6:0;
        if (!suffix || n<=suffix || n-suffix>64) continue;
        char name[65];memcpy(name,e->d_name,n-suffix);name[n-suffix]=0;
        int duplicate=0;for (unsigned i=0;i<a->count;i++) if (fn_equal(a->connections[i].name,name)) duplicate=1;
        if (duplicate) continue;
        if (a->count==FN_LIMIT) { a->error=EOVERFLOW;break; }
        struct fn_connection c;int r=fn_connection_read(a->directory,name,&c);
        if (r) a->ignored++;else a->connections[a->count++]=c;
    }
    closedir(d);
    for (unsigned i=1;i<a->count;i++) { struct fn_connection c=a->connections[i];unsigned j=i;while (j && strcmp(c.name,a->connections[j-1].name)<0) { a->connections[j]=a->connections[j-1];j--; }a->connections[j]=c; }
}
static void fn_background(void *v)
{
    struct fn_objects *a=v;a->error=0;
    if (a->operation==FN_FIND) fn_lookup(a);
    else {
        if (a->operation==FN_STORE || a->operation==FN_REMOVE) {
            int r=fn_connection_change(a->directory,a->original.name[0]?&a->original:NULL,a->operation==FN_STORE?&a->desired:NULL);
            if (r) a->error=-r;
        }
        if (!a->error) fn_connection_list(a);
    }
}
#include "dialup_ppp.inc"
static struct du_widget *fn_add(struct fn_objects *a,enum du_kind kind,int id,int x,int y,int w,int h,const char *s)
{ return du_add(a->ui,kind,id,(struct du_rect){x,y,w,h},s); }
static void fn_build(struct fn_objects *a)
{
    struct du_ui *u=a->ui;u->count=0;u->focus=-1;
    if (!a->dialup) {
        fn_add(a,DU_LABEL,2190,16,16,130,20,_("&Named:"));fn_add(a,DU_EDIT,FN_QUERY,144,12,300,25,a->query);
        fn_add(a,DU_BUTTON,FN_SEARCH,456,12,128,26,_("Find &Now"));fn_add(a,DU_BUTTON,FN_STOP,456,46,128,26,_("&Stop"))->disabled=!a->job.started;
        fn_add(a,DU_LABEL,2191,16,56,420,32,_("Use a computer name, or * and ? for the workgroup browse list."));
        struct du_widget *w=fn_add(a,DU_LISTVIEW,FN_LIST,16,96,568,230,"");w->items=a->items;w->count=a->count;w->view=DU_DETAILS;w->column_count=3;
        w->columns[0]=(struct du_column){_("Computer"),160,0};w->columns[1]=(struct du_column){_("Description"),245,0};w->columns[2]=(struct du_column){_("Address"),135,0};
        for (unsigned i=0;i<a->count;i++) a->items[i]=(struct du_item){.text={a->peers[i].name,a->peers[i].comment,a->peers[i].address}};
        fn_add(a,DU_BUTTON,FN_OPEN,16,340,170,26,_("&Open Computer"))->disabled=!a->count || a->job.started;
    } else if (a->editing) {
        static const char *const tabs[]={N_("General"),N_("Server Types"),"TCP/IP"};for(unsigned i=0;i<3;i++)a->config_tabs[i]=(struct du_item){.text={_(tabs[i])}};
        struct du_widget *t=fn_add(a,DU_TABS,FN_CONFIG_TABS,16,12,568,310,"");t->items=a->config_tabs;t->count=3;t->active=(unsigned)a->config_page;
        char port[16],baud[16];snprintf(port,sizeof(port),"%u",a->desired.port);snprintf(baud,sizeof(baud),"%u",a->desired.baud);
        if(!a->config_page) {
            int tunnel=a->desired.port==FN_VPN_PORT;
            static const char *const labels[]={N_("&Name:"),N_("&Telephone number:"),N_("&COM port (1-8):"),N_("&Speed (bits per second):")};
            const char *values[]={a->desired.name,a->desired.phone,tunnel?"":port,tunnel?"":baud};
            for(unsigned i=0;i<4;i++) {
                fn_add(a,DU_LABEL,2191+(int)i,30,58+(int)i*46,220,20,i==1 && tunnel?_("&Host name or IP address:"):_(labels[i]));
                fn_add(a,DU_EDIT,FN_NAME+(int)i,260,54+(int)i*46,300,25,values[i])->disabled=(uint8_t)(i>=2 && tunnel);
            }
            fn_add(a,DU_CHECKBOX,FN_FLOW,30,251,520,24,_("&Hardware flow control (RTS/CTS)"))->value=!tunnel && (a->desired.outputs&CIUKI_COM_RTS_CTS);
            du_get(a->ui,FN_FLOW)->disabled=(uint8_t)tunnel;
            fn_add(a,DU_CHECKBOX,FN_VPN,30,281,520,24,_("Connect through the Microsoft &VPN Adapter"))->value=tunnel;
        } else if(a->config_page==1) {
            fn_add(a,DU_LABEL,2191,30,56,150,20,_("&User name:"));fn_add(a,DU_EDIT,FN_USER,190,52,370,25,a->desired.username);
            fn_add(a,DU_LABEL,2192,30,94,150,20,_("&Domain:"));fn_add(a,DU_EDIT,FN_DOMAIN,190,90,370,25,a->desired.domain);
            fn_add(a,DU_LABEL,2193,30,132,150,20,_("&Password:"));fn_add(a,DU_CANVAS,FN_PASSWORD,190,128,370,25,"");
            fn_add(a,DU_CHECKBOX,FN_REMEMBER,190,162,370,24,_("&Save password"))->value=a->desired.remember;
            fn_add(a,DU_LABEL,2194,30,201,150,20,_("&Authentication:"));
            static const char *const names[]={N_("Any supported"),"PAP","CHAP-MD5","MS-CHAP",N_("MS-CHAP v2")};static const unsigned auth[]={15,1,2,4,8};
            for(unsigned i=0;i<5;i++)a->auth_items[i]=(struct du_item){.text={_(names[i])}};
            struct du_widget *authbox=fn_add(a,DU_COMBO,FN_AUTH,190,197,370,25,"");authbox->items=a->auth_items;authbox->count=5;for(unsigned i=0;i<5;i++)if(a->desired.authentication==auth[i])authbox->active=i;
            fn_add(a,DU_CHECKBOX,FN_VJ,30,244,530,24,_("&Use IP header compression"))->value=!!(a->desired.ppp_flags&CIUKI_PPP_VJ);
            /* Windows 98 Server Types > Advanced options: Enable software compression (MPPC), on by default. */
            fn_add(a,DU_CHECKBOX,FN_COMPRESS,30,272,530,24,_("Enable software &compression"))->value=!!(a->desired.ppp_flags&FN_PPP_COMPRESS);
            /* MPPE is negotiated by the tunnel; the modem relay does not offer it. */
            struct du_widget *encrypt=fn_add(a,DU_CHECKBOX,FN_ENCRYPT,30,300,530,24,_("Require data &encryption (VPN)"));
            encrypt->value=a->desired.port==FN_VPN_PORT && (a->desired.ppp_flags&FN_PPP_ENCRYPT);encrypt->disabled=a->desired.port!=FN_VPN_PORT;
        } else {
            unsigned addresses[]={a->desired.address,a->desired.dns[0],a->desired.dns[1]};static const char *const labels[]={N_("IP address (blank: server):"),N_("Primary DNS:"),N_("Secondary DNS:")};static const int ids[]={FN_IP,FN_DNS1,FN_DNS2};
            for(unsigned i=0;i<3;i++) { char ip[16]="";if(addresses[i]) { const unsigned char *b=(const void *)&addresses[i];snprintf(ip,sizeof(ip),"%u.%u.%u.%u",b[0],b[1],b[2],b[3]); }fn_add(a,DU_LABEL,2191+(int)i,30,58+(int)i*44,260,20,_(labels[i]));fn_add(a,DU_EDIT,ids[i],310,54+(int)i*44,250,25,ip); }
            fn_add(a,DU_CHECKBOX,FN_PEER_DNS,30,198,530,24,_("&Server assigned name server addresses"))->value=!!(a->desired.ppp_flags&CIUKI_PPP_PEER_DNS);
            fn_add(a,DU_CHECKBOX,FN_GATEWAY,30,240,530,24,_("Use &default gateway on remote network"))->value=!!(a->desired.ppp_flags&CIUKI_PPP_DEFAULT_ROUTE);
        }
        fn_add(a,DU_BUTTON,FN_SAVE,160,338,130,26,_("&Save"));fn_add(a,DU_BUTTON,FN_CONNECT_SAVE,305,338,130,26,_("&Connect"));fn_add(a,DU_BUTTON,FN_BACK,450,338,134,26,_("Cancel"));
    } else {
        struct du_widget *w=fn_add(a,DU_LISTVIEW,FN_LIST,16,16,568,250,"");w->items=a->items;w->count=a->count;w->view=DU_DETAILS;w->column_count=2;
        w->columns[0]=(struct du_column){_("Connection"),280,0};w->columns[1]=(struct du_column){_("Telephone number"),260,0};
        for (unsigned i=0;i<a->count;i++) a->items[i]=(struct du_item){.text={a->connections[i].name,a->connections[i].phone}};
        int busy=dp_active(a->call);
        fn_add(a,DU_BUTTON,FN_NEW,16,282,170,26,_("Make &New Connection"))->disabled=busy;
        fn_add(a,DU_BUTTON,FN_EDIT,198,282,120,26,_("&Properties..."))->disabled=!a->count || busy;
        fn_add(a,DU_BUTTON,FN_DELETE,330,282,120,26,_("&Delete"))->disabled=!a->count || busy;
        fn_add(a,DU_BUTTON,FN_OPEN,462,282,122,26,_("&Connect"))->disabled=!a->count || busy;
        fn_add(a,DU_BUTTON,FN_DISCONNECT,16,322,170,26,_("&Disconnect"))->disabled=!busy;
        /* Windows 98: Connections > Dial-Up Server (the dcc program's window). */
        fn_add(a,DU_BUTTON,FN_SERVER,198,322,170,26,_("Dial-Up &Server..."))->disabled=!a->launch;
        fn_add(a,DU_LABEL,2197,16,354,568,20,busy?_("The connection stays active while this window is open."):_("PPP connections use the native TCP/IP network."));
    }
    char shown[sizeof(a->status)];snprintf(shown,sizeof(shown),"%s",a->status);
    size_t length=strlen(shown);
    while (length && du_text_width(shown)>568) { length=du_utf8_prev(shown,length);shown[length]=0; }
    fn_add(a,DU_LABEL,FN_STATUS,16,380,568,38,shown);
    if (a->job.started) for (unsigned i=0;i<u->count;i++) if (u->widgets[i].id!=FN_STOP) u->widgets[i].disabled=1;
    u->dirty=1;
}
static void fn_schedule(struct fn_objects *a,int operation)
{
    if (a->job.started) return;
    a->operation=operation;__atomic_store_n(&a->cancelled,0,__ATOMIC_RELEASE);
    snprintf(a->status,sizeof(a->status),"%s",operation==FN_FIND?_("Searching the network..."):operation==FN_LOAD?_("Reading connections..."):_("Saving connection changes..."));
    a->work=malloc(sizeof(*a->work));
    int r=a->work?0:-ENOMEM;
    if (a->work) {
        *a->work=*a;a->work->ui=NULL;a->work->work=NULL;a->work->stop=&a->cancelled;
        r=du_job_start_ui(&a->job,fn_background,a->work,a->ui);
        if (r) { free(a->work);a->work=NULL; }
    }
    if (r) snprintf(a->status,sizeof(a->status),_("Cannot start the operation: %s"),ciuki_strerror(-r));
    fn_build(a);
}
static int fn_number(const char *s,unsigned *out)
{
    if (!*s) return 0;unsigned n=0;for (const unsigned char *p=(const void *)s;*p;p++) { if (*p<'0' || *p>'9' || n>(UINT32_MAX-(unsigned)(*p-'0'))/10) return 0;n=n*10+*p-'0'; }*out=n;return 1;
}
static int fn_capture(struct fn_objects *a)
{
    struct du_ui *u=a->ui;struct fn_connection *c=&a->desired;
    if(!a->config_page) {
        const char *name=du_get(u,FN_NAME)->text,*phone=du_get(u,FN_PHONE)->text;
        int tunnel=du_get(u,FN_VPN) && du_get(u,FN_VPN)->value;
        if(strlen(name)>=sizeof(c->name) || strlen(phone)>=sizeof(c->phone))return 0;
        if(tunnel) { c->port=FN_VPN_PORT;if(!fn_baud_valid(c->baud))c->baud=57600; }
        else if(!fn_number(du_get(u,FN_PORT)->text,&c->port) || !fn_number(du_get(u,FN_BAUD)->text,&c->baud))return 0;
        strcpy(c->name,name);strcpy(c->phone,phone);c->outputs=CIUKI_COM_DTR|CIUKI_COM_RTS|(!tunnel && du_get(u,FN_FLOW)->value?CIUKI_COM_RTS_CTS:0);
    } else if(a->config_page==1) {
        const char *user=du_get(u,FN_USER)->text,*domain=du_get(u,FN_DOMAIN)->text;if(strlen(user)>=sizeof(c->username) || strlen(domain)>=sizeof(c->domain))return 0;
        strcpy(c->username,user);strcpy(c->domain,domain);c->remember=!!du_get(u,FN_REMEMBER)->value;
        static const unsigned auth[]={15,1,2,4,8};unsigned selected=du_get(u,FN_AUTH)->active;if(selected>=5)return 0;c->authentication=auth[selected];
        c->ppp_flags=(c->ppp_flags&~(CIUKI_PPP_VJ|FN_PPP_ENCRYPT|FN_PPP_COMPRESS))|(du_get(u,FN_VJ)->value?CIUKI_PPP_VJ:0)|(du_get(u,FN_COMPRESS)->value?FN_PPP_COMPRESS:0)|(c->port==FN_VPN_PORT && du_get(u,FN_ENCRYPT)->value?FN_PPP_ENCRYPT:0);
    } else {
        static const int ids[]={FN_IP,FN_DNS1,FN_DNS2};unsigned *out[]={&c->address,&c->dns[0],&c->dns[1]};
        for(unsigned i=0;i<3;i++) { const char *text=du_get(u,ids[i])->text;uint32_t ip=0;if(*text && (inet_pton(AF_INET,text,&ip)!=1 || !fn_unicast(ip)))return 0;*out[i]=ip; }
        c->ppp_flags=(c->ppp_flags&~(CIUKI_PPP_PEER_DNS|CIUKI_PPP_DEFAULT_ROUTE))|(du_get(u,FN_PEER_DNS)->value?CIUKI_PPP_PEER_DNS:0)|(du_get(u,FN_GATEWAY)->value?CIUKI_PPP_DEFAULT_ROUTE:0);
    }
    c->data=8;c->stop=1;c->parity=0;c->legacy=0;return 1;
}
static void fn_paint(struct du_ui *u,void *v)
{
    struct fn_objects *a=v;struct du_widget *w=du_get(u,FN_PASSWORD);if(!w)return;
    du_fill(&u->canvas,w->box,0xffffff);du_edge(&u->canvas,w->box,DU_SUNKEN);char mask[64];size_t n=strlen(a->desired.password);memset(mask,'*',n);mask[n]=0;du_masked_field(w,mask,5);du_text_fit(&u->canvas,w->box.x+5,w->box.y+5,w->box.w-10,mask,0);
    if(u->focus>=0 && u->widgets[u->focus].id==FN_PASSWORD)du_dotted(&u->canvas,(struct du_rect){w->box.x+2,w->box.y+2,w->box.w-4,w->box.h-4});
}
static void fn_connect(struct fn_objects *a,const struct fn_connection *c)
{
    if(dp_active(a->call))return;dp_free(a->call);a->call=NULL;
    const struct dp_ops *ops=a->dial_ops;
#ifndef FILES_NETWORK_TEST
    if(!ops)ops=&dp_native_ops;
#endif
    if(!ops) { snprintf(a->status,sizeof(a->status),_("No modem transport is available."));fn_build(a);return; }
    a->call=dp_start(c,a->ui,ops);if(!a->call)snprintf(a->status,sizeof(a->status),_("Cannot start the connection: %s"),ciuki_strerror(errno));else snprintf(a->status,sizeof(a->status),c->port==FN_VPN_PORT?_("Connecting to the VPN server..."):_("Opening the modem..."));fn_build(a);
}
/* fx-areafix-life2: closing the Dial-Up Networking window during a call.
 * The modem/PPP relay of the call runs in this window's process
 * (dialup_ppp.inc), so the window cannot go and leave the call up as
 * Windows 98's RNAAPP does after its "Connected to" box is closed. Windows
 * 98 asks before a connection is ended for the user (Internet Explorer's
 * Auto Disconnect: Disconnect Now / Stay Connected); the window asks the
 * same and closes once the call has ended. 1: close now. */
static int fn_close_query(struct fn_objects *a)
{
    if (!dp_active(a->call)) return 1;
    if (a->close_pending) return 0;   /* already disconnecting: closes when the call ends */
    char text[320];int connected;
    pthread_mutex_lock(&a->call->lock);connected=a->call->status.state==CIUKI_PPP_CONNECTED;pthread_mutex_unlock(&a->call->lock);
    snprintf(text,sizeof(text),connected ? _("You are connected to %s. Closing Dial-Up Networking disconnects it.\n\nDo you want to disconnect now?") :
             _("Dial-Up Networking is connecting to %s. Closing it cancels the call.\n\nDo you want to disconnect now?"),a->call->connection.name);
    const char *buttons[]={_("&Disconnect Now"),_("&Stay Connected")};
    du_message(a->ui,FN_CLOSE_CONFIRM,_("Dial-Up Networking"),text,DU_DLG_ICON_QUESTION,buttons,2,0,1);
    return 0;
}
static void fn_event(struct du_ui *u,const struct du_event *e,void *v)
{
    struct fn_objects *a=v;
    if (e->type==DU_EV_DIALOG && e->id==FN_CLOSE_CONFIRM) {
        if (e->index!=0) return;   /* Stay Connected */
        a->close_pending=1;
        if (!dp_active(a->call)) { a->close_ready=1;return; }
        __atomic_store_n(&a->call->stop,1,__ATOMIC_RELEASE);
        snprintf(a->status,sizeof(a->status),"%s",_("Disconnecting..."));
        struct du_widget *label=du_get(u,FN_STATUS);if (label) du_set_text(label,a->status);
        return;
    }
    if (a->job.started) { if (e->type==DU_EV_ACTIVATE && e->id==FN_STOP) { __atomic_store_n(&a->cancelled,1,__ATOMIC_RELEASE);du_set_text(du_get(u,FN_STATUS),_("Stopping the search...")); }return; }
    if (e->type==DU_EV_DIALOG && e->id==FN_CONFIRM) { if (e->index==0) fn_schedule(a,FN_REMOVE);return; }
    if(e->id==FN_PASSWORD && e->type==DU_EV_KEY && a->editing) {
        size_t n=strlen(a->desired.password);if(e->key==DU_KEY_BACKSPACE && n)a->desired.password[n-1]=0;else if(e->ch>=32 && e->ch<127 && n+1<sizeof(a->desired.password)) { a->desired.password[n]=(char)e->ch;a->desired.password[n+1]=0; }u->dirty=1;return;
    }
    if(e->id==FN_VPN && e->type==DU_EV_CHANGE && a->editing && !a->config_page) {
        /* Switch the device; keep what was typed. */
        struct fn_connection *c=&a->desired;const char *name=du_get(u,FN_NAME)->text,*phone=du_get(u,FN_PHONE)->text;
        if(strlen(name)<sizeof(c->name))strcpy(c->name,name);
        if(strlen(phone)<sizeof(c->phone))strcpy(c->phone,phone);
        if(e->index) c->port=FN_VPN_PORT;
        else { unsigned port=0;c->port=fn_number(du_get(u,FN_PORT)->text,&port) && port>=1 && port<=8 ? port : 1;if(!fn_baud_valid(c->baud))c->baud=57600; }
        fn_build(a);return;
    }
    if(e->id==FN_CONFIG_TABS && e->type==DU_EV_SELECT && a->editing) { if(fn_capture(a) && e->index>=0 && e->index<3) { a->config_page=e->index;fn_build(a); }return; }
    if (e->type!=DU_EV_ACTIVATE && e->type!=DU_EV_OPEN) return;
    if(e->id==FN_DISCONNECT) { if(a->call)__atomic_store_n(&a->call->stop,1,__ATOMIC_RELEASE);return; }
    if(e->id==FN_SERVER && a->dialup) {
        int r=a->launch?a->launch(a->host,"dcc","--dial-up-server"):-ENOSYS;
        if(r) { snprintf(a->status,sizeof(a->status),_("The Dial-Up Server could not be opened: %s"),ciuki_strerror(r<0?-r:r));du_set_text(du_get(u,FN_STATUS),a->status); }
        return;
    }
    if (e->id==FN_SEARCH) {
        const char *s=du_get(u,FN_QUERY)->text;size_t n=strlen(s);
        if (n>=sizeof(a->query)) { du_set_text(du_get(u,FN_STATUS),_("Enter up to 63 characters."));return; }
        if (!*s) s="*";snprintf(a->query,sizeof(a->query),"%s",s);
        if (!strchr(s,'*') && !strchr(s,'?') && !fn_computer_valid(s)) { du_set_text(du_get(u,FN_STATUS),_("Enter a NetBIOS computer name of 1 to 15 letters, digits, - or _."));return; }
        fn_schedule(a,FN_FIND);return;
    }
    if (e->id==FN_BACK) { a->editing=0;fn_build(a);return; }
    if ((e->id==FN_SAVE || e->id==FN_CONNECT_SAVE) && a->editing) {
        if(!fn_capture(a) || !fn_connection_valid(&a->desired)) { du_set_text(du_get(u,FN_STATUS),a->desired.port==FN_VPN_PORT?_("Check the name, the VPN server's host name or IP address and the credentials."):_("Check the name, telephone number, COM port, speed and credentials."));return; }
        a->connect_after_save=e->id==FN_CONNECT_SAVE;fn_schedule(a,FN_STORE);return;
    }
    if (e->id==FN_NEW && a->dialup) {
        memset(&a->original,0,sizeof(a->original));a->desired=(struct fn_connection){.port=1,.baud=57600,.data=8,.stop=1,.outputs=11,.ansi=1,.authentication=15,.ppp_flags=FN_PPP_DEFAULT};a->config_page=0;a->editing=1;a->status[0]=0;fn_build(a);return;
    }
    struct du_widget *w=du_get(u,FN_LIST);if (!w || w->active>=a->count) return;
    unsigned at=w->active;
    if (a->dialup && e->id==FN_EDIT) { a->original=a->desired=a->connections[at];a->config_page=0;a->editing=1;a->status[0]=0;fn_build(a);return; }
    if (a->dialup && e->id==FN_DELETE) {
        a->original=a->connections[at];const char *buttons[]={_("Delete"),_("Cancel")};
        du_message(u,FN_CONFIRM,_("Delete Connection"),_("Delete the selected saved connection?"),DU_DLG_ICON_QUESTION,buttons,2,1,1);return;
    }
    if (e->id==FN_OPEN || e->id==FN_LIST) {
        char path[384];const char *program;
        if(a->dialup) {
            a->original=a->desired=a->connections[at];
            if(a->desired.authentication && !a->desired.password[0]) { a->editing=1;a->config_page=1;snprintf(a->status,sizeof(a->status),_("Enter the connection password, then choose Connect."));fn_build(a); }
            else fn_connect(a,&a->desired);return;
        }
        else { snprintf(path,sizeof(path),"\\\\%s",a->peers[at].name);program="files"; }
        int r=a->launch?a->launch(a->host,program,path):-ENOSYS;
        if (r) { snprintf(a->status,sizeof(a->status),_("Cannot open the connection: %s"),ciuki_strerror(r<0?-r:r));du_set_text(du_get(u,FN_STATUS),a->status); }
    }
}
static void fn_idle(void *v)
{
    struct fn_objects *a=v;
    if(a->call) {
        char text[128];struct ciuki_ppp_status status;int call_error;pthread_mutex_lock(&a->call->lock);snprintf(text,sizeof(text),"%s",a->call->progress);status=a->call->status;call_error=a->call->error;pthread_mutex_unlock(&a->call->lock);
        if(text[0]) {
            if(!call_error && dp_active(a->call) && status.state==CIUKI_PPP_CONNECTED && !dp_stopping(a->call)) { const unsigned char *ip=(const void *)&status.address;snprintf(a->status,sizeof(a->status),_("Connected: %s  %u.%u.%u.%u"),a->call->connection.name,ip[0],ip[1],ip[2],ip[3]); }
            else snprintf(a->status,sizeof(a->status),"%s",text);
            struct du_widget *label=du_get(a->ui,FN_STATUS);if(label && strcmp(label->text,a->status))du_set_text(label,a->status);
        }
        if(du_job_ready(&a->call->job)) { du_job_finish(&a->call->job);fn_build(a); }
    }
    if (a->close_pending && !dp_active(a->call)) a->close_ready=1;
    if (!du_job_ready(&a->job)) return;
    du_job_finish(&a->job);
    struct fn_objects *result=a->work;
    if (result) {
        a->error=result->error;a->count=result->count;a->ignored=result->ignored;
        memcpy(a->peers,result->peers,sizeof(a->peers));memcpy(a->connections,result->connections,sizeof(a->connections));
        free(result);a->work=NULL;
    }
    if (a->error) snprintf(a->status,sizeof(a->status),_("The operation could not finish: %s"),ciuki_strerror(a->error));
    else if (fn_cancelled(a)) snprintf(a->status,sizeof(a->status),_("Search stopped. %u computer(s) found."),a->count);
    else if (a->dialup) snprintf(a->status,sizeof(a->status),_("%u connection(s). %d invalid connection file(s) ignored."),a->count,a->ignored);
    else snprintf(a->status,sizeof(a->status),_("%u computer(s) found. Wildcards search the workgroup browse list."),a->count);
    if (!a->error && a->operation==FN_STORE) a->editing=0;
    fn_build(a);
    if(!a->error && a->operation==FN_STORE && a->connect_after_save) { a->connect_after_save=0;fn_connect(a,&a->desired); }
    if(!a->desired.remember)dp_wipe(a->desired.password,sizeof(a->desired.password));
}
static void fn_attach(struct fn_objects *a,struct du_ui *u,int dialup,const char *directory)
{
    a->ui=u;a->dialup=dialup;u->event=fn_event;u->paint=fn_paint;u->user=a;
    if (directory) snprintf(a->directory,sizeof(a->directory),"%s",directory);
    strcpy(a->query,"*");fn_build(a);if (dialup && directory && *directory) fn_schedule(a,FN_LOAD);
}
static void fn_destroy(struct fn_objects *a)
{ __atomic_store_n(&a->cancelled,1,__ATOMIC_RELEASE);du_job_finish(&a->job);free(a->work);a->work=NULL;dp_free(a->call);a->call=NULL;dp_wipe(a->desired.password,sizeof(a->desired.password)); }
#ifndef FILES_NETWORK_TEST
/* Existing read-only SDK service; no new call or record is introduced. */
extern int ciuki_net_info(unsigned,void *,uint32_t);
static int fn_native_interface(unsigned index,struct fn_interface *out,unsigned *count)
{
    struct ciuki_net_control q={.version=1,.size=sizeof(q),.index=index};
    if (ciuki_net_info(CIUKI_NET_INFO_CONFIG,&q,sizeof(q))) return -errno;
    *count=q.count;*out=(struct fn_interface){0};
    if (q.config.enabled && q.link!=CIUKI_NET_LINK_DOWN && q.address && q.mask)
        *out=(struct fn_interface){q.address,q.mask};
    return 0;
}
struct fn_window { struct du_window window;struct du_ui ui;struct fn_objects app;uint32_t serial;int published; };
static int fn_folder_queue(void *v,const struct ciuki_message *msg)
{ return du_window_queue(&((struct fn_window *)v)->window,(struct ciuki_message *)msg); }
static int fn_close_request(struct du_window *w,void *v)
{ (void)w;return fn_close_query(&((struct fn_window *)v)->app); }
static int fn_session_request(struct du_window *w,uint32_t flags,void *v)
{ (void)w;(void)flags;(void)v;return DESK_SESSION_AGREE; }
static void fn_window_idle(void *v)
{
    struct fn_window *m=v;
    if(m->app.dialup && !m->published && !files_folder_publish(DESK_DIALUP_FOLDER,1,fn_folder_queue,m))m->published=1;
    fn_idle(&m->app);
    if(m->app.close_ready)du_window_close(&m->window);   /* fx-areafix-life2: Disconnect Now, the call has ended */
}
static int fn_launch(void *v,const char *name,const char *path)
{
    struct fn_window *m=v;size_t length=strlen(name),n=strlen(path);if (n>DESK_ARG_MAX) return -ENAMETOOLONG;
    struct ciuki_message msg;desk_message(&msg,DESK_LAUNCH,(unsigned)(16+length+n));
    if (!++m->serial) ++m->serial;desk_put32(msg.data+4,m->serial);desk_put32(msg.data+8,(uint32_t)length);memcpy(msg.data+12,name,length);
    desk_put32(msg.data+12+length,(uint32_t)n);memcpy(msg.data+16+length,path,n);return du_window_queue(&m->window,&msg)?-errno:0;
}
static void fn_message(struct du_window *w,const struct desk_packet *p,void *v)
{
    (void)w;struct fn_window *m=v;
    if (p->opcode==DESK_TASK_RESULT && p->request==DESK_LAUNCH && p->serial==m->serial && p->result<0) {
        snprintf(m->app.status,sizeof(m->app.status),_("The provider could not start: %s"),ciuki_strerror(-p->result));
        struct du_widget *label=du_get(&m->ui,FN_STATUS);if (label) du_set_text(label,m->app.status);
    }
}
static int files_network_run(int channel,int dialup)
{
    struct fn_window *m=calloc(1,sizeof(*m));if (!m) return 1;
    if (du_window_open(&m->window,&m->ui,channel,600,430,dialup?_("Dial-Up Networking"):_("Find: Computer"))) { free(m);return 1; }
    char directory[256];const char *path=dialup?profile_data(directory,sizeof(directory),FN_CONNECTION_DATA,1):NULL;
    m->window.message=fn_message;m->window.user=m;m->window.close_request=fn_close_request;m->window.query_end_session=fn_session_request;m->app.launch=fn_launch;m->app.interface=fn_native_interface;m->app.host=m;fn_attach(&m->app,&m->ui,dialup,path);
    if (dialup && (!path || !*path)) { snprintf(m->app.status,sizeof(m->app.status),_("The connection folder could not be opened."));fn_build(&m->app); }
    du_help_topic(&m->ui,dialup?"network":"files");int r=du_run(&m->window,fn_window_idle,m);fn_destroy(&m->app);du_window_destroy(&m->window);free(m);return r<0?1:0;
}
#endif
