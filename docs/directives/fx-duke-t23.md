# fx-duke-t23: Duke Nukem 3D on the T23: slow spots (game and music) and weapon-sprite artifacts

- **Written:** 2026-11-10 22:18 by the lead.
- **Base:** `wt/beta-img34it` at `571800816` or later (worktree `../CiukiOS-wt-fx-duke-t23`).
- **Owner method** (AGENTS.md "Driver method"): trust the hardware, copy working sequences (Windows 9x VMM/VDD
  behaviour, DOSBox, Linux/XFree86 VGA code), record the source of each sequence.
- **Owner report** (2026-11-10 22:17, after a play session on package 10, identity 982b2c54):
  - "In alcuni punti inizia a rallentare il gioco e l'audio": in some spots the game and its audio slow down.
  - "A volte gli sprite della pistola hanno artefatti tipo trasparenza": sometimes the weapon sprite shows
    see-through artifacts.
- **Evidence:** `build/lead-scratch/t23-duke/boot48-982b2c54-duke3d.txt` in the main tree (dosvm/vm_perf
  lines of that session; the full netlog is the owner's private hardware log, read only that excerpt).
  - Duke3D runs full screen with direct VGA ownership (`vm_perf_vga fullscreen=1 vbe=0`, `cause=vga_io`
    400–1400 exits per 5 s).
  - Per 5 s window the guest gets 65–74 % of the CPU, the monitor 12–18 %, and about 16 % goes to other tasks
    (`audio-refill` about 8 %, OPL3 in light mode).
  - Monitor time rises with the OPL polling counter (`oplpoll=` up to 6178/95758/478790 in windows 37–38,
    monitor 18 %).
  - Audio transport and `vm-audio` show 0 underruns during play.
  - Package 11 (`fb8ed2796`, fx-wc2-pmflags: OPL register-write polling runs retire in one exit) is in this
    base but was NOT on the T23 during this session.

## What to do

1. **Slow spots:**
   - Replay a Duke3D-like load on the production VM code with the T23 time model: OPL register-write bursts,
     SB DMA, timer IRQ0 at the game's rate, and VGA I/O.
   - Quantify what fb8ed2796 already removes.
   - Then find what remains when the game and its music slow down together. Candidates:
     - virtual timer ticks delivered late or merged under monitor load (music tempo follows IRQ0);
     - `rm_int` vector fe (`ax=1046`) cost;
     - `host_irq` exits;
     - `vga_io` exits;
     - the PVI/lean refusals (`reason=if_on`, `recovery`, `state`).
   - Fix the class the way Windows 9x and DOSBox keep virtual time and IRQ0 delivery. The guest's virtual
     time must not fall behind wall time while it gets CPU.
2. **Weapon-sprite artifacts:**
   - Determine which video mode and page-flip method Duke3D 1.3D/1.5 uses on VGA (chained mode 13h with a
     copy, or Mode X/unchained with CRTC start-address flips and 3DAh retrace polling). Check `build/hw` and
     the DOS test fixtures for the game's setup files, and the upstream Build engine source (the GPL
     Duke3D/Build release) for the flip code.
   - Find which trapped VGA ports (`vga_io`) are emulated or deferred under direct VGA ownership. A
     start-address write, a retrace status read or a plane/latch write applied at the wrong time shows a
     partly drawn page, which is exactly a see-through weapon sprite.
   - Copy the hardware behaviour: the start address latches at vertical retrace as the VGA does, and 3DAh
     reflects the real retrace.
3. **Host tests:**
   - the replay shows the slow-spot cost reduced, with a bound;
   - a page-flip/retrace test reproduces the artifact sequence on the old code and passes on the new;
   - `--dosvm` green, the DOS VGA ownership tests, and the Doom/Keen/Warcraft II replays not regressed.
4. No QEMU, no image builds, no commits, no helper agents. Report `build/codex/fx-duke-t23.md`, with the log
   lines the next T23 Duke3D run should print.
