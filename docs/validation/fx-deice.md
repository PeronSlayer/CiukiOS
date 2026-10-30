# De-ICE drive and destination investigation

Recorded 2026-10-30. Host replay of the pinned DOOM, Heretic and Quake
shareware installers on the CiukiDOS fork, production DFV2 adapter and live
native IFS/FAT/VFS, using libx86emu. No QEMU or hardware run, and no OS image
was built. The directive's proposed invalid-drive explanation is disproved
by this replay.

## Findings

The character before `\DOOMS` is the installer's input marker, byte **10h**,
not a drive letter or byte 3Fh. Before editing, the raw input row contains
`B3 20 10 5C 44 4F 4F 4D 53` (border, space, marker, `\DOOMS`). The DOS Box
shows a question mark there because `glyph_row()` in
`src/kernel/vm/dosvm_vga.c` falls back to the ASCII question-mark bitmap for
10h. The original screenshot `06-original-installer-4.png` was inspected;
its marker is in the same position. A framebuffer screenshot alone cannot
establish the byte stored in the text cell.

De-ICE starts editing at the end of its prefilled destination. Literal
`C`, `\GAME\DOOM`, Enter, `Y` therefore submits **`\DOOMS\GAME\DOOM`**.
The installer issues AH=39h once for that whole path; it does not create
missing intermediate directories. AH=39h returns **CF=1, AX=0003h**, which
causes “That directory is invalid!” This result agrees with DOS semantics.
Clearing the six prefilled characters before entering `\GAME\DOOM`, with
`C:\GAME` already present, succeeds. Accepting the unedited `\DOOMS`
destination also succeeds.

The same two successful destination cases completed for Heretic (De-ICE
1.2) and Quake (De-ICE 1.4). The DOOM and Heretic installer executables are
byte-identical; Quake's differs. Each output self-extractor was read back
through native VFS and its size and SHA-256 matched the concatenation of
the original numbered archive members. This checks the De-ICE copy stage,
not execution of the self-extractor, SETUP, or the game.

## Call trace

`build/host/dos/h57/deice-*.log` records every software INT 21h and INT 2Fh
with AX/BX/CX/DX/SI/DI/BP, DS/ES/SS, CS:IP, SP and FLAGS at entry and
return. IDs connect nested calls. Terminating calls are explicitly marked
as having no return; calls still pending at a deliberate input stop are
marked stopped. Path arguments, AH=47h output, keyboard bytes, screen text
and the raw input row are also recorded.

The decisive DOOM sequence is:

| Operation | Result |
| --- | --- |
| Start on protected D:, AH=19h | AL=03h |
| AH=0Eh, DL=02h | AL=1Ah (LASTDRIVE=Z) |
| AH=36h, DL=03h | AX=0008h, CX=0200h; valid free/total cluster counts |
| AH=19h after selecting C: | AL=02h |
| Temporarily restore D: and query C: space | Selection and space query succeed |
| Re-select C:, AH=19h | AL=02h |
| AH=47h, DL=00h, DS:SI buffer | CF=0, AX=0100h, empty root-relative path |
| AH=3Bh, appended `\DOOMS\GAME\DOOM` | CF=1, AX=0003h |
| User confirms creation; AH=3Bh, saved `C:\` | CF=0 |
| AH=3Bh, appended destination | CF=1, AX=0003h |
| AH=39h, appended destination | CF=1, AX=0003h; invalid-directory message |
| Corrected input: AH=39h, `\GAME\DOOM` | CF=0 |
| Corrected input: AH=3Bh, `\GAME\DOOM` | CF=0; copy completes and installer returns zero |

No drive query in this sequence returns FEh/FFh as the current drive, and
AH=36h does not return FFFFh. AH=47h supplies the expected DOS pathname
form. No additional unsupported INT 2Fh query causes the symptom.

## Implementation and scope decision

The change adds a mandatory independent assembly regression to H57 and an
optional original-installer replay (`run_unified_file.sh --deice`). It adds
keyboard feeding armed after CONFIG.SYS, text cursor/cell capture, simple
retrace/timer transitions needed by the installers' runtime, interrupt
tracing, and native output-file hash inspection to the host harness. Input
exhaustion stops console waits, never the Ctrl-C polling performed during
file copies. These fixture responses are not hardware timing evidence.

The independent fixture checks selection from protected D: to C:, drive
count/current-drive/free-space/getcwd results, failure on a missing parent,
successful create/chdir/restore, D:'s independent cwd, and denial of D:
mutation. It has no dependency on any game archive.

There is no fork or IFS correction: making AH=39h recursively create
ancestors would break the documented DOS contract. Changing correct drive
results would likewise be unjustified. The lead must decide whether to
extend scope to the synthetic ROM font's missing control-symbol glyph
family; the directive currently limits production fixes to the fork/IFS.
The renderer remains unchanged in this worktree. An installation into
`C:\GAME\DOOM` needs its parent to exist and the prefilled text to be
replaced. No ABI or public SDK header, panic path, or vendored code changes.

## Qualification limits

Fresh H57 qualification is blocked before guest execution: sandboxed Open
Watcom `wmake` exits with “Bad system call”. Supplemental replay uses the
existing `wt/integ11b` fork-a build, with every source, fork-manifest,
patch and binary hash checked against this worktree. Its kernel SHA-256 is
`4c886ce7c40a01d441607b7e617da1c813a8abe0998f2c8d53c4498175df6c3e`.
The native adapter and CPU harness are compiled from this worktree. The
supplemental path never publishes or substitutes a qualification record.

The independent fixture and all seven original-installer scenarios reach
their semantic assertions successfully. Each sanitized CPU process still
exits 1 because LeakSanitizer cannot perform its exit scan under this
sandbox's ptrace restrictions. Leak detection was not disabled. This is
partial execution evidence, not a green H57 gate. Exact verification
commands, exits and first failures are in `build/codex/fx-deice-report.md`.

## Primary sources and comparison

- [RBIL AH=0Eh](https://fd.lod.bz/rbil/interrup/dos_kernel/210e.html) and
  [AH=19h](https://fd.lod.bz/rbil/interrup/dos_kernel/2119.html): selection
  takes a zero-based drive, returns a drive-letter count; current drive is
  returned zero-based. Observed C:=2 and D:=3 match.
- [RBIL AH=36h](https://fd.lod.bz/rbil/interrup/dos_kernel/2136.html):
  sectors/cluster, free clusters, sector bytes and total clusters; FFFFh
  denotes an invalid drive. The measured C: result is valid.
- [RBIL AH=47h](https://fd.lod.bz/rbil/interrup/dos_kernel/2147.html):
  no drive prefix or leading backslash in the buffer; successful AX=0100h.
  The observed root result agrees.
- [RBIL AH=39h](https://fd.lod.bz/rbil/interrup/dos_kernel/2139.html) and
  [AH=3Bh](https://fd.lod.bz/rbil/interrup/dos_kernel/213b.html): ancestors
  must exist for MKDIR; a drive-qualified CHDIR changes that drive's cwd
  without selecting it. These rules explain the failed append and the
  successful C:/D: cwd isolation tests.
- FreeDOS K2043 [dispatcher](https://raw.githubusercontent.com/FDOS/kernel/ke2043/kernel/inthndlr.c)
  and [DOS functions](https://raw.githubusercontent.com/FDOS/kernel/ke2043/kernel/dosfns.c),
  compared with the repository's hash-pinned patched source:
  `DosSelectDrv`, `default_drive`, `DosGetCuDir`, `DosChangeDir`, and the
  directory redirector callouts. The native `do_dir()` passes the requested
  name to VFS, with normal DOS error translation.
- Linux's upstream [8x16 font source](https://raw.githubusercontent.com/torvalds/linux/master/lib/fonts/font_8x16.c),
  character 16: corroborates the right-pointing marker glyph at that cell
  index. It was consulted only; no glyph data was copied or vendored.
- Windows 98 Resource Kit, local read-only `wrkc29_2.htm`, “Redirectors and
  Installable File System Manager”: IFS Manager distinguishes local and
  remote providers. A native IFS callout does not itself imply a network
  drive. This investigation concerns Windows 98 DOS sessions, not NTVDM.

The installer observations come from the exact local size/SHA-pinned
archives in `config/dos-titles.json`; no original installer bytes were
added to tracked files.
