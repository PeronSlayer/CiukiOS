# Trident and AudioPCI upstream port validation

Implementation replaces the two adapted engines with Linux v6.12 units over
the private compatibility layer in `src/kernel/drivers/audiotrident/`.
Contract and primary-source decisions: [fx-audiotrident design](../design/fx-audiotrident.md).
The detailed command/results table, upstream hashes and lead reruns are in
`build/codex/audiotrident-report.md`.

## Inputs and admission

Pristine Git blob identities, retained notices, SHA-256 manifest, deterministic
source snapshot and every build-copy diff: `third_party/linux-audiotrident/`.
The source oracle verifies all bytes against the Git identities and snapshot,
and permits only the documented unsigned register-packing transformations.

| Upstream engine | Admitted IDs | Native transport |
| --- | --- | --- |
| Trident DX | 1023:2000 (upstream audio-class mask) | stereo S16, 48 kHz |
| Trident NX | 1023:2001 | stereo S16, 48 kHz, upstream TLB |
| SiS 7018 | 1039:7018 | stereo S16, 48 kHz, upstream record voices |
| ES1370 | 1274:5000 | DAC2/ADC, exact 44.1 kHz, native resampling, AK4531 |
| ES1371/1373/CT5880 | 1274:1371/5880 | DAC2/ADC, 48 kHz, AC97 and revision quirks |
| EV1938 | 1102:8938 | CHIP1371, EV1938 codec magic |

No upstream PCI ID or revision is filtered out. D0, valid assigned resources,
idle firmware DMA, codec identity, silent DMA progression and stop proof are
required. The hardware ledger records implementation, with no invented board
or tester evidence: 93 families, 657 ID entries, zero evidence entries.

## Host evidence

- `ASAN_OPTIONS=detect_leaks=0 nice -n 19 bash tests/host/audio/run.sh`:
  **20/20 groups pass**, including the new models, source oracle and i686
  namespace check. Production audio fixture: 58,859,903 checks pass.
- Independent numeric PCI/port/DMA models exercise all seven IDs and fourteen
  chip/revision configurations, a full playback period, upstream interrupt
  dispatch and period notification, copied capture/reopen, active-capture
  suspend/resume, native AudioPCI MIDI, absent/D3/codec/no-progress failures,
  retained quarantine on swallowed stop, TLB disable, bus-master clear and
  configuration restoration. The optional secondary SiS codec can be absent.
  Frontend matching checks every device number for five vendors, plus every
  revision on each admitted family.
- Nine port units and four integration units compile with canonical i686
  CFLAGS, including the 4 KiB frame bound. The final `nm` check sees 76
  namespaced globals, no internal duplicate, no unresolved private helper,
  and no collision with 36 other built objects/libraries.
- Source/ledger host tests: **19 pass**. Explicit waveform/YMFPCI modules:
  **12 pass**. Manifest: **26 hashes pass**. Ledger generate/check pass.

Old Trident/AudioPCI register-image expectations in `voice_test.inc` and
`second_set_test.inc` are superseded by `audiotrident_test.c`: upstream
initializes and resets the whole engine, allocates voices from bank B's top,
uses NX translation tables and delivers capture IRQs. The retained ALi,
SB16/VIA, transient publication, service recovery, multiple-device, native
mixer and copied-capture tests pass. Their register models now admit the
upstream codec reset, model the interrupt-summary bit and locate the actual
programmed Trident voice. Host RAM has physical/direct-map-equivalent 16 KiB
alignment for the NX table; production DMA is unchanged by this fixture fix.

LeakSanitizer and i386 H1 are deferred as directed for this sandbox; no result
is claimed for them. An extra recursive unittest discovery command was
cancelled after entering unrelated Win32 build tests; the final runner
waveform evidence uses explicit modules. No QEMU, image build, systemd scope,
index/history mutation or diary edit was performed.

Broader repository checks have unrelated failures: the display-name test
flags four unchanged hardware-report allowlist lines; credits/inventory omit
existing third-party imports. The new import is classified and credited, but
its directory is untracked until lead integration, as required by this task.
The report enumerates the baseline discrepancies; they do not change the
audio suite result.

## Remaining evidence

| Piece | Required tier |
| --- | --- |
| Leak checks and i386 AudioPCI/Win32 integration | lead outside sandbox; exact commands in report |
| Complete kernel link, boot budget, source/package inclusion | lead canonical build |
| AudioPCI device output, capture and IRQ under emulator scheduling | lead QEMU ES1370 suite; no QEMU run here |
| DX/NX/7018, ES1371/CT5880/EV1938 analogue routes, shared INTx, recording quality and suspend | real board or tester logs |

No owner/lead design decision is needed for this implementation. Hardware
qualification and integration remain lead-owned. Optional Linux ALSA
endpoints, gameport and Trident MPU401 publication are not native endpoints;
the complete hardware units compile, with gameport in upstream's disabled
configuration, and base PCM remains the existing native interface.

## Continuation round 2

Revalidated on 2026-11-25 (clock checked with `date` before writing). The
directed implementation is complete; this continuation required no additional
driver or public-interface change. The upstream Makefile/wrapper, hardware
creation, revision quirks, codec and memory helpers were re-read from Linux
v6.12 and checked against the private adapter and its pinned blob identities.
All nine port units are built and their private symbols resolve internally;
their remaining imports use existing kernel services. No GPU-lane/xddx/DRM
interface is required.

Fresh sequential host evidence: **20/20 audio groups**, **58,859,903 production
checks**, **19 source/ledger tests**, **12 waveform/runner tests**, **13 canonical
i686 compilations**, **26 hashes**, and ledger generate/current/check all
pass. The explicit `nm` audit again finds 76 namespaced globals without a
duplicate, collision or unresolved private import across nine units and 36
other built objects/libraries. Exact commands and `round2-` log names are in
the report's Round 2 verification table. Earlier unrelated inventory/display
failures remain documented; this continuation does not claim they passed.

The invocation-only `ASAN_OPTIONS=detect_leaks=0` exception follows the lead's
sandbox instructions. Normal LeakSanitizer and i386 H1 reruns remain lead-owned
outside the sandbox, followed by canonical integration and device/board
evidence listed above. No new hardware qualification is claimed. No new
implementation decision or cross-lane interface is needed.

## Integration round

Revalidated on 2026-11-25 after checking `date`. All ten directed conflict
files now contain both ports' capabilities. SiS7018 retains private backend
kind 20; EMU10K1X uses 21. Both whole-driver build recipes, models and target
groups remain. Generic descriptor allocation excludes EMU10K1 and audioroute
native ops; stopping IRQ and DMA allocation retain both lanes' rules.
No public ABI/SDK header, upstream input or sanitizer default changed.

Fresh sequential evidence, with the directed invocation-only
`ASAN_OPTIONS=detect_leaks=0` sandbox exception:

- Full audio suite: **23 groups, zero failures**, 16,345,324 production checks;
  includes both upstream models, audioroute lifecycle/fault tests, i686
  compilation and namespace audits. The final audiotrident `nm` audit checks
  nine units/76 globals against 95 other objects/libraries without collisions
  or unresolved private imports. EMU10K1 checks 22 units/176 globals;
  audioroute checks five units/92 globals.
- Ledger generation/current/schema/source checks pass: **94 families,
  654 IDs**, all eight existing evidence entries retained. All **14** ledger
  host tests pass. No vendor/device identity from either parent was lost;
  audioroute supersedes the older unmatched Intel/NVIDIA rows.
- Release inventory: **3/4 tests pass**. Both merge parents already omit
  classifications for linux-forcedeth, linux-pata-amd, linux-r8169-6.12,
  linux-sis900 and xf86-video-sis-0.12.0. No existing source or CD include
  entry was lost in resolution; all integrated audio imports remain listed.
- Credits: **9/10 tests pass**. Both parents already omit the
  `third_party/mesa-21.3.9` reference reported by directory coverage.
  Audio source inventory, dialog/document parity, widths and notice paths
  pass. These repository-wide catalogue failures remain for their owning
  integration lanes; they are not green evidence.

Exact commands, results, logs, primary-source links and outside-sandbox
LeakSanitizer/H1 reruns are in the report's Integration round section.
No QEMU, systemd scope, image build, Git index/history mutation or diary edit
was performed. The lead owns staging the marker-free files and completing
the merge, the remaining catalogue reconciliation, and full-image/device
qualification. No implementation decision is requested.
