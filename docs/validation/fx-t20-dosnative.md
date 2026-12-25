# fx-t20-dosnative: SuperSavage full-screen admission

Research checked 2026-11-04 (workstation `date -Is` before writing).
Scope: item 2 of `docs/directives/fx-t23-img20.md`, read in full (17 lines;
no amendments or lead notes in the supplied file). Host evidence only.

## Primary sources and implementation decision

- [X.Org Savage manual, UseBIOS](https://xorg.freedesktop.org/archive/X11R7.5/doc/man/man4/savage.4.html):
  firmware knows the mobile panels' unusual timing requirements; BIOS mode
  setting is the default. The retained [2.3.9 source release](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2)
  was checked locally after the archive URL failed to fetch. In
  `savage_driver.c`, `SavageGetPanelInfo` (975–1075) interprets CR6B as
  CRT=01h, LCD=02h, TV=04h, CRT2=20h, DUO=80h. `SavageWriteMode`
  (2490 onward) calls `SavageSetVESAMode`; the non-BIOS branch preserves
  expansion bytes rather than deriving a SuperSavage panel mode recipe.
  The [upstream source](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_driver.c)
  was also checked online.
- S3 [Savage4 RE046-B](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf),
  printed pp. 55–68, 89–92: panel compensation and panel timing are separate
  from VGA CRTC timing; CR66.1 is software reset. CR6B is a BIOS flag, not a
  routing control to rewrite to 01h. This manual describes Savage4, not the
  SuperSavage mobile IGA/clock/routing sequence. It does not qualify use of
  the desktop's compensation bytes with a new VGA or packed raster.
- [Linux savagefb](https://raw.githubusercontent.com/torvalds/linux/master/drivers/video/fbdev/savage/savagefb_driver.c),
  `savage_get_default_par` / `savage_set_default_par` / `savagefb_set_par_int`:
  the panel-expansion save/restore branch is conditional on `S3_SAVAGE_MX`.
  It is not evidence of a complete SuperSavage native LCD recipe.
- The owner's S3/IBM `Driver/D/A0400/SSAV1014.INF` identifies
  5333:8c2e / subsystem 01fc:1014 and driver 6.13.10.1290. Local read-only
  disassembly of its `S3SSAVM.SYS` finds mode set AX=4F02 at VA 11d34,
  the call at 11d8b to wrapper 10984, and the wrapper's call at 109c2 to
  the `VideoPortInt10` import (IAT VA 265b0). Its alternate path at 1b336
  does not implement 4F02 (only the 4F14 extension dispatches there).
  [Microsoft documents VideoPortInt10](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/video/nf-video-videoportint10)
  as execution of adapter BIOS code. This is an NT miniport observation,
  **not** an inference about Windows 95/98 DOS VM architecture. No vendor
  binary, source or private media is copied into tracked files.
- The local Windows 98 Resource Kit, chapter 25 (`wrkc25_1.htm`,
  MS-DOS-based Applications) and chapter 28 (`wrkc28_3.htm`, VxDs), describes
  DOS virtual machines and the virtual display driver. It supplies no
  SuperSavage LCD register sequence and does not require removal of the
  firmware mode-setting service.

Decision: keep the existing panel refusal until a complete source-backed
SuperSavage LCD recipe can be implemented and visibly qualified. Merely
removing the guard reintroduces the failure already recorded in
`docs/directives/fx-biosvm.md` (in git history), lead amendment 1: vertical colour bands
despite successful native register readback on this exact head. The new
directive conditions panel admission on the sources allowing it; the
checked sources do not establish that prerequisite. Add precise refusal
diagnostics and host regressions; do not invent panel register values.

## Exact failing predicate

`supersavage_mode_save` admits only `(CR6B & A7h) == 01h`, color I/O
(`MISC.0 == 1`), and `CR66.1 == 0`. The img20 snapshot's CR6B=02h fails
the head predicate. CR66=89h passes reset admission; CR31=09h, CR3A=D5h,
CR58=13h, CR67=D0h and CR69=00h are saved state, not refusal predicates.
Mode support is checked separately: 12h/13h and
101h/103h/111h/114h are already in the native table for an admitted head.
None of those modes overrides the LCD guard.

The change records the predicate's register, expected and actual values,
mask and refusal reason. A clean head refusal still costs no native strike
and restores all locks/indices before releasing aliases and claims. On the
T23 the expected entry diagnosis is `reg=6b expected=00000001
actual=00000002 mask=000000a7 refusal=active-lcd`.

## Evidence and qualification

Recorded input SHA-256 (logs inspected locally, no raw logs added):

- img18: `bafcf8b5ca412ddf74d9d7431f8f3d70ebe153e0bfc7e73c2c6d65077171ed3e`.
- img20: `4a0bdf278a3128fc493cf41f1db042fd0fc0f14476b275b3e0e5cb689869118a`.
- IBM miniport: `e3b54ca81331d24f652af305a3294eede9ddf77aaaa5aab789057706142e64c1`.

The recorded order is 13h, 13h, 101h in both logs. Count only the display
service's `fullscreen=1` provider record per attempt, not the duplicate VM
notification or repeated performance samples. BIOS counts below count each
`step=fullscreen regs=in int=10` line with EAX, once, from request through
the matching return (entry and return combined).

| Evidence | Attempts | Native admitted | Native refused | Firmware entered | BIOS calls | Successful returns |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| img18 hardware recording | 3 | 0 | 3 | 3 | 22 (7/7/8) | 3 |
| img20 hardware recording | 3 | 0 | 3 | 3 | 22 (7/7/8) | 3 |
| Updated production provider, host replay of that order | 3 | 0 | 3 | Not executed by this harness | Not executed | 3 clean native-provider releases |

img20 request/return line pairs: 2723/3883, 4239/4551, 4566/5416;
native refusals at 2738, 4248, 4628. Total returns take 181/200/187 ms,
of which restore takes 141/157/145 ms. img18 request/return pairs:
3226/4309, 10051/10255, 10267/11476 (180/220/194 ms total).
The policy is unchanged, so the same three firmware entries are expected
after integration, with the new precise diagnosis. There is no measured
post-change hardware count or speedup claim.

Host verification (all sequential under `nice -n 19`):

- ASan/UBSan `supersavage_mode_test`: PASS, including the original modes,
  exact desktop save/restore and recovery tests; all three refusing
  predicates and retry; logged T23 register values for every requested
  mode, with a CRT control that changes only CR6B. Its new CR6B diagnostic
  assertion failed on the old production source (exit 134) before the fix.
- ASan/UBSan `supersavage_display_test`: PASS, including the recorded
  sequence, extended mode coverage, exact state and outcome records,
  zero native strikes and complete alias/claim release after every refusal.
- `test_display_modes.py` kernel switch and checkpoint queue: 2 tests PASS.
- `test_display_driver_model.py` Savage fullscreen stop, acceleration loss
  and firmware handoff: 3 tests PASS (the script's default UBSan).
- `test_display_driver_names.py`: 4 tests PASS.
- Both changed production C files compile to ELF32 i386 objects with the
  canonical i686 freestanding flags and warnings as errors. No link/image
  build was run. Exact commands and results are in the implementer report.

The first standalone mode-test run with default leak checking hit the
sandbox's LeakSanitizer ptrace restriction (exit 1). The successful mode
and provider runs use the same `ASAN_OPTIONS=detect_leaks=0` that
`scripts/test/host_kernel_tests.sh` explicitly uses for these two binaries.
No other script's sanitizer policy was changed or overridden.

Lead-only QEMU acceptance command (listed, **not executed**):

```sh
systemd-run --user --scope -p MemoryMax=1500M -p MemorySwapMax=0 -- nice -n 19 python3 scripts/test/run.py acc-t23 --profile qemu-t23 --case acc-dos-games
```

Run only after the lead's canonical build and host-memory check. The
runner manages the qcow2 overlay and image hash. This profile has standard
VGA; it cannot qualify the SuperSavage native LCD route.

The next T23 trial must show, on each requested 12h/13h/101h/103h/111h
entry (plus 114h for the existing table):

1. Native state with `mode=<hex> refusal=active-lcd`, followed by
   `phase=enter result=-95 stage=native-save reg=6b reg_space=vga index=6b
   expected=00000001 actual=00000002 mask=000000a7 ... refusal=active-lcd`.
2. Native provider release (`phase=restore result=0`), no native strike,
   then `fullscreen=1 ... provider=firmware-video`, BIOS state save/mode
   validation, and a guest first-frame record.
3. Alt+Enter return with `fullscreen_return ... result=0`, desktop repaint,
   and visually correct panel contents. Counts for the repeated recorded
   three-entry sequence should be 0 native / 3 firmware. Collect image
   SHA-256 and serial/disk evidence; test restore after each mode.

Native panel entry, visible exact restore after a native LCD mode change,
and post-change hardware performance remain unverified. A complete
SuperSavage panel recipe and visible hardware qualification are still
needed to enable that path; host register equality cannot establish it.
