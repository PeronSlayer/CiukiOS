/* One exclusive serial PPP link in the existing native lwIP stack.
 * Core thread owns every PPP/netif/ring operation. COM leases own authority.
 * No allocation, wait or device I/O in the serialized output callback.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "lwip/tcpip.h"
#include "lwip/netif.h"
#include "lwip/dns.h"
#include "netif/ppp/ppp.h"
#include "netif/ppp/pppos.h"
#include <ciuki/kernel.h>
#include <ciuki/net_stack.h>
#include <ciuki/net_ppp.h>
#define PPP_RING 16384u
struct ppp_link {
    struct netif interface;
    struct netif *previous;
    ppp_pcb *pcb;
    const void *owner;
    struct ciuki_ppp_config config;
    struct ciuki_ppp_status status;
    uint32_t saved_dns[2];
    uint8_t outgoing[PPP_RING];
    unsigned head,count;
    uint64_t started;
    bool closing,close_started,restored;
    int forced_error;
};
static struct ppp_link link;
static uint32_t next_token;
static const void *active_owner;
static struct tcpip_callback_msg *cleanup_message;
static void wakeup(void *arg) { (void)arg;net_ppp_maintenance(); }
extern void ciuki_sockets_address_lost(uint32_t);
static void erase(void *memory,size_t bytes)
{ volatile uint8_t *p=memory;while (bytes--) *p++=0; }
static int ppp_error(int error)
{
    switch (error) {
    case PPPERR_NONE:return 0;
    case PPPERR_USER:return -ECANCELED;
    case PPPERR_AUTHFAIL:return -EACCES;
    case PPPERR_PEERDEAD:case PPPERR_CONNECTTIME:case PPPERR_IDLETIMEOUT:return -ETIMEDOUT;
    case PPPERR_ALLOC:return -ENOMEM;
    case PPPERR_CONNECT:return -ECONNRESET;
    case PPPERR_PARAM:return -EINVAL;
    default:return -EIO;
    }
}
static u32_t output(ppp_pcb *pcb,const void *memory,u32_t bytes,void *arg)
{
    (void)pcb;struct ppp_link *s=arg;const uint8_t *data=memory;
    if (!s->owner || bytes>PPP_RING-s->count) { if (s->status.dropped!=UINT32_MAX) s->status.dropped++;return 0; }
    for (unsigned i=0;i<bytes;i++) s->outgoing[(s->head+s->count+i)%PPP_RING]=data[i];
    s->count+=bytes;s->status.transmitted+=bytes;return bytes;
}
static void restore(struct ppp_link *s)
{
    if (s->restored) return;s->restored=true;
    if (s->status.address) ciuki_sockets_address_lost(s->status.address);
    /* Saved Ethernet interfaces are static for this boot, but still check
     * current membership before using a saved default pointer. Reconfigured
     * ports restore their current addresses and current acquired DNS. */
    struct netif *previous=NULL;
    for (struct netif *n=netif_list;n;n=n->next) if (n==s->previous) previous=n;
    if (netif_default==&s->interface) netif_set_default(previous);
    const uint32_t zero[2]={0,0};
    net_stack_ppp_dns_restore(netif_default,netif_default?s->saved_dns:zero);
    s->status.address=s->status.peer=0;s->status.dns[0]=s->status.dns[1]=0;
}
static void status_changed(ppp_pcb *pcb,int error,void *arg)
{
    struct ppp_link *s=arg;(void)pcb;
    if (!error) {
        s->status.state=CIUKI_PPP_CONNECTED;s->status.error=0;
        s->status.address=ip4_addr_get_u32(netif_ip4_addr(&s->interface));
        s->status.peer=ip4_addr_get_u32(netif_ip4_gw(&s->interface));
        if (s->config.flags&CIUKI_PPP_DEFAULT_ROUTE) netif_set_default(&s->interface);
        if (!(s->config.flags&CIUKI_PPP_PEER_DNS) && s->config.dns[0])
            for (unsigned i=0;i<2;i++) { ip_addr_t address;ip_addr_set_ip4_u32_val(address,s->config.dns[i]);dns_setserver((u8_t)i,&address); }
        for (unsigned i=0;i<2;i++) s->status.dns[i]=ip4_addr_get_u32(ip_2_ip4(dns_getserver((u8_t)i)));
        cu_changed();return;
    }
    s->status.error=s->forced_error?s->forced_error:ppp_error(error);
    s->status.state=s->closing && !s->forced_error?CIUKI_PPP_IDLE:CIUKI_PPP_FAILED;
    restore(s);cu_changed();
}
static void phase_changed(ppp_pcb *pcb,u8_t phase,void *arg)
{ (void)pcb;struct ppp_link *s=arg;s->status.phase=phase;cu_changed(); }
int net_ppp_init(void)
{
    if (cleanup_message) return 0;
    cleanup_message=tcpip_callbackmsg_new(wakeup,NULL);return cleanup_message?0:-ENOMEM;
}
void net_ppp_maintenance(void)
{
    if (!link.pcb) return;
    /* Only this core mutates link fields. Final COM release changes the
     * atomic mirror; consume it here, between completed core operations. */
    if (link.owner && __atomic_load_n(&active_owner,__ATOMIC_ACQUIRE)!=link.owner) { link.owner=NULL;link.closing=true; }
    bool close=link.closing;
    if (!close && link.status.state==CIUKI_PPP_CONNECTING && cu_now()-link.started>=90000) {
        link.forced_error=-ETIMEDOUT;close=true;link.closing=true;
    }
    if (close && !link.close_started) {
        link.close_started=true;link.status.state=CIUKI_PPP_CLOSING;(void)ppp_close(link.pcb,0);
    }
    /* Never free from the phase/status callbacks: their caller still uses
     * pcb. Core-alive runs only between completed core messages/timeouts. */
    if (link.pcb && link.pcb->phase==PPP_PHASE_DEAD &&
        (link.close_started || link.status.state==CIUKI_PPP_FAILED)) {
        restore(&link);if (ppp_free(link.pcb)==ERR_OK) {
            link.pcb=NULL;link.head=link.count=0;erase(link.config.password,sizeof(link.config.password));
            erase(link.config.username,sizeof(link.config.username));cu_changed();
        }
    }
}
void net_ppp_detach(const void *owner)
{
    const void *expected=owner;
    bool ours=__atomic_compare_exchange_n(&active_owner,&expected,NULL,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    /* Full mailbox means an active core: its alive hook consumes the atomic
     * detach before the next dispatch. Otherwise wake the sleeping core. */
    if (ours && cleanup_message) (void)tcpip_callbackmsg_trycallback(cleanup_message);
}
static bool terminated(const char *s,unsigned bytes)
{
    for (unsigned i=0;i<bytes;i++) { if (!s[i]) return true;if ((uint8_t)s[i]<32 || s[i]==127) return false; }
    return false;
}
static bool address_valid(uint32_t address)
{ unsigned first=lwip_ntohl(address)>>24;return !address || (first && first<224); }
struct ppp_request { const void *owner;unsigned operation,bytes;void *record;int error; };
static void control_core(void *arg)
{
    struct ppp_request *r=arg;net_ppp_maintenance();
    if (r->operation==COM_PPP_START) {
        struct ciuki_ppp_config *q=r->record;
        if (r->bytes!=sizeof(*q) || q->version!=CIUKI_PPP_VERSION || q->size!=sizeof(*q) || q->token ||
            (q->flags&~7u) || (q->authentication&~15u) || q->reserved[0] || q->reserved[1] ||
            !terminated(q->username,sizeof(q->username)) || !terminated(q->password,sizeof(q->password)) ||
            !address_valid(q->address) || !address_valid(q->dns[0]) || !address_valid(q->dns[1])) { r->error=-EINVAL;return; }
        if (link.pcb) { r->error=-EBUSY;return; }
        if (next_token==UINT32_MAX) { r->error=-EOVERFLOW;return; }
        memset(&link,0,sizeof(link));link.owner=r->owner;link.config=*q;
        __atomic_store_n(&active_owner,r->owner,__ATOMIC_RELEASE);
        link.status=(struct ciuki_ppp_status){.version=CIUKI_PPP_VERSION,.size=sizeof(link.status),.token=++next_token,.state=CIUKI_PPP_CONNECTING};
        link.previous=netif_default;
        for (unsigned i=0;i<2;i++) link.saved_dns[i]=ip4_addr_get_u32(ip_2_ip4(dns_getserver((u8_t)i)));
        link.pcb=pppos_create(&link.interface,output,status_changed,&link);
        if (!link.pcb) { link.owner=NULL;__atomic_store_n(&active_owner,NULL,__ATOMIC_RELEASE);erase(&link.config,sizeof(link.config));r->error=-ENOMEM;return; }
        ppp_set_notify_phase_callback(link.pcb,phase_changed);
        ppp_set_auth(link.pcb,(u8_t)q->authentication,link.config.username,link.config.password);
        ppp_set_usepeerdns(link.pcb,!!(q->flags&CIUKI_PPP_PEER_DNS));
        if (q->address) { ip4_addr_t address={q->address};ppp_set_ipcp_ouraddr(link.pcb,&address); }
        if (!(q->flags&CIUKI_PPP_VJ)) { link.pcb->ipcp_wantoptions.neg_vj=0;link.pcb->ipcp_allowoptions.neg_vj=0; }
        link.pcb->settings.fsm_timeout_time=1;link.pcb->settings.fsm_max_term_transmits=2;
        link.pcb->settings.lcp_echo_interval=10;link.pcb->settings.lcp_echo_fails=3;
        link.started=cu_now();err_t e=ppp_connect(link.pcb,0);
        if (e!=ERR_OK) { (void)ppp_free(link.pcb);link.pcb=NULL;link.owner=NULL;__atomic_store_n(&active_owner,NULL,__ATOMIC_RELEASE);erase(&link.config,sizeof(link.config));r->error=-EIO;return; }
        q->token=link.status.token;return;
    }
    uint32_t token=r->bytes>=12?((const uint32_t *)r->record)[2]:0;
    bool ours=link.owner==r->owner && __atomic_load_n(&active_owner,__ATOMIC_ACQUIRE)==r->owner;
    if (!ours || !token || token!=link.status.token) { r->error=-EINVAL;return; }
    if (r->operation==COM_PPP_STATUS || r->operation==COM_PPP_STOP) {
        struct ciuki_ppp_status *q=r->record;
        if (r->bytes!=sizeof(*q) || q->version!=CIUKI_PPP_VERSION || q->size!=sizeof(*q) || q->reserved) { r->error=-EINVAL;return; }
        if (r->operation==COM_PPP_STOP && link.pcb) { link.closing=true;net_ppp_maintenance(); }
        *q=link.status;return;
    }
    if (r->operation==COM_PPP_INPUT || r->operation==COM_PPP_OUTPUT) {
        struct ciuki_ppp_data *q=r->record;
        if (r->bytes!=sizeof(*q) || q->version!=CIUKI_PPP_VERSION || q->size!=sizeof(*q) || !q->length || q->length>CIUKI_PPP_CHUNK) { r->error=-EINVAL;return; }
        if (!link.pcb) { r->error=-ENOTCONN;return; }
        if (r->operation==COM_PPP_INPUT) { link.status.received+=q->length;pppos_input(link.pcb,q->data,(int)q->length); }
        else {
            unsigned n=q->length<link.count?q->length:link.count;
            for (unsigned i=0;i<n;i++) q->data[i]=link.outgoing[(link.head+i)%PPP_RING];
            link.head=(link.head+n)%PPP_RING;link.count-=n;q->length=n;
        }
        return;
    }
    r->error=-ENOTTY;
}
int net_ppp_control(const void *owner,unsigned operation,void *record,unsigned bytes)
{
    if (!owner || !record || !cleanup_message) return -ENETDOWN;
    struct ppp_request request={owner,operation,bytes,record,0};
    err_t e=tcpip_callback_wait(control_core,&request);return e==ERR_OK?request.error:-ENOMEM;
}

/* Freestanding helpers used only by the pinned PPP source's bounded
 * MS-CHAP failure message and user-name parsing. */
long ciuki_lwip_strtol(const char *text,char **end,int base)
{
    const char *p=text;long result=0;bool negative=false;
    while (*p==' ' || *p=='\t' || *p=='\r' || *p=='\n') p++;
    if (*p=='-' || *p=='+') negative=*p++=='-';
    const char *digits=p;
    if (base!=10) { if (end) *end=(char *)text;return 0; }
    while (*p>='0' && *p<='9') { unsigned n=(unsigned)(*p++-'0');if (result>(2147483647L-(long)n)/10) result=2147483647L;else result=result*10+n; }
    if (end) *end=(char *)(p==digits?text:p);return negative?-result:result;
}
char *ciuki_lwip_strstr(const char *text,const char *needle)
{
    size_t bytes=strlen(needle);if (!bytes) return (char *)text;
    for (;*text;text++) if (!strncmp(text,needle,bytes)) return (char *)text;
    return NULL;
}
char *ciuki_lwip_strrchr(const char *text,int value)
{ const char *last=NULL;do { if ((uint8_t)*text==(uint8_t)value) last=text; }while (*text++);return (char *)last; }
