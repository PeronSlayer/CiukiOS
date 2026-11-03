# Actionable device preferences

Research: Windows 98 Resource Kit, local read-only `build/rskt/wrkc23_2.htm`
Table 23.1 (Mouse, Multimedia), and `wrkc12_2.htm` (device-independent audio,
MIDI and microphone recording). No Resource Kit text is redistributed.
[Microsoft SetupPreferredAudioDevices](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/setuppreferredaudiodevices)
explicitly covers Windows 98/ME and separate playback, recording and MIDI
defaults. Persist personal selections in the existing profile desktop.cfg;
select defaults for newly opened descriptions, retain unavailable preferences
and resolve deterministically to an available endpoint. Do not migrate a busy
capture stream when a preference changes.
[waveInOpen](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-waveinopen)
distinguishes explicit device IDs and WAVE_MAPPER. Native capture CAPS and
WinMM's CAPS-at-Open path must see the same description-bound
source, including across Stop/Start.

The current backend is a singleton (`audio_dma`, AC97 state, backend pins and
one worker). Only its admitted, ready transport is usable. Enumerate that
playback endpoint and FM MIDI port, and only capture inputs supported by that
transport. PCI functions merely detected during scanning are not usable
endpoints. No second DMA engine or hardware admission is added. Existing
playback resources: eight streams, two 4 KiB ring pages per open stream,
32 x 256 stereo S16 DMA frames (32 KiB), backend-specific descriptors/arenas.
Preferences require bounded metadata only. MIDI SoundFont rendering in WinMM
is an application-local renderer, not a separately admitted native device.
The native MIDI endpoint denotes the existing FM port; preserve SoundFont
rendering for the automatic Windows mapper policy.

Recording gain is existing copied-PCM software attenuation, independently
stored for each input. No analog amplification or microphone boost is exposed:
there is no qualified backend boost setter. Old mixer controls retain their
live source-selection semantics; preferred-endpoint changes affect new opens.

Touchpad packet decoding is based on Linux v6.12
[Synaptics](https://github.com/torvalds/linux/blob/v6.12/drivers/input/mouse/synaptics.c)
and [ALPS](https://github.com/torvalds/linux/blob/v6.12/drivers/input/mouse/alps.c).
Keep packet layouts, palm rejection and existing scale-dependent thresholds.
The two vendor-style preferences gate only synthesized taps and edge/two-finger
scrolling. They leave physical buttons, pass-through and absolute samples
intact. Apply changes with IRQ exclusion, discard partial gesture state and
retain policy outside reconnect-reset controller state. Only the desktop input
grant may change policy; Control Panel obtains capabilities through its broker.

Session preferences use the designated desktop authority with its mixer
observer descriptor when no master-control delegation exists (Standard/Guest).
They do not write machine settings. New audio metadata occupies 184 bytes
in audio_state; gesture policy adds two booleans outside controller reset
state; profile settings add nine 32-bit integers. DMA/stream limits are unchanged.
