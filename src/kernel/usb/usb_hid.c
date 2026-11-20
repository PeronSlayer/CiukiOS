/* USB HID attachment, keyboard transitions and mouse compatibility.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/usb.h>
#include <ciuki/force.h>
extern struct usb_force *usb_force_parse(const uint8_t *, unsigned) __attribute__((weak));
extern int usb_force_input(struct usb_hid *,const uint8_t *,unsigned) __attribute__((weak));
extern void usb_force_detach(struct usb_hid *) __attribute__((weak));
#include <ciuki/input.h>
#include <ciuki/mm.h>
#include <ciuki/hid_linux.h>
/* fx-usbhid: the Linux v6.12 HID core port (usb/hid_linux). Weak, so
 * controller fixtures without it keep the bounded CiukiOS parser. */
extern int ciuki_hid_create(struct ciuki_hid **, const struct ciuki_hid_params *) __attribute__((weak));
extern int ciuki_hid_report(struct ciuki_hid *, const uint8_t *, unsigned) __attribute__((weak));
extern void ciuki_hid_set_leds(struct ciuki_hid *, unsigned) __attribute__((weak));
extern unsigned ciuki_hid_classes(const struct ciuki_hid *) __attribute__((weak));
extern unsigned ciuki_hid_report_bytes(const struct ciuki_hid *) __attribute__((weak));
extern void ciuki_hid_destroy(struct ciuki_hid *) __attribute__((weak));
/* Weak defaults keep isolated USB controller fixtures independent of i8042. */
extern unsigned input_repeat_delay(void) __attribute__((weak));
extern unsigned input_repeat_interval(void) __attribute__((weak));
extern unsigned input_lock_leds(void) __attribute__((weak));
static uint8_t leds;
static unsigned repeat_delay_ms(void) { return input_repeat_delay ? input_repeat_delay() : INPUT_REPEAT_DELAY_MS; }
static unsigned repeat_interval_ms(void) { return input_repeat_interval ? input_repeat_interval() : INPUT_REPEAT_INTERVAL_MS; }
static void refresh_leds(void)
{
    /* USB HID uses Num, Caps, Scroll; PS/2 uses Scroll, Num, Caps. */
    if (input_lock_leds) { unsigned v = input_lock_leds(); leds = ((v >> 1) & 3) | ((v & 1) << 2); }
}
/* USB keyboard usages -> public set-1 positions, never ASCII. */
static const uint16_t keycode[0x74] = {
    [4]=0x1e,[5]=0x30,[6]=0x2e,[7]=0x20,[8]=0x12,[9]=0x21,[10]=0x22,
    [11]=0x23,[12]=0x17,[13]=0x24,[14]=0x25,[15]=0x26,[16]=0x32,
    [17]=0x31,[18]=0x18,[19]=0x19,[20]=0x10,[21]=0x13,[22]=0x1f,
    [23]=0x14,[24]=0x16,[25]=0x2f,[26]=0x11,[27]=0x2d,[28]=0x15,[29]=0x2c,
    [30]=2,[31]=3,[32]=4,[33]=5,[34]=6,[35]=7,[36]=8,[37]=9,[38]=10,[39]=11,
    [40]=0x1c,[41]=1,[42]=0x0e,[43]=0x0f,[44]=0x39,[45]=0x0c,[46]=0x0d,
    [47]=0x1a,[48]=0x1b,[49]=0x2b,[50]=0x2b,[51]=0x27,[52]=0x28,
    [53]=0x29,[54]=0x33,[55]=0x34,[56]=0x35,[57]=0x3a,
    [58]=0x3b,[59]=0x3c,[60]=0x3d,[61]=0x3e,[62]=0x3f,[63]=0x40,
    [64]=0x41,[65]=0x42,[66]=0x43,[67]=0x44,[68]=0x57,[69]=0x58,
    [70]=0x137,[71]=0x46,[72]=INPUT_KEY_PAUSE,[73]=0x152,[74]=0x147,
    [75]=0x149,[76]=0x153,[77]=0x14f,[78]=0x151,[79]=0x14d,[80]=0x14b,
    [81]=0x150,[82]=0x148,[83]=0x45,[84]=0x135,[85]=0x37,[86]=0x4a,
    [87]=0x4e,[88]=0x11c,[89]=0x4f,[90]=0x50,[91]=0x51,[92]=0x4b,
    [93]=0x4c,[94]=0x4d,[95]=0x47,[96]=0x48,[97]=0x49,[98]=0x52,
    [99]=0x53,[100]=0x56,[101]=0x15d,
};
static const uint16_t modifiers[8] = {0x1d,0x2a,0x38,0x15b,0x11d,0x36,0x138,0x15c};
static uint16_t code(unsigned usage) { return usage < ARRAY_SIZE(keycode) ? keycode[usage] : 0; }
static bool has(const uint8_t *b, uint16_t c)
{
    for (unsigned i = 2; i < 8; i++) if (code(b[i]) == c && c) return true;
    return false;
}
static bool first(const uint8_t *b, unsigned i)
{
    for (unsigned j = 2; j < i; j++) if (code(b[j]) == code(b[i])) return false;
    return true;
}
static bool trace_enabled(void)
{ return g_boot.flags & (CBI_F_VERBOSE | CBI_F_TEST_REQUEST); }
static void drop_record(struct usb_device *d, struct usb_hid *h, const char *reason,
                        unsigned len, unsigned usage)
{
    if (trace_enabled())
        klog("[input] usb drop reason=%s addr=%u interface=%u protocol=%u len=%u usage=%02x",
             reason, d->address, h->interface, h->protocol, len, usage);
}
static void key(struct usb_device *d, struct usb_hid *h, unsigned usage,
                uint16_t c, unsigned value)
{
    if (!c) return;
    input_usb_event(INPUT_KEY, c, (int32_t)value, d->generation, d->host->io.now(d->host->io.cookie));
    if (trace_enabled() && h->key_records < USB_HID_TRACE_LIMIT) {
        h->key_records++;
        klog("[input] usb key usage=%02x set1=%03x down=%u addr=%u interface=%u",
             usage, c, value, d->address, h->interface);
    }
}
static void report_record(struct usb_device *d, struct usb_hid *h,
                          const uint8_t *b, unsigned len)
{
    if (!trace_enabled() || h->report_records >= USB_HID_TRACE_LIMIT) return;
    h->report_records++;
    static const char hex[]="0123456789abcdef";
    char bytes[USB_PACKET_MAX*3]; unsigned at=0;
    for (unsigned i=0;i<len && i<USB_PACKET_MAX;i++) {
        if (i) bytes[at++]=' ';
        bytes[at++]=hex[b[i]>>4]; bytes[at++]=hex[b[i]&15];
    }
    bytes[at]=0;
    klog("[usb] hid report addr=%u len=%u bytes=%s interface=%u",
         d->address,len,bytes,h->interface);
}
static void poll_record(struct usb_device *d, struct usb_hid *h, int result)
{
    if (!(g_boot.flags & CBI_F_DIAG_VERBOSE) || (result == -USB_EAGAIN && h->poll_records >= USB_HID_TRACE_LIMIT)) return;
    if (h->poll_records < USB_HID_TRACE_LIMIT) h->poll_records++;
    const struct usb_packet_trace *t=&h->trace;
    /* This snapshot precedes LED/hub control or quarantine reusing DMA.
     * poll_frames excludes the two unlinked retirement frames. */
    klog_diag("[usb] hid poll addr=%u interface=%u ep=%u interval=%u toggle=%u maxlen=%u result=%d controller=%s root=%u parent=%u",
         d->address,h->interface,h->endpoint,h->interval,h->toggle,h->packet,result,
         d->host->owner,d->root_port+1,d->parent);
    klog_diag("[usb] hid pipe addr=%u valid=%u td=%08x token=%08x hc=%08x poll_frames=%u frames=%u elapsed_ms=%llu retire_result=%d actual=%d",
         d->address,t->valid,t->status,t->token,t->hc_status,t->poll_frames,t->frames,
         t->elapsed_ms,t->retired,t->actual);
}
/* Mouse compatibility projection of the common descriptor parser. */
static bool mouse_layout(struct usb_hid *hid, const struct hid_layout *l, bool extended_required)
{
    struct usb_mouse_report layouts[USB_MOUSE_REPORTS]={0};
    bool extended=false, wheel=false;
    for (unsigned r=0;r<l->reports;r++) {
        struct usb_mouse_report *p=&layouts[r];
        p->id=l->report[r].id; p->bits=l->report[r].bits[HID_INPUT];
        /* fx-rclick: a mouse report may fill the interrupt packet (HID 1.11
         * 5.6: reports are not limited to the boot layout; Linux hid-core
         * accepts any report the endpoint carries). The old 56/64-bit cap
         * made wider mice (16-bit axes, many buttons, wheel and pan) fall
         * back to the boot protocol and lose their wheel. usb_hid_attach
         * still checks every report against the endpoint's packet size. */
        unsigned limit=(HID_PACKET_MAX-(l->numbered ? 1u : 0u))*8u;
        if (extended_required && p->bits>limit) return false;
        for (unsigned j=0;j<l->fields;j++) {
            const struct hid_field *f=&l->field[j];
            if (f->report!=r || f->kind!=HID_INPUT || f->application!=0x10002) continue;
            if (p->bits>limit) return false;
            for (unsigned i=0;i<f->count;i++) {
                uint32_t u=hid_usage_at(l,f,i);
                struct usb_mouse_field *field=0;
                if ((u>>16)==9 && (u&65535)>=1 && (u&65535)<=32) {
                    if ((f->flags&7)!=2 || f->size!=1 || f->minimum!=0 || f->maximum!=1) return false;
                    unsigned button=u&65535;
                    if (button>p->button_count) p->button_count=button;
                    if (button<=USB_MOUSE_BUTTONS) field=&p->buttons[button-1];
                } else if (u==0x10030 || u==0x10031 || u==0x10038 || u==0xc0238) {
                    if ((f->flags&7)!=6 || f->size>16 || f->minimum>=0 || f->maximum<=0) return false;
                    field=u==0x10030 ? &p->x : u==0x10031 ? &p->y : u==0x10038 ? &p->wheel : &p->pan;
                }
                if (field) {
                    if (field->size) return false;
                    *field=(struct usb_mouse_field){.bit=f->bit+i*f->size,.size=f->size};
                }
            }
        }
        if ((p->x.size || p->y.size || p->wheel.size || p->pan.size || p->button_count) &&
            (!p->x.size || !p->y.size || !p->buttons[0].size)) return false;
        if (p->x.size && (p->wheel.size || p->button_count>3)) extended=true;
        if (p->wheel.size) wheel=true;
    }
    if (extended_required && !extended) return false;
    memcpy(hid->mouse,layouts,sizeof(layouts)); hid->mouse_reports=l->reports;
    hid->report_ids=l->numbered; hid->wheel=wheel; return true;
}
bool usb_mouse_parse(struct usb_hid *hid, const uint8_t *b, unsigned len)
{
    struct hid_layout layout;
    return hid && hid_parse(&layout,b,len) && mouse_layout(hid,&layout,true);
}
bool usb_mouse_wheel_layout(const uint8_t *b, unsigned len)
{ struct usb_hid h={0}; return usb_mouse_parse(&h,b,len) && h.wheel; }
static void descriptor_record(struct usb_device *d, struct usb_hid *h, const uint8_t *b, unsigned len)
{
    static const char hex[]="0123456789abcdef";
    /* At most sixteen bounded lines, once per attach; no disk drain. */
    for (unsigned at=0;at<len;at+=32) {
        char bytes[65]; unsigned n=len-at; if (n>32) n=32;
        for (unsigned i=0;i<n;i++) { bytes[i*2]=hex[b[at+i]>>4]; bytes[i*2+1]=hex[b[at+i]&15]; }
        bytes[n*2]=0;
        klog("[usb] hid descriptor addr=%u interface=%u vid=%04x pid=%04x len=%u offset=%u bytes=%s",
             d->address,h->interface,d->vendor,d->product,len,at,bytes);
    }
}
static int32_t mouse_value(const uint8_t *b, struct usb_mouse_field f, bool sign)
{
    uint32_t v=0;
    for (unsigned i=0;i<f.size;i++) if (b[(f.bit+i)/8]&(1u<<((f.bit+i)%8))) v|=1u<<i;
    if (sign && f.size && (v&(1u<<(f.size-1)))) return (int32_t)v-(1<<f.size);
    return (int32_t)v;
}
int usb_mouse_decode(const struct usb_hid *h, const uint8_t *b, unsigned len,
                     struct usb_mouse_input *out)
{
    if (!h || !b || !out) return -EINVAL;
    *out=(struct usb_mouse_input){0};
    if (h->report_protocol) {
        if (!len) return -USB_EPROTO;
        unsigned id=h->report_ids ? b[0] : 0, r=0;
        while (r<h->mouse_reports && h->mouse[r].id!=id) r++;
        if (r==h->mouse_reports) return 0;
        const struct usb_mouse_report *p=&h->mouse[r]; out->report=(uint8_t)r;
        if (len<(p->bits+7)/8+(h->report_ids ? 1u : 0)) return -USB_EPROTO;
        if (!p->x.size) return 0;
        const uint8_t *payload=b+(h->report_ids ? 1:0);
        for (unsigned i=0;i<USB_MOUSE_BUTTONS;i++) if (mouse_value(payload,p->buttons[i],false)) out->buttons|=1u<<i;
        out->x=mouse_value(payload,p->x,true); out->y=mouse_value(payload,p->y,true);
        out->wheel=mouse_value(payload,p->wheel,true); out->pan=mouse_value(payload,p->pan,true);
    } else {
        if (len<(h->wheel ? 4u : 3u)) return -USB_EPROTO;
        /* fx-rclick: boot protocol buttons 1-5 as Linux v6.12
         * drivers/hid/usbhid/usbmouse.c usb_mouse_irq (byte 0 bits 0-4). The
         * fourth byte stays a wheel only when the descriptor proved one: the
         * T23 receiver's legal 8-byte boot suffix carries other data there. */
        out->buttons=b[0]&31; out->x=(int8_t)b[1]; out->y=(int8_t)b[2];
        if (h->wheel) out->wheel=(int8_t)b[3];
    }
    return 1;
}
/* Only descriptor-proven LED Output reports are written; never zero unrelated
 * vendor output fields as a side effect of a keyboard LED change. */
static int report_leds(struct usb_device *d, struct usb_hid *h, uint8_t value)
{
    const struct hid_layout *l=h->reports->layout;
    for (unsigned r=0;r<l->reports;r++) {
        bool present=false, safe=!l->report[r].unsafe_output; uint8_t b[HID_PACKET_MAX]={0};
        unsigned prefix=l->numbered ? 1 : 0;
        if (prefix) b[0]=l->report[r].id;
        for (unsigned j=0;j<l->fields;j++) {
            const struct hid_field *f=&l->field[j];
            if (f->kind!=HID_OUTPUT || f->report!=r) continue;
            for (unsigned i=0;i<f->count;i++) {
                uint32_t u=hid_usage_at(l,f,i);
                if ((u>>16)!=8 || (u&65535)<1 || (u&65535)>5 || f->size!=1 ||
                    (f->flags&7)!=2 || f->minimum!=0 || f->maximum!=1) { safe=false; continue; }
                present=true;
                unsigned bit=f->bit+i;
                if ((u&65535)<=3 && (value&(1u<<((u&65535)-1)))) b[prefix+bit/8]|=1u<<(bit%8);
            }
        }
        if (!present || !safe) continue;
        unsigned length=prefix+(l->report[r].bits[HID_OUTPUT]+7)/8;
        int err=usb_control(d,0x21,9,0x200|l->report[r].id,h->interface,b,length);
        if (err!=(int)length) return err<0 ? err : -USB_EPROTO;
    }
    return 0;
}
static void discard_reports(struct usb_hid *h)
{
    struct usb_hid_reports *p=h->reports; h->reports=0;
    if (p) { kfree(p->layout); kfree(p); }
    if (h->force) { kfree(h->force); h->force=0; }
}
/* ---- fx-usbhid: the Linux HID core path -------------------------------- */
static bool modifier_code(uint16_t c)
{ for (unsigned i=0;i<8;i++) if (modifiers[i]==c) return true; return false; }
/* usbhid_set_raw_report / usbhid_get_raw_report (Linux v6.12
 * drivers/hid/usbhid/hid-core.c): report ID 0 is not sent on the wire. */
static int linux_request(void *ctx, uint8_t reportnum, uint8_t *buf, size_t len, uint8_t rtype, int reqtype)
{
    struct usb_hid *h=ctx; struct usb_device *d=h->linux_owner;
    if (!d || !len || len>USB_HID_DESCRIPTOR_MAX) return -EINVAL;
    unsigned skipped=0;
    if (reportnum==0 && buf[0]==0) { buf++; len--; skipped=1; }
    uint16_t value=(uint16_t)((unsigned)rtype<<8|reportnum);
    int r;
    if (reqtype==0x09) r=usb_control(d,0x21,9,value,h->interface,buf,(uint16_t)len);
    else if (reqtype==0x01) r=usb_control(d,0xa1,1,value,h->interface,buf,(uint16_t)len);
    else return -EINVAL;
    if (r>=0 && skipped) { if (reqtype==0x01) buf[-1]=0; r+=1; }
    return r;
}
static void linux_event(void *ctx, enum ciuki_hid_event type, unsigned code, int32_t value)
{
    struct usb_hid *h=ctx; struct usb_device *d=h->linux_owner;
    if (!d) return;
    uint64_t tick=d->host->io.now(d->host->io.cookie);
    switch (type) {
    case CIUKI_HID_EV_KEY: {
        uint16_t c=(uint16_t)code;
        key(d,h,0,c,(unsigned)value);
        if (value) {
            if (c==0x3a) leds^=2; else if (c==0x45) leds^=1; else if (c==0x46) leds^=4;
            if (c!=INPUT_KEY_PAUSE && !modifier_code(c)) { h->repeat_key=c; h->repeat_at=tick+repeat_delay_ms(); }
        } else if (h->repeat_key==c) h->repeat_key=0;
        break;
    }
    case CIUKI_HID_EV_BUTTON: input_usb_event(INPUT_BTN,(uint16_t)code,!!value,d->generation,tick); break;
    case CIUKI_HID_EV_REL:
        if (code==CIUKI_HID_REL_X) input_usb_event(INPUT_REL,INPUT_X,value,d->generation,tick);
        else if (code==CIUKI_HID_REL_Y) input_usb_event(INPUT_REL,INPUT_Y,value,d->generation,tick);
        else if (code==CIUKI_HID_REL_WHEEL) input_usb_event(INPUT_REL,INPUT_WHEEL,value,d->generation,tick);
        else if (code==CIUKI_HID_REL_HWHEEL) input_usb_event(INPUT_REL,INPUT_HWHEEL,value,d->generation,tick);
        break;
    case CIUKI_HID_EV_ABS:   /* fx-usbhid: USB tablet, x = code, y = value, 0..65535 */
        input_usb_event(INPUT_POINTER_ABS,0,(int32_t)((code&0xffffu)|((uint32_t)value&0xffffu)<<16),d->generation,tick);
        break;
    case CIUKI_HID_EV_CONSUMER:
        input_hid_event(INPUT_CONSUMER,(uint16_t)code,!!value,usb_hid_locator(d,h),d->generation,tick);
        break;
    default: break;
    }
}
/* Linux handles every HID interface the way usbhid + hid-generic do. Game
 * controllers' DirectInput capabilities, calibration, force feedback and DOS
 * game-port projection stay the CiukiOS joystick layer's (hid_input.c), which
 * keeps its own report layout: an interface that is only a game controller
 * stays there entirely; one that combines a game controller with keyboard,
 * pointer or consumer collections keeps both (LINUX_WITH_JOYSTICK): Linux
 * delivers the rest and drops its joystick events, the joystick layer
 * publishes only axes, hats and buttons (usb_hid_report). */
enum { LINUX_NONE, LINUX_ONLY, LINUX_WITH_JOYSTICK };
_Static_assert(CIUKI_HID_PARSER_SLOTS>=USB_HOST_MAX,"one HID parser slot per USB host worker");
static int linux_attach(struct usb_device *d, struct usb_hid *hid, const uint8_t *b, unsigned len, bool boot)
{
    if (!ciuki_hid_create || !ciuki_hid_report || !ciuki_hid_destroy || !ciuki_hid_classes || !ciuki_hid_report_bytes) return LINUX_NONE;
    hid->linux_owner=d;
    char name[48];
    ksnprintf(name,sizeof(name),"USB HID %04x:%04x",d->vendor,d->product);
    struct ciuki_hid_params p={.descriptor=b,.length=len,.vendor=d->vendor,.product=d->product,
        .interface=hid->interface,.boot_protocol=hid->protocol,.name=name,.ctx=hid,
        .raw_request=linux_request,.event=linux_event};
    struct ciuki_hid *h=NULL;
    int e=ciuki_hid_create(&h,&p);
    /* -ENOMEM is an allocation failure, not a device nobody listens to. */
    const char *reason=e==-ENOMEM ? "no_memory" : e ? "no_listener" : 0;
    unsigned classes=h ? ciuki_hid_classes(h) : 0;
    unsigned others=classes&(CIUKI_HID_HAS_KEYS|CIUKI_HID_HAS_POINTER|CIUKI_HID_HAS_CONSUMER|CIUKI_HID_HAS_ABSOLUTE);
    if (!reason && (classes&CIUKI_HID_HAS_JOYSTICK) && !others) reason="joystick_layer";
    /* usbhid: the interrupt IN transfer is as long as the longest input
     * report; reports longer than the endpoint's packet arrive as several
     * packets and end with a short packet (usb_hid_poll assembles them). */
    unsigned longest=h ? ciuki_hid_report_bytes(h) : 0;
    if (!reason && longest>hid->packet) {
        if (longest>KHEAP_MAX_REQUEST) reason="report_too_long";
        else if (!(hid->assembly=kzalloc(longest))) reason="no_memory";
        else { hid->assembly_cap=(uint16_t)longest; hid->assembled=0; }
    }
    if (!reason && boot && usb_control(d,0x21,11,1,hid->interface,0,0)) reason="set_protocol";
    if (reason) {
        if (h) ciuki_hid_destroy(h);
        if (hid->assembly) { kfree(hid->assembly); hid->assembly=NULL; hid->assembly_cap=0; }
        hid->linux_owner=NULL;
        klog("[usb] hid linux addr=%u interface=%u result=%d classes=%02x path=ciukios reason=%s",
             d->address,hid->interface,e,classes,reason);
        return LINUX_NONE;
    }
    hid->linux_hid=h; hid->report_protocol=true;
    hid->wheel=(classes&CIUKI_HID_HAS_WHEEL)!=0;
    klog("[usb] hid linux addr=%u interface=%u classes=%02x keys=%u pointer=%u wheel=%u hwheel=%u consumer=%u leds=%u absolute=%u joystick=%u report=%u packet=%u",
         d->address,hid->interface,classes,!!(classes&CIUKI_HID_HAS_KEYS),!!(classes&CIUKI_HID_HAS_POINTER),
         !!(classes&CIUKI_HID_HAS_WHEEL),!!(classes&CIUKI_HID_HAS_HWHEEL),!!(classes&CIUKI_HID_HAS_CONSUMER),
         !!(classes&CIUKI_HID_HAS_LEDS),!!(classes&CIUKI_HID_HAS_ABSOLUTE),!!(classes&CIUKI_HID_HAS_JOYSTICK),longest,hid->packet);
    return classes&CIUKI_HID_HAS_JOYSTICK ? LINUX_WITH_JOYSTICK : LINUX_ONLY;
}
int usb_hid_attach(struct usb_device *d, struct usb_hid *hid, unsigned report_len)
{
    if (hid->active || hid->reports || hid->force || hid->linux_hid) return -EINVAL;
    bool boot=hid->boot_capable || hid->protocol==1 || hid->protocol==2;
    int err=0;
    if (boot) { err=usb_control(d,0x21,11,0,hid->interface,0,0); if (err) return err; }
    err=usb_control(d,0x21,10,0,hid->interface,0,0);
    if (err && !(err==-USB_EPIPE && (hid->protocol==2 || !boot))) return err;
    if (report_len && report_len<=USB_HID_DESCRIPTOR_MAX && (hid->protocol!=2 || hid->packet>=4)) {
        uint8_t *b=kzalloc(USB_HID_DESCRIPTOR_MAX);
        if (!b) {
            if (!boot) return -ENOMEM;
            goto descriptor_unavailable;
        }
        err=usb_control(d,0x81,6,0x2200,hid->interface,b,report_len);
        if (err>0) descriptor_record(d,hid,b,(unsigned)err);
        int linux_mode=err==(int)report_len ? linux_attach(d,hid,b,report_len,boot) : LINUX_NONE;
        if (linux_mode==LINUX_ONLY) { kfree(b); goto linux_attached; }
        if (linux_mode==LINUX_WITH_JOYSTICK) {
            /* The game controller part of a combined interface: the joystick
             * layer's own layout, capabilities and force feedback. */
            bool kept=false;
            hid->reports=kzalloc(sizeof(*hid->reports));
            if (hid->reports && (hid->reports->layout=kzalloc(sizeof(*hid->reports->layout))) &&
                hid_parse(hid->reports->layout,b,report_len) && (hid->reports->layout->classes&CIUKI_HID_JOYSTICK) &&
                !usb_hid_describe(d,hid)) kept=true;
            if (kept && usb_force_parse) hid->force=usb_force_parse(b,report_len);
            if (!kept) discard_reports(hid);
            klog("[usb] hid linux addr=%u interface=%u joystick_layer=%u",d->address,hid->interface,kept);
            kfree(b); goto linux_attached;
        }
        bool parsed=false;
        if (err==(int)report_len) {
            if (hid->protocol==2) parsed=usb_mouse_parse(hid,b,report_len);
            else {
                hid->reports=kzalloc(sizeof(*hid->reports));
                if (!hid->reports || !(hid->reports->layout=kzalloc(sizeof(*hid->reports->layout)))) err=-ENOMEM;
                else if (hid_parse(hid->reports->layout,b,report_len)) {
                    struct hid_layout *l=hid->reports->layout;
                    parsed=!(l->classes&CIUKI_HID_MOUSE) || mouse_layout(hid,l,false);
                    if (parsed && usb_hid_describe(d,hid)) parsed=false;
                }
            }
        }
        if (parsed && hid->reports && (hid->reports->caps.classes&CIUKI_HID_JOYSTICK) && usb_force_parse)
            hid->force=usb_force_parse(b,report_len);
        kfree(b);
        bool fits=parsed;
        if (hid->reports && hid->reports->layout) {
            const struct hid_layout *l=hid->reports->layout;
            for (unsigned r=0;r<l->reports;r++)
                if ((l->report[r].bits[HID_INPUT]+7u)/8+(l->numbered ? 1u : 0)>hid->packet) fits=false;
        } else for (unsigned i=0;i<hid->mouse_reports;i++)
            if ((hid->mouse[i].bits+7)/8+(hid->report_ids ? 1u : 0)>hid->packet) fits=false;
        if (fits) {
            err=boot ? usb_control(d,0x21,11,1,hid->interface,0,0) : 0;
            if (!err) hid->report_protocol=true;
        }
        if (!hid->report_protocol) {
            discard_reports(hid);
            hid->wheel=false; hid->mouse_reports=0; hid->report_ids=false;
            if (err<0 && err!=-USB_EPIPE && !(boot && err==-ENOMEM)) return err;
        }
    }
descriptor_unavailable:
    if (!boot && !hid->report_protocol) { hid->unsupported=true; return -USB_ENOTSUP; }
    hid->leds=0xff;
    if (hid->reports) {
        err=report_leds(d,hid,leds);
        if (err) { discard_reports(hid); return err; }
        hid->leds=leds;
    } else if (hid->protocol==1) {
        uint8_t value=leds;
        err=usb_control(d,0x21,9,0x200,hid->interface,&value,1);
        if (err!=1) return err<0 ? err : -USB_EPROTO;
        hid->leds=value;
    }
    if (0) {
linux_attached:
        refresh_leds();
        if (ciuki_hid_set_leds && (ciuki_hid_classes(hid->linux_hid)&CIUKI_HID_HAS_LEDS)) ciuki_hid_set_leds(hid->linux_hid,leds);
        hid->leds=leds;
    }
    hid->active=true; hid->input_registered=true;
    usb_hid_lifecycle(d,hid,true);
    if (hid->protocol==2)
        klog("[usb] hid mouse protocol addr=%u interface=%u mode=%s reports=%u ids=%u",
             d->address,hid->interface,hid->report_protocol ? "report" : "boot",hid->mouse_reports,hid->report_ids);
    input_devices_changed(INPUT_USB,true);
    klog("[usb] hid %s attached addr=%u interface=%u wheel=%u",hid->protocol==1 ? "keyboard" : hid->protocol==2 ? "mouse" : "report",d->address,hid->interface,hid->wheel);
    return 0;
}
static uint16_t usage_code(unsigned usage)
{ return usage>=0xe0 && usage<=0xe7 ? modifiers[usage-0xe0] : code(usage); }
static void report_keys(struct usb_device *d, struct usb_hid *h, const uint8_t *before, const uint8_t *after)
{
    if (!memcmp(before,after,32)) return;
    bool was[INPUT_KEY_PAUSE+1]={0}, next[INPUT_KEY_PAUSE+1]={0};
    for (unsigned u=4;u<256;u++) {
        unsigned c=usage_code(u); if (!c) continue;
        if (before[u/8]&(1u<<(u%8))) was[c]=true;
        if (after[u/8]&(1u<<(u%8))) next[c]=true;
    }
    /* Release before press, with one translated reference per public position. */
    for (unsigned down=0;down<2;down++) for (unsigned u=4;u<256;u++) {
        unsigned c=usage_code(u);
        if (!c || was[c]==next[c] || next[c]!=!!down) continue;
        was[c]=next[c]; key(d,h,u,c,down);
        if (!down && h->repeat_key==c) h->repeat_key=0;
        if (down) {
            if (c==0x3a) leds^=2; else if (c==0x45) leds^=1; else if (c==0x46) leds^=4;
            else if (u<0xe0 && c!=INPUT_KEY_PAUSE) {
                h->repeat_key=c; h->repeat_at=d->host->io.now(d->host->io.cookie)+repeat_delay_ms();
            }
        }
    }
}
int usb_hid_report(struct usb_device *d, struct usb_hid *h, const uint8_t *b, unsigned len)
{
    if (!h->active || !b) {
        drop_record(d,h,!h->active ? "inactive" : "missing_report",len,0);
        return -EINVAL;
    }
    if (usb_force_input) { int force=usb_force_input(h,b,len); if (force) return force>0?0:force; }
    if (h->linux_hid) {
        /* hid_input_report: an unknown report ID or an empty report is
         * ignored (-1); only an invalid call is an error. */
        if (!len) return 0;
        int r=ciuki_hid_report(h->linux_hid,b,len);
        if (h->reports) {
            /* A combined interface's game controller: the joystick layer
             * publishes its axes, hats and buttons only; Linux delivered the
             * keys, pointer and consumer usages of the same report. */
            struct hid_values values;
            if (hid_decode(h->reports->layout,b,len,&values)==1) {
                const struct hid_layout *l=h->reports->layout;
                unsigned id=l->numbered ? b[0] : 0, k=0;
                while (k<l->reports && l->report[k].id!=id) k++;
                memset(values.keyboard,0,sizeof(values.keyboard)); values.consumers=0;
                if (k<l->reports) usb_hid_publish(d,h,&values,k);
            }
        }
        return r==-EINVAL ? r : 0;
    }
    if (h->reports) {
        struct hid_values values;
        int result=hid_decode(h->reports->layout,b,len,&values);
        if (result!=1) return result==2 ? 0 : result;
        const struct hid_layout *l=h->reports->layout;
        unsigned id=l->numbered ? b[0] : 0, r=0;
        while (r<l->reports && l->report[r].id!=id) r++;
        uint8_t before[32]; memcpy(before,h->reports->state.keyboard,32);
        usb_hid_publish(d,h,&values,r);
        report_keys(d,h,before,h->reports->state.keyboard);
        if (!(values.classes&CIUKI_HID_MOUSE)) return 0;
    }
    if (h->protocol == 1 && !h->reports) {
        if (len != 8) { drop_record(d,h,"keyboard_length",len,0); return -USB_EPROTO; }
        /* HID F.4 requires ignoring the reserved second byte. */
        for (unsigned i=2;i<8;i++) if (b[i] && b[i]<=3) {
            drop_record(d,h,"keyboard_rollover",len,b[i]);
            return 0; /* retain last valid state, including modifiers */
        }
        unsigned translated=0; bool unsupported=false;
        for (unsigned i=0;i<8;i++) if ((b[0]^h->previous[0]) & (1u<<i)) {
            key(d,h,0xe0+i,modifiers[i],!!(b[0] & (1u<<i))); translated++;
        }
        for (unsigned i=2;i<8;i++) {
            uint16_t c=code(h->previous[i]);
            if (c && first(h->previous,i) && !has(b,c)) { key(d,h,h->previous[i],c,0); translated++; }
        }
        if (h->repeat_key && !has(b,h->repeat_key)) h->repeat_key=0;
        for (unsigned i=2;i<8;i++) {
            uint16_t c=code(b[i]);
            if (b[i] && !c) { drop_record(d,h,"unsupported_usage",len,b[i]); unsupported=true; }
            if (c && first(b,i) && !has(h->previous,c)) {
                key(d,h,b[i],c,1); translated++;
                if (c==0x3a) leds^=2; else if (c==0x45) leds^=1; else if (c==0x46) leds^=4;
                else if (c!=INPUT_KEY_PAUSE) { h->repeat_key=c; h->repeat_at=d->host->io.now(d->host->io.cookie)+repeat_delay_ms(); }
            }
        }
        if (!translated && !unsupported) drop_record(d,h,"unchanged",len,0);
        memcpy(h->previous,b,8);
    } else {
        struct usb_mouse_input mouse;
        int parsed=usb_mouse_decode(h,b,len,&mouse);
        if (parsed<=0) {
            if (parsed<0) drop_record(d,h,"mouse_length",len,0);
            return parsed;
        }
        unsigned buttons=mouse.buttons;
        int32_t x=mouse.x,y=mouse.y,wheel=mouse.wheel;
        /* AC Pan is decoded independently. The public ABI has vertical
         * wheel only; horizontal pan must never become Y or wheel. */
        /* fx-phantomclick: Linux hid-input compares each field with its own
         * previous value (hid_input_field) and the input device ignores a
         * press it already holds and a release it does not. A mouse whose
         * descriptor carries several mouse report IDs must not compare one
         * report's buttons with another's: the alternating reports made
         * every other one a release and a fresh press. */
        unsigned all=(1u<<USB_MOUSE_BUTTONS)-1u, slot=mouse.report<USB_MOUSE_REPORTS ? mouse.report : 0;
        unsigned changed=(buttons^h->mouse_buttons[slot])&all, device=h->previous[0]&all;
        h->mouse_buttons[slot]=(uint8_t)(buttons&all);
        uint64_t tick=d->host->io.now(d->host->io.cookie);
        for (unsigned i=0;i<USB_MOUSE_BUTTONS;i++) if (changed&(1u<<i)) {
            bool down=!!(buttons&(1u<<i));
            if (down==!!(device&(1u<<i))) continue;
            if (down) device|=1u<<i; else device&=~(1u<<i);
            input_usb_event(INPUT_BTN,(uint16_t)i,down,d->generation,tick);
        }
        input_usb_event(INPUT_REL,INPUT_X,x,d->generation,tick);
        input_usb_event(INPUT_REL,INPUT_Y,y,d->generation,tick);
        if (h->wheel) input_usb_event(INPUT_REL,INPUT_WHEEL,wheel,d->generation,tick);
        if (wheel && trace_enabled() && h->key_records<USB_HID_TRACE_LIMIT) {
            h->key_records++;
            klog("[input] usb wheel addr=%u interface=%u value=%d",d->address,h->interface,wheel);
        }
        h->previous[0]=(uint8_t)device;
    }
    return 0;
}
void usb_hid_release(struct usb_device *d, struct usb_hid *h)
{
    if (usb_force_detach) usb_force_detach(h);
    if (!h->active) return;
    if (d->host->ops->interrupt_stop) d->host->ops->interrupt_stop(d,h);
    bool linux=h->linux_hid!=NULL;
    if (linux) {
        /* hidinput_disconnect releases every key and button it reported. */
        ciuki_hid_destroy(h->linux_hid); h->linux_hid=NULL; h->linux_owner=NULL;
        kfree(h->assembly); h->assembly=NULL; h->assembly_cap=h->assembled=0;
    }
    if (h->reports) {
        uint8_t before[32], after[32]={0}; memcpy(before,h->reports->state.keyboard,32);
        report_keys(d,h,before,after);
        for (unsigned i=0;i<USB_MOUSE_BUTTONS;i++) if (h->previous[0]&(1u<<i))
            input_usb_event(INPUT_BTN,i,0,d->generation,d->host->io.now(d->host->io.cookie));
        usb_hid_lifecycle(d,h,false);
    } else if (!linux && h->protocol==1) {
        for (unsigned i=0;i<8;i++) if (h->previous[0] & (1u<<i)) key(d,h,0xe0+i,modifiers[i],0);
        for (unsigned i=2;i<8;i++) if (first(h->previous,i)) key(d,h,h->previous[i],code(h->previous[i]),0);
    } else if (!linux) for (unsigned i=0;i<USB_MOUSE_BUTTONS;i++) if (h->previous[0] & (1u<<i)) input_usb_event(INPUT_BTN,(uint16_t)i,0,d->generation,d->host->io.now(d->host->io.cookie));
    memset(h->previous,0,8); memset(h->mouse_buttons,0,sizeof(h->mouse_buttons)); h->active=false; h->repeat_key=0;
    input_devices_changed(INPUT_USB, false);
}
void usb_hid_outputs(struct usb_device *d)
{
    for (unsigned i=0;i<USB_HID_MAX;i++) {
        struct usb_hid *h=&d->hid[i];
        refresh_leds();
        if (h->active && h->linux_hid && h->leds!=leds) {
            if (ciuki_hid_set_leds && (ciuki_hid_classes(h->linux_hid)&CIUKI_HID_HAS_LEDS)) ciuki_hid_set_leds(h->linux_hid,leds);
            h->leds=leds;
            continue;
        }
        if (h->active && (h->protocol==1 || h->reports) && h->leds!=leds) {
            uint8_t value=leds;
            int err=h->reports ? report_leds(d,h,value) : usb_control(d,0x21,9,0x200,h->interface,&value,1);
            if (err!=(h->reports ? 0 : 1)) { usb_device_quarantine(d,"hid_led_output"); return; }
            h->leds=value;
        }
    }
}
static void latency_window(struct usb_device *d, struct usb_hid *h, uint64_t tick)
{
    if (!h->latency_reports || tick-h->latency_window<1000) return;
    if (g_boot.flags & CBI_F_DIAG_VERBOSE)
        klog_diag("[usb] hid latency max addr=%u ms=%llu interface=%u reports=%u window_ms=%llu bound=upper",
             d->address,h->latency_max,h->interface,h->latency_reports,tick-h->latency_window);
    h->latency_reports=0; h->latency_max=0; h->latency_window=tick;
}
static void latency_record(struct usb_device *d, struct usb_hid *h)
{
    uint64_t tick=d->host->io.now(d->host->io.cookie), ms=tick-h->pending_at;
    latency_window(d,h,tick);
    if (!h->latency_reports) h->latency_window=tick;
    h->latency_reports++;
    if (ms>h->latency_max) h->latency_max=ms;
    if ((g_boot.flags & CBI_F_DIAG_VERBOSE) && h->latency_records<USB_HID_LATENCY_LIMIT) {
        h->latency_records++;
        klog_diag("[usb] hid latency addr=%u ms=%llu interface=%u observed_ms=%llu bound=upper",
             d->address,ms,h->interface,tick-h->observed_at);
    }
}
static void hid_fail(struct usb_device *d, const char *reason)
{
    if (!d->host->ops->interrupt) { usb_device_quarantine(d,reason); return; }
    /* The input worker must never issue hub control on the live general TD.
     * Stop input immediately; the scan owner disables/quarantines the port. */
    d->hid_fault=reason;
    d->host->next_scan=d->host->io.now(d->host->io.cookie);
    for (unsigned i=0;i<USB_HID_MAX;i++) usb_hid_release(d,&d->hid[i]);
}
void usb_hid_recover(struct usb_device *d)
{
    for (unsigned i=0;i<USB_HID_MAX && d->host->ready;i++) {
        struct usb_hid *h=&d->hid[i];
        if (!h->active || !h->recovery_pending) continue;
        int err=h->port_retry ? 0:usb_control(d,0x02,1,0,(uint16_t)(0x80u|h->endpoint),0,0);
        klog("[usb] hid recovery addr=%u interface=%u endpoint=%u fault=%d method=%s result=%d controller=%s",
             d->address,h->interface,h->endpoint,h->recovery_result,
             h->port_retry ? "port_enable":"clear_halt",err,d->host->owner);
        if (err) { hid_fail(d,"hid_clear_halt"); return; }
        if (!h->port_retry) h->toggle=0;
        h->port_retry=h->recovery_pending=false;
        h->next_poll=d->host->io.now(d->host->io.cookie);
    }
}
void usb_hid_poll(struct usb_device *d, struct usb_hid *h)
{
    if (!h->active || h->recovery_pending) return;
    struct usb_host *host=d->host;
    latency_window(d,h,host->io.now(host->io.cookie));
    bool async=host->ops->interrupt!=0;
    if (!async) usb_hid_outputs(d);
    if (!h->active) return;
    if (async || usb_expired(host,h->next_poll)) {
        uint8_t b[64]; int n;
        /* HID 1.11 Appendix B allows boot mouse suffixes up to eight
         * bytes. Request room for them; usb_hid_report uses the boot prefix. */
        /* fx-usbhid: a Linux-driven interface reads whole packets. */
        unsigned room=h->linux_hid ? HID_PACKET_MAX : h->reports ? HID_PACKET_MAX : 8u;
        if (async) n=host->ops->interrupt(d,h,b,h->packet<room ? h->packet : room);
        else {
            h->pending_at=host->io.now(host->io.cookie);
            h->next_poll=h->pending_at+h->interval;
            n=host->ops->packet(d,h->endpoint,USB_PID_IN,h->toggle,b,h->packet,true);
            h->trace=d->packet_trace; h->trace.valid=true;
            h->observed_at=host->io.now(host->io.cookie);
        }
        if (n>=0) {
            h->recovery_tried=false;
            h->toggle^=1;
            const uint8_t *report=b; unsigned length=(unsigned)n;
            bool complete=true;
            if (h->assembly) {
                /* fx-usbhid: Linux usbhid's interrupt transfer is as long as
                 * the longest input report: it ends with a short packet
                 * (zero-length included) or when the report is complete
                 * (USB 2.0 5.7.3, 8.5.3.2). The packets in between are
                 * collected here. */
                unsigned take=h->assembly_cap-h->assembled;
                if ((unsigned)n<take) take=(unsigned)n;
                memcpy(h->assembly+h->assembled,b,take); h->assembled=(uint16_t)(h->assembled+take);
                if ((unsigned)n==h->packet && h->assembled<h->assembly_cap) complete=false;
                else { report=h->assembly; length=h->assembled; h->assembled=0; }
            }
            if (complete && (length || !h->linux_hid)) {   /* a zero-length packet ends a Linux transfer; it is not a report */
                if (usb_hid_report(d,h,report,length)) { hid_fail(d,"hid_report_length"); return; }
                latency_record(d,h);
                report_record(d,h,report,length);
            }
        } else if (h->trace.valid || n!=-USB_EAGAIN) {
            poll_record(d,h,n);
            if (n!=-USB_EAGAIN) {
                /* fx-phantomclick: an error ends the interrupt transfer; the
                 * packets already collected are not the start of the next
                 * report (usbhid resubmits its URB with a fresh buffer). */
                h->assembled=0;
                bool babble=n==-USB_EIO && h->trace.valid &&
                    (host->pci.prog_if==0x20 ? (h->trace.status & 0x38)==0x10 :
                     host->pci.prog_if==0 ? (h->trace.status & 0x00360000u)==(1u<<20) :
                                           (h->trace.status>>28)==8);
                bool port_retry=false;
                if (n==-USB_EIO && h->trace.valid && host->ready && host->ops->port_status &&
                    (host->pci.prog_if==0x20 ? (h->trace.status & 0x38)==8 :
                     host->pci.prog_if==0 ? (h->trace.status & 0x00360000u)==(1u<<18) :
                                           (h->trace.status>>28)==5)) {
                    unsigned s=host->ops->port_status(host,d->root_port);
                    port_retry=(s & (USB_PORT_CONNECTED|USB_PORT_ENABLED|USB_PORT_OVERCURRENT))==USB_PORT_CONNECTED;
                }
                if ((n==-USB_EPIPE || babble || port_retry) && !h->recovery_tried && host->ready) {
                    h->recovery_pending=h->recovery_tried=true;h->recovery_result=n;
                    h->port_retry=port_retry;
                    host->next_scan=host->io.now(host->io.cookie);
                    return;
                }
                hid_fail(d,n==-USB_EPIPE ? "hid_stall" : "hid_transfer"); return;
            }
        }
    }
    /* fx-gamekeys: CiukiOS's USB typematic (Linux v6.12 drivers/input/input.c
     * input_repeat_key: repeat only while the key is still held). The
     * controller keeps polling the armed transfer while this thread is late:
     * a completed report still retiring (pipe_state 2, usb_interrupt.c) may
     * be the key's release, so the repeat waits for it instead of reaching
     * the program after the user let go. */
    if (h->repeat_key && h->pipe_state != 2 && usb_expired(host,h->repeat_at)) {
        unsigned usage=0;
        for (unsigned i=2;i<8;i++) if (!h->reports && code(h->previous[i])==h->repeat_key) { usage=h->previous[i]; break; }
        key(d,h,usage,h->repeat_key,2); h->repeat_at=host->io.now(host->io.cookie)+repeat_interval_ms();
    }
}
