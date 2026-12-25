/* INT17 and trapped virtual LPT registers; physical DMA stays in the VMM.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/lpt.h>
#include "dosvm_internal.h"
#include "../../../apps/libprint/print.h"

#pragma weak dosvm_game_printer_bios
#pragma weak dosvm_print_byte
#pragma weak dosvm_print_byte_port
#pragma weak dosvm_print_pending_byte
#pragma weak dosvm_irq_raise
static const uint16_t guest_lpt_bases[3]={0x378,0x278,0x3bc};
/* fx-sbirq5: IRQ 5 belongs to the Sound Blaster 16 (Creative and Windows factory
 * setting), so LPT2 has no interrupt line: it is polled, as Windows 98 runs an
 * ECP port whose IRQ went to another device. LPT1 and LPT3 keep IRQ 7. */
static unsigned capture_irq(unsigned port){return port==1?0:7;}
void dosvm_lpt_service_irq(struct dosvm *v,unsigned port)
{
    if(!v || port>=3 || !v->print_capture.enabled || v->info.state>=DOSVM_STOPPING)return;
    struct dosvm_print_capture *p=port?&v->print_capture_extra[port-1]:&v->print_capture;
    unsigned mode=p->ecr>>5;
    if(!p->enabled || (p->ecr&0xc) || (mode!=2 && mode!=3 && mode!=6))return;
    unsigned used=mode==6?p->test_used:(p->control&0x20)?p->reverse_used:p->used;
    unsigned capacity=mode==6?sizeof(p->test_fifo):(p->control&0x20)?sizeof(p->reverse):sizeof(p->buffer);
    bool ready=(p->control&0x20)?used>=8:mode==6?capacity-used>=8:
        sizeof(p->fifo)-p->fifo_count>=8 && !p->protocol_error;
    if(ready){p->ecr|=4;if(capture_irq(port) && dosvm_irq_raise)(void)dosvm_irq_raise(v->info.key,capture_irq(port));}
}
int dosvm_lpt_receive(struct dosvm *v,unsigned port,uint8_t byte,bool command)
{
    if(!v || port>=3 || !v->print_capture.enabled || v->info.state>=DOSVM_STOPPING)return -ENODEV;
    struct dosvm_print_capture *p=port?&v->print_capture_extra[port-1]:&v->print_capture;
    if(!p->enabled)return -ENODEV;
    if(command){if(byte&0x80)return -EINVAL;p->reverse_repeat=byte+1;return 0;}
    unsigned count=p->reverse_repeat?p->reverse_repeat:1;
    if(count>sizeof(p->reverse)-p->reverse_used)return -EAGAIN;
    while(count--)p->reverse[(p->reverse_read+p->reverse_used++)%sizeof(p->reverse)]=byte;
    p->reverse_repeat=0;dosvm_lpt_service_irq(v,port);return 0;
}
static uint8_t capture_reverse(struct dosvm_print_capture *p,bool epp)
{
    if(!p->reverse_used){if(epp)p->epp_timeout=true;return 0xff;}
    uint8_t byte=p->reverse[p->reverse_read];p->reverse_read=(p->reverse_read+1)%sizeof(p->reverse);p->reverse_used--;return byte;
}
static void capture_device_id(struct dosvm *v,unsigned slot)
{
    static const char id[]="MFG:CiukiOS;MDL:Spool Printer;CMD:RAW;CLS:PRINTER;";
    struct dosvm_print_capture *p=slot?&v->print_capture_extra[slot-1]:&v->print_capture;
    p->reverse_read=p->reverse_used=p->reverse_repeat=0;
    (void)dosvm_lpt_receive(v,slot,0,false);(void)dosvm_lpt_receive(v,slot,sizeof(id)+1,false);
    for(unsigned i=0;i<sizeof(id)-1;i++)(void)dosvm_lpt_receive(v,slot,id[i],false);
}
static int capture_data(struct dosvm *v,unsigned slot,uint8_t byte,bool ecp,bool drain)
{
    struct dosvm_print_capture *p=slot?&v->print_capture_extra[slot-1]:&v->print_capture;
    unsigned count=ecp && p->repeat?p->repeat:1;
    if((p->control&0x20) || p->protocol_error || p->busy || p->finish || p->failed ||
       count>sizeof(p->buffer)-p->used || count>CP_MAX_BYTES-p->bytes-p->used)return -EAGAIN;
    /* Decode sideband ECP RLE before RAW spooling. The logical printer
     * accepts channel zero; another channel reports a peripheral fault. */
    if(count>1){memset(p->buffer+p->used,byte,count);p->used+=count;p->last_byte=g_ticks;
        if(byte==12 || p->bytes+p->used==CP_MAX_BYTES)p->finish=true;
    }else if(drain ? !dosvm_print_pending_byte || dosvm_print_pending_byte(v,slot,byte) :
             !dosvm_print_byte_port || dosvm_print_byte_port(v,slot,byte))return -EAGAIN;
    p->repeat=0;return 0;
}
/* fx-bc-dos: forward ECP bytes the spooler cannot take yet wait in the
 * 16-entry FIFO (with their RLE runs) and drain in order at service time. */
static void capture_drain(struct dosvm *v,unsigned slot,struct dosvm_print_capture *p)
{
    if((p->ecr>>5)==6)return; /* test mode loops back, never prints */
    for(unsigned budget=16;budget-- && p->fifo_count;){
        uint8_t saved=p->repeat;p->repeat=p->fifo_runs[p->fifo_head];
        int e=capture_data(v,slot,p->fifo[p->fifo_head],true,true);
        p->repeat=saved;if(e)break;
        p->fifo_head=(uint8_t)((p->fifo_head+1)%sizeof(p->fifo));p->fifo_count--;
    }
}
static int capture_queue(struct dosvm *v,unsigned slot,struct dosvm_print_capture *p,uint8_t byte,bool ecp)
{
    if((p->control&0x20) || p->protocol_error)return -EAGAIN; /* reverse direction or channel fault */
    capture_drain(v,slot,p);
    if(!p->fifo_count && !capture_data(v,slot,byte,ecp,false))return 0;
    if(p->fifo_count==sizeof(p->fifo))return -EAGAIN;
    unsigned tail=(p->fifo_head+p->fifo_count)%sizeof(p->fifo);
    p->fifo[tail]=byte;p->fifo_runs[tail]=(uint8_t)(ecp && p->repeat?p->repeat:1);p->repeat=0;p->fifo_count++;
    return 0;
}
void dosvm_lpt_service(struct dosvm *v)
{
    if(!v || !v->print_capture.enabled)return;
    for(unsigned slot=0;slot<3;slot++){
        struct dosvm_print_capture *p=slot?&v->print_capture_extra[slot-1]:&v->print_capture;
        if(p->enabled)capture_drain(v,slot,p);
        dosvm_lpt_service_irq(v,slot);
    }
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
static int guest_lpt_port(struct dosvm *v, uint16_t port, unsigned width, bool write, uint32_t *value, void *arg)
{
    if (arg!=v) return -EINVAL;
    if (!v || v->info.state>=DOSVM_STOPPING) return -ENODEV;
    unsigned slot=0;
    while (slot<3 && !(port>=guest_lpt_bases[slot] && (port<guest_lpt_bases[slot]+(slot==2?3:5) || (port>=guest_lpt_bases[slot]+0x400 && port<=guest_lpt_bases[slot]+0x402)))) slot++;
    if (slot==3) return -EINVAL;
    if (width!=1 && width!=2 && width!=4) return -EINVAL;
    uint32_t operand=*value;
    if (!write) *value=width==4 ? UINT32_MAX : width==2 ? 0xffff : 0xff;
    if (width!=1) {
        /* fx-bc-dos: INSW/OUTSD on the captured EPP data port or ECP FIFO
         * are byte cycles in order; physical ports never see split cycles. */
        unsigned offset=port-guest_lpt_bases[slot];
        if (v->print_capture.enabled && (offset==4 || offset==0x400)) {
            uint32_t result=0;
            for (unsigned i=0;i<width;i++) {
                uint32_t byte=(operand>>(8*i))&255;
                int e=guest_lpt_port(v,port,1,write,&byte,arg); if (e) return e;
                result|=(byte&255)<<(8*i);
            }
            if (!write) *value=result;
        }
        return 0;
    }
    /* Preserve the OUT operand before initializing an IN result. */
    uint8_t b=(uint8_t)*value;
    if (v->print_capture.enabled) {
        struct dosvm_print_capture *p=slot?&v->print_capture_extra[slot-1]:&v->print_capture;
        unsigned reg=port-guest_lpt_bases[slot];
        if (write) {
            if (!reg && (p->ecr>>5)==3){
                if(!(p->control&0x20)){
                    if(b&0x80){p->channel=b&0x7f;p->protocol_error=p->channel!=0;p->repeat=0;}
                    else p->repeat=b+1;
                }
            }else if (!reg) p->data=b;
            else if(reg==1 && (b&1))p->epp_timeout=false;
            else if (reg==2) {
                if(b==6 && !p->negotiation && (p->data==0 || p->data==1 || (p->data&0x54))){
                    p->negotiation=1;p->reverse_mode=(p->data&~4u)==0?1:(p->data&~4u)==1?2:0;
                    p->reverse_pending=p->reverse_high=false;
                    if(p->data&4)capture_device_id(v,slot);
                }else if(p->reverse_mode && p->negotiation>=2 && !(b&8)){
                    if((p->control&2) && !(b&2) && p->reverse_pending){
                        if(p->reverse_mode==2 || p->reverse_high){(void)capture_reverse(p,false);p->reverse_high=false;}
                        else p->reverse_high=true;
                        p->reverse_pending=false;
                    }
                    if(!(p->control&2) && (b&2))p->reverse_pending=p->reverse_used>0;
                    p->negotiation=2;
                }else if(b==4 && p->negotiation==1)p->negotiation=2;
                else if(b==6 && p->negotiation==2)p->negotiation=3;
                else if(b==2 && p->negotiation==3)p->negotiation=4;
                else if((b&~0x20u)==0x0c && p->negotiation>=2){p->negotiation=5;p->reverse_mode=0;p->reverse_pending=p->reverse_high=false;}
                if (!p->negotiation && !(p->control&1) && (b&1) && !(b&0x20) && dosvm_print_byte){
                    p->ack=!(dosvm_print_byte_port?dosvm_print_byte_port(v,slot,p->data):slot?-ENODEV:dosvm_print_byte(v,p->data));
                    if(p->ack && (b&0x10) && capture_irq(slot) && dosvm_irq_raise)(void)dosvm_irq_raise(v->info.key,capture_irq(slot));
                }
                p->control=b&0x3f;
            } else if(reg==3)p->address=b;
            else if(reg==0x400 && (p->ecr>>5)==6){
                if(p->test_used<sizeof(p->test_fifo)){
                    p->test_fifo[(p->test_read+p->test_used)%sizeof(p->test_fifo)]=b;p->test_used++;
                }
            }else if(reg==0x400 && ((p->ecr>>5)==2 || (p->ecr>>5)==3)){
                p->ack=!capture_queue(v,slot,p,b,(p->ecr>>5)==3);
            }else if(reg==4){
                p->ack=!capture_data(v,slot,b,false,false);
                if(!p->ack)p->epp_timeout=true;
            } else if(reg==0x402){
                /* LPT1 uses virtual 8237 channel 3, IRQ7. Other ports
                 * accept programmed I/O; no physical DMA is programmed. */
                p->ecr=b&(slot?0xf4u:0xfcu);
                if((b>>5)>=2)p->reverse_mode=0;
                if(!(b&0xe0)){p->test_read=p->test_used=p->repeat=p->channel=0;p->protocol_error=false;}
                if((b>>5)<2)p->fifo_head=p->fifo_count=0; /* SPP/PS2 discard the FIFO */
            }
            dosvm_lpt_service_irq(v,slot);
        } else if (!reg){
            if(p->reverse_mode==2 && p->reverse_pending && p->reverse_used)*value=p->reverse[p->reverse_read];
            else *value=(p->ecr>>5)==1 && (p->control&0x20)?capture_reverse(p,false):p->data;
        }
        else if(reg==3)*value=p->address;
        else if(reg==0x402){
            unsigned used=(p->ecr>>5)==6?p->test_used:(p->control&0x20)?p->reverse_used:p->used;
            unsigned size=(p->ecr>>5)==6?sizeof(p->test_fifo):(p->control&0x20)?sizeof(p->reverse):sizeof(p->buffer);
            bool forward=!(p->control&0x20) && (p->ecr>>5)!=6;
            if(forward){used=p->fifo_count;size=sizeof(p->fifo);} /* fx-bc-dos FIFO */
            bool full=used==size || (forward && p->protocol_error);
            *value=p->ecr|(full?2u:0u)|(!used && !full?1u:0u);
        }
        else if(reg==0x400 && (p->ecr>>5)==6){
            if(p->test_used){p->test_last=p->test_fifo[p->test_read];p->test_read=(p->test_read+1)%sizeof(p->test_fifo);p->test_used--;}
            *value=p->test_last;
        }
        else if(reg==0x400 && (p->ecr>>5)==7)*value=0x10; /* byte-wide FIFO */
        else if(reg==4 || (reg==0x400 && (p->ecr>>5)==3 && (p->control&0x20)))*value=capture_reverse(p,reg==4);
        /* Config B: LPT1 IRQ7/DMA3 (0Bh), LPT2 no IRQ and no DMA (00h, intrLine 0 = not routed), LPT3 IRQ7 without DMA (08h). */
        else if(reg==0x401 && (p->ecr>>5)==7)*value=slot==0?0x0b:slot==1?0x00:0x08;
        else if (reg==2) *value=p->control;
        else if (reg==1) {
            *value=p->failed || p->protocol_error ? 0x10 : p->busy || p->finish || p->used==sizeof(p->buffer) ? 0x58 : p->ack ? 0x98 : 0xd8;
            if(p->negotiation==1)*value=0x38;else if(p->negotiation==2 || p->negotiation==3)*value=0xf8;
            else if(p->negotiation==4)*value=0xd8;else if(p->negotiation==5){*value=0x98;p->negotiation=0;}
            if(p->reverse_mode && p->negotiation==2){
                *value=0xd0|(p->reverse_used?0:8);
                if(p->reverse_pending){
                    if(p->reverse_mode==1){
                        unsigned nibble=(p->reverse[p->reverse_read]>>(p->reverse_high?4:0))&15;
                        *value=((nibble&7)<<3)|((nibble&8)?0:0x80);
                    }else *value&=~0x40u;
                }
            }
            if(p->epp_timeout)*value|=1;
            p->ack=false;
        }
        return 0;
    }
    if(port-guest_lpt_bases[slot]>=5)return 0;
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
    if (slot<3 && fn<=2 && v->print_capture.enabled && dosvm_print_byte_port) {
        struct dosvm_print_capture *p=slot?&v->print_capture_extra[slot-1]:&v->print_capture;
        int e=fn==0 ? dosvm_print_byte_port(v,slot,(uint8_t)f->tf.eax) :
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
        if ((v->print_capture.enabled || (!i && v->printer_open)) || (!v->lpt[i].disabled &&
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
        if(i)v->print_capture_extra[i-1]=(struct dosvm_print_capture){.enabled=true,.control=0x0c};
        v->lpt[i]=(struct dosvm_lpt_state){.index=i};
        uint8_t timeout=20;
        if (dosvm_write(v,0x478+i,&timeout,1)) return -EFAULT;
        int e=dosvm_port_register(v->info.key,guest_lpt_bases[i],
                                  guest_lpt_bases[i]+(i==2?2:4),guest_lpt_port,v);
        if (e) return e;
        e=dosvm_port_register(v->info.key,guest_lpt_bases[i]+0x400,guest_lpt_bases[i]+0x402,guest_lpt_port,v);
        if(e)return e;
    }
    return dosvm_lpt_bda(v);
}
void dosvm_lpt_stop(struct dosvm *v)
{
    for (unsigned i=0;i<3;i++) if (v->lpt[i].generation) {
        lpt_close(v->lpt[i].index,v->lpt[i].generation); v->lpt[i].generation=0; v->lpt[i].raw=false;
    }
}
