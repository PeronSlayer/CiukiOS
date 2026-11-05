# fx-fluid2: Windows 98-class responsiveness — native window start-up and IPC priority donation

- **Written:** 2026-11-05 16:50 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. One queue entry per item, worktree `/home/peronslayer/Desktop/CiukiOS-wt-fx-fl-<item>`, branch from `wt/beta-img24`.
- **Owner's requirement (2026-11-05):** absolute fluidity like Windows 98/ME. The owner tested beta-img24 on the reference laptop.
- **Evidence:** the profile in `build/codex/fx-claude-fluid.md` (copy in each worktree), built from the img24 boot log (in each worktree at `build/codex/t23-img24-BOOT.LOG`).
  - Every native window (Files, Disk Management, DOS Box, Notepad, …) takes **450–560 ms** from click to first frame, regardless of disk load:
    - spawn: 30–100 ms;
    - start to CREATE_WINDOW: 80–150 ms;
    - init to first frame: 240–370 ms;
    - first-frame present: 67–152 ms.
  - Win32 windows take **12–34 ms**.
  - Channel IPC has no priority donation, so registry/accounts calls made during a Files start run behind a busy installer: about 130 ms per start, `[registry] slow-request` 118–152 ms.

## Items

1. **startup** — Bring native app click-to-first-frame under **150 ms** (Windows 98 opens Explorer/Notepad windows in well under that on this class of machine).
   - Measure each stage on the host with the existing launch and frame instrumentation.
   - Find what the 240–370 ms init and the 67–152 ms first present cost. Candidates:
     - ELF load and relocation;
     - libdeskui initialisation;
     - font and FreeType set-up and glyph cache warm-up;
     - theme and icon loading;
     - registry and settings reads;
     - first full-window paint;
     - compositor first composite;
     - the 2D path.
   - Remove the dominant costs. Ways to do it:
     - shared preloaded font/glyph/icon caches, as the desktop already holds them;
     - lazy loading of everything not visible in the first frame;
     - a first frame painted before non-essential I/O;
     - a pre-spawned/zygote-style start if justified.
   - Keep correctness and security boundaries.
   - Host evidence per stage, before and after.
2. **ipcdonate** — Add priority donation, or inheritance, to channel IPC.
   - A server handling a request runs at least at the priority of the highest-priority waiting client, for the duration of that request.
   - The scope matches the existing VFS wait inheritance.
   - Bounded and lock-safe, with no priority leaks after the reply, and correct for nested calls.
   - Research how Windows NT LPC/ALPC and Windows 98 handle this; record the decision.
   - Regressions: a Files start racing a CPU- and disk-heavy background task keeps its registry/accounts round trips at boot-time latency.

## Rules

Research primary sources first; record links and decisions in `docs/validation/fx-fl-<item>.md`. Those of `launch-codex.sh`. Host tests only (`nice -n 19`), regressions that fail on the old code, i686 compilation. State which serial records on the next hardware trial prove the gain (`[desktop] first-frame ... total_ms`, `[registry] slow-request`). Report in `build/codex/fx-fl-<item>.md`.
