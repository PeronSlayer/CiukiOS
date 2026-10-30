# fx-dpmimem: DPMI 0501h refuses the size 0500h just reported (Terminal Velocity regression)

- **Written:** 2026-10-30 18:23 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **A regression between the Beta images `3a7c03d8…` and `bfb587cd…`; blocks acc-dos-terminal and probably other DOS/4GW titles that size their heap from 0500h.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dpmimem`, branch `wt/fx-dpmimem` from `wt/integ-beta`.

## Evidence

Terminal Velocity's gameplay ran on `bfb587cd…`, run `d0394ccc`; its `[dpmi]` records are in `build/codex/evidence/terminal-d0394ccc-dpmi.log`. On `3a7c03d8…`, runs `8dd4a83e` and `3badd780` reached full screen and the menus. On `bfb587cd…` the game runs (its DIGPAK menu music plays) but never draws, and the desktop reports "Program did not start". The failures:

```
[dpmi] fail vm=1 fn=0501 bx=00000162 cx=01621000 dx=002f0008 si=01621000 di=01620000 error=0501 check=memory page=00000000 state=low pinned=113 limit=6144
[dpmi] fail vm=1 fn=0600 bx=002e0020 cx=002e6850 … si=01f7ffff di=0097fff0 error=0600 check=range …
```

- **The refused allocation.** The 0501h request is 01621000h bytes, about 22.1 MiB, apparently the largest free block 0500h reported. Our host now refuses it.
- **The other failure.** The 0600h is the negative-length lock that fx-dpmiconf handles. Do not change 0600h here.
- **Suspect.** `55cd68dae` (fx-dpmilock: 16-bit lock counts, failure records) is the only DPMI change between the two images. Bisect against it and anything it touched in the pool and commit accounting.

**DPMI 0.9 (0500h/0501h) and Windows 98:** 0500h's largest available free block must be allocatable by an immediately following 0501h of that size, and the other 0500h fields must be consistent with the commit and lock limits.

## Scope

1. **Find the regression** with file:line. Bisect `3a7c03d8`'s tree against `bfb587cd`'s for the 0500h → 0501h sequence. Check the page-lock limit (6144 pages, 24 MiB), the 16-bit lock counter storage, the commit charge, and whether 0500h counts memory that 0501h then refuses.
2. **Fix it** so 0500h and 0501h agree: what 0500h reports as allocatable can be allocated, including the linear-space, commit and pool limits. Keep fx-dpmilock's records and lock behaviour.
3. **Tests.**
   - A probe that does 0500h then 0501h of the largest block with the 512 MiB qemu-t23 memory profile, then 0502h free and repeat. It must fail on the current tree and pass after the fix.
   - The DPMI tests in `bash scripts/test/host_kernel_tests.sh --dosvm`, H57 `--deice` and `test_kernel_latency.py`, with `nice -n 19` and leak detection.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-dpmimem-report.md`. The lead reruns Terminal Velocity on QEMU.
