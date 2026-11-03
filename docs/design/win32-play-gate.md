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
are `not_run`, never a first-frame pass. Physical thresholds still require
the lead's Q7 policy. The gate does not change process exit implementation.

## Preparing and running evidence

`tests/win32/play-plan.example.json` is a generic schema example, not a
qualified workload or a registered guest probe. Copy and complete it privately
at `legacy/local/win32-play/workloads.json`. Replace zero hashes, paths,
probe/scene mapping and required/optional decisions using actual media and
the canonical provider output. Include all relevant application EXEs/DLLs
and coverage files; a provider without explicit classification stays open.
Provider PE hashes are verified against `builtin-store.json` when present;
all provider/coverage input hashes are included in the result. The lead must
use the providers packaged into the identified image.

The F5 title cases require records `play-01` through `play-10`, in their
existing suite order. Missing private plans block before mastering fixtures
or starting an emulator. Record `play-11` supplies the same-image prerequisite
for `acc-t23` item 2; that acceptance case re-evaluates the original capture
and independent host checks rather than trusting an imported PASS flag.
The first-frame and natural-quit observations remain useful UI checks.

The existing F5 protocol specifies observed play, frame, audio, input and
ledger values; complete guest title telemetry is not yet implemented.
The additional observer records are:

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
observation (not a lookup-success assertion). No guest observer currently
emits the new path/CPU records: integration with real workload drivers and
measurements is a remaining runtime item, so absent records keep the gate
open. The kernel already emits actual bounded demand diagnostics through the
production loader and generated codec fallbacks.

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
```

Check available host memory first. No command above was run by the implementer.
Until the lead supplies qualified private records and real observer evidence,
these cases correctly remain blocked or `not_run`.
