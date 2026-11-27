# DPMI file calls on the host real-mode stack (fx-quakeopen)

## Sources and implementation decision

The [DPMI translation service](https://www.delorie.com/djgpp/doc/dpmi/api/310300.html)
uses real paragraph addresses for the supplied segment registers. Zero SS:SP
requests the host's stack. The structure's FLAGS form the IRET image; execution
starts with IF and TF clear. The [stack requirements](https://www.delorie.com/djgpp/doc/dpmi/ch4.3.html)
specify at least 200h locked bytes for real-mode calls and reflection.
[0301h](https://www.delorie.com/djgpp/doc/dpmi/api/310301.html) uses RETF;
[0302h](https://www.delorie.com/djgpp/doc/dpmi/api/310302.html) uses IRET.
[Default reflection](https://www.delorie.com/djgpp/doc/dpmi/ch4.4.html)
preserves general registers, leaves segment registers undefined and supplies
the real-mode stack. Pointer-bearing calls need explicit translation.

The pinned [FreeDOS K2043 package](https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/repositories/1.3/base/kernel.zip)
and the local source archive/strict fork patch in
`third_party/freedos/unified/` are the source authority (coordinates and pins
in `docs/design/unified-dos-contract.md`). `entry.asm` builds the INT21 iregs
on the incoming stack, then switches to DGROUP for file dispatch.
`int2f.asm` returns AX=1, CF=1 for unhandled 11xx calls. The fork driver's
direct refusal writes 1Fh; local refusal chains to that unhandled path.

The VM's DPMI stack occupies C6000h–C7FFFh, already writable private RAM,
with 200h bytes reserved per nested call. DFV2's direct-frame reader accepted
only conventional RAM. Thus an ordinary 4400h direct hook can refuse the
incoming iregs before the backend sees the request. The driver's serial has
already advanced, so the next local open is refused for its serial and
chains to the fork's unhandled 11xx error. Absolute path spelling and the
child PSP do not explain that sequence.

The correction admits direct caller frames in the host stack span supplied
by the production VM adapter, and in its existing UMB process span. It
retains checked writable memory, segment bounds, exact frame/register
agreement, driver gate authentication and serial checking. Registration,
kernel data/text, local redirector frames and bind validation retain their
existing conventional-memory restrictions. No stack relocation, memory-limit
increase, pathname special case or fork-source change is required.

The owner's Windows 98 Resource Kit, chapter 28 `wrkc28_5.htm` and chapter 29
`wrkc29_2.htm`, read from the primary checkout's `build/rskt/`, describe
protected-mode filesystem arbitration for DOS and Windows applications.
This remains the existing V86/DPMI/IFS design, without NTVDM assumptions.

## Reproduction and verification

The production VM probe `tests/host/dos/quakeopen.py` boots the normal
unified DOS Box configuration, including DOSREADY, with the source/hash-checked
existing integration fork. Its independent 18,276,119-byte pak fixture carries
the real shareware directory offset (18,254,423) and length (21,696). No game
payload is used. All fixture disks are removed after each matrix.

Relinking the DFV2 adapter from directive base `04dbc9433` reproduces
4400h errors 1Fh on handles 0, 1 and 2, then 3D00h error 1 on
`c:/game/quake/id1/pak0.pak`. The exact sources are
`dos_unified.c:420` (direct frame refusal) and `:408` (the next serial
refusal) in that revision, then fork `ciukidf.asm:273` (1Fh),
`:347` (local chain), and pinned K2043 `kernel/int2f.asm:97` (AX=1).
The corrected adapter checks these frames at `dos_unified.c:432`.

| Probe | Previous adapter | Corrected adapter |
| --- | --- | --- |
| V86 and explicit client stack | Complete | Complete |
| Host stack, IOCTL alone | Error 1Fh | Complete |
| Host stack, IOCTL then absolute open | Error 1Fh then 1 | Complete, directory bytes verified |
| Relative path; absolute uppercase; forward slashes; lowercase path; lowercase drive (each without preceding IOCTL) | All complete | All complete |
| 0301h, 0302h, default IOCTL reflection | Error 1Fh | All complete |
| Nested EXEC (PSPs 11A3h and 129Fh in this fixture) | Error 1Fh in child | Complete |

All 14 expected negative-control outcomes and all 14 corrected functional
outcomes were observed. The complete 4400h–4407h regular-file register/CF
records match V86 through the client stack, host stack, 0301h, 0302h and
nested EXEC. The full probes also exercise 3Ch, 3Eh, 3Fh, 40h, 42h,
4300h/4301h, 47h, 4Eh/4Fh, 56h, 5700h/5701h, 5Bh, 6Ch and INT 2Fh/1220h
success/error returns. Default reflection tests only handle-based calls:
its segment registers are undefined by DPMI.

The native DFV2 matrix has 326 checks: the previous adapter fails 34 new
assertions; the corrected adapter completes with zero failures. It covers
all 16 host stack levels, a UMB caller, the following local open, frame
mismatch, range/segment bounds and writable permission. The live probe's
lowest host SP was 1FDAh (38 bytes below 2000h), within the existing 200h
per-call reservation. No memory reservation was increased.

The fork input suite passes all 10 tests. The file API and continuation,
saves, DOS identity (860 checks), and DOS VM/DPMI (64,752,600 checks)
reach their functional completion markers. Sanitized processes then exit
nonzero because LeakSanitizer cannot perform its shutdown check under this
sandbox's ptrace restriction. Leak detection remains enabled for the new
probes; the file API binaries were also explicitly rerun with it enabled.
These are functional results, not green sanitized suite exits.

Fresh H57 `--deice` qualification is blocked before tests by the pinned
Open Watcom `wmake` receiving `Bad system call`. No fork source changed;
the supplemental matching-binary replay does not publish qualification.
The lead must rerun H57 in a suitable environment and replay real Quake on
QEMU. No QEMU, systemd scope, OS image build, Git staging/commit or diary
edit was performed here. Exact commands, the complete call audit and all
remaining items are in `build/codex/fx-quakeopen-report.md`.
