# fx-deskstall2: desktop frames stalled 500-700 ms with work pending (fluidity)

- **Lead:** Claude.
- **Implementer:** Codex gpt-6.1-sol, effort xhigh.
- **Date:** 2026-11-13 18:40.
- **Base:** wt/beta-img45.
- **Deadline:** 22:30 CET.
- **Rules:** follow AGENTS.md; host tests that fail on the old code; no commit, no QEMU, no image builds; report in build/codex/fx-deskstall2.md.

## Evidence

The private live log of the owner's machine on img44: `/home/peronslayer/Desktop/CiukiOS/build/lead-scratch/reports/q3lease-boot6.log`. Read it in place.

- 115 `[desktop] stall stage=... no_frame_ms=500-700 work_pending=1` records.
- Wait reasons: mailbox-wait 345 (as wallpaper/autoplay/folder sub-waits), server 68, shell-tick 26, input-settings 21, w32-poll 14, shell 9.
- img43 had the same rate. The owner asks for Windows 98-class fluidity.

## Task

1. Find why the desktop main loop goes 500+ ms without producing a frame while it has work pending, or whether the record fires while the desktop is correctly idle. If it fires while idle, fix the record.
2. Move the remaining blocking work off the main thread, or make it asynchronous, as the earlier desktop worker lanes did.
3. Report the expected stall counts, through a host desktop harness replay.
