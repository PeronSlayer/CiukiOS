# fx-nsresponsive — the browser never freezes the system; right-click menu (owner 2026-11-19 09:16, URGENT)

Owner on the trial machine (test build 5aa45cc4): "when I load a web page the cursor and everything start to lag";
"how long does it take to use the hardware?"; "there are no right-click functions in the browser".
T23 logs of the session: /home/peronslayer/Desktop/CiukiOS/legacy/local/physical/5aa45cc4/ (private, read in place;
the lead adds a log of a page load).

## 1. Responsiveness (whole class)
- Measure on the host with the real NetSurf build what runs during a page load (fetch, decode, CSS cascade, layout,
  QuickJS, image scaling, plotting) and how long each slice holds the CPU without yielding. The desktop pointer and
  every other program must stay smooth while a page loads, as with Internet Explorer on Windows 98: the browser's
  background work runs at normal/below-normal priority in bounded slices (NetSurf's scheduler: schedule_run with
  time budgets; image decode and layout split into steps; JS with an interrupt handler budget), and input is
  processed between slices.
- Check the kernel side too: the pointer is drawn by the desktop; make sure a busy normal-priority client cannot
  starve it (input boost, desktop priority as the fx-dinputdirect/fx-threadprio records describe).
- Use the 2D engine for the browser's painting where the desktop offers it: scroll with the DESK_SCROLL hint
  (fx-deskaccel), solid fills and copies through the engine, no full-window uploads per frame; measure bytes uploaded
  per frame before/after.
- Host tests with time budgets (a heavy page fixture: the alcybercloud.it pages under tests/host/netsurf fixtures)
  proving the longest uninterrupted slice and the pointer/input latency bound, failing on the old code.

## 2. Context menu (right click), like Internet Explorer 6 / Firefox
On a page: Back, Forward, Reload, Stop; Save Page As; Print; View Page Source; Select All; Copy (when text is
selected); on a link: Open Link in New Tab, Open Link in New Window, Copy Link Address, Save Link As; on an image:
View Image, Copy Image, Save Image As, Copy Image Address; in a text field: Undo, Cut, Copy, Paste, Delete, Select
All; keyboard (Shift+F10, the Menu key). Toolkit menu (libdeskui), CiukiOS design language, EN/IT strings, tests
with frames.

Rules: AGENTS.md; NetSurf patches with the next free numbers after the browser lanes' (see sdk/netsurf/patches);
host tests; report build/codex/fx-nsresponsive-report.md with the T23 records to check.
