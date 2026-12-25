/* Production inventory fed by live driver snapshots from the hardware
 * fixtures. No ciuki_device_record is authored by this fixture. */
#define main inventory_fixture_main
#include "../devices_test.c"
#undef main
#include "device_fixture.h"
void iso_detect_snapshot(struct ciuki_devices_info *out)
{
    nres=npci=0;inventory_truncated=false;fake_loader=false;
    iso_topology_ps2(&input_state);
    driver_state=(struct drivers_state){.initialized=true,.input_error=input_state.active?0:-ENODEV};
    iso_audio_state(&audio);
    const struct netif *n=iso_net_state();nic_count=n?1:0;if(n)nic_context=*n;
    const struct usb_host *h=iso_topology_usb();usb_hosts=h?1:0;if(h)usb_context=*h;
    framebuffer.present=true;framebuffer.width=640;framebuffer.height=480;framebuffer.bpp=32;
    const struct pci_func *rows[]={audio.backend_pci.vendor?&audio.backend_pci:NULL,n?&n->pci:NULL,h?&h->pci:NULL};
    uint32_t sizes[PCI_BAR_SLOTS]={0},barflags[PCI_BAR_SLOTS]={0};
    for(unsigned i=0;i<3;i++)if(rows[i])assert(registry_pci_add(rows[i],sizes,barflags)>=0);
    devices_snapshot(out);
}

void iso_detect_virtualbox_snapshot(struct ciuki_devices_info *out, unsigned link)
{
    virtualbox_inventory(out, link);
}
