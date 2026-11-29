/* Per-VM Sound Blaster 16: DSP 4.05 command matrix (2.00-4.xx commands),
 * CT1745 mixer with IRQ/DMA setup and interrupt status, DMA playback on the
 * VM audio timeline and the bounded PCM segment queue F4 consumes.
 * Creative "Sound Blaster Series Hardware Programming Guide" chapters 2-4 and
 * 6 (reset, 2xEh/2xFh acknowledgement, 82h, 80h/81h, commands); DOSBox
 * Staging soundblaster.cpp for undocumented details (behaviour only, no code).
 * Block-boundary rule, IF independence and lateness: f4-audio-media-contract.md
 * "DOS VM audio path". No physical audio or DMA. Research and decisions:
 * docs/design/f3-acceptance.md, section f3-05, and
 * docs/validation/f3-40-sb16-irq.md. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/abi.h>
#include <ciuki/audio_vm.h>
#include <ciuki/timing.h>
#include "dosvm_internal.h"
#include "../audio/vm_control.h"
#pragma weak audio_vm_quiesce
extern void audio_vm_diagnostic(struct dosvm_key, struct audio_vm_diagnostic *) __attribute__((weak));

#define PCM_PER_PAGE (PAGE_SIZE / 4u)
#define SB_IS16(x) ((x)->format & DOSVM_FORMAT_16BIT)
static const char sb_copyright[] = "COPYRIGHT (C) CREATIVE TECHNOLOGY LTD, 1992.";

/* Bounded, timestamped evidence: emission can follow the port transaction
 * by seconds. No formatting or I/O in the device/IRQ/park paths. */
static void audio_lifetime_record(struct dosvm *v, unsigned kind)
{
    if (v->audio.diag.used[kind] >= ((g_boot.flags & CBI_F_VERBOSE) ? 4u : 1u)) return;
    const struct dosvm_sb16 *s=&v->audio.sb;
    unsigned channel=s->x.channel;
    const struct dosvm_dma_channel *d=&v->audio.dma.ch[channel];
    uint32_t state=s->x.active | (uint32_t)s->x.paused<<1 | (uint32_t)s->causes<<8 |
        channel<<16 | (uint32_t)d->masked<<24;
    dosvm_audio_record(v,kind,(uint32_t)g_ticks,state,(uint32_t)d->address<<16 | d->count);
}

/* ---- PCM segment queue (consumer side copies under irq_save) ---- */
static int16_t *sb_pcm_slot(struct dosvm_audio_queue *q, unsigned index)
{
    index %= DOSVM_PCM_FRAMES;
    return q->pcm[index / PCM_PER_PAGE] + (index % PCM_PER_PAGE) * 2u;
}
static struct dosvm_audio_block *sb_open_segment(struct dosvm_audio_queue *q)
{ return q->open ? &q->seg[(q->seg_head + q->seg_count - 1) % DOSVM_SEGMENTS] : 0; }
static void sb_close_segment(struct dosvm *v, uint16_t flags, uint8_t cause)
{
    struct dosvm_audio_queue *q = &v->audio.q;
    struct dosvm_audio_block *b = sb_open_segment(q);
    if (!b) return;
    b->flags |= flags; b->cause = cause; b->closed = true;
    q->open = false;
}

/* Completion time of unit k (1-based) of the current advance run. */
struct sb_run { uint64_t pos; uint32_t phase, k; };
static uint64_t sb_unit_time(const struct dosvm_sb_transfer *x, const struct sb_run *r)
{
    uint64_t need = (uint64_t)r->k * x->threshold;
    return r->pos + (need > r->phase ? (need - r->phase + x->rate - 1) / x->rate : 0);
}

static void sb_push(struct dosvm *v, int16_t left, int16_t right, const struct sb_run *r)
{
    struct dosvm_audio_queue *q = &v->audio.q;
    struct dosvm_sb16 *s = &v->audio.sb;
    q->frames++;
    if (!q->consumer) { q->discarded_frames++; return; }
    struct dosvm_audio_block *b = sb_open_segment(q);
    if (!b) {
        if (q->seg_count == DOSVM_SEGMENTS) { q->overrun_frames++; return; }
        b = &q->seg[(q->seg_head + q->seg_count++) % DOSVM_SEGMENTS];
        *b = (struct dosvm_audio_block){ .start = sb_unit_time(&s->x, r), .generation = v->info.key.generation,
            .sequence = s->sequence, .rate = s->x.rate, .format = s->x.format };
        if (s->x.kind == DOSVM_SB_SILENCE) b->flags |= DOSVM_BLOCK_SILENCE;
        if (s->x.late) b->flags |= DOSVM_BLOCK_LATE;
        if (s->x.stale) b->flags |= DOSVM_BLOCK_STALE;
        q->open = true;
    }
    if (q->pcm_count == DOSVM_PCM_FRAMES) { q->overrun_frames++; b->flags |= DOSVM_BLOCK_OVERRUN; return; }
    int16_t *p = sb_pcm_slot(q, q->pcm_head + q->pcm_count++);
    p[0] = left; p[1] = right;
    b->frames++;
}

static void sb_advance(struct dosvm *);

/* Snapshot on device/timer paths, never print here. State traffic has its
 * own bounded queue so block IRQs cannot displace discovery records. */
void dosvm_sb_record_state(struct dosvm *v, unsigned reason, uint16_t port)
{
    if (!(g_boot.flags & CBI_F_VERBOSE)) return;
    uint32_t f = irq_save();
    const struct dosvm_sb16 *s = &v->audio.sb;
    const struct dosvm_dma *d = &v->audio.dma;
    const struct dosvm_sb_transfer *x = &s->x;
    const struct dosvm_dma_channel *ch = &d->ch[x->channel];
    unsigned state = !x->active ? (s->last_error ? DOSVM_SB_ERROR : DOSVM_SB_IDLE) :
        x->paused ? DOSVM_SB_PAUSED : x->waiting ? DOSVM_SB_IRQ_WAIT :
        x->kind != DOSVM_SB_SILENCE && (ch->masked || (d->command[x->channel >> 2] & 4) ||
        (ch->mode >> 6) == 3) ? DOSVM_SB_DMA_WAIT : DOSVM_SB_RUNNING;
    if (state != v->audio.diag.sb_state || reason == DOSVM_SB_START ||
        reason == DOSVM_SB_RESET || reason == DOSVM_SB_QUEUED) {
        v->audio.diag.sb_state = (uint8_t)state;
        if (v->audio.diag.state_count == ARRAY_SIZE(v->audio.diag.state_event)) v->audio.diag.dropped++;
        else {
            unsigned at = (v->audio.diag.state_head + v->audio.diag.state_count++) % ARRAY_SIZE(v->audio.diag.state_event);
            v->audio.diag.state_event[at].a = state | (reason << 8) | ((uint32_t)s->command << 16);
            v->audio.diag.state_event[at].b = x->channel | ((uint32_t)ch->mode << 8) |
                ((uint32_t)ch->masked << 16) | ((uint32_t)x->format << 24);
            v->audio.diag.state_event[at].c = x->rate | ((uint32_t)port << 16);
        }
    }
    irq_restore(f);
}

/* ---- interrupt line: 82h causes ORed onto the selected IRQ ----
 * fx-dukeirq: the line is a level output. It rises with the first cause
 * and falls when the last cause is acknowledged (2xEh/2xFh), on a DSP
 * reset, or moves when mixer 80h selects another IRQ. A fall before INTA
 * withdraws the request (dosvm_irq_line): an ISR must never be entered
 * for a cause mixer 82h no longer reports, or a chaining ISR (Creative
 * guide 2-5; Apogee BLASTER.C) hands the interrupt to its predecessor.
 * Research: docs/validation/fx-dukeirq.md. */
static void sb_line(struct dosvm *v, bool high)
{ dosvm_irq_line(v, v->audio.sb.irq, DOSVM_IRQ_SB, high); }
static void sb_cause(struct dosvm *v, uint8_t cause, uint64_t at)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    bool high = s->causes & 3;
    if (!(s->causes & cause)) s->cause_at[cause == 2] = at;
    s->causes |= cause;
    /* The 8259A latches the rising edge; a line already high adds none. */
    if (!high) {
        s->irq_tick = g_ticks; s->irq_reported = false;
        s->irq_at = at; s->irq_tsc = dosvm_perf_clock();
        s->irq_backlog_us = (v->audio.clock - at) * 1000000u / DOSVM_AUDIO_HZ;
        s->irq_entry_pending = true; s->irq_entry_ready = false;
        v->sb_irq_dispatch_pending = true;
        s->irq_edges++; sb_line(v, true);
        audio_lifetime_record(v,DOSVM_AUDIO_FIRST_IRQ);
        g_need_resched = true; /* wake-to-dispatch includes a running clock task */
    }
}
void dosvm_audio_irq_enter(struct dosvm *v, unsigned irq)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    if (irq != s->irq || !s->irq_entry_pending) return;
    audio_lifetime_record(v,DOSVM_AUDIO_IRQ_ENTER);
    uint64_t us = g_tsc_per_ms ?
        (dosvm_perf_clock() - s->irq_tsc) * 1000u / g_tsc_per_ms + s->irq_backlog_us :
        (v->audio.clock - s->irq_at) * 1000000u / DOSVM_AUDIO_HZ;
    uint32_t latency = us > UINT32_MAX ? UINT32_MAX : (uint32_t)us;
    s->irq_entry_pending = s->irq_entry_ready = false;
    v->sb_irq_dispatch_pending = false;
    s->cadence.irq_entries++;
    unsigned bin = latency < 1000u ? 0 : latency < 5000u ? 1 : latency < 20000u ? 2 : 3;
    v->irq_delivery.hist[bin]++;
    if (latency > 2000u) v->irq_delivery.over_2ms++;
    v->audio.cadence_irq_entries++;
    if (latency > v->audio.cadence_irq_latency_max_us) v->audio.cadence_irq_latency_max_us = latency;
    if (v->audio.title_interval && latency > v->audio.title_irq_latency_max_us)
        v->audio.title_irq_latency_max_us = latency;
    s->cadence.irq_latency_sum_us += latency;
    if (latency > s->cadence.irq_latency_max_us) s->cadence.irq_latency_max_us = latency;
}
static void sb_ack(struct dosvm *v, uint8_t bit)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    if (s->causes & bit) {
        s->causes &= ~bit;
        s->services++;
        if (s->unserviced >= 2) { s->cadence.late_acks++; v->audio.cadence_late_acks++; }
        s->unserviced = 0;
        uint64_t age = v->audio.clock - s->cause_at[bit == 2];
        uint32_t latency = age > UINT32_MAX ? UINT32_MAX : (uint32_t)age;
        if (latency > s->max_service) s->max_service = latency;
        if (latency > s->cadence.ack_max_frames) s->cadence.ack_max_frames = latency;
    }
    if (!(s->causes & 3)) {
        s->irq_entry_pending = s->irq_entry_ready = false;
        v->sb_irq_dispatch_pending = false;
        sb_line(v, false);
    }
    /* Status acknowledges the line only. It cannot clock DMA or PCM. */
    if (s->x.waiting && bit == (SB_IS16(&s->x) ? 2 : 1)) {
        s->x.waiting = !!(s->causes & bit);
        dosvm_sb_record_state(v, DOSVM_SB_IRQ_ACK, s->base + (bit == 1 ? 0xE : 0xF));
    }
}

static void sb_stop(struct dosvm *v, uint16_t flags, unsigned reason)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    sb_close_segment(v, flags, 0);
    s->x.active = s->x.waiting = s->x.highspeed = false;
    s->adpcm_left = 0;
    s->next_valid = false;
    dosvm_sb_record_state(v, reason, 0);
}

static struct dosvm_sb_transfer sb_spec(struct dosvm_sb16 *s, uint8_t kind, bool bits16, bool is_signed,
                                        bool stereo, bool auto_init, uint32_t units, uint8_t samples)
{
    struct dosvm_sb_transfer t = {0};
    uint32_t rate = s->rate_from_tc && stereo ? s->rate / 2u : s->rate;
    if (rate > DOSVM_SB_RATE_MAX) rate = DOSVM_SB_RATE_MAX;
    if (!rate) rate = 1;
    t.kind = kind; t.auto_init = auto_init; t.units = units ? units : 1; t.rate = rate;
    t.samples = samples ? samples : 1;
    t.format = (uint8_t)((bits16 ? DOSVM_FORMAT_16BIT : 0) | (is_signed ? DOSVM_FORMAT_SIGNED : 0) |
                         (stereo ? DOSVM_FORMAT_STEREO : 0));
    t.channel = bits16 ? s->dma16 : s->dma8; /* dma16 == dma8: 16-bit data on the 8-bit channel */
    /* Timeline phase per decoded sample (two per stereo frame). ADPCM's
     * block and DMA counters still count packed bytes. */
    t.threshold = DOSVM_AUDIO_HZ / (stereo ? 2u : 1u);
    return t;
}

static void sb_begin(struct dosvm *v, const struct dosvm_sb_transfer *t)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    bool highspeed = s->x.highspeed;
    s->x = *t;
    s->x.active = true; s->x.left = t->units; s->x.highspeed = highspeed;
    if (!v->audio.diag.next_cadence) v->audio.diag.next_cadence = g_ticks + 5000;
    s->half_valid = s->carry_valid = false;
    s->adpcm_left = 0;
    s->last_error = DOSVM_AUDIO_OK;
    s->sequence++;
    dosvm_audio_record(v, DOSVM_AUDIO_PLAY, t->channel, t->rate, t->units);
    dosvm_sb_record_state(v, DOSVM_SB_START, s->base + 0xC);
}
static void sb_start(struct dosvm *v, struct dosvm_sb_transfer t, bool highspeed)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    /* Creative guide 3-6 defers switching auto-init to SINGLE-CYCLE until
     * the block boundary. A fresh auto-init command starts a new transfer:
     * deferring it behind D0h-paused playback would wait forever. */
    if (s->x.active && s->x.auto_init && !t.auto_init && !s->x.exit_pending && !s->x.highspeed) {
        s->next = t; s->next.highspeed = highspeed; s->next_valid = true;
        dosvm_sb_record_state(v, DOSVM_SB_QUEUED, s->base + 0xC);
        return;
    }
    if (s->x.active) { sb_stop(v, DOSVM_BLOCK_ABORTED, DOSVM_SB_REPLACE); s->restarts++; }
    s->x.highspeed = highspeed;
    sb_begin(v, &t);
    s->pos = v->audio.clock; s->phase = 0;
}

static void sb_boundary(struct dosvm *v)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    struct dosvm_sb_transfer *x = &s->x;
    uint8_t cause = SB_IS16(x) ? 2 : 1;
    s->boundaries++;
    s->cadence.blocks++;
    bool merged = s->causes & 3;
    if (merged) { s->irq_merged++; s->cadence.merged++; s->late++; }
    if (x->kind == DOSVM_SB_ADPCM) s->adpcm_blocks++;
    sb_close_segment(v, DOSVM_BLOCK_COMPLETE, cause);
    sb_cause(v, cause, s->pos);
    s->unserviced++;
    if (s->next_valid) {
        struct dosvm_sb_transfer t = s->next;
        s->next_valid = false;
        x->highspeed = t.highspeed;
        sb_begin(v, &t);
    } else if (x->auto_init && !x->exit_pending) {
        x->left = x->units; s->sequence++;
    } else {
        x->active = x->highspeed = false;
        dosvm_sb_record_state(v, DOSVM_SB_COMPLETE, 0);
        return;
    }
    /* Auto-init immediately continues on the timer. Waiting describes the
     * latched IRQ, never a DMA/consumer gate. Unrefilled DMA halves replay. */
    x->waiting = true; x->late = merged;
    x->stale = s->unserviced >= 2;
    if (x->stale) s->stale_blocks++;
    dosvm_sb_record_state(v, DOSVM_SB_COMPLETE, 0);
}

static int16_t sb_decode(const struct dosvm_sb_transfer *x, const uint8_t *p)
{
    if (SB_IS16(x)) {
        uint16_t w = (uint16_t)(p[0] | (p[1] << 8));
        return (int16_t)((x->format & DOSVM_FORMAT_SIGNED) ? w : (uint16_t)(w ^ 0x8000u));
    }
    return (int16_t)((x->format & DOSVM_FORMAT_SIGNED) ? (int8_t)p[0] * 256 : ((int)p[0] - 128) * 256);
}
static void sb_unit(struct dosvm *v, int16_t sample, struct sb_run *r)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    r->k++;
    if (!(s->x.format & DOSVM_FORMAT_STEREO)) { sb_push(v, sample, sample, r); return; }
    if (!s->half_valid) { s->half = sample; s->half_valid = true; return; }
    s->half_valid = false;
    sb_push(v, s->half, sample, r);
}

/* Creative's original DSP algorithm, including the short third 2.6-bit
 * code (sign plus ONE magnitude bit). Research and firmware references:
 * docs/validation/fx-acc18.md. Predictor state belongs to the DSP, so a
 * no-reference command and auto-init continuation keep it across blocks. */
static int16_t sb_adpcm_code(struct dosvm_sb16 *s, unsigned code, unsigned bits)
{
    unsigned sign = 1u << (bits - 1), magnitude = code & (sign - 1);
    unsigned step = s->adpcm_step ? s->adpcm_step : 1, delta;
    if (bits == 2) {
        delta = magnitude ? step + step / 2 : step / 2;
        step = magnitude ? (step < 32 ? step * 2 : step) : (step > 1 ? step / 2 : 1);
    } else {
        delta = magnitude * step + step / 2;
        if (!magnitude) step = step > 1 ? step / 2 : 1;
        else if (magnitude >= (bits == 4 ? 5u : 3u)) {
            unsigned limit = bits == 4 ? 8 : 16;
            if (step < limit) step *= 2;
        }
    }
    int sample = s->adpcm_sample + ((code & sign) ? -(int)delta : (int)delta);
    s->adpcm_sample = (uint8_t)(sample < 0 ? 0 : sample > 255 ? 255 : sample);
    s->adpcm_step = (uint8_t)step;
    return (int16_t)(((int)s->adpcm_sample - 128) * 256);
}
/* One code per sample deadline, like the DSP timer vectors' retained r6/r3.
 * Pausing must preserve the packed byte, count and adaptation, without
 * fetching DMA again or moving any sample timestamp into the pause. */
static int sb_adpcm_consume(struct dosvm *v, unsigned n, struct sb_run *r)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    struct dosvm_sb_transfer *x = &s->x;
    for (unsigned done = 0; done < n; done++) {
        if (!s->adpcm_left) {
            bool tc;
            int got = dosvm_dma_read(v, x->channel, &s->adpcm_byte, 1, &tc);
            if (tc) dosvm_sb_record_state(v, DOSVM_SB_DMA_TC, 0);
            if (got < 0) return got;
            if (!got) return (int)done;
            s->units++;
            s->adpcm_left = x->reference ? 1 : x->samples;
        }
        uint8_t byte = s->adpcm_byte;
        int16_t sample;
        if (x->reference) {
            s->adpcm_sample = byte; s->adpcm_step = 1;
            sample = ((int)byte - 128) * 256;
            x->reference = false;
        } else if (x->samples == 3) {
            unsigned code = s->adpcm_left == 3 ? byte >> 5 : s->adpcm_left == 2 ?
                (byte >> 2) & 7 : ((byte & 2) << 1) | (byte & 1);
            sample = sb_adpcm_code(s, code, 3);
        } else {
            unsigned bits = x->samples == 2 ? 4 : 2;
            unsigned code = (byte >> ((s->adpcm_left - 1) * bits)) & ((1u << bits) - 1);
            sample = sb_adpcm_code(s, code, bits);
        }
        sb_unit(v, sample, r);
        if (!--s->adpcm_left) x->left--;
    }
    return (int)n;
}

/* Consume n units at their nominal times. Returns the units consumed (fewer
 * when the DMA channel stops serving) or a negative local DMA failure. */
static int sb_consume(struct dosvm *v, unsigned n, struct sb_run *r)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    struct dosvm_sb_transfer *x = &s->x;
    if (x->kind == DOSVM_SB_ADPCM) return sb_adpcm_consume(v, n, r);
    if (x->kind == DOSVM_SB_SILENCE) {
        for (unsigned i = 0; i < n; i++) sb_unit(v, 0, r);
        s->units += n;
        return (int)n;
    }
    uint8_t buffer[257];
    bool word_channel = x->channel >= 4;
    unsigned unit_bytes = SB_IS16(x) ? 2 : 1, done = 0;
    while (done < n) {
        unsigned want = n - done;
        if (want > 128) want = 128;
        unsigned carry = s->carry_valid ? 1 : 0;
        if (carry) buffer[0] = s->carry;
        unsigned transfers = word_channel ? want : want * unit_bytes - carry;
        bool tc;
        int got = dosvm_dma_read(v, x->channel, buffer + carry, transfers, &tc);
        if (tc) dosvm_sb_record_state(v, DOSVM_SB_DMA_TC, 0);
        if (got < 0) return got;
        if (!got) break;
        unsigned bytes = carry + (unsigned)got * (word_channel ? 2u : 1u);
        unsigned units = bytes / unit_bytes;
        s->carry_valid = bytes % unit_bytes;
        if (s->carry_valid) s->carry = buffer[bytes - 1];
        for (unsigned i = 0; i < units; i++) {
            sb_unit(v, sb_decode(x, buffer + i * unit_bytes), r);
        }
        done += units;
        s->units += units;
    }
    return (int)done;
}

/* DSP playback on the VM timeline, driven by the vm-clock task whatever the
 * guest IF/PIC state. Its preemption points split the original
 * DOSVM_AUDIO_SLICE allowance into DOSVM_AUDIO_TURN frames without resetting
 * DMA phase or block state.
 * Neither a latched IRQ nor the diagnostic waiting state gates DMA. */
static void sb_advance(struct dosvm *v)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    uint64_t now = v->audio.clock;
    /* The clock owner fixes this ceiling before the turn. DMA and block
     * transitions cannot change it; avoid reloading it for every tiny block. */
    uint64_t end = v->audio.advance_end;
    uint32_t budget = DOSVM_AUDIO_TURN;
    /* At <=45 kHz stereo there are at most two sample units per timeline
     * frame. Tiny blocks must not inherit the old 32-boundary wait cap. */
    for (unsigned guard = 0; guard < DOSVM_AUDIO_TURN * 2u + 1u && s->x.active && budget; guard++) {
        struct dosvm_sb_transfer *x = &s->x;
        if (x->paused) { s->pos = now; return; }
        if (now <= s->pos) return;
        uint64_t span = now - s->pos;
        if (span > DOSVM_AUDIO_BACKLOG) {
            s->dropped_frames += span - DOSVM_AUDIO_BACKLOG;
            s->pos = now - DOSVM_AUDIO_BACKLOG; span = DOSVM_AUDIO_BACKLOG;
        }
        if (span > s->max_lag) s->max_lag = (uint32_t)span;
        if (s->pos >= end) return;
        if (span > end - s->pos) span = end - s->pos;
        if (span > budget) span = budget;
        uint32_t threshold = x->threshold;
        uint64_t due = ((uint64_t)s->phase + span * x->rate) / threshold;
        unsigned left = x->left;
        if (x->kind == DOSVM_SB_ADPCM) {
            left *= x->samples;
            if (x->reference) left -= x->samples - 1;
            else if (s->adpcm_left) left -= x->samples - s->adpcm_left;
        }
        bool boundary = due >= left;
        unsigned n = boundary ? left : (unsigned)due;
        uint64_t need = (uint64_t)left * threshold;
        need = need > s->phase ? need - s->phase : 0;
        uint64_t frames = boundary ? (need + x->rate - 1) / x->rate : span;
        struct sb_run run = { s->pos, s->phase, 0 };
        int got = n ? sb_consume(v, n, &run) : 0;
        if (got < 0) {
            /* Address outside this VM or a non-read transfer type: the
             * transfer fails locally; no IRQ, the DSP stays usable. */
            s->last_error = got == -EINVAL ? DOSVM_AUDIO_DMA_MODE : DOSVM_AUDIO_DMA_FAULT;
            sb_stop(v, DOSVM_BLOCK_ABORTED, DOSVM_SB_FAULT);
            return;
        }
        if (x->kind != DOSVM_SB_ADPCM) x->left -= (unsigned)got;
        if ((unsigned)got < n) {
            /* DREQ unanswered (masked/disabled channel): the DSP waits and
             * the elapsed time is lost, as on the card. */
            sb_close_segment(v, 0, 0);
            s->dma_wait_frames += (uint32_t)span;
            s->pos = now;
            dosvm_sb_record_state(v, DOSVM_SB_DMA_TC, 0);
            return;
        }
        s->pos += frames;
        s->phase = (uint32_t)(s->phase + frames * x->rate - (uint64_t)n * threshold);
        budget -= (uint32_t)frames;
        if (boundary) sb_boundary(v);
    }
}

/* ---- CT1745 mixer ---- */
static void sb_mixer_reset(struct dosvm_sb16 *s)
{
    memset(s->mixer, 0, sizeof(s->mixer));
    /* Emulator reset policy: unity master/PCM/FM/CD (F4-18 research). */
    for (unsigned i = 0x30; i <= 0x37; i++) s->mixer[i] = 31u << 3;
    s->mixer[0x3C] = 0x1F; s->mixer[0x3D] = 0x15; s->mixer[0x3E] = 0x0B;
    for (unsigned i = 0x44; i <= 0x47; i++) s->mixer[i] = 0x80;     /* 0 dB tone */
}
static uint8_t sb_irq_bits(unsigned irq) { return irq == 2 ? 1 : irq == 5 ? 2 : irq == 7 ? 4 : irq == 10 ? 8 : 0; }
static uint8_t sb_mixer_read(struct dosvm_sb16 *s)
{
    uint8_t i = s->mixer_index, *m = s->mixer;
    switch (i) {
    case 0x04: return (uint8_t)(((m[0x32] >> 4) << 4) | (m[0x33] >> 4));
    case 0x0A: return m[0x3A] >> 5;
    case 0x22: return (uint8_t)(((m[0x30] >> 4) << 4) | (m[0x31] >> 4));
    case 0x26: return (uint8_t)(((m[0x34] >> 4) << 4) | (m[0x35] >> 4));
    case 0x28: return (uint8_t)(((m[0x36] >> 4) << 4) | (m[0x37] >> 4));
    case 0x2E: return (uint8_t)(((m[0x38] >> 4) << 4) | (m[0x39] >> 4));
    case 0x80: return sb_irq_bits(s->irq);
    case 0x81: return (uint8_t)((1u << s->dma8) | (s->dma16 >= 5 ? 1u << s->dma16 : 0));
    case 0x82: return (uint8_t)(s->causes | 0x20); /* SB16 reports 20h in the reserved bits */
    default: return m[i];
    }
}
static void sb_compat(uint8_t *m, unsigned left, uint8_t value)
{
    /* Expand each linear nibble to five bits: 0 is silence, 15 is unity. */
    m[left] = (uint8_t)((((value >> 4) << 1) | (value >> 7)) << 3);
    m[left + 1] = (uint8_t)((((value & 15) << 1) | ((value & 15) >> 3)) << 3);
}
static void sb_mixer_write(struct dosvm_sb16 *s, uint8_t value)
{
    uint8_t i = s->mixer_index, *m = s->mixer;
    switch (i) {
    case 0x00: sb_mixer_reset(s); return;
    case 0x04: sb_compat(m, 0x32, value); return;
    case 0x0A: m[0x3A] = (uint8_t)((((value & 7) << 2) | 1) << 3); return;
    case 0x22: sb_compat(m, 0x30, value); return;
    case 0x26: sb_compat(m, 0x34, value); return;
    case 0x28: sb_compat(m, 0x36, value); return;
    case 0x2E: sb_compat(m, 0x38, value); return;
    case 0x80:
        if (value == 1 || value == 2 || value == 4 || value == 8) s->irq = value == 1 ? 2 : value == 2 ? 5 : value == 4 ? 7 : 10;
        else s->unsupported++; /* exactly one IRQ bit (guide 2-6) */
        return;
    case 0x81: {
        uint8_t low = value & 0x0B, high = value & 0xE0;
        if ((low != 1 && low != 2 && low != 8) || (high & (high - 1))) { s->unsupported++; return; }
        s->dma8 = low == 1 ? 0 : low == 2 ? 1 : 3;
        s->dma16 = high == 0x20 ? 5 : high == 0x40 ? 6 : high == 0x80 ? 7 : s->dma8;
        return;
    }
    case 0x82: return; /* read-only interrupt status */
    default: break;
    }
    if (i >= 0x30 && i <= 0x3A) value &= 0xF8;
    else if (i == 0x3B || (i >= 0x3F && i <= 0x42)) value &= 0xC0;
    else if (i == 0x3C) value &= 0x1F;
    else if (i == 0x3D || i == 0x3E) value &= 0x7F;
    else if (i == 0x43) value &= 0x01;
    else if (i >= 0x44 && i <= 0x47) value &= 0xF0;
    m[i] = value;
}

/* ---- DSP ---- */
static void sb_reply(struct dosvm_sb16 *s, uint8_t value)
{
    if (s->out_count == sizeof(s->out)) return;
    s->out[(s->out_head + s->out_count++) % sizeof(s->out)] = value;
}
static unsigned sb_args(uint8_t c)
{
    if (c >= 0xB0 && c <= 0xCF) return 3;
    switch (c) {
    case 0x04: case 0x08: case 0x0F: case 0x10: case 0x38: case 0x40:
    case 0xE0: case 0xE2: case 0xE4: case 0xF9: return 1;
    case 0x05: case 0x0E: case 0x14: case 0x15: case 0x16: case 0x17: case 0x24:
    case 0x41: case 0x42: case 0x48: case 0x74: case 0x75: case 0x76: case 0x77: case 0x80: return 2;
    default: return 0;
    }
}
static void sb_set_pause(struct dosvm *v, bool bits16, bool paused)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    if (!s->x.active || !SB_IS16(&s->x) != !bits16) return;
    if (paused && !s->x.paused) sb_close_segment(v, 0, 0); /* time gap: new segment on resume */
    s->x.paused = paused;
    if (!paused) s->pos = v->audio.clock;
    dosvm_sb_record_state(v, DOSVM_SB_DSP, s->base + 0xC);
}
static void midi_out(struct dosvm *v, uint8_t value);
static void sb_execute(struct dosvm *v)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    uint8_t c = s->command, *a = s->in;
    uint32_t length = (uint32_t)a[0] | ((uint32_t)a[1] << 8);
    bool legacy_stereo = s->mixer[0x0E] & 2; /* SB Pro output stereo bit (8-bit legacy commands) */
    if (c >= 0xB0 && c <= 0xCF) {
        if (c & 8) { s->unsupported++; return; } /* A/D: recording is not advertised */
        sb_start(v, sb_spec(s, DOSVM_SB_PCM, c < 0xC0, a[0] & 0x10, a[0] & 0x20, c & 4,
                            ((uint32_t)a[1] | ((uint32_t)a[2] << 8)) + 1, 1), false);
        return;
    }
    switch (c) {
    case 0x10: s->direct_dac++; dosvm_audio_event(v, DOSVM_EVENT_DAC, 0, a[0]); break;
    case 0x14: sb_start(v, sb_spec(s, DOSVM_SB_PCM, false, false, legacy_stereo, false, length + 1, 1), false); break;
    case 0x91: sb_start(v, sb_spec(s, DOSVM_SB_PCM, false, false, legacy_stereo, false, s->block_units, 1), true); break;
    case 0x1C: sb_start(v, sb_spec(s, DOSVM_SB_PCM, false, false, legacy_stereo, true, s->block_units, 1), false); break;
    case 0x90: sb_start(v, sb_spec(s, DOSVM_SB_PCM, false, false, legacy_stereo, true, s->block_units, 1), true); break;
    case 0x16: case 0x17: case 0x74: case 0x75: case 0x76: case 0x77:
    case 0x1F: case 0x7D: case 0x7F: {
        bool auto_init = c == 0x1F || c == 0x7D || c == 0x7F;
        unsigned samples = c == 0x16 || c == 0x17 || c == 0x1F ? 4 : c == 0x74 || c == 0x75 || c == 0x7D ? 2 : 3;
        struct dosvm_sb_transfer t = sb_spec(s, DOSVM_SB_ADPCM, false, false, false, auto_init,
                                            auto_init ? s->block_units : length + 1, samples);
        t.reference = c & 1;
        sb_start(v, t, false); break;
    }
    case 0x80: sb_start(v, sb_spec(s, DOSVM_SB_SILENCE, false, false, false, false, length + 1, 1), false); break;
    case 0x20: sb_reply(s, 0x80); s->unsupported++; break; /* direct ADC: midpoint, recording not advertised */
    case 0x34: case 0x35: case 0x36: case 0x37: s->uart = true; break;
    case 0x38: midi_out(v, a[0]); break; /* MIDI output: one byte to the MIDI port */
    case 0x40: s->rate = 1000000u / (256u - a[0]); s->rate_from_tc = true; break;
    case 0x41: case 0x42: {
        uint32_t rate = ((uint32_t)a[0] << 8) | a[1];
        s->rate = rate < DOSVM_SB_RATE_MIN ? DOSVM_SB_RATE_MIN : rate > DOSVM_SB_RATE_MAX ? DOSVM_SB_RATE_MAX : rate;
        s->rate_from_tc = false;
        break;
    }
    case 0x45: case 0x47: /* continue auto-init: cancels a pending exit (DSP 4.xx) */
        if (s->x.active && s->x.auto_init && !SB_IS16(&s->x) == (c == 0x45)) s->x.exit_pending = false;
        break;
    case 0x48: s->block_units = length + 1; break;
    case 0xA0: case 0xA8: break; /* input stereo mode: no recording path */
    case 0xD0: sb_set_pause(v, false, true); break;
    case 0xD4: sb_set_pause(v, false, false); break;
    case 0xD5: sb_set_pause(v, true, true); break;
    case 0xD6: sb_set_pause(v, true, false); break;
    case 0xD1: s->speaker = true; break;  /* 4.xx: status latch only, never gates the DAC */
    case 0xD3: s->speaker = false; break;
    case 0xD8: sb_reply(s, s->speaker ? 0xFF : 0x00); break;
    case 0xD9: case 0xDA:
        if (s->x.active && s->x.auto_init && !SB_IS16(&s->x) == (c == 0xDA)) s->x.exit_pending = true;
        break;
    case 0xE0: sb_reply(s, (uint8_t)~a[0]); break;
    case 0xE1:
        sb_reply(s, 4); sb_reply(s, 5);
        dosvm_audio_record(v, DOSVM_AUDIO_VERSION, 4, 5, 0); break;
    case 0xE3: for (unsigned i = 0; i < sizeof(sb_copyright); i++) sb_reply(s, (uint8_t)sb_copyright[i]); break;
    case 0xE4: s->test = a[0]; break;
    case 0xE8: sb_reply(s, s->test); break;
    case 0xF2: s->forced++; sb_cause(v, 1, v->audio.clock); break;
    case 0xF3: s->forced++; sb_cause(v, 2, v->audio.clock); break;
    case 0x0F: sb_reply(s, 0); s->unsupported++; break; /* ASP register read: no ASP */
    default: s->unsupported++; break; /* DMA ADC, MIDI input, ASP, E2h and undocumented */
    }
}
static void sb_dsp_write(struct dosvm *v, uint8_t value)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    if (s->reset_high) return;
    if (s->uart) { midi_out(v, value); return; }     /* MIDI UART (34h-37h): data until DSP reset */
    if (s->x.active && s->x.highspeed) { s->unsupported++; return; } /* no commands in high-speed mode */
    if (!s->in_need) {
        s->command = value; s->in_count = 0; s->in_need = (uint8_t)sb_args(value);
        if (!s->in_need) sb_execute(v);
        return;
    }
    s->in[s->in_count++] = value;
    if (s->in_count == s->in_need) { s->in_need = 0; sb_execute(v); }
}
static void sb_reset_port(struct dosvm *v, uint8_t value)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    if (value & 1) { s->reset_high = true; return; }
    if (!s->reset_high) return;
    s->reset_high = false;
    /* High-speed and UART resets restore the earlier parameters. */
    bool restore = s->uart || (s->x.active && s->x.highspeed);
    s->last_error = DOSVM_AUDIO_OK;
    sb_stop(v, DOSVM_BLOCK_ABORTED, DOSVM_SB_RESET);
    s->uart = false;
    s->causes = 0; s->unserviced = 0; s->irq_entry_pending = s->irq_entry_ready = false;
    v->sb_irq_dispatch_pending = false;
    sb_line(v, false); /* the reset returns the DSP to its default state */
    s->in_need = s->in_count = 0; s->out_count = 0;
    s->adpcm_sample = 128; s->adpcm_step = 1;
    if (!restore) { s->rate = 22050; s->rate_from_tc = false; s->speaker = false; }
    s->resets++;
    dosvm_audio_record(v, DOSVM_AUDIO_RESET, s->resets, 0xAA, 0);
    sb_reply(s, 0xAA);
}
static uint8_t sb_io(struct dosvm *v, unsigned offset, bool write, uint8_t value)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    if (offset <= 3) return dosvm_opl_io(v, offset, write, value);
    if (offset == 8 || offset == 9) return dosvm_opl_io(v, offset - 8, write, value);
    if (write) {
        if (offset == 4) s->mixer_index = value;
        else if (offset == 5) {
            unsigned irq = s->irq;
            sb_mixer_write(s, value);
            if (s->irq != irq && (s->causes & 3)) { /* 80h moves a high line */
                dosvm_irq_line(v, irq, DOSVM_IRQ_SB, false);
                sb_line(v, true);
            }
        }
        else if (offset == 6) sb_reset_port(v, value);
        else if (offset == 0xC) sb_dsp_write(v, value);
        return 0xFF;
    }
    switch (offset) {
    case 4: return s->mixer_index;
    case 5: return sb_mixer_read(s);
    case 0xA:
        if (s->out_count) { s->last = s->out[s->out_head]; s->out_head = (uint8_t)((s->out_head + 1) % sizeof(s->out)); s->out_count--; }
        return s->last;
    case 0xC: return s->reset_high ? 0xFF : 0x7F;     /* bit 7 clear: ready for a byte */
    case 0xE: sb_ack(v, 1); return s->out_count ? 0xFF : 0x7F; /* data available; 8-bit acknowledge */
    case 0xF: sb_ack(v, 2); return 0xFF;               /* 16-bit acknowledge */
    default: return 0xFF;
    }
}

/* ---- ports, lifecycle and timeline ---- */
static void mpu_register(void *ctx,unsigned reg,uint8_t value)
{
    struct dosvm *v=ctx;
    /* A distinct synthesizer: probing/resetting MPU must leave the guest's
     * AdLib mode, address latch, registers and sounding voices untouched. */
    if (reg>=MIDI_FM_REGISTERS) return;
    v->audio.midi_regs[reg]=value;
    v->audio.opl_writes++;
    if ((reg&0xff)>=0xb0 && (reg&0xff)<=0xb8 && (value&32)) v->audio.opl_key_writes++;
    dosvm_audio_event(v,DOSVM_EVENT_MIDI,(uint16_t)reg,value);
}
/* fx-midisf: one MIDI output for the MPU-401 data port and the SB DSP's
 * MIDI commands (38h, UART mode 34h-37h), as DOSBox's sblaster.cpp routes
 * both to MIDI_RawOutByte. The byte reaches the system synth (or an
 * external UART) and the in-VM FM converter that serves as fallback. */
static void midi_out(struct dosvm *v, uint8_t value)
{
    dosvm_audio_event(v,DOSVM_EVENT_MIDI_BYTE,0,value);
    v->audio.sb.midi_bytes++; midi_fm_byte(&v->audio.midi,value,mpu_register,v);
}
/* Status: DSR (bit 7) clear while an ACK waits, DRR (bit 6) always clear:
 * MIDI out never fills (Roland MPU-401 Technical Reference: both active low). */
static inline uint8_t mpu_status(const struct dosvm_audio *a) { return a->mpu_ack ? 0x3f : 0xbf; }
static uint8_t mpu_byte(struct dosvm *v,unsigned port,bool write,uint8_t value)
{
    struct dosvm_audio *a=&v->audio;
    /* fx-descent2 round 3: each access is one ISA I/O cycle, charged to the
     * PIT at the next synchronization as dosvm_opl_io charges an OPL access
     * (fx-exitcost). A trapped access takes longer than that in wall time,
     * so this changes nothing there; a status poll retired without exits
     * (dosvm_mpu_status_poll) therefore lasts at least its ISA time on the
     * guest's clock, never less (fx-port61's rule). */
    dosvm_pit_io_delay(v, 1);
    if (write) {
        a->mpu_diag.wr[port]++;
        if (port && a->mpu_diag.ncmd<sizeof(a->mpu_diag.cmd)) a->mpu_diag.cmd[a->mpu_diag.ncmd++]=value;
        if (!port && a->mpu_diag.ndata<sizeof(a->mpu_diag.data)) a->mpu_diag.data[a->mpu_diag.ndata++]=value;
    } else a->mpu_diag.rd[port]++;
    if (!write) {
        if (port) return mpu_status(a); /* active-low ready bits */
        bool ack=a->mpu_ack; a->mpu_ack=false;
        return ack ? 0xfe : 0xff;
    }
    if (port) {
        if (value==0xff) {
            /* Reset leaves UART mode and discards receive state, but only
             * command-mode reset acknowledges. An exit waiting for DSR=1
             * must not need a data read to clear a fabricated ACK.
             * Roland/SMSC and DOSBox references: docs/validation/fx-mpuuart.md. */
            bool uart=a->mpu_uart;
            dosvm_audio_event(v,DOSVM_EVENT_MIDI_BYTE,1,0);
            midi_fm_reset(&a->midi,mpu_register,v);
            a->mpu_uart=false; a->mpu_ack=!uart;
            a->mpu_diag.reset_pending |= uart ? 2u : 1u;
        } else if (!a->mpu_uart && value==0x3f) { a->mpu_uart=true; a->mpu_ack=true; }
        /* In UART mode every command except Reset is ignored (including
         * another Enter UART); it must not create an unread ACK at exit. */
        /* No false intelligent-mode responses; only Reset and UART acknowledge. */
    } else {
        /* A UART-only interface (the SB16's MPU-401 port; DOSBox mpu401=uart)
         * passes every data byte to MIDI out whether or not 3Fh was sent.
         * Descent II's HMI driver writes its notes without a prior 3Fh that
         * reached us (run 880309cd: 0330h/0331h pairs, every note dropped). */
        midi_out(v,value);
    }
    return 0xff;
}
/* fx-descent2 round 3: a status read changes nothing but its count and its
 * ISA cycle, so `reads` further reads of an unchanged device return the
 * same byte; they are accounted here exactly as mpu_byte would. */
bool dosvm_mpu_status_poll(struct dosvm *v, uint8_t status, uint32_t reads)
{
    struct dosvm_audio *a = &v->audio;
    if (!reads || mpu_status(a) != status) return false;
    a->mpu_diag.rd[1] += reads;
    a->mpu_diag.poll_runs++;
    a->mpu_diag.poll_reads += reads;
    dosvm_pit_io_delay(v, reads);
    return true;
}
static uint8_t audio_byte(struct dosvm *v, uint16_t port, bool write, uint8_t value)
{
    uint16_t base = v->audio.sb.base;
    if (port==DOSVM_MPU_BASE || port==DOSVM_MPU_BASE+1) return mpu_byte(v,port-DOSVM_MPU_BASE,write,value);
    if (port <= 0x0F || (port >= 0x80 && port <= 0x8F) || (port >= 0xC0 && port <= 0xDF))
        return dosvm_dma_io(v, port, write, value);
    if (port >= DOSVM_OPL_BASE && port <= DOSVM_OPL_BASE + 3) return dosvm_opl_io(v, port - DOSVM_OPL_BASE, write, value);
    if (port >= base && port <= base + 0xF) return sb_io(v, port - base, write, value);
    return 0xFF;
}
/* Byte devices on an 8-bit ISA bus: wider CPU accesses are split into
 * consecutive byte cycles (the mixer index/data word idiom relies on it). */
int dosvm_audio_port(struct dosvm *v, uint16_t port, unsigned width, bool write, uint32_t *value, void *arg)
{
    (void)arg;
    if (width != 1 && width != 2 && width != 4) return -V86_EPERM;
    uint32_t result = 0;
    for (unsigned i = 0; i < width; i++)
        result |= (uint32_t)audio_byte(v, (uint16_t)(port + i), write, (uint8_t)(*value >> (8 * i))) << (8 * i);
    if (!write) *value = result;
    return 0;
}

static void audio_device_init(struct dosvm *v)
{
    struct dosvm_audio *a = &v->audio;
    dosvm_dma_init(v);
    dosvm_opl_init(v);
    memset(&a->midi, 0, sizeof(a->midi));
    memset(a->midi_regs, 0, sizeof(a->midi_regs));
    a->mpu_uart = a->mpu_ack = false;
    a->midi.master=16383;
    for (unsigned c=0;c<16;c++) midi_fm_channel_init(&a->midi.channel[c]);
    struct dosvm_sb16 *s = &a->sb;
    memset(s, 0, sizeof(*s));
    s->pos = a->clock;
    s->base = DOSVM_SB_BASE; s->irq = DOSVM_SB_IRQ; s->dma8 = DOSVM_SB_DMA8; s->dma16 = DOSVM_SB_DMA16;
    s->rate = 22050; s->block_units = 0x800;
    s->adpcm_sample = 128; s->adpcm_step = 1;
    sb_mixer_reset(s);
    v->sb_irq_dispatch_pending = false;
}
int dosvm_audio_init(struct dosvm *v)
{
    struct dosvm_audio *a = &v->audio;
    memset(a, 0, sizeof(*a));
    v->sb_irq_dispatch_pending = false;
    memset(&v->irq_delivery, 0, sizeof(v->irq_delivery));
    memset(&v->irq_delivery_snapshot, 0, sizeof(v->irq_delivery_snapshot));
    a->diag.last_summary = g_ticks; a->diag.next_summary = g_ticks + 2000;
    a->diag.next_level = g_ticks + 1000;
    for (unsigned i = 0; i < DOSVM_AUDIO_PAGES; i++) {
        uint32_t phys = pmm_alloc_zone(ZONE_NORMAL);
        if (!phys) return -ENOMEM;
        memset(P2V(phys), 0, PAGE_SIZE);
        a->q.pages[a->q.page_count++] = phys;
        v->info.resident += PAGE_SIZE;
    }
    for (unsigned i = 0; i < DOSVM_PCM_PAGES; i++) a->q.pcm[i] = P2V(a->q.pages[i]);
    for (unsigned i = 0; i < DOSVM_EVENT_PAGES; i++) a->q.events[i] = P2V(a->q.pages[DOSVM_PCM_PAGES + i]);
    audio_device_init(v);
    static const uint16_t ranges[][2] = {{0x00, 0x0F}, {0x80, 0x8F}, {0xC0, 0xDF},
        {DOSVM_SB_BASE, DOSVM_SB_BASE + 0xF}, {DOSVM_OPL_BASE, DOSVM_OPL_BASE + 3},
        {DOSVM_MPU_BASE,DOSVM_MPU_BASE+1}};
    for (unsigned i = 0; i < ARRAY_SIZE(ranges); i++) {
        int e = dosvm_port_register(v->info.key, ranges[i][0], ranges[i][1], dosvm_audio_port, 0);
        if (e) return e;
    }
    return 0;
}
void dosvm_audio_close(struct dosvm *v)
{
    struct dosvm_audio_queue *q = &v->audio.q;
    q->consumer = 0;
    for (unsigned i = 0; i < q->page_count; i++) pmm_free(q->pages[i]);
    q->page_count = 0;
    memset(q->pcm, 0, sizeof(q->pcm)); memset(q->events, 0, sizeof(q->events));
}
/* fx-9: PIT top half (dosvm_tick, IF clear), one millisecond sample while
 * the SB16 entry is pending: parked by a full-screen switch, descheduled
 * (the tick interrupted another task: host scheduling), guest IF clear with
 * the VM on the CPU, or none (delivery in progress). Scalars only. */
void dosvm_audio_sample(struct dosvm *v, bool running)
{
    struct dosvm_sb16 *s = &v->audio.sb;
    if (!s->irq_entry_pending) return;
    if (v->fullscreen_parked || v->fullscreen_hold || v->fullscreen_suspended) s->cadence.parked++;
    else if (!running) s->cadence.descheduled++;
    else if (!s->irq_entry_ready && !v86_vif(&v->monitor)) s->cadence.if_clear++;
}
bool dosvm_audio_advance(struct dosvm *v, uint64_t elapsed)
{
    if (!v->audio.q.page_count) return false;
    dosvm_audio_suspend(v, v->fullscreen_parked || v->fullscreen_suspended);
    bool suspended = v->audio.suspended;
    if (suspended) elapsed = 0;
    v->audio.ms += elapsed;
    v->audio.clock += elapsed * DOSVM_AUDIO_PER_MS;
    v->audio.opl.io_us = 0;
    if (elapsed) {
        /* Apply the old backlog rule once to the full absolute gap. Merely
         * returning to the work ring must not replenish the 64 ms allowance. */
        uint64_t pos = v->audio.sb.pos;
        if (v->audio.clock > pos && v->audio.clock - pos > DOSVM_AUDIO_BACKLOG)
            pos = v->audio.clock - DOSVM_AUDIO_BACKLOG;
        v->audio.advance_end = pos + DOSVM_AUDIO_SLICE;
        if (v->audio.advance_end > v->audio.clock) v->audio.advance_end = v->audio.clock;
    }
    if (!suspended) sb_advance(v);
    /* The line can stay asserted across many auto-init block boundaries.
     * Keep its original age and a coherent PIC snapshot, even when the
     * ordinary state queue is full. No formatting or output in the tick. */
    struct dosvm_sb16 *s = &v->audio.sb;
    /* fx-9: how late the clock service ran and how far the DSP timeline
     * trails the VM clock (the backlog every IRQ age includes). */
    if (elapsed > s->cadence.clock_gap_max_ms)
        s->cadence.clock_gap_max_ms = elapsed > UINT32_MAX ? UINT32_MAX : (uint32_t)elapsed;
    if (s->x.active && v->audio.clock > s->pos && v->audio.clock - s->pos > s->cadence.dsp_lag_max_frames)
        s->cadence.dsp_lag_max_frames = (uint32_t)(v->audio.clock - s->pos > UINT32_MAX ? UINT32_MAX : v->audio.clock - s->pos);
    if (s->x.active && deadline_passed(v->audio.diag.next_cadence) && !v->audio.diag.cadence_pending) {
        /* The PIT top half adds the pending-entry samples (dosvm_audio_sample). */
        uint32_t f = irq_save();
        v->audio.diag.cadence = s->cadence;
        v->irq_delivery_snapshot = v->irq_delivery;
        memset(&v->irq_delivery, 0, sizeof(v->irq_delivery));
        memset(&s->cadence, 0, sizeof(s->cadence));
        irq_restore(f);
        v->audio.diag.cadence_pending = true;
        v->audio.diag.next_cadence = g_ticks + 5000;
    }
    if (!suspended && (g_boot.flags & CBI_F_VERBOSE) && (s->causes & 3) && !s->irq_reported &&
        g_ticks - s->irq_tick > 500 && !v->audio.diag.irq_wait.pending &&
        v->audio.diag.irq_wait_records < 16) {
        s->irq_reported = true;
        v->audio.diag.irq_wait.age = g_ticks - s->irq_tick;
        v->audio.diag.irq_wait.irq = s->irq;
        v->audio.diag.irq_wait.isr = v->monitor.pic[0].isr | (uint16_t)v->monitor.pic[1].isr << 8;
        v->audio.diag.irq_wait.irr = v->monitor.pic[0].irr | (uint16_t)v->monitor.pic[1].irr << 8;
        v->audio.diag.irq_wait.imr = v->monitor.pic[0].imr | (uint16_t)v->monitor.pic[1].imr << 8;
        v->audio.diag.irq_wait.pending = true;
        v->audio.diag.irq_wait_records++;
    }
    return !suspended && s->x.active && !s->x.paused && s->pos < v->audio.advance_end;
}

/* ---- F4 consumer interface (ciuki/dosvm_audio.h) ---- */
static void audio_queue_reset(struct dosvm_audio_queue *q)
{
    q->pcm_head = q->pcm_count = q->event_head = q->event_count = q->seg_head = q->seg_count = 0;
    q->open = q->gap = false;
}
void dosvm_audio_reset(struct dosvm *v)
{
    if (!v->audio.q.page_count) return;
    uint32_t flags = irq_save();
    unsigned irq = v->audio.sb.irq;
    audio_lifetime_record(v,DOSVM_AUDIO_RETIRE);
    /* Withdraw the device's pending edge, never invent an EOI for an ISR
     * still owned by the guest. Other virtual IRQs keep their state. */
    if (irq < 16) dosvm_irq_line(v, irq, DOSVM_IRQ_SB, false);
    audio_device_init(v);
    v->audio.reset_pending = false;
    v->audio.abnormal_term = v->audio.abnormal_irq = 0;
    v->memory.pool.dma_dirty = true; /* release old DMA pins at the monitor's settle point */
    audio_queue_reset(&v->audio.q);
    v->audio.advance_end = v->audio.clock;
    if (audio_vm_quiesce) audio_vm_quiesce(v->info.key, v->audio.suspended);
    irq_restore(flags);
}
/* fx-descent2: a program that ended abnormally (Ctrl-C/Ctrl-Break or a
 * critical-error Abort: DOS termination type 1 or 2; since round 3 also a
 * DPMI client that ended inside its own hardware interrupt handler, in_irq
 * = IRQ + 1) ran no shutdown code, so the MPU-401 can stay in UART mode and
 * a DSP transfer can keep running. A batch file's next line would inherit
 * that state before the shell's input boundary: HMI SOS's single reset gets
 * no ACK from UART mode and disables its music (error 8). The monitor calls
 * this at the outer EXEC return (dosvm.c); the record is printed by the
 * worker, never here. A CiukiOS deviation: Windows 98 resets no device when
 * a program ends inside an MS-DOS VM (docs/validation/fx-descent2.md §9). */
void dosvm_audio_abnormal_reset(struct dosvm *v, unsigned term, unsigned in_irq)
{
    if (!v->audio.q.page_count) return;
    uint16_t record = (uint16_t)(0x80u | (term & 3u) | (v->audio.mpu_uart ? 4u : 0u) |
                                 (v->audio.sb.x.active ? 8u : 0u) | (in_irq & 31u) << 8);
    dosvm_audio_reset(v);
    v->audio.abnormal_record = record;
}
void dosvm_audio_suspend(struct dosvm *v, bool suspended)
{
    if (!v->audio.q.page_count || v->audio.suspended == suspended) return;
    uint32_t flags = irq_save();
    dosvm_opl_sync(v); /* settle before suspension; rebase before resuming */
    if (suspended) {
        v->audio.suspend_tick = g_ticks;
        v->audio.suspend_tsc = dosvm_perf_clock();
    } else if (v->audio.sb.irq_entry_pending) {
        /* A retained edge did not wait on the guest during suspension. */
        v->audio.sb.irq_tick += g_ticks - v->audio.suspend_tick;
        v->audio.sb.irq_tsc += dosvm_perf_clock() - v->audio.suspend_tsc;
    }
    v->audio.suspended = suspended;
    audio_lifetime_record(v,suspended ? DOSVM_AUDIO_SUSPEND : DOSVM_AUDIO_RESUME);
    audio_queue_reset(&v->audio.q);
    if (audio_vm_quiesce) audio_vm_quiesce(v->info.key, suspended);
    irq_restore(flags);
}
static struct dosvm *audio_vm(struct dosvm_key key, uint32_t consumer)
{
    struct dosvm *v = dosvm_lookup(key);
    if (!v || !dosvm_valid(key) || !v->audio.q.page_count) return 0;
    if (consumer != UINT32_MAX && (!consumer || v->audio.q.consumer != consumer)) return 0;
    return v;
}
int dosvm_audio_attach(struct dosvm_key key, uint32_t *consumer)
{
    struct dosvm *v = audio_vm(key, UINT32_MAX);
    if (!v || !consumer) return -EINVAL;
    uint32_t token = gen_alloc();
    if (!token) return -ENOSPC;
    uint32_t flags = irq_save();
    audio_queue_reset(&v->audio.q);
    v->audio.q.consumer = token;
    irq_restore(flags);
    *consumer = token;
    return 0;
}
int dosvm_audio_detach(struct dosvm_key key, uint32_t consumer)
{
    struct dosvm *v = audio_vm(key, consumer);
    if (!v) return -EINVAL;
    uint32_t flags = irq_save();
    audio_queue_reset(&v->audio.q);
    v->audio.q.consumer = 0;
    irq_restore(flags);
    return 0;
}
int dosvm_audio_fetch(struct dosvm_key key, uint32_t consumer, struct dosvm_audio_block *block,
                      int16_t *stereo, unsigned max)
{
    struct dosvm *v = audio_vm(key, consumer);
    if (!v || !block || (max && !stereo)) return -EINVAL;
    struct dosvm_audio_queue *q = &v->audio.q;
    uint32_t flags = irq_save();
    if (!q->seg_count) { irq_restore(flags); return -EAGAIN; }
    struct dosvm_audio_block *b = &q->seg[q->seg_head];
    unsigned n = b->frames - b->offset;
    if (n > max) n = max;
    *block = *b;
    for (unsigned i = 0; i < n; i++) {
        if (i && !(i & 63u)) {
            /* The single consumer does not schedule here. Keep head and
             * offset pinned until the copy completes; the IRQ producer
             * can append but cannot reuse these occupied PCM slots. */
            irq_restore(flags);
            flags = irq_save();
        }
        const int16_t *p = sb_pcm_slot(q, q->pcm_head + i);
        stereo[i * 2] = p[0]; stereo[i * 2 + 1] = p[1];
    }
    q->pcm_head = (q->pcm_head + n) % DOSVM_PCM_FRAMES; q->pcm_count -= n;
    b->offset += n;
    /* A closed segment is retired once its frames and its final state
     * (COMPLETE, cause, flags) have been returned. */
    if (b->closed && b->offset == b->frames) {
        block->closed = true;
        q->seg_head = (q->seg_head + 1) % DOSVM_SEGMENTS; q->seg_count--;
    } else block->closed = false;
    irq_restore(flags);
    return (int)n;
}
int dosvm_audio_events(struct dosvm_key key, uint32_t consumer, struct dosvm_audio_event *out, unsigned max)
{
    struct dosvm *v = audio_vm(key, consumer);
    if (!v || (max && !out)) return -EINVAL;
    struct dosvm_audio_queue *q = &v->audio.q;
    uint32_t flags = irq_save();
    unsigned n = q->event_count < max ? q->event_count : max;
    for (unsigned i = 0; i < n; i++) {
        if (i && !(i & 15u)) { irq_restore(flags); flags = irq_save(); }
        /* Like PCM, occupied entries stay pinned until the final retire.
         * The producer drops new events on overflow; it never overwrites. */
        out[i] = *dosvm_event_slot(q, q->event_head + i);
    }
    q->event_head = (q->event_head + n) % DOSVM_EVENTS; q->event_count -= n;
    irq_restore(flags);
    return (int)n;
}
bool dosvm_audio_info(struct dosvm_key key, struct dosvm_audio_info *out)
{
    struct dosvm *v = dosvm_lookup(key);
    if (!out || !v || v->info.state == DOSVM_DEAD) return false;
    uint32_t flags = irq_save();
    const struct dosvm_sb16 *s = &v->audio.sb;
    const struct dosvm_audio_queue *q = &v->audio.q;
    const struct dosvm_opl *o = &v->audio.opl;
    memset(out, 0, sizeof(*out));
    out->clock = v->audio.clock; out->dsp_clock = s->pos;
    out->frames = q->frames; out->discarded_frames = q->discarded_frames;
    out->overrun_frames = q->overrun_frames; out->dropped_frames = s->dropped_frames;
    out->events = q->event_writes; out->discarded_events = q->discarded_events; out->lost_events = q->lost_events;
    out->base = s->base; out->irq = s->irq; out->dma8 = s->dma8; out->dma16 = s->dma16;
    out->boundaries = s->boundaries; out->irq_edges = s->irq_edges; out->services = s->services;
    out->late = s->late; out->stale_blocks = s->stale_blocks; out->forced = s->forced;
    out->units = s->units; out->dma_faults = v->audio.dma.faults; out->dma_wait_frames = s->dma_wait_frames;
    out->unsupported = s->unsupported; out->adpcm_blocks = s->adpcm_blocks; out->restarts = s->restarts;
    out->resets = s->resets; out->max_service = s->max_service; out->max_lag = s->max_lag;
    out->direct_dac = s->direct_dac; out->midi_bytes = s->midi_bytes;
    out->pcm_queued = q->pcm_count; out->blocks_queued = q->seg_count; out->events_queued = q->event_count;
    out->causes = s->causes; out->active = s->x.active; out->paused = s->x.paused; out->waiting = s->x.waiting;
    out->auto_init = s->x.auto_init; out->bits = SB_IS16(&s->x) ? 16 : 8;
    out->stereo = !!(s->x.format & DOSVM_FORMAT_STEREO); out->speaker = s->speaker;
    out->highspeed = s->x.highspeed; out->last_error = s->last_error;
    /* Status may discover an overflow; copy its timestamp only afterwards. */
    out->opl_status = dosvm_opl_status(v);
    for (unsigned i = 0; i < 2; i++) {
        out->master[i] = s->mixer[0x30 + i] >> 3; out->voice[i] = s->mixer[0x32 + i] >> 3;
        out->fm[i] = s->mixer[0x34 + i] >> 3;
        out->output_gain[i] = s->mixer[0x41 + i] >> 6;
        out->opl_period_us[i] = o->timer[i].period;
        out->opl_start_us[i] = o->timer[i].started_us; out->opl_flag_us[i] = o->timer[i].flag_us;
    }
    out->opl_new = o->regs[0x105] & 1; out->opl_pairs = o->regs[0x104] & 0x3F;
    out->consumer = q->consumer != 0;
    irq_restore(flags);
    return true;
}
bool dosvm_audio_opl_registers(struct dosvm_key key, uint8_t regs[512], uint64_t *clock)
{
    struct dosvm *v = dosvm_lookup(key);
    if (!regs || !v || v->info.state == DOSVM_DEAD) return false;
    uint32_t flags = irq_save();
    memcpy(regs, v->audio.opl.regs, 512);
    if (clock) *clock = dosvm_audio_now(v);
    irq_restore(flags);
    return true;
}
bool dosvm_audio_midi_registers(struct dosvm_key key,uint8_t regs[512],uint64_t *clock)
{
    struct dosvm *v=dosvm_lookup(key);
    if (!regs || !v || v->info.state==DOSVM_DEAD) return false;
    uint32_t flags=irq_save();
    memcpy(regs,v->audio.midi_regs,512);
    if (clock) *clock=dosvm_audio_now(v);
    irq_restore(flags); return true;
}

bool dosvm_audio_midi_bank(struct dosvm_key key,unsigned bank,uint8_t regs[512],uint64_t *clock)
{
    struct dosvm *v=dosvm_lookup(key);
    if (!regs || bank>=MIDI_FM_CHIPS || !v || v->info.state==DOSVM_DEAD) return false;
    uint32_t flags=irq_save();
    memcpy(regs,v->audio.midi_regs+bank*512,512);
    if (clock) *clock=dosvm_audio_now(v);
    irq_restore(flags); return true;
}

/* f4-13: recording does no formatting or output and is safe in the device
 * timer/guest IRQ. Discovery has a lifetime budget; DMA blocks cannot turn
 * verbose mode into a print on every guest interrupt. Ordinary boots keep
 * only the first play, independently of a physical consumer's attachment. */
void dosvm_audio_record(struct dosvm *v, unsigned kind, uint32_t a, uint32_t b, uint32_t c)
{
    if (!kind || kind >= ARRAY_SIZE(v->audio.diag.used)) return;
    bool verbose = g_boot.flags & CBI_F_VERBOSE;
    if (!verbose && kind != DOSVM_AUDIO_PLAY && kind < DOSVM_AUDIO_RETIRE) return;
    uint32_t f = irq_save();
    if (v->audio.diag.used[kind] < (verbose ? 4u : 1u)) {
        v->audio.diag.used[kind]++;
        if (v->audio.diag.count == ARRAY_SIZE(v->audio.diag.event)) v->audio.diag.dropped++;
        else {
            unsigned at = (v->audio.diag.head + v->audio.diag.count++) % ARRAY_SIZE(v->audio.diag.event);
            v->audio.diag.event[at].kind = (uint8_t)kind;
            v->audio.diag.event[at].a = a; v->audio.diag.event[at].b = b; v->audio.diag.event[at].c = c;
        }
    }
    irq_restore(f);
}
/* The CiukiDOS shared environment is an MCB at 1630h (runtime kernel,
 * DOS_ENV_SEG), also inherited by Wolf3D. A DPMI client may have another
 * environment: inspect the actual segment recorded at its entry instead.
 * This reports what is offered to getenv, not an assertion that the game
 * called getenv. Only BLASTER is printed, never other environment data. */
static void audio_blaster(struct dosvm *v, char out[40])
{
    uint16_t env = v->dpmi.active && v->dpmi.clients ? v->dpmi.client[v->dpmi.clients - 1].env : 0x1630;
    char bytes[512];
    memcpy(out, "missing", sizeof("missing"));
    if (!env || dosvm_read(v, (uint32_t)env << 4, bytes, sizeof(bytes))) return;
    for (unsigned at = 0; at < sizeof(bytes) && bytes[at];) {
        unsigned end = at;
        while (end < sizeof(bytes) && bytes[end]) end++;
        if (end == sizeof(bytes)) return;
        if (end - at >= 8 && !memcmp(bytes + at, "BLASTER=", 8)) {
            unsigned n = end - at - 8;
            if (n >= 40) { memcpy(out, "too_long", sizeof("too_long")); return; }
            for (unsigned i = 0; i < n; i++) {
                unsigned char b = (unsigned char)bytes[at + 8 + i];
                out[i] = b == ' ' ? '_' : b >= 33 && b <= 126 ? (char)b : '?';
            }
            out[n] = 0; return;
        }
        at = end + 1;
    }
}
/* Integer peak dBFS, within one dB of 20*log10(peak/32768).
 * -96 with peak=0 denotes silence. Never introduce x87 into the kernel. */
static int sb_level_db(uint32_t peak)
{
    static const uint16_t threshold[] = {32768, 29205, 26029, 23198, 20676, 18427, 16423};
    if (!peak) return -96;
    if (peak >= 32768) return 0;
    int db = 0;
    while (peak < threshold[6]) { peak *= 2; db -= 6; }
    for (unsigned i = 0; i < ARRAY_SIZE(threshold); i++) if (peak >= threshold[i]) return db - (int)i;
    return db - 6;
}
void dosvm_audio_log(struct dosvm *v)
{
    if (v->info.state >= DOSVM_STOPPING) return;
    bool verbose = g_boot.flags & CBI_F_VERBOSE;
    /* fx-mpurec: the first-MIDI and MPU records are every-boot evidence too;
     * this early return used to hide them unless an event was queued. */
    const __typeof__(v->audio.mpu_diag) *mpu = &v->audio.mpu_diag;
    bool midi_due = !v->audio.diag.midi_activity && v->audio.midi.age;
    bool mpu_due = !mpu->reported && !v->audio.diag.midi_activity &&
                   mpu->rd[0] + mpu->rd[1] + mpu->wr[0] + mpu->wr[1] >= 256;
    if (!verbose && v->audio.diag.attachment && !v->audio.diag.count &&
        (v->audio.diag.opl_activity || !v->audio.opl_key_writes) && !midi_due && !mpu_due &&
        !v->audio.diag.cadence_pending && !mpu->reset_pending && !v->audio.abnormal_record) return;
    for (unsigned i = 0; i < v->dpmi.depth; i++)
        if (v->dpmi.rec[i].flags & DPMI_RF_HWINT) return;
    /* One short line per 100 ms, physical IF enabled, outside the complete
     * guest IRQ chain (the caller owns that check). Never called by tick or
     * the refill worker. UART polling must not consume a whole DMA lead. */
    uint32_t f = irq_save();
    if (!(f & V86_IF)) { irq_restore(f); return; }
    uint64_t now = g_ticks;
    if (now < v->audio.diag.next_log) { irq_restore(f); return; }
    v->audio.diag.next_log = now + 100;
    if (v->audio.diag.cadence_pending) {
        struct dosvm_sb_cadence c = v->audio.diag.cadence;
        struct dosvm_irq_delivery delivery = v->irq_delivery_snapshot;
        v->audio.diag.cadence_pending = false;
        irq_restore(f);
        struct audio_vm_diagnostic d = {0};
        if (audio_vm_diagnostic) audio_vm_diagnostic(v->info.key, &d);
        uint64_t underruns = d.starved >= v->audio.diag.underruns ?
            d.starved - v->audio.diag.underruns : d.starved;
        v->audio.diag.underruns = d.starved;
        /* fx-9: the VM clock service's largest gap between two services and
         * the largest DSP backlog behind the VM clock (both in ms). */
        /* fx-16: lifetime IRQ0 reinjection/loss, time discarded while
         * parked, and the PM CLI proof cache (hits, learned sites, CLIs
         * left without a proof, boundary seeds no longer acquired). */
        const struct dpmi_cli_stats *cli = &v->dpmi.cli;
        /* fx-doswin3: cli_control, CLIs proven by the control-flow decode
         * (fx-doomwin: cached as sites since; only a miss restarts the
         * seed demand). fx-tfleak: tf_loose, planted TFs whose image was
         * forgotten with the TF still in it; tf_claimed, single steps such
         * a token took instead of the client. */
        klog("[vm-audio] vm=%u cadence_clock gap_max_ms=%u dsp_lag_max_ms=%u irq0_reinjected=%llu irq0_lost=%llu irq0_owed_max=%u parked_ms=%llu cli_hits=%u cli_learned=%u cli_missed=%u seeds_skipped=%u cli_control=%u tf_loose=%u tf_claimed=%u",
             v->info.key.id, c.clock_gap_max_ms,
             (unsigned)((c.dsp_lag_max_frames + DOSVM_AUDIO_PER_MS - 1u) / DOSVM_AUDIO_PER_MS),
             (unsigned long long)v->pit.reinjected, (unsigned long long)v->pit.lost_edges, v->pit.owed_max,
             (unsigned long long)v->parked_ms, cli->hits, cli->proved + cli->pattern, cli->missed,
             cli->seeds_skipped, cli->control, cli->loose, cli->loose_claimed);
        klog("[vm-audio] vm=%u irq_delivery entries=%u hist_lt1=%u hist_1_5=%u hist_5_20=%u hist_gt20=%u over_2ms=%u irq0_coalesced=%llu",
             v->info.key.id, c.irq_entries, delivery.hist[0], delivery.hist[1],
             delivery.hist[2], delivery.hist[3], delivery.over_2ms,
             (unsigned long long)v->pit_coalesced);
        klog("[vm-audio] vm=%u cadence blocks=%u late_acks=%u merged=%u ack_max_ms=%u irq_latency_max_us=%u underruns=%llu irq_latency_avg_us=%llu descheduled=%u parked=%u if_clear=%u",
             v->info.key.id, c.blocks, c.late_acks, c.merged,
             (unsigned)((c.ack_max_frames + DOSVM_AUDIO_PER_MS - 1ull) / DOSVM_AUDIO_PER_MS),
             c.irq_latency_max_us, (unsigned long long)underruns,
             (unsigned long long)(c.irq_entries ? c.irq_latency_sum_us / c.irq_entries : 0),
             c.descheduled, c.parked, c.if_clear);
        /* The protected cadence exists even without an F4 consumer. Source
         * supplements only describe an attached renderer, in bounded lines. */
        if (d.attached) {
            klog("[vm-audio] vm=%u cadence_late hist_lt1=%llu hist_1_5=%llu hist_5_20=%llu hist_gt20=%llu",
                 v->info.key.id, d.late_hist[0], d.late_hist[1], d.late_hist[2], d.late_hist[3]);
            klog("[vm-audio] vm=%u cadence_source late=%llu delay=%u lag=%d lag_min=%d lead=%d lead_min=%d lead_max=%d",
                 v->info.key.id, d.late_frames, d.delay_frames, d.lag, d.lag_min, d.lead, d.lead_min, d.lead_max);
        }
        if (d.attached && d.drop_runs)
            klog("[vm-audio] vm=%u cadence_drop runs=%u last=%u max=%u lag=%d lag_min=%d lead=%d lead_min=%d lead_max=%d",
                 v->info.key.id, d.drop_runs, d.drop_last, d.drop_max, d.drop_lag, d.drop_lag_min,
                 d.drop_lead, d.drop_lead_min, d.drop_lead_max);
        return;
    }
    /* One record per unserviced line episode, ahead of queued discovery and
     * periodic rows. Drain only outside the guest's complete IRQ chain. */
    if (verbose && v->audio.diag.irq_wait.pending) {
        uint64_t age = v->audio.diag.irq_wait.age;
        unsigned irq = v->audio.diag.irq_wait.irq;
        unsigned isr = v->audio.diag.irq_wait.isr, irr = v->audio.diag.irq_wait.irr;
        unsigned imr = v->audio.diag.irq_wait.imr;
        v->audio.diag.irq_wait.pending = false;
        irq_restore(f);
        klog("[vm-audio] vm=%u gen=%u irq_wait ms=%llu irq=%u isr=%04x irr=%04x imr=%04x",
             v->info.key.id, v->info.key.generation, (unsigned long long)age, irq, isr, irr, imr);
        return;
    }
    if (v->audio.mpu_diag.reset_pending) {
        bool uart = (v->audio.mpu_diag.reset_pending & 2u) != 0;
        v->audio.mpu_diag.reset_pending &= (uint8_t)~(uart ? 2u : 1u);
        uint32_t runs = v->audio.mpu_diag.poll_runs, reads = v->audio.mpu_diag.poll_reads;
        irq_restore(f);
        /* fx-descent2 round 3: polled= the status-poll runs retired in one
         * exit so far and their reads (dosvm_mpu_poll.inc). */
        klog("[dosvm] mpu reset mode=%s ack=%u vm=%u gen=%u polled=%u/%u",
             uart ? "uart" : "intelligent", (unsigned)!uart,
             v->info.key.id, v->info.key.generation, runs, reads);
        return;
    }
    if (v->audio.abnormal_record) {
        uint16_t r = v->audio.abnormal_record;
        v->audio.abnormal_record = 0;
        irq_restore(f);
        /* irq=: the IRQ whose handler the client ended in (round 3), - none. */
        char irq[4] = "-";
        if ((r >> 8) & 31u) ksnprintf(irq, sizeof(irq), "%u", ((r >> 8) & 31u) - 1u);
        klog("[dosvm] audio reset cause=abnormal term=%u irq=%s mpu_uart=%u sb_active=%u vm=%u gen=%u",
             r & 3u, irq, (r >> 2) & 1u, (r >> 3) & 1u, v->info.key.id, v->info.key.generation);
        return;
    }
    unsigned kind = 0; uint32_t a = 0, b = 0, c = 0;
    bool state_record = false;
    if (v->audio.diag.attachment && v->audio.diag.count) {
        unsigned at = v->audio.diag.head;
        kind = v->audio.diag.event[at].kind; a = v->audio.diag.event[at].a;
        b = v->audio.diag.event[at].b; c = v->audio.diag.event[at].c;
        v->audio.diag.head = (uint8_t)((at + 1) % ARRAY_SIZE(v->audio.diag.event));
        v->audio.diag.count--;
    }
    /* Continuous block/IRQ traffic must not starve periodic evidence. */
    if (verbose && !kind && v->audio.diag.attachment && v->audio.diag.environment &&
        (!(g_boot.flags & CBI_F_DIAG_VERBOSE) ||
         (!v->audio.diag.periodic && !v->audio.diag.summary_pending &&
          now < v->audio.diag.next_level && now < v->audio.diag.next_summary)) && v->audio.diag.state_count) {
        unsigned at = v->audio.diag.state_head;
        a = v->audio.diag.state_event[at].a; b = v->audio.diag.state_event[at].b; c = v->audio.diag.state_event[at].c;
        v->audio.diag.state_head = (uint8_t)((at + 1) % ARRAY_SIZE(v->audio.diag.state_event));
        v->audio.diag.state_count--; state_record = true;
    }
    irq_restore(f);
    unsigned id = v->info.key.id;
    if (!v->audio.diag.attachment) {
        v->audio.diag.attachment = true;
        klog("[vm-audio] vm=%u gen=%u attach=%d base=220 irq=%u dma=1,5 dsp=4.05", id, v->info.key.generation, v->audio.diag.attach_error, v->audio.sb.irq);
    } else if (kind == DOSVM_AUDIO_RESET) klog("[vm-audio] vm=%u reset=%u reply=%02x", id, a, b);
    else if (kind == DOSVM_AUDIO_VERSION) klog("[vm-audio] vm=%u version=%u.%02u", id, a, b);
    else if (kind == DOSVM_AUDIO_PLAY) klog("[vm-audio] vm=%u play_dma=%u hz=%u units=%u", id, a, b, c);
    else if (kind == DOSVM_AUDIO_DMA) klog("[vm-audio] vm=%u dma=%u address=%06x bytes=%u", id, a, b, c);
    else if (kind >= DOSVM_AUDIO_RETIRE && kind <= DOSVM_AUDIO_IRQ_ENTER) {
        static const char *const action[]={"retire","suspend","resume","first-irq","irq-enter"};
        klog("[vm-audio] vm=%u gen=%u lifecycle=%s tick=%u active=%u paused=%u causes=%u dma=%u masked=%u address=%04x count=%04x",
            id,v->info.key.generation,action[kind-DOSVM_AUDIO_RETIRE],a,b&1,(b>>1)&1,
            (b>>8)&255,(b>>16)&255,b>>24,c>>16,c&65535);
    }
    else if (state_record) {
        static const char *const states[] = {"idle", "running", "paused", "irq_wait", "dma_wait", "error"};
        static const char *const reasons[] = {"start", "replace", "reset", "dsp", "dma_io", "dma_tc",
            "complete", "irq_ack", "irq_late", "fault", "queued"};
        klog("[vm-audio] vm=%u sb state=%s reason=%s cmd=%02x dma=%u mask=%u mode=%02x hz=%u fmt=%02x io=%03x", id,
            states[a & 0xFF], reasons[(a >> 8) & 0xFF], a >> 16, b & 0xFF, (b >> 16) & 1,
            (b >> 8) & 0xFF, c & 0xFFFF, b >> 24, c >> 16);
    }
    else if (!v->audio.diag.opl_activity && v->audio.opl_key_writes) {
        /* First musical register activity, emitted by the worker rather
         * than the port trap. Timer probing/reset alone cannot satisfy it. */
        v->audio.diag.opl_activity = true;
        klog("[vm-audio] vm=%u gen=%u opl_writes=%llu key_writes=%llu",id,v->info.key.generation,
             (unsigned long long)v->audio.opl_writes,(unsigned long long)v->audio.opl_key_writes);
    }
    else if (!v->audio.diag.midi_activity && v->audio.midi.age) {
        /* First General MIDI note, the MPU-401 counterpart of opl_writes:
         * evidence on every boot, not only verbose ones. */
        v->audio.diag.midi_activity = true;
        klog("[vm-audio] vm=%u gen=%u midi_bytes=%u note_ons=%u",id,v->info.key.generation,
             v->audio.sb.midi_bytes,v->audio.midi.age);
    }
    else if (!v->audio.mpu_diag.reported && !v->audio.diag.midi_activity &&
             v->audio.mpu_diag.rd[0]+v->audio.mpu_diag.rd[1]+v->audio.mpu_diag.wr[0]+v->audio.mpu_diag.wr[1]>=256) {
        /* MPU traffic without a note-on: name what the driver did. */
        char cmd[3*16+1]="", data[3*32+1]="";
        for (unsigned i=0;i<v->audio.mpu_diag.ncmd;i++) ksnprintf(cmd+3*i,sizeof(cmd)-3*i,"%02x.",v->audio.mpu_diag.cmd[i]);
        for (unsigned i=0;i<v->audio.mpu_diag.ndata;i++) ksnprintf(data+3*i,sizeof(data)-3*i,"%02x.",v->audio.mpu_diag.data[i]);
        v->audio.mpu_diag.reported=true;
        klog("[vm-audio] vm=%u gen=%u mpu rd330=%u wr330=%u rd331=%u wr331=%u uart=%u cmd=%s data=%s",id,v->info.key.generation,
             v->audio.mpu_diag.rd[0],v->audio.mpu_diag.wr[0],v->audio.mpu_diag.rd[1],v->audio.mpu_diag.wr[1],
             v->audio.mpu_uart,cmd[0]?cmd:"-",data[0]?data:"-");
    }
    else if (!verbose) return;
    else if (!v->audio.diag.environment && v->audio.sb.resets) {
        char blaster[40]; audio_blaster(v, blaster); v->audio.diag.environment = true;
        klog("[vm-audio] vm=%u blaster=%s source=guest_env", id, blaster);
    } else if ((g_boot.flags & CBI_F_DIAG_VERBOSE) && (v->audio.sb.resets || v->audio.q.event_writes)) {
        struct audio_vm_diagnostic d = { .error=-ENODEV };
        if (audio_vm_diagnostic) audio_vm_diagnostic(v->info.key, &d);
        if (now >= v->audio.diag.next_level) {
            v->audio.diag.next_level = now + 1000; v->audio.diag.periodic = 4;
            klog_diag("[vm-audio] vm=%u level_db=%d pcm_db=%d fm_db=%d ring_db=%d peak=%u at_ms=%llu", id,
                 sb_level_db(d.mix_peak), sb_level_db(d.pcm_peak), sb_level_db(d.opl_peak),
                 sb_level_db(d.ring_peak), d.ring_peak, (unsigned long long)d.level_at);
        } else if (v->audio.diag.summary_pending) {
            v->audio.diag.summary_pending = false;
            klog_diag("[vm-audio] vm=%u pcm=%llu fm=%llu fifo=%llu backend_halts=%llu running=%u drop=%u", id,
                 (unsigned long long)d.pcm, (unsigned long long)d.opl,
                 (unsigned long long)d.fifo, (unsigned long long)d.halts, d.running, v->audio.diag.dropped);
        } else if (now >= v->audio.diag.next_summary) {
            uint64_t elapsed = now - v->audio.diag.last_summary;
            uint64_t buffers = elapsed && d.published >= v->audio.diag.published ?
                (d.published - v->audio.diag.published) * 1000 / elapsed : 0;
            v->audio.diag.last_summary = now; v->audio.diag.published = d.published;
            v->audio.diag.next_summary = now + 2000; v->audio.diag.summary_pending = true;
            klog_diag("[vm-audio] vm=%u ms=%llu ready=%u err=%d buffers_ps=%llu rate=%u starved=%llu attached=%u", id,
                 (unsigned long long)now, d.ready, d.error, (unsigned long long)buffers,
                 d.rate, (unsigned long long)d.starved, d.attached);
        } else if (v->audio.diag.periodic) {
            struct dosvm_audio_info info;
            if (!dosvm_audio_info(v->info.key, &info)) return;
            unsigned stage = v->audio.diag.periodic--;
            if (stage == 4)
                klog_diag("[vm-audio] vm=%u gain=%u,%u mute=%u master=%u,%u master_mute=%u codec_master=%u", id,
                     d.gain[0], d.gain[1], d.muted, d.master[0], d.master[1], d.master_muted, d.master_in_codec);
            else if (stage == 3)
                klog_diag("[vm-audio] vm=%u ct_master=%u,%u voice=%u,%u fm_gain=%u,%u output_gain=%u,%u", id,
                     info.master[0], info.master[1], info.voice[0], info.voice[1], info.fm[0], info.fm[1],
                     info.output_gain[0], info.output_gain[1]);
            else if (stage == 2) {
                f = irq_save();
                struct dosvm_dma_channel ch = v->audio.dma.ch[v->audio.sb.x.channel];
                unsigned channel = v->audio.sb.x.channel, ctl = channel >> 2;
                static const uint8_t pages[] = {7, 3, 1, 2, 15, 11, 9, 10};
                uint32_t address = ((uint32_t)(v->audio.dma.page[pages[channel]] & (ctl ? 0xFE : 0xFF)) << 16) |
                    ((uint32_t)ch.address << ctl);
                bool disabled = v->audio.dma.command[ctl] & 4;
                uint32_t hz = v->audio.sb.x.rate; unsigned fmt = v->audio.sb.x.format;
                irq_restore(f);
                klog_diag("[vm-audio] vm=%u sb dma=%u mask=%u mode=%02x disabled=%u addr=%06x count=%u hz=%u fmt=%02x error=%u", id,
                     channel, ch.masked, ch.mode, disabled, address, ch.count, hz, fmt, info.last_error);
            } else if (v->fullscreen)
                klog_diag("[vm-audio] vm=%u native_refill us=%u gap_us=%u sb_lag_frames=%u irq_service_frames=%u late=%u",
                     id,d.refill_us,d.refill_gap_us,info.max_lag,info.max_service,info.late);
            else
                klog_diag("[vm-audio] vm=%u sb active=%u paused=%u wait=%u units=%u irq=%u edges=%u ack=%u cause=%02x", id,
                     info.active, info.paused, info.waiting, info.units, info.irq, info.irq_edges, info.services, info.causes);
        }
    }
}
