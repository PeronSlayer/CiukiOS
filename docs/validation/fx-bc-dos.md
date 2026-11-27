# DOS beta completion audit (fx-bc, DOS lane)

Research date: 2026-11-05 (workstation `date -Is` checked before writing).

## Primary sources and decisions

The owner's read-only Windows 98 Resource Kit was read at
`/home/peronslayer/Desktop/CiukiOS/build/rskt`:

- Chapter 25, `wrkc25_3.htm`, Changing PIF Files, Changing Memory Settings,
  and Running Games: properties belong to each executable; MS-DOS mode
  closes applications, unloads Windows except its stub, and runs the
  program's CONFIG.SYS/AUTOEXEC.BAT. Chapter 25 `wrkc25_5.htm` describes
  ordinary DOS programs in separate V86 VMs with protected-mode drivers.
  These are distinct execution modes; NTVDM is not the reference.
- Chapter 11, `wrkc11_1.htm`, Printing Support for MS-DOS-based
  Applications: a spooler virtual device captures printer-port output into
  the common 32-bit spooler. DOS output is RAW, not an EMF rendering.
  Decision: retain the existing queue/publication and credential checks;
  give LPT1, LPT2 and LPT3 separate capture state and job boundaries.
- Chapter 21, `wrkc21_1.htm`: Win32/Unimodem settings do not configure DOS
  modems. DOS applications use their serial port and modem command set.
  Decision: verify the existing exclusive physical COM lease and UART/BIOS
  transport; do not claim that a disconnected null UART is a modem.
- Chapter 10 `wrkc10_8.htm` and chapter 28 `wrkc28_5.htm`: VFAT long names
  and short aliases identify the same file through the IFS. The existing
  `dos_unified_lfn.inc` already implements this contract. Reuse and test it
  rather than adding a second namespace.

Internet sources checked before implementation:

- Microsoft's [Setting Properties for MS-DOS-Based Applications](https://techshelps.github.io/MSDN/DNWIN95/HTML/S65BF.HTM)
  (original Windows 95 Resource Kit text, mirrored): Program, Font, Memory,
  Screen, Misc and Advanced semantics.
- Microsoft [Standard Clipboard Formats](https://learn.microsoft.com/en-us/windows/win32/dataxchg/standard-clipboard-formats):
  CF_OEMTEXT is OEM text; CF_UNICODETEXT is UTF-16 text. Keep the existing
  strict Unicode/OEM conversion and reject an unsupported guest page before
  injecting keys. The unified guest currently pins CP437; accepting CP850
  in the clipboard alone would not implement DOS code-page switching.
- Microsoft [Long Filename Specification](https://www.karry.cz/download/longfilename.pdf),
  sections 3 and 6: one FAT namespace, long and short names and explicit
  extended DOS services. Shipped behavior and qualification are already
  detailed in [fx-lfn.md](fx-lfn.md).
- Upstream [FreeDOS INT 21h dispatcher](https://github.com/FDOS/kernel/blob/master/kernel/inthndlr.c):
  DOS code-page services belong to the DOS NLS implementation; do not
  change clipboard metadata independently of the kernel's tables.
- Microsoft SDK [Q75338, Determining Windows Version, Mode from MS-DOS App](https://jeffpar.github.io/kbarchive/kb/075/Q75338/)
  (archived original): DOS programs use INT 2Fh/160Ah and 1600h to detect
  enhanced Windows. Decision: make the PIF prevent-detection control real:
  default to the existing hidden behavior; when cleared, answer the
  Windows 98 compatibility version (4.10) in both V86 and DPMI calls. This
  does not advertise arbitrary VxD services or support for loading Windows.
  Hidden calls keep the original guest interrupt chain and return tracking;
  the ROM default leaves registers unchanged. The broad VM regression
  caught an initial hidden-path interception that skipped VME return
  observation; it was corrected before the final rerun.
- The MIDI Association's [General MIDI](https://midi.org/general-midi) and
  [Universal System Exclusive Messages](https://midi.org/midi-1-0-universal-system-exclusive-messages)
  define GM System On (non-real-time 09/01) and Master Volume (real-time
  04/01). Chapter 12 `wrkc12_1.htm` explicitly describes Windows 98's
  kernel software wavetable, shared with virtual MPU-401. Decision: correct
  bounded SysEx handling in the existing MIDI parser. Its 16 FM families
  remain insufficient evidence for the complete GM sound set; do not
  relabel that synthesizer as a wavetable or claim timbre completion.

## Evidence and outstanding requirements

## Round 2 decisions

Research/update date: 2026-11-06; workstation date checked before recording.

Windows 98 remains the behaviour reference without waiting for a lead decision.
The remaining features are implementation work, not exclusions from the beta.
The Resource Kit chapter 25 table 25.2 explicitly includes HMA, global memory
protection and ROM emulation. The original Microsoft property-sheet description
above defines the configuration wizard and video settings. DOS applications
configure external modems through COM rather than Unimodem (chapter 21).

For the MIDI sound set, reuse Allegro 4's original GM FM patches rather than
inventing another family mapper. Upstream sources inspected through the GitHub
connector: [melodic bank](https://github.com/liballeg/allegro4/blob/master/src/misc/fm_instr.h),
[melodic-mode percussion](https://github.com/liballeg/allegro4/blob/master/src/misc/fm_emu.h),
[driver](https://github.com/liballeg/allegro4/blob/master/src/dos/adlib.c) and
[giftware licence](https://github.com/liballeg/allegro4/blob/master/docs/src/license._tx).
These supply 128 GM programs and the 47 GM percussion notes, including
individual envelopes, waveforms, feedback and levels. Keep the upstream data
and notices. An FM sound set is not a claim of Microsoft's wavetable samples;
GM program/percussion semantics and polyphony must be tested independently.

Per-program serial policy uses the same pre-boot physical COM lease path as
catalogue games. A four-nibble CREATE route selects Default, Null, Disabled,
or a standard ISA COM base for each guest COM port. Persist the base choice,
resolve it against this boot's enumerated ports, and fail locally on an absent
or occupied requested modem. Never substitute a null device for an explicit
modem request. Per-program settings override the catalogue defaults, since
the executable's properties are the Windows 98 reference unit.

Parallel capture follows the upstream Linux PC parallel driver's register
map and ECR mode definitions ([parport_pc.c](https://github.com/torvalds/linux/blob/master/drivers/parport/parport_pc.c)):
EPP address/data at base+3/+4 and ECP FIFO/configuration/ECR at
base+400h/+401h/+402h. Use a bounded 16-byte software FIFO, propagate spool
backpressure through ECR full/EPP timeout, and drain only to this VM's RAW
queue. DMA uses the existing virtual 8237 checked-memory transfer service;
it never programs physical DMA. Legacy 3BCh retains its three SPP registers.

Resource Kit `wrkc25_3.htm`, Changing PIF Files, specifies executable folder,
`\Windows\PIF`, then the DOS PATH, followed by Apps.inf and default settings.
Apply that lookup order. A found malformed PIF is an error rather than a
reason to silently adopt another program's settings. Saving a PIF continues
to write beside the executable; it must not overwrite a shared fallback.

The user explicitly permits `ASAN_OPTIONS=detect_leaks=0` for sanitizer
executions under this sandbox's ptrace limit. Runner source and its own
group-specific sanitizer settings remain unchanged. Report address/undefined
behaviour checking separately from unavailable leak checking.

Host commands, results, frame review and integration checks are recorded in
`build/codex/fx-bc-dos-report.md`. Host evidence never qualifies QEMU,
hardware, a physical modem or physical printer operation. Inventory rows
must retain any unimplemented behavior explicitly.

Final broad VM fixture: 183338496 checks reach PASS, including the restored
hidden-probe VME/PVI return tracking, serial/modem, MIDI, PIF and paging
paths. Its process exits with the sandbox LeakSanitizer fatal error; it is
not a green sanitizer result. Eleven changed kernel integration units and
the DOS client/clipboard compile with canonical i686 flags. The ABI runner
compares 3677 actual target/native records before the same LSan exit
blocker. Four real-toolkit property frames were reviewed and pinned in
`tests/host/desktop/test_dosbox_ui.py`. LPT2/3 absence and ignored GM System
On were reproduced by the added regressions before their production fixes.


## Round 2 final implementation evidence

This section supersedes the round-1 test-exit observations above. With the
user-requested `ASAN_OPTIONS=detect_leaks=0`, the complete VM fixture exits
successfully after **183354910 checks**. The ABI section exits successfully
with **3687 target/native contract checks**; its i686 layout is extracted
using the kernel flags, while the sandbox-unavailable 32-bit Linux runtime
uses the runner's supported fixed-width native fallback. The command remains
136 bytes; the only new CREATE input is `port_routes` at offset 132. Every
new constant and offset has an oracle row. The API reference was regenerated.

The production profile suite (five tests), clipboard fixture, LPT fixture
(three tests), real-toolkit UI suite (three tests, five reviewed frames),
focused serial/modem and native MIDI fixtures pass. Canonical i686 flags
compile the changed kernel units, DOS client and clipboard. The final full VM run includes assigned
system COM routes, nonstandard bases, missing ports and route swaps; focused
serial and kernel compilation also verify those paths. No global memory
or resident cap changed. The added dispatch slots cost two fixed port
records per VM, and the second MIDI chip costs 3276 host-model bytes per
native/VM renderer; controller size is 580 bytes. FIFO storage is fixed,
without allocation proportional to a guest RLE count.

A controlled old/new MIDI waveform test reproduces the old eight-program
family collapse: programs 0 and 1 both hash to `a1ab9a77` with the HEAD FM
mapper (exit 1); the new bank yields `d33ed891` and `f3e7d5cf` (exit 0).
The committed MIDI fixture checks that these two programs differ and that
all 175 melodic/percussion patches actually render audio. It also checks
36 voices, 16 channels, active-note patch lifetime and the second chip.
The production VM test exercises second-chip output after event overflow,
including rebuilding both register banks. Source banks and the complete
upstream giftware notice are retained in `third_party/allegro4`.

The full file API runner remains **5/7 green groups, exit 1**: its
`logical-chainwalk` and `failure` groups explicitly replace ASAN_OPTIONS
with `halt_on_error=1`, re-enabling LeakSanitizer. Both reach their functional
PASS and then fail the known ptrace finalization. Those group settings and
the runner itself were not changed or bypassed. Native LFN and all five
amendments pass in both provider paths. These red exits are still reported
as red, and none of the leak-disabled tests qualifies leak checking.

**The lane is not complete.** Windows 98 defines the remaining behavior;
no new scope decision or permission is requested. DOS-3/9 still lack the
real-mode takeover/custom boot configuration, several PIF memory/video
controls, wizard and complete foreign settings. DOS-6 still needs complete
GM controller and wavetable/listening/performance qualification. DOS-10/CB-5
still lack guest-selected NLS/font/path switching. DOS-11 lacks ECP service
IRQ/reverse peripheral behavior and durable unpublished-job recovery.
DOS-12 now selects all eight assigned native COM ports, including non-standard
PnP/PCI bases; its remaining work is external-modem confirmation. Guest/hardware
validation remains outside this host-only lane. All eight inventory rows
retain explicit remaining work; DOS-12 is done (host), with physical confirmation explicitly pending.


Assigned COM port completion: Microsoft documents communication resources by
logical COM name ([resources](https://learn.microsoft.com/en-us/windows/win32/devio/communications-resources),
[handles and exclusive access](https://learn.microsoft.com/en-us/windows/win32/devio/communications-resource-handles)).
The production native driver assigns `ciuki_com_status.number=index+1`
(`drivers/com.c`) to ISA, PnP and PCI resources. Extend CREATE route nibbles
7–14 to system COM1–COM8 and resolve by that published number. This supports
nonstandard assigned bases without persisting a temporary lease generation
or permitting arbitrary I/O. A missing requested logical port is an error.

## Round 3 source decisions

Research date: 2026-11-06 (`date -Is` checked before writing).

The MIDI Association's [controller and RPN table](https://midi.org/midi-1-0-control-change-messages)
and [1996 MIDI specification](https://midi.org/midi-1-0-detailed-specification)
are the reference for modulation, pressure, pedals, channel modes and RPN
pitch-bend sensitivity/fine/coarse tuning. Preserve the GM1 single sound bank;
unrecognized bank/NRPN/effect messages must not corrupt RPN state or notes.
Reset All Controllers preserves the selected program, channel volume, pan and
RPN parameter values while clearing performance controllers, pedals, pressure,
pitch wheel and RPN selection. All Notes Off respects pedals; All Sound Off
silences even held voices immediately. Use OPL vibrato for modulation/pressure,
without changing the stored patch, and bounded integer pitch arithmetic.

The Resource Kit chapter 25 explicitly distinguishes MS-DOS mode from V86
sessions: the former unloads Windows and boots custom CONFIG.SYS/AUTOEXEC.BAT.
The current unified-DOS contract instead mandates a resident VMM and a fixed
DFV2-bound boot. This is a cross-contract integration dependency, not evidence
that an exclusive VM implements real-mode MS-DOS mode. No VM-only path will
be relabelled as a physical real-mode takeover.

For PIF lookup, chapter 25 `wrkc25_3.htm` defines the AUTOEXEC PATH, Apps.inf
and migrated `_default.pif` fallbacks in addition to executable/Windows/PIF.
Resolve the actual guest's AUTOEXEC rather than a Unix process PATH. Keep
bounded parsing, case-insensitive DOS paths, executable/companion matching
and first-match precedence; unknown startup control flow must not be executed
in the native properties process. A malformed selected settings source is an
error, not permission to silently select another program's settings.

Microsoft's archived [Q130971, APPS.INF settings](https://jeffpar.github.io/kbarchive/kb/130/Q130971/)
distinguishes ignored legacy hints (`exc`, `lml`, `rvm`) from implemented
settings. Map supported entries to the same saved profile as the property
sheet. Refuse unsupported required options instead of adopting an apparently
valid but ineffective profile. Companion files distinguish equal executable
names; parameter text is never executed by the native importer. The copied
Microsoft article is used only for research; no Windows settings database is
redistributed.

Initial environment is a shell allocation, not an XMS/EMS pool cap. The
upstream [FreeCOM initialization](https://github.com/FDOS/freecom/blob/master/shell/init.c)
uses `/E` to size the initial environment up to 32768 bytes. Pass that
per-program value before the session's first EXEC; changing it by typing SET
after startup would not implement the PIF control. Auto retains 1024 bytes.
The XMS [HMA services](https://www.phatcode.net/res/219/files/xms20.txt)
report absence with function 00h DX=0 and refuse function 01h with BL=90h.
A cleared Uses HMA control applies those responses in this VM only. No global
memory cap, HMA mapping or other VM's state changes.

The Windows 95 PIF SDK header published with the upstream
[386MAX source](https://github.com/sudleyplace/386MAX/blob/main/INCLUDE/PIF95.H)
defines `ENVSIZE_MAX=4096`, `fNoHMA=2000h` and the environment group following
the batch field. Therefore the PIF control is limited to 4096 bytes, even
though FreeCOM itself accepts more. The binary VMM record stores the initial
environment at 1A6h and DPMI at 1A8h; HMA uses the 386 flag word. These format
facts are used without copying the upstream implementation. NTVDM execution
behavior is not used as a DOS-session reference.

## Round 3 implementation and verification

Verified on 2026-11-06 after checking workstation `date -Is`. The final
source includes rounds 1 and 2, still uncommitted, and these additions:

- DFP8 initial environment/Uses HMA, including DFP1–7 migration, the real
  Memory controls, CREATE validation, pre-EXEC shell query and XMS behavior.
  The binary command remains **136 bytes**. `ciuki_dosvm_boot` is 8 bytes
  at command offset 20 (environment at 20, flags at 24), aliasing CREATE's
  otherwise-unused state/reason outputs. Every new constant, record,
  alignment and field has an ABI oracle entry. CREATE clears the input
  flags before returning its reason output. The reference was regenerated.
- Initial environment and HMA binary PIF import/export; Apps.inf selection
  by executable/companion, section, parameters, limits and option codes;
  migrated `_default.pif`. A malformed or unsupported selected source leaves
  the profile unchanged. LowMem rounds upward because it is a minimum;
  independently requested EMS/XMS locks combine without cancelling each other.
- GM RPN bend sensitivity/fine/coarse tuning, null selection and NRPN
  isolation, modulation/channel/key pressure, sostenuto/soft/sustain pedals,
  one-for-one repeated-key release, channel modes and controller reset that
  retains program/volume/pan and parameter values. The VM initializes the
  same channel defaults as native MIDI. Controller state is now 772 bytes;
  the two OPL chips are still 3276 bytes each in the host model.
- ECR service threshold/DMA-terminal IRQ latching, enabled SPP ACK edges,
  LPT1 IRQ7/LPT2 IRQ5 advertisement and reverse-write/read isolation for the
  generic RAW sink. The existing physical-port engine remains the path for
  a real reverse-capable peripheral. No reverse data source is fabricated.

  Final upstream register review corrected Config B intrLine encoding:
  codes 1 and 7 denote IRQ7 and IRQ5, so Config B is 0Bh for LPT1
  (IRQ7/DMA3) and 38h for LPT2 (IRQ5/no DMA). The tests check both decoded
  resources as well as the IRQ actually raised; IRQ numbers are not copied
  directly into the encoded field.
- Committed RAW capture checkpoints and native-worker recovery. The data
  file is held with VFS_DENY_ALL through publication. Recovery requires a
  read-open, validates the stored prefix against the actual file extent,
  retains that read handle while rechecking final publication, and then
  uses the common queue. A first partial checkpoint, short data or live
  producer cannot become output. An interrupted checkpoint replacement
  preserves a complete backup. Data not yet checkpointed is not durable.

Final host results (exact commands and exit codes are in the implementer
report): ABI **3695** target/native checks, full VM **183368850** checks
(maximum record 237 bytes), DOS profiles 5 tests, toolkit/i686 3 tests,
session wrapper 4 tests, LPT 3 tests, shared printing 6 tests and the focused
clipboard and native MIDI fixtures pass. The new Memory frame was reviewed
through the actual toolkit and pinned alongside the five existing frames:
SHA-256 `3b4f68c0b5165764af7435e09ee5c2e06dc656627cfdf4da5cdef41ac1e0adb1`.
The SDK also compiles the changed common spool worker code for i686.

Controlled HEAD regressions reproduce three defects: the old mapper emits
no modulation vibrato (exit 1 versus 0), the old common spooler ignores a
recoverable DOS checkpoint (assertion failure), and the old assembled shell
does not query the initial environment (assertion failure). New fixtures
pass. Scratch controls and the old-code failure's private queue were removed.

The unchanged file-API runner is still **exit 1, five of seven groups green**.
`logical-chainwalk` and `failure` replace ASAN_OPTIONS with
`halt_on_error=1`; LeakSanitizer then fails under the sandbox's ptrace
restriction. The failure-diagnostics group explicitly prints functional
PASS first. Neither failing exit is counted as green, and no script option
was overridden. All other sanitizer executions use the user-approved
`ASAN_OPTIONS=detect_leaks=0`; they do not provide leak-checking evidence.

No global memory limit changed, no new panic path or vendored C implementation
was added, and no QEMU/systemd/image build, diary edit or Git mutation was run.
The conditional duplicate-symbol requirement is not triggered: Allegro's
vendored files are data headers, with no `.c` inclusion or external library
definitions.

## Remaining work and exact external dependencies

This audit **does not declare the lane complete**. Windows 98 behavior is
still required; the following items are not approved omissions.

| Row | Remaining implementation | Exact dependency outside host-only lane validation |
| --- | --- | --- |
| DOS-3 | Protected; window/font/toolbar restore policy; selectable fast-ROM/dynamic-video paths; Suggest/Configuration wizard; complete foreign custom boot records; actual private AUTOEXEC PATH. | The wizard/custom boot depend on the real-mode handoff below. Current DOS video exposes synthetic ROM/native INT10 services only; there is no alternate guest BIOS path to select when ROM emulation is disabled. The current settings-only native API cannot read a dormant VM's private AUTOEXEC/environment. These need lead-reviewed boot/display/session interfaces before they can be represented as effective controls. |
| DOS-6 | A PCM wavetable provider and GM timbre/listening/target-performance qualification; intelligent MPU mode is absent. | The shared native/VM synthesizer remains FM. A wavetable implementation and its sample/cache budget are still missing, not hidden behind a host-test claim. Listening and target real-time qualification require the lead's canonical image/hardware pipeline. |
| DOS-8 | Green canonical sanitizer runner and runtime LFN/MSCDEX qualification. | Two groups' unchanged LSan finalization requires a host with usable ptrace/thread inspection; QEMU/image/hardware checks are explicitly forbidden in this implementer session. Existing native LFN operations themselves pass their tests. |
| DOS-9 | Actual VMM unload, real-mode disk/device ownership, custom CONFIG.SYS/AUTOEXEC batch startup, arbitrary DOS drivers and return/restart flow. | `unified-dos-contract.md` requires private V86/DPMI execution and VMM-owned native IFS, DOS=LOW and a fixed boot configuration. `dosmode.h` consequently classifies/mimics startup lines instead of booting them. There is no reviewed boot/storage handoff that can execute this private image after removing its VMM IFS owner. AGENTS.md assigns the architecture/interface review and canonical boot validation to the lead. An exclusive VM is not a substitute. |
| DOS-10 / CB-5 | Guest code-page/NLS/font/path switching, then runtime qualification. | DFV2_FEATURES=3Fh includes a single country-1/CP437 package; `dos_unified.c:nls_tables` rejects a different country/page. Native IFS/LFN conversions use `path_from_cp437`/`path_cp437`, and the raster BIOS/font path is CP437. A coordinated guest-kernel/bind/IFS/font contract extension and rebuilt qualified guest are required; changing clipboard metadata alone is invalid. |
| DOS-11 | Physical printer/reverse-peripheral qualification; no reverse byte stream exists for the generic RAW sink. | The common RAW queue has an output-only producer/worker interface (`apps/libprint/print.h`). Bidirectional status/data from a spool-managed physical printer would need the printing lane's port-monitor interface. Direct leased physical reverse paths already exist and pass the host register tests; actual peripherals cannot be qualified here. Checkpoint/IRQ/forward spool implementation is complete for the stated generic RAW sink. |
| DOS-12 | External modem/hardware confirmation only. | Requires an actual modem, the lead's canonical image and serial/hardware evidence. All configured COM routes, AT/control-signal transport, conflicts and teardown pass host checks. |

The missing wavetable and PIF behaviors are implementation gaps, not
environment failures. No source supports declaring them complete. No new
Windows-behavior or scope decision is requested; the lead must resolve the
cross-contract interfaces and run the external qualification, while the
listed implementation remains required.

Chapter 11 `wrkc11_1.htm` specifies RAW DOS spool capture. For crash recovery,
checkpoint only a committed data prefix and publish its private metadata by
atomic rename. Keep an exclusive VFS data handle for the entire live capture;
the common worker can recover the checkpoint only after that handle is gone.
This is an implementation decision derived from the repository's VFS sharing
and durable-rename rules, rather than a claim that Windows uses our disk format.


## Round 4 source correction and implementation decisions

Research/update date: 2026-11-06; workstation `date -Is` checked before recording.
This section supersedes the earlier scope assumptions about mandatory live
code-page switching, intelligent MPU mode and wavetable synthesis for DOS-6.

The Resource Kit Appendix A, `wrkappa_3.htm`, Changing the Code Page (lines
653–691), explicitly states that DOS programs and prompts use the page installed
by Setup; Windows 98 has no built-in facility to switch that page live. The
Resource Kit CHANGECP utility updates the installation and applies to all DOS
sessions after restarting Windows. Therefore the coherent installed US CP437
package (NLS, IFS/LFN paths, raster/TrueType and clipboard) meets DOS-10/CB-5's
mouse and clipboard requirement. Live INT 21h/6602 switching and implementing
that separate Resource Kit administration utility are not prerequisites for
these two rows. CP850 conversion remains independently tested; the guest is not
falsely advertised as a CP850 installation.

The MMA [Complete MIDI 1.0 specification, General MIDI Level 1 pp.2–3,7](https://www.freqsound.com/SIRA/MIDI%20Specification.pdf), PDF pages 146–147/151,
leaves synthesis technology and exact timbres to the manufacturer. Its 24-voice,
16-channel, 128-program, 47-percussion and controller requirements are the DOS
GM reference. The retained Allegro GM FM bank with 36 voices is a valid synthesis
choice; this is not a claim that a PCM wavetable renderer was implemented.
Resource Kit `wrkc12_2.htm` lists FM among supported synthesizer types, while
`wrkc12_1.htm` documents the additional software-wavetable architecture.

Creative's [Sound Blaster Hardware Programming Guide, section 5-5/5-7](https://www.phatcode.net/res/243/files/sbhwpg.pdf), PDF pages 79/81, defines the
SB16 MPU interface as UART/pass-through with Reset and Enter UART. The emulated
SB16 does not require an intelligent Roland sequencer to implement that device.
Microsoft's [MIDI driver components](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/midi-and-directmusic-components)
also distinguishes FMSynth, UART, DMusUART and SWMidi providers. Add an explicit
24-simultaneous-note melody/percussion fixture and verify all sixteen channels'
GM reset defaults, rather than turning optional synthesis/device architectures
into unimplemented prerequisites for DOS-6.

For Screen settings, the original Microsoft [DOS property-sheet description](https://techshelps.github.io/MSDN/DNWIN95/HTML/S65BF.HTM) and upstream distribution
of the [PIF SDK definitions](https://github.com/sudleyplace/386MAX/blob/main/INCLUDE/PIF95.H) distinguish window
restore/toolbar, text-ROM emulation and video allocation/retention. DFP9 exposes
these choices with effective renderer/VM paths. The fast route bypasses only the
unchanged private video stub, preserving TSR hooks. The compatibility route
executes that stub before the same synthetic BIOS service. Retained VBE backing
uses the existing admitted pool; it does not increase the memory cap. The toolbar
choice changes the full client viewport and input geometry. Remembered view state
is separate from configured Font/Screen defaults and survives toggling Restore.
The viewport clamps when the toolbar/zoom changes. Windows owns outer placement;
CiukiOS delegates that to its desktop and retains a fixed client-surface size.
The ABI remains 136 bytes, with three new constants and corresponding oracle rows.

Chapter 11 `wrkc11_1.htm` specifies RAW printer output from DOS into the common
spooler. It does not require a bidirectional byte stream from an abstract RAW file
sink. The existing physical-port lease has the separate register/reverse path.
Thus missing physical-peripheral qualification is a lead check, rather than an
unimplemented reverse protocol for an output-only RAW file. Host recovery, IRQs,
backpressure and common queue behavior remain the appropriate DOS-11 evidence.

### Exact unresolved guest interfaces

DOS-3 Protected is distinct from isolation between VMs. Resource Kit
`wrkc25_1.htm` (Improved memory protection) and Microsoft's original
[Introducing Microsoft Windows 95, Memory Protection](https://ftpmirror1.infania.net/sites/bitsavers/pdf/microsoft/windows_95/Introducing_Microsoft_Windows_95_1995.pdf)
require protecting the DOS system area against application writes, including
additional INT 21h parameter checks. The checked DFV2 v2 layout publishes resident
text/data/CIUKIDF ranges and selected structure pointers, not a complete
lifetime-tracked protection map or an initialization-complete sealing boundary.
Native SDA/SFT/CDS writes and user-selected output buffers share memory callbacks;
unclaimed guest NLS/FCB/device services also write application-selected buffers.

Cross-review established that sealing at final bind precedes INIT_TEXT hook
publication. Generic TF ownership also needs explicit composition with
`v86_prepare_return`; a monitor-only page window must not survive an IRQ/callback
or lose its single-step restoration. An incomplete monitor-only experiment was
removed completely; no cosmetic Protected checkbox or unsafe protection path is
included. Completion requires a reviewed guest-dispatch/binding/monitor extension
with the full map, sealing event and privileged-versus-user-buffer provenance,
then direct V86/DPMI, A20, mixed-page, FCB/NLS/device and callback regressions.
This is an implementation/interface dependency, not a media or sanitizer limit.

The DOS-9 real-mode takeover still conflicts with the resident-VMM/VMM-owned IFS
and fixed-boot contract. It requires a reviewed independent boot/storage ownership
and return interface. Suggest/Configuration, arbitrary foreign custom boot files
and private AUTOEXEC PATH discovery depend on that boundary or on a dormant
private-volume query service. Existing native settings APIs expose neither a
physical DOS boot backend nor the dormant private session's environment.
No exclusive-VM path is relabelled as unloading Windows. These are required
remaining implementations, not approved exclusions or a reason to await media.

Round-4 commands, final exit codes, reviewed frame hash and lead checks are
recorded in `build/codex/fx-bc-dos-report.md`. Earlier-round evidence remains
historical; no runtime/hardware result is inferred from host fixtures.


Outer-window restore limit: DFP9 restores the DOS client's zoom/font/scroll and
window/full-screen usage only. The current DOS client uses protocol v2, whose
CONFIGURE reports width/height (and optional resize serial), not position or
show state (`apps/desktop/protocol.c`, v2 CONFIGURE). V3 reports full geometry,
but this client has not migrated to that transport. Full Win98 window placement
restoration remains required alongside DOS-3: it needs desktop placement
reporting/restore integration, followed by move/minimize/maximize/relaunch tests.
Delegating window management to the desktop is not evidence that those saved
per-program placement semantics already exist.

## Round 5: lead decisions and physical DOS restart

Research/update date: 2026-11-06 (workstation `date -Is` checked before writing).
The two NEXT ROUND lead decisions supersede the former outer-placement and
live-storage-handoff dependencies above:

1. Extend the desktop protocol so CONFIGURE reports outer position and show
   state, and restore them per PIF on the next start. Implement both peers and
   version the addition, including ABI oracle rows.
2. Restart in CiukiDOS mode uses a complete clean shutdown, flush/unmount and
   the normal power/restart path. A one-shot loader configuration chooses the
   same unified CiukiDOS kernel in real mode on the same physical FAT32 C:.
   It runs the program's CONFIG.SYS/AUTOEXEC.BAT or global DOSSTART.BAT.
   EXIT, program end and WIN reboot to CiukiOS. There is no live transfer of
   storage ownership from the VMM.

Primary sources rechecked before implementation:

- Owner's read-only Resource Kit `wrkc25_3.htm`, lines 226–250: MS-DOS mode
  ends tasks, removes Windows, runs custom startup files and restarts the GUI.
- Original Microsoft [Q138996](https://ftp.zx.net.nz/pub/mirror/ftp.microsoft.com/MISC/KB/en-us/138/996.HTM):
  current configuration processes DOSSTART.BAT; custom configuration runs the
  selected startup files, changes directory and calls the program, then WIN;
  EXIT returns from a prompt. [Q148795](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/148/795.HTM)
  explicitly describes restart on return to remove real-mode drivers.
- Microsoft [WINDOWPLACEMENT](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-windowplacement):
  current show state and the normal position are separate; minimizing a
  maximized window must preserve its maximized restore state.
- Upstream [FreeDOS FAT32 boot code](https://github.com/FDOS/kernel/blob/master/boot/boot32lb.asm)
  and the pinned K2043 source `boot/boot32lb.asm`, `kernel/kernel.asm`,
  `kernel/config.c`, `kernel/ciukinit.c`: raw kernel entry is 0060:0000,
  BL carries the BIOS boot disk, and an absent CIUKIDF binding leaves local
  DOS FAT/block ownership intact. The existing fork is reused, not replaced
  with the reference kernel or an NTVDM design.

Implementation choices derived from those sources and the lead decisions:

- Desktop v2.2 extends v2.1. CONFIGURE adds a 20-byte placement record after
  its existing prefix; CREATE may append a versioned placement tail after
  the resize policy. Coordinates are outer screen coordinates; normal
  coordinates and independent minimized/maximized bits retain the return
  position. Old v1/v2.0/v2.1 packet extents remain unchanged. The DOS client
  uses the negotiated header on every transport, including clipboard RPCs.
  DFPA migrates DFP1–9 and saves placement separately from configured Run
  and font/screen defaults. Restore off preserves the stored placement.
- DOS_MODE v2.2 additionally carries the original profile identity, separate
  from the actual executable command/short alias. This keeps per-program
  custom files associated with the selected PIF. Explicit executable launches
  use the same restart request rather than refusing MS-DOS mode.
- `/System/DOSBOOT.CFG` is a private 512-byte loader configuration: the
  signature is `CDOSB001`, followed by one active ASCII bit and `DOSBOOT`.
  Native staging disarms it, commits both startup files, then arms it.
  The loader consumes the active bit and reads it back before loading DOS.
  Missing, malformed, wrong-size, conversion-journal and failed-consume cases
  cannot select DOS. The consumed state stays consumed on missing kernel or
  session failure, so the next boot selects CiukiOS. ESC can cancel the
  already-consumed selection. BOOT.CFG's existing options remain intact.
- The canonical image adapter copies the exact qualified nested KERNEL.SYS
  and COMMAND.COM bytes to `/System/DOS`, and read-back checks their equality.
  It also assembles REALDOS.COM and WIN.COM. No second DOS kernel and no
  commercial payload are introduced. The loader validates both extents against E820, stages at 40000h (above all
  loader scratch, which ends at 3E000h), and
  relocates the bounded raw kernel to 00600h without entering protected mode.
  The private CDOSREAL cookie together with BH=C7h selects the physical
  startup path in that same kernel; other boots retain the existing
  configuration lookup. Physical CONFIG.SYS lives under
  `/System/DOS`, so root CONFIG.SYS/AUTOEXEC.BAT are never overwritten.
- Custom DEVICE/INSTALL/DOS/memory/menu lines are processed by the real DOS
  kernel, rather than classified into monitor-provided substitutes. An owned
  primary shell wrapper is appended to keep EXIT effective. AUTOEXEC calls
  the requested program and then WIN.COM. Current configuration calls the
  Windows-folder DOSSTART.BAT, falling back to the root DOSSTART.BAT. The
  nonpermanent FreeCOM wrapper and WIN.COM flush DOS buffers before reset.
- The desktop uses G3 close/veto, auxiliary and session flush, descriptor
  cleanup and the existing orderly power path (LOGON restart when applicable).
  That kernel path flushes/unmounts volumes and quiesces DMA/devices before
  reset. No forced reset is accepted as the DOS storage boundary.
- New DOS_CONFIG, DOS_AUTOEXEC and DOS_BOOT keys reuse the existing typed
  SYSTEM settings service and administrator policy. Native callers never
  receive a SYSTEM file descriptor. The configuration, selector and immutable
  DOS payload subtree are sealed by resolved names without enlarging the
  bounded policy trie. DOS physical mode is an administrative machine-boot
  operation; Guest remains excluded. Host fixtures use ordinary scratch-file
  adapters; the security suite tests the actual SYSTEM service and raw denials.

Host commands, final results, limitations and the lead's QEMU/hardware checklist
are recorded in `build/codex/fx-bc-dos-report.md`. No image/QEMU/hardware result
is inferred from the assembled loader, CPU or filesystem host models.

Round-5 qualification boundary: the assembled loader model also executes the
actual DOS staging/relocation routine with a 70,001-byte kernel fixture, crossing
64 KiB, then checks entry CS:IP, BL/BH, real mode and exact copied bytes. DOS
shell/WIN fixtures execute their real machine code through libx86emu and observe
flush before reset. These are stronger than text-order checks but do not execute
the new unified kernel binary. The pinned rebuild attempt fails at 32-bit Watcom
`wmake` with SIGSYS (`Bad system call`); the source/patch/license pins pass and
the changed kernel entry assembles with the canonical Watcom/FAT32 NASM defines.
A stale cached kernel is not accepted as evidence for these changed sources.

Microsoft's [FAT specification v1.03](https://www.cs.fsu.edu/~cop4610t/assignments/project3/spec/fatspec.pdf),
FAT[1] clean-shutdown/hard-error bits, and the existing `autoscan_check` implementation
were checked before adding the loader's clean-volume gate. Consume the selector
first, then require both bits before real-mode entry. A reset following a failed
native flush consequently returns through the GUI/ScanDisk path instead of
repeating the DOS selection. Read-back models do not establish physical-drive
write-cache durability; power-cut checks remain with the lead.

Final audit additions: a fixed DOS surface now has the desktop's actual
Maximize/Restore caption action and system-menu choice, while Size remains
disabled. The placement fixture checks its real caption hit target. Cancelling
an already-staged DOS restart cannot silently succeed after a failed disarm:
the power dialog remains active, reports the error and permits retry. The
native adapter fixture also runs the real asynchronous power worker and checks
that DOS mode maps to CIUKI_POWER_REBOOT, never OFF or FORCE_REBOOT.

The broad boot fixture initially failed three console cases because its sleep
stub duplicated the newer framebuffer fixture's stub. Selecting that fixture's
existing `FBDEV_FIXTURE_SLEEP` seam fixes the test composition without changing
production console/framebuffer code or sanitizer settings. All 17 boot-mode
checks then pass, including the fixed loader extent and the original splash
photograph. DOS staging at 40000h leaves the loader's 30000h–3DFFFh scratch
untouched; the CPU fixture verifies that range, E820 refusal of either reserved
load extent, and removal of an old UPX CONFIG marker before raw-kernel entry.


The final entry-stack audit compared K2043 `realentry` with `boot32lb.asm`
`cont`: K2043 pushes AX/BX/FLAGS and calls INT 10h before its own CLI/SS
installation. A 0000:7C00 incoming stack would therefore corrupt the copied
kernel. The loader now validates the entire 40000h–61000h staging/stack window
with E820, and enters with SS:SP=6000:1000, beyond the maximum 5FA00h kernel
staging extent. The CPU fixture executes those actual K2043 prefix instructions,
checks the BIOS call's stack and unchanged kernel bytes, and verifies that
reserved staging or destination ranges are refused. This is still entry/loader
host evidence, not execution of the blocked rebuilt unified kernel.


Physical startup selection additionally requires the loader's private
`CDOSREAL` cookie at 0000:05E2 and BH=C7h. Only BL is an ordinary DOS boot
contract; BH can have any value. CIUKLDR clears stale cookies at entry, writes
this one immediately before physical entry, and the fork consumes it before
CONFIG. A separate fixture executes that exact pinned discriminator: valid
pair consumed once, ordinary BH=C7 without cookie, wrong BH/cookie and a normal
UPX CONFIG record. Unrelated UPX state and saved registers/flags are preserved.
The real-mode suite now contains five passing tests.

The final boot-prefix assertion includes the intentional stale-cookie
invalidation before discovery. All 17 boot checks pass with 527 free bytes
for the longest checked release title, within the fixed 48-sector loader.
The refreshed 19 loader-model, 16 menu and 12 fork-pin checks pass. NASM
assembles the final pinned kernel entry, but the fresh full fork rebuild
still stops at Watcom `wmake` with SIGSYS before C compilation.

## Review 1220: physical launch fields and working-directory audit

Research checked at 2026-11-06T12:41:41+01:00 after running `date -Is`.
Both blocking findings in `fx-bc-dos-review-1220.md` are addressed in source.

Microsoft [Q138996](https://ftp.zx.net.nz/pub/mirror/ftp.microsoft.com/MISC/KB/en-us/138/996.HTM)
describes the generated directory change and program call, after custom startup
and before returning to Windows. Microsoft's
[PROPPRG](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/ns-shlobj_core-propprg)
keeps the command line and working directory as independent PIF properties.
The owner's read-only Resource Kit `wrkc25_3.htm:226–250` again confirms that
this mode closes tasks and executes actual real-mode configuration. These
sources describe Windows 9x DOS mode, not NTVDM.

Repository comparison: `desk_w32_dos_prepare` resolves actual FAT short names,
then remaps native C: to V86 D: (and removable media to E:). The old DOS Box
restart branch forwarded that guest executable while omitting its explicit
directory. Physical DOS sees native root as C:. The old staging fallback
reloaded the profile's folder, so neither the guest command nor its launch cwd
was valid evidence of the required physical launch.

Decision and implementation: retain a separate pair of physical short aliases
before the V86 mapping. Carry them through the native launch vector; DOS Box
uses that pair only for physical restart, including explicit `--dos-mode`.
The DOS_MODE request keeps its original-path profile identity and appends the
explicit directory to the existing bounded packet. The authenticated handler
copies it into desktop state, and the worker takes its own immutable snapshot.
Staging gives it precedence over saved profile and executable-folder defaults.
No reverse mapping from a guest drive or long profile key is attempted.

The same-class audit covered Files/shortcut preparation, the native mailbox,
normal V86 launch, forced DOS mode, legacy typed/global requests, the packet
decoder, authorization/G3, staging fallback and batch/return ordering. The
additional directory defect was CD without a DOS drive switch. Generated
startup now switches the drive, changes directory, and branches to the owned
return wrapper if CD fails. Directory control characters, percent expansion and
batch operators are refused; malformed packet tails cannot become old packets.
Global restart clears stale directory state. Unsupported native removable
assignments and older explicit callers without physical aliases are refused
before shutdown. Typed physical commands retain custom-driver drive semantics.

FreeCOM's local upstream `cmd/chdir.c`, `lib/cd_dir.c` and
`shell/cmdtable.c` confirm that CD calls `cd_dir` without changing the active
drive, returns 0/1, and is not marked CMD_NO_ERRORLEVEL. The internet-checked
[command dispatcher](https://github.com/FDOS/freecom/blob/master/shell/command.c)
publishes that internal-command result to ERRORLEVEL; the upstream
[IF reference](https://github.com/FDOS/freecom/blob/master/docs/html/commands/if.db)
defines its threshold test. The added failure guard is therefore based on the
actual shipped interpreter's semantics, rather than on modern CMD.EXE's /D.

Regression evidence: before production edits, the new actual-client replay
failed independently for scenario 50 (guest D: observed instead of physical C:)
and 51 (no directory extent). The retained log is
`build/host/fx-bc-review-regression-before.log`. The final replay supplies the
new physical launch pair and also covers missing/empty physical information,
forced mode with its profile option off, unsafe/unsupported directories and
the exact 256/257-byte packet boundary. Launcher tests distinguish long profile
identity from non-~1 physical/guest aliases. Desktop tests exercise decoder,
authorization, tail truncation and state reset. The actual staging fixture
checks explicit cwd against stale defaults, cross-drive CD and custom startup.
Final commands/results are in the updated worktree report.

No public ABI/SDK record changes are needed for this correction. Existing
round-5 ABI changes and their oracle remain intact. The prior Watcom rebuild,
leak-enabled file-runner qualification, Protected/wizard/foreign-PIF/private-PATH
work and canonical runtime qualifications remain outstanding; this fix does not
close the broader partial lane. Lead runtime checks must launch a native-C:
program with distinct Start in and non-~1 aliases, then verify relative data
access and GUI return on the same qualified image.

## Integration img27 (beta-img27 merge)

Lead decisions of 2026-11-06 for the merge with fx-bc-pr and fx-bc-mm:

- General MIDI: the fx-bc-mm engine is the base (DMXOPL3 bank with two-layer
  patches, physical es137x MIDI routing, 44100/48000 rate conversion). This
  lane's 36-voice allocation on two OPL3 register files (native and VM), the
  full controller set (RPN bend range and fine/coarse tuning, sostenuto,
  soft, mono/poly, modulation, channel/poly pressure) and the shared
  `midi_fm_channel_init` are ported on top. A second layer takes only a free
  voice and a new note steals the oldest second layer first, so GM's 24-note
  minimum holds with two-layer patches. The Allegro 4 bank
  (`midi_gm_bank.h`, `third_party/allegro4`) is no longer used and was removed.
- Printing: fx-bc-pr's LPT model (reverse nibble/byte, IEEE 1284 Device ID,
  owner-file recovery through `cp_recover_queue`) is the base. This lane's
  16-entry forward ECP FIFO with RLE runs, wide EPP/FIFO cycles, Config B
  (LPT1 IRQ7/DMA3, LPT2 IRQ5, LPT3 IRQ7), the unified `dosvm_lpt_service`
  and the trusted shutdown drain are ported on top; ECR full/empty follow
  the FIFO. The `capture`/`capture.bak` checkpoint recovery is not kept;
  pr's owner-file recovery covers interrupted DOS captures. In SPP mode the
  data register reads back its latch (pr semantics).

## fx-bc-unsandboxed lane axq (2026-11-11)

The checks this lane could not run in the Codex sandbox (LeakSanitizer under ptrace, Wine
sockets, Watcom `wmake`) ran on the host. Results, the defects they exposed and their fixes
are in [fx-bc-axq.md](fx-bc-axq.md). The current-source fork builds with the pinned Watcom tools (KERNEL.SYS SHA-256 0958d6fc…bd9f, identical over three builds); run_unified_binding.sh, run_unified_file.sh and the 8-group file-API runner pass with leak detection.
