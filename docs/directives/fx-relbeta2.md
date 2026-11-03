# fx-relbeta2: a managed DOS C: large enough for the Games edition, and the three-release publication scheme

- **Written:** 2026-11-03 21:50 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-relbeta2`, branch `wt/fx-relbeta2` from `wt/fx-relbeta` (`796cc3afd`).

## Evidence

fx-relbeta (`build/codex/fx-relbeta-report.md` in the main tree, "Decisions needed") delivered the packaging and a guarded Games-edition builder, `scripts/build_games_edition.py`. The full Games edition still cannot be built:
- the twenty pinned installed trees total 149,527,048 bytes;
- the managed DOS C: is fixed at 128 MiB: `DOSVM_SECTORS 262144u` in `src/kernel/vm/dosvm_internal.h`, used by `dosvm_disk.c` (lines 28, 66, 783 and others), with the same geometry in `scripts/build_dos_image.py`.

A fixed 128 MiB C: also limits users of the Base edition who install DOS games themselves. A Windows 98 DOS box sees the whole disk.

## Lead decisions

1. **The managed C: size becomes a property of the image, not a compile-time constant.**
   - The kernel takes the C: geometry from `UNIFIED.IMG` itself: its size and the BPB/partition of its FAT volume, validated at open.
   - It accepts any size from the current minimum up to a documented maximum. Pick the maximum from what CiukiDOS's FAT driver and the DOS-visible geometry support: FAT16 limits; FAT32 only if the unified DOS kernel supports it.
   - Research the MS-DOS 7.1 / FreeDOS limits and cite them in `docs/validation/fx-relbeta2.md`.
   - The Base edition keeps its 128 MiB C:, and its image hash changes only through the code change itself, not through its layout.
2. **Games edition layout.**
   - The outer FAT32 disk image of the Games edition may be larger than 512 MiB. Measure the size from the Base content plus a 256 MiB (or the minimum sufficient) C: with the twenty titles and room for saves.
   - `build_games_edition.py` creates that larger disk and a larger `UNIFIED.IMG`:
     - copy the Base content;
     - grow the FAT volume, or rebuild it from the same `build_dos_image.py` recipe with the new geometry;
     - seed the twenty trees.
   - It keeps every guard already in the builder.
   - The Setup CD stays Base only.
3. **Publication: three GitHub releases, as the owner asked ("tre release").**

   | Release | Tag | Title | Contents |
   | --- | --- | --- | --- |
   | Base | `v1.0.0-beta.1` | `CiukiOS 1.0.0 Beta 1` | disk, Setup ISO |
   | Games | `v1.0.0-beta.1-games` | `CiukiOS 1.0.0 Beta 1 – Games edition` | the Games disk |
   | VM | `v1.0.0-beta.1-vm` | `CiukiOS 1.0.0 Beta 1 – Virtual machines` | QEMU, VMware and VirtualBox ZIPs and the OVA, of Base |

   - The SemVer identity is `1.0.0-beta.1` for all three. The suffixes are edition labels of the same version, not separate versions. Document that in `docs/release-process.md`.
   - Each release carries its own `SHA256SUMS`, its notices and the shared sources ZIP, and is a GitHub prerelease.
   - The tool refuses to publish one release without the other two prepared.

## Scope

- Kernel and builder changes for decisions 1 and 2.
- The publication scheme of decision 3 in `release_stable.py`, keeping every audit and `--dry-run`.
- Documentation.

**Tests** (`nice -n 19`):
- DOS VM disk host tests for 128 MiB and the larger size: open, reads and writes at the last sector, a refused malformed BPB, the IFS paths;
- `scripts/test/host_kernel_tests.sh`;
- the dosvm host suites (as in the chain: `dosvm` groups);
- `test_games_edition.py` with a fixture above 128 MiB;
- `test_release_stable.py` for three tags;
- `test_image_*.py` showing the Base layout unchanged.

## Rules

Those of `launch-codex.sh`. No image builds and no QEMU: the lead builds and boots both editions. Never call `gh`. The report goes to `build/codex/fx-relbeta2-report.md`.
