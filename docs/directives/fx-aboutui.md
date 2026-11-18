# fx-aboutui — a real, complete and beautiful About CiukiOS (owner 2026-11-18 22:56)

Owner: "improve the About graphically too, trim the information, make it a real complete About that is nice to look at."
Current code: `apps/desktop/shell.c` (About CiukiOS), `apps/desktop/credits.inc`, the Help/About in
`apps/accessories/help_view.c`, `help_topics.c`.

Required:
- One About CiukiOS window in the CiukiOS design language (`docs/design/ciukios-design-language.md`, Ciuki Blue):
  the approved Ciuki portrait (deterministic conversion of `assets/brand/ciuki-logo.png`, never redrawn), product
  name, the tagline `Classic computing, one woof at a time.` (English), version as users read it
  (1.0 Beta 1, build), a short dedication to Ciuki, and a compact system summary that a user cares about (processor,
  memory in MB, display adapter and mode, sound, network, disk free in GB, uptime) from the real system facts, in
  Windows units (KB/MB/GB).
- Trim: no internal identifiers, hashes, debug fields, file paths, codenames or long licence text on the first page;
  credits/licences move to a "Credits" tab or button (keep every licence notice reachable, as required).
- Tabs or sections: General, Credits, Licences, with a "System Information" button opening the detailed hardware
  report like Windows 98's System Properties/MSInfo split; Copy to clipboard for support.
- EN/IT strings, keyboard navigation, high-DPI-safe layout at 640x480 to 1024x768, both themes; real-data frame goldens
  at 800x600 and 1024x768 EN and IT; zero visual defects.
- Help/About entries of the accessories open the same window (one About, not several).

Rules: AGENTS.md; host tests; no QEMU/image builds; report build/codex/fx-aboutui-report.md with screenshots of the
goldens listed.
