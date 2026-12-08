# fx-gta3 — Grand Theft Auto III: "not a valid Win32 application"; a stray Start-menu entry

Written 2026-12-08 (directive `docs/directives/fx-gta3.md`). Evidence: owner
trial upd13s, boot 156 (private, never committed): the boot log under
`legacy/local/physical/unknown/net/`, lines 12301–12345, and a `dir` of the
user's Start menu over SSH. No GTA III byte was read for this work. Every test
image below is synthetic.

## 1. The loader refusal

Boot 156 records:

```
[win32] start pid=34 exe=C:\Program_Files\Rockstar_Games\GTAIII\gta3.exe pe=3ccece14:00587000
[win32] load check=import-thunk-alignment module=image
[win32] refuse invalid-image ... error=193
```

The cause was the shared PE mechanism, `sdk/pe/pe.c` `thunks()`. It refused
any import lookup or address table whose RVA was not a multiple of 4
(`import-thunk-alignment`). The user-mode Win32 loader (`sdk/win32/ldr`) and the
kernel NDIS image loader (`src/kernel/ndis/ntimage.c`) both use this mechanism.
GTA III 1.0 is wrapped by SafeDisc 2.51.021 (redump discs 9699/9700/10503).
A SafeDisc 2 wrapper points `DataDirectory[1]` at its own import table in the
`stxt371` section, and that table's IAT is only 2-aligned. In the published
2.70.030 analysis of Mafia, the IAT directory is at RVA `0x003020fa`
(`0x3020fa mod 4 = 2`).

### What the reference loaders accept

| Behaviour | Wine 10.0 | NT (ReactOS as the open NT 5.x model; corkami for XP–7) | Windows 98 | Microsoft PE spec | CiukiOS before | CiukiOS now |
| --- | --- | --- | --- | --- | --- | --- |
| Alignment of descriptors, ILT, IAT | none (`get_rva` is a plain addition) | none (`LdrpSnapIAT`, `LdrpSnapThunk`); about 30 corkami PoCs have unaligned descriptors or thunks | no primary source; SafeDisc 2 titles shipped for and run on Windows 98 | none stated (only hint/name entries are padded to an even boundary) | refused (`import-thunk-alignment`) | accepted, warning `import-thunk-unaligned-accepted` once per image |
| End of the descriptor list | first entry with `Name == 0` or `FirstThunk == 0` (`fixup_imports`) | same (`LdrpHandleOldFormatImportDescriptors`) | n/a | "The last directory entry is empty" | all-zero entry within Size; `FirstThunk == 0` refused (`import-iat-missing`) | `Name == 0` or `FirstThunk == 0` |
| Directory Size | unused; Size 0 with a non-zero RVA is still processed (`RtlImageDirectoryEntryToData`) | unused (`IatSize` stored and never read); Size 0 processed (`rtl/image.c`) | n/a | n/a | bounded the walk; Size 0 skipped imports | ignored; the walk is bounded by the mapped image and by 65536 descriptors |
| `OriginalFirstThunk` outside `[SizeOfHeaders, SizeOfImage)` | read anyway (no check) | ignored, `FirstThunk` used ("Refuse it, this is a strange linked file") | Borland images have OFT 0 (Pietrek 1994) | ILT optional (Pietrek 2002) | read, and refused if out of image | ignored, `FirstThunk` used, warning `import-lookup-outside-image-ignored` once |
| Descriptor whose list is empty | skipped, DLL not loaded ("Skipping unused import"); the list tested is `OriginalFirstThunk ? OFT : IAT` (`import_dll`), so an empty OFT skips the DLL even when the IAT is not empty | skipped before `LdrpLoadImportModule` when the IAT's first entry is 0; an empty OFT with a non-empty IAT loads the DLL and `LdrpSnapIAT` binds nothing; corkami: "if the IAT is linked in the descriptor but empty, then the DLL is not loaded" | n/a | n/a | DLL loaded anyway; an empty OFT fell back to the IAT (contract [F5], fixture `oft-empty`) | the list is the in-image OFT, or the IAT when the OFT is absent, outside the image or empty (contract [F5]); a descriptor whose list is empty is skipped, its DLL not loaded; tables and DLL name still bounded. **Differs from Wine 10.0 for an empty, non-zero OFT over a non-empty IAT** (round 3, section 3b) |

| IAT in a read-only section | made writable temporarily (`NtProtectVirtualMemory`) | same | n/a | n/a | written through `pe_write` (unchanged) | unchanged |
| Reads outside the image | unchecked (would fault) | under SEH (fault becomes a status) | n/a | n/a | refused | still refused: every entry is read through `pe_span` (`rva-bounds`, `rva-unmapped`) |

Decision: CiukiOS now accepts what Wine and the NT loader accept. Every
descriptor, thunk, name and IAT read is still bounded by the mapped image,
which is stricter than Wine and as safe as ReactOS's SEH. Windows 98's loader
behaviour has no primary source (none in Pietrek's *Windows 95 System
Programming Secrets*, Geoff Chappell or the Resource Kit). It is inferred from
the fact that the titles shipped for Windows 98, and recorded as unverified.

The kernel NDIS driver loader shares `pe_walk_imports`. ReactOS's driver loader
`MiResolveImageReferences` ends its walk at `Name == 0 || OriginalFirstThunk == 0`
rather than at `FirstThunk == 0`. CiukiOS uses the user-mode rule for both
paths, and `tests/host/ndis/test_loader` covers the driver path. A driver with
`OriginalFirstThunk == 0` is therefore bound through its FirstThunk. ReactOS
would stop at that driver's descriptor.

### Changes

- `sdk/pe/pe.h:40-43`: `struct pe_image.notes` and `PE_NOTE_THUNK_UNALIGNED`,
  `PE_NOTE_LOOKUP_OUTSIDE`. These are internal to the shared mechanism, not
  part of the ABI.
- `sdk/pe/pe.c:185-200`: `pe_note_once`; `thunks()` warns instead of refusing.
- `sdk/pe/pe.c:235` `import_descriptor()`, with `:259` `imports()` and `:485`
  `pe_walk_imports()`: the Name/FirstThunk terminator, Size ignored, an
  out-of-image OFT ignored, and a descriptor with an empty thunk list skipped
  without loading its DLL. In the berrry-wine notes, GTA III's stub table
  lists WSOCK32 with no named import, either ordinal-only or empty; which one
  is not confirmed. Delay imports keep their existing Size-bounded walk
  and `import-iat-missing` check: this directive does not change them. Wine
  10.0's ntdll does not walk them at load; they are resolved on first call
  (`LdrResolveDelayLoadedAPI`).
- `src/kernel/proc/win32/diagnostics.c:301-302`: both new reasons are
  warnings, under the 64-per-process warning cap.
- `scripts/win32/census.py`: the census mirror follows the same rules.
- Fixture corpus: `bad-import-thunk` and `bad-import-terminator` now fail at
  `rva-bounds` (a table or descriptor list that runs across SizeOfImage).
  `bad-import-iat` is renamed `import-iat-terminator` and loads, because
  `FirstThunk == 0` ends the list. `docs/design/win32-census/fixtures.txt` is
  regenerated.
- `sdk/win32/ldr/pe.c:17-34`: an image with both `stxt774` and `stxt371`
  sections gets the named warning `copy-protection-safedisc2`. This is the
  named diagnostic contract N2 asks for. Loading continues, so a later refusal
  (missing export, file open, exception) is recorded too.

## 2. SafeDisc 2.x

### What the protection needs on Windows 98, and what CiukiOS has

| Need | Windows 98 mechanism | CiukiOS today | Source |
| --- | --- | --- | --- |
| Import table in `stxt371`, IAT 2-aligned, Size ignored | KERNEL32 PE loader | **provided by this change** | Mafia crack.md §3; Wine loader.c; ReactOS ldrpe.c; corkami |
| Writable code sections, self-modifying entry | section flags `0xE0000020` | provided (sections are mapped with their flags) | Mafia safedisc_stub.md §1 |
| Read its own exe overlay | CreateFileA, SetFilePointer, ReadFile | provided | Mafia §6a; berrry-wine gta3.md |
| Temp directory, unique subdirectory, probe directory `a` | GetTempPathA, CreateDirectoryA, RemoveDirectoryA | provided | Mafia §3d |
| Named mutex, lock file | CreateMutexA, WaitForSingleObject | provided | Mafia §4 |
| Helper process given the game's PID | CreateProcessA, OpenProcess | provided | SafeDiscShim dllmain.cpp |
| LoadLibrary of extracted `.tmp` DLLs; exports `Ox12121212`, `Ox12345678` | LoadLibraryA, GetProcAddress | provided | Wine bug 36934 |
| Read/WriteProcessMemory, VirtualProtect on its own process | KERNEL32 | provided (`sdk/win32/kernel32/core.c:918-921`) | Wine bug 36934 |
| `GetVersionExA` reports Windows 9x, which selects the 9x path | KERNEL32 | provided: 4.10.2222, platform 1 (`src/kernel/proc/win32/records.c:266`) | rust-dos #346 |
| `SetDebugErrorLevel`, `WaitForDebugEvent`, `ContinueDebugEvent` exist; KERNEL32 ordinals 1 (`VxDCall0`) and 35–37 | exports | present (W21 obligations in `config/win98-exports.json`; `VxDCall0..8` in `sdk/win32/kernel32/w9xint.c:281`) | rust-dos #391, #364, #380 |
| `IsDebuggerPresent` returns 0; `\\.\SICE` open fails | KERNEL32 | provided (`sdk/win32/kernel32/win98.c:43`; every `\\.\` name except COMn answers error 2, `src/kernel/proc/win32/files.c:170`) | rust-dos #419 |
| IDT/GDT readable and writable from ring 3; a gate to ring 0 with selector 28h | Windows 98 system arena | **absent, and must stay absent**: ring-0 entry from a user process | rust-dos #367, #748 |
| `CLI`/`STI` at CPL 3 continue | VMM virtual IF | not provided for Win32 processes | rust-dos #748 |
| `INT 20h` VMM/VXDLDR services, non-empty VxD lists, VMM's code searched | VMM, VXDLDR | **absent** (N2: no VxDs) | rust-dos #747, #756, #889, #977, #996 |
| `SecDrv04.VxD` (9x) or `secdrv.sys` with IOCTL `0xEF002407` (NT) | VxD / kernel service | **absent** (N2); `DeviceIoControl` answers error 50 (`sdk/win32/kernel32/files.c:922`) | Wine bug 219 c.5, c.93; bug 30155; MS07-067; SafeDiscShim |
| WNASPI32 with asynchronous SRBs: INQUIRY, READ(10), READ CD (BEh); MEDIUM ERROR on the 570 mastered weak sectors | APIX/ESDI_506 | **absent** (no `wnaspi32.dll` builtin) | rust-dos #391, #757 |
| Without WNASPI32: opening the CD as a device | CreateFileA on a device name | refused, error 2 (`src/kernel/proc/win32/files.c:170`) | rust-dos #380 |
| Config Manager to `HKLM\Enum` CD-ROM keys | `HKEY_DYN_DATA` | not verified for this purpose | rust-dos #391; Wine b2acf5d8 |
| MSCDEX track count (2.30) | INT 2Fh through CDFS | DOS VMs only | rust-dos #757 |

Sources: redump http://redump.org/disc/9700/ (9699, 10503);
https://oldgamescracking.github.io/games/gta3 (version only);
https://github.com/st0rm94/mafia-reverse-engineering-export/blob/HEAD/structs/safedisc_stub.md and
`.../basic/artifacts/crack.md` (stub structure and IAT layout only);
https://github.com/vgrichina/berrry-wine/blob/HEAD/docs/re-notes/gta3.md;
https://bugs.winehq.org/show_bug.cgi?id=219, `=30155`, `=36934`;
https://github.com/wine-mirror/wine/commit/7c0f6420059974ab127ae944b55d11dd71df3b85;
https://learn.microsoft.com/en-us/security-updates/securitybulletins/2007/ms07-067;
https://github.com/RibShark/SafeDiscShim/blob/main/src/dllmain.cpp (interface description only);
https://github.com/dividebysandwich/rust-dos/pull/391 and
https://github.com/dividebysandwich/rust-dos/blob/HEAD/docs/copy-protection.md;
https://reloaded-project.github.io/Reloaded-III/Loader/Copy-Protection/Windows-SafeDisc.html (version marker).
All of these were used for behaviour only: no bypass step was taken from them,
and no protection code is patched or emulated.

Wine's history: it supported only the NT path, by running the real
`secdrv.sys` (0.9.38 "Beginnings of support for copy protection kernel
drivers", privileged-instruction emulation for drivers, `KeTickCount`; bug 219
closed in 1.3.22). It never supported the Windows 9x path: bug 36934 was closed
WONTFIX ("Setting the prefix to Win9x is generally a poor choice").

### Consequence for GTA III 1.0

With the loader fixed, the stub should map and bind, extract its files and
load its protection DLL. The next step needs either the Windows 9x ring-0 path
(IDT gate, `INT 20h` VMM services) or the NT `secdrv` driver. Both are kernel-mode
copy protection, which contract N2 and the lead's answer to Q11 put out of
scope and forbid emulating or bypassing
(`docs/design/win32-personality-contract.md:82`, `:1694`, `:2285`). The
protection will then stop with its own error, or the process will fault.
Which one happens has to be read from the next boot's records (section 4).

Implemented within scope: the loader (section 1) and the named diagnostic.
The CD access that is ours to provide, WNASPI32, is not added. On Windows 98
its only SafeDisc use is the weak-sector check, which comes after the ring-0
step that N2 excludes. Without that step it would not change the outcome, so
it is a separate decision (section 5).

## 3. The `.fx-bc-disk-tools` Start-menu entry

Cause: it was not a test leftover. It was the desktop shell's one-time
disk-tools seed marker: `apps/desktop/disk_tools_io.h` wrote an empty file
`.fx-bc-disk-tools` into the session's own `Start Menu\Programs` folder after
adding the System Tools shortcuts. Four sibling markers lived as dot files in
the All Users Start Menu: `.g20-seeded`, `.fx-iconaudit-layout`,
`.fx-areafix1-names` and `.fx-areafix2-owned`. The native Start menu skips dot
entries (`apps/desktop/start_layout.h:126`), but every other lister shows them:
`dir`, which is how the owner found it over SSH, Files, and a Win32 program's
`FindFirstFile`.

Windows 98 keeps such per-user and machine state in the profile and the
registry, never in the Start Menu folders (Resource Kit chapter 31, Table
31.11, per-user profile folders). CiukiOS now keeps all five records out of the
Start menu:

- per user, the disk-tools record `start-menu-disk-tools.seed` sits beside the
  session's `desktop.cfg` (`<profile>\Settings`);
- machine-wide, the four records `start-menu-<what>.seed` are in the SETTINGS
  folder (`sdk/private/machine_folders.h` ID 50, `/system/settings`, respelled
  with `ciuki_settings_respell`).

Update path: on the next logon after the update, each seed step finds the old
dot file. It writes the new record (so nothing is re-seeded and a link the user
deleted stays deleted) and then removes the dot file. The old code wrote a regular file
(`sh_write_atomic`). The owner's listing called it a folder, so an empty
folder of that name is removed as well. A folder holding anything is left
alone, since that content would not be ours. This is
`apps/desktop/customize_io.h` `sh_seed_record_check`, used by
`start_layout.h` `sh_seed_machine_done` (round 2; before, `customize_runtime.inc`
`custom_seed_done`) and by `disk_tools_io.h` `sh_disk_tools_seed`.

## 3a. Round 2 (2026-12-08): the review's findings

Review: `build/lead-scratch/gta3-review.md` (lead's tree). Directive section
"Round 2".

- **F1, the Point and Print inspector's work budget.** `pe_budget`
  (`apps/libprint/pointprint_binary.c:164`) returned at once when the import
  directory Size was 0, and the shared walk then ran over every descriptor:
  the reviewer's DLL of 20000 descriptors aliasing one 65535-entry list cost
  30.8 s of host CPU (52.6 s here, `-O1`, nice 19) before a refusal. The
  budget now reads the list as `import_descriptor` does: whenever the RVA is
  non-zero, ending at `Name == 0 || FirstThunk == 0`, with the out-of-image
  OFT fallback (round 3: an in-image OFT whose first word is 0 also falls back to the IAT). Every descriptor
  counts against 256 modules, every thunk read against 8192 symbols. The same
  DLL is refused in 0.00 s. Host cases: `tests/host/net/pointprint_binary_cases.py`
  `import-size-zero*`, `import-sized-alias`, each under 5 s.
  Audit of the other users of the shared walk:
  - Win32 loader (`sdk/win32/ldr/loader.c:508`) and NDIS loader
    (`src/kernel/ndis/ntimage.c:105`): no work budget before this lane either.
    A large Size already allowed the same descriptor × thunk product, so the
    Size-0 change adds no new cost class. The NDIS loader caps the image size
    (`network-image-budget`), not the walk. Not changed here; a shared budget
    in `sdk/pe/pe.c` is a decision for the lead (section 5).
  - `sdk/win32/ldr/installer.c:61` `imports_dsetup`: its own walk, still
    `Size`-gated and capped at 256 descriptors × 4096 thunks; Size 0 returns
    "not DirectX setup", so it has no Size-0 gap.
  - `scripts/win32/census.py`: a host tool, `LIMIT` 65536 × 65536 as before.
  - `tests/host/desktop/help_pe_bridge.c`: reads one fixed descriptor of a
    compiler-built fixture.
- **F2, Standard and Guest sessions after the update.** SETTINGS and the All
  Users folders refuse writes by a non-administrator (`security_policy.c`
  `policy_check`, -EACCES). `sh_seed_record_check`
  (`apps/desktop/customize_io.h`) now counts an old marker as done when the
  new record cannot be written (EACCES, EPERM, EROFS) and keeps the marker.
  The seeding moved from `customize_runtime.inc` into
  `apps/desktop/start_layout.h` `sh_seed_start_menus`, which `custom_seed`
  calls with the session's folders. It runs the per-user disk-tools step first
  and on its own. A machine-wide step that the access policy refuses is not
  an error: it stays to do until an administrator logs on. Windows 98 handles
  per-machine setup the same way: only a logon allowed to write
  HKEY_LOCAL_MACHINE does it. So a Standard or Guest session gets no error
  dialog.
- **F3.** `tests/host/desktop/iconaudit_menu_test.c` `seed_records` drives
  `sh_seed_start_menus` over a machine an earlier release seeded:
  - the four All Users dot files, every migration done, and a user's
    `.fx-bc-disk-tools`;
  - a Standard session first (SETTINGS and the All Users tree read-only):
    no error; the user's marker is migrated; the machine markers are kept;
  - then the administrator's session: the four records are written and the
    dot files removed;
  - no re-seed and no migration re-run, proven by an unchanged tree listing
    with a deleted Phone Dialer, a G20 `netshare` and a Developer `telegram`
    planted;
  - a machine step left to do: no error for a Standard session; the
    administrator's session does it.
  The fresh-profile case now runs through the same function.
- **F4 (superseded by round 3, section 3b: back to contract [F5]).** The lead's round-2 directive: follow Wine 10.0 `import_dll` exactly
  (`build/external/wine-10.0/dlls/ntdll/loader.c:1108-1119`). `import_descriptor`
  no longer replaces an in-image OFT whose first word is 0 by the IAT, so the
  DLL is skipped (table above). This reverses contract
  `docs/design/win32-personality-contract.md` [F5] ("an empty or absent
  original-first-thunk table (Borland style) MUST use the IAT itself") for
  the *empty, non-zero* OFT. An absent OFT (0, the Borland case Pietrek
  describes) still uses the IAT. The fixture `oft-empty`, built for the
  contract rule, now loads with no imports (corpus and census text
  updated). Recorded as a decision for the lead in section 5.
- **F5.** `census.py` `static_imports` reads in the C order: the first IAT
  word, the list, the whole IAT, then the DLL name, also for a skipped
  descriptor. Wine's `import_dll` reads the name first. The
  `pointprint_binary.h` comment now says PE events skip empty lists.
  - A skipped descriptor whose name runs across SizeOfImage or lies in a gap
    is refused by both the C loader and the census.
  - The round-1 census accepted it.
  - Cases: `tests/host/win32/pe_import_layout_test.c` 7–8, cross-checked
    by `test_loader.py`.
- **Found while testing.** Round 1 had broken four expectations of
  `tests.host.net.test_pointprint` (not run in round 1 or by the review):
  - the fixture DLL's `EMPTY.DLL` descriptor (empty lists) is now skipped, so
    the PE inventory has 1 dependency instead of 2, and the link graph
    `LINKS 2 4 1` instead of `4 4 1`;
  - `thunk-wrap` and `alias-import` targeted that skipped descriptor or an
    out-of-image OFT. They now target the IAT and the loaded module;
  - `lookup-outside-image`, `skipped-alias-import` and
    `skipped-name-outside` cover the old targets.

## 3b. Round 3 (2026-12-08): F4 back to contract [F5]

Directive section "Round 3", decision 1: option (b). The binding text is
`docs/design/win32-personality-contract.md:735`: "an empty or absent
original-first-thunk table (Borland style) MUST use the IAT itself", backed by
the fixture `oft-empty` and `docs/design/win32-pe-host-evidence.md:59`.

- **Rule restored.** An in-image `OriginalFirstThunk` whose first word is 0
  is treated as absent: `FirstThunk` is the list that is bound. The DLL is
  skipped only when that list is empty (both tables empty, or an absent or
  empty OFT over an empty IAT). Where: `sdk/pe/pe.c` `import_descriptor`
  (the first word is read through `pe_span`, so an OFT in an unmapped gap
  still fails closed with `rva-unmapped`, as before round 2),
  `scripts/win32/census.py` `static_imports`,
  `apps/libprint/pointprint_binary.c` `pe_budget`, the `oft-empty` corpus
  entry (`tests/host/win32/fixtures/corpus.json`; the census line
  `STATIC provider.dll -> FixtureValue` is back in
  `docs/design/win32-census/fixtures.txt`).
- **Kept from round 2.** The end-of-list rule (`Name == 0 || FirstThunk == 0`,
  Size ignored), the out-of-image OFT fallback, the skip of a descriptor with
  both lists empty, the DLL-name bound check of a skipped descriptor (F5), the
  budget caps (F1), the seed handling (F2, F3).
- **Difference from Wine 10.0 and ReactOS, recorded.**
  - Wine 10.0 `dlls/ntdll/loader.c:1108-1119` `import_dll`:
    `import_list = OriginalFirstThunk ? OFT : IAT; if (!import_list->u1.Ordinal)
    "Skipping unused import"`. An empty, non-zero OFT over a non-empty IAT
    skips the DLL and binds nothing; CiukiOS loads it and binds through the
    IAT.
  - ReactOS `LdrpHandleOldFormatImportDescriptors` skips on an empty IAT
    first entry, and `LdrpSnapIAT` then reads the (empty) OFT: it loads the
    DLL and binds nothing. CiukiOS differs here too.
  - Why CiukiOS keeps the contract rule: the lead decided (round 3) that
    contract [F5] is binding and was cross-reviewed. Windows 98's behaviour for
    this case has no primary source (section 2 above), so the difference
    cannot be called a defect against it. It matters only for an empty,
    non-zero OFT over a non-empty IAT, which no known image relies on.
- **Host case.** `tests/host/win32/pe_import_layout_test.c` case 7: an empty
  OFT with a full IAT binds through the IAT (3 modules, 5 symbols), identical
  to the same image with OFT 0; `test_loader.py` checks the census on the same
  bytes. The case for a descriptor with both lists empty (case 6) is
  unchanged. Point and Print inspector: the dependency inventory lists what
  the loader loads (lead decision 2).

## 4. Records to check on the owner's next GTA III start

- `[win32] load check=import-thunk-unaligned-accepted module=image`: the old
  refusal is gone. It appears once.
- `[win32] warning check=copy-protection-safedisc2`: the wrapper was
  identified.
- `startup stage=mapped` and `bound` for pid of gta3.exe; no
  `refuse invalid-image`.
- File records for `GetTempPathA` subdirectories (`~xxxxxx\`), `~*.tmp`
  extraction, and the opens of `\\.\SECDRV`, `\\.\Global\SecDrv`, `\\.\SICE`
  (refused).
- Any `missing-export` or `missing-dll` record, and any exception or crash
  record of the process, with its EIP inside `stxt371` or a `~*.tmp` module.
- A SafeDisc error box: its text and code.
- Start menu: no `.fx-bc-disk-tools` in `Start Menu\Programs`, no dot files in
  the All Users Start Menu, `start-menu-disk-tools.seed` in
  `<profile>\Settings`, and the four `start-menu-*.seed` records in the
  SETTINGS folder.

## 5. Open points

- SafeDisc 2.51 needs kernel-mode protection support, which N2/Q11 put out of
  scope. Keeping or changing that is the owner's decision. Redump lists the
  GTA III 1.1 discs with no protection.
- WNASPI32 (raw CD access): a separate decision, useful on its own for other
  titles, not a path to running GTA III 1.0.
- The Windows 98 loader's tolerance of unaligned thunks, of a Size-0 import
  directory and of empty descriptors is inferred, not sourced: a residual risk
  for images that only ever ran on Windows 9x.
- Round 2 F4 (Wine's empty-OFT skip) was reversed in round 3: contract [F5]
  stands (section 3b).
- Round 2: no import-walk work budget in the Win32 and NDIS loaders (section
  3a, F1 audit). This predates fx-gta3.
- GTA III's exact import layout is unconfirmed. The synthetic image follows the
  published SafeDisc 2 layout. A census of the owner's `gta3.exe`
  (`python3 scripts/win32/census.py`), run locally by the lead, would confirm it.
