# fx-opl3-adaptive: exact FM while the CPU allows it, light FM while a game needs it

- **Directive:** `docs/directives/fx-opl3-adaptive.md` (owner decision 2026-11-10, "Leggera, automatica").
- **Date:** 2026-11-10. Host evidence only; QEMU and hardware evidence belongs to the lead.
- **Hardware figure (directive):** on the AC'97 laptop without an FM chip the software OPL3 costs
  about 8.5 % of the CPU continuously in Duke3D (audio refill); Doom and Warcraft II use the same path.

## Sources

| Source | What it settles |
| --- | --- |
| `third_party/vsbhda/source-75fa4bb.tar.gz`, `src/DBOPL.CPP` `Chip::Setup(rate)` (pinned, unmodified DOSBox DBOPL) | DBOPL computes every rate-dependent value (`freqMul`, `linearRates`, `attackRates`, `lfoAdd`, `noiseAdd`) from `OPLRATE / rate`; the synthesis itself is rate-independent. Running it at 24000 Hz is DBOPL's own supported configuration. |
| DOSBox-X `src/dosbox.cpp` (master, fetched 2026-11-10), https://github.com/joncampbell123/dosbox-x/blob/master/src/dosbox.cpp | `oplemu` help: "'compat' might provide better quality. 'nuked' is the most accurate (but the most CPU-intensive)"; `oplrate` offers 49716, 48000, 44100, 32000, 22050, 16000, 11025 Hz. |
| DOSBox-X `src/hardware/adlib.cpp` (same fetch), https://github.com/joncampbell123/dosbox-x/blob/master/src/hardware/adlib.cpp | `default`/`fast` select `DBOPL::Handler`; `compat` the older MAME-derived OPL2/OPL3; `nuked` Nuked OPL3. The mixer channel runs at `oplrate` and the mixer resamples. |
| DOSBox-X `src/hardware/dbopl.cpp`, https://github.com/joncampbell123/dosbox-x/blob/master/src/hardware/dbopl.cpp | Same `Chip::Setup` formulas as the pinned copy (`scale = original / rate`, `lfoAdd`, `freqScale`). |
| Nuked OPL3, https://github.com/nukeykt/Nuked-OPL3 | "Highly accurate Yamaha OPL3 (YMF262, CT1747) emulator", per-cycle model at the chip's 49716 Hz. |

## The established lighter methods, and the decision

1. **Nuked OPL3 vs DBOPL vs compat.** CiukiOS already runs DBOPL, the *fast* core: DOSBox-X itself
   names Nuked the most CPU-intensive and DBOPL is its fallback/fast choice. There is no lighter
   established core to switch to; `compat` (MAME-derived) is not lighter.
2. **Silent operator/channel skipping.** DBOPL already does it per LFO block (`Operator::Silent`,
   `block()` in `opl3.c`), and fx-dosaudioidle releases a silent chip altogether. Nothing left
   to gain without changing exact output.
3. **Lower envelope rate.** Inside DBOPL the envelope advances per output sample with
   rate-scaled steps; a separately lower envelope rate would be a new algorithm. Running the whole
   chip at a lower rate lowers the envelope rate with it, using DBOPL's own tuned attack tables.
4. **Lower internal rate with interpolation** (DOSBox `oplrate` below the mixer rate, the mixer
   resampling). This is the method chosen: DBOPL at **24000 Hz**, exactly half of the 48 kHz
   mixer, so every output pair is one internal sample plus one linear midpoint; no rational
   resampler, no new filter state. 24000 Hz keeps the audible FM band (Nyquist 12 kHz) and is
   above DOSBox's long-used 22050 Hz option. Lower rates (16000, 11025) would cut cymbals and
   hi-hats; not used.

Decision: **light mode = DBOPL Setup(24000) + linear interpolation to 48 kHz**; exact mode is the
existing DBOPL port at 48000 Hz, unchanged.

## Implementation

- `tests/host/test_opl3_tables.py` generates the 24000 Hz tables (`OPL3_LIGHT_LFO_ADD`,
  `OPL3_LIGHT_FREQ_SCALE`, `opl3_light_linear_rates`, `opl3_light_attack_rates`) with DBOPL's
  IEEE double formulas into `src/kernel/audio/opl3_tables.h`; the kernel stays FPU-free.
- `src/kernel/audio/opl3.c`: each operator picks its rate tables by mode. A mode change
  recomputes only the rate-dependent values (frequency increments, vibrato depth, envelope
  rates, LFO and noise steps); phases, envelope levels and states, LFO/noise positions and
  feedback history are kept.
- Interpolation: internal sample s_k lands on output frame 2k+1, frame 2k gets (s_{k-1}+s_k)/2,
  s_{-1} being the last frame output. An odd request leaves s_k pending for the next call, so
  output does not depend on chunking (vm_source renders between register events, 1..256 frames).
  A call whose channels were all skipped as silent writes zeros without interpolating.
- **Switching is a 64-frame (1.33 ms) crossfade.** The two rates model the modulator's one-sample
  delay differently (21 us vs 42 us), so on steep waveform edges the two waveforms are about one
  frame apart; a hard cut showed steps up to 1.4x the music's own largest step in a sustained-tone
  stress test. At a switch, the old mode's continuation is rendered from a copy of the chip and the
  new mode fades in over it. The copy does not see register writes inside those 1.33 ms (a note
  starting there enters with the new mode's weight). One static scratch chip serves all sources:
  the refill worker is the only caller.
- Silence proofs (fx-dosaudioidle) also count the pending frame, the light midpoint's previous
  frame and a running fade.
- **Policy** (`opl3_policy_window`, pure): one decision per 250 ms window while FM renders.
  Light after 2 consecutive windows at or above 90.0 % busy, or at once after an audio service
  deadline miss (`audio.deadlines`, the refill margin); exact again only after 8 consecutive windows
  (2 s) at or below 75.0 % busy with no miss. The 15-point gap is far larger than what the light mode
  frees (about 4 points on the hardware), so the change cannot undo itself; a flapping load changes
  the mode at most once per 8 windows.
- **Measurement:** `cpu_totals_snapshot` (the scheduler's accounting, fx-selftest2): busy =
  window cycles minus idle-class time. DOS VMs that wait in HLT, INT 16h, INT 28h or INT 2Fh 1680h
  block and so count as idle; a game that busy-loops keeps the CPU at 100 % and gets the light mode
  for as long as it runs, which is the owner's "only while a game needs the CPU". The share is
  computed without 64-bit division (i686 helpers stay out of the audio objects).
- **Log**, one line per change: `[audio] opl mode=light|exact reason=busy|deadline|idle cpu=NN.N%
  window_ms=N deadlines=N changes=N`.
- Callers: `vm_source.c` `fm_render` (each DOS VM's OPL3 and its two MPU-401 FM chips) and the
  native MIDI synthesizer `midi.c` (two chips), both in the refill worker.

## Tolerance of the light mode (documented limits, host-checked)

Against exact on the same input (General MIDI songs through the production `midi_fm.h` mapper
with the DMXOPL3 bank, 4/10/16 notes, 8 s each; sustained voices):

| Measure | Limit | Measured |
| --- | --- | --- |
| Level of every 10 ms window above -60 dB, light vs exact | within 2.0 dB | worst 1.48 dB |
| Sustained tones, 10 ms level | within 1.0 dB | 0.05 dB (1 voice), 0.71 dB (18 voices) |
| Peak level | within 15 % | 0.969-1.019 |
| Sustained-tone SNR (sample by sample) | at least 18 dB | 29.3 dB (1 voice), 20.7 dB (18 voices) |
| Song SNR (sample by sample) | reported | 13.0-15.2 dB |

The song SNR is low by nature, not by error: the modulation delay and the feedback run at a
different rate, which shifts FM timbres slightly in phase; the per-window levels, which is what is
heard as loudness and articulation, stay within 1.5 dB. Before interpolation the light mode is
**bit-exact against the pinned DBOPL C++ at Setup(24000)** (1,278,364 frames).

## Cost (host, T23 model)

Host: AMD Ryzen 7 7800X3D, clang -O2, median of 15 back-to-back exact/light pairs. The model
scales host time so the 10-note song in exact mode costs the hardware's 8.5 %; ratios are the
evidence, the scale only translates them.

| Workload | Exact ns/frame | Light ns/frame | Light/exact | Model exact | Model light |
| --- | ---: | ---: | ---: | ---: | ---: |
| 3 sustained voices | 14.3 | 8.0 | 0.55 | 1.3 % | 0.7 % |
| 9 sustained voices | 41.6 | 21.7 | 0.52 | 3.6 % | 1.9 % |
| 18 sustained voices | 81.9 | 42.2 | 0.51 | 7.2 % | 3.7 % |
| Song, 4 notes | 36.0 | 20.1 | 0.56 | 3.1 % | 1.8 % |
| Song, 10 notes | 97.5 | 52.5 | 0.53 | 8.5 % | 4.5 % |
| Song, 16 notes | 141.9 | 74.4 | 0.52 | 12.4 % | 6.5 % |

Per voice: exact about 4.6 ns per output frame on the host (0.40 % of the hardware CPU in the
model), light about 2.35 ns (0.20 %). The operator work halves exactly; the rest is the
interpolation and the per-LFO-block setup (as many blocks per second in both modes), about 2 ns per
frame, which only shows at light loads. Host limits: light/exact at most 0.55 with 6+ voices and
10+ notes ("heavy moments"), at most 0.60 at any load; three tries against host load.

## Tests

- `tests/host/audio/opl3_adaptive_test.c` (in `tests/host/audio/run.sh`, group `opl3-adaptive`):
  exact output pinned to digests of the unmodified port (3 songs, 7 voice counts); a switch to light
  and back restores the chip byte for byte; light output independent of chunking; tolerance above;
  452 switches at every chunk parity glitch-free (largest step within the fade at most 1.25x the
  music's own in 10 ms, exact- and light-only references), with a negative control (a half-cycle
  phase loss is detected); silence proofs across switches; policy hysteresis, deadline, flapping
  bound, busy-share arithmetic against the exact quotient; cost ratios.
- `tests/host/opl3_ref_test.cpp`: the same random register scripts in light mode against DBOPL C++
  `Setup(24000)`.
- `tests/host/test_opl3_tables.py`: the 24000 Hz tables against DBOPL's formulas.

## Still to observe on hardware

`[audio] opl mode=light reason=busy cpu=...` within about 0.5 s of Duke3D's start (and Doom,
Warcraft II), `mode=exact reason=idle` about 2 s after returning to an idle prompt or the desktop;
no more than a handful of changes per session; the CPU share attributed to the audio refill in the
`[cpu]` window records about halved while light; no audible click at the changes.
