/* fx-midisf: private renderer of the CiukiOS Wavetable Synth, owned by the
 * desktop's MIDI worker (midi_runtime.c). SPDX-License-Identifier: MIT */
#ifndef CIUKI_MIDI_SYNTH_H
#define CIUKI_MIDI_SYNTH_H
#include "soundfont.h"
#include <ciuki/abi.h>
#define MS_RATE 22050u      /* Windows 98 SW synth default output rate */
#define MS_VOICES 32u       /* polyphony limit (MIDIOUTCAPS wVoices) */
#define MS_MIN_VOICES 8u    /* the CPU guard never sheds below this */
#define MS_BLOCK 256u       /* frames per render call, 11.6 ms */
/* cap: the current soft polyphony limit (MS_MIN_VOICES..MS_VOICES). */
struct ms_cost { uint64_t frames, voice_frames, render_ns, overruns; unsigned voices, steals, cap; };
struct ms_engine;
struct ms_engine *ms_create(void);
void ms_destroy(struct ms_engine *);
int ms_load(struct ms_engine *, const void *, unsigned, uint64_t available);
void ms_options(struct ms_engine *, const struct sf_options *);
void ms_event(struct ms_engine *, const struct ciuki_synth_event *);
/* Interleaved S16 stereo at MS_RATE, at most MS_BLOCK frames; 0 when silent. */
unsigned ms_render(struct ms_engine *, int16_t *, unsigned);
void ms_account(struct ms_engine *, uint64_t nanoseconds, unsigned frames);
void ms_cost(const struct ms_engine *, struct ms_cost *);
/* Sounding voices plus one while an effect tail decays. */
unsigned ms_active(const struct ms_engine *);
/* The desktop's MIDI worker thread (midi_runtime.c). */
void desk_midi_start(void);
#endif
