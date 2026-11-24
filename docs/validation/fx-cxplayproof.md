# Sustained-play reference adoption and gate policy

Directive: `docs/directives/fx-cxplayproof.md`. Research checked before implementation
on 2026-11-24 (workstation `date`). Private records and observed values remain in
`legacy/local/win32-play/`; no title-specific thresholds or goldens belong here.

The existing acceptance `GuestTime` implements the bounded serial-rate clock
described in `fx-cxaccrun.md`. Reuse that implementation for play budgets rather
than adding a second conversion. QEMU's [icount documentation](https://www.qemu.org/docs/master/system/invocation.html#icount)
distinguishes virtual and host time. Keep input holds and polling in host time;
case, script and screen deadlines use guest time. The probe's existing 560000 ms
deadline already uses `g_ticks`; the case ceiling remains 600 guest seconds.

Microsoft's [DLL search order](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-search-order)
includes the executable directory and dependency searches. This is evidence for
an application-local provider class, not permission to classify a system DLL
by its filename. Require a private installed-directory path, a SHA-256 pin and
real PE exports; inspect the local DLL's own imports too. Missing, changed or
unrecorded DLLs remain open with reasons. Keep system-provider classifications
and image binding separate. [GetProcAddress](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-getprocaddress)
requires exact export names or ordinals; aliases and forwarders still resolve
through the real PE table.

[SwapBuffers](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-swapbuffers)
reports presentation success, not application progress. Adoption must replay
the original serial capture, check the observed progress counter and bind every
screen pin to a captured frame. It cannot promote a draft or an absent capture.
Reference collection never passes acceptance.

The inherited [VCM](https://learn.microsoft.com/en-us/windows/win32/multimedia/video-compression-manager),
[ACM](https://learn.microsoft.com/en-us/windows/win32/multimedia/audio-compression-manager)
and [acmStreamConvert](https://learn.microsoft.com/en-us/windows/win32/api/msacm/nf-msacm-acmstreamconvert)
references distinguish media operations and their errors. The read-only Windows
98 Resource Kit `wrkc12_1.htm` distinguishes DirectSound playback/capture and the
PCM mixer. Preserve the existing consumed-audio and independent-progress checks.
No proprietary text is reproduced. Modern DLL-search documentation supplies
general loader behavior; it is not treated as a Windows 98 security contract.

Q7 is the lead's policy, not an upstream performance specification: compare the
same private record, payload and image against a T23 reference; average FPS must
be at least 80%, p10 frame time at most 125%, and uncovered frame gaps at most
250 ms. Recorded loading epochs are explicit private evidence. Missing timing
observations or a missing/mismatched reference remain `not_run`.

## Private inputs and reference handoff

Keep the existing checkout-local hard links. No lookup falls back to a different
checkout, and symlinks remain refused. Adoption writes the plan and script in
place, preserving their hard links; newly exported files need the lead's normal
hard-link synchronization if another checkout consumes them.

The lead supplies `legacy/local/win32-play/play-11-reference.json`, with exactly
`observer` and `capture`. `observer` is the existing private proposal, with the
launch path/counter candidate the lead is testing. `capture` has the existing
private capture schema: `script` points to the draft input script, `screens`
names measured regions and roles (`menu`, `play`, `desktop`), `checkpoints`
anchors those captures to actual probe records, `progress` names at least two
distinct same-region checkpoints, and `edition` records the reference edition.
Unqualified screen `sha256` values may be absent/null during reference collection.
Do not put a guessed digest in this file. The script's own screen anchors must
all be declared. Loading epochs and counter addresses are observations supplied
by the lead, never inferred by the adoption command.

After restoring the private plan and installed inputs in the lead's checkout,
and integrating/building through the normal lead workflow, these are the exact
reference and adoption commands. Only the lead runs the emulator. Run `free -m`
first and run no other QEMU or host suite concurrently.

```bash
python3 -B scripts/test/run.py f5-play \
  --case win32-play-11-qemu-t23 --profile qemu-t23 --keep \
  --win32-play-reference legacy/local/win32-play/play-11-reference.json
nice -n 19 python3 -B scripts/test/win32_play.py adopt --record play-11 \
  --result build/test-runs/f5-play/<reference-run-id>/result.json
```

`run.py` applies its existing memory-capped scope. Reference collection ends
`not_run`, with reason `private play reference collected; review frames and
adopt explicitly`; its nonzero gate exit is expected. Review the retained frames
and the counter's behavior in the reference scene before running `adopt`.
The command takes the observer from the reference request bound to that run,
replays the original serial capture, requires advancing progress, checks the
actual launch and input identities, verifies every screenshot artifact and its
region digest, validates the merged case, and requires a complete play verdict.
It refuses missing captures/pins, changed inputs, incomplete checkpoints or failed
play evidence before changing the plan. It then merges `observer`/`capture`, pins
screens from the captured pixels, sets the script `reference-qualified`, and
exports the serial/identity for acceptance in the same operation. No separate
manual merge or `export` is necessary. Missing proprietary inputs remain a lead
prerequisite, not an implementation decision.

Then replay acceptance on that same image:

```bash
python3 -B scripts/test/run.py acc-t23 --case acc-quake3 --profile qemu-t23
```

## Application-local provider format

An optional record field has this shape (generic placeholders only):

```json
{
  "application_local": {
    "directory": "legacy/local/win32-play/play-01/installed/app",
    "dlls": [
      {"path": "legacy/local/win32-play/play-01/installed/app/local.dll", "sha256": "<observed-sha256>"}
    ]
  }
}
```

`binaries` must include the pinned application EXE in that directory. Each DLL
is scanned for normal/delay imports as well as exports/forwarders, so a local
provider cannot conceal unresolved system dependencies. Unknown or changed
hashes are explicit missing identity evidence, even if the DLL's name matches.
A collision with an existing system provider is refused; this class does not
override system implementations by filename. The gate records observed and
expected hashes in its provider inputs.

## Relative hardware policy and timing records

`hardware_policy` is null until the lead has a physical reference. Its populated
shape is `{"reference": {"manifest": "...", "record": "play-NN", "serial":
"...", "identity": "..."}, "loading_epochs": [{"start_ms": 0, "end_ms": 1000}]}`.
The reference uses the existing private serial/identity capture format; its
identity additionally has `"profile": "t23"`. Its measured FPS/p10 figures come
from replayed serial, not numbers typed into policy. Require the same record,
payload and image hash, a passing reference replay, and complete timing data.
A QEMU reference cannot qualify the T23 policy. Retain physical capture provenance
with that identity through the existing lead collection workflow.

Loading epochs are sorted, non-overlapping intervals relative to play start in
guest milliseconds; an empty list records no loading exceptions. Subtract those
epochs from each gap and fail any remaining contiguous interval over 250 ms.
The FPS and p10 comparisons use integer cross-products, inclusive at 80%/125%.
The requested percentile is **p10 frame time**, not p95 or the reciprocal of an
FPS percentile. The existing all-frame millisecond histogram supplies it; the
reported unit is microseconds at millisecond resolution.

The observer adds `case=timing segment=play pid=... p10_us=... gap_count=...
gap_dropped=...` and one `case=gap segment=play pid=... start_ms=... end_ms=...`
for each interval over 250 ms, including the initial/terminal play edges. At
most 256 intervals are kept; overflow is explicit and cannot qualify hardware.
The resident gap array adds 4096 bytes plus two counters per observation. The
bounded publication budget reserves 256 additional rows. No memory allocation,
public ABI/SDK change, vendor code or panic path is introduced.

## Host evidence

Authored multi-module PEs and synthetic captures test collector behavior only.
The tests cover transitive imports, exact-byte local identities, adoption
refusals and hard-link preservation, Q7 equality/failure boundaries and loading
epochs, slow-guest case/script/screen deadlines, and the production C timing
collector's edge intervals and overflow. Exact commands, results and sandbox
reruns are in `build/codex/cxplayproof-report.md` (also provided as
`build/codex/fx-cxplayproof-report.md` for the directive handoff). Guest and T23
qualification remain the lead's work.
