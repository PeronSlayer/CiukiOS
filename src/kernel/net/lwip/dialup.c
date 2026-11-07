/* Windows 98 DUN: one session-owned COM lease, modem then upstream lwIP PPP.
 * No serial I/O, blocking or user pointers on tcpip_thread. The copied TX ring
 * copies whole escaped chunks; congestion drops a frame and resynchronizes.
 * Research: docs/validation/fx-bc-cp.md. SPDX-License-Identifier: GPL-2.0-only */
#include "dialup.h"
#include <string.h>
#include <ciuki/com.h>
#include <ciuki/security.h>
#include <ciuki/entropy.h>
#include "lwip/tcpip.h"
#include "lwip/dns.h"
#include "netif/ppp/pppapi.h"
#include "netif/ppp/pppos.h"
#define TX_BYTES 8192u
static struct {
    sys_mutex_t control;
    sys_sem_t wake;
    sys_thread_t worker;
    struct ciuki_dialup status;
    struct security_subject *subject;
    ppp_pcb *pcb;
    struct netif interface;
    struct netif *previous_route;
    netif_output_fn ip_output;
    ip_addr_t previous_dns[DNS_MAX_SERVERS];
    uint32_t lease,owner_uid,owner_session;
    uint8_t entropy[32];
    uint8_t tx[TX_BYTES];
    unsigned head,used;
    bool ready,active,cancel,terminal,route,dns_active;
    uint64_t activity;
} dun;
static void erase(void *v,unsigned n) {volatile uint8_t *p=v;while(n--)*p++=0;}
static bool live(void)
{ return !__atomic_load_n(&dun.cancel,__ATOMIC_ACQUIRE) && security_subject_live(dun.subject); }
static u32_t output(ppp_pcb *pcb,const void *bytes,u32_t n,void *context)
{
    const u8_t *data=bytes;
    (void)pcb;(void)context;
    sys_prot_t f=sys_arch_protect();
    if(n>TX_BYTES-dun.used) {sys_arch_unprotect(f);return 0;}
    for(unsigned i=0;i<n;i++)dun.tx[(dun.head+dun.used+i)%TX_BYTES]=data[i];
    dun.used+=n;sys_arch_unprotect(f);sys_sem_signal(&dun.wake);return n;
}
static void status_changed(ppp_pcb *pcb,int error,void *context)
{
    (void)context;
    if(error==PPPERR_NONE) {
        if(dun.status.flags&CIUKI_DUN_DEFAULT_ROUTE) {
            dun.previous_route=netif_default;ppp_set_default(pcb);dun.route=true;
        }
        dun.dns_active=true;
        sys_prot_t f=sys_arch_protect();
        dun.status.address=ip4_addr_get_u32(netif_ip4_addr(pcb->netif));
        dun.status.peer=ip4_addr_get_u32(netif_ip4_gw(pcb->netif));
        for(unsigned i=0;i<2;i++)dun.status.dns[i]=ip4_addr_get_u32(ip_2_ip4(dns_getserver((u8_t)i)));
        dun.status.state=CIUKI_DUN_CONNECTED;dun.status.error=0;dun.activity=cu_now();
        sys_arch_unprotect(f);
    } else {
        if(dun.route && netif_default==pcb->netif)netif_set_default(dun.previous_route);
        dun.route=false;
        dun.dns_active=false;
        extern int net_stack_restore_dns(void) __attribute__((weak));
        if(!net_stack_restore_dns || !net_stack_restore_dns())for(unsigned i=0;i<DNS_MAX_SERVERS;i++)dns_setserver((u8_t)i,&dun.previous_dns[i]);
        extern void ciuki_sockets_address_lost(uint32_t) __attribute__((weak));
        if(dun.status.address && ciuki_sockets_address_lost)ciuki_sockets_address_lost(dun.status.address);
        sys_prot_t f=sys_arch_protect();
        if(error!=PPPERR_USER)dun.status.error=error==PPPERR_AUTHFAIL ? -EACCES : -ENETDOWN;
        dun.status.address=dun.status.peer=0;dun.status.dns[0]=dun.status.dns[1]=0;
        dun.terminal=true;sys_arch_unprotect(f);
    }
    sys_sem_signal(&dun.wake);
}
int ciuki_dun_input(struct netif *interface)
{
    if(interface==&dun.interface) {sys_prot_t f=sys_arch_protect();dun.activity=cu_now();sys_arch_unprotect(f);}return 0;
}
static err_t observed_ip_output(struct netif *n,struct pbuf *p,const ip4_addr_t *target)
{
    err_t e=(dun.ip_output)(n,p,target); /* VJ pulls in lwip/ip.h: not the ip_output() macro */if(!e) {sys_prot_t f=sys_arch_protect();dun.activity=cu_now();sys_arch_unprotect(f);}return e;
}
static void configure(void *unused)
{
    (void)unused;
    ciuki_ppp_seed(dun.entropy,sizeof(dun.entropy));erase(dun.entropy,sizeof(dun.entropy));
    for(unsigned i=0;i<DNS_MAX_SERVERS;i++)dun.previous_dns[i]=*dns_getserver((u8_t)i);
    dun.dns_active=true; /* IPCP owns DNS while Ethernet lease state still updates. */
    ppp_set_auth(dun.pcb,(dun.status.flags&CIUKI_DUN_ENCRYPT_DATA) ? PPPAUTHTYPE_MSCHAP | PPPAUTHTYPE_MSCHAP_V2 : (dun.status.flags&CIUKI_DUN_ENCRYPTED_PASSWORD) ? PPPAUTHTYPE_CHAP | PPPAUTHTYPE_MSCHAP | PPPAUTHTYPE_MSCHAP_V2 : PPPAUTHTYPE_ANY,dun.status.user,dun.status.password);
    ppp_set_usepeerdns(dun.pcb,1);
    dun.ip_output=dun.interface.output;dun.interface.output=observed_ip_output;
    if(dun.status.flags&CIUKI_DUN_ENCRYPT_DATA)ppp_set_mppe(dun.pcb,PPP_MPPE_ENABLE | PPP_MPPE_ALLOW_STATEFUL);
}
static int serial_write(const uint8_t *bytes,unsigned n,uint64_t deadline)
{
    unsigned at=0;
    while(at<n && live() && cu_now()<deadline) {
        int e=com_transfer(dun.status.port,dun.lease,(void *)(bytes+at),n-at,true);
        if(e<0 && e!=-EAGAIN)return e;
        if(e>0)at+=(unsigned)e;else cu_sleep(5);
    }
    return at==n ? 0 : live() ? -ETIMEDOUT : -ECANCELED;
}
static int command(const char *text,bool connect)
{
    int e=serial_write((const void *)text,(unsigned)strlen(text),cu_now()+2000);if(e)return e;
    char line[96];unsigned at=0;uint64_t end=cu_now()+(connect ? 60000 : 3000);
    while(live() && cu_now()<end) {
        /* One byte at a time preserves PPP data following CONNECT in a batch. */
        uint8_t byte;int n=com_transfer(dun.status.port,dun.lease,&byte,1,false);
        if(n<0 && n!=-EAGAIN)return n;
        if(n<=0) {cu_sleep(5);continue;}
        if(byte=='\r' || byte=='\n') {
            line[at]=0;
            if(connect && !strncmp(line,"CONNECT",7) && (!line[7] || line[7]==' '))return 0;
            if(!connect && !strcmp(line,"OK"))return 0;
            if(!strcmp(line,"BUSY"))return -EBUSY;
            if(!strcmp(line,"NO CARRIER") || !strcmp(line,"NO DIALTONE") || !strcmp(line,"NO DIAL TONE") || !strcmp(line,"ERROR"))return -ENETDOWN;
            at=0;
        } else if(at<sizeof(line)-1)line[at++]=(char)byte;
        else return -EPROTO;
    }
    return live() ? -ETIMEDOUT : -ECANCELED;
}
static int start(void)
{
    int e=entropy_get(dun.entropy,sizeof(dun.entropy));if(e)return e;
    e=com_lease_open(dun.status.port,CIUKI_COM_OWNER_NATIVE,0x505050u,&dun.lease,NULL);if(e)return e;
    struct ciuki_com_line line={.version=1,.size=sizeof(line),.baud=dun.status.baud,.data_bits=8,.stop_bits=1,.rx_trigger=1};
    e=com_control(dun.status.port,dun.lease,COM_SET_LINE,&line,sizeof(line),true);
    struct ciuki_com_modem modem={.version=1,.size=sizeof(modem),.outputs=CIUKI_COM_DTR|CIUKI_COM_RTS|CIUKI_COM_RTS_CTS};
    if(!e)e=com_control(dun.status.port,dun.lease,COM_SET_MODEM,&modem,sizeof(modem),true);
    if(!e && !(dun.status.flags&CIUKI_DUN_DIRECT)) {
        e=command("ATE0V1\r",false);
        char dial[72];unsigned at=0;memcpy(dial,"ATDT",4);at=4;
        for(const char *p=dun.status.phone;*p;p++)dial[at++]=*p;
        dial[at++]='\r';dial[at]=0;if(!e)e=command(dial,true);
    }
    if(e)return e;
    dun.pcb=pppapi_pppos_create(&dun.interface,output,status_changed,NULL);
    if(!dun.pcb)return -ENOMEM;
    e=tcpip_callback_wait(configure,NULL);if(e)return -ENOMEM;
    sys_prot_t f=sys_arch_protect();dun.status.state=CIUKI_DUN_NEGOTIATING;sys_arch_unprotect(f);
    return pppapi_connect(dun.pcb,0)==ERR_OK ? 0 : -EIO;
}
static void run(void *unused)
{
    (void)unused;
    for(;;) {
        sys_arch_sem_wait(&dun.wake,0);
        sys_prot_t f=sys_arch_protect();bool active=dun.active;sys_arch_unprotect(f);
        if(!active)continue;
        int error=start();uint64_t end=cu_now()+45000;
        while(!error && live()) {
            f=sys_arch_protect();bool terminal=dun.terminal;unsigned n=dun.used;
            unsigned head=dun.head;uint32_t state=dun.status.state;uint64_t activity=dun.activity;sys_arch_unprotect(f);
            if(terminal)break;
            if(state!=CIUKI_DUN_CONNECTED && cu_now()>end) {error=-ETIMEDOUT;break;}
            if(state==CIUKI_DUN_CONNECTED && dun.status.idle_seconds && cu_now()-activity>1000ull*dun.status.idle_seconds)break;
            if(n) {
                if(n>TX_BYTES-head)n=TX_BYTES-head;
                int sent=com_transfer(dun.status.port,dun.lease,dun.tx+head,n,true);
                if(sent<0 && sent!=-EAGAIN) {error=sent;break;}
                if(sent>0) {f=sys_arch_protect();dun.head=(head+(unsigned)sent)%TX_BYTES;dun.used-=(unsigned)sent;dun.status.transmitted+=(unsigned)sent;sys_arch_unprotect(f);}
            }
            uint8_t input[256];int got=com_transfer(dun.status.port,dun.lease,input,sizeof(input),false);
            if(got<0 && got!=-EAGAIN) {error=got;break;}
            if(got>0) {
                if(pppos_input_tcpip(dun.pcb,input,got)!=ERR_OK) {error=-ENOBUFS;break;}
                f=sys_arch_protect();dun.status.received+=(unsigned)got;sys_arch_unprotect(f);
            }
            struct ciuki_com_status s={.version=1,.size=sizeof(s)};
            error=com_control(dun.status.port,dun.lease,COM_GET_STATUS,&s,sizeof(s),false);
            if(!error && (s.errors || (!(dun.status.flags&CIUKI_DUN_DIRECT) && !(s.modem&0x80))))error=-EIO;
            if(!error)sys_arch_sem_wait(&dun.wake,5);
        }
        if(dun.pcb) {
            pppapi_close(dun.pcb,error ? 1 : 0);
            /* Close during negotiation is asynchronous in lwIP. Keep the
             * PCB, COM lease and buffers alive through its bounded LCP
             * termination timers; freeing a live FSM would retain timers
             * into the next phonebook connection. */
            while(pppapi_free(dun.pcb)!=ERR_OK) {
                f=sys_arch_protect();unsigned n=dun.used,head=dun.head;sys_arch_unprotect(f);
                if(n) {if(n>TX_BYTES-head)n=TX_BYTES-head;int sent=com_transfer(dun.status.port,dun.lease,dun.tx+head,n,true);
                    if(sent>0) {f=sys_arch_protect();dun.head=(head+(unsigned)sent)%TX_BYTES;dun.used-=(unsigned)sent;sys_arch_unprotect(f);}}
                uint8_t input[256];int got=com_transfer(dun.status.port,dun.lease,input,sizeof(input),false);
                if(got>0)(void)pppos_input_tcpip(dun.pcb,input,got);
                cu_sleep(10);
            }
            dun.pcb=NULL;
        }
        if(dun.lease) {
            struct ciuki_com_modem m={.version=1,.size=sizeof(m)};
            (void)com_control(dun.status.port,dun.lease,COM_SET_MODEM,&m,sizeof(m),true);
            com_close(dun.status.port,dun.lease);dun.lease=0;
        }
        /* Release the credential only after the worker and core stop using it. */
        sys_mutex_lock(&dun.control);
        if(error)dun.status.error=error;
        dun.status.state=dun.status.error ? CIUKI_DUN_FAILED : CIUKI_DUN_OFFLINE;
        dun.status.address=dun.status.peer=0;dun.status.dns[0]=dun.status.dns[1]=0;
        erase(dun.entropy,sizeof(dun.entropy));erase(dun.status.password,sizeof(dun.status.password));erase(dun.tx,sizeof(dun.tx));
        security_subject_put(dun.subject);dun.subject=NULL;
        f=sys_arch_protect();__atomic_store_n(&dun.active,false,__ATOMIC_RELEASE);sys_arch_unprotect(f);
        sys_mutex_unlock(&dun.control);
    }
}
int net_dialup_init(void)
{
    if(dun.ready)return 0;
    if(sys_mutex_new(&dun.control)!=ERR_OK)return -ENOMEM;
    if(sys_sem_new(&dun.wake,0)!=ERR_OK) {sys_mutex_free(&dun.control);return -ENOMEM;}
    dun.status=(struct ciuki_dialup){.version=1,.size=sizeof(dun.status),.generation=1};
    dun.ready=true;return 0;
}
int net_dialup_dns_owned(void) {return dun.dns_active;}
int net_dialup_busy(void) {return __atomic_load_n(&dun.active,__ATOMIC_ACQUIRE) ? -EBUSY : 0;}
int net_dialup_control(unsigned op,struct ciuki_dialup *r,struct security_subject *subject)
{
    if(!dun.ready)return -ENETDOWN;
    if(op<CIUKI_DUN_GET || op>CIUKI_DUN_DISCONNECT || r->version!=1 || r->size!=sizeof(*r))return -EINVAL;
    const struct ciuki_credential *c=security_subject_credential(subject);
    if(!c || !c->session_id || !security_subject_live(subject))return -EACCES;
    sys_mutex_lock(&dun.control);int e=0;
    const struct ciuki_credential *owner=security_subject_credential(dun.subject);
    if(dun.active && (!owner || owner->uid!=c->uid || owner->session_id!=c->session_id))e=-EACCES;
    else if(op!=CIUKI_DUN_GET && r->generation!=dun.status.generation)e=-EAGAIN;
    else if(op==CIUKI_DUN_CONNECT) {
        if(dun.active)e=-EBUSY;
        else if(r->port>=CIUKI_COM_MAX || !r->baud || r->baud>115200 || r->flags&~15u || r->idle_seconds>86400 ||
            !memchr(r->phone,0,sizeof(r->phone)) || !memchr(r->user,0,sizeof(r->user)) || !memchr(r->password,0,sizeof(r->password)))e=-EINVAL;
        else {
            for(const char *p=r->phone;*p;p++)if(!strchr("0123456789*#,+WwTtPp()- ",*p))e=-EINVAL;
            if(!(r->flags&CIUKI_DUN_DIRECT) && !r->phone[0])e=-EINVAL;
            if(!e)e=security_subject_get(subject);
            if(!e) {
                if(!dun.worker)dun.worker=sys_thread_new("dialup",run,NULL,32768,0);
                if(!dun.worker) {security_subject_put(subject);e=-ENOMEM;}
                else {
                    sys_prot_t f=sys_arch_protect();uint32_t gen=dun.status.generation+1;
                    dun.status=*r;dun.status.generation=gen ? gen : 1;dun.status.state=CIUKI_DUN_DIALING;
                    dun.status.address=dun.status.peer=dun.status.error=dun.status.received=dun.status.transmitted=0;
                    dun.status.dns[0]=dun.status.dns[1]=0;dun.head=dun.used=0;
                    dun.cancel=dun.terminal=false;dun.owner_uid=c->uid;dun.owner_session=c->session_id;dun.subject=subject;__atomic_store_n(&dun.active,true,__ATOMIC_RELEASE);
                    sys_arch_unprotect(f);sys_sem_signal(&dun.wake);
                }
            }
        }
    } else if(op==CIUKI_DUN_DISCONNECT) {__atomic_store_n(&dun.cancel,true,__ATOMIC_RELEASE);sys_sem_signal(&dun.wake);}
    if(!e) {sys_prot_t f=sys_arch_protect();
        if(!dun.active && (dun.owner_uid!=c->uid || dun.owner_session!=c->session_id))
            *r=(struct ciuki_dialup){.version=1,.size=sizeof(*r),.generation=dun.status.generation};
        else *r=dun.status;
        sys_arch_unprotect(f);
    }
    erase(r->password,sizeof(r->password));sys_mutex_unlock(&dun.control);return e;
}
