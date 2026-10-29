# fx-shell-gaps6: pointer schemes and animated cursors (WM-21), topmost windows for native programs (WM-3)

- **Written:** 2026-10-29 16:30 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Inventory:** rows WM-21 and WM-3 in `docs/design/os-feature-inventory.md`.

Two parts, each in its own worktree from `main`:

| Part | Worktree id | Report |
|---|---|---|
| A | `fx-cursors` | `build/codex/fx-cursors-report.md` |
| B | `fx-topmost` | `build/codex/fx-topmost-report.md` |

Research the Windows 98 behaviour first, using the Resource Kit under `build/rskt/` and Microsoft documentation (the `.ani`/RIFF format, `LoadCursorFromFile`, `SetWindowPos` `HWND_TOPMOST`, `WS_EX_TOPMOST`), and record the sources.

## A. Pointer schemes and animated cursors (WM-21)

1. **Mouse ▸ Pointers page.** The Windows 98 scheme list, where the current Accessibility choices are a subset: Windows Standard, Large, Extra Large, Inverted, Animated Hourglasses and 3D-style equivalents built from the shipped cursor sources. Browse sets one role. Save As and Delete manage user schemes. Each user's scheme persists.
2. **Larger rasters.** The presenter's cursor limit (32x32 today) grows to at least 64x64, so that Extra Large is a real cursor. Check every presenter path (software, Savage, the other 2D families, VBE) and their hardware cursor limits, falling back to the software cursor where the hardware cannot.
3. **Animated cursors.** `.ani` loading (bounded RIFF parsing, frames, rates and sequences) for the busy and working-in-background roles and for Win32 `LoadCursorFromFile`/`LoadImage`. Animation timing comes from the existing compositor tick with no extra wake-ups while the pointer is static and not animated. Provide the free animated hourglass from the cursor sources.
4. **Tests:**
   - scheme persistence and Browse;
   - the 64x64 cursor through the presenter;
   - `.ani` parsing with malformed fixtures;
   - animation frame timing;
   - no wake-ups with a static cursor.

## B. Topmost windows for native programs (WM-3)

1. A native window can be set always-on-top: a toolkit flag and the window menu's "Always on Top" where the program offers it, as Task Manager and Clock do in Windows.
2. **Lead decision (2026-10-29), the shell-over-v3 order:**
   - The taskbar is in the topmost band, as in Windows.
   - Within the topmost band, order follows activation, both for topmost application windows (native and Win32 `HWND_TOPMOST`) and for the taskbar.
   - Start menu, menus, tooltips and the Ctrl+Alt+Del screen stay above every band.
   - Auto-hide and "Always on top" off in Taskbar Properties remove the taskbar from the band, as Windows does.
3. **Tests:**
   - the band order across activation for native and Win32 windows;
   - menus above the band;
   - the Taskbar Properties toggle;
   - restore after minimize keeps the band.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the affected host tests sequentially with `nice -n 19`.
- Update the inventory rows.

## Lead amendment 1 (2026-10-29 22:03): Codex review of fx-cursors (fc3da171c and merge)

Implementer: Codex `gpt-6.1-sol`, effort `high`, in `/home/peronslayer/Desktop/CiukiOS-wt-fx-cursors`. The branch is merged into integration 12, so the fixes go on top of it. Full review: `build/lead-scratch/fx-cursors-review-2151.md` in the main checkout.

1. **[P2] Off the input thread.** Read and decode changed pointer roles on a worker, not on the desktop event thread. Keep the current cursor until the work completes, and publish only results matching the current settings generation. Validate Browse in Control Panel off its UI thread, or bound it.
2. **[P2] Decoded-image check first.** Select the decoded-image path before building the legacy raster in `compositor.c`, and compute the cursor rendering state once per frame, not per row.
3. **[P2] Consistent scaling.** Extra Large must be larger than Large. Use one scaling policy for Standard, Large and Extra Large, keeping the persisted scheme IDs. Test the visible artwork extents and hotspots.
4. **[P2] A visually static ANI schedules no wake-ups.** A timeline that references one frame returns `next=0`; consecutive identical-frame steps combine. Add a repeated-sequence idle test.
5. **[P3] 3D Animated Hourglasses** apply the 3D bevel to decoded frames. Add a pixel comparison of both roles.

Rules as in the directive. Append the results to `build/codex/fx-cursors-report.md`.
