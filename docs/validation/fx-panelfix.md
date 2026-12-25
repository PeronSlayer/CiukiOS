# fx-panelfix: garbled T23 panel after Half-Life's 640x480 menu (upd13o)

Directive: `docs/directives/fx-panelfix.md`. Written 2026-12-07 (host
evidence only; no QEMU, no image build). The implementer's report with the
verification table is `build/codex/panelfix-report.md` in the worktree.

## Facts (private trial netlogs, read only)

- Boot 143 (upd13o, 924fbebf5), hl.exe pid 27:
  - line 1811: `[savage-ddx] step=panel-fit mode=273 size=640x480
    panel=1024x768 policy=expand written=0 kept=1 sr54=1f->1f sr55=1f->1f
    sr56=1f->1f sr57=7f->7f sr59=60 sr5b=76`. fx-hlshell wrote nothing: the
    video BIOS's 640x480 mode set had already chosen full expansion.
  - line 1864: the lease page-flipped (`savage flip row=480`), as in
    upd13n's first lease of boot 141 (line 2217).
  - line 2850: `step=leave_vt mode=273 error=0`; line 2851: `step=cost op=end
    ... bios_calls=0`; lines 2854-2857: `transition mode=280 ... path=native-
    return`, `mode=280 1024x768x32 pitch=4096 result=0`.
  - after the return: `[accel] savage bci_test result=ok` at 1023,767 with
    pitch 4096, `[display] refresh ... vtotal=806 vsync=770 vdisplay=768`
    (the CRTC is in the desktop's 1024x768 timing) and the desktop presents a
    full 3 MiB frame. The owner's photo shows a dark rectangle in the upper
    left and an undriven, light moire area elsewhere.
- SR54-SR57 read `1f 1f 1f 7f` on the T23 for the desktop too: every
  `[dosvm] fullscreen_s3_mode ... phase=grant` record (desktop state before a
  DOS mode set) has these values. fx-hlshell's expansion is therefore a no-op
  on the T23, and upstream LeaveVT's restore of SR54-SR5B gives back the same
  values. The expansion registers are not the cause.
- Two firmware states of the T23 (fx-panelbios), per boot, all 30 netlogs
  101-144:
  - state A, `panel_power phase=boot ... sr31=00->10`: the BIOS's mode sets
    leave the flat panel off; the biosvm guard relights it by SR31
    (`panel_power phase=savage-ddx ... sr31=00->10`, once per lease). Boot 141
    (upd13n) is state A; the owner saw the menu small and centred (the BIOS
    did not set up the panel for the 640x480 mode).
  - state B, `sr31=10->10 action=on method=none`: the BIOS's mode sets keep
    the panel lit and program it themselves; no repair record. Boot 143 is
    state B.
- Boot 143 is the first logged boot where a flipped 640x480x16 HL lease in
  state B returned to a desktop that then stayed. In every state-A boot each
  273 return was followed within 1-2 s by the game's 279 lease (another BIOS
  mode set); boot 113 (state B) ran 640x480 leases from an unattended
  self-test, with no owner observation.

## Cause

The S3 flat-panel logic has more per-mode state than upstream saves:

- S3 RE046-B (Savage4 Register Reference, 1999-04), section 4 "Flat Panel
  Registers", printed pp. 55-62 (local copy
  `legacy/local/docs/s3-savage/RE046-B_Savage4_Registers_199904.pdf`; public
  copy https://old.vgamuseum.info/images/stories/doc/s3/savage4_registers.pdf):
  SR54-SR57 compensation, SR58/SR5A borders, SR59/SR5B expansion factors,
  SR5C "Flat Panel Display Enable Position Control" and SR5D "Flat Panel/CRT
  Sync Position Control" ("The BIOS should program this register"), SR5E/
  SR5F "RESERVED FOR BIOS", SR60-SR6F the flat-panel horizontal and vertical
  total, size, blank and sync registers.
- xf86-video-savage 2.3.9 (`third_party/xf86-video-savage-2.3.9/upstream/
  src/savage_driver.c`; mirror https://github.com/NetBSD/xsrc/tree/trunk/
  external/mit/xf86-video-savage/dist/src):
  - SavageSave (2269) saves SR54-SR5B only ("Save flat panel expansion
    registers"); SavageWriteMode's register branch writes them back (2726).
  - SavageLeaveVT (2239) is SavageWriteMode on `psav->SavedReg` (mode 0, so
    the register branch) and SavageResetStreams (4651). The register branch
    calls the BIOS only for a text console (`SavageSetTextMode`, 2691, when
    CR31 bits 1 and 3 are clear).
  - SavageSwitchMode (4125) -> SavageModeInit (3650) sets `new->mode` to the
    BIOS mode (3694) and SavageWriteMode then takes the BIOS branch (2490:
    `SavageSetVESAMode`, the 4F02h). X returns from a game mode to its
    graphics desktop this way, through the BIOS; LeaveVT only goes to the
    console, whose text mode is a BIOS mode set too.
- Linux `drivers/video/fbdev/savage/savagefb_driver.c` (v6.12) saves and
  restores SR54-SR5B only, and makes no BIOS call.

CiukiOS's native return (`platform.c` `savage_display_end`, 924fbebf5 line
719) is LeaveVT to a graphics desktop, a path upstream never takes: no BIOS
mode set reprograms the flat panel for the desktop's mode. In state A the
BIOS never set up the panel for the lease mode (panel off during the set,
relit by the register), so nothing was left behind; in state B the BIOS
programmed the panel for 640x480 (expanded), and that state stayed under the
desktop's 1024x768 CRTC. The photo's picture (a driven region in the upper
left, the rest of a normally-white TN panel undriven) is consistent with
display-enable/timing registers of the flat-panel block left for another
mode. Which registers of the block the T23's BIOS changes is not logged: the
cause is established from the code paths and the state A/B correlation, not
from a register dump. The fix records the block on every such return.

fx-hlshell's Savage parts are not on this path in a way that changes the
hardware: panel-fit only read (written=0), the mode-list cache changes only
the BIOS calls of a lease's begin (the first lease of boot 143 enumerated as
before), and the end record (`bios_calls=0`) is the same LeaveVT as upd13n.
They are kept; see the report's decisions.

## Decision and change

`src/kernel/drivers/video/s3savage/platform.c`:

- `panel_native_return()`, called by `savage_display_end()` before LeaveVT:
  when the transaction is a lease, the DDX is active, the output is a mobile
  Savage's LCD (`savage_ddx_panel_active`) and the lease's current mode
  differs in size from the desktop's, the video BIOS sets the desktop's mode
  (INT 10h 4F02h, BX = desktop mode | C000h: linear, memory kept; the same
  call as the boot loader's desktop and this file's firmware recovery).
  LeaveVT then writes the ScreenInit snapshot over it (SR54-SR5B, CRTC, CR67,
  SR1B, colormap) exactly as before, and SavageResetStreams runs as before.
- A same-size lease (the 1024x768x16 game mode, or a lease that switched to
  it) makes no extra call: its last BIOS mode set already left the panel at
  the desktop's geometry.
- A refused or failed BIOS call is recorded and LeaveVT still runs (the
  behaviour before this change). A broker failure that quarantined the lease
  makes LeaveVT fail and the existing firmware recovery and abandon path
  take over.
- In state A the biosvm panel guard relights the panel after this mode set
  by SR31, as for every lease begin (fx-panelbios).
- New records: `[savage-ddx] step=panel-return mode= desktop= size=
  desktop_size= panel= ax= error=` and `[savage-ddx] step=panel-regs mode=
  phase=lease|bios|desktop sr30= sr31= sr54= sr58= sr5c= sr60= sr64= sr68=
  sr6c=` (SR54-SR6F, four registers per word, lowest index in the top byte).
  The next trial shows which registers the T23's BIOS changes between the
  lease and the desktop. `apps/hwreport/log_schema.inc` is regenerated.
- Cost: one BIOS mode set per return from a reduced lease (about 0.1-0.3 s on
  the T23, inside the `step=cost op=end` record as `bios_calls=1`).

## Tests (host, sequential, `nice -n 19`)

`tests/host/savage_platform_test.c` (run by `tests/host/test_savage_ddx.py`):
the panel BIOS model now also programs a per-mode flat-panel block (SR5C/
SR5D, SR62-SR65, SR6A-SR6D), and `panel_bios_t23` gives SR54-SR57 the
T23's real `1f 1f 1f 7f` for every mode.

- boot 143: BIOS 4F02h 118h (desktop), lease 111h 640x480x16 (catalogue
  enumerated, `written=0 ... sr54=1f->1f`), return; the whole block equals
  the desktop's, with `panel=expand` and `panel=center`; a second menu lease
  (catalogue reused) the same;
- 640x480 then SwitchMode to 1024x768x16 in one lease; the menu lease then
  the game's 117h lease; 800x600x16; no BIOS call for a same-size return;
- a refused desktop 4F02h: recorded (`ax=014f error=-5`), LeaveVT restores,
  no strike;
- CRT only: no BIOS call at the return.

The same test built against 924fbebf5's `platform.c` aborts in the boot 143
case (`sr54..6f=...05040000007f4f30525e...` against the desktop's
`...07070000007f7f00828e...`).

## What the owner should see

The Half-Life menu as the BIOS shows it in each firmware state (expanded in
state B, centred in state A), and after leaving the menu the normal 1024x768
desktop. The return takes one BIOS mode set longer (a fraction of a second).
