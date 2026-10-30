# fx-quakepak: Quake opens its pak file in the DOS Box

- **Written:** 2026-10-30 10:24 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Priority: the 1.0 Beta DOS titles.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-quakepak`, branch `wt/fx-quakepak` from `wt/integ11b` (`98c90ca7b`).

## Evidence

QEMU, image `90e64163…`, run `255c79ad`. Captures `build/calibration/quake/10-*` to `17-*` and the run's serial log are in `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/`.

**Install.** The Quake shareware install through De-ICE completes, and the tree on C: is 16/16 byte-identical to the reference, including `ID1\PAK0.PAK` (18 MB).

**Start.** QUAKE.EXE 1.06 (DJGPP, CWSDPMI, protected mode through the DOS Box's DPMI host) prints:
```
malloc'd: 23703552
FindFile: can't find gfx/pop.lmp
Playing shareware version.
Error: W_LoadWadFile: couldn't load gfx.wad
```
and returns to the prompt.

**Reading of the id source.** In WinQuake `common.c`, `COM_LoadPackFile` prints "Added packfile …" when the pak opens. That line is absent. `Sys_FileOpenRead` in `sys_dos.c` does `open(path, O_RDONLY|O_BINARY)` and returns -1 silently, and an fstat failure would have printed an error, so **the open of `./id1/pak0.pak` failed**. The path is relative, starts with `./` and uses forward slashes.

**Serial log.** It has no `[dosvm] ifs-fail` for PAK0.PAK or ID1, and the IFS's 11xxh path records its failures. So the open failed before the redirector, or through a route the IFS does not log:
- the DPMI host's INT 21h translation;
- DJGPP's LFN probing (AX=71A0h, then 716Ch);
- FreeDOS TRUENAME with `./` and `/`;
- a DJGPP libc check: `_open` → `_dos_open`, `_use_lfn`, `__file_exists`.

## Scope

1. **Reproduce it.**
   - Use the DOS VM harness that runs protected-mode DPMI guests (the dosvm guest CPU and DPMI tests), or H57 with an independently written DJGPP-like fixture. The fixture makes the same calls in the same order: the LFN probe, then `open("./id1/pak0.pak", O_RDONLY|O_BINARY)` through the DPMI INT 21h translation, from a current directory of `C:\GAME\QUAKE`.
   - The real QUAKE.EXE from the pinned shareware archive may be used as optional host input only, never copied into tracked files.
   - Trace every INT 21h and INT 2Fh call with registers.
2. **Find the failing call** and compare it with MS-DOS 7 / Windows 98 semantics and the FreeDOS kernel: forward slashes and `./` in paths, TRUENAME, AX=6C00h/716Ch fallbacks and DPMI translation buffers. Record the sources.
3. **Fix the class.** Every DOS file call that fails before the redirector produces a rate-limited serial record naming the function, the path and the error, as `ifs-fail` does for 11xxh. Requalify H57 if the fork changes.
4. **Host tests:** an archive-independent regression, plus the optional real-binary replay.
5. Write `docs/validation/fx-quakepak.md`.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19`:
  - H57 (`--deice`);
  - the file API;
  - the unified fork;
  - the dosvm section (DPMI included);
  - the DOS identity test.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-quakepak-report.md`.
