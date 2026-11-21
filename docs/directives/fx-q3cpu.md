# fx-q3cpu — Quake III CPU cost on the trial machine: Mesa's upstream x86/SSE paths and the per-frame overhead (2026-11-21)

Owner 2026-11-21: "Fai funzionare anche DMA E AGP" — fx-savageagp (merged cbe9ce787) established that command/vertex
DMA is off upstream on the SuperSavage and that the Quake III match is bound by CPU in the game process (about
600 ms of game-thread CPU per second, almost no queue wait; timedemo 12-17 fps, td_fps 20 at 640x480x16), and set
the target ≥ 40 fps (S3's SuperSavage projection, Savage IX under Windows XP). AGENTS.md driver rule 3: port the
complete upstream Mesa driver — including what upstream builds on x86. Model claude-opus-5-5, effort high. Base
wt/beta-img53L (cbe9ce787). Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-q3cpu. No commits, no QEMU, no image builds.
Sibling lanes: fx-q3stab (vfs panic, Quake quit/End Task), fx-animfluid (desktop animations), fx-sshfix.

Facts: sdk/mesa/build.py builds the PE Mesa (opengl32 for Win32 games) with `-march=pentiumpro -mno-sse -mno-sse2
-mno-mmx -fno-vectorize` and none of Mesa 7.11.2's x86 assembly (src/mesa/x86: common_x86.c runtime CPU detection,
x87/MMX/3DNow!/SSE transform, normal, clip and render paths; USE_X86_ASM, USE_MMX_ASM, USE_3DNOW_ASM, USE_SSE_ASM),
which upstream enables on x86 Linux with runtime selection. The trial machine is a Pentium III-M (SSE). Netlog
boot-000048-d44cde08 (private, read in place): per-second `[3d] prof ... top=` sample addresses and `[3d] calls ...
syscalls=` (~1300-1500/s), `[win32] activity` per thread.

1. Profile first: map the `[3d] prof` top addresses of the timedemo seconds to modules and functions (Mesa TNL,
   swrast, savage driver, the Win32 personality, libc memcpy/memset, the game's own code) and write the breakdown.
2. Enable upstream Mesa's x86 assembly with its runtime CPU detection exactly as Mesa 7.11.2 builds it on x86
   (common_x86.c feature tests, OS support check for SSE: the kernel's FXSR/OSFXSR state for user processes —
   verify CiukiOS saves/restores SSE state per task, and that a CPU without SSE/MMX takes the x87 path, so the one
   image still runs on every baseline machine in docs/design/hardware-baseline.md). No hand-written asm.
3. Remove the per-frame overheads found in step 1 that are CiukiOS's own (syscalls per frame, waits, copies in the
   Win32 OpenGL front-end, memcpy implementation), comparing with what Wine/Windows do per frame.
4. Model the result on the T23 cost model and in host tests (tests/host/test_mesa_savage.py, test_q3perf3,
   test_render3d, Win32 opengl tests); report the expected timedemo fps and the hardware procedure for the lead
   (games.q3 self-test; records to read). docs/validation/fx-q3cpu.md, report build/codex/fx-q3cpu-report.md.
