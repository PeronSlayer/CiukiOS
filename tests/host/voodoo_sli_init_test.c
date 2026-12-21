/* SPDX-License-Identifier: GPL-2.0-only
 * Complete original paired init bodies on independent register domains.
 * This is initialization/authority evidence, not a paired raster model or
 * evidence that the kernel binding already reserves a second add-in card. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "voodoo_model.h"
#include "../../src/kernel/drivers/video/voodoo/voodoo_hw.c"

struct endpoint { struct vm model; struct voodoo_board board; unsigned index; };
struct event { unsigned kind, endpoint, at, first, last; };
static struct endpoint endpoints[2];
static struct event events[16384];
static unsigned calls, fail_at, nevents, injected, pair_callbacks[2];
static int recording, clock_mode;
static uint64_t ticks;
static unsigned previous_kind, previous_at, previous_endpoint;
static struct endpoint saved[2];
/* cvg/init/sst1init.h: SST_FBI_DACTYPE_PROXY (view macros are undefined). */
#define ORIGINAL_PROXY_DAC 3u
static int event(struct endpoint *p, unsigned kind, unsigned at)
{
    assert(!endpoints[0].board.fault && !endpoints[1].board.fault);
    unsigned n=++calls;
    pair_callbacks[p->index]++;
    if (fail_at==n) { p->board.fault=-5; p->board.reason="injected"; return 0; }
    if (recording) {
        if (nevents && kind==0 && previous_kind==kind && previous_at==at && previous_endpoint==p->index)
            events[nevents-1].last=n;
        else {
            assert(nevents<sizeof(events)/sizeof(*events));
            events[nevents++]=(struct event){kind,p->index,at,n,n};
        }
        previous_kind=kind; previous_at=at; previous_endpoint=p->index;
    }
    return 1;
}
static uint32_t read_model(void *ctx,uint32_t at)
{
    struct endpoint *p=ctx;
    if (!event(p,0,at)) return 0;
    if (!p->model.cvg && endpoints[1].model.cfg[4]==endpoints[0].board.phys_addr) {
        /* SST-1 moved the slave BAR. Its old physical alias is absent;
         * reads at the shared master aperture follow PCI ownership. */
        assert(p->index==0);
        unsigned owner=(vm_enable(&endpoints[0].model)&(1u<<10)) ? 1u : 0u;
        return vm_read(&endpoints[owner].model,at);
    }
    return vm_read(&p->model,at);
}
static void bus_write(struct endpoint *p,uint32_t at,uint32_t value,int half)
{
    unsigned first=p->index,last=p->index;
    if (!p->index && !p->model.cvg && endpoints[1].model.cfg[4]==endpoints[0].board.phys_addr) last=1;
    if (!p->index && p->model.cvg && (vm_enable(&endpoints[1].model)&0xff800000u)==
        (endpoints[0].board.phys_addr | (1u<<23))) {
        uint32_t reg=(at>>2)&255u;
        if (at>=VD_LFB_ADDR || !vm_direct_reg(reg)) last=1;
    }
    for (unsigned i=first;i<=last;i++) {
        struct vm *m=&endpoints[i].model;
        if (at<0x200000u) {
            uint32_t reg=(at>>2)&255u;
            uint32_t required=vm_direct_reg(reg) ? VD_INITWR_EN : VD_PCI_FIFOWR_EN;
            /* With the shared SST-1 decode, disabled init writes are how
             * upstream addresses only the other participant. */
            if (!(vm_enable(m)&required)) continue;
        }
        if (half) vm_write16(m,at,value); else vm_write(m,at,value);
    }
}
static void write_model(void *ctx,uint32_t at,uint32_t value)
{
    struct endpoint *p=ctx;
    if (event(p,1,at)) bus_write(p,at,value,0);
}
static void write16_model(void *ctx,uint32_t at,uint32_t value)
{
    struct endpoint *p=ctx;
    if (event(p,2,at)) bus_write(p,at,value,1);
}
static uint32_t config_read(void *ctx,uint32_t at)
{
    struct endpoint *p=ctx;
    return event(p,3,at) ? vm_cfg_read(&p->model,at) : 0;
}
static void config_write(void *ctx,uint32_t at,uint32_t value)
{
    struct endpoint *p=ctx;
    assert(at==0x10 || at==VD_PCI_INIT_ENABLE || at==VD_PCI_BUS_SNOOP0 || at==VD_PCI_BUS_SNOOP1 ||
           at==VD_PCI_SIPROCESS || at==VD_PCI_VCLK_ENABLE || at==VD_PCI_VCLK_DISABLE);
    if (event(p,4,at)) vm_cfg_write(&p->model,at,value);
}
static uint64_t clock_read(void *ctx)
{
    (void)ctx;
    if (clock_mode==1) return 100;
    if (clock_mode==2) return ticks++ ? 99 : 100;
    if (clock_mode==3) return ++ticks*VOODOO_WAIT_US;
    return ++ticks/1024u;
}
static void delay_model(void *ctx,uint32_t us)
{
    struct endpoint *p=ctx;
    if (event(p,5,us)) vm_delay(&p->model,us);
}
static void prepare(int cvg)
{
    memset(endpoints,0,sizeof(endpoints));
    for (unsigned i=0;i<2;i++) {
        struct endpoint *p=endpoints+i;
        p->index=i;
        vm_init(&p->model,cvg,DAC_ICS,4,2,4,4);
        const struct voodoo_io direct={&p->model,vm_cfg_read,vm_cfg_write,vm_read,vm_write,vm_write16, vm_now, vm_delay, vm_lfb};
        assert(!voodoo_board_init(&p->board,&direct,cvg ? 2 : 1,2));
        assert(!voodoo_video_open(&p->board,640,480,60,2,1));
        p->board.io=(struct voodoo_io){p,config_read,config_write,read_model,write_model,write16_model,clock_read,delay_model,NULL};
        p->board.phys_addr=0xd0000000u+i*VD_BAR_BYTES;
        p->model.cfg[4]=p->board.phys_addr;
        p->board.sli_detected=1;
    }
    endpoints[0].board.peer=&endpoints[1].board;
    endpoints[1].board.peer=&endpoints[0].board;
    /* Upstream selects the same static timing object on both cards. The
     * owner copied it before mutation; preserve that identity for this
     * pair's equal selected timing, never a dangling stack pointer. */
    endpoints[1].board.init_timing=endpoints[0].board.init_timing;
    endpoints[0].board.tmu_config=3u<<3;
    endpoints[0].board.fbi_config=2; /* original SST-1 SLI master strap: 54 MHz */
    calls=nevents=0; ticks=0; pair_callbacks[0]=pair_callbacks[1]=0;
    previous_kind=previous_at=previous_endpoint=UINT32_MAX;
}
static void destroy(void)
{
    vm_free(&endpoints[0].model); vm_free(&endpoints[1].model);
}
static int setup(struct voodoo_init *u,int cvg)
{
    return cvg ? vinit_cvg_sst1InitSli(u,u,&endpoints[1].board) :
                 vinit_sst1_sst1InitSli(u,u,&endpoints[1].board);
}
static int shutdown_pair(struct voodoo_init *u,int cvg)
{
    return cvg ? vinit_cvg_sst1InitShutdownSli(u,u) : vinit_sst1_sst1InitShutdownSli(u,u);
}
static void check_setup(int cvg)
{
    const struct voodoo_board *m=&endpoints[0].board,*s=&endpoints[1].board;
    assert(!m->fault && !s->fault && pair_callbacks[0] && pair_callbacks[1]);
    assert((endpoints[0].model.fbi[VR_FBIINIT1] & (1u<<23))!=0);
    assert((endpoints[1].model.fbi[VR_FBIINIT1] & (1u<<23))!=0);
    if (cvg) {
        /* Original tiles-in-X/2 = 10, 480 lines: 10*((240+32)/32)=80 pages. */
        assert(m->video_memoffset==80 && s->video_memoffset==80);
        assert(((endpoints[0].model.fbi[VR_FBIINIT4]>>VD_MEM_FIFO_ROW_BASE_SHIFT)&1023u)==240);
        assert((vm_enable(&endpoints[1].model)&0xff800000u)==(0xd0000000u | (1u<<23)));
        assert(endpoints[0].model.fbi_init6 & (1u<<8));
        assert(!(endpoints[1].model.fbi_init6 & (1u<<8)));
        assert(endpoints[1].model.cfg[4]==s->phys_addr);
    } else assert(endpoints[1].model.cfg[4]==m->phys_addr);
}
static void exercise(int cvg)
{
    prepare(cvg);
    struct voodoo_init u=vinit_begin(&endpoints[0].board);
    assert(setup(&u,cvg)); check_setup(cvg);
    for (unsigned i=0;i<2;i++) {
        struct voodoo_board *b=&endpoints[i].board;
        uint32_t original=b->init_enable;
        assert(!ini_config_write(b,VD_PCI_INIT_ENABLE,original | VD_FBIINIT23_REMAP));
        assert(!ini_config_write(b,VD_PCI_INIT_ENABLE,original));
        unsigned before=calls;
        assert(ini_config_write(b,VD_PCI_INIT_ENABLE,original ^ (1u<<10))==-22);
        assert(ini_config_write(b,VD_PCI_INIT_ENABLE,original ^ VD_SCANLINE_SLI_SLV)==-22);
        assert(ini_config_write(b,VD_PCI_INIT_ENABLE,original ^ (1u<<24))==-22);
        assert(calls==before && !b->fault);
    }
    if (!cvg) {
        assert(vinit_sst1_sst1InitSliPciOwner(&u,&u,1u<<10));
        assert(!u.master_pci_owner);
        assert((vm_enable(&endpoints[0].model)&(1u<<10)) && (vm_enable(&endpoints[1].model)&(1u<<10)));
        assert(vinit_sst1_sst1InitSliPciOwner(&u,&u,0));
        assert(u.master_pci_owner);
        assert(!(vm_enable(&endpoints[0].model)&(1u<<10)) && !(vm_enable(&endpoints[1].model)&(1u<<10)));
    }
    assert(shutdown_pair(&u,cvg));
    assert(!(endpoints[0].model.fbi[VR_FBIINIT1]&(1u<<23)));
    assert(!(endpoints[1].model.fbi[VR_FBIINIT1]&(1u<<23)));
    assert(!(vm_enable(&endpoints[1].model)&0xff800c00u));
    assert(endpoints[1].model.cfg[4]==endpoints[1].board.phys_addr);
    assert(!endpoints[0].model.init_violations && !endpoints[1].model.init_violations);
    destroy();
}
static void authority(int cvg)
{
    prepare(cvg);
    struct voodoo_init u=vinit_begin(&endpoints[0].board);
    unsigned before=calls;
    assert(ini_config_write(u.b,VD_PCI_INIT_ENABLE,u.b->init_enable | VD_SCANLINE_SLI_SLV)==-22);
    assert(calls==before);
    assert(vinit_check(&u,&endpoints[1].board));
    assert(u.b==&endpoints[1].board);
    vinit_read(&u,&u,0); /* addressing the master must not select its PCI config */
    assert(u.b==&endpoints[1].board);
    endpoints[0].model.fb[0]=0x11; endpoints[0].model.fb[1]=0x22;
    endpoints[1].model.fb[0]=0x33; endpoints[1].model.fb[1]=0x44;
    assert(vinit_lfb_get(&u,0,0)==0x4433);
    assert(u.b==&endpoints[1].board);
    vinit_config_write(&u,0x10,0xc0000000u);
    assert(endpoints[1].board.fault==-22);
    unsigned saved=calls;
    vinit_write(&u,&u,0,0);
    assert(calls==saved && endpoints[0].board.fault);
    destroy();
    prepare(cvg); u=vinit_begin(&endpoints[0].board);
    assert(!vinit_check(&u,(void *)(uintptr_t)0x1234));
    assert(!calls && endpoints[0].board.fault==-22);
    destroy();
    if (!cvg) {
        prepare(cvg); u=vinit_begin(&endpoints[0].board);
        assert(vinit_sst1_sst1InitSetTripleBuffering(&u,&u,1));
        assert(endpoints[0].board.triple_buffer && !endpoints[1].board.triple_buffer);
        assert(vinit_sst1_sst1InitSetTripleBuffering(&u,&u,0));
        assert(!endpoints[0].board.triple_buffer);
        destroy();
    }
}
static int operation(struct voodoo_init *u,int cvg,unsigned op)
{
    if (!op || op==7) return setup(u,cvg);
    if (op==1) return shutdown_pair(u,cvg);
    if (op==3) return cvg ? vinit_cvg_sst1InitShutdown(u,u) : vinit_sst1_sst1InitShutdown(u,u);
    if (op==4) return !voodoo_sli_setup(&endpoints[0].board,&endpoints[1].board);
    if (op==5) return !voodoo_sli_shutdown(&endpoints[0].board);
    if (op==6) return !voodoo_sli_pci_owner(&endpoints[0].board,true);
    if (op==8) {
        struct voodoo_init_clock clock={0};
        if (!vinit_check(u,&endpoints[1].board)) return 0;
        int ok=vinit_cvg_sst1InitComputeClkParams(u,65.0f,&clock);
        return ok && vinit_cvg_sst1InitSetGrxClk(u,&endpoints[1].board,&clock);
    }
    return vinit_sst1_sst1InitSliPciOwner(u,u,1u<<10);
}
static void failure_sweep(int cvg,unsigned op)
{
    prepare(cvg);
    struct voodoo_init u=vinit_begin(&endpoints[0].board);
    if (op==7) {
        endpoints[1].board.grx_mhz=50;
        endpoints[1].board.fbi_mem_mb=2;
        endpoints[1].board.tmu_mem_mb[0]=endpoints[1].board.tmu_mem_mb[1]=2;
    } else if (op==8) endpoints[1].board.original_dac=ORIGINAL_PROXY_DAC;
    else if (op && op!=4) {
        assert(setup(&u,cvg)); check_setup(cvg);
        endpoints[0].board.sli_enabled=1;
        endpoints[0].board.master_pci_owner=1;
    }
    memcpy(saved,endpoints,sizeof(saved));
    calls=nevents=0; recording=1;
    u=vinit_begin(&endpoints[0].board);
    assert(operation(&u,cvg,op));
    if (op==3) for (unsigned i=0;i<2;i++) {
        assert(!endpoints[i].board.fault && !endpoints[i].board.grx_done);
        assert(endpoints[i].board.grx_pll.khz==30000);
        assert(!(endpoints[i].model.fbi[VR_FBIINIT2]&VD_EN_DRAM_REFRESH));
        assert(endpoints[i].model.fbi[VR_FBIINIT1]&VD_VIDEO_BLANK_EN);
    }
    recording=0;
    unsigned count=nevents;
    for (unsigned i=0;i<count;i++) {
        const unsigned positions[]={events[i].first,events[i].last};
        for (unsigned k=0;k<2;k++) {
            if (k && positions[0]==positions[1]) continue;
            memcpy(endpoints,saved,sizeof(saved));
            calls=0; ticks=0; fail_at=positions[k];
            u=vinit_begin(&endpoints[0].board);
            (void)operation(&u,cvg,op);
            assert(calls==fail_at && (endpoints[0].board.fault || endpoints[1].board.fault));
            unsigned stopped=calls;
            vinit_write(&u,&u,4u*VR_NOPCMD,0);
            vinit_write(&u,&endpoints[1].board,4u*VR_NOPCMD,0);
            assert(calls==stopped && endpoints[0].board.fault && endpoints[1].board.fault);
            injected++;
        }
    }
    fail_at=0;
    memcpy(endpoints,saved,sizeof(saved));
    destroy();
}
static void bounded(int cvg)
{
    prepare(cvg);
    memcpy(saved,endpoints,sizeof(saved));
    for (int mode=1;mode<=3;mode++) {
        memcpy(endpoints,saved,sizeof(saved));
        calls=0; ticks=0; clock_mode=mode;
        endpoints[1].model.hang=1;
        struct voodoo_init u=vinit_begin(&endpoints[0].board);
        (void)setup(&u,cvg);
        assert(endpoints[0].board.fault || endpoints[1].board.fault);
        assert(calls<=VOODOO_READ_CAP+1u);
    }
    clock_mode=0;
    memcpy(endpoints,saved,sizeof(saved));
    destroy();
}
static void wrapper_refusals(int cvg)
{
    prepare(cvg);
    struct voodoo_board *m=&endpoints[0].board,*s=&endpoints[1].board;
    assert(voodoo_sli_setup(NULL,s)==-22 && voodoo_sli_setup(m,NULL)==-22);
    assert(voodoo_sli_setup(m,m)==-22);
    uint32_t phys=s->phys_addr;
    s->phys_addr=m->phys_addr; assert(voodoo_sli_setup(m,s)==-22);
    s->phys_addr=phys+1u; assert(voodoo_sli_setup(m,s)==-22);
    s->phys_addr=0; assert(voodoo_sli_setup(m,s)==-22); s->phys_addr=phys;
    m->peer=NULL; assert(voodoo_sli_setup(m,s)==-22); m->peer=s;
    s->mapped=false; assert(voodoo_sli_setup(m,s)==-22); s->mapped=true;
    s->video_on=false; assert(voodoo_sli_setup(m,s)==-22); s->video_on=true;
    assert(voodoo_sli_shutdown(m)==-22 && voodoo_sli_pci_owner(m,true)==-22);
    assert(!calls && !m->fault && !s->fault);
    s->fault=-5;
    assert(voodoo_sli_setup(m,s)==-5 && !calls);
    s->fault=0;
    assert(!voodoo_sli_setup(m,s) && m->sli_enabled);
    if (cvg) assert(voodoo_sli_pci_owner(m,true)==-22);
    else {
        assert(!voodoo_sli_pci_owner(m,true) && !m->master_pci_owner);
        assert(!voodoo_sli_pci_owner(m,false) && m->master_pci_owner);
    }
    assert(!voodoo_sli_shutdown(m) && !m->sli_enabled);
    destroy();
}
static void compatibility(int cvg)
{
    prepare(cvg);
    struct voodoo_board *m=&endpoints[0].board,*s=&endpoints[1].board;
    struct voodoo_init u=vinit_begin(m);
    uint64_t writes=endpoints[0].model.writes+endpoints[1].model.writes;
    if (cvg) {
        s->tmus=1; assert(!setup(&u,cvg)); s->tmus=2;
        s->init_timing=&s->init_video; assert(!setup(&u,cvg)); s->init_timing=m->init_timing;
        m->init_video.miscCtrl|=2u; assert(!setup(&u,cvg)); m->init_video.miscCtrl&=~2u;
        s->board_id=m->board_id+1u; assert(!setup(&u,cvg)); s->board_id=m->board_id;
    } else {
        m->tmu_config=0; m->fbi_config=0;
        assert(!setup(&u,cvg));
        m->tmu_config=3u<<3; m->fbi_config=2;
    }
    assert(!m->fault && !s->fault && writes==endpoints[0].model.writes+endpoints[1].model.writes);
    destroy();
    /* Both original video-output branches retain their own clock fields. */
    for (unsigned video16=0;video16<2;video16++) {
        prepare(cvg); m=&endpoints[0].board; s=&endpoints[1].board;
        m->video16=s->video16=video16;
        u=vinit_begin(m); assert(setup(&u,cvg));
        if (cvg) for (unsigned i=0;i<2;i++)
            assert((endpoints[i].model.fbi[VR_FBIINIT1]&(3u<<20))==(video16 ? 3u<<20 : 0u));
        assert(shutdown_pair(&u,cvg)); destroy();
    }
}
static void *allocate(void *ctx,size_t bytes) { (void)ctx; return malloc(bytes); }
static void release(void *ctx,void *p) { (void)ctx; free(p); }
static void configured(int cvg)
{
    prepare(cvg);
    const char cvg_text[]="[VOODOO2]\nSSTV2_MISMATCHED_SLI=1\nSSTV2_SLISWAP=1\n"
        "SSTV2_SLIM_VIN_CLKDEL=2\nSSTV2_SLIM_VOUT_CLKDEL=1\nSSTV2_SLIM_PVOUT_CLKDEL=3\n"
        "SSTV2_SLIS_VIN_CLKDEL=2\nSSTV2_SLIS_VOUT_CLKDEL=1\nSSTV2_SLIS_PVOUT_CLKDEL=3\n"
        "SSTV2_PCIFIFO_LWM=1\nSSTV2_MEMFIFO_LWM=1\n";
    const char sst_text[]="[CFG]\nSST_IGNORE_SLI_CHECK=1\nSST_VIDEO_NOCLEAR=1\n"
        "SST_SLIM_VIN_CLKDEL=2\nSST_SLIM_VOUT_CLKDEL=1\nSST_SLIM_PVOUT_CLKDEL=3\n"
        "SST_SLIS_VIN_CLKDEL=2\nSST_SLIS_VOUT_CLKDEL=1\nSST_SLIS_PVOUT_CLKDEL=3\n"
        "SST_PCIFIFO_LWM=1\nSST_MEMFIFO_LWM=1\n";
    const char *text=cvg ? cvg_text : sst_text;
    const struct cg_ini_memory memory={NULL,allocate,release};
    struct cg_ini *ini=NULL;
    assert(!voodoo_ini_parse(&memory,!cvg,text,strlen(text),&ini));
    assert(ini && !voodoo_ini_has_dac(ini));
    struct voodoo_board *m=&endpoints[0].board,*s=&endpoints[1].board;
    m->ini=s->ini=ini;
    m->video16=s->video16=0;
    if (cvg) s->board_id=m->board_id+1u;
    else { m->tmu_config=0; m->fbi_config=0; }
    uint32_t fifo[2][2];
    for (unsigned i=0;i<2;i++) {
        fifo[i][0]=endpoints[i].model.fbi[VR_FBIINIT0]&(31u<<6);
        fifo[i][1]=endpoints[i].model.fbi[VR_FBIINIT4]&(63u<<2);
    }
    struct voodoo_init u=vinit_begin(m);
    assert(setup(&u,cvg) && !m->fault && !s->fault);
    for (unsigned i=0;i<2;i++) {
        uint32_t init1=endpoints[i].model.fbi[VR_FBIINIT1];
        assert((init1&((3u<<29)|(3u<<27)|(3u<<18)))==((2u<<29)|(1u<<27)|(3u<<18)));
        assert((endpoints[i].model.fbi[VR_FBIINIT0]&(31u<<6))==fifo[i][0]);
        assert((endpoints[i].model.fbi[VR_FBIINIT4]&(63u<<2))==fifo[i][1]);
        assert((endpoints[i].model.fbi[VR_FBIINIT2]&(3u<<9))==(1u<<9));
    }
    assert(shutdown_pair(&u,cvg));
    m->ini=s->ini=NULL;
    voodoo_ini_destroy(ini); destroy();
    if (cvg) {
        prepare(cvg); m=&endpoints[0].board; s=&endpoints[1].board;
        s->grx_mhz=50; s->fbi_mem_mb=2; s->tmu_mem_mb[0]=s->tmu_mem_mb[1]=2;
        u=vinit_begin(m); assert(setup(&u,cvg) && !m->fault && !s->fault);
        /* Original straps recalculate 70 MHz, then SLI reduces it by 5. */
        assert(m->grx_mhz==65 && s->grx_mhz==65 && m->fbi_mem_mb==2 && s->fbi_mem_mb==2);
        assert(m->tmu_mem_mb[0]==2 && m->tmu_mem_mb[1]==2);
        assert(m->grx_pll.khz==65000 && s->grx_pll.khz==65000);
        assert(shutdown_pair(&u,cvg)); destroy();
    }
}
static void proxy_clock(void)
{
    prepare(1);
    struct voodoo_board *m=&endpoints[0].board,*s=&endpoints[1].board;
    struct voodoo_init u=vinit_begin(m);
    struct voodoo_init_clock master={0},proxy={0};
    assert(vinit_cvg_sst1InitComputeClkParams(&u,65.0f,&master));
    s->original_dac=ORIGINAL_PROXY_DAC;
    assert(vinit_check(&u,s));
    assert(vinit_cvg_sst1InitComputeClkParams(&u,65.0f,&proxy));
    assert(u.b==s && !memcmp(&master,&proxy,sizeof(proxy)));
    uint32_t previous=s->grx_pll.khz;
    assert(vinit_cvg_sst1InitSetGrxClk(&u,s,&proxy));
    /* Its final ResetTmus(sstbase) selects the original slave again. */
    assert(u.b==s && m->grx_pll.khz==65000 && s->grx_pll.khz==previous);
    assert(!(endpoints[1].model.fbi[VR_FBIINIT0]&(VD_GRX_RESET | VD_PCI_FIFO_RESET)));
    assert(!m->fault && !s->fault && !endpoints[0].model.init_violations && !endpoints[1].model.init_violations);
    destroy();
}
int main(void)
{
    for (int cvg=0;cvg<2;cvg++) {
        exercise(cvg); authority(cvg); bounded(cvg); wrapper_refusals(cvg); compatibility(cvg);
        configured(cvg);
        failure_sweep(cvg,0); failure_sweep(cvg,1);
        failure_sweep(cvg,3);
        failure_sweep(cvg,4); failure_sweep(cvg,5);
        if (!cvg) { failure_sweep(cvg,2); failure_sweep(cvg,6); }
        else { proxy_clock(); failure_sweep(cvg,7); failure_sweep(cvg,8); }
    }
    printf("original paired init: setup/shutdown, distinct MMIO/config selection, PCI ownership, decode authority, bounded waits and %u injected access failures PASS\n",injected);
    return 0;
}
