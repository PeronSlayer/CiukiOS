# fx-tlb: global and large kernel pages (TLB pressure on the Pentium III)

- **Written:** 2026-11-02 01:29 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-tlb`, branch `wt/fx-tlb` from `wt/beta-img10` (`676a7b47d`).

## Evidence

fx-exitcost (`docs/validation/fx-exitcost.md`) measured these costs on the T23 trial of beta-img9 (`93d20d3f`):

| Exit | T23 | Host |
| --- | --- | --- |
| OPL status-read exit | 8.1 µs | 105 ns |
| V86 PUSHF exit | 23 µs | 252 ns |

That is 77–91 times the host cost, where a Pentium III running from its caches would be 15–20 times slower. The extra cost follows the pages that an exit touches.

`src/kernel/arch/entry.asm` clears CR4.PSE and CR4.PGE ("until the kernel decides"), and the kernel never sets them. Every address-space switch and every kernel access therefore competes for the 64-entry data TLB (32 entries for 4 KiB pages on the P6) with the guest and the user processes.

## Scope

1. **Research and cite in `docs/validation/fx-tlb.md`:**
   - Intel SDM vol. 3, §4.10: global pages and CR4.PGE, `INVLPG` and global flushes, PSE 4 MiB pages and the P6 TLB sizes;
   - the Pentium III errata on large pages and global pages;
   - how Windows 9x and NT map the kernel: NT uses large pages for the kernel image and global pages on P6.
2. **Enable PGE and mark kernel mappings global on CPUs that report it in CPUID.** The kernel mappings are the image, the kernel heap, the per-VM structures and the shared kernel data.
   - Audit every TLB invalidation path for correctness with global entries: CR3 reloads no longer flush them. Changes to kernel mappings need `INVLPG`, or a CR4.PGE toggle for a full flush, including SMP-ready shootdown sites if any.
   - Make sure no user or guest mapping is ever global.
3. **Map the kernel image, and the direct map if one exists, with 4 MiB PSE pages** where alignment allows. Keep W^X and the guard pages that exist today. If that conflicts, report it and keep 4 KiB for those ranges.
4. **Keep the i586 baseline in mind** (`docs/design/hardware-baseline.md`): fall back cleanly when PGE or PSE is absent.
5. **Measure.**
   - Host: instruction and page-touch counts with `tests/host/dosvm_touch.c` and `dosvm_exit_bench.c`.
   - Estimate the TLB-miss reduction per exit.
   - Add a boot record that states whether PGE and PSE are in use and how many kernel large pages exist.
6. **Tests** (`nice -n 19`):
   - `scripts/test/host_kernel_tests.sh`, including the memory, pager, `v86` and `dosvm` groups;
   - H57 `--deice`;
   - `scripts/test/host_fs_tests.sh`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-tlb-report.md`.
