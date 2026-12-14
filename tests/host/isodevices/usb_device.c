#define CIUKI_ISO_USB_HANDLER
#include "../usb/latency_test.c"
#include "device_fixture.h"
static void shared_usb_raise(void) {m.regs[0]|=1u<<16;}
static bool shared_usb_pending(void) {return (m.regs[0]>>16)&1;}
static void shared_usb_context(bool irq) {if(!irq)assert(!irq_masked && m.host.irq_attached);}
static void shared_usb_service(void) {}
static void shared_usb_finish(void) {for(unsigned i=0;i<m.host.device_count;i++)usb_detach(&m.host.devices[i],"fixture_end");}
const struct iso_device *iso_usb_setup(void)
{
    setup(false,false);route_ready=true;assert(!attach() && m.host.irq_attached && installed_irq_handler);
    static struct iso_device result;
    result=(struct iso_device){installed_irq_handler,m.host.owner,shared_usb_raise,shared_usb_pending,shared_usb_context,shared_usb_service,shared_usb_finish};
    return &result;
}
extern void isodevices_ps2_probe_absent(void);
static unsigned topology;
void iso_topology_begin(unsigned kind)
{
    assert(kind<7);topology=kind;setup(kind==2 || kind==4 || kind==6,false);
    if(kind==0 || kind>=3)isodevices_ps2_start();
    else isodevices_ps2_probe_absent();
    if(kind) {
        if(kind==5)m.reset_stuck=true;
        if(kind==6)m.ownership_stuck=true;
        int e=attach();if(kind>=5)assert(e<0 && m.host.quarantined);else {assert(!e);model_step();}
    }
    struct input_event e;while(input_read(&e)) {}
}
void iso_topology_end(void)
{
    shared_usb_finish();if(topology==0 || topology>=3)isodevices_ps2_stop();
    struct input_event e;while(input_read(&e)) {}
}
const struct usb_host *iso_topology_usb(void) {return topology?&m.host:NULL;}
void iso_topology_ps2(struct i8042_stats *out) {i8042_snapshot(out);}
void iso_topology_devices(struct input_devices *out) {input_devices_snapshot(out);}
bool iso_topology_read(struct input_event *out) {return input_read(out);}
void iso_topology_key(bool usb,bool down)
{
    if(usb) {m.dev[0].report[2]=down?0x28:0;m.dev[0].report_len=8;model_step();}
    else {if(!down)isodevices_ps2_byte(false,0xf0,m.now);isodevices_ps2_byte(false,0x5a,m.now);}
}
void iso_topology_mouse(bool usb)
{
    if(usb) {m.dev[1].report[1]=3;m.dev[1].report_len=4;model_step();}
    else {isodevices_ps2_byte(true,8,m.now);isodevices_ps2_byte(true,3,m.now);isodevices_ps2_byte(true,0,m.now);}
}

void iso_topology_stats(struct input_stats *out) {input_snapshot(out);}
