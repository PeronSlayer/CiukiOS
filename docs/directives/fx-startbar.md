# fx-startbar — a thinner top bar with the Start button integrated, done to a professional standard

Owner 2026-11-17 18:38-18:40: "vorrei fare un fix di rifinitura della barra start graficamente: la vorrei più sottile e vorrei che
il tasto start sia integrato nella barra" (sketch `build/codex/5.png`: the bar outline wraps around a Start tab at the left edge
with a rounded right end). Lead mockup accepted as direction (`build/codex/startbar-mockup.png`, `-zoom.png`: bar 24 px instead
of 32, Start tab full height flush left with a rounded right end, lighter than the bar, Ciuki portrait 18 px + "Start", one-line
clock "18:13   17/11/2026"). Owner: "ovviamente lo farai molto meglio rispetto al mockup con un bel effetto grafico e UX da vero
professionista".
Required (CiukiOS design language docs/design/ciukios-design-language.md — own visual design, Ciuki Blue; Windows 98 for
behaviour only; the approved Ciuki portrait from assets/brand/ciuki-logo.png, never redrawn):
1. Visual: 24 px bar (check the work-area/maximised-window, notification balloons, menus and every placement that assumed 32 px),
   Start tab integrated into the bar shape with a smooth anti-aliased curve, crafted gradients/highlight/inner shadow and a 1 px
   outline that continues around the curve; crisp at 1x; consistent with the bottom taskbar and window frames.
2. States and UX: hover (subtle glow), pressed / menu-open (the tab looks pressed and visually connects to the open Start menu),
   keyboard focus ring (Win key / Ctrl+Esc), tooltip, hit area covering the whole tab height, correct behaviour at screen
   corner (Fitts: clicking the very top-left pixel opens Start), animations only if cheap and smooth on the T23 (none that block).
3. Notification area at 24 px: icons 16 px vertically centred, one-line clock (time + date; locale-aware), no clipping in EN/IT,
   balloons anchored correctly.
4. All themes (Ciuki Blue default, others present, high contrast) and both languages; 800x600 / 1024x768 / larger.
5. Re-record the affected golden frames and LOOK at every one; add a layout check (no clipping/overlap, curve continuity) to the
   desktop tests; update the design-language doc with the new metrics.
No QEMU, no image builds, no commits. Report: build/codex/fx-startbar-report.md with before/after frame paths.
