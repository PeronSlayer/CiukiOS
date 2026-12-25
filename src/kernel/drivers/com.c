#include <ciuki/system_settings.h>
/* UART service and aggregate ISA owner. Register facts: TI TL16C550D/750,
 * Exar ST16C650A; docs/design/peripheral-driver-coverage.md, COM v1.
 * Detection algorithm informed by Linux v6.12 8250_port.c (GPL-2.0+),
 * based on serial.c by Linus Torvalds/Theodore Ts'o, split by Russell King
 * (C) 2001. Ciuki adaptation: restored probes, measured depth, fixed budget,
 * registry leases, no Linux TTY framework or copied upstream code.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/com.h>
#include <ciuki/desktop.h>
#include <ciuki/task.h>
#include <ciuki/work.h>
#include <ciuki/input.h>
#include <ciuki/serial_protocol.h>

struct com_port {
    struct com_resource resource;
    struct com_io io;
    struct ciuki_com_status status;
    struct ciuki_com_line line;
    struct kwait wait;
    uint8_t *queues;
    unsigned rx_head, tx_head;
    uint8_t ier, lcr, mcr, fcr;
    int claim;
    gen_t claim_generation;
    int irq_claim;
    gen_t irq_generation;
    bool present, deferred, closing, has_efr, rts_cts;
    uint32_t deferred_generation;
    const char *reason;
    uint32_t owner, owner_id;
    struct serial_mouse_decoder mouse;
    /* fx-gap61 w32r2: serial.sys-style event history (IOCTL_SERIAL_SET_WAIT_MASK
     * clears it, events outside the mask are not recorded), purge abort
     * counters and the TransmitCommChar byte (0x100|byte while pending). */
    uint32_t event_mask, events, event_epoch, rx_abort, tx_abort;
    unsigned immediate;
    /* fx-gap61 w32r3: DCB EvtChar (EV_RXFLAG), XonChar, XoffChar (serial.sys SET_CHARS). */
    uint8_t event_char, xon_char, xoff_char;
    /* fx-gap61 w32r4: COM_CANCEL epoch; a change ends COM_TRANSFER and event waits once. */
    uint32_t cancel_epoch;
    /* fx-cardbus round 2: a PC Card UART: on the socket's PCI line (chain),
     * suspended with its card, removed while an owner held it open. */
    bool pccard_pci, suspended, removed;
};
static struct com_port ports[CIUKI_COM_MAX];
static const char *const names[CIUKI_COM_MAX] = {
    "com1", "com2", "com3", "com4", "com5", "com6", "com7", "com8"
};
static irq_handler_t log_handler[2];
static bool legacy_attached[2], initialized;
static bool irq_owned[16];
static uint32_t open_generation;
static uint8_t real_read(void *c, uint16_t p) { (void)c; return inb(p); }
static void real_write(void *c, uint16_t p, uint8_t v) { (void)c; outb(p,v); }
static void real_pause(void *c) { (void)c; task_sleep_ms(1); }
static const struct com_io real_io = { real_read, real_write, real_pause, 0 };
static uint8_t rd(struct com_port *p, unsigned r)
{ return p->io.read(p->io.context,(uint16_t)(p->resource.base+r*p->resource.stride)); }
static void wr(struct com_port *p, unsigned r, uint8_t v)
{ p->io.write(p->io.context,(uint16_t)(p->resource.base+r*p->resource.stride),v); }
static bool leases_valid(struct com_port *p)
{
    if (p->claim<0 || !registry_valid(p->claim,p->claim_generation)) return false;
    if (p->irq_claim>=0) return registry_valid(p->irq_claim,p->irq_generation);
    /* Borrowed aggregate/logger IRQ claim. The registry's fixed 64-slot
     * inventory bounds this read-only check; no independent physical claim. */
    for (unsigned i=0;i<registry_count();i++) {
        const struct resource *r=registry_get(i);
        if (r && r->type==RES_IRQ && r->start==p->resource.irq && r->end==r->start+1 &&
            (!strncmp(r->owner,"uart",5) || !strncmp(r->owner,"com-isa",8) || !strncmp(r->owner,"com-pcc",8)) &&
            registry_valid((int)i,r->generation)) return true;
    }
    return false;
}
static bool live(struct com_port *p, uint32_t generation)
{ return p->queues && generation && p->status.generation==generation && (p->status.flags&CIUKI_COM_READY) && leases_valid(p); }

static unsigned depth_probe(struct com_port *p, uint8_t fcr)
{
    /* Private loopback, no external bytes. Divisor 1, wait a character
     * between writes, including the last, then count the bounded RX FIFO.
     * All modified registers are restored by probe(), even on failure. */
    wr(p,3,0x80); wr(p,0,1); wr(p,1,0);
    if (rd(p,0)!=1 || rd(p,1)!=0) return 0;
    wr(p,3,3);
    wr(p,4,0x10);
    wr(p,3,0x80); wr(p,2,fcr|6); wr(p,3,3);
    for (unsigned i=0;i<65;i++) {
        if (!(rd(p,5)&0x20)) return 1;
        wr(p,0,(uint8_t)i); p->io.pause(p->io.context);
    }
    unsigned n=0;
    while (n<65 && (rd(p,5)&1)) { (void)rd(p,0); n++; }
    return n;
}
static int probe(struct com_port *p)
{
    uint8_t lcr=rd(p,3), mcr, ier, scr, dll, dlm, efr=0;
    if (lcr==0xff) return -ENODEV;
    wr(p,3,0); ier=rd(p,1); mcr=rd(p,4); scr=rd(p,7);
    /* FCR cannot be read. Refuse unknown inherited FIFO state. */
    if ((rd(p,2)&0xc0) || (ier&15)) { wr(p,3,lcr); return -EBUSY; }
    uint8_t idle=rd(p,5);
    if (idle==0xff || (idle&1) || !(idle&0x40)) { wr(p,3,lcr); return -EBUSY; }
    wr(p,1,0); wr(p,4,0x1a);
    bool exists=(rd(p,6)&0xf0)==0x90; /* LOOP maps RTS/OUT2 to CTS/DCD */
    wr(p,4,mcr);
    if (!exists) { wr(p,1,ier); wr(p,3,lcr); return -ENODEV; }
    wr(p,3,0x80); dll=rd(p,0); dlm=rd(p,1);
    wr(p,3,0); wr(p,7,0xa5); bool scratch=rd(p,7)==0xa5;
    wr(p,7,0x5a); scratch=scratch && rd(p,7)==0x5a; wr(p,7,scr);
    wr(p,2,1); uint8_t fifo=rd(p,2)&0xc0;
    unsigned chip=scratch ? CIUKI_COM_16450 : CIUKI_COM_8250, depth=1;
    bool enhanced=false, divisor_ok=true;
    if (fifo==0x80) chip=CIUKI_COM_16550;
    else if (fifo==0xc0) {
        chip=CIUKI_COM_16550A; depth=16;
        wr(p,3,0xbf); efr=rd(p,2);
        wr(p,2,0x10); enhanced=rd(p,2)==0x10;
        wr(p,2,0); enhanced=enhanced && rd(p,2)==0;
        wr(p,3,0);
        wr(p,2,0x21); unsigned plain=rd(p,2)&0xe0;
        wr(p,2,1); wr(p,3,0x80); wr(p,2,0x21);
        unsigned banked=rd(p,2)&0xe0; wr(p,2,1); wr(p,3,0);
        uint8_t mode=1;
        if (!enhanced && plain==0xc0 && banked==0xe0) {
            chip=CIUKI_COM_16750; mode=0x21;
        }
        unsigned measured=depth_probe(p,mode);
        divisor_ok=measured!=0;
        if (chip==CIUKI_COM_16750 && measured==64) depth=64;
        else if (enhanced && measured==32) { chip=CIUKI_COM_16650; depth=32; }
        else { chip=CIUKI_COM_16550A; depth=measured>=16 ? 16 : 1; }
    }
    /* Restore every readable configuration and the known FIFO-off baseline. */
    if (enhanced) { wr(p,3,0xbf); wr(p,2,efr); }
    wr(p,3,0x80); wr(p,2,0); wr(p,0,dll); wr(p,1,dlm);
    wr(p,3,0); wr(p,2,0); wr(p,4,mcr); wr(p,7,scr); wr(p,1,ier); wr(p,3,lcr);
    p->status.chip=chip; p->status.fifo_depth=depth; p->has_efr=enhanced;
    return divisor_ok ? 0 : -EIO;
}

static void mouse_release(struct com_port *p);
static void quarantine(struct com_port *p, const char *reason)
{
    mouse_release(p);
    wr(p,1,0); p->status.flags&=~CIUKI_COM_READY;
    p->status.flags|=CIUKI_COM_QUARANTINED; p->reason=reason;
    /* a PC Card UART's port lease is the PC Card port's (borrowed) */
    if (p->claim>=0 && p->resource.origin!=CIUKI_COM_PCCARD) registry_quarantine(p->claim,p->claim_generation);
    kwait_wake_irq(&p->wait,false);
}
static void service_deferred(void *arg);
/* fx-w32wake round 3: the continuation of a serviced interrupt is a latch of
 * the device work queue (work.h kwork_latch_raise), one per port, not a ring
 * entry. service() masks the UART (IER=0) and leaves the drain and the
 * re-arm to the thread; kwork_queue refused that entry when its 64-slot ring
 * was full or the worker did not exist yet, and the only safe answer to a
 * UART that would stay masked was to quarantine the port: a serial mouse or
 * a modem was lost until the next boot for a full ring at one interrupt. A
 * raise cannot be refused, so that failure is gone. p->deferred stays the
 * driver's own state (set here, cleared when service_deferred starts): the
 * worker clears the raised bit before the callback, so service_deferred's
 * raise of its own latch for a longer drain is a new turn. Linux 8250
 * drains in the interrupt and defers the rest through the port's own work
 * item (drivers/tty/serial/8250/8250_port.c v6.12 serial8250_handle_irq ->
 * serial8250_rx_chars -> tty_flip_buffer_push -> queue_work, "%false if
 * @work was already on a queue"); Microsoft's serial driver queues the
 * device's own DPC objects from SerialISR (Windows-driver-samples serial/
 * serial isr.c, utils.c SerialInsertQueueDpc -> WdfDpcEnqueue, FALSE only
 * for an object already queued). Neither can run out of room for the
 * continuation. ports[] is static kernel storage, as a latch requires (no
 * cancel). */
#define PORT_LATCH(i) KWORK_LATCH(service_deferred, &ports[i])
static struct kwork_latch continuation[CIUKI_COM_MAX] = {
    PORT_LATCH(0), PORT_LATCH(1), PORT_LATCH(2), PORT_LATCH(3),
    PORT_LATCH(4), PORT_LATCH(5), PORT_LATCH(6), PORT_LATCH(7),
};
_Static_assert(CIUKI_COM_MAX == 8, "one continuation latch per COM port");
static void mouse_packet(struct com_port *p, const struct serial_mouse_packet *packet)
{
    if (packet->dx) input_serial_event(INPUT_REL,INPUT_X,packet->dx,p->status.generation,g_ticks);
    if (packet->dy) input_serial_event(INPUT_REL,INPUT_Y,packet->dy,p->status.generation,g_ticks);
    if (packet->wheel) input_serial_event(INPUT_REL,INPUT_WHEEL,packet->wheel,p->status.generation,g_ticks);
}
static void mouse_release(struct com_port *p)
{
    for (unsigned i=0;i<3;i++) if (p->mouse.buttons&(1u<<i))
        input_serial_event(INPUT_BTN,i,0,p->status.generation,g_ticks);
    memset(&p->mouse,0,sizeof(p->mouse));
}
static void com_event(struct com_port *p, uint32_t ev) { p->events|=ev&p->event_mask; }
/* LSR bits 1..3 (overrun, parity, framing) are EV_ERR, bit 4 is EV_BREAK. */
static void line_status(struct com_port *p, uint8_t lsr)
{
    p->status.errors|=lsr&0x1e;
    if (lsr&0x0e) com_event(p,CIUKI_COM_EV_ERR);
    if (lsr&0x10) com_event(p,CIUKI_COM_EV_BREAK);
}
static void receive_flow(struct com_port *p)
{
    if (!p->rts_cts) return;
    uint8_t old=p->mcr;
    if (p->status.rx_queued>CIUKI_COM_QUEUE*3/4) p->mcr&=~2u;
    else if (p->status.rx_queued<CIUKI_COM_QUEUE/2) p->mcr|=2;
    if (old!=p->mcr) wr(p,4,p->mcr);
}
static void output_flow(struct com_port *p)
{
    uint8_t msr=rd(p,6);
    p->status.modem=(p->status.modem&15)|msr;
    /* MSR deltas: DCTS, DDSR, TERI (ring ended), DDCD. */
    if (msr!=0xff) com_event(p,((msr&1) ? CIUKI_COM_EV_CTS : 0)|((msr&2) ? CIUKI_COM_EV_DSR : 0)|
                              ((msr&4) ? CIUKI_COM_EV_RING : 0)|((msr&8) ? CIUKI_COM_EV_RLSD : 0));
    if ((p->status.tx_queued || p->immediate) && (!p->rts_cts || (p->status.modem&0x10))) p->ier|=2;
    else p->ier&=~2u;
}
static void receive_byte(struct com_port *p, uint8_t c, uint8_t lsr)
{
    if (p->mouse.protocol) {
        unsigned before=p->mouse.buttons; struct serial_mouse_packet packet;
        if (serial_mouse_byte(&p->mouse,c,!!(lsr&0x1e),g_ticks,&packet)) {
            for (unsigned i=0;i<3;i++) if ((before^packet.buttons)&(1u<<i))
                input_serial_event(INPUT_BTN,i,!!(packet.buttons&(1u<<i)),p->status.generation,g_ticks);
            mouse_packet(p,&packet);
        }
    } else if (p->status.rx_queued==CIUKI_COM_QUEUE) {
        p->status.dropped++; com_event(p,CIUKI_COM_EV_ERR|(c==p->event_char ? CIUKI_COM_EV_RXFLAG : 0));
    } else {
        if (c==p->event_char) com_event(p,CIUKI_COM_EV_RXFLAG);
        p->queues[(p->rx_head+p->status.rx_queued)%CIUKI_COM_QUEUE]=c; p->status.rx_queued++;
        com_event(p,CIUKI_COM_EV_RXCHAR|(p->status.rx_queued>=CIUKI_COM_QUEUE*8/10 ? CIUKI_COM_EV_RX80FULL : 0));
    }
    receive_flow(p);
}
static void transmit(struct com_port *p)
{
    output_flow(p);
    if (!(p->ier&2)) return;
    unsigned room=p->status.fifo_depth, n=p->status.tx_queued;
    if (room>8) room=8;
    bool sent=false;
    if (p->immediate && room) { /* TransmitCommChar: ahead of the queue */
        wr(p,0,(uint8_t)p->immediate); p->immediate=0; p->status.transmitted++; room--; sent=true;
    }
    if (n>room) n=room;
    sent|=n!=0;
    while (n--) {
        wr(p,0,p->queues[CIUKI_COM_QUEUE+p->tx_head]);
        p->tx_head=(p->tx_head+1)%CIUKI_COM_QUEUE;
        p->status.tx_queued--; p->status.transmitted++;
    }
    if (!p->status.tx_queued && !p->immediate) { p->ier&=~2u; if (sent) com_event(p,CIUKI_COM_EV_TXEMPTY); }
}
static bool service(struct com_port *p)
{
    if (!live(p,p->status.generation) || p->deferred || p->suspended) return false;
    uint8_t iir=rd(p,2);
    if (iir==0xff) { quarantine(p,"UART stopped responding; resources retained."); return true; }
    if (iir&1) return false;
    unsigned cause=iir&14;
    /* One cause and <=8 bytes per port/pass (8 slots plus logger fit the
     * existing aggregate IRQ budget). A deferred continuation drains
     * asserted RX before rearming the edge; logger callback always runs. */
    if (cause==4 || cause==12 || cause==6) {
        unsigned n=0; uint8_t lsr=0;
        for (;n<8;n++) {
            lsr=rd(p,5); line_status(p,lsr);
            if (!(lsr&1)) break;
            uint8_t c=rd(p,0); p->status.received++;
            receive_byte(p,c,lsr);
        }
    } else if (cause==2) {
        transmit(p);
    } else if (cause==0) {
        output_flow(p);
    } else quarantine(p,"Unknown UART interrupt; resources retained.");
    /* ISA IRQ is edge-triggered: other causes may already hold the line
     * asserted. Mask this UART and finish in a bounded worker, then rearm. */
    if (p->status.flags&CIUKI_COM_READY) {
        wr(p,1,0); p->deferred=true; p->deferred_generation=p->status.generation;
        kwork_latch_raise(&continuation[p-ports]);   /* never refused: the masked UART is always re-armed */
    }
    kwait_wake_irq(&p->wait,true);
    return true;
}
static void service_deferred(void *arg)
{
    struct com_port *p=arg;
    uint32_t f=irq_save(); p->deferred=false;
    if (live(p,p->deferred_generation)) {
        /* IIR suppresses causes with IER=0. Drain RX from LSR instead. */
        unsigned n=0;
        for (;n<16;n++) {
            uint8_t lsr=rd(p,5);
            if (lsr==0xff) { quarantine(p,"UART stopped responding; resources retained."); break; }
            line_status(p,lsr);
            if (!(lsr&1)) break;
            uint8_t c=rd(p,0); p->status.received++;
            receive_byte(p,c,lsr);
        }
        /* RX has higher IIR priority. Service TX too so continuous incoming
         * traffic cannot starve a full-duplex application's output. */
        if ((p->status.flags&CIUKI_COM_READY) && p->status.tx_queued && (rd(p,5)&0x20)) transmit(p);
        if (n==16) {
            p->deferred=true;
            kwork_latch_raise(&continuation[p-ports]);   /* a new turn: the bit was cleared before this callback */
        } else if (p->status.flags&CIUKI_COM_READY) {
            output_flow(p);
            wr(p,1,p->ier);
        }
        kwait_wake_irq(&p->wait,true);
    }
    irq_restore(f);
}
static void legacy_irq(struct trap_frame *tf)
{
    unsigned irq=tf->vector-0x20;
    if (irq!=3 && irq!=4) return;
    if (log_handler[irq-3]) log_handler[irq-3](tf);
    for (unsigned i=0;i<CIUKI_COM_MAX;i++)
        if (ports[i].present && ports[i].resource.origin!=CIUKI_COM_PCI &&
            ports[i].resource.origin!=CIUKI_COM_PCCARD && ports[i].resource.irq==irq)
            (void)service(&ports[i]);
}
bool com_legacy_attach(unsigned irq, irq_handler_t logger)
{
    if (irq!=3 && irq!=4) return false;
    if (logger) log_handler[irq-3]=logger;
    if (!legacy_attached[irq-3]) { irq_set_handler(irq,legacy_irq); legacy_attached[irq-3]=true; }
    return true;
}
static bool pci_irq(unsigned irq, const char *owner)
{
    bool handled=false;
    for (unsigned i=0;i<CIUKI_COM_MAX;i++)
        if (ports[i].present && (ports[i].resource.origin==CIUKI_COM_PCI || ports[i].pccard_pci) &&
            ports[i].resource.irq==irq && !strncmp(names[i],owner,5)) handled=service(&ports[i]) || handled;
    return handled;
}
static int reserve_route(struct com_port *p, unsigned index)
{
    unsigned irq=p->resource.irq;
    if (p->resource.origin!=CIUKI_COM_PCI) {
        if (!irq_owned[irq]) {
            bool logger=false;
            for (unsigned i=0;i<registry_count();i++) {
                const struct resource *r=registry_get(i);
                if (r && r->type==RES_IRQ && r->start==irq && r->end==irq+1 &&
                    r->state!=RS_RELEASED && r->state!=RS_QUARANTINED && !strncmp(r->owner,"uart",5)) logger=true;
            }
            if (!logger) {
                int h=registry_claim(RES_IRQ,irq,irq+1,"com-isa",false);
                if (h<0) return h;
                p->irq_claim=h; p->irq_generation=registry_get((unsigned)h)->generation;
            }
            irq_owned[irq]=true;
        }
        if (p->irq_claim<0 && !leases_valid(p)) return -EBUSY;
        return 0;
    }
    int h=registry_claim(RES_IRQ,irq,irq+1,names[index],true);
    if (h<0) return h;
    p->irq_claim=h; p->irq_generation=registry_get((unsigned)h)->generation;
    return 0;
}
static bool probe_restored(int handle, gen_t generation)
{
    (void)handle; (void)generation;
    /* probe() has returned and restored its register changes; no dispatcher,
     * queue, DMA or callback has been attached to this port. */
    return true;
}
static void release_route(struct com_port *p)
{
    if (p->irq_claim<0) return;
    if (registry_release(p->irq_claim,p->irq_generation)) {
        registry_quarantine(p->irq_claim,p->irq_generation); return;
    }
    p->irq_claim=-1;
    if (p->resource.origin!=CIUKI_COM_PCI) irq_owned[p->resource.irq]=false;
}
static int attach_route(struct com_port *p, unsigned index)
{
    unsigned irq=p->resource.irq;
    if (p->irq_claim>=0 && registry_activate(p->irq_claim,p->irq_generation)) return -EBUSY;
    if (p->resource.origin!=CIUKI_COM_PCI) { com_legacy_attach(irq,0); pic_unmask(irq); return 0; }
    return irq_chain_add(irq,pci_irq,names[index]);
}
int com_admit(const struct com_resource *r, const struct com_io *io)
{
    if (!r || !io || !io->read || !io->write || !io->pause || !r->base || r->base==0xffff ||
        r->base<0x100 || r->stride!=1 || r->base>0xfff8 || !r->clock ||
        r->origin<CIUKI_COM_BDA || r->origin>CIUKI_COM_PCI) return -EINVAL;
    unsigned index=r->number ? r->number-1 : CIUKI_COM_MAX;
    if (r->number>CIUKI_COM_MAX) return -EINVAL;
    for (unsigned i=0;i<CIUKI_COM_MAX;i++) {
        if (ports[i].present && r->base<ports[i].resource.base+8 && ports[i].resource.base<r->base+8) {
            if (r->base!=ports[i].resource.base) return -EBUSY;
            if (r->origin==CIUKI_COM_PNP && r->irq!=ports[i].resource.irq &&
                (ports[i].status.flags&CIUKI_COM_READY)) {
                struct com_port *p=&ports[i];
                if (p->queues || p->closing || p->deferred) return -EBUSY;
                /* Assigned routing takes precedence over the BDA convention.
                 * This acquired UART is inactive; preserve its registers and
                 * logical number. The old aggregate IRQ owner stays pinned. */
                p->resource.irq=p->status.irq=r->irq;
                p->resource.origin=p->status.origin=CIUKI_COM_PNP;
                p->irq_claim=-1; p->irq_generation=0;
                if (!r->routed || (r->irq!=3 && r->irq!=4) || reserve_route(p,i) || attach_route(p,i))
                    quarantine(p,"Assigned PnP IRQ unavailable; resources retained.");
                return (int)i;
            }
            /* Assigned PnP may supply routing missing from a nonstandard
             * BDA base. Preserve the logical number, never reprobe a live,
             * reserved or quarantined port. */
            if (r->origin==CIUKI_COM_PNP && r->routed && !ports[i].status.flags && ports[i].claim<0) {
                struct com_resource assigned=*r; assigned.number=i+1;
                ports[i].present=false; return com_admit(&assigned,io);
            }
            if (r->origin==CIUKI_COM_PNP && r->routed && (ports[i].status.flags&CIUKI_COM_READY) &&
                !ports[i].queues && !ports[i].closing && !ports[i].deferred) {
                ports[i].resource.origin=ports[i].status.origin=CIUKI_COM_PNP;
            }
            return (int)i;
        }
        if (!r->number && !ports[i].present && index==CIUKI_COM_MAX) index=i;
    }
    if (index==CIUKI_COM_MAX || ports[index].present) return -ENOSPC;
    struct com_port *p=&ports[index]; p->present=true; p->resource=*r; p->io=*io; p->claim=p->irq_claim=-1;
    p->status=(struct ciuki_com_status){.version=1,.size=sizeof(p->status),.number=index+1,
        .base=r->base,.irq=r->irq,.origin=r->origin,.rx_capacity=CIUKI_COM_QUEUE,.tx_capacity=CIUKI_COM_QUEUE};
    kwait_init(&p->wait);
    if (r->base==g_boot.uart_base && serial_present()) {
        p->status.flags=CIUKI_COM_LOGGER; p->status.fifo_depth=serial_fifo_size();
        p->reason="Reserved for kernel log; generation probing prohibited."; return (int)index;
    }
    p->reason="IRQ route unqualified; no UART probe performed.";
    if (!system_admit(0x70000u + index, "uart")) { p->reason = "Disabled by hardware profile; no UART probe."; return (int)index; }
    if (!r->routed || r->irq>=16 || (r->origin!=CIUKI_COM_PCI && r->irq!=3 && r->irq!=4)) return (int)index;
    int h=registry_claim(RES_PORT,r->base,r->base+8,names[index],false);
    if (h<0) { p->reason="Port claim conflict; no UART probe performed."; return (int)index; }
    p->claim=h; p->claim_generation=registry_get((unsigned)h)->generation;
    if (reserve_route(p,index)) {
        if (!registry_release(h,p->claim_generation)) p->claim=-1;
        else registry_quarantine(h,p->claim_generation);
        p->reason="IRQ claim conflict; no UART probe performed."; return (int)index;
    }
    /* Probing performs reversible register I/O: it owns an ACTIVE lease. */
    if (registry_activate(h,p->claim_generation)) {
        release_route(p);
        if (!registry_release(h,p->claim_generation)) p->claim=-1;
        else registry_quarantine(h,p->claim_generation);
        p->reason="Port activation failed; no UART probe performed.";
        return (int)index;
    }
    int e=probe(p);
    if (e) {
        if (e!=-ENODEV) {
            /* An inherited live source or an unproved restore is not idle.
             * Retain both exclusions; no dispatcher has been attached. */
            if (p->irq_claim>=0) registry_quarantine(p->irq_claim,p->irq_generation);
            registry_quarantine(h,p->claim_generation);
            p->status.flags=CIUKI_COM_QUARANTINED;
            p->reason="Inherited or unproved UART state; resources retained.";
            return (int)index;
        }
        release_route(p);
        int release=registry_quiesce(h,p->claim_generation,probe_restored);
        if (!release) release=registry_release(h,p->claim_generation);
        if (!release) p->claim=-1;
        else registry_quarantine(h,p->claim_generation);
        p->reason="UART register probe failed; registers restored.";
        return (int)index;
    }
    if (attach_route(p,index)) {
        if (p->irq_claim>=0) registry_quarantine(p->irq_claim,p->irq_generation);
        p->status.flags=CIUKI_COM_QUARANTINED;
        registry_quarantine(h,p->claim_generation);
        p->reason="IRQ dispatcher unavailable; resources retained."; return (int)index;
    }
    p->status.flags=CIUKI_COM_READY; p->reason="Qualified UART; exclusive native COM available.";
    return (int)index;
}
static bool program(struct com_port *p, bool reset_fifos);
/* ------------------------------------------- fx-cardbus round 2: PC Card */
/* A PC Card UART's ISA line: one exclusive claim ("com-pcc") and this
 * handler while any PC Card UART uses it (Linux 8250: the UARTs of a
 * multiport card share their line, UPF_SHARE_IRQ), unmasked with the first
 * user and masked with the last (request_irq/free_irq). */
static int pccard_line_claim[16];
static gen_t pccard_line_generation[16];
static unsigned pccard_line_users[16];
static void pccard_irq(struct trap_frame *tf)
{
    unsigned irq=tf->vector-0x20;
    for (unsigned i=0;i<CIUKI_COM_MAX;i++)
        if (ports[i].present && ports[i].resource.origin==CIUKI_COM_PCCARD && !ports[i].pccard_pci &&
            ports[i].resource.irq==irq) (void)service(&ports[i]);
}
static bool pccard_idle(int handle, gen_t generation) { (void)handle; (void)generation; return true; }
static int pccard_line_attach(unsigned irq)
{
    if (pccard_line_users[irq]) { pccard_line_users[irq]++; return 0; }
    if (irq_handler_present(irq)) return -EBUSY;
    int h=registry_claim(RES_IRQ,irq,irq+1,"com-pcc",false);
    if (h<0) return -EBUSY;
    gen_t g=registry_get((unsigned)h)->generation;
    if (registry_activate(h,g)) { (void)registry_release(h,g); return -EBUSY; }
    pccard_line_claim[irq]=h; pccard_line_generation[irq]=g; pccard_line_users[irq]=1;
    irq_set_handler(irq,pccard_irq);
    pic_unmask(irq);
    return 0;
}
static void pccard_line_detach(unsigned irq)
{
    if (!pccard_line_users[irq] || --pccard_line_users[irq]) return;
    uint32_t f=irq_save(); pic_mask(irq); irq_set_handler(irq,0); irq_restore(f);
    int h=pccard_line_claim[irq]; gen_t g=pccard_line_generation[irq];
    if (registry_quiesce(h,g,pccard_idle) || registry_release(h,g)) registry_quarantine(h,g);
}
int com_pccard_add(uint32_t base, unsigned irq, bool pci, uint32_t clock, int lease, gen_t lease_generation)
{
    if (!base || base<0x100 || base>0xfff8 || !clock || !irq || irq>=16 || irq==2) return -EINVAL;
    unsigned index=CIUKI_COM_MAX;
    for (unsigned i=0;i<CIUKI_COM_MAX;i++) {
        if (ports[i].present && base<ports[i].resource.base+8 && ports[i].resource.base<base+8) return -EBUSY;
        if (!ports[i].present && index==CIUKI_COM_MAX) index=i;
    }
    if (index==CIUKI_COM_MAX) return -ENOSPC;
    struct com_port *p=&ports[index];
    memset(p,0,sizeof(*p));
    p->present=true; p->io=real_io; p->irq_claim=-1; p->pccard_pci=pci;
    p->resource=(struct com_resource){index+1,base,irq,CIUKI_COM_PCCARD,clock,1,true};
    p->claim=lease; p->claim_generation=lease_generation;
    p->status=(struct ciuki_com_status){.version=1,.size=sizeof(p->status),.number=index+1,
        .base=base,.irq=irq,.origin=CIUKI_COM_PCCARD,.rx_capacity=CIUKI_COM_QUEUE,.tx_capacity=CIUKI_COM_QUEUE};
    kwait_init(&p->wait);
    if (!system_admit(0x70000u + index, "uart")) { p->claim=-1; p->reason="Disabled by hardware profile; no UART probe."; return (int)index; }
    if (lease<0 || !registry_valid(lease,lease_generation)) { p->claim=-1; p->reason="PC Card I/O window not held; no UART probe performed."; return (int)index; }
    int e=probe(p);
    if (e) {
        p->status.flags=e==-ENODEV ? 0 : CIUKI_COM_QUARANTINED;
        p->reason=e==-ENODEV ? "UART register probe failed; registers restored." : "Inherited or unproved UART state; resources retained.";
        return (int)index;
    }
    if (pci) {
        int h=registry_claim(RES_IRQ,irq,irq+1,names[index],true);
        if (h>=0) {
            p->irq_claim=h; p->irq_generation=registry_get((unsigned)h)->generation;
            if (registry_activate(h,p->irq_generation) || irq_chain_add(irq,pci_irq,names[index])) {
                if (registry_quiesce(h,p->irq_generation,pccard_idle) || registry_release(h,p->irq_generation))
                    registry_quarantine(h,p->irq_generation);
                p->irq_claim=-1; h=-1;
            }
        }
        if (h<0) { p->status.flags=CIUKI_COM_QUARANTINED; p->reason="IRQ dispatcher unavailable; resources retained."; return (int)index; }
    } else {
        if (pccard_line_attach(irq)) { p->status.flags=CIUKI_COM_QUARANTINED; p->reason="IRQ claim conflict; no UART service."; return (int)index; }
        p->irq_claim=pccard_line_claim[irq]; p->irq_generation=pccard_line_generation[irq];
    }
    p->status.flags=CIUKI_COM_READY; p->reason="PC Card UART; exclusive native COM available.";
    return (int)index;
}
void com_pccard_remove(unsigned i)
{
    if (i>=CIUKI_COM_MAX || !ports[i].present || ports[i].resource.origin!=CIUKI_COM_PCCARD) return;
    struct com_port *p=&ports[i];
    bool attached=(p->status.flags&CIUKI_COM_READY) || p->irq_claim>=0;
    uint32_t f=irq_save();
    mouse_release(p);
    p->status.flags&=~(CIUKI_COM_READY|CIUKI_COM_QUARANTINED);
    p->reason="The PC Card was removed.";
    p->claim=-1;                                  /* the PC Card port's lease, never this driver's */
    kwait_wake_irq(&p->wait,false);
    irq_restore(f);
    if (attached && p->irq_claim>=0) {
        if (p->pccard_pci) {
            int e=irq_chain_remove(p->resource.irq,pci_irq,names[i]);
            if (!e || e==-ENOENT) {
                if (registry_quiesce(p->irq_claim,p->irq_generation,pccard_idle) || registry_release(p->irq_claim,p->irq_generation))
                    registry_quarantine(p->irq_claim,p->irq_generation);
            } else registry_quarantine(p->irq_claim,p->irq_generation);
        } else pccard_line_detach(p->resource.irq);
        p->irq_claim=-1;
    }
    f=irq_save();
    if (p->queues || p->closing) p->removed=true;   /* com_close frees the slot */
    else memset(p,0,sizeof(*p));
    irq_restore(f);
}
void com_pccard_suspend(unsigned i)
{
    if (i>=CIUKI_COM_MAX || !ports[i].present || ports[i].resource.origin!=CIUKI_COM_PCCARD) return;
    uint32_t f=irq_save(); struct com_port *p=&ports[i];
    if (p->queues && (p->status.flags&CIUKI_COM_READY)) wr(p,1,0);
    p->suspended=true;
    irq_restore(f);
}
int com_pccard_resume(unsigned i)
{
    if (i>=CIUKI_COM_MAX || !ports[i].present || ports[i].resource.origin!=CIUKI_COM_PCCARD) return -ENODEV;
    uint32_t f=irq_save(); struct com_port *p=&ports[i];
    p->suspended=false;
    bool ok=true;
    /* the card lost power: an open port gets its line settings back */
    if (p->queues && (p->status.flags&CIUKI_COM_READY)) ok=program(p,true);
    if (ok && p->queues) p->status.modem=rd(p,6);
    kwait_wake_irq(&p->wait,true);
    irq_restore(f);
    return ok ? 0 : -EIO;
}
void com_bda_discover(const uint16_t bases[4])
{
    for (unsigned i=0;i<4;i++) {
        unsigned irq=bases[i]==0x3f8 || bases[i]==0x3e8 ? 4 : bases[i]==0x2f8 || bases[i]==0x2e8 ? 3 : 0;
        struct com_resource r={i+1,bases[i],irq,CIUKI_COM_BDA,1843200,1,irq!=0};
        (void)com_admit(&r,&real_io);
    }
}
int com_pnp_assigned(const char *id, uint32_t base, uint32_t length, unsigned irq)
{
    if (!id || (strncmp(id,"PNP0500",8) && strncmp(id,"PNP0501",8)) || length!=8) return -EINVAL;
    struct com_resource r={0,base,irq,CIUKI_COM_PNP,1843200,1,irq==3 || irq==4};
    return com_admit(&r,&real_io);
}
void com_pci_discover(const struct pci_func *f)
{
    /* Exact conventional layout from 8250_pci.c: Oxford OX16PCI954.
     * The SIIG subsystem has a different clock; reject it explicitly. */
    if (!f || f->class_code!=7) return;
    unsigned count=0;
    if (f->vendor==0x1415 && f->device==0x9501 && f->sub_vendor!=0x131f) count=4;
    if (f->vendor==0x1b36 && f->device>=2 && f->device<=4) count=1u<<(f->device-2);
    if (!count) return;
    uint32_t base=f->bar[0]&~3u;
    if (!(f->bar[0]&1) || !base || base>0x10000-count*8) return;
    for (unsigned i=0;i<count;i++) {
        struct com_resource r={0,base+i*8,f->irq_line,CIUKI_COM_PCI,1843200,1,
            !!(f->command&1) && pci_irq_routed(f)};
        (void)com_admit(&r,&real_io);
    }
}
void com_init(void)
{
    if (initialized) return;
    initialized=true;
    uint16_t bda[4]; memcpy(bda,P2V(0x400),sizeof(bda)); com_bda_discover(bda);
    if (serial_present() && g_boot.uart_base) {
        struct com_resource r={0,g_boot.uart_base,0,CIUKI_COM_BDA,1843200,1,false};
        r.irq=r.base==0x3f8 || r.base==0x3e8 ? 4 : 3;
        (void)com_admit(&r,&real_io);
        klog("[com] logger base=%04x irq=%u owner=uart native_open=reserved",r.base,r.irq);
    }
    for (unsigned i=0;i<pci_count();i++) com_pci_discover(pci_get(i));
    struct registry_stats stats; registry_snapshot(&stats);
    klog("[com] metadata_bytes=%u registry_live=%u registry_limit=64",(unsigned)sizeof(ports),stats.live);
}
bool com_snapshot(unsigned i, struct ciuki_com_status *out, const char **reason)
{
    if (i>=CIUKI_COM_MAX || !ports[i].present) return false;
    uint32_t f=irq_save(); *out=ports[i].status;
    const char *why=ports[i].reason;
    if ((out->flags&CIUKI_COM_READY) && !leases_valid(&ports[i])) {
        out->flags=(out->flags&~CIUKI_COM_READY)|CIUKI_COM_QUARANTINED;
        why="Resource lease invalidated; native COM unavailable.";
    }
    if (reason) *reason=why;
    irq_restore(f); return true;
}
static struct ciuki_com_line default_line(void)
{ return (struct ciuki_com_line){1,sizeof(struct ciuki_com_line),38400,8,1,CIUKI_COM_PARITY_NONE,0,0,0,0}; }
bool com_transmitter_idle(unsigned i, uint32_t g)
{
    if (i>=CIUKI_COM_MAX) return false;
    uint32_t f=irq_save(); struct com_port *p=&ports[i];
    bool idle=live(p,g) && !p->status.tx_queued && !p->immediate;
    if (idle) { uint8_t s=rd(p,5); idle=s!=0xff && (s&0x40); }
    irq_restore(f); return idle;
}
int com_vm_line_errors(unsigned i, uint32_t g)
{
    if (i>=CIUKI_COM_MAX) return -ENODEV;
    uint32_t f=irq_save(); struct com_port *p=&ports[i];
    int e=!live(p,g) ? -ENODEV : p->owner!=CIUKI_COM_OWNER_VM ? -EACCES : (int)p->status.errors;
    if (e>=0) p->status.errors=0;
    irq_restore(f); return e;
}
static bool program(struct com_port *p, bool reset_fifos)
{
    unsigned divisor=p->resource.clock/(16*p->line.baud);
    p->lcr=(uint8_t)((p->lcr&0x40) | (p->line.data_bits-5) | (p->line.stop_bits==2 ? 4 : 0));
    if (p->line.parity) p->lcr|=(uint8_t)(8 | ((p->line.parity-1)<<4));
    if (p->has_efr) { wr(p,3,0xbf); wr(p,2,0); }
    wr(p,3,p->lcr); wr(p,1,0); wr(p,3,p->lcr|0x80);
    wr(p,0,(uint8_t)divisor); wr(p,1,(uint8_t)(divisor>>8));
    bool ok=rd(p,0)==(divisor&255) && rd(p,1)==(divisor>>8);
    p->fcr=p->status.fifo_depth>1 ? (uint8_t)(1 | p->line.rx_trigger<<6) : 0;
    if (p->status.chip==CIUKI_COM_16750 && p->status.fifo_depth==64) p->fcr|=0x20;
    wr(p,2,p->fcr | (reset_fifos ? 6 : 0)); wr(p,3,p->lcr);
    if (reset_fifos && p->status.fifo_depth==1) {
        /* An 8250/16450 has no FIFO reset command. Discard stale input
         * before the new generation enables RX; never carry an old byte. */
        for (unsigned n=0;n<64 && (rd(p,5)&1);n++) (void)rd(p,0);
        if (rd(p,5)&1) ok=false;
    }
    wr(p,4,p->mcr); wr(p,1,p->ier);
    if (!ok) quarantine(p,"UART divisor readback failed; resources retained.");
    return ok;
}
int com_lease_open(unsigned i, unsigned owner, uint32_t id, uint32_t *generation, const char **reason)
{
    if (reason) *reason="COM port unavailable.";
    if (owner<CIUKI_COM_OWNER_NATIVE || owner>CIUKI_COM_OWNER_ENUMERATOR ||
        (owner==CIUKI_COM_OWNER_VM && !id)) return -EINVAL;
    if (i>=CIUKI_COM_MAX || !generation || !ports[i].present) return -ENODEV;
    struct com_port *p=&ports[i];
    if (p->status.flags&(CIUKI_COM_LOGGER|CIUKI_COM_OPEN)) {
        if (reason) *reason=p->status.flags&CIUKI_COM_LOGGER ? "Kernel logger owns this COM port." :
            p->owner==CIUKI_COM_OWNER_VM ? "A DOS VM owns this COM port." :
            p->owner==CIUKI_COM_OWNER_MOUSE ? "Serial mouse owns this COM port." :
            p->owner==CIUKI_COM_OWNER_ENUMERATOR ? "Serial PnP enumeration owns this COM port." :
            "A native application owns this COM port.";
        return -EBUSY;
    }
    if (!(p->status.flags&CIUKI_COM_READY) || !leases_valid(p)) return -ENODEV;
    uint8_t *queues=desktop_buffer_alloc(2*CIUKI_COM_QUEUE,MM_IO_REQUEST); if (!queues) return -ENOMEM;
    uint32_t f=irq_save();
    if (p->queues || p->deferred || p->closing || !(p->status.flags&CIUKI_COM_READY) || !leases_valid(p) || open_generation==UINT32_MAX) {
        irq_restore(f); desktop_buffer_free(queues,2*CIUKI_COM_QUEUE,MM_IO_REQUEST); return -EBUSY;
    }
    p->queues=queues; p->rx_head=p->tx_head=0; p->status.rx_queued=p->status.tx_queued=0;
    p->status.errors=p->status.received=p->status.transmitted=p->status.dropped=0;
    p->status.generation=++open_generation; p->status.flags|=CIUKI_COM_OPEN;
    p->owner=owner; p->owner_id=id;
    p->event_char=0; p->xon_char=0x11; p->xoff_char=0x13;
    p->immediate=0; p->event_mask=p->events=0; if (!++p->event_epoch) p->event_epoch=1;
    p->rts_cts=false; p->line=default_line(); p->lcr=0; p->ier=13; p->mcr=0x0b;
    if (!program(p,true)) {
        p->queues=0; p->status.generation=0; p->status.flags&=~CIUKI_COM_OPEN; p->owner=p->owner_id=0;
        irq_restore(f); desktop_buffer_free(queues,2*CIUKI_COM_QUEUE,MM_IO_REQUEST); return -EIO;
    }
    p->status.modem=rd(p,6); *generation=p->status.generation;
    if (reason) *reason="COM lease acquired.";
    irq_restore(f); return 0;
}
int com_open(unsigned i, uint32_t *generation)
{ return com_lease_open(i,CIUKI_COM_OWNER_NATIVE,0,generation,0); }
bool com_owner_snapshot(unsigned i, struct ciuki_com_owner *out)
{
    if (!out || i>=CIUKI_COM_MAX || !ports[i].present) return false;
    uint32_t f=irq_save(); struct com_port *p=&ports[i];
    *out=(struct ciuki_com_owner){1,sizeof(*out),p->status.flags&CIUKI_COM_LOGGER ?
        CIUKI_COM_OWNER_LOGGER : p->owner,p->owner_id,p->status.generation,0};
    irq_restore(f); return true;
}
void com_close(unsigned i, uint32_t generation)
{
    if (i>=CIUKI_COM_MAX) return;
    struct com_port *p=&ports[i]; uint32_t f=irq_save();
    if (!p->queues || p->status.generation!=generation) { irq_restore(f); return; }
    mouse_release(p);
    /* A removed PC Card's old ports may already decode another card. */
    if (!p->removed) { wr(p,1,0); wr(p,3,p->lcr&~0x40u); wr(p,4,0); }
    p->ier=0;
    uint8_t *queues=p->queues; p->queues=0; p->status.flags&=~CIUKI_COM_OPEN;
    p->closing=true;
    p->status.generation=0; p->status.rx_queued=p->status.tx_queued=0;
    /* FIFO reset discards holding bytes, not the shift register. Wait in
     * thread context for that last character, never with IRQs excluded. */
    bool idle=p->removed;
    uint8_t lsr=0;
    if (!p->removed) {
        wr(p,3,0x80); wr(p,2,p->fcr|6); wr(p,2,0); wr(p,3,p->lcr&~0x40u);
        lsr=rd(p,5); idle=lsr!=0xff && (lsr&0x40);
    }
    irq_restore(f);
    for (unsigned n=0;!idle && n<20 && (f&0x200);n++) {
        p->io.pause(p->io.context);
        uint32_t saved=irq_save();
        if (p->removed) idle=true;
        else { lsr=rd(p,5); idle=lsr!=0xff && (lsr&0x40); }
        irq_restore(saved);
    }
    f=irq_save();
    if (!idle) quarantine(p,"Close idle timeout; resources retained.");
    p->closing=false;
    p->owner=p->owner_id=0;
    /* fx-cardbus round 2: the PC Card left while this owner held the port */
    if (p->removed) memset(p,0,sizeof(*p));
    kwait_wake_irq(&p->wait,false); irq_restore(f); desktop_buffer_free(queues,2*CIUKI_COM_QUEUE,MM_IO_REQUEST);
}
int com_transfer(unsigned i, uint32_t g, void *data, unsigned bytes, bool write)
{
    if (i>=CIUKI_COM_MAX || (!data && bytes)) return -EINVAL;
    struct com_port *p=&ports[i]; uint8_t *b=data; uint32_t f=irq_save();
    if (!live(p,g)) { irq_restore(f); return -ENODEV; }
    if (p->mouse.protocol) { irq_restore(f); return -EBUSY; }
    unsigned n=write ? CIUKI_COM_QUEUE-p->status.tx_queued : p->status.rx_queued;
    if (n>bytes) n=bytes;
    for (unsigned k=0;k<n;k++) {
        if (write) { p->queues[CIUKI_COM_QUEUE+(p->tx_head+p->status.tx_queued)%CIUKI_COM_QUEUE]=b[k]; p->status.tx_queued++; }
        else { b[k]=p->queues[p->rx_head]; p->rx_head=(p->rx_head+1)%CIUKI_COM_QUEUE; p->status.rx_queued--; }
    }
    receive_flow(p);
    if (write && n) { output_flow(p); if (!p->deferred) wr(p,1,p->ier); }
    irq_restore(f); return n || !bytes ? (int)n : -EAGAIN;
}
struct com_waiter { struct com_port *port; uint32_t generation; bool write; bool (*cancelled)(void); uint32_t abort; };
static uint32_t abort_count(const struct com_port *p, bool write) { return write ? p->tx_abort : p->rx_abort; }
static bool wait_ready(void *arg)
{
    struct com_waiter *w=arg;
    return !live(w->port,w->generation) || (w->cancelled && w->cancelled()) || abort_count(w->port,w->write)!=w->abort ||
        (w->write ? w->port->status.tx_queued<CIUKI_COM_QUEUE : w->port->status.rx_queued!=0);
}
int com_wait(unsigned i, uint32_t g, bool write, unsigned timeout, bool (*cancelled)(void))
{
    if (i>=CIUKI_COM_MAX || timeout>60000) return -EINVAL;
    struct com_waiter w={&ports[i],g,write,cancelled,0};
    if (!timeout) return -EAGAIN;
    uint32_t f=irq_save(); w.abort=abort_count(w.port,write); irq_restore(f);
    bool ready=kwait_wait_until(&w.port->wait,wait_ready,&w,deadline_after_ms(timeout));
    if (!live(w.port,g)) return -ENODEV;
    if (cancelled && cancelled()) return -EINTR;
    /* PurgeComm PURGE_TXABORT/PURGE_RXABORT: ERROR_OPERATION_ABORTED. */
    if (abort_count(w.port,write)!=w.abort) return -EINTR;
    return ready ? 0 : -ETIMEDOUT;
}
/* WaitCommEvent (IOCTL_SERIAL_WAIT_ON_MASK): the recorded masked events, or
 * a wait until one occurs. A mask change (SetCommMask) during the wait ends
 * it with no events, as Microsoft documents for WaitCommEvent. */
struct com_event_waiter { struct com_port *port; uint32_t generation, epoch, cancel; bool (*cancelled)(void); };
static bool event_ready(void *arg)
{
    struct com_event_waiter *w=arg;
    return !live(w->port,w->generation) || (w->cancelled && w->cancelled()) ||
        w->port->events || w->port->event_epoch!=w->epoch || w->port->cancel_epoch!=w->cancel;
}
static int event_take(struct com_port *p, struct ciuki_com_event *e)
{
    output_flow(p); /* samples the MSR deltas now */
    if (!p->deferred) wr(p,1,p->ier);
    if (!p->events) return -EAGAIN;
    e->events=p->events; p->events=0; return 0;
}
int com_wait_event(unsigned i, uint32_t g, struct ciuki_com_event *e, bool (*cancelled)(void))
{
    if (i>=CIUKI_COM_MAX || !e || e->version!=CIUKI_COM_VERSION || e->size!=sizeof(*e) || e->mask) return -EINVAL;
    struct com_port *p=&ports[i]; uint32_t f=irq_save(); int r;
    uint32_t epoch=e->epoch ? e->epoch : p->event_epoch;
    if (!live(p,g)) r=-ENODEV;
    else if (p->mouse.protocol) r=-EBUSY;
    else if (epoch!=p->event_epoch) { e->events=0; r=0; }  /* SetCommMask since the last bounded wait */
    else if (!p->event_mask) r=-EINVAL;
    else r=event_take(p,e);
    e->epoch=epoch;
    struct com_event_waiter w={p,g,epoch,p->cancel_epoch,cancelled};
    irq_restore(f);
    if (r!=-EAGAIN || !e->timeout_ms) return r;
    uint64_t deadline=e->timeout_ms==CIUKI_COM_WAIT_FOREVER ? UINT64_MAX :
        deadline_after_ms(e->timeout_ms>60000 ? 60000 : e->timeout_ms);
    (void)kwait_wait_until(&p->wait,event_ready,&w,deadline);
    f=irq_save();
    if (!live(p,g)) r=-ENODEV;
    else if (cancelled && cancelled()) r=-EINTR;
    else if (p->event_epoch!=w.epoch) { e->events=0; r=0; }
    else { r=event_take(p,e); if (r==-EAGAIN) r=p->cancel_epoch!=w.cancel ? -ECANCELED : -ETIMEDOUT; }
    irq_restore(f); return r;
}
/* fx-gap61 w32r4: one bounded step of a Win32 COM ReadFile/WriteFile
 * (COM_TRANSFER). KERNEL32 keeps the COMMTIMEOUTS clock and the request
 * queue (Wine 10.0 dlls/ntdll/unix/file.c get_io_timeouts and
 * get_next_io_timeout); the driver moves what it can and otherwise waits
 * at most timeout_ms for input, output room, a PurgeComm abort of this
 * direction, a COM_CANCEL, close or thread cancellation. An abort or cancel
 * reported here never moved data. */
struct com_step_waiter { struct com_port *port; uint32_t generation, abort, cancel; bool write; bool (*cancelled)(void); };
static bool step_ready(void *arg)
{
    struct com_step_waiter *w=arg;
    return !live(w->port,w->generation) || (w->cancelled && w->cancelled()) ||
        abort_count(w->port,w->write)!=w->abort || w->port->cancel_epoch!=w->cancel ||
        (w->write ? w->port->status.tx_queued<CIUKI_COM_QUEUE : w->port->status.rx_queued!=0);
}
static int step_check(struct com_step_waiter *w)
{
    if (!live(w->port,w->generation)) return -ENODEV;
    if (w->cancelled && w->cancelled()) return -EINTR;
    if (abort_count(w->port,w->write)!=w->abort) return -EINTR;  /* ERROR_OPERATION_ABORTED */
    if (w->port->cancel_epoch!=w->cancel) return -ECANCELED;
    return 0;
}
int com_transfer_step(unsigned i, uint32_t g, struct ciuki_com_transfer *t, void *data, bool (*cancelled)(void))
{
    if (i>=CIUKI_COM_MAX || !t || t->version!=CIUKI_COM_VERSION || t->size!=sizeof(*t) || t->reserved ||
        (t->flags&~(CIUKI_COM_TRANSFER_WRITE|CIUKI_COM_TRANSFER_EPOCHS)) || t->timeout_ms>60000 ||
        t->bytes>CIUKI_COM_QUEUE || (!data && t->bytes)) return -EINVAL;
    struct com_step_waiter w={&ports[i],g,0,0,!!(t->flags&CIUKI_COM_TRANSFER_WRITE),cancelled};
    t->result=0;
    uint32_t f=irq_save();
    if (!live(w.port,g)) { irq_restore(f); return -ENODEV; }
    w.abort=abort_count(w.port,w.write); w.cancel=w.port->cancel_epoch;
    int e=0;
    if (t->flags&CIUKI_COM_TRANSFER_EPOCHS) {
        if (t->abort!=w.abort) e=-EINTR;
        else if (t->cancel!=w.cancel) e=-ECANCELED;
    }
    t->abort=w.abort; t->cancel=w.cancel;
    irq_restore(f);
    if (e) return e;
    if (cancelled && cancelled()) return -EINTR;
    int n=com_transfer(i,g,data,t->bytes,w.write);
    if (n==-EAGAIN && t->timeout_ms) {
        (void)kwait_wait_until(&w.port->wait,step_ready,&w,deadline_after_ms(t->timeout_ms));
        f=irq_save(); e=step_check(&w);
        if (live(w.port,g)) { t->abort=abort_count(w.port,w.write); t->cancel=w.port->cancel_epoch; }
        irq_restore(f);
        if (e) return e;
        n=com_transfer(i,g,data,t->bytes,w.write);
    }
    if (n==-EAGAIN) n=0;
    if (n<0) return n;
    t->result=(uint32_t)n; return 0;
}
int com_control(unsigned i, uint32_t g, uint32_t op, void *record, unsigned bytes, bool writable)
{
    unsigned size=op==COM_GET_LINE || op==COM_SET_LINE ? sizeof(struct ciuki_com_line) :
        op==COM_GET_STATUS || op==COM_CLEAR_ERRORS ? sizeof(struct ciuki_com_status) : op==COM_SET_MODEM ? sizeof(struct ciuki_com_modem) :
        op==COM_GET_OWNER ? sizeof(struct ciuki_com_owner) : op==COM_SET_MOUSE ? sizeof(struct ciuki_com_mouse) :
        op==COM_PURGE ? sizeof(struct ciuki_com_purge) : op==COM_IMMEDIATE ? sizeof(struct ciuki_com_immediate) :
        op==COM_SET_EVENTS || op==COM_WAIT_EVENT ? sizeof(struct ciuki_com_event) :
        op==COM_SET_CHARS || op==COM_GET_CHARS ? sizeof(struct ciuki_com_chars) :
        op==COM_CANCEL ? sizeof(struct ciuki_com_purge) : 0;
    if (!size) return -ENOTTY;
    if (!record || size!=bytes) return -EINVAL;
    /* com_control never blocks: COM_WAIT_EVENT here only polls. */
    if (op==COM_WAIT_EVENT) {
        struct ciuki_com_event *e=record;
        if (e->timeout_ms) return -EINVAL;
        return com_wait_event(i,g,e,0);
    }
    uint32_t *header=record;
    if (header[0]!=1 || header[1]!=size || i>=CIUKI_COM_MAX) return -EINVAL;
    struct com_port *p=&ports[i]; uint32_t f=irq_save(); int e=0;
    if (!live(p,g)) e=-ENODEV;
    else if ((op==COM_SET_LINE || op==COM_SET_MODEM || op==COM_SET_MOUSE || op==COM_IMMEDIATE || op==COM_SET_CHARS) && !writable) e=-EACCES;
    else if (p->mouse.protocol && (op==COM_PURGE || op==COM_IMMEDIATE || op==COM_SET_EVENTS)) e=-EBUSY;
    else if (op==COM_PURGE) {
        /* PurgeComm: aborts end pending reads/writes with ERROR_OPERATION_ABORTED,
         * clears empty the driver queue and the UART FIFO (FCR bits 1 and 2). */
        struct ciuki_com_purge *q=record;
        if (q->reserved || (q->flags&~15u)) e=-EINVAL;
        else {
            if (q->flags&CIUKI_COM_PURGE_TXABORT) p->tx_abort++;
            if (q->flags&CIUKI_COM_PURGE_RXABORT) p->rx_abort++;
            if (q->flags&CIUKI_COM_PURGE_TXCLEAR) { p->status.tx_queued=0; p->tx_head=0; }
            if (q->flags&CIUKI_COM_PURGE_RXCLEAR) { p->status.rx_queued=0; p->rx_head=0; receive_flow(p); }
            uint8_t reset=(uint8_t)(((q->flags&CIUKI_COM_PURGE_RXCLEAR) ? 2 : 0)|((q->flags&CIUKI_COM_PURGE_TXCLEAR) ? 4 : 0));
            if (reset && p->status.fifo_depth>1) wr(p,2,p->fcr|reset);
            else if ((reset&2) && p->status.fifo_depth==1) for (unsigned n=0;n<64 && (rd(p,5)&1);n++) (void)rd(p,0);
            output_flow(p);
            if (!p->deferred) wr(p,1,p->ier);
            kwait_wake_irq(&p->wait,false);
        }
    } else if (op==COM_CANCEL) {
        /* fx-gap61 w32r4: CancelIo/CloseHandle end every wait of the lease once. */
        struct ciuki_com_purge *q=record;
        if (q->reserved || q->flags) e=-EINVAL;
        else { p->cancel_epoch++; kwait_wake_irq(&p->wait,false); }
    } else if (op==COM_IMMEDIATE) {
        struct ciuki_com_immediate *q=record;
        if (q->reserved || q->character>255) e=-EINVAL;
        else if (p->immediate) e=-EBUSY; /* the previous one is still waiting */
        else { p->immediate=0x100u|q->character; output_flow(p); if (!p->deferred) wr(p,1,p->ier); }
    } else if (op==COM_SET_CHARS || op==COM_GET_CHARS) {
        struct ciuki_com_chars *q=record;
        if (q->reserved) e=-EINVAL;
        else if (op==COM_GET_CHARS) { q->event_char=p->event_char; q->xon_char=p->xon_char; q->xoff_char=p->xoff_char; }
        else if (q->event_char>255 || q->xon_char>255 || q->xoff_char>255) e=-EINVAL;
        else { p->event_char=(uint8_t)q->event_char; p->xon_char=(uint8_t)q->xon_char; p->xoff_char=(uint8_t)q->xoff_char; }
    } else if (op==COM_SET_EVENTS) {
        struct ciuki_com_event *q=record;
        if (q->epoch || q->events || q->timeout_ms || (q->mask&~CIUKI_COM_EV_ALL)) e=-EINVAL;
        else { p->event_mask=q->mask; p->events=0; if (!++p->event_epoch) p->event_epoch=1; kwait_wake_irq(&p->wait,false); }
    }
    else if (op==COM_GET_OWNER) {
        if (((struct ciuki_com_owner *)record)->reserved) e=-EINVAL;
        else (void)com_owner_snapshot(i,record);
    } else if (op==COM_SET_MOUSE) {
        struct ciuki_com_mouse *m=record;
        if (m->reserved || m->protocol>CIUKI_SERIAL_MOUSE_WHEEL ||
            (p->owner!=CIUKI_COM_OWNER_NATIVE && p->owner!=CIUKI_COM_OWNER_MOUSE)) e=-EINVAL;
        else if (p->status.tx_queued || !(rd(p,5)&0x40) || p->status.rx_queued || (rd(p,5)&1)) e=-EBUSY;
        else {
            mouse_release(p); p->rts_cts=false; p->line=default_line();
            if (m->protocol) {
                p->line.baud=1200; p->line.data_bits=m->protocol==CIUKI_SERIAL_MOUSE_SYSTEMS ? 8 : 7;
                p->line.stop_bits=m->protocol==CIUKI_SERIAL_MOUSE_SYSTEMS ? 2 : 1;
            }
            if (!program(p,true)) e=-EIO;
            else { p->mouse.protocol=(uint8_t)m->protocol;
                p->owner=m->protocol ? CIUKI_COM_OWNER_MOUSE : CIUKI_COM_OWNER_NATIVE; }
        }
    }
    else if (p->mouse.protocol && (op==COM_SET_LINE || op==COM_SET_MODEM)) e=-EBUSY;
    else if (op==COM_GET_STATUS || op==COM_CLEAR_ERRORS) {
        if (((struct ciuki_com_status *)record)->reserved) e=-EINVAL;
        else { output_flow(p);
            if (!p->deferred) wr(p,1,p->ier);
            *(struct ciuki_com_status *)record=p->status;
            if(op==COM_CLEAR_ERRORS) p->status.errors=0; }
    } else if (op==COM_GET_LINE) {
        if (((struct ciuki_com_line *)record)->reserved) e=-EINVAL;
        else *(struct ciuki_com_line *)record=p->line;
    }
    else if (op==COM_SET_MODEM) {
        struct ciuki_com_modem *m=record;
        if (m->reserved || (m->outputs&~15u)) e=-EINVAL;
        else { bool was_flow=p->rts_cts;
            uint8_t previous_rts=p->mcr&2;
            p->rts_cts=!!(m->outputs&CIUKI_COM_RTS_CTS);
            p->mcr=(uint8_t)(8 | (m->outputs&3));
            if (p->rts_cts) p->mcr=(p->mcr&~2u) | (was_flow ? previous_rts : 2);
            receive_flow(p); output_flow(p);
            if (!p->deferred) wr(p,1,p->ier);
            p->lcr=(p->lcr&~0x40u) | ((m->outputs&CIUKI_COM_BREAK) ? 0x40 : 0);
            wr(p,4,p->mcr); wr(p,3,p->lcr); }
    } else {
        struct ciuki_com_line *l=record;
        uint64_t scale=(uint64_t)l->baud*16;
        if (!scale || scale>p->resource.clock || p->resource.clock%scale || p->resource.clock/scale>65535 ||
            l->data_bits<5 || l->data_bits>8 || l->stop_bits<1 || l->stop_bits>2 || l->parity>4 ||
            l->rx_trigger>3 || l->read_timeout_ms>60000 || l->write_timeout_ms>60000 || l->reserved) e=-EINVAL;
        else if (p->status.tx_queued || !(rd(p,5)&0x40) || p->status.rx_queued || (rd(p,5)&1)) e=-EBUSY;
        else { p->line=*l; if (!program(p,false)) e=-EIO; }
    }
    irq_restore(f); return e;
}

int com_firmware_assigned(const struct ciuki_firmware_record *r)
{
    if (!initialized) return -ENODEV; /* safe boot never enabled the COM owner */
    if (!r || r->origin!=CIUKI_FIRMWARE_ACPI || r->flags ||
        r->state==CIUKI_FIRMWARE_UNSUPPORTED || r->resource_count>8 || r->cid_count>4) return -EINVAL;
    const char *id=0;
    if (!strncmp(r->hid,"PNP0500",8) || !strncmp(r->hid,"PNP0501",8)) id=r->hid;
    for (unsigned i=0;!id && i<r->cid_count;i++)
        if (!strncmp(r->cid[i],"PNP0500",8) || !strncmp(r->cid[i],"PNP0501",8)) id=r->cid[i];
    if (!id) return -ENODEV;
    const struct ciuki_firmware_resource *io=0,*irq=0;
    for (unsigned i=0;i<r->resource_count;i++) {
        const struct ciuki_firmware_resource *a=&r->resources[i];
        if (a->end<=a->start) return -EINVAL;
        if (a->type==RES_PORT) { if (io) return -EINVAL; io=a; }
        else if (a->type==RES_IRQ) { if (irq) return -EINVAL; irq=a; }
        else return -EINVAL;
    }
    if (!io || !irq || io->flags || io->end>65536 || io->end-io->start!=8 ||
        irq->end-irq->start!=1 || irq->flags!=7 || (irq->start!=3 && irq->start!=4)) return -EINVAL;
    /* Current open generations cannot be moved to a new firmware route. */
    for (unsigned i=0;i<CIUKI_COM_MAX;i++) if (ports[i].present && ports[i].resource.base==io->start &&
        (ports[i].queues || ports[i].closing || ports[i].deferred)) return -EBUSY;
    return com_pnp_assigned(id,(uint32_t)io->start,8,(unsigned)irq->start);
}
struct pnp_context { unsigned index; uint32_t generation; };
static int pnp_modem(void *arg, unsigned outputs)
{
    struct pnp_context *c=arg;
    struct ciuki_com_modem m={1,sizeof(m),outputs,0};
    return com_control(c->index,c->generation,COM_SET_MODEM,&m,sizeof(m),true);
}
static int pnp_setup(void *arg)
{
    struct pnp_context *c=arg; uint8_t discard[32];
    for (unsigned n=0;n<CIUKI_COM_QUEUE/32;n++)
        if (com_transfer(c->index,c->generation,discard,sizeof(discard),false)<0) break;
    struct ciuki_com_line l=default_line(); l.baud=1200; l.data_bits=7;
    return com_control(c->index,c->generation,COM_SET_LINE,&l,sizeof(l),true);
}
static int pnp_dsr(void *arg)
{
    struct pnp_context *c=arg; uint32_t f=irq_save(); struct com_port *p=&ports[c->index];
    int e=live(p,c->generation) ? !!(rd(p,6)&0x20) : -ENODEV;
    irq_restore(f); return e;
}
static int pnp_receive(void *arg, uint8_t *b)
{
    struct pnp_context *c=arg;
    struct ciuki_com_status status={.version=1,.size=sizeof(status)};
    int e=com_control(c->index,c->generation,COM_GET_STATUS,&status,sizeof(status),false);
    if (e || status.errors) return e ? e : -EIO;
    return com_transfer(c->index,c->generation,b,1,false);
}
static void pnp_pause(void *arg)
{ struct pnp_context *c=arg; ports[c->index].io.pause(ports[c->index].io.context); }
static uint64_t pnp_now(void *arg) { (void)arg; return g_ticks; }
static int mouse_select(unsigned i, uint32_t generation, unsigned protocol)
{
    struct ciuki_com_mouse m={1,sizeof(m),protocol,0};
    return com_control(i,generation,COM_SET_MOUSE,&m,sizeof(m),true);
}
int com_mouse_attach(unsigned i, unsigned protocol, const char **reason)
{
    if (!protocol || protocol>CIUKI_SERIAL_MOUSE_WHEEL) return -EINVAL;
    uint32_t g; int e=com_lease_open(i,CIUKI_COM_OWNER_MOUSE,0,&g,reason);
    if (e) return e;
    e=mouse_select(i,g,protocol); if (e) com_close(i,g);
    return e;
}
void com_mouse_detach(unsigned i)
{
    if (i<CIUKI_COM_MAX && ports[i].owner==CIUKI_COM_OWNER_MOUSE)
        com_close(i,ports[i].status.generation);
}
void com_peripherals_start(void)
{
    if (!initialized) return;
    /* Runs on the firmware discovery thread, after assigned-resource import.
     * Every port is acquired before toggling; no open logger/modem/VM touched. */
    for (unsigned i=0;i<CIUKI_COM_MAX;i++) {
        struct pnp_context c={.index=i};
        if (com_lease_open(i,CIUKI_COM_OWNER_ENUMERATOR,0,&c.generation,0)) continue;
        struct serial_pnp_ops ops={pnp_modem,pnp_setup,pnp_dsr,pnp_receive,pnp_pause,pnp_now,&c};
        struct serial_pnp_id id; int e=serial_pnp_enumerate(&ops,&id);
        unsigned protocol=e ? 0 : serial_pnp_mouse(&id);
        if (protocol) {
            /* Same generation throughout enumeration -> mouse handoff. */
            uint32_t f=irq_save(); ports[i].owner=CIUKI_COM_OWNER_MOUSE; irq_restore(f);
            /* Consume trailing ID bytes before selecting the packet stream. */
            uint8_t discard[32];
            for (unsigned n=0;n<CIUKI_COM_QUEUE/32;n++)
                if (com_transfer(i,c.generation,discard,sizeof(discard),false)<0) break;
            e=mouse_select(i,c.generation,protocol);
        }
        klog("[com] peripheral port=%u id=%s protocol=%u result=%d",i+1,e ? "unknown" : id.hid,protocol,e);
        if (e || !protocol) com_close(i,c.generation);
    }
}
