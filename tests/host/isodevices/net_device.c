#define CIUKI_ISO_ROUTER
#include "../net/net_test.c"
#include "device_fixture.h"
static struct model shared_net;
static void net_raise(void) {uint8_t frame[60]={0};memcpy(frame,devices[0]->address,6);frame[12]=8;model_receive(&shared_net,frame,sizeof(frame),false);}
static bool net_pending(void) {return model_get(shared_net.reg+0x3e,2)!=0;}
static void net_context(bool irq) {host_flags=irq?0:0x200;}
static void net_service_fixture(void) {netif_poll(devices[0]);}
static void net_finish_fixture(void) {CHECK(!netif_stop(devices[0]) && !page_count);device_count=0;}
static const struct iso_device net_fixture={irq_handler,"net-030",net_raise,net_pending,net_context,net_service_fixture,net_finish_fixture};
const struct iso_device *iso_net_setup(const struct pci_func *routed_pci)
{
    reset_netifs();model_setup(&shared_net,devices[0],M_RTL);
    if(routed_pci)functions[1]=*routed_pci;
    if(iso_route_delegate)g_boot.flags=0;
    CHECK(!model_attach(&shared_net,devices[0]) && devices[0]->irq_attached);
    device_count=1;
    /* The real callback's owner comes from netif_attach, not the test label. */
    static struct iso_device result;result=net_fixture;result.owner=devices[0]->owner;
    return &result;
}
const struct netif *iso_net_state(void) {return net_get(0);}

void iso_net_begin(unsigned state)
{
    if(!state) {(void)iso_net_setup(NULL);return;}
    reset_netifs();model_setup(&shared_net,devices[0],M_RTL);device_count=0;
    if(state==2) {shared_net.reset_stuck=true;CHECK(model_attach(&shared_net,devices[0])<0);device_count=1;CHECK(devices[0]->quarantined);}
}
void iso_net_end(void) {if(device_count && !devices[0]->quarantined)net_finish_fixture();device_count=0;}

void iso_net_route_with(bool (*query)(const struct pci_func *)) {iso_route_delegate=query;}
