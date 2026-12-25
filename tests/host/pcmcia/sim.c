/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus host tests: platform.h on a simulated machine.
 *   time      a virtual microsecond clock; udelay moves it, msleep and
 *             waits let it run to the next event (no wall-clock time);
 *   threads   cooperative ucontext threads (the test body, pccardd,
 *             pcmcia-socket-startup) under one scheduler, as one CPU
 *             without preemption: a thread runs until it sleeps or waits;
 *   interrupts the controllers' INTA levels, delivered to the attached
 *             chain members at every scheduling point and in busy waits
 *             while IF is set; round 2: an 8259A model of the ISA lines
 *             (edge triggered: a rising edge latches IRR, delivered while
 *             the line is unmasked), the controllers' ISA outputs (ExCA
 *             CSCINT/INTCTL routing, TI diagnostic and CSCROUTE, bridge
 *             control INTR), lines held by system drivers, a chattering
 *             device, and the autoprobe's per-line states;
 *   models    register-level TI PCI1450 and Ricoh RL5C476 II CardBus
 *             controllers (PCI configuration header type 2, the CardBus
 *             socket registers and the ExCA registers; TI PCI1450 data
 *             manual SCPS052, Ricoh R5C476II, i82365SL-DF as the Linux
 *             headers name them), a 16-bit card with its attribute memory
 *             (the CIS at even addresses), configuration registers, I/O
 *             space and READY timing, and a CardBus card with a type-0
 *             configuration header and sizable BARs. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <assert.h>
#include "sim.h"
#include "../../../src/kernel/drivers/pcmcia/platform.h"
#define PCI_DEVFN_SLOT(d) (((d) >> 3) & 0x1f)

uint64_t sim_now_us;
#define FAIL(...) do { fprintf(stderr, "SIM FAIL: " __VA_ARGS__); fputc('\n', stderr); sim_log_dump(); abort(); } while (0)

/* ------------------------------------------------------------------ log */
#define LOG_BYTES 65536
static char logbuf[LOG_BYTES];
static size_t loglen;
static bool verbose;
void pcp_log(int level, const char *text)
{
    char line[256];
    int n = snprintf(line, sizeof(line), "[%8.3f] <%d> %s\n", sim_now_us / 1000.0, level, text);
    if (n < 0) return;
    if ((size_t)n >= sizeof(line)) n = sizeof(line) - 1;
    if (loglen + (size_t)n >= LOG_BYTES) loglen = 0;          /* bounded: keep the latest */
    memcpy(logbuf + loglen, line, (size_t)n); loglen += (size_t)n; logbuf[loglen] = 0;
    if (verbose) fputs(line, stderr);
}
bool sim_log_has(const char *needle) { return strstr(logbuf, needle) != NULL; }
void sim_log_dump(void) { fputs(logbuf, stderr); }

/* --------------------------------------------------------------- memory */
size_t sim_fail_alloc_size;
unsigned sim_fail_alloc_after, sim_fail_alloc_hits;
void *pcp_zalloc(size_t n)
{
    if (sim_fail_alloc_size == n) {
        if (sim_fail_alloc_after) sim_fail_alloc_after--;
        else { sim_fail_alloc_hits++; sim_fail_alloc_size = 0; return NULL; }
    }
    return calloc(1, n ? n : 1);
}
void pcp_free(void *p) { free(p); }

/* ------------------------------------------------------- the interrupt flag */
static uint32_t if_flag = 0x200;
uint32_t pcp_irq_save(void) { uint32_t f = if_flag; if_flag = 0; return f; }
void pcp_irq_restore(uint32_t f) { if_flag = f & 0x200; }

/* -------------------------------------------------------------- threads */
enum { T_RUN, T_WAIT, T_SLEEP, T_DONE };
struct sim_thread {
    ucontext_t ctx;
    char *stack;
    int state;
    pcp_cond_fn cond;
    void *arg;
    uint64_t deadline_us;
    void (*fn)(void *);
    void *fn_arg;
    const char *name;
};
#define THREADS 16
static struct sim_thread *threads[THREADS];
static struct sim_thread *cur;
static ucontext_t sched_ctx;
static bool body_done;
static void thread_entry(void)
{
    struct sim_thread *t = cur;
    t->fn(t->fn_arg);
    t->state = T_DONE;
    swapcontext(&t->ctx, &sched_ctx);
}
void *pcp_thread_start(const char *name, void (*fn)(void *), void *arg)
{
    for (unsigned i = 0; i < THREADS; i++) {
        if (threads[i]) continue;
        struct sim_thread *t = calloc(1, sizeof(*t));
        t->stack = malloc(256 * 1024);
        t->fn = fn; t->fn_arg = arg; t->name = name; t->state = T_RUN;
        getcontext(&t->ctx);
        t->ctx.uc_stack.ss_sp = t->stack; t->ctx.uc_stack.ss_size = 256 * 1024; t->ctx.uc_link = 0;
        makecontext(&t->ctx, thread_entry, 0);
        threads[i] = t;
        return t;
    }
    return 0;
}
void *pcp_self(void) { return cur; }
static void yield_to_scheduler(void)
{
    if (!cur) FAIL("a sleep or wait outside a thread (interrupt or timer context)");
    if (!(if_flag & 0x200)) FAIL("thread %s sleeps with interrupts off", cur->name);
    swapcontext(&cur->ctx, &sched_ctx);
}
bool pcp_wait(pcp_cond_fn cond, void *arg, uint64_t deadline)
{
    if (cond(arg)) return true;
    if (!cur) { fprintf(stderr, "wait outside a thread\n"); __builtin_trap(); }
    cur->state = T_WAIT; cur->cond = cond; cur->arg = arg;
    cur->deadline_us = deadline == UINT64_MAX ? UINT64_MAX : deadline * 1000;
    yield_to_scheduler();
    return cond(arg);
}
void pcp_wake(void) { }
void pcp_msleep(unsigned ms)
{
    if (!cur) { fprintf(stderr, "msleep(%u) outside a thread\n", ms); __builtin_trap(); }
    cur->state = T_SLEEP; cur->deadline_us = sim_now_us + (uint64_t)ms * 1000;
    yield_to_scheduler();
}
void sim_sleep_ms(unsigned ms) { pcp_msleep(ms); }
bool sim_wait_until(bool (*cond)(void *), void *arg, unsigned ms)
{ return pcp_wait(cond, arg, (sim_now_us / 1000) + ms); }
uint64_t pcp_jiffies(void) { return sim_now_us / 1000; }
uint64_t pcp_now_us(void) { return sim_now_us; }

/* --------------------------------------------------------------- timers */
#define TIMERS 32
static struct pcp_timer *timers[TIMERS];
static uint64_t timer_at(const struct pcp_timer *t) { uint64_t v; memcpy(&v, t->opaque, sizeof(v)); return v; }
void pcp_timer_arm(struct pcp_timer *t, uint64_t expires)
{
    if (t->shutdown) return;
    uint64_t at = expires * 1000;
    memcpy(t->opaque, &at, sizeof(at));
    t->armed = true;
    for (unsigned i = 0; i < TIMERS; i++) if (timers[i] == t) return;
    for (unsigned i = 0; i < TIMERS; i++) if (!timers[i]) { timers[i] = t; return; }
    FAIL("timer table full");
}
bool pcp_timer_cancel(struct pcp_timer *t) { bool was = t->armed; t->armed = false; return was; }
void pcp_timer_shutdown_sync(struct pcp_timer *t)
{
    t->armed = false; t->shutdown = true;
    for (unsigned i = 0; i < TIMERS; i++) if (timers[i] == t) timers[i] = 0;
}

/* ------------------------------------------------------- the machine */
#define BRIDGES 4
static struct mbridge bridges[BRIDGES];
static unsigned nbridges;
struct p2p { unsigned devfn; uint8_t cfg[256]; bool used; };
static struct p2p p2p;
/* other functions of bus 0 whose BARs hold space */
static const struct { uint32_t id, class_rev; uint32_t bar[2]; uint32_t size[2]; unsigned devfn; } plain[] = {
    { 0x71908086, 0x06000003, { 0 }, { 0 }, 0x00 },                      /* host bridge */
    { 0x812910ec, 0x02000010, { 0x1001, 0xe0000000 }, { 0x100, 0x100 }, 0x18 },   /* a NIC */
};

static uint32_t cfg_get(const uint8_t *c, unsigned where, unsigned bytes)
{
    uint32_t v = 0;
    for (unsigned i = 0; i < bytes; i++) v |= (uint32_t)c[where + i] << (8 * i);
    return v;
}
static void cfg_put(uint8_t *c, unsigned where, unsigned bytes, uint32_t v)
{
    for (unsigned i = 0; i < bytes; i++) c[where + i] = (uint8_t)(v >> (8 * i));
}
static void bridge_update(struct mbridge *b);

struct mbridge *sim_bridge(int family, unsigned bus, unsigned devfn, unsigned irq)
{
    struct mbridge *b = &bridges[nbridges++];
    memset(b, 0, sizeof(*b));
    b->family = family; b->bus = bus; b->devfn = devfn; b->irq = irq; b->serial_irq_ok = true;
    b->isa_wired = 0xdef8;                      /* the ISA lines a laptop board wires */
    uint8_t *c = b->cfg;
    if (family == FAMILY_TI1450) {
        cfg_put(c, 0, 4, 0xac1b104c);           /* PCI1450 */
        cfg_put(c, 0x40, 4, 0x01301014);        /* subsystem: IBM */
        cfg_put(c, 0x80, 4, 0x08449060);        /* system control */
        c[0x92] = 0x66;                         /* device control: IMODE all serial */
        c[0x8b] = 0x40;                         /* GPIO3: not INTA (firmware left it so) */
    } else {
        cfg_put(c, 0, 4, 0x04761180);           /* RL5C476 II */
        cfg_put(c, 0x40, 4, 0x01301014);
        cfg_put(c, 0x80, 2, 0x0000);
        cfg_put(c, 0x82, 2, 0x0000);
    }
    cfg_put(c, 0x08, 4, 0x06070080);            /* class 06/07/00, revision */
    c[0x0e] = 0x02;                             /* header type 2 */
    c[0x3d] = 1;                                /* INTA */
    c[0x3c] = (uint8_t)irq;
    cfg_put(c, 0x3e, 2, 0x0340);                /* bridge control after reset: CRST, prefetch 0/1 */
    cfg_put(c, 0x10, 4, 0);                     /* BAR 0 unassigned */
    b->exca[0x00] = 0x84;                       /* i82365SL-DF */
    return b;
}
void sim_p2p(unsigned devfn, unsigned secondary, unsigned subordinate, uint32_t mem_base, uint32_t mem_limit,
             uint16_t io_base, uint16_t io_limit)
{
    p2p.used = true; p2p.devfn = devfn;
    uint8_t *c = p2p.cfg;
    cfg_put(c, 0, 4, 0x24488086);
    cfg_put(c, 0x08, 4, 0x06040081);
    c[0x0e] = 0x01;
    cfg_put(c, 0x18, 4, 0x00000000u | (subordinate << 16) | (secondary << 8));
    c[0x1c] = (uint8_t)(io_base >> 8 & 0xf0); c[0x1d] = (uint8_t)(io_limit >> 8 & 0xf0);
    cfg_put(c, 0x20, 2, mem_base >> 16 & 0xfff0); cfg_put(c, 0x22, 2, mem_limit >> 16 & 0xfff0);
    cfg_put(c, 0x24, 4, 0x0000fff0);            /* prefetchable window closed */
}

/* ---------------------------------------------------------- the socket */
#define CB_SOCKET_EVENT 0x00
#define CB_SOCKET_MASK 0x04
#define CB_SOCKET_STATE 0x08
#define CB_SOCKET_FORCE 0x0c
#define CB_SOCKET_CONTROL 0x10
static bool card_cardbus(const struct mbridge *b) { return b->card && b->card->cardbus; }
static uint32_t socket_state(const struct mbridge *b)
{
    uint32_t s = 0x30000000u;                   /* CB_3VSOCKET | CB_5VSOCKET */
    if (!b->card) return s | 0x6;               /* CDETECT1|2: empty */
    if (!b->interrogated) return s;
    s |= card_cardbus(b) ? 0x20 : 0x10;
    s |= b->card->key == 33 ? 0x800 : 0x400;
    if (b->power_good) s |= 0x8;
    if (b->card->ireq) s |= 0x40;
    return s;
}
static unsigned vcc_of(uint32_t control)
{
    switch (control & 0x70) { case 0x20: return 50; case 0x30: return 33; default: return 0; }
}
static unsigned vpp_of(uint32_t control)
{
    switch (control & 0x7) { case 1: return 120; case 2: return 50; case 3: return 33; default: return 0; }
}
static bool card_reset(const struct mbridge *b)
{
    if (!b->card) return true;
    if (card_cardbus(b)) return (cfg_get(b->cfg, 0x3e, 2) & 0x40) || !b->power_good;
    return !(b->exca[0x03] & 0x40) || !b->power_good;
}
static void track_reset(struct mbridge *b)
{
    struct mcard *c = b->card;
    if (!c) return;
    bool r = card_reset(b);
    if (r && !c->in_reset) { c->in_reset = true; c->reset_assert_us = sim_now_us; }
    else if (!r && c->in_reset) {
        c->in_reset = false;
        if (c->reset_assert_us && c->powered && c->reset_assert_us >= c->vcc_on_us) {
            unsigned w = (unsigned)(sim_now_us - c->reset_assert_us);
            c->reset_pulses++;
            if (!c->reset_pulse_min_us || w < c->reset_pulse_min_us) c->reset_pulse_min_us = w;
        }
        c->reset_release_us = sim_now_us;
        c->ready_at_us = sim_now_us + c->ready_us;
    }
}
static void apply_power(struct mbridge *b)
{
    unsigned vcc = vcc_of(b->control), vpp = vpp_of(b->control);
    struct mcard *c = b->card;
    if (c && vcc && (!b->interrogated || (c->cardbus && vcc != 33) || (c->key == 33 && vcc == 50))) {
        /* CB_BADVCCREQ: the controller refuses a Vcc the card's key does not allow. */
        b->bad_vcc_requests++;
        if (c->key == 33 && vcc == 50) c->overvolted = true;
        return;
    }
    if (c) {
        if (vcc && !c->powered) { c->powered = true; c->vcc_on_us = sim_now_us; b->power_good = false; b->power_good_at = sim_now_us + 5000; }
        if (!vcc && c->powered) { c->powered = false; b->power_good = false; b->event |= 0x8; }
        c->vcc = vcc; c->vpp = vpp;
        if (vcc > c->max_vcc) c->max_vcc = vcc;
    }
    track_reset(b);
}
void sim_insert(struct mbridge *b, struct mcard *c)
{
    b->card = c;
    b->interrogated = false; b->interrogate_at = sim_now_us + 1000;
    b->event |= 0x6;                            /* CD1EVENT|CD2EVENT */
    b->exca[0x04] |= 0x08;                      /* CSC: detect change */
    c->in_reset = true; c->powered = false;
    bridge_update(b);
}
void sim_remove(struct mbridge *b)
{
    if (b->card) { b->card->powered = false; b->card->ireq = false; }
    b->card = 0; b->interrogated = false; b->power_good = false;
    b->event |= 0x6;
    b->exca[0x04] |= 0x08;
    bridge_update(b);
}
void sim_card_irq(struct mcard *c, bool level) { c->ireq = level; }
void sim_power_cycle(void)
{
    for (unsigned i = 0; i < nbridges; i++) {
        struct mbridge *b = &bridges[i];
        uint8_t *c = b->cfg;
        cfg_put(c, 0x04, 2, 0);                  /* command */
        cfg_put(c, 0x10, 4, 0);                  /* BAR 0 */
        for (unsigned r = 0x18; r < 0x3c; r += 4) cfg_put(c, r, 4, 0);   /* buses, windows */
        c[0x3c] = (uint8_t)b->irq;               /* the BIOS routes the line again */
        cfg_put(c, 0x3e, 2, 0x0340);
        b->event = 0; b->mask = 0; b->control = 0; b->power = 0;
        memset(b->exca + 2, 0, sizeof(b->exca) - 2);
        /* the controller interrogated a present card when it powered up,
         * long before the system resumes */
        b->power_good = false; b->interrogated = b->card != NULL;
        struct mcard *k = b->card;
        if (!k) continue;
        k->powered = false; k->vcc = k->vpp = 0; k->in_reset = true; k->ireq = false;
        memset(k->cor, 0, sizeof(k->cor));
        for (unsigned f = 0; f < 2; f++) {
            if (!k->fn[f].present) continue;
            for (unsigned r = 1; r < 16; r++) if (r != 2 && r != 3 && r != 11 && r != 13) k->fn[f].cfg[r] = 0;
            k->fn[f].cfg[4] = k->fn[f].cfg[4] ? 1 : 0;   /* the I/O BAR's type bit */
            if (f == 0) k->fn[0].cfg[4] = 1;
            k->fn[f].cfg[15] = 0x0100;           /* line 0, pin INTA */
        }
    }
}
static void bridge_tick(struct mbridge *b)
{
    if (b->card && !b->interrogated && sim_now_us >= b->interrogate_at) { b->interrogated = true; apply_power(b); }
    if (b->card && b->card->powered && !b->power_good && sim_now_us >= b->power_good_at) {
        b->power_good = true; b->event |= 0x8; track_reset(b);
    }
}
static uint64_t bridge_next(const struct mbridge *b)
{
    uint64_t n = UINT64_MAX;
    if (b->card && !b->interrogated) n = b->interrogate_at;
    if (b->card && b->card->powered && !b->power_good && b->power_good_at < n) n = b->power_good_at;
    return n;
}
static bool card_ready(const struct mbridge *b)
{
    return b->card && b->power_good && !card_reset(b) && sim_now_us >= b->card->ready_at_us;
}
static uint8_t exca_status(const struct mbridge *b)
{
    uint8_t s = 0;
    if (b->card && !b->card->cardbus && b->interrogated) s |= 0x0c | 0x03;   /* detect, BVD1/BVD2 high */
    if (card_ready(b)) s |= 0x20;
    if (b->card && b->card->powered) s |= 0x40;
    return s;
}
/* The controller's INTA output, when the board routes it at all. */
static bool inta_routed(const struct mbridge *b)
{
    if (b->family == FAMILY_TI1450) {
        unsigned imode = b->cfg[0x92] & 0x06;
        if (imode == 0x06) return b->serial_irq_ok;
        return (b->cfg[0x8b] & 0xc0) == 0;      /* GPIO3 as INTA */
    }
    return !(cfg_get(b->cfg, 0x82, 2) & 0x20);  /* RL5C47X_MISC_PCI_INT_DIS */
}
/* The CSC interrupt's ISA line, 0: PCI INTA. ExCA CSCINT bits 7-4; a TI
 * bridge routes by them only with its diagnostic CSC bit set (TI1250_DIAG_
 * PCI_CSC), otherwise by ExCA INTCTL bit 4 (CSCROUTE: 1 = PCI). */
static unsigned csc_line(const struct mbridge *b)
{
    unsigned n = b->exca[0x05] >> 4;
    if (b->family == FAMILY_TI1450 && !(b->cfg[0x93] & 0x20)) return (b->exca[0x03] & 0x10) ? 0 : n;
    return n;
}
static bool csc_pending(const struct mbridge *b)
{
    return (b->event & b->mask) || (b->exca[0x04] & b->exca[0x05] & 0x0f);
}
static bool inta_level(const struct mbridge *b)
{
    if (!inta_routed(b)) return false;
    if (csc_pending(b) && !csc_line(b)) return true;
    if (b->card && b->card->ireq && b->card->powered && !(cfg_get(b->cfg, 0x3e, 2) & 0x80)) {
        if (b->card->cardbus) return true;
        if ((b->exca[0x03] & 0x20) && !(b->exca[0x03] & 0x0f)) return true;   /* IOCARD, IRQ to PCI */
    }
    return false;
}
/* Whether the controller's ISA interrupts leave it at all: a TI in
 * parallel-ISA mode needs the IRQ pins wired, in serial-ISA or all-serial
 * mode the board's IRQSER; PCI-only mode has none. */
static bool isa_delivered(const struct mbridge *b)
{
    if (b->family == FAMILY_TI1450) {
        unsigned imode = b->cfg[0x92] & 0x06;
        if (imode == 0x02) return b->isa_parallel_ok;
        if (imode == 0x04 || imode == 0x06) return b->serial_irq_ok;
        return false;
    }
    return true;
}
/* The ISA lines the controller drives high now: the CSC interrupt routed
 * by CSCINT, and a card's interrupt when bridge control INTR routes card
 * interrupts by ExCA INTCTL bits 3-0 (16-bit cards in I/O mode). */
static uint16_t bridge_isa(const struct mbridge *b)
{
    if (!isa_delivered(b)) return 0;
    uint16_t v = 0;
    unsigned n = csc_line(b);
    if (n && csc_pending(b)) v |= (uint16_t)(1u << n);
    if (b->card && b->card->ireq && b->card->powered && (cfg_get(b->cfg, 0x3e, 2) & 0x80)) {
        unsigned k = b->exca[0x03] & 0x0f;
        if (k && (b->card->cardbus || (b->exca[0x03] & 0x20))) v |= (uint16_t)(1u << k);
    }
    return v & b->isa_wired;
}
static void bridge_update(struct mbridge *b) { (void)b; }
static uint32_t socket_read(struct mbridge *b, unsigned off, unsigned bytes)
{
    if (off >= 0x800) {
        unsigned r = off - 0x800;
        if (r >= sizeof(b->exca)) return 0xff;
        if (r == 0x01) return exca_status(b);
        if (r == 0x04) { uint8_t v = b->exca[4]; b->exca[4] = 0; b->csc_reads++; return v; }
        uint32_t v = 0;
        for (unsigned i = 0; i < bytes && r + i < sizeof(b->exca); i++) v |= (uint32_t)b->exca[r + i] << (8 * i);
        return v;
    }
    switch (off & ~3u) {
    case CB_SOCKET_EVENT: return b->event;
    case CB_SOCKET_MASK: return b->mask;
    case CB_SOCKET_STATE: case CB_SOCKET_FORCE: return socket_state(b);
    case CB_SOCKET_CONTROL: return b->control;
    case 0x20: return b->power;
    default: return 0;
    }
}
static void socket_write(struct mbridge *b, unsigned off, unsigned bytes, uint32_t v)
{
    if (off >= 0x800) {
        unsigned r = off - 0x800;
        for (unsigned i = 0; i < bytes && r + i < sizeof(b->exca); i++) {
            unsigned reg = r + i;
            uint8_t byte = (uint8_t)(v >> (8 * i));
            if (reg == 0x00 || reg == 0x01) continue;
            if (reg == 0x04) continue;
            b->exca[reg] = byte;
            if (reg == 0x03 || reg == 0x02) track_reset(b);
        }
        return;
    }
    switch (off & ~3u) {
    case CB_SOCKET_EVENT: b->event &= ~v; break;
    case CB_SOCKET_MASK: b->mask = v & 0xf; break;
    case CB_SOCKET_FORCE:
        b->event |= v & 0xf;
        /* CVSTEST: the controller senses the card's key again; the present
         * state keeps the last interrogation's result until a card leaves
         * (round 2: yenta_sock_init forces it at every socket init, resume
         * included, and socket_setup reads the state right after). */
        if ((v & 0x4000) && !b->card) { b->interrogated = false; b->interrogate_at = sim_now_us + 1000; }
        break;
    case CB_SOCKET_CONTROL: b->control = v & 0xff; apply_power(b); break;
    case 0x20: b->power = v; break;
    }
}

/* ------------------------------------------------- the card's memory */
static uint8_t attr_read(struct mcard *c, uint32_t addr)
{
    for (unsigned f = 0; f < c->functions; f++)
        if (addr >= c->function_base[f] && addr < c->function_base[f] + 0x10) {
            switch (addr - c->function_base[f]) {
            case 0: return c->cor[f];
            case 2: return c->ccsr[f];
            case 4: return c->prr[f];
            case 6: return c->scr[f];
            case 8: return c->esr[f];
            default: return 0;
            }
        }
    if (addr & 1) return 0xff;
    addr >>= 1;
    return addr < c->cis_len ? c->cis[addr] : 0xff;
}
static void attr_write(struct mcard *c, uint32_t addr, uint8_t v)
{
    for (unsigned f = 0; f < c->functions; f++)
        switch (addr - c->function_base[f]) {
        case 0: c->cor[f] = v; return;
        case 2: c->ccsr[f] = v; return;
        case 4: c->prr[f] = v; return;
        case 6: c->scr[f] = v; return;
        case 8: c->esr[f] = v; return;
        default: break;
        }
}
/* i82365 memory window m: host [page:start, page:stop] -> card address
 * host + (offset << 12) mod 64 MiB, attribute when the REG bit is set. */
static bool card_memory(struct mbridge *b, uint32_t phys, uint32_t *card, bool *attr)
{
    if (!b->card || b->card->cardbus || !b->card->powered || !(b->exca[0x02] & 0x80)) return false;
    for (unsigned m = 0; m < 5; m++) {
        if (!(b->exca[0x06] & (1u << m))) continue;
        unsigned base = 0x10 + m * 8;
        uint32_t page = (uint32_t)b->exca[0x40 + m] << 24;
        uint32_t start = page | ((uint32_t)(b->exca[base] | (b->exca[base + 1] & 0x0f) << 8) << 12);
        uint32_t stop = page | ((uint32_t)(b->exca[base + 2] | (b->exca[base + 3] & 0x0f) << 8) << 12) | 0xfff;
        if (phys < start || phys > stop) continue;
        uint32_t off = (uint32_t)(b->exca[base + 4] | (b->exca[base + 5] & 0x3f) << 8);
        *attr = (b->exca[base + 5] & 0x40) != 0;
        *card = (phys + (off << 12)) & 0x3ffffff;
        return true;
    }
    return false;
}
static struct mbridge *bridge_of_bar(uint32_t phys)
{
    for (unsigned i = 0; i < nbridges; i++) {
        uint32_t bar = cfg_get(bridges[i].cfg, 0x10, 4) & ~0xfffu;
        if (bar && phys >= bar && phys < bar + 0x1000 && (bridges[i].cfg[4] & 2)) return &bridges[i];
    }
    return 0;
}
void *pcp_ioremap(uint64_t phys, size_t bytes) { (void)bytes; return (void *)(uintptr_t)phys; }
void pcp_iounmap(void *v, size_t bytes) { (void)v; (void)bytes; }
uint32_t pcp_mmio_read(const volatile void *addr, unsigned bytes)
{
    uint32_t phys = (uint32_t)(uintptr_t)addr;
    struct mbridge *b = bridge_of_bar(phys);
    if (b) return socket_read(b, phys & 0xfff, bytes);
    for (unsigned i = 0; i < nbridges; i++) {
        uint32_t card; bool attr;
        if (!card_memory(&bridges[i], phys, &card, &attr)) continue;
        bridges[i].card->accesses++;
        if (!attr) return 0xff;
        uint32_t v = 0;
        for (unsigned k = 0; k < bytes; k++) v |= (uint32_t)attr_read(bridges[i].card, card + k) << (8 * k);
        return v;
    }
    return bytes == 1 ? 0xff : bytes == 2 ? 0xffff : 0xffffffffu;
}
void pcp_mmio_write(volatile void *addr, unsigned bytes, uint32_t v)
{
    uint32_t phys = (uint32_t)(uintptr_t)addr;
    struct mbridge *b = bridge_of_bar(phys);
    if (b) { socket_write(b, phys & 0xfff, bytes, v); return; }
    for (unsigned i = 0; i < nbridges; i++) {
        uint32_t card; bool attr;
        if (!card_memory(&bridges[i], phys, &card, &attr)) continue;
        if (attr) for (unsigned k = 0; k < bytes; k++) attr_write(bridges[i].card, card + k, (uint8_t)(v >> (8 * k)));
        return;
    }
}
/* i82365 I/O windows 0/1: [start, stop] reach the card when enabled; the
 * card decodes the offset from the window's start (its I/O lines). */
static struct mcard *card_port(uint32_t port, unsigned *offset)
{
    for (unsigned i = 0; i < nbridges; i++) {
        struct mbridge *b = &bridges[i];
        if (!b->card || b->card->cardbus || !b->card->powered || !(b->exca[0x02] & 0x80)) continue;
        for (unsigned w = 0; w < 2; w++) {
            if (!(b->exca[0x06] & (0x40u << w))) continue;
            unsigned base = 0x08 + w * 4;
            uint32_t start = b->exca[base] | b->exca[base + 1] << 8, stop = b->exca[base + 2] | b->exca[base + 3] << 8;
            if (port >= start && port <= stop) { *offset = (port - start) & 0xff; return b->card; }
        }
    }
    return 0;
}
uint32_t pcp_port_read(unsigned port, unsigned bytes)
{
    unsigned off;
    struct mcard *c = card_port(port, &off);
    if (c && (c->cor[0] & 0x3f)) return c->io[off];
    return bytes == 1 ? 0xff : bytes == 2 ? 0xffff : 0xffffffffu;
}
void pcp_port_write(unsigned port, unsigned bytes, uint32_t v)
{
    (void)bytes;
    unsigned off;
    struct mcard *c = card_port(port, &off);
    if (!c || !(c->cor[0] & 0x3f)) return;
    c->io_writes++;
    if (off == 7) {                              /* NE2000 ISR: writing 1s acknowledges */
        c->io[7] &= (uint8_t)~v;
        if (!(c->io[7] & 1)) c->ireq = false;
        return;
    }
    c->io[off] = (uint8_t)v;
}

/* ------------------------------------------------- configuration space */
/* A type-0 function: BARs keep their read-only type bits and decode the
 * size; the expansion ROM register exists only with a ROM. */
static void func_cfg_write(uint32_t *cfgw, const uint32_t *bar_size, uint32_t rom_size, unsigned where, unsigned bytes, uint32_t v)
{
    uint8_t *cfg = (uint8_t *)cfgw;
    if (where >= 0x10 && where < 0x28) {
        unsigned bar = (where - 0x10) / 4;
        uint32_t size = bar_size[bar], old = cfgw[4 + bar];
        if (!size || bytes != 4) return;
        uint32_t type = old & (old & 1 ? 3 : 0xf);
        uint32_t mask = ~(size - 1) & (old & 1 ? ~3u : ~0xfu);
        cfgw[4 + bar] = (v & mask) | type;
        return;
    }
    if (where >= 0x30 && where < 0x34) {
        if (rom_size && where == 0x30 && bytes == 4) cfgw[12] = v & (~(rom_size - 1) | 1u);
        return;
    }
    if (where < 4 || (where >= 8 && where < 0x0c) || where == 0x0e || where == 0x3d) return;
    cfg_put(cfg, where, bytes, v);
}
static void card_cfg_write(struct mcard *c, unsigned f, unsigned where, unsigned bytes, uint32_t v)
{
    func_cfg_write(c->fn[f].cfg, c->fn[f].bar_size, c->fn[f].rom_size, where, bytes, v);
}
/* The card's PCI-PCI bridge (PCI-to-PCI Bridge Architecture 1.1, 3.2): bus
 * numbers, 16-bit I/O and 32-bit memory/prefetchable base/limit registers
 * (the low nibble of each is read-only 0), no BARs, no ROM, no upper
 * halves; command, cache line, latency, line and bridge control writable. */
static uint8_t p2p_mask(unsigned reg)
{
    switch (reg) {
    case 0x04: return 0x47; case 0x05: return 0x01;
    case 0x0c: case 0x0d: case 0x18: case 0x19: case 0x1a: case 0x1b: case 0x3c: return 0xff;
    case 0x1c: case 0x1d: return 0xf0;
    case 0x20: case 0x22: case 0x24: case 0x26: return 0xf0;
    case 0x21: case 0x23: case 0x25: case 0x27: return 0xff;
    case 0x3e: return 0xff; case 0x3f: return 0x0f;
    default: return 0;
    }
}
static void p2p_write(struct mcard *c, unsigned where, unsigned bytes, uint32_t v)
{
    for (unsigned i = 0; i < bytes && where + i < 256; i++) {
        uint8_t m = p2p_mask(where + i);
        c->p2p[where + i] = (uint8_t)((c->p2p[where + i] & ~m) | ((v >> (8 * i)) & m));
    }
}
static struct mbridge *bridge_at(unsigned bus, unsigned devfn)
{
    for (unsigned i = 0; i < nbridges; i++) if (bridges[i].bus == bus && bridges[i].devfn == devfn) return &bridges[i];
    return 0;
}
static struct mbridge *bridge_to(unsigned bus)
{
    for (unsigned i = 0; i < nbridges; i++) {
        struct mbridge *b = &bridges[i];
        unsigned pri = b->cfg[0x18], sec = b->cfg[0x19], sub = b->cfg[0x1a];
        if (sec && pri == b->bus && bus >= sec && bus <= sub) return b;
    }
    return 0;
}
uint32_t pcp_config_read(unsigned bus, unsigned devfn, unsigned where, unsigned bytes)
{
    uint32_t none = bytes == 4 ? 0xffffffffu : bytes == 2 ? 0xffff : 0xff;
    struct mbridge *b = bridge_at(bus, devfn);
    if (b) return cfg_get(b->cfg, where, bytes);
    if (p2p.used && bus == 0 && devfn == p2p.devfn) return cfg_get(p2p.cfg, where, bytes);
    if (bus == 0) {
        for (unsigned i = 0; i < sizeof(plain) / sizeof(plain[0]); i++) {
            if (plain[i].devfn != devfn) continue;
            uint8_t c[64] = { 0 };
            cfg_put(c, 0, 4, plain[i].id); cfg_put(c, 8, 4, plain[i].class_rev);
            cfg_put(c, 0x10, 4, plain[i].bar[0]); cfg_put(c, 0x14, 4, plain[i].bar[1]);
            return where < 64 ? cfg_get(c, where, bytes) : 0;
        }
        return none;
    }
    b = bridge_to(bus);
    if (!b) return none;
    struct mcard *c = b->card;
    if (bus != b->cfg[0x19]) {
        /* behind the card's own bridge: type-1 cycles it forwards */
        if (!card_cardbus(b) || !c->bridge || !c->powered || !b->power_good || card_reset(b)) return none;
        unsigned sec = c->p2p[0x19], sub = c->p2p[0x1a];
        if (!sec || bus < sec || bus > sub || bus != sec || devfn || !c->behind.present) return none;
        return cfg_get((const uint8_t *)c->behind.cfg, where, bytes);
    }
    if (PCI_DEVFN_SLOT(devfn)) return none;
    if (!card_cardbus(b) || !c->powered || !b->power_good || card_reset(b)) {
        if (c && c->cardbus) c->early_accesses++;
        return none;
    }
    unsigned f = devfn & 7;
    if (c->bridge) {
        if (f) return none;
        if (!c->first_access_us) c->first_access_us = sim_now_us;
        c->accesses++;
        return cfg_get(c->p2p, where, bytes);
    }
    if (f > 1 || !c->fn[f].present) return none;
    if (!c->first_access_us) c->first_access_us = sim_now_us;
    c->accesses++;
    return cfg_get((const uint8_t *)c->fn[f].cfg, where, bytes);
}
void pcp_config_write(unsigned bus, unsigned devfn, unsigned where, unsigned bytes, uint32_t v)
{
    struct mbridge *b = bridge_at(bus, devfn);
    if (b) {
        uint8_t *c = b->cfg;
        if (where < 4 || (where >= 8 && where < 0x0c) || where == 0x0e || where == 0x3d || (where >= 0x40 && where < 0x44))
            return;
        if (where >= 0x10 && where < 0x14) { cfg_put(c, 0x10, 4, (where == 0x10 && bytes == 4 ? v : 0) & ~0xfffu); return; }
        if (where >= 0x1c && where < 0x2c && bytes == 4) { cfg_put(c, where, 4, v & ~0xfffu); return; }
        if (where >= 0x2c && where < 0x3c && bytes == 4) { cfg_put(c, where, 4, (v & ~3u) | 1); return; }
        if (where == 0x06 && bytes == 2) return;                    /* status: RW1C, nothing latched */
        cfg_put(c, where, bytes, v);
        if (where <= 0x3e && where + bytes > 0x3e) track_reset(b);
        return;
    }
    if (p2p.used && bus == 0 && devfn == p2p.devfn) { cfg_put(p2p.cfg, where, bytes, v); return; }
    if (bus == 0) return;
    b = bridge_to(bus);
    if (!b || !card_cardbus(b) || !b->card->powered || card_reset(b)) return;
    struct mcard *c = b->card;
    if (bus != b->cfg[0x19]) {
        unsigned sec = c->p2p[0x19], sub = c->p2p[0x1a];
        if (c->bridge && sec && bus == sec && bus <= sub && !devfn && c->behind.present)
            func_cfg_write(c->behind.cfg, c->behind.bar_size, c->behind.rom_size, where, bytes, v);
        return;
    }
    if (PCI_DEVFN_SLOT(devfn)) return;
    unsigned f = devfn & 7;
    if (c->bridge) { if (!f) p2p_write(c, where, bytes, v); return; }
    if (f > 1 || !c->fn[f].present) return;
    card_cfg_write(c, f, where, bytes, v);
}

/* ------------------------------------------------------------ interrupts */
struct sim_action { unsigned irq; pcp_irq_fn fn; void *cookie; char owner[32]; bool used, isa, shared; };
static struct sim_action actions[16];
unsigned sim_unhandled[16], sim_handled[16];
unsigned sim_irq_claims;
unsigned sim_isa_handled[16], sim_isa_unhandled[16], sim_isa_edges[16];
static uint16_t pci_lines;                     /* the lines pcp_pci_irq handed out */
static uint16_t holders;                       /* lines system drivers hold */
static uint16_t isa_prev, isa_irr;             /* the 8259A's input levels and IRR */
static uint16_t probe_open, probe_autodetect, probe_waiting;
static unsigned noise_period_ms[16];
static uint64_t noise_next_us[16];
static bool isa_member(unsigned irq)
{
    for (unsigned i = 0; i < 16; i++) if (actions[i].used && actions[i].isa && actions[i].irq == irq) return true;
    return false;
}
unsigned sim_isa_members(unsigned irq)
{
    unsigned n = 0;
    for (unsigned i = 0; i < 16; i++) n += actions[i].used && actions[i].isa && actions[i].irq == irq;
    return n;
}
void sim_isa_holder(unsigned irq, bool held)
{
    if (held && isa_member(irq)) FAIL("holder on a line the port holds");
    if (held) holders |= (uint16_t)(1u << irq); else holders &= (uint16_t)~(1u << irq);
}
void sim_isa_noise(unsigned irq, unsigned period_ms)
{
    noise_period_ms[irq] = period_ms;
    noise_next_us[irq] = sim_now_us + (uint64_t)period_ms * 1000;
}
static uint16_t isa_open(void)
{
    uint16_t open = probe_open | holders;
    for (unsigned i = 0; i < 16; i++) if (actions[i].used && actions[i].isa) open |= (uint16_t)(1u << actions[i].irq);
    return open;
}
uint16_t sim_isa_open(void) { return isa_open() & (uint16_t)~holders; }
uint16_t sim_probe_state(void) { return probe_open | probe_autodetect | probe_waiting; }
/* platform.h: PCI lines are chain lines (shared only); any other line is
 * an ISA line the port holds exclusively, shared among its own members
 * when each asked for sharing; a line a system driver holds is refused. */
int pcp_irq_attach(unsigned irq, pcp_irq_fn fn, void *cookie, const char *owner, bool shared)
{
    if (!irq || irq >= 16) return -22;
    bool isa = !(pci_lines & (1u << irq));
    if (!isa && !shared) return -16;
    if (isa) {
        if (irq == 2 || (holders & (1u << irq))) return -16;
        for (unsigned i = 0; i < 16; i++)
            if (actions[i].used && actions[i].isa && actions[i].irq == irq && (!shared || !actions[i].shared)) return -16;
    }
    for (unsigned i = 0; i < 16; i++) if (!actions[i].used) {
        actions[i] = (struct sim_action){ irq, fn, cookie, "", true, isa, shared };
        snprintf(actions[i].owner, sizeof(actions[i].owner), "%s", owner);
        sim_irq_claims++;
        return 0;
    }
    return -12;
}
void pcp_irq_detach(unsigned irq, void *cookie)
{
    for (unsigned i = 0; i < 16; i++)
        if (actions[i].used && actions[i].irq == irq && actions[i].cookie == cookie) { actions[i].used = false; sim_irq_claims--; return; }
    FAIL("irq detach of a non-member");
}
unsigned pcp_pci_irq(unsigned bus, unsigned devfn)
{
    struct mbridge *b = bridge_at(bus, devfn);
    if (!b) b = bridge_to(bus);
    if (b && b->irq) pci_lines |= (uint16_t)(1u << b->irq);
    return b ? b->irq : 0;
}
/* the autoprobe's per-line states (platform.h) */
uint32_t pcp_irq_probe_lines(void)
{
    uint16_t lines = 0;
    for (unsigned irq = 0; irq < 16; irq++) {
        bool action = irq == 0 || irq == 2 || (holders & (1u << irq));
        for (unsigned i = 0; i < 16; i++) if (actions[i].used && actions[i].irq == irq) action = true;
        if (!action) lines |= (uint16_t)(1u << irq);
    }
    return lines;
}
void pcp_irq_probe_startup(uint32_t lines, bool autodetect)
{
    if (!cur) FAIL("autoprobe outside a thread");
    lines &= pcp_irq_probe_lines();
    if (autodetect) { probe_autodetect |= (uint16_t)lines; probe_waiting |= (uint16_t)lines; }
    probe_open |= (uint16_t)lines;
}
uint32_t pcp_irq_probe_autodetect(void) { return probe_autodetect; }
uint32_t pcp_irq_probe_waiting(void) { return probe_waiting; }
void pcp_irq_probe_shutdown(uint32_t lines)
{
    probe_autodetect &= (uint16_t)~lines; probe_waiting &= (uint16_t)~lines; probe_open &= (uint16_t)~lines;
}
static bool line_level(unsigned irq)
{
    for (unsigned i = 0; i < nbridges; i++) if (bridges[i].irq == irq && inta_level(&bridges[i])) return true;
    return false;
}
static void deliver_isa(void)
{
    uint16_t level = 0;
    for (unsigned i = 0; i < nbridges; i++) level |= bridge_isa(&bridges[i]);
    level &= (uint16_t)~pci_lines;
    uint16_t rising = level & (uint16_t)~isa_prev;
    isa_prev = level;
    for (unsigned irq = 0; irq < 16; irq++) {
        if (rising & (1u << irq)) sim_isa_edges[irq]++;
        if (noise_period_ms[irq] && sim_now_us >= noise_next_us[irq]) {
            rising |= (uint16_t)(1u << irq);
            while (noise_next_us[irq] <= sim_now_us) noise_next_us[irq] += (uint64_t)noise_period_ms[irq] * 1000;
        }
    }
    isa_irr |= rising;
    uint16_t open = isa_open();
    for (unsigned irq = 1; irq < 16; irq++) {
        uint16_t bit = (uint16_t)(1u << irq);
        if (!(isa_irr & bit) || !(open & bit)) continue;
        isa_irr &= (uint16_t)~bit;
        if (holders & bit) continue;                 /* the system driver's own interrupt */
        if (isa_member(irq)) {
            bool any = false;
            if_flag = 0;
            for (unsigned i = 0; i < 16; i++)
                if (actions[i].used && actions[i].isa && actions[i].irq == irq && actions[i].fn(irq, actions[i].cookie)) any = true;
            if_flag = 0x200;
            if (any) sim_isa_handled[irq]++; else sim_isa_unhandled[irq]++;
        } else if (probe_open & bit) {
            /* handle_level_irq without an action: WAITING cleared, masked */
            probe_waiting &= (uint16_t)~bit;
            probe_open &= (uint16_t)~bit;
        }
    }
}
static void deliver(void)
{
    if (!(if_flag & 0x200)) return;
    for (unsigned irq = 1; irq < 16; irq++) {
        for (unsigned pass = 0; pass < 4 && line_level(irq); pass++) {
            bool any = false, member = false;
            if_flag = 0;
            for (unsigned i = 0; i < 16; i++) {
                if (!actions[i].used || actions[i].isa || actions[i].irq != irq) continue;
                member = true;
                if (actions[i].fn(irq, actions[i].cookie)) any = true;
            }
            if_flag = 0x200;
            if (!member) break;                 /* nobody listens: the line stays masked */
            if (any) sim_handled[irq]++; else { sim_unhandled[irq]++; break; }
        }
        for (unsigned i = 0; i < nbridges; i++) if (bridges[i].irq == irq && line_level(irq)) bridges[i].inta_asserts++;
    }
    deliver_isa();
}
/* A busy wait with IF set takes interrupts, as on the CPU. */
void pcp_udelay(unsigned us)
{
    sim_now_us += us;
    for (unsigned i = 0; i < nbridges; i++) bridge_tick(&bridges[i]);
    deliver();
}

/* ------------------------------------------------------- the space */
struct claim { unsigned type; uint32_t start, end; bool other; char owner[32]; };
static struct claim claims[64];
unsigned sim_claims(void) { unsigned n = 0; for (unsigned i = 0; i < 64; i++) n += claims[i].type && !claims[i].other; return n; }
unsigned sim_claims_of(unsigned type) { unsigned n = 0; for (unsigned i = 0; i < 64; i++) n += claims[i].type == type && !claims[i].other; return n; }
/* [start, end] lies inside one claim (a socket's I/O window grows for a
 * card's second function: rsrc_nonstatic "Try to extend top of window"). */
bool sim_claimed(unsigned type, uint32_t start, uint32_t end)
{
    for (unsigned i = 0; i < 64; i++) if (claims[i].type == type && claims[i].start <= start && end <= claims[i].end) return true;
    return false;
}
void sim_other_claim(unsigned type, uint32_t start, uint32_t end)
{
    for (unsigned i = 0; i < 64; i++) if (!claims[i].type) { claims[i] = (struct claim){ type, start, end, true, "other" }; return; }
}
static const struct { unsigned type; uint32_t start, end; } system_space[] = {
    { PCP_SPACE_MEM, 0x00000000, 0x0009ffff },       /* RAM below 640 KiB */
    { PCP_SPACE_MEM, 0x000a0000, 0x000cffff },       /* VGA, video ROM */
    { PCP_SPACE_MEM, 0x000e0000, 0x000fffff },       /* system ROM */
    { PCP_SPACE_MEM, 0x00100000, 0x0fffffff },       /* RAM: 256 MiB */
    { PCP_SPACE_MEM, 0xfec00000, 0xffffffff },       /* APIC, ROM */
    { PCP_SPACE_MEM, 0xe0000000, 0xe00000ff },       /* the NIC's memory BAR */
    { PCP_SPACE_IO, 0x0000, 0x00ff },
    { PCP_SPACE_IO, 0x01f0, 0x01f7 }, { PCP_SPACE_IO, 0x02f8, 0x02ff }, { PCP_SPACE_IO, 0x0378, 0x037f },
    { PCP_SPACE_IO, 0x03c0, 0x03df }, { PCP_SPACE_IO, 0x03f6, 0x03f6 }, { PCP_SPACE_IO, 0x03f8, 0x03ff },
    { PCP_SPACE_IO, 0x0cf8, 0x0cff },
    { PCP_SPACE_IO, 0x1000, 0x10ff },                /* the NIC's I/O BAR */
};
bool pcp_space_busy(unsigned type, uint64_t start, uint64_t end, uint64_t *next)
{
    for (unsigned i = 0; i < sizeof(system_space) / sizeof(system_space[0]); i++)
        if (system_space[i].type == type && start <= system_space[i].end && system_space[i].start <= end) {
            *next = (uint64_t)system_space[i].end + 1; return true;
        }
    for (unsigned i = 0; i < 64; i++)
        if (claims[i].type == type && claims[i].other && start <= claims[i].end && claims[i].start <= end) {
            *next = (uint64_t)claims[i].end + 1; return true;
        }
    if (p2p.used && type == PCP_SPACE_MEM) {
        /* the functions behind the PCI-PCI bridge: one device at the window's base */
        uint32_t base = (uint32_t)cfg_get(p2p.cfg, 0x20, 2) << 16;
        if (start <= base + 0xfff && base <= end) { *next = (uint64_t)base + 0x1000; return true; }
    }
    return false;
}
int pcp_space_claim(unsigned type, uint64_t start, uint64_t end, const char *owner)
{
    for (unsigned i = 0; i < 64; i++)
        if (claims[i].type == type && start <= claims[i].end && claims[i].start <= end) return -16;
    for (unsigned i = 0; i < 64; i++) if (!claims[i].type) {
        claims[i] = (struct claim){ type, (uint32_t)start, (uint32_t)end, false, "" };
        snprintf(claims[i].owner, sizeof(claims[i].owner), "%s", owner);
        return (int)i;
    }
    return -12;
}
bool pcp_space_lease(int h,int *claim,uint32_t *generation)
{
    if(h<0 || h>=64 || !claims[h].type || !claim || !generation) return false;
    *claim=h;*generation=1;return true;
}
void pcp_space_release(int h)
{
    if (h < 0 || h >= 64 || !claims[h].type || claims[h].other) FAIL("release of handle %d", h);
    claims[h].type = 0;
}
uint64_t pcp_min_mem(void) { return 0x10000000; }
bool sim_memory_manual;
uint32_t sim_memory_start, sim_memory_end;
bool pcp_memory_window(uint32_t *start, uint32_t *end)
{
    if (!sim_memory_manual) return false;
    *start = sim_memory_start; *end = sim_memory_end;
    return true;
}

/* ------------------------------------------------------- 16-bit UARTs */
/* platform.h pcp_serial_*: the COM driver of the system. The lease must be
 * a live claim of the port that holds the UART's eight ports. */
struct sim_uart sim_uarts[8];
int pcp_serial_add(unsigned iobase, unsigned irq, bool pci, unsigned clock, int lease)
{
    if (lease < 0 || lease >= 64 || !claims[lease].type || claims[lease].other || claims[lease].type != PCP_SPACE_IO ||
        iobase < claims[lease].start || iobase + 7 > claims[lease].end) FAIL("UART 0x%x without its lease %d", iobase, lease);
    for (unsigned i = 0; i < 8; i++) if (!sim_uarts[i].active) {
        sim_uarts[i] = (struct sim_uart){ iobase, irq, clock, lease, pci, true, false, 0 };
        return (int)i;
    }
    return -28;
}
void pcp_serial_remove(int line)
{
    if (line < 0 || line >= 8 || !sim_uarts[line].active) FAIL("remove of COM line %d", line);
    sim_uarts[line].active = false;
}
void pcp_serial_suspend(int line) { if (line >= 0 && line < 8) sim_uarts[line].suspended = true; }
void pcp_serial_resume(int line) { if (line >= 0 && line < 8) { sim_uarts[line].suspended = false; sim_uarts[line].resumes++; } }

/* ------------------------------------------------------ the ATA layer */
struct sim_ata sim_ata;
static uint16_t sim_ata_ids[2][256];
static void ata_words(uint16_t *w, unsigned n, const char *s)
{
    for (unsigned i = 0; i < n; i++) {
        char hi = s[0] ? *s++ : ' ', lo = s[0] ? *s++ : ' ';
        w[i] = (uint16_t)((uint8_t)hi << 8 | (uint8_t)lo);
    }
}
void *pcp_ata_add(unsigned cmd, unsigned ctl, unsigned irq, bool bits8, struct pcp_ata_unit units[2], int *error)
{
    if (sim_ata.active) FAIL("ATA channel added twice");
    sim_ata.adds++; sim_ata.cmd = cmd; sim_ata.ctl = ctl; sim_ata.irq = irq; sim_ata.bits8 = bits8;
    *error = 0;
    memset(sim_ata_ids, 0, sizeof(sim_ata_ids));
    ata_words(sim_ata_ids[0] + 10, 10, "X0123456789"); ata_words(sim_ata_ids[0] + 23, 4, "Vdd 1.00");
    ata_words(sim_ata_ids[0] + 27, 20, "SanDisk SDCFB-64");
    memcpy(sim_ata_ids[1], sim_ata_ids[0], sizeof(sim_ata_ids[1]));
    if (!sim_ata.ghost) ata_words(sim_ata_ids[1] + 10, 10, "X9876543210");
    for (unsigned u = 0; u < 2; u++) {
        units[u].present = !u || sim_ata.two_units || sim_ata.ghost; units[u].atapi = false;
        memcpy(units[u].id, sim_ata_ids[u], sizeof(units[u].id));
    }
    sim_ata.active = true;
    return &sim_ata;
}
int pcp_ata_start(void *channel, const bool keep[2])
{
    if (channel != &sim_ata || !sim_ata.active) FAIL("ATA start without its channel");
    sim_ata.starts++; sim_ata.keep[0] = keep[0]; sim_ata.keep[1] = keep[1];
    return 0;
}
int pcp_ata_prepare_stop(void *const *channels, unsigned count)
{
    if (count != 1 || channels[0] != &sim_ata || !sim_ata.active) FAIL("ATA preflight without its channel");
    return sim_ata.stop_error;
}
void pcp_ata_remove(void *channel, bool surprise)
{
    if (channel != &sim_ata || !sim_ata.active) FAIL("ATA removal without its channel");
    sim_ata.removes++; sim_ata.surprise = surprise; sim_ata.active = false;
}
int pcp_ata_suspend(void *channel)
{
    if (channel != &sim_ata) FAIL("ATA suspend without its channel");
    sim_ata.suspends++; sim_ata.powered_at_suspend = sim_ata.card && sim_ata.card->powered;
    return 0;
}
int pcp_ata_resume(void *channel)
{
    if (channel != &sim_ata) FAIL("ATA resume without its channel");
    sim_ata.resumes++; sim_ata.powered_at_resume = sim_ata.card && sim_ata.card->powered;
    sim_ata.cor_at_resume = sim_ata.card ? sim_ata.card->cor[0] : 0;
    return sim_ata.resume_error;
}

/* ------------------------------------------------------- hotplug hooks */
struct sim_pci_event sim_pci_events[32];
unsigned sim_pci_event_count;
unsigned sim_pci_retired[8][2], sim_retired_count;
unsigned sim_driver_stops;
unsigned sim_inventory_changes;
void pcp_inventory_changed(void) { sim_inventory_changes++; }
bool sim_stop_powered;
const char *sim_bound_driver;
struct pci_dev;
void tprobe_pci(struct pci_dev *d, unsigned *bus, unsigned *devfn, unsigned *vendor, unsigned *device, unsigned *irq,
                unsigned *class_code);
/* A network function gets the system's NIC driver ("sim-nic"); a bridge
 * gets none. */
static unsigned bound_bus, bound_devfn;
void pcp_pci_added(struct pci_dev *d)
{
    struct sim_pci_event *e = &sim_pci_events[sim_pci_event_count++ % 32];
    tprobe_pci(d, &e->bus, &e->devfn, &e->vendor, &e->device, &e->irq, &e->class_code);
    e->added = true; e->at_us = sim_now_us;
    if ((e->class_code >> 16) == 0x02) { sim_bound_driver = "sim-nic"; bound_bus = e->bus; bound_devfn = e->devfn; }
}
void pcp_pci_removing(struct pci_dev *d)
{
    struct sim_pci_event *e = &sim_pci_events[sim_pci_event_count++ % 32];
    tprobe_pci(d, &e->bus, &e->devfn, &e->vendor, &e->device, &e->irq, &e->class_code);
    e->added = false; e->at_us = sim_now_us;
    sim_stop_powered = false;
    for (unsigned i = 0; i < nbridges; i++) {
        struct mbridge *b = &bridges[i];
        if (b->card && b->cfg[0x19] <= e->bus && e->bus <= b->cfg[0x1a])
            sim_stop_powered = b->card->powered;
    }
    if (sim_bound_driver && e->bus == bound_bus && e->devfn == bound_devfn) { sim_driver_stops++; sim_bound_driver = 0; }
}
const char *pcp_pci_driver_name(struct pci_dev *d)
{
    unsigned bus, devfn, vendor, device, irq, class_code;
    tprobe_pci(d, &bus, &devfn, &vendor, &device, &irq, &class_code);
    return sim_bound_driver && bus == bound_bus && devfn == bound_devfn ? sim_bound_driver : 0;
}
void pcp_pci_bus_retired(unsigned secondary, unsigned subordinate)
{
    if (sim_retired_count < 8) { sim_pci_retired[sim_retired_count][0] = secondary; sim_pci_retired[sim_retired_count++][1] = subordinate; }
}
void pcp_card_added(struct pcmcia_device *p) { (void)p; }
void pcp_card_removed(struct pcmcia_device *p) { (void)p; }
unsigned sim_cardbus_bridges;
void pcp_cardbus_bridge(unsigned bus, unsigned devfn, unsigned sec, unsigned sub) { (void)bus; (void)devfn; (void)sec; (void)sub; sim_cardbus_bridges++; }

/* --------------------------------------------------------- the scheduler */
static uint64_t next_event(void)
{
    uint64_t n = UINT64_MAX;
    for (unsigned i = 0; i < THREADS; i++) {
        struct sim_thread *t = threads[i];
        if (t && (t->state == T_SLEEP || t->state == T_WAIT) && t->deadline_us < n) n = t->deadline_us;
    }
    for (unsigned i = 0; i < TIMERS; i++) if (timers[i] && timers[i]->armed && timer_at(timers[i]) < n) n = timer_at(timers[i]);
    for (unsigned i = 0; i < nbridges; i++) { uint64_t b = bridge_next(&bridges[i]); if (b < n) n = b; }
    return n;
}
static void run_timers(void)
{
    for (unsigned i = 0; i < TIMERS; i++) {
        struct pcp_timer *t = timers[i];
        if (!t || !t->armed || timer_at(t) > sim_now_us) continue;
        t->armed = false;
        if_flag = 0;
        t->fn(t->arg);
        if_flag = 0x200;
    }
}
static bool runnable(struct sim_thread *t)
{
    if (!t) return false;
    if (t->state == T_RUN) return true;
    if (t->state == T_SLEEP) return sim_now_us >= t->deadline_us;
    if (t->state == T_WAIT) return t->cond(t->arg) || sim_now_us >= t->deadline_us;
    return false;
}
static void body_entry(void *arg) { void (*body)(void) = (void (*)(void))(uintptr_t)arg; body(); body_done = true; }
void sim_run(void (*body)(void))
{
    extern bool pcl_debug;
    verbose = getenv("PCMCIA_SIM_VERBOSE") != NULL;
    pcl_debug = getenv("PCMCIA_DEBUG") != NULL;
    pcp_thread_start("test", body_entry, (void *)(uintptr_t)body);
    unsigned rr = 0;
    uint64_t steps = 0;
    while (!body_done) {
        if (++steps > 50000000ull) FAIL("scheduler step limit");
        for (unsigned i = 0; i < nbridges; i++) bridge_tick(&bridges[i]);
        deliver();
        run_timers();
        struct sim_thread *t = 0;
        for (unsigned k = 0; k < THREADS; k++) {
            unsigned i = (rr + k) % THREADS;
            if (runnable(threads[i])) { t = threads[i]; rr = i + 1; break; }
        }
        if (t) {
            t->state = T_RUN;
            cur = t;
            swapcontext(&sched_ctx, &t->ctx);
            cur = 0;
            if (t->state == T_DONE) {
                for (unsigned i = 0; i < THREADS; i++) if (threads[i] == t) threads[i] = 0;
                free(t->stack); free(t);
            }
            continue;
        }
        uint64_t n = next_event();
        if (n == UINT64_MAX) FAIL("deadlock: every thread waits without a deadline");
        if (n > sim_now_us + 600ull * 1000 * 1000) FAIL("nothing happens for ten minutes of virtual time");
        if (n > sim_now_us) sim_now_us = n;
    }
}
