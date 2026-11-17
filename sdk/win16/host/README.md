# Executable Win16 host

`main.c` is the PE32 entry point. It supplies native virtual memory, threads,
waits, loader snapshots, DOS transport and the real LDT/RUN gates. `tasks.c`
owns cooperative token admission and task objects; `run.c` dispatches guest
events and typed imports. `winmem.c` supplies the documented WINMEM32 memory
operations. No guest instruction executes as flat host code.

Build the host without an OS image:

```sh
nice -n 19 python3 -B scripts/win16/host.py --output build/host/win16/pehost
```

The builder emits `win16host.exe` and a source/hash/import manifest, checks
external symbols with `llvm-nm`, and links the exact import set. The normal
builtins builder and image payload list install the host at
`/System/Win16/win16host.exe`. Linking a PE does not prove that the native
kernel gate executed.

The frozen sibling `rt/abi16.h` stays unchanged. The existing full-width RUN
wire record and private `mixed16.h` target sidecar carry USE32 offsets.
Selector validation retains owned mappings and checks CS.D and SS.B
independently. WINMEM32 publishes verified names; original ordinals are not
guessed.

Portable execution fixtures supply a small independent instruction oracle
through `w16_run_ops`. They exercise production dispatch, startup, callbacks,
Catch/Throw, dynamic lookup, mixed-width calls and repeated context teardown.
Other fixtures exercise the actual protected DOS/VFS implementation and all
eight WINMEM32 operations. Run them sequentially:

```sh
ASAN_OPTIONS=detect_leaks=0 nice -n 19 python3 -B -m unittest tests.host.win16.test_execution -v
```

The invocation's leak setting is the owner's explicit sandbox workaround;
repository sanitizer policies remain unchanged. The full directive is still
partial: self-loader integration, the complete P3 matrix, full containment,
binary extender/thunk connectors and original-installer acceptance remain
unclosed. See `docs/validation/fx-bc-w16ui.md` and the preserved report at
`build/codex/fx-bc-w16ui-report.md` for exact evidence and remaining adapters.


Fix/completion: ABI v2 is declared in `rt/abi16.h`; the default load policy
refuses ambiguous NE 2000h. The four Open Watcom application gates live in
`tests/host/win16/test_apps.py`, with reviewed trace/GDI/surface pins in
`apps/fixtures.json`. LZEXPAND uses the host's P3 DOS backend. See
`docs/validation/fx-bc-w16ui.md` for review coverage and acceptance limits.

The 14:36 review fixes native DLL search and snapshot reuse, dependency WEP
and local-heap retirement, repeated task/instance cleanup, scoped explicit
DLL uses and media/MMIO drain. Native worker handles are reaped before their
task slots are overwritten. Fixed and variadic argument windows cover the
complete span crossing 64 KiB. Regressions are in `test_review1436.py`.

fx-bc-w16c round 2: generic thunks (KERNEL.513-518) and 16->32 flat thunks
(DllEntryPoint, ThunkConnect16, C16ThkSL01/C16ThkSL, KERNEL32
ThunkConnect32 through the provider `main.c` registers) load the paired
32-bit DLL into this process and call it natively (`call32`, `w16_call_sl`,
i686 only). Fixtures: `test_apps.py` `test_generic_thunks`,
`test_flat_thunks`; see `docs/validation/fx-bc-w16c.md`.

fx-bc-w16c round 3: 32->16 flat thunks. `w16_host_call16` runs a 16-bit
target as a nested call of the task holding the Win16 lock (KERNEL32
QT_Thunk/FT_Thunk through the provider table of `w32/win16_thunk.h`);
`w16_host_map_ls`/`unmap_ls`/`map_sl` serve MapLS/UnMapLS/MapSL;
ThunkConnect32 accepts LS01. Watcom Win386 DLLs (w386dll.ext) load and run;
data segment registers of suspended frames that name a freed selector become
null at RUN entry. Fixtures: `test_flat_thunks` (LS part), `test_win386_dll`.

fx-is5win16: InstallShield 5 stubs run here first. `main.c is5_check` checks
the stub's and its `_SETUP.DLL`'s builtin imports (`w16_host_missing_import`)
and starts `C:\System\Win32\is5boot.exe` only as the logged fallback
(`[win32] is5 path=fallback reason=...`). `w16_search` (search.c) is the
Windows 3.1 search order for modules, programs and OpenFile. DOS3Call takes
the INT 21h path. See `docs/validation/fx-is5win16.md`.
