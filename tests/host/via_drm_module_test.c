/* SPDX-License-Identifier: MIT
 * fx-viadrm host tests: the whole Linux v6.1.100 VIA DRM module
 * (src/kernel/drivers/video/unichrome/via_drm) against a VIA hardware model:
 * MMIO register file with write-one-to-clear interrupt status, a command
 * regulator executing the AGP ring (HAGPBst/end/CMNT/Bp breakpoints with
 * PAUSE/JUMP/STOP and a reader pointer), two PCI DMA engines walking
 * descriptor chains, a vblank generator and a simulated clock. The client PIO
 * port (../mesa_drm.c) is the real one. White box: this unit includes
 * module.c (and with it the upstream via_dri1.c). */
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/unichrome/via_drm/module.c"

#define MMIO_BYTES 0x10000u
#define AGP_BASE 0xe0000000u
#ifndef AGP_BYTES
#define AGP_BYTES (4u << 20)
#endif
#define VRAM_BYTES (16u << 20)
#define USER_BASE 0x40000000u
#define USER_BYTES (2u << 20)
#ifndef RING_OFFSET
#define RING_OFFSET (2u << 20)
#endif /* configurable only by the host model */
/* ring after a 2 MiB AGP heap */
#define EN_BITS 0x82f80800u            /* GLOBAL, HQV1, DMA1 TD/DD, DMA0 TD/DD, VBLANK, HQV0 */
#define PEND_BITS 0x000006f8u
#define CSR_DE 1u
#define CSR_TS 2u
#define CSR_TA 4u
#define CSR_TD 8u
#define CSR_DD 16u
#define UC_FILL 0xf0002001u   /* ../regs.h: 2D solid fill */

enum dma_mode { DMA_IMMEDIATE, DMA_DELAYED, DMA_STUCK, DMA_DEAD };
struct region { uint8_t *virt; size_t size; uint32_t bus; };
static struct model {
    uint8_t mmio[MMIO_BYTES];
    uint8_t agp[AGP_BYTES];
    uint8_t vram[VRAM_BYTES];
    uint8_t user[USER_BYTES];
    uint64_t now_us;
    unsigned read_us;                   /* simulated cost of one MMIO read */
    uint32_t irq_enable, irq_pending;
    bool line_mode, line_attached, ending;
    int irq_disabled, in_irq, deferred;
    struct uc_via_device *dev;
    unsigned irq_deliveries, set_master, ioremaps, iounmaps, logs;
    unsigned fail_allocation;           /* independent owner-allocation cuts */
    uint8_t crtc_index, crtc[256];
    bool vblank_on;
    uint64_t next_vblank_us;
    unsigned vblanks;
    /* command regulator */
    uint32_t selector, start, end, bp, bp_id, pc, reader_bias, reader_reg, starts_cmd;
    bool running, stalled, stopped, dead, resume_skip;
    bool recover_on_start, drop_marker;
    unsigned speed;                     /* QWs per trigger, 0 = until stalled */
    bool precr;                         /* ring decoder inside a PreCR block */
    bool pend_pad;
    uint32_t pend[2];
    unsigned video_kind, video_words, video_padding, video_register, video_header;
    uint32_t *exec;
    size_t exec_n, exec_cap;
    unsigned jumps, stops, pauses_pci, overflow, dummy_blits;
    /* dma */
    struct { uint32_t mar, dar, bcr, dpr, mr, csr; unsigned polls, starts, aborts, descs; bool active; } dma[2];
    enum dma_mode dma_mode;
    unsigned dma_delay;
    uint32_t desc_dev[4096];
    unsigned ndesc;
    /* hqv (Pro group A) status, cleared at a model time */
    uint32_t hqv_status;
    uint64_t hqv_clear_us, hqv_irq_every_us, next_hqv_us;
    /* futex: SAREA lock word changed at a model time */
    volatile unsigned *futex_word;
    uint64_t futex_at_us;
    unsigned futex_value;
    /* memory */
    struct region regions[8192];
    unsigned nregions;
    uint32_t next_bus;
    long allocations, pages, pins;
    /* PIO owner */
    unsigned pio_submits, pio_words;
    bool execute_2d;
    uint32_t twod[0x60/4];
    /* another task holding the device lock until a model time */
    struct uc_via_device *unlock_dev;
    uint64_t unlock_at;
    struct uc_via_device *wait_peer;
    struct uc_via_file *wait_file;
    unsigned peer_claims;
} H;

/* ---- bus translation of host memory -------------------------------------- */
static void region_add(uint8_t *v, size_t n)
{
    assert(H.nregions < 8192);
    if (!H.next_bus) H.next_bus = 0x00100000u;
    H.regions[H.nregions++] = (struct region){ v, n, H.next_bus };
    H.next_bus += (uint32_t)((n + 8191u) & ~4095u);
}
static void region_del(const void *v)
{
    for (unsigned i = 0; i < H.nregions; i++)
        if (H.regions[i].virt == v) { H.regions[i] = H.regions[--H.nregions]; return; }
    assert(!"freeing unknown region");
}
static uint32_t to_bus(const void *v)
{
    for (unsigned i = 0; i < H.nregions; i++) {
        const struct region *r = &H.regions[i];
        if ((const uint8_t *)v >= r->virt && (const uint8_t *)v < r->virt + r->size)
            return r->bus + (uint32_t)((const uint8_t *)v - r->virt);
    }
    return 0;
}
static uint8_t *from_bus(uint32_t bus, size_t n)
{
    for (unsigned i = 0; i < H.nregions; i++) {
        const struct region *r = &H.regions[i];
        if (bus >= r->bus && bus - r->bus + n <= r->size) return r->virt + (bus - r->bus);
    }
    return NULL;
}

/* ---- interrupt delivery ----------------------------------------------------- */
static void deliver(void)
{
    if (!H.line_attached || !H.dev) return;
    if (H.irq_disabled || H.in_irq) { H.deferred = 1; return; }
    uint32_t pairs = 0;
    static const uint8_t p[7][2] = { {3, 19}, {9, 11}, {10, 25}, {4, 20}, {5, 21}, {6, 22}, {7, 23} };
    for (unsigned i = 0; i < 7; i++) if ((H.irq_pending >> p[i][0] & 1) && (H.irq_enable >> p[i][1] & 1)) pairs++;
    if (!(H.irq_enable & 0x80000000u) || !pairs) return;
    H.in_irq++; H.irq_deliveries++;
    (void)uc_via_irq_handler(H.dev);
    H.in_irq--;
}

/* ---- the command regulator --------------------------------------------------- */
static uint32_t ring_word(uint32_t bus)
{
    assert(bus >= AGP_BASE && bus - AGP_BASE + 4 <= AGP_BYTES);
    uint32_t w; memcpy(&w, H.agp + (bus - AGP_BASE), 4); return w;
}
static void reader_update(void)
{
    uint32_t r = H.pc + H.reader_bias;
    memcpy(H.mmio + H.reader_reg, &r, 4);
}
static void exec_push(uint32_t w)
{
    if (H.exec_n == H.exec_cap) { H.exec_cap = H.exec_cap ? H.exec_cap * 2 : 4096; H.exec = realloc(H.exec, H.exec_cap * 4); assert(H.exec); }
    H.exec[H.exec_n++] = w;
}
static void precr_word(uint32_t w)
{
    unsigned sub = w >> 24;
    switch (sub) {
    case HC_SubA_HAGPBstL: H.start = (H.start & 0xff000000u) | (w & 0xffffffu); break;
    case HC_SubA_HAGPBendL: H.end = (H.end & 0xff000000u) | (w & 0xffffffu); break;
    case HC_SubA_HAGPCMNT:
        H.start = (H.start & 0xffffffu) | (w & 0xffu) << 24;
        H.end = (H.end & 0xffffffu) | ((w >> 8) & 0xffu) << 24;
        if (w & HC_HAGPCMNT_MASK) {
            if (H.recover_on_start) H.dead=false;
            H.pc = H.start; H.running = true; H.stalled = H.stopped = false; H.starts_cmd++; H.precr = false;
        }
        break;
    case HC_SubA_HAGPBpH: H.bp = (H.bp & 0xffffffu) | (w & 0xffu) << 24; break;
    case HC_SubA_HAGPBpL: H.bp = (H.bp & 0xff000000u) | (w & HC_HAGPBpL_MASK); H.bp_id = w & HC_HAGPBpID_MASK; break;
    default: break;
    }
}
/* One physical H2 write, shared by actual PCI writes and executed AGP
 * packets. Eight-bit mode is used by the original subpicture clear. */
static void execute_2d_write(unsigned offset, uint32_t b)
{
    if (!H.execute_2d) return;
    if(offset>=0xc00 && offset<=0xcfc)memcpy(H.mmio+offset,&b,4);
    if(offset<sizeof(H.twod))H.twod[offset/4]=b;
    if(!offset && ((b&0xff000001u)==0xf0000001u || (b&0xff000001u)==0xcc000001u)) {
        if (H.drop_marker && b>>24==0xf0 && !H.twod[0x10/4]) return;
        unsigned cpp=(H.twod[1]&0x300)==0x300?4:(H.twod[1]&0x300)==0x100?2:1;
        unsigned pitch=(H.twod[0x38/4]>>16&0x7fff)*8;
        unsigned x=H.twod[0x0c/4]&0xffff,y=H.twod[0x0c/4]>>16;
        unsigned width=(H.twod[0x10/4]&0xffff)+1,height=(H.twod[0x10/4]>>16)+1;
        int step_x=b&0x8000?-1:1,step_y=b&0x4000?-1:1;
        for(unsigned row=0;row<height;row++)for(unsigned col=0;col<width;col++) {
            int64_t dst=((uint64_t)H.twod[0x34/4]<<3)+
                ((int64_t)y+(int64_t)row*step_y)*pitch+((int64_t)x+(int64_t)col*step_x)*cpp;
            assert(dst>=0 && dst+cpp<=VRAM_BYTES);
            if(b>>24==0xcc) {
                unsigned sp=(H.twod[0x38/4]&0x7fff)*8;
                unsigned sx=H.twod[0x08/4]&0xffff,sy=H.twod[0x08/4]>>16;
                int64_t src=((uint64_t)H.twod[0x30/4]<<3)+
                    ((int64_t)sy+(int64_t)row*step_y)*sp+((int64_t)sx+(int64_t)col*step_x)*cpp;
                assert(src>=0 && src+cpp<=VRAM_BYTES);
                memmove(H.vram+dst,H.vram+src,cpp);
            } else memcpy(H.vram+dst,&H.twod[0x18/4],cpp);
        }
    }
}
/* One executed quadword of the ring: PreCR blocks program the regulator,
 * HC_DUMMY and the pad blocks of via_pad_cache are dropped, everything else
 * is the executed command stream compared with the submitted payloads. */
static void decode_qw(uint32_t a, uint32_t b)
{
    if (H.pend_pad) {
        H.pend_pad = false;
        if (a != HC_DUMMY) { exec_push(H.pend[0]); exec_push(H.pend[1]); }
    }
    if(H.execute_2d && (H.video_header || H.video_words || H.video_padding ||
       (a&0xffff0000u)==0xfe040000u || a==0xfe050000u)) {
        /* Literal H5/H6 framing and MPEG register transport, independent
         * of the encoder and verifier. No MPEG rasterization is modeled. */
        if(H.video_header) {
            assert(a==(H.video_kind==5?0x00f50000u:0x00f60000u) && !b);H.video_header=0;
        } else if(H.video_words || H.video_padding) {
            uint32_t pair[2]={a,b};
            if(H.video_kind==6 && H.video_words) {
            assert(H.video_words>=2 && !(a&3) && ((a>=0xc00 && a<=0xcfc) ||
                (a>=0x13c0 && a<=0x13fc)));
                memcpy(H.mmio+a,&b,4);H.video_words-=2;
            } else for(unsigned i=0;i<2;i++) {
                if(H.video_words) {memcpy(H.mmio+H.video_register,&pair[i],4);H.video_words--;}
                else {assert(H.video_padding && !pair[i]);H.video_padding--;}
            }
        } else {
            H.precr=false;
            H.video_kind=a==0xfe050000u?6:5;
            H.video_register=a&65535u;
            if(H.video_kind==5)assert(H.video_register==0xca0);
            H.video_words=H.video_kind==6?b*2:b;
            assert(H.video_words<=8192);
            H.video_padding=(0u-H.video_words)&3;H.video_header=1;
        }
        exec_push(a);exec_push(b);return;
    }
    if (a == HC_HEADER2 && b == (HC_ParaType_PreCR << 16)) { H.precr = true; return; }
    if (H.precr) {
        if ((a >> 24) >= 0x60 && (a >> 24) <= 0x64) { precr_word(a); precr_word(b); return; }
        if (a == HC_DUMMY && b == HC_DUMMY) return;
        H.precr = false;
    }
    if (a == HC_HEADER2 && b == (HC_ParaType_NotTex << 16)) { H.pend_pad = true; H.pend[0] = a; H.pend[1] = b; return; }
    if ((a&0xfffffc00u)==0xf0000000u) execute_2d_write((a&0x3ffu)*4,b);
    if (a != HC_DUMMY) exec_push(a);
    if (b != HC_DUMMY) exec_push(b);
}
static void regulator_run(unsigned budget)
{
    if (!H.running || H.stopped || H.dead) return;
    if (H.stalled) return;
    for (unsigned steps = 0; !budget || steps < budget; steps++) {
        if (H.pc + 8 > H.end || H.pc < H.start) { H.overflow++; H.stalled = true; break; }
        bool at_bp = H.pc == H.bp;
        if (H.resume_skip) { H.resume_skip = false; H.pc += 8; continue; }
        decode_qw(ring_word(H.pc), ring_word(H.pc + 4));
        if (at_bp && H.pc == H.bp) {
            if (H.bp_id == HC_HAGPBpID_PAUSE) { H.stalled = true; H.resume_skip = true; break; }
            if (H.bp_id == HC_HAGPBpID_JUMP) { H.pc = H.start; H.jumps++; continue; }
            H.stopped = true; H.running = false; H.stops++; break;
        }
        H.pc += 8;
        if (!H.running) break;
    }
    reader_update();
}
static void regulator_mmio(uint32_t w)
{
    if ((H.selector >> 16) != HC_ParaType_PreCR) return;
    unsigned sub = w >> 24;
    uint32_t old_bp = H.bp;
    precr_word(w);
    if (sub == HC_SubA_HAGPBpL) {
        H.pauses_pci++;
        if (H.stalled && H.bp != old_bp) H.stalled = false;
    }
    regulator_run(H.speed);
}

/* ---- PCI DMA engines ------------------------------------------------------------ */
static void dma_complete(unsigned e)
{
    uint32_t at = H.dma[e].dpr;
    for (unsigned guard = 0; guard < 100000; guard++) {
        drm_via_descriptor_t *d = (drm_via_descriptor_t *)from_bus(at & ~15u, sizeof(*d));
        assert(d);
        uint8_t *mem = from_bus(d->mem_addr, d->size);
        assert(mem && d->dev_addr + d->size <= VRAM_BYTES);
        if (e == 0) memcpy(H.vram + d->dev_addr, mem, d->size);
        else memcpy(mem, H.vram + d->dev_addr, d->size);
        if (H.ndesc < 4096) H.desc_dev[H.ndesc++] = d->dev_addr;
        H.dma[e].descs++;
        if (d->next & VIA_DMA_DPR_EC) break;
        at = d->next;
    }
    H.dma[e].active = false;
    H.dma[e].csr |= CSR_TD | CSR_DD;
    if (H.dma[e].mr & VIA_DMA_MR_TDIE) { H.irq_pending |= e ? 1u << 7 : 1u << 5; deliver(); }
}
static void dma_csr(unsigned e, uint32_t v)
{
    uint32_t *c = &H.dma[e].csr;
    /* A hung engine ignores its registers while a transfer is in flight. */
    if (H.dma_mode == DMA_DEAD && H.dma[e].active) { if (v & CSR_TA) H.dma[e].aborts++; return; }
    *c = (*c & ~CSR_DE) | (v & CSR_DE);
    if (v & CSR_TD) *c &= ~CSR_TD;
    if (v & CSR_DD) *c &= ~CSR_DD;
    if (v & CSR_TA) { H.dma[e].aborts++; if (H.dma_mode != DMA_DEAD) { *c &= ~CSR_DE; H.dma[e].active = false; } }
    if ((v & CSR_TS) && (*c & CSR_DE)) {
        H.dma[e].starts++; H.dma[e].active = true; H.dma[e].polls = H.dma_delay;
        if (H.dma_mode == DMA_IMMEDIATE) dma_complete(e);
    }
}
static void dma_tick(void)
{
    for (unsigned e = 0; e < 2; e++)
        if (H.dma[e].active && H.dma_mode == DMA_DELAYED && (!H.dma[e].polls || !--H.dma[e].polls)) dma_complete(e);
}

/* ---- MMIO -------------------------------------------------------------------------- */
static void tick(uint64_t us);
static uint32_t model_read(uint32_t reg)
{
    H.now_us += H.read_us;
    switch (reg) {
    case VIA_REG_INTERRUPT: return H.irq_enable | H.irq_pending;
    case 0x400: {
        regulator_run(H.speed ? H.speed : 0);
        bool busy = H.running && !H.stalled && !H.stopped;
        return (busy ? 0x83u : 0u) | (busy ? 0u : 0x00020000u);
    }
    case 0x41c: regulator_run(H.speed ? H.speed : 0); return H.stalled ? 0x80000000u : 0u;
    case 0x3d0: if (H.hqv_clear_us && H.now_us >= H.hqv_clear_us) H.hqv_status = 0; return H.hqv_status;
    case VIA_PCI_DMA_CSR0: case VIA_PCI_DMA_CSR1: { unsigned e = (reg - VIA_PCI_DMA_CSR0) / 4; dma_tick(); return H.dma[e].csr; }
    default: { uint32_t v; memcpy(&v, H.mmio + reg, 4); return v; }
    }
}
static void model_write(uint32_t reg, uint32_t v)
{
    switch (reg) {
    case VIA_REG_INTERRUPT:
        H.irq_enable = v & EN_BITS;
        H.irq_pending &= ~(v & PEND_BITS);
        return;
    case VIA_REG_TRANSET: H.selector = v; return;
    case VIA_PCI_DMA_CSR0: case VIA_PCI_DMA_CSR1: dma_csr((reg - VIA_PCI_DMA_CSR0) / 4, v); return;
    case VIA_PCI_DMA_MR0: case VIA_PCI_DMA_MR1: H.dma[(reg - VIA_PCI_DMA_MR0) / 4].mr = v; return;
    case VIA_PCI_DMA_DPR0: case VIA_PCI_DMA_DPR1: H.dma[(reg - VIA_PCI_DMA_DPR0) / 0x10].dpr = v; return;
    default: break;
    }
    if (reg >= VIA_REG_TRANSPACE && reg < VIA_REG_TRANSPACE + 64) { regulator_mmio(v); return; }
    if (reg < sizeof(H.twod)) execute_2d_write(reg,v);
    memcpy(H.mmio + reg, &v, 4);
}
static void tick(uint64_t us)
{
    uint64_t end = H.now_us + us;
    while (H.now_us < end) {
        uint64_t step = end - H.now_us > 1000 ? 1000 : end - H.now_us;
        H.now_us += step;
        if (H.vblank_on && H.now_us >= H.next_vblank_us) {
            H.next_vblank_us = H.now_us + 16667;
            if ((H.irq_enable & (1u << 19)) && (H.crtc[0x11] & 0x30) == 0x30) { H.irq_pending |= 1u << 3; H.vblanks++; deliver(); }
        }
        if (H.hqv_irq_every_us && H.now_us >= H.next_hqv_us) {
            H.next_hqv_us = H.now_us + H.hqv_irq_every_us;
            if (H.irq_enable & (1u << 11)) { H.irq_pending |= 1u << 9; deliver(); }
        }
        if (H.futex_word && H.futex_at_us && H.now_us >= H.futex_at_us) { *H.futex_word = H.futex_value; H.futex_at_us = 0; }
        if (H.unlock_dev && H.now_us >= H.unlock_at) { H.unlock_dev->lock_depth = 0; H.unlock_dev = NULL; }
        dma_tick();
        regulator_run(H.speed ? H.speed * 8 : 0);
    }
}

/* ---- platform --------------------------------------------------------------------- */
static uint32_t p_read32(void *c, uint32_t reg) { (void)c; assert(reg + 4 <= MMIO_BYTES); return model_read(reg); }
static void p_write32(void *c, uint32_t reg, uint32_t v) { (void)c; assert(reg + 4 <= MMIO_BYTES); model_write(reg, v); }
static uint8_t p_read8(void *c, uint32_t reg) { (void)c; return reg == 0x83d5 ? H.crtc[H.crtc_index] : H.mmio[reg]; }
static void p_write8(void *c, uint32_t reg, uint8_t v)
{
    (void)c;
    if (reg == 0x83d4) H.crtc_index = v; else if (reg == 0x83d5) H.crtc[H.crtc_index] = v; else H.mmio[reg] = v;
}
/* Like the kernel's page runs, allocations of a page or more are whole
 * pages, so the page-aligned extent upstream pins is translatable. */
static struct uc_via_file *freeze_at_allocation;
static unsigned freeze_allocation_refusals;
static void *p_alloc(void *c, size_t n)
{
    (void)c;
    if (freeze_at_allocation) {
        struct uc_via_file *master=freeze_at_allocation;freeze_at_allocation=NULL;
        assert(!master->d->lock_depth && uc_via_session_begin(master)==-EBUSY);
        assert(uc_via_close(master)==-EBUSY);
        freeze_allocation_refusals++;
    }
    if (H.fail_allocation && !--H.fail_allocation) return NULL;
    size_t whole = n >= 4096 ? (n + 4095u) & ~(size_t)4095u : n;
    uint8_t *p = n >= 4096 ? aligned_alloc(4096, whole) : calloc(1, n);
    assert(p); memset(p, 0, whole); region_add(p, whole); H.allocations++; return p;
}
static void p_free(void *c, void *p) { (void)c; if (!p) return; region_del(p); free(p); H.allocations--; }
static void *p_page_alloc(void *c)
{
    (void)c; uint8_t *p = aligned_alloc(4096, 4096); assert(p); memset(p, 0, 4096); region_add(p, 4096); H.pages++; return p;
}
static void p_page_free(void *c, void *p) { (void)c; region_del(p); free(p); H.pages--; }
static uint32_t p_virt_to_bus(void *c, const void *v) { (void)c; return to_bus(v); }
static int p_pin(void *c, const void *page) { (void)c; assert(!((uintptr_t)page & 4095u)); H.pins++; return 0; }
static void p_unpin(void *c, const void *page) { (void)c; (void)page; H.pins--; assert(H.pins >= 0); }
static void *p_ioremap(void *c, uint32_t bus, uint32_t bytes)
{
    (void)c; H.ioremaps++;
    return bus >= AGP_BASE && bus - AGP_BASE + (uint64_t)bytes <= AGP_BYTES ? H.agp + (bus - AGP_BASE) : NULL;
}
static void p_iounmap(void *c, void *v, uint32_t bytes) { (void)c; (void)v; (void)bytes; H.iounmaps++; }
static uint64_t p_now(void *c) { (void)c; return H.now_us; }
static void (*provider_sleep_hook)(void);
static unsigned provider_sleeps;   /* fx-chromerec Part 7 (r4 finding 2) */
static void p_sleep(void *c, uint32_t us) {
    (void)c;provider_sleeps++;tick(us);
    if (provider_sleep_hook) provider_sleep_hook();
    if(H.wait_peer) {
        struct uc_via_device *d=H.wait_peer;H.wait_peer=NULL;
        assert(!uc_via_engine_claim(d));uc_via_engine_release(d);H.peer_claims++;
        assert(uc_via_close(H.wait_file)==-EBUSY);
    }
}
static int p_request_irq(void *c, struct uc_via_device *d, int irq)
{
    (void)c; assert(irq > 0);
    if (!H.line_mode) return -ENODEV;
    H.line_attached = true; H.dev = d; return 0;
}
static void p_free_irq(void *c, int irq) { (void)c; (void)irq; H.line_attached = false; }
static int detach_refusal;
static int p_irq_detached(void *c) { (void)c; return detach_refusal ? detach_refusal : H.line_attached ? -EBUSY : 0; }
static unsigned long p_irq_save(void *c) { (void)c; H.irq_disabled++; return 0; }
static void p_irq_restore(void *c, unsigned long f)
{
    (void)c; (void)f;
    if (!--H.irq_disabled && H.deferred && !H.in_irq) { H.deferred = 0; deliver(); }
}
static int p_set_master(void *c) { (void)c; H.set_master++; return 0; }
static int p_vformat(char *b, size_t n, const char *f, va_list ap) { return vsnprintf(b, n, f, ap); }
static void p_log(void *c, const char *line) { (void)c; H.logs++; if (getenv("VIADRM_VERBOSE")) fprintf(stderr, "%s\n", line); }
static bool p_ending(void *c) { (void)c; return H.ending; }
/* fx-chromerec Part 7 (review r4 finding 2): the panic path's context. */
static bool panic_context;
static bool p_may_sleep(void *c) { (void)c; return !panic_context; }
static const struct uc_via_platform platform_template = {
    .read32 = p_read32, .write32 = p_write32, .read8 = p_read8, .write8 = p_write8,
    .alloc = p_alloc, .free = p_free, .page_alloc = p_page_alloc, .page_free = p_page_free,
    .virt_to_bus = p_virt_to_bus, .pin = p_pin, .unpin = p_unpin, .ioremap = p_ioremap, .iounmap = p_iounmap,
    .now_us = p_now, .sleep_us = p_sleep, .request_irq = p_request_irq, .free_irq = p_free_irq,
    .irq_detached = p_irq_detached,
    .irq_save = p_irq_save, .irq_restore = p_irq_restore, .set_master = p_set_master,
    .vformat = p_vformat, .log = p_log, .caller_ending = p_ending, .may_sleep = p_may_sleep,
};

/* ---- user memory and the PIO owner -------------------------------------------------- */
static struct uc_via_file *freeze_at_copy;
static unsigned freeze_copy_refusals;
static int u_read(void *c, void *dst, uint32_t at, uint32_t n)
{
    (void)c;
    if (freeze_at_copy) {
        struct uc_via_file *master=freeze_at_copy;freeze_at_copy=NULL;
        assert(!master->d->lock_depth && uc_via_session_begin(master)==-EBUSY);
        assert(uc_via_close(master)==-EBUSY);
        freeze_copy_refusals++;
    }
    if (at < USER_BASE || at - USER_BASE + (uint64_t)n > USER_BYTES) return -EFAULT;
    memcpy(dst, H.user + (at - USER_BASE), n); return 0;
}
static int u_write(void *c, uint32_t at, const void *src, uint32_t n)
{
    (void)c;
    if (at < USER_BASE || at - USER_BASE + (uint64_t)n > USER_BYTES) return -EFAULT;
    memcpy(H.user + (at - USER_BASE), src, n); return 0;
}
static const struct uc_mesa_user user = { NULL, u_read, u_write };
static void *o_alloc(void *c, size_t n) { (void)c; return calloc(1, n); }
static void o_free(void *c, void *p) { (void)c; free(p); }
/* The owner's synchronous PIO submission: engine claim (ring quiesced),
 * register pairs, release (the HC/2D baseline restore is the owner's). */
static int o_submit(void *c, const uint32_t *w, unsigned n)
{
    struct uc_via_device *d = c;
    int e = uc_via_engine_claim(d);
    if (e) return e;
    for (unsigned i = 0; i < n; i += 2) model_write(w[i], w[i + 1]);
    H.pio_submits++; H.pio_words += n;
    uc_via_engine_release(d);
    return 0;
}
static struct uc_mesa_config layout(void)
{
    return (struct uc_mesa_config){ .chipset = 0x3122, .width = 640, .height = 480, .color_bits = 32, .depth_bits = 24,
        .heap_first = 0x100000, .heap_bytes = 0xf00000, .front = 0x103000, .back = 0x231000, .depth = 0x35f000,
        .color_pitch = 2560, .depth_pitch = 2560, .texture = 0x500000, .texture_bytes = 0xaff000 };
}

/* ---- device bring-up (the owner's master sequence, OpenChrome order) ------------------- */
struct rig {
    struct uc_via_device *d;
    struct uc_via_file *master, *client;
    struct uc_mesa_drm *pio;
    uint32_t fb_token, mmio_token, sarea_token;
};
static void model_reset(void)
{
    free(H.exec);
    memset(&H, 0, sizeof(H));
    H.read_us = 1; H.reader_reg = 0x418; H.next_bus = 0x00100000u;
}
static struct uc_via_device *create(uint16_t id)
{
    struct uc_via_platform p = platform_template;
    p.ctx = &H; p.mmio = H.mmio; p.mmio_bus = 0xf0000000u; p.mmio_bytes = MMIO_BYTES;
    p.fb_bus = 0xd0000000u; p.fb_bytes = VRAM_BYTES;
    return uc_via_create(&p, id);
}
static void bring_up(struct rig *r, uint16_t id, bool maps)
{
    memset(r, 0, sizeof(*r));
    r->d = create(id); assert(r->d);
    r->master = uc_via_open_master(r->d); assert(r->master);
    if (!maps) return;
    drm_via_agp_t agp = { 0, RING_OFFSET };
    uc_via_set_agp(r->d, AGP_BASE);
    assert(!uc_via_ioctl(r->master, DRM_VIA_AGP_INIT, &agp));
    drm_via_fb_t fb = { 0x00f00000u, 0x00100000u };
    assert(!uc_via_ioctl(r->master, DRM_VIA_FB_INIT, &fb));
    assert(!uc_via_add_map(r->d, UC_VIA_MAP_FB, 0xd0000000u, VRAM_BYTES, H.vram, &r->fb_token));
    assert(!uc_via_add_map(r->d, UC_VIA_MAP_REGISTERS, 0xf0000000u, MMIO_BYTES, NULL, &r->mmio_token));
    assert(!uc_via_add_sarea(r->d, 8192, &r->sarea_token));
    drm_via_init_t init = { .func = VIA_INIT_MAP, .sarea_priv_offset = 1024, .fb_offset = r->fb_token,
                            .mmio_offset = r->mmio_token, .agpAddr = AGP_BASE };
    assert(!uc_via_ioctl(r->master, DRM_VIA_MAP_INIT, &init));
    struct uc_mesa_host host = { r->d, o_alloc, o_free, o_submit };
    struct uc_mesa_config c = layout();
    r->pio = uc_mesa_create(&host, &c); assert(r->pio);
    r->client = uc_via_open(r->d, r->pio); assert(r->client);
}
static int ring_init(struct rig *r, uint32_t bytes, uint32_t pause_reg)
{
    drm_via_dma_init_t init = { .func = VIA_INIT_DMA, .offset = RING_OFFSET, .size = bytes, .reg_pause_addr = pause_reg };
    H.reader_reg = pause_reg;
    return uc_via_ioctl(r->master, DRM_VIA_DMA_INIT, &init);
}
static void tear_down(struct rig *r)
{
    /* The fault tests restore the independent hardware model explicitly.
     * Production retains a lost ring for the boot; only the fixture lifts
     * that quarantine after proving the restored regulator idle. */
    if(r->d->lost && priv(r->d)->ring.map.handle) {
        assert(!H.dead && uc_via_close(r->master)==-EBUSY);
        r->d->lost=false;assert(!uc_via_engine_claim(r->d));uc_via_engine_release(r->d);
    }
    if (r->client) assert(!uc_via_close(r->client));
    if (r->pio) uc_mesa_destroy(r->pio);
    if (r->master) assert(!uc_via_close(r->master));
    assert(!uc_via_destroy(r->d));
    assert(!H.allocations && !H.pages && !H.pins);
    assert(H.nregions == 0);
}
/* Client wire helpers. */
static int wire(struct rig *r, unsigned cmd, void *rec, uint32_t n) { return uc_via_wire(r->client, cmd, rec, n, 0, 0, &user); }
static int cmdbuffer(struct rig *r, const uint32_t *words, uint32_t n)
{
    memcpy(H.user, words, n * 4u);
    return uc_via_wire(r->client, DRM_VIA_CMDBUFFER, NULL, 0, USER_BASE, n * 4u, &user);
}
/* A valid client stream: a HC state block (destination address of the back
 * buffer) and a 2D fill of the front buffer whose register 0x2c carries a
 * sequence marker. 26 words (13 quadwords). */
static unsigned stream(uint32_t *w, uint32_t seq, uint32_t fill_base)
{
    struct uc_mesa_config c = layout();
    unsigned n = 0;
    w[n++] = HALCYON_HEADER2; w[n++] = 0x10000;
    w[n++] = 0x40000000u | (c.back & 0xffffffu); w[n++] = 0x41000000u | (c.back >> 24);
    w[n++] = 0x42000000u | 0x90a00u; w[n++] = 0x42000000u | 0x90a00u;
    const uint32_t fill[] = { 0xf0000001, 0x300, 0xf0000006, 0x11223344 + seq, 0xf000000b, seq,
        0xf000000c, fill_base >> 3, 0xf000000d, fill_base >> 3,
        0xf000000e, 0x80000000u | ((c.color_pitch / 8) << 16) | (c.color_pitch / 8),
        0xf0000002, 0, 0xf0000003, 0, 0xf0000004, 0, 0xf0000000, UC_FILL };
    memcpy(w + n, fill, sizeof(fill)); n += ARRAY_SIZE(fill);
    return n;
}
static drm_via_private_t *dpriv(struct rig *r) { return r->d->dev.dev_private; }

/* ---- tests ------------------------------------------------------------------------------ */
static void test_create(void)
{
    model_reset();
    static const struct { uint16_t id; int family; } t[] = {
        { 0x3122, VIA_OTHER }, { 0x7205, VIA_OTHER }, { 0x3108, VIA_OTHER }, { 0x3118, VIA_PRO_GROUP_A },
        { 0x3157, VIA_PRO_GROUP_A }, { 0x3230, VIA_DX9_0 }, { 0x3344, VIA_OTHER } };
    for (unsigned i = 0; i < ARRAY_SIZE(t); i++) {
        struct uc_via_device *d = create(t[i].id);
        assert(d && uc_via_chipset(d) == t[i].family && dpriv(&(struct rig){ .d = d })->chipset == t[i].family);
        assert(d->dev.num_crtcs == 1 && d->dev.vblank);
        assert(!uc_via_destroy(d));
    }
    assert(!create(0x1234) && !create(0x8400));
    /* OpenChrome 0.6.0 selects H6 only for these VX800/855/900 IDs.
     * The pinned Linux VIA module has no matching PCI entries. Refusal
     * before allocations/pci_set_master is evidence of that boundary,
     * never qualification from running H6 packets on a K8M800 identity. */
    static const uint16_t h6[]={0x1122,0x5122,0x7122};
    for(unsigned i=0;i<ARRAY_SIZE(h6);i++) {
        unsigned writes=H.set_master;
        assert(!create(h6[i]) && H.set_master==writes && !H.allocations && !H.nregions);
    }
    assert(H.set_master == ARRAY_SIZE(t) && !H.allocations && !H.nregions);
    assert(driver.num_ioctls == 16);
    puts("VIA DRM module: via_init + driver.load per viadrv_PCI_IDS family (3122/7205/3108 other, 3118/3157 Pro group A, 3230 DX9), pci_set_master, drm_vblank_init, foreign IDs refused PASS");
    puts("VIA H6 qualification boundary: actual VX800/855/900 PCI IDs absent from pinned module, no hardware or allocation on refusal PASS (not H6 AGP/IRQ qualification)");
}
static void test_master_sequence(void)
{
    model_reset();
    struct rig r; bring_up(&r, 0x3122, true);
    assert(uc_via_sarea(r.d) && dpriv(&r)->sarea_priv == (drm_via_sarea_t *)((uint8_t *)uc_via_sarea(r.d) + 1024));
    assert(dpriv(&r)->mmio && dpriv(&r)->mmio->handle == H.mmio && dpriv(&r)->agpAddr == AGP_BASE);
    assert(dpriv(&r)->agp_initialized && dpriv(&r)->vram_initialized && dpriv(&r)->blit_queues[0].dev == &r.d->dev);
    /* DRM_MASTER descriptors refuse clients; CAP_SYS_ADMIN refuses ring init. */
    uint32_t agp[2] = { 0, 4096 }, map[5] = { VIA_INIT_MAP, 0, r.fb_token, r.mmio_token, 0 };
    assert(wire(&r, DRM_VIA_AGP_INIT, agp, 8) == -EACCES && wire(&r, DRM_VIA_FB_INIT, agp, 8) == -EACCES);
    assert(wire(&r, DRM_VIA_MAP_INIT, map, 20) == -EACCES);
    uint32_t dma[4] = { VIA_INIT_DMA, RING_OFFSET, 1u << 20, 0x418 };
    assert(wire(&r, DRM_VIA_DMA_INIT, dma, 16) == -EPERM);
    dma[0] = VIA_DMA_INITIALIZED;
    assert(wire(&r, DRM_VIA_DMA_INIT, dma, 16) == -EFAULT);
    /* Master VRAM manager (device heap) vs the client's private manager. */
    drm_via_mem_t mem = { .type = VIA_MEM_VIDEO, .size = 4096 };
    assert(!uc_via_ioctl(r.master, DRM_VIA_ALLOCMEM, &mem) && mem.index == 1 && mem.offset == 0x00f00000u);
    /* fx-chromefin part 16 (review r7 finding 2): via_mem_free frees only a
     * block on the caller's own owner list (via_mem_alloc's list_add to the
     * file's obj_list). Another file's FREEMEM of the master's index answers
     * EINVAL and the block stays; the master frees it; idr_alloc gives the
     * lowest free id again, so a stale index names the next block. */
    drm_via_mem_t stale = { .type = VIA_MEM_VIDEO, .index = mem.index };
    assert(uc_via_ioctl(r.client, DRM_VIA_FREEMEM, &stale) == -EINVAL);
    assert(!uc_via_ioctl(r.master, DRM_VIA_FREEMEM, &mem));
    assert(uc_via_ioctl(r.master, DRM_VIA_FREEMEM, &mem) == -EINVAL);   /* freed once */
    mem = (drm_via_mem_t){ .type = VIA_MEM_VIDEO, .size = 4096 };
    assert(!uc_via_ioctl(r.master, DRM_VIA_ALLOCMEM, &mem) && mem.index == stale.index && mem.offset == 0x00f00000u);
    assert(uc_via_ioctl(r.client, DRM_VIA_FREEMEM, &stale) == -EINVAL);   /* the reused id is still the master's */
    uint32_t cmem[4] = { VIA_MEM_VIDEO, 4096, 0, 0 };
    assert(!wire(&r, DRM_VIA_ALLOCMEM, cmem, 16) && cmem[3] >= layout().texture);
    assert(!wire(&r, DRM_VIA_FREEMEM, cmem, 16));
    cmem[0] = VIA_MEM_AGP; cmem[2] = cmem[3] = 0;
    assert(wire(&r, DRM_VIA_ALLOCMEM, cmem, 16) == -EINVAL);   /* no client AGP map */
    assert(uc_via_reply_bytes(DRM_VIA_ALLOCMEM, 16) == 16 && uc_via_reply_bytes(DRM_VIA_DMA_BLIT, 40) == 0 &&
           uc_via_reply_bytes(DRM_VIA_WAIT_IRQ, 16) == 16 && uc_via_reply_bytes(DRM_VIA_CMDBUF_SIZE, 12) == 12 &&
           uc_via_reply_bytes(DRM_VIA_BLIT_SYNC, 8) == 0 && uc_via_reply_bytes(0x3a, 16) == 16 &&
           uc_via_reply_bytes(DRM_VIA_FLUSH, 0) == 0 && uc_via_reply_bytes(DRM_VIA_DMA_INIT, 16) == 16);
    tear_down(&r);   /* master close: lastclose, the master's block reclaimed by preclose */
    puts("VIA DRM module: master sequence AGP_INIT/FB_INIT/maps/SAREA/MAP_INIT (futex + dmablit init), DRM_MASTER and CAP_SYS_ADMIN refusals, device vs client VRAM managers, FREEMEM of another file's block refused (fx-chromefin part 16), no client AGP, Linux out_size table, clean teardown PASS");
}
/* Expected executed stream after n submissions: the payloads in order. */
static uint32_t *expected; static size_t expected_n, expected_cap;
static void expect(const uint32_t *w, size_t n)
{
    while (expected_n + n > expected_cap) { expected_cap = expected_cap ? expected_cap * 2 : 4096; expected = realloc(expected, expected_cap * 4); }
    memcpy(expected + expected_n, w, n * 4); expected_n += n;
}
static void test_ring(uint32_t ring_bytes, unsigned speed, uint32_t bias, uint16_t id)
{
    model_reset();
    H.speed = speed; H.reader_bias = bias;
    struct rig r; bring_up(&r, id, true);
    assert(!ring_init(&r, ring_bytes, 0x418));
    drm_via_private_t *v = dpriv(&r);
    assert((uint8_t *)v->ring.virtual_start == H.agp + RING_OFFSET && H.starts_cmd == 1);
    assert(H.start == AGP_BASE + RING_OFFSET && H.end == AGP_BASE + RING_OFFSET + ring_bytes);
    assert(v->dma_diff == 8u - bias && H.stalled);
    uint32_t q[4] = { VIA_DMA_INITIALIZED, 0, 0, 0 };
    assert(!wire(&r, DRM_VIA_DMA_INIT, q, 16) && uc_via_ring_ready(r.d));
    expected_n = 0; H.exec_n = 0;
    uint32_t w[64], pro[2048];
    unsigned total = 0, rounds = 0;
    for (unsigned i = 0; total < 2u * ring_bytes + ring_bytes / 2u; i++, rounds++) {
        int pn = uc_mesa_prologue(r.pio, pro, ARRAY_SIZE(pro));
        assert(pn > 0 && !(pn & 1) && pro[0] == HALCYON_HEADER2 && pro[1] == 0x10000);
        unsigned n = stream(w, i + 1, layout().front);
        int ce = cmdbuffer(&r, w, n);
        if (ce) fprintf(stderr, "submission %u failed: %d\n", i, ce);
        assert(!ce);
        expect(pro, (size_t)pn); expect(w, n);
        total += (unsigned)pn * 4u + n * 4u;
        if (!(i % 7)) {   /* CMDBUF_SIZE: SPACE without wait, LAG with wait */
            uint32_t s[3] = { VIA_CMDBUF_SPACE, 0, 1 };
            assert(!wire(&r, DRM_VIA_CMDBUF_SIZE, s, 12) && s[2] > 0 && s[2] <= ring_bytes);
            /* LAG with wait busy-reads the reader through the raw pointer;
             * the model advances only on register reads and sleeps, so a slow
             * regulator is asked without waiting (real hardware advances). */
            s[0] = VIA_CMDBUF_LAG; s[1] = speed ? 0 : 1; s[2] = 50000;
            int le = wire(&r, DRM_VIA_CMDBUF_SIZE, s, 12);
            assert(speed ? (!le || le == -EAGAIN) : (!le && s[2] <= 50000));
        }
    }
    /* Flush: upstream via_driver_dma_quiescent; the regulator drains. */
    assert(!wire(&r, DRM_VIA_FLUSH, NULL, 0));
    tick(10000);
    assert(H.stalled && !H.overflow && H.dummy_blits == 0);
    /* Drop the dummy bitblts via_cmdbuf_jump inserts after each wrap. */
    size_t o = 0;
    for (size_t i = 0; i < H.exec_n; i++) {
        if (i + 5 < H.exec_n && H.exec[i] == 0xf0000003u && H.exec[i + 1] == 0 && H.exec[i + 2] == 0xf0000004u &&
            H.exec[i + 3] == 0 && H.exec[i + 4] == 0xf0000000u && H.exec[i + 5] == 0xaa002001u) { i += 5; H.dummy_blits++; continue; }
        H.exec[o++] = H.exec[i];
    }
    if (o != expected_n || memcmp(H.exec, expected, o * 4)) {
        size_t k = 0; while (k < o && k < expected_n && H.exec[k] == expected[k]) k++;
        fprintf(stderr, "ring stream mismatch at %zu: exec %zu expected %zu (%08x vs %08x)\n", k, o, expected_n,
                k < o ? H.exec[k] : 0, k < expected_n ? expected[k] : 0);
        assert(0);
    }
    assert(H.jumps >= 2 && H.dummy_blits == 2u * H.jumps && total > 2u * ring_bytes);
    /* An unlimited regulator is always paused when via_hook_segment looks
     * (PCI restart each time); a lagging one mostly meets the new pause
     * address in memory. */
    if (!speed) assert(H.pauses_pci >= rounds);
    else assert(H.pauses_pci < rounds);
    struct uc_via_stats st; uc_via_stats_get(r.d, &st);
    assert(st.ring_submissions == rounds && !st.ring_fallbacks && !st.lost && st.ring_up);
    struct uc_mesa_stats ps; uc_mesa_stats(r.pio, &ps);
    assert(ps.submissions == rounds && !H.pio_submits);
    /* Cleanup: STOP breakpoint, regulator stopped, ring unmapped. */
    drm_via_dma_init_t c = { .func = VIA_CLEANUP_DMA };
    assert(!uc_via_ioctl(r.master, DRM_VIA_DMA_INIT, &c) && !v->ring.virtual_start && H.stops == 1 && H.iounmaps == 1);
    assert(wire(&r, DRM_VIA_DMA_INIT, q, 16) == -EFAULT);
    tear_down(&r);
    printf("VIA DRM module: AGP ring %u KiB speed=%u bias=%u id=%04x: via_cmdbuf_start (dma_diff=%u), %u submissions with prologue, "
           "%u wraps (via_cmdbuf_jump + dummy bitblts), %u PCI pause restarts, CMDBUF_SIZE space/lag, FLUSH, executed stream == payloads, STOP cleanup PASS\n",
           ring_bytes / 1024, speed, bias, id, 8u - bias, rounds, H.jumps, H.pauses_pci);
}
static void test_ring_refusal(void)
{
    model_reset();
    struct rig r; bring_up(&r, 0x3122, true);
    assert(!ring_init(&r, 1u << 20, 0x418));
    uint32_t w[64], pro_before[2048], pro_after[2048];
    unsigned n = stream(w, 1, layout().front);
    assert(!cmdbuffer(&r, w, n));
    tick(1000);
    drm_via_private_t *v = dpriv(&r);
    unsigned low = v->dma_low; size_t exec = H.exec_n;
    int pb = uc_mesa_prologue(r.pio, pro_before, 2048);
    /* 2D fill outside the client's surfaces: footprint refusal, no ring write. */
    n = stream(w, 2, 0x00010000u);
    assert(cmdbuffer(&r, w, n) == -EINVAL && v->dma_low == low);
    tick(1000);
    assert(H.exec_n == exec);
    int pa = uc_mesa_prologue(r.pio, pro_after, 2048);
    assert(pa == pb && !memcmp(pro_before, pro_after, (size_t)pa * 4));
    /* Forbidden scanout register (verifier), odd quadword (PCI path). */
    uint32_t bad[2] = { 0xf0000000u | 0xa4, 0 };
    assert(cmdbuffer(&r, bad, 2) == -EINVAL && v->dma_low == low);
    struct uc_via_stats st; uc_via_stats_get(r.d, &st);
    assert(st.ring_refused == 2);
    /* Tail and length rules. A header1 pair cut after its register word is
     * refused by the parser; whole-quadword streams (28 and 30 words) take
     * the ring; a 29-word stream (a three-word HC block appended) is not
     * whole quadwords and runs on the PCI path through the PIO owner's
     * engine claim, leaving the ring untouched. */
    n = stream(w, 3, layout().front);
    unsigned subs = H.pio_submits;
    w[n] = 0xf000000bu; w[n + 1] = 0x33u; w[n + 2] = 0xf000000bu; w[n + 3] = 0x44u;
    assert(cmdbuffer(&r, w, n + 1) == -EINVAL);
    uc_via_stats_get(r.d, &st); uint64_t fb = st.ring_fallbacks;
    unsigned lowb = v->dma_low;
    assert(!cmdbuffer(&r, w, n + 2) && v->dma_low != lowb && H.pio_submits == subs);
    lowb = v->dma_low;
    assert(!cmdbuffer(&r, w, n + 4) && v->dma_low != lowb && H.pio_submits == subs);
    uint32_t odd[40]; memcpy(odd, w, n * 4);
    odd[n] = HALCYON_HEADER2; odd[n + 1] = 0x10000; odd[n + 2] = 0x42000000u | 0x90a00u;
    lowb = v->dma_low;
    assert(!cmdbuffer(&r, odd, n + 3) && v->dma_low == lowb && H.pio_submits == subs + 1);
    uc_via_stats_get(r.d, &st); assert(st.ring_fallbacks == fb + 1);
    /* PCICMD runs on the client's PIO port while the ring is up. */
    memcpy(H.user, w, n * 4);
    assert(!uc_via_wire(r.client, DRM_VIA_PCICMD, NULL, 0, USER_BASE, n * 4, &user) && H.pio_submits == subs + 2);
    uc_via_stats_get(r.d, &st); assert(st.ring_fallbacks == fb + 1);
    tear_down(&r);
    puts("VIA DRM module: CMDBUFFER footprint dry run refuses before any ring write (dma_low, executed stream and PIO image unchanged), verifier refusal, PCICMD through the PIO owner with engine claim while the ring is up PASS");
}
static void test_ring_dead(void)
{
    model_reset();
    struct rig r; bring_up(&r, 0x3122, true);
    assert(!ring_init(&r, 1u << 20, 0x418));
    uint32_t w[64]; unsigned n = stream(w, 1, layout().front);
    assert(!cmdbuffer(&r, w, n));
    H.dead = true;                     /* the regulator stops responding */
    uint64_t t0 = H.now_us;
    int e = 0;
    /* The reader stays behind the writer, so upstream keeps accepting until
     * the wrap needs it to move (via_cmdbuf_jump -> via_cmdbuf_wait). */
    unsigned accepted = 0;
    for (unsigned i = 0; i < 3000 && !e; i++) { e = cmdbuffer(&r, w, n); accepted += !e; }
    struct uc_via_stats st; uc_via_stats_get(r.d, &st);
    assert(e == -EIO && st.lost && !st.ring_up && st.waits_expired >= 1);
    assert(accepted > 100 && accepted < 2000);
    assert(H.now_us - t0 < 2000000u);   /* bounded by the request budget */
    /* Lost: new contexts get PCI, streams take the PIO path, claims refuse. */
    uint32_t q[4] = { VIA_DMA_INITIALIZED, 0, 0, 0 };
    assert(wire(&r, DRM_VIA_DMA_INIT, q, 16) == -EFAULT);
    assert(cmdbuffer(&r, w, n) == -EBUSY);       /* owner claim refuses the lost engine */
    assert(uc_via_engine_claim(r.d) == -EBUSY && !r.d->lock_depth);
    H.dead = false;
    tear_down(&r);
    puts("VIA DRM module: dead command regulator: bounded ring wait (budget, status-register poison), -EIO (no endless -EAGAIN), device lost, PCI for new contexts, claims refused PASS");
}
static void test_flush_busy(void)
{
    model_reset();
    struct rig r; bring_up(&r, 0x3118, true);
    assert(!ring_init(&r, 1u << 20, 0x418));
    uint32_t w[64]; unsigned n = stream(w, 1, layout().front);
    assert(!cmdbuffer(&r, w, n));
    assert(!uc_via_engine_claim(r.d)); uc_via_engine_release(r.d);
    H.running = true; H.stalled = false; H.dead = true;     /* busy forever */
    uint64_t t0 = H.now_us;
    assert(wire(&r, DRM_VIA_FLUSH, NULL, 0) == -EBUSY);
    struct uc_via_stats st; uc_via_stats_get(r.d, &st);
    assert(st.lost && H.now_us - t0 < 1000000u);
    assert(uc_via_session_begin(r.master)==-EIO && uc_via_session_commit(r.master)==-EIO);
    assert(r.d->lost && !r.d->clients_paused); /* no loss/quarantine clearing */
    H.dead = false; H.stalled = true;
    tear_down(&r);
    puts("VIA DRM module: FLUSH on a regulator that never idles is bounded and marks the device lost PASS");
}
static void install_irq(struct rig *r, bool line)
{
    H.line_mode = line;
    assert(!uc_via_irq_install(r->master, 11));
    struct uc_via_stats st; uc_via_stats_get(r->d, &st);
    assert(st.irq_installed && st.irq_line == line);
}
static void test_irq_registers(uint16_t id)
{
    model_reset();
    struct rig r; bring_up(&r, id, true);
    H.irq_enable = 0x00080000u; H.irq_pending = 0x8u;           /* stale firmware state */
    install_irq(&r, true);
    uint32_t want = 0x80000000u | (1u << 19) | (1u << 21) | (1u << 23) | (id == 0x3118 ? (1u << 11) | (1u << 25) : 0);
    assert(H.irq_enable == want && !H.irq_pending && (H.crtc[0x11] & 0x30) == 0x30);
    assert(dpriv(&r)->num_irqs == (id == 0x3118 ? 4u : 2u));
    assert(uc_via_irq_install(r.master, 11) == -EBUSY && uc_via_irq_install(r.client, 11) == -EACCES);
    assert(uc_via_irq_install(r.master, -1) == -EINVAL && uc_via_irq_install(r.master, 0) == -EINVAL);
    /* A shared line that is not ours: IRQ_NONE. */
    assert(uc_via_irq_handler(r.d) == IRQ_NONE);
    assert(!uc_via_irq_uninstall(r.master) && !(H.irq_enable & ~0x80000000u) && !(H.crtc[0x11] & 0x30));
    assert(uc_via_irq_uninstall(r.master) == -EINVAL);
    tear_down(&r);
    printf("VIA DRM module: IRQ %04x preinstall/postinstall/uninstall registers (GLOBAL + vblank + DMA TD%s, CR11 0x30), shared-line IRQ_NONE, master-only PASS\n",
           id, id == 0x3118 ? " + HQV" : "");
}
static int wait_vblank(struct rig *r, uint32_t type, uint32_t seq, uint32_t *reply)
{
    uint32_t w[4] = { type, seq, 0, 0 };
    int e = uc_via_wire(r->client, 0x3a, w, 16, 0, 0, &user);
    if (reply) memcpy(reply, w, 16);
    return e;
}
static void test_vblank(bool line)
{
    model_reset();
    struct rig r; bring_up(&r, 0x7205, true);
    uint32_t rep[4];
    assert(wait_vblank(&r, _DRM_VBLANK_RELATIVE, 1, rep) == -EOPNOTSUPP);
    install_irq(&r, line);
    H.vblank_on = true; H.next_vblank_us = H.now_us + 16667;
    assert(!wait_vblank(&r, _DRM_VBLANK_RELATIVE, 0, rep) && rep[1] == 0);
    assert(H.irq_enable & (1u << 19));                       /* via_enable_vblank */
    H.wait_peer=r.d;H.wait_file=r.client;
    assert(!wait_vblank(&r, _DRM_VBLANK_RELATIVE, 3, rep) && rep[1] == 3 && H.vblanks >= 3);
    assert(dpriv(&r)->vbl_received.counter >= 3 && H.peer_claims==1 && !r.d->lock_depth);
    uint32_t now = rep[1];
    assert(!wait_vblank(&r, _DRM_VBLANK_ABSOLUTE, now + 2, rep) && rep[1] == now + 2);
    assert(!wait_vblank(&r, _DRM_VBLANK_ABSOLUTE, now, rep) && rep[1] >= now + 2);       /* already passed */
    now = rep[1];
    assert(!wait_vblank(&r, _DRM_VBLANK_ABSOLUTE | _DRM_VBLANK_NEXTONMISS, now - 5, rep) && rep[1] == now + 1);
    assert(wait_vblank(&r, _DRM_VBLANK_RELATIVE | _DRM_VBLANK_EVENT, 1, rep) == -EINVAL);
    assert(wait_vblank(&r, _DRM_VBLANK_RELATIVE | _DRM_VBLANK_SIGNAL, 1, rep) == -EINVAL);
    assert(wait_vblank(&r, _DRM_VBLANK_RELATIVE | _DRM_VBLANK_SECONDARY, 1, rep) == -EINVAL);
    /* No vblanks: 3000 ms upstream timeout, -EBUSY. */
    H.vblank_on = false;
    uint64_t t0 = H.now_us;
    assert(wait_vblank(&r, _DRM_VBLANK_RELATIVE, 1, rep) == -EBUSY);
    assert(H.now_us - t0 >= 2990000u && H.now_us - t0 < 3200000u);
    /* drm_vblank_put: interrupt disabled after the 5000 ms offdelay. */
    assert(H.irq_enable & (1u << 19));
    for (unsigned i = 0; i < 60; i++) { tick(100000); uc_via_poll(r.d); }
    assert(!(H.irq_enable & (1u << 19)) && !r.d->dev.vblank[0].enabled);
    /* Caller ending: -EINTR as under a Linux signal. */
    H.ending = true;
    assert(wait_vblank(&r, _DRM_VBLANK_RELATIVE, 1, rep) == -EINTR);
    H.ending = false;
    struct uc_via_stats st; uc_via_stats_get(r.d, &st);
    assert(line ? (st.irqs > 0 && H.irq_deliveries > 0) : (st.polls > 0 && !H.irq_deliveries));
    tear_down(&r);
    printf("VIA DRM module: WAIT_VBLANK %s: relative/absolute/passed/NEXTONMISS, EVENT/SIGNAL/secondary refused, 3000 ms -EBUSY, 5000 ms offdelay disable, -EINTR on caller exit PASS\n",
           line ? "on an attached line" : "polled (no line)");
}
static int wait_irq(struct rig *r, uint32_t irq, uint32_t type, uint32_t seq, uint32_t *rep)
{
    uint32_t w[4] = { irq, type, seq, 0 };
    int e = wire(r, DRM_VIA_WAIT_IRQ, w, 16);
    if (rep) memcpy(rep, w, 16);
    return e;
}
static void test_wait_irq(void)
{
    model_reset();
    struct rig r; bring_up(&r, 0x3122, true);
    uint32_t rep[4];
    assert(wait_irq(&r, 0, VIA_IRQ_ABSOLUTE, 0, rep) == -EINVAL);        /* not installed: num_irqs 0 */
    install_irq(&r, true);
    /* UniChrome: num_irqs 2, irq_map[0..1] = -1 (upstream tables): refused. */
    assert(wait_irq(&r, 0, VIA_IRQ_ABSOLUTE, 0, rep) == -EINVAL && wait_irq(&r, 3, VIA_IRQ_ABSOLUTE, 0, rep) == -EINVAL);
    tear_down(&r);
    model_reset();
    bring_up(&r, 0x3118, true);
    install_irq(&r, true);
    /* HQV0 status condition (masks[0]: 0x3d0 & 0x8010 == 0). */
    H.hqv_status = 0x8010; H.hqv_clear_us = H.now_us + 50000;
    uint64_t t0 = H.now_us;
    assert(!wait_irq(&r, 0, VIA_IRQ_ABSOLUTE, 0, rep) && H.now_us - t0 >= 50000 && H.now_us - t0 < 200000);
    /* Forced sequence on HQV0 interrupts counted by the handler. */
    H.hqv_irq_every_us = 20000; H.next_hqv_us = H.now_us + 20000;
    assert(!wait_irq(&r, 0, VIA_IRQ_RELATIVE | VIA_IRQ_FORCE_SEQUENCE, 3, rep));
    unsigned seen = (unsigned)atomic_read(&dpriv(&r)->via_irqs[0].irq_received);
    /* drm_via_irqwait_t overlays the reply on the request: reply.sequence is
     * the request's type (RELATIVE cleared by via_wait_irq) and tval_sec
     * overwrites the updated request.sequence, exactly as Linux returns it. */
    assert(seen >= 3 && rep[1] == VIA_IRQ_FORCE_SEQUENCE);
    assert(wait_irq(&r, 0, VIA_IRQ_RELATIVE | VIA_IRQ_SIGNAL, 1, rep) == -EINVAL);
    assert(wait_irq(&r, 0, 7, 1, rep) == -EINVAL);
    assert(wait_irq(&r, 2, VIA_IRQ_ABSOLUTE, 0, rep) == -EINVAL);     /* dma0_dd: irq_map -1 */
    /* No interrupts: 3 s bound. */
    H.hqv_irq_every_us = 0;
    t0 = H.now_us;
    assert(wait_irq(&r, 0, VIA_IRQ_RELATIVE | VIA_IRQ_FORCE_SEQUENCE, 1, rep) == -EBUSY && H.now_us - t0 >= 2990000u);
    tear_down(&r);
    puts("VIA DRM module: WAIT_IRQ: UniChrome tables refuse (irq_map -1), Pro group A HQV0 status wait, forced sequence counted by the handler, SIGNAL/type/unmapped refused, 3 s -EBUSY PASS");
}
static void fill_user(uint32_t at, uint32_t n, uint32_t seed)
{
    for (uint32_t i = 0; i < n; i++) H.user[at - USER_BASE + i] = (uint8_t)(seed * 131u + i * 7u + (i >> 8));
}
static int client_dma(struct rig *r, uint32_t lines, uint32_t len, uint32_t fb, int32_t fb_stride, uint32_t mem,
                      uint32_t mem_stride, bool to_fb)
{
    uint32_t w[10] = { lines, len, fb, (uint32_t)fb_stride, mem, mem_stride, 0, to_fb, 0, 0 };
    return wire(r, DRM_VIA_DMA_BLIT, w, 40);
}
static void test_dma(bool line, enum dma_mode mode)
{
    model_reset();
    H.dma_mode = mode; H.dma_delay = 3;
    struct rig r; bring_up(&r, 0x3108, true);
    if (line) install_irq(&r, true);
    struct uc_mesa_config c = layout();
    /* Client upload: 3 lines of 5000 bytes, user stride 8192, flipped fb. */
    uint32_t mem = USER_BASE + 0x10000, fb = c.texture + 0x40000;
    fill_user(mem, 3 * 8192, 5);
    H.ndesc = 0;
    assert(!client_dma(&r, 3, 5000, fb, -10240, mem, 8192, true));
    for (unsigned l = 0; l < 3; l++)
        assert(!memcmp(H.vram + fb - (int64_t)l * 10240, H.user + (mem - USER_BASE) + l * 8192, 5000));
    /* via_map_blit_for_device builds one descriptor per page piece, line by
     * line, each pointing at the previous one: the engine runs them in the
     * exact reverse of that order (the staging copy is page aligned). */
    uint32_t want[16]; unsigned nw = 0;
    for (unsigned l = 0; l < 3; l++) {
        uint32_t at = l * 8192u, left = 5000, dev = fb - l * 10240u;
        while (left) { uint32_t piece = 4096u - (at & 4095u); if (piece > left) piece = left; want[nw++] = dev; at += piece; dev += piece; left -= piece; }
    }
    assert(H.ndesc == nw);
    for (unsigned i = 0; i < nw; i++) assert(H.desc_dev[i] == want[nw - 1 - i]);
    /* Download into another user range, collapsed (strides == length). */
    memset(H.user + 0x80000, 0, 65536);
    assert(!client_dma(&r, 4, 4096, fb - 2 * 10240, 4096, USER_BASE + 0x80000, 4096, false));
    assert(!memcmp(H.user + 0x80000, H.vram + fb - 2 * 10240, 16384));
    /* Refusals before the engine: footprint, upstream limits, alignment. */
    unsigned starts = H.dma[0].starts + H.dma[1].starts;
    assert(client_dma(&r, 1, 4096, 0x1000, 4096, mem, 4096, true) == -EINVAL);           /* outside surfaces */
    assert(client_dma(&r, 2049, 16, fb, 16, mem, 16, true) == -EINVAL);
    assert(client_dma(&r, 2, 4096, fb, 4096, mem, 3 * 4096 + 4096, true) == -EINVAL);    /* stride gap > 2 pages */
    assert(client_dma(&r, 1, 64, fb, 64, mem + 4, 64, true) == -EINVAL);                 /* upstream 16-byte rule */
    assert(client_dma(&r, 1, 64, fb + 2, 64, mem, 64, true) == -EINVAL);                 /* fb 4-byte rule */
    assert(client_dma(&r, 1, 64, fb, 64, USER_BASE + USER_BYTES - 32, 64, true) == -EFAULT);
    assert(H.dma[0].starts + H.dma[1].starts == starts);
    /* A second VIA_INIT_MAP (allowed by upstream) re-runs via_init_dmablit
     * on records already on the run lists; timers keep running. Upstream
     * resets the queue indices, so the earlier blits' work runs first (an
     * outstanding slot would be orphaned, as on Linux). */
    for (unsigned i = 0; i < 4; i++) { tick(5000); uc_via_poll(r.d); }
    assert(!H.pins && !r.d->staging);
    unsigned timers = 0, works = 0;
    for (struct timer_list *t = r.d->timers; t; t = t->ciuki_next) timers++;
    for (struct work_struct *k = r.d->works; k; k = k->ciuki_next) works++;
    drm_via_init_t again = { .func = VIA_INIT_MAP, .sarea_priv_offset = 1024, .fb_offset = r.fb_token,
                             .mmio_offset = r.mmio_token, .agpAddr = AGP_BASE };
    assert(!uc_via_ioctl(r.master, DRM_VIA_MAP_INIT, &again));
    unsigned timers2 = 0, works2 = 0;
    for (struct timer_list *t = r.d->timers; t; t = t->ciuki_next) timers2++;
    for (struct work_struct *k = r.d->works; k; k = k->ciuki_next) works2++;
    assert(timers2 == timers && works2 == works && timers >= 2);
    /* Master (in-kernel DDX) blits from kernel memory, asynchronous, then sync. */
    uint8_t *k = p_alloc(&H, 4 * 4096);     /* upstream pins num_lines * mem_stride */
    for (unsigned i = 0; i < 4 * 4096; i++) k[i] = (uint8_t)(i * 13u);
    drm_via_dmablit_t x = { .num_lines = 1, .line_length = 3 * 4096 - 256, .fb_addr = 0x00f10000u, .fb_stride = 3 * 4096,
                            .mem_addr = k + 256, .mem_stride = 3 * 4096, .to_fb = 1 };
    assert(!uc_via_ioctl(r.master, DRM_VIA_DMA_BLIT, &x) && x.sync.engine == 0 && x.sync.sync_handle);
    assert(!uc_via_ioctl(r.master, DRM_VIA_BLIT_SYNC, &x.sync));
    assert(!memcmp(H.vram + 0x00f10000u, k + 256, 3 * 4096 - 256));
    /* The work item frees descriptor pages and unpins pages afterwards. */
    for (unsigned i = 0; i < 4; i++) { tick(5000); uc_via_poll(r.d); }
    assert(!H.pins && !r.d->staging && H.pages == 0);
    p_free(&H, k);
    struct uc_via_stats st; uc_via_stats_get(r.d, &st);
    assert(st.blits == 2 && !st.lost && !st.pinned_pages && !st.staging_buffers);
    if (line) assert(H.irq_deliveries > 0);
    tear_down(&r);
    printf("VIA DRM module: PCI DMA blit (%s, %s completion): client staging up/down incl. negative fb stride and collapsed lines, reverse descriptor chain, refusals before the engine, master async + BLIT_SYNC, work item unpin/free PASS\n",
           line ? "IRQ line" : "poll timer", mode == DMA_IMMEDIATE ? "immediate" : "delayed");
}
static void test_dma_descriptor_boundaries(void)
{
    model_reset();H.dma_mode=DMA_IMMEDIATE;
    struct rig r;bring_up(&r,0x3108,true);
    const unsigned counts[]={255,256,257,511,512,513};
    for(unsigned i=0;i<ARRAY_SIZE(counts);i++) {
        unsigned bytes=counts[i]*4096;
        uint8_t *memory=p_alloc(&H,bytes);assert(memory);
        for(unsigned j=0;j<bytes;j++)memory[j]=(j*7u+i)&255;
        memset(H.vram+0x100000,0x6a,bytes);
        drm_via_dmablit_t b={.num_lines=1,.line_length=bytes,.fb_addr=0x100000,
            .fb_stride=bytes,.mem_addr=memory,.mem_stride=bytes,.to_fb=1};
        assert(!uc_via_ioctl(r.master,DRM_VIA_DMA_BLIT,&b));
        assert(!uc_via_ioctl(r.master,DRM_VIA_BLIT_SYNC,&b.sync));
        for(unsigned j=0;j<4;j++){tick(5000);uc_via_poll(r.d);}
        assert(!memcmp(memory,H.vram+0x100000,bytes) && !H.pins && !H.pages);
        p_free(&H,memory);
    }
    tear_down(&r);
    puts("VIA DMA descriptors: 255/256/257 and 511/512/513 complete page boundaries, exact native blit bytes, balanced pages/pins PASS");
}
static void test_dma_abort(void)
{
    model_reset();
    H.dma_mode = DMA_STUCK;
    struct rig r; bring_up(&r, 0x3122, true);
    struct uc_mesa_config c = layout();
    uint32_t mem = USER_BASE, fb = c.texture;
    fill_user(mem, 4096, 9);
    uint64_t t0 = H.now_us;
    /* Upstream aborts after one second; an aborted blit counts as done. */
    assert(!client_dma(&r, 1, 4096, fb, 4096, mem, 4096, true));
    assert(H.dma[0].aborts == 1 && H.now_us - t0 >= 1000000u && H.now_us - t0 < 1500000u);
    for (unsigned i = 0; i < 4; i++) { tick(5000); uc_via_poll(r.d); }
    assert(!H.pins && !r.d->staging);
    /* Dead engine: the abort never clears DE; the bounded sync fails, the
     * device is lost, the staging stays with the slot. */
    H.dma_mode = DMA_DEAD;
    int e = client_dma(&r, 1, 4096, fb, 4096, mem, 4096, true);
    struct uc_via_stats st; uc_via_stats_get(r.d, &st);
    assert(e && st.lost && st.staging_buffers == 1 && H.pins == 1);
    assert(uc_via_destroy(r.d) == -EBUSY);
    /* The engine recovers: the next abort completes, the work item frees. */
    H.dma_mode = DMA_STUCK; H.dma[0].csr &= ~CSR_DE; H.dma[0].active = false;
    for (unsigned i = 0; i < 400 && r.d->staging; i++) { tick(5000); uc_via_poll(r.d); }
    assert(!r.d->staging && !H.pins);
    tear_down(&r);
    puts("VIA DRM module: DMA abort after 1 s completes the slot; dead engine: bounded sync, device lost, staging retained while pinned, destroy refused, freed after recovery PASS");
}
static void test_dma_slots_and_wrap(void)
{
    model_reset();
    H.dma_mode = DMA_DEAD;
    struct rig r; bring_up(&r, 0x3122, true);
    uint8_t *k = p_alloc(&H, 4096);
    drm_via_dmablit_t x = { .num_lines = 1, .line_length = 1024, .fb_addr = 0x00f00000u, .fb_stride = 1024,
                            .mem_addr = k, .mem_stride = 1024, .to_fb = 1 };
    for (unsigned i = 0; i < VIA_NUM_BLIT_SLOTS - 1; i++) assert(!uc_via_ioctl(r.master, DRM_VIA_DMA_BLIT, &x));
    uint64_t t0 = H.now_us;
    assert(uc_via_ioctl(r.master, DRM_VIA_DMA_BLIT, &x) == -EBUSY && H.now_us - t0 >= 990000u);
    /* Recover and drain. */
    H.dma_mode = DMA_IMMEDIATE; H.dma[0].csr &= ~CSR_DE; H.dma[0].active = false;
    for (unsigned i = 0; i < 1000 && (H.pins || dpriv(&r)->blit_queues[0].num_free != VIA_NUM_BLIT_SLOTS - 1); i++) { tick(4000); uc_via_poll(r.d); }
    assert(!H.pins && dpriv(&r)->blit_queues[0].num_free == VIA_NUM_BLIT_SLOTS - 1);
    /* Handle wraparound (via_dmablit_active allows it). */
    drm_via_blitq_t *q = &dpriv(&r)->blit_queues[0];
    q->cur_blit_handle = q->done_blit_handle = 0xfffffff0u;
    for (unsigned i = 0; i < 40; i++) {
        assert(!uc_via_ioctl(r.master, DRM_VIA_DMA_BLIT, &x));
        assert(!uc_via_ioctl(r.master, DRM_VIA_BLIT_SYNC, &x.sync));
        tick(4000); uc_via_poll(r.d);
    }
    assert(q->cur_blit_handle == 0x18u && q->done_blit_handle == 0x18u);
    drm_via_blitsync_t bad = { 1, 2 };
    assert(uc_via_ioctl(r.master, DRM_VIA_BLIT_SYNC, &bad) == -EINVAL);
    p_free(&H, k);
    tear_down(&r);
    puts("VIA DRM module: blit queue keeps one slot free (7 outstanding, 8th waits HZ then -EBUSY), drains after recovery, 40 blits across handle wraparound, bad engine refused PASS");
}
static void test_futex(void)
{
    model_reset();
    struct rig r; bring_up(&r, 0x3122, false);
    uint32_t fx[4] = { VIA_FUTEX_WAKE, 0, 0, 0 };
    struct uc_mesa_host host = { r.d, o_alloc, o_free, o_submit };
    struct uc_mesa_config c = layout();
    r.pio = uc_mesa_create(&host, &c); r.client = uc_via_open(r.d, r.pio);
    assert(wire(&r, DRM_VIA_DEC_FUTEX, fx, 16) == -EINVAL);     /* before MAP_INIT (Linux would oops) */
    assert(uc_via_close(r.client) == 0); r.client = NULL; uc_mesa_destroy(r.pio); r.pio = NULL;
    assert(!uc_via_close(r.master)); assert(!uc_via_destroy(r.d));
    bring_up(&r, 0x3122, true);
    drm_via_private_t *v = dpriv(&r);
    volatile unsigned *lock = (volatile unsigned *)&XVMCLOCKPTR(v->sarea_priv, 2)->lock;
    assert(!wire(&r, DRM_VIA_DEC_FUTEX, fx, 16));
    *lock = 5; H.futex_word = lock; H.futex_value = 6; H.futex_at_us = H.now_us + 40000;
    fx[0] = VIA_FUTEX_WAIT; fx[1] = 1000; fx[2] = 2; fx[3] = 5;
    uint64_t t0 = H.now_us;
    assert(!wire(&r, DRM_VIA_DEC_FUTEX, fx, 16) && H.now_us - t0 >= 40000 && H.now_us - t0 < 100000);
    fx[1] = 100; fx[3] = 6; t0 = H.now_us;
    /* (ms / 10) * (HZ / 100) jiffies: 20 jiffies = 80 ms at HZ 250, as Linux. */
    assert(wire(&r, DRM_VIA_DEC_FUTEX, fx, 16) == -EBUSY && H.now_us - t0 >= 76000 && H.now_us - t0 < 120000);
    fx[2] = VIA_NR_XVMC_LOCKS;
    assert(wire(&r, DRM_VIA_DEC_FUTEX, fx, 16) == -EFAULT);
    /* via_release_futex on the client's context close frees its lock. */
    *lock = _DRM_LOCK_HELD | (unsigned)r.client->ctx.handle;
    assert(!uc_via_close(r.client)); r.client = NULL;
    assert(*lock == 0);
    tear_down(&r);
    puts("VIA DRM module: XvMC DEC_FUTEX: refused before MAP_INIT, WAKE, WAIT until the SAREA lock word changes, timeout -EBUSY, lock bound -EFAULT, context close releases its decoder lock PASS");
}
static void test_lifecycle(void)
{
    model_reset();
    struct rig r; bring_up(&r, 0x3118, true);
    install_irq(&r, true);
    assert(!ring_init(&r, 1u << 20, 0x418));
    /* A second client: closing it is not the last context. */
    struct uc_mesa_host host = { r.d, o_alloc, o_free, o_submit };
    struct uc_mesa_config c = layout();
    struct uc_mesa_drm *pio2 = uc_mesa_create(&host, &c);
    struct uc_via_file *c2 = uc_via_open(r.d, pio2);
    assert(c2 && uc_via_open_master(r.d) == NULL);
    assert(!uc_via_close(c2)); uc_mesa_destroy(pio2);
    assert(r.d->dev.irq_enabled && uc_via_ring_ready(r.d));
    assert(!uc_via_close(r.client)); r.client = NULL; uc_mesa_destroy(r.pio); r.pio = NULL;
    assert(r.d->dev.irq_enabled && uc_via_ring_ready(r.d));
    /* The master's context is the last: via_final_context uninstalls the
     * IRQ and cleans the ring up (STOP), as on X server exit. */
    assert(!uc_via_close(r.master)); r.master = NULL;
    assert(!r.d->dev.irq_enabled && !uc_via_ring_ready(r.d) && H.stops == 1 && !H.line_attached);
    assert(!(H.irq_enable & ~0x80000000u));
    assert(!uc_via_destroy(r.d));
    assert(!H.allocations && !H.pages && !H.pins && !H.nregions);
    puts("VIA DRM module: lifecycle: one master, client closes keep IRQ/ring, the master's last context runs via_final_context (IRQ uninstall, ring STOP), lastclose, unload, no leaks PASS");
}
static void test_retained_session(unsigned irq_mode)
{
    model_reset();
    struct rig r; bring_up(&r,0x3118,true);
    if (irq_mode) install_irq(&r,irq_mode==2);
    assert(!ring_init(&r,1u<<20,0x418));
    uint32_t words[64];unsigned count=stream(words,7,layout().front);
    memcpy(H.user,words,count*4);freeze_at_copy=r.master;
    unsigned refused=freeze_copy_refusals;
    assert(!uc_via_wire(r.client,DRM_VIA_PCICMD,NULL,0,USER_BASE,count*4,&user));
    assert(freeze_copy_refusals==refused+1 && !r.d->clients_paused);
    /* OPEN can allocate before it publishes a context. Its whole lifetime,
     * including an allocation failure, excludes VT and master retirement. */
    for (unsigned fail=0;fail<3;fail++) {
        freeze_at_allocation=r.master;H.fail_allocation=fail;
        unsigned allocations=freeze_allocation_refusals,files=r.d->open_files;
        struct uc_via_file *extra=uc_via_open(r.d,r.pio);
        assert(freeze_allocation_refusals==allocations+1 && !r.d->client_entries && !r.d->clients_paused);
        if (fail) assert(!extra && r.d->open_files==files);
        else { assert(extra && r.d->open_files==files+1);assert(!uc_via_close(extra)); }
    }
    assert(uc_via_session_begin(r.client)==-EACCES);
    r.client->waiters=1;
    assert(uc_via_session_begin(r.master)==-EBUSY && !r.d->clients_paused);
    r.client->waiters=0;
    r.d->client_entries=1;
    assert(uc_via_session_begin(r.master)==-EBUSY && !r.d->clients_paused);
    r.d->client_entries=0;
    assert(!uc_via_session_begin(r.master));
    assert(uc_via_session_begin(r.master)==-EBUSY);
    assert(!uc_via_session_abort(r.master) && !r.d->clients_paused);
    uint32_t mem[4]={VIA_MEM_VIDEO,4096,0,0};
    assert(!wire(&r,DRM_VIA_ALLOCMEM,mem,sizeof(mem)));
    uint32_t saved_mem[4];memcpy(saved_mem,mem,sizeof(mem));
    for (unsigned cycle=0;cycle<3;cycle++) {
        assert(!uc_via_session_begin(r.master));
        assert(uc_via_session_park(r.master)==-EBUSY); /* ring is still live */
        assert(!uc_via_open(r.d,r.pio) && uc_via_close(r.client)==-EBUSY);
        assert(uc_via_close(r.master)==-EBUSY && uc_via_destroy(r.d)==-EBUSY);
        assert(wire(&r,DRM_VIA_FREEMEM,mem,sizeof(mem))==-EAGAIN && !memcmp(mem,saved_mem,sizeof(mem)));
        assert(uc_via_ioctl(r.client,DRM_VIA_FLUSH,NULL)==-EAGAIN);
        uint32_t vblank[4]={1,1,0,0},before[4];memcpy(before,vblank,sizeof(before));
        assert(uc_via_wait_vblank(r.client,vblank)==-EAGAIN && !memcmp(before,vblank,sizeof(before)));
        drm_via_dma_init_t stop={.func=VIA_CLEANUP_DMA};
        assert(!uc_via_ioctl(r.master,DRM_VIA_DMA_INIT,&stop));
        if (irq_mode==2 && !cycle) {
            int (*query)(void *)=r.d->p.irq_detached;r.d->p.irq_detached=NULL;
            assert(uc_via_session_park(r.master)==-EOPNOTSUPP && r.d->dev.irq_enabled);
            r.d->p.irq_detached=query;
            detach_refusal=-EBUSY;
            assert(uc_via_session_park(r.master)==-EBUSY && !r.d->dev.irq_enabled && !r.d->parked);
            assert(r.d->clients_paused);
            detach_refusal=0;
        }
        assert(!uc_via_session_park(r.master) && !uc_via_session_park(r.master));
        assert(r.d->parked && !r.d->dev.irq_enabled && !H.line_attached);
        uint64_t clock=H.now_us;
        struct uc_via_stats before_poll,after_poll;uc_via_stats_get(r.d,&before_poll);
        uc_via_poll(r.d);assert(uc_via_irq_handler(r.d)==IRQ_NONE);
        uc_via_stats_get(r.d,&after_poll);
        assert(H.now_us==clock && before_poll.polls==after_poll.polls && before_poll.irqs==after_poll.irqs);
        assert(uc_via_engine_claim(r.d)==-EAGAIN);
        assert(uc_via_ioctl(r.master,DRM_VIA_FLUSH,NULL)==-EAGAIN);
        assert(uc_via_irq_install(r.master,11)==-EAGAIN && uc_via_irq_uninstall(r.master)==-EAGAIN);
        assert(uc_via_session_abort(r.master)==-EBUSY && uc_via_session_commit(r.master)==-EBUSY);
        assert(!uc_via_session_return(r.master) && r.d->dev.irq_enabled==(irq_mode!=0));
        assert(r.d->clients_paused && !r.d->parked);
        assert(!ring_init(&r,1u<<20,0x418));
        assert(!uc_via_session_commit(r.master) && !r.d->clients_paused);
        assert(uc_via_session_commit(r.master)==-EBUSY);
        assert(!wire(&r,DRM_VIA_FLUSH,NULL,0));
    }
    assert(!wire(&r,DRM_VIA_FREEMEM,mem,sizeof(mem)));
    tear_down(&r);
    puts("VIA retained session: live files/BOs, whole-entry and waiter exclusion, original ring cleanup/restart, IRQ detach proof/retry, no away hardware access, repeated return and admission commit PASS");
}
static void test_recovery(void)
{
    model_reset();struct rig r;bring_up(&r,0x3118,true);install_irq(&r,true);
    assert(!ring_init(&r,1u<<20,0x418));
    drm_via_private_t *v=priv(r.d);
    r.client->waiters=1;
    assert(uc_via_recovery(r.master,UC_VIA_RECOVERY_BEGIN)==-EBUSY);
    r.client->waiters=0;
    assert(uc_via_recovery(r.client,UC_VIA_RECOVERY_BEGIN)==-EACCES);
    for (unsigned cycle=0;cycle<3;cycle++) {
        H.dead=true;H.running=true;H.stalled=false;H.recover_on_start=true;
        assert(wire(&r,DRM_VIA_FLUSH,NULL,0)==-EBUSY && r.d->lost);
        assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_BEGIN));
        assert(uc_via_recovery(r.master,UC_VIA_RECOVERY_COMMIT)==-EINVAL);
        assert(wire(&r,DRM_VIA_FLUSH,NULL,0)==-EAGAIN && uc_via_close(r.client)==-EBUSY);
        assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_STOP) && !v->ring.virtual_start);
        assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_START) && v->ring.virtual_start && r.d->lost);
        assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_VERIFY));
        assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_COMMIT) && !r.d->lost && !r.d->clients_paused);
        assert(v->sarea_priv->ctxOwner==-1 && r.d->open_files==2);
    }
    H.dma_mode=DMA_DEAD;fill_user(USER_BASE,4096,9);
    assert(client_dma(&r,1,4096,layout().texture,4096,USER_BASE,4096,true)<0);
    unsigned pins=H.pins;assert(pins && r.d->staging && r.d->lost);
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_BEGIN));
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_STOP));
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_START));
    assert(uc_via_recovery(r.master,UC_VIA_RECOVERY_VERIFY)<0 && H.pins==pins && r.d->staging);
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_ABORT) && r.d->lost && r.d->clients_paused);
    H.dma_mode=DMA_STUCK; /* original abort now receives a real DE-clear response */
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_BEGIN));
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_STOP));
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_START));
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_VERIFY) && !H.pins && !r.d->staging);
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_COMMIT));
    tear_down(&r);
    puts("VIA recovery lifecycle: original quiescent/STOP/restart, live files, strict phase order, repeated hangs, DMA-dead pin retention and original abort/workqueue completion PASS");
}
static void test_lock_contention(void)
{
    model_reset();
    struct rig r; bring_up(&r, 0x3122, true);
    assert(!ring_init(&r, 1u << 20, 0x418));
    uint32_t w[64]; unsigned n = stream(w, 1, layout().front);
    /* Another task holds the device (sleeping in an upstream wait): the
     * submission waits for it instead of failing, then runs. */
    r.d->lock_depth = 1; H.unlock_dev = r.d; H.unlock_at = H.now_us + 20000;
    uint64_t t0 = H.now_us;
    assert(!cmdbuffer(&r, w, n) && H.now_us - t0 >= 20000 && !r.d->lock_depth);
    /* A holder that never lets go: bounded -EBUSY, nothing changed. */
    r.d->lock_depth = 1;
    unsigned low = dpriv(&r)->dma_low;
    t0 = H.now_us;
    assert(cmdbuffer(&r, w, n) == -EBUSY && dpriv(&r)->dma_low == low);
    assert(H.now_us - t0 >= UC_VIA_RING_BUDGET_US && H.now_us - t0 < 2u * UC_VIA_RING_BUDGET_US);
    assert(uc_via_engine_claim(r.d) == -EBUSY && r.d->lock_depth == 1);   /* a refused claim takes nothing */
    r.d->lock_depth = 0;
    assert(!uc_via_engine_claim(r.d) && r.d->lock_depth == 1);
    uc_via_engine_release(r.d);
    tear_down(&r);
    puts("VIA DRM module: device lock: a contender waits for a sleeping holder within its budget, a stuck holder gives a bounded -EBUSY with no ring write, refused claims hold nothing PASS");
}
static void test_failed_recovery_close(void)
{
    model_reset();struct rig r;bring_up(&r,0x3118,true);install_irq(&r,true);
    assert(!ring_init(&r,1u<<20,0x418));
    H.dead=true;H.running=true;H.stalled=false;H.recover_on_start=true;
    assert(wire(&r,DRM_VIA_FLUSH,NULL,0)<0 && r.d->lost);
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_BEGIN));
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_STOP));
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_START));
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_ABORT));
    assert(r.d->lost && r.d->clients_paused && !r.d->recovering && !priv(r.d)->ring.virtual_start);
    assert(uc_via_ioctl(r.client,DRM_VIA_CMDBUFFER,&(drm_via_cmdbuffer_t){0})==-EIO);
    assert(wire(&r,DRM_VIA_CMDBUFFER,NULL,0)==-EIO);
    assert(uc_via_wait_vblank(r.client,(uint32_t[4]){0})==-EIO);
    unsigned context=r.client->ctx.handle;
    r.d->master.lock.hw_lock->lock=_DRM_LOCK_HELD|context; /* dying userspace CAS owner */
    assert(!uc_via_close(r.client));r.client=NULL;
    assert(!(r.d->master.lock.hw_lock->lock&_DRM_LOCK_HELD) && r.d->open_files==1);
    assert(!uc_via_abandon(r.master) && r.d->lost && !r.d->clients_paused);
    tear_down(&r);
    puts("r1 finding 6: failed certificate keeps loss; stopped dying client closes and releases its CAS lock, then ordinary master/module teardown frees all backing PASS");
}
static void test_parked_master_retirement(void)
{
    model_reset();struct rig r;bring_up(&r,0x3118,true);
    drm_via_mem_t mem={.type=VIA_MEM_VIDEO,.size=4096};
    assert(!uc_via_native_ioctl(r.master,DRM_IOCTL_VIA_ALLOCMEM,&mem,sizeof(mem)));
    assert(!uc_via_session_begin(r.master) && !uc_via_session_park(r.master));
    assert(!uc_via_session_lost(r.d) && r.d->lost && r.d->parked);
    assert(!uc_via_native_ioctl(r.master,DRM_IOCTL_VIA_FREEMEM,&mem,sizeof(mem)));
    mem=(drm_via_mem_t){.type=VIA_MEM_VIDEO,.size=4096};
    assert(uc_via_native_ioctl(r.master,DRM_IOCTL_VIA_ALLOCMEM,&mem,sizeof(mem))==-EAGAIN);
    assert(uc_via_ioctl(r.client,DRM_VIA_FLUSH,NULL)==-EIO);
    assert(!uc_via_close(r.client));r.client=NULL;
    assert(!uc_via_abandon(r.master) && r.d->lost);
    tear_down(&r);
    puts("r1 finding 6: permanent parked master's original CPU FREEMEM runs, allocation/commands remain paused, ordinary close/unbind completes PASS");
}
static void test_client_lock_wire(void)
{
    model_reset();struct rig r;bring_up(&r,0x3118,true);
    uint32_t query[2]={0};
    assert(!uc_via_wire(r.client,CORE_ADD_CTX,query,8,0,0,NULL));
    assert(query[0]==(uint32_t)r.client->ctx.handle && query[0]!=(uint32_t)r.master->ctx.handle);
    assert(uc_via_reply_bytes(CORE_ADD_CTX,8)==8);
    assert(uc_via_wire(r.client,CORE_ADD_CTX,query,4,0,0,NULL)==-EINVAL);
    uint32_t lock[2]={query[0],0};
    unsigned master=uc_via_native_context(r.master);
    assert(!uc_via_native_lock(r.master,master,0));
    unsigned held=r.d->master.lock.hw_lock->lock;
    assert(uc_via_wire(r.client,CORE_LOCK,lock,8,0,0,NULL)==-EAGAIN);
    assert((r.d->master.lock.hw_lock->lock&~_DRM_LOCK_CONT)==held);
    assert(uc_via_wire(r.client,CORE_UNLOCK,(uint32_t[2]){master,0},8,0,0,NULL)==-EINVAL);
    assert(!uc_via_native_unlock(r.master,master));
    assert(!uc_via_wire(r.client,CORE_LOCK,lock,8,0,0,NULL));
    assert(!uc_via_close(r.client));r.client=NULL;
    assert(!(r.d->master.lock.hw_lock->lock&_DRM_LOCK_HELD));
    assert(!uc_via_native_lock(r.master,master,0) && !uc_via_native_unlock(r.master,master));
    tear_down(&r);
    puts("r2 finding 3: copied DRM context identity, authenticated slow lock, contention cannot steal server lock, close releases client holder PASS");
}
/* fx-chromerec Part 7 (review r4 finding 2): a lock request from a context
 * that cannot sleep (the panic path: interrupts off, sync.c thread_context)
 * is refused at once while a client holds the lock or the device is busy:
 * no sleep, no time spent, no _DRM_LOCK_CONT published. */
static void test_native_lock_cannot_sleep(void)
{
    model_reset();struct rig r;bring_up(&r,0x3118,true);
    uint32_t query[2]={0};
    assert(!uc_via_wire(r.client,CORE_ADD_CTX,query,8,0,0,NULL));
    uint32_t lock[2]={query[0],0};
    unsigned master=uc_via_native_context(r.master);
    assert(!uc_via_wire(r.client,CORE_LOCK,lock,8,0,0,NULL));
    unsigned held=r.d->master.lock.hw_lock->lock;
    assert(held==(_DRM_LOCK_HELD|query[0]));
    panic_context=true;
    unsigned sleeps=provider_sleeps; uint64_t now=H.now_us;
    assert(uc_via_native_lock(r.master,master,0)==-EAGAIN);
    assert(provider_sleeps==sleeps && H.now_us==now);
    assert(r.d->master.lock.hw_lock->lock==held);
    assert(!uc_via_wire(r.client,CORE_UNLOCK,lock,8,0,0,NULL));
    assert(!(r.d->master.lock.hw_lock->lock&_DRM_LOCK_HELD));
    /* The device lock held by another entry: also refused, nothing waits. */
    r.d->lock_depth=1;
    assert(uc_via_native_lock(r.master,master,0)==-EAGAIN);
    assert(provider_sleeps==sleeps && H.now_us==now && !(r.d->master.lock.hw_lock->lock&_DRM_LOCK_HELD));
    r.d->lock_depth=0;
    /* A free lock is still taken without waiting. */
    assert(!uc_via_native_lock(r.master,master,0) && provider_sleeps==sleeps);
    assert(!uc_via_native_unlock(r.master,master));
    panic_context=false;
    assert(!uc_via_close(r.client));r.client=NULL;
    tear_down(&r);
    puts("chromerec r4 finding 2: a lock request that cannot sleep is refused EAGAIN at once (client holder or busy device), no sleep, no CONT PASS");
}
static void test_native_lock_policy(void)
{
    model_reset();struct rig r;bring_up(&r,0x3118,true);
    assert(!ring_init(&r,1u<<20,0x418));
    H.dead=H.running=H.recover_on_start=true;H.stalled=false;
    uint32_t context=uc_via_native_context(r.master);
    assert(!uc_via_native_lock(r.master,context,0) && !r.d->lost);
    assert(!uc_via_native_unlock(r.master,context));
    assert(uc_via_native_lock(r.master,context,0x02)==-EBUSY && r.d->lost);
    assert(!(r.d->master.lock.hw_lock->lock&_DRM_LOCK_HELD));
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_BEGIN));
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_STOP));
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_START));
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_VERIFY));
    assert(!uc_via_recovery(r.master,UC_VIA_RECOVERY_COMMIT));
    tear_down(&r);
    puts("r1 finding 5: ordinary DRILock acquires before engine recovery; explicit DRM_LOCK_QUIESCENT still performs the original bounded quiescent wait PASS");
}
int main(void)
{
    setbuf(stdout, NULL);
    test_create();
    test_master_sequence();
    test_ring(1u << 20, 0, 0, 0x3122);
    test_ring(2u << 20, 0, 8, 0x3118);
    test_ring(1u << 20, 64, 0, 0x7205);
    test_ring_refusal();
    test_ring_dead();
    test_flush_busy();
    test_irq_registers(0x3122);
    test_irq_registers(0x3118);
    test_vblank(true);
    test_vblank(false);
    test_wait_irq();
    test_dma(true, DMA_IMMEDIATE);
    test_dma(false, DMA_DELAYED);
    test_dma_descriptor_boundaries();
    test_dma_abort();
    test_dma_slots_and_wrap();
    test_futex();
    test_lifecycle();
    test_retained_session(0);
    test_retained_session(1);
    test_retained_session(2);
    test_lock_contention();
    test_recovery();
    test_failed_recovery_close();
    test_parked_master_retirement();
    test_native_lock_policy();
    test_native_lock_cannot_sleep();
    test_client_lock_wire();
    free(expected); free(H.exec);
    puts("VIA DRM module: all host tests PASS");
    return 0;
}
