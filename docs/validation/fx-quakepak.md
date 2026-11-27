# Quake pak open investigation (fx-quakepak)

Status, amendment 1: fixed a reproducible IFS defect that reported completed
reads without copying their bytes when the request deadline expired. Large
file/cache regressions are added below. Attribution of the reported Beta
failure remains open; this is not new image or hardware qualification.

The round 1 investigation and failure records below are retained as history.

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

## Amendment 1: high-offset reads (2026-10-30)

### Research and bounded implementation decision

The primary sources above were checked again. In id's `COM_LoadPackFile`,
the directory follows a header read and a seek; its byte count matters even
when the open succeeds. FreeDOS K2043 `rwblock` copies data before incrementing
the transferred count and file position; `DosRWSft` passes the redirector's
count through to the caller. Consequently, a successful count must describe
bytes actually delivered to guest memory. The existing DOS short-read
contract remains valid. Microsoft's Resource Kit `wrkc10_6.htm`, section
“VCACHE and CDFS Supplemental Cache”, and `wrkc29_2.htm`, “Redirectors and
Installable File System Manager”, were read in the primary checkout: they
support protected-mode file transfers and caching, not an address limit of
16 MiB for files. Linux's [FAT chain cache](https://raw.githubusercontent.com/torvalds/linux/master/fs/fat/cache.c)
is a comparison for positioning cost, not a Windows implementation.
The [DPMI 0300h register contract](https://www.delorie.com/djgpp/doc/dpmi/api/310300.html)
is exercised independently of the game's CRT. No NTVDM semantics are assumed.

The defect is in `dos_unified_ifs.c:do_rw`. After `vfs_read` returns `done`,
the former code called `vfs_request_check` before copying. If the clock had
reached the deadline, it omitted that copy but still added `done` to the
returned count. A final chunk therefore returned success with stale guest
bytes and no `ifs-fail`. A native wrapper that changes only the clock after
an actual read reproduces this for the 12-byte header and the last 1,216
bytes of the 21,696-byte directory. The file API regression fails on the
unmodified implementation at the byte comparison, despite its successful
count/position assertions.

Completed bytes are now copied before being counted, even if elapsed time
exhausted the request budget. The next iteration retains the original
deadline. A stopped/cancelled VM still receives no data or SFT write. A
partial read still reports its delivered prefix; zero-progress failures
retain their existing error path. No memory limit, cache size, wire format,
fork source, public ABI, failure-record observer or panic path changes.

### Source comparison with the passing image

`fx-acc-round1.md` identifies image `7c01ad46` as `c18eff9cb` plus a resource
refresh. The image prefix itself is not a Git revision. The following is
source comparison and targeted testing, not a measured image bisect:

| Change family | Finding |
| --- | --- |
| fx-dosc / close commits | Changes journal selection, dirty tracking and durability; high-offset read tests include private writes and three child PSP lifetimes. |
| fx-dosperf amendments 1–6 | Buffered journal snapshots, capacity wake/drain and cache update on successful writes; no change to `read_find`, its full `uint32_t` LBA/count, or base refill keying. The 16 MiB limit is resident cache capacity, not an address mask. |
| Amendment 5 specifically (`637660d28`) | Copies only the successfully written sector into its resident block; failed writes still invalidate. It did not introduce the VM block cache. |
| fx-d2adv (`20fc5448e`) | Changes guest buffer advance to linear addresses. The file position remains a 32-bit SFT field. |
| fx-d2adv2 (`a4409dd35`) | Makes earlier read progress a short success if a later chunk fails. The separate omitted-copy defect predates this change and is also visible in `c18eff9cb`. |
| fx-dosdrive | Changes CDS/DPB/control answers, not file length/position widths; real dispatcher open/seek/read tests cover both 3Dh and 6Ch. |
| fx-wgate | Changes mutation/storage budgets and failure classification; ordinary reads retain the 2 s deadline. The fix preserves it. |

Neither an open failure nor high-address cache aliasing occurs in the new
independent fixture. Since the omitted-copy defect also exists in the older
passing source, these tests do **not** establish which change made the actual
Beta execution fail. No speculative cache rewrite is included.

### Regression and cost coverage

`h57/pakread.asm` opens `./id1/pak0.pak` from `C:\QUAKE`, seeks to EOF,
rewinds, reads the 12-byte `PACK` header, seeks to 18,254,423 and compares
all 21,696 directory bytes with an independent position-based byte oracle.
Both 3D00h and 6C00h are exercised. Further reads straddle 16 MiB and 32 MiB
and check the last 8 KiB plus EOF of a 54 MiB + 123-byte file. Every position
byte contributes to the expected data, so a 16/32 MiB alias is detectable.
The first sequence runs alone; three separate DOS child processes then read
more than 256 distinct cache windows and write a private save before the
sequence runs again. These are synthetic game-like sessions, not original
game binaries. H57 runs it through the real fork/IFS, production VM cache
and journal, fragmented outer FAT32/VFS and the 512 MiB profile's 8 MiB cache.
Two clock-only cases expire after a completed header/directory chunk.
All INT 21h/2Fh register entry/returns are retained in the fixture logs.

Two further H57 cases use the exact 18,276,119-byte pak length, preceded by
an owned 34 MiB padding file. The pak directory is then near the physical
base end, independently of its logical file offset. Both ordinary and
late-directory reads pass the byte oracle before/after child sessions.
They measure 13,136 positioning links / 13,166 FAT decodes for a cold refill,
reproducing work beyond the reported 9,488 lookups without corrupt data.

`pakread.py --dpmi` runs the same fixture through the production VM/DPMI
0300h CPU harness, after its real-mode sequence and child sessions. Its
outer base transport is the existing host-file transport; the fragmented
outer FAT path is qualified separately by H57. `dosvm_quake_start_test.inc`
also checks full-width raw-sector keys, replacement over a 54 MiB cut base,
the final partial block, zero-filled tail and image/VM-generation isolation.

The slow 64 KiB refills are consistent with positioning in a fragmented
outer `UNIFIED.IMG`, not a search through 9,488 VM cache entries: there are
only 256 slots, with at most one refill per missed 128-sector block. A
backward seek outside the learned leading contiguous run walks from the
start of the file, one FAT decode/cache lookup per link. A 54.6 MB base on
4 KiB clusters permits roughly 14,000 such links, plus at most 31 data-run
look-ahead decodes for a 64 KiB read across fragmented clusters. H57 counts
the outer links/decodes per refill and asserts <=16,384 positioning links
and <=16,416 FAT decodes for its <=64 MiB fixture. This bounds work, not
QEMU/T23 elapsed time; the observed 690–805 ms needs lead remeasurement.

Exact commands, counter results, negative controls and environmental
failures are in `build/codex/fx-quakepak2-report.md`. Full H57 cannot build
Open Watcom inside this sandbox; hash-matching existing fork artifacts give
supplemental coverage only. Leak detection remains enabled wherever the
repository enables it; a LeakSanitizer shutdown failure is not a green run.
