# fx-t30: img30 hardware trial (Duke Nukem 3D lag, Quake III without hardware 3D)

- **Written:** 2026-11-07 20:35 by the lead.
- **Evidence:**
  - hardware image `18cc885e…`, standard image `14ccc19d…`, build `6fa6963d3` (img29 + fx-t29 3D and display fixes);
  - log `/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/18cc885e/LOGS/BOOT.LOG` (21041 lines, one boot);
  - img29 log `legacy/local/physical/de346273/LOGS/BOOT.LOG`, img26 `22238e8a`, img25 `0855c176`.
- **Owner report (20:21):** "Duke3d e quake sempre allo stesso problema" — the same problems as every trial for weeks: DOS games lag, Quake has no working 3D. The owner is exasperated. Read dev_diary entries and directives on DOS lag (fx-claude-exitcost, fx-t26 item 2) and 3D (fx-27-3d, fx-t26 item 1, fx-t29) first and state in the report why each earlier fix did not hold. Never call a problem fixed until a T23 log shows it.
- **Lanes:** worktrees `/home/peronslayer/Desktop/CiukiOS-wt-fx-t30-<item>` from `wt/beta-img30`. Logs are read-only; never copy them into tracked files. Use `/usr/bin/grep` on `legacy/` and `build/` (the shell grep is ugrep with `--ignore-files`).

## Items

1. **`dosvga`** — DOS full screen traps every VGA register write.
   - img30 fixed the full-screen refusal: Duke Nukem 3D now enters full screen through the video BIOS (`[display] fullscreen=1 mode=19 desktop_mode=280 provider=firmware-video`, line ~720).
   - In full screen the VM still exits on every VGA port access. Duke3D window n=176 (lines ~1370–1390): `vm_perf_cost cause=vga_io exits=125096 us=971009`, `vm_perf_port rank=1 port=03c4 exits=117176 us=908952` (sequencer map-mask writes of the planar/Mode X renderer), `rank=2 port=03ce exits=7128`. Every other cause is two orders of magnitude smaller.
   - Windows 98 gives a full-screen DOS VM direct ownership of the VGA (the VDD lets the I/O permission bitmap pass the VGA ports and maps the A000h aperture straight to the hardware while the VM owns the screen; state is saved and restored on switch). Research the Windows 98 DDK VDD model (VDD_Get_Mod_Time/VDD ownership, VMM I/O trapping enable/disable per VM) and implement the equivalent: while a VM holds the full-screen display, the VGA ports and the planar aperture are not trapped; on switch away the state is captured from the hardware (the existing vga-save/vga-load steps) and trapping resumes.
   - Audit every other trapped port in the full-screen path (3CEh, 3D4h/3D5h, 3DAh, 3C8h/3C9h palette) and the windowed path cost (img29 line 1041).
   - Regression from the recorded exit mix; target: VGA exits in a full-screen window under 1 % of the img30 figure.
2. **`3d`** — Quake III ran without hardware 3D.
   - Boot probe (lines 330–482): full-size 640×480 index 4 now streams completely (`[3d] stream ... stage=done words=6300/7168 ... error=0`) but is refused for colour: `fullsize result=refused error=-84 ... channel_error=11 phase=9`, `precision result=refused error=-84 ... expected=bf1e2935 actual=ff23372a` (alpha 0xbf vs 0xff and colour deltas up to 0x0e). 1024×768 index 3 then hangs (`error=-5 phase=4`, `engine_hang ... status=07800000 reset=ok minimum=kept`).
   - Line 487, at the first desktop frame: `savage quarantined reason=idle_timeout phase=draw ops=704 ... owner=render3d`; recovery is scheduled and 2D comes back (`savage ready`, `accelerated=1`).
   - Before Quake III (lines 18853–18919): the minimum re-validation `marker_begin` takes 2.48 s, then `minimum ... error=-110` and `probe result=blocked reason=budget_revalidate error=-110`. Quake III gets no hardware 3D.
   - Find: (a) the 256-triangle scene colour/alpha mismatch — reference model versus hardware blending/texture state (decode the precision words); (b) the 1024×768 index 3 hang; (c) what render3d work hits `idle_timeout` with 704 ops at the first desktop frame; (d) why the re-validation marker write takes 2.48 s and the minimum then times out. Make the minimum re-validation succeed whenever the minimum passed at boot, and make the full-size path qualify on this hardware. Follow the vendor/X.Org/Mesa/Linux savage sources the probe cites; never invent register programming.
   - Host regressions from the recorded words; add any hardware diagnostics still needed so the next trial settles what host evidence cannot.
