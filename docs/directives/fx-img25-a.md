# fx-img25-a: follow-ups for beta-img25 (Savage probe readback oracle, Duke Nukem 3D sequencer word writes)

- **Written:** 2026-11-05 15:05 by the lead. Implementer: Codex `gpt-6.1-sol`; one queue entry per item, worktree `/home/peronslayer/Desktop/CiukiOS-wt-fx-25-<item>`, branch from `wt/beta-img24`.

## Items

1. **savage-oracle** (effort `high`) — The final fx-t24-savage3d review left one P2: the probe's physical-readback sample (`probe_sample`, `src/kernel/drivers/video/s3savage/savage3d.c` ~line 921) uses a row-linear tile formula that masks incorrect addressing. An independent analysis computed the SuperSavage 8x8-subtile layout for that read and showed it explains all three img23 physical readings. Its patch is at `/home/peronslayer/Desktop/CiukiOS/build/lead-scratch/leftover-patches/fx-claude-savage.patch` (read it, apply only the `probe_sample` subtile part and its tests; the COPY changes are already integrated differently), and its analysis is at `/home/peronslayer/Desktop/CiukiOS/build/codex/fx-claude-savage-validation.md`. Regressions that fail on the old formula.
2. **duke3c4** (effort `xhigh`) — fx-claude-dosperf (report `/home/peronslayer/Desktop/CiukiOS/build/codex/fx-claude-dosperf.md`) grants the VGA owner direct access to the sequencer/GC data ports but keeps the index ports 3C4h/3CEh trapped, so S3 extension indexes never reach the adapter. Duke Nukem 3D writes the map mask with `OUT DX,AX` to 3C4h (index and data in one word), 53–109k exits per 5 s at ~9.7 µs. Add a monitor fast path for word writes to 3C4h/3CEh: a standard index is forwarded to the hardware with its data in the cheapest exit path; an extension index keeps the existing filter. Shadow state, capture/restore and the review guarantees of fx-claude-dosperf are unchanged. Quantify the modelled gain on the img23 Duke windows, and add regressions.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`). Report in `build/codex/fx-25-<item>.md`.
