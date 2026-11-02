# fx-swpresent: a 640×480×32 software present costs about 200 ms of kernel CPU per frame

- **Written:** 2026-11-02 11:40 by the lead. Implementer: `fx-implementer` (Claude Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-swpresent`, branch `wt/fx-swpresent` from `wt/beta-img12` (`0239cb99e`).

## Evidence

fx-acc10b (`docs/validation/fx-acc10b.md`, about lines 84–170) found this in the acc-quake3 run `61ad9735`, on beta-img10 under QEMU TCG:
- each `Display` syscall (op 513, the software present, `path=copy`) takes 290–305 ms, about 200 ms of it kernel CPU;
- `src/kernel/core/display_present.c` `frame()` does 1,440 tiles per 640×480×32 frame, each with a `ua_read`, a lock, a row conversion and a native write;
- the first frame took `present_lease=first-frame … ms=424`.

On the T23 the owner reported Quake III Arena demo at about 2 fps on the software OpenGL path, because the Savage 3D probe had not passed (fx-savage3d). The software path is also the fallback on every GPU without a 3D backend, so its present must not dominate the frame. The run directory, read-only, is `/home/peronslayer/Desktop/CiukiOS-wt-beta-img10/build/test-runs/acc-t23/61ad9735/`.

## Scope

1. **Profile `frame()` and the whole present path** on the host: user buffer → kernel → scanout or back buffer. Count, per frame:
   - lock acquisitions;
   - `ua_read` calls and bytes;
   - conversions;
   - MMIO or LFB writes;
   - cache flushes.
2. **Make the copy present proportional to the bytes moved.**
   - Use one validated user-range mapping or `ua_read` per contiguous run, not per tile.
   - Use one lock hold per frame, or per bounded band if latency needs it (stay within the real-time rules of the f0-42 contract).
   - When source and destination formats match, copy without conversion: `rep movsd`, or MMX/SSE when CPUID allows, with the i686 baseline in mind.
   - Use write-combining-friendly sequential LFB writes.
   - When the format differs, as with 32→16 bpp on the T23's 1024×768×16 desktop, use a per-row converter in one pass.
   - Use the damage rectangles when the client gives them.
3. **Keep the security and ownership model:**
   - present leases;
   - user-memory validation;
   - no kernel access to unchecked user pages;
   - the display driver model contract (`docs/design/`).
4. **Measure** host cycles and bytes per frame, before and after, for 640×480×32 into a 32 bpp and into a 16 bpp scanout. Add a `[display] present` record with the per-frame `us`, `bytes`, `bands` and `path`, so that the next T23 trial shows the cost on real hardware.
5. **Tests** (`nice -n 19`):
   - `tests/host/test_display_*.py`;
   - the f7 / render3d host suites;
   - `scripts/test/host_kernel_tests.sh`;
   - H57 `--deice`;
   - a new test comparing the presented pixels with the reference for both formats, with odd widths and partial damage.

## Rules

Those of the `fx-implementer` agent. The report goes to `build/codex/fx-swpresent-report.md`.
