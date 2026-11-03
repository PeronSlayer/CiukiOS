# fx-dosaudioidle: an audio source that only produces silence keeps the transport running

Directive: [fx-dosaudioidle](../directives/fx-dosaudioidle.md). Worktree
`wt/fx-dosaudioidle` from `wt/beta-img15` (`9ac674b5c`). Host evidence only;
no QEMU, no image.

## Evidence

The acc-t23 run `04bd83ef` on beta-img14 (std `967da7d1`), case
`acc-install-biomenace`, read in place:

- after `INSTALL.EXE` and the sound setup the DOS VM's source stops:
  `transport start` (line 1146), then `idle-stop ... sources=0` (line 1205);
- the game starts (`[dosvm-window] video ... 320x200 text=0`, line 1218).
  `[vm-audio] ... opl_writes=483 key_writes=1` (line 1227) is the first OPL
  activity. No `[vm-audio] play_dma=` record appears in the whole run, and
  ordinary boots print that record for the first DSP DMA play (fx-audioevid).
  The game used only the OPL;
- the game quits to `C:\GAME\BIOMEN>` (`640x400 text=1`, line 1647). The
  exit's `perf_port` record shows 10562 exits on 0388h and 269 on 0389h
  (status-read delays and register writes), and no DSP reset;
- `transport running ... sources=1` repeats from line 1655 to the end of the
  run. No `idle-stop` follows.

## Root cause

`src/kernel/audio/vm_source.c` kept a DOS VM source "busy", and so kept the
AC'97 transport and the refill worker running, whenever its **register
state** looked armed. It did not check whether the source still produced
sound. Three terms could never clear at a silent DOS prompt:

1. **`opl3_silent()` counted every operator.** A modulator is heard only
   through its carrier. id Software's sound manager (the engine family that
   Bio Menace uses) shuts down as follows, from
   [Wolfenstein 3-D `ID_SD.C`](https://github.com/id-Software/wolf3d/blob/master/WOLFSRC/ID_SD.C):
   - `SD_MusicOff` writes 0 to `alEffects` (BDh) and to `alFreqH+1..10`
     (B1h to BAh). This keys off the music voices and leaves their
     instruments as they were.
   - `SDL_ShutAL` keys off voice 0 and loads `alZeroInst`, which sets
     every rate to 0 (`SDL_AlSetFXInst`).

   A release rate of 0 means no release at all. In DBOPL
   (`third_party/vsbhda`, `src/DBOPL.CPP`, `Operator::UpdateRelease`, which
   sets `rateZero`) and in our port (`update_release`), the envelope never
   reaches `S_OFF`. A music modulator with RR=0 therefore stays frozen above
   `ENV_LIMIT`, while its carrier releases to `S_OFF`. The chip's output is
   exactly zero, but the old rule ("every operator off") was never true.
   [The AdLib/SB register reference](https://bochs.sourceforge.io/techspec/adlib_sb.txt)
   gives RR 0 as the slowest rate. Upstream DBOPL makes the same distinction:
   `Chip::BlockTemplate` skips a 2-op FM channel when only its *carrier* is
   `Silent()`.
2. **`info.active` counted a paused or stalled DSP.** In the same file,
   `SDL_SBStopSample` sends only `D0h` (halt DMA) and never resets the DSP.
   On the
   [Creative Sound Blaster Series Hardware Programming Guide](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/SoundBlaster.pdf)
   model, `D0h`/`D5h` pause the 8-/16-bit DMA transfer and `D4h`/`D6h`
   continue it. Only a DSP reset (write 1 then 0 to 2x6h, read AAh) or the
   end of the block (`DAh`/`D9h` exit auto-init after the current block)
   ends it. `dosvm_sb16.c` models this correctly: the transfer stays
   `active` with `paused` set. A DSP left armed on a masked DMA channel
   likewise waits for DREQ and produces nothing. The old busy rule and the
   restart rule (`audio_vm_active`, `audio_vm_playing_count`) both treated
   `info.active` as sound. A game that quits with a paused or stalled
   transfer therefore kept the transport running for as long as the VM
   lived. Bio Menace does not hit this path (no DSP play). An engine of the
   Wolfenstein 3-D class would hit it if a sample were still playing at
   quit.
3. **The restart rule had the same flaw.** Once a source was no longer
   busy, `audio_vm_active` brought it back on `info.active`. Fixing (2) in
   the busy rule alone would have caused an endless start / idle-stop cycle.

Which of (1) or (2) held Bio Menace's transport cannot be read from the
serial log, because no record names it. The run has no DSP play, so (1) is
the only path consistent with the evidence. The fix closes both, and adds
records that name the cause on the next run (see the QEMU section below).

## Decision (Windows 98 model)

Windows 98 releases a wave or synth stream when it stops producing, and
keeps the device's own state. DirectSound states it explicitly: the primary
buffer is configured "to stop if no secondary buffers are playing", because
"playing the primary buffer consumes processing overhead even if the buffer
is playing sound data with the amplitude of 0 decibels"
([IDirectSoundBuffer8::Stop](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee418151(v=vs.85))).
Only an explicit Play on the primary buffer keeps it running on silence
([IDirectSoundBuffer8::Play](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee418074(v=vs.85))).
For CiukiOS the rule is: **generated samples hold the transport; register
state alone never does, beyond a bounded time.**

### DOS VM source (`vm_source.c`, `source_activity`)

These keep the source busy:

- any queued or in-flight input: PCM blocks, queued events, an open stream,
  a timeline hold, a held direct-DAC level;
- any raw sample that is not exactly zero. "Raw" means the samples before
  the CT1745, per-source and master gains, so a muted or turned-down source
  that is still sounding keeps the transport, and raising the level needs no
  new guest input;
- an output operator in a running attack (`opl3_scan` reports it as
  `rising`). The chip can become audible without another register write.

Armed state (a DSP transfer that is running, paused or waiting for DREQ, or
a synth whose output operators can still sound) keeps the source for at most
`VM_QUIET_FRAMES` (1 s) of exact silence with no input. The transport's
existing 500 ms idle tail then stops it, so the stop happens no later than
about 1.5 s after the last sound. Stopping on exact digital silence cannot
click.

- **Restart.** A released source comes back only on queued input:
  `queued_input()`, which means PCM, blocks or events, and is the same
  condition the VM tick's `audio_vm_kick` uses. `D4h`, unmasking the DMA
  channel, or the next OPL write therefore restarts the transport through
  the ordinary re-anchoring path, the same one used after every idle-stop
  (for example after `INSTALL.EXE` in the evidence). Paused or stalled state
  alone queues nothing, so the transport cannot fall into a start /
  idle-stop cycle.
- **A held tone keeps playing.** A key-on left sounding at the prompt
  produces non-zero samples and keeps the source for as long as it sounds.
  So does a keyed-off carrier frozen at an audible level by RR=0, which is
  also what a real OPL does.
- **Evidence records** (`klog_periodic`, at most one release record per
  10 s per source):
  - `[vm-audio] vm=N gen=G release=quiet dsp=off|running|paused synth=held|silent quiet_ms=1000 releases=K`
    when the bounded rule released armed state;
  - `[vm-audio] vm=N gen=G held=sound dsp=... synth=... rising=0|1 raw_peak=P`
    once, after a source has sounded for 10 s with no input.

### OPL3 silence proof (`opl3.c`, `opl3_silent` / `opl3_scan`)

`opl3_silent` now proves that the output stays exactly zero until the next
register write. It walks the channels the way `generate_block2/3` and
`block()` render them: channels 0-8 in OPL2 mode and 0-17 in OPL3 mode,
4-op pairs as one channel, and the rhythm channels as one. It looks only at
the operators whose samples reach the output:

- the carrier in FM;
- both operators in AM;
- the 4-op outputs, as in `BlockTemplate`;
- the bass-drum carrier (and its modulator in AM), hi-hat, snare, tom-tom
  and top cymbal.

An operator counts as inaudible when `total_level + volume >= ENV_LIMIT`
(`get_sample` then returns 0, and tremolo only adds attenuation) and its
envelope cannot fall. Every state but `S_ATTACK` only raises or holds the
attenuation, and `S_ATTACK` with AR=0 holds it too. The native MIDI
synthesizer (`midi.c`, `audio_midi_active`) uses the same proof.

## Audit of the other source classes

| Class | Activity rule | Result |
| --- | --- | --- |
| DOS VM SB16 PCM / DAC | queued blocks and DAC hold | fixed: paused and stalled transfers released (above) |
| DOS VM OPL / MPU-401 FM (`midi_chip`) | register state | fixed: output-aware proof plus the bounded sample rule |
| Native mixer clients (`audio_dev.c` `native_source_count`) | `started && queued` | correct: data-driven. A client that stops writing drains and releases. Music, recorder, sounds and first-boot write only while playing |
| DOS VM CD audio (`dosvm_cdaudio.c`) | native stream, `queued` | correct: the stream drains, then ends (`stream_end`) on stop or completion |
| Native MIDI (`midi.c`) | bytes queued or `!opl3_silent` | fixed by the output-aware proof. Its FM patches use RR 3/4/8, so no frozen release |
| Win32 waveOut / DirectSound (`sdk/win32/audio`) | the winmm worker pumped rendered silence for as long as the engine was open (process lifetime) | **same defect, fixed**: `wa_idle` + worker |
| Win32 MIDI (TinySoundFont) | `e->synth` set while a MIDI out handle is open | kept running while open, as Windows' software synthesizer does. Not idle |

**Win32.** `CiukiAudioAcquire` opens the engine once per process, and
`worker_pass` refilled the native stream with rendered frames whenever the
lead dropped, with or without playing sources. A Win32 game sitting silent
in its menu, or a program that had once played a sound, therefore kept the
transport running. Now `wa_idle()` returns true when all of the following
hold:

- no source is playing unpaused (a waveOut source plays while headers are
  queued, a DirectSound buffer while Play is in effect);
- no MIDI output is open;
- no callback or rendered frame is pending;
- the last second rendered was exact silence (`e->audible`).

While the engine is idle, the worker stops feeding and drops the 1 ms
refill wait, keeping its 10 Hz idle cadence. Every Play, Write or Restart
passes through `CiukiAudioUnlock`, which signals the worker, so feeding
resumes in the same pass. `wa_open` restarts the one-second window.

## Tests

- `tests/host/dosvm_vmaudio_test.inc` `test_vm_quit_idle`: the production
  SB16, DMA, OPL, VM source and mixer run with the transport model of
  `test_vm_idle_tail`. A game plays an FX on voice 0, music on voice 1
  (modulator RR=0) and 8-bit single-cycle DMA, then runs `SD_Shutdown`'s
  writes (`D0h` mid-sample, `SD_MusicOff`, `SDL_ShutAL` with `alZeroInst`).
  The test checks:
  - the transport stops 1516 ms after the quit (bound 1000 + tail 500 + 50);
  - it stays stopped for 3 s with no start;
  - `D4h` restarts it and the sample plays out;
  - a key-on restarts it within 12 ms, with a clean 440 Hz tone (`hz10=4375`,
    no skips or holds);
  - a held tone keeps it for over 10 s, with one `held` record;
  - a masked auto-init DMA is released within the bound, does not cycle,
    and restarts on unmask.

  **Against the old `vm_source.c`/`opl3.c` it fails** at
  `!vt.running && !audio_vm_active() && !audio_vm_playing()` (still running
  after 4 s).
- `tests/host/opl3_ref_test.cpp`: every `opl3_silent` proof is checked on a
  copy of the port, which must generate 12288 frames of exact zero. The port
  is itself sample-exact against pinned DBOPL. Coverage:
  - 107 proofs over random OPL2/OPL3 scripts with every waveform, 4-op,
    rhythm, AR=0 and RR=0;
  - after keying off every voice and forcing RR=15, every chip must reach a
    proven silence;
  - the frozen-modulator case is proven silent, and a frozen audible
    carrier is never called silent.
- `tests/host/win32/audio/runtime_test.c` `test_idle_engine`: at 22050,
  44100 and 48000 Hz, an open engine with nothing playing feeds one second,
  then stops. The stream drains, and over the next second nothing more is
  written, with 11 wakes or fewer. A playing source resumes feeding at
  once, and a fresh second passes before the engine idles again. An open
  MIDI output or a pending callback is never idle. A paused source is idle.

## Limits

- A keyed-on note at a frequency near 0 (block 0, F-number 0) gives a
  constant non-zero output (DC). That counts as sound and keeps the
  transport, as a real OPL would keep driving the DAC.
- A DOS auto-init transfer that keeps looping a buffer of digital silence
  queues PCM continuously. It keeps the transport running, like a held
  stream (Windows 98 keeps a running DMA stream too). It ends with a DSP
  reset or `DAh`/`D9h`.
- Win32 `DirectSound` primary-buffer Play outside `DSSCL_WRITEPRIMARY` is
  still refused (`DSERR_INVALIDCALL`), which is outside this directive.
  Under `WRITEPRIMARY` the primary buffer is a playing source and keeps the
  engine running, as documented.
