/* Production identity snapshots at maximum inventory, with IRQ/hash and
 * scheduling witnesses. SPDX-License-Identifier: GPL-2.0-only */
#define main joystick_baseline_main
#define usb_get baseline_usb_get
#define kpreempt_point baseline_preempt_point
#include "joystick_test.c"
#undef main
#undef usb_get
#undef kpreempt_point
#include <ciuki/sha256.h>
unsigned joystick_irq_entries;
unsigned joystick_irq_work,joystick_irq_maximum;
static struct usb_host hosts[USB_HOST_MAX];
static struct usb_hid_reports inventory[CIUKI_HID_DEVICES];
static unsigned hashes, points, capability_reads;
static bool replace_at_point;
const struct usb_host *usb_get(unsigned index)
{
    /* Conservative software model: 10 us entry/exit/game-port work,
     * 20 us USB lookup/scalar copy, 2 us per bounded topology iteration.
     * Physical maxima must still be measured on the supported machines. */
    if(joystick_irq_depth)joystick_irq_work+=20000;
    return index<USB_HOST_MAX ? &hosts[index] : 0;
}
void joystick_identity_model_link(void)
{ CHECK(joystick_irq_depth==1);joystick_irq_work+=2000; }
void kpreempt_point(void)
{
    CHECK(!joystick_irq_depth); points++;
    if (replace_at_point) { inventory[0].caps.generation++; replace_at_point=false; }
}
void __real_sha256(const void *,size_t,uint8_t[32]);
void __wrap_sha256(const void *bytes,size_t length,uint8_t out[32])
{
    CHECK(!joystick_irq_depth && length<=48); hashes++;
    __real_sha256(bytes,length,out);
}
int __real_usb_hid_query(uint32_t,void *);
int __wrap_usb_hid_query(uint32_t command,void *record)
{
    CHECK(!joystick_irq_depth); capability_reads++;
    return __real_usb_hid_query(command,record);
}
static struct ciuki_joystick_identity request_identity(void)
{
    return (struct ciuki_joystick_identity){.version=1,
        .size=sizeof(struct ciuki_joystick_identity),.device=1,.generation=1};
}
int main(void)
{
    setvbuf(stdout,0,_IONBF,0);
    for(unsigned i=0;i<CIUKI_HID_DEVICES;i++) {
        unsigned host=i/(USB_DEVICE_MAX*USB_HID_MAX);
        unsigned slot=(i/USB_HID_MAX)%USB_DEVICE_MAX,interface=i%USB_HID_MAX;
        struct usb_device *d=&hosts[host].devices[slot];
        d->vendor=(uint16_t)(1+i/USB_HID_MAX);d->product=2;
        d->serial_valid=true;d->serial_advertised=true;
        d->hid[interface].interface=interface;d->hid[interface].reports=&inventory[i];
        inventory[i].caps=(struct ciuki_hid_caps){.device=i+1,.generation=1,
            .attached=1,.classes=CIUKI_HID_JOYSTICK};
    }
    struct ciuki_joystick_identity q=request_identity();
    CHECK(!joystick_identity_query(&q) && q.flags==CIUKI_JOY_IDENTITY_UNIQUE);
    CHECK(hashes==CIUKI_HID_DEVICES && points==CIUKI_JOYSTICK_LAST-1);
    CHECK(joystick_irq_entries==CIUKI_JOYSTICK_LAST+1 && !capability_reads);
    /* Every slot has its own exclusion, independent of inventory size. */
    CHECK(!joystick_irq_depth);
    hosts[3].devices[15].vendor=hosts[0].devices[0].vendor;
    hosts[3].devices[15].hid[3].interface=0;
    q=request_identity();
    CHECK(!joystick_identity_query(&q) && q.flags==CIUKI_JOY_IDENTITY_AMBIGUOUS);
    /* Replacement at a safe point invalidates the target; no partial output. */
    q=request_identity();struct ciuki_joystick_identity original=q;
    replace_at_point=true;
    CHECK(joystick_identity_query(&q)==-ENODEV && !memcmp(&q,&original,sizeof(q)));
    inventory[0].caps.generation=1;
    /* Worst valid topology and malformed parent cycles terminate under the
     * same 16-link bound. Hashing happens only after restoring interrupts. */
    struct usb_host *h=&hosts[0];
    for(unsigned i=0;i<USB_DEVICE_MAX;i++) {
        h->devices[i].serial_valid=false;h->devices[i].serial_advertised=false;
        h->devices[i].parent=i ? i : 0;h->devices[i].port=i%USB_PORT_MAX;
    }
    uint8_t id[32];
    CHECK(!joystick_identity(1+(USB_DEVICE_MAX-1)*USB_HID_MAX,1,id));
    h->devices[0].parent=USB_DEVICE_MAX;
    CHECK(joystick_identity(1+(USB_DEVICE_MAX-1)*USB_HID_MAX,1,id)==-EIO);
    h->devices[0].parent=USB_DEVICE_MAX+1;
    CHECK(joystick_identity(1,1,id)==-EIO);
    CHECK(!joystick_irq_depth && joystick_irq_maximum==64000);
    puts("PASS identity: 264-slot scan, 256 hashes outside IRQ exclusion, per-slot safe points, duplicate and replacement, bounded topology; IRQ model maximum=64 us (physical maximum unqualified)");
}
