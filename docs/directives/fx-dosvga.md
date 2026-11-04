# fx-dosvga: untrapped VGA ports for the fullscreen DOS VM that owns the display

- **Written:** 2026-11-04 14:10 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosvga`, branch `wt/fx-dosvga` from `wt/beta-img18`.
- **Evidence:** the owner's beta-img18 hardware trial; boot log in the worktree at `build/codex/t23-img18-BOOT.LOG` (`grep -a`), lead analysis `build/codex/t23-img18-analysis.md`, and the perfdos/perfgl reports in `build/codex/` where present.

Warcraft II in fullscreen spent 3.9 s per ~65 s in `vga_io` exits (79.6k port exits at 49 µs each), although the fullscreen VM owns the display and `vm_perf_video frames=0`. Windows 95/98's VDD stops trapping the VGA register ports while a VM owns the hardware in fullscreen and re-traps on focus loss, saving and restoring the full VGA state.

## Implement

1. While a DOS VM owns the display in native fullscreen, clear the IOPB bits for the VGA ports (3B4/3B5/3BA, 3C0–3CF, 3D4/3D5/3DA, and the ones the research confirms) so the guest accesses them directly; every path that takes the display away (Alt+Tab, Alt+Enter, Ctrl+Alt+Del, crash/terminate, mode restore, screen saver, power) re-traps them first and captures the complete VGA register state from hardware (including attribute flip-flop, DAC read/write state, sequencer/CRTC/GC/AC indexes) before the windowed or desktop path runs.
2. Keep trapping any port the current adapter driver must arbitrate (S3 extended CRTC unlock or 2D engine registers while the kernel still owns them); state per adapter family why.
3. Counter in the existing `[dosvm]` performance window: port exits before and after.

## Host proof

IOPB contents per state transition, state capture and restore round-trips (including the attribute flip-flop and DAC index), switch-away during a guest register sequence, and a cost-model gain on the Warcraft-like trace.

## Rules

Research the primary sources first (Intel SDM, the hardware vendor documents in `third_party/` and the driver pack, the Windows 98 Resource Kit in `/home/peronslayer/Desktop/CiukiOS/build/rskt`, Microsoft documentation) and record the links and decision in `docs/validation/<id>.md`. Those of `launch-codex.sh`. Host tests only (`nice -n 19`), regressions that fail on the old code, i686 compilation; list the exact QEMU command and the serial records the next hardware trial must show. Never trade correctness for speed; keep real-time and lock rules. Report in `build/codex/<id>.md`.


## Lead amendment (2026-11-04 14:50)

Decision on the report's finding 5: take the proposed safe direction. Keep trapping the attribute controller and DAC transactions that cannot be read back losslessly, the native scanout registers and the adapter extensions. Track the hidden state (AC flip-flop, DAC read/write index and component phase) explicitly in a shadow. Remove the dominant cost of the actual VBE palette workload inside the monitor instead of by direct grants: batch string I/O (REP OUTSB/OUTSW to 3C9h, and 3C8h followed by bursts) in one exit, add a fast path for the DAC write sequence that updates the shadow and the 8-bit hardware DAC conversion together, and cover any other port pattern the Warcraft trace shows dominating. Prove lossless capture and restore at every AC and DAC component boundary and on an interrupted indexed sequence, and show the modelled gain on the Warcraft VBE windows.
