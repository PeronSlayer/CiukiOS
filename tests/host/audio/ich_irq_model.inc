/* fx-irqstall: independent model of the ICH AC'97 native audio bus masters'
 * interrupt status, acknowledgement and INTx level, shared by the audio and
 * shared-IRQ fixtures. Sources (quoted in docs/validation/fx-irqstall.md):
 * - Intel 82801DB ICH4 datasheet 290744, 14.2.4 x_SR: FIFOE, BCIS and LVBCI
 *   are R/WC, remain active until software writes 1, "The interrupt is
 *   cleared when the software clears this bit"; CELV/DCH are RO. 14.2.7 x_CR:
 *   RPBM 0 pauses and retains state; RR resets every bus-master register
 *   except IOCE/FEIE/LVBIE. 14.2.9 GLOB_STA: MINT, POINT and PIINT are RO and
 *   clear only "when the specific status bit is cleared".
 * - QEMU v9.2.0 hw/audio/ac97.c: update_sr() asserts INTx on a status
 *   transition enabled by IOCE/LVBIE and deasserts only when FIFOE, BCIS and
 *   LVBCI are all clear; a GLOB_STA write clears only RCS/S1R1/S0R1/GSCI;
 *   reset_bm_regs() deasserts; transfer_audio() sets BCIS for an IOC
 *   descriptor and, at CIV==LVI, LVBCI|DCH|CELV and halts; an LVI write
 *   restarts a halted running engine.
 * Intel register layout only: index 0 PCM in, 1 PCM out, 2 Mic in, at
 * NABMBAR + 0x10*index; GLOB_STA's three interrupt bits at 0x30.
 *
 * fx-vmac97: ichm_reset_vbox() selects the VirtualBox 7.2.22 model
 * (src/VBox/Devices/Audio/DevIchAc97.cpp, tag v7.2.22, SHA-256 0bcbe146...):
 * - x_SR is 0000h after power-on and after a device reset: the PDM instance
 *   data starts zeroed and neither ichac97R3StreamConstruct, ichac97R3Reset nor
 *   ichac97R3StreamReset writes Regs.sr. Intel's default is 0001h (82801AA
 *   datasheet 290655-003, 12.2.4) and QEMU's ac97_on_reset -> reset_bm_regs
 *   sets SR_DCH, so only VirtualBox reports an unhalted idle engine.
 * - ichac97IoPortNabmWrite, AC97_NABM_OFF_CR: RR runs ichac97R3StreamReset and
 *   then ichac97StreamUpdateSR(..., AC97_SR_DCH), the only way an engine that
 *   never ran reaches DCH. Without RR the value is stored and only an RPBM
 *   change acts: 1->0 sets DCH, 0->1 clears it and fetches the next BDLE
 *   (ichac97R3StreamFetchNextBdle: CIV = PIV, PIV + 1). A CR=0 write to an
 *   engine whose RPBM is already clear leaves SR unchanged.
 * - rr_no_halt is a fault knob, not VirtualBox: RR resets but never sets DCH. */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#define ICHM_FIFOE 0x10u
#define ICHM_BCIS 0x08u
#define ICHM_LVBCI 0x04u
#define ICHM_CELV 0x02u
#define ICHM_DCH 0x01u
#define ICHM_INT (ICHM_FIFOE | ICHM_BCIS | ICHM_LVBCI)
#define ICHM_IOCE 0x10u
#define ICHM_FEIE 0x08u
#define ICHM_LVBIE 0x04u
#define ICHM_RR 0x02u
#define ICHM_RPBM 0x01u
#define ICHM_IOC 0x80000000u
struct ichm_bm {
    uint32_t bdbar, bd_addr, bd_ctl;
    uint8_t civ, lvi, piv, cr;
    uint16_t sr, picb;
};
struct ichm {
    struct ichm_bm bm[3];
    bool level;                         /* the function's INTx, driven as QEMU does */
    bool vbox, rr_no_halt;              /* fx-vmac97: DevIchAc97 CR/SR semantics; fault knob */
    unsigned asserts, deasserts, completions, halts, lvi_writes, sr_acks, glob_writes, accesses;
    unsigned resets[3], cr_writes;      /* RR writes per engine; every CR write */
    void *(*p2v)(uint32_t);
};
static void ichm_reset(struct ichm *m, void *(*p2v)(uint32_t))
{
    memset(m, 0, sizeof(*m));
    m->p2v = p2v;
    for (unsigned i = 0; i < 3; i++) m->bm[i].sr = ICHM_DCH;
}
static inline void ichm_reset_vbox(struct ichm *m, void *(*p2v)(uint32_t))
{
    ichm_reset(m, p2v);
    m->vbox = true;
    for (unsigned i = 0; i < 3; i++) m->bm[i].sr = 0;
}
/* Every engine paused and halted, as BME may be enabled over it. */
static inline bool ichm_all_halted(const struct ichm *m)
{
    for (unsigned i = 0; i < 3; i++)
        if ((m->bm[i].cr & (ICHM_RPBM | ICHM_RR)) || !(m->bm[i].sr & ICHM_DCH)) return false;
    return true;
}
/* The bus master whose register file holds NABMBAR offset off, or none. */
static bool ichm_owns(unsigned off) { return off < 0x2c && (off & 15) < 12; }
static void ichm_update_sr(struct ichm *m, struct ichm_bm *r, uint16_t sr)
{
    unsigned now = sr & ICHM_INT, old = r->sr & ICHM_INT;
    bool event = false, level = false;
    if (now ^ old) {
        if (!now) event = true;
        else {
            if ((now & ICHM_LVBCI) && (r->cr & ICHM_LVBIE)) event = level = true;
            if ((now & ICHM_BCIS) && (r->cr & ICHM_IOCE)) event = level = true;
        }
    }
    r->sr = sr;
    if (!event) return;
    if (level && !m->level) m->asserts++;
    if (!level && m->level) m->deasserts++;
    m->level = level;
}
static void ichm_fetch(struct ichm *m, struct ichm_bm *r)
{
    const uint32_t *bd = (const uint32_t *)m->p2v(r->bdbar + r->civ * 8u);
    r->bd_addr = bd[0];
    r->bd_ctl = bd[1];
    r->picb = (uint16_t)r->bd_ctl;
}
/* GLOB_STA bits 5-7, derived from the status registers (RO). */
static uint32_t ichm_glob_int(const struct ichm *m)
{
    return (m->bm[0].sr & ICHM_INT ? 1u << 5 : 0) | (m->bm[1].sr & ICHM_INT ? 1u << 6 : 0) |
           (m->bm[2].sr & ICHM_INT ? 1u << 7 : 0);
}
static uint8_t ichm_byte(const struct ichm_bm *r, unsigned k)
{
    switch (k) {
    case 0: case 1: case 2: case 3: return (uint8_t)(r->bdbar >> (8 * k));
    case 4: return r->civ;
    case 5: return r->lvi;
    case 6: return (uint8_t)r->sr;
    case 7: return (uint8_t)(r->sr >> 8);
    case 8: return (uint8_t)r->picb;
    case 9: return (uint8_t)(r->picb >> 8);
    case 10: return r->piv;
    default: return r->cr;
    }
}
static uint32_t ichm_read(struct ichm *m, unsigned off, unsigned width)
{
    struct ichm_bm *r = &m->bm[off / 16];
    unsigned k = off & 15;
    uint32_t v = 0;
    for (unsigned i = 0; i < width && k + i < 12; i++) v |= (uint32_t)ichm_byte(r, k + i) << (8 * i);
    return v;
}
static void ichm_write(struct ichm *m, unsigned off, uint32_t v, unsigned width)
{
    struct ichm_bm *r = &m->bm[off / 16];
    unsigned k = off & 15;
    if (k == 0 && width == 4) { r->bdbar = v & ~7u; return; }
    if (k == 4 && width == 1) return;                   /* CIV is RO */
    if (k == 5 && width == 1) {
        if ((r->cr & ICHM_RPBM) && (r->sr & ICHM_DCH)) {
            r->sr &= (uint16_t)~(ICHM_DCH | ICHM_CELV);
            r->civ = r->piv; r->piv = (r->piv + 1) % 32; ichm_fetch(m, r);
        }
        r->lvi = v % 32; m->lvi_writes++;
        return;
    }
    if (k == 6 && (width == 1 || width == 2)) {
        if (v & ICHM_INT) m->sr_acks++;
        ichm_update_sr(m, r, r->sr & (uint16_t)~(v & ICHM_INT));
        return;
    }
    if (k == 11 && width == 1) {
        m->cr_writes++;
        if (v & ICHM_RR) {
            m->resets[off / 16]++;
            r->bdbar = 0; r->civ = 0; r->lvi = 0;
            if (!m->rr_no_halt) ichm_update_sr(m, r, ICHM_DCH);
            r->picb = 0; r->piv = 0; r->cr &= ICHM_IOCE | ICHM_FEIE | ICHM_LVBIE;
            return;
        }
        if (m->vbox) {
            bool changed = ((r->cr ^ v) & ICHM_RPBM) != 0;
            r->cr = v & 0x1f;
            if (!changed) return;
            if (!(r->cr & ICHM_RPBM)) r->sr |= ICHM_DCH;
            else { r->sr &= (uint16_t)~ICHM_DCH; r->civ = r->piv; r->piv = (r->piv + 1) % 32; ichm_fetch(m, r); }
            return;
        }
        r->cr = v & 0x1f;
        if (!(r->cr & ICHM_RPBM)) r->sr |= ICHM_DCH;
        else { r->civ = r->piv; r->piv = (r->piv + 1) % 32; ichm_fetch(m, r); r->sr &= (uint16_t)~ICHM_DCH; }
        return;
    }
    /* PICB/PIV are RO; no other width/offset is written by the driver. */
    CHECK(k == 8 || k == 10);
}
static bool ichm_running(const struct ichm *m, unsigned i)
{ return (m->bm[i].cr & ICHM_RPBM) && !(m->bm[i].sr & ICHM_DCH); }
/* Consume samples inside the current buffer; the end is ichm_complete. */
static void ichm_consume(struct ichm *m, unsigned i, unsigned samples)
{
    struct ichm_bm *r = &m->bm[i];
    if (!ichm_running(m, i) || r->picb <= 1) return;
    r->picb -= (uint16_t)(samples < r->picb ? samples : r->picb - 1u);
}
/* The last sample of the current buffer has been processed. */
static void ichm_complete(struct ichm *m, unsigned i)
{
    struct ichm_bm *r = &m->bm[i];
    if (!ichm_running(m, i)) return;
    uint16_t sr = r->sr & (uint16_t)~ICHM_CELV;
    if (r->bd_ctl & ICHM_IOC) sr |= ICHM_BCIS;
    r->picb = 0;
    m->completions++;
    if (r->civ == r->lvi) { sr |= ICHM_LVBCI | ICHM_DCH | ICHM_CELV; m->halts++; }
    else { r->civ = r->piv; r->piv = (r->piv + 1) % 32; ichm_fetch(m, r); }
    ichm_update_sr(m, r, sr);
}
