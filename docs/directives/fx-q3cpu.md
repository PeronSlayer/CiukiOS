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

## Lead decisions on round 1 (2026-11-21 15:10) — round 2: reach the target

Round 1 is committed (77a819016) and merged in wt/beta-img53L. The projection (22-25 fps) is below the >= 40 fps
target; continue until the cost model reaches it (owner rule: nothing half-done).
1. Heap: sdk/win32/ntdll/heap.c is an original reimplementation of an upstream component; owner rule (2026-11-16,
   complete integration, no micro-fixes): port Wine's ntdll heap (heap.c of the Wine version the tree already pins
   for its other Wine DLLs — say which) as a whole, with only the platform glue (virtual memory, locking, debug
   flags), listing every change to the upstream file. Wine's own block choice replaces first-fit; keep the oracle
   tests as diagnostics of behaviour (allocation success, alignment, HeapSize/HeapReAlloc/HeapWalk semantics), not of
   identical block choice. Full win32 suites (kernel32, user32, gdi32, the Half-Life, Worms and installer replays
   that exist) must stay green.
2. Render3D submits (10.4 ms per frame, 28 submits): profile every step of one submit on the T23 cost model (user
   copy, verifier, DRM savage cmdbuf emission, fences, system calls, display-worker wake-ups) against the Linux savage
   DRM ioctl path (savage_bci_cmdbuf / savage_state.c, same verifier) and Mesa savage's flush policy
   (savage_ioctl.c: why 28 flushes per frame; Linux's command buffer size and flush triggers). Copy upstream's
   behaviour faithfully (driver rules 2-3): the same flush points, the same buffer size, no extra copies or
   wake-ups in the CiukiOS glue. The shadow status page stays out of scope until the first agp=1 hardware run.
3. Approved: 64-byte profile buckets in the kernel profiler (or a finer histogram for the hot pages) so the next
   hardware run names the hot functions; record format in docs/validation/fx-q3cpu.md and the netlog line.
4. Wine msvcrt memmove/memset: if the pinned Wine version has optimized versions upstream, nothing to do; if the
   DLL is pinned to an older build, say which upstream version adds them (no hand-written replacement).
5. Run the complete test_render3d.py (split it into cases if the tool limit stops it). Delete build/codex/q3cpu and
   build/codex/mesa-sdk investigation files when you no longer need them. Native Mesa assembly stays off.
6. Updated projection with figures, docs/validation/fx-q3cpu.md, report build/codex/fx-q3cpu-report.md with the
   hardware procedure (timedemo before/after, the new profile lines).

## Trial-machine measurement of round 1 (upd12m bc230d58, 2026-11-21 16:20, agp=0)

timedemo `td_fps=27.1` (1346 frames; was 20.0 on d44cde08), menu 23 fps; `[3d] feed side=cpu` throughout. A typical
second: `[3d] cpu game_us=524024 desktop_us=42846 display_us=293265`, `[3d] second frames=29 avg_us=35030
max_us=53309`, `[3d] gpu busy_us=511354 bound=cpu`, `[3d] calls syscalls=1893 user_ms=484 kernel_ms=74`. The display
worker (Render3D submits) costs ~10 ms per frame on the hardware too: item 2 of round 2 is confirmed as the main
fixed cost. Calibrate the cost model on these figures.

## Lead decisions on round 2 (2026-11-21 18:30) — round 3

Round 2 committed on wt/q3cpu (d8555cbd1). Trial machine measured round 1 at 27.1 fps where the model said 22-25:
the model is pessimistic; keep calibrating it on the hardware figures.
1. Heap port as delivered: accepted (Wine 10.0 + dd22c706, top-down regions, HEAP_GENERATE_EXCEPTIONS as Windows).
   Behaviour changes matching Wine/NT accepted; write the freed-block precision into the contract.
2. **Render3D submit like Linux (driver rule 2):** run the control in the caller's thread as the Linux savage DRM ioctl
   does (savage_bci_cmdbuf in the process context), copy the user command buffer once (ABI change allowed: new ABI
   rows in tests/host/abi_layout_test.c, keep the old record working for one release if an older user DLL can call
   it), verify and emit to the hardware without the staged copy, no display-worker hand-off on the submit path.
   Keep the [3d] submit record so the next hardware run attributes what remains.
3. Export the other NT heap functions now compiled (RtlGetProcessHeaps, RtlSetHeapInformation, RtlQueryHeapInformation,
   RtlWalkHeap, ...) exactly as Windows' ntdll does, with kernel32's GetProcessHeaps / HeapSetInformation /
   HeapQueryInformation forwarding as on Windows.
4. Wine's page-fault guard in the small-block allocator: implement it with the Win32 core's own structured exception
   handling (the __TRY/__EXCEPT_PAGE_FAULT Wine uses) so the cross-thread race is tolerated as on Wine; if the core
   lacks the primitive, implement the primitive.
5. Suites green (render3d all cases, kernel32, loader, gdi32, registry, installers, Mesa savage, ABI, test_teb_layout
   reported pre-existing: say which commit broke it), updated projection, report build/codex/fx-q3cpu-report.md.

## Lead decisions on round 3 (2026-11-21 20:59) — round 4

Round 3 committed on wt/q3cpu. The trial machine is away until tomorrow; host evidence only for now.
1. Move the other eight DRM families to the same in-caller control path (Linux runs every DRM ioctl in the caller's
   context; the platform glue is shared, AGENTS.md driver rule 3), with their host replays green.
2. A command buffer refused part-way: follow Linux — refuse that buffer, keep accepting the client's next ones.
3. Several fenced PIO windows for a buffer over the fake-DMA size: accepted if it is what savage_bci.c's faked DMA does
   (cite the lines); otherwise copy upstream.
4. RtlCompactHeap returning the largest free block (Windows) and GetProcessHeaps storing nothing when the array is too
   small (NT): accepted.
5. Fix the stale literal in test_teb_layout here (merge 0f3c6cbe4, cite it in the commit note of your report).
   test_rage3d's link error (gl_kernel_window* in kernel_replay.c) belongs to the suite-reds work: leave it.
6. The "CiukiOS preflight" (~part of the 4 ms with the verifier): Linux has only savage_state.c's verifier. Remove
   any step that duplicates it or make it constant-cost, keeping every security check the verifier does not cover
   (list them). Update the projection and the hardware procedure (section 9.6).

## Lead decisions on round 4 (2026-11-21 23:40) — round 5

Round 4 committed on wt/q3cpu.
1. Per-family CONTROL_REF for rage128, radeon, unichrome and nouveau too (one copy like Linux; ABI rows): yes.
2. Write-back data of a CONTROL record must reach the caller as Linux's DRM ioctl does for _IOWR (copy_to_user of the
   reply): fix it for every family (unichrome ALLOCMEM/FREEMEM, nouveau in-place replies), host tests that fail today.
3. CIUKI_DRM_PRESENT_PLANE missing from render3d_wire_valid: fix it, with a test.
4. Transport failure ends the client, verifier refusal does not: confirmed.
5. Shadow status (deferred until the first agp=1 hardware run, which passed on 2026-11-21): port it as upstream does
   with DRI — xf86-video-savage's ShadowStatus/status page and the savage DRM's use of it (savage_bci.c wait functions
   reading the shadow instead of the MMIO status register), so FIFO waits stop reading the chip over PCI; cite the
   source lines; record `[3d] feed` figures before/after in the model. Update the projection and procedure 10.6.
6. (added 23:57, from fx-nlclass6) src/kernel/drivers/video/s3savage/savage3d_owner.c:1951 hard-codes `/System/Settings/`
   in the AGP fallback rewrite and :1904/:1931 spell the marker as `C:/system/settings/accel-agp-...cfg`: resolve both
   through the SETTINGS folder ID the way drivers/video/attempt.c writes the marker, and log the real path.

## Lead decisions on round 5 (2026-11-22 01:58) — round 6 (then wait for hardware figures)

1. Shadow page with agp=0: copy upstream — if xf86-video-savage/the savage DRM enable ShadowStatus with DRI on a PCI
   bus too, do the same (bus mastering on the card is needed for DRI anyway); cite the lines either way.
2. Add a display3d.cfg switch `shadow=auto|0|1` (X.Org's Option "ShadowStatus"), settable with DISPLAY3D over SSH
   and shown by `display3d`.
3. Move drivers/video/attempt.c and fs/sysvc_jobs.c:212 to the SETTINGS folder ID too (no literal C:/system/settings).
4. Radeon's GART write gets the one-copy path as well.
5. Add test_savage_shadow.py and test_mesa_ref_wire.py to the suite lists the lead runs (and wherever host suites are
   enumerated).
6. Then stop: the next step needs the trial machine's [3d] submit / prof64 / shadow_waits figures (procedure 11.8).
7. (added 02:15, from fx-redsmisc) test_mesa_sdk reports Mesa software-render stack frames up to 328 KB
   (`_swrast_CopyPixels`) against the 4 KiB application rule: find which native/Win32 threads can reach swrast (no-3D
   machines, fallbacks) and their stack sizes; make it safe the way upstream platforms do (large thread stacks for GL
   threads, or Mesa's own MAX_WIDTH/heap configuration), never by editing Mesa's algorithms; test it.

## Lead decisions on round 6 (2026-11-22 04:38) — round 7 (then stop for hardware figures)

1. shadow=1: port X's non-DRI meaning too (the status area for the desktop's 2D engine waits, as xf86-video-savage does
   without DRI), so 1 is not an alias of auto; cite the lines.
2. The fallbacks read display3d.cfg back before rewriting it (a DISPLAY3D change made earlier in the boot survives).
3. Other hard-coded settings paths: a separate lane will move them to folder IDs; not here.
4. Native Mesa GL thread stacks: recorded, nothing to ship now.
5. Then stop; the next step needs the trial machine's figures.

## Lead decisions on round 7 (2026-11-22 08:21) — round 8 (short, then stop)

1. Copy upstream: with `auto`, route the 2D waits to the DRI page too when it is on (savage_driver.c 3304-3307).
2. Give the `shadow=1` status area the same durable attempt marker and automatic fallback as the page.
3. Then stop until the trial machine's figures (procedure 13.4).

## Lead decisions on round 8 (2026-11-22 10:26) — finish round 8

The round-8 run ended (usage limit) before the verification table of build/codex/q3cpu-report.md was filled.
1. Fallback value of the shadow=1 area: `shadow=auto` (drop only the area, one notch at a time like the Resource Kit's
   slider; the page keeps its own attempt).
2. Area span = the whole desktop session, failing closed: accepted. attempt_retire returning 0 for the area: accepted.
   The display_driver.attempt_settle seam with fbdev_attempts_settle and fbdev_accel_exclusive: accepted.
3. Finish: run the verification (every touched kernel unit with the kernel flags, generate.py --check, test_savage_shadow
   under ASan/UBSan, test_system_services, savage2d/savage3d owner tests, the render3d owner test, the Savage/DDX/display/
   Mesa/desktop suites), fill the verification table, then stop for the trial machine's figures.
