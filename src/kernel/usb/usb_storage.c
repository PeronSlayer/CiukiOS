/* USB MSC 1.0 BOT, transparent SCSI LUN zero. No issued write is retried.
 * See docs/design/usb-contract.md. SPDX-License-Identifier: GPL-2.0-only
 *
 * fx-usbstick: the bind sequence, the BOT transport and the quirks follow
 * Linux v6.12 (the version the tree pins for its other Linux code):
 * drivers/usb/storage/transport.c (usb_stor_Bulk_max_lun,
 * usb_stor_Bulk_transport, usb_stor_invoke_transport auto-sense),
 * drivers/usb/storage/usb.c (storage_probe, get_device_info,
 * usb_stor_probe2, fill_inquiry_response), drivers/usb/storage/scsiglue.c
 * (slave_alloc, device_configure), drivers/usb/storage/usual-tables.c and
 * the unmodified unusual_devs.h (third_party/linux-usb-storage/), and the
 * SCSI disk layer drivers/scsi/sd.c (sd_spinup_disk, sd_read_capacity,
 * read_capacity_10/16, sd_read_write_protect_flag,
 * sd_setup_read_write_cmnd), drivers/scsi/scsi_lib.c (scsi_mode_sense) and
 * drivers/scsi/scsi_scan.c (scsi_level). Command formats: USB Mass Storage
 * Class Bulk-Only Transport 1.0 (CBW/CSW, sections 5 and 6), SPC-4
 * (INQUIRY, TEST UNIT READY, REQUEST SENSE, MODE SENSE(6)/(10)) and SBC-3
 * (READ CAPACITY(10)/(16), READ/WRITE(10)/(16), START STOP UNIT,
 * SYNCHRONIZE CACHE(10)). Every deviation is named where it is made. */
#include <ciuki/kernel.h>
#include <ciuki/hardware_check.h>
#include <ciuki/usb.h>
#include <ciuki/usb_quirks.h>
#include <ciuki/storage.h>

/* fx-usbstick: usual-tables.c builds usb_storage_usb_ids[] and usb.c the
 * parallel us_unusual_dev_list[] from the same unusual_devs.h, entry for
 * entry, with these macro definitions (USB_DEVICE_VER and
 * USB_INTERFACE_INFO are include/linux/usb.h's initialisers). No usb-storage
 * subdriver (ums-*) is configured, as in a kernel without them:
 * unusual_devs.h then defines NO_SDDR09 itself and keeps the SDDR-09
 * entries, CONFIG_USB_UAS is off (IS_ENABLED gives 0, so unusual_uas.h is
 * not included), and usual-tables.c's ignore_ids[], built only from the
 * tables of configured subdrivers, is empty. */
#define USB_CLASS_MASS_STORAGE 8
#define USB_CLASS_VENDOR_SPEC 0xff
#define USB_DEVICE_VER(vend, prod, lo, hi) \
    .match_flags = USB_DEVICE_ID_MATCH_VENDOR | USB_DEVICE_ID_MATCH_PRODUCT | \
                   USB_DEVICE_ID_MATCH_DEV_LO | USB_DEVICE_ID_MATCH_DEV_HI, \
    .idVendor = (vend), .idProduct = (prod), .bcdDevice_lo = (lo), .bcdDevice_hi = (hi)
#define USB_INTERFACE_INFO(cl, sc, pr) \
    .match_flags = USB_DEVICE_ID_MATCH_INT_CLASS | USB_DEVICE_ID_MATCH_INT_SUBCLASS | \
                   USB_DEVICE_ID_MATCH_INT_PROTOCOL, \
    .bInterfaceClass = (cl), .bInterfaceSubClass = (sc), .bInterfaceProtocol = (pr)
#ifndef IS_ENABLED
#define IS_ENABLED(option) 0
#define CIUKI_USB_STORAGE_IS_ENABLED
#endif
#define UNUSUAL_DEV(id_vendor, id_product, bcdDeviceMin, bcdDeviceMax, \
                    vendorName, productName, useProtocol, useTransport, \
                    initFunction, flags) \
{ USB_DEVICE_VER(id_vendor, id_product, bcdDeviceMin, bcdDeviceMax), \
  .driver_info = (flags) }
#define COMPLIANT_DEV UNUSUAL_DEV
#define USUAL_DEV(useProto, useTrans) \
{ USB_INTERFACE_INFO(USB_CLASS_MASS_STORAGE, useProto, useTrans) }
const struct usb_device_id usb_storage_usb_ids[] = {
#include "../../../third_party/linux-usb-storage/drivers/usb/storage/unusual_devs.h"
    { 0 } /* Terminating entry */
};
#undef UNUSUAL_DEV
#undef COMPLIANT_DEV
#undef USUAL_DEV
/* usb.c us_unusual_dev_list[]; Linux stores the init function pointer, here
 * its name (no subdriver initialiser is ported, see storage_claim). */
#define UNUSUAL_DEV(idVendor, idProduct, bcdDeviceMin, bcdDeviceMax, \
                    vendor_name, product_name, use_protocol, use_transport, \
                    init_function, Flags) \
{ .vendorName = vendor_name, .productName = product_name, \
  .useProtocol = use_protocol, .useTransport = use_transport, \
  .initFunction = sizeof(#init_function) == sizeof("NULL") ? 0 : #init_function }
#define COMPLIANT_DEV UNUSUAL_DEV
#define USUAL_DEV(use_protocol, use_transport) \
{ .useProtocol = use_protocol, .useTransport = use_transport }
const struct us_unusual_dev us_unusual_dev_list[] = {
#include "../../../third_party/linux-usb-storage/drivers/usb/storage/unusual_devs.h"
    { 0 } /* Terminating entry */
};
#undef UNUSUAL_DEV
#undef COMPLIANT_DEV
#undef USUAL_DEV
#ifdef CIUKI_USB_STORAGE_IS_ENABLED
#undef IS_ENABLED
#undef CIUKI_USB_STORAGE_IS_ENABLED
#endif
_Static_assert(ARRAY_SIZE(usb_storage_usb_ids) == ARRAY_SIZE(us_unusual_dev_list),
               "usual-tables.c and usb.c tables are parallel");
const unsigned usb_storage_usb_id_count = ARRAY_SIZE(usb_storage_usb_ids) - 1;
int usb_storage_quirk_match(uint16_t vendor, uint16_t product, uint16_t bcd,
                            uint8_t device_class, uint8_t subclass, uint8_t protocol)
{
    /* drivers/usb/core/driver.c usb_match_id -> usb_match_one_id ->
     * usb_match_device + usb_match_one_id_intf, first entry wins. */
    for (unsigned i=0;i<usb_storage_usb_id_count;i++) {
        const struct usb_device_id *id=&usb_storage_usb_ids[i];
        unsigned f=id->match_flags;
        if ((f & USB_DEVICE_ID_MATCH_VENDOR) && id->idVendor!=vendor) continue;
        if ((f & USB_DEVICE_ID_MATCH_PRODUCT) && id->idProduct!=product) continue;
        if ((f & USB_DEVICE_ID_MATCH_DEV_LO) && id->bcdDevice_lo>bcd) continue;
        if ((f & USB_DEVICE_ID_MATCH_DEV_HI) && id->bcdDevice_hi<bcd) continue;
        if (device_class==USB_CLASS_VENDOR_SPEC && !(f & USB_DEVICE_ID_MATCH_VENDOR) &&
            (f & (USB_DEVICE_ID_MATCH_INT_CLASS|USB_DEVICE_ID_MATCH_INT_SUBCLASS|USB_DEVICE_ID_MATCH_INT_PROTOCOL)))
            continue;
        if ((f & USB_DEVICE_ID_MATCH_INT_CLASS) && id->bInterfaceClass!=USB_CLASS_MASS_STORAGE) continue;
        if ((f & USB_DEVICE_ID_MATCH_INT_SUBCLASS) && id->bInterfaceSubClass!=subclass) continue;
        if ((f & USB_DEVICE_ID_MATCH_INT_PROTOCOL) && id->bInterfaceProtocol!=protocol) continue;
        return (int)i;
    }
    return -1;
}

static uint32_t be32(const uint8_t *p)
{ return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3]; }
static uint64_t be64(const uint8_t *p)
{ return (uint64_t)be32(p)<<32 | be32(p+4); }
static void put32(uint8_t *p, uint32_t n)
{ p[0]=n>>24; p[1]=n>>16; p[2]=n>>8; p[3]=n; }
static void put64(uint8_t *p, uint64_t n)
{ put32(p,(uint32_t)(n>>32)); put32(p+4,(uint32_t)n); }
static bool live(struct usb_device *d)
{
    struct usb_host *h=d->host;
    if (!d->present || d->quarantined || !h->ready || h->quarantined) return false;
    unsigned status=h->ops->port_status(h,d->root_port);
    return (status & (USB_PORT_CONNECTED|USB_PORT_ENABLED|USB_PORT_CHANGED|USB_PORT_OVERCURRENT)) ==
           (USB_PORT_CONNECTED|USB_PORT_ENABLED);
}
static unsigned raw_port(struct usb_device *d)
{
    struct usb_host *h=d->host;
    bool uhci=h->pci.prog_if==0;
    return usb_read(h,uhci ? 0x10+2*d->root_port : h->pci.prog_if==0x20 ?
                    h->ehci_caplen+0x44+4*d->root_port : 0x54+4*d->root_port,uhci ? 2 : 4);
}
static uint64_t bulk_end(struct usb_device *d)
{
    /* Issued phases have device bounds. Caller budgets are checked only
     * at BOT command boundaries, where framing is known to be idle. */
    struct usb_storage *s=&d->storage;
    uint64_t end=d->host->io.now(d->host->io.cookie)+
        (s->binding ? USB_BIND_BULK_MS : USB_BULK_TIMEOUT_MS);
    if (s->binding && (int64_t)(end-(s->bind_deadline-USB_BIND_FINISH_MS))>0)
        end=s->bind_deadline-USB_BIND_FINISH_MS;
    uint64_t check=hardware_check_io_deadline ? hardware_check_io_deadline() : 0;
    if (check && check<end) end=check;
    return end;
}
static bool request_error(int e)
{ return e==-VFS_ECANCELLED || e==-VFS_ETIMEOUT; }
static int request_check(struct usb_device *d, uint8_t command, const char *boundary)
{
    int e=fs_request_check();
    if (e) klog("[usb-storage] request_stop addr=%u cmd=%02x boundary=%s result=%d tick_ms=%llu tag=%u online=%u transport=idle",
        d->address,command,boundary,e,d->host->io.now(d->host->io.cookie),d->storage.tag,d->storage.online);
    return e;
}
static void bulk_packet_record(struct usb_device *d)
{
    struct usb_storage_trace *t=&d->storage.trace;
    if (t->packet_count<USB_BULK_TRACE_LIMIT) t->packets[t->packet_count]=d->packet_trace;
    t->packet_count++;
    if (d->storage.binding) {
        d->storage.bind_packets++;
        d->storage.bind_poll_frames+=d->packet_trace.poll_frames;
        d->storage.bind_retire_frames+=d->packet_trace.frames-d->packet_trace.poll_frames;
    }
}
static int bulk_result(struct usb_device *d, int result, const char *stop)
{
    struct usb_storage_trace *t=&d->storage.trace;
    uint64_t now=d->host->io.now(d->host->io.cookie);
    t->bulk_stop=stop; t->bulk_elapsed_ms=now-t->bulk_started_ms;
    int64_t left=d->storage.binding ? (int64_t)(d->storage.bind_deadline-now) : 0;
    t->bind_remaining_ms=left>0 ? (uint64_t)left : 0;
    return result;
}
/* Caller owns the host lock. ACK alone advances toggle, including a ZLP.
 * A controller may chain a phase in its private bounded DMA window. */
int usb_bulk(struct usb_device *d, bool in, void *data, unsigned bytes, unsigned *actual)
{
    if (actual) *actual=0;
    if (!d || !d->host || !actual || (bytes && !data) || bytes>BLKDEV_READ_BYTES) return -USB_EPROTO;
    d->packet_trace=(struct usb_packet_trace){.actual=-1};
    struct usb_storage *s=&d->storage;
    unsigned packet=in ? s->in_packet : s->out_packet, ep=in ? s->in : s->out;
    if (!s->bound || (d->high_speed ? packet!=512 : packet!=8 && packet!=16 && packet!=32 && packet!=64) ||
        !ep || ep>15 || d->low_speed) return -USB_EPROTO;
    uint8_t *toggle=in ? &s->in_toggle : &s->out_toggle;
    struct usb_storage_trace *t=&s->trace;
    uint64_t end=bulk_end(d);
    t->packet_count=0; t->packet_index=0; t->packet_offset=0;
    t->bulk_started_ms=d->host->io.now(d->host->io.cookie); t->bulk_deadline=end;
    if (bytes && d->host->ops->bulk) {
        s->bulk_deadline=end;
        int e=d->host->ops->bulk(d,in,data,bytes,actual);
        s->bulk_deadline=0;
        return bulk_result(d,e,e ? "packet" : *actual<bytes ? "short" : "complete");
    }
    while (*actual<bytes) {
        unsigned n=bytes-*actual; if (n>packet) n=packet;
        t->packet_index=t->packet_count; t->packet_offset=*actual;
        /* A refusal before submission must name the next packet, not retain
         * the previous packet's successful TD/toggle (the T23 448-byte trace). */
        d->packet_trace=(struct usb_packet_trace){.expected=n,.actual=-1,
            .endpoint=ep,.pid=in ? USB_PID_IN : USB_PID_OUT,.toggle=*toggle};
        bool connected=live(d);
        if (!connected || usb_expired(d->host,end)) {
            int e=connected ? -USB_ETIMEDOUT : -USB_EIO;
            d->packet_trace.result=e; bulk_packet_record(d);
            const char *stop=!connected ? "disconnected" :
                s->binding && usb_expired(d->host,s->bind_deadline-USB_BIND_FINISH_MS) ?
                "bind_deadline" : "bulk_deadline";
            return bulk_result(d,e,stop);
        }
        s->bulk_deadline=end;
        int e=d->host->ops->packet(d,ep,in ? USB_PID_IN : USB_PID_OUT,*toggle,
                                  (uint8_t *)data+*actual,n,false);
        s->bulk_deadline=0;
        if (!d->packet_trace.valid) {
            d->packet_trace.expected=n; d->packet_trace.endpoint=ep;
            d->packet_trace.pid=in ? USB_PID_IN : USB_PID_OUT; d->packet_trace.toggle=*toggle;
        }
        bulk_packet_record(d);
        if (e<0) return bulk_result(d,e,"packet");
        if ((unsigned)e>n || (!in && (unsigned)e!=n)) return bulk_result(d,-USB_EPROTO,"length");
        *toggle^=1; *actual+=(unsigned)e;
        if (!live(d)) return bulk_result(d,-USB_EIO,"disconnected");
        if ((unsigned)e<n) return bulk_result(d,0,"short");
        /* Full ACK progress earns another bounded wait, not another bind.
         * Retirement/scheduler time cannot consume packet 8's entire chance
         * after seven successful packets. NAK never reaches this renewal. */
        if (s->binding && *actual<bytes) { end=bulk_end(d); t->bulk_deadline=end; }
    }
    return bulk_result(d,0,"complete");
}
/* Keep transport context separate from packet_trace: halt clear/reset and
 * REQUEST SENSE reuse the same TD and must not erase the failing stage. */
static int transfer(struct usb_device *d, const char *stage, bool in, void *data,
                    unsigned bytes, unsigned *actual)
{
    struct usb_storage_trace *t=&d->storage.trace;
    t->stage=stage; t->expected=bytes;
    int e=usb_bulk(d,in,data,bytes,actual);
    t->actual=*actual; t->result=e; t->packet=d->packet_trace; t->port_status=raw_port(d);
    return e;
}
static void trace_record(struct usb_device *d, const char *event, const char *reason)
{
    struct usb_storage_trace *t=&d->storage.trace;
    struct usb_packet_trace *p=&t->packet;
    /* The essential snapshot must fit klog's 254-byte payload on one line.
     * Additional packet/timing records below retain the detailed F1-47 trace. */
    klog("[usb-storage] %s addr=%u reason=%s tag=%u cmd=%02x stage=%s expected=%u actual=%u result=%d td=%08x toggle=%u csw=%u status=%u residue=%u port=%08x",
         event,d->address,reason,t->tag,t->command,t->stage ? t->stage : "none",
         t->expected,t->actual,t->result,p->status,p->toggle,t->csw_available,t->csw_status,t->residue,t->port_status);
    klog("[usb-storage] td addr=%u tag=%u valid=%u ep=%u pid=%02x toggle=%u expected=%u actual=%d td=%08x token=%08x hc_status=%08x result=%d",
         d->address,t->tag,p->valid,p->endpoint,p->pid,p->toggle,p->expected,p->actual,
         p->status,p->token,p->hc_status,p->result);
    klog("[usb-storage] timing addr=%u tag=%u frames=%u elapsed_ms=%llu retired=%d",
         d->address,t->tag,p->frames,p->elapsed_ms,p->retired);
    if (t->bulk_stop) {
        klog("[usb-storage] bulk addr=%u tag=%u packets=%u index=%u offset=%u stop=%s elapsed_ms=%llu deadline_ms=%llu bind_left_ms=%llu",
             d->address,t->tag,t->packet_count,t->packet_index,t->packet_offset,t->bulk_stop,
             t->bulk_elapsed_ms,t->bulk_deadline,t->bind_remaining_ms);
        for (unsigned i=0;i<t->packet_count && i<USB_BULK_TRACE_LIMIT;i++) {
            p=&t->packets[i];
            klog("[usb-storage] packet addr=%u tag=%u index=%u toggle=%u expected=%u actual=%d result=%d td=%08x token=%08x frames=%u elapsed_ms=%llu retired=%d valid=%u",
                 d->address,t->tag,i,p->toggle,p->expected,p->actual,p->result,p->status,p->token,
                 p->frames,p->elapsed_ms,p->retired,p->valid);
        }
    }
    klog("[usb-storage] csw addr=%u tag=%u available=%u signature=%08x csw_tag=%u status=%u residue=%u",
         d->address,t->tag,t->csw_available,t->csw_signature,t->csw_tag,t->csw_status,t->residue);
}
static void first_fault(struct usb_device *d, const char *reason)
{
    if (d->storage.fault_logged) return;
    d->storage.fault_logged=true;
    trace_record(d,"fault",reason);
}
static int clear_halt(struct usb_device *d, bool in)
{
    struct usb_storage *s=&d->storage;
    int e=usb_control(d,2,1,0,(uint16_t)(in ? 0x80|s->in : s->out),0,0);
    if (!e) { if (in) s->in_toggle=0; else s->out_toggle=0; }
    return e;
}
static int reset_recovery(struct usb_device *d)
{
    /* Class reset preserves toggles; only successful halt clear sets DATA0.
     * f1-96b: a device aborting a data phase may NAK the reset's status
     * stage; Linux usb_stor_reset_common allows 5 s before giving up. */
    d->control_timeout_ms=USB_STORAGE_RESET_MS;
    int e=usb_control(d,0x21,0xff,0,d->storage.interface,0,0);
    d->control_timeout_ms=0;
    if (!e) e=clear_halt(d,true);
    if (!e) e=clear_halt(d,false);
    klog("[usb-storage] reset addr=%u result=%d",d->address,e);
    return e;
}
static int fault(struct usb_device *d, const char *reason, bool reset)
{
    struct usb_storage *s=&d->storage;
    /* A tolerated INQUIRY/MODE fault must not hide the packet that later
     * quarantines the mount. Retain one initial and one terminal snapshot. */
    if (s->fault_logged && !s->quarantine_logged) trace_record(d,"terminal_fault",reason);
    else first_fault(d,reason);
    if (!s->quarantine_logged) {
        klog("[usb-storage] quarantine addr=%u reason=%s stage=%s transfer=%s",d->address,reason,
             s->binding && s->bind_stage ? s->bind_stage : s->trace.stage ? s->trace.stage : "none",
             s->trace.stage ? s->trace.stage : "none");
        s->quarantine_logged=true;
    }
    s->block.quarantined=true; s->online=false;
    d->reason=reason;
    if (reset && live(d) && (!s->binding || !usb_expired(d->host,s->bind_deadline-USB_PERIODIC_WATCHDOG_MS))) {
        /* Terminal BOT 5.3.4 recovery restores framing only. This path
         * never authorizes another CBW or revives the quarantined device. */
        (void)reset_recovery(d);
    }
    return -FS_EIO;
}
/* f1-96: BOT_READ_BATCH is a multi-sector READ(10). f1-96b: after any
 * recoverable transport fault (NAK timeout once the UHCI engine retried the
 * same chain, STALL, CSW error) and a successful Reset Recovery, where a
 * single-sector read would be retried once, a batch reports BOT_FALLBACK and
 * the caller re-issues the range with the next ladder size (128, 8, 1). */
enum bot_policy { BOT_STRICT, BOT_FIRST_INQUIRY, BOT_OPTIONAL_MODE, BOT_READ_RETRY, BOT_READ_BATCH };
enum { BOT_RETRY_INQUIRY=2, BOT_MODE_UNAVAILABLE=3, BOT_RETRY_READ=4, BOT_FALLBACK=5 };
static int transport_fault(struct usb_device *d, const char *reason, enum bot_policy policy)
{
    struct usb_storage *s=&d->storage;
    struct usb_storage_trace *t=&s->trace;
    t->fault_reason=reason;
    /* The sole read-only attach retry cannot revive a published medium or
     * hardware/DMA failure. A malformed received CSW has result=0, not STALL. */
    bool retry=policy==BOT_FIRST_INQUIRY &&
        (t->result==-USB_ETIMEDOUT || t->result==-USB_EPIPE);
    bool skip=policy==BOT_OPTIONAL_MODE && t->result==-USB_EPIPE;
    bool read_retry=(policy==BOT_READ_RETRY || policy==BOT_READ_BATCH) &&
        (t->result==0 || t->result==-USB_ETIMEDOUT || t->result==-USB_EPIPE);
    if (read_retry && !s->block.quarantined && !t->packet.retired && live(d) &&
        (!s->binding || !usb_expired(d->host,s->bind_deadline-USB_BIND_FINISH_MS))) {
        first_fault(d,reason);
        if (!reset_recovery(d) && live(d)) return BOT_RETRY_READ;
        return fault(d,"reset_recovery",false);
    }
    if ((retry || skip) && !s->published && !s->online && !s->block.quarantined &&
        !t->packet.retired && live(d)) {
        first_fault(d,reason);
        if (!reset_recovery(d) && live(d)) return retry ? BOT_RETRY_INQUIRY : BOT_MODE_UNAVAILABLE;
        return fault(d,"reset_recovery",false);
    }
    return fault(d,reason,true);
}
/* 0 passed, 1 SCSI command failed, negative transport failure. Positive
 * policy outcomes request a bounded read retry or attach-only tolerance.
 * fx-usbstick: the phases follow Linux v6.12 usb_stor_Bulk_transport
 * (drivers/usb/storage/transport.c); *transferred is the valid length,
 * bufflen minus Linux's resid. */
static int bot(struct usb_device *d, const uint8_t *cdb, unsigned clen, bool in,
               void *data, unsigned bytes, unsigned *transferred, enum bot_policy policy)
{
    struct usb_storage *s=&d->storage;
    if (!live(d) || s->ejected || s->block.quarantined) return -FS_EIO;
    int interrupted=request_check(d,cdb[0],"before_cbw");
    if (interrupted) return interrupted;
    /* BOT 1.0 3.4: after this CBW, data and CSW must drain (or reset
     * recovery must finish) before the next command. A caller's timeout
     * is not a device timeout; bulk_end retains the transport/bind bounds. */
    uint8_t cbw[32]={0}, csw[13]={0}; unsigned n=0, got=0;
    /* US_FL_BULK32: a 32-byte CBW whose extra byte is zero. */
    unsigned cbw_bytes=s->cbw_length==32 ? 32u : 31u;
    s->trace=(struct usb_storage_trace){.command=cdb[0],.data_expected=bytes};
    fs_wr32(cbw,0x43425355); fs_wr32(cbw+4,++s->tag); fs_wr32(cbw+8,bytes);
    s->trace.tag=s->tag;
    cbw[12]=in ? 0x80 : 0; cbw[14]=(uint8_t)clen; memcpy(cbw+15,cdb,clen);
    int e=transfer(d,"cbw",false,cbw,cbw_bytes,&n);
    if (e || n!=cbw_bytes) return transport_fault(d,"cbw",policy);
    /* US_FL_GO_SLOW (kept only at high speed, usb.c get_device_info):
     * Linux waits 125-150 us after the command phase (usleep_range); one
     * 1 ms pause is the finest kernel sleep here, taken through
     * usb_poll_pause so the short DMA mutex is released meanwhile. */
    if (s->quirks & US_FL_GO_SLOW) usb_poll_pause(d->host,1);
    bool skipped=false;
    if (bytes) {
        e=transfer(d,"data",in,data,bytes,&got);
        s->trace.data_actual=got;
        if (e==-USB_EPIPE) {
            s->trace.data_stalled=true;
            first_fault(d,"data_stall");
            trace_record(d,"stall","data");
            e=clear_halt(d,in);
            if (e) {
                s->trace.result=e;
                return policy==BOT_READ_RETRY || policy==BOT_READ_BATCH ?
                    transport_fault(d,"data_clear_halt",policy) :
                    fault(d,"data_clear_halt",true);
            }
        } else if (e) return transport_fault(d,"data_transfer",policy);
        else if (in && got==US_BULK_CS_WRAP_LEN && bytes>got &&
                 fs_rd32(data)==US_BULK_CS_SIGN) {
            /* "Device skipped data phase": a short 13-byte IN that is a
             * CSW is the status; resid is the whole transfer. */
            memcpy(csw,data,sizeof(csw)); n=sizeof(csw); got=0;
            s->trace.data_actual=0; skipped=true;
            klog("[usb-storage] skipped_data_phase addr=%u tag=%u cmd=%02x",d->address,s->tag,cdb[0]);
        }
    }
    if (!skipped) {
        e=transfer(d,"csw",true,csw,sizeof(csw),&n);
        /* A zero-length packet ending the data shows up as a 0-length CSW:
         * Linux reads the CSW again. */
        if (!e && !n) e=transfer(d,"csw",true,csw,sizeof(csw),&n);
        if (e==-USB_EPIPE) {
            first_fault(d,"csw_stall");
            trace_record(d,"stall","csw");
            e=clear_halt(d,true);
            if (!e) e=transfer(d,"csw",true,csw,sizeof(csw),&n);
            else s->trace.result=e;
        }
    }
    if (!e && n==sizeof(csw)) {
        s->trace.csw_available=true; s->trace.csw_signature=fs_rd32(csw);
        s->trace.csw_tag=fs_rd32(csw+4); s->trace.csw_status=csw[12]; s->trace.residue=fs_rd32(csw+8);
    }
    /* "Bulk logical error": tag (unless US_FL_BULK_IGNORE_TAG) or status. */
    if (e || n!=sizeof(csw) || csw[12]>US_BULK_STAT_PHASE ||
        (fs_rd32(csw+4)!=s->tag && !(s->quirks & US_FL_BULK_IGNORE_TAG)))
        return transport_fault(d,"invalid_csw",policy);
    /* "Some broken devices report odd signatures": the first CSW's
     * signature is learnt and later CSWs must repeat it. */
    if (!s->csw_signature) {
        s->csw_signature=fs_rd32(csw);
        if (s->csw_signature!=US_BULK_CS_SIGN)
            klog("[usb-storage] csw_signature addr=%u learnt=%08x",d->address,s->csw_signature);
    } else if (fs_rd32(csw)!=s->csw_signature) return transport_fault(d,"invalid_csw",policy);
    if (csw[12]==US_BULK_STAT_PHASE) return transport_fault(d,"phase_error",policy);
    /* Residue: resid = max(short data, min(dCSWDataResidue, length)), and
     * the IGNORE_RESIDUE heuristic: a nonzero residue on a passed, complete
     * 36-byte INQUIRY or 8-byte READ CAPACITY(10) marks the device as
     * reporting bogus residues. BOT 1.0 6.3 calls a residue above the CBW
     * length not meaningful; Linux clamps it, and such a command fails
     * below as "invalid_csw" when it needed the whole transfer. */
    uint32_t residue=fs_rd32(csw+8);
    unsigned resid=bytes-got; bool beyond=false;
    if (residue && !(s->quirks & US_FL_IGNORE_RESIDUE)) {
        if (csw[12]==US_BULK_STAT_OK && !resid &&
            ((cdb[0]==0x12 && bytes==36) || (cdb[0]==0x25 && bytes==8))) {
            s->quirks|=US_FL_IGNORE_RESIDUE;
            klog("[usb-storage] quirk addr=%u flag=ignore_residue source=auto cmd=%02x residue=%u",
                 d->address,cdb[0],residue);
        } else {
            if (residue>bytes) { beyond=true; residue=bytes; }
            if (residue>resid) resid=residue;
        }
    }
    if (transferred) *transferred=bytes-resid;
    if (policy==BOT_OPTIONAL_MODE && s->trace.data_stalled) return BOT_MODE_UNAVAILABLE;
    if (csw[12]==US_BULK_STAT_FAIL) return 1;
    /* sd sets cmd->underflow to the whole READ/WRITE, and CiukiOS consumes
     * the whole buffer of every command without a length result. */
    if (!transferred && resid) return transport_fault(d,beyond ? "invalid_csw" : "short_command",policy);
    return 0;
}
/* usb_stor_invoke_transport auto-sense: REQUEST SENSE of US_SENSE_SIZE (18)
 * bytes, or SCSI_SENSE_BUFFERSIZE (96) with US_FL_SANE_SENSE; a failed
 * large request drops to 18 bytes and sets US_FL_BAD_SENSE; more than 18
 * bytes of sense from a device without either flag sets SANE_SENSE. CDB
 * length 6 for the transparent SCSI and RBC subclasses. Fixed (70h/71h)
 * and descriptor (72h/73h) formats are decoded as scsi_normalize_sense.
 * 0 with sense_key/asc/ascq set, or a fault. Sense in neither format is a
 * fault when strict (it must explain a failed command), and reads as empty
 * sense otherwise (Linux: scsi_normalize_sense fails, the header is zero). */
static int request_sense(struct usb_device *d, bool strict)
{
    struct usb_storage *s=&d->storage;
    uint8_t sense[USB_STORAGE_SANE_SENSE_BYTES]; unsigned got=0; int e;
    for (;;) {
        unsigned size=s->quirks & US_FL_SANE_SENSE ? USB_STORAGE_SANE_SENSE_BYTES : USB_STORAGE_SENSE_BYTES;
        uint8_t req[6]={3,0,0,0,(uint8_t)size,0};
        memset(sense,0,sizeof(sense)); got=0;
        /* REQUEST SENSE is diagnostic, never a retry of the failed command.
         * A valid failed command still needs sense even if its caller stopped
         * waiting. In particular, unit attention/media loss must stay visible. */
        struct fs_request_scope diagnostic; fs_request_enter(&diagnostic,0);
        e=bot(d,req,6,true,sense,size,&got,BOT_STRICT);
        fs_request_leave(&diagnostic);
        if (e==1 && size!=USB_STORAGE_SENSE_BYTES) {
            s->quirks=(s->quirks & ~(uint32_t)US_FL_SANE_SENSE) | US_FL_BAD_SENSE;
            klog("[usb-storage] quirk addr=%u flag=bad_sense source=auto",d->address);
            continue;
        }
        break;
    }
    unsigned code=sense[0]&0x7f;
    if (e) return fault(d,"sense",false);
    if ((code==0x70 || code==0x71) && got>=14) {
        s->sense_key=sense[2]&15; s->asc=sense[12]; s->ascq=sense[13];
    } else if ((code==0x72 || code==0x73) && got>=4) {
        s->sense_key=sense[1]&15; s->asc=sense[2]; s->ascq=sense[3];
    } else if (strict) return fault(d,"sense",false);
    else { s->sense_key=0; s->asc=0; s->ascq=0; return 0; }
    if (sense[7]>USB_STORAGE_SENSE_BYTES-8 && !(s->quirks & (US_FL_SANE_SENSE|US_FL_BAD_SENSE)) &&
        (sense[0]&0x7c)==0x70) {
        s->quirks|=US_FL_SANE_SENSE;
        klog("[usb-storage] quirk addr=%u flag=sane_sense source=auto length=%u",d->address,sense[7]+8u);
    }
    return 0;
}
static int command_policy(struct usb_device *d, const uint8_t *cdb, unsigned len,
                          bool in, void *data, unsigned bytes, unsigned *transferred, enum bot_policy policy)
{
    int e=bot(d,cdb,len,in,data,bytes,transferred,policy);
    if (e==BOT_RETRY_READ) {
        /* f1-96b: reset recovery restored framing. A batch steps down the
         * ladder instead of a same-size retry: a NAK timeout reaches here
         * only after the HC engine retried the same TD chain once. A single
         * sector keeps the f1-74 reset-qualified retry. */
        if (policy==BOT_READ_BATCH) return BOT_FALLBACK;
        klog("[usb-storage] retry addr=%u cmd=%02x attempt=2",d->address,cdb[0]);
        e=bot(d,cdb,len,in,data,bytes,transferred,BOT_STRICT);
    }
    struct usb_storage *s=&d->storage;
    if (!e && cdb[0]==0x35 && (s->quirks & US_FL_SENSE_AFTER_SYNC)) {
        /* usb_stor_invoke_transport: "Some devices (Kindle) require another
         * command after SYNC CACHE"; empty sense keeps the command good. */
        struct usb_storage_trace synced=s->trace;
        e=request_sense(d,false);
        if (e) return e;
        s->trace=synced;
        if (!s->sense_key && !s->asc && !s->ascq) return 0;
        klog("[usb-storage] scsi addr=%u cmd=%02x sense=%02x/%02x/%02x after=sync",
             d->address,cdb[0],s->sense_key,s->asc,s->ascq);
        return -FS_EIO;
    }
    if (e!=1) return e;
    struct usb_storage_trace failed=s->trace;
    trace_record(d,"command_failed","csw_status");
    e=request_sense(d,true);
    if (e) return e;
    s->trace=failed;
    klog("[usb-storage] scsi addr=%u cmd=%02x sense=%02x/%02x/%02x",
         d->address,cdb[0],s->sense_key,s->asc,s->ascq);
    if (s->published && (s->sense_key==6 || (s->sense_key==2 && s->asc==0x3a)))
        return fault(d,"media_changed",false);
    if (policy==BOT_FIRST_INQUIRY && live(d)) {
        first_fault(d,"inquiry_failed");
        if (!reset_recovery(d) && live(d)) return BOT_RETRY_INQUIRY;
        return fault(d,"reset_recovery",false);
    }
    /* f1-96: a batch whose data stage was STALLed, or which the device
     * rejected as ILLEGAL REQUEST (an invalid CDB field such as the length),
     * steps down the transfer ladder. The pipe was cleared before CSW. */
    if (policy==BOT_READ_BATCH && (s->trace.data_stalled || s->sense_key==5) && live(d)) {
        s->trace.fault_reason=s->trace.data_stalled ? "data_stall" : "illegal_request";
        return BOT_FALLBACK;
    }
    return -FS_EIO;
}
static int command_result(struct usb_device *d, const uint8_t *cdb, unsigned len,
                          bool in, void *data, unsigned bytes, unsigned *transferred)
{ return command_policy(d,cdb,len,in,data,bytes,transferred,
    in && cdb[0]==0x28 ? BOT_READ_RETRY : BOT_STRICT); }
static int command(struct usb_device *d, const uint8_t *cdb, unsigned len,
                   bool in, void *data, unsigned bytes)
{ return command_result(d,cdb,len,in,data,bytes,0); }
static int ready(struct usb_device *d)
{ uint8_t cdb[6]={0}; return command(d,cdb,6,false,0,0); }
static int flush_locked(struct usb_device *d)
{ uint8_t cdb[10]={0x35}; return command(d,cdb,10,false,0,0); }
/* f1-96b: one ladder step down from the failed command length: more than
 * USB_STORAGE_FALLBACK_SECTORS sectors drop to that size, a shorter command
 * to one sector. The device keeps the lowered length (as for f1-96's STALL
 * fallback); a re-plug starts a new device record at the negotiated size. */
static void transfer_fallback(struct usb_device *d, uint8_t cmd, uint64_t lba, uint32_t sectors,
                              const char *reason, bool resend)
{
    struct usb_storage *s=&d->storage;
    uint32_t from=s->max_sectors ? s->max_sectors : 1;
    uint32_t to=sectors>USB_STORAGE_FALLBACK_SECTORS ? USB_STORAGE_FALLBACK_SECTORS : 1;
    if (to>from) to=from;
    klog("[usb-storage] max_sectors addr=%u cmd=%02x lba=%llu sectors=%u from=%u to=%u reason=%s resend=%u fallbacks=%u",
         d->address,cmd,(unsigned long long)lba,sectors,from,to,reason ? reason : "unknown",resend,++s->transfer_fallbacks);
    s->max_sectors=to;
    if (s->read_qualified>to) s->read_qualified=to;
}
static int block_take(struct usb_device *d)
{
    int e=request_check(d,0,"host_wait");
    if (e) return e;
    uint32_t left=blk_request_remaining_ms ? blk_request_remaining_ms() : UINT32_MAX;
    uint64_t request_end=left==UINT32_MAX ? 0 : d->host->io.now(d->host->io.cookie)+left;
    uint64_t check=hardware_check_io_deadline ? hardware_check_io_deadline() : 0;
    if (request_end && (!check || request_end<check)) check=request_end;
    uint64_t bind=d->storage.bind_deadline-USB_BIND_FINISH_MS;
    if (d->storage.binding && (!check || bind<check)) check=bind;
    if (!check) { usb_host_take(d->host); return 0; }
    if (usb_host_take_until(d->host,check)) return 0;
    e=request_check(d,0,"host_wait");
    return e ? e : fault(d,d->storage.binding ? "bind_deadline" : "io_deadline",false);
}
static int block_media(struct blkdev *b)
{
    struct usb_device *d=b->ctx;
    int e=block_take(d); if (e) return e;
    e=ready(d);
    if (e && !request_error(e) && d->storage.published && !b->quarantined) e=fault(d,"readiness_failed",false);
    if (!e) e=request_check(d,0,"after_csw");
    usb_host_drop(d->host); return e;
}
static int block_flush(struct blkdev *b)
{
    struct usb_device *d=b->ctx;
    int e=block_take(d); if (e) return e;
    e=flush_locked(d);
    if (e && !request_error(e) && !b->quarantined) e=fault(d,"flush_failed",false);
    usb_host_drop(d->host); return e;
}
static int block_io(struct blkdev *b, uint64_t lba, uint32_t count, void *buf, bool write)
{
    int e=blkdev_range(b,lba,count);
    struct usb_device *d=b->ctx; struct usb_storage *s=&d->storage;
    /* READ(10)/WRITE(10) carry a 32-bit LBA; sd switches every command to
     * READ(16)/WRITE(16) once the capacity exceeds 0xffffffff blocks. */
    if (e || !buf || count>BLKDEV_READ_SECTORS ||
        (!s->use_16_for_rw && (lba>UINT32_MAX || count>UINT32_MAX-lba+1ull)))
        return e ? e : -FS_EINVAL;
    struct blk_request *request=s->requests.active;
    if (request) {
        request->pages[0]=(struct blk_page){.physical=d->host->dma_phys,.bytes=USB_DMA_BYTES,
            .pin=&d->host->storage_pin};
        request->page_count=1; request->pin_owner=&d->host->storage_pin;
    }
    e=block_take(d); if (e) return e;
    e=blkdev_range(b,lba,count);
    if (!e && (!s->online || s->ejected)) e=-FS_EIO;
    if (!e && write && (!blkdev_durable(b) || s->write_protected)) e=-FS_EROFS;
    if (!e) {
        e=ready(d); /* observe unit attention before issuing READ/WRITE */
        if (e && !request_error(e) && s->published && !b->quarantined) e=fault(d,"readiness_failed",false);
    }
    bool lowered=false;
    if (!e) {
        if (!write && s->binding) {
            s->bind_read_requests++; s->bind_read_sectors+=count;
            if (count>s->bind_read_max) s->bind_read_max=count;
        }
        /* f1-96: one READ/WRITE per negotiated transfer. A WRITE never
         * exceeds a length this medium already completed as a READ.
         * fx-usbstick: sd_setup_read_write_cmnd picks READ(16)/WRITE(16)
         * when use_16_for_rw is set (SBC-3 5.16/5.37: 64-bit LBA, 32-bit
         * length), READ(10)/WRITE(10) otherwise. */
        uint8_t cmd=write ? (s->use_16_for_rw ? 0x8a : 0x2a) : (s->use_16_for_rw ? 0x88 : 0x28);
        uint32_t done=0, n=0;
        while (!e && done<count) {
            uint32_t limit=s->max_sectors ? s->max_sectors : 1;
            if (write && limit>s->read_qualified) limit=s->read_qualified ? s->read_qualified : 1;
            n=count-done; if (n>limit) n=limit;
            uint64_t at=lba+done;
            /* Linux v6.12 drivers/usb/storage/scsiglue.c device_configure
             * sets last_sector_bug for every USB disk, and drivers/scsi/sd.c
             * sd_setup_read_write_cmnd ("Some SD card readers can't handle
             * accesses which touch the last one or two logical blocks")
             * never lets a command cross capacity - SD_LAST_BUGGY_SECTORS
             * (8, drivers/scsi/sd.h): up to that threshold in one command,
             * beyond it one block per command. */
            if (b->capacity>USB_STORAGE_LAST_BUGGY_SECTORS) {
                uint64_t threshold=b->capacity-USB_STORAGE_LAST_BUGGY_SECTORS;
                if (at+n>threshold) n=at<threshold ? (uint32_t)(threshold-at) : 1;
            }
            uint8_t cdb[16]={cmd}; unsigned clen=10;
            if (s->use_16_for_rw) { put64(cdb+2,at); put32(cdb+10,n); clen=16; }
            else { put32(cdb+2,(uint32_t)at); cdb[7]=(uint8_t)(n>>8); cdb[8]=(uint8_t)n; }
            e=command_policy(d,cdb,clen,!write,(uint8_t *)buf+done*512u,n*512u,0,
                write ? BOT_STRICT : n>1 ? BOT_READ_BATCH : BOT_READ_RETRY);
            if (e==BOT_FALLBACK) {
                transfer_fallback(d,cmd,at,n,s->trace.fault_reason,true);
                lowered=true; e=0; continue;
            }
            if (cmd==0x28 && (s->quirks & US_FL_INITIAL_READ10)) {
                /* usb_stor_invoke_transport US_FL_INITIAL_READ10: the first
                 * READ(10) of a binding, and a READ(10) failing (CHECK
                 * CONDITION, device still online) after one that worked,
                 * are issued once more. */
                if (!e) s->read10_worked=true;
                else if (e==-FS_EIO && !b->quarantined && s->online && s->read10_worked) {
                    s->read10_worked=false; s->read10_redo=true;
                }
                if (s->read10_redo && (!e || (e==-FS_EIO && !b->quarantined && s->online))) {
                    s->read10_redo=false;
                    klog("[usb-storage] redo_read10 addr=%u lba=%llu sectors=%u result=%d",
                         d->address,(unsigned long long)at,n,e);
                    e=0; continue;
                }
            }
            if (!e) {
                if (!write && n>s->read_qualified) s->read_qualified=n;
                done+=n;
            }
        }
        /* An issued write is never resent; a multi-sector failure still
         * records the next ladder size for this device's diagnostics. */
        if (e && !request_error(e) && write && n>1 && s->max_sectors>1) {
            transfer_fallback(d,cmd,lba+done,n,s->trace.data_stalled ? "data_stall" :
                s->trace.fault_reason ? s->trace.fault_reason : s->trace.csw_status ? "csw_status" : "write_failed",false);
            lowered=true;
        }
        /* fx-17: a READ/WRITE the device ended with CHECK CONDITION and valid
         * sense (command_policy got here without a transport fault) is a
         * failed command, not a lost device: the request fails, the medium
         * stays mounted (SBC-3 sense keys; Linux sd completes the request
         * with an error and keeps the disk). DATA PROTECT (7/27/xx) means
         * write protection: later writes are refused with EROFS. Transport,
         * medium-change and readiness faults still quarantine above. */
        if (e==-FS_EIO && !b->quarantined && s->online && live(d)) {
            if (write && s->sense_key==7) {
                s->write_protected=true; b->write=0; b->flush=0; b->write_cache_state=BLKDEV_CACHE_UNKNOWN;
                e=-FS_EROFS;
            }
            s->command_errors++;
            klog("[usb-storage] command_error addr=%u cmd=%02x lba=%llu sectors=%u sense=%02x/%02x/%02x result=%d errors=%u state=online",
                 d->address,cmd,(unsigned long long)(lba+done),n,s->sense_key,s->asc,s->ascq,e,s->command_errors);
        } else if (e && !request_error(e) && !b->quarantined) e=fault(d,write ? "write_failed" : "read_failed",false);
    }
    if (!e && !write) e=request_check(d,s->use_16_for_rw ? 0x88 : 0x28,"after_csw");
    usb_host_drop(d->host);
    /* Outside the host reservation: the queue then issues commands of the
     * lowered ladder size (8 sectors, then one). */
    if (lowered) {
        uint32_t bytes=(s->max_sectors ? s->max_sectors : 1)*512u;
        blk_queue_set_limits(&s->requests,bytes,bytes);
    }
    return e;
}
static int block_read(struct blkdev *b,uint64_t lba,uint32_t n,void *buf)
{ return block_io(b,lba,n,buf,false); }
static int block_write(struct blkdev *b,uint64_t lba,uint32_t n,const void *buf)
{ return block_io(b,lba,n,(void *)buf,true); }
/* Preserve the f1-81 public BOT facade's 128-sector admission limit. Larger
 * common requests are split by the queue before reaching block_io. */
static int queued_block_read(struct blkdev *b,uint64_t lba,uint32_t n,void *buf)
{ return n>128 ? -FS_EINVAL : blkdev_read(b,lba,n,buf); }
static int queued_block_write(struct blkdev *b,uint64_t lba,uint32_t n,const void *buf)
{ return n>128 ? -FS_EINVAL : blkdev_write(b,lba,n,buf); }
static bool bind_cancel(void *ctx)
{
    struct usb_device *d=ctx;
    return usb_expired(d->host,d->storage.bind_deadline-USB_BIND_FINISH_MS) ||
           !d->host->ready || d->host->quarantined;
}
static void bind_pause(void *ctx)
{ struct usb_device *d=ctx; d->host->io.sleep(d->host->io.cookie,1); }
static void bind_stage_finish(struct usb_device *d, int result)
{
    struct usb_storage *s=&d->storage;
    if (!s->bind_stage_active) return;
    klog("[usb-storage] stage=%s addr=%u elapsed_ms=%llu result=%d",s->bind_stage,d->address,
         d->host->io.now(d->host->io.cookie)-s->bind_stage_started_ms,result);
    s->bind_stage_active=false;
}
static void bind_stage_begin(struct usb_device *d, const char *name)
{
    bind_stage_finish(d,0);
    struct usb_storage *s=&d->storage;
    s->bind_stage=name; s->bind_stage_started_ms=d->host->io.now(d->host->io.cookie);
    s->bind_stage_active=true;
    klog("[usb-storage] stage=%s addr=%u",name,d->address);
}
/* Each stage enters without a reservation and leaves owning one. The caller
 * checks the return and owns nothing on failure. No log/VFS -> host cycle. */
static int bind_stage(struct usb_device *d, const char *name)
{
    struct usb_host *h=d->host;
    if (d->storage.bind_reserved) { usb_host_drop(h); d->storage.bind_reserved=false; } /* only the current attach owner calls here */
    bind_stage_begin(d,name);
    if (bind_cancel(d) || !usb_host_take_until(h,d->storage.bind_deadline-USB_BIND_FINISH_MS)) {
        d->storage.trace.result=-USB_ETIMEDOUT;
        return fault(d,"bind_deadline",false);
    }
    d->storage.bind_reserved=true; return 0;
}
/* fx-usbstick: usb.c storage_probe -> usb_stor_probe1 (get_device_info,
 * get_transport, get_protocol) -> usb_stor_probe2, before any command. The
 * interface usb_parse_config bound is class 08h, subclass 06h (transparent
 * SCSI), protocol 50h (bulk-only). 0, or -FS_ENXIO when Linux would not
 * claim the interface (the caller leaves it unbound, not quarantined).
 *
 * US_FL_* flags honoured, where Linux v6.12 acts on them: IGNORE_DEVICE
 * (here), SINGLE_LUN and SCM_MULT_TARG (no GET MAX LUN; LUN 0, target 0),
 * FIX_INQUIRY (fake_inquiry), FIX_CAPACITY, CAPACITY_HEURISTICS and
 * CAPACITY_OK (read_capacity, vendor default in probe_storage),
 * NO_READ_CAPACITY_16 and NEEDS_CAP16 (read_capacity), IGNORE_RESIDUE and
 * BULK_IGNORE_TAG and BULK32 and GO_SLOW (bot), SANE_SENSE and BAD_SENSE
 * (request_sense), SENSE_AFTER_SYNC (command_policy), NO_WP_DETECT and
 * ALWAYS_SYNC (write_protect_flag; ALWAYS_SYNC's wce_default_on is covered
 * by the SYNCHRONIZE CACHE probe), MAX_SECTORS_64 and MAX_SECTORS_MIN
 * (probe_storage), INITIAL_READ10 (block_io). No effect here, because the
 * driver never sends what the flag guards against: NOT_LOCKABLE (PREVENT
 * ALLOW MEDIUM REMOVAL), BROKEN_FUA (FUA), NO_ATA_1X (ATA pass-through),
 * NO_REPORT_OPCODES, NO_REPORT_LUNS, NO_SAME (WRITE SAME),
 * NO_READ_DISC_INFO (optical units only); IGNORE_UAS (no UAS driver);
 * MAX_SECTORS_240 (the limit is already 128); WRITE_CACHE (sd's cache-type
 * default, replaced by the bind-time SYNCHRONIZE CACHE probe of fx-17b);
 * NEED_OVERRIDE (only silences a Linux log line). */
static int storage_claim(struct usb_device *d)
{
    struct usb_storage *s=&d->storage;
    int entry=usb_storage_quirk_match(d->vendor,d->product,s->bcd_device,d->class_code,USB_SC_SCSI,USB_PR_BULK);
    s->quirk_entry=(int16_t)entry;
    if (entry<0) {
        klog("[usb-storage] unclaimed addr=%u vid:pid=%04x:%04x bcd=%04x class=%02x reason=no_id_match",
             d->address,d->vendor,d->product,s->bcd_device,d->class_code);
        return -FS_ENXIO;
    }
    const struct usb_device_id *id=&usb_storage_usb_ids[entry];
    const struct us_unusual_dev *u=&us_unusual_dev_list[entry];
    s->subclass=u->useProtocol==USB_SC_DEVICE ? USB_SC_SCSI : u->useProtocol;
    s->protocol=u->useTransport==USB_PR_DEVICE ? USB_PR_BULK : u->useTransport;
    /* usb_stor_adjust_quirks applies the quirks= module parameter, which
     * CiukiOS does not have. */
    s->quirks=id->driver_info;
    bool device_entry=!!(id->match_flags & USB_DEVICE_ID_MATCH_VENDOR);
    klog("[usb-storage] quirks addr=%u vid:pid=%04x:%04x bcd=%04x entry=%d kind=%s subclass=%02x protocol=%02x flags=%08x init=%s",
         d->address,d->vendor,d->product,s->bcd_device,entry,device_entry ? "unusual_dev" : "usual_dev",
         s->subclass,s->protocol,s->quirks,u->initFunction ? u->initFunction : "none");
    if (device_entry)
        klog("[usb-storage] unusual_dev addr=%u vendor=\"%s\" product=\"%s\" range=%04x-%04x",
             d->address,u->vendorName,u->productName,id->bcdDevice_lo,id->bcdDevice_hi);
    if (s->quirks & US_FL_IGNORE_DEVICE) {
        klog("[usb-storage] unclaimed addr=%u vid:pid=%04x:%04x reason=ignore_device",d->address,d->vendor,d->product);
        return -FS_ENXIO;
    }
    /* get_transport/get_protocol: this driver implements the bulk-only
     * transport with the transparent SCSI and RBC command sets only
     * (usb_stor_transparent_scsi_command); CB/CBI, the pad-to-12 sets
     * (8020i, 8070i, QIC-157), UFI and the subdriver transports are not
     * ported, and Linux without a transport leaves the interface unbound
     * (usb_stor_probe2 -ENXIO). */
    if (s->protocol!=USB_PR_BULK || (s->subclass!=USB_SC_SCSI && s->subclass!=USB_SC_RBC)) {
        klog("[usb-storage] unclaimed addr=%u vid:pid=%04x:%04x reason=unsupported_transport subclass=%02x protocol=%02x",
             d->address,d->vendor,d->product,s->subclass,s->protocol);
        return -FS_ENXIO;
    }
    /* "This flag is only needed when we're in high-speed". */
    if (!d->high_speed) s->quirks&=~(uint32_t)US_FL_GO_SLOW;
    s->cbw_length=s->quirks & US_FL_BULK32 ? 32 : 31;
    /* usb_stor_probe2: US_FL_INITIAL_READ10 sets US_FLIDX_REDO_READ10. */
    s->read10_redo=!!(s->quirks & US_FL_INITIAL_READ10); s->read10_worked=false;
    s->csw_signature=0; s->use_16_for_rw=false; s->max_lun=0; s->scsi_level=0;
    return 0;
}
/* usb.c fill_inquiry_response for US_FL_FIX_INQUIRY: the INQUIRY is not
 * sent; vendor and product come from the unusual_devs.h entry and the
 * revision from bcdDevice. */
static void fake_inquiry(struct usb_device *d, uint8_t *data)
{
    static const uint8_t head[8]={0x00,0x80,0x02,0x02,0x1F,0x00,0x00,0x00};
    const struct us_unusual_dev *u=&us_unusual_dev_list[d->storage.quirk_entry];
    uint16_t bcd=d->storage.bcd_device;
    memcpy(data,head,sizeof(head)); memset(data+8,' ',28);
    size_t n=u->vendorName ? strlen(u->vendorName) : 0; memcpy(data+8,u->vendorName,n<8 ? n : 8);
    n=u->productName ? strlen(u->productName) : 0; memcpy(data+16,u->productName,n<16 ? n : 16);
    data[32]=(uint8_t)('0'+((bcd>>12)&15)); data[33]=(uint8_t)('0'+((bcd>>8)&15));
    data[34]=(uint8_t)('0'+((bcd>>4)&15)); data[35]=(uint8_t)('0'+(bcd&15));
}
static void inquiry_text(char *out, const uint8_t *in, unsigned n, unsigned got, unsigned at)
{
    unsigned k=0;
    for (unsigned i=0;i<n && at+i<got;i++) out[k++]=in[at+i]>=0x20 && in[at+i]<0x7f && in[at+i]!='"' ? (char)in[at+i] : '?';
    while (k && out[k-1]==' ') k--;
    out[k]=0;
}
/* Is the last command's CHECK CONDITION MEDIUM NOT PRESENT (sd.c
 * media_not_present: UNIT ATTENTION or NOT READY, ASC 3Ah)? */
static bool medium_absent(const struct usb_storage *s)
{ return (s->sense_key==6 || s->sense_key==2) && s->asc==0x3a; }
/* One scsi_execute_cmd(TEST UNIT READY) of sd_spinup_disk: any CHECK
 * CONDITION except MEDIUM NOT PRESENT is retried up to three times
 * (its failure_defs). 0, a quarantining fault, or -FS_EIO with sense. */
static int spinup_tur(struct usb_device *d)
{
    struct usb_storage *s=&d->storage;
    int e=0;
    for (unsigned retry=0;retry<=3;retry++) {
        if (bind_cancel(d)) return fault(d,"bind_deadline",false);
        e=ready(d);
        if (!e || s->block.quarantined || medium_absent(s)) break;
    }
    return e;
}
#define USB_STORAGE_SPINUP_POLL_MS 1000u /* sd_spinup_disk msleep(1000) */
/* sd_spinup_disk within the bind deadline: NOT READY (except the "manual
 * intervention", standby, unavailable, sanitize and depopulation states)
 * sends one START STOP UNIT (IMMED, START) and polls every second for up to
 * 100 s; UNIT ATTENTION 28h (not ready to ready change) polls every second
 * for up to 5 s; MEDIUM NOT PRESENT and other sense stop polling. Linux
 * then reads the capacity anyway and finds no medium; this driver refuses
 * a unit that never became ready. The poll count bounds a frozen clock. */
static int spinup(struct usb_device *d)
{
    struct usb_storage *s=&d->storage;
    bool spintime=false; uint64_t expire=0;
    for (unsigned polls=0;;polls++) {
        int e=spinup_tur(d);
        if (!e || s->block.quarantined) return e;
        if (medium_absent(s)) {
            klog("[usb-storage] no_medium addr=%u sense=%02x/%02x/%02x",d->address,s->sense_key,s->asc,s->ascq);
            return fault(d,"no_medium",false);
        }
        uint64_t now=d->host->io.now(d->host->io.cookie);
        if (s->sense_key==2) {
            if (s->asc==4 && (s->ascq==3 || s->ascq==0x0b || s->ascq==0x0c || s->ascq==0x1b ||
                              s->ascq==0x24 || s->ascq==0x25)) break;
            if (!spintime) {
                uint8_t start[6]={0x1b,1,0,0,1,0};
                klog("[usb-storage] spinup addr=%u sense=%02x/%02x/%02x start_stop=1",
                     d->address,s->sense_key,s->asc,s->ascq);
                (void)command(d,start,6,false,0,0); /* Linux ignores its result */
                if (s->block.quarantined) return -FS_EIO;
                expire=now+100000u; spintime=true;
            }
        } else if (s->sense_key==6 && s->asc==0x28) {
            if (!spintime) { expire=now+5000u; spintime=true; }
        } else break;
        if (polls>=USB_BIND_TIMEOUT_MS/USB_STORAGE_SPINUP_POLL_MS) break;
        if (bind_cancel(d)) return fault(d,"bind_deadline",false);
        now=d->host->io.now(d->host->io.cookie);
        int64_t left=(int64_t)(s->bind_deadline-USB_BIND_FINISH_MS-now);
        if (left<=0) return fault(d,"bind_deadline",false);
        usb_poll_pause(d->host,left<USB_STORAGE_SPINUP_POLL_MS ? (unsigned)left : USB_STORAGE_SPINUP_POLL_MS);
        if ((int64_t)(d->host->io.now(d->host->io.cookie)-expire)>0) break;
    }
    return fault(d,"not_ready",false);
}
/* sd.c read_capacity_10: MEDIUM NOT PRESENT is final, UNIT ATTENTION 29h
 * (reset) is retried up to READ_CAPACITY_RETRIES_ON_RESET (10) times, any
 * other failure up to 3 times. 0, -FS_ENXIO (no medium) or a failure. */
static int read_capacity_10(struct usb_device *d, uint64_t *capacity, uint32_t *block)
{
    struct usb_storage *s=&d->storage;
    uint8_t cdb[10]={0x25}, buf[8];
    unsigned resets=0, others=0;
    for (;;) {
        memset(buf,0,sizeof(buf));
        int e=command(d,cdb,10,true,buf,sizeof(buf));
        if (!e) break;
        if (s->block.quarantined) return e;
        if (medium_absent(s)) return -FS_ENXIO;
        if (s->sense_key==6 && s->asc==0x29 ? resets++<10 : others++<3) continue;
        klog("[usb-storage] capacity addr=%u cmd=25 sense=%02x/%02x/%02x result=failed",
             d->address,s->sense_key,s->asc,s->ascq);
        return e;
    }
    uint32_t lba=be32(buf);
    *block=be32(buf+4);
    /* "Some buggy (usb cardreader) devices return an lba of 0xffffffff
     * when the want to report a size of 0" (with NO_READ_CAPACITY_16). */
    *capacity=(s->quirks & US_FL_NO_READ_CAPACITY_16) && lba==UINT32_MAX ? 0 : (uint64_t)lba+1;
    return 0;
}
/* sd.c read_capacity_16 (SBC-3 SERVICE ACTION IN(16) 9Eh/10h, 32-byte
 * parameter data): refused with NO_READ_CAPACITY_16; ILLEGAL REQUEST
 * 20h/24h falls back silently; UNIT ATTENTION 29h is retried up to 10
 * times; three attempts otherwise. The LBA and block length (12 bytes) are
 * required; protection and provisioning fields are not used. */
static int read_capacity_16(struct usb_device *d, uint64_t *capacity, uint32_t *block)
{
    struct usb_storage *s=&d->storage;
    if (s->quirks & US_FL_NO_READ_CAPACITY_16) return -FS_EINVAL;
    uint8_t cdb[16]={0x9e,0x10}, buf[32];
    cdb[13]=sizeof(buf);
    int e; unsigned got=0, retries=3, resets=10;
    do {
        memset(buf,0,sizeof(buf)); got=0;
        e=command_result(d,cdb,16,true,buf,sizeof(buf),&got);
        if (e) {
            if (s->block.quarantined) return e;
            if (medium_absent(s)) return -FS_ENXIO;
            if (s->sense_key==5 && (s->asc==0x20 || s->asc==0x24) && !s->ascq) return -FS_EINVAL;
            if (s->sense_key==6 && s->asc==0x29 && !s->ascq && --resets>0) continue;
        }
        retries--;
    } while (e && retries);
    if (e || got<12) {
        klog("[usb-storage] capacity addr=%u cmd=9e result=%s got=%u",d->address,e ? "failed" : "short",got);
        return -FS_EINVAL;
    }
    *capacity=be64(buf)+1; *block=be32(buf+8);
    return 0;
}
/* sd.c sd_read_capacity. usb-storage sets try_rc_10_first unless
 * US_FL_NEEDS_CAP16 (scsiglue.c), so sd_try_rc16_first is true only for a
 * NEEDS_CAP16 device above SPC-2 (the host takes 16-byte CDBs and has no
 * protection). RC10 reporting 0xffffffff ("Very big device") asks RC16,
 * and an RC16 failure then uses 2^32 blocks. FIX_CAPACITY decrements the
 * count, CAPACITY_HEURISTICS (guess_capacity) decrements an odd count. A
 * block size of 0 is taken as 512; CiukiOS block devices are 512-byte only,
 * so 1024/2048/4096-byte media (which Linux accepts) are refused. */
static int read_capacity(struct usb_device *d)
{
    struct usb_storage *s=&d->storage;
    uint64_t capacity=0; uint32_t block=0; bool adjust=true; const char *source="rc10";
    int e;
    if ((s->quirks & US_FL_NEEDS_CAP16) && s->scsi_level>USB_SCSI_LEVEL_SPC_2) {
        source="rc16";
        e=read_capacity_16(d,&capacity,&block);
        if (e && e!=-FS_ENXIO && !s->block.quarantined) { source="rc10"; e=read_capacity_10(d,&capacity,&block); }
    } else {
        e=read_capacity_10(d,&capacity,&block);
        if (!e && capacity>UINT32_MAX) {
            uint32_t old=block;
            klog("[usb-storage] capacity addr=%u very_big=1 cmd=9e",d->address);
            source="rc16";
            e=read_capacity_16(d,&capacity,&block);
            if (e && e!=-FS_ENXIO && !s->block.quarantined) {
                /* "Using 0xffffffff as device size" */
                capacity=(uint64_t)UINT32_MAX+1; block=old; adjust=false; source="rc10_max"; e=0;
            }
        }
    }
    if (e==-FS_ENXIO) {
        klog("[usb-storage] no_medium addr=%u sense=%02x/%02x/%02x stage=capacity",d->address,s->sense_key,s->asc,s->ascq);
        return fault(d,"no_medium",false);
    }
    if (e) return s->block.quarantined ? e : fault(d,"capacity_failed",false);
    uint64_t reported=capacity;
    if (adjust && ((s->quirks & US_FL_FIX_CAPACITY) || ((s->quirks & US_FL_CAPACITY_HEURISTICS) && (capacity & 1))))
        capacity--;
    if (!block) block=512; /* "Sector size 0 reported, assuming 512." */
    klog("[usb-storage] capacity addr=%u sectors=%llu reported=%llu block=%u source=%s cdb=%u quirks=%08x",
         d->address,(unsigned long long)capacity,(unsigned long long)reported,block,source,
         capacity>UINT32_MAX ? 16u : 10u,s->quirks);
    if (block!=512 || !capacity) return fault(d,"sector_size_or_capacity",false);
    s->block.capacity=capacity;
    s->use_16_for_rw=capacity>UINT32_MAX;
    return 0;
}
/* sd_read_write_protect_flag with use_192_bytes_for_3f (scsiglue.c: "Many
 * disks only accept MODE SENSE transfer lengths of 192 bytes (that's what
 * Windows uses)"): one MODE SENSE, DBD=0, page 3Fh, 192 bytes, via
 * scsi_mode_sense (MODE SENSE(6) for the transparent SCSI subclass,
 * MODE SENSE(10) otherwise, falling back to (6) on invalid opcode; UNIT
 * ATTENTION retried up to SD_MAX_RETRIES (5)). Skipped with NO_WP_DETECT
 * or ALWAYS_SYNC (skip_ms_page_3f). Any failure assumes write enabled. */
static int write_protect_flag(struct usb_device *d)
{
    struct usb_storage *s=&d->storage;
    if (s->quirks & (US_FL_NO_WP_DETECT|US_FL_ALWAYS_SYNC)) {
        klog("[usb-storage] mode_sense addr=%u reason=quirk assume_writable=1",d->address);
        return 0;
    }
    uint8_t mode[192]; bool ten=s->subclass!=USB_SC_SCSI; unsigned attentions=0;
    for (;;) {
        uint8_t cdb[10]={0}; unsigned got=0;
        memset(mode,0,sizeof(mode));
        if (ten) { cdb[0]=0x5a; cdb[2]=0x3f; cdb[8]=sizeof(mode); }
        else { cdb[0]=0x1a; cdb[2]=0x3f; cdb[4]=sizeof(mode); }
        int e=command_policy(d,cdb,ten ? 10 : 6,true,mode,sizeof(mode),&got,BOT_OPTIONAL_MODE);
        if (!e) {
            unsigned at=ten ? 3 : 2; /* device-specific parameter (SPC-4 7.5.5) */
            if (got>at) s->write_protected=!!(mode[at]&0x80);
            else klog("[usb-storage] mode_sense addr=%u reason=short got=%u assume_writable=1",d->address,got);
            return 0;
        }
        if (e==BOT_MODE_UNAVAILABLE) {
            klog("[usb-storage] mode_sense addr=%u reason=stalled assume_writable=1",d->address);
            return 0;
        }
        if (s->block.quarantined) return e;
        if (ten && s->sense_key==5 && s->asc==0x20 && !s->ascq) { ten=false; continue; }
        if (s->sense_key==6 && attentions++<5) continue;
        klog("[usb-storage] mode_sense addr=%u reason=check_condition sense=%02x/%02x/%02x assume_writable=1",
             d->address,s->sense_key,s->asc,s->ascq);
        return 0;
    }
}
static int probe_storage(struct usb_device *d)
{
    struct usb_storage *s=&d->storage;
    if (!s->bound || !s->in || !s->out || d->low_speed) return -FS_EINVAL;
    blk_queue_init(&s->requests,"usb-storage",128u*512u);
    /* f1-96: transfer length is host policy; Windows uses 128 sectors and
     * Linux 240 for USB mass storage, and no VPD page is requested (Linux
     * skips them for usb-storage). One full-speed 64 KiB command (~65 ms)
     * cannot meet the C3 reader budget, so the queue limit is pinned. A
     * host without a chained bulk engine (OHCI: one packet per pass, about
     * 1 s per 64 KiB) keeps the one-page command of the former floor. */
    unsigned host_max=d->host->ops->bulk ? BLKDEV_READ_SECTORS : BLKREQ_MIN_COMMAND_BYTES/512u;
    s->max_sectors=USB_STORAGE_MAX_SECTORS<host_max ? USB_STORAGE_MAX_SECTORS : host_max;
    /* fx-usbstick: scsiglue.c device_configure, US_FL_MAX_SECTORS_64 (64
     * sectors) and US_FL_MAX_SECTORS_MIN (PAGE_SIZE >> 9). MAX_SECTORS_240
     * cannot raise the 128-sector limit. */
    if (s->quirks & (US_FL_MAX_SECTORS_64|US_FL_MAX_SECTORS_MIN)) {
        unsigned limit=s->quirks & US_FL_MAX_SECTORS_MIN ? 4096u/512u : 64u;
        if (s->max_sectors>limit) s->max_sectors=limit;
    }
    s->read_qualified=1; s->transfer_fallbacks=0;
    blk_queue_set_limits(&s->requests,s->max_sectors*512u,s->max_sectors*512u);
    s->block=(struct blkdev){.read=queued_block_read,.write=queued_block_write,
        .request_read=block_read,.request_write=block_write,.queue=&s->requests,.media_check=block_media,
        .sector_size=512,.ctx=d,.media_generation=gen_alloc()};
    if (bind_stage(d,"max_lun")) return -FS_EIO;
    /* usb.c usb_stor_scan_dwork: GET MAX LUN for bulk-only devices unless
     * US_FL_SINGLE_LUN or US_FL_SCM_MULT_TARG; usb_stor_Bulk_max_lun uses
     * 0 when the request fails in any way or reports more than 15. */
    if (s->quirks & (US_FL_SINGLE_LUN|US_FL_SCM_MULT_TARG)) {
        s->trace=(struct usb_storage_trace){.stage="max_lun"};
        klog("[usb-storage] interface=%u addr=%u max_lun=0 selected=0 source=quirk",s->interface,d->address);
    } else {
        uint8_t lun=0;
        s->trace=(struct usb_storage_trace){.stage="max_lun",.expected=1};
        int e=usb_control(d,0xa1,0xfe,0,s->interface,&lun,1);
        s->trace.result=e; s->trace.actual=e>0 ? (unsigned)e : 0; s->trace.packet=d->packet_trace;
        s->trace.port_status=raw_port(d);
        s->max_lun=e>0 && lun<16 ? lun : 0;
        klog("[usb-storage] interface=%u addr=%u max_lun=%u selected=0 result=%d reported=%u",
             s->interface,d->address,s->max_lun,e,e>0 ? lun : 0u);
    }
    uint8_t inquiry[36]={0}, cdb[10]={0x12,0,0,0,36,0};
    unsigned got=0;
    int e;
    if (bind_stage(d,"inquiry")) return -FS_EIO;
    if (s->quirks & US_FL_FIX_INQUIRY) {
        /* usb_stor_control_thread: "Faking INQUIRY command". */
        fake_inquiry(d,inquiry); got=sizeof(inquiry); e=0;
    } else {
        e=command_policy(d,cdb,6,true,inquiry,sizeof(inquiry),&got,BOT_FIRST_INQUIRY);
        if (e==BOT_RETRY_INQUIRY) {
            bind_stage_finish(d,e);
            klog("[usb-storage] retry addr=%u cmd=12 attempt=2",d->address);
            if (bind_stage(d,"inquiry")) return -FS_EIO;
            e=command_result(d,cdb,6,true,inquiry,sizeof(inquiry),&got);
        }
    }
    if (e) return s->block.quarantined ? e : fault(d,"inquiry_failed",false);
    /* Only the fixed header is consumed; short IN is legal with a passed
     * CSW and consistent residue. Never infer missing capability bytes. */
    if (got<5) return fault(d,"short_inquiry",false);
    if ((inquiry[0]&0x1f)!=0 || (inquiry[0]&0xe0)) return fault(d,"unsupported_lun",false);
    /* scsi_scan.c scsi_add_lun: scsi_level from the INQUIRY version. */
    unsigned level=inquiry[2]&0x0f;
    if (level>=2 || (level==1 && (inquiry[3]&0x0f)==1)) level++;
    s->scsi_level=(uint8_t)level;
    /* scsiglue.c device_configure, TYPE_DISK: CAPACITY_HEURISTICS for the
     * Nokia, Nikon, Pentax and Motorola vendor IDs unless FIX_CAPACITY or
     * CAPACITY_OK; SANE_SENSE above SPC-2 unless BAD_SENSE. */
    switch (d->vendor) {
    case 0x0421: case 0x04b0: case 0x0a17: case 0x22b8:
        if (!(s->quirks & (US_FL_FIX_CAPACITY|US_FL_CAPACITY_OK))) s->quirks|=US_FL_CAPACITY_HEURISTICS;
        break;
    }
    if (s->scsi_level>USB_SCSI_LEVEL_SPC_2 && !(s->quirks & US_FL_BAD_SENSE)) s->quirks|=US_FL_SANE_SENSE;
    {
        char vendor[9], product[17], revision[5];
        inquiry_text(vendor,inquiry,8,got,8); inquiry_text(product,inquiry,16,got,16);
        inquiry_text(revision,inquiry,4,got,32);
        klog("[usb-storage] inquiry addr=%u type=%02x rmb=%u version=%02x scsi_level=%u vendor=\"%s\" product=\"%s\" rev=\"%s\" source=%s quirks=%08x",
             d->address,inquiry[0]&0x1f,inquiry[1]>>7,inquiry[2],s->scsi_level,vendor,product,revision,
             s->quirks & US_FL_FIX_INQUIRY ? "fix_inquiry" : "device",s->quirks);
    }
    /* sd_spinup_disk (see spinup). */
    if (bind_stage(d,"ready")) return -FS_EIO;
    e=spinup(d);
    if (e) return s->block.quarantined ? e : fault(d,"not_ready",false);
    if (bind_stage(d,"capacity")) return -FS_EIO;
    e=read_capacity(d); if (e) return e;
    /* A successful SYNCHRONIZE CACHE qualifies the durability callback.
     * Unknown/unsupported flush keeps the FAT mount read-only. */
    if (bind_stage(d,"flush")) return -FS_EIO;
    e=flush_locked(d);
    if (!e) { s->block.write_cache_state=BLKDEV_CACHE_ENABLED; s->block.request_flush=block_flush; s->block.flush=blkdev_flush; }
    else if (s->block.quarantined) return e;
    else if (s->sense_key==5) {
        /* fx-17b: ILLEGAL REQUEST (5/20 invalid opcode, 5/24 invalid field):
         * the stick has no SYNCHRONIZE CACHE. Like Linux sd ("Assuming
         * drive cache: write through"), treat it as write-through: each
         * WRITE(10) is complete when its CSW reports success, nothing is
         * held in a host write cache (removable FAT is write_through) and
         * no flush is ever sent. A device that buffers writes anyway loses
         * them only on power loss or removal mid-write, as on Windows 98,
         * which never flushes removable media. */
        s->block.write_cache_state=BLKDEV_CACHE_DISABLED; s->block.flush=0; s->block.request_flush=0;
        s->write_through=true;
        klog("[usb-storage] flush addr=%u result=unsupported sense=%02x/%02x/%02x cache=write_through",
             d->address,s->sense_key,s->asc,s->ascq);
        e=0;
    }
    bind_stage_finish(d,e);
    /* MODE SENSE header reports write protection for transparent SCSI.
     * Its absence does not invent a cache policy; failed writes fail closed. */
    if (bind_stage(d,"mode")) return -FS_EIO;
    e=write_protect_flag(d);
    if (e) return e;
    if (s->write_protected) { s->block.write=0; s->block.flush=0; s->block.write_cache_state=BLKDEV_CACHE_UNKNOWN; }
    bind_stage_finish(d,e);
    s->online=true; d->reason="storage_ready";
    klog("[usb-storage] ready addr=%u sectors=%llu generation=%u mode=%s elapsed_ms=%llu quirks=%08x",
         d->address,(unsigned long long)s->block.capacity,s->block.media_generation,
         !blkdev_durable(&s->block) ? (s->write_protected ? "ro_write_protected" : "ro_no_flush") :
         s->write_through ? "rw_write_through" : "rw_capable",
         d->host->io.now(d->host->io.cookie)-s->bind_started_ms,s->quirks);
    return 0;
}
int usb_storage_attach(struct usb_device *d)
{
    if (!d || !d->host) return -FS_EINVAL;
    struct usb_storage *s=&d->storage;
    int e=storage_claim(d);
    if (e) {
        /* Linux leaves the interface without a driver: no command was sent,
         * the device stays configured and is not quarantined. */
        s->bound=false; d->reason="storage_unclaimed";
        return e;
    }
    /* The engines copy each packet through this resident arena. Their
     * descriptors may remain visible for HID/other devices after media
     * removal, so its token follows the host, never a BOT request's CSW. */
    if (mm_pin && !d->host->storage_pin.ticket) {
        struct mm_pin *pin=&d->host->storage_pin;
        *pin=(struct mm_pin){.generation=d->host->generation,
            .first_pfn=d->host->dma_phys/4096,.pages=USB_DMA_BYTES/4096,
            .address_mask=UINT32_MAX,.alignment=4096,.direction=MM_PIN_BIDIRECTIONAL};
        if (mm_pin(pin)) return -FS_ENOMEM;
    }
    s->binding=true; s->bind_started_ms=d->host->io.now(d->host->io.cookie);
    s->bind_deadline=s->bind_started_ms+USB_BIND_TIMEOUT_MS; s->bind_stage_active=false;
    e=probe_storage(d);
    if (!e) e=blk_queue_start(&s->requests);
    bind_stage_finish(d,e);
    if (s->bind_reserved) { usb_host_drop(d->host); s->bind_reserved=false; }
    /* Keep the same deadline until usb_storage_service publishes the mount. */
    if (e) {
        s->block.quarantined=true; s->online=false; d->quarantined=true;
        s->binding=false;
    }
    return e;
}
void usb_storage_detach(struct usb_device *d)
{
    if (!d->storage.bound) return;
    d->storage.block.quarantined=true; d->storage.online=false;
    blk_queue_cancel_device(d->storage.block.queue,&d->storage.block);
    if (d->storage.block.queue) {
        struct blk_queue *q=d->storage.block.queue;
        fs_lock_take(&q->lock); q->stopped=true; fs_event_wake(&q->changed); fs_lock_drop(&q->lock);
    }
}
void usb_storage_service(struct usb_host *h)
{
    struct storage *store=storage_get();
    if (!store || !store->ready || store->stopped) {
        for (unsigned i=0;i<h->device_count;i++) {
            struct usb_device *d=&h->devices[i];struct usb_storage *s=&d->storage;
            if (!s->binding || !s->online) continue;
            bind_stage_begin(d,"mount");
            int e=fault(d,"mount_unavailable",false);
            bind_stage_finish(d,e);d->quarantined=true;s->binding=false;
        }
        return;
    }
    for (unsigned i=0;i<h->device_count;i++) {
        struct usb_device *d=&h->devices[i]; struct usb_storage *s=&d->storage;
        if (!s->bound) continue;
        if (s->published && s->online && !s->ejected && usb_expired(h,s->next_check)) {
            s->next_check=h->io.now(h->io.cookie)+1000;
            (void)block_media(&s->block);
        }
        if (s->published && (!s->online || s->block.quarantined || !d->present)) {
            storage_remove_removable(store,&s->block,true);
            s->published=false;
            klog("[usb-storage] detached addr=%u reason=%s",d->address,d->reason);
        } else if (s->online && !s->published && !s->ejected) {
            bind_stage_begin(d,"mount");
            int e=bind_cancel(d) ? -FS_EIO :
                storage_add_removable_bounded(store,&s->block,bind_cancel,bind_pause,d);
            if (e) {
                (void)fault(d,bind_cancel(d) ? "bind_deadline" : "mount_failed",false);
                d->quarantined=true;
            } else {
                s->published=true;
                /* Publication is the commit point. Diagnostic output may
                 * exceed the budget but cannot revoke a completed mount. */
                s->binding=false;
                /* fx-17: a writable medium is read-write once published
                 * (Windows 98 removable model; no ownership scan). */
                (void)storage_activate_removable(store,&s->block);
                for (unsigned drive=4;drive<26;drive++) {
                    struct storage_volume *v=&store->volumes[drive];
                    if (!v->present || !v->removable || v->part.parent!=&s->block) continue;
                    if (v->rofs) {
                        /* fx-usbstick: an exFAT/NTFS medium mounted through fs_ro. */
                        const struct fs_ro_volume *ro=&v->rofs->ro;
                        klog("[usb-storage] volume drive=%c part=%u fs=%s mode=%s label=\"%s\" error=%d reason=%s",
                             'A'+drive,v->partition,ro->ops && ro->ops->name ? ro->ops->name : "unknown",
                             ro->writable ? "rw" : "ro",ro->volume_label,v->error,
                             ro->writable ? "writable" : ro->ro_reason ? ro->ro_reason : "read_only");
                        continue;
                    }
                    klog("[usb-storage] volume drive=%c part=%u fat=%u mode=%s dirty=%u error=%d mount_ms=%u repair_ms=%u clusters=%u spc=%u",
                         'A'+drive,v->partition,v->fat.type,v->fat.readonly ? "ro" : "rw",
                         !!(v->fat.ro_reasons & FAT_RO_DIRTY),v->error,v->fat.mount_ms,v->fat.repair_ms,v->fat.clusters,v->fat.spc);
                    klog("[usb-storage] scan drive=%c state=%s elapsed_ms=%u",'A'+drive,
                         v->fat.scan_complete ? "complete" : v->fat.scan_deferred ? "deferred" : "incomplete",v->fat.scan_ms);
                }
            }
            bind_stage_finish(d,e);
            s->binding=false;
            /* Retain the attempt, including refusal; no recovery loop. */
            klog("[usb-storage] mount addr=%u result=%d",d->address,e);
            uint64_t elapsed=h->io.now(h->io.cookie)-s->bind_started_ms;
            klog("[usb-storage] bind addr=%u elapsed_ms=%llu result=%d published=%u overrun=%u reads=%u sectors=%u read_max=%u max_sectors=%u",
                 d->address,elapsed,e,s->published,elapsed>USB_BIND_TIMEOUT_MS,
                 s->bind_read_requests,s->bind_read_sectors,s->bind_read_max,s->max_sectors);
            klog("[usb-storage] cadence addr=%u packets=%u poll_frames=%u retire_frames=%u batch=%u",
                 d->address,s->bind_packets,s->bind_poll_frames,s->bind_retire_frames,h->ops->bulk ? USB_BULK_BATCH : 1);
        }
    }
}
int usb_storage_eject(struct storage *store, unsigned drive, uint32_t generation)
{
    if (!store || !store->ready || store->stopped || drive<4 || drive>=26 || !generation) return -FS_EINVAL;
    vfs_lock(&store->vfs,0);
    struct storage_volume *v=&store->volumes[drive];
    int e=-FS_ENOENT;
    /* fx-usbstick: FAT volumes and exFAT/NTFS volumes mounted through fs_ro
     * (storage_remove_removable_locked handles both kinds). */
    if (v->present && v->removable && (store->vfs.volumes[drive]==&v->fat ||
        (v->rofs && store->vfs.ro_volumes[drive]==&v->rofs->ro))) {
        struct blkdev *b=v->part.parent;
        if (!b || b->media_generation!=generation) e=-FS_EIO;
        else {
            e=storage_remove_removable_locked(store,b,false);
            if (!e) {
                struct usb_device *d=b->ctx;
                struct vfs_io_state io_mask=vfs_io_begin_locked(&store->vfs);
                usb_host_take(d->host);
                d->storage.ejected=true; d->storage.online=false;
                d->storage.published=false; d->storage.binding=false;
                b->quarantined=true; d->reason="safely_removed";
                usb_host_drop(d->host);
                vfs_io_end_locked(&store->vfs,io_mask);
                klog("[usb-storage] safely_removed addr=%u drive=%c generation=%u",
                     d->address,'A'+drive,generation);
            }
        }
    }
    klog("[usb-storage] removal drive=%c generation=%u result=%d reason=%s",
         'A'+drive,generation,e,!e ? "safely_removed" : e==-FS_EBUSY ? "open_files" : "removal_failed");
    vfs_unlock(&store->vfs); return e;
}
