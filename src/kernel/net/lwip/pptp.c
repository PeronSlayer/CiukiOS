/* Windows 98 Virtual Private Networking: the "Microsoft VPN Adapter" PPTP
 * client (RFC 2637). TCP 1723 control connection (SCCRQ/SCCRP, OCRQ/OCRP,
 * Echo, CCRQ/CDN, StopCCRQ/StopCCRP) and enhanced GRE (RFC 2637 section 4,
 * RFC 2784/1701, IP protocol 47, type 0x880B) carrying the upstream lwIP PPP
 * engine already used by Dial-Up (PAP/CHAP/MS-CHAP/MS-CHAPv2, CCP/MPPE, IPCP).
 * Every state change runs on tcpip_thread; callers use tcpip_callback_wait.
 * Default gateway, automatic host route to the tunnel server and server-
 * assigned DNS follow the Windows 98 Resource Kit chapter 19 (wrkc19_9).
 * Research and decisions: docs/validation/fx-net-scope.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "pptp.h"
#include <string.h>
#include <ciuki/security.h>
#include <ciuki/entropy.h>
#include "lwip/tcpip.h"
#include "lwip/tcp.h"
#include "lwip/raw.h"
#include "lwip/dns.h"
#include "lwip/ip4.h"
#include "lwip/ip.h"
#include "lwip/timeouts.h"
#include "netif/ppp/ppp_impl.h"
#define PPTP_PORT 1723u
#define PPTP_COOKIE 0x1A2B3C4Du
#define GRE_PPTP 0x880Bu
#define GRE_PROTOCOL 47u
#define RX_WINDOW 64u           /* advertised Packet Receive Window Size */
#define TX_SLOTS 64u            /* send-time ring; caps the send window */
#define VPN_MTU 1400u           /* Windows' PPTP MRU: GRE+IP fit a 1500-byte lower MTU */
#define MSG_MAX 168u            /* largest control message (OCRQ) */
#define TICK_MS 100u
#define ACK_DELAY_MS 200u
#define CONTROL_TIMEOUT 60000u  /* RFC 2637 3.1.3/3.1.4: replies within 60 s */
#define ECHO_IDLE 60000u        /* RFC 2637 2.5: Echo-Request after 60 s silence */
#define CLEAR_TIMEOUT 5000u
#define PPP_TIMEOUT 45000u
enum { SCCRQ=1,SCCRP,STOPCCRQ,STOPCCRP,ECHORQ,ECHORP,OCRQ,OCRP,ICRQ,ICRP,ICCN,CCRQ,CDN,WEN,SLI };
enum { V_IDLE,V_RESOLVE,V_TCP,V_SCCRQ,V_OCRQ,V_PPP,V_UP,V_CLEAR,V_STOP,V_DONE };
extern int net_stack_restore_dns(void) __attribute__((weak));
extern void ciuki_sockets_address_lost(uint32_t) __attribute__((weak));
extern int net_dialup_serial_dns(void) __attribute__((weak));
static struct {
    bool ready,active,dns_active,route,reaping,ppp_started,lower_gone,lower_lost_pending,watching,aborted;
    struct tcp_pcb *receiving;
    unsigned phase;
    struct ciuki_dialup status;
    uint32_t owner_uid,owner_session;
    struct security_subject *subject;
    ip4_addr_t server;
    struct netif *lower,*previous;
    ip_addr_t previous_dns[DNS_MAX_SERVERS];
    struct tcp_pcb *control;
    struct raw_pcb *gre;
    ppp_pcb *pcb;
    struct netif interface;
    uint8_t in[MSG_MAX];
    unsigned in_used;
    uint16_t call_id,peer_call_id,serial,peer_window,ppd;
    /* RFC 2637 4.2/4.4: sequence/acknowledgment, sliding window, ATO. */
    uint32_t tx_next,tx_base;
    uint64_t tx_time[TX_SLOTS];
    unsigned window,window_acked;
    uint32_t rtt,dev,ato;
    bool rx_any,rx_unacked;
    uint32_t rx_last;
    uint64_t ack_due,deadline,last_control,echo_sent,activity;
    uint32_t echo_id;
    bool echo_pending;
    int error;
    uint32_t dropped;
    uint8_t entropy[32];
} vpn;
static void erase(void *v,unsigned n) {volatile uint8_t *p=v;while(n--)*p++=0;}
static void put16(uint8_t *p,unsigned v) {p[0]=(uint8_t)(v>>8);p[1]=(uint8_t)v;}
static void put32(uint8_t *p,uint32_t v) {put16(p,v>>16);put16(p+2,v);}
static unsigned get16(const uint8_t *p) {return (unsigned)p[0]<<8|p[1];}
static uint32_t get32(const uint8_t *p) {return (uint32_t)get16(p)<<16|get16(p+2);}
static void tick(void *);
static void reap(void *);
static void vpn_close(int error);
static void finish(void);
static void set_state(uint32_t state)
{sys_prot_t f=sys_arch_protect();vpn.status.state=state;sys_arch_unprotect(f);cu_changed();}

/* ---- Routing (Resource Kit wrkc19_9): host route to the tunnel server
 * through the interface that reached it before the tunnel, and without the
 * remote default gateway the class-based network of the assigned address. */
static unsigned class_prefix(uint32_t host)
{ unsigned first=host>>24;return first<128 ? 8 : first<192 ? 16 : 24; }
struct netif *ciuki_ip4_route(const ip4_addr_t *dest)
{
    if(!vpn.active || vpn.phase==V_IDLE || vpn.phase==V_DONE)return NULL;
    if(vpn.lower && ip4_addr_eq(dest,&vpn.server)) {
        for(struct netif *n=netif_list;n;n=n->next)
            if(n==vpn.lower && n!=&vpn.interface && netif_is_up(n) && netif_is_link_up(n))return n;
        return NULL;
    }
    if(vpn.phase==V_UP && !vpn.route && vpn.status.address) {
        uint32_t mine=lwip_ntohl(vpn.status.address),want=lwip_ntohl(ip4_addr_get_u32(dest));
        unsigned bits=class_prefix(mine);uint32_t mask=0xffffffffu<<(32-bits);
        if((mine&mask)==(want&mask) && netif_is_up(&vpn.interface))return &vpn.interface;
    }
    return NULL;
}
static struct netif *alive(struct netif *wanted)
{
    for(struct netif *n=netif_list;n;n=n->next)if(n==wanted && n!=&vpn.interface)return n;
    /* The previous default disappeared (a Dial-Up link closed under the
     * tunnel): fall back to the first configured broadcast adapter. */
    for(struct netif *n=netif_list;n;n=n->next)
        if(n!=&vpn.interface && (n->flags&NETIF_FLAG_BROADCAST) && netif_is_up(n) && netif_is_link_up(n) && !ip4_addr_isany_val(*netif_ip4_addr(n)))return n;
    return NULL;
}
static void restore(void)
{
    if(vpn.route) {if(netif_default==&vpn.interface)netif_set_default(alive(vpn.previous));vpn.route=false;}
    if(vpn.dns_active) {
        vpn.dns_active=false;
        /* A serial Dial-Up link still owning DNS gets its own servers back;
         * otherwise the adapter configuration is authoritative again. */
        bool serial=net_dialup_serial_dns && net_dialup_serial_dns();
        if(serial || !net_stack_restore_dns || !net_stack_restore_dns())
            for(unsigned i=0;i<DNS_MAX_SERVERS;i++)dns_setserver((u8_t)i,&vpn.previous_dns[i]);
    }
    if(vpn.status.address && ciuki_sockets_address_lost)ciuki_sockets_address_lost(vpn.status.address);
    sys_prot_t f=sys_arch_protect();
    vpn.status.address=vpn.status.peer=0;vpn.status.dns[0]=vpn.status.dns[1]=0;
    sys_arch_unprotect(f);
}

/* ---- The lower interface (review fx-net-scope HIGH 1). lwIP consults the
 * route hook only when no interface matched and falls back to the default
 * interface; the tunnel itself may be that default, or its peer may be the
 * server. GRE and the control connection are therefore pinned to the
 * interface that reached the server, and losing it closes the tunnel at
 * once instead of looping packets into the tunnel. */
static struct netif *lower_up(void)
{
    for(struct netif *n=netif_list;n;n=n->next)
        if(n==vpn.lower && n!=&vpn.interface && netif_is_up(n) && netif_is_link_up(n))return n;
    return NULL;
}
static void lower_lost(void *unused)
{
    (void)unused;vpn.lower_lost_pending=false;
    if(!vpn.active || vpn.phase==V_IDLE || vpn.phase==V_DONE)return;
    if(vpn.phase<V_CLEAR)vpn_close(-ENETDOWN);
    else finish();
}
static void lower_gone(void)
{
    vpn.lower_gone=true;
    if(!vpn.lower_lost_pending) {vpn.lower_lost_pending=true;sys_timeout(0,lower_lost,NULL);}
}
static void lower_changed(struct netif *netif,netif_nsc_reason_t reason,const netif_ext_callback_args_t *args)
{
    (void)args;
    if(!vpn.active || netif!=vpn.lower || vpn.phase==V_IDLE || vpn.phase==V_DONE)return;
    if(reason&LWIP_NSC_NETIF_REMOVED) {vpn.lower=NULL;lower_gone();}
    else if(!netif_is_up(netif) || !netif_is_link_up(netif))lower_gone();
}
NETIF_DECLARE_EXT_CALLBACK(lower_watch)

/* ---- Enhanced GRE (RFC 2637 4.1). */
static bool newer(uint32_t a,uint32_t b) {return (int32_t)(a-b)>0;}
static void recompute_ato(void)
{
    uint32_t t=vpn.rtt+4*vpn.dev;if(t<100)t=100;if(t>10000)t=10000;vpn.ato=t;
}
static err_t gre_send(struct pbuf *payload,const uint8_t *prefix,unsigned prefix_bytes)
{
    if(!vpn.gre || vpn.phase<V_PPP || vpn.phase>V_CLEAR) {if(payload)pbuf_free(payload);return ERR_CONN;}
    struct netif *lower=lower_up();
    if(!lower) {if(payload)pbuf_free(payload);vpn.dropped++;lower_gone();return ERR_RTE;}
    bool data=payload || prefix_bytes;
    unsigned length=(payload ? payload->tot_len : 0)+prefix_bytes;
    if(data) {
        uint32_t outstanding=vpn.tx_next-vpn.tx_base;
        /* Window overflow discards (RFC 2637 4.2.4); PPP never retransmits. */
        if(outstanding>=vpn.window || length>0xffffu) {
            if(payload)pbuf_free(payload);vpn.dropped++;return ERR_OK;
        }
    }
    bool ack=vpn.rx_unacked || (vpn.rx_any && !data);
    unsigned header=8+(data ? 4 : 0)+(ack ? 4 : 0);
    struct pbuf *h=pbuf_alloc(PBUF_IP,(u16_t)(header+prefix_bytes),PBUF_RAM);
    if(!h) {if(payload)pbuf_free(payload);vpn.dropped++;return ERR_MEM;}
    uint8_t *g=h->payload;
    g[0]=(uint8_t)(0x20|(data ? 0x10 : 0));g[1]=(uint8_t)((ack ? 0x80 : 0)|1);
    put16(g+2,GRE_PPTP);put16(g+4,length);put16(g+6,vpn.peer_call_id);
    unsigned at=8;
    if(data) {put32(g+at,vpn.tx_next);at+=4;}
    if(ack) {put32(g+at,vpn.rx_last);at+=4;vpn.rx_unacked=false;}
    if(prefix_bytes)memcpy(g+at,prefix,prefix_bytes);
    if(payload)pbuf_cat(h,payload);
    if(data) {vpn.tx_time[vpn.tx_next%TX_SLOTS]=cu_now();vpn.tx_next++;}
    ip_addr_t target,source;ip_addr_copy_from_ip4(target,vpn.server);ip_addr_copy_from_ip4(source,*netif_ip4_addr(lower));
    err_t e=raw_sendto_if_src(vpn.gre,h,&target,lower,&source);
    if(e==ERR_OK && data) {sys_prot_t f=sys_arch_protect();vpn.status.transmitted+=length;sys_arch_unprotect(f);vpn.activity=cu_now();}
    pbuf_free(h);return e;
}
static void acknowledged(uint32_t ack)
{
    uint32_t next=ack+1;
    if(!newer(next,vpn.tx_base) || newer(next,vpn.tx_next))return;
    uint64_t now=cu_now();
    /* RFC 2637 4.4.1 adaptive timeout: alpha 1/8, beta 1/4, chi 4. */
    uint64_t sent=vpn.tx_time[ack%TX_SLOTS];
    if(sent && now>=sent) {
        int32_t diff=(int32_t)(now-sent)-(int32_t)vpn.rtt;
        int32_t magnitude=diff<0 ? -diff : diff;
        vpn.dev=(uint32_t)((int32_t)vpn.dev+((magnitude-(int32_t)vpn.dev)/4));
        vpn.rtt=(uint32_t)((int32_t)vpn.rtt+diff/8);recompute_ato();
    }
    vpn.window_acked+=next-vpn.tx_base;vpn.tx_base=next;
    /* 4.2.2: a fully acknowledged window opens the window by one packet. */
    unsigned limit=vpn.peer_window<TX_SLOTS ? vpn.peer_window : TX_SLOTS;if(!limit)limit=1;
    if(vpn.window_acked>=vpn.window) {vpn.window_acked=0;if(vpn.window<limit)vpn.window++;}
}
static u8_t gre_input(void *arg,struct raw_pcb *pcb,struct pbuf *p,const ip_addr_t *from)
{
    (void)arg;(void)pcb;
    if(!vpn.gre || !IP_IS_V4(from) || !ip4_addr_eq(ip_2_ip4(from),&vpn.server))return 0;
    uint8_t ip[60+16];
    if(p->tot_len<20 || pbuf_copy_partial(p,ip,20,0)!=20)return 0;
    unsigned ihl=(ip[0]&15u)*4;
    if(ihl<20 || p->tot_len<ihl+8 || pbuf_copy_partial(p,ip,(u16_t)(ihl+8),0)!=ihl+8)return 0;
    const uint8_t *g=ip+ihl;
    /* Not ours (other GRE users or versions): leave it to the stack. */
    if((g[1]&7)!=1 || get16(g+2)!=GRE_PPTP || get16(g+6)!=vpn.call_id)return 0;
    if((g[0]&0xef)!=0x20 || (g[1]&0x78)) {pbuf_free(p);vpn.dropped++;return 1;}
    bool seq=g[0]&0x10,ack=g[1]&0x80;unsigned header=8+(seq ? 4 : 0)+(ack ? 4 : 0);
    unsigned length=get16(g+4);
    if(p->tot_len<ihl+header+length || pbuf_copy_partial(p,ip,(u16_t)(ihl+header),0)!=ihl+header || (!seq && length)) {pbuf_free(p);vpn.dropped++;return 1;}
    unsigned at=8;uint32_t number=0;
    if(seq) {number=get32(g+at);at+=4;}
    if(ack)acknowledged(get32(g+at));
    if(!seq || vpn.phase<V_PPP || !vpn.pcb) {pbuf_free(p);return 1;}
    /* 4.3: out-of-sequence or duplicate packets are silently discarded. */
    if(vpn.rx_any && !newer(number,vpn.rx_last)) {pbuf_free(p);vpn.dropped++;return 1;}
    vpn.rx_any=true;vpn.rx_last=number;
    if(!vpn.rx_unacked) {vpn.rx_unacked=true;vpn.ack_due=cu_now()+ACK_DELAY_MS;}
    /* The headers may span pbufs (pbuf_copy_partial read them above). */
    if(p->len<ihl+header) {struct pbuf *q=pbuf_coalesce(p,PBUF_RAW);if(q->next) {pbuf_free(q);vpn.dropped++;return 1;}p=q;}
    if(pbuf_remove_header(p,(u16_t)(ihl+header))) {pbuf_free(p);vpn.dropped++;return 1;}
    pbuf_realloc(p,(u16_t)length);
    {sys_prot_t f=sys_arch_protect();vpn.status.received+=length;sys_arch_unprotect(f);}
    vpn.activity=cu_now();
    if(p->len<4) {struct pbuf *q=pbuf_coalesce(p,PBUF_RAW);if(q->next || q->len<2) {pbuf_free(q);return 1;}p=q;}
    uint8_t *b=p->payload;
    /* No HDLC framing in the tunnel (4): drop the optional address/control. */
    if(p->len>=2 && b[0]==0xff && b[1]==0x03)pbuf_remove_header(p,2);
    if(p->tot_len<2 || vpn.pcb->phase<PPP_PHASE_ESTABLISH || vpn.pcb->phase>PPP_PHASE_TERMINATE) {pbuf_free(p);return 1;}
    ppp_input(vpn.pcb,p);return 1;
}

/* ---- lwIP PPP link callbacks (the GRE "lower layer"). */
static void link_connect(ppp_pcb *pcb,void *ctx) {(void)ctx;ppp_start(pcb);}
static void clear_call(void);
static void link_disconnect(ppp_pcb *pcb,void *ctx) {(void)ctx;ppp_link_end(pcb);if(vpn.phase<V_CLEAR)clear_call();}
static err_t link_free(ppp_pcb *pcb,void *ctx) {(void)pcb;(void)ctx;return ERR_OK;}
static err_t link_write(ppp_pcb *pcb,void *ctx,struct pbuf *p) {(void)pcb;(void)ctx;return gre_send(p,NULL,0);}
static err_t link_output(ppp_pcb *pcb,void *ctx,struct pbuf *p,u_short protocol)
{
    (void)pcb;(void)ctx;const uint8_t prefix[4]={0xff,0x03,(uint8_t)(protocol>>8),(uint8_t)protocol};
    pbuf_ref(p);return gre_send(p,prefix,sizeof(prefix));
}
static const struct link_callbacks callbacks={
    link_connect,
#if PPP_SERVER
    NULL,
#endif
    link_disconnect,link_free,link_write,link_output,NULL,NULL};
static void ppp_status(ppp_pcb *pcb,int error,void *context)
{
    (void)context;
    if(error==PPPERR_NONE) {
        if(vpn.status.flags&CIUKI_DUN_DEFAULT_ROUTE) {vpn.previous=netif_default;netif_set_default(pcb->netif);vpn.route=true;}
        sys_prot_t f=sys_arch_protect();
        vpn.status.address=ip4_addr_get_u32(netif_ip4_addr(pcb->netif));
        vpn.status.peer=ip4_addr_get_u32(netif_ip4_gw(pcb->netif));
        for(unsigned i=0;i<2;i++)vpn.status.dns[i]=ip4_addr_get_u32(ip_2_ip4(dns_getserver((u8_t)i)));
        vpn.status.state=CIUKI_DUN_CONNECTED;vpn.status.error=0;
        sys_arch_unprotect(f);
        vpn.phase=V_UP;vpn.activity=cu_now();cu_changed();
        return;
    }
    restore();
    if(error!=PPPERR_USER && !vpn.error)vpn.error=error==PPPERR_AUTHFAIL ? -EACCES : error==PPPERR_PEERDEAD ? -ETIMEDOUT : -ENETDOWN;
    cu_changed();
}

/* ---- Control connection (RFC 2637 section 2). */
static err_t control_send(unsigned type,uint8_t *m,unsigned length)
{
    if(!vpn.control)return ERR_CONN;
    put16(m,length);put16(m+2,1);put32(m+4,PPTP_COOKIE);put16(m+8,type);put16(m+10,0);
    err_t e=tcp_write(vpn.control,m,(u16_t)length,TCP_WRITE_FLAG_COPY);
    if(e==ERR_OK)e=tcp_output(vpn.control);
    return e;
}
static void control_detach(void)
{
    if(!vpn.control)return;
    struct tcp_pcb *c=vpn.control;vpn.control=NULL;
    tcp_arg(c,NULL);tcp_recv(c,NULL);tcp_err(c,NULL);tcp_sent(c,NULL);
    if(tcp_close(c)!=ERR_OK) {
        /* An abort inside this PCB's receive callback must return ERR_ABRT. */
        tcp_abort(c);if(c==vpn.receiving)vpn.aborted=true;
    }
}
static void finish(void)
{
    if(vpn.phase==V_DONE)return;
    vpn.phase=V_DONE;control_detach();
    if(!vpn.reaping) {vpn.reaping=true;sys_timeout(0,reap,NULL);}
}
static void stop_control(void)
{
    if(vpn.phase>=V_STOP)return;
    if(vpn.lower_gone) {finish();return;}
    uint8_t m[16]={0};m[12]=1; /* General request to clear control connection */
    if(vpn.control && vpn.phase>V_SCCRQ && control_send(STOPCCRQ,m,sizeof(m))==ERR_OK) {
        vpn.phase=V_STOP;vpn.deadline=cu_now()+CLEAR_TIMEOUT;return;
    }
    finish();
}
static void clear_call(void)
{
    if(vpn.phase>=V_CLEAR)return;
    if(vpn.lower_gone) {stop_control();return;}
    uint8_t m[16]={0};put16(m+12,vpn.call_id);
    if(vpn.control && vpn.phase>=V_PPP && control_send(CCRQ,m,sizeof(m))==ERR_OK) {
        vpn.phase=V_CLEAR;vpn.deadline=cu_now()+CLEAR_TIMEOUT;return;
    }
    stop_control();
}
static void vpn_close(int error)
{
    if(error && !vpn.error)vpn.error=error;
    if(vpn.phase>=V_CLEAR || vpn.phase==V_IDLE)return;
    if(vpn.pcb && vpn.ppp_started && vpn.pcb->phase!=PPP_PHASE_DEAD) {
        /* LCP Terminate first (soft close); a dead transport skips it. The
         * link_disconnect callback continues with CCRQ/StopCCRQ. */
        if(ppp_close(vpn.pcb,error && vpn.pcb->phase==PPP_PHASE_RUNNING ? 1 : 0)==ERR_INPROGRESS)return;
        if(vpn.phase<V_CLEAR && vpn.pcb->phase==PPP_PHASE_DEAD)clear_call();
        return;
    }
    clear_call();
}
static void start_ppp(void)
{
    vpn.gre=raw_new(GRE_PROTOCOL);
    if(!vpn.gre) {vpn_close(-ENOMEM);return;}
    raw_recv(vpn.gre,gre_input,NULL);
    vpn.pcb=ppp_new(&vpn.interface,&callbacks,NULL,ppp_status,NULL);
    if(!vpn.pcb) {vpn_close(-ENOMEM);return;}
    ppp_pcb *p=vpn.pcb;
    ciuki_ppp_seed(vpn.entropy,sizeof(vpn.entropy));erase(vpn.entropy,sizeof(vpn.entropy));
    uint32_t f=vpn.status.flags;
    ppp_set_auth(p,(f&CIUKI_DUN_ENCRYPT_DATA) ? PPPAUTHTYPE_MSCHAP|PPPAUTHTYPE_MSCHAP_V2 : (f&CIUKI_DUN_ENCRYPTED_PASSWORD) ? PPPAUTHTYPE_CHAP|PPPAUTHTYPE_MSCHAP|PPPAUTHTYPE_MSCHAP_V2 : PPPAUTHTYPE_ANY,vpn.status.user,vpn.status.password);
    if(f&CIUKI_DUN_ENCRYPT_DATA)ppp_set_mppe(p,PPP_MPPE_ENABLE|PPP_MPPE_ALLOW_STATEFUL);
    ppp_set_mppc(p,(f&CIUKI_DUN_COMPRESS) ? 1 : 0);
    /* Server-assigned name servers (the Windows 98 default). */
    ppp_set_usepeerdns(p,1);
    for(unsigned i=0;i<DNS_MAX_SERVERS;i++)vpn.previous_dns[i]=*dns_getserver((u8_t)i);
    vpn.dns_active=true;
    /* No HDLC framing, ACCM or field compression inside the tunnel. */
    ppp_set_neg_pcomp(p,0);ppp_set_neg_accomp(p,0);ppp_set_neg_asyncmap(p,0);
    p->lcp_wantoptions.neg_mru=1;p->lcp_wantoptions.mru=VPN_MTU;p->lcp_allowoptions.mru=VPN_MTU;
    p->settings.fsm_timeout_time=2;p->settings.fsm_max_term_transmits=2;
    p->settings.lcp_echo_interval=30;p->settings.lcp_echo_fails=4;
    vpn.phase=V_PPP;vpn.deadline=cu_now()+PPP_TIMEOUT;set_state(CIUKI_DUN_NEGOTIATING);
    vpn.ppp_started=true;
    if(ppp_connect(p,0)!=ERR_OK)vpn_close(-EIO);
}
static int result_error(unsigned result)
{
    switch(result) {
    case 3:return -ECONNREFUSED;   /* no carrier */
    case 4:return -EBUSY;
    case 5:return -ENETDOWN;       /* no dial tone */
    case 6:return -ETIMEDOUT;
    case 7:return -EACCES;         /* do not accept */
    default:return -ECONNREFUSED;
    }
}
static void message(const uint8_t *m,unsigned length)
{
    unsigned type=get16(m+8);
    vpn.last_control=cu_now();vpn.echo_pending=false;
    switch(type) {
    case SCCRP:
        if(vpn.phase!=V_SCCRQ || length!=156)return;
        if(m[14]!=1 || get16(m+12)!=0x0100) {vpn_close(m[14]==5 ? -EPROTONOSUPPORT : m[14]==4 ? -EACCES : -ECONNREFUSED);return;}
        {
            uint8_t o[168]={0};
            vpn.call_id=(uint16_t)(LWIP_RAND()|1u);vpn.serial++;
            put16(o+12,vpn.call_id);put16(o+14,vpn.serial);put32(o+16,300);put32(o+20,100000000u);
            put32(o+24,3);put32(o+28,3);put16(o+32,RX_WINDOW);put16(o+34,0);
            if(control_send(OCRQ,o,sizeof(o))!=ERR_OK) {vpn_close(-EIO);return;}
            vpn.phase=V_OCRQ;vpn.deadline=cu_now()+CONTROL_TIMEOUT;
        }
        return;
    case OCRP:
        if(vpn.phase!=V_OCRQ || length!=32 || get16(m+14)!=vpn.call_id)return;
        if(m[16]!=1) {vpn_close(result_error(m[16]));return;}
        vpn.peer_call_id=(uint16_t)get16(m+12);vpn.peer_window=(uint16_t)get16(m+24);vpn.ppd=(uint16_t)get16(m+26);
        {unsigned limit=vpn.peer_window<TX_SLOTS ? vpn.peer_window : TX_SLOTS;vpn.window=limit/2 ? limit/2 : 1;}
        vpn.rtt=vpn.ppd ? (uint32_t)vpn.ppd*100u : 500u;vpn.dev=vpn.rtt/2;recompute_ato();
        start_ppp();return;
    case ECHORQ:
        if(length!=16)return;
        {uint8_t r[20]={0};memcpy(r+12,m+12,4);r[16]=1;if(control_send(ECHORP,r,sizeof(r))!=ERR_OK)vpn_close(-EIO);}
        return;
    case ECHORP:
        if(length!=20)return;
        return;
    case SLI:
        return;  /* SLI: ACCM is meaningless inside GRE; any Call ID */
    case WEN:
        return;  /* error counters only */
    case CDN:
        if(length!=148 || vpn.phase<V_PPP || get16(m+12)!=vpn.peer_call_id)return;
        /* The server cleared the call (or answered our CCRQ): carrier is
         * gone for PPP, the control connection stops next. */
        if(vpn.phase<V_CLEAR && !vpn.error)vpn.error=-ECONNRESET;
        vpn.phase=V_CLEAR;
        if(vpn.pcb && vpn.pcb->phase!=PPP_PHASE_DEAD)(void)ppp_close(vpn.pcb,1);
        stop_control();return;
    case STOPCCRQ:
        if(length!=16)return;
        {uint8_t r[16]={0};r[12]=1;(void)control_send(STOPCCRP,r,sizeof(r));}
        if(!vpn.error && vpn.phase<V_CLEAR)vpn.error=-ECONNRESET;
        if(vpn.pcb && vpn.pcb->phase!=PPP_PHASE_DEAD) {vpn.phase=V_STOP;(void)ppp_close(vpn.pcb,1);}
        finish();return;
    case STOPCCRP:
        if(length!=16 || vpn.phase!=V_STOP)return;
        finish();return;
    default:
        /* Unknown, unexpected or out-of-phase messages are ignored. */
        return;
    }
}
static err_t control_recv(void *arg,struct tcp_pcb *pcb,struct pbuf *p,err_t error)
{
    (void)arg;
    vpn.receiving=pcb;vpn.aborted=false;
    if(!p || error!=ERR_OK) {
        if(p)pbuf_free(p);
        if(vpn.control==pcb) {
            control_detach();
            if(vpn.phase<V_CLEAR)vpn_close(-ECONNRESET);
            else finish();
        }
        vpn.receiving=NULL;return vpn.aborted ? ERR_ABRT : ERR_OK;
    }
    if(vpn.control!=pcb) {pbuf_free(p);vpn.receiving=NULL;return ERR_OK;}
    tcp_recved(pcb,p->tot_len);
    unsigned offset=0;
    while(offset<p->tot_len && vpn.control==pcb) {
        unsigned room=sizeof(vpn.in)-vpn.in_used,take=p->tot_len-offset;if(take>room)take=room;
        pbuf_copy_partial(p,vpn.in+vpn.in_used,(u16_t)take,(u16_t)offset);offset+=take;vpn.in_used+=take;
        while(vpn.in_used>=2) {
            unsigned length=get16(vpn.in);
            if(length<12 || length>sizeof(vpn.in)) {pbuf_free(p);vpn_close(-EPROTO);vpn.receiving=NULL;return vpn.aborted ? ERR_ABRT : ERR_OK;}
            if(vpn.in_used<length)break;
            if(vpn.in_used>=12 && (get16(vpn.in+2)!=1 || get32(vpn.in+4)!=PPTP_COOKIE)) {pbuf_free(p);vpn_close(-EPROTO);vpn.receiving=NULL;return vpn.aborted ? ERR_ABRT : ERR_OK;}
            uint8_t m[MSG_MAX];memcpy(m,vpn.in,length);
            memmove(vpn.in,vpn.in+length,vpn.in_used-length);vpn.in_used-=length;
            message(m,length);
            if(vpn.control!=pcb)break;
        }
    }
    pbuf_free(p);vpn.receiving=NULL;return vpn.aborted ? ERR_ABRT : ERR_OK;
}
static void control_error(void *arg,err_t error)
{
    (void)arg;(void)error;
    vpn.control=NULL;   /* lwIP already freed the PCB */
    if(vpn.phase<V_CLEAR)vpn_close(-ECONNRESET);else finish();
}
static err_t control_connected(void *arg,struct tcp_pcb *pcb,err_t error)
{
    (void)arg;
    if(vpn.control!=pcb || vpn.phase!=V_TCP)return ERR_OK;
    if(error!=ERR_OK) {vpn_close(-ECONNREFUSED);return ERR_OK;}
    uint8_t m[156]={0};
    put16(m+12,0x0100);put32(m+16,1);put32(m+20,1);put16(m+24,0);put16(m+26,0x0100);
    memcpy(m+92,"CiukiOS",7);
    if(control_send(SCCRQ,m,sizeof(m))!=ERR_OK) {vpn_close(-EIO);return ERR_OK;}
    vpn.phase=V_SCCRQ;vpn.deadline=cu_now()+CONTROL_TIMEOUT;vpn.last_control=cu_now();
    return ERR_OK;
}
static void connect_server(void)
{
    vpn.lower=ip4_route(&vpn.server);
    if(!vpn.lower || vpn.lower==&vpn.interface) {vpn.lower=NULL;vpn_close(-ENETUNREACH);return;}
    vpn.control=tcp_new();
    if(!vpn.control) {vpn_close(-ENOMEM);return;}
    tcp_arg(vpn.control,NULL);tcp_err(vpn.control,control_error);tcp_recv(vpn.control,control_recv);
    tcp_bind_netif(vpn.control,vpn.lower);   /* never through the tunnel itself */
    ip_addr_t target;ip_addr_copy_from_ip4(target,vpn.server);
    vpn.phase=V_TCP;vpn.deadline=cu_now()+CONTROL_TIMEOUT;
    if(tcp_connect(vpn.control,&target,PPTP_PORT,control_connected)!=ERR_OK) {
        struct tcp_pcb *c=vpn.control;vpn.control=NULL;tcp_abort(c);vpn_close(-ENETUNREACH);
    }
}
static void resolved(const char *name,const ip_addr_t *address,void *arg)
{
    (void)name;
    if(!vpn.active || vpn.phase!=V_RESOLVE || (uint32_t)(uintptr_t)arg!=vpn.status.generation)return;
    if(!address || !IP_IS_V4(address) || ip4_addr_isany(ip_2_ip4(address))) {vpn_close(-EHOSTUNREACH);return;}
    ip4_addr_copy(vpn.server,*ip_2_ip4(address));connect_server();
}
static void begin(void)
{
    vpn.phase=V_RESOLVE;vpn.deadline=cu_now()+CONTROL_TIMEOUT;
    sys_timeout(TICK_MS,tick,NULL);
    if(ip4addr_aton(vpn.status.phone,&vpn.server)) {connect_server();return;}
    ip_addr_t address;
    err_t e=dns_gethostbyname(vpn.status.phone,&address,resolved,(void *)(uintptr_t)vpn.status.generation);
    if(e==ERR_OK)resolved(vpn.status.phone,&address,(void *)(uintptr_t)vpn.status.generation);
    else if(e!=ERR_INPROGRESS)vpn_close(-EHOSTUNREACH);
}
static void reap(void *unused)
{
    (void)unused;vpn.reaping=false;
    if(vpn.phase!=V_DONE)return;
    if(vpn.pcb) {
        if(vpn.pcb->phase!=PPP_PHASE_DEAD) {(void)ppp_close(vpn.pcb,1);vpn.reaping=true;sys_timeout(TICK_MS,reap,NULL);return;}
        if(ppp_free(vpn.pcb)!=ERR_OK) {vpn.reaping=true;sys_timeout(TICK_MS,reap,NULL);return;}
        vpn.pcb=NULL;
    }
    if(vpn.gre) {raw_remove(vpn.gre);vpn.gre=NULL;}
    control_detach();restore();sys_untimeout(tick,NULL);
    if(vpn.lower_lost_pending) {sys_untimeout(lower_lost,NULL);vpn.lower_lost_pending=false;}
    vpn.lower=vpn.previous=NULL;vpn.ppp_started=false;
    erase(vpn.entropy,sizeof(vpn.entropy));erase(vpn.status.password,sizeof(vpn.status.password));
    erase(vpn.in,sizeof(vpn.in));vpn.in_used=0;
    sys_prot_t f=sys_arch_protect();
    vpn.status.error=vpn.error;vpn.status.state=vpn.error ? CIUKI_DUN_FAILED : CIUKI_DUN_OFFLINE;
    sys_arch_unprotect(f);
    security_subject_put(vpn.subject);vpn.subject=NULL;
    vpn.phase=V_IDLE;__atomic_store_n(&vpn.active,false,__ATOMIC_RELEASE);cu_changed();
}
static void tick(void *unused)
{
    (void)unused;
    if(!vpn.active || vpn.phase==V_IDLE || vpn.phase==V_DONE)return;
    uint64_t now=cu_now();
    if(vpn.lower && vpn.phase>=V_TCP && vpn.phase<V_CLEAR && !lower_up())lower_gone();
    if(!security_subject_live(vpn.subject) && vpn.phase<V_CLEAR)vpn_close(0);
    else if(vpn.phase<=V_OCRQ && now>vpn.deadline)vpn_close(-ETIMEDOUT);
    else if(vpn.phase==V_PPP && now>vpn.deadline)vpn_close(-ETIMEDOUT);
    else if(vpn.phase==V_CLEAR && now>vpn.deadline)stop_control();
    else if(vpn.phase==V_STOP && now>vpn.deadline)finish();
    if(vpn.phase>=V_OCRQ && vpn.phase<=V_UP) {
        if(!vpn.echo_pending && now-vpn.last_control>=ECHO_IDLE) {
            uint8_t m[16]={0};put32(m+12,++vpn.echo_id);
            if(control_send(ECHORQ,m,sizeof(m))==ERR_OK) {vpn.echo_pending=true;vpn.echo_sent=now;}
        } else if(vpn.echo_pending && now-vpn.echo_sent>=ECHO_IDLE)vpn_close(-ETIMEDOUT);
    }
    if(vpn.phase==V_UP && vpn.status.idle_seconds && now-vpn.activity>1000ull*vpn.status.idle_seconds)vpn_close(0);
    if(vpn.phase>=V_PPP && vpn.phase<=V_CLEAR) {
        /* 4.4: acknowledgment timeout halves the window; nothing is resent. */
        if(vpn.tx_next!=vpn.tx_base && now-vpn.tx_time[vpn.tx_base%TX_SLOTS]>vpn.ato) {
            vpn.window=(vpn.window+1)/2;if(!vpn.window)vpn.window=1;
            vpn.window_acked=0;vpn.tx_base=vpn.tx_next;
            vpn.rtt=vpn.rtt*2>20000 ? 20000 : vpn.rtt*2;recompute_ato();
        }
        if(vpn.rx_unacked && now>=vpn.ack_due)(void)gre_send(NULL,NULL,0);
    }
    if(vpn.phase!=V_IDLE && vpn.phase!=V_DONE)sys_timeout(TICK_MS,tick,NULL);
}

/* ---- Syscall 90 operations, serialized on tcpip_thread. */
struct request {unsigned op;struct ciuki_dialup *r;struct security_subject *subject;int error;};
static bool host_valid(const char *s)
{
    unsigned n=0;
    for(;s[n];n++)if(!((s[n]>='a' && s[n]<='z') || (s[n]>='A' && s[n]<='Z') || (s[n]>='0' && s[n]<='9') || s[n]=='.' || s[n]=='-'))return false;
    return n>0 && s[0]!='.' && s[0]!='-';
}
static void control_core(void *arg)
{
    struct request *q=arg;struct ciuki_dialup *r=q->r;
    const struct ciuki_credential *c=security_subject_credential(q->subject);
    if(!c || !c->session_id || !security_subject_live(q->subject)) {q->error=-EACCES;return;}
    const struct ciuki_credential *owner=security_subject_credential(vpn.subject);
    if(vpn.active && (!owner || owner->uid!=c->uid || owner->session_id!=c->session_id)) {q->error=-EACCES;return;}
    if(q->op!=CIUKI_DUN_GET && r->generation!=vpn.status.generation) {q->error=-EAGAIN;return;}
    if(q->op==CIUKI_DUN_CONNECT) {
        const uint32_t allowed=CIUKI_DUN_VPN|CIUKI_DUN_ENCRYPTED_PASSWORD|CIUKI_DUN_ENCRYPT_DATA|CIUKI_DUN_DEFAULT_ROUTE|CIUKI_DUN_COMPRESS;
        if(vpn.active) {q->error=-EBUSY;return;}
        if(!(r->flags&CIUKI_DUN_VPN) || (r->flags&~allowed) || r->idle_seconds>86400 ||
            !memchr(r->phone,0,sizeof(r->phone)) || !memchr(r->user,0,sizeof(r->user)) || !memchr(r->password,0,sizeof(r->password)) ||
            !host_valid(r->phone)) {q->error=-EINVAL;return;}
        int e=entropy_get(vpn.entropy,sizeof(vpn.entropy));
        if(!e)e=security_subject_get(q->subject);
        if(e) {erase(vpn.entropy,sizeof(vpn.entropy));q->error=e;return;}
        uint32_t generation=vpn.status.generation+1;
        vpn.status=*r;vpn.status.generation=generation ? generation : 1;vpn.status.state=CIUKI_DUN_DIALING;
        vpn.status.port=vpn.status.baud=0;
        vpn.status.address=vpn.status.peer=0;vpn.status.error=0;vpn.status.received=vpn.status.transmitted=0;
        vpn.status.dns[0]=vpn.status.dns[1]=0;
        vpn.error=0;vpn.dropped=0;vpn.in_used=0;vpn.tx_next=vpn.tx_base=0;vpn.rx_any=vpn.rx_unacked=false;vpn.rx_last=0;
        vpn.window=1;vpn.window_acked=0;vpn.echo_pending=false;vpn.echo_id=0;vpn.call_id=vpn.peer_call_id=0;
        vpn.lower_gone=vpn.aborted=false;vpn.receiving=NULL;
        if(!vpn.watching) {netif_add_ext_callback(&lower_watch,lower_changed);vpn.watching=true;}
        memset(vpn.tx_time,0,sizeof(vpn.tx_time));vpn.last_control=vpn.activity=cu_now();
        vpn.subject=q->subject;vpn.owner_uid=c->uid;vpn.owner_session=c->session_id;
        __atomic_store_n(&vpn.active,true,__ATOMIC_RELEASE);
        begin();
    } else if(q->op==CIUKI_DUN_DISCONNECT && vpn.active)vpn_close(0);
    sys_prot_t f=sys_arch_protect();
    if(!vpn.active && (vpn.owner_uid!=c->uid || vpn.owner_session!=c->session_id))
        *r=(struct ciuki_dialup){.version=1,.size=sizeof(*r),.generation=vpn.status.generation,.flags=CIUKI_DUN_VPN};
    else {*r=vpn.status;r->flags|=CIUKI_DUN_VPN;}
    sys_arch_unprotect(f);
}
int net_pptp_init(void)
{
    if(vpn.ready)return 0;
    vpn.status=(struct ciuki_dialup){.version=1,.size=sizeof(vpn.status),.generation=1,.flags=CIUKI_DUN_VPN};
    vpn.ready=true;return 0;
}
int net_pptp_dns_owned(void) {return vpn.dns_active;}
int net_pptp_busy(void) {return __atomic_load_n(&vpn.active,__ATOMIC_ACQUIRE) ? -EBUSY : 0;}
int net_pptp_control(unsigned op,struct ciuki_dialup *r,struct security_subject *subject)
{
    if(!vpn.ready)return -ENETDOWN;
    if(op<CIUKI_DUN_GET || op>CIUKI_DUN_DISCONNECT || r->version!=1 || r->size!=sizeof(*r))return -EINVAL;
    struct request q={op,r,subject,0};
    if(tcpip_callback_wait(control_core,&q)!=ERR_OK)q.error=-ENOMEM;
    erase(r->password,sizeof(r->password));
    return q.error;
}
