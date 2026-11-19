# fx-inst-engines — 32-bit installer engines on the H1 census host (2026-11-18)

Directive `docs/directives/fx-inst-engines.md`; measuring tool `tests/host/win32/installers/census.py` (production
builtins of this tree, reused Wine PEs, confined H1 adapter, private installers in `legacy/local/installers/` and
`build/downloads/win32/`). The installers are untrusted data: nothing here records their text; window titles, file names
and registry names are never kept. QEMU was not used. Hardware and QEMU evidence is the lead's (`acc-installer-<family>`).

## Census after this lane

`stage: completed` = the setup process ended by itself with its family's success exit code, left files outside TEMP
(its folder, or `C:\WINDOWS\SYSTEM` for a runtime), and, where it registers one, an Uninstall key. "Uninstalled" = the
registered `UninstallString` was then run in the same tree, with the family's answers: key removed, files removed.

| Family (sample) | Before (census of the directive) | After | Uninstaller afterwards |
| --- | --- | --- | --- |
| Inno Setup 4.2.7 | refused at load (MPR), then black windows, then registry error 5 | completed: 56 files, 4 links, Uninstall key | key removed, 1 file left (`unins000.exe`: Inno's self-delete) |
| Inno Setup 5.2.3 | as above | completed: 68 files, 4 links, key | key removed, 0 files left |
| NSIS 2.46 | 379 files, 2 links, no Finish page within 120 s | still not completed: 379 files, 2 links, Uninstall key, window never repainted (gap 1) | not run |
| Wise 32 (Python 2.2) | one frame, no wizard page | completed: 2182 files, 5 links, key | key removed, 0 files left |
| Wise 32 (Half-Life Uplink) | one frame | installs 69 files (93 MB), 5 links, key, reaches "Installation Completed", the process does not exit after Finish (gap 2) | not run |
| IExpress (VB6 SP6 runtime) | exit 43 after a complete install | completed: exit 0, 6 system files | no Uninstall key (a runtime) |
| WinZip SE + vendor (Unreal Tournament demo) | `Transient.dll` "missing" | completed: 326 files, 8 links, key | key removed, 0 files left |
| WinZip SE + vendor (RollerCoaster Tycoon demo) | setup UI, 76 temp files | setup reaches "Copying files", copies the four root files, then "a file or files could not be copied" (gap 3) | not run |
| MindVision VISE (Quake III demo) | 27 frames, 7 temp files at 120 s | completed in 37 s: 304 files, 10 links, key | key removed, 0 files left |
| Vendor (Jazz Jackrabbit 2 shareware) | completed | completed: 58 files, 5 links, key | key removed, 0 files left |
| Vendor (Total Annihilation demo) | exit 13 after 3 files | completed: 3 files; exit 13 is the vendor's own value (below) | no uninstaller |
| Blizzard (StarCraft shareware) | UI, no install | completed in 31 s: 10 files (41 MB), 5 links, key | key removed (answers `U.`) — re-verify in the final run below |
| Blizzard (Diablo shareware) | UI, no install | `SFile read error` on the CD root; not completed (gap 4) | not run |

Setup Factory 5/6, Ghost Installer, Gentee, Inno 2.0/3.0 and NSIS 1.x/3.0 samples were **not** added: they are
downloads whose redistribution terms and receipts need the lead's decision (see "Decisions needed").

## What was wrong (each fixed in the personality or its host, each with a host test)

1. **Link break since fx-inst-dxredist.** `sdk/win32/ldr/installer.c`: `install_helpers` and `register_engines` were
   inlined into `w32_installer_intercept`; their `W32_PATH_MAX` (1024) buffers pushed the frame past 4 KiB and the
   mingw build then called the CRT's `__alloca` stack probe, which the freestanding ntdll does not have. Both are
   `noinline` now (one 1 KiB buffer per small frame). `test_loader` 15/15 and `test_ddraw` 22/22 were red; green again.
   `heap_stress` in `tests/host/win32/adapter/runtime_tests.c` still demanded that every segment return after a full
   free; fx-q3mesa round 2 (`41a9f888e`) retains up to `RETAINED_FREE` = 1 MiB. The test now bounds the retained
   segments and `heaps()` still checks the baseline after `RtlDestroyHeap`.
2. **ADVPACK `DoInfInstall` convention** (`sdk/win32/ldr/loader.c`, `win9x_convention`). IExpress' `wextract.exe`
   (every IExpress/advpack INF package: VB and VC runtimes, DirectX redistributables) tests `eax != 0` for success; the
   reused Wine 10.0 `advpack.dll` (`dlls/advpack/install.c`) returns an HRESULT, S_OK = 0, so every package ended with
   exit 43 after a complete install. The loader hands out a BOOL adapter for the builtin's export (GetProcAddress and
   import binding); a copy a package carries is not a builtin and keeps its own function.
   Test: `tests/host/win32/test_instengines.py` (real i386 execution; fails on the old loader with `RESULT 0`).
3. **Window class table.** `sdk/win32/user32/internal.h` `U32_CLASSES` 64 -> 512. The Unreal Tournament setup registers
   one class per `WWindow` subclass and asserts (`RegisterClassExA` failed, error 8) at the 65th; Delphi programs (every
   Inno Setup) registered past 64 too, so their wizard windows were created without a class and never painted.
   Windows has no such limit (class atoms 0xC000-0xFFFF). Test: `test_class_table` in `user32_test.c` (300 classes,
   a window of the last, all unregistered). This single limit was the cause of "Wise wizard never appears", of the
   black Inno windows and of the UT "Transient.dll" symptom (Unreal probes `System\Transient.dll` and moves on).
4. **Registry: create under a parent handle** (`apps/w32srv/registry.c`). Inno opens `...\Uninstall` with
   `KEY_QUERY_VALUE|KEY_ENUMERATE_SUB_KEYS` and creates its product key under that handle; w32srv demanded
   `KEY_CREATE_SUB_KEY` on the handle (error 5, "RegCreateKeyEx failed; code 5"). Windows ignores the access mask of the
   parent passed to `RegCreateKey(Ex)` on every version (Wine commit 8cb3f92e5, `server/registry.c`:
   `get_hkey_obj(req->parent, KEY_CREATE_SUB_KEY)` -> `get_hkey_obj(req->parent, 0)`, with a test). The new key itself
   is still checked by the policy in `walk`; a handle's own operations still need their masks. Test:
   `create_under_read_handle` in `registry_test.c`, run by `test_registry.py`.
5. **GDI32 `GetFontLanguageInfo`** (`sdk/win32/gdi32/font.c`, after Wine 10.0 `dlls/gdi32/font.c`) and the remaining
   Windows 95/98 GDI32 entry points CiukiOS lacked (`scripts/win32/win98_exports.py`, `GDI32` table: enhanced-metafile
   readers, ICM and colour-space calls, kerning, glyph outline, world transform, `PolyTextOut`, ...). Inno Setup 5's
   `Compil32.exe` (started from the Finish page) was refused with `missing-export gdi32.dll GetFontLanguageInfo`, then
   `GetEnhMetaFilePaletteEntries`. Names without an implementation are the module's W21 stubs (failure value + error
   120, as Windows 9x answers its NT-only calls). `engine_test.c` checks `GetFontLanguageInfo`; `test_w32exports`
   checks the table against the built DLL.

H1 host (test harness only) defects found on the way, each affecting every run of its kind:

* `VirtualQuery` of the calling thread's stack answered "free", so `IsBadWritePtr(stack buffer)` was TRUE: SHFOLDER.DLL
  (`_shfoldr.dll` that Inno bundles) validates its output buffer with it and returned E_INVALIDARG from every
  `SHGetFolderPathA`; Inno could not expand `{group}` and created no shortcuts. `h1_services.c` `stack_query`; test in
  `h1_endpoint_test.c` (model TEB). The kernel's `w32_vm_query` walks the real address space and is not changed.
* `CreateDirectory` of a missing parent returned ERROR_FILE_NOT_FOUND (2); the kernel returns ERROR_PATH_NOT_FOUND (3)
  (`files.c`, `W32_F_MKDIR`) and the RollerCoaster Tycoon setup creates the parent on exactly that code.
  `host_services.py`; test `test_create_directory_error_codes_follow_the_kernel`.
* `CreateProcess` flags: the host refused anything but three flags. The priority classes and `CREATE_SUSPENDED`
  (Jazz Jackrabbit 2's uninstaller passes `0x44` to re-launch a temporary copy of itself) are accepted; a suspended
  child starts at once (the adapter has no cross-process thread control).
* The census ran without the font service: dialog text had no metrics and the Sierra Wise setup stayed on its first
  page. `census.py` enables it (`CIUKI_CENSUS_FONTS=0` disables).

## Census tool (`census.py`, `h1_game.c`)

* `ANSWERS`, `UNINSTALL_ANSWERS`, `EXTRA_OPTIONS`, `COMMAND_SUFFIX`, `NO_DEFAULTS`, `EXIT_OK` per family.
  `answers=` characters: `.` Enter, lower-case letter a dialog key, **upper-case letter Alt+letter** (new), `_` Space,
  `~` Tab, `#` Alt+F4, `!` Escape, `*` the owner's secret.
* The uninstaller phase: after `completed`, the first registered `UninstallString` runs in the same tree; the report
  carries `key_removed`, `program_files_after`, `presses`, `windows`.
* Stage `completed` no longer requires files outside the system folder only; runtimes that install into
  `C:\WINDOWS\SYSTEM` complete.
* Local diagnosis switches (never kept): `CIUKI_CENSUS_TRACE`, `_VERBOSE`, `_RAW`, `_KEEP`, `_REGDUMP`, `_CAT`, `_NO_UNINSTALL`.
* Total Annihilation: the Cavedog setup is an MFC dialog program; its `WinMain` returns `CWinApp::m_msgCur.wParam`, the
  last message the dialog loop pumped. After the operator's Enter that is the key-up of `VK_RETURN`, 13. A mouse click
  on OK would leave another value, so the census accepts 0 and 13 (`EXIT_OK`); the install itself is complete
  (three files). This is not a CiukiOS defect.

## Remaining gaps

1. **NSIS 2.46** copies all 379 files, writes the registry and the Uninstall key, then the dialog never repaints and
   the install thread never writes the uninstaller: the trace ends after the last `MementoSection_*` value and Enter
   beeps. Suspect: the install thread's cross-thread `SendMessage` to the UI thread (NSIS runs the sections in a
   worker thread). Not isolated.
2. **Half-Life Uplink (Wise)** reaches its last page; the process does not end after Finish.
3. **RollerCoaster Tycoon demo (WinZip SE + vendor setup):** the vendor copy loop stops after the four files of the
   target root before its first sub-folder (`Data`, `Tracks`, `Scenarios`) and reports the failure box.
4. **Diablo shareware (Blizzard):** `AUTORUN.EXE` reads `D:\title.bmp` (absent in the extracted tree), opens the CD
   root and `ReadFile` on that handle fails with 31 -> `SFile read error`.
5. **Alt+accelerator on a Delphi radio button** only moves the focus (the Inno licence page needed Space after Alt+A);
   not compared with Windows 98.
6. New families (Setup Factory 5/6, Ghost Installer, Gentee, Inno 2/3, NSIS 1/3.0): not sourced.

## Sources

* Wine commit 8cb3f92e5, `server/registry.c`, "All versions of Windows ignore the access rights of the passed in parent
  handle to RegCreateKey(Ex)" (goma.googlesource.com/wine/+/8cb3f92e53b87da6fd0447b39fa648788701a184).
* Wine 10.0 `dlls/advpack/install.c` (`DoInfInstall`, HRESULT), `dlls/gdi32/font.c` (`GetFontLanguageInfo`).
* The kernel's own records of the Microsoft contracts used above (`src/kernel/proc/win32/files.c` comments:
  CreateDirectory ERROR_PATH_NOT_FOUND / ERROR_ALREADY_EXISTS; `sdk/win32/shell/folders.c`: SHGetFolderPath S_FALSE for
  a missing folder). Not re-read from Microsoft Learn in this lane; the Windows 98 Resource Kit text (`build/rskt`)
  was not searched either (no network or book lookup was needed for any decision above).
