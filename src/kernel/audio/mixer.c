/* Integer rational interpolation, sum then master gain then saturation.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/audio.h>
#include <ciuki/task.h>
#include "../probes/play_observer.h"
#pragma weak play_runtime_audio_pid
#pragma weak play_runtime_pcm
#pragma weak play_runtime_stream
/* f1-101: the scheduler side lives in task.c; host audio harnesses that do
 * not link the scheduler see null hooks. */
#pragma weak sched_audio_producer
#pragma weak sched_audio_lead
#pragma weak audio_midi_mix
#pragma weak audio_midi_active
struct audio_state audio;
/* f4-05 DOS VM sources (audio/vm_source.c); weak so host harnesses that link
 * only the native mixer keep working. */
extern void audio_vm_mix(int64_t (*sums)[2], unsigned frames) __attribute__((weak));
extern void audio_vm_tap(const struct audio_frame *out, unsigned frames) __attribute__((weak));
static int16_t saturate(int64_t value)
{
    return value > 32767 ? 32767 : value < -32768 ? -32768 : (int16_t)value;
}
/* S16 delta * rational phase fits unsigned 32 bits: 65535 * 47999.
 * Apply the sign after division to retain C's truncation toward zero. */
static int32_t interpolate(int16_t a, int16_t b, unsigned phase, unsigned rate)
{
    int32_t delta = (int32_t)b - a;
    uint32_t magnitude = (uint32_t)(delta < 0 ? -delta : delta);
    int32_t step = (int32_t)(magnitude * phase / rate);
    return a + (delta < 0 ? -step : step);
}
/* Catmull-Rom, Q10 phase, Horner form. Coefficients are at most 8*32768;
 * every product fits signed 32 bits. Division preserves signed truncation.
 * Clamp edge taps at producer boundaries, retain history across ring wrap. */
static int32_t cubic(int16_t p, int16_t a, int16_t b, int16_t c, unsigned phase)
{
    int32_t t = (int32_t)(phase * 1024u / AUDIO_RATE);
    int32_t v = (-(int32_t)p + 3*(int32_t)a - 3*(int32_t)b + c) * t / 1024;
    v = (v + 2*(int32_t)p - 5*(int32_t)a + 4*(int32_t)b - c) * t / 1024;
    v = (v - p + b) * t / 1024;
    return a + v / 2;
}
static int16_t master_sample(int64_t value, unsigned gain)
{
    if (!gain) return 0;
    if (gain == 100) return saturate(value);
    /* Outside these limits every nonzero percentage already saturates.
     * Inside, value * gain fits int32 even with amplified VM sums. */
    if (value > 3276700) return 32767;
    if (value < -3276800) return -32768;
    return saturate((int32_t)value * (int32_t)gain / 100);
}
static void mixer_retire(struct audio_stream *s, unsigned rate)
{
    s->previous = *audio_frame_at(s, s->head); s->have_previous = true;
    s->phase-=rate; s->head=(s->head+1)%AUDIO_RING; s->queued--; s->consumed++;
    if (s->draining && !s->drain_latched && s->consumed+s->discarded>=s->drain_goal) {
        s->drain_output=s->last_output; s->drain_latched=true;
    }
}
static int64_t sums[AUDIO_QUANTUM][2];
/* Test observer: the observed process's gain-adjusted contribution only.
 * Serialized with the existing mixer, never allocated in a service turn. */
static int64_t observed_sums[AUDIO_QUANTUM][2], observed_midi_before[AUDIO_QUANTUM][2];
void audio_mix_endpoint(struct audio_frame *out,unsigned frames,unsigned endpoint,unsigned output_rate,uint64_t frame_base,bool hardware)
{
    if (frames > AUDIO_QUANTUM) frames = AUDIO_QUANTUM;
    uint32_t observed_pid=play_runtime_audio_pid ? play_runtime_audio_pid() : 0;
    uint32_t observed_active[8]={0},observed_audible[8]={0};
    unsigned observed_starved=0;
    if (observed_pid) memset(observed_sums,0,frames*sizeof(observed_sums[0]));
    memset(sums, 0, frames * sizeof(sums[0]));
    for (unsigned slot = 0; slot < AUDIO_STREAMS; slot++) {
        struct audio_stream *s = audio.streams[slot];
        if (!s || !s->started || s->playback_endpoint!=endpoint) continue;
        if (observed_pid && s->sound_pid==observed_pid && play_runtime_stream)
            play_runtime_stream(s->generation,s->rate,s->channels);
        if (s->midi) {
            bool own=observed_pid && s->sound_pid==observed_pid;
            bool midi_live=own && audio_midi_active && audio_midi_active(s);
            if (own) memcpy(observed_midi_before,sums,frames*sizeof(sums[0]));
            if (audio_midi_mix) audio_midi_mix(s,sums,frames);
            if (own) for (unsigned i=0; i<frames; i++) {
                int64_t l=sums[i][0]-observed_midi_before[i][0], r=sums[i][1]-observed_midi_before[i][1];
                observed_sums[i][0]+=l; observed_sums[i][1]+=r;
                if (midi_live || l || r) observed_active[i/32]|=1u<<(i%32);
            }
            if (audio_sound_played && audio_midi_active && audio_midi_active(s))
                audio_sound_played(s->sound_pid,s->sound_window,
                    s->sound_kind ? s->sound_kind : CIUKI_SOUND_NATIVE,s->sound_flags);
            continue;
        }
        bool starved = false, played = false;
        for (unsigned i = 0; i < frames; i++) {
            /* Downsampling can owe a second source-frame advance when a
             * short producer batch ran empty. Settle it before interpolation. */
            while (s->phase>=output_rate && s->queued) mixer_retire(s,output_rate);
            bool tail = s->draining && s->consumed + s->discarded + s->queued <= s->drain_goal;
            if (!s->queued || (s->phase && s->queued == 1 && !tail)) {
                if (!s->draining || s->consumed + s->discarded < s->drain_goal) starved = true;
                continue;
            }
            struct audio_frame a = *audio_frame_at(s, s->head);
            played = true;
            int32_t l = a.left, r = a.right;
            if (s->phase) {
                struct audio_frame b = s->queued > 1 ? *audio_frame_at(s, (s->head + 1) % AUDIO_RING) : a;
                if (s->rate == 44100 && output_rate == AUDIO_RATE && !audio.linear_resampling) {
                    struct audio_frame p = s->have_previous ? s->previous : a;
                    struct audio_frame c = s->queued > 2 ? *audio_frame_at(s, (s->head + 2) % AUDIO_RING) : b;
                    l = cubic(p.left, a.left, b.left, c.left, s->phase);
                    r = cubic(p.right, a.right, b.right, c.right, s->phase);
                } else {
                    l = interpolate(a.left, b.left, s->phase, output_rate);
                    r = interpolate(a.right, b.right, s->phase, output_rate);
                }
            }
            int32_t mixed_l=(l * (int32_t)s->gain[0] / 100) * (int32_t)audio_source_gain(s->source, 0) / 100;
            int32_t mixed_r=(r * (int32_t)s->gain[1] / 100) * (int32_t)audio_source_gain(s->source, 1) / 100;
            sums[i][0] += mixed_l; sums[i][1] += mixed_r;
            if (observed_pid && s->sound_pid==observed_pid) {
                observed_sums[i][0]+=mixed_l; observed_sums[i][1]+=mixed_r;
                observed_active[i/32]|=1u<<(i%32);
            }
            s->last_output = frame_base + i + 1;
            s->phase += s->rate;
            while (s->phase >= output_rate && s->queued) mixer_retire(s,output_rate);
        }
        if (played && audio_sound_played)
            audio_sound_played(s->sound_pid,s->sound_window,
                s->sound_kind ? s->sound_kind : CIUKI_SOUND_NATIVE,s->sound_flags);
        if (starved) {
            s->starvation++;
            if (observed_pid && s->sound_pid==observed_pid) observed_starved++;
        }
        audio_stream_lead(s); /* f1-101: the mixer reports the lead it really has */
        kwait_wake_io(&s->changed);
    }
    if (!endpoint && audio_vm_mix) audio_vm_mix(sums, frames); /* every admitted VM, focused or not */
    unsigned left = hardware && audio.master.left ? 100 : audio.master.left;
    unsigned right = hardware && audio.master.right ? 100 : audio.master.right;
    for (unsigned i = 0; i < frames; i++) {
        out[i].left = audio.master.mute ? 0 : master_sample(sums[i][0], left);
        out[i].right = audio.master.mute ? 0 : master_sample(sums[i][1], right);
    }
    if (observed_pid && play_runtime_pcm) {
        for (unsigned i=0; i<frames; i++) {
            /* Actual resampled contribution after stream/source/master gain.
             * Require nonzero final output too (cross-source cancellation). */
            if (!audio.master.mute && (out[i].left || out[i].right) &&
                (master_sample(observed_sums[i][0],audio.master.left) ||
                 master_sample(observed_sums[i][1],audio.master.right)))
                observed_audible[i/32]|=1u<<(i%32);
        }
        play_runtime_pcm(frame_base,frames,observed_active,observed_audible,observed_starved);
    }
    if (!endpoint && audio_vm_tap) audio_vm_tap(out, frames);
}
void audio_mix(struct audio_frame *out,unsigned frames)
{
    if(frames>AUDIO_QUANTUM)frames=AUDIO_QUANTUM;
    audio_mix_endpoint(out,frames,0,audio_output_rate(),audio.output,audio.master_in_codec || audio.master_in_hardware);
    audio.output+=frames;
}
/* f1-101: lead in output frames, from the mixer's own queue. A draining,
 * stopped or failed stream has no producer to hurry. */
void audio_stream_lead(struct audio_stream *s)
{
    uint32_t rate = s->rate ? s->rate : AUDIO_RATE;
    uint32_t lead = s->queued * audio_stream_output_rate(s) / rate; /* <= 2048 * 48000 */
    bool live = s->started && !s->draining && audio.ready && !audio.error;
    uint32_t target = s->producer_target ? s->producer_target : AUDIO_PRODUCER_TARGET;
    bool behind = live && audio_producer_behind(s->producer_behind, lead,
                                               target - AUDIO_QUANTUM, target);
    if (behind == s->producer_behind) return;
    s->producer_behind = behind;
    if (sched_audio_lead) sched_audio_lead(s, behind);
}
int audio_stream_producer_target(struct audio_stream *s, uint32_t output_frames)
{
    if (output_frames <= AUDIO_QUANTUM ||
        output_frames > AUDIO_RING * audio_stream_output_rate(s) / s->rate) return -EINVAL;
    if (s->configured || s->midi) return -EBUSY;
    s->producer_target = output_frames;
    return 0;
}
void audio_stream_producer(struct audio_stream *s, struct task *t, unsigned role)
{
    if (!s || !t || !sched_audio_producer) return;
    sched_audio_producer(s, t, role);
    /* A source that was already behind before this producer registered. */
    if (s->producer_behind && sched_audio_lead) sched_audio_lead(s, true);
}
