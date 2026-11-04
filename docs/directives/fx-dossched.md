# fx-dossched: foreground DOS VM share, Sound Blaster IRQ deadlines and PIT exit coalescing

- **Written:** 2026-11-04 14:10 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dossched`, branch `wt/fx-dossched` from `wt/beta-img18`.
- **Evidence:** the owner's beta-img18 hardware trial; boot log in the worktree at `build/codex/t23-img18-BOOT.LOG` (`grep -a`), lead analysis `build/codex/t23-img18-analysis.md`, and the perfdos/perfgl reports in `build/codex/` where present.

Duke Nukem 3D was off-CPU 25–29 % of the time; every SB block IRQ was late by more than 5 ms and a third by more than 20 ms (`cadence_late hist_5_20=273 hist_gt20=123`, `underruns=1227`); timer exits ran at 720–840 Hz; `irqoff_section=schedule irqoff_max_us=4257`. Warcraft II showed `irq0_lost=313` and `boosts_starvation=199/199`.

## Implement

1. Windows 98 model for the focused DOS VM: foreground/background priority and the "Exclusive in foreground"/idle-sensitivity semantics of the VM's properties (research Win98 VMM time-slice scheduling and PIF settings), so the fullscreen focused VM gets an interactive-class share; the desktop and background services keep their deadlines.
2. Deliver the virtual Sound Blaster block IRQ on its cadence deadline (wake and boost the VM thread when the block completes), with a measured latency bound.
3. Coalesce virtual PIT injections when the guest has not yet acknowledged the previous one, without losing time (catch-up the BIOS tick count as Win98's VTD does); no lost IRQ0 records in steady state.
4. Find and fix the 4.2 ms IRQ-off section in `schedule` (site c01b1011 in the img18 build; map it with the kernel map of that build in `wt/beta-img18`).

## Host proof

Scheduler share simulation for the img18 Duke/Warcraft mixes (target off-CPU under 10 %, guest ≥ 85 ‰ of its share), SB IRQ latency distribution, PIT coalescing without drift over a long run, IRQ-off bound regression.

## Rules

Research the primary sources first (Intel SDM, the hardware vendor documents in `third_party/` and the driver pack, the Windows 98 Resource Kit in `/home/peronslayer/Desktop/CiukiOS/build/rskt`, Microsoft documentation) and record the links and decision in `docs/validation/<id>.md`. Those of `launch-codex.sh`. Host tests only (`nice -n 19`), regressions that fail on the old code, i686 compilation; list the exact QEMU command and the serial records the next hardware trial must show. Never trade correctness for speed; keep real-time and lock rules. Report in `build/codex/<id>.md`.
