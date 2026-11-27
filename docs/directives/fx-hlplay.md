# fx-hlplay — Half-Life playable on the trial machine (owner 2026-11-18 22:51, URGENT)

Owner, after upd12a (identity 6bb6c059): "Half-Life still draws badly and lags; I want to play it properly." It also
closed by itself at 22:52. Evidence (read in place, private, never copied into tracked files):
`legacy/local/physical/hl-upd12a-2242/` (ciuki-logs.txt of the session, hl2.png screenshot of the bad drawing when
present; a second log after the self-close will be added as ciuki-logs-close.txt).

Measured in that log (pid 23, `C:\SIERRA\Half-Life\hl.exe`, shims `ddraw-wined3d@1(hw.dll)`):
- hw.dll was never loaded: the game ran the SOFTWARE renderer through the authored DirectDraw, lease mode 273
  (0x111, 640x480x16), `present_lease=first-frame path=copy`;
- `[3d] cpu`: game_us 500-850 ms/s, desktop_us 45-280 ms/s during the lease (must be near zero, as for Quake III with
  fx-dinputdirect), hl.exe threads #98 ~700 ms/s and #93 up to 390 ms/s;
- the rest of the system starves: an SSH/scp transfer fell to ~1-2 KB/s while the game ran.

The fix is split in two lanes; both are required for upd12.

## Lane A — fx-hlplay-gl (hardware renderer, the way to play)

Make Half-Life's OpenGL renderer (hw.dll -> opengl32 -> the complete Mesa Savage driver already used by Quake III,
AGP on) start, render correctly and run at a playable rate, and make it the default for Half-Life (the Video options
renderer setting HL stores in its registry/config, plus the shortcut the installer creates; as a Win98 user would
get after choosing OpenGL once). Then the Direct3D renderer through the ddraw-wined3d shim (wined3d on the same Mesa):
it must work too, or be refused cleanly by the HL video dialog, never hang. Follow the GoldSrc/Valve documented
switches (-gl, -d3d, -soft) and HL's registry keys; cite sources. Host tests for every step; list the exact T23
records to check (`[3d]`, `present_lease`, Mesa/Savage lines).

## Lane B — fx-hlplay-soft (software renderer and system load)

1. The drawing defect of the software renderer (screenshot hl2.png when it arrives; earlier fx-hlvideo/fx-hlmode
   records): 16-bit 565/555 format negotiation, pitch, palette, Lock/Unlock/Blt/Flip semantics of the authored
   DirectDraw against Wine 10.0 dlls/ddraw (surface.c, ddraw.c) — if the authored DirectDraw is the cause, the whole
   class goes to the Wine path (owner rule: port upstream, no microfixes).
2. The copy present path cost and the desktop's 45-280 ms/s during a leased game (why fx-dinputdirect did not remove it
   here: HL uses window messages, not DirectInput?), and the starvation of network/other tasks (scheduler priority of
   the game threads vs Windows 98 behaviour).
3. The self-close at 22:52 (cause from the log).

Rules: AGENTS.md, host tests only, no QEMU/image builds; report build/codex/<lane>-report.md with the T23 checks.

## Amendment (owner 23:00)

Half-Life must start **automatically** with the hardware OpenGL renderer, without the user touching Video options
(the software renderer is unplayable on this machine). The session log shows the game left with exit code 0 right
after the "Video modes" menu (HL quits to apply a renderer change); choosing a renderer in that menu must also work
and restart the game into it. Lane A owns both.

## Amendment (owner 23:14)

Every fix of fx-hlplay is generic: it must hold for every OpenGL and Direct3D game, not only Half-Life and Quake III (no per-title shims).
