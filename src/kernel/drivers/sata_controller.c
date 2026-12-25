/* Linux v6.12 libata controller sequences adapted to the private I/O seam.
 * Donor files, authors and exact pins: third_party/linux-sata/UPSTREAM.json.
 * Adaptations are enumerated in docs/design/sata-libata.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/ata_chipset.h>
#include <ciuki/ata_eh.h>
#include "sata_controller.h"
#include "../fs/fs_port.h"

static const struct sata_id sata_ids[] = {
    {0x1095,0x3112,SATA_SIL,2,"sata_sil"},
    {0x1095,0x3512,SATA_SIL,2,"sata_sil"},
    {0x1095,0x3114,SATA_SIL,4,"sata_sil"},
    {0x1106,0x3149,SATA_VIA,2,"sata_via"},
    {0x1106,0x3249,SATA_VIA,3,"sata_via"},
    {0x10de,0x008e,SATA_NV,2,"sata_nv"},
    {0x10de,0x00e3,SATA_NV,2,"sata_nv"},
    {0x10de,0x00ee,SATA_NV,2,"sata_nv"},
    {0x10de,0x0054,SATA_NV,2,"sata_nv"},
    {0x10de,0x0055,SATA_NV,2,"sata_nv"},
    {0x10de,0x0036,SATA_NV,2,"sata_nv"},
    {0x10de,0x003e,SATA_NV,2,"sata_nv"},
    {0x1039,0x0180,SATA_SIS,2,"sata_sis"},
    {0x1039,0x0181,SATA_SIS,2,"sata_sis"},
    {0x10b9,0x5287,SATA_ULI,4,"sata_uli"},
    {0x10b9,0x5289,SATA_ULI,2,"sata_uli"},
    {0x1166,0x0240,SATA_SVW,4,"sata_svw"},
    {0x105a,0x3371,SATA_PDC,3,"sata_promise"},
    {0x105a,0x3373,SATA_PDC,3,"sata_promise"},
    {0x105a,0x3375,SATA_PDC,3,"sata_promise"},
    {0x105a,0x3376,SATA_PDC,3,"sata_promise"},
    {0x105a,0x3570,SATA_PDC,3,"sata_promise"},
    {0x105a,0x3571,SATA_PDC,3,"sata_promise"},
    {0x105a,0x3574,SATA_PDC,3,"sata_promise"},
    {0x105a,0x3577,SATA_PDC,3,"sata_promise"},
    {0x105a,0x3d73,SATA_PDC,3,"sata_promise"},
    {0x105a,0x3d75,SATA_PDC,3,"sata_promise"},
    {0x8086,0x24d1,SATA_ICH,2,"ata_piix-sata"},
    {0x8086,0x24df,SATA_ICH,2,"ata_piix-sata"},
    {0x8086,0x25a3,SATA_ICH,2,"ata_piix-sata"},
    {0x8086,0x25b0,SATA_ICH,2,"ata_piix-sata"},
    {0x8086,0x2651,SATA_ICH,2,"ata_piix-sata"},
    {0x8086,0x2652,SATA_ICH,2,"ata_piix-sata"},
    {0x8086,0x2653,SATA_ICH,2,"ata_piix-sata"},
    {0x8086,0x2652,SATA_AHCI,4,"ahci"},
    {0x8086,0x2653,SATA_AHCI,4,"ahci"},
    {0x8086,0x27c1,SATA_AHCI,4,"ahci"},
    {0x8086,0x27c5,SATA_AHCI,4,"ahci"},
};
/* Linux v6.12 drivers/ata/ahci.c, ahci_pci_tbl's final class entry.
 * Chip-specific entries above retain their transport and quirks. */
static const struct sata_id generic_ahci={0,0,SATA_AHCI,32,"ahci"};
const struct sata_id *sata_id_at(unsigned n) {return n<ARRAY_SIZE(sata_ids) ? &sata_ids[n] : NULL;}
const struct sata_id *sata_match(const struct pci_func *p)
{
    if(!p || p->class_code!=1 || (p->header_type&0x7f)) return NULL;
    for(unsigned i=0;i<ARRAY_SIZE(sata_ids);i++) {
        const struct sata_id *id=&sata_ids[i];
        if(p->vendor!=id->vendor || p->device!=id->device) continue;
        bool ahci=p->subclass==6 && p->prog_if==1;
        if((id->kind==SATA_AHCI)!=ahci) continue;
        if(id->kind==SATA_ICH && p->subclass!=1) continue;
        if(id->kind!=SATA_AHCI && p->subclass!=1 && p->subclass!=4 && p->subclass!=0x80) continue;
        return id;
    }
    return p->subclass==6 && p->prog_if==1 ? &generic_ahci : NULL;
}
static uint32_t rd(struct sata_host *h, unsigned b, unsigned r, unsigned w)
{ return h->io->read(h->ctx,b,r,w); }
static void wr(struct sata_host *h, unsigned b, unsigned r, unsigned w, uint32_t v)
{ h->io->write(h->ctx,b,r,w,v); }
static uint32_t pr(struct sata_port *p, struct sata_reg r, unsigned w)
{ return rd(p->host,r.bar,r.offset,w); }
static void pw(struct sata_port *p, struct sata_reg r, unsigned w, uint32_t v)
{ wr(p->host,r.bar,r.offset,w,v); }
static struct sata_reg regadd(struct sata_reg r, unsigned n)
{ r.offset+=n;return r; }
static int delay(struct sata_host *h, unsigned us) { return h->io->delay(h->ctx,us); }
static enum sata_kind kind(const struct sata_port *p) { return p->host->id->kind; }
static bool nv_ck(struct sata_host *h) { return h->pci->device!=0x008e && h->pci->device!=0x00e3 && h->pci->device!=0x00ee; }

int sata_host_plan(struct sata_host *h, const struct pci_func *p, const uint32_t sizes[6],
                   const struct sata_io *io, void *ctx)
{
    const struct sata_id *id=sata_match(p);
    if(!h || !id || !sizes || !io || !io->read || !io->write || !io->now || !io->delay)
        return -FS_EINVAL;
    *h=(struct sata_host){.pci=p,.id=id,.io=io,.ctx=ctx,.ports=id->ports,
        .implemented=UINT32_MAX>>(32-id->ports)};
    memcpy(h->bar_bytes,sizes,sizeof(h->bar_bytes));
    switch(id->kind) {
    case SATA_SIL: h->required[5]=id->ports==4 ? 0x400 : 0x200;break;
    case SATA_SVW: h->required[5]=0x400;break;
    case SATA_PDC: h->required[3]=0x1000;break;
    case SATA_AHCI: h->required[5]=id==&generic_ahci ? 0x180 : 0x100+0x80*id->ports;break;
    default:
        h->required[0]=8;h->required[1]=4;h->required[2]=8;h->required[3]=4;h->required[4]=16;
        if(id->kind==SATA_VIA) {
            h->required[5]=p->device==0x3249 ? 128 : 256;
            if(p->device==0x3249) {for(unsigned i=0;i<4;i++)h->required[i]=16;h->required[4]=32;}
        } else if(id->kind==SATA_NV) h->required[5]=nv_ck(h) ? 0x444 : 0x80;
        else if(id->kind==SATA_SIS && (p->bar[5]&~15u) && sizes[5]>=128) h->required[5]=128;
        else if(id->kind==SATA_ULI && id->ports==4) {
            h->required[0]=h->required[2]=16;h->required[1]=h->required[3]=8;h->required[4]=32;
        }
        break;
    }
    for(unsigned b=0;b<6;b++) if(h->required[b]) {
        /* Compatibility channels do not consume unimplemented BAR0..3. */
        if(id->kind==SATA_ICH && b<4 && !(p->prog_if&(1u<<(2*(b/2))))) {h->required[b]=0;continue;}
        bool memory=id->kind==SATA_SIL || id->kind==SATA_SVW || id->kind==SATA_PDC || id->kind==SATA_AHCI ||
            ((id->kind==SATA_NV || id->kind==SATA_SIS || id->kind==SATA_VIA) && b==5 && !(p->bar[5]&1));
        uint32_t raw=p->bar[b],start=raw&~(memory ? 15u : 3u);
        if(!start || sizes[b]<h->required[b] || (sizes[b]&(sizes[b]-1)) || (start&(sizes[b]-1)) || (raw&1)==(unsigned)memory ||
            (memory && (raw&6)) || !(p->command&(memory ? 2u : 1u)) ||
            (uint64_t)start+sizes[b]>(memory ? (1ull<<32) : 65536ull)) return -FS_EINVAL;
        for(unsigned j=0;j<b;j++) if(h->required[j] && ((p->bar[j]^raw)&1)==0) {
            uint32_t other=p->bar[j]&~(memory ? 15u : 3u);
            if(start<(uint64_t)other+sizes[j] && other<(uint64_t)start+sizes[b]) return -FS_EINVAL;
        }
    }
    return 0;
}

/* Exact ICH5/ICH6 maps from ata_piix.c; IDE=-1, NA=-2, RV=-3. */
static const int ich5_map[8][4]={{0,-2,1,-2},{1,-2,0,-2},{-3,-3,-3,-3},{-3,-3,-3,-3},
    {0,1,-1,-1},{1,0,-1,-1},{-1,-1,0,1},{-1,-1,1,0}};
static const int ich6_map[4][4]={{0,2,1,3},{-1,-1,1,3},{0,2,-1,-1},{-3,-3,-3,-3}};
static const int ich6m_map[4][4]={{0,2,-2,-2},{-1,-1,1,3},{0,2,-1,-1},{-3,-3,-3,-3}};
static bool ich5(struct sata_host *h) { return h->pci->device==0x24d1 || h->pci->device==0x24df || h->pci->device==0x25a3 || h->pci->device==0x25b0; }
static const int *ich_map(struct sata_host *h)
{ unsigned m=rd(h,SATA_CONFIG,0x90,1);return ich5(h) ? ich5_map[m&7] : h->pci->device==0x2653 ? ich6m_map[m&3] : ich6_map[m&3]; }

static const unsigned sil_regs[4][9]={
    {0x80,0x8a,0,0x10,0x40,0x100,0x148,0xb4,0x14c},
    {0xc0,0xca,8,0x18,0x44,0x180,0x1c8,0xf4,0x1cc},
    {0x280,0x28a,0x200,0x210,0x240,0x300,0x348,0x2b4,0x34c},
    {0x2c0,0x2ca,0x208,0x218,0x244,0x380,0x3c8,0x2f4,0x3cc}};

int sata_port_layout(struct sata_port *p, struct sata_host *h, unsigned n)
{
    if(!p || !h || !h->id || n>=h->ports) return -FS_EINVAL;
    *p=(struct sata_port){.host=h,.number=n,.units=1,.max_sectors=128,.spd_limit=UINT32_MAX};
    unsigned bar=0,base=0,stride=1;
    p->scr=(struct sata_reg){SATA_CONFIG,0};
    switch(h->id->kind) {
    case SATA_SIL:
        bar=5;base=sil_regs[n][0];
        p->control=(struct sata_reg){5,sil_regs[n][1]};
        p->bm=(struct sata_reg){5,sil_regs[n][2]};p->bm2=(struct sata_reg){5,sil_regs[n][3]};
        p->scr=(struct sata_reg){5,sil_regs[n][5]};break;
    case SATA_SVW:
        bar=5;base=0x100*n;stride=4;
        p->control=(struct sata_reg){5,base+0x20};p->bm=(struct sata_reg){5,base+0x30};
        p->scr=(struct sata_reg){5,base+0x40};break;
    case SATA_PDC:
        bar=3;base=0x200+n*0x80;stride=4;
        if(n==2) {p->pata=true;p->units=3;}
        p->control=(struct sata_reg){3,base+0x38};p->scr=(struct sata_reg){3,0x400+n*0x100};break;
    case SATA_AHCI:
        bar=5;base=0x100+n*0x80;
        p->control=(struct sata_reg){5,base+0x18};p->scr=(struct sata_reg){5,base+0x28};break;
    default:
        bar=2*(n&1);p->control=(struct sata_reg){bar+1,2};p->bm=(struct sata_reg){4,8*n};
        if(h->id->kind==SATA_ICH && !(h->pci->prog_if&(1u<<(2*n)))) {
            bar=SATA_LEGACY;base=n ? 0x170 : 0x1f0;p->control=(struct sata_reg){SATA_LEGACY,n ? 0x376 : 0x3f6};
        }
        if(h->id->kind==SATA_VIA) {
            if(h->pci->device==0x3249) {
                bar=n;p->control=(struct sata_reg){n,10};p->scr=(struct sata_reg){5,64*n};
            if(n==2) {p->units=3;p->pata=true;}
            } else p->scr=(struct sata_reg){5,128*n};
        } else if(h->id->kind==SATA_NV) p->scr=(struct sata_reg){5,64*n};
        else if(h->id->kind==SATA_ULI) {
            p->scr=(struct sata_reg){SATA_CONFIG,0x90+0x10*(n<2 ? n : n+2)};
            if(n>=2) {base=8;p->control.offset+=4;}
        } else if(h->id->kind==SATA_SIS) {
            unsigned pmr=rd(h,SATA_CONFIG,0x90,1);
            if(pmr&0x30) p->units=3;
            /* Combined PATA channel is not a SATA channel. */
            if(((pmr&0x30)==0x10 && n==1) || ((pmr&0x30)==0x30 && n==0)) {p->pata=true;p->units=3;}
            if(rd(h,SATA_CONFIG,0x54,4)&(1u<<26)) p->scr=(struct sata_reg){5,(pmr&0x30) ? 0 : 64*n};
            else p->scr=(struct sata_reg){SATA_CONFIG,0xc0+((pmr&0x30) ? 0 : 16*n)};
        } else if(h->id->kind==SATA_ICH) {
            const int *map=ich_map(h);
            p->units=0;
            for(unsigned u=0;u<2;u++) {if(map[2*n+u]==-3) return -FS_EINVAL;if(map[2*n+u]>=0)p->units|=1u<<u;}
            if(map[2*n]==-1) {p->pata=true;p->units=3;}
            if(!p->units) return -FS_EOPNOTSUPP;
        }
        break;
    }
    for(unsigned i=0;i<8;i++)p->tf[i]=(struct sata_reg){bar,base+stride*i};
    return 0;
}

static int wait_reg_until(struct sata_host *h, struct sata_reg r, unsigned w,
                         uint32_t mask, uint32_t value, uint64_t end)
{
    while(h->io->now(h->ctx)<end) {
        uint32_t v=rd(h,r.bar,r.offset,w);
        if(v==UINT32_MAX) return -FS_EIO;
        if((v&mask)==value) return 0;
        if(delay(h,1000))return -FS_EIO;
    }
    return SATA_TIMEOUT;
}
static int wait_reg(struct sata_host *h, struct sata_reg r, unsigned w,
                    uint32_t mask, uint32_t value, unsigned ms)
{return wait_reg_until(h,r,w,mask,value,h->io->now(h->ctx)+ms);}
void sata_start_failed(struct sata_host *h,unsigned port,const char *step,int error,uint64_t started)
{
    if(!h || !h->id || !h->io || !h->io->now || h->id->kind!=SATA_AHCI || port>=32 || (h->start_reported&(1u<<port)))return;
    h->start_reported|=1u<<port;
    if(h->io->start_failed)h->io->start_failed(h->ctx,port,step,error,h->io->now(h->ctx)-started);
}
/* Linux v6.12 libahci.c ahci_enable_ahci: some HBAs need five writes.
 * Verify AE before touching AHCI configuration or asserting HR. */
static int ahci_enable(struct sata_host *h)
{
    uint32_t v=rd(h,5,4,4);
    if(v==UINT32_MAX)return -FS_EIO;
    for(unsigned i=0;!(v&0x80000000u) && i<5;i++) {
        wr(h,5,4,4,v|0x80000000u);v=rd(h,5,4,4);
        if(v==UINT32_MAX)return -FS_EIO;
        if(v&0x80000000u)return 0;
        if(delay(h,10000))return -FS_EIO;
    }
    return v&0x80000000u ? 0 : SATA_TIMEOUT;
}
static bool pdc_gen2(struct sata_host *h) { return (h->pci->device&0xf000)!=0x3000 || (h->pci->device&0x0f00)!=0x0300; }
int sata_host_configure(struct sata_host *h)
{
    if(!h || !h->id || h->failed) return -FS_EINVAL;
    if(h->configured)return 0;
    int e=0;
    const char *step="enable-ae";uint64_t started=h->io->now(h->ctx);
    switch(h->id->kind) {
    case SATA_SIL: {
        unsigned cls=rd(h,SATA_CONFIG,0x0c,1);
        if(cls)for(unsigned i=0;i<h->id->ports;i++)wr(h,5,sil_regs[i][4],2,(((cls>>3)+1)<<8)|((cls>>3)+1));
        if(h->pci->device!=0x3112)for(unsigned i=0;i<h->id->ports;i++) {
            uint32_t v=rd(h,5,sil_regs[i][8],4);
            if((v&3)==1)wr(h,5,sil_regs[i][8],4,v&~3u);
        }
        if(h->id->ports==4)wr(h,5,0x200,4,rd(h,5,0x200,4)|2);
        /* Mask all sources until each port owns its DMA storage. */
        wr(h,5,0x48,4,rd(h,5,0x48,4)|(((1u<<h->id->ports)-1)<<22));
        for(unsigned i=0;i<h->id->ports;i++)wr(h,5,sil_regs[i][6],4,0);
        break;
    }
    case SATA_VIA:
        for(unsigned r=0x40;r<=0x42;r++)wr(h,SATA_CONFIG,r,1,rd(h,SATA_CONFIG,r,1)|(r==0x42 ? 0xf0 : 3));
        if(h->pci->device==0x3249)wr(h,SATA_CONFIG,0x46,1,rd(h,SATA_CONFIG,0x46,1)|0x20);
        else wr(h,SATA_CONFIG,0x52,1,rd(h,SATA_CONFIG,0x52,1)|4);
        break;
    case SATA_NV:
        if(nv_ck(h))wr(h,SATA_CONFIG,0x50,1,rd(h,SATA_CONFIG,0x50,1)|4);
        wr(h,5,nv_ck(h) ? 0x441 : 0x11,1,0);break;
    case SATA_SIS:
        /* A missing SCR BAR uses the donor's PCI-config fallback. */
        if(!h->required[5])wr(h,SATA_CONFIG,0x54,4,rd(h,SATA_CONFIG,0x54,4)&~(1u<<26));
        break;
    case SATA_SVW:
        wr(h,5,0x80,4,rd(h,5,0x80,4)&~0x40000u);
        wr(h,5,0x44,4,UINT32_MAX);wr(h,5,0x88,4,0);break;
    case SATA_PDC: {
        bool gen2=pdc_gen2(h);unsigned hot=gen2 ? 0x60 : 0x6c;
        if(rd(h,3,0x45,1)&0x80)h->implemented&=~4u;
        wr(h,3,0x44,4,rd(h,3,0x44,4)|0x2000|(gen2 ? 0 : 0x10000));
        wr(h,3,hot,4,rd(h,3,hot,4)|0xff);
        uint32_t v=rd(h,3,hot,4);
        wr(h,3,hot,4,gen2 ? v&~0xff0000u : v|0xff0000);
        if(!gen2) {
            wr(h,3,0x41c,4,(rd(h,3,0x41c,4)&~0x30000u)|0x10000);
            (void)rd(h,3,0x41c,4);e=delay(h,10000);
            wr(h,3,0x470,4,(rd(h,3,0x470,4)&0xfffff03f)|0x900);
        }
        break;
    }
    case SATA_ICH: {
        const int *map=ich_map(h);
        for(unsigned i=0;i<4;i++)if(map[i]==-3)return -FS_EINVAL;
        unsigned pcs=rd(h,SATA_CONFIG,0x92,2),enable=ich5(h) ? 3 : h->pci->device==0x2653 ? 5 : 15;
        if((pcs&enable)!=enable) {
            wr(h,SATA_CONFIG,0x92,2,pcs|enable);
            if(rd(h,SATA_CONFIG,0x92,2)!=(pcs|enable))return -FS_EIO;
            e=delay(h,150000);
        }
        break;
    }
    case SATA_AHCI: {
        e=ahci_enable(h);if(e)break;
        step="cap-pi";
        uint32_t cap=rd(h,5,0,4),pi=rd(h,5,0x0c,4);
        if(cap==UINT32_MAX) {e=-FS_EIO;break;}
        h->implemented=pi;
        /* Linux v6.12 ahci.c ahci_init_one: CAP.NP and the highest PI
         * bit both describe the register extent; PI need not be dense. */
        h->ports=(cap&31)+1;
        for(unsigned i=h->ports;i<32;i++)if(pi&(1u<<i))h->ports=i+1;
        if(h->bar_bytes[5]<0x100+0x80*h->ports) {e=-FS_EINVAL;break;}
        /* Preserve firmware capability/port map across the HBA reset. */
        step="host-reset";started=h->io->now(h->ctx);
        uint32_t ghc=rd(h,5,4,4);
        if(!(ghc&1)) {wr(h,5,4,4,ghc|1);(void)rd(h,5,4,4);}
        e=wait_reg(h,(struct sata_reg){5,4},4,1,0,1000);
        if(e)break;
        step="enable-ae-after-reset";started=h->io->now(h->ctx);
        e=ahci_enable(h);if(e)break;
        wr(h,5,4,4,rd(h,5,4,4)&~2u); /* IRQs stay masked until ownership. */
        if(rd(h,5,0,4)!=cap)wr(h,5,0,4,cap);
        if(rd(h,5,0x0c,4)!=pi)wr(h,5,0x0c,4,pi);
        if(!pi) {pi=UINT32_MAX>>(31-(cap&31));wr(h,5,0x0c,4,pi);}
        h->implemented=pi;
        /* Linux v6.12 ahci_pci_tbl assigns these two newly accepted IDs
         * to board_ahci_pcs_quirk. ahci_intel_pcs_quirk enables PI in the
         * PCI PCS_6 word, preserving all firmware bits; no vendor-wide
         * quirk is applied to other generic AHCI matches. */
        if(h->pci->vendor==0x8086 && (h->pci->device==0x2922 || h->pci->device==0x2829)) {
            unsigned pcs=rd(h,SATA_CONFIG,0x92,2);
            if((pcs&pi)!=pi)wr(h,SATA_CONFIG,0x92,2,pcs|pi);
        }
        wr(h,5,8,4,rd(h,5,8,4));
        break;
    }
    default:break;
    }
    if(e && h->id->kind==SATA_AHCI)for(unsigned i=0;i<h->ports;i++)
        if((h->implemented&(1u<<i)) && h->bar_bytes[5]>=0x100+0x80*(i+1))
            sata_start_failed(h,i,step,e,started);
    h->failed=e!=0;h->configured=!e;return e;
}

/* SCR numbering is STATUS=0, ERROR=1, CONTROL=2. */
static struct sata_reg scr_reg(struct sata_port *p,unsigned sc,unsigned unit)
{
    unsigned offset=4*sc;
    if(kind(p)==SATA_SIL) {static const unsigned o[]={4,8,0};offset=o[sc];}
    if(kind(p)==SATA_AHCI) {static const unsigned o[]={0,8,4};offset=o[sc];}
    if(kind(p)==SATA_SIS) offset+=unit*16;
    return regadd(p->scr,offset);
}
static bool has_scr(struct sata_port *p)
{ return !p->pata && kind(p)!=SATA_ICH; }
static uint8_t status(struct sata_port *p,bool ack)
{
    if(kind(p)==SATA_AHCI)return (uint8_t)rd(p->host,5,0x120+0x80*p->number,4);
    return (uint8_t)pr(p,ack ? p->tf[7] : p->control,ack && (kind(p)==SATA_SVW || kind(p)==SATA_PDC) ? 4 : 1);
}
static int wait_status(struct sata_port *p,unsigned set,unsigned clear,uint64_t end)
{
    struct sata_host *h=p->host;
    do {
        if(h->io->now(h->ctx)>=end)return SATA_TIMEOUT;
        p->status=status(p,false);
        if(!p->status || p->status==0xff)return SATA_NO_DEVICE;
        if(!(p->status&0x80)) {
            if(p->status&0x21) {
                p->error=kind(p)==SATA_AHCI ? (uint8_t)(rd(h,5,0x120+0x80*p->number,4)>>8) : (uint8_t)pr(p,p->tf[1],1);
                return -FS_EIO;
            }
            if((p->status&set)==set && !(p->status&clear))return 0;
        }
        if(delay(h,1000))return -FS_EIO;
    } while(h->io->now(h->ctx)<end);
    return SATA_TIMEOUT;
}
static unsigned fls32(uint32_t v) {unsigned n=0;while(v) {n++;v>>=1;}return n;}
static int link_resume(struct sata_port *p,unsigned unit,bool hard,uint64_t deadline)
{
    if(!has_scr(p))return 0;
    struct sata_host *h=p->host;
    struct sata_reg ctl=scr_reg(p,2,unit),sts=scr_reg(p,0,unit);
    /* VT6420: only this controlled boot sequence is safe. Never use its
     * SCR registers in the IRQ, error handler or runtime hotplug path. */
    bool vt6420=kind(p)==SATA_VIA && h->pci->device==0x3149;
    if(vt6420) {
        pw(p,ctl,4,0x300);(void)pr(p,ctl,4);
        uint64_t end=h->io->now(h->ctx)+5000;uint32_t s;
        do {
            if(delay(h,200000))return -FS_EIO;
            s=pr(p,sts,4);
            if((s&15)!=1)break;
        } while(h->io->now(h->ctx)<end);
        s=pr(p,sts,4);(void)pr(p,ctl,4);(void)pr(p,sts,4);
        return (s&15)==3 ? 0 : SATA_NO_DEVICE;
    }
    uint32_t v=vt6420 ? 0x300 : (pr(p,ctl,4)&0x0f0)|0x300;
    /* Linux v6.12 sata_link_hardreset/sata_set_spd: disable the PHY before
     * changing SPD (required on ICH7); EH only records the desired limit. */
    if(hard && kind(p)==SATA_AHCI && p->spd_limit!=UINT32_MAX) {
        uint32_t limited=(v&~0xf0u)|((fls32(p->spd_limit)&15)<<4);
        if(limited!=v) {
            pw(p,ctl,4,v|4);(void)pr(p,ctl,4);
            pw(p,ctl,4,limited|4);(void)pr(p,ctl,4);
            v=limited;
        }
    }
    if(hard && kind(p)!=SATA_NV && kind(p)!=SATA_ULI) {
        pw(p,ctl,4,v|1);(void)pr(p,ctl,4);
        int e=delay(h,1000);if(e)return e;
    }
    pw(p,ctl,4,v);(void)pr(p,ctl,4);
    if(kind(p)==SATA_AHCI && delay(h,200000))return -FS_EIO;
    uint64_t end=h->io->now(h->ctx)+5000;uint32_t last=UINT32_MAX;
    if(kind(p)==SATA_AHCI && deadline<end)end=deadline;
    unsigned stable=0;
    for(;;) {
        uint64_t now=h->io->now(h->ctx);
        if(now>=end)break;
        unsigned us=vt6420 ? 200000 : 5000;
        if(kind(p)==SATA_AHCI && end-now<5)us=(unsigned)(end-now)*1000;
        if(delay(h,us))return -FS_EIO;
        uint32_t s=pr(p,sts,4)&15;
        if(vt6420) {if(s!=1)return s==3 ? 0 : SATA_NO_DEVICE;}
        else {
            stable=s==last ? stable+5 : 0;last=s;
            /* fx-ataerr: the negotiated speed (libata link->sata_spd). */
            if(stable>=100 && s==3)p->sata_spd=(uint8_t)((pr(p,sts,4)>>4)&15);
            if(stable>=100 && s!=1) {
                if(kind(p)==SATA_AHCI) {
                    struct sata_reg er=scr_reg(p,1,unit);pw(p,er,4,pr(p,er,4));
                }
                return s==3 ? 0 : SATA_NO_DEVICE;
            }
        }
    }
    return SATA_TIMEOUT;
}

static int ahci_command_stop(struct sata_port *p)
{
    struct sata_host *h=p->host;unsigned b=0x100+0x80*p->number;
    uint64_t started=h->io->now(h->ctx);
    uint32_t cmd=rd(h,5,b+0x18,4);
    if(cmd==UINT32_MAX) {sata_start_failed(h,p->number,"stop-cr",-FS_EIO,started);return -FS_EIO;}
    if(!(cmd&((1u<<15)|1)))return 0;
    wr(h,5,b+0x18,4,cmd&~1u);
    int e=wait_reg(h,(struct sata_reg){5,b+0x18},4,1u<<15,0,500);
    if(e)sata_start_failed(h,p->number,"stop-cr",e,started);
    return e;
}
static int ahci_engine_stop(struct sata_port *p)
{
    struct sata_host *h=p->host;unsigned b=0x100+0x80*p->number;
    int e=ahci_command_stop(p);
    if(e)return e;
    uint64_t started=h->io->now(h->ctx);
    wr(h,5,b+0x18,4,rd(h,5,b+0x18,4)&~0x10u);
    e=wait_reg(h,(struct sata_reg){5,b+0x18},4,1u<<14,0,1000);
    if(e)sata_start_failed(h,p->number,"stop-fr",e,started);
    return e;
}
static void ahci_start_engine(struct sata_port *p)
{
    struct sata_host *h=p->host;unsigned b=0x100+0x80*p->number;
    wr(h,5,b+0x18,4,rd(h,5,b+0x18,4)|1);(void)rd(h,5,b+0x18,4);
}
static void ahci_start_fis_rx(struct sata_port *p)
{
    struct sata_host *h=p->host;unsigned b=0x100+0x80*p->number;
    wr(h,5,b+0x18,4,rd(h,5,b+0x18,4)|0x10);(void)rd(h,5,b+0x18,4);
}
/* Linux v6.12 ahci_port_clear_pending_irq: SError, port IS, host IS. */
static void ahci_clear_pending(struct sata_port *p)
{
    struct sata_host *h=p->host;unsigned b=0x100+0x80*p->number;
    wr(h,5,b+0x30,4,rd(h,5,b+0x30,4));
    uint32_t is=rd(h,5,b+0x10,4);
    if(is)wr(h,5,b+0x10,4,is);
    wr(h,5,8,4,1u<<p->number);
}
/* Linux v6.12 ahci_do_hardreset + sata_link_hardreset/ata_wait_ready.
 * Direct ATA link only: no PMP's follow-up SRST. Keep FRE throughout; DET=3
 * precedes the initial D2H FIS and does not by itself permit IDENTIFY. */
static int ahci_hardreset(struct sata_port *p,unsigned unit,uint64_t deadline)
{
    struct sata_host *h=p->host;unsigned b=0x100+0x80*p->number;
    if(ahci_command_stop(p)) {p->stopped=true;return -FS_EIO;}
    ahci_start_fis_rx(p);
    uint8_t *fis=p->table+1024+0x40;
    memset(fis,0,20);fis[0]=0x27;fis[2]=0x80;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    ahci_clear_pending(p);
    /* libata-eh's absolute attempt budget includes the PHY wait; never
     * start a fresh readiness timeout after COMRESET/debounce. */
    uint64_t started=h->io->now(h->ctx);
    int e=link_resume(p,unit,true,deadline);
    if(e)sata_start_failed(h,p->number,"link-reset",e,started);
    if(!e) {
        started=h->io->now(h->ctx);
        e=wait_reg_until(h,(struct sata_reg){5,b+0x20},4,0x88,0,deadline);
        if(e)sata_start_failed(h,p->number,"tfd-ready",e,started);
    }
    ahci_start_engine(p);
    /* libata-core.c ata_dev_classify: only LBA mid/high identify the class.
     * Low signature bytes are unreliable; IDENTIFY validates the disk. */
    if(!e && (rd(h,5,b+0x24,4)&0xffff0000u)) {
        e=SATA_CHANGED;sata_start_failed(h,p->number,"signature",e,h->io->now(h->ctx));
    }
    return e;
}

bool sata_port_stop(struct sata_port *p)
{
    if(!p || !p->host)return false;
    if(kind(p)==SATA_AHCI)return ahci_engine_stop(p)==0;
    if(kind(p)==SATA_PDC) {
        if(pdc_gen2(p->host))for(unsigned i=0;i<100;i++) {
            pw(p,regadd(p->scr,0xf8),4,0);
            if((pr(p,regadd(p->scr,0xfc),4)&15)!=1)break;
            if(delay(p->host,100))return false;
        }
        struct sata_reg ctl=regadd(p->tf[0],0x60);
        uint32_t v=pr(p,ctl,4);
        pw(p,ctl,4,v|0x800);(void)pr(p,ctl,4);
        for(unsigned i=0;i<11;i++) {
            if(pr(p,ctl,4)&0x800) {
                pw(p,ctl,4,v&~0x800u);(void)pr(p,ctl,4);
                if(!p->pata && pdc_gen2(p->host)) {
                    struct sata_reg fpdma=regadd(p->scr,0xd8);
                    uint32_t f=(pr(p,fpdma,4)&0x7f)|8;
                    pw(p,fpdma,1,f);(void)pr(p,fpdma,4);
                    if(delay(p->host,100))return false;
                    pw(p,fpdma,1,f&~8u);(void)pr(p,fpdma,4);
                    pw(p,regadd(fpdma,1),1,(pr(p,fpdma,4)|0xc00)>>8);(void)pr(p,regadd(fpdma,1),1);
                    pw(p,regadd(p->scr,4),4,UINT32_MAX);pw(p,regadd(p->scr,0x6c),4,0xffff0000u);
                }
                return true;
            }
            if(delay(p->host,100))return false;
            pw(p,ctl,4,v|0x800);
        }
        return false;
    }
    struct sata_reg ctl=kind(p)==SATA_SIL ? p->bm2 : p->bm;
    pw(p,ctl,1,0);(void)status(p,false);
    return kind(p)==SATA_SIL ? !(pr(p,p->bm2,4)&(1u<<16)) : !(pr(p,regadd(p->bm,2),1)&1);
}

int sata_port_start(struct sata_port *p,void *table,uint32_t table_phys,void *bounce,uint32_t bounce_phys)
{
    if(!p || !p->host || !p->host->configured || !table || !bounce || !table_phys || !bounce_phys ||
        (table_phys&4095) || (bounce_phys&1) ||
        (uint64_t)bounce_phys+SATA_DMA_BYTES>(1ull<<32) ||
        (table_phys<(uint64_t)bounce_phys+SATA_DMA_BYTES && bounce_phys<(uint64_t)table_phys+SATA_TABLE_BYTES)) {
        if(p && p->host && p->host->io && p->host->io->now)
            sata_start_failed(p->host,p->number,"dma-buffers",-FS_EINVAL,p->host->io->now(p->host->ctx));
        return -FS_EINVAL;
    }
    if(!(p->host->implemented&(1u<<p->number)))return SATA_NO_DEVICE;
    if(!sata_port_stop(p)) {p->stopped=true;return -FS_EIO;}
    p->table=table;p->table_phys=table_phys;p->bounce=bounce;p->bounce_phys=bounce_phys;
    p->starting=true;
    memset(table,0,SATA_TABLE_BYTES);
    if(kind(p)==SATA_PDC && !p->pata && pdc_gen2(p->host)) {
        struct sata_reg r=regadd(p->scr,0x14);pw(p,r,4,(pr(p,r,4)&~3u)|1);
    }
    if(kind(p)==SATA_AHCI) {
        struct sata_host *h=p->host;unsigned b=0x100+0x80*p->number;
        ahci_clear_pending(p);
        /* Linux v6.12 ahci_port_resume: power up, then FIS RX, then ST. */
        uint32_t cmd=rd(h,5,b+0x18,4)&~(0xfu<<28);
        uint32_t cap=rd(h,5,0,4);
        if(cap&(1u<<27)) {cmd|=2;wr(h,5,b+0x18,4,cmd);}
        wr(h,5,b+0x18,4,cmd|(1u<<28));
        if(cap&(1u<<31))wr(h,5,b+4,4,0);
        wr(h,5,b,4,table_phys);
        if(cap&(1u<<31))wr(h,5,b+12,4,0);
        wr(h,5,b+8,4,table_phys+1024);
        ahci_start_fis_rx(p);
        ahci_start_engine(p);
    }
    return 0;
}

void sata_port_interrupts(struct sata_port *p,bool enable)
{
    struct sata_host *h=p->host;
    if(kind(p)==SATA_AHCI) {
        unsigned b=0x100+0x80*p->number;
        wr(h,5,b+0x14,4,enable ? 0x78c0007fu : 0);
        if(enable)wr(h,5,4,4,rd(h,5,4,4)|2);
    } else if(kind(p)==SATA_SIL) {
        wr(h,5,sil_regs[p->number][6],4,enable ? 1u<<16 : 0);
        unsigned mask=1u<<(22+p->number);uint32_t v=rd(h,5,0x48,4);
        wr(h,5,0x48,4,enable ? v&~mask : v|mask);(void)rd(h,5,0x48,4);
    } else if(kind(p)==SATA_NV) {
        unsigned r=nv_ck(h) ? 0x441 : 0x11,shift=4*p->number;
        if(enable)wr(h,5,r-1,1,15u<<shift);
        unsigned v=rd(h,5,r,1);
        wr(h,5,r,1,enable ? v|(13u<<shift) : v&~(15u<<shift));
    } else if(kind(p)==SATA_PDC) {
        struct sata_reg r=regadd(p->tf[0],0x60);uint32_t v=pr(p,r,4);
        pw(p,r,4,enable ? v&~0x400u : v|0x400);(void)pr(p,r,4);
        if(pdc_gen2(h) && !p->pata) {
            uint32_t plug=rd(h,3,0x60,4),m=0x11u<<p->number;
            wr(h,3,0x60,4,enable ? (plug|m)&~(m<<16) : plug|(m<<16));(void)rd(h,3,0x60,4);
        }
    } else if(kind(p)==SATA_VIA) {
        /* svia_noop_freeze: never manipulate nIEN during freeze. */
        if(!enable) {(void)status(p,true);pw(p,regadd(p->bm,2),1,pr(p,regadd(p->bm,2),1)|6);}
    } else pw(p,p->control,1,enable ? 0 : 2);
}

static bool port_irq(struct sata_port *p)
{
    struct sata_host *h=p->host;uint32_t bits=0,err=0;
    if(kind(p)==SATA_AHCI) {
        unsigned b=0x100+0x80*p->number;
        bits=rd(h,5,b+0x10,4);
        if(!bits || bits==UINT32_MAX)return false;
        if(bits&((1u<<6)|(1u<<22)))p->gone=true;
        err=bits&0x78c00050u;
        wr(h,5,b+0x10,4,bits);
        /* ahci_error_intr: leaving SError latched can lock up the HBA. */
        if(err)wr(h,5,b+0x30,4,rd(h,5,b+0x30,4));
        wr(h,5,8,4,1u<<p->number);
    } else if(kind(p)==SATA_PDC) {
        unsigned hot=pdc_gen2(h) ? 0x60 : 0x6c;
        if(pdc_gen2(h)) {
            uint32_t v=rd(h,3,hot,4);
            h->hotplug_pending|=v&0xff;
            if(v&0xff)wr(h,3,hot,4,v|0xff);
        }
        uint32_t seq=rd(h,3,0x40,4);
        if(seq!=UINT32_MAX) {h->irq_pending|=seq&0xffff;if(seq&0xffff)wr(h,3,0x40,4,seq&0xffff);}
        unsigned plug=0x11u<<p->number;
        if(h->hotplug_pending&plug) {p->gone=true;h->hotplug_pending&=~plug;bits=1;}
        unsigned mask=1u<<(p->number+1);
        if(h->irq_pending&mask) {
            bits|=4;h->irq_pending&=~mask;
            err=pr(p,regadd(p->tf[0],0x48),4)&(0x780700u|(pdc_gen2(h) ? 0x7000u : 0x800000u));
            p->status=status(p,true);
        }
        if(!bits)return false;
    } else if(kind(p)==SATA_SIL) {
        uint32_t v=pr(p,p->bm2,4);
        if(v==UINT32_MAX || !(v&((1u<<18)|0x10)))return false;
        if(v&0x10) {
            struct sata_reg er=scr_reg(p,1,0);uint32_t se=pr(p,er,4);
            pw(p,er,4,se);if(se&(1u<<16))p->gone=true;
            if(!(v&(1u<<18)))return true;
        }
        if(v&(1u<<18))bits|=4;
        if(v&(1u<<17))err|=2;
        if(p->active && p->dma) {
            pw(p,p->bm2,1,0);(void)status(p,false);
            if(pr(p,p->bm2,4)&(1u<<16))err|=2;
        }
        p->status=status(p,true);
        struct sata_reg sr=regadd(p->bm,2);pw(p,sr,1,pr(p,sr,1)|6);
    } else {
        if(kind(p)==SATA_NV) {
            unsigned r=nv_ck(h) ? 0x440 : 0x10,shift=4*p->number;
            uint32_t v=rd(h,5,r,1)>>shift;
            if(v&12) {p->gone=true;wr(h,5,r,1,15u<<shift);bits=1;}
            if(!(v&1) && !bits)return false;
        }
        uint32_t bm=pr(p,regadd(p->bm,2),1);
        if(bm==0xff || !(bm&4)) {
            /* VT6421 hotplug is a separate source; VT6420 has no runtime
             * SCR access in Linux's default configuration. */
            if(kind(p)==SATA_VIA && h->pci->device==0x3249 && p->number<2) {
                struct sata_reg er=scr_reg(p,1,0);uint32_t v=pr(p,er,4);
                if(v&(1u<<16)) {p->gone=true;pw(p,er,4,v);return true;}
            }
            return bits!=0;
        }
        bits|=4;err|=bm&2;
        if(p->active && p->dma) {
            pw(p,p->bm,1,pr(p,p->bm,1)&~1u);(void)status(p,false);
            if(pr(p,regadd(p->bm,2),1)&1)err|=2;
        }
        p->status=status(p,true);
        pw(p,regadd(p->bm,2),1,bm|6);
    }
    p->irq_status|=bits;p->errors|=err;
    return true;
}
bool sata_port_irq(struct sata_port *p)
{
    struct sata_host *h=p->host;
    uint32_t flags=h->io->guard ? h->io->guard(h->ctx) : 0;
    bool result=port_irq(p);
    if(h->io->unguard)h->io->unguard(h->ctx,flags);
    return result;
}

static int softreset(struct sata_port *p,unsigned unit)
{
    if(kind(p)==SATA_AHCI)return 0; /* COMRESET obtains the ATA signature. */
    pw(p,p->tf[6],1,0xa0|(unit<<4));(void)status(p,false);
    pw(p,p->control,1,6);if(delay(p->host,20))return -FS_EIO;
    pw(p,p->control,1,2);if(delay(p->host,150000))return -FS_EIO;
    uint64_t end=p->host->io->now(p->host->ctx)+30000;
    do {
        uint8_t s=status(p,false);
        if(s==0xff || !s)return SATA_NO_DEVICE;
        if(!(s&0x80))return 0;
        if(delay(p->host,1000))return -FS_EIO;
    } while(p->host->io->now(p->host->ctx)<end);
    return SATA_TIMEOUT;
}

static bool cfg_update(struct sata_host *h,unsigned reg,unsigned width,uint32_t mask,uint32_t value)
{
    uint32_t before=rd(h,SATA_CONFIG,reg,width),v=(before&~mask)|(value&mask);
    wr(h,SATA_CONFIG,reg,width,v);
    return (rd(h,SATA_CONFIG,reg,width)&mask)==(v&mask);
}
/* Combined-mode PATA uses the donor's PIO0 timing entry. SATA ports have
 * no parallel-bus timing registers. No shared timing write runs over DMA. */
static int pata_pio0(struct sata_port *p,unsigned unit,bool disk)
{
    if(!p->pata)return 0;
    struct sata_host *h=p->host;
    if(kind(p)==SATA_ICH || kind(p)==SATA_SIS || kind(p)==SATA_VIA)
        for(unsigned n=0;n<h->id->ports;n++)if((rd(h,4,8*n,1)&1) || (rd(h,4,8*n+2,1)&1))return -FS_EBUSY;
    if(kind(p)==SATA_ICH) {
        unsigned reg=0x40+2*p->number,dn=2*p->number+unit;
        uint32_t v=rd(h,SATA_CONFIG,reg,2),control=disk ? 4 : 0;
        v=(v&(unit ? 0xff0fu : 0xccf0u))|0x4000|(control<<(unit ? 4 : 0));
        if(!cfg_update(h,reg,2,0xffff,v) ||
            (unit && !cfg_update(h,0x44,1,15u<<(4*p->number),0)) ||
            !cfg_update(h,0x48,1,1u<<dn,0))return -FS_EIO;
    } else if(kind(p)==SATA_SIS) {
        unsigned reg=((rd(h,SATA_CONFIG,0x54,4)&0x40000000) ? 0x70 : 0x40)+8*p->number+4*unit;
        uint32_t t=rd(h,SATA_CONFIG,reg,4);
        unsigned fifo=0x11u<<(2*p->number+unit);
        if(!cfg_update(h,0x4b,1,fifo,disk ? fifo : 0))return -FS_EIO;
        t=(t&0xc0c00fff)|(t&8 ? 0x28269000 : 0x1e1c6000);
        /* sis_133_set_piomode uses a byte access, retained verbatim. */
        if(!cfg_update(h,reg,1,255,t))return -FS_EIO;
    } else if(kind(p)==SATA_VIA) {
        if(!cfg_update(h,0xab-unit,1,255,0xa8))return -FS_EIO;
    }
    return 0;
}
static int pata_dma_timing(struct sata_port *p,unsigned unit,unsigned mode)
{
    struct sata_host *h=p->host;
    if(kind(p)==SATA_ICH) {
        unsigned dn=2*p->number+unit,shift=(dn&1)*4,speed=mode==0 ? 0 : mode&1 ? 1 : 2;
        if(!cfg_update(h,0x4a+dn/2,1,3u<<shift,speed<<shift) ||
            !cfg_update(h,0x54,1,1u<<dn,mode>2 && mode!=5 ? 1u<<dn : 0) ||
            !cfg_update(h,0x55,1,0x10u<<dn,mode==5 ? 0x10u<<dn : 0) ||
            !cfg_update(h,0x48,1,1u<<dn,1u<<dn))return -FS_EIO;
    } else if(kind(p)==SATA_SIS) {
        unsigned reg=((rd(h,SATA_CONFIG,0x54,4)&0x40000000) ? 0x70 : 0x40)+8*p->number+4*unit;
        static const unsigned t100[]={0x6b0,0x470,0x350,0x140,0x120,0x110,0};
        static const unsigned t133[]={0x9f0,0x6a0,0x470,0x250,0x230,0x220,0x210};
        unsigned t=rd(h,SATA_CONFIG,reg,4)&8 ? t133[mode] : t100[mode];
        if(!cfg_update(h,reg,4,0xff4,t|4))return -FS_EIO;
    }
    return 0;
}

static void make_prd(struct sata_port *p,unsigned bytes)
{
    uint8_t *table=p->table;unsigned n=0,addr=p->bounce_phys,left=bytes;
    if(kind(p)==SATA_SIL) {fs_wr32(table,addr);fs_wr32(table+4,bytes|0x80000000u);return;}
    while(left) {
        unsigned take=65536u-(addr&65535u);if(take>left)take=left;
        fs_wr32(table+8*n,addr);fs_wr32(table+8*n+4,take&65535);
        addr+=take;left-=take;n++;
    }
    if(kind(p)==SATA_PDC) {
        unsigned len=fs_rd32(table+8*(n-1)+4);
        /* Promise ASIC cannot consume a final SG segment > 41 dwords.
         * A zero length encodes 64 KiB for ordinary BMDMA, but does not
         * compare greater than 164 in the upstream workaround either. */
        if(len>164) {
            fs_wr32(table+8*(n-1)+4,len-164);
            fs_wr32(table+8*n,fs_rd32(table+8*(n-1))+len-164);
            fs_wr32(table+8*n+4,164);n++;
        }
    }
    fs_wr32(table+8*(n-1)+4,fs_rd32(table+8*(n-1)+4)|0x80000000u);
}

struct sata_taskfile {uint8_t low[7],high[6],command;bool ext,write,dma;};
static void taskfile_load(struct sata_port *p,const struct sata_taskfile *tf)
{
    if(kind(p)==SATA_SVW) {
        for(unsigned i=1;i<6;i++)pw(p,p->tf[i],2,tf->low[i]|(tf->ext ? (unsigned)tf->high[i]<<8 : 0));
    } else {
        if(tf->ext)for(unsigned i=1;i<6;i++)pw(p,p->tf[i],1,tf->high[i]);
        for(unsigned i=1;i<6;i++)pw(p,p->tf[i],1,tf->low[i]);
    }
    pw(p,p->tf[6],1,tf->low[6]);(void)status(p,false);
}
static void pdc_packet(struct sata_port *p,const struct sata_taskfile *tf)
{
    uint8_t *b=p->table+512;
    memset(b,0,128);
    fs_wr32(b,tf->dma ? (tf->write ? 0 : 4) : 8);fs_wr32(b+4,p->table_phys);
    b[12]=0x36;b[13]=0xa0|(tf->low[6]&0x10);b[14]=0x2e;b[15]=0;
    unsigned i=16;
    for(unsigned r=1;r<6;r++) {
        b[i++]=(tf->ext ? 0x40 : 0x20)|r;
        if(tf->ext)b[i++]=tf->high[r];
        b[i++]=tf->low[r];
    }
    b[i++]=0x26;b[i++]=tf->low[6];b[i++]=0x2f;b[i]=tf->command;
    unsigned seq=p->number+1;
    wr(p->host,3,4*seq,4,1);(void)rd(p->host,3,4*seq,4);b[2]=(uint8_t)seq;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    pw(p,regadd(p->tf[0],0x40),4,p->table_phys+512);
    (void)pr(p,regadd(p->tf[0],0x40),4);
}
static void ahci_command(struct sata_port *p,const struct sata_taskfile *tf,unsigned bytes)
{
    /* Slot zero, one command at a time. No NCQ/FBS/PMP is enabled. The
     * layout is libahci's command list, received FIS, then command table. */
    uint8_t *table=p->table,*cfis=table+1280;
    memset(table,0,32);memset(cfis,0,144);
    cfis[0]=0x27;cfis[1]=0x80;cfis[2]=tf->command;cfis[3]=tf->low[1];
    cfis[4]=tf->low[3];cfis[5]=tf->low[4];cfis[6]=tf->low[5];cfis[7]=tf->low[6];
    cfis[8]=tf->high[3];cfis[9]=tf->high[4];cfis[10]=tf->high[5];cfis[11]=tf->high[1];
    cfis[12]=tf->low[2];cfis[13]=tf->high[2];
    fs_wr32(table,5|(tf->write ? 1u<<6 : 0)|(bytes ? 1u<<16 : 0));
    fs_wr32(table+8,p->table_phys+1280);
    if(bytes) {fs_wr32(cfis+128,p->bounce_phys);fs_wr32(cfis+140,bytes-1);}
    __atomic_thread_fence(__ATOMIC_RELEASE);
    wr(p->host,5,0x138+0x80*p->number,4,1);
    (void)rd(p->host,5,0x138+0x80*p->number,4);
}

/* fx-ataerr: the libata class of a failed command, as the donor interrupt
 * handlers record it (Linux v6.12): libahci.c ahci_error_intr (TF_ERR ->
 * AC_ERR_DEV; UNK_FIS -> HSM, HBUS/HBUS_DATA -> HOST_BUS, IF_ERR -> ATA_BUS,
 * each with ATA_EH_RESET; PORT_IRQ_FREEZE bits freeze), sata_promise.c
 * pdc_error_intr, sata_sil.c sil_host_intr and libata-sff.c
 * ata_bmdma_port_intr (BMDMA Error -> AC_ERR_HOST_BUS). A command deadline is
 * AC_ERR_TIMEOUT and freezes the port (ata_scsi_timed_out -> EH); a lost
 * device or PHY is a hotplug event. An error the device reported in its
 * taskfile is left to ata_eh_analyze_tf (err_mask 0). */
static void classify(struct sata_port *p,int e)
{
    uint32_t errors=p->errors;
    p->err_mask=0;p->eh_reset=false;
    if(!e || e==-FS_EINVAL)return;
    if(e==SATA_TIMEOUT) {p->err_mask=ATA_AC_TIMEOUT;p->eh_reset=true;return;}
    if(e==SATA_NO_DEVICE || p->gone) {p->err_mask=ATA_AC_HSM;p->eh_reset=true;return;}
    if(kind(p)==SATA_AHCI && errors) {
        if(errors&(1u<<30))p->err_mask|=ATA_AC_DEV;
        if(errors&(1u<<4)) {p->err_mask|=ATA_AC_HSM;p->eh_reset=true;}
        if(errors&((1u<<29)|(1u<<28))) {p->err_mask|=ATA_AC_HOST_BUS;p->eh_reset=true;}
        if(errors&(1u<<27)) {p->err_mask|=ATA_AC_ATA_BUS;p->eh_reset=true;}
        if(errors&((1u<<29)|(1u<<27)|(1u<<23)|(1u<<22)|(1u<<6)|(1u<<4)))p->eh_reset=true; /* PORT_IRQ_FREEZE */
        return;
    }
    if(kind(p)==SATA_PDC && errors) {
        if(errors&(1u<<21))p->err_mask|=ATA_AC_DEV;                       /* PDC_DRIVE_ERR */
        if(errors&((1u<<19)|(1u<<20)))p->err_mask|=ATA_AC_OTHER;            /* OVERRUN/UNDERRUN */
        if(errors&((1u<<13)|(1u<<14)))p->err_mask|=ATA_AC_ATA_BUS;          /* PDC2 HBA/DMA count */
        if(errors&((1u<<8)|(1u<<9)|(1u<<10)|(1u<<12)|(1u<<22)|(1u<<23)))p->err_mask|=ATA_AC_HOST_BUS;
        return;
    }
    if(errors&2) {p->err_mask=ATA_AC_HOST_BUS;return;}
    if(p->status!=0xff && !(p->status&0x80) && (p->status&0x21))return;   /* device error */
    p->err_mask=ATA_AC_HSM;p->eh_reset=true;
}
/* fx-ataerr round 2: the result taskfile's LBA (Linux v6.12 libata-core.c
 * ata_tf_read_block; ATA/ATAPI-6 "Error outputs": the first sector in
 * error). AHCI: libahci.c ahci_qc_fill_rtf takes it from the D2H Register
 * FIS of the received FIS area (PxFB = table + 1024, RX_FIS_D2H_REG 0x40)
 * through libata-sata.c ata_tf_from_fis; no NCQ is enabled, so there is no
 * SDB FIS or NCQ Command Error log to read. SFF-style ports: libata-sff.c
 * ata_sff_tf_read, the high bytes with HOB set in Device Control; ServerWorks:
 * sata_svw.c k2_sata_tf_read, 16-bit registers with HOB in the high byte. */
static uint64_t result_lba(struct sata_port *p,bool ext,uint8_t ctl)
{
    uint64_t lba;
    if(kind(p)==SATA_AHCI) {
        const uint8_t *fis=p->table+1024+0x40;
        lba=fis[4]|(uint64_t)fis[5]<<8|(uint64_t)fis[6]<<16;
        if(ext)return lba|(uint64_t)fis[8]<<24|(uint64_t)fis[9]<<32|(uint64_t)fis[10]<<40;
        return lba|(uint64_t)(fis[7]&15)<<24;
    }
    if(kind(p)==SATA_SVW) {
        uint32_t l=pr(p,p->tf[3],2),m=pr(p,p->tf[4],2),h=pr(p,p->tf[5],2);
        lba=(l&255)|(uint64_t)(m&255)<<8|(uint64_t)(h&255)<<16;
        if(ext)return lba|(uint64_t)(l>>8&255)<<24|(uint64_t)(m>>8&255)<<32|(uint64_t)(h>>8&255)<<40;
        return lba|(uint64_t)(pr(p,p->tf[6],2)&15)<<24;
    }
    lba=pr(p,p->tf[3],1)|(uint64_t)pr(p,p->tf[4],1)<<8|(uint64_t)pr(p,p->tf[5],1)<<16;
    if(!ext)return lba|(uint64_t)(pr(p,p->tf[6],1)&15)<<24;
    pw(p,p->control,1,(uint8_t)(ctl|0x80));
    lba|=(uint64_t)pr(p,p->tf[3],1)<<24|(uint64_t)pr(p,p->tf[4],1)<<32|(uint64_t)pr(p,p->tf[5],1)<<40;
    pw(p,p->control,1,ctl);
    return lba;
}
static bool read_command(uint8_t c) {return c==0x20 || c==0x24 || c==0xc8 || c==0x25;}
/* Linux v6.12 ahci_qc_fill_rtf: successful PIO data-in ends in the PIO
 * Setup FIS's E_Status, without a new D2H FIS. Failed commands use D2H;
 * a timeout/pre-issue/host error has no reliable new result FIS. */
static void ahci_result(struct sata_port *p,const struct sata_taskfile *tf,int e)
{
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    const volatile uint8_t *fis=p->table+1024;
    if(!e && (tf->command==0xec || (read_command(tf->command) && !tf->dma))) {
        fis+=0x20;p->status=fis[15];p->error=fis[3];
    } else if(!e || (p->errors&(1u<<30))) {
        fis+=0x40;p->status=fis[2];p->error=fis[3];
    } else {
        uint32_t tfd=rd(p->host,5,0x120+0x80*p->number,4);
        p->status=(uint8_t)tfd;p->error=(uint8_t)(tfd>>8);
    }
}
static int execute(struct sata_port *p,unsigned unit,struct sata_taskfile *tf,
                    void *buffer,unsigned bytes,unsigned timeout)
{
    if(!p || !p->host || !p->table || p->active || p->frozen || p->stopped || p->gone ||
        unit>1 || !(p->units&(1u<<unit)) || bytes>SATA_DMA_BYTES || (bytes && !buffer))return -FS_EINVAL;
    struct sata_host *h=p->host;bool packet=kind(p)==SATA_PDC && (tf->dma || !bytes);
    bool hardware=kind(p)==SATA_AHCI || tf->dma || packet,issued=false;
    uint64_t started=h->io->now(h->ctx);
    uint8_t ctl=hardware ? 0 : 2;
    p->active=true;p->dma=tf->dma;p->irq_status=p->errors=0;
    p->command=tf->command;p->issued=false;p->status=p->error=0;
    p->lba_valid=false;p->lba=0;p->moved=0;
    tf->low[6]=(uint8_t)(0xa0|(unit<<4)|(tf->low[6]&0x4f));
    if(hardware && bytes && tf->write)memcpy(p->bounce,buffer,bytes);
    int e=0;
    if(kind(p)!=SATA_AHCI) {
        pw(p,p->control,1,ctl);
        /* VIA resets Device on a control/IEN transition, so always reload
         * Device after control, as svia_tf_load does. */
        pw(p,p->tf[6],1,tf->low[6]);if(delay(h,1))e=-FS_EIO;
        if(!e && (!status(p,false) || status(p,false)==0xff)) {e=SATA_NO_DEVICE;goto done;}
        /* Ignore the previous command's ERR bit before issuing a new one. */
        if(!e)e=wait_reg(h,p->control,1,0x88,0,30000);
    } else if(rd(h,5,0x138+0x80*p->number,4)&1)e=-FS_EIO;
    /* libahci ahci_qc_issue: the previous PxCI completion is the idle
     * proof. PxTFD can still contain the PIO Setup DRQ after a successful
     * data-in, whose final status was E_Status, so do not poll it here. */
    if(e)goto done;
    uint64_t command_deadline=h->io->now(h->ctx)+timeout;
    (void)sata_port_irq(p);p->irq_status=p->errors=0;
    p->commands++;p->issued=issued=true;
    if(kind(p)==SATA_AHCI)ahci_command(p,tf,bytes);
    else if(packet) {if(bytes)make_prd(p,bytes);pdc_packet(p,tf);}
    else {
        taskfile_load(p,tf);
        if(tf->dma) {
            make_prd(p,bytes);
            pw(p,regadd(p->bm,4),4,p->table_phys);
            if(kind(p)!=SATA_SIL)pw(p,p->bm,1,tf->write ? 0 : 8);
            __atomic_thread_fence(__ATOMIC_RELEASE);
            if(kind(p)==SATA_SVW)pw(p,p->bm,1,tf->write ? 1 : 9);
        }
        pw(p,p->tf[7],1,tf->command);(void)status(p,false);
        if(tf->dma && kind(p)!=SATA_SVW)pw(p,kind(p)==SATA_SIL ? p->bm2 : p->bm,1,tf->write ? 1 : 9);
    }
    if(!hardware && bytes) {
        uint8_t *buf=buffer;
        for(unsigned at=0;at<bytes && !e;at+=512) {
            e=wait_status(p,8,0,command_deadline);if(e)break;
            for(unsigned w=0;w<256;w++) {
                if(tf->write)pw(p,p->tf[0],2,fs_rd16(buf+at+2*w));
                else fs_wr16(buf+at+2*w,(uint16_t)pr(p,p->tf[0],2));
            }
            p->moved=at/512+1;                  /* fx-ataerr round 2: whole PIO blocks */
            if(delay(h,1))e=-FS_EIO;
        }
    }
    if(!e && hardware) {
        for(;;) {
            (void)sata_port_irq(p);
            if(p->gone || p->errors) {
                e=-FS_EIO;
                break;
            }
            bool complete=kind(p)==SATA_AHCI ? !(rd(h,5,0x138+0x80*p->number,4)&1) : (p->irq_status&4)!=0;
            if(complete)break;
            if(h->io->now(h->ctx)>=command_deadline) {e=SATA_TIMEOUT;break;}
            if(delay(h,1000)) {e=-FS_EIO;break;}
        }
    }
    if(!e && kind(p)!=SATA_AHCI)e=wait_status(p,0,8,command_deadline);
done:
    if(kind(p)==SATA_AHCI) {
        (void)sata_port_irq(p);
        if(!e && (p->errors || p->gone))e=-FS_EIO;
        ahci_result(p,tf,e);
        /* Linux v6.12 ahci_qc_complete / ata_qc_complete: CI retirement
         * and the error IRQ state decide success. qc_fill_rtf only saves
         * the result; a PIO Setup E_Status may still describe DRQ. */
        if(e && p->starting)sata_start_failed(h,p->number,tf->command==0xec ? "identify" : "probe-command",e,started);
    }
    if(tf->dma && kind(p)!=SATA_AHCI && kind(p)!=SATA_PDC && !sata_port_stop(p)) {p->stopped=true;e=-FS_EIO;}
    if(e && hardware) {
        /* Retain all pinned DMA memory on an uncertain stop. */
        if(kind(p)==SATA_AHCI ? ahci_command_stop(p)!=0 : !sata_port_stop(p))p->stopped=true;
    }
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if(!e && hardware && bytes && !tf->write)memcpy(buffer,p->bounce,bytes);
    /* fx-ataerr round 2: the device's own error names its first bad sector
     * (fill_result_tf -> qc_fill_rtf for every failed qc). The sectors of a
     * failed hardware read before it are in the bounce: they are copied out
     * now, before EH's commands reuse it, as a direct DMA would have left
     * them in the caller's pages (partial completion, sd_completed_bytes). */
    if(e==-FS_EIO && issued && !p->gone && p->status!=0xff && !(p->status&0x80) && (p->status&0x21)) {
        p->lba=result_lba(p,tf->ext || tf->command==0xea,ctl);p->lba_valid=true;
        if(hardware && bytes)p->moved=bytes/512;
        uint64_t start=tf->low[3]|(uint64_t)tf->low[4]<<8|(uint64_t)tf->low[5]<<16|
            (tf->ext ? (uint64_t)tf->high[3]<<24|(uint64_t)tf->high[4]<<32|(uint64_t)tf->high[5]<<40 :
                       (uint64_t)(tf->low[6]&15)<<24);
        if(hardware && bytes && read_command(tf->command) && !p->stopped && p->lba>start && p->lba-start<bytes/512)
            memcpy(buffer,p->bounce,(size_t)(p->lba-start)*512);
    }
    p->active=false;
    if(e && e!=SATA_NO_DEVICE)p->frozen=true;
    classify(p,e);
    return e;
}

int sata_identify(struct sata_port *p,unsigned unit,uint8_t id[512])
{
    if(!p || !p->host || !id)return -FS_EINVAL;
    struct sata_taskfile tf={.command=0xec};
    int e=execute(p,unit,&tf,id,512,30000);
    if(e && kind(p)!=SATA_AHCI && pr(p,p->tf[4],1)==0x14 && pr(p,p->tf[5],1)==0xeb) {
        p->frozen=false;return SATA_PACKET;
    }
    return e;
}
int sata_probe(struct sata_port *p,unsigned unit,uint8_t id[512])
{
    if(!p || unit>1 || !(p->units&(1u<<unit)))return SATA_NO_DEVICE;
    if(!p->host || !p->table || !id)return -FS_EINVAL;
    if(!(p->host->implemented&(1u<<p->number)))return SATA_NO_DEVICE;
    int e=kind(p)==SATA_AHCI ? ahci_hardreset(p,unit,p->host->io->now(p->host->ctx)+30000) : link_resume(p,unit,false,0);
    if(e==SATA_CHANGED)return -FS_EOPNOTSUPP;
    if(e)return e;
    if(!p->reset_done) {
        for(unsigned u=0;u<2;u++)if(p->units&(1u<<u)) {e=pata_pio0(p,u,false);if(e)return e;}
        e=softreset(p,unit);p->reset_done=true;
        if(e && e!=SATA_NO_DEVICE)return e;
    }
    /* Retire reset's own PHY/status edges while frozen, then thaw before
     * internal commands (notably Promise's sequence-engine SET FEATURES). */
    (void)sata_port_irq(p);p->gone=false;p->irq_status=p->errors=0;
    sata_port_interrupts(p,true);
    p->frozen=false;
    e=sata_identify(p,unit,id);p->starting=false;return e;
}
int sata_set_mode(struct sata_port *p,unsigned unit,const uint8_t id[512])
{
    if(!p || !id)return -FS_EINVAL;
    if(!(fs_rd16(id+98)&0x100) || !(fs_rd16(id+106)&4))return -FS_EOPNOTSUPP;
    /* fx-ataerr: modes libata's speed-down took away (ata_down_xfermask_limit). */
    unsigned mask=fs_rd16(id+176)&0x7f&~(unsigned)p->udma_off[unit&1];
    int mode=kind(p)==SATA_SIL ? 5 : 6;
    while(mode>=0 && !(mask&(1u<<mode)))mode--;
    if(mode<0)return -FS_EOPNOTSUPP;
    if(p->pata) {
        /* Linux v6.12 ata_dev_xfermask clears MWDMA and UDMA for an
         * ATA_QUIRK_NODMA device on every port, and ata_is_40wire applies
         * ATA_QUIRK_IVB (review rv-piixmwdma-r2): a listed drive on a SATA
         * controller's PATA port runs PIO, as on the PATA chipsets. */
        unsigned quirks=ata_id_quirks(id);
        if(quirks&ATA_QUIRK_NODMA)return -FS_EOPNOTSUPP;
        bool cable80=true;
        if(kind(p)==SATA_ICH) {
            if(mode>5)mode=5;
            cable80=(rd(p->host,SATA_CONFIG,0x54,1)&(0x30u<<(2*p->number)))!=0;
        } else if(kind(p)==SATA_SIS)cable80=!(rd(p->host,SATA_CONFIG,0x50+2*p->number,2)&0x8000);
        else if(kind(p)==SATA_PDC)cable80=!(pr(p,regadd(p->tf[0],0x63),1)&1);
        else if(kind(p)==SATA_VIA)cable80=!(rd(p->host,SATA_CONFIG,0xb3,1)&0x10);
        if(!cable80 || ata_is_40wire(id,quirks))if(mode>2)mode=2;
        int e=pata_pio0(p,unit,true);if(e)return e;
        e=pata_dma_timing(p,unit,(unsigned)mode);if(e)return e;
    }
    if(kind(p)==SATA_SIL && p->host->pci->device==0x3112) {
        /* sil_quirks: every affected first-generation Seagate model. */
        static const char *const mod15[]={"ST320012AS","ST330013AS","ST340017AS","ST360015AS",
            "ST380023AS","ST3120023AS","ST340014ASL","ST360014ASL","ST380011ASL",
            "ST3120022ASL","ST3160021ASL","TOSHIBA MK2561GSYN"};
        char model[41];for(unsigned i=0;i<40;i++)model[i]=(char)id[54+(i^1)];
        unsigned len=40;while(len && (model[len-1]==' ' || !model[len-1]))len--;model[len]=0;
        for(unsigned i=0;i<ARRAY_SIZE(mod15);i++)if(!strncmp(model,mod15[i],sizeof(model)))p->max_sectors=15;
    }
    if(kind(p)==SATA_VIA && p->number==2) {
        if(rd(p->host,SATA_CONFIG,0xb3,1)&0x10)if(mode>2)mode=2;
        static const unsigned timing[]={0xee,0xe8,0xe6,0xe4,0xe2,0xe1,0xe0};
        wr(p->host,SATA_CONFIG,0xb3-unit,1,timing[mode]);
    }
    struct sata_taskfile tf={.command=0xef};tf.low[1]=3;tf.low[2]=(uint8_t)(0x40+mode);
    int e=execute(p,unit,&tf,NULL,0,30000);
    if(!e && kind(p)==SATA_SIL) {
        unsigned r=sil_regs[p->number][7];uint32_t v=rd(p->host,5,r,4);
        wr(p->host,5,r,4,(v&~0x33u)|3);(void)rd(p->host,5,r,4);
    }
    if(!e) {
        uint8_t verified[512];e=sata_identify(p,unit,verified);
        if(!e && ((fs_rd16(verified+176)>>8)!=(1u<<mode) ||
            memcmp(id+20,verified+20,20) || memcmp(id+54,verified+54,40)))e=-FS_EIO;
        if(e)p->frozen=true;
    }
    return e ? e : mode;
}
int sata_rw(struct sata_port *p,unsigned unit,bool ext,uint64_t lba,uint32_t n,void *buffer,bool write,bool dma)
{
    if(!p || !p->host || !n || n>p->max_sectors || n>128 || lba>=(ext ? (1ull<<48) : (1ull<<28)) ||
        n>(ext ? (1ull<<48) : (1ull<<28))-lba)return -FS_EINVAL;
    struct sata_taskfile tf={.ext=ext,.write=write,.dma=dma};
    tf.command=dma ? (write ? (ext ? 0x35 : 0xca) : (ext ? 0x25 : 0xc8)) :
        (write ? (ext ? 0x34 : 0x30) : (ext ? 0x24 : 0x20));
    tf.low[2]=(uint8_t)n;tf.low[3]=(uint8_t)lba;tf.low[4]=(uint8_t)(lba>>8);tf.low[5]=(uint8_t)(lba>>16);
    tf.low[6]=(uint8_t)(0x40|(ext ? 0 : (lba>>24)&15));
    if(ext) {tf.high[2]=(uint8_t)(n>>8);tf.high[3]=(uint8_t)(lba>>24);tf.high[4]=(uint8_t)(lba>>32);tf.high[5]=(uint8_t)(lba>>40);}
    return execute(p,unit,&tf,buffer,n*512,30000);
}
int sata_flush(struct sata_port *p,unsigned unit,bool extended)
{
    struct sata_taskfile tf={.command=extended ? 0xea : 0xe7};
    return execute(p,unit,&tf,NULL,0,60000);
}
int sata_recover(struct sata_port *p,unsigned unit,const uint8_t expected[512],uint64_t deadline)
{
    if(!p || !p->host || !p->table || !expected || unit>1 || !(p->units&(1u<<unit)))return -FS_EINVAL;
    if(p->active || p->stopped)return -FS_EBUSY;
    p->frozen=true;
    sata_port_interrupts(p,false);
    if(kind(p)==SATA_VIA && p->host->pci->device==0x3249 && !p->pata && pr(p,scr_reg(p,1,0),4)==0x1000500)
        wr(p->host,SATA_CONFIG,0x52,1,rd(p->host,SATA_CONFIG,0x52,1)|4);
    if(kind(p)==SATA_PDC && !p->pata) {
        unsigned v=rd(p->host,3,0x49,1),mask=0x10u<<p->number;
        wr(p->host,3,0x49,1,v&~mask);(void)rd(p->host,3,0x49,1);
        if(delay(p->host,100))return -FS_EIO;
        wr(p->host,3,0x49,1,v|mask);(void)rd(p->host,3,0x49,1);
    }
    if(kind(p)!=SATA_AHCI && !sata_port_stop(p)) {p->stopped=true;return -FS_EIO;}
    /* Never touch VT6420 SCR after its controlled boot sequence. */
    bool vt6420=kind(p)==SATA_VIA && p->host->pci->device==0x3149;
    int e=kind(p)==SATA_AHCI ? ahci_hardreset(p,unit,deadline) : vt6420 ? 0 : link_resume(p,unit,true,0);
    if(e && p->stopped)return -FS_EIO;
    if(e==SATA_CHANGED)return e;
    if(!e)e=softreset(p,unit);
    if(e)return SATA_RESET_FAILED;              /* fx-ataerr round 2: ata_eh_reset failed */
    if(kind(p)==SATA_AHCI)ahci_clear_pending(p);
    p->gone=false;p->frozen=false;
    /* fx-ataerr round 2: libata-core.c ata_dev_revalidate. IDENTIFY that
     * fails is -EIO; a packet signature where a disk was, or other serial,
     * model, capacity or LBA48 size words, is another device
     * (ata_dev_same_device, the n_sectors check: -ENODEV). */
    uint8_t id[512];e=sata_identify(p,unit,id);
    if(e==SATA_PACKET)e=SATA_CHANGED;
    else if(e)e=-FS_EIO;
    if(!e && (memcmp(id+20,expected+20,20) || memcmp(id+54,expected+54,40) ||
        memcmp(id+120,expected+120,4) || memcmp(id+200,expected+200,8)))e=SATA_CHANGED;
    if(!e) {
        int mode=sata_set_mode(p,unit,id);
        if(mode<0 && !(p->pata && mode==-FS_EOPNOTSUPP))e=-FS_EIO;
    }
    if(e)p->frozen=true;
    else sata_port_interrupts(p,true);
    return e;
}
/* fx-ataerr: libahci.c ahci_error_handler for a port that is not frozen:
 * "restart engine" (stop, then start, with PxSERR/PxIS acknowledged as
 * ahci_error_intr and ahci_port_resume do), then ata_eh_thaw_port. Other
 * controllers only need their latched status acknowledged; the failed
 * command already stopped their bus master (execute). */
int sata_thaw(struct sata_port *p)
{
    if(!p || !p->host || !p->table || p->active || p->stopped || p->gone)return -FS_EBUSY;
    if(kind(p)==SATA_AHCI) {
        if(ahci_command_stop(p)) {p->stopped=true;return -FS_EIO;}
        ahci_clear_pending(p);
        ahci_start_engine(p);
    }
    (void)status(p,true);
    (void)sata_port_irq(p);p->irq_status=p->errors=0;
    p->frozen=false;
    sata_port_interrupts(p,true);
    return 0;
}
/* fx-ataerr: libata-sata.c sata_down_spd_limit (spd_limit 0) and
 * sata_set_spd: mask off the highest allowed speed and every speed at or
 * above the current one. AHCI applies SPD with the PHY disabled at the next
 * hardreset; the other transports retain their existing SCR update.
 * No SCR access (ICH, PATA ports, VT6420 after its boot sequence): no link
 * speed to lower, as sata_scr_valid fails in the donor. */
int sata_down_spd_limit(struct sata_port *p,unsigned unit)
{
    if(!p || !p->host || !has_scr(p) || (kind(p)==SATA_VIA && p->host->pci->device==0x3149))return -FS_EOPNOTSUPP;
    uint32_t sstatus=pr(p,scr_reg(p,0,unit),4),spd=(sstatus&15)==3 ? (sstatus>>4)&15 : p->sata_spd;
    uint32_t mask=p->spd_limit;
    if(mask<=1)return -FS_EINVAL;
    mask&=~(1u<<(fls32(mask)-1));
    if(spd>1)mask&=(1u<<(spd-1))-1;
    else if(p->sata_spd)return -FS_EINVAL;
    if(!mask)return -FS_EINVAL;
    p->spd_limit=mask;
    if(kind(p)==SATA_AHCI)return 0; /* sata_set_spd in the next hardreset */
    struct sata_reg ctl=scr_reg(p,2,unit);
    pw(p,ctl,4,(pr(p,ctl,4)&~0xf0u)|((fls32(mask)&15)<<4));(void)pr(p,ctl,4);
    return 0;
}
