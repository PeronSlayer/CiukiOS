# fx-logon-latency: logon, logoff, lock and shutdown screens must be instant

- **Written:** 2026-11-10 10:05 by the lead. **Base:** `wt/beta-img34it` (worktree `../CiukiOS-wt-fx-logon-latency`).
- **Owner report (2026-11-10, T23, angry):** the logon, logoff and similar screens all lag; screens this
  simple must not lag.
- **Evidence (T23 network logs, `legacy/local/physical/242560ce/net/`, read-only, private):**
  - `[security] console concealed neutral_ms=26 trusted_ms=2150..2179` on every logoff, with 2D
    acceleration on (boot 10, `pointer=hw`) and off (boots 9 and 12, `pointer=sw`). So 2.15 s pass between
    the secure-attention or logoff request and the first trusted frame of LOGON_UI. Windows 98/XP shows its
    logon or "Log Off Windows" screen in well under 200 ms on this class of machine.
  - `console restored ms=133..141`: the way back to the desktop is fine.
  - LOGON_UI (`apps/logon/ui_main.c`) renders through the desktop renderer (`desk_redraw`,
    `du_screen_invalidate`) in its own process. It probably decodes and scales the background, the
    Ciuki portrait and the fonts on every appearance, without the desktop's caches
    (`/System/cache/wallpaper/*.raw`). Verify this; do not assume it.

## What to do

1. **Measure first.** Add cost counters to LOGON_UI's view changes and first frame: decode, scale,
   compose, text, present, and the wait for the accounts list. Print one `[logon-ui] frame ...` line per
   view change with microseconds per stage, so the next T23 boot gives the real figures. Reproduce the
   costs on the host with a host build of LOGON_UI's rendering path, using the T23 resolution (1024x768x32)
   and a cost model or timing. Find where the 2.15 s go: process start, image decode, scaling, gradient,
   font rasterisation, waiting for `accounts`, or the neutral-frame handshake (`proc/grants.c`).
2. **Fix the class, every trusted screen:**
   - logon or welcome, user list, password entry;
   - the lock screen, the "Log Off" and "Shut Down" confirmations, the "please wait" / "saving your
     settings" screens, the power screens, and "It is now safe to turn off your computer".
   Targets on the T23 class (Pentium III 1.13 GHz, Savage IX, with and without 2D acceleration):
   - first trusted frame under 200 ms after the request;
   - pointer movement, hover and typing feedback within one frame (16-33 ms);
   - no full-screen re-render for a hover or a keystroke (damage-only redraw).
   Pre-render and keep the static background and portrait, at the resolution in use, in a cache:
   - the cache is built once (at boot or at install time) and kept in memory or on disk, like the
     desktop's wallpaper cache;
   - it is invalidated by a mode or theme change;
   - fonts and glyph caches are reused;
   - LOGON_UI stays resident and its frame is ready before it is needed (Windows XP's Winlogon/msgina
     keeps its desktop ready).
3. **Keep the security model.** The trusted presentation domain, the neutral kernel frame and the
   input grant rules (`proc/grants.c`, sec-k07, sec-user-06) are unchanged. Only latency changes.
4. **Host tests:** the logon, desktop and security suites stay green; add tests for the cache
   (invalidation on mode or theme change), damage-only redraw on hover or typing, and a cost bound for the
   first frame in the host cost model.
5. Italian and English texts unchanged; l10n check and lint clean. No QEMU, no image builds, no commits,
   no helper agents.
6. **Report** `build/codex/fx-logon-latency.md`: the measured breakdown before and after, the changes, the
   tests, and the log lines the next T23 boot will print.
