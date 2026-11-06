# fx-bc multimedia

Research checked 2026-11-06 before implementation. Host evidence only; the
lead owns guest, original-application and hardware qualification.

## Primary references and repository comparison

The owner's read-only Windows 98 Resource Kit was consulted in
`/home/peronslayer/Desktop/CiukiOS/build/rskt`:

- `wrkc12_1.htm`: MCI device-independent transport, WAV/AVI/MIDI/MPEG
  formats, DirectDraw/Sound/Input/3D, WDM mixing and synthesis.
- `wrkc12_2.htm`: waveform/MIDI playback, FM and wavetable devices, Sound
  Recorder editing/compression, and playback/recording mixer lines supplied
  by the actual driver.
- `wrkc12_3.htm`: video compression and playback through multimedia services.
- `wrkc23_2.htm`: Multimedia playback, recording and MIDI preferences, CD
  volume, and advanced hardware/driver/codec properties.
- `wrkappd_3.htm`: Audio Compression, Media Player, Volume Control and Sound
  Recorder are installed multimedia components.

Online primary sources checked:

- [Microsoft Audio Mixers](https://learn.microsoft.com/en-us/windows/win32/multimedia/audio-mixers)
  and [About Audio Mixers](https://learn.microsoft.com/en-us/windows/win32/multimedia/about-audio-mixers):
  line routing to playback and recording destinations and driver controls.
- [Microsoft ACM](https://learn.microsoft.com/en-us/windows/win32/multimedia/audio-compression-manager)
  and [About ACM](https://learn.microsoft.com/en-us/windows/win32/multimedia/about-the-audio-compression-manager):
  compression/decompression and format conversion are distinct services.
- [MIDI Association MIDI 1.0](https://midi.org/midi-1-0-core-specifications):
  message framing, running status, real-time messages and system messages.
- [MIDI Association Universal System Exclusive messages](https://midi.org/midi-1-0-universal-system-exclusive-messages):
  GM1 System On (`7e/09/01`) and Device Control Master Volume (`7f/04/01`).
  Accept the virtual synth's device ID 0 and the broadcast ID 127; ignore
  other IDs and unsupported, oversized or incomplete messages. Hold at most
  six payload bytes, excluding interleaved real-time bytes. GM1 reset restores
  the existing FM controller state; it does not advertise GM sound-set fidelity.
- [Microsoft Multimedia Standards Update, revision 3, 1994](https://www.mmsp.ece.mcgill.ca/Documents/AudioFormats/WAVE/Docs/RIFFNEW.pdf),
  pp. 12, 22–26 and 30–37: non-PCM fact length, Microsoft ADPCM geometry,
  and DVI/IMA four-bit block headers, stereo grouping and predictor/index
  arithmetic. This is Microsoft's original specification hosted by McGill.
  Reuse the decoder tables and arithmetic in `sdk/win32/codecs/adpcm.c`
  for a bounded PCM-to-IMA encoder. Each block is independent; the final
  padded block's true frame count belongs in fact. Keep incomplete input
  pending unless END is supplied, and honor BLOCKALIGN even with END.
  This is the period WAVE format, not XAudio2's later ADPCM variant.

The current kernel/desktop already enumerate genuine preferred endpoints,
store stable identities and independent recording levels, and restore the
user's settings. MM-3/MM-4's old inventory description predates these paths.
Unsupported analog controls and capture engines must remain unavailable;
advertising a control without a real hardware route would violate the mixer
model. Multiple inputs of one controller are not multiple playback devices.

Before fx-bc, native MIDI rejected output rates other than 48 kHz even though the
backend can run at 44.1 kHz. Keep the existing integer OPL renderer and queued
worker ownership, resample its fixed-rate output with a persistent rational
phase, and test partition invariance. This does not turn its sixteen FM
instrument families into a General MIDI wavetable bank.

Before fx-bc, Recorder imported/exported PCM only. Reuse the existing bounded
Microsoft/IMA ADPCM decoder as a separate translation unit for compressed
WAV import and add IMA compressed Save As through that shared encoder. Keep
RIFF bounds, duration admission before allocation, temporary
document ownership, stereo sample pairing and atomic Save As. Add the missing
speed and echo effects to the same document model, with the 60-second bound
checked before mutation. Do not introduce another codec implementation for
formats already supplied by ACM.

MM-10's Direct3D work is explicitly assigned to the separate `d3d` lane by
`fx-bc-big.md`; the earlier post-beta restriction is superseded. This lane
must preserve the existing DirectDraw/DirectSound/DirectInput interfaces and
report their actual host qualification independently of that integration.

## Round 1 verification (retained)

Recorder now uses actual preferred recording endpoints, including CD/Stereo
Mix when the backend admits them; unavailable controls are disabled. The
real toolkit exposes File/Edit/Effects menus, insert/mix, double/half speed
and a 100-ms single echo at 50% amplitude, with saturation and admission
before mutation. Compressed import checks fmt extensions, fact duration,
partial final blocks and decoder errors before replacing the document.
Save As offers PCM U8/S16 or IMA ADPCM. IMA compression is lossy; the imported
compressed file defaults to PCM16 saving to avoid another quantization step.
Rate conversion retains the existing repeat/drop converter, without an
antialias filter. Saving retains the existing exclusive temporary file,
flush/fsync/rename transaction. No public ABI/SDK record changes were needed.

The full codec suite ran 18 tests: 17 passed, one i386 execution case skipped
because seccomp rejects its bootstrap. The expanded Recorder harness passes
24 authored compressed imports, PCM cases, exact independent export/sample
oracles, malformed RIFF/ADPCM, I/O faults, source choices and editing limits.
FFmpeg on this host independently decodes the six compressed exports and
matches their sample oracle. Real-toolkit Recorder, Mixer and Control Panel
frames were reviewed. i686 compilation passes for the Recorder units and
the changed kernel MIDI/MPU units. Current MIDI-rate and ACM-encoding
regressions reject the original HEAD implementations.

The kernel audio, DOS VM, MCI/player, capture, joystick and ABI runs still
require an unrestricted sanitizer host: LeakSanitizer fails under sandbox
ptrace at process shutdown. Their assertions reaching PASS is not a green
suite exit. Repository leak-detection settings were preserved. The ABI
oracle reaches 3,676 target/native checks; API regeneration is unchanged.

All seven assigned inventory rows remain partial. Remaining implementation
includes non-AC97 mixer/boost and capture families, simultaneous alternate
controller routing and advanced device/codec properties, OLE media embedding,
GSM real-time compression, broader codecs/encoders, a full native/DOS GM bank,
physical MIDI and force-feedback providers. Direct3D belongs to the separate
required d3d lane. No QEMU, hardware or image evidence is claimed. Exact
commands/results, lead decisions and integration checks are in
`build/codex/fx-bc-mm-report.md`.

## Round 2 implementation decisions

The Windows 98 Resource Kit `wrkc12_2.htm` explicitly describes GSM 6.10
voice compression in Recorder. Use the pinned Wine 10.0 libgsm source
(`libs/gsm`, original Degener/Bormann permissive COPYRIGHT), with Microsoft's
65-byte/320-sample WAV49 packing, rather than the incompatible 33-byte GSM
file framing. Preserve state across ACM calls and reset on START. Validate
block geometry before allocation, pad only END, and preserve BLOCKALIGN.
Reference: [libgsm authors](https://quut.com/gsm/) and
[Wine GSM ACM implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/dlls/msgsm32.acm/msgsm32.c).
The native editor retains PCM for nondestructive editing; compressed output
uses this same encoder. Microsoft ADPCM encoding uses the seven mandatory
coefficient pairs and independent blocks from the RIFF update already cited.

For native and DOS MIDI use a complete licensed FM General MIDI bank rather
than a wavetable inside the kernel (which cannot execute floating point).
FM devices are explicitly supported by RK-mm. Preserve program identity,
percussion key mapping, per-patch levels, feedback and pitch offsets; reuse
the existing integer OPL renderer. Reference:
[DMXOPL upstream](https://github.com/sneakernets/DMXOPL), including its LICENSE.
A full program bank does not make an 18-voice FM synthesizer a wavetable.

Mixer continuation follows Linux v6.12's original driver register definitions:
[CMI8338/8738](https://github.com/torvalds/linux/blob/v6.12/sound/pci/cmipci.c),
[AK4531](https://github.com/torvalds/linux/blob/v6.12/include/sound/ak4531_codec.h)
and the AC97 register specification already used by this tree. CMI and SB16
have CT1745-style CD/Line/Mic controls rather than AC97 registers. Keep their
selector transactions indivisible, preserve output-routing bits and retain
original registers for restoration. Expose microphone boost as a separate
boolean line using the existing mixer record and delegated descriptor; do
not overload a reserved field or silently claim software gain is a boost.

Additional capture paths follow the original
[Linux VIA82xx](https://github.com/torvalds/linux/blob/v6.12/sound/pci/via82xx.c)
and [ES1371](https://github.com/torvalds/linux/blob/v6.12/sound/pci/ens1370.c)
drivers: VIA686 ADC channel 0x10, VIA8233 ADC channel 0x60, a separately pinned
SGD descriptor page; ES1371 ADC page 0x0d, looping S16 stereo, fixed 48-kHz
SRC. Poll input progress without enabling input interrupts, preserve playback
register bits, prove stop before freeing, and retain the common generation,
overrun and quarantine policy. ES1370's shared 44.1-kHz clock is a distinct
case and is not silently advertised as a 48-kHz capture engine.

SiS 7012 and ALi M5455 input reuse the controller translations already used
by playback, following [Linux intel8x0 v6.12](https://github.com/torvalds/linux/blob/v6.12/sound/pci/intel8x0.c).
SiS swaps input SR/PICB and counts bytes, so each stereo period contains
1024 units rather than 512. ALi input uses bank 0x40, byte-wide status and
DMACR slot 0 (start bit 0, pause bit 16), with interface bit 0 enabled only
while owned. Preserve playback slot 1, restore the original interface and
ADC rate after input stop, and acknowledge only the input global cause.
Input interrupts remain disabled. These are distinct paths in the literal
register models; a generic Intel RUN write is forbidden on ALi.

VfW encoding uses Microsoft's ICM_COMPRESS_QUERY/GET_FORMAT/GET_SIZE/BEGIN/
COMPRESS/END contract and ICCOMPRESS layout:
[ICM_COMPRESS](https://learn.microsoft.com/en-us/windows/win32/multimedia/icm-compress),
[ICCOMPRESS](https://learn.microsoft.com/en-us/windows/win32/api/vfw/ns-vfw-iccompress).
Add lossless RLE4/RLE8 and independent keyframes for MS Video 1 and Cinepak.
The latter two are deliberately simple lossy encoders; quality affects no
memory admission or output-size guarantee. Every frame is a keyframe and
requires no prior image. Reuse the decoder's published formats, not a private
compressed payload. Validate headers and worst-case destination size before
writing, and return actual biSizeImage plus AVIIF_KEYFRAME.


## Round 2 state and implementation limits

The preceding round-1 verification is retained as history. Current evidence
and exact commands are in the round-2 section of the worktree report. All
seven rows remain **partial** because the mandatory gaps below are real.
No owner or lead policy answer is required; the Windows 98 rules above were
used for the implementation decisions.

- MM-3: AC97, AK4531, CT1745 and CMI source controls and hardware boost where
  supported, saved-register restoration, preferred recording sources and
  personal boost persistence are implemented. Analog sources retain their
  independent displayed levels as master gain changes. Physical capability
  auditing and complete mono monitor-route/master-balance qualification are
  unfinished; these tests are register models, not physical measurements.
- MM-4: Advanced now shows actual admitted endpoints and the built-in codec
  list, with Device Manager and Recorder actions. Multiple active playback
  controllers, alternative MIDI routing and foreign codec property/install
  services remain unimplemented.
- MM-6: MCI waveform playback recognizes GSM through ACM. The existing Copy
  Object still exports file-drop/private selection data; a real embedded or
  linked OLE media object remains unimplemented.
- MM-7: IMA, MS ADPCM and GSM import/export; GSM real-time capture encoding;
  editing/effects/atomic-save behavior; VIA686/VIA8233, ES1371, SiS 7012
  and ALi M5455 copied
  capture are implemented. The live GSM cache is bounded by the existing
  60-second duration and invalidated by document hash/format changes. PCM
  remains editable. Maestro, Yamaha, ES1370 and ISA SB16
  public capture paths remain to be completed.
- MM-8: GSM WAV49 history/reset, IMA and MS encoders, full installed-format
  conversion enumeration, and RLE4/RLE8, MS Video 1 and Cinepak keyframe
  encoders are implemented. Video 1 and Cinepak use simple lossy encoders;
  quality-control choices are not advertised. MPEG/QuickTime and foreign
  codec installation remain unimplemented. Imported libgsm has defined
  signed shifts, 32-bit histories on both hosts, its full COPYRIGHT and
  pinned source hashes. Its C inclusions have a cc_lib_ symbol namespace.
- MM-9: the exact upstream DMXOPL3 data supplies 128 melodic programs and
  47 percussion keys, both patch layers, per-operator parameters, fixed
  notes and pitch offsets. The register-image regression rejects the old
  sixteen-family mapping. The original 18-voice bound is retained; this is
  not GM certification or a 24-note wavetable. The note-on diagnostic counts
  MIDI messages, including when one message allocates two voices. Physical
  MIDI input/output and alternate provider routing remain unimplemented.
- MM-10: DirectDraw/Sound/Input regressions are retained. There is no native
  force-feedback provider or implemented DirectInput effect interface.
  wined3d is assigned to the d3d lane, not delivered here.

The sole public addition is CIUKI_MIXER_MIC_BOOST, using the existing 40-byte
mixer record. The literal ABI oracle includes it and passes 3,677 checks;
the developer API reference was regenerated. No new panic path, image,
QEMU run, systemd scope, diary edit or git index/commit operation was used.

The existing MCI/player Python runner explicitly sets detect_leaks=1. Its
ptrace failures remain failures; that repository setting was not edited or
overridden. Other runs use ASAN_OPTIONS=detect_leaks=0 as requested, retaining
ASan and UBSan. Thus leak qualification is still outstanding.

Final host evidence (exact commands and logs in the round-2 worktree report):

| Gate | Result |
| --- | --- |
| Kernel audio | 13 groups pass; 58,768,685 production checks, including SiS/ALi input and playback isolation. |
| DOS VM | All 24 groups pass, including layered MIDI note-count diagnostics. |
| Codecs | 23 tests: 22 pass, one seccomp i386 execution skip; four new regressions fail against HEAD. |
| Desktop | All five checks pass; nine real-toolkit frames reviewed. |
| Win32 audio/input | 12 pass, two seccomp i386 execution skips. |
| MCI/player | Eight pass, 15 fail solely at forced LeakSanitizer ptrace shutdown; no green full media gate claimed. |
| ABI/API | 3,677 oracle checks pass through the native/target fallback; API regenerated. |
| Target/symbols | 18 final i686 ELF32 objects compile with a 4-KiB frame bound; libgsm has no strong-symbol collision with any of the 11 installed SDK archives. |

The new native mixer paths still apply master gain through source attenuators.
A mono source control cannot implement independent left/right master balance
that way; a complete hardware master/monitor solution is still required.
All seven inventory rows retain partial status. No implementation gap is
represented as merely waiting for owner permission or a lead decision.

## Round 3 research and implementation decisions

Research checked 2026-11-06 (system `date` checked before this entry).
RK `wrkc12_2.htm` specifies OLE linking/embedding and MPU401, as well as
FM/wavetable synthesis; neither a file-drop clipboard format nor an FM
renderer alone supplies those services. Microsoft's
[DirectX Media announcement](https://news.microsoft.com/source/1997/12/01/microsoft-ships-directx-media-high-level-apis-for-windows/)
and [QuickTime parser](https://learn.microsoft.com/en-us/windows/win32/directshow/quicktime-movie-parser-filter)
identify ActiveMovie/DirectShow and QuickTime 2.0-or-earlier support. The
[MPEG-1 splitter](https://learn.microsoft.com/en-us/windows/win32/directshow/mpeg-1-stream-splitter-filter)
is a graph filter, separate from VfW. Implementations must preserve that
boundary; a format alias or an external host decoder is not guest playback.

The [Linux AK4531 driver](https://raw.githubusercontent.com/torvalds/linux/master/sound/pci/ak4531_codec.c)
shows CD playback bits 2/1, Line bits 4/3, Mic bit 0 at output switch 1;
its input switches are separate. The source bit values agree with CT1745 for these three lines, despite
the separate codec register maps. Use the real stereo master attenuator
for mono monitoring balance. AC97 uses 1.5-dB steps;
AK4531/CT1745 use 2-dB steps. Preserve software source preferences and
apply the master once after source summation, including analog inputs.

[ES1370/1371 upstream](https://raw.githubusercontent.com/torvalds/linux/v6.12/sound/pci/ens1370.c)
uses independent ADC/DAC2 enables, with one shared ES1370 divider. Keep
44100 Hz for both engines on ES1370; convert copied input to the fixed
48000-Hz public format with retained rational phase. The same converter
will accommodate Maestro's 47999-Hz SRC limitation documented by
[es1968](https://raw.githubusercontent.com/torvalds/linux/v6.12/sound/pci/es1968.c).
Input source selection must save and restore all four AK4531 input switch
bytes and leave DAC2 running. Its UART uses control bit 3 and data/status
at offsets 8/9; TXRDY bit 1 gates each transmitted byte.

[Yamaha upstream](https://raw.githubusercontent.com/torvalds/linux/master/sound/pci/ymfpci/ymfpci_main.c)
and its [register/bank definitions](https://raw.githubusercontent.com/torvalds/linux/master/sound/pci/ymfpci/ymfpci.h)
describe two capture banks, byte cursors and record-map ownership.
[SB16 upstream](https://raw.githubusercontent.com/torvalds/linux/v6.12/sound/isa/sb/sb16_main.c)
requires distinct 8-bit and 16-bit DMA channels for duplex; capture must
not reset an active playback DSP or mask another channel.

### Round 3 implemented paths and limits

The master now uses the actual stereo destination attenuator on AC97,
AK4531, CT1745 and CMI. Analog source levels remain independent, including
mono microphone monitoring; the software mixer no longer applies that master
a second time. AC97 uses nearest linear gain on the 1.5-dB table and the
native mixers use the 2-dB table. Hardware minimum attenuation remains the
hardware minimum; no extra analog mute bit is invented. The microphone's
own balance control remains disabled in the existing UI.

Public copied input now also attaches Maestro, Yamaha DS-XG, ES1370 and
ISA SB16. Maestro borrows the backend's bidirectionally pinned planar arena
without allocating or freeing an alias. Its four recording APUs and the
two output APUs stop independently. Yamaha uses AC97 ADC bank 1, S16
stereo byte cursors, two DSP-bank handoffs before releasing live capture,
and a complete controller stop when recording is its final user. Playback
bank initialization preserves live capture banks and DSP workspace.
ES1370 retains the shared 44100-Hz clock and all four AK4531 input-switch
bytes. SB16 uses unsigned eight-bit stereo input on DMA1 at 44100 Hz while
DMA5 remains the signed sixteen-bit output owner; it checks the DMA1 mask
and cursor stability before release, acknowledges its input IRQ and never
resets an active duplex DSP. Eight-bit input is expanded to the public
S16 container. A true sixteen-bit SB16 recording mode is **not** implemented.
The common copied reader retains a rational phase to convert 44100 Hz or
Maestro's measured sub-48000-Hz SRC output to the fixed 48000-Hz public
format. This is repeat/drop conversion without an antialias filter.
Suspend/resume retains the active input mux/gain separately from the
original values needed at final close, and resets the copied-input phase.

AudioPCI ES1370/1371 now supplies an external UART output endpoint. The
native MIDI stream resolves the preferred endpoint once or accepts explicit
`AUDIO_MIDI_SELECT` before its first byte. That operation uses the existing
`ciuki_audio_endpoint` record; there is no new public record. The literal
ABI oracle includes the new operation. The driver owns a bounded TX ring,
uses TXRDY and UART TX interrupts, and services an isolated UART cause
without waking/refilling PCM for each byte. It admits one owner, preserves
playback/ADC control bits, cancels sustain and sound on all channels at
close, and disables UART interrupts before sleep. It cancels unsent UART
data on sleep, keeps the logical owner, and reopens that UART on resume.
A busy or disappearing UART does not introduce a panic path.

WinMM enumerates the external device, reports MOD_MIDIPORT with no volume
capability, accepts its explicit device ID and retains the resolved ID for
midiOutGetID. The MCI sequencer now opens the configured port or MIDI_MAPPER
instead of always device 0. System-common and real-time short messages and
running status are handled. Native long messages retain prepared headers
in a bounded asynchronous queue until completion, rather than returning an
error after sending a prefix. Each worker pass has a fragment quota and
retains a retry deadline. Reset completes queued ownership before release.
The native FM parser consumes supported SysEx and ignores unsupported
messages; the external port transmits their complete bytes.

Additional Microsoft primary references checked for these decisions:
[MIDIOUTCAPS](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/ns-mmeapi-midioutcapsa),
[midiOutGetDevCaps](https://learn.microsoft.com/en-us/previous-versions/dd798469(v=vs.85)),
[midiOutShortMsg](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-midioutshortmsg),
[midiOutLongMsg](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-midioutlongmsg),
and [MCI_SET](https://learn.microsoft.com/en-us/windows/win32/multimedia/mci-set).
The driver may queue long messages asynchronously; the caller keeps the
prepared header until MOM_DONE. A physical port must not claim software
synthesizer polyphony or volume support. A port change stops the old MCI
stream; it refuses replacement until the old stream's ownership retires.

**This is not completion of fx-bc-mm.** Outstanding implementation remains:
simultaneous alternate playback controllers; Sound Recorder and Media
Player OLE object servers and persistent clipboard/storage objects;
ActiveMovie/DirectShow graphs and the Windows 98 SE MPEG/QuickTime filter
and decoder set; foreign codec installation/configuration; force-feedback
providers and DirectInput effect objects; other controller UART/MPU providers,
native physical MIDI input and DOS-to-physical MIDI routing. The existing SoundFont/PCM shared output also
needs the full source-control audit; a native FM-only gain test does not
prove SoundFont source separation. Sixteen-bit SB16 recording is absent.
These are lane implementation gaps, not hardware-only qualification and
not an owner decision to defer them. Separate d3d-lane integration is an
external dependency for MM-10. Forced LeakSanitizer ptrace failures are a
separate host-environment blocker, not an explanation for missing code.

Round 3 final host evidence (exact commands in the worktree report):

| Gate | Result |
| --- | --- |
| Kernel audio | All 13 groups pass; 58,947,170 production checks. |
| DOS VM | All 24 groups pass. |
| Codecs | 23 tests: 22 pass, one seccomp i386 execution skip. |
| Win32 audio/input | 14 tests: 12 pass, two seccomp i386 execution skips. |
| Native WinMM MIDI regression | Passes ASan/UBSan in the existing sequencer harness, including 513-byte partial SysEx ownership/retry/reset; HEAD compiles and fails its external-device assertion. |
| Real toolkit | Five accessory/control checks pass; an additional MIDI-preference persistence/frame check passes. |
| MCI/player | Eight pass, 15 fail at the runner's forced LeakSanitizer ptrace shutdown. No C assertion failure in the final run; this gate is not green. |
| ABI/API | 3,678 oracle checks pass using the documented native/target fallback; API regenerated. |
| i686/symbols | 25 ELF32 objects compile with a 4-KiB frame bound; libgsm has no strong-symbol collision against 11 SDK archives. |

No image, QEMU, systemd scope or hardware run was performed. Source controls,
boost and every controller's power-loss behavior still require the full
capability audit: the input mux/phase resume tests for the added families
are not evidence that every pre-existing mixer/capture sleep path is complete.
All seven inventory rows remain partial, for the explicit implementation
gaps above.

## Round 4 decisions

Research checked 2026-11-06 after checking the system date. The foreign
codec path follows Microsoft's [acmDriverAdd](https://learn.microsoft.com/en-us/windows/win32/api/msacm/nf-msacm-acmdriveradda),
[ICInstall](https://learn.microsoft.com/en-us/windows/win32/api/vfw/nf-vfw-icinstall)
and the pinned Wine 10.0 `msacmdrv.h`/`vfw.h` driver-message contracts.
Application-added function drivers are process local. Keep module references
until all open driver instances and streams have closed; forward format,
conversion and configuration requests to the actual DriverProc. Reject
removal while owned. Built-in codec handles retain their existing values;
foreign IDs and stream handles have distinct generation-bearing namespaces.
Host fixtures implement the published DriverProc protocol, including failure
and outstanding ownership, rather than depending on an original installer.

ActiveMovie research uses Microsoft's [MPEG-1 splitter](https://learn.microsoft.com/en-us/windows/win32/directshow/mpeg-1-stream-splitter-filter),
[MPEG-1 video decoder](https://learn.microsoft.com/en-us/windows/win32/directshow/mpeg-1-video-decoder-filter)
and [QuickTime parser](https://learn.microsoft.com/en-us/windows/win32/directshow/quicktime-movie-parser-filter).
MPEG/QT container parsing and decoding are separate from the public VfW
codec registry. Reuse the guest's video/audio renderer and expose a COM
FilterGraph with transport, seeking and completion ownership. The native
player uses the same underlying decoded stream implementation. Decoder
upstream: [pl_mpeg](https://github.com/phoboslab/pl_mpeg), MIT; retain exact
upstream notices, record local decoder adaptations, and validate bytes independently
with specification-authored MPEG and QuickTime samples.

Force feedback follows the USB-IF [PID 1.0](https://www.usb.org/sites/default/files/pid1_01.pdf)
and [HID 1.11](https://www.usb.org/document-library/device-class-definition-hid-111)
report contracts and Microsoft's [DirectInput device interface](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417816(v=vs.85)).
Advertise only effects identified in the actual descriptor. Effect download,
start, stop, unload and process-exit cleanup must issue device reports, with
exclusive ownership and generation checks; a simulated motor is not a guest
provider. The proposed initial provider targets device-managed PID memory.

DOS physical MIDI uses raw UART-byte events on the existing VM audio
timeline. The worker resolves the preferred device once, retains a byte on
UART backpressure, and releases external notes on reset, detach, event loss
and VM-generation replacement. Guest MPU command/ACK behavior and the
independent AdLib synthesizer remain intact. This follows RK `wrkc12_1.htm`'s
virtual MPU401 role and the MIDI framing sources cited above.

Embedding follows [MS-CFB](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cfb/53989ce4-7b05-4f8d-829b-d08d6148375b)
and [MS-OLEDS](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-oleds/85583d21-c1cf-4afe-a35f-d6701c5fbb6f):
publish a real compound storage with a project-owned class, byte-complete
media and selection. Native WordPad retains the OLE1 object in RTF, using
counted binary payloads to avoid doubling a full recording's storage size.
The in-process COM server supplies persistence, data and playback activation;
an embedded object remains playable after the source file disappears.
Link moniker updating is a separate OLE service and is not implied by this
embedding implementation.

The [Creative hardware guide](https://www.ardent-tool.com/sound/Sound_Blaster_HW_Programming_Guide_1st.pdf)
and [Linux SB16 arbitration](https://github.com/torvalds/linux/blob/v6.12/sound/isa/sb/sb16_main.c)
require separate 8-bit and 16-bit DMA engines during duplex. Acquire real
16-bit ADC/DMA5 when the DAC has no active or published samples, and use
8-bit stereo DAC/DMA1 in the existing pinned playback arena. An already
active 16-bit DAC retains its format and gets 8-bit ADC/DMA1. Preserve the
selected playback precision until its queued samples have retired and the
engine has proved stopped. The fixed public S16 format does not promise
physically impossible simultaneous 16-bit ADC and 16-bit DAC on this card.
No additional DMA allocation or memory cap is needed.

The Windows 98 SE playback baseline is MPEG-1 video and MPEG audio Layers
I/II, as documented by the [Microsoft MPEG audio filter](https://learn.microsoft.com/en-us/windows/win32/directshow/mpeg-1-audio-decoder-filter),
and QuickTime 2.0-or-earlier with the [QT Decompressor](https://learn.microsoft.com/en-us/windows/win32/directshow/qt-decompressor-filter)
formats RPZA, SMC, Animation RLE and Photo JPEG. Ciuki also reuses its
Cinepak/raw decoders and the existing minimp3 decoder's Layer III support.
This is not a promise to decode later Sorenson/MPEG-4/H.264 movies.
[Apple's sample descriptions](https://developer.apple.com/documentation/quicktime-file-format/sound_sample_descriptions)
and [video sample data](https://developer.apple.com/documentation/quicktime-file-format/video_sample_data)
define PCM signedness, RGB555/ARGB32, scanline alignment, sample tables and
the Apple IMA4 packet variant. Share IMA nibble arithmetic with ACM while
keeping the two formats' headers and channel packing separate. Honor
QuickTime sample durations and empty/trim edits, MPEG 33-bit PTS offsets and
rollover; keep the final video frame until the longer audio stream ends.
Video startup offsets round to a display frame; MCI transport has millisecond
precision. The bounded decoder admits files up to 64 MiB, 1920x1088 video,
65,536 display frames, eight atom levels and 32 edit segments. These bounds
are checked before allocations, rather than changing the system memory cap.

The COM FilterGraph has a graph-owned playback worker, RenderFile,
transport/seeking, completion events, volume/balance and video-window
control. Native Media Player uses the same MCI decoder/renderer boundary.
Arbitrary third-party graph construction, automation Invoke, capture and
non-unit playback rates return unsupported; those interfaces are not
advertised as implemented graph services. The MM-6 playback requirement
does not establish a general DirectShow filter development platform.

VfW [ICCOMPRESS](https://learn.microsoft.com/en-us/windows/win32/api/vfw/ns-vfw-iccompress)
quality and state messages now select reproducible input quantization for
the existing Video 1 and Cinepak keyframe encoders; the lossless RLE encoder
does not claim a quality tradeoff. Preserve the caller's source buffer.
These remain simple independent-frame encoders, without temporal rate
control or a claim of equivalence to Microsoft's original encoders.

Multiple admitted controllers need independent rings, DMA pins, resource
claims, IRQ memberships, consumed clocks, source resampling and capture
ownership. Reuse the qualified cyclic-driver activation and rollback for up
to two PCI auxiliaries beside the existing primary engine. The admitted
auxiliary families are AudioPCI, VIA, Maestro, EMU10K1, CMI, Yamaha, Trident
and ALi; a second ICH or ISA engine is not advertised. Move Maestro's mutable
engine and sleep state into its device record. Dense user device IDs map
to stable controller identities, and a preference change affects subsequent
opens while existing handles retain their selected transport. This follows
RK `wrkc23_2.htm` and [waveOutOpen](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-waveoutopen).
WinMM input enumeration groups analog sources by their actual controller,
consistent with [waveInGetNumDevs](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-waveingetnumdevs).

The source-control audit must exercise the real SoundFont renderer alongside
Wave and digital-CD PCM, with independent stereo gain, mute and balance;
an FM-only test cannot establish that separation. The authored SoundFont
fixture now does this through the production mixer with an independent
integer sample oracle. External UARTs advertise physical MIDI output only;
no incoming MIDI events or GM hardware sound-set certification are invented.

USB PID ownership retains the security subject independently of the process
allocation. The worker never dereferences a dead process pointer. Soft
detach stops/resets/disables effects before address revocation; physical
removal discards ownership without attempting I/O. Shutdown and transport
failure use bounded cleanup with a recursion guard. The larger descriptor
scratch allocation preserves boot keyboard/mouse fallback on allocation
failure, including failure of descriptor, report-state or layout allocation.

Multimedia Advanced now reads actual ACM/ICM driver metadata and registered
Drivers32 values. A short-lived private PE helper owns each configuration
request on its Win32 window thread, keeping DriverProc code and dialogs out
of the native UI process. Install/remove flush and roll back registry changes
on persistence failure, respect driver cancellation/restart results, and
retain the module at its selected path. The native UI offers properties,
configuration, installation, removal and refresh; system codecs are retained.
The bounded channel validates the helper PID, request serial and complete
record/string lengths, and close cancels the owned helper before joining.

[DRV_CONFIGURE](https://learn.microsoft.com/en-us/windows/win32/multimedia/drv-configure)
and the period [DRVCONFIGINFO](https://learn.microsoft.com/en-us/previous-versions/ms708202(v=vs.85))
require UTF-16 registry section/alias names even on Windows 95/98. The
configuration fixture checks actual code units and driver-owned dialog calls.
[acmDriverEnum](https://learn.microsoft.com/en-us/windows/win32/api/msacm/nf-msacm-acmdriverenum)
and [acmDriverPriority](https://learn.microsoft.com/en-us/windows/win32/api/msacm/nf-msacm-acmdriverpriority)
require disabled/local filtering and real search ordering. A successful
priority update must affect enumeration and mapper choice. Refused driver
close keeps an address-stable retryable instance; callbacks reserve their
records before leaving the manager guard. Concurrent/reentrant DriverProc
fixtures exercise those lifetimes without an external codec installer.

Only host tests and i686 compilation are performed in this lane. The lead
must qualify an integrated image, the real PID actuators/UART wiring/capture
converters and original applications/media. The forced-LeakSanitizer media
runner remains blocked by the sandbox ptrace restriction; its setting is
preserved. Other permitted runners use `ASAN_OPTIONS=detect_leaks=0` with
ASan/UBSan still enabled. i386 execution returning SIGSYS is a separate
sandbox limitation and does not count as an executed PE compatibility pass.

### Playback, lifetime and build decisions

Audio-only MPEG I/II/III and QuickTime tracks have no synthetic video
stream, video window or DrawDib allocation. Their native, MCI and embedded
selection bars use milliseconds; real movies retain frame selection. The
graph manager returns `E_NOINTERFACE` for video operations when it has no
video renderer, following Microsoft's [IBasicVideo](https://learn.microsoft.com/en-us/windows/win32/api/control/nn-control-ibasicvideo)
and [IVideoWindow](https://learn.microsoft.com/en-us/windows/win32/api/control/nn-control-ivideowindow)
contracts. The filter graph still permits the documented early interface
query. `AVIERR_NODATA` alone denotes an absent optional track; allocation or
view-pool exhaustion aborts the open and unwinds its alias, heap, audio
transport and file handle. The authored MCI fixtures exhaust the real view
pool to verify both audio and video probe failures, and play MPEG/QuickTime
through production PCM and GDI calls rather than a host decoder.

Foreign-codec serialization must not acquire the DLL loader while holding
the driver-manager guard. Bind thread/sleep services before entering it,
load and resolve modules outside it, reserve a generation-bearing record,
then leave it before invoking the driver. The recursive guard yields with
`Sleep(1)` while waiting: [Microsoft's Sleep contract](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-sleep)
distinguishes a positive blocked interval from `Sleep(0)`, which leaves the
thread ready and can starve a lower-priority lock owner. Refused `DRV_CLOSE`
retains the same HDRVR address and loaded module until a successful retry.
The Control Panel helper likewise retains bounded address-stable records
instead of leaving a refused-close driver pointing into a returned stack.

The clipboard Object Descriptor is sized from its 52-byte header, UTF-16
display name and complete maximum source name, including both terminators.
The 223-character boundary fixture checks all 522 bytes. Source independence
is checked after clearing the original payload: the compound storage still
contains the complete media and selection. The RTF fixture saves/reloads
the OLE1 object, and a recording large enough for CFB DIFAT sectors exercises
the same storage path as longer PCM clips. WordPad's activation declaration
is outside its host-only undo-size override, so native target compilation
checks the production header as well as the host fixture.

The shared IMA arithmetic header is included in the native desktop build
fingerprint. Kernel USB/audio sources and libdeskui sources are already
discovered by their canonical builders. MPEG and JPEG adapters retain scalar
i686 code; the decoder's large audio scratch frame uses the existing PE
page-by-page stack probe. Sources and notices remain in the tree and
the image payload includes the MPEG MIT and adapted QT LGPL notices.

The period [Windows 95 DDK software-device installation contract](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2AD0.HTM)
requires `[drivers32]` in `SYSTEM.INI` and MediaResources `icm` metadata,
including Driver and Description. [Intel's original Indeo setup notes](https://intel-vintage-developer.eu5.org/PC-SUPP/MULTIMED/INDEO/SETUP.HTM)
independently distinguish these Win9x registrations from the NT Drivers32
registry key. Discover valid INI entries first, then MediaResources
`acm`/`msacm`/`icm`, then the compatibility Drivers32 keys. Deduplicate
aliases/FourCCs before consuming driver slots. Manual installation must
write authoritative Win98 registrations; the earlier compatibility-only
registration is insufficient. Removal must snapshot/restore private binary
values and vendor metadata children as well as the visible alias. Bounded
snapshot exhaustion refuses the operation before changing any store.
Quoted INI values must resolve identically in enumeration and NAME lookup:
[GetPrivateProfileString](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-getprivateprofilestringa)
strips matching single/double quotes, whereas the section API retains them.
The host peer models all these stores and persistence failures directly.
An empty, inaccessible, malformed or truncated authoritative mapping suppresses
lower stores; a failed preferred DLL load also cannot activate a stale shadow.
ASCII case folding changes letters only. Installation publishes INI,
MediaResources Driver/Description and a compatibility mirror before
`DRV_INSTALL`, so the driver sees its actual registration. Cancellation or
write/flush failure rolls back owned stores; failed restoration has a distinct
visible result. Raw quoted INI bytes and private metadata survive rollback.
Only `REG_CREATED_NEW_KEY` grants ownership of a new metadata key: a raced
installer's existing values are never overwritten or removed. A refused ACM
removal keeps the caller's DLL reference until the private helper exits.

Native embedded-media replacement is a queue transaction. Retain the old
extracted media through read, extraction and queue-admission failure, and
retire an accepted replacement's old file only after the broker confirms
its MCI owner has closed. The native VFS enforces open-handle delete sharing;
Microsoft's [CreateFile sharing contract](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilea)
likewise keeps sharing restrictions until close. A single bounded retired
path retains bytes after uncertain close/IPC and blocks another replacement
until confirmed cleanup or broker teardown. The private 52-byte reply's
`old_closed` acknowledgement is cleared on every malformed or forged reply;
it changes no public SDK ABI. Transferred `--embedded` staging files are
consumed on success, malformed/oversize input and constructor/admission
failure. CD transitions use the same transaction and clear the old caption.
Fixtures invoke the actual native UI and broker paths, including failed
close followed by failed replacement open, and final process teardown.

WordPad owns an activation stage only while its launch remains in the local
toolkit transmit queue. Successful channel delivery transfers failure cleanup
to the desktop and successful consumption to Media Player; closing WordPad
cannot unlink the launched child's pending object. Queue admission and stage
bookkeeping share the existing 16-entry bound. Desktop cleanup validates an
authenticated WordPad-to-Media-Player launch, the exact `profile_temp()`
directory inherited by the child and a complete six-character mkstemp suffix.
It cleans synchronous/deferred failures even after the requester disappears;
other clients and arbitrary paths confer no deletion ownership. Fixtures call
the real WordPad activation, toolkit flush and desktop completion functions.

Recorder's saved path can exceed the embedding source-name field. Since that
field is display metadata, retain a fitting path or complete basename and
shorten only an overlong basename at a UTF-8 boundary. The original pathname,
PCM, edit state and embedded WAV bytes remain unchanged. The fixture reads
the published compound storage through the independent production CFB reader
for 224/240/255-byte paths and a multibyte boundary.

### Lead qualification still required

No QEMU, image build, physical test, commit or integration was performed in
this lane. On the integrated image the lead must:

- Run the canonical host/media gate in an environment that permits the
  repository's forced LeakSanitizer check, then boot smoke and `acc-t23`.
  Keep the image SHA-256 with the runtime evidence.
- Install/configure/remove original ACM/VfW codec packages, including
  cancellation, restart requests and registered codec dialogs; exercise
  original MPEG-1 and QuickTime 2 media through both Media Player and a
  RenderFile client. Check audible synchronization, video output and seek.
- Copy Recorder and Media Player objects into native WordPad and an original
  OLE container; save, close, remove the source and reopen/activate the
  embedded clip. Confirm clipboard metadata and compound-storage exchange.
- Qualify simultaneous admitted sound controllers, preference changes while
  old handles remain open, every physical recording source, analog monitor
  levels, SB16 capture low bits and both legal duplex arbitration orders.
- Connect a real AudioPCI UART/MPU MIDI output to an external synthesizer;
  check Windows/native/DOS note order, running status, SysEx, backpressure,
  VM reset, process exit and suspend. MIDI input and unadmitted UART families
  are unavailable capabilities, not simulated endpoints.
- Exercise a descriptor-supported USB PID device with original DirectInput
  software: each advertised effect, gain/envelope/direction, exclusive owner,
  reset, unplug and process termination must stop the real actuator. Vendor
  protocols and driver-managed pools are not advertised. Integrate and
  qualify Direct3D with the separately assigned `d3d` lane.

These checks require the lead's image, applications or physical devices;
none substitutes for an implementable lane item or changes the admitted
hardware baseline. No owner decision is needed to implement the paths above.

### Round 4 final host evidence

Final source check: 2026-11-06 12:13:50 CET, after checking `date`. Exact
commands/results and retained earlier attempts are in
`build/codex/fx-bc-mm-report.md`. The final implementation has:

| Check | Evidence |
| --- | --- |
| Native audio | All 14 groups; 58,947,831 checks, `fx-bc-mm-r4-audio-final3.log`. |
| DOS VM | All 24 groups, `fx-bc-mm-r4-dosvm-final2.log`. |
| USB/PID | Complete suite and all 11 advertised effect reports/cleanup paths, `fx-bc-mm-r4-usb-final3.log`. |
| WinMM/DirectInput | 14 tests, 12 pass and two sandbox SIGSYS skips, `fx-bc-mm-r4-win32-final2.log`. |
| Codecs/ActiveMovie | 34 tests, 33 pass and one sandbox SIGSYS skip; final Win98 transactions/precedence/ownership and PE builds, `fx-bc-mm-r4-codecs-final4.log`. |
| OLE storage/COM | CFB/DIFAT, complete payload/clipboard/RTF, maximum source, atomic failed Load and target server checks pass, `fx-bc-mm-r4-ole-final5.log`. |
| Native UI | Seven real-toolkit checks and reviewed/pinned frames pass, `fx-bc-mm-r4-ui-final3.log`; final Recorder long-path/CFB case passes in `fx-bc-mm-r4-ownership-final.log`. |
| Activation ownership | Actual WordPad/toolkit and complete desktop production tests pass, `fx-bc-mm-r4-staging-final2.log`; native replacement/CD/teardown passes in `fx-bc-mm-r4-mplayer-transaction.log`. |
| Media gate | Eight pass; 16 tests reach forced LSan/ptrace shutdown failure, `fx-bc-mm-r4-media-final4.log`. All 16 contain the sandbox markers, no C assertion failure; movie/audio-only playback and validated close-ack PASS records are retained. This gate is not green. |
| Public ABI/API | 3,724 target/native checks pass; m32 probe status -31 uses target-JSON fallback. Generated API and check pass. |
| Target/static | All 46 final native/kernel units compile for i686 with warnings as errors/4 KiB frames; PE builds pass. `nm` finds no libgsm strong-symbol collision against 11 SDK archives. No new panic, no Git index changes, no image/QEMU run. |

MM-3/4/6/7/8/9 now use **done (host)** with these limits. MM-10's force-feedback
part is implemented and host-tested; its full row remains partial because the
required Direct3D work belongs to the separately assigned `d3d` lane. Earlier
rounds' missing-code lists are historical and superseded by this round.
No implementable lane item remains pending within the declared capabilities;
the media/i386 sandbox restrictions, separate Direct3D integration and lead
runtime/physical/original-media qualification remain explicit.

## P2 review: paused bounds and completed effect state

The two findings in `fx-bc-mm-review-1435.md` were reproduced against
committed production code before implementation: the graph reports a 40-ms
stop but completes at the old 80-ms renderer bound; a completed finite effect
rejects a NORESTART update. Exact commands/results are in the P2 report.

Primary sources rechecked before implementation:

- [Setting and retrieving the position](https://learn.microsoft.com/en-us/windows/win32/directshow/setting-and-retrieving-the-position)
  defines the paused current position as the next run's start, and the stop
  as the streaming endpoint. `positions()` only re-pauses an already paused
  renderer after a stop-only update. Reapply its playback bounds at the
  current position and then restore pause; subsequent Run resumes those bounds.
  Preserve full-media MCI_TO omission and selected-stop conversion.
- [MCI_PLAY](https://learn.microsoft.com/en-us/windows/win32/multimedia/mci-play)
  supplies current-position start and media-end defaults when FROM/TO are absent.
- [SetParameters](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417952(v=vs.85))
  distinguishes updates to playing and stopped effects. The cached playing
  bit outlives provider completion. Refresh provider state before deciding
  rejection/restart; validate the replacement first and keep NODOWNLOAD local.
- [Download](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417938(v=vs.85))
  also updates previously downloaded effects, and
  [provider GetEffectStatus](https://learn.microsoft.com/en-us/windows/win32/api/dinputd/nf-dinputd-idirectinputeffectdriver-geteffectstatus)
  reports whether an effect remains playing. Audit Download and dirty Start
  against the same authoritative status; propagate query failures before any
  replacement, stop or restart operation.

The read-only Resource Kit `wrkc12_1.htm`, DirectInput/DirectShow and MCI
sections, corroborates the Windows 98 services involved. This round changes
no public ABI, device capability, memory limit, vendored code or UI layout.

P2 final host evidence (2026-11-06; `date` checked before this record):

| Check | Result |
| --- | --- |
| Before implementation | Both new fixtures fail against committed production code: paused stop completion retains 80 ms; completed NORESTART returns an error. |
| Independent effect negative controls | Final fixture rejects HEAD separately for NORESTART, unintended default restart, dirty Download rejection and redundant dirty-Start Stop. |
| Graph audit | Audio-only and video graphs pass paused shrink/extend, combined seek/stop, IMediaPosition stop setter, public position/state queries and completion; production endpoint conversion remains linked. |
| Effect audit | All eleven GUIDs pass completed stopped updates, NORESTART, NODOWNLOAD/Download, dirty Start, query-failure preservation and retry. Real USB PID completion reports clear provider status for all eleven types without a client Stop. |
| Codec / WinMM / DirectInput | 49 checks: 46 pass, three i386 seccomp SIGSYS skips. Full USB suite passes. |
| ABI / target / API | 3,724 ABI checks pass with the repository's unavailable-m32 fallback. Nine i686 COFF units compile; inherited GSM symbols do not collide with 11 SDK libraries. API generation/freshness pass. No header changes or new ABI entries are needed. |
| UI | Five real-toolkit checks pass; Recorder, Mixer, Media Player and Multimedia/codec/Sounds frames reviewed. |
| Canonical media | Still blocked: eight passes, 16 forced LeakSanitizer/ptrace shutdown failures. Log audit finds no C assertion/ASan/UBSan failure; actual transport completion markers are present. No sanitizer requirement was weakened. |

Exact commands and logs are in the P2 section of
`build/codex/fx-bc-mm-report.md`. No policy decision is needed. Lead runtime
checks must include pause/change-stop/resume through both position interfaces
and natural PID completion followed by updates/Download/Start without an
intermediate status call. Earlier media, physical-device, original-application
and separate Direct3D qualification remains with the lead.

## Review fix round: transport boundaries and effect transactions

The five findings in `fx-bc-mm-review-1220.md` were compared with production
code and the following primary sources before editing implementation:

- [MCI_PLAY](https://learn.microsoft.com/en-us/windows/win32/multimedia/mci-play)
  defines the default endpoint as the media end. A graph playing its full
  duration should omit MCI_TO. A selected exclusive millisecond stop maps to
  the containing display frame at stop minus one millisecond; playback endpoint
  conversion must round down, while seek/start round-trip conversion retains
  its existing round-up rule.
- [QuickTime parser](https://learn.microsoft.com/en-us/windows/win32/directshow/quicktime-movie-parser-filter)
  exposes separate audio and video streams. Follow the existing MPEG adapter's
  longer-stream completion rule for QuickTime too, retaining the final video
  frame without indexing past its source frame map. This is the adapter's
  explicit presentation policy; no Windows differential run is claimed.
- [Preferred device ID](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/accessing-the-preferred-device-id)
  and [waveOutOpen](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-waveoutopen)
  require default playback to follow the user's preferred endpoint. WAV, AVI/
  ActiveMovie and digital CD must open the wave mapper; explicit public WinMM
  device IDs remain explicit. Existing runtime tests cover frozen open handles.
- [Effect Start](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417955(v=vs.85))
  requires downloading changed parameters unless NODOWNLOAD suppresses it.
  Restart a playing dirty effect by stopping before its replacement download;
  preserve dirty state across download failure for retry.
- [Effect SetParameters](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417952(v=vs.85))
  requires a rejected NORESTART update to leave parameters intact. Validate
  into a copy, reject before committing, and reject mutually exclusive update
  flags. START requests one iteration; default parameter replacement retains
  the playing effect's iteration count.

The Resource Kit's read-only `wrkc12_1.htm` MCI/stream routing,
`wrkc12_2.htm` line controls, `wrkc12_3.htm` video services,
`wrkc23_2.htm` Multimedia preferences and `wrkappd_3.htm` installed components
were rechecked. The new regressions exercise production conversion, decoding,
MCI-to-wave routing and DirectInput effect calls; no new ABI is needed.

The class audit also reproduced longer-audio truncation in ordinary RIFF AVI
through production MCI. Its presentation frame count now follows the longer
PCM track, with a separate source-frame count for safe final-frame hold.
Authored AVI and QuickTime clips both test two-second playback, audible-frame
count, playing/stopped transitions, a seek into the held tail and replay.
The graph fixture links the production MCI endpoint converter, including
25/30/30000-over-1001 fps boundaries and selected stops in the last frame.

The default-routing audit found that the shared `CiukiAudioAcquire(rate)`
entry used by DirectSound and PlaySound retained the original primary engine
when preferences changed. Resolve positive-rate default acquisitions through
the existing mapper, keeping the worker-only zero-rate acquisition separate
and preserving engines already retained by an open object. PlaySound must
remember its source's actual engine when replacing/cancelling it across a
preference change. This follows the same preferred-device contract above;
no public signature, record, memory cap or new endpoint capability is added.

### Review fix-round verification

Final source checks on 2026-11-06, after checking `date`; exact commands and
negative-control logs are recorded in `build/codex/fx-bc-mm-report.md` under
“Review fix round”. Existing work remains uncommitted.

| Check | Result |
| --- | --- |
| Five original findings | Runtime reds retained for graph Run, QT 2-versus-50 frames, MCI preferred routing, dirty effect Start and rejected-gain mutation. All supplied defects fixed. |
| Same-class audit | Ordinary AVI longer-audio duration and shared default acquisition also fail before their fixes. Final AVI/QT MCI traces contain full two-second PCM/hold/seek/replay completion; shared-default/PlaySound registry checks pass across preference changes. |
| Codecs | All 35 tests complete: 34 pass, one i386 SIGSYS skip; actual graph/MCI converter, 25/30/30000-over-1001 boundaries, deterministic PE/store and ASan/UBSan fuzz. Combined codec/audio/input run: 49 tests, 46 pass/three skips. |
| Final WinMM/DirectInput | 14 tests, 12 pass/two i386 SIGSYS skips. Both optimized/sanitized runtime variants and all eleven effect GUIDs pass deep rejection, dirty stopped/playing restart, NODOWNLOAD, one-iteration START and device-full retry. |
| Native audio / USB / DOS | Native audio 14 groups, 58,947,831 checks; USB complete including all eleven PID report types; DOS all 24 groups. All pass. |
| Canonical media gate | 24 tests: eight pass, 16 forced LeakSanitizer/ptrace shutdown failures. All 16 have the required shutdown markers and no C assertion/ASan/UBSan runtime error. Completion traces include the new longer-audio checks. Gate remains blocked, not green. |
| ABI / API | All 3,724 target/native oracle checks pass; m32 runtime -31 uses the repository fallback. No public header addition/change in this fix round. API generation and freshness check pass. |
| Target / symbols | Nine selected guest units compile to i686 COFF with production flags; fresh native i686 GSM adapter has no external strong-symbol collision against all 11 SDK archives (`nm`). |

No owner decision is needed for the five fixes. Lead checks include the
unmodified LSan media gate and skipped i386 cases outside this sandbox;
canonical image/hash, boot smoke/acc-t23; real graph selected/full endpoints;
unequal-track AVI/QT playback; simultaneous explicit/default device routing;
and physical PID dirty restart/rejection/retry. Earlier original-media,
physical-device and separate Direct3D-lane qualification remain outstanding.
No QEMU, systemd scope, image build, Git index/commit/merge/push or diary edit
was performed.

Final routing failure-path check: [Microsoft PlaySound](https://learn.microsoft.com/en-us/previous-versions/dd743680(v=vs.85))
requires a NULL sound name to stop the process's waveform sound. Cancellation
must use the retained source engine and must not depend on selecting/opening
a new preferred output. Add an unavailable-default cancellation regression
before moving that operation ahead of positive-rate default acquisition.

The unavailable-default cancellation regression failed at PlaySound(NULL)
before its fix (`fx-bc-mm-fix-cancel-red.log`). After cancellation was moved
ahead of default acquisition, both sanitized and optimized production runtime
variants pass (`fx-bc-mm-fix-cancel-final.log`), including source registries on
both controllers. A fresh final target sweep again compiles all nine i686 COFF
units and checks GSM symbols against eleven SDK libraries
(`fx-bc-mm-fix-target-final.log`). No ABI/header input changed in this final
continuation; all remaining qualification and decisions are unchanged.
