# fx-nswiki: NetSurf: Wikipedia does not appear, browsing lag

- **Lead:** Claude. **Implementer:** Codex gpt-6.1-sol. **Date:** 2026-11-13 09:25.
- **Owner trial 2026-11-13** on the real-hardware target (image img43, hardware image 7b994efd, build c6c49fba5). The owner's directive: improvements in stability and fluidity.
- **Evidence:** the full boot log of that trial, a private file that may be read in place but never copied into tracked files: `/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/7b994efd/boot-log-0913.txt` (18,193 lines). It includes the self-test boot.
- **Driver method:** follow AGENTS.md "Driver method": trust the hardware as Windows 98 and Linux do, and copy working sequences (Linux/Mesa/X.Org, with file and version recorded). No pixel-exact oracle gates.
- **Rules:**
  - Work only in this worktree. Do not commit. Do not run QEMU or image builds.
  - Write host tests that fail on the old code.
  - Record sources and decisions in `docs/validation/fx-nswiki.md`.
  - Report in `build/codex/fx-nswiki.md`: findings with the log line numbers, changes, tests and results, and what the lead must check on hardware.
- **Deadline:** report by 2026-11-13 13:00 CET. The lead builds the next image right after and sends it to the hardware over SSH.

## Problem

The owner reports: "NetSurf still needs improving: Wikipedia, for example, does not open, and it still lags a bit".
- The log, lines 1376-2141, shows `https://en.wikipedia.org/wiki/Main_Page`:
  - fetched completely: `stage=done code=200 bytes=265751 ms=2544`;
  - the stylesheets from `load.php` (201 KB, 71 KB, 7 KB) and images fetched too;
  - then four requests end `code=0 ... at=request`;
  - the owner closes the browser about one second later (`exit reason=desktop-close-request ... layout_max_us=57000 presents=33`).

## Task

1. Find why the page did not appear for the owner:
   - layout or render time of a 265 KB page with Wikipedia's CSS;
   - a blank or stuck render;
   - the four `code=0 at=request` fetch endings, and whether they block the page;
   - JavaScript.
2. Reproduce with a saved copy of the page, if the host harness can load local HTML and CSS. The lead can capture `https://en.wikipedia.org/wiki/Main_Page` and its `load.php` stylesheets into the worktree on request.
3. Fix the causes and the lag sources (event loop, layout slicing, present pacing), following NetSurf upstream where it applies.

## Lead note 2026-11-13 09:30: page capture for the host harness

The lead captured the page on 2026-11-13 at 09:11 into the ignored folder `build/codex/wiki/` of this worktree:

- `Main_Page.html`: 265,751 bytes, the same size the hardware fetched;
- `load-1.css` and `load-2.css`: the page's two `load.php` stylesheets;
- `sources.txt`: the URL of each file.

Use them as local fixtures only, and never commit them: they are Wikipedia content.
