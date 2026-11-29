# DOS programs in deep long-name folders (fx-doslongpath)

Owner report 2026-11-28 19:39, update upd12w, boot 90: Duke Nukem 3D extracted into
`C:\CiukiOS\Users\CiukiUser\Documents\RetroRobaCiuki\RetroRoba Ciuki\GAMES\DUKE3D` and
started from Files stops with `DOS/4GW Professional fatal error (1007): can't find file
D:\CIUKIOS\USERS\CIUKIU~1\DOCUME~1\RETROR~1\RETROR~1\GAMES\DUKE3H to load`. The window
showed a damaged prompt after `CD D:\CIUKIOS\...\DUKE3D`. The log has
`ifs-fail fn=7160 err=-36 name=DUKE3D.EXE dos=87` twice.

## Sources

- Windows 98 Resource Kit (owner's copy, `build/rskt/wrkc10_7.htm`, "Using Long File
  Names"): "Maximum path length is 260 characters, including NULL (compared to 80
  characters for a short name)"; ch. 10 "Creating Long File Names at the MS-DOS Prompt"
  (127-character command line, `/u:255`).
- Microsoft Windows 95 programmer's reference, INT 21h function 7160h minor codes 0 and 2
  ([0](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/win95/95func_044o.htm),
  [2](https://techshelps.github.io/MSDN/WINBASE/devdoc/live/pdwbase/win95/95func_0488.htm)):
  the destination "should be large enough to contain the largest possible Windows 95 path
  (260 characters, including the drive letter, colon, leading backslash, and terminating
  null character)".
- Ralf Brown's Interrupt List 61: [7160h CL=00h](https://fd.lod.bz/rbil/interrup/dos_kernel/217160cl00.html)
  (261-byte buffer), [CL=01h](https://fd.lod.bz/rbil/interrup/dos_kernel/217160cl01.html)
  ("67-byte (possibly 128-byte) buffer"; errors 02h/03h; buffer unchanged on error),
  [CL=02h](https://fd.lod.bz/rbil/interrup/dos_kernel/217160cl02.html),
  [7147h](https://fd.lod.bz/rbil/interrup/dos_kernel/217147.html) (buffer as large as
  71A0h reports), [47h](https://fd.lod.bz/rbil/interrup/dos_kernel/2147.html) (64-byte
  buffer), [3Eh](https://fd.lod.bz/rbil/interrup/dos_kernel/213e.html) (error 06h, invalid
  handle), [4Bh](https://fd.lod.bz/rbil/interrup/dos_kernel/214b.html),
  [CDS, table 01643](https://fd.lod.bz/rbil/interrup/dos_kernel/2152.html) (67-byte path).
- [DOSBox-X `src/dos/dos.cpp`](https://github.com/joncampbell123/dosbox-x/blob/master/src/dos/dos.cpp)
  `DOS_Int21_7160`: the whole short path is written (no 67-byte cap; `DOS_PATHLENGTH` 255).
  Wine `dlls/krnl386.exe16/int21.c` caps CL=01h at 67 in a branch marked FIXME; not
  taken as evidence.
- FreeDOS kernel: K2043 `kernel/task.c` `ENV_KEEPFREE 83` (decimal) and upstream master
  [`kernel/task.c`](https://github.com/FDOS/kernel/blob/master/kernel/task.c)
  `ENV_KEEPFREE 0x83` with `assert(sizeof(PriPathName)+3==ENV_KEEPFREE)`;
  `kernel/newstuff.c` `truename()` (`addChar` limit `SFTMAX`, then `*p = '\0'`),
  `kernel/dosfns.c` `DosChangeDir()` (CDS bound), `kernel/kernel.asm` (128-byte
  `PriPathName`/`SecPathName`).
- FreeCOM 0.85a (pinned archive): `lib/prprompt.c` (`$P`: `char pathname[MAXDIR]` with
  AX=7147h), `suppl/suppl.h` (`MAXDIR 66`), `lib/lfnfuncs.c` (`getshortfilename`,
  128 bytes), `cmd/dir.c` (`printLFNname`, 128 bytes), `lib/filecomp.c` (TAB completion,
  128/14/13 bytes), `lib/exec.c` + `shell/cswap.asm` (`dosCMDNAME` 128 bytes, `assert`
  compiled out of the release build).

## Root causes (deep-folder run, log lines 2663-2958)

1. **IFS 7160h CL=01h capped the short path at 67 bytes.** DOS/4GW reads its program
   name after the environment (76 characters here) and asks 7160h CL=01h for its short
   form. CiukiOS refused with ENAMETOOLONG, reported as DOS error 87 (not even one of
   the documented 02h/03h). DOS/4GW's fallback truncated the name to 64 characters
   (`...\GAMES\DUKE3` + `H`) and failed with error 1007. The `DUKE3D.ETX` open and the
   `3Eh BX=FFFFh` close also appear when the same game starts from `C:\GAMES\DUKE3D`
   (log line 11679): they are DOS/4GW's own probe, not a defect.
2. **FreeCOM `$P` overflowed a 66-byte stack buffer.** AX=7147h returns the long current
   directory (77 characters) into `char pathname[MAXDIR]`, 66 bytes. The prompt printed
   66 characters followed by garbage from the clobbered stack.
3. **Kernel environment block (latent).** K2043 sizes the child environment with the
   decimal `ENV_KEEPFREE 83`. `ChildEnv()` writes the 2-byte count and `truename()`'s
   path (up to 127 characters + NUL). A program path of 81-127 characters overran the
   block into the next MCB: EXEC failed with DOS error 8, or the arena was damaged.
   Upstream FreeDOS fixed it as `0x83`.
4. **Kernel `truename()` terminator (latent).** `addChar` admitted a 128th character, and
   its NUL landed past the 128-byte buffer.

## Decisions

- **71xxh path limit = MAX_PATH, 260 bytes with the NUL, for every input and output**,
  including 7160h CL=01h, 7147h and 71AAh query (`LFN_PATH_MAX`, `dos_unified_lfn.inc`).
  Rationale: the Resource Kit and the Win95 reference state 260; 71A0h already reports
  DX=260; RBIL's "67 (possibly 128)" for CL=01h is the classic CDS size, and the short
  path of a legal Windows 98 deep folder exceeds it (this report: 76 characters, within
  Windows 98's 80-character short-path limit). DOSBox-X likewise returns the whole
  short path.
- **A path over its limit is DOS error 3** (path not found), with the caller's buffer
  unchanged: the error RBIL lists for 7160h, and the one K2043's truename gives an
  over-long classic path. 71A8h (one name, not a path) keeps its own errors.
- **The CDS stays 67 bytes** (713Bh, 71AAh create, classic 3Bh): a directory whose 8.3
  path exceeds 66 characters cannot be current (error 3), as in MS-DOS 7 and FreeDOS.
  The DOS Box typist already refuses a working directory over 66 characters
  (`apps/dosbox/startup.h`).
- **Kernel**: `ENV_KEEPFREE 0x83`, exactly upstream; `truename()` rejects a 128th
  character before storing the NUL (127 characters + NUL, MS-DOS's 128-byte buffer).
  UNC names keep their upstream capacity. Patch 0002 (`fork.json`).
- **FreeCOM** (patch 0003, `shell.json`): `$P` buffer 260 bytes (static);
  `getshortfilename` 260 bytes; `printLFNname` bounded (no long name shown when the
  reconstructed short path cannot fit 260 bytes); TAB completion buffers sized from
  `MAX_INTERNAL_COMMAND_SIZE` and 260, and a completion that would not fit the command
  line is refused (beep); XMS-swap EXEC of a name that does not fit `dosCMDNAME` (128)
  runs without swapping, so the kernel answers it (error 3 from truename). Buffers are
  static, so FreeCOM's 4 KiB stack does not grow.
- **Launcher**: an empty PIF working directory starts the program in its own folder
  (`desk_w32_dos_prepare`); this already held and is now tested explicitly with the
  owner's folder.

## Host evidence

`tests/host/dos/h57/doslongpath.asm` on the real fork kernel and the live IFS
(`tests/host/dos/unified_file.py`, group `doslongpath`; quick mode
`--doslongpath-fork-build <fork build> [--doslongpath-part=N]`), with these parts:

| Part | Checks | Before (K2043 kernel / HEAD IFS) |
| --- | --- | --- |
| owner | owner's tree (7139h); CD by 65-char 8.3 path; 47h (62 chars); 7147h (77 chars, nothing after the NUL); 7160h CL=01h of `DUKE3D.EXE` and of the long path = 76-char short path; CL=02h = 91-char long path; EXEC of the 76-char path, child reads the environment name, 7160h CL=01h/02h of it, MCB chain | fails: 7160h CL=01h error 87 |
| cds | 66-char current directory, 47h fills all 64 bytes; 67 characters: 3Bh and 713Bh error 3 | fails: 713Bh error 87 |
| exec | EXEC of 80/81/127-char 8.3 paths with a slack-free environment; 128 characters refused, nothing written; MCB chain | K2043: the 81-char EXEC fails with error 8 (arena); HEAD IFS: child 7160h fails |
| lfn260 | 7160h CL=00h 259 chars ok, 260 error 3; CL=01h returns a 259-char short path (50 levels of `a b` = `AB~1`), 260 error 3 with the buffer unchanged; 7139h of 260 chars error 3 | fails: error 87 |
| cwd255 | 255-character long current directory: 7147h returns it whole | passes before (regression guard) |
| dvol | gated read-only D:, 65-char 8.3 directory: relative `DUKE3D.GRP` by 3Dh (2F/1116h), 6Ch, 716Ch; 7160h CL=01h of the relative name; 3Eh of FFFFh and 0123h error 6, an open handle unaffected; EXEC of D:\...\DUKE3D.EXE whose child opens the data file from the inherited directory | fails: 7160h CL=01h (relative opens and 3Eh pass before: guards) |

Production VM path with the CiukiDOS shell (`doslongpath_shell`, after `cdslash` in the
full run): `DLP.COM M` makes the tree; the shell CDs to the 65-character directory; the
prompt shows the whole 80-character `C:\CiukiOS\...\DUKE3D>`; the typed 76-character
program runs (exit 25h); `CD` prints the 8.3 directory (FreeCOM 0.85a upstream: `cwd()`), also after `CD` by the quoted
long path. Launcher: `tests/host/desktop/win32_launcher_test.c` (empty Start in, owner's
folder) and `dosbox_autorun_test.c` (65-character directory typed, 67 refused).

## Acceptance case for the lead (QEMU `qemu-t23`)

Copy a DOS/4GW game that is already in the acceptance (its data file included) into
`C:\CiukiOS\Users\CiukiUser\Documents\RetroRobaCiuki\RetroRoba Ciuki\GAMES\<GAME>`
(8.3 directory 63-65 characters, program path over 67), start it from Files with no
working directory: the window shows the long-path prompt without garbage, DOS/4GW
starts without error 1007, the game opens its data file from the deep current directory
and reaches its title screen; the log has no `ifs-fail fn=7160`.

## Round 2 (2026-11-28/29): the 66-character working directory

Lead decision (2026-11-28 20:41, after the research below): Windows 95/98 keep the
MS-DOS 66-character current-directory limit, so CiukiOS keeps it too; it is recorded in
`docs/design/unified-dos-contract.md` ("fx-doslongpath amendment").

Sources:
- Microsoft KB [Q154059](https://jeffpar.github.io/kbarchive/kb/154/Q154059), "PRB:
  Commands Fail in Makefile if Directory Over 66 Characters": "When running in MS-DOS
  mode on Windows 95, the MS-DOS limitation of 66 characters, including the drive and
  colon, still applies. Long filenames are counted as 8 characters when determining the
  total length of a directory." Status: "by design".
- Microsoft KB [180331](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/180/331.HTM)
  (Windows 95 MS-DOS Prompt, `cd` by the 8.3 alias) and KB
  [107106](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/107/106.HTM)
  (66-character MS-DOS path limit).
- Windows 98 Resource Kit `wrkc10_7.htm`: 260 characters for a long path, "80 characters
  for a short name".
- Stan Mitchell, *Inside the Windows 95 File System* (O'Reilly 1997), ch. 12 and
  appendix C: IFSMgr keeps a per-VM `pv_curdir[32]` returned by
  `IFSMgr_Win32GetVMCurdir` for Win32 callers, and copies the DOS CDS into its volume
  information; nothing there lets a DOS VM's 3Bh/47h exceed the CDS.
- RBIL [3Bh](https://fd.lod.bz/rbil/interrup/dos_kernel/213b.html),
  [713Bh](https://fd.lod.bz/rbil/interrup/dos_kernel/21713b.html),
  [47h](https://fd.lod.bz/rbil/interrup/dos_kernel/2147.html),
  [7147h](https://fd.lod.bz/rbil/interrup/dos_kernel/217147.html), CDS table 01643;
  FreeDOS kernel `kernel/dosfns.c` `DosChangeDir()` (`DE_PATHNOTFND` when the path does
  not fit `cdsCurrentPath`).

Behaviour (as Windows 98):

| Case (owner's `...\RetroRoba Ciuki\GAMES`, 58 characters in 8.3 form) | Result |
| --- | --- |
| `Duk e3` (`DUKE3~1`, 66 characters) by 713Bh, absolute or relative | current; 47h fills its 64 bytes; 7147h returns the long form |
| `Duke 3D` (`DUKE3D~1`, 67), its 128-character subfolder, a 259-character long path (8.3: 175), a 260-character path | 713Bh and 3Bh (on the 8.3 form) error 3; current directory unchanged |
| Launch from Files, Run or the Start menu of an MS-DOS program whose working folder is 65/66 characters in 8.3 form | starts in that folder |
| Same with 67, 128, 259 or 260 characters | refused before the DOS Box opens; the message gives the folder's MS-DOS length, the 66-character limit and the remedy (`C:\GAMES`), English and Italian |

The message replaces the generic "This shortcut is unavailable..." / Run error / Start
menu settings error. Before round 2 `desk_w32_dos_prepare` admitted a 67-character
folder into its 68-byte field and the DOS Box typist (`apps/dosbox/startup.h`, 66) then
refused it without a word.

Round 2 also fixes the `dosvm-scheduler` host build: `tests/host/dosvm_timer_pacing_test.inc`
named its PIT read-back helper `timer_latch`, which since fx-irqchain round 2 clashes with
`src/kernel/core/sync.c`'s `static struct kwork_latch timer_latch`. The test helper is now
`pit_counter_latch` (also in `dosvm_opl_wait_test.inc`); the kernel latch is unchanged.

Host evidence: `doslongpath.asm` part `ocds` (part 6) on the fork kernel and the live
IFS; `win32_launcher_test.c` (65/66 start, 67/128/259/260 refused, lengths reported, a
later valid launch unaffected); `shell_launch_test.c` (Start menu worker keeps the
folder length only for that refusal; the message text); `window_model_test.c` row
`run` (the Run dialog keeps the command and shows the reason).
