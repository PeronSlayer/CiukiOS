# fx-deskurgent — owner's urgent desktop items on upd12a (2026-11-18 22:55)

1. **Volume notification icon.** The on-screen notification that shows the speaker level (volume keys / mixer
   change) shows the wrong icon. Find where the volume level notification is drawn (apps/desktop: shell_power.inc
   `draw_osd` is the brightness OSD with `sun()`; check whether the volume path reuses it, or the tray/volume popup),
   draw the speaker icon (muted/low/medium/high states like the tray icon, from the Tango-derived icon family in
   assets/icons, not a new drawing), title "Volume"/"Volume" via l10n, and make every OSD kind (brightness, volume,
   mute, any other) pick its own icon and label. Regression test with real-data frames.
2. **Desktop graphics performance, whole audit.** The owner finds desktop drawing still "incomplete in some points".
   Measure every common interaction on the 1024x768 desktop with the host frame/compositor harness: window move and
   resize (outline vs full drag), menu open/close, Start menu, tray popups, icon selection rubber band, scrolling in
   Files/Notepad/Control Panel, window open/close animation, theme switch, tooltip, screen saver exit. For each, list
   damage area, bytes copied, full repaints, and frames that paint partially (tearing, a half-drawn frame shown,
   flicker of background before content). Fix every partial/incomplete frame (double-buffered composition of one
   frame before present, like Windows 98's USER/GDI with the display driver's off-screen blits) and every needless
   full repaint. Report a before/after table.

Rules: AGENTS.md; CiukiOS design language; host tests and frame goldens; no QEMU/image builds; report
build/codex/fx-deskurgent-report.md with what the lead must check on the T23.

## Amendment (owner 22:56)

3. **Brightness slider.** The owner wants a slider to adjust the screen brightness: in the tray battery/power popup
   (`sh.power_open`) and in Control Panel (Display or Power options page), dragging and keyboard arrows, live update
   through the existing backlight path (`pp_backlight_usable`, the levels of `struct ciuki_backlight`, same writes as
   the Fn keys so the OSD and the slider agree), the value persisted per user like the other power settings, hidden
   when the machine has no controllable backlight. EN/IT strings.
