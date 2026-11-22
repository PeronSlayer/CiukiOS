# fx-gamesquit — Worms Armageddon ignores Alt+F4, Half-Life takes 47 s to its menu, acc-hl power-off step (2026-11-21 21:30)

Trial machine, upd12n (identity 70a5bc3c, boot 57, 2026-11-21 20:40-20:46), self-test games run (private evidence,
read in place: legacy/local/physical/upd12n/games/ and the netlog
legacy/local/physical/unknown/net/boot-000057-70a5bc3c-*.log):
- `games.worms PASS ... quit_ms=24596 quit_via=alt_f4,end_task`: Alt+F4 did not end Worms Armageddon; the self-test needed
  End Task after its timeout.
- `games.hl PASS ... open_ms=14246 keys=96 menu_ms=47613 ... shims=ddraw-wined3d_1_hw.dll_`: 47 s to the menu.
- Earlier QEMU acc-hl: `acc-hl-install` FAIL at step w-power (the power-off the case expects after the installation never
  came, 240 s) and acc-hl-gl FAIL because hl.exe was missing (installation not saved) — checklist entry 2026-11-20 01:00.
Area method, Windows 98 behaviour. Model claude-opus-5-5, effort high. Base wt/beta-img53L (dc66d4e46). Worktree
~/Desktop/CiukiDEV/CiukiOS-wt-gamesquit. No commits, no QEMU, no image builds. Sibling lanes: fx-q3cpu (Win32 heap,
render3d), fx-animfluid (desktop), fx-suitereds (test fixes).

1. **Worms Alt+F4**: find what Worms Armageddon does with Alt+F4 on Windows 98 (DirectDraw exclusive full screen:
   WM_SYSKEYDOWN VK_F4 → DefWindowProc → WM_SYSCOMMAND SC_CLOSE → WM_CLOSE; does WA handle WM_CLOSE by asking, by
   quitting, or by ignoring it while a DirectDraw exclusive mode is active? Research Team17 / community documentation,
   Wine bug reports and Wine's user32/ddraw behaviour) and make CiukiOS deliver exactly what Windows delivers: trace the
   Alt+F4 path in the netlog (`[user32] close phase=` records from fx-q3stab) and fix any step that differs. If WA on
   Windows really ignores Alt+F4 in game, the self-test's quit for Worms uses the game's own quit path instead, and
   the report says so with the source.
2. **Half-Life time to menu**: break the 47 s down from the netlog (process start, DLL loads, wined3d/ddraw init, file
   reads of the .pak/.wad, texture uploads, the self-test's 96 keys) and compare with the earlier trial runs (upd12k/l
   boots 45-49 if HL ran there). Fix what is CiukiOS's cost (file I/O pattern, a shim, a sleep, a synchronous wait);
   target Windows 98 class on this hardware (state the reference).
3. **acc-hl power-off**: find why the installer's final power-off/restart request never arrived in QEMU and why the
   installation was not saved (scripts/test acceptance case acc-hl, Sierra/InstallShield flow, shell reboot path), fix it
   so the case can pass; host tests for each fix.
4. Suites green (win32 installers, user32, ddraw, area self-test), docs/validation/fx-gamesquit.md, report
   build/codex/fx-gamesquit-report.md with what the lead checks on the trial machine.

## Item 5 (added 21:43) — Worms intro colours

The self-test screenshot of the Worms Armageddon intro on upd12n
(legacy/local/physical/upd12n/games/shots/games.worms-intro.bmp, 640x480, private, read in place) shows the MicroProse
and Worms logos with heavy per-pixel colour noise and wrong hues — the look of an 8-bpp surface shown or captured
with the wrong palette (or palette updates applied to the wrong entries/at the wrong time). Find whether the screen
itself is wrong or only the capture (the capture path for an 8-bpp DirectDraw exclusive surface, the Savage 8-bpp
native mode with its DAC palette, IDirectDrawPalette::SetEntries timing, WM_PALETTECHANGED), fix the cause, and make
the self-test's screenshot of an 8-bpp game use the palette actually on the DAC. Host test with an 8-bpp fixture.

## Lead decisions on round 1 (2026-11-21 22:29) — round 2

Round 1 committed on wt/gamesquit.
1. Item 5 (Worms intro colours, added at 21:43 while round 1 ran) is not done: do it first.
2. Registry identity checks: follow Windows NT — check access when a key is opened and keep it on the handle (cache);
   enforce "account disabled" by ending the account's sessions (the accounts service already logs them off), not by
   re-checking on every call; keep the audit. Measure before/after with the new records on the Half-Life replay and
   cut the launcher's 6.2 s registry wait accordingly.
3. Self-test HL intro: keep `Z`, movies count as content: accepted.
4. Break down Half-Life's ~7 s from engine window to menu and fix what is CiukiOS's cost.
5. Suites green, report with the trial-machine and QEMU checks (acc-hl-install, acc-worms, acc-indexed-ddraw-640).

## Lead decisions on round 2 (2026-11-22 01:44) — round 3

1. Symbol maps: yes — the canonical build writes a symbol map of every built-in DLL and native program next to the image
   (build output, not inside the image), the deploy copies the map of the deployed identity into its log folder, and the
   profile tools ([3d] prof/prof64, [win32] profiles) resolve addresses with it. Document it in docs/build-and-run.md.
2. A client dying mid-request must never stop the registry service (Windows' registry is unaffected by a client's
   death): drop that liveness stall and handle the dead link on its own; host test that kills a client mid-request.
3. 6-bit DACs: the screenshot reports what the DAC shows (6-bit values expanded the way the DAC outputs them), and
   8-bit DOS sessions' screenshots use their VGA DAC palette the same way; host tests for both.
4. Suites green, report with the trial-machine and QEMU checks.

## Lead decisions on round 3 (2026-11-22 02:41) — round 4

1. Wine DLL maps: approved — change the Wine upper recipe so every Wine DLL links with a map; the full Wine rebuild
   happens once in the lead's canonical build together with fx-sshchk's patch 0047 (re-recording wine-upper.json).
2. DOS full screens: capture mode 13h and Mode X (planar) and VESA sessions that program the DAC directly, pausing the
   session for the capture as briefly as needed (one frame), reading the VGA planes/DAC the way a VGA state save does;
   host tests with a planar fixture.
3. Relocated DLLs: add the rare `[win32] module` record (name, preferred and actual base, size) for loads away from the
   preferred base, and make symbol_map.py use it.
4. Suites green, report with the checks.
