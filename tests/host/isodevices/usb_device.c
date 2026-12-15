#define CIUKI_ISO_USB_HANDLER
#include "device_fixture.h"
#include "../usb/latency_test.c"
static void shared_usb_raise(void) {m.regs[0]|=1u<<16;}
static bool shared_usb_pending(void) {return (m.regs[0]>>16)&1;}
static void shared_usb_context(bool irq) {(void)irq;assert(!irq_masked);}
static void shared_usb_service(void) {usb_step(&m.host);}
static void shared_usb_finish(void) {for(unsigned i=0;i<m.host.device_count;i++)usb_detach(&m.host.devices[i],"fixture_end");}
const struct iso_device *iso_usb_setup(void)
{
    setup(false,false);route_ready=true;assert(!attach() && m.host.irq_attached && installed_irq_handler);
    static struct iso_device result;
    result=(struct iso_device){installed_irq_handler,m.host.owner,shared_usb_raise,shared_usb_pending,shared_usb_context,shared_usb_service,shared_usb_finish};
    return &result;
}
void iso_usb_bind_irq(const struct iso_irq_services *services) {shared_irq_services=services;}
void iso_usb_fault(unsigned kind)
{
    assert(kind<3 && m.host.ready && m.host.irq_attached && shared_irq_services);
    /* HCPE with healthy isolation, a stuck legacy gate, or a fatal cause
     * reasserted after every W1C. Never call quarantine from the test. */
    m.gate_stuck=kind==1;m.fatal_reassert=kind==2;
    m.regs[0]|=8u<<16;
}
void iso_usb_fault_check(unsigned kind)
{
    assert(m.host.irq_status&8);
    assert(m.host.quarantined && !m.host.ready);
    if(!kind) {
        assert(!m.host.irq_attached && !(config_read(&m,0xc0,2)&0x20bf));
        assert(!(read_reg(&m,2,2)&0x1f));
    } else assert(m.host.irq_attached); /* uncertain DMA stays pinned */
    assert(!(read_reg(&m,4,2)&15) && !(read_reg(&m,0,2)&1));
    assert(!(config_read(&m,4,2)&4));
    for(unsigned i=0;i<3;i++) {
        const struct resource *r=registry_get(m.host.claims[i]);
        assert(r && r->generation==m.host.claim_gen[i] && r->state==RS_QUARANTINED);
    }
    struct input_devices devices;input_devices_snapshot(&devices);assert(!devices.usb);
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
void iso_topology_pointer(bool usb,int dx,int dy,bool down)
{
    assert(dx>=-127 && dx<=127 && dy>=-127 && dy<=127);
    if(usb) {
        m.dev[1].report[0]=down;m.dev[1].report[1]=(uint8_t)dx;
        m.dev[1].report[2]=(uint8_t)dy;m.dev[1].report_len=4;model_step();
    } else {
        int wire_y=-dy;
        isodevices_ps2_byte(true,8u|down|(dx<0?0x10:0)|(wire_y<0?0x20:0),++m.now);
        isodevices_ps2_byte(true,(uint8_t)dx,m.now);
        isodevices_ps2_byte(true,(uint8_t)wire_y,m.now);
    }
}

void iso_topology_stats(struct input_stats *out) {input_snapshot(out);}
