# CiukiDOS fork: INIT code reaching resident data (CP850 requalification)

Date: 2026-11-15. Scope: the H57 fork qualification
(`tests/host/dos/run_unified_file.sh`) failed only in its new `cp850` group
after fx-doscp850 and fx-rfix-dos, so the canonical image build refused
the fork ("fork qualification does not match the tracked fork").

## Symptom and root cause

The Italian boot (`--italian`) stopped before the shell: the VMM refused the
DFV2 final bind with `unified_activation_refused reason=cp850_tables`
(`src/kernel/vm/dos_unified.c`, `nls_tables()`). The probe never ran, so the
e9 tail was empty. A one-off host trace of the refused snapshot showed the
uppercase table intact and exactly two collating bytes wrong:
`nlsCollHardcoded[58h..59h] = 52h 03h`, i.e. the word 0352h = 850.

`ciuki_nls()` in `kernel/ciukinit.c` (INIT segment) set the system code page
with `nlsInfo.sysCodePage = 850`. `hdr/nls.h` declares `nlsInfo` near
(`extern struct nlsInfoBlock ASM nlsInfo;`), so Open Watcom emitted a
DS-relative store (`mov word ptr _nlsInfo+0x4,0x0352`, ciukinit.obj 00F4).
FreeDOS compiles INIT modules with `-ntINIT_TEXT -gTGROUP -ndI`
(`kernel/makefile` INITCFLAGS): their DS is the INIT data group, not the
resident DGROUP. The store landed inside the resident collating table, and
`nlsInfo.sysCodePage` itself stayed 437 (INT 21h/6601h would have returned
DX=437). The VMM check did its job: it refused a kernel whose snapshotted
CP850 tables differ from the pinned ones.

The same defect class exists once more in the fork: `kernel/config.c`
(patch 0002) declares `extern UBYTE ASM CiukiRealMode;` (resident, defined
in `kernel/ciuki.c`) and `DoConfig()` reads it with a DS-relative
`cmp byte ptr _CiukiRealMode,0xc7` (config.obj 048D). That read selects the
physical-boot CONFIG.SYS path; it read an unrelated INIT byte instead of the
cookie set by `kernel.asm`.

Upstream K2043 has no such access: an audit of every INIT C module of the
pristine (patch-0001) build finds none (see below).

## Second defect, masked by the first: probe termination

With the kernel fixed the probe passed every step (`H57 cp850 PASS`) but
the run hit the 400 000 000-instruction cap (`stop=-1 failure=instruction`).
`cp850.asm` is the SHELL and ended with INT 21h/4C00h; FreeDOS then returns
to its missing-command-interpreter prompt and waits on the console. Every
other H57 probe (`lfn.asm`, `h57.asm`, `deice.asm`, ...) ends the run on the
harness stop port (`out 0eah, al`, 0 = pass, 1 = fail), and
`cp850_regression()` requires `stop=0`. The probe now does the same and,
on failure, prints the source line of the failed EXPECT. No expectation
of the probe changed.

## Sources

- FreeDOS kernel K2043 (pinned archive, also
  <https://github.com/FDOS/kernel/tree/ke2043>): `hdr/portab.h`
  ("variables that can be near or far: redefined in init-dat.h"),
  `kernel/init-dat.h` (`DOSFAR` is `FAR` for Watcom INIT modules),
  `kernel/makefile` (INITCFLAGS `-ndI`, INITPATCH), `kernel/init-mod.h`
  (resident variables used by INIT code are declared `DOSFAR`, e.g.
  `HaltCpuWhileIdle`, `nlsCountryInfoHardcoded`), `kernel/config.c`
  (`HaltCpuWhileIdle = 0` through a segment fixup; `nlsPackageHardcoded.cp`
  set by COUNTRY=), `kernel/dyninit.c` (DGROUP addressed through LoL's
  segment), `kernel/nls.c` `DosGetCodepage()` (`*sysCP = nlsInfo.sysCodePage`).
- Open Watcom 1.9 C/C++ User's Guide, `-nd=<name>` (data segment/group name)
  and `-nt=<name>` (code segment name):
  <https://open-watcom.github.io/open-watcom-1.9/cguide.html>.
- Ralf Brown's Interrupt List, INT 21h AX=6601h "Get global code page
  table": BX = active code page, DX = system code page
  (<https://www.ctyme.com/intr/int-21.htm>). MS-DOS takes the system code
  page from `COUNTRY=ccc,ppp`; Microsoft COUNTRY.TXT (KB Q117850,
  <https://jeffpar.github.io/kbarchive/kb/117/Q117850/>) lists Italy 039 with
  OEM 850, as fx-rfix-dos already recorded. The probe's 6601h expectation
  (BX = DX = 850) therefore matches DOS documentation and is unchanged.

## Decisions

1. Follow the upstream discipline instead of a local workaround: resident
   symbols used from INIT code are `DOSFAR`. Patch 0002 now changes
   `hdr/nls.h` (`extern struct nlsInfoBlock DOSFAR ASM nlsInfo;`, the same
   form as `nlsPackageHardcoded` on the next line) and `kernel/config.c`
   (`extern UBYTE DOSFAR ASM CiukiRealMode;`, the form upstream uses for
   `HaltCpuWhileIdle`). In resident modules `DOSFAR` is empty
   (`hdr/portab.h`), so resident code generation is unchanged.
2. `ciukinit.c` writes `sysCodePage` through `DOSDATA(&nlsInfo)` (LoL's
   segment), like its other resident NLS writes.
3. The probe's DOS expectations and the VMM's CP850 snapshot check stay as
   they are; only the probe's run termination changes (above).
4. Class guard at build time: `scripts/unified_fork.py` `init_data_audit()`
   disassembles every INIT C module of each fork build (makefile rules with
   `$(CC) $(INITCFLAGS)`) with the pinned `wdis` and refuses the build if an
   instruction in a `*_TEXT` segment addresses a resident DGROUP symbol (from
   the build's own `kernel.map`) through DS (no segment override or `ds:`).
   `offset`/`seg` immediates and calls are not memory operands and are
   allowed. On the old fork build it reports exactly the two accesses above;
   on the pristine patch-0001 build it reports none. The build record gains
   `init_data_audit` (the audited module list).

Patch 0002 was edited by hand in its existing zero-context style (one new
`hdr/nls.h` hunk, the config.c hunk extended); `fork.json` and the licence
ledger carry the new hashes (`apply_patch()` verifies the postimages).

## Results

See `build/codex/fx-cp850init-report.md` for exact host results. QEMU and
hardware evidence remain with the lead.
