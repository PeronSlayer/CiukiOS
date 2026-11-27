#include "../boot_buffers_fixture.h"
/* Production BOT/block/mount/cache/VFS over private mkfs FAT mappings.
 * No copied image, QEMU or controller substitute in usb_storage.c.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <ciuki/kernel.h>
#include <ciuki/usb.h>
#include <ciuki/storage.h>
#include "uhci_model.h"
struct ciuki_boot_info g_boot;
static gen_t generation;
gen_t gen_alloc(void) { return ++generation; }
static char records[512*1024]; /* retain the bounded becoming-ready replay */
static size_t records_at;
static void (*log_hook)(const char *, size_t);
static void (*sleep_hook)(void);
static void (*port_read_hook)(void);
static void (*hid_poll_hook)(struct usb_device *,struct usb_hid *);
static bool (*private_transaction_hook)(uint32_t,uint32_t,volatile uint32_t *);
static void (*command_hook)(void); /* f1-96: after a CBW is decoded */
static void (*bulk_packet_hook)(void); /* caller stop during data/CSW */
static bool (*qh_advance_hook)(void *,uint32_t,volatile uint32_t *,uint32_t);
void klog_diag(const char *fmt,...)
{
    if (!(g_boot.flags & CBI_F_DIAG_VERBOSE)) return;
    char record[256];va_list ap;va_start(ap,fmt);
    kvsnprintf(record,sizeof(record),fmt,ap);va_end(ap);klog("%s",record);
}
void klog_periodic(const char *fmt, ...) __attribute__((alias("klog")));
void klog(const char *fmt,...)
{
    char record[256];va_list ap;va_start(ap,fmt);int n=kvsnprintf(record,sizeof(record),fmt,ap);va_end(ap);
    assert(n>=0 && n<(int)sizeof(record));
    if(records_at+(unsigned)n+2<sizeof(records)) {
        memcpy(records+records_at,record,(unsigned)n);records_at+=(unsigned)n;
        records[records_at++]='\n';records[records_at]=0;
    }
    if(getenv("USB_TEST_LOG")) fprintf(stderr,"%s\n",record);
    if(log_hook) { log_hook(record,(size_t)n); log_hook("\n",1); }
}
/* usb_attach is intentionally not used by this packet-level peripheral model;
 * the register/DMA engines have their own production suite. */
void usb_hid_poll(struct usb_device *d,struct usb_hid *h) { if(hid_poll_hook)hid_poll_hook(d,h); }
void usb_hid_release(struct usb_device *d,struct usb_hid *h) { (void)d;(void)h; }
int registry_quarantine(int h,gen_t g) { (void)h;(void)g;assert(!"unexpected host quarantine");return 0; }
static bool irq_lease_lost;
bool registry_valid(int h,gen_t g) { (void)g;return h!=1 || !irq_lease_lost; }
int irq_chain_remove(unsigned irq,irq_chain_handler_t handler,const char *owner)
{ (void)irq;(void)handler;(void)owner;assert(irq_lease_lost);return -EINVAL; }
unsigned irq_wakes;
void kwait_wake_all(struct kwait *q) { assert(q);irq_wakes++; }
void kwait_wake_io(struct kwait *q) { kwait_wake_all(q); }
void kwait_wake_irq(struct kwait *q, bool io) { if(io) kwait_wake_io(q); else kwait_wake_all(q); }
const struct usb_hc_ops usb_ohci_ops={0};
static struct model {
    struct usb_host h;
    _Alignas(4096) uint8_t dma[USB_DMA_BYTES];
    uint8_t *image, *second_image;
    unsigned second;
    unsigned storage_slot;
    size_t bytes;
    uint8_t setup[8], cbw[32], response[36], sense[18], mbr[512];
    unsigned cbw_at, at, remaining, total, offset, status, in_toggle, out_toggle;
    unsigned commands, writes, flushes, resets, clear_in, clear_out, packets;
    unsigned stage; /* 0 CBW, 1 data, 2 CSW */
    uint64_t now;
    bool connected, max_lun_stall, no_flush, wp, phase_error, bad_tag, bad_signature, bad_residue, short_csw;
    bool data_stall, csw_stall, cbw_stall, timeout, remove_data, ua, no_medium, fail_flush;
    bool forever_data, forever_csw, forever_stall, nak_capacity, nak_mount, slow_all;
    bool nak_prepare, nak_eighth;
    unsigned read_commands;
    unsigned read_fault_kind, read_fault_commands, read_limit, read_csw_stalls;
    unsigned sector_size, initial_ua;
    unsigned ua_asc; /* fx-usbstick round 3: the UNIT ATTENTION's ASC (0: 28h) */
    unsigned no_medium_at; /* round 3: the medium leaves at this TEST UNIT READY (ready_commands) */
    bool never_ready, frozen_clock;
    unsigned not_ready_ascq, ready_commands, flush_delay, first_read_delay;
    uint64_t ready_at;
    bool uhci, data_babble, data_crc, clear_fail, reset_fail, late_ack, latched, mode_stall;
    unsigned inquiry_bytes, capacity_bytes, inquiry_delay, inquiry_delays, inquiries, modes, naks, reset_order, frame_offset, late_acks;
    unsigned mode_csw_stalls;
    /* f1-96: a device transfer limit in sectors and its reaction to a longer
     * READ(10)/WRITE(10): 1 data STALL + failed CSW (ILLEGAL REQUEST), 2 data
     * STALL + phase error, 3 short IN data + passed CSW with residue, 4 CBW
     * STALL. read_bad_residue corrupts that many READ(10) CSW residues. */
    unsigned transfer_limit, limit_reaction, read_bad_residue, max_read_sectors, max_write_sectors;
    bool limit_writes_only, limit_phase;
    uint64_t command_at;
    uint32_t injected_status;
    uint32_t latched_qh, latched_td, hc_status;
    unsigned interrupt_mask, native_gate;
    /* f1-96b: an HC that stops executing bulk TDs (untouched, no NAK) until
     * the driver unlinks the bulk QH; a device that NAKs the class reset's
     * status stage for reset_nak_ms; a READ(10) data stage NAKed at byte
     * data_nak_offset until data_nak_ms after its CBW. */
    bool wedged, data_nak;
    unsigned reset_nak_ms, data_nak_offset, data_nak_ms;
    /* fx-17: a flash stick NAKs one IN token after every nak_every data
     * packets of a READ(10) (fetching its next page); no_reclamation removes
     * the driver's FSBR loop from the modelled schedule (negative control). */
    unsigned nak_every, nak_seen; bool no_reclamation;
    uint64_t setup_at;
    /* fx-usbstick (Linux v6.12 usb-storage/sd behaviour): a 32-byte CBW
     * (US_FL_BULK32); INQUIRY version byte; START STOP UNIT count and the
     * spin-up time it starts; capacity reported by READ CAPACITY(10)
     * (rc10_lba, 0 = from the image) and (16) (rc16_sectors, 0 = refused
     * with ILLEGAL REQUEST 20h); a residue reported with complete data on
     * one opcode; device response lengths of REQUEST SENSE and MODE SENSE;
     * the write-protect bit only in MODE SENSE(10); a 64-sector window of
     * the medium at window_lba for capacities larger than the image; a
     * 13-byte CSW sent in place of the data stage; the CDBs of the last
     * READ/WRITE and of the last command of each length. */
    bool cbw32, skip_data_phase;
    unsigned inquiry_version, start_stops, spinup_ms, request_senses, sense_alloc, mode_alloc;
    unsigned mode_bytes, mode10_wp, sense_bytes, rc16_commands, rc10_commands;
    uint32_t rc10_lba; uint64_t rc16_sectors; uint32_t rc16_block;
    uint8_t bogus_residue_cmd; uint32_t bogus_residue;
    uint64_t window_lba; uint8_t window[64*512];
    uint8_t last_rw[16], last_cdb_len; unsigned rw16_commands, mode10_commands;
    uint64_t last_rw_lba; uint32_t last_rw_count;
    /* GET MAX LUN requests; a 96-byte REQUEST SENSE failed with CHECK
     * CONDITION; descriptor-format (72h) sense; zero-length packets sent
     * before the CSW. */
    unsigned max_lun_requests, zlp_csw, sense_additional; bool sense96_fail, descriptor_sense;
    /* fx-usbstick round 2: the opcodes of every CBW in order (command log),
     * the SETUP packets of every control request, the init functions'
     * CBWs (UCR-61S2B ECh, Option REZERO UNIT 01h) and their raw bytes, a
     * Sierra SWoC information block, an INQUIRY vendor/product override,
     * and a clock that advances by now_step on every reading (a waiter's
     * bound without a worker). */
    uint8_t ops[256]; unsigned op_count;
    uint8_t setups[16][8]; unsigned setup_count;
    uint8_t init_cbw[32]; unsigned init_cbws, rezeros;
    uint8_t swoc[60]; unsigned swoc_requests, swoc_bytes;
    const char *inquiry_text; unsigned now_step;
    /* READ(10)s to let through before nak_mount NAKs (the bind's block-zero
     * read), and how many first READ(10)s first_read_delay slows. */
    unsigned nak_mount_after, slow_reads;
    bool fail_lba0; /* READ of LBA 0: data sent, CHECK CONDITION 03/11/00 */
    bool not_removable; /* INQUIRY RMB=0 (a fixed medium) */
} m;
static int packet(struct usb_device *,unsigned,unsigned,unsigned,void *,unsigned,bool);
static struct usb_device *device(void);
/* fx-usbstick round 2: tests/host/usb/media_changed_stub.c, D2's side of the
 * card-reader interface in storage_run.sh/ehci_run.sh. Weak: the fairness
 * group of host_fs_tests.sh includes this file without the stand-in. */
extern unsigned stub_media_changed_calls __attribute__((weak)), stub_empty_letters __attribute__((weak));
extern uint64_t stub_media_changed_capacity __attribute__((weak));
extern uint32_t stub_media_changed_generation __attribute__((weak)), stub_media_changed_lbs __attribute__((weak));
extern int stub_media_changed_force __attribute__((weak));
extern uint64_t stub_media_changed_log[8] __attribute__((weak));
extern void (*stub_media_changed_hook)(struct blkdev *) __attribute__((weak));
/* At every storage_removable_media_changed call of a change: no WRITE has
 * reached the device since the change was armed, the generation is new;
 * at the retiring call (capacity 0) READ/WRITE are refused without a
 * command (media_changed); at the mounting call the fence is lifted. */
static unsigned hook_writes, hook_calls;
static uint32_t hook_generation;
static void between_calls(struct blkdev *dev)
{
    uint8_t b[512]={0};unsigned commands=m.commands;
    assert(dev==&device()->storage.block && m.writes==hook_writes && dev->media_generation!=hook_generation);
    if(!dev->capacity) {
        assert(device()->storage.media_changed);
        assert(dev->write(dev,0,1,b)<0 && dev->read(dev,0,1,b)<0 && m.commands==commands);
    } else assert(!device()->storage.media_changed);
    hook_calls++;
}
static void hook_arm(void)
{ hook_writes=m.writes;hook_generation=device()->storage.block.media_generation;hook_calls=0;
  if(&stub_media_changed_hook) stub_media_changed_hook=between_calls; }
/* The letter of the device's mounted volume (the stand-in remounts a new
 * medium with the real add, which does not reuse a USB letter; D2 keeps
 * it), -1 without one. */
static int usb_letter(void)
{
    struct storage *s=storage_get();
    for(unsigned d=4;d<26;d++)
        if(s->volumes[d].present && s->volumes[d].removable && s->volumes[d].part.parent==&device()->storage.block &&
           (s->vfs.volumes[d]==&s->volumes[d].fat || (s->volumes[d].rofs && s->vfs.ro_volumes[d]==&s->volumes[d].rofs->ro)))
            return (int)d;
    return -1;
}
static void stub_reset(void)
{
    if(&stub_media_changed_calls) stub_media_changed_calls=0;
    if(&stub_empty_letters) stub_empty_letters=0;
    if(&stub_media_changed_capacity) stub_media_changed_capacity=0;
    if(&stub_media_changed_generation) stub_media_changed_generation=0;
    if(&stub_media_changed_force) stub_media_changed_force=0;
    if(&stub_media_changed_hook) stub_media_changed_hook=NULL;
}
static uint32_t be32(const uint8_t *b) {return (uint32_t)b[0]<<24|(uint32_t)b[1]<<16|(uint32_t)b[2]<<8|b[3];}
static void put32(uint8_t *b,uint32_t v) {b[0]=v>>24;b[1]=v>>16;b[2]=v>>8;b[3]=v;}
static uint64_t now(void *c) { (void)c; if(m.now_step) m.now+=m.now_step; return m.frozen_clock ? 0 : m.now; }
/* Bytes per logical block of the modelled medium (READ CAPACITY block
 * length; 0 is answered as 0 and the driver assumes 512). */
static unsigned block_bytes(void) { return m.sector_size ? m.sector_size : 512u; }
static volatile uint32_t *uhci_dma(void *c,uint32_t address,unsigned bytes)
{
    (void)c;assert(address>=m.h.dma_phys && address-m.h.dma_phys<=USB_DMA_BYTES-bytes);
    return (volatile uint32_t *)(m.dma+(address-m.h.dma_phys));
}
static bool uhci_transaction(void *c,uint32_t address,uint32_t qh,volatile uint32_t *td)
{
    (void)c;
    if(address!=m.h.dma_phys+USB_TD && !(address>=m.h.dma_phys+USB_BULK_TD && address<m.h.dma_phys+USB_BULK_TD+USB_BULK_BATCH*16)) {
        assert(private_transaction_hook);return private_transaction_hook(address,qh,td);
    }
    assert(qh==m.h.dma_phys+(((td[2]>>15)&15) ? USB_UHCI_BULK_QH:USB_UHCI_CONTROL_QH));
    if(m.wedged && address!=m.h.dma_phys+USB_TD) return false; /* never executed */
    unsigned other=((td[2]>>15)&15) ? USB_UHCI_CONTROL_QH:USB_UHCI_BULK_QH;
    assert(uhci_dma(NULL,m.h.dma_phys+other,8)[1]&1); /* shared TD has one owner */
    assert(address==m.h.dma_phys+USB_TD ? td[0]==1 && td[3]==m.h.dma_phys+USB_BUFFER :
           td[3]==m.h.dma_phys+USB_BULK_BUFFER+(address-m.h.dma_phys-USB_BULK_TD)*4);
    unsigned n=(((td[2]>>21)&0x7ff)+1)&0x7ff;
    assert(n<=64 && ((td[2]>>8)&127)==device()->address);
    int got=packet(device(),(td[2]>>15)&15,td[2]&255,(td[2]>>19)&1,m.dma+(td[3]-m.h.dma_phys),n,false);
    if(got==-USB_EAGAIN) {
        td[1]|=1u<<19;m.naks++;
        if(m.late_ack) {m.latched=true;m.latched_qh=qh;m.latched_td=address;}
        return false;
    }
    td[1]&=~(0xffu<<16|0x7ffu);
    if(got<0) td[1]|=m.injected_status ? m.injected_status : got==-USB_EPIPE ? 1u<<22 : 1u<<18;
    else td[1]|=((unsigned)got-1)&0x7ff;
    m.injected_status=0;
    return got>=0;
}
static void sleep_ms(void *c,unsigned ms)
{
    (void)c;
    while(ms--) {
        m.now++;
        if(!m.uhci) { if(sleep_hook)sleep_hook();continue; }
        unsigned frame=(unsigned)(m.now+m.frame_offset)&1023;
        struct uhci_model_io io={NULL,uhci_dma,uhci_transaction,&m.hc_status,qh_advance_hook,
            m.no_reclamation ? m.h.dma_phys+USB_UHCI_TERM_QH : 0};
        assert(!uhci_model_frame(&io,((uint32_t *)m.dma)[frame]));
        if(m.latched && (uhci_dma(NULL,m.latched_qh,8)[1]&1)) {
            /* The HC fetched this TD before unlink and completes it while
             * the driver is waiting for retirement. No new TD is queued. */
            volatile uint32_t *td=uhci_dma(NULL,m.latched_td,16);
            assert(td[1]&(1u<<23));m.latched=false;m.late_ack=false;
            m.inquiry_delay=0;m.late_acks++;
            assert(uhci_transaction(NULL,m.latched_td,m.latched_qh,td));
        }
        if(m.h.irq_attached && m.interrupt_mask && (m.native_gate&0x2000) && m.hc_status)
            assert(usb_host_irq(&m.h));
        if(sleep_hook)sleep_hook();
    }
}
static uint32_t read_reg(void *c,unsigned off,unsigned width)
{
    (void)c;assert(width==2);
    if(off==0) return 0xc1;
    if(off==2) return m.hc_status;
    if(off==4) return m.interrupt_mask;
    if(off==6) return (unsigned)(m.now+m.frame_offset)&0x7ff;
    if(off==0x10 || off==0x12) {if(port_read_hook)port_read_hook();return m.connected ? 0x85 : 0x80;}
    assert(!"unexpected UHCI register");return 0;
}
static void write_reg(void *c,unsigned off,uint32_t value,unsigned width)
{ (void)c;assert((off==2 || off==4) && width==2);if(off==4)m.interrupt_mask=value;else m.hc_status&=~value; }
static uint32_t irq_config_read(void *c,unsigned off,unsigned width)
{ (void)c;assert(off==0xc0 && width==2);return m.native_gate; }
static void irq_config_write(void *c,unsigned off,uint32_t value,unsigned width)
{ (void)c;assert(off==0xc0 && width==2);m.native_gate=value&0x20bf; }
static unsigned port_status(struct usb_host *h,unsigned p)
{ (void)h; assert(p==device()->root_port); return m.connected ? 3 : 0; }
static void failed(unsigned key,unsigned asc)
{
    memset(m.sense,0,sizeof(m.sense)); m.sense[0]=0x70; m.sense[2]=(uint8_t)key;
    m.sense[7]=10; m.sense[12]=(uint8_t)asc; m.status=1;
}
static bool over_limit(const uint8_t *cdb,unsigned bytes)
{
    return m.transfer_limit && (cdb[0]==0x2a || (cdb[0]==0x28 && !m.limit_writes_only)) &&
           bytes/512>m.transfer_limit;
}
static void start_command(void)
{
    assert(fs_rd32(m.cbw)==0x43425355 && m.cbw[13]==0 && m.cbw[14]>=6 && m.cbw[14]<=16);
    m.last_cdb_len=m.cbw[14];
    if(m.op_count<sizeof(m.ops)) m.ops[m.op_count]=m.cbw[15];
    m.op_count++;
    m.commands++; m.status=0; m.total=fs_rd32(m.cbw+8); m.remaining=m.total; m.at=0;
    m.command_at=m.now;
    m.stage=m.remaining ? 1 : 2;
    const uint8_t *c=m.cbw+15; memset(m.response,0,sizeof(m.response));
    switch(c[0]) {
    case 0x12: assert(m.total==36);m.inquiries++;m.response[1]=m.not_removable ? 0 : 0x80;m.response[2]=(uint8_t)m.inquiry_version;m.response[4]=31;
        if(fs_rd32(m.cbw+4)==0x78563412) {m.init_cbws++;memcpy(m.init_cbw,m.cbw,31);} /* option_inquiry's CBW */
        memcpy(m.response+8,m.inquiry_text ? m.inquiry_text : "CIUKI   USB MODEL       1.00",28);break;
    case 0xec: /* UCR-61S2B activation (initializers.c): no data, status good */
        assert(!m.total && m.cbw[14]==12);m.init_cbws++;memcpy(m.init_cbw,m.cbw,31);break;
    case 0x01: /* Option REZERO UNIT (option_ms.c): one byte IN */
        assert(m.total==1 && m.cbw[12]==0x80);m.rezeros++;memcpy(m.init_cbw,m.cbw,31);break;
    case 0x03: assert(m.total==18 || m.total==96);m.request_senses++;m.sense_alloc=m.total;
        if(m.total==96 && m.sense96_fail) {m.status=1;break;} /* m.sense keeps the pending condition */
        if(m.descriptor_sense) {m.response[0]=0x72;m.response[1]=m.sense[2];m.response[2]=m.sense[12];m.response[3]=m.sense[13];}
        else if(!m.sense[0]) {m.response[0]=0x70;m.response[7]=10;} /* NO SENSE, fixed format */
        else memcpy(m.response,m.sense,18);
        if(m.sense_additional) m.response[7]=(uint8_t)m.sense_additional; /* claims more than 18 bytes */
        break;
    case 0x1b: assert(!m.total && c[1]==1 && c[4]==1);m.start_stops++; /* IMMED, START */
        if(m.spinup_ms) {m.never_ready=false;m.ready_at=m.now+m.spinup_ms;}
        break;
    case 0x9e:
        assert(c[1]==0x10 && m.total==32 && c[13]==32);m.rc16_commands++;
        if(!m.rc16_sectors) {failed(5,0x20);break;}
        put32(m.response,(uint32_t)((m.rc16_sectors-1)>>32));put32(m.response+4,(uint32_t)(m.rc16_sectors-1));
        put32(m.response+8,m.rc16_block ? m.rc16_block : m.sector_size);break;
    case 0x5a: assert(m.total==192 && c[2]==0x3f && c[8]==192);m.modes++;m.mode10_commands++;m.mode_alloc=m.total;
        m.response[1]=6;m.response[3]=m.wp || m.mode10_wp ? 0x80:0;break;
    case 0x00:
        assert(!m.total);m.ready_commands++;
        if(m.no_medium_at && m.ready_commands>=m.no_medium_at) m.no_medium=true;
        if(m.ua || m.initial_ua) {m.ua=false;if(m.initial_ua)m.initial_ua--;failed(6,m.ua_asc ? m.ua_asc : 0x28);}
        else if(m.no_medium) failed(2,0x3a);
        else if(m.never_ready || m.now<m.ready_at) {failed(2,4);m.sense[13]=(uint8_t)m.not_ready_ascq;}
        break;
    case 0x25: assert(m.total==8);m.rc10_commands++;
        put32(m.response,m.rc10_lba ? m.rc10_lba : (uint32_t)((m.bytes+(uint64_t)(m.second ? m.second : m.offset)*512)/block_bytes()-1));
        put32(m.response+4,m.sector_size);break;
    case 0x35:
        assert(!m.total);m.flushes++;
        if(m.no_flush) failed(5,0x20); else if(m.fail_flush) failed(4,0x44);
        break;
    case 0x1a: assert(m.total==192 && c[1]==0 && c[2]==0x3f && c[4]==192);m.modes++;m.mode_alloc=m.total; /* DBD=0, all pages */
        m.response[0]=3;m.response[2]=m.wp ? 0x80:0;break;
    case 0x28: case 0x2a: case 0x88: case 0x8a: {
        bool sixteen=c[0]==0x88 || c[0]==0x8a;
        m.last_rw_lba=sixteen ? (uint64_t)be32(c+2)<<32|be32(c+6) : be32(c+2);
        m.last_rw_count=sixteen ? be32(c+10) : (unsigned)c[7]*256+c[8];
        memcpy(m.last_rw,c,16);if(sixteen)m.rw16_commands++;
        if(m.fail_lba0 && !m.last_rw_lba && (c[0]==0x28 || c[0]==0x88)) failed(3,0x11);
        assert(m.total==m.last_rw_count*block_bytes());
        if(c[0]==0x2a || c[0]==0x8a) {m.writes++;if(m.total/512>m.max_write_sectors)m.max_write_sectors=m.total/512;}
        else {m.read_commands++;if(m.total/512>m.max_read_sectors)m.max_read_sectors=m.total/512;}
        break;}
    default: assert(!"unexpected SCSI command");
    }
    if(command_hook) command_hook();
}
static void medium_bytes(void *buffer,unsigned n,bool write)
{
    uint64_t pos=m.last_rw_lba*block_bytes()+m.at;
    uint8_t *b=buffer;
    while(n) {
        unsigned take=n;
        if(m.window_lba && pos>=m.window_lba*block_bytes() && pos<m.window_lba*block_bytes()+sizeof(m.window)) {
            uint64_t at=pos-m.window_lba*block_bytes();
            if(take>sizeof(m.window)-at) take=(unsigned)(sizeof(m.window)-at);
            if(write) memcpy(m.window+at,b,take); else memcpy(b,m.window+at,take);
        } else if(pos<(uint64_t)m.offset*512) {
            assert(!write); if(take>512-pos%512)take=512-pos%512;
            if(pos<512)memcpy(b,m.mbr+(unsigned)pos,take);else memset(b,0,take);
        } else {
            bool second=m.second && pos>=(uint64_t)m.second*512;
            uint64_t at=pos-(uint64_t)(second ? m.second : m.offset)*512;
            uint8_t *image=second ? m.second_image : m.image;
            assert(at<m.bytes && take<=m.bytes-at);
            if(write) memcpy(image+at,b,take); else memcpy(b,image+at,take);
        }
        n-=take;b+=take;pos+=take;
    }
}
#ifndef USB_STORAGE_MODEL_PACKET_MAX
#define USB_STORAGE_MODEL_PACKET_MAX 64u
#endif
static int packet(struct usb_device *d,unsigned ep,unsigned pid,unsigned toggle,void *buffer,unsigned n,bool periodic)
{
    (void)d; assert(!periodic && n<=USB_STORAGE_MODEL_PACKET_MAX); m.packets++;
    uint8_t *b=buffer;
    if(!ep) {
        if(pid==USB_PID_SETUP) {
            assert(n==8);memcpy(m.setup,b,8);m.setup_at=m.now;
            if(m.setup_count<16) memcpy(m.setups[m.setup_count],b,8);
            m.setup_count++;return 8;
        }
        unsigned req=m.setup[1];
        if(req==0xfe && pid==USB_PID_IN && n) {m.max_lun_requests++;if(m.max_lun_stall)return -USB_EPIPE;b[0]=0;return 1;}
        if(m.setup[0]==0xc0 && req==0x0a && pid==USB_PID_IN && n) { /* Sierra GetSwocInfo */
            m.swoc_requests++;unsigned k=m.swoc_bytes<n ? m.swoc_bytes : n;memcpy(b,m.swoc,k);return (int)k;
        }
        if(!n) {
            if(req==0xff && m.now-m.setup_at<m.reset_nak_ms) return -USB_EAGAIN;
            if(req==0xff) {m.resets++;if(m.reset_fail)return -USB_EPIPE;m.stage=0;m.cbw_at=0;m.reset_order=1;}
            if(req==1) {
                if(m.clear_fail) {m.clear_fail=false;return -USB_EPIPE;}
                if(m.setup[4]&0x80){m.clear_in++;m.in_toggle=0;if(m.reset_order){assert(m.reset_order==1);m.reset_order=2;}}
                else{m.clear_out++;m.out_toggle=0;if(m.reset_order){assert(m.reset_order==2);m.reset_order=0;}}
            }
            return 0;
        }
        assert(!"unexpected control");
    }
    assert(ep==(pid==USB_PID_IN ? 1u : 2u));
    if(bulk_packet_hook) bulk_packet_hook();
    if(m.slow_all && m.now-m.command_at<700 && m.stage!=0) return -USB_EAGAIN;
    unsigned *expected=pid==USB_PID_IN ? &m.in_toggle : &m.out_toggle;
    assert(toggle==*expected);
    if(m.timeout) {m.timeout=false;return -USB_ETIMEDOUT;}
    if(m.stage==0) {
        assert(pid==USB_PID_OUT);
        if(m.cbw_stall) {m.cbw_stall=false;return -USB_EPIPE;}
        if(m.limit_reaction==4 && n==31 && !m.cbw_at && over_limit(b+15,fs_rd32(b+8))) return -USB_EPIPE;
        unsigned cbw_bytes=m.cbw32 ? 32u : 31u;
        assert(n<=cbw_bytes-m.cbw_at);memcpy(m.cbw+m.cbw_at,b,n);m.cbw_at+=n;
        if(m.cbw_at==cbw_bytes){m.cbw_at=0;assert(!m.cbw32 || !m.cbw[31]);start_command();}
    } else if(m.stage==1) {
        if(m.cbw[15]==0x28 && m.read_commands<=m.read_fault_commands &&
           m.read_fault_kind==1 && m.at==512) return -USB_EAGAIN;
        if(m.cbw[15]==0x28 && (m.read_commands==1 || m.read_commands<=m.slow_reads) &&
           m.now-m.command_at<m.first_read_delay) return -USB_EAGAIN;
        if(m.nak_every && m.cbw[15]==0x28 && m.at && !(m.at/64%m.nak_every) && m.nak_seen!=m.at) {m.nak_seen=m.at;return -USB_EAGAIN;}
        if(m.data_nak && m.cbw[15]==0x28 && m.at==m.data_nak_offset &&
           m.now-m.command_at<m.data_nak_ms) return -USB_EAGAIN;
        if(m.forever_data || (m.nak_capacity && m.cbw[15]==0x25) ||
           (m.nak_mount && m.cbw[15]==0x28 && m.read_commands>m.nak_mount_after) ||
           (m.nak_prepare && m.cbw[15]==0x28 && m.read_commands>=3) ||
           (m.nak_eighth && m.cbw[15]==0x28 && m.read_commands>=3 && m.at==448)) return -USB_EAGAIN;
        if(m.forever_stall && m.cbw[15]==0x12) {failed(3,0x11);m.stage=2;return -USB_EPIPE;}
        if(m.cbw[15]==0x12 && (!m.inquiry_delays || m.inquiries<=m.inquiry_delays) &&
           m.now-m.command_at<m.inquiry_delay) return -USB_EAGAIN;
        if(m.data_babble) {m.injected_status=(1u<<22)|(1u<<20);m.data_babble=false;return -USB_EIO;}
        if(m.data_crc) {m.injected_status=(1u<<22)|(1u<<18);m.data_crc=false;return -USB_EIO;}
        if(m.remove_data) {m.remove_data=false;m.connected=false;return -USB_EIO;}
        if(m.data_stall) {m.data_stall=false;failed(3,0x11);m.stage=2;return -USB_EPIPE;}
        if(!m.at && over_limit(m.cbw+15,m.total) && (m.limit_reaction==1 || m.limit_reaction==2)) {
            failed(5,0x24);m.stage=2;m.limit_phase=m.limit_reaction==2;return -USB_EPIPE;
        }
        if(m.cbw[15]==0x1a && m.mode_stall) {failed(5,0x20);m.stage=2;return -USB_EPIPE;}
        if(m.cbw[15]==0x1a && m.skip_data_phase && !m.at && pid==USB_PID_IN && n>=13) {
            /* The device goes straight to the status stage with a CSW. */
            uint8_t csw[13]={0};fs_wr32(csw,0x53425355);fs_wr32(csw+4,fs_rd32(m.cbw+4));fs_wr32(csw+8,m.total);
            memcpy(b,csw,13);m.skip_data_phase=false;m.stage=0;m.at=0;*(pid==USB_PID_IN ? &m.in_toggle : &m.out_toggle)^=1;return 13;
        }
        unsigned requested=n;
        if(m.cbw[15]==0x01 && n>m.remaining) n=m.remaining; /* option_rezero asks for 1024 */
        assert(n<=m.remaining && (pid==USB_PID_IN)==!!(m.cbw[12]&0x80));
        if(m.cbw[15]==0x28 && m.read_limit && n>m.read_limit-m.at) n=m.read_limit-m.at;
        unsigned limit_bytes=m.limit_reaction==3 && pid==USB_PID_IN && over_limit(m.cbw+15,m.total) ? m.transfer_limit*512 : 0;
        if(limit_bytes && n>limit_bytes-m.at) n=limit_bytes-m.at;
        if(m.cbw[15]==0x12 && n>m.inquiry_bytes-m.at) n=m.inquiry_bytes-m.at;
        if(m.cbw[15]==0x25 && n>m.capacity_bytes-m.at) n=m.capacity_bytes-m.at;
        unsigned answer=m.cbw[15]==0x03 ? m.sense_bytes : m.cbw[15]==0x1a ? m.mode_bytes :
                        m.cbw[15]==0x5a ? 8u : m.cbw[15]==0x9e ? 32u : ~0u;
        if(n>answer-m.at) n=answer-m.at;
        bool medium=m.cbw[15]==0x28 || m.cbw[15]==0x2a || m.cbw[15]==0x88 || m.cbw[15]==0x8a;
        if(medium) medium_bytes(b,n,pid==USB_PID_OUT);
        else {assert(pid==USB_PID_IN && m.at+n<=sizeof(m.response));memcpy(b,m.response+m.at,n);}
        m.at+=n;m.remaining-=n;if(!m.remaining || (m.cbw[15]==0x12 && m.at==m.inquiry_bytes) ||
            (m.cbw[15]==0x25 && m.at==m.capacity_bytes) || m.at==answer ||
            (m.cbw[15]==0x28 && (m.read_limit || limit_bytes) && n<requested)){m.stage=2;m.at=0;}
    } else {
        assert(pid==USB_PID_IN);
        if(m.cbw[15]==0x35 && m.now-m.command_at<m.flush_delay) return -USB_EAGAIN;
        if(m.forever_csw) return -USB_EAGAIN;
        if(m.cbw[15]==0x28 && m.read_commands<=m.read_fault_commands && m.read_fault_kind==2) return -USB_EAGAIN;
        if(m.csw_stall){m.csw_stall=false;return -USB_EPIPE;}
        if(m.cbw[15]==0x28 && m.read_csw_stalls){m.read_csw_stalls--;return -USB_EPIPE;}
        if(m.cbw[15]==0x1a && m.mode_csw_stalls){m.mode_csw_stalls--;return -USB_EPIPE;}
        if(m.zlp_csw && !m.at){m.zlp_csw--;*expected^=1;return 0;}
        bool bad=m.bad_signature || (m.cbw[15]==0x28 && m.read_commands<=m.read_fault_commands && m.read_fault_kind==3);
        uint8_t csw[13]={0};fs_wr32(csw,bad ? 0 : 0x53425355);
        bool bad_residue=m.bad_residue || (m.cbw[15]==0x28 && m.read_bad_residue && !m.at);
        if(m.cbw[15]==0x28 && m.read_bad_residue && !m.at)m.read_bad_residue--;
        fs_wr32(csw+4,fs_rd32(m.cbw+4)+(m.bad_tag?1:0));fs_wr32(csw+8,bad_residue ? m.total+1 : m.remaining);
        if(m.bogus_residue_cmd && m.cbw[15]==m.bogus_residue_cmd && !m.at) fs_wr32(csw+8,m.bogus_residue);
        csw[12]=m.phase_error || m.limit_phase ? 2 : (uint8_t)m.status;m.limit_phase=false;
        unsigned take=n;if(m.short_csw && take)take--;
        assert(m.at+take<=13);memcpy(b,csw+m.at,take);m.at+=take;
        if(m.at==13 || m.short_csw){m.stage=0;m.at=0;}
        *expected^=1;return (int)take;
    }
    *expected^=1;return (int)n;
}
static const struct usb_hc_ops ops={.port_status=port_status,.packet=packet};
static struct usb_device *device(void) {return &m.h.devices[m.storage_slot];}
static struct blkdev *block(void) {return &device()->storage.block;}
static void setup(const char *path,bool partitioned)
{
    memset(&m,0,sizeof(m));records_at=0;records[0]=0;m.inquiry_bytes=36;m.capacity_bytes=8;stub_reset();
    m.inquiry_version=2;m.sense_bytes=18;m.mode_bytes=4;
    irq_lease_lost=false;
    for(unsigned i=0;i<3;i++)m.h.claims[i]=-1;
    m.connected=true;m.sector_size=512;m.offset=partitioned?8:0;m.not_ready_ascq=1;
    int fd=open(path,O_RDONLY);assert(fd>=0);struct stat st;assert(!fstat(fd,&st));m.bytes=(size_t)st.st_size;
    m.image=mmap(NULL,m.bytes,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,0);assert(m.image!=MAP_FAILED);close(fd);
    if(partitioned) {fs_wr16(m.mbr+510,0xaa55);m.mbr[450]=fs_rd16(m.image+22) ? (fs_rd16(m.image+19) ? 1 : 6) : 0x0c;
        fs_wr32(m.mbr+454,m.offset);fs_wr32(m.mbr+458,(uint32_t)(m.bytes/512));}
    m.h.ready=true;m.h.device_count=1;m.h.ops=&ops;m.h.io.now=now;m.h.io.sleep=sleep_ms;m.h.io.read=read_reg;
    fs_lock_init(&m.h.transfer_lock);
    struct usb_device *d=device();d->host=&m.h;d->present=d->configured=true;d->ep0=64;d->address=1;
    d->storage=(struct usb_storage){.bound=true,.in=1,.out=2,.in_packet=64,.out_packet=64};
    assert(!storage_setup(storage_get(),CACHE_DEFAULT_BYTES));
}
static void use_uhci(void)
{
    m.uhci=true;m.h.ops=&usb_uhci_ops;m.h.dma=m.dma;m.h.dma_phys=0x100000;m.frame_offset=1990;
    m.h.io.read=read_reg;m.h.io.write=write_reg;
    m.h.io.config_read=irq_config_read;m.h.io.config_write=irq_config_write;
    m.interrupt_mask=0x0d;m.native_gate=0x2000;
    volatile uint32_t *qh=(volatile uint32_t *)(m.dma+USB_UHCI_CONTROL_QH);
    qh[0]=(m.h.dma_phys+USB_UHCI_BULK_QH)|2;qh[1]=1;
    /* The schedule tail as uhci.c start() builds it (fx-17): bulk QH ->
     * terminating QH (element: the inactive tail TD), whose horizontal link
     * the driver loops back to the control QH during a bulk stage. */
    qh=(volatile uint32_t *)(m.dma+USB_UHCI_BULK_QH);qh[0]=(m.h.dma_phys+USB_UHCI_TERM_QH)|2;qh[1]=1;
    qh=(volatile uint32_t *)(m.dma+USB_UHCI_TERM_QH);qh[0]=1;qh[1]=m.h.dma_phys+USB_TAIL;
    ((uint32_t *)(m.dma+USB_TAIL))[0]=1;((uint32_t *)(m.dma+USB_TAIL))[1]=0;
    for(unsigned i=0;i<1024;i++) ((uint32_t *)m.dma)[i]=(m.h.dma_phys+USB_ED)|2;
}
static void cleanup(void)
{storage_destroy(storage_get());assert(!fs_host_contig_live);fs_lock_destroy(&m.h.transfer_lock);
 if(device()->storage.bounce){fs_page_free(device()->storage.bounce);device()->storage.bounce=NULL;}assert(!munmap(m.image,m.bytes));if(m.second_image)assert(!munmap(m.second_image,m.bytes));}
static void attach(void)
{assert(!usb_storage_attach(device()));}
static void mount_device(void) {attach();usb_storage_service(&m.h);assert(storage_get()->vfs.volumes[4]);}
static unsigned clean_flag(void)
{
    struct fat_volume *f=&storage_get()->volumes[4].fat;
    if(f->type==12)return 1;
    unsigned at=f->reserved*512+f->type/8;
    return f->type==16 ? !!(fs_rd16(m.image+at)&0x8000) : !!(fs_rd32(m.image+at)&0x08000000);
}
static void io_mount(const char *path,bool partitioned,unsigned bits)
{
    setup(path,partitioned);m.max_lun_stall=true;m.initial_ua=1;mount_device();
    /* fx-17: a writable stick is read-write at publication, without an
     * ownership scan; only the clean flag is cleared (FAT12 has none). */
    struct storage *s=storage_get();assert(s->volumes[4].fat.type==bits && !s->volumes[4].fat.readonly && s->volumes[4].fat.removable_trusted);
    assert(s->volumes[4].fat.scan_deferred && !s->volumes[4].fat.scan_complete && (bits==12 ? !m.writes : m.writes>0) && (bits==12 || !clean_flag()));
    assert(s->volumes[4].part.start==m.offset && s->vfs.drive_flags[4]==VFS_DRIVE_REMOVABLE);
    assert(s->volumes[4].io.media_generation==block()->media_generation);
    struct vfs_table *t=calloc(1,sizeof(*t));assert(t && !vfs_table_init(&s->vfs,t,4));
    int h=vfs_open(t,"E:/SHORT.BIN",VFS_READ,VFS_DENY_NONE,0);assert(h>=0);
    uint8_t readback[512],payload[512];size_t done;
    assert(!vfs_read(t,h,readback,sizeof(readback),&done) && done==sizeof(readback));
    unsigned writes=m.writes,flushes=m.flushes;
    assert(usb_storage_eject(s,4,block()->media_generation)==-FS_EBUSY);
    assert(m.writes==writes && m.flushes==flushes && s->vfs.volumes[4]);
    assert(!vfs_close(t,h));
    assert(!storage_enable_write(s,4) && !s->volumes[4].fat.readonly);
    h=vfs_open(t,"E:/USB copy.bin",VFS_READ|VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_NONE,0);assert(h>=0);
    memset(payload,0xa7,sizeof(payload));assert(!vfs_write(t,h,payload,sizeof(payload),&done)&&done==sizeof(payload));
    uint64_t pos;assert(!vfs_seek(t,h,0,VFS_SEEK_SET,&pos));
    assert(!vfs_read(t,h,readback,sizeof(readback),&done)&&done==sizeof(readback)&&!memcmp(payload,readback,done));
    assert(!vfs_commit(t,h) && !vfs_close(t,h));
    uint32_t gen=block()->media_generation;
    assert(usb_storage_eject(s,4,gen+1)==-FS_EIO && s->vfs.volumes[4]);
    assert(!usb_storage_eject(s,4,gen));assert(!s->vfs.volumes[4] && clean_flag() && device()->storage.ejected);
    assert(!device()->storage.published && !device()->storage.online && !device()->storage.binding);
    assert(s->volumes[4].safely_removed && device()->present && device()->configured);
    unsigned commands_after=m.commands;
    usb_storage_service(&m.h); assert(m.commands==commands_after && !s->vfs.volumes[4]);
    m.connected=false; device()->present=false; usb_storage_detach(device());
    usb_storage_service(&m.h);
    assert(s->volumes[4].safely_removed && m.commands==commands_after);
    unsigned commands=m.commands;assert(block()->read(block(),0,1,readback)<0 && m.commands==commands);
    vfs_table_destroy(t);free(t);cleanup();
    printf("PASS USB FAT%u %s: read/copy/write/flush, E:, busy/stale eject, clean detach, disabled I/O\n",bits,partitioned?"MBR":"whole-disk");
}
static void errors(const char *path)
{
    for(unsigned mode=0;mode<10;mode++) {
        setup(path,false);mount_device();uint8_t b[512];unsigned before=m.commands;
        switch(mode) {
        case 0:m.cbw_stall=true;break;case 1:m.data_stall=true;break;case 2:m.phase_error=true;break;
        case 3:m.bad_tag=true;break;case 4:m.bad_signature=true;break;case 5:m.bad_residue=true;break;
        case 6:m.short_csw=true;break;case 7:m.timeout=true;break;case 8:m.remove_data=true;break;case 9:m.ua=true;break;
        }
        if(mode==1) {
            /* fx-17: MEDIUM ERROR (CHECK CONDITION 3/11/00 after a data
             * STALL) fails the read; the stick stays online and mounted. */
            assert(block()->read(block(),0,1,b)<0 && !block()->quarantined && device()->storage.online);
            assert(!block()->read(block(),0,1,b));usb_storage_service(&m.h);assert(storage_get()->vfs.volumes[4]);cleanup();continue;
        }
        if(mode==9) {
            /* fx-usbstick round 3: UNIT ATTENTION on a removable medium
             * (RMB=1): Windows classpnp answers STATUS_VERIFY_REQUIRED and
             * FastFAT verifies the volume (FatPerformVerify ->
             * FatVerifyVolume) and re-posts the request. The READ waits
             * for the verify (inline: no worker), which revalidates the
             * device, re-reads the partition table and the volume's
             * identity, keeps the volume (same media generation, no
             * storage_removable_media_changed) and issues the READ again. */
            uint32_t generation=block()->media_generation;int letter=usb_letter();
            uint32_t mounted=storage_get()->vfs.generation[letter];hook_arm();
            assert(!block()->read(block(),0,1,b) && !memcmp(b,m.image,512) && !block()->quarantined);
            assert(!device()->storage.media_changed && !device()->storage.media_attention && device()->storage.media_verifies==1);
            assert(block()->media_generation==generation && storage_get()->vfs.generation[letter]==mounted && usb_letter()==letter);
            assert(!stub_media_changed_calls && !hook_calls);
            assert(strstr(records,"[usb-storage] media_change addr=1 cmd=00 sense=06/28/00 source=command") && strstr(records,"verify=1"));
            assert(strstr(records,"result=0 reason=same") && strstr(records,"media_verified addr=1 result=0 state=same"));
            assert(strstr(records,"verify_retry addr=1 op=read lba=0 sectors=1 attempt=1"));
            /* A WRITE under a UNIT ATTENTION (29h, power on or bus reset)
             * is issued once the medium is verified, nothing earlier. */
            memcpy(b,m.image+512,512);unsigned writes=m.writes;m.ua=true;m.ua_asc=0x29;
            assert(!block()->write(block(),1,1,b) && m.writes==writes+1 && !memcmp(m.image+512,b,512));
            assert(device()->storage.media_verifies==2 && block()->media_generation==generation && strstr(records,"sense=06/29/00"));
            usb_storage_service(&m.h);assert(!stub_media_changed_calls && usb_letter()==letter);
            cleanup();continue;
        }
        assert(block()->read(block(),0,1,b)<0 && block()->quarantined);
        unsigned stopped=m.commands;assert(stopped>=before && block()->write(block(),1,1,b)<0 && m.commands==stopped);
        usb_storage_service(&m.h);assert(!storage_get()->vfs.volumes[4]);cleanup();
    }
    setup(path,false);mount_device();m.remove_data=true;uint8_t write_buffer[512]={0};unsigned issued=m.writes;
    assert(block()->write(block(),1,1,write_buffer)<0 && m.writes==issued+1 && block()->quarantined);
    unsigned commands=m.commands;assert(block()->write(block(),1,1,write_buffer)<0 && m.commands==commands);cleanup();
    setup(path,false);attach();m.csw_stall=true;uint8_t b[512];assert(!block()->read(block(),0,1,b)&&m.clear_in==1&&!block()->quarantined);cleanup();
    setup(path,false);mount_device();assert(!storage_enable_write(storage_get(),4));m.fail_flush=true;
    assert(usb_storage_eject(storage_get(),4,block()->media_generation)<0);
    assert(!device()->storage.ejected && block()->quarantined && !clean_flag());
    usb_storage_service(&m.h);assert(!storage_get()->vfs.volumes[4]);cleanup();
    /* fx-usbstick round 2: the medium gone (02/3A) with the reader still
     * attached: an empty letter, not a lost device. */
    setup(path,false);mount_device();m.no_medium=true;m.now+=2000;usb_storage_service(&m.h);
    assert(!storage_get()->vfs.volumes[4] && !block()->quarantined && !block()->capacity && !device()->storage.medium_present);
    assert(stub_media_changed_calls==1 && !stub_media_changed_capacity && device()->storage.published);cleanup();
    puts("PASS USB BOT errors: CBW/data/CSW stalls, phase/tag/signature/residue/length/timeout, I/O removal, media change/absence, failed flush, no write retry");
}
static void partitions(const char *path)
{
    setup(path,true);m.second=m.offset+(unsigned)(m.bytes/512)+8;
    int fd=open(path,O_RDONLY);assert(fd>=0);
    m.second_image=mmap(NULL,m.bytes,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,0);assert(m.second_image!=MAP_FAILED);close(fd);
    m.mbr[466]=m.mbr[450];fs_wr32(m.mbr+470,m.second);fs_wr32(m.mbr+474,(uint32_t)(m.bytes/512));
    mount_device();struct storage *s=storage_get();assert(s->vfs.volumes[4] && s->vfs.volumes[5]);
    assert(storage_add_removable(s,block())==-FS_EBUSY);
    struct vfs_table *t=calloc(1,sizeof(*t));assert(t && !vfs_table_init(&s->vfs,t,5));
    int h=vfs_open(t,"F:/SHORT.BIN",VFS_READ,VFS_DENY_NONE,0);assert(h>=0);
    unsigned writes=m.writes,flushes=m.flushes;
    assert(usb_storage_eject(s,4,block()->media_generation)==-FS_EBUSY && s->vfs.volumes[4] && s->vfs.volumes[5]);
    assert(m.writes==writes && m.flushes==flushes);assert(!vfs_close(t,h));
    uint8_t b[512];unsigned commands=m.commands;
    assert(block()->read(block(),block()->capacity,1,b)==-FS_EINVAL);
    assert(block()->read(block(),0,0,b)==-FS_EINVAL && block()->read(block(),0,129,b)==-FS_EINVAL && m.commands==commands);
    assert(!usb_storage_eject(s,5,block()->media_generation) && !s->vfs.volumes[4] && !s->vfs.volumes[5]);
    vfs_table_destroy(t);free(t);cleanup();
    puts("PASS USB multiple partitions: E:/F: offset views, busy peer preflight without writes/flush, whole-device removal, duplicate/range/request bounds");
}
static void readonly(const char *path)
{
    /* fx-17b: a stick without SYNCHRONIZE CACHE mounts read-write in
     * write-through mode; no flush is ever sent, safe removal still works. */
    setup(path,false);m.no_flush=true;mount_device();
    assert(!storage_get()->volumes[4].fat.readonly && device()->storage.write_through && m.writes);
    assert(strstr(records,"[usb-storage] flush addr=1 result=unsupported sense=05/20/00 cache=write_through"));
    assert(strstr(records,"mode=rw_write_through"));
    { struct vfs_table *t=calloc(1,sizeof(*t));assert(t && !vfs_table_init(&storage_get()->vfs,t,4));
      int h=vfs_open(t,"E:/WT.BIN",VFS_READ|VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_NONE,0);assert(h>=0);
      uint8_t p[4096];size_t done;memset(p,0x5c,sizeof(p));unsigned flushes=m.flushes,writes=m.writes;
      assert(!vfs_write(t,h,p,sizeof(p),&done) && done==sizeof(p) && !vfs_commit(t,h) && !vfs_close(t,h));
      assert(m.writes>writes && m.flushes==flushes);vfs_table_destroy(t);free(t); }
    assert(!usb_storage_eject(storage_get(),4,block()->media_generation) && clean_flag());cleanup();
    setup(path,false);m.wp=true;mount_device();assert(storage_get()->volumes[4].fat.readonly && !m.writes && strstr(records,"mode=ro_write_protected"));cleanup();
    setup(path,false);unsigned reserved=fs_rd16(m.image+14),fats=m.image[16],fsz=fs_rd16(m.image+22);
    assert(fsz);
    for(unsigned i=0;i<fats;i++) {uint8_t *flag=m.image+(reserved+i*fsz)*512+2;fs_wr16(flag,fs_rd16(flag)&~0x8000u);}
    /* fx-17: a dirty stick is writable at once, unwritten at insertion, and
     * a safe removal keeps the dirty indication for a later check. */
    mount_device();assert(!storage_get()->volumes[4].fat.readonly && storage_get()->volumes[4].fat.dirty_preserved && !m.writes);
    assert(!storage_enable_write(storage_get(),4));
    assert(!usb_storage_eject(storage_get(),4,block()->media_generation) && !clean_flag());cleanup();
    /* fx-usbstick round 2 (I1): 4096-byte logical blocks bind as Linux sd
     * binds them (capacity in 512-byte sectors, logical_block_size 4096);
     * a size sd does not support ("Unsupported sector size") leaves a
     * present medium with capacity 0, no command after READ CAPACITY. */
    setup(path,false);m.sector_size=4096;attach();
    assert(device()->storage.online && block()->logical_block_size==4096 && block()->capacity==m.bytes/4096*8 && !m.writes);cleanup();
    setup(path,false);m.sector_size=520;attach();
    assert(device()->storage.online && device()->storage.medium_present && !block()->capacity && !m.read_commands && !m.modes);
    assert(strstr(records,"block=520 source=rc10 cdb=10 quirks=00000000 blocks=0 supported=0"));cleanup();
    puts("PASS USB write admission: flush-less stick read-write in write-through mode (no flush sent), write-protected stays read-only without writes, dirty stick writable with its indication kept, 4096-byte blocks bound, unsupported sizes empty");
}
static void uhci_transport(const char *path)
{
    /* Real frame-paced TD processing, descriptor MPS=64, initial DATA0.
     * The device NAKs INQUIRY while preparing its response, with no ACK or
     * toggle change. This exposed the old 500 ms packet timeout. */
    setup(path,false);use_uhci();m.inquiry_delay=750;attach();
    /* INQUIRY, TEST UNIT READY, READ CAPACITY(10), READ(10) of block 0
     * (fx-usbstick round 2: sd_read_block_zero), MODE SENSE, SYNCHRONIZE
     * CACHE. */
    assert(m.naks>USB_TIMEOUT_MS && m.commands==6 && device()->storage.online);
    static const uint8_t bind_ops[6]={0x12,0x00,0x25,0x28,0x1a,0x35};
    assert(m.op_count==6 && !memcmp(m.ops,bind_ops,6) && m.read_commands==1 && m.last_rw_lba==0 && m.last_rw_count==1);
    assert(!m.resets && !m.clear_in && !m.clear_out && !m.writes);
    cleanup();
    setup(path,false);use_uhci();m.inquiry_delay=USB_BIND_BULK_MS+500;m.late_ack=true;attach();
    assert(m.late_acks==1 && m.commands==6 && !m.resets && device()->storage.online);cleanup();
    /* A short standard INQUIRY is accepted only with consistent residue.
     * 36/64 is the usual short USB packet; these are genuinely short CDB
     * responses to the existing 36-byte allocation. */
    for(unsigned bytes=5;bytes<=35;bytes+=30) {
        setup(path,false);use_uhci();m.inquiry_bytes=bytes;attach();
        assert(m.commands==6 && device()->storage.online && !m.resets);cleanup();
    }
    setup(path,false);use_uhci();m.inquiry_bytes=4;
    assert(usb_storage_attach(device())<0);
    assert(block()->quarantined && m.commands==1 && !m.writes);
    assert(strstr(records,"reason=short_inquiry") && strstr(records,"status=0 residue=32"));cleanup();
    setup(path,false);use_uhci();m.inquiry_delay=USB_BIND_BULK_MS+500;
    assert(usb_storage_attach(device())<0);
    struct usb_storage_trace *t=&device()->storage.trace;
    assert(t->tag==2 && !strcmp(t->stage,"data") && t->expected==36 && !t->actual);
    assert(t->result==-USB_ETIMEDOUT && t->packet.result==-USB_ETIMEDOUT && t->packet.actual==-1);
    assert(t->packet.valid && (t->packet.status&(1u<<23)) && (t->packet.status&(1u<<19)));
    assert(t->packet.endpoint==1 && t->packet.pid==USB_PID_IN && !t->packet.toggle);
    assert(t->packet.frames==USB_BIND_BULK_MS+2 && t->packet.elapsed_ms==USB_BIND_BULK_MS+2 && !t->packet.retired);
    char timing[96];snprintf(timing,sizeof(timing),"frames=%u elapsed_ms=%u retired=0",USB_BIND_BULK_MS+2,USB_BIND_BULK_MS+2);
    assert(strstr(records,"stage=data expected=36 actual=0 result=-110") && strstr(records,timing));
    assert(m.commands==2 && m.resets==2 && m.clear_in==2 && m.clear_out==2 && !m.writes && !m.reset_order);
    assert(!device()->storage.bulk_deadline && !device()->storage.in_toggle && !device()->storage.out_toggle);
    cleanup();
    setup(path,false);use_uhci();m.data_stall=true;
    attach();
    assert(device()->storage.online && m.commands==8 && m.clear_in==2 && m.clear_out==1 && m.resets==1 && !m.writes);
    assert(strstr(records,"stall addr=1 reason=data tag=1") && strstr(records,"stage=data expected=36 actual=0 result=-32"));
    assert(strstr(records,"csw_tag=1 status=1 residue=36"));cleanup();
    setup(path,false);use_uhci();m.data_babble=true;
    assert(usb_storage_attach(device())<0);
    assert(block()->quarantined && m.commands==1 && m.resets==1 && m.clear_in==1 && m.clear_out==1);
    assert(device()->storage.trace.packet.status&1u<<20);
    assert(device()->storage.trace.result==-USB_EIO && !strstr(records,"stall addr="));cleanup();
    setup(path,false);use_uhci();m.data_stall=true;m.clear_fail=true;
    assert(usb_storage_attach(device())<0);
    assert(block()->quarantined && m.commands==1 && m.resets==1);
    assert(strstr(records,"reason=data_clear_halt") && device()->storage.trace.packet.status&1u<<22);cleanup();
    setup(path,false);use_uhci();m.bad_tag=true;
    assert(usb_storage_attach(device())<0);
    assert(strstr(records,"stage=csw expected=13 actual=13") && strstr(records,"csw_tag=2 status=0 residue=0"));
    assert(device()->storage.trace.packet.toggle==1 && m.commands==1 && m.resets==1);cleanup();
    setup(path,false);use_uhci();attach();m.csw_stall=true;uint8_t readback[512];
    assert(!block()->read(block(),0,1,readback) && m.clear_in==1 && !m.resets);
    assert(strstr(records,"stall addr=1 reason=csw") && !block()->quarantined);cleanup();
    setup(path,false);use_uhci();attach();m.data_stall=true;uint8_t buffer[512]={0};
    /* fx-17: a WRITE ended by CHECK CONDITION with valid sense fails that
     * request only; the stick stays online and published. An issued write
     * is never resent: each failing request issues exactly one WRITE(10). */
    assert(block()->write(block(),1,1,buffer)<0 && m.writes==1 && !block()->quarantined && device()->storage.online);
    assert(strstr(records,"[usb-storage] command_error addr=1 cmd=2a lba=1 sectors=1") && strstr(records,"state=online"));
    assert(strstr(records,"sense=03/11/00"));
    assert(!block()->write(block(),1,1,buffer) && m.writes==2 && device()->storage.command_errors==1 && !block()->quarantined);cleanup();
    puts("PASS USB UHCI/BOT: 1 ms frames, 64-byte MPS, delayed/short INQUIRY, late ACK retirement, first data STALL, CSW stall/tag diagnostics, babble, preserved fault snapshots, wrapped frame count, reset ordering, no write resend");
}
static void complete_fault_record(void)
{
    const char *line=strstr(records,"[usb-storage] fault ");assert(line);
    const char *end=strchr(line,'\n');assert(end && end-line<=254);
    const char *fields[]={"stage=","tag=","expected=","actual=","td=","toggle=","csw=","status=","residue=","port="};
    for(unsigned i=0;i<ARRAY_SIZE(fields);i++) {const char *field=strstr(line,fields[i]);assert(field && field<end);}
    assert(!strstr(end,"[usb-storage] fault "));
}
static void attach_tolerance(const char *path)
{
    setup(path,false);use_uhci();m.inquiry_delay=USB_BIND_BULK_MS+500;m.inquiry_delays=1;attach();
    assert(m.inquiries==2 && m.resets==1 && m.clear_in==1 && m.clear_out==1 && !m.writes);
    assert(device()->storage.online && !block()->quarantined && !device()->storage.bulk_deadline);
    complete_fault_record();assert(strstr(records,"reason=data_transfer tag=1 cmd=12 stage=data expected=36 actual=0 result=-110"));
    assert(!strstr(records,"quarantine addr="));cleanup();
    /* A persistent slow first response has one retry, one first-fault
     * snapshot and terminal quarantine naming the failing stage. */
    setup(path,false);use_uhci();m.inquiry_delay=USB_BIND_BULK_MS+500;
    assert(usb_storage_attach(device())<0);
    assert(m.inquiries==2 && block()->quarantined && !m.writes);complete_fault_record();
    assert(strstr(records,"quarantine addr=1 reason=data_transfer stage=inquiry transfer=data"));cleanup();
    setup(path,false);use_uhci();m.inquiry_delay=USB_BIND_BULK_MS+500;m.reset_fail=true;
    assert(usb_storage_attach(device())<0);
    assert(m.inquiries==1 && m.resets==1 && !m.clear_in && !m.clear_out && block()->quarantined);
    complete_fault_record();assert(strstr(records,"quarantine addr=1 reason=reset_recovery stage=inquiry transfer=data"));cleanup();
    setup(path,false);use_uhci();m.data_crc=true;
    assert(usb_storage_attach(device())<0);
    assert(m.inquiries==1 && block()->quarantined && (device()->storage.trace.packet.status&(1u<<18)));
    complete_fault_record();assert(!strstr(records,"stall addr="));cleanup();
    for(unsigned mode=0;mode<3;mode++) {
        setup(path,false);use_uhci();m.mode_stall=true;
        if(mode==1)m.mode_csw_stalls=2;
        if(mode==2)m.no_flush=true;
        attach();assert(m.inquiries==1 && m.modes==1 && !block()->quarantined && !m.writes);
        assert(device()->storage.online && !device()->storage.write_protected);
        assert(blkdev_durable(block())); /* fx-17b: no SYNCHRONIZE CACHE = write-through */
        assert(mode!=2 || (device()->storage.write_through && block()->write_cache_state==BLKDEV_CACHE_DISABLED && !block()->flush));
        assert(strstr(records,"mode_sense addr=1 reason=stalled assume_writable=1"));
        assert(m.resets==(mode==1 ? 1u:0u));
        uint8_t b[512];assert(!block()->read(block(),0,1,b));
        assert(!block()->write(block(),1,1,b) && m.writes==1);
        cleanup();
    }
    for(unsigned bytes=0;bytes<8;bytes++) {
        setup(path,false);use_uhci();m.capacity_bytes=bytes;
        assert(usb_storage_attach(device())<0);
        assert(block()->quarantined && !device()->storage.online && !block()->capacity && !m.modes && !m.writes);
        complete_fault_record();cleanup();
    }
    /* fx-usbstick round 2 (I2): a reader without a medium binds empty, as
     * Linux sd keeps a zero-capacity disk; nothing after TEST UNIT READY. */
    setup(path,false);use_uhci();m.no_medium=true;m.mode_stall=true;
    assert(!usb_storage_attach(device()));
    assert(!block()->quarantined && device()->storage.online && !device()->storage.medium_present && !block()->capacity);
    assert(!m.modes && !m.writes && !m.rc10_commands && !m.read_commands && !m.flushes);cleanup();
    puts("PASS USB F1-53 attach: one reset-qualified INQUIRY retry, persistent timeout/reset failure/CRC quarantine, optional MODE SENSE STALL, DATA0 recovery, short capacity rejection and readiness/write/flush admission");
}
static void failed_mount(const char *path)
{
    for(unsigned mode=0;mode<4;mode++) {
        setup(path,true);use_uhci();
        if(mode==3) {m.inquiry_delay=USB_BIND_BULK_MS+500;m.inquiry_delays=1;}
        attach();
        m.read_commands=0; /* count the publication reads only (not the bind's block-zero read) */
        if(mode==0)m.nak_prepare=true;
        if(mode==1 || mode==3)m.nak_eighth=true;
        if(mode==2)memset(m.image,0,512); /* Recognized FAT partition, invalid BPB. */
        usb_storage_service(&m.h);
        struct storage *s=storage_get();struct usb_storage *u=&device()->storage;
        assert(strstr(records,"[usb-storage] volume drive=E part=1 "));
        assert(s->volumes[4].error && !s->volumes[4].fat.mounted);
        if(u->published)fprintf(stderr,"F1-60 failed mount: published=%u volume_error=%d VFS_E=%u\n",
            u->published,s->volumes[4].error,vfs_drive_present(&s->vfs,4));
        assert(!u->published && !u->online && !u->binding && device()->quarantined);
        if(mode!=2)assert(strstr(records,"quarantine addr=1 reason=data_transfer stage=mount transfer=data"));
        else assert(strstr(records,"quarantine addr=1 reason=mount_failed stage=mount"));
        if(mode==1 || mode==3) {
            struct usb_storage_trace *t=&u->trace;
            assert(t->expected==512 && t->actual==448 && t->packet_count==8 && t->packet_index==7);
            assert(t->packet_offset==448 && t->packet.result==-USB_ETIMEDOUT);
            unsigned initial=t->packets[0].toggle;
            for(unsigned i=0;i<8;i++) {
                const struct usb_packet_trace *p=&t->packets[i];
                assert(p->valid && p->toggle==(initial^(i&1)) && !p->retired);
                assert(p->actual==(i<7 ? 64:-1) && p->result==(i<7 ? 64:-USB_ETIMEDOUT));
                char needle[96];snprintf(needle,sizeof(needle),"[usb-storage] packet addr=1 tag=%u index=%u toggle=%u",t->tag,i,p->toggle);
                assert(strstr(records,needle));
            }
            assert(strstr(records,"packets=8 index=7 offset=448 stop=packet"));
            assert((t->packet.status&0x208807ff)==0x208807ff); /* SPD, Active, NAK */
            assert(strstr(records,"expected=64 actual=-1 result=-110 td="));
            /* Recovery control packets reuse DMA, but not the data-stage history. */
            assert(device()->packet_trace.pid!=USB_PID_IN || device()->packet_trace.expected!=64);
            if(mode==3)assert(strstr(records,"[usb-storage] terminal_fault addr=1 reason=data_transfer"));
        }
        for(unsigned d=4;d<26;d++)
            assert(!vfs_drive_present(&s->vfs,d) && !s->volumes[d].present && !s->vfs.drive_flags[d]);
        struct vfs_table table;assert(!vfs_table_init(&s->vfs,&table,2));
        assert(vfs_open(&table,"E:/SHORT.BIN",VFS_READ,VFS_DENY_NONE,0)<0);
        vfs_table_destroy(&table);
        unsigned commands=m.commands;size_t logged=records_at;
        for(unsigned i=0;i<3;i++)usb_storage_service(&m.h);
        assert(m.commands==commands && records_at==logged && !m.writes);
        cleanup();
    }
    puts("PASS F1-60 failed FAT preparation: volume error, mount quarantine, unpublished USB/VFS/drive flags, E: refused, no rebind, eighth-packet trace survives reset, invalid BPB");
}
static void readiness_bounds(const char *path)
{
    /* fx-usbstick: Linux v6.12 sd_spinup_disk inside the 20 s bind budget.
     * Each poll is one scsi_execute_cmd(TEST UNIT READY): four TURs (three
     * retries) unless the medium is absent; NOT READY sends one START STOP
     * UNIT and polls every second; UNIT ATTENTION 28h polls for 5 s;
     * 04/03 (manual intervention) stops at once. */
    const unsigned polls=USB_BIND_TIMEOUT_MS/1000u+1u;
    for(unsigned kind=0;kind<6;kind++) {
        setup(path,false);
        if(kind==0) {m.never_ready=true;m.not_ready_ascq=2;}            /* initialization required, never spins up */
        if(kind==1) m.initial_ua=3;                                      /* three UNIT ATTENTIONs, ready at the 4th TUR */
        if(kind==2) {m.never_ready=true;m.frozen_clock=true;}            /* becoming ready forever, frozen clock */
        if(kind==3) m.initial_ua=1000;                                   /* persistent UNIT ATTENTION 28h */
        if(kind==4) {m.never_ready=true;m.not_ready_ascq=2;m.spinup_ms=1500;} /* 02/04/02 -> START STOP UNIT -> ready */
        if(kind==5) {m.never_ready=true;m.not_ready_ascq=3;}            /* manual intervention required */
        uint64_t begin=m.now;
        int e=usb_storage_attach(device());
        if(kind==1 || kind==4) {
            assert(!e && device()->storage.online && !block()->quarantined);
            assert(kind==1 ? m.ready_commands==4 && !m.start_stops : m.start_stops==1 && m.ready_commands>4);
            if(kind==4) assert(m.now-begin>=1500 && strstr(records,"[usb-storage] spinup addr=1 sense=02/04/02 start_stop=1"));
            cleanup();continue;
        }
        assert(e<0 && block()->quarantined && device()->quarantined && !m.writes);
        assert(!device()->storage.bind_reserved && !m.h.busy);
        assert(strstr(records,"stage=ready addr=1 elapsed_ms="));
        if(kind==0) {
            assert(m.start_stops==1 && m.ready_commands>=4*(polls-2));
            assert(strstr(records,"reason=bind_deadline stage=ready") && m.now-begin<=USB_BIND_TIMEOUT_MS);
        }
        if(kind==2) assert(m.start_stops==1 && m.ready_commands==4*polls && strstr(records,"reason=not_ready stage=ready"));
        if(kind==3) assert(!m.start_stops && m.ready_commands==24 && m.now-begin>=5000 && strstr(records,"reason=not_ready stage=ready"));
        if(kind==5) assert(!m.start_stops && m.ready_commands==4 && strstr(records,"reason=not_ready stage=ready"));
        cleanup();
    }
    puts("PASS fx-usbstick readiness (sd_spinup_disk): 4-TUR polls, START STOP UNIT once on NOT READY, 02/04/02 spun up, UNIT ATTENTION window 5 s, 04/03 final, bind deadline and frozen clock bounded");
}
static void prepare_validation(const char *path)
{
    for(unsigned kind=0;kind<4;kind++) {
        setup(path,true);use_uhci();
        unsigned reserved=fs_rd16(m.image+14), sectors=fs_rd32(m.image+36);
        if(kind==0) {
            fs_wr32(m.image+(reserved+sectors)*512+127*4,0x0fffffff);
        } else if(kind==1) {
            for(unsigned copy=0;copy<2;copy++)fs_wr32(m.image+(reserved+copy*sectors)*512+127*4,0x0fffffff);
        } else if(kind==2)fs_host_contig_fail=1;
        else {
            unsigned total=fs_rd32(m.image+32), clusters=(total-reserved-2*sectors)/m.image[13];
            m.image[(reserved+sectors)*512+(clusters+2)*4]^=0xa5;
        }
        /* Agreeing clean copies take the F1-70 fast path. These repair
         * fixtures model interrupted allocation, with the dirty flag set. */
        if(kind<2) for(unsigned copy=0;copy<2;copy++)
            fs_wr32(m.image+(reserved+copy*sectors)*512+4,0x07ffffff);
        attach();usb_storage_service(&m.h);
        /* fx-17 supersedes F1-74's read-only publication for removable
         * media: a writable stick is read-write once published, without the
         * ownership scan (Windows 98 VFAT / Linux vfat). A dirty medium is
         * not written at insertion and keeps its dirty indication; an
         * explicit check (storage_enable_write on a read-only volume, the
         * f0-25 workflow) still owns repair. */
        struct storage_volume *v=&storage_get()->volumes[4];
        assert(device()->storage.published && !block()->quarantined && v->fat.scan_deferred && !v->fat.scan_passes);
        assert(!v->fat.readonly && v->fat.writable_session && v->fat.removable_trusted && !v->fat.ro_reasons);
        assert(strstr(records,"[storage] removable drive=E mode=rw"));
        assert(strstr(records,"[usb-storage] volume drive=E part=1 fat=32 mode=rw"));
        if(kind<2) {
            assert(!m.writes && v->fat.dirty_preserved && !v->fat.repaired_lost && strstr(records,"mode=rw dirty=1"));
            assert(!storage_enable_write(storage_get(),4) && !v->fat.readonly);
        } else {
            assert(m.writes && !v->fat.dirty_preserved && strstr(records,"mode=rw dirty=0"));
            if(kind==2) fs_host_contig_fail=0;
        }
        assert(!v->fat.prepare_cache);
        cleanup();
    }
    puts("PASS fx-17 removable activation: dirty media writable with the indication kept and no insertion write, clean media marked in use, no ownership scan or window allocation");
}
static bool budget_log_delay;
static void delay_after_publication(const char *line,size_t n)
{
    (void)n;
    if(budget_log_delay && strstr(line,"[usb-storage] volume drive=E")) {
        assert(device()->storage.published && !device()->storage.binding);
        budget_log_delay=false;m.now+=USB_BIND_TIMEOUT_MS;
    }
}
static void fat32_budget(const char *path)
{
    for(unsigned gib=4;gib<=32;gib*=8) {
    setup(path,true);use_uhci();
    size_t mapped=m.bytes;
    unsigned total=gib*2097152u,fat_sectors=gib*256u,data_start=32+2*fat_sectors;
    memset(m.image,0,(data_start+128)*512);
    uint8_t *b=m.image;
    b[0]=0xeb;b[1]=0x58;b[2]=0x90;fs_wr16(b+11,512);b[13]=64;
    fs_wr16(b+14,32);b[16]=2;b[21]=0xf8;
    fs_wr32(b+32,total);fs_wr32(b+36,fat_sectors);fs_wr32(b+44,2);
    fs_wr16(b+48,1);fs_wr16(b+50,6);fs_wr16(b+510,0xaa55);
    memcpy(b+6*512,b,512);
    fs_wr32(b+512,0x41615252);fs_wr32(b+512+484,0x61417272);fs_wr32(b+512+508,0xaa550000);
    fs_wr32(b+512+488,UINT32_MAX);fs_wr32(b+512+492,UINT32_MAX);
    for(unsigned copy=0;copy<2;copy++) {
        uint8_t *fat=b+(32+copy*fat_sectors)*512;
        fs_wr32(fat,0x0ffffff8);fs_wr32(fat+4,0x0fffffff);
        fs_wr32(fat+8,0x0fffffff);fs_wr32(fat+12,0x0fffffff);
    }
    uint8_t *root=b+data_start*512;memcpy(root,"SHORT   BIN",11);root[11]=FAT_ATTR_ARCHIVE;
    fs_wr16(root+26,3);fs_wr32(root+28,512);memset(root+64*512,0x5a,512);
    m.bytes=(uint64_t)gib*1024*1024*1024;
    m.mbr[450]=0x0c;fs_wr32(m.mbr+458,total);
    uint64_t begin=m.now;
    mount_device();
    uint64_t bind_ms=m.now-begin;
    struct usb_storage *s=&device()->storage;
    /* fx-17/fx-17b: FSInfo says the free count is unknown. A 4 GiB FAT (512
     * KiB per copy) is counted at activation. The 32 GiB FAT (4 MiB) is
     * writable at once and counted in the background by the storage writer;
     * meanwhile FSInfo keeps 0xFFFFFFFF and allocation scans from the hint.
     * Publication itself still reads single sectors: nine, and since
     * fx-usbstick round 3 one more for the medium's identity, the root
     * directory's first sector with its label (as FastFAT FatMountVolume's
     * FatLocateVolumeLabel; the boot sector is the mount's own read), which
     * a UNIT ATTENTION's verify compares. */
    struct storage_volume *sv=&storage_get()->volumes[4];
    assert(bind_ms<1000 && s->published && !block()->quarantined && sv->fat.scan_deferred && !sv->fat.scan_complete);
    assert(s->bind_read_max==1 && s->bind_read_requests<=10 && s->bind_read_sectors<=10);
    assert(sv->identity.kind==STORAGE_IDENTITY_FAT && sv->identity.label_state==STORAGE_LABEL_ABSENT);
    assert(!sv->fat.readonly && m.writes && strstr(records,"[storage] removable drive=E mode=rw"));
    if(gib==4) assert(!sv->fat.free_unknown && sv->fat.free_clusters==sv->fat.clusters-2);
    else assert(sv->fat.free_unknown && sv->fat.census && strstr(records,"mode=rw dirty=0 reason=writable free=counting"));
    struct vfs_table table;assert(!vfs_table_init(&storage_get()->vfs,&table,4));
    int fd=vfs_open(&table,"E:/SHORT.BIN",VFS_READ,VFS_DENY_NONE,0);assert(fd>=0);
    uint8_t data[512];size_t got;assert(!vfs_read(&table,fd,data,sizeof(data),&got) && got==512);
    for(unsigned i=0;i<512;i++)assert(data[i]==0x5a);
    assert(!vfs_close(&table,fd));
    if(gib==32) {
        /* A write during the count lands in free clusters found from the
         * next-free hint; the provisional bound never reaches FSInfo. */
        bool known;uint32_t bound=fat_free_estimate(&sv->fat,&known);assert(!known && bound<=sv->fat.clusters);
        uint8_t *payload=malloc(65536);assert(payload);memset(payload,0x77,65536);size_t done;
        fd=vfs_open(&table,"E:/DURING.BIN",VFS_READ|VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_NONE,0);assert(fd>=0);
        assert(!vfs_write(&table,fd,payload,65536,&done) && done==65536 && !vfs_commit(&table,fd) && !vfs_close(&table,fd));
        assert(fs_rd32(m.image+512+488)==0xffffffffu);
        unsigned steps=0;uint64_t census_begin=m.now;
        while(sv->fat.census) {
            sv->census_next_ms=0;(void)storage_census_service(storage_get(),fs_now_ms());
            if(steps==2) {
                /* fx-23: a foreground caller waits for E: (Files listing):
                 * the background step yields this turn, takes no
                 * reservation, and resumes once the drive is free. */
                unsigned yields=sv->census_yields;
                storage_get()->vfs.diagnostic_waiters[4]=1; sv->census_next_ms=0;
                assert(storage_census_service(storage_get(),fs_now_ms())==1 && sv->fat.census);
                assert(sv->census_yields==yields+1 && sv->census_next_ms!=0);
                storage_get()->vfs.diagnostic_waiters[4]=0;
                printf("fx-23 census step deferred for a waiting foreground caller (yields=%u)\n",sv->census_yields);
            }
            if(steps==3) { /* a write between steps dirties counted sectors */
                fd=vfs_open(&table,"E:/BETWEEN.BIN",VFS_READ|VFS_WRITE|VFS_CREATE|VFS_EXCLUSIVE,VFS_DENY_NONE,0);assert(fd>=0);
                assert(!vfs_write(&table,fd,payload,65536,&done) && !vfs_commit(&table,fd) && !vfs_close(&table,fd));
            }
            assert(++steps<200);
        }
        /* root (2), SHORT.BIN (3), two 64 KiB files of 32 KiB clusters. */
        assert(!sv->fat.free_unknown && sv->fat.free_clusters==sv->fat.clusters-2-4);
        assert(fat_free_estimate(&sv->fat,&known)==sv->fat.free_clusters && known);
        assert(strstr(records,"[storage] free_count clusters=") && strstr(records,"source=background"));
        printf("fx-17b 32 GiB FAT32 unknown FSInfo: writable at once, background count steps=%u model_ms=%llu free=%u\n",
               steps,(unsigned long long)(m.now-census_begin),sv->fat.free_clusters);
        free(payload);
    }
    vfs_table_destroy(&table);
    assert(s->max_sectors==USB_STORAGE_MAX_SECTORS && strstr(records," read_max=1 max_sectors=128\n"));
    printf("PASS F1-74 %u GiB FAT32, 32 KiB clusters: bind_ms=%llu requests=%u sectors=%u read_max=%u max_sectors=%u poll_frames=%u retire_frames=%u, E: %s with scan deferred\n",
           gib,(unsigned long long)bind_ms,s->bind_read_requests,s->bind_read_sectors,s->bind_read_max,s->max_sectors,s->bind_poll_frames,s->bind_retire_frames,gib==4 ? "writable after a 512 KiB census" : "writable at once, free count in the background");
    m.bytes=mapped;cleanup();
    }
    {
        /* fx-17b: pulling the stick cancels its background count. */
        setup(path,true);use_uhci();size_t mapped=m.bytes;
        unsigned total=32u*2097152u,fat_sectors=32u*256u;
        memset(m.image,0,(32+2*fat_sectors+128)*512);
        uint8_t *b=m.image;
        b[0]=0xeb;b[1]=0x58;b[2]=0x90;fs_wr16(b+11,512);b[13]=64;fs_wr16(b+14,32);b[16]=2;b[21]=0xf8;
        fs_wr32(b+32,total);fs_wr32(b+36,fat_sectors);fs_wr32(b+44,2);fs_wr16(b+48,1);fs_wr16(b+50,6);fs_wr16(b+510,0xaa55);
        memcpy(b+6*512,b,512);
        fs_wr32(b+512,0x41615252);fs_wr32(b+512+484,0x61417272);fs_wr32(b+512+508,0xaa550000);
        fs_wr32(b+512+488,UINT32_MAX);fs_wr32(b+512+492,UINT32_MAX);
        for(unsigned copy=0;copy<2;copy++) {uint8_t *fat=b+(32+copy*fat_sectors)*512;fs_wr32(fat,0x0ffffff8);fs_wr32(fat+4,0x0fffffff);fs_wr32(fat+8,0x0fffffff);}
        m.bytes=32ull*1024*1024*1024;m.mbr[450]=0x0c;fs_wr32(m.mbr+458,total);
        mount_device();struct storage_volume *sv=&storage_get()->volumes[4];
        assert(sv->fat.census);sv->census_next_ms=0;(void)storage_census_service(storage_get(),fs_now_ms());
        assert(sv->fat.census && sv->fat.free_unknown);
        m.connected=false;device()->present=false;usb_storage_detach(device());usb_storage_service(&m.h);
        assert(!storage_get()->vfs.volumes[4] && !sv->fat.census && !storage_census_service(storage_get(),fs_now_ms()));
        m.bytes=mapped;cleanup(); /* cleanup asserts no contiguous allocation is left */
        puts("PASS fx-17b removal mid-count: the background free count is cancelled and its memory released");
    }
    setup(path,true);use_uhci();budget_log_delay=true;log_hook=delay_after_publication;
    mount_device();log_hook=NULL;
    assert(!budget_log_delay && device()->storage.published && !device()->storage.binding && !block()->quarantined);
    assert(strstr(records,"published=1 overrun=1") && !strstr(records,"quarantine"));
    uint8_t data[512];
    assert(!block()->read(block(),m.offset,1,data));cleanup();
    puts("PASS F1-66 post-publication log delay exceeds 20 s: overrun recorded, volume retained and readable, no deadline quarantine");
}
/* img18: the caller can stop waiting between an ACKed CBW and its CSW.
 * Exercise both the packet facade and the real UHCI ring with the same
 * queue/BOT/medium. A following read proves framing/toggles were retained. */
static struct vfs_request stop_request;
static bool stop_cancelled, stop_expire, stop_fired;
static unsigned stop_command, stop_stage, stop_offset;
static uint64_t request_now(void *arg) { (void)arg; return m.now*1000u; }
static bool request_cancelled(void *arg) { (void)arg; return stop_cancelled; }
static void request_pause(void *arg) { (void)arg; sleep_ms(NULL,1); }
static void stop_caller(void)
{
    if(stop_fired || m.cbw[15]!=stop_command || m.stage!=stop_stage ||
       (stop_stage==1 && m.at<stop_offset)) return;
    stop_fired=true;
    if(stop_expire) stop_request.deadline=request_now(NULL);
    else stop_cancelled=true;
}
static void caller_isolation(const char *path)
{
    const char *only=getenv("USB_TEST_CALLER_MODE");
    for(unsigned uhci=0;uhci<2;uhci++) for(unsigned expire=0;expire<2;expire++)
    for(unsigned mode=0;mode<13;mode++) {
        if(only && mode!=strtoul(only,NULL,10))continue;
        if(getenv("USB_TEST_CALLER_UHCI_ONLY") && !uhci)continue;
        setup(path,false);if(uhci)use_uhci();mount_device();
        unsigned commands=m.commands, reads=m.read_commands, writes=m.writes, flushes=m.flushes;
        uint32_t generation=block()->media_generation, limit=device()->storage.max_sectors;
        size_t record_at=records_at;
        uint8_t buf[1024];memset(buf,0xa7,sizeof(buf));
        stop_cancelled=stop_fired=false;stop_expire=expire;
        stop_request=(struct vfs_request){.deadline=request_now(NULL)+1000000,
            .now=request_now,.cancelled=request_cancelled,.pause=request_pause};
        stop_command=mode<2 || mode==6 || mode==7 || mode==8 || mode==10 ? 0 :
            mode==4 || mode==12 ? 0x2a : mode==5 || mode==11 ? 0x35 : 0x28;
        stop_stage=mode==2 || mode==9 ? 1 : 2;
        stop_offset=mode==9 ? 0 : 64;
        if(mode==0 || mode>=11) { /* refuse READ/FLUSH/WRITE before any CBW */
            stop_fired=true;
            if(expire)stop_request.deadline=request_now(NULL);else stop_cancelled=true;
        } else if(mode==1 || mode>=6) command_hook=stop_caller;
        else bulk_packet_hook=stop_caller;
        if(mode==6) m.csw_stall=true; /* TUR's stalled CSW must still recover */
        if(mode==7) m.bad_signature=true;
        if(mode==8) m.ua=true; /* cancelled TUR still observes unit attention */
        if(mode==9) m.remove_data=true;
        struct fs_request_scope scope;fs_request_enter(&scope,&stop_request);
        int e=mode==0 ? block()->request_read(block(),0,1,buf) :
            mode==10 ? block()->media_check(block()) :
            mode==11 ? block()->request_flush(block()) :
            mode==12 ? block()->request_write(block(),0,2,buf) : mode==4 ?
            block()->write(block(),0,2,buf) : mode==5 ? block()->flush(block()) :
            block()->read(block(),0,2,buf);
        fs_request_leave(&scope);command_hook=NULL;bulk_packet_hook=NULL;
        bool faulted=mode==7 || mode==8 || mode==9;
        int expected=faulted ? -FS_EIO : mode==4 || mode==5 ? 0 :
            expire ? -VFS_ETIMEOUT : -VFS_ECANCELLED;
        if(e!=expected || !stop_fired) fprintf(stderr,"caller isolation uhci=%u expire=%u mode=%u result=%d expected=%d fired=%u\n",
            uhci,expire,mode,e,expected,stop_fired);
        assert(e==expected && stop_fired);
        if(mode==8) {
            /* fx-usbstick round 2: the cancelled TUR still observes the
             * UNIT ATTENTION: a medium change of a removable medium, no
             * quarantine; the worker revalidates and remounts it. */
            assert(!block()->quarantined && device()->storage.online && device()->storage.media_changed);
            usb_storage_service(&m.h);
            assert(!device()->storage.media_changed && block()->media_generation!=generation && usb_letter()>=4);
            assert(!block()->read(block(),0,2,buf) && !memcmp(buf,m.image,sizeof(buf)));
        } else if(faulted) {
            assert(block()->quarantined && !device()->storage.online);
            usb_storage_service(&m.h);assert(!storage_get()->vfs.volumes[4]);
        } else {
            assert(device()->storage.online && device()->storage.published && !block()->quarantined);
            assert(block()->media_generation==generation && device()->storage.max_sectors==limit);
            assert(m.stage==0 && !device()->storage.bulk_deadline && !m.resets);
            assert(!strstr(records+record_at,"quarantine"));
            if(mode==0 || mode>=11)assert(m.commands==commands);
            if(mode==1)assert(m.commands==commands+1 && m.read_commands==reads && m.writes==writes);
            if(mode==4)assert(m.writes==writes+1 && !memcmp(m.image,buf,sizeof(buf)));
            if(mode==5)assert(m.flushes==flushes+1);
            if(mode==6)assert(m.clear_in==1);
            if(mode!=4 && mode!=5)assert(strstr(records+record_at,"request_stop") &&
                strstr(records+record_at,expire ? "result=-205" : "result=-206"));
            assert(!block()->read(block(),0,2,buf) && !memcmp(buf,m.image,sizeof(buf)));
            usb_storage_service(&m.h);assert(storage_get()->vfs.volumes[4]);
        }
        cleanup();
    }
    /* Expiry while waiting for a busy host is a caller timeout, too. */
    setup(path,false);use_uhci();mount_device();unsigned commands=m.commands;
    stop_cancelled=false;
    stop_request=(struct vfs_request){.deadline=request_now(NULL)+2000,
        .now=request_now,.cancelled=request_cancelled,.pause=request_pause};
    m.h.busy=true;uint8_t buf[512];
    struct fs_request_scope scope;fs_request_enter(&scope,&stop_request);
    assert(block()->read(block(),0,1,buf)==-VFS_ETIMEOUT);
    fs_request_leave(&scope);m.h.busy=false;
    assert(m.commands==commands && !block()->quarantined && device()->storage.online);
    assert(strstr(records,"boundary=host_wait result=-205"));
    assert(!block()->read(block(),0,1,buf));cleanup();
    puts("PASS img18 USB caller isolation: cancel/expiry before CBW, TUR CSW, READ data/CSW, WRITE/FLUSH, CSW stall, media check, busy host; faults still detach, a medium change revalidates");
}
int main(int argc,char **argv)
{
    assert(argc==4);
    if(getenv("USB_TEST_CALLER_ONLY")) {caller_isolation(argv[2]);return 0;}
    if(getenv("USB_TEST_F1_60_MOUNT_ONLY")) {failed_mount(argv[2]);return 0;}
    prepare_validation(argv[3]);fat32_budget(argv[3]);failed_mount(argv[2]);
    if(getenv("USB_TEST_F1_47_ONLY")) {uhci_transport(argv[2]);return 0;}
    uhci_transport(argv[2]);attach_tolerance(argv[2]);readiness_bounds(argv[2]);
    io_mount(argv[1],false,12);io_mount(argv[2],true,16);io_mount(argv[3],true,32);
    errors(argv[2]);readonly(argv[2]);partitions(argv[2]);caller_isolation(argv[2]);
    puts("PASS USB storage production suite (ASan/UBSan)");return 0;
}
