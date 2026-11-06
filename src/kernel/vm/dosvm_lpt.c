/* INT17 and trapped virtual LPT registers; physical DMA stays in the VMM.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/lpt.h>
#include "dosvm_internal.h"

#pragma weak dosvm_game_printer_bios
#pragma weak dosvm_print_byte
#pragma weak dosvm_print_port_byte
#pragma weak dosvm_print_pending_byte
#pragma weak dosvm_dma_read
#pragma weak dosvm_irq_raise
static const uint16_t guest_lpt_bases[3]={0x378,0x278,0x3bc};
/* Config B intrLine codes 1/7 mean IRQ7/IRQ5 (not the literal IRQ number).
 * serviceIntr is a
 * write-zero arm / hardware-set latch, not an interrupt on every poll. */
static void capture_service_irq(struct dosvm *v,unsigned slot,struct dosvm_print_capture *p)
{
    unsigned mode=p->ecr>>5;
    if ((mode!=2 && mode!=3) || (p->ecr&4) || (p->control&0x20) ||
        ((p->ecr&8) ? !p->dma_terminal : p->fifo_count>8)) return;
    p->ecr|=4;
    if (dosvm_irq_raise && v->info.state<DOSVM_STOPPING) (void)dosvm_irq_raise(v->info.key,slot ? 5 : 7);
}
static bool guest_lpt_cancelled(void *context)
{
    struct dosvm *v=context;
    return !v || v->info.state>=DOSVM_STOPPING;
}
int dosvm_lpt_lease(struct dosvm *v, unsigned slot, unsigned physical, bool raw)
{
    if (!v || slot>=3 || physical>=CIUKI_LPT_MAX || v->info.state>=DOSVM_STOPPING) return -EINVAL;
    struct dosvm_lpt_state *s=&v->lpt[slot];
    if (s->generation) {
        if (s->index==physical && s->raw==raw) return 0;
        return -EBUSY;
    }
    uint32_t g=0; int e=lpt_open(physical,v->info.key.id,v->info.key.generation,raw,&g);
    if (!e) { s->index=physical; s->generation=g; s->raw=raw; }
    return e;
}
static int guest_lpt_acquire(struct dosvm *v, unsigned slot)
{
    if (v->lpt[slot].disabled) return -ENODEV;
    return v->lpt[slot].generation ? 0 : dosvm_lpt_lease(v,slot,v->lpt[slot].index,false);
}
/* ECP/EPP forward data stays queued until the RAW producer accepts it. */
static void capture_drain(struct dosvm *v,unsigned slot,struct dosvm_print_capture *p)
{
    if ((p->ecr>>5)==6) return; /* test mode loops back, never prints */
    unsigned budget=16;
    while (budget-- && p->fifo_count && dosvm_print_port_byte) {
        uint8_t b=p->fifo[p->fifo_head];
        int e=dosvm_print_pending_byte ? dosvm_print_pending_byte(v,slot,b) : dosvm_print_port_byte(v,slot,b);
        if (e) break;
        if (!--p->fifo_runs[p->fifo_head]) { p->fifo_head=(p->fifo_head+1)%sizeof(p->fifo); p->fifo_count--; }
    }
}
static void capture_fifo(struct dosvm *v,unsigned slot,struct dosvm_print_capture *p,uint8_t b,unsigned runs)
{
    capture_drain(v,slot,p);
    if (p->fifo_count==sizeof(p->fifo)) { p->epp_timeout=true; return; }
    unsigned tail=(p->fifo_head+p->fifo_count)%sizeof(p->fifo);
    p->fifo[tail]=b; p->fifo_runs[tail]=(uint8_t)runs; p->fifo_count++;
}
void dosvm_lpt_service(struct dosvm *v)
{
    for (unsigned slot=0;slot<2;slot++) {
        struct dosvm_print_capture *p=slot ? &v->print_extra[slot-1] : &v->print_capture;
        if (!p->enabled) continue;
        capture_drain(v,slot,p);
        /* LPT1 advertises DMA3. LPT2 has no DMA channel; do not consume
         * SB16 DMA1 or the floppy's DMA2 on behalf of a parallel port. */
        unsigned mode=p->ecr>>5;
        if (v->info.state<DOSVM_STOPPING && !slot && (mode==2 || mode==3) && (p->ecr&8) && !(p->control&0x20) &&
            !p->dma_terminal && dosvm_dma_read && p->fifo_count<sizeof(p->fifo)) {
            uint8_t data[16]; bool tc=false;
            int n=dosvm_dma_read(v,3,data,sizeof(p->fifo)-p->fifo_count,&tc);
            if (n<0) { p->epp_timeout=true; continue; }
            for (int i=0;i<n;i++) capture_fifo(v,slot,p,data[i],1);
            if (tc) p->dma_terminal=true;
            capture_drain(v,slot,p);
        }
        capture_service_irq(v,slot,p);
    }
}
static int guest_lpt_port(struct dosvm *v, uint16_t port, unsigned width, bool write, uint32_t *value, void *arg)
{
    if (arg!=v || !value || (width!=1 && width!=2 && width!=4)) return -EINVAL;
    if (!v || v->info.state>=DOSVM_STOPPING) return -ENODEV;
    unsigned slot=0;
    while (slot<3 && !((port>=guest_lpt_bases[slot] && port<guest_lpt_bases[slot]+(slot==2 ? 3 : 5)) ||
        (slot<2 && port>=guest_lpt_bases[slot]+0x400 && port<=guest_lpt_bases[slot]+0x402))) slot++;
    if (slot==3) return -EINVAL;
    if (!write) *value=width==4 ? UINT32_MAX : width==2 ? 0xffff : 0xff;
    /* Preserve the OUT operand before initializing an IN result. */
    uint32_t operand=*value;
    uint8_t b=(uint8_t)operand;
    struct dosvm_print_capture *capture=slot ? &v->print_extra[slot-1] : &v->print_capture;
    if (capture->enabled) {
        struct dosvm_print_capture *p=capture;
        unsigned offset=port-guest_lpt_bases[slot];
        if (width!=1) {
            if ((width==2 || width==4) && (offset==4 || offset==0x400)) {
                uint32_t result=0;
                for (unsigned i=0;i<width;i++) {
                    uint32_t byte=operand>>(8*i);
                    int e=guest_lpt_port(v,port,1,write,&byte,arg); if (e) return e;
                    result|=(byte&255)<<(8*i);
                }
                if (!write) *value=result;
            }
            return 0;
        }
        unsigned reg=port-guest_lpt_bases[slot], mode=p->ecr>>5;
        capture_drain(v,slot,p);
        if (reg==0x402) {
            if (write) {
                if ((b>>5)<2) p->fifo_head=p->fifo_count=p->repeat=0;
                if (!(b&4)) p->dma_terminal=false;
                p->ecr=b&0xfc;
                capture_service_irq(v,slot,p);
            } else *value=(p->ecr&0xfc)|(p->fifo_count==16 ? 2 : 0)|(!p->fifo_count ? 1 : 0);
            return 0;
        }
        if (reg==0x400 || reg==0x401) {
            if (mode==7) { if (!write) *value=reg==0x400 ? 0x10 : slot ? 0x38 : 0x0b; }
            else if (reg==0x400 && (mode==2 || mode==3 || mode==6)) {
                if (write && (mode==6 || !(p->control&0x20))) {
                    unsigned repeat=p->repeat ? p->repeat : 1; p->repeat=0;
                    capture_fifo(v,slot,p,b,repeat);
                } else if (mode==6 && p->fifo_count) {
                    *value=p->fifo[p->fifo_head]; p->fifo_head=(p->fifo_head+1)%16; p->fifo_count--;
                } else *value=0xff;
            }
            return 0;
        }
        if (reg==3 || reg==4) {
            if (write && reg==3) p->epp_address=b;
            else if (write && !(p->control&0x20)) capture_fifo(v,slot,p,b,1);
            else if (!write) *value=reg==3 ? p->epp_address : 0xff;
            return 0;
        }
        if (mode==3 && !reg && write) {
            if (!(b&0x80)) p->repeat=(uint8_t)(b+1);
            else p->epp_address=b&0x7f;
            return 0;
        }
        if (write) {
            if (!reg) p->data=b;
            else if (reg==1) p->epp_timeout=false;
            else if (reg==2) {
                if (!(p->control&1) && (b&1) && !(b&0x20) && dosvm_print_port_byte) {
                    p->ack=!dosvm_print_port_byte(v,slot,p->data);
                    if (p->ack && (b&0x10) && dosvm_irq_raise) (void)dosvm_irq_raise(v->info.key,slot==1 ? 5 : 7);
                }
                p->control=b&0x3f;
            }
        } else if (!reg) *value=p->control&0x20 ? 0xff : p->data; /* no reverse data from a RAW sink */
        else if (reg==2) *value=p->control;
        else if (reg==1) {
            *value=p->failed ? 0x10 : p->busy || p->finish || p->used==sizeof(p->buffer) ? 0x58 : p->ack ? 0x98 : 0xd8;
            *value|=p->epp_timeout ? 1 : 0;
            p->ack=false;
        }
        return 0;
    }
    if (width!=1) return 0; /* never split wide cycles into physical transactions */
    int e=guest_lpt_acquire(v,slot);
    if (!e) e=lpt_raw_io(v->lpt[slot].index,v->lpt[slot].generation,
                         port-guest_lpt_bases[slot],write,&b);
    if (!write) *value=e ? 0xff : b;
    return 0; /* absent/denied hardware never faults the whole VM */
}
int dosvm_lpt_bios(struct dosvm *v, struct v86_frame *f)
{
    unsigned slot=(uint16_t)f->tf.edx, fn=(uint8_t)(f->tf.eax>>8);
    uint8_t status=1;
    struct dosvm_print_capture *p=slot<3 ? (slot ? &v->print_extra[slot-1] : &v->print_capture) : 0;
    if (p && fn<=2 && p->enabled && dosvm_print_port_byte) {
        int e=fn==0 ? dosvm_print_port_byte(v,slot,(uint8_t)f->tf.eax) :
            p->failed || p->busy || p->finish || p->used==sizeof(p->buffer) ? -EAGAIN : 0;
        status=e ? 1 : 0x90;
    } else if (!slot && fn<=2 && v->printer_open && dosvm_game_printer_bios) {
        status=dosvm_game_printer_bios(v,fn,(uint8_t)f->tf.eax) ? 1 : 0x90;
    } else if (slot<3 && fn<=2 && !guest_lpt_acquire(v,slot)) {
        struct dosvm_lpt_state *s=&v->lpt[slot];
        int e=s->raw ? -EBUSY : 0;
        if (!e && fn==0) {
            uint8_t b=(uint8_t)f->tf.eax;
            e=lpt_transfer(s->index,s->generation,&b,1,true,false,guest_lpt_cancelled,v);
            if (e==1) e=0;
        } else if (!e && fn==1) {
            struct ciuki_lpt_init init={1,sizeof(init),0};
            e=lpt_control(s->index,s->generation,LPT_INIT,&init,sizeof(init),true);
        }
        struct ciuki_lpt_status info={.version=1,.size=sizeof(info)};
        int query=lpt_control(s->index,s->generation,LPT_GET_STATUS,&info,sizeof(info),false);
        if (!query) status=(uint8_t)(((info.status^0x48)&0xf8)|(e ? 1 : 0));
    }
    f->tf.eax=(f->tf.eax&~0xff00u)|((uint32_t)status<<8);
    return 0; /* AL, FLAGS and every other register are preserved */
}
int dosvm_lpt_bda(struct dosvm *v)
{
    unsigned count=0;
    for (unsigned i=0;i<3;i++) {
        uint16_t base=0;
        struct ciuki_lpt_status s;
        const struct dosvm_print_capture *p=i ? &v->print_extra[i-1] : &v->print_capture;
        if (p->enabled || (!i && v->printer_open) || (!v->lpt[i].disabled &&
            lpt_snapshot(v->lpt[i].index,&s,0) && (s.flags&CIUKI_LPT_READY))) {
            base=guest_lpt_bases[i];count++;
        }
        if (dosvm_write(v,0x408+2*i,&base,2)) return -EFAULT;
    }
    uint16_t equipment;
    if (dosvm_read(v,0x410,&equipment,2)) return -EFAULT;
    equipment=(equipment&~0xc000u)|(count<<14);
    return dosvm_write(v,0x410,&equipment,2);
}
int dosvm_lpt_init(struct dosvm *v)
{
    v->print_capture=(struct dosvm_print_capture){.enabled=true,.control=0x0c};
    for (unsigned i=0;i<3;i++) {
        if (i) v->print_extra[i-1]=(struct dosvm_print_capture){.enabled=true,.control=0x0c};
        v->lpt[i]=(struct dosvm_lpt_state){.index=i};
        uint8_t timeout=20;
        if (dosvm_write(v,0x478+i,&timeout,1)) return -EFAULT;
        int e=dosvm_port_register(v->info.key,guest_lpt_bases[i],
                                  guest_lpt_bases[i]+(i==2 ? 2 : 4),guest_lpt_port,v);
        if (e) return e;
        if (i<2) {
            e=dosvm_port_register(v->info.key,guest_lpt_bases[i]+0x400,guest_lpt_bases[i]+0x402,guest_lpt_port,v);
            if (e) return e;
        }
    }
    return dosvm_lpt_bda(v);
}
void dosvm_lpt_stop(struct dosvm *v)
{
    for (unsigned i=0;i<3;i++) if (v->lpt[i].generation) {
        lpt_close(v->lpt[i].index,v->lpt[i].generation); v->lpt[i].generation=0; v->lpt[i].raw=false;
    }
}
