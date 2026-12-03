/* ND9 adapter: all frame input is copied/validated by channel.c before the
 * common network worker sees it. SPDX-License-Identifier: GPL-2.0-only */
#include "netif.h"
#include "execution.h"
#include <ciuki/kernel.h>
#include <ciuki/task.h>
static struct ndis_native *native(struct netif *d) { return d->driver_context; }
static bool match(const struct pci_func *p) { (void)p;return false; /* explicit installation only */ }
static bool idle(struct netif *d) { return native(d)->host.idle_proved; }
static int init(struct netif *d) { return native(d)->miniport.state==NDIS_MP_RUNNING?0:-19; }
static int stop(struct netif *d)
{
    struct ndis_native *n=native(d);
    if(n->host.orderly && n->host.state==NDIS_HOST_FENCING) return ndis_native_stop(n,"miniport-halted");
    ndis_native_poll(n);
    if(!ndis_host_live(&n->host)) return -5;
    if(n->fullmac) {
        int halted=ndis_native_fullmac_halt(n);
        if(halted<=0) return halted<0?-EIO:-EAGAIN;
    } else
    if(n->miniport.state==NDIS_MP_RUNNING) {
        /* fx-ndis round 32 (teams): the members' adapters halt first; the
         * driver unloads after its last adapter. */
        if(!ndis_native_members_halted(n)) return -EAGAIN;
        if(!ndis_mp_halt(&n->miniport)) return -EAGAIN;
        return -EAGAIN;
    }
    if(n->miniport.state!=NDIS_MP_STOPPED) return -EAGAIN;
    /* fx-ndis round 25: the driver unloads after its halt (unload handler,
     * export drivers' DllUnload), each routine bounded; a hang is a fault. */
    int unloaded=ndis_native_unload(n,ndis_execution_now());
    if(unloaded==-EAGAIN) return -EAGAIN;
    if(unloaded) return -5;
    /* Halt alone is no idle proof. The independent stop and PCI fence run
     * before user mappings or tasks can be reaped. Pins remain boot-owned. */
    return ndis_native_stop(n,"miniport-halted");
}
/* fx-ndis round 32 (agent H): the miniport feeding the channel (the first
 * adapter, or the IM's virtual miniport above a team, which keeps running
 * while the team's first adapter is disabled alone). */
static const struct ndis_miniport *feeding(struct ndis_native *n)
{ const struct ndis_miniport *m=n->upper.live?ndis_upper_netif(&n->upper):0;return m?m:&n->miniport; }
static int transmit(struct netif *d,const uint8_t *frame,unsigned length)
{
    struct ndis_native *n=native(d);uint32_t token;
    if(!ndis_host_live(&n->host) || feeding(n)->state!=NDIS_MP_RUNNING) return -19;
    unsigned slot=n->channel.tx_published%NDIS_RING_SLOTS;
    int result=ndis_channel_send(&n->channel,frame,length,&token);
    if(result<=0) return result? -5:-EAGAIN;
    n->net_token[slot]=token;n->net_length[slot]=length<60?60:length;return 0;
}
void ndis_netif_tx_done(struct ndis_native *n,uint32_t token,int status)
{
    if(!n || !n->netif) return;
    for(unsigned i=0;i<NDIS_RING_SLOTS;i++) if(n->net_token[i]==token) {
        n->net_token[i]=0;
        if(status) n->netif->stats.tx_errors++;
        else { n->netif->stats.tx_completed++;n->netif->stats.tx_bytes+=n->net_length[i]; }
        return;
    }
}
static int receive(struct netif *d,uint8_t *frame)
{
    struct ndis_native *n=native(d);ndis_native_poll(n);
    if(!ndis_host_live(&n->host)) return -5;
    unsigned length=0;int result=ndis_channel_receive(&n->channel,frame,&length);
    if(result<0) { ndis_mp_fault(&n->miniport,"ndis-ring-validation");return -5; }
    return result?(int)length:0;
}
/* fx-ndis round 30: the miniport feeding the netif: an IM instance's
 * virtual miniport once one runs above the adapter, else the adapter. */
static struct ndis_miniport *fed(struct netif *d)
{ struct ndis_native *n=native(d);struct ndis_miniport *m=ndis_upper_netif(&n->upper);return m?m:&n->miniport; }
static enum net_link link_state(struct netif *d) { return fed(d)->carrier?NET_LINK_UP:NET_LINK_DOWN; }
static void mac(struct netif *d,uint8_t address[6]) { memcpy(address,fed(d)->address,6); }
static bool interrupt(struct netif *d) { (void)d;return false; /* native host IRQ chain is sole owner */ }
static void irq_enable(struct netif *d,bool enabled) { (void)d;(void)enabled; /* native dispatcher owns rearm */ }
static int promiscuous(struct netif *d,bool enabled) { (void)d;(void)enabled;return -ENOSYS; }
const struct netif_driver net_ndis={"ndis",match,0,0,0,idle,init,init,stop,transmit,receive,link_state,mac,interrupt,irq_enable,promiscuous};
static void fault(struct netif *d,const char *why) { ndis_mp_fault(&native(d)->miniport,why); }
static bool power_ready(struct netif *d) { return ndis_mp_power_ready(&native(d)->miniport); }
static int power_change(struct netif *d, bool suspend)
{
    struct ndis_native *n = native(d);
    uint64_t end = deadline_after_ms(2000);
    int e;
    do {
        ndis_native_poll(n);
        e = ndis_mp_power(&n->miniport, suspend);
        if (e != -EAGAIN) return e;
        task_sleep_ms(1);
    } while (!deadline_passed(end));
    return -ETIMEDOUT;
}
static int power_suspend(struct netif *d) { return power_change(d, true); }
static int power_resume(struct netif *d) { return power_change(d, false); }
int ndis_netif_publish(struct ndis_native *n)
{
    if(!n || n->miniport.medium || !n->bringup_passed || !ndis_host_live(&n->host) || n->netif || n->miniport.state!=NDIS_MP_RUNNING ||
       !n->hardware || (n->nonpci?n->hardware!=&n->isa_hardware:n->hardware!=ndis_hardware_resources(n->host.image,&n->pci))) return 0;
    if(n->nonpci) {
        char instance[96];ksnprintf(instance,sizeof(instance),"%s\\%s",n->isa_id.device_id,n->isa_id.instance);
        n->netif=netif_publish_external_isa(instance,n->pci.irq_line,&net_ndis,n,n->miniport.address,n->host.generation,n->miniport.carrier,fault);
    } else n->netif=netif_publish_external(&n->pci,&net_ndis,n,n->miniport.address,n->host.generation,n->miniport.carrier,fault);
    if (n->netif) {
        n->netif->power_ready = power_ready;
        n->netif->power_suspend = power_suspend;
        n->netif->power_resume = power_resume;
    }
    return n->netif!=0;
}
