# Quake pak open investigation (fx-quakepak)

Status: the dispatcher diagnostic gap is covered; the reported Quake startup
failure is **not yet reproduced or fixed conclusively**. Host evidence below
does not qualify a new hardware image.

## Primary sources and decisions

- id Software's [DOS file backend](https://github.com/id-Software/Quake/blob/master/WinQuake/sys_dos.c)
  (`Sys_FileOpenRead`) and [filesystem](https://github.com/id-Software/Quake/blob/master/WinQuake/common.c)
  (`COM_LoadPackFile`, `COM_AddGameDirectory`): a failed binary read-only open
  returns before the pack directory is loaded. The absent pack message is a
  useful failure frontier; it does not identify the failed DOS service.
- FreeDOS's pinned [K2043 pathname mapper](https://github.com/FDOS/kernel/blob/ke2043/kernel/newstuff.c),
  [dispatcher](https://github.com/FDOS/kernel/blob/ke2043/kernel/inthndlr.c), and
  [DOS file functions](https://github.com/FDOS/kernel/blob/ke2043/kernel/dosfns.c):
  `truename` already handles `/`, `.`, `..`, case conversion and the current
  directory. 3Dh takes DS:DX; 60h and 6Ch take DS:SI. The FAT32 build returns
  AX=7100h with carry set for unsupported 71xxh services. The checked fork
  sources preserve these paths, using `CDSREDIR` for local IFS transport.
  No speculative pathname conversion or LFN capability is added.
- Microsoft's [long filename API description](https://patents.google.com/patent/US6286013B1/en)
  specifies 71A0h probing, 716Ch open and fallback on AX=7100h. The caller
  presets carry because older DOS implementations can leave it unchanged.
  Returning unsupported is distinct from claiming LFN support and failing an
  existing file. This is Windows 9x/DOS behavior, not NTVDM.
- DJGPP's [_use_lfn documentation](https://www.delorie.com/djgpp/doc/libc/libc_843.html),
  maintained [_open source](https://github.com/chasonr/djgpp-lib/blob/master/src/libc/dos/io/_open.c),
  and [open source](https://github.com/chasonr/djgpp-lib/blob/master/src/libc/posix/fcntl/open.c)
  describe the LFN/SFN selection, transfer buffer and retry routes. These
  current sources are comparison material, not proof of the 1996 executable's
  exact libc version.
- The [DPMI 0.9 translation service](https://www.delorie.com/djgpp/doc/dpmi/api/310300.html)
  requires a selector:offset for the register record, but real paragraph
  addresses in that record's DS/ES/SS fields. Zero SS:SP selects a host stack.
  The independent probe is a 32-bit DPMI client with an initial 16-bit code
  descriptor; it uses 0300h and real paragraph addresses, without pretending
  to run Quake's full CRT.
- The owner's Windows 98 Resource Kit, chapter 29,
  `build/rskt/wrkc29_2.htm` (read-only in the primary checkout), describes the
  IFS Manager and redirector provider model. A file call can fail in the DOS
  dispatcher before an IFS request exists. The solution observes that return
  boundary; provider routing and memory limits retain their contracts.

The pinned QUAKE.EXE (404480 bytes,
SHA-256 `7cdb244122cc607cc6f162524bfcac60f6d11d8ca2ff07473d6cd962311161fb`)
was also inspected as optional local input. Its COFF open path is
`Sys_FileOpenRead` at 4519Ch → 4DFCCh/555DCh → 574F4h. The last routine
copies the pathname into the real-mode transfer buffer and submits AH=3Dh
through the 0300h wrapper at 4E810h. The wrapper fills flags and SS:SP from
the CRT's saved real-mode context. No LFN probe is present in that inspected
open path. Thus the directive's LFN hypothesis is covered by the regression,
but is not established as the original binary's failing route.

## Implementation

`dos_file_failure.inc`, included in the production VM file adapter, keeps at
most 16 pending file-call continuations per unified VM. It snapshots the DOS
function, pathname, PSP and origin before dispatch, and matches the returning
CS:IP and SS:SP. It observes V86 IRET, DPMI 0300h, reflected protected-mode
interrupts and 0302h calls into the DOS vector. The entry and return hooks do
not edit guest registers or buffers.

Errors that did not increment the IFS failure counter emit:

```text
[dosvm] dos-fail fn=716c name=./id1/pak0.pak dos=28928 bx=0000 origin=1 psp=... vm=... generation=...
```

The first eight failures are logged, then at most one per second per VM.
IFS errors retain their existing `ifs-fail` evidence. Path copies are bounded
to 127 bytes and the source segment, and control/non-ASCII bytes are replaced.
Handle-only operations use `name=-`; FCB names and their AL error convention
are handled separately. AH=36h uses its AX=FFFFh failure convention. Guest
storage for this observer is charged by the existing runtime allocation;
no commitment limit, public ABI, SDK header or panic path changes.

The guest CPU harness now traces INT 21h **and** INT 2Fh entry/return registers,
including translated calls. It decodes DS:SI correctly for 60h, 6Ch, 7160h,
716Ch and 71A9h, rather than printing the extended-open action in DX as a
pointer. `GUEST_FILE_FAILURE_TRACE=1` exposes diagnostic records without UART
timing emulation.

## Reproduction and verification

`tests/host/dos/h57/quakepak.asm` is independent of archives. It changes to
`C:\GAME\QUAKE`, probes LFN, tries 716Ch, falls back to 3D00h on
`./id1/pak0.pak`, checks the first four bytes, canonicalizes with 6000h,
opens/reads/closes through 6C00h, and checks a missing file. It reports the
first failing stage. Both the host-provided real-mode stack and a caller's
explicit SS:SP are exercised, as is an invalid 6Ch action rejected before
the IFS. `tests/host/dos/quakepak.py` compiles the production VM
runner and accepts `--fork-build DIR` only when every source/manifest/binary
hash matches this checkout. `--quake` uses existing size/SHA-pinned optional
media and attempts the real start separately. Fixture disks are removed.

The available older fork snapshot and its existing runner successfully
completed the independent probe: 3D00h returned handle 5, both reads returned
`PACK`, 6000h returned the expected absolute path, and 6C00h succeeded.
This is supplemental baseline evidence only: that snapshot's fork manifest
is `fa73722f558fa0564a96955f6a965835efe3330c3e0a1fc0edde5b09bd7eee76`,
whereas this worktree's is
`5abb767c632054b8417d98e45b4d4e8a54d5a58c0d5b41817342e564d27c9a03`.
It cannot qualify the changed VM adapter or the current fork.

The optional real QUAKE.EXE replay on that baseline stops at FLD1 (`D9 E8`)
at CS:EIP A7:52588h, before its pak open. The host CPU supports only x87
control/status instructions. No executable patch or invented FPU result was
used to pass that frontier.

On this sandbox the pinned Open Watcom `wmake` receives `Bad system call`
before compilation. H57 `--deice` and the current-fork probe are blocked.
LeakSanitizer cannot perform its ptrace-based shutdown check here; leak
detection was left enabled in scripts that enable it. The DOS VM/DPMI suite
and identity suite reach their normal PASS summaries, then exit non-zero at
LeakSanitizer shutdown. These are not green suite results.

Exact commands, exit statuses and the first failing assertions are in
`build/codex/fx-quakepak-report.md`. Remaining: run H57 and the independent
probe with a current matching fork outside these sandbox restrictions;
obtain the real failing DOS function/error using the new diagnostics, then
fix and requalify that specific compatibility defect. Quake startup remains
an acceptance item for the lead.
