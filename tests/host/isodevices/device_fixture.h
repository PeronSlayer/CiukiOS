/* Test fixture ABI, never a kernel/public SDK header. */
#ifndef ISO_DEVICE_FIXTURE_H
#define ISO_DEVICE_FIXTURE_H
#include <ciuki/kernel.h>
#include <ciuki/registry.h>
#include <ciuki/input.h>
#include <ciuki/i8042.h>
#include <ciuki/usb.h>
#include <ciuki/audio_backend.h>
#include <ciuki/net.h>
struct iso_device {
    irq_chain_handler_t handler;
    const char *owner;
    void (*raise)(void);
    bool (*pending)(void);
    void (*irq_context)(bool);
    void (*service)(void);
    void (*finish)(void);
};
/* Test-only platform bridge: the USB controller owns its real IRQ lease and
 * callback in the shared fixture's production registry, from attach to fault. */
struct iso_irq_services {
    int (*claim)(enum res_type,uint32_t,uint32_t,const char *,bool);
    const struct resource *(*get)(unsigned);
    int (*activate)(int,gen_t);
    bool (*valid)(int,gen_t);
    int (*quarantine)(int,gen_t);
    int (*add)(unsigned,irq_chain_handler_t,const char *);
    int (*remove)(unsigned,irq_chain_handler_t,const char *);
};
void iso_usb_bind_irq(const struct iso_irq_services *);
void iso_usb_fault(unsigned);
void iso_usb_fault_check(unsigned);
void iso_disk_read(void (*)(void));
const struct iso_device *iso_audio_setup(unsigned);
const struct iso_device *iso_net_setup(const struct pci_func *);
const struct iso_device *iso_usb_setup(void);
const struct iso_device *iso_disk_setup(void);
void iso_net_route_with(bool (*)(const struct pci_func *));
void iso_net_begin(unsigned);
void iso_net_end(void);
void iso_audio_end(void);
void iso_topology_stats(struct input_stats *);
void iso_audio_state(struct audio_state *);
const struct netif *iso_net_state(void);
void iso_topology_begin(unsigned);
void iso_topology_end(void);
const struct usb_host *iso_topology_usb(void);
void iso_topology_ps2(struct i8042_stats *);
void iso_topology_devices(struct input_devices *);
bool iso_topology_read(struct input_event *);
void iso_topology_key(bool,bool);
void iso_topology_mouse(bool);
void iso_topology_pointer(bool,int,int,bool);
void iso_detect_snapshot(struct ciuki_devices_info *);
void iso_detect_virtualbox_snapshot(struct ciuki_devices_info *, unsigned);
#endif
