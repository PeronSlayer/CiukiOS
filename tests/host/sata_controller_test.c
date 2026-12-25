/* Register/medium models for the production fx-sata transport.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/ata_eh.h>
#include <ciuki/ata_chipset.h>
#include "../../src/kernel/fs/fs_port.h"
#include "../../src/kernel/drivers/sata_controller.h"

static unsigned failures;
/* fx-ataerr round 2: against round-1 sources (no reset outcomes, no result
 * LBA in struct sata_port) the round-2 checks fail instead of compiling out. */
#ifndef SATA_CHANGED
#define SATA_RESET_FAILED (-1000)
#define SATA_CHANGED (-1001)
#define SATA_ROUND1_SOURCES 1
#endif
void sata_pdc_oracle(const uint8_t[8],const uint8_t[8],unsigned,int,int,int,unsigned,uint8_t[128]);
#define CHECK(c) do {if(!(c)){fprintf(stderr,"FAIL %s:%u: %s\n",__FILE__,__LINE__,#c);failures++;}}while(0)
/* fx-ataerr round 2: BAD_SECTOR, an unreadable/unwritable sector at bad:
 * the sectors before it cross the link, the command ends with ERR and UNC
 * and the result taskfile (AHCI: the D2H Register FIS) names it. */
enum fault { GOOD, TIMEOUT, DEVICE_ERROR, DMA_ERROR, BAD_SECTOR };
struct model {
    struct pci_func pci;
    struct sata_host host;
    struct sata_port port;
    uint8_t regs[8][8192],id[512],media[65536];
    _Alignas(4096) uint8_t table[4096],bounce[65536];
    unsigned tfbar,base,stride,ctlbar,ctl,bm,bm2,scrbar,scr,number;
    unsigned words,offset,bytes,command,selected,commands,starts,writes,seq;
    unsigned command_order,start_order,order,acks,prd_entries;
    unsigned pcs_reads,pcs_writes;
    uint8_t low[8],high[8],status;
    uint64_t us,lba,ready_at,bad,result;
    bool absent[2],write,dma,bm_running,stuck,reset_stuck,packet,ready_stuck,result_set;
    bool fis_stuck,pending,pio_tfd_drq,stale_tfd,irq_dispatch,qemu,initial_d2h;
    uint32_t inject_irq;
    unsigned completion_us,ready_us,stop_cr_us,stop_fr_us,fre_stops,resets;
    unsigned serr_ack,port_ack,host_ack,ack_order;
    unsigned retained_slots,retired_slots;
    unsigned ae_writes,ae_hold,diagnostics,diagnostic_port;
    bool reset_clear_ae;
    const char *diagnostic_step;
    int diagnostic_error;
    uint64_t diagnostic_wait;
    uint32_t diagnostic_regs[10];
    uint32_t signature;
    uint64_t complete_at,cr_until,fr_until;
    enum fault fault;
};
static uint32_t raw(struct model *m,unsigned b,unsigned r,unsigned w)
{
    CHECK(b<8 && r<=sizeof(m->regs[0])-w);
    if(b>=8 || r>sizeof(m->regs[0])-w)return UINT32_MAX;
    if(w==4)return fs_rd32(m->regs[b]+r);
    if(w==2)return fs_rd16(m->regs[b]+r);
    return m->regs[b][r];
}
static void store(struct model *m,unsigned b,unsigned r,unsigned w,uint32_t v)
{
    CHECK(b<8 && r<=sizeof(m->regs[0])-w);
    if(b>=8 || r>sizeof(m->regs[0])-w)return;
    if(w==4)fs_wr32(m->regs[b]+r,v);
    else if(w==2)fs_wr16(m->regs[b]+r,(uint16_t)v);
    else m->regs[b][r]=(uint8_t)v;
}
static void *physical(struct model *m,uint32_t address,unsigned bytes)
{
    if(address>=0x200000 && (uint64_t)address+bytes<=0x201000)return m->table+(address-0x200000);
    if(address>=0x210000 && (uint64_t)address+bytes<=0x220000)return m->bounce+(address-0x210000);
    CHECK(false);return m->table;
}
static void transfer(struct model *m)
{
    CHECK(m->bytes<=65536);
    if(m->command==0xec) {memcpy(m->bounce,m->id,512);return;}
    for(unsigned i=0;i<m->bytes;i++) {
        unsigned at=(unsigned)((m->lba*512+i)%sizeof(m->media));
        if(m->write)m->media[at]=m->bounce[i];else m->bounce[i]=m->media[at];
    }
}
static bool bad_in(const struct model *m)
{
    bool data=m->command==0x20 || m->command==0x24 || m->command==0xc8 || m->command==0x25 ||
        m->command==0x30 || m->command==0x34 || m->command==0xca || m->command==0x35;
    return m->fault==BAD_SECTOR && data && m->bad>=m->lba && m->bad-m->lba<m->bytes/512;
}
/* The command ends at the bad sector: Status 51h, Error UNC, the LBA in the
 * result taskfile; AHCI also posts the D2H Register FIS (RX_FIS_D2H_REG). */
static void bad_end(struct model *m)
{
    m->status=0x51;m->result=m->bad;m->result_set=true;
    if(m->host.id->kind==SATA_AHCI) {
        uint8_t *fis=m->table+1024+0x40;memset(fis,0,20);
        fis[0]=0x34;fis[2]=0x51;fis[3]=0x40;
        for(unsigned i=0;i<3;i++) {fis[4+i]=(uint8_t)(m->bad>>(8*i));fis[8+i]=(uint8_t)(m->bad>>(24+8*i));}
        fis[7]=(uint8_t)(0x40|((m->bad>>24)&15));
    }
}
static void prds(struct model *m)
{
    unsigned left=m->bytes,at=0;
    m->prd_entries=0;
    for(unsigned n=0;n<16;n++) {
        unsigned address=fs_rd32(m->table+8*n),v=fs_rd32(m->table+8*n+4);
        unsigned len=m->host.id->kind==SATA_SIL ? v&0x7fffffff : v&65535;
        if(!len)len=65536;
        CHECK(address==0x210000+at && len<=left);
        if(m->host.id->kind!=SATA_SIL)CHECK((address&65535)+len<=65536);
        at+=len;left-=len;m->prd_entries++;
        if(v&0x80000000u)break;
    }
    CHECK(left==0);
}
static void complete(struct model *m,bool hba)
{
    if(m->fault==TIMEOUT) {
        m->status=0x80;
        if(hba)store(m,5,0x120+0x80*m->number,4,0x80);
        return;
    }
    bool bad=bad_in(m);
    if(m->bytes) {
        if(!hba)prds(m);
        if(bad) {unsigned bytes=m->bytes;m->bytes=(unsigned)(m->bad-m->lba)*512;transfer(m);m->bytes=bytes;}
        else if(m->fault==GOOD || m->fault==BAD_SECTOR)transfer(m);
    }
    m->status=m->fault==DEVICE_ERROR ? 0x51 : 0x50;
    if(bad)bad_end(m);
    m->bm_running=false;
    enum sata_kind k=m->host.id->kind;
    if(k==SATA_AHCI) {
        unsigned b=0x100+0x80*m->number;
        bool pio_in=m->command==0xec || m->command==0x20 || m->command==0x24;
        uint8_t *fis=m->table+1024+((pio_in && !bad && m->fault!=DEVICE_ERROR) ? 0x20 : 0x40);
        if(!bad) {
            memset(fis,0,20);fis[0]=pio_in && m->fault!=DEVICE_ERROR ? 0x5f : 0x34;
            fis[2]=m->status;fis[3]=m->fault==DEVICE_ERROR ? 4 : 0;fis[15]=m->status;
            if(m->qemu && pio_in && m->fault==GOOD) {
                /* QEMU 11.1.4 ahci_write_fis_pio saves the status before
                 * the data transfer. ahci_cmd_done subsequently sends D2H. */
                fis[2]=fis[15]=0x58;
                uint8_t *d2h=m->table+1024+0x40;
                memset(d2h,0,20);d2h[0]=0x34;d2h[1]=0x40;d2h[2]=0x50;
            }
        }
        /* QEMU v9.2.0 ahci_clear_cmd_issue: failed/busy/data-requesting
         * commands keep their slot until the command engine is stopped.
         * Use device status, not the deliberately stale PxTFD below. */
        if(!(m->status&0x89))store(m,5,b+0x38,4,0);
        else {CHECK(raw(m,5,b+0x38,4)&1);m->retained_slots++;}
        store(m,5,b+0x20,4,m->status|(m->fault==DEVICE_ERROR ? 0x400 : bad ? 0x4000 :
              pio_in && m->pio_tfd_drq ? 8 : 0));
        if(m->stale_tfd)store(m,5,b+0x20,4,0x50);
        fs_wr32(m->table+4,m->bytes);
        store(m,5,b+0x10,4,(m->fault==GOOD || (m->fault==BAD_SECTOR && !bad) ?
              (m->qemu && pio_in ? 3u : 1u) : 1u<<30)|m->inject_irq);
        store(m,5,8,4,1u<<m->number);
        if(m->irq_dispatch)CHECK(sata_port_irq(&m->port));
    } else if(k==SATA_PDC) {store(m,3,0x40,4,1u<<m->seq);store(m,3,m->base+0x48,4,m->fault==DMA_ERROR ? 0x100 : 0);}
    else if(k==SATA_SIL)store(m,5,m->bm2,4,(1u<<18)|(m->fault==DMA_ERROR ? 1u<<17 : 0));
    else store(m,k==SATA_SVW ? 5 : 4,m->bm+2,1,4|(m->fault==DMA_ERROR ? 2 : 0));
    if(k==SATA_NV)store(m,5,(m->pci.device==0x008e || m->pci.device==0x00e3 || m->pci.device==0x00ee ? 0x10 : 0x440),1,1u<<(4*m->number));
}
static void decode(struct model *m,unsigned command)
{
    m->command=command;m->commands++;m->command_order=++m->order;m->offset=0;m->result_set=false;
    bool ext=command==0x24 || command==0x25 || command==0x34 || command==0x35;
    m->lba=m->low[3]|(uint64_t)m->low[4]<<8|(uint64_t)m->low[5]<<16;
    if(ext)m->lba|=(uint64_t)m->high[3]<<24|(uint64_t)m->high[4]<<32|(uint64_t)m->high[5]<<40;
    else m->lba|=(uint64_t)(m->low[6]&15)<<24;
    unsigned n=m->low[2]|(ext ? (unsigned)m->high[2]<<8 : 0);
    m->write=command==0x30 || command==0x34 || command==0xca || command==0x35;
    m->dma=command==0xc8 || command==0x25 || command==0xca || command==0x35;
    m->bytes=command==0xec ? 512 : command==0xef || command==0xe7 || command==0xea ? 0 : n*512;
    if(command==0xef && m->low[1]==3 && (m->low[2]&0xf8)==0x40)
        fs_wr16(m->id+176,(uint16_t)((fs_rd16(m->id+176)&255)|(1u<<(8+(m->low[2]&7)))));
    m->status=m->fault==TIMEOUT ? 0x80 : m->dma || !m->bytes ? 0x50 : 0x58;
    if(m->fault==DEVICE_ERROR)m->status=0x51;
    if(!m->dma && m->bytes && bad_in(m) && m->bad==m->lba && m->host.id->kind!=SATA_AHCI)bad_end(m);
    if(m->packet && command==0xec)m->status=0x51;
    if(m->dma && m->bm_running)complete(m,false);
}
/* QEMU v11.1.4 ahci_reset_port / ahci_init_d2h. Unlike the older
 * ready-at-entry fixture, a signature requires an enabled, mapped FB. */
static void qemu_initial_d2h(struct model *m)
{
    unsigned p=0x100+0x80*m->number;
    if(m->initial_d2h || (raw(m,5,p+0x18,4)&0x4010)!=0x4010)return;
    uint8_t *fis=physical(m,raw(m,5,p+8,4)+0x40,20);
    memset(fis,0,20);fis[0]=0x34;fis[1]=0x40;fis[2]=0x30;fis[3]=1;
    fis[4]=fis[12]=1;
    store(m,5,p+0x20,4,0x130);store(m,5,p+0x24,4,0x101);
    store(m,5,p+0x10,4,raw(m,5,p+0x10,4)|1);m->initial_d2h=true;
}
static void qemu_reset_port(struct model *m)
{
    unsigned p=0x100+0x80*m->number;
    store(m,5,p+0x20,4,0x7f);store(m,5,p+0x24,4,UINT32_MAX);
    store(m,5,p+0x28,4,0x113);store(m,5,p+0x30,4,0);
    store(m,5,p+0x34,4,0);store(m,5,p+0x38,4,0);
    m->status=0x30;m->initial_d2h=false;m->pending=false;m->ready_at=0;
    qemu_initial_d2h(m);
}
static uint32_t model_read(void *ctx,unsigned b,unsigned r,unsigned w)
{
    struct model *m=ctx;enum sata_kind k=m->host.id ? m->host.id->kind : SATA_NONE;
    if(b==SATA_CONFIG && r==0x92) {CHECK(w==2);m->pcs_reads++;}
    if(k==SATA_AHCI) {
        unsigned port=0x100+0x80*m->number;
        if(m->cr_until && m->us>=m->cr_until) {
            store(m,5,port+0x18,4,raw(m,5,port+0x18,4)&~0x8000u);m->cr_until=0;
        }
        if(m->fr_until && m->us>=m->fr_until) {
            store(m,5,port+0x18,4,raw(m,5,port+0x18,4)&~0x4000u);m->fr_until=0;
        }
        if(m->ready_at && !m->ready_stuck && m->us>=m->ready_at && (raw(m,5,port+0x18,4)&0x4000)) {
            uint8_t *fis=m->table+1024+0x40;
            memset(fis,0,20);fis[0]=0x34;fis[2]=0x50;fis[3]=1;
            store(m,5,port+0x20,4,0x150);store(m,5,port+0x24,4,m->signature);m->ready_at=0;
            store(m,5,port+0x10,4,raw(m,5,port+0x10,4)|1|(1u<<22));
            store(m,5,port+0x30,4,1u<<16);store(m,5,8,4,1u<<m->number);
        }
        if(m->pending && m->us>=m->complete_at) {
            m->pending=false;complete(m,true);
        }
        return raw(m,b,r,w);
    }
    if(m->packet && b==m->tfbar && m->command==0xec) {
        if(r==m->base+4*m->stride)return 0x14;
        if(r==m->base+5*m->stride)return 0xeb;
    }
    if((b==m->ctlbar && r==m->ctl) || (b==m->tfbar && r==m->base+7*m->stride)) {
        if(b==m->tfbar && r==m->base+7*m->stride)m->acks++;
        return m->absent[m->selected] ? 0xff : m->status;
    }
    if(b==m->tfbar && r==m->base && w==2) {
        CHECK(m->offset+2<=m->bytes && !m->write && !(m->status&1));
        uint16_t v=m->command==0xec ? fs_rd16(m->id+m->offset) :
            fs_rd16(m->media+(m->lba*512+m->offset)%sizeof(m->media));
        m->offset+=2;if(m->offset==m->bytes)m->status=0x50;
        else if(bad_in(m) && m->offset==(m->bad-m->lba)*512)bad_end(m);
        return v;
    }
    if(b==m->tfbar && r==m->base+m->stride)return m->fault==DEVICE_ERROR ? 4 : m->result_set ? 0x40 : 0;
    if(m->result_set && b==m->tfbar && r>=m->base+3*m->stride && r<=m->base+6*m->stride && !((r-m->base)%m->stride)) {
        /* The result taskfile: HOB in Device Control selects the high bytes
         * (ATA/ATAPI-6 7.9); ServerWorks reads both halves in one 16-bit access. */
        unsigned n=(r-m->base)/m->stride;
        if(n==6)return (unsigned)(0xe0|((m->result>>24)&15));
        uint8_t lo=(uint8_t)(m->result>>(8*(n-3))),hi=(uint8_t)(m->result>>(24+8*(n-3)));
        if(k==SATA_SVW && w==2)return lo|(unsigned)hi<<8;
        return (raw(m,m->ctlbar,m->ctl,1)&0x80) ? hi : lo;
    }
    if(k==SATA_PDC && b==3 && r==0x40) {
        unsigned v=raw(m,b,r,w);store(m,b,r,w,0);return v;
    }
    return raw(m,b,r,w);
}
static void model_write(void *ctx,unsigned b,unsigned r,unsigned w,uint32_t v)
{
    struct model *m=ctx;enum sata_kind k=m->host.id ? m->host.id->kind : SATA_NONE;
    m->writes++;
    if(b==SATA_CONFIG && r==0x92) {CHECK(w==2);m->pcs_writes++;}
    if(k==SATA_NV && b==5 && (r==0x10 || r==0x440)) {store(m,b,r,w,raw(m,b,r,w)&~v);return;}
    if(k==SATA_PDC && b==3 && (r==0x60 || r==0x6c)) {
        store(m,b,r,w,(v&~0xffu)|(raw(m,b,r,w)&~v&0xff));return;
    }
    if(k==SATA_AHCI && b==5) {
        unsigned p=0x100+0x80*m->number;
        if(r==4 && (v&1)) {
            CHECK(raw(m,5,4,4)&0x80000000u); /* AE must precede HR. */
            if(m->qemu && !m->reset_stuck) {
                store(m,5,8,4,0);
                for(unsigned i=0;i<6;i++) {
                    unsigned port=0x100+128*i;
                    store(m,5,port+0x18,4,6);store(m,5,port+0x10,4,0);
                    store(m,5,port+0x14,4,0);store(m,5,port+0x2c,4,0);
                    store(m,5,port+0x20,4,0x7f);store(m,5,port+0x24,4,UINT32_MAX);
                    store(m,5,port+0x28,4,0);store(m,5,port+0x30,4,0);
                    store(m,5,port+0x34,4,0);store(m,5,port+0x38,4,0);
                }
                qemu_reset_port(m);v=0x80000000u;
            }
            if(m->reset_clear_ae && !m->reset_stuck)v&=~0x80000000u;
            store(m,b,r,w,m->reset_stuck ? v : v&~1u);return;
        }
        if(r==4 && !(raw(m,5,4,4)&0x80000000u) && (v&0x80000000u)) {
            m->ae_writes++;
            if(m->ae_hold) {m->ae_hold--;v&=~0x80000000u;}
            store(m,b,r,w,v);return;
        }
        if(r==p+0x18) {
            unsigned old=raw(m,b,r,w);
            if((old&1) && !(v&1)) {
                /* QEMU 9.2 ahci_port_write: ST falling retires CI/SACT. */
                if(raw(m,5,p+0x38,4)&1)m->retired_slots++;
                store(m,5,p+0x38,4,0);store(m,5,p+0x34,4,0);m->pending=false;
                CHECK(!raw(m,5,p+0x38,4) && !raw(m,5,p+0x34,4));
                m->cr_until=m->stop_cr_us ? m->us+m->stop_cr_us : 0;
            }
            if((old&0x10) && !(v&0x10)) {
                CHECK(!(old&0x8000));m->fre_stops++;
                m->fr_until=m->stop_fr_us ? m->us+m->stop_fr_us : 0;
            }
            if(!(old&1) && (v&1))CHECK(!(old&0x8000));
            if(m->qemu) {
                if(!(old&1) && (v&1))CHECK(raw(m,5,p,4)==0x200000);
                if(!(old&0x10) && (v&0x10))CHECK(raw(m,5,p+8,4)==0x200400);
                v&=~(0xfu<<28); /* QEMU masks ICC and engine RO bits. */
            }
            v=(v&~0xc000u)|((v&1) || m->stuck || m->cr_until ? 0x8000 : 0)|
                ((v&0x10) || m->fis_stuck || m->fr_until ? 0x4000 : 0);
            store(m,b,r,w,v);if(m->qemu)qemu_initial_d2h(m);return;
        }
        if(r==p || r==p+4)CHECK(!(raw(m,5,p+0x18,4)&0x8001));
        if(r==p+8 || r==p+12)CHECK(!(raw(m,5,p+0x18,4)&0x4010));
        if(r==p+0x10 || r==8 || r==p+0x30) {
            if(r==p+0x30)m->serr_ack=++m->ack_order;
            else if(r==p+0x10)m->port_ack=++m->ack_order;
            else m->host_ack=++m->ack_order;
            store(m,b,r,w,raw(m,b,r,w)&~v);return;
        }
        if(r==p+0x2c && (v&15)==1) {
            CHECK(!(raw(m,5,p+0x18,4)&0x8001) && (raw(m,5,p+0x18,4)&0x4010)==0x4010);
            m->resets++;
        }
        if(r==p+0x2c && ((v^raw(m,b,r,w))&0xf0))CHECK((v&15)==4);
        if(r==p+0x2c && (raw(m,b,r,w)&15)==1 && !(v&15)) {
            if(m->qemu) {qemu_reset_port(m);store(m,b,r,w,v);return;}
            /* DET reports an online PHY before the signature FIS arrives. */
            m->ready_at=m->us+(m->ready_us ? m->ready_us : 200000);
            store(m,5,p+0x20,4,0x80);store(m,5,p+0x24,4,UINT32_MAX);store(m,5,p+0x38,4,0);
        }
        if(r==p+0x2c) {store(m,b,r,w,v);return;}
        if(r==p+0x38) {
            CHECK((raw(m,5,p+0x18,4)&0x4011)==0x4011);
            CHECK(!m->ready_at); /* no command before reset's D2H */
            store(m,b,r,w,v);
            uint8_t *header=physical(m,raw(m,5,p,4),32);
            CHECK((fs_rd32(header)&31)==5);
            uint8_t *fis=physical(m,fs_rd32(header+8),144);
            CHECK(fis[0]==0x27 && fis[1]==0x80);
            m->low[1]=fis[3];m->low[3]=fis[4];m->low[4]=fis[5];m->low[5]=fis[6];m->low[6]=fis[7];
            m->high[3]=fis[8];m->high[4]=fis[9];m->high[5]=fis[10];m->low[2]=fis[12];m->high[2]=fis[13];
            decode(m,fis[2]);
            CHECK(!(fis[15]) && !fis[11] && !fis[13]);
            CHECK(((fs_rd32(header)>>6)&1)==(unsigned)m->write);
            if(m->bytes) {
                CHECK((fs_rd32(header)>>16)==1 && fs_rd32(fis+128)==0x210000 && fs_rd32(fis+132)==0);
                CHECK((fs_rd32(fis+140)&0x3fffff)+1==m->bytes);
            } else CHECK((fs_rd32(header)>>16)==0 && !fs_rd32(fis+128) && !fs_rd32(fis+140));
            if(m->completion_us && m->fault!=TIMEOUT) {
                m->pending=true;m->complete_at=m->us+m->completion_us;store(m,5,p+0x20,4,0x80);
            } else complete(m,true);
            return;
        }
    }
    if(k==SATA_PDC && b==3 && r==m->base+0x40) {
        uint8_t *packet=physical(m,v,128);
        CHECK(packet[12]==0x36 && packet[14]==0x2e);
        CHECK(fs_rd32(packet+4)==0x200000 && !fs_rd32(packet+8));
        m->seq=packet[2];CHECK(m->seq==m->number+1);
        unsigned at=12,command=0;
        while(at<80) {
            unsigned desc=packet[at++],count=desc>>5,reg=desc&7;
            CHECK(count==1 || count==2);
            if(reg==7) {command=packet[at];break;}
            if((desc&15)!=14) {
                if(count==2)m->high[reg]=packet[at++];
                m->low[reg]=packet[at++];
            } else at+=count;
        }
        _Alignas(4) uint8_t expected[128];bool ext=command==0x25 || command==0x35;
        bool write=command==0xca || command==0x35;
        bool dma=command==0xc8 || command==0x25 || write;
        sata_pdc_oracle(m->low,m->high,command,ext,write,dma,m->selected,expected);
        expected[2]=(uint8_t)m->seq;CHECK(!memcmp(packet,expected,128));
        decode(m,command);complete(m,false);return;
    }
    if(k!=SATA_AHCI && b==m->ctlbar && r==m->ctl) {
            if(!(v&4) && !(v&0x80) && !m->stuck && !m->result_set)m->status=0x50;
            store(m,b,r,w,v);return;
    }
    if(k!=SATA_AHCI && b==m->tfbar) {
        if(r==m->base && w==2) {
            CHECK(m->write && m->offset+2<=m->bytes);
            CHECK(!(m->status&1));
            fs_wr16(m->media+(m->lba*512+m->offset)%sizeof(m->media),(uint16_t)v);
            m->offset+=2;if(m->offset==m->bytes)m->status=0x50;
            else if(bad_in(m) && m->offset==(m->bad-m->lba)*512)bad_end(m);
            return;
        }
        if(r>=m->base && r<=m->base+7*m->stride && !((r-m->base)%m->stride)) {
            unsigned n=(r-m->base)/m->stride;
            if(n==7) {decode(m,v);return;}
            m->high[n]=w==2 ? (uint8_t)(v>>8) : m->low[n];m->low[n]=(uint8_t)v;
            if(n==6)m->selected=(v>>4)&1;
        }
    }
    if((b==4 && r==m->bm+2) || ((k==SATA_SIL || k==SATA_SVW) && b==5 && r==m->bm+2)) {
        store(m,b,r,w,raw(m,b,r,w)&~(v&6));
        if(k==SATA_SIL)store(m,5,m->bm2,4,raw(m,5,m->bm2,4)&~(3u<<17));
        return;
    }
    if((b==4 && r==m->bm) || ((k==SATA_SIL || k==SATA_SVW) && b==5 && r==(k==SATA_SIL ? m->bm2 : m->bm) && w==1)) {
        store(m,b,r,w,v);m->bm_running=(v&1)!=0 || m->stuck;
        if(v&1) {
            m->starts++;m->start_order=++m->order;
            if(m->dma && k!=SATA_SVW)complete(m,false);
        }
        if(k!=SATA_SIL)store(m,k==SATA_SVW ? 5 : 4,m->bm+2,1,(raw(m,k==SATA_SVW ? 5 : 4,m->bm+2,1)&~1u)|(m->bm_running ? 1 : 0));
        else store(m,5,m->bm2,4,(raw(m,5,m->bm2,4)&~(1u<<16))|(m->bm_running ? 1u<<16 : 0));
        return;
    }
    if(b==m->scrbar && r==m->scr+4 && k!=SATA_SIL) {store(m,b,r,w,raw(m,b,r,w)&~v);return;}
    store(m,b,r,w,v);
}
static uint64_t model_now(void *ctx) {return ((struct model *)ctx)->us/1000;}
static int model_delay(void *ctx,unsigned us) {((struct model *)ctx)->us+=us;return 0;}
static void model_start_failed(void *ctx,unsigned port,const char *step,int error,uint64_t waited)
{
    struct model *m=ctx;unsigned b=0x100+0x80*port;
    m->diagnostics++;m->diagnostic_port=port;m->diagnostic_step=step;
    m->diagnostic_error=error;m->diagnostic_wait=waited;
    const unsigned offsets[]={4,0,0x0c,b+0x18,b+0x20,b+0x28,b+0x30,b+0x10,b+0x24,b+0x38};
    for(unsigned i=0;i<ARRAY_SIZE(offsets);i++)m->diagnostic_regs[i]=model_read(m,5,offsets[i],4);
}
static const struct sata_io io={.read=model_read,.write=model_write,.now=model_now,.delay=model_delay,.start_failed=model_start_failed};

static void fixture(struct model *m,unsigned vendor,unsigned device,bool ahci)
{
    memset(m,0,sizeof(*m));
    m->pci=(struct pci_func){.vendor=(uint16_t)vendor,.device=(uint16_t)device,.class_code=1,
        .subclass=ahci ? 6 : 1,.prog_if=ahci ? 1 : 0x85,.command=7,
        .bar={0xd001,0xd101,0xd201,0xd301,0xc001,0xe001},.irq_line=11,.irq_pin=1};
    if(vendor==0x1095 || vendor==0x1166 || ahci)m->pci.bar[5]=0xf0000000;
    if(vendor==0x105a)m->pci.bar[3]=0xf0000000;
    if(vendor==0x10de && device!=0x008e)m->pci.bar[5]=0xf0000000;
    m->tfbar=0;m->stride=1;m->ctlbar=1;m->ctl=2;m->scrbar=5;
    if(vendor==0x1095) {m->tfbar=5;m->ctlbar=5;m->base=0x80;m->ctl=0x8a;m->bm2=0x10;m->scr=0x100;store(m,5,0x104,4,3);}
    else if(vendor==0x1166) {m->tfbar=5;m->ctlbar=5;m->stride=4;m->ctl=0x20;m->bm=0x30;m->scr=0x40;}
    else if(vendor==0x105a) {m->tfbar=3;m->ctlbar=3;m->base=0x200;m->stride=4;m->ctl=0x238;m->scrbar=3;m->scr=0x400;}
    else if(vendor==0x1039) {m->scrbar=SATA_CONFIG;m->scr=0xc0;}
    else if(vendor==0x10b9) {m->scrbar=SATA_CONFIG;m->scr=0x90;}
    else if(vendor==0x1106 && device==0x3249){m->ctl=10;m->ctlbar=0;}
    else if(ahci) {m->scr=0x128;store(m,5,0x124,4,0x101);store(m,5,0,4,3);store(m,5,0x0c,4,15);}
    if(ahci && (device==0x2922 || vendor==0x15ad)) {
        store(m,5,0,4,5);store(m,5,0x0c,4,63); /* q35/VMware: six ports */
    }
    m->status=0x50;m->signature=0x101;
    if(vendor!=0x1095)store(m,m->scrbar,m->scr,4,3);
    if(ahci)store(m,5,0x120,4,0x50);
    for(unsigned i=0;i<sizeof(m->media);i++)m->media[i]=(uint8_t)(i*13+i/512);
    fs_wr16(m->id+98,0x300);fs_wr16(m->id+106,4);fs_wr16(m->id+176,0x7f);
    fs_wr32(m->id+120,128);fs_wr16(m->id+166,0x7400);fs_wr16(m->id+174,0x4000);
    fs_wr32(m->id+200,128);
    const char model[]="HOST SATA MODEL                         ";
    for(unsigned i=0;i<40;i++)m->id[54+(i^1)]=(uint8_t)model[i];
    uint32_t sizes[6]={16,16,16,16,32,4096};
    if(vendor==0x105a)sizes[3]=4096;
    CHECK(!sata_host_plan(&m->host,&m->pci,sizes,&io,m));
    CHECK(!sata_host_configure(&m->host));CHECK(!sata_port_layout(&m->port,&m->host,0));
    CHECK(!sata_port_start(&m->port,m->table,0x200000,m->bounce,0x210000));
}
static void move_port(struct model *m,unsigned n)
{
    CHECK(sata_port_stop(&m->port));m->number=n;
    enum sata_kind k=m->host.id->kind;
    m->tfbar=2*(n&1);m->ctlbar=m->tfbar+1;m->base=0;m->ctl=2;m->bm=8*n;m->scrbar=5;m->scr=0;
    if(k==SATA_SIL) {
        static const unsigned base[]={0x80,0xc0,0x280,0x2c0},bm[]={0,8,0x200,0x208},scr[]={0x100,0x180,0x300,0x380};
        m->tfbar=m->ctlbar=5;m->base=base[n];m->ctl=base[n]+10;m->bm=bm[n];m->bm2=bm[n]+16;m->scr=scr[n];
    } else if(k==SATA_SVW) {m->tfbar=m->ctlbar=5;m->base=256*n;m->ctl=m->base+32;m->bm=m->base+48;m->scr=m->base+64;}
    else if(k==SATA_PDC) {m->tfbar=m->ctlbar=3;m->base=0x200+n*128;m->ctl=m->base+56;m->scrbar=3;m->scr=0x400+n*256;}
    else if(k==SATA_ULI) {m->scrbar=SATA_CONFIG;m->scr=0x90+16*(n<2 ? n : n+2);if(n>=2){m->base=8;m->ctl=6;}}
    else if(k==SATA_SIS) {m->scrbar=SATA_CONFIG;m->scr=0xc0+16*n;}
    else if(k==SATA_NV)m->scr=64*n;
    else if(k==SATA_VIA) {
        if(m->pci.device==0x3249) {m->tfbar=m->ctlbar=n;m->ctl=10;m->scr=64*n;}
        else m->scr=128*n;
    } else if(k==SATA_AHCI) {m->tfbar=5;m->base=0x100+128*n;m->scr=0x128+128*n;store(m,5,0x124+128*n,4,0x101);store(m,5,0x120+128*n,4,0x50);}
    store(m,m->scrbar,m->scr+(k==SATA_SIL ? 4 : 0),4,3);
    CHECK(!sata_port_layout(&m->port,&m->host,n));
    CHECK(!sata_port_start(&m->port,m->table,0x200000,m->bounce,0x210000));
    CHECK(m->port.tf[0].bar==m->tfbar && m->port.tf[0].offset==m->base);
    if(k!=SATA_AHCI)CHECK(m->port.control.bar==m->ctlbar && m->port.control.offset==m->ctl);
}
static void hotplug(struct model *m)
{
    enum sata_kind k=m->host.id->kind;unsigned n=m->number;
    if(m->port.pata)return;
    m->port.frozen=false;m->port.gone=false;
    if(k==SATA_SIL) {store(m,5,m->scr+8,4,1u<<16);store(m,5,m->bm2,4,0x10);}
    else if(k==SATA_NV)store(m,5,(m->pci.device==0x008e || m->pci.device==0x00e3 || m->pci.device==0x00ee) ? 0x10 : 0x440,1,8u<<(4*n));
    else if(k==SATA_VIA && m->pci.device==0x3249)store(m,5,m->scr+4,4,1u<<16);
    else if(k==SATA_PDC && m->pci.device!=0x3371 && m->pci.device!=0x3373 && m->pci.device!=0x3375 && m->pci.device!=0x3376)store(m,3,0x60,4,1u<<n);
    else if(k==SATA_AHCI)store(m,5,0x110+128*n,4,1u<<22);
    else return;
    unsigned commands=m->commands;
    CHECK(sata_port_irq(&m->port) && m->port.gone);
    uint8_t data[512];CHECK(sata_rw(&m->port,0,true,0,1,data,false,true)<0 && m->commands==commands);
}
static void exercise(unsigned vendor,unsigned device,bool ahci,unsigned number,unsigned map)
{
    struct model *m=aligned_alloc(4096,sizeof(*m));CHECK(m!=NULL);if(!m)return;
    fixture(m,vendor,device,ahci);
    if(map)store(m,SATA_CONFIG,0x90,1,map);
    if(number || map)move_port(m,number);
    uint8_t id[512],data[4096],expected[4096];
    int probe=sata_probe(&m->port,0,id);
    if(probe)fprintf(stderr,"probe %04x:%04x result=%d status=%x time=%llu\n",vendor,device,probe,m->status,(unsigned long long)m->us);
    CHECK(!probe && !memcmp(id,m->id,512));
    int mode=sata_set_mode(&m->port,0,id);
    if(mode<0)fprintf(stderr,"mode %04x:%04x error=%d status=%x errors=%x irq=%x\n",vendor,device,mode,m->status,m->port.errors,m->port.irq_status);
    CHECK(mode>=0);
    if(m->port.pata) {
        /* rv-piixmwdma-r2: a Linux ATA_QUIRK_NODMA drive (libata-core.c
         * __ata_dev_quirks "WDC AC32100H" firmware "24.09P07") gets no DMA on a
         * SATA controller's PATA port, refused before any register write (PIO);
         * the unlisted model above got its mode. */
        uint8_t quirk_id[512];memcpy(quirk_id,id,512);
        const char model[]="WDC AC32100H                            ",fw[]="24.09P07";
        for(unsigned i=0;i<40;i++)quirk_id[54+(i^1)]=(uint8_t)model[i];
        for(unsigned i=0;i<8;i++)quirk_id[46+(i^1)]=(uint8_t)fw[i];
        CHECK(ata_id_quirks(quirk_id)==ATA_QUIRK_NODMA && !ata_id_quirks(id));
        unsigned writes=m->writes;
        CHECK(sata_set_mode(&m->port,0,quirk_id)==-FS_EOPNOTSUPP && m->writes==writes);
    }
    if(m->port.units&2) {
        uint8_t peer_id[512];
        CHECK(!sata_identify(&m->port,1,peer_id) && m->selected==1);
        CHECK(sata_set_mode(&m->port,1,peer_id)>=0);
        CHECK(!sata_rw(&m->port,1,true,0,1,data,false,true) && m->selected==1);
    }
    for(unsigned ext=0;ext<2;ext++)for(unsigned dma=0;dma<2;dma++) {
        uint64_t lba=ext ? 0x123456789ull : 7;
        memcpy(expected,m->media+(lba*512)%65536,sizeof(expected));
        CHECK(!sata_rw(&m->port,0,ext,lba,8,data,false,dma));CHECK(!memcmp(data,expected,sizeof(data)));
        CHECK(m->lba==lba);
        for(unsigned i=0;i<sizeof(data);i++)data[i]=(uint8_t)(i^0x5a^ext^dma);
        CHECK(!sata_rw(&m->port,0,ext,lba,8,data,true,dma));
        CHECK(m->lba==lba);
        CHECK(!memcmp(data,m->media+(lba*512)%65536,sizeof(data)));
        CHECK(!sata_flush(&m->port,0,ext));
        if(dma && vendor==0x1166)CHECK(m->start_order<m->command_order);
        if(dma && vendor==0x105a)CHECK(m->prd_entries==2);
    }
    unsigned before=m->commands;
    CHECK(sata_rw(&m->port,0,false,1ull<<28,1,data,false,true)==-FS_EINVAL && m->commands==before);
    m->fault=TIMEOUT;
    CHECK(sata_rw(&m->port,0,true,1,1,data,false,true)==SATA_TIMEOUT);
    CHECK(m->port.frozen && !m->port.active && !m->port.stopped);
    m->fault=GOOD;m->status=0x50;
    CHECK(!sata_recover(&m->port,0,id,model_now(m)+30000));CHECK(!m->port.frozen);
    CHECK(!sata_rw(&m->port,0,true,1,1,data,false,true));
    m->fault=DMA_ERROR;
    CHECK(sata_rw(&m->port,0,true,1,1,data,false,true)==-FS_EIO);
    m->fault=GOOD;m->status=0x50;CHECK(!sata_recover(&m->port,0,id,model_now(m)+30000));
    m->fault=DEVICE_ERROR;
    CHECK(sata_rw(&m->port,0,true,1,1,data,false,true)==-FS_EIO);
    m->fault=GOOD;m->status=0x50;CHECK(!sata_recover(&m->port,0,id,model_now(m)+30000));
    /* fx-ataerr round 2: a bad sector inside a READ/WRITE (PIO and DMA,
     * LBA28 and LBA48): the result taskfile's LBA is reported, the sectors
     * before it crossed the link (a failed DMA read's are copied out of the
     * bounce), moved counts whole PIO blocks or the whole DMA command. */
    for(unsigned ext=0;ext<2;ext++)for(unsigned dma=0;dma<2;dma++)for(unsigned write=0;write<2;write++) {
        uint64_t lba=ext ? 0x123456789ull : 7;
        m->fault=BAD_SECTOR;m->bad=lba+5;
        uint8_t before_bad[512];memcpy(before_bad,m->media+((lba+5)*512)%65536,512);
        memcpy(expected,m->media+(lba*512)%65536,sizeof(expected));
        if(write)for(unsigned i=0;i<sizeof(data);i++)data[i]=(uint8_t)(i^0xc3^ext^dma);
        else memset(data,0,sizeof(data));
        int e=sata_rw(&m->port,0,ext,lba,8,data,write,dma);
#ifndef SATA_ROUND1_SOURCES
        CHECK(e==-FS_EIO && m->port.lba_valid && m->port.lba==lba+5 && m->port.error==0x40);
        CHECK(m->port.moved==(dma || ahci ? 8u : 5u));
#else
        CHECK(e==-FS_EIO && !"round-1 transport: no result taskfile LBA");
#endif
        if(write)CHECK(!memcmp(m->media+(lba*512)%65536,data,5*512) && !memcmp(m->media+((lba+5)*512)%65536,before_bad,512));
        else CHECK(!memcmp(data,expected,5*512));
        m->fault=GOOD;m->status=0x50;CHECK(!sata_recover(&m->port,0,id,model_now(m)+30000));
        CHECK(!sata_rw(&m->port,0,ext,lba,8,data,false,dma));
#ifndef SATA_ROUND1_SOURCES
        CHECK(!m->port.lba_valid);
#endif
    }
    /* A good reset that finds another disk is SATA_CHANGED (-ENODEV); a
     * reset that fails is SATA_RESET_FAILED ("reset failed, giving up"). */
    m->id[20]^=1;m->port.frozen=true;
    CHECK(sata_recover(&m->port,0,id,model_now(m)+30000)==SATA_CHANGED && m->port.frozen);
    m->id[20]^=1;
    if(!ahci && !m->port.pata) {
        m->absent[0]=true;
        CHECK(sata_recover(&m->port,0,id,model_now(m)+30000)==SATA_RESET_FAILED && m->port.frozen);
        m->absent[0]=false;m->status=0x50;
    }
    CHECK(!sata_recover(&m->port,0,id,model_now(m)+30000) && !m->port.frozen);
    hotplug(m);
    fprintf(stderr,"%s %04x:%04x port %u: identify, PIO/DMA LBA28/48 R/W/flush, range, recovery, identity/hotplug\n",
        m->host.id->name,vendor,device,number);
    free(m);
}
static void refusals(void)
{
    struct model *m=aligned_alloc(4096,sizeof(*m));CHECK(m!=NULL);if(!m)return;
    fixture(m,0x1095,0x3112,false);
    unsigned before=m->writes;uint32_t sizes[6]={16,16,16,16,32,4096};
    struct pci_func bad=m->pci;struct sata_host host;
    bad.bar[5]=0xf0000004; /* unsupported 64-bit memory BAR */
    CHECK(sata_host_plan(&host,&bad,sizes,&io,m)==-FS_EINVAL && m->writes==before);
    bad=m->pci;bad.command=1;
    CHECK(sata_host_plan(&host,&bad,sizes,&io,m)==-FS_EINVAL && m->writes==before);
    sizes[5]=128;
    CHECK(sata_host_plan(&host,&m->pci,sizes,&io,m)==-FS_EINVAL && m->writes==before);
    CHECK(sata_port_start(&m->port,m->table,0x210000,m->bounce,0x210000)==-FS_EINVAL && m->writes==before);
    uint8_t data[512];CHECK(sata_rw(NULL,0,false,0,1,data,false,true)==-FS_EINVAL);
    CHECK(sata_identify(NULL,0,data)==-FS_EINVAL && sata_identify(&m->port,0,NULL)==-FS_EINVAL);
    m->stuck=true;
    CHECK(!sata_port_stop(&m->port));
    fixture(m,0x8086,0x24d1,false);store(m,SATA_CONFIG,0x90,1,2);m->host.configured=false;before=m->writes;
    CHECK(sata_host_configure(&m->host)==-FS_EINVAL && m->writes==before); /* reserved map: no PCS mutation */
    fixture(m,0x8086,0x2652,true);m->host.configured=false;m->reset_stuck=true;
    CHECK(sata_host_configure(&m->host)==SATA_TIMEOUT && m->host.failed);
    bad=m->pci;bad.subclass=4;
    CHECK(!sata_match(&bad)); /* RAID personality is never converted to AHCI */
    fixture(m,0x8086,0x24d1,false);m->packet=true;
    uint8_t id[512];CHECK(sata_probe(&m->port,0,id)==SATA_PACKET && !m->port.frozen);
    fixture(m,0x8086,0x2652,true);m->ready_stuck=true;
    CHECK(sata_probe(&m->port,0,id)==SATA_TIMEOUT && !m->commands);
    free(m);
    puts("PASS SATA refusals: BAR type/size/decode, DMA alias, null request, stuck stop/reset/readiness and reserved/RAID modes");
}
static void compatibility_ports(void)
{
    struct model *m=aligned_alloc(4096,sizeof(*m));CHECK(m!=NULL);if(!m)return;
    for(unsigned n=0;n<2;n++) {
        fixture(m,0x8086,0x24d1,false);m->pci.prog_if=0x80;
        uint32_t sizes[6]={0,0,0,0,32,0};
        CHECK(!sata_host_plan(&m->host,&m->pci,sizes,&io,m));
        CHECK(!m->host.required[0] && !m->host.required[1] && !m->host.required[2] && !m->host.required[3]);
        CHECK(!sata_host_configure(&m->host));m->number=n;m->bm=8*n;
        m->tfbar=m->ctlbar=SATA_LEGACY;m->base=n ? 0x170 : 0x1f0;m->ctl=n ? 0x376 : 0x3f6;
        CHECK(!sata_port_layout(&m->port,&m->host,n));
        CHECK(m->port.tf[0].bar==SATA_LEGACY && m->port.tf[0].offset==m->base && m->port.control.offset==m->ctl);
        CHECK(!sata_port_start(&m->port,m->table,0x200000,m->bounce,0x210000));
        uint8_t id[512],data[512];
        CHECK(!sata_probe(&m->port,0,id) && sata_set_mode(&m->port,0,id)>=0);
        CHECK(!sata_rw(&m->port,0,true,0,1,data,false,true) && !memcmp(data,m->media,512));
    }
    free(m);puts("PASS ICH compatibility ports: legacy taskfiles, PIO identify and DMA on both channels");
}
static void ahci_inventory_and_pcs(void)
{
    unsigned before=failures;
    struct model *m=aligned_alloc(4096,sizeof(*m));CHECK(m);if(!m)return;
    /* Linux v6.12's two board_ahci_pcs_quirk assignments in this review;
     * same IDs at other vendors and other Intel IDs get no new quirk. */
    const unsigned chips[][3]={{0x8086,0x2922,1},{0x8086,0x2829,1},
        {0x15ad,0x2922,0},{0x15ad,0x2829,0},{0x8086,0x1234,0},{0x8086,0x2652,0}};
    for(unsigned i=0;i<sizeof(chips)/sizeof(chips[0]);i++) {
        fixture(m,chips[i][0],chips[i][1],true);
        m->host.configured=false;m->pcs_reads=m->pcs_writes=0;
        store(m,5,0,4,5);store(m,5,0x0c,4,0x25);
        store(m,SATA_CONFIG,0x91,1,0x6a);store(m,SATA_CONFIG,0x92,2,0xa500);store(m,SATA_CONFIG,0x94,1,0x5b);
        CHECK(!sata_host_configure(&m->host));
        CHECK(m->host.ports==6 && m->host.implemented==0x25);
        CHECK(raw(m,SATA_CONFIG,0x92,2)==(chips[i][2] ? 0xa525u : 0xa500u));
        CHECK(m->pcs_reads==chips[i][2] && m->pcs_writes==chips[i][2]);
        CHECK(raw(m,SATA_CONFIG,0x91,1)==0x6a && raw(m,SATA_CONFIG,0x94,1)==0x5b);
        /* Firmware already enabled every PI bit: no PCS write. */
        m->host.configured=false;m->pcs_reads=m->pcs_writes=0;store(m,SATA_CONFIG,0x92,2,0xa525);
        CHECK(!sata_host_configure(&m->host) && !m->pcs_writes);
        CHECK(m->pcs_reads==chips[i][2] && raw(m,SATA_CONFIG,0x92,2)==0xa525);
    }
    fixture(m,0x15ad,0x07e0,true);m->host.configured=false;
    store(m,5,0,4,5);store(m,5,0x0c,4,(1u<<2)|(1u<<29));
    CHECK(!sata_host_configure(&m->host));
    CHECK(m->host.ports==30 && m->host.implemented==((1u<<2)|(1u<<29)));
    m->host.configured=false;m->host.bar_bytes[5]=8192;
    store(m,5,0,4,31);store(m,5,0x0c,4,UINT32_MAX);
    CHECK(!sata_host_configure(&m->host) && m->host.ports==32 && m->host.implemented==UINT32_MAX);
    m->host.configured=false;m->host.bar_bytes[5]=512;
    unsigned writes=m->writes;
    CHECK(sata_host_configure(&m->host)==-FS_EINVAL && m->writes==writes);
    free(m);
    printf("%s AHCI PI extent and Intel 2922/2829 PCS: sparse ports, 32-bit PI, word access, preserved bits, idempotence, exact IDs\n",
        failures==before ? "PASS" : "FAIL");
}
static void ahci_eh_regressions(void)
{
    unsigned before=failures;
    struct model *m=aligned_alloc(4096,sizeof(*m));CHECK(m);if(!m)return;
    for(unsigned port=0;port<=5;port+=5) {
        fixture(m,0x8086,0x2922,true);if(port)move_port(m,port);
        unsigned b=0x100+0x80*port;
        uint8_t id[512],data[512];
        CHECK(!sata_probe(&m->port,0,id));
        /* More commands than the guest's first-boot failure, including
         * asynchronous data and no-data commands, PIO and DMA, both FLUSHes.
         * The PIO D2H is stale ERR while E_Status is clean and PxTFD.DRQ
         * remains set: only ahci_qc_fill_rtf's PIO rule may complete it. */
        m->completion_us=2000;m->pio_tfd_drq=true;
        m->table[1024+0x42]=0x51;m->table[1024+0x43]=4;
        for(unsigned n=0;n<600;n++) {
            CHECK(!sata_rw(&m->port,0,n&1,7,1,data,false,false));
            CHECK(m->port.status==0x50 && !m->port.error && !m->port.err_mask);
            CHECK(!sata_rw(&m->port,0,n&1,7,1,data,true,true));
            CHECK(!sata_flush(&m->port,0,n&1));
            CHECK(m->port.command==((n&1) ? 0xea : 0xe7));
        }
        /* Device error: receive taskfile, SError acknowledgement, ST-only
         * restart (no COMRESET or FRE interruption), then ordinary I/O. */
        unsigned retained=m->retained_slots,retired=m->retired_slots;
        m->fault=BAD_SECTOR;m->bad=7;store(m,5,b+0x30,4,1u<<8);
        CHECK(sata_rw(&m->port,0,true,7,1,data,false,true)==-FS_EIO);
        CHECK(m->retained_slots==retained+1 && m->retired_slots==retired+1 && !raw(m,5,b+0x38,4));
        CHECK(m->port.command==0x25 && m->port.issued && m->port.error==0x40 && !raw(m,5,b+0x30,4));
        CHECK(m->port.err_mask==ATA_AC_DEV && !m->port.eh_reset);
        CHECK(m->port.irq_status&(1u<<30));
        CHECK(m->port_ack<m->serr_ack && m->serr_ack<m->host_ack);
        unsigned fre=m->fre_stops,resets=m->resets;
        m->fault=GOOD;m->stop_cr_us=3000;
        CHECK(!sata_thaw(&m->port) && m->fre_stops==fre && m->resets==resets);
        CHECK(!sata_flush(&m->port,0,true));
        /* An error IRQ may already have been consumed by the IRQ handler.
         * D2H (not a stale clean PxTFD) supplies FLUSH's actual error. */
        m->fault=DEVICE_ERROR;m->irq_dispatch=m->stale_tfd=true;
        retained=m->retained_slots;retired=m->retired_slots;
        CHECK(sata_flush(&m->port,0,true)==-FS_EIO && m->port.command==0xea && m->port.issued);
        CHECK(m->retained_slots==retained+1 && m->retired_slots==retired+1 && !raw(m,5,b+0x38,4));
        CHECK(m->port.status==0x51 && m->port.error==4 && m->port.err_mask==ATA_AC_DEV);
        m->fault=GOOD;m->stale_tfd=false;CHECK(!sata_thaw(&m->port));
        const uint32_t irqs[]={1u<<4,1u<<29,1u<<28,1u<<27};
        const uint32_t masks[]={ATA_AC_HSM,ATA_AC_HOST_BUS,ATA_AC_HOST_BUS,ATA_AC_ATA_BUS};
        for(unsigned i=0;i<ARRAY_SIZE(irqs);i++) {
            m->inject_irq=irqs[i];store(m,5,b+0x30,4,1u<<8);
            CHECK(sata_flush(&m->port,0,false)==-FS_EIO && m->port.command==0xe7);
            CHECK(m->port.err_mask==masks[i] && !raw(m,5,b+0x30,4));
            CHECK(m->port.eh_reset); /* HBUS_DATA also requests EH_RESET */
            m->inject_irq=0;CHECK(!sata_recover(&m->port,0,id,model_now(m)+30000));
        }
        m->irq_dispatch=false;resets=m->resets;
        /* A frozen software request with the engine still running and CI
         * outstanding. CR takes time to clear. DET=3 precedes the D2H by
         * 1.2 s, and the previous command's taskfile must not count as ready. */
        m->port.frozen=true;store(m,5,b+0x38,4,1);store(m,5,b+0x34,4,1);
        m->ready_us=1200000;retired=m->retired_slots;
        CHECK(!sata_recover(&m->port,0,id,model_now(m)+30000));
        CHECK(m->retired_slots==retired+1);
        CHECK(!m->port.frozen && !m->port.stopped && !m->ready_at);
        CHECK(m->resets==resets+1 && m->fre_stops==fre && !raw(m,5,b+0x34,4));
        CHECK((raw(m,5,b+0x18,4)&0xc011)==0xc011 && raw(m,5,b+0x14,4));
        CHECK(!raw(m,5,b+0x30,4) && !raw(m,5,b+0x10,4));
        /* A PHY that never sends its D2H must fail reset without issuing
         * IDENTIFY; a subsequent reset can recover the same port. */
        m->ready_stuck=true;m->port.frozen=true;unsigned commands=m->commands;
        const unsigned budgets[]={10000,10000,35000,5000};
        for(unsigned attempt=0;attempt<ARRAY_SIZE(budgets);attempt++) {
            uint64_t deadline=model_now(m)+budgets[attempt];
            CHECK(sata_recover(&m->port,0,id,deadline)==SATA_RESET_FAILED);
            CHECK(model_now(m)==deadline); /* no fresh 30 s after debounce */
            CHECK(m->commands==commands && m->port.frozen && !m->port.stopped);
        }
        m->ready_stuck=false;CHECK(!sata_recover(&m->port,0,id,model_now(m)+30000));
        /* Time spent stopping CR and debouncing consumes the same budget,
         * including when the PHY itself never becomes ready. */
        store(m,5,b+0x28,4,1);m->port.frozen=true;
        uint64_t deadline=model_now(m)+1000;commands=m->commands;
        CHECK(sata_recover(&m->port,0,id,deadline)==SATA_RESET_FAILED);
        CHECK(model_now(m)==deadline && m->commands==commands);
        store(m,5,b+0x28,4,3);
        /* The 35 s attempt must also allow readiness later than 30 s. */
        m->ready_us=32000000;m->port.frozen=true;uint64_t begin=model_now(m);
        CHECK(!sata_recover(&m->port,0,id,begin+35000));
        CHECK(model_now(m)>=begin+32000 && model_now(m)<begin+35000);
        m->ready_us=1200000;
        /* Nonstandard count/LBA-low bytes still describe the same ATA disk.
         * IDENTIFY, rather than the reset signature, guards identity. */
        const uint32_t ata_signatures[]={0,0x1234,0xffff};
        for(unsigned i=0;i<ARRAY_SIZE(ata_signatures);i++) {
            m->signature=ata_signatures[i];m->port.frozen=true;commands=m->commands;
            CHECK(!sata_recover(&m->port,0,id,model_now(m)+10000));
            CHECK(m->commands>commands && !m->port.frozen);
        }
        m->id[20]^=1;m->port.frozen=true;commands=m->commands;
        CHECK(sata_recover(&m->port,0,id,model_now(m)+10000)==SATA_CHANGED);
        CHECK(m->commands==commands+1 && m->port.frozen);m->id[20]^=1;
        const uint32_t other_signatures[]={0xeb141234,0x96690101,0xc33c0000,0xabcdffff,0x12340101,UINT32_MAX};
        for(unsigned i=0;i<ARRAY_SIZE(other_signatures);i++) {
            m->signature=other_signatures[i];commands=m->commands;
            CHECK(sata_recover(&m->port,0,id,model_now(m)+10000)==SATA_CHANGED);
            CHECK(m->commands==commands && m->port.frozen);
            CHECK(sata_probe(&m->port,0,data)==-FS_EOPNOTSUPP && m->commands==commands);
        }
        m->signature=0x1234;
        CHECK(!sata_probe(&m->port,0,id));
        m->signature=0x101;
        /* Speed down records policy now, applies SPD only with DET=4 at
         * the next reset, and retains the limit on following resets. */
        store(m,5,b+0x28,4,0x23);
        uint32_t sctl=raw(m,5,b+0x2c,4);
        CHECK(!sata_down_spd_limit(&m->port,0) && raw(m,5,b+0x2c,4)==sctl);
        m->port.frozen=true;CHECK(!sata_recover(&m->port,0,id,model_now(m)+30000));
        CHECK((raw(m,5,b+0x2c,4)&0xff)==0x10);
        m->port.frozen=true;CHECK(!sata_recover(&m->port,0,id,model_now(m)+30000));
        CHECK((raw(m,5,b+0x2c,4)&0xff)==0x10);
        /* Full power/shutdown stop waits for CR before FRE, then FR. */
        m->stop_fr_us=4000;begin=m->us;
        CHECK(sata_port_stop(&m->port) && m->us>=begin+7000);
        CHECK(!(raw(m,5,b+0x18,4)&0xc011) && m->fre_stops==fre+1);
    }
    /* A real stop failure is contained: no COMRESET/restart, no freed or
     * replaced DMA buffers. FR failure blocks a full stop as well. */
    fixture(m,0x8086,0x2922,true);m->stuck=true;m->port.frozen=true;
    uint8_t id[512];memcpy(id,m->id,512);unsigned commands=m->commands;
    CHECK(sata_recover(&m->port,0,id,model_now(m)+30000)==-FS_EIO && m->port.stopped);
    CHECK(!m->resets && m->commands==commands && !(raw(m,5,0x118,4)&1) && !m->fre_stops);
    fixture(m,0x8086,0x2922,true);m->stuck=true;
    CHECK(sata_probe(&m->port,0,id)==-FS_EIO && m->port.stopped && !m->resets);
    CHECK(!(raw(m,5,0x118,4)&1));
    fixture(m,0x8086,0x2922,true);m->stuck=true;m->port.frozen=true;
    CHECK(sata_thaw(&m->port)==-FS_EIO && m->port.stopped && !(raw(m,5,0x118,4)&1));
    fixture(m,0x8086,0x2922,true);m->fis_stuck=true;
    CHECK(!sata_port_stop(&m->port));
    /* A new command rejected by a still-active slot names itself, not
     * the prior READ DMA EXT, and is explicitly recorded as unissued. */
    fixture(m,0x8086,0x2922,true);m->port.command=0x25;
    store(m,5,0x120,4,0x80);store(m,5,0x138,4,1);commands=m->commands;
    CHECK(sata_flush(&m->port,0,true)==-FS_EIO && m->commands==commands);
    CHECK(m->port.command==0xea && !m->port.issued && m->port.status==0x80);
    free(m);
    printf("%s fx-ahcieh: asynchronous data/FLUSH, PIO E_Status, retained error slots, running-engine hardreset, absolute EH deadlines, LBA-mid/high classification, SPD and CR/FR fences\n",
           failures==before ? "PASS" : "FAIL");
}
static void ahci_qemu_start(void)
{
    unsigned before=failures;
    struct model *m=aligned_alloc(4096,sizeof(*m));CHECK(m);if(!m)return;
    for(unsigned port=0;port<=5;port+=5) {
        fixture(m,0x8086,0x2922,true);if(port)move_port(m,port);
        CHECK(sata_port_stop(&m->port));
        memset(m->regs,0,sizeof(m->regs));m->qemu=true;m->commands=m->resets=0;
        m->host.configured=false;
        /* ahci_reg_init: 6 ports, 32 slots, Gen1, NCQ, SAM, 64-bit DMA. */
        store(m,5,0,4,0xc0141f05);store(m,5,0x0c,4,0x3f);
        store(m,5,0x10,4,0x10000);store(m,5,4,4,0x80000000u);
        CHECK(!sata_host_configure(&m->host));
        unsigned b=0x100+128*port;
        CHECK(raw(m,5,4,4)==0x80000000u && raw(m,5,b+0x18,4)==6);
        CHECK(raw(m,5,b+0x20,4)==0x7f && raw(m,5,b+0x24,4)==UINT32_MAX);
        CHECK(raw(m,5,b+0x28,4)==0x113 && !m->initial_d2h);
        CHECK(!sata_port_layout(&m->port,&m->host,port));
        CHECK(!sata_port_start(&m->port,m->table,0x200000,m->bounce,0x210000));
        CHECK((raw(m,5,b+0x18,4)&0xc011)==0xc011 && m->initial_d2h);
        CHECK(raw(m,5,b+0x24,4)==0x101 && raw(m,5,b+0x20,4)==0x130);
        uint8_t id[512],data[512];
        int e=sata_probe(&m->port,0,id);
        CHECK(e==0);
        if(e) {
            fprintf(stderr,"ich9-ahci port=%u failed IDENTIFY: result=%d CI=%08x TFD=%08x PIO.E_Status=%02x D2H.status=%02x\n",
                port,e,raw(m,5,b+0x38,4),raw(m,5,b+0x20,4),m->table[1024+0x20+15],m->table[1024+0x40+2]);
            continue;
        }
        CHECK(m->resets==1 && m->commands==1 && !memcmp(id,m->id,512));
        CHECK(m->port.status==0x58 && !m->port.err_mask && m->table[1024+0x42]==0x50);
        m->completion_us=2000;
        CHECK(!sata_rw(&m->port,0,true,7,1,data,false,true));
        CHECK(!memcmp(data,m->media+7*512,512));
        memset(data,0xa7,512);
        CHECK(!sata_rw(&m->port,0,true,7,1,data,true,true));
        CHECK(!memcmp(data,m->media+7*512,512));
        CHECK(!sata_flush(&m->port,0,true));
        CHECK(m->commands==4 && !raw(m,5,b+0x38,4) && !m->diagnostics);
        CHECK(sata_port_stop(&m->port) && !(raw(m,5,b+0x18,4)&0xc011));
    }
    free(m);
    printf("%s fx-ahciqemu: QEMU 11.1.4 reset, CR/FR, initial signature, IDENTIFY PIO/D2H, sector read/write/FLUSH on ports 0/5\n",
        failures==before ? "PASS" : "FAIL");
}
static void ahci_start_failures(void)
{
    unsigned before=failures;
    struct model *m=aligned_alloc(4096,sizeof(*m));CHECK(m);if(!m)return;
    fixture(m,0x8086,0x2922,true);
    m->host.configured=false;m->reset_clear_ae=true;m->ae_hold=2;m->ae_writes=0;
    store(m,5,4,4,0);uint64_t begin=m->us;
    CHECK(!sata_host_configure(&m->host));
    CHECK(m->ae_writes==4 && m->us-begin==20000 && !m->diagnostics);
    fixture(m,0x8086,0x2922,true);
    m->host.configured=false;m->ae_hold=5;m->ae_writes=0;store(m,5,4,4,0);
    CHECK(sata_host_configure(&m->host)==SATA_TIMEOUT && m->ae_writes==5);
    CHECK(m->diagnostics==6 && !strcmp(m->diagnostic_step,"enable-ae") && m->diagnostic_wait==50);
    fixture(m,0x8086,0x2922,true);m->host.configured=false;m->reset_stuck=true;
    CHECK(sata_host_configure(&m->host)==SATA_TIMEOUT);
    CHECK(m->diagnostics==6 && !strcmp(m->diagnostic_step,"host-reset") && m->diagnostic_wait==1000);
    CHECK(m->diagnostic_regs[0]&1); /* captured before owner containment */
    fixture(m,0x8086,0x2922,true);m->stuck=true;
    CHECK(sata_port_start(&m->port,m->table,0x200000,m->bounce,0x210000)==-FS_EIO);
    CHECK(m->diagnostics==1 && !strcmp(m->diagnostic_step,"stop-cr") && m->diagnostic_wait==500);
    CHECK(m->diagnostic_error==SATA_TIMEOUT && (m->diagnostic_regs[3]&0x8000));
    CHECK(!sata_port_stop(&m->port) && m->diagnostics==1); /* one per port */
    fixture(m,0x8086,0x2922,true);m->fis_stuck=true;
    CHECK(sata_port_start(&m->port,m->table,0x200000,m->bounce,0x210000)==-FS_EIO);
    CHECK(m->diagnostics==1 && !strcmp(m->diagnostic_step,"stop-fr") && m->diagnostic_wait==1000);
    CHECK((m->diagnostic_regs[3]&0xc000)==0x4000);
    uint8_t id[512];
    fixture(m,0x8086,0x2922,true);store(m,5,0x128,4,1);
    CHECK(sata_probe(&m->port,0,id)==SATA_TIMEOUT);
    CHECK(m->diagnostics==1 && !strcmp(m->diagnostic_step,"link-reset") && m->diagnostic_wait==5201);
    fixture(m,0x8086,0x2922,true);m->ready_stuck=true;
    CHECK(sata_probe(&m->port,0,id)==SATA_TIMEOUT);
    CHECK(m->diagnostics==1 && !strcmp(m->diagnostic_step,"tfd-ready") && m->diagnostic_wait==29694);
    CHECK(m->diagnostic_regs[4]==0x80 && m->diagnostic_regs[8]==UINT32_MAX && !m->commands);
    fixture(m,0x8086,0x2922,true);m->signature=0xeb140101;
    CHECK(sata_probe(&m->port,0,id)==-FS_EOPNOTSUPP);
    CHECK(m->diagnostics==1 && !strcmp(m->diagnostic_step,"signature") && m->diagnostic_regs[8]==0xeb140101);
    fixture(m,0x8086,0x2922,true);m->fault=TIMEOUT;
    CHECK(sata_probe(&m->port,0,id)==SATA_TIMEOUT);
    CHECK(m->diagnostics==1 && !strcmp(m->diagnostic_step,"identify") && m->diagnostic_wait==30000);
    CHECK(m->diagnostic_regs[9]==1 && (m->diagnostic_regs[3]&1)); /* before ST cleanup */
    fixture(m,0x8086,0x2922,true);m->fault=DEVICE_ERROR;
    CHECK(sata_probe(&m->port,0,id)==-FS_EIO);
    CHECK(m->diagnostics==1 && !strcmp(m->diagnostic_step,"identify") && !m->diagnostic_wait);
    CHECK(m->port.err_mask==ATA_AC_DEV && m->diagnostic_regs[4]==0x451 && m->diagnostic_regs[9]==1);
    free(m);
    printf("%s AHCI start failures: AE retries/re-enable, host reset, CR/FR, PHY, readiness, signature, IDENTIFY, wait times and one snapshot per port\n",
        failures==before ? "PASS" : "FAIL");
}
int main(int argc,char **argv)
{
    ahci_qemu_start();
    if(argc==2 && !strcmp(argv[1],"--ahciqemu"))return failures ? 1 : 0;
    ahci_start_failures();
    ahci_eh_regressions();
    if(argc==2 && !strcmp(argv[1],"--ahcieh"))return failures ? 1 : 0;
    ahci_inventory_and_pcs();
    /* Class-only AHCI: ICH9/q35, VirtualBox and VMware, including port 5.
     * Unsupported RAID/IDE functions must not inherit the generic match. */
    const unsigned generic[][3]={{0x8086,0x2922,6},{0x8086,0x2829,4},{0x15ad,0x07e0,6},{0x1234,0x5678,4}};
    for(unsigned i=0;i<sizeof(generic)/sizeof(generic[0]);i++) {
        struct pci_func pci={.vendor=generic[i][0],.device=generic[i][1],.class_code=1,.subclass=6,.prog_if=1};
        const struct sata_id *id=sata_match(&pci);
        CHECK(id && id->kind==SATA_AHCI && !id->vendor);
        pci.prog_if=0;CHECK(!sata_match(&pci));pci.prog_if=1;
        pci.subclass=4;CHECK(!sata_match(&pci));pci.subclass=6;
        pci.class_code=2;CHECK(!sata_match(&pci));pci.class_code=1;
        pci.header_type=1;CHECK(!sata_match(&pci));
        for(unsigned n=0;n<generic[i][2];n++)exercise(generic[i][0],generic[i][1],true,n,0);
    }
    for(unsigned i=0;sata_id_at(i);i++) {
        const struct sata_id *id=sata_id_at(i);bool ahci=id->kind==SATA_AHCI;
        struct pci_func pci={.vendor=id->vendor,.device=id->device,.class_code=1,
            .subclass=ahci ? 6 : 1,.prog_if=ahci ? 1 : 0x85};
        CHECK(sata_match(&pci)==id);
        for(unsigned n=0;n<id->ports;n++) {
            if(id->kind==SATA_ICH && id->device==0x2653 && n==1)continue; /* NA/NA in the donor's map 00 */
            exercise(id->vendor,id->device,ahci,n,0);
        }
    }
    /* Both combined orientations, and both Intel generation maps. */
    exercise(0x8086,0x24d1,false,1,4);exercise(0x8086,0x24d1,false,0,6);
    exercise(0x8086,0x2651,false,0,1);exercise(0x8086,0x2651,false,1,2);
    exercise(0x1039,0x0180,false,1,0x10);exercise(0x1039,0x0180,false,0,0x30);
    refusals();
    compatibility_ports();
    printf("sata controller models: %s (%u failures)\n",failures ? "FAIL" : "PASS",failures);
    return failures ? 1 : 0;
}
