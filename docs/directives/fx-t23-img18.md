# fx-t23-img18: problems from the owner's beta-img18 hardware trial

- **Written:** 2026-11-04 11:50 by the lead. Implementer: Codex `gpt-6.1-sol`; each queue entry names one item and its worktree (`/home/peronslayer/Desktop/CiukiOS-wt-fx-t23-<item>`, branch from `wt/beta-img18`, HEAD `faba3d453`).
- **Evidence:** the owner's trial of beta-img18 (hardware image `ff2e9e22…`) on the reference laptop (Pentium III-M ~1.1 GHz, S3 Savage IX/MV with the CiukiOS Savage 3D path, AC97, parallel ATA, USB 1.1 UHCI). The machine's boot log of that session is in each worktree at `build/codex/t23-img18-BOOT.LOG` (one boot, ~12.8k lines; text with some binary, use `grep -a`).
- **Owner's report:** the system is much smoother and Win32 programs open almost at once (still some room); the features generally work. Problems:
  1. **q3logoff** — the Quake III Arena demo installer logged the session off at its very end, although its files were written.
  2. **perfgl** — Quake III runs only ~5 fps (a few fps better than before, still unplayable); OpenGL in general is very slow.
  3. **perfdos** — the DOS games Duke Nukem 3D and Warcraft II both run slowly.
  4. **usbeject** — the usual USB stick with songs is read and opened, but as soon as the files load it is ejected.
  5. **w32start** — Win32 program start is fast but still has room for improvement.

## For each item

1. Locate the item's records in the log and quantify what happened (timestamps, pids, `[win32]`, `[desktop]`, `[logon]`/`[security]`, `[power]`, `[display]`/`[gl]`/render3d/Savage, `[cpu] top=…`, `[dos]`/`[dosvm]`/`[vm-audio]`, `[usb]`/`[media]`/`[storage]`). State what the log proves and what it cannot.
2. Find the root cause in the code, checking primary sources (Windows 98 behaviour in the Resource Kit at `/home/peronslayer/Desktop/CiukiOS/build/rskt`, Microsoft documentation, the hardware vendor's documentation in the repository's driver pack and `third_party/`) before changing behaviour. For performance items, measure with the existing host cost models and profilers, identify what dominates (software rasterisation versus hardware path, per-frame copies, presentation path, VM exits, VGA/VESA emulation, timer/IRQ rates, scheduler share), and implement the changes that remove the dominant costs, with host evidence of the gain. Never trade correctness for speed; keep real-time and lock rules.
3. Fix with host regressions that fail on the old code. Where only hardware can confirm, add the serial records the next trial needs and say exactly what to look for.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`). Do not touch `scripts/test/` or `tests/suites/` unless the item requires it (an acceptance run uses them on another worktree). Report in `build/codex/fx-t23-<item>.md`.
