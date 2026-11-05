# fx-dos26: the largest DOS game costs left on the T23 (Duke Nukem 3D, Warcraft II)

- **Written:** 2026-11-05 23:35 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh` unless stated. One queue entry per item; worktree `/home/peronslayer/Desktop/CiukiOS-wt-fx-26-<item>`, branch from `wt/beta-img26`.
- **Owner's requirement:** absolute Windows 98-class fluidity. Duke Nukem 3D is slow on the reference laptop (Pentium III-M ~1.1 GHz).
- **Evidence in each worktree:**
  - the img25 trial log `build/codex/t23-img25-BOOT.LOG` (Duke gen 5602; grep -a for `vm_perf_cost`, `vm_perf_vector`, `vm_perf_port`, `vm_perf_share`, `vm_perf_pvi`);
  - the per-exit analysis `build/codex/fx-claude-exitcost.md`;
  - the VME report `build/codex/fx-claude-vme.md`.

## Items

1. **dpmichain** — DOS/4GW routes the 1 kHz IRQ 0 through a DPMI real-mode callback (INT 31h AX=0302h, then a real-mode handler, then the INT FEh stub `ax=1046` DPMI return).
   - Cost: 5,422 calls = 640 ms per 5 s window (118 µs each), plus `dpmi` and `switch` exits. Roughly 16 % of the CPU in Duke's gameplay.
   - Read how Windows 95/98's VMM and DOSMGR/VPICD deliver timer interrupts to a DPMI client that hooks INT 8 in protected mode, and to one that also has a real-mode handler: is the real-mode reflection avoided when the PM handler does not chain, and how are virtual-mode callbacks costed?
   - Make the common path cheap without changing semantics:
     - deliver the PM handler directly when it does not chain;
     - make the real-mode round trip and its return stub a single bounded exit instead of several;
     - cache the mode-switch state.
   - Measure the instruction cost of the chain in the host bench (`tests/host/dosvm_exit_bench.c`) before and after, and model the img25 window.
2. **pvi3** — Ring-3 DPMI CLI/STI and PUSHF/POPF still exit: Duke's `pm_flags` is 19,000 exits = 445 ms per window, and `vm_perf_pvi` refuses with `if_on` and `no_sti` by the guarded policy.
   - Design and implement full PVI for protected-mode DPMI clients per Intel SDM Vol. 3B 20.4 / 23.4: CR4.PVI with VIF/VIP for CLI/STI. POPF/IRET keep the documented PVI semantics. The saved-flags repair must work with real VIF state instead of the guarded CLI-run heuristic.
   - Take the history of the fx-t20-dospm and fx-t24-pvi2 reviews into account: saved-flags repair ordering, armed-image ownership, POPF/IRET/SS paths.
   - Same rigour as fx-claude-vme: every PM transport path carries VIF/VIP, with a per-program opt-out.
   - Model the exit reduction on the img25 Duke windows.
3. **dukeaudio** (effort `high`) — Since img24, QEMU acceptance `acc-dos-duke3d` fails with `step play: timeout waiting for 20 seconds of sink capture`. Duke's digital audio no longer reaches the sink in time.
   - Run directories: `build/codex/acc-dos-duke3d/` (from img24) and the img25 run if present.
   - Find the cause and fix it with a regression: SB DMA/IRQ delivery under VME, PIT coalescing, the audio pump, or the acceptance capture itself.

## Rules

Research primary sources first; record links and decisions in `docs/validation/fx-26-<item>.md`. Those of `launch-codex.sh`. Host tests only (`nice -n 19`), regressions that fail on the old code, i686 compilation. State the serial records the next hardware trial must show. Report in `build/codex/fx-26-<item>.md`.
