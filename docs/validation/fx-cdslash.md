# fx-cdslash: CHDIR with a trailing separator on the unified CiukiDOS IFS

Research and implementation: 2026-10-31, lead message after the fx-dpmi21
commit (found by the fx-dpmi21 Jazz Jackrabbit replay). Host evidence only;
the report with the exact commands is `build/codex/fx-cdslash-report.md`.

## Defect

On the kernel=unified guest, Jazz Jackrabbit's SETUP.EXE calls INT 21h/3Bh
with `C:\JAZZ\` just before it exits. The prompt then read `C:\JAZZ\>`, and
the shell's next `JAZZ.EXE` resolved through INT 21h/7160h to
`C:\JAZZ\JAZZ\JAZZ.EXE` (error 3, "Bad command or filename"). The FreeDOS
1.3 reference guest ran the same sequence correctly.

## Where the path goes

- 3Bh is K2043's `DosChangeDir` (`kernel/dosfns.c`): `truename` builds the
  name in the SDA's first name buffer, the IFS-owned drive is a network CDS,
  so the kernel asks the redirector (INT 2Fh/1105h, served by
  `dos_unified_ifs.c do_dir`) and on success copies that buffer into the
  CDS. K2043's `truename` deliberately keeps a trailing separator ("MS DOS
  preserves a trailing '\\'", `kernel/newstuff.c`), and the IFS accepted the
  directory, so the CDS became `C:\JAZZ\`.
- 47h (`DosGetCuDir`) and 60h go through `truename`, which drops the CDS's
  trailing separator before appending (`if (p[-1] == '\\') p--`): both
  already answered `JAZZ` and `C:\JAZZ\X` correctly.
- The VMM's LFN side did not: 7147h and every 71xxh name read the CDS
  as the walk base (`dos_unified_lfn.inc lfn_drive/lfn_path`);
  `path_normalize` (`src/kernel/fs/path.c`) appended to `/JAZZ/` and
  produced `/JAZZ//JAZZ.EXE`, and `lfn_resolve` treated the empty element
  as a second lookup of the same directory, which gave
  `C:\JAZZ\JAZZ\JAZZ.EXE`. FreeCOM's prompt and command search use those
  LFN calls. `cds_current` (the "current directory" refusal of RMDIR)
  compared `C:\JAZZ` with `C:\JAZZ\` and missed.

## Sources

- Microsoft, [MS-DOS 4.0 source](https://github.com/microsoft/MS-DOS/tree/main/v4.0/src/DOS)
  (MIT): `PATH.ASM $CHDIR` copies the translated WFP into the CDS
  (`FStrCpy`), for a network CDS after INT 2Fh/1105h; `MACRO2.ASM
  Canonicalize` copies one separator after a component and keeps it at the
  end of the string; `DIR2.ASM FINDPATH` rejects the empty element that
  follows ("NUL parse (two delims most likely)"), so a local
  `CHDIR "C:\DOS\"` fails with error 3 and the CDS is unchanged.
- [DOSBox-X `DOS_ChangeDir`](https://github.com/joncampbell123/dosbox-x/blob/master/src/dos/dos_files.cpp):
  path not found when the argument ends with a separator, except the root.
- FreeDOS K2043 (`third_party/freedos/unified/kernel-2043-sources.zip`):
  `truename` keeps the trailing separator; on its local FAT, `dos_cd`
  refuses it, which is why the reference guest's current directory stayed
  `C:\JAZZ`.
- Wine `krnl386.exe16` [`INT21_SetCurrentDirectory`](https://github.com/wine-mirror/wine/blob/master/dlls/krnl386.exe16/int21.c)
  (Windows semantics for 16-bit programs): `GetFullPathName` and
  `SetCurrentDirectory` accept `C:\JAZZ\` as `C:\JAZZ`.
- [RBIL INT 21h/3Bh](https://www.ctyme.com/intr/rb-2777.htm) is silent on
  trailing separators.

No Windows 98 machine was measured. MS-DOS (4.0 source), DOSBox-X and
FreeDOS's local path refuse the call; Win32 semantics accept it.

## Decision

The lead's instruction: normalize, dropping trailing separators except at
the root (the root stays `C:\`). For an IFS-owned drive the IFS now trims
the SDA name before it checks the directory, so the call succeeds and
K2043 copies `C:\JAZZ` into the CDS. Either answer leaves Jazz in
`C:\JAZZ`; the accepting one is the permissive superset (a program written
for MS-DOS never relies on the refusal) and matches the Windows semantics
above. The fork's own local FAT (an unowned floppy A:) keeps K2043's
refusal, as MS-DOS. Defensive fixes on the VMM side, so a CDS or name with
a trailing or doubled separator never yields a doubled element:
`path_normalize` ignores the working directory's trailing separators, and
`lfn_resolve` skips empty elements and never ends a non-root result with a
separator. 60h keeps its MS-DOS output (TRUENAME preserves a trailing
separator of its argument). MKDIR/RMDIR with a trailing separator are
unchanged.

## Evidence

H57 `cdslash` (production VM path, unified guest; `tests/host/dos/h57/cdslash.asm`):
`CD \SUB`, then the probe (3Bh `C:\SUB\`, 47h, 60h, 7160h, 7147h, a
relative open, 3Bh `C:\`, 713Bh `C:\SUB\\`, 3Bh `\SUB\\`, 3Bh `C:\SUB\` as
SETUP leaves it, and the C: CDS itself through the List of Lists), then the
relative `HELLO.COM` and `CD`. Before: `CDSLASH FAIL 4 got=C:\SUB\\HELLO.COM`,
"Bad command or filename", prompt `C:\SUB\>`. After: `CDSLASH PASS`,
`HELLO FROM SUB`, `CD` prints `C:\SUB`, prompt `C:\SUB>`. With only the
VMM separator fixes (CDS trim disabled) the probe stops at check B, the CDS
still holding `C:\SUB\`.
