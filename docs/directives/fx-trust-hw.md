# fx-trust-hw: apply the owner's driver method to every driver (no oracle gates)

- **Written:** 2026-11-10 11:15 by the lead. **Base:** `wt/beta-img34it` at `604012ec5` or later (worktree `../CiukiOS-wt-fx-trust-hw`).
- **Owner decision 2026-11-10** (AGENTS.md "Driver method", dev diary 2026-11-10-02):
  1. trust the hardware as Windows 98 and Linux do: functional tests plus detection of real faults; no
     pixel-by-pixel or bit-exact oracle gates a feature, such comparisons are diagnostics;
  2. copy working driver sequences faithfully (Linux, Mesa, XFree86/X.Org, the manufacturer's
     documentation), recording the source file and version.
- **First application, already done on the Savage:** `savage3d_precision_gate` off by default, D24 tolerance
  2^16, contention deferral. Commits `3c36576cc`, `49b5d935c`, `604012ec5`.

## What to do

1. **Inventory** every driver gate that compares hardware output with a software model or a golden image
   and refuses a feature on a mismatch. Cover all GPU 2D/3D owners (Matrox, Radeon, Mach64, SiS, NeoMagic,
   chipshiqv, S3 Savage leftovers), audio, NIC, storage/ATA, USB, display mode setting and DOS VGA. For
   each entry give file:line, what it compares, what it disables, and the Windows 98/Linux equivalent
   (usually none).
2. **Convert each oracle gate** into diagnostics, following the Savage pattern:
   - a global `<driver>_precision_gate` (or equivalent), off by default;
   - the comparison logged with its numbers;
   - the functional test and the real fault containment (hang detection, engine reset, quarantine,
     marker) kept.
   Where a tolerance replaces exactness, base it on the hardware's documented precision and say so.
3. **Check sequences against working drivers:** where our programming departs from the Linux, Mesa or
   X.Org sequence for the same chip, list the differences with the source and version. Fix them only
   where the difference is a documented defect; record the rest for later lanes.
4. **Host tests:**
   - the existing suites keep testing the oracles with the gate flag on;
   - one new case per driver shows that with the flag off a numeric mismatch leaves the feature
     enabled, while a real fault still disables it;
   - `test_render3d`, the GPU family tests and the kernel host suite groups for the touched files stay
     green.
5. No QEMU, no image builds, no commits, no helper agents. Report `build/codex/fx-trust-hw.md`.
