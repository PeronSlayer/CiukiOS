# fx-d2adv2: the remaining coverage of linear DOS buffers

- **Written:** 2026-10-30 09:33 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `medium`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-d2adv2`, branch `wt/fx-d2adv2` from `wt/integ11b` (`98c90ca7b`). That base contains fx-d2adv.

The Codex review of fx-d2adv (`build/lead-scratch/fx-d2adv-review-0849.md` on the lead's tree) found no defects. It recommended more coverage. Add these regressions to the file API and H57 tests, with no product change unless a test finds a defect:
1. **Exact upper bounds.** A redirector read or write whose buffer ends exactly at 0x10FFEF is accepted. One that ends one byte past it is refused with no transfer and no change to position or size.
2. **A20.** The same transfer crossing 1 MiB with A20 enabled (HMA) and disabled (wrap to low memory), as `dosvm.c` implements it.
3. **Injected partial transfers.** A native read or write failure after the first chunk gives a short count, a correct position and size, and the documented error only when nothing was transferred.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the file API, H57 (`--deice`) and the dosvm section, sequentially with `nice -n 19`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-d2adv2-report.md`.
