# Sustained Win32 play and demand gate

The fx-beta-play-gate acceptance boundary supplements the F5 title verdict.
A first presentation does not qualify play. Host replay is evidence for the
collector and its negative checks only; QEMU and physical results remain
separate, bound to the canonical image SHA-256.

## Research and implementation decisions

- [Microsoft DirectSound SDK](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee416960(v=vs.85))
  describes playback and capture as separate operations. Require non-silent
  PCM consumed during play; opening a device or decoding a buffer is insufficient.
- [Microsoft VfW VCM](https://learn.microsoft.com/en-us/windows/win32/multimedia/video-compression-manager)
  separates decompression from rendering. Reuse the authored codec decode
  fixtures and the independent play/progress oracle; export presence cannot
  establish either operation.
- [Microsoft ACM SDK](https://learn.microsoft.com/en-us/windows/win32/multimedia/audio-compression-manager)
  and [acmStreamConvert](https://learn.microsoft.com/en-us/windows/win32/api/msacm/nf-msacm-acmstreamconvert)
  require a prepared stream header and report conversion errors. Preserve
  these failure results and classify clean unsupported exports as unsupported.
- [Microsoft GetProcAddress](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-getprocaddress)
  permits names and low-word ordinals and describes optional feature probes.
  Preserve export name case and ordinals. Default undisposed demand to required;
  an optional exception needs an explicit reason in the private workload record.
- Wine export interfaces are pinned to commit
  `b073859675060c9211fcbccfd90e4e87520dc2c2` (Wine 10.0), including
  [msvfw32](https://github.com/wine-mirror/wine/blob/b073859675060c9211fcbccfd90e4e87520dc2c2/dlls/msvfw32/msvfw32.spec),
  [msacm32](https://github.com/wine-mirror/wine/blob/b073859675060c9211fcbccfd90e4e87520dc2c2/dlls/msacm32/msacm32.spec)
  and [mciavi32](https://github.com/wine-mirror/wine/blob/b073859675060c9211fcbccfd90e4e87520dc2c2/dlls/mciavi32/mciavi32.spec).
  The local hash-pinned copies are the available source of truth; remote
  pinned-file retrieval was unavailable during research. Specs describe ABI,
  not implementation coverage.

The read-only Windows 98 Resource Kit, `build/rskt/wrkc12_1.htm` in the lead's
tree, also distinguishes DirectDraw, Direct3D and DirectSound and describes
the system PCM mixer. Its content is not copied or redistributed here.

Repository checks: `acc-t23` quits after its first-frame wait. The F5 evidence
parser already checks 180 seconds, sound, input, FPS and resource ledgers;
the generic gate reuses it. The acceptance resolver previously interpreted
all `dlls` inventories as generated stub inventories and lost codec coverage.
The production `LdrLoadDll`/`LdrGetProcedureAddress` boundary supplies runtime
demand; it covers kernel32 A/W facades without changing the public SDK ABI.

## Evidence contract

Private plans live under `legacy/local/win32-play/`. Records use generic IDs,
hash-pinned PE inputs, declared paths (2D, 3D, audio, input, intro/media,
network and natural exit), and explicit required/optional DLL-symbol rules.
No private title list, media or commercial executable enters tracked files.
LAN coverage uses the authored `lan-t23` fixtures. The plan validator checks
the union of path categories so one 2D workload need not claim 3D execution.

Runtime demand is bounded and deduplicated per process. A begin marker and
an exit summary count bind the trace to the process lifetime; overflow or
incomplete traces cannot pass. Static normal/delay imports, named/ordinal
runtime lookups and actual stub calls are compared with real provider PE
exports and explicit implementation metadata. Unknown coverage stays open;
required known unsupported calls fail. Optional unsupported calls remain
visible and do not alone fail a workload. Codec clean-error exports are never
promoted to implemented.

The play verdict additionally requires intro/media and network path records
when declared, CPU sample counters, and the existing FPS/audio/peak-commit,
input, progress, natural-exit and resource-ledger evidence. Missing observations
are `not_run`, never a first-frame pass. Physical thresholds follow the lead's
relative T23 policy below. The gate does not change process exit implementation.

## Preparing and running evidence

`tests/win32/play-plan.example.json` is a generic schema example, not a
qualified workload or a registered guest probe. Copy and complete it privately
at `legacy/local/win32-play/workloads.json`. Replace zero hashes, paths,
probe/scene mapping and required/optional decisions using actual media and
the canonical provider output. Include all relevant application EXEs/DLLs
and coverage files; a provider without explicit classification stays open.
Provider PE hashes are verified against `builtin-store.json` when present;
all provider/coverage input hashes are included in the result. The lead must
use the providers packaged into the identified image. An optional
`application_local` block names an installed directory and hash-pinned DLLs;
its exact format and the reference-adoption commands are recorded in
`docs/validation/fx-cxplayproof.md`. These application providers require real
exports and contribute their own imports to demand. Missing/changed/unrecorded
hashes stay open; system-provider classifications are unchanged.

The F5 title cases require records `play-01` through `play-10`, in their
existing suite order. Missing private plans block before mastering fixtures
or starting an emulator. Record `play-11` supplies the same-image prerequisite
for `acc-t23` item 2; that acceptance case re-evaluates the original capture
and independent host checks rather than trusting an imported PASS flag.
The first-frame and natural-quit observations remain useful UI checks.

The titles tier now runs the bounded guest observer in
`src/kernel/probes/play_title_probe.inc` and `play_observer.c`, selected through
the existing validated `f5:win32-<alias> run=<id>` selector and `tier=titles`
parameter disk. The generic `f5:win32-play run=<id>` sibling uses the same
controller for a private workload without adding a public title alias; its
parameter disk must name `probe=win32-play` and `tier=titles`. This is available
for the private `play-11` imported capture as well. Installers keep their
separate observer. Missing private
observer parameters produce `NOT_RUN`, with no invented observations.
The additional observer records retain their existing formats:

```text
case=path segment=play pid=7 kind=3d status=PASS
case=path segment=start pid=7 kind=intro status=PASS
case=path segment=play pid=7 kind=network status=PASS
case=path segment=exit pid=7 kind=exit status=PASS
case=cpu segment=play pid=7 busy_ms=90000 elapsed_ms=180000
```

These DATA payloads use the existing `CIUKI_TEST` envelope. `busy_ms` is
scheduled process CPU time measured across the same play interval as
`elapsed_ms`, not host elapsed time. Each declared path needs its own
observation (not a lookup-success assertion). The guest observer now emits
these records from the production completion/consumption paths described
below. The kernel continues to emit bounded demand diagnostics through the
production loader and generated codec fallbacks.

## Image providers, reviewed classification and private captures (fx-bc-q3gate)

**Provider set.** The resolver uses the builtin set the image installs. When
reused Wine PEs are qualified, the image builder's `win32_payloads` publishes
`build/apps/win32/staged/builtin-store.json`: staged entries (flagged
`wine_reused`, `wine_wsh`, `wine_help` or `wine_d3d`, the one definition
`upper_dlls.STAGED_FLAGS` that the image builder and the resolver share since
fx-playwl) come from `staged/`, every other builtin from the base folder,
and census W21 placeholders replaced by a reused PE (ole32, comctl32,
comdlg32, shell32) are absent. `acceptance_census.Resolver` therefore resolves
a base folder through its staged store (and a `staged` folder with a fallback
to its parent), verifies every hash, records each provider's kind
(`ciukios`, `wine-reused`, `census-placeholder`, `absent-stub`, `unpinned`) and
the store digest. The play verdict compares that digest with
`build/f0/build-manifest.json` `win32.manifest_sha256` when the manifest
describes the evaluated image: a different store fails
(`provider_store_image_mismatch`); another image or no manifest is reported
as `unverified`.

**Reviewed classification.** `tests/win32/export-classification.json` lists
exports that are implemented in the image but lie outside the generated
coverage tables (which classify only the research import union). Each entry
names its directive and evidence and is verified when loaded: a CiukiOS export
needs a definition (not a declaration) in the named tracked source; the
OpenGL 1.1 table must be the generated `w32_gl_dispatch` dispatcher of every
`abi.json` entry; a reused Wine export needs a qualified DLL in
`config/wine-upper.json` and a non-stub, non-forwarded row in the pinned Wine
10.0 spec; ordinal imports bind only at the ordinal of the pinned spec
(`wsock32.spec`). An entry applies only to a provider of the same kind, so a
census placeholder of the same name stays unresolved; a different generated
classification of the same export is a conflict, not an override. Absent
exports (layer-plane and context-copy WGL names, outline fonts) are not listed:
their failed runtime lookups are `unsupported` unless the private record gives
an optional disposition with a reason. `win32_play.resolver_for` adds this
file to every plan.

**Intro path not applicable.** A record may declare
`"not_applicable": [{"path": "intro", "reason": "..."}]` when the title
decodes its intro inside its own renderer (no VCM/AVI/MCI system decode). The
path must then be absent from `paths`; an excused path does not cover the
plan's category union, and an observed intro failure still fails. Every
declared path keeps the rule that a missing observation is `not_run`.

**Private capture case.** `tests/suites/f5-play.json` holds the generic
`f5:win32-play` case of workload `play-11`, an owner-local row whose mastered
tree is `legacy/local/win32-play/play-11/installed/` (its CIUKI-ID payload
identity must equal the record's `payload_sha256`). The tracked case is
`"private": true`: it names no script, screens, checkpoints, edition or
launch path. The private record supplies them in a `capture` block
(`script` under `legacy/local/win32-play/`, `screens`, `checkpoints`,
`progress`, `edition`) together with its `observer`; tolerance reference
frames also live in the private directory. Until both blocks exist the case
is blocked as `play_gate_pending` before any fixture or QEMU. After a run,

```bash
nice -n 19 python3 -B scripts/test/win32_play.py export --record play-11 \
  --result build/test-runs/f5-play/<run>/result.json
```

copies the run's serial capture (checked against its recorded SHA-256) and an
identity JSON (run, probe, image, payload, scene, host checks) to
`legacy/local/win32-play/play-11-serial.log` and `play-11-identity.json`,
refusing another record, probe, scene, payload or a changed image. The
acceptance case then re-evaluates them on the same image.

Sources: Microsoft
[GetProcAddress](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-getprocaddress)
(ordinal imports), the pinned Wine 10.0 specs in
`tests/host/win32/wine_specs/` and
[ole32 compobj.c](https://github.com/wine-mirror/wine/blob/b073859675060c9211fcbccfd90e4e87520dc2c2/dlls/ole32/compobj.c)
(`CoInitialize` delegates to `CoInitializeEx`). The reference workload's
published engine source, which shows its unchecked GL lookups and its in-engine intro
decode, is cited in the private plan record, not here, to keep titles out of
tracked files. Decisions: `docs/validation/fx-bc-q3gate.md`.

## Guest measurement and control

The selected controller starts a test desktop and its ordinary Win32 services.
`GATE_PLAY` starts the launcher, shortcut discovery and presentation delegation;
the desktop reports readiness only after a registry OPEN/CLOSE round trip.
The controller then snapshots the pre-launch ledgers and arms one resident
observation slot. The existing host ARM-driven script or the operator launches
and drives the title through its real UI. The observer does not supply a title,
installer, scripted success, synthetic progress or a Quit action.

A private plan record may contain an `observer` object. The titles precheck
requires it before fixture mastering. `win32_play.observer_parameters` validates
and encodes it into the existing `CIUKI-ID.TXT` on the first workload disk;
`run_identity_text` also supports a separate run disk. Its fields are:

| Field | Meaning |
| --- | --- |
| `exe` | Exact ASCII DOS path of the observed Win32 image in this test desktop's security session, including launcher descendants. |
| `renderer` | `ddraw`, `gdi` or `gl`; select one real presentation source to avoid counting GL's GDI copies twice. |
| `play_ms` | Declared measurement interval, 180000–480000 ms. This does not change the gate's minimum. |
| `progress_address` | Aligned user address of the workload's actual monotonically increasing 32-bit progress counter. |
| `progress_start` | Counter value at which the host's declared play scene has begun. |
| `checkpoint` | Public-safe, 1–31 character checkpoint token. |
| `inputs` | At most 32 ordered `{id, message, key}` acknowledgements corresponding to the private host script's measured input IDs. |

The progress address and its semantics require the lead's inspection of the
actual workload. An arbitrary address, a timer or a presentation count is not
a progress oracle. The kernel samples that aligned DWORD only while its real
user mapping is resident, under a short IRQ exclusion covering process lookup
and the copy. Sampling never faults a page in, sleeps or retains a foreign
address-space pin. A missing resident page is retried during play; an unreadable
final sample fails measurement. Sampling stops when measurement ends.
All four actual loader milestones must also have completed
before play begins. An unreadable final signal, early exit or lost measurement
cannot pass. The expected natural exit code and declared paths come from the
same private plan record, with one documented exit code per observed run.
The payload identity comes from the mastered fixture; the existing gate still
checks its private SHA-256 pins and the canonical image identity.

Presentation counters increment only after the real successful operation.
DirectDraw's successful full-screen presenter and OpenGL's successful GPU,
software-copy presentations notify the observer. Windowed GL, DirectDraw and
GDI count in the actual compositor: a client with
accepted visible damage must contribute its own surface pixels (or a verified
scroll/direct copy) to a successfully completed frame. The authenticated test
desktop supplies a private PID counter update; unrelated uploads, cursor motion,
covered clients and failed frames cannot supply title FPS. Coalesced updates
and multiple windows of one PID count once per completed desktop frame. The
compositor reports whether the completed pixels belong to a pending GL present;
a successful covered or identical GL acknowledgement alone adds no frame or
3D path. Full-screen GL uses its direct completion instead.
Off-screen-only GL calls and
failed/deferred operations supply no frame. The existing delegated-present and
v3 compositor ownership/locking contracts remain in charge. A millisecond
interval histogram retains every presented-frame interval, with nearest-rank
median/95th-percentile interval and reciprocal FPS percentiles; average FPS is
total measured frames divided by the same real play duration. Unresolvable
median intervals or an overflowing 95th-percentile bucket fail measurement
instead of supplying a fabricated percentile. No timer estimates frames.

PCM evidence is taken from the integer mixer's actual resampled contribution
for streams whose `sound_pid` is the observed PID. It includes stream, source
and master gain/mute and requires nonzero final mixed output. Mixed output
frames and nonzero sample energy are retained as bitmaps in 64 fixed
256-frame receipts. They count only as the validated backend `played_output`
frontier consumes them during play. Pre-play mixing can retain receipts, but
pre-play consumption is retired without credit by calling
`audio_backend_progress()` before taking the backend snapshot at the atomic
play boundary. The boundary callback first acquires `audio_lock.service` with
an immediate deadline, then excludes IRQs for process lookup, resident progress,
cursor refresh, baseline and `play_begin`. A busy service turn (including a
sleeping normal stop) defers the entire boundary without failing observation;
no process or mapping pointer crosses the lock attempt. The snapshot itself
only copies cached accounting. An uncertain hardware cursor also defers the
start; a serialized transport error fails measurement. The underrun baseline
is the service total plus the snapshot's FIFO errors not yet charged to that
total (`audio.underruns + backend.fifo_errors - audio.fifo`), so a pre-play
hardware/IRQ latch is excluded even when its service accounting is pending.
The service still accounts that error normally, and subsequent errors count.
Repository comparison found that AC97 stop can sleep after clearing RUN while
`running`/`stopping` still describe its unfinished proof, and progress can
acknowledge FIFOE before the service updates its cached total. Linux's pinned
[intel8x0 stop and cursor paths](https://raw.githubusercontent.com/torvalds/linux/v6.12/sound/pci/intel8x0.c)
likewise distinguish stop/halt/reset from coherent cursor sampling; CiukiOS
uses its existing service mutex to serialize those operations. This
uses the same cursor refresh as receipt retirement and the separate playback
cursor described by Microsoft's
[GetCurrentPosition](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee418062(v=vs.85)).
Units are **mixed output PCM frames**,
not submitted buffers or pre-resampling source frames; simultaneous owned
streams do not multiply the count. Muted/silent data, another process's
streams, pre-play retirement, unpublished/discarded periods and post-play
retirement cannot supply audible play. A transport rebase discards outstanding
receipts and fails an observation if owned consumption was lost. Per-stream
starvation and transport underruns affecting outstanding owned periods remain
visible. Backend readiness/error/quarantine determines `qualified`; physical
speaker output still needs the independent audio reference and hardware gate.

Win32 message input counts only a removed hardware-class queue entry for the
observed process; peeks, posted messages and unrelated processes cannot supply
an acknowledgement. `message`/`key` denote WM code and wParam. DirectInput
also reports real changed object data and successful state/buffered reads:
`message` 65536/65537 denotes keyboard zero/nonzero data, 65538/65539 mouse,
and 65540/65541 joystick; `key` is the object's configured data-format offset.
Peeks and buffer-discard reads do not acknowledge delivery. A state read cannot
acknowledge an edge superseded before that read. Clearing a device (including
unacquire, reacquire, format changes and focus loss) invalidates its pending
observer edges before another state read. Private queue/read/clear notifications
carry a nonzero process-local device identity, shared by all interfaces of that
device and never reused during the process lifetime. A bounded pool of 64 pending
observations retains each device's edges separately; only that device's reads
acknowledge them and only its clear/release invalidates them. Pool exhaustion
fails measurement. Two devices with different data formats cannot acknowledge
or discard each other's input. This follows the device and configured-format
boundaries of Microsoft's
[GetDeviceState](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417897(v=vs.85))
and [GetDeviceData](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417894(v=vs.85)).
Latency in microseconds uses
the actual source timestamp with millisecond resolution; latency in frames
counts actual presentations after that source timestamp from a fixed
256-presentation history. Exhausted history fails instead of estimating.
These observations remain distinct from the independent host input/progress
checks required by the gate.

The review corrections follow Microsoft's
[GetDeviceState](https://learn.microsoft.com/en-us/previous-versions/windows/desktop/ee417897(v=vs.85))
definition of immediate current data and
[SwapBuffers](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-swapbuffers)
buffer exchange semantics: API success does not prove visible screen work.
Repository checks found that `ua_read` can sleep with a caller-owned mutation
pin, `ua_destroy` requires no live pins, and backend snapshots expose
`frame_base + generation_fetched` independently of the audio service cache.
The observer therefore uses resident sampling, completed compositor pixels,
fresh playback-boundary snapshots and device-clear invalidation. These are
measurement corrections; title API return values and gate thresholds stay as
specified.

`busy_ms` is the difference of the kernel scheduler's existing per-process
`cpu_ticks` at the exact play boundaries (1 ms PIT accounting, summed over
that process's running threads on this UP kernel). Sleep and execution by
other processes do not count. Peak commit uses the existing process
`peak_backing` high-water mark in bytes at the end of play; a second existing
`case=commit` row in `exit` records the lifetime high-water before resources are
released (including growth during Quit). Applied shim names
come from the actual compatibility configuration (`none` is explicit);
parameter values remain in the existing `[win32] start` diagnostic.

The resource ledger reads existing accounting: process count; native plus
Win32 handles; Win32 sections; native mixer stream slots; native channel
objects; and total committed page promises from `commit_ram` (the pagefile
portion is already a subset and is not added twice). Pre-launch values and
post-exit values are emitted for all six categories. Recovery is observed for
at most 2 s; forced cleanup is outside that observation and cannot qualify it.
A natural exit path requires the recorded normal Win32 exit reason and the
private expected DWORD code. A killed/crashed/restarted process has no passing
exit-path observation. The process-stop hook freezes the interval and CPU
snapshot before deferred resource cleanup; a slow teardown
cannot extend short play to three minutes. The observer emits path rows only for declared kinds
actually exercised: presentation, consumed non-silent audio, delivered input,
completed VCM/AVI decoding, successful non-peek socket payload traffic, and
natural exit. Intro frames observed before play are reported in `start`;
those decoded during play are reported in `play`.

The internal completion notifications reuse the copied `W32_DIAGNOSTIC`
record; public SDK/ABI headers and the F5 serial schema are unchanged. The
private `play-query check=v1 module=ntdll.dll` reply uses `tid=0x706c6179`
only when this controller admits the process, otherwise zero. Ordinary SDK
calls keep the usual PID/TID result. SDK adapters cache a disabled query on
ordinary boots; they do not allocate observer state or emit telemetry. There
is no per-frame serial output; native compositor notifications update counters
through the existing report syscall without producing serial records. On this
UP kernel, kernel tasks are not
preempted by IRQ scheduling; hooks contain no scheduling points, waits,
allocation or formatting. They run under the existing subsystem serialization;
only the controller formats records with IRQs enabled. The fixed histogram,
presentation history, PCM history and 32 input slots bound storage. The model
has a 128-DATA-record budget, plus fewer than 40 controller framing/ledger/name
records. Overflow or incomplete observations prevent qualification.

Primary-source checks for these decisions supplement the research above:
[Microsoft DirectDraw Flip](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdrawsurface7-flip)
and [SwapBuffers](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-swapbuffers)
distinguish successful operations from failed/deferred work;
[GetProcessTimes](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getprocesstimes)
describes CPU execution time accumulated across a process's threads, separately
from elapsed lifetime. The latter is a definition reference, not a change to
the Windows 98 resource-management architecture. Repository comparisons used
`dd_present`, `gl_present`, `grant_present`, `audio_mix`, backend progress,
`file_clock_tick`, the actual loader, message removal and process cleanup.
The read-only Resource Kit chapter identified above supplies the Windows 98
mixer/SRC context. No Resource Kit material or new vendor code is redistributed.

Host proof lives in `tests/host/test_play_observer.py`: the real stream enqueue,
integer mixer, process-clock tick and observer bridge feed both the F5 parser
and `win32_play.evaluate` over a simulated interval. Zero digests, authored
provider PE inputs and synthetic host checks are parser fixtures only. The
DirectDraw and DirectInput host suites additionally exercise production
completion/read notifications. Host proof does not qualify a title, an image,
a physical audio path or an owner-authored progress address.

For an imported capture, the private identity JSON contains `run`, `probe`,
`image_sha256`, `payload_sha256`, `scene` and `host_checks` (the independent
screen, progress, input and audio checks used by `win32_evidence.Parser`).
Example command, after collecting the lead's real observations:

```bash
nice -n 19 python3 -B scripts/test/win32_play.py \
  --manifest legacy/local/win32-play/workloads.json --record play-11 \
  --serial legacy/local/win32-play/play-11-serial.log \
  --identity legacy/local/win32-play/play-11-identity.json \
  --output build/codex/play-11-result.json
```

Add `--hardware` for a physical capture; a null hardware policy stays
`not_run`. A successful decode fixture does not qualify a title's media
branch. For the owner-accepted multiplayer evidence, `host_checks` can
include `lan_fixture_result`, the relative path to a `lan-t23` result.json.
The gate verifies its same-image identity, recipe, authored PE hashes, both
(or three) guest results and cleanup, and retains its SHA-256. This supplies
the network category without a commercial-client requirement.

Lead-only QEMU commands, one at a time and under the existing memory caps:

```bash
systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0 -- \
  python3 scripts/test/run.py f5-titles --profile qemu-t23
systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0 -- \
  python3 scripts/test/run.py lan-t23 --profile qemu-t23
systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0 -- \
  python3 scripts/test/run.py acc-t23 --case acc-quake3 --profile qemu-t23
systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0 -- \
  python3 scripts/test/run.py f5-play --case win32-play-11-qemu-t23 --profile qemu-t23
```

The `f5-play` capture runs before `acc-t23 --case acc-quake3`, followed by the
`win32_play.py export` step above, on the same image.

Check available host memory first. No command above was run by the implementer.
Until the lead supplies qualified private records and real observer evidence,
these cases correctly remain blocked or `not_run`.
