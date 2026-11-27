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
 * SYNCHRONIZE CACHE(10)). Every deviation is named where it is made.
 *
 * fx-usbstick round 2: the subdriver initialisation functions of the
 * unusual_devs.h entries (initializers.c, option_ms.c, sierra_ms.c;
 * unusual_init), sd_read_block_zero before MODE SENSE (read_block_zero),
 * logical blocks of 1024/2048/4096 bytes with partial-block emulation for
 * the 512-byte block layer (read_capacity, rw_blocks, block_io), and the
 * removable-medium model of sd: card readers without a medium bind with an
 * empty letter, the medium is polled (sd_check_events, media_check) and a
 * change is revalidated (sd_revalidate_disk, revalidate) and handed to
 * storage_removable_media_changed. */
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
 * its name, which unusual_init dispatches on (fx-usbstick round 2). */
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
    /* fx-usbstick round 2: a medium change revalidates as the bind does,
     * MODE SENSE tolerance included (sd_read_write_protect_flag). */
    if ((retry || skip) && ((!s->published && !s->online) || (skip && s->revalidating)) &&
        !s->block.quarantined && !t->packet.retired && live(d)) {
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
    if (s->published && !s->revalidating && (s->sense_key==6 || (s->sense_key==2 && s->asc==0x3a))) {
        /* fx-usbstick round 2: a removable medium (Linux v6.12): a UNIT
         * ATTENTION sets sdev->changed and fails the command (scsi_lib.c
         * scsi_io_completion_action, "Detected disc change. Set a bit and
         * quietly refuse further access"; scsi_test_unit_ready for TEST
         * UNIT READY), MEDIUM NOT PRESENT is a change only when a medium
         * was present (sd.c set_media_not_present). READ/WRITE are then
         * refused until the worker's medium check (media_check) revalidated
         * the device and reported the medium to the storage layer; no
         * quarantine. Deviation: 06/3Ah is taken as MEDIUM NOT PRESENT,
         * not as a change at every poll of an empty reader (Linux's
         * scsi_test_unit_ready would report one every 2 s). Commands of
         * sd_revalidate_disk itself (revalidating) are passthrough
         * commands, which set no change in Linux. A fixed medium (RMB=0,
         * never seen absent) keeps the f1-74 rule: the device is lost. */
        if (!s->removable) return fault(d,"media_changed",false);
        bool absent=s->asc==0x3a;
        if ((!absent || s->medium_present) && !s->media_changed) {
            s->media_changed=true;
            /* fx-usbstick round 3: Windows classpnp ClassInterpretSenseInfo
             * sets DO_VERIFY_VOLUME and returns STATUS_VERIFY_REQUIRED for
             * every UNIT ATTENTION on removable media with a mounted volume;
             * the file system then verifies the volume (FastFAT
             * FatPerformVerify -> FatVerifyVolume) before deciding that the
             * medium changed. media_check verifies first (media_verify). */
            s->media_attention=!absent && s->medium_present && s->block.capacity;
            klog("[usb-storage] media_change addr=%u cmd=%02x sense=%02x/%02x/%02x source=command generation=%u verify=%u",
                 d->address,cdb[0],s->sense_key,s->asc,s->ascq,s->block.media_generation,s->media_attention);
        } else if (absent) s->media_attention=false;
        return -FS_EIO;
    }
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
/* Is the last command's CHECK CONDITION MEDIUM NOT PRESENT (sd.c
 * media_not_present: UNIT ATTENTION or NOT READY, ASC 3Ah)? */
static bool medium_absent(const struct usb_storage *s)
{ return (s->sense_key==6 || s->sense_key==2) && s->asc==0x3a; }
static int block_media(struct blkdev *b)
{
    struct usb_device *d=b->ctx; struct usb_storage *s=&d->storage;
    int e=block_take(d); if (e) return e;
    e=ready(d);
    /* fx-usbstick round 2: a removable medium that is absent or changed is
     * not a lost device (command_policy recorded the change). */
    if (e==-FS_EIO && s->removable && !b->quarantined && (s->media_changed || medium_absent(s)))
        e=s->media_changed ? -FS_EIO : -FS_ENXIO;
    else if (e && !request_error(e) && s->published && !b->quarantined) e=fault(d,"readiness_failed",false);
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
/* fx-usbstick round 2 (I1): 512-byte sectors per logical block (Linux
 * logical_to_sectors; sd.c sd_read_capacity accepts 512, 1024, 2048 and
 * 4096-byte logical blocks). */
static uint32_t block_sectors(const struct usb_storage *s)
{ return blkdev_logical_block_size(&s->block)/512u; }
/* nblk whole logical blocks from logical block blk (device addressing),
 * host reservation held: one READ/WRITE per negotiated transfer (f1-96;
 * max_sectors and read_qualified count 512-byte sectors, a command carries
 * at least one block), Linux's last-sector rule in logical blocks
 * (sd_setup_read_write_cmnd: threshold = sdkp->capacity -
 * SD_LAST_BUGGY_SECTORS, both counted in logical blocks), INITIAL_READ10,
 * the f1-96b ladder and the fx-17 command errors. *lowered: the ladder
 * stepped down (the caller lowers the queue limits outside the
 * reservation). */
static int rw_blocks(struct usb_device *d, uint64_t blk, uint32_t nblk, uint8_t *buf, bool write, bool *lowered)
{
    struct usb_storage *s=&d->storage; struct blkdev *b=&s->block;
    uint32_t spb=block_sectors(s), lbs=spb*512u;
    uint64_t blocks=b->capacity/spb;
    /* The bind's block-zero read runs before the device is online; its
     * CHECK CONDITION is a failed command as later ones are. */
    bool attached=s->online || s->binding;
    /* f1-96: one READ/WRITE per negotiated transfer. A WRITE never
     * exceeds a length this medium already completed as a READ.
     * fx-usbstick: sd_setup_read_write_cmnd picks READ(16)/WRITE(16)
     * when use_16_for_rw is set (SBC-3 5.16/5.37: 64-bit LBA, 32-bit
     * length), READ(10)/WRITE(10) otherwise. */
    uint8_t cmd=write ? (s->use_16_for_rw ? 0x8a : 0x2a) : (s->use_16_for_rw ? 0x88 : 0x28);
    uint32_t done=0, n=0; int e=0;
    while (!e && done<nblk) {
        uint32_t limit=s->max_sectors ? s->max_sectors : 1;
        if (write && limit>s->read_qualified) limit=s->read_qualified ? s->read_qualified : 1;
        limit/=spb; if (!limit) limit=1;
        n=nblk-done; if (n>limit) n=limit;
        uint64_t at=blk+done;
        /* Linux v6.12 drivers/usb/storage/scsiglue.c device_configure
         * sets last_sector_bug for every USB disk, and drivers/scsi/sd.c
         * sd_setup_read_write_cmnd ("Some SD card readers can't handle
         * accesses which touch the last one or two logical blocks")
         * never lets a command cross capacity - SD_LAST_BUGGY_SECTORS
         * (8, drivers/scsi/sd.h): up to that threshold in one command,
         * beyond it one block per command. */
        if (blocks>USB_STORAGE_LAST_BUGGY_SECTORS) {
            uint64_t threshold=blocks-USB_STORAGE_LAST_BUGGY_SECTORS;
            if (at+n>threshold) n=at<threshold ? (uint32_t)(threshold-at) : 1;
        }
        uint8_t cdb[16]={cmd}; unsigned clen=10;
        if (s->use_16_for_rw) { put64(cdb+2,at); put32(cdb+10,n); clen=16; }
        else { put32(cdb+2,(uint32_t)at); cdb[7]=(uint8_t)(n>>8); cdb[8]=(uint8_t)n; }
        e=command_policy(d,cdb,clen,!write,buf+(size_t)done*lbs,n*lbs,0,
            write ? BOT_STRICT : n>1 ? BOT_READ_BATCH : BOT_READ_RETRY);
        if (e==BOT_FALLBACK) {
            transfer_fallback(d,cmd,at*spb,n*spb,s->trace.fault_reason,true);
            *lowered=true; e=0; continue;
        }
        if (cmd==0x28 && (s->quirks & US_FL_INITIAL_READ10)) {
            /* usb_stor_invoke_transport US_FL_INITIAL_READ10: the first
             * READ(10) of a binding, and a READ(10) failing (CHECK
             * CONDITION, device still online) after one that worked,
             * are issued once more. */
            if (!e) s->read10_worked=true;
            else if (e==-FS_EIO && !b->quarantined && attached && s->read10_worked) {
                s->read10_worked=false; s->read10_redo=true;
            }
            if (s->read10_redo && (!e || (e==-FS_EIO && !b->quarantined && attached))) {
                s->read10_redo=false;
                klog("[usb-storage] redo_read10 addr=%u lba=%llu sectors=%u result=%d",
                     d->address,(unsigned long long)(at*spb),n*spb,e);
                e=0; continue;
            }
        }
        if (!e) {
            if (!write && n*spb>s->read_qualified) s->read_qualified=n*spb;
            done+=n;
        }
    }
    /* An issued write is never resent; a multi-sector failure still
     * records the next ladder size for this device's diagnostics. */
    if (e && !request_error(e) && write && n*spb>1 && s->max_sectors>1) {
        transfer_fallback(d,cmd,(blk+done)*spb,n*spb,s->trace.data_stalled ? "data_stall" :
            s->trace.fault_reason ? s->trace.fault_reason : s->trace.csw_status ? "csw_status" : "write_failed",false);
        *lowered=true;
    }
    /* fx-17: a READ/WRITE the device ended with CHECK CONDITION and valid
     * sense (command_policy got here without a transport fault) is a
     * failed command, not a lost device: the request fails, the medium
     * stays mounted (SBC-3 sense keys; Linux sd completes the request
     * with an error and keeps the disk). DATA PROTECT (7/27/xx) means
     * write protection: later writes are refused with EROFS. Transport,
     * medium-change and readiness faults still quarantine above; a
     * removable medium's change was recorded by command_policy. */
    if (e==-FS_EIO && !b->quarantined && attached && live(d)) {
        if (s->media_changed) return e;
        if (write && s->sense_key==7) {
            s->write_protected=true; b->write=0; b->flush=0; b->write_cache_state=BLKDEV_CACHE_UNKNOWN;
            e=-FS_EROFS;
        }
        s->command_errors++;
        klog("[usb-storage] command_error addr=%u cmd=%02x lba=%llu sectors=%u sense=%02x/%02x/%02x result=%d errors=%u state=online",
             d->address,cmd,(unsigned long long)((blk+done)*spb),n*spb,s->sense_key,s->asc,s->ascq,e,s->command_errors);
    } else if (e && !request_error(e) && !b->quarantined) e=fault(d,write ? "write_failed" : "read_failed",false);
    return e;
}
/* verify: a read of storage_removable_verify's probe (media_verify, round
 * 3) on the medium whose I/O is fenced; it passes the fence like the
 * revalidation's own commands (revalidating), takes no queued request's
 * pages and sends no readiness probe (the revalidation just did). */
static int block_io_once(struct blkdev *b, uint64_t lba, uint32_t count, void *buf, bool write, bool verify)
{
    int e=blkdev_range(b,lba,count);
    struct usb_device *d=b->ctx; struct usb_storage *s=&d->storage;
    uint32_t spb=block_sectors(s);
    /* READ(10)/WRITE(10) carry a 32-bit LBA; sd switches every command to
     * READ(16)/WRITE(16) once the capacity exceeds 0xffffffff blocks. */
    if (e || !buf || count>BLKDEV_READ_SECTORS ||
        (!s->use_16_for_rw && (lba+count-1)/spb>UINT32_MAX) || (verify && write))
        return e ? e : -FS_EINVAL;
    struct blk_request *request=verify ? 0 : s->requests.active;
    if (request) {
        request->pages[0]=(struct blk_page){.physical=d->host->dma_phys,.bytes=USB_DMA_BYTES,
            .pin=&d->host->storage_pin};
        request->page_count=1; request->pin_owner=&d->host->storage_pin;
    }
    e=block_take(d); if (e) return e;
    e=blkdev_range(b,lba,count);
    if (!e && (!s->online || s->ejected)) e=-FS_EIO;
    /* fx-usbstick round 2: sd_setup_read_write_cmnd, "device offline or
     * changed": nothing reaches a changed medium before media_check. */
    if (!e && s->media_changed && !(verify && s->revalidating)) e=-FS_EIO;
    if (!e && write && (!blkdev_durable(b) || s->write_protected)) e=-FS_EROFS;
    if (!e && !verify) {
        e=ready(d); /* observe unit attention before issuing READ/WRITE */
        if (e && !request_error(e) && s->published && !b->quarantined && !s->media_changed) e=fault(d,"readiness_failed",false);
    }
    bool lowered=false;
    if (!e) {
        if (!write && s->binding && !verify) {
            s->bind_read_requests++; s->bind_read_sectors+=count;
            if (count>s->bind_read_max) s->bind_read_max=count;
        }
        if (spb==1) e=rw_blocks(d,lba,count,buf,write,&lowered);
        else {
            /* fx-usbstick round 2 (I1): whole logical blocks go straight to
             * the device; a partial head or tail block is read into the
             * bounce block and, for a write, modified there and written
             * back whole (read-modify-write, what a 512e drive does in its
             * firmware). The read must pass before the write is issued,
             * and any failure ends the request: no part of a block is
             * written without the rest of it, and no failure is hidden. */
            uint64_t at=lba; uint32_t left=count; uint8_t *p=buf;
            while (!e && left) {
                uint32_t off=(uint32_t)(at%spb), n=spb-off;
                if (off || left<spb) {
                    if (n>left) n=left;
                    if (!s->bounce || s->bounce_bytes<spb*512u) { e=-FS_ENOMEM; break; }
                    e=rw_blocks(d,at/spb,1,s->bounce,false,&lowered);
                    if (!e && write) {
                        memcpy(s->bounce+off*512u,p,(size_t)n*512u);
                        e=rw_blocks(d,at/spb,1,s->bounce,true,&lowered);
                    } else if (!e) memcpy(p,s->bounce+off*512u,(size_t)n*512u);
                } else {
                    n=left-left%spb;
                    e=rw_blocks(d,at/spb,n/spb,p,write,&lowered);
                }
                at+=n; left-=n; p+=(size_t)n*512u;
            }
        }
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
static int media_verify_wait(struct usb_device *, uint32_t generation);
/* fx-usbstick round 3: a READ/WRITE refused because the medium reported a
 * UNIT ATTENTION waits for the worker's verify and is issued again when it
 * proved the same medium (FastFAT FatPerformVerify: "After the Verify is
 * complete the originating Irp is sent off to an Ex Worker Thread", i.e.
 * re-posted; it fails only with STATUS_WRONG_VOLUME or the verify's error).
 * Re-issuing does not break "no issued write is retried": a command ended
 * by a UNIT ATTENTION was not performed (SAM-2: "the logical unit shall not
 * perform the command"; the TEST UNIT READY before every READ/WRITE
 * normally consumes it first), and blocks of the same request already
 * written are written again with the same data on the medium just proved
 * to be the same. Another medium, a removal or a failed verify: EIO, as
 * before. */
#define USB_STORAGE_VERIFY_RETRIES 3u
static int block_io(struct blkdev *b, uint64_t lba, uint32_t count, void *buf, bool write)
{
    struct usb_device *d=b->ctx; struct usb_storage *s=&d->storage;
    for (unsigned attempt=1;;attempt++) {
        uint32_t generation=b->media_generation;
        int e=block_io_once(b,lba,count,buf,write,false);
        if (e!=-FS_EIO || !s->media_changed || !s->removable || attempt>USB_STORAGE_VERIFY_RETRIES) return e;
        if (media_verify_wait(d,generation)) return e;
        klog("[usb-storage] verify_retry addr=%u op=%s lba=%llu sectors=%u attempt=%u generation=%u",
             d->address,write ? "write" : "read",(unsigned long long)lba,count,attempt,generation);
    }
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
 * for up to 5 s; MEDIUM NOT PRESENT and other sense stop polling. The poll
 * count bounds a frozen clock. 0 ready; -FS_ENXIO MEDIUM NOT PRESENT
 * (media_not_present -> set_media_not_present: fx-usbstick round 2, an
 * empty card reader binds with no medium); -FS_EAGAIN a unit that never
 * became ready (Linux then reads the capacity anyway; the bind refuses it,
 * a medium change leaves the letter empty); otherwise a quarantining
 * fault. */
static int spinup(struct usb_device *d)
{
    struct usb_storage *s=&d->storage;
    bool spintime=false; uint64_t expire=0;
    for (unsigned polls=0;;polls++) {
        int e=spinup_tur(d);
        if (!e || s->block.quarantined) return e;
        if (medium_absent(s)) {
            klog("[usb-storage] no_medium addr=%u sense=%02x/%02x/%02x",d->address,s->sense_key,s->asc,s->ascq);
            return -FS_ENXIO;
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
    return -FS_EAGAIN;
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
 * block size of 0 is taken as 512.
 * fx-usbstick round 2 (I1): logical blocks of 512, 1024, 2048 and 4096
 * bytes are accepted as sd does; s->block.capacity counts 512-byte sectors
 * (blocks x size/512, Linux logical_to_sectors) and logical_block_size is
 * set. Any other size is "Unsupported sector size": capacity 0 with the
 * medium present, as sd keeps the disk ("we leave the thing in the
 * table"). A capacity of 0 (NO_READ_CAPACITY_16 0xffffffff: "they really
 * mean no media is present") binds the same empty letter instead of
 * failing. -FS_ENXIO: MEDIUM NOT PRESENT. A failed READ CAPACITY refuses
 * the bind (fault); after a medium change it leaves capacity 0 (sd's
 * read_capacity_error: "unknown mapped to zero"). */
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
        return -FS_ENXIO;
    }
    if (e && !s->block.quarantined && s->revalidating) {
        klog("[usb-storage] capacity addr=%u result=failed sense=%02x/%02x/%02x sectors=0",
             d->address,s->sense_key,s->asc,s->ascq);
        s->block.capacity=0; return 0;
    }
    if (e) return s->block.quarantined ? e : fault(d,"capacity_failed",false);
    uint64_t reported=capacity;
    if (adjust && ((s->quirks & US_FL_FIX_CAPACITY) || ((s->quirks & US_FL_CAPACITY_HEURISTICS) && (capacity & 1))))
        capacity--;
    if (!block) block=512; /* "Sector size 0 reported, assuming 512." */
    bool supported=block==512 || block==1024 || block==2048 || block==4096;
    uint32_t spb=supported ? block/512u : 1u;
    if (!supported) capacity=0; /* "Unsupported sector size %d." */
    else if (capacity>UINT64_MAX/spb) capacity=0; /* beyond the 64-bit sector count */
    /* One bounce block for partial-block requests (I1), allocated once; a
     * medium that cannot have one is left empty rather than half usable. */
    if (capacity && spb>1 && !s->bounce) {
        s->bounce=fs_page_alloc(); s->bounce_bytes=s->bounce ? 4096u : 0;
        if (!s->bounce) {
            klog("[usb-storage] capacity addr=%u block=%u reason=no_bounce_block sectors=0",d->address,block);
            capacity=0;
        }
    }
    klog("[usb-storage] capacity addr=%u sectors=%llu reported=%llu block=%u source=%s cdb=%u quirks=%08x blocks=%llu supported=%u",
         d->address,(unsigned long long)(capacity*spb),(unsigned long long)reported,block,source,
         capacity>UINT32_MAX ? 16u : 10u,s->quirks,(unsigned long long)capacity,supported);
    s->block.capacity=capacity*spb;
    s->block.logical_block_size=supported && capacity ? block : 512u;
    s->use_16_for_rw=capacity>UINT32_MAX;
    return 0;
}
/* sd_read_block_zero (Linux v6.12 drivers/scsi/sd.c; identical in
 * 6.12.118), called by sd_revalidate_disk right after sd_read_capacity
 * when sdev->read_before_ms is set, which drivers/usb/storage/scsiglue.c
 * device_configure sets for every usb-storage disk: "Some devices report
 * generic values until the media has been accessed. Force a READ(10)
 * prior to querying device characteristics" (commit 321da3dc1f3c, "scsi:
 * sd: usb_storage: uas: Access media prior to querying device
 * properties", first in v6.8). One READ(10), READ(16) with use_16_for_rw,
 * of logical block 0, one block; Linux ignores the result. Here a
 * transport fault still quarantines, as for every READ. */
static int read_block_zero(struct usb_device *d)
{
    struct usb_storage *s=&d->storage;
    uint8_t small[512];
    uint8_t *buf=block_sectors(s)>1 ? s->bounce : small;
    if (!buf) return 0; /* sd: kmalloc failure skips the read */
    bool lowered=false;
    int e=rw_blocks(d,0,1,buf,false,&lowered);
    klog("[usb-storage] block_zero addr=%u cmd=%02x block=%u result=%d",
         d->address,s->use_16_for_rw ? 0x88 : 0x28,blkdev_logical_block_size(&s->block),e);
    return s->block.quarantined ? (e ? e : -FS_EIO) : 0;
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
/* fx-usbstick round 2: the initialisation functions named by unusual_devs.h
 * entries (86 in v6.12: usb_stor_huawei_e220_init 66, usb_stor_euscsi_init
 * 15, option_ms_init 3, sierra_ms_init 1, usb_stor_ucr61s2b_init 1), run
 * where Linux v6.12 runs them: drivers/usb/storage/usb.c
 * usb_stor_acquire_resources calls us->unusual_dev->initFunction "just
 * before we start our control thread", so after the claim and before GET
 * MAX LUN (usb_stor_scan_dwork) and the first SCSI command; a nonzero
 * result fails usb_stor_probe2 and leaves the interface without a driver.
 * Request and CBW bytes are Linux's: initializers.c (v6.12, identical in
 * 6.12.118), option_ms.c (v6.12 = 6.12.118; option_zero_cd at its default
 * ZCD_FORCE_MODEM), sierra_ms.c (6.12.118, whose sierra_get_swoc_info
 * accepts only a full structure; swi_tru_install at its default
 * TRU_NORMAL). transport.h USB_STOR_XFER_* results: */
enum { USB_STOR_XFER_GOOD, USB_STOR_XFER_SHORT, USB_STOR_XFER_STALLED, USB_STOR_XFER_LONG, USB_STOR_XFER_ERROR };
/* transport.c usb_stor_bulk_transfer_buf + interpret_urb_result: a STALL
 * clears the halt and reads as STALLED, a short transfer as SHORT, any
 * other failure as ERROR. Host reservation held. */
static int init_bulk(struct usb_device *d, bool in, void *buf, unsigned len)
{
    unsigned got=0;
    int e=transfer(d,"init",in,buf,len,&got);
    if (e==-USB_EPIPE) { (void)clear_halt(d,in); return USB_STOR_XFER_STALLED; }
    if (e) return USB_STOR_XFER_ERROR;
    return got<len ? USB_STOR_XFER_SHORT : USB_STOR_XFER_GOOD;
}
/* usb_stor_control_msg/usb_control_msg with Linux's timeout, which bounds
 * each stage here (usb_device control_timeout_ms). */
static int init_control(struct usb_device *d, uint8_t type, uint8_t request, uint16_t value,
                        uint16_t index, void *data, unsigned len, unsigned timeout_ms)
{
    d->control_timeout_ms=(uint16_t)timeout_ms;
    int e=usb_control(d,type,request,value,index,data,len);
    d->control_timeout_ms=0;
    return e;
}
/* initializers.c usb_stor_euscsi_init: "places the Shuttle/SCM
 * USB<->SCSI bridge devices in multi-target mode": vendor request 0Ch to
 * the interface (USB_RECIP_INTERFACE | USB_TYPE_VENDOR = 41h; wIndex 0 as
 * Linux sends it), wValue 1, no data, 5 s; the result is only logged. */
static int init_euscsi(struct usb_device *d)
{
    int r=init_control(d,0x41,0x0c,0x01,0x0,0,0,5000u);
    klog("[usb-storage] init addr=%u function=usb_stor_euscsi_init request=41/0c/0001/0000 result=%d",d->address,r);
    return 0;
}
/* initializers.c usb_stor_huawei_e220_init: "places the HUAWEI E220
 * devices in multi-port mode": SET_FEATURE (USB_TYPE_STANDARD |
 * USB_RECIP_DEVICE = 00h, request 03h), wValue 1, wIndex 0, no data, 1 s;
 * the result is only logged and the probe goes on. */
static int init_huawei_e220(struct usb_device *d)
{
    int r=init_control(d,0x00,0x03,0x01,0x0,0,0,1000u);
    klog("[usb-storage] init addr=%u function=usb_stor_huawei_e220_init request=00/03/0001/0000 result=%d",d->address,r);
    return 0;
}
/* initializers.c usb_stor_ucr61s2b_init: "required to activate all four
 * slots on the UCR-61S2B flash reader": a CBW with tag 0, no data, LUN 0
 * and the 12-byte command block "\xec\x0a\x06\x00$PCCHIPS", then a 13-byte
 * status read; either transfer failing fails the probe (-EIO). */
static int init_ucr61s2b(struct usb_device *d)
{
    static const char init_string[]="\xec\x0a\x06\x00$PCCHIPS";
    uint8_t cbw[US_BULK_CB_WRAP_LEN]={0}, csw[US_BULK_CS_WRAP_LEN]={0};
    fs_wr32(cbw,US_BULK_CB_SIGN); /* Tag 0, DataTransferLength 0, Flags 0, Lun 0 */
    cbw[14]=(uint8_t)(sizeof(init_string)-1);
    memcpy(cbw+15,init_string,sizeof(init_string)-1);
    int r=init_bulk(d,false,cbw,sizeof(cbw));
    if (r==USB_STOR_XFER_GOOD) r=init_bulk(d,true,csw,sizeof(csw));
    klog("[usb-storage] init addr=%u function=usb_stor_ucr61s2b_init cbw=31 status=%u result=%d",
         d->address,r==USB_STOR_XFER_GOOD,r);
    return r==USB_STOR_XFER_GOOD ? 0 : -FS_ENXIO;
}
/* option_ms.c option_ms_init with option_zero_cd = ZCD_FORCE_MODEM:
 * option_inquiry sends its own INQUIRY CBW (tag 78563412h, 36 bytes) and
 * reads the 36-byte answer and the CSW; anything but vendor "Option" or
 * "ZCOPTION" (or a failed transfer) takes no action and the probe goes on.
 * A genuine Option device gets option_rezero (a REZERO UNIT CBW, tag
 * 12345678h, one byte IN), a response read of up to RESPONSE_LEN (1024)
 * bytes and a CSW read whose results are ignored, and the probe fails
 * (-EIO): the device leaves mass-storage mode for its modem function. */
static int init_option_ms(struct usb_device *d)
{
    static const uint8_t inquiry_msg[31]={
        0x55,0x53,0x42,0x43,0x12,0x34,0x56,0x78,0x24,0x00,0x00,0x00,0x80,0x00,0x06,0x12,
        0x00,0x00,0x00,0x24,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00};
    static const uint8_t rezero_msg[31]={
        0x55,0x53,0x42,0x43,0x78,0x56,0x34,0x12,0x01,0x00,0x00,0x00,0x80,0x00,0x06,0x01,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00};
    uint8_t buffer[1024]; /* RESPONSE_LEN */
    memset(buffer,0,sizeof(buffer)); memcpy(buffer,inquiry_msg,sizeof(inquiry_msg));
    bool genuine=false;
    int r=init_bulk(d,false,buffer,sizeof(inquiry_msg));
    if (r==USB_STOR_XFER_GOOD) r=init_bulk(d,true,buffer,0x24);
    if (r==USB_STOR_XFER_GOOD) {
        genuine=!memcmp(buffer+8,"Option",6) || !memcmp(buffer+8,"ZCOPTION",8);
        (void)init_bulk(d,true,buffer,US_BULK_CS_WRAP_LEN); /* "Read the CSW" */
    }
    klog("[usb-storage] init addr=%u function=option_ms_init inquiry=%d genuine=%u",d->address,r,genuine);
    if (!genuine || d->storage.block.quarantined) return 0; /* "no action taken" */
    memset(buffer,0,sizeof(buffer)); memcpy(buffer,rezero_msg,sizeof(rezero_msg));
    r=init_bulk(d,false,buffer,sizeof(rezero_msg));
    if (r==USB_STOR_XFER_GOOD) {
        (void)init_bulk(d,true,buffer,sizeof(buffer)); /* "asked for a response, but we don't care" */
        (void)init_bulk(d,true,buffer,US_BULK_CS_WRAP_LEN); /* "Read the CSW" */
    }
    klog("[usb-storage] init addr=%u function=option_ms_init action=modem_mode rezero=%d",d->address,r);
    return -FS_ENXIO;
}
/* sierra_ms.c sierra_ms_init with swi_tru_install = TRU_NORMAL: up to three
 * GetSwocInfo requests (vendor IN 0Ah, the packed 60-byte struct
 * swoc_info, USB_CTRL_SET_TIMEOUT 5 s; 6.12.118: anything shorter is a
 * failure), each failure followed by a 2 s wait; when all fail the probe
 * fails. Without a Linux package on the TRU-Install medium (LinuxSKU,
 * little-endian at byte 9, outside 2100h-2FFFh and 7100h-7FFFh) it sends
 * SetSwocMode(SWIMS_SET_MODE_Modem: vendor OUT 0Bh, wValue 1) and fails the
 * probe: the device switches to its modem function. Otherwise it stays a
 * mass-storage device (Linux adds a sysfs file). */
static int init_sierra_ms(struct usb_device *d)
{
    uint8_t swoc[60];
    int r=-1;
    for (unsigned retries=3;;) {
        retries--;
        memset(swoc,0,sizeof(swoc));
        r=init_control(d,0xc0,0x0a,0,0,swoc,sizeof(swoc),5000u);
        if (r!=(int)sizeof(swoc)) {
            klog("[usb-storage] init addr=%u function=sierra_ms_init swoc_info=%d",d->address,r);
            r=-1;
            if (bind_cancel(d)) return fault(d,"bind_deadline",false);
            usb_poll_pause(d->host,2000u); /* schedule_timeout_uninterruptible(2*HZ) */
        }
        if (!retries || r>=0) break;
    }
    if (r<0) return -FS_ENXIO; /* "Completely failed SWoC query" */
    unsigned sku=fs_rd16(swoc+9), version=fs_rd16(swoc+11);
    bool linux_package=(sku>=0x2100 && sku<=0x2fff) || (sku>=0x7100 && sku<=0x7fff);
    if (!linux_package) {
        r=init_control(d,0x40,0x0b,0x0001,0x0000,0,0,5000u);
        klog("[usb-storage] init addr=%u function=sierra_ms_init sku=%04x version=%04x action=modem_mode result=%d",
             d->address,sku,version,r);
        return -FS_ENXIO;
    }
    klog("[usb-storage] init addr=%u function=sierra_ms_init sku=%04x version=%04x action=mass_storage",d->address,sku,version);
    return 0;
}
/* The entry's initialisation function, if any: 0 bind on; -FS_ENXIO the
 * probe fails as on Linux (unbound, not quarantined); otherwise a fault. */
static int unusual_init(struct usb_device *d)
{
    struct usb_storage *s=&d->storage;
    const char *name=s->quirk_entry>=0 ? us_unusual_dev_list[s->quirk_entry].initFunction : 0;
    if (!name) return 0;
    if (bind_stage(d,"init")) return -FS_EIO;
    int e=0;
#define INIT_IS(function) (!strncmp(name,function,sizeof(function)))
    if (INIT_IS("usb_stor_euscsi_init")) e=init_euscsi(d);
    else if (INIT_IS("usb_stor_huawei_e220_init")) e=init_huawei_e220(d);
    else if (INIT_IS("usb_stor_ucr61s2b_init")) e=init_ucr61s2b(d);
    else if (INIT_IS("option_ms_init")) e=init_option_ms(d);
    else if (INIT_IS("sierra_ms_init")) e=init_sierra_ms(d);
#undef INIT_IS
    else klog("[usb-storage] init addr=%u function=%s result=unknown",d->address,name);
    if (s->block.quarantined) return e ? e : -FS_EIO;
    klog("[usb-storage] init addr=%u function=%s result=%d action=%s",d->address,name,e,e ? "unbound" : "bind");
    return e;
}
/* fx-17b: the bind's SYNCHRONIZE CACHE probe, in sd_read_cache_type's
 * place. A passed command qualifies the durability callback. ILLEGAL
 * REQUEST (5/20 invalid opcode, 5/24 invalid field): the stick has no
 * SYNCHRONIZE CACHE; like Linux sd ("Assuming drive cache: write
 * through"), treat it as write-through: each WRITE(10) is complete when
 * its CSW reports success, nothing is held in a host write cache
 * (removable FAT is write_through) and no flush is ever sent. A device
 * that buffers writes anyway loses them only on power loss or removal
 * mid-write, as on Windows 98, which never flushes removable media. Any
 * other answer leaves the cache unknown (the mount stays read-only).
 * Returns the command's result; only a quarantine stops the caller. */
static int flush_probe(struct usb_device *d)
{
    struct usb_storage *s=&d->storage;
    int e=flush_locked(d);
    if (!e) { s->block.write_cache_state=BLKDEV_CACHE_ENABLED; s->block.request_flush=block_flush; s->block.flush=blkdev_flush; }
    else if (!s->block.quarantined && s->sense_key==5) {
        s->block.write_cache_state=BLKDEV_CACHE_DISABLED; s->block.flush=0; s->block.request_flush=0;
        s->write_through=true;
        klog("[usb-storage] flush addr=%u result=unsupported sense=%02x/%02x/%02x cache=write_through",
             d->address,s->sense_key,s->asc,s->ascq);
        e=0;
    }
    return e;
}
/* sd_revalidate_disk (Linux v6.12 drivers/scsi/sd.c, the same order in
 * 6.12.118): sd_spinup_disk; then, only with a medium ("Without media
 * there is no reason to ask; moreover, some devices react badly if we
 * do"), sd_read_capacity, sd_read_block_zero (read_before_ms),
 * sd_read_write_protect_flag (MODE SENSE) and sd_read_cache_type, whose
 * place the fx-17b SYNCHRONIZE CACHE probe takes (it ran before MODE SENSE
 * until fx-usbstick round 2). The bind and a medium change (media_check)
 * share it; every stage enters without a reservation and leaves owning one
 * (bind_stage). 0 with medium_present and capacity set (capacity 0: no
 * usable medium, an empty letter), or a fault. */
static int revalidate(struct usb_device *d, bool keep)
{
    struct usb_storage *s=&d->storage; struct blkdev *b=&s->block;
    /* A new medium starts from the device's defaults. fx-usbstick round 3:
     * keep, the published medium's verify (media_verify): its capacity,
     * block size, write and flush state stay as they are while volumes may
     * still use them (Linux sd_revalidate_disk does not clear them first
     * either); the commands below set them to what the medium reports. */
    if (!keep) {
        b->capacity=0; b->logical_block_size=512; b->write=queued_block_write; b->flush=0; b->request_flush=0;
        b->write_cache_state=BLKDEV_CACHE_UNKNOWN; s->write_protected=false; s->write_through=false;
        s->use_16_for_rw=false; s->read_qualified=1;
    }
    if (bind_stage(d,"ready")) return -FS_EIO;
    int e=spinup(d);
    if (e==-FS_ENXIO) {
        /* sd.c set_media_not_present: no medium, capacity 0. A device that
         * says so has removable media even with RMB=0 (I2). */
        s->medium_present=false; s->removable=true;
        bind_stage_finish(d,0); return 0;
    }
    /* A unit that never became ready: the bind refuses it (f1-74); after
     * a medium change sd reads the capacity anyway. */
    if (e && (e!=-FS_EAGAIN || !s->revalidating)) return s->block.quarantined ? e : fault(d,"not_ready",false);
    s->medium_present=true;
    if (bind_stage(d,"capacity")) return -FS_EIO;
    e=read_capacity(d);
    if (e==-FS_ENXIO) { s->medium_present=false; s->removable=true; b->capacity=0; bind_stage_finish(d,0); return 0; }
    if (e) return e;
    if (b->capacity) {
        if (bind_stage(d,"block_zero")) return -FS_EIO;
        e=read_block_zero(d); if (e) return e;
        /* MODE SENSE header reports write protection for transparent SCSI.
         * Its absence does not invent a cache policy; failed writes fail
         * closed. */
        if (bind_stage(d,"mode")) return -FS_EIO;
        e=write_protect_flag(d); if (e) return e;
        if (bind_stage(d,"flush")) return -FS_EIO;
        e=flush_probe(d);
        if (s->block.quarantined) return e ? e : -FS_EIO;
        bind_stage_finish(d,e);
        if (s->write_protected) { b->write=0; b->flush=0; b->write_cache_state=BLKDEV_CACHE_UNKNOWN; }
    }
    bind_stage_finish(d,0);
    return 0;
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
        .sector_size=512,.logical_block_size=512,.ctx=d,.media_generation=gen_alloc()};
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
    /* scsi_scan.c scsi_add_lun: scsi_level from the INQUIRY version, and
     * sdev->removable from the RMB bit. */
    unsigned level=inquiry[2]&0x0f;
    if (level>=2 || (level==1 && (inquiry[3]&0x0f)==1)) level++;
    s->scsi_level=(uint8_t)level;
    s->removable=!!(inquiry[1]&0x80);
    s->medium_present=false; s->media_changed=false; s->revalidating=false; s->media_attention=false;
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
    e=revalidate(d,false);
    if (e) return e;
    s->online=true; d->reason="storage_ready";
    klog("[usb-storage] ready addr=%u sectors=%llu generation=%u mode=%s elapsed_ms=%llu quirks=%08x medium=%u block=%u removable=%u",
         d->address,(unsigned long long)s->block.capacity,s->block.media_generation,
         !s->block.capacity ? "no_medium" :
         !blkdev_durable(&s->block) ? (s->write_protected ? "ro_write_protected" : "ro_no_flush") :
         s->write_through ? "rw_write_through" : "rw_capable",
         d->host->io.now(d->host->io.cookie)-s->bind_started_ms,s->quirks,s->medium_present,
         blkdev_logical_block_size(&s->block),s->removable);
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
    e=unusual_init(d);
    if (e==-FS_ENXIO) {
        /* usb_stor_probe2 failed in the initialisation function (a modem's
         * mode switch, a failed reader activation): no driver, no
         * quarantine; a device that switched re-enumerates. */
        bind_stage_finish(d,e);
        if (s->bind_reserved) { usb_host_drop(d->host); s->bind_reserved=false; }
        s->binding=false; s->bound=false; d->reason="storage_init_unbound";
        return e;
    }
    if (!e) e=probe_storage(d);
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
/* fx-usbstick round 2 (I2): the disk-events poll of a removable medium.
 * Linux v6.12 block/disk-events.c polls a disk with DISK_EVENT_FLAG_POLL
 * (sd.c sd_probe sets it for sdp->removable) every events_dfl_poll_msecs,
 * 0 in the kernel and 2000 ms on systemd systems (rules.d/60-block.rules:
 * "enable in-kernel media-presence polling"). An empty reader is polled at
 * that period; a present medium keeps the f1-74 1 s readiness check. */
#define USB_STORAGE_MEDIA_POLL_MS 2000u
#define USB_STORAGE_READY_CHECK_MS 1000u
/* sd.c: sdkp->max_retries = SD_MAX_RETRIES (5), the retries
 * scsi_test_unit_ready spends eating UNIT ATTENTIONs. */
#define USB_STORAGE_TUR_RETRIES 5u
/* fx-usbstick round 3: storage_removable_verify's probe reads the fenced
 * medium directly (block_io_once, verify). */
static int verify_read(struct blkdev *probe, uint64_t lba, uint32_t n, void *buf)
{
    struct usb_device *d=probe->ctx;
    return block_io_once(&d->storage.block,lba,n,buf,false,true);
}
/* fx-usbstick round 3: the same medium after a UNIT ATTENTION, as Windows
 * decides it. classpnp ClassInterpretSenseInfo (Windows-driver-samples
 * storage/class/classpnp/src/class.c) answers every UNIT ATTENTION on
 * removable media with a mounted volume with DO_VERIFY_VOLUME and
 * STATUS_VERIFY_REQUIRED (ASC 28h "medium may have changed", 29h power on
 * or bus reset, and the others alike); FastFAT FatPerformVerify (verfysup.c)
 * calls IoVerifyVolume, and FatVerifyVolume (fsctrl.c) checks that a medium
 * is present (IOCTL_DISK_CHECK_VERIFY), that the sector size is unchanged
 * (IOCTL_DISK_GET_DRIVE_GEOMETRY), then the boot sector's serial and BPB and
 * the root directory's label; the same volume stays mounted with its open
 * files and the request is re-posted, another one is STATUS_WRONG_VOLUME
 * and is mounted anew. Here, on the worker (or the waiting request's thread
 * without a worker), host reservation not held, I/O still fenced
 * (media_changed): sd_revalidate_disk in keep mode (revalidate: TEST UNIT
 * READY/spin-up, READ CAPACITY, block zero, MODE SENSE, the flush probe),
 * the capacity and logical block size compared, then
 * storage_removable_verify reads the partition table and every published
 * volume's identity through verify_read. 0: the same medium, media_changed
 * cleared without a new media generation, so cached blocks, queued
 * requests and open handles carry on; otherwise media_attention is cleared
 * and media_changed stays set, so media_check's change path retires the
 * volumes and mounts the medium again. Deviations: FastFAT also purges its
 * cached data after flushing it and re-verifies every open file against its
 * directory entry (FatVerifyFcb); here the cache, which holds this medium's
 * blocks under its unchanged generation, and the handles are kept. */
static int media_verify(struct storage *store, struct usb_device *d, const char *source)
{
    struct usb_storage *s=&d->storage; struct usb_host *h=d->host; struct blkdev *b=&s->block;
    uint64_t capacity=b->capacity; uint32_t block=blkdev_logical_block_size(b), generation=b->media_generation;
    klog("[usb-storage] media_verify addr=%u source=%s generation=%u sectors=%llu block=%u",
         d->address,source,generation,(unsigned long long)capacity,block);
    s->binding=true; s->bind_started_ms=h->io.now(h->io.cookie);
    s->bind_deadline=s->bind_started_ms+USB_BIND_TIMEOUT_MS; s->bind_stage_active=false;
    s->revalidating=true;
    int e=revalidate(d,true);
    bind_stage_finish(d,e);
    if (s->bind_reserved) { usb_host_drop(h); s->bind_reserved=false; }
    const char *why=e ? "revalidate" : 0;
    if (!e && !b->quarantined && (!s->medium_present || b->capacity!=capacity ||
        blkdev_logical_block_size(b)!=block || b->media_generation!=generation)) { e=-STORAGE_WRONG_VOLUME; why="capacity"; }
    if (!e && !b->quarantined) {
        struct blkdev probe={.read=verify_read,.capacity=b->capacity,.sector_size=512,
            .logical_block_size=b->logical_block_size,.ctx=d,.media_generation=generation};
        bind_stage_begin(d,"media_verify");
        e=storage_removable_verify(store,b,&probe,bind_cancel,bind_pause,d);
        bind_stage_finish(d,e);
        if (e) why="volume";
    }
    if (!e && (b->quarantined || !s->online || s->ejected)) { e=-FS_EIO; why="device"; }
    s->revalidating=false; s->binding=false; s->media_attention=false;
    struct blk_queue *q=&s->requests;
    fs_lock_take(&q->lock);
    if (!e) { s->media_changed=false; s->media_verifies++; }
    else s->media_verify_failures++;
    fs_event_wake(&q->changed); fs_lock_drop(&q->lock);
    klog("[usb-storage] media_verified addr=%u result=%d state=%s reason=%s generation=%u verifies=%u failures=%u",
         d->address,e,e ? "changed" : "same",why ? why : "same",b->media_generation,s->media_verifies,s->media_verify_failures);
    return e;
}
static bool media_poll_inline(const struct usb_host *h); /* below */
/* block_io, no reservation held: wait for the worker's decision about the
 * medium of generation. 0: the same medium (verified), else -FS_EIO. A
 * caller without a worker runs the verify itself; a verify that fails
 * leaves the change to the next usb_storage_service pass (its retirement
 * and mount read through the request queue this caller is executing). */
#define USB_STORAGE_VERIFY_WAIT_MS (USB_BIND_TIMEOUT_MS+1000u)
static int media_verify_wait(struct usb_device *d, uint32_t generation)
{
    struct usb_storage *s=&d->storage; struct usb_host *h=d->host; struct blkdev *b=&s->block;
    struct blk_queue *q=&s->requests;
    if (!s->published || !s->online || s->ejected || b->quarantined || !d->present) return -FS_EIO;
    if (media_poll_inline(h)) {
        /* No nested verify: a media check or verify of this device is
         * already running on this thread (its own mount's reads met a new
         * UNIT ATTENTION); the read fails as in round 2 and the change stays
         * for the next usb_storage_service pass. */
        if (s->binding) return -FS_EIO;
        struct storage *store=storage_get();
        if (!store || !store->ready || store->stopped || !s->media_changed || !s->media_attention ||
            !s->medium_present || !b->capacity || b->media_generation!=generation) return -FS_EIO;
        return media_verify(store,d,"request");
    }
    /* Wake the topology worker as usb_storage_media_poll does. */
    h->irq_pending=true; kwait_wake_all(&h->changed);
    uint64_t start=h->io.now(h->io.cookie);
    int result=-FS_EIO;
    fs_lock_take(&q->lock);
    for (;;) {
        if (b->media_generation!=generation || b->quarantined || s->ejected || !s->online || !d->present) break;
        if (!s->media_changed) { result=0; break; }
        uint64_t elapsed=h->io.now(h->io.cookie)-start;
        if (elapsed>=USB_STORAGE_VERIFY_WAIT_MS) {
            klog("[usb-storage] verify_wait addr=%u result=timeout generation=%u",d->address,generation);
            break;
        }
        uint64_t left=USB_STORAGE_VERIFY_WAIT_MS-elapsed;
        fs_event_wait_ms(&q->changed,&q->lock,left<50u ? (uint32_t)left : 50u);
    }
    fs_lock_drop(&q->lock);
    return result;
}
/* sd_check_events (Linux v6.12 drivers/scsi/sd.c, the same in 6.12.118)
 * for a published removable medium, on the worker or a caller without a
 * worker, host lock not held: TEST UNIT READY through scsi_test_unit_ready
 * ("try to eat the UNIT_ATTENTION if there are enough retries"); MEDIUM
 * NOT PRESENT means no medium and any other answer a medium
 * (media_not_present); a change is sdev->changed (command_policy) or a
 * presence that differs. A change is handled in this order, so that no
 * I/O of the old medium's volumes can reach the new medium:
 * 1. under the host reservation, a new media_generation (cached blocks,
 *    queued requests and open handles of the old medium carry the old one
 *    and fail), capacity 0, media_changed kept set: block_io refuses every
 *    READ/WRITE (Linux scsi_io_completion_action: a removable device's
 *    UNIT ATTENTION sets sdev->changed, "quietly refuse further access",
 *    and sd_setup_read_write_cmnd fails "device offline or changed" until
 *    the medium is revalidated; FastFAT verfysup.c FatVerifyVcb raises
 *    STATUS_VERIFY_REQUIRED for every request while DO_VERIFY_VOLUME is set,
 *    until FatPerformVerify/FatVerifyVolume has decided about the volume);
 * 2. if a medium was present, outside the reservation,
 *    storage_removable_media_changed with capacity 0: the storage layer
 *    retires the old volumes by surprise removal (no media I/O) and leaves
 *    the empty letter;
 * 3. with a medium, sd_revalidate_disk (revalidate; its own commands pass,
 *    `revalidating`), then media_changed is cleared;
 * 4. with a usable medium, storage_removable_media_changed again with its
 *    capacity: it is mounted on the same letter.
 * A card removed needs 1-2, a card inserted into an empty reader 1, 3 and
 * 4. The whole sequence runs under one bind-like deadline (bind_cancel).
 * fx-usbstick round 3: a UNIT ATTENTION on a present medium (media_attention)
 * is first verified (media_verify, Windows' behaviour); the same medium ends
 * the check there with nothing retired, another one continues at 1.
 * Linux reports DISK_EVENT_MEDIA_CHANGE and leaves the remount to user
 * space (udisks); here the storage layer does it, as Windows 98 verifies a
 * removable volume after a media change. 0 with a medium published,
 * -FS_ENXIO without a usable medium, another error otherwise. */
static int media_check(struct storage *store, struct usb_device *d, const char *source)
{
    struct usb_storage *s=&d->storage; struct usb_host *h=d->host; struct blkdev *b=&s->block;
    usb_host_take(h);
    int e=-FS_EIO;
    if (s->online && !s->ejected && !b->quarantined && live(d)) {
        for (unsigned tries=1;;tries++) {
            e=ready(d);
            if (!e || b->quarantined || e!=-FS_EIO || s->sense_key!=6 || s->asc==0x3a ||
                tries>=USB_STORAGE_TUR_RETRIES) break;
        }
    }
    if (b->quarantined || !s->online || s->ejected || (e && e!=-FS_EIO) || (e && !live(d))) {
        usb_host_drop(h); return e ? e : -FS_EIO;
    }
    bool present=!(e && medium_absent(s));
    bool changed=s->media_changed || present!=s->medium_present;
    if (!changed) { usb_host_drop(h); return present && b->capacity ? 0 : -FS_ENXIO; }
    /* fx-usbstick round 3: a UNIT ATTENTION on the present medium is
     * verified first (media_verify); only another medium is a change. */
    bool was_present=s->medium_present;
    if (present && was_present && s->media_attention && b->capacity) {
        usb_host_drop(h);
        if (!media_verify(store,d,source)) return 0;
        usb_host_take(h);
        if (b->quarantined || !s->online || s->ejected || !live(d)) { usb_host_drop(h); return -FS_EIO; }
        present=s->medium_present; /* the revalidation may have found it gone */
    }
    s->media_attention=false;
    /* 1. */
    uint32_t old=b->media_generation;
    b->media_generation=gen_alloc();
    b->capacity=0; s->medium_present=present; s->media_changed=true;
    /* Requests waiting for a verify (block_io) see the new generation. */
    fs_lock_take(&s->requests.lock); fs_event_wake(&s->requests.changed); fs_lock_drop(&s->requests.lock);
    klog("[usb-storage] media_change addr=%u present=%u was_present=%u sense=%02x/%02x/%02x source=%s generation=%u old=%u",
         d->address,present,was_present,e ? s->sense_key : 0u,e ? s->asc : 0u,e ? s->ascq : 0u,source,
         b->media_generation,old);
    usb_host_drop(h);
    s->binding=true; s->bind_started_ms=h->io.now(h->io.cookie);
    s->bind_deadline=s->bind_started_ms+USB_BIND_TIMEOUT_MS; s->bind_stage_active=false;
    /* 2. */
    if (was_present) {
        bind_stage_begin(d,"media_retire");
        e=storage_removable_media_changed(store,b,bind_cancel,bind_pause,d);
        bind_stage_finish(d,e);
        klog("[usb-storage] media_retired addr=%u generation=%u result=%d",d->address,b->media_generation,e);
        if (e) {
            /* The old volumes may still be there: I/O stays refused and the
             * next turn retries the whole sequence. */
            s->medium_present=was_present; s->binding=false; return e;
        }
    }
    /* 3. */
    s->revalidating=true;
    e=present ? revalidate(d,false) : 0;
    bind_stage_finish(d,e);
    if (s->bind_reserved) { usb_host_drop(h); s->bind_reserved=false; }
    s->revalidating=false;
    if (e || b->quarantined) { s->binding=false; return e ? e : -FS_EIO; }
    s->media_changed=false; s->media_changes++;
    klog("[usb-storage] media addr=%u present=%u sectors=%llu block=%u generation=%u mode=%s",
         d->address,s->medium_present,(unsigned long long)b->capacity,blkdev_logical_block_size(b),b->media_generation,
         !b->capacity ? "no_medium" : !blkdev_durable(b) ? (s->write_protected ? "ro_write_protected" : "ro_no_flush") :
         s->write_through ? "rw_write_through" : "rw_capable");
    /* 4. */
    e=0;
    if (b->capacity) {
        bind_stage_begin(d,"media");
        e=storage_removable_media_changed(store,b,bind_cancel,bind_pause,d);
        bind_stage_finish(d,e);
        klog("[usb-storage] media_changed addr=%u generation=%u result=%d changes=%u",d->address,b->media_generation,e,s->media_changes);
    }
    s->binding=false;
    return e ? e : b->capacity ? 0 : -FS_ENXIO;
}
/* Completes usb_storage_media_poll requests up to seq. */
static void media_poll_complete(struct usb_storage *s, uint32_t seq, int result)
{
    struct blk_queue *q=&s->requests;
    fs_lock_take(&q->lock);
    if ((int32_t)(seq-s->media_poll_done)>0) { s->media_poll_done=seq; s->media_poll_result=result; }
    fs_event_wake(&q->changed); fs_lock_drop(&q->lock);
}
/* One medium check of a published device: sd_check_events for removable
 * media, the f1-74 readiness check (TEST UNIT READY, a failure loses the
 * device) for a fixed medium. */
static int medium_service(struct storage *store, struct usb_device *d, const char *source)
{
    struct usb_storage *s=&d->storage;
    int e=s->removable ? media_check(store,d,source) : block_media(&s->block);
    if (!s->removable && !e) e=s->block.capacity ? 0 : -FS_ENXIO;
    s->next_check=d->host->io.now(d->host->io.cookie)+
        (s->medium_present && s->block.capacity ? USB_STORAGE_READY_CHECK_MS : USB_STORAGE_MEDIA_POLL_MS);
    return e;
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
        if (s->published && s->online && !s->ejected && !s->block.quarantined) {
            uint32_t want=__atomic_load_n(&s->media_poll_requests,__ATOMIC_ACQUIRE);
            bool requested=want!=s->media_poll_done;
            if (requested || s->media_changed || usb_expired(h,s->next_check)) {
                int e=medium_service(store,d,requested ? "request" : s->media_changed ? "command" : "poll");
                if (requested) media_poll_complete(s,want,e);
            }
        }
        if (s->published && (!s->online || s->block.quarantined || !d->present)) {
            storage_remove_removable(store,&s->block,true);
            s->published=false;
            klog("[usb-storage] detached addr=%u reason=%s",d->address,d->reason);
            media_poll_complete(s,s->media_poll_requests,-FS_EIO);
        } else if (s->online && !s->published && !s->ejected) {
            bind_stage_begin(d,"mount");
            /* I2: an empty reader (capacity 0) publishes its empty letter
             * through the same call (Windows 98: removable drive, no media). */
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
                if (!s->block.capacity)
                    klog("[usb-storage] volume addr=%u medium=%u letter=empty",d->address,s->medium_present);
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
     * (storage_remove_removable_locked handles both kinds), and since round
     * 2 a blank medium's letter (no file system). Round 2 (I2): an empty
     * card reader's letter is not a present volume (mount.c: slot
     * VFS_SLOT_REMOVABLE, no_media); storage_removable_empty_locked names
     * its reader, and storage_remove_removable_locked(..., false) marks it
     * safely removed and clears the letter. Safely Remove stops the device. */
    struct blkdev *b=v->present && v->removable ? v->part.parent : 0;
    bool mounted=store->vfs.volumes[drive]==&v->fat || (v->rofs && store->vfs.ro_volumes[drive]==&v->rofs->ro);
    if (!b || !(mounted || v->unformatted)) b=storage_removable_empty_locked(store,drive);
    if (b && b->read==queued_block_read) {
        if (b->media_generation!=generation) e=-FS_EIO;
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
                klog("[usb-storage] safely_removed addr=%u drive=%c generation=%u medium=%u",
                     d->address,'A'+drive,generation,!!b->capacity);
            }
        }
    }
    klog("[usb-storage] removal drive=%c generation=%u result=%d reason=%s",
         'A'+drive,generation,e,!e ? "safely_removed" : e==-FS_EBUSY ? "open_files" : "removal_failed");
    vfs_unlock(&store->vfs); return e;
}
/* Without a worker task (host harnesses, or before usb_init starts the
 * workers) or on the worker itself, the caller runs the check. */
static bool media_poll_inline(const struct usb_host *h)
{
#ifndef CIUKI_USB_HOST
    return !h->rh_worker || (void *)g_current==h->rh_worker;
#else
    return !h->rh_worker;
#endif
}
int usb_storage_media_poll(struct blkdev *b, uint32_t timeout_ms)
{
    if (!b || b->read!=queued_block_read || !b->ctx) return -FS_EINVAL;
    struct usb_device *d=b->ctx; struct usb_storage *s=&d->storage; struct usb_host *h=d->host;
    struct blk_queue *q=&s->requests;
    if (!s->bound || !s->online || !s->published || s->ejected || b->quarantined || !d->present) return -FS_EIO;
    if (media_poll_inline(h)) {
        struct storage *store=storage_get();
        if (!store || !store->ready || store->stopped) return -FS_EIO;
        return medium_service(store,d,"request");
    }
    fs_lock_take(&q->lock);
    uint32_t want=++s->media_poll_requests;
    fs_lock_drop(&q->lock);
    /* Wake the topology worker as usb_hid_service does for general work;
     * without the wake it still serves the request within one 250 ms turn. */
    h->irq_pending=true; kwait_wake_all(&h->changed);
    uint64_t start=h->io.now(h->io.cookie);
    int result=-VFS_ETIMEOUT;
    fs_lock_take(&q->lock);
    for (;;) {
        if ((int32_t)(s->media_poll_done-want)>=0) { result=s->media_poll_result; break; }
        /* A lost device's requests are completed by the worker's removal
         * (usb_storage_service); only an ejected or unplugged one, which
         * the worker no longer serves, ends the wait here. A quarantine
         * flag seen meanwhile may be transient (the storage layer's
         * surprise removal of the old medium's volumes). */
        if (s->ejected || !d->present) { result=-FS_EIO; break; }
        uint64_t elapsed=h->io.now(h->io.cookie)-start;
        if (elapsed>=timeout_ms) break;
        uint64_t left=timeout_ms-elapsed;
        fs_event_wait_ms(&q->changed,&q->lock,left<50u ? (uint32_t)left : 50u);
    }
    fs_lock_drop(&q->lock);
    if (result==-VFS_ETIMEOUT)
        klog("[usb-storage] media_poll addr=%u result=timeout timeout_ms=%u",d->address,timeout_ms);
    return result;
}
