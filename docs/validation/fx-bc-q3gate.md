# fx-bc-q3gate: sustained-play gate resolver, intro applicability, coverage, capture case

Directive: `docs/directives/fx-bc-round7.md`, lane `q3gate` (2026-11-11). Contract:
`docs/design/win32-play-gate.md`, section "Image providers, reviewed classification
and private captures". Generic identifiers only: the workload is the private plan
record `play-11`; its title, media, edition and observer values stay in
`legacy/local/win32-play/` (ignored).

## Findings on the old code

The private plan's validator run (static demand of record `play-11` against the
integration build's providers) found 42 unresolved imports and 3 W21 stubs:

| Gap | Cause |
| --- | --- |
| `ole32!Co*` resolved against the generated W21 placeholder | `Resolver` read `build/apps/win32/builtin-store.json`; the image installs `staged/builtin-store.json`, where the qualified Wine 10.0 ole32 replaces the placeholder |
| kernel32 forwards to ntdll (`EnterCriticalSection` and seven others) | the forwarder targets in ntdll had no classification |
| wsock32 ordinal imports (18) | wsock32 has no coverage table |
| gdi32 `SwapBuffers`, `SetPixelFormat`, `DescribePixelFormat`; user32 `CloseWindow`; kernel32 `GetSystemTimeAsFileTime`, `EnumSystemLocalesA` | implemented exports outside the research import union of the generated coverage tables |
| opengl32 runtime lookups (OpenGL 1.1 and WGL) | opengl32 has an audit, no coverage table |
| intro path | the workload decodes its intro cinematics inside its own renderer; no VCM/AVI/MCI path can be observed, and the plan had no way to say so |
| capture | no generic `f5:win32-play` case or fixture, and no way to turn a run into the private capture that the acceptance case replays |

With the fix the same census gives 188 implemented imports. The other 8 are the
record's optional dispositions: 3 W21 stubs (`FatalAppExitA`, `RegisterHotKey`,
`UnregisterHotKey`) and the 5 unclassified `midiIn*` imports.

## Decisions

1. **Provider set as installed.** `acceptance_census.provider_layout` mirrors the
   image builder's `win32_payloads`: base folder plus `staged/` (entries marked
   `wine_reused`/`wine_wsh` from `staged/`, the rest from the base), hash-checked; a
   missing staged file is an error. Each PE gets a provider kind; a base PE whose
   bytes equal `generated/<name>` is a `census-placeholder`. The gate checks the
   resolved store digest against `build-manifest.json` `win32.manifest_sha256` for
   the same image (fail on mismatch, `unverified` otherwise). This found that the
   main checkout's `build/apps/win32` was rebuilt after its last staging (user32,
   comctl32, comdlg32, ole32 and shell32 differ), which the old resolver accepted
   silently.
2. **Intro not applicable.** Per-record `not_applicable` with a path (only
   `intro`) and a reason of at least 16 characters; the path must not also be
   declared; excused paths do not count toward the plan's category union; an
   observed intro `FAIL` still fails. Missing observations of declared paths stay
   `not_run`. The observer bitmask (`observer_parameters`) no longer asks for it.
3. **Reviewed classification** (`tests/win32/export-classification.json`),
   verified at load time and bound to the provider kind:

   | DLL | Exports | Verified against |
   | --- | --- | --- |
   | ntdll (ciukios, f5-05B) | `Rtl{Initialize,Enter,Leave,Delete}CriticalSection`, `RaiseException`, `SetUnhandledExceptionFilter`, `UnhandledExceptionFilter`, `RtlUnwind` | `sdk/win32/ntdll/critical.c`, `exception.c`, `context.S` (assembly label through its `#define`) |
   | kernel32 (f5-06) | `GetSystemTimeAsFileTime`, `EnumSystemLocalesA` | `kernel32/time.c`, `locale.c` |
   | user32 (f5-10A) | `CloseWindow` | `user32/windows.c` |
   | gdi32 (f7-07) | `Choose/Describe/Get/SetPixelFormat`, `SwapBuffers`, `Get/SetDeviceGammaRamp` | `gdi32/pixelformat.c` (gamma fails with ERROR_NOT_SUPPORTED without a full-screen lease, the documented behaviour for devices without a hardware ramp) |
   | wsock32 (f6-10) | 18 Winsock 1.1 names | `offline/wsock.c`; ordinals from the pinned Wine `wsock32.spec`, which agree with `stubs.ORDINALS` |
   | opengl32 (f7-07) | 13 WGL names; the 336 OpenGL 1.1 entry points | `context.c`, `wgl_formats.c`; `abi.json` plus the generated `w32_gl_dispatch` line in `api.c` for every entry |
   | ole32 (wine-reused, f5-20D) | `CoInitialize` | Wine 10.0 `ole32.spec` (implemented, not forwarded; `compobj.c` delegates to `CoInitializeEx`) |
   | combase (wine-reused, f5-20D) | `CoInitializeEx`, `CoUninitialize`, `CoCreateInstance` | Wine 10.0 `combase.spec`; ole32's `CoCreateInstance`/`CoUninitialize` are PE forwarders to these |

   Not classified: WGL layer-plane, context-copy and outline-font names. They are
   absent from opengl32, so their failed runtime lookups are reported as
   unsupported. The engine's GL loader assigns them without checking and never
   calls them on the ICD path, so the private record disposes of them as
   optional, with that reason. `midiIn*` (a machine without MIDI input) and
   `FatalAppExitA` stay as the private record already disposes of them.
4. **Capture case.** Workload row `play-11` (owner-local, probe `win32-play`,
   tree `legacy/local/win32-play/play-11/installed/`; the validator admits this
   private prefix only as `legacy/local/win32-play/<play-NN>/*` of the
   `win32-play` probe). The tracked case is in `tests/suites/f5-play.json` (a
   separate suite, so the F5 title set stays the approved ten). It is
   `"private": true` and declares only the titles tier, a command launch, the
   play gate and the expected predicates. `win32_runner.private_case` merges the
   record's `capture` (script, screens, checkpoints, progress, edition) and its
   `observer.exe` as the launch path, then validates the merged case in full,
   with the script and reference frames under the private directory.
   `win32_play.py export` writes the private serial and identity from a run's
   `result.json`.

## Sources

- Microsoft [GetProcAddress](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-getprocaddress) (name and ordinal lookups, optional probes).
- Microsoft [CloseWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-closewindow), [SetDeviceGammaRamp](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-setdevicegammaramp), [SwapBuffers](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-swapbuffers).
- Wine 10.0 (`b073859675060c9211fcbccfd90e4e87520dc2c2`) specs in `tests/host/win32/wine_specs/dlls/{ole32,combase,wsock32}/` and [dlls/ole32/compobj.c](https://github.com/wine-mirror/wine/blob/b073859675060c9211fcbccfd90e4e87520dc2c2/dlls/ole32/compobj.c).
- The reference workload's published engine source (GL loader and intro decoder) is cited in the private plan record.

## Tests

`tests/host/test_win32_acceptance_census.py` (`StagedStoreAndClassificationTests`)
and `tests/host/test_win32_play.py` (four `fx-bc-q3gate` tests): each of the 9
new tests fails on the old code and passes on the new. The old code also had a
standalone import error in `acceptance_census.generate` (hidden under full
discovery), which is fixed.
`tests/host/test_win32_workloads.py` accounts for the new owner-local row.
QEMU evidence (capture run and acceptance replay) is the lead's.
