# fx-logon-latency: trusted screens appear in under 200 ms

Directive `docs/directives/fx-logon-latency.md` (2026-11-10). Scope: the logon,
Welcome, password, lock, security menu, Log Off and Shut Down confirmations,
"Logging off" and "Please wait" progress screens, the shutdown and restart
screens and "It is now safe to turn off your computer". The trusted
presentation domain, the neutral kernel frame and the input grant rules
(`src/kernel/proc/grants.c`, sec-k07, sec-user-06) are unchanged; only latency
changes.

## Evidence before the change

Real hardware (images 528d22de and 863c29ad, four logoffs at 1024x768x32,
with and without 2D acceleration; the owner's private network logs, read in
place): the kernel's neutral frame took 26 ms, the first trusted frame of
LOGON_UI 2150 to 2179 ms after the concealment, and the way back to the
desktop 124 to 141 ms. On every logoff LOGON logged the ending, the end and
the Welcome screen together, before the trusted frame.

## Root cause

Two independent defects, both in LOGON_UI's path, none in the kernel.

1. **State polling after a domain switch (the 2 s).** The kernel conceals the
   session when the desktop exits and queues RESYNC on the trusted input
   queue. LOGON_UI (hidden, polling input every 100 ms) reads it and asks
   LOGON for the state at once. LOGON answers the UI's request in
   `lgn_pass` before `advance`, and notices the closed session only at its
   next `session_watch` turn (`WATCH_MS` = 100 ms), so the answer is
   `HIDDEN`. LOGON_UI then scheduled its next query `LUI_HIDDEN_QUERY_MS`
   (2000 ms) later. trusted_ms = RESYNC read delay (0..100 ms) + 2000 ms +
   the first frame. The same wait hit Ctrl+Alt+Del whenever the secure entry
   was still draining (`session_gate_pending`), and visible progress screens
   moved on only every 250 ms.
2. **Full-screen software render for every change (the lag on hover and
   typing).** Every hover motion set `ui.dirty`; `lui_frame_bind` repainted
   the whole 640x480 design and damaged the whole screen; the system scene
   sampled each of the 786,432 physical pixels through `design_row` and
   `design_col`, which evaluate `du_screen_dpi` and three divisions by
   run-time values per pixel; then the whole 3 MiB frame was uploaded.
   Counted-work model on the Pentium III-M 1.13 GHz: about 111 ms of compose
   plus about 31 ms of upload (the neutral frame shows the path: 3 MiB in
   26 ms), so about 145 ms per hover or keystroke, and the same for the first
   frame. This fits the logs: the first frame after the 2000 ms wait took at
   most 179 ms including the RESYNC delay.

Verified and excluded: there is no image decode (the portrait is a raw
256x256 XRGB file read once at start), no wallpaper (the logon scene has
none), and no font rasterisation per frame (built-in faces are pre-rendered
alpha atlases; scaled glyphs use the per-process 64 KiB cache in
`apps/desktop/theme.c`, which persists in the resident process). LOGON_UI is
already resident (started by PID 1 at boot, never exits).

## Windows reference

- Windows XP: Winlogon owns a separate Winlogon desktop that is created at
  boot and stays ready; it switches the input desktop on Ctrl+Alt+Del, lock
  and logoff, and drives MSGINA by events (`WlxLoggedOnSAS`, `WlxLogoff`,
  `WlxDisplayStatusMessage` for "Logging off" / "Saving your settings"),
  not by a slow poll.
  - https://learn.microsoft.com/en-us/windows/win32/secauthn/winlogon-and-gina
  - https://learn.microsoft.com/en-us/windows/win32/secauthn/interaction-between-winlogon-and-gina
  - https://learn.microsoft.com/en-us/windows/win32/winstation/desktops
  - https://learn.microsoft.com/en-us/windows/win32/api/winwlx/nf-winwlx-wlxdisplaystatusmessage
- Windows 98: one desktop, no trusted switch; Log Off and Shut Down are
  ordinary dialogs on that desktop, and the profile is saved during logoff
  (Windows 98 Resource Kit, chapter 7 "User Profiles", owner's media). This
  is why its screens appear at once; the XP model keeps the trusted desktop
  and must still be as quick.

## Decisions

1. **Settle window (`apps/logon/ui.c`).** RESYNC or ATTENTION means the trusted
   domain owns the console. For `LUI_SETTLE_MS` (3 s) afterwards a `HIDDEN`
   answer is asked again every `LUI_SETTLE_QUERY_MS` (10 ms). Visible progress
   screens (starting, loading, logging off, shutting down or restarting,
   enrollment being prepared) re-ask every `LUI_PROGRESS_QUERY_MS` (50 ms);
   idle screens keep 250 ms and an idle hidden UI 2000 ms. A refused query
   keeps the old cadence (no fast retry against a dead link).
2. **Immediate answer (`apps/logon/coordinator.c`).** A `QUERY` received while
   the session is active and the screen hidden runs the same
   `session_watch` check now instead of at the next 100 ms turn. Same check,
   same transitions, earlier; no grant, console or authentication rule
   changes.
3. **Hidden input poll (`apps/logon/ui_main.c`).** 20 ms instead of 100 ms
   (10 ms inside the settle window): one non-blocking input read and one
   clock read per wake.
4. **Damage-only redraw (`apps/logon/frame.c`).** The scene is a pure function
   of the design canvas and the sampling tables. A bind on the same screen,
   mode and DPI compares the new design with the last one row by row and
   damages only the physical boxes whose source pixels changed; any other
   bind (first bind, new mode, new DPI, another scene, explicit
   `lui_frame_invalidate`) damages the whole screen once.
5. **Hover without repaint (`apps/logon/ui.c`).** Motion repaints only when the
   set of hover-drawn items under the pointer changes (tiles, enrollment
   rows, links). Buttons and fields do not change with the pointer; the
   pointer itself is the compositor's.
6. **Sampling tables.** `design_row` and `design_col` are evaluated once per
   physical row and column; the scene copies through the tables. Output is
   identical to the per-pixel path (the existing frame oracle and the new
   full-repaint oracle compare scanouts byte for byte).
7. **Static layer cache.** The bands, separators, portrait, "CiukiOS" and the
   tagline are painted once into a design-sized cache and copied into each
   full-canvas paint. The key is the theme record and identity, the
   appearance scheme, the logical font scale and the portrait;
   `lui_static_invalidate` (called on a theme change and a mode change)
   forces a rebuild. LOGON_UI builds the layer at start. The logon goldens
   (`tests/host/security/logon-ui-goldens.json`) are unchanged.
8. **Measurement.** LOGON_UI prints one `[logon-ui] frame` record and one
   `[logon-ui] frame-detail` record for the first frame after start, after a
   RESYNC/ATTENTION, after becoming visible, and for each view change, with
   microseconds per stage from the TSC calibrated against the 1 ms clock.
   Each line is within `CIUKI_DEBUG_WRITE_MAX` (240 bytes).

## Host cost model (T23 class)

Pentium III-M 1.13 GHz, PC133, Savage IX, 1024x768x32. Compose 8 cycles per
pixel through the tables (the pre-change path: 160); static copy 300 MB/s;
two-buffer compare 400 MB/s; framebuffer upload 100 MB/s (the neutral frame
measured about 120 MB/s).

| Frame | Before | After |
| --- | --- | --- |
| First trusted frame after logoff | 2000 ms wait + RESYNC delay + about 145 ms render (logs: 2150..2179 ms) | first query answered with the trusted screen; render model 41 ms |
| Keystroke in a field | full frame, about 145 ms, 786,432 px uploaded | 10.2 ms, 128 px damaged and uploaded |
| Hover onto a tile / link | full frame, about 145 ms | 11,096 px / 1,326 px damaged |
| Motion over background or a button | full frame | nothing repainted |

Host measurement on the workstation (-O2, scratch benchmark of the same
sources, 1024x768): compose and upload 1.54 ms per frame before for both the
first frame and a keystroke, 0.24 ms (first frame) and 0.001 ms (keystroke)
after.

## Tests

- `tests/host/security/logon_latency_test.c` (`test_logon_frames.LogonFrameTests.test_latency`):
  settle re-query, progress cadence, hover without repaint, damage-only
  keystroke, hover and status with a full-repaint oracle, cache reuse and
  rebuild on theme, appearance and invalidation for every view, mode change
  re-sampling, and the first-frame and keystroke bounds of the model.
  Mutations restoring the old 2000 ms cadence, the always-dirty motion or
  the always-full damage each fail it.
- `tests/host/security/logon_service_test.c`: LOGON answers the first `QUERY`
  after the desktop crash with the trusted screen (fails on the old
  coordinator).
- `tests/host/security/logon_native_loop_test.c`: the native loop prints the
  frame records after a RESYNC, each within the DEBUG_WRITE limit, and an
  idle motion records nothing.

## Hardware evidence still needed

On the next T23 boot, on logoff, lock, Ctrl+Alt+Del and shutdown:

- `[security] console concealed neutral_ms=... trusted_ms=N` with N below 200.
- `[logon-ui] frame mode=... reason=resync wait_ms=W ... total_us=T` with W
  below 200 and the stage split (`query_us`, `list_us`, `static_us`,
  `view_us`, `diff_us`, `compose_us`, `present_us`).
- `[logon-ui] frame-detail ... input_max_us=M ... mhz=1130` (approximately)
  with M below 16700 after typing a password.
