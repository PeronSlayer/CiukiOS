# fx-logonui — CiukiOS session screens: logon, lock, Ctrl+Alt+Del, logoff, shutdown (owner 2026-11-17 23:32)

Owner request: redesign the logon, logoff, lock and shutdown screens so they are unique to CiukiOS. Reference he likes:
`build/codex/owner-reference-greeter.png`. It has:
- a dark full-screen background;
- a thin top bar: session selector on the left, date and time centred, restart and power icons on the right;
- a centred card with a "Welcome" title and subtitle, labelled username and password fields, a right-aligned Login button and a user avatar at the bottom.

Adapt it to the CiukiOS design language (`docs/design/ciukios-design-language.md`) with **more neutral, beautiful colours** (refined graphite/slate neutrals and a restrained Ciuki Blue accent, not the brown or grey of the reference). Do not copy the reference. Above all, **video and cursor fluidity on these screens**.
Branch wt/logonui from the integration branch wt/beta-img53L. The result goes into tonight's single update package.

## Scope
Every screen owned by LOGON_UI (`apps/logon/ui.c`, `ui_main.c`, `frame.c`, `render_hooks.c`) and the session end screens wherever they live (`apps/desktop/client.c` "safe to turn off" etc.):
1. **Welcome / logon.** Account tiles with avatars, the typed-name alternative, the password field and the Login button.
2. **Locked screen.**
3. **Ctrl+Alt+Del security menu.**
4. **Waiting screens:** "Logging on…", "Saving your settings…", "Logging off…", "Shutting down…", "Restarting…".
5. **"Logon is not available".**
6. **"It's now safe to turn off your computer".**
7. **Shared top bar:** CiukiOS identity at left (a deterministic conversion of the approved Ciuki portrait `assets/brand/ciuki-logo.png`, never redrawn), date and time centred (live clock), keyboard/language indicator, and Restart and Shut Down icon buttons at right with confirmation, as the existing power requests allow.

## Constraints
- Behaviour and security stay exactly as the user-security contract defines them: trusted path, secrets wiped, no authority in the UI, Ctrl+Alt+Del. Only presentation changes. Keep all existing host security tests green.
- English and Italian (Windows 98 Italian terminology). The name CiukiOS and the tagline "Classic computing, one woof at a time." stay English. No clipped, overlapping or crowded text at 640x480, 800x600, 1024x768 and wide modes, in both languages.
- **Fluidity is a hard requirement:**
  - The cursor never waits on painting.
  - The clock updates repaint only the clock's rectangle.
  - Focus, hover and typing repaint only the changed control.
  - No full-screen redraw per event.
  - Any effect (soft shadow, rounded card, gradient) is pre-rendered once per mode, not per frame.
  - Measure host-side repaint areas and times per event and report them. Record the before and after numbers.
- Keyboard: Tab order, Enter, Esc and access keys work as before.

## Screenshots for the owner (required)
Render every screen above with the real code through the host renderer, at 1024x768 and 800x600, EN and IT. Save PNGs to `build/codex/logonui-frames/` plus one contact sheet. The before frames of the current screens go in `build/codex/logonui-frames/before/`. Look at every frame yourself and fix defects before reporting. Also render a palette comparison sheet with 2 alternative neutral palettes on the Welcome screen, so the owner can pick one in the morning; implement the one you recommend as the default.

## Tests and limits
- Extend the logon UI host tests: layout checker with no overlap or clipping, repaint-area assertions for clock tick, typing and hover, and every screen in both languages. The security suites stay green.
- Build with the SDK check at /home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/tools/ciuki-sdk.
- Run heavy suites under `systemd-run --user --scope -p MemoryMax=3G -p MemorySwapMax=1G` with `nice -n 15`. Never run them in /home/peronslayer/Desktop/CiukiOS-wt-beta-img53L.
- No QEMU, no image builds, no git commits.
- Report to `build/codex/fx-logonui-report.md`.
