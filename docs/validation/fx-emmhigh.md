# EMMXXXX0 device loaded high with DEVICEHIGH (fx-emmhigh)

Directive: [`docs/directives/fx-emmhigh.md`](../directives/fx-emmhigh.md).
Host replay on the production VM code (libx86emu), not QEMU or hardware
evidence. Figures are hexadecimal paragraphs unless stated otherwise.
Method as in [fx-dosmem.md](fx-dosmem.md): `tests/host/dos/run_dos_memory.sh`,
`PROMPT_FLOOR` 8E80h and the Wolfenstein 3-D 1.4 margin, all unchanged.

## Result

| | fx-dosmem (before) | After |
| --- | --- | --- |
| Generated `FDCONFIG.SYS` drivers | `DEVICE=C:\CIUKIEMM.SYS`, `DEVICE=C:\CIUKIDF.SYS` | `DEVICE=C:\CIUKIDF.SYS`, `DEVICEHIGH=C:\CIUKIEMM.SYS` |
| `EMMXXXX0` header | conventional (`D` sub-block in the low `SD`) | **C902:0000** (`D` sub-block in the `SD` block at C900h) |
| Low `SD` block | 34Dh | **346h** (−7h) |
| `SD` block at C900h (UMB) | 65h (`E` DPB bank) | 6Ch (`D` EMMXXXX0 7h + `E` bank 65h) |
| UMB free after boot | 1420h | 1419h |
| DOSREADY largest block at boot | 8E97h | 8E9Eh |
| Block a program gets at the prompt | ~8ED4h (585024 B) | **~8EDBh (585136 B)**, +7h (112 B) |
| `PROMPT_FLOOR` 8E80h | passes, +54h | passes, +5Bh |
| Wolfenstein 3-D margin (min. block 80BDh) | 57712 B | **57824 B** |
| Without DOS=UMB (`DOS=LOW`, same lines) | — | "UMBs unavailable!", header at 0314:0000 (low), bind and EMS open as before |

`CIUKIEMM.SYS` is byte-identical (only its comment changed); the fork kernel
and `CIUKIDF.SYS` are unchanged. EMS users still find `EMMXXXX0` by both
LIM EMS 4.0 Appendix B tests, and Wolfenstein 3-D's page manager still holds
EMS (2656 KiB) through the "open handle" test.

## Research

- **MS-DOS `DEVICEHIGH`.** Microsoft's `devicehigh` reference
  ([learn.microsoft.com bb491043](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-xp/bb491043(v=technet.10));
  the Config.nt page of the NT MS-DOS subsystem, which documents the
  MS-DOS 5/6 command unchanged):
  - "To use devicehigh, you must also include dos=umb ... If you do not
    specify dos=umb, all device drivers are loaded into conventional memory,
    as if you had used the device command";
  - "Device must appear before any devicehigh command" (the UMB provider,
    Himem.sys/EMM386, is loaded first);
  - "If there is not enough upper memory area available ..., [it] loads it
    into conventional memory (that is, as if you used device)".
- **Windows 98.** Resource Kit chapter 26, "Optimizing Conventional Memory"
  (`build/rskt/wrkc26_8.htm`, read locally): "In Config.sys, load himem and
  emm386 ... and load any required real-mode drivers and applications using
  devicehigh or loadhigh statements."
- **FreeDOS.** [`kernel/config.c`](https://github.com/FDOS/kernel/blob/ke2043/kernel/config.c)
  (K2043, identical in [master](https://github.com/FDOS/kernel/blob/master/kernel/config.c)):
  - `Dosmem()` (pass 1, `DOS=`) only records the request:
    `UmbState = UMBwanted ? 2 : 0` ("1 is sure, 2 maybe");
  - `umb_init()` (query XMS UMBs, link MCB at the top of conventional memory,
    first UMB becomes `umb_start`/`UMB_top`) is called only at the end of
    `LoadDevice()`: `/* might have been the UMB driver or DOS=UMB */ if
    (UmbState == 2) umb_init();`; the call in `PreConfig2()` is commented out;
  - `DeviceHigh()` loads into the UMB only when `UmbState == 1`
    (`LoadDevice(pLine, MK_FP(umb_start + UMB_top, 0), TRUE)`; on
    `DE_NOMEM` "Not enough free memory in UMBs: loading low"); otherwise it
    prints "UMBs unavailable!" and loads low;
  - `LoadDevice(.., mode TRUE)` loads at `umb_base_seg` and `init_device()`
    ([`main.c`](https://github.com/FDOS/kernel/blob/ke2043/kernel/main.c))
    records the driver as a `D` sub-block with `KernelAllocPara(.., 'D', name,
    mode)`, i.e. an `SD` block in the UMB arena; the header is linked right
    after NUL (`dhp->dh_next = LoL->nul_dev.dh_next; LoL->nul_dev.dh_next =
    dhp`).
  - FreeDOS [config.txt](https://www-ftp.lip6.fr/pub/freedos/files/fdupdate/wip/kernel/kernel/config.txt):
    DEVICEHIGH "attempts to load the device driver into high memory first"
    and otherwise "should load it in conventional memory"; a high memory
    manager must be loaded "prior" with `device=`.
- **Device chain.** RBIL INT 21h/52h
  ([mirror](https://mirror.cs.msu.ru/oldlinux.org/Linux.old/docs/interrupts/int-html/rb-2983.htm)):
  List of Lists offset 22h is the "actual NUL device driver header (not a
  pointer!)" (table 01627); every device header starts with a DWORD "pointer
  to next driver, offset=FFFFh if last driver" (table 01646), a far pointer,
  so a header can be anywhere below 1 MiB. Table 01633: in an `SD` block the
  sub-segment control blocks are typed `D` (device driver), `E` (device
  driver appendage), etc., with start paragraph and size; the `SD` block
  itself is an ordinary arena block and FreeDOS places one in the UMBs.

## Cause: why a plain `DEVICEHIGH` line loaded low

First experiment: `EMS_DEVICE_LINE` changed to `DEVICEHIGH=C:\CIUKIEMM.SYS`
with the order unchanged (it was the first driver line). The boot screen
showed `UMBs unavailable!`, the low `SD` stayed 34Dh, the prompt block
8ED4h. In the CiukiDOS box the XMS/UMB provider is the VMM itself
(`dosvm_xms.c`, `dosvm_umb.c`), present before CONFIG.SYS, but FreeDOS 2043
resolves `DOS=UMB` only after a `DEVICE=`/`DEVICEHIGH=` line has loaded a
driver. Before fx-emmhigh the first such line was `DEVICE=C:\CIUKIEMM.SYS`;
the arena was linked after it, in time for `LH SHARE` and the fx-dosmem
DPB bank, but never for that line.

Fix placement: the configuration, not the fork kernel. MS-DOS and FreeDOS
both document that `DEVICE=` lines (the UMB provider) precede `DEVICEHIGH`.
The fork profile already has a driver that must load low,
`CIUKIDF.SYS` (its driver extent, call record and stack are checked
conventional by the registration). Loading it first links the arena, so
`DEVICEHIGH=C:\CIUKIEMM.SYS` lands in the UMB with no kernel change. The
alternative was to call `umb_init()` from `DeviceHigh()` when `UmbState == 2`.
It would change `config.c` and patch 0002, the fork identity, hashes and
qualification, and would diverge from upstream FreeDOS, which has not made
that change. It is not needed for the fixed profile and is not done.
`test_dos_box_memory.py` pins the order (`DEVICE=` before `DEVICEHIGH=`),
and DOSMEM checks that the header is in the arena and that the boot prints
no "UMBs unavailable!".

Fallback: with `DOS=LOW` (no DOS=UMB) the same lines print `UMBs
unavailable!` and load `CIUKIEMM.SYS` low, which is FreeDOS `DEVICEHIGH`
behaviour and the documented MS-DOS one. DOSMEM boots this profile
(`unified-noumb`): header at 0314:0000, final bind holds (`H61 IFS boot
bound=1`), the device opens.

## Contract amendment and VMM change

[`unified-dos-contract.md`](../design/unified-dos-contract.md), new
paragraph after the fx-dosmem measurement:

- a device header may live in the VM's published UMB arena when `DEVICEHIGH`
  loaded it;
- kernel text and data, SDA, SFT, CDS, the NUL header and `CIUKIDF$` stay
  conventional;
- the final bind accepts a header in conventional memory or inside
  `[upper_first, upper_end)` and refuses any other header above
  conventional memory.

`src/kernel/vm/dos_unified.c` `final_bind`: the device-chain walk reads each
18-byte header through `prd()` (conventional, or entirely inside the
published upper window with no offset wrap, and readable) instead of `rd()`
(conventional only). The NUL header is still required at LoL+22h inside
kernel data, `CIUKIDF$` must still be the registered conventional driver
(any other `CIUKIDF$` header refuses the chain), and the DPB-bank/device
disjointness check is unchanged. The DFV2 lifecycle events (`arena`,
`read_psp`) read no device header and are unchanged; the IFS 716Ch device
open (`lfn_device_open`) walks the chain through the generic guest reader,
which already follows far pointers into the UMBs.

New H56 section `H56-02c device headers` (12 placements): conventional and
published-UMB headers bind (including the last complete header before
E0000h); a UMB header without a published window, one byte past the window,
below C9000h, in video RAM, in the D000h EMS frame (window ending D0000h),
in ROM, in the HMA, and a second `CIUKIDF$` header in the UMB are refused
with error 87 and only the call record written.

## Measurement

`run_dos_memory.sh`, DOSMEM probe extended with an `EMMHDR` record: the
`EMMXXXX0` header found by walking the device chain from List of Lists+22h
(FFFF:FFFF when absent).

| Item | Before | After |
| --- | --- | --- |
| MCB chain, low | `SD` 02A3h 34Dh, `SC` 05F1h A64h | `SD` 02A3h 346h, `SC` 05EAh A64h |
| MCB chain, upper | `SD` C900h 65h, SHARE C96Fh 235h | `SD` C900h 6Ch, SHARE C976h 235h |
| `EMMXXXX0` header | low (not recorded before) | C902:0000 |
| Free low + upper / upper | A280h / 1420h | A27Bh / 1419h |
| Prompt block / Wolf3D margin | 8ED4h / 57712 B | 8EDBh / 57824 B |
| PIF 160 KB profile, prompt block | 16D4h | 16DBh |
| Pristine FreeDOS 1.3 reference | no device | no device (`EMMHDR` FFFF:FFFF) |

## Tests

All runs use `nice -n 19` with the suites' own sanitizer settings, in one
sequential chain on the final sources (fork kernel and `CIUKIDF.SYS`
unchanged; H57 requalified them):

| Test | Result |
| --- | --- |
| `run_unified_file.sh --deice` (H57) | PASS, 17 groups (incl. pakread, quakeopen, De-ICE regression and originals), 16 CPU boots; installed CONFIG checked with `DEVICE=C:\CIUKIDF.SYS`, `DEVICEHIGH=C:\CIUKIEMM.SYS` |
| `run_unified_binding.sh` (H56) | PASS, native 432 checks (H56-02c: 12 device-header placements), 24 CPU boots |
| `run_dos_memory.sh` | PASS, prompt ~8EDBh, Wolf3D margin 57824 B, header C902:0000, DOS=LOW fallback 0314:0000 |
| `run_file_api.sh` | PASS, 7 groups |
| `run_persistent_saves.sh` | PASS, 58 cases |
| `unittest discover -s tests/host/dos` | OK, 98 tests (4 permanent skips) |
| `scripts/test/host_kernel_tests.sh --dosvm` | PASS, 20 groups |
| `run_dos_extenders.sh` | PASS: DOS/4GW client, Warcraft II and Duke Nukem 3D startup, with and without the EMMXXXX0 device |
| `tests/host/dos/quakepak.py` | PASS, host-stack and client-stack pak opens |
| `tests/host/desktop/test_dosbox_properties.py` | OK, 5 tests |
