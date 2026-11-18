# fx-inst-engines — the 32-bit installer engines to a completed install: NSIS, Wise, IExpress/wextract, WinZip SE, Inno, VISE, Setup Factory, Ghost/Gentee

- **Origin:** fx-instcensus lane 2 (plan `build/codex/fx-instcensus-plan.md`, evidence `docs/validation/fx-instcensus.md`).
- **Implementer:** Codex `gpt-6.1-sol`, effort `xhigh` (USER message loop, GDI paint, file APIs). Starts after fx-inst-sysfacts
  is merged (Inno needs its MPR exports, NSIS its SHFOLDER).
- **Owner 2026-11-18:** every installer family of 1996–2004 games in the single upd12 package; no per-title fixes.

## Measured (H1 census `tests/host/win32/installers/census.py`, production DLLs, H1 harness fixes of fx-instcensus)

Table and reading: `docs/validation/fx-instcensus.md` ("Measured on CiukiOS"). The first census runs blamed USER for
windows that never painted; that was the H1 host (it answered USER's accessibility publication and dropped the desktop
connection) and is fixed, together with H1's OPEN_ALWAYS, write-copy section and delete-on-close gaps. Per family:

| Family (sample) | Where it stops (H1) |
| --- | --- |
| NSIS 2.46 | installs 379 files and 2 shortcuts; the run ends at the 120 s limit before the Finish page |
| Wise 32 (`Python-2.2.exe`, Half-Life Uplink) | engine extracted, one frame, no wizard page within 120 s |
| IExpress (`vbrun60sp6.exe`) | INF step: bundled `C:\WINDOWS\SYSTEM\COMCAT.DLL` refused by the loader, `image-address-range` |
| IExpress (`instmsia.exe`) | exit 87 after its first box (with fx-inst-msi) |
| WinZip SE + vendor setup (UT demo) | `_System\Transient.dll` missing-dll in the vendor setup |
| WinZip SE + vendor setup (RCT demo) | setup UI, 76 temp files, no install within 120 s |
| VISE (Quake III demo) | 27 frames, 7 temp files at 120 s |
| Vendor (Jazz Jackrabbit 2) | exit 0, 63 files and 5 shortcuts: completes |
| Vendor (Total Annihilation demo) | writes 3 files to `C:\Cavedog\TotalA\Demo`, exit 13 |
| Blizzard CD setups (Diablo, StarCraft shareware) | UI reached, no install within 120 s (answers needed) |
| Inno Setup 4.2/5.2 | after fx-inst-sysfacts: see the report's "after" census |

## Required

1. **Loader: fixed-base system DLLs from redistributables.** A DLL a package installs into `C:\WINDOWS\SYSTEM`
   (`COMCAT.DLL`, older `OLEAUT32`, `MSVBVM50/60`, `MFC42`, `MSVCRT` copies) must load as on Windows 98 even when its
   preferred base lies in a range CiukiOS reserves: relocate it when it has relocations, place it where Windows 98 would,
   or bind the builtin when CiukiOS provides that DLL (one rule for every such DLL, `sdk/win32/ldr`), with a host test.
2. Scripted answers per family in `census.py` (`answers=` mnemonics for Next/Accept/Install/Finish) so a run reaches the
   end instead of stopping at a default-Cancel page; then fix each real stop: Wise's wizard not appearing, VISE's
   completion, the UT vendor setup's `Transient.dll`, the TA demo's exit 13, Blizzard installs.
3. Each family to a completed install in the census harness: files, Start menu links, the Uninstall key, the uninstaller
   run afterwards. Add Setup Factory 5/6, Ghost Installer, Gentee, Inno 2.0/3.0 and NSIS 1.x/3.0 samples (lawful
   redistributables, `legacy/local/installers/<id>/`, receipts).
4. Every gap is a general fix in the personality with a regression host test that fails on the old code.

## Acceptance

Every family above reaches `stage: completed` in `census.py` (`CIUKI_INSTALLERS=legacy/local/installers`); the lead runs one
installer per family from the Setup CD on `qemu-t23` (`acc-installer-<family>` cases, fixtures without commercial bytes).

Estimate: 2–3 days.
