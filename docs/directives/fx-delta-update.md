# fx-delta-update: update packages carry byte deltas for large files (CiukiOS update packages)

- **Written:** 2026-11-10 14:55 by the lead.
- **Base:** `wt/beta-img34it` (worktree `../CiukiOS-wt-fx-delta-update`).
- **Evidence:**
  - The T23's 512 MiB system volume has about 116 MB free.
  - Staging a replaced file needs the package plus twice the payload, so
    `/system/dos/UNIFIED.IMG` (55 MB) cannot be updated over SSH.
  - Its real change is about 90 KB: the Italian COMMAND.COM and CIUKISH.COM.
  - Today's packages were split in three by hand for the same reason.

## What to do

1. **Research and record:** binary delta formats used by update systems (bsdiff, Courgette, xdelta3/VCDIFF
   RFC 3284, Windows delta patching, Android A/B block deltas). Pick one that is simple, deterministic and
   bounded in memory, and that suits a FAT volume and the kernel's staging and apply model
   (`docs/design/ciukios-update.md`, `fs/update.c`, `update_boot.c`).
2. **Implement:**
   - a `patch` action in the `.cup` manifest (base hash, target hash, delta), built by
     `scripts/make_update.py` when the delta is smaller than a threshold of the file;
   - staging applies the delta into a staged copy, hashing while writing;
   - the rollback copy stays as now; for large files, consider a block-level in-place apply with a
     journal;
   - space checks use the real staged bytes;
   - `make_update.py` splits automatically when a package does not fit a declared free-space budget
     (replacing the manual `--defer` splits).
3. **Host tests:**
   - a delta of UNIFIED.IMG built from the base and the new image, applied in the host model;
   - interrupted staging and apply;
   - a wrong base refused;
   - rollback;
   - a budget-driven automatic split;
   - the update suites green (`tests/host/test_update_package.py`, the fs and security update tests).
4. No QEMU, no image builds, no commits, no helper agents. Report `build/codex/fx-delta-update.md`.
