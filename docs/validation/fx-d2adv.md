# Descent II installer: file buffers across a segment boundary

## Research and implementation decision

The H57 host replay reaches the original installer’s `controls` directory
creation, opens lowercase `descent2.adv`, creates `controls\descent2.adv`,
then calls INT 21h/AH=3Fh with BX=0005, CX=1000h, DS:DX=2352:FC98.
The native IFS rejects `want > 65536 - offset` and returns CF=1, AX=0057h
(invalid parameter). The requested buffer crosses offset FFFFh; the file is
1,267 bytes. This is a buffer-address defect, before any file data is read.

Primary sources consulted before changing production code:

- [RBIL AH=3Fh](https://fd.lod.bz/rbil/interrup/dos_kernel/213f.html):
  a successful read returns its actual byte count and advances the position;
  a read at EOF returns zero. It imposes no offset-boundary restriction.
- [RBIL AH=42h](https://fd.lod.bz/rbil/interrup/dos_kernel/2142.html):
  seeking returns the new position; seeking beyond EOF alone does not grow
  a file. This is distinct from validating the caller’s memory buffer.
- [RBIL INT 2Fh/1108h](https://fd.lod.bz/rbil/interrup/network/2f1108.html)
  and [1109h](https://fd.lod.bz/rbil/interrup/network/2f1109.html): the SDA
  DTA supplies the caller’s transfer buffer; CX returns the transferred count.
- FreeDOS K2043 [dosfns.c](https://raw.githubusercontent.com/FDOS/kernel/ke2043/kernel/dosfns.c),
  `DosRWSft`: forwards the caller’s buffer through the SDA DTA for redirector
  transfers. The repository’s pinned fork retains that behavior.
- FreeDOS K2043 [fatfs.c](https://raw.githubusercontent.com/FDOS/kernel/ke2043/kernel/fatfs.c),
  `rwblock`: normalizes the buffer with `adjust_far()` before transfer and
  after each chunk. The repository’s patched source retains those operations.
  Its [memmgr.c](https://raw.githubusercontent.com/FDOS/kernel/ke2043/kernel/memmgr.c)
  implements that normalization. This establishes linear advancement, rather
  than wrapping into the beginning of the original segment.
- Windows 98 Resource Kit, local read-only `wrkc29_2.htm`, “Redirectors and
  Installable File System Manager”: IFS Manager controls file transfers for
  local and remote providers. The redirector call convention used by the
  CiukiDOS local IFS does not make C: a network drive. This is Windows 98 DOS
  session compatibility, not NTVDM.

Decision: normalize the transfer to a linear guest address in `do_rw()` and
advance that address for every native chunk. Retain the full-range guest
memory permission check, including its direction. Other fixed DOS records
retain their own segmented bounds. Cover reads and writes, including
crossing the boundary between native chunks, short reads, EOF and invalid
memory. No fork, ABI, public SDK or panic-path change is needed.

## Reproduction and corrected result

The optional replay boots the hash-checked CiukiDOS fork and production DFV2
adapter on libx86emu, with C: on the live IFS/FAT/VFS and protected D: holding
only the size/SHA-pinned media. It selects C:, clears the editable default
`GAMES\D2DEMO` suffix, enters `GAME\DESCENT2`, confirms directory creation
and starts installation. The drive prefix is fixed by the installer.

| Caller operation | Before | After |
| --- | --- | --- |
| Create `controls` | Success | Success |
| Open lowercase `descent2.adv` | Handle 5 | Handle 5 |
| Create `controls\descent2.adv` | Handle 6 | Handle 6 |
| AH=3Fh, CX=1000h, DS:DX=2352:FC98 | CF=1, AX=0057h | CF=0, AX=04F3h (1,267 bytes) |
| AH=40h, CX=04F3h, same buffer | Not reached | CF=0, AX=04F3h |
| Next AH=3Fh at EOF | Not reached | CF=0, AX=0000h |
| Bind the game and setup executables | Not reached | Both created; success prompt |

The successful read’s bytes and the native copied control file both hash to
`875e49551752b2f8eb4b260cd714a4f44410dee16dac88421e231ff4a8dc5b43`.
The control file’s trailing Ctrl-Z is retained. AH=43h and AH=57h metadata
queries also succeed; no change to metadata, aliases, drive queries, or seek
semantics is needed. Reads and writes share the faulty buffer code, so both
are corrected. Multi-chunk transfers also needed linear advancement: merely
removing the initial rejection would wrap later chunks into the original
segment’s low offsets.

Native VFS readback after the installer’s success prompt:

| File under `C:\GAME\DESCENT2` | Bytes | SHA-256 |
| --- | ---: | --- |
| `CONTROLS\DESCENT2.ADV` | 1267 | `875e49551752b2f8eb4b260cd714a4f44410dee16dac88421e231ff4a8dc5b43` |
| `D2DEMO.EXE` | 1297237 | `d5e495dccc0317317cbc7f722575a08c991f81c499171d37b9657387c064128f` |
| `SETUP.EXE` | 378789 | `c00a4b17b3e3bea1a0f8622962400da5ae9f0a1a8fb4633bd7350f5dc10f5d2c` |

The original installer executes 957,663,386 instructions, with zero CPU
faults and zero guest INT 13h calls after IFS activation. It is deliberately
stopped at “Installation successful. Press any key to enter setup utility.”
SETUP and the game are not executed by this test. Destroy releases every
retained IFS object and unmounts the views.

## Regression coverage and qualification limits

H57 always runs the independent assembly sequence in `h57/descent2.asm`.
It creates synthetic data, opens its name in lowercase, copies 1,267 bytes
with the same DS:FC98/CX=1000h read, checks EOF and a negative end-relative
seek, then compares every byte of a 9,000-byte transfer across multiple
native chunks. It also checks that an invalid memory range fails with 87
without changing position. The standalone native file API suite covers the
same read/write class, checks sentinels for segment wrap and short-read
bounds, and rejects invalid ranges in both directions without changing
file position or size.

Run the full qualification and optional original media with:

```sh
nice -n 19 bash tests/host/dos/run_unified_file.sh --deice --descent2
```

Original media are optional and never downloaded implicitly. Trace logs in
ignored scratch contain all software INT 21h/2Fh register entries/returns,
returned read bytes, path arguments, keyboard input and screen contents.
Repeated `--inspect` arguments inspect multiple native output files.
`--stop-screen` ends a replay only after the supplied input is exhausted and
its explicit terminal screen appears. Pending interrupts are marked stopped.

Fresh H57 qualification cannot execute Open Watcom in this sandbox: `wmake`
terminates with “Bad system call” before guest execution. Supplemental replay
uses the existing fork-a build from `wt/integ11b`, checking every source,
manifest, patch and kernel/driver binary hash before compiling the native
adapter from this worktree. The kernel SHA-256 is
`6b34ae04871873920b995d38da449bdbc691e2fa3e428247a6524ea1e63cbf22`.
It neither writes nor substitutes `fork-qualified.json`.

The independent guest sequence and the original installer reach their
semantic PASS assertions. Their sanitized processes exit 1 because default
LeakSanitizer cannot scan under this sandbox’s ptrace restrictions; leak
detection is not disabled. The file API suite, whose existing script already
disables leak scanning, passes including the new regression and i686 compile
checks. Exact remaining suite outcomes, nonzero exits and first failures are
recorded in `build/codex/fx-d2adv-report.md`. The lead still needs fresh H57
qualification in an environment that supports the pinned tools and sanitizer.
No QEMU, hardware run, image build, ABI/SDK change, vendored code, diary edit,
Git staging or commit is part of this work.
