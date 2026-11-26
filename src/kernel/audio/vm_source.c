#include <ciuki/kpages.h>
#include <ciuki/boot_buffers.h>
/* f4-05 DOS VM audio sources: each DOS VM's f3-05 SB16 PCM segments, direct
 * DAC events and OPL3 register events, rendered on the VM audio timeline
 * into the f4-01 mixer by the refill worker. Integer only; no blocking, no
 * allocation, no guest memory access: f3-05 copies PCM out under irq_save and
 * keeps the virtual PIC, IF, causes and block lateness. Directive
 * docs/directives/f4-05-vm-audio-output.md; research and decisions
 * docs/design/f4-acceptance.md, section f4-05. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/audio.h>
#include <ciuki/audio_vm.h>
#include "dosproof.h"
#include "vm_control.h"
#include <ciuki/dosvm_audio.h>
#include <ciuki/opl3.h>
#include <ciuki/midi_service.h>
#include <ciuki/midi_fm.h>
#include <ciuki/work.h>
#include <ciuki/cpustat.h>
#include <ciuki/probe.h>   /* fx-t23logs D2: rec_active() (output.c) */
#pragma weak cpu_totals_snapshot /* fx-opl3-adaptive: absent in host fixtures */
#pragma weak dosvm_audio_midi_registers /* old renderer-only host fixtures */
#pragma weak dosvm_audio_midi_bank
struct audio_dma_device;
extern struct audio_dma_device audio_dma;
extern struct audio_dma_device *audio_playback_device(unsigned);
#pragma weak audio_playback_device
extern int audio_midi_port(uint32_t);
extern int es137x_midi_open(struct audio_dma_device *,const void *);
extern int es137x_midi_write(struct audio_dma_device *,const void *,uint8_t);
extern void es137x_midi_close(struct audio_dma_device *,const void *);
#pragma weak audio_dma
#pragma weak audio_midi_port
#pragma weak es137x_midi_open
#pragma weak es137x_midi_write
#pragma weak es137x_midi_close

#define VM_WINDOW 256u                      /* source frames held for interpolation */
#define VM_EVENTS 128u
#define VM_DAC_HOLD (DOSVM_AUDIO_HZ / 10u)  /* a direct-DAC level is held 100 ms */
#define VM_HZ DOSVM_AUDIO_HZ                /* timeline and mixer rate: 48 kHz both */
/* fx-dosaudioidle: armed DSP or synth state that has produced exact digital
 * silence, with no queued input, for this long releases the source (and so
 * the transport). The next queued PCM block or register event restarts it. */
#define VM_QUIET_FRAMES VM_HZ               /* 1 s */
/* A source sounding with no input for this long is named once ("held"). */
#define VM_HELD_FRAMES (10u * VM_HZ)
_Static_assert(DOSVM_AUDIO_HZ == AUDIO_RATE && OPL3_RATE == AUDIO_RATE, "one 48 kHz clock");
/* WAVE_TABLEMUL has S16 waves and U16 attenuation. At most 36 operators,
 * conservatively all doubled as drums, plus S16 PCM and a held DAC level.
 * CT1745's largest gain is < 8; these bounds also cover cancellation. */
#define VM_RAW_BOUND (36u * 32768u * 2u + 65536u + 65536u) /* two MIDI chips, each S16 before VM gain */
#define VM_MIX_BOUND (VM_RAW_BOUND * 8u)
_Static_assert(VM_MIX_BOUND <= INT32_MAX / 100u, "VM diagnostic percentage fits int32");
_Static_assert(VM_MIX_BOUND * DOSVM_LIMIT <= INT32_MAX / 2u, "VM resampler delta fits int32");

/* Pending peaks belong to a mixed quantum; only successful publication
 * admits them to the one-second window. Diagnostics only observe it. */
struct vm_level {
    uint32_t pending[3], peak[3], last[3]; /* PCM, FM, combined digital output */
    uint64_t start, at;
};

struct vm_slot {
    struct dosproof_output proof;
    struct dosproof_energy pending_proof[2];
    uint64_t proof_log, proof_disk; /* next wire / next boot-log snapshot (fx-accdos) */
    /* Control: written by attach/detach/revoke under irq_save. */
    struct dosvm_key key;
    uint32_t token, epoch;
    uint8_t state, gain[2];
    bool muted, paused, restore_registers;
    /* Runtime probe only: withhold new queue reads for a schedule of up to
     * 20 ms. Never enabled by normal attach or transport policy. */
    bool probe_jitter, probe_allow;
    unsigned probe_step;
    uint64_t probe_next, probe_last;
    uint32_t probe_gap_max;
    /* Render state, owned by the refill worker, valid for live_epoch. */
    uint32_t live_epoch;
    bool anchored, busy;
    bool recover_anchor;
    uint64_t recovery_latency; /* silence inserted by transport recovery, VM frames */
    uint64_t next_t;      /* next VM timeline frame to render */
    uint64_t rendered_to; /* output frame after the last rendered quantum */
    uint64_t quantum_t;   /* timeline position of this quantum's lead/lag snapshot */
    uint32_t hold;        /* output frames of silence before the timeline resumes */
    /* PCM stream: frame k at origin + k * 48000 / rate. */
    bool stream, starving, gap_ahead; /* gap_ahead: the next queued segment does not continue it */
    uint32_t rate, frac;  /* frac: position between idx and idx + 1, in 1/48000 */
    uint32_t advance[2], remainder; /* precomputed step with/without a phase carry */
    uint64_t origin, idx, win_first;
    unsigned win_count;
    bool seg_known;       /* the queue head segment feeds the stream */
    uint64_t seg_start;
    uint32_t seg_sequence, seq_last;
    bool block_open, block_first_set;
    uint32_t block_sequence, block_frames;
    uint32_t block_dropped;
    uint16_t block_flags;
    int16_t block_first[2];
    int16_t win[VM_WINDOW][2];
    /* OPL3 and direct DAC */
    struct opl3_chip chip;
    struct opl3_chip midi_chip[2];
    bool midi_used, midi_resync;
    uint64_t midi_resync_clock;
    struct audio_dma_device *midi_device;
    struct midi_mapper mapper;
    struct midi_fm mapped_fm;
    unsigned midi_port; /* 0 unresolved, 1 FM, 2 physical UART, 3 failed */
    /* fx-midisf: the system synth source's volume (percent, the same VM
     * volume/mute and SB master/FM levels as the FM fallback) and the
     * service generation it was last sent in (0: never). */
    unsigned synth_epoch, synth_gain[2], synth_want[2];
    bool opl_used, resync;
    uint64_t resync_clock;
    struct dosvm_audio_event ev[VM_EVENTS];
    unsigned ev_head, ev_count;
    int32_t dac;
    uint64_t dac_until;
    bool head_started;
    uint64_t published;
    /* fx-dosaudioidle, owned by the refill worker: consecutive rendered
     * frames of exact raw silence with no queued input; rendered frames
     * that sounded with no input since the last input (one "held" record). */
    uint32_t quiet, sounding;
    bool held_logged;
    uint64_t release_log_at; /* g_ticks: at most one release record per 10 s */
    struct vm_level level;
    struct audio_vm_stats stats;
};
#define VM_RATE_WINDOW (AUDIO_QUANTUM * 48000u / 44100u + 4u)
static struct vm_buffers {
    struct vm_slot slots[DOSVM_LIMIT];
    int32_t pcm[AUDIO_QUANTUM*2], opl[AUDIO_QUANTUM*2], midi[AUDIO_QUANTUM*2];
    uint8_t regs[512];
    struct opl3_chip chip;
    int64_t rate_samples[VM_RATE_WINDOW][2];
    int32_t rate_cache[2][2];
} *vm_storage;
#define vm_slots (vm_storage->slots)
#define pcm_buf (vm_storage->pcm)
#define opl_buf (vm_storage->opl)
#define midi_buf (vm_storage->midi)
#define resync_regs (vm_storage->regs)
#define chip_template (vm_storage->chip)
#define vm_rate_samples (vm_storage->rate_samples)
#define vm_rate_cache (vm_storage->rate_cache)
int audio_vm_reserve(void)
{
    if (vm_storage) return 0;
    vm_storage=kpages_alloc(sizeof(*vm_storage));
    return vm_storage ? 0 : -ENOMEM;
}
/* vm-clock only copies counters here. The existing device worker owns
 * formatting/sinks; one queued mailbox per slot bounds storage and work. */
static struct output_snapshot {
    struct dosproof_output out;
    struct dosvm_key key;
    uint32_t epoch;
    bool queued, disk; /* disk: also a boot-log copy (klog_periodic), else the wire only */
} output_snapshots[DOSVM_LIMIT];
static struct audio_vm_tap ring;
static struct vm_level ring_level;
static uint32_t rate_epoch;
static volatile bool kick_armed = true;
/* A chip after DBOPL's Setup, built once in thread context (attach) and
 * copied by the worker: a reset costs a copy, not 1,500 register writes. */
static volatile bool template_ready;

/* Ciuki guest level policy: linear n/31, including exact silence at zero.
 * Output gain 41h/42h: 0, 6, 12, 18 dB. Saturation is after the full sum. */
static uint32_t level_gain(unsigned n) { return (n & 31u) * 65536u / 31u; }
static const uint32_t output_gain[4] = { 65536, 130762, 260904, 520571 };

/* One i686 widening multiply of two 32-bit operands, then a fixed shift.
 * Q16 must retain its low bits: reducing the gain precision changes pins. */
static uint32_t gain_product(uint32_t a, uint32_t b)
{
    return (uint32_t)(((uint64_t)a * b) >> 16);
}
static uint32_t combined_gain(unsigned master, unsigned level, unsigned out, unsigned source)
{
    uint32_t gain = gain_product(level_gain(master), level_gain(level));
    gain = gain_product(gain, output_gain[out & 3]);
    return gain * source / 100; /* at most 520571 * 100 */
}
static int32_t gained_sample(int32_t sample, uint32_t gain)
{
    return (int32_t)(((int64_t)sample * (int32_t)gain) >> 16);
}
static int32_t pcm_interpolate(int16_t a, int16_t b, unsigned phase)
{
    int32_t delta = (int32_t)b - a;
    uint32_t magnitude = (uint32_t)(delta < 0 ? -delta : delta);
    int32_t step = (int32_t)(magnitude * phase / VM_HZ); /* 65535 * 47999 < 2^32 */
    return a + (delta < 0 ? -step : step);
}
/* Full-width timeline / small divisor, only at stream/quantum boundaries.
 * Base-65536 digits keep each dividend in uint32 for divisors <= 65536
 * (DSP rates are clamped to 45000, timeline/output rates are <= 48000).
 * Unlike casting uptime to uint32, this also works after a clock wrap. */
static uint64_t timeline_div(uint64_t value, uint32_t divisor, uint32_t *remainder)
{
    uint32_t high = (uint32_t)(value >> 32), low = (uint32_t)value;
    uint64_t quotient = (uint64_t)(high / divisor) << 32;
    uint32_t part = ((high % divisor) << 16) | (low >> 16);
    quotient |= (uint64_t)(part / divisor) << 16;
    part = ((part % divisor) << 16) | (low & 65535u);
    quotient |= part / divisor;
    if (remainder) *remainder = part % divisor;
    return quotient;
}
static void pcm_step(struct vm_slot *s, uint32_t rate)
{
    s->rate = rate;
    s->advance[0] = rate / VM_HZ; s->advance[1] = s->advance[0] + 1;
    s->remainder = rate % VM_HZ;
}
/* Delta between four amplified VM sums fits int32, but delta * phase need
 * not. Divide the magnitude first and preserve the exact remainder. */
static int32_t mix_interpolate(int32_t a, int32_t b, unsigned phase, unsigned rate)
{
    int32_t delta = b - a;
    uint32_t magnitude = (uint32_t)(delta < 0 ? -delta : delta);
    int32_t step = (int32_t)((magnitude / rate) * phase + (magnitude % rate) * phase / rate);
    return a + (delta < 0 ? -step : step);
}

static int16_t sat16(int32_t v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }
static void level_peak(uint32_t *peak, int32_t value)
{
    int32_t v = sat16(value);
    uint32_t magnitude = (uint32_t)(v < 0 ? -v : v);
    if (magnitude > *peak) *peak = magnitude;
}
static void level_publish(struct vm_level *l)
{
    for (unsigned i = 0; i < 3; i++) {
        if (l->pending[i] > l->peak[i]) l->peak[i] = l->pending[i];
        l->pending[i] = 0;
    }
    if (g_ticks - l->start >= 1000) {
        memcpy(l->last, l->peak, sizeof(l->last));
        memset(l->peak, 0, sizeof(l->peak));
        l->at = l->start = g_ticks;
    }
}
static void tap_init(struct audio_vm_tap *t) { memset(t, 0, sizeof(*t)); t->digest = 2166136261u; }
static uint32_t fnv_frame(uint32_t h, int16_t l, int16_t r)
{
    const uint8_t b[4] = { (uint8_t)l, (uint8_t)((uint16_t)l >> 8), (uint8_t)r, (uint8_t)((uint16_t)r >> 8) };
    for (unsigned i = 0; i < 4; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}
static void tap_frame(struct audio_vm_tap *t, int32_t left, int32_t right)
{
    int16_t s[2] = { sat16(left), sat16(right) };
    if (!s[0] && !s[1]) return;
    t->frames++;
    t->digest = fnv_frame(t->digest, s[0], s[1]);
    for (unsigned c = 0; c < 2; c++) {
        int32_t v = s[c];
        uint32_t magnitude = (uint32_t)(v < 0 ? -v : v);
        t->sumsq[c] += (uint32_t)(v * v); /* clipped S16 square fits int32 */
        if (magnitude > t->peak[c]) t->peak[c] = magnitude;
        if (t->last[c] < 0 && v >= 0) t->crossings[c]++;
        t->last[c] = v;
    }
}

/* Each counter is bounded by the lifetime of one VM. No samples retained. */
static void proof_frame(struct dosproof_energy *e, int32_t l, int32_t r)
{
    int16_t v[2] = {sat16(l), sat16(r)};
    e->frames++;
    for (unsigned c = 0; c < 2; c++) {
        e->energy[c] += (uint32_t)((int32_t)v[c] * v[c]);
        e->nonzero[c] += v[c] != 0;
    }
}
static void proof_add(struct dosproof_energy *a, const struct dosproof_energy *b)
{
    a->frames += b->frames;
    for (unsigned c = 0; c < 2; c++) {
        a->energy[c] += b->energy[c]; a->nonzero[c] += b->nonzero[c];
    }
}

/* ---- control (thread context) ---- */
int audio_vm_attach(struct dosvm_key key)
{
    if (!vm_storage) return -ENOMEM;
    rate_epoch++;
    if (!audio.ready || !key.id || key.id > DOSVM_LIMIT) return -ENODEV;
    if (!template_ready) { opl3_init(&chip_template); template_ready = true; }
    uint32_t token = 0;
    int e = dosvm_audio_attach(key, &token);
    if (e) return e;
    struct vm_slot *s = &vm_slots[key.id - 1];
    uint32_t f = irq_save();
    bool first = !audio_vm_attached();
    s->key = key; s->token = token;
    if (!++s->epoch) s->epoch = 1;
    s->state = AUDIO_VM_PENDING; s->gain[0] = s->gain[1] = 100; s->muted = false;
    s->paused = s->restore_registers = false;
    s->recover_anchor = false;
    s->probe_jitter = false; s->probe_allow = true;
    s->published = 0;
    memset(&s->proof, 0, sizeof(s->proof));
    memset(s->pending_proof, 0, sizeof(s->pending_proof));
    s->proof_log = g_ticks + 1000; s->proof_disk = 0;
    memset(&s->level, 0, sizeof(s->level)); s->level.start = g_ticks;
    if (first) { memset(&ring_level, 0, sizeof(ring_level)); ring_level.start = g_ticks; }
    memset(&s->stats, 0, sizeof(s->stats));
    tap_init(&s->stats.pcm); tap_init(&s->stats.opl);
    s->stats.opl_head_digest = 2166136261u;
    irq_restore(f);
    audio_wake();
    return 0;
}
void audio_vm_detach(struct dosvm_key key)
{
    if (!vm_storage) return;
    rate_epoch++;
    if (!key.id || key.id > DOSVM_LIMIT) return;
    struct vm_slot *s = &vm_slots[key.id - 1];
    uint32_t f = irq_save();
    if (s->state != AUDIO_VM_FREE && s->key.generation == key.generation) {
        s->state = AUDIO_VM_FREE; s->token = 0;
        if (!++s->epoch) s->epoch = 1;
    }
    irq_restore(f);
    audio_wake(); /* retire a physical MIDI owner even after digital silence */
}
void audio_vm_kick(void)
{
    if (kick_armed) { kick_armed = false; audio_wake(); }
}
void audio_vm_quiesce(struct dosvm_key key, bool paused)
{
    if (!vm_storage) return;
    if (!key.id || key.id > DOSVM_LIMIT) return;
    struct vm_slot *s = &vm_slots[key.id - 1];
    uint32_t f = irq_save();
    if (s->state != AUDIO_VM_FREE && s->key.generation == key.generation) {
        s->paused = paused;
        s->restore_registers = !paused;
        if (!++s->epoch) s->epoch = 1;
        rate_epoch++; /* discard the 44.1 kHz converter's old lookahead */
    }
    irq_restore(f);
    audio_wake();
}
int audio_vm_set_gain(struct dosvm_key key, unsigned left, unsigned right, bool mute)
{
    if (!vm_storage) return -ENOMEM;
    if (!key.id || key.id > DOSVM_LIMIT || left > 100 || right > 100) return -EINVAL;
    struct vm_slot *s = &vm_slots[key.id - 1];
    int e = -EINVAL;
    uint32_t f = irq_save();
    if (s->state != AUDIO_VM_FREE && s->key.generation == key.generation) {
        s->gain[0] = (uint8_t)left; s->gain[1] = (uint8_t)right; s->muted = mute; e = 0;
    }
    irq_restore(f);
    return e;
}
bool audio_vm_stats(struct dosvm_key key, struct audio_vm_stats *out)
{
    if (!vm_storage) return false;
    if (!out || !key.id || key.id > DOSVM_LIMIT) return false;
    struct vm_slot *s = &vm_slots[key.id - 1];
    uint32_t f = irq_save();
    bool ok = s->key.generation == key.generation && s->epoch;
    if (ok) {
        *out = s->stats;
        out->epoch = s->epoch; out->state = s->state;
        out->muted = s->muted; out->gain[0] = s->gain[0]; out->gain[1] = s->gain[1];
    }
    irq_restore(f);
    return ok;
}
void audio_vm_tap_reset(struct dosvm_key key)
{
    if (!vm_storage) return;
    if (!key.id || key.id > DOSVM_LIMIT) return;
    struct vm_slot *s = &vm_slots[key.id - 1];
    uint32_t f = irq_save();
    if (s->key.generation == key.generation) {
        tap_init(&s->stats.pcm); tap_init(&s->stats.opl);
        s->stats.opl_head_digest = 2166136261u; s->stats.opl_head_frames = 0; s->head_started = false;
        s->stats.log_count = 0;
    }
    tap_init(&ring);
    irq_restore(f);
}
void audio_vm_ring(struct audio_vm_tap *out)
{
    uint32_t f = irq_save();
    *out = ring;
    irq_restore(f);
}

/* ---- render (refill worker) ---- */
static void revoke(struct vm_slot *s, uint32_t epoch)
{
    uint32_t f = irq_save();
    if (s->epoch == epoch && s->state != AUDIO_VM_FREE) {
        s->state = AUDIO_VM_FREE; s->token = 0; s->stats.revoked++;
        if (!++s->epoch) s->epoch = 1;
    }
    irq_restore(f);
    s->stream = false; s->busy = false;
}
/* Only the refill worker touches the physical owner, including delayed
 * detach/VM-generation cleanup. V86 port I/O only queues timestamped bytes. */
static void midi_release(struct vm_slot *s)
{
    if(s->midi_port==4 && midi_mapper_close)midi_mapper_close(&s->mapper,s);
    else if(midi_service_close)midi_service_close(s);
    s->synth_epoch=0;
    if(s->midi_port==2 && es137x_midi_close)es137x_midi_close(s->midi_device,s);
    s->midi_port=0;s->midi_device=NULL;
}
static void slot_reset(struct vm_slot *s, uint32_t epoch)
{
    midi_release(s);
    s->live_epoch = epoch;
    s->anchored = s->busy = s->stream = s->starving = s->gap_ahead = s->seg_known = false;
    s->block_open = s->block_first_set = s->opl_used = s->resync = s->head_started = false;
    s->next_t = s->rendered_to = 0; s->hold = 0;
    s->recover_anchor = false; s->recovery_latency = 0;
    s->rate = s->frac = 0; s->origin = s->idx = s->win_first = 0; s->win_count = 0;
    s->seq_last = 0; s->ev_head = s->ev_count = 0; s->dac = 0; s->dac_until = 0;
    s->chip = chip_template;
    for (unsigned i=0;i<2;i++) s->midi_chip[i] = chip_template;
    s->midi_used = s->midi_resync = false;
    s->synth_epoch = 0; s->synth_want[0] = s->synth_want[1] = 100;
    s->quiet = s->sounding = 0; s->held_logged = false; s->release_log_at = 0;
}
/* Both calls fail with -EINVAL once the token is revoked (VM stopped,
 * another consumer attached): the source then ends. */
static int peek(struct vm_slot *s, uint32_t token, struct dosvm_audio_block *b)
{
    if (!s->probe_allow) return -EAGAIN;
    return dosvm_audio_fetch(s->key, token, b, 0, 0);
}
static void block_begin(struct vm_slot *s, const struct dosvm_audio_block *b)
{
    if (s->block_open && s->block_sequence == b->sequence) return;
    if (s->seq_last && b->sequence != s->seq_last + 1) s->stats.seq_gaps++;
    s->block_open = true; s->block_sequence = b->sequence;
    s->block_frames = 0; s->block_flags = 0; s->block_first_set = false;
    s->block_dropped = 0;
}
static void adopt(struct vm_slot *s, const struct dosvm_audio_block *b)
{
    s->seg_known = true; s->seg_start = b->start; s->seg_sequence = b->sequence;
    s->stats.segments++;
    block_begin(s, b);
}
static void note_frames(struct vm_slot *s, const int16_t *frames, unsigned n)
{
    if (n && !s->block_first_set) {
        s->block_first[0] = frames[0]; s->block_first[1] = frames[1]; s->block_first_set = true;
    }
    s->block_frames += n;
}
static void segment_done(struct vm_slot *s, const struct dosvm_audio_block *b)
{
    s->seg_known = false;
    s->block_flags |= b->flags;
    if (b->flags & DOSVM_BLOCK_LATE) s->stats.late_blocks++;
    if (b->flags & DOSVM_BLOCK_STALE) s->stats.stale_blocks++;
    if (b->flags & DOSVM_BLOCK_OVERRUN) s->stats.overrun_blocks++;
    if (b->flags & DOSVM_BLOCK_UNSUPPORTED) s->stats.unsupported_blocks++;
    if (!(b->flags & DOSVM_BLOCK_COMPLETE) || !s->block_open) return;
    struct audio_vm_block_log *log = &s->stats.log[s->stats.log_count % AUDIO_VM_LOG];
    *log = (struct audio_vm_block_log){ .sequence = s->block_sequence, .frames = s->block_frames,
        .dropped = s->block_dropped,
        .first = { s->block_first[0], s->block_first[1] }, .flags = s->block_flags };
    s->stats.log_count++;
    s->stats.blocks++;
    s->seq_last = s->block_sequence;
    s->block_open = false;
}
static bool same_segment(const struct vm_slot *s, const struct dosvm_audio_block *b)
{
    return s->seg_known && b->start == s->seg_start && b->sequence == s->seg_sequence;
}
/* A segment continues the stream when it has the same rate and starts within
 * two timeline frames of the stream's next frame position. */
static bool contiguous(const struct vm_slot *s, const struct dosvm_audio_block *b)
{
    if (b->rate != s->rate || b->offset) return false;
    uint64_t total = s->win_first + s->win_count;
    uint64_t expect = s->origin * s->rate + total * VM_HZ;
    uint64_t actual = (b->start + s->stats.delay_frames) * s->rate;
    uint64_t diff = expect > actual ? expect - actual : actual - expect;
    return diff <= 2ull * s->rate;
}
/* Appends source frames to the window, never past a segment that does not
 * continue the stream; drops the frames before idx first. */
static void fill(struct vm_slot *s, uint32_t token)
{
    if (s->idx > s->win_first) {
        uint64_t drop = s->idx - s->win_first;
        if (drop > s->win_count) drop = s->win_count;
        memmove(s->win, s->win + drop, (s->win_count - (unsigned)drop) * sizeof(s->win[0]));
        s->win_count -= (unsigned)drop; s->win_first += drop;
    }
    if (!s->probe_allow) return;
    for (unsigned guard = 0; guard < 16 && s->win_count < VM_WINDOW; guard++) {
        struct dosvm_audio_block b;
        if (!s->seg_known) {
            int got = peek(s, token, &b);
            if (got < 0) { if (got != -EAGAIN) revoke(s, s->live_epoch); return; }
            if (b.closed && b.offset >= b.frames) { /* an empty segment retired by the peek */
                if (b.frames == 0) { block_begin(s, &b); s->stats.segments++; segment_done(s, &b); }
                continue;
            }
            if (!contiguous(s, &b)) { s->gap_ahead = true; return; }
            adopt(s, &b);
        }
        int got = dosvm_audio_fetch(s->key, token, &b, &s->win[s->win_count][0], VM_WINDOW - s->win_count);
        if (got < 0) { if (got != -EAGAIN) revoke(s, s->live_epoch); else s->seg_known = false; return; }
        if (!same_segment(s, &b)) { s->seg_known = false; return; } /* not ours: never mix it in */
        note_frames(s, &s->win[s->win_count][0], (unsigned)got);
        s->win_count += (unsigned)got;
        s->stats.pcm_frames += (unsigned)got;
        if (b.closed) segment_done(s, &b);
        else if (!got) return; /* open segment without new frames yet */
    }
}
enum { START_NONE, START_FUTURE, START_DATA };
/* Count source frames by their individual lateness, not by the oldest
 * frame's age for the entire run. No wide division in the refill path. */
static void late_histogram(struct vm_slot *s, uint64_t age, uint32_t rate, unsigned n)
{
    const unsigned thresholds[3] = {48, 240, 960};
    unsigned previous = n;
    for (unsigned i = 0; i < 3; i++) {
        uint64_t limit = (uint64_t)thresholds[i] * rate;
        if (i == 2) limit++; /* >20 ms, including fractional timeline frames */
        uint64_t count = age >= limit ? timeline_div(age - limit, VM_HZ, 0) + 1 : 0;
        if (count > n) count = n;
        s->stats.late_hist[i] += previous - (unsigned)count;
        previous = (unsigned)count;
    }
    s->stats.late_hist[3] += previous;
}
static void late_drop(struct vm_slot *s, unsigned n)
{
    if (!n) return;
    s->stats.late_frames += n; s->block_dropped += n;
    s->stats.drop_runs++; s->stats.drop_last = n;
    if (n > s->stats.drop_max) s->stats.drop_max = n;
    int32_t elapsed = (int32_t)(s->next_t - s->quantum_t);
    s->stats.drop_lag = s->stats.lag - elapsed; s->stats.drop_lag_min = s->stats.lag_min;
    s->stats.drop_lead = s->stats.lead - elapsed; s->stats.drop_lead_min = s->stats.lead_min;
    s->stats.drop_lead_max = s->stats.lead_max;
}
/* A common timestamp shift delays PCM and pending OPL/DAC events together.
 * Never rewind next_t, replay synthesized events, or accumulate more than
 * 20 ms over this source's lifetime. Producer timestamps remain authoritative. */
static int stream_start(struct vm_slot *s, uint32_t token, uint64_t t, uint64_t *future)
{
    for (unsigned guard = 0; guard < 64; guard++) { /* late or empty segments are retired on the way */
        struct dosvm_audio_block b;
        int got = peek(s, token, &b);
        if (got < 0) { if (got != -EAGAIN) revoke(s, s->live_epoch); return START_NONE; }
        if (b.closed && b.offset >= b.frames) {
            if (same_segment(s, &b) || b.frames == 0) {
                if (!same_segment(s, &b)) { block_begin(s, &b); s->stats.segments++; }
                segment_done(s, &b);
            }
            continue;
        }
        uint32_t rate = b.rate ? b.rate : 1;
        uint64_t start = b.start + s->stats.delay_frames;
        if (start * rate + (uint64_t)b.offset * VM_HZ > t * rate) {
            *future = start + timeline_div((uint64_t)b.offset * VM_HZ + rate - 1, rate, 0);
            return START_FUTURE; /* the head's next frame is still ahead: a gap */
        }
        uint64_t num = (t - start) * rate;
        uint32_t frac;
        uint64_t p = timeline_div(num, VM_HZ, &frac);
        if (p < b.offset) { p = b.offset; frac = 0; }
        if (!same_segment(s, &b)) adopt(s, &b);
        if (p > b.offset && b.frames > b.offset) {
            uint64_t age = num - (uint64_t)b.offset * VM_HZ;
            uint64_t shift = timeline_div(age + rate - 1, rate, 0);
            if (shift <= AUDIO_VM_LATE_BUDGET - s->stats.delay_frames) {
                uint64_t n = p - b.offset;
                if (n > b.frames - b.offset) n = b.frames - b.offset;
                late_histogram(s, age, rate, (unsigned)n);
                s->stats.delay_frames += (uint32_t)shift; s->stats.reanchors++;
                s->stats.lead += (int32_t)shift; s->stats.lag += (int32_t)shift;
                if (s->stats.lead > s->stats.lead_max) s->stats.lead_max = s->stats.lead;
                if (s->dac_until > t) s->dac_until += shift;
                start += shift; p = b.offset; frac = 0;
            }
        }
        s->origin = start; pcm_step(s, rate);
        s->win_first = b.offset; s->win_count = 0;
        /* Drop the late frames b.offset .. p-1. */
        bool closed = false;
        while (s->win_first < p) {
            unsigned want = p - s->win_first > VM_WINDOW ? VM_WINDOW : (unsigned)(p - s->win_first);
            struct dosvm_audio_block d;
            int n = dosvm_audio_fetch(s->key, token, &d, &s->win[0][0], want);
            if (n < 0 || !same_segment(s, &d)) { if (n < 0 && n != -EAGAIN) revoke(s, s->live_epoch); return START_NONE; }
            note_frames(s, &s->win[0][0], (unsigned)n);
            if (n) s->block_flags |= AUDIO_VM_BLOCK_DROPPED;
            late_histogram(s, num - s->win_first * VM_HZ, rate, (unsigned)n);
            late_drop(s, (unsigned)n);
            s->win_first += (unsigned)n;
            if (d.closed) { segment_done(s, &d); closed = true; break; }
            if (!n) break;
        }
        if (closed) continue;                  /* the whole segment was late: try the next one */
        if (s->win_first < p) return START_NONE; /* not produced yet: retry on a later quantum */
        s->idx = p; s->frac = frac;
        fill(s, token);
        if (s->idx >= s->win_first + s->win_count) return START_NONE; /* no frame at p yet */
        s->stream = true; s->starving = false; s->gap_ahead = false;
        s->stats.streams++;
        return START_DATA;
    }
    return START_NONE;
}
static unsigned pcm_render(struct vm_slot *s, uint32_t token, const struct dosvm_audio_info *info, int32_t *out, unsigned n)
{
    bool dsp = info->active && !info->paused;
    for (unsigned k = 0; k < n; k++) {
        uint64_t t = s->next_t + k;
        int32_t left = 0, right = 0;
        if (s->stream) {
            if (s->idx + 1 >= s->win_first + s->win_count) fill(s, token);
            if (s->idx >= s->win_first + s->win_count) {
                /* Data ran out: inside an open segment, or with the DSP still
                 * playing and no gap queued (pause, stall, new transfer), the
                 * guest is late and the source starves. */
                s->stream = false;
                s->starving = s->seg_known || (dsp && !s->gap_ahead);
                /* Let the outer loop check a new segment's lateness before
                 * dispatching events or synthesizing OPL for this position. */
                return k;
            } else {
                const int16_t *a = s->win[s->idx - s->win_first];
                const int16_t *b = s->idx + 1 < s->win_first + s->win_count ? s->win[s->idx + 1 - s->win_first] : a;
                left = pcm_interpolate(a[0], b[0], s->frac);
                right = pcm_interpolate(a[1], b[1], s->frac);
                s->frac += s->remainder;
                bool carry = s->frac >= VM_HZ;
                if (carry) s->frac -= VM_HZ;
                s->idx += s->advance[carry];
            }
        }
        if (!s->stream && s->starving) s->stats.starved++;
        if (t < s->dac_until) { left += s->dac; right += s->dac; }
        out[k * 2] = (int32_t)left; out[k * 2 + 1] = (int32_t)right;
    }
    return n;
}
static void chip_snapshot(struct opl3_chip *chip,const uint8_t *r)
{
    opl3_write(chip, 0x105, r[0x105]);
    opl3_write(chip, 0x104, r[0x104]);
    opl3_write(chip, 0x01, r[0x01]);
    opl3_write(chip, 0x08, r[0x08]);
    for (unsigned bank = 0; bank < 0x200; bank += 0x100) {
        static const uint8_t ranges[][2] = { {0x20, 0x35}, {0x40, 0x55}, {0x60, 0x75}, {0x80, 0x95},
                                             {0xE0, 0xF5}, {0xA0, 0xA8}, {0xC0, 0xC8} };
        for (unsigned i = 0; i < ARRAY_SIZE(ranges); i++)
            for (unsigned reg = ranges[i][0]; reg <= ranges[i][1]; reg++) opl3_write(chip, bank + reg, r[bank + reg]);
    }
    opl3_write(chip, 0xBD, r[0xBD]);
    for (unsigned bank = 0; bank < 0x200; bank += 0x100)
        for (unsigned reg = 0xB0; reg <= 0xB8; reg++) opl3_write(chip, bank + reg, r[bank + reg]);
}
static void opl_resync(struct vm_slot *s)
{
    if(s->midi_port==2) { /* Never leave hanging external notes after a gap. */
        es137x_midi_close(s->midi_device,s);
        if(es137x_midi_open(s->midi_device,s))s->midi_port=3;
    }
    uint64_t clock=0;
    if (dosvm_audio_opl_registers(s->key,resync_regs,&clock)) {
        chip_snapshot(&s->chip,resync_regs);
        s->opl_used=true; s->resync=true; s->resync_clock=clock;
        s->stats.opl_resyncs++;
    }
    if (dosvm_audio_midi_registers && dosvm_audio_midi_registers(s->key,resync_regs,&clock)) {
        chip_snapshot(&s->midi_chip[0],resync_regs);
        if (dosvm_audio_midi_bank && dosvm_audio_midi_bank(s->key,1,resync_regs,&clock))
            chip_snapshot(&s->midi_chip[1],resync_regs);
        s->midi_used=true; s->midi_resync=true; s->midi_resync_clock=clock;
    }
}
static void apply_event(struct vm_slot *s, const struct dosvm_audio_event *e)
{
    if (e->generation != s->key.generation) { s->stats.foreign_events++; return; }
    if (e->kind == DOSVM_EVENT_GAP) { opl_resync(s); return; }
    if(e->kind==DOSVM_EVENT_MIDI_BYTE)return; /* handled before consuming it */
    if (e->kind==DOSVM_EVENT_MIDI) {
        if (s->midi_resync && e->clock<=s->midi_resync_clock) return;
        if (e->clock+s->stats.delay_frames<s->next_t) s->stats.late_events++;
        if (s->midi_port<2 && e->reg<1024u) { opl3_write(&s->midi_chip[e->reg/512],e->reg%512,e->value); s->midi_used=true; }
        return;
    }
    if (s->resync && e->clock <= s->resync_clock) return; /* already in the register snapshot */
    uint64_t clock = e->clock + s->stats.delay_frames;
    if (clock < s->next_t) s->stats.late_events++;
    if (e->kind == DOSVM_EVENT_OPL) {
        opl3_write(&s->chip, e->reg, e->value);
        s->opl_used = true; s->stats.opl_events++;
    } else if (e->kind == DOSVM_EVENT_DAC) {
        s->dac = ((int32_t)e->value - 128) * 256;
        s->dac_until = (clock > s->next_t ? clock : s->next_t) + VM_DAC_HOLD;
        s->stats.dac_events++;
    }
}
static void mapped_register(void *ctx,unsigned reg,uint8_t value)
{
    struct vm_slot *s=ctx;
    if(reg<1024){opl3_write(&s->midi_chip[reg/512],reg%512,value);s->midi_used=true;}
}
static void mapped_fm(void *ctx,unsigned byte)
{
    struct vm_slot *s=ctx;
    if(byte==CIUKI_SYNTH_RESET) {
        for(unsigned i=0;i<2;i++)opl3_init(&s->midi_chip[i]);
        midi_fm_reset(&s->mapped_fm,mapped_register,s);
    }else if(byte<=255)midi_fm_byte(&s->mapped_fm,(uint8_t)byte,mapped_register,s);
}
/* fx-midisf: send this VM's synth volume before its first byte of a service
 * generation and whenever it changes. -EAGAIN retains the pending byte. */
static int synth_gain(struct vm_slot *s)
{
    unsigned epoch=midi_service_epoch ? midi_service_epoch() : 0;
    if (s->synth_epoch==epoch && s->synth_gain[0]==s->synth_want[0] && s->synth_gain[1]==s->synth_want[1]) return 0;
    unsigned byte=CIUKI_SYNTH_GAIN | (s->synth_want[0]<<8) | s->synth_want[1];
    int error=s->midi_port==4 ? midi_mapper_gain(&s->mapper,s,byte) : midi_service_byte(s,byte);
    if (!error) { s->synth_epoch=epoch; s->synth_gain[0]=s->synth_want[0]; s->synth_gain[1]=s->synth_want[1]; }
    return error;
}
static void synth_volume(struct vm_slot *s, const struct dosvm_audio_info *info)
{
    for (unsigned c=0;c<2;c++) {
        uint32_t g=combined_gain(info->master[c], info->fm[c], info->output_gain[c], s->muted ? 0 : s->gain[c]);
        uint32_t percent=(g*100u+32768u)>>16; /* g <= 520571: no 64-bit helper */
        s->synth_want[c]=percent>100 ? 100 : percent;
    }
    /* Only a source the service already knows needs an update. */
    if ((s->midi_port==1 || s->midi_port==4) && s->synth_epoch && midi_service_ready && midi_service_ready() &&
        s->synth_epoch==midi_service_epoch()) (void)synth_gain(s);
}
/* Applies every event due at or before next_t (in write order) and returns
 * the timeline frame of the next pending one. */
static uint64_t events_due(struct vm_slot *s, uint32_t token)
{
    for (unsigned guard = 0; guard < 4096; guard++) {
        if (s->epoch != s->live_epoch || s->paused) return UINT64_MAX;
        if (!s->ev_count) {
            if (!s->probe_allow) return UINT64_MAX;
            int n = dosvm_audio_events(s->key, token, s->ev, VM_EVENTS);
            if (n < 0) { revoke(s, s->live_epoch); return UINT64_MAX; }
            if (!n) return UINT64_MAX;
            s->ev_head = 0; s->ev_count = (unsigned)n;
        }
        const struct dosvm_audio_event *e = &s->ev[s->ev_head];
        uint64_t clock = e->clock + s->stats.delay_frames;
        if (clock > s->next_t) return clock;
        if(e->kind==DOSVM_EVENT_MIDI_BYTE && e->generation==s->key.generation) {
            if(!s->midi_port && midi_mapper_enabled && midi_mapper_enabled()) {
                int error=midi_mapper_init(&s->mapper);
                s->midi_port=error ? 3 : 4;
                if(!error)mapped_fm(s,CIUKI_SYNTH_RESET);
            }
            if(!s->midi_port) {
                /* Resolve once before an exclusive UART can report BUSY.
                 * The queued byte and its retries retain this source port. */
                if(!s->midi_device){
                    int port=audio_midi_port?audio_midi_port(0):0;
                    if(port>0 && es137x_midi_open && es137x_midi_write){
                        s->midi_device=audio_playback_device?audio_playback_device((unsigned)port-1):port==1?&audio_dma:NULL;
                        if(!s->midi_device)s->midi_port=3;
                    }else s->midi_port=1;
                }
                if(!s->midi_port && s->midi_device){
                    int error=es137x_midi_open(s->midi_device,s);
                    if(error==-EBUSY || error==-EAGAIN)return UINT64_MAX;
                    s->midi_port=error ? 3 : 2;
                }
            }
            if(s->midi_port==4) {
                int error=synth_gain(s);
                if(!error)error=midi_mapper_byte(&s->mapper,s,e->reg ? CIUKI_SYNTH_RESET : e->value,mapped_fm,s);
                if(error==-EAGAIN)return UINT64_MAX;
                if(error){midi_release(s);s->midi_port=3;}
            }else if(s->midi_port==1 && midi_service_ready && midi_service_ready()) {
                int error=synth_gain(s);
                if(!error)error=midi_service_byte(s,e->reg ? CIUKI_SYNTH_RESET : e->value);
                if(error==-EAGAIN)return UINT64_MAX; /* retain the exact byte */
            }else if(s->midi_port==2) {
                int error=0;
                if(e->reg) {
                    es137x_midi_close(s->midi_device,s);error=es137x_midi_open(s->midi_device,s);
                }else error=es137x_midi_write(s->midi_device,s,e->value);
                if(error==-EAGAIN)return UINT64_MAX; /* retain the exact byte */
                if(error){midi_release(s);s->midi_port=3;}
            }
        }
        s->ev_head++; s->ev_count--;
        apply_event(s, e);
    }
    return s->next_t + 1;
}
/* Skips the timeline forward: events apply without synthesis, PCM before
 * the new position is dropped by the next stream start. */
static void skip_to(struct vm_slot *s, uint32_t token, uint64_t t)
{
    while (s->next_t < t) {
        uint64_t next = events_due(s, token);
        if (s->state == AUDIO_VM_FREE) return;
        s->next_t = next < t ? next : t;
    }
    s->stream = false; s->starving = false;
}
/* fx-opl3-adaptive (owner decision 2026-11-10, "Leggera, automatica"): the
 * software OPL3 stays exact while the CPU has headroom and runs its light
 * mode (opl3.h) while the machine is saturated. Headroom is the scheduler's
 * own accounting (cpu_totals_snapshot: idle-class time over the window, the
 * DOS VMs' HLT/INT 16h/INT 28h/INT 2Fh 1680h idle included) plus the audio
 * service's deadline count; one decision per OPL3_POLICY_WINDOW_MS while FM
 * renders, in the refill worker that owns every chip. Callers: fm_render
 * below and the native MIDI synthesizer (midi.c). */
static struct opl3_policy opl_policy;
static struct { struct cpu_totals at; uint64_t deadlines, tick; bool primed; } opl_window;
bool audio_opl_adapt(void)
{
    if (!cpu_totals_snapshot) return false;
    uint64_t now = g_ticks;
    if (opl_window.primed && now - opl_window.tick < OPL3_POLICY_WINDOW_MS) return opl_policy.light;
    struct cpu_totals t;
    cpu_totals_snapshot(&t);
    /* A window much longer than nominal spans a pause without FM: start a
     * new one instead of judging the pause. */
    if (opl_window.primed && now - opl_window.tick <= 4u * OPL3_POLICY_WINDOW_MS) {
        unsigned busy = opl3_busy_permille(t.cycles - opl_window.at.cycles, t.idle - opl_window.at.idle);
        bool late = audio.deadlines != opl_window.deadlines;
        if (opl3_policy_window(&opl_policy, busy, late))
            klog_periodic("[audio] opl mode=%s reason=%s cpu=%u.%u%% window_ms=%u deadlines=%llu changes=%u",
                          opl_policy.light ? "light" : "exact", opl3_policy_reason_name(opl_policy.reason),
                          busy / 10u, busy % 10u, (unsigned)(now - opl_window.tick),
                          (unsigned long long)audio.deadlines, opl_policy.changes);
    }
    opl_window.at = t; opl_window.deadlines = audio.deadlines; opl_window.tick = now; opl_window.primed = true;
    return opl_policy.light;
}
static void fm_render(struct vm_slot *s,int32_t *out,unsigned frames)
{
    bool light = (s->opl_used || s->midi_used) && audio_opl_adapt();
    if (s->opl_used) { opl3_set_light(&s->chip, light); opl3_generate(&s->chip,out,frames); }
    if (s->midi_used && (s->midi_port==4 || (s->midi_port<2 && !(midi_service_ready && midi_service_ready())))) {
        for (unsigned chip=0;chip<2;chip++) {
            opl3_set_light(&s->midi_chip[chip], light);
            /* frames counts stereo frames, not samples or bytes. The
             * caller's output can exceed our fixed scratch quantum. */
            const unsigned capacity = sizeof(midi_buf) / sizeof(midi_buf[0]) / 2;
            for (unsigned at = 0; at < frames;) {
                unsigned n = frames - at;
                if (n > capacity) n = capacity;
                opl3_generate(&s->midi_chip[chip], midi_buf, n);
                for (unsigned i = 0; i < n * 2; i++) out[at * 2 + i] += sat16(midi_buf[i]);
                at += n;
            }
        }
    }
}
static bool mix_samples(struct vm_slot *s, const struct dosvm_audio_info *info, int64_t (*sums)[2], unsigned frames)
{
    uint32_t gp[2], go[2];
    unsigned master[2];
    for (unsigned c = 0; c < 2; c++) {
        unsigned source = s->muted ? 0 : s->gain[c];
        gp[c] = combined_gain(info->master[c], info->voice[c], info->output_gain[c], source) * audio_source_gain(CIUKI_MIXER_WAVE,c) / 100;
        go[c] = combined_gain(info->master[c], info->fm[c], info->output_gain[c], source) * audio_source_gain(CIUKI_MIXER_MIDI,c) / 100;
        master[c] = c ? audio.master.right : audio.master.left;
        if ((audio.master_in_codec || audio.master_in_hardware) && master[c]) master[c] = 100;
        if (audio.master.mute) master[c] = 0;
    }
    bool sound = false;
    for (unsigned k = 0; k < frames; k++) {
        int32_t p[2], o[2];
        for (unsigned c = 0; c < 2; c++) {
            p[c] = gained_sample(pcm_buf[k * 2 + c], gp[c]);
            o[c] = gained_sample(opl_buf[k * 2 + c], go[c]);
            int32_t combined = p[c] + o[c];
            sums[k][c] += combined;
            level_peak(&s->level.pending[0], p[c]);
            level_peak(&s->level.pending[1], o[c]);
            /* Conservative DBOPL bound: 36 operators * 32768 * 2 (drums),
             * plus S16 PCM, DAC and two clipped MIDI chips, amplified < 8:
             * combined * 100 < 2^31.
             * Percentage truncation is toward zero, as before. */
            level_peak(&s->level.pending[2], combined * (int32_t)master[c] / 100);
        }
        if (p[0] || p[1] || o[0] || o[1]) sound = true;
        /* Project each component through the logical master, including codec
         * gain; the actual summed digital output is sampled at publication. */
        unsigned ml = audio.master.mute ? 0 : audio.master.left;
        unsigned mr = audio.master.mute ? 0 : audio.master.right;
        proof_frame(&s->pending_proof[0], p[0] * (int32_t)ml / 100, p[1] * (int32_t)mr / 100);
        proof_frame(&s->pending_proof[1], o[0] * (int32_t)ml / 100, o[1] * (int32_t)mr / 100);
        tap_frame(&s->stats.pcm, p[0], p[1]);
        tap_frame(&s->stats.opl, o[0], o[1]);
        if (!s->head_started && (o[0] || o[1])) s->head_started = true;
        if (s->head_started && s->stats.opl_head_frames < AUDIO_VM_HEAD) {
            s->stats.opl_head_digest = fnv_frame(s->stats.opl_head_digest, sat16(o[0]), sat16(o[1]));
            s->stats.opl_head_frames++;
        }
    }
    return sound;
}
/* fx-dosaudioidle: whether the source keeps the transport running. Queued
 * or in-flight input (PCM, events, a held DAC level, a timeline hold) and
 * any sample that is not exact zero keep it, and so does an output
 * operator in a running attack. Otherwise armed state keeps it only for
 * VM_QUIET_FRAMES of exact silence: a DSP transfer (running, paused by
 * D0h/D5h or waiting for an unanswered DMA request) or a synth whose output
 * operators can still sound. A game that quits without a DSP reset
 * (Wolfenstein 3-D's SDL_SBStopSample sends only D0h) or with keyed-off FM
 * voices frozen by RR=0 (its SDL_ShutAL loads a zero instrument) then
 * releases its source; the Windows 98 model closes a stream that stopped
 * producing, the device itself keeps its state. Register state alone never
 * holds the transport, generated samples do. */
static void source_activity(struct vm_slot *s, const struct dosvm_audio_info *info, uint32_t raw_peak, unsigned frames)
{
    bool input = s->stream || s->hold || s->ev_count || s->dac_until > s->next_t ||
                 info->pcm_queued || info->blocks_queued || info->events_queued;
    if (raw_peak || input) s->quiet = 0;
    else s->quiet = s->quiet + frames > VM_QUIET_FRAMES ? VM_QUIET_FRAMES : s->quiet + frames;
    bool synth = false, rising = false, up;
    if (s->opl_used) { synth |= !opl3_scan(&s->chip, &up); rising |= up; }
    if (s->midi_used) for (unsigned chip=0;chip<2;chip++) { synth |= !opl3_scan(&s->midi_chip[chip], &up); rising |= up; }
    bool armed = info->active || synth;
    bool was = s->busy;
    s->busy = raw_peak || input || rising || (armed && s->quiet < VM_QUIET_FRAMES);
    const char *dsp = !info->active ? "off" : info->paused ? "paused" : "running";
    if (was && !s->busy && armed) {
        s->stats.quiet_releases++;
        if (g_ticks >= s->release_log_at) {
            s->release_log_at = g_ticks + 10000;
            klog_periodic("[vm-audio] vm=%u gen=%u release=quiet dsp=%s synth=%s quiet_ms=%u releases=%u",
                          s->key.id, s->key.generation, dsp, synth ? "held" : "silent",
                          (unsigned)(s->quiet / (VM_HZ / 1000u)), s->stats.quiet_releases);
        }
    }
    /* Evidence for a source that keeps sounding with no input at all (a
     * held tone at the prompt): named once per input-free stretch. */
    if (input) { s->sounding = 0; s->held_logged = false; }
    else if (raw_peak && s->sounding < VM_HELD_FRAMES) s->sounding += frames;
    if (!s->held_logged && s->sounding >= VM_HELD_FRAMES) {
        s->held_logged = true; s->stats.held_records++;
        klog_periodic("[vm-audio] vm=%u gen=%u held=sound dsp=%s synth=%s rising=%u raw_peak=%u",
                      s->key.id, s->key.generation, dsp, synth ? "held" : "silent", (unsigned)rising, raw_peak);
    }
}
static void render(struct vm_slot *s, uint32_t token, uint32_t epoch, int64_t (*sums)[2], unsigned frames, uint64_t output, uint64_t played)
{
    s->probe_allow = !s->probe_jitter || g_ticks >= s->probe_next;
    if (s->probe_jitter && s->probe_allow) {
        /* A callback observes a deadline up to one quantum (6 ms rounded)
         * later. Reserve that margin inside the declared 20 ms schedule. */
        static const unsigned gaps[] = {14, 1, 7, 13};
        uint64_t gap = g_ticks - s->probe_last;
        if (gap > s->probe_gap_max) s->probe_gap_max = gap > UINT32_MAX ? UINT32_MAX : (uint32_t)gap;
        s->probe_last = g_ticks;
        s->probe_next = g_ticks + gaps[s->probe_step++ % ARRAY_SIZE(gaps)];
    }
    struct dosvm_audio_info info;
    if (!dosvm_audio_info(s->key, &info)) { revoke(s, epoch); return; }
    synth_volume(s, &info);
    uint64_t now = info.clock;
    uint64_t queued = output > played ? output - played : 0;
    unsigned lead_periods = audio.lead_periods ? audio.lead_periods : AUDIO_VM_LEAD;
    unsigned lead_frames = lead_periods * AUDIO_QUANTUM * AUDIO_RATE / audio_output_rate();
    uint64_t latency = lead_frames + AUDIO_VM_FLOOR;
    unsigned max_queued = (lead_periods + 1) * AUDIO_QUANTUM * AUDIO_RATE / audio_output_rate();
    if (queued > max_queued) queued = max_queued;
    uint64_t target = now + queued > latency ? now + queued - latency : 0;
    if (s->recover_anchor) {
        if (!s->anchored) {
            /* A startup halt can precede the first source render. Its
             * oldest queued PCM/event is still unconsumed, even if the VM
             * clock advanced during stop/reset. Anchor before that data. */
            struct dosvm_audio_block b;
            int got = peek(s, token, &b);
            if (got >= 0 && b.frames > b.offset) {
                uint64_t first = b.start + timeline_div((uint64_t)b.offset * VM_HZ, b.rate ? b.rate : 1, 0);
                if (first < target) target = first;
            }
            if (!s->ev_count) {
                int n = dosvm_audio_events(s->key, token, s->ev, VM_EVENTS);
                if (n < 0) { revoke(s, epoch); return; }
                s->ev_head = 0; s->ev_count = (unsigned)n;
            }
            if (s->ev_count && s->ev[s->ev_head].clock < target) target = s->ev[s->ev_head].clock;
            s->next_t = target; s->anchored = true;
        }
        /* Stop/reset and silence priming advance physical output, not this
         * source. Preserve the window, rational phase, events and next_t;
         * account for the inserted silence as latency instead of dropping
         * source frames to chase the VM clock. A pending mixed quantum was
         * already consumed and will be published exactly once by service. */
        uint64_t lead = now + queued > s->next_t ? now + queued - s->next_t : 0;
        if (lead > latency + s->recovery_latency) s->recovery_latency = lead - latency;
        s->rendered_to = output; s->stats.reanchors++;
    }
    s->recover_anchor = false;
    if (s->anchored && s->rendered_to != output) s->recovery_latency = 0; /* ordinary idle arrival */
    latency += s->recovery_latency;
    target = now + queued > latency ? now + queued - latency : 0;
    if (!s->anchored || s->rendered_to != output) {
        /* First quantum, or the output was not rendered for this source
         * (transport restarted): re-anchor, never moving back in time. */
        if (s->anchored) s->stats.reanchors++;
        if (!s->anchored || target > s->next_t) s->next_t = target;
        s->anchored = true; s->hold = 0;
    }
    int64_t lead = (int64_t)(now + queued) - (int64_t)s->next_t;
    if (lead > (int64_t)(latency + AUDIO_VM_SKIP_BAND)) {
        uint64_t skip = (uint64_t)lead - latency;
        skip_to(s, token, s->next_t + skip);
        if (s->state == AUDIO_VM_FREE) return;
        s->stats.skips++; s->stats.skipped_frames += skip;
        lead = latency;
    }
    int64_t lag = (int64_t)now - (int64_t)s->next_t;
    if (!s->hold && (lag < (int64_t)AUDIO_VM_FLOOR || lead < (int64_t)(latency - AUDIO_VM_HOLD_BAND))) {
        int64_t need = (int64_t)latency - lead, floor = (int64_t)AUDIO_VM_FLOOR - lag;
        if (floor > need) need = floor;
        if (need > 0) { s->hold = (uint32_t)need; s->stats.holds++; }
    }
    /* Report effective source latency, including its bounded common shift. */
    lead += s->stats.delay_frames; lag += s->stats.delay_frames;
    s->quantum_t = s->next_t;
    if (!s->stats.rendered || lead < s->stats.lead_min) s->stats.lead_min = (int32_t)lead;
    if (!s->stats.rendered || lead > s->stats.lead_max) s->stats.lead_max = (int32_t)lead;
    if (!s->stats.rendered || lag < s->stats.lag_min) s->stats.lag_min = (int32_t)lag;
    s->stats.lead = (int32_t)lead; s->stats.lag = (int32_t)lag;

    memset(pcm_buf, 0, frames * 2 * sizeof(pcm_buf[0]));
    memset(opl_buf, 0, frames * 2 * sizeof(opl_buf[0]));
    unsigned i = 0;
    while (i < frames && s->state != AUDIO_VM_FREE && s->epoch == epoch && !s->paused) {
        if (s->hold) {
            /* Output silence without consuming timeline; OPL voices keep sounding. */
            unsigned n = s->hold < frames - i ? s->hold : frames - i;
            fm_render(s,&opl_buf[i*2],n);
            s->hold -= n; s->stats.hold_frames += n; i += n;
            continue;
        }
        /* A PCM window can end at this cursor. Discover its late successor
         * before applying an OPL write due at the same position; otherwise
         * a zero-length PCM chunk would commit that write before the shift. */
        if (s->stream && s->idx >= s->win_first + s->win_count) {
            fill(s, token);
            if (s->idx >= s->win_first + s->win_count) {
                s->stream = false;
                s->starving = s->seg_known || (info.active && !info.paused && !s->gap_ahead);
            }
        }
        if (s->state == AUDIO_VM_FREE || s->epoch != epoch || s->paused) break;
        uint64_t future = UINT64_MAX;
        int started = s->stream ? START_DATA : stream_start(s, token, s->next_t, &future);
        uint64_t next = events_due(s, token);
        unsigned n = frames - i;
        if (next - s->next_t < n) n = (unsigned)(next - s->next_t);
        if (started == START_FUTURE && future - s->next_t < n) n = (unsigned)(future - s->next_t);
        n = pcm_render(s, token, &info, &pcm_buf[i * 2], n);
        fm_render(s,&opl_buf[i*2],n);
        s->next_t += n; i += n;
    }
    if (s->state == AUDIO_VM_FREE || s->epoch != epoch || s->paused) return;
    s->rendered_to = output + frames;
    s->stats.rendered += frames;

    /* The source's own samples, before the CT1745, source and master
     * gains: a muted or turned-down source still counts as sounding, so
     * raising the level again needs no new guest input. */
    uint32_t raw_peak = 0;
    for (unsigned k = 0; k < frames * 2; k++) {
        int32_t a = pcm_buf[k], b = opl_buf[k];
        uint32_t m = (uint32_t)(a < 0 ? -(int64_t)a : a), o = (uint32_t)(b < 0 ? -(int64_t)b : b);
        if (m > raw_peak) raw_peak = m;
        if (o > raw_peak) raw_peak = o;
    }
    bool sound = mix_samples(s, &info, sums, frames);
    if (sound && dosvm_sound_played) dosvm_sound_played(s->key);
    source_activity(s, &info, raw_peak, frames);
}
static void vm_mix_48(int64_t (*sums)[2], unsigned frames, uint64_t output, uint64_t played)
{
    if (frames > AUDIO_QUANTUM) frames = AUDIO_QUANTUM;
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) {
        struct vm_slot *s = &vm_slots[i];
        if (!template_ready) return; /* no source was attached yet */
        uint32_t f = irq_save();
        uint8_t state = s->state;
        uint32_t epoch = s->epoch, token = s->token;
        if (state == AUDIO_VM_PENDING) s->state = AUDIO_VM_ACTIVE;
        irq_restore(f);
        if (state == AUDIO_VM_FREE) { midi_release(s);s->live_epoch = 0; s->busy = false; continue; }
        if (s->live_epoch != epoch) {
            bool recover = s->recover_anchor;
            slot_reset(s, epoch); s->recover_anchor = recover;
            if (s->restore_registers && !s->paused) opl_resync(s);
        }
        if (s->paused) continue;
        render(s, token, epoch, sums, frames, output, played);
    }
}
/* The VM DSP/events and integer OPL chip keep their 48 kHz timebase on a
 * 44.1 kHz physical backend. Convert the accumulated VM source with a
 * persistent rational phase and two cached lookahead frames. Native streams
 * already convert directly to the effective output rate in mixer.c. */
static uint64_t vm_rate_next;
static uint64_t vm_rate_first;
static uint32_t vm_rate_phase;
static unsigned vm_rate_cached;
static uint32_t vm_rate_epoch;
static bool vm_rate_recover;
void audio_vm_reanchor(void)
{
    if (!vm_storage) return;
    /* Same serialized refill worker as vm_mix_48. No source is consumed. */
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) {
        struct vm_slot *s = &vm_slots[i];
        if (s->state != AUDIO_VM_FREE)
            s->recover_anchor = true;
    }
    vm_rate_recover = true;
}
/* Private probe seam, intentionally absent from the native API/ABI. The
 * worker owns queue reads; the controller changes only this per-VM gate. */
unsigned audio_vm_probe_jitter(struct dosvm_key key, bool enabled)
{
    if (!vm_storage) return 0;
    if (!key.id || key.id > DOSVM_LIMIT) return 0;
    unsigned max = 0;
    uint32_t f = irq_save();
    struct vm_slot *s = &vm_slots[key.id - 1];
    if (s->key.generation == key.generation && s->state != AUDIO_VM_FREE) {
        max = s->probe_gap_max;
        s->probe_jitter = enabled; s->probe_allow = !enabled;
        s->probe_next = g_ticks + 14; s->probe_step = 1;
        if (enabled) { s->probe_last = g_ticks; s->probe_gap_max = 0; }
    }
    irq_restore(f);
    return max;
}
void audio_vm_mix(int64_t (*sums)[2], unsigned frames)
{
    if (!vm_storage) return;
    for (unsigned i = 0; i < DOSVM_LIMIT; i++)
        memset(vm_slots[i].pending_proof, 0, sizeof(vm_slots[i].pending_proof));
    if (frames > AUDIO_QUANTUM) frames=AUDIO_QUANTUM;
    unsigned rate=audio_output_rate();
    if (vm_rate_recover) {
        /* Keep the 44.1 kHz converter's already rendered lookahead too. */
        if (rate == 44100) vm_rate_first = timeline_div(audio.output * VM_HZ, rate, 0);
        vm_rate_next = audio.output; vm_rate_recover = false;
    }
    if (rate==VM_HZ) { vm_rate_cached=0; vm_mix_48(sums,frames,audio.output,audio.played_output); return; }
    /* Only the directed 44.1 kHz and 48 kHz physical rates are admitted. */
    if (rate!=44100 || !frames) return;
    uint32_t phase;
    uint64_t first=timeline_div(audio.output*VM_HZ,rate,&phase);
    bool continuous=vm_rate_next==audio.output && vm_rate_epoch==rate_epoch;
    if (continuous) { first=vm_rate_first; phase=vm_rate_phase; }
    unsigned count=(phase+(frames-1)*VM_HZ)/rate+2;
    uint64_t queued=audio.output>audio.played_output ?
        timeline_div((audio.output-audio.played_output)*VM_HZ,rate,0) : 0;
    uint64_t played=first>queued ? first-queued : 0;
    if (!continuous) vm_rate_cached=0;
    memset(vm_rate_samples,0,sizeof(vm_rate_samples));
    for (unsigned i=0;i<vm_rate_cached;i++) for (unsigned c=0;c<2;c++) vm_rate_samples[i][c]=vm_rate_cache[i][c];
    for (unsigned i=vm_rate_cached;i<count;) {
        unsigned take=count-i; if (take>AUDIO_QUANTUM) take=AUDIO_QUANTUM;
        vm_mix_48(vm_rate_samples+i,take,first+i,played); i+=take;
    }
    unsigned index=0;
    for (unsigned i=0;i<frames;i++) {
        for (unsigned c=0;c<2;c++) {
            int32_t a=(int32_t)vm_rate_samples[index][c], b=(int32_t)vm_rate_samples[index+1][c];
            sums[i][c]+=mix_interpolate(a,b,phase,rate);
        }
        phase+=VM_HZ; index+=phase/rate; phase%=rate;
    }
    vm_rate_cached=count-index;
    for (unsigned i=0;i<vm_rate_cached;i++) for (unsigned c=0;c<2;c++) vm_rate_cache[i][c]=(int32_t)vm_rate_samples[index+i][c];
    vm_rate_next=audio.output+frames; vm_rate_epoch=rate_epoch;
    vm_rate_first=first+index; vm_rate_phase=phase;
}
void audio_vm_tap(const struct audio_frame *out, unsigned frames)
{
    if (!vm_storage) return;
    bool attached = false;
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) if (vm_slots[i].state != AUDIO_VM_FREE) attached = true;
    if (!attached) return;
    for (unsigned k = 0; k < frames;) {
        unsigned end = frames - k > 16 ? k + 16 : frames;
        uint32_t f = irq_save();
        for (; k < end; k++) {
            tap_frame(&ring, out[k].left, out[k].right);
            level_peak(&ring_level.pending[0], out[k].left);
            level_peak(&ring_level.pending[0], out[k].right);
        }
        irq_restore(f);
    }
}
bool audio_vm_attached(void)
{
    if (!vm_storage) return false;
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) if (vm_slots[i].state != AUDIO_VM_FREE) return true;
    return false;
}
void audio_vm_published(void)
{
    if (!vm_storage) return;
    uint32_t f = irq_save();
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) {
        struct vm_slot *s = &vm_slots[i];
        if (s->state == AUDIO_VM_ACTIVE && s->live_epoch == s->epoch) {
            s->published++; level_publish(&s->level);
        }
    }
    level_publish(&ring_level);
    irq_restore(f);
}
void audio_vm_diagnostic(struct dosvm_key key, struct audio_vm_diagnostic *out)
{
    uint32_t f = irq_save();
    *out = (struct audio_vm_diagnostic){ .rate=audio_output_rate(), .ready=audio.ready,
        .refill_us=audio.max_service_us, .refill_gap_us=audio.max_service_gap_us,
        .error=audio.error, .fifo=audio.fifo, .halts=audio.halts, .running=audio.running,
        .master={audio.master.left, audio.master.right}, .master_muted=audio.master.mute,
        .master_in_codec=audio.master_in_codec };
    if (vm_storage && key.id && key.id <= DOSVM_LIMIT) {
        const struct vm_slot *s = &vm_slots[key.id - 1];
        if (s->key.generation == key.generation && s->state != AUDIO_VM_FREE) {
            out->attached = true; out->published = s->published;
            out->pcm = s->stats.pcm.frames; out->opl = s->stats.opl.frames; out->starved = s->stats.starved;
            memcpy(out->late_hist, s->stats.late_hist, sizeof(out->late_hist));
            out->late_frames = s->stats.late_frames;
            out->drop_runs = s->stats.drop_runs; out->drop_last = s->stats.drop_last;
            out->drop_max = s->stats.drop_max; out->delay_frames = s->stats.delay_frames;
            out->lag = s->stats.lag; out->lag_min = s->stats.lag_min;
            out->lead = s->stats.lead; out->lead_min = s->stats.lead_min; out->lead_max = s->stats.lead_max;
            out->drop_lag = s->stats.drop_lag; out->drop_lag_min = s->stats.drop_lag_min;
            out->drop_lead = s->stats.drop_lead; out->drop_lead_min = s->stats.drop_lead_min;
            out->drop_lead_max = s->stats.drop_lead_max;
            out->muted = s->muted; out->gain[0] = s->gain[0]; out->gain[1] = s->gain[1];
            out->level_at = s->level.at;
            out->pcm_peak = s->level.last[0]; out->opl_peak = s->level.last[1]; out->mix_peak = s->level.last[2];
            out->ring_peak = ring_level.last[0];
        }
    }
    irq_restore(f);
}
/* fx-dosaudioidle: a released (or not yet rendered) source starts again on
 * queued input only. An armed DSP or synth state is no input: a transfer
 * paused by D0h or stalled on a masked DMA channel queues nothing, and
 * counting it restarted the transport for ever (start, idle-stop, start). */
static bool queued_input(const struct dosvm_audio_info *info)
{ return info->pcm_queued || info->blocks_queued || info->events_queued; }
/* Public diagnostics must only observe; do not revoke tokens or arm wakeups. */
unsigned audio_vm_playing_count(void)
{
    if (!vm_storage) return 0;
    unsigned count = 0;
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) {
        struct vm_slot *s = &vm_slots[i];
        if (s->state == AUDIO_VM_FREE || s->paused) continue;
        if (s->busy && s->live_epoch == s->epoch) { count++; continue; }
        struct dosvm_audio_info info;
        if (dosvm_audio_info(s->key, &info) && queued_input(&info)) count++;
    }
    return count;
}
bool audio_vm_playing(void) { return audio_vm_playing_count() != 0; }
bool audio_vm_active(void)
{
    if (!vm_storage) return false;
    bool any = false;
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) {
        struct vm_slot *s = &vm_slots[i];
        if (s->state == AUDIO_VM_FREE) continue;
        /* The refill worker owns physical MIDI cleanup, including an idle
         * transport woken solely to silence a suspended VM. */
        if (s->paused) {
            if (s->live_epoch != s->epoch) slot_reset(s, s->epoch);
            continue;
        }
        if (s->restore_registers && s->live_epoch != s->epoch) { any = true; continue; }
        if (s->busy && s->live_epoch == s->epoch) { any = true; continue; }
        /* A revoked token (another consumer, such as the f3 probe, attached)
         * ends the source here: its queue is not ours to play. */
        if (dosvm_audio_events(s->key, s->token, 0, 0) < 0) { revoke(s, s->epoch); continue; }
        struct dosvm_audio_info info;
        if (dosvm_audio_info(s->key, &info) && queued_input(&info)) any = true;
    }
    kick_armed = !any; /* an idle worker is woken once by the next VM tick with queued audio */
    return any;
}

/* Backend acceptance is separate from mixing: refused/retried publications
 * cannot advance these counters. A sink is shared with other VM/native audio;
 * component projections prevent another source from hiding mute/drop faults. */
void audio_vm_delivered(const struct audio_frame *frames, unsigned count)
{
    if (!audio_vm_attached()) return;
    struct dosproof_energy sink = {0};
    for (unsigned k = 0; k < count; k++) proof_frame(&sink, frames[k].left, frames[k].right);
    uint32_t f = irq_save();
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) {
        struct vm_slot *s = &vm_slots[i];
        if (s->state != AUDIO_VM_ACTIVE || s->live_epoch != s->epoch) continue;
        proof_add(&s->proof.pcm, &s->pending_proof[0]);
        proof_add(&s->proof.opl, &s->pending_proof[1]);
        memset(s->pending_proof, 0, sizeof(s->pending_proof));
        proof_add(&s->proof.sink, &sink);
        s->proof.starved = s->stats.starved;
        s->proof.fifo = audio.fifo; s->proof.halts = audio.halts;
        s->proof.rate = audio_output_rate();
    }
    irq_restore(f);
}
bool audio_vm_output(struct dosvm_key key, struct dosproof_output *out)
{
    if (!vm_storage) return false;
    uint32_t f = irq_save();
    bool valid = key.id && key.id <= DOSVM_LIMIT;
    struct vm_slot *s = valid ? &vm_slots[key.id - 1] : 0;
    valid = valid && s->key.generation == key.generation && s->state != AUDIO_VM_FREE;
    if (valid) *out = s->proof;
    irq_restore(f); return valid;
}
static void output_log(void *arg)
{
    struct output_snapshot *pending = arg;
    unsigned slot = (unsigned)(pending - output_snapshots);
    uint32_t f = irq_save();
    struct output_snapshot snapshot = *pending;
    pending->queued = false;
    irq_restore(f);
    struct dosproof_output out = snapshot.out;
    struct dosvm_key key = snapshot.key;
    const struct dosproof_energy *paths[] = {&out.pcm, &out.opl, &out.sink};
    const char *names[] = {"pcm", "opl", "sink"};
    void (*publish)(const char *, ...) = snapshot.disk ? klog_periodic : klog_wire;
    for (unsigned i = 0; i < 3; i++) {
        f = irq_save();
        bool valid = vm_slots[slot].state != AUDIO_VM_FREE && vm_slots[slot].epoch == snapshot.epoch;
        irq_restore(f);
        if (!valid) return;
        const struct dosproof_energy *e = paths[i];
        /* Bounded whole-record admission, with explicit accounting in
         * serial_stats.periodic_dropped. Never wait on UART transport. */
        publish("[dos-output] vm=%u gen=%u path=%s frames=%llu energy=%llu,%llu nonzero=%llu,%llu rate=%u starved=%llu fifo=%llu halts=%llu",
             key.id, key.generation, names[i], (unsigned long long)e->frames,
             (unsigned long long)e->energy[0], (unsigned long long)e->energy[1],
             (unsigned long long)e->nonzero[0], (unsigned long long)e->nonzero[1], out.rate,
             (unsigned long long)out.starved, (unsigned long long)out.fifo, (unsigned long long)out.halts);
        if (i < 2) kwork_yield();
    }
}
void audio_vm_output_poll(void)
{
    if (!vm_storage) return;
    /* Do not turn an accidental IRQ/trap caller into serial I/O. The normal
     * caller is the vm-clock task, after all IRQ-off device sections. */
    uint32_t f = irq_save(); irq_restore(f);
    if (!(f & (1u << 9))) return;
    for (unsigned i = 0; i < DOSVM_LIMIT; i++) {
        f = irq_save();
        struct vm_slot *s = &vm_slots[i];
        struct output_snapshot *pending = &output_snapshots[i];
        if (!pending->queued && s->state != AUDIO_VM_FREE && g_ticks >= s->proof_log) {
            /* A snapshot a second on the serial wire: the acceptance suite's
             * dos_output.py freshness gate reads it, and acc-t23 boots as a
             * normal PC, without a selected run (fx-accdos). fx-t23logs D2:
             * the boot log gets one a minute outside a selected run
             * (cumulative counters: nothing is lost), every one inside. */
            bool disk = rec_active() || g_ticks >= s->proof_disk;
            *pending = (struct output_snapshot){ .out = s->proof, .key = s->key, .epoch = s->epoch, .queued = true, .disk = disk };
            if (kwork_queue(output_log, pending)) {
                s->proof_log = g_ticks + 1000;
                if (disk) s->proof_disk = g_ticks + 60000;
            } else pending->queued = false; /* counted by kwork; retry next tick */
        }
        irq_restore(f);
    }
}
